// Added fighters much taller than the game's (a `giant <body> <height>` line of added-fighters.txt): Tekken 8's Azazel, 4 m
// tall on a skeleton 1.8 times a man's.
//
// - Bodies. The game puts the 14 bodies an attack has to meet and the 8 that push the fighters apart on his bones, with the
//   sizes of a man's: attacks pass through him and the other one stands in his claws. They grow with him. The game's own
//   giant (the player's +1652, Mushroom Battle) would grow the model too, which is big already.
// - Distance. sub_822E1D60 puts the distance to each of the four players at +1456, which throws, moves and the CPU go by. The
//   game takes 600 mm a size off it for its own giants; so does this, for the others. His own moves are made for his size.
// - The fight's camera (sub_82543F68: out, two cameras, the two fighters; +0 eye, +16 the point it looks at, +56 field of
//   view) frames two men. It keeps its direction and the picture's lower edge, and goes back and up until he is in it.
// - Camera animations (added_fighters_scenes.cpp) are made for a man's head: the same shot, as much bigger, about his.
// - The wall of light behind an intro (sub_824FCF00: scene, side; the wall's object at the scene's +612, its effect at +228,
//   its place and scale at +328 of what +244 points to) is as big as a man's shots need: as much bigger, about his head too.
// - Throws (sub_8254EB50: camera, view +16, shot +304) and the round call (sub_82550C58) have cameras of their own.
//
// The game keeps for the fighters what the camera sees, so all that is remembered here is in the game's memory, on a page
// that each update writes, and a rewind puts it back. For the same reason the picture counts as 16:9 on every PC.
// The numbers are the TTT2 Wii U recompilation's (MIT), whose giant this follows.
#include "added_fighters_space.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <type_traits>

namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }

extern "C" PPC_FUNC(__imp__sub_822E1D60);
extern "C" PPC_FUNC(__imp__sub_82543F68);
extern "C" PPC_FUNC(__imp__sub_8253C408);
extern "C" PPC_FUNC(__imp__sub_8254EB50);
extern "C" PPC_FUNC(__imp__sub_82550C58);
extern "C" PPC_FUNC(__imp__sub_824FCF00);

using namespace added_fighters;

