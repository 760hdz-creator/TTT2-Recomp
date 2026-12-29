// TTT2 Launcher: starts the game and sets up what does not fit in its menus. For now that is the Wii U version's
// costumes (wiiu_import.h). The game's own exe starts without it as before. The window is ui/stage_ui.h, shared with the installer.
//
// The game folder is usually under Program Files, so the work is done by a second copy of this program
// ("--worker <pid> import|remove [file]"), started as administrator only when the folder cannot be written. It always
// works on the folder beside itself, and reports through a shared block of memory named after the window's process.
//   --shot <file.png> [play|hit|extras|installed|working|error|confirm] [seconds]   draws a page into a file (tests)
//   TTT2_LAUNCHER_ROOT=<folder>                         instead of the launcher's own folder (tests; not as administrator)
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <filesystem>
#include <string>
#include "ui/stage_ids.h"
#include "ui/stage_ui.h"
#include "wiiu_import.h"

namespace {
namespace fs = std::filesystem;
constexpr wchar_t kGameExe[] = L"Tekken Tag Tournament 2.exe";

struct Shared { volatile LONG percent, stop, done, ok, suits; char what[96], error[256]; };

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

int Worker(DWORD owner, const std::wstring& what, const std::wstring& file)
{
    HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, BlockName(owner).c_str());
    Shared* s = m ? static_cast<Shared*>(MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    if (!s) return 2;
    HANDLE window = OpenProcess(SYNCHRONIZE, FALSE, owner);     // the window gone: stop
    wiiu::Result r;
    if (GameRuns()) r.error = "Close the game first.";
    else if (what == L"remove") r = wiiu::Remove(Game());
    else r = wiiu::Import(file, Game(), [&](int percent, const std::string& step) {
        strncpy_s(s->what, step.c_str(), _TRUNCATE);
        s->percent = percent;
        return !s->stop && !(window && WaitForSingleObject(window, 0) == WAIT_OBJECT_0);
    });
    strncpy_s(s->error, r.error.c_str(), _TRUNCATE);
    s->suits = r.suits;
    s->ok = r.ok;
    MemoryBarrier();
    s->done = 1;
    return r.ok ? 0 : 1;
}

using namespace stage;
constexpr wchar_t kProject[] = L"https://git.8gramlabs.com/8gramlabs/TTT2-Recomp", kRatings[] = L"https://ranked.8gramlabs.com";

fs::path UserData()
{
    PWSTR p = nullptr;
    fs::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) out = fs::path(p) / L"TTT2Recomp";
    CoTaskMemFree(p);
    return out;
}

class Launcher final : public App
{
public:
    explicit Launcher(Shared* s) : s_(s)
    {
        Mute(GetPrivateProfileIntW(L"Launcher", L"Mute", 0, Ini().c_str()) != 0);
        muted_ = Muted();
    }
    void Pose(const std::wstring& p)                                          // --shot
    {
        posed_ = true;
        there_ = true;
        extras_ = p != L"play" && p != L"hit";
        if (p == L"hit") { bag_.speed = 62; bag_.hits = 7; bag_.quiet = 0; }
        installed_ = p == L"installed" || p == L"confirm";
        asking_ = p == L"confirm";
        if (p == L"working") { busy_ = true; s_->percent = 62; strcpy_s(s_->what, "Converting the costumes"); }
        if (p == L"error") Say(L"This is not Tekken Tag Tournament 2: Wii U Edition.", true);
    }

private:
    static std::wstring Ini() { return (UserData() / L"launcher.ini").wstring(); }
    void Say(const std::wstring& m, bool bad) { message_ = m; bad_ = bad; }
    void Look()
    {
        if (posed_) return;
        there_ = GameThere();
        installed_ = there_ && wiiu::Installed(Game());
    }
    void Started() override { Look(); Focus(1); }
    bool MayClose() override
    {
        if (!worker_) return true;
        InterlockedExchange(&s_->stop, 1);                                    // ends with the work
        closing_ = true;
        ShowWindow(Window(), SW_HIDE);
        return false;
    }
    void Dropped(const std::vector<std::wstring>& f) override
    {
        if (worker_ || !there_ || f.empty() || asking_) return;
        extras_ = true;
        if (fs::path(f[0]).extension() == L".wua") Start(L"import", f[0]);
        else Say(L"Drop a .wua file here. A .wux file has to be converted to .wua in Cemu first (Title Manager).", true);
    }

