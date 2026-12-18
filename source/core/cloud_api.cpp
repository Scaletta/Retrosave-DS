#include "cloud_api.h"

#include "json.h"
#include "sha256.h"

std::string cloud_api_base(const std::string &server_url)
{
    std::string s = server_url;
    while (!s.empty() && (s.back() == '/' || s.back() == ' '))
        s.pop_back();
    return s + "/api/v1";
}

std::string cloud_escape_segment(const std::string &s)
{
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~')
            out += (char)c;
        else
        {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string cloud_upload_url(const std::string &base, const std::string &key)
{
    return base + "/saves/" + cloud_escape_segment(key) + "/versions";
}

static bool parse_version(const JsonValue &j, RemoteVersion &v)
{
    v.id = j["id"].as_string();
    v.key = j["key"].as_string();
    v.sha256 = j["sha256"].as_string();
    v.device = j["device"].as_string();
    v.created = j["created"].as_string();
    v.size = j["size"].as_int(0);
    v.backup = j["backup"].as_bool(false);
    return !v.id.empty() && !v.key.empty() && !v.sha256.empty();
}

bool cloud_parse_versions(const std::string &body, std::vector<RemoteVersion> &out,
                          std::string &err)
{
    out.clear();
    JsonValue j;
    std::string perr;
    if (!json_parse(body, j, &perr))
    {
        err = "versions: bad JSON: " + perr;
        return false;
    }
    const JsonValue &list = j["versions"];
    if (!list.is_array())
    {
        err = "versions: unexpected response";
        return false;
    }
    for (size_t i = 0; i < list.size(); i++)
    {
        RemoteVersion v;
        if (parse_version(list.at(i), v))
            out.push_back(v);
    }
    return true;
}

bool cloud_parse_upload(const std::string &body, RemoteVersion &out, std::string &err)
{
    JsonValue j;
    if (!json_parse(body, j) || !parse_version(j["version"], out))
    {
        err = "upload: unexpected response";
        return false;
    }
    return true;
}

std::string cloud_describe_error(const char *what, long status, const std::string &body,
                                 const std::string &net_error)
{
    std::string out = what;
    if (status == 0)
        return out + ": network: " + net_error;
    out += ": HTTP " + std::to_string(status);
    JsonValue j;
    if (json_parse(body, j))
    {
        std::string code = j["error"].as_string();
        std::string msg = j["message"].as_string();
        if (!code.empty())
            out += " " + code;
        if (!msg.empty() && msg != code)
            out += ": " + msg;
    }
    return out;
}

bool cloud_parse_device_code(const std::string &body, CloudDeviceCode &out, std::string &err)
{
    JsonValue j;
    if (!json_parse(body, j))
    {
        err = "device/code: bad JSON";
        return false;
    }
    out.device_code = j["device_code"].as_string();
    out.user_code = j["user_code"].as_string();
    out.verification_uri = j["verification_uri"].as_string();
    out.verification_uri_complete = j["verification_uri_complete"].as_string();
    out.expires_in = (long)j["expires_in"].as_int(600);
    out.interval = (long)j["interval"].as_int(5);
    if (out.verification_uri_complete.empty())
        out.verification_uri_complete = out.verification_uri;
    if (out.interval < 1)
        out.interval = 5;
    if (out.device_code.empty() || out.user_code.empty() || out.verification_uri.empty())
    {
        err = "device/code: unexpected response";
        return false;
    }
    return true;
}

std::string cloud_device_code_body(const std::string &model, const std::string &app_version,
                                   const std::string &platform)
{
    return "{\"model\":" + json_quote(model) + ",\"app_version\":" + json_quote(app_version) +
           ",\"platform\":" + json_quote(platform) + "}";
}

std::vector<std::string> cloud_game_headers(const CloudGameInfo &info)
{
    std::vector<std::string> h;
    if (!info.title.empty())
        h.push_back("X-Game-Title: " + cloud_escape_segment(info.title.substr(0, 120)));
    std::string code;
    for (char c : info.game_code)
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            code += c;
    if (!code.empty())
        h.push_back("X-Game-Code: " + code);
    return h;
}

std::string cloud_google_helper_url(const std::string &server_url, const std::string &code)
{
    std::string s = server_url;
    while (!s.empty() && (s.back() == '/' || s.back() == ' '))
        s.pop_back();
    return s + "/google?code=" + cloud_escape_segment(code);
}

std::string cloud_icon_url(const std::string &base, const std::string &key)
{
    return base + "/saves/" + cloud_escape_segment(key) + "/icon";
}

bool cloud_parse_icon_shas(const std::string &body, std::map<std::string, std::string> &out)
{
    out.clear();
    JsonValue j;
    if (!json_parse(body, j) || !j["versions"].is_array())
        return false;
    const JsonValue &list = j["versions"];
    for (size_t i = 0; i < list.size(); i++)
    {
        const JsonValue &v = list.at(i);
        std::string key = v["key"].as_string();
        if (!key.empty())
            out[key] = v["icon_sha256"].as_string();
    }
    return true;
}

std::vector<std::string> cloud_icons_to_send(const std::map<std::string, CloudGameInfo> &games,
                                             const std::map<std::string, std::string> &server)
{
    std::vector<std::string> keys;
    for (const auto &g : games)
    {
        if (g.second.icon.size() != CLOUD_NDS_ICON_BYTES)
            continue;
        auto s = server.find(g.first);
        if (s == server.end())
            continue;  // Not in the account (yet)
        if (s->second != Sha256::of(g.second.icon))
            keys.push_back(g.first);
    }
    return keys;
}

CloudPoll cloud_parse_device_token(long status, const std::string &body, std::string &token,
                                   std::string &device_name, std::string &err)
{
    JsonValue j;
    bool parsed = json_parse(body, j);
    if (status == 200)
    {
        token = parsed ? j["access_token"].as_string() : "";
        device_name = parsed ? j["device_name"].as_string() : "";
        if (token.empty())
        {
            err = "device/token: no access_token";
            return CloudPoll::Error;
        }
        return CloudPoll::Linked;
    }
    std::string e = parsed ? j["error"].as_string() : "";
    if (e == "authorization_pending")
        return CloudPoll::Pending;
    if (e == "slow_down")
        return CloudPoll::SlowDown;
    if (e == "access_denied")
        return CloudPoll::Denied;
    if (e == "expired_token" || e == "invalid_grant")
        return CloudPoll::Expired;
    err = cloud_describe_error("device/token", status, body, "");
    return CloudPoll::Error;
}
