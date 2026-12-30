#pragma once
// How a fighter who warps is drawn (added_fighters_warp.cpp), told to the renderer in the colour the game draws the fighter with:
// the low 12 bits of its red, green and blue floats (under a thousandth of them) hold a signature of 4 bits and 8 bits each of
// how much of the fighter is there, how much of the warp's light is on and how much its edges light up.
#include <atomic>
#include <cstdint>

namespace fighter_look {
struct Look { uint8_t there = 255, glow = 0, rim = 0; bool appearing = false; };
inline std::atomic<bool> g_active{ false };                 // some fighter is drawn so (the renderer looks for it only then)

inline void Mark(uint32_t (&rgb)[3], const Look& l)
{
    rgb[0] = (rgb[0] & ~0xFFFu) | (l.appearing ? 0xB00u : 0xA00u) | l.there;
    rgb[1] = (rgb[1] & ~0xFFFu) | 0x500u | l.glow;
    rgb[2] = (rgb[2] & ~0xFFFu) | 0xC00u | l.rim;
}
inline bool Marked(const uint32_t* rgb, Look& l)
{
    if ((rgb[0] & 0xE00) != 0xA00 || (rgb[1] & 0xF00) != 0x500 || (rgb[2] & 0xF00) != 0xC00) return false;
    for (int i = 0; i < 3; ++i) if ((rgb[i] >> 23) < 123 || (rgb[i] >> 23) > 131) return false;    // 1/16 to 16, positive
    l = { uint8_t(rgb[0]), uint8_t(rgb[1]), uint8_t(rgb[2]), (rgb[0] & 0x100) != 0 };
    return true;
}
inline bool Hidden(const Look& l) { return !l.there && !l.rim; }
}
