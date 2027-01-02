// TTT2 Launcher: starts the game, updates it (the game's own updater.h), shows what is new, adds the game to Steam
// (steam_library.h), brings over the Wii U version's costumes (wiiu_import.h) and fighters from Tekken 7 and 8 (fighters.h). The game's own exe starts without it as before. The window is ui/stage_ui.h, shared with the installer.
//
// The game folder is usually under Program Files, so the work is done by a second copy of this program
// ("--worker <pid> import|remove|fighters|nofighters|block|unblock <data folder> [file, codes, folders]"), started as
// administrator only when the folder cannot be written, and always for the internet block (net_block.h). It always works on the
// folder beside itself, and reports through a shared block of memory named after the window's process.
//   --shot <file.png> [play|hit|update|loading|toast|steam|notes|live|extras|installed|working|error|confirm|fighters|fighters-new|fighters-ask|fighters-work|fighters-versions|fighters-old] [seconds]   draws a page into a file (tests)
//   TTT2_LAUNCHER_ROOT=<folder>                         instead of the launcher's own folder (tests; not as administrator)
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <filesystem>
#include <algorithm>
#include <atomic>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include "runtime/kernel/updater.h"
#include "fighters.h"
#include "net_block.h"
#include "steam_library.h"
#include "ui/stage_ids.h"
#include "ui/stage_ui.h"
#include "ui/wine.h"
#include "wiiu_import.h"

namespace {
namespace fs = std::filesystem;
constexpr wchar_t kGameExe[] = L"Tekken Tag Tournament 2.exe";

struct Shared { volatile LONG percent, stop, done, ok, suits, blocked, release; char what[96], error[256], code[16]; };      // blocked: 1 made, 2 gone; release: 1 all ended, 2 not all
constexpr wchar_t kImporting[] = L"Local\\TTT2FighterImport";           // held while the block is there

fs::path Self() { wchar_t p[MAX_PATH * 4] = {}; GetModuleFileNameW(nullptr, p, DWORD(std::size(p))); return p; }
bool Elevated()
{
    HANDLE t = nullptr;
    TOKEN_ELEVATION e{};
    DWORD n = 0;
    if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &t)) { GetTokenInformation(t, TokenElevation, &e, sizeof(e), &n); CloseHandle(t); }
    return e.TokenIsElevated != 0;
}
fs::path Root()
{
    static const fs::path root = [] {
        wchar_t p[MAX_PATH * 4];
        const DWORD n = GetEnvironmentVariableW(L"TTT2_LAUNCHER_ROOT", p, DWORD(std::size(p)));
        return n && n < std::size(p) && !Elevated() ? fs::path(p) : Self().parent_path();
    }();
    return root;
}
fs::path Game() { return Root() / L"game"; }
bool GameThere() { std::error_code e; return fs::exists(Root() / kGameExe, e) && fs::exists(Game() / L"nrfo.bin", e); }
bool GameRuns()
{
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W p{ sizeof(p) };
    bool found = false;
    for (BOOL ok = Process32FirstW(s, &p); ok && !found; ok = Process32NextW(s, &p)) found = !_wcsicmp(p.szExeFile, kGameExe);
    CloseHandle(s);
    return found;
}
bool CanWrite()
{
    const fs::path p = Game() / L"update" / L"launcher-write-test.tmp";
    HANDLE f = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    CloseHandle(f);
    return true;
}
std::wstring BlockName(DWORD pid) { return L"Local\\TTT2Launcher-" + std::to_wstring(pid); }
std::wstring Utf16(const char* s) { wchar_t w[512]; w[MultiByteToWideChar(CP_ACP, 0, s, -1, w, 511)] = 0; return w; }

std::vector<std::wstring> Split(const std::wstring& s, wchar_t by)
{
    std::vector<std::wstring> out;
    for (size_t a = 0; a < s.size();)
    {
        const size_t z = (std::min)(s.find(by, a), s.size());
        if (z > a) out.push_back(s.substr(a, z - a));
        a = z + 1;
    }
    return out;
}
bool Gone(HANDLE process) { return process && WaitForSingleObject(process, 0) == WAIT_OBJECT_0; }

// The internet block, from the moment the importer asks for it until Steam and the games have ended. It never goes before they do.
void Block(Shared* s, HANDLE window, const std::vector<fs::path>& folders)
{
    const HANDLE sign = CreateMutexW(nullptr, TRUE, kImporting);
    if (GetLastError() == ERROR_ALREADY_EXISTS) { strcpy_s(s->error, "Another import is running."); if (sign) CloseHandle(sign); return; }
    std::error_code e;
    bool known = folders.size() > 1 && fs::exists(folders[0] / L"steam.exe", e);
    for (size_t i = 1; i < folders.size(); ++i) known = known && (fs::exists(folders[i] / L"TEKKEN 8.exe", e) || fs::exists(folders[i] / L"TEKKEN 7.exe", e));
    std::string error = !known ? "These are not the folders of Steam and Tekken." : netblock::Runs(folders) ? "Close Steam and Tekken first, then try again."
                      : netblock::Make(folders, { fighters::Python(Root()) });
    if (error.empty())
    {
        InterlockedExchange(&s->blocked, 1);
        const ULONGLONG end = GetTickCount64() + 60 * 60 * 1000;
        while (!s->release && !Gone(window) && GetTickCount64() < end) Sleep(100);
        if (!s->release)                                       // the launcher is gone: the importer sees that too, and ends them in order
            for (int i = 0; i < 900 && netblock::Runs(folders); ++i) Sleep(100);
        if (netblock::Runs(folders)) { netblock::End(folders); Sleep(1000); }
        if (!netblock::Clear()) error = "The internet block could not be removed. Start the launcher again: it tries once more.";
    }
    strncpy_s(s->error, error.c_str(), _TRUNCATE);
    s->ok = error.empty();
    InterlockedExchange(&s->blocked, 2);
    ReleaseMutex(sign);
    CloseHandle(sign);
}

int Worker(DWORD owner, const std::wstring& what, const std::wstring& data, const std::wstring& more)
{
    HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, BlockName(owner).c_str());
    Shared* s = m ? static_cast<Shared*>(MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    if (!s) return 2;
    HANDLE window = OpenProcess(SYNCHRONIZE, FALSE, owner);     // the window gone: stop
    const auto step = [&](int percent, const std::string& text) {
        strncpy_s(s->what, text.c_str(), _TRUNCATE);
        s->percent = percent;
        return !s->stop && !Gone(window);
    };
    const auto importer = [&](const wchar_t* verb, const std::vector<std::wstring>& codes, std::string& error) {
        fighters::Run run;
        run.args = { verb, L"--game", Game().wstring(), L"--data", data };
        run.args.insert(run.args.end(), codes.begin(), codes.end());
        run.said = [&](const std::string& kind, const std::string& rest, HANDLE) { if (kind == "done") strncpy_s(s->code, rest.c_str(), _TRUNCATE); };
        return fighters::Do(Root(), run, error);
    };
    wiiu::Result r;
    if (what == L"block")
    {
        std::vector<fs::path> folders;
        for (const std::wstring& f : Split(more, L'|')) folders.emplace_back(f);
        Block(s, window, folders);
    }
    else if (what == L"unblock") s->ok = netblock::Clear();
    else if (GameRuns()) strcpy_s(s->error, "Close the game first.");
    else if (what == L"fighters" || what == L"nofighters")
    {
        step(90, what == L"fighters" ? "Putting them into the game" : "Taking them out of the game");
        s->ok = importer(what == L"fighters" ? L"again" : L"remove", Split(more, L','), r.error);
        strncpy_s(s->error, r.error.c_str(), _TRUNCATE);
    }
    else
    {
        // The costumes are put into the game's own files, so added fighters are taken out before and put back after.
        std::vector<std::wstring> codes;
        for (const std::string& c : fighters::Installed(Game())) codes.emplace_back(c.begin(), c.end());
        std::error_code e;
        for (const std::wstring& c : codes)
            if (!fighters::There(Root()) || !fs::exists(fs::path(data) / L"packs" / c / L"importer.txt", e) || !fs::exists(Game() / L"update/added-fighters.keys", e))
                r.error = "The files of the added fighters are not on this PC any more. Remove the fighters first.";
        const bool with = !codes.empty() && r.error.empty();
        if (with) { step(0, "Taking the added fighters out"); importer(L"remove", {}, r.error); }
        if (r.error.empty())
        {
            r = what == L"remove" ? wiiu::Remove(Game()) : wiiu::Import(more, Game(), step);
            std::string error;
            if (with) step(99, "Putting the added fighters back");
            if (with && !importer(L"again", codes, error)) { r.ok = false; r.error = "The added fighters could not be put back: " + error; }
        }
        strncpy_s(s->error, r.error.c_str(), _TRUNCATE);
        s->suits = r.suits;
        s->ok = r.ok;
    }
    MemoryBarrier();
    s->done = 1;
    return s->ok ? 0 : 1;
}

