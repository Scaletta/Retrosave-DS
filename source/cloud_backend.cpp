#include "cloud_backend.h"

#include <nds.h>

#include "core/json.h"
#include "core/sha256.h"
#include "http.h"

static std::string describe(const char *what, const HttpResponse &r)
{
    return cloud_describe_error(what, r.status, r.body, r.error);
}

bool CloudBackend::list_versions(std::vector<RemoteVersion> &out, std::string &err)
{
    HttpResponse r = http_get(base_ + "/versions", { auth() });
    if (r.status != 200)
    {
        err = describe("list", r);
        return false;
    }
    cloud_parse_icon_shas(r.body, icon_shas_);
    return cloud_parse_versions(r.body, out, err);
}

bool CloudBackend::upload(const RemoteVersion &meta, const std::string &data,
                          RemoteVersion &created_out, std::string &err)
{
    HttpHeaders h = { auth(), "Content-Type: application/octet-stream",
                      "X-Sha256: " + meta.sha256,
                      "Expect:" };  // No 100-continue round trip
    if (meta.backup)
        h.push_back("X-Backup: 1");
    auto game = games_.find(meta.key);
    if (game != games_.end())
        for (const std::string &g : cloud_game_headers(game->second))
            h.push_back(g);
    HttpResponse r = http_post(cloud_upload_url(base_, meta.key), data, h);
    if (r.status != 201 && r.status != 200)
    {
        err = describe("upload", r);
        return false;
    }
    if (!icon_shas_.count(meta.key))
        icon_shas_[meta.key] = "";  // Known now, without an icon
    return cloud_parse_upload(r.body, created_out, err);
}

int CloudBackend::upload_icons(std::string &err)
{
    int sent = 0;
    for (const std::string &key : cloud_icons_to_send(games_, icon_shas_))
    {
        const CloudGameInfo &g = games_[key];
        HttpHeaders h = { auth(), "Content-Type: application/x-nds-icon", "Expect:" };
        for (const std::string &x : cloud_game_headers(g))
            h.push_back(x);
        HttpResponse r = http_request("PUT", cloud_icon_url(base_, key), &g.icon, h);
        if (r.status != 200)
        {
            err = describe("icon", r);
            return sent;
        }
        icon_shas_[key] = Sha256::of(g.icon);
        sent++;
    }
    return sent;
}

bool CloudBackend::download(const RemoteVersion &v, std::string &data, std::string &err)
{
    HttpResponse r = http_get(base_ + "/versions/" + cloud_escape_segment(v.id) + "/data",
                              { auth() });
    if (r.status != 200)
    {
        err = describe("download", r);
        return false;
    }
    data.swap(r.body);
    return true;
}

bool CloudBackend::remove(const RemoteVersion &v, std::string &err)
{
    HttpResponse r = http_request("DELETE", base_ + "/versions/" + cloud_escape_segment(v.id),
                                  NULL, { auth() });
    if (r.status != 204 && r.status != 200 && r.status != 404)
    {
        err = describe("delete", r);
        return false;
    }
    return true;
}

static void wait_seconds(long s, long &waited, long expires, CloudPollFn poll, bool &cancelled)
{
    for (long i = 0; i < s && !cancelled; i++)
    {
        if (!poll((int)(expires - waited > 0 ? expires - waited : 0)))
        {
            cancelled = true;
            return;
        }
        for (int f = 0; f < 60; f++)
            cothread_yield_irq(IRQ_VBLANK);
        waited++;
    }
}

bool cloud_device_login(const std::string &server_url, const std::string &model,
                        const std::string &app_version, CloudCodeDisplayFn show,
                        CloudPollFn poll, std::string &token, std::string &device_name,
                        std::string &error)
{
    const std::string base = cloud_api_base(server_url);
    const HttpHeaders json = { "Content-Type: application/json" };

    HttpResponse r = http_post(base + "/device/code", cloud_device_code_body(model, app_version),
                               json);
    CloudDeviceCode code;
    if (r.status != 200)
    {
        error = describe("device/code", r);
        return false;
    }
    if (!cloud_parse_device_code(r.body, code, error))
        return false;

    show(code);

    long interval = code.interval;
    long waited = 0;
    int network_errors = 0;
    const std::string body = "{\"device_code\":" + json_quote(code.device_code) + "}";
    while (waited < code.expires_in)
    {
        bool cancelled = false;
        wait_seconds(interval, waited, code.expires_in, poll, cancelled);
        if (cancelled)
        {
            error = "cancelled";
            return false;
        }

        HttpResponse t = http_post(base + "/device/token", body, json);
        if (t.status == 0)
        {
            // WiFi hiccup: keep trying for a while before giving up.
            if (++network_errors >= 5)
            {
                error = describe("device/token", t);
                return false;
            }
            continue;
        }
        network_errors = 0;

        switch (cloud_parse_device_token(t.status, t.body, token, device_name, error))
        {
            case CloudPoll::Linked:
                return true;
            case CloudPoll::Pending:
                break;
            case CloudPoll::SlowDown:
                interval += 5;
                break;
            case CloudPoll::Denied:
                error = "Linking was refused on the website";
                return false;
            case CloudPoll::Expired:
                error = "code expired";
                return false;
            case CloudPoll::Error:
                return false;
        }
    }

    error = "code expired";
    return false;
}

CloudCheck cloud_check_token(const std::string &server_url, const std::string &token,
                             std::string &email, std::string &error)
{
    HttpResponse r = http_get(cloud_api_base(server_url) + "/me",
                              { "Authorization: Bearer " + token });
    if (r.status == 200)
    {
        JsonValue j;
        if (json_parse(r.body, j))
            email = j["user"]["email"].as_string();
        return CloudCheck::Ok;
    }
    error = describe("account", r);
    return r.status == 401 ? CloudCheck::Unlinked : CloudCheck::Failed;
}
