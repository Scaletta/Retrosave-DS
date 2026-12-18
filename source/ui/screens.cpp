#include "screens.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern "C" {
#include "third_party/qrcodegen/qrcodegen.h"
}

using namespace theme;

// Helpers

std::string format_size(long long bytes)
{
    char buf[32];
    if (bytes >= 1024 * 1024)
        snprintf(buf, sizeof(buf), "%lld MB", bytes / (1024 * 1024));
    else if (bytes >= 1024)
        snprintf(buf, sizeof(buf), "%lld KB", bytes / 1024);
    else
        snprintf(buf, sizeof(buf), "%lld B", bytes);
    return buf;
}

std::string format_time(const std::string &iso)
{
    // "2026-12-17T23:12:45.123Z" -> "17 Dec 2026, 23:12"
    static const char *months[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    int y, mo, d, h, mi;
    if (sscanf(iso.c_str(), "%d-%d-%dT%d:%d", &y, &mo, &d, &h, &mi) != 5 || mo < 1 || mo > 12)
        return iso;
    char buf[40];
    snprintf(buf, sizeof(buf), "%d %s %d, %02d:%02d", d, months[mo - 1], y, h, mi);
    return buf;
}

static std::vector<std::string> wrap(const std::string &text, const Font &f, int max_w)
{
    std::vector<std::string> lines;
    std::string line, word;
    auto flush_word = [&]() {
        if (word.empty())
            return;
        std::string candidate = line.empty() ? word : line + " " + word;
        if (!line.empty() && Canvas::text_width(candidate, f) > max_w)
        {
            lines.push_back(line);
            line = word;
        }
        else
            line = candidate;
        word.clear();
    };
    for (char ch : text)
    {
        if (ch == ' ')
            flush_word();
        else if (ch == '\n')
        {
            flush_word();
            lines.push_back(line);
            line.clear();
        }
        else
            word += ch;
    }
    flush_word();
    if (!line.empty())
        lines.push_back(line);
    return lines;
}

// Small vector icons, drawn centred on (x, y) in a box of about 2*r.

static void icon_check(Canvas &c, float x, float y, float r, Color col)
{
    c.line(x - r * 0.55f, y, x - r * 0.15f, y + r * 0.4f, r * 0.32f, col);
    c.line(x - r * 0.15f, y + r * 0.4f, x + r * 0.6f, y - r * 0.45f, r * 0.32f, col);
}

static void icon_arrow(Canvas &c, float x, float y, float r, Color col, bool up)
{
    float s = up ? -1.f : 1.f;
    c.line(x, y - s * r * 0.6f, x, y + s * r * 0.6f, r * 0.3f, col);
    c.line(x, y + s * r * 0.6f, x - r * 0.45f, y + s * r * 0.15f, r * 0.3f, col);
    c.line(x, y + s * r * 0.6f, x + r * 0.45f, y + s * r * 0.15f, r * 0.3f, col);
}

static void icon_alert(Canvas &c, float x, float y, float r, Color col)
{
    c.line(x, y - r * 0.6f, x, y + r * 0.15f, r * 0.32f, col);
    c.fill_circle(x, y + r * 0.58f, r * 0.18f, col);
}

static void icon_cloud(Canvas &c, float x, float y, float r, Color col)
{
    c.fill_circle(x - r * 0.38f, y + r * 0.12f, r * 0.38f, col);
    c.fill_circle(x + r * 0.05f, y - r * 0.15f, r * 0.5f, col);
    c.fill_circle(x + r * 0.45f, y + r * 0.15f, r * 0.35f, col);
    c.fill_rect((int)(x - r * 0.38f), (int)(y + r * 0.1f), (int)(r * 0.85f), (int)(r * 0.4f), col);
}

static void icon_cross(Canvas &c, float x, float y, float r, Color col)
{
    c.line(x - r * 0.45f, y - r * 0.45f, x + r * 0.45f, y + r * 0.45f, r * 0.3f, col);
    c.line(x + r * 0.45f, y - r * 0.45f, x - r * 0.45f, y + r * 0.45f, r * 0.3f, col);
}

static void icon_gear(Canvas &c, float x, float y, float r, Color col, Color bgc)
{
    for (int i = 0; i < 6; i++)
    {
        static const float dx[6] = { 1, 0.5f, -0.5f, -1, -0.5f, 0.5f };
        static const float dy[6] = { 0, 0.866f, 0.866f, 0, -0.866f, -0.866f };
        c.line(x - dx[i] * r * 0.8f, y - dy[i] * r * 0.8f, x + dx[i] * r * 0.8f,
               y + dy[i] * r * 0.8f, r * 0.32f, col);
    }
    c.fill_circle(x, y, r * 0.6f, col);
    c.fill_circle(x, y, r * 0.25f, bgc);
}

static Color state_color(RowState s)
{
    switch (s)
    {
        case RowState::Synced: return green;
        case RowState::Upload:
        case RowState::Download: return accent;
        case RowState::Conflict: return red;
        case RowState::CloudOnly: return orange;
    }
    return muted;
}

static const char *state_short(RowState s)
{
    switch (s)
    {
        case RowState::Synced: return "Up to date";
        case RowState::Upload: return "Changed on this console";
        case RowState::Download: return "Newer in the cloud";
        case RowState::Conflict: return "Changed on both sides";
        case RowState::CloudOnly: return "Only in the cloud";
    }
    return "";
}

static void state_badge(Canvas &c, int x, int y, RowState s)
{
    Color col = state_color(s);
    c.fill_circle(x, y, 9, blend(col, surface, 60));
    switch (s)
    {
        case RowState::Synced: icon_check(c, x, y, 7, col); break;
        case RowState::Upload: icon_arrow(c, x, y, 7, col, true); break;
        case RowState::Download: icon_arrow(c, x, y, 7, col, false); break;
        case RowState::Conflict: icon_alert(c, x, y, 7, col); break;
        case RowState::CloudOnly: icon_cloud(c, x, y + 1, 7, col); break;
    }
}

// Placeholder for games without a ROM icon: coloured tile with a letter.
static void placeholder_icon(Canvas &c, int x, int y, int size, const std::string &name)
{
    static const Color tints[] = { color_rgb(0x5b, 0x6c, 0xff), color_rgb(0x2f, 0xb5, 0x8e),
                                   color_rgb(0xe0, 0x6c, 0x3c), color_rgb(0xb0, 0x5c, 0xd6),
                                   color_rgb(0xd6, 0x4b, 0x7a), color_rgb(0x3a, 0x9b, 0xd6) };
    unsigned h = 0;
    for (char ch : name)
        h = h * 31 + (unsigned char)ch;
    Color t = tints[h % 6];
    c.round_rect(x, y, size, size, size / 5, blend(t, surface, 90));
    std::string letter = name.empty() ? "?" : name.substr(0, 1);
    const Font &f = size > 40 ? font_big : font_title;
    c.text(x + size / 2, y + size / 2 + (size > 40 ? 8 : 5), letter, f, t, Align::Center);
}

static void game_icon(Canvas &c, int x, int y, const GameRow &row, int scale)
{
    if (!row.icon.empty())
    {
        c.round_rect(x - 2, y - 2, 32 * scale + 4, 32 * scale + 4, 4 * scale, surface2);
        c.icon(x, y, row.icon.data(), scale);
    }
    else
        placeholder_icon(c, x, y, 32 * scale, row.title.empty() ? row.file : row.title);
}

// Small "BETA" pill; x is its left edge, cy its vertical centre. Returns its width.
static int beta_pill(Canvas &c, int x, int cy)
{
    const char *label = "BETA";
    int w = Canvas::text_width(label, font_small) + 10;
    c.round_rect(x, cy - 6, w, 12, 6, blend(accent, surface, 35));
    c.text(x + w / 2, cy + 4, label, font_small, accent, Align::Center);
    return w;
}

// Retrosave logo: pixel cloud (blue to purple) with a white upload arrow, on a
// 16x16 cell grid. Same shape as icon.bmp and the website favicon.
static const Color logo_purple = color_rgb(0xc7, 0x7d, 0xff);

static void draw_logo(Canvas &c, int x, int y, int cell)
{
    static const uint8_t cloud[][3] = { {3, 6, 9}, {4, 5, 10}, {5, 3, 12}, {6, 2, 13}, {7, 1, 14},
                                        {8, 1, 14}, {9, 1, 14}, {10, 1, 14}, {11, 2, 13} };
    static const uint8_t arrow[][3] = { {4, 7, 7}, {5, 6, 8}, {6, 5, 9}, {7, 4, 10},
                                        {8, 7, 7}, {9, 7, 7}, {10, 7, 7} };
    for (const auto &r : cloud)
        for (int col = r[1]; col <= r[2]; col++)
        {
            // diagonal gradient, like the website logo
            int t = (col + r[0]) * 255 / 30;
            c.fill_rect(x + col * cell, y + r[0] * cell, cell, cell, blend(logo_purple, accent, t));
        }
    int half = cell / 2; // the arrow is one cell wide, centred on the cloud
    for (const auto &r : arrow)
        c.fill_rect(x + r[1] * cell + half, y + r[0] * cell, (r[2] - r[1] + 1) * cell, cell, white);
}

static void header(Canvas &c, const std::string &title, bool beta = false)
{
    c.vgradient(0, 0, Canvas::W, layout::header_h, surface2, surface);
    c.fill_rect(0, layout::header_h - 1, Canvas::W, 1, line);
    c.text(10, 17, title, font_title, text);
    if (beta)
        beta_pill(c, 10 + Canvas::text_width(title, font_title) + 6, 11);
}

static void button(Canvas &c, int x, int y, int w, int h, const std::string &label,
                   bool primary)
{
    c.round_rect(x, y, w, h, 6, primary ? accent : surface2);
    c.text(x + w / 2, y + h / 2 + 4, label, font_body, primary ? white : text, Align::Center);
}

static void dim(Canvas &c)
{
    c.fill_rect(0, 0, Canvas::W, Canvas::H, color_rgb(0, 0, 0), 150);
}

// Top screen: boot

void draw_boot(Canvas &c, const std::vector<BootStep> &steps, const std::string &version)
{
    c.clear(bg);
    c.vgradient(0, 0, Canvas::W, 120, color_rgb(0x16, 0x24, 0x3a), bg);

    // Logo: pixel cloud, 3 px cells (48 px wide), rows 3..11 -> y 17..43
    draw_logo(c, 128 - 24, 8, 3);
    int tw = Canvas::text_width("Retrosave", font_title);
    c.text(128, 66, "Retrosave", font_title, text, Align::Center);
    beta_pill(c, 128 + tw / 2 + 5, 60);
    c.text(128, 80, "retrosave.games", font_small, muted, Align::Center);

    int y = 100;
    for (const BootStep &s : steps)
    {
        int ix = 70, iy = y - 4;
        switch (s.state)
        {
            case StepState::Pending:
                c.round_rect_outline(ix - 6, iy - 6, 12, 12, 6, line, 1);
                break;
            case StepState::Running:
                c.fill_circle(ix, iy, 6, blend(accent, bg, 90));
                c.fill_circle(ix, iy, 3, accent);
                break;
            case StepState::Done:
                c.fill_circle(ix, iy, 6, blend(green, bg, 70));
                icon_check(c, ix, iy, 5, green);
                break;
            case StepState::Failed:
                c.fill_circle(ix, iy, 6, blend(red, bg, 70));
                icon_cross(c, ix, iy, 5, red);
                break;
        }
        Color tc = s.state == StepState::Pending ? muted
                 : s.state == StepState::Failed ? red : text;
        c.text(84, y, s.label, font_body, tc);
        y += 18;
    }

    c.text(Canvas::W - 6, Canvas::H - 4, version, font_small, line, Align::Right);
}

// Top screen: details of the selected save

void draw_details(Canvas &c, const UiState &s)
{
    c.clear(bg);
    header(c, "Retrosave", true);
    std::string status = s.device + "  -  " + s.service;
    int sw = Canvas::text_width(status, font_small);
    c.fill_circle(Canvas::W - 14 - sw, 12, 3, s.online ? green : red);
    c.text(Canvas::W - 8, 16, status, font_small, muted, Align::Right);

    if (!s.error.empty())
    {
        c.fill_circle(128, 58, 14, blend(red, bg, 60));
        icon_cross(c, 128, 58, 10, red);
        c.text(128, 94, "Couldn't check the cloud", font_title, red, Align::Center);
        std::vector<std::string> lines = wrap(s.error, font_small, 228);
        int y = 112;
        for (size_t i = 0; i < lines.size() && i < 4; i++, y += 13)
            c.text(128, y, lines[i], font_small, muted, Align::Center);
        c.text(128, y + 8, "Press B to try again", font_small, text, Align::Center);
    }
    else if (s.rows.empty())
    {
        c.text(128, 90, "No saves found", font_title, text, Align::Center);
        c.text(128, 108, "Pick another card in Setup, or check save_dirs", font_small, muted,
               Align::Center);
    }
    else
    {
        const GameRow &row = s.rows[s.cursor];
        game_icon(c, 14, 34, row, 2);

        std::string title = Canvas::ellipsize(row.title, font_title, 160);
        c.text(90, 48, title, font_title, text);
        c.text(90, 62, Canvas::ellipsize(row.file, font_small, 160), font_small, muted);

        Color sc = state_color(row.state);
        c.round_rect(90, 70, Canvas::text_width(state_short(row.state), font_small) + 16, 16, 8,
                     blend(sc, bg, 50));
        c.text(98, 82, state_short(row.state), font_small, sc);

        // Version history
        c.text(14, 110, "CLOUD HISTORY", font_small, muted);
        if (!s.versions.empty())
        {
            std::string n = std::to_string(s.versions.size()) +
                            (s.versions.size() == 1 ? " version" : " versions");
            c.text(242, 110, n, font_small, muted, Align::Right);
        }
        c.fill_rect(14, 114, 228, 1, line);
        if (s.versions.empty())
            c.text(14, 130, "No versions in the cloud yet", font_small, muted);
        int y = 129;
        for (size_t i = 0; i < s.versions.size() && i < 3; i++)
        {
            const VersionRow &v = s.versions[i];
            Color dot = v.current ? green : (v.backup ? orange : line);
            c.fill_circle(19, y - 4, 3, dot);
            c.text(28, y, format_time(v.when), font_small, v.current ? text : muted);
            c.text(140, y, Canvas::ellipsize(v.device, font_small, 46), font_small, muted);
            const char *tag = v.current ? "current" : (v.backup ? "backup" : "");
            if (*tag)
                c.text(242, y, tag, font_small, dot, Align::Right);
            else
                c.text(242, y, format_size(v.size), font_small, muted, Align::Right);
            y += 15;
        }
    }

    // Footer: a toast if there is one, otherwise key hints
    c.fill_rect(0, 176, Canvas::W, 16, surface);
    if (!s.toast.empty())
    {
        c.fill_rect(0, 176, Canvas::W, 16, blend(s.toast_color, surface, 50));
        c.text(128, 188, s.toast, font_small, text, Align::Center);
        return;
    }
    std::string hint = "A Sync all   X Versions   START Exit";
    if (!s.rows.empty())
    {
        RowState st = s.rows[s.cursor].state;
        if (st == RowState::Conflict)
            hint = "A Choose which save to keep   START Exit";
        else if (st == RowState::CloudOnly)
            hint = "Y Restore   X Versions   START Exit";
    }
    c.text(128, 188, hint, font_small, muted, Align::Center);
}

// Bottom screen: save list

void draw_list(Canvas &c, const UiState &s)
{
    c.clear(bg);
    header(c, "Saves");

    int todo = 0, conflicts = 0;
    for (const GameRow &r : s.rows)
    {
        if (r.state == RowState::Upload || r.state == RowState::Download)
            todo++;
        if (r.state == RowState::Conflict)
            conflicts++;
    }
    std::string summary = !s.error.empty() ? std::string("Offline")
                        : conflicts ? std::to_string(conflicts) + " conflict" + (conflicts > 1 ? "s" : "")
                        : todo ? std::to_string(todo) + " to sync"
                        : "All synced";
    Color sumc = (!s.error.empty() || conflicts) ? red : todo ? accent : green;
    int pw = Canvas::text_width(summary, font_small) + 16;
    c.round_rect(Canvas::W - pw - 8, 5, pw, 15, 7, blend(sumc, surface, 60));
    c.text(Canvas::W - 8 - pw / 2, 16, summary, font_small, sumc, Align::Center);

    c.set_clip(0, layout::list_y, Canvas::W, layout::toolbar_y - layout::list_y);
    for (int i = 0; i < layout::visible_rows + 1; i++)
    {
        int idx = s.scroll + i;
        if (idx >= (int)s.rows.size())
            break;
        const GameRow &row = s.rows[idx];
        int y = layout::list_y + i * layout::row_h;
        bool sel = idx == s.cursor;
        if (sel)
        {
            c.fill_rect(0, y, Canvas::W, layout::row_h, blend(accent, bg, 40));
            c.fill_rect(0, y, 3, layout::row_h, accent);
        }
        game_icon(c, 10, y + 1, row, 1);
        c.text(50, y + 15, Canvas::ellipsize(row.title, font_body, 160), font_body, text);
        c.text(50, y + 28, state_short(row.state), font_small,
               row.state == RowState::Synced ? muted : state_color(row.state));
        state_badge(c, 230, y + layout::row_h / 2, row.state);
        if (!sel)
            c.fill_rect(50, y + layout::row_h - 1, Canvas::W - 56, 1, surface2);
    }
    c.reset_clip();

    if (!s.error.empty())
    {
        c.text(128, 80, "Not connected to the cloud", font_body, red, Align::Center);
        c.text(128, 96, "See the top screen, then press Rescan", font_small, muted,
               Align::Center);
    }
    else if (s.rows.empty())
    {
        c.text(128, 80, "Nothing here yet", font_body, muted, Align::Center);
        c.text(128, 96, "Put .sav files on the SD card and rescan", font_small, muted,
               Align::Center);
    }

    // Scrollbar
    int n = (int)s.rows.size();
    if (n > layout::visible_rows)
    {
        int track = layout::toolbar_y - layout::list_y - 8;
        int th = track * layout::visible_rows / n;
        if (th < 12) th = 12;
        int ty = layout::list_y + 4 + (track - th) * s.scroll / (n - layout::visible_rows);
        c.round_rect(Canvas::W - 4, ty, 3, th, 1, line);
    }

    // Toolbar
    c.fill_rect(0, layout::toolbar_y, Canvas::W, Canvas::H - layout::toolbar_y, surface);
    c.fill_rect(0, layout::toolbar_y, Canvas::W, 1, line);
    button(c, layout::btn_sync_x, layout::btn_y, layout::btn_sync_w, layout::btn_h,
           todo ? "Sync " + std::to_string(todo) : "Sync all", true);
    button(c, layout::btn_rescan_x, layout::btn_y, layout::btn_rescan_w, layout::btn_h,
           "Rescan", false);
    c.round_rect(layout::btn_settings_x, layout::btn_y, layout::btn_settings_w, layout::btn_h,
                 6, surface2);
    icon_gear(c, layout::btn_settings_x + 14, layout::btn_y + 11, 6, muted, surface2);
    c.text(layout::btn_settings_x + 24, layout::btn_y + 15, "Setup", font_small, text);
}

int hit_list(const UiState &s, int x, int y)
{
    if (y >= layout::btn_y && y < layout::btn_y + layout::btn_h)
    {
        if (x >= layout::btn_sync_x && x < layout::btn_sync_x + layout::btn_sync_w)
            return HIT_SYNC;
        if (x >= layout::btn_rescan_x && x < layout::btn_rescan_x + layout::btn_rescan_w)
            return HIT_RESCAN;
        if (x >= layout::btn_settings_x && x < layout::btn_settings_x + layout::btn_settings_w)
            return HIT_SETTINGS;
    }
    if (y >= layout::list_y && y < layout::toolbar_y)
    {
        int idx = s.scroll + (y - layout::list_y) / layout::row_h;
        if (idx < (int)s.rows.size())
            return idx;
    }
    return -1;
}

// Bottom screen: login

void draw_login(Canvas &c, const std::string &title, const std::string &qr_url,
                const std::string &url, const std::string &code, int seconds_left)
{
    c.clear(bg);
    header(c, title);

    // QR code of the URL
    uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    uint8_t tmp[qrcodegen_BUFFER_LEN_FOR_VERSION(6)];
    int qx = 12, qy = 30, box = 100;
    c.round_rect(qx, qy, box, box, 6, white);
    if (qrcodegen_encodeText(qr_url.c_str(), tmp, qr, qrcodegen_Ecc_LOW, 1, 6,
                             qrcodegen_Mask_AUTO, true))
    {
        int n = qrcodegen_getSize(qr);
        int m = (box - 8) / n;
        int off = (box - n * m) / 2;
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++)
                if (qrcodegen_getModule(qr, x, y))
                    c.fill_rect(qx + off + x * m, qy + off + y * m, m, m, color_rgb(0, 0, 0));
    }

    int tx = 124;
    c.text(tx, 42, "1. Scan or go to", font_small, muted);
    std::string shown = url;
    for (const char *prefix : { "https://", "http://", "www." })
        if (shown.compare(0, strlen(prefix), prefix) == 0)
            shown = shown.substr(strlen(prefix));
    std::vector<std::string> ul = wrap(shown, font_body, Canvas::W - tx - 6);
    int y = 58;
    for (const std::string &l : ul)
    {
        c.text(tx, y, l, font_body, accent);
        y += 14;
    }
    c.text(tx, y + 10, "2. Enter the code below", font_small, muted);

    char buf[48];
    snprintf(buf, sizeof(buf), "Expires in %d:%02d", seconds_left / 60, seconds_left % 60);
    c.text(tx, y + 26, buf, font_small, muted);

    // The code gets the full width, in the largest font that fits.
    c.round_rect(8, 138, 240, 32, 8, surface);
    const Font *fonts[] = { &font_big, &font_code, &font_title, &font_body };
    const Font *cf = fonts[3];
    for (const Font *f : fonts)
        if (Canvas::text_width(code, *f) <= 228)
        {
            cf = f;
            break;
        }
    c.text(128, 154 + (cf->ascent - cf->descent) / 2 - 2, code, *cf, text, Align::Center);

    c.fill_rect(0, 176, Canvas::W, 16, surface);
    c.text(128, 188, "B Cancel", font_small, muted, Align::Center);
}

