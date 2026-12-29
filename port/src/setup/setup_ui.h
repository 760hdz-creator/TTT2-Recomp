// The installer's window (included once, by setup_main.cpp, after the install, update and uninstall code it starts).
// Pages: Home (a copy is installed already) or Setup (four slots) -> Work (progress, Impact Training) -> Done / Failed;
// Remove -> Removing -> Removed in uninstall.exe.
//   --demo [uninstall]                 every page works and nothing is read, written or removed (to try the window)
//   <files...> [--to <folder>]          the disc image, title update and DLC, as if dropped on the window
//   --shot <file.png> <page> [seconds] home setup ready bad confirm work train done failed remove removed
#pragma once
#include "ui/stage_ids.h"
#include "ui/stage_ui.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

namespace {
using namespace stage;

class SetupWindow final : public App {
public:
    enum class Page { Home, Setup, Work, Done, Failed, Remove, Removing, Removed };
    explicit SetupWindow(bool uninstall, bool demo) : page_(uninstall ? Page::Remove : Page::Home), demo_(demo) {
        const std::wstring pf = KnownDir(FOLDERID_ProgramFiles);
        SetPath(Where, demo ? std::wstring(L"D:\\Games\\") + kFolderName : pf + L"\\" + kFolderName);
        if (uninstall) return;
        existing_ = demo ? L"" : ExistingInstall();
        have_ = existing_.empty() ? L"" : RegString(L"DisplayVersion");
        if (existing_.empty()) page_ = Page::Setup;
        else SetPath(Where, existing_);
    }
    ~SetupWindow() override {
        InterlockedExchange(&g_job.cancel, 1);
        SetEvent(answered_);
        if (work_.joinable()) work_.join();
        CloseHandle(answered_);
    }
    // Files given to the program (dropped on its icon), and `--to <folder>`.
    void Given(const std::vector<std::wstring>& files, const std::wstring& to) {
        if (page_ == Page::Remove || (files.empty() && to.empty())) return;
        page_ = Page::Setup;
        if (!to.empty()) SetPath(Where, to);
        Dropped(files);
    }
    void Pose(const std::wstring& p) {                                      // --shot
        demo_ = true;
        posed_ = true;
        const auto fill = [&] {
            slot_[Disc] = { L"D:\\Games\\Discs\\Tekken Tag Tournament 2.iso", Ok, L"Tekken Tag Tournament 2 (USA, Europe)" };
            slot_[Title] = { L"D:\\Games\\Discs\\TU_174Q22P_0000008000000.00000000000O2", Ok, L"Title Update 3, version 0.0.3.2" };
        };
        if (p == L"home") { page_ = Page::Home; existing_ = std::wstring(L"D:\\Games\\") + kFolderName; have_ = L"0.2.26"; }
        if (p == L"ready") fill();
        if (p == L"bad") { fill(); slot_[Title].state = Bad; slot_[Title].note = L"That is the title update for game version 0.0.1.2. The port needs Title Update 3 (version 0.0.3.2, file name ending in \"O2\")."; }
        if (p == L"work" || p == L"train" || p == L"confirm") {
            page_ = Page::Work;
            g_job.pct = 47;
            g_job.status = L"Unpacking data017.bin\x2026";
            if (p == L"train") { train_ = { true }; train_.next = .3f; train_.combo = 7; train_.best = 7; train_.score = 1180; train_.pop = 1; train_.bag.angle = 6; }
            if (p == L"confirm") AskCancel();
        }
        if (p == L"done") page_ = Page::Done;
        if (p == L"failed") { page_ = Page::Failed; g_job.error = L"There is not enough free space on that drive. About 13.1 GB is needed."; }
        if (p == L"remove") page_ = Page::Remove;
        if (p == L"removed") page_ = Page::Removed;
    }
    bool Finished() const { return ok_; }

private:
    enum { Disc, Title, Dlc, Where };
    enum State { None, Checking, Ok, Bad };
    struct Slot { std::wstring path; State state = None; std::wstring note; int turn = 0; };
    struct Mail { std::mutex lock; std::vector<std::pair<int, Slot>> in; };      // what the checks found (they outlive a closed window)
    struct Ask { std::wstring title, text, yes, no; std::function<void()> act; };

    // ---------------------------------------------------------- the four slots

