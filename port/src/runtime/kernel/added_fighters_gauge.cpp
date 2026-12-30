// The gauge of the added Tekken 7 fighters who have one (Akuma's two stocks, Geese's three and his MAX mode).
//
// A fighter's `gauge` line in added-fighters.txt: the most it holds, a stock, then what damage gives in percent (a blocked
// attack's to the one who blocks and to the attacker, a hit's to the one hit and to the attacker), the item sound of a full one.
// The moves ask and pay with numbers of the converter's that the game passes over: requirements 190 (at least), 191 (below), 192
// (MAX runs), properties 0x8220 (add), 0x8222 (this move's hits give nothing), 0x8223 (the fighter lights up), 0x8224 (MAX for so
// many frames), 0x8225 (the opponent stands still for so many: a super's start). A match starts with an empty one, a round does
// not.
//
// What is remembered between frames is on a page in the game's memory that every update writes: a rewind puts it back. The
// picture of it is drawn over the game's when a frame is shown (fighter_gauge::Draw), from <game files>/fighters/<code>/gauge.ini
// (Tekken 7's own animations as placed pictures on its 1920 x 1080 screen) and gauge.rgba.
//
// The game functions used: sub_822D3580 (0: held) an update of the fighters, sub_82318FC0 (fighter, opponent, ..) one fighter's
// move, animation and inputs, sub_822E2B40 (fighter) its own colours.
#include "added_fighters_gauge.h"
#include "added_fighters_space.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <d3dcompiler.h>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>
#include <wrl/client.h>

namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }
const char* GameFilesRoot();         // kernel_io.cpp

extern "C" PPC_FUNC(__imp__sub_822D3580);
extern "C" PPC_FUNC(__imp__sub_82318FC0);
extern "C" PPC_FUNC(__imp__sub_822EB118);
extern "C" PPC_FUNC(__imp__sub_822E2B40);

