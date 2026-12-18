// Local record of what was last synced for each save. The "base" hash is the
// content both sides agreed on at the last sync; comparing local and cloud
// against it tells us who changed what.
#pragma once

#include <map>
#include <string>

struct ManifestEntry
{
    std::string local_path;
    std::string base_sha256;      // Empty if never synced
    std::string base_version_id;
    long long local_size = -1;    // Size and mtime at the last sync, for
    long long local_mtime = -1;   // display only (not reliable for changes)
};

class Manifest
{
public:
    std::map<std::string, ManifestEntry> entries;  // By save key

    bool load(const std::string &path);  // Missing file = empty manifest, true
    bool save(const std::string &path) const;

    ManifestEntry *find(const std::string &key);
};
