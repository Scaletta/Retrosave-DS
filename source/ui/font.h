// Anti-aliased bitmap fonts (generated from Inter by tools/gen_font.py).
#pragma once

#include <stdint.h>

struct Glyph
{
    uint32_t offset;   // Into Font::bits
    uint8_t w, h;
    int8_t x, y;       // Offset of the bitmap from the pen position (y: from baseline)
    uint8_t advance;
};

struct Font
{
    const Glyph *glyphs;
    const uint8_t *bits;  // 4-bit coverage, two pixels per byte
    int ascent;
    int descent;
    int first, last;      // Character range (Latin-1)
};

extern const Font font_small;   // Inter Medium 10 px
extern const Font font_body;    // Inter Medium 12 px
extern const Font font_title;   // Inter Bold 15 px
extern const Font font_big;     // Inter Bold 22 px
extern const Font font_code;    // Inter Bold 18 px
