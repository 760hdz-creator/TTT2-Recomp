// Linux: FindResource / LoadResource over the RCDATA compiled in by cmake/Linux.cmake.
#include <windows.h>

struct Win32RcEntry { int id; const unsigned char* data; size_t size; };
extern const Win32RcEntry kWin32Resources[];

namespace {
const Win32RcEntry* Lookup(uintptr_t id)
{
    for (const Win32RcEntry* e = kWin32Resources; e->data; ++e)
        if (uintptr_t(e->id) == id) return e;
    return nullptr;
}
}

// Only integer ids (MAKEINTRESOURCE) of RCDATA are compiled in.
HRSRC FindResourceA(HMODULE, const char* name, const char*)
{
    const uintptr_t id = reinterpret_cast<uintptr_t>(name);
    const Win32RcEntry* e = id < 0x10000 ? Lookup(id) : nullptr;
    if (!e) SetLastError(1814);   // ERROR_RESOURCE_NAME_NOT_FOUND
    return const_cast<Win32RcEntry*>(e);
}
HRSRC FindResourceW(HMODULE m, const wchar_t* name, const wchar_t*)
{
    return FindResourceA(m, reinterpret_cast<const char*>(name), nullptr);
}
HGLOBAL LoadResource(HMODULE, HRSRC r) { return r; }
void* LockResource(HGLOBAL r) { return r ? const_cast<unsigned char*>(static_cast<const Win32RcEntry*>(r)->data) : nullptr; }
DWORD SizeofResource(HMODULE, HRSRC r) { return r ? DWORD(static_cast<const Win32RcEntry*>(r)->size) : 0; }
