// Retrosave (retrosave.games): sync DS saves with Google Drive or a
// Retrosave account.
//
// Top screen: boot progress, then details of the selected save.
// Bottom screen (touch): login, save list, conflict dialog, settings.
//
// Controls on the save list:
//   Up/Down  select        A      sync all, or resolve the selected conflict
//   Y        restore a cloud-only save to the SD card
//   SELECT   settings      B      rescan          START  exit
//
// A log is written to /retrosave/log.txt.

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <map>
#include <string>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

#include <dswifi9.h>
#include <fat.h>
#include <nds.h>
#include <nds/arm9/dldi.h>

#include "config.h"
#include "core/fileutil.h"
#include "core/manifest.h"
#include "core/wifi_networks.h"
#include "core/scanner.h"
#include "core/sync.h"
#include "cloud_backend.h"
#include "drive_backend.h"
#include "google.h"
#include "http.h"
#include "ui/game_icon.h"
#include "ui/screens.h"
#include "updater.h"

#define LOG_PATH SAVESYNC_DIR "/log.txt"
// Release builds get the version from the git tag (see Makefile).
#ifdef APP_VERSION
#define VERSION  APP_VERSION
#else
#define VERSION  "v0.1.0-beta"
#endif

// Screens

static Canvas g_top;
static Canvas g_bottom;
static u16 *g_top_vram;
static u16 *g_bottom_vram;

static void video_init(void)
{
    videoSetMode(MODE_5_2D);
    videoSetModeSub(MODE_5_2D);
    vramSetBankA(VRAM_A_MAIN_BG);
    vramSetBankC(VRAM_C_SUB_BG);
    int top = bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    int bot = bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
    g_top_vram = bgGetGfxPtr(top);
    g_bottom_vram = bgGetGfxPtr(bot);
    lcdMainOnTop();
}

static void present(Canvas &c, u16 *vram)
{
    DC_FlushRange(c.px, sizeof(c.px));
    dmaCopy(c.px, vram, sizeof(c.px));
}

static void present_top(void) { present(g_top, g_top_vram); }
static void present_bottom(void) { present(g_bottom, g_bottom_vram); }

// Logging

static FILE *g_log = NULL;

static void log_msg(const char *fmt, ...)
{
    if (!g_log)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    // FAT only updates the file size on sync, so flush all the way to the
    // card: otherwise the log is empty if the console is switched off.
    fflush(g_log);
    fsync(fileno(g_log));
}

static void wait_frames(int n)
{
    for (int i = 0; i < n; i++)
        cothread_yield_irq(IRQ_VBLANK);
}

// Boot sequence

enum { STEP_SD, STEP_WIFI, STEP_LOGIN, STEP_SCAN };
static std::vector<BootStep> g_steps = {
    { "SD card", StepState::Pending },
    { "WiFi", StepState::Pending },
    { "Google account", StepState::Pending },
    { "Checking saves", StepState::Pending },
};

static void set_step(int i, StepState st)
{
    g_steps[i].state = st;
    draw_boot(g_top, g_steps, VERSION);
    present_top();
}

static bool g_wifi_on = false;
static bool g_wifi_dsi = false;  // WiFi runs on the DSi's own chip
static bool g_http_on = false;

// FIFO channel and command shared with our ARM7 core (arm7/source/main.c).
#define FIFO_RETROSAVE      FIFO_USER_01
#define RS_CMD_WIFI_RELEASE 1

// On a DSi in DSi mode, WiFi runs on the Atheros chip. DSWiFi can't reset it
// (and Wifi_Deinit() crashes while lwIP runs), so it stays on after the app
// exits, and the DSpico launcher then hangs starting any homebrew. Our ARM7
// core resets the chip and switches the WiFi back to DS mode.
static void release_dsi_wifi(void)
{
    fifoSendValue32(FIFO_RETROSAVE, RS_CMD_WIFI_RELEASE);
    for (int i = 0; i < 120 && !fifoCheckValue32(FIFO_RETROSAVE); i++)
        wait_frames(1);
    bool done = fifoCheckValue32(FIFO_RETROSAVE);
    if (done)
        fifoGetValue32(FIFO_RETROSAVE);
    log_msg("DSi WiFi release: %s\n", done ? "done" : "no answer from ARM7");
}

// Stops networking before leaving the app.
static void shutdown_app(void)
{
    if (g_http_on)
        http_cleanup();
    g_http_on = false;
    if (g_wifi_on)
    {
        Wifi_DisconnectAP();
        Wifi_DisableWifi();
        // Give the ARM7 time to stop the chip (DSWiFi's own card stop).
        wait_frames(30);
        if (g_wifi_dsi)
            release_dsi_wifi();
    }
    g_wifi_on = false;
    if (g_log)
        fclose(g_log);
    g_log = NULL;
}

[[noreturn]] static void quit_app(int code)
{
    shutdown_app();
    exit(code);
}

[[noreturn]] static void fatal(int step, const std::string &title, const std::string &msg)
{
    log_msg("FATAL: %s: %s\n", title.c_str(), msg.c_str());
    if (step >= 0)
        set_step(step, StepState::Failed);
    draw_message(g_bottom, title, msg, "START Exit", true);
    present_bottom();
    while (1)
    {
        wait_frames(1);
        scanKeys();
        if (keysDown() & KEY_START)
        {
            quit_app(1);
        }
    }
}

// Sign-in (Google device flow, or linking to a Retrosave account). Both show
// the same screen: a QR code, a URL and a code to enter.

static std::string g_login_title, g_qr, g_url, g_code;
static std::string g_site_url = DEFAULT_SERVER_URL;  // For the Google helper page

static bool poll_cb(int seconds_left)
{
    draw_login(g_bottom, g_login_title, g_qr, g_url, g_code, seconds_left);
    present_bottom();
    scanKeys();
    return !(keysHeld() & KEY_B);
}

static void show_device_code(const std::string &url, const std::string &code)
{
    g_login_title = "Sign in to Google Drive";
    // Google's page can't take the code from a link, so the QR code opens a
    // page that shows it with a copy button. The text keeps Google's own URL.
    g_qr = cloud_google_helper_url(g_site_url, code);
    g_url = url;
    g_code = code;
    poll_cb(1800);
}

static void show_link_code(const CloudDeviceCode &code)
{
    g_login_title = "Link your Retrosave account";
    g_qr = code.verification_uri_complete;
    g_url = code.verification_uri;
    g_code = code.user_code;
    poll_cb((int)code.expires_in);
}

static time_t g_token_time;

static bool login_drive(const Config &cfg, std::string &access, std::string &err)
{
    std::string refresh = token_load();
    if (!refresh.empty())
    {
        if (google_refresh(cfg, refresh, access, err))
        {
            g_token_time = time(NULL);
            return true;
        }
        log_msg("Saved login failed: %s\n", err.c_str());
    }

    g_site_url = cfg.server_url;
    draw_message(g_bottom, "Sign in", "Contacting Google...", "", false);
    present_bottom();
    bool ok = google_device_login(cfg, show_device_code, poll_cb, refresh, access, err);
    if (!ok)
        return false;
    if (!refresh.empty())
        token_save(refresh);
    g_token_time = time(NULL);
    return true;
}

// Name the account's website shows for this console until the user renames it.
static std::string device_model(const Config &cfg)
{
    if (!cfg.device_name.empty() && cfg.device_name != "nds")
        return cfg.device_name;
    return isDSiMode() ? "Nintendo DSi" : "Nintendo DS";
}

static bool login_account(const Config &cfg, std::string &token, std::string &err)
{
    token = token_load(CLOUD_TOKEN_PATH);
    if (!token.empty())
    {
        std::string email;
        CloudCheck c = cloud_check_token(cfg.server_url, token, email, err);
        if (c == CloudCheck::Ok)
        {
            log_msg("Account: %s\n", email.c_str());
            return true;
        }
        if (c == CloudCheck::Failed)
            return false;  // Keep the link: probably just offline
        log_msg("Console was unlinked: %s\n", err.c_str());
        token_delete(CLOUD_TOKEN_PATH);
        token.clear();
    }

    draw_message(g_bottom, "Link account", "Contacting " + cfg.server_url + "...", "", false);
    present_bottom();
    std::string name;
    if (!cloud_device_login(cfg.server_url, device_model(cfg), VERSION, show_link_code, poll_cb,
                            token, name, err))
        return false;
    log_msg("Linked as '%s'\n", name.c_str());
    token_save(token, CLOUD_TOKEN_PATH);
    return true;
}

// App state

