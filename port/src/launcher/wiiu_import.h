// The Wii U version's Nintendo costumes, from the player's own copy (.wua) into the Xbox 360 game files (forge #20).
// The same work as port/tools/wiiu_costumes/import_wiiu.py, whose output it matches byte for byte
// (port/tools/test_wiiu_import.py).
//
// Only game\update\data100.* change: the first run keeps the originals as data100.*.before-wiiu, every run starts from
// those, and Remove puts them back. wiiu-costumes.txt tells the game which fighters got a suit (extra_costumes.cpp).
#pragma once
#include <filesystem>
#include <functional>
#include <string>

namespace wiiu {
struct Result { bool ok = false; int suits = 0; std::string error; };
// percent 0..100 and what is being done; false stops the import, with nothing changed.
using Progress = std::function<bool(int percent, const std::string& what)>;

bool Installed(const std::filesystem::path& game);       // the game folder: the one with nrfo.bin and update\data100.bin
Result Import(const std::filesystem::path& wua, const std::filesystem::path& game, const Progress& progress);
Result Remove(const std::filesystem::path& game);
} // namespace wiiu
