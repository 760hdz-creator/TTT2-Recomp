// See steam_library.h. TTT2_STEAM_ROOT=<folder> stands in for Steam's folder in tests (Steam then never counts as running).
#include "steam_library.h"
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include "miniz/miniz.h"

namespace steam {
namespace {
namespace fs = std::filesystem;

std::string Utf8(const std::wstring& w)
{
    std::string s(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
    return s;
}
std::wstring TestRoot()
{
    wchar_t p[MAX_PATH * 2];
    const DWORD n = GetEnvironmentVariableW(L"TTT2_STEAM_ROOT", p, DWORD(std::size(p)));
    return n && n < std::size(p) ? p : L"";
}
fs::path Root()
{
    if (const std::wstring t = TestRoot(); !t.empty()) return t;
    wchar_t p[MAX_PATH * 2] = {};
    DWORD n = sizeof p;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, p, &n) != ERROR_SUCCESS || !*p) return {};
    return fs::path(p).make_preferred();
}
bool Read(const fs::path& p, std::string& out)
{
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    out.assign(std::istreambuf_iterator<char>(f), {});
    return !f.bad();
}
bool Write(const fs::path& p, const void* data, size_t size)
{
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char*>(data), std::streamsize(size));
    f.close();
    return !f.fail();
}

// The account that used Steam last: loginusers.vdf lists 64-bit ids; the folders in userdata carry their low half.
std::wstring Account()
{
    std::string t, id;
    if (Read(Root() / L"config" / L"loginusers.vdf", t))
    {
        std::vector<std::string> words;
        for (size_t p = 0; (p = t.find('"', p)) != std::string::npos;)
        {
            std::string w;
            for (++p; p < t.size() && t[p] != '"'; ++p) { if (t[p] == '\\' && p + 1 < t.size()) ++p; w += t[p]; }
            ++p;
            words.push_back(std::move(w));
        }
        for (size_t i = 0; i + 1 < words.size(); ++i)
        {
            if (words[i].size() == 17 && words[i].find_first_not_of("0123456789") == std::string::npos) id = words[i];
            else if (!_stricmp(words[i].c_str(), "MostRecent") && words[i + 1] == "1" && !id.empty())
                return std::to_wstring(uint32_t(strtoull(id.c_str(), nullptr, 10)));
        }
    }
    std::vector<std::wstring> all;
    std::error_code e;
    for (const auto& d : fs::directory_iterator(Root() / L"userdata", e))
    {
        const std::wstring n = d.path().filename().wstring();
        if (d.is_directory(e) && n != L"0" && n.find_first_not_of(L"0123456789") == std::wstring::npos) all.push_back(n);
    }
    return all.size() == 1 ? all[0] : L"";                                  // more than one and none marked: not ours to guess
}

// The binary file: a map of maps. Each value: its type, its name, its content; 8 ends a map.
struct Entries { size_t count = 0, end = 0; std::vector<std::string> exes; int next = 0; };
bool Text(const std::string& d, size_t& p, std::string& out)
{
    const size_t e = d.find('\0', p);
    if (e == std::string::npos) return false;
    out = d.substr(p, e - p);
    p = e + 1;
    return true;
}
bool Map(const std::string& d, size_t& p, int depth, Entries& all)
{
    for (std::string name, value; p < d.size();)
    {
        const char type = d[p++];
        if (type == 8) { if (depth == 1) all.end = p - 1; return true; }
        if (!Text(d, p, name)) return false;
        switch (type)
        {
        case 0:
            if (depth == 1) { ++all.count; all.next = (std::max)(all.next, atoi(name.c_str()) + 1); }
            if (depth > 8 || !Map(d, p, depth + 1, all)) return false;
            break;
        case 1:
            if (!Text(d, p, value)) return false;
            if (depth == 2 && !_stricmp(name.c_str(), "exe")) all.exes.push_back(value);
            break;
        case 2: case 3: p += 4; break;
        case 7: p += 8; break;
        default: return false;
        }
    }
    return false;
}
bool Parse(const std::string& d, Entries& all)
{
    size_t p = 0;
    std::string name;
    return !d.empty() && d[p++] == 0 && Text(d, p, name) && !_stricmp(name.c_str(), "shortcuts") && Map(d, p, 1, all) && p < d.size() && d[p] == 8;
}
std::wstring Plain(std::wstring s)
{
    std::erase(s, L'"');
    std::replace(s.begin(), s.end(), L'/', L'\\');
    return s;
}
bool Has(const Entries& all, const fs::path& exe)
{
    for (const std::string& e : all.exes)
    {
        std::wstring w(e.size() + 1, 0);
        w.resize(size_t((std::max)(1, MultiByteToWideChar(CP_UTF8, 0, e.c_str(), -1, w.data(), int(w.size()))) - 1));
        if (!_wcsicmp(Plain(w).c_str(), Plain(exe.wstring()).c_str())) return true;
    }
    return false;
}
fs::path Config(const std::wstring& account) { return Root() / L"userdata" / account / L"config"; }
} // namespace

