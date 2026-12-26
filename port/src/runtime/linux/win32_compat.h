// Linux: the Win32 subset the runtime calls, on top of DXVK Native's Windows ABI types
// (DWORD/LONG/ULONG are 32-bit there, HANDLE/HWND are pointers; an HWND is the SDL_Window*).
// Included through linux/include/windows.h only. Implementations: win32_compat.cpp (threads,
// sync, time, files, environment, INI files), win32_memory.cpp (VirtualAlloc/Protect/Query,
// write watch, vectored exception handlers on SIGSEGV), win32_window.cpp (window queries,
// keyboard/mouse state and XInput on SDL3).
//
// Semantics follow Windows closely enough for this runtime, and no further: e.g. SuspendThread
// only fails (the runtime only uses it for diagnostics), handles are heap objects.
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
#include <strings.h>
#include <unistd.h>
#include <type_traits>
#include <x86intrin.h>
#include "msvc_crt.h"

// ---- Types ---------------------------------------------------------------------------------
typedef unsigned char BOOLEAN, UCHAR, *PUCHAR, *PBYTE, *LPBYTE;
typedef char CHAR, *PCHAR, *PSTR;
typedef const char* PCSTR;
typedef wchar_t* LPWSTR, *PWSTR;
typedef const wchar_t* PCWSTR;
typedef void* PVOID;
typedef HANDLE* PHANDLE, *LPHANDLE;
typedef DWORD* PDWORD, *LPDWORD;
typedef LONG* PLONG;
typedef ULONG* PULONG;
typedef BOOL* PBOOL, *LPBOOL;
typedef WORD* PWORD;
typedef uint64_t DWORD64, *PDWORD64, ULONG64, *PULONG64, DWORDLONG;
typedef int64_t LONG64, *PLONG64;
typedef uintptr_t ULONG_PTR, *PULONG_PTR, DWORD_PTR, *PDWORD_PTR, UINT_PTR;
typedef intptr_t LONG_PTR, INT_PTR, SSIZE_T;
typedef LONG NTSTATUS;
typedef UINT_PTR WPARAM;
typedef LONG_PTR LPARAM, LRESULT;
typedef WORD ATOM;
typedef HANDLE HINSTANCE, HGLOBAL, HRSRC, HCURSOR, HICON, HBRUSH, HMENU, HBITMAP, HGDIOBJ, HFONT, HLOCAL;
typedef intptr_t (*FARPROC)();
typedef int16_t INT16;
typedef int64_t INT64;
typedef char TCHAR;

#ifndef MAX_PATH
#define MAX_PATH 260
#endif
#define INFINITE 0xFFFFFFFFu
#define INVALID_HANDLE_VALUE (reinterpret_cast<HANDLE>(intptr_t(-1)))
#define CALLBACK
#define APIENTRY
#define NTAPI
#define FORCEINLINE inline __attribute__((always_inline))
#define DECLSPEC_NOINLINE __attribute__((noinline))
#define UNREFERENCED_PARAMETER(x) (void)(x)
#define MAKEINTRESOURCEA(i) (reinterpret_cast<const char*>(uintptr_t(uint16_t(i))))
#define MAKEINTRESOURCEW(i) (reinterpret_cast<const wchar_t*>(uintptr_t(uint16_t(i))))
#define LOWORD(l) (WORD(DWORD_PTR(l) & 0xFFFF))
#define HIWORD(l) (WORD((DWORD_PTR(l) >> 16) & 0xFFFF))
#define LOBYTE(w) (BYTE(DWORD_PTR(w) & 0xFF))
#define MAKELONG(a, b) (LONG(WORD(a) | (DWORD(WORD(b)) << 16)))
#define _countof(a) (sizeof(a) / sizeof((a)[0]))
#define ARRAYSIZE(a) _countof(a)
#define ZeroMemory(p, n) std::memset((p), 0, (n))
#define SecureZeroMemory(p, n) std::memset((p), 0, (n))
#define CopyMemory(d, s, n) std::memcpy((d), (s), (n))
#define FillMemory(d, n, v) std::memset((d), (v), (n))
#define MAXDWORD 0xFFFFFFFFu

typedef union _ULARGE_INTEGER {
    struct { DWORD LowPart; DWORD HighPart; };
    struct { DWORD LowPart; DWORD HighPart; } u;
    ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;
typedef LARGE_INTEGER* PLARGE_INTEGER;

typedef struct _FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; } FILETIME, *PFILETIME, *LPFILETIME;
typedef struct _SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;

// ---- Errors --------------------------------------------------------------------------------
#define ERROR_SUCCESS 0L
#define NO_ERROR 0L
#define ERROR_INVALID_FUNCTION 1L
#define ERROR_FILE_NOT_FOUND 2L
#define ERROR_PATH_NOT_FOUND 3L
#define ERROR_TOO_MANY_OPEN_FILES 4L
#define ERROR_ACCESS_DENIED 5L
#define ERROR_INVALID_HANDLE 6L
#define ERROR_NOT_ENOUGH_MEMORY 8L
#define ERROR_OUTOFMEMORY 14L
#define ERROR_NO_MORE_FILES 18L
#define ERROR_WRITE_PROTECT 19L
#define ERROR_NOT_READY 21L
#define ERROR_SHARING_VIOLATION 32L
#define ERROR_LOCK_VIOLATION 33L
#define ERROR_HANDLE_EOF 38L
#define ERROR_NOT_SUPPORTED 50L
#define ERROR_FILE_EXISTS 80L
#define ERROR_INVALID_PARAMETER 87L
#define ERROR_BROKEN_PIPE 109L
#define ERROR_DISK_FULL 112L
#define ERROR_INSUFFICIENT_BUFFER 122L
#define ERROR_INVALID_NAME 123L
#define ERROR_DIR_NOT_EMPTY 145L
#define ERROR_ALREADY_EXISTS 183L
#define ERROR_ENVVAR_NOT_FOUND 203L
#define ERROR_MORE_DATA 234L
#define ERROR_NO_MORE_ITEMS 259L
#define ERROR_PARTIAL_COPY 299L
#define ERROR_IO_PENDING 997L
#define ERROR_NOACCESS 998L
#define ERROR_TIMEOUT 1460L
#define ERROR_DEVICE_NOT_CONNECTED 1167L
#define ERROR_NOT_FOUND 1168L
#define ERROR_CANCELLED 1223L
#define ERROR_CRC 23L
#define ERROR_WRITE_FAULT 29L
#define ERROR_NEGATIVE_SEEK 131L
#define ERROR_BUSY 170L
#define ERROR_MR_MID_NOT_FOUND 317L
#define ERROR_OPERATION_ABORTED 995L
#define ERROR_IO_DEVICE 1117L
#define ERROR_NOT_LOGGED_ON 1245L
#define ERROR_FILE_CORRUPT 1392L
#define E_UNEXPECTED ((HRESULT)0x8000FFFF)
#define E_ABORT ((HRESULT)0x80004004)
#define E_ACCESSDENIED ((HRESULT)0x80070005)
#define HRESULT_FROM_WIN32(x) ((HRESULT)(x) <= 0 ? ((HRESULT)(x)) : ((HRESULT)(((x) & 0x0000FFFF) | (7 << 16) | 0x80000000)))

DWORD GetLastError();
void SetLastError(DWORD error);
DWORD Win32ErrorFromErrno(int e);

// ---- Process, threads ----------------------------------------------------------------------
#define CREATE_SUSPENDED 0x4u
#define STACK_SIZE_PARAM_IS_A_RESERVATION 0x10000u
#define THREAD_PRIORITY_IDLE (-15)
#define THREAD_PRIORITY_LOWEST (-2)
#define THREAD_PRIORITY_BELOW_NORMAL (-1)
#define THREAD_PRIORITY_NORMAL 0
#define THREAD_PRIORITY_ABOVE_NORMAL 1
#define THREAD_PRIORITY_HIGHEST 2
#define THREAD_PRIORITY_TIME_CRITICAL 15
#define THREAD_PRIORITY_ERROR_RETURN (0x7FFFFFFF)
#define THREAD_SUSPEND_RESUME 0x0002
#define THREAD_GET_CONTEXT 0x0008
#define THREAD_SET_CONTEXT 0x0010
#define THREAD_QUERY_INFORMATION 0x0040
#define THREAD_SET_INFORMATION 0x0020
#define THREAD_QUERY_LIMITED_INFORMATION 0x0800
#define THREAD_ALL_ACCESS 0x1FFFFF
#define DUPLICATE_SAME_ACCESS 0x2
#define HIGH_PRIORITY_CLASS 0x80
#define ABOVE_NORMAL_PRIORITY_CLASS 0x8000
#define NORMAL_PRIORITY_CLASS 0x20
#define STILL_ACTIVE 259
#define WAIT_OBJECT_0 0u
#define WAIT_ABANDONED 0x80u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xFFFFFFFFu
#define WAIT_IO_COMPLETION 0xC0u

