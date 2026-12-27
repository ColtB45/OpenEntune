/* cp-app: AirPlay screen stream receiver (stream 110) -> PlatformBridge H.264.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "media/video/VideoReceiver.hpp"

#include <cstring>
#include <vector>

#include "core/Compat.h"
#include "crypto/Crypto.h"
#include "net/Net.h"
#include "platform/PlatformBridge.hpp"
#include "util/Log.hpp"

namespace openentune {
namespace carplay {

namespace {
constexpr unsigned char kAud[] = {0, 0, 0, 1, 0x09, 0xf0};
}

VideoReceiver::VideoReceiver(PlatformBridge &platform) : platform_(platform) {}
VideoReceiver::~VideoReceiver() { stop(); }

void VideoReceiver::setKey(const unsigned char key[32]) {
  std::memcpy(key_, key, 32);
  hasKey_ = true;
}

bool VideoReceiver::start(unsigned short *port) {
  if (listen_ >= 0) return false;
  stop_.store(false);
  unsigned short bound = 0;
  listen_ = net_tcp_listen(0, &bound);
  if (listen_ < 0) {
    cpLog("video: no listen port");
    return false;
  }
  if (port) *port = bound;
  thread_ = std::thread([this]() { run(); });
  cpLog("video: screen stream listening on port %u", bound);
  return true;
}

void VideoReceiver::stop() {
  stop_.store(true);
  if (thread_.joinable()) thread_.join();
  if (listen_ >= 0) {
    net_close(listen_);
    listen_ = -1;
  }
  config_ = AvcConfig{};
  counter_ = 0;
  frames_ = 0;
  lastFrameMs_ = 0;
}

void VideoReceiver::requestKeyFrame() {
  const int64_t now = ms_now();
  if (now - lastKeyRequestMs_ < 1000) return;
  lastKeyRequestMs_ = now;
  if (keyFrameRequest_) keyFrameRequest_();
}

bool VideoReceiver::handleMessage(unsigned char *body, unsigned size,
                                  unsigned opcode) {
  if (opcode == 1) {  // avcC configuration, not encrypted
    AvcConfig cfg;
    if (!parseAvcConfig(body, size, &cfg)) {
      cpLog("video: invalid avcC configuration (%u bytes)", size);
      return true;
    }
    config_ = std::move(cfg);
    if (!config_.annexB.empty())
      platform_.sendVideoConfig(config_.annexB.data(), config_.annexB.size());
    cpLog("video: H.264 config, %u-byte NAL lengths, %zu bytes SPS/PPS",
          config_.nalLengthSize, config_.annexB.size());
    return true;
  }
  if (opcode == 2) {  // keep-alive / empty message every second on a still screen
    if (lastFrameMs_ == 0 || ms_now() - lastFrameMs_ > 3000) requestKeyFrame();
    return true;
  }
  if (opcode != 0 || size < 16) return true;

  unsigned char nonce[12];
  nonce_counter(nonce, counter_++);
  if (!hasKey_) return true;
  std::vector<uint8_t> plain(size - 16);
  if (aead_open(key_, nonce, header_, sizeof(header_), body, size,
                plain.data()) != 0) {
    cpLog("video: frame not authentic, stopping stream");
    return false;
  }
  std::vector<uint8_t> annexb;
  bool key = false;
  convertFrameToAnnexB(plain.data(), plain.size(), config_.nalLengthSize,
                       &annexb, &key);
  if (key && !config_.annexB.empty())
    platform_.sendVideoConfig(config_.annexB.data(), config_.annexB.size());
  if (!annexb.empty()) {
    annexb.insert(annexb.end(), std::begin(kAud), std::end(kAud));
    platform_.sendVideoFrame(annexb.data(), annexb.size(),
                             (uint64_t)ms_now());
  }
  lastFrameMs_ = ms_now();
  ++frames_;
  if (frames_ == 1 || frames_ % 100 == 0)
    cpLog("video: %llu frames (%s)", (unsigned long long)frames_,
          key ? "key" : "delta");
  return true;
}

void VideoReceiver::run() {
  while (!stop_.load()) {
    struct net_addr peer;
    int c = net_accept(listen_, &peer, 1000);
    if (c == -2) continue;
    if (c < 0) {
      sleep_ms(100);
      continue;
    }
    char peerText[80];
    cpLog("video: iPhone connected from %s",
          net_text(&peer, peerText, sizeof(peerText)));
    counter_ = 0;
    bool closed = false;
    while (!stop_.load() && !closed) {
      if (net_recv_all(c, header_, sizeof(header_), 1000) != 0) break;
      const unsigned size = get32le(header_);
      const unsigned opcode = header_[4];
      if (size > 8u * 1024u * 1024u) {
        cpLog("video: oversized message %u bytes", size);
        break;
      }
      std::vector<unsigned char> body(size ? size : 1);
      if (size && net_recv_all(c, body.data(), size, 1000) != 0) break;
      if (!handleMessage(body.data(), size, opcode)) closed = true;
    }
    net_close(c);
    cpLog("video: screen stream ended after %llu frames",
          (unsigned long long)frames_);
  }
}

}  // namespace carplay
}  // namespace openentune
