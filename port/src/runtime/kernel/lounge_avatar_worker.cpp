// The game's side of lounge_avatar_build.h: one worker thread that builds the fighters this PC has no model of yet,
// and after them the outfits that are asked for while the lounge is open.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lounge_avatar_build.h"
#include "lounge_fighters.h"
#include "lounge_mobs.h"
#include "lounge_view.h"
#include <windows.h>
#include <objbase.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>
#include <thread>

const char* GameFilesRoot();                                   // kernel_io.cpp

namespace lounge_avatar_build {
namespace {
// Left for a fighter whose files do not make a model, so that each start of the game does not search for it again.
std::string GaveUp(const std::string& code) { return lounge_fighters::Folder() + "/" + code + ".v" + std::to_string(Version) + ".none"; }
bool Exists(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    return f && std::fclose(f) == 0;
}
// The version a model file says it has (the last thing in its JSON), 0 without one.
int VersionOf(const std::string& path) {
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return 0;
    uint32_t head[5] = {};
    std::string js;
    if (std::fread(head, 4, 5, f) == 5 && head[0] == 0x46546C67 && head[3] < (16u << 20)) {
        js.resize(head[3]);
        js.resize(std::fread(js.data(), 1, js.size(), f));
    }
    std::fclose(f);
    const size_t at = js.rfind("\"version\":");
    return at == std::string::npos ? 0 : std::atoi(js.c_str() + at + 10);
}
// The outfits asked for (lounge_avatar_build.h `asked`, under its lock): the one being built, whether the worker runs,
// and whether it found the game's files unreadable (then no outfit is tried again in this run).
uint32_t g_working = 0;
bool g_running = false, g_broken = false;
constexpr int kIdleMs = 5 * 60 * 1000;                         // with nothing asked for this long, the worker lets go of the game's files
void Work(const std::vector<std::string>& codes) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Callbacks call;
    // only while the lounge is open: never beside a match
    call.wait = [] {
        while (!lounge_view::state::pageUp.load()) std::this_thread::sleep_for(std::chrono::milliseconds(200));
        return true;
    };
    call.scanned = [](int percent) {
        progress.percent = percent;
        if (percent >= 100) progress.phase = Phase::Building;
    };
    call.done = [](const std::string& code, const std::string& error) {
        if (code.size() == 3 && code != "art") ++progress.built;
        if (g_working) {                                       // an outfit: only this thread sets it
            const std::lock_guard<std::mutex> lock(askedLock);
            for (Asked& a : asked) if (a.packed == g_working) a.state = error.empty() ? OutfitState::Ready : OutfitState::Failed;
            g_working = 0;
        }
        if (error.empty()) { if (code == "art") progress.art = true; else ++progress.changed; return; }
        std::fprintf(stderr, "[lounge] %s not built: %s\n", code.c_str(), error.c_str());
        if (std::FILE* f = std::fopen(GaveUp(code).c_str(), "wb")) std::fclose(f);
    };
    // The list is done: the outfits asked for, the newest first (the one the player looks at now), one at a time.
    bool first = !codes.empty();
    call.more = [&first](std::string& code) {
        if (first) std::fprintf(stderr, "[lounge] fighter models done: %d fighters\n", progress.built.load());
        first = false;
        progress.phase = Phase::Finished;
        for (int idle = 0;; idle += 100) {
            {
                const std::lock_guard<std::mutex> lock(askedLock);
                for (size_t i = asked.size(); i-- > 0;) {
                    if (asked[i].state != OutfitState::Waiting) continue;
                    char model[8];
                    lounge_fighters::ModelOf(asked[i].packed, model);
                    g_working = asked[i].packed;
                    code = model;
                    return true;
                }
                if (idle >= kIdleMs) { g_running = false; return false; }      // a later Request starts the worker again
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    };
    std::string error;
    const bool ok = Build(GameFilesRoot(), lounge_fighters::Folder(), codes, call, error);
    if (!ok) {
        std::fprintf(stderr, "[lounge] fighter models stopped: %s\n", error.c_str());
        const std::lock_guard<std::mutex> lock(askedLock);
        for (Asked& a : asked) if (a.state == OutfitState::Waiting) a.state = OutfitState::Failed;
        g_working = 0;
        g_running = false; g_broken = true;
        progress.phase = Phase::Failed;
    }
    if (SUCCEEDED(com)) CoUninitialize();
}
} // namespace

void Start() {
    static bool started = false;                               // the presenter's thread only
    if (started) return;
    started = true;
    std::vector<std::string> codes;
    auto want = [&](const std::string& code, const std::string& file) {
        const std::string path = lounge_fighters::Folder() + "/" + file;
        const bool good = code == "art" ? Exists(path) : VersionOf(path) >= OldestGood(code);
        if (!good && !Exists(GaveUp(code))) codes.push_back(code);
    };
    // the names of the outfits first: reading them is quick, and the menu shows them
    if (lounge_fighters::OutfitNames names; !lounge_fighters::ReadOutfits(names) && !Exists(GaveUp("outfits"))) codes.push_back("outfits");
    want("art", "game_art.png");
    const size_t before = codes.size();
    for (const auto& f : lounge_fighters::kFighters) want(f.code, std::string(f.code) + ".glb");
    progress.total = int(codes.size() - before);
    for (const auto& mob : lounge_mobs::kMobs) want(std::string(mob.code) + "_swim", std::string(mob.code) + "_swim.glb");
    if (codes.empty()) return;
    progress.phase = Phase::Scanning;
    std::fprintf(stderr, "[lounge] building %zu models and pictures from the installed game\n", codes.size());
    { const std::lock_guard<std::mutex> lock(askedLock); g_running = true; }
    std::thread(Work, std::move(codes)).detach();
}

OutfitState Request(uint32_t packed) {
    if (!lounge_fighters::OutfitOf(packed)) return OutfitState::Ready;
    {
        const std::lock_guard<std::mutex> lock(askedLock);
        for (const Asked& a : asked) if (a.packed == packed) return a.state;       // looked at before: its file is not read again
    }
    char model[8], code[4];
    lounge_fighters::ModelOf(packed, model);
    lounge_fighters::Unpack(packed, code);
    // an outfit the fighter does not have (another player's game can send any number) is not looked for in the game's files
    static lounge_fighters::OutfitNames names;
    if (!names.loaded) lounge_fighters::ReadOutfits(names);
    OutfitState state = OutfitState::Waiting;
    if (names.loaded && lounge_fighters::OutfitOf(packed) > names.Count(lounge_fighters::EntryOf(packed))) state = OutfitState::Failed;
    else if (VersionOf(lounge_fighters::Path(packed)) >= OldestGood(code)) state = OutfitState::Ready;
    else if (Exists(GaveUp(model))) state = OutfitState::Failed;
    const std::lock_guard<std::mutex> lock(askedLock);
    if (state == OutfitState::Waiting && g_broken) state = OutfitState::Failed;
    asked.push_back({packed, state});
    if (state == OutfitState::Waiting && !g_running) {         // every fighter was built in an earlier run: the files are read again for this
        g_running = true;
        progress.percent = 0;
        progress.phase = Phase::Scanning;
        std::fprintf(stderr, "[lounge] reading the installed game to build outfit %s\n", model);
        std::thread(Work, std::vector<std::string>{}).detach();
    }
    return state;
}

void Forget(uint32_t packed) {
    const std::lock_guard<std::mutex> lock(askedLock);
    std::erase_if(asked, [packed](const Asked& a) { return a.packed == packed && a.state == OutfitState::Waiting && a.packed != g_working; });
}
} // namespace lounge_avatar_build
#endif
