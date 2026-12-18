// Loads the 32x32 icon from a game's .nds banner, to show next to its save.
#pragma once

#include <string>

#include "gfx.h"

// Looks for the ROM that belongs to a save: "<dir>/<name>.nds" and
// "<dir>/../<name>.nds" (for loaders that keep saves in a "saves" folder).
// Returns an empty string if not found.
std::string find_rom_for_save(const std::string &save_path);

// Reads the banner icon. Returns false if the file isn't a valid ROM.
bool load_rom_icon(const std::string &rom_path, Color out[32 * 32]);

// Reads the game title from the banner (English, first line). Empty if none.
std::string load_rom_title(const std::string &rom_path);

// The banner icon as stored in the ROM: 512 bytes of 4bpp tiles followed by
// the 32-byte BGR555 palette (544 bytes). Empty if the ROM can't be read.
std::string load_rom_icon_raw(const std::string &rom_path);

// The 4-character game code from the ROM header ("CPUE"). Empty if none.
std::string load_rom_game_code(const std::string &rom_path);