namespace {
using added_fighters::GaugeRule;
constexpr uint32_t kFighterTable = 0x82E88878, kPlayers = 4, kInPlay = 10568;
constexpr uint32_t kId = 84, kHealth = 96, kEvents = 1148, kHitDamage = 1176, kMove = 280, kRound = 2060, kColour = 7824;
constexpr uint32_t kBlocked = 0x10000000;
constexpr uint32_t kAtLeast = 190, kBelow = 191, kMaxOn = 192;
constexpr uint32_t kAdd = 0x8220, kNoGain = 0x8222, kFlash = 0x8223, kMaxAdd = 0x8224, kStop = 0x8225;
constexpr uint32_t kSoundProperty = 0x82F9, kItemSound = 12u << 24 | 1u << 12;
constexpr int32_t kMaxFrames = 720;
constexpr uint32_t kFlashFrames = 18, kFlashHold = 4;
constexpr float kPulse = 60;
constexpr float kYellow[3] = { 2.4f, 2.0f, .35f }, kBlue[3] = { .75f, 1.15f, 1.85f };
constexpr uint32_t kSituationsThatKeep[] = { 4, 5, 6, 7, 8, 9, 10, 16, 18, 26 };           // between a match's rounds

// The page: these words for each of the four fighters, then the ones of a super's stop.
enum Word : uint32_t { WValue, WHealth, WKnown, WNoGain, WFlash, WMax, WHeard, Words = 16 };
enum StopWord : uint32_t { SFighter, SFrames, SPlace, SHealth = SPlace + 3, SCall = SHealth + 2, SWords = SCall + 2 };
constexpr uint32_t kPage = 4096;

uint32_t State()
{
    static const uint32_t at = [] {
        const uint32_t p = xlive::GuestAlloc(2 * kPage);
        return p ? (p + kPage - 1) & ~(kPage - 1) : 0;
    }();
    return at;
}
uint32_t At(uint32_t i, uint32_t w) { return State() + 4 * (Words * i + w); }
uint32_t StopAt(uint32_t w) { return State() + 4 * (Words * kPlayers + w); }
bool Trace() { static const bool on = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr; return on; }

int IndexOf(uint8_t* base, uint32_t player)
{
    for (uint32_t i = 0; player && i < kPlayers; ++i)
        if (GRead32(base, kFighterTable + 4 * i) == player) return int(i);
    return -1;
}
const GaugeRule* RuleOf(uint8_t* base, uint32_t player) { return player ? added_fighters::GaugeOf(GRead32(base, player + kId)) : nullptr; }
int32_t Health(uint8_t* base, uint32_t player) { return int16_t(GRead32(base, player + kHealth) >> 16); }
int32_t StartValue()
{
    static const int32_t v = [] { const char* s = std::getenv("TTT2_GAUGE_START"); return s ? std::atoi(s) : 0; }();   // tests
    return v;
}
void Give(uint8_t* base, uint32_t i, int32_t much, const GaugeRule& rule)
{
    GWrite32(base, At(i, WValue), uint32_t(std::clamp(int32_t(GRead32(base, At(i, WValue))) + much, 0, rule.most)));
}

struct Shown { bool on = false; std::string code; int32_t value = 0, max = 0; };
std::mutex g_lock;
Shown g_shown[2];                                         // by side, what the last update left

void Frame(const PPCContext& ctx, uint8_t* base)
{
    uint32_t fighter[2];
    for (uint32_t side = 0; side < 2; ++side)
    {
        const uint32_t first = GRead32(base, kFighterTable + 4 * side);
        fighter[side] = first ? GRead32(base, first + kInPlay) : 0;
    }
    const int index[2] = { IndexOf(base, fighter[0]), IndexOf(base, fighter[1]) };
    if (index[0] < 0 || index[1] < 0) return;
    const GaugeRule* rule[2] = { RuleOf(base, fighter[0]), RuleOf(base, fighter[1]) };

    // A super's stop: over early when somebody is hit or another fighter is in play.
    if (const uint32_t frames = GRead32(base, StopAt(SFrames)))
    {
        const uint32_t held = GRead32(base, StopAt(SFighter));
        bool over = frames <= 1 || (held != fighter[0] && held != fighter[1]);
        for (uint32_t s = 0; s < 2; ++s) over |= Health(base, fighter[s]) < int32_t(GRead32(base, StopAt(SHealth + s)));
        GWrite32(base, StopAt(SFrames), over ? 0 : frames - 1);
        if (!over) for (uint32_t c = 0; c < 3; ++c) GWrite32(base, held + 4 * c, GRead32(base, StopAt(SPlace + c)));
    }

    int32_t gains[2] = {};
    for (uint32_t s = 0; s < 2; ++s)
    {
        const uint32_t i = uint32_t(index[s]), j = uint32_t(index[1 - s]);
        const int32_t health = Health(base, fighter[s]);
        const int32_t lost = GRead32(base, At(i, WKnown)) ? int32_t(GRead32(base, At(i, WHealth))) - health : 0;
        GWrite32(base, At(i, WHealth), uint32_t(health));
        GWrite32(base, At(i, WKnown), 1);
        const bool blocked = GRead32(base, fighter[s] + kEvents) & kBlocked;
        const int32_t damage = blocked ? int32_t(GRead32(base, fighter[s] + kHitDamage)) : lost;
        if (damage <= 0 || damage > 1000) continue;
        if (rule[s] && !GRead32(base, At(i, WMax))) gains[s] += damage * rule[s]->gain[blocked ? 0 : 2] / 100;
        const uint32_t none = GRead32(base, At(j, WNoGain));
        if (rule[1 - s] && !GRead32(base, At(j, WMax)) && (!none || none != GRead32(base, fighter[1 - s] + kMove)))
            gains[1 - s] += damage * rule[1 - s]->gain[blocked ? 1 : 3] / 100;
        if (Trace() && (rule[0] || rule[1]))
            std::fprintf(stderr, "[fighters] gauge: side %u %s %d: %d %d\n", s, blocked ? "blocked" : "lost", damage, gains[0], gains[1]);
    }
    for (uint32_t s = 0; s < 2; ++s)
    {
        if (!rule[s]) continue;
        const uint32_t i = uint32_t(index[s]);
        Give(base, i, gains[s], *rule[s]);
        const uint32_t value = GRead32(base, At(i, WValue)), heard = GRead32(base, At(i, WHeard)), most = uint32_t(rule[s]->most);
        if (rule[s]->sound >= 0 && heard && heard - 1 < most && value >= most)
        {
            GWrite32(base, StopAt(SCall), kSoundProperty);
            GWrite32(base, StopAt(SCall) + 4, kItemSound | uint32_t(rule[s]->sound));
            PPCContext c = ctx;
            c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
            c.r3.u64 = fighter[s];
            c.r4.u64 = StopAt(SCall);
            c.r5.u64 = 0;
            __imp__sub_822EB118(c, base);
        }
        GWrite32(base, At(i, WHeard), value + 1);
    }
    for (uint32_t i = 0; i < kPlayers; ++i)
    {
        const uint32_t player = GRead32(base, kFighterTable + 4 * i);
        if (!RuleOf(base, player)) continue;
        const uint32_t max = GRead32(base, At(i, WMax)), flash = GRead32(base, At(i, WFlash));
        if (max) GWrite32(base, At(i, WMax), max - 1);
        if (flash) GWrite32(base, At(i, WFlash), flash - 1);
    }

    // Shown with the game's own bars: not in the intros, not while a fighter is down.
    const bool fight = (GRead32(base, fighter[0] + kRound) || GRead32(base, fighter[1] + kRound)) && Health(base, fighter[0]) > 0 && Health(base, fighter[1]) > 0;
    std::lock_guard l(g_lock);
    for (uint32_t s = 0; s < 2; ++s)
    {
        Shown& w = g_shown[s];
        w.on = fight && rule[s];
        if (!w.on) continue;
        w.code = added_fighters::CodeOf(GRead32(base, fighter[s] + kId));
        w.value = int32_t(GRead32(base, At(uint32_t(index[s]), WValue)));
        w.max = int32_t(GRead32(base, At(uint32_t(index[s]), WMax)));
    }
}
std::atomic<int64_t> g_updated{ 0 };                      // when the last update was: the picture goes when the fight does
int64_t Now() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
}

