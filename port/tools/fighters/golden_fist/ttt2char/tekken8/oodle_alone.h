/*
 * What oodle.c and oodle_helper.c use of a C library, for a Linux x86-64 program without one: the helper is built by
 * Clang and LLD on computers with another processor (ttt2char/native.py, launcher/builder), which have no x86-64
 * C library to build it with. One thread; nothing is given back (the program opens one game program and ends).
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
#define MAP_PRIVATE 2
#define MAP_ANONYMOUS 0x20
#define MAP_FAILED ((void *)-1)
#define O_RDONLY 0
#define O_CLOEXEC 02000000
#define ARCH_SET_GS 0x1001
#define ARCH_GET_GS 0x1004

#define SYS_read 0
#define SYS_write 1
#define SYS_open 2
#define SYS_close 3
#define SYS_fstat 5
#define SYS_mmap 9
#define SYS_mprotect 10
#define SYS_munmap 11
#define SYS_rt_sigaction 13
#define SYS_rt_sigreturn 15
#define SYS_arch_prctl 158
#define SYS_exit_group 231

typedef intptr_t ssize_t;
typedef volatile int sig_atomic_t;

/* ------------------------------------------------------------------------------------------- the kernel */
static long kernel(long number, long a, long b, long c, long d, long e, long f) {
    long result;
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
                     : "rcx", "r11", "memory");
    return result;
}
#define syscall(number, a, b) kernel(number, (long)(a), (long)(b), 0, 0, 0, 0)

static int failed(long result) { return result < 0 && result > -4096; }
static int plain(long result) { return failed(result) ? -1 : (int)result; }

static void *mmap(void *at, size_t size, int prot, int flags, int fd, long offset) {
    const long got = kernel(SYS_mmap, (long)at, (long)size, prot, flags, fd, offset);
    return failed(got) ? MAP_FAILED : (void *)got;
}
static int munmap(void *at, size_t size) { return plain(kernel(SYS_munmap, (long)at, (long)size, 0, 0, 0, 0)); }
static int mprotect(void *at, size_t size, int prot) {
    return plain(kernel(SYS_mprotect, (long)at, (long)size, prot, 0, 0, 0));
}
static int open(const char *name, int flags) { return plain(kernel(SYS_open, (long)name, flags, 0, 0, 0, 0)); }
static int close(int fd) { return plain(kernel(SYS_close, fd, 0, 0, 0, 0, 0)); }
static ssize_t read(int fd, void *to, size_t n) { return kernel(SYS_read, fd, (long)to, (long)n, 0, 0, 0); }
static ssize_t write(int fd, const void *from, size_t n) { return kernel(SYS_write, fd, (long)from, (long)n, 0, 0, 0); }

struct stat { uint64_t before[6]; int64_t st_size; uint64_t after[11]; };
_Static_assert(sizeof(struct stat) == 144, "the kernel's struct stat");
static int fstat(int fd, struct stat *st) { return plain(kernel(SYS_fstat, fd, (long)st, 0, 0, 0, 0)); }

/* ------------------------------------------------------------------------------------------- memory and text */
/* (not static: the compiler calls these four by itself too) */
void *memcpy(void *to, const void *from, size_t n) {
    void *at = to;
    __asm__ volatile("rep movsb" : "+D"(at), "+S"(from), "+c"(n) : : "memory");
    return to;
}
void *memmove(void *to, const void *from, size_t n) {
    if ((uintptr_t)to - (uintptr_t)from >= n) return memcpy(to, from, n);
    while (n >= 8) {
        uint64_t v;
        n -= 8;
        __builtin_memcpy(&v, (const char *)from + n, 8);
        __builtin_memcpy((char *)to + n, &v, 8);
    }
    while (n--) ((volatile char *)to)[n] = ((const char *)from)[n];
    return to;
}
void *memset(void *to, int value, size_t n) {
    void *at = to;
    __asm__ volatile("rep stosb" : "+D"(at), "+c"(n) : "a"(value) : "memory");
    return to;
}
int memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *x = a, *y = b;
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}
static const void *memchr(const void *in, int value, size_t n) {
    const uint8_t *at = in;
    for (size_t i = 0; i < n; i++)
        if (at[i] == (uint8_t)value) return at + i;
    return NULL;
}
static const void *memmem(const void *in, size_t n, const void *what, size_t size) {
    const uint8_t *at = in;
    for (size_t i = 0; size <= n && i <= n - size; i++)
        if (at[i] == *(const uint8_t *)what && !memcmp(at + i, what, size)) return at + i;
    return NULL;
}
static size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) n++;
    return n;
}
static int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return (uint8_t)*a - (uint8_t)*b;
}

