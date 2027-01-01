// The combo counter and the connection's bar (fight_overlay.h).
//
// The counter: a hit's event on the fighter who is hit (+1148 0x400000, not blocked), the damage as dealt (+488), and the hits
// of the combo it is in before this tick (+440, 0 when it starts): practice_training.cpp has the fields. The game keeps no total,
// so the sums are the port's. They are on a page in the game's memory that every tick writes: a rewind puts them back with the
// fight and the frames that run again add to the right sums (as added_fighters_gauge.cpp's). The page is made and written
// whatever the switch says, so both players' games do the same. What is shown is taken from live ticks only.
#include "kernel_shared.h"
#include "display_settings.h"
#include "fight_overlay.h"
#include "added_fighters.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>

namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }
bool RollbackResimulating();                    // rollback.cpp

namespace
{
constexpr uint32_t kFighterTable = 0x82E88878, kBattleState = 0x82EAC03C, kInPlay = 10568, kPartner = 172;
constexpr uint32_t kPractice = 21, kDemo = 22, kPage = 4096;
constexpr uint32_t kHit = 0x00400000, kBlock = 0x10000000;
constexpr uint32_t kStays = 100;                                // ticks a combo is shown after its last hit once it is over
enum Word : uint32_t { WHits, WDamage, WSince, Words = 4 };     // by the side that attacks

struct Combo { int hits = 0, damage = 0; bool shown = false, over = false; };
std::mutex g_lock;
Combo g_combos[2];
fight_overlay::Net g_net;
uint32_t g_generation[fight_overlay::kPieces] = {};
std::atomic<ULONGLONG> g_tickAt{ 0 }, g_netAt{ 0 };

uint32_t State()
{
    static const uint32_t at = [] {
        const uint32_t p = xlive::GuestAlloc(2 * kPage);
        return p ? (p + kPage - 1) & ~(kPage - 1) : 0;
    }();
    return at;
}
bool GuestData(uint32_t a) { return a >= 0x10000 && a < 0xFFF00000; }
uint32_t InPlay(uint8_t* base, uint32_t lead)
{
    const uint32_t f = PPC_LOAD_U32(lead + kInPlay);
    return f && (f == lead || f == PPC_LOAD_U32(lead + kPartner)) ? f : lead;
}
}

// The battle tick is done (diag_hooks.cpp), re-run ones too, on the game's main thread.
void ComboCounterTick(uint8_t* base, bool paused)
{
    const uint32_t lead[2] = { PPC_LOAD_U32(kFighterTable), PPC_LOAD_U32(kFighterTable + 4) }, page = State();
    if (!page || !GuestData(lead[0]) || !GuestData(lead[1])) return;
    const uint32_t state = PPC_LOAD_U32(kBattleState);
    Combo now[2];
    for (uint32_t side = 0; side < 2; ++side)
    {
        const uint32_t at = page + 4 * Words * side, other = InPlay(base, lead[1 - side]);
        uint32_t hits = PPC_LOAD_U32(at + 4 * WHits), damage = PPC_LOAD_U32(at + 4 * WDamage), since = PPC_LOAD_U32(at + 4 * WSince);
        const uint32_t events = PPC_LOAD_U32(other + 1148), before = PPC_LOAD_U32(other + 440);
        if (!paused)
        {
            since = (std::min)(since + 1, 10000u);
            const bool held = before && hits == before + 1;         // the last hit again, the game's count has not moved: a K.O. shows it several times
            if ((events & kHit) && !(events & kBlock) && held) since = 0;
            else if ((events & kHit) && !(events & kBlock))
            {
                damage = (before ? damage : 0) + PPC_LOAD_U32(other + 488);
                hits = before + 1;
                since = 0;
                static const bool trace = std::getenv("TTT2_COMBO_TRACE") != nullptr;
                if (trace) std::fprintf(stderr, "[combo] side %u: %u hits, %u damage%s\n", side, hits, damage, RollbackResimulating() ? " (again)" : "");
            }
        }
        PPC_STORE_U32(at + 4 * WHits, hits); PPC_STORE_U32(at + 4 * WDamage, damage); PPC_STORE_U32(at + 4 * WSince, since);
        now[side].hits = int(hits); now[side].damage = int(damage);
        now[side].over = !before && since > 1;
        now[side].shown = hits > 1 && since < kStays && state != kPractice && state != kDemo;
    }
    if (RollbackResimulating()) return;
    const bool wanted = display_settings::GetComboCounter() && !paused;
    std::lock_guard l(g_lock);
    for (int side = 0; side < 2; ++side)
    {
        now[side].shown &= wanted;
        const Combo& was = g_combos[side];
        if (was.hits != now[side].hits || was.damage != now[side].damage || was.over != now[side].over) ++g_generation[side];
        g_combos[side] = now[side];
    }
    g_tickAt = GetTickCount64();
}