struct App
{
    Config cfg;
    Settings settings;
    Manifest manifest;
    bool account = false;           // Saves go to a Retrosave account
    DriveBackend *drive = nullptr;  // Set when using Google Drive
    CloudBackend *cloud = nullptr;  // Set when using the Retrosave account
    Backend *backend = nullptr;     // The one in use
    SyncEngine *engine = nullptr;
    std::vector<SyncItem> items;
    UiState ui;
    std::map<std::string, std::pair<std::string, std::vector<Color>>> art;  // key -> title, icon
    std::map<std::string, CloudGameInfo> games;  // key -> what the website shows
    int toast_frames = 0;
};

static App g_app;

static const char *manifest_path(void)
{
    return g_app.account ? CLOUD_MANIFEST_PATH : MANIFEST_PATH;
}

static void save_manifest(void)
{
    g_app.manifest.save(manifest_path());
}

// Storage helpers (defined below)
static std::vector<std::string> scan_roots(void);
static std::vector<std::string> storage_drives(void);
static std::string with_drive(const std::string &drive, const std::string &dir);

static void toast(const std::string &msg, Color c)
{
    g_app.ui.toast = msg;
    g_app.ui.toast_color = c;
    g_app.toast_frames = 60 * 4;
}

static RowState row_state(SyncAction a)
{
    switch (a)
    {
        case SyncAction::InSync:
        case SyncAction::UpdateBase: return RowState::Synced;
        case SyncAction::Upload: return RowState::Upload;
        case SyncAction::Download: return RowState::Download;
        case SyncAction::Conflict: return RowState::Conflict;
        case SyncAction::CloudOnly: return RowState::CloudOnly;
    }
    return RowState::Synced;
}

static void load_art(const SyncItem &it)
{
    if (g_app.art.count(it.key))
        return;
    std::string title = it.key;
    if (title.size() > 4)
        title = title.substr(0, title.size() - 4);  // strip ".sav"
    std::vector<Color> icon;
    if (!it.local.path.empty())
    {
        std::string rom = find_rom_for_save(it.local.path);
        if (!rom.empty())
        {
            icon.resize(32 * 32);
            if (!load_rom_icon(rom, icon.data()))
                icon.clear();
            std::string t = load_rom_title(rom);
            if (!t.empty())
                title = t;
            CloudGameInfo &g = g_app.games[it.key];
            g.title = t;
            g.game_code = load_rom_game_code(rom);
            g.icon = load_rom_icon_raw(rom);
        }
    }
    g_app.art[it.key] = { title, icon };
}

// Account only: sends the icons the website doesn't have yet. Quiet on errors;
// it tries again next time.
static void upload_icons(void)
{
    if (!g_app.cloud || !g_app.ui.online)
        return;
    for (const auto &g : g_app.games)
        g_app.cloud->set_game_info(g.first, g.second);
    std::string err;
    int n = g_app.cloud->upload_icons(err);
    if (n)
        log_msg("Sent %d game icons\n", n);
    if (!err.empty())
        log_msg("Icons: %s\n", err.c_str());
}

static void refresh_versions(void)
{
    UiState &ui = g_app.ui;
    ui.versions.clear();
    if (ui.rows.empty())
        return;
    const std::string &key = g_app.items[ui.cursor].key;
    ManifestEntry *m = g_app.manifest.find(key);
    for (const RemoteVersion &v : g_app.engine->versions_of(key))
    {
        VersionRow r;
        r.when = v.created;
        r.device = v.device;
        r.size = v.size;
        r.backup = v.backup;
        r.current = m && m->base_version_id == v.id;
        ui.versions.push_back(r);
    }
}

static void rebuild_rows(void)
{
    UiState &ui = g_app.ui;
    ui.rows.clear();
    for (const SyncItem &it : g_app.items)
    {
        load_art(it);
        GameRow r;
        r.file = it.key;
        r.title = g_app.art[it.key].first;
        r.icon = g_app.art[it.key].second;
        r.state = row_state(it.action);
        ui.rows.push_back(r);
    }
    if (g_app.cloud)
        for (const auto &g : g_app.games)
            g_app.cloud->set_game_info(g.first, g.second);
    if (ui.cursor >= (int)ui.rows.size())
        ui.cursor = (int)ui.rows.size() - 1;
    if (ui.cursor < 0)
        ui.cursor = 0;
    if (ui.cursor < ui.scroll)
        ui.scroll = ui.cursor;
    if (ui.cursor >= ui.scroll + layout::visible_rows)
        ui.scroll = ui.cursor - layout::visible_rows + 1;
    refresh_versions();
}

static void draw_main(void)
{
    draw_details(g_top, g_app.ui);
    draw_list(g_bottom, g_app.ui);
    present_top();
    present_bottom();
}

static void show_progress(const std::string &title, const std::string &item, int done, int total)
{
    draw_list(g_bottom, g_app.ui);
    draw_progress(g_bottom, title, item, done, total);
    present_bottom();
}

// Access tokens last an hour; refresh before long operations.
static void ensure_token(void)
{
    if (!g_app.drive || time(NULL) - g_token_time < 45 * 60)
        return;
    std::string access, err;
    if (google_refresh(g_app.cfg, token_load(), access, err))
    {
        g_app.drive->set_token(access);
        g_token_time = time(NULL);
    }
    else
        log_msg("Token refresh failed: %s\n", err.c_str());
}

static bool scan_and_plan(void)
{
    ensure_token();
    ScanOptions opts;
    opts.roots = scan_roots();
    ScanResult sr = scan_saves(opts);
    for (const std::string &r : opts.roots)
        log_msg("Scan root: %s\n", r.c_str());
    log_msg("Scan: %d saves\n", (int)sr.saves.size());
    for (const std::string &d : sr.duplicates)
        log_msg("  duplicate skipped: %s\n", d.c_str());

    std::string err;
    if (!g_app.engine->plan(sr.saves, g_app.items, err))
    {
        log_msg("Plan failed: %s\n", err.c_str());
        g_app.ui.error = err;
        g_app.ui.online = false;
        rebuild_rows();
        return false;
    }
    g_app.ui.online = true;
    g_app.ui.error.clear();

    // Equal on both sides: just record it, no transfer needed.
    for (SyncItem &it : g_app.items)
        if (it.action == SyncAction::UpdateBase)
            g_app.engine->apply(it, err);
    save_manifest();

    rebuild_rows();
    upload_icons();
    return true;
}

static void sync_all(void)
{
    ensure_token();
    std::vector<int> todo;
    for (size_t i = 0; i < g_app.items.size(); i++)
    {
        SyncAction a = g_app.items[i].action;
        if (a == SyncAction::Upload || a == SyncAction::Download)
            todo.push_back((int)i);
    }
    if (todo.empty())
    {
        int conflicts = 0;
        for (const SyncItem &it : g_app.items)
            if (it.action == SyncAction::Conflict)
                conflicts++;
        toast(conflicts ? "Only conflicts left: pick a save to keep" : "Everything is up to date",
              conflicts ? theme::orange : theme::green);
        return;
    }

    int ok = 0, failed = 0;
    for (size_t n = 0; n < todo.size(); n++)
    {
        SyncItem &it = g_app.items[todo[n]];
        show_progress(it.action == SyncAction::Upload ? "Uploading" : "Downloading",
                      g_app.art[it.key].first, (int)n, (int)todo.size());
        std::string err;
        if (g_app.engine->apply(it, err))
            ok++;
        else
        {
            failed++;
            log_msg("%s: %s\n", it.key.c_str(), err.c_str());
        }
    }
    save_manifest();
    rebuild_rows();
    upload_icons();
    if (failed)
        toast(std::to_string(failed) + " failed, see /retrosave/log.txt", theme::red);
    else
        toast("Synced " + std::to_string(ok) + (ok == 1 ? " save" : " saves"), theme::green);
}