namespace {

constexpr uint32_t kPlayers = 0x82E88878;                 // the four
constexpr uint32_t kId = 84, kFloor = 72, kFrame = 212, kMove = 280, kGaps = 1456;
constexpr uint32_t kBodies = 2176, kBodySize = 24, kBodyCount = 14;     // place, half height, radius squared, radius
constexpr uint32_t kPushers = 2512, kPusherSize = 16, kPusherCount = 8; // place, radius
constexpr float kManHead = 1620, kManHeight = 1900, kFocus = 1042.5f, kNearest = 4600, kFarthest = 15000, kWide = 16.f / 9;
constexpr float kNone = std::numeric_limits<float>::infinity();

const Giant* Of(uint8_t* base, uint32_t player) { return player ? GiantOf(GRead32(base, player + kId)) : nullptr; }
bool IsPlayer(uint8_t* base, uint32_t player)
{
    for (uint32_t i = 0; i < 4; ++i)
        if (player && GRead32(base, kPlayers + 4 * i) == player) return true;
    return false;
}
bool Trace()
{
    static const bool on = std::getenv("TTT2_GIANT_TRACE") != nullptr;
    return on;
}

// ---- what is remembered ------------------------------------------------------------------------
struct Rise { uint32_t player, move, frame; float lowest, rose, speed; };
struct Place { uint32_t player; float x, z, staleX, staleZ; };
struct Contained { uint32_t camera; V eye, target, putEye, putTarget; };
struct Motion { uint32_t camera, player, frame, moved; V place, head, eye, target; };
constexpr uint32_t kMost = 4, kPage = 4096;
struct Memory
{
    uint32_t written, next;
    uint32_t pair[2];                                     // whom the fight's camera framed last,
    float lift, level;                                    // how far up it went for a giant, and its eye over its point
    Rise rises[kMost]; Place places[kMost]; Contained contained[2 * kMost]; Motion motions[kMost];
};
static_assert(std::is_trivially_copyable_v<Memory> && sizeof(Memory) <= kPage);

Memory* Remembered(uint8_t* base)                         // null: no memory for it
{
    static const uint32_t at = [] {
        const uint32_t p = xlive::GuestAlloc(2 * kPage);
        return p ? (p + kPage - 1) & ~(kPage - 1) : 0;
    }();
    return at ? reinterpret_cast<Memory*>(base + at) : nullptr;
}
template <class T, size_t N> T* Find(T (&all)[N], uint32_t T::*key, uint32_t value)
{
    for (T& t : all) if (t.*key == value) return &t;
    return nullptr;
}
template <class T, size_t N> T& Take(Memory& m, T (&all)[N], uint32_t T::*key, uint32_t value)   // (a new one is all zero)
{
    if (T* t = Find(all, key, value)) return *t;
    T* t = Find(all, key, 0u);
    if (!t) t = &all[m.next++ % N];
    *t = {};
    t->*key = value;
    return *t;
}

// ---- where a body is ---------------------------------------------------------------------------
struct Extent { float top = -kNone, bottom = kNone; };
Extent Reach(uint8_t* base, uint32_t player)              // (with a man's radii: a giant's have grown)
{
    Extent e;
    const Giant* g = Of(base, player);
    for (uint32_t i = 0; i < kBodyCount; ++i)
    {
        const uint32_t at = player + kBodies + kBodySize * i;
        const float y = GetF(base, at + 4), r = GetF(base, at + 20) / (g ? g->body : 1);
        if (!std::isfinite(y) || !(r >= 0 && r < 5000)) continue;
        e.top = (std::max)(e.top, y + r);
        e.bottom = (std::min)(e.bottom, y - r);
    }
    return e;
}
float Lowest(uint8_t* base, uint32_t player, const Extent& e)
{
    const float floor = GetF(base, player + kFloor);
    return std::isfinite(e.bottom) ? (std::max)(e.bottom, floor) : floor;
}
bool Middle(uint8_t* base, uint32_t player, float& x, float& z)
{
    uint32_t n = 0;
    x = z = 0;
    for (uint32_t i = 0; i < kBodyCount; ++i)
    {
        const V c = Get(base, player + kBodies + kBodySize * i);
        if (c.Finite()) { x += c.x; z += c.z; ++n; }
    }
    if (n) { x /= n; z /= n; }
    else { x = GetF(base, player); z = GetF(base, player + 8); }
    return n != 0;
}
V Head(uint8_t* base, uint32_t player, V head)            // the highest body's middle; `head` without one
{
    float highest = -kNone;
    for (uint32_t i = 0; i < kBodyCount; ++i)
    {
        const V c = Get(base, player + kBodies + kBodySize * i);
        if (c.Finite() && c.y > highest) { highest = c.y; head = c; }
    }
    return head;
}

// How fast the lowest point rises, mm a frame. A rise counts from its second frame: one alone is a new pose.
float Rising(Memory& m, uint8_t* base, uint32_t player, float lowest)
{
    const bool known = Find(m.rises, &Rise::player, player) != nullptr;
    Rise& r = Take(m, m.rises, &Rise::player, player);
    const uint32_t move = GRead32(base, player + kMove), frame = GRead32(base, player + kFrame);
    if (known && move == r.move && frame == r.frame) return r.speed;
    const float rose = known ? std::clamp(lowest - r.lowest, 0.f, 1000.f) : 0;
    r.speed = (std::min)(rose, r.rose);
    r.rose = rose; r.lowest = lowest; r.move = move; r.frame = frame;
    return r.speed;
}

// The body's middle across the floor. Put elsewhere (a round starts), the bodies follow a frame later: his place until then.
void Stands(Memory& m, uint8_t* base, uint32_t player, float& x, float& z)
{
    const bool known = Find(m.places, &Place::player, player) != nullptr;
    Place& p = Take(m, m.places, &Place::player, player);
    const float atX = GetF(base, player), atZ = GetF(base, player + 8);
    if (!known) p.staleX = p.staleZ = kNone;
    const bool some = Middle(base, player, x, z);
    if (known && std::hypot(atX - p.x, atZ - p.z) > 1000) { p.staleX = x; p.staleZ = z; }
    p.x = atX; p.z = atZ;
    if (some && x == p.staleX && z == p.staleZ) { x = atX; z = atZ; }
    else p.staleX = p.staleZ = kNone;
}

// ---- the fight's camera ------------------------------------------------------------------------
thread_local uint32_t t_framed[2];                        // the giants of the two while it runs, for their focus points
constexpr float kOverBody = 1.f / 6, kInFromSide = .65f;  // of his height
constexpr float kOtherUp = .85f;                          // the other one at most this far up the picture: the health bars
constexpr float kLead = 4;                                // frames: the camera eases after what it is given

void Frame(Memory& m, uint8_t* base, uint32_t camera, const uint32_t (&who)[2])
{
    const V eye = Get(base, camera), target = Get(base, camera + 16);
    const float fov = GetF(base, camera + 56), distance = (target - eye).Size();
    if (!(distance >= 100 && distance < 1e6f) || !(fov > 1 && fov < 170)) return;
    const V forward = (target - eye) * (1 / distance);
    const float across = std::hypot(forward.x, forward.z);
    if (across < .5f) return;                             // (from above: not a fight's)
    const float wide = std::tan(fov * 3.14159265f / 360), high = wide / kWide;
    float bottom = target.y - distance * high, top = target.y + distance * high, needed = distance;
    for (uint32_t p : who)
        if (const Giant* g = Of(base, p))
        {
            bottom = (std::min)(bottom, GetF(base, p + kFloor) + kFocus - kNearest * high);
            const Extent body = Reach(base, p);
            const float lowest = Lowest(base, p, body);
            top = (std::max)({ top, lowest + Rising(m, base, p, lowest) * kLead + g->height, body.top + g->height * kOverBody });
            float x, z;
            Stands(m, base, p, x, z);
            x -= target.x; z -= target.z;
            const float side = std::fabs(z * forward.x - x * forward.z) / across, depth = x * forward.x + z * forward.z;
            needed = (std::max)(needed, (side + g->height * kInFromSide) / wide - depth);
        }
    for (uint32_t p : who)
    {
        const Extent body = Reach(base, p);
        if (Of(base, p) || !std::isfinite(body.top)) continue;
        top = (std::max)(top, bottom + (body.top + Rising(m, base, p, Lowest(base, p, body)) * kLead - bottom) / kOtherUp);
    }
    needed = (std::min)((std::max)(needed, (top - bottom) / (2 * high)), kFarthest);
    if (!(needed > distance + .5f)) return;
    const V to{ target.x, bottom + needed * high, target.z };
    m.lift = to.y - target.y;
    m.level = -forward.y * needed;
    Put(base, camera + 16, to);
    Put(base, camera, to - forward * needed);
    if (Trace()) std::fprintf(stderr, "[giant] fight: %.0f to %.0f, distance %.0f -> %.0f, up %.0f\n", bottom, top, distance, needed, m.lift);
}

// A shot with both fighters in it: back along its line and up as little as that needs. The same shot is always moved from
// where the camera had it, never from where it was put.
void Contain(Memory& m, uint8_t* base, uint32_t camera, uint32_t eyeAt, uint32_t targetAt, uint32_t fovAt, float ceiling)
{
    constexpr float inside = .9f, halfWidth = .5f;        // of the half picture; of his height
    V eye = Get(base, camera + eyeAt), target = Get(base, camera + targetAt);
    Contained* kept = Find(m.contained, &Contained::camera, camera + eyeAt);
    if (kept && !(eye - kept->putEye).Size() && !(target - kept->putTarget).Size()) { eye = kept->eye; target = kept->target; }
    const bool giant = (IsPlayer(base, m.pair[0]) && Of(base, m.pair[0])) || (IsPlayer(base, m.pair[1]) && Of(base, m.pair[1]));
    if (!giant && !kept) return;
    Put(base, camera + eyeAt, eye);
    Put(base, camera + targetAt, target);
    if (!giant) { *kept = {}; return; }
    Contained& c = Take(m, m.contained, &Contained::camera, camera + eyeAt);
    c.eye = c.putEye = eye;
    c.target = c.putTarget = target;
    const float fov = GetF(base, camera + fovAt), reach = (target - eye).Size();
    if (!(reach > 1 && reach < 1e6f) || !(fov > 1 && fov < 170)) return;
    const V f = (target - eye) * (1 / reach);
    const float flat = std::hypot(f.x, f.z);
    if (flat < .2f) return;
    const V right{ -f.z / flat, 0, f.x / flat };
    const V up{ right.y * f.z - right.z * f.y, right.z * f.x - right.x * f.z, right.x * f.y - right.y * f.x };
    const float wide = std::tan(fov * 3.14159265f / 360), high = wide / kWide;
    struct Point { V at; float across, up; } points[2 * kBodyCount];
    uint32_t n = 0;
    float most = 0;
    for (uint32_t p : m.pair)
    {
        if (!IsPlayer(base, p)) continue;
        if (const Giant* g = Of(base, p))
        {
            const float lowest = Lowest(base, p, Reach(base, p));
            float x, z;
            Middle(base, p, x, z);
            points[n++] = { { x, lowest, z }, g->height * halfWidth, 0 };
            points[n++] = { { x, lowest + g->height, z }, g->height * halfWidth, 0 };
            most = (std::max)(most, g->height);
        }
        else for (uint32_t i = 0; i < kBodyCount; ++i)
        {
            const uint32_t at = p + kBodies + kBodySize * i;
            const V v = Get(base, at);
            const float r = GetF(base, at + 20);
            if (v.Finite() && r >= 0 && r < 5000) points[n++] = { v, r, r };
        }
    }
    const auto back = [&](float lift) {                   // (convex in the lift)
        float need = -kNone;
        for (uint32_t i = 0; i < n; ++i)
        {
            const Point& q = points[i];
            const V d = q.at - eye;
            const float x = d.Dot(right), y = d.Dot(up) - lift, z = d.Dot(f);
            need = (std::max)({ need, (std::fabs(x) + q.across) / (wide * inside) - z, (q.up - y) / (high * inside) - z, (y + q.up) / (high * ceiling) - z });
        }
        return need;
    };
    if (!n || !(back(0) > 0)) return;
    float low = 0, top = most;
    for (int i = 0; i < 40; ++i)
    {
        const float a = low + (top - low) / 3, b = top - (top - low) / 3;
        (back(a) <= back(b) ? top : low) = back(a) <= back(b) ? b : a;
    }
    const float lift = (low + top) / 2, far = std::clamp(back(lift), 0.f, kFarthest);
    c.putEye = eye - f * far + up * lift;
    c.putTarget = target + up * lift;
    Put(base, camera + eyeAt, c.putEye);
    Put(base, camera + targetAt, c.putTarget);
    if (Trace()) std::fprintf(stderr, "[giant] shot +%u of %08X: up %.0f, back %.0f\n", eyeAt, camera, lift, far);
}

// The round call comes round the two to where the fight's camera begins: up by what that went up, its eye only as it comes
// down to that camera's height. The one from above (18) slows into that camera's tilt.
void Call(const Memory& m, uint8_t* base, uint32_t camera, uint32_t state)
{
    if (!(m.lift > 0) || !((IsPlayer(base, m.pair[0]) && Of(base, m.pair[0])) || (IsPlayer(base, m.pair[1]) && Of(base, m.pair[1])))) return;
    V eye = Get(base, camera + 304), target = Get(base, camera + 320);
    if (!eye.Finite() || !target.Finite()) return;
    const float over = eye.y - target.y, top = m.level + 2 * m.lift;
    eye.y += m.lift * std::clamp(1 - (over - m.level) / (2 * m.lift), 0.f, 1.f);
    target.y += m.lift;
    if (state == 18 && top > m.lift)
        eye.y = target.y + (over >= top ? over - m.lift : m.level + m.lift * std::pow((std::max)(over, 0.f) / top, top / m.lift));
    PutF(base, camera + 304 + 4, eye.y);
    PutF(base, camera + 320 + 4, target.y);
    if (Trace()) std::fprintf(stderr, "[giant] round call %u: up %.0f\n", state, m.lift);
}
}