typedef DWORD (*LPTHREAD_START_ROUTINE)(void*);
HANDLE GetCurrentProcess();
HANDLE GetCurrentThread();
DWORD GetCurrentProcessId();
DWORD GetCurrentThreadId();
DWORD GetThreadId(HANDLE thread);
uintptr_t _beginthreadex(void* security, unsigned stackSize, unsigned (*start)(void*), void* arg,
                         unsigned flags, unsigned* threadId);
HANDLE CreateThread(SECURITY_ATTRIBUTES* security, SIZE_T stackSize, LPTHREAD_START_ROUTINE start, void* arg,
                    DWORD flags, DWORD* threadId);
DWORD ResumeThread(HANDLE thread);
DWORD SuspendThread(HANDLE thread);
BOOL SetThreadPriority(HANDLE thread, int priority);
int GetThreadPriority(HANDLE thread);
BOOL SetPriorityClass(HANDLE process, DWORD priorityClass);
DWORD_PTR SetThreadAffinityMask(HANDLE thread, DWORD_PTR mask);
BOOL GetProcessAffinityMask(HANDLE process, DWORD_PTR* processMask, DWORD_PTR* systemMask);
BOOL SetThreadPriorityBoost(HANDLE thread, BOOL disable);
HRESULT SetThreadDescription(HANDLE thread, const wchar_t* name);
BOOL GetExitCodeThread(HANDLE thread, DWORD* code);
BOOL DuplicateHandle(HANDLE sourceProcess, HANDLE source, HANDLE targetProcess, HANDLE* target, DWORD access,
                     BOOL inherit, DWORD options);
BOOL CloseHandle(HANDLE handle);
HANDLE OpenThread(DWORD access, BOOL inherit, DWORD threadId);
void GetCurrentThreadStackLimits(ULONG_PTR* low, ULONG_PTR* high);
[[noreturn]] void ExitProcess(UINT code);
BOOL TerminateProcess(HANDLE process, UINT code);
BOOL IsDebuggerPresent();
inline void DebugBreak() { __builtin_debugtrap(); }
void OutputDebugStringA(const char* text);
void OutputDebugStringW(const wchar_t* text);
inline void YieldProcessor() { _mm_pause(); }
BOOL SwitchToThread();
void Sleep(DWORD ms);
DWORD SleepEx(DWORD ms, BOOL alertable);

typedef struct _SYSTEM_INFO {
    WORD wProcessorArchitecture, wReserved;
    DWORD dwPageSize;
    void* lpMinimumApplicationAddress;
    void* lpMaximumApplicationAddress;
    DWORD_PTR dwActiveProcessorMask;
    DWORD dwNumberOfProcessors, dwProcessorType, dwAllocationGranularity;
    WORD wProcessorLevel, wProcessorRevision;
} SYSTEM_INFO, *LPSYSTEM_INFO;
void GetSystemInfo(SYSTEM_INFO* info);
void GetNativeSystemInfo(SYSTEM_INFO* info);
typedef struct _MEMORYSTATUSEX {
    DWORD dwLength, dwMemoryLoad;
    DWORDLONG ullTotalPhys, ullAvailPhys, ullTotalPageFile, ullAvailPageFile, ullTotalVirtual, ullAvailVirtual,
        ullAvailExtendedVirtual;
} MEMORYSTATUSEX, *LPMEMORYSTATUSEX;
BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX* status);
DWORD GetActiveProcessorCount(WORD group);
#define ALL_PROCESSOR_GROUPS 0xFFFF

// ---- Synchronisation -----------------------------------------------------------------------
typedef struct _RTL_CRITICAL_SECTION { void* impl; } CRITICAL_SECTION, *LPCRITICAL_SECTION, *PCRITICAL_SECTION;
void InitializeCriticalSection(CRITICAL_SECTION* cs);
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION* cs, DWORD spin);
BOOL InitializeCriticalSectionEx(CRITICAL_SECTION* cs, DWORD spin, DWORD flags);
void EnterCriticalSection(CRITICAL_SECTION* cs);
BOOL TryEnterCriticalSection(CRITICAL_SECTION* cs);
void LeaveCriticalSection(CRITICAL_SECTION* cs);
void DeleteCriticalSection(CRITICAL_SECTION* cs);

// SRW locks and condition variables: zero-initialised like Windows (SRWLOCK_INIT = {}).
typedef struct _RTL_SRWLOCK { void* Ptr; } SRWLOCK, *PSRWLOCK;
#define SRWLOCK_INIT {nullptr}
void InitializeSRWLock(SRWLOCK* lock);
void AcquireSRWLockExclusive(SRWLOCK* lock);
void ReleaseSRWLockExclusive(SRWLOCK* lock);
void AcquireSRWLockShared(SRWLOCK* lock);
void ReleaseSRWLockShared(SRWLOCK* lock);
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK* lock);
BOOLEAN TryAcquireSRWLockShared(SRWLOCK* lock);
typedef struct _RTL_CONDITION_VARIABLE { void* Ptr; } CONDITION_VARIABLE, *PCONDITION_VARIABLE;
#define CONDITION_VARIABLE_INIT {nullptr}
#define CONDITION_VARIABLE_LOCKMODE_SHARED 0x1
void InitializeConditionVariable(CONDITION_VARIABLE* cv);
BOOL SleepConditionVariableSRW(CONDITION_VARIABLE* cv, SRWLOCK* lock, DWORD ms, ULONG flags);
BOOL SleepConditionVariableCS(CONDITION_VARIABLE* cv, CRITICAL_SECTION* cs, DWORD ms);
void WakeConditionVariable(CONDITION_VARIABLE* cv);
void WakeAllConditionVariable(CONDITION_VARIABLE* cv);

BOOL WaitOnAddress(volatile void* address, void* compare, SIZE_T size, DWORD ms);
void WakeByAddressSingle(void* address);
void WakeByAddressAll(void* address);

HANDLE CreateEventA(SECURITY_ATTRIBUTES* security, BOOL manualReset, BOOL initialState, const char* name);
HANDLE CreateEventW(SECURITY_ATTRIBUTES* security, BOOL manualReset, BOOL initialState, const wchar_t* name);
#define CREATE_EVENT_MANUAL_RESET 0x1
#define CREATE_EVENT_INITIAL_SET 0x2
#define EVENT_ALL_ACCESS 0x1F0003
HANDLE CreateEventExW(SECURITY_ATTRIBUTES* security, const wchar_t* name, DWORD flags, DWORD access);
BOOL SetEvent(HANDLE event);
BOOL ResetEvent(HANDLE event);
HANDLE CreateSemaphoreA(SECURITY_ATTRIBUTES* security, LONG initial, LONG maximum, const char* name);
HANDLE CreateSemaphoreW(SECURITY_ATTRIBUTES* security, LONG initial, LONG maximum, const wchar_t* name);
BOOL ReleaseSemaphore(HANDLE semaphore, LONG count, LONG* previous);
HANDLE CreateMutexA(SECURITY_ATTRIBUTES* security, BOOL owner, const char* name);
HANDLE CreateMutexW(SECURITY_ATTRIBUTES* security, BOOL owner, const wchar_t* name);
BOOL ReleaseMutex(HANDLE mutex);
DWORD WaitForSingleObject(HANDLE handle, DWORD ms);
DWORD WaitForSingleObjectEx(HANDLE handle, DWORD ms, BOOL alertable);
DWORD WaitForMultipleObjects(DWORD count, const HANDLE* handles, BOOL all, DWORD ms);
// Waitable timers: a relative or absolute due time in 100 ns units, no period.
#define CREATE_WAITABLE_TIMER_MANUAL_RESET 0x1
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x2
#define TIMER_ALL_ACCESS 0x1F0003
HANDLE CreateWaitableTimerExW(SECURITY_ATTRIBUTES* security, const wchar_t* name, DWORD flags, DWORD access);
HANDLE CreateWaitableTimerW(SECURITY_ATTRIBUTES* security, BOOL manualReset, const wchar_t* name);
typedef void (*PTIMERAPCROUTINE)(void*, DWORD, DWORD);
BOOL SetWaitableTimer(HANDLE timer, const LARGE_INTEGER* due, LONG period, PTIMERAPCROUTINE apc, void* arg, BOOL resume);
BOOL SetWaitableTimerEx(HANDLE timer, const LARGE_INTEGER* due, LONG period, PTIMERAPCROUTINE apc, void* arg,
                        void* reason, ULONG delay);
BOOL CancelWaitableTimer(HANDLE timer);

