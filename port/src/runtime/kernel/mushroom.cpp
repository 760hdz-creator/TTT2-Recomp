// TTT2_MUSHROOM=1 (a proof, off by default): one mushroom at a time in an offline fight, after the Wii U version's
// Mushroom Battle.
//
// The rules are the Wii U game's own, read from its program: a mushroom changes the fighter's SIZE LEVEL, not the health.
// - Seven levels give the body scale kSizes; a fight starts at level 2 (normal size) and a level changes over 42 frames.
//   The scale is the float at fighter +0x674; the engine does the rest (body, shadow, reach, hit spheres). The 360 game
//   kept that field at the same place (sub_822FB4F8, sub_82294358, sub_824C2E88 read it). A side's two fighters share it.
// - A fighter takes it with one of 14 body spheres (+0x880, 24 bytes each: x y z radius radius^2 radius).
// - It stands on the fight's floor, whose height is at fighter +0x48 (a stage's is not always 0).
// - Not here: the other kinds, walking, being kicked away, damage by size, the mode itself.
// The picture: our own model (no game data), drawn into the scene with the scene's depth, before the post effects. The
// view matrix is the one in the draws' own vertex constants (c0-c3), so it is of the same frame as the picture.
// Never while an online session exists.
//   TTT2_MUSHROOM=scale:X   keeps player 1 at scale X instead (tests)
#include "kernel_shared.h"
#include "coop_play.h"
#include "mushroom.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>
#include <windows.h>
#include <wrl/client.h>

bool XSessionAnyActive();               // xsession.cpp

namespace
{
constexpr uint32_t kFighterTable = 0x82E88878, kPartner = 172, kFloor = 0x48, kScale = 0x674, kSpheres = 0x880;
constexpr float kSizes[7] = { .5f, .75f, 1, 1.25f, 1.5f, 1.75f, 2 };
constexpr int kNormal = 2, kGrowFrames = 42, kAwayFrames = 300;
constexpr float kCentre = 150, kRadius = 150;                               // the Wii U mushroom's touch sphere
constexpr float kApart = 1500;                                              // the fighters' distance for one to come up between them
const char* const g_env = std::getenv("TTT2_MUSHROOM");

// The game's main thread.
int g_level[2] = { kNormal, kNormal }, g_away = 60;
float g_scale[2] = { 1, 1 };
ULONGLONG g_lastTick = 0;

std::mutex g_lock;                      // what the renderer reads
struct View { float view[16], proj[16]; } g_views[8];
unsigned g_viewAt = 0;
bool g_shown = false;
float g_x = 0, g_y = 0, g_z = 0, g_age = 0;

float GetF(uint8_t* base, uint32_t a) { const uint32_t v = PPC_LOAD_U32(a); float f; std::memcpy(&f, &v, 4); return f; }
void PutF(uint8_t* base, uint32_t a, float f) { uint32_t v; std::memcpy(&v, &f, 4); PPC_STORE_U32(a, v); }

bool Touches(uint8_t* base, uint32_t fighter, float x, float y, float z)
{
    for (uint32_t i = 0; i < 14; ++i)
    {
        const uint32_t s = fighter + kSpheres + i * 24;
        const float dx = GetF(base, s) - x, dy = GetF(base, s + 4) - y - kCentre, dz = GetF(base, s + 8) - z, own = GetF(base, s + 12), r = own + kRadius;
        if (own > 0 && dx * dx + dy * dy + dz * dz < r * r) return true;
    }
    return false;
}
void Hide() { std::lock_guard l(g_lock); g_shown = false; }
}

