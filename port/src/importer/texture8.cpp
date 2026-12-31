#include "texture8.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace importer {
namespace {

struct Colour { uint8_t c[4]; };

// ---- BC1 to BC5 ----

void ColourBlock(const uint8_t* p, Colour (&out)[16], bool alwaysFour)
{
    const uint32_t a = p[0] | p[1] << 8, b = p[2] | p[3] << 8;
    Colour e[4];
    auto wide = [](uint32_t v) {
        const uint32_t r = v >> 11, g = v >> 5 & 63, l = v & 31;
        return Colour{ { uint8_t(r << 3 | r >> 2), uint8_t(g << 2 | g >> 4), uint8_t(l << 3 | l >> 2), 255 } };
    };
    e[0] = wide(a);
    e[1] = wide(b);
    const bool four = alwaysFour || a > b;
    for (int k = 0; k < 3; ++k)
    {
        e[2].c[k] = uint8_t(four ? (2 * e[0].c[k] + e[1].c[k]) / 3 : (e[0].c[k] + e[1].c[k]) / 2);
        e[3].c[k] = uint8_t(four ? (e[0].c[k] + 2 * e[1].c[k]) / 3 : 0);
    }
    e[2].c[3] = 255;
    e[3].c[3] = four ? 255 : 0;
    for (int i = 0; i < 16; ++i) out[i] = e[p[4 + i / 4] >> 2 * (i % 4) & 3];
}

void ValueBlock(const uint8_t* p, Colour (&out)[16], int channel)
{
    uint32_t e[8] = { p[0], p[1] };
    if (e[0] > e[1])
        for (uint32_t i = 1; i < 7; ++i) e[i + 1] = ((7 - i) * e[0] + i * e[1]) / 7;
    else
    {
        for (uint32_t i = 1; i < 5; ++i) e[i + 1] = ((5 - i) * e[0] + i * e[1]) / 5;
        e[6] = 0;
        e[7] = 255;
    }
    uint64_t bits = 0;
    std::memcpy(&bits, p + 2, 6);
    for (int i = 0; i < 16; ++i) out[i].c[channel] = uint8_t(e[bits >> 3 * i & 7]);
}

// ---- BC7 ----

struct Mode { uint8_t subsets, partitionBits, rotationBits, selectorBits, colourBits, alphaBits, endpointP, sharedP, indexBits, secondBits; };
constexpr Mode kModes[8] = {
    { 3, 4, 0, 0, 4, 0, 1, 0, 3, 0 }, { 2, 6, 0, 0, 6, 0, 0, 1, 3, 0 }, { 3, 6, 0, 0, 5, 0, 0, 0, 2, 0 }, { 2, 6, 0, 0, 7, 0, 1, 0, 2, 0 },
    { 1, 0, 2, 1, 5, 6, 0, 0, 2, 3 }, { 1, 0, 2, 0, 7, 8, 0, 0, 2, 2 }, { 1, 0, 0, 0, 7, 7, 1, 0, 4, 0 }, { 2, 6, 0, 0, 5, 5, 1, 0, 2, 0 },
};
constexpr uint8_t kWeights2[4] = { 0, 21, 43, 64 }, kWeights3[8] = { 0, 9, 18, 27, 37, 46, 55, 64 };
constexpr uint8_t kWeights4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
// One bit (two subsets) or two bits (three) for each pixel, the first pixel lowest.
constexpr uint16_t kTwo[64] = {
    0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80, 0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8, 0xFF00, 0xFFF0, 0xF000,
    0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310, 0x3100, 0x8CCE, 0x088C, 0x3110, 0x6666, 0x366C, 0x17E8, 0x0FF0, 0x718E, 0x399C,
    0xAAAA, 0xF0F0, 0x5A5A, 0x33CC, 0x3C3C, 0x55AA, 0x9696, 0xA55A, 0x73CE, 0x13C8, 0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660,
    0x0272, 0x04E4, 0x4E40, 0x2720, 0xC936, 0x936C, 0x39C6, 0x639C, 0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22,
};
constexpr uint32_t kThree[64] = {
    0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000, 0xA0A05050, 0x5555A0A0, 0x5A5A5050, 0xAA550000, 0xAA555500, 0xAAAA5500,
    0x90909090, 0x94949494, 0xA4A4A4A4, 0xA9A59450, 0x2A0A4250, 0xA5945040, 0x0A425054, 0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040,
    0xA4A45000, 0x1A1A0500, 0x0050A4A4, 0xAAA59090, 0x14696914, 0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200, 0xA9A58000,
    0x5090A0A8, 0xA8A09050, 0x24242424, 0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50, 0x500AA550, 0xAAAA4444, 0x66660000, 0xA5A0A5A0,
    0x50A050A0, 0x69286928, 0x44AAAA44, 0x66666600, 0xAA444444, 0x54A854A8, 0x95809580, 0x96969600, 0xA85454A8, 0x80959580, 0xAA141414,
    0x96960000, 0xAAAA1414, 0xA05050A0, 0xA0A5A5A0, 0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44, 0x2A4A5254,
};
// The pixels whose index is a bit shorter, besides pixel 0.
constexpr uint8_t kAnchorTwo[64] = {
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
    15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15,
};
constexpr uint8_t kAnchorThree[2][64] = {
    { 3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15,
      8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3 },
    { 15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8,
      15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8 },
};

void Bc7Block(const uint8_t* p, Colour (&out)[16])
{
    std::memset(out, 0, sizeof out);
    if (!p[0]) return;                                  // (a mode that does not exist: black, as the hardware gives)
    const int m = std::countr_zero(p[0]);
    const Mode& k = kModes[m];
    uint32_t at = uint32_t(m) + 1;
    auto get = [&](uint32_t n) {
        uint32_t v = 0;
        for (uint32_t i = 0; i < n; ++i, ++at) v |= uint32_t(p[at / 8] >> at % 8 & 1) << i;
        return v;
    };
    const uint32_t partition = get(k.partitionBits), rotation = get(k.rotationBits), selector = get(k.selectorBits);
    uint32_t e[6][4];
    const uint32_t ends = k.subsets * 2u;
    for (int c = 0; c < 4; ++c)
        for (uint32_t i = 0; i < ends; ++i) e[i][c] = c < 3 ? get(k.colourBits) : k.alphaBits ? get(k.alphaBits) : 255;
    uint32_t low[6] = {};
    const bool hasLow = k.endpointP || k.sharedP;
    if (k.endpointP) for (uint32_t i = 0; i < ends; ++i) low[i] = get(1);
    if (k.sharedP) for (uint32_t i = 0; i < ends; i += 2) low[i] = low[i + 1] = get(1);
    for (uint32_t i = 0; i < ends; ++i)
        for (int c = 0; c < (k.alphaBits ? 4 : 3); ++c)
        {
            uint32_t bits = c < 3 ? k.colourBits : k.alphaBits;
            if (hasLow) { e[i][c] = e[i][c] << 1 | low[i]; ++bits; }
            e[i][c] <<= 8 - bits;
            e[i][c] |= e[i][c] >> bits;
        }
    uint32_t subset[16], first[16], second[16] = {};
    for (int i = 0; i < 16; ++i)
        subset[i] = k.subsets == 1 ? 0 : k.subsets == 2 ? kTwo[partition] >> i & 1 : kThree[partition] >> 2 * i & 3;
    for (int i = 0; i < 16; ++i)
    {
        const bool anchor = i == 0 || (k.subsets == 2 && i == kAnchorTwo[partition])
            || (k.subsets == 3 && (i == kAnchorThree[0][partition] || i == kAnchorThree[1][partition]));
        first[i] = get(k.indexBits - (anchor ? 1u : 0u));
    }
    if (k.secondBits) for (int i = 0; i < 16; ++i) second[i] = get(k.secondBits - (i ? 0u : 1u));
    auto weight = [](uint32_t bits, uint32_t i) { return uint32_t(bits == 2 ? kWeights2[i] : bits == 3 ? kWeights3[i] : kWeights4[i]); };
    for (int i = 0; i < 16; ++i)
    {
        const uint32_t a = weight(k.indexBits, first[i]), b = k.secondBits ? weight(k.secondBits, second[i]) : a;
        const uint32_t colour = selector ? b : a, alpha = selector ? a : b;
        const uint32_t *x = e[subset[i] * 2], *y = e[subset[i] * 2 + 1];
        for (int c = 0; c < 4; ++c)
        {
            const uint32_t w = c < 3 ? colour : alpha;
            out[i].c[c] = uint8_t(((64 - w) * x[c] + w * y[c] + 32) >> 6);
        }
        if (rotation) std::swap(out[i].c[3], out[i].c[rotation - 1]);
    }
}

// Bytes of a 4 x 4 block, 0 = not in blocks.
uint32_t BlockBytes(const std::string& f) { return f == "PF_DXT1" ? 8 : f == "PF_DXT5" || f == "PF_BC5" || f == "PF_BC7" ? 16 : 0; }

uint64_t MipBytes(const std::string& f, uint32_t w, uint32_t h)
{
    if (const uint32_t n = BlockBytes(f)) return uint64_t((w + 3) / 4) * ((h + 3) / 4) * n;
    if (f == "PF_B8G8R8A8") return uint64_t(w) * h * 4;
    if (f == "PF_G8") return uint64_t(w) * h;
    throw std::runtime_error("an unknown texture format: " + f);
}

}