static void resolve_conflict(int idx)
{
    SyncItem &it = g_app.items[idx];
    GameRow row = g_app.ui.rows[idx];
    VersionRow cloud;
    cloud.when = it.remote.created;
    cloud.device = it.remote.device;
    std::string local_info = format_size(it.local.size) + " on SD";

    int focus = 0;
    while (1)
    {
        draw_list(g_bottom, g_app.ui);
        draw_conflict(g_bottom, row, local_info, cloud, focus);
        present_bottom();

        int choice = -1;
        while (choice < 0)
        {
            wait_frames(1);
            scanKeys();
            u16 down = keysDown();
            if (down & (KEY_LEFT | KEY_RIGHT))
            {
                focus ^= 1;
                break;
            }
            if (down & KEY_L)
                choice = 0;
            else if (down & KEY_R)
                choice = 1;
            else if (down & KEY_A)
                choice = focus;
            else if (down & KEY_B)
                choice = 2;
            else if (down & KEY_TOUCH)
            {
                touchPosition t;
                touchRead(&t);
                choice = hit_conflict(t.px, t.py);
            }
        }
        if (choice < 0)
            continue;
        if (choice == 2)
            return;

        ensure_token();
        show_progress("Resolving conflict", row.title, 0, 1);
        std::string err;
        Resolution r = choice == 0 ? Resolution::KeepLocal : Resolution::KeepCloud;
        bool ok = g_app.engine->resolve(it, r, err);
        save_manifest();
        if (!ok)
            log_msg("resolve %s: %s\n", it.key.c_str(), err.c_str());
        rebuild_rows();
        toast(ok ? (choice == 0 ? "Kept this console's save" : "Got the cloud save")
                 : "Failed, see /retrosave/log.txt",
              ok ? theme::green : theme::red);
        return;
    }
}

static void restore_selected(void)
{
    int idx = g_app.ui.cursor;
    SyncItem &it = g_app.items[idx];
    std::string dest = it.local.path;
    if (dest.empty())
    {
        std::string dir = g_app.cfg.restore_dir.empty()
                              ? scan_roots()[0]
                              : with_drive(storage_drives()[0], g_app.cfg.restore_dir);
        mkdir(dir.c_str(), 0777);
        dest = path_join(dir, it.key);
    }
    ensure_token();
    show_progress("Restoring", g_app.ui.rows[idx].title, 0, 1);
    std::string err;
    bool ok = g_app.engine->restore(it.key, it.remote, dest, err);
    save_manifest();
    if (ok)
    {
        it.action = SyncAction::InSync;
        it.has_local = true;
        it.local.path = dest;
        it.local_sha256 = it.remote.sha256;
        toast("Restored to " + dest, theme::green);
    }
    else
    {
        log_msg("restore %s: %s\n", it.key.c_str(), err.c_str());
        toast("Restore failed, see /retrosave/log.txt", theme::red);
    }
    rebuild_rows();
}

// Versions of the selected save, with rollback to any of them.
static void rollback_to(int idx, const RemoteVersion &v, const VersionRow &vr)
{
    SyncItem &it = g_app.items[idx];
    std::string dest = it.local.path;
    if (dest.empty())
    {
        std::string dir = g_app.cfg.restore_dir.empty()
                              ? scan_roots()[0]
                              : with_drive(storage_drives()[0], g_app.cfg.restore_dir);
        mkdir(dir.c_str(), 0777);
        dest = path_join(dir, it.key);
    }
    ensure_token();
    show_progress("Rolling back", g_app.ui.rows[idx].title, 0, 1);
    std::string err;
    bool ok = g_app.engine->rollback(it, v, dest, err);
    save_manifest();
    if (ok)
        toast("Rolled back to " + format_time(vr.when), theme::green);
    else
    {
        log_msg("rollback %s: %s\n", it.key.c_str(), err.c_str());
        toast("Rollback failed, see /retrosave/log.txt", theme::red);
    }
    rebuild_rows();
}

static bool confirm_rollback(const GameRow &row, const std::vector<VersionRow> &rows,
                             int cursor, int scroll)
{
    int focus = 1;  // Cancel by default
    while (1)
    {
        draw_versions(g_bottom, row, rows, cursor, scroll);
        draw_rollback_confirm(g_bottom, row, rows[cursor], focus);
        present_bottom();
        while (1)
        {
            wait_frames(1);
            scanKeys();
            u16 down = keysDown();
            if (down & (KEY_LEFT | KEY_RIGHT))
            {
                focus ^= 1;
                break;
            }
            if (down & KEY_A)
                return focus == 0;
            if (down & KEY_B)
                return false;
            if (down & KEY_TOUCH)
            {
                touchPosition t;
                touchRead(&t);
                int hit = hit_rollback_confirm(t.px, t.py);
                if (hit >= 0)
                    return hit == 0;
            }
        }
    }
}

static void versions_screen(int idx)
{
    const std::string key = g_app.items[idx].key;
    std::vector<RemoteVersion> versions = g_app.engine->versions_of(key);
    const std::vector<VersionRow> &rows = g_app.ui.versions;  // Same order
    GameRow row = g_app.ui.rows[idx];
    int cursor = 0, scroll = 0;
    bool redraw = true;
    while (1)
    {
        int n = (int)rows.size();
        if (redraw)
        {
            draw_details(g_top, g_app.ui);
            draw_versions(g_bottom, row, rows, cursor, scroll);
            present_top();
            present_bottom();
            redraw = false;
        }
        wait_frames(1);
        scanKeys();
        u16 down = keysDown() | (keysDownRepeat() & (KEY_UP | KEY_DOWN));
        if (down & KEY_B)
            return;
        int prev = cursor;
        if ((down & KEY_UP) && cursor > 0)
            cursor--;
        if ((down & KEY_DOWN) && cursor < n - 1)
            cursor++;
        bool pick = (down & KEY_A) && n > 0;
        if (down & KEY_TOUCH)
        {
            touchPosition t;
            touchRead(&t);
            int hit = hit_versions(t.px, t.py, scroll, n);
            if (hit == VER_BACK)
                return;
            if (hit >= 0)
            {
                pick = hit == cursor;
                cursor = hit;
            }
        }
        if (cursor != prev)
        {
            if (cursor < scroll)
                scroll = cursor;
            if (cursor >= scroll + layout::ver_visible)
                scroll = cursor - layout::ver_visible + 1;
            redraw = true;
        }
        if (pick && cursor < (int)versions.size())
        {
            if (rows[cursor].current)
            {
                toast("This console already has that version", theme::accent);
                redraw = true;
                continue;
            }
            if (confirm_rollback(row, rows, cursor, scroll))
            {
                VersionRow vr = rows[cursor];
                rollback_to(idx, versions[cursor], vr);
                return;
            }
            redraw = true;
        }
        if (g_app.toast_frames > 0 && --g_app.toast_frames == 0)
        {
            g_app.ui.toast.clear();
            redraw = true;
        }
    }
}

static int keep_versions(void)
{
    return g_app.settings.keep_versions > 0 ? g_app.settings.keep_versions
                                           : g_app.cfg.keep_versions;
}

// Storage: the DSi's own SD card ("sd:") and/or a flashcard ("fat:", DLDI).

struct StorageOption
{
    std::string id;     // sd, fat, both
    std::string label;
};

static std::vector<StorageOption> g_storage_options;
static std::string g_start_drive;  // Drive the app was started from

static bool drive_ok(const char *root)
{
    DIR *d = opendir(root);
    if (!d)
        return false;
    closedir(d);
    return true;
}

static void detect_storage(void)
{
    bool sd = isDSiMode() && drive_ok("sd:/");
    bool fat = drive_ok("fat:/");
    g_storage_options.clear();
    if (sd)
        g_storage_options.push_back({ "sd", "DSi SD card" });
    if (fat)
        g_storage_options.push_back({ "fat", "Flashcard" });
    if (sd && fat)
        g_storage_options.push_back({ "both", "Both" });

    char cwd[256];
    if (getcwd(cwd, sizeof(cwd)))
    {
        std::string c = cwd;
        size_t colon = c.find(':');
        if (colon != std::string::npos)
            g_start_drive = c.substr(0, colon);
    }
}

// Resolves the storage setting to a valid option id.
static std::string storage_id(void)
{
    const std::string &want = g_app.settings.storage;
    for (const StorageOption &o : g_storage_options)
        if (o.id == want)
            return want;
    // "auto" or not available: the drive the app runs from, else the first one
    for (const StorageOption &o : g_storage_options)
        if (o.id == g_start_drive)
            return o.id;
    return g_storage_options.empty() ? "" : g_storage_options[0].id;
}

static std::string storage_label(void)
{
    std::string id = storage_id();
    for (const StorageOption &o : g_storage_options)
        if (o.id == id)
            return o.label;
    return "This card";
}

static std::vector<std::string> storage_drives(void)
{
    std::string id = storage_id();
    if (id == "both")
        return { "sd", "fat" };
    if (id.empty())
        return { "" };  // No drive prefix: current drive
    return { id };
}

static std::string with_drive(const std::string &drive, const std::string &dir)
{
    if (dir.find(":/") != std::string::npos || drive.empty())
        return dir;  // Already has a drive, or use the current one
    return drive + ":" + (dir.empty() || dir[0] != '/' ? "/" + dir : dir);
}