// The battle tick is done (diag_hooks.cpp), on the game's main thread.
void MushroomTick(uint8_t* base, bool paused)
{
    if (!g_env || paused) return;
    if (XSessionAnyActive() || coop::Current() == coop::State::Host) { Hide(); return; }
    const uint32_t f[2] = { PPC_LOAD_U32(kFighterTable), PPC_LOAD_U32(kFighterTable + 4) };
    if (!f[0] || !f[1]) return;
    if (!std::strncmp(g_env, "scale:", 6)) { PutF(base, f[0] + kScale, float(std::atof(g_env + 6))); return; }

    const ULONGLONG now = GetTickCount64();
    if (now - g_lastTick > 2000)        // a new fight
    {
        g_level[0] = g_level[1] = kNormal; g_scale[0] = g_scale[1] = 1; g_away = 60;
        Hide();
    }
    g_lastTick = now;

    float x, y, z;
    bool shown;
    {
        std::lock_guard l(g_lock);
        if (!g_shown && --g_away <= 0)
        {
            const float ax = GetF(base, f[0]), az = GetF(base, f[0] + 8), bx = GetF(base, f[1]), bz = GetF(base, f[1] + 8);
            if (std::hypot(ax - bx, az - bz) >= kApart)
            {
                g_shown = true; g_x = (ax + bx) / 2; g_y = GetF(base, f[0] + kFloor); g_z = (az + bz) / 2; g_age = 0;
                std::fprintf(stderr, "[mushroom] comes up at %.0f %.0f %.0f\n", g_x, g_y, g_z);
            }
        }
        g_age += 1;
        x = g_x; y = g_y; z = g_z; shown = g_shown;
    }
    for (int side = 0; side < 2 && shown; ++side)
        if (Touches(base, f[side], x, y, z))
        {
            g_level[side] = (std::min)(g_level[side] + 1, 6);
            g_away = kAwayFrames;
            Hide();
            std::fprintf(stderr, "[mushroom] player %d took it at %.0f %.0f: level %d, scale %.2f\n", side + 1, x, z, g_level[side], kSizes[g_level[side]]);
            shown = false;
        }
    for (int side = 0; side < 2; ++side)
    {
        const float to = kSizes[g_level[side]], step = .25f / kGrowFrames;
        if (g_level[side] == kNormal && g_scale[side] == 1) continue;       // the game's own value stays
        g_scale[side] += std::clamp(to - g_scale[side], -step, step);
        PutF(base, f[side] + kScale, g_scale[side]);
        if (const uint32_t partner = PPC_LOAD_U32(f[side] + kPartner)) PutF(base, partner + kScale, g_scale[side]);
    }
}

// The frame's camera has its matrices (photo_camera.cpp): +160 the projection, +224 the view.
void MushroomCamera(uint8_t* base, uint32_t camera)
{
    if (!g_env) return;
    std::lock_guard l(g_lock);
    View& v = g_views[g_viewAt++ % 8];
    for (uint32_t i = 0; i < 16; ++i) { v.proj[i] = GetF(base, camera + 160 + i * 4); v.view[i] = GetF(base, camera + 224 + i * 4); }
}