void draw_message(Canvas &c, const std::string &title, const std::string &message,
                  const std::string &hint, bool error)
{
    c.clear(bg);
    std::vector<std::string> lines = wrap(message, font_body, 216);
    int h = 30 + (int)lines.size() * 16;
    int y = (Canvas::H - 20 - h) / 2;
    if (error)
    {
        c.fill_circle(128, y, 12, blend(red, bg, 60));
        icon_cross(c, 128, y, 9, red);
        y += 32;
    }
    c.text(128, y, title, font_title, error ? red : text, Align::Center);
    y += 22;
    for (const std::string &l : lines)
    {
        c.text(128, y, l, font_body, muted, Align::Center);
        y += 16;
    }
    c.fill_rect(0, 172, Canvas::W, 20, surface);
    c.text(128, 186, hint, font_small, muted, Align::Center);
}

// Bottom screen: conflict dialog

void draw_conflict(Canvas &c, const GameRow &row, const std::string &local_info,
                   const VersionRow &cloud, int focus)
{
    dim(c);
    c.round_rect(8, 10, 240, 172, 10, surface);
    c.text(128, 30, "Which save do you want to keep?", font_body, text, Align::Center);
    c.text(128, 45, Canvas::ellipsize(row.title, font_small, 220), font_small, muted,
           Align::Center);

    for (int i = 0; i < 2; i++)
    {
        int x = i == 0 ? layout::dlg_local_x : layout::dlg_cloud_x;
        int y = layout::dlg_card_y;
        bool f = focus == i;
        c.round_rect(x, y, layout::dlg_card_w, layout::dlg_card_h, 8,
                     f ? blend(accent, surface, 50) : surface2);
        if (f)
            c.round_rect_outline(x, y, layout::dlg_card_w, layout::dlg_card_h, 8, accent, 2);
        int cx = x + layout::dlg_card_w / 2;
        if (i == 0)
        {
            // Little DS shape
            c.round_rect(cx - 10, y + 10, 20, 12, 2, muted);
            c.round_rect(cx - 10, y + 23, 20, 12, 2, muted);
            c.text(cx, y + 50, "This console", font_body, text, Align::Center);
            c.text(cx, y + 64, Canvas::ellipsize(local_info, font_small, 98), font_small, muted,
                   Align::Center);
        }
        else
        {
            icon_cloud(c, cx, y + 22, 13, muted);
            c.text(cx, y + 50, "Cloud", font_body, text, Align::Center);
            c.text(cx, y + 64, Canvas::ellipsize(format_time(cloud.when), font_small, 98),
                   font_small, muted, Align::Center);
        }
    }
    c.text(128, 146, "The other one stays in the cloud history.", font_small, muted,
           Align::Center);
    c.text(128, 168, "L This console    R Cloud    B Cancel", font_small, muted, Align::Center);
}

