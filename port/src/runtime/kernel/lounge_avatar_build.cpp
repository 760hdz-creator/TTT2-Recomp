// See lounge_avatar_build.h. The order of work, the names and the numbers follow port/tools/lounge_re/avatars.py, so
// that the two can be compared file by file (port/tools/test_lounge_avatars.py).
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lounge_avatar_build.h"
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cmath>
#include <compare>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#undef near                                                    // names from the 16-bit days in the Windows headers
#undef far
#undef small

namespace lounge_avatar_build {
namespace {
using Microsoft::WRL::ComPtr;
using Bytes = std::string_view;                                // a checked window on an archive
constexpr int kArchives = 64, kBodyBones = 138, kPalette = 96;
constexpr int kHead = 106, kEyes[2] = {113, 116};
constexpr double kExtraFit = 250.0, kDetailTile = 100.0, kPi = 3.14159265358979323846;
struct Stopped {};

[[noreturn]] void Bad(const std::string& why) { throw std::runtime_error(why); }
uint8_t U8(Bytes d, size_t at) { if (at >= d.size()) Bad("data past the end"); return uint8_t(d[at]); }
uint16_t U16(Bytes d, size_t at) { return uint16_t(U8(d, at) << 8 | U8(d, at + 1)); }
uint32_t U32(Bytes d, size_t at) { return uint32_t(U16(d, at)) << 16 | U16(d, at + 2); }
int32_t S32(Bytes d, size_t at) { return int32_t(U32(d, at)); }
float F32(Bytes d, size_t at) { const uint32_t v = U32(d, at); float f; std::memcpy(&f, &v, 4); return f; }
uint32_t L32(Bytes d, size_t at) { if (at > d.size() || d.size() - at < 4) Bad("data past the end"); uint32_t v; std::memcpy(&v, d.data() + at, 4); return v; }
float LF32(Bytes d, size_t at) { const uint32_t v = L32(d, at); float f; std::memcpy(&f, &v, 4); return f; }
float F16(Bytes d, size_t at) {
    const uint16_t h = U16(d, at);
    const int e = h >> 10 & 31, m = h & 1023;
    const float v = e == 31 ? (m ? NAN : INFINITY) : e ? std::ldexp(float(m + 1024), e - 25) : std::ldexp(float(m), -24);
    return h & 0x8000 ? -v : v;
}
std::string CStr(Bytes d, size_t at) {
    if (at >= d.size()) Bad("text past the end");
    const size_t end = d.find('\0', at);
    if (end == Bytes::npos) Bad("text without an end");
    return std::string(d.substr(at, end - at));
}
bool Has(const std::string& s, std::string_view what) { return s.find(what) != std::string::npos; }

// ---- vectors and matrices (double, as the Python tool works)
struct V3 {
    double x = 0, y = 0, z = 0;
    double& operator[](int i) { return i == 0 ? x : i == 1 ? y : z; }
    double operator[](int i) const { return i == 0 ? x : i == 1 ? y : z; }
};
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double Dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double Len(V3 a) { return std::sqrt(Dot(a, a)); }
struct Mat {                                                   // a rotation and a translation
    double r[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    V3 t;
    V3 Turn(V3 v) const { return {r[0][0] * v.x + r[0][1] * v.y + r[0][2] * v.z, r[1][0] * v.x + r[1][1] * v.y + r[1][2] * v.z, r[2][0] * v.x + r[2][1] * v.y + r[2][2] * v.z}; }
    V3 Move(V3 v) const { return Turn(v) + t; }
};
Mat operator*(const Mat& a, const Mat& b) {
    Mat m;
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) m.r[i][j] = a.r[i][0] * b.r[0][j] + a.r[i][1] * b.r[1][j] + a.r[i][2] * b.r[2][j];
    m.t = a.Move(b.t);
    return m;
}
Mat AboutY(double a) { Mat m; const double c = std::cos(a), s = std::sin(a); m.r[0][0] = c; m.r[0][2] = s; m.r[2][0] = -s; m.r[2][2] = c; return m; }
Mat About(V3 axis, double a) {
    axis = axis * (1 / Len(axis));
    const double c = std::cos(a), s = std::sin(a), k = 1 - c, x = axis.x, y = axis.y, z = axis.z;
    Mat m;
    const double r[3][3] = {{c + k * x * x, k * x * y - s * z, k * x * z + s * y}, {k * x * y + s * z, c + k * y * y, k * y * z - s * x}, {k * x * z - s * y, k * y * z + s * x, c + k * z * z}};
    std::memcpy(m.r, r, sizeof(r));
    return m;
}

// A position to a tenth of a millimetre, as one number: equal exactly where the tool's rounded positions are.
struct Key3 { int64_t x, y, z; bool operator==(const Key3&) const = default; };
struct KeyHash { size_t operator()(const Key3& k) const { return size_t(k.x * 73856093) ^ size_t(k.y * 19349663) ^ size_t(k.z * 83492791); } };
using KeySet = std::unordered_set<Key3, KeyHash>;
Key3 KeyOf(V3 p) { return {std::llrint(p.x * 10), std::llrint(p.y * 10), std::llrint(p.z * 10)}; }

// ---- archives
class Archive {
public:
    Archive() = default;
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;
    ~Archive() {
        if (data.data()) UnmapViewOfFile(data.data());
        if (map) CloseHandle(map);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    }
    bool Open(const std::string& path) {
        file = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
        LARGE_INTEGER size{};
        if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file, &size) || size.QuadPart < 16) return false;
        map = CreateFileMappingA(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
        const void* view = map ? MapViewOfFile(map, FILE_MAP_READ, 0, 0, 0) : nullptr;
        if (view) data = Bytes(static_cast<const char*>(view), size_t(size.QuadPart));
        return view != nullptr;
    }
    Bytes data;
private:
    HANDLE file = INVALID_HANDLE_VALUE, map = nullptr;
};

// ---- skeletons (bone.py: little-endian even on the Xbox 360)
struct Skeleton {
    std::vector<std::string> names;
    std::vector<int> parent;
    std::vector<V3> pos;
    std::vector<Mat> matrix;                                   // the bind pose in the model's space
    int Count() const { return int(names.size()); }
    V3 World(int k) const { return matrix[size_t(k < 0 ? k + Count() : k)].t; }       // -1: the last, as in Python
};
using SkelPtr = std::shared_ptr<Skeleton>;
bool IsSkeleton(Bytes d) {
    return d.size() >= 0x38 && d.substr(0, 4) == "BONE" && L32(d, 4) == 1 && L32(d, 8) == 100 && L32(d, 16) > 0 && L32(d, 16) < 1024;
}
SkelPtr ParseSkeleton(Bytes d) {
    if (!IsSkeleton(d)) Bad("not a skeleton");
    d = d.substr(0, L32(d, 0x30));
    const int n = int(L32(d, 16));
    const size_t parents = L32(d, 0x18), positions = L32(d, 0x1C), turns = L32(d, 0x20), options = L32(d, 0x24), names = L32(d, 0x2C);
    if (uint64_t(options) + 4 + uint64_t(L32(d, options)) * 4 > d.size()) Bad("skeleton options past the end");
    auto s = std::make_shared<Skeleton>();
    for (int k = 0; k < n; ++k) {
        s->parent.push_back(int32_t(L32(d, parents + size_t(k) * 4)));
        V3 p, r;
        for (int i = 0; i < 3; ++i) { p[i] = LF32(d, positions + size_t(k) * 12 + size_t(i) * 4); r[i] = LF32(d, turns + size_t(k) * 12 + size_t(i) * 4); }
        s->pos.push_back(p);
        const size_t at = names + size_t(k) * 32;
        const Bytes name = at < d.size() ? d.substr(at, 32) : Bytes();
        s->names.emplace_back(name.substr(0, name.find('\0')));
        Mat local;                                             // Maya XYZ: Rz Ry Rx
        const double cx = std::cos(r.x), sx = std::sin(r.x), cy = std::cos(r.y), sy = std::sin(r.y), cz = std::cos(r.z), sz = std::sin(r.z);
        const double m[3][3] = {{cz * cy, cz * sy * sx - sz * cx, cz * sy * cx + sz * sx}, {sz * cy, sz * sy * sx + cz * cx, sz * sy * cx - cz * sx}, {-sy, cy * sx, cy * cx}};
        std::memcpy(local.r, m, sizeof(m));
        local.t = p;
        const int q = s->parent.back();
        if (q >= k) Bad("skeleton out of order");
        s->matrix.push_back(q < 0 ? local : s->matrix[size_t(q)] * local);
    }
    return s;
}
std::string Short(const std::string& name) { const size_t colon = name.rfind(':'); return colon == std::string::npos ? name : name.substr(colon + 1); }

// ---- models (ndxr.py)
using Tris = std::vector<std::array<uint32_t, 3>>;
struct Poly {
    uint32_t material = 0;
    std::vector<V3> pos, nrm;
    std::vector<std::array<float, 2>> uv;
    std::vector<std::array<int, 4>> bones;
    std::vector<std::array<double, 4>> wts;
    Tris tris;
};
struct Object { std::string name; std::vector<Poly> polys; };
size_t NamesStart(Bytes d) { return size_t(int64_t(S32(d, 0x10)) + 0x30 + S32(d, 0x14) + S32(d, 0x18) + S32(d, 0x1C)); }

std::vector<Object> ParseModel(Bytes d) {
    if (d.substr(0, 4) != "NDXR") Bad("not a model");
    const size_t sets = U16(d, 0x0A);
    const size_t polyStart = size_t(S32(d, 0x10)) + 0x30, vertStart = polyStart + size_t(S32(d, 0x14)), addStart = vertStart + size_t(S32(d, 0x18)), nameStart = addStart + size_t(S32(d, 0x1C));
    std::vector<Object> out;
    struct Head { int single, polys; };
    std::vector<Head> heads;
    size_t at = 0x30;
    for (size_t i = 0; i < sets; ++i, at += 48) {
        out.push_back({CStr(d, nameStart + size_t(S32(d, at + 32))), {}});
        heads.push_back({int(int16_t(U16(d, at + 40))), int(U16(d, at + 42))});
    }
    for (size_t i = 0; i < sets; ++i) for (int k = 0; k < heads[i].polys; ++k, at += 48) {
        Poly p;
        const size_t face = size_t(S32(d, at)) + polyStart, vert = size_t(S32(d, at + 4)) + vertStart, add = size_t(S32(d, at + 8)) + addStart;
        const size_t n = U16(d, at + 12);
        const int vsize = U8(d, at + 14), uvsize = U8(d, at + 15);
        p.material = U32(d, at + 16);
        const size_t faces = U16(d, at + 32);
        const int strip = U16(d, at + 34) >> 8;
        const int normalType = vsize & 0xF, boneType = vsize & 0xF0, colorType = uvsize & 0xF, uvCount = uvsize >> 4;
        if (colorType != 0 && colorType != 2 && colorType != 4) Bad("unknown vertex colour type");
        p.pos.resize(n); p.nrm.resize(n); p.uv.resize(n); p.bones.resize(n); p.wts.resize(n);
        auto place = [&](size_t& r, size_t v) {
            for (int c = 0; c < 3; ++c, r += 4) p.pos[v][c] = F32(d, r);
            auto floats = [&] { r += 4; for (int c = 0; c < 3; ++c, r += 4) p.nrm[v][c] = F32(d, r); r += 4; };
            auto halves = [&] { for (int c = 0; c < 3; ++c, r += 2) p.nrm[v][c] = F16(d, r); r += 2; };
            switch (normalType) {
            case 0: r += 4; break;
            case 1: floats(); break;
            case 2: case 3: floats(); r += 32; break;
            case 6: halves(); break;
            case 7: halves(); r += 16; break;
            default: Bad("unknown normal type");
            }
        };
        auto bind = [&](size_t& r, size_t v) {
            auto& b = p.bones[v];
            auto& w = p.wts[v];
            switch (boneType) {
            case 0: b = {heads[i].single, 0, 0, 0}; w = {1, 0, 0, 0}; break;
            case 0x10: for (int& c : b) { c = int(U32(d, r)); r += 4; } for (double& c : w) { c = F32(d, r); r += 4; } break;
            case 0x20: for (int& c : b) { c = U16(d, r); r += 2; } for (double& c : w) { c = F16(d, r); r += 2; } break;
            case 0x40: for (int& c : b) c = U8(d, r++); for (double& c : w) c = U8(d, r++) / 255.0; break;
            default: Bad("unknown bone type");
            }
        };
        auto paint = [&](size_t& r, size_t v) {
            r += size_t(colorType) * 2;
            for (int c = 0; c < uvCount; ++c, r += 4) if (c == 0) p.uv[v] = {F16(d, r), F16(d, r + 2)};
        };
        size_t r = vert;
        if (boneType) {
            for (size_t v = 0; v < n; ++v) paint(r, v);
            r = add;
            for (size_t v = 0; v < n; ++v) { place(r, v); bind(r, v); }
        } else for (size_t v = 0; v < n; ++v) { place(r, v); bind(r, v); paint(r, v); }
        auto index = [&](size_t f) { return uint32_t(U16(d, face + f * 2)); };
        auto check = [&](uint32_t v) { if (v >= n) Bad("triangle past the vertices"); };
        if (strip == 0 || strip == 0x40) {                     // a strip; 0xFFFF starts the next
            std::vector<uint32_t> run;
            for (size_t f = 0; f <= faces; ++f) {
                const uint32_t v = f < faces ? index(f) : 0xFFFF;
                if (v != 0xFFFF) { check(v); run.push_back(v); continue; }
                for (size_t j = 0; j + 2 < run.size(); ++j) {
                    const uint32_t a = run[j], b = run[j + 1], c = run[j + 2];
                    if (a == b || b == c || a == c) continue;
                    if (j % 2) p.tris.push_back({b, a, c}); else p.tris.push_back({a, b, c});
                }
                run.clear();
            }
        } else for (size_t f = 0; f + 2 < faces; f += 3) {
            p.tris.push_back({index(f), index(f + 1), index(f + 2)});
            for (uint32_t v : p.tris.back()) check(v);
        }
        out[i].polys.push_back(std::move(p));
    }
    return out;
}

// ---- pictures
struct Picture {
    int w = 0, h = 0, channels = 4;
    std::vector<uint8_t> px;
    uint8_t* At(int x, int y) { return px.data() + (size_t(y) * size_t(w) + size_t(x)) * size_t(channels); }
    const uint8_t* At(int x, int y) const { return const_cast<Picture*>(this)->At(x, y); }
};
Picture Blank(int w, int h, int channels) { return {w, h, channels, std::vector<uint8_t>(size_t(w) * size_t(h) * size_t(channels))}; }

Picture DecodeTexture(Bytes d, int number) {                   // ntxr.py: entry `number` of the set at d[0]
    size_t at = 0x10;
    for (int k = 0; k < number; ++k) at += U32(d, at);
    const uint32_t dataSize = U32(d, at + 8), header = U16(d, at + 12);
    const int mips = U8(d, at + 0x11), format = U8(d, at + 0x13), w = U16(d, at + 0x14), h = U16(d, at + 0x16);
    if (!w || !h || w > 4096 || h > 4096) Bad("texture size");
    if (at + header > d.size()) Bad("texture past the end");
    const Bytes data = d.substr(at + header, mips > 1 ? U32(d, at + 0x30) : dataSize);
    Picture out = Blank(w, h, 4);
    for (size_t i = 3; i < out.px.size(); i += 4) out.px[i] = 255;
    if (format <= 2) {
        const size_t size = format == 0 ? 8 : 16;
        const int bw = (w + 3) / 4, bh = (h + 3) / 4;
        for (int by = 0; by < bh; ++by) for (int bx = 0; bx < bw; ++bx) {
            const size_t from = (size_t(by) * size_t(bw) + size_t(bx)) * size;
            if (from + size > data.size()) continue;
            uint8_t block[16] = {};
            for (size_t i = 0; i < size; ++i) block[i] = uint8_t(data[from + (i ^ 1)]);      // 16-bit words, swapped
            const uint8_t* color = block + (format == 0 ? 0 : 8);
            const int c0 = color[0] | color[1] << 8, c1 = color[2] | color[3] << 8;
            int pal[4][3] = {};
            auto wide = [](int c, int* rgb) { rgb[0] = (c >> 11 & 31) * 255 / 31; rgb[1] = (c >> 5 & 63) * 255 / 63; rgb[2] = (c & 31) * 255 / 31; };
            wide(c0, pal[0]); wide(c1, pal[1]);
            for (int c = 0; c < 3; ++c) {
                if (c0 > c1 || format) { pal[2][c] = (2 * pal[0][c] + pal[1][c]) / 3; pal[3][c] = (pal[0][c] + 2 * pal[1][c]) / 3; }
                else pal[2][c] = (pal[0][c] + pal[1][c]) / 2;
            }
            uint32_t bits; std::memcpy(&bits, color + 4, 4);
            uint64_t alpha; std::memcpy(&alpha, block, 8);
            int ramp[8] = {block[0], block[1]};
            if (ramp[0] > ramp[1]) for (int i = 0; i < 6; ++i) ramp[2 + i] = ((6 - i) * ramp[0] + (i + 1) * ramp[1]) / 7;
            else { for (int i = 0; i < 4; ++i) ramp[2 + i] = ((4 - i) * ramp[0] + (i + 1) * ramp[1]) / 5; ramp[6] = 0; ramp[7] = 255; }
            for (int k = 0; k < 16; ++k) {
                const int x = bx * 4 + k % 4, y = by * 4 + k / 4;
                if (x >= w || y >= h) continue;
                uint8_t* to = out.At(x, y);
                for (int c = 0; c < 3; ++c) to[c] = uint8_t(pal[bits >> (2 * k) & 3][c]);
                if (format == 2) to[3] = uint8_t(ramp[alpha >> (16 + 3 * k) & 7]);
                else if (format == 1) to[3] = uint8_t((alpha >> (4 * k) & 15) * 17);
            }
        }
    } else if (format == 14 || format == 16 || format == 17) {
        for (size_t i = 0; i + 4 <= data.size() && i + 4 <= out.px.size(); i += 4)
            for (size_t c = 0; c < 4; ++c) out.px[i + c] = uint8_t(data[i + (c + 1) % 4]);       // ARGB in memory
    } else Bad("unknown texture format");
    return out;
}

// Pillow's resampling (a filter as wide as the source pixels one target pixel covers, 22-bit fixed point), so that
// the pictures are the tool's to the bit. RGBA goes through premultiplied alpha, as there.
double Triangle(double x) { x = std::fabs(x); return x < 1 ? 1 - x : 0; }
double Sinc(double x) { return x == 0 ? 1 : std::sin(x * kPi) / (x * kPi); }
double Lanczos(double x) { return x >= -3 && x < 3 ? Sinc(x) * Sinc(x / 3) : 0; }
Picture Resize(const Picture& in, int w, int h, bool lanczos) {
    if (in.w == w && in.h == h) return in;
    const int channels = in.channels;
    Picture src = in;
    if (channels == 4) for (size_t i = 0; i < src.px.size(); i += 4) for (size_t c = 0; c < 3; ++c) {
        const unsigned t = unsigned(src.px[i + c]) * src.px[i + 3] + 128;
        src.px[i + c] = uint8_t(((t >> 8) + t) >> 8);
    }
    struct Span { int first; std::vector<int> k; };
    auto spans = [lanczos](int from, int to) {
        const double scale = double(from) / to, wide = (std::max)(scale, 1.0), support = (lanczos ? 3.0 : 1.0) * wide;
        std::vector<Span> out;
        for (int x = 0; x < to; ++x) {
            const double center = (x + 0.5) * scale;
            const int lo = (std::max)(int(center - support + 0.5), 0), hi = (std::min)(int(center + support + 0.5), from);
            std::vector<double> k;
            double sum = 0;
            for (int i = lo; i < hi; ++i) { const double v = (i - center + 0.5) * (1.0 / wide); k.push_back(lanczos ? Lanczos(v) : Triangle(v)); sum += k.back(); }
            Span s{lo, {}};
            for (double v : k) { if (sum != 0) v *= 1.0 / sum; s.k.push_back(int((v < 0 ? -0.5 : 0.5) + v * (1 << 22))); }
            out.push_back(std::move(s));
        }
        return out;
    };
    auto clip = [](int v) { v >>= 22; return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); };
    if (w != src.w) {
        Picture out = Blank(w, src.h, channels);
        const auto across = spans(src.w, w);
        for (int y = 0; y < src.h; ++y) for (int x = 0; x < w; ++x) for (int c = 0; c < channels; ++c) {
            int sum = 1 << 21;
            const Span& s = across[size_t(x)];
            for (size_t i = 0; i < s.k.size(); ++i) sum += src.At(s.first + int(i), y)[c] * s.k[i];
            out.At(x, y)[c] = clip(sum);
        }
        src = std::move(out);
    }
    if (h != src.h) {
        Picture out = Blank(w, h, channels);
        const auto down = spans(src.h, h);
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) for (int c = 0; c < channels; ++c) {
            int sum = 1 << 21;
            const Span& s = down[size_t(y)];
            for (size_t i = 0; i < s.k.size(); ++i) sum += src.At(x, s.first + int(i))[c] * s.k[i];
            out.At(x, y)[c] = clip(sum);
        }
        src = std::move(out);
    }
    if (channels == 4) for (size_t i = 0; i < src.px.size(); i += 4) if (const int a = src.px[i + 3]; a && a != 255)
        for (size_t c = 0; c < 3; ++c) src.px[i + c] = uint8_t((std::min)(255 * src.px[i + c] / a, 255));
    return src;
}

