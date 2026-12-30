// Objects of the added fighters' intros and win poses: a throne to sit on, a cup in the hand. They are part of the
// fighter's own model, all of an object on one bone that nothing else is drawn with. A line of added-fighters.txt says
// where it stands, or how it lies in the hand, while a move plays (added_fighters.cpp: prop, held); in every other move
// it is not drawn.
//
// The game skins on the CPU: a job (diag_hooks.cpp) has two palettes of 64-byte matrices (+4, +8), the first bone in
// them and how many (+12, +14 half words), its vertices (+20) and their number (+24). A vertex is 96 bytes, its four
// bones at +64 and weights at +80. Here the object's bone gets its matrix just before the vertices are made. Nothing in
// the fight's own memory changes, so replays and online matches do not see it.
#include "added_fighters.h"
#include "kernel_shared.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {
constexpr uint32_t kFighterTable = 0x82E88878, kId = 84, kFloor = 72, kFrame = 212, kMove = 280, kVertex = 96;

float GetF(uint8_t* base, uint32_t at) { const uint32_t v = GRead32(base, at); float f; std::memcpy(&f, &v, 4); return f; }
void PutF(uint8_t* base, uint32_t at, float f) { uint32_t v; std::memcpy(&v, &f, 4); GWrite32(base, at, v); }

// The object a mesh is (its first and last vertex tell) and the bone it hangs on now; ~0: no object. The number a line of
// added-fighters.txt gives is the bone in the fighter's own file, but the game numbers the bones anew when it dresses a
// fighter in pieces (Noctis's phone is made on 176 and drawn with 183, where 176 is a dagger). So the number is in the
// weights: all four bones of a vertex are the same one, and the second weight is the number / 1024, the first the rest.
uint32_t ObjectOf(uint8_t* base, uint32_t vertices, uint32_t count, uint32_t& bone)
{
    const float mark = GetF(base, vertices + 84) * 1024;
    if (!(mark >= 1 && mark < 512)) return ~0u;
    const uint32_t object = uint32_t(mark);
    if (float(object) != mark || !added_fighters::IsPropBone(object)) return ~0u;
    bone = GRead32(base, vertices + 64);
    for (const uint32_t v : { vertices, vertices + (count - 1) * kVertex })
        for (uint32_t i = 0; i < 4; ++i)
            if (GRead32(base, v + 64 + 4 * i) != bone || GetF(base, v + 80 + 4 * i) != (i == 0 ? 1 - mark / 1024 : i == 1 ? mark / 1024 : 0.f)) return ~0u;
    return object;
}

struct Bones { uint32_t palette, first, count; };

// The object a mesh is, and the fighter showing it now; false if the mesh is no object. `prop` null: not to be seen.
bool Find(uint8_t* base, const Bones& b, uint32_t vertices, uint32_t count, uint32_t& bone, uint32_t& player, const added_fighters::Prop*& prop)
{
    if (!vertices || !count || !b.palette) return false;
    const uint32_t object = ObjectOf(base, vertices, count, bone);
    constexpr uint32_t kHips = 3;
    if (object == ~0u || bone < b.first || bone - b.first >= b.count || b.first > kHips) return false;
    // Whose: a fighter whose move shows an object, near these hips (two of them may be in the match, and a tag partner
    // waits out of sight beside the pose). The pose plays where the fighter's place is, unturned: the game puts both
    // the intros and the win poses in the middle of their set.
    const uint32_t hips = b.palette + 64 * (kHips - b.first);
    const float hx = GetF(base, hips + 16) * 1000 + GetF(base, hips + 48), hz = GetF(base, hips + 24) * 1000 + GetF(base, hips + 56);
    player = 0; prop = nullptr;
    float best = 3000;
    for (uint32_t i = 0; i < 4; ++i)
    {
        const uint32_t p = GRead32(base, kFighterTable + 4 * i), move = p ? GRead32(base, p + kMove) : 0, name = move ? GRead32(base, move) : 0;
        const added_fighters::Prop* shown = name ? added_fighters::PropOf(GRead32(base, p + kId), reinterpret_cast<const char*>(base + name), object) : nullptr;
        if (!shown) continue;
        const float d = std::hypot(GetF(base, p) + shown->x - hx, GetF(base, p + 8) + shown->z - hz);
        if (d < best) { player = p; prop = shown; best = d; }
    }
    static const bool trace = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    static uint32_t last = 0;
    const uint32_t move = prop ? GRead32(base, player + kMove) : 0;
    if (trace && prop && last != move)
    {
        last = move;
        std::fprintf(stderr, "[fighters] object for %08X in %s: place %.0f %.0f %.0f, hips %.0f %.0f, %.0f off\n", player, prop->move, GetF(base, player), GetF(base, player + kFloor),
                     GetF(base, player + 8), hx, hz, best);
    }
    return true;
}

