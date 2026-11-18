// Linux: threads, synchronisation, time, strings, environment, files and INI files for the
// Win32 subset in win32_compat.h.
#include <windows.h>
#include <bcrypt.h>
#include <winsock2.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <filesystem>
#include <fnmatch.h>
#include <fstream>
#include <linux/futex.h>
#include <map>
#include <mutex>
#include <pthread.h>
#include <sched.h>
#include <shared_mutex>
#include <sstream>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysinfo.h>
#include <sys/time.h>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {
thread_local DWORD t_lastError = 0;
std::atomic<DWORD> g_nextThreadId{ 0x100 };
thread_local DWORD t_threadId = 0;

// ---- Handles: every kernel object the shims hand out ----
struct Object
{
    enum class Kind { Thread, Event, Semaphore, Mutex, File, Find, Mapping, Timer, Process };
    explicit Object(Kind k) : kind(k) {}
    virtual ~Object() = default;
    const Kind kind;
    std::atomic<int> refs{ 1 };
    // Waitable objects: state under `m`, changes signalled on `cv`.
    std::mutex m;
    std::condition_variable cv;
    virtual bool Signaled() { return false; }   // under m
    virtual void Acquire() {}                   // under m, after a successful wait
};
// Every wait that may involve several objects sleeps on this one condition (simple and rare).
std::mutex g_multiMutex;
std::condition_variable g_multiCv;
void NotifyMulti() { std::lock_guard l(g_multiMutex); g_multiCv.notify_all(); }

struct ThreadObject : Object
{
    ThreadObject() : Object(Kind::Thread) {}
    pthread_t thread{};
    DWORD id = 0;
    bool done = false, started = false, suspended = false;
    DWORD exitCode = STILL_ACTIVE;
    unsigned (*start)(void*) = nullptr;
    void* arg = nullptr;
    bool Signaled() override { return done; }
};
struct EventObject : Object
{
    EventObject(bool manual, bool state) : Object(Kind::Event), manual(manual), state(state) {}
    bool manual, state;
    bool Signaled() override { return state; }
    void Acquire() override { if (!manual) state = false; }
};
struct SemaphoreObject : Object
{
    SemaphoreObject(LONG c, LONG m) : Object(Kind::Semaphore), count(c), maximum(m) {}
    LONG count, maximum;
    bool Signaled() override { return count > 0; }
    void Acquire() override { --count; }
};
struct MutexObject : Object
{
    MutexObject() : Object(Kind::Mutex) {}
    DWORD owner = 0;
    int recursion = 0;
    bool Signaled() override { return !owner || owner == GetCurrentThreadId(); }
    void Acquire() override { owner = GetCurrentThreadId(); ++recursion; }
};
struct TimerObject : Object
{
    TimerObject(bool manual) : Object(Kind::Timer), manual(manual) {}
    bool manual;
    bool armed = false, state = false;
    std::chrono::steady_clock::time_point due{};
    bool Signaled() override
    {
        if (armed && std::chrono::steady_clock::now() >= due) { armed = false; state = true; }
        return state;
    }
    void Acquire() override { if (!manual) state = false; }
};
struct FileObject : Object
{
    explicit FileObject(int fd) : Object(Kind::File), fd(fd) {}
    ~FileObject() override { if (fd >= 0 && fd > 2) close(fd); if (deleteOnClose) unlink(path.c_str()); }
    int fd;
    bool append = false, deleteOnClose = false;
    std::string path;
};
struct FindObject : Object
{
    FindObject() : Object(Kind::Find) {}
    std::vector<std::string> names;
    std::string dir;
    size_t next = 0;
};
struct MappingObject : Object
{
    MappingObject() : Object(Kind::Mapping) {}
    ~MappingObject() override { if (fd >= 0) close(fd); }
    int fd = -1;
    size_t size = 0;
};

const HANDLE kCurrentProcess = reinterpret_cast<HANDLE>(intptr_t(-1));
const HANDLE kCurrentThread = reinterpret_cast<HANDLE>(intptr_t(-2));

Object* Obj(HANDLE h)
{
    // Pseudo-handles are never objects: the current process/thread (-1, -2) and the standard handles
    // (GetStdHandle: -10..-12, also as zero-extended DWORDs).
    const intptr_t v = reinterpret_cast<intptr_t>(h);
    if (!h || (v < 0 && v >= -64) || (v >= intptr_t(0xFFFFFFC0) && v <= intptr_t(0xFFFFFFFF))) return nullptr;
    return static_cast<Object*>(h);
}
template <typename T> T* As(HANDLE h, Object::Kind kind)
{
    Object* o = Obj(h);
    return o && o->kind == kind ? static_cast<T*>(o) : nullptr;
}
void Release(Object* o) { if (o && o->refs.fetch_sub(1) == 1) delete o; }

// Each thread's own object (created on demand for threads the shims did not start).
thread_local ThreadObject* t_self = nullptr;
ThreadObject* Self()
{
    if (!t_self)
    {
        auto* t = new ThreadObject();
        t->thread = pthread_self();
        t->id = GetCurrentThreadId();
        t->started = true;
        t->refs = 1 << 30;      // never freed (the thread may outlive every handle)
        t_self = t;
    }
    return t_self;
}

std::chrono::steady_clock::time_point Deadline(DWORD ms)
{
    return ms == INFINITE ? std::chrono::steady_clock::time_point::max()
                          : std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
}

void* ThreadMain(void* p)
{
    auto* t = static_cast<ThreadObject*>(p);
    t_threadId = t->id;
    t_self = t;
    {
        std::unique_lock l(t->m);
        t->cv.wait(l, [&] { return !t->suspended; });
        t->started = true;
    }
    const unsigned code = t->start(t->arg);
    {
        std::lock_guard l(t->m);
        t->done = true;
        t->exitCode = code;
    }
    t->cv.notify_all();
    NotifyMulti();
    Release(t);
    return nullptr;
}
} // namespace

// ---- Errors ----
DWORD GetLastError() { return t_lastError; }
void SetLastError(DWORD e) { t_lastError = e; }
DWORD Win32ErrorFromErrno(int e)
{
    switch (e)
    {
    case 0: return ERROR_SUCCESS;
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENOTDIR: return ERROR_PATH_NOT_FOUND;
    case EACCES: case EPERM: case EROFS: return ERROR_ACCESS_DENIED;
    case EEXIST: return ERROR_ALREADY_EXISTS;
    case EBADF: return ERROR_INVALID_HANDLE;
    case ENOMEM: return ERROR_NOT_ENOUGH_MEMORY;
    case ENOSPC: return ERROR_DISK_FULL;
    case EINVAL: return ERROR_INVALID_PARAMETER;
    case ENAMETOOLONG: return ERROR_INVALID_NAME;
    case ENOTEMPTY: return ERROR_DIR_NOT_EMPTY;
    case EMFILE: case ENFILE: return ERROR_TOO_MANY_OPEN_FILES;
    case EPIPE: return ERROR_BROKEN_PIPE;
    case EBUSY: return ERROR_SHARING_VIOLATION;
    case EFAULT: return ERROR_NOACCESS;
    default: return ERROR_INVALID_FUNCTION;
    }
}
static BOOL FailErrno() { t_lastError = Win32ErrorFromErrno(errno); return FALSE; }

int WSAGetLastError()
{
    switch (errno)
    {
    case EWOULDBLOCK: return WSAEWOULDBLOCK;
    case EINPROGRESS: return WSAEWOULDBLOCK;   // a non-blocking connect: Winsock reports WOULDBLOCK
    case EALREADY: return WSAEALREADY;
    case EINTR: return WSAEINTR;
    case EBADF: return WSAEBADF;
    case EACCES: return WSAEACCES;
    case EFAULT: return WSAEFAULT;
    case EINVAL: return WSAEINVAL;
    case EMFILE: return WSAEMFILE;
    case ENOTSOCK: return WSAENOTSOCK;
    case EDESTADDRREQ: return WSAEDESTADDRREQ;
    case EMSGSIZE: return WSAEMSGSIZE;
    case EPROTOTYPE: return WSAEPROTOTYPE;
    case ENOPROTOOPT: return WSAENOPROTOOPT;
    case EPROTONOSUPPORT: return WSAEPROTONOSUPPORT;
    case EOPNOTSUPP: return WSAEOPNOTSUPP;
    case EAFNOSUPPORT: return WSAEAFNOSUPPORT;
    case EADDRINUSE: return WSAEADDRINUSE;
    case EADDRNOTAVAIL: return WSAEADDRNOTAVAIL;
    case ENETDOWN: return WSAENETDOWN;
    case ENETUNREACH: return WSAENETUNREACH;
    case ENETRESET: return WSAENETRESET;
    case ECONNABORTED: return WSAECONNABORTED;
    case ECONNRESET: return WSAECONNRESET;
    case ENOBUFS: return WSAENOBUFS;
    case EISCONN: return WSAEISCONN;
    case ENOTCONN: return WSAENOTCONN;
    case ESHUTDOWN: return WSAESHUTDOWN;
    case ETIMEDOUT: return WSAETIMEDOUT;
    case ECONNREFUSED: return WSAECONNREFUSED;
    case EHOSTDOWN: return WSAEHOSTDOWN;
    case EHOSTUNREACH: return WSAEHOSTUNREACH;
    default: return errno;
    }
}
void WSASetLastError(int e) { errno = e; }

// ---- Process, threads ----
HANDLE GetCurrentProcess() { return kCurrentProcess; }
HANDLE GetCurrentThread() { return kCurrentThread; }
DWORD GetCurrentProcessId() { return DWORD(getpid()); }
DWORD GetCurrentThreadId()
{
    if (!t_threadId) t_threadId = g_nextThreadId.fetch_add(4);
    return t_threadId;
}
DWORD GetThreadId(HANDLE h)
{
    if (h == kCurrentThread) return GetCurrentThreadId();
    auto* t = As<ThreadObject>(h, Object::Kind::Thread);
    return t ? t->id : 0;
}

uintptr_t _beginthreadex(void*, unsigned stackSize, unsigned (*start)(void*), void* arg, unsigned flags, unsigned* id)
{
    auto* t = new ThreadObject();
    t->start = start;
    t->arg = arg;
    t->id = g_nextThreadId.fetch_add(4);
    t->suspended = (flags & CREATE_SUSPENDED) != 0;
    t->refs = 2;                // the handle and the running thread
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, std::max<size_t>(stackSize ? stackSize : 8u << 20, PTHREAD_STACK_MIN));
    const int r = pthread_create(&t->thread, &attr, ThreadMain, t);
    pthread_attr_destroy(&attr);
    if (r) { delete t; errno = r; FailErrno(); return 0; }
    pthread_detach(t->thread);   // nothing joins: waits use the object (as Windows thread handles)
    if (id) *id = t->id;
    return reinterpret_cast<uintptr_t>(static_cast<Object*>(t));
}

