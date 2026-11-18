// Linux: BCryptGenRandom on getrandom(2).
#pragma once
#include <windows.h>
#include <sys/random.h>
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 0x00000002
inline NTSTATUS BCryptGenRandom(void*, PUCHAR buffer, ULONG bytes, ULONG)
{
    for (ULONG done = 0; done < bytes;)
    {
        const ssize_t n = getrandom(buffer + done, bytes - done, 0);
        if (n < 0) { if (errno == EINTR) continue; return NTSTATUS(0xC0000001); }
        done += ULONG(n);
    }
    return 0;
}