int hit_conflict(int x, int y)
{
    if (y >= layout::dlg_card_y && y < layout::dlg_card_y + layout::dlg_card_h)
    {
        if (x >= layout::dlg_local_x && x < layout::dlg_local_x + layout::dlg_card_w)
            return 0;
        if (x >= layout::dlg_cloud_x && x < layout::dlg_cloud_x + layout::dlg_card_w)
            return 1;
    }
    if (y >= 156 && y < 182)
        return 2;
    return -1;
}

// Bottom screen: first start

void draw_first_run(Canvas &c, int focus)
{
    c.clear(bg);
    header(c, "Welcome to Retrosave", true);
    c.text(128, 41, "Where do you want to keep your saves?", font_body, text, Align::Center);

    struct Option { const char *title, *line; };
    const Option opts[2] = {
        { "Retrosave account", "Free, no setup" },
        { "Google Drive", "Your own Drive" },
    };
    for (int i = 0; i < 2; i++)
    {
        int y = layout::fr_card_y + i * (layout::fr_card_h + layout::fr_card_gap);
        bool f = focus == i;
        c.round_rect(layout::fr_card_x, y, layout::fr_card_w, layout::fr_card_h, 8,
                     f ? blend(accent, surface, 40) : surface);
        if (f)
            c.round_rect_outline(layout::fr_card_x, y, layout::fr_card_w, layout::fr_card_h, 8,
                                 accent, 2);
        // Icon tile
        c.round_rect(18, y + 9, 28, 28, 6, i == 0 ? accent : surface2);
        if (i == 0)
            icon_cloud(c, 32, y + 22, 11, white);
        else
        {
            // Drive-like triangle
            c.line(26, y + 29, 32, y + 17, 2.5f, green);
            c.line(32, y + 17, 38, y + 29, 2.5f, yellow);
            c.line(38, y + 29, 26, y + 29, 2.5f, accent);
        }
        c.text(56, y + 20, opts[i].title, font_body, text);
        int lx = 56;
        if (i == 0)
        {
            c.text(lx, y + 35, "Recommended", font_small, green);
            lx += Canvas::text_width("Recommended  ", font_small);
        }
        c.text(lx, y + 35, opts[i].line, font_small, muted);
    }
    c.text(128, 166, "You can change this later in Settings.", font_small, muted, Align::Center);
    c.fill_rect(0, 176, Canvas::W, 16, surface);
    c.text(128, 188, "Up/Down Choose   A Continue", font_small, muted, Align::Center);
}

