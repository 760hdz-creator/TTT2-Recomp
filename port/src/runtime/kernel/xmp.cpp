// XMP (XAM app 0xFA, the music player / custom soundtracks), docs/tekken_tunes_plan.md. The XDK
// wrappers (ppc_recomp.168.cpp, 0x82851D28-0x82852A48) build a parameter block on their stack and
// send XMsgStartIORequest(Ex) or XMsgInProcessCall with r3 = 250.
//  - TEKKEN TUNES custom music: with [Tunes] Enabled=1 (settings.ini) and the music folder present,
//    XMPGetMediaSources (0x7002B) reports one ready source, "TTT2R-MUSIC". Its songs are the .mp3
//    .ogg .flac .wav files under the folder (recursive, sorted by relative path, first 1000). The
//    game saves a song as the 572-byte identity this file builds (relative path + hash), resolves it
//    in a fight (0x7006F), puts it in a one-song title playlist and plays it (xmp_player.cpp).
//  - Otherwise (today's answer): no sources, so TEKKEN TUNES never gets further. Asking it on the way
//    in and failing left the screen black ~27 s (the user's run, 2026-10-15).
//  - 0x7001A answers E_FAIL as before and 0x7001B (XMPGetPlaybackController) keeps 0xFFFFFFFF.
//  - Env TTT2_TUNES_STUB=1 replaces the folder with three silent songs ("Stub A/B/C", group "Stub",
//    30 s of silence each), for traffic tests without files.
//  - Events (scan, resolve, playlist, play, stop, volume, status changes) are logged; [Tunes] Trace=1
//    or env TTT2_XMP_TRACE=1 adds the raw parameter block of every app-0xFA message.
#define NOMINMAX
#include "kernel_shared.h"
#include "kernel_content.h"
#include "xmp.h"
#include "xmp_player.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr uint32_t S_OK_ = 0, E_FAIL_ = 0x80004005u, E_INVALIDARG_ = 0x80070057u;
constexpr uint32_t ERROR_NO_MORE_FILES_ = 18;
constexpr uint32_t HR_NOT_FOUND = 0x800710D8u;      // 4312: the fight player finishes the custom track (121.cpp:12716-12720)

// ---- logging: the first N lines of each kind; once spent a check is one relaxed load -----------
constexpr uint32_t kTraceBudget = 2000;   // raw io / inp lines, per message id
constexpr uint32_t kEventBudget = 1000;   // event lines, per kind
std::atomic<uint32_t> g_ioBudget[256], g_inpBudget[256];     // by msg & 0xFF (all ids are 0x000700xx)
std::atomic<uint32_t> g_enumCreateBudget, g_enumInitBudget, g_enumReadBudget, g_scanBudget, g_resolveBudget,
    g_playlistBudget, g_playBudget, g_volumeBudget, g_statusBudget;

bool Take(std::atomic<uint32_t>& n, uint32_t budget = kEventBudget)
{
    return n.load(std::memory_order_relaxed) < budget && n.fetch_add(1, std::memory_order_relaxed) < budget;
}

// Parameter-block dwords for the log; a bad pointer reads as zeros.
void ReadBlock(uint8_t* base, uint32_t block, uint32_t* out, uint32_t n)
{
    const bool ok = XamGuestRange(block, uint64_t(n) * 4);
    for (uint32_t i = 0; i < n; ++i) out[i] = ok ? GRead32(base, block + i * 4) : 0;
}

uint32_t Arg(uint8_t* base, uint32_t block, uint32_t offset, uint32_t length)
{
    return offset + 4 <= length ? GRead32(base, block + offset) : 0;
}

