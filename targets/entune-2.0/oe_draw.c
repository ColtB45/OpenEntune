/* Shared framebuffer rectangle fill for touch_diag and both menus.
 *
 * The fullscreen background is memory-bound; on the target a NEON vst1.32
 * fill measured ~28% faster than a scalar 32-bit store.  Small glyph-sized
 * fills stay scalar so text drawing does not pay NEON setup cost.
 */
#include "oe_draw.h"

#include <stddef.h>
#include <stdint.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

void oe_fill_rect_bgra(void *pixels, int stride_bytes, int width, int height,
                       int x, int y, int w, int h, unsigned int color)
{
    int row;

    if (!pixels || stride_bytes <= 0 || width <= 0 || height <= 0) return;
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > width) w = width - x;
    if (y + h > height) h = height - y;
    if (w <= 0 || h <= 0) return;

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    if (w >= 8) {
        uint32x4_t v = vdupq_n_u32(color);
        for (row = y; row < y + h; row++) {
            uint32_t *p = (uint32_t *)((uint8_t *)pixels +
                                       (size_t)row * (size_t)stride_bytes) + x;
            int col = 0;
            for (; col + 8 <= w; col += 8) {
                vst1q_u32(p + col, v);
                vst1q_u32(p + col + 4, v);
            }
            for (; col + 4 <= w; col += 4) vst1q_u32(p + col, v);
            for (; col < w; col++) p[col] = color;
        }
        return;
    }
#endif

    for (row = y; row < y + h; row++) {
        uint32_t *p = (uint32_t *)((uint8_t *)pixels +
                                   (size_t)row * (size_t)stride_bytes) + x;
        int col;
        for (col = 0; col < w; col++) p[col] = color;
    }
}