bool Found()
{
    const fs::path r = Root();
    std::error_code e;
    return !r.empty() && fs::exists(r / L"userdata", e);
}
bool Runs()
{
    if (!TestRoot().empty()) return false;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W p{ sizeof p };
    bool found = false;
    for (BOOL ok = Process32FirstW(s, &p); ok && !found; ok = Process32NextW(s, &p)) found = !_wcsicmp(p.szExeFile, L"steam.exe");
    CloseHandle(s);
    return found;
}
bool Added(const fs::path& exe)
{
    const std::wstring a = Found() ? Account() : L"";
    std::string d;
    Entries all;
    return !a.empty() && Read(Config(a) / L"shortcuts.vdf", d) && Parse(d, all) && Has(all, exe);
}
bool Add(const fs::path& exe, const std::string& name, const std::vector<Picture>& pictures, std::wstring& error)
{
    if (!Found()) { error = L"Steam was not found on this PC."; return false; }
    if (Runs()) { error = L"Steam is still running."; return false; }
    const std::wstring account = Account();
    if (account.empty()) { error = L"Sign in to Steam once, then try again."; return false; }
    const fs::path config = Config(account), file = config / L"shortcuts.vdf";
    std::error_code e;
    fs::create_directories(config, e);
    std::string d;
    Entries all;
    const bool old = fs::exists(file, e);
    if (old && (!Read(file, d) || !Parse(d, all))) { error = L"Steam's list of added games could not be read. Nothing was changed."; return false; }
    if (!old) { d = std::string("\0shortcuts\0\x08\x08", 13); Parse(d, all); }
    if (Has(all, exe)) return true;

    const std::string quoted = "\"" + Utf8(exe.wstring()) + "\"", key = quoted + name;
    const uint32_t id = uint32_t(mz_crc32(MZ_CRC32_INIT, reinterpret_cast<const unsigned char*>(key.data()), key.size())) | 0x80000000u;
    std::string n(1, '\0');
    n += std::to_string(all.next) + '\0';
    const auto number = [&](const char* k, uint32_t v) { n += '\x02'; n += k; n += '\0'; n.append(reinterpret_cast<const char*>(&v), 4); };
    const auto text = [&](const char* k, const std::string& v) { n += '\x01'; n += k; n += '\0'; n += v; n += '\0'; };
    number("appid", id);
    text("AppName", name);
    text("Exe", quoted);
    text("StartDir", "\"" + Utf8(exe.parent_path().wstring()) + "\"");
    text("icon", Utf8(exe.wstring()));
    text("ShortcutPath", "");
    text("LaunchOptions", "");
    number("IsHidden", 0);
    number("AllowDesktopConfig", 1);
    number("AllowOverlay", 1);
    number("OpenVR", 0);
    number("Devkit", 0);
    text("DevkitGameID", "");
    number("DevkitOverrideAppID", 0);
    number("LastPlayTime", 0);
    text("FlatpakAppID", "");
    n += '\0'; n += "tags"; n += '\0'; n += "\x08\x08";
    d.insert(all.end, n);

    Entries check;
    if (!Parse(d, check) || check.count != all.count + 1) { error = L"The new entry could not be made. Nothing was changed."; return false; }
    fs::path keep = file, part = file;
    keep += L".before-ttt2";
    part += L".ttt2-new";
    if (old && !CopyFileW(file.c_str(), keep.c_str(), FALSE)) { error = L"Steam's folder could not be written."; return false; }
    if (!Write(part, d.data(), d.size()) || !MoveFileExW(part.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        DeleteFileW(part.c_str());
        error = L"Steam's folder could not be written.";
        return false;
    }
    fs::create_directories(config / L"grid", e);                              // the pictures are extra: without them Steam shows the name
    for (const Picture& p : pictures)
    {
        const fs::path to = config / L"grid" / (std::to_wstring(id) + p.ending);
        if (p.data && !fs::exists(to, e)) Write(to, p.data, p.size);
    }
    return true;
}
bool Close()
{
    if (!Runs()) return true;
    ShellExecuteW(nullptr, L"open", (Root() / L"steam.exe").c_str(), L"-shutdown", nullptr, SW_SHOWNORMAL);
    for (int i = 0; i < 80 && Runs(); ++i) Sleep(500);
    if (Runs()) return false;
    Sleep(1000);                                                              // its last files
    return true;
}
void Start() { if (TestRoot().empty()) ShellExecuteW(nullptr, L"open", (Root() / L"steam.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

} // namespace steam
