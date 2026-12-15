// Motion of a fighter avatar in the lounge: the skeleton's main joints turned by formulas of time (idle, walk, run,
// sit, wave), blended by a small state that follows what the avatar does. No motion data of the game is used.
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

// What the avatar is doing, as blend weights that Advance() moves a little each frame.
constexpr int FloorSamples = 5;
constexpr float kFloorStep = .3f;                             // metres between the floor samples
struct State {
    float phase = 0;        // place in the step cycle, 0..1
    float move = 0;         // 0 standing, 1 walking, 2 running
    float sit = 0;          // 0..1
    float wave = 0;         // 0..1
    float time = 0;         // seconds, for breathing and the wave
    // the floor's height above the avatar's own origin at z = -2, -1, 0, 1, 2 steps of kFloorStep along its facing
    float floor[FloorSamples] = {};
};
constexpr float kWalkCycle = 1.7f, kRunCycle = 3.2f;          // metres covered by one step cycle (two steps)
inline float Cycle(float move) { return move <= 1 ? kWalkCycle : kWalkCycle + (kRunCycle - kWalkCycle) * (std::min)(move - 1, 1.0f); }
inline void Advance(State& s, float dt, float speed, bool seated, bool waving) {
    if (!std::isfinite(dt) || dt <= 0) return;
    dt = (std::min)(dt, .1f);
    if (!std::isfinite(speed) || speed < 0) speed = 0;
    const float target = seated || speed < .4f ? 0.0f : speed < 4.5f ? 1.0f : 2.0f;
    s.move += (target - s.move) * (1 - std::exp(-9 * dt));
    s.sit += ((seated ? 1.0f : 0.0f) - s.sit) * (1 - std::exp(-7 * dt));
    s.wave += ((waving && !seated ? 1.0f : 0.0f) - s.wave) * (1 - std::exp(-10 * dt));
    s.phase += speed * dt / Cycle(s.move);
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
struct Angles {
    float a[MainJoints][3] = {};
    float rise = 0;
};
inline void Blend(Angles& into, const Angles& other, float weight) {
    for (int j = 0; j < MainJoints; ++j)
        for (int k = 0; k < 3; ++k) into.a[j][k] += (other.a[j][k] - into.a[j][k]) * weight;
    into.rise += (other.rise - into.rise) * weight;
}
// Arms down from the T pose (`lower`), swung forward (`forward`, each side) and bent at the elbow.
inline void Arms(Angles& p, float lower, float forwardR, float forwardL, float elbowR, float elbowL) {
    p.a[KataR][2] = -lower; p.a[KataL][2] = lower;
    p.a[KataR][0] = -forwardR; p.a[KataL][0] = -forwardL;
    p.a[UdeR][1] = -elbowR; p.a[UdeL][1] = elbowL;
}
inline Angles Idle(float t) {
    Angles p;
    const float breath = std::sin(t * 1.6f);
    Arms(p, 76, 3 + breath, 3 + breath, 14 + breath, 14 + breath);
    p.a[Mune1][0] = breath;
    p.a[SakoR][2] = 1.5f * breath; p.a[SakoL][2] = -1.5f * breath;
    p.a[Mune2][1] = 2 * std::sin(t * .45f);
    p.a[Atama][1] = 5 * std::sin(t * .31f + 1); p.a[Atama][0] = 1.5f * std::sin(t * .53f);
    return p;
}
// The body above the legs in a step cycle. The right foot lands at phase 0 and is behind half a cycle later; an
// arm swings against the leg of its side.
inline Angles Walk(float phase) {
    Angles p;
    const float s = std::cos(phase * 6.2831853f + .9f);       // + while the right leg is ahead
    Arms(p, 76, 2 - 20 * s, 2 + 20 * s, 20 + 10 * (std::max)(0.0f, -s), 20 + 10 * (std::max)(0.0f, s));
    p.a[Mune1][0] = 3; p.a[Mune1][1] = 5 * s;
    p.a[Koshi][1] = -4 * s;
    p.a[Atama][1] = -3 * s;
    return p;
}
inline Angles Run(float phase) {
    Angles p;
    const float s = std::cos(phase * 6.2831853f + .9f);
    Arms(p, 72, -34 * s, 34 * s, 80, 80);
    p.a[Mune1][0] = 10; p.a[Mune1][1] = 8 * s;
    p.a[Koshi][1] = -6 * s;
    p.a[Atama][0] = -6; p.a[Atama][1] = -4 * s;
    return p;
}
inline Angles Sit(float t) {
    Angles p = Idle(t);
    Arms(p, 58, 38, 38, 62, 62);
    for (int momo : {int(MomoR), int(MomoL)}) { p.a[momo][0] = -84; p.a[momo + 1][0] = 84; }
    p.a[MomoR][2] = 6; p.a[MomoL][2] = -6;
    p.a[Mune1][0] += 4;
    p.rise = -.94f;                                           // the seat's top is where the avatar stands
    return p;
}
inline Angles Of(const State& s) {
    Angles p = Idle(s.time);
    const float move = std::clamp(s.move, 0.0f, 2.0f);
    if (move > 0) {
        Angles stride = Walk(s.phase);
        if (move > 1) Blend(stride, Run(s.phase), move - 1);
        for (int j = MomoR; j < MainJoints; ++j) for (int k = 0; k < 3; ++k) stride.a[j][k] = p.a[j][k];
        Blend(p, stride, (std::min)(move, 1.0f));
    }
    if (s.sit > 0) Blend(p, Sit(s.time), std::clamp(s.sit, 0.0f, 1.0f));
    if (s.wave > 0) {                                         // the right hand up, the forearm swinging
        const float w = std::clamp(s.wave, 0.0f, 1.0f);
        const float target[2][3] = {{0, 0, 15}, {0, 0, 70 + 22 * std::sin(s.time * 9)}};
        for (int k = 0; k < 3; ++k) {
            p.a[KataR][k] += (target[0][k] - p.a[KataR][k]) * w;
            p.a[UdeR][k] += (target[1][k] - p.a[UdeR][k]) * w;
        }
        p.a[Atama][2] += (4 - p.a[Atama][2]) * w;
    }
    return p;
}

constexpr float kBlinkDegrees = 38;                           // the lid's vertices are only half bound to its joint
// A step cycle: for `duty` of it a foot is on the floor.
struct Gait {
    float duty, cycle;      // the cycle in metres
    float lift;             // how high the foot comes in the swing, metres
    float toeOff, strike;   // the foot's pitch in degrees (+ heel up) as it leaves the floor and as it lands
    float sink;             // how far the hips come down, as a fraction of the leg's length
};
inline Gait GaitOf(float move) {
    const float r = std::clamp(move - 1, 0.0f, 1.0f);
    return {.56f - .20f * r, Cycle(move), .07f + .11f * r, 32 + 20 * r, -12 + 6 * r, .05f + .04f * r};
}
// Where the ball of a foot is at `phase` of its own cycle (0: it lands): z ahead of the hips, the height above
// the floor and the foot's pitch. While the foot is down, z falls by exactly the ground the body covers.
inline void Step(const Gait& g, float phase, float& z, float& lift, float& pitch) {
    phase -= std::floor(phase);
    const float stance = g.duty * g.cycle, front = stance * .5f;
    auto smooth = [](float u) { u = std::clamp(u, 0.0f, 1.0f); return u * u * (3 - 2 * u); };
    if (phase < g.duty) {
        const float u = phase / g.duty;
        z = front - stance * u;
        lift = 0;
        pitch = u < .15f ? g.strike * (1 - u / .15f) : g.toeOff * smooth((u - .6f) / .4f);
    } else {
        const float u = (phase - g.duty) / (1 - g.duty);
        z = front - stance * (1 - smooth(u));
        lift = g.lift * std::sin(3.14159265f * u);
        pitch = g.toeOff + (g.strike - g.toeOff) * smooth(u * 1.5f);
    }
}

// Fills out[0 .. skeleton.count): the matrix that moves each joint's bind-pose points to where the state puts them.
inline void Pose(const Skeleton& k, const State& s, Mat* out) {
    const Angles p = Of(s);
    const float move = std::clamp(s.move, 0.0f, 2.0f), sit = std::clamp(s.sit, 0.0f, 1.0f);
    const float stepping = (std::min)(move, 1.0f) * (1 - sit);            // how much the feet follow the step cycle
    const Gait gait = GaitOf(move);
    const float leg = Length(k.pivot[HizaR] - k.pivot[MomoR]) + Length(k.pivot[AshiR] - k.pivot[HizaR]);
    Mat root;
    {
        const float bounce = std::cos(s.phase * 12.566371f + 1.0f);       // twice a cycle
        root.m[7] = p.rise * k.pivot[MomoR].y - stepping * leg * (gait.sink + .012f * (move > 1 ? 2.0f : 1.0f) * bounce);
    }
    for (int j = 0; j < MainJoints; ++j) {
        const Mat local = About(k.pivot[j], Euler(p.a[j][0], p.a[j][1], p.a[j][2]));
        out[j] = Mul(kParent[j] < 0 ? root : out[kParent[j]], local);
    }
    // the legs: a place for each foot, then the hip and the knee that reach it
    Vec3 hip[2], knee[2], ankle[2];
    for (int side = 0; side < 2; ++side) {
        const int momo = side ? MomoL : MomoR, hiza = momo + 1, ashi = momo + 2, tsuma = momo + 3;
        const Vec3 ankleBind = k.pivot[ashi], ballBind = k.pivot[tsuma];
        hip[side] = Point(out[Koshi], k.pivot[momo]); knee[side] = Point(out[hiza], k.pivot[hiza]); ankle[side] = Point(out[ashi], ankleBind);
        // where the angles alone put the foot (standing, sitting), kept above the floor
        Vec3 ball = Point(out[ashi], ballBind);
        float pitch = 0;
        {
            const float least = FloorAt(s, ball.z) + ballBind.y;
            if (ball.y < least) ball.y = least;
        }
        if (stepping > 0) {
            float z, lift, tilt;
            Step(gait, s.phase + (side ? .5f : 0.0f), z, lift, tilt);
            const float heel = (std::max)(ballBind.z - ankleBind.z, 0.0f) + .05f;      // a landing heel is under the ball
            if (tilt < 0) lift += heel * std::sin(-tilt * 3.14159265f / 180);
            const Vec3 stepped{ballBind.x * .8f, FloorAt(s, z) + ballBind.y + lift, z + k.pivot[momo].z};
            ball = ball + (stepped - ball) * stepping;
            pitch = tilt * stepping;
        }
        const Mat footTurn = Euler(pitch, 0, 0);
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
        out[tsuma] = Carry(ballBind, Point(out[ashi], ballBind), Mat{});   // the toes stay flat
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
    const float curl = 18 + 37 * std::clamp(move - 1, 0.0f, 1.0f) + 6 * sit;         // degrees a knuckle: a fist when running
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
            float bend = curl;
            if (k.pivot[j].x > 0) bend += (4 - bend) * std::clamp(s.wave, 0.0f, 1.0f);   // the open right hand waves
            if (std::abs(span.z) > std::abs(span.x)) bend *= .4f;                     // the thumb lies across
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