void Check(HRESULT hr, const char* what) { if (FAILED(hr)) Bad(std::string("PNG: ") + what); }
std::string Png(const Picture& in) {
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IStream> stream;
    Check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)), "no encoder");
    Check(CreateStreamOnHGlobal(nullptr, TRUE, &stream), "no stream");
    Check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), "no encoder");
    Check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "encoder");
    Check(encoder->CreateNewFrame(&frame, nullptr), "frame");
    Check(frame->Initialize(nullptr), "frame");
    Check(frame->SetSize(UINT(in.w), UINT(in.h)), "size");
    const WICPixelFormatGUID wanted = in.channels == 4 ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
    WICPixelFormatGUID format = wanted;
    Check(frame->SetPixelFormat(&format), "format");
    if (format != wanted) Bad("PNG: format");
    std::vector<uint8_t> bgr = in.px;
    for (size_t i = 0; i < bgr.size(); i += size_t(in.channels)) std::swap(bgr[i], bgr[i + 2]);
    Check(frame->WritePixels(UINT(in.h), UINT(in.w * in.channels), UINT(bgr.size()), bgr.data()), "pixels");
    Check(frame->Commit(), "commit");
    Check(encoder->Commit(), "commit");
    STATSTG stat{};
    Check(stream->Stat(&stat, STATFLAG_NONAME), "size");
    std::string out(size_t(stat.cbSize.QuadPart), '\0');
    LARGE_INTEGER zero{};
    ULONG got = 0;
    Check(stream->Seek(zero, STREAM_SEEK_SET, nullptr), "seek");
    Check(stream->Read(out.data(), ULONG(out.size()), &got), "read");
    if (got != out.size()) Bad("PNG: read");
    return out;
}

