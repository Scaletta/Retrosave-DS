// Renders the UI screens to PNG images on a PC, to check layouts without a DS.
// Usage: make -C tools/preview  (writes PNGs to tools/preview/out/)
//
// Game icons: put a PNG named like the save file in tools/preview/icons/,
// e.g. icons/Mario Kart DS.png for "Mario Kart DS.sav". Any size works; it is
// scaled to 32x32. Games without one get a placeholder.
//
// Or use your own ROMs: make -C tools/preview ROMS=/path/to/roms. The first
// .nds files there (sorted by name) replace the demo games, with the title
// and icon from each ROM's banner.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <dirent.h>
#include <string>
#include <vector>

#include "ui/game_icon.h"
#include "ui/screens.h"

static Canvas top, bottom;

// PNG writer without libraries: stored (uncompressed) zlib blocks.
static uint32_t crc32(const unsigned char *d, size_t n, uint32_t c = 0xffffffffu)
{
    for (size_t i = 0; i < n; i++)
    {
        c ^= d[i];
        for (int k = 0; k < 8; k++)
            c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
    }
    return c;
}

static void put_be32(std::string &s, uint32_t v)
{
    for (int i = 3; i >= 0; i--)
        s += (char)((v >> (i * 8)) & 0xff);
}

static void png_chunk(FILE *f, const char *type, const std::string &data)
{
    std::string c(type, 4);
    c += data;
    std::string out;
    put_be32(out, (uint32_t)data.size());
    out += c;
    put_be32(out, crc32((const unsigned char *)c.data(), c.size()) ^ 0xffffffffu);
    fwrite(out.data(), 1, out.size(), f);
}

static void write_png(const std::string &path, int w, int h, const std::vector<unsigned char> &rgb)
{
    std::string raw;  // Filter byte 0 + RGB per row
    for (int y = 0; y < h; y++)
    {
        raw += '\0';
        raw.append((const char *)&rgb[(size_t)y * w * 3], (size_t)w * 3);
    }
    std::string z = "\x78\x01";
    uint32_t s1 = 1, s2 = 0;  // Adler-32
    for (unsigned char ch : raw)
    {
        s1 = (s1 + ch) % 65521;
        s2 = (s2 + s1) % 65521;
    }
    for (size_t pos = 0; pos < raw.size() || pos == 0;)
    {
        size_t n = std::min<size_t>(65535, raw.size() - pos);
        bool last = pos + n >= raw.size();
        z += (char)(last ? 1 : 0);
        z += (char)(n & 0xff);
        z += (char)(n >> 8);
        z += (char)(~n & 0xff);
        z += (char)((~n >> 8) & 0xff);
        z.append(raw, pos, n);
        pos += n;
        if (last)
            break;
    }
    put_be32(z, (s2 << 16) | s1);

    FILE *f = fopen(path.c_str(), "wb");
    if (!f)
    {
        fprintf(stderr, "Can't write %s\n", path.c_str());
        return;
    }
    fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
    std::string ihdr;
    put_be32(ihdr, w);
    put_be32(ihdr, h);
    ihdr += std::string("\x08\x02\x00\x00\x00", 5);  // 8 bit RGB
    png_chunk(f, "IHDR", ihdr);
    png_chunk(f, "IDAT", z);
    png_chunk(f, "IEND", "");
    fclose(f);
}

static void save(const char *name)
{
    // Top and bottom screen stacked with a small gap, like the console, at
    // twice the size.
    const int gap = 8, scale = 2;
    const int w = Canvas::W, h = Canvas::H * 2 + gap;
    std::vector<Color> px;
    px.insert(px.end(), top.px, top.px + Canvas::W * Canvas::H);
    px.insert(px.end(), (size_t)Canvas::W * gap, color_rgb(0x30, 0x30, 0x30));
    px.insert(px.end(), bottom.px, bottom.px + Canvas::W * Canvas::H);

    std::vector<unsigned char> rgb((size_t)w * scale * h * scale * 3);
    for (int y = 0; y < h * scale; y++)
        for (int x = 0; x < w * scale; x++)
        {
            Color c = px[(size_t)(y / scale) * w + x / scale];
            unsigned char *o = &rgb[((size_t)y * w * scale + x) * 3];
            o[0] = (c & 31) * 255 / 31;
            o[1] = ((c >> 5) & 31) * 255 / 31;
            o[2] = ((c >> 10) & 31) * 255 / 31;
        }
    write_png(std::string("out/") + name + ".png", w * scale, h * scale, rgb);
}