// Interlocked*: any integer width (LONG is 32-bit, but the runtime also passes long).
template <typename T> inline T InterlockedIncrement(volatile T* p) { return __atomic_add_fetch(p, 1, __ATOMIC_SEQ_CST); }
template <typename T> inline T InterlockedDecrement(volatile T* p) { return __atomic_sub_fetch(p, 1, __ATOMIC_SEQ_CST); }
template <typename T, typename V> inline T InterlockedExchange(volatile T* p, V v) { return __atomic_exchange_n(p, T(v), __ATOMIC_SEQ_CST); }
template <typename T, typename V> inline T InterlockedExchangeAdd(volatile T* p, V v) { return __atomic_fetch_add(p, T(v), __ATOMIC_SEQ_CST); }
template <typename T, typename V> inline T InterlockedAdd(volatile T* p, V v) { return __atomic_add_fetch(p, T(v), __ATOMIC_SEQ_CST); }
template <typename T, typename V> inline T InterlockedOr(volatile T* p, V v) { return __atomic_fetch_or(p, T(v), __ATOMIC_SEQ_CST); }
template <typename T, typename V> inline T InterlockedAnd(volatile T* p, V v) { return __atomic_fetch_and(p, T(v), __ATOMIC_SEQ_CST); }
template <typename T, typename V> inline T InterlockedXor(volatile T* p, V v) { return __atomic_fetch_xor(p, T(v), __ATOMIC_SEQ_CST); }
template <typename T, typename V, typename C> inline T InterlockedCompareExchange(volatile T* p, V v, C c)
{
    T expected = T(c);
    __atomic_compare_exchange_n(p, &expected, T(v), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
template <typename T, typename V> inline T* InterlockedExchangePointer(T* volatile* p, V v)
{
    return __atomic_exchange_n(p, (T*)(v), __ATOMIC_SEQ_CST);
}
template <typename T, typename V, typename C> inline T* InterlockedCompareExchangePointer(T* volatile* p, V v, C c)
{
    T* expected = (T*)(c);
    __atomic_compare_exchange_n(p, &expected, (T*)(v), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
    return expected;
}
#define InterlockedIncrement64 InterlockedIncrement
#define InterlockedDecrement64 InterlockedDecrement
#define InterlockedExchange64 InterlockedExchange
#define InterlockedExchangeAdd64 InterlockedExchangeAdd
#define InterlockedAdd64 InterlockedAdd
#define InterlockedOr64 InterlockedOr
#define InterlockedAnd64 InterlockedAnd
#define InterlockedCompareExchange64 InterlockedCompareExchange
#define InterlockedIncrement16 InterlockedIncrement
#define InterlockedCompareExchange16 InterlockedCompareExchange
#define InterlockedExchange8 InterlockedExchange
#define InterlockedOr8 InterlockedOr
#define _InterlockedIncrement InterlockedIncrement
#define _InterlockedDecrement InterlockedDecrement
#define _InterlockedExchange InterlockedExchange
#define _InterlockedExchangeAdd InterlockedExchangeAdd
#define _InterlockedCompareExchange InterlockedCompareExchange
#define _InterlockedOr InterlockedOr
#define _InterlockedAnd InterlockedAnd
#define _InterlockedIncrement64 InterlockedIncrement
#define _InterlockedExchange64 InterlockedExchange
#define _InterlockedExchangeAdd64 InterlockedExchangeAdd
#define _InterlockedCompareExchange64 InterlockedCompareExchange
#define MemoryBarrier() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define _ReadWriteBarrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)
#define _ReadBarrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)
#define _WriteBarrier() __atomic_signal_fence(__ATOMIC_SEQ_CST)

// ---- Intrinsics (MSVC spellings) -----------------------------------------------------------
inline unsigned short _byteswap_ushort(unsigned short v) { return __builtin_bswap16(v); }
inline uint32_t _byteswap_ulong(uint32_t v) { return __builtin_bswap32(v); }
inline uint64_t _byteswap_uint64(uint64_t v) { return __builtin_bswap64(v); }
template <typename I> inline unsigned char _BitScanForward(I* index, uint32_t mask)
{ if (!mask) return 0; *index = I(__builtin_ctz(mask)); return 1; }
template <typename I> inline unsigned char _BitScanReverse(I* index, uint32_t mask)
{ if (!mask) return 0; *index = I(31 - __builtin_clz(mask)); return 1; }
template <typename I> inline unsigned char _BitScanForward64(I* index, uint64_t mask)
{ if (!mask) return 0; *index = I(__builtin_ctzll(mask)); return 1; }
template <typename I> inline unsigned char _BitScanReverse64(I* index, uint64_t mask)
{ if (!mask) return 0; *index = I(63 - __builtin_clzll(mask)); return 1; }
inline unsigned __popcnt(unsigned v) { return __builtin_popcount(v); }
inline uint64_t __popcnt64(uint64_t v) { return __builtin_popcountll(v); }
inline uint64_t __umulh(uint64_t a, uint64_t b) { return uint64_t((unsigned __int128)a * b >> 64); }
inline uint64_t _umul128(uint64_t a, uint64_t b, uint64_t* high)
{ unsigned __int128 r = (unsigned __int128)a * b; *high = uint64_t(r >> 64); return uint64_t(r); }
// _rotl/_rotr/_rotl64 come from <x86intrin.h> (ia32intrin.h).
#define __debugbreak() __builtin_debugtrap()
#define __assume(x) __builtin_assume(x)
#define __forceinline inline __attribute__((always_inline))
#define __noop(...) ((void)0)

// ---- Time ----------------------------------------------------------------------------------
BOOL QueryPerformanceCounter(LARGE_INTEGER* counter);
BOOL QueryPerformanceFrequency(LARGE_INTEGER* frequency);
ULONGLONG GetTickCount64();
DWORD GetTickCount();
DWORD timeGetTime();
UINT timeBeginPeriod(UINT ms);
UINT timeEndPeriod(UINT ms);
#define TIMERR_NOERROR 0
typedef struct timecaps_tag { UINT wPeriodMin, wPeriodMax; } TIMECAPS;
UINT timeGetDevCaps(TIMECAPS* caps, UINT size);
void GetSystemTimeAsFileTime(FILETIME* time);
void GetSystemTimePreciseAsFileTime(FILETIME* time);
void GetSystemTime(SYSTEMTIME* time);
void GetLocalTime(SYSTEMTIME* time);
BOOL FileTimeToSystemTime(const FILETIME* fileTime, SYSTEMTIME* systemTime);
BOOL SystemTimeToFileTime(const SYSTEMTIME* systemTime, FILETIME* fileTime);
BOOL FileTimeToLocalFileTime(const FILETIME* fileTime, FILETIME* localTime);

// ---- Strings -------------------------------------------------------------------------------
#define CP_ACP 0
#define CP_OEMCP 1
#define CP_UTF8 65001
#define MB_ERR_INVALID_CHARS 0x8
#define WC_NO_BEST_FIT_CHARS 0x400
#define WC_ERR_INVALID_CHARS 0x80
// wchar_t is UTF-32 on Linux; both functions convert UTF-8 <-> UTF-32 for every code page.
int MultiByteToWideChar(UINT codePage, DWORD flags, const char* text, int bytes, wchar_t* out, int capacity);
int WideCharToMultiByte(UINT codePage, DWORD flags, const wchar_t* text, int chars, char* out, int capacity,
                        const char* defaultChar, BOOL* usedDefault);
// (The CRT spellings - _stricmp, sprintf_s, _wfopen, localtime_s... - are in msvc_crt.h.)

// ---- Environment, modules ------------------------------------------------------------------
DWORD GetEnvironmentVariableA(const char* name, char* buffer, DWORD size);
DWORD GetEnvironmentVariableW(const wchar_t* name, wchar_t* buffer, DWORD size);
BOOL SetEnvironmentVariableA(const char* name, const char* value);
BOOL SetEnvironmentVariableW(const wchar_t* name, const wchar_t* value);
DWORD ExpandEnvironmentStringsW(const wchar_t* text, wchar_t* out, DWORD size);
DWORD GetModuleFileNameA(HMODULE module, char* buffer, DWORD size);
DWORD GetModuleFileNameW(HMODULE module, wchar_t* buffer, DWORD size);
HMODULE GetModuleHandleA(const char* name);
HMODULE GetModuleHandleW(const wchar_t* name);
#define GET_MODULE_HANDLE_EX_FLAG_PIN 0x1
#define GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 0x2
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 0x4
BOOL GetModuleHandleExW(DWORD flags, const wchar_t* name, HMODULE* module);
BOOL GetModuleHandleExA(DWORD flags, const char* name, HMODULE* module);
HMODULE LoadLibraryA(const char* name);
HMODULE LoadLibraryW(const wchar_t* name);
#define LOAD_LIBRARY_SEARCH_APPLICATION_DIR 0x200
#define LOAD_LIBRARY_SEARCH_SYSTEM32 0x800
#define LOAD_LIBRARY_SEARCH_DEFAULT_DIRS 0x1000
HMODULE LoadLibraryExW(const wchar_t* name, HANDLE file, DWORD flags);
HMODULE LoadLibraryExA(const char* name, HANDLE file, DWORD flags);
BOOL FreeLibrary(HMODULE module);
FARPROC GetProcAddress(HMODULE module, const char* name);
DWORD GetCurrentDirectoryA(DWORD size, char* buffer);
DWORD GetCurrentDirectoryW(DWORD size, wchar_t* buffer);
BOOL SetCurrentDirectoryA(const char* path);
BOOL SetCurrentDirectoryW(const wchar_t* path);
DWORD GetTempPathA(DWORD size, char* buffer);
DWORD GetTempPathW(DWORD size, wchar_t* buffer);
// Resources: the shader sources game.rc embeds on Windows are compiled in on Linux
// (generated linux_resources.cpp), under the same RCDATA ids.
#define RT_RCDATA MAKEINTRESOURCEA(10)
HRSRC FindResourceA(HMODULE module, const char* name, const char* type);
HRSRC FindResourceW(HMODULE module, const wchar_t* name, const wchar_t* type);
HGLOBAL LoadResource(HMODULE module, HRSRC resource);
void* LockResource(HGLOBAL data);
DWORD SizeofResource(HMODULE module, HRSRC resource);

// ---- Files ---------------------------------------------------------------------------------
#define GENERIC_READ 0x80000000u
#define GENERIC_WRITE 0x40000000u
#define GENERIC_EXECUTE 0x20000000u
#define GENERIC_ALL 0x10000000u
#define FILE_READ_DATA 0x1
#define FILE_WRITE_DATA 0x2
#define FILE_APPEND_DATA 0x4
#define FILE_READ_ATTRIBUTES 0x80
#define FILE_WRITE_ATTRIBUTES 0x100
#define DELETE 0x10000
#define SYNCHRONIZE 0x100000
#define FILE_SHARE_READ 0x1
#define FILE_SHARE_WRITE 0x2
#define FILE_SHARE_DELETE 0x4
#define CREATE_NEW 1
#define CREATE_ALWAYS 2
#define OPEN_EXISTING 3
#define OPEN_ALWAYS 4
#define TRUNCATE_EXISTING 5
#define FILE_ATTRIBUTE_READONLY 0x1
#define FILE_ATTRIBUTE_HIDDEN 0x2
#define FILE_ATTRIBUTE_SYSTEM 0x4
#define FILE_ATTRIBUTE_DIRECTORY 0x10
#define FILE_ATTRIBUTE_ARCHIVE 0x20
#define FILE_ATTRIBUTE_NORMAL 0x80
#define FILE_ATTRIBUTE_TEMPORARY 0x100
#define FILE_ATTRIBUTE_REPARSE_POINT 0x400
#define INVALID_FILE_ATTRIBUTES 0xFFFFFFFFu
#define INVALID_FILE_SIZE 0xFFFFFFFFu
#define INVALID_SET_FILE_POINTER 0xFFFFFFFFu
#define FILE_FLAG_WRITE_THROUGH 0x80000000u
#define FILE_FLAG_OVERLAPPED 0x40000000u
#define FILE_FLAG_NO_BUFFERING 0x20000000u
#define FILE_FLAG_RANDOM_ACCESS 0x10000000u
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000u
#define FILE_FLAG_DELETE_ON_CLOSE 0x04000000u
#define FILE_FLAG_BACKUP_SEMANTICS 0x02000000u
#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define FILE_END 2
#define FILE_TYPE_UNKNOWN 0
#define FILE_TYPE_DISK 1
#define FILE_TYPE_CHAR 2
#define FILE_TYPE_PIPE 3
#define MOVEFILE_REPLACE_EXISTING 0x1
#define MOVEFILE_COPY_ALLOWED 0x2
#define MOVEFILE_WRITE_THROUGH 0x8
#define STD_INPUT_HANDLE ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE ((DWORD)-12)

typedef struct _OVERLAPPED {
    ULONG_PTR Internal, InternalHigh;
    union { struct { DWORD Offset; DWORD OffsetHigh; }; void* Pointer; };
    HANDLE hEvent;
} OVERLAPPED, *LPOVERLAPPED;
typedef struct _WIN32_FILE_ATTRIBUTE_DATA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA, *LPWIN32_FILE_ATTRIBUTE_DATA;
typedef enum _GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard, GetFileExMaxInfoLevel } GET_FILEEX_INFO_LEVELS;
typedef struct _WIN32_FIND_DATAW {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    wchar_t cFileName[MAX_PATH];
    wchar_t cAlternateFileName[14];
} WIN32_FIND_DATAW, *LPWIN32_FIND_DATAW;
typedef struct _WIN32_FIND_DATAA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
    char cFileName[MAX_PATH];
    char cAlternateFileName[14];
} WIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;
typedef enum _FINDEX_INFO_LEVELS { FindExInfoStandard, FindExInfoBasic } FINDEX_INFO_LEVELS;
typedef enum _FINDEX_SEARCH_OPS { FindExSearchNameMatch, FindExSearchLimitToDirectories } FINDEX_SEARCH_OPS;
#define FIND_FIRST_EX_LARGE_FETCH 0x2
typedef struct _BY_HANDLE_FILE_INFORMATION {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
    DWORD dwVolumeSerialNumber, nFileSizeHigh, nFileSizeLow, nNumberOfLinks, nFileIndexHigh, nFileIndexLow;
} BY_HANDLE_FILE_INFORMATION, *LPBY_HANDLE_FILE_INFORMATION;

HANDLE CreateFileA(const char* path, DWORD access, DWORD share, SECURITY_ATTRIBUTES* security, DWORD disposition,
                   DWORD flags, HANDLE templateFile);
HANDLE CreateFileW(const wchar_t* path, DWORD access, DWORD share, SECURITY_ATTRIBUTES* security, DWORD disposition,
                   DWORD flags, HANDLE templateFile);
BOOL ReadFile(HANDLE file, void* buffer, DWORD bytes, DWORD* read, OVERLAPPED* overlapped);
BOOL WriteFile(HANDLE file, const void* buffer, DWORD bytes, DWORD* written, OVERLAPPED* overlapped);
BOOL SetFilePointerEx(HANDLE file, LARGE_INTEGER distance, LARGE_INTEGER* newPosition, DWORD method);
DWORD SetFilePointer(HANDLE file, LONG distance, LONG* high, DWORD method);
BOOL GetFileSizeEx(HANDLE file, LARGE_INTEGER* size);
DWORD GetFileSize(HANDLE file, DWORD* high);
BOOL SetEndOfFile(HANDLE file);
BOOL FlushFileBuffers(HANDLE file);
DWORD GetFileType(HANDLE file);
BOOL GetFileTime(HANDLE file, FILETIME* creation, FILETIME* access, FILETIME* write);
BOOL GetFileInformationByHandle(HANDLE file, BY_HANDLE_FILE_INFORMATION* info);
HANDLE GetStdHandle(DWORD which);
DWORD GetFileAttributesA(const char* path);
DWORD GetFileAttributesW(const wchar_t* path);
BOOL GetFileAttributesExA(const char* path, GET_FILEEX_INFO_LEVELS level, void* info);
BOOL GetFileAttributesExW(const wchar_t* path, GET_FILEEX_INFO_LEVELS level, void* info);
BOOL SetFileAttributesW(const wchar_t* path, DWORD attributes);
BOOL CreateDirectoryA(const char* path, SECURITY_ATTRIBUTES* security);
BOOL CreateDirectoryW(const wchar_t* path, SECURITY_ATTRIBUTES* security);
BOOL RemoveDirectoryA(const char* path);
BOOL RemoveDirectoryW(const wchar_t* path);
BOOL DeleteFileA(const char* path);
BOOL DeleteFileW(const wchar_t* path);
BOOL MoveFileA(const char* from, const char* to);
BOOL MoveFileW(const wchar_t* from, const wchar_t* to);
BOOL MoveFileExA(const char* from, const char* to, DWORD flags);
BOOL MoveFileExW(const wchar_t* from, const wchar_t* to, DWORD flags);
BOOL CopyFileA(const char* from, const char* to, BOOL failIfExists);
BOOL CopyFileW(const wchar_t* from, const wchar_t* to, BOOL failIfExists);
HANDLE FindFirstFileA(const char* pattern, WIN32_FIND_DATAA* data);
HANDLE FindFirstFileW(const wchar_t* pattern, WIN32_FIND_DATAW* data);
HANDLE FindFirstFileExW(const wchar_t* pattern, FINDEX_INFO_LEVELS level, void* data, FINDEX_SEARCH_OPS op,
                        void* filter, DWORD flags);
HANDLE FindFirstFileExA(const char* pattern, FINDEX_INFO_LEVELS level, void* data, FINDEX_SEARCH_OPS op,
                        void* filter, DWORD flags);
BOOL FindNextFileA(HANDLE find, WIN32_FIND_DATAA* data);
BOOL FindNextFileW(HANDLE find, WIN32_FIND_DATAW* data);
BOOL FindClose(HANDLE find);
DWORD GetFullPathNameW(const wchar_t* path, DWORD size, wchar_t* buffer, wchar_t** filePart);
DWORD GetFullPathNameA(const char* path, DWORD size, char* buffer, char** filePart);
BOOL CreatePipe(HANDLE* readPipe, HANDLE* writePipe, SECURITY_ATTRIBUTES* security, DWORD size);
BOOL PeekNamedPipe(HANDLE pipe, void* buffer, DWORD size, DWORD* read, DWORD* available, DWORD* left);
#define PAGE_NOACCESS 0x01
#define PAGE_READONLY 0x02
#define PAGE_READWRITE 0x04
#define PAGE_WRITECOPY 0x08
#define PAGE_EXECUTE 0x10
#define PAGE_EXECUTE_READ 0x20
#define PAGE_EXECUTE_READWRITE 0x40
#define PAGE_EXECUTE_WRITECOPY 0x80
#define PAGE_GUARD 0x100
#define PAGE_NOCACHE 0x200
#define PAGE_WRITECOMBINE 0x400
#define FILE_MAP_WRITE 0x2
#define FILE_MAP_READ 0x4
#define FILE_MAP_ALL_ACCESS 0xF001F
// File mappings: read-only views of a whole file.
HANDLE CreateFileMappingW(HANDLE file, SECURITY_ATTRIBUTES* security, DWORD protect, DWORD sizeHigh, DWORD sizeLow,
                          const wchar_t* name);
HANDLE CreateFileMappingA(HANDLE file, SECURITY_ATTRIBUTES* security, DWORD protect, DWORD sizeHigh, DWORD sizeLow,
                          const char* name);
void* MapViewOfFile(HANDLE mapping, DWORD access, DWORD offsetHigh, DWORD offsetLow, SIZE_T bytes);
BOOL UnmapViewOfFile(const void* view);

// INI files (settings.ini): Windows' profile API on a small reader/writer.
UINT GetPrivateProfileIntA(const char* section, const char* key, int fallback, const char* path);
DWORD GetPrivateProfileStringA(const char* section, const char* key, const char* fallback, char* out, DWORD size,
                               const char* path);
BOOL WritePrivateProfileStringA(const char* section, const char* key, const char* value, const char* path);
UINT GetPrivateProfileIntW(const wchar_t* section, const wchar_t* key, int fallback, const wchar_t* path);
DWORD GetPrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* fallback, wchar_t* out,
                               DWORD size, const wchar_t* path);