using namespace stage;
constexpr wchar_t kProject[] = L"https://git.8gramlabs.com/8gramlabs/TTT2-Recomp", kRatings[] = L"https://ranked.8gramlabs.com";

fs::path UserData()
{
    wchar_t env[MAX_PATH * 2];                                                  // as the game looks for it
    if (const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", env, DWORD(std::size(env))); n && n < std::size(env)) return fs::path(env) / L"TTT2Recomp";
    PWSTR p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) out = fs::path(p) / L"TTT2Recomp";
    CoTaskMemFree(p);
    return out;
}

std::wstring FromUtf8(const std::string& s)
{
    std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0)), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), int(w.size()));
    return w;
}
steam::Picture Art(int id, const wchar_t* ending)
{
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    HGLOBAL g = r ? LoadResource(nullptr, r) : nullptr;
    return { ending, g ? LockResource(g) : nullptr, r ? SizeofResource(nullptr, r) : 0 };
}

class Launcher final : public App
{
public:
    explicit Launcher(Shared* s) : s_(s)
    {
        Mute(GetPrivateProfileIntW(L"Launcher", L"Mute", 0, Ini().c_str()) != 0);
        muted_ = Muted();
    }
    ~Launcher() { if (steamWork_.joinable()) steamWork_.join(); if (work_.joinable()) work_.join(); if (look2_.joinable()) look2_.join(); }
    void Pose(const std::wstring& p)                                          // --shot
    {
        if (p == L"live") { page_ = Notes; return; }                               // the real patch notes; needs many seconds to load them
        posed_ = there_ = steam_ = true;
        page_ = p == L"notes" ? Notes : p == L"extras" || p == L"installed" || p == L"working" || p == L"error" || p == L"confirm" ? Extras : Home;
        if (p.rfind(L"fighters", 0) == 0)
        {
            page_ = Fighters;
            importer_ = true;
            const wchar_t* const names[] = { L"Reina", L"Victor Chevalier", L"Azucena", L"Azazel", L"Kazumi Mishima", L"Noctis", L"Claudio Serafino", L"Akuma", L"Geese Howard", L"Gigas", L"Lucky Chloe", L"Katarina Alves", L"Josie Rizal", L"Master Raven", L"Shaheen", L"Angel Jin", L"Leroy Smith", L"Kunimitsu", L"Eliza", L"Fahkumram", L"Leroy Smith", L"Lidia Sobieska", L"Kunimitsu II", L"Negan", L"Miary Zo", L"Clive Rosfield" };
            for (int i = 0; i < 26; ++i)
            {
                fighters::Fighter f;
                f.title = names[i];
                f.game = i < 4 || (i > 14 && i < 18) || i > 23 ? L"Tekken 8" : L"Tekken 7";
                f.ready = p != L"fighters-new" && i < 20;
                f.tested = i < 18;
                f.why = p == L"fighters-new" ? L"its moves are not saved yet" : L"its DLC is not owned";
                all_.push_back(f);
                want_.push_back(f.ready && f.tested);
            }
            const wchar_t* const versions[] = { L"Heihachi", L"Paul", L"Marshall Law", L"King", L"Yoshimitsu", L"Hwoarang", L"Xiaoyu", L"Jin", L"Bryan", L"Kazuya", L"Steve", L"Jack-7", L"Asuka", L"Devil Jin", L"Feng", L"Lili", L"Dragunov", L"Leo",
                                                L"Lars", L"Alisa", L"Nina", L"Lee", L"Bob", L"Kuma", L"Panda", L"Eddy", L"Miguel", L"Anna", L"Lei", L"Marduk", L"Armor King", L"Julia", L"Zafina", L"Ganryu" };
            for (const wchar_t* name : versions)
            {
                fighters::Fighter f;
                f.title = name;
                f.game = L"Tekken 7";
                f.version = f.tested = true;
                f.ready = p != L"fighters-new";
                all_.push_back(f);
                want_.push_back(f.ready);
            }
            if (p == L"fighters-versions") { list_ = 1; in_ = { "rei" }; set_ = L"3F0A91C2"; }
            if (p == L"fighters") { in_ = { "rei" }; set_ = L"3F0A91C2"; }
            if (p == L"fighters-old") { in_ = { "rei", "vic" }; old_ = true; }
            if (p == L"fighters-ask") ask_ = AskSave;
            if (p == L"fighters-work") { busy_ = true; s_->percent = 41; strcpy_s(s_->what, "Kazumi Mishima"); }
        }
        if (p == L"hit") { bag_.speed = 62; bag_.hits = 7; bag_.quiet = 0; }
        installed_ = p == L"installed" || p == L"confirm";
        if (p == L"confirm" || p == L"steam") ask_ = p == L"confirm" ? AskRemove : AskSteam;
        if (p == L"working") { busy_ = true; s_->percent = 62; strcpy_s(s_->what, "Converting the costumes"); }
        if (p == L"error") Say(L"This is not Tekken Tag Tournament 2: Wii U Edition.", true);
        if (p == L"update" || p == L"toast" || p == L"loading") { up_.state = p == L"loading" ? updater::State::Downloading : updater::State::Available; up_.latest = "0.2.30"; up_.percent = 43; }
        if (p == L"toast") card_ = 12;
        notes_ = { { "0.2.30", "- **Fixed: the launcher did not list the Tekken 7 and Tekken 8 versions.** Add your fighters again after this update.\n- **Fixed: torn frames in the game's videos.**" },
                   { "0.2.29", "- **Fighters from Tekken 7 and Tekken 8 (beta).** Added from your own copies on Steam.\n- **Practice frame data, combo counter, online overlay.**\n- **Color grading:** new looks for the stages." },
                   { "0.2.28", "- **Fixed: the launcher and the installer looked broken under Proton and Wine.**\n- **The desktop icon opens the launcher.** Press PLAY there to start the game." },
                   { "0.2.27", "- **New launcher and installer.** Mouse, keyboard and controller.\n- **Nintendo costumes from the Wii U version.** Offline and online.\n- **Free camera in offline fights.** Press F8, or both sticks in." } };
    }

private:
    enum { Home, Extras, Notes, Fighters };
    enum { NoAsk, AskRemove, AskSteam, AskSave, AskTake };
    enum Job { NoJob, ListThem, SaveMoves, MakeThem };
    static std::wstring Ini() { return (UserData() / L"launcher.ini").wstring(); }
    static void Keep(const wchar_t* key, const std::wstring& value)
    {
        std::error_code e;
        fs::create_directories(UserData(), e);
        WritePrivateProfileStringW(L"Launcher", key, value.c_str(), Ini().c_str());
    }
    void Say(const std::wstring& m, bool bad) { message_ = m; bad_ = bad; if (!m.empty()) Note(std::string(bad ? "said (error): " : "said: ") + Utf8(m)); }
    void Look()
    {
        if (posed_) return;
        there_ = GameThere();
        installed_ = there_ && wiiu::Installed(Game());
        steam_ = steam::Found();
        importer_ = there_ && fighters::There(Root());
        in_ = there_ ? fighters::Installed(Game()) : std::vector<std::string>{};
        set_ = in_.empty() ? L"" : SetCode();
        old_ = there_ && !in_.empty() && fighters::OldList(Game());
        if (!adding_) added_ = steam::Added(Root() / kGameExe);
    }
    void Started() override
    {
        Look();
        Focus(1);
        if (posed_) return;
        PadsFrom((Self().parent_path() / L"SDL3.dll").wstring());
        updater::Check();
        updater::LoadNotes();
        look2_ = std::thread([this] {                                         // an import that was cut off (power, crash) can leave the internet block
            const HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, kImporting);
            const bool now = m || GetLastError() == ERROR_ACCESS_DENIED;
            if (m) CloseHandle(m);
            if (!now && netblock::Left() > 0) leftover_ = true;
        });
        // The first start of a new version opens on what is new in it.
        wchar_t seen[64] = {};
        GetPrivateProfileStringW(L"Launcher", L"Version", L"", seen, DWORD(std::size(seen)), Ini().c_str());
        const std::wstring now = FromUtf8(updater::CurrentVersion());
        if (*seen && now != seen) { page_ = Notes; Focus(31); fresh_ = true; }
        if (now != seen) Keep(L"Version", now);
    }
    bool MayClose() override
    {
        if (adding_) { Say(L"Adding the game to Steam. One moment\x2026", false); return false; }
        if (!worker_ && !job_) return true;
        InterlockedExchange(&s_->stop, 1);                                    // ends with the work
        stopWork_ = true;
        closing_ = true;
        ShowWindow(Window(), SW_HIDE);
        return false;
    }
    void ToastClicked() override { Turn(Notes); }

    // Also while the window is minimized: the look for a new version, every half hour, and its notification.
    void Always() override
    {
        if (posed_) return;
        const updater::State was = up_.state;
        up_ = updater::Get();
        if ((ask4_ -= Dt()) <= 0) { ask4_ = 1800; if (up_.state == updater::State::UpToDate || up_.state == updater::State::Failed) { updater::Check(); updater::LoadNotes(); } }
        if (up_.state == updater::State::Available && was != up_.state && told_ != up_.latest)
        {
            told_ = up_.latest;
            card_ = 14;
            Play(Sound::Good);
            Toast(L"Update " + FromUtf8(up_.latest) + L" is here", L"Tekken Tag Tournament 2 (TTT2 Recomp) has a new version. Click to see what is new.");
        }
        if (up_.state == updater::State::Downloaded && was != up_.state) Install();
        if (up_.state == updater::State::Failed && was != up_.state && up_.download) { Say(L"The update could not be downloaded: " + FromUtf8(up_.error), true); Play(Sound::Bad); }
    }
    void Update()
    {
        using S = updater::State;
        card_ = 0;
        message_.clear();
        if (up_.state == S::Downloaded) Install();
        else if (up_.state == S::Available || (up_.state == S::Failed && up_.download)) updater::Download();
        else if (up_.state != S::Checking && up_.state != S::Downloading) { asked_ = true; updater::Check(); updater::LoadNotes(); }
    }
    void Install()
    {
        if (busy_) { Say(L"The update is ready. Click it again when the work is done.", false); return; }
        if (GameRuns()) { Say(L"The update is ready. Close the game, then click it again.", true); return; }
        std::string error;
        if (updater::Install(error)) Quit();                                  // the installer takes over and starts this launcher again
        else { Say(L"The update could not be started: " + FromUtf8(error), true); Play(Sound::Bad); }
    }
    std::wstring UpdateText() const
    {
        using S = updater::State;
        switch (up_.state)
        {
        case S::Available: return L"UPDATE TO " + FromUtf8(up_.latest);
        case S::Downloading: return L"DOWNLOADING  " + std::to_wstring(up_.percent) + L"%";
        case S::Downloaded: return L"INSTALL " + FromUtf8(up_.latest);
        case S::Checking: return L"LOOKING FOR UPDATES\x2026";
        case S::Failed: return up_.download ? L"TRY THE UPDATE AGAIN" : L"CHECK FOR UPDATES";
        case S::UpToDate: return L"UP TO DATE  \x2013  CHECK AGAIN";
        default: return L"CHECK FOR UPDATES";
        }
    }
    bool HasUpdate() const { using S = updater::State; return up_.state == S::Available || up_.state == S::Downloading || up_.state == S::Downloaded || (up_.state == S::Failed && up_.download); }

    void AddToSteam(bool close)
    {
        if (adding_) return;
        if (steamWork_.joinable()) steamWork_.join();
        adding_ = true;
        steamDone_ = false;
        message_.clear();
        steamWork_ = std::thread([this, close] {
            steamError_.clear();
            if (close && !steam::Close()) steamError_ = L"Steam did not close. Close it yourself, then try again.";
            else
            {
                steam::Add(Root() / kGameExe, "Tekken Tag Tournament 2",
                           { Art(IDR_STEAM_TALL, L"p.jpg"), Art(IDR_STEAM_WIDE, L".jpg"), Art(IDR_ART_ARENA, L"_hero.jpg"), Art(IDR_ART_LOGO, L"_logo.png") }, steamError_);
                if (close) steam::Start();
            }
            steamDone_ = true;
        });
    }
    void WatchSteam()
    {
        if (!adding_ || !steamDone_) return;
        steamWork_.join();
        adding_ = false;
        added_ = steamError_.empty();
        if (added_) { Say(L"Added. The game is in your Steam library.", false); Sparks(268, 380, 36, kBlue, 640); }
        else Say(steamError_, true);
        Play(added_ ? Sound::Good : Sound::Bad);
    }

    void Dropped(const std::vector<std::wstring>& f) override
    {
        if (busy_ || !there_ || f.empty() || ask_) return;
        page_ = Extras;
        if (fs::path(f[0]).extension() == L".wua") Start(L"import", f[0]);
        else Say(L"Drop a .wua file here. A .wux file has to be converted to .wua in Cemu first (Title Manager).", true);
    }

    static fs::path Data() { return UserData() / L"fighters"; }
    static std::string Utf8(const std::wstring& w)
    {
        std::string s(size_t(WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr)), 0);
        if (!s.empty()) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
        return s;
    }
    // fighters/logs/launcher.txt: what this launcher did about the fighters and what it told the player, a line each with
    // its time. The game says its last lines in log.txt (runtime/kernel/importer_log.h), so that one file tells why
    // fighters could not be added. Kept under 64 KB: the older half goes.
    static void Note(const std::string& line)
    {
        static std::mutex lock;
        std::lock_guard l(lock);
        std::error_code e;
        const fs::path file = Data() / L"logs" / L"launcher.txt";
        fs::create_directories(file.parent_path(), e);
        if (fs::file_size(file, e) > 64 * 1024 && !e)
        {
            std::ifstream in(file, std::ios::binary);
            std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            const size_t cut = all.find('\n', all.size() / 2);
            std::ofstream(file, std::ios::binary | std::ios::trunc) << (cut == std::string::npos ? std::string() : all.substr(cut + 1));
        }
        SYSTEMTIME t;
        GetLocalTime(&t);
        char when[40];
        snprintf(when, sizeof(when), "%04u-%02u-%02u %02u:%02u:%02u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        std::ofstream(file, std::ios::binary | std::ios::app) << when << line << '\n';
    }
    static std::wstring SetCode()                                             // logs/set.txt: "set 1A2B3C4D, ..."
    {
        std::ifstream f(Data() / L"logs" / L"set.txt");
        std::string word, code;
        f >> word >> code;
        return word == "set" && code.size() > 8 ? std::wstring(code.begin(), code.begin() + 8) : L"";
    }
    static HANDLE Second(const std::wstring& what, const std::wstring& more, bool admin, HWND window)       // this program again, as the worker
    {
        const std::wstring exe = Self().wstring(), args = L"--worker " + std::to_wstring(GetCurrentProcessId()) + L" " + what + L" \"" + Data().wstring() + L"\"" + (more.empty() ? L"" : L" \"" + more + L"\"");
        SHELLEXECUTEINFOW x{ sizeof(x) };
        x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        x.hwnd = window;
        x.lpVerb = admin ? L"runas" : L"open";
        x.lpFile = exe.c_str();
        x.lpParameters = args.c_str();
        x.nShow = SW_HIDE;
        return ShellExecuteExW(&x) ? x.hProcess : nullptr;
    }

    // --- fighters from Tekken 7 and Tekken 8: the importer runs in a thread of ours; what it says goes to the same place as the worker's
    void Work(Job job)
    {
        if (busy_ && job != ListThem) return;
        if (work_.joinable()) work_.join();
        std::vector<std::wstring> names;
        for (size_t i = 0; i < all_.size(); ++i) if (want_[i] && all_[i].ready) names.emplace_back(all_[i].name.begin(), all_[i].name.end());
        job_ = job;
        busy_ = true;
        removing_ = false;
        workDone_ = stopWork_ = false;
        *s_ = Shared{};
        strcpy_s(s_->what, job == ListThem ? "Looking for Tekken 7 and Tekken 8" : "Starting");
        message_.clear();
        work_ = std::thread([this, job, names] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            workError_.clear();
            bool ok = true;
            if (job != ListThem) ok = Tell(job == SaveMoves ? L"save" : L"convert", job == SaveMoves ? std::vector<std::wstring>{} : names);
            const std::string error = workError_;
            if (job != MakeThem && !stopWork_)
            {
                found_.clear();
                if (!Tell(L"list", {}) && ok) ok = false; else workError_ = error;
            }
            if (SUCCEEDED(com)) CoUninitialize();
            workOk_ = ok;
            workDone_ = true;
        });
    }
    bool Tell(const wchar_t* verb, const std::vector<std::wstring>& names)
    {
        HANDLE guard = nullptr;
        fighters::Run run;
        run.args = { verb, L"--game", Game().wstring(), L"--data", Data().wstring() };
        run.args.insert(run.args.end(), names.begin(), names.end());
        run.stop = &stopWork_;
        run.talks = !wcscmp(verb, L"save");
        {
            std::string what = "importer: " + Utf8(verb);
            for (const std::wstring& n : names) what += " " + Utf8(n);
            Note(what + " (launcher " + updater::CurrentVersion() + ")");
        }
        run.said = [&](const std::string& kind, const std::string& rest, HANDLE answers) {
            if (kind == "progress")
            {
                s_->percent = atoi(rest.c_str());
                const size_t k = rest.find(' ');
                strncpy_s(s_->what, k == std::string::npos ? "" : rest.c_str() + k + 1, _TRUNCATE);
            }
            else if (kind == "fighter")
            {
                std::vector<std::string> w(1);
                for (const char c : rest) if (c == '\t') w.emplace_back(); else w.back() += c;
                if (w.size() < 9) return;
                fighters::Fighter f;
                f.name = w[0]; f.code = w[1]; f.title = FromUtf8(w[2]); f.game = FromUtf8(w[3]); f.why = FromUtf8(w[8]);
                f.dlc = w[4] == "1"; f.ready = w[5] == "1"; f.made = w[6] == "1"; f.tested = w[7] == "1";
                f.version = w.size() > 9 && w[9] == "1";
                if (!f.ready || w[8].size()) Note("  " + w[0] + " (" + w[3] + (f.dlc ? ", DLC" : "") + "): not ready: " + (w[8].empty() ? "no reason given" : w[8]));
                found_.push_back(std::move(f));
            }
            else if (kind == "block")
            {
                strcpy_s(s_->what, "Waiting for permission to block the internet");
                guard = Second(L"block", FromUtf8(rest), true, Window());
                while (guard && !s_->blocked && !Gone(guard)) Sleep(50);
                fighters::Answer(answers, guard && s_->blocked == 1 ? "blocked\n" : "failed\n");
            }
            else if (kind == "unblock" && guard)
            {
                InterlockedExchange(&s_->release, rest == "clean" ? 1 : 2);
                if (rest != "clean") return;
                WaitForSingleObject(guard, 60000);
                fighters::Answer(answers, s_->ok ? "cleared\n" : "failed\n");
            }
        };
        const bool ok = fighters::Do(Root(), run, workError_);
        Note("importer: " + Utf8(verb) + (ok ? " ended" : " FAILED: " + workError_) + (found_.empty() ? std::string() : ", " + std::to_string(found_.size()) + " fighters listed"));
        if (guard)
        {
            if (!s_->release) InterlockedExchange(&s_->release, 2);           // the importer ended without a word
            WaitForSingleObject(guard, 60000);
            CloseHandle(guard);
            if (s_->error[0]) { workError_ = s_->error; return false; }
        }
        return ok;
    }
    void WatchWork()
    {
        if (leftover_ && !busy_ && !ask_) { leftover_ = false; Start(L"unblock", L""); return; }
        if (!job_ || !workDone_) return;
        work_.join();
        const Job job = job_;
        job_ = NoJob;
        busy_ = false;
        if (page_ == Fighters) Focus(41);                                     // the button that had it was away meanwhile
        if (closing_) { Quit(); return; }
        Look();
        if (!found_.empty())
        {
            const bool first = all_.empty() || job == SaveMoves;
            std::vector<char> want;
            for (const fighters::Fighter& f : found_)
            {
                bool w = false;
                if (first) w = f.ready && (in_.empty() || job == SaveMoves ? f.tested && !f.version : std::find(in_.begin(), in_.end(), f.code) != in_.end());
                else for (size_t i = 0; i < all_.size(); ++i) if (all_[i].name == f.name) w = f.ready && want_[i];
                want.push_back(w);
            }
            all_ = std::move(found_);
            want_ = std::move(want);
            found_.clear();
        }
        if (!workOk_) { Say(FromUtf8(workError_), true); Play(Sound::Bad); return; }
        if (job == SaveMoves) { Say(L"Done. The internet block is gone. Choose your fighters, then add them.", false); Play(Sound::Good); }
        if (job == MakeThem)
        {
            std::wstring codes;
            for (size_t i = 0; i < all_.size(); ++i) if (want_[i] && all_[i].ready) codes += (codes.empty() ? L"" : L",") + std::wstring(all_[i].code.begin(), all_[i].code.end());
            Start(L"fighters", codes);
        }
    }

    void Start(const std::wstring& what, const std::wstring& file)
    {
        if (what != L"unblock" && GameRuns()) { Say(L"Close the game first.", true); return; }
        *s_ = Shared{};
        what_ = what;
        removing_ = what == L"remove" || what == L"nofighters" || what == L"unblock";
        worker_ = Second(what, file, what == L"unblock" || !CanWrite(), Window());
        if (!worker_)
        {
            Say(GetLastError() == ERROR_CANCELLED ? L"Windows needs your permission for that." : L"The work could not be started.", true);
            return;
        }
        busy_ = true;
        message_.clear();
    }
    void Watch()
    {
        if (!worker_ || WaitForSingleObject(worker_, 0) != WAIT_OBJECT_0) return;                 // files are closed once it ended
        CloseHandle(worker_);
        worker_ = nullptr;
        busy_ = false;
        if (page_ == Fighters) Focus(41);
        if (closing_) { Quit(); return; }
        Look();
        if (!s_->done) Say(L"The work ended unexpectedly. Try again.", true);
        else if (!s_->ok) Say(Utf16(s_->error), true);
        else if (what_ == L"unblock") Say(L"The internet block of an import that was cut off is removed.", false);
        else if (what_ == L"fighters") Say(L"The fighters are in the game. A Tekken 7 or 8 version is in its fighter's costume list (X on the select screen).", false);
        else if (what_ == L"nofighters") Say(L"The added fighters are out of the game.", false);
        else if (removing_) Say(L"Removed. The original files are back.", false);
        else Say(std::to_wstring(s_->suits) + L" costumes installed. Choose a fighter: the costume is the last one in their list.", false);
        Play(bad_ ? Sound::Bad : Sound::Good);
        if (!bad_) Sparks(424, 440, 40, kBlue, 700);
    }
    void Choose()
    {
        IFileOpenDialog* d = nullptr;
        if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return;
        const COMDLG_FILTERSPEC types[] = { { L"Wii U game (*.wua)", L"*.wua" } };
        d->SetFileTypes(1, types);
        d->SetTitle(L"Your copy of Tekken Tag Tournament 2: Wii U Edition");
        std::wstring file;
        IShellItem* item = nullptr;
        if (SUCCEEDED(d->Show(Window())) && SUCCEEDED(d->GetResult(&item)))
        {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) { file = p; CoTaskMemFree(p); }
            item->Release();
        }
        d->Release();
        if (!file.empty()) Start(L"import", file);
    }
    void PlayGame()
    {
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};
        const fs::path exe = Root() / kGameExe;
        std::wstring line = L"\"" + exe.wstring() + L"\"";
        if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, Root().c_str(), &si, &pi)) { Say(L"The game did not start.", true); Play(Sound::Bad); return; }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        Quit();
    }
    void Open(const std::wstring& what)
    {
        if (INT_PTR(ShellExecuteW(Window(), L"open", what.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) { Say(L"It is not there yet. Start the game once first.", true); Play(Sound::Bad); }
        else message_.clear();
    }

    void Frame() override
    {
        Watch();
        WatchSteam();
        if (!posed_) WatchWork();
        if (Muted() != muted_) { muted_ = Muted(); Keep(L"Mute", muted_ ? L"1" : L"0"); }
        if ((look_ -= Dt()) <= 0) { look_ = 2; if (!busy_) Look(); }
        const float side = Ease(-300, page_ == Home ? -1.f : page_ == Extras ? 1.f : .2f, 9), room = Ease(-301, page_ == Home ? 0.f : 1.f, 9);
        Backdrop(IDR_ART_ARENA, side);
        Block(ask_ != NoAsk);
        Reads(page_ == Notes);
        if (const int tag = Tag()) Turn(((page_ == Fighters ? int(Extras) : page_) + tag + 3) % 3);
        const float h = 760, w = h * Shape(IDR_ART_BAG), x = 860 + 160 * room;       // the bag makes room for the wider pages
        Bag(bag_, { x - w / 2, -66, w, h }, IDR_ART_BAG, IdBag);
        Header(IDR_ART_LOGO, L"Version " TTT2_VERSION_STR);
        Glyph(L"LB", 500 - (Pad() ? 42.f : 28.f), 27);
        if (Tab(2, { 512, 20, 136, 42 }, L"PLAY", page_ == Home, kRed)) Turn(Home);
        if (Tab(3, { 658, 20, 136, 42 }, L"EXTRAS", page_ == Extras || page_ == Fighters, kBlue)) Turn(Extras);
        if (Tab(4, { 804, 20, 176, 42 }, L"PATCH NOTES", page_ == Notes, kBlue)) Turn(Notes);
        if ((HasUpdate() || fresh_) && page_ != Notes) { App::Disc(976, 24, 7, Rgb(kWarn)); App::Disc(976, 24, 3, Rgb(0x000000, .5f)); }
        Glyph(L"RB", 992, 27);
        since_ += Dt();
        const float in = Calm() || posed_ ? 1 : 1 - std::pow(1 - (std::min)(1.f, since_ / .2f), 3.f);
        Shift(from_ * 24 * (1 - in), 0, in);
        if (page_ == Home) HomePage(); else if (page_ == Extras) ExtrasPage(); else if (page_ == Fighters) FightersPage(); else NotesPage();
        Shift(0, 0, 1);
        if (card_ > 0) Card();
        Block(false);
        if (ask_) Ask();
    }
    void Turn(int page)
    {
        if (page == page_) return;
        from_ = page > page_ ? 1.f : -1.f;
        page_ = page;
        since_ = 0;
        bag_.speed += -34 * from_;
        message_.clear();
        if (page == Notes) { fresh_ = false; at_ = 0; }
        Focus(page == Home ? 1 : page == Extras ? 21 : page == Fighters ? 41 : 31);
        if (page == Fighters && all_.empty() && importer_ && !busy_) Work(ListThem);
        Play(Sound::Tag);
        Sparks(page == Home ? 580.f : page == Extras || page == Fighters ? 726.f : 892.f, 40, 16, page == Home ? kRed : kBlue);
    }
    bool Tab(int id, Box b, const std::wstring& t, bool on, uint32_t c) { return Button(id, b, t, on ? c == kRed ? stage::Look::Red : stage::Look::Blue : stage::Look::Quiet); }

    // The message inside the window that a new version is there; the same as the notification from Windows.
    void Card()
    {
        if (!posed_) card_ -= Dt();
        const float in = Ease(-302, card_ > .3f ? 1.f : 0.f, 10);
        const Box b = { 836 + 440 * (1 - (posed_ ? 1 : in)), 84, 412, 146 };
        Panel(b, kWarn, .98f);
        Text(Face::Panel, { b.x + 22, b.y + 14, 330, 30 }, L"UPDATE " + FromUtf8(up_.latest) + L" IS HERE", Rgb(kText), OneLine, 6);
        Text(Face::Small, { b.x + 22, b.y + 46, 370, 24 }, L"Your saved games and settings are kept.", Rgb(kDim), OneLine);
        if (Button(51, { b.x + 22, b.y + 84, 150, 44 }, L"UPDATE", stage::Look::Red, !busy_)) Update();
        if (Button(52, { b.x + 182, b.y + 84, 128, 44 }, L"WHAT'S NEW")) { card_ = 0; Turn(Notes); }
        if (Button(53, { b.x + 320, b.y + 84, 72, 44 }, L"LATER", stage::Look::Quiet)) card_ = .3f;
    }

    void HomePage()
    {
        Text(Face::Head, { 52, 104, 460, 44 }, L"GET READY", Rgb(kText), OneLine, 8);
        const bool busy = busy_ || !there_ || adding_;
        if (!busy) Glow(268, 212, 300, 90, Rgb(kRed, Calm() ? .3f : .26f + .14f * std::sin(Time() * 3)));
        if (Button(1, { 48, 160, 440, 104 }, L"PLAY", stage::Look::Red, !busy, Face::Play)) PlayGame();
        if (Button(10, { 48, 278, 440, 52 }, UpdateText(), HasUpdate() ? stage::Look::Blue : stage::Look::Quiet, there_ && !busy_ && up_.state != updater::State::Downloading)) Update();
        if (up_.state == updater::State::Downloading) Fill({ 50, 325, 436 * Ease(-303, float(up_.percent) / 100, 8), 4 }, Rgb(kBlue));

        const auto row = [&](int id, float y, uint32_t c, const std::wstring& title, const std::wstring& text, bool on) {
            const Box b = { 48, y, 440, 70 };
            const bool hit = Row(id, b, c, on);
            Text(Face::Panel, { b.x + 26, b.y + 8, 370, 30 }, title, Rgb(on ? kText : kOff), OneLine, 6);
            Text(Face::Small, { b.x + 26, b.y + 39, 370, 24 }, text, Rgb(kDim), OneLine);
            return hit;
        };
        if (row(11, 344, added_ ? kGood : kBlue, added_ ? L"IN YOUR STEAM LIBRARY" : adding_ ? L"ADDING TO STEAM\x2026" : L"ADD TO STEAM",
                added_ ? L"Start it from Steam or Big Picture too" : !steam_ ? ui::OnWine() ? L"On Linux, add the game in Steam itself" : L"Steam was not found on this PC" : L"Puts the game and its pictures in your library", there_ && steam_ && !added_ && !adding_))
        {
            if (steam::Runs()) { ask_ = AskSteam; Focus(901); }
            else AddToSteam(false);
        }
        const std::wstring v = notes_.empty() ? L"" : FromUtf8(notes_[0].version);
        if (row(12, 424, kBlue, L"PATCH NOTES", v.empty() ? L"What is new in each version" : L"What is new in version " + v, true)) { Turn(Notes); return; }
        static const wchar_t* const names[3] = { L"GAME FOLDER", L"SAVES", L"LOG" };
        static const float at[3] = { 48, 224, 360 }, wide[3] = { 166, 126, 128 };
        for (int i = 0; i < 3; ++i)
            if (Button(13 + i, { at[i], 508, wide[i], 48 }, names[i], stage::Look::Plain)) Open(i == 0 ? Root().wstring() : i == 1 ? UserData().wstring() : (UserData() / L"log.txt").wstring());

        bool bad = bad_;
        std::wstring t = message_;
        if (!there_) { t = L"The game was not found. Keep this launcher in the same folder as \"Tekken Tag Tournament 2.exe\"."; bad = true; }
        else if (t.empty() && busy_) { t = L"The game is being changed. PLAY is back when that is done."; bad = false; }
        else if (t.empty() && asked_ && up_.state == updater::State::Failed && !up_.download) { t = L"The update check did not work: " + FromUtf8(up_.error); bad = true; }
        Text(Face::Body, { 52, 572, 440, 72 }, t, Rgb(bad ? kBad : kGood));
        Hints(52, 664, { { L"A", L"Select" }, { L"LB", L"" }, { L"RB", L"Change page" } });
    }

    // --- patch notes: Markdown from the releases, as plain lines
    struct Part { Face face; std::wstring text; uint32_t color; float x, gap, y, h; bool dot; };
    static std::wstring Bare(std::wstring t)                                  // **bold**, `code`, [text](address)
    {
        for (size_t a; (a = t.find(L"](")) != std::wstring::npos;)
        {
            const size_t z = t.find(L')', a), o = t.rfind(L'[', a);
            if (z == std::wstring::npos || o == std::wstring::npos) break;
            t = t.substr(0, o) + t.substr(o + 1, a - o - 1) + t.substr(z + 1);
        }
        for (size_t a; (a = t.find(L"**")) != std::wstring::npos;) t.erase(a, 2);
        std::erase(t, L'`');
        return t;
    }
    void SetOut()
    {
        parts_.clear();
        const float wide = 676;
        float y = 0;
        const auto add = [&](Face f, const std::wstring& t, uint32_t c, float x, float gap, bool dot) {
            if (t.empty()) return;
            const float h = Tall(f, t, wide - x);
            y += gap;
            parts_.push_back({ f, t, c, x, gap, y, h, dot });
            y += h;
        };
        const std::string mine = updater::CurrentVersion();
        for (const updater::Note& n : notes_)
        {
            const bool newer = HasUpdate() && n.version == up_.latest;
            add(Face::Head, L"VERSION " + FromUtf8(n.version) + (newer ? L"   NEW" : n.version == mine ? L"   INSTALLED" : L""), newer ? kWarn : kText, 0, y > 0 ? 34.f : 0.f, false);
            std::wstring body = FromUtf8(n.body), line;
            for (size_t p = 0; p < body.size();)
            {
                const size_t e = (std::min)(body.find(L'\n', p), body.size());
                line = body.substr(p, e - p);
                p = e + 1;
                while (!line.empty() && iswspace(line.back())) line.pop_back();
                if (line.empty() || line.rfind(L"_Mirrored from", 0) == 0) continue;
                const size_t in = line.find_first_not_of(L" \t");
                line.erase(0, in);
                if (line[0] == L'#') { add(Face::Panel, Bare(line.substr(line.find_first_not_of(L"# "))), kText, 0, 18, false); continue; }
                const bool dot = line.rfind(L"- ", 0) == 0 || line.rfind(L"* ", 0) == 0;
                if (dot) line.erase(0, 2);
                const float x = 22 + (in > 1 ? 22.f : 0.f);
                if (line.rfind(L"**", 0) == 0)                                 // a bold start stands on a line of its own
                    if (const size_t z = line.find(L"**", 2); z != std::wstring::npos)
                    {
                        add(Face::Label, Bare(line.substr(0, z)), kText, x, 13, dot);
                        line.erase(0, z + 2);
                        line.erase(0, (std::min)(line.find_first_not_of(L" :"), line.size()));
                        add(Face::Body, Bare(line), kDim, x, 2, false);
                        continue;
                    }
                add(Face::Body, Bare(line), kDim, x, 11, dot);
            }
        }
        long_ = y;
    }
    void NotesPage()
    {
        const Box b = { 48, 104, 752, 484 }, in = { 76, 124, 700, 444 };
        Panel(b, kBlue);
        bool loading = false;
        if (!posed_)
        {
            std::vector<updater::Note> n = updater::Notes(&loading);
            if (n.size() != notes_.size() || (!n.empty() && n[0].version != notes_[0].version)) { notes_ = std::move(n); parts_.clear(); }
        }
        if (parts_.empty() || marked_ != HasUpdate()) { marked_ = HasUpdate(); SetOut(); }
        if (notes_.empty())
            Text(Face::Label, in, loading ? L"Loading\x2026" : L"The patch notes could not be loaded. Check your internet connection.", Rgb(kDim), stage::Center | stage::Middle);
        const float most = (std::max)(0.f, long_ - in.h);
        at_ = (std::min)((std::max)(at_ + Scroll(), 0.f), most);
        const float y0 = Calm() || posed_ ? at_ : Ease(-304, at_, 20);
        Clip(in);
        for (const Part& p : parts_)
        {
            const float y = in.y + p.y - y0;
            if (y > in.y + in.h || y + p.h < in.y) continue;
            if (p.dot) Slant({ in.x + p.x - 16, y + (p.face == Face::Label ? 10 : 8), 8, 8 }, 3, Rgb(kBlue));
            Text(p.face, { in.x + p.x, y, 676 - p.x, p.h + 4 }, p.text, Rgb(p.color));
        }
        Unclip();
        if (most > 0)
        {
            const float size = (std::max)(44.f, in.h * in.h / long_);
            Fill({ 784, in.y, 4, in.h }, Rgb(kLine, .5f));
            Fill({ 784, in.y + (in.h - size) * y0 / most, 4, size }, Rgb(kBlue));
        }
        if (Button(31, { 48, 604, 330, 50 }, UpdateText(), HasUpdate() ? stage::Look::Blue : stage::Look::Quiet, there_ && !busy_ && up_.state != updater::State::Downloading)) Update();
        if (Button(32, { 394, 604, 220, 50 }, L"ALL RELEASES", stage::Look::Plain)) Open(std::wstring(kProject) + L"/releases");
        if (!message_.empty()) Text(Face::Small, { 630, 604, 330, 50 }, message_, Rgb(bad_ ? kBad : kGood), stage::Middle);
        Hints(52, 668, { { L"RS", L"Scroll" }, { L"A", L"Select" }, { L"B", L"Back" }, { L"LB", L"" }, { L"RB", L"Change page" } });
        if (Back()) Turn(Home);
    }

    void ExtrasPage()
    {
        const Box b = { 48, 112, 752, 470 };
        Panel(b, kBlue);
        Text(Face::Head, { 76, 130, 690, 42 }, L"WII U COSTUMES", Rgb(kText), OneLine, 8);
        Text(Face::Body, { 76, 180, 690, 80 }, L"Adds the Nintendo costumes from your own copy of Tekken Tag Tournament 2: Wii U Edition. 53 fighters get one. Online, players without them see the normal costume.", Rgb(kDim));
        const Box zone = { 76, 272, 696, 176 };
        const Color fill = Rgb(0x0A0E16, .8f), line = Rgb(kBlue, .5f);
        Cut(zone, 14, &fill, &line, 1.5f);
        if (busy_)
        {
            const float p = removing_ ? -1.f : Ease(-310, float(s_->percent) / 100, 8);
            Text(Face::Label, { 104, 296, 640, 32 }, removing_ ? L"Restoring the original files\x2026" : Utf16(s_->what[0] ? s_->what : "Waiting for permission") + L"\x2026", Rgb(kText), OneLine);
            Meter({ 104, 346, 632, 28 }, p, kBlueDeep, kBlue);
            if (!removing_) Text(Face::Panel, { 104, 390, 632, 32 }, std::to_wstring(int(p * 100 + .5f)) + L"%", Rgb(kText), stage::Right | OneLine, 6);
        }
        else
        {
            const bool say = !message_.empty() || !there_;
            const std::wstring t = !there_ ? L"The game was not found. Keep this launcher in the same folder as \"Tekken Tag Tournament 2.exe\"." : say ? message_
                : installed_ ? L"Installed. Choose a fighter: the costume is the last one in their list." : L"Drop your .wua file here";
            const bool big = !say && !installed_;
            Text(big ? Face::Panel : Face::Label, { 104, 290, 640, big ? 80.f : 130.f }, t, Rgb(!there_ || (say && bad_) ? kBad : installed_ || say ? kGood : kText), stage::Center | stage::Middle);
            if (big) Text(Face::Small, { 104, 376, 640, 50 }, L"or choose it below. A .wux file will not work: convert it to .wua in Cemu first (Title Manager).", Rgb(kDim), stage::Center);
        }
        if (busy_) { if (!removing_ && Button(22, { 76, 508, 200, 52 }, L"STOP")) InterlockedExchange(&s_->stop, 1); }
        else
        {
            if (Button(21, { 76, 508, 300, 52 }, installed_ ? L"INSTALL AGAIN\x2026" : L"CHOOSE YOUR .WUA FILE\x2026", installed_ ? stage::Look::Plain : stage::Look::Blue, there_)) Choose();
            if (installed_ && Button(23, { 392, 508, 160, 52 }, L"REMOVE", stage::Look::Quiet)) { ask_ = AskRemove; Focus(901); }
        }
        if (importer_ && Button(26, { 48, 606, 300, 50 }, L"TEKKEN 7 + 8 FIGHTERS", stage::Look::Blue)) { Turn(Fighters); return; }
        const float x = importer_ ? 364.f : 48.f, w = importer_ ? 210.f : 240.f;
        if (Button(24, { x, 606, w, 50 }, L"ONLINE RATINGS", stage::Look::Plain)) Open(kRatings);
        if (Button(25, { x + w + 16, 606, w, 50 }, L"PROJECT PAGE", stage::Look::Plain)) Open(kProject);
        Hints(importer_ ? 52.f : 560.f, importer_ ? 668.f : 617.f, { { L"A", L"Select" }, { L"B", L"Back" } });
        if (Back()) Turn(Home);
    }
    void FightersPage()
    {
        const Box b = { 48, 104, 752, 484 };
        Panel(b, kBlue);
        Text(Face::Head, { 76, 116, 690, 42 }, L"TEKKEN 7 + 8 FIGHTERS", Rgb(kText), OneLine, 8);
        const bool saved = std::any_of(all_.begin(), all_.end(), [](const fighters::Fighter& f) { return f.ready; });
        int chosen = 0;
        for (size_t i = 0; i < all_.size(); ++i) chosen += want_[i] && all_[i].ready;
        Text(Face::Small, { 76, 156, 696, 24 }, L"Made on this PC from your own Tekken 7 and Tekken 8. DLC needs its DLC. * = not tried yet.", Rgb(kDim), OneLine);
        // three lists: who TTT2 does not have, and its own fighters as they are in Tekken 7 and in Tekken 8
        static const wchar_t* const tabs[] = { L"NEW FIGHTERS", L"TEKKEN 7 VERSIONS", L"TEKKEN 8 VERSIONS" };
        for (int t = 0; t < 3; ++t)
            if (Button(60 + t, { 76 + 190 * float(t), 184, 182, 32 }, tabs[t], t == list_ ? stage::Look::Blue : stage::Look::Quiet)) list_ = t;
        const auto listed = [&](const fighters::Fighter& f) { return list_ == (!f.version ? 0 : f.game == L"Tekken 8" ? 2 : 1); };
        bool every = true, any = false;
        for (size_t i = 0; i < all_.size(); ++i) if (listed(all_[i]) && all_[i].ready) { any = true; every = every && want_[i]; }
        if (Button(63, { 650, 184, 122, 32 }, any && every ? L"NONE" : L"ALL", stage::Look::Plain, any && !busy_))
            for (size_t i = 0; i < all_.size(); ++i) if (listed(all_[i]) && all_[i].ready) want_[i] = !every;
        const float y0 = 224, high = 30;
        int at = 0;
        for (size_t i = 0; i < all_.size(); ++i)
        {
            const fighters::Fighter& f = all_[i];
            if (!listed(f)) continue;
            bool want = want_[i] && f.ready;
            const float wide = list_ ? 175.f : 234.f;
            const Box c = { 76 + wide * float(at / 9), y0 + high * float(at % 9), wide - 4, 28 };
            ++at;
            if (Check(100 + int(i), c, f.title + (f.version ? L"" : f.game == L"Tekken 8" ? L"  8" : L"  7") + (f.tested ? L"" : L" *"), want, f.ready && !busy_)) want_[i] = want;
        }
        const Box line = { 76, 502, 696, 76 };
        if (busy_)
        {
            const float p = job_ == ListThem || removing_ ? -1.f : Ease(-311, float(s_->percent) / 100, 8);
            Text(Face::Label, { line.x, line.y, line.w, 30 }, Utf16(s_->what[0] ? s_->what : "One moment") + L"\x2026", Rgb(kText), OneLine);
            Meter({ line.x, line.y + 36, line.w, 24 }, p, kBlueDeep, kBlue);
        }
        else
        {
            const std::wstring t = !message_.empty() ? message_ : all_.empty() ? L"Tekken 7 and Tekken 8 were not looked for yet."
                : !saved ? L"First their moves have to be read from your running games. That takes about 3 minutes."
                : old_ ? std::to_wstring(in_.size()) + L" added by an older version. UPDATE THEM puts them in again (about a minute): online needs that."
                : !in_.empty() ? std::to_wstring(in_.size()) + L" added. Online, a room plays with the fighters all its players have: the others rest there."
                : std::to_wstring(chosen) + L" chosen." + (chosen > 30 ? L" That many take hours to make and about " + std::to_wstring(chosen / 4) + L" GB." : L"");
            Text(Face::Body, line, t, Rgb(!message_.empty() ? bad_ ? kBad : kGood : kText), stage::Middle);
        }
        if (busy_) { if (!removing_ && !worker_ && Button(43, { 48, 604, 200, 50 }, L"STOP")) stopWork_ = true; }
        else
        {
            if (old_)
            {
                if (Button(41, { 48, 604, 260, 50 }, L"UPDATE THEM", stage::Look::Blue))
                {
                    std::wstring codes;
                    for (const std::string& c : in_) codes += (codes.empty() ? L"" : L",") + std::wstring(c.begin(), c.end());
                    Start(L"fighters", codes);
                }
            }
            else if (saved) { if (Button(41, { 48, 604, 260, 50 }, in_.empty() ? L"ADD THEM" : L"CHANGE THE SET", stage::Look::Blue, chosen > 0)) Work(MakeThem); }
            else if (Button(41, { 48, 604, 260, 50 }, L"READ MY GAMES\x2026", stage::Look::Blue, !all_.empty())) { ask_ = AskSave; Focus(901); }
            if (saved && Button(42, { 324, 604, 230, 50 }, L"READ AGAIN\x2026", stage::Look::Quiet)) { ask_ = AskSave; Focus(901); }
            if (!in_.empty() && Button(44, { 570, 604, 230, 50 }, L"REMOVE THEM", stage::Look::Quiet)) { ask_ = AskTake; Focus(901); }
        }
        Hints(52, 668, { { L"A", L"Select" }, { L"B", L"Back" } });
        if (Back()) Turn(Extras);
    }
    void Ask()
    {
        struct Question { const wchar_t *title, *text, *no, *yes; float high; int back; };
        static const Question all[] = { {},
            { L"REMOVE THE COSTUMES?", L"The original game files are put back. Your .wua file and your saved games are not touched.", L"KEEP THEM", L"REMOVE", 236, 21 },
            { L"RESTART STEAM?", L"Steam only sees new games when it starts. It is closed, the game is added, and Steam starts again. Close any game running in Steam first.", L"NOT NOW", L"RESTART AND ADD", 236, 11 },
            { L"READ YOUR GAMES?", L"Close Steam first. The launcher then starts Steam, Tekken 8 and Tekken 7 by itself, reads the fighters' moves, and closes them again. It takes about 3 minutes; do not press anything in their windows.\n\n"
                                   L"For that time Windows blocks Steam and both games from the internet, so nothing goes online. Windows asks for your permission. The block is removed at the end, also when something goes wrong.", L"NOT NOW", L"BLOCK AND READ", 380, 41 },
            { L"REMOVE THE FIGHTERS?", L"They are taken out of the game. Their files stay on this PC, so adding them again is quick.", L"KEEP THEM", L"REMOVE", 236, 41 } };
        const Question& q = all[ask_];
        Fill({ 0, 0, 1280, 720 }, Rgb(0x000000, .72f));
        const Box b = { 340, 358 - q.high / 2, 600, q.high };
        Panel(b, kBlue, .98f);
        Text(Face::Head, { b.x + 32, b.y + 24, b.w - 64, 40 }, q.title, Rgb(kText), OneLine, 8);
        Text(Face::Body, { b.x + 32, b.y + 78, b.w - 64, b.h - 160 }, q.text, Rgb(kDim));
        const float y = b.y + b.h - 72;
        const bool no = Button(901, { b.x + 32, y, 256, 50 }, q.no), yes = Button(902, { b.x + 312, y, 256, 50 }, q.yes, stage::Look::Blue);
        const int was = ask_;
        if (yes || no || Back()) { ask_ = NoAsk; Focus(q.back); }
        if (!yes) return;
        if (was == AskSteam) AddToSteam(true);
        else if (was == AskRemove) Start(L"remove", L"");
        else if (was == AskTake) Start(L"nofighters", L"");
        else if (steam::Runs()) { Say(L"Steam is still running. Close it (Steam menu, Exit), then try again.", true); Play(Sound::Bad); }
        else Work(SaveMoves);
    }

    Shared* s_;
    HANDLE worker_ = nullptr;
    bool there_ = false, installed_ = false, busy_ = false, removing_ = false, bad_ = false, closing_ = false, posed_ = false, muted_ = false;
    int page_ = Home, ask_ = NoAsk;
    updater::Status up_;                                                      // the look for a new version
    std::string told_;
    bool asked_ = false, fresh_ = false, marked_ = false;
    float card_ = 0, ask4_ = 1800;
    std::vector<updater::Note> notes_;                                        // the patch notes, their lines, and how far they are scrolled
    std::vector<Part> parts_;
    float long_ = 0, at_ = 0, from_ = 1;
    bool steam_ = false, added_ = false, adding_ = false;                      // Steam: installed, has the game, being done
    std::thread steamWork_;
    std::atomic<bool> steamDone_ = false;
    std::wstring steamError_;
    std::vector<fighters::Fighter> all_, found_;                               // the fighters the importer knows; found_ is the thread's
    int list_ = 0;                                                            // the shown tab of the fighters' page
    std::vector<char> want_;
    std::vector<std::string> in_;                                              // the codes of those in the game
    bool old_ = false;                                                         // they were put in by an older importer (fighters::OldList)
    std::wstring set_, what_;
    bool importer_ = false, workOk_ = false;
    Job job_ = NoJob;
    std::thread work_, look2_;
    std::atomic<bool> workDone_ = false, stopWork_ = false, leftover_ = false;
    std::string workError_;
    std::wstring message_;
    Swing bag_;
    float since_ = 0, look_ = 0;
};
} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int)
{
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 4 && !wcscmp(argv[1], L"--worker")) return Worker(wcstoul(argv[2], nullptr, 10), argv[3], argc > 4 ? argv[4] : L"", argc > 5 ? argv[5] : L"");
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HANDLE block = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), BlockName(GetCurrentProcessId()).c_str());
    Shared* s = block ? static_cast<Shared*>(MapViewOfFile(block, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    if (!s) return 1;
    Launcher w(s);
    if (argc >= 3 && !wcscmp(argv[1], L"--shot"))
    {
        w.Pose(argc > 3 ? argv[3] : L"play");
        return w.Shot(argv[2], argc > 4 ? float(_wtof(argv[4])) : 1.f) ? 0 : 1;
    }
    if (w.Run(inst, L"TTT2 Launcher", 1)) return 0;
    MessageBoxW(nullptr, L"The launcher's window could not be opened (Direct2D is missing). Start \"Tekken Tag Tournament 2.exe\" instead.", L"TTT2 Launcher", MB_ICONERROR);
    return 1;
}