static void *calloc(size_t count, size_t size) { /* (from the kernel, so zeros) */
    static uint8_t *room;
    static size_t left;
    uint8_t *at;
    size = (count * size + 15) & ~(size_t)15;
    if (size > left) {
        const size_t n = size > (1u << 20) ? size : (1u << 20);
        if ((at = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0)) == MAP_FAILED) return NULL;
        room = at;
        left = n;
    }
    at = room;
    room += size;
    left -= size;
    return at;
}
static void free(void *at) { (void)at; }
static char *strdup(const char *s) {
    const size_t n = strlen(s) + 1;
    char *copy = calloc(n, 1);
    return copy ? memcpy(copy, s, n) : NULL;
}

/* %s %d %u %x %p %%, with # and the sizes z, l and ll: what oodle.c's messages have */
static int vsnprintf(char *to, size_t size, const char *format, va_list ap) {
    size_t n = 0;
#define PUT(c) (n + 1 < size ? (void)(to[n++] = (c)) : (void)0)
    for (const char *f = format; *f; f++) {
        char digits[24];
        const char *text = digits;
        int length = 0, prefix = 0, longer = 0, negative = 0;
        uint64_t v = 0;
        if (*f != '%') {
            PUT(*f);
            continue;
        }
        for (f++; *f == '#' || *f == 'z' || *f == 'l'; f++)
            if (*f == '#') prefix = 1;
            else longer = 1;
        if (*f == '%') {
            PUT('%');
            continue;
        }
        if (*f == 's') {
            text = va_arg(ap, const char *);
            if (!text) text = "(null)";
            length = (int)strlen(text);
        } else {
            const unsigned base = *f == 'x' || *f == 'p' ? 16 : 10;
            char *at = digits + sizeof digits;
            if (*f == 'p') v = (uint64_t)(uintptr_t)va_arg(ap, void *), prefix = 1;
            else if (longer) v = va_arg(ap, uint64_t);
            else if (*f == 'd') v = (uint64_t)(int64_t)va_arg(ap, int);
            else v = va_arg(ap, unsigned);
            if (*f == 'd' && (int64_t)v < 0) negative = 1, v = 0 - v;
            if (base == 10) prefix = 0;
            do *--at = "0123456789abcdef"[v % base];
            while (v /= base);
            text = at;
            length = (int)(digits + sizeof digits - at);
        }
        if (negative) PUT('-');
        if (prefix) {
            PUT('0');
            PUT('x');
        }
        for (int i = 0; i < length; i++) PUT(text[i]);
    }
#undef PUT
    if (size) to[n] = 0;
    return (int)n;
}
static int snprintf(char *to, size_t size, const char *format, ...) {
    va_list ap;
    va_start(ap, format);
    const int n = vsnprintf(to, size, format, ap);
    va_end(ap);
    return n;
}

