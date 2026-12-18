// Software renderer for one 256x192 DS screen (RGB15 + opaque bit).
// Pure C++ so it also runs on a PC for previews (tools/preview).
#pragma once

#include <stdint.h>
#include <string>

#include "font.h"

typedef uint16_t Color;

// 8-bit RGB to DS color (bit 15 set = opaque).
static constexpr Color color_rgb(int r, int g, int b)
{
    return (Color)(0x8000 | ((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3));
}

// Mixes a over b; alpha 0..255.
Color blend(Color a, Color b, int alpha);

namespace theme {
constexpr Color bg       = color_rgb(0x0f, 0x13, 0x18);
constexpr Color surface  = color_rgb(0x1a, 0x20, 0x28);
constexpr Color surface2 = color_rgb(0x25, 0x2d, 0x37);
constexpr Color line     = color_rgb(0x31, 0x3b, 0x47);
constexpr Color text     = color_rgb(0xec, 0xf0, 0xf4);
constexpr Color muted    = color_rgb(0x8b, 0x97, 0xa5);
constexpr Color accent   = color_rgb(0x4c, 0x8d, 0xff);
constexpr Color green    = color_rgb(0x3d, 0xd6, 0x8c);
constexpr Color orange   = color_rgb(0xff, 0xb0, 0x20);
constexpr Color red      = color_rgb(0xff, 0x5c, 0x5c);
constexpr Color yellow   = color_rgb(0xff, 0xd6, 0x4a);
constexpr Color white    = color_rgb(0xff, 0xff, 0xff);
} // namespace theme

enum class Align { Left, Center, Right };

class Canvas
{
public:
    static constexpr int W = 256;
    static constexpr int H = 192;

    Color px[W * H];

    void clear(Color c);
    void pixel(int x, int y, Color c, int alpha = 255);
    void fill_rect(int x, int y, int w, int h, Color c, int alpha = 255);
    void round_rect(int x, int y, int w, int h, int r, Color c, int alpha = 255);
    void round_rect_outline(int x, int y, int w, int h, int r, Color c, int thickness = 1);
    void fill_circle(float cx, float cy, float r, Color c, int alpha = 255);
    // Anti-aliased thick line with round caps.
    void line(float x0, float y0, float x1, float y1, float width, Color c);
    void vgradient(int x, int y, int w, int h, Color top, Color bottom);

    // Text. y is the baseline. Strings are UTF-8 (Latin-1 range is drawn).
    int text(int x, int y, const std::string &s, const Font &f, Color c,
             Align align = Align::Left);
    static int text_width(const std::string &s, const Font &f);
    // Shortens s with "..." so it fits in max_w pixels.
    static std::string ellipsize(const std::string &s, const Font &f, int max_w);

    // 32x32 icon; entries with bit 15 clear are transparent. scale 1 or 2.
    void icon(int x, int y, const Color *icon32, int scale = 1);

    // Clip rectangle for all drawing.
    void set_clip(int x, int y, int w, int h);
    void reset_clip() { set_clip(0, 0, W, H); }

private:
    int cx0_ = 0, cy0_ = 0, cx1_ = W, cy1_ = H;
};