std::string Utf8(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// ---- settings: [Tunes] in settings.ini, read once ------------------------------------------------
struct Settings
{
    bool enabled = true;
    std::wstring folder;        // environment variables expanded; default %LOCALAPPDATA%\TTT2Recomp\music
    float gain = 1.0f;
    bool trace = false;
};

std::wstring AppDir()
{
    wchar_t dir[MAX_PATH];
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", dir, MAX_PATH);
    return ((n && n < MAX_PATH) ? std::wstring(dir) : std::wstring(L".")) + L"\\TTT2Recomp";
}

std::wstring IniPath()
{
    if (const wchar_t* e = _wgetenv(L"TTT2_SETTINGS_INI"); e && *e) return e;
    const std::wstring dir = AppDir();
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\settings.ini";
}

const Settings& Config()
{
    static const Settings settings = [] {
        Settings s;
        const std::wstring ini = IniPath();
        wchar_t value[1024] = {};
        // Each absent key is written out with its default, so the switches are easy to find; a key
        // the user set stays as it is. "\x1" marks "absent" (an empty value is a valid Folder=).
        auto read = [&](const wchar_t* key, const wchar_t* fallback) {
            GetPrivateProfileStringW(L"Tunes", key, L"\x1", value, 1024, ini.c_str());
            if (value[0] == 1 && !value[1])
            {
                WritePrivateProfileStringW(L"Tunes", key, fallback, ini.c_str());
                wcscpy_s(value, fallback);
            }
        };
        read(L"Enabled", L"1");
        s.enabled = std::wcstol(value, nullptr, 10) != 0;
        read(L"Folder", L"");
        std::wstring folder = value;
        if (folder.empty()) folder = AppDir() + L"\\music";
        wchar_t expanded[1024] = {};
        const DWORD n = ExpandEnvironmentStringsW(folder.c_str(), expanded, 1024);
        if (n && n <= 1024) folder = expanded;
        while (folder.size() > 3 && (folder.back() == L'\\' || folder.back() == L'/')) folder.pop_back();
        s.folder = folder;
        read(L"Gain", L"1.0");
        wchar_t* end = nullptr;
        const double gain = std::wcstod(value, &end);
        s.gain = end != value && !std::isnan(gain) ? float(std::clamp(gain, 0.0, 4.0)) : 1.0f;   // unparsable: 1.0, not mute
        read(L"Trace", L"0");
        s.trace = std::wcstol(value, nullptr, 10) != 0;
        if (const char* e = std::getenv("TTT2_XMP_TRACE"); e && std::strcmp(e, "1") == 0) s.trace = true;
        xmp_player::SetVolume(s.gain);                       // until the game's first 0x7000C
        std::fprintf(stderr, "[xmp] tunes: enabled=%d folder=\"%s\" gain=%.2f trace=%d\n", s.enabled ? 1 : 0,
                     Utf8(s.folder).c_str(), s.gain, s.trace ? 1 : 0);
        return s;
    }();
    return settings;
}

bool StubOn()
{
    static const bool on = [] {
        const char* v = std::getenv("TTT2_TUNES_STUB");
        const bool b = v && std::strcmp(v, "1") == 0;
        if (b) std::fprintf(stderr, "[xmp] stub media source on (three silent songs)\n");
        return b;
    }();
    return on;
}

// The source is reported only when it is enabled and its folder exists (checked at each ask, so a
// folder made while the game runs counts).
bool SourceOn()
{
    if (StubOn()) return true;
    if (!Config().enabled) return false;
    std::error_code ec;
    return fs::is_directory(Config().folder, ec);
}

// ---- song records ------------------------------------------------------------------------------
// Song record (984 bytes) as the menu reads it (plan section 1): +0..571 the identity the game saves
// and sends back to 0x7006F (host-owned), +572 title and +732 group (UTF-16BE, NUL-terminated, 80
// wchar each), +892..983 never read by the menu. The identity (plan section 3), stable across runs:
//   +0   40 bytes  source id "TTT2R-MUSIC", zero padded (also the magic)
//   +40  u32       version 1
//   +44  u64       FNV-1a 64 over the lower-cased relative path, each UTF-16 unit high byte first
//   +52  520 bytes relative path ('/' separators), UTF-16BE, up to 259 wchar + NUL (ends at 572)
// Big-endian like the guest. The game copies the identity from an unaligned address (player+9), so
// it is read byte by byte.
constexpr uint32_t kRecord = 984, kIdentity = 572, kTitle = 572, kGroup = 732, kArtist = 892;
constexpr uint32_t kPath = 52, kPathChars = 259, kNameChars = 80, kMaxSongs = 1000;
constexpr char kSourceId[] = "TTT2R-MUSIC";
constexpr uint32_t kVersion = 1;

struct Song
{
    std::wstring rel;       // relative path, '/' separators
    uint64_t hash = 0;
};

std::wstring Lower(std::wstring s)
{
    if (!s.empty()) CharLowerBuffW(s.data(), DWORD(s.size()));
    return s;
}

uint64_t PathHash(const std::wstring& rel)
{
    uint64_t hash = 0xCBF29CE484222325ull;
    for (wchar_t c : Lower(rel))
    {
        hash = (hash ^ uint8_t(uint16_t(c) >> 8)) * 0x100000001B3ull;
        hash = (hash ^ uint8_t(c)) * 0x100000001B3ull;
    }
    return hash;
}

void PutU32(uint8_t* p, uint32_t v) { p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v); }
uint32_t GetU32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

