/* cp-app: AirPlay audio stream receiver (streams 100/101/102) -> PlatformBridge PCM.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>

namespace openentune {
namespace carplay {

class PlatformBridge;

class AudioReceiver {
 public:
  explicit AudioReceiver(PlatformBridge &platform);
  ~AudioReceiver();

  AudioReceiver(const AudioReceiver &) = delete;
  AudioReceiver &operator=(const AudioReceiver &) = delete;

  bool open(int type, const char *audioType, unsigned long long format,
            unsigned char connection, const unsigned char key[32],
            unsigned short *dataPort, unsigned short *controlPort);
  void setControlPort(int type, unsigned short peerControlPort);
  void close(int type);  // -1 = all

 private:
  struct Stream;
  void closeLocked(int type);
  void run(Stream *s);
  void process(Stream *s, const unsigned char *pkt, unsigned n);

  PlatformBridge &platform_;
  std::mutex mutex_;
  Stream *streams_[3] = {};
};

}  // namespace carplay
}  // namespace openentune