/* ------------------------------------------------------------------------------------------- one thread */
typedef int pthread_mutex_t, pthread_t, pthread_attr_t;
#define PTHREAD_MUTEX_INITIALIZER 0
static void pthread_mutex_lock(pthread_mutex_t *m) { (void)m; }
static void pthread_mutex_unlock(pthread_mutex_t *m) { (void)m; }
static pthread_t pthread_self(void) { return 1; }
static int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
/* (stack_bounds then takes the stack around its caller, which the first thread's grows into) */
static int pthread_getattr_np(pthread_t t, pthread_attr_t *a) { (void)t; (void)a; return -1; }
static int pthread_attr_getstack(pthread_attr_t *a, void **at, size_t *n) { (void)a; (void)at; (void)n; return -1; }
static void pthread_attr_destroy(pthread_attr_t *a) { (void)a; }

/* ------------------------------------------------------------------------------------------- signals */
#define SIGILL 4
#define SIGTRAP 5
#define SIGBUS 7
#define SIGFPE 8
#define SIGSEGV 11
#define SA_SIGINFO 4u
#define SA_ONSTACK 0x08000000u
#define SA_RESTORER 0x04000000u
#define SA_NODEFER 0x40000000u
#define REG_RIP 16

typedef struct { int number, error, code, pad; void *si_addr; uint8_t rest[104]; } siginfo_t;
typedef struct { uint64_t flags; void *link; uint64_t stack[3]; struct { int64_t gregs[23]; } uc_mcontext; } ucontext_t;
/* the kernel's own form */
struct sigaction {
    void (*sa_sigaction)(int, siginfo_t *, void *);
    uint64_t sa_flags;
    void (*restorer)(void);
    uint64_t sa_mask;
};
static void sigemptyset(uint64_t *mask) { *mask = 0; }

__attribute__((naked, used)) static void signal_return(void) { __asm__("mov $15, %eax\n syscall"); } /* rt_sigreturn */

/* (SA_NODEFER: siglongjmp has no mask to put back then) */
static int sigaction(int number, const struct sigaction *action, struct sigaction *old) {
    struct sigaction mine = *action;
    if (mine.sa_sigaction && !mine.restorer) {
        mine.sa_flags |= SA_RESTORER | SA_NODEFER;
        mine.restorer = signal_return;
    }
    return plain(kernel(SYS_rt_sigaction, number, (long)&mine, (long)old, 8, 0, 0));
}

typedef uint64_t sigjmp_buf[8]; /* rbx rbp r12 r13 r14 r15 rsp rip */
__attribute__((naked, noinline, returns_twice)) static int jump_here(sigjmp_buf b) {
    __asm__("mov %rbx, (%rdi)\n mov %rbp, 8(%rdi)\n mov %r12, 16(%rdi)\n mov %r13, 24(%rdi)\n mov %r14, 32(%rdi)\n"
            "mov %r15, 40(%rdi)\n lea 8(%rsp), %rdx\n mov %rdx, 48(%rdi)\n mov (%rsp), %rdx\n mov %rdx, 56(%rdi)\n"
            "xor %eax, %eax\n ret");
}
__attribute__((naked, noinline, noreturn)) static void siglongjmp(sigjmp_buf b, int value) {
    __asm__("mov (%rdi), %rbx\n mov 8(%rdi), %rbp\n mov 16(%rdi), %r12\n mov 24(%rdi), %r13\n mov 32(%rdi), %r14\n"
            "mov 40(%rdi), %r15\n mov 48(%rdi), %rsp\n mov %esi, %eax\n cld\n jmp *56(%rdi)");
}
#define sigsetjmp(b, mask) jump_here(b)

/* ------------------------------------------------------------------------------------------- the start */
int main(int argc, char **argv);
__attribute__((noreturn, used)) static void start(long *stack) {
    const int code = main((int)stack[0], (char **)(stack + 1));
    for (;;) kernel(SYS_exit_group, code, 0, 0, 0, 0, 0);
}
__attribute__((naked, noreturn)) void _start(void) {
    __asm__("xor %ebp, %ebp\n mov %rsp, %rdi\n and $-16, %rsp\n call start\n hlt");
}
