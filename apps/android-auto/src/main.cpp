/*
 * aa-app -- minimal Android Auto head unit for the Panasonic 13.5CY.
 *
 * Target: DRA74x (Cortex-A15, ARMv7-A), QNX Neutrino 6.5.0 SP1.
 *
 * Milestone 1 (done): AOAP handshake, TLS 1.2 session, control channel,
 * version exchange, service discovery.
 *
 * Milestone 2 (this build): advertise a video sink (H.264 baseline,
 * 800x480@30) and a capacitive touch input source, answer channel open /
 * setup / start, send the projected video-focus notification, ack every
 * video frame, and dump the H.264 stream to /map/video.h264 so the decode
 * path can be validated offline before the display pipeline exists.
 *
 * Layers, bottom to top:
 *
 *   libusb_qnx.c        libusb-1.0 shim over the QNX USB DDK (libusbdi)
 *   aasdk::usb          USBHub hotplug -> AOAP accessory query chain
 *   AOAPDevice          claim interface 0, bulk IN/OUT endpoints
 *   USBTransport        framed bulk transport
 *   Cryptor             TLS 1.2 via the mbedTLS-backed SSLWrapper
 *   Messenger           channel multiplexing / framing
 *   ControlServiceChannel  version, handshake, auth, service discovery
 *   VideoMediaSinkService / InputSourceService  per-channel services
 *
 * Threads:
 *   main        sets everything up, then waits
 *   usb         pumps libusb_handle_events() so URB completions fire
 *   asio        runs the aasdk io_service (strands, promises, transports)
 */

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <csignal>
#include <cstdarg>
#include <dirent.h>
#include <dlfcn.h>
#include <functional>
#include <setjmp.h>
#include <signal.h>
#include <ucontext.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <pthread.h>
#include <sys/asoundlib.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <unistd.h>

#include <boost/asio.hpp>
#include <libusb.h>

#include <aasdk/Channel/Control/ControlServiceChannel.hpp>
#include <aasdk/Channel/InputSource/InputSourceService.hpp>
#include <aasdk/Channel/MediaPlaybackStatus/MediaPlaybackStatusService.hpp>
#include <aasdk/Channel/MediaSink/Audio/AudioMediaSinkService.hpp>
#include <aasdk/Channel/MediaSink/Video/VideoMediaSinkService.hpp>
#include <aasdk/Channel/MediaSource/MediaSourceService.hpp>
#include <aasdk/Channel/SensorSource/SensorSourceService.hpp>
#include <aasdk/Common/Data.hpp>
#include <aasdk/Common/ModernLogger.hpp>
#include <aasdk/Error/Error.hpp>
#include <aasdk/Messenger/ChannelId.hpp>
#include <aasdk/Messenger/Cryptor.hpp>
#include <aasdk/Messenger/Message.hpp>
#include <aasdk/Messenger/MessageId.hpp>
#include <aasdk/Messenger/MessageInStream.hpp>
#include <aasdk/Messenger/MessageType.hpp>
#include <aasdk/Messenger/EncryptionType.hpp>
#include <aasdk/Messenger/MessageOutStream.hpp>
#include <aasdk/Messenger/Messenger.hpp>
#include <aasdk/Transport/SSLWrapper.hpp>
#include <aasdk/Transport/USBTransport.hpp>
#include <aasdk/USB/AOAPDevice.hpp>
#include <aasdk/USB/AccessoryModeQueryChainFactory.hpp>
#include <aasdk/USB/AccessoryModeQueryFactory.hpp>
#include <aasdk/USB/USBHub.hpp>
#include <aasdk/USB/USBWrapper.hpp>

#include <aap_protobuf/service/Service.pb.h>
#include <aap_protobuf/service/control/message/AuthResponse.pb.h>
#include <aap_protobuf/service/control/message/ChannelOpenRequest.pb.h>
#include <aap_protobuf/service/control/message/ChannelOpenResponse.pb.h>
#include <aap_protobuf/service/control/message/ServiceDiscoveryResponse.pb.h>
#include <aap_protobuf/service/inputsource/InputSourceService.pb.h>
#include <aap_protobuf/service/inputsource/message/InputReport.pb.h>
#include <aap_protobuf/service/inputsource/message/TouchEvent.pb.h>
#include <aap_protobuf/service/inputsource/message/TouchScreenType.pb.h>
#include <aap_protobuf/service/media/shared/message/Config.pb.h>
#include <aap_protobuf/service/media/shared/message/MediaCodecType.pb.h>
#include <aap_protobuf/service/media/shared/message/AudioConfiguration.pb.h>
#include <aap_protobuf/service/media/sink/MediaSinkService.pb.h>
#include <aap_protobuf/service/media/sink/message/AudioStreamType.pb.h>
#include <aap_protobuf/service/media/sink/message/DisplayType.pb.h>
#include <aap_protobuf/service/media/sink/message/KeyBindingResponse.pb.h>
#include <aap_protobuf/service/media/sink/message/VideoCodecResolutionType.pb.h>
#include <aap_protobuf/service/media/sink/message/VideoFrameRateType.pb.h>
#include <aap_protobuf/service/media/source/MediaSourceService.pb.h>
#include <aap_protobuf/service/media/source/message/Ack.pb.h>
#include <aap_protobuf/service/media/source/message/MicrophoneRequest.pb.h>
#include <aap_protobuf/service/media/source/message/MicrophoneResponse.pb.h>
#include <aap_protobuf/service/mediaplayback/MediaPlaybackStatusService.pb.h>
#include <aap_protobuf/service/mediaplayback/message/MediaPlaybackMetadata.pb.h>
#include <aap_protobuf/service/mediaplayback/message/MediaPlaybackStatus.pb.h>
#include <aap_protobuf/service/media/video/message/VideoFocusMode.pb.h>
#include <aap_protobuf/service/media/video/message/VideoFocusNotification.pb.h>
#include <aap_protobuf/service/sensorsource/SensorSourceService.pb.h>
#include <aap_protobuf/service/sensorsource/message/DrivingStatus.pb.h>
#include <aap_protobuf/service/sensorsource/message/Gear.pb.h>
#include <aap_protobuf/service/sensorsource/message/GearData.pb.h>
#include <aap_protobuf/service/sensorsource/message/NightModeData.pb.h>
#include <aap_protobuf/service/sensorsource/message/ParkingBrakeData.pb.h>
#include <aap_protobuf/service/sensorsource/message/SpeedData.pb.h>
#include <aap_protobuf/service/sensorsource/message/Sensor.pb.h>
#include <aap_protobuf/service/sensorsource/message/SensorBatch.pb.h>
#include <aap_protobuf/service/sensorsource/message/SensorRequest.pb.h>
#include <aap_protobuf/service/sensorsource/message/SensorStartResponseMessage.pb.h>
#include <aap_protobuf/service/sensorsource/message/SensorType.pb.h>
#include <aap_protobuf/shared/MessageStatus.pb.h>

#include <openentune/Logging.h>
#include <openentune/PlatformClient.hpp>
#include <openentune/IpcProtocol.hpp>

namespace {

std::atomic<bool> g_running(true);
std::atomic<bool> g_usbRunning(true);
volatile sig_atomic_t g_resumeRequested = 0;

void onSignal(int) {
  g_running.store(false);
}

void onResumeSignal(int) {
  g_resumeRequested = 1;
}

/* Single write per line so the daemon and app cannot interleave output. */
void logf(const char *fmt, ...) {
  static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
  char line[1100];
  va_list ap;

  va_start(ap, fmt);
  int n = vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if ((size_t)n >= sizeof(line) - 6) n = (int)sizeof(line) - 7;
  char out[1110];
  int len = snprintf(out, sizeof(out), "[aa] %.*s\n", n, line);
  pthread_mutex_lock(&mutex);
  ::write(STDERR_FILENO, out, (size_t)(len > 0 ? len : 0));
  pthread_mutex_unlock(&mutex);
}

/* Per-frame/ping/touch diagnostics are noisy and cause an eMMC write every
 * line.  Keep lifecycle and error logging always on; verbose telemetry is
 * opt-in with AA_VERBOSE=1. */
bool verboseLogging() {
  return getenv("AA_VERBOSE") != nullptr || openentune_verbose();
}

static bool infoLogging() {
  return openentune_log_enabled(OPENENTUNE_LOG_INFO) || verboseLogging();
}

void logi(const char *fmt, ...) {
  if (!infoLogging()) return;
  static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
  char line[1100];
  va_list ap;

  va_start(ap, fmt);
  int n = vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if ((size_t)n >= sizeof(line) - 6) n = (int)sizeof(line) - 7;
  char out[1110];
  int len = snprintf(out, sizeof(out), "[aa] %.*s\n", n, line);
  pthread_mutex_lock(&mutex);
  ::write(STDERR_FILENO, out, (size_t)(len > 0 ? len : 0));
  pthread_mutex_unlock(&mutex);
}

void vlogf(const char *fmt, ...) {
  if (!verboseLogging()) {
    return;
  }
  static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
  char line[1100];
  va_list ap;

  va_start(ap, fmt);
  int n = vsnprintf(line, sizeof(line), fmt, ap);
  va_end(ap);
  if (n < 0) return;
  if ((size_t)n >= sizeof(line) - 6) n = (int)sizeof(line) - 7;
  char out[1110];
  int len = snprintf(out, sizeof(out), "[aa] %.*s\n", n, line);
  pthread_mutex_lock(&mutex);
  ::write(STDERR_FILENO, out, (size_t)(len > 0 ? len : 0));
  pthread_mutex_unlock(&mutex);
}

/* Target panel: 800x480 WVGA, capacitive touch. */
constexpr int kDisplayWidth = 800;
constexpr int kDisplayHeight = 480;
constexpr int kDensity = 160;

/*
 * Per-connection disconnect latch.  Both the libusb hotplug thread and the
 * asio control channel can report that the phone went away; the main thread
 * waits on this and tears the session down exactly once.
 */
struct ConnectionState {
  std::mutex mutex;
  std::condition_variable cv;
  bool disconnected = false;
  std::string reason;

  /* Projection UI requests from the phone (video focus native/projected). */
  bool haveProjectionState = false;
  bool projectionActive = false;
  std::string projectionReason;
  uint64_t projectionRevision = 0;

  /* GAL version negotiation outcome for this session. */
  std::atomic<bool> galRequestedNew{false};
  std::atomic<bool> galAuthenticated{false};
  std::atomic<bool> galFallbackNeeded{false};

  void notifyDisconnected(const char *why) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (!disconnected) {
        reason = why != nullptr ? why : "";
      }
      disconnected = true;
    }
    cv.notify_all();
  }

  void notifyProjection(bool active, const char *why) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      if (haveProjectionState && projectionActive == active) {
        return;
      }
      haveProjectionState = true;
      projectionActive = active;
      projectionReason = why != nullptr ? why : "";
      ++projectionRevision;
    }
    cv.notify_all();
  }
};

}  // namespace

/*
 * Video sink channel (ChannelId::MEDIA_SINK_VIDEO).
 *
 * Owns the VideoMediaSinkService and implements its event handler.  Every
 * handler re-arms receive() before returning: aasdk's messageHandler only
 * re-arms on unhandled message ids.
 *
 * Frames are appended to /map/video.h264 (Annex-B, SPS/PPS first) so the
 * stream can be decoded on the host while the display pipeline is built.
 */
