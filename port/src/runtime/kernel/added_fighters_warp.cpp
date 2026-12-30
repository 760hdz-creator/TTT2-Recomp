// Tekken 7's warps (Noctis's Warp-Strike and escapes): a move makes its fighter vanish or appear with property 0x823D of the
// converter's, value out << 24 | flash << 16 | fade frames << 8 | flash frames (out 1: vanishes, 0: appears, 2: only where a warp
// starts, for an effect the port does not have). Fading out the body turns sky blue, is eaten by a dither while the blue goes grey,
// and is gone; coming back it is blue first, then its own.
//
// The fade runs on the frames its move runs on. Hit and hurt boxes stay. A fighter shows again when a round, a match or Practice's
// position is set up, when hit, in a move of another fighter's (thrown) and after kOutFrames.
//
// What is remembered is on a page in the game's memory that every update writes: a rewind puts it back. How the fighter is drawn
// goes to the renderer in its colour (fighter_look.h).
#include "added_fighters_space.h"
#include "fighter_look.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }

namespace {
constexpr uint32_t kFighterTable = 0x82E88878, kPlayers = 4, kPage = 4096;
constexpr uint32_t kHealth = 96, kOwnMoves = 136, kFrame = 212, kMovesInUse = 272, kMove = 280, kColour = 7824;
constexpr uint32_t kWarp = 0x823D, kOut = 1, kStart = 2;
constexpr int kOutFrames = 120;       // his longest is 70
constexpr float kShown = .3f;         // fading in: the share of the fade from which he is drawn
constexpr int kSolid = 2, kShort = 8; // drawn whole for so many frames; fades out up to this long are fast
constexpr int kArrivalPause = 14;     // Tekken 7's pause on an arrival's hit holds his fade half way in

enum Word : uint32_t { WOn, WOut, WFade, WFlash, WFrame, WFrames, WMove, WMoveFrame, WHealth, WLook, Words };

uint32_t State()
{
    static const uint32_t at = [] {
        const uint32_t p = xlive::GuestAlloc(2 * kPage);
        return p ? (p + kPage - 1) & ~(kPage - 1) : 0;
    }();
    return at;
}
uint32_t At(uint32_t i, uint32_t w) { return State() + 4 * (Words * i + w); }
int Get(uint8_t* base, uint32_t i, uint32_t w) { return int(GRead32(base, At(i, w))); }
int32_t Health(uint8_t* base, uint32_t player) { return int16_t(GRead32(base, player + kHealth) >> 16); }
int IndexOf(uint8_t* base, uint32_t player)
{
    for (uint32_t i = 0; player && i < kPlayers; ++i)
        if (GRead32(base, kFighterTable + 4 * i) == player) return int(i);
    return -1;
}
bool Trace() { static const bool on = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr; return on; }

fighter_look::Look Make(float there, float glow, float rim, bool appearing)
{
    const auto byte = [](float x) { return uint8_t(std::lround(std::clamp(x, 0.f, 1.f) * 255)); };
    return { byte(there), byte(glow), byte(rim), appearing };
}

// How he is drawn on the warp's frame (from 1), and whether the warp is over.
//   Out: whole at first, then the dither takes 60 % of him in 40 % of the fade while the light goes grey, then the rest.
//   In, arriving with a hit (the fade shorter than the flash): whole, half through Tekken 7's pause, whole in indigo, his own.
//   In, others: whole, only his edges, then his own colours come back.
fighter_look::Look LookAt(uint8_t* base, uint32_t i, bool& over)
{
    const int fade = Get(base, i, WFade), flash = Get(base, i, WFlash), frame = Get(base, i, WFrame);
    if (Get(base, i, WOut))
    {
        over = Get(base, i, WFrames) > kOutFrames;
        const int whole = fade > kShort ? 1 : kSolid;
        const float u = fade > whole ? (std::min)(1.f, float((std::max)(0, frame - whole)) / float(fade - whole)) : 1.f;
        return u >= 1 ? Make(0, 0, 0, false) : Make(u < .4f ? 1 - 1.5f * u : (1 - u) * (.4f / .6f), 1 - 2 * u, 1 - u, false);
    }
    // (one more: the body drawn is a frame behind the move that takes him there)
    const int first = (std::max)(1, int(std::ceil(kShown * float(fade)))) + 1, j = frame - first, k = j - kSolid;
    if (j < 0) return Make(0, 0, 0, true);
    if (k < 0) return Make(1, 1, 1, true);
    if (flash > fade)
    {
        if (k < kArrivalPause) return Make(.5f, 1, 1, true);
        if (k < kArrivalPause + 2) return Make(1, .5f, .5f, true);
        over = k >= kArrivalPause + 5;
        return Make(1, .4f * float(kArrivalPause + 5 - k) / 3, 0, true);
    }
    const int edges = (std::max)(2, int(std::lround(float(fade) / 4))), back = (std::max)(2, fade - first - kSolid - edges);
    if (k < edges) return Make(0, 1, 1, true);
    const float t = float(k - edges + 1) / float(back);
    over = t >= 1;
    return Make(t, .3f * (1 - t), 1 - t, true);
}
}