static std::vector<std::string> scan_roots(void)
{
    std::vector<std::string> roots;
    for (const std::string &drive : storage_drives())
        for (const std::string &d : g_app.cfg.save_dirs)
        {
            std::string r = with_drive(drive, d);
            bool dup = false;
            for (const std::string &x : roots)
                dup |= x == r;
            if (!dup)
                roots.push_back(r);
        }
    return roots;
}

static void cycle_storage(int dir)
{
    int n = (int)g_storage_options.size();
    if (n < 2)
        return;
    std::string cur = storage_id();
    int idx = 0;
    for (int i = 0; i < n; i++)
        if (g_storage_options[i].id == cur)
            idx = i;
    idx = (idx + dir + n) % n;
    g_app.settings.storage = g_storage_options[idx].id;
}

static bool connect_backend(bool account, std::string &err);

// Returns true if the storage or backend choice changed (the caller rescans).
static bool settings_screen(void)
{
    SettingsView v;
    v.device = g_app.cfg.device_name;
    v.version = VERSION;
    std::string storage_before = storage_id();
    bool account_before = g_app.account;
    const int rows = layout::set_rows;
    enum { STORAGE_PREV = 200, STORAGE_NEXT, BACKEND_TOGGLE };

    while (1)
    {
        v.auto_sync = g_app.settings.auto_sync;
        v.keep_versions = keep_versions();
        v.storage = storage_label();
        v.storage_choice = g_storage_options.size() > 1;
        v.account = g_app.settings.backend == "account";
        draw_settings(g_bottom, v);
        present_bottom();

        int action = -1;
        while (action < 0)
        {
            wait_frames(1);
            scanKeys();
            u16 down = keysDown() |
                       (keysDownRepeat() & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT));
            if (down & (KEY_B | KEY_SELECT))
                action = SET_BACK;
            else if (down & KEY_UP)
            {
                v.selected = (v.selected + rows - 1) % rows;
                break;
            }
            else if (down & KEY_DOWN)
            {
                v.selected = (v.selected + 1) % rows;
                break;
            }
            else if (down & (KEY_LEFT | KEY_RIGHT))
            {
                bool left = down & KEY_LEFT;
                if (v.selected == ROW_VERSIONS)
                    action = left ? SET_MINUS : SET_PLUS;
                else if (v.selected == ROW_STORAGE)
                    action = left ? STORAGE_PREV : STORAGE_NEXT;
                else if (v.selected == ROW_BACKEND)
                    action = BACKEND_TOGGLE;
                else
                    break;
            }
            else if (down & KEY_A)
            {
                if (v.selected == ROW_VERSIONS)
                    action = SET_PLUS;
                else if (v.selected == ROW_STORAGE)
                    action = STORAGE_NEXT;
                else if (v.selected == ROW_BACKEND)
                    action = BACKEND_TOGGLE;
                else
                    action = v.selected;
            }
            else if (down & KEY_TOUCH)
            {
                touchPosition t;
                touchRead(&t);
                int hit = hit_settings(t.px, t.py);
                if (hit >= 0 && hit < rows)
                    v.selected = hit;
                if (hit == ROW_VERSIONS)
                    break;  // Tapping the row only selects it
                action = hit == ROW_STORAGE ? STORAGE_NEXT
                         : hit == ROW_BACKEND ? BACKEND_TOGGLE
                                              : hit;
                if (action < 0)
                    break;
            }
        }

        if (action == SET_BACK)
        {
            bool want_account = g_app.settings.backend == "account";
            if (want_account != account_before)
            {
                std::string err;
                if (!connect_backend(want_account, err))
                {
                    // Stay with the old backend.
                    log_msg("Switching backend failed: %s\n", err.c_str());
                    g_app.settings.backend = account_before ? "account" : "drive";
                    settings_save(g_app.settings);
                    toast(err == "cancelled" ? "Cancelled" : "Couldn't switch: " + err, theme::red);
                    return storage_id() != storage_before;
                }
                toast(want_account ? "Now saving to your Retrosave account"
                                   : "Now saving to Google Drive",
                      theme::green);
                return true;
            }
            return storage_id() != storage_before;
        }
        if (action == ROW_AUTO)
            g_app.settings.auto_sync = !g_app.settings.auto_sync;
        else if (action == STORAGE_PREV || action == STORAGE_NEXT)
            cycle_storage(action == STORAGE_NEXT ? 1 : -1);
        else if (action == BACKEND_TOGGLE)
            g_app.settings.backend = g_app.settings.backend == "account" ? "drive" : "account";
        else if (action == SET_MINUS || action == SET_PLUS)
        {
            int n = keep_versions() + (action == SET_PLUS ? 1 : -1);
            if (n < 1) n = 1;
            if (n > 50) n = 50;
            g_app.settings.keep_versions = n;
            g_app.engine->set_keep_versions(n);
        }
        else if (action == ROW_FORGET)
        {
            if (g_app.settings.backend == "account")  // The one shown
            {
                token_delete(CLOUD_TOKEN_PATH);
                toast("Link removed. Also unlink it on the website.", theme::orange);
            }
            else
            {
                token_delete();
                toast("Login removed. You'll sign in next time.", theme::orange);
            }
        }
        else
            continue;
        settings_save(g_app.settings);
    }
}

static bool g_has_google_client = false;

// First start: asks where saves should go. Returns "account" or "drive".
static std::string first_run_choice(void)
{
    int focus = 0;  // Retrosave account
    while (1)
    {
        draw_first_run(g_bottom, focus);
        present_bottom();
        while (1)
        {
            wait_frames(1);
            scanKeys();
            u16 down = keysDown();
            if (down & (KEY_UP | KEY_DOWN | KEY_SELECT))
            {
                focus ^= 1;
                break;
            }
            if (down & (KEY_A | KEY_START))
                return focus == 0 ? "account" : "drive";
            if (down & KEY_TOUCH)
            {
                touchPosition t;
                touchRead(&t);
                int hit = hit_first_run(t.px, t.py);
                if (hit >= 0)
                    return hit == 0 ? "account" : "drive";
            }
        }
    }
}

// Decides the backend before signing in anywhere.
static void choose_backend(void)
{
    Settings &s = g_app.settings;
    if (!g_has_google_client)
    {
        // Without a Google client only the Retrosave account can work.
        if (s.backend != "account")
            log_msg("No Google client: using the Retrosave account\n");
        s.backend = "account";
        return;
    }
    if (!s.backend.empty())
        return;
    // Signed in before this choice existed: keep what was in use.
    if (!token_load().empty())
        s.backend = "drive";
    else if (!token_load(CLOUD_TOKEN_PATH).empty())
        s.backend = "account";
    else
        s.backend = first_run_choice();
    log_msg("Backend chosen: %s\n", s.backend.c_str());
    settings_save(s);
}

// Signs in to Google Drive or the Retrosave account and makes it the backend
// in use, with its own manifest. On failure the current backend stays.
static bool connect_backend(bool account, std::string &err)
{
    const Config &cfg = g_app.cfg;
    Backend *backend = nullptr;
    DriveBackend *drive = nullptr;
    CloudBackend *cloud = nullptr;
    if (account)
    {
        std::string token;
        if (!login_account(cfg, token, err))
            return false;
        backend = cloud = new CloudBackend(cfg.server_url, token);
    }
    else
    {
        if (!g_has_google_client)
        {
            err = "this build has no Google client (see " CONFIG_PATH ")";
            return false;
        }
        std::string access;
        if (!login_drive(cfg, access, err))
            return false;
        backend = drive = new DriveBackend(access);
    }

    delete g_app.engine;
    delete g_app.backend;
    g_app.account = account;
    g_app.backend = backend;
    g_app.drive = drive;
    g_app.cloud = cloud;
    g_app.manifest = Manifest();
    if (!g_app.manifest.load(manifest_path()))
        log_msg("Manifest unreadable, starting fresh\n");
    SyncConfig scfg;
    scfg.device_name = cfg.device_name;
    scfg.keep_versions = keep_versions();
    g_app.engine = new SyncEngine(*backend, g_app.manifest, scfg);
    g_app.ui.service = account ? "Retrosave" : "Google Drive";
    g_app.items.clear();
    g_app.ui.rows.clear();
    g_app.ui.versions.clear();
    g_app.ui.cursor = g_app.ui.scroll = 0;
    log_msg("Backend: %s\n", account ? cfg.server_url.c_str() : "Google Drive");
    return true;
}

