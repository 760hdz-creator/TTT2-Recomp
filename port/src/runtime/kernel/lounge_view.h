// Fighting Lounge presentation shared by the game thread and the hardware presenter.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>
#include "lounge_fighters.h"
#include "lounge_level.h"
#include "lounge_pose.h"
#include "lounge_spectate.h"

namespace lounge_view {
constexpr int Width = 1280, Height = 720, Cabinets = 20;
constexpr float Pi = 3.14159265f;
using lounge_level::Vec3;
// Layout comes from the active level (lounge_level.h): the legacy courtyard until a level file is loaded.
inline Vec3 CabinetPosition(int i) { return lounge_level::Active().cabinets[i].position; }
inline float CabinetFacing(int i) { return lounge_level::Active().cabinets[i].yaw; }
inline Vec3 SeatPosition(int i, int slot) { return lounge_level::Active().seats[i * 2 + slot].position; }
inline Vec3 BenchPosition(int i) { return lounge_level::Active().benches[i].position; }
inline float BenchFacing(int i) { return lounge_level::Active().benches[i].yaw; }
inline float DistanceSq(Vec3 a, Vec3 b) { return (a.x-b.x)*(a.x-b.x) + (a.z-b.z)*(a.z-b.z); }
inline int NearestCabinet(Vec3 p) {
    const float reach = lounge_level::Active().cabinetRadius;
    int nearest = -1; float distance = reach * reach;
    for (int i = 0; i < Cabinets; ++i)
        if (float d = DistanceSq(p, CabinetPosition(i)); d < distance) { distance = d; nearest = i; }
    return nearest;
}
inline int NearestBench(Vec3 p) {
    const float reach = lounge_level::Active().benchRadius;
    int nearest = -1; float distance = reach * reach;
    for (int i = 0; i < lounge_level::Benches; ++i)
        if (float d = DistanceSq(p, BenchPosition(i)); d < distance) { distance = d; nearest = i; }
    return nearest;
}
// The hot pool, from the level's MOB_ markers (the mobs sit on its floor in a ring and face its middle): players sit
// at the spots between them. Nothing else in the level names the pool, so a level with fewer than three mobs has
// none.
constexpr int PoolSpots = 4;
struct Pool {
    bool have = false;
    Vec3 center{0, 0, 0};
    float reach = 0;                              // from the middle to where a player can stand (its blocker's edge)
    lounge_level::Pose spots[PoolSpots];
};
inline Pool PoolOf(const lounge_level::LevelData& level) {
    Pool pool;
    const size_t mobs = level.mobs.size();
    if (mobs < 3) return pool;
    for (const auto& m : level.mobs) pool.center = pool.center + m.position * (1.0f / float(mobs));
    float radius = 0;
    for (const auto& m : level.mobs) radius += std::sqrt(DistanceSq(m.position, pool.center)) / float(mobs);
    const float first = std::atan2(level.mobs[0].position.x - pool.center.x, level.mobs[0].position.z - pool.center.z);
    for (int i = 0; i < PoolSpots; ++i) {
        // halfway between two mobs; more spots than mobs go round again from the next gap
        const float a = first + (float(i % int(mobs)) + .5f) * 6.2831853f / float(mobs);
        pool.spots[i] = {pool.center + Vec3{std::sin(a), 0, std::cos(a)} * radius, a + 3.14159265f};
    }
    pool.reach = radius + 1.3f;
    for (const auto& b : level.blockers)          // the blocker around the pool: its edge is where the floor begins
        if (std::abs(b.center.x - pool.center.x) < .3f && std::abs(b.center.z - pool.center.z) < .3f && b.half.x > radius && b.half.z > radius)
            pool.reach = (std::max)(b.half.x, b.half.z);
    pool.have = true;
    return pool;
}
inline bool NearPool(const Pool& pool, Vec3 p) {
    const float reach = pool.reach + 1.7f;        // the blocker is a square: its corners are further out
    return pool.have && DistanceSq(p, pool.center) < reach * reach;
}
// Getting out: onto the floor beside the pool, on the side the spot is at.
inline Vec3 PoolExit(const Pool& pool, int spot, float playerRadius);

// In front of the featured screen, near enough to look at it.
inline bool NearScreen(Vec3 p) {
    const auto& level = lounge_level::Active();
    const Vec3 f = lounge_level::Forward(level.screen.yaw);
    const float dx = p.x - level.screen.position.x, dz = p.z - level.screen.position.z;
    const float ahead = dx * f.x + dz * f.z, aside = std::abs(dx * f.z - dz * f.x);
    return ahead > 0 && ahead < 10 && aside < level.screenWidth * .5f + 1;
}
inline int Select(int selected, int dx, int dy) {
    return ((selected / 5 + dy + 4) % 4) * 5 + (selected % 5 + dx + 5) % 5;
}
enum class CabinetStatus { Empty, Waiting, Ready, Playing };
inline CabinetStatus Status(bool playing, int seated, bool ready0, bool ready1) {
    if (playing) return CabinetStatus::Playing;
    if (!seated) return CabinetStatus::Empty;
    return seated == 2 && ready0 && ready1 ? CabinetStatus::Ready : CabinetStatus::Waiting;
}
struct Card {
    CabinetStatus status = CabinetStatus::Empty;
    std::array<std::string, 2> players;
    std::array<bool, 2> ready{};
    std::array<std::string, 3> next;
    int queue = 0, mine = -1, queued = 0;
    std::string last;
    std::string stage;            // the match's stage: its name, or "Random" (lounge.cpp kStages)
    bool operator==(const Card&) const = default;
};
// The player's own cabinet plays again by itself (lounge.cpp AgainLocked): the host says so in the `last` text.
inline bool Again(const Card& c) { return c.mine >= 0 && c.status != CabinetStatus::Playing && c.last.find("NEXT MATCH SOON") != std::string::npos; }
inline int Featured(const std::array<Card, Cabinets>& cards) {
    int best = -1;
    for (int i = 0; i < Cabinets; ++i)
        if (cards[i].status == CabinetStatus::Playing && (best < 0 || cards[i].queue > cards[best].queue)) best = i;
    return best;
}
// The matches to watch: the cabinets being played, in order; then -1 (stop) while one is watched.
inline std::vector<int> LiveMatches(const std::array<Card, Cabinets>& cards, bool watching) {
    std::vector<int> live;
    for (int i = 0; i < Cabinets; ++i)
        if (cards[i].status == CabinetStatus::Playing && cards[i].mine < 0) live.push_back(i);
    if (watching) live.push_back(-1);
    return live;
}
struct Local {
    Vec3 position{0, 0, -28};
    float yaw = 0, cameraYaw = 0;
    int bench = -1;
    int pool = -1;                // in the hot pool, at this spot (Pool)
    float emote = 0;              // seconds of the emote left
    int emoteId = 0;              // which one (lounge_anim::Emote)
    bool seated = false;          // on a cabinet seat
    bool operator==(const Local&) const = default;
};
// Leaving a cabinet seat or a bench: stand in front of it, on the floor there.
inline Vec3 StandUp(Vec3 p, float facing, float distance) {
    const auto& level = lounge_level::Active();
    p = p + lounge_level::Forward(facing) * distance;
    float ground = 0;
    p.y = lounge_level::GroundHeight(level, p.x, p.z, p.y + level.stepUp, ground) ? ground : 0;
    return p;
}
inline Vec3 PoolExit(const Pool& pool, int spot, float playerRadius) {
    const Vec3 out = pool.spots[spot].position - pool.center;
    const float yaw = std::abs(out.x) > std::abs(out.z) ? (out.x > 0 ? 1.5707963f : -1.5707963f) : (out.z > 0 ? 0.0f : 3.14159265f);
    Vec3 from = pool.center;
    from.y = 0;
    return StandUp(from, yaw, pool.reach + playerRadius + .25f);
}
// A level file brings its own floor and blockers: on success p.y is the floor height there.
inline bool WalkableNative(const lounge_level::LevelData& level, Vec3& p) {
    float ground = 0;
    if (!lounge_level::GroundHeight(level, p.x, p.z, p.y, ground)) return false;
    const Vec3 q{p.x, ground, p.z};
    if (lounge_level::Blocked(level, q)) return false;
    p = q;
    return true;
}
inline bool Walkable(Vec3 p) {
    if (const auto& level = lounge_level::Active(); level.native) return WalkableNative(level, p);
    if (std::abs(p.x) > 27 || p.z < -31 || p.z > 21) return false;
    for (int i = 0; i < Cabinets; ++i) {
        Vec3 c = CabinetPosition(i);
        if (std::abs(p.x - c.x) < 1.15f && std::abs(p.z - c.z) < .95f) return false;
    }
    for (float x : {-18.0f, 18.0f})
        if (std::abs(p.x - x) < .8f && p.z > -5 && p.z < 1) return false;
    return true;
}
// (x, z): the way to go, as the camera sees it (x right, z ahead); `speed` in metres a second.
inline void MoveAt(Local& local, float x, float z, float speed, float dt) {
    if (!std::isfinite(dt) || dt <= 0 || !std::isfinite(x) || !std::isfinite(z) || !std::isfinite(speed) || speed <= 0) return;
    float length = std::hypot(x, z);
    if (length < .01f) return;
    x /= length; z /= length;
    float s = std::sin(local.cameraYaw), c = std::cos(local.cameraYaw);
    float dx = x*c + z*s, dz = -x*s + z*c;
    float step = (std::min)(speed, 12.0f) * (std::min)(dt, .1f);
    const Vec3 before = local.position;
    if (const auto& level = lounge_level::Active(); level.native) {
        // short pieces: a slow frame must not turn a ramp into a step too high to climb
        const int pieces = int(std::ceil(step / .15f));
        for (int i = 0; i < pieces; ++i) {
            Vec3 p = local.position; p.x += dx * step / pieces;
            if (WalkableNative(level, p)) local.position = p;
            p = local.position; p.z += dz * step / pieces;
            if (WalkableNative(level, p)) local.position = p;
        }
    } else {
        Vec3 p = local.position; p.x += dx * step;
        if (Walkable(p)) local.position.x = p.x;
        p = local.position; p.z += dz * step;
        if (Walkable(p)) local.position.z = p.z;
    }
    // the avatar faces the way it really went: along a wall it slides on, not into it (its stride would go
    // through the wall); against a wall it cannot pass it faces the wall
    const float wentX = local.position.x - before.x, wentZ = local.position.z - before.z;
    local.yaw = std::hypot(wentX, wentZ) > step * .05f ? std::atan2(wentX, wentZ) : std::atan2(dx, dz);
    local.emote = 0;
}
inline void Move(Local& local, float x, float z, bool sprint, float dt) {
    MoveAt(local, x, z, sprint ? lounge_anim::kRunSpeed : lounge_anim::kWalkSpeed, dt);
}
struct View {
    bool visible = false, grid = true, connected = false, host = false;
    int selected = 0, members = 0;
    Local local;
    std::array<Card, Cabinets> cards;
    std::string connection, chat;
    // The native renderer draws the courtyard itself: the painter then draws panels and prompts only, over a
    // transparent background. `local` stays at its default there (the avatar goes through PublishAvatar), so walking
    // does not repaint; the prompt needs only what is near.
    bool native = false;
    int nearCabinet = -1, nearBench = -1;
    bool nearPool = false;        // beside the hot pool, not in it
    // Watching a match (lounge_spectate.h): near the screen, the cabinet watched (-1 none) and how that goes, the
    // list of matches and the one under its cursor (a cabinet, -1 stop watching), and the picture over the whole view.
    bool nearScreen = false, watchMenu = false, watchFull = false;
    int watching = -1, watchSel = -1;
    lounge_spectate::Phase watch = lounge_spectate::Phase::Off;
    // The fighter menu (lounge_fighters.h): the entry under the cursor, the one chosen, and which have a model here.
    bool wheel = false;           // the wheel is open (lounge.cpp): its slice under the stick (-1 none) and its page
    int wheelSel = -1, wheelPage = 0;
    int wheelKind = 0;            // 0 the emotes, 1 the quick chat lines (kPhrases)
    // Chat in the lounge: the last lines (oldest first), and the line being typed while `chatting`.
    std::array<std::string, 3> chatLog;       // three: they stand under the cabinet prompt
    bool chatting = false;
    std::string draft;
    int prompts = 0;              // whose button names the hints show: button_prompts::Style (0 Xbox, 1 PS4, 2 PS5, 3 keyboard)
    bool keepFighters = true;     // a next match against the same opponent keeps the fighters (lounge.cpp)
    bool fighterMenu = false;
    // The pause menu (START): 0 closed, 1 its first page (RESUME / RESPAWN / SETTINGS / QUIT), 2 SETTINGS; the row under the
    // cursor; the lounge music's volume in percent and whether the player has a music file (lounge_music.h).
    int pauseMenu = 0, pauseSel = 0, musicVolume = 0;
    bool musicFile = false;
    int fighterSel = 0, fighter = 0;
    uint64_t fighterHave = 1;
    std::string fighterNote;      // how far the building of the models is (lounge_avatar_build.h), empty when nothing runs
    // The outfit of the fighter under the cursor: its number (0 the first costume), how many it has, and its name.
    int fighterOutfit = 0, fighterOutfits = 0;
    std::string fighterOutfitName;
    bool operator==(const View&) const = default;
};
inline const char* WatchNote(lounge_spectate::Phase p) {
    using P = lounge_spectate::Phase;
    return p == P::Starting ? "The match is about to start" : p == P::Between ? "Waiting for the next match"
        : p == P::NoVideo ? "No video from this match" : p == P::Live ? "LIVE" : "Connecting...";
}
// The quick chat lines of the pad's wheel, top first, clockwise.
inline constexpr const char* kPhrases[lounge_anim::WheelSlices] = {"Hello!", "Good game!", "Rematch?", "One more!", "Nice one!",
    "Come play at my cabinet", "Be right back", "Thanks!"};
// Cabinet light: red playing, purple queue, blue two seated, amber one seated, green empty; checked in that order.
inline std::array<float, 3> CabinetColor(const Card& c) {
    const int seated = int(!c.players[0].empty()) + int(!c.players[1].empty());
    if (c.status == CabinetStatus::Playing) return {1.0f, .16f, .18f};
    if (c.queue > 0) return {.65f, .25f, 1.0f};
    if (seated == 2) return {.20f, .50f, 1.0f};
    if (seated == 1) return {1.0f, .62f, .12f};
    return {.15f, .85f, .40f};
}
// What the native renderer needs of the published view, with no heap data: copied each frame without allocating.
constexpr int ScreenLines = 4, ScreenLineLength = 64;
struct Native {
    bool visible = false, grid = true, watchFull = false;
    float cabinetColor[Cabinets][3] = {};
    char screen[ScreenLines][ScreenLineLength] = {};   // the featured screen: real runtime data only
};
inline Native NativeOf(const View& v) {
    Native n;
    n.visible = v.visible; n.grid = v.grid; n.watchFull = v.watchFull;
    for (int i = 0; i < Cabinets; ++i) {
        const auto color = CabinetColor(v.cards[i]);
        for (int k = 0; k < 3; ++k) n.cabinetColor[i][k] = color[k];
    }
    auto put = [&](int line, const std::string& text) { std::snprintf(n.screen[line], ScreenLineLength, "%s", text.c_str()); };
    char number[8];
    if (v.watching >= 0) {                                  // until its picture is there, which takes the words' place
        const Card& c = v.cards[v.watching];
        std::snprintf(number, sizeof(number), "%02d", v.watching + 1);
        put(0, std::string("WATCHING CABINET ") + number);
        if (!c.players[0].empty() && !c.players[1].empty()) put(1, c.players[0] + "  VS  " + c.players[1]);
        put(2, WatchNote(v.watch));
    } else if (const int f = Featured(v.cards); f >= 0) {
        const Card& c = v.cards[f];
        std::snprintf(number, sizeof(number), "%02d", f + 1);
        put(0, std::string("FEATURED MATCH  /  CABINET ") + number);
        put(1, (c.players[0].empty() ? "?" : c.players[0]) + "  VS  " + (c.players[1].empty() ? "?" : c.players[1]));
        put(2, c.queue ? "NEXT UP: " + (c.next[0].empty() ? std::to_string(c.queue) + " QUEUED" : c.next[0]) : "NO QUEUE");
    } else {
        put(0, "NO ACTIVE MATCH");
        if (v.connected) put(1, std::to_string(v.members) + (v.members == 1 ? " PLAYER IN THE LOUNGE" : " PLAYERS IN THE LOUNGE"));
        else put(1, v.connection);
    }
    return n;
}
// Shared switches and measurements. Header-only so the standalone tests need no extra source.
namespace state {
inline std::atomic<bool> nativeWanted{true};     // the user's choice (display settings / TTT2_LOUNGE_RENDERER)
inline std::atomic<bool> nativeReady{false};     // the presenter has the level loaded and can draw it
inline std::atomic<bool> devOverlay{false};      // F3
inline std::atomic<bool> pageUp{false};          // the lounge page is open: the presenter may load the level now
inline std::atomic<uint32_t> fighter{0};         // the local avatar's fighter and outfit (lounge_fighters::WithOutfit), 0 = the box figure
inline std::atomic<bool> fighterMenu{false};     // the fighter menu is open: the camera shows the avatar from the front
inline std::atomic<bool> fighterChosen{false};   // a choice was confirmed: to be saved in the settings
inline std::atomic<float> updateMs{0};           // the game thread's lounge frame
inline std::atomic<uint64_t> netSent{0}, netReceived{0};   // lounge message bytes
inline std::mutex avatarMutex;
inline Local avatar;
inline lounge_pose::Remotes remotes;              // the other players (lounge_pose.h), under avatarMutex
}
inline void PublishAvatar(const Local& local) { std::lock_guard lock(state::avatarMutex); state::avatar = local; }
inline Local Avatar() { std::lock_guard lock(state::avatarMutex); return state::avatar; }
inline void PublishRemotes(const lounge_pose::Remotes& r) { std::lock_guard lock(state::avatarMutex); state::remotes = r; }
inline void Remotes(lounge_pose::Remotes& out) { std::lock_guard lock(state::avatarMutex); out = state::remotes; }
void Publish(const View& view);
// Paint runs only on the presenter thread. An unchanged serial means the caller can reuse its GPU texture.
bool Paint(std::vector<uint32_t>& pixels, uint64_t& serial);
// The native renderer's overlay: the same panels and text as premultiplied BGRA over a transparent background.
bool PaintOverlay(std::vector<uint32_t>& pixels, uint64_t& serial);
// The current view's renderer data. False when the lounge is not visible.
bool CurrentNative(Native& out);
bool Available();
void SetAvailable(bool available);
} // namespace lounge_view
