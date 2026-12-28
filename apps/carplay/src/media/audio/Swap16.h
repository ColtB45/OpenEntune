/* cp-app: byte-swap 16-bit PCM samples (big-endian <-> little-endian).
 * SPDX-License-Identifier: GPL-3.0-only
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

/* Swap the two bytes of every 16-bit sample.  src and dst may be the same
 * buffer; an odd trailing byte (not expected for S16) is copied as-is. */
static inline void cp_swap16(const uint8_t *src, uint8_t *dst, size_t bytes) {
  size_t i = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
  for (; i + 16 <= bytes; i += 16) {
    const uint8x16_t v = vld1q_u8(src + i);
    vst1q_u8(dst + i, vrev16q_u8(v));
  }
#endif
  for (; i + 2 <= bytes; i += 2) {
    const uint8_t a = src[i];
    const uint8_t b = src[i + 1];
    dst[i] = b;
    dst[i + 1] = a;
  }
  if (i < bytes) dst[i] = src[i];
}
