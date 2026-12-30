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
#include "added_fighters.h"
#include "kernel_shared.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unordered_map>
#include <vector>

extern "C" PPC_FUNC(__imp__sub_822EB118);
extern "C" PPC_FUNC(__imp__sub_8230DAB8);
extern "C" PPC_FUNC(__imp__sub_82545458);

namespace {

constexpr uint32_t kId = 84, kFloor = 72, kOutOfPlay = 132, kPartner = 172, kFrame = 212, kMove = 280, kSignal = 500, kAlone = 1012;
constexpr uint32_t kHead = 2176 + 24 * 8;                 // of the 14 bodies an attack has to meet (hitboxes.cpp)
constexpr uint32_t kEye = 304, kTarget = 320, kFov = 360, kPlaying = 400, kCameraFrame = 404, kCameraPlayer = 444;
constexpr float kManHead = 1620;                          // mm over the floor: where the game's shots expect a head
constexpr float kWide = 16.f / 9;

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

float GetF(uint8_t* base, uint32_t at) { const uint32_t v = GRead32(base, at); float f; std::memcpy(&f, &v, 4); return f; }
void PutF(uint8_t* base, uint32_t at, float f) { uint32_t v; std::memcpy(&v, &f, 4); GWrite32(base, at, v); }

std::string_view MoveName(uint8_t* base, uint32_t player)
{
    const uint32_t move = GRead32(base, player + kMove), name = move ? GRead32(base, move) : 0;
    if (!name) return {};
    const char* s = reinterpret_cast<const char*>(base + name);
    return { s, strnlen(s, 64) };
}
bool Contains(std::string_view name, std::string_view part) { return name.find(part) != std::string_view::npos; }

struct V
{
    float x, y, z;
    V operator+(const V& o) const { return { x + o.x, y + o.y, z + o.z }; }
    V operator-(const V& o) const { return { x - o.x, y - o.y, z - o.z }; }
    V operator*(float k) const { return { x * k, y * k, z * k }; }
    float Dot(const V& o) const { return x * o.x + y * o.y + z * o.z; }
    float Size() const { return std::sqrt(Dot(*this)); }
    bool Finite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }
};
V Get(uint8_t* base, uint32_t at) { return { GetF(base, at), GetF(base, at + 4), GetF(base, at + 8) }; }
void Put(uint8_t* base, uint32_t at, const V& v) { PutF(base, at, v.x); PutF(base, at + 4, v.y); PutF(base, at + 8, v.z); }

// ---- a team's win ------------------------------------------------------------------------------
struct HandOver { uint32_t from, move, to, value; };
std::vector<HandOver> g_owed;                             // given when `from` has left `move`

bool Hold(uint8_t* base, uint32_t player, uint32_t value)
{
    // (one without a partner leaves its pose at the same frame by itself)
    if (!added_fighters::Has(base, GRead32(base, player + kId)) || GRead32(base, player + kOutOfPlay) || GRead32(base, player + kAlone)) return false;
    const uint32_t partner = GRead32(base, player + kPartner), move = GRead32(base, player + kMove);
    const std::string_view name = MoveName(base, player);
    if (!partner || !(Contains(name, "_wem_") || Contains(name, "_wes_"))) return false;
    std::erase_if(g_owed, [&](const HandOver& h) { return h.from == player; });
    g_owed.push_back({ player, move, partner, value });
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

void GiveOwed(uint8_t* base)
{
    std::erase_if(g_owed, [&](const HandOver& h) {
        if (GRead32(base, h.from + kMove) == h.move) return false;
        GWrite32(base, h.to + kSignal, h.value);
        if (Trace()) std::fprintf(stderr, "[fighters] %08X is handed %u\n", h.to, h.value);
        return true;
    });
}

// ---- the shots ---------------------------------------------------------------------------------
enum Scene { kNone, kWin, kIntro };
// Which moves film one fighter. Not the waits, nor a team's last part and the poses for two: those shots are of both.
Scene Films(std::string_view name, bool alone)
{
    if (name.size() < 6 || name[2] != '_') return kNone;  // the donor's: ju_srm, ju_wem_1
    const std::string_view kind = name.substr(3);
    if (kind == "wem_1" || kind == "wes_2" || kind == "wnm_1" || kind == "wns_1" || (alone && kind == "wem_3")) return kWin;
    if (kind.starts_with("srm") || kind.starts_with("srs") || kind.starts_with("slm") || kind.starts_with("sls") || kind.starts_with("s0")) return kIntro;
    return kNone;
}

struct Shot { Scene scene = kNone; uint32_t player = 0, move = 0, frame = 0, cut = 0; bool moved = false; V eye{}, target{}, head{}, seen{}, place{}; };
std::unordered_map<uint32_t, Shot> g_shots;               // by camera

// The shot turned until `head` is at most `away` radians from its middle, and inside the middle of the picture.
void Keep(const V& eye, V& target, const V& head, float fov)
{
    constexpr float away = .2f, across = .45f, up = .5f;  // of half the width and half the height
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
        const float w = z * std::tan(fov * 3.14159265f / 360), h = w / kWide;
        const float x = to.Dot(right) / w, y = to.Dot(above) / h;
        const V along = to - right * (std::clamp(x, -across, across) * w) - above * (std::clamp(y, -up, up) * h);
        if ((std::fabs(x) > across || std::fabs(y) > up) && along.Size() > 1) look = along * (1 / along.Size());
    }
    target = eye + look * reach;
}

