// The fighter importer's own logs (%LOCALAPPDATA%\TTT2Recomp\fighters\logs, written by the launcher's importer), said
// once in the game's log at its start: a player who cannot add fighters then sends ONE file, log.txt. Said: what the
// launcher did and was told (launcher.txt), the reading of the player's games (save.txt), the putting into the game
// (assemble.txt), the set's first line, and each fighter's log by its end: "made", or its last lines and every line
// that speaks of an error. A user's folder name is left out (\Users\*\): logs are posted in bug reports.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace importer_log {
inline std::string Plain(std::string s)
{
    for (const char* key : { "\\Users\\", "/Users/" })
        for (size_t at = 0; (at = s.find(key, at)) != std::string::npos;)
        {
            const size_t from = at + std::strlen(key), to = s.find_first_of("\\/", from);
            if (to == std::string::npos) break;
            s.replace(from, to - from, "*");
            at = from + 1;
        }
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
    return s;
}
inline std::vector<std::string> Lines(const std::filesystem::path& file)
{
    std::vector<std::string> out;
    std::ifstream f(file);
    for (std::string line; std::getline(f, line);) out.push_back(Plain(line));
    return out;
}
inline void Print()
{
    namespace fs = std::filesystem;
    const char* local = std::getenv("LOCALAPPDATA");
    if (!local || !*local) return;
    std::error_code e;
    const fs::path logs = fs::path(local) / "TTT2Recomp" / "fighters" / "logs";
    if (!fs::is_directory(logs, e)) { std::fprintf(stderr, "[importer] no fighters were imported on this PC (no importer logs)\n"); return; }
    const auto tail = [&](const char* name, size_t most) {
        const std::vector<std::string> l = Lines(logs / name);
        if (l.empty()) { std::fprintf(stderr, "[importer] %s: none\n", name); return; }
        if (l.size() > most) std::fprintf(stderr, "[importer] %s: the last %zu of %zu lines\n", name, most, l.size());
        for (size_t i = l.size() > most ? l.size() - most : 0; i < l.size(); ++i) std::fprintf(stderr, "[importer] %s: %s\n", name, l[i].c_str());
    };
    tail("launcher.txt", 120);
    tail("save.txt", 80);
    tail("assemble.txt", 30);
    if (const std::vector<std::string> set = Lines(logs / "set.txt"); !set.empty()) std::fprintf(stderr, "[importer] set.txt: %s\n", set[0].c_str());
    std::vector<fs::path> files;
    for (const fs::directory_entry& d : fs::directory_iterator(logs, e))
    {
        const std::string n = d.path().filename().string();
        if (d.path().extension() == ".txt" && n != "launcher.txt" && n != "save.txt" && n != "assemble.txt" && n != "set.txt") files.push_back(d.path());
    }
    std::sort(files.begin(), files.end());
    std::string made;
    for (const fs::path& file : files)
    {
        const std::vector<std::string> l = Lines(file);
        const std::string name = file.stem().string();
        const bool done = std::find(l.begin(), l.end(), "@done") != l.end();
        std::vector<std::string> bad;
        for (const std::string& line : l)
            if (line.rfind("@error", 0) == 0 || line.find("Traceback") != std::string::npos || line.find("Error") != std::string::npos) bad.push_back(line);
        if (done && bad.empty()) { made += (made.empty() ? "" : ", ") + name; continue; }
        std::fprintf(stderr, "[importer] %s: %s, %zu lines\n", name.c_str(), done ? "made, with errors said" : "NOT finished", l.size());
        for (size_t i = 0; i < bad.size() && i < 12; ++i) std::fprintf(stderr, "[importer] %s: %s\n", name.c_str(), bad[i].c_str());
        if (!done) for (size_t i = l.size() > 8 ? l.size() - 8 : 0; i < l.size(); ++i) std::fprintf(stderr, "[importer] %s: .. %s\n", name.c_str(), l[i].c_str());
    }
    if (!made.empty()) std::fprintf(stderr, "[importer] made without an error: %s\n", made.c_str());
}
}