// A move property of a fighter with a gauge (sub_822EB118, added_fighters_scenes.cpp); each comes twice, pass 1 and pass 0.
void added_fighters::GaugeProperty(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass)
{
    if (pass || id < kAdd || id > kStop || !State()) return;
    const GaugeRule* rule = RuleOf(base, player);
    const int i = rule ? IndexOf(base, player) : -1;
    if (i < 0) return;
    if (Trace()) std::fprintf(stderr, "[fighters] gauge %08X: %04X %d, holds %d\n", player, id, int32_t(value), int32_t(GRead32(base, At(uint32_t(i), WValue))));
    if (id == kAdd) Give(base, uint32_t(i), int32_t(value), *rule);
    else if (id == kNoGain) GWrite32(base, At(uint32_t(i), WNoGain), value ? GRead32(base, player + kMove) : 0);
    else if (id == kFlash) GWrite32(base, At(uint32_t(i), WFlash), kFlashFrames);
    else if (id == kMaxAdd) GWrite32(base, At(uint32_t(i), WMax), uint32_t(std::clamp(int32_t(GRead32(base, At(uint32_t(i), WMax))) + int32_t(value), 0, kMaxFrames)));
    else if (id == kStop)
        for (uint32_t s = 0; s < 2; ++s)
        {
            const uint32_t first = GRead32(base, kFighterTable + 4 * s), other = GRead32(base, kFighterTable + 4 * (1 - s));
            if (!first || !other || GRead32(base, first + kInPlay) != player) continue;
            const uint32_t held = GRead32(base, other + kInPlay);
            if (IndexOf(base, held) < 0) return;
            GWrite32(base, StopAt(SFighter), held);
            GWrite32(base, StopAt(SFrames), value & 0xFFFF);
            for (uint32_t c = 0; c < 3; ++c) GWrite32(base, StopAt(SPlace + c), GRead32(base, held + 4 * c));
            GWrite32(base, StopAt(SHealth + s), uint32_t(Health(base, player)));
            GWrite32(base, StopAt(SHealth + 1 - s), uint32_t(Health(base, held)));
        }
}

// A requirement of a move (sub_8230DAB8, added_fighters_scenes.cpp): true if it is the gauge's.
bool added_fighters::GaugeTest(uint8_t* base, uint32_t player, uint32_t kind, uint32_t value, bool& holds)
{
    if (kind < kAtLeast || kind > kMaxOn || !State()) return false;
    const int i = RuleOf(base, player) ? IndexOf(base, player) : -1;
    if (i < 0) return false;
    const int32_t has = int32_t(GRead32(base, At(uint32_t(i), WValue)));
    holds = kind == kMaxOn ? GRead32(base, At(uint32_t(i), WMax)) != 0 : kind == kAtLeast ? has >= int32_t(value) : has < int32_t(value);
    return true;
}

// A round, a match, a replay is set up (sub_822CDD98, added_fighters_weapons.cpp).
void added_fighters::GaugeSituation(uint8_t* base, uint32_t which)
{
    if (!AnyGauges() || !State()) return;
    const bool keep = std::find(std::begin(kSituationsThatKeep), std::end(kSituationsThatKeep), which) != std::end(kSituationsThatKeep);
    for (uint32_t i = 0; i < kPlayers; ++i)
    {
        const uint32_t player = GRead32(base, kFighterTable + 4 * i);
        for (const uint32_t w : { WKnown, WNoGain, WFlash, WMax }) GWrite32(base, At(i, w), 0);
        if (keep) continue;
        const GaugeRule* rule = RuleOf(base, player);
        GWrite32(base, At(i, WValue), rule ? uint32_t(std::clamp(StartValue(), 0, rule->most)) : 0);
        GWrite32(base, At(i, WHeard), 0);
    }
    GWrite32(base, StopAt(SFrames), 0);
}

PPC_FUNC(sub_822D3580)                                    // an update of the four fighters: (0: held)
{
    const PPCContext caller = ctx;
    __imp__sub_822D3580(ctx, base);
    if (!caller.r3.u32 || !added_fighters::Active()) return;
    added_fighters::WarpFrame(base);
    added_fighters::HoldFrame(base);
    added_fighters::DamageFrame(base);
    if (!added_fighters::AnyGauges() || !State()) return;
    Frame(caller, base);
    g_updated = Now();
}

