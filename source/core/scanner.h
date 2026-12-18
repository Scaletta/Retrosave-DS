// Finds save files on the SD card.
#pragma once

#include <string>
#include <vector>

struct LocalSave
{
    std::string key;    // File name, used to match saves across devices
    std::string path;   // Full path on this device
    long long size = 0;
    long long mtime = 0;
};

struct ScanOptions
{
    std::vector<std::string> roots;            // Folders to scan
    std::vector<std::string> extensions{".sav"};
    int max_depth = 4;
    // Folder names that are never entered (case-insensitive).
    std::vector<std::string> skip_dirs{"retrosave", "savesync", "_nds", "System Volume Information"};
};

struct ScanResult
{
    std::vector<LocalSave> saves;
    // Saves with the same file name in two places; only the first is used.
    std::vector<std::string> duplicates;
};

ScanResult scan_saves(const ScanOptions &opts);
