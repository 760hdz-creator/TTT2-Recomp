// Fighting Lounge level description. Platform-neutral and header-only: no renderer or OS types, so the game thread,
// the renderer, the asset loader and the standalone tests all read the same data.
// Coordinates: metres, left-handed, X right, Y up, +Z forward. yaw = atan2(forward.x, forward.z).
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace lounge_level {
constexpr int Cabinets = 20, Seats = 40, Benches = 16;      // bench seats: two on each of the level's eight garden benches
constexpr float Pi = 3.14159265f;
struct Vec3 {
    float x = 0, y = 0, z = 0;
    bool operator==(const Vec3&) const = default;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 Forward(float yaw) { return {std::sin(yaw), 0, std::cos(yaw)}; }

struct Pose {
    Vec3 position;
    float yaw = 0;
};
// A blocker: a box turned about Y only. Players and the camera cannot enter it.
struct Box {
    Vec3 center, half;
    float yaw = 0;
};
// A walk surface: the top face of a freely oriented box, so a ramp is a tilted box.
struct Surface {
    Vec3 center, half;
    Vec3 ax{1, 0, 0}, ay{0, 1, 0}, az{0, 0, 1};
};
struct Marker {
    std::string name;
    Vec3 position, forward{0, 0, 1};
    Vec3 color{1, 1, 1};
    float value = 1, radius = 0;   // light: intensity and reach; camera: vertical field of view in degrees; emitter: rate and radius
};
struct LevelData {
    uint32_t serial = 0;          // 0 is the fallback; a loaded level gets a new one, so its users can respawn
    bool native = false;          // false: the legacy flat courtyard and its legacy collision
    std::array<Pose, Cabinets> cabinets;
    std::array<Pose, Seats> seats;        // seat of cabinet i, slot s: seats[i * 2 + s]
    std::array<Pose, Benches> benches;
    Pose spawn, screen;
    float screenWidth = 8, screenHeight = 4.5f;
    std::vector<Marker> cameras, emitters, lights, labels;
    std::vector<Pose> mobs;       // MOB_ markers: where a mob sits (on a pool's floor) and faces; lounge_mobs.h
    Marker sun{"SUN_default", {20, 40, -30}, {-.37f, -.74f, .56f}, {.55f, .65f, 1}, 1.6f};   // forward: the way the light travels
    std::vector<Box> blockers;
    std::vector<Surface> walk;
    float cabinetRadius = 2.5f, benchRadius = 1.5f;       // interaction distances
    float playerRadius = .42f, playerHeight = 1.7f, stepUp = .5f;   // the widest fighters are .44 from the middle
    float seatStandOff = .8f, benchStandOff = 1.1f;       // leaving a seat: this far along the cabinet's / bench's facing
};

// The layout the lounge had before level files. port/tools/test_lounge_view.py asserts these coordinates.
inline const LevelData& Fallback() {
    static const LevelData level = [] {
        LevelData l;
        for (int i = 0; i < Cabinets; ++i) {
            const bool north = (i / 5) % 2 == 0;
            l.cabinets[i] = {{(i < 10 ? -22.0f : 10.0f) + (i % 5) * 3.0f, 0, north ? 10.0f : -14.0f}, north ? Pi : 0};
            for (int s = 0; s < 2; ++s) {
                Vec3 p = l.cabinets[i].position;
                p.x += s == 0 ? -0.45f : 0.45f;
                p.y = .55f;
                p.z += north ? -1.1f : 1.1f;
                l.seats[i * 2 + s] = {p, l.cabinets[i].yaw + Pi};
            }
        }
        for (int i = 0; i < Benches; ++i)                // six places, three a side; the rest lie on the same six
            l.benches[i] = {{i % 6 < 3 ? -18.0f : 18.0f, .5f, -4.0f + (i % 3) * 2.0f}, i % 6 < 3 ? Pi / 2 : -Pi / 2};
        l.spawn = {{0, 0, -28}, 0};
        l.screen = {{0, 4, 23.5f}, Pi};
        return l;
    }();
    return level;
}

namespace detail {
inline std::atomic<const LevelData*> active{nullptr};
inline std::mutex ownerMutex;
inline std::vector<std::unique_ptr<const LevelData>> owned;   // a replaced level stays alive: readers hold references
inline std::atomic<uint32_t> nextSerial{1};
}
inline const LevelData& Active() {
    const LevelData* level = detail::active.load(std::memory_order_acquire);
    return level ? *level : Fallback();
}
// Any thread. The level is immutable from here on.
inline void SetActive(LevelData level) {
    level.serial = detail::nextSerial.fetch_add(1);
    level.native = true;
    auto owner = std::make_unique<const LevelData>(std::move(level));
    const LevelData* raw = owner.get();
    std::lock_guard lock(detail::ownerMutex);
    detail::owned.push_back(std::move(owner));
    detail::active.store(raw, std::memory_order_release);
}
inline void UseFallback() { detail::active.store(nullptr, std::memory_order_release); }

// The highest walk surface under (x, z) that feet at `feet` can reach (at most stepUp above them). False: no floor here.
inline bool GroundHeight(const LevelData& level, float x, float z, float feet, float& height) {
    if (!level.native) { height = 0; return true; }
    bool found = false;
    for (const Surface& s : level.walk) {
        if (s.ay.y < .3f) continue;
        const Vec3 top = s.center + s.ay * s.half.y;
        const float y = top.y - (s.ay.x * (x - top.x) + s.ay.z * (z - top.z)) / s.ay.y;
        const Vec3 d = Vec3{x, y, z} - s.center;
        if (std::abs(Dot(d, s.ax)) > s.half.x || std::abs(Dot(d, s.az)) > s.half.z) continue;
        if (y > feet + level.stepUp) continue;
        if (!found || y > height) { height = y; found = true; }
    }
    return found;
}
// True when a player standing with their feet at p overlaps a blocker.
inline bool Blocked(const LevelData& level, Vec3 p) {
    for (const Box& b : level.blockers) {
        if (p.y + level.stepUp >= b.center.y + b.half.y || p.y + level.playerHeight <= b.center.y - b.half.y) continue;
        const float s = std::sin(b.yaw), c = std::cos(b.yaw);
        const float dx = p.x - b.center.x, dz = p.z - b.center.z;
        const float lx = dx * c - dz * s, lz = dx * s + dz * c;
        const float ex = std::abs(lx) - b.half.x, ez = std::abs(lz) - b.half.z;
        const float ox = (std::max)(ex, 0.0f), oz = (std::max)(ez, 0.0f);
        if (ox * ox + oz * oz < level.playerRadius * level.playerRadius) return true;
    }
    return false;
}
// How far a camera can go from `from` towards `to` before a blocker hides the player: a fraction in 0..1.
inline float ClipCamera(const LevelData& level, Vec3 from, Vec3 to) {
    float best = 1;
    const Vec3 dir = to - from;
    for (const Box& b : level.blockers) {
        const float s = std::sin(b.yaw), c = std::cos(b.yaw);
        const Vec3 o = from - b.center;
        const float origin[3] = {o.x * c - o.z * s, o.y, o.x * s + o.z * c};
        const float delta[3] = {dir.x * c - dir.z * s, dir.y, dir.x * s + dir.z * c};
        const float half[3] = {b.half.x, b.half.y, b.half.z};
        float enter = 0, leave = 1;
        bool hit = true;
        for (int a = 0; a < 3 && hit; ++a) {
            if (std::abs(delta[a]) < 1e-6f) { hit = std::abs(origin[a]) <= half[a]; continue; }
            float t0 = (-half[a] - origin[a]) / delta[a], t1 = (half[a] - origin[a]) / delta[a];
            if (t0 > t1) std::swap(t0, t1);
            enter = (std::max)(enter, t0); leave = (std::min)(leave, t1);
            hit = enter <= leave;
        }
        if (hit && enter < best) best = enter;
    }
    return best;
}
} // namespace lounge_level
