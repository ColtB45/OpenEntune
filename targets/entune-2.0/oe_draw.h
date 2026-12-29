#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Fill a clipped BGRA8888/RGBA8888 rectangle.  Wide rows use 128-bit NEON
 * stores on ARMv7; narrow glyph-sized fills use scalar word stores. */
void oe_fill_rect_bgra(void *pixels, int stride_bytes, int width, int height,
                       int x, int y, int w, int h, unsigned int color);

#ifdef __cplusplus
}
#endif