namespace mushroom
{
bool On() { return g_env != nullptr; }

// c0-c3 of a draw into the scene: the view of a camera we know? Then `out` is view * projection.
bool Match(const uint32_t* constants, float out[16])
{
    std::lock_guard l(g_lock);
    if (!g_shown) return false;
    float seen[16];
    std::memcpy(seen, constants, sizeof(seen));
    for (unsigned k = 1; k <= 8; ++k)
    {
        const View& v = g_views[(g_viewAt - k) % 8];
        bool same = true;               // the game makes its own copy of the matrix: equal but for rounding
        for (int i = 0; i < 16 && same; ++i) same = std::fabs(v.view[i] - seen[i]) <= (i < 12 ? 1e-3f : 5.f);
        if (!same) continue;
        for (int r = 0; r < 4; ++r)
            for (int c = 0; c < 4; ++c)
            {
                out[r * 4 + c] = 0;
                for (int i = 0; i < 4; ++i) out[r * 4 + c] += seen[r * 4 + i] * v.proj[i * 4 + c];
            }
        return true;
    }
    return false;
}

namespace
{
using Microsoft::WRL::ComPtr;
struct Vtx { float p[3], n[3]; };
struct Constants { float m[16], at[4]; };
const char kShader[] = R"(
cbuffer C : register(b0) { row_major float4x4 m; float4 at; };
struct V { float4 pos : SV_Position; float3 p : P; float3 n : N; };
V vs(float3 p : P, float3 n : N) { V o; o.pos = mul(float4(p * at.w + at.xyz, 1), m); o.p = p; o.n = n; return o; }
float4 ps(V i) : SV_Target {
    float3 c;
    if (i.p.y > 150) {                                      // the cap: red with cream spots
        float3 d = normalize(float3(i.p.x, (i.p.y - 150) * 1.1, i.p.z));
        c = float3(.78, .07, .06);
        static const float3 spot[6] = { {0,1,0}, {.86,.42,.3}, {-.42,.42,.8}, {-.8,.45,-.4}, {.2,.42,-.88}, {.45,.35,.82} };
        for (int k = 0; k < 6; ++k) if (dot(d, normalize(spot[k])) > (k ? .955 : .93)) c = float3(.95, .9, .8);
        if (i.n.y < -.3) c = float3(.86, .76, .6);          // its underside
    } else c = float3(.93, .84, .68);
    float3 n = normalize(i.n);
    float light = .45 + .55 * saturate(dot(n, normalize(float3(.35, .8, -.45)))) ;
    return float4(c * light, 1);
})";
struct Gpu
{
    bool tried = false, ok = false;
    ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> vb, cb; ComPtr<ID3D11DepthStencilState> depth[2]; ComPtr<ID3D11RasterizerState> raster;
    UINT count = 0;
} g;

bool Make(ID3D11Device* d)
{
    ComPtr<ID3DBlob> v, p, e;
    if (FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "mushroom", nullptr, nullptr, "vs", "vs_5_0", 0, 0, &v, &e)) ||
        FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "mushroom", nullptr, nullptr, "ps", "ps_5_0", 0, 0, &p, &e)))
    {
        std::fprintf(stderr, "[mushroom] shader: %s\n", e ? static_cast<const char*>(e->GetBufferPointer()) : "?");
        return false;
    }
    // The outline from the foot to the top (radius, height), turned round the y axis.
    std::vector<std::pair<float, float>> line = { { 0, 0 }, { 80, 0 }, { 95, 30 }, { 85, 90 }, { 75, 150 }, { 75, 151 }, { 170, 158 } };
    for (int i = 0; i <= 12; ++i) { const float a = 3.14159265f / 2 * i / 12; line.push_back({ 185 * std::cos(a), 165 + 170 * std::sin(a) }); }
    std::vector<Vtx> verts;
    constexpr int kSides = 36;
    const auto at = [&](size_t i, int s, float nr, float ny) {
        const float a = 6.2831853f * s / kSides;
        return Vtx{ { line[i].first * std::cos(a), line[i].second, line[i].first * std::sin(a) }, { nr * std::cos(a), ny, nr * std::sin(a) } };
    };
    for (size_t i = 0; i + 1 < line.size(); ++i)
    {
        float nr = line[i + 1].second - line[i].second, ny = line[i].first - line[i + 1].first;
        const float len = std::sqrt(nr * nr + ny * ny);
        nr /= len; ny /= len;
        for (int s = 0; s < kSides; ++s)
            for (const Vtx& q : { at(i, s, nr, ny), at(i + 1, s, nr, ny), at(i + 1, s + 1, nr, ny), at(i, s, nr, ny), at(i + 1, s + 1, nr, ny), at(i, s + 1, nr, ny) })
                verts.push_back(q);
    }
    g.count = UINT(verts.size());
    const D3D11_INPUT_ELEMENT_DESC in[] = { { "P", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
                                            { "N", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0 } };
    const CD3D11_BUFFER_DESC vd(UINT(verts.size() * sizeof(Vtx)), D3D11_BIND_VERTEX_BUFFER, D3D11_USAGE_IMMUTABLE), cd(sizeof(Constants), D3D11_BIND_CONSTANT_BUFFER);
    const D3D11_SUBRESOURCE_DATA data{ verts.data(), 0, 0 };
    CD3D11_DEPTH_STENCIL_DESC ds{ CD3D11_DEFAULT() };
    ds.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (FAILED(d->CreateDepthStencilState(&ds, &g.depth[0]))) return false;
    ds.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    CD3D11_RASTERIZER_DESC rd{ CD3D11_DEFAULT() };
    rd.CullMode = D3D11_CULL_NONE;
    return SUCCEEDED(d->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g.vs)) &&
           SUCCEEDED(d->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g.ps)) &&
           SUCCEEDED(d->CreateInputLayout(in, 2, v->GetBufferPointer(), v->GetBufferSize(), &g.layout)) &&
           SUCCEEDED(d->CreateBuffer(&vd, &data, &g.vb)) && SUCCEEDED(d->CreateBuffer(&cd, nullptr, &g.cb)) &&
           SUCCEEDED(d->CreateDepthStencilState(&ds, &g.depth[1])) && SUCCEEDED(d->CreateRasterizerState(&rd, &g.raster));
}
}

// The renderer's thread. Leaves the pipeline changed: the caller marks its own cache unknown.
void Draw(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, const D3D11_VIEWPORT& vp, const float viewProj[16], bool farFirst)
{
    if (!g.tried) { g.tried = true; g.ok = Make(device); }
    if (!g.ok) return;
    Constants c;
    std::memcpy(c.m, viewProj, sizeof(c.m));
    {
        std::lock_guard l(g_lock);
        const float grown = (std::min)(g_age / 20, 1.f);     // it grows out of the floor
        c.at[0] = g_x; c.at[1] = g_y; c.at[2] = g_z; c.at[3] = grown;
    }
    ctx->UpdateSubresource(g.cb.Get(), 0, nullptr, &c, 0, 0);
    ID3D11Buffer *vb = g.vb.Get(), *cb = g.cb.Get();
    const UINT stride = sizeof(Vtx), zero = 0;
    ctx->IASetInputLayout(g.layout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetVertexBuffers(0, 1, &vb, &stride, &zero);
    ctx->VSSetShader(g.vs.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetShader(g.ps.Get(), nullptr, 0);
    ctx->OMSetRenderTargets(1, &rtv, dsv);
    ctx->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(g.depth[farFirst].Get(), 0);
    const D3D11_RECT all{ 0, 0, LONG(vp.Width), LONG(vp.Height) };
    ctx->RSSetState(g.raster.Get());
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetScissorRects(1, &all);
    ctx->Draw(g.count, 0);
}
}