namespace added_fighters {

void GrowBodies(uint8_t* base, uint32_t player, bool push)
{
    const Giant* g = Of(base, player);
    if (!g) return;
    // (One tagged out is not sized, so it would grow a step with each update.)
    if (const uint32_t out = GRead32(base, player + 132); out != 0 && out != 2) return;
    const auto grow = [&](uint32_t at, float by) { PutF(base, at, GetF(base, at) * by); };
    for (uint32_t i = 0; push && i < kPusherCount; ++i) grow(player + kPushers + kPusherSize * i + 12, g->body);
    for (uint32_t i = 0; !push && i < kBodyCount; ++i)
    {
        const uint32_t at = player + kBodies + kBodySize * i;
        grow(at + 12, g->body);
        grow(at + 16, g->body * g->body);
        grow(at + 20, g->body);
    }
}

bool GiantShot(uint8_t* base, uint32_t camera, bool ran)
{
    if (!AnyGiants()) return false;
    Memory* const m = Remembered(base);
    const uint32_t player = GRead32(base, camera + 444);
    const Giant* g = IsPlayer(base, player) ? Of(base, player) : nullptr;
    if (!m) return false;
    Motion* s = Find(m->motions, &Motion::camera, camera);
    if (!ran)
    {
        if (s && s->moved)                                // the animation's own, should this frame leave the shot as it is
        {
            Put(base, camera + 304, s->eye);
            Put(base, camera + 320, s->target);
            s->moved = 0;
        }
        if (s && !g) *s = {};
        return g != nullptr;
    }
    if (!g) return false;                                 // (the frame gave it to another one)
    const uint32_t frame = GRead32(base, camera + 404);
    const bool starts = !s || s->player != player || frame < s->frame;
    if (!s) s = &Take(*m, m->motions, &Motion::camera, camera);
    if (starts) s->place = { GetF(base, player), GetF(base, player + kFloor) + kManHead, GetF(base, player + 8) };
    s->player = player; s->frame = frame;
    const V head = Head(base, player, s->place);
    s->head = starts ? head : s->head + (head - s->head) * .25f;
    s->eye = Get(base, camera + 304);
    s->target = Get(base, camera + 320);
    if (!s->eye.Finite() || !s->target.Finite()) return true;
    V eye = s->head + (s->eye - s->place) * g->body, target = s->head + (s->target - s->place) * g->body;
    const float fov = GetF(base, camera + 360);
    Keep(eye, target, s->head, fov, .75f);
    // One closer than his head, horns and shoulders (a man's face, for the donor) goes back along its line.
    const float reach = (target - eye).Size();
    if (fov > 1 && fov < 170 && reach > 1)
    {
        const V look = (target - eye) * (1 / reach);
        const float depth = (s->head - eye).Dot(look), wanted = g->height / 4 / (std::tan(fov * 3.14159265f / 360) / kWide);
        if (depth > 0 && depth < wanted) eye = eye - look * (wanted - depth);
    }
    Put(base, camera + 304, eye);
    Put(base, camera + 320, target);
    s->moved = 1;
    return true;
}
}