// One fighter's own colours for this frame: (fighter). The light on it comes on top.
PPC_FUNC(sub_822E2B40)
{
    const uint32_t player = ctx.r3.u32;
    __imp__sub_822E2B40(ctx, base);
    if (added_fighters::Active()) added_fighters::WarpColour(base, player);
    if (!added_fighters::Active() || !added_fighters::AnyGauges() || !State() || !RuleOf(base, player)) return;
    const int i = IndexOf(base, player);
    if (i < 0) return;
    const float flash = float(GRead32(base, At(uint32_t(i), WFlash))), max = float(GRead32(base, At(uint32_t(i), WMax)));
    if (flash <= 0 && max <= 0) return;
    const float (&tint)[3] = flash > 0 ? kYellow : kBlue;
    const float share = flash > 0 ? (std::min)(1.f, flash / float(kFlashFrames - kFlashHold))
                                  : (.75f + .25f * std::cos(6.2831853f * max / kPulse)) * (std::min)(1.f, max / 12);
    for (uint32_t c = 0; c < 3; ++c)
        added_fighters::PutF(base, player + kColour + 4 * c, added_fighters::GetF(base, player + kColour + 4 * c) * (1 + (tint[c] - 1) * share));
}

PPC_FUNC(sub_82318FC0)                                    // one fighter's move, animation, inputs: (fighter, opponent, ..)
{
    if (added_fighters::Active() && added_fighters::AnyGauges() && State() && GRead32(base, StopAt(SFrames)) && GRead32(base, StopAt(SFighter)) == ctx.r3.u32) return;
    __imp__sub_82318FC0(ctx, base);
}