// A move property (sub_822EB118, added_fighters_scenes.cpp); each comes twice, pass 1 and pass 0.
void added_fighters::WarpProperty(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass)
{
    if (pass || id != kWarp || (value >> 24) == kStart || !State()) return;
    const int at = IndexOf(base, player);
    if (at < 0 || !Has(base, GRead32(base, player + 84))) return;
    const uint32_t i = uint32_t(at);
    const bool out = value >> 24 == kOut, on = Get(base, i, WOn);
    if (Trace() && (on || out || value)) std::fprintf(stderr, "[fighters] warp %08X: %08X at frame %u%s\n", player, value, GRead32(base, player + kFrame), on ? " (warping)" : "");
    if (!out && !(value >> 8 & 0xFF)) { GWrite32(base, At(i, WOn), 0); return; }     // there at once
    if (out && on && Get(base, i, WOut)) return;                                     // going or gone already
    GWrite32(base, At(i, WOn), 1);
    GWrite32(base, At(i, WOut), out);
    GWrite32(base, At(i, WFade), value >> 8 & 0xFF);
    GWrite32(base, At(i, WFlash), (value >> 16 & 0xFF) == 1 && (value & 0xFF) > 1 ? value & 0xFF : 0);
    for (const uint32_t w : { WFrame, WFrames, WMove, WMoveFrame, WLook }) GWrite32(base, At(i, w), 0);
    GWrite32(base, At(i, WHealth), uint32_t(Health(base, player)));
}

void added_fighters::WarpSituation(uint8_t* base)
{
    if (State()) for (uint32_t i = 0; i < kPlayers; ++i) GWrite32(base, At(i, WOn), 0);
}

// After an update of the fighters.
void added_fighters::WarpFrame(uint8_t* base)
{
    if (!State()) return;
    static int linger = 0;                                   // the renderer draws a little behind
    bool any = false;
    for (uint32_t i = 0; i < kPlayers; ++i)
    {
        if (!Get(base, i, WOn)) continue;
        const uint32_t player = GRead32(base, kFighterTable + 4 * i);
        const int32_t health = player ? Health(base, player) : 0;
        if (!player || health < Get(base, i, WHealth) || (Get(base, i, WOut) && GRead32(base, player + kMovesInUse) != GRead32(base, player + kOwnMoves)))
        {
            GWrite32(base, At(i, WOn), 0);
            continue;
        }
        GWrite32(base, At(i, WHealth), uint32_t(health));
        const uint32_t move = GRead32(base, player + kMove), frame = GRead32(base, player + kFrame);
        if (!Get(base, i, WFrame) || move != GRead32(base, At(i, WMove)) || frame != GRead32(base, At(i, WMoveFrame)))
            GWrite32(base, At(i, WFrame), uint32_t(Get(base, i, WFrame) + 1));
        GWrite32(base, At(i, WMove), move);
        GWrite32(base, At(i, WMoveFrame), frame);
        GWrite32(base, At(i, WFrames), uint32_t(Get(base, i, WFrames) + 1));
        any = true;
    }
    linger = any ? 10 : (std::max)(0, linger - 1);
    fighter_look::g_active = linger > 0;
}

// The fighter's own colours of this frame were set (sub_822E2B40, added_fighters_gauge.cpp).
void added_fighters::WarpColour(uint8_t* base, uint32_t player)
{
    if (!State()) return;
    const int at = IndexOf(base, player);
    if (at < 0 || !Get(base, uint32_t(at), WOn)) return;
    bool over = false;
    const fighter_look::Look look = LookAt(base, uint32_t(at), over);
    uint32_t rgb[3];
    for (uint32_t c = 0; c < 3; ++c) rgb[c] = GRead32(base, player + kColour + 4 * c);
    fighter_look::Mark(rgb, look);
    for (uint32_t c = 0; c < 3; ++c) GWrite32(base, player + kColour + 4 * c, rgb[c]);
    if (over) GWrite32(base, At(uint32_t(at), WOn), 0);
}