namespace fight_overlay
{
using overlay::Canvas;
constexpr float kGridTop = 396;                 // of 720: where the select grid's top row begins
void SetNet(const Net& n)
{
    std::lock_guard l(g_lock);
    if (!(n == g_net)) { g_net = n; ++g_generation[2]; }
    g_netAt = GetTickCount64();
}

overlay::Place PlaceOf(int piece)
{
    if (piece == 2) return { 640, 5, false, true };
    if (piece == 3) return { 0, kGridTop };
    return { 58, 214, piece == 1 };                             // under the portraits and names
}

bool Shown(int piece, uint32_t& generation)
{
    if (piece == 3)                                             // (ULTIMATE ONLINE: the fighters a room's roster leaves out)
    {
        std::vector<std::pair<int, int>> cells;
        bool newRow = false;
        return added_fighters::LeftOut(cells, newRow, generation);
    }
    std::lock_guard l(g_lock);
    generation = g_generation[piece];
    const ULONGLONG now = GetTickCount64();
    if (piece == 2) return display_settings::GetNetOverlay() && now - g_netAt.load() < 700;
    return g_combos[piece].shown && now - g_tickAt.load() < 300;
}

namespace
{
bool PaintNet(int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    Net n;
    { std::lock_guard l(g_lock); n = g_net; }
    const float k = outH / 720.f * 1.3f;
    const auto u = [&](float v) { return int(v * k + .5f); };
    constexpr uint32_t kGood = 0x5CE68A, kFair = 0xFFC83C, kBad = 0xFF6A5E, kLabel = 0x9FB4C8, kValue = 0xFFFFFF;
    const auto rate = [](int v, int fair, int bad) { return v >= bad ? kBad : v >= fair ? kFair : kGood; };
    struct Part { const char* label; std::string value; const char* unit; uint32_t rgb; float room; };     // room: so that the bar keeps its width
    const Part parts[] = {
        { "PING", n.ping < 0 ? "--" : std::to_string(n.ping), "ms", n.ping < 0 ? kValue : rate(n.ping, 70, 130), 22 },
        { "DELAY", n.delay < 0 ? "--" : std::to_string(n.delay), "f", kValue, 9 },
        { "ROLLBACK", std::to_string(n.rollback), "f", rate(n.rollback, 3, 6), 9 },
        { "OPPONENT", n.otherFps < 0 ? "--" : std::to_string(n.otherFps), "fps", n.otherFps < 0 ? kValue : rate(60 - n.otherFps, 3, 8), 16 } };
    constexpr float kSize = 11.5f, kGap = 13;
    height = u(20);
    float total = 34;
    {
        Canvas measure(1, 1);
        if (!measure.Ok()) return false;
        for (const Part& p : parts) total += (measure.Width(u(9.5f), true, p.label) + measure.Width(u(9.5f), false, p.unit)) / k + p.room + 8 + kGap;
    }
    width = u(total);
    Canvas c(width, height);
    if (!c.Ok()) return false;
    c.Round(0, 0, float(width), float(height), height / 2.f, 0x8CC8FF, .35f);                                       // a thin bright edge
    c.Round(k, k, width - k, height - k, height / 2.f - k, 0x070B14, .86f);
    const uint32_t signal = parts[0].rgb;
    const int bars = n.ping < 0 ? 0 : n.ping < 40 ? 4 : n.ping < 70 ? 3 : n.ping < 130 ? 2 : 1;
    for (int i = 0; i < 4; ++i)                                                                                     // the signal's four bars
        c.Box(u(11 + 3.5f * i), u(13.5f - 2.2f * i), u(11 + 3.5f * i) + u(2.4f), u(15), i < bars ? signal : 0x4A5A70, 1);
    float x = 32;
    for (size_t i = 0; i < std::size(parts); ++i)
    {
        const Part& p = parts[i];
        if (i) c.Box(u(x - kGap / 2 - .5f), u(5), u(x - kGap / 2 - .5f) + (std::max)(u(1), 1), u(15), 0xFFFFFF, .18f);
        x += c.Text(u(x), u(4), u(9.5f), true, kLabel, p.label) / k + 4;
        c.Text(u(x + p.room), u(2.5f), u(kSize), true, p.rgb, p.value, 2);
        x += p.room + 3;
        x += c.Text(u(x), u(4), u(9.5f), false, kLabel, p.unit) / k + 1 + kGap;
    }
    pixels = std::move(c.Pixels());
    return true;
}
bool PaintCombo(int side, int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    Combo v;
    { std::lock_guard l(g_lock); v = g_combos[side]; }
    const float k = outH / 720.f;
    const auto u = [&](float x) { return int(x * k + .5f); };
    width = u(170); height = u(62);
    Canvas c(width, height);
    if (!c.Ok()) return false;
    const uint32_t accent = side ? 0x3C8CFF : 0xFF4646, big = v.over ? 0xFFFFFF : 0xFFC83C;     // gold while it goes on
    for (int x = 0; x < width; ++x)                                                              // a plate that fades towards the middle of the screen
    {
        const float a = .72f * (1 - float(x) / width);
        const int at = side ? width - 1 - x : x;
        c.Box(at, 0, at + 1, height, 0x070B14, a);
        c.Box(at, height - u(2), at + 1, height, accent, 1 - float(x) / width);
    }
    c.Box(side ? width - u(3) : 0, 0, side ? width : u(3), height, accent, 1);
    const std::string hits = std::to_string(v.hits), damage = std::to_string(v.damage);
    const auto text = [&](float x, float y, float size, uint32_t rgb, const std::string& s) {      // with a shadow, from the outer edge
        const int px = side ? width - u(x) : u(x), align = side ? 2 : 0;
        c.Text(px + u(1), u(y) + u(1), u(size), true, 0x000000, s, align);
        return c.Text(px, u(y), u(size), true, rgb, s, align) / k;
    };
    if (side)
    {
        const float w = text(12, 13, 15, big, "HITS");
        text(12 + w + 5, -3, 34, big, hits);
        const float d = text(12, 39, 12, 0xB4C4D6, "DAMAGE");
        text(12 + d + 5, 36, 16, 0xFFFFFF, damage);
    }
    else
    {
        const float w = text(12, -3, 34, big, hits);
        text(12 + w + 5, 13, 15, big, "HITS");
        const float d = text(12, 36, 16, 0xFFFFFF, damage);
        text(12 + d + 5, 39, 12, 0xB4C4D6, "DAMAGE");
    }
    pixels = std::move(c.Pixels());
    return true;
}

// The select grid's cells of the fighters that rest in this room, dimmed. A cell of column c and row r (added_fighters.cpp
// kPlaces): 48 wide from 96 + 48 c left of the '?', from 660 + 48 (c - 12) right of it; rows 65 apart from kGridTop, one
// lower when the grid has its fourth row.
bool PaintResting(int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    std::vector<std::pair<int, int>> cells;
    bool newRow = false;
    uint32_t generation = 0;
    if (!added_fighters::LeftOut(cells, newRow, generation)) return false;
    const float k = outH / 720.f;
    width = int(1280 * k + .5f);
    height = int(270 * k + .5f);
    Canvas c(width, height);
    if (!c.Ok()) return false;
    for (const auto& [column, row] : cells)
    {
        const float x = column < 12 ? 96.f + 48 * column : 660.f + 48 * (column - 12), y = 4 + 65.f * (row + (newRow ? 1 : 0));
        c.Round((x + 2) * k, y * k, (x + 46) * k, (y + 66) * k, 5 * k, 0x05070B, .72f);
    }
    pixels = std::move(c.Pixels());
    return true;
}
}

bool Paint(int piece, int outH, std::vector<uint32_t>& pixels, int& width, int& height)
{
    if (piece == 3) return PaintResting(outH, pixels, width, height);
    return piece == 2 ? PaintNet(outH, pixels, width, height) : PaintCombo(piece, outH, pixels, width, height);
}
}
