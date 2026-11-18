// Linux ttt2_setup: what win32_compat.cpp takes from the game's other compatibility files
// (win32_gdi.cpp, which needs SDL), for a setup program that has no window.
#include <windows.h>

namespace {
struct Image { IMAGE_DOS_HEADER dos; IMAGE_NT_HEADERS nt; };
}
void* Win32ImageHeader()
{
    static Image image = [] {
        Image i{};
        i.dos.e_magic = 0x5A4D;
        i.dos.e_lfanew = LONG(offsetof(Image, nt));
        i.nt.Signature = 0x4550;
        return i;
    }();
    return &image;
}
