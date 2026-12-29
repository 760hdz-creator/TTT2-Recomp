// Practice's HITBOXES: the shapes the game itself tests, drawn over the fighters.
//
// - A fighter is hit on 14 body spheres: +2176, 24 bytes each (centre, radius, radius squared, radius).
// - A move hits with up to four lines: +2080, 24 bytes each (two ends), as many as the byte at +1156 says and only on the
//   ticks it is not 0. The lines have no thickness of their own: in 66 recorded hits and blocks 60 had a line inside a
//   sphere on the same tick (the others 43 to 61 mm away, all in strings), clean misses were 300 mm and more away. They
//   are drawn a little thick to be seen.
// - Shapes and picture go together by the frame's number (scene_view.h), so a move that hits on one frame shows on the
//   picture of that frame.
#include "kernel_shared.h"
#include "hitboxes.h"
#include "scene_view.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <d3dcompiler.h>
#include <mutex>
#include <wrl/client.h>

namespace
{
constexpr uint32_t kFighterTable = 0x82E88878, kInPlay = 10568, kLines = 2080, kLineCount = 1156, kSpheres = 2176;
constexpr float kLineRadius = 25;
struct Shape { float a[3], radius, b[3], attack; };
constexpr uint32_t kMost = 2 * (14 + 4);
struct Frame { uint32_t frame, count; Shape shape[kMost]; };
std::mutex g_lock;
Frame g_frames[8] = {};
std::atomic<bool> g_on{ false };
float GetF(uint8_t* base, uint32_t a) { const uint32_t v = PPC_LOAD_U32(a); float f; std::memcpy(&f, &v, 4); return f; }
}

void HitboxTick(uint8_t* base, bool show)
{
    g_on = show;
    if (!show) return;
    Frame f{ scene_view::GameFrame(), 0, {} };
    uint32_t fighter[2];
    for (uint32_t side = 0; side < 2; ++side)
    {
        const uint32_t first = PPC_LOAD_U32(kFighterTable + side * 4);
        fighter[side] = first ? PPC_LOAD_U32(first + kInPlay) : 0;
        if (!fighter[side]) return;
    }
    const auto add = [&](uint32_t a, uint32_t b, float radius, float attack) {
        Shape& s = f.shape[f.count++];
        for (uint32_t i = 0; i < 3; ++i) { s.a[i] = GetF(base, a + i * 4); s.b[i] = GetF(base, b + i * 4); }
        s.radius = radius; s.attack = attack;
    };
    for (const uint32_t p : fighter)
        for (uint32_t i = 0; i < 14; ++i)
            if (const uint32_t s = p + kSpheres + i * 24; GetF(base, s + 12) > 0) add(s, s, GetF(base, s + 12), 0);
    for (const uint32_t p : fighter)                    // over the bodies
        for (uint32_t i = 0, n = PPC_LOAD_U8(p + kLineCount); i < n && i < 4; ++i)
            add(p + kLines + i * 24, p + kLines + i * 24 + 12, kLineRadius, 1);
    std::lock_guard l(g_lock);
    g_frames[f.frame % 8] = f;
}

