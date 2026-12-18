#include "gfx.h"

#include <math.h>

Color blend(Color a, Color b, int alpha)
{
    if (alpha >= 255)
        return a;
    if (alpha <= 0)
        return b;
    int ar = a & 31, ag = (a >> 5) & 31, ab = (a >> 10) & 31;
    int br = b & 31, bg = (b >> 5) & 31, bb = (b >> 10) & 31;
    int r = br + ((ar - br) * alpha) / 255;
    int g = bg + ((ag - bg) * alpha) / 255;
    int bl = bb + ((ab - bb) * alpha) / 255;
    return (Color)(0x8000 | (bl << 10) | (g << 5) | r);
}

void Canvas::set_clip(int x, int y, int w, int h)
{
    cx0_ = x < 0 ? 0 : x;
    cy0_ = y < 0 ? 0 : y;
    cx1_ = x + w > W ? W : x + w;
    cy1_ = y + h > H ? H : y + h;
}

void Canvas::clear(Color c)
{
    for (int i = 0; i < W * H; i++)
        px[i] = c;
}

void Canvas::pixel(int x, int y, Color c, int alpha)
{
    if (x < cx0_ || y < cy0_ || x >= cx1_ || y >= cy1_ || alpha <= 0)
        return;
    Color &d = px[y * W + x];
    d = alpha >= 255 ? c : blend(c, d, alpha);
}

void Canvas::fill_rect(int x, int y, int w, int h, Color c, int alpha)
{
    int x0 = x < cx0_ ? cx0_ : x, y0 = y < cy0_ ? cy0_ : y;
    int x1 = x + w > cx1_ ? cx1_ : x + w, y1 = y + h > cy1_ ? cy1_ : y + h;
    for (int yy = y0; yy < y1; yy++)
    {
        Color *row = &px[yy * W];
        if (alpha >= 255)
            for (int xx = x0; xx < x1; xx++)
                row[xx] = c;
        else
            for (int xx = x0; xx < x1; xx++)
                row[xx] = blend(c, row[xx], alpha);
    }
}

// Coverage (0..255) of pixel (px,py) for a rounded corner centred at (cx,cy).
static int corner_cov(float px_, float py_, float cx, float cy, float r)
{
    float dx = px_ - cx, dy = py_ - cy;
    float d = sqrtf(dx * dx + dy * dy);
    float cov = r - d + 0.5f;
    if (cov <= 0)
        return 0;
    if (cov >= 1)
        return 255;
    return (int)(cov * 255);
}

void Canvas::round_rect(int x, int y, int w, int h, int r, Color c, int alpha)
{
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r <= 0)
    {
        fill_rect(x, y, w, h, c, alpha);
        return;
    }
    // Middle band and side bands
    fill_rect(x, y + r, w, h - 2 * r, c, alpha);
    fill_rect(x + r, y, w - 2 * r, r, c, alpha);
    fill_rect(x + r, y + h - r, w - 2 * r, r, c, alpha);
    // Corners
    float fr = (float)r;
    for (int j = 0; j < r; j++)
        for (int i = 0; i < r; i++)
        {
            float px_ = i + 0.5f, py_ = j + 0.5f;
            int cov = corner_cov(px_, py_, fr, fr, fr);
            if (cov == 0)
                continue;
            int a = cov * alpha / 255;
            pixel(x + i, y + j, c, a);
            pixel(x + w - 1 - i, y + j, c, a);
            pixel(x + i, y + h - 1 - j, c, a);
            pixel(x + w - 1 - i, y + h - 1 - j, c, a);
        }
}

void Canvas::round_rect_outline(int x, int y, int w, int h, int r, Color c, int t)
{
    // Draw as the difference of two rounded rects, pixel by pixel.
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    float fr = (float)r, ir = (float)(r - t);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
        {
            bool edge = i < t || j < t || i >= w - t || j >= h - t;
            float px_ = i + 0.5f, py_ = j + 0.5f;
            float ccx = -1, ccy = -1;
            if (i < r && j < r) { ccx = fr; ccy = fr; }
            else if (i >= w - r && j < r) { ccx = w - fr; ccy = fr; }
            else if (i < r && j >= h - r) { ccx = fr; ccy = h - fr; }
            else if (i >= w - r && j >= h - r) { ccx = w - fr; ccy = h - fr; }
            if (ccx >= 0)
            {
                int outer = corner_cov(px_, py_, ccx, ccy, fr);
                int inner = ir > 0 ? corner_cov(px_, py_, ccx, ccy, ir) : 0;
                int a = outer - inner;
                if (a > 0)
                    pixel(x + i, y + j, c, a);
            }
            else if (edge)
                pixel(x + i, y + j, c, 255);
        }
}

