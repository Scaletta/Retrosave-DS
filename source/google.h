// Google OAuth (device flow) and a few Drive API calls.
#pragma once

#include <string>

#include "config.h"

// Callback that shows the user code and URL. Return value is ignored.
typedef void (*DeviceCodeDisplayFn)(const std::string &verification_url,
                                    const std::string &user_code);

// Callback called while waiting. Return false to cancel.
typedef bool (*PollFn)(int seconds_left);

// Runs the device flow. On success fills refresh_token and access_token.
bool google_device_login(const Config &cfg, DeviceCodeDisplayFn show, PollFn poll,
                         std::string &refresh_token, std::string &access_token,
                         std::string &error);

// Exchanges a refresh token for an access token.
bool google_refresh(const Config &cfg, const std::string &refresh_token,
                    std::string &access_token, std::string &error);

// Returns the signed-in user's email address via Drive "about".
bool drive_about(const std::string &access_token, std::string &email,
                 std::string &error);

// Uploads a small file into the root of Drive. Returns the new file id.
bool drive_upload_small(const std::string &access_token, const std::string &name,
                        const std::string &mime, const std::string &content,
                        std::string &file_id, std::string &error);