BOOL WritePrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* value, const wchar_t* path);

// ---- Virtual memory, exceptions (win32_memory.cpp) -----------------------------------------
#define MEM_COMMIT 0x1000
#define MEM_RESERVE 0x2000
#define MEM_DECOMMIT 0x4000
#define MEM_RELEASE 0x8000
#define MEM_FREE 0x10000
#define MEM_PRIVATE 0x20000
#define MEM_MAPPED 0x40000
#define MEM_RESET 0x80000
#define MEM_TOP_DOWN 0x100000
#define MEM_WRITE_WATCH 0x200000
#define MEM_IMAGE 0x1000000
#define MEM_LARGE_PAGES 0x20000000
#define WRITE_WATCH_FLAG_RESET 0x1
typedef struct _MEMORY_BASIC_INFORMATION {
    void* BaseAddress;
    void* AllocationBase;
    DWORD AllocationProtect;
    WORD PartitionId;
    SIZE_T RegionSize;
    DWORD State, Protect, Type;
} MEMORY_BASIC_INFORMATION, *PMEMORY_BASIC_INFORMATION;
void* VirtualAlloc(void* address, SIZE_T bytes, DWORD type, DWORD protect);
BOOL VirtualFree(void* address, SIZE_T bytes, DWORD type);
BOOL VirtualProtect(void* address, SIZE_T bytes, DWORD protect, DWORD* oldProtect);
SIZE_T VirtualQuery(const void* address, MEMORY_BASIC_INFORMATION* info, SIZE_T size);
UINT GetWriteWatch(DWORD flags, void* base, SIZE_T bytes, void** addresses, ULONG_PTR* count, ULONG* granularity);
UINT ResetWriteWatch(void* base, SIZE_T bytes);
BOOL FlushInstructionCache(HANDLE process, const void* address, SIZE_T bytes);
BOOL ReadProcessMemory(HANDLE process, const void* address, void* buffer, SIZE_T bytes, SIZE_T* read);
// Kernel writes (read(2), recv(2)) into a write-watched guest page do not fault; open the
// range first (counts it as written). ReadFile does this itself.
void Win32PrepareHostWrite(void* address, SIZE_T bytes);
// Whether [address, +bytes) lies in the write-watched guest reservation.
bool Win32InWatchedGuest(const void* address, SIZE_T bytes);
// After loading a library that may install fault handlers (Steam): ours first again.
void Win32ReclaimSignalHandlers(const char* after);

