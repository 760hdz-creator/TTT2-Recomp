// Weapons of the added fighters: rigid pieces of the fighter's own model, each on a bone 800 + n that the model's skeleton
// has past the game's own. The animations carry their place as channel pairs (translation, quaternion) after the 23 bones'
// channels; a weapon without a pair in the animation stays where its bone was made. Weapons with a summon number are seen
// only while a move has it out: move properties 0x822E (out) and 0x822F (away; 16: all). A fighter's rest summons stay out.
//
// A weapon's points (bones 850 + n) are what it hits with: hit locations 70 to 73 of a move are read from the player's
// words from +3400 on, 12 bytes each, which the game fills only for items it knows.
//
// Two PCs and a rewound frame have to agree on all of it, so what is remembered between frames is in the game's own
// memory, on pages of its own that every update writes: a rewind puts it back with the rest (rollback.cpp).
//
// A costume need not have the bones: only a Tekken 8 fighter's first one has the points his moves hit from the ground with, and a
// body of another version has that one's weapons, whose numbers mean other things. Then the points are worked out from the
// fighter's own skeleton (Weapon::bind, at), so that a costume never changes what a move hits, and of the body's own weapons
// those that one keeps out at rest are seen, where they were made.
//
// The game functions used: sub_822AA998 (bones, number) -> a bone's record, sub_82397F60 (player) -> its bones.
//
// A thrown weapon that hits stays where it hit (Noctis's sword, which his warp takes back): the move a hit leads to asks with 0x822B
// to hold every weapon farther than kThrown from its parent where it was drawn last, seen though put away, until the animation has
// it nearer than that, everything is put away or kHoldFrames passed.
//
// Also here: 0x822A, "the move goes on from this frame of its animation" (the converter's own number).
#include "added_fighters.h"
#include "kernel_shared.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }

extern "C" PPC_FUNC(__imp__sub_822CDD98);
extern "C" PPC_FUNC(__imp__sub_824C2B60);
extern "C" PPC_FUNC(__imp__sub_824C2E88);

namespace {
using added_fighters::Weapon;
constexpr uint32_t kFighterTable = 0x82E88878, kPlayers = 4;
constexpr uint32_t kId = 84, kOwnMoves = 136, kMovesInUse = 272, kItemPoints = 3400;
constexpr uint32_t kFrame = 212, kFrame2 = 240, kFrameF = 248, kFrameF2 = 252, kFrameFixed = 256;
constexpr uint32_t kModelBones = 96, kPairsSampled = 15280, kPairsCount = 15284, kPairs = 16048, kMostChannels = 64;
constexpr uint32_t kBoneRecords = 32, kRecordSize = 144, kWorld = 64;
constexpr uint32_t kFirstBone = 800, kStill = 20, kFirstPoint = 850, kPoints = 4;       // from 800 + kStill on: never in an animation
constexpr uint32_t kContinue = 0x822A, kHold = 0x822B, kSummon = 0x822E, kDismiss = 0x822F, kDismissAll = 16;
constexpr uint32_t kSituationReplay = 26;

// The remembered state: per player {known, summons out} and {0x822B asked for}, {let go}, per model {its address, seen, weapons {record,
// bind, last, frames held, where it is held in the world, its parent the frame before}}.
constexpr uint32_t kPage = 4096, kModels = 8, kWeaponSize = 4 + 64 + 64 + 4 + 64 + 64, kModelSize = 8 + added_fighters::kMostWeapons * kWeaponSize;
constexpr uint32_t kModelsAt = 96, kNext = 32, kHoldAsked = 40, kLetGo = 56, kStateSize = kModelsAt + kModels * kModelSize;

uint32_t State()
{
    static const uint32_t at = [] {
        const uint32_t p = xlive::GuestAlloc(((kStateSize + kPage - 1) & ~(kPage - 1)) + kPage);
        const uint32_t page = p ? (p + kPage - 1) & ~(kPage - 1) : 0;
        if (std::getenv("TTT2_FIGHTERS_TRACE")) std::fprintf(stderr, "[fighters] weapon state at %08X, %u bytes\n", page, kStateSize);
        return page;
    }();
    return at;
}

constexpr float kThrown = 400;                          // mm
constexpr uint32_t kHoldFrames = 120;
struct Matrix { float m[16]; };
float GetF(uint8_t* base, uint32_t at) { const uint32_t v = GRead32(base, at); float f; std::memcpy(&f, &v, 4); return f; }
void PutF(uint8_t* base, uint32_t at, float f) { uint32_t v; std::memcpy(&v, &f, 4); GWrite32(base, at, v); }
Matrix Get(uint8_t* base, uint32_t at) { Matrix r; for (uint32_t i = 0; i < 16; ++i) r.m[i] = GetF(base, at + 4 * i); return r; }
void Put(uint8_t* base, uint32_t at, const Matrix& v) { for (uint32_t i = 0; i < 16; ++i) PutF(base, at + 4 * i, v.m[i]); }
bool Trace() { static const bool on = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr; return on; }

Matrix Times(const Matrix& a, const Matrix& b)
{
    Matrix r{};
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) for (int k = 0; k < 4; ++k) r.m[4 * i + j] += a.m[4 * i + k] * b.m[4 * k + j];
    return r;
}
Matrix Back(const Matrix& a)                              // of a turn and a move
{
    Matrix r{};
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[4 * i + j] = a.m[4 * j + i];
    for (int j = 0; j < 3; ++j) for (int k = 0; k < 3; ++k) r.m[12 + j] -= a.m[12 + k] * r.m[4 * k + j];
    r.m[15] = 1;
    return r;
}
float Reach(const Matrix& a) { return std::sqrt(a.m[12] * a.m[12] + a.m[13] * a.m[13] + a.m[14] * a.m[14]); }

