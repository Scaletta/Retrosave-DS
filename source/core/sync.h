// The sync engine: decides per save what to do, and does it.
//
// Rules (L = local hash, R = newest cloud version, B = base from manifest):
//   L == R                -> in sync (update B if needed)
//   L != B, R == B        -> upload
//   L == B, R != B        -> download
//   L != B, R != B        -> conflict, the user decides
//   no B, both exist      -> conflict (unless equal)
//   only local            -> upload
//   only in the cloud     -> "cloud only": offered as a restore, never automatic
//
// Nothing is ever lost: every upload is a new version, and when a conflict is
// resolved in favour of the cloud the local file is uploaded as a backup first.
#pragma once

#include <string>
#include <vector>

#include "backend.h"
#include "manifest.h"
#include "scanner.h"

enum class SyncAction
{
    InSync,
    UpdateBase,   // Both sides equal but manifest outdated; no transfer
    Upload,
    Download,
    Conflict,
    CloudOnly,
};

const char *sync_action_name(SyncAction a);

enum class Resolution
{
    KeepLocal,  // Upload local as the newest version
    KeepCloud,  // Back up local to the cloud, then download the cloud version
    Skip,
};

struct SyncItem
{
    std::string key;
    bool has_local = false;
    LocalSave local;
    std::string local_sha256;
    bool has_remote = false;
    RemoteVersion remote;      // Newest non-backup version
    std::string base_sha256;
    SyncAction action = SyncAction::InSync;
};

struct SyncConfig
{
    std::string device_name = "nds";
    int keep_versions = 10;    // Per save, older versions are deleted
};

class SyncEngine
{
public:
    SyncEngine(Backend &backend, Manifest &manifest, const SyncConfig &cfg)
        : backend_(backend), manifest_(manifest), cfg_(cfg) {}

    void set_keep_versions(int n) { cfg_.keep_versions = n; }

    // Hashes local saves, lists the cloud and fills "items". Returns false on a backend error.
    bool plan(const std::vector<LocalSave> &locals, std::vector<SyncItem> &items,
              std::string &err);

    // Runs the automatic part of an item: Upload, Download or UpdateBase.
    // Conflicts and CloudOnly items need resolve() / restore().
    bool apply(SyncItem &item, std::string &err);

    bool resolve(SyncItem &item, Resolution r, std::string &err);

    // Downloads a cloud-only save to "dest_path" (or any version to restore).
    bool restore(const std::string &key, const RemoteVersion &v,
                 const std::string &dest_path, std::string &err);

    // Rolls a save back to an older version "v": the current local save is
    // backed up first if the cloud doesn't have it yet, "v" is written to the
    // card, and then uploaded again as the newest version so other consoles
    // get the rollback too. "dest_path" is used when the item has no local file.
    bool rollback(SyncItem &item, const RemoteVersion &v, const std::string &dest_path,
                  std::string &err);

    // All versions of one save, newest first (backups included).
    std::vector<RemoteVersion> versions_of(const std::string &key) const;

private:
    bool do_upload(SyncItem &item, bool backup, std::string &err);
    bool do_download(SyncItem &item, std::string &err);
    void prune(const std::string &key);
    void remember(const std::string &key, const std::string &path,
                  const std::string &sha, const std::string &version_id);

    Backend &backend_;
    Manifest &manifest_;
    SyncConfig cfg_;
    std::vector<RemoteVersion> remote_;
};