void Follow(uint8_t* base, uint32_t camera)
{
    const uint32_t player = GRead32(base, camera + kCameraPlayer);
    const bool ours = player && added_fighters::Has(base, GRead32(base, player + kId));
    const std::string_view name = ours ? MoveName(base, player) : std::string_view();
    const Scene scene = ours ? Films(name, GRead32(base, player + kAlone) != 0) : kNone;
    const uint32_t frame = GRead32(base, camera + kCameraFrame);
    const auto known = g_shots.find(camera);
    // The animation may go on when the pose is over, and leaves its last shot on screen when it is over itself.
    const bool playing = GRead32(base, camera + kPlaying) != 0;
    const bool held = known != g_shots.end() && known->second.player == player && frame >= known->second.frame
        && (playing || (Get(base, camera + kEye) - known->second.eye).Size() < 1);
    if (!held && (scene == kNone || !playing)) { g_shots.erase(camera); return; }

    Shot& s = g_shots[camera];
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
    Keep(eye, target, head, fov);
    if (Trace() && (starts || frame % 20 == 0))
        std::fprintf(stderr, "[fighters] shot %.*s frame %u fov %.0f: place %.0f %.0f %.0f head %.0f %.0f %.0f eye %.0f %.0f %.0f target %.0f %.0f %.0f -> eye %.0f %.0f %.0f target %.0f %.0f %.0f\n",
                     int(name.size()), name.data(), frame, fov, place.x, place.y, place.z, head.x, head.y, head.z, s.eye.x, s.eye.y, s.eye.z,
                     s.target.x, s.target.y, s.target.z, eye.x, eye.y, eye.z, target.x, target.y, target.z);
    if (!(Shots() & s.scene)) return;
    Put(base, camera + kEye, eye);
    Put(base, camera + kTarget, target);
    s.moved = true;
}
}

PPC_FUNC(sub_822EB118)                                    // a move property: (player, {id, value}, pass)
{
    if (added_fighters::Active()) added_fighters::MoveProperty(base, ctx.r3.u32, GRead32(base, ctx.r4.u32), GRead32(base, ctx.r4.u32 + 4), ctx.r5.u32);
    if (GRead32(base, ctx.r4.u32) == 0x80A2 && Hold(base, ctx.r3.u32, GRead32(base, ctx.r4.u32 + 4))) return;
    __imp__sub_822EB118(ctx, base);
}

PPC_FUNC(sub_8230DAB8)                                    // a requirement: ({id, value}, player, ..)
{
    if (!g_owed.empty() && GRead32(base, ctx.r3.u32) == 313) GiveOwed(base);
    __imp__sub_8230DAB8(ctx, base);
}

PPC_FUNC(sub_82545458)
{
    const uint32_t camera = ctx.r3.u32;
    if (const auto it = g_shots.find(camera); it != g_shots.end() && it->second.moved)
    {
        Put(base, camera + kEye, it->second.eye);         // the animation's own, should this frame leave the shot as it is
        Put(base, camera + kTarget, it->second.target);
        it->second.moved = false;
    }
    __imp__sub_82545458(ctx, base);
    if (added_fighters::Active()) Follow(base, camera);
}
