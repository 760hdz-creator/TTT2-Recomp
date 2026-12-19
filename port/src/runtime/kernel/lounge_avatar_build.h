// Builds the Fighting Lounge's fighter models (lounge_fighters.h) from the player's own installed game files: the
// C++ port of port/tools/lounge_re/avatars.py, whose comments hold the measurements behind every rule here. Nothing
// of the game is shipped; the models are written to lounge_fighters::Folder() on the player's PC.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace lounge_avatar_build {
constexpr int Version = 11;                    // of the model files, the same as avatars.py's
// The oldest version of a model that is still right: an older file is built again. 11: Feng's trousers had a wrong skeleton.
inline int OldestGood(const std::string& code) { return code == "fen" ? 11 : 10; }
// Builds the models of `codes` into `folder` from the archives in `game`: a fighter's three letters (<code>.glb), those
// and "_swim" (a pool mob, lounge_mobs.h), those and "_o<n>" (the fighter in outfit n, lounge_fighters.h), "outfits"
// (the names of every fighter's outfits, outfits.txt) or "art" (the pictures of lounge_assets.h UseGameArt). Returns false with `error` when the game
// files cannot be read; a single fighter that fails is reported through `done` and does not stop the rest.
// `wait` is called often and may block (the game pauses the work during a match); returning false stops the build.
// `more` is called when the list is done: it may block, and gives one more entry to build (true) or ends the build
// (false). Reading the game's files is the long part, so what is asked for later is built by the same call.
struct Callbacks {
    std::function<bool()> wait;
    std::function<void(int percent)> scanned;
    std::function<void(const std::string& code, const std::string& error)> done;      // error empty: built
    std::function<bool(std::string& code)> more;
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

// Outfits (lounge_fighters.h WithOutfit) are built one at a time, when one is first worn in the lounge: by the local
// player, or by another player while this PC has no model of it.
enum class OutfitState : int { Ready, Waiting, Failed };   // its file is there; asked for and not built yet; cannot be built
// Asks for the model of `packed` when its file is missing. Cheap to call every frame; the presenter's thread only.
OutfitState Request(uint32_t packed);
// Takes back a Request that the worker has not started on (the player went on to another outfit in the menu).
void Forget(uint32_t packed);
// What was asked for, for the menu's note. Any thread.
struct Asked { uint32_t packed; OutfitState state; };
inline std::mutex askedLock;
inline std::vector<Asked> asked;
inline OutfitState StateOf(uint32_t packed) {
    const std::lock_guard<std::mutex> lock(askedLock);
    for (const Asked& a : asked) if (a.packed == packed) return a.state;
    return OutfitState::Ready;
}
} // namespace lounge_avatar_build
