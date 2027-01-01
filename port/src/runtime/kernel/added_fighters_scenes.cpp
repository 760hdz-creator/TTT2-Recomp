// Intros and win poses of the added fighters (added_fighters.cpp). Their moves for these are the donor's, with the donor's
// timing and camera animations, but the pose in them is their own: longer, and going elsewhere.
//
// - A team's win is played in parts: the winner's pose (<code>_wem_1) while the partner waits (_wes_1), then the partner's
//   (_wes_2) while the winner waits (_wem_2), then both hold their last pose (_wem_3, _wes_3). A part hands over with move
//   property 0x80A2 at frame 100, where the game's own poses end: it writes the partner's signal word (+500), which that
//   one's waiting move tests (requirement 313), and which is cleared whenever its owner starts a move. A longer pose was
//   still going when the partner had finished and handed back, so that signal was lost and the scene never ended. Now the
//   part ends at its hand-over, and the signal is given once the fighter has left the move.
// - The camera animations (move property 0x82F7) are paths around the place the fighter stood in, made for the donor's
//   pose. sub_82545458 is such a camera's frame: +304 eye, +320 the point it looks at, +360 field of view, +400 playing,
//   +404 frame, +444 the fighter. The shot is moved along with the fighter's head, and turned if the head is still near
//   its edge.
//
// What both remember from frame to frame is in the game's own memory, on a page that every update writes, so a rewind
// (rollback.cpp) puts it back. It was the program's own: after a rewind in an intro the shot eased on from another place,
// and the game keeps for the fighters which of them the camera sees (MEASURED 2026-12-29, the rewind self-test in Arcade).
#include "added_fighters_space.h"
#include "kernel_shared.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <type_traits>

namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }

extern "C" PPC_FUNC(__imp__sub_822EB118);
extern "C" PPC_FUNC(__imp__sub_8230DAB8);
extern "C" PPC_FUNC(__imp__sub_82545458);

using namespace added_fighters;

