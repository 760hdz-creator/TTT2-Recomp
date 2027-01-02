// Motion of a fighter avatar in the lounge: the skeleton's main joints turned by formulas of time (idle, walk, run,
// sit, and the emotes of the emote wheel), blended by a small state that follows what the avatar does. The walk, the
// run and the poses for standing and sitting are CC0 clips (lounge_clips.h). No motion data of the game is used.
// Portable, no allocation; the renderer skins with the matrices Pose() fills.
//
// Avatar space: metres, X to the fighter's right, Y up, Z the way the fighter faces; the bind pose is a T pose
// (arms along +-X, legs down). A joint's angles are degrees about X, Y and Z of that space, applied Z first, then
// Y, then X, about the joint's bind position, inside its parent's motion.
//
// The legs are not turned by angles: each foot gets a place (on the floor under it while it carries the body, moving
// back exactly as fast as the body moves forward, so that it does not slide) and the hip and the knee are solved
// for it. The floor's height along the avatar's path comes with the state, so feet stand on steps and ramps.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "lounge_clips.h"
#include "lounge_level.h"

namespace lounge_anim {
using lounge_level::Vec3;
constexpr int MainJoints = 22, MaxJoints = 96;
// The main joints, in the order the model files list them (port/tools/lounge_re/avatars.py MAIN_ORDER).
enum Joint { Hara, Mune1, Mune2, Koshi, Kubi, Atama, SakoR, KataR, UdeR, TeR, SakoL, KataL, UdeL, TeL,
             MomoR, HizaR, AshiR, TsumaR, MomoL, HizaL, AshiL, TsumaL };
inline constexpr const char* kJointNames[MainJoints] = {
    "HARA_ROT1", "MUNE1_jnt", "MUNE2_jnt", "KOSHI_jnt", "KUBI_jnt", "ATAMA_jnt",
    "SAKOTSU_R_jnt", "KATA_R_jnt", "UDE_R_jnt", "TE_R_jnt", "SAKOTSU_L_jnt", "KATA_L_jnt", "UDE_L_jnt", "TE_L_jnt",
    "MOMO_R_jnt", "HIZA_R_jnt", "ASHI_R_jnt", "TSUMASAKI_R_jnt", "MOMO_L_jnt", "HIZA_L_jnt", "ASHI_L_jnt", "TSUMASAKI_L_jnt"};
inline constexpr int kParent[MainJoints] = {-1, Hara, Mune1, Hara, Mune2, Kubi, Mune2, SakoR, KataR, UdeR, Mune2, SakoL, KataL, UdeL,
                                            Koshi, MomoR, HizaR, AshiR, Koshi, MomoL, HizaL, AshiL};

// The joints past the main ones. `pivot` is where a joint turns and `tip` its far end, both in the bind pose.
//   Hang    a sash, a tassel, a strap on a main joint: turned about its root to point down.
//   Skirt   a panel of a skirt or a coat on the hips: pushed forward and back by the legs.
//   Finger  one bone of a finger (its parent is the hand or the bone before it): curled towards the palm.
//   Lid     an upper eyelid on the head: its joint is inside the eye and the lid turns down about it in a blink.
//   Stiff   a wing, a tail, a long rigid piece on a main joint: it keeps its shape. `tip` is its lowest point; when
//           that would go under the floor the piece is turned up about its root until the point is on the floor.
enum Kind : uint8_t { Main, Hang, Skirt, Finger, Lid, Stiff };
struct Skeleton {
    int count = 0;
    int parent[MaxJoints] = {};
    uint8_t kind[MaxJoints] = {};
    Vec3 pivot[MaxJoints] = {}, tip[MaxJoints] = {};
};
inline bool Valid(const Skeleton& s) {
    if (s.count < MainJoints || s.count > MaxJoints) return false;
    for (int j = 0; j < MainJoints; ++j) if (s.parent[j] != kParent[j] || s.kind[j] != Main) return false;
    for (int j = MainJoints; j < s.count; ++j) {
        const int p = s.parent[j];
        if (p < 0 || p >= j) return false;
        switch (s.kind[j]) {
        case Hang: case Skirt: case Stiff: if (p >= MainJoints) return false; break;
        case Finger: if (p != TeR && p != TeL && s.kind[p] != Finger) return false; break;
        case Lid: if (p != Atama) return false; break;
        default: return false;
        }
    }
    for (int j = 0; j < s.count; ++j)
        if (!std::isfinite(s.pivot[j].x + s.pivot[j].y + s.pivot[j].z + s.tip[j].x + s.tip[j].y + s.tip[j].z)) return false;
    return true;
}

// The emotes of the wheel (lounge.cpp), in its order: two pages of eight. `seconds`: how long one plays; walking
// ends it sooner. The number goes over the network (lounge_pose.h), so the order is kept and new ones go last.
enum Emote { NoEmote, Wave, Bow, Cheer, Clap, Laugh, Dance, ThumbsUp, PointAt, Shrug, Taunt, Salute, Flex, Facepalm, Cry, Nod, ShakeHead, Emotes };
struct EmoteInfo { const char* name; float seconds; };
// An emote with a clip plays as long as its clip does.
inline constexpr EmoteInfo kEmotes[Emotes] = {{"", 0}, {"Wave", lounge_clips::kWave.Plays()}, {"Bow", lounge_clips::kBow.Plays()},
    {"Cheer", lounge_clips::kCheer.Plays()}, {"Clap", lounge_clips::kClap.Plays()}, {"Laugh", 3.4f}, {"Dance", lounge_clips::kDance.Plays()},
    {"Thumbs up", 2.4f}, {"Point", 2.4f}, {"Shrug", 2.2f}, {"Come on", 2.8f}, {"Salute", lounge_clips::kSalute.Plays()},
    {"Flex", lounge_clips::kFlex.Plays()}, {"Facepalm", 3.2f}, {"Cry", 4.2f}, {"Yes", lounge_clips::kNod.Plays()},
    {"No", lounge_clips::kShakeHead.Plays()}};
// The emotes that play a clip (lounge_clips.h); the others are the formulas of EmoteOf().
inline const lounge_clips::EmoteClip* ClipOf(int emote) {
    switch (emote) {
    case Wave: return &lounge_clips::kWave;
    case Bow: return &lounge_clips::kBow;
    case Cheer: return &lounge_clips::kCheer;
    case Clap: return &lounge_clips::kClap;
    case Dance: return &lounge_clips::kDance;
    case Salute: return &lounge_clips::kSalute;
    case Flex: return &lounge_clips::kFlex;
    case Nod: return &lounge_clips::kNod;
    case ShakeHead: return &lounge_clips::kShakeHead;
    default: return nullptr;
    }
}
constexpr int WheelSlices = 8, WheelPages = (Emotes - 1 + WheelSlices - 1) / WheelSlices;

// What the avatar is doing, as blend weights that Advance() moves a little each frame.
constexpr int FloorSamples = 5;
constexpr float kFloorStep = .3f;                             // metres between the floor samples
struct State {
    float phase = 0;        // place in the step cycle, 0..1
    float move = 0;         // 0 standing, 1 walking, 2 running
    float sit = 0;          // 0..1
    float wave = 0;         // 0..1: how much of the emote shows
    int emote = Wave;       // which emote that is
    float emoteTime = 0;    // seconds since it began
    bool emoting = false;   // it is wanted now (Advance: a new one starts its time at 0)
    float stride = 1;       // the step cycle's length against Cycle(move): a slow walk takes shorter steps
    float soak = 0;         // 0..1, with sit: sitting on a pool's floor, legs out ahead, arms along the rim (a mob)
    float time = 0;         // seconds, for breathing and the wave
    bool female = false;    // the women's walk, run and stand (the renderer sets it from the fighter)
    // the floor's height above the avatar's own origin at z = -2, -1, 0, 1, 2 steps of kFloorStep along its facing
    float floor[FloorSamples] = {};
};
constexpr float kWalkSpeed = 2.1f, kRunSpeed = 5.6f;          // metres a second: the lounge's walk and run (lounge_view.h Move)
constexpr float kRunFrom = 3.6f;                              // from this speed the avatar runs
constexpr float kWalkCycle = 1.78f, kRunCycle = 3.4f;         // metres covered by one step cycle (two steps) at those speeds
inline float Cycle(float move) { return move <= 1 ? kWalkCycle : kWalkCycle + (kRunCycle - kWalkCycle) * (std::min)(move - 1, 1.0f); }
// A slow walk takes shorter steps, not only slower ones: the cycle's length against Cycle(), 1 from the full walk up.
inline float StrideAt(float speed) { return std::clamp((.9f + .52f * speed) / kWalkCycle, .56f, 1.0f); }
// `emote`: an Emote, 0 for none (a bool works: true is the wave).
inline void Advance(State& s, float dt, float speed, bool seated, int emote) {
    if (!std::isfinite(dt) || dt <= 0) return;
    dt = (std::min)(dt, .1f);
    if (!std::isfinite(speed) || speed < 0) speed = 0;
    const float target = seated || speed < .25f ? 0.0f : speed < kRunFrom ? 1.0f : 2.0f;
    s.move += (target - s.move) * (1 - std::exp(-9 * dt));
    s.sit += ((seated ? 1.0f : 0.0f) - s.sit) * (1 - std::exp(-5 * dt));
    const bool wanted = emote > NoEmote && emote < Emotes && !seated;
    if (wanted && (!s.emoting || emote != s.emote)) { s.emote = emote; s.emoteTime = 0; }
    s.emoting = wanted;
    s.wave += ((wanted ? 1.0f : 0.0f) - s.wave) * (1 - std::exp(-(wanted ? 8.0f : 6.0f) * dt));
    s.emoteTime += dt;
    if (s.emoteTime > 3600) s.emoteTime -= 3000;
    s.stride += (StrideAt(speed) - s.stride) * (1 - std::exp(-8 * dt));
    s.phase += speed * dt / (Cycle(s.move) * s.stride);
    s.phase -= std::floor(s.phase);
    s.time += dt;
    if (s.time > 3600) s.time -= 3600;
}
inline float FloorAt(const State& s, float z) {
    const float at = std::clamp(z / kFloorStep + (FloorSamples - 1) * .5f, 0.0f, float(FloorSamples - 1));
    const int i = (std::min)(int(at), FloorSamples - 2);
    const float a = s.floor[i], b = s.floor[i + 1];
    return std::isfinite(a + b) ? a + (b - a) * (at - float(i)) : 0;
}

// A 3x4 matrix, rows: x' = m[0] x + m[1] y + m[2] z + m[3].
struct Mat { float m[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0}; };
inline Mat Mul(const Mat& a, const Mat& b) {                  // b first, then a
    Mat o;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 4; ++c)
            o.m[r * 4 + c] = a.m[r * 4] * b.m[c] + a.m[r * 4 + 1] * b.m[4 + c] + a.m[r * 4 + 2] * b.m[8 + c];
        o.m[r * 4 + 3] += a.m[r * 4 + 3];
    }
    return o;
}
inline Vec3 Point(const Mat& a, Vec3 p) {
    return {a.m[0] * p.x + a.m[1] * p.y + a.m[2] * p.z + a.m[3], a.m[4] * p.x + a.m[5] * p.y + a.m[6] * p.z + a.m[7],
            a.m[8] * p.x + a.m[9] * p.y + a.m[10] * p.z + a.m[11]};
}
inline Vec3 Direction(const Mat& a, Vec3 p) {
    return {a.m[0] * p.x + a.m[1] * p.y + a.m[2] * p.z, a.m[4] * p.x + a.m[5] * p.y + a.m[6] * p.z, a.m[8] * p.x + a.m[9] * p.y + a.m[10] * p.z};
}
// The rotation in `r` (its translation is ignored) made about the point p.
inline Mat About(Vec3 p, Mat r) {
    const Vec3 turned = Direction(r, p);
    r.m[3] = p.x - turned.x; r.m[7] = p.y - turned.y; r.m[11] = p.z - turned.z;
    return r;
}
inline Mat Euler(float xDeg, float yDeg, float zDeg) {        // Rx * Ry * Rz
    const float k = 3.14159265f / 180;
    const float cx = std::cos(xDeg * k), sx = std::sin(xDeg * k), cy = std::cos(yDeg * k), sy = std::sin(yDeg * k), cz = std::cos(zDeg * k), sz = std::sin(zDeg * k);
    Mat o;
    o.m[0] = cy * cz;                 o.m[1] = -cy * sz;                o.m[2] = sy;
    o.m[4] = sx * sy * cz + cx * sz;  o.m[5] = -sx * sy * sz + cx * cz; o.m[6] = -sx * cy;
    o.m[8] = -cx * sy * cz + sx * sz; o.m[9] = cx * sy * sz + sx * cz;  o.m[10] = cx * cy;
    return o;
}
// The rotation in `r` (its translation is ignored) as the matrix that also takes the point `from` to `to`.
inline Mat Carry(Vec3 from, Vec3 to, Mat r) {
    const Vec3 turned = Direction(r, from);
    r.m[3] = to.x - turned.x; r.m[7] = to.y - turned.y; r.m[11] = to.z - turned.z;
    return r;
}
inline float Length(Vec3 v) { return std::sqrt(lounge_level::Dot(v, v)); }
inline Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
// A turn of `degrees` about the unit vector u (right-handed).
inline Mat Turn(Vec3 u, float degrees) {
    const float a = degrees * 3.14159265f / 180, c = std::cos(a), s = std::sin(a), t = 1 - c;
    Mat o;
    o.m[0] = c + t * u.x * u.x;       o.m[1] = t * u.x * u.y - s * u.z; o.m[2] = t * u.x * u.z + s * u.y;
    o.m[4] = t * u.x * u.y + s * u.z; o.m[5] = c + t * u.y * u.y;       o.m[6] = t * u.y * u.z - s * u.x;
    o.m[8] = t * u.x * u.z - s * u.y; o.m[9] = t * u.y * u.z + s * u.x; o.m[10] = c + t * u.z * u.z;
    return o;
}
// The shortest rotation that takes unit vector a to unit vector b.
inline Mat Arc(Vec3 a, Vec3 b) {
    const Vec3 v = Cross(a, b);
    const float c = lounge_level::Dot(a, b);
    Mat o;
    if (c < -.9999f) {                                        // opposite: half a turn about any axis across a
        const Vec3 axis = std::abs(a.x) < .9f ? Vec3{0, -a.z, a.y} : Vec3{-a.z, 0, a.x};
        const Vec3 u = axis * (1 / std::sqrt(lounge_level::Dot(axis, axis)));
        o.m[0] = 2 * u.x * u.x - 1; o.m[1] = 2 * u.x * u.y;     o.m[2] = 2 * u.x * u.z;
        o.m[4] = 2 * u.x * u.y;     o.m[5] = 2 * u.y * u.y - 1; o.m[6] = 2 * u.y * u.z;
        o.m[8] = 2 * u.x * u.z;     o.m[9] = 2 * u.y * u.z;     o.m[10] = 2 * u.z * u.z - 1;
        return o;
    }
    const float h = 1 / (1 + c);
    o.m[0] = c + h * v.x * v.x;    o.m[1] = h * v.x * v.y - v.z;  o.m[2] = h * v.x * v.z + v.y;
    o.m[4] = h * v.x * v.y + v.z;  o.m[5] = c + h * v.y * v.y;    o.m[6] = h * v.y * v.z - v.x;
    o.m[8] = h * v.x * v.z - v.y;  o.m[9] = h * v.y * v.z + v.x;  o.m[10] = c + h * v.z * v.z;
    return o;
}