// ---- the game's item tables (bxml.py). Text stays in the game's Shift-JIS bytes.
struct Node {
    std::string name;
    std::map<std::string, std::string> attrs;
    std::vector<Node> kids;
    const std::string* Attr(const char* key) const { auto it = attrs.find(key); return it == attrs.end() ? nullptr : &it->second; }
};
Node ParseTable(Bytes d) {
    const size_t pool = U32(d, 8), count = U32(d, 0x10), attrs = 0x20 + count * 28;
    auto text = [&](size_t at) { return CStr(d, pool + at); };
    auto build = [&](auto&& self, size_t k, int depth) -> Node {
        if (k >= count || depth > 16) Bad("item table");
        const size_t at = 0x20 + k * 28, n = U32(d, at + 20), first = U32(d, at + 24);
        Node node{text(U32(d, at)), {}, {}};
        for (size_t j = 0; j < n; ++j) node.attrs[text(U32(d, attrs + (first + j) * 8))] = text(U32(d, attrs + (first + j) * 8 + 4));
        size_t guard = 0;
        for (int32_t c = S32(d, at + 12); c > 0 && size_t(c) < count; c = S32(d, 0x20 + size_t(c) * 28 + 8)) {
            if (++guard > count) Bad("item table");
            node.kids.push_back(self(self, size_t(c), depth + 1));
        }
        return node;
    };
    return build(build, 0, 0);
}
const char kDefaultCostume[] = "\x83\x66\x83\x74\x83\x48\x83\x8b\x83\x67\x83\x52\x83\x58\x83\x60\x83\x85\x81\x5b\x83\x80";      // an item's EquipType
const char kOwnEffect[] = "\x83\x4c\x83\x83\x83\x89\x8c\xc5\x97\x4c\x83\x47\x83\x74\x83\x46\x83\x4e\x83\x67";                  // the Technique of wings

// ---- outfits (lounge_fighters.h): what a fighter can wear in place of the first costume's upper and lower body.
// MEASURED on the 56 item tables: an outfit is an upper and a lower body item with the same name ("lil_upb_school"
// and "lil_lob_school") or with one set's name ("alx_upb_mecha_up" and "alx_lob_mecha_down"), or one item for the
// whole body ("lil_opi_dlc_mizugi"). An upper body without its lower one is a single shirt, not an outfit.
// Only the fighter's own items ("lil_..."): the clothes every fighter can wear ("wcf_opi_maid", "wcm_upb_jersey")
// were tried and do not make a whole figure here (no hands or feet, no arms under a jersey, plain grey cloth).
constexpr int kSwim = -1, kMaxOutfits = 15;                    // kSwim: the pool mobs' swimsuit, in place of an outfit's number
struct Outfit { std::string name, upper, lower; };             // the labels of its items; `lower` empty: one piece
const std::string* TechniqueOf(const Node& item) {
    const auto data = std::find_if(item.kids.begin(), item.kids.end(), [](const Node& k) { return k.name == "Data"; });
    return data == item.kids.end() ? nullptr : data->Attr("Technique");
}
// The name the menu shows: capitals, without the game's own marks ("dlc_", "tg2_", the fighter's code).
std::string OutfitName(std::string name, const std::string& code) {
    for (bool again = true; again;) {
        again = false;
        for (const std::string& mark : {std::string("dlc_"), std::string("tg2_"), code + "_"})
            if (name.rfind(mark, 0) == 0 && name.size() > mark.size()) { name.erase(0, mark.size()); again = true; }
    }
    if (name.ends_with("mizugi")) {                            // Japanese for a swimsuit; "femalemizugi" is one too
        name.resize(name.size() - 6);
        if (!name.empty() && name.back() != '_') name += '_';
        name += "swimsuit";
    }
    for (char& c : name) c = c == '_' ? ' ' : char(std::toupper(static_cast<unsigned char>(c)));
    return name.substr(0, 23);
}
// Outfits 1, 2, ... of a table: the pairs in the table's order, then the one-pieces in the table's order.
std::vector<Outfit> OutfitsOf(const Node& root, const std::string& code) {
    std::vector<const Node*> items;
    std::set<std::string> labels;
    for (const Node& item : root.kids) {
        const std::string* label = item.Attr("label");
        const std::string* technique = TechniqueOf(item);
        if (!label || label->rfind(code + "_", 0) != 0) continue;
        if (technique && *technique != kOwnEffect) continue;   // an item for one move is no clothing
        if (labels.insert(*label).second) items.push_back(&item);
    }
    std::vector<Outfit> out;
    std::set<std::string> names;
    auto add = [&](const std::string& name, const std::string& upper, const std::string& lower) {
        std::string shown = OutfitName(name, code);
        for (int k = 2; !names.insert(shown).second; ++k) shown = OutfitName(name, code).substr(0, 20) + " " + std::to_string(k);
        out.push_back({shown, upper, lower});
    };
    for (const Node* item : items) {
        const std::string& label = *item->Attr("label");
        const size_t at = label.find("_upb_");
        if (at == std::string::npos) continue;
        const std::string owner = label.substr(0, at), name = label.substr(at + 5);
        if (name == "1p") continue;                            // the first costume itself
        if (labels.count(owner + "_lob_" + name)) add(name, label, owner + "_lob_" + name);
        else if (name.ends_with("_up") && labels.count(owner + "_lob_" + name.substr(0, name.size() - 3) + "_down"))
            add(name.substr(0, name.size() - 3), label, owner + "_lob_" + name.substr(0, name.size() - 3) + "_down");
    }
    for (const Node* item : items) {
        const std::string& label = *item->Attr("label");
        if (const size_t at = label.find("_opi_"); at != std::string::npos) add(label.substr(at + 5), label, {});
    }
    if (out.size() > size_t(kMaxOutfits)) out.resize(size_t(kMaxOutfits));
    return out;
}

// ---- the installed game, indexed by one pass over its archives
struct Place { int archive = -1; size_t at = 0, size = 0; auto operator<=>(const Place&) const = default; };
struct Model { Place where; std::vector<std::string> names; };
struct Part { std::string file; Place where; bool operator==(const Part&) const = default; };
struct Spot { int archive; size_t at; int number; };
struct Placed { int archive; size_t at; SkelPtr skel; };
struct Fit { double score = 0; int archive = -1; size_t at = 0; SkelPtr skel; double extra = 0; };
using SkelPlace = std::pair<int, size_t>;
struct Costume { std::vector<Part> parts; std::map<std::string, SkelPlace> skeletons; };

class Game {
public:
    Game(const std::string& root, const Callbacks& call) : m_call(call) {
        uint64_t total = 0, seen = 0;
        for (int i = 0; i < kArchives; ++i) {
            char name[24];
            std::snprintf(name, sizeof(name), "/data%03d.bin", i);
            m_paths[i] = root + name;
            std::error_code ec;
            const auto size = std::filesystem::file_size(m_paths[i], ec);
            if (ec) m_paths[i].clear(); else total += size;
        }
        for (int i = 0; i < kArchives; ++i) {
            if (m_paths[i].empty()) continue;
            const Bytes d = Data(i);
            constexpr size_t step = size_t(8) << 20;
            for (size_t at = 0; at < d.size(); at += step) {
                Wait();
                WIN32_MEMORY_RANGE_ENTRY range{const_cast<char*>(d.data()) + at, (std::min)(step, d.size() - at)};
                PrefetchVirtualMemory(GetCurrentProcess(), 1, &range, 0);
                Scan(i, d, at, at + range.NumberOfBytes);
                seen += range.NumberOfBytes;
                if (m_call.scanned) m_call.scanned(int(seen * 100 / total));
            }
            m_open[i].reset();                                 // its pages go back; opened again when a part is in it
        }
        if (m_models.empty() || m_skeletonsAt[8].empty() || m_tables.empty()) Bad("no fighter models found in " + root);
        for (const Model& m : m_models) for (const auto& name : m.names) m_byName.emplace(name, m.where);
    }
    void Wait() const { if (m_call.wait && !m_call.wait()) throw Stopped{}; }
    Bytes Data(int i) {
        if (i < 0 || i >= kArchives || m_paths[i].empty()) Bad("archive missing");
        if (!m_open[i]) {
            auto a = std::make_unique<Archive>();
            if (!a->Open(m_paths[i])) Bad("cannot read " + m_paths[i]);
            m_open[i] = std::move(a);
        }
        return m_open[i]->data;
    }
    Bytes Data(const Place& p) { return Data(p.archive).substr(p.at, p.size); }
    SkelPtr LoadSkeleton(int archive, size_t at) { return ParseSkeleton(Data(archive).substr(at)); }
    SkelPtr BodyAfter(const Place& base) {                     // a base body's skeleton is the first one after it
        const auto& list = m_skeletonsAt[8];
        const auto it = std::upper_bound(list.begin(), list.end(), base.at);
        if (it == list.end()) Bad("no skeleton after the base body");
        return LoadSkeleton(8, *it);
    }
    // the parts of the first costume and the skeleton each names, from the item table (else by the models' names)
    // `outfit` kSwim: the fighter's swimsuit in place of the first costume's upper and lower body (the pool mobs,
    // lounge_mobs.h); 1, 2, ...: that outfit of OutfitsOf in their place
    Costume FirstCostume(const std::string& code, int outfit) {
        Costume out = FromTable(code, outfit);
        if (outfit && out.parts.empty()) Bad(outfit == kSwim ? "no swimsuit found" : "no such outfit");
        if (out.parts.empty())
            for (const char* p : {"_upb_1p", "_lob_1p", "_hed_1p", "_fac_1p"})
                if (auto it = m_byName.find(code + p); it != m_byName.end()) out.parts.push_back({code + p, it->second});
        if (out.parts.empty()) Bad("no costume found");
        return out;
    }
    // texture `id` from the occurrence nearest to `near`
    const Picture* Texture(uint32_t id, const Place& near) {
        const auto it = m_textures.find(id);
        if (it == m_textures.end()) return nullptr;
        auto rank = [&](const Spot& s) { return std::pair(s.archive != near.archive, s.at > near.at ? s.at - near.at : near.at - s.at); };
        const Spot& best = *std::min_element(it->second.begin(), it->second.end(), [&](const Spot& a, const Spot& b) { return rank(a) < rank(b); });
        auto& kept = m_decoded[{best.archive, best.at, best.number}];
        if (!kept) kept = std::make_unique<Picture>(DecodeTexture(Data(best.archive).substr(best.at), best.number));
        return kept.get();
    }
    // the title screen: the first full-screen picture of the menus' archive
    Picture TitleScreen() {
        for (size_t at : m_menuSets) {
            const Bytes d = Data(7).substr(at);
            if (U16(d, 0x24) == 1280 && U16(d, 0x26) == 720) return DecodeTexture(d, 0);
        }
        Bad("no title screen found");
    }
    void Forget() { m_decoded.clear(); }                       // between fighters
    // lounge_fighters.h OutfitNames: the names of every fighter's outfits, as the text of its file
    std::string OutfitList() {
        std::string out = "outfits 1\n";
        for (const auto& [code, table] : m_tables) {
            Wait();
            int n = 0;
            for (const Outfit& o : OutfitsOf(ParseTable(Data(table)), code)) out += code + " " + std::to_string(++n) + " " + o.name + "\n";
        }
        return out;
    }
    // the base body that shares most vertices with the costume; its count in `shared`
    Place BaseOf(const std::vector<const std::vector<Object>*>& parts, size_t& shared) {
        if (m_bases.empty())
            for (const Model& m : m_models)
                if (m.where.archive == 8 && std::find(m.names.begin(), m.names.end(), "cha:kao_O_OBJ") != m.names.end()) {
                    Wait();
                    KeySet keys;
                    for (const Object& o : ParseModel(Data(m.where))) for (const Poly& p : o.polys) for (V3 v : p.pos) keys.insert(KeyOf(v));
                    m_bases.emplace_back(m.where, std::move(keys));
                }
        KeySet mine;
        for (const auto* objects : parts) for (const Object& o : *objects) for (const Poly& p : o.polys) for (V3 v : p.pos) mine.insert(KeyOf(v));
        std::pair<size_t, Place> best{0, {}};
        for (const auto& [where, keys] : m_bases) {
            size_t n = 0;
            for (const Key3& k : mine) n += keys.count(k);
            best = (std::max)(best, std::pair(n, where));
        }
        shared = best.first;
        return best.second;
    }
    Fit SkeletonOf(const std::vector<Object>& objects, const SkelPlace* exact);

private:
    void Scan(int archive, Bytes d, size_t from, size_t to) {
        constexpr uint32_t ndxr = 0x5258444E, ntxr = 0x5258544E, bones = 0x454E4F42, bxml = 0x4C4D5842;      // the names as little-endian words
        const char* base = d.data();
        for (size_t at = from; at + 4 <= to; at += 4) {
            uint32_t word;
            std::memcpy(&word, base + at, 4);
            if (word != ndxr && word != ntxr && word != bones && word != bxml) continue;
            const Bytes rest = d.substr(at);
            try {
                if (word == ndxr) AddModel(archive, at, rest);
                else if (word == ntxr) AddTextures(archive, at, rest);
                else if (word == bones) AddSkeleton(archive, at, rest);
                else AddTable(archive, at, rest);
            } catch (const std::exception&) {}                 // bytes that only look like a header
        }
    }
    void AddModel(int archive, size_t at, Bytes rest) {
        const size_t size = U32(rest, 4);
        if (size <= 0x30 || size >= (size_t(64) << 20) || size > rest.size()) return;
        const Bytes m = rest.substr(0, size);
        const size_t sets = U16(m, 0x0A);
        Model model{{archive, at, size}, {}};
        for (size_t n = NamesStart(m); n < size && model.names.size() < sets;) {
            const size_t end = (std::min)(m.find('\0', n), size);
            if (end > n) model.names.emplace_back(m.substr(n, end - n));
            n = end + 1;
        }
        m_models.push_back(std::move(model));
    }
    void AddTextures(int archive, size_t at, Bytes rest) {
        const int count = U16(rest, 6);
        size_t h = 0x10;
        if (archive == 7 && at < (size_t(64) << 20)) m_menuSets.push_back(at);
        for (int k = 0; k < count; ++k) {
            const uint32_t total = U32(rest, h), header = U16(rest, h + 12);
            const size_t g = rest.substr(h, header).find("GIDX");
            if (g != Bytes::npos) m_textures[U32(rest, h + g + 8)].push_back({archive, at, k});
            if (!total) break;
            h += total;
        }
    }
    void AddSkeleton(int archive, size_t at, Bytes rest) {
        if (!IsSkeleton(rest)) return;
        const SkelPtr s = ParseSkeleton(rest);
        m_skeletonsAt[archive].push_back(at);
        if (s->Count() < kBodyBones || s->names[0].rfind("cha:", 0) != 0) return;
        std::string stamp;
        for (const auto& n : s->names) stamp += n + '\n';
        for (V3 p : s->pos) for (int c = 0; c < 3; ++c) {      // the bits, as the tool compares them: -0 is not 0
            const double v = std::rint(p[c] * 100);
            stamp.append(reinterpret_cast<const char*>(&v), sizeof(v));
        }
        if (m_stamps.insert(std::hash<std::string>{}(stamp)).second) m_skeletons.push_back({archive, at, s});
    }
    void AddTable(int archive, size_t at, Bytes rest) {
        const size_t size = (std::min)(size_t(U32(rest, 4)) + 8, rest.size()), pool = U32(rest, 8);
        if (pool <= 0x20 || pool >= size || size >= (size_t(8) << 20) || rest.substr(pool, 13) != Bytes("InstanceInfo\0", 13)) return;
        const Bytes t = rest.substr(0, size);
        for (size_t n = t.find("_1p.nud"); n != Bytes::npos; n = t.find("_1p.nud", n + 1)) {     // "xyz/xyz_upb_1p.nud"
            if (n < 11 || (t.substr(n - 4, 4) != "_upb" && t.substr(n - 4, 4) != "_lob") || t[n - 8] != '/') continue;
            const Bytes code = t.substr(n - 7, 3);
            if (t.substr(n - 11, 3) != code || !std::all_of(code.begin(), code.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); })) continue;
            m_tables.emplace(std::string(code), Place{archive, at, size});
            return;
        }
    }
    Costume FromTable(const std::string& code, int outfit);

    const Callbacks& m_call;
    std::string m_paths[kArchives];
    std::unique_ptr<Archive> m_open[kArchives];
    std::vector<Model> m_models;                               // in archive order
    std::unordered_map<std::string, Place> m_byName;           // the first of each name
    std::unordered_map<uint32_t, std::vector<Spot>> m_textures;
    std::map<std::string, Place> m_tables;
    std::vector<size_t> m_menuSets;                            // the first texture sets of archive 7
    std::vector<size_t> m_skeletonsAt[kArchives];
    std::vector<Placed> m_skeletons;                           // every distinct one with the body bones
    std::unordered_set<size_t> m_stamps;
    std::vector<std::pair<Place, KeySet>> m_bases;
    std::map<std::tuple<int, size_t, int>, std::unique_ptr<Picture>> m_decoded;
};