int hit_first_run(int x, int y)
{
    if (x < layout::fr_card_x || x >= layout::fr_card_x + layout::fr_card_w)
        return -1;
    for (int i = 0; i < 2; i++)
    {
        int cy = layout::fr_card_y + i * (layout::fr_card_h + layout::fr_card_gap);
        if (y >= cy && y < cy + layout::fr_card_h)
            return i;
    }
    return -1;
}

// Bottom screen: progress

void draw_progress(Canvas &c, const std::string &title, const std::string &item, int done,
                   int total)
{
    dim(c);
    c.round_rect(28, 60, 200, 74, 10, surface);
    c.text(128, 82, title, font_body, text, Align::Center);
    c.text(128, 98, Canvas::ellipsize(item, font_small, 180), font_small, muted, Align::Center);
    c.round_rect(44, 108, 168, 8, 4, surface2);
    int w = total > 0 ? 168 * done / total : 0;
    if (w > 0)
        c.round_rect(44, 108, w < 8 ? 8 : w, 8, 4, accent);
    char buf[32];
    snprintf(buf, sizeof(buf), "%d of %d", done, total);
    c.text(128, 128, buf, font_small, muted, Align::Center);
}

// Bottom screen: versions and rollback

static void back_header(Canvas &c, const std::string &title)
{
    c.vgradient(0, 0, Canvas::W, layout::header_h, surface2, surface);
    c.fill_rect(0, layout::header_h - 1, Canvas::W, 1, line);
    c.line(14, 12, 19, 7, 2, accent);
    c.line(14, 12, 19, 17, 2, accent);
    c.text(24, 16, "Back", font_body, accent);
    c.text(128, 17, title, font_title, text, Align::Center);
}

