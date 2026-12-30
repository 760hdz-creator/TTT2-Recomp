// 2D jumps and air moves of the added Tekken 7 fighters (Akuma, Geese, some of Noctis's): physics instead of the animation.
// The converter leaves these properties in the moves, of numbers the game passes over (value: bytes A B C D; A the speed up in
// mm a frame, B ten times the gravity in mm a frame a frame; the game's own is 6.0):
//   0x8226 an arc starts where the fighter is
//   0x822D a jump whose arc is in its animation (D: the frame it begins), so that an air move can go on with it
//   0x822C this air move goes on with the arc
//   0x8251 the arc's speed and gravity in percent, two bytes for a rising one, two for a falling one
//   0x8252 the arc stands still (1) or goes on (0)
// The jump's height is in its animation (the fighter's own height stays 0), the air move's in the fighter. An air move holds its
// last frame until the floor, then goes to its landing. A jump slowed by speed rows (0x812A) flies in the game's frames all the
// same, so its arc's time is counted through them.
//
// What is remembered between frames is on a page in the game's memory that every update writes: a rewind puts it back.
//
// The game functions used: sub_82320C88 (fighter) its physics, once a frame, again for the objects at +164; sub_82396198
// (fighter) -> how much of a frame passes (slow motion).
#include "added_fighters_space.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }

extern "C" PPC_FUNC(__imp__sub_82320C88);

namespace {
using added_fighters::GetF;
using added_fighters::PutF;
constexpr uint32_t kFighterTable = 0x82E88878, kPlayers = 4, kGameGravity = 0x82024200;     // f32 6.0
constexpr uint32_t kY = 4, kId = 84, kGravityMode = 132, kFrame = 212, kFrame2 = 240, kFrameF = 248, kFrameF2 = 252, kFrameFixed = 256;
constexpr uint32_t kMove = 280, kSpeedUp = 360, kHold = 424, kHover = 901;
constexpr uint32_t kGroundFall = 0x48, kProperties = 0x50, kProperty = 12, kMostProperties = 256;     // of a move
constexpr uint32_t kArc = 0x8226, kAirMove = 0x822C, kBaked = 0x822D, kScale = 0x8251, kStill = 0x8252;
constexpr uint32_t kSpeedRow = 0x812A, kFromTheStart = 0x8001, kUntilTheFloor = 2, kFree = 0xFFFFFFFF;
constexpr float kFullSpeed = 4096;

enum Mode : uint32_t { None, InAnimation, Physics };
// The page: these words for each of the four fighters.
enum Word : uint32_t { WMode, WMove, WSpeed, WGravity, WBegin, WTime, WY, WUp, WStill, WScaledMove, WScaledFrame, WScale, WScaleFrom, Words };
constexpr uint32_t kPage = 4096;

uint32_t State()
{
    static const uint32_t at = [] {
        const uint32_t p = xlive::GuestAlloc(2 * kPage);
        return p ? (p + kPage - 1) & ~(kPage - 1) : 0;
    }();
    return at;
}
bool Trace() { static const bool on = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr; return on; }

struct Arc
{
    uint8_t* base;
    uint32_t at;
    uint32_t Get(Word w) const { return GRead32(base, at + 4 * w); }
    float F(Word w) const { return GetF(base, at + 4 * w); }
    void Set(Word w, uint32_t v) const { GWrite32(base, at + 4 * w, v); }
    void SetF(Word w, float v) const { PutF(base, at + 4 * w, v); }
    void Clear() const { for (uint32_t w = 0; w < WScale; ++w) Set(Word(w), 0); }           // the scale waits for the next air move
};

// One of the four that is an added fighter; at 0: not.
Arc ArcOf(uint8_t* base, uint32_t player)
{
    if (added_fighters::Active() && State() && player)
        for (uint32_t i = 0; i < kPlayers; ++i)
            if (GRead32(base, kFighterTable + 4 * i) == player && added_fighters::Has(base, GRead32(base, player + kId)))
                return { base, State() + 4 * Words * i };
    return { base, 0 };
}

float SlowMotion(const PPCContext& ctx, uint8_t* base, uint32_t player)
{
    PPCContext c = ctx;
    c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    c.r3.u64 = player;
    sub_82396198(c, base);
    return float(c.f1.f64);
}

void SetFrame(uint8_t* base, uint32_t player, uint32_t frame)
{
    GWrite32(base, player + kFrame, frame);
    GWrite32(base, player + kFrame2, frame);
    GWrite32(base, player + kFrameFixed, frame << 12);
    PutF(base, player + kFrameF, float(int32_t(frame)));
    PutF(base, player + kFrameF2, float(int32_t(frame)));
}

// The game's frames the move takes from its frame `from` to `to`: each speed row holds from its frame on (kFullSpeed: 1).
float Time(uint8_t* base, uint32_t move, int32_t from, int32_t to)
{
    struct Speed { float at, v; } speeds[16];
    uint32_t n = 0;
    uint32_t row = GRead32(base, move + kProperties);
    for (uint32_t i = 0; row && i < kMostProperties && n < 16; ++i, row += kProperty)
    {
        const uint32_t frame = GRead32(base, row), id = GRead32(base, row + 4);
        if (!frame && !id) break;
        if (id == kSpeedRow && (frame < 0x4000 || frame == kFromTheStart))
            speeds[n++] = { frame == kFromTheStart ? 1.f : float(frame), float(GRead32(base, row + 8)) };
    }
    std::stable_sort(speeds, speeds + n, [](const Speed& a, const Speed& b) { return a.at != b.at ? a.at < b.at : a.v < b.v; });
    const float end = float(to);
    float time = 0, at = float(from), v = kFullSpeed;
    for (uint32_t i = 0; i < n; ++i)
        if (speeds[i].at <= float(from) && speeds[i].v > 0) v = speeds[i].v;
    for (uint32_t i = 0; i < n; ++i)
    {
        if (speeds[i].at <= float(from) || speeds[i].at >= end) continue;
        time += (speeds[i].at - at) * kFullSpeed / v;
        at = speeds[i].at;
        if (speeds[i].v > 0) v = speeds[i].v;
    }
    return time + (std::max)(0.f, end - at) * kFullSpeed / v;
}

// Speed up and gravity by the value's percents for the way the arc goes (none at its top).
void Scale(uint32_t value, float& up, float& gravity)
{
    const uint32_t pair = up > 0 ? value >> 16 : up < 0 ? value : 0x6464;
    up *= float(pair >> 8 & 0xFF) / 100;
    gravity *= float(pair & 0xFF) / 100;
}

void Fly(uint8_t* base, uint32_t player, const Arc& arc, uint32_t move, float up)
{
    PutF(base, player + kSpeedUp, up);
    base[player + kHover] = 0;
    arc.Set(WMode, Physics);
    arc.Set(WMove, move);
}
}

