#pragma once
// Places in the game's memory, for the added fighters' cameras (added_fighters_scenes.cpp, added_fighters_giant.cpp).
#include "added_fighters.h"
#include "kernel_shared.h"
#include <cmath>
#include <cstring>

namespace added_fighters {
inline float GetF(uint8_t* base, uint32_t at) { const uint32_t v = GRead32(base, at); float f; std::memcpy(&f, &v, 4); return f; }
inline void PutF(uint8_t* base, uint32_t at, float f) { uint32_t v; std::memcpy(&v, &f, 4); GWrite32(base, at, v); }

struct V
{
    float x, y, z;
    V operator+(const V& o) const { return { x + o.x, y + o.y, z + o.z }; }
    V operator-(const V& o) const { return { x - o.x, y - o.y, z - o.z }; }
    V operator*(float k) const { return { x * k, y * k, z * k }; }
    float Dot(const V& o) const { return x * o.x + y * o.y + z * o.z; }
    float Size() const { return std::sqrt(Dot(*this)); }
    bool Finite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }
};
inline V Get(uint8_t* base, uint32_t at) { return { GetF(base, at), GetF(base, at + 4), GetF(base, at + 8) }; }
inline void Put(uint8_t* base, uint32_t at, const V& v) { PutF(base, at, v.x); PutF(base, at + 4, v.y); PutF(base, at + 8, v.z); }
// A camera's shot turned until `head` is at most .2 radians from its middle and inside the middle of the picture.
void Keep(const V& eye, V& target, const V& head, float fov, float up);
}