namespace {

constexpr uint32_t kId = 84, kFloor = 72, kOutOfPlay = 132, kPartner = 172, kFrame = 212, kMove = 280, kSignal = 500, kAlone = 1012;
constexpr uint32_t kHead = 2176 + 24 * 8;                 // of the 14 bodies an attack has to meet (hitboxes.cpp)
constexpr uint32_t kEye = 304, kTarget = 320, kFov = 360, kPlaying = 400, kCameraFrame = 404, kCameraPlayer = 444;
constexpr float kManHead = 1620;                          // mm over the floor: where the game's shots expect a head

bool Trace()
{
    static const bool on = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    return on;
}
int Shots()                                               // test switch: 1 the win poses' shots, 2 the intros'
{
    static const char* v = std::getenv("TTT2_FIGHTERS_SHOTS");
    static const int bits = v ? std::atoi(v) : 3;
    return bits;
}

std::string_view MoveName(uint8_t* base, uint32_t player)
{
    const uint32_t move = GRead32(base, player + kMove), name = move ? GRead32(base, move) : 0;
    if (!name) return {};
    const char* s = reinterpret_cast<const char*>(base + name);
    return { s, strnlen(s, 64) };
}
bool Contains(std::string_view name, std::string_view part) { return name.find(part) != std::string_view::npos; }

// ---- what is remembered ------------------------------------------------------------------------
enum Scene : uint32_t { kNone, kWin, kIntro };
struct HandOver { uint32_t from, move, to, value; };      // given when `from` has left `move`; from 0: none
struct Shot { uint32_t camera; Scene scene; uint32_t player, move, frame, cut, moved; V eye, target, head, seen, place; };   // camera 0: none
constexpr uint32_t kMost = 4, kPage = 4096;
struct Memory { uint32_t written, next; HandOver owed[kMost]; Shot shots[kMost]; };
static_assert(std::is_trivially_copyable_v<Memory> && sizeof(Memory) <= kPage);

Memory* Remembered(uint8_t* base)                         // null: no memory for it
{
    static const uint32_t at = [] {
        const uint32_t p = xlive::GuestAlloc(2 * kPage);
        return p ? (p + kPage - 1) & ~(kPage - 1) : 0;
    }();
    return at ? reinterpret_cast<Memory*>(base + at) : nullptr;
}
Shot* ShotOf(Memory& m, uint32_t camera)
{
    for (Shot& s : m.shots)
        if (camera && s.camera == camera) return &s;
    return nullptr;
}

// ---- a team's win ------------------------------------------------------------------------------

bool Hold(uint8_t* base, uint32_t player, uint32_t value)
{
    // (one without a partner leaves its pose at the same frame by itself)
    if (!added_fighters::Has(base, GRead32(base, player + kId)) || GRead32(base, player + kOutOfPlay) || GRead32(base, player + kAlone)) return false;
    const uint32_t partner = GRead32(base, player + kPartner), move = GRead32(base, player + kMove);
    const std::string_view name = MoveName(base, player);
    Memory* const m = Remembered(base);
    if (!m || !partner || !(Contains(name, "_wem_") || Contains(name, "_wes_"))) return false;
    HandOver* owed = std::find_if(m->owed, m->owed + kMost, [&](const HandOver& h) { return h.from == player; });
    if (owed == m->owed + kMost) owed = std::find_if(m->owed, m->owed + kMost, [](const HandOver& h) { return !h.from; });
    if (owed == m->owed + kMost) return false;
    *owed = { player, move, partner, value };
    // The move's frame goes past any animation's end: whole, whole, 20.12 and twice as a float.
    constexpr uint32_t kPastTheEnd = 30000;
    GWrite32(base, player + kFrame, kPastTheEnd);
    GWrite32(base, player + 240, kPastTheEnd);
    GWrite32(base, player + 256, kPastTheEnd << 12);
    PutF(base, player + 248, float(kPastTheEnd));
    PutF(base, player + 252, float(kPastTheEnd));
    if (Trace()) std::fprintf(stderr, "[fighters] %.*s of %08X ends at its hand-over\n", int(name.size()), name.data(), player);
    return true;
}

void GiveOwed(uint8_t* base, bool asked)                  // before a requirement; asked: it tests the signal
{
    Memory* const m = Remembered(base);
    if (!m) return;
    m->written = 1;                                       // (each update asks many requirements: the page is always rewound)
    if (!asked) return;
    for (HandOver& h : m->owed)
    {
        if (!h.from || GRead32(base, h.from + kMove) == h.move) continue;
        GWrite32(base, h.to + kSignal, h.value);
        if (Trace()) std::fprintf(stderr, "[fighters] %08X is handed %u\n", h.to, h.value);
        h = {};
    }
}

// ---- the shots ---------------------------------------------------------------------------------
// Which moves film one fighter. Not the waits, nor a team's last part and the poses for two: those shots are of both.
Scene Films(std::string_view name, bool alone)
{
    if (name.size() < 6 || name[2] != '_') return kNone;  // the donor's: ju_srm, ju_wem_1
    const std::string_view kind = name.substr(3);
    if (kind == "wem_1" || kind == "wes_2" || kind == "wnm_1" || kind == "wns_1" || (alone && kind == "wem_3")) return kWin;
    if (kind.starts_with("srm") || kind.starts_with("srs") || kind.starts_with("slm") || kind.starts_with("sls") || kind.starts_with("s0")) return kIntro;
    return kNone;
}

void Follow(uint8_t* base, uint32_t camera)
{
    Memory* const m = Remembered(base);
    if (!m) return;
    const uint32_t player = GRead32(base, camera + kCameraPlayer);
    const bool ours = player && added_fighters::Has(base, GRead32(base, player + kId));
    const std::string_view name = ours ? MoveName(base, player) : std::string_view();
    const Scene scene = ours ? Films(name, GRead32(base, player + kAlone) != 0) : kNone;
    const uint32_t frame = GRead32(base, camera + kCameraFrame);
    Shot* known = ShotOf(*m, camera);
    // The animation may go on when the pose is over, and leaves its last shot on screen when it is over itself.
    const bool playing = GRead32(base, camera + kPlaying) != 0;
    const bool held = known && known->player == player && frame >= known->frame
        && (playing || (Get(base, camera + kEye) - known->eye).Size() < 1);
    if (!held && (scene == kNone || !playing))
    {
        if (known) *known = {};
        return;
    }

    if (!known)
    {
        known = std::find_if(m->shots, m->shots + kMost, [](const Shot& s) { return !s.camera; });
        if (known == m->shots + kMost) known = &m->shots[m->next++ % kMost];
        *known = {};
        known->camera = camera;
    }
    Shot& s = *known;
    const bool starts = !held;
    const uint32_t move = GRead32(base, player + kMove);
    if (starts) { s.scene = scene; s.move = move; }
    s.player = player; s.frame = frame;
    // The place stays where the pose began (an intro has a second one, for its close-up) and is where the pose led to once
    // the next move starts. The bodies are still the last scene's for the first frame, so a head counts only within reach
    // of the place, or a stride from where it was.
    V place{ GetF(base, player), GetF(base, player + kFloor) + kManHead, GetF(base, player + 8) };
    if (move != s.move) place = s.place;
    V head = Get(base, player + kHead);
    const V shown = s.eye;
    s.eye = Get(base, camera + kEye);
    s.target = Get(base, camera + kTarget);
    if (starts) s.seen = place;
    // The shot eases after the head, but starts on it: at the pose's second frame, and where the animation cuts.
    if (starts || (s.eye - shown).Size() > 500 || (place - s.place).Size() > 100) s.cut = 3;
    else if (s.cut) --s.cut;
    s.place = place;
    if (head.Finite() && ((head - place).Size() < 5000 || (head - s.seen).Size() < 600)) s.seen = head;
    else head = place;
    s.head = starts ? place : s.head + (head - s.head) * (s.cut ? 1.f : .25f);
    const float fov = GetF(base, camera + kFov);
    V eye = s.eye + (s.head - place), target = s.target + (s.head - place);
    if (!s.eye.Finite() || !s.target.Finite()) return;
    Keep(eye, target, head, fov, .5f);
    if (Trace() && (starts || frame % 20 == 0))
        std::fprintf(stderr, "[fighters] shot %.*s frame %u fov %.0f: place %.0f %.0f %.0f head %.0f %.0f %.0f eye %.0f %.0f %.0f target %.0f %.0f %.0f -> eye %.0f %.0f %.0f target %.0f %.0f %.0f\n",
                     int(name.size()), name.data(), frame, fov, place.x, place.y, place.z, head.x, head.y, head.z, s.eye.x, s.eye.y, s.eye.z,
                     s.target.x, s.target.y, s.target.z, eye.x, eye.y, eye.z, target.x, target.y, target.z);
    if (!(Shots() & s.scene)) return;
    Put(base, camera + kEye, eye);
    Put(base, camera + kTarget, target);
    s.moved = 1;
}
}