uint32_t Ask(PPCFunc* f, const PPCContext& ctx, uint8_t* base, uint32_t a, uint32_t b = 0)
{
    PPCContext c = ctx;
    c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    c.r3.u64 = a;
    c.r4.u64 = b;
    f(c, base);
    return c.r3.u32;
}

uint32_t PlayerOf(const PPCContext& ctx, uint8_t* base, uint32_t model)
{
    const uint32_t fn = GRead32(base, GRead32(base, model) + 28);
    return Ask(PPC_LOOKUP_FUNC(base, fn), ctx, base, model);
}

// TTT2's own fighter in another version's body goes by that body's summons (its "worn" lines); an added fighter by his own always.
uint32_t Body(uint32_t place, uint32_t id) { return id < 64 ? added_fighters::BodyOf(place, id) : id; }

// The word of a player's summons that are out; 0: not one of the four.
uint32_t OutAt(uint8_t* base, uint32_t player)
{
    for (uint32_t i = 0; i < kPlayers; ++i)
    {
        if (GRead32(base, kFighterTable + 4 * i) != player) continue;
        const uint32_t at = State() + 8 * i;
        if (!GRead32(base, at))
        {
            GWrite32(base, at, 1);
            GWrite32(base, at + 4, added_fighters::RestSummons(Body(i, GRead32(base, player + kId))));
        }
        return at + 4;
    }
    return 0;
}

uint32_t ModelAt(uint8_t* base, uint32_t model)
{
    const uint32_t s = State();
    for (uint32_t i = 0; i < kModels; ++i)
        if (GRead32(base, s + kModelsAt + i * kModelSize) == model) return s + kModelsAt + i * kModelSize;
    const uint32_t i = GRead32(base, s + kNext) % kModels, at = s + kModelsAt + i * kModelSize;
    GWrite32(base, s + kNext, i + 1);
    std::memset(base + at, 0, kModelSize);
    GWrite32(base, at, model);
    return at;
}

uint32_t PlaceOf(uint8_t* base, uint32_t player)          // of the four; 4: none
{
    uint32_t i = 0;
    while (i < kPlayers && GRead32(base, kFighterTable + 4 * i) != player) ++i;
    return i;
}

