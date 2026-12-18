#include "game_icon.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>

static std::string strip_ext(const std::string &p)
{
    size_t slash = p.find_last_of('/');
    size_t dot = p.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
        return p;
    return p.substr(0, dot);
}

static bool exists(const std::string &p)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (!f)
        return false;
    fclose(f);
    return true;
}

std::string find_rom_for_save(const std::string &save_path)
{
    std::string base = strip_ext(save_path);
    size_t slash = base.find_last_of('/');
    std::string dir = slash == std::string::npos ? "" : base.substr(0, slash);
    std::string name = slash == std::string::npos ? base : base.substr(slash + 1);

    const char *exts[] = { ".nds", ".NDS", ".dsi", ".srl" };
    for (const char *e : exts)
    {
        std::string p = base + e;
        if (exists(p))
            return p;
    }
    size_t up = dir.find_last_of('/');
    if (up != std::string::npos)
    {
        std::string parent = dir.substr(0, up + 1);
        for (const char *e : exts)
        {
            std::string p = parent + name + e;
            if (exists(p))
                return p;
        }
    }
    return "";
}

static bool read_banner(const std::string &rom_path, uint8_t *banner, size_t len)
{
    FILE *f = fopen(rom_path.c_str(), "rb");
    if (!f)
        return false;
    uint8_t hdr[0x6C];
    bool ok = fread(hdr, 1, sizeof(hdr), f) == sizeof(hdr);
    uint32_t off = hdr[0x68] | (hdr[0x69] << 8) | (hdr[0x6A] << 16) | ((uint32_t)hdr[0x6B] << 24);
    ok = ok && off >= 0x200 && fseek(f, (long)off, SEEK_SET) == 0 &&
         fread(banner, 1, len, f) == len;
    fclose(f);
    return ok;
}

bool load_rom_icon(const std::string &rom_path, Color out[32 * 32])
{
    uint8_t banner[0x240];
    if (!read_banner(rom_path, banner, sizeof(banner)))
        return false;

    const uint8_t *tiles = banner + 0x20;
    const uint8_t *pal = banner + 0x220;
    Color palette[16];
    for (int i = 0; i < 16; i++)
        palette[i] = (Color)(pal[i * 2] | (pal[i * 2 + 1] << 8)) | 0x8000;
    palette[0] &= 0x7FFF;  // Index 0 is transparent

    // 4x4 tiles of 8x8 pixels, 4 bits per pixel
    for (int ty = 0; ty < 4; ty++)
        for (int tx = 0; tx < 4; tx++)
        {
            const uint8_t *t = tiles + (ty * 4 + tx) * 32;
            for (int y = 0; y < 8; y++)
                for (int x = 0; x < 8; x++)
                {
                    uint8_t b = t[y * 4 + x / 2];
                    int idx = (x & 1) ? (b >> 4) : (b & 15);
                    out[(ty * 8 + y) * 32 + tx * 8 + x] = palette[idx];
                }
        }
    return true;
}

std::string load_rom_icon_raw(const std::string &rom_path)
{
    uint8_t banner[0x240];
    if (!read_banner(rom_path, banner, sizeof(banner)))
        return "";
    return std::string((const char *)banner + 0x20, 0x220);
}

std::string load_rom_game_code(const std::string &rom_path)
{
    FILE *f = fopen(rom_path.c_str(), "rb");
    if (!f)
        return "";
    char code[4];
    bool ok = fseek(f, 0x0C, SEEK_SET) == 0 && fread(code, 1, 4, f) == 4;
    fclose(f);
    if (!ok)
        return "";
    std::string out;
    for (char c : code)
    {
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
            return "";
        out += c;
    }
    return out;
}

std::string load_rom_title(const std::string &rom_path)
{
    uint8_t banner[0x440];
    if (!read_banner(rom_path, banner, sizeof(banner)))
        return "";
    // Titles are 128 UTF-16 characters each: Japanese at 0x240, English at 0x340
    const uint8_t *t = banner + 0x340;
    std::string out;
    for (int i = 0; i < 128; i++)
    {
        unsigned c = t[i * 2] | (t[i * 2 + 1] << 8);
        if (c == 0 || c == '\n')
            break;
        if (c < 0x80)
            out += (char)c;
        else if (c < 0x800)
        {
            out += (char)(0xC0 | (c >> 6));
            out += (char)(0x80 | (c & 0x3F));
        }
        else
        {
            out += (char)(0xE0 | (c >> 12));
            out += (char)(0x80 | ((c >> 6) & 0x3F));
            out += (char)(0x80 | (c & 0x3F));
        }
    }
    return out;
}