// ---- the picture ----
namespace fighter_gauge {
namespace {
using Microsoft::WRL::ComPtr;
constexpr float kScreen = 1280.f / 1920;                  // the pictures are placed on 1920 x 1080
constexpr float kHud = .86f, kBarLeft = 83.6f, kBarRight = 1190.6f, kTexts = 622.6f, kAbove = 8;      // the game's bars and lowest texts, at full size
constexpr int kMostSlots = 4;

struct Picture { float x0, y0, x1, y1, u0, v0, u1, v1; uint32_t times = 0xFFFFFFFF, plus = 0; };      // RGBA; plus: alpha 0xFF adds light
struct Clip { std::vector<std::vector<Picture>> frames; std::map<std::string, std::pair<int, int>> labels; };
struct Bar { bool there = false; Picture picture{}; float mask[4] = {}, slide = 1; };
struct Side { std::map<std::string, Clip> clips; Bar bars[kMostSlots]; float left = 0, right = 0, bottom = 0; };
struct Hud
{
    bool ok = false, power = false;
    Side sides[2];
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> pixels;
    ComPtr<ID3D11ShaderResourceView> srv;
};

// A clip on its way: from `frame` to `last`, then `again` to `againLast` over and over (-1: the last one stays).
struct Play
{
    int frame = 0, last = 0, again = -1, againLast = -1;
    bool hidden = true;
    void Still(int at) { frame = last = at; again = -1; hidden = false; }
    void Step()
    {
        if (hidden) return;
        if (frame < last) ++frame;
        else if (again >= 0) { frame = again; last = againLast; }
    }
};
struct State { std::string code; int shown = -1, full = 0; bool max = false; std::map<std::string, Play> plays; };

struct Vertex { float x, y, u, v; float times[4], plus[4]; };
const char kShader[] = R"(
Texture2D t : register(t0); SamplerState s : register(s0);
struct V { float4 pos : SV_Position; float2 uv : T; float4 times : A; float4 plus : B; };
V vs(float2 pos : P, float2 uv : T, float4 times : A, float4 plus : B) {
    V o; o.pos = float4(pos.x / 640 - 1, 1 - pos.y / 360, 0, 1); o.uv = uv; o.times = times; o.plus = plus; return o; }
float4 ps(V i) : SV_Target {
    float4 c = t.Sample(s, i.uv) * i.times;
    c.rgb = saturate(c.rgb + i.plus.rgb) * c.a;
    return float4(c.rgb, i.plus.a > .5 ? 0 : c.a); })";   // no alpha: the light is added
struct Gpu
{
    bool tried = false, ok = false;
    ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11InputLayout> layout; ComPtr<ID3D11Buffer> vb;
    ComPtr<ID3D11BlendState> blend; ComPtr<ID3D11SamplerState> sampler; ComPtr<ID3D11RasterizerState> raster;
} g;
constexpr UINT kMostVertices = 6 * 512;

bool Read(std::istringstream& s, Picture& p)
{
    std::string times, plus;
    if (!(s >> p.x0 >> p.y0 >> p.x1 >> p.y1 >> p.u0 >> p.v0 >> p.u1 >> p.v1)) return false;
    if (s >> times >> plus) { p.times = uint32_t(std::strtoul(times.c_str(), nullptr, 16)); p.plus = uint32_t(std::strtoul(plus.c_str(), nullptr, 16)); }
    return true;
}

// Where a picture is seen: the box of its texels that cover at least half (soft light's edges left out).
bool Box(const Hud& hud, const Picture& p, float (&box)[4])
{
    const auto texel = [](float a, uint32_t size) { return uint32_t(std::clamp(a, 0.f, float(size))); };
    const uint32_t u0 = texel((std::min)(p.u0, p.u1), hud.w), u1 = texel((std::max)(p.u0, p.u1), hud.w);
    const uint32_t v0 = texel((std::min)(p.v0, p.v1), hud.h), v1 = texel((std::max)(p.v0, p.v1), hud.h);
    uint32_t a[4] = { ~0u, ~0u, 0, 0 };
    for (uint32_t v = v0; v < v1; ++v)
        for (uint32_t u = u0; u < u1; ++u)
        {
            const uint8_t* t = &hud.pixels[4 * (size_t(v) * hud.w + u)];
            uint32_t cover = t[3] * (p.times & 0xFF) / 255;
            if ((p.plus & 0xFF) == 0xFF) cover = cover * (std::max)({ t[0], t[1], t[2] }) / 255;
            if (cover < 128) continue;
            a[0] = (std::min)(a[0], u); a[1] = (std::min)(a[1], v); a[2] = (std::max)(a[2], u + 1); a[3] = (std::max)(a[3], v + 1);
        }
    if (a[0] == ~0u) return false;
    const auto x = [&](uint32_t u) { return p.x0 + (float(u) - p.u0) / (p.u1 - p.u0) * (p.x1 - p.x0); };
    const auto y = [&](uint32_t v) { return p.y0 + (float(v) - p.v0) / (p.v1 - p.v0) * (p.y1 - p.y0); };
    box[0] = (std::min)(x(a[0]), x(a[2])); box[2] = (std::max)(x(a[0]), x(a[2]));
    box[1] = (std::min)(y(a[1]), y(a[3])); box[3] = (std::max)(y(a[1]), y(a[3]));
    return true;
}

void Load(Hud& hud, const std::string& code)
{
    const std::string folder = std::string(GameFilesRoot()) + "/fighters/" + code + "/gauge";
    std::ifstream ini(folder + ".ini"), picture(folder + ".rgba", std::ios::binary);
    uint32_t size[2] = {};
    if (!ini || !picture.read(reinterpret_cast<char*>(size), sizeof size) || !size[0] || !size[1] || size[0] > 8192 || size[1] > 8192) return;
    hud.w = size[0]; hud.h = size[1];
    hud.pixels.resize(size_t(hud.w) * hud.h * 4);
    if (!picture.read(reinterpret_cast<char*>(hud.pixels.data()), std::streamsize(hud.pixels.size()))) return;
    std::vector<Picture>* frame = nullptr;
    for (std::string line; std::getline(ini, line);)
    {
        std::istringstream s(line.substr(0, line.find('#')));
        std::string kind, name, clip, label;
        if (!(s >> kind)) continue;
        if (kind == "style") { s >> name; hud.power = name == "power"; continue; }
        if (kind == "q") { Picture p{}; if (frame && Read(s, p)) frame->push_back(p); continue; }
        if (!(s >> name)) continue;
        Side& side = hud.sides[name == "R"];
        size_t n = 0;
        if (kind == "bar" && s >> n && n < kMostSlots) { if (!side.bars[n].there) side.bars[n].there = Read(s, side.bars[n].picture); }
        else if (kind == "mask" && s >> n && n < kMostSlots) { Bar& b = side.bars[n]; s >> b.mask[0] >> b.mask[1] >> b.mask[2] >> b.mask[3] >> b.slide; }
        else if (kind == "clip" && s >> clip >> n) side.clips[clip].frames.resize((std::min)(n, size_t(1000)));
        else if (kind == "label") { int from, to; if (s >> clip >> label >> from >> to) side.clips[clip].labels[label] = { from, to }; }
        else if (kind == "frame") { frame = nullptr; if (s >> clip >> n && n < side.clips[clip].frames.size()) frame = &side.clips[clip].frames[n]; }
    }
    for (Side& side : hud.sides)                          // its extent at rest: placed by it
    {
        float left = 1e9f, right = -1e9f, box[4];
        const auto take = [&](const Picture& p, bool frame) {
            if (!Box(hud, p, box)) return;
            side.bottom = (std::max)(side.bottom, box[3]);
            if (frame) { left = (std::min)(left, box[0]); right = (std::max)(right, box[2]); }
        };
        for (const Bar& b : side.bars) if (b.there) take(b.picture, true);
        for (const auto& [name, clip] : side.clips)
            if (!clip.frames.empty() && name != "light" && name != "lightning" && name != "focus")
                for (const Picture& p : clip.frames.back()) take(p, name == "base" || name == "base1" || name == "static" || name == "num0");
        if (right > left) { side.left = left; side.right = right; }
    }
    hud.ok = true;
    if (std::getenv("TTT2_FIGHTERS_TRACE")) std::fprintf(stderr, "[fighters] gauge of %s: %u x %u, %.0f to %.0f and %.0f to %.0f, bottom %.0f\n", code.c_str(), hud.w, hud.h,
                                                          hud.sides[0].left, hud.sides[0].right, hud.sides[1].left, hud.sides[1].right, hud.sides[0].bottom);
}

struct Painter
{
    std::vector<Vertex>& out;
    const Hud& hud;
    const Side& side;
    State& state;
    float dx, dy;

