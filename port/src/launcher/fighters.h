// Fighters from the player's own Tekken 7 and Tekken 8: starts the importer (tools/fighters, in the folder "fighter importer"
// beside the launcher, with its own Python) and follows what it says. It never runs as administrator but for the last step,
// which changes the game folder (launcher_main.cpp, Worker).
#pragma once
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fighters {
struct Fighter { std::string name, code; std::wstring title, game, why; bool dlc = false, ready = false, made = false, tested = false, version = false; };

std::filesystem::path Importer(const std::filesystem::path& root);                  // its folder
std::filesystem::path Python(const std::filesystem::path& root);
bool There(const std::filesystem::path& root);
std::vector<std::string> Installed(const std::filesystem::path& game);             // the codes of the fighters in the game, in their places
// The game's fighters were put in by an importer that numbered them by their place among the installed ones. Online a fighter
// needs the same number on every PC (its place among all the importer knows): they have to be put in again.
bool OldList(const std::filesystem::path& game);

// Runs one command of the importer to its end and gives each line it says. False: it said an error, which is in `error`.
struct Run
{
    std::vector<std::wstring> args;
    std::function<void(const std::string& kind, const std::string& rest, HANDLE answers)> said;
    bool talks = false;             // it gets answers; it is then asked to stop, never ended (it has Steam and the games to end)
    std::atomic<bool>* stop = nullptr;
};
bool Do(const std::filesystem::path& root, const Run& run, std::string& error);
void Answer(HANDLE to, const char* line);
} // namespace fighters
