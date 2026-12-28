/* cp-app: platform microphone PCM -> AirPlay RTP/ChaCha20-Poly1305 to the iPhone.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "media/mic/MicSender.hpp"

#include <algorithm>
#include <cstring>

#include "crypto/Crypto.h"
#include "util/Log.hpp"

namespace openentune {
namespace carplay {

MicSender::~MicSender() { stop(); }

bool MicSender::start(const net_addr &to, const unsigned char key[32],
                      int codec, int rate, int channels, int payloadType,
                      int framesPerPacket) {
  std::lock_guard<std::mutex> lock(mu_);
  if (running_) return true;
  if (codec != 1 || channels < 1 || channels > 2 || rate < 8000 ||
      rate > 48000)
    return false;
  to_ = to;
  std::memcpy(key_, key, 32);
  codec_ = codec;
  rate_ = rate;
  channels_ = channels;
  payloadType_ = payloadType;
  perPacket_ = framesPerPacket > 0 ? (unsigned)framesPerPacket
                                   : (unsigned)(rate / 50);
  if (perPacket_ < 1 || perPacket_ > 2048) perPacket_ = (unsigned)(rate / 50);
  seq_ = 0;
  timestamp_ = 0;
  counter_ = 0;
  pendingN_ = 0;
  resample_ = rate_ != 16000 && hqrs_init(&hq_, 16000, (unsigned)rate_) == 0;
  fd_ = net_udp(0, 0);
  if (fd_ < 0) {
    cpLog("mic: no UDP socket");
    return false;
  }
  running_ = true;
  cpLogv("mic: sending %d Hz %d ch, payload type %d, %u frames/packet%s",
        rate_, channels_, payloadType_, perPacket_,
        resample_ ? ", resampled from 16 kHz" : "");
  return true;
}

void MicSender::stop() {
  std::lock_guard<std::mutex> lock(mu_);
  running_ = false;
  if (fd_ >= 0) {
    net_close(fd_);
    fd_ = -1;
  }
  pendingN_ = 0;
}

void MicSender::emit(void *ctx, int l, int r) {
  (void)r;
  auto *e = static_cast<EmitCtx *>(ctx);
  e->self->packetizeSample(l);
}

void MicSender::packetizeSample(int sample) {
  if (!running_) return;
  const int16_t v = (int16_t)std::max(-32768, std::min(32767, sample));
  for (int c = 0; c < channels_; ++c) {
    if (pendingN_ < sizeof(pending_) / sizeof(pending_[0]))
      pending_[pendingN_++] = v;
  }
  if (pendingN_ >= perPacket_ * (unsigned)channels_) sendPacket();
}

void MicSender::sendPacket() {
  if (!running_ || pendingN_ < perPacket_ * (unsigned)channels_) return;
  unsigned char wire[12 + 2048 * 2 * 2 + 16 + 8];
  const unsigned bytes = perPacket_ * 2u * (unsigned)channels_;
  unsigned char *body = wire + 12;
  for (unsigned i = 0; i < bytes; i += 2) {
    // Platform PCM is little-endian S16; CarPlay wants big-endian.
    const uint16_t s = (uint16_t)pending_[i / 2];
    body[i] = (unsigned char)(s >> 8);
    body[i + 1] = (unsigned char)s;
  }
  wire[0] = 0x80;
  wire[1] = (unsigned char)(payloadType_ & 0x7f);
  put16(wire + 2, seq_++ & 0xffff);
  put32(wire + 4, timestamp_);
  memset(wire + 8, 0, 4);
  unsigned char nonce[12];
  nonce_counter(nonce, counter_);
  aead_seal(key_, nonce, wire + 4, 8, body, bytes, body);
  put64le(wire + 12 + bytes + 16, counter_);
  net_sendto(fd_, wire, (int)(12 + bytes + 16 + 8), &to_);
  ++counter_;
  timestamp_ += perPacket_;
  pendingN_ -= perPacket_ * (unsigned)channels_;
  if (pendingN_)
    memmove(pending_, pending_ + perPacket_ * (unsigned)channels_,
            pendingN_ * sizeof(pending_[0]));
}

void MicSender::feed(const uint8_t *data, size_t size) {
  std::lock_guard<std::mutex> lock(mu_);
  if (!running_ || !data || size < 2) return;
  const unsigned frames = (unsigned)(size / 2);
  const int16_t *samples = reinterpret_cast<const int16_t *>(data);
  for (unsigned i = 0; i < frames; ++i) {
    if (resample_) {
      hqrs_push(&hq_, samples[i], samples[i], &MicSender::emit, &emitCtx_);
    } else {
      packetizeSample(samples[i]);
    }
  }
}

}  // namespace carplay
}  // namespace openentune
