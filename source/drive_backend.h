// Google Drive implementation of the storage backend.
//
// Layout in Drive (only files this app created are visible to it, because it
// uses the drive.file scope):
//   Retrosave/
//     <save key>/            one folder per save, e.g. "Pokemon Platinum.sav"
//       <time>_<hash>.sav    one file per version
//
// Every version file carries appProperties (ndssavesync, key, sha256, device,
// backup) so all versions can be listed with one query.
#pragma once

#include <map>
#include <string>

#include "core/backend.h"

class DriveBackend : public Backend
{
public:
    explicit DriveBackend(const std::string &access_token) : token_(access_token) {}
    void set_token(const std::string &access_token) { token_ = access_token; }

    bool list_versions(std::vector<RemoteVersion> &out, std::string &err) override;
    bool upload(const RemoteVersion &meta, const std::string &data,
                RemoteVersion &created_out, std::string &err) override;
    bool download(const RemoteVersion &v, std::string &data, std::string &err) override;
    // Moves the version to the Drive trash, so it can still be recovered.
    bool remove(const RemoteVersion &v, std::string &err) override;

private:
    bool ensure_root(std::string &err);
    bool find_root(const char *name, std::string &id, std::string &err);
    bool ensure_folder(const std::string &key, std::string &folder_id, std::string &err);
    bool create_folder(const std::string &name, const std::string &parent,
                       std::string &id, std::string &err);

    std::string token_;
    std::string root_id_;
    std::map<std::string, std::string> folders_;  // key -> folder id
    bool folders_listed_ = false;
};
