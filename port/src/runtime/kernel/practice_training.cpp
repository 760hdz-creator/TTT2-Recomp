// Practice's training pictures (offline Practice only), from the fighters' own state after each battle tick. Nothing is
// written to the fighters. Each has a row in the pause menu's ADVANCED SETTINGS or its HUD Information (kMenuRows).
//   FRAME DATA     startup, active frames, hit level, damage, frame advantage, counter hits, punishes, distance (frame_data.h)
//   INPUT HISTORY  each side's inputs with the frames they were held (input_history.h)
//   Slow Motion    the fight at 1/2 or 1/4 of its speed (PracticeSlowHolds); not kept
//   Hitboxes       the attack's lines and the bodies' spheres in the scene (hitboxes.h); not kept
//
// MEASURED 2026-12-29 on the 360 game (recordings below). A fighter: +0 / +8 position x, z; +152 the opponent in play; +212
// the move's frame; +280 its record; +444 / +448 the attack's damage and hit level; +440 the hits of the combo it is in, 0 after it;
// +488 the last hit's damage as dealt (one hit); +522 (16 bits)
// the last frame before it can act; +872 posture; +1148 the tick's events (0x400000 hit, 0x10000000 blocked, 0x40000 a counter
// hit); +2044 the buttons after the game's button settings: 0x200 / 0x400 / 0x800 / 0x1000 held for 1 to 4, 0x4000 tag; +2048 the
// direction as a number pad bit, 6 towards the opponent; +2064 the controller itself: 1 up, 2 down, 4 left, 8 right; +10568, on a side's first fighter, the side's fighter in play (changes in the middle of a tag). A move record: +0x64
// and +0x68 its first and last active frame. Battle state 21 is Practice, 22 the command list's demo.
//
// The recorder the numbers are checked with:
//   TTT2_FIGHT_REC=<file>   every battle tick: "FREC", tick, battle state, paused, then for each side the fighter in play: its
//                           address, its move record's address, kFighterBytes of the fighter and kMoveBytes of the record.
//                           Numbers little-endian, the copied memory as the game has it (big-endian). port/tools/fight_rec.py
// Only in offline Practice (Allowed).
#include "kernel_shared.h"
#include "button_prompts.h"
#include "coop_play.h"
#include "display_settings.h"
#include "frame_data.h"
#include "hitboxes.h"
#include "input_history.h"
#include "keyboard_keys.h"
#include "menu_host.h"
#include "online_2v2.h"
#include "practice_training.h"
#include "overlay_canvas.h"
#include <windows.h>
#include <xinput.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

bool XSessionAnyActive();               // xsession.cpp
uint16_t HostControllerButtons();       // kernel_xam.cpp