// UTF-16BE, NUL-terminated, at most capacity - 1 units.
void PutWide(uint8_t* p, uint32_t capacity, const std::wstring& s)
{
    for (uint32_t i = 0; i + 1 < capacity && i < s.size(); ++i) { p[2 * i] = uint8_t(uint16_t(s[i]) >> 8); p[2 * i + 1] = uint8_t(s[i]); }
}

std::wstring Title(const std::wstring& rel)
{
    const size_t slash = rel.find_last_of(L'/');
    std::wstring name = slash == std::wstring::npos ? rel : rel.substr(slash + 1);
    const size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos && dot > 0) name.resize(dot);
    return name;
}

// The group the menu lists songs under: the folder relative to the root, "(root)" at the top.
std::wstring Group(const std::wstring& rel)
{
    const size_t slash = rel.find_last_of(L'/');
    return slash == std::wstring::npos ? L"(root)" : rel.substr(0, slash);
}

std::array<uint8_t, kRecord> MakeRecord(const Song& song)
{
    std::array<uint8_t, kRecord> r{};
    std::memcpy(r.data(), kSourceId, sizeof(kSourceId));
    PutU32(r.data() + 40, kVersion);
    PutU32(r.data() + 44, uint32_t(song.hash >> 32));
    PutU32(r.data() + 48, uint32_t(song.hash));
    PutWide(r.data() + kPath, kPathChars + 1, song.rel);
    PutWide(r.data() + kTitle, kNameChars, Title(song.rel));
    PutWide(r.data() + kGroup, kNameChars, Group(song.rel));
    PutWide(r.data() + kArtist, (kRecord - kArtist) / 2, L"");     // artist: none (tags not read)
    return r;
}

// The song an identity names, from its bytes; false when it is not one of ours.
bool ParseIdentity(const uint8_t* id, Song& song)
{
    uint8_t magic[40] = {};
    std::memcpy(magic, kSourceId, sizeof(kSourceId));
    if (std::memcmp(id, magic, 40) || GetU32(id + 40) != kVersion) return false;
    song.hash = uint64_t(GetU32(id + 44)) << 32 | GetU32(id + 48);
    song.rel.clear();
    for (uint32_t i = 0; i < kPathChars; ++i)
    {
        const wchar_t c = wchar_t(uint16_t(id[kPath + 2 * i]) << 8 | id[kPath + 2 * i + 1]);
        if (!c) break;
        song.rel.push_back(c);
    }
    return true;
}

// A relative path from a save must stay inside the folder: no drive, no root, no "..", no controls.
bool SafeRelative(const std::wstring& rel)
{
    if (rel.empty() || rel[0] == L'/' || rel[0] == L'\\' || rel.find(L':') != std::wstring::npos) return false;
    for (wchar_t c : rel) if (c < 0x20) return false;
    size_t start = 0;
    for (;;)
    {
        const size_t end = rel.find_first_of(L"/\\", start);
        if (rel.compare(start, end == std::wstring::npos ? std::wstring::npos : end - start, L"..") == 0) return false;
        if (end == std::wstring::npos) return true;
        start = end + 1;
    }
}

bool Supported(const fs::path& p)
{
    const std::wstring ext = Lower(p.extension().wstring());
    return ext == L".mp3" || ext == L".ogg" || ext == L".flac" || ext == L".wav";
}

// ---- library -----------------------------------------------------------------------------------
std::mutex g_m;
std::vector<Song> g_library;           // sorted by relative path, at most kMaxSongs
bool g_scanned = false;
const wchar_t* const kStubSongs[] = { L"Stub/Stub A", L"Stub/Stub B", L"Stub/Stub C" };