    static Slot Look(int which, const std::wstring& path) {
        Slot s{ path, Bad };
        std::string err;
        if (which == Disc) {
            XdvdfsImage img;
            std::vector<uint8_t> xex;
            if (!img.Open(path.c_str(), err)) { s.note = Widen(err); return s; }
            const IsoEntry* e = img.Find("Default.xex");
            if (!e || !img.ReadEntry(*e, xex)) { s.note = L"That disc image is not Tekken Tag Tournament 2 (no Default.xex)."; return s; }
            if (Sha1Hex(xex.data(), xex.size()) != kBaseXexSha1) { s.note = L"Not the Tekken Tag Tournament 2 (USA, Europe) disc this port was made for, or a damaged image."; return s; }
            s.state = Ok;
            s.note = L"Tekken Tag Tournament 2 (USA, Europe)";
        } else if (which == Title) {
            StfsPackage pkg;
            std::vector<uint8_t> xexp;
            if (!OpenTitleUpdate(path, pkg, xexp, s.note)) return s;
            s.state = Ok;
            s.note = L"Title Update 3, version 0.0.3.2";
        } else {
            int damaged = 0;
            const size_t n = FindDlc(path, &damaged).size();
            if (!n) { s.note = damaged ? L"The packages in that folder are damaged or incomplete." : L"No Tekken Tag Tournament 2 downloadable content was found there."; return s; }
            s.state = Ok;
            s.note = std::to_wstring(n) + (n == 1 ? L" package found" : L" packages found") + (damaged ? L", " + std::to_wstring(damaged) + L" damaged (left out)" : L"");
        }
        return s;
    }
    void SetPath(int which, const std::wstring& path) {
        Slot& s = slot_[which];
        s = { path, None, L"", s.turn + 1 };
        if (which == Where) {
            ULARGE_INTEGER room = {};
            wchar_t t[160];
            if (path.size() < 4 || path[1] != L':') { s.state = Bad; s.note = L"Choose a folder on a drive of this PC."; }
            else if (demo_ || !GetDiskFreeSpaceExW(path.substr(0, 3).c_str(), &room, nullptr, nullptr)) { s.state = demo_ ? Ok : Bad; s.note = demo_ ? L"412 GB free, about 13 GB needed" : L"That drive cannot be read."; }
            else {
                s.state = room.QuadPart >= 13200000000ull || LooksLikeInstall(path) ? Ok : Bad;
                swprintf_s(t, s.state == Ok ? L"%.0f GB free, about 13 GB needed" : L"Only %.1f GB free. About 13 GB is needed.", double(room.QuadPart) / 1e9);
                s.note = t;
            }
            return;
        }
        if (path.empty()) return;
        s.state = Checking;
        std::thread([mail = mail_, which, path, turn = s.turn, demo = demo_] {
            Slot r = demo ? Slot{ path, Ok, L"Accepted (demo)" } : Look(which, path);
            r.turn = turn;
            const std::lock_guard<std::mutex> l(mail->lock);
            mail->in.push_back({ which, std::move(r) });
        }).detach();
        // The title update often lies beside the disc image: look there before asking for it.
        if (which == Disc && slot_[Title].state != Ok && slot_[Title].state != Checking && !demo_) {
            const std::wstring dir = path.substr(0, path.find_last_of(L"\\/"));
            Quiet(Title, dir);
        }
    }
    // Checks a place the player did not name: only a hit is shown.
    void Quiet(int which, const std::wstring& path) {
        std::thread([mail = mail_, which, path, turn = slot_[which].turn] {
            Slot r = Look(which, path);
            if (r.state != Ok) return;
            r.turn = turn;
            const std::lock_guard<std::mutex> l(mail->lock);
            mail->in.push_back({ which, std::move(r) });
        }).detach();
    }
    void Read() {
        const std::lock_guard<std::mutex> l(mail_->lock);
        for (auto& [which, s] : mail_->in) {
            if (s.turn != slot_[which].turn) continue;                      // an older choice
            Slot& now = slot_[which];
            now = std::move(s);
            Play(now.state == Ok ? Sound::Good : Sound::Bad);
            if (now.state == Ok) Sparks(90, 186 + 102.f * float(which), 14, which == Dlc ? kBlue : kRed);
        }
        mail_->in.clear();
    }
    void Dropped(const std::vector<std::wstring>& files) override {
        if (page_ != Page::Setup || ask_.act) return;
        for (const std::wstring& f : files) {
            const DWORD attr = GetFileAttributesW(f.c_str());
            const bool dir = attr != INVALID_FILE_ATTRIBUTES && attr & FILE_ATTRIBUTE_DIRECTORY;
            const size_t dot = f.find_last_of(L'.');
            if (!dir && dot != std::wstring::npos && !_wcsicmp(f.c_str() + dot, L".iso")) SetPath(Disc, f);
            else if (dir) { Quiet(Title, f); Quiet(Dlc, f); }              // whichever of the two it holds
            else { const size_t slash = f.find_last_of(L'\\'); if (!_wcsnicmp(f.c_str() + slash + 1, L"TU_", 3)) SetPath(Title, f); else { Quiet(Title, f); Quiet(Dlc, f); } }
        }
    }
    void Pick(int which) {
        std::wstring p;
        const COMDLG_FILTERSPEC iso[] = { { L"Xbox 360 disc image (*.iso)", L"*.iso" }, { L"All files", L"*.*" } }, tu[] = { { L"Title update (TU_*)", L"TU_*" }, { L"All files", L"*.*" } };
        if (which == Disc) p = PickFile(Window(), L"Choose your Tekken Tag Tournament 2 disc image", iso, 2);
        if (which == Title) p = PickFile(Window(), L"Choose Title Update 3 (TU_174Q22P_0000008000000.00000000000O2)", tu, 2);
        if (which == Dlc) p = PickFolder(Window(), L"Choose the folder holding your Tekken Tag Tournament 2 downloadable content");
        if (which == Where) { p = PickFolder(Window(), L"Choose where to install the game"); if (!p.empty() && !LooksLikeInstall(p)) p += (p.back() == L'\\' ? L"" : L"\\") + std::wstring(kFolderName); }
        if (!p.empty()) SetPath(which, p);
    }