namespace
{
constexpr uint32_t kFighterTable = 0x82E88878, kBattleState = 0x82EAC03C, kMoveRecord = 280;
constexpr uint32_t kPracticeSettings = 0x82DD5F48;      // +24 BATTLE POSITION, +32 STATUS (CPU), +36 REVERSE
constexpr uint32_t kInPlay = 10568, kPartner = 172, kPractice = 21;
constexpr uint32_t kFighterBytes = 0x2A00, kMoveBytes = 0x80;

// Offline Practice, and nobody else in the game. The fight an online search waits in is Practice to the battle state as
// well, and has no session until the search has found or made one: the game's mode tells them apart (MEASURED 2026-12-29:
// 9 a fight, 33 the search's).
bool Allowed() { return online2v2::CurrentMode() == 9 && !XSessionAnyActive() && coop::Current() != coop::State::Host; }

bool GuestData(uint32_t a) { return a >= 0x10000 && a < 0xFFF00000; }

frame_data::Tracker g_tracker;          // the game's main thread
uint32_t g_ticks = 0;                   // since the fight began
constexpr uint32_t kFadeIn = 45;        // the picture comes up from black
ULONGLONG g_lastFight = 0;              // the last battle tick of Practice, paused or not
std::atomic<ULONGLONG> g_tickAt{ 0 };
std::atomic<bool> g_kept{ false };      // a position is remembered
input_history::History g_inputs[2];     // written on the game's main thread, under g_lock
std::mutex g_lock;                      // what the presenter reads
frame_data::Panel g_panels[2];
uint32_t g_generation[practice_training::kPieces] = {};
bool g_shown[practice_training::kPieces] = {};
using practice_training::kPieces;

void Hide() { std::lock_guard l(g_lock); std::fill(std::begin(g_shown), std::end(g_shown), false); }
void StartOver()
{
    g_tracker.Reset();
    g_ticks = 0;
    std::lock_guard l(g_lock);
    for (auto& h : g_inputs) h = {};
}

uint32_t InPlay(uint8_t* base, uint32_t lead)
{
    const uint32_t f = PPC_LOAD_U32(lead + kInPlay);
    return f && (f == lead || f == PPC_LOAD_U32(lead + kPartner)) ? f : lead;
}
frame_data::Fighter Read(uint8_t* base, uint32_t a)
{
    const auto f32 = [&](uint32_t at) { const uint32_t v = PPC_LOAD_U32(at); float f; std::memcpy(&f, &v, 4); return f; };
    frame_data::Fighter f;
    f.id = a; f.move = PPC_LOAD_U32(a + kMoveRecord); f.events = PPC_LOAD_U32(a + 1148);
    f.frame = int(PPC_LOAD_U32(a + 212)); f.last = int16_t(PPC_LOAD_U16(a + 522));
    f.damage = int(PPC_LOAD_U32(a + 444)); f.level = int(PPC_LOAD_U32(a + 448)); f.hurt = int(PPC_LOAD_U32(a + 488)); f.hits = int(PPC_LOAD_U32(a + 440));
    f.health = int(PPC_LOAD_U32(a + 96) >> 16);
    f.posture = int(PPC_LOAD_U32(a + 872)); f.x = f32(a); f.z = f32(a + 8);
    if (GuestData(f.move)) { f.activeFirst = int(PPC_LOAD_U32(f.move + 0x64)); f.activeLast = int(PPC_LOAD_U32(f.move + 0x68)); }
    return f;
}

void Record(uint8_t* base, bool paused)
{
    static const char* const path = std::getenv("TTT2_FIGHT_REC");
    static std::FILE* const file = path ? std::fopen(path, "wb") : nullptr;
    static uint32_t tick = 0;
    if (!file) return;
    const uint32_t head[4] = { 0x43455246, tick++, PPC_LOAD_U32(kBattleState), paused };
    const uint32_t f[2] = { PPC_LOAD_U32(kFighterTable), PPC_LOAD_U32(kFighterTable + 4) };
    if (!GuestData(f[0]) || !GuestData(f[1])) return;
    std::fwrite(head, 1, sizeof(head), file);
    static const uint8_t none[kMoveBytes] = {};
    for (const uint32_t lead : f)
    {
        const uint32_t a = InPlay(base, lead);
        const uint32_t move = PPC_LOAD_U32(a + kMoveRecord), at[2] = { a, move };
        std::fwrite(at, 1, sizeof(at), file);
        std::fwrite(base + a, 1, kFighterBytes, file);
        std::fwrite(GuestData(move) ? base + move : none, 1, kMoveBytes, file);
    }
    std::fflush(file);
}
}

// The positions. BACK and A held together, in either order, once for each time: both fighters start over where POSITION
// SETTINGS put them. The game has this itself, on the same buttons, but only with BATTLE POSITION on (off at first, and each
// time Practice opens): this is for when it is off. By the game's own start of a Practice round (sub_825DD1A0: this set-up, then the camera's update).
// The right stick's button remembers where both stand, the left one's starts over there (both together are the free camera's).
// From the controllers, not the fighter's buttons (+2044): the game empties those while BACK is down. BACK alone does
// nothing in Practice. Before the battle tick, on the game's main thread.
void PracticeTrainingBefore(const PPCContext& ctx, uint8_t* base, bool paused)
{
    static bool held = false;               // pressed under the pause menu: no reset when it closes
    static uint16_t sticks = 0;             // the sticks' buttons pressed since both were up
    static uint32_t kept[2][2] = {};        // x and z of each side
    static int placing = 0;                 // ticks to put them there still: the game's set-up places them once more on the first
    if (paused) { held = true; sticks = 0xC0; return; }
    if (!Allowed()) { g_kept = false; return; }
    if (PPC_LOAD_U32(kBattleState) != kPractice || PPC_LOAD_U32(kBattleState + 4) != kPractice) return;
    const uint32_t lead[2] = { PPC_LOAD_U32(kFighterTable), PPC_LOAD_U32(kFighterTable + 4) };
    const uint16_t pad = HostControllerButtons();
    const bool chord = (pad & 0x1020) == 0x1020, restart = chord && !held;
    held = chord;
    uint16_t click = 0;                     // when it is let go, so that the other one can still come
    if (pad & 0xC0) sticks |= pad & 0xC0; else { click = sticks; sticks = 0; }
    if (!GuestData(lead[0]) || !GuestData(lead[1])) return;
    const auto place = [&] { for (int s = 0; s < 2; ++s) for (int i = 0; i < 2; ++i) PPC_STORE_U32(InPlay(base, lead[s]) + 8 * i, kept[s][i]); };
    if (placing) { --placing; place(); }
    if (click == 0x80 && display_settings::GetFrameData())
    {
        for (int s = 0; s < 2; ++s) for (int i = 0; i < 2; ++i) kept[s][i] = PPC_LOAD_U32(InPlay(base, lead[s]) + 8 * i);
        g_kept = true;
        std::lock_guard l(g_lock);
        ++g_generation[8];
    }
    const bool back = click == 0x40 && g_kept && display_settings::GetFrameData();
    if (restart || back) g_tracker.Reset();
    if (!back && (!restart || PPC_LOAD_U32(kPracticeSettings + 24))) return;
    PPCContext call = ctx;
    call.r3.u64 = 15;
    sub_822CDD98(call, base);
    placing = back ? 3 : 0;
    if (back) place();
    sub_82542CC0(call, base);
    call.r4.u64 = 0;
    sub_82542338(call, base);
    std::fprintf(stderr, "[practice] %s\n", back ? "back to the remembered position" : "position reset");
}

