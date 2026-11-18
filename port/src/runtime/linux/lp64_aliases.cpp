// Linux (LP64): some files declare a function with `unsigned long` where its definition says DWORD
// (the same type on Windows, 32 vs 64 bits here). These forward the long spelling.
#include <windows.h>
#include <cstdint>

bool WaitGpuProgress(uint32_t seen, DWORD ms);                  // kernel_video.cpp
bool WaitGpuProgress(uint32_t seen, unsigned long ms) { return WaitGpuProgress(seen, DWORD(ms)); }   // frame_overlap.cpp, guest_monitor.cpp