    // ---------------------------------------------------------- the work

    void Go(bool update, const std::wstring& dest) {
        if (work_.joinable()) work_.join();
        g_job.iso = slot_[Disc].path;
        g_job.tu = slot_[Title].path;
        g_job.dlc = slot_[Dlc].path;
        g_job.dlcOnly = !update && g_job.iso.empty() && g_job.tu.empty();
        g_job.dest = dest;
        g_job.scDesktop = desktop_;
        g_job.scStartMenu = startMenu_;
        g_job.cancel = 0;
        g_job.ok = false;
        g_job.error.clear();
        g_job.written.clear();
        g_job.askClose = [this] { needClose_ = true; WaitForSingleObject(answered_, INFINITE); return bool(closeIt_); };
        g_job.Set(0, L"Starting\x2026");
        updating_ = update;
        finished_ = false;
        shown_ = 0;
        train_ = {};
        clock_ = Time();
        page_ = Page::Work;
        Focus(0);
        work_ = std::thread([this, update] {
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            if (demo_) Pretend(update);
            else if (update) {
                const std::wstring old = ExistingInstall();
                if (RunUpdate(&g_job) && _wcsicmp(g_job.dest.c_str(), old.c_str()) && !_wcsicmp(RegString(L"InstallLocation").c_str(), g_job.dest.c_str()))
                    MakeShortcuts(&g_job);                                  // registered at a new place: the shortcuts go there too
            } else Install(&g_job);
            CoUninitialize();
            finished_ = true;
        });
    }
    static void Pretend(bool update) {
        const auto run = [](int from, int to, int ms, const std::function<std::wstring(int)>& say) {
            for (int i = from; i <= to; ++i) {
                for (int k = 0; k < ms / 20; ++k) { if (g_job.cancel) return false; Sleep(20); }
                g_job.Set(i, say(i));
            }
            return true;
        };
        const auto number = [](const wchar_t* t, int n) { wchar_t b[128]; swprintf_s(b, t, n); return std::wstring(b); };
        bool ok = update ? run(5, 99, 40, [](int i) { return std::wstring(i < 20 ? L"Checking the installed game\x2026" : i < 70 ? L"Writing the new version\x2026" : L"Replacing the game's files\x2026"); })
                         : run(1, 4, 400, [](int i) { return std::wstring(i < 2 ? L"Reading the disc image\x2026" : L"Applying Title Update 3 to the game\x2026"); }) &&
                           run(5, 81, 450, [&](int i) { return number(L"Unpacking data%03d.bin\x2026", (i - 5) * 54 / 76); }) &&
                           run(82, 91, 700, [&](int i) { return number(L"Preparing the game's shaders (one time, for smooth play): %d of 6371\x2026", (i - 82) * 700); }) &&
                           run(92, 97, 500, [&](int i) { return number(L"Preparing the graphics driver (one time, for smooth play): %d of 6371\x2026", (i - 92) * 1270); }) &&
                           run(98, 99, 300, [](int) { return std::wstring(L"Creating shortcuts\x2026"); });
        if (!ok) g_job.error = L"Installation cancelled.";
        g_job.ok = ok;
        if (ok) g_job.Set(100, L"Done.");
    }
    void AskCancel() {
        ask_ = { L"CANCEL THE INSTALLATION?", L"It is not complete. The files written so far are removed again; your disc image, title update and saved games are not touched.",
                 L"CANCEL INSTALLATION", L"KEEP INSTALLING", [this] { InterlockedExchange(&g_job.cancel, 1); stopping_ = true; train_.Stop(); } };
        Focus(901);
    }
    bool MayClose() override {
        if (page_ == Page::Work && !finished_) { if (!updating_ && !stopping_) AskCancel(); return false; }
        return page_ != Page::Removing;
    }
    void StartGame(const wchar_t* exe) {
        // Through Explorer, so the game runs as the user does from its shortcut - started from here directly it
        // inherited the installer's administrator rights (MEASURED 2026-10-21: an elevated game whose log and state
        // the unelevated user's tools could not read). Explorer is not the window in front, so this installer, which
        // is, lets the next program take the front: exclusive fullscreen waits for that.
        if (!demo_) {
            const std::wstring game = L"\"" + g_job.dest + L"\\" + exe + L"\"";
            AllowSetForegroundWindow(ASFW_ANY);
            ShellExecuteW(nullptr, L"open", L"explorer.exe", game.c_str(), g_job.dest.c_str(), SW_SHOWNORMAL);
        }
        Quit();
    }