namespace hitboxes
{
namespace
{
using Microsoft::WRL::ComPtr;
struct Constants { float m[16]; Shape shape[kMost]; };
constexpr UINT kSlices = 24, kStacks = 6;               // round it, and from its middle to each end
// A capsule from a to b, made from the vertex's number: two half balls, each at its own end, and the tube between.
const char kShader[] = R"(
struct S { float3 a; float radius; float3 b; float attack; };
cbuffer C : register(b0) { row_major float4x4 m; S shape[36]; };
struct V { float4 pos : SV_Position; float3 n : N; nointerpolation float attack : A; };
V vs(uint id : SV_VertexID, uint which : SV_InstanceID) {
    static const uint2 corner[6] = { uint2(0,0), uint2(1,0), uint2(1,1), uint2(0,0), uint2(1,1), uint2(0,1) };
    uint quad = id / 6;
    uint2 at = uint2(quad % 24, quad / 24) + corner[id % 6];
    bool far = at.y > 6;                                // rows 6 and 7 are both the middle, one at each end
    float up = (far ? float(at.y) - 7 : float(at.y) - 6) / 6 * 1.5707963, round = at.x / 24.0 * 6.2831853;
    S s = shape[which];
    float3 d = s.b - s.a;
    float len = length(d);
    d = len > 1e-3 ? d / len : float3(0, 1, 0);
    float3 u = normalize(cross(abs(d.y) < .9 ? float3(0, 1, 0) : float3(1, 0, 0), d)), w = cross(d, u);
    V o;
    o.n = (u * cos(round) + w * sin(round)) * cos(up) + d * sin(up);
    o.pos = mul(float4((far ? s.b : s.a) + o.n * s.radius, 1), m);
    o.attack = s.attack;
    return o;
}
float4 ps(V i) : SV_Target {
    float facing = -dot(normalize(i.n), normalize(m._14_24_34));    // the clip w grows straight away from the camera
    if (facing < 0) discard;                                        // the near side only
    if (i.attack > 0) return float4(1, .12, .08, .9);
    float rim = 1 - facing;
    return float4(.25, .8, 1, .07 + .5 * rim * rim * rim);
})";
struct Gpu
{
    bool tried = false, ok = false;
    ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11Buffer> cb;
    ComPtr<ID3D11BlendState> blend; ComPtr<ID3D11DepthStencilState> depth; ComPtr<ID3D11RasterizerState> raster;
} g;

bool Make(ID3D11Device* d)
{
    ComPtr<ID3DBlob> v, p, e;
    if (FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "hitboxes", nullptr, nullptr, "vs", "vs_5_0", 0, 0, &v, &e)) ||
        FAILED(D3DCompile(kShader, sizeof(kShader) - 1, "hitboxes", nullptr, nullptr, "ps", "ps_5_0", 0, 0, &p, &e)))
    {
        std::fprintf(stderr, "[hitboxes] shader: %s\n", e ? static_cast<const char*>(e->GetBufferPointer()) : "?");
        return false;
    }
    const CD3D11_BUFFER_DESC cd(sizeof(Constants), D3D11_BIND_CONSTANT_BUFFER);
    CD3D11_DEPTH_STENCIL_DESC ds{ CD3D11_DEFAULT() };
    ds.DepthEnable = FALSE;                             // the spheres are inside the body
    CD3D11_RASTERIZER_DESC rd{ CD3D11_DEFAULT() };
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = FALSE;
    CD3D11_BLEND_DESC bd{ CD3D11_DEFAULT() };
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].RenderTargetWriteMask = 7;       // the post effects may read the scene's alpha
    return SUCCEEDED(d->CreateVertexShader(v->GetBufferPointer(), v->GetBufferSize(), nullptr, &g.vs)) &&
           SUCCEEDED(d->CreatePixelShader(p->GetBufferPointer(), p->GetBufferSize(), nullptr, &g.ps)) &&
           SUCCEEDED(d->CreateBuffer(&cd, nullptr, &g.cb)) && SUCCEEDED(d->CreateDepthStencilState(&ds, &g.depth)) &&
           SUCCEEDED(d->CreateRasterizerState(&rd, &g.raster)) && SUCCEEDED(d->CreateBlendState(&bd, &g.blend));
}
}

bool On() { return g_on; }

// Once a picture. Leaves the pipeline changed: the caller marks its own cache unknown.
void Draw(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, const D3D11_VIEWPORT& vp, const float viewProj[16], uint32_t frame)
{
    static uint32_t drawn = 0;
    if (drawn == frame) return;
    if (!g.tried) { g.tried = true; g.ok = Make(device); }
    if (!g.ok) return;
    Constants c;
    UINT count;
    {
        std::lock_guard l(g_lock);
        const Frame& f = g_frames[frame % 8];
        if (f.frame != frame) return;
        count = f.count;
        std::memcpy(c.shape, f.shape, sizeof(c.shape));
    }
    drawn = frame;
    std::memcpy(c.m, viewProj, sizeof(c.m));
    ctx->UpdateSubresource(g.cb.Get(), 0, nullptr, &c, 0, 0);
    ID3D11Buffer* cb = g.cb.Get();
    ctx->IASetInputLayout(nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(g.vs.Get(), nullptr, 0);
    ctx->VSSetConstantBuffers(0, 1, &cb);
    ctx->PSSetShader(g.ps.Get(), nullptr, 0);
    ID3D11Buffer* before = nullptr;                     // the pixel stage's own constants stay
    ctx->PSGetConstantBuffers(0, 1, &before);
    ctx->PSSetConstantBuffers(0, 1, &cb);
    ctx->OMSetRenderTargets(1, &rtv, nullptr);
    ctx->OMSetBlendState(g.blend.Get(), nullptr, 0xFFFFFFFF);
    ctx->OMSetDepthStencilState(g.depth.Get(), 0);
    const D3D11_RECT all{ 0, 0, LONG(vp.Width), LONG(vp.Height) };
    ctx->RSSetState(g.raster.Get());
    ctx->RSSetViewports(1, &vp);
    ctx->RSSetScissorRects(1, &all);
    ctx->DrawInstanced(6 * kSlices * (2 * kStacks + 1), count, 0, 0);
    ctx->PSSetConstantBuffers(0, 1, &before);
    if (before) before->Release();
}
}
