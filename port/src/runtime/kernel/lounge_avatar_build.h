// Builds the Fighting Lounge's fighter models (lounge_fighters.h) from the player's own installed game files: the
// C++ port of port/tools/lounge_re/avatars.py, whose comments hold the measurements behind every rule here. Nothing
// of the game is shipped; the models are written to lounge_fighters::Folder() on the player's PC.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace lounge_avatar_build {
constexpr int Version = 11;                    // of the model files, the same as avatars.py's
// The oldest version of a model that is still right: an older file is built again. 11: Feng's trousers had a wrong skeleton.
inline int OldestGood(const std::string& code) { return code == "fen" ? 11 : 10; }
// Builds the models of `codes` into `folder` from the archives in `game`: a fighter's three letters (<code>.glb), those
// and "_swim" (a pool mob, lounge_mobs.h), or "art" (the pictures of lounge_assets.h UseGameArt). Returns false with `error` when the game
// files cannot be read; a single fighter that fails is reported through `done` and does not stop the rest.
// `wait` is called often and may block (the game pauses the work during a match); returning false stops the build.
struct Callbacks {
    std::function<bool()> wait;
    std::function<void(int percent)> scanned;
    std::function<void(const std::string& code, const std::string& error)> done;      // error empty: built
};
bool Build(const std::string& game, const std::string& folder, const std::vector<std::string>& codes, const Callbacks& call, std::string& error);

// In the game (lounge_avatar_worker.cpp): starts the work once, when fighters are missing. Cheap to call every frame.
void Start();
enum class Phase : int { Idle, Scanning, Building, Finished, Failed };
struct Progress {
    std::atomic<Phase> phase{Phase::Idle};
    std::atomic<int> percent{0};               // of the scan
    std::atomic<int> built{0}, total{0};       // fighters in this run
    std::atomic<uint32_t> changed{0};          // goes up each time a model file appears
    std::atomic<bool> art{false};              // the game's art was built in this run: the level can be loaded again with it
};
inline Progress progress;
} // namespace lounge_avatar_build