Picture DecodePixels(const std::string& format, uint32_t width, uint32_t height, std::span<const uint8_t> data)
{
    if (!width || !height || width > 16384 || height > 16384) throw std::runtime_error("a bad texture size");
    if (data.size() < MipBytes(format, width, height)) throw std::runtime_error("a texture that ends too early");
    Picture p{ width, height, std::vector<uint8_t>(size_t(width) * height * 4) };
    const uint32_t bytes = BlockBytes(format);
    if (!bytes)
    {
        const bool grey = format == "PF_G8";
        for (size_t i = 0; i < size_t(width) * height; ++i)
        {
            uint8_t* o = &p.rgba[i * 4];
            if (grey) { o[0] = o[1] = o[2] = data[i]; o[3] = 255; }
            else { const uint8_t* s = &data[i * 4]; o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = s[3]; }
        }
        return p;
    }
    const uint8_t* s = data.data();
    for (uint32_t y = 0; y < height; y += 4)
        for (uint32_t x = 0; x < width; x += 4, s += bytes)
        {
            Colour b[16];
            if (format == "PF_BC7") Bc7Block(s, b);
            else if (format == "PF_DXT1") ColourBlock(s, b, false);
            else if (format == "PF_DXT5") { ColourBlock(s + 8, b, true); ValueBlock(s, b, 3); }
            else
            {
                ValueBlock(s, b, 0);
                ValueBlock(s + 8, b, 1);
                for (Colour& c : b)
                {
                    const float r = c.c[0] / 127.5f - 1, g = c.c[1] / 127.5f - 1;
                    c.c[2] = uint8_t(std::lround((std::sqrt(std::max(0.f, 1 - r * r - g * g)) + 1) * 127.5f));
                    c.c[3] = 255;
                }
            }
            for (uint32_t k = 0; k < 16; ++k)
                if (x + k % 4 < width && y + k / 4 < height)
                    std::memcpy(&p.rgba[(size_t(y + k / 4) * width + x + k % 4) * 4], b[k].c, 4);
        }
    return p;
}