// Rescans the folder (or builds the stub songs). Called with g_m held.
void Scan()
{
    g_library.clear();
    g_scanned = true;
    if (StubOn())
    {
        for (const wchar_t* rel : kStubSongs) g_library.push_back({ rel, PathHash(rel) });
        return;
    }
    const fs::path root = Config().folder;
    std::error_code ec;
    uint32_t tooLong = 0;
    // The walk stops after kWalkLimit directory entries (files and folders of any kind), so a huge
    // folder or a network share cannot stall the menu for long; the first 1000 music files by path
    // are taken from what was found.
    constexpr size_t kWalkLimit = 20000;
    size_t visited = 0;
    bool walkCut = false;
    std::vector<std::pair<std::wstring, Song>> found;      // lower-cased path (the sort key), song
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         !ec && it != end; it.increment(ec))
    {
        if (++visited > kWalkLimit) { walkCut = true; break; }
        std::error_code fileEc;
        if (!it->is_regular_file(fileEc) || !Supported(it->path())) continue;
        const std::wstring rel = it->path().lexically_relative(root).generic_wstring();
        // The identity holds 259 wchar, and the decoders open plain paths (no \\?\ prefix): MAX_PATH.
        if (rel.empty() || rel.size() > kPathChars || it->path().native().size() >= MAX_PATH) { ++tooLong; continue; }
        found.push_back({ Lower(rel), Song{ rel, PathHash(rel) } });
    }
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first < b.first : a.second.rel < b.second.rel;
    });
    for (size_t i = 0; i < found.size() && i < kMaxSongs; ++i) g_library.push_back(std::move(found[i].second));
    if (Take(g_scanBudget))
        std::fprintf(stderr, "[xmp] library: %zu songs in \"%s\" (%zu over the %u cap left out, %u paths too long)%s%s\n",
                     g_library.size(), Utf8(root.wstring()).c_str(), found.size() - g_library.size(), kMaxSongs, tooLong,
                     walkCut ? " (walk stopped at 20000 entries)" : "", ec ? " (scan stopped on an error)" : "");
}

fs::path FullPath(const Song& song) { return fs::path(Config().folder) / fs::path(song.rel).make_preferred(); }

bool IsStubSong(const Song& song)
{
    if (!StubOn()) return false;
    for (const wchar_t* rel : kStubSongs) if (song.rel == rel) return true;
    return false;
}

// The song an identity names, if its file is there. By relative path first; then, when the menu has
// scanned the folder this run, by hash (no scan here: this runs at the start of a fight).
bool Find(Song& song)
{
    if (StubOn()) return IsStubSong(song);
    if (!Config().enabled) return false;
    std::error_code ec;
    if (SafeRelative(song.rel) && Supported(song.rel) && fs::is_regular_file(FullPath(song), ec))
    {
        song.hash = PathHash(song.rel);
        return true;
    }
    std::lock_guard l(g_m);
    for (const Song& s : g_library)
        if (s.hash == song.hash && fs::is_regular_file(FullPath(s), ec)) { song = s; return true; }
    return false;
}

// ---- 0x7002B -----------------------------------------------------------------------------------
// XMPGetMediaSources {+0 client, +4 connected-only, +8 MSAL_MEDIASOURCEINFO* (0xB4 each), +0xC max,
// +0x10 DWORD* returned}, from sub_82852030 (168.cpp:342-388). The wrapper keeps a record only with
// type 0..4, (flags & 0x2) && !(flags & 0x200) and state 5 (168.cpp:398-560); a type-1 record whose
// state is not 5 makes it Sleep(1000) and ask again, up to 10 times (168.cpp:404-471).
uint32_t GetMediaSources(uint8_t* base, uint32_t buffer)
{
    const uint32_t sources = GRead32(base, buffer + 8), max = GRead32(base, buffer + 12), returned = GRead32(base, buffer + 16);
    if (!returned) return E_INVALIDARG_;
    if (SourceOn())
    {
        if (!sources) { GWrite32(base, returned, 1); return S_OK_; }
        if (max < 1) return 0x80070008u;
        if (!XamGuestRange(sources, 0xB4)) return E_INVALIDARG_;
        {
            // TEKKEN TUNES asks once per entry: the folder is scanned again here.
            std::lock_guard l(g_m);
            Scan();
        }
        std::memset(base + sources, 0, 0xB4);
        std::memcpy(base + sources, kSourceId, sizeof(kSourceId));       // +0x00: id (40 bytes)
        GWrite32(base, sources + 0x28, 0);                                // type 0: TEKKEN TUNES uses the last type-0 source (111.cpp:2750-2764)
        GWrite32(base, sources + 0x2C, 0x2);                              // flags: 0x2 set, 0x200 clear
        GWrite32(base, sources + 0x30, 5);                                // state 5 = ready
        // The name field is not known (not seen in the reads checked: the filter in sub_82852030 and
        // 111.cpp:2362-2380 / 2750-2764 read only +0x00..+0x30): a guess at
        // +0x34, UTF-16BE, up to 64 wchar (the record ends at 0xB4).
        PutWide(base + sources + 0x34, 64, L"Custom music");
        GWrite32(base, returned, 1);
        return S_OK_;
    }
    // A null array asks for the count (10 slots); the answer is 0 sources.
    constexpr uint32_t kSlots = 10;
    if (!sources) { GWrite32(base, returned, kSlots); return 0; }
    if (max < kSlots) return 0x80070008u;                     // E_OUTOFMEMORY-style: buffer too small
    for (uint32_t i = 0; i < kSlots; ++i)
    {
        std::memset(base + sources + i * 0xB4, 0, 0x28);
        GWrite32(base, sources + i * 0xB4, i);
    }
    GWrite32(base, returned, 0);
    return 0;
}