#define EXCEPTION_MAXIMUM_PARAMETERS 15
#define EXCEPTION_ACCESS_VIOLATION ((DWORD)0xC0000005L)
#define STATUS_ACCESS_VIOLATION ((DWORD)0xC0000005L)
#define EXCEPTION_GUARD_PAGE ((DWORD)0x80000001L)
#define STATUS_GUARD_PAGE_VIOLATION ((DWORD)0x80000001L)
#define EXCEPTION_DATATYPE_MISALIGNMENT ((DWORD)0x80000002L)
#define EXCEPTION_BREAKPOINT ((DWORD)0x80000003L)
#define EXCEPTION_SINGLE_STEP ((DWORD)0x80000004L)
#define EXCEPTION_ILLEGAL_INSTRUCTION ((DWORD)0xC000001DL)
#define EXCEPTION_INT_DIVIDE_BY_ZERO ((DWORD)0xC0000094L)
#define EXCEPTION_INT_OVERFLOW ((DWORD)0xC0000095L)
#define EXCEPTION_STACK_OVERFLOW ((DWORD)0xC00000FDL)
#define EXCEPTION_IN_PAGE_ERROR ((DWORD)0xC0000006L)
#define EXCEPTION_FLT_DENORMAL_OPERAND ((DWORD)0xC000008DL)
#define EXCEPTION_FLT_DIVIDE_BY_ZERO ((DWORD)0xC000008EL)
#define EXCEPTION_FLT_INEXACT_RESULT ((DWORD)0xC000008FL)
#define EXCEPTION_FLT_INVALID_OPERATION ((DWORD)0xC0000090L)
#define EXCEPTION_FLT_OVERFLOW ((DWORD)0xC0000091L)
#define EXCEPTION_FLT_STACK_CHECK ((DWORD)0xC0000092L)
#define EXCEPTION_FLT_UNDERFLOW ((DWORD)0xC0000093L)
#define STATUS_FLOAT_DENORMAL_OPERAND ((DWORD)0xC000008DL)
#define STATUS_FLOAT_DIVIDE_BY_ZERO ((DWORD)0xC000008EL)
#define STATUS_FLOAT_INEXACT_RESULT ((DWORD)0xC000008FL)
#define STATUS_FLOAT_INVALID_OPERATION ((DWORD)0xC0000090L)
#define STATUS_FLOAT_OVERFLOW ((DWORD)0xC0000091L)
#define STATUS_FLOAT_UNDERFLOW ((DWORD)0xC0000093L)
#define STATUS_FLOAT_MULTIPLE_FAULTS ((DWORD)0xC00002B4L)
#define STATUS_FLOAT_MULTIPLE_TRAPS ((DWORD)0xC00002B5L)
#define EXCEPTION_PRIV_INSTRUCTION ((DWORD)0xC0000096L)
#define EXCEPTION_NONCONTINUABLE_EXCEPTION ((DWORD)0xC0000025L)
#define EXCEPTION_CONTINUE_EXECUTION (-1)
#define EXCEPTION_CONTINUE_SEARCH 0
#define EXCEPTION_EXECUTE_HANDLER 1
typedef struct _EXCEPTION_RECORD {
    DWORD ExceptionCode, ExceptionFlags;
    struct _EXCEPTION_RECORD* ExceptionRecord;
    void* ExceptionAddress;
    DWORD NumberParameters;
    ULONG_PTR ExceptionInformation[EXCEPTION_MAXIMUM_PARAMETERS];
} EXCEPTION_RECORD, *PEXCEPTION_RECORD;
typedef struct alignas(16) _M128A { ULONGLONG Low; LONGLONG High; } M128A;
// x64 register context, filled from (and written back to) the signal's ucontext.
typedef struct alignas(16) _CONTEXT {
    DWORD64 P1Home, P2Home, P3Home, P4Home, P5Home, P6Home;
    DWORD ContextFlags, MxCsr;
    WORD SegCs, SegDs, SegEs, SegFs, SegGs, SegSs;
    DWORD EFlags;
    DWORD64 Dr0, Dr1, Dr2, Dr3, Dr6, Dr7;
    DWORD64 Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8, R9, R10, R11, R12, R13, R14, R15, Rip;
    M128A Xmm[16];
    struct { WORD ControlWord, StatusWord; DWORD MxCsr, MxCsr_Mask; } FltSave;   // MxCsr mirrors the field above
    DWORD64 DebugControl, LastBranchToRip, LastBranchFromRip, LastExceptionToRip, LastExceptionFromRip;
} CONTEXT, *PCONTEXT;
#define CONTEXT_AMD64 0x00100000L
#define CONTEXT_CONTROL (CONTEXT_AMD64 | 0x1L)
#define CONTEXT_INTEGER (CONTEXT_AMD64 | 0x2L)
#define CONTEXT_FLOATING_POINT (CONTEXT_AMD64 | 0x8L)
#define CONTEXT_DEBUG_REGISTERS (CONTEXT_AMD64 | 0x10L)
#define CONTEXT_FULL (CONTEXT_CONTROL | CONTEXT_INTEGER | CONTEXT_FLOATING_POINT)
#define CONTEXT_ALL (CONTEXT_FULL | CONTEXT_DEBUG_REGISTERS)
typedef struct _EXCEPTION_POINTERS {
    EXCEPTION_RECORD* ExceptionRecord;
    CONTEXT* ContextRecord;
} EXCEPTION_POINTERS, *PEXCEPTION_POINTERS, *LPEXCEPTION_POINTERS;
typedef LONG (*PVECTORED_EXCEPTION_HANDLER)(EXCEPTION_POINTERS*);
typedef LONG (*LPTOP_LEVEL_EXCEPTION_FILTER)(EXCEPTION_POINTERS*);
typedef LPTOP_LEVEL_EXCEPTION_FILTER PTOP_LEVEL_EXCEPTION_FILTER;
// Vectored handlers run in the SIGSEGV/SIGBUS/SIGILL/SIGFPE/SIGTRAP handler of the faulting
// thread, as Windows runs them on the faulting thread; CONTINUE_EXECUTION resumes there.
void* AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER handler);
ULONG RemoveVectoredExceptionHandler(void* handle);
LPTOP_LEVEL_EXCEPTION_FILTER SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter);
BOOL GetThreadContext(HANDLE thread, CONTEXT* context);
BOOL SetThreadContext(HANDLE thread, const CONTEXT* context);
void RtlCaptureContext(CONTEXT* context);
typedef struct _RUNTIME_FUNCTION { DWORD BeginAddress, EndAddress, UnwindData; } RUNTIME_FUNCTION, *PRUNTIME_FUNCTION;
#define UNW_FLAG_NHANDLER 0x0
#define UNW_FLAG_EHANDLER 0x1
#define UNW_FLAG_UHANDLER 0x2
PRUNTIME_FUNCTION RtlLookupFunctionEntry(DWORD64 pc, DWORD64* imageBase, void* history);
void* RtlVirtualUnwind(DWORD type, DWORD64 imageBase, DWORD64 pc, PRUNTIME_FUNCTION entry, CONTEXT* context,
                       void** handlerData, DWORD64* establisher, void* pointers);
