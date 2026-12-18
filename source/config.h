#pragma once

#include <string>
#include <vector>

#define SAVESYNC_DIR    "/retrosave"
#define OLD_SAVESYNC_DIR "/savesync"   // Before the rename; moved on start
#define CONFIG_PATH     SAVESYNC_DIR "/config.ini"
#define TOKEN_PATH      SAVESYNC_DIR "/token.txt"          // Google refresh token
#define MANIFEST_PATH   SAVESYNC_DIR "/manifest.txt"       // Google Drive
// Retrosave account: device token and its own manifest (version ids and
// bases differ per backend, so each keeps its own record).
#define CLOUD_TOKEN_PATH    SAVESYNC_DIR "/account_token.txt"
#define CLOUD_MANIFEST_PATH SAVESYNC_DIR "/manifest_account.txt"
#define DEFAULT_SERVER_URL  "https://retrosave.games"
#define SETTINGS_PATH   SAVESYNC_DIR "/settings.ini"
#define WIFI_PATH       SAVESYNC_DIR "/wifi.ini"         // Networks added in the app

struct Config
{
    std::string client_id;
    std::string client_secret;
    bool verify_tls = true;

    std::string device_name = "nds";
    std::vector<std::string> save_dirs{"/"};  // Folders scanned for .sav files
    std::string restore_dir;                 // Where cloud-only saves go;
                                             // empty = first save_dirs entry
    int keep_versions = 10;

    // Retrosave account server. Point it at a dev server for testing,
    // e.g. http://192.168.1.10:8787
    std::string server_url = DEFAULT_SERVER_URL;

    // Ask server_url for a newer version of the app on start.
    bool check_updates = true;

    // Use the DSi's own WiFi chip (WPA2) in DSi mode. 0 = always use the
    // DS-compatible WiFi (open/WEP only), e.g. to rule out WiFi chip problems.
    bool dsi_wifi = true;
};

// Loads the built-in defaults, then /retrosave/config.ini if it exists.
// Returns false if there is no Google OAuth client (neither built in nor
// configured); the Retrosave account works without one.
bool config_load(Config &cfg);

// Settings changed in the app (stored apart from config.ini, which the user
// edits by hand). Values found here override config.ini.
struct Settings
{
    bool auto_sync = false;   // Opt-in: sync when the app opens
    int keep_versions = -1;   // -1 = use config.ini
    std::string storage = "auto";  // auto, sd (DSi SD card), fat (flashcard), both
    std::string backend;  // Where saves go: drive (Google Drive), account (retrosave.games).
                          // Empty until chosen on the first start.
    std::string wifi_last;    // WiFi used last time: "wfc" (the console's
                              // settings) or the SSID of a saved network
};
void settings_load(Settings &s);
bool settings_save(const Settings &s);

// Stored login tokens: TOKEN_PATH (Google) or CLOUD_TOKEN_PATH (account).
std::string token_load(const char *path = TOKEN_PATH);
bool token_save(const std::string &token, const char *path = TOKEN_PATH);
void token_delete(const char *path = TOKEN_PATH);
