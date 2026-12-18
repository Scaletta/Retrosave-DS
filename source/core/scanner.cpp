#include "scanner.h"

#include <algorithm>
#include <cctype>
#include <dirent.h>
#include <set>
#include <sys/stat.h>

#include "fileutil.h"

static std::string lower(std::string s)
{
    for (char &c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

static bool has_extension(const std::string &name, const std::vector<std::string> &exts)
{
    std::string l = lower(name);
    for (const std::string &e : exts)
    {
        std::string le = lower(e);
        if (l.size() > le.size() && l.compare(l.size() - le.size(), le.size(), le) == 0)
            return true;
    }
    return false;
}

static void scan_dir(const ScanOptions &opts, const std::string &dir, int depth,
                     std::set<std::string> &seen, ScanResult &res)
{
    DIR *d = opendir(dir.c_str());
    if (d == NULL)
        return;

    std::vector<std::string> subdirs;
    std::vector<std::string> files;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL)
    {
        std::string name = ent->d_name;
        if (name == "." || name == ".." || name.empty() || name[0] == '.')
            continue;

        std::string full = path_join(dir, name);
        struct stat st;
        if (stat(full.c_str(), &st) != 0)
            continue;

        if (S_ISDIR(st.st_mode))
        {
            std::string ln = lower(name);
            bool skip = false;
            for (const std::string &s : opts.skip_dirs)
                if (ln == lower(s))
                    skip = true;
            if (!skip)
                subdirs.push_back(name);
        }
        else if (S_ISREG(st.st_mode) && has_extension(name, opts.extensions))
        {
            files.push_back(name);
        }
    }
    closedir(d);

    // Sorted so results don't depend on directory order.
    std::sort(files.begin(), files.end());
    std::sort(subdirs.begin(), subdirs.end());

    for (const std::string &name : files)
    {
        std::string full = path_join(dir, name);
        if (seen.count(name))
        {
            res.duplicates.push_back(full);
            continue;
        }
        LocalSave s;
        s.key = name;
        s.path = full;
        if (!file_stat(full, s.size, s.mtime))
            continue;
        seen.insert(name);
        res.saves.push_back(s);
    }

    if (depth < opts.max_depth)
        for (const std::string &name : subdirs)
            scan_dir(opts, path_join(dir, name), depth + 1, seen, res);
}

ScanResult scan_saves(const ScanOptions &opts)
{
    ScanResult res;
    std::set<std::string> seen;
    for (const std::string &root : opts.roots)
        scan_dir(opts, root, 0, seen, res);
    return res;
}
