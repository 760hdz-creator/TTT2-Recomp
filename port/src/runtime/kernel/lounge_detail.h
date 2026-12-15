// Fine surface detail for the fighter avatars: three small tiling patterns made here from arithmetic alone (no file,
// nothing from the game), one per kind of surface. A fighter's own textures stop at about 2 mm a texel; these add
// what is finer than that (pores, weave, grain) when the camera is close, and their mip levels fade them out with
// distance. A texel is RGBA: red and green the pattern's slope (a tangent-space normal's x and y, 128 = flat),
// blue how much lighter or darker the colour is (128 = unchanged), alpha how much rougher or smoother (128 = unchanged).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace lounge_detail {
enum Kind { Skin, Cloth, Hard, Kinds };            // Hard: leather, metal, plastic
constexpr int Size = 256;                          // texels a side; one repeat covers TileMetres of surface
constexpr float TileMetres = 0.1f;

inline uint32_t Hash(uint32_t x, uint32_t y, uint32_t seed) {
    uint32_t h = x * 0x9E3779B1u ^ (y + 0x7F4A7C15u) * 0x85EBCA77u ^ seed * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}
inline float Unit(uint32_t x, uint32_t y, uint32_t seed) { return float(Hash(x, y, seed) & 0xFFFFu) / 65535.0f; }

// The two nearest of a jittered grid of points that repeats every `cells`: their distances, in cells.
inline void Nearest(float x, float y, int cells, uint32_t seed, float& first, float& second) {
    const int cx = int(std::floor(x)), cy = int(std::floor(y));
    first = second = 9;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            const uint32_t gx = uint32_t(((cx + i) % cells + cells) % cells), gy = uint32_t(((cy + j) % cells + cells) % cells);
            const float px = float(cx + i) + Unit(gx, gy, seed), py = float(cy + j) + Unit(gx, gy, seed + 1);
            const float d = std::sqrt((px - x) * (px - x) + (py - y) * (py - y));
            if (d < first) { second = first; first = d; } else if (d < second) second = d;
        }
}
// Smooth noise that repeats every `cells`.
inline float Smooth(float x, float y, int cells, uint32_t seed) {
    const int cx = int(std::floor(x)), cy = int(std::floor(y));
    float fx = x - float(cx), fy = y - float(cy);
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    const auto at = [&](int i, int j) { return Unit(uint32_t(((cx + i) % cells + cells) % cells), uint32_t(((cy + j) % cells + cells) % cells), seed); };
    return (at(0, 0) * (1 - fx) + at(1, 0) * fx) * (1 - fy) + (at(0, 1) * (1 - fx) + at(1, 1) * fx) * fy;
}

// The pattern's height, 0..1, at a point of the unit square; it repeats exactly at the edges.
inline float Height(Kind kind, float u, float v) {
    constexpr float Pi = 3.14159265f;
    if (kind == Cloth) {                           // a plain weave: 48 threads each way, over and under in turn
        const float x = u * 48, y = v * 48;
        const int ix = int(std::floor(x)), iy = int(std::floor(y));
        const float fx = x - float(ix), fy = y - float(iy);
        const bool over = ((ix + iy) & 1) != 0;
        const float across = std::sin(Pi * fy) * (over ? 1.0f : 0.4f) * (0.85f + 0.15f * Unit(7, uint32_t(iy % 48), 11));
        const float along = std::sin(Pi * fx) * (over ? 0.4f : 1.0f) * (0.85f + 0.15f * Unit(uint32_t(ix % 48), 9, 12));
        return (std::max)(across, along) * (0.9f + 0.1f * Smooth(u * 64, v * 64, 64, 13));
    }
    if (kind == Skin) {                            // fine creases between small cells, a pore in some
        float a, b, c, d;
        Nearest(u * 40, v * 40, 40, 21, a, b);
        Nearest(u * 16, v * 16, 16, 23, c, d);
        const float crease = std::clamp((b - a) * 4.0f, 0.0f, 1.0f), fold = std::clamp((d - c) * 3.0f, 0.0f, 1.0f);
        const float pore = std::clamp(a * 6.0f, 0.0f, 1.0f);
        return 0.55f * crease + 0.25f * fold + 0.2f * pore;
    }
    float a, b;                                    // grain: rounded pebbles with fine roughness on them
    Nearest(u * 24, v * 24, 24, 31, a, b);
    const float pebble = std::sqrt(std::clamp(b - a, 0.0f, 1.0f));
    return 0.8f * pebble + 0.2f * Smooth(u * 96, v * 96, 96, 33);
}

// One kind's picture: Size * Size RGBA texels, rows from the top.
inline std::vector<uint8_t> Picture(Kind kind) {
    std::vector<float> h(size_t(Size) * Size);
    double mean = 0;
    for (int y = 0; y < Size; ++y)
        for (int x = 0; x < Size; ++x) mean += h[size_t(y) * Size + x] = Height(kind, (float(x) + .5f) / Size, (float(y) + .5f) / Size);
    mean /= double(h.size());
    const float steep = kind == Cloth ? 3.0f : kind == Skin ? 2.2f : 2.6f;
    const auto at = [&](int x, int y) { return h[size_t((y + Size) % Size) * Size + size_t((x + Size) % Size)]; };
    const auto byte = [](float value) { return uint8_t(std::clamp(value * 255.0f + .5f, 0.0f, 255.0f)); };
    std::vector<uint8_t> out(h.size() * 4);
    for (int y = 0; y < Size; ++y)
        for (int x = 0; x < Size; ++x) {
            const float dx = (at(x + 1, y) - at(x - 1, y)) * steep, dy = (at(x, y + 1) - at(x, y - 1)) * steep;
            const float length = std::sqrt(dx * dx + dy * dy + 1);
            const float lift = at(x, y) - float(mean);
            uint8_t* p = &out[(size_t(y) * Size + size_t(x)) * 4];
            p[0] = byte(.5f - .5f * dx / length); p[1] = byte(.5f - .5f * dy / length);
            p[2] = byte(.5f + .5f * lift); p[3] = byte(.5f - .5f * lift);       // hollows: darker and rougher
        }
    return out;
}
}  // namespace lounge_detail