// Slow motion: the fight stands still on all but every 2nd or 4th tick, through the battle tick's own "paused" argument as
// for the free camera (photo_camera.cpp), and the controllers with it: a change is shown on the reads before a tick that
// runs only, with every button pressed since the last one, so no press is lost. True: hold this tick.
namespace
{
bool g_hitboxes = false;                // the game's main thread
std::atomic<int> g_slow{ 1 };           // every how many ticks the fight moves on
std::atomic<int> g_slowTick{ 0 };       // ticks since it did
std::atomic<uint32_t> g_slowRuns{ 0 };  // the ticks that ran
std::atomic<ULONGLONG> g_slowAt{ 0 };   // the last tick of a slowed fight
}
bool PracticeSlowHolds(uint8_t* base, bool paused)
{
    const int every = g_slow.load();
    if (every < 2 || paused || PPC_LOAD_U32(kBattleState) != kPractice || !Allowed())
    {
        g_slowTick = 0; g_slowAt = 0;
        return false;
    }
    g_slowAt = GetTickCount64();
    if (++g_slowTick < every) return true;
    g_slowTick = 0;
    ++g_slowRuns;
    return false;
}
void PracticeHitboxes(uint8_t* base)
{
    HitboxTick(base, g_hitboxes && PPC_LOAD_U32(kBattleState) == kPractice && Allowed());
}
void PracticeSlowTickDone(uint8_t* base)
{
    PPC_STORE_U8(PPC_LOAD_U32(0x82E6B6F8) + 640, 0);        // the picture is drawn, not kept (photo_camera.cpp)
}
void PracticeSlowPad(uint32_t user, XINPUT_GAMEPAD& pad)
{
    static XINPUT_GAMEPAD shown[4] = {};
    static uint16_t since[4] = {};
    static uint32_t run[4] = {};
    if (GetTickCount64() - g_slowAt.load() > 250) { shown[user] = pad; since[user] = 0; return; }
    if (const uint32_t now = g_slowRuns.load(); now != run[user]) { run[user] = now; since[user] = 0; }
    since[user] |= pad.wButtons;
    if (g_slowTick.load() + 1 >= g_slow.load()) { shown[user] = pad; shown[user].wButtons = since[user]; }
    pad = shown[user];
}