    void Add(Picture p, const float* mask = nullptr)
    {
        if (mask)
        {
            const Picture q = p;
            p.x0 = (std::max)(q.x0, mask[0]); p.x1 = (std::min)(q.x1, mask[2]);
            p.y0 = (std::max)(q.y0, mask[1]); p.y1 = (std::min)(q.y1, mask[3]);
            if (p.x0 >= p.x1 || p.y0 >= p.y1) return;
            p.u0 = q.u0 + (q.u1 - q.u0) * (p.x0 - q.x0) / (q.x1 - q.x0); p.u1 = q.u0 + (q.u1 - q.u0) * (p.x1 - q.x0) / (q.x1 - q.x0);
            p.v0 = q.v0 + (q.v1 - q.v0) * (p.y0 - q.y0) / (q.y1 - q.y0); p.v1 = q.v0 + (q.v1 - q.v0) * (p.y1 - q.y0) / (q.y1 - q.y0);
        }
        if (out.size() + 6 > kMostVertices) return;
        Vertex v[4];
        for (int i = 0; i < 4; ++i)
        {
            v[i].x = ((i & 1 ? p.x1 : p.x0) + dx) * kScreen; v[i].y = ((i & 2 ? p.y1 : p.y0) + dy) * kScreen;
            v[i].u = (i & 1 ? p.u1 : p.u0) / float(hud.w); v[i].v = (i & 2 ? p.v1 : p.v0) / float(hud.h);
            for (int c = 0; c < 4; ++c) { v[i].times[c] = float(p.times >> (24 - 8 * c) & 0xFF) / 255; v[i].plus[c] = float(p.plus >> (24 - 8 * c) & 0xFF) / 255; }
        }
        for (const int i : { 0, 1, 2, 2, 1, 3 }) out.push_back(v[i]);
    }
    void Show(const std::string& name)
    {
        const Play& play = state.plays[name];
        const auto it = side.clips.find(name);
        if (play.hidden || it == side.clips.end() || it->second.frames.empty()) return;
        for (const Picture& p : it->second.frames[size_t(std::clamp(play.frame, 0, int(it->second.frames.size()) - 1))]) Add(p);
    }
    void Fill(const Bar& bar, float share)
    {
        if (!bar.there || share <= 0) return;
        Picture p = bar.picture;
        const float by = ((std::min)(share, 1.f) - 1) * std::fabs(bar.mask[2] - bar.mask[0]) * bar.slide;
        p.x0 += by; p.x1 += by;
        Add(p, bar.mask);
    }
    std::pair<int, int> Label(const std::string& clip, const char* label) const
    {
        const auto it = side.clips.find(clip);
        if (it == side.clips.end()) return { -1, -1 };
        const auto at = it->second.labels.find(label);
        return at == it->second.labels.end() ? std::pair{ -1, -1 } : at->second;
    }
    // Plays `from` to `to`'s end, `to` over and over if asked.
    void Run(const std::string& clip, const char* from, const char* to, bool loop)
    {
        const auto a = Label(clip, from), b = Label(clip, to);
        if (a.first < 0 || b.first < 0) return;
        Play& p = state.plays[clip];
        p.frame = a.first; p.last = b.second; p.again = loop ? b.first : -1; p.againLast = b.second; p.hidden = false;
    }
    void Hide(std::initializer_list<const char*> names) { for (const char* n : names) state.plays[n].hidden = true; }