// Joint angles (degrees about X, Y, Z) and the body's height offset as a fraction of the hip height. The leg
// angles are only where the feet go when the avatar does not step (standing, sitting): Pose() solves the legs.
// hipX / hipZ move the hips to the right / ahead (fractions of the hip height too) and leave the feet where they are:
// the weight goes from one foot to the other. curl: degrees a knuckle of each hand's fingers (right, left).
struct Angles {
    float a[MainJoints][3] = {};
    float rise = 0, hipX = 0, hipZ = 0;
    float curl[2] = {18, 18};
    float thumb[2] = {.4f, .4f};  // how much of the curl the thumb takes
    float point[2] = {0, 0};      // 0..1: the first finger stays straight
};
// The angles (degrees about X, Y, Z, as Euler() takes them) of a rotation.
inline void EulerOf(const Mat& r, float out[3]) {
    const float k = 57.29578f, sy = std::clamp(r.m[2], -1.0f, 1.0f);
    out[1] = std::asin(sy) * k;
    if (std::abs(sy) < .9999f) { out[0] = std::atan2(-r.m[6], r.m[10]) * k; out[2] = std::atan2(-r.m[1], r.m[0]) * k; }
    else { out[0] = std::atan2(r.m[9], r.m[5]) * k; out[2] = 0; }
}
// One turn on its way to another, the short way: angle by angle a bent arm swings wide.
inline void Toward(float (&into)[3], const float (&other)[3], float weight) {
    if (weight <= 0) return;
    if (weight >= 1) { std::copy(other, other + 3, into); return; }
    float q[2][4];                                            // Rx * Ry * Rz as quaternions, w first
    for (int i = 0; i < 2; ++i) {
        const float (&a)[3] = i ? other : into;
        constexpr float Half = 3.14159265f / 360;
        const float cx = std::cos(a[0] * Half), sx = std::sin(a[0] * Half), cy = std::cos(a[1] * Half), sy = std::sin(a[1] * Half);
        const float cz = std::cos(a[2] * Half), sz = std::sin(a[2] * Half);
        q[i][0] = cx * cy * cz - sx * sy * sz; q[i][1] = sx * cy * cz + cx * sy * sz;
        q[i][2] = cx * sy * cz - sx * cy * sz; q[i][3] = cx * cy * sz + sx * sy * cz;
    }
    const float dot = q[0][0] * q[1][0] + q[0][1] * q[1][1] + q[0][2] * q[1][2] + q[0][3] * q[1][3];
    const float to = dot < 0 ? -weight : weight;
    float v[4], size = 0;
    for (int i = 0; i < 4; ++i) { v[i] = q[0][i] * (1 - weight) + q[1][i] * to; size += v[i] * v[i]; }
    size = 2 / size;                                          // never 0: the two are at most half a turn apart
    Mat m;
    m.m[0] = 1 - size * (v[2] * v[2] + v[3] * v[3]); m.m[1] = size * (v[1] * v[2] - v[0] * v[3]); m.m[2] = size * (v[1] * v[3] + v[0] * v[2]);
    m.m[4] = size * (v[1] * v[2] + v[0] * v[3]); m.m[5] = 1 - size * (v[1] * v[1] + v[3] * v[3]); m.m[6] = size * (v[2] * v[3] - v[0] * v[1]);
    m.m[8] = size * (v[1] * v[3] - v[0] * v[2]); m.m[9] = size * (v[2] * v[3] + v[0] * v[1]); m.m[10] = 1 - size * (v[1] * v[1] + v[2] * v[2]);
    EulerOf(m, into);
}
inline void Blend(Angles& into, const Angles& other, float weight) {
    for (int j = 0; j < MainJoints; ++j) {
        if (j >= KataR && j <= TeL) Toward(into.a[j], other.a[j], weight);
        else for (int k = 0; k < 3; ++k) into.a[j][k] += (other.a[j][k] - into.a[j][k]) * weight;
    }
    into.rise += (other.rise - into.rise) * weight;
    into.hipX += (other.hipX - into.hipX) * weight; into.hipZ += (other.hipZ - into.hipZ) * weight;
    for (int i = 0; i < 2; ++i) {
        into.curl[i] += (other.curl[i] - into.curl[i]) * weight;
        into.thumb[i] += (other.thumb[i] - into.thumb[i]) * weight;
        into.point[i] += (other.point[i] - into.point[i]) * weight;
    }
}
// Arms down from the T pose (`lower`), swung forward (`forward`, each side) and bent at the elbow.
inline void Arms(Angles& p, float lower, float forwardR, float forwardL, float elbowR, float elbowL) {
    p.a[KataR][2] = -lower; p.a[KataL][2] = lower;
    p.a[KataR][0] = -forwardR; p.a[KataL][0] = -forwardL;
    p.a[UdeR][1] = -elbowR; p.a[UdeL][1] = elbowL;
}
// `weight`: how much of the drift from foot to foot is there (none while walking).
inline Angles Idle(float t, float weight = 1) {
    Angles p;
    const float breath = std::sin(t * 1.6f);
    // the weight drifts from one foot to the other and back; the hips tilt with it and the spine stays upright
    const float shift = weight * (std::sin(t * .37f) + .35f * std::sin(t * .83f + 1.3f));
    Arms(p, 77, 3 + breath + 1.5f * shift, 3 + breath - 1.5f * shift, 16 + 1.5f * breath, 14 + 1.5f * breath);
    p.hipX = .016f * shift;
    p.a[Koshi][2] = 1.6f * shift; p.a[Mune1][2] = -1.9f * shift; p.a[Mune2][2] = .6f * shift;
    p.a[Mune1][0] = 1 + breath;
    p.a[SakoR][2] = 1.5f * breath; p.a[SakoL][2] = -1.5f * breath;
    p.a[Mune2][1] = 2 * std::sin(t * .45f);
    p.a[Kubi][1] = 3 * std::sin(t * .23f + .4f);
    p.a[Atama][1] = 5 * std::sin(t * .31f + 1) + 3 * std::sin(t * .13f); p.a[Atama][0] = 1.5f * std::sin(t * .53f); p.a[Atama][2] = -.5f * shift;
    return p;
}
// The body above the legs in a step cycle, from a clip. The right foot lands at phase 0 and is behind half a cycle
// later; an arm swings against the leg of its side.
inline Angles Cycled(const lounge_clips::StepClip& clip, float phase, float curl) {
    Angles p;
    const float at = (phase - std::floor(phase)) * lounge_clips::Frames;
    const int from = int(at) % lounge_clips::Frames, to = (from + 1) % lounge_clips::Frames;
    const float u = at - std::floor(at);
    auto mix = [u](float a, float b) { return a + (b - a) * u; };
    static_assert(lounge_clips::UpperJoints == MomoR);        // the legs are solved for the feet
    for (int j = 0; j < lounge_clips::UpperJoints; ++j)
        for (int k = 0; k < 3; ++k) p.a[j][k] = mix(clip.angles[from][j][k], clip.angles[to][j][k]);
    p.hipX = mix(clip.hips[from][0], clip.hips[to][0]); p.rise = mix(clip.hips[from][1], clip.hips[to][1]);
    p.curl[0] = p.curl[1] = curl;
    return p;
}
inline const lounge_clips::StepClip& WalkClip(bool female) { return female ? lounge_clips::kWalkFemale : lounge_clips::kWalk; }
inline const lounge_clips::StepClip& RunClip(bool female) { return female ? lounge_clips::kRunFemale : lounge_clips::kRun; }
// A pose that breathes, from a clip, for the first `joints` joints.
inline void Looped(Angles& p, const lounge_clips::LoopClip& clip, float t, int joints) {
    static_assert(lounge_clips::AllJoints == MainJoints);
    const float turns = t / clip.seconds, at = (turns - std::floor(turns)) * lounge_clips::Frames;
    const int from = int(at) % lounge_clips::Frames, to = (from + 1) % lounge_clips::Frames;
    const float u = at - std::floor(at);
    for (int j = 0; j < joints; ++j)
        for (int k = 0; k < 3; ++k) p.a[j][k] = clip.angles[from][j][k] + (clip.angles[to][j][k] - clip.angles[from][j][k]) * u;
}
// Standing about: the clip's stance with the plain idle's slow looking around.
inline Angles Stand(float t, bool female) {
    const lounge_clips::LoopClip& clip = female ? lounge_clips::kIdleFemale : lounge_clips::kIdle;
    Angles p = Idle(t);
    const float chest = p.a[Mune2][1], neck = p.a[Kubi][1], head = p.a[Atama][1], nod = p.a[Atama][0];
    Looped(p, clip, t, MainJoints);
    p.a[Mune2][1] += chest; p.a[Kubi][1] += neck; p.a[Atama][1] += head; p.a[Atama][0] += nod;
    p.hipX += clip.hipX; p.rise = clip.rise;
    p.curl[0] = p.curl[1] = female ? 20.0f : 34.0f;
    return p;
}
// On a seat: the clip's back and arms, the hands on the thighs; the legs are our own, for the cabinets' seats: one foot
// further out, the men's knees apart. Now and then the weight shifts and the head looks around.
inline Angles Sit(float t, bool female = false) {
    Angles p = Idle(t);
    const float shift = std::sin(t * .29f) + .4f * std::sin(t * .71f + 2);
    const float chest = p.a[Mune2][1], neck = p.a[Kubi][1], head = p.a[Atama][1], breath = std::sin(t * 1.6f);
    Looped(p, lounge_clips::kSit, t, lounge_clips::UpperJoints);
    p.a[Mune2][1] += chest; p.a[Kubi][1] += neck; p.a[Atama][1] += head;
    p.a[Mune1][0] += breath; p.a[Mune1][2] += 1.5f * shift; p.a[Mune2][2] -= 1.0f * shift;
    p.hipX = 0;
    p.a[MomoR][0] = -86; p.a[HizaR][0] = 80; p.a[MomoL][0] = -82; p.a[HizaL][0] = 90;
    p.a[MomoR][2] = female ? 1.0f : 9.0f; p.a[MomoL][2] = female ? -1.0f : -9.0f;
    p.a[Koshi][0] = -4; p.a[Koshi][1] = p.a[Koshi][2] = 0;
    p.curl[0] = p.curl[1] = 24;
    p.rise = -.94f;                                           // the seat's top is where the avatar stands
    return p;
}
// Sitting on the floor of a pool: the legs out ahead and a little apart, leaning back, the arms out along the rim.
inline Angles Soak(float t) {
    Angles p = Idle(t);
    Arms(p, 7, -12, -12, 10, 10);
    for (int momo : {int(MomoR), int(MomoL)}) { p.a[momo][0] = -80; p.a[momo + 1][0] = 18; }
    p.a[MomoR][2] = 9; p.a[MomoL][2] = -9;
    p.a[Koshi][0] = 0; p.a[Mune2][0] = 0; p.a[Kubi][0] = 0;
    p.a[Mune1][0] = -6 + std::sin(t * 1.6f); p.a[Mune1][2] = 0; p.a[Mune2][2] = 0;
    p.a[Atama][0] = 6.5f + 1.5f * std::sin(t * .53f);
    p.curl[0] = p.curl[1] = 24;
    p.rise = -.94f;
    return p;
}

