// Linux: Windows virtual memory and exception semantics the runtime relies on.
//
// - The guest reservation (VirtualAlloc with MEM_WRITE_WATCH) keeps a byte of state per 4 KB page:
//   its Windows protection, PAGE_GUARD, and the write-watch bit. A watched page that is logically
//   writable stays read-only in hardware until its first write, which the SIGSEGV handler records
//   and lets through (the technique of PR #47's host_vm_linux.cpp, iotlineage). GetWriteWatch /
//   ResetWriteWatch read and re-arm those bits.
// - Vectored exception handlers and the unhandled-exception filter run from the SIGSEGV / SIGBUS /
//   SIGILL / SIGFPE / SIGTRAP handler on the faulting thread with a CONTEXT built from the
//   ucontext; EXCEPTION_CONTINUE_EXECUTION writes the CONTEXT back (RIP, flags - the trap flag
//   single-steps - and the integer registers) and resumes.
// - PAGE_GUARD is one-shot as on Windows: the first touch lifts it and raises
//   STATUS_GUARD_PAGE_VIOLATION.
#include <windows.h>

#include <atomic>
#include <csetjmp>
#include <csignal>
#include <cstring>
#include <execinfo.h>
#include <sys/uio.h>
#include <algorithm>
#include <memory>
#include <mutex>
#include <new>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>
#include <cstdio>
#include <vector>