    // ---------------------------------------------------------- the pages

    void Frame() override {
        Read();
        const float side = page_ == Page::Remove || page_ == Page::Removing || page_ == Page::Removed ? 1.f : page_ == Page::Work ? 0.f : -.4f;
        Backdrop(IDR_ART_ARENA, Ease(-300, side, 5));
        if (page_ != was_) { since_ = 0; was_ = page_; Play(Sound::Tag); }
        since_ += Dt();
        const bool asking = ask_.act != nullptr;
        Block(asking);
        const float in = Calm() || posed_ ? 1 : 1 - std::pow(1 - (std::min)(1.f, since_ / .22f), 3.f);
        Header(IDR_ART_LOGO, demo_ && !posed_ ? L"DEMO: nothing is installed" : L"Version " TTT2_VERSION_W);
        if (Pad()) Hints(52, 686, { { L"A", L"Select" }, { L"B", L"Back" } });
        if (page_ == Page::Work && Back() && !updating_ && !stopping_) AskCancel();
        Shift((1 - in) * 40, 0, in);
        switch (page_) {
        case Page::Home: HomePage(); break;
        case Page::Setup: SetupPage(); break;
        case Page::Work: WorkPage(); break;
        case Page::Done: DonePage(); break;
        case Page::Failed: FailedPage(); break;
        case Page::Remove: RemovePage(); break;
        case Page::Removing: RemovingPage(); break;
        case Page::Removed: RemovedPage(); break;
        }
        Shift(0, 0, 1);
        Block(false);
        if (needClose_.exchange(false)) {
            ask_ = { L"THE GAME IS STILL RUNNING", L"Maybe in the background with no window. Close it now and continue? A match or a save in progress is lost.",
                     L"CLOSE THE GAME", L"DO NOT UPDATE", [this] { closeIt_ = true; SetEvent(answered_); } };
            refuse_ = [this] { closeIt_ = false; SetEvent(answered_); };
            Focus(901);
        }
        if (asking) Dialog();
    }
    void Dialog() {
        Fill({ 0, 0, 1280, 720 }, Rgb(0x000000, .72f));
        const Box b = { 340, 230, 600, 250 };
        Panel(b, kRed, .98f);
        Text(Face::Head, { b.x + 32, b.y + 24, b.w - 64, 40 }, ask_.title, Rgb(kText), OneLine, 8);
        Text(Face::Body, { b.x + 32, b.y + 78, b.w - 64, 90 }, ask_.text, Rgb(kDim));
        const bool no = Button(901, { b.x + 32, b.y + 178, 256, 50 }, ask_.no), yes = Button(902, { b.x + 312, b.y + 178, 256, 50 }, ask_.yes, Look::Red);
        if (!yes && !no && !Back()) return;
        const Ask a = std::move(ask_);
        const auto refuse = std::move(refuse_);
        ask_ = {};
        refuse_ = nullptr;
        Focus(0);
        if (yes) a.act();
        else if (refuse) refuse();
    }
    void Heading(const std::wstring& t, const std::wstring& sub) {
        Text(Face::Head, { 52, 90, 1000, 40 }, t, Rgb(kText), OneLine, 8);
        const float w = Wide(Face::Head, t);
        Text(Face::Body, { 76 + w, 97, 1170 - w, 30 }, sub, Rgb(kDim), OneLine);
    }
    void Mark(State s, float x, float y) {
        if (s == Ok) { Disc_(x, y, kGood); Line(x - 4, y, x - 1, y + 4, Rgb(kBack), 2.2f); Line(x - 1, y + 4, x + 5, y - 4, Rgb(kBack), 2.2f); }
        else if (s == Bad) { Disc_(x, y, kBad); Line(x, y - 5, x, y + 1, Rgb(kBack), 2.4f); Line(x, y + 4, x, y + 6, Rgb(kBack), 2.4f); }
        else if (s == Checking) for (int i = 0; i < 3; ++i) App::Disc(x - 6 + 6 * float(i), y, 2.2f, Rgb(kWarn, .35f + .65f * (std::max)(0.f, std::sin(Time() * 7 - float(i)))));
        else Ring(x, y, 7, Rgb(kDim), 1.6f);
    }
    void Hang(float x, float foot) {                                          // the big bag, its chain from above the window
        const float h = foot + 60;
        Bag(bag_, { x - h * Shape(IDR_ART_BAG) / 2, -60, h * Shape(IDR_ART_BAG), h }, IDR_ART_BAG, IdBag);
    }
    void Disc_(float x, float y, uint32_t c) { App::Disc(x, y, 9, Rgb(c)); }