Costume Game::FromTable(const std::string& code, int outfit) {
    Costume out;
    const bool swim = outfit == kSwim;
    const auto found = m_tables.find(code);
    if (found == m_tables.end()) return out;
    const Place table = found->second;
    std::vector<const Model*> pack;
    for (const Model& m : m_models) if (m.where.archive == table.archive) pack.push_back(&m);
    const Node root = ParseTable(Data(table));
    auto file = [](const Node& group) {
        const std::string* name = group.Attr("Filename");
        if (!name) Bad("item without a file");
        const std::string f = name->substr(name->rfind('/') + 1);      // no slash: npos + 1 = 0
        return f.substr(0, f.rfind('.'));
    };
    // where the pack starts among the archive's models: the models that do carry their file's name vote
    std::vector<std::pair<int, int>> votes;
    for (const Node& item : root.kids) for (const Node& section : item.kids) if (section.name == "Model") for (const Node& group : section.kids) {
        const std::string* mi = group.Attr("mi");
        if (!mi) continue;
        const std::string name = file(group);
        const auto named = m_byName.find(name);
        if (named == m_byName.end() || named->second.archive != table.archive) continue;
        for (size_t k = 0; k < pack.size(); ++k) {
            if (std::find(pack[k]->names.begin(), pack[k]->names.end(), name) == pack[k]->names.end()) continue;
            const int start = int(k) - std::stoi(*mi);
            const auto it = std::find_if(votes.begin(), votes.end(), [&](const auto& v) { return v.first == start; });
            if (it == votes.end()) votes.emplace_back(start, 1); else ++it->second;
        }
    }
    if (votes.empty()) return out;
    const int start = std::max_element(votes.begin(), votes.end(), [](const auto& a, const auto& b) { return a.second < b.second; })->first;
    // `bi` counts the skeletons of the fighter's pack, which starts after the item table before it; `bci` counts,
    // from 1, those of the shared pack in archive 17
    size_t before = 0;
    for (const auto& [other, t] : m_tables) if (t.archive == table.archive && t.at < table.at) before = (std::max)(before, t.at);
    const auto& own = m_skeletonsAt[table.archive];
    const auto& common = m_skeletonsAt[17];
    const size_t first = size_t(std::lower_bound(own.begin(), own.end(), before) - own.begin());
    std::vector<std::string> wear;                             // the labels worn in place of the first costume's body
    if (swim) wear = {"_opi_dlc_mizugi"};
    else if (outfit > 0) {
        const std::vector<Outfit> list = OutfitsOf(root, code);
        if (size_t(outfit) > list.size()) return out;
        wear = {list[size_t(outfit) - 1].upper};
        if (!list[size_t(outfit) - 1].lower.empty()) wear.push_back(list[size_t(outfit) - 1].lower);
    }
    std::vector<const Node*> worn;
    std::set<std::string> labels;
    for (const Node& item : root.kids) {
        const auto data = std::find_if(item.kids.begin(), item.kids.end(), [](const Node& k) { return k.name == "Data"; });
        if (data == item.kids.end()) continue;
        const std::string *type = data->Attr("EquipType"), *technique = data->Attr("Technique"), *label = item.Attr("label");
        if (!type || *type != kDefaultCostume || !label) continue;
        if (technique && *technique != kOwnEffect) continue;   // an item for one move
        if (Has(*label, "kaz_tg2_") || Has(*label, "EvilHorn") || Has(*label, "exp_ExtraParts") || Has(*label, "exp_1p_all")) continue;
        if (!wear.empty() && (Has(*label, "_upb_") || Has(*label, "_lob_"))) continue;
        if (swim && Has(*label, "_exp_")) continue;            // nor a weapon in the pool
        worn.push_back(&item);
        labels.insert(*label);
    }
    for (const std::string& suit : wear) {                     // the swimsuit by its label's end, an outfit's item by its whole label
        const auto item = std::find_if(root.kids.begin(), root.kids.end(), [&](const Node& k) { const std::string* l = k.Attr("label"); return l && (swim ? l->ends_with(suit) : *l == suit); });
        if (item == root.kids.end()) return Costume{};
        worn.push_back(&*item);
        labels.insert(*item->Attr("label"));
    }
    for (const Node* item : worn) {
        const Node *a = nullptr, *b = nullptr;                 // the model list, and the one used beside certain other items
        bool second = false;
        for (const Node& k : item->kids) {
            if (k.name == "Model") {
                const std::string* section = k.Attr("section");
                if (section && *section == "A") a = &k;
                if (section && *section == "B") b = &k;
            } else if (k.name == "ModelBConditions")
                for (const Node& c : k.kids) if (const std::string* name = c.Attr("Name")) second |= labels.count(*name) > 0;
        }
        const Node* groups = b && !b->kids.empty() && second ? b : a;
        if (!groups) continue;
        for (const Node& group : groups->kids) {
            const std::string *mi = group.Attr("mi"), *bi = group.Attr("bi"), *bci = group.Attr("bci");
            const int k = mi ? start + std::stoi(*mi) : -1;
            if (group.Attr("ei") || k < 0 || k >= int(pack.size()) || file(group) == "dvj_exp_1pwing") continue;      // `ei`: a glow effect
            Part part{file(group), pack[size_t(k)]->where};
            if (std::find(out.parts.begin(), out.parts.end(), part) != out.parts.end()) continue;
            const int shared = bci ? std::stoi(*bci) : 0;
            if (shared > 0 && size_t(shared) <= common.size()) out.skeletons[part.file] = {17, common[size_t(shared) - 1]};
            else if (bi && first + size_t(std::stoi(*bi)) < own.size()) out.skeletons[part.file] = {table.archive, own[first + size_t(std::stoi(*bi))]};
            out.parts.push_back(std::move(part));
        }
    }
    return out;
}

// The skeleton of a part: the one the item table names when it fits, else the one its vertices fit best (avatars.py
// skeleton_of). The score is the mean distance in mm of a vertex to its strongest bone.
Fit Game::SkeletonOf(const std::vector<Object>& objects, const SkelPlace* exact) {
    std::map<int, std::vector<V3>> extra;                      // the vertices on each bone past the body's
    std::vector<std::pair<V3, int>> all;
    size_t count = 0;
    int need = INT_MIN;
    for (const Object& o : objects) for (const Poly& p : o.polys) for (size_t v = 0; v < p.pos.size(); ++v) {
        const auto& w = p.wts[v];
        const int top = p.bones[v][size_t(std::max_element(w.begin(), w.end()) - w.begin())];
        all.emplace_back(p.pos[v], top);
        if (top >= kBodyBones) { extra[top].push_back(p.pos[v]); ++count; }
        for (size_t c = 0; c < 4; ++c) if (w[c] > 0) need = (std::max)(need, p.bones[v][c]);
    }
    if (all.empty() || need == INT_MIN) Bad("a part without bound vertices");
    Fit best;
    auto look = [&](int archive, size_t at, const SkelPtr& s) {
        const int n = s->Count();
        if (n <= need) return;
        double score = 0;
        if (extra.empty()) {
            for (const auto& [v, top] : all) score += Len(v - s->World(top));
            score /= double(all.size());
        } else {
            for (const auto& [k, points] : extra) {
                const V3 a = s->World(k);
                std::vector<V3> ends;                          // the bone's line: to each child, or as far again past a last bone
                for (int c = 0; c < n; ++c) if (s->parent[size_t(c)] == k) ends.push_back(s->World(c));
                if (const int q = s->parent[size_t(k)]; ends.empty() && q >= 0) ends.push_back(a + (a - s->World(q)));
                for (V3 v : points) {
                    double near = Len(v - a);
                    for (V3 e : ends) {
                        const V3 ab = e - a;
                        const double length = Dot(ab, ab);
                        if (length > 1e-6) near = (std::min)(near, Len(v - (a + ab * std::clamp(Dot(v - a, ab) / length, 0.0, 1.0))));
                    }
                    score += near;
                }
                if (best.skel && score / double(count) > best.score) break;
            }
            score /= double(count);
        }
        if (!best.skel || score < best.score) best = {score, archive, at, s, extra.empty() ? 0 : score};
    };
    if (exact) {                                               // the others are still looked at when it fits badly (Feng's trousers)
        look(exact->first, exact->second, LoadSkeleton(exact->first, exact->second));
        if (best.skel && best.extra <= 2 * kExtraFit) return best;
    }
    for (const Placed& p : m_skeletons) look(p.archive, p.at, p.skel);
    if (!best.skel) Bad("no skeleton has enough bones");
    return best;
}