// On a DSi, libnds only requires the flashcard (DLDI) drive if argv[0] says
// the ROM came from "fat:". Some loaders (like the DSpico's) start homebrew in
// DSi mode without argv; libnds then requires the DSi's own SD card and fails
// when there is none. If a real DLDI driver is present and there's no argv,
// we were almost certainly started from a flashcard: say so in argv.
static std::string g_boot_info;

static void prefer_flashcard_when_booted_from_it(void)
{
    bool has_argv = __system_argv->argvMagic == ARGV_MAGIC && __system_argv->argc >= 1 &&
                    __system_argv->argv != NULL && __system_argv->argv[0] != NULL;
    const char *dldi = io_dldi_data ? io_dldi_data->friendlyName : "";
    bool dldi_real = io_dldi_data && strcmp(dldi, "Default (No interface)") != 0;

    g_boot_info = std::string("argv0='") + (has_argv ? __system_argv->argv[0] : "") +
                  "' dldi='" + dldi + "'";

    if (!isDSiMode() || has_argv || !dldi_real)
        return;

    static char arg0[] = "fat:/Retrosave.nds";
    static char *args[] = { arg0, NULL };
    __system_argv->argvMagic = ARGV_MAGIC;
    __system_argv->commandLine = arg0;
    __system_argv->length = sizeof(arg0);
    __system_argv->argc = 1;
    __system_argv->argv = args;
    g_boot_info += " (assuming flashcard)";
}

#ifndef WIFI_DEBUG
// WiFi: the user picks the console's WFC settings, one of up to 3 networks
// saved in the app (/retrosave/wifi.ini), or another nearby network.

static std::vector<SavedNetwork> g_nets;
static bool g_ap_seen = false;  // Any network found since WiFi started

static void wifi_nets_load(void)
{
    std::string text;
    if (file_read(WIFI_PATH, text))
        g_nets = wifi_networks_parse(text);
}

static void wifi_nets_save(void)
{
    if (!file_write_safe(WIFI_PATH, wifi_networks_serialize(g_nets)))
        log_msg("WiFi: can't save %s\n", WIFI_PATH);
}

static const char *security_name(Wifi_ApSecurityType t)
{
    switch (t)
    {
        case AP_SECURITY_OPEN: return "Open";
        case AP_SECURITY_WEP: return "WEP";
        case AP_SECURITY_WPA: return "WPA";
        case AP_SECURITY_WPA2: return "WPA2";
        default: return "?";
    }
}

static std::string security_id(Wifi_ApSecurityType t)
{
    return t == AP_SECURITY_OPEN ? "open" : t == AP_SECURITY_WEP ? "wep" : "wpa2";
}

static int signal_bars(int rssi)
{
    if (rssi < 0)  // DSi: dBm
        return rssi > -60 ? 3 : rssi > -72 ? 2 : rssi > -85 ? 1 : 0;
    return rssi >= 40 ? 3 : rssi >= 25 ? 2 : rssi >= 10 ? 1 : 0;  // DS: 0-255
}

// Networks found so far, one entry per SSID (the strongest), strongest first.
static std::vector<Wifi_AccessPoint> wifi_aps(void)
{
    std::vector<Wifi_AccessPoint> aps;
    int n = Wifi_GetNumAP();
    for (int i = 0; i < n; i++)
    {
        Wifi_AccessPoint ap;
        if (Wifi_GetAPData(i, &ap) != WIFI_RETURN_OK || ap.ssid_len == 0)
            continue;
        ap.ssid[sizeof(ap.ssid) - 1] = '\0';
        bool merged = false;
        for (Wifi_AccessPoint &o : aps)
        {
            if (strcmp(o.ssid, ap.ssid) == 0)
            {
                if (signal_bars(ap.rssi) > signal_bars(o.rssi))
                    o = ap;
                merged = true;
            }
        }
        if (!merged)
            aps.push_back(ap);
    }
    std::stable_sort(aps.begin(), aps.end(), [](const Wifi_AccessPoint &a, const Wifi_AccessPoint &b) {
        return signal_bars(a.rssi) > signal_bars(b.rssi);
    });
    if (!aps.empty())
        g_ap_seen = true;
    return aps;
}

static const Wifi_AccessPoint *find_ap(const std::vector<Wifi_AccessPoint> &aps,
                                       const std::string &ssid)
{
    for (const Wifi_AccessPoint &ap : aps)
        if (ssid == ap.ssid)
            return &ap;
    return NULL;
}

static bool ap_usable(const Wifi_AccessPoint &ap)
{
    return (ap.flags & WFLAG_APDATA_COMPATIBLE) != 0;
}

static std::string unusable_reason(const Wifi_AccessPoint &ap)
{
    if (ap.security_type == AP_SECURITY_WPA2 && !g_wifi_dsi)
        return "Needs DSi mode";
    if (ap.security_type == AP_SECURITY_WPA)
        return "WPA isn't supported";
    return "Not supported";
}

// Waits for the connection started before. Returns true when connected.
static bool wifi_wait(const std::string &name)
{
    draw_message(g_bottom, "", "Connecting to " + name + "...", "B Cancel", false);
    present_bottom();
    int st = ASSOCSTATUS_DISCONNECTED;
    for (int frame = 0; frame < 60 * 45; frame++)
    {
        st = Wifi_AssocStatus();
        if (st == ASSOCSTATUS_ASSOCIATED || st == ASSOCSTATUS_CANNOTCONNECT)
            break;
        wait_frames(1);
        scanKeys();
        if (keysDown() & KEY_B)
            break;
    }
    log_msg("WiFi: %s: status %d (%s)\n", name.c_str(), st, ASSOCSTATUS_STRINGS[st]);
    if (st == ASSOCSTATUS_ASSOCIATED)
        return true;
    Wifi_DisconnectAP();
    return false;
}

// Shows a message until A, B or a tap.
static void wifi_notice(const std::string &title, const std::string &msg)
{
    draw_message(g_bottom, title, msg, "A OK", true);
    present_bottom();
    while (1)
    {
        wait_frames(1);
        scanKeys();
        if (keysDown() & (KEY_A | KEY_B | KEY_TOUCH))
            return;
    }
}

// Asks for a password. Returns false if the user went back.
static bool type_password(const Wifi_AccessPoint &ap, std::string &key_out)
{
    KeyboardView v;
    v.title = "Password";
    v.placeholder = std::string("Password for ") + ap.ssid;
    v.focus = kb::OK;
    while (1)
    {
        draw_keyboard(g_bottom, v);
        present_bottom();
        int key = -1;
        while (key < 0)
        {
            wait_frames(1);
            scanKeys();
            u16 down = keysDown() | (keysDownRepeat() & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT));
            if (down & KEY_TOUCH)
            {
                touchPosition t;
                touchRead(&t);
                key = hit_keyboard(t.px, t.py);
            }
            else if (down & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT))
            {
                v.focus = kb_move(v.focus, (down & KEY_RIGHT) ? 1 : (down & KEY_LEFT) ? -1 : 0,
                                  (down & KEY_DOWN) ? 1 : (down & KEY_UP) ? -1 : 0);
                break;
            }
            else if (down & KEY_A)
                key = v.focus;
            else if (down & KEY_B)
                key = kb::DEL;
            else if (down & KEY_L)
                key = kb::SHIFT;
            else if (down & KEY_R)
                key = kb::SYMBOLS;
            else if (down & KEY_START)
                key = kb::OK;
            else if (down & KEY_SELECT)
                key = kb::BACK;
        }
        if (key < 0)
            continue;  // Only moved the focus

        v.error.clear();
        if (key == kb::BACK)
            return false;
        if (key == kb::SHIFT)
            v.shift = !v.shift;
        else if (key == kb::SYMBOLS)
            v.symbols = !v.symbols;
        else if (key == kb::DEL)
        {
            if (!v.text.empty())
                v.text.pop_back();
        }
        else if (key == kb::SPACE || key < kb::chars)
        {
            if ((int)v.text.size() < kb::max_len)
                v.text += key == kb::SPACE ? ' ' : kb_char(key, v.shift, v.symbols);
            if (key < kb::chars)
                v.shift = false;  // Shift is for one character
        }
        else if (key == kb::OK)
        {
            if (ap.security_type == AP_SECURITY_WEP)
            {
                if (wifi_wep_key(v.text, key_out))
                    return true;
                v.error = "WEP keys have 5 or 13 characters, or 10 or 26 hex digits";
            }
            else
            {
                if (wifi_wpa_key_ok(v.text))
                {
                    key_out = v.text;
                    return true;
                }
                v.error = "WPA2 passwords have 8 to 63 characters";
            }
        }
    }
}

