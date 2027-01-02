#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Classic VGA/console 8x16 bitmap font used by entune-term.
 * Each glyph is 16 row-major bytes; bit 7 is the leftmost pixel.
 * Covers printable ASCII 0x20..0x7e. */
#define OE_TERM_FONT_WIDTH 8
#define OE_TERM_FONT_HEIGHT 16

const unsigned char *oe_term_font_glyph(unsigned char c);

#ifdef __cplusplus
}
#endif