// ---- materials
struct Material {
    std::vector<uint32_t> textures;
    enum { Opaque, Mask, Blend } alpha = Opaque;
    double cutoff = 0;
    bool twoSided = false, clamp[2] = {};
    std::vector<double> tint;
    std::shared_ptr<Picture> image, normal, spec;
};
Material ReadMaterial(Bytes d, size_t at, size_t names) {
    Material m;
    const int src = U16(d, at + 8), count = U16(d, at + 10), test = U8(d, at + 14);
    for (int k = 0; k < (std::min)(count, 16); ++k) m.textures.push_back(U32(d, at + 0x20 + size_t(k) * 0x18));
    m.alpha = test ? Material::Mask : src ? Material::Blend : Material::Opaque;
    m.cutoff = U16(d, at + 16) / 255.0;
    m.twoSided = U16(d, at + 18) == 0;
    for (size_t c = 0; c < 2; ++c) m.clamp[c] = count > 0 && U8(d, at + 0x2C + c) == 2;
    size_t q = at + 0x20 + size_t(count) * 0x18;
    for (int guard = 0; guard < 256; ++guard) {
        const uint32_t size = U32(d, q), n = U32(d, q + 8) & 0xFF;
        if (CStr(d, names + U32(d, q + 4)) == "NU_vReg_04") {
            m.tint.clear();
            for (uint32_t k = 0; k < n; ++k) m.tint.push_back(F32(d, q + 0x10 + size_t(k) * 4));
        }
        if (!size) break;
        q += size;
    }
    return m;
}
uint8_t Byte(double v) { return uint8_t(std::clamp(v, 0.0, 255.0)); }

void Paint(Game& game, Material& m, const Place& near) {
    // the colour map with the cloth tint multiplied in, where the fourth texture is red and not green
    if (const Picture* color = m.textures.empty() ? nullptr : game.Texture(m.textures[0], near)) {
        m.image = std::make_shared<Picture>(*color);
        Picture& img = *m.image;
        if (m.tint.size() >= 3 && m.tint[0] + m.tint[1] + m.tint[2] > 0 && m.textures.size() > 3)
            if (const Picture* where = game.Texture(m.textures[3], near)) {
                const Picture mask = Resize(*where, img.w, img.h, false);
                for (size_t i = 0; i < img.px.size(); i += 4) {
                    const double t = mask.px[i] / 255.0 * (1 - mask.px[i + 1] / 255.0);
                    for (size_t c = 0; c < 3; ++c) img.px[i + c] = Byte(img.px[i + c] * (1 + t * (m.tint[c] - 1)));
                }
            }
        if (m.alpha == Material::Opaque) for (size_t i = 3; i < img.px.size(); i += 4) img.px[i] = 255;
    }
    // the normal map (x in alpha, y in green) and strength / roughness / mirroring from the game's specular map
    if (m.textures.size() < 3 || m.alpha != Material::Opaque) return;
    const Picture *bumps = game.Texture(m.textures[1], near), *shine = game.Texture(m.textures[2], near);
    if (!bumps || !shine) return;
    for (size_t i = 0; i < bumps->px.size(); i += 4) if (bumps->px[i] > 8 || bumps->px[i + 2] > 8) return;       // not in that packing
    m.normal = std::make_shared<Picture>(Blank(bumps->w, bumps->h, 3));
    for (size_t i = 0, o = 0; i < bumps->px.size(); i += 4, o += 3) {
        const double x = bumps->px[i + 3] / 127.5 - 1, y = bumps->px[i + 1] / 127.5 - 1, z = std::sqrt(std::clamp(1 - x * x - y * y, 0.0, 1.0));
        m.normal->px[o] = Byte(x * 127.5 + 127.5); m.normal->px[o + 1] = Byte(y * 127.5 + 127.5); m.normal->px[o + 2] = Byte(z * 127.5 + 127.5);
    }
    // in the alpha, the kind of fine detail (lounge_detail.h): 0 skin, 128 cloth, 255 hard; a guess from the maps
    m.spec = std::make_shared<Picture>(Blank(shine->w, shine->h, m.image ? 4 : 3));
    Picture small;
    if (m.image) {
        Picture rgb = Blank(m.image->w, m.image->h, 3);
        for (size_t i = 0, o = 0; i < m.image->px.size(); i += 4, o += 3) std::memcpy(&rgb.px[o], &m.image->px[i], 3);
        small = Resize(rgb, shine->w, shine->h, true);
    }
    const size_t texels = size_t(shine->w) * size_t(shine->h);
    for (size_t k = 0; k < texels; ++k) {
        const uint8_t* in = &shine->px[k * 4];
        uint8_t* out = &m.spec->px[k * size_t(m.spec->channels)];
        out[0] = in[0]; out[1] = Byte((1 - 0.7 * (in[3] / 255.0)) * 255); out[2] = in[1];
        if (!m.image) continue;
        const double r = small.px[k * 3] / 255.0, g = small.px[k * 3 + 1] / 255.0, b = small.px[k * 3 + 2] / 255.0;
        const double high = (std::max)({r, g, b}), low = (std::min)({r, g, b}), sat = (high - low) / (std::max)(high, 1e-6);
        double hue = std::atan2(std::sqrt(3.0) * (g - b), 2 * r - g - b) * (180 / kPi);
        if (hue < 0) hue += 360;
        const bool hard = out[2] > 64 || out[0] > 115;
        out[3] = hard ? 255 : (hue < 45 || hue > 350) && sat > 0.15 && sat < 0.7 && high > 0.25 ? 0 : 128;
    }
}

// ---- the skin a costume leaves open (avatars.py bare_skin)
struct CloudGrid {                                             // is a point of the cloud within `reach`?
    CloudGrid(const std::vector<V3>& cloud, double r) : points(cloud), reach(r) {
        for (size_t i = 0; i < points.size(); ++i) cells[Cell(points[i])].push_back(i);
    }
    Key3 Cell(V3 p) const { return {int64_t(std::floor(p.x / reach)), int64_t(std::floor(p.y / reach)), int64_t(std::floor(p.z / reach))}; }
    bool Near(V3 p) const {
        const Key3 c = Cell(p);
        for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) for (int z = -1; z <= 1; ++z)
            if (const auto it = cells.find({c.x + x, c.y + y, c.z + z}); it != cells.end())
                for (size_t i : it->second) if (const V3 d = points[i] - p; Dot(d, d) < reach * reach) return true;
        return false;
    }
    const std::vector<V3>& points;
    double reach;
    std::unordered_map<Key3, std::vector<size_t>, KeyHash> cells;
};
struct Tri { V3 a, e1, e2, low, high; };
// does the ray from `inside` under the point along its normal meet a triangle within `reach` of it?
bool Covered(V3 point, V3 normal, const std::vector<Tri>& tris, double reach, double inside) {
    const V3 o = point - normal * inside;
    const double box = reach + inside;
    for (const Tri& t : tris) {
        if (!(t.high.x > o.x - box && t.low.x < o.x + box && t.high.y > o.y - box && t.low.y < o.y + box && t.high.z > o.z - box && t.low.z < o.z + box)) continue;
        const V3 h = Cross(normal, t.e2);
        const double det = Dot(t.e1, h);
        if (!(std::fabs(det) > 1e-9)) continue;
        const V3 t0 = o - t.a, q = Cross(t0, t.e1);
        const double u = Dot(t0, h) / det, v = Dot(q, normal) / det, along = Dot(t.e2, q) / det;
        if (u >= -1e-4 && v >= -1e-4 && u + v <= 1.0001 && along >= 0 && along <= box) return true;
    }
    return false;
}
std::map<const Poly*, Tris> BareSkin(const std::vector<Object>& base, const std::vector<const std::vector<Object>*>& costume) {
    std::map<const Poly*, Tris> out;
    std::vector<V3> cloud;
    std::vector<Tri> tris;
    for (const auto* objects : costume) for (const Object& o : *objects) for (const Poly& p : o.polys) {
        if (p.tris.empty()) continue;
        cloud.insert(cloud.end(), p.pos.begin(), p.pos.end());
        for (const auto& t : p.tris) {
            const V3 a = p.pos[t[0]], b = p.pos[t[1]], c = p.pos[t[2]];
            Tri tri{a, b - a, c - a, {}, {}};
            for (int i = 0; i < 3; ++i) { tri.low[i] = (std::min)({a[i], b[i], c[i]}); tri.high[i] = (std::max)({a[i], b[i], c[i]}); }
            tris.push_back(tri);
        }
    }
    if (cloud.empty()) return out;
    KeySet keys;
    for (V3 v : cloud) keys.insert(KeyOf(v));
    const CloudGrid grid(cloud, 15.0);
    for (const char* prefix : {"ude", "asi", "kubi", "hara"}) {
        const Object* full = nullptr;                          // the fullest cut of the limb
        size_t most = 0;
        for (const Object& o : base) {
            if (o.name.rfind(prefix, 0) != 0 || o.polys.empty()) continue;
            size_t n = 0;
            for (const Poly& p : o.polys) n += p.pos.size();
            if (!full || n > most) { full = &o; most = n; }
        }
        if (!full) continue;
        for (const Poly& p : full->polys) {
            const size_t n = p.pos.size();
            std::vector<char> hidden(n), joins(n);
            for (size_t v = 0; v < n; ++v) {
                joins[v] = hidden[v] = keys.count(KeyOf(p.pos[v])) || grid.Near(p.pos[v]);
                if (!hidden[v]) hidden[v] = Covered(p.pos[v], p.nrm[v] * (1 / (std::max)(Len(p.nrm[v]), 1e-9)), tris, 80.0, 40.0);
            }
            std::vector<size_t> keep;
            for (size_t t = 0; t < p.tris.size(); ++t) if (const auto& c = p.tris[t]; !(hidden[c[0]] && hidden[c[1]] && hidden[c[2]])) keep.push_back(t);
            if (keep.size() < 24) continue;
            // connected patches, joined through the vertices that share a position
            std::unordered_map<Key3, size_t, KeyHash> place;
            std::vector<size_t> vertex, parent;
            for (V3 v : p.pos) vertex.push_back(place.emplace(KeyOf(v), place.size()).first->second);
            for (size_t i = 0; i < place.size(); ++i) parent.push_back(i);
            auto find = [&](size_t x) { while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; } return x; };
            for (size_t t : keep) for (size_t c = 1; c < 3; ++c) {
                const size_t a = find(vertex[p.tris[t][0]]), b = find(vertex[p.tris[t][c]]);
                parent[b] = a;
            }
            struct Patch { size_t triangles = 0, joined = 0; };
            std::unordered_map<size_t, Patch> patches;
            for (size_t t : keep) {
                Patch& patch = patches[find(vertex[p.tris[t][0]])];
                ++patch.triangles;
                for (uint32_t c : p.tris[t]) patch.joined += joins[c] ? 1 : 0;
            }
            Tris good;
            for (size_t t : keep) if (const Patch& patch = patches[find(vertex[p.tris[t][0]])]; patch.triangles >= 24 && patch.joined >= 3) good.push_back(p.tris[t]);
            if (!good.empty()) out[&p] = std::move(good);
        }
    }
    return out;
}

// ---- a fighter's pieces
struct Piece : Poly {
    std::shared_ptr<Material> look;
    std::tuple<int, size_t, uint32_t> key;                     // the model's place and the material's offset in it
    SkelPtr skel;
    bool trusted = true;
    std::string part;
    std::shared_ptr<std::vector<int>> joint;
};