static bool connect_with_key(Wifi_AccessPoint ap, const std::string &key)
{
    Wifi_SetIP(0, 0, 0, 0, 0);  // DHCP
    if (Wifi_ConnectSecureAP(&ap, key.empty() ? NULL : key.data(), key.size()) != 0)
        return false;
    return wifi_wait(ap.ssid);
}

// Saved network: connect with its stored key.
static bool connect_saved(const SavedNetwork &net, const std::vector<Wifi_AccessPoint> &aps)
{
    const Wifi_AccessPoint *ap = find_ap(aps, net.ssid);
    if (!ap)
    {
        wifi_notice("Not in range", net.ssid + " wasn't found nearby.");
        return false;
    }
    if (!ap_usable(*ap))
    {
        wifi_notice("Can't use " + net.ssid, unusable_reason(*ap) + ".");
        return false;
    }
    std::string key = net.key;
    if (net.security == "wep")
    {
        std::string bytes;
        if (wifi_wep_key(net.key, bytes))
            key = bytes;
    }
    if (connect_with_key(*ap, key))
        return true;
    wifi_notice("Can't connect", "Couldn't connect to " + net.ssid +
                                     ". If its password changed, forget it with Y and add it "
                                     "again under Other network.");
    return false;
}

static bool connect_wfc(void)
{
    Wifi_AutoConnect();
    if (wifi_wait("a known network"))
        return true;
    wifi_notice("Can't connect",
                isDSiMode() ? "None of the networks in the DSi's internet settings could be "
                              "reached."
                            : "None of the networks in the console's settings could be reached. "
                              "DS mode only supports open and WEP networks.");
    return false;
}

// Other network: pick from the scan, type the password, save it.
// Returns 1 connected, 0 not, and sets via_wfc when the WFC settings were used.
static bool connect_other(bool &via_wfc)
{
    via_wfc = false;
    int cursor = 0, scroll = 0;
    while (1)
    {
        std::vector<Wifi_AccessPoint> aps = wifi_aps();
        std::vector<WifiScanRow> rows;
        for (const Wifi_AccessPoint &ap : aps)
        {
            WifiScanRow r;
            r.ssid = ap.ssid;
            r.security = security_name(ap.security_type);
            r.bars = signal_bars(ap.rssi);
            r.supported = ap_usable(ap);
            if (!r.supported)
                r.note = unusable_reason(ap);
            else if (ap.flags & WFLAG_APDATA_CONFIG_IN_WFC)
                r.note = "In WFC settings";
            else
            {
                for (const SavedNetwork &n : g_nets)
                    if (n.ssid == ap.ssid)
                        r.note = "Saved";
            }
            rows.push_back(r);
        }
        int n = (int)rows.size();
        if (cursor >= n)
            cursor = n > 0 ? n - 1 : 0;
        if (cursor < scroll)
            scroll = cursor;
        if (cursor >= scroll + layout::set_rows)
            scroll = cursor - layout::set_rows + 1;
        draw_wifi_scan(g_bottom, rows, cursor, scroll,
                       n == 0 ? "Searching for networks..." : std::to_string(n) + " found");
        present_bottom();

        // Redraw twice a second for new networks, or on input
        int pick = -1;
        for (int f = 0; f < 30 && pick < 0; f++)
        {
            wait_frames(1);
            scanKeys();
            u16 down = keysDown() | (keysDownRepeat() & (KEY_UP | KEY_DOWN));
            if (down & KEY_B)
                return false;
            if ((down & KEY_DOWN) && cursor + 1 < n)
            {
                cursor++;
                break;
            }
            if ((down & KEY_UP) && cursor > 0)
            {
                cursor--;
                break;
            }
            if ((down & KEY_A) && n > 0)
                pick = cursor;
            if (down & KEY_TOUCH)
            {
                touchPosition t;
                touchRead(&t);
                int hit = hit_wifi_scan(t.px, t.py, scroll, n);
                if (hit == SCAN_BACK)
                    return false;
                if (hit >= 0)
                    pick = hit;
            }
        }
        if (pick < 0)
            continue;

        const Wifi_AccessPoint ap = aps[pick];
        cursor = pick;
        if (!ap_usable(ap))
        {
            wifi_notice("Can't use this network", unusable_reason(ap) + ".");
            continue;
        }
        if (ap.flags & WFLAG_APDATA_CONFIG_IN_WFC)
        {
            // Its password is in the console's settings already
            Wifi_AccessPoint copy = ap;
            Wifi_ConnectWfcAP(&copy);
            if (wifi_wait(ap.ssid))
            {
                via_wfc = true;
                return true;
            }
            wifi_notice("Can't connect", std::string("Couldn't connect to ") + ap.ssid + ".");
            continue;
        }
        std::string key;
        if (ap.security_type != AP_SECURITY_OPEN && !type_password(ap, key))
            continue;
        if (connect_with_key(ap, key))
        {
            SavedNetwork net;
            net.ssid = ap.ssid;
            net.security = security_id(ap.security_type);
            // WEP keys are stored as typed (hex stays hex)
            net.key = key;
            if (ap.security_type == AP_SECURITY_WEP)
            {
                // type_password returned the bytes; keep printable keys only
                bool printable = true;
                for (char ch : key)
                    printable = printable && ch >= 0x20 && ch < 0x7f;
                if (!printable)
                {
                    static const char *hex = "0123456789abcdef";
                    net.key.clear();
                    for (unsigned char ch : key)
                    {
                        net.key += hex[ch >> 4];
                        net.key += hex[ch & 15];
                    }
                }
            }
            wifi_networks_remember(g_nets, net);
            wifi_nets_save();
            return true;
        }
        wifi_notice("Can't connect", std::string("Couldn't connect to ") + ap.ssid +
                                         ". Check the password and try again.");
    }
}

[[noreturn]] static void wifi_needs_restart(void)
{
    fatal(STEP_WIFI, "WiFi needs a restart",
          "No networks were found. If Retrosave already ran since the DSi was switched on, "
          "turn the DSi off and on again: its WiFi chip only starts once per power-on.");
}