// 32x32 RGBA that the Makefile wrote from icons/<name>.png
static bool load_icon(const std::string &name, std::vector<Color> &icon)
{
    FILE *f = fopen(("build/icons/" + name + ".rgba").c_str(), "rb");
    if (!f)
        return false;
    unsigned char px[32 * 32 * 4];
    bool ok = fread(px, 1, sizeof(px), f) == sizeof(px);
    fclose(f);
    if (!ok)
        return false;
    icon.assign(32 * 32, 0);
    for (int i = 0; i < 32 * 32; i++)
        if (px[i * 4 + 3] >= 128)  // DS icons have no partial transparency
            icon[i] = color_rgb(px[i * 4], px[i * 4 + 1], px[i * 4 + 2]);
    return true;
}

static std::vector<Color> fake_icon(int seed)
{
    std::vector<Color> icon(32 * 32);
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 32; x++)
        {
            int dx = x - 16, dy = y - 16;
            bool in = dx * dx + dy * dy < 200;
            icon[y * 32 + x] = in ? color_rgb((x * 8 + seed * 40) & 255, (y * 8) & 255, 160 + seed * 20) : 0;
        }
    return icon;
}

// .nds files in dir, sorted by name
static std::vector<std::string> list_roms(const std::string &dir)
{
    std::vector<std::string> roms;
    DIR *d = opendir(dir.c_str());
    if (!d)
    {
        fprintf(stderr, "Can't open ROM folder %s\n", dir.c_str());
        return roms;
    }
    while (struct dirent *e = readdir(d))
    {
        std::string n = e->d_name;
        if (n.size() > 4 && (n.substr(n.size() - 4) == ".nds" || n.substr(n.size() - 4) == ".NDS"))
            roms.push_back(dir + "/" + n);
    }
    closedir(d);
    std::sort(roms.begin(), roms.end());
    return roms;
}