// Angel's wings are spread in the bind pose; each is folded on its own bones (avatars.py fold_wings: an estimate)
void FoldWings(std::vector<Piece>& pieces) {
    std::map<const Skeleton*, std::vector<Mat>> posed;
    constexpr double degree = kPi / 180;
    for (Piece& p : pieces) {
        if (!Has(p.part, "wing")) continue;
        const Skeleton& s = *p.skel;
        auto& mats = posed[&s];
        if (mats.empty()) {
            mats.resize(size_t(s.Count()));
            for (int k = kBodyBones; k < s.Count(); ++k) {
                const int q = s.parent[size_t(k)];
                const std::string& name = s.names[size_t(k)];
                const V3 at = s.World(k);
                const double side = at.x > 0 ? 1 : -1;
                Mat m = q >= kBodyBones ? mats[size_t(q)] : Mat{}, turn;
                bool turned = true;
                if (q < kBodyBones && Has(name, "wing")) turn = About(Cross({0, 0, -1}, {0, 1, 0}), -15 * degree) * AboutY(side * 20 * degree);
                else if (name.size() >= 3 && name.compare(name.size() - 3, 3, "2nd") == 0 && k + 1 < s.Count() && s.parent[size_t(k) + 1] == k) {
                    V3 along = s.World(k + 1) - at;
                    along.y = 0;
                    turn = AboutY(side * 45 * degree);
                    turn = About(Cross(turn.Turn(along), {0, 1, 0}), -60 * degree) * turn;
                } else turned = false;
                if (turned) { turn.t = at - turn.Turn(at); m = m * turn; }
                mats[size_t(k)] = m;
            }
        }
        for (size_t v = 0; v < p.pos.size(); ++v) {
            V3 pos, nrm;
            double total = 0;
            for (size_t c = 0; c < 4; ++c) {
                const Mat& m = mats[size_t(std::clamp(p.bones[v][c], 0, s.Count() - 1))];
                pos = pos + m.Move(p.pos[v]) * p.wts[v][c];
                nrm = nrm + m.Turn(p.nrm[v]) * p.wts[v][c];
                total += p.wts[v][c];
            }
            pos = pos * (1 / (std::max)(total, 1e-9));
            nrm = nrm * (1 / (std::max)(Len(nrm), 1e-9));
            for (int c = 0; c < 3; ++c) { p.pos[v][c] = float(pos[c]); p.nrm[v][c] = float(nrm[c]); }
        }
    }
}

std::vector<Piece> Assemble(Game& game, const std::string& code, int outfit, SkelPtr& body) {
    const Costume costume = game.FirstCostume(code, outfit);
    struct Loaded { std::vector<Object> objects; Place where; std::string part; bool skin = false; };
    std::vector<Loaded> loaded;
    for (const Part& part : costume.parts) {
        Loaded l{ParseModel(game.Data(part.where)), part.where, part.file};
        std::erase_if(l.objects, [](const Object& o) {         // meshes for the cloth simulation, never drawn
            for (const char* hidden : {"nondisplay", "_Dummy", "_dummy", "_sim_", "_Calc"}) if (Has(o.name, hidden)) return true;
            return false;
        });
        loaded.push_back(std::move(l));
    }
    // the face is in the fighter's base body; animals and robots share no seam with any base and have none
    std::vector<const std::vector<Object>*> all, seams;
    for (const Loaded& l : loaded) { all.push_back(&l.objects); if (!Has(l.part, "_fac_")) seams.push_back(&l.objects); }
    size_t shared = 0;
    const Place where = game.BaseOf(seams, shared);
    if (shared) {
        const std::vector<Object> base = ParseModel(game.Data(where));
        body = game.BodyAfter(where);
        const auto skin = BareSkin(base, all);
        Loaded face{{}, where, ""}, bare{{}, where, "", true};
        for (const Object& o : base) {
            if (o.name.rfind("cha:kao", 0) == 0) face.objects.push_back(o);
            Object some{o.name, {}};
            for (const Poly& p : o.polys) if (const auto it = skin.find(&p); it != skin.end()) { some.polys.push_back(p); some.polys.back().tris = it->second; }
            if (!some.polys.empty()) bare.objects.push_back(std::move(some));
        }
        loaded.push_back(std::move(face));
        if (!bare.objects.empty()) loaded.push_back(std::move(bare));
    }
    // a part without bone weights is placed by an offset that was not found: glasses go in front of the eyes, where
    // other fighters' glasses sit; anything else is left out
    for (size_t i = 0; i < costume.parts.size(); ++i) for (Object& o : loaded[i].objects) for (Poly& p : o.polys) {
        bool loose = !p.pos.empty();
        for (size_t v = 0; loose && v < p.pos.size(); ++v) for (size_t c = 0; c < 4; ++c) if (p.wts[v][c] > 0 && p.bones[v][c] >= 0) loose = false;
        if (!loose) continue;
        if (body && Has(loaded[i].part, "_meg")) {
            const V3 at = (body->World(kEyes[0]) + body->World(kEyes[1])) * 0.5 + V3{0, -3, 25};
            for (size_t v = 0; v < p.pos.size(); ++v) { p.pos[v] = p.pos[v] + at; p.bones[v] = {kHead, 0, 0, 0}; p.wts[v] = {1, 0, 0, 0}; }
        } else p.tris.clear();
    }
    std::vector<Piece> pieces;
    for (Loaded& l : loaded) {
        game.Wait();
        const auto named = costume.skeletons.find(l.part);
        const SkelPlace* exact = named == costume.skeletons.end() ? nullptr : &named->second;
        SkelPtr skel = body;
        bool trusted = true;
        if (!l.skin) {
            const Fit fit = game.SkeletonOf(l.objects, exact);
            skel = fit.skel;
            trusted = fit.extra <= kExtraFit || (exact && fit.archive == exact->first && fit.at == exact->second);
        }
        if (!body) body = skel;
        const Bytes d = game.Data(l.where);
        std::map<uint32_t, std::shared_ptr<Material>> materials;
        for (Object& o : l.objects) for (Poly& p : o.polys) {
            if (p.tris.empty()) continue;
            auto& m = materials[p.material];
            if (!m) { m = std::make_shared<Material>(ReadMaterial(d, p.material, NamesStart(d))); Paint(game, *m, l.where); }
            Piece piece;
            static_cast<Poly&>(piece) = std::move(p);
            piece.look = m; piece.key = {l.where.archive, l.where.at, piece.material};
            piece.skel = skel; piece.trusted = trusted; piece.part = l.part;
            pieces.push_back(std::move(piece));
        }
    }
    if (pieces.empty()) Bad("nothing to draw");
    FoldWings(pieces);
    return pieces;
}

// ---- the rig (avatars.py rig): which joint of the lounge's palette moves each bone
struct Main { const char* name; int parent; };
constexpr Main kMain[] = {
    {"HARA_ROT1", -1}, {"MUNE1_jnt", 0}, {"MUNE2_jnt", 1}, {"KOSHI_jnt", 0}, {"KUBI_jnt", 2}, {"ATAMA_jnt", 4},
    {"SAKOTSU_R_jnt", 2}, {"KATA_R_jnt", 6}, {"UDE_R_jnt", 7}, {"TE_R_jnt", 8}, {"SAKOTSU_L_jnt", 2}, {"KATA_L_jnt", 10}, {"UDE_L_jnt", 11}, {"TE_L_jnt", 12},
    {"MOMO_R_jnt", 3}, {"HIZA_R_jnt", 14}, {"ASHI_R_jnt", 15}, {"TSUMASAKI_R_jnt", 16}, {"MOMO_L_jnt", 3}, {"HIZA_L_jnt", 18}, {"ASHI_L_jnt", 19}, {"TSUMASAKI_L_jnt", 20}};
constexpr int kMains = int(sizeof(kMain) / sizeof(kMain[0])), kHara = 0, kKoshi = 3, kKubi = 4, kAtama = 5;
int MainOf(const std::string& name) { for (int k = 0; k < kMains; ++k) if (name == kMain[k].name) return k; return -1; }
// a helper bone's name stem -> the main bone it follows
const std::map<std::string, std::string> kFollow = {
    {"KATA", "KATA"}, {"UDE", "UDE"}, {"HIJI", "UDE"}, {"MOMO", "MOMO"}, {"SUNE", "HIZA"}, {"HIZA", "HIZA"}, {"HIP", "MOMO"}, {"KENKO", "SAKOTSU"},
    {"SAKOTSU", "SAKOTSU"}, {"MUNE", "MUNE2"}, {"KATABACK", "MUNE2"}, {"ude", "UDE"}, {"hiji", "UDE"}, {"kata", "KATA"}, {"hiza", "HIZA"},
    {"momo", "MOMO"}, {"fukura", "HIZA"}, {"KUBI", "KUBI"}, {"ATAMA", "ATAMA"}};
struct Joint { std::string kind; int parent; V3 pivot, tip; bool hasTip = false; int bone = -1; };

std::vector<int> MainOfBody(const std::vector<std::string>& names, const std::vector<int>& parents) {
    const std::set<std::string> have(names.begin(), names.end());
    std::vector<int> out;
    for (size_t k = 0; k < names.size(); ++k) {                // parents come first
        int main = MainOf(names[k]);
        if (main < 0) {
            std::string stem = names[k], upper = names[k] + "_";
            for (size_t at; (at = stem.find("slide_")) != std::string::npos;) stem.erase(at, 6);
            stem = stem.substr(0, stem.find('_'));
            for (char& c : upper) if (c >= 'a' && c <= 'z') c = char(c - 32);
            const char* side = Has(upper, "_R_") ? "_R_" : Has(upper, "_L_") ? "_L_" : "_";
            if (const auto f = kFollow.find(stem); f != kFollow.end())
                for (const std::string& name : {f->second + side + "jnt", f->second + "_jnt"}) if (main < 0 && have.count(name)) main = MainOf(name);
        }
        if (main < 0) main = parents[k] >= 0 ? out[size_t(parents[k])] : 0;
        out.push_back(main);
    }
    return out;
}
int NearestMain(const std::vector<V3>& pivots, V3 point) {
    double best = 1e30;
    int main = 0;
    for (int k = 0; k < kMains; ++k) {
        const V3 a = pivots[size_t(k)];
        std::vector<V3> ends;
        for (int c = 0; c < kMains; ++c) if (kMain[c].parent == k) ends.push_back(pivots[size_t(c)]);
        if (ends.empty()) ends.push_back(a);
        for (V3 e : ends) {
            const V3 ab = e - a;
            const double length = Dot(ab, ab), t = length > 1e-6 ? std::clamp(Dot(point - a, ab) / length, 0.0, 1.0) : 0;
            if (const double d = Len(point - (a + ab * t)); d < best) { best = d; main = k; }
        }
    }
    return main;
}