Picture ReadTexture8(std::span<const uint8_t> asset, std::span<const uint8_t> bulk, uint32_t largest)
{
    auto u32 = [&asset](size_t at) {
        if (at > asset.size() || asset.size() - at < 4) throw std::runtime_error("a texture that ends too early");
        uint32_t v;
        std::memcpy(&v, asset.data() + at, 4);
        return v;
    };
    // Behind the package's header and the texture's properties: width, height, slices, the length of the format's name, the name.
    const size_t header = u32(4);
    for (size_t at = header + 16; at + 8 < asset.size() && at < header + 4096; ++at)
    {
        if (std::memcmp(asset.data() + at, "PF_", 3) != 0) continue;
        const uint32_t length = u32(at - 4), width = u32(at - 16), height = u32(at - 12);
        if (length < 5 || length > 32 || at + length > asset.size() || asset[at + length - 1]) continue;
        const std::string format(reinterpret_cast<const char*>(asset.data() + at), length - 1);
        size_t p = at + length;
        const uint32_t first = u32(p), mips = u32(p + 4);
        p += 8;
        if (!width || !height || width > 16384 || height > 16384 || !mips || first + mips > 15) break;
        // A mip: its number, its pixels when they are kept here, its width, height and depth.
        size_t inBulk = 0;
        for (uint32_t i = 0; i < mips; ++i)
        {
            const uint32_t w = std::max(1u, width >> (first + i)), h = std::max(1u, height >> (first + i));
            const uint64_t size = MipBytes(format, w, h);
            if (u32(p) != i) throw std::runtime_error("a texture in an unknown form");
            p += 4;
            std::span<const uint8_t> from;
            if (u32(p) == w && u32(p + 4) == h && u32(p + 8) == 1)
            {
                if (bulk.size() < inBulk + size) throw std::runtime_error("the texture's bulk file is missing or too short");
                from = bulk.subspan(inBulk, size_t(size));
                inBulk += size_t(size);
            }
            else
            {
                if (asset.size() - p < size) throw std::runtime_error("a texture that ends too early");
                from = asset.subspan(p, size_t(size));
                p += size_t(size);
                if (u32(p) != w || u32(p + 4) != h) throw std::runtime_error("a texture in an unknown form");
            }
            p += 12;
            if ((w <= largest && h <= largest) || i + 1 == mips) return DecodePixels(format, w, h, from);
        }
    }
    throw std::runtime_error("no texture in this file");
}

}