USHORT RtlCaptureStackBackTrace(ULONG skip, ULONG count, void** frames, ULONG* hash);
// No SEH (__try/__except) here. The call sites that recover from a fault use Win32Try instead
// (sigsetjmp): a fault no vectored handler took asks `filter`; EXCEPTION_EXECUTE_HANDLER jumps
// back out (Win32Try returns false), as __except(filter) does. C++ objects in the frames left
// are not destroyed (as with SEH in frames without unwinding).
bool Win32TryCall(void (*fn)(void*), void* arg, int (*filter)(EXCEPTION_POINTERS*));
template <typename F> bool Win32Try(F&& body, int (*filter)(EXCEPTION_POINTERS*))
{
    return Win32TryCall([](void* p) { (*static_cast<std::remove_reference_t<F>*>(p))(); }, &body, filter);
}

// ---- Window, input (win32_window.cpp; an HWND is an SDL_Window*) ----------------------------
typedef struct tagMONITORINFO { DWORD cbSize; RECT rcMonitor; RECT rcWork; DWORD dwFlags; } MONITORINFO, *LPMONITORINFO;
typedef struct tagMONITORINFOEXW : MONITORINFO { wchar_t szDevice[32]; } MONITORINFOEXW;
typedef struct tagMONITORINFOEXA : MONITORINFO { char szDevice[32]; } MONITORINFOEXA;
#define MONITOR_DEFAULTTONULL 0
#define MONITOR_DEFAULTTOPRIMARY 1
#define MONITOR_DEFAULTTONEAREST 2
#define MONITORINFOF_PRIMARY 1
HWND GetForegroundWindow();
BOOL SetForegroundWindow(HWND window);
DWORD GetWindowThreadProcessId(HWND window, DWORD* processId);
BOOL IsWindow(HWND window);
BOOL IsWindowVisible(HWND window);
BOOL IsIconic(HWND window);
BOOL GetClientRect(HWND window, RECT* rect);
BOOL GetWindowRect(HWND window, RECT* rect);
BOOL ClientToScreen(HWND window, POINT* point);
BOOL ScreenToClient(HWND window, POINT* point);
BOOL GetCursorPos(POINT* point);
HWND WindowFromPoint(POINT point);
HMONITOR MonitorFromWindow(HWND window, DWORD flags);
HMONITOR MonitorFromPoint(POINT point, DWORD flags);
BOOL GetMonitorInfoW(HMONITOR monitor, MONITORINFO* info);
BOOL GetMonitorInfoA(HMONITOR monitor, MONITORINFO* info);
#define GetMonitorInfo GetMonitorInfoW
int GetSystemMetrics(int index);
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define SM_CMONITORS 80
SHORT GetAsyncKeyState(int vk);
SHORT GetKeyState(int vk);
int MessageBoxA(HWND owner, const char* text, const char* caption, UINT type);
int MessageBoxW(HWND owner, const wchar_t* text, const wchar_t* caption, UINT type);
#define MB_OK 0x0
#define MB_OKCANCEL 0x1
#define MB_YESNO 0x4
#define MB_ICONERROR 0x10
#define MB_ICONWARNING 0x30
#define MB_ICONINFORMATION 0x40
#define MB_SETFOREGROUND 0x10000
#define MB_TOPMOST 0x40000
#define IDOK 1
#define IDCANCEL 2
#define IDYES 6
#define IDNO 7

// Virtual-key codes.
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_CANCEL 0x03
#define VK_MBUTTON 0x04
#define VK_XBUTTON1 0x05
#define VK_XBUTTON2 0x06
#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_CLEAR 0x0C
#define VK_RETURN 0x0D
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_ESCAPE 0x1B
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_SELECT 0x29
#define VK_PRINT 0x2A
#define VK_SNAPSHOT 0x2C
#define VK_INSERT 0x2D
#define VK_DELETE 0x2E
#define VK_HELP 0x2F
#define VK_LWIN 0x5B
#define VK_RWIN 0x5C
#define VK_APPS 0x5D
#define VK_NUMPAD0 0x60
#define VK_NUMPAD1 0x61
#define VK_NUMPAD2 0x62
#define VK_NUMPAD3 0x63
#define VK_NUMPAD4 0x64
#define VK_NUMPAD5 0x65
#define VK_NUMPAD6 0x66
#define VK_NUMPAD7 0x67
#define VK_NUMPAD8 0x68
#define VK_NUMPAD9 0x69
#define VK_MULTIPLY 0x6A
#define VK_ADD 0x6B
#define VK_SEPARATOR 0x6C
#define VK_SUBTRACT 0x6D
#define VK_DECIMAL 0x6E
#define VK_DIVIDE 0x6F
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F4 0x73
#define VK_F5 0x74
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_F9 0x78
#define VK_F10 0x79
#define VK_F11 0x7A
#define VK_F12 0x7B
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
#define VK_LSHIFT 0xA0
#define VK_RSHIFT 0xA1
#define VK_LCONTROL 0xA2
#define VK_RCONTROL 0xA3
#define VK_LMENU 0xA4
#define VK_RMENU 0xA5
#define VK_OEM_1 0xBA
#define VK_OEM_PLUS 0xBB
#define VK_OEM_COMMA 0xBC
#define VK_OEM_MINUS 0xBD
#define VK_OEM_PERIOD 0xBE
#define VK_OEM_2 0xBF
#define VK_OEM_3 0xC0
#define VK_OEM_4 0xDB
#define VK_OEM_5 0xDC
#define VK_OEM_6 0xDD
#define VK_OEM_7 0xDE
#define VK_OEM_8 0xDF
#define VK_OEM_102 0xE2
#define VK_F13 0x7C
#define VK_F14 0x7D
#define VK_F15 0x7E
#define VK_F16 0x7F
#define VK_F17 0x80
#define VK_F18 0x81
#define VK_F19 0x82
#define VK_F20 0x83
#define VK_F21 0x84
#define VK_F22 0x85
#define VK_F23 0x86
#define VK_F24 0x87
#define VK_PROCESSKEY 0xE5
#define VK_PACKET 0xE7