HANDLE CreateThread(SECURITY_ATTRIBUTES*, SIZE_T stackSize, LPTHREAD_START_ROUTINE start, void* arg, DWORD flags,
                    DWORD* id)
{
    struct Thunk { LPTHREAD_START_ROUTINE start; void* arg; };
    auto* thunk = new Thunk{ start, arg };
    unsigned tid = 0;
    const uintptr_t h = _beginthreadex(nullptr, unsigned(stackSize), [](void* p) -> unsigned {
        std::unique_ptr<Thunk> t(static_cast<Thunk*>(p));
        return t->start(t->arg);
    }, thunk, flags, &tid);
    if (!h) { delete thunk; return nullptr; }
    if (id) *id = tid;
    return reinterpret_cast<HANDLE>(h);
}

DWORD ResumeThread(HANDLE h)
{
    auto* t = As<ThreadObject>(h, Object::Kind::Thread);
    if (!t) return DWORD(-1);
    std::lock_guard l(t->m);
    const DWORD previous = t->suspended ? 1 : 0;
    t->suspended = false;
    t->cv.notify_all();
    return previous;
}
// Only the creation gate is a suspension here; suspending a running thread is not supported.
DWORD SuspendThread(HANDLE) { t_lastError = ERROR_NOT_SUPPORTED; return DWORD(-1); }
BOOL SetThreadPriority(HANDLE, int) { return TRUE; }
int GetThreadPriority(HANDLE) { return THREAD_PRIORITY_NORMAL; }
BOOL SetPriorityClass(HANDLE, DWORD) { return TRUE; }
BOOL SetThreadPriorityBoost(HANDLE, BOOL) { return TRUE; }
DWORD_PTR SetThreadAffinityMask(HANDLE h, DWORD_PTR mask)
{
    pthread_t thread;
    if (h == kCurrentThread) thread = pthread_self();
    else if (auto* t = As<ThreadObject>(h, Object::Kind::Thread)) thread = t->thread;
    else return 0;
    cpu_set_t set;
    CPU_ZERO(&set);
    for (unsigned i = 0; i < 64; ++i) if (mask & (DWORD_PTR(1) << i)) CPU_SET(i, &set);
    if (pthread_setaffinity_np(thread, sizeof(set), &set)) return 0;
    DWORD_PTR process = 0, system = 0;
    GetProcessAffinityMask(kCurrentProcess, &process, &system);
    return process ? process : 1;
}
BOOL GetProcessAffinityMask(HANDLE, DWORD_PTR* process, DWORD_PTR* system)
{
    cpu_set_t set;
    CPU_ZERO(&set);
    DWORD_PTR mask = 0;
    if (sched_getaffinity(0, sizeof(set), &set) == 0)
        for (unsigned i = 0; i < 64; ++i) if (CPU_ISSET(i, &set)) mask |= DWORD_PTR(1) << i;
    if (!mask) mask = 1;
    if (process) *process = mask;
    if (system) *system = mask;
    return TRUE;
}
HRESULT SetThreadDescription(HANDLE h, const wchar_t* name)
{
    std::string n = Win32Utf8(name);
    if (n.size() > 15) n.resize(15);
    pthread_t thread = pthread_self();
    if (h != kCurrentThread)
    {
        auto* t = As<ThreadObject>(h, Object::Kind::Thread);
        if (!t) return E_INVALIDARG;
        thread = t->thread;
    }
    pthread_setname_np(thread, n.c_str());
    return S_OK;
}
BOOL GetExitCodeThread(HANDLE h, DWORD* code)
{
    auto* t = As<ThreadObject>(h, Object::Kind::Thread);
    if (!t) return FALSE;
    std::lock_guard l(t->m);
    *code = t->exitCode;
    return TRUE;
}
BOOL DuplicateHandle(HANDLE, HANDLE source, HANDLE, HANDLE* target, DWORD, BOOL, DWORD)
{
    Object* o = source == kCurrentThread ? Self() : Obj(source);
    if (!o) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    o->refs.fetch_add(1);
    *target = static_cast<HANDLE>(o);
    return TRUE;
}
BOOL CloseHandle(HANDLE h)
{
    if (h == kCurrentThread || h == kCurrentProcess) return TRUE;
    Object* o = Obj(h);
    if (!o) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    Release(o);
    return TRUE;
}
HANDLE OpenThread(DWORD, BOOL, DWORD id)
{
    if (id == GetCurrentThreadId()) { HANDLE h; DuplicateHandle(nullptr, kCurrentThread, nullptr, &h, 0, FALSE, 0); return h; }
    t_lastError = ERROR_INVALID_PARAMETER;
    return nullptr;
}
void GetCurrentThreadStackLimits(ULONG_PTR* low, ULONG_PTR* high)
{
    pthread_attr_t attr;
    void* address = nullptr;
    size_t size = 0;
    if (pthread_getattr_np(pthread_self(), &attr) == 0)
    {
        pthread_attr_getstack(&attr, &address, &size);
        pthread_attr_destroy(&attr);
    }
    *low = ULONG_PTR(address);
    *high = ULONG_PTR(address) + size;
}
void ExitProcess(UINT code) { std::fflush(nullptr); _exit(int(code)); }
BOOL TerminateProcess(HANDLE process, UINT code)
{
    if (process == kCurrentProcess) { std::fflush(nullptr); _exit(int(code)); }
    t_lastError = ERROR_ACCESS_DENIED;
    return FALSE;
}
BOOL IsDebuggerPresent()
{
    std::ifstream status("/proc/self/status");
    std::string line;
    while (std::getline(status, line))
        if (line.rfind("TracerPid:", 0) == 0) return std::atoi(line.c_str() + 10) != 0;
    return FALSE;
}
void OutputDebugStringA(const char* text) { if (text) std::fputs(text, stderr); }
void OutputDebugStringW(const wchar_t* text) { if (text) std::fputs(Win32Utf8(text).c_str(), stderr); }
BOOL SwitchToThread() { sched_yield(); return TRUE; }
void Sleep(DWORD ms)
{
    if (!ms) { sched_yield(); return; }
    timespec t{ time_t(ms / 1000), long(ms % 1000) * 1000000L };
    while (nanosleep(&t, &t) && errno == EINTR) {}
}
DWORD SleepEx(DWORD ms, BOOL) { Sleep(ms); return 0; }
void GetSystemInfo(SYSTEM_INFO* info)
{
    std::memset(info, 0, sizeof(*info));
    info->wProcessorArchitecture = 9;   // AMD64
    info->dwPageSize = 4096;
    info->dwAllocationGranularity = 65536;
    info->dwNumberOfProcessors = DWORD(std::max(1L, sysconf(_SC_NPROCESSORS_ONLN)));
    DWORD_PTR mask = 0;
    GetProcessAffinityMask(kCurrentProcess, &mask, nullptr);
    info->dwActiveProcessorMask = mask;
    info->lpMinimumApplicationAddress = reinterpret_cast<void*>(0x10000);
    info->lpMaximumApplicationAddress = reinterpret_cast<void*>(0x7FFFFFFEFFFFull);
}
void GetNativeSystemInfo(SYSTEM_INFO* info) { GetSystemInfo(info); }
BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX* s)
{
    struct sysinfo i{};
    if (sysinfo(&i)) return FailErrno();
    s->ullTotalPhys = uint64_t(i.totalram) * i.mem_unit;
    s->ullAvailPhys = uint64_t(i.freeram + i.bufferram) * i.mem_unit;
    s->ullTotalPageFile = s->ullTotalPhys + uint64_t(i.totalswap) * i.mem_unit;
    s->ullAvailPageFile = s->ullAvailPhys + uint64_t(i.freeswap) * i.mem_unit;
    s->ullTotalVirtual = s->ullAvailVirtual = 0x7FFFFFFE0000ull;
    s->dwMemoryLoad = s->ullTotalPhys ? DWORD(100 - s->ullAvailPhys * 100 / s->ullTotalPhys) : 0;
    return TRUE;
}
DWORD GetActiveProcessorCount(WORD) { return DWORD(std::max(1L, sysconf(_SC_NPROCESSORS_ONLN))); }