class VideoSink
    : public aasdk::channel::mediasink::video::IVideoMediaSinkServiceEventHandler,
      public std::enable_shared_from_this<VideoSink> {
 public:
  VideoSink(boost::asio::io_service::strand &strand,
            aasdk::messenger::IMessenger::Pointer messenger,
            std::shared_ptr<ConnectionState> connection,
            std::shared_ptr<openentune::PlatformClient> platform)
      : strand_(strand),
        frames_(0),
        sessionId_(0),
        file_(nullptr),
        capture_(getenv("AA_CAPTURE") != nullptr),
        focusProjected_(true),
        stopped_(false),
        connection_(std::move(connection)),
        platform_(std::move(platform)) {
    service_ = std::make_shared<
        aasdk::channel::mediasink::video::VideoMediaSinkService>(
        strand_, messenger, aasdk::messenger::ChannelId::MEDIA_SINK_VIDEO);
  }

  ~VideoSink() {
    stopped_.store(true);
    focusProjected_.store(false);
    closeFile();
  }

  void start() { service_->receive(shared_from_this()); }

  /* Destroy the shared projection window/decoder (revealing the stock UI). */
  void stop() {
    stopped_.store(true);
    focusProjected_.store(false);
    closeFile();
    if (platform_ && platform_->connected()) {
      uint32_t seq = platform_->videoControl(openentune::ipc::VideoCtrlTeardown);
      platform_->waitVideoControl(seq, 1500);
    }
  }

  /* Called on the platform client reader thread after the daemon finished
   * decoding and presenting a submitted packet.  Post the protocol ACK
   * back to the video strand to preserve the original credit pacing. */
  void onPlatformPacketDone() {
    auto self = shared_from_this();
    strand_.post([self]() {
      if (!self->stopped_.load()) {
        self->sendAck();
      }
    });
  }

  /* Head-unit-initiated re-entry after the phone moved focus to native UI.
   * An unsolicited VIDEO_FOCUS_PROJECTED indication asks the phone to send
   * projected focus and restart video without reconnecting USB. */
  void requestProjectedFocus() {
    if (stopped_) {
      return;
    }
    logi("video: requesting projected focus from phone");
    sendProjectedFocus();
  }

  /* Head-unit-initiated exit to the stock UI (physical HOME press while
   * projecting).  Hide immediately and stop accepting video, then send an
   * unsolicited native-focus indication so the phone follows.  The USB and
   * control session stay alive for a later projected-focus request. */
  void requestNativeFocus() {
    if (stopped_) {
      return;
    }
    logi("video: requesting native focus from phone");
    focusProjected_ = false;
    hideVideo("head-unit native focus");
    notifyProjection(false, "head-unit native focus");
    sendNativeFocus();
  }

  void onChannelOpenRequest(
      const aap_protobuf::service::control::message::ChannelOpenRequest
          &request) override {
    logi("video: open request priority %d service %d",
         (int)request.priority(), (int)request.service_id());

    aap_protobuf::service::control::message::ChannelOpenResponse response;
    response.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("video: open response sent"); },
                  [](const aasdk::error::Error &e) {
                    logf("video: open response failed: %s", e.what());
                  });
    service_->sendChannelOpenResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onMediaChannelSetupRequest(
      const aap_protobuf::service::media::shared::message::Setup &request)
      override {
    logi("video: setup request codec %d", (int)request.type());

    aap_protobuf::service::media::shared::message::Config response;
    response.set_status(
        aap_protobuf::service::media::shared::message::Config::STATUS_READY);
    /*
     * The DHU grants two credits on the video channel (Config
     * max_unacked: 2) and then replenishes one credit per message with
     * `ack: 1`.  Two credits of slack matter: with a single credit a
     * late ack stalls the phone's encoder permanently.  Keeping the
     * window at 2 also bounds queued video to ~66 ms at 30 fps, so a
     * transient render stall cannot build up seconds of stale frames.
     */
    response.set_max_unacked(2);
    response.add_configuration_indices(0);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then(
        [this, self = shared_from_this()]() {
          logi("video: setup response sent (READY)");
          /*
           * The DHU announces projected focus immediately after the
           * Config response, before the phone sends Start (reference
           * capture: Config then VideoFocusNotification, both on the
           * video channel).  Doing it here means the phone never has to
           * ask us for focus, and we do not have to send a second,
           * unsolicited focus change once the stream is running.
           */
          sendProjectedFocus();
        },
        [](const aasdk::error::Error &e) {
          logf("video: setup response failed: %s", e.what());
        });
    service_->sendChannelSetupResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void sendProjectedFocus() {
    aap_protobuf::service::media::video::message::VideoFocusNotification focus;
    focus.set_focus(
        aap_protobuf::service::media::video::message::VIDEO_FOCUS_PROJECTED);
    focus.set_unsolicited(true);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("video: focus notification sent (projected)"); },
                  [](const aasdk::error::Error &e) {
                    logf("video: focus notification failed: %s", e.what());
                  });
    service_->sendVideoFocusIndication(focus, std::move(promise));
  }

  void sendNativeFocus() {
    aap_protobuf::service::media::video::message::VideoFocusNotification focus;
    focus.set_focus(
        aap_protobuf::service::media::video::message::VIDEO_FOCUS_NATIVE);
    focus.set_unsolicited(true);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("video: focus notification sent (native)"); },
                  [](const aasdk::error::Error &e) {
                    logf("video: focus notification failed: %s", e.what());
                  });
    service_->sendVideoFocusIndication(focus, std::move(promise));
  }

  void onMediaChannelStartIndication(
      const aap_protobuf::service::media::shared::message::Start &indication)
      override {
    sessionId_ = indication.session_id();
    logi("video: start session %d configuration %u", (int)sessionId_,
         (unsigned)indication.configuration_index());

    /*
     * A phone that accepted an unsolicited projected-focus request may
     * jump straight to Start without another focus request.  Treat Start
     * as projection active so touch is re-attached on re-entry.
     */
    focusProjected_ = true;
    showVideo("video start");
    notifyProjection(true, "video start");

    /*
     * Focus was already announced right after the Config response, so
     * there is nothing to send here: the DHU does not emit a second
     * focus notification when the phone starts the stream either.
     */
    service_->receive(shared_from_this());
  }

  void onMediaChannelStopIndication(
      const aap_protobuf::service::media::shared::message::Stop &) override {
    logi("video: stop indication after %d frames", frames_);
    focusProjected_ = false;
    teardownVideo("video stop");
    notifyProjection(false, "video stop");
    service_->receive(shared_from_this());
  }

  void onMediaWithTimestampIndication(
      aasdk::messenger::Timestamp::ValueType timestamp,
      const aasdk::common::DataConstBuffer &buffer) override {
    if (stopped_.load()) {
      return;
    }
    if (!focusProjected_.load()) {
      sendAck();
      service_->receive(shared_from_this());
      return;
    }
    ++frames_;

    if (frames_ <= 60 || frames_ % 100 == 0) {
      vlogf("video: frame %d ts %llu size %zu", frames_,
            (unsigned long long)timestamp, buffer.size);
    }

    writeFrame(buffer);
    if (platform_ && platform_->connected()) {
      platform_->sendVideoPacket(openentune::ipc::VideoFrame, timestamp,
                                 buffer.cdata, buffer.size);
    } else {
      sendAck();
    }
    service_->receive(shared_from_this());
  }

  /* MEDIA_MESSAGE_CODEC_CONFIG: SPS/PPS ahead of the first frame. */
  void onMediaIndication(const aasdk::common::DataConstBuffer &buffer)
      override {
    if (stopped_.load()) {
      return;
    }
    logi("video: codec config %zu bytes", buffer.size);
    if (!focusProjected_.load()) {
      sendAck();
      service_->receive(shared_from_this());
      return;
    }
    notifyProjection(true, "video config");
    writeFrame(buffer);

    /*
     * The codec config consumes the single unacked credit, so the phone
     * will not send frame 1 until we ack it.  The platform daemon acks it
     * after feeding the config to libavc, preserving the old credit timing
     * without blocking asio.
     */
    if (platform_ && platform_->connected()) {
      platform_->sendVideoPacket(openentune::ipc::VideoConfig, 0, buffer.cdata,
                                 buffer.size);
    } else {
      sendAck();
    }
    service_->receive(shared_from_this());
  }

  void onVideoFocusRequest(
      const aap_protobuf::service::media::video::message::
          VideoFocusRequestNotification &request) override {
    const int mode = (int)request.mode();
    logi("video: focus request mode %d reason %d", mode,
         (int)request.reason());

    aap_protobuf::service::media::video::message::VideoFocusNotification focus;
    focus.set_focus(request.mode());
    focus.set_unsolicited(false);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("video: focus response sent"); },
                  [](const aasdk::error::Error &e) {
                    logf("video: focus response failed: %s", e.what());
                  });
    service_->sendVideoFocusIndication(focus, std::move(promise));

    if (mode ==
            aap_protobuf::service::media::video::message::
                VIDEO_FOCUS_PROJECTED ||
        mode ==
            aap_protobuf::service::media::video::message::
                VIDEO_FOCUS_PROJECTED_NO_INPUT_FOCUS) {
      focusProjected_ = true;
      showVideo("video focus projected");
      notifyProjection(true, "video focus projected");
    } else if (mode ==
                   aap_protobuf::service::media::video::message::
                       VIDEO_FOCUS_NATIVE ||
               mode ==
                   aap_protobuf::service::media::video::message::
                       VIDEO_FOCUS_NATIVE_TRANSIENT) {
      focusProjected_ = false;
      hideVideo("video focus native");
      notifyProjection(false, "video focus native");
    }

    service_->receive(shared_from_this());
  }

  void onChannelError(const aasdk::error::Error &e) override {
    logf("video: channel error: %s", e.what());
    focusProjected_ = false;
    teardownVideo("video channel error");
    notifyProjection(false, "video channel error");
  }

 private:
  void notifyProjection(bool active, const char *why) {
    if (connection_) {
      connection_->notifyProjection(active, why);
    }
    if (platform_ && platform_->connected()) {
      platform_->sendProjectionState(active);
    }
  }

  void showVideo(const char *why) {
    runControl(openentune::ipc::VideoCtrlShow, "showing", why);
  }

  void hideVideo(const char *why) {
    runControl(openentune::ipc::VideoCtrlHide, "hiding", why);
  }

  void teardownVideo(const char *why) {
    closeFile();
    runControl(openentune::ipc::VideoCtrlTeardown, "resetting", why);
  }

  void runControl(uint32_t kind, const char *verb, const char *why) {
    if (stopped_.load()) return;
    logi("video: %s projection window (%s)", verb,
         why != nullptr ? why : "control");
    if (!platform_ || !platform_->connected()) return;
    uint32_t seq = platform_->videoControl(kind);
    if (!platform_->waitVideoControl(seq, 2000)) {
      logf("video: control %s timed out", verb);
    }
  }

  /*
   * `Ack.ack` is a credit count, not a frame counter: with
   * max_unacked = 1 the head unit grants one credit per message and the
   * DHU sends exactly `ack: 1` every time (1881/1881 in the capture).
   */
  void sendAck() {
    aap_protobuf::service::media::source::message::Ack ack;
    ack.set_session_id(sessionId_);
    ack.set_ack(1);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() {},
                  [](const aasdk::error::Error &e) {
                    logf("video: ack failed: %s", e.what());
                  });
    service_->sendMediaAckIndication(ack, std::move(promise));
  }

  void writeFrame(const aasdk::common::DataConstBuffer &buffer) {
    if (!capture_) {
      return;
    }
    if (file_ == nullptr) {
      file_ = fopen("/map/video.h264", "wb");
      if (file_ == nullptr) {
        logf("video: cannot open /map/video.h264 for writing");
        return;
      }
      logi("video: capturing stream to /map/video.h264");
    }

    if (buffer.size > 0) {
      fwrite(buffer.cdata, 1, buffer.size, file_);
    }

    if (frames_ % 30 == 0) {
      fflush(file_);
    }
  }

  void closeFile() {
    if (file_ != nullptr) {
      fclose(file_);
      file_ = nullptr;
      logi("video: stream closed after %d frames", frames_);
    }
  }

  boost::asio::io_service::strand &strand_;
  aasdk::channel::mediasink::video::IVideoMediaSinkService::Pointer service_;
  int frames_;
  int32_t sessionId_;
  FILE *file_;
  bool capture_;
  std::atomic<bool> focusProjected_;
  std::atomic<bool> stopped_;
  std::shared_ptr<ConnectionState> connection_;
  std::shared_ptr<openentune::PlatformClient> platform_;
};

/*
 * Input source channel (ChannelId::INPUT_SOURCE).
 *
 * Answers the channel open and key binding requests.  Touch injection is
 * added once the display pipeline exists.
 */
class InputSource
    : public aasdk::channel::inputsource::IInputSourceServiceEventHandler,
      public std::enable_shared_from_this<InputSource> {
 public:
  InputSource(boost::asio::io_service::strand &strand,
              aasdk::messenger::IMessenger::Pointer messenger)
      : strand_(strand) {
    service_ = std::make_shared<aasdk::channel::inputsource::InputSourceService>(
        strand_, messenger);
  }

  void start() {
    service_->receive(shared_from_this());
  }

  void onChannelOpenRequest(
      const aap_protobuf::service::control::message::ChannelOpenRequest
          &request) override {
    logi("input: open request priority %d service %d", (int)request.priority(),
         (int)request.service_id());

    aap_protobuf::service::control::message::ChannelOpenResponse response;
    response.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("input: open response sent"); },
                  [](const aasdk::error::Error &e) {
                    logf("input: open response failed: %s", e.what());
                  });
    service_->sendChannelOpenResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onKeyBindingRequest(
      const aap_protobuf::service::media::sink::message::KeyBindingRequest
          &request) override {
    logi("input: key binding request with %d keycodes",
         request.keycodes_size());

    aap_protobuf::service::media::sink::message::KeyBindingResponse response;
    response.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("input: key binding response sent"); },
                  [](const aasdk::error::Error &e) {
                    logf("input: key binding response failed: %s", e.what());
                  });
    service_->sendKeyBindingResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onChannelError(const aasdk::error::Error &e) override {
    logf("input: channel error: %s", e.what());
  }

  /*
   * Inject one touch point into the projection.
   *
   * Coordinates are in the 800x480 video space the SDP advertises, and
   * action is a PointerAction value: 0 down, 1 up, 2 move.  The phone
   * treats a down/up pair as a tap, so a click is two reports.
   *
   * Must be called on the input strand; the caller (TouchCommandFile) already
   * runs there.
   */
  void sendTouch(int x, int y, int action) {
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= kDisplayWidth) x = kDisplayWidth - 1;
    if (y >= kDisplayHeight) y = kDisplayHeight - 1;

    aap_protobuf::service::inputsource::message::InputReport report;
    report.set_timestamp(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());

    auto *touch = report.mutable_touch_event();
    auto *pointer = touch->add_pointer_data();
    pointer->set_x(static_cast<uint32_t>(x));
    pointer->set_y(static_cast<uint32_t>(y));
    pointer->set_pointer_id(0);
    touch->set_action_index(0);
    touch->set_action(
        static_cast<aap_protobuf::service::inputsource::message::PointerAction>(
            action));

    ++touchReports_;
    if (action != 2 || touchReports_ <= 3 ||
        (touchReports_ % 50) == 0) {
      vlogf("input: touch (%d,%d) action %d", x, y, action);
    }

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() {},
                  [](const aasdk::error::Error &e) {
                    logf("input: touch report failed: %s", e.what());
                  });
    service_->sendInputReport(report, std::move(promise));
  }

 private:
  boost::asio::io_service::strand &strand_;
  aasdk::channel::inputsource::IInputSourceService::Pointer service_;
  unsigned long long touchReports_ = 0;
};

