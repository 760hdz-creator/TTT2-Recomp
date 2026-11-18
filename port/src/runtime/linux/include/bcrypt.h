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
// BCryptHash with the pseudo-handle of SHA-1 (the installer's checks), on OpenSSL.
#include <openssl/sha.h>
#define BCRYPT_SHA1_ALG_HANDLE (reinterpret_cast<void*>(uintptr_t(0x00000031)))
inline NTSTATUS BCryptHash(void* algorithm, PUCHAR, ULONG, PUCHAR input, ULONG inputBytes, PUCHAR output, ULONG outputBytes)
{
    if (algorithm != BCRYPT_SHA1_ALG_HANDLE || outputBytes < SHA_DIGEST_LENGTH) return NTSTATUS(0xC000000D);   // INVALID_PARAMETER
    SHA1(input, inputBytes, output);
    return 0;
}
