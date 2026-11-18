// Linux: the GDI subset the toast notifications draw with (text into a 32-bit DIB), on an SDL
// software renderer with SDL's built-in 8x8 debug font; plus the executable header, processor
// features, process times and display modes of win32_compat.h.
#include <windows.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <mutex>
#include <vector>
#include <ctime>
#include <string>
#include <sys/resource.h>
#include <sys/stat.h>

namespace {
struct Font { int height; };
struct Bitmap { void* bits; int width, height; };
struct Dc { Font* font = nullptr; Bitmap* bitmap = nullptr; COLORREF color = 0; };

// The glyph cell: 8x8, drawn at the font height (cell height = |height|), as whole-pixel scales.
float Scale(const Font* f) { return f ? std::max(1.0f, float(std::abs(f->height)) / 8.0f) : 2.0f; }
std::string Ascii(const wchar_t* text, int length)
{
    std::string s;
    for (int i = 0; i < length && text[i]; ++i) s.push_back(text[i] >= 0x20 && text[i] < 0x7F ? char(text[i]) : '?');
    return s;
}
}

// ---- type tags for SelectObject / DeleteObject ----
namespace {
std::mutex g_tagMutex;
std::vector<std::pair<HGDIOBJ, bool>> g_tags;   // object, is a font
}
bool Win32IsFont(HGDIOBJ object)
{
    std::lock_guard l(g_tagMutex);
    for (const auto& t : g_tags) if (t.first == object) return t.second;
    return false;
}
// Wrap the two creators so their results are tagged.
static HFONT TagFont(HFONT f) { std::lock_guard l(g_tagMutex); g_tags.emplace_back(f, true); return f; }
static HBITMAP TagBitmap(HBITMAP b) { if (b) { std::lock_guard l(g_tagMutex); g_tags.emplace_back(b, false); } return b; }
HDC CreateCompatibleDC(HDC) { return new Dc(); }
BOOL DeleteDC(HDC dc) { delete static_cast<Dc*>(dc); return TRUE; }
HFONT CreateFontW(int height, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD, const wchar_t*)
{
    return TagFont(new Font{ height });
}
HBITMAP CreateDIBSection(HDC, const BITMAPINFO* info, UINT, void** bits, HANDLE, DWORD)
{
    const int w = info->bmiHeader.biWidth, h = std::abs(info->bmiHeader.biHeight);
    if (w <= 0 || h <= 0 || info->bmiHeader.biBitCount != 32) return nullptr;
    auto* b = new Bitmap{ std::calloc(size_t(w) * h, 4), w, h };
    *bits = b->bits;
    return TagBitmap(b);
}
HGDIOBJ SelectObject(HDC dc, HGDIOBJ object)
{
    auto* d = static_cast<Dc*>(dc);
    if (Win32IsFont(object)) { HGDIOBJ old = d->font; d->font = static_cast<Font*>(object); return old; }
    HGDIOBJ old = d->bitmap;
    d->bitmap = static_cast<Bitmap*>(object);
    return old;
}
int SetBkMode(HDC, int) { return OPAQUE; }
COLORREF SetTextColor(HDC dc, COLORREF color) { auto* d = static_cast<Dc*>(dc); const COLORREF old = d->color; d->color = color; return old; }
BOOL GetTextExtentPoint32W(HDC dc, const wchar_t* text, int length, SIZE* size)
{
    const float s = Scale(static_cast<Dc*>(dc)->font);
    const int n = int(Ascii(text, length).size());
    size->cx = LONG(float(n * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE) * s);
    size->cy = LONG(float(SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE) * s);
    return TRUE;
}
BOOL TextOutW(HDC dc, int x, int y, const wchar_t* text, int length)
{
    auto* d = static_cast<Dc*>(dc);
    if (!d->bitmap) return FALSE;
    SDL_Surface* surface = SDL_CreateSurfaceFrom(d->bitmap->width, d->bitmap->height, SDL_PIXELFORMAT_ARGB8888,
                                                 d->bitmap->bits, d->bitmap->width * 4);
    if (!surface) return FALSE;
    bool ok = false;
    if (SDL_Renderer* r = SDL_CreateSoftwareRenderer(surface))
    {
        const float s = Scale(d->font);
        SDL_SetRenderScale(r, s, s);
        SDL_SetRenderDrawColor(r, Uint8(d->color & 0xFF), Uint8((d->color >> 8) & 0xFF), Uint8((d->color >> 16) & 0xFF), 255);
        ok = SDL_RenderDebugText(r, float(x) / s, float(y) / s, Ascii(text, length).c_str());
        SDL_RenderPresent(r);
        SDL_DestroyRenderer(r);
    }
    SDL_DestroySurface(surface);
    return ok;
}