// The weapons of a body that is another fighter's: as that one stands, whatever the wearer's moves say.
void PoseWorn(const PPCContext& ctx, uint8_t* base, uint32_t model, uint32_t rest, const std::vector<Weapon>& weapons)   // rest: what is out
{
    const uint32_t bones = GRead32(base, model + kModelBones), at = ModelAt(base, model);
    for (size_t w = 0; w < weapons.size(); ++w)
    {
        const Weapon& weapon = weapons[w];
        const uint32_t record = Ask(sub_822AA998, ctx, base, bones, kFirstBone + weapon.bone), mine = at + 8 + uint32_t(w) * kWeaponSize;
        if (!record) continue;
        const uint32_t bind = mine + 4, last = mine + 68;
        if (GRead32(base, mine) != record || std::memcmp(base + record, base + last, 64))     // a new model: how it was made (as Pose)
        {
            GWrite32(base, mine, record);
            std::memcpy(base + bind, base + record, 64);
        }
        Matrix local = Get(base, bind);
        if (!(weapon.summon < 0 || (weapon.summon < 32 && rest >> weapon.summon & 1)))
            for (const int i : { 0, 1, 2, 4, 5, 6, 8, 9, 10 }) local.m[i] = 0;
        Put(base, record, local);
        std::memcpy(base + last, base + record, 64);
    }
}

// Every weapon's bone gets this frame's place, before the model's matrices are made. A weapon put away has no size.
void Pose(const PPCContext& ctx, uint8_t* base, uint32_t model, uint32_t player, const std::vector<Weapon>& weapons)
{
    const uint32_t id = GRead32(base, player + kId), rest = added_fighters::RestSummons(id), at = ModelAt(base, model), out = OutAt(base, player);
    // Hit or thrown: the move is the other fighter's and puts nothing away, nor do its pairs mean these weapons.
    const bool foreign = GRead32(base, player + kMovesInUse) != GRead32(base, player + kOwnMoves);
    if (out && foreign) GWrite32(base, out, rest);
    const uint32_t shown = out ? GRead32(base, out) : rest;
    const uint32_t pairs = GRead32(base, model + kPairsSampled) ? (std::min)(GRead32(base, model + kPairsCount), kMostChannels) / 2 : 0;
    const uint32_t bones = GRead32(base, model + kModelBones);
    uint32_t asked = 0, letGo = 0;
    for (uint32_t i = 0; i < kPlayers; ++i)
        if (GRead32(base, kFighterTable + 4 * i) == player)
        {
            asked = GRead32(base, State() + kHoldAsked + 4 * i);
            letGo = GRead32(base, State() + kLetGo + 4 * i);
        }
    const uint32_t before = GRead32(base, at + 4), records = GRead32(base, bones + kBoneRecords);
    uint32_t seen = 0;
    for (size_t w = 0; w < weapons.size(); ++w)
    {
        const Weapon& weapon = weapons[w];
        const uint32_t record = Ask(sub_822AA998, ctx, base, bones, kFirstBone + weapon.bone), mine = at + 8 + uint32_t(w) * kWeaponSize;
        if (!record) continue;
        const uint32_t bind = mine + 4, last = mine + 68, held = mine + 132, world = held + 4, was = world + 64;
        // A record that is not as it was left belongs to a new model: how it was made is its bind.
        if (GRead32(base, mine) != record || std::memcmp(base + record, base + last, 64))
        {
            GWrite32(base, mine, record);
            std::memcpy(base + bind, base + record, 64);
            GWrite32(base, held, 0);
        }
        Matrix local = Get(base, bind);
        if (weapon.bone < kStill && weapon.bone < pairs && !(rest && foreign))
        {
            float t[8];
            for (uint32_t i = 0; i < 8; ++i) t[i] = GetF(base, model + kPairs + 32 * weapon.bone + 4 * i);
            const float x = t[4], y = t[5], z = t[6], q = t[7];
            local = { { 1 - 2 * (y * y + z * z), 2 * (x * y - z * q), 2 * (x * z + y * q), 0,
                        2 * (x * y + z * q), 1 - 2 * (x * x + z * z), 2 * (y * z - x * q), 0,
                        2 * (x * z - y * q), 2 * (y * z + x * q), 1 - 2 * (x * x + y * y), 0, t[0], t[1], t[2], 1 } };
        }
        bool visible = weapon.summon < 0 || (weapon.summon < 32 && shown >> weapon.summon & 1);
        if (weapon.summon >= 0 && (visible || GRead32(base, held)))
        {
            Matrix parent = Get(base, records + kRecordSize * weapon.parent + kWorld);     // the frame before's
            parent.m[3] = parent.m[7] = parent.m[11] = 0;
            parent.m[15] = 1;
            const Matrix drawn = Get(base, last);
            if (letGo) GWrite32(base, held, 0);
            else if (asked && before >> w & 1 && !GRead32(base, held) && Reach(drawn) > kThrown)
            {
                GWrite32(base, held, 1);
                Put(base, world, Times(drawn, parent));
                if (Trace()) std::fprintf(stderr, "[fighters] weapon %u of %08X stays where it hit, %.0f mm away\n", unsigned(w), player, Reach(drawn));
            }
            if (const uint32_t frames = GRead32(base, held))
            {
                const Matrix now = before >> w & 1 ? Times(Times(parent, Back(Get(base, was))), parent) : parent;    // moved on as it did
                const Matrix there = Times(Get(base, world), Back(now));
                if ((visible && Reach(local) < Reach(there)) || frames > kHoldFrames) GWrite32(base, held, 0);
                else { GWrite32(base, held, frames + 1); local = there; visible = true; }
            }
            Put(base, was, parent);
        }
        if (visible) seen |= 1u << w;
        else for (const int i : { 0, 1, 2, 4, 5, 6, 8, 9, 10 }) local.m[i] = 0;
        Put(base, record, local);
        std::memcpy(base + last, base + record, 64);
    }
    GWrite32(base, at + 4, seen);
    static uint32_t told[kPlayers * 2][2];
    if (Trace())
        for (auto& t : told)
        {
            if (t[0] && t[0] != model) continue;
            if (!t[0] || t[1] != shown)
                std::fprintf(stderr, "[fighters] weapons of %08X (model %08X): summons %05X, seen %07X, %u pairs%s\n", player, model, shown, seen, pairs, foreign ? ", hit" : "");
            t[0] = model;
            t[1] = shown;
            break;
        }
}