void draw_versions(Canvas &c, const GameRow &row, const std::vector<VersionRow> &versions,
                   int cursor, int scroll)
{
    c.clear(bg);
    back_header(c, "Versions");
    c.text(128, 38, Canvas::ellipsize(row.title, font_small, 236), font_small, muted,
           Align::Center);

    if (versions.empty())
    {
        c.text(128, 92, "No versions in the cloud yet", font_body, muted, Align::Center);
        c.text(128, 108, "Sync this save first", font_small, muted, Align::Center);
    }

    int bottom = layout::ver_list_y + layout::ver_visible * layout::ver_row_h;
    c.set_clip(0, layout::ver_list_y, Canvas::W, bottom - layout::ver_list_y);
    for (int i = 0; i < layout::ver_visible; i++)
    {
        int idx = scroll + i;
        if (idx >= (int)versions.size())
            break;
        const VersionRow &v = versions[idx];
        int y = layout::ver_list_y + i * layout::ver_row_h;
        bool sel = idx == cursor;
        if (sel)
        {
            c.fill_rect(0, y, Canvas::W, layout::ver_row_h, blend(accent, bg, 40));
            c.fill_rect(0, y, 3, layout::ver_row_h, accent);
        }
        Color dot = v.current ? green : (v.backup ? orange : line);
        c.fill_circle(14, y + 15, 4, dot);
        c.text(26, y + 13, format_time(v.when), font_body, text);
        std::string sub = v.device + "  -  " + format_size(v.size);
        if (v.backup)
            sub += "  -  backup";
        c.text(26, y + 26, Canvas::ellipsize(sub, font_small, 150), font_small, muted);
        if (v.current)
        {
            int w = Canvas::text_width("On this console", font_small) + 12;
            c.round_rect(244 - w, y + 7, w, 15, 7, blend(green, bg, 50));
            c.text(244 - w / 2, y + 18, "On this console", font_small, green, Align::Center);
        }
        else if (sel)
            c.text(244, y + 19, "Roll back", font_small, accent, Align::Right);
        if (!sel)
            c.fill_rect(26, y + layout::ver_row_h - 1, Canvas::W - 32, 1, surface2);
    }
    c.reset_clip();

    int n = (int)versions.size();
    if (n > layout::ver_visible)
    {
        int track = bottom - layout::ver_list_y - 8;
        int th = track * layout::ver_visible / n;
        if (th < 12) th = 12;
        int ty = layout::ver_list_y + 4 + (track - th) * scroll / (n - layout::ver_visible);
        c.round_rect(Canvas::W - 4, ty, 3, th, 1, line);
    }

    c.fill_rect(0, 176, Canvas::W, 16, surface);
    c.text(128, 188, "A Roll back to this version   B Back", font_small, muted, Align::Center);
}

