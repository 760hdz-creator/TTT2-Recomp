// Linux: <windows.h> is DXVK Native's Windows ABI header (types, COM, HRESULT) plus the Win32
// subset the runtime calls, implemented on POSIX/SDL3 in ../win32_compat.cpp.
#pragma once
#include_next <windows.h>
#include "../win32_compat.h"