// The points of the weapons, after the matrices: of those seen first, then what is left of the others'.
void Points(const PPCContext& ctx, uint8_t* base, uint32_t model, uint32_t player, const std::vector<Weapon>& weapons, bool worn)
{
    const uint32_t skeleton = Ask(sub_82397F60, ctx, base, player), bones = GRead32(base, model + kModelBones);
    if (!skeleton || skeleton != bones) return;           // a second model of the same fighter: the first one's count
    const uint32_t records = GRead32(base, skeleton + kBoneRecords);
    uint32_t written = 0, seen = 0;
    if (worn)
    {
        const uint32_t out = OutAt(base, player), shown = out ? GRead32(base, out) : 0;
        for (size_t w = 0; w < weapons.size(); ++w)
            if (weapons[w].summon < 0 || (weapons[w].summon < 32 && shown >> weapons[w].summon & 1)) seen |= 1u << w;
    }
    else seen = GRead32(base, ModelAt(base, model) + 4);
    for (const bool first : { true, false })
        for (size_t w = 0; w < weapons.size(); ++w)
        {
            const Weapon& weapon = weapons[w];
            if ((seen >> w & 1) != first || weapon.points.empty()) continue;
            const uint32_t record = worn ? 0 : Ask(sub_822AA998, ctx, base, bones, kFirstBone + weapon.bone);
            if (!record && !weapon.placed) continue;
            // Its place again: the record of one put away has lost its axes.
            const Matrix parent = Get(base, records + kRecordSize * weapon.parent + kWorld);
            const float* own = weapon.bind;
            Matrix local = record ? Get(base, record) : Matrix{ { own[0], own[1], own[2], 0, own[3], own[4], own[5], 0, own[6], own[7], own[8], 0, own[9], own[10], own[11], 1 } };
            const uint32_t pairs = GRead32(base, model + kPairsSampled) ? (std::min)(GRead32(base, model + kPairsCount), kMostChannels) / 2 : 0;
            const bool moved = weapon.bone < kStill && weapon.bone < pairs;
            if (!record && moved)
                for (int i = 0; i < 3; ++i) local.m[12 + i] = GetF(base, model + kPairs + 32 * weapon.bone + 4 * i);
            if ((!first || !record) && moved)
            {
                const uint32_t q0 = model + kPairs + 32 * weapon.bone + 16;
                const float x = GetF(base, q0), y = GetF(base, q0 + 4), z = GetF(base, q0 + 8), q = GetF(base, q0 + 12);
                const float r[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * q), 2 * (x * z + y * q), 2 * (x * y + z * q), 1 - 2 * (x * x + z * z),
                                     2 * (y * z - x * q), 2 * (x * z - y * q), 2 * (y * z + x * q), 1 - 2 * (x * x + y * y) };
                for (int i = 0; i < 9; ++i) local.m[i / 3 * 4 + i % 3] = r[i];
            }
            else if (!first && record)
            {
                const Matrix bind = Get(base, ModelAt(base, model) + 8 + uint32_t(w) * kWeaponSize + 4);
                for (const int i : { 0, 1, 2, 4, 5, 6, 8, 9, 10 }) local.m[i] = bind.m[i];
            }
            for (const Weapon::Point& p : weapon.points)
            {
                if (p.slot >= kPoints || (!first && written >> p.slot & 1)) continue;
                const uint32_t point = record ? Ask(sub_822AA998, ctx, base, bones, kFirstPoint + p.number) : 0;
                if (record && !point) continue;
                float in[3], to[3];
                for (int c = 0; c < 3; ++c)
                {
                    in[c] = local.m[12 + c];
                    for (int r = 0; r < 3; ++r) in[c] += (point ? GetF(base, point + 48 + 4 * r) : p.at[r]) * local.m[4 * r + c];
                }
                for (int c = 0; c < 3; ++c)
                {
                    to[c] = parent.m[12 + c];
                    for (int r = 0; r < 3; ++r) to[c] += in[r] * parent.m[4 * r + c];
                    PutF(base, player + kItemPoints + 12 * p.slot + 4 * c, to[c]);
                }
                written |= 1u << p.slot;
            }
        }
}

