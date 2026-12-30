// Damage rules of Tekken 7 that this game does not have:
//
//  - Geese's combos on a standing opponent lose damage with every hit after the second (a curve of his alone, in Tekken 7's code and
//    not in his moves).
//  - A hit that goes on into a throw (Noctis's Warp-Strikes) deals the throw's part as throw damage, which the game never scales:
//    in a juggle it would come whole. It takes the share the hit before it had.
//
// sub_822E63E8 (hit fighter, attacker, result) works out one hit: result +40 the attack's own damage, +44, +48,
// +52, +56 its four sums (nothing for a blocked one: the gauges get the +40 of those), +60 its flags. The share
// in the air comes from the hits a fighter has taken in the air (+460). A side's combo is a record (sub_82395638: its hits at +80,
// the share Practice shows at +180, in tenths of a percent). Throw damage waits at the thrower's +1188, its kind at +1157.
//
// What is remembered is on a page in the game's memory that every update writes: a rewind puts it back.
#include "added_fighters_space.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string>

namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }
extern "C" PPC_FUNC(__imp__sub_822E63E8);
extern "C" PPC_FUNC(__imp__sub_82395638);

namespace {
constexpr uint32_t kFighterTable = 0x82E88878, kPlayers = 4, kPage = 4096;
constexpr uint32_t kId = 84, kAirHits = 460, kStance = 875, kThrowKind = 1157, kThrowDamage = 1188, kSide = 7936;
constexpr uint32_t kRaw = 40, kSums = 44, kFlags = 60, kBlocked = 0x10000000, kInAir = 0x00040000;
constexpr uint32_t kComboHits = 80, kComboShare = 180;
constexpr uint32_t kThrowDamage1 = 0x8058, kThrowDamage2 = 0x8059;
constexpr int kAir[] = { 60, 50, 50, 45, 45, 45, 40, 40, 40 }, kAirAfter = 30;                    // the game's own, in sub_822E63E8
constexpr int kGeese[] = { 100, 100, 80, 70, 60, 50, 40, 30, 20, 10 };

// The page: for each fighter hit, who hit it in the air last, that hit's share, and what it blocked in this update;
// then a number each update changes.
enum Word : uint32_t { WOwner, WShare, WBlocked, Words };
uint32_t State()
{
    static const uint32_t at = [] {
        const uint32_t p = xlive::GuestAlloc(2 * kPage);
        return p ? (p + kPage - 1) & ~(kPage - 1) : 0;
    }();
    return at;
}
uint32_t At(uint32_t i, uint32_t w) { return State() + 4 * (Words * i + w); }
int IndexOf(uint8_t* base, uint32_t player)
{
    for (uint32_t i = 0; player && i < kPlayers; ++i)
        if (GRead32(base, kFighterTable + 4 * i) == player) return int(i);
    return -1;
}
int32_t Part(int32_t points, int percent) { return points > 0 ? (std::max)(1, points * percent / 100) : points; }
bool Trace() { static const bool on = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr; return on; }
uint32_t Combo(const PPCContext& ctx, uint8_t* base, uint32_t player)       // its side's record (0: none)
{
    if (int32_t(GRead32(base, player + kSide)) < 0) return 0;
    PPCContext c = ctx;
    c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    c.r3.u64 = player;
    __imp__sub_82395638(c, base);
    return c.r3.u32;
}
}

PPC_FUNC(sub_822E63E8)                                    // a hit's damage: (hit fighter, attacker, result)
{
    const PPCContext caller = ctx;
    const uint32_t hit = ctx.r3.u32, attacker = ctx.r4.u32, result = ctx.r5.u32;
    const int i = added_fighters::Active() && attacker && result && State() ? IndexOf(base, hit) : -1;
    if (i < 0) { __imp__sub_822E63E8(ctx, base); return; }
    const bool added = added_fighters::Has(base, GRead32(base, attacker + kId));
    const uint32_t flags = GRead32(base, result + kFlags), airHits = GRead32(base, hit + kAirHits), stance = GRead8(base, hit + kStance);
    const bool blocked = flags & kBlocked, inAir = flags & kInAir;

    GWrite32(base, At(uint32_t(i), WOwner), 0);           // (any hit ends the one before)
    if (added && inAir && !blocked)
    {
        for (uint32_t k = 0; k < kPlayers; ++k)
            if (GRead32(base, At(k, WOwner)) == attacker) GWrite32(base, At(k, WOwner), 0);
        GWrite32(base, At(uint32_t(i), WOwner), attacker);
        GWrite32(base, At(uint32_t(i), WShare), uint32_t(airHits < std::size(kAir) ? kAir[airHits] : kAirAfter));
    }

    const bool lying = stance == 18 || stance == 19;
    int percent = 100;
    uint32_t combo = 0;
    if (added && !blocked && !inAir && !lying && added_fighters::CodeOf(GRead32(base, attacker + kId)) == "mry")
    {
        combo = Combo(caller, base, attacker);
        const uint32_t hits = combo ? GRead32(base, combo + kComboHits) : 0;
        percent = kGeese[(std::min)(hits, uint32_t(std::size(kGeese) - 1))];
        if (Trace()) std::fprintf(stderr, "[fighters] combo hit %u of Geese's on the ground: %d%%\n", hits + 1, percent);
    }
    int32_t before[4];
    for (uint32_t k = 0; k < 4; ++k) before[k] = int32_t(GRead32(base, result + kSums + 4 * k));
    __imp__sub_822E63E8(ctx, base);
    if (blocked) GWrite32(base, At(uint32_t(i), WBlocked), GRead32(base, At(uint32_t(i), WBlocked)) + GRead32(base, result + kRaw));
    if (percent == 100) return;
    for (uint32_t k = 0; k < 4; ++k)
        GWrite32(base, result + kSums + 4 * k, uint32_t(before[k] + Part(int32_t(GRead32(base, result + kSums + 4 * k)) - before[k], percent)));
    if (combo) GWrite32(base, combo + kComboShare, GRead32(base, combo + kComboShare) * uint32_t(percent) / 100);
}

// After a move property of the thrower's ran (sub_822EB118, added_fighters_scenes.cpp).
void added_fighters::ThrowDamage(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass)
{
    if (pass || (id != kThrowDamage1 && id != kThrowDamage2) || !State() || !Has(base, GRead32(base, player + kId))) return;
    const int32_t points = int16_t(value);
    if (points <= 0 || GRead32(base, player + kThrowDamage) != uint32_t(points) || GRead8(base, player + kThrowKind) != id - kThrowDamage1 + 1) return;
    for (uint32_t i = 0; i < kPlayers; ++i)
    {
        if (GRead32(base, At(i, WOwner)) != player) continue;
        const int32_t part = Part(points, int(GRead32(base, At(i, WShare))));
        GWrite32(base, player + kThrowDamage, uint32_t(part));
        if (Trace()) std::fprintf(stderr, "[fighters] throw damage after a hit in the air: %d of %d\n", part, points);
        return;
    }
}

int32_t added_fighters::BlockedDamage(uint8_t* base, uint32_t player)
{
    const int i = State() ? IndexOf(base, player) : -1;
    return i < 0 ? 0 : int32_t(GRead32(base, At(uint32_t(i), WBlocked)));
}

void added_fighters::DamageFrame(uint8_t* base)
{
    if (!State()) return;
    for (uint32_t i = 0; i < kPlayers; ++i) GWrite32(base, At(i, WBlocked), 0);
    GWrite32(base, At(kPlayers, 0), GRead32(base, At(kPlayers, 0)) + 1);
}