PPC_FUNC(sub_822E1D60)                                    // the distances between the four, each update
{
    __imp__sub_822E1D60(ctx, base);
    if (!AnyGiants()) return;
    if (Memory* const m = Remembered(base)) m->written = 1;               // (so a rewind has the page)
    for (uint32_t i = 0; i < 4; ++i)
    {
        const uint32_t player = GRead32(base, kPlayers + 4 * i);
        if (!player || Of(base, player)) continue;
        for (uint32_t j = 0; j < 4; ++j)
            if (const Giant* g = j == i ? nullptr : Of(base, GRead32(base, kPlayers + 4 * j)))
                PutF(base, player + kGaps + 4 * j, (std::max)(GetF(base, player + kGaps + 4 * j) - 600 * (g->body - 1), 0.f));
    }
}

PPC_FUNC(sub_8253C408)                                    // a fighter's focus point: (out, &fighter)
{
    const uint32_t out = ctx.r3.u32, player = ctx.r4.u32 ? GRead32(base, ctx.r4.u32) : 0;
    __imp__sub_8253C408(ctx, base);
    if (!player || (player != t_framed[0] && player != t_framed[1])) return;
    // As a man's would be: the game takes his root for it when he moves, twice as high as in his stance.
    const float floor = GetF(base, player + kFloor);
    PutF(base, out + 4, floor + (std::max)((GetF(base, out + 4) - floor) * kManHeight / Of(base, player)->height, kFocus));
}