// The game window (kernel_video.cpp creates it): an SDL_Window* as HWND.
void Win32SetGameWindow(HWND window);
HWND Win32GameWindow();

// ---- Odds and ends (win32_misc.cpp) ----------------------------------------------------------
typedef DWORD ACCESS_MASK;
#define FILE_LIST_DIRECTORY 0x1
#define FILE_TRAVERSE 0x20
#define FILE_FLAG_OPEN_REPARSE_POINT 0x00200000u
#define FILE_NAME_NORMALIZED 0x0
#define VOLUME_NAME_DOS 0x0
typedef enum _FILE_INFO_BY_HANDLE_CLASS { FileBasicInfo = 0, FileStandardInfo = 1, FileNameInfo = 2, FileRenameInfo = 3,
    FileDispositionInfo = 4, FileAllocationInfo = 5, FileEndOfFileInfo = 6 } FILE_INFO_BY_HANDLE_CLASS;
typedef struct _FILE_END_OF_FILE_INFO { LARGE_INTEGER EndOfFile; } FILE_END_OF_FILE_INFO;
typedef struct _FILE_DISPOSITION_INFO { BOOLEAN DeleteFile; } FILE_DISPOSITION_INFO;
typedef struct _FILE_RENAME_INFO {
    union { BOOLEAN ReplaceIfExists; DWORD Flags; };
    HANDLE RootDirectory;
    DWORD FileNameLength;
    wchar_t FileName[1];
} FILE_RENAME_INFO;
BOOL SetFileInformationByHandle(HANDLE file, FILE_INFO_BY_HANDLE_CLASS type, void* info, DWORD size);
DWORD GetFinalPathNameByHandleW(HANDLE file, wchar_t* path, DWORD size, DWORD flags);
LONG CompareFileTime(const FILETIME* a, const FILETIME* b);
BOOL SystemTimeToTzSpecificLocalTime(const void* zone, const SYSTEMTIME* utc, SYSTEMTIME* local);
BOOL QueryThreadCycleTime(HANDLE thread, ULONG64* cycles);
DWORD CharLowerBuffW(wchar_t* text, DWORD length);
HRESULT GetThreadDescription(HANDLE thread, wchar_t** name);
HLOCAL LocalFree(HLOCAL memory);
BOOL GetExitCodeProcess(HANDLE process, DWORD* code);
DWORD GetProcessId(HANDLE process);
#define HANDLE_FLAG_INHERIT 0x1
inline BOOL SetHandleInformation(HANDLE, DWORD, DWORD) { return TRUE; }
#define CaptureStackBackTrace RtlCaptureStackBackTrace
// Clipboard (text only, through SDL).
#define CF_TEXT 1
#define CF_UNICODETEXT 13
BOOL OpenClipboard(HWND owner);
BOOL CloseClipboard();
BOOL EmptyClipboard();
HANDLE GetClipboardData(UINT format);
HANDLE SetClipboardData(UINT format, HANDLE data);
void* GlobalLock(HGLOBAL memory);
BOOL GlobalUnlock(HGLOBAL memory);
#define GMEM_MOVEABLE 0x2
HGLOBAL GlobalAlloc(UINT flags, SIZE_T bytes);
HGLOBAL GlobalFree(HGLOBAL memory);
// ShellExecute: "open" a URL or file with xdg-open.
#define SW_HIDE 0
#define SW_SHOWNORMAL 1
#define SW_SHOW 5
HINSTANCE ShellExecuteW(HWND owner, const wchar_t* verb, const wchar_t* file, const wchar_t* parameters,
                        const wchar_t* directory, int show);
HINSTANCE ShellExecuteA(HWND owner, const char* verb, const char* file, const char* parameters, const char* directory, int show);
// SHFileOperation: FO_DELETE only (permanently; Linux has no recycle bin API here).
#define FO_MOVE 0x1
#define FO_COPY 0x2
#define FO_DELETE 0x3
#define FO_RENAME 0x4
#define FOF_SILENT 0x4
#define FOF_NOCONFIRMATION 0x10
#define FOF_ALLOWUNDO 0x40
#define FOF_NOERRORUI 0x400
typedef struct _SHFILEOPSTRUCTW {
    HWND hwnd; UINT wFunc; const wchar_t* pFrom; const wchar_t* pTo; WORD fFlags; BOOL fAnyOperationsAborted;
    void* hNameMappings; const wchar_t* lpszProgressTitle;
} SHFILEOPSTRUCTW;
int SHFileOperationW(SHFILEOPSTRUCTW* operation);
// Toolhelp: no thread enumeration (only diagnostics use it).
#define TH32CS_SNAPTHREAD 0x4
typedef struct tagTHREADENTRY32 { DWORD dwSize, cntUsage, th32ThreadID, th32OwnerProcessID; LONG tpBasePri, tpDeltaPri; DWORD dwFlags; } THREADENTRY32;
inline HANDLE CreateToolhelp32Snapshot(DWORD, DWORD) { SetLastError(ERROR_NOT_SUPPORTED); return INVALID_HANDLE_VALUE; }
inline BOOL Thread32First(HANDLE, THREADENTRY32*) { return FALSE; }
inline BOOL Thread32Next(HANDLE, THREADENTRY32*) { return FALSE; }
inline DWORD K32GetMappedFileNameW(HANDLE, void*, wchar_t*, DWORD) { return 0; }
// MSVC's __cpuid(int[4], leaf).
inline void __cpuid(int regs[4], int leaf)
{
    __asm__ __volatile__("cpuid" : "=a"(regs[0]), "=b"(regs[1]), "=c"(regs[2]), "=d"(regs[3]) : "a"(leaf), "c"(0));
}
inline void __cpuidex(int regs[4], int leaf, int sub)
{
    __asm__ __volatile__("cpuid" : "=a"(regs[0]), "=b"(regs[1]), "=c"(regs[2]), "=d"(regs[3]) : "a"(leaf), "c"(sub));
}
// std::filesystem::path::c_str() is narrow (UTF-8) on Linux: the wide file functions take it too.
inline HANDLE CreateFileW(const char* path, DWORD access, DWORD share, SECURITY_ATTRIBUTES* s, DWORD disposition, DWORD flags, HANDLE t)
{ return CreateFileA(path, access, share, s, disposition, flags, t); }
inline DWORD GetFileAttributesW(const char* path) { return GetFileAttributesA(path); }
inline BOOL GetFileAttributesExW(const char* path, GET_FILEEX_INFO_LEVELS level, void* info) { return GetFileAttributesExA(path, level, info); }
inline BOOL DeleteFileW(const char* path) { return DeleteFileA(path); }
inline BOOL CreateDirectoryW(const char* path, SECURITY_ATTRIBUTES* s) { return CreateDirectoryA(path, s); }
inline BOOL RemoveDirectoryW(const char* path) { return RemoveDirectoryA(path); }
inline BOOL MoveFileExW(const char* from, const char* to, DWORD flags) { return MoveFileExA(from, to, flags); }
inline BOOL MoveFileW(const char* from, const char* to) { return MoveFileA(from, to); }
inline BOOL CopyFileW(const char* from, const char* to, BOOL failIfExists) { return CopyFileA(from, to, failIfExists); }
inline HANDLE FindFirstFileExW(const char* pattern, FINDEX_INFO_LEVELS level, void* data, FINDEX_SEARCH_OPS op, void* filter, DWORD flags)
{ return FindFirstFileExW(Win32Wide(pattern).c_str(), level, data, op, filter, flags); }
inline HANDLE FindFirstFileW(const char* pattern, WIN32_FIND_DATAW* data) { return FindFirstFileW(Win32Wide(pattern).c_str(), data); }

