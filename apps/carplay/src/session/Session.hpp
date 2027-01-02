/* cp-app: projection session orchestration for wired CarPlay.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

#include "airplay/AirPlay.h"

namespace openentune {
namespace carplay {

class PlatformBridge;
class VideoReceiver;
class AudioReceiver;
class MicSender;
class TouchInput;

class Session {
 public:
  explicit Session(PlatformBridge &platform);
  ~Session();

  Session(const Session &) = delete;
  Session &operator=(const Session &) = delete;

  int run(std::atomic<bool> &stop);

 private:
  static int hookStreamOpen(void *ctx, int type, const char *audioType,
                            unsigned long long format,
                            unsigned long long connection,
                            const unsigned char key[32],
                            unsigned short *dataPort,
                            unsigned short *controlPort);
  static void hookStreamControl(void *ctx, int type,
                                unsigned short controlPort);
  static void hookStreamClose(void *ctx, int type);
  static int hookMicStart(void *ctx, const net_addr *to,
                          const unsigned char key[32], int codec, int rate,
                          int channels, int payloadType, int framesPerPacket);
  static void hookMicStop(void *ctx);
  static void hookHostUiRequest(void *ctx);
  void requestNativeFocus();
  void focusLoop();
  void activateProjectionVideo();
  void deactivateProjectionVideo();

  PlatformBridge &platform_;
  std::unique_ptr<VideoReceiver> video_;
  std::unique_ptr<AudioReceiver> audio_;
  std::unique_ptr<MicSender> mic_;
  std::unique_ptr<TouchInput> touch_;
  airplay_hooks hooks_{};

  std::mutex focusMutex_;
  std::condition_variable focusCv_;
  bool focusHave_ = false;
  bool focusProjected_ = true;
  bool focusQuit_ = false;
  std::thread focusThread_;
  std::atomic<bool> streamActive_{false};
};

}  // namespace carplay
}  // namespace openentune