// ---- the emotes. An arm is given by where its two bones point, in the avatar's own space (x right, y up,
// z ahead): easier to read than joint angles, and two poses blend along the shorter way.
inline Vec3 Unit(Vec3 v) { const float l = Length(v); return l > 1e-6f ? v * (1 / l) : Vec3{0, -1, 0}; }
struct ArmPose {
    bool set = false;
    Vec3 upper{0, -1, 0}, fore{0, -1, 0};
    float twist = 0;        // degrees the forearm and the hand turn about the forearm: -90 turns a raised palm ahead
    float hand = 0;         // degrees the hand bends at the wrist
};
struct EmotePose {
    Angles body;            // the spine, the head, the hips and the hands; laid over the pose below (Lay)
    ArmPose arm[2];         // right, left
};
inline float Smooth(float a, float b, float t) { const float u = std::clamp((t - a) / (b - a), 0.0f, 1.0f); return u * u * (3 - 2 * u); }
// 0 -> 1 from `in0` to `in1`, 1 -> 0 from `out0` to `out1`.
inline float Hold(float t, float in0, float in1, float out0, float out1) { return Smooth(in0, in1, t) * (1 - Smooth(out0, out1, t)); }
// `t`: seconds into the emote; `clock`: the avatar's own time (a wave that started long ago still swings).
inline EmotePose EmoteOf(int emote, float t, float clock) {
    EmotePose e;
    Angles& p = e.body;
    for (float& c : p.curl) c = -1;                           // -1: the hand stays as it is
    const float tau = 6.2831853f;
    auto arm = [&](int side, Vec3 upper, Vec3 fore, float twist = 0, float hand = 0) {
        const float m = side ? -1.0f : 1.0f;                  // the left arm is given as the right one, mirrored
        ArmPose& made = e.arm[side];
        made.set = true;
        made.upper = Unit({upper.x * m, upper.y, upper.z}); made.fore = Unit({fore.x * m, fore.y, fore.z});
        made.twist = twist; made.hand = hand;
    };
    switch (emote) {
    case Wave: {
        // the elbow out at shoulder height, the forearm up and swinging from side to side, the open palm ahead
        const float swing = std::sin(clock * 9.4f), a = (4 + 20 * swing) * 3.14159265f / 180;
        arm(0, {.80f, -.16f, .36f}, {std::sin(a), std::cos(a), .18f}, -90, 0);
        p.a[TeR][2] = 12 * std::sin(clock * 9.4f - 1.1f);     // the hand follows the forearm a moment later
        p.a[SakoR][2] = 7;
        p.a[Mune2][2] = 2.5f; p.a[Mune2][1] = -3;
        p.a[Atama][2] = -4; p.a[Atama][1] = -4;
        p.curl[0] = 4;
        break;
    }
    case Bow: {
        const float h = Hold(t, .1f, .8f, 1.5f, 2.3f);
        p.a[Mune1][0] = 30 * h; p.a[Mune2][0] = 24 * h; p.a[Kubi][0] = 8 * h; p.a[Atama][0] = 10 * h;
        p.hipZ = -.07f * h;                                   // the hips go back as the chest comes down
        p.a[KataR][0] = -50 * h; p.a[KataL][0] = -50 * h;     // the arms keep hanging beside the legs
        break;
    }
    case Cheer: {
        // both fists up, pumped, with a small hop each time
        const float pump = .5f - .5f * std::cos(t * tau * 1.6f), h = Hold(t, 0, .25f, 2.3f, 2.8f);
        for (int side = 0; side < 2; ++side) arm(side, {.50f, .78f + .1f * pump, .12f}, {.22f - .1f * pump, .95f, .10f}, -90);
        p.rise = h * (-.05f + .11f * pump);
        p.a[Mune1][0] = -6 * h; p.a[Mune2][0] = -4 * h; p.a[Atama][0] = -9 * h;
        p.curl[0] = p.curl[1] = 80;
        break;
    }
    case Clap: {
        const float beat = .5f + .5f * std::cos(t * tau * 3.1f), apart = .30f * (1 - beat * beat);
        for (int side = 0; side < 2; ++side) arm(side, {.34f, -.78f, .50f}, {-.60f + apart, .42f, .68f}, -90, -12);
        p.a[Mune1][0] = 3; p.a[Atama][0] = 3 + 2 * beat; p.a[Atama][2] = 3 * std::sin(t * 2.1f);
        p.rise = -.008f * beat;
        p.curl[0] = p.curl[1] = 6;
        break;
    }
    case Laugh: {
        // the shoulders and the chest shake, the head goes back, a hand on the belly
        const float h = Hold(t, 0, .3f, 2.8f, 3.4f), shake = std::sin(t * tau * 5.2f) * h, swell = .5f + .5f * std::sin(t * tau * .55f);
        arm(0, {.28f, -.88f, .34f}, {-.82f, .08f, .52f}, -60, 0);
        p.a[Mune1][0] = (8 - 14 * swell) * h + 2.5f * shake; p.a[Mune2][0] = (4 - 8 * swell) * h + 2 * shake;
        p.a[Atama][0] = (-18 * swell + 6) * h + 3 * shake;
        p.a[SakoR][2] = 5 * h + 4 * shake; p.a[SakoL][2] = -5 * h - 4 * shake;
        p.rise = -.012f * h * (1 + shake);
        p.curl[0] = 12;
        break;
    }
    case Dance: {
        // one sway a second: the hips swing over one foot and the other, the knees give on the beat, the arms
        // pump in turn and the chest turns against the hips
        const float beat = t * tau, sway = std::sin(beat), bounce = .5f - .5f * std::cos(2 * beat), h = Smooth(0, .4f, t);
        p.hipX = .075f * sway * h;
        p.rise = (-.035f - .04f * bounce) * h;
        p.a[Koshi][2] = 7 * sway * h; p.a[Koshi][1] = 10 * sway * h;
        p.a[Mune1][2] = -6 * sway * h; p.a[Mune1][1] = -8 * sway * h; p.a[Mune2][1] = -8 * sway * h; p.a[Mune1][0] = 4 * h;
        p.a[Kubi][2] = 3 * sway * h; p.a[Atama][0] = 6 * bounce * h - 2; p.a[Atama][1] = 7 * std::sin(beat * .5f) * h;
        for (int side = 0; side < 2; ++side) {
            const float up = .5f + .5f * (side ? -sway : sway), punch = .5f - .5f * std::cos(2 * beat + (side ? 3.14159265f : 0.0f));
            arm(side, {.55f, -.55f + .55f * up, .45f}, {.05f, .55f + .35f * up, .65f - .25f * up + .15f * punch}, -70);
        }
        p.curl[0] = p.curl[1] = 60;
        break;
    }
    case ThumbsUp: {
        const float h = Hold(t, 0, .35f, 1.8f, 2.4f), push = Hold(t, .3f, .55f, .9f, 1.3f);
        arm(0, {.30f, -.62f + .08f * push, .72f + .1f * push}, {.02f, .30f, .95f}, -90, 0);
        p.a[Mune2][1] = -6 * h; p.a[Atama][0] = 7 * push; p.a[Atama][2] = -3 * h;
        p.curl[0] = 88; p.thumb[0] = -.12f;
        break;
    }
    case PointAt: {
        const float h = Hold(t, 0, .3f, 1.9f, 2.4f), jab = Hold(t, .25f, .45f, .7f, 1.1f);
        arm(0, {.16f, -.10f + .04f * jab, .98f}, {.10f, -.02f, 1.0f}, 0, 0);
        p.a[Mune1][1] = -6 * h; p.a[Mune2][1] = -9 * h; p.a[SakoR][1] = -8 * h;
        p.a[Atama][1] = 6 * h; p.a[Atama][0] = 2 * h;
        p.curl[0] = 85; p.point[0] = 1;
        break;
    }
    case Shrug: {
        const float h = Hold(t, .05f, .45f, 1.3f, 1.9f);
        for (int side = 0; side < 2; ++side) arm(side, {.34f, -.90f, .16f}, {.72f, .10f, .62f}, -150, -18);
        p.a[SakoR][2] = 15 * h; p.a[SakoL][2] = -15 * h;
        p.a[Atama][2] = 9 * h; p.a[Atama][0] = -3 * h; p.a[Mune1][0] = -2 * h;
        p.curl[0] = p.curl[1] = 8;
        break;
    }
    case Taunt: {
        // "come on": the hand out, palm up, the fingers beckoning; the chin up, the weight back
        const float beckon = .5f - .5f * std::cos(t * tau * 1.9f), h = Hold(t, 0, .35f, 2.2f, 2.8f);
        arm(0, {.22f, -.56f, .78f}, {.04f, .10f + .16f * beckon, 1.0f}, -170, -14 + 30 * beckon);
        arm(1, {.50f, -.80f, -.12f}, {-.55f, -.50f, .40f}, 0, 0);    // the other fist on the hip
        p.a[Mune1][0] = -5 * h; p.a[Mune2][1] = -7 * h; p.a[Atama][0] = -8 * h; p.a[Atama][2] = 4 * h;
        p.hipZ = -.02f * h; p.hipX = -.02f * h;
        p.curl[0] = 12 + 66 * beckon; p.curl[1] = 80;
        break;
    }
    case Salute: {
        const float h = Hold(t, 0, .3f, 1.7f, 2.1f);
        arm(0, {.74f, .10f, .46f}, {-.78f, .56f, -.04f}, -20, 0);
        p.a[Mune1][0] = -3 * h; p.a[Mune2][0] = -2 * h; p.a[Atama][0] = -3 * h;
        p.curl[0] = 3; p.thumb[0] = .1f;
        break;
    }
    case Flex: {
        // both arms up to the sides, the fists turned in; the pose is squeezed again and again
        const float squeeze = .5f - .5f * std::cos(t * tau * .9f), h = Hold(t, 0, .4f, 2.6f, 3.2f);
        for (int side = 0; side < 2; ++side) arm(side, {.96f, .16f + .06f * squeeze, .0f}, {-.38f - .16f * squeeze, .90f, .06f}, -90, 20 * squeeze);
        p.a[Mune1][0] = -5 * h; p.a[Mune2][0] = -4 * h * squeeze; p.a[Atama][0] = -4 * h;
        p.rise = -.02f * h * squeeze;
        p.curl[0] = p.curl[1] = 90; p.thumb[0] = p.thumb[1] = .8f;
        break;
    }
    case Facepalm: {
        const float h = Hold(t, .05f, .6f, 2.4f, 3.1f), slow = std::sin(t * tau * .7f);
        arm(0, {.30f, -.58f, .76f}, {-.42f, .90f, -.10f}, -100, 0);
        p.a[Mune1][0] = 7 * h; p.a[Mune2][0] = 4 * h; p.a[Kubi][0] = 8 * h; p.a[Atama][0] = 16 * h; p.a[Atama][1] = 5 * slow * h;
        p.curl[0] = 10;
        break;
    }
    case Cry: {
        // both hands to the eyes, the head down, the shoulders shaking with each sob
        const float h = Hold(t, .05f, .7f, 3.4f, 4.1f), sob = (.5f + .5f * std::sin(t * tau * 1.3f)) * std::sin(t * tau * 6) * h;
        for (int side = 0; side < 2; ++side) arm(side, {.34f, -.50f, .80f}, {-.40f, .88f, -.24f}, -100, 0);
        p.a[Mune1][0] = 13 * h + 2 * sob; p.a[Mune2][0] = 9 * h; p.a[Kubi][0] = 8 * h; p.a[Atama][0] = 14 * h;
        p.a[SakoR][2] = 7 * h + 4 * sob; p.a[SakoL][2] = -7 * h - 4 * sob;
        p.rise = -.02f * h;
        p.curl[0] = p.curl[1] = 26;
        break;
    }
    case Nod: {
        const float h = Hold(t, 0, .2f, 1.4f, 1.8f), nod = .5f - .5f * std::cos(t * tau * 1.7f);
        p.a[Kubi][0] = 6 * nod * h; p.a[Atama][0] = (15 * nod - 3) * h; p.a[Mune2][0] = 2 * nod * h;
        break;
    }
    case ShakeHead: {
        const float h = Hold(t, 0, .2f, 1.5f, 1.9f), turn = std::sin(t * tau * 1.5f);
        p.a[Kubi][1] = 9 * turn * h; p.a[Atama][1] = 20 * turn * h; p.a[Atama][0] = 4 * h; p.a[Mune2][1] = -2 * turn * h;
        break;
    }
    default: break;
    }
    return e;
}
// Lays an emote over the pose `p` by `w`: its body angles and the hips' offsets are added, and each arm it sets is
// swung from where it points now to where the emote wants it (the arm bones' own entries in `body` are then unused,
// but for the hand's).
inline void Lay(Angles& p, const EmotePose& e, float w) {
    for (int j = 0; j < MainJoints; ++j) {
        const bool right = j >= KataR && j < TeR, left = j >= KataL && j < TeL;
        if ((right && e.arm[0].set) || (left && e.arm[1].set)) continue;
        for (int k = 0; k < 3; ++k) p.a[j][k] += e.body.a[j][k] * w;
    }
    p.rise += e.body.rise * w; p.hipX += e.body.hipX * w; p.hipZ += e.body.hipZ * w;
    for (int side = 0; side < 2; ++side) {
        if (e.body.curl[side] >= 0) p.curl[side] += (e.body.curl[side] - p.curl[side]) * w;
        p.thumb[side] += (e.body.thumb[side] - p.thumb[side]) * w;
        p.point[side] += (e.body.point[side] - p.point[side]) * w;
        const ArmPose& arm = e.arm[side];
        if (!arm.set) continue;
        const int kata = side ? KataL : KataR, ude = kata + 1, te = kata + 2;
        const Vec3 along{side ? -1.0f : 1.0f, 0, 0};
        // where the two bones point now
        const Mat shoulder = Euler(p.a[kata][0], p.a[kata][1], p.a[kata][2]);
        const Vec3 upperNow = Direction(shoulder, along);
        const Vec3 foreNow = Direction(Mul(shoulder, Euler(p.a[ude][0], p.a[ude][1], p.a[ude][2])), along);
        const Vec3 upper = Unit(upperNow + (arm.upper - upperNow) * w), fore = Unit(foreNow + (arm.fore - foreNow) * w);
        const Mat turned = Arc(along, upper);
        // the forearm's direction as its own joint sees it: the shoulder's turn taken back out
        const Vec3 local{turned.m[0] * fore.x + turned.m[4] * fore.y + turned.m[8] * fore.z, turned.m[1] * fore.x + turned.m[5] * fore.y + turned.m[9] * fore.z,
                         turned.m[2] * fore.x + turned.m[6] * fore.y + turned.m[10] * fore.z};
        const float twist = arm.twist * w * .5f;
        float found[3];
        // from w = 0 the angles go over to the ones found here in the first eighth: no jump as an emote starts
        const float take = (std::min)(w * 8, 1.0f);
        EulerOf(turned, found);
        Toward(p.a[kata], found, take);
        EulerOf(Mul(Arc(along, Unit(local)), Euler(twist, 0, 0)), found);
        Toward(p.a[ude], found, take);
        p.a[te][0] += twist; p.a[te][2] += (side ? -1.0f : 1.0f) * arm.hand * w;
    }
}
// Lays an emote's clip over the pose `p` by `w`, `t` seconds into it: the spine, the head and the arms the clip has go
// over to the clip's (the short way, as Toward goes), the hips move as they do in it. The legs and the hips' turn stay.
inline void Lay(Angles& p, const lounge_clips::EmoteClip& clip, float t, float w) {
    float turns = t / clip.seconds;
    turns = clip.loops ? turns - std::floor(turns) : std::clamp(turns, 0.0f, 1.0f);
    const float at = turns * (clip.frames - 1);
    const int from = (std::min)(int(at), clip.frames - 2), to = from + 1;
    const float u = at - from;
    for (int j = Mune1; j < lounge_clips::UpperJoints; ++j) {
        if (j == Koshi) continue;
        if (j >= SakoR && j <= TeR && !(clip.arms & 1)) continue;
        if (j >= SakoL && j <= TeL && !(clip.arms & 2)) continue;
        float now[3] = {clip.angles[from][j][0], clip.angles[from][j][1], clip.angles[from][j][2]};
        Toward(now, clip.angles[to][j], u);
        Toward(p.a[j], now, w);
    }
    p.hipX += (clip.hips[from][0] + (clip.hips[to][0] - clip.hips[from][0]) * u) * w;
    p.rise += (clip.hips[from][1] + (clip.hips[to][1] - clip.hips[from][1]) * u) * w;
    if (clip.curl >= 0)
        for (int side = 0; side < 2; ++side)
            if (clip.arms & (1 << side)) p.curl[side] += (clip.curl - p.curl[side]) * w;
}
// How much of the standing pose shows: none while walking or sitting. An emote takes the body above the hips from it.
inline float StandOf(const State& s) {
    auto left = [](float v) { return 1 - std::clamp(v, 0.0f, 1.0f); };
    return left(s.move) * left(s.sit) * left(s.soak);
}
inline Angles Of(const State& s) {
    const float move = std::clamp(s.move, 0.0f, 2.0f);
    // The stance is for standing: a walker stands on neither foot for long.
    // (A slow walk keeps part of the pose below it; with a lean to one side in it, the body hung over one leg for
    // seconds: a limp.)
    Angles p = Idle(s.time, 1 - (std::min)(move, 1.0f));
    if (const float stand = StandOf(s); stand > 0) {
        const Angles plain = p;
        Blend(p, Stand(s.time, s.female), stand);
        // an emote is laid over the plain idle; the hips and the legs keep the stance, so that no foot slides as it starts
        if (const float w = std::clamp(s.wave, 0.0f, 1.0f); w > 0) {
            for (int j = 0; j < MomoR; ++j)
                if (j != Koshi) Toward(p.a[j], plain.a[j], w);
            for (int i = 0; i < 2; ++i) p.curl[i] += (plain.curl[i] - p.curl[i]) * w;
        }
    }
    if (move > 0) {
        Angles stride = Cycled(WalkClip(s.female), s.phase, 24);
        if (move > 1) Blend(stride, Cycled(RunClip(s.female), s.phase, 55), move - 1);
        for (int j = MomoR; j < MainJoints; ++j) for (int k = 0; k < 3; ++k) stride.a[j][k] = p.a[j][k];
        // a slow walk swings less, a run never
        const float slow = std::clamp((s.stride - .5f) / .5f, .35f, 1.0f), size = slow + (1 - slow) * (std::max)(move - 1, 0.0f);
        Blend(p, stride, (std::min)(move, 1.0f) * size);
    }
    if (s.sit > 0) {
        const float sit = std::clamp(s.sit, 0.0f, 1.0f);
        Blend(p, Sit(s.time, s.female), sit);
        const float between = 4 * sit * (1 - sit);            // going down and getting up, the chest leans over the knees
        p.a[Mune1][0] += 20 * between; p.a[Mune2][0] += 10 * between; p.a[Atama][0] -= 12 * between;
    }
    if (s.soak > 0) Blend(p, Soak(s.time), std::clamp(s.soak, 0.0f, 1.0f));
    if (s.wave > 0) {
        const float w = std::clamp(s.wave, 0.0f, 1.0f);
        if (const lounge_clips::EmoteClip* clip = ClipOf(s.emote)) Lay(p, *clip, s.emoteTime, w);
        else Lay(p, EmoteOf(s.emote, s.emoteTime, s.time), w);
    }
    return p;
}

