#include "drive_backend.h"

#include "core/json.h"
#include "http.h"

#define FILES_URL   "https://www.googleapis.com/drive/v3/files"
#define UPLOAD_URL  "https://www.googleapis.com/upload/drive/v3/files"
#define FOLDER_MIME "application/vnd.google-apps.folder"
#define ROOT_NAME   "Retrosave"
#define OLD_ROOT_NAME "NDS-SaveSync"  // Before the rename; renamed on first use

static std::string describe(const char *what, const HttpResponse &r)
{
    std::string out = what;
    if (r.status == 0)
        return out + ": network: " + r.error;
    out += ": HTTP " + std::to_string(r.status);
    JsonValue v;
    if (json_parse(r.body, v))
    {
        std::string msg = v["error"]["message"].as_string();
        if (!msg.empty())
            out += " " + msg;
    }
    return out;
}

bool DriveBackend::create_folder(const std::string &name, const std::string &parent,
                                 std::string &id, std::string &err)
{
    std::string body = "{\"name\":" + json_quote(name) +
                       ",\"mimeType\":\"" FOLDER_MIME "\"";
    if (!parent.empty())
        body += ",\"parents\":[" + json_quote(parent) + "]";
    body += "}";

    HttpResponse r = http_post(std::string(FILES_URL) + "?fields=id", body,
                               { "Authorization: Bearer " + token_,
                                 "Content-Type: application/json; charset=UTF-8" });
    JsonValue v;
    if (r.status != 200 || !json_parse(r.body, v) || v["id"].as_string().empty())
    {
        err = describe("create folder", r);
        return false;
    }
    id = v["id"].as_string();
    return true;
}

bool DriveBackend::find_root(const char *name, std::string &id, std::string &err)
{
    std::string q = std::string("name='") + name + "' and mimeType='" FOLDER_MIME
                    "' and 'root' in parents and trashed=false";
    HttpResponse r = http_get(std::string(FILES_URL) + "?q=" + url_escape(q) +
                                  "&fields=files(id)&pageSize=10",
                              { "Authorization: Bearer " + token_ });
    JsonValue v;
    if (r.status != 200 || !json_parse(r.body, v))
    {
        err = describe("find root folder", r);
        return false;
    }
    id.clear();
    if (v["files"].size() > 0)
        id = v["files"].at(0)["id"].as_string();
    return true;
}

bool DriveBackend::ensure_root(std::string &err)
{
    if (!root_id_.empty())
        return true;

    if (!find_root(ROOT_NAME, root_id_, err))
        return false;
    if (!root_id_.empty())
        return true;

    // Folder from before the app was renamed: rename it, keeping its contents.
    if (!find_root(OLD_ROOT_NAME, root_id_, err))
        return false;
    if (!root_id_.empty())
    {
        std::string body = "{\"name\":\"" ROOT_NAME "\"}";
        HttpResponse r = http_request("PATCH", std::string(FILES_URL) + "/" + root_id_ +
                                          "?fields=id",
                                      &body,
                                      { "Authorization: Bearer " + token_,
                                        "Content-Type: application/json; charset=UTF-8" });
        (void)r;  // Not fatal: the old name works just as well
        return true;
    }
    return create_folder(ROOT_NAME, "", root_id_, err);
}

bool DriveBackend::ensure_folder(const std::string &key, std::string &folder_id,
                                 std::string &err)
{
    if (!ensure_root(err))
        return false;

    if (!folders_listed_)
    {
        std::string q = "'" + root_id_ + "' in parents and mimeType='" FOLDER_MIME
                        "' and trashed=false";
        std::string page;
        do
        {
            std::string url = std::string(FILES_URL) + "?q=" + url_escape(q) +
                              "&fields=nextPageToken,files(id,name)&pageSize=1000";
            if (!page.empty())
                url += "&pageToken=" + url_escape(page);
            HttpResponse r = http_get(url, { "Authorization: Bearer " + token_ });
            JsonValue v;
            if (r.status != 200 || !json_parse(r.body, v))
            {
                err = describe("list folders", r);
                return false;
            }
            for (size_t i = 0; i < v["files"].size(); i++)
            {
                const JsonValue &f = v["files"].at(i);
                folders_[f["name"].as_string()] = f["id"].as_string();
            }
            page = v["nextPageToken"].as_string();
        } while (!page.empty());
        folders_listed_ = true;
    }

    auto it = folders_.find(key);
    if (it != folders_.end())
    {
        folder_id = it->second;
        return true;
    }
    if (!create_folder(key, root_id_, folder_id, err))
        return false;
    folders_[key] = folder_id;
    return true;
}