namespace added_fighters {

// The shot turned until `head` is at most `away` radians from its middle, and inside the middle of the picture.
void Keep(const V& eye, V& target, const V& head, float fov, float up)
{
    constexpr float away = .2f, across = .45f;             // of half the width; `up`: of half the height
    const V to = head - eye;
    const float reach = (target - eye).Size(), far = to.Size();
    if (!(reach > 1) || !(far > 1)) return;
    V look = (target - eye) * (1 / reach);
    const float angle = std::acos(std::clamp(look.Dot(to) / far, -1.f, 1.f));
    if (angle > away && angle < 3.1f)
        look = look * (std::sin(away) / std::sin(angle)) + to * (std::sin(angle - away) / std::sin(angle) / far);
    const float flat = std::hypot(look.x, look.z), z = to.Dot(look);
    if (fov > 1 && fov < 170 && flat > .2f && z > 1)
    {
        const V right{ -look.z / flat, 0, look.x / flat };
        const V above{ right.y * look.z - right.z * look.y, right.z * look.x - right.x * look.z, right.x * look.y - right.y * look.x };
        const float w = z * std::tan(fov * 3.14159265f / 360), h = w / (16.f / 9);
        const float x = to.Dot(right) / w, y = to.Dot(above) / h;
        const V along = to - right * (std::clamp(x, -across, across) * w) - above * (std::clamp(y, -up, up) * h);
        if ((std::fabs(x) > across || std::fabs(y) > up) && along.Size() > 1) look = along * (1 / along.Size());
    }
    target = eye + look * reach;
}
}