constexpr float kBlinkDegrees = 38;                           // the lid's vertices are only half bound to its joint
// A step cycle: for `duty` of it a foot is on the floor.
struct Gait {
    float duty, cycle;      // the cycle in metres
    float lift;             // how high the foot comes in the swing, metres
    float roll;             // how much of the clips' pitch the foot takes: a shorter step rolls less
    float run;              // 0..1: from the walk clip's foot to the run clip's
    bool female;
};
inline Gait GaitOf(float move, bool female = false) {
    const float r = std::clamp(move - 1, 0.0f, 1.0f);
    // as in the clips (bake_clips.mjs): the hips rise as soon as the clip's foot leaves, and take a later one with them
    return {.58f - .36f * r, Cycle(move), (female ? .08f : .09f) + .19f * r, 1, r, female};
}
// Where the ball of a foot is at `phase` of its own cycle (0: it lands): z ahead of the hips, the height above
// the floor and the foot's pitch. While the foot is down, z falls by exactly the ground the body covers.
inline void Step(const Gait& g, float phase, float& z, float& lift, float& pitch) {
    phase -= std::floor(phase);
    const float stance = g.duty * g.cycle, front = stance * .5f;
    const lounge_clips::StepClip &walk = WalkClip(g.female), &run = RunClip(g.female);
    using Curve = float[lounge_clips::FootSteps + 1];
    auto read = [&](const Curve& a, const Curve& b, float u) {
        const float at = std::clamp(u, 0.0f, 1.0f) * lounge_clips::FootSteps;
        const int i = (std::min)(int(at), lounge_clips::FootSteps - 1);
        const float f = at - float(i), va = a[i] + (a[i + 1] - a[i]) * f, vb = b[i] + (b[i + 1] - b[i]) * f;
        return va + (vb - va) * g.run;
    };
    if (phase < g.duty) {
        const float u = phase / g.duty;
        z = front - stance * u;
        lift = 0;
        pitch = read(walk.stancePitch, run.stancePitch, u) * g.roll;
    } else {
        const float u = (phase - g.duty) / (1 - g.duty);
        z = front - stance * (1 - read(walk.swingAhead, run.swingAhead, u));
        lift = g.lift * read(walk.swingLift, run.swingLift, u);
        pitch = read(walk.swingPitch, run.swingPitch, u) * g.roll;
    }
}

