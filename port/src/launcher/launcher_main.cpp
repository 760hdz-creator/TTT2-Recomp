// TTT2 Launcher: starts the game and sets up what does not fit in its menus. For now that is the Wii U version's
// costumes (wiiu_import.h). The game's own exe starts without it as before.
//
// The game folder is usually under Program Files, so the work is done by a second copy of this program
// ("--worker <pid> import|remove [file]"), started as administrator only when the folder cannot be written. It always
// works on the folder beside itself, and reports through a shared block of memory named after the window's process.
//   --shot <file.bmp> [idle|installed|working|error]   draws the window off the screen into a file (tests)
//   TTT2_LAUNCHER_ROOT=<folder>                         instead of the launcher's own folder (tests; not as administrator)
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <filesystem>
#include <string>
#include "wiiu_import.h"

namespace {
namespace fs = std::filesystem;
constexpr wchar_t kGameExe[] = L"Tekken Tag Tournament 2.exe";
constexpr COLORREF kBack = RGB(9, 11, 16), kPanel = RGB(18, 23, 32), kLine = RGB(46, 56, 72), kText = RGB(230, 235, 241), kDim = RGB(158, 167, 180),
                   kRed = RGB(200, 24, 32), kRedHot = RGB(228, 44, 50), kGrey = RGB(40, 49, 64), kGreyHot = RGB(56, 68, 88);
enum { IdPlay = 10, IdInstall, IdRemove, IdStop, TimerWork = 1 };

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

struct Window
{
    HWND wnd = nullptr, play = nullptr, install = nullptr, remove = nullptr, stop = nullptr, hot = nullptr;
    HFONT title = nullptr, big = nullptr, head = nullptr, text = nullptr;
    HANDLE block = nullptr, worker = nullptr;
    Shared* s = nullptr;
    int dpi = 96;
    bool installed = false, there = false, removing = false, error = false, closing = false;
    std::wstring message;

    int Px(int v) const { return MulDiv(v, dpi, 96); }
    RECT Box(int x, int y, int w, int h) const { return { Px(x), Px(y), Px(x + w), Px(y + h) }; }