/*
 * Touch injection from a command file.
 *
 * The 13.5CY panel is an Atmel mXT540E on /dev/i2c4, polled by
 * vehicle.exe and republished through the ACUA Switch Manager IPC.
 * That listener is not wired up yet, so for now touches are injected by
 * appending lines to /map/touch.cmd:
 *
 *   echo "400 240 down" >> /map/touch.cmd
 *   echo "400 240 up"   >> /map/touch.cmd
 *
 * x and y are in the 800x480 projection space.  The file is read with a
 * tracked offset and never truncated, so appends from a shell are
 * race-free.  This drives the exact InputReport path the panel will
 * use, so the AA side can be validated against the phone before the
 * panel listener exists.
 */
class TouchCommandFile : public std::enable_shared_from_this<TouchCommandFile> {
 public:
  TouchCommandFile(boost::asio::io_service::strand &strand,
            boost::asio::io_service &ioService,
            std::shared_ptr<InputSource> input)
      : strand_(strand), timer_(ioService), input_(std::move(input)) {}

  void start() {
    const char *path = "/map/touch.cmd";

    fd_ = ::open(path, O_RDONLY | O_CREAT, 0666);
    if (fd_ < 0) {
      logf("touch: open(%s) failed: errno %d", path, errno);
      return;
    }

    /* Skip anything left over from a previous run. */
    offset_ = ::lseek(fd_, 0, SEEK_END);
    if (offset_ < 0) {
      offset_ = 0;
    }

    logi("touch: listening on %s at offset %ld", path, (long)offset_);
    schedulePoll();
  }

  void stop() {
    timer_.cancel();
    if (fd_ >= 0) {
      ::close(fd_);
      fd_ = -1;
    }
  }

 private:
  void schedulePoll() {
    timer_.expires_from_now(boost::posix_time::milliseconds(50));
    timer_.async_wait(strand_.wrap(
        [self = shared_from_this()](const boost::system::error_code &ec) {
          if (ec) {
            return;
          }
          self->poll();
          self->schedulePoll();
        }));
  }

  void poll() {
    off_t end = ::lseek(fd_, 0, SEEK_END);
    if (end < 0) {
      return;
    }

    /* A shell redirect that truncates the file resets our position. */
    if (end < offset_) {
      offset_ = 0;
    }
    if (end == offset_) {
      return;
    }

    ::lseek(fd_, offset_, SEEK_SET);

    char buf[256];
    for (;;) {
      ssize_t n = ::read(fd_, buf, sizeof(buf));
      if (n <= 0) {
        break;
      }
      offset_ += n;
      for (ssize_t i = 0; i < n; ++i) {
        if (buf[i] == '\n' || buf[i] == '\r') {
          if (!line_.empty()) {
            handleLine();
            line_.clear();
          }
        } else if (line_.size() < 64) {
          line_.push_back(buf[i]);
        }
      }
    }
  }

  void handleLine() {
    int x = 0, y = 0;
    char action[16] = {0};
    if (std::sscanf(line_.c_str(), "%d %d %15s", &x, &y, action) != 3) {
      logf("touch: bad command '%s'", line_.c_str());
      return;
    }

    int code;
    if (std::strcmp(action, "down") == 0) {
      code = 0;
    } else if (std::strcmp(action, "up") == 0) {
      code = 1;
    } else if (std::strcmp(action, "move") == 0) {
      code = 2;
    } else {
      logf("touch: unknown action '%s'", action);
      return;
    }

    input_->sendTouch(x, y, code);
  }

  boost::asio::io_service::strand &strand_;
  boost::asio::deadline_timer timer_;
  std::shared_ptr<InputSource> input_;
  int fd_ = -1;
  off_t offset_ = 0;
  std::string line_;
};

/*
 * Microphone source channel (ChannelId::MEDIA_SOURCE_MICROPHONE).
 *
 * The phone opens this channel only when a voice session is active (for
 * example after its own "Hey Google"/"OK Google" hotword detector fires).
 * We capture 16 kHz mono S16LE PCM, send it upstream in 20 ms frames with
 * the AV_MEDIA_WITH_TIMESTAMP header, and honour the phone's credit window
 * and ACK indications.
 *
 * Capture source selection:
 *   default              Sound.exe VoiceIn/ECNR capture (Sound service)
 *   AA_MIC_RAW=1         bypass Sound and read ALSA pcmC0D0c directly
 *   AA_MIC_ECNR=0        keep Sound VoiceIn but do not enable its ECNR
 *   AA_MIC_FILE=<path>   stream raw 16 kHz mono S16LE PCM from a file
 *                        (synthetic bench source; continuous silence after
 *                        EOF unless AA_MIC_FILE_LOOP=1)
 *   AA_MIC_DEVICE=...    ALSA fallback device: "preferred" or "card,dev"
 *                        (default 0,0 / pcmPreferredc on this target)
 *
 * Audio is captured into a bounded ring.  The asio microphone strand
 * drains complete 20 ms frames according to the phone's max_unacked window,
 * dropping stale queued audio if the phone stops acknowledging rather than
 * letting latency grow without bound.
 */
class MicrophoneSource
    : public aasdk::channel::mediasource::IMediaSourceServiceEventHandler,
      public std::enable_shared_from_this<MicrophoneSource> {
 public:
  MicrophoneSource(boost::asio::io_service &ioService,
                   boost::asio::io_service::strand &strand,
                   aasdk::messenger::IMessenger::Pointer messenger,
                   std::shared_ptr<openentune::PlatformClient> platform)
      : ioService_(ioService),
        strand_(strand),
        timer_(ioService),
        platform_(std::move(platform)) {
    service_ =
        std::make_shared<aasdk::channel::mediasource::MediaSourceService>(
            strand_, messenger,
            aasdk::messenger::ChannelId::MEDIA_SOURCE_MICROPHONE);
  }

  ~MicrophoneSource() { stop(); }

  void start() { service_->receive(shared_from_this()); }

  void stop() {
    open_ = false;
    unacked_ = 0;
    maxUnacked_ = 1;
    timer_.cancel();
    stopCapture();
  }

  void onChannelOpenRequest(
      const aap_protobuf::service::control::message::ChannelOpenRequest
          &request) override {
    logi("microphone: open request priority %d service %d",
         (int)request.priority(), (int)request.service_id());

    aap_protobuf::service::control::message::ChannelOpenResponse response;
    response.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("microphone: open response sent"); },
                  [](const aasdk::error::Error &e) {
                    logf("microphone: open response failed: %s", e.what());
                  });
    service_->sendChannelOpenResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onMediaChannelSetupRequest(
      const aap_protobuf::service::media::shared::message::Setup &request)
      override {
    logi("microphone: setup request codec %d", (int)request.type());

    aap_protobuf::service::media::shared::message::Config response;
    response.set_status(
        aap_protobuf::service::media::shared::message::Config::STATUS_READY);
    response.set_max_unacked(1);
    response.add_configuration_indices(0);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("microphone: setup response sent (READY)"); },
                  [](const aasdk::error::Error &e) {
                    logf("microphone: setup response failed: %s", e.what());
                  });
    service_->sendChannelSetupResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onMediaSourceOpenRequest(
      const aap_protobuf::service::media::source::message::MicrophoneRequest
          &request) override {
    logi("microphone: request open=%d anc=%d ec=%d max_unacked=%d",
         (int)request.open(), (int)request.anc_enabled(),
         (int)request.ec_enabled(),
         request.has_max_unacked() ? (int)request.max_unacked() : -1);

    if (!request.open()) {
      open_ = false;
      unacked_ = 0;
      maxUnacked_ = 1;
      timer_.cancel();
      stopCapture();
      sendOpenResponse(0);
      service_->receive(shared_from_this());
      return;
    }

    open_ = false;
    timer_.cancel();
    stopCapture();
    unacked_ = 0;
    maxUnacked_ = 1;
    int requested = request.has_max_unacked() ? request.max_unacked() : 1;
    if (requested < 1) {
      requested = 1;
    } else if (requested > 24) {
      requested = 24;
    }
    maxUnacked_ = requested;

    if (!startCapture()) {
      logf("microphone: capture open failed");
      sendOpenResponse(1);
      service_->receive(shared_from_this());
      return;
    }

    open_ = true;
    sendOpenResponse(0);
    service_->receive(shared_from_this());
  }

  void onMediaChannelAckIndication(
      const aap_protobuf::service::media::source::message::Ack &ack) override {
    if (ack.session_id() != sessionId_) {
      vlogf("microphone: ack for other session %d", (int)ack.session_id());
    } else if (unacked_ > 0) {
      uint32_t count = 0;
      if (ack.receive_timestamp_ns_size() > 0) {
        count = (uint32_t)ack.receive_timestamp_ns_size();
      } else if (ack.has_ack()) {
        count = ack.ack();
      }
      if (count > 0) {
        uint32_t dec = std::min<uint32_t>(count, (uint32_t)unacked_);
        unacked_ -= (int)dec;
        if (open_ && unacked_ < maxUnacked_) {
          pump();
        }
      }
    }
    service_->receive(shared_from_this());
  }

  void onChannelError(const aasdk::error::Error &e) override {
    logf("microphone: channel error: %s", e.what());
    open_ = false;
    timer_.cancel();
    stopCapture();
  }

 private:
  static constexpr size_t kFrameBytes = 640;  /* 20 ms at 16 kHz mono s16 */
  static constexpr int kRingFrames = 32;      /* ~640 ms */

  void sendOpenResponse(int status) {
    aap_protobuf::service::media::source::message::MicrophoneResponse response;
    response.set_status(status);
    response.set_session_id(sessionId_);
    auto self = shared_from_this();
    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then(
        [self, status]() {
          logi("microphone: response sent (status %d)", status);
          if (self->open_) {
            self->schedulePump();
          }
        },
        [self](const aasdk::error::Error &e) {
          logf("microphone: response failed: %s", e.what());
          if (self->open_) {
            self->open_ = false;
            self->stopCapture();
          }
        });
    service_->sendMicrophoneOpenResponse(response, std::move(promise));
  }

  void schedulePump() {
    if (!open_) {
      return;
    }
    timer_.expires_from_now(boost::posix_time::milliseconds(10));
    auto self = shared_from_this();
    timer_.async_wait(strand_.wrap([self](const boost::system::error_code &ec) {
      if (ec || !self->open_) {
        return;
      }
      self->pump();
      if (self->open_) {
        self->schedulePump();
      }
    }));
  }

  void pump() {
    uint8_t frame[kFrameBytes];
    while (open_ && unacked_ < maxUnacked_) {
      if (!popFrame(frame)) {
        break;
      }
      aasdk::common::Data data(frame, frame + kFrameBytes);
      uint64_t timestamp =
          std::chrono::duration_cast<std::chrono::microseconds>(
              std::chrono::steady_clock::now().time_since_epoch())
              .count();
      ++unacked_;
      auto self = shared_from_this();
      auto promise = aasdk::channel::SendPromise::defer(strand_);
      promise->then([]() {},
                    [self](const aasdk::error::Error &e) {
                      logf("microphone: send failed: %s", e.what());
                      if (self->unacked_ > 0) {
                        --self->unacked_;
                      }
                    });
      service_->sendMediaSourceWithTimestampIndication(
          timestamp, std::move(data), std::move(promise));
    }
  }

  bool popFrame(uint8_t *out) {
    std::lock_guard<std::mutex> lock(ringMutex_);
    if (ringCount_ == 0) {
      return false;
    }
    memcpy(out, ring_[ringHead_], kFrameBytes);
    ringHead_ = (ringHead_ + 1) % kRingFrames;
    --ringCount_;
    return true;
  }

  void pushFrame(const uint8_t *data) {
    std::lock_guard<std::mutex> lock(ringMutex_);
    if (ringCount_ == kRingFrames) {
      ringHead_ = (ringHead_ + 1) % kRingFrames;
      --ringCount_;
    }
    int tail = (ringHead_ + ringCount_) % kRingFrames;
    memcpy(ring_[tail], data, kFrameBytes);
    ++ringCount_;
  }

  void onPlatformMicData(const uint8_t *data, size_t bytes) {
    size_t off = 0;
    while (off + kFrameBytes <= bytes) {
      pushFrame(data + off);
      off += kFrameBytes;
    }
  }

  bool startCapture() {
    stopCapture();
    {
      std::lock_guard<std::mutex> lock(ringMutex_);
      ringHead_ = 0;
      ringCount_ = 0;
    }
    std::weak_ptr<MicrophoneSource> weak = weak_from_this();
    platform_->setMicCallback(
        [weak](const uint8_t *data, size_t bytes) {
          auto self = weak.lock();
          if (self) {
            self->onPlatformMicData(data, bytes);
          }
        });
    int status = platform_->micOpen(3000);
    if (status != 0) {
      platform_->setMicCallback(nullptr);
      logf("microphone: platform capture open failed (%d)", status);
      return false;
    }
    return true;
  }

  void stopCapture() {
    platform_->setMicCallback(nullptr);
    platform_->micClose();
    {
      std::lock_guard<std::mutex> lock(ringMutex_);
      ringHead_ = 0;
      ringCount_ = 0;
    }
  }

  boost::asio::io_service &ioService_;
  boost::asio::io_service::strand &strand_;
  boost::asio::deadline_timer timer_;
  std::shared_ptr<openentune::PlatformClient> platform_;
  aasdk::channel::mediasource::IMediaSourceService::Pointer service_;

  bool open_ = false;
  int maxUnacked_ = 1;
  int unacked_ = 0;
  int32_t sessionId_ = 0;

  std::mutex ringMutex_;
  uint8_t ring_[kRingFrames][kFrameBytes];
  int ringHead_ = 0;
  int ringCount_ = 0;
};