// Fills out[0 .. skeleton.count): the matrix that moves each joint's bind-pose points to where the state puts them.
inline void Pose(const Skeleton& k, State s, Mat* out) {
    for (float* v : {&s.phase, &s.move, &s.sit, &s.wave, &s.emoteTime, &s.stride, &s.soak, &s.time})
        if (!std::isfinite(*v)) *v = 0;                       // they pick table rows
    const Angles p = Of(s);
    const float move = std::clamp(s.move, 0.0f, 2.0f), sit = std::clamp(s.sit, 0.0f, 1.0f);
    const float stepping = (std::min)(move, 1.0f) * (1 - sit);            // how much the feet follow the step cycle
    Gait gait = GaitOf(move, s.female);
    {
        const float stride = std::clamp(s.stride, .3f, 1.0f); // shorter steps, lifted less
        gait.cycle *= stride; gait.lift *= .5f + .5f * stride; gait.roll *= .6f + .4f * stride;
    }
    Mat root;
    {
        root.m[7] = p.rise * k.pivot[MomoR].y;
        root.m[3] = p.hipX * k.pivot[MomoR].y; root.m[11] = p.hipZ * k.pivot[MomoR].y;
    }
    for (int j = 0; j < MainJoints; ++j) {
        const Mat local = About(k.pivot[j], Euler(p.a[j][0], p.a[j][1], p.a[j][2]));
        out[j] = Mul(kParent[j] < 0 ? root : out[kParent[j]], local);
    }
    const float apart = WalkClip(s.female).apart + (RunClip(s.female).apart - WalkClip(s.female).apart) * gait.run;
    // the legs: a place for each foot, then the hip and the knee that reach it
    Vec3 hip[2], knee[2], ankle[2];
    for (int side = 0; side < 2; ++side) {
        const int momo = side ? MomoL : MomoR, hiza = momo + 1, ashi = momo + 2, tsuma = momo + 3;
        const Vec3 ankleBind = k.pivot[ashi], ballBind = k.pivot[tsuma];
        hip[side] = Point(out[Koshi], k.pivot[momo]); knee[side] = Point(out[hiza], k.pivot[hiza]); ankle[side] = Point(out[ashi], ankleBind);
        // where the angles alone put the foot (standing, sitting), kept above the floor
        Vec3 ball = Point(out[ashi], ballBind);
        ball.x -= root.m[3]; ball.z -= root.m[11];            // the hips' own shift leaves the feet where they stand
        float pitch = 0;
        {
            const float least = FloorAt(s, ball.z) + ballBind.y;
            // standing, the feet are on the floor whatever the hips do; not down a whole step at an edge
            const float planted = (std::max)(least, ballBind.y - .2f);
            ball.y += (planted - ball.y) * StandOf(s);
            if (ball.y < least) ball.y = least;
        }
        const float toes = p.a[ashi][1] * (1 - stepping);     // the way the foot points
        if (stepping > 0) {
            float z, lift, tilt;
            Step(gait, s.phase + (side ? .5f : 0.0f), z, lift, tilt);
            const float heel = (std::max)(ballBind.z - ankleBind.z, 0.0f) + .05f;      // a landing heel is under the ball
            if (tilt < 0) lift += heel * std::sin(-tilt * 3.14159265f / 180);
            const Vec3 stepped{ballBind.x * apart, FloorAt(s, z) + ballBind.y + lift, z + k.pivot[momo].z};
            ball = ball + (stepped - ball) * stepping;
            pitch = tilt * stepping;
        }
        const Mat footTurn = Mul(Euler(0, toes, 0), Euler(pitch, 0, 0));
        Vec3 at = ball + Direction(footTurn, ankleBind - ballBind);
        const Vec3 h = hip[side];
        const float upper = Length(k.pivot[hiza] - k.pivot[momo]), lower = Length(ankleBind - k.pivot[hiza]);
        Vec3 d = at - h;
        float reach = Length(d);
        if (upper < 1e-4f || lower < 1e-4f || reach < 1e-5f) continue;
        const float most = (upper + lower) * .999f, least = std::abs(upper - lower) + .02f;
        if (reach > most || reach < least) {                  // out of the leg's reach: the foot comes off the floor
            const float to = std::clamp(reach, least, most);
            d = d * (to / reach); reach = to; at = h + d;
        }
        const Vec3 along = d * (1 / reach);
        const float a = (upper * upper - lower * lower + reach * reach) / (2 * reach);
        const float off = std::sqrt((std::max)(upper * upper - a * a, 0.0f));
        Vec3 pole{side ? -.12f : .12f, 0, 1};                 // the knee points ahead and a little outwards
        pole = Direction(Euler(0, toes, 0), pole);
        pole = pole - along * lounge_level::Dot(pole, along);
        if (Length(pole) < 1e-3f) pole = Vec3{0, 1, 0} - along * along.y;
        pole = pole * (1 / Length(pole));
        const Vec3 kn = h + along * a + pole * off;
        // each bone keeps its parent's turn and then swings the short way to its new direction
        Mat pelvis = out[Koshi]; pelvis.m[3] = pelvis.m[7] = pelvis.m[11] = 0;
        const Vec3 thighBind = (k.pivot[hiza] - k.pivot[momo]) * (1 / upper), shinBind = (ankleBind - k.pivot[hiza]) * (1 / lower);
        const Mat thigh = Mul(Arc(Direction(pelvis, thighBind), (kn - h) * (1 / upper)), pelvis);
        const Mat shin = Mul(Arc(Direction(thigh, shinBind), (at - kn) * (1 / lower)), thigh);
        out[momo] = Carry(k.pivot[momo], h, thigh);
        out[hiza] = Carry(k.pivot[hiza], kn, shin);
        out[ashi] = Carry(ankleBind, at, footTurn);
// the toes stay flat on the floor; a foot that is turned further than toes bend takes them along
        const float bent = pitch > 35 ? pitch - 35 : pitch < -15 ? pitch + 15 : 0;
        out[tsuma] = Carry(ballBind, Point(out[ashi], ballBind), Mul(Euler(0, toes, 0), Euler(bent, 0, 0)));
        knee[side] = kn; ankle[side] = at;
    }
    // how far each leg is ahead of (+) and behind (-) its hip, in degrees: skirts keep out of the legs' way
    float ahead[2], behind[2];
    for (int side = 0; side < 2; ++side) {
        const float toKnee = std::atan2(knee[side].z - hip[side].z, hip[side].y - knee[side].y) * 57.29578f;
        const float toAnkle = std::atan2(ankle[side].z - hip[side].z, hip[side].y - ankle[side].y) * 57.29578f;
        // less than the leg itself: a long skirt would open as wide as the stride and look like a bell
        ahead[side] = (.6f + .4f * sit) * (std::max)({toKnee, .7f * toAnkle, 0.0f});   // seated it lies on the thighs
        behind[side] = .4f * (std::min)({toKnee, .7f * toAnkle, 0.0f});
    }
    // the first finger of each hand (for pointing): of the fingers that start at the hand, the one nearest the thumb
    float first[2] = {-1e9f, -1e9f};
    auto thumbBone = [&](int j) { const Vec3 d = k.tip[j] - k.pivot[j]; return std::abs(d.z) > std::abs(d.x); };
    auto rootOf = [&](int j) { while (k.parent[j] >= MainJoints && k.kind[k.parent[j]] == Finger) j = k.parent[j]; return j; };
    if (p.point[0] > 0 || p.point[1] > 0)
        for (int j = MainJoints; j < k.count; ++j)
            if (k.kind[j] == Finger && k.parent[j] < MainJoints && !thumbBone(j)) {
                float& z = first[k.pivot[j].x > 0 ? 0 : 1];
                z = (std::max)(z, k.pivot[j].z);
            }
    const float blinkAt = std::fmod(s.time, 3.7f), blink = blinkAt < .16f ? std::sin(blinkAt * 3.14159265f / .16f) : 0.0f;
    for (int j = MainJoints; j < k.count; ++j) {
        const Mat& base = out[k.parent[j]];
        const Vec3 span = k.tip[j] - k.pivot[j];
        const float bindLength = Length(span);
        out[j] = base;
        if (bindLength < 1e-5f) continue;
        switch (k.kind[j]) {
        case Hang: {
            const Vec3 d = Direction(base, span) * (1 / bindLength), rootAt = Point(base, k.pivot[j]);
            // straight down, trailing a little when the avatar moves, with a slow sway of its own
            Vec3 down{.03f * std::sin(s.time * 1.3f + float(j)), -1, -.16f * move + .05f * move * std::sin(s.phase * 12.566f + float(j))};
            down = down * (1 / Length(down));
            const float room = rootAt.y - (FloorAt(s, rootAt.z) + .03f);              // a long one lies back on the floor
            if (-down.y * bindLength > room) {
                const float y = std::clamp(room / bindLength, -.2f, 1.0f), flat = std::sqrt(1 - y * y);
                const float across = std::hypot(down.x, down.z);
                down = across > 1e-4f ? Vec3{down.x / across * flat, -y, down.z / across * flat} : Vec3{0, -y, -flat};
            }
            out[j] = Mul(About(rootAt, Arc(d, down)), base);
            break;
        }
        case Skirt: {
            // a panel on the right follows the right leg, one in the middle the leg that is further out; the
            // front of the skirt goes with a leg that is ahead, the back with a leg that is behind
            const float x = k.pivot[j].x, z = k.pivot[j].z - k.pivot[MomoR].z;
            const float right = std::clamp(1 + x / .12f, 0.0f, 1.0f), left = std::clamp(1 - x / .12f, 0.0f, 1.0f);
            const float front = std::clamp(.5f + z / .16f, 0.0f, 1.0f);
            const float forward = (std::max)(ahead[0] * right, ahead[1] * left), back = (std::min)(behind[0] * right, behind[1] * left);
            const float angle = front * forward + (1 - front) * back;
            out[j] = Mul(About(Point(base, k.pivot[j]), Euler(-angle, 0, 0)), base);
            break;
        }
        case Finger: {
            Vec3 axis = Cross(span, Vec3{0, -1, 0});          // turns the finger towards the palm (palms down in the T pose)
            const float size = Length(axis);
            if (size < bindLength * .05f) break;
            axis = axis * (1 / size);
            const int hand = k.pivot[j].x > 0 ? 0 : 1;        // right, left
            float bend = p.curl[hand];
            const int start = rootOf(j);
            if (thumbBone(start)) bend *= p.thumb[hand];      // the thumb lies across
            else if (p.point[hand] > 0 && k.pivot[start].z >= first[hand] - .004f) bend += (3 - bend) * p.point[hand];
            out[j] = Mul(base, About(k.pivot[j], Turn(axis, bend)));
            break;
        }
        case Lid: {
            out[j] = Mul(base, About(k.pivot[j], Euler(kBlinkDegrees * blink, 0, 0)));
            break;
        }
        case Stiff: {
            const Vec3 rootAt = Point(base, k.pivot[j]), low = Point(base, k.tip[j]);
            const float floor = FloorAt(s, low.z) + .02f;
            if (low.y >= floor) break;
            const Vec3 d = low - rootAt;
            const float length = Length(d), across = std::hypot(d.x, d.z);
            if (length < 1e-4f) break;
            // the same heading, raised: the low point comes to the floor (or as near as the piece's length allows)
            const float y = std::clamp((floor - rootAt.y) / length, -1.0f, 1.0f), flat = std::sqrt(1 - y * y);
            const Vec3 to = across > 1e-4f ? Vec3{d.x / across * flat, y, d.z / across * flat} : Vec3{0, y, -flat};
            out[j] = Mul(About(rootAt, Arc(d * (1 / length), to)), base);
            break;
        }
        default: break;
        }
    }
}
} // namespace lounge_anim
