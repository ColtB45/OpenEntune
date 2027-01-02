/* cp-app host test: H.264 Annex-B adaptation, audio format bits and the
 * microphone RTP/ChaCha20-Poly1305 packetizer.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/Compat.h"
#include "crypto/Crypto.h"
#include "media/audio/AudioFormat.h"
#include "media/mic/MicSender.hpp"
#include "media/video/H264.hpp"
#include "net/Net.h"

using namespace openentune::carplay;

static int g_failed, g_checks;
static void check(bool ok, const char *what) {
  ++g_checks;
  std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
  if (!ok) g_failed = 1;
}

int main() {
  cpCompatInit();
  cp_random_init();
  net_init();

  // avcC with one SPS and one PPS, 4-byte NAL lengths.
  const uint8_t avcc[] = {0x01, 0x42, 0x00, 0x1f, 0xff, 0xe1, 0x00, 0x02,
                          0x67, 0x42, 0x01, 0x00, 0x02, 0x68, 0xce};
  AvcConfig cfg;
  check(parseAvcConfig(avcc, sizeof(avcc), &cfg), "avcC parse");
  check(cfg.nalLengthSize == 4 && cfg.annexB.size() == 12,
        "avcC SPS/PPS Annex-B");
  check(cfg.annexB[0] == 0 && cfg.annexB[3] == 1 && cfg.annexB[4] == 0x67 &&
            cfg.annexB[6] == 0 && cfg.annexB[9] == 1 && cfg.annexB[10] == 0x68,
        "avcC start codes");

  const uint8_t frame[] = {0x00, 0x00, 0x00, 0x02, 0x65, 0x88,
                           0x00, 0x00, 0x00, 0x02, 0x41, 0xee};
  std::vector<uint8_t> annexb;
  bool isKey = false;
  const size_t n =
      convertFrameToAnnexB(frame, sizeof(frame), 4, &annexb, &isKey);
  check(n == 12 && isKey, "IDR frame conversion and key detection");
  check(annexb[0] == 0 && annexb[3] == 1 && annexb[4] == 0x65 &&
            annexb[6] == 0 && annexb[9] == 1 && annexb[10] == 0x41,
        "Annex-B NAL start codes");

  int codec = 0, rate = 0, ch = 0;
  check(audio_format_lpcm(0x800ULL, &codec, &rate, &ch) == 0 &&
            codec == CP_CODEC_LPCM && rate == 44100 && ch == 2,
        "44.1 kHz stereo LPCM format");
  check(audio_format_lpcm(0x8000ULL, &codec, &rate, &ch) == 0 &&
            codec == CP_CODEC_LPCM && rate == 48000 && ch == 2,
        "48 kHz stereo LPCM format");
  check(audio_format_lpcm(0x4ULL, &codec, &rate, &ch) == 0 &&
            rate == 8000 && ch == 1,
        "8 kHz mono LPCM format");
  check(audio_format_lpcm(0x400000ULL, &codec, &rate, &ch) != 0,
        "wireless AAC-LC rejected on wired path");

  // Microphone packetizer: send one 20 ms packet to a loopback UDP port.
  unsigned short rxPort = 0;
  int rx = net_udp(0, &rxPort);
  check(rx >= 0, "UDP receive socket");
  net_addr to;
  net_addr_v4(&to, (const unsigned char *)"\x7f\x00\x00\x01", rxPort);
  unsigned char key[32];
  for (int i = 0; i < 32; ++i) key[i] = (unsigned char)(i + 3);
  MicSender mic;
  check(mic.start(to, key, CP_CODEC_LPCM, 16000, 1, 100, 320),
        "MicSender starts");
  int16_t pcm[320];
  for (int i = 0; i < 320; ++i) pcm[i] = (int16_t)(i * 100 - 16000);
  mic.feed(reinterpret_cast<const uint8_t *>(pcm), sizeof(pcm));
  unsigned char pkt[1024];
  net_addr from;
  const int got = net_recvfrom(rx, pkt, sizeof(pkt), 1000, &from);
  check(got == 12 + 640 + 16 + 8, "mic RTP packet size");
  if (got == 12 + 640 + 16 + 8) {
    check(pkt[0] == 0x80 && (pkt[1] & 0x7f) == 100, "mic RTP header");
    unsigned char nonce[12];
    std::memset(nonce, 0, 4);
    std::memcpy(nonce + 4, pkt + got - 8, 8);
    unsigned char plain[640];
    check(aead_open(key, nonce, pkt + 4, 8, pkt + 12, 640 + 16, plain) == 0,
          "mic RTP AEAD open");
    bool same = true;
    for (int i = 0; i < 320; ++i) {
      const int16_t be = (int16_t)(((unsigned)plain[2 * i] << 8) |
                                   plain[2 * i + 1]);
      if (be != pcm[i]) same = false;
    }
    check(same, "mic PCM is big-endian RTP payload");
  }
  mic.stop();

  // 20 ms of mono 16 kHz input must yield exactly one 20 ms 8 kHz packet.
  check(mic.start(to, key, CP_CODEC_LPCM, 8000, 1, 100, 160),
        "8 kHz microphone starts");
  mic.feed(reinterpret_cast<const uint8_t *>(pcm), sizeof(pcm));
  mic.stop();
  check(net_recvfrom(rx, pkt, sizeof(pkt), 1000, &from) == 12 + 320 + 16 + 8,
        "one 8 kHz packet for 20 ms of capture");
  check(net_recvfrom(rx, pkt, sizeof(pkt), 100, &from) <= 0,
        "no extra packet from unconverted 16 kHz input");
  net_close(rx);

  std::printf("%s (%d checks)\n",
              g_failed ? "test_media: FAILED" : "test_media: OK", g_checks);
  return g_failed;
}
