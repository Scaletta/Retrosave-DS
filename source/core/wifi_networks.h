// WiFi networks the user added in Retrosave (apart from the console's own WFC
// settings), kept in /retrosave/wifi.ini. Pure C++ so it is unit tested.
#pragma once

#include <string>
#include <vector>

#define MAX_SAVED_NETWORKS 3

struct SavedNetwork
{
    std::string ssid;
    std::string security;  // "open", "wep" or "wpa2"
    std::string key;       // Password, empty for open networks
};

// File format: one block per network, most recently used first.
//   [network]
//   ssid = My WiFi
//   security = wpa2
//   key = secret
std::vector<SavedNetwork> wifi_networks_parse(const std::string &text);
std::string wifi_networks_serialize(const std::vector<SavedNetwork> &nets);

// Puts net first (replacing a saved one with the same SSID) and keeps at most
// MAX_SAVED_NETWORKS, dropping the least recently used.
void wifi_networks_remember(std::vector<SavedNetwork> &nets, const SavedNetwork &net);
// Removes the network with this SSID. Returns false if there was none.
bool wifi_networks_forget(std::vector<SavedNetwork> &nets, const std::string &ssid);

// Turns a typed WEP key into the bytes DSWiFi wants: 5 or 13 characters are
// used as they are, 10 or 26 hex digits are decoded. Returns false otherwise.
bool wifi_wep_key(const std::string &typed, std::string &out);
// WPA2 passphrases have 8 to 63 characters (or 64 hex digits).
bool wifi_wpa_key_ok(const std::string &typed);