struct Arms { uint32_t player = 0, body = 0; bool worn = false; const std::vector<Weapon>* weapons = nullptr; };   // weapons: his own, null: none
Arms ArmsOf(const PPCContext& ctx, uint8_t* base, uint32_t model)
{
    Arms a;
    if (!added_fighters::Active() || !added_fighters::AnyWeapons() || !State() || !GRead32(base, model + kModelBones)) return a;
    a.player = PlayerOf(ctx, base, model);
    if (!a.player) return a;
    const uint32_t id = GRead32(base, a.player + kId);
    a.body = added_fighters::BodyOf(PlaceOf(base, a.player), id);
    static uint32_t told[16][2];
    if (Trace())
        for (auto& t : told)
        {
            if (t[0] && t[0] != model) continue;
            if (!t[0] || t[1] != a.body) std::fprintf(stderr, "[fighters] model %08X: place %u, fighter %u, body %u\n", model, PlaceOf(base, a.player), id, a.body);
            t[0] = model;
            t[1] = a.body;
            break;
        }
    a.worn = a.body != id;
    a.weapons = added_fighters::WeaponsOf(id);
    if (a.weapons && a.weapons->empty()) a.weapons = nullptr;
    return a;
}
}

// After an update of the fighters: what asked for a hold has been posed with.
void added_fighters::HoldFrame(uint8_t* base)
{
    if (!AnyWeapons() || !State()) return;
    for (uint32_t i = 0; i < kPlayers; ++i)
        for (const uint32_t at : { State() + kHoldAsked + 4 * i, State() + kLetGo + 4 * i })
            if (const uint32_t n = GRead32(base, at)) GWrite32(base, at, n - 1);
}