// ---- 0x7006F -----------------------------------------------------------------------------------
// {+0 0, +4 identity (572 bytes, unaligned: player+9), +8 out 984-byte record}, from sub_82852228
// (168.cpp:641-690). In a fight it resolves the identity the save slot holds; 0x800710D8 (4312) when
// the song is gone makes the player finish the custom track cleanly.
uint32_t Resolve(uint8_t* base, uint32_t buffer, uint32_t length)
{
    const uint32_t id = Arg(base, buffer, 4, length), out = Arg(base, buffer, 8, length);
    if (!XamGuestRange(id, kIdentity, 1)) return E_INVALIDARG_;
    uint8_t identity[kIdentity];
    for (uint32_t i = 0; i < kIdentity; ++i) identity[i] = GRead8(base, id + i);
    static std::atomic<bool> dumped{false};
    if (!dumped.exchange(true))
    {
        // The save slot (options+1604+slot*592, +8 = these bytes, 92.cpp:559-579) as the game sends it back.
        char hex[3 * 64 + 1] = {};
        for (int i = 0; i < 64; ++i) std::snprintf(hex + 3 * i, 4, "%02X ", identity[i]);
        std::fprintf(stderr, "[xmp] save slot identity at %08X (first 64 bytes): %s\n", id, hex);
    }
    Song song;
    const bool ours = ParseIdentity(identity, song);
    const bool there = ours && Find(song);
    // A listed file that does not decode (Opus in .ogg, AAC in .mp3, damaged) takes the same 4312
    // path as a missing one, instead of failing at Play.
    const bool found = there && (IsStubSong(song) || xmp_player::CanDecode(FullPath(song).wstring()));
    if (Take(g_resolveBudget))
        std::fprintf(stderr, "[xmp] resolve id hash=%016llX path=\"%s\" -> %s\n", (unsigned long long)song.hash,
                     Utf8(song.rel).c_str(), found ? "found" : there ? "does not decode (4312)" : ours ? "not found (4312)" : "not ours (4312)");
    if (!found) return HR_NOT_FOUND;
    if (!XamGuestRange(out, kRecord, 1)) return E_INVALIDARG_;
    const auto record = MakeRecord(song);
    std::memcpy(base + out, record.data(), kRecord);
    return S_OK_;
}

// ---- playlist and transport ------------------------------------------------------------------
// One title playlist at a time: the fight player creates one per song and never deletes it on
// success (plan section 2), so a new one drops the older one. Its handle is the storage pointer the
// game allocated (sub_82852530 XMemFree's the handle).
uint32_t g_playlist = 0;
std::vector<Song> g_playlistSongs;     // an unresolvable record is kept with an empty path
uint32_t g_playing = 0;                // the playlist Play started last; 0 after Stop
float g_volume = -1.0f;                // the last 0x7000C value (-1 = none yet, so the first one is logged)

