// Self-update: asks retrosave.games for the latest release, downloads the
// new .nds next to the running one, checks its SHA-256 and signature, then
// swaps it in. The running copy is in RAM, so its file can be replaced.
//
// Releases are signed in CI with an ECDSA P-256 key (tools/gen_update_key.sh);
// its public half is built into the app (source/update_key.h). A build
// without a key can see that an update exists but won't install one.
#pragma once

#include <string>

struct UpdateInfo
{
    std::string version;     // Release tag, e.g. "v0.6.0"
    std::string url;         // Where the .nds is downloaded from
    std::string sha256;      // Hex
    std::string signature;   // Base64 DER ECDSA signature over the SHA-256
    std::string notes;       // Release notes (may be empty)
    long long size = 0;
};

enum class UpdateCheck { None, Available, Failed };

// GET <server>/api/v1/app/latest. Available if that version is newer than
// current; None if not (or no release was published yet).
UpdateCheck update_check(const std::string &server_url, const std::string &current,
                         UpdateInfo &info, std::string &err);

// True when a signing key is built in, so updates can be installed.
bool update_can_install(void);

// The running .nds, from argv[0] ("fat:/Retrosave.nds", "sd:/apps/..."), if
// that file exists. Empty when the loader didn't say or the path is wrong.
std::string update_self_path(void);

// Called while downloading. Return false to cancel.
typedef bool (*UpdateProgressFn)(long long done, long long total);

// Downloads, verifies and installs the update over self_path. On failure the
// old .nds is left as it was.
bool update_install(const UpdateInfo &info, const std::string &self_path,
                    UpdateProgressFn progress, std::string &err);

// Removes what an earlier update left behind (<self>.bak, <self>.new).
void update_cleanup(const std::string &self_path);
