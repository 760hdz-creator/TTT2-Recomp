// Practice's frame data panels (offline Practice only): startup, active frames, hit level, damage, frame advantage, counter
// hits, punishes and distance, from the fighters' own state after each battle tick (frame_data.h). Nothing is written to the
// game. On / off: the pause menu's ADVANCED SETTINGS -> HUD Information -> FRAME DATA, [Game] FrameData in settings.ini.
//
// MEASURED 2026-12-29 on the 360 game (recordings below). A fighter: +0 / +8 position x, z; +152 the opponent in play; +212
// the move's frame; +280 its record; +444 / +448 the attack's damage and hit level; +440 the hits of the combo it is in, 0 after it;
// +488 the last hit's damage as dealt (one hit); +522 (16 bits)
// the last frame before it can act; +872 posture; +1148 the tick's events (0x400000 hit, 0x10000000 blocked, 0x40000 a counter
// hit); +10568, on a side's first fighter, the side's fighter in play (changes in the middle of a tag). A move record: +0x64
// and +0x68 its first and last active frame. Battle state 21 is Practice, 22 the command list's demo.
//
// The recorder the numbers are checked with:
//   TTT2_FIGHT_REC=<file>   every battle tick: "FREC", tick, battle state, paused, then for each side the fighter in play: its
//                           address, its move record's address, kFighterBytes of the fighter and kMoveBytes of the record.
//                           Numbers little-endian, the copied memory as the game has it (big-endian). port/tools/fight_rec.py
// Never while an online session exists.
#include "kernel_shared.h"
#include "button_prompts.h"
#include "coop_play.h"
#include "display_settings.h"
#include "frame_data.h"
#include "keyboard_keys.h"
#include "menu_host.h"
#include "practice_training.h"
#include "../../ui/wine.h"
#include <windows.h>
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

bool GuestData(uint32_t a) { return a >= 0x10000 && a < 0xFFF00000; }

constexpr int kFrameDataRow = 9;        // the page's title is entry 0
constexpr const char* kFrameDataValue = "SelectValuePracticeMenu01-09-04-09";

frame_data::Tracker g_tracker;          // the game's main thread
uint32_t g_ticks = 0;                   // since the fight began
constexpr uint32_t kFadeIn = 45;        // the picture comes up from black
ULONGLONG g_lastFight = 0;              // the last battle tick of Practice, paused or not
std::atomic<ULONGLONG> g_tickAt{ 0 };
std::mutex g_lock;                      // what the presenter reads
frame_data::Panel g_panels[2];
uint32_t g_generation = 0;
bool g_shown = false;

void Hide() { std::lock_guard l(g_lock); g_shown = false; }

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
    if (XSessionAnyActive() || coop::Current() == coop::State::Host) return;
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

// The battle tick is done (diag_hooks.cpp), on the game's main thread.
void PracticeTrainingTick(uint8_t* base, bool paused)
{
    if (XSessionAnyActive() || coop::Current() == coop::State::Host) { Hide(); return; }
    Record(base, paused);
    const uint32_t lead[2] = { PPC_LOAD_U32(kFighterTable), PPC_LOAD_U32(kFighterTable + 4) };
    if (PPC_LOAD_U32(kBattleState) != kPractice || !GuestData(lead[0]) || !GuestData(lead[1])) { g_tracker.Reset(); g_ticks = 0; Hide(); return; }
    if (paused || !display_settings::GetFrameData()) { g_lastFight = GetTickCount64(); Hide(); return; }
    const frame_data::Fighter now[2] = { Read(base, InPlay(base, lead[0])), Read(base, InPlay(base, lead[1])) };
    const ULONGLONG ms = GetTickCount64();
    if (ms - g_lastFight > 2000) { g_tracker.Reset(); g_ticks = 0; }     // back from somewhere else
    g_lastFight = g_tickAt = ms;
    g_tracker.Tick(now);
    if (++g_ticks < kFadeIn) { Hide(); return; }
    std::lock_guard l(g_lock);
    static uint32_t prompts = 0;                        // the buttons' names changed
    if (const uint32_t now = button_prompts::Generation(); now != prompts) { prompts = now; ++g_generation; }
    for (int side = 0; side < 2; ++side)
        if (const frame_data::Panel& p = g_tracker.Side(side); !g_shown || !(p == g_panels[side])) { g_panels[side] = p; ++g_generation; }
    g_shown = true;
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

bool Shown(uint32_t& generation)
{
    std::lock_guard l(g_lock);
    generation = g_generation;
    return g_shown && GetTickCount64() - g_tickAt.load() < 500;        // the ticks stop with the fight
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
        HFONT font = CreateFontW(-size, 0, 0, 0, heavy ? FW_BOLD : FW_SEMIBOLD, heavy, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                 CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, ui::TextFont());
        HGDIOBJ was = SelectObject(dc_, font);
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
        SelectObject(dc_, was);
        DeleteObject(font);
        return s.cx;
    }
    std::vector<uint32_t>& Pixels() { return out_; }

private:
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
    std::vector<uint32_t> out_;
};
}

bool Paint(int side, int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    frame_data::Panel p;
    { std::lock_guard l(g_lock); p = g_panels[side]; }
    const auto u = [&](float v) { return int(v * outH / 720.f + .5f); };
    width = u(480); height = u(74);          // below the game's own COMMAND HISTORY and TOTAL DAMAGE bars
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

// The row's value list (0 ON, 1 OFF) takes the setting as the page opens and gives it back while it is up.
void MenuFrame(PPCContext& ctx, uint8_t* base)
{
    static bool open = false;
    if (PPC_LOAD_U32(kBattleState) != kPractice || menu_host::CurrentFrame(ctx, base) != "FramePracticeMenu01-09-04") { open = false; return; }
    if (!open)
    {
        if (!menu_host::SetValueCursor(ctx, base, kFrameDataValue, display_settings::GetFrameData() ? 0 : 1)) return;
        open = true;
    }
    const int at = menu_host::ValueCursor(ctx, base, kFrameDataValue);
    if (at == 0 || at == 1) display_settings::SetFrameData(at == 0);
    // The page's own scripts hide the help lines of its first eight rows only.
    menu_host::TextHide(ctx, base, "StaticPracticeDesc01-09-04-09", menu_host::Cursor(ctx, base, "MenuPracticeMenu01-09-04") != kFrameDataRow);
}
}
