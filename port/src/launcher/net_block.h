// Keeps Steam, Tekken 7, Tekken 8 and the importer off the internet while the fighters' moves are read from the running games
// (port/tools/fighters/session.py). Only firewall rules of our own group are made and removed; Make needs administrator rights.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace netblock {
// Every program in Steam's folder (not its games'), in the games' folders and `also`. Empty: blocked, and seen in the active rules.
std::string Make(const std::vector<std::filesystem::path>& folders, const std::vector<std::filesystem::path>& also);
bool Clear();                   // true: none of our rules is left
int Left();                     // how many of our rules there are (no rights needed); -1: not known
bool Runs(const std::vector<std::filesystem::path>& folders);        // a program out of these folders runs
void End(const std::vector<std::filesystem::path>& folders);         // ends them
} // namespace netblock