    // A slot a stock, lit when it is full; all of them lit another way.
    void Slots(const GaugeRule& rule, int value)
    {
        const int stocks = std::clamp(rule.most / rule.stock, 1, kMostSlots), full = (std::min)(stocks, value / rule.stock);
        const auto slot = [](int k) { return "slot" + std::to_string(k); };
        if (state.shown < 0)
        {
            for (const char* n : { "base", "cover", "text" }) state.plays[n].Still(0);
            Hide({ "light", "focus", "lightning" });
            for (int k = 0; k < stocks; ++k) state.plays[slot(k)].Still(0);
            state.full = 0;
        }
        if (full != state.full)
        {
            if (full == stocks)
            {
                for (int k = 0; k < stocks; ++k) Run(slot(k), "EX_MAX_02", "Super", true);
                Run("base", "Super", "Super", true);
                Run("text", "Super", "Super", true);
                Run("lightning", "On", "On", true);
            }
            else
            {
                for (int k = 0; k < stocks; ++k)
                    if (k >= full) state.plays[slot(k)].Still(0);
                    else if (k >= state.full || state.full == stocks) Run(slot(k), "EX", Label(slot(k), "EX_MAX_01").first < 0 ? "EX" : "EX_MAX_01", false);
                state.plays["base"].Still(0);
                Hide({ "lightning" });
                if (full) Run("text", "EX", "EX", false);
                else state.plays["text"].Still(0);
            }
            if (full > state.full) Run("light", "Start", "Start", false);
        }
        state.full = full;
    }
    // Geese's: a bar for the stock being filled and their number, MAXIMUM, the MAX mode's time.
    void Power(const GaugeRule& rule, int value, bool max)
    {
        const int stocks = (std::max)(1, rule.most / rule.stock), count = (std::min)(5, value / rule.stock);
        if (state.shown < 0)
        {
            for (const char* n : { "static", "gauge1" }) state.plays[n].Still(0);
            Run("base1", "Start", "Stay", false);
            Hide({ "max1", "text1", "base2", "gauge2", "text2", "focus" });
            state.full = -1;
            state.max = false;
        }
        const std::string number = "num" + std::to_string(count);
        for (int n = 0; n <= 5; ++n) if (n != count) state.plays["num" + std::to_string(n)].hidden = true;
        if (count != state.full || state.plays[number].hidden)
        {
            if (count == state.full || state.full < 0) state.plays[number].Still(0);
            else Run(number, count > state.full ? "Up" : "Down", count > state.full ? "Up" : "Down", false);
            if (count >= stocks && state.full < stocks) { Run("max1", "Normal", "Normal", true); Run("text1", "Start", "Stay", false); }
            else if (count < stocks) Hide({ "max1", "text1" });
        }
        if (max && !state.max) { Run("base2", "Start", "Stay", false); Run("text2", "Start", "Stay", false); Run("gauge2", "Normal", "Normal", true); }
        else if (!max && state.max) Hide({ "base2", "gauge2", "text2" });
        state.full = count;
        state.max = max;
    }
    void Paint(const GaugeRule& rule, int value, int max)
    {
        if (hud.power) Power(rule, value, max > 0);
        else Slots(rule, value);
        if (state.shown >= 0 && value < state.shown) Run("focus", "Start", "Start", false);
        state.shown = value;
        if (hud.power)
        {
            Show("base1");
            Fill(side.bars[0], value >= rule.most ? 1.f : float(value % rule.stock) / float(rule.stock));
            for (const char* n : { "gauge1", "max1", "text1", "base2" }) Show(n);
            Fill(side.bars[1], float(max) / float(kMaxFrames));
            for (const char* n : { "gauge2", "text2" }) Show(n);
            for (int n = 0; n <= 5; ++n) Show("num" + std::to_string(n));
            for (const char* n : { "static", "focus" }) Show(n);
        }
        else
        {
            Show("base");
            for (int k = 0; k < std::clamp(rule.most / rule.stock, 1, kMostSlots); ++k)
            {
                Fill(side.bars[k], std::clamp(float(value - k * rule.stock) / float(rule.stock), 0.f, 1.f));
                Show("slot" + std::to_string(k));
            }
            for (const char* n : { "cover", "text", "light", "lightning", "focus" }) Show(n);
        }
    }
    void Step()
    {
        for (auto& [name, play] : state.plays)
        {
            play.Step();
            if ((name == "light" || name == "focus") && play.frame >= play.last && play.again < 0) play.hidden = true;
        }
    }
};

bool Make(ID3D11Device* d)
{
    ComPtr<ID3DBlob> v, p, e;
    if (FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "gauge", nullptr, nullptr, "vs", "vs_5_0", 0, 0, &v, &e)) ||
        FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "gauge", nullptr, nullptr, "ps", "ps_5_0", 0, 0, &p, &e)))
    {
        std::fprintf(stderr, "[fighters] gauge shader: %s\n", e ? static_cast<const char*>(e->GetBufferPointer()) : "?");
        return false;
    }
    const D3D11_INPUT_ELEMENT_DESC in[] = {
        { "P", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "T", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "A", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 }, { "B", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    const CD3D11_BUFFER_DESC vd(kMostVertices * sizeof(Vertex), D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_DYNAMIC, D3D11_CPU_ACCESS_WRITE);
    CD3D11_BLEND_DESC bd{ CD3D11_DEFAULT() };
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].RenderTargetWriteMask = 7;
    CD3D11_SAMPLER_DESC sd{ CD3D11_DEFAULT() };
    CD3D11_RASTERIZER_DESC rd{ CD3D11_DEFAULT() };
    rd.CullMode = D3D11_CULL_NONE;
    return SUCCEEDED(d->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g.vs)) &&
           SUCCEEDED(d->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g.ps)) &&
           SUCCEEDED(d->CreateInputLayout(in, 4, v->GetBufferPointer(), v->GetBufferSize(), &g.layout)) &&
           SUCCEEDED(d->CreateBuffer(&vd, nullptr, &g.vb)) && SUCCEEDED(d->CreateBlendState(&bd, &g.blend)) &&
           SUCCEEDED(d->CreateSamplerState(&sd, &g.sampler)) && SUCCEEDED(d->CreateRasterizerState(&rd, &g.raster));
}
}