// The WiFi menu. Returns once connected.
static void wifi_choose_and_connect(void)
{
    wifi_nets_load();
    Wifi_ScanMode();
    std::string &last = g_app.settings.wifi_last;

    bool user_moved = false;     // Stops the auto-connect
    int selected = -1;
    int countdown = -1;          // Frames until auto-connect
    int frames = 0;
    while (1)
    {
        std::vector<Wifi_AccessPoint> aps = wifi_aps();

        // Rows: WFC, saved networks, other
        WifiMenuView v;
        std::vector<bool> available;
        {
            WifiMenuRow r;
            r.kind = WifiRowKind::Wfc;
            r.title = "Known WFC networks";
            r.line = isDSiMode() ? "From the DSi's internet settings"
                                 : "From the console's WFC settings";
            for (const Wifi_AccessPoint &ap : aps)
            {
                if ((ap.flags & WFLAG_APDATA_CONFIG_IN_WFC) && ap_usable(ap))
                {
                    r.status = ap.ssid;
                    r.status_color = theme::green;
                    break;
                }
            }
            available.push_back(!r.status.empty());
            if (r.status.empty())
                r.status = "None found";
            if (r.status.size() > 16)
                r.status = r.status.substr(0, 15) + "...";
            v.rows.push_back(r);
        }
        for (const SavedNetwork &n : g_nets)
        {
            WifiMenuRow r;
            r.kind = WifiRowKind::Saved;
            r.title = n.ssid;
            r.line = (n.security == "wpa2" ? "WPA2" : n.security == "wep" ? "WEP" : "Open") +
                     std::string("  Saved in Retrosave");
            const Wifi_AccessPoint *ap = find_ap(aps, n.ssid);
            bool ok = ap && ap_usable(*ap);
            if (ok)
            {
                r.status = "In range";
                r.status_color = theme::green;
            }
            else if (ap)
            {
                r.status = unusable_reason(*ap);
                r.status_color = theme::orange;
            }
            else
                r.status = "Not found";
            available.push_back(ok);
            v.rows.push_back(r);
        }
        {
            WifiMenuRow r;
            r.kind = WifiRowKind::Other;
            r.title = "Other network...";
            r.line = "Pick a nearby network and type its password";
            available.push_back(false);
            v.rows.push_back(r);
        }
        int n = (int)v.rows.size();

        // Until the user does something: preselect the last used choice if it's
        // in range, else another saved network in range, else WFC.
        if (!user_moved)
        {
            int last_row = 0;
            for (int i = 1; i <= (int)g_nets.size(); i++)
                if (last == g_nets[i - 1].ssid)
                    last_row = i;
            int pick = -1;
            if (available[last_row])
                pick = last_row;
            for (int i = 1; pick < 0 && i <= (int)g_nets.size(); i++)
                if (available[i])
                    pick = i;
            if (pick < 0 && available[0])
                pick = 0;
            if (pick >= 0 && pick != selected)
            {
                selected = pick;
                countdown = 3 * 60;
            }
            if (selected < 0)
                selected = last_row;
        }
        if (selected >= n)
            selected = n - 1;
        v.selected = selected;
        v.scan_status = aps.empty() ? "Searching..." : std::to_string(aps.size()) + " networks";
        if (countdown >= 0)
            v.footer = "Connecting to " + (selected == 0 ? std::string("a known network")
                                                         : v.rows[selected].title) +
                       " in " + std::to_string(countdown / 60 + 1) + "   Any button stops";
        else
            v.footer = selected > 0 && selected <= (int)g_nets.size()
                           ? "A Connect   Y Forget   START Exit"
                           : "A Connect   START Exit";
        draw_wifi_menu(g_bottom, v);
        present_bottom();

        // DSi WiFi that never finds anything is most likely the "only once
        // per power-on" problem.
        if (g_wifi_dsi && !g_ap_seen && frames > 12 * 60)
            wifi_needs_restart();

        // Input, or redraw every 15 frames for the scan and countdown
        int choose = -1;
        for (int f = 0; f < 15 && choose < 0; f++)
        {
            wait_frames(1);
            frames++;
            if (countdown > 0 && --countdown == 0)
            {
                choose = selected;
                break;
            }
            scanKeys();
            u16 down = keysDown() | (keysDownRepeat() & (KEY_UP | KEY_DOWN));
            if (!down)
                continue;
            user_moved = true;
            countdown = -1;
            if (down & KEY_START)
                quit_app(0);
            if (down & KEY_DOWN)
            {
                selected = (selected + 1) % n;
                break;
            }
            if (down & KEY_UP)
            {
                selected = (selected + n - 1) % n;
                break;
            }
            if (down & KEY_A)
                choose = selected;
            if ((down & KEY_Y) && selected > 0 && selected <= (int)g_nets.size())
            {
                log_msg("WiFi: forgetting %s\n", g_nets[selected - 1].ssid.c_str());
                wifi_networks_forget(g_nets, g_nets[selected - 1].ssid);
                wifi_nets_save();
                break;
            }
            if (down & KEY_TOUCH)
            {
                touchPosition t;
                touchRead(&t);
                int hit = hit_wifi_menu(t.px, t.py, n);
                if (hit >= 0)
                {
                    selected = hit;
                    choose = hit;
                }
            }
            break;
        }
        if (choose < 0)
            continue;

        bool ok = false;
        std::string used;
        WifiRowKind kind = v.rows[choose].kind;
        if (kind == WifiRowKind::Wfc)
        {
            ok = connect_wfc();
            used = "wfc";
        }
        else if (kind == WifiRowKind::Saved)
        {
            SavedNetwork net = g_nets[choose - 1];
            ok = connect_saved(net, aps);
            if (ok)
            {
                wifi_networks_remember(g_nets, net);  // Most recently used first
                wifi_nets_save();
                used = net.ssid;
            }
        }
        else
        {
            bool via_wfc = false;
            ok = connect_other(via_wfc);
            if (ok)
                used = via_wfc ? "wfc" : g_nets[0].ssid;
        }
        if (ok)
        {
            if (last != used)
            {
                last = used;
                settings_save(g_app.settings);
            }
            return;
        }
        if (g_wifi_dsi && !g_ap_seen)
            wifi_needs_restart();
        // Back to the menu; don't auto-connect again
        user_moved = true;
        countdown = -1;
        Wifi_ScanMode();
    }
}
#endif

#ifdef WIFI_DEBUG
// Debug builds (make WIFI_DEBUG=1): show DSWiFi's ARM7 log on the bottom
// screen while connecting, to see where a WiFi start hangs.
static void wifi_debug_vblank(void)
{
    consoleArm7Flush();
}

static bool wifi_debug_connect(unsigned int flags)
{
    PrintConsole *con = consoleDemoInit();
    consoleArm7Setup(con, 4096);
    irqSet(IRQ_VBLANK, wifi_debug_vblank);
    irqEnable(IRQ_VBLANK);
    printf("WiFi debug, %s\n", (flags & WIFI_ATTEMPT_DSI_MODE) ? "DSi mode" : "DS mode");

    bool ok = Wifi_InitDefault(flags & ~WFC_CONNECT);
    printf("InitDefault: %d\n", ok);
    int st = ASSOCSTATUS_CANNOTCONNECT;
    if (ok)
    {
        Wifi_AutoConnect();
        int last = -1;
        for (int i = 0; i < 60 * 40; i++)
        {
            st = Wifi_AssocStatus();
            if (st != last)
                printf("Assoc status: %d\n", st);
            last = st;
            if (st == ASSOCSTATUS_ASSOCIATED || st == ASSOCSTATUS_CANNOTCONNECT)
                break;
            swiWaitForVBlank();
        }
    }
    printf("Result: %s. Press A\n", st == ASSOCSTATUS_ASSOCIATED ? "connected" : "failed");
    do
    {
        swiWaitForVBlank();
        scanKeys();
    } while (!(keysDown() & KEY_A));
    irqSet(IRQ_VBLANK, NULL);
    consoleArm7Disable();
    video_init();
    return st == ASSOCSTATUS_ASSOCIATED;
}
#endif

// Self-update

static std::string g_self_path;  // The running .nds, if the loader told us

static bool update_progress(long long done, long long total)
{
    static long long shown = -1;
    if (done < shown)
        shown = -1;  // New download
    if (shown < 0 || done - shown >= 16 * 1024 || done == total)
    {
        shown = done;
        draw_message(g_bottom, "", "", "B Cancel", false);
        draw_progress(g_bottom, "Downloading update", format_size(done) + " of " +
                      format_size(total), (int)(done / 1024), (int)(total / 1024));
        present_bottom();
    }
    scanKeys();
    return !(keysDown() & KEY_B);
}

static void wait_for_a(void)
{
    while (1)
    {
        wait_frames(1);
        scanKeys();
        if (keysDown() & (KEY_A | KEY_TOUCH))
            return;
    }
}

// Asks the server for a newer version and offers to install it. Returns only
// if the app keeps running (no update, declined or failed).
static void check_for_update(void)
{
    if (!g_app.cfg.check_updates)
        return;
    draw_message(g_bottom, "", "Checking for updates...", "", false);
    present_bottom();

    UpdateInfo info;
    std::string err;
    UpdateCheck r = update_check(g_app.cfg.server_url, VERSION, info, err);
    if (r == UpdateCheck::Failed)
        log_msg("Update check failed: %s\n", err.c_str());
    if (r != UpdateCheck::Available)
        return;
    log_msg("Update available: %s (running from '%s')\n", info.version.c_str(),
            g_self_path.c_str());

    bool can = update_can_install() && !g_self_path.empty();
    int focus = 0;
    int choice = -1;  // 0 update (or OK), 1 not now
    while (choice < 0)
    {
        draw_update_prompt(g_bottom, VERSION, info.version, info.notes, can, focus);
        present_bottom();
        wait_frames(1);
        scanKeys();
        u16 down = keysDown();
        if (down & KEY_LEFT)
            focus = 1;
        if (down & KEY_RIGHT)
            focus = 0;
        if (down & KEY_A)
            choice = can ? focus : 0;
        if (down & KEY_B)
            choice = 1;
        if (down & KEY_TOUCH)
        {
            touchPosition t;
            touchRead(&t);
            choice = hit_update_prompt(t.px, t.py, can);
        }
    }
    if (!can || choice != 0)
        return;

    log_msg("Updating to %s from %s\n", info.version.c_str(), info.url.c_str());
    if (!update_install(info, g_self_path, update_progress, err))
    {
        log_msg("Update failed: %s\n", err.c_str());
        draw_message(g_bottom, "Update failed", err, "A Continue", true);
        present_bottom();
        wait_for_a();
        return;
    }

    log_msg("Updated to %s\n", info.version.c_str());
    draw_message(g_bottom, "Updated to " + info.version,
                 "Start Retrosave again to use the new version.", "A Close the app", false);
    present_bottom();
    wait_for_a();
    quit_app(0);
}

