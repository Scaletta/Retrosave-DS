#include "config.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

static std::string trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

// The app's own Google OAuth client, built in at compile time (see Makefile).
// Users don't need their own; config.ini can still override it.
#ifndef SAVESYNC_CLIENT_ID
#define SAVESYNC_CLIENT_ID ""
#endif
#ifndef SAVESYNC_CLIENT_SECRET
#define SAVESYNC_CLIENT_SECRET ""
#endif

bool config_load(Config &cfg)
{
    cfg.client_id = SAVESYNC_CLIENT_ID;
    cfg.client_secret = SAVESYNC_CLIENT_SECRET;

    FILE *f = fopen(CONFIG_PATH, "r");
    if (f == NULL)
        return !cfg.client_id.empty() && !cfg.client_secret.empty();

    char line[512];
    while (fgets(line, sizeof(line), f))
    {
        std::string l = trim(line);
        if (l.empty() || l[0] == '#' || l[0] == ';')
            continue;
        size_t eq = l.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = trim(l.substr(0, eq));
        std::string val = trim(l.substr(eq + 1));

        if (key == "client_id" && !val.empty() && val.find("YOUR_") == std::string::npos)
            cfg.client_id = val;
        else if (key == "client_secret" && !val.empty() && val.find("YOUR_") == std::string::npos)
            cfg.client_secret = val;
        else if (key == "verify_tls")
            cfg.verify_tls = !(val == "0" || val == "false" || val == "no");
        else if (key == "device_name" && !val.empty())
            cfg.device_name = val;
        else if (key == "restore_dir")
            cfg.restore_dir = val;
        else if (key == "keep_versions")
            cfg.keep_versions = atoi(val.c_str());
        else if (key == "server_url" && !val.empty())
            cfg.server_url = val;
        else if (key == "dsi_wifi")
            cfg.dsi_wifi = !(val == "0" || val == "false" || val == "no");
        else if (key == "check_updates")
            cfg.check_updates = !(val == "0" || val == "false" || val == "no");
        else if (key == "save_dirs")
        {
            // Comma-separated list of folders
            cfg.save_dirs.clear();
            size_t start = 0;
            while (start <= val.size())
            {
                size_t comma = val.find(',', start);
                if (comma == std::string::npos)
                    comma = val.size();
                std::string d = trim(val.substr(start, comma - start));
                if (!d.empty())
                    cfg.save_dirs.push_back(d);
                start = comma + 1;
            }
            if (cfg.save_dirs.empty())
                cfg.save_dirs.push_back("/");
        }
    }
    fclose(f);

    return !cfg.client_id.empty() && !cfg.client_secret.empty();
}

std::string token_load(const char *path)
{
    FILE *f = fopen(path, "r");
    if (f == NULL)
        return "";
    char buf[1024] = { 0 };
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);
    return trim(buf);
}

bool token_save(const std::string &token, const char *path)
{
    mkdir(SAVESYNC_DIR, 0777);
    FILE *f = fopen(path, "w");
    if (f == NULL)
        return false;
    fwrite(token.data(), 1, token.size(), f);
    fclose(f);
    return true;
}

void token_delete(const char *path)
{
    unlink(path);
}

void settings_load(Settings &s)
{
    FILE *f = fopen(SETTINGS_PATH, "r");
    if (f == NULL)
        return;
    char line[256];
    while (fgets(line, sizeof(line), f))
    {
        std::string l = trim(line);
        size_t eq = l.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = trim(l.substr(0, eq));
        std::string val = trim(l.substr(eq + 1));
        if (key == "auto_sync")
            s.auto_sync = val == "1";
        else if (key == "keep_versions")
            s.keep_versions = atoi(val.c_str());
        else if (key == "storage" && !val.empty())
            s.storage = val;
        else if (key == "backend" && (val == "drive" || val == "account"))
            s.backend = val;
        else if (key == "wifi_last")
            s.wifi_last = val;
    }
    fclose(f);
}

bool settings_save(const Settings &s)
{
    mkdir(SAVESYNC_DIR, 0777);
    FILE *f = fopen(SETTINGS_PATH, "w");
    if (f == NULL)
        return false;
    fprintf(f, "# Written by Retrosave\nauto_sync = %d\nkeep_versions = %d\nstorage = %s\n",
            s.auto_sync ? 1 : 0, s.keep_versions, s.storage.c_str());
    if (!s.backend.empty())
        fprintf(f, "backend = %s\n", s.backend.c_str());
    if (!s.wifi_last.empty())
        fprintf(f, "wifi_last = %s\n", s.wifi_last.c_str());
    fclose(f);
    return true;
}
