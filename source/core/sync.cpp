#include "sync.h"

#include <algorithm>
#include <map>

#include "fileutil.h"
#include "sha256.h"

const char *sync_action_name(SyncAction a)
{
    switch (a)
    {
        case SyncAction::InSync: return "in sync";
        case SyncAction::UpdateBase: return "in sync";
        case SyncAction::Upload: return "upload";
        case SyncAction::Download: return "download";
        case SyncAction::Conflict: return "conflict";
        case SyncAction::CloudOnly: return "cloud only";
    }
    return "?";
}

static bool newer(const RemoteVersion &a, const RemoteVersion &b)
{
    if (a.created != b.created)
        return a.created > b.created;
    return a.id > b.id;
}

std::vector<RemoteVersion> SyncEngine::versions_of(const std::string &key) const
{
    std::vector<RemoteVersion> out;
    for (const RemoteVersion &v : remote_)
        if (v.key == key)
            out.push_back(v);
    std::sort(out.begin(), out.end(), newer);
    return out;
}

static SyncAction decide(const SyncItem &it)
{
    if (it.has_local && it.has_remote)
    {
        const std::string &L = it.local_sha256;
        const std::string &R = it.remote.sha256;
        const std::string &B = it.base_sha256;
        if (L == R)
            return B == L ? SyncAction::InSync : SyncAction::UpdateBase;
        if (B.empty())
            return SyncAction::Conflict;
        if (L != B && R == B)
            return SyncAction::Upload;
        if (L == B && R != B)
            return SyncAction::Download;
        return SyncAction::Conflict;
    }
    if (it.has_local)
        return SyncAction::Upload;
    return SyncAction::CloudOnly;
}

bool SyncEngine::plan(const std::vector<LocalSave> &locals, std::vector<SyncItem> &items,
                      std::string &err)
{
    items.clear();
    remote_.clear();
    if (!backend_.list_versions(remote_, err))
        return false;

    // Newest non-backup version per key
    std::map<std::string, RemoteVersion> heads;
    for (const RemoteVersion &v : remote_)
    {
        if (v.backup)
            continue;
        auto it = heads.find(v.key);
        if (it == heads.end() || newer(v, it->second))
            heads[v.key] = v;
    }

    std::map<std::string, SyncItem> byKey;

    for (const LocalSave &l : locals)
    {
        SyncItem it;
        it.key = l.key;
        it.has_local = true;
        it.local = l;

        // Always hash. Size and mtime can't be trusted to detect changes:
        // DS saves have a fixed size, and flashcarts and nds-bootstrap write
        // saves straight to the file's sectors without updating its mtime.
        it.local_sha256 = sha256_file(l.path);

        if (it.local_sha256.empty())
            continue;  // Unreadable, skip
        byKey[l.key] = it;
    }

    for (const auto &kv : heads)
    {
        SyncItem &it = byKey[kv.first];
        it.key = kv.first;
        it.has_remote = true;
        it.remote = kv.second;
    }

    for (auto &kv : byKey)
    {
        SyncItem &it = kv.second;
        ManifestEntry *m = manifest_.find(it.key);
        if (m)
        {
            it.base_sha256 = m->base_sha256;
            if (!it.has_local)
                it.local.path = m->local_path;  // Where it used to be
        }
        it.action = decide(it);
        items.push_back(it);
    }

    return true;
}

void SyncEngine::remember(const std::string &key, const std::string &path,
                          const std::string &sha, const std::string &version_id)
{
    ManifestEntry &e = manifest_.entries[key];
    e.local_path = path;
    e.base_sha256 = sha;
    e.base_version_id = version_id;
    if (!file_stat(path, e.local_size, e.local_mtime))
    {
        e.local_size = -1;
        e.local_mtime = -1;
    }
}

bool SyncEngine::do_upload(SyncItem &item, bool backup, std::string &err)
{
    std::string data;
    if (!file_read(item.local.path, data))
    {
        err = "can't read " + item.local.path;
        return false;
    }
    // Hash what we actually upload, in case the file changed since planning.
    std::string sha = Sha256::of(data);

    RemoteVersion meta;
    meta.key = item.key;
    meta.sha256 = sha;
    meta.device = cfg_.device_name;
    meta.backup = backup;

    RemoteVersion created;
    if (!backend_.upload(meta, data, created, err))
        return false;
    remote_.push_back(created);

    if (!backup)
    {
        item.local_sha256 = sha;
        item.remote = created;
        item.has_remote = true;
        remember(item.key, item.local.path, sha, created.id);
    }
    prune(item.key);
    return true;
}