/*
 * Media playback status channel (ChannelId::MEDIA_PLAYBACK_STATUS).
 *
 * The phone also requires this channel before it starts projection.  We
 * only acknowledge the open and absorb metadata/playback updates; the
 * OEM HMI owns media browsing.
 */
class MediaPlayback
    : public aasdk::channel::mediaplaybackstatus::
          IMediaPlaybackStatusServiceEventHandler,
      public std::enable_shared_from_this<MediaPlayback> {
 public:
  MediaPlayback(boost::asio::io_service::strand &strand,
                aasdk::messenger::IMessenger::Pointer messenger)
      : strand_(strand) {
    service_ = std::make_shared<
        aasdk::channel::mediaplaybackstatus::MediaPlaybackStatusService>(
        strand_, messenger);
  }

  void start() { service_->receive(shared_from_this()); }

  void onChannelOpenRequest(
      const aap_protobuf::service::control::message::ChannelOpenRequest
          &request) override {
    logi("playback: open request priority %d service %d",
         (int)request.priority(), (int)request.service_id());

    aap_protobuf::service::control::message::ChannelOpenResponse response;
    response.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("playback: open response sent"); },
                  [](const aasdk::error::Error &e) {
                    logf("playback: open response failed: %s", e.what());
                  });
    service_->sendChannelOpenResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onMetadataUpdate(
      const aap_protobuf::service::mediaplayback::message::
          MediaPlaybackMetadata &) override {
    service_->receive(shared_from_this());
  }

  void onPlaybackUpdate(
      const aap_protobuf::service::mediaplayback::message::
          MediaPlaybackStatus &) override {
    service_->receive(shared_from_this());
  }

  void onChannelError(const aasdk::error::Error &e) override {
    logf("playback: channel error: %s", e.what());
  }

 private:
  boost::asio::io_service::strand &strand_;
  aasdk::channel::mediaplaybackstatus::IMediaPlaybackStatusService::Pointer
      service_;
};

/*
 * Sensor source channel (ChannelId::SENSOR).
 *
 * The phone refuses to start projection unless the head unit advertises
 * the driving-status and night-mode sensors, so this channel is not
 * optional.  We report an unrestricted driving status and day mode.
 *
 * When the platform "parked mode" menu setting is enabled at session
 * start, we additionally advertise speed, parking-brake and gear sensors
 * and report a parked composite (speed 0, brake engaged, gear PARK).
 * AA's ParkedAppMgr then allows parked video/game apps.  When the setting
 * is off, the sensor list and values are unchanged from the original app.
 */
class SensorSource
    : public aasdk::channel::sensorsource::ISensorSourceServiceEventHandler,
      public std::enable_shared_from_this<SensorSource> {
 public:
  SensorSource(boost::asio::io_service &ioService,
               boost::asio::io_service::strand &strand,
               aasdk::messenger::IMessenger::Pointer messenger,
               bool advertiseParkSensors, bool parked)
      : ioService_(ioService),
        strand_(strand),
        timer_(ioService),
        advertisePark_(advertiseParkSensors),
        parked_(parked),
        stopped_(false),
        askedNight_(false),
        askedDriving_(false),
        askedSpeed_(false),
        askedParkBrake_(false),
        askedGear_(false) {
    (void)ioService_;
    service_ =
        std::make_shared<aasdk::channel::sensorsource::SensorSourceService>(
            strand_, messenger);
  }

  void start() {
    service_->receive(shared_from_this());
    if (advertisePark_) {
      scheduleTick();
    }
  }

  void stop() {
    /* Do not cancel the timer from another thread; the strand handler
     * notices this flag on its next (<=1 s) wake-up and exits. */
    stopped_ = true;
  }

  /* Called on the sensor strand after a platform menu toggle. */
  void setParkedMode(bool enabled) {
    if (parked_ == enabled) return;
    parked_ = enabled;
    logi("sensor: parked state %s", enabled ? "parked" : "moving");
    if (!advertisePark_) {
      if (enabled) {
        logf("sensor: parked sensors not advertised in this session; reconnect required");
      }
      return;
    }
    if (askedSpeed_ || askedParkBrake_ || askedGear_) {
      sendCurrentValues();
    }
  }

  void onChannelOpenRequest(
      const aap_protobuf::service::control::message::ChannelOpenRequest
          &request) override {
    logi("sensor: open request priority %d service %d",
         (int)request.priority(), (int)request.service_id());

    aap_protobuf::service::control::message::ChannelOpenResponse response;
    response.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() { logi("sensor: open response sent"); },
                  [](const aasdk::error::Error &e) {
                    logf("sensor: open response failed: %s", e.what());
                  });
    service_->sendChannelOpenResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onSensorStartRequest(
      const aap_protobuf::service::sensorsource::message::SensorRequest
          &request) override {
    logi("sensor: start request type %d period %lld",
         (int)request.type(), (long long)request.min_update_period());

    auto self = shared_from_this();
    const int type = (int)request.type();

    aap_protobuf::service::sensorsource::message::SensorStartResponseMessage
        response;
    response.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then(
        [self, type]() {
          self->markAsked(type);
          self->sendSingle(type);
        },
        [](const aasdk::error::Error &e) {
          logf("sensor: start response failed: %s", e.what());
        });
    service_->sendSensorStartResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onChannelError(const aasdk::error::Error &e) override {
    logf("sensor: channel error: %s", e.what());
  }

 private:
  void markAsked(int type) {
    namespace msg = aap_protobuf::service::sensorsource::message;
    switch (type) {
      case msg::SENSOR_NIGHT_MODE:
        askedNight_ = true;
        break;
      case msg::SENSOR_DRIVING_STATUS_DATA:
        askedDriving_ = true;
        break;
      case msg::SENSOR_SPEED:
        askedSpeed_ = true;
        break;
      case msg::SENSOR_PARKING_BRAKE:
        askedParkBrake_ = true;
        break;
      case msg::SENSOR_GEAR:
        askedGear_ = true;
        break;
      default:
        break;
    }
  }

  bool fillType(aap_protobuf::service::sensorsource::message::SensorBatch &batch,
                int type) {
    namespace msg = aap_protobuf::service::sensorsource::message;
    switch (type) {
      case msg::SENSOR_NIGHT_MODE:
        batch.add_night_mode_data()->set_night_mode(false);
        return true;
      case msg::SENSOR_DRIVING_STATUS_DATA:
        batch.add_driving_status_data()->set_status(
            msg::DrivingStatus::DRIVE_STATUS_UNRESTRICTED);
        return true;
      case msg::SENSOR_SPEED:
        if (!advertisePark_) return false;
        batch.add_speed_data()->set_speed_e3(0);
        return true;
      case msg::SENSOR_PARKING_BRAKE:
        if (!advertisePark_) return false;
        batch.add_parking_brake_data()->set_parking_brake(parked_);
        return true;
      case msg::SENSOR_GEAR:
        if (!advertisePark_) return false;
        batch.add_gear_data()->set_gear(
            parked_ ? msg::Gear::GEAR_PARK : msg::Gear::GEAR_DRIVE);
        return true;
      default:
        return false;
    }
  }

  void sendSingle(int type) {
    namespace msg = aap_protobuf::service::sensorsource::message;
    msg::SensorBatch batch;
    if (!fillType(batch, type)) {
      logf("sensor: type %d not advertised", type);
      return;
    }
    if (type == msg::SENSOR_DRIVING_STATUS_DATA) {
      logi("sensor: driving status unrestricted sent");
    } else if (type == msg::SENSOR_NIGHT_MODE) {
      logi("sensor: day mode sent");
    } else if (type == msg::SENSOR_SPEED) {
      logi("sensor: speed 0 sent");
    } else if (type == msg::SENSOR_PARKING_BRAKE) {
      logi("sensor: parking brake %s sent", parked_ ? "on" : "off");
    } else if (type == msg::SENSOR_GEAR) {
      logi("sensor: gear %s sent", parked_ ? "PARK" : "DRIVE");
    }
    sendBatch(batch);
  }

  void sendCurrentValues() {
    namespace msg = aap_protobuf::service::sensorsource::message;
    msg::SensorBatch batch;
    if (askedNight_) fillType(batch, msg::SENSOR_NIGHT_MODE);
    if (askedDriving_) fillType(batch, msg::SENSOR_DRIVING_STATUS_DATA);
    if (askedSpeed_) fillType(batch, msg::SENSOR_SPEED);
    if (askedParkBrake_) fillType(batch, msg::SENSOR_PARKING_BRAKE);
    if (askedGear_) fillType(batch, msg::SENSOR_GEAR);
    if (batch.ByteSizeLong() == 0) return;
    sendBatch(batch);
  }

  void sendBatch(
      aap_protobuf::service::sensorsource::message::SensorBatch &batch) {
    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() {},
                  [](const aasdk::error::Error &e) {
                    logf("sensor: indication failed: %s", e.what());
                  });
    service_->sendSensorEventIndication(batch, std::move(promise));
  }

  void scheduleTick() {
    if (stopped_) return;
    timer_.expires_from_now(boost::posix_time::seconds(1));
    auto self = shared_from_this();
    timer_.async_wait(strand_.wrap(
        [self](const boost::system::error_code &ec) {
          if (ec || self->stopped_) return;
          self->sendCurrentValues();
          self->scheduleTick();
        }));
  }

  boost::asio::io_service &ioService_;
  boost::asio::io_service::strand &strand_;
  boost::asio::deadline_timer timer_;
  aasdk::channel::sensorsource::ISensorSourceService::Pointer service_;
  bool advertisePark_;
  bool parked_;
  std::atomic<bool> stopped_;
  bool askedNight_;
  bool askedDriving_;
  bool askedSpeed_;
  bool askedParkBrake_;
  bool askedGear_;
};

struct AudioFormat {
  int rate;
  int channels;
};

/*
 * Media/guidance audio sink channel.
 *
 * PCM frames are copied into the AudioOutput queue and acked immediately so
 * the phone's flow control keeps running without being tied to the audio
 * device's write pacing.  The Start indication selects the stream format from
 * the configuration indices advertised in the setup response.
 */
