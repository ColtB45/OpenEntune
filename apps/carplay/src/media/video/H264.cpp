/* cp-app: H.264 avcC -> Annex-B helpers for the AirPlay screen stream.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "media/video/H264.hpp"

#include <cstring>

namespace openentune {
namespace carplay {

bool parseAvcConfig(const uint8_t *data, size_t size, AvcConfig *out) {
  if (!data || !out) return false;
  const uint8_t *c = nullptr;
  size_t cn = 0;
  for (size_t i = 0; i + 4 <= size; ++i) {
    if (std::memcmp(data + i, "avcC", 4) == 0) {
      c = data + i + 4;
      cn = size - i - 4;
      break;
    }
  }
  if (!c) {
    c = data;
    cn = size;
  }
  if (cn < 7 || c[0] != 1) return false;
  AvcConfig cfg;
  cfg.nalLengthSize = (uint8_t)((c[4] & 3u) + 1u);
  if (cfg.nalLengthSize > 4) return false;
  size_t at = 5;
  for (int list = 0; list < 2 && at < cn; ++list) {
    unsigned count = (list == 0) ? (c[at] & 0x1fu) : c[at];
    ++at;
    for (unsigned i = 0; i < count && at + 2 <= cn; ++i) {
      const unsigned len = ((unsigned)c[at] << 8) | c[at + 1];
      at += 2;
      if (at + len > cn) return false;
      cfg.annexB.push_back(0);
      cfg.annexB.push_back(0);
      cfg.annexB.push_back(0);
      cfg.annexB.push_back(1);
      cfg.annexB.insert(cfg.annexB.end(), c + at, c + at + len);
      at += len;
    }
  }
  if (cfg.annexB.empty()) return false;
  *out = std::move(cfg);
  return true;
}

size_t convertFrameToAnnexB(const uint8_t *in, size_t size,
                            unsigned nalLengthSize, std::vector<uint8_t> *out,
                            bool *key) {
  if (key) *key = false;
  if (!in || !out || nalLengthSize < 1 || nalLengthSize > 4) return 0;
  out->clear();
  out->reserve(size * 2 + 16);
  size_t at = 0;
  while (nalLengthSize <= size - at) {
    unsigned len = 0;
    for (unsigned i = 0; i < nalLengthSize; ++i)
      len = (len << 8) | in[at + i];
    at += nalLengthSize;
    if (!len || len > size - at) break;
    if (key && (in[at] & 0x1f) == 5) *key = true;
    out->push_back(0);
    out->push_back(0);
    out->push_back(0);
    out->push_back(1);
    out->insert(out->end(), in + at, in + at + len);
    at += len;
  }
  return out->size();
}

}  // namespace carplay
}  // namespace openentune