    void Start(const std::wstring& what, const std::wstring& file)
    {
        if (GameRuns()) { Say(L"Close the game first.", true); return; }
        *s_ = Shared{};
        removing_ = what == L"remove";
        const std::wstring exe = Self().wstring(), args = L"--worker " + std::to_wstring(GetCurrentProcessId()) + L" " + what + (file.empty() ? L"" : L" \"" + file + L"\"");
        SHELLEXECUTEINFOW x{ sizeof(x) };
        x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        x.hwnd = Window();
        x.lpVerb = CanWrite() ? L"open" : L"runas";
        x.lpFile = exe.c_str();
        x.lpParameters = args.c_str();
        x.nShow = SW_HIDE;
        if (!ShellExecuteExW(&x) || !x.hProcess)
        {
            Say(GetLastError() == ERROR_CANCELLED ? L"Windows needs your permission to change the game folder." : L"The work could not be started.", true);
            return;
        }
        worker_ = x.hProcess;
        busy_ = true;
        message_.clear();
    }
    void Watch()
    {
        if (!worker_ || WaitForSingleObject(worker_, 0) != WAIT_OBJECT_0) return;                 // files are closed once it ended
        CloseHandle(worker_);
        worker_ = nullptr;
        busy_ = false;
        if (closing_) { Quit(); return; }
        Look();
        if (!s_->done) Say(L"The work ended unexpectedly. Try again.", true);
        else if (!s_->ok) Say(Utf16(s_->error), true);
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
        if (Muted() != muted_)
        {
            muted_ = Muted();
            std::error_code e;
            fs::create_directories(UserData(), e);
            WritePrivateProfileStringW(L"Launcher", L"Mute", muted_ ? L"1" : L"0", Ini().c_str());
        }
        if ((look_ -= Dt()) <= 0) { look_ = 2; if (!busy_) Look(); }
        const float side = Ease(-300, extras_ ? 1.f : -1.f, 9);
        Backdrop(IDR_ART_ARENA, side);
        Block(asking_);
        const int tag = Tag();
        if (tag && extras_ != (tag > 0)) Swap(tag > 0);
        const float h = 760, w = h * Shape(IDR_ART_BAG), x = 940 + 80 * side;       // the bag makes room for the wider page
        Bag(bag_, { x - w / 2, -66, w, h }, IDR_ART_BAG, IdBag);
        Header(IDR_ART_LOGO, L"Version " TTT2_VERSION_STR);
        if (Tab(2, 524, Pad() ? L"LB   PLAY" : L"Q   PLAY", !extras_, kRed)) Swap(false);
        if (Tab(3, 684, Pad() ? L"EXTRAS   RB" : L"EXTRAS   E", extras_, kBlue)) Swap(true);
        since_ += Dt();
        const float in = Calm() || posed_ ? 1 : 1 - std::pow(1 - (std::min)(1.f, since_ / .2f), 3.f);
        Shift((extras_ ? 24.f : -24.f) * (1 - in), 0, in);
        if (extras_) Extras(); else Home();
        Shift(0, 0, 1);
        Block(false);
        if (asking_) Ask();
    }
    void Swap(bool extras)
    {
        if (extras == extras_) return;
        extras_ = extras;
        since_ = 0;
        bag_.speed += extras ? -34.f : 34.f;
        message_.clear();
        Focus(extras ? 21 : 1);
        Play(Sound::Tag);
        Sparks(extras ? 760.f : 604.f, 40, 16, extras ? kBlue : kRed);
    }
    bool Tab(int id, float x, const std::wstring& t, bool on, uint32_t c)
    {
        const bool hit = Button(id, { x, 20, 148, 42 }, t, on ? c == kRed ? stage::Look::Red : stage::Look::Blue : stage::Look::Quiet);
        return hit;
    }