PPC_FUNC(sub_82543F68)                                    // the camera of two fighters
{
    const uint32_t camera = ctx.r3.u32, who[2] = { ctx.r6.u32, ctx.r7.u32 };
    Memory* const m = AnyGiants() && who[0] && who[1] ? Remembered(base) : nullptr;
    if (!m) { __imp__sub_82543F68(ctx, base); return; }
    m->pair[0] = who[0]; m->pair[1] = who[1]; m->lift = 0;
    const bool one = Of(base, who[0]), two = Of(base, who[1]), runs = GRead32(base, who[0] + kMove) && GRead32(base, who[1] + kMove);
    t_framed[0] = one ? who[0] : 0; t_framed[1] = two ? who[1] : 0;
    __imp__sub_82543F68(ctx, base);
    t_framed[0] = t_framed[1] = 0;
    if ((one || two) && runs) Frame(*m, base, camera, who);
}

PPC_FUNC(sub_8254EB50)                                    // the throw camera's view: (camera, its view, its shot)
{
    const uint32_t camera = ctx.r3.u32;
    __imp__sub_8254EB50(ctx, base);
    Memory* const m = AnyGiants() ? Remembered(base) : nullptr;
    if (!m) return;
    bool plays = false;                                   // (else its shot is the fight's camera's)
    for (uint32_t at : { 424u, 428u, 432u })
        if (const uint32_t shot = GRead32(base, camera + at); shot && GRead32(base, shot + 764)) plays = true;
    if (plays) Contain(*m, base, camera, 16, 32, 72, 2 * kOtherUp - 1);
}