// A move property or a cancel row's action (sub_822EB118, added_fighters_scenes.cpp); each property comes twice, pass 1 and pass 0.
void added_fighters::ArcProperty(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass)
{
    if (id != kArc && id != kAirMove && id != kBaked && id != kScale && id != kStill) return;
    if (pass && id != kScale && id != kStill) return;
    const Arc arc = ArcOf(base, player);
    if (!arc.at) return;
    const uint32_t move = GRead32(base, player + kMove), frame = GRead32(base, player + kFrame), mode = arc.Get(WMode), was = arc.Get(WMove);
    if (Trace())
        std::fprintf(stderr, "[fighters] arc %08X: %04X %08X, frame %u, mode %u%s, y %.0f, up %.1f\n", player, id, value, frame, mode,
                     was == move ? "" : ", a new move", GetF(base, player + kY), GetF(base, player + kSpeedUp));
    if (id == kStill) { arc.Set(WStill, value != 0); return; }
    if (id == kScale)
    {
        if (mode != Physics || was != move)               // taken with the row of a jump: for the air move it starts
        {
            arc.Set(WScale, value);
            arc.Set(WScaleFrom, move);
            return;
        }
        if (arc.Get(WScaledMove) == move && arc.Get(WScaledFrame) == frame) return;
        arc.Set(WScaledMove, move);
        arc.Set(WScaledFrame, frame);
        float up = GetF(base, player + kSpeedUp), gravity = arc.F(WGravity);
        Scale(value, up, gravity);
        PutF(base, player + kSpeedUp, up);
        arc.SetF(WUp, up);
        arc.SetF(WGravity, gravity);
        return;
    }
    // The scale a row took, for the air move that goes on now; any other move drops it.
    uint32_t scale = 0;
    if (const uint32_t from = arc.Get(WScaleFrom); from && was != move)
    {
        if (id == kAirMove && (from == was || from == move)) scale = arc.Get(WScale);
        if (id == kAirMove || from != move) arc.Set(WScaleFrom, 0);
    }
    const float speed = float(value >> 24), gravity = float(value >> 16 & 0xFF) / 10;
    if (id == kBaked)
    {
        arc.Clear();
        arc.Set(WMode, InAnimation);
        arc.Set(WMove, move);
        arc.SetF(WSpeed, speed);
        arc.SetF(WGravity, gravity);
        arc.Set(WBegin, value & 0xFF);
        arc.SetF(WTime, Time(base, move, int32_t(value & 0xFF), int32_t(frame)));
    }
    else if (id == kAirMove)
    {
        if (was == move || mode == None) return;          // it comes on every frame
        float up = arc.F(WUp), fall = arc.F(WGravity);
        if (mode == InAnimation)
        {
            const float n = (std::max)(0.f, arc.F(WTime));
            PutF(base, player + kY, (std::max)(1.f, n * arc.F(WSpeed) - fall * n * (n + 1) / 2));
            up = arc.F(WSpeed) - fall * n;
        }
        else PutF(base, player + kY, arc.F(WY));
        if (scale) Scale(scale, up, fall);
        arc.SetF(WGravity, fall);
        Fly(base, player, arc, move, up);
    }
    else
    {
        // The game lifts some moves to their pose's height as they start: back to where the move before left the fighter.
        if (mode != InAnimation && was && was != move) PutF(base, player + kY, arc.F(WY));
        const uint32_t still = mode != None ? arc.Get(WStill) : 0;       // an arc on the way keeps standing still
        if (mode != Physics) { arc.Clear(); arc.Set(WStill, still); }
        arc.SetF(WGravity, gravity);
        PutF(base, player + kY, (std::max)(1.f, GetF(base, player + kY)));
        Fly(base, player, arc, move, speed);
    }
}