    void HomePage() {
        Heading(L"WELCOME BACK", L"The game is installed on this PC.");
        struct { int id; const wchar_t* title; const wchar_t* text; uint32_t c; } rows[] = {
            { 11, L"UPDATE TO VERSION " TTT2_VERSION_W, L"No disc image needed. Saved games, profiles and settings are kept.", kRed },
            { 12, L"FULL REINSTALL", L"Builds the game files again from your disc image and Title Update 3.", kBlue },
            { 13, L"UPDATE A COPY IN ANOTHER FOLDER", L"Choose the folder with your installed game files. No disc image needed.", kBlue },
            { 14, L"QUIT", L"Close the installer. Nothing changes.", kLine } };
        int hit = 0;
        for (int i = 0; i < 4; ++i) {
            const Box b = { 48, 146 + 104.f * float(i), 700, 92 };
            if (Row(rows[i].id, b, rows[i].c, true, i == 0)) hit = rows[i].id;
            Text(Face::Panel, { b.x + 28, b.y + 16, b.w - 50, 32 }, rows[i].title, Rgb(kText), OneLine, 6);
            Text(Face::Body, { b.x + 28, b.y + 50, b.w - 50, 28 }, rows[i].text, Rgb(kDim), OneLine);
        }
        Hang(1002, 640);
        Panel({ 772, 596, 460, 82 }, kBlue, .94f);
        Text(Face::Small, { 794, 606, 416, 22 }, have_.empty() ? L"Installed version unknown" : L"Installed: version " + have_, Rgb(kText), OneLine);
        Text(Face::Small, { 794, 629, 416, 42 }, existing_, Rgb(kDim));
        if (!Focused() && since_ < .1f) Focus(11);
        if (hit == 11) Go(true, existing_);
        if (hit == 12) page_ = Page::Setup;
        if (hit == 13) UpdateOther();
        if (hit == 14 || Back()) Quit();
    }
    void UpdateOther() {
        const std::wstring p = PickFolder(Window(), L"Choose the folder with your installed game files");
        if (!p.empty()) Go(true, p);
    }