// Once a picture shown, over it. The caller sets the pipeline up again for what it draws after.
bool Draw(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, const D3D11_VIEWPORT& vp)
{
    static State states[2];
    static std::map<std::string, std::unique_ptr<Hud>> huds;
    static int64_t stepped = 0;
    if (!added_fighters::AnyGauges() || Now() - g_updated > 250) { for (State& s : states) s = {}; return false; }
    Shown shown[2];
    {
        std::lock_guard l(g_lock);
        for (int s = 0; s < 2; ++s) shown[s] = g_shown[s];
    }
    if (!g.tried) { g.tried = true; g.ok = Make(device); }
    if (!g.ok) return false;
    const int64_t now = Now() * 60 / 1000;                // the clips run at 60 a second whatever the display does
    const int steps = int(std::clamp<int64_t>(now - stepped, 0, 4));
    stepped = now;
    bool drew = false;
    for (int s = 0; s < 2; ++s)
    {
        if (!shown[s].on) { states[s] = {}; continue; }
        const GaugeRule* rule = added_fighters::GaugeOf(shown[s].code);
        auto& hud = huds[shown[s].code];
        if (!hud) { hud = std::make_unique<Hud>(); Load(*hud, shown[s].code); }
        if (!rule || !hud->ok) continue;
        if (!hud->srv)
        {
            const CD3D11_TEXTURE2D_DESC d(DXGI_FORMAT_R8G8B8A8_UNORM, hud->w, hud->h, 1, 1, D3D11_BIND_SHADER_RESOURCE, D3D11_USAGE_IMMUTABLE);
            const D3D11_SUBRESOURCE_DATA init{ hud->pixels.data(), hud->w * 4, 0 };
            ComPtr<ID3D11Texture2D> tex;
            if (FAILED(device->CreateTexture2D(&d, &init, &tex)) || FAILED(device->CreateShaderResourceView(tex.Get(), nullptr, &hud->srv))) { hud->ok = false; continue; }
            hud->pixels = {};
        }
        if (states[s].code != shown[s].code) { states[s] = {}; states[s].code = shown[s].code; }
        const Side& side = hud->sides[s];
        const float bar = 640 + ((s ? kBarRight : kBarLeft) - 640) * kHud, texts = 360 + (kTexts - 360) * kHud - kAbove;
        std::vector<Vertex> out;
        Painter painter{ out, *hud, side, states[s], bar / kScreen - (s ? side.right : side.left), texts / kScreen - side.bottom };
        painter.Paint(*rule, shown[s].value, shown[s].max);
        for (int k = 0; k < steps; ++k) painter.Step();
        D3D11_MAPPED_SUBRESOURCE m;
        if (out.empty() || FAILED(ctx->Map(g.vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) continue;
        std::memcpy(m.pData, out.data(), out.size() * sizeof(Vertex));
        ctx->Unmap(g.vb.Get(), 0);
        const UINT stride = sizeof(Vertex), offset = 0;
        const D3D11_RECT all{ 0, 0, 16384, 16384 };
        ctx->IASetInputLayout(g.layout.Get());
        ctx->IASetVertexBuffers(0, 1, g.vb.GetAddressOf(), &stride, &offset);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(g.vs.Get(), nullptr, 0);
        ctx->PSSetShader(g.ps.Get(), nullptr, 0);
        ctx->PSSetShaderResources(0, 1, hud->srv.GetAddressOf());
        ctx->PSSetSamplers(0, 1, g.sampler.GetAddressOf());
        ctx->OMSetRenderTargets(1, &rtv, nullptr);
        ctx->OMSetBlendState(g.blend.Get(), nullptr, 0xFFFFFFFF);
        ctx->RSSetState(g.raster.Get());
        ctx->RSSetViewports(1, &vp);
        ctx->RSSetScissorRects(1, &all);
        ctx->Draw(UINT(out.size()), 0);
        drew = true;
    }
    return drew;
}
}