int hit_versions(int x, int y, int scroll, int n)
{
    if (y < layout::header_h && x < 70)
        return VER_BACK;
    int bottom = layout::ver_list_y + layout::ver_visible * layout::ver_row_h;
    if (y >= layout::ver_list_y && y < bottom)
    {
        int idx = scroll + (y - layout::ver_list_y) / layout::ver_row_h;
        if (idx < n)
            return idx;
    }
    return -1;
}

void draw_rollback_confirm(Canvas &c, const GameRow &row, const VersionRow &v, int focus)
{
    dim(c);
    c.round_rect(8, 24, 240, 146, 10, surface);
    c.text(128, 46, "Roll back this save?", font_title, text, Align::Center);
    c.text(128, 62, Canvas::ellipsize(row.title, font_small, 220), font_small, muted,
           Align::Center);

    c.round_rect(22, 72, 212, 34, 8, surface2);
    c.text(128, 87, format_time(v.when), font_body, text, Align::Center);
    c.text(128, 100, Canvas::ellipsize(v.device + "  -  " + format_size(v.size), font_small, 200),
           font_small, muted, Align::Center);

    c.text(128, 122, "Your current save stays in the cloud history.", font_small, muted,
           Align::Center);

    for (int i = 0; i < 2; i++)
    {
        bool ok = i == 0;
        int x = ok ? layout::cf_ok_x : layout::cf_cancel_x;
        button(c, x, layout::cf_btn_y, layout::cf_btn_w, layout::cf_btn_h,
               ok ? "Roll back" : "Cancel", ok);
        if (focus == i)
            c.round_rect_outline(x - 2, layout::cf_btn_y - 2, layout::cf_btn_w + 4,
                                 layout::cf_btn_h + 4, 8, ok ? accent : muted, 1);
    }
    c.fill_rect(0, 176, Canvas::W, 16, surface);
    c.text(128, 188, "A Confirm   B Cancel", font_small, muted, Align::Center);
}

int hit_rollback_confirm(int x, int y)
{
    if (y >= layout::cf_btn_y && y < layout::cf_btn_y + layout::cf_btn_h)
    {
        if (x >= layout::cf_ok_x && x < layout::cf_ok_x + layout::cf_btn_w)
            return 0;
        if (x >= layout::cf_cancel_x && x < layout::cf_cancel_x + layout::cf_btn_w)
            return 1;
    }
    return -1;
}

// Bottom screen: update offer

void draw_update_prompt(Canvas &c, const std::string &current, const std::string &next,
                        const std::string &notes, bool can_install, int focus)
{
    c.clear(bg);
    c.round_rect(8, 14, 240, 156, 10, surface);
    c.text(128, 36, "Update available", font_title, text, Align::Center);
    c.text(128, 54, current + "  >  " + next, font_body, accent, Align::Center);

    // First lines of the release notes, or where to get it
    std::string body = can_install ? notes
                                   : "Download the new Retrosave.nds from retrosave.games "
                                     "and copy it to your card.";
    std::vector<std::string> lines = wrap(body, font_small, 216);
    int y = 74;
    for (size_t i = 0; i < lines.size() && i < 4; i++, y += 13)
        c.text(128, y, lines[i], font_small, muted, Align::Center);

    if (can_install)
    {
        for (int i = 0; i < 2; i++)
        {
            bool ok = i == 0;
            int x = ok ? layout::cf_ok_x : layout::cf_cancel_x;
            button(c, x, layout::cf_btn_y, layout::cf_btn_w, layout::cf_btn_h,
                   ok ? "Update" : "Not now", ok);
            if (focus == i)
                c.round_rect_outline(x - 2, layout::cf_btn_y - 2, layout::cf_btn_w + 4,
                                     layout::cf_btn_h + 4, 8, ok ? accent : muted, 1);
        }
    }
    else
    {
        int x = (Canvas::W - layout::cf_btn_w) / 2;
        button(c, x, layout::cf_btn_y, layout::cf_btn_w, layout::cf_btn_h, "OK", true);
    }
    c.fill_rect(0, 176, Canvas::W, 16, surface);
    c.text(128, 188, can_install ? "A Update   B Not now" : "A OK", font_small, muted,
           Align::Center);
}

int hit_update_prompt(int x, int y, bool can_install)
{
    if (!can_install)
    {
        int bx = (Canvas::W - layout::cf_btn_w) / 2;
        bool in = y >= layout::cf_btn_y && y < layout::cf_btn_y + layout::cf_btn_h &&
                  x >= bx && x < bx + layout::cf_btn_w;
        return in ? 0 : -1;
    }
    return hit_rollback_confirm(x, y);
}

// Bottom screen: settings

static void toggle(Canvas &c, int x, int y, bool on)
{
    c.round_rect(x, y, 34, 18, 9, on ? green : surface2);
    c.fill_circle(on ? x + 25 : x + 9, y + 9, 7, white);
}

