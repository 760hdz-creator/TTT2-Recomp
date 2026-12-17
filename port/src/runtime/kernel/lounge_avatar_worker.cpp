// The game's side of lounge_avatar_build.h: one worker thread that builds the fighters this PC has no model of yet.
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
        if (error.empty()) { if (code == "art") progress.art = true; else ++progress.changed; return; }
        std::fprintf(stderr, "[lounge] %s not built: %s\n", code.c_str(), error.c_str());
        if (std::FILE* f = std::fopen(GaveUp(code).c_str(), "wb")) std::fclose(f);
    };
    std::string error;
    const bool ok = Build(GameFilesRoot(), lounge_fighters::Folder(), codes, call, error);
    if (ok) std::fprintf(stderr, "[lounge] fighter models done: %d fighters\n", progress.built.load());
    else std::fprintf(stderr, "[lounge] fighter models stopped: %s\n", error.c_str());
    progress.phase = ok ? Phase::Finished : Phase::Failed;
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
    want("art", "game_art.png");
    const size_t before = codes.size();
    for (const auto& f : lounge_fighters::kFighters) want(f.code, std::string(f.code) + ".glb");
    progress.total = int(codes.size() - before);
    for (const auto& mob : lounge_mobs::kMobs) want(std::string(mob.code) + "_swim", std::string(mob.code) + "_swim.glb");
    if (codes.empty()) return;
    progress.phase = Phase::Scanning;
    std::fprintf(stderr, "[lounge] building %zu models and pictures from the installed game\n", codes.size());
    std::thread(Work, std::move(codes)).detach();
}
} // namespace lounge_avatar_build
#endif
