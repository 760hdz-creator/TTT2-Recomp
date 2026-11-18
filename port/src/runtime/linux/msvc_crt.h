// Linux: the MSVC C runtime spellings the runtime uses (also in files that do not include
// <windows.h>; cmake/Linux.cmake force-includes this header). wchar_t is UTF-32 here; the wide
// path functions also accept narrow (UTF-8) paths, which is what std::filesystem::path::c_str()
// gives on Linux.
#pragma once
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <string>
#include <strings.h>
#include <unistd.h>

#ifndef _countof
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#endif
typedef int64_t __time64_t;
std::string Win32Utf8(const wchar_t* text);
std::wstring Win32Wide(const char* text);
// A Windows-style path (backslashes, any case) as an existing Linux path where one matches.
std::string Win32Path(const char* path);
std::string Win32Path(const wchar_t* path);
inline int _wcsicmp(const wchar_t* a, const wchar_t* b) { return wcscasecmp(a, b); }
inline int _wcsicmp(const char* a, const wchar_t* b) { return wcscasecmp(Win32Wide(a).c_str(), b); }
inline int _wcsicmp(const wchar_t* a, const char* b) { return wcscasecmp(a, Win32Wide(b).c_str()); }
inline int _wcsnicmp(const wchar_t* a, const wchar_t* b, size_t n) { return wcsncasecmp(a, b, n); }
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _snprintf snprintf
#define _vsnprintf vsnprintf
#define _snwprintf swprintf
#define _strdup strdup
#define _wcsdup wcsdup
#define _atoi64 atoll
#define _strtoui64 strtoull
#define _strtoi64 strtoll
#define _wtoi(s) int(std::wcstol((s), nullptr, 10))
#define _fileno fileno
#define _isatty isatty
#define _getpid getpid
#define lstrlenW(s) int(std::wcslen(s))
#define lstrlenA(s) int(std::strlen(s))
#define _TRUNCATE (size_t(-1))
int sprintf_s(char* buffer, size_t size, const char* format, ...);
template <size_t N> int sprintf_s(char (&buffer)[N], const char* format, ...)
{
    va_list a; va_start(a, format); int r = vsnprintf(buffer, N, format, a); va_end(a); return r;
}
int strcpy_s(char* dst, size_t size, const char* src);
template <size_t N> int strcpy_s(char (&dst)[N], const char* src) { return strcpy_s(dst, N, src); }
int strncpy_s(char* dst, size_t size, const char* src, size_t count);
template <size_t N> int strncpy_s(char (&dst)[N], const char* src, size_t count) { return strncpy_s(dst, N, src, count); }
int strcat_s(char* dst, size_t size, const char* src);
template <size_t N> int strcat_s(char (&dst)[N], const char* src) { return strcat_s(dst, N, src); }
int wcscpy_s(wchar_t* dst, size_t size, const wchar_t* src);
template <size_t N> int wcscpy_s(wchar_t (&dst)[N], const wchar_t* src) { return wcscpy_s(dst, N, src); }
int _snprintf_s(char* buffer, size_t size, size_t count, const char* format, ...);
template <size_t N> int _snprintf_s(char (&buffer)[N], size_t count, const char* format, ...)
{
    va_list a; va_start(a, format); int r = vsnprintf(buffer, N, format, a); va_end(a); return r;
}
int fopen_s(FILE** file, const char* path, const char* mode);
int _wfopen_s(FILE** file, const wchar_t* path, const wchar_t* mode);
FILE* _wfopen(const wchar_t* path, const wchar_t* mode);
FILE* _wfreopen(const wchar_t* path, const wchar_t* mode, FILE* stream);
const wchar_t* _wgetenv(const wchar_t* name);
int _putenv_s(const char* name, const char* value);
int _wputenv_s(const wchar_t* name, const wchar_t* value);
int _dupenv_s(char** value, size_t* size, const char* name);
int localtime_s(struct tm* out, const time_t* t);
int gmtime_s(struct tm* out, const time_t* t);
FILE* _fsopen(const char* path, const char* mode, int share);
#define _SH_DENYNO 0x40
#define _SH_DENYWR 0x20
#define _O_RDONLY 0x0
#define _O_WRONLY 0x1
#define _O_APPEND 0x8
#define _O_CREAT 0x100
#define _O_TRUNC 0x200
#define _O_TEXT 0x4000
#define _O_BINARY 0x8000
#define _O_U8TEXT 0x40000
inline int _setmode(int, int) { return 0; }
intptr_t _get_osfhandle(int fd);
int _open_osfhandle(intptr_t handle, int flags);
int _close(int fd);
int _dup(int fd);
int _dup2(int fd, int fd2);
int _mkdir(const char* path);
int _wmkdir(const wchar_t* path);
int _wremove(const wchar_t* path);
int _wrename(const wchar_t* from, const wchar_t* to);
int _access(const char* path, int mode);

FILE* _wfopen(const char* path, const wchar_t* mode);
inline int _gmtime64_s(struct tm* out, const __time64_t* t) { const time_t v = time_t(*t); return gmtime_r(&v, out) ? 0 : EINVAL; }
inline int _localtime64_s(struct tm* out, const __time64_t* t) { const time_t v = time_t(*t); return localtime_r(&v, out) ? 0 : EINVAL; }
template <typename F> inline void* _set_purecall_handler(F) { return nullptr; }