// Blocks (plan section 1 table, 168.cpp):
//  0x7002E {+0 client, +4 count, +8 DWORD* size}              sub_82852380 1st (839-914)
//  0x7000D {+4 storage, +8 size, +0x10 count, +0x20 HXMPPLAYLIST*} sub_82852380 2nd (1000-1030)
//  0x70011 {+4 playlist, +8 records (984 each), +0x10 count}    sub_828526C0 (1334-1410)
//  0x70013 {+0 client, +4 playlist}, then XMemFree(playlist)  sub_82852530 (1096-1196)
//  0x70002 {+0 2, +4 playlist, +8 song}                        sub_828522D8 (742-787)
//  0x70004 {+0 2, +4 0}                                        sub_82852620 (1237-1276)
//  0x7000C {+0 2, +4 float}                                    sub_82852828 (1558-1592)
uint32_t Transport(uint8_t* base, uint32_t msg, uint32_t buffer, uint32_t length, bool& handled)
{
    handled = true;
    switch (msg)
    {
    case 0x0007002E:
    {
        // Title playlist buffer size: must not be 0, or the wrapper's XMemAlloc fails.
        const uint32_t count = Arg(base, buffer, 4, length), size = Arg(base, buffer, 8, length);
        if (!XamGuestRange(size, 4)) return E_INVALIDARG_;
        GWrite32(base, size, 16 + 16 * (std::min)(count, kMaxSongs));
        return S_OK_;
    }
    case 0x0007000D:
    {
        const uint32_t storage = Arg(base, buffer, 4, length), size = Arg(base, buffer, 8, length);
        const uint32_t count = Arg(base, buffer, 0x10, length), out = Arg(base, buffer, 0x20, length);
        if (Take(g_playlistBudget))
            std::fprintf(stderr, "[xmp] playlist create storage=%08X size=%u count=%u\n", storage, size, count);
        if (!storage || !XamGuestRange(out, 4)) return E_INVALIDARG_;
        std::lock_guard l(g_m);
        g_playlist = storage;
        g_playlistSongs.clear();
        if (g_playing == storage) g_playing = 0;   // reused storage: the next Play starts the new song
        GWrite32(base, out, storage);
        return S_OK_;
    }
    case 0x00070011:
    {
        const uint32_t playlist = Arg(base, buffer, 4, length), records = Arg(base, buffer, 8, length);
        const uint32_t count = Arg(base, buffer, 0x10, length);
        if (count > kMaxSongs || !XamGuestRange(records, uint64_t(count) * kRecord, 1)) return E_INVALIDARG_;
        {
            std::lock_guard l(g_m);
            if (playlist != g_playlist) return E_INVALIDARG_;
        }
        std::vector<Song> songs;
        for (uint32_t i = 0; i < count; ++i)
        {
            Song song;
            if (!ParseIdentity(base + records + i * kRecord, song) || !Find(song)) song = {};
            songs.push_back(song);
        }
        std::lock_guard l(g_m);
        if (playlist != g_playlist) return E_INVALIDARG_;
        g_playlistSongs.insert(g_playlistSongs.end(), songs.begin(), songs.end());
        if (Take(g_playlistBudget))
            std::fprintf(stderr, "[xmp] playlist %08X add %u records (first: \"%s\")\n", playlist, count,
                         songs.empty() ? "" : Utf8(songs[0].rel).c_str());
        return S_OK_;
    }
    case 0x00070013:
    {
        const uint32_t playlist = Arg(base, buffer, 4, length);
        bool stop = false;
        {
            std::lock_guard l(g_m);
            if (Take(g_playlistBudget))
                std::fprintf(stderr, "[xmp] playlist delete %08X%s\n", playlist, playlist == g_playlist ? "" : " (not the current one)");
            if (playlist == g_playlist) { g_playlist = 0; g_playlistSongs.clear(); }
            if (playlist == g_playing) { g_playing = 0; stop = true; }
        }
        if (stop) xmp_player::Stop();
        return S_OK_;
    }
    case 0x00070002:
    {
        // A Play of the playlist that is playing does nothing: a re-simulated frame may send it again
        // (plan section 5). At the end of a song the status is 0 and the game sends Play again: the
        // song starts over.
        const uint32_t playlist = Arg(base, buffer, 4, length), songIndex = Arg(base, buffer, 8, length);
        Song song;
        {
            std::lock_guard l(g_m);
            if (playlist == g_playing && xmp_player::Status() == 1) return S_OK_;
            if (playlist != g_playlist || g_playlistSongs.empty())
            {
                if (Take(g_playBudget)) std::fprintf(stderr, "[xmp] play playlist=%08X: unknown or empty\n", playlist);
                return E_FAIL_;
            }
            song = g_playlistSongs[songIndex < g_playlistSongs.size() ? songIndex : 0];
        }
        const bool ok = !song.rel.empty() && xmp_player::Play(IsStubSong(song) ? std::wstring() : FullPath(song).wstring());
        if (Take(g_playBudget))
            std::fprintf(stderr, "[xmp] play playlist=%08X song=%u \"%s\" -> %s\n", playlist, songIndex,
                         Utf8(song.rel).c_str(), ok ? "playing" : "failed");
        if (!ok) return E_FAIL_;
        std::lock_guard l(g_m);
        g_playing = playlist;
        return S_OK_;
    }
    case 0x00070004:
    {
        bool was;
        {
            std::lock_guard l(g_m);
            was = g_playing != 0;
            g_playing = 0;
        }
        xmp_player::Stop();
        if (Take(g_playBudget)) std::fprintf(stderr, "[xmp] stop%s\n", was ? "" : " (nothing playing)");
        return S_OK_;
    }
    case 0x0007000C:
    {
        // The fight player sends the BGM option x slot factor x a constant (121.cpp:12860-12888).
        const uint32_t bits = Arg(base, buffer, 4, length);
        float volume;
        std::memcpy(&volume, &bits, 4);
        const float clamped = volume >= 0.0f ? (std::min)(volume, 1.0f) : 0.0f;    // NaN -> 0
        xmp_player::SetVolume(clamped * Config().gain);
        bool changed;
        {
            std::lock_guard l(g_m);
            changed = volume != g_volume;
            g_volume = volume;
        }
        if (changed && Take(g_volumeBudget))
            std::fprintf(stderr, "[xmp] volume %f (msg 0x7000C) -> voice %f\n", volume, clamped * Config().gain);
        return S_OK_;
    }
    default:
        handled = false;
        return E_FAIL_;
    }
}

