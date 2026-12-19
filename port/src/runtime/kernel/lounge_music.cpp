// lounge_music.h: the player's file through Windows' MCI (it reads MP3 and loops by itself), on one thread, since MCI
// answers only the thread that opened the file.
#include "lounge_music.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace lounge_music {
namespace {

std::wstring Find()
{
    std::vector<std::filesystem::path> folders;
    wchar_t buffer[MAX_PATH];
    if (const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH); n && n < MAX_PATH)
        folders.push_back(std::filesystem::path(buffer) / L"TTT2Recomp");
    if (const DWORD n = GetModuleFileNameW(nullptr, buffer, MAX_PATH); n && n < MAX_PATH)
        folders.push_back(std::filesystem::path(buffer).parent_path());
    for (const auto& folder : folders)
        for (const wchar_t* ext : { L".mp3", L".wav", L".wma", L".m4a" })
        {
            std::error_code ec;
            const auto file = folder / (std::wstring(L"lounge_music") + ext);
            if (std::filesystem::is_regular_file(file, ec)) return file.wstring();
        }
    return {};
}

const std::wstring& File()
{
    static const std::wstring file = [] {
        std::wstring f = Find();
        if (!f.empty()) std::fprintf(stderr, "[lounge] music: %ls\n", f.c_str());
        return f;
    }();
    return file;
}

std::mutex g_m;
std::condition_variable g_wake;
bool g_want = false, g_started = false;
std::atomic<bool> g_playing{ false };
struct { bool set = false; uint32_t holder = 0, track = 0, a = 0, b = 0; } g_held;

bool Mci(const std::wstring& command)
{
    const MCIERROR e = mciSendStringW(command.c_str(), nullptr, 0, nullptr);
    if (!e) return true;
    wchar_t text[160] = {};
    mciGetErrorStringW(e, text, 160);
    std::fprintf(stderr, "[lounge] music: \"%ls\" failed: %ls\n", command.c_str(), text);
    return false;
}

void Worker()
{
    // TTT2_AUDIO_SILENT=1 (tests): the file is opened and played with its volume at 0
    const char* silent = std::getenv("TTT2_AUDIO_SILENT");
    const int volume = silent && *silent == '1' ? 0 : 700;                 // of 1000
    bool open = false;
    for (;;)
    {
        bool want;
        {
            std::unique_lock l(g_m);
            g_wake.wait(l, [&] { return g_want != open; });
            want = g_want;
        }
        if (want)
        {
            // "mpegvideo" is MCI's DirectShow player: the one type that takes "repeat" and a volume
            open = true;
            if (Mci(L"open \"" + File() + L"\" type mpegvideo alias ttt2lounge"))
            {
                Mci(L"setaudio ttt2lounge volume to " + std::to_wstring(volume));
                if (Mci(L"play ttt2lounge repeat")) { g_playing = true; std::fprintf(stderr, "[lounge] music: playing\n"); }
            }
        }
        else
        {
            open = false;
            if (g_playing.exchange(false)) std::fprintf(stderr, "[lounge] music: stopped\n");
            mciSendStringW(L"close ttt2lounge", nullptr, 0, nullptr);
        }
    }
}

void Set(bool want)
{
    std::lock_guard l(g_m);
    if (want && !g_started) { g_started = true; std::thread(Worker).detach(); }
    g_want = want;
    g_wake.notify_one();
}

} // namespace

bool Wanted() { return !File().empty(); }
void Start() { if (Wanted()) Set(true); }
void Stop() { if (Wanted()) Set(false); }
bool Playing() { std::lock_guard l(g_m); return g_want; }

bool HoldTrack(uint32_t holder, uint32_t track, uint32_t a, uint32_t b, bool fromStage)
{
    std::lock_guard l(g_m);
    if (!fromStage) g_held = { true, holder, track, a, b };
    return g_want;
}

bool Held(uint32_t& holder, uint32_t& track, uint32_t& a, uint32_t& b)
{
    std::lock_guard l(g_m);
    holder = g_held.holder; track = g_held.track; a = g_held.a; b = g_held.b;
    return g_held.set;
}

} // namespace lounge_music