BOOL DeleteObject(HGDIOBJ object)
{
    bool font = false, found = false;
    {
        std::lock_guard l(g_tagMutex);
        for (auto it = g_tags.begin(); it != g_tags.end(); ++it)
            if (it->first == object) { font = it->second; found = true; g_tags.erase(it); break; }
    }
    if (!found) return FALSE;
    if (font) delete static_cast<Font*>(object);
    else { auto* b = static_cast<Bitmap*>(object); std::free(b->bits); delete b; }
    return TRUE;
}

// ---- Executable header (GetModuleHandle(nullptr)) ----
namespace {
struct FakeImage { IMAGE_DOS_HEADER dos; IMAGE_NT_HEADERS nt; };
FakeImage MakeImage()
{
    FakeImage image{};
    image.dos.e_magic = 0x5A4D;
    image.dos.e_lfanew = LONG(offsetof(FakeImage, nt));
    image.nt.Signature = 0x4550;
    struct stat st{};
    if (stat("/proc/self/exe", &st) == 0) image.nt.FileHeader.TimeDateStamp = DWORD(st.st_mtime);
    return image;
}
}
void* Win32ImageHeader()
{
    static FakeImage image = MakeImage();
    return &image;
}

BOOL IsProcessorFeaturePresent(DWORD feature)
{
    __builtin_cpu_init();
    switch (feature)
    {
    case PF_SSE3_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("sse3");
    case PF_SSSE3_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("ssse3");
    case PF_SSE4_1_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("sse4.1");
    case PF_SSE4_2_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("sse4.2");
    case PF_AVX_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("avx");
    case PF_AVX2_INSTRUCTIONS_AVAILABLE: return __builtin_cpu_supports("avx2");
    default: return FALSE;
    }
}
static void ToFileTime100ns(const timeval& t, FILETIME* f)
{
    const uint64_t v = uint64_t(t.tv_sec) * 10000000ull + uint64_t(t.tv_usec) * 10;
    f->dwLowDateTime = DWORD(v);
    f->dwHighDateTime = DWORD(v >> 32);
}
BOOL GetProcessTimes(HANDLE, FILETIME* creation, FILETIME* exit, FILETIME* kernel, FILETIME* user)
{
    rusage u{};
    getrusage(RUSAGE_SELF, &u);
    if (creation) *creation = {};
    if (exit) *exit = {};
    if (kernel) ToFileTime100ns(u.ru_stime, kernel);
    if (user) ToFileTime100ns(u.ru_utime, user);
    return TRUE;
}
BOOL GetThreadTimes(HANDLE thread, FILETIME* creation, FILETIME* exit, FILETIME* kernel, FILETIME* user)
{
    if (thread != GetCurrentThread()) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    rusage u{};
    getrusage(RUSAGE_THREAD, &u);
    if (creation) *creation = {};
    if (exit) *exit = {};
    if (kernel) ToFileTime100ns(u.ru_stime, kernel);
    if (user) ToFileTime100ns(u.ru_utime, user);
    return TRUE;
}
BOOL EnumDisplaySettingsW(const wchar_t* device, DWORD, DEVMODEW* out)
{
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    SDL_DisplayID chosen = SDL_GetPrimaryDisplay();
    const std::string name = device ? Win32Utf8(device) : std::string();
    for (int i = 0; displays && i < count; ++i)
        if (const char* n = SDL_GetDisplayName(displays[i]); n && name == n) chosen = displays[i];
    SDL_free(displays);
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(chosen);
    if (!mode) return FALSE;
    out->dmPelsWidth = DWORD(mode->w);
    out->dmPelsHeight = DWORD(mode->h);
    out->dmBitsPerPel = 32;
    out->dmDisplayFrequency = DWORD(mode->refresh_rate + 0.5f);
    return TRUE;
}
