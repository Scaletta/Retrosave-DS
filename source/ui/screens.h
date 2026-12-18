// All screens of the app, drawn from plain view-model structs so they can be
// rendered on a PC for previews (tools/preview) as well as on the DS.
#pragma once

#include <string>
#include <vector>

#include "gfx.h"

enum class RowState { Synced, Upload, Download, Conflict, CloudOnly };

struct GameRow
{
    std::string title;          // Game title from the ROM banner, or file name
    std::string file;           // Save file name
    RowState state = RowState::Synced;
    std::vector<Color> icon;    // 32*32 pixels, empty if no ROM was found
};

struct VersionRow
{
    std::string when;           // Drive createdTime (ISO 8601)
    std::string device;
    long long size = 0;
    bool backup = false;
    bool current = false;       // The version this console is synced to
};

struct UiState
{
    std::vector<GameRow> rows;
    int cursor = 0;
    int scroll = 0;
    std::vector<VersionRow> versions;   // Of the selected row, newest first
    std::string device = "nds";
    std::string service = "Google Drive";
    bool online = true;
    std::string error;                  // Shown instead of the list if set
    std::string toast;                  // Short message on the top screen
    Color toast_color = theme::green;
};

// Boot sequence on the top screen
enum class StepState { Pending, Running, Done, Failed };
struct BootStep
{
    std::string label;
    StepState state = StepState::Pending;
};

// Layout shared by drawing and touch handling
namespace layout {
constexpr int header_h = 24;
constexpr int list_y = 24;
constexpr int row_h = 34;
constexpr int visible_rows = 4;
constexpr int toolbar_y = 162;
// Toolbar buttons on the save list
constexpr int btn_sync_x = 6, btn_sync_w = 112;
constexpr int btn_rescan_x = 124, btn_rescan_w = 60;
constexpr int btn_settings_x = 190, btn_settings_w = 60;
constexpr int btn_y = 166, btn_h = 22;
// Conflict dialog option cards
constexpr int dlg_local_x = 18, dlg_cloud_x = 132, dlg_card_y = 58, dlg_card_w = 106, dlg_card_h = 76;
constexpr int dlg_cancel_y = 146;
// Versions (rollback) screen
constexpr int ver_list_y = 44, ver_row_h = 30, ver_visible = 4;
// Rollback confirmation buttons
constexpr int cf_btn_y = 132, cf_btn_h = 26, cf_ok_x = 134, cf_cancel_x = 22, cf_btn_w = 100;
// First-run choice cards
constexpr int fr_card_x = 8, fr_card_w = 240, fr_card_y = 50, fr_card_h = 46, fr_card_gap = 8;
// Settings rows
constexpr int set_row_y = 28, set_row_h = 27, set_row_gap = 2, set_rows = 5;
} // namespace layout

// Top screen
void draw_boot(Canvas &c, const std::vector<BootStep> &steps, const std::string &version);
void draw_details(Canvas &c, const UiState &s);

// Bottom screen
void draw_list(Canvas &c, const UiState &s);
// First start: where saves are kept. focus 0 = Retrosave account, 1 = Google Drive.
void draw_first_run(Canvas &c, int focus);
int hit_first_run(int x, int y);  // 0, 1 or -1

// Device-flow sign-in: a QR code of qr_url, url as text and the code to enter.
void draw_login(Canvas &c, const std::string &title, const std::string &qr_url,
                const std::string &url, const std::string &code, int seconds_left);
// Centred message, e.g. an error with a hint line at the bottom.
void draw_message(Canvas &c, const std::string &title, const std::string &message,
                  const std::string &hint, bool error);

// focus: 0 = this console, 1 = cloud
void draw_conflict(Canvas &c, const GameRow &row, const std::string &local_info,
                   const VersionRow &cloud, int focus);
void draw_progress(Canvas &c, const std::string &title, const std::string &item,
                   int done, int total);

// Versions of one save; tap or A on a version asks to roll back to it.
void draw_versions(Canvas &c, const GameRow &row, const std::vector<VersionRow> &versions,
                   int cursor, int scroll);
// focus: 0 = roll back, 1 = cancel
void draw_rollback_confirm(Canvas &c, const GameRow &row, const VersionRow &v, int focus);