bool DriveBackend::list_versions(std::vector<RemoteVersion> &out, std::string &err)
{
    out.clear();
    std::string q = "appProperties has { key='ndssavesync' and value='1' } and trashed=false";
    std::string page;
    do
    {
        std::string url = std::string(FILES_URL) + "?q=" + url_escape(q) +
                          "&fields=nextPageToken,files(id,createdTime,size,appProperties)"
                          "&pageSize=1000";
        if (!page.empty())
            url += "&pageToken=" + url_escape(page);
        HttpResponse r = http_get(url, { "Authorization: Bearer " + token_ });
        JsonValue v;
        if (r.status != 200 || !json_parse(r.body, v))
        {
            err = describe("list versions", r);
            return false;
        }
        for (size_t i = 0; i < v["files"].size(); i++)
        {
            const JsonValue &f = v["files"].at(i);
            const JsonValue &p = f["appProperties"];
            RemoteVersion rv;
            rv.id = f["id"].as_string();
            rv.created = f["createdTime"].as_string();
            rv.size = f["size"].as_int(0);
            rv.key = p["key"].as_string();
            rv.sha256 = p["sha256"].as_string();
            rv.device = p["device"].as_string();
            rv.backup = p["backup"].as_string() == "1";
            if (!rv.id.empty() && !rv.key.empty())
                out.push_back(rv);
        }
        page = v["nextPageToken"].as_string();
    } while (!page.empty());
    return true;
}

bool DriveBackend::upload(const RemoteVersion &meta, const std::string &data,
                          RemoteVersion &created_out, std::string &err)
{
    std::string folder;
    if (!ensure_folder(meta.key, folder, err))
        return false;

    // Readable name for people browsing Drive; ordering uses createdTime.
    std::string name = meta.sha256.substr(0, 8) + (meta.backup ? "_backup_" : "_") +
                       meta.device + ".sav";

    std::string metadata =
        "{\"name\":" + json_quote(name) +
        ",\"parents\":[" + json_quote(folder) + "]" +
        ",\"appProperties\":{" +
        "\"ndssavesync\":\"1\"" +
        ",\"key\":" + json_quote(meta.key) +
        ",\"sha256\":" + json_quote(meta.sha256) +
        ",\"device\":" + json_quote(meta.device) +
        ",\"backup\":\"" + (meta.backup ? "1" : "0") + "\"" +
        "}}";

    const std::string boundary = "ndssavesync_7f3a9c1e";
    std::string body;
    body.reserve(data.size() + metadata.size() + 256);
    body += "--" + boundary + "\r\n";
    body += "Content-Type: application/json; charset=UTF-8\r\n\r\n";
    body += metadata + "\r\n";
    body += "--" + boundary + "\r\n";
    body += "Content-Type: application/octet-stream\r\n\r\n";
    body += data;
    body += "\r\n--" + boundary + "--\r\n";

    HttpResponse r = http_post(std::string(UPLOAD_URL) +
                                   "?uploadType=multipart&fields=id,createdTime,size",
                               body,
                               { "Authorization: Bearer " + token_,
                                 "Content-Type: multipart/related; boundary=" + boundary });
    JsonValue v;
    if (r.status != 200 || !json_parse(r.body, v) || v["id"].as_string().empty())
    {
        err = describe("upload", r);
        return false;
    }

    created_out = meta;
    created_out.id = v["id"].as_string();
    created_out.created = v["createdTime"].as_string();
    created_out.size = v["size"].as_int((long long)data.size());
    return true;
}

bool DriveBackend::download(const RemoteVersion &v, std::string &data, std::string &err)
{
    HttpResponse r = http_get(std::string(FILES_URL) + "/" + v.id + "?alt=media",
                              { "Authorization: Bearer " + token_ });
    if (r.status != 200)
    {
        err = describe("download", r);
        return false;
    }
    data.swap(r.body);
    return true;
}

bool DriveBackend::remove(const RemoteVersion &v, std::string &err)
{
    std::string body = "{\"trashed\":true}";
    HttpResponse r = http_request("PATCH", std::string(FILES_URL) + "/" + v.id + "?fields=id",
                                  &body,
                                  { "Authorization: Bearer " + token_,
                                    "Content-Type: application/json; charset=UTF-8" });
    if (r.status != 200)
    {
        err = describe("trash", r);
        return false;
    }
    return true;
}
