#include "manifest.h"

#include <cstdlib>
#include <vector>

#include "fileutil.h"

// File format: a header line, then one tab-separated line per save:
//   key \t local_path \t base_sha256 \t base_version_id \t size \t mtime
// Keys and paths can't contain tabs or newlines on FAT, so no escaping needed.

static const char *kHeader = "NDSSAVESYNC-MANIFEST 1";

static std::vector<std::string> split_tabs(const std::string &line)
{
    std::vector<std::string> out;
    size_t start = 0;
    while (true)
    {
        size_t tab = line.find('\t', start);
        if (tab == std::string::npos)
        {
            out.push_back(line.substr(start));
            return out;
        }
        out.push_back(line.substr(start, tab - start));
        start = tab + 1;
    }
}

bool Manifest::load(const std::string &path)
{
    entries.clear();
    std::string data;
    if (!file_read(path, data))
        return true;  // No manifest yet

    size_t pos = 0;
    bool first = true;
    while (pos < data.size())
    {
        size_t nl = data.find('\n', pos);
        if (nl == std::string::npos)
            nl = data.size();
        std::string line = data.substr(pos, nl - pos);
        pos = nl + 1;
        if (!line.empty() && line[line.size() - 1] == '\r')
            line.erase(line.size() - 1);

        if (first)
        {
            first = false;
            if (line != kHeader)
                return false;
            continue;
        }
        if (line.empty())
            continue;

        std::vector<std::string> f = split_tabs(line);
        if (f.size() < 6 || f[0].empty())
            continue;
        ManifestEntry e;
        e.local_path = f[1];
        e.base_sha256 = f[2];
        e.base_version_id = f[3];
        e.local_size = strtoll(f[4].c_str(), nullptr, 10);
        e.local_mtime = strtoll(f[5].c_str(), nullptr, 10);
        entries[f[0]] = e;
    }
    return true;
}

bool Manifest::save(const std::string &path) const
{
    std::string out = kHeader;
    out += '\n';
    for (const auto &kv : entries)
    {
        const ManifestEntry &e = kv.second;
        out += kv.first + '\t' + e.local_path + '\t' + e.base_sha256 + '\t' +
               e.base_version_id + '\t' + std::to_string(e.local_size) + '\t' +
               std::to_string(e.local_mtime) + '\n';
    }
    return file_write_safe(path, out);
}

ManifestEntry *Manifest::find(const std::string &key)
{
    auto it = entries.find(key);
    return it == entries.end() ? nullptr : &it->second;
}