// A newer version is available. focus: 0 = update, 1 = not now. When the
// build can't install updates, only says where to get it (one OK button).
void draw_update_prompt(Canvas &c, const std::string &current, const std::string &next,
                        const std::string &notes, bool can_install, int focus);
int hit_update_prompt(int x, int y, bool can_install);  // 0 update/OK, 1 not now

enum SettingsRow { ROW_AUTO = 0, ROW_BACKEND, ROW_STORAGE, ROW_VERSIONS, ROW_FORGET };

struct SettingsView
{
    bool auto_sync = false;
    int keep_versions = 10;
    int selected = 0;        // SettingsRow
    std::string storage;     // e.g. "SD card", "Flashcard", "Both"
    bool storage_choice = false;  // More than one option available
    bool account = false;    // Saves go to a Retrosave account, not Google Drive
    std::string device;
    std::string version;
};
void draw_settings(Canvas &c, const SettingsView &v);

// Touch hit tests. Return -1 when nothing was hit.
enum ListHit { HIT_SYNC = 1000, HIT_RESCAN, HIT_SETTINGS };
int hit_list(const UiState &s, int x, int y);            // Row index or HIT_*
int hit_conflict(int x, int y);                          // 0 local, 1 cloud, 2 cancel
enum VersionsHit { VER_BACK = 200 };
int hit_versions(int x, int y, int scroll, int n);       // Version index or VER_BACK
int hit_rollback_confirm(int x, int y);                  // 0 roll back, 1 cancel
enum SettingsHit { SET_BACK = 100, SET_MINUS, SET_PLUS };
int hit_settings(int x, int y);                          // Row index or SET_*

// WiFi: choose how to connect. Rows: the console's WFC settings, up to 3
// networks saved in the app, and "Other network".
enum class WifiRowKind { Wfc, Saved, Other };
struct WifiMenuRow
{
    WifiRowKind kind = WifiRowKind::Wfc;
    std::string title;
    std::string line;        // Second line, e.g. "WPA2"
    std::string status;      // Right side, e.g. "In range"
    Color status_color = theme::muted;
};
struct WifiMenuView
{
    std::vector<WifiMenuRow> rows;
    int selected = 0;
    std::string scan_status;  // In the header, e.g. "4 networks"
    std::string footer;       // E.g. the auto-connect countdown
};
void draw_wifi_menu(Canvas &c, const WifiMenuView &v);
int hit_wifi_menu(int x, int y, int n);                  // Row index

// Nearby networks to pick from.
struct WifiScanRow
{
    std::string ssid;
    std::string security;     // "WPA2", "WEP", "Open"
    int bars = 0;             // Signal, 0-3
    bool supported = true;    // False: shown greyed out with note
    std::string note;         // E.g. "Saved", "Needs DSi mode"
};
enum WifiScanHit { SCAN_BACK = 300 };
void draw_wifi_scan(Canvas &c, const std::vector<WifiScanRow> &rows, int cursor, int scroll,
                    const std::string &status);
int hit_wifi_scan(int x, int y, int scroll, int n);      // Row index or SCAN_BACK

// On-screen keyboard for a password.
namespace kb {
constexpr int cols = 10, char_rows = 4;
constexpr int chars = cols * char_rows;   // Keys 0..39 type a character
enum Key { SHIFT = chars, SYMBOLS, SPACE, DEL, OK, BACK };
constexpr int key_y = 58, key_h = 22, key_pitch = 24;
constexpr int max_len = 64;
} // namespace kb
struct KeyboardView
{
    std::string title;        // Header
    std::string placeholder;  // Shown while text is empty
    std::string text;
    std::string error;        // Shown under the field, in red
    bool shift = false;
    bool symbols = false;
    int focus = 0;            // Key for the D-pad
};
char kb_char(int key, bool shift, bool symbols);         // 0 if not a character key
int kb_move(int key, int dx, int dy);                    // D-pad navigation
void draw_keyboard(Canvas &c, const KeyboardView &v);
int hit_keyboard(int x, int y);                          // kb key or -1

std::string format_time(const std::string &iso);         // "17 Dec, 23:12"
std::string format_size(long long bytes);                // "512 KB"