class AudioSink
    : public aasdk::channel::mediasink::audio::IAudioMediaSinkServiceEventHandler,
      public std::enable_shared_from_this<AudioSink> {
 public:
  AudioSink(boost::asio::io_service::strand &strand,
            aasdk::messenger::IMessenger::Pointer messenger,
            aasdk::messenger::ChannelId channelId, const char *tag,
            uint32_t stream,
            std::vector<AudioFormat> configs,
            std::shared_ptr<openentune::PlatformClient> platform)
      : strand_(strand),
        tag_(tag),
        stream_(stream),
        configs_(std::move(configs)),
        frames_(0),
        bytes_(0),
        sessionId_(0),
        rate_(configs_.empty() ? 48000 : configs_[0].rate),
        channels_(configs_.empty() ? 2 : configs_[0].channels),
        platform_(std::move(platform)) {
    if (configs_.empty()) {
      configs_.push_back(AudioFormat{48000, 2});
    }
    service_ = std::make_shared<
        aasdk::channel::mediasink::audio::AudioMediaSinkService>(
        strand_, messenger, channelId);
  }

  void start() { service_->receive(shared_from_this()); }

  void stop() {
    if (platform_ && platform_->connected()) {
      platform_->resetAudio(stream_);
    }
  }

  void onChannelOpenRequest(
      const aap_protobuf::service::control::message::ChannelOpenRequest
          &request) override {
    alog("open request priority %d service %d", (int)request.priority(),
         (int)request.service_id());

    aap_protobuf::service::control::message::ChannelOpenResponse response;
    response.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([this]() { alog("open response sent"); },
                  [this](const aasdk::error::Error &e) {
                    aloge("open response failed: %s", e.what());
                  });
    service_->sendChannelOpenResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onMediaChannelSetupRequest(
      const aap_protobuf::service::media::shared::message::Setup &request)
      override {
    alog("setup request codec %d", (int)request.type());

    aap_protobuf::service::media::shared::message::Config response;
    response.set_status(
        aap_protobuf::service::media::shared::message::Config::STATUS_READY);
    response.set_max_unacked(10);
    for (size_t i = 0; i < configs_.size(); ++i) {
      response.add_configuration_indices(static_cast<uint32_t>(i));
    }

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([this]() { alog("setup response sent (READY)"); },
                  [this](const aasdk::error::Error &e) {
                    aloge("setup response failed: %s", e.what());
                  });
    service_->sendChannelSetupResponse(response, std::move(promise));

    service_->receive(shared_from_this());
  }

  void onMediaChannelStartIndication(
      const aap_protobuf::service::media::shared::message::Start &indication)
      override {
    sessionId_ = indication.session_id();
    unsigned index = indication.configuration_index();
    AudioFormat format = configs_[0];
    if (index < configs_.size()) {
      format = configs_[index];
    } else {
      aloge("unknown configuration %u, falling back to 0", index);
      index = 0;
    }
    rate_ = format.rate;
    channels_ = format.channels;
    alog("start session %d configuration %u (%d Hz %d ch)", (int)sessionId_,
         index, format.rate, format.channels);
    service_->receive(shared_from_this());
  }

  void onMediaChannelStopIndication(
      const aap_protobuf::service::media::shared::message::Stop &) override {
    alog("stop indication after %d frames", frames_);
    service_->receive(shared_from_this());
  }

  void onMediaWithTimestampIndication(
      aasdk::messenger::Timestamp::ValueType timestamp,
      const aasdk::common::DataConstBuffer &buffer) override {
    (void)timestamp;
    consume(buffer);
  }

  void onMediaIndication(const aasdk::common::DataConstBuffer &buffer)
      override {
    consume(buffer);
  }

  void onChannelError(const aasdk::error::Error &e) override {
    aloge("channel error: %s", e.what());
  }

 private:
  void alog(const char *fmt, ...) {
    char buffer[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);

    logi("%s: %s", tag_, buffer);
  }

  void aloge(const char *fmt, ...) {
    char buffer[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(buffer, sizeof(buffer), fmt, ap);
    va_end(ap);

    logf("%s: %s", tag_, buffer);
  }

  void consume(const aasdk::common::DataConstBuffer &buffer) {
    ++frames_;
    bytes_ += buffer.size;

    if (verboseLogging() && (frames_ <= 5 || frames_ % 500 == 0)) {
      alog("frame %d size %zu total %llu", frames_, buffer.size,
           (unsigned long long)bytes_);
    }

    if (platform_ && platform_->connected()) {
      platform_->sendAudio(stream_, (uint32_t)rate_, (uint32_t)channels_,
                           buffer.cdata, buffer.size);
    }

    aap_protobuf::service::media::source::message::Ack ack;
    ack.set_session_id(sessionId_);
    ack.set_ack((uint32_t)frames_);

    auto promise = aasdk::channel::SendPromise::defer(strand_);
    promise->then([]() {},
                  [this](const aasdk::error::Error &e) {
                    aloge("ack failed: %s", e.what());
                  });
    service_->sendMediaAckIndication(ack, std::move(promise));

    service_->receive(shared_from_this());
  }

  boost::asio::io_service::strand &strand_;
  const char *tag_;
  uint32_t stream_;
  std::vector<AudioFormat> configs_;
  aasdk::channel::mediasink::audio::IAudioMediaSinkService::Pointer service_;
  int frames_;
  uint64_t bytes_;
  int32_t sessionId_;
  int rate_;
  int channels_;
  std::shared_ptr<openentune::PlatformClient> platform_;
};

/*
 * One connected phone.
 *
 * Owns the whole protocol stack for the session and implements the control
 * channel event handler.  aasdk calls the handler on the control strand;
 * every handler re-arms ControlServiceChannel::receive() before it returns,
 * which is what keeps the receive pipeline running.
 */
class Session : public aasdk::channel::control::IControlServiceChannelEventHandler,
                public std::enable_shared_from_this<Session> {
 public:
  Session(aasdk::usb::IUSBWrapper &usbWrapper, boost::asio::io_service &ioService,
          std::shared_ptr<ConnectionState> connection,
          std::shared_ptr<openentune::PlatformClient> platform)
      : usbWrapper_(usbWrapper),
        ioService_(ioService),
        connection_(std::move(connection)),
        platform_(std::move(platform)),
        controlStrand_(ioService),
        sensorStrand_(ioService),
        videoStrand_(ioService),
        audioStrand_(ioService),
        guidanceStrand_(ioService),
        inputStrand_(ioService),
        microphoneStrand_(ioService),
        playbackStrand_(ioService),
        pingTimer_(ioService),
        versionTimer_(ioService),
        handshakeRounds_(0) {
  }

  ~Session() { stopInput(); }

  void stopInput() {
    if (touchAttached_ && platform_) {
      platform_->touchDetach();
      /*
       * Flush touch reports already posted to the input strand before the
       * session is retired, so none of them reference stale strand/input
       * state after teardown.
       */
      std::mutex m;
      std::condition_variable cv;
      bool done = false;
      inputStrand_.post([&m, &cv, &done]() {
        {
          std::lock_guard<std::mutex> lock(m);
          done = true;
        }
        cv.notify_all();
      });
      std::unique_lock<std::mutex> lock(m);
      cv.wait(lock, [&done]() { return done; });
      touchAttached_ = false;
    }
  }

  /* Called on the main thread before the UI/touch teardown is posted. */
  void beginShutdown() {
    stopping_.store(true);
    stopInput();
  }

  /* Suspend only the projected UI: the USB/control session stays alive so
   * the phone can later request projected focus again without replugging. */
  void suspendProjectionUi() {
    if (!touchAttached_) {
      logi("session: projection suspended; native UI already active");
      return;
    }
    stopInput();
    logi("session: projection suspended; native UI and touch restored");
  }

  bool attachTouch() {
    if (touchCommands_ || !platform_ || !inputSource_) {
      return false;
    }
    platform_->touchAttach(false);
    touchAttached_ = true;
    return true;
  }

  void resumeProjectionUi() {
    if (touchCommands_) {
      logi("session: projection resumed (touch command mode)");
      return;
    }
    if (!touchAttached_ && attachTouch()) {
      logi("session: projection resumed; retaking touch");
    }
  }

  /* Ask the still-connected phone to return from native UI to projection. */
  void requestProjectedFocus() {
    auto self = shared_from_this();
    videoStrand_.post([self]() {
      if (self->videoSink_) {
        self->videoSink_->requestProjectedFocus();
      }
    });
  }

  /* Ask the still-connected phone to hand focus back to the stock UI. */
  void requestNativeFocus() {
    auto self = shared_from_this();
    videoStrand_.post([self]() {
      if (self->videoSink_) {
        self->videoSink_->requestNativeFocus();
      }
    });
  }

  /* Platform daemon touch event (already only delivered while attached). */
  void onPlatformTouch(int x, int y, int action) {
    auto self = shared_from_this();
    inputStrand_.post([self, x, y, action]() {
      if (self->inputSource_) {
        self->inputSource_->sendTouch(x, y, action);
      }
    });
  }

  /* Physical HOME routed by the platform focus manager. */
  void onPlatformFocus(bool projected) {
    if (projected) {
      requestProjectedFocus();
    } else {
      requestNativeFocus();
    }
  }

  /* Shared video worker finished a submitted packet: ACK the phone. */
  void onPlatformVideoDone() {
    auto self = shared_from_this();
    videoStrand_.post([self]() {
      if (self->videoSink_) {
        self->videoSink_->onPlatformPacketDone();
      }
    });
  }

  /* Platform menu "parked mode" setting changed.  Sensor values update
   * live when the sensors were advertised; advertising new sensors requires
   * the next phone connection. */
  void onPlatformParkedMode(bool enabled) {
    const bool previous = parkedMode_.exchange(enabled);
    if (previous == enabled) return;
    logi("session: parked mode %s (sensor values live; reconnect to advertise sensors)",
         enabled ? "on" : "off");
    auto self = shared_from_this();
    sensorStrand_.post([self, enabled]() {
      if (self->sensorSource_) {
        self->sensorSource_->setParkedMode(enabled);
      }
    });
  }

  /* Stop video, audio, timers and USB transfers on the asio thread. */
  void shutdownIo() {
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
    ioService_.post([this, &m, &cv, &done]() {
      doShutdownIo();
      {
        std::lock_guard<std::mutex> lock(m);
        done = true;
      }
      cv.notify_all();
    });
    std::unique_lock<std::mutex> lock(m);
    cv.wait(lock, [&done]() { return done; });
  }

  /* Build the stack on top of an already-resolved AOAP device handle. */
  bool start(aasdk::usb::DeviceHandle handle, bool legacyGal) {
    logi("AOAP device resolved; bringing up transport");

    try {
      libusb_device *device = usbWrapper_.getDevice(handle);
      if (device == nullptr) {
        throw std::runtime_error("libusb_get_device returned null");
      }

      /*
       * AOAPDevice keeps a raw pointer into the config descriptor for the
       * lifetime of the session (it is dereferenced again in ~AOAPDevice),
       * so we hold the descriptor here instead of letting it be freed as
       * AOAPDevice::create() does.
       */
      if (usbWrapper_.getConfigDescriptor(device, 0, configDescriptor_) != 0 ||
          configDescriptor_ == nullptr) {
        throw std::runtime_error("cannot read config descriptor");
      }

      if (configDescriptor_->bNumInterfaces == 0 ||
          configDescriptor_->interface[0].num_altsetting == 0) {
        throw std::runtime_error("config descriptor has no interface 0");
      }

      const libusb_interface_descriptor *descriptor =
          &configDescriptor_->interface[0].altsetting[0];

      logi("interface %u class 0x%02x endpoints %u",
           (unsigned)descriptor->bInterfaceNumber,
           (unsigned)descriptor->bInterfaceClass,
           (unsigned)descriptor->bNumEndpoints);

      if (descriptor->bNumEndpoints < 2) {
        throw std::runtime_error("interface 0 has fewer than 2 endpoints");
      }

      for (unsigned i = 0; i < descriptor->bNumEndpoints; ++i) {
        logi("  ep 0x%02x attr 0x%02x mps %u",
             (unsigned)descriptor->endpoint[i].bEndpointAddress,
             (unsigned)descriptor->endpoint[i].bmAttributes,
             (unsigned)descriptor->endpoint[i].wMaxPacketSize);
      }

      int result = usbWrapper_.claimInterface(handle, descriptor->bInterfaceNumber);
      if (result != 0) {
        throw std::runtime_error("claim interface failed: " +
                                 std::to_string(result));
      }

      aoapDevice_ = std::make_shared<aasdk::usb::AOAPDevice>(
          usbWrapper_, ioService_, handle, descriptor);

      transport_ = std::make_shared<aasdk::transport::USBTransport>(
          ioService_, aoapDevice_);

      auto sslWrapper = std::make_shared<aasdk::transport::SSLWrapper>();
      cryptor_ = std::make_shared<aasdk::messenger::Cryptor>(sslWrapper);
      cryptor_->init();
      logi("TLS context ready (certificate + key loaded)");

      auto inStream = std::make_shared<aasdk::messenger::MessageInStream>(
          ioService_, transport_, cryptor_);
      auto outStream = std::make_shared<aasdk::messenger::MessageOutStream>(
          ioService_, transport_, cryptor_);

      messenger_ = std::make_shared<aasdk::messenger::Messenger>(
          ioService_, inStream, outStream);

      controlChannel_ =
          std::make_shared<aasdk::channel::control::ControlServiceChannel>(
              controlStrand_, messenger_);

      const bool parked = platform_ && platform_->parkedMode();
      parkedMode_.store(parked);
      legacyGal_ = legacyGal;
      requestedMajor_ = legacyGal ? 1 : 6;
      requestedMinor_ = legacyGal ? 6 : 0;
      connection_->galRequestedNew.store(!legacyGal);
      if (legacyGal) {
        setenv("AA_GAL_VERSION", "1.6", 1);
      } else {
        setenv("AA_GAL_VERSION", "6.0", 1);
      }
      logi("session: parked mode %s (GAL request %u.%u%s)",
           parked ? "on" : "off", (unsigned)requestedMajor_,
           (unsigned)requestedMinor_,
           legacyGal ? ", legacy fallback" : "");

      sensorSource_ = std::make_shared<SensorSource>(
          ioService_, sensorStrand_, messenger_, parked, parked);
      videoSink_ = std::make_shared<VideoSink>(videoStrand_, messenger_,
                                              connection_, platform_);
      audioSink_ = std::make_shared<AudioSink>(
          audioStrand_, messenger_,
          aasdk::messenger::ChannelId::MEDIA_SINK_MEDIA_AUDIO, "audio",
          openentune::ipc::AudioStreamMedia,
          std::vector<AudioFormat>{{48000, 2}}, platform_);
      guidanceSink_ = std::make_shared<AudioSink>(
          guidanceStrand_, messenger_,
          aasdk::messenger::ChannelId::MEDIA_SINK_GUIDANCE_AUDIO, "guidance",
          openentune::ipc::AudioStreamGuidance,
          std::vector<AudioFormat>{{16000, 1}, {48000, 1}}, platform_);
      inputSource_ = std::make_shared<InputSource>(inputStrand_, messenger_);
      if (getenv("AA_TOUCH_CMD") != nullptr) {
        touchCommands_ = std::make_shared<TouchCommandFile>(
            inputStrand_, ioService_, inputSource_);
      }
      microphoneSource_ = std::make_shared<MicrophoneSource>(
          ioService_, microphoneStrand_, messenger_, platform_);
      mediaPlayback_ =
          std::make_shared<MediaPlayback>(playbackStrand_, messenger_);
    } catch (const std::exception &e) {
      logf("session setup failed: %s", e.what());
      return false;
    }

    controlChannel_->receive(shared_from_this());
    sendVersionRequest();
    return true;
  }

  /* ---- control channel event handler ---- */

  void onVersionResponse(uint16_t majorCode, uint16_t minorCode,
                         aap_protobuf::shared::MessageStatus status) override {
    /* aasdk hands us the raw little-endian halves of the big-endian
     * response, so 1.7 arrives as 256/1792.  Swap them for comparisons. */
    const uint16_t major =
        (uint16_t)((majorCode >> 8) | (majorCode << 8));
    const uint16_t minor =
        (uint16_t)((minorCode >> 8) | (minorCode << 8));
    versionAnswered_ = true;
    versionTimer_.cancel();
    logi("version response %u.%u status %d (requested %u.%u)",
         (unsigned)major, (unsigned)minor, (int)status,
         (unsigned)requestedMajor_, (unsigned)requestedMinor_);

    if (status != aap_protobuf::shared::MessageStatus::STATUS_SUCCESS) {
      logf("phone rejected our protocol version");
      if (requestedMajor_ >= 6) {
        connection_->galFallbackNeeded.store(true);
        connection_->notifyDisconnected("GAL 6.0 rejected");
      } else {
        connection_->notifyDisconnected("legacy GAL rejected");
      }
      return;
    }

    logi("version negotiated %u.%u (%s protocol)", (unsigned)major,
         (unsigned)minor,
         major >= 6 ? "modern/GAL6" : "legacy");

    try {
      bool complete = cryptor_->doHandshake();
      logi("TLS: doHandshake -> %d (0 = wants peer data)",
           (int)complete);

      auto clientHello = cryptor_->readHandshakeBuffer();
      logi("TLS: client hello %zu bytes", clientHello.size());
      sendHandshake(std::move(clientHello));
    } catch (const std::exception &e) {
      logf("TLS: handshake start failed: %s", e.what());
    }

    controlChannel_->receive(shared_from_this());
  }

  void onHandshake(const aasdk::common::DataConstBuffer &payload) override {
    ++handshakeRounds_;
    logi("TLS: peer handshake data %zu bytes (round %d)", payload.size,
         handshakeRounds_);

    try {
      cryptor_->writeHandshakeBuffer(payload);
      bool complete = cryptor_->doHandshake();
      logi("TLS: doHandshake -> %d", (int)complete);

      if (complete) {
        authenticated_ = true;
        connection_->galAuthenticated.store(true);
        aap_protobuf::service::control::message::AuthResponse auth;
        auth.set_status(aap_protobuf::shared::MessageStatus::STATUS_SUCCESS);

        auto promise = aasdk::channel::SendPromise::defer(controlStrand_);
        promise->then(
            [this]() { logi("auth complete sent; TLS session active"); },
            [](const aasdk::error::Error &e) {
              logf("auth complete failed: %s", e.what());
            });
        controlChannel_->sendAuthComplete(auth, std::move(promise));
      } else {
        auto reply = cryptor_->readHandshakeBuffer();
        logi("TLS: handshake reply %zu bytes", reply.size());
        sendHandshake(std::move(reply));
      }
    } catch (const std::exception &e) {
      logf("TLS: handshake failed: %s", e.what());
    }

    controlChannel_->receive(shared_from_this());
  }

  void onServiceDiscoveryRequest(
      const aap_protobuf::service::control::message::ServiceDiscoveryRequest
          &request) override {
    logi("service discovery request: label='%s' device='%s'",
         request.has_label_text() ? request.label_text().c_str() : "",
         request.has_device_name() ? request.device_name().c_str() : "");

    if (request.has_phone_info()) {
      const auto &info = request.phone_info();
      logi("  phone instance_id='%s' lifetime_id='%s'",
           info.has_instance_id() ? info.instance_id().c_str() : "",
           info.has_connectivity_lifetime_id()
               ? info.connectivity_lifetime_id().c_str()
               : "");
    }

    aap_protobuf::service::control::message::ServiceDiscoveryResponse response;

    auto *headUnit = response.mutable_headunit_info();
    const char *unit_id = std::getenv("OPENENTUNE_HEAD_UNIT_MODEL");
    if (!unit_id || !*unit_id) unit_id = "Entune 2.0";
    headUnit->set_make("Panasonic");
    headUnit->set_model(unit_id);
    headUnit->set_year("2013");
    headUnit->set_vehicle_id(unit_id);
    headUnit->set_head_unit_make("Panasonic");
    headUnit->set_head_unit_model("Entune");
    headUnit->set_head_unit_software_build("1");
    headUnit->set_head_unit_software_version("1.0");

    response.set_display_name("Entune");
    response.set_driver_position(
        aap_protobuf::service::control::message::DRIVER_POSITION_LEFT);
    response.set_probe_for_support(false);

    auto *ping = response.mutable_connection_configuration()
                     ->mutable_ping_configuration();
    ping->set_timeout_ms(5000);
    ping->set_interval_ms(1000);
    ping->set_high_latency_threshold_ms(3000);
    ping->set_tracked_ping_count(5);

    /* Ascending channel id order: the phone validates the list. */
    addSensorChannel(response, parkedMode_.load());
    addVideoChannel(response);
    addAudioChannel(response);
    addGuidanceChannel(response);
    addInputChannel(response);
    addMicrophoneChannel(response);
    addMediaPlaybackChannel(response);

    /*
     * Diagnostic: AA_SDP_FILE=<path> replaces the built response with a
     * raw serialized ServiceDiscoveryResponse, e.g. a DHU capture.  Used
     * to tell "our SDP is wrong" apart from "the phone is stuck".
     */
    if (const char *sdpFile = getenv("AA_SDP_FILE")) {
      FILE *f = fopen(sdpFile, "rb");
      if (f != nullptr) {
        std::string raw;
        char buf[512];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
          raw.append(buf, n);
        }
        fclose(f);
        aap_protobuf::service::control::message::ServiceDiscoveryResponse
            replacement;
        if (replacement.ParseFromString(raw)) {
          response = replacement;
          logi("SDP overridden from %s (%zu bytes)", sdpFile, raw.size());
        } else {
          logf("SDP override parse failed: %s", sdpFile);
        }
      } else {
        logf("SDP override open failed: %s", sdpFile);
      }
    }

    logi("replying with %d channels", response.channels_size());

    /* Offline cross-check against the Desktop Head Unit reference.  Only
     * do the disk write/hex formatting when explicitly debugging. */
    if (verboseLogging() || getenv("AA_DUMP_SDP") != nullptr) {
      std::string serialized;
      if (response.SerializeToString(&serialized)) {
        FILE *f = fopen("/map/sd.bin", "wb");
        if (f != nullptr) {
          fwrite(serialized.data(), 1, serialized.size(), f);
          fclose(f);
          logi("service discovery response dumped: %zu bytes",
               serialized.size());
        }

        std::string hex;
        hex.reserve(serialized.size() * 2);
        static const char kDigits[] = "0123456789abcdef";
        for (unsigned char c : serialized) {
          hex.push_back(kDigits[c >> 4]);
          hex.push_back(kDigits[c & 0x0f]);
        }
        vlogf("sdp hex: %s", hex.c_str());
      }
    }

    auto promise = aasdk::channel::SendPromise::defer(controlStrand_);
    promise->then(
        [this]() {
          logi("service discovery response sent; arming service channels");
          /*
           * The phone opens the channels it wants (ChannelOpenRequest) and
           * the head unit only answers (ChannelOpenResponse).  Every sink
           * must therefore have receive() armed as soon as the response is
           * out, otherwise the requests sit unread in the messenger queue.
           */
          openServiceChannels("service discovery");
          startPingTimer();
        },
        [](const aasdk::error::Error &e) {
          logf("service discovery response failed: %s", e.what());
        });
    controlChannel_->sendServiceDiscoveryResponse(response, std::move(promise));

    controlChannel_->receive(shared_from_this());
  }

  void onAudioFocusRequest(
      const aap_protobuf::service::control::message::AudioFocusRequest &request)
      override {
    logi("audio focus request type %d", (int)request.audio_focus_type());

    /*
     * The phone will not open any media channels until it has an answer.
     * RELEASE means "I stopped playing", so the head unit reports LOSS;
     * every other request is a gain, which is granted unconditionally.
     */
    aap_protobuf::service::control::message::AudioFocusNotification response;
    response.set_focus_state(
        request.audio_focus_type() ==
                aap_protobuf::service::control::message::AUDIO_FOCUS_RELEASE
            ? aap_protobuf::service::control::message::AUDIO_FOCUS_STATE_LOSS
            : aap_protobuf::service::control::message::AUDIO_FOCUS_STATE_GAIN);
    /*
     * The DHU sends "10 00" (unsolicited = false) explicitly.  proto2
     * omits default-valued optionals, so set it to keep the wire form
     * byte-identical to the reference.
     */
    response.set_unsolicited(false);

    auto promise = aasdk::channel::SendPromise::defer(controlStrand_);
    promise->then(
        []() { logi("audio focus response sent"); },
        [](const aasdk::error::Error &e) {
          logf("audio focus response failed: %s", e.what());
        });
    controlChannel_->sendAudioFocusResponse(response, std::move(promise));

    controlChannel_->receive(shared_from_this());
  }

  void onByeByeRequest(
      const aap_protobuf::service::control::message::ByeByeRequest &request)
      override {
    logi("phone sent bye-bye (reason %d)", (int)request.reason());

    aap_protobuf::service::control::message::ByeByeResponse response;
    auto self = shared_from_this();
    auto promise = aasdk::channel::SendPromise::defer(controlStrand_);
    promise->then(
        [this, self]() {
          logi("bye-bye response sent");
          if (!stopping_.load() && connection_) {
            connection_->notifyDisconnected("phone bye-bye");
          }
        },
        [this, self](const aasdk::error::Error &e) {
          logf("bye-bye response failed: %s", e.what());
          if (!stopping_.load() && connection_) {
            connection_->notifyDisconnected("phone bye-bye");
          }
        });
    controlChannel_->sendShutdownResponse(response, std::move(promise));
  }

  void onByeByeResponse(
      const aap_protobuf::service::control::message::ByeByeResponse &response)
      override {
    logi("phone acknowledged bye-bye");
    controlChannel_->receive(shared_from_this());
  }

  void onBatteryStatusNotification(
      const aap_protobuf::service::control::message::
          BatteryStatusNotification &notification) override {
    logi("battery status %d%%", (int)notification.battery_level());
    controlChannel_->receive(shared_from_this());
  }

  void onNavigationFocusRequest(
      const aap_protobuf::service::control::message::NavFocusRequestNotification
          &request) override {
    logi("navigation focus request %d", (int)request.focus_type());
    controlChannel_->receive(shared_from_this());
  }

  void onVoiceSessionRequest(
      const aap_protobuf::service::control::message::VoiceSessionNotification
          &request) override {
    logi("voice session notification %d", (int)request.status());
    controlChannel_->receive(shared_from_this());
  }

  void onPingRequest(
      const aap_protobuf::service::control::message::PingRequest &request)
      override {
    logi("ping request %lld", (long long)request.timestamp());

    /* The phone aborts the session if its pings go unanswered. */
    aap_protobuf::service::control::message::PingResponse response;
    response.set_timestamp(request.timestamp());

    auto promise = aasdk::channel::SendPromise::defer(controlStrand_);
    promise->then([]() {},
                  [](const aasdk::error::Error &e) {
                    logf("ping response failed: %s", e.what());
                  });
    controlChannel_->sendPingResponse(response, std::move(promise));

    controlChannel_->receive(shared_from_this());
  }

  void onPingResponse(
      const aap_protobuf::service::control::message::PingResponse &response)
      override {
    vlogf("ping response %lld", (long long)response.timestamp());
    controlChannel_->receive(shared_from_this());
  }

  void onChannelError(const aasdk::error::Error &e) override {
    logf("control channel error: %s", e.what());
    if (!stopping_.load() && connection_) {
      if (requestedMajor_ >= 6 && !authenticated_) {
        connection_->galFallbackNeeded.store(true);
      }
      connection_->notifyDisconnected("control channel error");
    }
  }

 private:
  static void addSensorChannel(
      aap_protobuf::service::control::message::ServiceDiscoveryResponse
          &response,
      bool parkedMode) {
    auto *channel = response.add_channels();
    channel->set_id(
        static_cast<int32_t>(aasdk::messenger::ChannelId::SENSOR));

    auto *sensor = channel->mutable_sensor_source_service();
    if (parkedMode) {
      sensor->add_sensors()->set_sensor_type(
          aap_protobuf::service::sensorsource::message::SENSOR_SPEED);
      sensor->add_sensors()->set_sensor_type(
          aap_protobuf::service::sensorsource::message::SENSOR_PARKING_BRAKE);
      sensor->add_sensors()->set_sensor_type(
          aap_protobuf::service::sensorsource::message::SENSOR_GEAR);
    }
    sensor->add_sensors()->set_sensor_type(
        aap_protobuf::service::sensorsource::message::SENSOR_NIGHT_MODE);
    sensor->add_sensors()->set_sensor_type(
        aap_protobuf::service::sensorsource::message::SENSOR_DRIVING_STATUS_DATA);
  }

  static void addAudioChannel(
      aap_protobuf::service::control::message::ServiceDiscoveryResponse
          &response) {
    auto *channel = response.add_channels();
    channel->set_id(static_cast<int32_t>(
        aasdk::messenger::ChannelId::MEDIA_SINK_MEDIA_AUDIO));

    auto *sink = channel->mutable_media_sink_service();
    sink->set_available_type(
        aap_protobuf::service::media::shared::message::MEDIA_CODEC_AUDIO_PCM);
    sink->set_audio_type(
        aap_protobuf::service::media::sink::message::AUDIO_STREAM_MEDIA);

    auto *audio = sink->add_audio_configs();
    audio->set_sampling_rate(48000);
    audio->set_number_of_bits(16);
    audio->set_number_of_channels(2);
  }

  static void addGuidanceChannel(
      aap_protobuf::service::control::message::ServiceDiscoveryResponse
          &response) {
    auto *channel = response.add_channels();
    channel->set_id(static_cast<int32_t>(
        aasdk::messenger::ChannelId::MEDIA_SINK_GUIDANCE_AUDIO));

    auto *sink = channel->mutable_media_sink_service();
    sink->set_available_type(
        aap_protobuf::service::media::shared::message::MEDIA_CODEC_AUDIO_PCM);
    sink->set_audio_type(
        aap_protobuf::service::media::sink::message::AUDIO_STREAM_GUIDANCE);

    auto *audio = sink->add_audio_configs();
    audio->set_sampling_rate(16000);
    audio->set_number_of_bits(16);
    audio->set_number_of_channels(1);

    auto *audio48 = sink->add_audio_configs();
    audio48->set_sampling_rate(48000);
    audio48->set_number_of_bits(16);
    audio48->set_number_of_channels(1);
  }

  static void addVideoChannel(
      aap_protobuf::service::control::message::ServiceDiscoveryResponse
          &response) {
    auto *channel = response.add_channels();
    channel->set_id(
        static_cast<int32_t>(aasdk::messenger::ChannelId::MEDIA_SINK_VIDEO));

    /*
     * Mirror the Desktop Head Unit's main-display video channel.  The
     * DHU leaves MediaSinkService.available_type unset and describes the
     * codec in VideoConfiguration.video_codec_type instead; it also sends
     * the full geometry (margins, viewing distance, aspect ratio) and a
     * ui_config.  A channel carrying only resolution/frame_rate/density
     * is accepted into the SDP but the phone never starts projection on
     * it.
     */
    auto *sink = channel->mutable_media_sink_service();

    auto *video = sink->add_video_configs();
    video->set_codec_resolution(
        aap_protobuf::service::media::sink::message::VIDEO_800x480);
    video->set_frame_rate(
        aap_protobuf::service::media::sink::message::VIDEO_FPS_30);
    video->set_width_margin(0);
    video->set_height_margin(0);
    video->set_density(kDensity);
    video->set_viewing_distance(500);
    video->set_pixel_aspect_ratio_e4(10000);
    video->set_real_density(kDensity);
    video->set_video_codec_type(
        aap_protobuf::service::media::shared::message::MEDIA_CODEC_VIDEO_H264_BP);

    auto *ui = video->mutable_ui_config();
    ui->mutable_margins();  /* top/bottom/left/right all zero */
    ui->set_ui_theme(
        aap_protobuf::service::media::shared::message::UI_THEME_AUTOMATIC);

    sink->set_display_id(0);
    sink->set_display_type(
        aap_protobuf::service::media::sink::message::DISPLAY_TYPE_MAIN);
  }

  static void addInputChannel(
      aap_protobuf::service::control::message::ServiceDiscoveryResponse
          &response) {
    auto *channel = response.add_channels();
    channel->set_id(
        static_cast<int32_t>(aasdk::messenger::ChannelId::INPUT_SOURCE));

    auto *input = channel->mutable_input_source_service();

    /*
     * Android key codes the head unit can handle.  The phone only sends
     * keys from this list, so it must cover everything the UI needs:
     * home, back, the d-pad, search, and the media transport keys.
     */
    static const int32_t kKeycodes[] = {
        3,  4,  19, 20, 21, 22, 23, 84, 85, 87, 88,
        65536, 65537, 65538, 65539, 65540, 65541, 65542, 65543};
    for (int32_t code : kKeycodes) {
      input->add_keycodes_supported(code);
    }

    auto *touch = input->add_touchscreen();
    touch->set_width(kDisplayWidth);
    touch->set_height(kDisplayHeight);
    touch->set_type(
        aap_protobuf::service::inputsource::message::CAPACITIVE);
    touch->set_is_secondary(false);

    /*
     * The input source must name the display it drives.  The DHU sets
     * display_id on both the video and the input channel; without the
     * pairing the phone has no touch surface for the projection and
     * never opens the media channels.
     */
    input->set_display_id(0);
  }

  /*
   * Microphone source (ChannelId::MEDIA_SOURCE_MICROPHONE).
   *
   * Not optional: the phone refuses to begin projection when the head
   * unit advertises no microphone.  16 kHz mono PCM is what the phone
   * asks for by default.
   */
  static void addMicrophoneChannel(
      aap_protobuf::service::control::message::ServiceDiscoveryResponse
          &response) {
    auto *channel = response.add_channels();
    channel->set_id(static_cast<int32_t>(
        aasdk::messenger::ChannelId::MEDIA_SOURCE_MICROPHONE));

    auto *mic = channel->mutable_media_source_service();
    mic->set_available_type(
        aap_protobuf::service::media::shared::message::MEDIA_CODEC_AUDIO_PCM);

    auto *config = mic->mutable_audio_config();
    config->set_sampling_rate(16000);
    config->set_number_of_bits(16);
    config->set_number_of_channels(1);
  }

  /*
   * Media playback status (ChannelId::MEDIA_PLAYBACK_STATUS).
   *
   * Also required before projection starts.  The service message is
   * empty; the channel exists so the phone can publish metadata.
   */
  static void addMediaPlaybackChannel(
      aap_protobuf::service::control::message::ServiceDiscoveryResponse
          &response) {
    auto *channel = response.add_channels();
    channel->set_id(static_cast<int32_t>(
        aasdk::messenger::ChannelId::MEDIA_PLAYBACK_STATUS));
    channel->mutable_media_playback_service();
  }

  void openServiceChannels(const char *reason) {
    if (channelsOpened_) {
      return;
    }
    channelsOpened_ = true;
    logi("opening service channels (%s)", reason);
    sensorSource_->start();
    videoSink_->start();
    audioSink_->start();
    guidanceSink_->start();
    inputSource_->start();
    if (touchCommands_) {
      touchCommands_->start();
    } else {
      attachTouch();
    }
    microphoneSource_->start();
    mediaPlayback_->start();
  }

  /*
   * The DHU pings the phone once per second for the whole session (43
   * PingRequests in the reference capture).  The phone answers each one
   * with a PingResponse.  We mirror that cadence: it keeps the phone's
   * connection-health monitor happy and gives us a liveness signal even
   * when no video is flowing.
   */
  void startPingTimer() {
    if (pingRunning_) {
      return;
    }
    pingRunning_ = true;
    schedulePing();
  }

  void schedulePing() {
    pingTimer_.expires_from_now(boost::posix_time::seconds(1));
    pingTimer_.async_wait(controlStrand_.wrap(
        [this, self = shared_from_this()](const boost::system::error_code &ec) {
          if (ec) {
            return;
          }
          sendPing();
          schedulePing();
        }));
  }

  void sendPing() {
    aap_protobuf::service::control::message::PingRequest request;
    request.set_timestamp(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch())
            .count());
    request.set_bug_report(false);

    auto promise = aasdk::channel::SendPromise::defer(controlStrand_);
    promise->then([]() {},
                  [](const aasdk::error::Error &e) {
                    logf("ping request failed: %s", e.what());
                  });
    controlChannel_->sendPingRequest(request, std::move(promise));
  }

  void sendVersionRequest() {
    versionTimer_.expires_from_now(boost::posix_time::milliseconds(3000));
    auto self = shared_from_this();
    versionTimer_.async_wait(controlStrand_.wrap(
        [self](const boost::system::error_code &ec) {
          if (ec || self->versionAnswered_) return;
          logf("version response timeout (requested %u.%u)",
               (unsigned)self->requestedMajor_,
               (unsigned)self->requestedMinor_);
          if (self->requestedMajor_ >= 6) {
            self->connection_->galFallbackNeeded.store(true);
          }
          self->connection_->notifyDisconnected("version response timeout");
        }));

    auto promise = aasdk::channel::SendPromise::defer(controlStrand_);
    promise->then(
        [this]() { logi("version request sent"); },
        [](const aasdk::error::Error &e) {
          logf("version request failed: %s", e.what());
        });
    controlChannel_->sendVersionRequest(std::move(promise));
  }

  void sendHandshake(aasdk::common::Data buffer) {
    auto promise = aasdk::channel::SendPromise::defer(controlStrand_);
    promise->then(
        []() { logi("TLS: handshake message sent"); },
        [](const aasdk::error::Error &e) {
          logf("TLS: handshake send failed: %s", e.what());
        });
    controlChannel_->sendHandshake(std::move(buffer), std::move(promise));
  }

  void doShutdownIo() {
    versionTimer_.cancel();
    if (pingRunning_) {
      pingTimer_.cancel();
      pingRunning_ = false;
    }
    if (touchCommands_) {
      touchCommands_->stop();
    }
    if (videoSink_) {
      videoSink_->stop();
    }
    if (audioSink_) {
      audioSink_->stop();
    }
    if (guidanceSink_) {
      guidanceSink_->stop();
    }
    if (microphoneSource_) {
      microphoneSource_->stop();
    }
    if (sensorSource_) {
      sensorSource_->stop();
    }
    if (transport_) {
      transport_->stop();
    }
    if (messenger_) {
      messenger_->stop();
    }
  }

  aasdk::usb::IUSBWrapper &usbWrapper_;
  boost::asio::io_service &ioService_;
  std::shared_ptr<ConnectionState> connection_;
  std::shared_ptr<openentune::PlatformClient> platform_;
  std::atomic<bool> stopping_{false};
  std::atomic<bool> parkedMode_{false};
  bool touchAttached_ = false;
  boost::asio::io_service::strand controlStrand_;
  boost::asio::io_service::strand sensorStrand_;
  boost::asio::io_service::strand videoStrand_;
  boost::asio::io_service::strand audioStrand_;
  boost::asio::io_service::strand guidanceStrand_;
  boost::asio::io_service::strand inputStrand_;
  boost::asio::io_service::strand microphoneStrand_;
  boost::asio::io_service::strand playbackStrand_;

  /* Kept alive for as long as aoapDevice_ points into it. */
  aasdk::usb::ConfigDescriptorHandle configDescriptor_;
  aasdk::usb::IAOAPDevice::Pointer aoapDevice_;
  aasdk::transport::ITransport::Pointer transport_;
  aasdk::messenger::ICryptor::Pointer cryptor_;
  aasdk::messenger::IMessenger::Pointer messenger_;
  aasdk::channel::control::IControlServiceChannel::Pointer controlChannel_;

  std::shared_ptr<SensorSource> sensorSource_;
  std::shared_ptr<VideoSink> videoSink_;
  std::shared_ptr<AudioSink> audioSink_;
  std::shared_ptr<AudioSink> guidanceSink_;
  std::shared_ptr<InputSource> inputSource_;
  std::shared_ptr<TouchCommandFile> touchCommands_;
  std::shared_ptr<MicrophoneSource> microphoneSource_;
  std::shared_ptr<MediaPlayback> mediaPlayback_;

  boost::asio::deadline_timer pingTimer_;
  bool pingRunning_ = false;
  boost::asio::deadline_timer versionTimer_;
  bool versionAnswered_ = false;
  bool authenticated_ = false;
  bool legacyGal_ = false;
  uint16_t requestedMajor_ = 1;
  uint16_t requestedMinor_ = 6;

  int handshakeRounds_;
  bool channelsOpened_ = false;
};

