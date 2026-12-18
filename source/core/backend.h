// Storage backend interface. Google Drive is the first implementation; the
// sync engine only talks to this interface so other backends (WebDAV,
// Dropbox...) can be added later. Tests use an in-memory fake.
#pragma once

#include <string>
#include <vector>

// One stored version of one save in the cloud.
struct RemoteVersion
{
    std::string id;          // Backend-specific id
    std::string key;         // Save key (file name, e.g. "Pokemon Platinum.sav")
    std::string sha256;      // Hash of the content
    std::string device;      // Device that uploaded it
    std::string created;     // Server time, sortable (ISO 8601 or counter)
    long long size = 0;
    bool backup = false;     // A local copy saved before a conflict was resolved
                             // in favour of the cloud. Never becomes the head.
};

class Backend
{
public:
    virtual ~Backend() {}

    // Lists every version of every save.
    virtual bool list_versions(std::vector<RemoteVersion> &out, std::string &err) = 0;

    // Stores data as a new version. "meta" provides key, sha256, device and
    // backup; the backend fills in id, created and size in "created_out".
    virtual bool upload(const RemoteVersion &meta, const std::string &data,
                        RemoteVersion &created_out, std::string &err) = 0;

    virtual bool download(const RemoteVersion &v, std::string &data, std::string &err) = 0;

    virtual bool remove(const RemoteVersion &v, std::string &err) = 0;
};
