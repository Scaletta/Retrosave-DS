// Host-side unit tests for the sync core. Run with: make -C tests
#include <cstdio>
#include <cstdlib>
#include <string>
#include <fcntl.h>
#include <sys/stat.h>
#include <ctime>
#include <unistd.h>

#include "cloud_api.h"
#include "fake_backend.h"
#include "fileutil.h"
#include "json.h"
#include "manifest.h"
#include "scanner.h"
#include "sha256.h"
#include "sync.h"
#include "version.h"
#include "wifi_networks.h"

static int g_failed = 0;
static int g_passed = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (cond) g_passed++;                                                \
        else { g_failed++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

#define CHECK_EQ(a, b) CHECK((a) == (b))

// Temp folder per test

static std::string g_tmp;

static std::string tmpdir(const char *name)
{
    std::string d = g_tmp + "/" + name;
    mkdir(d.c_str(), 0777);
    return d;
}

static void write(const std::string &path, const std::string &data)
{
    FILE *f = fopen(path.c_str(), "wb");
    fwrite(data.data(), 1, data.size(), f);
    fclose(f);
}

static std::string read(const std::string &path)
{
    std::string d;
    file_read(path, d);
    return d;
}

// A "device": its own SD folder and manifest, sharing one cloud.
struct Device
{
    std::string root;
    std::string manifest_path;
    Manifest manifest;
    SyncConfig cfg;

    Device(const std::string &r, const char *name) : root(r)
    {
        manifest_path = root + "/manifest.txt";
        cfg.device_name = name;
        cfg.keep_versions = 3;
    }

    std::vector<SyncItem> plan(Backend &b)
    {
        ScanOptions opts;
        opts.roots = { root + "/saves" };
        ScanResult sr = scan_saves(opts);
        SyncEngine e(b, manifest, cfg);
        std::vector<SyncItem> items;
        std::string err;
        bool ok = e.plan(sr.saves, items, err);
        CHECK(ok);
        return items;
    }

    // Plans and applies all automatic actions. Returns the planned items.
    std::vector<SyncItem> sync(Backend &b)
    {
        ScanOptions opts;
        opts.roots = { root + "/saves" };
        ScanResult sr = scan_saves(opts);
        SyncEngine e(b, manifest, cfg);
        std::vector<SyncItem> items;
        std::string err;
        CHECK(e.plan(sr.saves, items, err));
        std::vector<SyncItem> planned = items;
        for (SyncItem &it : items)
            if (it.action != SyncAction::Conflict && it.action != SyncAction::CloudOnly)
                CHECK(e.apply(it, err));
        CHECK(manifest.save(manifest_path));
        return planned;
    }

    std::string save(const char *name) { return root + "/saves/" + name; }

    // Rolls "key" back to the version whose content is "content".
    bool rollback(Backend &b, const char *key, const std::string &content)
    {
        ScanOptions opts;
        opts.roots = { root + "/saves" };
        SyncEngine e(b, manifest, cfg);
        std::vector<SyncItem> items;
        std::string err;
        CHECK(e.plan(scan_saves(opts).saves, items, err));
        for (SyncItem &it : items)
        {
            if (it.key != key)
                continue;
            for (const RemoteVersion &v : e.versions_of(key))
                if (v.sha256 == Sha256::of(content))
                {
                    bool ok = e.rollback(it, v, save(key), err);
                    CHECK(manifest.save(manifest_path));
                    return ok;
                }
        }
        return false;
    }
};

static SyncAction action_for(const std::vector<SyncItem> &items, const char *key)
{
    for (const SyncItem &it : items)
        if (it.key == key)
            return it.action;
    return (SyncAction)-1;
}

// Tests

static void test_sha256()
{
    CHECK_EQ(Sha256::of(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK_EQ(Sha256::of("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    std::string million(1000000, 'a');
    CHECK_EQ(Sha256::of(million), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

    Sha256 h;
    h.update("ab", 2);
    h.update("c", 1);
    CHECK_EQ(h.hex_digest(), Sha256::of("abc"));
}

static void test_json()
{
    JsonValue v;
    std::string err;
    CHECK(json_parse(R"({"files":[{"id":"a1","size":"512","appProperties":{"key":"Game.sav"}},{"id":"b2"}],"ok":true,"n":-3.5,"z":null})", v, &err));
    CHECK_EQ(v["files"].size(), 2u);
    CHECK_EQ(v["files"].at(0)["id"].as_string(), "a1");
    CHECK_EQ(v["files"].at(0)["size"].as_int(), 512);
    CHECK_EQ(v["files"].at(0)["appProperties"]["key"].as_string(), "Game.sav");
    CHECK(v["files"].at(1)["size"].is_null());
    CHECK(v["ok"].as_bool());
    CHECK_EQ(v["n"].number, -3.5);
    CHECK(v["missing"]["deeper"].is_null());

    CHECK(json_parse(R"("caf\u00e9 \ud83d\ude00 \"q\"")", v));
    CHECK_EQ(v.as_string(), "caf\xc3\xa9 \xf0\x9f\x98\x80 \"q\"");

    CHECK(!json_parse("{\"a\":", v));
    CHECK(!json_parse("[1,2", v));
    CHECK(!json_parse("{} x", v));

    CHECK_EQ(json_quote("a\"b\\c\n"), "\"a\\\"b\\\\c\\n\"");
}

static void test_manifest()
{
    std::string d = tmpdir("manifest");
    Manifest m;
    CHECK(m.load(d + "/none.txt"));
    CHECK(m.entries.empty());

    m.entries["Game A.sav"] = { "/roms/Game A.sav", "abc", "v1", 512, 1234 };
    m.entries["B.sav"] = { "/x/B.sav", "", "", -1, -1 };
    CHECK(m.save(d + "/m.txt"));

    Manifest m2;
    CHECK(m2.load(d + "/m.txt"));
    CHECK_EQ(m2.entries.size(), 2u);
    CHECK_EQ(m2.find("Game A.sav")->local_path, "/roms/Game A.sav");
    CHECK_EQ(m2.find("Game A.sav")->local_mtime, 1234);
    CHECK_EQ(m2.find("B.sav")->base_sha256, "");

    write(d + "/bad.txt", "something else\n");
    CHECK(!m2.load(d + "/bad.txt"));
}

static void test_scanner()
{
    std::string d = tmpdir("scan");
    mkdir((d + "/roms").c_str(), 0777);
    mkdir((d + "/roms/saves").c_str(), 0777);
    mkdir((d + "/savesync").c_str(), 0777);
    mkdir((d + "/other").c_str(), 0777);
    write(d + "/roms/saves/Pokemon.sav", "1");
    write(d + "/roms/Mario.SAV", "2");
    write(d + "/roms/Mario.nds", "rom");
    write(d + "/savesync/ignored.sav", "3");
    write(d + "/other/Pokemon.sav", "dup");

    ScanOptions o;
    o.roots = { d };
    ScanResult r = scan_saves(o);
    CHECK_EQ(r.saves.size(), 2u);
    CHECK_EQ(r.duplicates.size(), 1u);
    bool found_mario = false;
    for (const LocalSave &s : r.saves)
        if (s.key == "Mario.SAV")
            found_mario = true;
    CHECK(found_mario);

    o.max_depth = 0;
    CHECK_EQ(scan_saves(o).saves.size(), 0u);
}

static void test_two_devices()
{
    FakeBackend cloud;
    std::string ra = tmpdir("devA"), rb = tmpdir("devB");
    mkdir((ra + "/saves").c_str(), 0777);
    mkdir((rb + "/saves").c_str(), 0777);
    Device a(ra, "dsi"), b(rb, "dslite");

    // A has a new save: upload.
    write(a.save("Game.sav"), "level 1");
    auto items = a.sync(cloud);
    CHECK(action_for(items, "Game.sav") == SyncAction::Upload);
    CHECK_EQ(cloud.count("Game.sav", false), 1);

    // B has nothing: cloud-only, not downloaded automatically.
    items = b.sync(cloud);
    CHECK(action_for(items, "Game.sav") == SyncAction::CloudOnly);
    CHECK(read(b.save("Game.sav")).empty());

    // B restores it.
    {
        SyncEngine e(cloud, b.manifest, b.cfg);
        std::vector<SyncItem> its;
        std::string err;
        ScanOptions o;
        o.roots = { rb + "/saves" };
        CHECK(e.plan(scan_saves(o).saves, its, err));
        CHECK(e.restore("Game.sav", its[0].remote, b.save("Game.sav"), err));
        CHECK(b.manifest.save(b.manifest_path));
    }
    CHECK_EQ(read(b.save("Game.sav")), "level 1");
    CHECK(action_for(b.plan(cloud), "Game.sav") == SyncAction::InSync);

    // A plays on: upload. B then downloads.
    write(a.save("Game.sav"), "level 2");
    CHECK(action_for(a.sync(cloud), "Game.sav") == SyncAction::Upload);
    CHECK(action_for(b.sync(cloud), "Game.sav") == SyncAction::Download);
    CHECK_EQ(read(b.save("Game.sav")), "level 2");
    CHECK(action_for(a.plan(cloud), "Game.sav") == SyncAction::InSync);

    // Both play: conflict.
    write(a.save("Game.sav"), "level 3 on A");
    write(b.save("Game.sav"), "level 3 on B");
    CHECK(action_for(a.sync(cloud), "Game.sav") == SyncAction::Upload);
    auto bi = b.sync(cloud);
    CHECK(action_for(bi, "Game.sav") == SyncAction::Conflict);
    CHECK_EQ(read(b.save("Game.sav")), "level 3 on B");  // untouched

    // B keeps the cloud version: its own file is backed up first.
    {
        SyncEngine e(cloud, b.manifest, b.cfg);
        std::vector<SyncItem> its;
        std::string err;
        ScanOptions o;
        o.roots = { rb + "/saves" };
        CHECK(e.plan(scan_saves(o).saves, its, err));
        CHECK(e.resolve(its[0], Resolution::KeepCloud, err));
        CHECK(b.manifest.save(b.manifest_path));
    }
    CHECK_EQ(read(b.save("Game.sav")), "level 3 on A");
    CHECK_EQ(cloud.count("Game.sav", true), 1);
    bool backup_found = false;
    for (const RemoteVersion &v : cloud.versions)
        if (v.backup && cloud.blobs[v.id] == "level 3 on B" && v.device == "dslite")
            backup_found = true;
    CHECK(backup_found);
    CHECK(action_for(b.plan(cloud), "Game.sav") == SyncAction::InSync);
    CHECK(action_for(a.plan(cloud), "Game.sav") == SyncAction::InSync);

    // Version pruning: keep_versions = 3
    for (int i = 0; i < 5; i++)
    {
        write(a.save("Game.sav"), "progress " + std::to_string(i));
        a.sync(cloud);
    }
    CHECK_EQ(cloud.count("Game.sav", false), 3);

    // Same content on both sides without a base: no conflict.
    write(a.save("Same.sav"), "same");
    write(b.save("Same.sav"), "same");
    a.sync(cloud);
    CHECK(action_for(b.sync(cloud), "Same.sav") == SyncAction::UpdateBase);
    CHECK(action_for(b.plan(cloud), "Same.sav") == SyncAction::InSync);
}

static void test_keep_local_and_errors()
{
    FakeBackend cloud;
    std::string ra = tmpdir("devC"), rb = tmpdir("devD");
    mkdir((ra + "/saves").c_str(), 0777);
    mkdir((rb + "/saves").c_str(), 0777);
    Device a(ra, "a"), b(rb, "b");

    // Both have a save before ever syncing: conflict.
    write(a.save("X.sav"), "from a");
    write(b.save("X.sav"), "from b");
    a.sync(cloud);
    auto items = b.plan(cloud);
    CHECK(action_for(items, "X.sav") == SyncAction::Conflict);

    SyncEngine e(cloud, b.manifest, b.cfg);
    std::vector<SyncItem> its;
    std::string err;
    ScanOptions o;
    o.roots = { rb + "/saves" };
    CHECK(e.plan(scan_saves(o).saves, its, err));
    CHECK(e.resolve(its[0], Resolution::KeepLocal, err));
    CHECK_EQ(read(b.save("X.sav")), "from b");
    CHECK(action_for(a.sync(cloud), "X.sav") == SyncAction::Download);
    CHECK_EQ(read(a.save("X.sav")), "from b");

    // Backend failure during listing is reported, nothing changes.
    cloud.fail_next = true;
    SyncEngine e2(cloud, a.manifest, a.cfg);
    CHECK(!e2.plan({}, its, err));
    CHECK_EQ(err, "simulated failure");

    // Failed upload leaves the item for next time.
    write(a.save("X.sav"), "newer");
    CHECK(e2.plan(scan_saves({ { ra + "/saves" } }).saves, its, err));
    CHECK(its[0].action == SyncAction::Upload);
    cloud.fail_next = true;
    CHECK(!e2.apply(its[0], err));
    CHECK(action_for(a.plan(cloud), "X.sav") == SyncAction::Upload);
}

static void test_same_size_same_mtime()
{
    // DS saves keep their size and flashcarts may not touch the mtime, so a
    // change must be found by content alone.
    FakeBackend cloud;
    std::string r = tmpdir("devE");
    mkdir((r + "/saves").c_str(), 0777);
    Device a(r, "a");
    write(a.save("C.sav"), "AAAA");
    a.sync(cloud);
    long long size, mtime;
    file_stat(a.save("C.sav"), size, mtime);
    write(a.save("C.sav"), "BBBB");
    struct timespec ts[2] = { { (time_t)mtime, 0 }, { (time_t)mtime, 0 } };
    utimensat(AT_FDCWD, a.save("C.sav").c_str(), ts, 0);
    CHECK(action_for(a.plan(cloud), "C.sav") == SyncAction::Upload);
}

static void test_rollback()
{
    FakeBackend cloud;
    std::string ra = tmpdir("rbA"), rb = tmpdir("rbB");
    mkdir((ra + "/saves").c_str(), 0777);
    mkdir((rb + "/saves").c_str(), 0777);
    Device a(ra, "dsi"), b(rb, "dslite");
    a.cfg.keep_versions = b.cfg.keep_versions = 10;

    for (const char *lvl : { "level 1", "level 2", "level 3" })
    {
        write(a.save("Game.sav"), lvl);
        a.sync(cloud);
    }
    write(b.save("Game.sav"), "level 3");
    b.sync(cloud);
    CHECK(action_for(b.plan(cloud), "Game.sav") == SyncAction::InSync);
    CHECK_EQ(cloud.count("Game.sav", false), 3);

    // A rolls back to level 1. Level 3 is already in the cloud: no backup.
    CHECK(a.rollback(cloud, "Game.sav", "level 1"));
    CHECK_EQ(read(a.save("Game.sav")), "level 1");
    CHECK_EQ(cloud.count("Game.sav", false), 4);   // Re-uploaded as newest
    CHECK_EQ(cloud.count("Game.sav", true), 0);
    CHECK(action_for(a.plan(cloud), "Game.sav") == SyncAction::InSync);

    // B gets the rollback as a normal download.
    CHECK(action_for(b.sync(cloud), "Game.sav") == SyncAction::Download);
    CHECK_EQ(read(b.save("Game.sav")), "level 1");

    // Unsynced progress on A is backed up before rolling back.
    write(a.save("Game.sav"), "level 4 not synced");
    CHECK(a.rollback(cloud, "Game.sav", "level 2"));
    CHECK_EQ(read(a.save("Game.sav")), "level 2");
    CHECK_EQ(cloud.count("Game.sav", true), 1);
    CHECK(action_for(a.plan(cloud), "Game.sav") == SyncAction::InSync);

    // Rolling back to the newest content changes nothing in the cloud.
    CHECK(a.rollback(cloud, "Game.sav", "level 2"));
    CHECK_EQ(cloud.count("Game.sav", false), 5);
    CHECK(action_for(a.plan(cloud), "Game.sav") == SyncAction::InSync);

    // Restoring onto a console without the file works too.
    std::string rc = tmpdir("rbC");
    mkdir((rc + "/saves").c_str(), 0777);
    Device c(rc, "ds");
    CHECK(c.rollback(cloud, "Game.sav", "level 3"));
    CHECK_EQ(read(c.save("Game.sav")), "level 3");
    CHECK(action_for(a.sync(cloud), "Game.sav") == SyncAction::Download);
    CHECK_EQ(read(a.save("Game.sav")), "level 3");
}


static void test_cloud_api()
{
    // URLs
    CHECK_EQ(cloud_api_base("https://retrosave.games"), "https://retrosave.games/api/v1");
    CHECK_EQ(cloud_api_base("http://192.168.1.10:8787/"), "http://192.168.1.10:8787/api/v1");
    CHECK_EQ(cloud_escape_segment("Pokemon Platinum.sav"), "Pokemon%20Platinum.sav");
    CHECK_EQ(cloud_escape_segment("Pok\xc3\xa9mon #1 (E)&a/b?.sav"),
             "Pok%C3%A9mon%20%231%20%28E%29%26a%2Fb%3F.sav");
    CHECK_EQ(cloud_escape_segment("a-b_c.d~e"), "a-b_c.d~e");
    CHECK_EQ(cloud_upload_url("https://x/api/v1", "My Game.sav"),
             "https://x/api/v1/saves/My%20Game.sav/versions");

    // GET /versions, as the server sends it (oldest first)
    const char *list = R"({"versions":[
        {"id":"01JA","save_id":"s1","key":"Game.sav","sha256":"aa","size":524288,"device":"dsi",
         "created":"2026-12-17T09:05:03.120Z","backup":false,"restored_from":null},
        {"id":"01JB","save_id":"s1","key":"Game.sav","sha256":"bb","size":524288,"device":"Website",
         "created":"2026-12-18T10:00:00.000Z","backup":true,"restored_from":null},
        {"id":"","key":"broken.sav","sha256":"cc"}]})";
    std::vector<RemoteVersion> vs;
    std::string err;
    CHECK(cloud_parse_versions(list, vs, err));
    CHECK_EQ(vs.size(), 2u);  // The entry without an id is skipped
    CHECK_EQ(vs[0].id, "01JA");
    CHECK_EQ(vs[0].key, "Game.sav");
    CHECK_EQ(vs[0].size, 524288);
    CHECK_EQ(vs[0].device, "dsi");
    CHECK_EQ(vs[0].created, "2026-12-17T09:05:03.120Z");
    CHECK(!vs[0].backup);
    CHECK(vs[1].backup);
    CHECK(cloud_parse_versions(R"({"versions":[]})", vs, err));
    CHECK(vs.empty());
    CHECK(!cloud_parse_versions(R"({"error":"x"})", vs, err));
    CHECK(!cloud_parse_versions("<html>", vs, err));

    // Upload response
    RemoteVersion up;
    CHECK(cloud_parse_upload(R"({"version":{"id":"01JC","key":"Game.sav","sha256":"dd","size":3,"device":"dsi","created":"2026-12-18T11:00:00.000Z","backup":false}})", up, err));
    CHECK_EQ(up.id, "01JC");
    CHECK_EQ(up.size, 3);
    CHECK(!cloud_parse_upload("{}", up, err));

    // Errors
    CHECK_EQ(cloud_describe_error("upload", 413, R"({"error":"quota_exceeded","message":"Your storage is full."})", ""),
             "upload: HTTP 413 quota_exceeded: Your storage is full.");
    CHECK_EQ(cloud_describe_error("list", 401, R"({"error":"invalid_token"})", ""),
             "list: HTTP 401 invalid_token");
    CHECK_EQ(cloud_describe_error("list", 502, "Bad gateway", ""), "list: HTTP 502");
    CHECK_EQ(cloud_describe_error("list", 0, "", "Couldn't connect"), "list: network: Couldn't connect");

    // Device linking
    CloudDeviceCode dc;
    CHECK(cloud_parse_device_code(R"({"device_code":"dev123","user_code":"ABCD-EFGH","verification_uri":"https://retrosave.games/link","verification_uri_complete":"https://retrosave.games/link?code=ABCD-EFGH","expires_in":600,"interval":5})", dc, err));
    CHECK_EQ(dc.user_code, "ABCD-EFGH");
    CHECK_EQ(dc.verification_uri_complete, "https://retrosave.games/link?code=ABCD-EFGH");
    CHECK_EQ(dc.expires_in, 600);
    CHECK_EQ(dc.interval, 5);
    CHECK(cloud_parse_device_code(R"({"device_code":"d","user_code":"U","verification_uri":"https://x/link"})", dc, err));
    CHECK_EQ(dc.verification_uri_complete, "https://x/link");  // Falls back to the plain URL
    CHECK(!cloud_parse_device_code(R"({"user_code":"U"})", dc, err));
    CHECK_EQ(cloud_device_code_body("Nintendo DSi", "v0.6"),
             R"({"model":"Nintendo DSi","app_version":"v0.6","platform":"nds"})");

    // Game info for the website
    CloudGameInfo gi;
    gi.title = "Pok\xC3\xA9mon Platinum Version";
    gi.game_code = "CPUE";
    std::vector<std::string> gh = cloud_game_headers(gi);
    CHECK(gh.size() == 2);
    CHECK_EQ(gh[0], "X-Game-Title: Pok%C3%A9mon%20Platinum%20Version");
    CHECK_EQ(gh[1], "X-Game-Code: CPUE");
    gi.game_code = "C\r\nX";  // Never lets header injection through
    CHECK_EQ(cloud_game_headers(gi)[1], "X-Game-Code: CX");
    CHECK(cloud_game_headers(CloudGameInfo()).empty());
    CHECK_EQ(cloud_icon_url("https://x/api/v1", "A B.sav"), "https://x/api/v1/saves/A%20B.sav/icon");
    CHECK_EQ(cloud_google_helper_url("https://retrosave.games/", "ABCD-EFGH"),
             "https://retrosave.games/google?code=ABCD-EFGH");

    std::map<std::string, std::string> shas;
    CHECK(cloud_parse_icon_shas(
        R"({"versions":[{"id":"1","key":"A.sav","icon_sha256":"abc"},)"
        R"({"id":"2","key":"B.sav","icon_sha256":null},{"id":"3","key":"C.sav"}]})", shas));
    CHECK(shas.size() == 3);
    CHECK_EQ(shas["A.sav"], "abc");
    CHECK_EQ(shas["B.sav"], "");
    CHECK(!cloud_parse_icon_shas("nope", shas));

    std::map<std::string, CloudGameInfo> games;
    std::string icon(CLOUD_NDS_ICON_BYTES, '\x11');
    games["A.sav"].icon = icon;   // Server has another icon: send
    games["B.sav"].icon = icon;   // Server has none: send
    games["C.sav"].icon = icon;   // Server has this one: skip
    games["D.sav"].icon = icon;   // Not in the account: skip
    games["E.sav"].icon = "short";  // Not a valid icon: skip
    std::map<std::string, std::string> server = {
        { "A.sav", "old" }, { "B.sav", "" }, { "C.sav", Sha256::of(icon) }, { "E.sav", "" } };
    std::vector<std::string> send = cloud_icons_to_send(games, server);
    CHECK(send.size() == 2);
    CHECK_EQ(send[0], "A.sav");
    CHECK_EQ(send[1], "B.sav");

    std::string tok, name;
    CHECK(cloud_parse_device_token(200, R"({"access_token":"t0k","token_type":"Bearer","device_id":"d1","device_name":"My DSi"})", tok, name, err) == CloudPoll::Linked);
    CHECK_EQ(tok, "t0k");
    CHECK_EQ(name, "My DSi");
    CHECK(cloud_parse_device_token(200, "{}", tok, name, err) == CloudPoll::Error);
    CHECK(cloud_parse_device_token(400, R"({"error":"authorization_pending","message":"authorization_pending"})", tok, name, err) == CloudPoll::Pending);
    CHECK(cloud_parse_device_token(400, R"({"error":"slow_down"})", tok, name, err) == CloudPoll::SlowDown);
    CHECK(cloud_parse_device_token(400, R"({"error":"access_denied"})", tok, name, err) == CloudPoll::Denied);
    CHECK(cloud_parse_device_token(400, R"({"error":"expired_token"})", tok, name, err) == CloudPoll::Expired);
    CHECK(cloud_parse_device_token(400, R"({"error":"invalid_grant"})", tok, name, err) == CloudPoll::Expired);
    CHECK(cloud_parse_device_token(500, "oops", tok, name, err) == CloudPoll::Error);
    CHECK_EQ(err, "device/token: HTTP 500");
}

// The sync engine with versions as the account API lists them: ISO 8601
// times with milliseconds, ids that don't sort by time.
static void test_cloud_versions_in_engine()
{
    FakeBackend cloud;
    std::string r = tmpdir("cloudE");
    mkdir((r + "/saves").c_str(), 0777);
    Device a(r, "dsi");

    std::string list = std::string(R"({"versions":[)") +
        R"({"id":"zz1","key":"Game.sav","sha256":")" + Sha256::of("old") +
        R"(","size":3,"device":"ds","created":"2026-12-17T09:05:03.120Z","backup":false},)" +
        R"({"id":"aa2","key":"Game.sav","sha256":")" + Sha256::of("new") +
        R"(","size":3,"device":"ds","created":"2026-12-17T09:05:03.950Z","backup":false},)" +
        R"({"id":"mm3","key":"Game.sav","sha256":")" + Sha256::of("backup") +
        R"(","size":6,"device":"ds","created":"2026-12-18T00:00:00.000Z","backup":true}]})";
    std::string err;
    CHECK(cloud_parse_versions(list, cloud.versions, err));
    cloud.blobs["zz1"] = "old";
    cloud.blobs["aa2"] = "new";
    cloud.blobs["mm3"] = "backup";

    // The newest non-backup version is the head, whatever the ids say.
    write(a.save("Game.sav"), "new");
    CHECK(action_for(a.sync(cloud), "Game.sav") == SyncAction::UpdateBase);
    CHECK(action_for(a.plan(cloud), "Game.sav") == SyncAction::InSync);

    SyncEngine e(cloud, a.manifest, a.cfg);
    std::vector<SyncItem> items;
    ScanOptions o;
    o.roots = { r + "/saves" };
    CHECK(e.plan(scan_saves(o).saves, items, err));
    std::vector<RemoteVersion> hist = e.versions_of("Game.sav");
    CHECK_EQ(hist.size(), 3u);
    CHECK_EQ(hist[0].id, "mm3");
    CHECK_EQ(hist[1].id, "aa2");
    CHECK_EQ(hist[2].id, "zz1");
}