bool SyncEngine::do_download(SyncItem &item, std::string &err)
{
    std::string data;
    if (!backend_.download(item.remote, data, err))
        return false;
    std::string sha = Sha256::of(data);
    if (!item.remote.sha256.empty() && sha != item.remote.sha256)
    {
        err = "downloaded data doesn't match its hash";
        return false;
    }
    if (!file_write_safe(item.local.path, data))
    {
        err = "can't write " + item.local.path;
        return false;
    }
    item.local_sha256 = sha;
    item.has_local = true;
    remember(item.key, item.local.path, sha, item.remote.id);
    return true;
}

void SyncEngine::prune(const std::string &key)
{
    if (cfg_.keep_versions <= 0)
        return;
    std::vector<RemoteVersion> all = versions_of(key);
    int normal = 0, backups = 0;
    for (const RemoteVersion &v : all)
    {
        int &count = v.backup ? backups : normal;
        count++;
        if (count <= cfg_.keep_versions)
            continue;
        std::string err;
        if (backend_.remove(v, err))
        {
            for (size_t i = 0; i < remote_.size(); i++)
                if (remote_[i].id == v.id)
                {
                    remote_.erase(remote_.begin() + i);
                    break;
                }
        }
    }
}

bool SyncEngine::apply(SyncItem &item, std::string &err)
{
    bool ok = true;
    switch (item.action)
    {
        case SyncAction::InSync:
            return true;
        case SyncAction::UpdateBase:
            remember(item.key, item.local.path, item.local_sha256, item.remote.id);
            break;
        case SyncAction::Upload:
            ok = do_upload(item, false, err);
            break;
        case SyncAction::Download:
            ok = do_download(item, err);
            break;
        case SyncAction::Conflict:
            err = "conflict needs a decision";
            return false;
        case SyncAction::CloudOnly:
            err = "cloud-only save needs a restore";
            return false;
    }
    if (ok)
    {
        item.base_sha256 = item.local_sha256;
        item.action = SyncAction::InSync;
    }
    return ok;
}

bool SyncEngine::resolve(SyncItem &item, Resolution r, std::string &err)
{
    if (item.action != SyncAction::Conflict)
    {
        err = "not a conflict";
        return false;
    }
    bool ok = false;
    switch (r)
    {
        case Resolution::Skip:
            return true;
        case Resolution::KeepLocal:
            ok = do_upload(item, false, err);
            break;
        case Resolution::KeepCloud:
            ok = do_upload(item, true, err) && do_download(item, err);
            break;
    }
    if (ok)
    {
        item.base_sha256 = item.local_sha256;
        item.action = SyncAction::InSync;
    }
    return ok;
}

bool SyncEngine::restore(const std::string &key, const RemoteVersion &v,
                         const std::string &dest_path, std::string &err)
{
    SyncItem item;
    item.key = key;
    item.local.path = dest_path;
    item.remote = v;
    item.has_remote = true;

    // If a different local file exists, back it up first.
    std::string current = sha256_file(dest_path);
    if (!current.empty() && current != v.sha256)
    {
        item.has_local = true;
        if (!do_upload(item, true, err))
            return false;
    }
    return do_download(item, err);
}

bool SyncEngine::rollback(SyncItem &item, const RemoteVersion &v,
                          const std::string &dest_path, std::string &err)
{
    if (item.local.path.empty())
        item.local.path = dest_path;
    std::string current = sha256_file(item.local.path);

    // Back up the current save unless the cloud already has this exact data.
    if (!current.empty() && current != v.sha256)
    {
        bool known = false;
        for (const RemoteVersion &r : remote_)
            if (r.key == item.key && r.sha256 == current)
                known = true;
        if (!known)
        {
            item.has_local = true;
            if (!do_upload(item, true, err))
                return false;
        }
    }

    // Newest regular version before the rollback
    RemoteVersion head;
    bool has_head = false;
    for (const RemoteVersion &r : versions_of(item.key))
        if (!r.backup)
        {
            head = r;
            has_head = true;
            break;
        }

    item.remote = v;
    item.has_remote = true;
    if (current != v.sha256)
    {
        if (!do_download(item, err))
            return false;
    }
    item.has_local = true;
    item.local_sha256 = v.sha256;

    if (has_head && head.sha256 == v.sha256)
    {
        // Already the newest content: just point the manifest at it.
        item.remote = head;
        remember(item.key, item.local.path, v.sha256, head.id);
    }
    else if (!do_upload(item, false, err))
        return false;

    item.base_sha256 = item.local_sha256;
    item.action = SyncAction::InSync;
    return true;
}