// The battle tick is done (diag_hooks.cpp), on the game's main thread.
void PracticeTrainingTick(uint8_t* base, bool paused)
{
    if (!Allowed()) { Hide(); return; }
    Record(base, paused);
    const uint32_t lead[2] = { PPC_LOAD_U32(kFighterTable), PPC_LOAD_U32(kFighterTable + 4) };
    if (PPC_LOAD_U32(kBattleState) != kPractice || !GuestData(lead[0]) || !GuestData(lead[1])) { StartOver(); Hide(); return; }
    const bool data = display_settings::GetFrameData(), inputs = display_settings::GetInputHistory();
    if (paused || (!data && !inputs)) { g_lastFight = GetTickCount64(); Hide(); return; }
    const frame_data::Fighter now[2] = { Read(base, InPlay(base, lead[0])), Read(base, InPlay(base, lead[1])) };
    const ULONGLONG ms = GetTickCount64();
    if (ms - g_lastFight > 2000) StartOver();                   // back from somewhere else
    g_lastFight = g_tickAt = ms;
    g_tracker.Tick(now);
    const bool up = ++g_ticks >= kFadeIn;
    static uint32_t prompts = 0;                        // the buttons' names changed
    std::lock_guard l(g_lock);
    if (const uint32_t p = button_prompts::Generation(); p != prompts) { prompts = p; ++g_generation[8]; }
    for (int side = 0; side < 2; ++side)
    {
        if (const frame_data::Panel& p = g_tracker.Side(side); !(p == g_panels[side])) { g_panels[side] = p; ++g_generation[side]; ++g_generation[6 + side]; }
        g_shown[side] = g_shown[6 + side] = g_shown[8] = up && data;
        const uint32_t held = PPC_LOAD_U32(now[side].id + 2044);
        input_history::History& h = g_inputs[side];
        if (h.Tick(uint8_t(PPC_LOAD_U32(now[side].id + 2064) & 15), uint8_t((held >> 9 & 15) | (held & 0x4000 ? 16 : 0)))) ++g_generation[4 + side];
        ++g_generation[2 + side];
        g_shown[2 + side] = up && inputs && h.Used();
        g_shown[4 + side] = g_shown[2 + side] && h.Count() > 1;
    }
}

