// Where the other players of a lounge stand, for the courtyard's picture (lounge_native.cpp).
//
// Each game sends its own avatar's pose to the lounge's host a few times a second (lounge.cpp Msg Pose); the host
// sends every member's pose on to all (Msg Poses). A pose is picture only: it decides no seat, no queue and no match
// (the cabinets stay the host's). A player seated at a cabinet is drawn on that seat from the host's snapshot, pose
// or not, so a game without this message (an older build) still shows at its cabinet.
//
// Plain C++: no platform headers (the Linux and Android builds use it as it is).
#pragma once
#include "lounge_anim.h"
#include "lounge_fighters.h"
#include "lounge_level.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace lounge_pose {

struct Pose {
    lounge_level::Vec3 position{0, 0, 0};
    float yaw = 0;
    bool seated = false, waving = false;
    bool soak = false;                          // with seated: in the hot pool (lounge_view.h Pool)
    uint8_t emote = 0;                          // lounge_anim::Emote while waving (0 from a build without the wheel: the wave)
    uint32_t fighter = 0;                       // lounge_fighters::Pack, 0 = the box figure
};

// On the wire: x, y, z in centimetres (int16), yaw in 1/32767 of a half turn (int16), flags, the fighter.
constexpr size_t WireSize = 13;
constexpr float kPi = 3.14159265358979f;
constexpr int64_t kSendMs = 100, kKeepMs = 1000, kStaleMs = 3000;   // send at most every, at least every; forgotten after
constexpr int MaxRemotes = 32;
constexpr float kSoak = .45f;                   // a player in the pool: lounge_anim's soak with the arms off the rim (a mob sits next to them)

inline float WrapAngle(float a) {
    if (!std::isfinite(a)) return 0;
    a = std::fmod(a, 2 * kPi);
    return a > kPi ? a - 2 * kPi : a < -kPi ? a + 2 * kPi : a;
}
inline void Write(const Pose& p, uint8_t out[WireSize]) {
    auto put = [&](int at, float v, float scale) {
        const float s = std::isfinite(v) ? std::clamp(v * scale, -32767.0f, 32767.0f) : 0.0f;
        const int16_t n = int16_t(std::lround(s));
        out[at] = uint8_t(uint16_t(n) & 0xFF); out[at + 1] = uint8_t(uint16_t(n) >> 8);
    };
    put(0, p.position.x, 100); put(2, p.position.y, 100); put(4, p.position.z, 100);
    put(6, WrapAngle(p.yaw) / kPi, 32767);
    // bit 7: in the pool (an older build reads a seat)
    out[8] = uint8_t((p.seated ? 1 : 0) | (p.waving ? 2 : 0) | ((p.waving ? p.emote & 31 : 0) << 2) | (p.seated && p.soak ? 128 : 0));   // bits 2..6: new, an older build reads a wave
    for (int i = 0; i < 4; ++i) out[9 + i] = uint8_t(p.fighter >> (8 * i));
}
// False: too short. A fighter this build does not know becomes the box figure.
inline bool Read(const uint8_t* in, size_t size, Pose& p) {
    if (!in || size < WireSize) return false;
    auto get = [&](int at) { return float(int16_t(uint16_t(in[at]) | uint16_t(in[at + 1]) << 8)); };
    p.position = {get(0) / 100, get(2) / 100, get(4) / 100};
    p.yaw = get(6) / 32767 * kPi;
    p.seated = (in[8] & 1) != 0; p.waving = (in[8] & 2) != 0;
    p.soak = p.seated && (in[8] & 128) != 0;
    p.emote = p.waving ? uint8_t((in[8] >> 2) & 31) : uint8_t(0);
    if (p.emote >= lounge_anim::Emotes) p.emote = 0;
    uint32_t fighter = 0;
    for (int i = 0; i < 4; ++i) fighter |= uint32_t(in[9 + i]) << (8 * i);
    p.fighter = lounge_fighters::EntryOf(fighter) ? fighter : 0;
    return true;
}
// Worth a message of its own: it moved, turned, sat, waved or changed fighter.
inline bool Differs(const Pose& a, const Pose& b) {
    const lounge_level::Vec3 d = a.position - b.position;
    return d.x * d.x + d.y * d.y + d.z * d.z > .02f * .02f || std::abs(WrapAngle(a.yaw - b.yaw)) > .02f
        || a.seated != b.seated || a.soak != b.soak || a.waving != b.waving || a.emote != b.emote || a.fighter != b.fighter;
}

// One other player, as the game thread publishes it for the presenter (lounge_view.h state).
struct Remote {
    uint64_t peer = 0;
    Pose pose;
    char name[32] = "";
};
struct Remotes {
    int count = 0;
    Remote list[MaxRemotes];
};

// What the presenter draws of one other player: its poses come ten times a second, so the picture goes after them
// smoothly; a seat or a far jump is taken at once.
struct Shown {
    uint64_t peer = 0;
    bool fresh = true;              // not drawn yet: starts at its pose
    bool seen = false;              // in this frame's list
    lounge_level::Vec3 position{0, 0, 0};
    float yaw = 0, speed = 0;
    lounge_anim::State anim;
};
inline void Step(Shown& s, const Pose& to, float dt) {
    if (!std::isfinite(dt) || dt < 0) dt = 0;
    dt = (std::min)(dt, .1f);
    const lounge_level::Vec3 d = to.position - s.position;
    const float far2 = d.x * d.x + d.z * d.z;
    if (s.fresh || to.seated || far2 > 4.0f * 4.0f || std::abs(d.y) > 1.5f) {
        s.position = to.position; s.yaw = to.yaw; s.speed = 0; s.fresh = false;
    } else if (dt > 0) {
        const float k = 1 - std::exp(-10 * dt);
        const lounge_level::Vec3 before = s.position;
        s.position = s.position + d * k;
        s.yaw = WrapAngle(s.yaw + WrapAngle(to.yaw - s.yaw) * (1 - std::exp(-12 * dt)));
        const float mx = s.position.x - before.x, mz = s.position.z - before.z;
        s.speed += (std::sqrt(mx * mx + mz * mz) / dt - s.speed) * (1 - std::exp(-14 * dt));
    }
    lounge_anim::Advance(s.anim, dt, s.speed, to.seated, to.waving ? (to.emote ? int(to.emote) : int(lounge_anim::Wave)) : 0);
    s.anim.soak += ((to.soak ? kSoak : 0.0f) - s.anim.soak) * (1 - std::exp(-5 * dt));
}

} // namespace lounge_pose