// An added fighter's win scene says one line. The donors' win scenes have parts, and each part says a quote (a round
// win: `la_wem_1`, then `la_wem_3`; a match win with a partner: `la_wnm_1`, then the pair's): the game's own are short
// ones, a Tekken 7 or Tekken 8 fighter's are whole lines, and the second began over the first. A move that is no win
// pose makes the next win's first line free again.
static bool SecondWinLine(uint8_t* base, uint32_t player, uint32_t id, uint32_t value)
{
    static bool said[8];
    const uint32_t slot = GRead32(base, player + 76);
    if (slot >= std::size(said) || !added_fighters::Has(base, GRead32(base, player + kId))) return false;
    const std::string_view name = MoveName(base, player);
    if (!(name.size() > 5 && name[2] == '_' && name[3] == 'w' && (name[4] == 'e' || name[4] == 'n'))) { said[slot] = false; return false; }
    if (!(id == 0x82F9 && (value & 0xFFFFF000) == 0x0E003000) && !(id == 0x8300 && (value & 0xFF000000) == 0x0D000000)) return false;
    if (said[slot]) return true;
    said[slot] = true;
    return false;
}

PPC_FUNC(sub_822EB118)                                    // a move property: (player, {id, value}, pass)
{
    if (added_fighters::Active() && !ctx.r5.u32 && SecondWinLine(base, ctx.r3.u32, GRead32(base, ctx.r4.u32), GRead32(base, ctx.r4.u32 + 4))) return;
    if (added_fighters::Active())
    {
        const uint32_t id = GRead32(base, ctx.r4.u32), value = GRead32(base, ctx.r4.u32 + 4);
        static const bool props = std::getenv("TTT2_FIGHTERS_PROPS") != nullptr;                           // test switch: every property that fires
        if (props && !ctx.r5.u32 && id >= 0x8000)
            std::fprintf(stderr, "[fighters] property %04X %u of %u in %.*s at %d\n", id, value, GRead32(base, ctx.r3.u32 + kId), int(MoveName(base, ctx.r3.u32).size()), MoveName(base, ctx.r3.u32).data(), int(GRead32(base, ctx.r3.u32 + kFrame)));
        added_fighters::MoveProperty(base, ctx.r3.u32, id, value, ctx.r5.u32);
        added_fighters::ArcProperty(base, ctx.r3.u32, id, value, ctx.r5.u32);
        added_fighters::GaugeProperty(base, ctx.r3.u32, id, value, ctx.r5.u32);
        added_fighters::WarpProperty(base, ctx.r3.u32, id, value, ctx.r5.u32);
    }
    if (GRead32(base, ctx.r4.u32) == 0x80A2 && Hold(base, ctx.r3.u32, GRead32(base, ctx.r4.u32 + 4))) return;
    const uint32_t player = ctx.r3.u32, id = GRead32(base, ctx.r4.u32), value = GRead32(base, ctx.r4.u32 + 4), pass = ctx.r5.u32;
    __imp__sub_822EB118(ctx, base);
    if (added_fighters::Active()) added_fighters::ThrowDamage(base, player, id, value, pass);
}

PPC_FUNC(sub_8230DAB8)                                    // a requirement: ({id, value}, player, ..)
{
    if (added_fighters::Active())
    {
        GiveOwed(base, GRead32(base, ctx.r3.u32) == 313);
        bool holds = false;
        if (added_fighters::GaugeTest(base, ctx.r4.u32, GRead32(base, ctx.r3.u32), GRead32(base, ctx.r3.u32 + 4), holds)) { ctx.r3.u64 = holds; return; }
    }
    __imp__sub_8230DAB8(ctx, base);
}

PPC_FUNC(sub_82545458)
{
    const uint32_t camera = ctx.r3.u32;
    if (GiantShot(base, camera, false)) { __imp__sub_82545458(ctx, base); GiantShot(base, camera, true); return; }
    Memory* const m = added_fighters::Active() ? Remembered(base) : nullptr;
    if (Shot* const s = m ? ShotOf(*m, camera) : nullptr; s && s->moved)
    {
        Put(base, camera + kEye, s->eye);                 // the animation's own, should this frame leave the shot as it is
        Put(base, camera + kTarget, s->target);
        s->moved = 0;
    }
    __imp__sub_82545458(ctx, base);
    if (added_fighters::Active()) Follow(base, camera);
}