namespace {
constexpr size_t kPage = 4096;
// Page state bits.
constexpr uint8_t kPermMask = 3, kNone = 0, kRead = 1, kWrite = 2;
constexpr uint8_t kGuard = 4, kDirty = 8;

uint8_t* g_base = nullptr;          // the write-watched reservation (the guest)
size_t g_bytes = 0;
uint8_t* g_state = nullptr;         // one byte per page
bool g_watch = false;
std::atomic_flag g_lock = ATOMIC_FLAG_INIT;
struct SpinLock {
    SpinLock() { while (g_lock.test_and_set(std::memory_order_acquire)) _mm_pause(); }
    ~SpinLock() { g_lock.clear(std::memory_order_release); }
};

int Native(uint8_t s)
{
    if (s & kGuard) return PROT_NONE;
    switch (s & kPermMask)
    {
    case kNone: return PROT_NONE;
    case kRead: return PROT_READ;
    default: return (!g_watch || (s & kDirty)) ? PROT_READ | PROT_WRITE : PROT_READ;
    }
}
// Caller holds the lock. Applies the native protection of [first, last) in runs.
bool ApplyLocked(size_t first, size_t last)
{
    for (size_t p = first; p < last;)
    {
        const int prot = Native(g_state[p]);
        size_t q = p + 1;
        while (q < last && Native(g_state[q]) == prot) ++q;
        if (syscall(SYS_mprotect, g_base + p * kPage, (q - p) * kPage, prot) != 0) return false;
        p = q;
    }
    return true;
}
// Write watch could not re-protect a page (mprotect failed: ENOMEM past vm.max_map_count). Caller
// holds the lock; may run in the fault handler, so only async-signal-safe calls. From here on the
// writable pages stay writable and GetWriteWatch fails, which its callers take as "everything may
// have been written" (the GPU backend then re-uploads on every use).
void WatchFailedLocked()
{
    if (!g_watch) return;
    g_watch = false;
    static const char msg[] = "[runtime] write watch off: mprotect failed (vm.max_map_count?); guest pages count as always written\n";
    (void)!write(2, msg, sizeof(msg) - 1);
    if (!ApplyLocked(0, g_bytes / kPage))
    {
        static const char fatal[] = "[runtime] fatal: cannot restore guest memory protection\n";
        (void)!write(2, fatal, sizeof(fatal) - 1);
        _exit(134);
    }
}
// Caller holds the lock. Re-arms the written pages of [first, last): hardware read-only FIRST,
// then the bit cleared, so a write between the two faults (and waits for the lock) instead of
// passing through a still-writable page unrecorded.
void RearmLocked(size_t first, size_t last)
{
    for (size_t p = first; p < last;)
    {
        if (!(g_state[p] & kDirty)) { ++p; continue; }
        const int prot = Native(uint8_t(g_state[p] & ~kDirty));
        size_t q = p + 1;
        while (q < last && (g_state[q] & kDirty) && Native(uint8_t(g_state[q] & ~kDirty)) == prot) ++q;
        if (syscall(SYS_mprotect, g_base + p * kPage, (q - p) * kPage, prot) != 0) { WatchFailedLocked(); return; }
        for (size_t i = p; i < q; ++i) g_state[i] &= uint8_t(~kDirty);
        p = q;
    }
}
bool InGuest(const void* a, size_t n = 1)
{
    const uintptr_t p = uintptr_t(a), b = uintptr_t(g_base);
    return g_base && p >= b && p - b < g_bytes && n <= g_bytes - (p - b);
}
uint8_t PermOf(DWORD protect)
{
    switch (protect & 0xFF)
    {
    case PAGE_NOACCESS: return kNone;
    case PAGE_READONLY: case PAGE_EXECUTE: case PAGE_EXECUTE_READ: return kRead;
    default: return kWrite;
    }
}
DWORD ProtectOf(uint8_t s)
{
    DWORD p = (s & kPermMask) == kNone ? PAGE_NOACCESS : (s & kPermMask) == kRead ? PAGE_READONLY : PAGE_READWRITE;
    return p | ((s & kGuard) ? PAGE_GUARD : 0);
}
int NativeOf(DWORD protect)
{
    if (protect & PAGE_GUARD) return PROT_NONE;
    switch (PermOf(protect)) { case kNone: return PROT_NONE; case kRead: return PROT_READ; default: return PROT_READ | PROT_WRITE; }
}

// Plain (non-guest) allocations: their sizes for VirtualFree / VirtualQuery.
std::mutex g_allocMutex;
std::vector<std::pair<uintptr_t, size_t>> g_allocs;

// ---- Exceptions ----
std::mutex g_vehMutex;                                        // registration only
std::atomic<PVECTORED_EXCEPTION_HANDLER> g_veh[16];
std::atomic<int> g_vehCount{ 0 };
std::atomic<LPTOP_LEVEL_EXCEPTION_FILTER> g_filter{ nullptr };
struct sigaction g_previous[32];
bool g_installed = false;

void ToContext(const ucontext_t* u, CONTEXT* c)
{
    std::memset(c, 0, sizeof(*c));
    const greg_t* g = u->uc_mcontext.gregs;
    c->ContextFlags = CONTEXT_FULL;
    c->Rax = g[REG_RAX]; c->Rcx = g[REG_RCX]; c->Rdx = g[REG_RDX]; c->Rbx = g[REG_RBX];
    c->Rsp = g[REG_RSP]; c->Rbp = g[REG_RBP]; c->Rsi = g[REG_RSI]; c->Rdi = g[REG_RDI];
    c->R8 = g[REG_R8]; c->R9 = g[REG_R9]; c->R10 = g[REG_R10]; c->R11 = g[REG_R11];
    c->R12 = g[REG_R12]; c->R13 = g[REG_R13]; c->R14 = g[REG_R14]; c->R15 = g[REG_R15];
    c->Rip = g[REG_RIP];
    c->EFlags = DWORD(g[REG_EFL]);
    if (u->uc_mcontext.fpregs)
    {
        c->MxCsr = c->FltSave.MxCsr = u->uc_mcontext.fpregs->mxcsr;
        c->FltSave.ControlWord = u->uc_mcontext.fpregs->cwd;
        c->FltSave.StatusWord = u->uc_mcontext.fpregs->swd;
        static_assert(sizeof(u->uc_mcontext.fpregs->_xmm) == sizeof(c->Xmm));
        std::memcpy(c->Xmm, u->uc_mcontext.fpregs->_xmm, sizeof(c->Xmm));
    }
}
void FromContext(const CONTEXT* c, ucontext_t* u)
{
    greg_t* g = u->uc_mcontext.gregs;
    g[REG_RAX] = c->Rax; g[REG_RCX] = c->Rcx; g[REG_RDX] = c->Rdx; g[REG_RBX] = c->Rbx;
    g[REG_RSP] = c->Rsp; g[REG_RBP] = c->Rbp; g[REG_RSI] = c->Rsi; g[REG_RDI] = c->Rdi;
    g[REG_R8] = c->R8; g[REG_R9] = c->R9; g[REG_R10] = c->R10; g[REG_R11] = c->R11;
    g[REG_R12] = c->R12; g[REG_R13] = c->R13; g[REG_R14] = c->R14; g[REG_R15] = c->R15;
    g[REG_RIP] = c->Rip;
    g[REG_EFL] = greg_t(c->EFlags);
    if (u->uc_mcontext.fpregs)
    {
        u->uc_mcontext.fpregs->mxcsr = c->FltSave.MxCsr != c->MxCsr && c->FltSave.MxCsr != u->uc_mcontext.fpregs->mxcsr
                                           ? c->FltSave.MxCsr : c->MxCsr;
        std::memcpy(u->uc_mcontext.fpregs->_xmm, c->Xmm, sizeof(c->Xmm));
    }
}

// Runs the vectored handlers; true = resume (context written back).
bool Dispatch(DWORD code, siginfo_t* info, ucontext_t* u, bool write, uintptr_t address)
{
    EXCEPTION_RECORD record{};
    record.ExceptionCode = code;
    record.ExceptionAddress = reinterpret_cast<void*>(u->uc_mcontext.gregs[REG_RIP]);
    if (code == EXCEPTION_ACCESS_VIOLATION || code == STATUS_GUARD_PAGE_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR)
    {
        record.NumberParameters = 2;
        record.ExceptionInformation[0] = write ? 1 : 0;
        record.ExceptionInformation[1] = address;
    }
    CONTEXT context;
    ToContext(u, &context);
    EXCEPTION_POINTERS pointers{ &record, &context };
    const int n = g_vehCount.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (auto h = g_veh[i].load(std::memory_order_acquire))
            if (h(&pointers) == EXCEPTION_CONTINUE_EXECUTION) { FromContext(&context, u); return true; }
    (void)info;
    return false;
}

void Unhandled(int number, DWORD code, siginfo_t* info, ucontext_t* u, bool write, uintptr_t address)
{
    if (auto filter = g_filter.load(std::memory_order_acquire))
    {
        EXCEPTION_RECORD record{};
        record.ExceptionCode = code;
        record.ExceptionAddress = reinterpret_cast<void*>(u->uc_mcontext.gregs[REG_RIP]);
        record.NumberParameters = 2;
        record.ExceptionInformation[0] = write ? 1 : 0;
        record.ExceptionInformation[1] = address;
        CONTEXT context;
        ToContext(u, &context);
        EXCEPTION_POINTERS pointers{ &record, &context };
        if (filter(&pointers) == EXCEPTION_CONTINUE_EXECUTION) { FromContext(&context, u); return; }
    }
    // Default action: restore the previous handler and re-raise (core dump / exit by signal).
    sigaction(number, &g_previous[number], nullptr);
    if (g_previous[number].sa_handler == SIG_IGN || g_previous[number].sa_handler == SIG_DFL)
    {
        struct sigaction d{};
        d.sa_handler = SIG_DFL;
        sigaction(number, &d, nullptr);
    }
    (void)info;
}

// Win32Try's recovery points, innermost first.
struct TryFrame { sigjmp_buf jump; int (*filter)(EXCEPTION_POINTERS*); TryFrame* outer; };
thread_local TryFrame* t_try = nullptr;

// A fault no vectored handler took, inside Win32Try: its filter decides (true: resumed here).
bool TryRecover(DWORD code, ucontext_t* u, bool write, uintptr_t address)
{
    TryFrame* f = t_try;
    if (!f) return false;
    EXCEPTION_RECORD record{};
    record.ExceptionCode = code;
    record.ExceptionAddress = reinterpret_cast<void*>(u->uc_mcontext.gregs[REG_RIP]);
    record.NumberParameters = 2;
    record.ExceptionInformation[0] = write ? 1 : 0;
    record.ExceptionInformation[1] = address;
    CONTEXT context;
    ToContext(u, &context);
    EXCEPTION_POINTERS pointers{ &record, &context };
    const int verdict = f->filter ? f->filter(&pointers) : EXCEPTION_EXECUTE_HANDLER;
    if (verdict == EXCEPTION_CONTINUE_EXECUTION) { FromContext(&context, u); return true; }
    if (verdict != EXCEPTION_EXECUTE_HANDLER) return false;
    t_try = f->outer;
    siglongjmp(f->jump, 1);    // restores the signal mask saved by sigsetjmp
}

void Handler(int number, siginfo_t* info, void* raw)
{
    auto* u = static_cast<ucontext_t*>(raw);
    const int savedErrno = errno;
    const uintptr_t address = uintptr_t(info->si_addr);
    const bool write = number == SIGSEGV && (u->uc_mcontext.gregs[REG_ERR] & 2) != 0;
    DWORD code = EXCEPTION_ACCESS_VIOLATION;
    if (number == SIGSEGV && InGuest(info->si_addr))
    {
        const size_t page = (address - uintptr_t(g_base)) / kPage;
        bool guardHit = false;
        {
            SpinLock lock;
            uint8_t& s = g_state[page];
            if (s & kGuard)
            {
                s &= uint8_t(~kGuard);
                if (!ApplyLocked(page, page + 1)) WatchFailedLocked();
                guardHit = true;
            }
            else if ((s & kPermMask) == kWrite)
            {
                // A watched page's first write, or a race with another thread that opened it.
                if (g_watch && !(s & kDirty)) { s |= kDirty; if (!ApplyLocked(page, page + 1)) WatchFailedLocked(); }
                errno = savedErrno;
                return;
            }
            else if ((s & kPermMask) == kRead && !write)
            {
                errno = savedErrno;     // raced with a protection change; retry
                return;
            }
        }
        if (guardHit)
        {
            Dispatch(STATUS_GUARD_PAGE_VIOLATION, info, u, write, address);
            errno = savedErrno;
            return;                     // the guard is gone: the access is retried either way
        }
    }
    switch (number)
    {
    case SIGILL: code = EXCEPTION_ILLEGAL_INSTRUCTION; break;
    case SIGFPE:
        code = info->si_code == FPE_INTDIV ? EXCEPTION_INT_DIVIDE_BY_ZERO : info->si_code == FPE_INTOVF ? EXCEPTION_INT_OVERFLOW
             : info->si_code == FPE_FLTDIV ? EXCEPTION_FLT_DIVIDE_BY_ZERO : info->si_code == FPE_FLTOVF ? EXCEPTION_FLT_OVERFLOW
             : info->si_code == FPE_FLTUND ? EXCEPTION_FLT_UNDERFLOW : info->si_code == FPE_FLTRES ? EXCEPTION_FLT_INEXACT_RESULT
             : EXCEPTION_FLT_INVALID_OPERATION;
        break;
    case SIGTRAP:
        code = info->si_code == TRAP_BRKPT ? EXCEPTION_BREAKPOINT : EXCEPTION_SINGLE_STEP;
        // Windows clears the trap flag when it raises the single-step exception; a handler sets it
        // again to keep stepping.
        if (code == EXCEPTION_SINGLE_STEP) u->uc_mcontext.gregs[REG_EFL] &= ~greg_t(0x100);
        break;
    case SIGBUS: code = EXCEPTION_IN_PAGE_ERROR; break;
    default: break;
    }
    if (Dispatch(code, info, u, write, address)) { errno = savedErrno; return; }
    if (TryRecover(code, u, write, address)) { errno = savedErrno; return; }
    Unhandled(number, code, info, u, write, address);
    errno = savedErrno;
}

void InstallHandlers()
{
    if (g_installed) return;
    g_installed = true;
    // Faults on a guest thread with a deep stack must still be handled: an alternate stack per
    // thread is not set up for threads the runtime did not create, so handlers run on the
    // thread's own stack (8 MB for guest threads).
    struct sigaction a{};
    sigemptyset(&a.sa_mask);
    a.sa_sigaction = Handler;
    a.sa_flags = SA_SIGINFO | SA_NODEFER;
    for (int s : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP }) sigaction(s, &a, &g_previous[s]);
}
} // namespace

