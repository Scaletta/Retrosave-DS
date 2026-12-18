// Retrosave account implementation of the storage backend: the
// retrosave.games API (/api/v1), signed in with a device token.
//
// The console is linked once with a device flow like Google's: it shows a
// code and QR code, the user approves it on the website, and the console
// gets a token that stays valid until it is unlinked there.
#pragma once

#include <map>
#include <string>

#include "core/backend.h"
#include "core/cloud_api.h"

class CloudBackend : public Backend
{
public:
    CloudBackend(const std::string &server_url, const std::string &token)
        : base_(cloud_api_base(server_url)), token_(token) {}

    bool list_versions(std::vector<RemoteVersion> &out, std::string &err) override;
    bool upload(const RemoteVersion &meta, const std::string &data,
                RemoteVersion &created_out, std::string &err) override;
    bool download(const RemoteVersion &v, std::string &data, std::string &err) override;
    // Moves the version to the account's trash (emptied after 30 days).
    bool remove(const RemoteVersion &v, std::string &err) override;

    // Title, game code and icon of a save's game, shown on the website. Sent
    // with uploads; icons by upload_icons.
    void set_game_info(const std::string &key, const CloudGameInfo &info) { games_[key] = info; }

    // Uploads the icons the account doesn't have yet (or has an older one of),
    // for saves it knows. Uses what the last list_versions returned, so call
    // it after a sync. Returns the number sent; err is set on the first failure.
    int upload_icons(std::string &err);

private:
    std::string auth() const { return "Authorization: Bearer " + token_; }

    std::string base_;
    std::string token_;
    std::map<std::string, CloudGameInfo> games_;
    std::map<std::string, std::string> icon_shas_;  // key -> icon hash on the server
};

// Shows the code while linking. Called once before polling starts.
typedef void (*CloudCodeDisplayFn)(const CloudDeviceCode &code);
// Called about once a second while waiting. Return false to cancel.
typedef bool (*CloudPollFn)(int seconds_left);

// Links this console to an account. On success fills token and device_name
// (the name the user gave it on the website). error is "cancelled" if the
// poll callback cancelled.
bool cloud_device_login(const std::string &server_url, const std::string &model,
                        const std::string &app_version, CloudCodeDisplayFn show,
                        CloudPollFn poll, std::string &token, std::string &device_name,
                        std::string &error);

enum class CloudCheck { Ok, Unlinked, Failed };

// Checks a saved token with GET /me. Unlinked means the token was revoked
// on the website (HTTP 401): link again. email is the account's address.
CloudCheck cloud_check_token(const std::string &server_url, const std::string &token,
                             std::string &email, std::string &error);