std::map<uint32_t, uint32_t> g_enumOfPriv;   // enumerator private block -> handle (for the init log)
std::atomic<uint32_t> g_lastStatus{0xFFFFFFFFu};

} // namespace

uint32_t XmpStartIO(uint8_t* base, uint32_t msg, uint32_t overlapped, uint32_t buffer, uint32_t length, uint32_t lr)
{
    StubOn();                                                // its "stub on" line at the first app-0xFA message
    const bool log = Config().trace && Take(g_ioBudget[msg & 0xFF], kTraceBudget);
    uint32_t blk[9] = {};
    if (log) ReadBlock(base, buffer, blk, 9);
    const uint32_t valid = XamGuestRange(buffer, length, 1) ? length : 0;   // a bad block reads as zeros below
    bool handled = false;
    uint32_t hr = E_FAIL_;
    if (msg == 0x0007002B)
    {
        if (buffer && valid >= 20) { handled = true; hr = GetMediaSources(base, buffer); }
    }
    else if (msg == 0x0007006F)
    {
        handled = true;
        hr = Resolve(base, buffer, valid);
    }
    else
        hr = Transport(base, msg, buffer, valid, handled);
    if (!handled) hr = E_FAIL_;                              // as XLiveDispatch answers app 0xFA (0x7001A too)
    if (log)
        std::fprintf(stderr, "[xmp] io  msg=%08X len=%u ov=%08X lr=%08X blk=%08X %08X %08X %08X %08X %08X %08X %08X %08X -> hr=%08X\n",
                     msg, length, overlapped, lr, blk[0], blk[1], blk[2], blk[3], blk[4], blk[5], blk[6], blk[7], blk[8], hr);
    return hr;
}