namespace practice_training
{
namespace
{
struct Prompt { std::string keys, does; };
std::vector<Prompt> Prompts(bool kept)
{
    using namespace keyboard_keys;
    std::string back = "BACK", a = "A", left = "LS", right = "RS";
    switch (button_prompts::Current())
    {
    case button_prompts::Style::PlayStation4: back = "SHARE"; a = "CROSS"; left = "L3"; right = "R3"; break;
    case button_prompts::Style::PlayStation5: back = "CREATE"; a = "CROSS"; left = "L3"; right = "R3"; break;
    case button_prompts::Style::Keyboard: return { { KeyName(Key(Back)) + " + " + KeyName(Key(A)), "Restart" } };       // (no key for the sticks' buttons)
    default: break;
    }
    std::vector<Prompt> out{ { right, "Remember position" } };
    if (kept) out.push_back({ left, "Back to it" });
    out.push_back({ back + " + " + a, "Restart" });
    return out;
}
}

constexpr float kPanelWide = 262, kPanelHigh = 103, kPanelsTop = 424;
constexpr int kKeys = 8;                                // the piece with the keys
constexpr float kLine = 18, kInputsTop = 186;           // the input history's lines, under the portraits

Place PlaceOf(int piece)
{
    const bool right = piece & 1;
    if (piece == kKeys) return { 104, 690 };
    if (piece < 2) return { 104, kPanelsTop, right };                               // under the game's own combo text
    if (piece >= 6) return { 104, kPanelsTop + kPanelHigh + 6, right };
    return { 6, piece < 4 ? kInputsTop : kInputsTop + kLine, right };
}

bool Shown(int piece, uint32_t& generation)
{
    std::lock_guard l(g_lock);
    generation = g_generation[piece];
    return g_shown[piece] && GetTickCount64() - g_tickAt.load() < 500;        // the ticks stop with the fight
}

namespace
{
using overlay::Canvas;
// Lines `first` to `last` of a side's input history: the frames, the direction and the buttons (1 2 over 3 4, T tag).
bool PaintInputs(int side, size_t first, size_t last, int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    input_history::History h;
    { std::lock_guard l(g_lock); h = g_inputs[side]; }
    last = (std::min)(last, h.Count());
    if (first >= last) return false;
    const float k = outH / 720.f;
    const auto u = [&](float v) { return int(v * k + .5f); };
    width = u(88);
    height = u(kLine * float(last - first));
    Canvas c(width, height);
    if (!c.Ok()) return false;
    c.Box(0, 0, width, height, 0x070B14, .62f);
    static const uint32_t kButtons[4] = { 0xF06AD2, 0x46E0A4, 0x7C9CFF, 0xFF5C54 };        // as the game's COMMAND HISTORY
    for (size_t i = first; i < last; ++i)
    {
        const input_history::Input& in = h.Row(i);
        const float top = kLine * float(i - first), mid = (top + kLine / 2) * k;
        if (!i) c.Box(0, 0, width, height, side ? 0x3C8CFF : 0xFF4646, .30f);
        c.Text(u(27), u(top + 1), u(13), true, i ? 0xC4D2E0 : 0xFFFFFF, std::to_string(in.frames), 2);
        const int dx = (in.direction >> 3 & 1) - (in.direction >> 2 & 1), dy = (in.direction >> 1 & 1) - (in.direction & 1);
        if (dx || dy) c.Arrow(40 * k, mid, 7 * k, float(dx), float(dy), 0xFFFFFF);
        else c.Dot(40 * k, mid, 2 * k, 0x9FB4C8, .8f);
        for (int b = 0; b < 4; ++b)
        {
            const bool on = in.buttons >> b & 1;
            c.Dot((b & 1 ? 66 : 57) * k, mid + (b & 2 ? 4.2f : -4.2f) * k, (on ? 3.7f : 2.6f) * k, on ? kButtons[b] : 0x71839A, on ? 1.f : .6f);
        }
        if (in.buttons & 16) c.Text(u(80), u(top + 1), u(13), true, 0xFFC83C, "T", 1);
    }
    pixels = std::move(c.Pixels());
    return true;
}
}

namespace
{
bool PaintKeys(int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    const auto u = [&](float v) { return int(v * outH / 720.f + .5f); };
    const std::vector<Prompt> all = Prompts(g_kept.load());
    height = u(22);
    width = u(12);
    {
        Canvas measure(1, 1);
        if (!measure.Ok()) return false;
        for (const Prompt& p : all) width += measure.Width(u(12), true, p.keys) + u(6) + measure.Width(u(12), false, p.does) + u(16);
    }
    Canvas c(width, height);
    if (!c.Ok()) return false;
    c.Round(0, 0, float(width), float(height), float(u(5)), 0x070B14, .74f);
    int x = u(12);
    for (const Prompt& p : all)
    {
        x += c.Text(x, u(3), u(12), true, 0xFFC83C, p.keys) + u(6);
        x += c.Text(x, u(3), u(12), false, 0xFFFFFF, p.does) + u(16);
    }
    pixels = std::move(c.Pixels());
    return true;
}
}

bool Paint(int piece, int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    const int side = piece & 1;
    if (piece >= 4 && piece < 6) return PaintInputs(side, 1, input_history::kRows, outH, pixels, width, height);
    if (piece >= 2 && piece < 4) return PaintInputs(side, 0, 1, outH, pixels, width, height);
    if (piece == kKeys) return PaintKeys(outH, pixels, width, height);
    frame_data::Panel p;
    { std::lock_guard l(g_lock); p = g_panels[side]; }
    const auto u = [&](float v) { return int(v * outH / 720.f + .5f); };
    constexpr uint32_t kLabel = 0xB4C4D6, kValue = 0xFFFFFF, kAhead = 0x5CB4FF, kBehind = 0xFF6A5E, kGold = 0xFFC83C;
    using frame_data::Contact;
    struct Row { const char* label; std::string value; uint32_t rgb; };
    std::vector<Row> rows;
    char text[48];
    if (piece < 2)
    {
        rows.push_back({ "Total Damage", std::to_string(p.totalDamage), kValue });
        rows.push_back({ "Max Combo Damage", std::to_string(p.maxCombo), kValue });
        rows.push_back({ "Damage", std::to_string(p.hitDamage) + (p.percent >= 0 ? " (" + std::to_string(p.percent) + "%)" : ""), kValue });
        rows.push_back({ "Combo", std::to_string(p.hits) + (p.hits == 1 ? " hit, " : " hits, ") + std::to_string(p.comboDamage), p.hits > 1 ? kGold : kValue });
        rows.push_back({ "Hit Effect", p.contact == Contact::None ? "-" : p.contact == Contact::Block ? "Blocked" : p.contact == Contact::Throw ? "Throw" : p.contact == Contact::Counter ? "Counter Hit"
                         : p.punish ? "Punish" : p.knockdown ? "Knockdown" : "Hit", p.contact == Contact::Counter || p.punish ? kGold : kValue });
    }
    else
    {
        static const char* const kLevels[] = { "", "  High", "  Mid", "  Low", "  Special Low", "" };
        static const char* const kStatus[] = { "Standing", "Crouching", "Airborne", "Lying", "Getting Up" };
        const bool any = p.startup > 0;
        std::string startup = "-";
        if (any) startup = "i" + std::to_string(p.startup) + (p.activeEnd > p.startup ? "~" + std::to_string(p.activeEnd) : "") + kLevels[int(p.level)];
        rows.push_back({ "Startup", startup, kValue });
        rows.push_back({ "Frame", !p.hasAdvantage ? "-" : (p.advantage > 0 ? "+" : "") + std::to_string(p.advantage),
                         !p.hasAdvantage || !p.advantage ? kValue : p.advantage > 0 ? kAhead : kBehind });
        rows.push_back({ "Whiff", any ? "total " + std::to_string(p.total) + " / recovery " + std::to_string(p.recovery) : "-", kValue });
        rows.push_back({ "Status", kStatus[int(p.status)], kValue });
        std::snprintf(text, sizeof(text), "%.2f", p.metres);
        rows.push_back({ "Distance", text, kValue });
    }
    width = u(kPanelWide); height = u(kPanelHigh);
    Canvas c(width, height);
    if (!c.Ok()) return false;
    const uint32_t accent = side ? 0x3C8CFF : 0xFF4646;                 // the sides' own colours in this game's HUD
    c.Round(0, 0, float(width), float(height), float(u(5)), 0x070B14, .74f);
    c.Box(side ? width - u(3) : 0, u(5), side ? width : u(3), height - u(5), accent, 1);
    for (size_t i = 0; i < rows.size(); ++i)
    {
        const float top = 4 + 19 * float(i);
        if (i) c.Box(u(10), u(top), width - u(10), u(top) + 1, 0xFFFFFF, .07f);
        c.Text(u(12), u(top + 1), u(12.5f), false, kLabel, rows[i].label);
        c.Text(width - u(12), u(top), u(13.5f), true, rows[i].rgb, rows[i].value, 2);
    }
    pixels = std::move(c.Pixels());
    return true;
}

const MenuRow kMenuRows[4] = {
    { "01-09-04", "09", "FRAME DATA", "Show startup, active frames, damage and frame advantage.", {}, 0,
      [] { return display_settings::GetFrameData() ? 0 : 1; }, [](int v) { display_settings::SetFrameData(v == 0); } },
    { "01-09-04", "10", "INPUT HISTORY", "Show the inputs and how many frames each was held.", {}, 1,
      [] { return display_settings::GetInputHistory() ? 0 : 1; }, [](int v) { display_settings::SetInputHistory(v == 0); } },
    { "01-09", "06", "Slow Motion", "Left / right: the fight at half or a quarter of its speed.", { "<  OFF  >", "<  1/2  >", "<  1/4  >" }, 0,
      [] { return g_slow.load() / 2; }, [](int v) { g_slow = v == 2 ? 4 : v + 1; } },
    { "01-09", "07", "Hitboxes", "Left / right: show what a move hits with (red) and where a body can be hit (blue).", { "<  OFF  >", "<  ON  >" }, 0,
      [] { return g_hitboxes ? 1 : 0; }, [](int v) { g_hitboxes = v != 0; } },
};

// The rows' value lists (LEFT / RIGHT; A goes back, as on the game's own HUD Information rows) take the settings as their page opens and give them back while it is up.
void MenuFrame(PPCContext& ctx, uint8_t* base)
{
    static std::string open;                    // the page whose rows have their settings
    const std::string frame = PPC_LOAD_U32(kBattleState) == kPractice ? menu_host::CurrentFrame(ctx, base) : std::string();
    const std::string page = frame == "FramePracticeMenu01-09" ? "01-09" : frame == "FramePracticeMenu01-09-04" ? "01-09-04" : "";
    if (page.empty()) { open.clear(); return; }
    const auto name = [&](const char* kind, const MenuRow& r) { return std::string(kind) + page + "-" + r.number; };
    if (open != page)
    {
        for (const MenuRow& r : kMenuRows)
            if (page == r.page && !menu_host::SetValueCursor(ctx, base, name("SelectValuePracticeMenu", r).c_str(), r.get())) return;
        open = page;
    }
    const int cursor = menu_host::Cursor(ctx, base, ("MenuPracticeMenu" + page).c_str());     // the page's title is entry 0
    for (const MenuRow& r : kMenuRows)
    {
        if (page != r.page) continue;
        const int at = menu_host::ValueCursor(ctx, base, name("SelectValuePracticeMenu", r).c_str());
        if (at >= 0 && at < (r.values.size() ? int(r.values.size()) : 2) && at != r.get()) r.set(at);
        // The pages' own scripts hide the help lines of their own rows only.
        menu_host::TextHide(ctx, base, name("StaticPracticeDesc", r).c_str(), cursor != std::atoi(r.number));
    }
}
}