    void Fonts()
    {
        for (HFONT* f : { &title, &big, &head, &text }) if (*f) DeleteObject(*f);
        const auto make = [&](int size, int weight, bool italic) {
            return CreateFontW(-Px(size), 0, 0, 0, weight, italic, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        };
        title = make(26, FW_BLACK, true);
        big = make(30, FW_BLACK, true);
        head = make(15, FW_BOLD, false);
        text = make(14, FW_NORMAL, false);
    }
    void Place()
    {
        const auto put = [&](HWND h, int x, int y, int w, int t) { SetWindowPos(h, nullptr, Px(x), Px(y), Px(w), Px(t), SWP_NOZORDER | SWP_NOACTIVATE); };
        put(play, 24, 96, 240, 92);
        put(install, 304, 312, installed ? 190 : 236, 40);
        put(remove, 506, 312, 130, 40);
        put(stop, 304, 312, 130, 40);
    }
    void Refresh()
    {
        there = GameThere();
        installed = there && wiiu::Installed(Game());
        const bool busy = worker != nullptr;
        SetWindowTextW(install, installed ? L"INSTALL AGAIN\x2026" : L"CHOOSE YOUR .WUA FILE\x2026");
        EnableWindow(play, there && !busy);
        EnableWindow(install, there);
        ShowWindow(install, busy ? SW_HIDE : SW_SHOWNA);
        ShowWindow(remove, !busy && installed ? SW_SHOWNA : SW_HIDE);
        ShowWindow(stop, busy && !removing ? SW_SHOWNA : SW_HIDE);
        Place();
        InvalidateRect(wnd, nullptr, FALSE);
    }
    void Write(HDC dc, HFONT f, COLORREF c, RECT r, const std::wstring& t, UINT how = DT_LEFT | DT_WORDBREAK) const
    {
        SelectObject(dc, f);
        SetTextColor(dc, c);
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, t.c_str(), -1, &r, how | DT_NOPREFIX);
    }
    static void Fill(HDC dc, const RECT& r, COLORREF c) { SetDCBrushColor(dc, c); FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH))); }
    void Paint(HDC dc) const
    {
        RECT all;
        GetClientRect(wnd, &all);
        Fill(dc, all, kBack);
        Fill(dc, Box(24, 24, 6, 44), kRed);
        Write(dc, title, kText, Box(42, 18, 620, 34), L"TEKKEN TAG TOURNAMENT 2");
        Write(dc, text, kDim, Box(43, 50, 620, 20), L"TTT2 Recomp " TTT2_VERSION_STR);
        const RECT panel = Box(288, 96, 364, 276);
        Fill(dc, panel, kLine);
        RECT in = panel;
        InflateRect(&in, -1, -1);
        Fill(dc, in, kPanel);
        Write(dc, head, kText, Box(304, 108, 332, 22), L"WII U COSTUMES");
        Write(dc, text, kDim, Box(304, 134, 332, 100),
              L"Adds the Nintendo costumes from your own copy of Tekken Tag Tournament 2: Wii U Edition. 53 fighters get one. They are for "
              L"offline play: online, everyone wears the normal costumes.");
        if (worker)
        {
            const int percent = removing ? 0 : int(s->percent);
            Write(dc, text, kText, Box(304, 244, 332, 22), removing ? L"Restoring the original files\x2026" : Utf16(s->what[0] ? s->what : "Waiting for permission") + L"\x2026");
            Fill(dc, Box(304, 272, 332, 8), kGrey);
            RECT bar = Box(304, 272, 332, 8);
            bar.right = bar.left + (bar.right - bar.left) * percent / 100;
            Fill(dc, bar, kRed);
        }
        else if (!there) Write(dc, text, RGB(255, 150, 140), Box(304, 232, 332, 76), L"The game was not found. Keep this launcher in the same folder as \"Tekken Tag Tournament 2.exe\".");
        else if (!message.empty()) Write(dc, text, error ? RGB(255, 150, 140) : RGB(130, 220, 150), Box(304, 232, 332, 76), message);
        else if (installed) Write(dc, text, RGB(130, 220, 150), Box(304, 232, 332, 76), L"Installed. Choose a fighter: the costume is the last one in their list.");
        else Write(dc, text, kDim, Box(304, 232, 332, 76), L"A .wux file will not work: convert it to .wua in Cemu first (Title Manager).");
        Write(dc, text, kDim, Box(24, 204, 240, 160), L"The game also starts without this launcher, from its own shortcut or from Steam.");
    }
    void Button(const DRAWITEMSTRUCT& d) const
    {
        const bool off = (d.itemState & ODS_DISABLED) != 0, down = (d.itemState & ODS_SELECTED) != 0, main = d.CtlID == IdPlay || (d.CtlID == IdInstall && !installed);
        Fill(d.hDC, d.rcItem, off ? RGB(28, 33, 42) : main ? (hot == d.hwndItem && !down ? kRedHot : kRed) : hot == d.hwndItem && !down ? kGreyHot : kGrey);
        wchar_t t[80];
        GetWindowTextW(d.hwndItem, t, 80);
        Write(d.hDC, d.CtlID == IdPlay ? big : head, off ? RGB(96, 104, 116) : RGB(255, 255, 255), d.rcItem, t, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (d.itemState & ODS_FOCUS && !(d.itemState & ODS_NOFOCUSRECT))
        {
            RECT r = d.rcItem;
            InflateRect(&r, -Px(3), -Px(3));
            SetDCBrushColor(d.hDC, RGB(255, 255, 255));
            FrameRect(d.hDC, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        }
    }
    void Say(const std::wstring& m, bool bad) { message = m; error = bad; Refresh(); }

    void Start(const std::wstring& what, const std::wstring& file)
    {
        if (GameRuns()) { Say(L"Close the game first.", true); return; }
        *s = Shared{};
        removing = what == L"remove";
        const std::wstring exe = Self().wstring(), args = L"--worker " + std::to_wstring(GetCurrentProcessId()) + L" " + what + (file.empty() ? L"" : L" \"" + file + L"\"");
        SHELLEXECUTEINFOW x{ sizeof(x) };
        x.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        x.hwnd = wnd;
        x.lpVerb = CanWrite() ? L"open" : L"runas";
        x.lpFile = exe.c_str();
        x.lpParameters = args.c_str();
        x.nShow = SW_HIDE;
        if (!ShellExecuteExW(&x) || !x.hProcess)
        {
            Say(GetLastError() == ERROR_CANCELLED ? L"Windows needs your permission to change the game folder." : L"The work could not be started.", true);
            return;
        }
        worker = x.hProcess;
        message.clear();
        SetTimer(wnd, TimerWork, 100, nullptr);
        Refresh();
    }
    void Tick()
    {
        const bool gone = WaitForSingleObject(worker, 0) == WAIT_OBJECT_0;
        if (!gone) { const RECT r = Box(289, 240, 362, 60); InvalidateRect(wnd, &r, FALSE); return; }     // files are closed once it ended
        KillTimer(wnd, TimerWork);
        CloseHandle(worker);
        worker = nullptr;
        if (closing) { DestroyWindow(wnd); return; }
        if (!s->done) Say(L"The work ended unexpectedly. Try again.", true);
        else if (!s->ok) Say(Utf16(s->error), true);
        else if (removing) Say(L"Removed. The original files are back.", false);
        else Say(std::to_wstring(s->suits) + L" costumes installed. Choose a fighter: the costume is the last one in their list.", false);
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
        if (SUCCEEDED(d->Show(wnd)) && SUCCEEDED(d->GetResult(&item)))
        {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) { file = p; CoTaskMemFree(p); }
            item->Release();
        }
        d->Release();
        if (!file.empty()) Start(L"import", file);
    }
    void Play()
    {
        STARTUPINFOW si{ sizeof(si) };
        PROCESS_INFORMATION pi{};
        const fs::path exe = Root() / kGameExe;
        std::wstring line = L"\"" + exe.wstring() + L"\"";
        if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, 0, nullptr, Root().c_str(), &si, &pi)) { Say(L"The game did not start.", true); return; }
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        DestroyWindow(wnd);
    }
} g;

LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m)
    {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT:
    {
        PAINTSTRUCT p;
        HDC dc = BeginPaint(h, &p);
        RECT r;
        GetClientRect(h, &r);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP b = CreateCompatibleBitmap(dc, r.right, r.bottom);
        const HGDIOBJ was = SelectObject(mem, b), font = GetCurrentObject(mem, OBJ_FONT);
        g.Paint(mem);
        BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
        SelectObject(mem, font);
        SelectObject(mem, was);
        DeleteObject(b);
        DeleteDC(mem);
        EndPaint(h, &p);
        return 0;
    }
    case WM_DRAWITEM: g.Button(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
    case WM_TIMER: g.Tick(); return 0;
    case WM_ACTIVATE: if (LOWORD(w) != WA_INACTIVE && !g.worker && g.play) g.Refresh(); break;
    case WM_DPICHANGED:
    {
        g.dpi = LOWORD(w);
        g.Fonts();
        const RECT& r = *reinterpret_cast<RECT*>(l);
        SetWindowPos(h, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE);
        g.Refresh();
        return 0;
    }
    case WM_COMMAND:
        if (HIWORD(w) != BN_CLICKED) break;
        switch (LOWORD(w))
        {
        case IdPlay: g.Play(); break;
        case IdInstall: g.Choose(); break;
        case IdRemove: g.Start(L"remove", L""); break;
        case IdStop: InterlockedExchange(&g.s->stop, 1); break;
        case IDCANCEL: SendMessageW(h, WM_CLOSE, 0, 0); break;
        }
        return 0;
    case WM_CLOSE:
        if (g.worker) { InterlockedExchange(&g.s->stop, 1); g.closing = true; ShowWindow(h, SW_HIDE); return 0; }     // ends with the work
        break;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
WNDPROC g_button = nullptr;
LRESULT CALLBACK HotProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_MOUSEMOVE && g.hot != h)
    {
        g.hot = h;
        TRACKMOUSEEVENT t{ sizeof(t), TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
        InvalidateRect(h, nullptr, FALSE);
    }
    if (m == WM_MOUSELEAVE) { g.hot = nullptr; InvalidateRect(h, nullptr, FALSE); }
    return CallWindowProcW(g_button, h, m, w, l);
}
int Shot(const wchar_t* file)
{
    UpdateWindow(g.wnd);
    RECT r;
    GetClientRect(g.wnd, &r);
    HDC dc = GetDC(g.wnd), mem = CreateCompatibleDC(dc);
    BITMAPINFO i{};
    i.bmiHeader = { sizeof(i.bmiHeader), r.right, r.bottom, 1, 32, BI_RGB };
    void* bits = nullptr;
    HBITMAP b = CreateDIBSection(dc, &i, DIB_RGB_COLORS, &bits, nullptr, 0);
    SelectObject(mem, b);
    PrintWindow(g.wnd, mem, PW_CLIENTONLY | 2);
    GdiFlush();
    const DWORD size = DWORD(r.right * r.bottom * 4);
    BITMAPFILEHEADER h{ 0x4D42, DWORD(sizeof(h) + sizeof(i.bmiHeader) + size), 0, 0, DWORD(sizeof(h) + sizeof(i.bmiHeader)) };
    FILE* f = _wfopen(file, L"wb");
    if (!f) return 1;
    fwrite(&h, sizeof(h), 1, f);
    fwrite(&i.bmiHeader, sizeof(i.bmiHeader), 1, f);
    fwrite(bits, size, 1, f);
    fclose(f);
    return 0;
}
} // namespace

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show)
{
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 4 && !wcscmp(argv[1], L"--worker")) return Worker(wcstoul(argv[2], nullptr, 10), argv[3], argc > 4 ? argv[4] : L"");
    const wchar_t* shot = argc >= 3 && !wcscmp(argv[1], L"--shot") ? argv[2] : nullptr;
    const std::wstring state = shot && argc > 3 ? argv[3] : L"";

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g.block = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), BlockName(GetCurrentProcessId()).c_str());
    g.s = g.block ? static_cast<Shared*>(MapViewOfFile(g.block, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) : nullptr;
    if (!g.s) return 1;
    WNDCLASSEXW c{ sizeof(c) };
    c.lpfnWndProc = Proc;
    c.hInstance = inst;
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.hIcon = c.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(1));
    c.lpszClassName = L"TTT2Launcher";
    RegisterClassExW(&c);
    constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    g.wnd = CreateWindowExW(shot ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : 0, c.lpszClassName, L"TTT2 Launcher", style, CW_USEDEFAULT, CW_USEDEFAULT, 100, 100, nullptr, nullptr, inst, nullptr);
    g.dpi = int(GetDpiForWindow(g.wnd));
    g.Fonts();
    const auto button = [&](const wchar_t* t, int id) {
        HWND b = CreateWindowExW(0, L"BUTTON", t, WS_CHILD | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 10, 10, g.wnd, reinterpret_cast<HMENU>(INT_PTR(id)), inst, nullptr);
        g_button = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(b, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HotProc)));
        return b;
    };
    g.play = button(L"PLAY", IdPlay);
    g.install = button(L"", IdInstall);
    g.remove = button(L"REMOVE", IdRemove);
    g.stop = button(L"STOP", IdStop);
    ShowWindow(g.play, SW_SHOWNA);
    RECT r = g.Box(0, 0, 676, 396);
    AdjustWindowRectExForDpi(&r, style, FALSE, 0, UINT(g.dpi));
    MONITORINFO mi{ sizeof(mi) };
    GetMonitorInfoW(MonitorFromWindow(g.wnd, MONITOR_DEFAULTTOPRIMARY), &mi);
    const int w = r.right - r.left, h = r.bottom - r.top;
    int x = (mi.rcWork.left + mi.rcWork.right - w) / 2, y = (mi.rcWork.top + mi.rcWork.bottom - h) / 2;
    if (const wchar_t* at = _wgetenv(L"TTT2_WINDOW_AT")) swscanf_s(at, L"%d,%d", &x, &y);     // tests, as in the game
    if (shot) x = y = -32000;
    SetWindowPos(g.wnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    if (state == L"working") { g.worker = CreateEventW(nullptr, TRUE, FALSE, nullptr); g.s->percent = 62; strcpy_s(g.s->what, "Converting the costumes"); }
    if (state == L"error") { g.message = L"This is not Tekken Tag Tournament 2: Wii U Edition."; g.error = true; }
    g.Refresh();
    ShowWindow(g.wnd, shot ? SW_SHOWNOACTIVATE : show);
    if (shot) return Shot(shot);
    SetFocus(IsWindowEnabled(g.play) ? g.play : g.install);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0)
        if (!IsDialogMessageW(g.wnd, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}