    void Home()
    {
        Text(Face::Head, { 52, 104, 460, 44 }, L"GET READY", Rgb(kText), OneLine, 8);
        const bool busy = busy_ || !there_;
        if (!busy) Glow(268, 212, 300, 90, Rgb(kRed, Calm() ? .3f : .26f + .14f * std::sin(Time() * 3)));
        if (Button(1, { 48, 160, 440, 104 }, L"PLAY", stage::Look::Red, !busy, Face::Play)) PlayGame();
        static const struct { const wchar_t *title, *text; } rows[3] = { { L"GAME FOLDER", L"Where the game is installed" }, { L"SAVED GAMES", L"Saves, profiles and settings" }, { L"LOG", L"What the game wrote the last time it ran" } };
        for (int i = 0; i < 3; ++i)
        {
            const Box b = { 48, 288 + 84.f * float(i), 440, 72 };
            if (Row(11 + i, b, kRed)) Open(i == 0 ? Root().wstring() : i == 1 ? UserData().wstring() : (UserData() / L"log.txt").wstring());
            Text(Face::Panel, { b.x + 26, b.y + 9, 390, 30 }, rows[i].title, Rgb(kText), OneLine, 6);
            Text(Face::Small, { b.x + 26, b.y + 40, 390, 24 }, rows[i].text, Rgb(kDim), OneLine);
        }
        std::wstring t = !there_ ? L"The game was not found. Keep this launcher in the same folder as \"Tekken Tag Tournament 2.exe\"."
                       : !message_.empty() ? message_ : busy_ ? L"The costumes are being installed. PLAY is back when that is done." : L"";
        Text(Face::Body, { 52, 556, 440, 60 }, t, Rgb(!there_ || bad_ ? kBad : kWarn));
        Text(Face::Small, { 52, 660, 700, 24 }, Pad() ? L"A  select     LB / RB  change page" : L"Enter  select     Q / E  change page", Rgb(kDim), OneLine);
    }
    void Extras()
    {
        const Box b = { 48, 112, 752, 470 };
        Panel(b, kBlue);
        Text(Face::Head, { 76, 130, 690, 42 }, L"WII U COSTUMES", Rgb(kText), OneLine, 8);
        Text(Face::Body, { 76, 180, 690, 80 }, L"Adds the Nintendo costumes from your own copy of Tekken Tag Tournament 2: Wii U Edition. 53 fighters get one. They are for "
             L"offline play: online, everyone wears the normal costumes.", Rgb(kDim));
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
            if (installed_ && Button(23, { 392, 508, 160, 52 }, L"REMOVE", stage::Look::Quiet)) { asking_ = true; Focus(901); }
        }
        if (Button(24, { 48, 606, 240, 50 }, L"ONLINE RATINGS", stage::Look::Plain)) Open(kRatings);
        if (Button(25, { 304, 606, 240, 50 }, L"PROJECT PAGE", stage::Look::Plain)) Open(kProject);
        if (Back()) Swap(false);
    }
    void Ask()
    {
        Fill({ 0, 0, 1280, 720 }, Rgb(0x000000, .72f));
        const Box b = { 340, 240, 600, 230 };
        Panel(b, kBlue, .98f);
        Text(Face::Head, { b.x + 32, b.y + 24, b.w - 64, 40 }, L"REMOVE THE COSTUMES?", Rgb(kText), OneLine, 8);
        Text(Face::Body, { b.x + 32, b.y + 78, b.w - 64, 60 }, L"The original game files are put back. Your .wua file and your saved games are not touched.", Rgb(kDim));
        const bool no = Button(901, { b.x + 32, b.y + 158, 256, 50 }, L"KEEP THEM"), yes = Button(902, { b.x + 312, b.y + 158, 256, 50 }, L"REMOVE", stage::Look::Blue);
        if (yes || no || Back()) { asking_ = false; Focus(21); }
        if (yes) Start(L"remove", L"");
    }

    Shared* s_;
    HANDLE worker_ = nullptr;
    bool extras_ = false, there_ = false, installed_ = false, busy_ = false, removing_ = false, bad_ = false, closing_ = false, asking_ = false, posed_ = false, muted_ = false;
    std::wstring message_;
    Swing bag_;
    float since_ = 0, look_ = 0;
};
} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int)
{
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 4 && !wcscmp(argv[1], L"--worker")) return Worker(wcstoul(argv[2], nullptr, 10), argv[3], argc > 4 ? argv[4] : L"");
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