/*
 * `aa-app reset` drops a phone that is stuck in accessory mode.
 *
 * When a previous session is killed, the phone can stay enumerated as
 * 18d1:2d00 with its Android Auto stack already torn down.  Opening that
 * device yields USBD_STATUS_DEV_NOANSWER on every transfer and the phone
 * never returns to normal mode on its own.  A USB reset makes it
 * re-enumerate as 18d1:4ee1 so the accessory query chain can run again.
 */
static int resetStaleAccessory() {
  libusb_context *context = nullptr;
  if (libusb_init(&context) != 0) {
    return 1;
  }

  libusb_device **list = nullptr;
  ssize_t count = libusb_get_device_list(context, &list);
  int reset = 0;

  for (ssize_t i = 0; i < count; ++i) {
    libusb_device_descriptor desc;
    if (libusb_get_device_descriptor(list[i], &desc) != 0) {
      continue;
    }
    if (desc.idVendor != 0x18d1 ||
        (desc.idProduct != 0x2d00 && desc.idProduct != 0x2d01)) {
      continue;
    }

    libusb_device_handle *handle = nullptr;
    if (libusb_open(list[i], &handle) != 0) {
      logf("reset: cannot open %04x:%04x", desc.idVendor, desc.idProduct);
      continue;
    }
    logf("reset: %04x:%04x -> %d", desc.idVendor, desc.idProduct,
         libusb_reset_device(handle));
    libusb_close(handle);
    ++reset;
  }

  if (list != nullptr) {
    libusb_free_device_list(list, 1);
  }
  libusb_exit(context);

  logf("reset: %d accessory device(s)", reset);
  return reset == 0 ? 2 : 0;
}