int main(int argc, char *argv[])
{
    defaultExceptionHandler();
    video_init();

    set_step(STEP_SD, StepState::Running);
    draw_message(g_bottom, "", "Starting...", "", false);
    present_bottom();

    prefer_flashcard_when_booted_from_it();
    if (!fatInitDefault())
        fatal(STEP_SD, "Can't read the card",
              std::string(isDSiMode() ? "DSi mode: the SD card or flashcard could not be "
                                        "opened. "
                                      : "The flashcard could not be opened. Its DLDI driver "
                                        "may be missing. ") +
                  g_boot_info);
    detect_storage();

    // The app's own files (/retrosave) live on the card that has a config, or
    // else on the card the app was started from.
    // Move the app folder from its old name (before the rename to Retrosave).
    for (const StorageOption &o : g_storage_options)
    {
        if (o.id == "both")
            continue;
        std::string from = o.id + ":" OLD_SAVESYNC_DIR, to = o.id + ":" SAVESYNC_DIR;
        if (drive_ok(from.c_str()) && !drive_ok(to.c_str()))
            rename(from.c_str(), to.c_str());
    }

    std::string home;
    for (const StorageOption &o : g_storage_options)
    {
        if (o.id == "both")
            continue;
        FILE *f = fopen((o.id + ":" CONFIG_PATH).c_str(), "r");
        if (f)
        {
            fclose(f);
            home = o.id;
            break;
        }
    }
    if (home.empty())
        home = g_start_drive.empty() && !g_storage_options.empty() ? g_storage_options[0].id
                                                                   : g_start_drive;
    if (!home.empty())
        chdir((home + ":/").c_str());

    mkdir(SAVESYNC_DIR, 0777);
#ifdef WIFI_DEBUG
    g_log = fopen(LOG_PATH, "a");  // Keep the earlier starts for comparing
    if (g_log)
        fputs("\n----\n", g_log);
#else
    g_log = fopen(LOG_PATH, "w");
#endif
    log_msg("Retrosave " VERSION " (%s)\n", isDSiMode() ? "DSi mode" : "DS mode");
    log_msg("Boot: %s\n", g_boot_info.c_str());
    g_self_path = update_self_path();
    update_cleanup(g_self_path);  // A finished update leaves the old .nds as .bak
    log_msg("Storage: %d option(s), started from '%s', home '%s'\n",
            (int)g_storage_options.size(), g_start_drive.c_str(), home.c_str());

    Config &cfg = g_app.cfg;
    g_has_google_client = config_load(cfg);
    settings_load(g_app.settings);
    choose_backend();
    http_set_verify(cfg.verify_tls);
    set_step(STEP_SD, StepState::Done);

    set_step(STEP_WIFI, StepState::Running);
    draw_message(g_bottom, "", "Connecting to WiFi...", "", false);
    present_bottom();
    unsigned int wifi_flags = WFC_CONNECT | (cfg.dsi_wifi ? WIFI_ATTEMPT_DSI_MODE : 0);
    log_msg("WiFi: %s\n", cfg.dsi_wifi && isDSiMode() ? "DSi mode" : "DS mode");
    g_wifi_dsi = cfg.dsi_wifi && isDSiMode();
#ifdef WIFI_DEBUG
    bool wifi_ok = wifi_debug_connect(wifi_flags);
    g_wifi_on = Wifi_CheckInit();  // Also when connecting failed: still shut it down
    if (!wifi_ok)
        fatal(STEP_WIFI, "Can't connect to WiFi", "See the debug log.");
#else
    bool wifi_ok = Wifi_InitDefault(wifi_flags & ~WFC_CONNECT);
    g_wifi_on = Wifi_CheckInit();  // Also when connecting failed: still shut it down
    if (!wifi_ok)
        fatal(STEP_WIFI, "Can't start WiFi", "The WiFi hardware didn't start.");
    wifi_choose_and_connect();
#endif
    g_http_on = http_init();
    if (!g_http_on)
        fatal(STEP_WIFI, "Network error", "The network library failed to start.");
    set_step(STEP_WIFI, StepState::Done);

    // Before signing in, so a version whose sign-in broke can still update.
    check_for_update();

    bool account = g_app.settings.backend == "account";
    g_steps[STEP_LOGIN].label = account ? "Retrosave account" : "Google account";
    set_step(STEP_LOGIN, StepState::Running);
    std::string err;
    time_t now = time(NULL);
    if (gmtime(&now)->tm_year + 1900 < 2025)
        log_msg("Warning: clock looks wrong\n");
    if (!connect_backend(account, err))
    {
        if (err == "cancelled")
        {
            // Never signed in: ask again where saves go on the next start.
            if (token_load().empty() && token_load(CLOUD_TOKEN_PATH).empty())
            {
                g_app.settings.backend.clear();
                settings_save(g_app.settings);
            }
            fatal(STEP_LOGIN, "Sign-in cancelled", "Start the app again to sign in.");
        }
        bool clock_bad = gmtime(&now)->tm_year + 1900 < 2025;
        fatal(STEP_LOGIN, "Sign-in failed",
              err + (clock_bad ? ". The console's clock looks wrong; secure connections "
                                 "need the right date." : ""));
    }
    set_step(STEP_LOGIN, StepState::Done);

    set_step(STEP_SCAN, StepState::Running);
    draw_message(g_bottom, "", "Looking for saves...", "", false);
    present_bottom();
    g_app.ui.device = cfg.device_name;

    scan_and_plan();
    set_step(STEP_SCAN, StepState::Done);

    if (g_app.settings.auto_sync && g_app.ui.online)
        sync_all();

    bool redraw = true;
    while (1)
    {
        if (redraw)
        {
            draw_main();
            redraw = false;
        }

        wait_frames(1);
        if (g_app.toast_frames > 0 && --g_app.toast_frames == 0)
        {
            g_app.ui.toast.clear();
            redraw = true;
        }

        scanKeys();
        u16 down = keysDown() | (keysDownRepeat() & (KEY_UP | KEY_DOWN));
        UiState &ui = g_app.ui;
        int n = (int)ui.rows.size();

        if (down & KEY_START)
            break;

        int prev = ui.cursor;
        if ((down & KEY_UP) && ui.cursor > 0)
            ui.cursor--;
        if ((down & KEY_DOWN) && ui.cursor < n - 1)
            ui.cursor++;
        if ((down & KEY_LEFT) && n)
            ui.cursor = ui.cursor - layout::visible_rows < 0 ? 0 : ui.cursor - layout::visible_rows;
        if ((down & KEY_RIGHT) && n)
            ui.cursor = ui.cursor + layout::visible_rows >= n ? n - 1
                                                              : ui.cursor + layout::visible_rows;

        int action = -1;  // HIT_* or row tap
        if (down & KEY_TOUCH)
        {
            touchPosition t;
            touchRead(&t);
            int hit = hit_list(ui, t.px, t.py);
            if (hit >= 0 && hit < n)
            {
                if (hit == ui.cursor)
                    action = hit;  // Tap on the selected row opens it
                ui.cursor = hit;
            }
            else if (hit >= HIT_SYNC)
                action = hit;
        }

        if (ui.cursor != prev)
        {
            if (ui.cursor < ui.scroll)
                ui.scroll = ui.cursor;
            if (ui.cursor >= ui.scroll + layout::visible_rows)
                ui.scroll = ui.cursor - layout::visible_rows + 1;
            refresh_versions();
            redraw = true;
        }

        SyncItem *sel = n ? &g_app.items[ui.cursor] : nullptr;

        if ((down & KEY_A) || action == ui.cursor)
        {
            if (sel && sel->action == SyncAction::Conflict)
                resolve_conflict(ui.cursor);
            else if (sel && sel->action == SyncAction::CloudOnly && action == ui.cursor)
                restore_selected();
            else if (sel && action == ui.cursor)
                versions_screen(ui.cursor);
            else if (down & KEY_A)
                sync_all();
            redraw = true;
        }
        if (action == HIT_SYNC)
        {
            sync_all();
            redraw = true;
        }
        if ((down & KEY_Y) && sel && sel->action == SyncAction::CloudOnly)
        {
            restore_selected();
            redraw = true;
        }
        if ((down & KEY_X) && sel)
        {
            versions_screen(ui.cursor);
            redraw = true;
        }
        if ((down & KEY_B) || action == HIT_RESCAN)
        {
            show_progress("Checking saves", "", 0, 1);
            scan_and_plan();
            toast("Rescanned", theme::accent);
            redraw = true;
        }
        if ((down & KEY_SELECT) || action == HIT_SETTINGS)
        {
            if (settings_screen())
            {
                show_progress("Checking saves", storage_label(), 0, 1);
                scan_and_plan();
            }
            redraw = true;
        }
    }

    quit_app(0);
}