void Canvas::fill_circle(float cx, float cy, float r, Color c, int alpha)
{
    int x0 = (int)floorf(cx - r - 1), x1 = (int)ceilf(cx + r + 1);
    int y0 = (int)floorf(cy - r - 1), y1 = (int)ceilf(cy + r + 1);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
        {
            int cov = corner_cov(x + 0.5f, y + 0.5f, cx, cy, r);
            if (cov)
                pixel(x, y, c, cov * alpha / 255);
        }
}

void Canvas::line(float x0, float y0, float x1, float y1, float width, Color c)
{
    float hw = width / 2;
    int bx0 = (int)floorf(fminf(x0, x1) - hw - 1), bx1 = (int)ceilf(fmaxf(x0, x1) + hw + 1);
    int by0 = (int)floorf(fminf(y0, y1) - hw - 1), by1 = (int)ceilf(fmaxf(y0, y1) + hw + 1);
    float dx = x1 - x0, dy = y1 - y0;
    float len2 = dx * dx + dy * dy;
    for (int y = by0; y <= by1; y++)
        for (int x = bx0; x <= bx1; x++)
        {
            float px_ = x + 0.5f, py_ = y + 0.5f;
            float t = len2 > 0 ? ((px_ - x0) * dx + (py_ - y0) * dy) / len2 : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            float ex = x0 + t * dx - px_, ey = y0 + t * dy - py_;
            float d = sqrtf(ex * ex + ey * ey);
            float cov = hw - d + 0.5f;
            if (cov <= 0)
                continue;
            pixel(x, y, c, cov >= 1 ? 255 : (int)(cov * 255));
        }
}

void Canvas::vgradient(int x, int y, int w, int h, Color top, Color bottom)
{
    for (int j = 0; j < h; j++)
        fill_rect(x, y + j, w, 1, blend(bottom, top, h > 1 ? j * 255 / (h - 1) : 0));
}

// UTF-8 decoding, limited to what the fonts can draw.
static int next_char(const std::string &s, size_t &i)
{
    unsigned char c = (unsigned char)s[i++];
    if (c < 0x80)
        return c;
    int cp, extra;
    if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else return '?';
    for (int k = 0; k < extra && i < s.size(); k++)
        cp = (cp << 6) | ((unsigned char)s[i++] & 0x3F);
    if (cp == 0x2019 || cp == 0x2018) return '\'';
    if (cp == 0x2013 || cp == 0x2014) return '-';
    if (cp == 0x2026) return '.';
    return cp <= 255 ? cp : '?';
}

static const Glyph *glyph(const Font &f, int cp)
{
    if (cp < f.first || cp > f.last)
        cp = '?';
    return &f.glyphs[cp - f.first];
}

int Canvas::text_width(const std::string &s, const Font &f)
{
    int w = 0;
    size_t i = 0;
    while (i < s.size())
        w += glyph(f, next_char(s, i))->advance;
    return w;
}

std::string Canvas::ellipsize(const std::string &s, const Font &f, int max_w)
{
    if (text_width(s, f) <= max_w)
        return s;
    int dots = text_width("...", f);
    std::string out;
    int w = 0;
    size_t i = 0;
    while (i < s.size())
    {
        size_t start = i;
        int cw = glyph(f, next_char(s, i))->advance;
        if (w + cw + dots > max_w)
            break;
        w += cw;
        out.append(s, start, i - start);
    }
    while (!out.empty() && out[out.size() - 1] == ' ')
        out.erase(out.size() - 1);
    return out + "...";
}

int Canvas::text(int x, int y, const std::string &s, const Font &f, Color c, Align align)
{
    int w = text_width(s, f);
    if (align == Align::Center)
        x -= w / 2;
    else if (align == Align::Right)
        x -= w;

    size_t i = 0;
    while (i < s.size())
    {
        const Glyph *g = glyph(f, next_char(s, i));
        const uint8_t *bits = f.bits + g->offset;
        for (int gy = 0; gy < g->h; gy++)
            for (int gx = 0; gx < g->w; gx++)
            {
                int idx = gy * g->w + gx;
                int v = (bits[idx >> 1] >> ((idx & 1) * 4)) & 15;
                if (v)
                    pixel(x + g->x + gx, y + g->y + gy, c, v * 17);
            }
        x += g->advance;
    }
    return w;
}

void Canvas::icon(int x, int y, const Color *icon32, int scale)
{
    for (int j = 0; j < 32 * scale; j++)
        for (int i = 0; i < 32 * scale; i++)
        {
            Color c = icon32[(j / scale) * 32 + (i / scale)];
            if (c & 0x8000)
                pixel(x + i, y + j, c);
        }
}
