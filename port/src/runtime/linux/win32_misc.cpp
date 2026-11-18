// Linux: the odds and ends of win32_compat.h (file information by handle, clipboard, shell
// open, thread names and CPU time, profile-folder deletion).
#include <windows.h>
#include <SDL3/SDL.h>

#include <cerrno>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <pthread.h>
#include <spawn.h>
#include <string>
#include <thread>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;

// The fd and path of a CreateFile handle (win32_compat.cpp).
int Win32HandleFd(HANDLE h);
std::string Win32HandlePath(HANDLE h);

BOOL SetFileInformationByHandle(HANDLE file, FILE_INFO_BY_HANDLE_CLASS type, void* info, DWORD)
{
    const int fd = Win32HandleFd(file);
    if (fd < 0) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    switch (type)
    {
    case FileEndOfFileInfo:
        if (ftruncate(fd, off_t(static_cast<FILE_END_OF_FILE_INFO*>(info)->EndOfFile.QuadPart)))
        { SetLastError(Win32ErrorFromErrno(errno)); return FALSE; }
        return TRUE;
    case FileDispositionInfo:
        if (static_cast<FILE_DISPOSITION_INFO*>(info)->DeleteFile)
        {
            // Unlinked now (the open handle keeps the data until it is closed), as delete-on-close does.
            const std::string path = Win32HandlePath(file);
            if (path.empty() || unlink(path.c_str())) { SetLastError(Win32ErrorFromErrno(errno)); return FALSE; }
        }
        return TRUE;
    case FileRenameInfo:
    {
        auto* r = static_cast<FILE_RENAME_INFO*>(info);
        const std::wstring to(r->FileName, r->FileNameLength / sizeof(wchar_t));
        const std::string from = Win32HandlePath(file);
        const std::string target = Win32Path(to.c_str());
        struct stat st;
        if (!r->ReplaceIfExists && stat(target.c_str(), &st) == 0) { SetLastError(ERROR_ALREADY_EXISTS); return FALSE; }
        if (from.empty() || std::rename(from.c_str(), target.c_str())) { SetLastError(Win32ErrorFromErrno(errno)); return FALSE; }
        return TRUE;
    }
    default:
        SetLastError(ERROR_NOT_SUPPORTED);
        return FALSE;
    }
}
DWORD GetFinalPathNameByHandleW(HANDLE file, wchar_t* path, DWORD size, DWORD)
{
    const std::string p = Win32HandlePath(file);
    if (p.empty()) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    const std::wstring w = Win32Wide(p.c_str());
    if (w.size() + 1 > size) return DWORD(w.size() + 1);
    std::wmemcpy(path, w.c_str(), w.size() + 1);
    return DWORD(w.size());
}
LONG CompareFileTime(const FILETIME* a, const FILETIME* b)
{
    const uint64_t x = (uint64_t(a->dwHighDateTime) << 32) | a->dwLowDateTime;
    const uint64_t y = (uint64_t(b->dwHighDateTime) << 32) | b->dwLowDateTime;
    return x < y ? -1 : x > y ? 1 : 0;
}
BOOL SystemTimeToTzSpecificLocalTime(const void*, const SYSTEMTIME* utc, SYSTEMTIME* local)
{
    FILETIME f, l;
    SystemTimeToFileTime(utc, &f);
    FileTimeToLocalFileTime(&f, &l);
    return FileTimeToSystemTime(&l, local);
}
// Thread CPU time in nanoseconds (Windows counts cycles; callers only compare these values).
BOOL QueryThreadCycleTime(HANDLE thread, ULONG64* cycles)
{
    clockid_t clock = CLOCK_THREAD_CPUTIME_ID;
    if (thread != GetCurrentThread())
    {
        SetLastError(ERROR_NOT_SUPPORTED);
        *cycles = 0;
        return FALSE;
    }
    timespec t;
    clock_gettime(clock, &t);
    *cycles = ULONG64(t.tv_sec) * 1000000000ull + ULONG64(t.tv_nsec);
    return TRUE;
}
DWORD CharLowerBuffW(wchar_t* text, DWORD length)
{
    for (DWORD i = 0; i < length; ++i) text[i] = wchar_t(std::towlower(wint_t(text[i])));
    return length;
}
HRESULT GetThreadDescription(HANDLE thread, wchar_t** name)
{
    char buffer[32] = {};
    if (thread == GetCurrentThread()) pthread_getname_np(pthread_self(), buffer, sizeof(buffer));
    const std::wstring w = Win32Wide(buffer);
    *name = static_cast<wchar_t*>(std::malloc((w.size() + 1) * sizeof(wchar_t)));
    std::wmemcpy(*name, w.c_str(), w.size() + 1);
    return S_OK;
}
HLOCAL LocalFree(HLOCAL memory) { std::free(memory); return nullptr; }
BOOL GetExitCodeProcess(HANDLE, DWORD* code) { if (code) *code = 0; SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
DWORD GetProcessId(HANDLE process) { return process == GetCurrentProcess() ? GetCurrentProcessId() : 0; }

// ---- Clipboard ----
namespace { thread_local std::wstring* t_clip = nullptr; }
BOOL OpenClipboard(HWND) { return TRUE; }
BOOL CloseClipboard() { delete t_clip; t_clip = nullptr; return TRUE; }
BOOL EmptyClipboard() { return SDL_SetClipboardText("") ? TRUE : FALSE; }
HANDLE GetClipboardData(UINT format)
{
    if (format != CF_UNICODETEXT && format != CF_TEXT) return nullptr;
    char* text = SDL_GetClipboardText();
    if (!text) return nullptr;
    delete t_clip;
    t_clip = new std::wstring(Win32Wide(text));
    SDL_free(text);
    return t_clip;
}
void* GlobalLock(HGLOBAL memory)
{
    if (memory && memory == t_clip) return t_clip->data();
    return memory;
}
BOOL GlobalUnlock(HGLOBAL) { return TRUE; }
HGLOBAL GlobalAlloc(UINT, SIZE_T bytes) { return std::calloc(1, bytes); }
HGLOBAL GlobalFree(HGLOBAL memory) { if (memory != t_clip) std::free(memory); return nullptr; }
HANDLE SetClipboardData(UINT format, HANDLE data)
{
    if (format == CF_UNICODETEXT && data) SDL_SetClipboardText(Win32Utf8(static_cast<const wchar_t*>(data)).c_str());
    else if (format == CF_TEXT && data) SDL_SetClipboardText(static_cast<const char*>(data));
    return data;
}

// ---- Shell ----
HINSTANCE ShellExecuteA(HWND, const char*, const char* file, const char*, const char*, int)
{
    if (!file) return reinterpret_cast<HINSTANCE>(intptr_t(2));
    pid_t pid = 0;
    char* argv[] = { const_cast<char*>("xdg-open"), const_cast<char*>(file), nullptr };
    if (posix_spawnp(&pid, "xdg-open", nullptr, nullptr, argv, environ) != 0) return reinterpret_cast<HINSTANCE>(intptr_t(2));
    // Reap it in the background (xdg-open returns once the handler has started).
    std::thread([pid] { int status = 0; waitpid(pid, &status, 0); }).detach();
    return reinterpret_cast<HINSTANCE>(intptr_t(42));
}
HINSTANCE ShellExecuteW(HWND owner, const wchar_t* verb, const wchar_t* file, const wchar_t* parameters,
                        const wchar_t* directory, int show)
{
    return ShellExecuteA(owner, verb ? Win32Utf8(verb).c_str() : nullptr, file ? Win32Utf8(file).c_str() : nullptr,
                         nullptr, nullptr, show);
    (void)parameters; (void)directory;
}
int SHFileOperationW(SHFILEOPSTRUCTW* op)
{
    if (op->wFunc != FO_DELETE || !op->pFrom) return ERROR_NOT_SUPPORTED;
    // pFrom: a list of paths, each NUL-terminated, the list ends with an empty one.
    for (const wchar_t* p = op->pFrom; *p; p += std::wcslen(p) + 1)
    {
        std::error_code e;
        std::filesystem::remove_all(Win32Path(p), e);
        if (e) return e.value();
    }
    return 0;
}
