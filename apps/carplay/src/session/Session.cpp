/* cp-app: projection session orchestration for wired CarPlay.
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * The session connects to openentuned as a PlatformClient, starts the
 * AirPlay receiver with media/input hooks, and keeps the platform session
 * alive until signalled or disconnected.  USB enumeration / lockdown / iAP2
 * start-up will call into the same stack once the raw usbdi transport is
 * attached.
 */
#include "session/Session.hpp"

#include <chrono>
#include <thread>

#include "core/Compat.h"
#include "input/TouchInput.hpp"
#include "media/audio/AudioReceiver.hpp"
#include "media/mic/MicSender.hpp"
#include "media/video/VideoReceiver.hpp"
#include "mfi/MfiChip.h"
#include "platform/PlatformBridge.hpp"
#include "util/Log.hpp"

namespace openentune {
namespace carplay {

Session::Session(PlatformBridge &platform)
    : platform_(platform),
      video_(new VideoReceiver(platform)),
      audio_(new AudioReceiver(platform)),
      mic_(new MicSender()),
      touch_(new TouchInput(platform)) {}

Session::~Session() = default;

int Session::hookStreamOpen(void *ctx, int type, const char *audioType,
                            unsigned long long format,
                            unsigned long long connection,
                            const unsigned char key[32],
                            unsigned short *dataPort,
                            unsigned short *controlPort) {
  auto *self = static_cast<Session *>(ctx);
  if (type == 110) {
    self->video_->setKey(key);
    return self->video_->start(dataPort) ? 0 : -1;
  }
  if (type >= 100 && type <= 102) {
    return self->audio_->open(type, audioType, format,
                              (unsigned char)connection, key, dataPort,
                              controlPort)
               ? 0
               : -1;
  }
  return -1;
}

void Session::hookStreamControl(void *ctx, int type,
                                unsigned short controlPort) {
  static_cast<Session *>(ctx)->audio_->setControlPort(type, controlPort);
}

void Session::hookStreamClose(void *ctx, int type) {
  auto *self = static_cast<Session *>(ctx);
  if (type == -1) {
    self->video_->stop();
    self->audio_->close(-1);
  } else if (type == 110) {
    self->video_->stop();
  } else if (type >= 100 && type <= 102) {
    self->audio_->close(type);
  }
}

int Session::hookMicStart(void *ctx, const net_addr *to,
                          const unsigned char key[32], int codec, int rate,
                          int channels, int payloadType, int framesPerPacket) {
  auto *self = static_cast<Session *>(ctx);
  if (!self->mic_->start(*to, key, codec, rate, channels, payloadType,
                         framesPerPacket))
    return -1;
  // Platform Sound.exe/ECNR capture supplies 16 kHz mono PCM via the callback.
  if (self->platform_.micOpen(3000) != 0) {
    cpLog("mic: platform microphone open failed");
    self->mic_->stop();
    return -1;
  }
  return 0;
}

void Session::hookMicStop(void *ctx) {
  auto *self = static_cast<Session *>(ctx);
  self->mic_->stop();
  self->platform_.micClose();
}

int Session::run(std::atomic<bool> &stop) {
  if (!platform_.connect(3000)) {
    cpLog("could not connect to openentuned");
    return 1;
  }
  cpLog("connected to openentuned as cp-app");
  cpCompatInit();
  g_stop = 0;

  hooks_.ctx = this;
  hooks_.stream_open = &Session::hookStreamOpen;
  hooks_.stream_control = &Session::hookStreamControl;
  hooks_.stream_close = &Session::hookStreamClose;
  hooks_.mic_start = &Session::hookMicStart;
  hooks_.mic_stop = &Session::hookMicStop;

  platform_.setMicCallback(
      [this](const uint8_t *data, size_t size) { mic_->feed(data, size); });
  touch_->bind();
  video_->setKeyFrameRequest([]() { airplay_key_frame(); });
  platform_.setDisconnectCallback(
      []() { cpLog("platform daemon disconnected"); });

  platform_.sendProjectionState(true);
  platform_.touchAttach(false, 1000);
  if (airplay_start(AIRPLAY_PORT, &hooks_) != 0) {
    cpLog("airplay receiver could not start");
  }

  while (!stop.load() && platform_.connected()) {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
  }

  g_stop = 1;
  airplay_stop();
  mic_->stop();
  platform_.micClose();
  touch_->unbind();
  video_->stop();
  audio_->close(-1);
  mfi_shutdown();
  platform_.touchDetach();
  platform_.sendProjectionState(false);
  platform_.close();
  cpLog("session stopped");
  return 0;
}

}  // namespace carplay
}  // namespace openentune