void draw_settings(Canvas &c, const SettingsView &v)
{
    c.clear(bg);
    c.vgradient(0, 0, Canvas::W, layout::header_h, surface2, surface);
    c.fill_rect(0, layout::header_h - 1, Canvas::W, 1, line);
    c.line(14, 12, 19, 7, 2, accent);
    c.line(14, 12, 19, 17, 2, accent);
    c.text(24, 16, "Back", font_body, accent);
    c.text(128, 17, "Settings", font_title, text, Align::Center);

    for (int i = 0; i < layout::set_rows; i++)
    {
        int y = layout::set_row_y + i * (layout::set_row_h + layout::set_row_gap);
        bool sel = v.selected == i;
        c.round_rect(8, y, 240, layout::set_row_h, 8, sel ? blend(accent, surface, 40) : surface);
        if (sel)
            c.round_rect_outline(8, y, 240, layout::set_row_h, 8, accent, 1);
        int t1 = y + 12, t2 = y + 24;
        if (i == ROW_AUTO)
        {
            c.text(18, t1, "Sync automatically", font_body, text);
            c.text(18, t2, "When the app opens", font_small, muted);
            toggle(c, 204, y + 5, v.auto_sync);
        }
        else if (i == ROW_BACKEND)
        {
            c.text(18, y + 18, "Save to", font_body, text);
            c.line(236, y + 10, 240, y + 14, 1.6f, muted);
            c.line(240, y + 14, 236, y + 18, 1.6f, muted);
            c.text(230, y + 18, v.account ? "Retrosave account" : "Google Drive", font_body,
                   accent, Align::Right);
        }
        else if (i == ROW_STORAGE)
        {
            c.text(18, t1, "Look for saves on", font_body, text);
            c.text(18, t2, v.storage_choice ? "Left/Right or tap to change"
                                            : "Only one card available",
                   font_small, muted);
            int w = Canvas::text_width(v.storage, font_body);
            if (v.storage_choice)
            {
                c.line(236, y + 10, 240, y + 14, 1.6f, muted);
                c.line(240, y + 14, 236, y + 18, 1.6f, muted);
                c.text(230, y + 18, v.storage, font_body, accent, Align::Right);
            }
            else
                c.text(240, y + 18, v.storage, font_body, muted, Align::Right);
            (void)w;
        }
        else if (i == ROW_VERSIONS)
        {
            c.text(18, t1, "Versions to keep", font_body, text);
            c.text(18, t2, v.account ? "Older ones go to the trash" : "Older ones go to the Drive trash",
                   font_small, muted);
            c.round_rect(176, y + 4, 20, 20, 5, surface2);
            c.text(186, y + 19, "-", font_title, text, Align::Center);
            c.text(210, y + 19, std::to_string(v.keep_versions), font_body, text, Align::Center);
            c.round_rect(224, y + 4, 20, 20, 5, surface2);
            c.text(234, y + 19, "+", font_title, text, Align::Center);
        }
        else if (v.account)
        {
            c.text(18, t1, "Unlink this console", font_body, red);
            c.text(18, t2, "Forgets the link; you'll link it again", font_small, muted);
        }
        else
        {
            c.text(18, t1, "Forget Google login", font_body, red);
            c.text(18, t2, "You'll sign in again next time", font_small, muted);
        }
    }

    c.fill_rect(0, 176, Canvas::W, 16, surface);
    c.text(128, 188, "A Change   Left/Right Adjust   B Back   " + v.version, font_small, muted,
           Align::Center);
}

int hit_settings(int x, int y)
{
    if (y < layout::header_h && x < 70)
        return SET_BACK;
    for (int i = 0; i < layout::set_rows; i++)
    {
        int ry = layout::set_row_y + i * (layout::set_row_h + layout::set_row_gap);
        if (y >= ry && y < ry + layout::set_row_h && x >= 8 && x < 248)
        {
            if (i == ROW_VERSIONS && x >= 172 && x < 200)
                return SET_MINUS;
            if (i == ROW_VERSIONS && x >= 220)
                return SET_PLUS;
            return i;
        }
    }
    return -1;
}

// Bottom screen: WiFi

static void footer(Canvas &c, const std::string &s, Color col = muted)
{
    c.fill_rect(0, 176, Canvas::W, 16, surface);
    c.text(128, 188, Canvas::ellipsize(s, font_small, 248), font_small, col, Align::Center);
}

static void wifi_icon(Canvas &c, int x, int y, int bars, Color on, Color off)
{
    // Three bars of rising height, bottom-aligned at y
    for (int i = 0; i < 3; i++)
    {
        int h = 4 + i * 3;
        c.round_rect(x + i * 5, y - h, 3, h, 1, i < bars ? on : off);
    }
}

void draw_wifi_menu(Canvas &c, const WifiMenuView &v)
{
    c.clear(bg);
    header(c, "Choose WiFi");
    if (!v.scan_status.empty())
        c.text(246, 16, v.scan_status, font_small, muted, Align::Right);

    int n = (int)v.rows.size();
    if (n > layout::set_rows)
        n = layout::set_rows;
    for (int i = 0; i < n; i++)
    {
        const WifiMenuRow &r = v.rows[i];
        int y = layout::set_row_y + i * (layout::set_row_h + layout::set_row_gap);
        bool sel = v.selected == i;
        c.round_rect(8, y, 240, layout::set_row_h, 8, sel ? blend(accent, surface, 40) : surface);
        if (sel)
            c.round_rect_outline(8, y, 240, layout::set_row_h, 8, accent, 1);

        int status_w = r.status.empty() ? 0 : Canvas::text_width(r.status, font_small) + 8;
        int text_w = 222 - status_w;
        Color title_col = r.kind == WifiRowKind::Other ? accent : text;
        c.text(18, y + 12, Canvas::ellipsize(r.title, font_body, text_w), font_body, title_col);
        c.text(18, y + 24, Canvas::ellipsize(r.line, font_small, text_w), font_small, muted);
        if (!r.status.empty())
            c.text(240, y + 18, r.status, font_small, r.status_color, Align::Right);
    }
    footer(c, v.footer);
}

int hit_wifi_menu(int x, int y, int n)
{
    if (x < 8 || x >= 248)
        return -1;
    for (int i = 0; i < n && i < layout::set_rows; i++)
    {
        int ry = layout::set_row_y + i * (layout::set_row_h + layout::set_row_gap);
        if (y >= ry && y < ry + layout::set_row_h)
            return i;
    }
    return -1;
}

void draw_wifi_scan(Canvas &c, const std::vector<WifiScanRow> &rows, int cursor, int scroll,
                    const std::string &status)
{
    c.clear(bg);
    back_header(c, "Networks");
    if (rows.empty())
        c.text(128, 96, status, font_body, muted, Align::Center);
    for (int i = 0; i < layout::set_rows; i++)
    {
        int idx = scroll + i;
        if (idx >= (int)rows.size())
            break;
        const WifiScanRow &r = rows[idx];
        int y = layout::set_row_y + i * (layout::set_row_h + layout::set_row_gap);
        bool sel = cursor == idx;
        c.round_rect(8, y, 240, layout::set_row_h, 8, sel ? blend(accent, surface, 40) : surface);
        if (sel)
            c.round_rect_outline(8, y, 240, layout::set_row_h, 8, accent, 1);
        Color tc = r.supported ? text : muted;
        c.text(18, y + 12, Canvas::ellipsize(r.ssid, font_body, 190), font_body, tc);
        std::string line = r.security;
        if (!r.note.empty())
            line += "  " + r.note;
        c.text(18, y + 24, line, font_small, r.supported ? muted : orange);
        wifi_icon(c, 226, y + 20, r.bars, r.supported ? green : muted, theme::line);
    }
    // Scroll hint
    if (scroll > 0)
        c.text(250, 34, "^", font_small, muted, Align::Right);
    if (scroll + layout::set_rows < (int)rows.size())
        c.text(250, 172, "v", font_small, muted, Align::Right);
    footer(c, rows.empty() ? "B Back" : "A Choose   B Back   " + status);
}