/*
 * Tracks the active session's USB device so a physical unplug (the libusb
 * DEVICE_LEFT hotplug event, delivered on the libusbdi event thread) can
 * promptly tear the session down and restore the native UI.
 */
struct HotplugBridge {
  std::mutex mutex;
  libusb_device *activeDevice = nullptr;
  std::shared_ptr<ConnectionState> activeConnection;
};

static HotplugBridge g_hotplug;

static int onHotplugLeft(libusb_context *, libusb_device *device,
                         libusb_hotplug_event event, void *) {
  if (event != LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT) {
    return 0;
  }
  std::shared_ptr<ConnectionState> connection;
  {
    std::lock_guard<std::mutex> lock(g_hotplug.mutex);
    if (g_hotplug.activeDevice == device) {
      connection = g_hotplug.activeConnection;
      g_hotplug.activeDevice = nullptr;
      g_hotplug.activeConnection.reset();
    }
  }
  if (connection) {
    logi("usb: active phone disconnected");
    connection->notifyDisconnected("USB device removed");
  }
  return 0;
}

struct HubDelivery {
  std::mutex mutex;
  std::condition_variable cv;
  aasdk::usb::DeviceHandle handle;
  bool haveHandle = false;
  bool aborted = false;
  std::string error;
};

struct RetiredSession {
  std::shared_ptr<Session> session;
  std::chrono::steady_clock::time_point retiredAt;
};

std::mutex g_callbackMutex;
std::weak_ptr<Session> g_callbackSession;