PPC_FUNC(sub_82320C88)                                    // a fighter's physics, once a frame: (fighter)
{
    static int depth = 0;                                 // it calls itself for what the fighter holds
    const PPCContext caller = ctx;
    const uint32_t player = ctx.r3.u32;
    const Arc arc = depth ? Arc{ base, 0 } : ArcOf(base, player);
    const uint32_t mode = arc.at ? arc.Get(WMode) : uint32_t(None);
    const float y = arc.at ? GetF(base, player + kY) : 0, up = arc.at ? GetF(base, player + kSpeedUp) : 0;
    const bool still = mode == Physics && arc.Get(WStill) && y > 0 && GRead32(base, player + kMove) == arc.Get(WMove);
    if (mode == Physics)
    {
        const float own = GetF(base, kGameGravity);
        const uint32_t falls = GRead32(base, player + kGravityMode);
        if (still) PutF(base, player + kSpeedUp, own * SlowMotion(caller, base, player));       // what the game takes off
        else if ((falls == 0 || falls == 2) && y > 0 && !base[player + kHover])
            PutF(base, player + kSpeedUp, up - (arc.F(WGravity) - own) * SlowMotion(caller, base, player));
    }
    ++depth;
    __imp__sub_82320C88(ctx, base);
    --depth;
    if (!arc.at) return;
    const uint32_t move = GRead32(base, player + kMove);
    if (still && move == arc.Get(WMove))
    {
        PutF(base, player + kY, y);
        PutF(base, player + kSpeedUp, up);
    }
    if (mode == InAnimation)
    {
        if (move == arc.Get(WMove)) arc.SetF(WTime, Time(base, move, int32_t(arc.Get(WBegin)), int32_t(GRead32(base, player + kFrame))));
        else arc.Set(WMode, None);                        // landed, hit
    }
    else if (mode == Physics && move != arc.Get(WMove))
    {
        if (GRead32(base, player + kHold) == kUntilTheFloor) GWrite32(base, player + kHold, kFree);
        arc.Set(WMode, None);
    }
    else if (mode == Physics && GetF(base, player + kY) > 0)
    {
        GWrite32(base, player + kHold, kUntilTheFloor);
        arc.SetF(WUp, GetF(base, player + kSpeedUp));
    }
    else if (mode == Physics)                             // the floor
    {
        GWrite32(base, player + kHold, kFree);
        const int32_t landing = int32_t(GRead32(base, move + kGroundFall));
        if (landing > 0 && int32_t(GRead32(base, player + kFrame)) < landing) SetFrame(base, player, uint32_t(landing));
        arc.Set(WMode, None);
        if (Trace()) std::fprintf(stderr, "[fighters] arc %08X: the floor, frame %u\n", player, GRead32(base, player + kFrame));
    }
    // Where the fighter is, for an arc the next move starts (and the page is written in every update).
    arc.SetF(WY, GetF(base, player + kY));
    if (arc.Get(WMode) != None) return;
    arc.Set(WMove, move);
    arc.Set(WStill, 0);
}