    void SetupPage() {
        Heading(L"CHOOSE YOUR FILES", L"Browse, or drop them anywhere on this window.");
        static const struct { const wchar_t *title, *empty, *hint; uint32_t c; } what[4] = {
            { L"DISC IMAGE", L"Your Tekken Tag Tournament 2 disc, as an .iso file", L"Required", kRed },
            { L"TITLE UPDATE 3", L"The file named TU_174Q22P_0000008000000.00000000000O2", L"Required", kRed },
            { L"DLC", L"The folder with your downloadable content", L"Optional", kBlue },
            { L"INSTALL LOCATION", L"", L"", kBlue } };
        for (int i = 0; i < 4; ++i) {
            const Slot& s = slot_[i];
            const Box b = { 48, 140 + 102.f * float(i), 752, 92 }, r = { b.x, b.y, 632, b.h }, side = { b.x + 640, b.y, 112, b.h };
            const uint32_t c = s.state == Ok ? kGood : s.state == Bad ? kBad : what[i].c;
            const bool browse = Row(21 + i, r, c);
            wchar_t n[4];
            swprintf_s(n, L"%d", i + 1);
            Text(Face::Play, { r.x + 14, r.y + 8, 56, 74 }, n, Rgb(c, .85f), Center | Middle | OneLine, 10);
            Text(Face::Panel, { r.x + 82, r.y + 8, 530, 30 }, what[i].title, Rgb(kText), OneLine, 6);
            Text(Face::Small, { r.x + 82, r.y + 38, 534, 22 }, s.path.empty() ? what[i].empty : s.path, Rgb(s.path.empty() ? kDim : kText), OneLine);
            Mark(s.state, r.x + 91, r.y + 72);
            Text(Face::Small, { r.x + 108, r.y + 61, 512, 22 }, s.state == Checking ? L"Checking\x2026" : s.note.empty() ? what[i].hint : s.note, Rgb(s.state == Ok ? kGood : s.state == Bad ? kBad : kDim), OneLine);
            const bool clear = i == Dlc && !s.path.empty();
            if (Button(31 + i, side, clear ? L"CLEAR" : i == Title ? L"FOLDER" : i == Where ? L"CHANGE" : L"BROWSE")) {
                if (clear) SetPath(Dlc, L"");
                else if (i == Title) { const std::wstring p = PickFolder(Window(), L"Choose the folder holding Title Update 3"); if (!p.empty()) SetPath(Title, p); }
                else Pick(i);
            } else if (browse) Pick(i);
        }
        Panel({ 824, 140, 408, 398 }, kBlue);
        Text(Face::Panel, { 848, 156, 360, 30 }, L"OPTIONS", Rgb(kText), OneLine, 6);
        Check(41, { 844, 196, 364, 44 }, L"Create a desktop shortcut", desktop_);
        Check(42, { 844, 240, 364, 44 }, L"Create Start menu shortcuts", startMenu_);
        Line(848, 300, 1208, 300, Rgb(kLine), 1);
        Text(Face::Small, { 848, 314, 360, 90 }, L"The game files are built on this PC from your own copy. This installer carries no game data.\n\nSaved games are kept apart from the game folder.", Rgb(kDim));
        Text(Face::Small, { 848, 432, 360, 44 }, L"Installed the game before, and still have its folder?", Rgb(kDim));
        if (Button(43, { 848, 474, 360, 46 }, L"UPDATE AN INSTALLED COPY\x2026", Look::Quiet)) UpdateOther();

        const Slot &d = slot_[Disc], &t = slot_[Title], &x = slot_[Dlc], &w = slot_[Where];
        const bool extra = d.path.empty() && t.path.empty() && x.state == Ok;                  // downloadable content into an installed game
        const bool dlcFine = x.state == None || x.state == Ok, ready = ((d.state == Ok && t.state == Ok && dlcFine) || extra) && w.state == Ok;
        std::wstring say = ready ? extra ? L"Ready to add the DLC to the installed game." : L"Ready to install."
            : d.state == Checking || t.state == Checking || x.state == Checking ? L"Checking your files\x2026"
            : d.state == Bad ? d.note : t.state == Bad ? t.note : w.state == Bad ? w.note : x.state == Bad ? x.note + L" Choose another folder, or clear it."
            : d.state != Ok && t.state != Ok ? L"Next: choose your disc image and Title Update 3." : d.state != Ok ? L"Next: choose your disc image." : L"Next: choose Title Update 3.";
        const bool wrong = d.state == Bad || t.state == Bad || x.state == Bad || w.state == Bad;
        if (wrong) { Fill({ 48, 600, 752, 84 }, Rgb(kPanel, .92f)); Fill({ 48, 600, 4, 84 }, Rgb(kBad)); Text(Face::Body, { 68, 604, 716, 76 }, say, Rgb(kBad), Middle); }        // the whole reason: a slot has one line
        else Text(Face::Label, { 52, 624, 770, 36 }, say, Rgb(ready ? kGood : kWarn), Middle | OneLine);
        if (Button(44, { 844, 614, 164, 56 }, existing_.empty() ? L"QUIT" : L"BACK", Look::Quiet) || Back()) { if (existing_.empty()) Quit(); else page_ = Page::Home; }
        if (ready) Glow(1128, 642, 170, 60, Rgb(kRed, Calm() ? .3f : .28f + .14f * std::sin(Time() * 4)));
        if (Button(45, { 1024, 614, 208, 56 }, extra ? L"ADD DLC" : L"INSTALL", Look::Red, ready, Face::Panel)) Go(false, w.path);
    }

