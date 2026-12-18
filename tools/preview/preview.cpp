// Renders the UI screens to PPM images on a PC, to check layouts without a DS.
// Usage: make -C tools/preview  (writes PNGs to tools/preview/out/)
#include <cstdio>
#include <string>

#include "ui/screens.h"

static Canvas top, bottom;

static void save(const char *name)
{
    // Top and bottom screen stacked with a small gap, like the console.
    const int gap = 8;
    std::string path = std::string("out/") + name + ".ppm";
    FILE *f = fopen(path.c_str(), "wb");
    fprintf(f, "P6\n%d %d\n255\n", Canvas::W, Canvas::H * 2 + gap);
    auto put = [&](Color c) {
        int r = (c & 31) * 255 / 31, g = ((c >> 5) & 31) * 255 / 31, b = ((c >> 10) & 31) * 255 / 31;
        fputc(r, f); fputc(g, f); fputc(b, f);
    };
    for (int i = 0; i < Canvas::W * Canvas::H; i++) put(top.px[i]);
    for (int i = 0; i < Canvas::W * gap; i++) put(color_rgb(0x30, 0x30, 0x30));
    for (int i = 0; i < Canvas::W * Canvas::H; i++) put(bottom.px[i]);
    fclose(f);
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

int main()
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
    draw_boot(top, steps, "v0.5.0-beta");
    draw_login(bottom, "Sign in to Google Drive", "https://www.google.com/device", "https://www.google.com/device", "XKCD-WQRT", 1754);
    save("1_login");
    draw_login(bottom, "Sign in to Google Drive", "https://www.google.com/device", "https://www.google.com/device", "WMWM-WMWM-WMW", 1754);
    save("1b_login_long");
    draw_login(bottom, "Sign in to Google Drive", "https://www.google.com/device", "https://www.google.com/device", "QWER-TYUI", 1754);
    save("1c_login_typical");
    draw_login(bottom, "Link to your Retrosave account", "https://retrosave.games/link?code=QWER-TYUI", "https://retrosave.games/link", "QWER-TYUI", 594);
    save("1d_link_account");

    steps[2].state = StepState::Failed;
    draw_boot(top, steps, "v0.5.0-beta");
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
    sv.device = "dsi"; sv.version = "v0.5.0-beta"; sv.selected = 1; sv.auto_sync = true;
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

    draw_update_prompt(bottom, "v0.5.0-beta", "v0.6.0",
                       "Updates itself from now on. Faster sync on the DSi and a fix for "
                       "saves with long names.", true, 0);
    save("10_update");
    draw_update_prompt(bottom, "v0.5.0-beta", "v0.6.0", "", false, 0);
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
