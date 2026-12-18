// Request building and response parsing for the Retrosave account API
// (retrosave.games, /api/v1). Kept free of networking so it can be tested on
// a PC; source/cloud_backend.cpp does the HTTP calls.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "backend.h"

// "https://retrosave.games/" -> "https://retrosave.games/api/v1"
std::string cloud_api_base(const std::string &server_url);

// Percent-encodes one path segment (RFC 3986: everything but A-Z a-z 0-9 - . _ ~).
std::string cloud_escape_segment(const std::string &s);

// "Pokemon Platinum.sav" -> "<base>/saves/Pokemon%20Platinum.sav/versions"
std::string cloud_upload_url(const std::string &base, const std::string &key);

// Parses GET /versions: {"versions":[{id, key, sha256, device, created, size, backup}]}.
bool cloud_parse_versions(const std::string &body, std::vector<RemoteVersion> &out,
                          std::string &err);

// Parses the upload response: {"version":{...}}.
bool cloud_parse_upload(const std::string &body, RemoteVersion &out, std::string &err);

// "HTTP 413 quota_exceeded: Your storage is full..." from an error response
// ({"error": "code", "message": "..."}), or "network: ..." when status is 0.
std::string cloud_describe_error(const char *what, long status, const std::string &body,
                                 const std::string &net_error);

// Device linking (an OAuth-style device flow).

struct CloudDeviceCode
{
    std::string device_code;
    std::string user_code;          // "ABCD-EFGH"
    std::string verification_uri;   // Shown as text
    std::string verification_uri_complete;  // In the QR code (has the code)
    long expires_in = 600;
    long interval = 5;
};

bool cloud_parse_device_code(const std::string &body, CloudDeviceCode &out, std::string &err);

// The console type the account keeps saves under. A device only ever sees the
// saves of its own platform.
#define CLOUD_PLATFORM "nds"

// Request body for POST /device/code.
std::string cloud_device_code_body(const std::string &model, const std::string &app_version,
                                   const std::string &platform = CLOUD_PLATFORM);

// What the website shows for a game: read from its ROM banner.
struct CloudGameInfo
{
    std::string title;      // English title, first line ("Pokemon Platinum Version")
    std::string game_code;  // 4 characters from the ROM header ("CPUE")
    std::string icon;       // Raw banner icon: 512 bytes 4bpp tiles + 32 bytes palette
};

constexpr size_t CLOUD_NDS_ICON_BYTES = 544;

// Extra headers for an upload: X-Game-Title (percent-encoded UTF-8) and X-Game-Code.
std::vector<std::string> cloud_game_headers(const CloudGameInfo &info);

// QR code target while signing in to Google: "https://retrosave.games/google?code=ABCD-EFGH",
// a page that shows the code with a copy button and a link to google.com/device.
std::string cloud_google_helper_url(const std::string &server_url, const std::string &code);

// "<base>/saves/<escaped key>/icon"
std::string cloud_icon_url(const std::string &base, const std::string &key);

// From GET /versions: the icon hash the server has for each save key ("" if
// none). Keys of saves without versions don't appear.
bool cloud_parse_icon_shas(const std::string &body, std::map<std::string, std::string> &out);

// Keys whose icon should be uploaded: the server knows the save, we have a
// valid icon, and the server has none or a different one.
std::vector<std::string> cloud_icons_to_send(const std::map<std::string, CloudGameInfo> &games,
                                             const std::map<std::string, std::string> &server);

enum class CloudPoll
{
    Linked,     // token is set
    Pending,    // authorization_pending: keep polling
    SlowDown,   // poll less often
    Denied,     // access_denied: the user refused on the website
    Expired,    // expired_token / invalid_grant: start again
    Error,      // anything else; err is set
};

// Interprets a POST /device/token response.
CloudPoll cloud_parse_device_token(long status, const std::string &body, std::string &token,
                                   std::string &device_name, std::string &err);