static void test_version_compare()
{
    CHECK(version_compare("v0.6.0", "v0.5.0-beta") > 0);
    CHECK(version_compare("v0.5.0", "v0.5.0-beta") > 0);
    CHECK(version_compare("v0.5.0-beta", "0.5.0-beta") == 0);
    CHECK(version_compare("v0.5.0-beta", "v0.5.0-beta.2") < 0);
    CHECK(version_compare("v0.5.0-beta.2", "v0.5.0-beta.10") < 0);
    CHECK(version_compare("v0.5.0-alpha", "v0.5.0-beta") < 0);
    CHECK(version_compare("v0.10.0", "v0.9.9") > 0);
    CHECK(version_compare("v1.0", "v1.0.0") == 0);
    CHECK(version_compare("v1.0.0+build5", "v1.0.0") == 0);
    CHECK(version_compare("v0.4.9", "v0.5.0-beta") < 0);
}

static void test_wifi_networks()
{
    // Parse: spaces inside values are kept, bad blocks dropped, max 3
    std::string text =
        "# comment\n"
        "[network]\nssid = Home WiFi\nsecurity = wpa2\nkey = pass word \n"
        "[network]\nssid = Cafe\nsecurity = open\nkey = \n"
        "[network]\nssid = Broken\nsecurity = wpa3\nkey = x\n"
        "[network]\nssid = Home WiFi\nsecurity = wep\nkey = dup\n"
        "[network]\nssid = Office\r\nsecurity = wep\r\nkey = 12345\r\n"
        "[network]\nssid = Fourth\nsecurity = open\n";
    std::vector<SavedNetwork> n = wifi_networks_parse(text);
    CHECK_EQ(n.size(), (size_t)3);
    CHECK_EQ(n[0].ssid, std::string("Home WiFi"));
    CHECK_EQ(n[0].key, std::string("pass word "));
    CHECK_EQ(n[1].security, std::string("open"));
    CHECK_EQ(n[2].ssid, std::string("Office"));
    CHECK_EQ(n[2].key, std::string("12345"));

    // Round trip
    std::vector<SavedNetwork> back = wifi_networks_parse(wifi_networks_serialize(n));
    CHECK_EQ(back.size(), n.size());
    for (size_t i = 0; i < back.size() && i < n.size(); i++)
    {
        CHECK_EQ(back[i].ssid, n[i].ssid);
        CHECK_EQ(back[i].security, n[i].security);
        CHECK_EQ(back[i].key, n[i].key);
    }

    // Remember: moves to the front, replaces, drops the oldest
    wifi_networks_remember(n, { "Office", "wpa2", "newpassword" });
    CHECK_EQ(n.size(), (size_t)3);
    CHECK_EQ(n[0].ssid, std::string("Office"));
    CHECK_EQ(n[0].key, std::string("newpassword"));
    wifi_networks_remember(n, { "Hotspot", "wpa2", "12345678" });
    CHECK_EQ(n.size(), (size_t)3);
    CHECK_EQ(n[0].ssid, std::string("Hotspot"));
    CHECK_EQ(n[2].ssid, std::string("Home WiFi"));  // "Cafe" was the oldest

    CHECK(wifi_networks_forget(n, "Office"));
    CHECK(!wifi_networks_forget(n, "Office"));
    CHECK_EQ(n.size(), (size_t)2);

    // Keys
    std::string k;
    CHECK(wifi_wep_key("abcde", k) && k == "abcde");
    CHECK(wifi_wep_key("0A1b2C3d4E", k) && k.size() == 5 && (unsigned char)k[0] == 0x0a &&
          (unsigned char)k[4] == 0x4e);
    CHECK(!wifi_wep_key("0A1b2C3d4G", k));
    CHECK(!wifi_wep_key("abcdef", k));
    CHECK(wifi_wpa_key_ok("12345678"));
    CHECK(!wifi_wpa_key_ok("1234567"));
    CHECK(!wifi_wpa_key_ok(std::string(64, 'z')));
    CHECK(wifi_wpa_key_ok(std::string(64, 'a')));
}

int main()
{
    char tmpl[] = "/tmp/savesync-test-XXXXXX";
    char *d = mkdtemp(tmpl);
    if (!d)
    {
        perror("mkdtemp");
        return 1;
    }
    g_tmp = d;

    struct { const char *name; void (*fn)(); } tests[] = {
        { "sha256", test_sha256 },
        { "json", test_json },
        { "manifest", test_manifest },
        { "scanner", test_scanner },
        { "two devices", test_two_devices },
        { "keep local and errors", test_keep_local_and_errors },
        { "same size and mtime", test_same_size_same_mtime },
        { "rollback", test_rollback },
        { "cloud api", test_cloud_api },
        { "cloud versions in engine", test_cloud_versions_in_engine },
        { "version compare", test_version_compare },
        { "wifi networks", test_wifi_networks },
    };
    for (auto &t : tests)
    {
        int before = g_failed;
        t.fn();
        printf("%s %s\n", g_failed == before ? "ok  " : "FAIL", t.name);
    }

    printf("\n%d checks passed, %d failed\n", g_passed, g_failed);
    return g_failed ? 1 : 0;
}