// ---- Executable image header ------------------------------------------------------------------
// GetModuleHandle(nullptr) points at a small PE-style header whose TimeDateStamp is the
// executable's modification time (the runtime reads the link time from it).
typedef struct _IMAGE_FILE_HEADER { WORD Machine, NumberOfSections; DWORD TimeDateStamp, PointerToSymbolTable, NumberOfSymbols; WORD SizeOfOptionalHeader, Characteristics; } IMAGE_FILE_HEADER;
typedef struct _IMAGE_NT_HEADERS64 { DWORD Signature; IMAGE_FILE_HEADER FileHeader; } IMAGE_NT_HEADERS64, IMAGE_NT_HEADERS;
typedef struct _IMAGE_DOS_HEADER { WORD e_magic; WORD e_reserved[29]; LONG e_lfanew; } IMAGE_DOS_HEADER;

// ---- More system information ------------------------------------------------------------------
typedef unsigned int* PUINT;
typedef struct tagVS_FIXEDFILEINFO { DWORD dwSignature, dwStrucVersion, dwFileVersionMS, dwFileVersionLS, dwProductVersionMS,
    dwProductVersionLS, dwFileFlagsMask, dwFileFlags, dwFileOS, dwFileType, dwFileSubtype, dwFileDateMS, dwFileDateLS; } VS_FIXEDFILEINFO;
inline UINT GetSystemDirectoryW(wchar_t*, UINT) { return 0; }
#define PF_SSE3_INSTRUCTIONS_AVAILABLE 13
#define PF_SSSE3_INSTRUCTIONS_AVAILABLE 36
#define PF_SSE4_1_INSTRUCTIONS_AVAILABLE 37
#define PF_SSE4_2_INSTRUCTIONS_AVAILABLE 38
#define PF_AVX_INSTRUCTIONS_AVAILABLE 39
#define PF_AVX2_INSTRUCTIONS_AVAILABLE 40
BOOL IsProcessorFeaturePresent(DWORD feature);
BOOL GetProcessTimes(HANDLE process, FILETIME* creation, FILETIME* exit, FILETIME* kernel, FILETIME* user);
BOOL GetThreadTimes(HANDLE thread, FILETIME* creation, FILETIME* exit, FILETIME* kernel, FILETIME* user);
#define PROCESS_QUERY_LIMITED_INFORMATION 0x1000
#define PROCESS_QUERY_INFORMATION 0x0400
#define PROCESS_TERMINATE 0x0001
inline HANDLE OpenProcess(DWORD, BOOL, DWORD) { SetLastError(ERROR_ACCESS_DENIED); return nullptr; }
inline BOOL QueryFullProcessImageNameW(HANDLE, DWORD, wchar_t*, DWORD*) { return FALSE; }
// Display modes: the refresh rate of a display (by its SDL name, as GetMonitorInfo gives it).
typedef struct _devicemodeW { wchar_t dmDeviceName[32]; WORD dmSpecVersion, dmDriverVersion, dmSize, dmDriverExtra; DWORD dmFields;
    DWORD dmBitsPerPel, dmPelsWidth, dmPelsHeight, dmDisplayFlags, dmDisplayFrequency; } DEVMODEW;
BOOL EnumDisplaySettingsW(const wchar_t* device, DWORD mode, DEVMODEW* out);
// Other windows: there are none the game can see.
#define GW_HWNDNEXT 2
#define GW_HWNDPREV 3
#define GWL_STYLE (-16)
#define GWL_EXSTYLE (-20)
#define WS_EX_TOPMOST 0x8
#define WS_EX_TRANSPARENT 0x20
#define WS_EX_LAYERED 0x80000
#define DWMWA_CLOAKED 14
inline HWND GetWindow(HWND, UINT) { return nullptr; }
inline LONG GetWindowLongA(HWND, int) { return 0; }
inline LONG GetWindowLongW(HWND, int) { return 0; }
inline BOOL SetProcessDPIAware() { return TRUE; }
inline UINT MapVirtualKeyW(UINT, UINT) { return 0; }
// The US layout's letters, digits and space (the lounge's chat line).
inline int ToUnicode(UINT vk, UINT, const BYTE* state, wchar_t* text, int size, UINT)
{
    const bool up = (state[0x10] & 0x80) != 0 || ((state[0x14] & 1) && vk >= 'A' && vk <= 'Z');
    if (size < 1) return 0;
    if (vk >= 'A' && vk <= 'Z') { text[0] = wchar_t(up ? vk : vk + 32); return 1; }
    if ((vk >= '0' && vk <= '9' && !up) || vk == ' ') { text[0] = wchar_t(vk); return 1; }
    return 0;
}
inline int GetClassNameA(HWND, char* name, int size) { if (size > 0) name[0] = 0; return 0; }
inline int GetWindowTextA(HWND, char* text, int size) { if (size > 0) text[0] = 0; return 0; }
// MCI plays the lounge's own music file on Windows; here its calls fail and the game's music stays.
typedef DWORD MCIERROR;
inline MCIERROR mciSendStringW(const wchar_t*, wchar_t*, UINT, HWND) { return 1; }
inline BOOL mciGetErrorStringW(MCIERROR, wchar_t* text, UINT size) { if (size > 0) wcsncpy(text, L"not on Linux", size - 1), text[size - 1] = 0; return TRUE; }
#ifndef MAPVK_VK_TO_VSC
#define MAPVK_VK_TO_VSC 0
#endif
inline int GetClassNameW(HWND, wchar_t* name, int size) { if (size > 0) name[0] = 0; return 0; }
inline int GetWindowTextW(HWND, wchar_t* text, int size) { if (size > 0) text[0] = 0; return 0; }
inline HRESULT DwmGetWindowAttribute(HWND, DWORD, void*, DWORD) { return E_FAIL; }
inline BOOL IntersectRect(RECT* out, const RECT* a, const RECT* b)
{
    out->left = a->left > b->left ? a->left : b->left; out->top = a->top > b->top ? a->top : b->top;
    out->right = a->right < b->right ? a->right : b->right; out->bottom = a->bottom < b->bottom ? a->bottom : b->bottom;
    if (out->left >= out->right || out->top >= out->bottom) { *out = {}; return FALSE; }
    return TRUE;
}
inline BOOL PtInRect(const RECT* r, POINT p) { return p.x >= r->left && p.x < r->right && p.y >= r->top && p.y < r->bottom; }
#define IS_HIGH_SURROGATE(c) (((c) & 0xFC00) == 0xD800)
#define IS_LOW_SURROGATE(c) (((c) & 0xFC00) == 0xDC00)

// ---- GDI text into a DIB (win32_gdi.cpp): what the toast notifications draw with. The glyphs are
// SDL's built-in 8x8 debug font, scaled to the font height (ASCII; other characters show as '?').
typedef struct tagBITMAPINFOHEADER { DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount; DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant; } BITMAPINFOHEADER;
typedef struct tagRGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct tagBITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;
#define BI_RGB 0
#define DIB_RGB_COLORS 0
#define TRANSPARENT 1
#define OPAQUE 2
#define FW_NORMAL 400
#define FW_SEMIBOLD 600
#define FW_BOLD 700
#define DEFAULT_CHARSET 1
#define OUT_DEFAULT_PRECIS 0
#define CLIP_DEFAULT_PRECIS 0
#define ANTIALIASED_QUALITY 4
#define CLEARTYPE_QUALITY 5
#define DEFAULT_PITCH 0
HDC CreateCompatibleDC(HDC dc);
BOOL DeleteDC(HDC dc);
HFONT CreateFontW(int height, int width, int escapement, int orientation, int weight, DWORD italic, DWORD underline, DWORD strike,
                  DWORD charset, DWORD outPrecision, DWORD clipPrecision, DWORD quality, DWORD pitch, const wchar_t* face);
HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO* info, UINT usage, void** bits, HANDLE section, DWORD offset);
HGDIOBJ SelectObject(HDC dc, HGDIOBJ object);
BOOL DeleteObject(HGDIOBJ object);
int SetBkMode(HDC dc, int mode);
COLORREF SetTextColor(HDC dc, COLORREF color);
BOOL GetTextExtentPoint32W(HDC dc, const wchar_t* text, int length, SIZE* size);
BOOL TextOutW(HDC dc, int x, int y, const wchar_t* text, int length);
inline BOOL GdiFlush() { return TRUE; }
#define D3D11_FILTER_REDUCTION_TYPE_STANDARD 0   // DXVK 1.9 headers: the 4th D3D11_ENCODE_BASIC_FILTER argument is the comparison flag
inline BOOL SetStdHandle(DWORD, HANDLE) { return TRUE; }   // fd 2 is what stderr writes to