    void WorkPage() {
        int pct;
        std::wstring status;
        EnterCriticalSection(&g_job.lock);
        pct = g_job.pct;
        status = g_job.status;
        LeaveCriticalSection(&g_job.lock);
        if (finished_) {
            if (work_.joinable()) work_.join();
            stopping_ = false;
            ask_ = {};
            train_.Stop();
            ok_ = g_job.ok;
            page_ = g_job.ok ? Page::Done : Page::Failed;
            Focus(0);
            return;
        }
        shown_ = posed_ ? float(pct) : shown_ + (float(pct) - shown_) * (std::min)(1.f, Dt() * 6);
        Heading(updating_ ? L"UPDATING" : L"INSTALLING", stopping_ ? L"" : updating_ ? L"Your saved games and game files stay as they are." : L"You can keep using your PC.");
        Panel({ 48, 140, 752, 448 }, kRed);
        wchar_t t[32];
        swprintf_s(t, L"%d%%", int(shown_ + .5f));
        Text(Face::Huge, { 66, 140, 420, 150 }, t, Rgb(kText), Middle | OneLine, 10);
        const int secs = int(Time() - clock_);
        swprintf_s(t, L"Elapsed %d:%02d", secs / 60, secs % 60);
        Text(Face::Small, { 560, 170, 214, 24 }, posed_ ? L"Elapsed 0:48" : t, Rgb(kDim), Right | OneLine);
        Text(Face::Body, { 74, 290, 700, 28 }, stopping_ ? L"Stopping and removing the files written so far\x2026" : status, Rgb(stopping_ ? kWarn : kText), OneLine);
        Meter({ 74, 326, 690, 30 }, shown_ / 100, kRedDeep, kRed);
        static const struct { const wchar_t* name; int from, to; } full[5] = {
            { L"CHECK YOUR FILES", 0, 5 }, { L"COPY AND UNPACK THE GAME", 5, 82 }, { L"PREPARE SHADERS", 82, 92 }, { L"PREPARE THE GRAPHICS DRIVER", 92, 98 }, { L"SHORTCUTS AND FINISH", 98, 100 } },
            up[3] = { { L"CHECK THE INSTALLED GAME", 0, 20 }, { L"WRITE THE NEW VERSION", 20, 70 }, { L"REPLACE THE FILES", 70, 100 } };
        const auto* stage = updating_ ? up : full;
        for (int i = 0, n = updating_ ? 3 : 5; i < n; ++i) {
            const float y = 384 + 38.f * float(i);
            const bool done = pct >= stage[i].to, now = !done && pct >= stage[i].from;
            if (now) Shade({ 62, y - 4, 500, 34 }, Rgb(kRed, .26f), Rgb(kRed, 0));
            Mark(done ? Ok : now ? Checking : None, 86, y + 13);
            Text(Face::Label, { 110, y, 600, 28 }, stage[i].name, Rgb(done || now ? kText : kOff), Middle | OneLine, 6);
        }
        Train(train_, { 824, 140, 408, 448 }, IDR_ART_BAG, 60);
        if (!updating_ && Button(51, { 1024, 614, 208, 56 }, L"CANCEL", Look::Plain, !stopping_)) AskCancel();
    }

    void DonePage() {
        const float ko = posed_ ? 1.f : since_;
        Hang(1060, 690);
        if (since_ < .05f && !posed_) bag_.speed = 70;
        if (since_ < .05f && !posed_) { Play(Sound::Ko); for (int i = 0; i < 3; ++i) Sparks(430, 260, 50, i == 1 ? kBlue : i ? kWarn : kRed, 900); }
        const float grow = Calm() || posed_ ? 1.f : 1 + 1.6f * std::pow((std::max)(0.f, 1 - ko / .22f), 2.f);
        Glow(430, 236, 360, 150, Rgb(kRed, .30f));
        Text(Face::Huge, { 174, 134, 520, 150 }, L"K.O.", Rgb(0x000000, .7f), Center | Middle | OneLine, 10, grow);
        Text(Face::Huge, { 170, 130, 520, 150 }, L"K.O.", Rgb(kText), Center | Middle | OneLine, 10, grow);
        Panel({ 130, 300, 600, 250 }, kGood, .92f);
        Mark(Ok, 172, 340);
        const bool dlcOnly = g_job.dlcOnly && !updating_;
        Text(Face::Panel, { 194, 324, 510, 32 }, updating_ ? L"UPDATED TO VERSION " TTT2_VERSION_W : dlcOnly ? L"DLC INSTALLED" : L"INSTALLATION COMPLETE", Rgb(kText), OneLine, 6);
        std::wstring t = updating_ ? L"Your saved games, profiles and settings are as you left them." : L"Saved games, profiles and settings are kept in your user profile, so they survive an uninstall.";
        if (g_job.dlcInstalled && !updating_) t += L"\nDownloadable content installed: " + std::to_wstring(g_job.dlcInstalled) + (g_job.dlcInstalled == 1 ? L" package." : L" packages.");
        if (!g_job.dlcSkipped.empty() && !updating_) { t += L"\nLeft out, damaged (copy from your console again):"; for (const std::wstring& x : g_job.dlcSkipped) t += L"\n  " + x; }
        Text(Face::Small, { 162, 372, 540, 104 }, t, Rgb(kDim));
        if (Button(71, { 162, 482, 262, 50 }, L"OPEN LAUNCHER")) StartGame(kLauncherExe);
        if (Button(72, { 436, 482, 262, 50 }, L"CLOSE", Look::Quiet) || Back()) Quit();
        if (Button(73, { 130, 576, 600, 92 }, L"PLAY", Look::Red, true, Face::Play)) StartGame(kGameExeName);
        if (!Focused()) Focus(73);
    }
    void FailedPage() {
        const bool cancelled = g_job.cancel != 0 && !updating_;
        if (since_ < .05f && !posed_) Play(Sound::Bad);
        Heading(cancelled ? L"INSTALLATION CANCELLED" : updating_ ? L"THE UPDATE DID NOT FINISH" : L"THE INSTALLATION DID NOT FINISH", L"");
        Hang(1010, 600);
        Panel({ 48, 146, 752, 400 }, kBad);
        Mark(cancelled ? None : Bad, 88, 190);
        Text(Face::Label, { 112, 174, 660, 280 }, g_job.error.empty() ? L"The installation did not finish." : g_job.error, Rgb(kText));
        Text(Face::Small, { 76, 474, 690, 50 }, updating_ ? L"The version that was installed is still there." : L"The files written so far were removed. Your disc image, title update and saved games were not touched.", Rgb(kDim));
        if (Button(81, { 48, 614, 208, 56 }, L"QUIT", Look::Quiet)) Quit();
        if (Button(82, { 272, 614, 208, 56 }, updating_ ? L"BACK" : L"CHANGE FILES") || Back()) { page_ = updating_ && !existing_.empty() ? Page::Home : Page::Setup; g_job.cancel = 0; return; }
        if (Button(83, { 592, 614, 208, 56 }, L"TRY AGAIN", Look::Red)) Go(updating_, g_job.dest);
        if (!Focused()) Focus(82);
    }

