// In-memory backend for tests.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "backend.h"

class FakeBackend : public Backend
{
public:
    std::vector<RemoteVersion> versions;
    std::map<std::string, std::string> blobs;  // id -> data
    int counter = 0;
    bool fail_next = false;

    bool list_versions(std::vector<RemoteVersion> &out, std::string &err) override
    {
        if (check_fail(err))
            return false;
        out = versions;
        return true;
    }

    bool upload(const RemoteVersion &meta, const std::string &data,
                RemoteVersion &created_out, std::string &err) override
    {
        if (check_fail(err))
            return false;
        created_out = meta;
        counter++;
        char buf[32];
        snprintf(buf, sizeof(buf), "%08d", counter);
        created_out.id = std::string("v") + buf;
        created_out.created = buf;
        created_out.size = (long long)data.size();
        versions.push_back(created_out);
        blobs[created_out.id] = data;
        return true;
    }

    bool download(const RemoteVersion &v, std::string &data, std::string &err) override
    {
        if (check_fail(err))
            return false;
        auto it = blobs.find(v.id);
        if (it == blobs.end())
        {
            err = "not found";
            return false;
        }
        data = it->second;
        return true;
    }

    bool remove(const RemoteVersion &v, std::string &err) override
    {
        if (check_fail(err))
            return false;
        for (size_t i = 0; i < versions.size(); i++)
            if (versions[i].id == v.id)
            {
                versions.erase(versions.begin() + i);
                blobs.erase(v.id);
                return true;
            }
        err = "not found";
        return false;
    }

    int count(const std::string &key, bool backup) const
    {
        int n = 0;
        for (const RemoteVersion &v : versions)
            if (v.key == key && v.backup == backup)
                n++;
        return n;
    }

private:
    bool check_fail(std::string &err)
    {
        if (!fail_next)
            return false;
        fail_next = false;
        err = "simulated failure";
        return true;
    }
};