std::vector<Joint> Rig(std::vector<Piece>& pieces, const Skeleton& body) {
    std::vector<std::string> names;
    for (const auto& n : body.names) names.push_back(Short(n));
    std::map<std::string, int> at;
    for (size_t k = 0; k < names.size(); ++k) at[names[k]] = int(k);
    std::vector<int> mainOf = MainOfBody(names, body.parent);
    std::vector<V3> pivots;
    std::vector<Joint> palette;
    for (const Main& m : kMain) {                              // a joint the skeleton lacks sits on its parent
        const auto it = std::find(names.begin(), names.end(), m.name);
        pivots.push_back(it != names.end() ? body.World(int(it - names.begin())) : m.parent >= 0 ? pivots[size_t(m.parent)] : V3{});
        palette.push_back({"main", m.parent, pivots.back(), {}});
    }
    std::set<int> used;
    for (const Piece& p : pieces) if (p.skel->Count() >= kBodyBones)
        for (size_t v = 0; v < p.pos.size(); ++v) for (size_t c = 0; c < 4; ++c) if (p.wts[v][c] > 0 && p.bones[v][c] < kBodyBones) used.insert(p.bones[v][c]);
    std::vector<std::string> fingers;
    for (const char* side : {"_R", "_L"}) for (const char* f : {"OYA", "HITO", "NAKA", "KUSU", "KO"}) for (const char* n : {"3", "2", "1"}) fingers.push_back(std::string(f) + n + side);
    const std::set<std::string> isFinger(fingers.begin(), fingers.end());
    if (std::all_of(fingers.begin(), fingers.end(), [&](const auto& f) { return at.count(f) > 0; }) && std::any_of(fingers.begin(), fingers.end(), [&](const auto& f) { return used.count(at[f]) > 0; }))
        for (const auto& f : fingers) {
            const int k = at[f], q = body.parent[size_t(k)];
            if (q < 0) Bad("a finger without a hand");
            int parent = mainOf[size_t(q)];
            if (isFinger.count(names[size_t(q)])) {
                const auto j = std::find_if(palette.begin(), palette.end(), [&](const Joint& other) { return other.bone == q; });
                if (j == palette.end()) Bad("a finger out of order");
                parent = int(j - palette.begin());
            }
            int child = -1;
            for (int c = 0; c < body.Count() && child < 0; ++c) if (body.parent[size_t(c)] == k && isFinger.count(names[size_t(c)])) child = c;
            const V3 here = body.World(k), tip = child >= 0 ? body.World(child) : here + (here - body.World(q));
            palette.push_back({"finger", parent, here, tip, true, k});
            mainOf[size_t(k)] = int(palette.size()) - 1;
        }
    for (const char* lid : {"L_UwaMabuta_Joint", "R_UwaMabuta_Joint"})      // the joint sits inside the eye: the lid turns about it
        if (const auto it = at.find(lid); it != at.end() && used.count(it->second)) {
            const V3 here = body.World(it->second);
            palette.push_back({"lid", kAtama, here, here + V3{0, 0, 10}, true});
            mainOf[size_t(it->second)] = int(palette.size()) - 1;
        }
    const double neck = pivots[size_t(kKubi)].y;
    std::map<const Skeleton*, std::shared_ptr<std::vector<int>>> seen;
    for (Piece& piece : pieces) {
        const SkelPtr skel = piece.skel;
        if (const auto it = seen.find(skel.get()); it != seen.end()) { piece.joint = it->second; continue; }
        const int n = skel->Count();
        const auto& parent = skel->parent;
        seen[skel.get()] = piece.joint = std::make_shared<std::vector<int>>();
        auto& joint = *piece.joint;
        for (int k = 0; k < (std::max)(n, kBodyBones); ++k) joint.push_back(size_t(k) < mainOf.size() ? mainOf[size_t(k)] : 0);
        std::vector<std::vector<int>> children{size_t(n)};
        for (int k = kBodyBones; k < n; ++k) if (parent[size_t(k)] >= 0) children[size_t(parent[size_t(k)])].push_back(k);
        std::vector<const Piece*> mine;
        for (const Piece& q : pieces) if (q.skel == skel) mine.push_back(&q);
        std::vector<char> weighted(size_t(n), 0), decided(size_t(n), 0);
        bool wing = false, trusted = true;
        for (const Piece* q : mine) {
            wing |= Has(q->part, "wing");
            trusted &= q->trusted;
            for (size_t v = 0; v < q->pos.size(); ++v) for (size_t c = 0; c < 4; ++c)
                if (const int b = q->bones[v][c]; q->wts[v][c] > 0 && b >= 0 && b < n) weighted[size_t(b)] = 1;
        }
        auto cloudOf = [&](const std::vector<int>& bones) {    // the vertices that any of the bones moves
            std::vector<char> group(size_t(n), 0);
            for (int b : bones) group[size_t(b)] = 1;
            std::vector<V3> cloud;
            for (const Piece* q : mine) for (size_t v = 0; v < q->pos.size(); ++v) for (size_t c = 0; c < 4; ++c)
                if (const int b = q->bones[v][c]; q->wts[v][c] > 0 && b >= 0 && b < n && group[size_t(b)]) { cloud.push_back(q->pos[v]); break; }
            return cloud;
        };
        auto under = [&](std::vector<int> todo) {
            std::vector<int> group;
            while (!todo.empty()) {
                const int b = todo.back();
                todo.pop_back();
                group.push_back(b);
                todo.insert(todo.end(), children[size_t(b)].begin(), children[size_t(b)].end());
            }
            return group;
        };
        // bone k and all under it as one stiff joint, if any of it comes near the floor
        auto stiff = [&](int k) {
            const std::vector<int> group = under({k});
            for (int b : group) decided[size_t(b)] = 1;
            const std::vector<V3> cloud = cloudOf(group);
            if (cloud.size() < 3 || palette.size() >= size_t(kPalette)) return;
            const V3 low = *std::min_element(cloud.begin(), cloud.end(), [](V3 a, V3 b) { return a.y < b.y; }), root = skel->World(k);
            if (low.y > 900 || Len(low - root) < 250) return;
            palette.push_back({"stiff", joint[size_t(parent[size_t(k)])], root, low, true});
            for (int b : group) joint[size_t(b)] = int(palette.size()) - 1;
        };
        if (!trusted) {                                        // each extra bone goes with the main bone its vertices are nearest to
            for (int k = kBodyBones; k < n; ++k) {
                const std::vector<V3> cloud = cloudOf({k});
                V3 sum;
                for (V3 v : cloud) sum = sum + v;
                joint[size_t(k)] = cloud.empty() ? 0 : NearestMain(pivots, sum * (1.0 / double(cloud.size())));
            }
            continue;
        }
        for (int k = kBodyBones; k < n; ++k) {
            const int q = parent[size_t(k)];
            if (q < 0) { joint[size_t(k)] = 0; continue; }
            // (a bone of a stiff group comes back to the group's joint here, as its parent has it)
            const int on = joint[size_t(k)] = joint[size_t(q)];
            if (decided[size_t(k)] || on >= kMains || palette.size() >= size_t(kPalette)) continue;
            if (wing) { stiff(k); continue; }
            std::vector<int> line{k};
            while (children[size_t(line.back())].size() == 1) line.push_back(children[size_t(line.back())][0]);
            if (line.size() < 2 || std::none_of(line.begin(), line.end(), [&](int b) { return weighted[size_t(b)] != 0; })) continue;
            for (size_t i = 1; i < line.size(); ++i) decided[size_t(line[i])] = 1;
            const V3 root = skel->World(k), tip = skel->World(line.back()), d = tip - root;
            const double length = Len(d);
            if (const auto& crown = children[size_t(line.back())]; !crown.empty()) {     // the stem of a tree that reaches much further
                double far = 0;
                for (V3 v : cloudOf(under(crown))) far = (std::max)(far, Len(v - root));
                if (far > 2 * (std::max)(length, 120.0)) { stiff(k); continue; }
            }
            const std::string name = kMain[on].name, stem = name.substr(0, name.find('_'));
            const bool hair = root.y > neck;
            if (length < (hair ? 150 : 120) || (hair && on != kAtama && on != kKubi)) continue;
            const double down = -d.y / length;
            const bool leg = stem == "MOMO" || stem == "HIZA" || stem == "ASHI" || stem == "TSUMASAKI";
            const char* kind = "hang";
            if ((on == kHara || on == kKoshi) && down > 0.8) kind = "skirt";
            else if (down > (leg ? 0.35 : 0.8) || down < -0.5) continue;      // it hangs already, or stands on its root
            else if (length > (hair ? 1400 : 1100) || (!hair && std::fabs(root.x) < 30 && d.z / length < -0.5 && length > 600)) { stiff(k); continue; }      // a tail
            else if (length > 500 && (stem == "KATA" || stem == "UDE" || stem == "TE")) continue;      // part of the arm
            palette.push_back({kind, on, root, tip, true});
            joint[size_t(k)] = int(palette.size()) - 1;
        }
    }
    return palette;
}

// ---- GLB
std::string Num(double v) { char t[40]; std::snprintf(t, sizeof(t), "%.17g", v); return t; }
std::string List(const std::vector<std::string>& items) {
    std::string out = "[";
    for (size_t i = 0; i < items.size(); ++i) { if (i) out += ','; out += items[i]; }
    return out + "]";
}
V3 Metres(V3 v) { return {v.x * -0.001, v.y * 0.001, v.z * -0.001}; }
std::string Vec(V3 v) { return List({Num(v.x), Num(v.y), Num(v.z)}); }