uint32_t XmpInProcess(uint8_t* base, uint32_t msg, uint32_t param, uint32_t lr)
{
    StubOn();
    const bool log = Config().trace && Take(g_inpBudget[msg & 0xFF], kTraceBudget);
    uint32_t blk[7] = {};
    if (log) ReadBlock(base, param, blk, 7);
    const bool block = XamGuestRange(param, 28);
    uint32_t hr = 0;
    switch (msg)
    {
    case 0x00070014:
        // Song enumerator init, sub_82851EB0 (168.cpp:118-287): {+0 client 2, +4 source id (40 bytes),
        // +8 second id, +0xC 0, +0x10 0, +0x14 flags, +0x18 priv+24}. Answered 0; XmpEnumerate
        // serves the one source.
        if (block && Take(g_enumInitBudget))
        {
            const uint32_t priv24 = GRead32(base, param + 0x18);
            uint32_t handle = 0;
            {
                std::lock_guard l(g_m);
                const auto it = g_enumOfPriv.find(priv24 - 24);
                if (it != g_enumOfPriv.end()) handle = it->second;
            }
            std::fprintf(stderr, "[xmp] enum init block src=%08X second=%08X flags=%08X priv24=%08X (handle %08X)\n",
                         GRead32(base, param + 4), GRead32(base, param + 8), GRead32(base, param + 0x14), priv24, handle);
        }
        break;
    case 0x00070009:
    {
        // XMPGetStatus {+0 2, +4 DWORD* state}, sub_828527C0 (168.cpp:1491-1518). Always written (the
        // game would otherwise read its stack): 1 while a song plays, 0 at its end or after Stop.
        const uint32_t state = block ? GRead32(base, param + 4) : 0;
        const uint32_t status = xmp_player::Status();
        if (XamGuestRange(state, 4)) GWrite32(base, state, status);
        if (g_lastStatus.exchange(status) != status && Take(g_statusBudget))
            std::fprintf(stderr, "[xmp] status -> %u\n", status);
        break;
    }
    case 0x0007001B:
        // XMPGetPlaybackController: keep the hard error (plan section 1: 0 / {0, 0} could mute the game's BGM
        // through sub_82B240C0).
        hr = 0xFFFFFFFFu;
        break;
    default:
        break;
    }
    if (log)
    {
        // out = the dword at blk[1] after the call (GetStatus: the state).
        const uint32_t out = XamGuestRange(blk[1], 4) ? GRead32(base, blk[1]) : 0;
        std::fprintf(stderr, "[xmp] inp msg=%08X lr=%08X blk=%08X %08X %08X %08X %08X %08X %08X -> hr=%08X out=%08X\n",
                     msg, lr, blk[0], blk[1], blk[2], blk[3], blk[4], blk[5], blk[6], hr, out);
    }
    return hr;
}

void XmpEnumCreated(uint32_t handle, uint32_t open, uint32_t close, uint32_t extra, uint32_t items, uint32_t priv)
{
    {
        std::lock_guard l(g_m);
        g_enumOfPriv[priv] = handle;
    }
    if (Take(g_enumCreateBudget))
        std::fprintf(stderr, "[xmp] enum create open=%08X close=%08X extra=%u items=%u handle=%08X priv=%08X\n",
                     open, close, extra, items, handle, priv);
}

void XmpEnumerate(uint8_t* base, uint32_t handle, uint32_t priv, uint32_t buffer, uint32_t bytes, bool& done,
                  uint32_t& count, uint32_t& result)
{
    (void)priv;
    count = 0;
    result = ERROR_NO_MORE_FILES_;
    // TEKKEN TUNES calls XamEnumerate once with room for 1000 records (111.cpp:2395-2464) and reads
    // the count from the overlapped's InternalHigh (111.cpp:1416). All records go out in that call.
    if (SourceOn() && !done)
    {
        std::lock_guard l(g_m);
        if (!g_scanned) Scan();
        const uint32_t n = (std::min)(uint32_t(g_library.size()), bytes / kRecord);
        if (n && XamGuestRange(buffer, uint64_t(n) * kRecord, 1))
        {
            for (uint32_t i = 0; i < n; ++i)
            {
                const auto record = MakeRecord(g_library[i]);
                std::memcpy(base + buffer + i * kRecord, record.data(), kRecord);
            }
            count = n;
            result = 0;
        }
        done = true;
    }
    if (Take(g_enumReadBudget))
        std::fprintf(stderr, "[xmp] enum read handle=%08X bytes=%u -> %u records\n", handle, bytes, count);
}

void XmpEnumClosed(uint32_t handle)
{
    std::lock_guard l(g_m);
    for (auto it = g_enumOfPriv.begin(); it != g_enumOfPriv.end(); ++it)
        if (it->second == handle) { g_enumOfPriv.erase(it); break; }
}