PPC_FUNC(sub_82550C58)                                    // the round call's camera
{
    const uint32_t camera = ctx.r3.u32;
    __imp__sub_82550C58(ctx, base);
    const uint32_t state = GRead32(base, camera + 408);   // (the frame that ends it puts its idle shot there)
    if (Memory* const m = AnyGiants() && state >= 17 && state <= 19 ? Remembered(base) : nullptr) Call(*m, base, camera, state);
}

PPC_FUNC(sub_824FCF00)                                    // the wall of light of a side's intro: set up and placed
{
    const uint32_t scene = ctx.r3.u32, side = ctx.r4.u32;
    __imp__sub_824FCF00(ctx, base);
    if (!AnyGiants() || side > 1) return;
    PPCContext c = ctx;
    c.r3.u64 = side;
    sub_824CB300(c, base);                                // whom it is for
    const uint32_t player = c.r3.u32, wall = GRead32(base, scene + 612), at = wall ? GRead32(base, wall + 244) : 0;
    const Giant* g = IsPlayer(base, player) ? Of(base, player) : nullptr;
    if (!g || !at || !GRead32(base, wall + 228)) return;
    const V stands{ GetF(base, player), GetF(base, player + kFloor), GetF(base, player + 8) }, man{ stands.x, stands.y + kManHead, stands.z };
    V head = Head(base, player, man);                     // (still in his last pose, or where he was: over his place then)
    if (!((head - man).Size() < g->height)) head = { stands.x, stands.y + kManHead * g->body, stands.z };
    const V place = head + (Get(base, at + 328) + Get(base, scene + 624) - man) * g->body;
    if (!place.Finite()) return;
    constexpr float kMargin = 1.4f;                       // his shots turn to his head and go back for a close-up
    c = ctx;
    c.r3.u64 = wall + 228;
    c.f1.f64 = place.x; c.f2.f64 = place.y; c.f3.f64 = place.z;
    sub_824DFFB0(c, base);
    c = ctx;
    c.r3.u64 = wall + 228;
    c.f1.f64 = GetF(base, at + 340) * g->body * kMargin;
    sub_824DFFC8(c, base);
    if (Trace()) std::fprintf(stderr, "[giant] wall: %.0f %.0f %.0f, head %.0f %.0f %.0f\n", place.x, place.y, place.z, head.x, head.y, head.z);
}