// A move property of an added fighter (sub_822EB118, added_fighters_scenes.cpp); each comes twice, pass 1 and pass 0.
void added_fighters::MoveProperty(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass)
{
    if (pass) return;
    if (const uint32_t own = GRead32(base, player + kId); own < 64)
    {
        // TTT2's own fighter in a body with weapons: his own properties show and hide them by that body's rules
        const uint32_t place = PlaceOf(base, player), body = place < kPlayers ? BodyOf(place, own) : own;
        const std::vector<WornRule>* rules = body != own && AnyWeapons() && State() ? WornOf(body) : nullptr;
        if (!rules) return;
        const uint32_t out = OutAt(base, player);
        for (const WornRule& rule : *rules)
            if (out && rule.id == id && (rule.any || rule.value == value)) GWrite32(base, out, (GRead32(base, out) | rule.show) & ~rule.hide);
        return;
    }
    if ((id != kContinue && id != kSummon && id != kDismiss && id != kHold) || !Has(base, GRead32(base, player + kId))) return;
    if (id == kContinue)
    {
        if (int32_t(GRead32(base, player + kFrame)) >= int32_t(value)) return;
        GWrite32(base, player + kFrame, value);
        GWrite32(base, player + kFrame2, value);
        GWrite32(base, player + kFrameFixed, value << 12);
        PutF(base, player + kFrameF, float(value));
        PutF(base, player + kFrameF2, float(value));
        return;
    }
    const uint32_t out = AnyWeapons() && State() ? OutAt(base, player) : 0;
    if (!out) return;
    if (id == kHold) { GWrite32(base, State() + kHoldAsked + (out - 4 - State()) / 2, 2); return; }
    if (id == kDismiss && value == kDismissAll) GWrite32(base, State() + kLetGo + (out - 4 - State()) / 2, 2);
    if (id == kDismiss && value == kDismissAll) GWrite32(base, out, RestSummons(GRead32(base, player + kId)));
    else if (value < 32) GWrite32(base, out, id == kSummon ? GRead32(base, out) | 1u << value : GRead32(base, out) & ~(1u << value));
}

PPC_FUNC(sub_822CDD98)                                    // sets a round, a match, a replay up: (which)
{
    if (added_fighters::Active() && added_fighters::AnyWeapons() && State() && ctx.r3.u32 != kSituationReplay)
        for (uint32_t i = 0; i < kPlayers; ++i) GWrite32(base, State() + 8 * i, 0);
    if (added_fighters::Active()) { added_fighters::GaugeSituation(base, ctx.r3.u32); added_fighters::WarpSituation(base); }
    __imp__sub_822CDD98(ctx, base);
}

PPC_FUNC(sub_824C2B60)                                    // the fighters' own bones after the animation's: (model, animation)
{
    const PPCContext caller = ctx;
    __imp__sub_824C2B60(ctx, base);
    const uint32_t model = caller.r3.u32;
    const Arms a = ArmsOf(caller, base, model);
    if (!a.player) return;
    if (!a.worn) { if (a.weapons) Pose(caller, base, model, a.player, *a.weapons); return; }
    const uint32_t own = GRead32(base, a.player + kId);
    const bool ruled = own < 64 && added_fighters::WornOf(a.body);                                         // TTT2's own fighter: the body's rules
    const uint32_t out = a.weapons || ruled ? OutAt(base, a.player) : 0;
    if (out && GRead32(base, a.player + kMovesInUse) != GRead32(base, a.player + kOwnMoves))
        GWrite32(base, out, added_fighters::RestSummons(ruled ? a.body : own));                             // hit: as Pose does
    if (const auto* theirs = added_fighters::WeaponsOf(a.body))
        PoseWorn(caller, base, model, ruled && out ? GRead32(base, out) : added_fighters::RestSummons(a.body), *theirs);
}

PPC_FUNC(sub_824C2E88)                                    // updates a model: (model, .., 1 the animation | 2 the matrices)
{
    const PPCContext caller = ctx;
    __imp__sub_824C2E88(ctx, base);
    if (!(caller.r5.u32 & 2)) return;
    if (const Arms a = ArmsOf(caller, base, caller.r3.u32); a.weapons) Points(caller, base, caller.r3.u32, a.player, *a.weapons, a.worn);
}
