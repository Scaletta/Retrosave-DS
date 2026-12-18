#include "fileutil.h"

#include <cstdio>
#include <sys/stat.h>

bool file_read(const std::string &path, std::string &data)
{
    data.clear();
    FILE *f = fopen(path.c_str(), "rb");
    if (f == NULL)
        return false;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        data.append(buf, n);
    bool ok = !ferror(f);
    fclose(f);
    return ok;
}

bool file_write_safe(const std::string &path, const std::string &data)
{
    std::string tmp = path + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (f == NULL)
        return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = (fflush(f) == 0) && ok;
    ok = (fclose(f) == 0) && ok;
    if (!ok)
    {
        remove(tmp.c_str());
        return false;
    }

    // FAT can't rename over an existing file, so remove the old one first.
    // If the rename then fails, the new data is still in the .tmp file.
    remove(path.c_str());
    return rename(tmp.c_str(), path.c_str()) == 0;
}

bool file_stat(const std::string &path, long long &size, long long &mtime)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0)
        return false;
    size = (long long)st.st_size;
    mtime = (long long)st.st_mtime;
    return true;
}

std::string path_basename(const std::string &path)
{
    size_t pos = path.find_last_of("/\\");
    if (pos == std::string::npos)
    {
        // Drive prefix like "sd:" with no slash
        size_t colon = path.find(':');
        return colon == std::string::npos ? path : path.substr(colon + 1);
    }
    return path.substr(pos + 1);
}

std::string path_join(const std::string &dir, const std::string &name)
{
    if (dir.empty())
        return name;
    char last = dir[dir.size() - 1];
    if (last == '/' || last == '\\')
        return dir + name;
    return dir + "/" + name;
}