static std::shared_ptr<Session> currentSessionForPlatform() {
  std::lock_guard<std::mutex> lock(g_callbackMutex);
  return g_callbackSession.lock();
}

int main(int argc, char **argv) {
  openentune_log_init(0);
  if (argc > 1 && strcmp(argv[1], "reset") == 0) {
    return resetStaleAccessory();
  }

  signal(SIGINT, onSignal);
  signal(SIGTERM, onSignal);
  signal(SIGUSR2, onResumeSignal);

  /*
   * AA_LOG_DEBUG=1 turns on aasdk's own debug logging.  The messenger
   * then prints one line per received message with its channel id, which
   * is how we tell "the phone stopped sending video" apart from "we
   * stopped reading it".
   */
  {
    auto &logger = aasdk::common::ModernLogger::getInstance();
    if (getenv("AA_LOG_DEBUG") != nullptr) {
      logger.setLevel(aasdk::common::LogLevel::DEBUG);
    } else if (getenv("AA_VERBOSE") != nullptr ||
               openentune_log_enabled(OPENENTUNE_LOG_INFO)) {
      logger.setLevel(aasdk::common::LogLevel::INFO);
    } else {
      logger.setLevel(aasdk::common::LogLevel::WARN);
    }
  }

  libusb_context *context = nullptr;
  int result = libusb_init(&context);
  if (result != 0) {
    logf("libusb_init failed: %d", result);
    return 1;
  }
  logi("libusb initialised");

  auto platform = std::make_shared<openentune::PlatformClient>();
  platform->setTouchCallback([](int x, int y, int action) {
    auto session = currentSessionForPlatform();
    if (session) session->onPlatformTouch(x, y, action);
  });
  platform->setFocusCallback([](bool projected) {
    auto session = currentSessionForPlatform();
    if (session) session->onPlatformFocus(projected);
  });
  platform->setVideoDoneCallback([](uint32_t) {
    auto session = currentSessionForPlatform();
    if (session) session->onPlatformVideoDone();
  });
  platform->setParkedModeCallback([](bool enabled) {
    logi("platform: parked mode %s", enabled ? "on" : "off");
    auto session = currentSessionForPlatform();
    if (session) session->onPlatformParkedMode(enabled);
  });
  platform->setDisconnectCallback([]() {
    logf("platform: daemon connection lost; stopping");
    g_running.store(false);
  });
  if (!platform->connect("android-auto", 5000)) {
    logf("platform: could not connect to openentuned");
    libusb_exit(context);
    return 1;
  }
  logi("platform: connected to openentuned");

  libusb_hotplug_callback_handle leftCallback = 0;
  int hotplugResult = libusb_hotplug_register_callback(
      context, LIBUSB_HOTPLUG_EVENT_DEVICE_LEFT, LIBUSB_HOTPLUG_NO_FLAGS,
      0x18D1, LIBUSB_HOTPLUG_MATCH_ANY, LIBUSB_HOTPLUG_MATCH_ANY,
      &onHotplugLeft, nullptr, &leftCallback);
  if (hotplugResult != LIBUSB_SUCCESS) {
    logf("usb: device-left hotplug registration failed: %d", hotplugResult);
    leftCallback = 0;
  }

  aasdk::usb::USBWrapper usbWrapper(context);
  boost::asio::io_service ioService;

  aasdk::usb::AccessoryModeQueryFactory queryFactory(usbWrapper, ioService);
  aasdk::usb::AccessoryModeQueryChainFactory queryChainFactory(
      usbWrapper, ioService, queryFactory);

  auto hub = std::make_shared<aasdk::usb::USBHub>(usbWrapper, ioService,
                                                  queryChainFactory);

  /* URB completions are delivered from libusb_handle_events(). */
  std::thread usbThread([context]() {
    while (g_usbRunning.load()) {
      int rc = libusb_handle_events(context);
      if (rc != 0 && g_usbRunning.load()) {
        logf("libusb_handle_events: %d", rc);
      }
    }
  });

  /* Keeps ioService::run() alive across phone disconnect/reconnect cycles. */
  auto work = std::make_shared<boost::asio::io_service::work>(ioService);
  std::thread asioThread([&ioService]() {
    try {
      ioService.run();
    } catch (const std::exception &e) {
      logf("io_service terminated: %s", e.what());
    }
  });

  auto armHub = [&](const std::shared_ptr<HubDelivery> &delivery) {
    auto hubPromise = aasdk::usb::IUSBHub::Promise::defer(ioService);
    hubPromise->then(
        [delivery](aasdk::usb::DeviceHandle handle) {
          std::lock_guard<std::mutex> lock(delivery->mutex);
          if (!delivery->aborted) {
            delivery->handle = std::move(handle);
            delivery->haveHandle = true;
          }
          delivery->cv.notify_all();
        },
        [delivery](const aasdk::error::Error &e) {
          std::lock_guard<std::mutex> lock(delivery->mutex);
          delivery->aborted = true;
          delivery->error = e.what();
          delivery->cv.notify_all();
        });
    hub->start(std::move(hubPromise));
  };

  std::vector<RetiredSession> retired;
  auto pruneRetired = [&](bool force) {
    const auto now = std::chrono::steady_clock::now();
    for (auto it = retired.begin(); it != retired.end();) {
      const bool aged =
          now - it->retiredAt >= std::chrono::milliseconds(750);
      if (it->session.use_count() == 1 && (force || aged)) {
        it = retired.erase(it);
      } else {
        ++it;
      }
    }
  };

  auto clearActiveConnection =
      [](const std::shared_ptr<ConnectionState> &connection) {
        std::lock_guard<std::mutex> lock(g_hotplug.mutex);
        if (g_hotplug.activeConnection == connection) {
          g_hotplug.activeDevice = nullptr;
          g_hotplug.activeConnection.reset();
        }
      };

  std::shared_ptr<Session> session;
  std::shared_ptr<ConnectionState> connection;
  bool legacyGalFallback = false;
  uint64_t seenProjectionRevision = 0;
  auto delivery = std::make_shared<HubDelivery>();

  armHub(delivery);
  logi("waiting for an Android Auto phone on the USB port");

  while (g_running.load()) {
    pruneRetired(false);

    if (g_resumeRequested) {
      g_resumeRequested = 0;
      if (session) {
        logi("resume: projected focus requested (SIGUSR2)");
        session->requestProjectedFocus();
      } else {
        logf("resume: SIGUSR2 with no active Android Auto session");
      }
    }

    if (session) {
      bool disconnected = false;
      bool projectionChanged = false;
      bool projected = false;
      std::string reason;
      std::string projectionReason;
      {
        std::unique_lock<std::mutex> lock(connection->mutex);
        connection->cv.wait_for(
            lock, std::chrono::milliseconds(200), [&]() {
              return connection->disconnected || !g_running.load() ||
                     connection->projectionRevision != seenProjectionRevision;
            });
        if (connection->disconnected) {
          disconnected = true;
          reason = connection->reason;
        }
        if (connection->projectionRevision != seenProjectionRevision) {
          seenProjectionRevision = connection->projectionRevision;
          projectionChanged = true;
          projected = connection->projectionActive;
          projectionReason = connection->projectionReason;
        }
      }
      if (!g_running.load()) {
        break;
      }
      if (disconnected) {
        logi("session: phone disconnected (%s)",
             reason.empty() ? "unknown" : reason.c_str());
        if (reason == "USB device removed") {
          /* A physical unplug/replug gets a fresh GAL attempt. */
          legacyGalFallback = false;
        } else if (connection->galFallbackNeeded.load()) {
          legacyGalFallback = true;
          logf("session: retrying this phone with GAL 1.6 fallback");
        } else if (connection->galAuthenticated.load()) {
          legacyGalFallback = false;
        } else if (connection->galRequestedNew.load()) {
          legacyGalFallback = true;
          logf("session: GAL 6.0 session ended before auth; retrying with 1.6 fallback");
        }
        clearActiveConnection(connection);
        {
          std::lock_guard<std::mutex> lock(g_callbackMutex);
          g_callbackSession.reset();
        }
        session->beginShutdown();
        logi("session: native UI and touch restored");
        session->shutdownIo();
        logi("session: I/O stopped; waiting for next phone");

        retired.push_back({session, std::chrono::steady_clock::now()});
        session.reset();
        connection.reset();
        seenProjectionRevision = 0;

        /*
         * Let the io-usb DEVICE_LEFT event mark the removed device before
         * re-arming: an unplug often surfaces first as a bulk transfer error,
         * and immediate LIBUSB_HOTPLUG_ENUMERATE would otherwise re-open the
         * dying device for a doomed handshake.
         */
        std::this_thread::sleep_for(std::chrono::milliseconds(250));

        /* Re-register the hub watcher (LIBUSB_HOTPLUG_ENUMERATE catches a
         * phone that was already plugged back in while we were tearing
         * down). */
        hub->cancel();
        delivery = std::make_shared<HubDelivery>();
        armHub(delivery);
        logi("waiting for an Android Auto phone on the USB port");
        continue;
      }
      if (projectionChanged) {
        if (projected) {
          logi("session: projection active (%s)", projectionReason.c_str());
          session->resumeProjectionUi();
        } else {
          logi("session: projection suspended (%s)",
               projectionReason.c_str());
          session->suspendProjectionUi();
        }
      }
      continue;
    }

    aasdk::usb::DeviceHandle handle;
    bool gotHandle = false;
    bool aborted = false;
    std::string hubError;
    {
      std::unique_lock<std::mutex> lock(delivery->mutex);
      delivery->cv.wait_for(lock, std::chrono::milliseconds(200),
                            [&]() {
                              return delivery->haveHandle ||
                                     delivery->aborted || !g_running.load();
                            });
      if (delivery->haveHandle) {
        handle = std::move(delivery->handle);
        delivery->haveHandle = false;
        gotHandle = true;
      } else if (delivery->aborted) {
        aborted = true;
        hubError = delivery->error;
        delivery->aborted = false;
      }
    }
    if (!g_running.load()) {
      break;
    }
    if (aborted) {
      logi("hub: no device: %s", hubError.c_str());
      hub->cancel();
      delivery = std::make_shared<HubDelivery>();
      armHub(delivery);
      continue;
    }
    if (!gotHandle) {
      continue;
    }

    auto newConnection = std::make_shared<ConnectionState>();
    libusb_device *device = usbWrapper.getDevice(handle);
    bool vanished = false;
    {
      std::lock_guard<std::mutex> lock(g_hotplug.mutex);
      if (device == nullptr || libusb_device_is_removed(device)) {
        vanished = true;
      } else {
        g_hotplug.activeDevice = device;
        g_hotplug.activeConnection = newConnection;
      }
    }
    if (vanished) {
      logf("usb: device vanished before session start");
      hub->cancel();
      delivery = std::make_shared<HubDelivery>();
      armHub(delivery);
      continue;
    }

    logi("hub: AOAP device ready");
    auto newSession = std::make_shared<Session>(
        usbWrapper, ioService, newConnection, platform);
    if (!newSession->start(std::move(handle), legacyGalFallback)) {
      logf("session: setup failed; retrying USB discovery");
      clearActiveConnection(newConnection);
      newSession->beginShutdown();
      newSession->shutdownIo();
      retired.push_back(
          {newSession, std::chrono::steady_clock::now()});
      newSession.reset();
      std::this_thread::sleep_for(std::chrono::milliseconds(500));
      hub->cancel();
      delivery = std::make_shared<HubDelivery>();
      armHub(delivery);
      continue;
    }

    session = std::move(newSession);
    connection = std::move(newConnection);
    seenProjectionRevision = 0;
    {
      std::lock_guard<std::mutex> lock(g_callbackMutex);
      g_callbackSession = session;
    }
  }

  logi("shutting down");
  {
    std::lock_guard<std::mutex> lock(g_callbackMutex);
    g_callbackSession.reset();
  }
  if (session) {
    clearActiveConnection(connection);
    session->beginShutdown();
    logi("shutdown: input stopped");
    session->shutdownIo();
    logi("shutdown: session I/O stopped");
    retired.push_back({session, std::chrono::steady_clock::now()});
    session.reset();
    connection.reset();
  }

  hub->cancel();
  {
    std::mutex m;
    std::condition_variable cv;
    bool done = false;
    ioService.post([&m, &cv, &done]() {
      {
        std::lock_guard<std::mutex> lock(m);
        done = true;
      }
      cv.notify_all();
    });
    std::unique_lock<std::mutex> lock(m);
    cv.wait_for(lock, std::chrono::seconds(2), [&done]() { return done; });
  }
  logi("shutdown: hub cancelled");

  /* Let cancelled bulk transfers complete and release their handles while
   * both the asio and libusb event threads are still running. */
  for (int i = 0; i < 100; ++i) {
    pruneRetired(true);
    if (retired.empty()) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(500));

  work.reset();
  logi("shutdown: work reset");
  ioService.stop();
  logi("shutdown: io_service stopped");

  asioThread.join();
  logi("shutdown: asio thread joined");

  /* Execute any handlers still queued in the stopped io_service so their
   * captured USB handles are released before libusb_exit(). */
  ioService.reset();
  while (ioService.poll() > 0) {
  }

  g_usbRunning.store(false);
  usbThread.join();
  logi("shutdown: usb thread joined");

  retired.clear();
  hub.reset();
  logi("shutdown: hub reset");
  if (leftCallback != 0) {
    libusb_hotplug_deregister_callback(context, leftCallback);
  }
  libusb_exit(context);
  logi("shutdown: libusb exited");
  platform->close();
  logi("shutdown: platform disconnected");

  logi("done");
  return 0;
}