int main(int argc, char *argv[])
{
    UiState s;
    s.device = "dsi";
    GameRow r;
    r.title = "Pok\xc3\xa9mon Platinum Version"; r.file = "Pokemon Platinum.sav"; r.state = RowState::Upload; r.icon = fake_icon(1);
    s.rows.push_back(r);
    r = GameRow(); r.title = "Mario Kart DS"; r.file = "Mario Kart DS.sav"; r.state = RowState::Synced; r.icon = fake_icon(2);
    s.rows.push_back(r);
    r = GameRow(); r.title = "The Legend of Zelda: Phantom Hourglass"; r.file = "Zelda PH.sav"; r.state = RowState::Conflict;
    s.rows.push_back(r);
    r = GameRow(); r.title = "Animal Crossing: Wild World"; r.file = "ACWW.sav"; r.state = RowState::Download; r.icon = fake_icon(3);
    s.rows.push_back(r);
    r = GameRow(); r.title = "Professor Layton.sav"; r.file = "Professor Layton.sav"; r.state = RowState::CloudOnly;
    s.rows.push_back(r);
    // Real icons from icons/<save name>.png where there is one
    for (GameRow &row : s.rows)
        load_icon(row.file.substr(0, row.file.rfind('.')), row.icon);

    // Or real games from a ROM folder (argument 1)
    if (argc > 1 && argv[1][0])
    {
        std::vector<std::string> roms = list_roms(argv[1]);
        size_t i = 0;
        for (const std::string &rom : roms)
        {
            if (i >= s.rows.size())
                break;
            Color icon[32 * 32];
            if (!load_rom_icon(rom, icon))
                continue;
            GameRow &row = s.rows[i++];
            std::string name = rom.substr(rom.rfind('/') + 1);
            name = name.substr(0, name.size() - 4);
            std::string title = load_rom_title(rom);
            row.title = title.empty() ? name : title;
            row.file = name + ".sav";
            row.icon.assign(icon, icon + 32 * 32);
        }
        printf("ROM icons: %zu of %zu games\n", i, s.rows.size());
    }

    VersionRow v;
    v.when = "2026-12-17T23:12:45.123Z"; v.device = "dsi"; v.size = 524288; v.current = true;
    s.versions.push_back(v);
    v.when = "2026-12-16T19:02:11.000Z"; v.device = "dslite"; v.current = false;
    s.versions.push_back(v);
    v.when = "2026-12-15T08:45:00.000Z"; v.device = "dsi"; v.backup = true;
    s.versions.push_back(v);
    v.when = "2026-12-14T08:45:00.000Z"; v.backup = false;
    s.versions.push_back(v);

    std::vector<BootStep> steps = { { "SD card", StepState::Done }, { "WiFi", StepState::Done },
                                    { "Google account", StepState::Running }, { "Scanning saves", StepState::Pending } };
    draw_boot(top, steps, "v0.1.0-beta");
    draw_login(bottom, "Sign in to Google Drive", "https://www.google.com/device", "https://www.google.com/device", "XKCD-WQRT", 1754);
    save("1_login");
    draw_login(bottom, "Sign in to Google Drive", "https://www.google.com/device", "https://www.google.com/device", "WMWM-WMWM-WMW", 1754);
    save("1b_login_long");
    draw_login(bottom, "Sign in to Google Drive", "https://www.google.com/device", "https://www.google.com/device", "QWER-TYUI", 1754);
    save("1c_login_typical");
    draw_login(bottom, "Link to your Retrosave account", "https://retrosave.games/link?code=QWER-TYUI", "https://retrosave.games/link", "QWER-TYUI", 594);
    save("1d_link_account");

    steps[2].state = StepState::Failed;
    draw_boot(top, steps, "v0.1.0-beta");
    draw_message(bottom, "Can't connect to WiFi", "Set up a connection in the console's settings. DS and DS Lite only support open and WEP networks.", "START Exit", true);
    save("2_error");

    s.toast = "Synced 2 saves";
    draw_details(top, s);
    draw_list(bottom, s);
    save("3_list");

    s.toast.clear();
    s.cursor = 2;
    draw_details(top, s);
    draw_list(bottom, s);
    draw_conflict(bottom, s.rows[2], "Changed here", s.versions[0], 0);
    save("4_conflict");

    s.cursor = 0;
    draw_details(top, s);
    draw_list(bottom, s);
    draw_progress(bottom, "Syncing", "Pokemon Platinum.sav", 1, 3);
    save("5_progress");

    SettingsView sv;
    sv.device = "dsi"; sv.version = "v0.1.0-beta"; sv.selected = 1; sv.auto_sync = true;
    sv.storage = "Flashcard"; sv.storage_choice = true;
    draw_details(top, s);
    draw_settings(bottom, sv);
    save("6_settings");
    sv.account = true; sv.selected = 1;
    draw_settings(bottom, sv);
    save("6b_settings_account");

    draw_first_run(bottom, 0);
    save("0_first_run");

    UiState err;
    err.online = false;
    err.error = "list versions: HTTP 403 Google Drive API has not been used in project 622280242861 before or it is disabled.";
    draw_details(top, err);
    draw_list(bottom, err);
    save("8_cloud_error");

    s.cursor = 1;
    draw_details(top, s);
    draw_versions(bottom, s.rows[1], s.versions, 1, 0);
    save("9_versions");
    draw_versions(bottom, s.rows[1], s.versions, 1, 0);
    draw_rollback_confirm(bottom, s.rows[1], s.versions[1], 0);
    save("9b_rollback_confirm");

    draw_update_prompt(bottom, "v0.1.0-beta", "v0.2.0-beta",
                       "Updates itself from now on. Faster sync on the DSi and a fix for "
                       "saves with long names.", true, 0);
    save("10_update");
    draw_update_prompt(bottom, "v0.1.0-beta", "v0.2.0-beta", "", false, 0);
    save("10b_update_manual");

    WifiMenuView wm;
    wm.rows = {
        { WifiRowKind::Wfc, "Known WFC networks", "From the console's internet settings", "Axolotl Spawn", theme::green },
        { WifiRowKind::Saved, "Phone hotspot", "WPA2  Saved in Retrosave", "In range", theme::green },
        { WifiRowKind::Saved, "Office", "WPA2  Saved in Retrosave", "Not found", theme::muted },
        { WifiRowKind::Other, "Other network...", "Pick a nearby network and type its password", "", theme::muted },
    };
    wm.selected = 1; wm.scan_status = "6 networks";
    wm.footer = "Connecting to Phone hotspot in 3   Any button stops";
    draw_wifi_menu(bottom, wm);
    save("11_wifi_menu");

    std::vector<WifiScanRow> sr = {
        { "Axolotl Spawn 2Ghz", "WPA2", 3, true, "In WFC settings" },
        { "Phone hotspot", "WPA2", 2, true, "Saved" },
        { "Neighbours-5G-and-a-very-long-name-here", "WPA2", 1, true, "" },
        { "Old router", "WPA", 1, false, "WPA isn't supported" },
        { "Cafe", "Open", 0, true, "" },
        { "Library", "WEP", 2, true, "" },
    };
    draw_wifi_scan(bottom, sr, 1, 0, "6 found");
    save("12_wifi_scan");

    KeyboardView kv;
    kv.title = "Password"; kv.placeholder = "Password for Phone hotspot";
    kv.text = "hunter2 is my password"; kv.focus = 14;
    draw_keyboard(bottom, kv);
    save("13_keyboard");
    kv.text = ""; kv.symbols = true; kv.focus = kb::OK; kv.error = "WPA2 passwords have 8 to 63 characters";
    draw_keyboard(bottom, kv);
    save("13b_keyboard_symbols");

    UiState empty;
    draw_details(top, empty);
    draw_list(bottom, empty);
    save("7_empty");
    return 0;
}