// A held object's matrix at a frame of the move, in the bind pose.
void InHand(const added_fighters::Prop& prop, int32_t frame, float (&m)[12])
{
    const std::vector<added_fighters::PropKey>& keys = prop.keys;
    size_t next = 0;
    while (next < keys.size() && keys[next].frame <= frame) ++next;
    const added_fighters::PropKey &a = keys[next ? next - 1 : 0], &b = keys[next < keys.size() ? next : next - 1];
    const float t = b.frame > a.frame ? float(frame - a.frame) / float(b.frame - a.frame) : 0;
    for (uint32_t i = 0; i < 12; ++i) m[i] = a.m[i] + (b.m[i] - a.m[i]) * t;
}
}

void added_fighters::PlaceProp(uint8_t* base, uint32_t job)
{
    if (!Active() || !Props()) return;
    const Bones b{ GRead32(base, job + 8), GRead16(base, job + 12), GRead16(base, job + 14) };
    uint32_t bone, player;
    const Prop* prop;
    if (!Find(base, b, GRead32(base, job + 20), GRead32(base, job + 24), bone, player, prop)) return;
    float m[16] = {};
    if (prop && prop->hand)
    {
        // The hand's own matrix carries it, in each palette by itself: the second one is not the first's copy.
        if (prop->hand < b.first || prop->hand - b.first >= b.count || prop->keys.empty()) return;
        float o[12];
        InHand(*prop, int32_t(GRead32(base, player + kFrame)), o);
        for (const uint32_t at : { GRead32(base, job + 4), b.palette })
        {
            if (!at) continue;
            const uint32_t hand = at + 64 * (prop->hand - b.first), to = at + 64 * (bone - b.first);
            for (uint32_t r = 0; r < 4; ++r)
                for (uint32_t c = 0; c < 4; ++c)
                {
                    float f = r == 3 ? GetF(base, hand + 48 + 4 * c) : 0;
                    for (uint32_t i = 0; i < 3; ++i) f += o[3 * r + i] * GetF(base, hand + 16 * i + 4 * c);
                    PutF(base, to + 16 * r + 4 * c, f);
                }
        }
        return;
    }
    if (prop)
    {
        m[0] = m[5] = m[10] = m[15] = 1;
        m[12] = GetF(base, player) + prop->x;
        m[13] = GetF(base, player + kFloor);
        m[14] = GetF(base, player + 8) + prop->z;
    }
    for (const uint32_t at : { GRead32(base, job + 4), b.palette })
        for (uint32_t i = 0; at && i < 16; ++i) PutF(base, at + 64 * (bone - b.first) + 4 * i, m[i]);
}

// Draws one mesh of a model (r3; +8 its vertices from the model's +132, +12 their number, r5 +32 the palette, +36 and
// +38 its first bone and count) and returns the next one, 48 bytes on. A mesh it does not draw takes no room in the
// skinned vertices' memory: an object nobody shows is left out here, in every pass.
extern "C" PPC_FUNC(__imp__sub_82B038D8);
PPC_FUNC(sub_82B038D8)
{
    if (added_fighters::Active() && added_fighters::Props() && ctx.r5.u32)
    {
        const uint32_t mesh = ctx.r3.u32, model = ctx.r4.u32, from = GRead32(base, model + 132), pose = ctx.r5.u32;
        uint32_t bone, player;
        const added_fighters::Prop* prop;
        if (from && Find(base, { GRead32(base, pose + 32), GRead16(base, pose + 36), GRead16(base, pose + 38) }, from + GRead32(base, mesh + 8), GRead16(base, mesh + 12), bone, player, prop) && !prop)
        {
            ctx.r3.u64 = mesh + 48;
            return;
        }
    }
    __imp__sub_82B038D8(ctx, base);
}
