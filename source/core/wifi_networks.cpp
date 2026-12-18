#include "wifi_networks.h"

static std::string trim(const std::string &s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

std::vector<SavedNetwork> wifi_networks_parse(const std::string &text)
{
    std::vector<SavedNetwork> nets;
    size_t pos = 0;
    while (pos <= text.size())
    {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();

        std::string t = trim(line);
        if (t.empty() || t[0] == '#')
            continue;
        if (t == "[network]")
        {
            nets.push_back(SavedNetwork());
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos || nets.empty())
            continue;
        std::string key = trim(line.substr(0, eq));
        // Values keep inner and trailing spaces (SSIDs and passwords can have
        // them); only the one space after "=" is dropped.
        std::string val = line.substr(eq + 1);
        if (!val.empty() && val[0] == ' ')
            val.erase(0, 1);
        SavedNetwork &n = nets.back();
        if (key == "ssid")
            n.ssid = val;
        else if (key == "security")
            n.security = trim(val);
        else if (key == "key")
            n.key = val;
    }

    // Drop incomplete blocks and duplicates, keep the order.
    std::vector<SavedNetwork> out;
    for (const SavedNetwork &n : nets)
    {
        if (n.ssid.empty() || n.ssid.size() > 32)
            continue;
        if (n.security != "open" && n.security != "wep" && n.security != "wpa2")
            continue;
        bool dup = false;
        for (const SavedNetwork &o : out)
            dup = dup || o.ssid == n.ssid;
        if (!dup && out.size() < MAX_SAVED_NETWORKS)
            out.push_back(n);
    }
    return out;
}

std::string wifi_networks_serialize(const std::vector<SavedNetwork> &nets)
{
    std::string s = "# WiFi networks added in Retrosave, most recently used first\n";
    for (const SavedNetwork &n : nets)
    {
        s += "\n[network]\n";
        s += "ssid = " + n.ssid + "\n";
        s += "security = " + n.security + "\n";
        s += "key = " + n.key + "\n";
    }
    return s;
}

void wifi_networks_remember(std::vector<SavedNetwork> &nets, const SavedNetwork &net)
{
    wifi_networks_forget(nets, net.ssid);
    nets.insert(nets.begin(), net);
    if (nets.size() > MAX_SAVED_NETWORKS)
        nets.resize(MAX_SAVED_NETWORKS);
}

bool wifi_networks_forget(std::vector<SavedNetwork> &nets, const std::string &ssid)
{
    for (size_t i = 0; i < nets.size(); i++)
    {
        if (nets[i].ssid == ssid)
        {
            nets.erase(nets.begin() + i);
            return true;
        }
    }
    return false;
}

static int hex_value(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static bool all_hex(const std::string &s)
{
    for (char c : s)
        if (hex_value(c) < 0)
            return false;
    return true;
}

bool wifi_wep_key(const std::string &typed, std::string &out)
{
    if (typed.size() == 5 || typed.size() == 13)
    {
        out = typed;
        return true;
    }
    if ((typed.size() == 10 || typed.size() == 26) && all_hex(typed))
    {
        out.clear();
        for (size_t i = 0; i < typed.size(); i += 2)
            out += (char)(hex_value(typed[i]) * 16 + hex_value(typed[i + 1]));
        return true;
    }
    return false;
}

bool wifi_wpa_key_ok(const std::string &typed)
{
    if (typed.size() == 64)
        return all_hex(typed);
    return typed.size() >= 8 && typed.size() <= 63;
}
