#include "google.h"

#include <nds.h>

#include "http.h"
#include "json_mini.h"

#define DEVICE_CODE_URL "https://oauth2.googleapis.com/device/code"
#define TOKEN_URL       "https://oauth2.googleapis.com/token"
#define DRIVE_SCOPE     "https://www.googleapis.com/auth/drive.file"

static std::string describe(const HttpResponse &r)
{
    if (r.status == 0)
        return "network: " + r.error;
    std::string err = json_get_string(r.body, "error");
    std::string desc = json_get_string(r.body, "error_description");
    std::string out = "HTTP " + std::to_string(r.status);
    if (!err.empty())
        out += " " + err;
    if (!desc.empty())
        out += ": " + desc;
    return out;
}

bool google_device_login(const Config &cfg, DeviceCodeDisplayFn show, PollFn poll,
                         std::string &refresh_token, std::string &access_token,
                         std::string &error)
{
    HttpResponse r = http_post_form(DEVICE_CODE_URL, {
        { "client_id", cfg.client_id },
        { "scope", DRIVE_SCOPE },
    });
    if (r.status != 200)
    {
        error = "device/code: " + describe(r);
        return false;
    }

    std::string device_code = json_get_string(r.body, "device_code");
    std::string user_code = json_get_string(r.body, "user_code");
    std::string url = json_get_string(r.body, "verification_url");
    long interval = json_get_int(r.body, "interval", 5);
    long expires = json_get_int(r.body, "expires_in", 1800);

    if (device_code.empty() || user_code.empty())
    {
        error = "device/code: unexpected response";
        return false;
    }

    show(url, user_code);

    long waited = 0;
    while (waited < expires)
    {
        // Wait "interval" seconds, letting the UI cancel.
        for (long s = 0; s < interval; s++)
        {
            if (!poll((int)(expires - waited - s)))
            {
                error = "cancelled";
                return false;
            }
            for (int f = 0; f < 60; f++)
                cothread_yield_irq(IRQ_VBLANK);
        }
        waited += interval;

        HttpResponse t = http_post_form(TOKEN_URL, {
            { "client_id", cfg.client_id },
            { "client_secret", cfg.client_secret },
            { "device_code", device_code },
            { "grant_type", "urn:ietf:params:oauth:grant-type:device_code" },
        });

        if (t.status == 200)
        {
            access_token = json_get_string(t.body, "access_token");
            refresh_token = json_get_string(t.body, "refresh_token");
            if (access_token.empty())
            {
                error = "token: no access_token";
                return false;
            }
            return true;
        }

        std::string e = json_get_string(t.body, "error");
        if (e == "authorization_pending")
            continue;
        if (e == "slow_down")
        {
            interval += 5;
            continue;
        }

        error = "token: " + describe(t);
        return false;
    }

    error = "code expired";
    return false;
}

bool google_refresh(const Config &cfg, const std::string &refresh_token,
                    std::string &access_token, std::string &error)
{
    HttpResponse r = http_post_form(TOKEN_URL, {
        { "client_id", cfg.client_id },
        { "client_secret", cfg.client_secret },
        { "refresh_token", refresh_token },
        { "grant_type", "refresh_token" },
    });
    if (r.status != 200)
    {
        error = "refresh: " + describe(r);
        return false;
    }
    access_token = json_get_string(r.body, "access_token");
    if (access_token.empty())
    {
        error = "refresh: no access_token";
        return false;
    }
    return true;
}

bool drive_about(const std::string &access_token, std::string &email,
                 std::string &error)
{
    HttpResponse r = http_get(
        "https://www.googleapis.com/drive/v3/about?fields=user(emailAddress)",
        { "Authorization: Bearer " + access_token });
    if (r.status != 200)
    {
        error = "about: " + describe(r);
        return false;
    }
    email = json_get_string(r.body, "emailAddress");
    return true;
}

bool drive_upload_small(const std::string &access_token, const std::string &name,
                        const std::string &mime, const std::string &content,
                        std::string &file_id, std::string &error)
{
    const std::string boundary = "ndssavesync_boundary_7f3a";

    std::string body;
    body += "--" + boundary + "\r\n";
    body += "Content-Type: application/json; charset=UTF-8\r\n\r\n";
    body += "{\"name\":\"" + name + "\"}\r\n";
    body += "--" + boundary + "\r\n";
    body += "Content-Type: " + mime + "\r\n\r\n";
    body += content + "\r\n";
    body += "--" + boundary + "--\r\n";

    HttpResponse r = http_post(
        "https://www.googleapis.com/upload/drive/v3/files?uploadType=multipart&fields=id",
        body,
        { "Authorization: Bearer " + access_token,
          "Content-Type: multipart/related; boundary=" + boundary });
    if (r.status != 200)
    {
        error = "upload: " + describe(r);
        return false;
    }
    file_id = json_get_string(r.body, "id");
    return true;
}