// ---- Synchronisation ----
namespace {
struct Cs { std::recursive_mutex m; };
Cs* CsOf(CRITICAL_SECTION* cs)
{
    void* p = __atomic_load_n(&cs->impl, __ATOMIC_ACQUIRE);
    if (p) return static_cast<Cs*>(p);
    auto* fresh = new Cs();
    void* expected = nullptr;
    if (!__atomic_compare_exchange_n(&cs->impl, &expected, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        delete fresh;
        return static_cast<Cs*>(expected);
    }
    return fresh;
}
// SRW locks: lazily allocated std::shared_mutex (the zero state is "not yet allocated").
std::shared_mutex* SrwOf(SRWLOCK* l)
{
    void* p = __atomic_load_n(&l->Ptr, __ATOMIC_ACQUIRE);
    if (p) return static_cast<std::shared_mutex*>(p);
    auto* fresh = new std::shared_mutex();
    void* expected = nullptr;
    if (!__atomic_compare_exchange_n(&l->Ptr, &expected, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        delete fresh;
        return static_cast<std::shared_mutex*>(expected);
    }
    return fresh;
}
std::condition_variable_any* CvOf(CONDITION_VARIABLE* c)
{
    void* p = __atomic_load_n(&c->Ptr, __ATOMIC_ACQUIRE);
    if (p) return static_cast<std::condition_variable_any*>(p);
    auto* fresh = new std::condition_variable_any();
    void* expected = nullptr;
    if (!__atomic_compare_exchange_n(&c->Ptr, &expected, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
    {
        delete fresh;
        return static_cast<std::condition_variable_any*>(expected);
    }
    return fresh;
}
// The lock a condition wait releases, in either mode.
struct SrwExclusive { std::shared_mutex* m; void lock() { m->lock(); } void unlock() { m->unlock(); } };
struct SrwShared { std::shared_mutex* m; void lock() { m->lock_shared(); } void unlock() { m->unlock_shared(); } };
}

void InitializeCriticalSection(CRITICAL_SECTION* cs) { cs->impl = new Cs(); }
BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION* cs, DWORD) { InitializeCriticalSection(cs); return TRUE; }
BOOL InitializeCriticalSectionEx(CRITICAL_SECTION* cs, DWORD, DWORD) { InitializeCriticalSection(cs); return TRUE; }
void EnterCriticalSection(CRITICAL_SECTION* cs) { CsOf(cs)->m.lock(); }
BOOL TryEnterCriticalSection(CRITICAL_SECTION* cs) { return CsOf(cs)->m.try_lock(); }
void LeaveCriticalSection(CRITICAL_SECTION* cs) { CsOf(cs)->m.unlock(); }
void DeleteCriticalSection(CRITICAL_SECTION* cs) { delete static_cast<Cs*>(cs->impl); cs->impl = nullptr; }

void InitializeSRWLock(SRWLOCK* l) { l->Ptr = nullptr; }
void AcquireSRWLockExclusive(SRWLOCK* l) { SrwOf(l)->lock(); }
void ReleaseSRWLockExclusive(SRWLOCK* l) { SrwOf(l)->unlock(); }
void AcquireSRWLockShared(SRWLOCK* l) { SrwOf(l)->lock_shared(); }
void ReleaseSRWLockShared(SRWLOCK* l) { SrwOf(l)->unlock_shared(); }
BOOLEAN TryAcquireSRWLockExclusive(SRWLOCK* l) { return SrwOf(l)->try_lock(); }
BOOLEAN TryAcquireSRWLockShared(SRWLOCK* l) { return SrwOf(l)->try_lock_shared(); }
void InitializeConditionVariable(CONDITION_VARIABLE* c) { c->Ptr = nullptr; }
BOOL SleepConditionVariableSRW(CONDITION_VARIABLE* c, SRWLOCK* l, DWORD ms, ULONG flags)
{
    auto* cv = CvOf(c);
    auto wait = [&](auto& lock) {
        if (ms == INFINITE) { cv->wait(lock); return true; }
        return cv->wait_for(lock, std::chrono::milliseconds(ms)) == std::cv_status::no_timeout;
    };
    bool ok;
    if (flags & CONDITION_VARIABLE_LOCKMODE_SHARED) { SrwShared s{ SrwOf(l) }; ok = wait(s); }
    else { SrwExclusive x{ SrwOf(l) }; ok = wait(x); }
    if (!ok) { t_lastError = ERROR_TIMEOUT; return FALSE; }
    return TRUE;
}
BOOL SleepConditionVariableCS(CONDITION_VARIABLE* c, CRITICAL_SECTION* cs, DWORD ms)
{
    auto* cv = CvOf(c);
    auto& m = CsOf(cs)->m;
    if (ms == INFINITE) { cv->wait(m); return TRUE; }
    if (cv->wait_for(m, std::chrono::milliseconds(ms)) == std::cv_status::timeout) { t_lastError = ERROR_TIMEOUT; return FALSE; }
    return TRUE;
}
void WakeConditionVariable(CONDITION_VARIABLE* c) { CvOf(c)->notify_one(); }
void WakeAllConditionVariable(CONDITION_VARIABLE* c) { CvOf(c)->notify_all(); }

// WaitOnAddress: a futex on the aligned 32-bit word holding the address (wakes are broadcast on
// that word; every waiter re-compares its own bytes).
namespace {
int* FutexWord(volatile void* address) { return reinterpret_cast<int*>(uintptr_t(address) & ~uintptr_t(3)); }
}
BOOL WaitOnAddress(volatile void* address, void* compare, SIZE_T size, DWORD ms)
{
    const auto deadline = Deadline(ms);
    for (;;)
    {
        int* word = FutexWord(address);
        const int seen = __atomic_load_n(word, __ATOMIC_ACQUIRE);
        if (std::memcmp(const_cast<void*>(address), compare, size) != 0) return TRUE;
        timespec timeout{}, *t = nullptr;
        if (ms != INFINITE)
        {
            const auto left = deadline - std::chrono::steady_clock::now();
            if (left <= std::chrono::nanoseconds(0)) { t_lastError = ERROR_TIMEOUT; return FALSE; }
            const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(left).count();
            timeout = { time_t(ns / 1000000000), long(ns % 1000000000) };
            t = &timeout;
        }
        syscall(SYS_futex, word, FUTEX_WAIT_PRIVATE, seen, t, nullptr, 0);
        if (std::memcmp(const_cast<void*>(address), compare, size) != 0) return TRUE;
    }
}
void WakeByAddressSingle(void* address) { syscall(SYS_futex, FutexWord(address), FUTEX_WAKE_PRIVATE, INT32_MAX, nullptr, nullptr, 0); }
void WakeByAddressAll(void* address) { syscall(SYS_futex, FutexWord(address), FUTEX_WAKE_PRIVATE, INT32_MAX, nullptr, nullptr, 0); }

// Events, semaphores, mutexes, timers and threads
HANDLE CreateEventA(SECURITY_ATTRIBUTES*, BOOL manual, BOOL state, const char*) { return new EventObject(manual, state); }
HANDLE CreateEventW(SECURITY_ATTRIBUTES*, BOOL manual, BOOL state, const wchar_t*) { return new EventObject(manual, state); }
HANDLE CreateEventExW(SECURITY_ATTRIBUTES*, const wchar_t*, DWORD flags, DWORD)
{
    return new EventObject(flags & CREATE_EVENT_MANUAL_RESET, flags & CREATE_EVENT_INITIAL_SET);
}
BOOL SetEvent(HANDLE h)
{
    auto* e = As<EventObject>(h, Object::Kind::Event);
    if (!e) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    { std::lock_guard l(e->m); e->state = true; }
    if (e->manual) e->cv.notify_all(); else e->cv.notify_one();
    NotifyMulti();
    return TRUE;
}
BOOL ResetEvent(HANDLE h)
{
    auto* e = As<EventObject>(h, Object::Kind::Event);
    if (!e) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    std::lock_guard l(e->m);
    e->state = false;
    return TRUE;
}
HANDLE CreateSemaphoreA(SECURITY_ATTRIBUTES*, LONG initial, LONG maximum, const char*) { return new SemaphoreObject(initial, maximum); }
HANDLE CreateSemaphoreW(SECURITY_ATTRIBUTES*, LONG initial, LONG maximum, const wchar_t*) { return new SemaphoreObject(initial, maximum); }
BOOL ReleaseSemaphore(HANDLE h, LONG count, LONG* previous)
{
    auto* s = As<SemaphoreObject>(h, Object::Kind::Semaphore);
    if (!s) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    {
        std::lock_guard l(s->m);
        if (previous) *previous = s->count;
        if (s->count + count > s->maximum) { t_lastError = 298; return FALSE; }   // ERROR_TOO_MANY_POSTS
        s->count += count;
    }
    s->cv.notify_all();
    NotifyMulti();
    return TRUE;
}
HANDLE CreateMutexA(SECURITY_ATTRIBUTES*, BOOL owner, const char*)
{
    auto* m = new MutexObject();
    if (owner) { m->owner = GetCurrentThreadId(); m->recursion = 1; }
    return m;
}
HANDLE CreateMutexW(SECURITY_ATTRIBUTES* s, BOOL owner, const wchar_t*) { return CreateMutexA(s, owner, nullptr); }
BOOL ReleaseMutex(HANDLE h)
{
    auto* m = As<MutexObject>(h, Object::Kind::Mutex);
    if (!m) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    {
        std::lock_guard l(m->m);
        if (m->owner != GetCurrentThreadId()) { t_lastError = 288; return FALSE; }   // ERROR_NOT_OWNER
        if (--m->recursion == 0) m->owner = 0;
    }
    m->cv.notify_all();
    NotifyMulti();
    return TRUE;
}
HANDLE CreateWaitableTimerExW(SECURITY_ATTRIBUTES*, const wchar_t*, DWORD flags, DWORD)
{
    return new TimerObject(flags & CREATE_WAITABLE_TIMER_MANUAL_RESET);
}
HANDLE CreateWaitableTimerW(SECURITY_ATTRIBUTES*, BOOL manual, const wchar_t*) { return new TimerObject(manual); }
BOOL SetWaitableTimer(HANDLE h, const LARGE_INTEGER* due, LONG, PTIMERAPCROUTINE, void*, BOOL)
{
    auto* t = As<TimerObject>(h, Object::Kind::Timer);
    if (!t || !due) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    std::lock_guard l(t->m);
    int64_t relative100ns;
    if (due->QuadPart < 0) relative100ns = -due->QuadPart;
    else
    {
        FILETIME now;
        GetSystemTimePreciseAsFileTime(&now);
        const int64_t n = int64_t((uint64_t(now.dwHighDateTime) << 32) | now.dwLowDateTime);
        relative100ns = std::max<int64_t>(0, due->QuadPart - n);
    }
    t->due = std::chrono::steady_clock::now() + std::chrono::nanoseconds(relative100ns * 100);
    t->armed = true;
    t->state = false;
    return TRUE;
}
BOOL SetWaitableTimerEx(HANDLE h, const LARGE_INTEGER* due, LONG period, PTIMERAPCROUTINE apc, void* arg, void*, ULONG)
{
    return SetWaitableTimer(h, due, period, apc, arg, FALSE);
}
BOOL CancelWaitableTimer(HANDLE h)
{
    auto* t = As<TimerObject>(h, Object::Kind::Timer);
    if (!t) return FALSE;
    std::lock_guard l(t->m);
    t->armed = false;
    return TRUE;
}

DWORD WaitForSingleObject(HANDLE h, DWORD ms)
{
    if (h == kCurrentThread || h == kCurrentProcess) { if (ms == INFINITE) for (;;) pause(); Sleep(ms); return WAIT_TIMEOUT; }
    Object* o = Obj(h);
    if (!o) { t_lastError = ERROR_INVALID_HANDLE; return WAIT_FAILED; }
    if (o->kind == Object::Kind::File) return WAIT_OBJECT_0;
    std::unique_lock l(o->m);
    if (o->kind == Object::Kind::Timer)
    {
        // Timers become signalled by time, not by a notify: sleep until due.
        auto* t = static_cast<TimerObject*>(o);
        const auto deadline = Deadline(ms);
        while (!t->Signaled())
        {
            auto until = t->armed ? std::min(t->due, deadline) : deadline;
            if (until == std::chrono::steady_clock::time_point::max()) o->cv.wait(l);
            else if (o->cv.wait_until(l, until) == std::cv_status::timeout && std::chrono::steady_clock::now() >= deadline &&
                     !t->Signaled())
                return WAIT_TIMEOUT;
        }
        t->Acquire();
        return WAIT_OBJECT_0;
    }
    if (ms == INFINITE) o->cv.wait(l, [&] { return o->Signaled(); });
    else if (!o->cv.wait_for(l, std::chrono::milliseconds(ms), [&] { return o->Signaled(); })) return WAIT_TIMEOUT;
    o->Acquire();
    return WAIT_OBJECT_0;
}
DWORD WaitForSingleObjectEx(HANDLE h, DWORD ms, BOOL) { return WaitForSingleObject(h, ms); }
DWORD WaitForMultipleObjects(DWORD count, const HANDLE* handles, BOOL all, DWORD ms)
{
    const auto deadline = Deadline(ms);
    std::unique_lock wait(g_multiMutex);
    for (;;)
    {
        if (all)
        {
            bool every = true;
            for (DWORD i = 0; i < count && every; ++i)
            {
                Object* o = Obj(handles[i]);
                if (!o) return WAIT_FAILED;
                std::lock_guard l(o->m);
                every = o->Signaled();
            }
            if (every)
            {
                for (DWORD i = 0; i < count; ++i) { Object* o = Obj(handles[i]); std::lock_guard l(o->m); o->Acquire(); }
                return WAIT_OBJECT_0;
            }
        }
        else
            for (DWORD i = 0; i < count; ++i)
            {
                Object* o = Obj(handles[i]);
                if (!o) return WAIT_FAILED;
                std::lock_guard l(o->m);
                if (o->Signaled()) { o->Acquire(); return WAIT_OBJECT_0 + i; }
            }
        if (ms == 0) return WAIT_TIMEOUT;
        // Objects notify g_multiCv on every change; re-check at least every 10 ms (timers).
        const auto until = std::min(deadline, std::chrono::steady_clock::now() + std::chrono::milliseconds(10));
        g_multiCv.wait_until(wait, until);
        if (ms != INFINITE && std::chrono::steady_clock::now() >= deadline) return WAIT_TIMEOUT;
    }
}

// ---- Time ----
namespace {
int64_t MonotonicNs()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return int64_t(t.tv_sec) * 1000000000 + t.tv_nsec;
}
uint64_t FileTimeNow()
{
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (uint64_t(t.tv_sec) + 11644473600ull) * 10000000ull + uint64_t(t.tv_nsec) / 100;
}
void ToFileTime(uint64_t v, FILETIME* f) { f->dwLowDateTime = DWORD(v); f->dwHighDateTime = DWORD(v >> 32); }
uint64_t FromFileTime(const FILETIME* f) { return (uint64_t(f->dwHighDateTime) << 32) | f->dwLowDateTime; }
void ToSystemTime(const tm& t, int ms, SYSTEMTIME* s)
{
    s->wYear = WORD(t.tm_year + 1900);
    s->wMonth = WORD(t.tm_mon + 1);
    s->wDayOfWeek = WORD(t.tm_wday);
    s->wDay = WORD(t.tm_mday);
    s->wHour = WORD(t.tm_hour);
    s->wMinute = WORD(t.tm_min);
    s->wSecond = WORD(t.tm_sec);
    s->wMilliseconds = WORD(ms);
}
}
// The counter runs in nanoseconds (Windows' is 10 MHz; callers divide by the frequency).
BOOL QueryPerformanceCounter(LARGE_INTEGER* c) { c->QuadPart = MonotonicNs(); return TRUE; }
BOOL QueryPerformanceFrequency(LARGE_INTEGER* f) { f->QuadPart = 1000000000; return TRUE; }
ULONGLONG GetTickCount64() { return ULONGLONG(MonotonicNs() / 1000000); }
DWORD GetTickCount() { return DWORD(GetTickCount64()); }
DWORD timeGetTime() { return DWORD(GetTickCount64()); }
UINT timeBeginPeriod(UINT) { return TIMERR_NOERROR; }
UINT timeEndPeriod(UINT) { return TIMERR_NOERROR; }
UINT timeGetDevCaps(TIMECAPS* c, UINT) { c->wPeriodMin = 1; c->wPeriodMax = 1000000; return TIMERR_NOERROR; }
void GetSystemTimeAsFileTime(FILETIME* f) { ToFileTime(FileTimeNow(), f); }
void GetSystemTimePreciseAsFileTime(FILETIME* f) { ToFileTime(FileTimeNow(), f); }
void GetSystemTime(SYSTEMTIME* s) { FILETIME f; GetSystemTimeAsFileTime(&f); FileTimeToSystemTime(&f, s); }
void GetLocalTime(SYSTEMTIME* s)
{
    timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    tm local{};
    localtime_r(&t.tv_sec, &local);
    ToSystemTime(local, int(t.tv_nsec / 1000000), s);
}
BOOL FileTimeToSystemTime(const FILETIME* f, SYSTEMTIME* s)
{
    const uint64_t v = FromFileTime(f);
    const time_t seconds = time_t(v / 10000000ull) - time_t(11644473600ll);
    tm utc{};
    gmtime_r(&seconds, &utc);
    ToSystemTime(utc, int((v % 10000000ull) / 10000), s);
    return TRUE;
}
BOOL SystemTimeToFileTime(const SYSTEMTIME* s, FILETIME* f)
{
    tm t{};
    t.tm_year = s->wYear - 1900;
    t.tm_mon = s->wMonth - 1;
    t.tm_mday = s->wDay;
    t.tm_hour = s->wHour;
    t.tm_min = s->wMinute;
    t.tm_sec = s->wSecond;
    const time_t seconds = timegm(&t);
    ToFileTime((uint64_t(seconds) + 11644473600ull) * 10000000ull + uint64_t(s->wMilliseconds) * 10000, f);
    return TRUE;
}
BOOL FileTimeToLocalFileTime(const FILETIME* f, FILETIME* local)
{
    const uint64_t v = FromFileTime(f);
    const time_t seconds = time_t(v / 10000000ull) - time_t(11644473600ll);
    tm t{};
    localtime_r(&seconds, &t);
    ToFileTime(v + uint64_t(int64_t(t.tm_gmtoff) * 10000000), local);
    return TRUE;
}

// ---- Strings ----
std::string Win32Utf8(const wchar_t* text)
{
    std::string out;
    if (!text) return out;
    for (; *text; ++text)
    {
        uint32_t c = uint32_t(*text);
        if (c < 0x80) out += char(c);
        else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
        else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 0x3F)); out += char(0x80 | ((c >> 6) & 0x3F)); out += char(0x80 | (c & 0x3F)); }
    }
    return out;
}
static std::wstring DecodeUtf8(const char* s, size_t n)
{
    std::wstring out;
    for (size_t i = 0; i < n;)
    {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp;
        int extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else { out += wchar_t(0xFFFD); ++i; continue; }
        if (i + extra >= n + (extra ? 0 : 1) && extra) { out += wchar_t(0xFFFD); break; }
        bool ok = true;
        for (int k = 1; k <= extra; ++k)
        {
            if (i + k >= n || (static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        if (!ok) { out += wchar_t(0xFFFD); ++i; continue; }
        out += wchar_t(cp);
        i += size_t(extra) + 1;
    }
    return out;
}
std::wstring Win32Wide(const char* text) { return text ? DecodeUtf8(text, std::strlen(text)) : std::wstring(); }
int MultiByteToWideChar(UINT, DWORD, const char* text, int bytes, wchar_t* out, int capacity)
{
    if (!text) { t_lastError = ERROR_INVALID_PARAMETER; return 0; }
    const bool terminated = bytes < 0;
    const size_t n = terminated ? std::strlen(text) : size_t(bytes);
    std::wstring w = DecodeUtf8(text, n);
    if (terminated) w.push_back(L'\0');
    if (!capacity) return int(w.size());
    if (int(w.size()) > capacity) { t_lastError = ERROR_INSUFFICIENT_BUFFER; return 0; }
    std::memcpy(out, w.data(), w.size() * sizeof(wchar_t));
    return int(w.size());
}
int WideCharToMultiByte(UINT, DWORD, const wchar_t* text, int chars, char* out, int capacity, const char*, BOOL* used)
{
    if (!text) { t_lastError = ERROR_INVALID_PARAMETER; return 0; }
    if (used) *used = FALSE;
    const bool terminated = chars < 0;
    std::wstring w = terminated ? std::wstring(text) : std::wstring(text, size_t(chars));
    std::string s = Win32Utf8(w.c_str());
    // Embedded NULs in counted input: Win32Utf8 stops at one; convert piecewise instead.
    if (!terminated && w.find(L'\0') != std::wstring::npos)
    {
        s.clear();
        size_t start = 0;
        for (;;)
        {
            const size_t z = w.find(L'\0', start);
            s += Win32Utf8(w.substr(start, z == std::wstring::npos ? std::wstring::npos : z - start).c_str());
            if (z == std::wstring::npos) break;
            s.push_back('\0');
            start = z + 1;
        }
    }
    if (terminated) s.push_back('\0');
    if (!capacity) return int(s.size());
    if (int(s.size()) > capacity) { t_lastError = ERROR_INSUFFICIENT_BUFFER; return 0; }
    std::memcpy(out, s.data(), s.size());
    return int(s.size());
}
int sprintf_s(char* buffer, size_t size, const char* format, ...)
{
    va_list a; va_start(a, format); const int r = vsnprintf(buffer, size, format, a); va_end(a); return r;
}
int _snprintf_s(char* buffer, size_t size, size_t, const char* format, ...)
{
    va_list a; va_start(a, format); const int r = vsnprintf(buffer, size, format, a); va_end(a); return r;
}
int strcpy_s(char* dst, size_t size, const char* src)
{
    if (!dst || !size) return EINVAL;
    const size_t n = std::strlen(src);
    if (n >= size) { dst[0] = 0; return ERANGE; }
    std::memcpy(dst, src, n + 1);
    return 0;
}
int strncpy_s(char* dst, size_t size, const char* src, size_t count)
{
    if (!dst || !size) return EINVAL;
    size_t n = strnlen(src, count == _TRUNCATE ? size - 1 : count);
    if (n >= size) n = size - 1;
    std::memcpy(dst, src, n);
    dst[n] = 0;
    return 0;
}
int strcat_s(char* dst, size_t size, const char* src)
{
    const size_t have = strnlen(dst, size);
    return have >= size ? EINVAL : strcpy_s(dst + have, size - have, src);
}
int wcscpy_s(wchar_t* dst, size_t size, const wchar_t* src)
{
    if (!dst || !size) return EINVAL;
    const size_t n = std::wcslen(src);
    if (n >= size) { dst[0] = 0; return ERANGE; }
    std::wmemcpy(dst, src, n + 1);
    return 0;
}
int fopen_s(FILE** file, const char* path, const char* mode)
{
    *file = std::fopen(Win32Path(path).c_str(), mode);
    return *file ? 0 : errno;
}
FILE* _wfopen(const wchar_t* path, const wchar_t* mode)
{
    std::string m = Win32Utf8(mode);
    m.erase(std::remove(m.begin(), m.end(), ','), m.end());   // "rb, ccs=UTF-8" forms: keep the plain mode
    if (const size_t c = m.find("ccs"); c != std::string::npos) m.resize(c);
    return std::fopen(Win32Path(path).c_str(), m.c_str());
}
int _wfopen_s(FILE** file, const wchar_t* path, const wchar_t* mode)
{
    *file = _wfopen(path, mode);
    return *file ? 0 : errno;
}
FILE* _wfreopen(const wchar_t* path, const wchar_t* mode, FILE* stream)
{
    return std::freopen(Win32Path(path).c_str(), Win32Utf8(mode).c_str(), stream);
}
FILE* _fsopen(const char* path, const char* mode, int) { return std::fopen(Win32Path(path).c_str(), mode); }
const wchar_t* _wgetenv(const wchar_t* name)
{
    // The returned pointer must stay valid: keep one converted copy per variable.
    static std::mutex m;
    static std::map<std::string, std::wstring> cache;
    const std::string n = Win32Utf8(name);
    const char* v = std::getenv(n.c_str());
    if (!v) return nullptr;
    std::lock_guard l(m);
    auto& slot = cache[n];
    std::wstring w = Win32Wide(v);
    if (slot != w) slot = w;
    return slot.c_str();
}
int _putenv_s(const char* name, const char* value)
{
    return (value && *value) ? setenv(name, value, 1) : unsetenv(name);
}
int _wputenv_s(const wchar_t* name, const wchar_t* value)
{
    return _putenv_s(Win32Utf8(name).c_str(), Win32Utf8(value).c_str());
}
int _dupenv_s(char** value, size_t* size, const char* name)
{
    const char* v = std::getenv(name);
    *value = v ? strdup(v) : nullptr;
    if (size) *size = v ? std::strlen(v) + 1 : 0;
    return 0;
}
int localtime_s(struct tm* out, const time_t* t) { return localtime_r(t, out) ? 0 : EINVAL; }
int gmtime_s(struct tm* out, const time_t* t) { return gmtime_r(t, out) ? 0 : EINVAL; }
intptr_t _get_osfhandle(int fd) { return intptr_t(static_cast<Object*>(new FileObject(dup(fd)))); }
int _open_osfhandle(intptr_t h, int)
{
    auto* f = As<FileObject>(reinterpret_cast<HANDLE>(h), Object::Kind::File);
    if (!f) return -1;
    const int fd = f->fd;
    f->fd = -1;
    Release(f);
    return fd;
}
int _close(int fd) { return close(fd); }
int _dup(int fd) { return dup(fd); }
int _dup2(int fd, int fd2) { return dup2(fd, fd2) < 0 ? -1 : 0; }   // MSVC: 0 on success
int _mkdir(const char* path) { return mkdir(Win32Path(path).c_str(), 0755); }
int _wmkdir(const wchar_t* path) { return mkdir(Win32Path(path).c_str(), 0755); }
int _wremove(const wchar_t* path) { return std::remove(Win32Path(path).c_str()); }
int _wrename(const wchar_t* from, const wchar_t* to) { return std::rename(Win32Path(from).c_str(), Win32Path(to).c_str()); }
int _access(const char* path, int mode) { return access(Win32Path(path).c_str(), mode); }

// ---- Paths: backslashes become slashes; a component that does not exist with this case is
// matched case-insensitively (the game's own file names are mixed case). Cached per directory.
namespace {
std::mutex g_dirMutex;
std::unordered_map<std::string, std::vector<std::string>> g_dirCache;
bool MatchInDir(const std::string& dir, const std::string& name, std::string& found)
{
    std::lock_guard l(g_dirMutex);
    auto it = g_dirCache.find(dir);
    if (it == g_dirCache.end())
    {
        std::vector<std::string> names;
        if (DIR* d = opendir(dir.empty() ? "/" : dir.c_str()))
        {
            while (dirent* e = readdir(d)) names.emplace_back(e->d_name);
            closedir(d);
        }
        it = g_dirCache.emplace(dir, std::move(names)).first;
    }
    for (const auto& n : it->second)
        if (strcasecmp(n.c_str(), name.c_str()) == 0) { found = n; return true; }
    return false;
}
}
void Win32ForgetDirectory(const std::string& dir)
{
    std::lock_guard l(g_dirMutex);
    g_dirCache.erase(dir);
}
std::string Win32Path(const char* path)
{
    if (!path) return {};
    std::string p(path);
    std::replace(p.begin(), p.end(), '\\', '/');
    if (p.empty()) return p;
    struct stat st;
    if (lstat(p.c_str(), &st) == 0) return p;
    // Resolve component by component; stop at the first component that matches nothing.
    std::string out = p[0] == '/' ? "" : ".";
    size_t i = p[0] == '/' ? 1 : 0;
    std::string resolved = p[0] == '/' ? "" : "";
    bool prefixRelative = p[0] != '/';
    std::string cur = prefixRelative ? "" : "";
    while (i <= p.size())
    {
        const size_t slash = p.find('/', i);
        const std::string comp = p.substr(i, slash == std::string::npos ? std::string::npos : slash - i);
        const std::string dir = prefixRelative ? (cur.empty() ? "." : cur) : (cur.empty() ? "/" : cur);
        std::string next;
        if (comp.empty() || comp == "." || comp == "..") next = comp;
        else
        {
            const std::string exact = (cur.empty() ? (prefixRelative ? "" : "/") : cur + "/") + comp;
            if (lstat(exact.c_str(), &st) == 0) next = comp;
            else if (!MatchInDir(dir, comp, next)) return p;    // nothing matches: the caller gets ENOENT
        }
        cur = cur.empty() ? (prefixRelative ? next : "/" + next) : (next.empty() ? cur : cur + "/" + next);
        if (slash == std::string::npos) break;
        i = slash + 1;
    }
    return cur;
}
std::string Win32Path(const wchar_t* path) { return path ? Win32Path(Win32Utf8(path).c_str()) : std::string(); }

// ---- Environment, modules ----
DWORD GetEnvironmentVariableA(const char* name, char* buffer, DWORD size)
{
    const char* v = std::getenv(name);
    if (!v) { t_lastError = ERROR_ENVVAR_NOT_FOUND; return 0; }
    const DWORD n = DWORD(std::strlen(v));
    if (n + 1 > size) return n + 1;
    std::memcpy(buffer, v, n + 1);
    return n;
}
DWORD GetEnvironmentVariableW(const wchar_t* name, wchar_t* buffer, DWORD size)
{
    const char* v = std::getenv(Win32Utf8(name).c_str());
    if (!v) { t_lastError = ERROR_ENVVAR_NOT_FOUND; return 0; }
    const std::wstring w = Win32Wide(v);
    if (w.size() + 1 > size) return DWORD(w.size() + 1);
    std::wmemcpy(buffer, w.c_str(), w.size() + 1);
    return DWORD(w.size());
}
BOOL SetEnvironmentVariableA(const char* name, const char* value)
{
    return (value ? setenv(name, value, 1) : unsetenv(name)) == 0;
}
BOOL SetEnvironmentVariableW(const wchar_t* name, const wchar_t* value)
{
    return SetEnvironmentVariableA(Win32Utf8(name).c_str(), value ? Win32Utf8(value).c_str() : nullptr);
}
DWORD ExpandEnvironmentStringsW(const wchar_t* text, wchar_t* out, DWORD size)
{
    std::wstring s(text ? text : L""), r;
    for (size_t i = 0; i < s.size();)
    {
        const size_t end = s[i] == L'%' ? s.find(L'%', i + 1) : std::wstring::npos;
        if (end == std::wstring::npos) { r += s[i++]; continue; }
        const std::string name = Win32Utf8(s.substr(i + 1, end - i - 1).c_str());
        if (const char* v = std::getenv(name.c_str())) { r += Win32Wide(v); i = end + 1; }
        else { r += s[i++]; }
    }
    if (r.size() + 1 > size) return DWORD(r.size() + 1);
    std::wmemcpy(out, r.c_str(), r.size() + 1);
    return DWORD(r.size() + 1);
}
static std::string ExePath()
{
    char buffer[4096];
    const ssize_t n = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
    return n > 0 ? std::string(buffer, size_t(n)) : std::string();
}
DWORD GetModuleFileNameA(HMODULE, char* buffer, DWORD size)
{
    const std::string p = ExePath();
    if (!size) return 0;
    const DWORD n = DWORD(std::min<size_t>(p.size(), size - 1));
    std::memcpy(buffer, p.data(), n);
    buffer[n] = 0;
    if (p.size() >= size) { t_lastError = ERROR_INSUFFICIENT_BUFFER; return size; }
    return n;
}
DWORD GetModuleFileNameW(HMODULE, wchar_t* buffer, DWORD size)
{
    const std::wstring p = Win32Wide(ExePath().c_str());
    if (!size) return 0;
    const DWORD n = DWORD(std::min<size_t>(p.size(), size - 1));
    std::wmemcpy(buffer, p.data(), n);
    buffer[n] = 0;
    if (p.size() >= size) { t_lastError = ERROR_INSUFFICIENT_BUFFER; return size; }
    return n;
}
// The executable itself is the only module the runtime asks for by null name: its handle is the
// small image header of win32_gdi.cpp (the link time the runtime reads from it).
void* Win32ImageHeader();
#define g_exeModule (*static_cast<char*>(Win32ImageHeader()))
HMODULE GetModuleHandleA(const char* name)
{
    if (!name) return &g_exeModule;
    void* h = dlopen(name, RTLD_NOW | RTLD_NOLOAD);
    if (!h) t_lastError = ERROR_NOT_FOUND;
    return h;
}
HMODULE GetModuleHandleW(const wchar_t* name) { return name ? GetModuleHandleA(Win32Utf8(name).c_str()) : &g_exeModule; }
BOOL GetModuleHandleExW(DWORD flags, const wchar_t* name, HMODULE* module)
{
    if (flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) { *module = &g_exeModule; return TRUE; }
    *module = GetModuleHandleW(name);
    return *module != nullptr;
}
BOOL GetModuleHandleExA(DWORD flags, const char* name, HMODULE* module)
{
    if (flags & GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS) { *module = &g_exeModule; return TRUE; }
    *module = GetModuleHandleA(name);
    return *module != nullptr;
}
// Windows DLL names map to their Linux libraries where the runtime loads one by name.
static std::string LinuxLibrary(std::string name)
{
    std::string lower = name;
    for (char& c : lower) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (lower.find("steam_api") != std::string::npos) return "libsteam_api.so";
    if (lower.find("sdl3") != std::string::npos) return "libSDL3.so.0";
    return name;
}
HMODULE LoadLibraryA(const char* name)
{
    if (!name) return nullptr;
    const std::string lib = LinuxLibrary(name);
    void* h = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!h)
    {
        // Next to the executable, as Windows searches the application folder first.
        const std::string exe = ExePath();
        const std::string dir = exe.substr(0, exe.rfind('/') + 1);
        h = dlopen((dir + lib).c_str(), RTLD_NOW | RTLD_LOCAL);
    }
    if (!h) t_lastError = ERROR_FILE_NOT_FOUND;
    return h;
}
HMODULE LoadLibraryW(const wchar_t* name) { return LoadLibraryA(Win32Utf8(name).c_str()); }
HMODULE LoadLibraryExW(const wchar_t* name, HANDLE, DWORD) { return LoadLibraryW(name); }
HMODULE LoadLibraryExA(const char* name, HANDLE, DWORD) { return LoadLibraryA(name); }
BOOL FreeLibrary(HMODULE h) { return h && h != &g_exeModule ? dlclose(h) == 0 : TRUE; }
FARPROC GetProcAddress(HMODULE h, const char* name)
{
    void* p = dlsym(!h || h == &g_exeModule ? RTLD_DEFAULT : h, name);
    if (!p) t_lastError = 127;   // ERROR_PROC_NOT_FOUND
    return reinterpret_cast<FARPROC>(p);
}
DWORD GetCurrentDirectoryA(DWORD size, char* buffer)
{
    char cwd[4096];
    if (!getcwd(cwd, sizeof(cwd))) return 0;
    const DWORD n = DWORD(std::strlen(cwd));
    if (n + 1 > size) return n + 1;
    std::memcpy(buffer, cwd, n + 1);
    return n;
}
DWORD GetCurrentDirectoryW(DWORD size, wchar_t* buffer)
{
    char cwd[4096];
    if (!getcwd(cwd, sizeof(cwd))) return 0;
    const std::wstring w = Win32Wide(cwd);
    if (w.size() + 1 > size) return DWORD(w.size() + 1);
    std::wmemcpy(buffer, w.c_str(), w.size() + 1);
    return DWORD(w.size());
}
BOOL SetCurrentDirectoryA(const char* path) { return chdir(Win32Path(path).c_str()) == 0 ? TRUE : FailErrno(); }
BOOL SetCurrentDirectoryW(const wchar_t* path) { return chdir(Win32Path(path).c_str()) == 0 ? TRUE : FailErrno(); }
DWORD GetTempPathA(DWORD size, char* buffer)
{
    const char* t = std::getenv("TMPDIR");
    std::string p = std::string(t && *t ? t : "/tmp") + "/";
    if (p.size() + 1 > size) return DWORD(p.size() + 1);
    std::memcpy(buffer, p.c_str(), p.size() + 1);
    return DWORD(p.size());
}
DWORD GetTempPathW(DWORD size, wchar_t* buffer)
{
    char narrow[4096];
    const DWORD n = GetTempPathA(sizeof(narrow), narrow);
    const std::wstring w = Win32Wide(narrow);
    if (!n || w.size() + 1 > size) return DWORD(w.size() + 1);
    std::wmemcpy(buffer, w.c_str(), w.size() + 1);
    return DWORD(w.size());
}

// ---- Files ----
namespace {
int OpenFlags(DWORD access, DWORD disposition)
{
    int flags = O_CLOEXEC;
    const bool read = access & (GENERIC_READ | GENERIC_ALL | FILE_READ_DATA);
    const bool write = access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA | FILE_APPEND_DATA);
    flags |= read && write ? O_RDWR : write ? O_WRONLY : O_RDONLY;
    switch (disposition)
    {
    case CREATE_NEW: flags |= O_CREAT | O_EXCL; break;
    case CREATE_ALWAYS: flags |= O_CREAT | O_TRUNC; break;
    case OPEN_ALWAYS: flags |= O_CREAT; break;
    case TRUNCATE_EXISTING: flags |= O_TRUNC; break;
    default: break;
    }
    return flags;
}
DWORD Attributes(const struct stat& st, const std::string& path)
{
    DWORD a = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    if (!(st.st_mode & S_IWUSR)) a |= FILE_ATTRIBUTE_READONLY;
    const size_t slash = path.rfind('/');
    if (path.compare(slash == std::string::npos ? 0 : slash + 1, 1, ".") == 0 && a != FILE_ATTRIBUTE_DIRECTORY) a |= FILE_ATTRIBUTE_HIDDEN;
    if (S_ISLNK(st.st_mode)) a |= FILE_ATTRIBUTE_REPARSE_POINT;
    return a;
}
void StatTimes(const struct stat& st, FILETIME* creation, FILETIME* access, FILETIME* write)
{
    auto conv = [](const timespec& t, FILETIME* f) {
        if (f) ToFileTime((uint64_t(t.tv_sec) + 11644473600ull) * 10000000ull + uint64_t(t.tv_nsec) / 100, f);
    };
    conv(st.st_mtim, creation);
    conv(st.st_atim, access);
    conv(st.st_mtim, write);
}
void ForgetParent(const std::string& p)
{
    const size_t slash = p.rfind('/');
    Win32ForgetDirectory(slash == std::string::npos ? std::string() : (slash ? p.substr(0, slash) : std::string("/")));
}
}
HANDLE CreateFileA(const char* path, DWORD access, DWORD, SECURITY_ATTRIBUTES*, DWORD disposition, DWORD flags, HANDLE)
{
    const std::string p = Win32Path(path);
    struct stat st;
    const bool existed = stat(p.c_str(), &st) == 0;
    if (existed && S_ISDIR(st.st_mode))
    {
        if (!(flags & FILE_FLAG_BACKUP_SEMANTICS)) { t_lastError = ERROR_ACCESS_DENIED; return INVALID_HANDLE_VALUE; }
        const int fd = open(p.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0) { FailErrno(); return INVALID_HANDLE_VALUE; }
        auto* f = new FileObject(fd);
        f->path = p;
        return f;
    }
    const int fd = open(p.c_str(), OpenFlags(access, disposition), 0644);
    if (fd < 0)
    {
        if (errno == EEXIST) t_lastError = ERROR_FILE_EXISTS;
        else if (errno == ENOENT)
        {
            const size_t slash = p.rfind('/');
            struct stat parent;
            t_lastError = slash != std::string::npos && slash && stat(p.substr(0, slash).c_str(), &parent) != 0
                              ? ERROR_PATH_NOT_FOUND : ERROR_FILE_NOT_FOUND;
        }
        else FailErrno();
        return INVALID_HANDLE_VALUE;
    }
    if (!existed) ForgetParent(p);
    auto* f = new FileObject(fd);
    f->path = p;
    f->append = (access & FILE_APPEND_DATA) && !(access & (GENERIC_WRITE | FILE_WRITE_DATA));
    f->deleteOnClose = flags & FILE_FLAG_DELETE_ON_CLOSE;
    // CREATE_ALWAYS / OPEN_ALWAYS on an existing file succeed with ERROR_ALREADY_EXISTS.
    t_lastError = existed && (disposition == CREATE_ALWAYS || disposition == OPEN_ALWAYS) ? ERROR_ALREADY_EXISTS : 0;
    return f;
}
int Win32HandleFd(HANDLE h)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    return f ? f->fd : -1;
}
std::string Win32HandlePath(HANDLE h)
{
    int fd = -1;
    if (h == GetStdHandle(STD_OUTPUT_HANDLE)) fd = 1;
    else if (h == GetStdHandle(STD_ERROR_HANDLE)) fd = 2;
    else if (h == GetStdHandle(STD_INPUT_HANDLE)) fd = 0;
    if (fd >= 0)
    {
        char link[64], target[4096];
        std::snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        const ssize_t n = readlink(link, target, sizeof target - 1);
        return n > 0 ? std::string(target, size_t(n)) : std::string();
    }
    auto* f = As<FileObject>(h, Object::Kind::File);
    return f ? f->path : std::string();
}
HANDLE CreateFileW(const wchar_t* path, DWORD access, DWORD share, SECURITY_ATTRIBUTES* s, DWORD disposition, DWORD flags, HANDLE t)
{
    return CreateFileA(Win32Utf8(path).c_str(), access, share, s, disposition, flags, t);
}
BOOL ReadFile(HANDLE h, void* buffer, DWORD bytes, DWORD* got, OVERLAPPED* overlapped)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    if (got) *got = 0;
    if (!f) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    // A guest (write-watched) buffer: read(2) does not fault on a re-armed page, it fails with EFAULT,
    // and a write-watch reset on another thread can re-arm it at any moment. Read into host memory
    // and copy: the copy's writes fault and are recorded like the game's own.
    if (Win32InWatchedGuest(buffer, bytes))
    {
        std::vector<char> bounce(bytes);
        DWORD n = 0;
        const BOOL ok = ReadFile(h, bounce.data(), bytes, &n, overlapped);
        std::memcpy(buffer, bounce.data(), n);
        if (got) *got = n;
        return ok;
    }
    DWORD done = 0;
    off_t offset = overlapped ? off_t((uint64_t(overlapped->OffsetHigh) << 32) | overlapped->Offset) : 0;
    while (done < bytes)
    {
        const ssize_t n = overlapped ? pread(f->fd, static_cast<char*>(buffer) + done, bytes - done, offset + done)
                                     : read(f->fd, static_cast<char*>(buffer) + done, bytes - done);
        if (n < 0) { if (errno == EINTR) continue; if (got) *got = done; return FailErrno(); }
        if (n == 0) break;
        done += DWORD(n);
        if (f->kind == Object::Kind::File && !overlapped)
        {
            struct stat st;
            if (fstat(f->fd, &st) == 0 && (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode))) break;   // pipes: what is there
        }
    }
    if (got) *got = done;
    if (overlapped) overlapped->InternalHigh = done;
    return TRUE;
}
BOOL WriteFile(HANDLE h, const void* buffer, DWORD bytes, DWORD* written, OVERLAPPED* overlapped)
{
    int fd = -1;
    if (h == GetStdHandle(STD_OUTPUT_HANDLE)) fd = 1;
    else if (h == GetStdHandle(STD_ERROR_HANDLE)) fd = 2;
    FileObject* f = fd < 0 ? As<FileObject>(h, Object::Kind::File) : nullptr;
    if (written) *written = 0;
    if (fd < 0 && !f) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    if (f) fd = f->fd;
    if (f && f->append) lseek(fd, 0, SEEK_END);
    DWORD done = 0;
    const off_t offset = overlapped ? off_t((uint64_t(overlapped->OffsetHigh) << 32) | overlapped->Offset) : 0;
    while (done < bytes)
    {
        const ssize_t n = overlapped ? pwrite(fd, static_cast<const char*>(buffer) + done, bytes - done, offset + done)
                                     : write(fd, static_cast<const char*>(buffer) + done, bytes - done);
        if (n < 0) { if (errno == EINTR) continue; if (written) *written = done; return FailErrno(); }
        done += DWORD(n);
    }
    if (written) *written = done;
    return TRUE;
}
BOOL SetFilePointerEx(HANDLE h, LARGE_INTEGER distance, LARGE_INTEGER* position, DWORD method)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    if (!f) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    const off_t r = lseek(f->fd, off_t(distance.QuadPart), method == FILE_BEGIN ? SEEK_SET : method == FILE_CURRENT ? SEEK_CUR : SEEK_END);
    if (r < 0) return FailErrno();
    if (position) position->QuadPart = r;
    return TRUE;
}
DWORD SetFilePointer(HANDLE h, LONG distance, LONG* high, DWORD method)
{
    LARGE_INTEGER d, p;
    d.QuadPart = high ? int64_t((uint64_t(uint32_t(*high)) << 32) | uint32_t(distance)) : int64_t(distance);
    if (!SetFilePointerEx(h, d, &p, method)) return INVALID_SET_FILE_POINTER;
    if (high) *high = LONG(p.QuadPart >> 32);
    return DWORD(p.QuadPart);
}
BOOL GetFileSizeEx(HANDLE h, LARGE_INTEGER* size)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    struct stat st;
    if (!f || fstat(f->fd, &st)) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    size->QuadPart = st.st_size;
    return TRUE;
}
DWORD GetFileSize(HANDLE h, DWORD* high)
{
    LARGE_INTEGER s;
    if (!GetFileSizeEx(h, &s)) return INVALID_FILE_SIZE;
    if (high) *high = DWORD(uint64_t(s.QuadPart) >> 32);
    return DWORD(s.QuadPart);
}
BOOL SetEndOfFile(HANDLE h)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    if (!f) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    const off_t at = lseek(f->fd, 0, SEEK_CUR);
    return at >= 0 && ftruncate(f->fd, at) == 0 ? TRUE : FailErrno();
}
BOOL FlushFileBuffers(HANDLE h)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    if (!f) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    return fsync(f->fd) == 0 ? TRUE : FailErrno();
}
DWORD GetFileType(HANDLE h)
{
    int fd = -1;
    if (h == GetStdHandle(STD_OUTPUT_HANDLE)) fd = 1;
    else if (h == GetStdHandle(STD_ERROR_HANDLE)) fd = 2;
    else if (h == GetStdHandle(STD_INPUT_HANDLE)) fd = 0;
    else if (auto* f = As<FileObject>(h, Object::Kind::File)) fd = f->fd;
    struct stat st;
    if (fd < 0 || fstat(fd, &st)) return FILE_TYPE_UNKNOWN;
    if (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) return FILE_TYPE_DISK;
    if (S_ISCHR(st.st_mode)) return FILE_TYPE_CHAR;
    if (S_ISFIFO(st.st_mode) || S_ISSOCK(st.st_mode)) return FILE_TYPE_PIPE;
    return FILE_TYPE_UNKNOWN;
}
BOOL GetFileTime(HANDLE h, FILETIME* creation, FILETIME* access, FILETIME* write)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    struct stat st;
    if (!f || fstat(f->fd, &st)) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    StatTimes(st, creation, access, write);
    return TRUE;
}
BOOL GetFileInformationByHandle(HANDLE h, BY_HANDLE_FILE_INFORMATION* info)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    struct stat st;
    if (!f || fstat(f->fd, &st)) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    std::memset(info, 0, sizeof(*info));
    info->dwFileAttributes = Attributes(st, f->path);
    StatTimes(st, &info->ftCreationTime, &info->ftLastAccessTime, &info->ftLastWriteTime);
    info->nFileSizeHigh = DWORD(uint64_t(st.st_size) >> 32);
    info->nFileSizeLow = DWORD(st.st_size);
    info->nNumberOfLinks = DWORD(st.st_nlink);
    info->dwVolumeSerialNumber = DWORD(st.st_dev);
    info->nFileIndexHigh = DWORD(uint64_t(st.st_ino) >> 32);
    info->nFileIndexLow = DWORD(st.st_ino);
    return TRUE;
}
HANDLE GetStdHandle(DWORD which) { return reinterpret_cast<HANDLE>(intptr_t(int32_t(which))); }
DWORD GetFileAttributesA(const char* path)
{
    const std::string p = Win32Path(path);
    struct stat st;
    if (stat(p.c_str(), &st)) { FailErrno(); return INVALID_FILE_ATTRIBUTES; }
    return Attributes(st, p);
}
DWORD GetFileAttributesW(const wchar_t* path) { return GetFileAttributesA(Win32Utf8(path).c_str()); }
BOOL GetFileAttributesExA(const char* path, GET_FILEEX_INFO_LEVELS, void* out)
{
    const std::string p = Win32Path(path);
    struct stat st;
    if (stat(p.c_str(), &st)) return FailErrno();
    auto* d = static_cast<WIN32_FILE_ATTRIBUTE_DATA*>(out);
    d->dwFileAttributes = Attributes(st, p);
    StatTimes(st, &d->ftCreationTime, &d->ftLastAccessTime, &d->ftLastWriteTime);
    d->nFileSizeHigh = DWORD(uint64_t(st.st_size) >> 32);
    d->nFileSizeLow = DWORD(st.st_size);
    return TRUE;
}
BOOL GetFileAttributesExW(const wchar_t* path, GET_FILEEX_INFO_LEVELS level, void* out)
{
    return GetFileAttributesExA(Win32Utf8(path).c_str(), level, out);
}
BOOL SetFileAttributesW(const wchar_t* path, DWORD attributes)
{
    const std::string p = Win32Path(path);
    struct stat st;
    if (stat(p.c_str(), &st)) return FailErrno();
    const mode_t mode = (attributes & FILE_ATTRIBUTE_READONLY) ? (st.st_mode & ~mode_t(0222)) : (st.st_mode | S_IWUSR);
    return chmod(p.c_str(), mode) == 0 ? TRUE : FailErrno();
}
BOOL CreateDirectoryA(const char* path, SECURITY_ATTRIBUTES*)
{
    const std::string p = Win32Path(path);
    if (mkdir(p.c_str(), 0755) == 0) { ForgetParent(p); return TRUE; }
    if (errno == EEXIST) { t_lastError = ERROR_ALREADY_EXISTS; return FALSE; }
    if (errno == ENOENT) { t_lastError = ERROR_PATH_NOT_FOUND; return FALSE; }
    return FailErrno();
}
BOOL CreateDirectoryW(const wchar_t* path, SECURITY_ATTRIBUTES* s) { return CreateDirectoryA(Win32Utf8(path).c_str(), s); }
BOOL RemoveDirectoryA(const char* path)
{
    const std::string p = Win32Path(path);
    if (rmdir(p.c_str())) return FailErrno();
    ForgetParent(p);
    return TRUE;
}
BOOL RemoveDirectoryW(const wchar_t* path) { return RemoveDirectoryA(Win32Utf8(path).c_str()); }
BOOL DeleteFileA(const char* path)
{
    const std::string p = Win32Path(path);
    if (unlink(p.c_str())) return FailErrno();
    ForgetParent(p);
    return TRUE;
}
BOOL DeleteFileW(const wchar_t* path) { return DeleteFileA(Win32Utf8(path).c_str()); }
BOOL MoveFileExA(const char* from, const char* to, DWORD flags)
{
    const std::string a = Win32Path(from), b = Win32Path(to);
    struct stat st;
    if (!(flags & MOVEFILE_REPLACE_EXISTING) && lstat(b.c_str(), &st) == 0) { t_lastError = ERROR_ALREADY_EXISTS; return FALSE; }
    if (rename(a.c_str(), b.c_str()))
    {
        if (errno != EXDEV || !(flags & MOVEFILE_COPY_ALLOWED)) return FailErrno();
        if (!CopyFileA(from, to, FALSE)) return FALSE;
        unlink(a.c_str());
    }
    if (flags & MOVEFILE_WRITE_THROUGH) sync();
    ForgetParent(a);
    ForgetParent(b);
    return TRUE;
}
BOOL MoveFileExW(const wchar_t* from, const wchar_t* to, DWORD flags)
{
    return MoveFileExA(Win32Utf8(from).c_str(), Win32Utf8(to).c_str(), flags);
}
BOOL MoveFileA(const char* from, const char* to) { return MoveFileExA(from, to, MOVEFILE_COPY_ALLOWED); }
BOOL MoveFileW(const wchar_t* from, const wchar_t* to) { return MoveFileExW(from, to, MOVEFILE_COPY_ALLOWED); }
BOOL CopyFileA(const char* from, const char* to, BOOL failIfExists)
{
    std::error_code e;
    const auto option = failIfExists ? std::filesystem::copy_options::none : std::filesystem::copy_options::overwrite_existing;
    if (!std::filesystem::copy_file(Win32Path(from), Win32Path(to), option, e))
    {
        t_lastError = e == std::errc::file_exists ? ERROR_FILE_EXISTS : Win32ErrorFromErrno(e.value());
        return FALSE;
    }
    ForgetParent(Win32Path(to));
    return TRUE;
}
BOOL CopyFileW(const wchar_t* from, const wchar_t* to, BOOL failIfExists)
{
    return CopyFileA(Win32Utf8(from).c_str(), Win32Utf8(to).c_str(), failIfExists);
}
namespace {
// "dir/pattern" -> the matching names (fnmatch, case-insensitive like NTFS).
HANDLE FindFirst(const std::string& pattern, std::string& first)
{
    std::string p = pattern;
    std::replace(p.begin(), p.end(), '\\', '/');
    const size_t slash = p.rfind('/');
    std::string dir = slash == std::string::npos ? "." : (slash ? p.substr(0, slash) : "/");
    const std::string glob = slash == std::string::npos ? p : p.substr(slash + 1);
    dir = Win32Path(dir.c_str());
    auto* f = new FindObject();
    f->dir = dir;
    if (DIR* d = opendir(dir.c_str()))
    {
        while (dirent* e = readdir(d))
            if (glob == "*" || glob == "*.*" || fnmatch(glob.c_str(), e->d_name, FNM_CASEFOLD) == 0)
                f->names.emplace_back(e->d_name);
        closedir(d);
    }
    else { delete f; FailErrno(); if (t_lastError == ERROR_FILE_NOT_FOUND) t_lastError = ERROR_PATH_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    if (f->names.empty()) { delete f; t_lastError = ERROR_FILE_NOT_FOUND; return INVALID_HANDLE_VALUE; }
    first = f->names[f->next++];
    return f;
}
template <typename Data> void FillFind(FindObject* f, const std::string& name, Data* data, bool wide)
{
    std::memset(data, 0, sizeof(*data));
    struct stat st{};
    const std::string full = f->dir + "/" + name;
    if (stat(full.c_str(), &st) == 0)
    {
        data->dwFileAttributes = Attributes(st, full);
        StatTimes(st, &data->ftCreationTime, &data->ftLastAccessTime, &data->ftLastWriteTime);
        data->nFileSizeHigh = DWORD(uint64_t(st.st_size) >> 32);
        data->nFileSizeLow = DWORD(st.st_size);
    }
    if constexpr (sizeof(data->cFileName[0]) == sizeof(wchar_t))
    {
        const std::wstring w = Win32Wide(name.c_str());
        std::wcsncpy(reinterpret_cast<wchar_t*>(data->cFileName), w.c_str(), MAX_PATH - 1);
    }
    else
        std::strncpy(reinterpret_cast<char*>(data->cFileName), name.c_str(), MAX_PATH - 1);
    (void)wide;
}
}
HANDLE FindFirstFileA(const char* pattern, WIN32_FIND_DATAA* data)
{
    std::string first;
    HANDLE h = FindFirst(pattern, first);
    if (h != INVALID_HANDLE_VALUE) FillFind(static_cast<FindObject*>(h), first, data, false);
    return h;
}
HANDLE FindFirstFileW(const wchar_t* pattern, WIN32_FIND_DATAW* data)
{
    std::string first;
    HANDLE h = FindFirst(Win32Utf8(pattern), first);
    if (h != INVALID_HANDLE_VALUE) FillFind(static_cast<FindObject*>(h), first, data, true);
    return h;
}
HANDLE FindFirstFileExW(const wchar_t* pattern, FINDEX_INFO_LEVELS, void* data, FINDEX_SEARCH_OPS, void*, DWORD)
{
    return FindFirstFileW(pattern, static_cast<WIN32_FIND_DATAW*>(data));
}
HANDLE FindFirstFileExA(const char* pattern, FINDEX_INFO_LEVELS, void* data, FINDEX_SEARCH_OPS, void*, DWORD)
{
    return FindFirstFileA(pattern, static_cast<WIN32_FIND_DATAA*>(data));
}
BOOL FindNextFileA(HANDLE h, WIN32_FIND_DATAA* data)
{
    auto* f = As<FindObject>(h, Object::Kind::Find);
    if (!f) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    if (f->next >= f->names.size()) { t_lastError = ERROR_NO_MORE_FILES; return FALSE; }
    FillFind(f, f->names[f->next++], data, false);
    return TRUE;
}
BOOL FindNextFileW(HANDLE h, WIN32_FIND_DATAW* data)
{
    auto* f = As<FindObject>(h, Object::Kind::Find);
    if (!f) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    if (f->next >= f->names.size()) { t_lastError = ERROR_NO_MORE_FILES; return FALSE; }
    FillFind(f, f->names[f->next++], data, true);
    return TRUE;
}
BOOL FindClose(HANDLE h) { return CloseHandle(h); }
DWORD GetFullPathNameA(const char* path, DWORD size, char* buffer, char** filePart)
{
    std::error_code e;
    const std::string full = std::filesystem::absolute(Win32Path(path), e).lexically_normal().string();
    if (full.size() + 1 > size) return DWORD(full.size() + 1);
    std::memcpy(buffer, full.c_str(), full.size() + 1);
    if (filePart) { char* s = std::strrchr(buffer, '/'); *filePart = s ? s + 1 : buffer; }
    return DWORD(full.size());
}
DWORD GetFullPathNameW(const wchar_t* path, DWORD size, wchar_t* buffer, wchar_t** filePart)
{
    char narrow[4096];
    if (!GetFullPathNameA(Win32Utf8(path).c_str(), sizeof(narrow), narrow, nullptr)) return 0;
    const std::wstring w = Win32Wide(narrow);
    if (w.size() + 1 > size) return DWORD(w.size() + 1);
    std::wmemcpy(buffer, w.c_str(), w.size() + 1);
    if (filePart) { wchar_t* s = std::wcsrchr(buffer, L'/'); *filePart = s ? s + 1 : buffer; }
    return DWORD(w.size());
}
BOOL CreatePipe(HANDLE* readPipe, HANDLE* writePipe, SECURITY_ATTRIBUTES*, DWORD size)
{
    int fds[2];
    if (pipe2(fds, O_CLOEXEC)) return FailErrno();
    // The buffer size asked for (Linux pipes hold 64 KB by default; the log pipe asks for 1 MB).
    if (size > 65536) fcntl(fds[1], F_SETPIPE_SZ, int(size));
    *readPipe = new FileObject(fds[0]);
    *writePipe = new FileObject(fds[1]);
    return TRUE;
}
BOOL PeekNamedPipe(HANDLE h, void*, DWORD, DWORD*, DWORD* available, DWORD*)
{
    auto* f = As<FileObject>(h, Object::Kind::File);
    if (!f) { t_lastError = ERROR_INVALID_HANDLE; return FALSE; }
    int n = 0;
    if (ioctl(f->fd, FIONREAD, &n)) return FailErrno();
    if (available) *available = DWORD(n);
    return TRUE;
}
HANDLE CreateFileMappingW(HANDLE file, SECURITY_ATTRIBUTES*, DWORD, DWORD, DWORD, const wchar_t*)
{
    auto* f = As<FileObject>(file, Object::Kind::File);
    struct stat st;
    if (!f || fstat(f->fd, &st)) { t_lastError = ERROR_INVALID_HANDLE; return nullptr; }
    auto* m = new MappingObject();
    m->fd = dup(f->fd);
    m->size = size_t(st.st_size);
    return m;
}
HANDLE CreateFileMappingA(HANDLE file, SECURITY_ATTRIBUTES* s, DWORD p, DWORD hi, DWORD lo, const char*)
{
    return CreateFileMappingW(file, s, p, hi, lo, nullptr);
}
namespace { std::mutex g_viewMutex; std::map<const void*, size_t> g_views; }
void* MapViewOfFile(HANDLE mapping, DWORD access, DWORD offsetHigh, DWORD offsetLow, SIZE_T bytes)
{
    auto* m = As<MappingObject>(mapping, Object::Kind::Mapping);
    if (!m) { t_lastError = ERROR_INVALID_HANDLE; return nullptr; }
    const uint64_t offset = (uint64_t(offsetHigh) << 32) | offsetLow;
    const size_t length = bytes ? bytes : m->size - size_t(offset);
    void* p = mmap(nullptr, length, (access & FILE_MAP_WRITE) ? PROT_READ | PROT_WRITE : PROT_READ,
                   (access & FILE_MAP_WRITE) ? MAP_SHARED : MAP_PRIVATE, m->fd, off_t(offset));
    if (p == MAP_FAILED) { FailErrno(); return nullptr; }
    std::lock_guard l(g_viewMutex);
    g_views[p] = length;
    return p;
}
BOOL UnmapViewOfFile(const void* view)
{
    std::lock_guard l(g_viewMutex);
    auto it = g_views.find(view);
    if (it == g_views.end()) return FALSE;
    munmap(const_cast<void*>(view), it->second);
    g_views.erase(it);
    return TRUE;
}

// ---- INI files ----
namespace {
std::mutex g_iniMutex;
struct IniLine { std::string text; };
std::vector<std::string> ReadLines(const std::string& path)
{
    std::vector<std::string> lines;
    std::ifstream in(path, std::ios::binary);
    std::string line;
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    if (!lines.empty() && lines[0].rfind("\xEF\xBB\xBF", 0) == 0) lines[0].erase(0, 3);
    return lines;
}
std::string Trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}
bool IsSection(const std::string& line, std::string& name)
{
    const std::string t = Trim(line);
    if (t.size() < 2 || t[0] != '[') return false;
    const size_t close = t.find(']');
    if (close == std::string::npos) return false;
    name = Trim(t.substr(1, close - 1));
    return true;
}
bool Find(const std::vector<std::string>& lines, const char* section, const char* key, std::string& value)
{
    bool in = false;
    for (const auto& line : lines)
    {
        std::string name;
        if (IsSection(line, name)) { in = strcasecmp(name.c_str(), section) == 0; continue; }
        if (!in) continue;
        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        if (strcasecmp(Trim(line.substr(0, eq)).c_str(), key) == 0)
        {
            value = Trim(line.substr(eq + 1));
            if (value.size() >= 2 && ((value.front() == '"' && value.back() == '"') || (value.front() == '\'' && value.back() == '\'')))
                value = value.substr(1, value.size() - 2);
            return true;
        }
    }
    return false;
}
}
DWORD GetPrivateProfileStringA(const char* section, const char* key, const char* fallback, char* out, DWORD size,
                               const char* path)
{
    if (!out || !size) return 0;
    std::lock_guard l(g_iniMutex);
    const auto lines = ReadLines(Win32Path(path));
    std::string value;
    if (!section || !key)
    {
        // Lists: section names, or the keys of a section, each NUL-terminated.
        std::string list;
        bool in = false;
        for (const auto& line : lines)
        {
            std::string name;
            if (IsSection(line, name)) { if (!section) list += name + '\0'; in = section && strcasecmp(name.c_str(), section) == 0; continue; }
            if (in) { const size_t eq = line.find('='); if (eq != std::string::npos) list += Trim(line.substr(0, eq)) + '\0'; }
        }
        const size_t n = std::min<size_t>(list.size(), size - 1);
        std::memcpy(out, list.data(), n);
        out[n] = 0;
        if (n + 1 < size) out[n + 1] = 0;
        return DWORD(n);
    }
    if (!Find(lines, section, key, value)) value = fallback ? fallback : "";
    const size_t n = std::min<size_t>(value.size(), size - 1);
    std::memcpy(out, value.data(), n);
    out[n] = 0;
    return DWORD(n);
}
UINT GetPrivateProfileIntA(const char* section, const char* key, int fallback, const char* path)
{
    char buffer[64];
    if (!GetPrivateProfileStringA(section, key, "", buffer, sizeof(buffer), path) || !buffer[0]) return UINT(fallback);
    return UINT(std::strtol(buffer, nullptr, 10));
}
BOOL WritePrivateProfileStringA(const char* section, const char* key, const char* value, const char* path)
{
    if (!section) return FALSE;
    std::lock_guard l(g_iniMutex);
    const std::string p = Win32Path(path);
    auto lines = ReadLines(p);
    // Locate the section's range.
    int begin = -1, end = int(lines.size());
    for (int i = 0; i < int(lines.size()); ++i)
    {
        std::string name;
        if (!IsSection(lines[i], name)) continue;
        if (begin >= 0) { end = i; break; }
        if (strcasecmp(name.c_str(), section) == 0) begin = i;
    }
    if (!key)
    {
        if (begin >= 0) lines.erase(lines.begin() + begin, lines.begin() + end);   // delete the section
    }
    else if (begin < 0)
    {
        if (value)
        {
            if (!lines.empty() && !lines.back().empty()) lines.emplace_back();
            lines.push_back(std::string("[") + section + "]");
            lines.push_back(std::string(key) + "=" + value);
        }
    }
    else
    {
        int found = -1, lastValue = begin;
        for (int i = begin + 1; i < end; ++i)
        {
            const size_t eq = lines[i].find('=');
            if (eq == std::string::npos) continue;
            lastValue = i;
            if (strcasecmp(Trim(lines[i].substr(0, eq)).c_str(), key) == 0) { found = i; break; }
        }
        if (found >= 0)
        {
            if (value) lines[found] = std::string(key) + "=" + value;
            else lines.erase(lines.begin() + found);
        }
        else if (value)
            lines.insert(lines.begin() + lastValue + 1, std::string(key) + "=" + value);
    }
    const std::string temp = p + ".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out) { t_lastError = Win32ErrorFromErrno(errno); return FALSE; }
        for (const auto& line : lines) out << line << "\r\n";
        if (!out) return FALSE;
    }
    if (std::rename(temp.c_str(), p.c_str())) return FailErrno();
    ForgetParent(p);
    return TRUE;
}
UINT GetPrivateProfileIntW(const wchar_t* section, const wchar_t* key, int fallback, const wchar_t* path)
{
    return GetPrivateProfileIntA(Win32Utf8(section).c_str(), Win32Utf8(key).c_str(), fallback, Win32Utf8(path).c_str());
}
DWORD GetPrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* fallback, wchar_t* out,
                               DWORD size, const wchar_t* path)
{
    std::vector<char> narrow(size_t(size) * 4 + 4);
    const std::string s = Win32Utf8(section), k = Win32Utf8(key);
    GetPrivateProfileStringA(section ? s.c_str() : nullptr, key ? k.c_str() : nullptr, fallback ? Win32Utf8(fallback).c_str() : "",
                             narrow.data(), DWORD(narrow.size()), Win32Utf8(path).c_str());
    const std::wstring w = Win32Wide(narrow.data());
    const size_t n = std::min<size_t>(w.size(), size ? size - 1 : 0);
    if (size) { std::wmemcpy(out, w.c_str(), n); out[n] = 0; }
    return DWORD(n);
}
BOOL WritePrivateProfileStringW(const wchar_t* section, const wchar_t* key, const wchar_t* value, const wchar_t* path)
{
    const std::string s = Win32Utf8(section), k = Win32Utf8(key), v = Win32Utf8(value);
    return WritePrivateProfileStringA(section ? s.c_str() : nullptr, key ? k.c_str() : nullptr, value ? v.c_str() : nullptr,
                                      Win32Utf8(path).c_str());
}
FILE* _wfopen(const char* path, const wchar_t* mode) { return _wfopen(Win32Wide(path).c_str(), mode); }
