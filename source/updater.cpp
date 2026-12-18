#include "updater.h"

#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#include <mbedtls/base64.h>
#include <mbedtls/md.h>
#include <mbedtls/pk.h>
#include <nds.h>

#include "core/cloud_api.h"
#include "core/json.h"
#include "core/sha256.h"
#include "core/version.h"
#include "http.h"
#include "update_key.h"

UpdateCheck update_check(const std::string &server_url, const std::string &current,
                         UpdateInfo &info, std::string &err)
{
    HttpResponse r = http_get(cloud_api_base(server_url) + "/app/latest");
    if (r.status == 404)
        return UpdateCheck::None;
    if (r.status != 200)
    {
        err = r.status ? "HTTP " + std::to_string(r.status) : r.error;
        return UpdateCheck::Failed;
    }

    JsonValue j;
    if (!json_parse(r.body, j) || !j.is_object())
    {
        err = "Bad answer from the server";
        return UpdateCheck::Failed;
    }
    info.version = j["version"].as_string();
    info.url = j["url"].as_string();
    info.sha256 = j["sha256"].as_string();
    info.signature = j["signature"].as_string();
    info.notes = j["notes"].as_string();
    info.size = j["size"].as_int();
    if (info.version.empty() || info.url.empty() || info.sha256.size() != 64 || info.size <= 0)
    {
        err = "Incomplete release info";
        return UpdateCheck::Failed;
    }
    return version_compare(info.version, current) > 0 ? UpdateCheck::Available
                                                      : UpdateCheck::None;
}

bool update_can_install(void)
{
    return UPDATE_PUBLIC_KEY[0] != '\0';
}

static bool file_exists(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

std::string update_self_path(void)
{
    if (__system_argv->argvMagic != ARGV_MAGIC || __system_argv->argc < 1 ||
        __system_argv->argv == NULL || __system_argv->argv[0] == NULL)
        return "";
    std::string path = __system_argv->argv[0];
    size_t n = path.size();
    if (n < 4 || strcasecmp(path.c_str() + n - 4, ".nds") != 0)
        return "";
    return file_exists(path) ? path : "";
}

static bool hex_to_bytes(const std::string &hex, unsigned char *out, size_t len)
{
    if (hex.size() != len * 2)
        return false;
    for (size_t i = 0; i < len; i++)
    {
        unsigned int b;
        if (sscanf(hex.c_str() + i * 2, "%2x", &b) != 1)
            return false;
        out[i] = (unsigned char)b;
    }
    return true;
}

// Checks the release's signature over the SHA-256 of the file.
static bool verify_signature(const std::string &sha256_hex, const std::string &sig_b64,
                             std::string &err)
{
    unsigned char hash[32];
    unsigned char sig[160];
    size_t sig_len = 0;
    if (!hex_to_bytes(sha256_hex, hash, sizeof(hash)) ||
        mbedtls_base64_decode(sig, sizeof(sig), &sig_len,
                              (const unsigned char *)sig_b64.data(), sig_b64.size()) != 0 ||
        sig_len == 0)
    {
        err = "The update has no valid signature";
        return false;
    }

    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    int rc = mbedtls_pk_parse_public_key(&pk, (const unsigned char *)UPDATE_PUBLIC_KEY,
                                         sizeof(UPDATE_PUBLIC_KEY));
    if (rc == 0)
        rc = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, sizeof(hash), sig, sig_len);
    mbedtls_pk_free(&pk);
    if (rc != 0)
    {
        err = "The update's signature doesn't match. It was not installed.";
        return false;
    }
    return true;
}

namespace {
struct Download
{
    FILE *f;
    Sha256 hash;
    long long done = 0;
    long long total = 0;
    UpdateProgressFn progress;
    bool too_big = false;
    bool write_failed = false;
};
} // namespace

static bool download_sink(const char *data, size_t len, void *user)
{
    Download *d = static_cast<Download *>(user);
    if (d->done + (long long)len > d->total)
    {
        d->too_big = true;
        return false;
    }
    if (fwrite(data, 1, len, d->f) != len)
    {
        d->write_failed = true;
        return false;
    }
    d->hash.update(data, len);
    d->done += len;
    return d->progress == NULL || d->progress(d->done, d->total);
}

bool update_install(const UpdateInfo &info, const std::string &self_path,
                    UpdateProgressFn progress, std::string &err)
{
    if (!update_can_install())
    {
        err = "This build can't install updates";
        return false;
    }
    if (self_path.empty())
    {
        err = "Can't tell where Retrosave.nds is on the card";
        return false;
    }

    const std::string tmp = self_path + ".new";
    const std::string bak = self_path + ".bak";
    remove(tmp.c_str());

    Download d;
    d.f = fopen(tmp.c_str(), "wb");
    if (d.f == NULL)
    {
        err = "Can't write to the card";
        return false;
    }
    d.total = info.size;
    d.progress = progress;
    HttpResponse r = http_download(info.url, download_sink, &d);
    bool closed = fclose(d.f) == 0;

    std::string got = d.hash.hex_digest();
    if (d.write_failed || !closed)
        err = "Writing to the card failed. Is it full?";
    else if (d.too_big)
        err = "The download is bigger than expected";
    else if (r.status == 0)
        err = r.error.empty() ? "Download cancelled" : r.error;
    else if (r.status != 200)
        err = "Download failed (HTTP " + std::to_string(r.status) + ")";
    else if (d.done != info.size || got != info.sha256)
        err = "The download is damaged (checksum mismatch)";
    else if (!verify_signature(info.sha256, info.signature, err))
    {
        // err says why
    }
    // Read it back: what's on the card must be what was verified.
    else if (sha256_file(tmp) != info.sha256)
        err = "The file on the card is damaged";
    if (!err.empty())
    {
        remove(tmp.c_str());
        return false;
    }

    // Swap: old -> .bak, new -> old name. The .bak is removed on the next start.
    remove(bak.c_str());
    if (rename(self_path.c_str(), bak.c_str()) != 0)
    {
        remove(tmp.c_str());
        err = "Can't rename the old version";
        return false;
    }
    if (rename(tmp.c_str(), self_path.c_str()) != 0)
    {
        rename(bak.c_str(), self_path.c_str());
        remove(tmp.c_str());
        err = "Can't put the new version in place";
        return false;
    }
    return true;
}

void update_cleanup(const std::string &self_path)
{
    if (self_path.empty())
        return;
    remove((self_path + ".new").c_str());
    remove((self_path + ".bak").c_str());
}