    void RemovePage() {
        Heading(L"UNINSTALL", L"");
        Hang(1010, 600);
        Panel({ 48, 146, 752, 420 }, kBlue);
        Text(Face::Panel, { 76, 168, 690, 32 }, L"REMOVE THE GAME FROM THIS PC?", Rgb(kText), OneLine, 6);
        Text(Face::Body, { 76, 212, 690, 60 }, L"The installed game files in this folder are deleted:", Rgb(kDim));
        Text(Face::Body, { 76, 240, 690, 56 }, demo_ ? std::wstring(L"D:\\Games\\") + kFolderName : g_un.dir, Rgb(kText));
        Text(Face::Body, { 76, 304, 690, 30 }, L"Your disc image and title update stay where they are.", Rgb(kDim));
        Line(76, 352, 772, 352, Rgb(kLine), 1);
        Check(91, { 72, 368, 700, 46 }, L"Also delete my saved games, profiles and settings", saves_);
        Text(Face::Small, { 112, 416, 650, 60 }, saves_ ? L"They are deleted for good. This cannot be undone." : L"They are kept, and are there again if you install the game later.", Rgb(saves_ ? kBad : kDim));
        const auto go = [this] {
            g_un.alsoSaves = saves_;
            page_ = Page::Removing;
            finished_ = false;
            work_ = std::thread([this] { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); if (demo_) Sleep(2500); else DoUninstall(); CoUninitialize(); finished_ = true; });
        };
        if (Button(92, { 844, 614, 164, 56 }, L"CANCEL") || Back()) { Quit(); return; }
        if (Button(93, { 1024, 614, 208, 56 }, L"UNINSTALL", Look::Red)) {
            if (!saves_) go();
            else { ask_ = { L"DELETE YOUR SAVED GAMES TOO?", L"Your saved games, profiles and settings will be permanently deleted. This cannot be undone.", L"DELETE EVERYTHING", L"GO BACK", go }; Focus(901); }
        }
        if (!Focused() && since_ < .1f) Focus(92);
    }
    void RemovingPage() {
        Heading(L"UNINSTALLING", L"");
        Panel({ 48, 146, 752, 200 }, kBlue);
        Text(Face::Label, { 76, 180, 690, 32 }, L"Removing the game files\x2026", Rgb(kText), OneLine);
        Meter({ 76, 240, 680, 30 }, -1, kBlueDeep, kBlue);
        if (finished_) { work_.join(); ok_ = true; page_ = Page::Removed; }
    }
    void RemovedPage() {
        Heading(L"UNINSTALLED", L"");
        Hang(1010, 600);
        Panel({ 48, 146, 752, 200 }, kGood);
        Mark(Ok, 90, 194);
        Text(Face::Panel, { 114, 178, 640, 32 }, L"THE GAME WAS REMOVED", Rgb(kText), OneLine, 6);
        Text(Face::Body, { 114, 222, 640, 60 }, saves_ ? L"Your saved games, profiles and settings were deleted too." : L"Your saved games, profiles and settings are still here for next time.", Rgb(kDim));
        if (Button(94, { 1024, 614, 208, 56 }, L"CLOSE", Look::Blue) || Back()) Quit();
        if (!Focused()) Focus(94);
    }

    Page page_, was_ = Page::Removed;
    bool demo_, posed_ = false, desktop_ = true, startMenu_ = true, updating_ = false, stopping_ = false, saves_ = false, ok_ = false;
    std::wstring existing_, have_;
    Slot slot_[4];
    std::shared_ptr<Mail> mail_ = std::make_shared<Mail>();
    Ask ask_;
    std::function<void()> refuse_;
    std::thread work_;
    std::atomic<bool> finished_{ false }, needClose_{ false }, closeIt_{ false };
    HANDLE answered_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    float since_ = 0, shown_ = 0, clock_ = 0;
    Training train_;
    Swing bag_;
};
} // namespace
