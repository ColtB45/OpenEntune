#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "openentune/IpcProtocol.hpp"

namespace openentune {

// Client side of the platform daemon IPC.  App code uses this instead of
// touching ACUA, QNX Screen, ALSA, or Sound.exe directly.  Messages are
// queued to a dedicated writer thread; the reader thread dispatches
// callbacks and wakes synchronous control/microphone waiters.
class PlatformClient {
 public:
  using TouchCallback = std::function<void(int x, int y, int action)>;
  using FocusCallback = std::function<void(bool projected)>;
  using VideoDoneCallback = std::function<void(uint32_t id)>;
  using MicDataCallback = std::function<void(const uint8_t *data, size_t size)>;
  using ParkedModeCallback = std::function<void(bool enabled)>;
  using DisconnectCallback = std::function<void()>;

  PlatformClient();
  ~PlatformClient();
  PlatformClient(const PlatformClient &) = delete;
  PlatformClient &operator=(const PlatformClient &) = delete;

  // Connect to the daemon socket (or $OPENENTUNE_SOCKET).  Retries until
  // timeoutMs.  Returns false if the daemon is unavailable.
  bool connect(const char *appId, int timeoutMs = 3000);
  void close();
  bool connected() const { return connected_.load(); }

  void setTouchCallback(TouchCallback cb);
  void setFocusCallback(FocusCallback cb);
  void setVideoDoneCallback(VideoDoneCallback cb);
  void setMicCallback(MicDataCallback cb);
  void setParkedModeCallback(ParkedModeCallback cb);
  void setDisconnectCallback(DisconnectCallback cb);

  // Platform menu setting.  Unknown/off until the daemon delivers its
  // persisted value, which it sends before MsgHelloAck.
  bool parkedMode() const { return parkedMode_.load(); }

  // Video data plane.  sendVideoPacket allocates and returns a packet id
  // that the daemon reports back via onVideoDone after it decoded/posted
  // the packet.
  uint32_t sendVideoPacket(uint32_t kind, uint64_t timestamp,
                           const uint8_t *data, size_t size);
  uint32_t videoControl(uint32_t kind);
  bool waitVideoControl(uint32_t seq, int timeoutMs = 2000);

  void sendProjectionState(bool active);
  uint32_t touchAttach(bool wait = false, int timeoutMs = 1000);
  bool touchDetach(int timeoutMs = 1000);

  // Audio playback: stream is AudioStreamMedia/Guidance, data is interleaved
  // little-endian S16 PCM.  Non-blocking; drops audio if the outgoing queue
  // is saturated.
  void sendAudio(uint32_t stream, uint32_t rate, uint32_t channels,
                 const uint8_t *data, size_t size);
  void resetAudio(uint32_t stream);

  // Microphone capture request.  Returns status 0=ok, 1=failure, -1=timeout.
  int micOpen(int timeoutMs = 3000);
  void micClose();

 private:
  struct OutFrame {
    uint16_t type;
    uint32_t seq;
    std::vector<uint8_t> payload;
    bool droppable;
  };

  void writerLoop();
  void readerLoop();
  void enqueue(uint16_t type, uint32_t seq, std::vector<uint8_t> payload,
               bool droppable = false);
  void handleFrame(uint16_t type, uint32_t seq, const uint8_t *data,
                   uint32_t length);
  bool sendRaw(uint16_t type, uint32_t seq, const void *data, size_t length,
               bool droppable = false);
  bool waitAck(uint32_t seq, int timeoutMs);
  void markDisconnected();

  int fd_ = -1;
  std::atomic<bool> connected_{false};
  std::atomic<bool> quit_{false};
  std::thread writer_;
  std::thread reader_;

  std::mutex outMutex_;
  std::condition_variable outCv_;
  std::deque<OutFrame> outQueue_;
  size_t outBytes_ = 0;
  static constexpr size_t kMaxAudioQueueBytes = 512u * 1024u;

  std::mutex cbMutex_;
  TouchCallback touchCb_;
  FocusCallback focusCb_;
  VideoDoneCallback videoDoneCb_;
  MicDataCallback micCb_;
  ParkedModeCallback parkedModeCb_;
  DisconnectCallback disconnectCb_;
  std::atomic<bool> parkedMode_{false};

  std::mutex waitMutex_;
  std::condition_variable waitCv_;
  std::set<uint32_t> ackSeqs_;
  std::set<uint32_t> ctrlSeqs_;
  struct MicReply { bool ready = false; int status = -1; };
  std::map<uint32_t, MicReply> micReplies_;  // Only outstanding calls
  std::atomic<uint32_t> nextSeq_{1};
  std::atomic<uint32_t> nextVideoId_{1};
  bool helloAcked_ = false;
};

}  // namespace openentune
