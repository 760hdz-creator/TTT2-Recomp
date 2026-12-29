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
#include "../../ui/wine.h"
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

// Position reset: BACK and A held together, in either order, once for each time. Both fighters start over where POSITION
// SETTINGS put them. The game has this itself, on the same buttons, but only with BATTLE POSITION on (off at first, and each
// time Practice opens): this is for when it is off. By the game's own start of a Practice round (sub_825DD1A0: this set-up, then the camera's update).
// From the controllers, not the fighter's buttons (+2044): the game empties those while BACK is down. BACK alone does
// nothing in Practice. Before the battle tick, on the game's main thread.
void PracticeTrainingBefore(const PPCContext& ctx, uint8_t* base, bool paused)
{
    static bool held = false;               // pressed under the pause menu: no reset when it closes
    if (paused) { held = true; return; }
    if (!Allowed()) return;
    if (PPC_LOAD_U32(kBattleState) != kPractice || PPC_LOAD_U32(kBattleState + 4) != kPractice) return;
    const bool chord = (HostControllerButtons() & 0x1020) == 0x1020;
    if (chord && !held) g_tracker.Reset();
    if (chord && !held && !PPC_LOAD_U32(kPracticeSettings + 24))
    {
        PPCContext call = ctx;
        call.r3.u64 = 15;
        sub_822CDD98(call, base);
        sub_82542CC0(call, base);
        call.r4.u64 = 0;
        sub_82542338(call, base);
        std::fprintf(stderr, "[practice] position reset\n");
    }
    held = chord;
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
    if (const uint32_t p = button_prompts::Generation(); p != prompts) { prompts = p; ++g_generation[0]; }
    for (int side = 0; side < 2; ++side)
    {
        if (const frame_data::Panel& p = g_tracker.Side(side); !(p == g_panels[side])) { g_panels[side] = p; ++g_generation[side]; }
        g_shown[side] = up && data;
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
std::string ResetPrompt()
{
    using namespace keyboard_keys;
    switch (button_prompts::Current())
    {
    case button_prompts::Style::PlayStation4: return "SHARE + CROSS: RESET POSITION";
    case button_prompts::Style::PlayStation5: return "CREATE + CROSS: RESET POSITION";
    case button_prompts::Style::Keyboard: return KeyName(Key(Back)) + " + " + KeyName(Key(A)) + ": RESET POSITION";
    default: return "BACK + A: RESET POSITION";
    }
}
}

constexpr float kLine = 18, kInputsTop = 186;           // the input history's lines, under the portraits

Place PlaceOf(int piece)
{
    const bool right = piece & 1;
    return piece < 2 ? Place{ 40, 639, right }          // below the game's own COMMAND HISTORY and TOTAL DAMAGE bars
                     : Place{ 6, piece < 4 ? kInputsTop : kInputsTop + kLine, right };
}

bool Shown(int piece, uint32_t& generation)
{
    std::lock_guard l(g_lock);
    generation = g_generation[piece];
    return g_shown[piece] && GetTickCount64() - g_tickAt.load() < 500;        // the ticks stop with the fight
}

namespace
{
// A picture GDI writes text coverage into, coloured piece by piece.
class Canvas
{
public:
    Canvas(int w, int h) : w_(w), h_(h), dc_(CreateCompatibleDC(nullptr)), out_(size_t(w) * h)
    {
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32;
        bmp_ = dc_ ? CreateDIBSection(dc_, &bi, DIB_RGB_COLORS, &bits_, nullptr, 0) : nullptr;
        if (!bmp_) return;
        old_ = SelectObject(dc_, bmp_);
        SetBkMode(dc_, TRANSPARENT);
        SetTextColor(dc_, RGB(255, 255, 255));
    }
    ~Canvas()
    {
        if (font_) { SelectObject(dc_, oldFont_); DeleteObject(font_); }
        if (bmp_) { SelectObject(dc_, old_); DeleteObject(bmp_); }
        if (dc_) DeleteDC(dc_);
    }
    bool Ok() const { return bmp_ != nullptr; }
    void Box(int x0, int y0, int x1, int y1, uint32_t rgb, float a)
    {
        for (int y = (std::max)(y0, 0); y < (std::min)(y1, h_); ++y)
            for (int x = (std::max)(x0, 0); x < (std::min)(x1, w_); ++x) Blend(x, y, rgb, a);
    }
    // Text on a line `y`, from x to the right (align 0), centred on x (1) or ending at x (2); its width.
    int Text(int x, int y, int size, bool heavy, uint32_t rgb, const std::string& text, int align = 0)
    {
        if (!font_ || size != size_ || heavy != heavy_)
        {
            HFONT font = CreateFontW(-size, 0, 0, 0, heavy ? FW_BOLD : FW_SEMIBOLD, heavy, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                     CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, ui::TextFont());
            HGDIOBJ was = SelectObject(dc_, font);
            if (font_) DeleteObject(font_); else oldFont_ = was;
            font_ = font; size_ = size; heavy_ = heavy;
        }
        SIZE s{};
        GetTextExtentPoint32A(dc_, text.c_str(), int(text.size()), &s);
        x -= align == 1 ? s.cx / 2 : align == 2 ? s.cx : 0;
        const int top = std::clamp(y, 0, h_), bottom = std::clamp(y + int(s.cy), top, h_);
        std::memset(static_cast<uint8_t*>(bits_) + size_t(top) * w_ * 4, 0, size_t(bottom - top) * w_ * 4);
        TextOutA(dc_, x, y, text.c_str(), int(text.size()));
        GdiFlush();
        const auto* c = static_cast<const uint8_t*>(bits_);
        for (int yy = top; yy < bottom; ++yy)
            for (int xx = (std::max)(x - 4, 0); xx < (std::min)(x + int(s.cx) + 8, w_); ++xx)
                if (const uint8_t v = c[(size_t(yy) * w_ + xx) * 4 + 1]) Blend(xx, yy, rgb, v / 255.f);
        return s.cx;
    }
    void Dot(float cx, float cy, float r, uint32_t rgb, float a)
    {
        Fill(cx, cy, r + 1, rgb, a, [&](float x, float y) { return r - std::hypot(x, y); });
    }
    // An arrow `r` long each way from its centre, pointing to (dx, dy).
    void Arrow(float cx, float cy, float r, float dx, float dy, uint32_t rgb)
    {
        const float n = std::hypot(dx, dy);
        dx /= n; dy /= n;
        Fill(cx, cy, r + 1, rgb, 1, [&](float x, float y) {
            const float along = x * dx + y * dy, across = std::fabs(y * dx - x * dy);
            const float head = (std::min)(along, (r - along - across) * .7071f), shaft = (std::min)({ along + r, .5f - along, r * .3f - across });
            return (std::max)(head, shaft);
        });
    }
    std::vector<uint32_t>& Pixels() { return out_; }

private:
    // `inside`: how far a point (from the centre) lies inside the shape, in pixels.
    template <class F> void Fill(float cx, float cy, float reach, uint32_t rgb, float a, F inside)
    {
        for (int y = (std::max)(int(cy - reach), 0); y < (std::min)(int(cy + reach) + 1, h_); ++y)
            for (int x = (std::max)(int(cx - reach), 0); x < (std::min)(int(cx + reach) + 1, w_); ++x)
                if (const float v = std::clamp(inside(x + .5f - cx, y + .5f - cy) + .5f, 0.f, 1.f); v > 0) Blend(x, y, rgb, a * v);
    }
    void Blend(int x, int y, uint32_t rgb, float a)                    // over, premultiplied BGRA
    {
        uint32_t& p = out_[size_t(y) * w_ + x];
        uint32_t r = 0;
        for (int i = 0; i < 4; ++i)
        {
            const float src = i == 3 ? 255.f : float(rgb >> (i * 8) & 0xFF), dst = float(p >> (i * 8) & 0xFF);
            r |= uint32_t(std::clamp(src * a + dst * (1 - a), 0.f, 255.f) + .5f) << (i * 8);
        }
        p = r;
    }
    int w_, h_;
    HDC dc_;
    HBITMAP bmp_ = nullptr;
    HGDIOBJ old_ = nullptr;
    void* bits_ = nullptr;
    HFONT font_ = nullptr;
    HGDIOBJ oldFont_ = nullptr;
    int size_ = 0;
    bool heavy_ = false;
    std::vector<uint32_t> out_;
};
}

namespace
{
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

bool Paint(int piece, int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    const int side = piece & 1;
    if (piece >= 4) return PaintInputs(side, 1, input_history::kRows, outH, pixels, width, height);
    if (piece >= 2) return PaintInputs(side, 0, 1, outH, pixels, width, height);
    frame_data::Panel p;
    { std::lock_guard l(g_lock); p = g_panels[side]; }
    const auto u = [&](float v) { return int(v * outH / 720.f + .5f); };
    width = u(480); height = u(74);
    Canvas c(width, height);
    if (!c.Ok()) return false;
    constexpr uint32_t kLabel = 0x9FB4C8, kValue = 0xFFFFFF, kAhead = 0x52E07A, kBehind = 0xFF5A52, kGold = 0xFFC83C;
    const uint32_t accent = side ? 0x3C8CFF : 0xFF4646;                 // the sides' own colours in this game's HUD
    c.Box(0, 0, width, height, 0x070B14, .80f);
    c.Box(0, 0, width, u(19), accent, .30f);
    c.Box(side ? width - u(4) : 0, 0, side ? width : u(4), height, accent, 1);
    using frame_data::Contact;
    using frame_data::Level;

    // the head line: whose, and how the last attack met
    c.Text(u(12), u(2), u(12), true, kValue, side ? "PLAYER 2" : "PLAYER 1");
    int right = width - u(12);
    if (!side) c.Text(u(98), u(4), u(10), false, kLabel, ResetPrompt());        // the panel covers the game's own hint
    const auto badge = [&](const char* text, uint32_t rgb) { right -= c.Text(right, u(2), u(12), true, rgb, text, 2) + u(12); };
    if (p.contact == Contact::Counter) badge("COUNTER HIT", kGold);
    if (p.punish) badge("PUNISH", kGold);
    if (p.hits > 1) badge((std::to_string(p.hits) + " HITS").c_str(), kValue);
    else if (p.contact == Contact::Hit && !p.punish) badge("HIT", kValue);
    if (p.contact == Contact::Block) badge("BLOCKED", kLabel);

    const auto cell = [&](float at, const char* label, const std::string& value) {
        c.Text(u(at), u(26), u(10), false, kLabel, label);
        c.Text(u(at), u(39), u(18), true, kValue, value);
    };
    static const char* const kLevels[] = { "-", "HIGH", "MID", "LOW", "S.LOW", "OTHER" };
    const bool any = p.startup > 0;
    cell(12, "STARTUP", any ? "i" + std::to_string(p.startup) : "-");
    cell(80, "ACTIVE", !any ? "-" : p.activeEnd > p.startup ? std::to_string(p.startup) + "-" + std::to_string(p.activeEnd) : std::to_string(p.startup));
    cell(152, "LEVEL", kLevels[int(p.level)]);
    cell(224, "DAMAGE", p.hitDamage ? std::to_string(p.hitDamage) + (p.hits > 1 ? " / " + std::to_string(p.comboDamage) : "") : "-");
    char metres[16];
    std::snprintf(metres, sizeof(metres), "%.1f m", p.metres);
    cell(314, "DISTANCE", metres);

    const int mid = u(424);
    const uint32_t rgb = !p.hasAdvantage || !p.advantage ? kValue : p.advantage > 0 ? kAhead : kBehind;
    c.Text(mid, u(17), u(34), true, rgb, !p.hasAdvantage ? "-" : (p.advantage > 0 ? "+" : "") + std::to_string(p.advantage), 1);
    c.Text(mid, u(57), u(11), true, p.knockdown ? kGold : kLabel, p.knockdown ? "KNOCKDOWN" : "ADVANTAGE", 1);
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
