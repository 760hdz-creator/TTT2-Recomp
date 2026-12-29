// Wine and Proton. They answer for "Segoe UI" with whatever they have (Proton: Times New Roman), so asking for the
// font by name says nothing: under Wine the text asks for Arial, which they do have.
#pragma once
#include <windows.h>

namespace ui {
inline bool OnWine() {
    static const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    return wine;
}
inline const wchar_t* TextFont() { return OnWine() ? L"Arial" : L"Segoe UI"; }
}