int hit_wifi_scan(int x, int y, int scroll, int n)
{
    if (y < layout::header_h && x < 70)
        return SCAN_BACK;
    if (x < 8 || x >= 248)
        return -1;
    for (int i = 0; i < layout::set_rows; i++)
    {
        int ry = layout::set_row_y + i * (layout::set_row_h + layout::set_row_gap);
        if (y >= ry && y < ry + layout::set_row_h && scroll + i < n)
            return scroll + i;
    }
    return -1;
}

// Keyboard

static const char *const kb_layers[3][kb::char_rows] = {
    { "1234567890", "qwertyuiop", "asdfghjkl'", "zxcvbnm,.-" },
    { "!@#$%^&*()", "QWERTYUIOP", "ASDFGHJKL\"", "ZXCVBNM;:_" },
    { "1234567890", "-_=+[]{}\\|", ";:'\",.<>/?", "~`!@#$%^&*" },
};

char kb_char(int key, bool shift, bool symbols)
{
    if (key < 0 || key >= kb::chars)
        return 0;
    int layer = symbols ? 2 : (shift ? 1 : 0);
    return kb_layers[layer][key / kb::cols][key % kb::cols];
}

struct KbRect { int x, y, w, h; };

static KbRect kb_rect(int key)
{
    if (key < kb::chars)
    {
        int r = key / kb::cols, col = key % kb::cols;
        return { 3 + col * 25, kb::key_y + r * kb::key_pitch, 23, kb::key_h };
    }
    int y = kb::key_y + kb::char_rows * kb::key_pitch;
    switch (key)
    {
        case kb::SHIFT: return { 3, y, 46, kb::key_h };
        case kb::SYMBOLS: return { 51, y, 33, kb::key_h };
        case kb::SPACE: return { 86, y, 84, kb::key_h };
        case kb::DEL: return { 172, y, 33, kb::key_h };
        case kb::OK: return { 207, y, 46, kb::key_h };
    }
    return { 0, 0, 0, 0 };
}

int kb_move(int key, int dx, int dy)
{
    // Bottom row keys and the column each stands for
    static const int bottom[5] = { kb::SHIFT, kb::SYMBOLS, kb::SPACE, kb::DEL, kb::OK };
    static const int bottom_col[5] = { 0, 2, 4, 7, 8 };
    auto bottom_of_col = [](int col) {
        if (col <= 1) return 0;
        if (col == 2) return 1;
        if (col <= 6) return 2;
        if (col == 7) return 3;
        return 4;
    };

    if (key < kb::chars)
    {
        int r = key / kb::cols, col = key % kb::cols;
        if (dx)
            col = (col + dx + kb::cols) % kb::cols;
        if (dy)
        {
            r += dy;
            if (r < 0)
                r = kb::char_rows;  // Wrap to the bottom row
            if (r == kb::char_rows)
                return bottom[bottom_of_col(col)];
        }
        return r * kb::cols + col;
    }
    int b = 0;
    for (int i = 0; i < 5; i++)
        if (bottom[i] == key)
            b = i;
    if (dx)
        return bottom[(b + dx + 5) % 5];
    if (dy < 0)
        return (kb::char_rows - 1) * kb::cols + bottom_col[b];
    if (dy > 0)
        return bottom_col[b];  // Wrap to the top row
    return key;
}

void draw_keyboard(Canvas &c, const KeyboardView &v)
{
    c.clear(bg);
    back_header(c, v.title);

    // Text field, showing the end of the text when it doesn't fit
    c.round_rect(8, 29, 240, 23, 6, surface);
    c.round_rect_outline(8, 29, 240, 23, 6, accent, 1);
    if (v.text.empty())
        c.text(16, 45, Canvas::ellipsize(v.placeholder, font_body, 224), font_body, muted);
    else
    {
        std::string shown = v.text;
        bool cut = false;
        while (Canvas::text_width((cut ? "..." : "") + shown, font_body) > 220 && !shown.empty())
        {
            shown.erase(0, 1);
            cut = true;
        }
        int w = c.text(16, 45, (cut ? "..." : "") + shown, font_body, text);
        c.fill_rect(16 + w + 1, 33, 1, 15, accent);
    }

    for (int k = 0; k <= kb::OK; k++)
    {
        KbRect r = kb_rect(k);
        bool focus = v.focus == k;
        bool on = (k == kb::SHIFT && v.shift) || (k == kb::SYMBOLS && v.symbols);
        Color bgc = k == kb::OK ? accent : (on ? blend(accent, surface2, 60) : surface2);
        c.round_rect(r.x, r.y, r.w, r.h, 4, bgc);
        if (focus)
            c.round_rect_outline(r.x, r.y, r.w, r.h, 4, white, 1);
        std::string label;
        if (k < kb::chars)
            label = std::string(1, kb_char(k, v.shift, v.symbols));
        else if (k == kb::SHIFT)
            label = "Shift";
        else if (k == kb::SYMBOLS)
            label = v.symbols ? "abc" : "#+=";
        else if (k == kb::SPACE)
            label = "Space";
        else if (k == kb::DEL)
            label = "Del";
        else if (k == kb::OK)
            label = "OK";
        c.text(r.x + r.w / 2, r.y + 15, label, font_body, k == kb::OK ? white : text,
               Align::Center);
    }

    if (!v.error.empty())
        footer(c, v.error, red);
    else
        footer(c, "A Type   B Delete   L Shift   START OK");
}

int hit_keyboard(int x, int y)
{
    if (y < layout::header_h && x < 70)
        return kb::BACK;
    for (int k = 0; k <= kb::OK; k++)
    {
        KbRect r = kb_rect(k);
        // Touch areas include the gaps between keys
        if (x >= r.x - 1 && x < r.x + r.w + 1 && y >= r.y - 1 && y < r.y + r.h + 1)
            return k;
    }
    return -1;
}
