#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Shared 5x7 column-major ASCII font used by touch_diag, the USB menu and
 * the double-APPS selector.  Glyph data covers printable ASCII 0x20..0x7e,
 * including lowercase and common symbols.  Callers that want the existing
 * all-uppercase menu look pass uppercase != 0. */
const unsigned char *oe_font_glyph(char c, int uppercase);

/* Glyph advance in pixels: 5 columns plus 1 column spacing. */
#define OE_FONT_ADVANCE 6
#define OE_FONT_HEIGHT 7

#ifdef __cplusplus
}
#endif