// One skinned mesh in the bind pose, its pictures, and the palette as the skin's joints (avatars.py write_glb)
std::string Glb(const std::string& code, const std::vector<Piece>& pieces, const std::vector<Joint>& palette) {
    std::string blob;
    std::vector<std::string> views, accessors, images, textures, samplers, materials, prims, nodes;
    auto view = [&](const void* data, size_t size, int target) {
        while (blob.size() % 4) blob += '\0';
        views.push_back("{\"buffer\":0,\"byteOffset\":" + std::to_string(blob.size()) + ",\"byteLength\":" + std::to_string(size) + (target ? ",\"target\":" + std::to_string(target) : "") + "}");
        blob.append(static_cast<const char*>(data), size);
        return std::to_string(views.size() - 1);
    };
    auto accessor = [&](const auto& data, size_t count, const char* type, int component, int target, const std::string& bounds = {}) {
        const std::string v = view(data.data(), data.size() * sizeof(data[0]), target);
        accessors.push_back("{\"bufferView\":" + v + ",\"componentType\":" + std::to_string(component) + ",\"count\":" + std::to_string(count) + ",\"type\":\"" + type + "\"" + bounds + "}");
        return std::to_string(accessors.size() - 1);
    };
    std::map<std::tuple<size_t, size_t, bool, bool>, size_t> stored;
    auto texture = [&](const Picture& full, const bool* clamp) {
        const std::tuple stamp{std::hash<std::string_view>{}({reinterpret_cast<const char*>(full.px.data()), full.px.size()}), full.px.size(), clamp[0], clamp[1]};
        auto it = stored.find(stamp);                          // the same picture under several materials: stored once
        if (it == stored.end()) {
            const double shrink = (std::min)(1.0, 1024.0 / (std::max)(full.w, full.h));
            const std::string png = Png(Resize(full, (std::max)(1, int(std::lround(full.w * shrink))), (std::max)(1, int(std::lround(full.h * shrink))), true));
            images.push_back("{\"bufferView\":" + view(png.data(), png.size(), 0) + ",\"mimeType\":\"image/png\"}");
            const std::string sampler = std::string("{\"wrapS\":") + (clamp[0] ? "33071" : "10497") + ",\"wrapT\":" + (clamp[1] ? "33071" : "10497") + "}";
            const size_t s = size_t(std::find(samplers.begin(), samplers.end(), sampler) - samplers.begin());
            if (s == samplers.size()) samplers.push_back(sampler);
            textures.push_back("{\"source\":" + std::to_string(images.size() - 1) + ",\"sampler\":" + std::to_string(s) + "}");
            it = stored.emplace(stamp, textures.size() - 1).first;
        }
        return "{\"index\":" + std::to_string(it->second) + "}";
    };
    std::map<std::tuple<int, size_t, uint32_t>, size_t> materialOf;
    for (const Piece& p : pieces) {
        if (materialOf.count(p.key)) continue;
        const Material& m = *p.look;
        std::string pbr = "\"metallicFactor\":0.0,\"roughnessFactor\":0.75", rest;
        char t[32];
        if (m.alpha == Material::Mask) {
            std::snprintf(t, sizeof(t), "%.3f", (std::min)(m.cutoff, 0.6));
            rest += std::string(",\"alphaMode\":\"MASK\",\"alphaCutoff\":") + t;
        } else if (m.alpha == Material::Blend) rest += ",\"alphaMode\":\"BLEND\"";
        if (m.image) pbr += ",\"baseColorTexture\":" + texture(*m.image, m.clamp);
        if (m.normal && m.spec) {
            rest += ",\"normalTexture\":" + texture(*m.normal, m.clamp);
            pbr += ",\"metallicRoughnessTexture\":" + texture(*m.spec, m.clamp);
            double area = 0, flat = 0;                         // mm of surface to one repeat of the texture: how often the fine detail repeats
            for (const Piece& q : pieces) if (q.key == p.key) for (const auto& c : q.tris) {
                area += Len(Cross(q.pos[c[1]] - q.pos[c[0]], q.pos[c[2]] - q.pos[c[0]]));
                const auto &ta = q.uv[c[0]], &tb = q.uv[c[1]], &tc = q.uv[c[2]];
                flat += std::fabs((double(tb[0]) - ta[0]) * (double(tc[1]) - ta[1]) - (double(tb[1]) - ta[1]) * (double(tc[0]) - ta[0]));
            }
            if (m.image && flat > 1e-9) {
                std::snprintf(t, sizeof(t), "%.2f", std::clamp(std::sqrt(area / flat) / kDetailTile, 0.5, 200.0));
                rest += std::string(",\"extras\":{\"detail\":") + t + "}";
            }
        }
        materialOf[p.key] = materials.size();
        materials.push_back("{\"name\":\"M_" + code + "_" + std::to_string(materials.size()) + "\",\"doubleSided\":" + (m.twoSided ? "true" : "false") + ",\"pbrMetallicRoughness\":{" + pbr + "}" + rest + "}");
    }
    for (const Piece& p : pieces) {
        const size_t n = p.pos.size();
        std::vector<float> pos, nrm, uv, weights;
        std::vector<uint8_t> joints;
        V3 low{1e30, 1e30, 1e30}, high{-1e30, -1e30, -1e30};
        for (size_t v = 0; v < n; ++v) {
            const V3 at = Metres(p.pos[v]), up{-p.nrm[v].x, p.nrm[v].y, -p.nrm[v].z};
            for (int c = 0; c < 3; ++c) {
                if (!std::isfinite(at[c])) Bad("a vertex out of range");
                pos.push_back(float(at[c]));
                nrm.push_back(float(up[c]));
                low[c] = (std::min)(low[c], double(pos.back()));
                high[c] = (std::max)(high[c], double(pos.back()));
            }
            uv.push_back(p.uv[v][0]);
            uv.push_back(p.uv[v][1]);
            float sum = 0;
            for (double w : p.wts[v]) sum += float(w);
            sum = (std::max)(sum, 1e-9f);
            for (size_t c = 0; c < 4; ++c) {                   // glTF: an unused slot names joint 0
                weights.push_back(float(p.wts[v][c]) / sum);
                joints.push_back(weights.back() > 0 ? uint8_t((*p.joint)[size_t(std::clamp(p.bones[v][c], 0, int(p.joint->size()) - 1))]) : uint8_t(0));
            }
        }
        std::vector<uint32_t> indices;
        for (const auto& t : p.tris) indices.insert(indices.end(), t.begin(), t.end());
        std::string prim = "{\"attributes\":{\"POSITION\":" + accessor(pos, n, "VEC3", 5126, 34962, ",\"min\":" + Vec(low) + ",\"max\":" + Vec(high));
        prim += ",\"NORMAL\":" + accessor(nrm, n, "VEC3", 5126, 34962);
        prim += ",\"TEXCOORD_0\":" + accessor(uv, n, "VEC2", 5126, 34962);
        prim += ",\"JOINTS_0\":" + accessor(joints, n, "VEC4", 5121, 34962);
        prim += ",\"WEIGHTS_0\":" + accessor(weights, n, "VEC4", 5126, 34962);
        prim += "},\"indices\":" + accessor(indices, indices.size(), "SCALAR", 5125, 34963);
        prims.push_back(prim + ",\"material\":" + std::to_string(materialOf[p.key]) + "}");
    }
    // the joints: a node each at its bind position under its parent, then the tips, then the mesh's own node
    std::vector<std::vector<std::string>> kids(palette.size());
    std::vector<std::string> tips, skinJoints;
    std::vector<float> inverse;
    for (size_t k = 0; k < palette.size(); ++k) {
        const Joint& j = palette[k];
        if (j.parent >= 0) kids[size_t(j.parent)].push_back(std::to_string(k));
        if (j.hasTip) {
            kids[k].push_back(std::to_string(palette.size() + tips.size()));
            tips.push_back("{\"name\":\"tip\",\"translation\":" + Vec(Metres(j.tip) - Metres(j.pivot)) + "}");
        }
        skinJoints.push_back(std::to_string(k));
        const V3 at = Metres(j.pivot);
        for (float f : {1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, float(-at.x), float(-at.y), float(-at.z), 1.f}) inverse.push_back(f);
    }
    for (size_t k = 0; k < palette.size(); ++k) {
        const Joint& j = palette[k];
        const V3 at = Metres(j.pivot) - (j.parent >= 0 ? Metres(palette[size_t(j.parent)].pivot) : V3{});
        nodes.push_back("{\"name\":\"" + (int(k) < kMains ? std::string(kMain[k].name) : j.kind + std::to_string(k)) + "\",\"translation\":" + Vec(at)
            + (kids[k].empty() ? "" : ",\"children\":" + List(kids[k])) + "}");
    }
    nodes.insert(nodes.end(), tips.begin(), tips.end());
    const std::string matrices = accessor(inverse, palette.size(), "MAT4", 5126, 0);
    nodes.push_back("{\"name\":\"fighter\",\"mesh\":0,\"skin\":0}");
    while (blob.size() % 4) blob += '\0';
    std::string js = "{\"asset\":{\"version\":\"2.0\",\"generator\":\"TTT2 lounge avatars\"},\"scene\":0,\"scenes\":[{\"nodes\":[0," + std::to_string(nodes.size() - 1) + "]}],\"nodes\":" + List(nodes)
        + ",\"meshes\":[{\"name\":\"fighter\",\"primitives\":" + List(prims) + "}],\"skins\":[{\"joints\":" + List(skinJoints) + ",\"inverseBindMatrices\":" + matrices + ",\"skeleton\":0}],\"materials\":" + List(materials);
    if (!images.empty()) js += ",\"textures\":" + List(textures) + ",\"samplers\":" + List(samplers) + ",\"images\":" + List(images);
    js += ",\"accessors\":" + List(accessors) + ",\"bufferViews\":" + List(views) + ",\"buffers\":[{\"byteLength\":" + std::to_string(blob.size()) + "}],\"extras\":{\"fighter\":\"" + code + "\",\"version\":" + std::to_string(Version) + "}}";
    while (js.size() % 4) js += ' ';
    std::string out;
    auto word = [&](size_t v) { const uint32_t w = uint32_t(v); out.append(reinterpret_cast<const char*>(&w), 4); };
    word(0x46546C67); word(2); word(28 + js.size() + blob.size());
    word(js.size()); word(0x4E4F534A); out += js;
    word(blob.size()); word(0x004E4942); out += blob;
    return out;
}
// Written beside its place and then moved there: a reader (or a second copy of the game) never sees half a file.
bool WriteWhole(const std::string& path, const std::string& bytes) {
    const std::string part = path + "." + std::to_string(GetCurrentProcessId()) + ".tmp";
    std::FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = std::fclose(f) == 0 && ok;
    if (ok && MoveFileExA(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileA(part.c_str());
    return false;
}

// ---- the game's art in the lounge (avatars.py game_art, banner_art; shown by lounge_assets.cpp UseGameArt)
Picture Cut(const Picture& in, int x0, int y0, int w, int h) {
    Picture out = Blank(w, h, in.channels);
    for (int y = 0; y < h; ++y) std::memcpy(out.At(0, y), in.At(x0, y0 + y), size_t(w) * size_t(in.channels));
    return out;
}
// The title logo, cut out of its black screen: what is within a few pixels of a lit one stays (its dark rim belongs to it).
Picture Logo(Picture screen) {
    const int w = screen.w, h = screen.h;
    std::vector<uint8_t> mask(size_t(w) * size_t(h)), next = mask;
    auto at = [w](int x, int y) { return size_t(y) * size_t(w) + size_t(x); };
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    int64_t lit = 0, warm = 0;
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
        const uint8_t* p = screen.At(x, y);
        if ((std::max)({p[0], p[1], p[2]}) <= 40) continue;
        mask[at(x, y)] = 255;
        ++lit;
        warm += int(p[0]) - int(p[2]);
        x0 = (std::min)(x0, x); x1 = (std::max)(x1, x); y0 = (std::min)(y0, y); y1 = (std::max)(y1, y);
    }
    if (lit < 20000 || warm <= 0) Bad("the first full-screen picture is not the title logo");
    for (int pass = 0; pass < 2; ++pass) {                     // the largest within 6 pixels, across then down
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            uint8_t most = 0;
            for (int k = -6; k <= 6; ++k) {
                const int u = pass ? x : x + k, v = pass ? y + k : y;
                if (u >= 0 && v >= 0 && u < w && v < h) most = (std::max)(most, mask[at(u, v)]);
            }
            next[at(x, y)] = most;
        }
        mask.swap(next);
    }
    // Pillow's Gaussian blur of 1.2: three passes of a box of 0.4615 to each side, across and then down
    const float side = float(-1.44 / (6 * (0.48 - 1)));
    const uint32_t middle = uint32_t(float(1 << 24) / (side * 2 + 1)), edge = ((1u << 24) - middle) / 2;
    for (int pass = 0; pass < 6; ++pass) {
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const size_t a = pass < 3 ? at((std::max)(x - 1, 0), y) : at(x, (std::max)(y - 1, 0)), b = pass < 3 ? at((std::min)(x + 1, w - 1), y) : at(x, (std::min)(y + 1, h - 1));
            next[at(x, y)] = uint8_t((mask[at(x, y)] * middle + (uint32_t(mask[a]) + mask[b]) * edge + (1u << 23)) >> 24);
        }
        mask.swap(next);
    }
    for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) screen.At(x, y)[3] = mask[at(x, y)];
    x0 = (std::max)(x0 - 14, 0); y0 = (std::max)(y0 - 14, 0); x1 = (std::min)(x1 + 14, w - 1); y1 = (std::min)(y1 + 14, h - 1);
    return Cut(screen, x0, y0, x1 - x0 + 1, y1 - y0 + 1);
}
// The files of one entry of Build's list: name and contents.
std::vector<std::pair<std::string, std::string>> Art(Game& game) {
    std::vector<std::pair<std::string, std::string>> out;
    for (uint32_t id : {0x100218A4u, 0x100218A5u, 0x100218A6u, 0x10021905u}) {      // four tall fighter pictures in each, side by side
        const Picture* four = game.Texture(id, Place{1, 0, 0});
        if (!four || four->w != 1024 || four->h != 512) continue;
        for (int k = 0; k < 4; ++k) out.emplace_back("game_art_banner" + std::to_string(out.size()) + ".png", Png(Cut(*four, k * 256, 0, 256, 512)));
    }
    out.emplace_back("game_art.png", Png(Logo(game.TitleScreen())));      // last: the sign that all are there
    return out;
}
std::vector<std::pair<std::string, std::string>> Fighter(Game& game, const std::string& name) {
    const std::string code = name.substr(0, 3);
    // "<code>_o<n>": outfit n (lounge_fighters.h ModelOf)
    const int outfit = name.ends_with("_swim") ? kSwim : name.rfind("_o", 3) == 3 ? std::atoi(name.c_str() + 5) : 0;
    if (outfit == 0 && name.size() != 3) Bad("no such model");
    if (outfit > kMaxOutfits) Bad("no such outfit");
    SkelPtr body;
    std::vector<Piece> pieces = Assemble(game, code, outfit, body);
    const std::vector<Joint> palette = Rig(pieces, *body);
    return {{name + ".glb", Glb(code, pieces, palette)}};
}
} // namespace

bool Build(const std::string& game, const std::string& folder, const std::vector<std::string>& codes, const Callbacks& call, std::string& error) {
    try {
        std::filesystem::create_directories(folder);
        Game files(game, call);
        auto one = [&](const std::string& code) {
            files.Wait();
            std::string why;
            std::vector<std::pair<std::string, std::string>> made;
            try {
                if (code == "outfits") made = {{"outfits.txt", files.OutfitList()}};
                else made = code == "art" ? Art(files) : Fighter(files, code);
            } catch (const std::exception& e) { why = *e.what() ? e.what() : "unknown"; }
            files.Forget();
            for (const auto& [name, bytes] : made) if (!WriteWhole(folder + "/" + name, bytes)) Bad("cannot write to " + folder);      // a full disk: the rest would fail too
            if (call.done) call.done(code, why);
        };
        for (const std::string& code : codes) one(code);
        // more work may be asked for while the game's files are still indexed here (an outfit: lounge_avatar_worker.cpp)
        for (std::string code; call.more && call.more(code);) one(code);
        return true;
    } catch (const Stopped&) { error = "stopped"; }
    catch (const std::exception& e) { error = e.what(); }
    return false;
}
} // namespace lounge_avatar_build
#endif