// A library loaded later (Steam's client) may install its own fault handlers over ours, which
// would end write watch and the vectored handlers. Take them back; theirs become the ones the
// default action falls through to.
void Win32ReclaimSignalHandlers(const char* after)
{
    if (!g_installed) return;
    for (int s : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP })
    {
        struct sigaction current{};
        sigaction(s, nullptr, &current);
        if ((current.sa_flags & SA_SIGINFO) && current.sa_sigaction == Handler) continue;
        struct sigaction a{};
        sigemptyset(&a.sa_mask);
        a.sa_sigaction = Handler;
        a.sa_flags = SA_SIGINFO | SA_NODEFER;
        g_previous[s] = current;
        sigaction(s, &a, nullptr);
        std::fprintf(stderr, "[runtime] signal %d handler replaced by %s: taken back (theirs is chained)\n", s, after);
    }
}

void* VirtualAlloc(void* address, SIZE_T bytes, DWORD type, DWORD protect)
{
    if (!bytes) { SetLastError(ERROR_INVALID_PARAMETER); return nullptr; }
    bytes = (bytes + kPage - 1) & ~(kPage - 1);
    if (address)
    {
        // Committing / re-protecting inside an existing reservation.
        if (!(type & MEM_COMMIT)) return address;
        DWORD old;
        return VirtualProtect(address, bytes, protect, &old) ? address : nullptr;
    }
    if (type & MEM_WRITE_WATCH)
    {
        if (g_base) { SetLastError(ERROR_NOT_SUPPORTED); return nullptr; }   // one watched region: the guest
        void* p = mmap(nullptr, bytes, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (p == MAP_FAILED) { SetLastError(Win32ErrorFromErrno(errno)); return nullptr; }
        const size_t pages = bytes / kPage;
        auto* state = new (std::nothrow) uint8_t[pages];
        if (!state) { munmap(p, bytes); SetLastError(ERROR_NOT_ENOUGH_MEMORY); return nullptr; }
        std::memset(state, PermOf(protect), pages);
        g_state = state;
        g_bytes = bytes;
        g_watch = true;
        g_base = static_cast<uint8_t*>(p);
        InstallHandlers();
        SpinLock lock;
        ApplyLocked(0, pages);
        return p;
    }
    void* p = mmap(nullptr, bytes, (type & MEM_COMMIT) ? NativeOf(protect) : PROT_NONE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) { SetLastError(Win32ErrorFromErrno(errno)); return nullptr; }
    std::lock_guard l(g_allocMutex);
    g_allocs.emplace_back(uintptr_t(p), bytes);
    return p;
}
BOOL VirtualFree(void* address, SIZE_T bytes, DWORD type)
{
    if (type & MEM_DECOMMIT) return madvise(address, bytes, MADV_DONTNEED) == 0;
    std::lock_guard l(g_allocMutex);
    for (auto it = g_allocs.begin(); it != g_allocs.end(); ++it)
        if (it->first == uintptr_t(address)) { munmap(address, it->second); g_allocs.erase(it); return TRUE; }
    SetLastError(ERROR_INVALID_PARAMETER);
    return FALSE;
}
BOOL VirtualProtect(void* address, SIZE_T bytes, DWORD protect, DWORD* old)
{
    if (!bytes) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    const uintptr_t start = uintptr_t(address) & ~(kPage - 1);
    const uintptr_t end = (uintptr_t(address) + bytes + kPage - 1) & ~(kPage - 1);
    if (InGuest(reinterpret_cast<void*>(start), end - start))
    {
        const size_t first = (start - uintptr_t(g_base)) / kPage, last = (end - uintptr_t(g_base)) / kPage;
        SpinLock lock;
        if (old) *old = ProtectOf(g_state[first]);
        const uint8_t perm = PermOf(protect), guard = (protect & PAGE_GUARD) ? kGuard : 0;
        for (size_t p = first; p < last; ++p)
        {
            uint8_t s = g_state[p];
            // Opening a page for writing outside a fault: it may be written without a fault now,
            // so count it as written (as PR #47's backend does).
            if (perm == kWrite && (s & kPermMask) != kWrite) s |= kDirty;
            g_state[p] = uint8_t((s & kDirty) | perm | guard);
        }
        if (!ApplyLocked(first, last)) { SetLastError(Win32ErrorFromErrno(errno)); return FALSE; }
        return TRUE;
    }
    if (old) *old = PAGE_READWRITE;
    if (mprotect(reinterpret_cast<void*>(start), end - start, NativeOf(protect)))
    {
        SetLastError(Win32ErrorFromErrno(errno));
        return FALSE;
    }
    return TRUE;
}
SIZE_T VirtualQuery(const void* address, MEMORY_BASIC_INFORMATION* info, SIZE_T size)
{
    if (!info || size < sizeof(*info)) return 0;
    std::memset(info, 0, sizeof(*info));
    const uintptr_t page = uintptr_t(address) & ~(kPage - 1);
    if (InGuest(address))
    {
        const size_t first = (page - uintptr_t(g_base)) / kPage, pages = g_bytes / kPage;
        SpinLock lock;
        const uint8_t s = g_state[first] & uint8_t(kPermMask | kGuard);
        size_t last = first + 1;
        while (last < pages && (g_state[last] & uint8_t(kPermMask | kGuard)) == s) ++last;
        info->BaseAddress = reinterpret_cast<void*>(page);
        info->AllocationBase = g_base;
        info->AllocationProtect = PAGE_READWRITE;
        info->RegionSize = (last - first) * kPage;
        info->State = MEM_COMMIT;
        info->Protect = ProtectOf(g_state[first]);
        info->Type = MEM_PRIVATE;
        return sizeof(*info);
    }
    {
        std::lock_guard l(g_allocMutex);
        for (const auto& a : g_allocs)
            if (page >= a.first && page < a.first + a.second)
            {
                info->BaseAddress = reinterpret_cast<void*>(page);
                info->AllocationBase = reinterpret_cast<void*>(a.first);
                info->AllocationProtect = PAGE_READWRITE;
                info->RegionSize = a.first + a.second - page;
                info->State = MEM_COMMIT;
                info->Protect = PAGE_READWRITE;
                info->Type = MEM_PRIVATE;
                return sizeof(*info);
            }
    }
    // Anything else (stacks, the executable): report committed read-write memory of unknown
    // type, so callers walking stacks treat it as readable but never as an image.
    info->BaseAddress = reinterpret_cast<void*>(page);
    info->AllocationBase = info->BaseAddress;
    info->RegionSize = kPage;
    info->State = MEM_COMMIT;
    info->Protect = PAGE_READWRITE;
    info->Type = MEM_PRIVATE;
    return sizeof(*info);
}
UINT GetWriteWatch(DWORD flags, void* base, SIZE_T bytes, void** addresses, ULONG_PTR* count, ULONG* granularity)
{
    if (!g_watch || !InGuest(base, bytes) || !count) { SetLastError(ERROR_INVALID_PARAMETER); return 1; }
    const size_t first = (uintptr_t(base) - uintptr_t(g_base)) / kPage;
    const size_t last = (uintptr_t(base) - uintptr_t(g_base) + bytes + kPage - 1) / kPage;
    if (granularity) *granularity = kPage;
    const ULONG_PTR capacity = *count;
    ULONG_PTR n = 0;
    SpinLock lock;
    size_t p = first;
    for (; p < last && n < capacity; ++p)
        if (g_state[p] & kDirty) addresses[n++] = g_base + p * kPage;
    if (flags & WRITE_WATCH_FLAG_RESET) RearmLocked(first, p);   // re-arm what was reported
    if (!g_watch) { SetLastError(ERROR_NOT_SUPPORTED); return 1; }
    *count = n;
    return 0;
}
UINT ResetWriteWatch(void* base, SIZE_T bytes)
{
    if (!g_watch || !InGuest(base, bytes)) { SetLastError(ERROR_INVALID_PARAMETER); return 1; }
    const size_t first = (uintptr_t(base) - uintptr_t(g_base)) / kPage;
    const size_t last = (uintptr_t(base) - uintptr_t(g_base) + bytes + kPage - 1) / kPage;
    SpinLock lock;
    RearmLocked(first, last);
    return g_watch ? 0 : 1;
}
bool Win32TryCall(void (*fn)(void*), void* arg, int (*filter)(EXCEPTION_POINTERS*))
{
    TryFrame frame;
    frame.filter = filter;
    frame.outer = t_try;
    if (sigsetjmp(frame.jump, 1)) return false;    // t_try was already popped by TryRecover
    t_try = &frame;
    fn(arg);
    t_try = frame.outer;
    return true;
}
bool Win32InWatchedGuest(const void* address, SIZE_T bytes) { return g_watch && bytes && InGuest(address, bytes); }
void Win32PrepareHostWrite(void* address, SIZE_T bytes)
{
    if (!g_watch || !bytes || !InGuest(address)) return;
    const size_t first = (uintptr_t(address) - uintptr_t(g_base)) / kPage;
    const size_t last = std::min(g_bytes / kPage, (uintptr_t(address) - uintptr_t(g_base) + bytes + kPage - 1) / kPage);
    SpinLock lock;
    bool change = false;
    for (size_t p = first; p < last; ++p)
        if ((g_state[p] & (kPermMask | kGuard)) == kWrite && !(g_state[p] & kDirty)) { g_state[p] |= kDirty; change = true; }
    if (change && !ApplyLocked(first, last)) WatchFailedLocked();
}
BOOL FlushInstructionCache(HANDLE, const void*, SIZE_T) { return TRUE; }
BOOL ReadProcessMemory(HANDLE, const void* address, void* buffer, SIZE_T bytes, SIZE_T* read)
{
    // Like Windows, fail (instead of faulting) on unreadable memory: process_vm_readv on self.
    iovec local{ buffer, bytes }, remote{ const_cast<void*>(address), bytes };
    const ssize_t n = process_vm_readv(getpid(), &local, 1, &remote, 1, 0);
    if (read) *read = n > 0 ? SIZE_T(n) : 0;
    if (n != ssize_t(bytes)) { SetLastError(ERROR_PARTIAL_COPY); return FALSE; }
    return TRUE;
}

void* AddVectoredExceptionHandler(ULONG first, PVECTORED_EXCEPTION_HANDLER handler)
{
    std::lock_guard l(g_vehMutex);
    InstallHandlers();
    const int n = g_vehCount.load();
    if (n >= 16) return nullptr;
    if (first)
    {
        for (int i = n; i > 0; --i) g_veh[i].store(g_veh[i - 1].load());
        g_veh[0].store(handler);
    }
    else g_veh[n].store(handler);
    g_vehCount.store(n + 1, std::memory_order_release);
    return reinterpret_cast<void*>(handler);
}
ULONG RemoveVectoredExceptionHandler(void* handle)
{
    std::lock_guard l(g_vehMutex);
    const int n = g_vehCount.load();
    for (int i = 0; i < n; ++i)
        if (reinterpret_cast<void*>(g_veh[i].load()) == handle)
        {
            for (int j = i; j + 1 < n; ++j) g_veh[j].store(g_veh[j + 1].load());
            g_veh[n - 1].store(nullptr);
            g_vehCount.store(n - 1, std::memory_order_release);
            return 1;
        }
    return 0;
}
LPTOP_LEVEL_EXCEPTION_FILTER SetUnhandledExceptionFilter(LPTOP_LEVEL_EXCEPTION_FILTER filter)
{
    InstallHandlers();
    return g_filter.exchange(filter);
}
// Another thread's registers are not available here (no suspension); diagnostics that need them
// just get nothing.
BOOL GetThreadContext(HANDLE, CONTEXT*) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
BOOL SetThreadContext(HANDLE, const CONTEXT*) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
void RtlCaptureContext(CONTEXT* context)
{
    ucontext_t u;
    getcontext(&u);
    ToContext(&u, context);
}
PRUNTIME_FUNCTION RtlLookupFunctionEntry(DWORD64, DWORD64* imageBase, void*) { if (imageBase) *imageBase = 0; return nullptr; }
void* RtlVirtualUnwind(DWORD, DWORD64, DWORD64, PRUNTIME_FUNCTION, CONTEXT*, void**, DWORD64*, void*) { return nullptr; }
USHORT RtlCaptureStackBackTrace(ULONG skip, ULONG count, void** frames, ULONG* hash)
{
    void* all[128];
    const int n = backtrace(all, 128);
    USHORT out = 0;
    for (int i = int(skip) + 1; i < n && out < count; ++i) frames[out++] = all[i];
    if (hash) *hash = 0;
    return out;
}
