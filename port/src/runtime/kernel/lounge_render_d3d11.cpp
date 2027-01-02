// Fighting Lounge native renderer (see lounge_render_d3d11.h).
// Frame: sky, instanced opaque meshes, blended meshes, world text and light glows into a 4x MSAA RGBA16F target with a
// D32 depth buffer at the output size; resolve; tone map + HUD onto the caller's target; developer overlay.
// Nothing here allocates per frame or reads the GPU back; the timestamp queries are polled without flushing.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lounge_fighters.h"
#include "lounge_render_d3d11.h"
#include "lounge_detail.h"
#include <windows.h>
#include <d3dcompiler.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "../../ui/wine.h"

namespace lounge_render {
using Microsoft::WRL::ComPtr;
using lounge_level::Vec3;
namespace {
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 Normalize(Vec3 a) { const float l = std::sqrt(lounge_level::Dot(a, a)); return l > 1e-12f ? a * (1 / l) : Vec3{0, 0, 1}; }
struct Mat4 { float m[4][4]; };
Mat4 Mul(const Mat4& a, const Mat4& b) {
    Mat4 r{};
    for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) for (int k = 0; k < 4; ++k) r.m[i][j] += a.m[i][k] * b.m[k][j];
    return r;
}

const char kCommon[] = R"(
#pragma pack_matrix(row_major)
cbuffer FrameCB : register(b0) {
    float4x4 viewProj;
    float4 eye, sunDir, sunColor, skyColor, groundColor, fog;
    float4 camRight, camUp, camForward;
    float4 params;                      // time, dim, light count, hud on
    float4 horizon, zenith;             // w of horizon: exposure
    float4 lightPos[16], lightColor[16];
    float4x4 sunViewProj;
    float4 shadowParams;                // one texel, on, normal offset in metres
    float4 mirrorPass;                       // 1: the mirrored pass (clip under the floor), 1: the mirror image is bound, 1 / target size
    float4 skyGlow;                     // the horizon's warm colour; w: bloom strength
};
cbuffer MaterialCB : register(b1) { float4 base; float4 emissive; float4 mparams; float4 surf; };  // surf: 1 / tile, set bound (a fighter: repeats of the fine detail per texture, 0 none), roughness range, 1: a fighter's own maps
cbuffer TextCB : register(b2) { float4x4 textMatrix; };
)";
const char kSceneVs[] = R"(
struct VI { float3 p : POSITION; float3 n : NORMAL; float4 t : TANGENT; float2 uv : TEXCOORD0;
            float4 r0 : IROW0; float4 r1 : IROW1; float4 r2 : IROW2; float4 tint : ITINT; float4 glow : IGLOW; };
struct VO { float4 pos : SV_Position; float3 wp : TEXCOORD0; float3 n : TEXCOORD1; float2 uv : TEXCOORD2;
            float4 tint : TEXCOORD3; float4 glow : TEXCOORD4; };
VO main(VI i) {
    VO o; float4 p = float4(i.p, 1);
    o.wp = float3(dot(i.r0, p), dot(i.r1, p), dot(i.r2, p));
    o.n = float3(dot(i.r0.xyz, i.n), dot(i.r1.xyz, i.n), dot(i.r2.xyz, i.n));
    o.pos = mul(float4(o.wp, 1), viewProj);
    o.uv = i.uv; o.tint = i.tint; o.glow = i.glow;
    return o;
})";
// Fighter avatars: the same two shaders with the vertex first moved by its joints (rows of 3x4 matrices in b3).
const char kSkinVs[] = R"(
cbuffer BoneCB : register(b3) { float4 bones[288]; };
struct VI { float3 p : POSITION; float3 n : NORMAL; float4 t : TANGENT; float2 uv : TEXCOORD0; uint4 bi : BLENDINDICES; float4 bw : BLENDWEIGHT;
            float4 r0 : IROW0; float4 r1 : IROW1; float4 r2 : IROW2; float4 tint : ITINT; float4 glow : IGLOW; };
struct VO { float4 pos : SV_Position; float3 wp : TEXCOORD0; float3 n : TEXCOORD1; float2 uv : TEXCOORD2;
            float4 tint : TEXCOORD3; float4 glow : TEXCOORD4; };
float3 Skin(float4 v, uint4 bi, float4 bw) {
    float3 o = 0;
    for (int k = 0; k < 4; ++k) { uint j = bi[k] * 3; o += bw[k] * float3(dot(bones[j], v), dot(bones[j + 1], v), dot(bones[j + 2], v)); }
    return o;
}
VO main(VI i) {
    VO o; float4 p = float4(Skin(float4(i.p, 1), i.bi, i.bw), 1);
    float3 n = Skin(float4(i.n, 0), i.bi, i.bw);
    o.wp = float3(dot(i.r0, p), dot(i.r1, p), dot(i.r2, p));
    o.n = float3(dot(i.r0.xyz, n), dot(i.r1.xyz, n), dot(i.r2.xyz, n));
    o.pos = mul(float4(o.wp, 1), viewProj);
    o.uv = i.uv; o.tint = i.tint; o.glow = i.glow;
    return o;
})";
const char kSkinShadowVs[] = R"(
cbuffer BoneCB : register(b3) { float4 bones[288]; };
struct VI { float3 p : POSITION; float3 n : NORMAL; float4 t : TANGENT; float2 uv : TEXCOORD0; uint4 bi : BLENDINDICES; float4 bw : BLENDWEIGHT;
            float4 r0 : IROW0; float4 r1 : IROW1; float4 r2 : IROW2; float4 tint : ITINT; float4 glow : IGLOW; };
float4 main(VI i) : SV_Position {
    float4 v = float4(i.p, 1); float3 s = 0;
    for (int k = 0; k < 4; ++k) { uint j = i.bi[k] * 3; s += i.bw[k] * float3(dot(bones[j], v), dot(bones[j + 1], v), dot(bones[j + 2], v)); }
    float4 p = float4(s, 1);
    return mul(float4(dot(i.r0, p), dot(i.r1, p), dot(i.r2, p), 1), sunViewProj);
})";
const char kShadowVs[] = R"(
struct VI { float3 p : POSITION; float3 n : NORMAL; float4 t : TANGENT; float2 uv : TEXCOORD0;
            float4 r0 : IROW0; float4 r1 : IROW1; float4 r2 : IROW2; float4 tint : ITINT; float4 glow : IGLOW; };
float4 main(VI i) : SV_Position {
    float4 p = float4(i.p, 1);
    return mul(float4(dot(i.r0, p), dot(i.r1, p), dot(i.r2, p), 1), sunViewProj);
})";
// Surfaces: a texture set (detail colour, normal, occlusion + roughness) projected along the three world axes and
// blended by the face's direction, so no mesh needs texture coordinates and every surface has the same texel size.
// Materials without a set get 1x1 neutral textures, which keeps the sampling out of a branch.
const char kScenePs[] = R"(
struct VO { float4 pos : SV_Position; float3 wp : TEXCOORD0; float3 n : TEXCOORD1; float2 uv : TEXCOORD2;
            float4 tint : TEXCOORD3; float4 glow : TEXCOORD4; };
Texture2D tex : register(t0); Texture2D albedoMap : register(t1); Texture2D normalMap : register(t2);
Texture2D ormMap : register(t3); Texture2D shadowMap : register(t4); Texture2D reflMap : register(t5);
Texture2DArray detailMap : register(t6);              // lounge_detail.h: skin, cloth, hard
SamplerState smp : register(s0); SamplerState clampSmp : register(s1); SamplerComparisonState shadowSmp : register(s2);
SamplerState wrapSmp : register(s3);                 // always repeats (s0 may stop at the edge for a fighter's texture)
// Diffuse plus GGX specular, both without the 1/pi the light colours were tuned without.
float3 Lit(float3 n, float3 v, float3 l, float3 radiance, float3 diffuse, float3 f0, float rough) {
    float nl = saturate(dot(n, l));
    float3 h = normalize(l + v);
    float nv = saturate(dot(n, v)) + 1e-4, nh = saturate(dot(n, h)), vh = saturate(dot(v, h));
    float a = rough * rough, a2 = a * a;
    float d = nh * nh * (a2 - 1) + 1;
    float k = (rough + 1) * (rough + 1) / 8;
    float3 f = f0 + (1 - f0) * pow(1 - vh, 5);
    float3 specular = f * (a2 / (d * d) / (4 * (nl * (1 - k) + k) * (nv * (1 - k) + k)));
    return radiance * nl * (diffuse + min(specular, 16));
}
float SunShadow(float3 wp, float3 n) {
    if (shadowParams.y < .5) return 1;
    float4 sp = mul(float4(wp + n * shadowParams.z, 1), sunViewProj);
    float2 uv = sp.xy * float2(.5, -.5) + .5;
    if (any(uv < 0) || any(uv > 1) || sp.z > 1) return 1;
    float lit = 0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            lit += shadowMap.SampleCmpLevelZero(shadowSmp, uv + float2(x, y) * shadowParams.x, sp.z);
    return lit / 9;
}
float FlameHash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
float FlameNoise(float2 p) {
    float2 q = floor(p), f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(FlameHash(q), FlameHash(q + float2(1, 0)), f.x), lerp(FlameHash(q + float2(0, 1)), FlameHash(q + float2(1, 1)), f.x), f.y);
}
float4 main(VO i) : SV_Target {
    clip(mirrorPass.x > .5 ? i.wp.y - .02 : 1.0);
    float3 ng = normalize(i.n), v = normalize(eye.xyz - i.wp);
    if (surf.w > 3.5) {
        // steam on an upright card (surf.w = 4): thin wisps that drift up and fade at the card's edges
        float h = 1 - i.uv.y, x = i.uv.x * 2 - 1, t = params.x;
        float seed = dot(abs(ng), float3(3.1, 0, 5.7));
        float wisp = FlameNoise(float2(x * 1.6 + seed, h * 2.2 - t * .35)) * .6 + FlameNoise(float2(x * 3.7 - seed, h * 4.5 - t * .6)) * .4;
        float a = saturate(wisp * 1.7 - .6) * saturate(1 - abs(x) * 1.05) * saturate(h * 5) * saturate((1 - h) * 1.5);
        return float4(float3(.80, .86, .92), a * .26);
    }
    if (surf.w > 2.5) {
        // a pool's surface (surf.w = 3): two layers of moving ripples tilt it; it shows the sky at a low angle and its
        // own lit depth from above; bubbles come up in patches
        float t = params.x, e = .05;
        float2 q = i.wp.xz;
        float2 d1 = float2(t * .7, t * .5), d2 = float2(t * 1.1, -t * .8);
        float w0 = FlameNoise(q * 2.6 + d1) + .5 * FlameNoise(q * 6.3 - d2);
        float wx = FlameNoise((q + float2(e, 0)) * 2.6 + d1) + .5 * FlameNoise((q + float2(e, 0)) * 6.3 - d2);
        float wz = FlameNoise((q + float2(0, e)) * 2.6 + d1) + .5 * FlameNoise((q + float2(0, e)) * 6.3 - d2);
        float3 nw = normalize(float3((w0 - wx) * 1.4, 1, (w0 - wz) * 1.4));
        float fres = pow(1 - saturate(dot(nw, v)), 3);
        float3 up = reflect(-v, nw);
        float3 sky = lerp(horizon.rgb, zenith.rgb, saturate(up.y * 1.4)) * 1.3;
        float3 deep = float3(.02, .34, .40) * (.7 + .5 * w0);
        float bubbles = smoothstep(.78, .95, FlameNoise(q * 15 + float2(0, t * 3.1))) * smoothstep(.45, .8, FlameNoise(q * 1.3 + float2(t * .2, 0)));
        float3 c = lerp(deep, sky, fres) + bubbles * float3(.55, .7, .7);
        return float4(c, saturate(.62 + fres * .3 + bubbles * .4));
    }
    if (surf.w > 1.5) {
        // a flame on an upright card (surf.w = 2): tongues that taper upward, sway and rise with time; each card and
        // each side of the level its own. Its own light only: no shading, no fog.
        float h = 1 - i.uv.y, x = i.uv.x * 2 - 1, t = params.x;
        float seed = (i.wp.x > 0 ? 7.3 : 0) + dot(abs(ng), float3(3.1, 0, 5.7));
        float low = FlameNoise(float2(x * 2.2 + seed, h * 3.0 - t * 2.6));
        float fine = FlameNoise(float2(x * 5.0 - seed, h * 6.5 - t * 4.3));
        float width = .74 * pow(saturate(1 - h), .7) * (.5 + .8 * fine) * (.9 + .1 * sin(t * 7 + seed));
        float inside = width - abs(x + (low - .5) * .6 * h);
        clip(inside - .03);
        float heat = saturate(inside * 2.6) * saturate(1.2 - h);
        float3 flame = lerp(float3(1.0, .10, .01), float3(1.0, .45, .05), saturate(heat * 2.2));
        flame = lerp(flame, float3(1.0, .78, .30), saturate(heat * 2.2 - 1.1));
        return float4(flame * (1.5 + 2.6 * heat), 1);
    }
    float3 w = pow(abs(ng), 4);
    w /= w.x + w.y + w.z;
    float3 q = i.wp * surf.x;
    float2 ux = q.zy, uy = q.xz, uz = q.xy;
    float3 detail = albedoMap.Sample(smp, ux).rgb * w.x + albedoMap.Sample(smp, uy).rgb * w.y + albedoMap.Sample(smp, uz).rgb * w.z;
    float3 orm = ormMap.Sample(smp, ux).rgb * w.x + ormMap.Sample(smp, uy).rgb * w.y + ormMap.Sample(smp, uz).rgb * w.z;
    float3 tx = normalMap.Sample(smp, ux).xyz * 2 - 1, ty = normalMap.Sample(smp, uy).xyz * 2 - 1, tz = normalMap.Sample(smp, uz).xyz * 2 - 1;
    tx = float3(tx.xy + ng.zy, abs(tx.z) * ng.x);
    ty = float3(ty.xy + ng.xz, abs(ty.z) * ng.y);
    tz = float3(tz.xy + ng.xy, abs(tz.z) * ng.z);
    float3 n = normalize(tx.zyx * w.x + ty.xzy * w.y + tz.xyz * w.z);
    float4 texel = tex.Sample(smp, i.uv);
    clip(texel.a * base.a - mparams.w);                 // alpha test: mparams.w is the material's cutoff, 0 for none
    float3 albedo = base.rgb * i.tint.rgb * detail * texel.rgb;
    float rough = clamp(emissive.w + (orm.g - .5) * surf.z, .08, 1), metal = mparams.x, ao = orm.r;
    // A fighter's own maps, over its texture coordinates: a tangent-space normal map (the frame comes from the
    // screen derivatives of position and texture coordinate, so the mesh needs no tangents and skinning none either)
    // and a map of specular strength (r), roughness (g) and mirroring (b).
    float3 bump = normalMap.Sample(smp, i.uv).xyz * 2 - 1;
    float4 shine = ormMap.Sample(smp, i.uv);
    // fine detail (lounge_detail.h) by the kind of surface in the specular map's alpha: 0 skin, .5 cloth, 1 hard
    float2 fineUv = i.uv * surf.y;
    float3 kind = float3(saturate(1 - 2 * shine.a), 1 - abs(2 * shine.a - 1), saturate(2 * shine.a - 1));
    float4 fine = detailMap.Sample(wrapSmp, float3(fineUv, 0)) * kind.x + detailMap.Sample(wrapSmp, float3(fineUv, 1)) * kind.y + detailMap.Sample(wrapSmp, float3(fineUv, 2)) * kind.z;
    float3 p1 = ddx(i.wp), p2 = ddy(i.wp);
    float2 t1 = ddx(i.uv), t2 = ddy(i.uv);
    float3 p2n = cross(p2, ng), p1n = cross(ng, p1);
    float flip = dot(p2n, p1) < 0 ? -1.0 : 1.0;         // either winding, either side of the screen
    float3 tu = (p2n * t1.x + p1n * t2.x) * flip, tv = (p2n * t1.y + p1n * t2.y) * flip;
    float scale = rsqrt(max(max(dot(tu, tu), dot(tv, tv)), 1e-20));
    float3 f0own = float3(.04, .04, .04);
    float sheenOwn = 1;
    if (surf.w > .5) {
        float amount = dot(kind, float3(.15, .45, .45)) * (surf.y > 0 ? 1.0 : 0.0);     // skin is the gentlest
        bump.xy += (fine.xy * 2 - 1) * amount;
        albedo *= 1 + (fine.b - .5) * .5 * amount;
        n = normalize(tu * (scale * bump.x) + tv * (scale * bump.y) + ng * max(bump.z, .05));
        rough = clamp(shine.g + .1 + (fine.a - .5) * .4 * amount, .2, 1); ao = 1;
        f0own = float3(.02, .02, .02) + .16 * shine.r + .25 * shine.b * albedo;
        sheenOwn = saturate(shine.r * 3 + shine.b);
    }
    // wet patches (the set's blue channel, on a floor that mirrors): darker, smooth, almost flat
    float wet = orm.b * saturate(mparams.z);
    albedo *= lerp(1, .5, wet);
    rough = lerp(rough, .05, wet);
    n = normalize(lerp(n, ng, wet * .8));
    float3 diffuse = albedo * (1 - metal), f0 = lerp(f0own, albedo, metal);
    // ambient: the sky's two colours for diffuse, the same gradient along the mirror direction for the sheen
    float nv = saturate(dot(n, v));
    float3 mirror = reflect(-v, n);
    float3 sheen = f0 + (max(1 - rough, f0) - f0) * pow(1 - nv, 5);
    float3 c = lerp(groundColor.rgb, skyColor.rgb, n.y * .5 + .5) * diffuse * ao;
    float3 env = lerp(groundColor.rgb, horizon.rgb * 1.6, saturate(mirror.y * .5 + .5));
    float gloss = 1 - rough * .6;
    if (mparams.z > .5 && mirrorPass.y > .5 && ng.y > .9) {
        // the mirrored scene, looked up at this pixel (flipped: the mirror camera is upright), pushed by the bumps
        float2 ruv = float2(i.pos.x * mirrorPass.z, 1 - i.pos.y * mirrorPass.w) + (n.xz - ng.xz) * .08;
        env = reflMap.SampleLevel(clampSmp, ruv, rough * 6).rgb;
        sheen = max(sheen, .05 + .30 * wet);            // wet stone shows more of the mirror than Fresnel alone gives
        gloss = 1;
    }
    c += env * sheen * ao * gloss * sheenOwn;
    c += Lit(n, v, sunDir.xyz, sunColor.rgb * SunShadow(i.wp, ng), diffuse, f0, rough);
    [loop] for (int k = 0; k < int(params.z); ++k) {
        float3 d = lightPos[k].xyz - i.wp;
        float d2 = dot(d, d);
        float fall = saturate(1 - d2 / (lightPos[k].w * lightPos[k].w));
        c += Lit(n, v, d * rsqrt(d2 + 1e-6), lightColor[k].rgb * (fall * fall / (1 + d2)), diffuse, f0, rough) * lerp(1, ao, .5);
    }
    c += lerp(emissive.rgb + albedo * mparams.y, i.glow.rgb, i.glow.a);   // mparams.y: a picture that lights itself
    c = lerp(c, fog.rgb, 1 - exp(-length(eye.xyz - i.wp) * fog.a));
    return float4(c, base.a * texel.a);
})";
const char kScreenVs[] = R"(
struct O { float4 p : SV_Position; float2 uv : TEXCOORD0; };
O main(uint id : SV_VertexID) { O o; float2 t = float2((id << 1) & 2, id & 2);
    o.p = float4(t * float2(2, -2) + float2(-1, 1), 1, 1); o.uv = t; return o; })";
// Dusk: a warm band along the horizon, strongest towards the sun, deep violet overhead, drifting clouds lit from below.
const char kSkyPs[] = R"(
float Hash(float2 p) { return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
float Noise(float2 p) {
    float2 i = floor(p), f = frac(p);
    f = f * f * (3 - 2 * f);
    return lerp(lerp(Hash(i), Hash(i + float2(1, 0)), f.x), lerp(Hash(i + float2(0, 1)), Hash(i + float2(1, 1)), f.x), f.y);
}
float Clouds(float2 p) {
    float sum = 0, gain = .5;
    for (int k = 0; k < 5; ++k) { sum += Noise(p) * gain; p = p * 2.03 + 17.3; gain *= .5; }
    return sum;
}
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float2 ndc = uv * float2(2, -2) + float2(-1, 1);
    float3 ray = normalize(camForward.xyz + camRight.xyz * ndc.x + camUp.xyz * ndc.y);
    float h = saturate(ray.y);
    float toSun = saturate(dot(normalize(ray.xz + 1e-5), normalize(sunDir.xz + 1e-5)) * .5 + .5);
    float3 c = lerp(horizon.rgb, zenith.rgb, pow(h, .55));
    c = lerp(c, skyGlow.rgb, pow(1 - h, 5) * (.3 + .7 * toSun * toSun));
    float2 cp = ray.xz / (ray.y + .16) * 1.1 + params.x * .003;
    float cover = smoothstep(.46, .74, Clouds(cp)) * smoothstep(.0, .14, ray.y);
    float3 cloud = lerp(float3(.20, .09, .24), skyGlow.rgb * float3(1.0, .75, .9), toSun * toSun * (1 - h * .8));
    c = lerp(c, cloud, cover * .85);
    // far hills all round and one snow peak to the north-west, hazed towards their feet
    float2 dir = normalize(ray.xz + 1e-5);
    float el = ray.y / max(length(ray.xz), 1e-4);
    float off = atan2(ray.x, ray.z) + .5;
    float hills = .03 + .035 * Noise(dir * 3.1 + 4) + .012 * Noise(dir * 11 + 9);
    float crag = (Noise(dir * 26) - .5) * .02 + (Noise(dir * 61) - .5) * .008;
    // a cone with concave flanks and a cut-off top; snow down to a ragged line with tongues in the gullies
    float peak = min(.31 * exp(-abs(off) * 3.4), .27 + crag) + .10 * exp(-(off - .5) * (off - .5) * 20) + crag * 1.6;
    float crest = max(hills, peak);
    float inside = 1 - smoothstep(crest - .003, crest + .003, el);
    float haze = saturate(1 - el / max(crest, .04));
    float lit = saturate(.5 + off * 5 + crag * 25);
    float3 rock = lerp(float3(.09, .06, .17), float3(.26, .12, .20), lit);
    float tongues = (Noise(float2(off * 70, 2)) - .5) * .05 + (Noise(float2(off * 23, 5)) - .5) * .05;
    float snow = smoothstep(.185, .20, el + tongues) * saturate(8 - abs(off) * 20);
    rock = lerp(rock, lerp(float3(.42, .36, .62), float3(1.15, .78, .74), lit), snow);
    rock = lerp(rock, horizon.rgb * .7, haze * haze * .6);
    c = lerp(c, rock, inside);
    c += skyGlow.rgb * pow(saturate(dot(ray, sunDir.xyz)), 48) * 1.5;
    c = lerp(c, fog.rgb, saturate(-ray.y * 6));
    return float4(c, 1);
})";
// Bloom: what is brighter than the scene's lit surfaces, at a quarter of the size, blurred twice each way.
const char kBrightPs[] = R"(
Texture2D hdr : register(t0); SamplerState smp : register(s0);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float2 t = textMatrix[0].xy;
    float3 c = (hdr.SampleLevel(smp, uv + t * float2(-1, -1), 0).rgb + hdr.SampleLevel(smp, uv + t * float2(1, -1), 0).rgb +
                hdr.SampleLevel(smp, uv + t * float2(-1, 1), 0).rgb + hdr.SampleLevel(smp, uv + t * float2(1, 1), 0).rgb) * .25;
    float peak = max(c.r, max(c.g, c.b));
    return float4(min(c, 24) * smoothstep(.75, 2.2, peak), 1);
})";
const char kBlurPs[] = R"(
Texture2D src : register(t0); SamplerState smp : register(s0);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float2 d = textMatrix[0].xy;
    static const float weight[5] = {.227, .194, .122, .054, .016};
    float3 c = src.SampleLevel(smp, uv, 0).rgb * weight[0];
    for (int k = 1; k < 5; ++k) c += (src.SampleLevel(smp, uv + d * k, 0).rgb + src.SampleLevel(smp, uv - d * k, 0).rgb) * weight[k];
    return float4(c, 1);
})";
const char kTonePs[] = R"(
Texture2D hdr : register(t0); Texture2D hud : register(t1); Texture2D glow : register(t2); SamplerState smp : register(s0);
float3 Aces(float3 x) { return saturate((x * (2.51 * x + .03)) / (x * (2.43 * x + .59) + .14)); }
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float3 c = hdr.SampleLevel(smp, uv, 0).rgb + glow.SampleLevel(smp, uv, 0).rgb * skyGlow.w;
    c = Aces(c * horizon.w);
    c = lerp(dot(c, float3(.2126, .7152, .0722)).xxx, c, 1.12);
    float2 centred = uv - .5;
    c *= 1 - dot(centred, centred) * .55;
    c = pow(saturate(c), 1 / 2.2);
    c *= 1 - params.y * .72;
    if (params.w > .5) {
        float bar = max(1 - smoothstep(.13, .17, uv.y), smoothstep(.83, .87, uv.y));
        c *= 1 - .6 * bar * (1 - params.y) * saturate(params.w - 1);
        float4 h = hud.SampleLevel(smp, uv, 0);
        c = c * (1 - h.a) + h.rgb;
    }
    return float4(c, 1);
})";
const char kTextVs[] = R"(
struct VI { float3 p : POSITION; float2 uv : TEXCOORD0; float4 c : COLOR0; };
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 c : COLOR0; };
VO main(VI i) { VO o; o.pos = mul(float4(i.p, 1), textMatrix); o.uv = i.uv; o.c = i.c; return o; })";
const char kTextPs[] = R"(
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 c : COLOR0; };
Texture2D atlas : register(t0); SamplerState smp : register(s0);
float4 main(VO i) : SV_Target { return float4(i.c.rgb, i.c.a * atlas.Sample(smp, i.uv).r); })";

// A match's video on the featured screen: drawn into the scene so that the tone pass gives its own colours back
// (that curve, undone), a little short of full white so that it does not flood the bloom.
const char kVideoPs[] = R"(
struct VO { float4 pos : SV_Position; float2 uv : TEXCOORD0; float4 c : COLOR0; };
Texture2D video : register(t0); SamplerState smp : register(s0);
float4 main(VO i) : SV_Target {
    float3 y = min(pow(saturate(video.Sample(smp, i.uv).rgb), 2.2), .88);
    float3 a = 2.51 - 2.43 * y, b = .03 - .59 * y;
    return float4((sqrt(b * b + .56 * a * y) - b) / (2 * a) / max(horizon.w, .01), 1);
})";
// The same over the whole view, with the overlay on top.
const char kVideoFullPs[] = R"(
Texture2D video : register(t0); Texture2D hud : register(t1); SamplerState smp : register(s0);
float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
    float3 c = video.SampleLevel(smp, uv, 0).rgb;
    if (params.w > .5) { float4 h = hud.SampleLevel(smp, uv, 0); c = c * (1 - h.a) + h.rgb; }
    return float4(c, 1);
})";

struct FrameCB {
    Mat4 viewProj;
    float eye[4], sunDir[4], sunColor[4], skyColor[4], groundColor[4], fog[4];
    float camRight[4], camUp[4], camForward[4], params[4], horizon[4], zenith[4];
    float lightPos[16][4], lightColor[16][4];
    Mat4 sunViewProj;
    float shadowParams[4], pass[4], skyGlow[4];
};
struct MaterialCB { float base[4], emissive[4], mparams[4], surf[4]; };
struct InstanceGpu { float r0[4], r1[4], r2[4], tint[4], glow[4]; };
struct TextVertex { float p[3], uv[2], c[4]; };
struct SkinVertex { lounge_assets::Vertex v; uint8_t joint[4], weight[4]; };
struct BoneCB { lounge_anim::Mat bones[lounge_anim::MaxJoints]; };
static_assert(sizeof(SkinVertex) == 56 && sizeof(BoneCB) == 96 * 48, "skinned vertex and joint buffer layouts");
struct Glyph { float u0, v0, u1, v1, width; };
constexpr int kParticles = 640, kDynamicInstances = MaxAvatars * 16 + 16 + kParticles, kTextVertices = 6 * 4096, kAtlasW = 1024, kAtlasH = 256, kQueries = 4, kShadowSize = 4096;

ComPtr<ID3DBlob> Compile(const char* body, const char* target, const char* name, std::string& error) {
    const std::string text = std::string(kCommon) + body;
    ComPtr<ID3DBlob> code, messages;
    if (FAILED(D3DCompile(text.data(), text.size(), name, nullptr, nullptr, "main", target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &messages))) {
        error = std::string(name) + ": " + (messages ? std::string(static_cast<const char*>(messages->GetBufferPointer()), messages->GetBufferSize()) : "compile failed");
        return nullptr;
    }
    return code;
}
void Set4(float* out, Vec3 v, float w = 0) { out[0] = v.x; out[1] = v.y; out[2] = v.z; out[3] = w; }
float Length3(const float* v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
} // namespace

bool DecodeImages(const lounge_assets::Scene& scene, std::vector<Pixels>& out, std::string& error) {
    out.assign(scene.images.size(), {});
    if (scene.images.empty()) return true;
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (FAILED(hr)) { error = "WIC unavailable (is COM initialised on this thread?)"; return false; }
    for (size_t i = 0; i < scene.images.size(); ++i) {
        const auto& image = scene.images[i];
        if (image.bytes.empty()) continue;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> frame;
        ComPtr<IWICFormatConverter> converter;
        hr = factory->CreateStream(&stream);
        if (SUCCEEDED(hr)) hr = stream->InitializeFromMemory(const_cast<BYTE*>(image.bytes.data()), DWORD(image.bytes.size()));
        if (SUCCEEDED(hr)) hr = factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
        if (SUCCEEDED(hr)) hr = decoder->GetFrame(0, &frame);
        if (SUCCEEDED(hr)) hr = factory->CreateFormatConverter(&converter);
        if (SUCCEEDED(hr)) hr = converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom);
        UINT w = 0, h = 0;
        if (SUCCEEDED(hr)) hr = converter->GetSize(&w, &h);
        if (SUCCEEDED(hr) && (w == 0 || h == 0 || w > 8192 || h > 8192)) hr = E_FAIL;
        if (SUCCEEDED(hr)) {
            out[i].width = w; out[i].height = h;
            out[i].rgba.resize(size_t(w) * h * 4);
            hr = converter->CopyPixels(nullptr, w * 4, UINT(out[i].rgba.size()), out[i].rgba.data());
        }
        if (FAILED(hr)) { error = "cannot decode image " + image.name; return false; }
    }
    return true;
}

struct Renderer::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> sceneVs, screenVs, textVs, shadowVs, skinVs, skinShadowVs;
    ComPtr<ID3D11PixelShader> scenePs, skyPs, tonePs, textPs, brightPs, blurPs, videoPs, videoFullPs;
    ComPtr<ID3D11InputLayout> sceneLayout, textLayout, skinLayout;
    ComPtr<ID3D11Buffer> boneCb;
    ComPtr<ID3D11Buffer> frameCb, materialCb, textCb, vertexBuffer, indexBuffer, instanceBuffer, textBuffer, casterBuffer;
    ComPtr<ID3D11RasterizerState> cullBack, cullNone, shadowRaster;
    ComPtr<ID3D11DepthStencilState> depthWrite, depthRead, depthOff;
    ComPtr<ID3D11BlendState> opaque, alpha, additive;
    ComPtr<ID3D11SamplerState> wrapSampler, clampSampler, shadowSampler;
    ComPtr<ID3D11SamplerState> edgeSampler[4];        // a fighter's texture: bit 0 clamps across, bit 1 down
    ComPtr<ID3D11Texture2D> colorTex, depthTex, resolveTex;
    ComPtr<ID3D11RenderTargetView> colorRtv, reflRtv, bloomRtv[2];
    ComPtr<ID3D11DepthStencilView> reflDsv;
    ComPtr<ID3D11ShaderResourceView> reflSrv, bloomSrv[2];
    uint32_t reflW = 0, reflH = 0, bloomW = 0, bloomH = 0;
    ComPtr<ID3D11DepthStencilView> depthDsv, shadowDsv;
    ComPtr<ID3D11ShaderResourceView> resolveSrv, whiteSrv, atlasSrv, flatNormalSrv, neutralOrmSrv, shadowSrv, detailSrv;
    std::vector<ComPtr<ID3D11ShaderResourceView>> textures;
    ComPtr<ID3D11Query> disjoint[kQueries], begin[kQueries], end[kQueries];
    bool queryBusy[kQueries] = {};
    int queryNext = 0;
    uint32_t width = 0, height = 0, samples = 1;
    uint64_t sceneTextureBytes = 0, targetBytes = 0;

    struct StaticInstance { InstanceGpu gpu; float center[3], radius; int mesh, cabinet; lounge_assets::Part part; };
    struct Batch { int mesh; uint32_t first, count; };
    std::vector<int> bannerArt;                      // images shown in turn on the banners, and each one's cloth colour
    std::vector<std::array<float, 3>> bannerTint;
    std::vector<lounge_assets::Mesh> meshes;
    std::vector<lounge_assets::Material> materials;
    std::vector<StaticInstance> statics;
    std::vector<InstanceGpu> visible;       // sized once in SetScene
    std::vector<Batch> batches, mirrorBatches, casters;
    struct Fighter {
        std::string code;
        ComPtr<ID3D11Buffer> vb, ib;
        std::vector<lounge_assets::Mesh> meshes;
        std::vector<lounge_assets::Material> materials;
        std::vector<ComPtr<ID3D11ShaderResourceView>> textures;
        lounge_anim::Skeleton skeleton;
        uint64_t bytes = 0, used = 0;
    };
    std::vector<Fighter> fighters;
    uint64_t fighterClock = 0;
    struct AvatarDraw { int fighter; uint32_t instance; BoneCB bones; };
    std::vector<AvatarDraw> avatarDraws;
    int FindFighter(const char* code) const {
        for (size_t i = 0; i < fighters.size(); ++i) if (fighters[i].code == code) return int(i);
        return -1;
    }    // casters: every opaque static, for the sun's shadow map
    float sceneCenter[3] = {}, sceneRadius = 1;
    std::vector<TextVertex> text;
    uint32_t textCount = 0;
    lounge_level::LevelData level;
    int cubeMesh = -1;
    bool ready = false;
    Glyph glyphs[96] = {};
    float glyphHeight = 1;
    float glowUv[4] = {}, whiteUv[2] = {};
    Stats stats;
    LARGE_INTEGER frequency{}, lastFrame{};
    float intervals[120] = {};
    int intervalNext = 0;

    bool Atlas(std::string& error);
    bool Targets(uint32_t w, uint32_t h);
    void AddText(const char* s, Vec3 origin, Vec3 right, Vec3 up, float height, const float color[4], bool centered = true);
    void AddQuad(Vec3 origin, Vec3 right, Vec3 up, float u0, float v0, float u1, float v1, const float color[4]);
    float TextWidth(const char* s, float height) const;
    void AddBox(uint32_t& n, Vec3 position, float yaw, Vec3 local, Vec3 size, const float color[3], float glow = .12f);
};

// The glyph atlas: printable ASCII, a soft disc for light glows and a white block for solid quads. Drawn once with GDI.
bool Renderer::Impl::Atlas(std::string& error) {
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = kAtlasW; info.bmiHeader.biHeight = -kAtlasH;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bitmap = dc ? CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    HFONT font = CreateFontW(-40, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY, DEFAULT_PITCH, ui::TextFont());
    if (!dc || !bitmap || !font) {
        if (font) DeleteObject(font);
        if (bitmap) DeleteObject(bitmap);
        if (dc) DeleteDC(dc);
        error = "glyph atlas: GDI unavailable";
        return false;
    }
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap), oldFont = SelectObject(dc, font);
    std::memset(bits, 0, size_t(kAtlasW) * kAtlasH * 4);
    SetBkMode(dc, TRANSPARENT); SetTextColor(dc, RGB(255, 255, 255));
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    glyphHeight = float(tm.tmHeight);
    int x = 2, y = 2;
    for (int ch = 32; ch < 127; ++ch) {
        const wchar_t w = wchar_t(ch);
        SIZE size{};
        GetTextExtentPoint32W(dc, &w, 1, &size);
        if (x + size.cx + 4 > kAtlasW) { x = 2; y += tm.tmHeight + 4; }
        TextOutW(dc, x, y, &w, 1);
        glyphs[ch - 32] = {float(x) / kAtlasW, float(y) / kAtlasH, float(x + size.cx) / kAtlasW, float(y + tm.tmHeight) / kAtlasH, float(size.cx)};
        x += size.cx + 4;
    }
    GdiFlush();
    std::vector<uint8_t> alpha(size_t(kAtlasW) * kAtlasH);
    const auto* source = static_cast<const uint32_t*>(bits);
    for (size_t i = 0; i < alpha.size(); ++i) alpha[i] = uint8_t((source[i] >> 16) & 0xFF);
    SelectObject(dc, oldBitmap); SelectObject(dc, oldFont);
    DeleteObject(font); DeleteObject(bitmap); DeleteDC(dc);
    const int gy = kAtlasH - 68, gx = 4, wx = 80;            // bottom-left: glow disc 64x64, then an 8x8 white block
    if (y + tm.tmHeight + 4 > gy) { error = "glyph atlas: glyphs do not fit"; return false; }
    for (int j = 0; j < 64; ++j) for (int i = 0; i < 64; ++i) {
        const float dx = (i + .5f) / 32 - 1, dy = (j + .5f) / 32 - 1;
        const float f = (std::max)(0.0f, 1 - std::sqrt(dx * dx + dy * dy));
        alpha[size_t(gy + j) * kAtlasW + gx + i] = uint8_t(255 * f * f);
    }
    for (int j = 0; j < 8; ++j) for (int i = 0; i < 8; ++i) alpha[size_t(gy + j) * kAtlasW + wx + i] = 255;
    glowUv[0] = float(gx) / kAtlasW; glowUv[1] = float(gy) / kAtlasH; glowUv[2] = float(gx + 64) / kAtlasW; glowUv[3] = float(gy + 64) / kAtlasH;
    whiteUv[0] = float(wx + 4) / kAtlasW; whiteUv[1] = float(gy + 4) / kAtlasH;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = kAtlasW; d.Height = kAtlasH; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R8_UNORM; d.Usage = D3D11_USAGE_IMMUTABLE; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{alpha.data(), kAtlasW, 0};
    ComPtr<ID3D11Texture2D> texture;
    if (FAILED(device->CreateTexture2D(&d, &init, &texture)) || FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &atlasSrv))) {
        error = "glyph atlas: texture creation failed";
        return false;
    }
    return true;
}

bool Renderer::Impl::Targets(uint32_t w, uint32_t h) {
    if (w == width && h == height && colorRtv) return true;
    colorTex.Reset(); depthTex.Reset(); resolveTex.Reset(); colorRtv.Reset(); depthDsv.Reset(); resolveSrv.Reset();
    reflRtv.Reset(); reflDsv.Reset(); reflSrv.Reset();
    for (int i = 0; i < 2; ++i) { bloomRtv[i].Reset(); bloomSrv[i].Reset(); }
    width = height = 0;
    UINT quality = 0;
    samples = SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_R16G16B16A16_FLOAT, 4, &quality)) && quality > 0 ? 4 : 1;
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = samples;
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &colorTex)) || FAILED(device->CreateRenderTargetView(colorTex.Get(), nullptr, &colorRtv))) return false;
    d.Format = DXGI_FORMAT_D32_FLOAT; d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &depthTex)) || FAILED(device->CreateDepthStencilView(depthTex.Get(), nullptr, &depthDsv))) return false;
    d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &resolveTex)) || FAILED(device->CreateShaderResourceView(resolveTex.Get(), nullptr, &resolveSrv))) return false;
    // the floor's mirror image: half size, with mips (rough stone reads a blurred level), and its depth
    reflW = (std::max)(w / 2, 4u); reflH = (std::max)(h / 2, 4u);
    ComPtr<ID3D11Texture2D> texture;
    d.Width = reflW; d.Height = reflH; d.MipLevels = 0;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &texture)) || FAILED(device->CreateRenderTargetView(texture.Get(), nullptr, &reflRtv)) ||
        FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &reflSrv))) return false;
    d.MipLevels = 1; d.MiscFlags = 0; d.Format = DXGI_FORMAT_D32_FLOAT; d.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    texture.Reset();
    if (FAILED(device->CreateTexture2D(&d, nullptr, &texture)) || FAILED(device->CreateDepthStencilView(texture.Get(), nullptr, &reflDsv))) return false;
    // bloom: two quarter-size targets
    bloomW = (std::max)(w / 4, 4u); bloomH = (std::max)(h / 4, 4u);
    d.Width = bloomW; d.Height = bloomH; d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    for (int i = 0; i < 2; ++i) {
        texture.Reset();
        if (FAILED(device->CreateTexture2D(&d, nullptr, &texture)) || FAILED(device->CreateRenderTargetView(texture.Get(), nullptr, &bloomRtv[i])) ||
            FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &bloomSrv[i]))) return false;
    }
    width = w; height = h;
    targetBytes = uint64_t(w) * h * (8 * samples + 4 * samples + 8) + uint64_t(reflW) * reflH * (8 * 4 / 3 + 4) + uint64_t(bloomW) * bloomH * 16;
    return true;
}

float Renderer::Impl::TextWidth(const char* s, float height) const {
    float total = 0;
    for (; *s; ++s) total += glyphs[(*s >= 32 && *s < 127 ? *s : '?') - 32].width;
    return total * height / glyphHeight;
}
void Renderer::Impl::AddQuad(Vec3 o, Vec3 right, Vec3 up, float u0, float v0, float u1, float v1, const float color[4]) {
    if (textCount + 6 > uint32_t(kTextVertices)) return;
    const Vec3 corner[4] = {o, o + right, o + right + up, o + up};          // bottom-left, bottom-right, top-right, top-left
    const float uv[4][2] = {{u0, v1}, {u1, v1}, {u1, v0}, {u0, v0}};
    for (int index : {0, 3, 2, 0, 2, 1}) {
        TextVertex& v = text[textCount++];
        v.p[0] = corner[index].x; v.p[1] = corner[index].y; v.p[2] = corner[index].z;
        v.uv[0] = uv[index][0]; v.uv[1] = uv[index][1];
        std::memcpy(v.c, color, sizeof(v.c));
    }
}
// origin: the centre of the line (or its left end), on the bottom of the glyph cell.
void Renderer::Impl::AddText(const char* s, Vec3 origin, Vec3 right, Vec3 up, float height, const float color[4], bool centered) {
    const float scale = height / glyphHeight;
    float x = centered ? -TextWidth(s, height) / 2 : 0;
    for (; *s; ++s) {
        const Glyph& g = glyphs[(*s >= 32 && *s < 127 ? *s : '?') - 32];
        if (*s != ' ') AddQuad(origin + right * x, right * (g.width * scale), up * height, g.u0, g.v0, g.u1, g.v1, color);
        x += g.width * scale;
    }
}
void Renderer::Impl::AddBox(uint32_t& n, Vec3 position, float yaw, Vec3 local, Vec3 size, const float color[3], float glow) {
    if (n >= visible.size()) return;
    const Vec3 forward = lounge_level::Forward(yaw), right{forward.z, 0, -forward.x};
    const Vec3 o = position + right * local.x + Vec3{0, local.y, 0} + forward * local.z;
    InstanceGpu& g = visible[n++];
    const Vec3 x = right * size.x, y{0, size.y, 0}, z = forward * size.z;
    Set4(g.r0, {x.x, y.x, z.x}, o.x); Set4(g.r1, {x.y, y.y, z.y}, o.y); Set4(g.r2, {x.z, y.z, z.z}, o.z);
    g.tint[0] = color[0]; g.tint[1] = color[1]; g.tint[2] = color[2]; g.tint[3] = 1;
    g.glow[0] = color[0] * glow; g.glow[1] = color[1] * glow; g.glow[2] = color[2] * glow; g.glow[3] = 1;
}

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {}
Renderer::~Renderer() = default;
bool Renderer::Ready() const { return impl_->ready; }
const Stats& Renderer::LastStats() const { return impl_->stats; }
void Renderer::Shutdown() { impl_ = std::make_unique<Impl>(); }

bool Renderer::Init(ID3D11Device* device, ID3D11DeviceContext* context, std::string& error) {
    Shutdown();
    Impl& r = *impl_;
    r.device = device; r.context = context;
    QueryPerformanceFrequency(&r.frequency);
    auto sceneVs = Compile(kSceneVs, "vs_5_0", "lounge scene vs", error);
    auto scenePs = Compile(kScenePs, "ps_5_0", "lounge scene ps", error);
    auto screenVs = Compile(kScreenVs, "vs_5_0", "lounge screen vs", error);
    auto skyPs = Compile(kSkyPs, "ps_5_0", "lounge sky ps", error);
    auto tonePs = Compile(kTonePs, "ps_5_0", "lounge tone ps", error);
    auto textVs = Compile(kTextVs, "vs_5_0", "lounge text vs", error);
    auto textPs = Compile(kTextPs, "ps_5_0", "lounge text ps", error);
    auto shadowVs = Compile(kShadowVs, "vs_5_0", "lounge shadow vs", error);
    auto skinVs = Compile(kSkinVs, "vs_5_0", "lounge skin vs", error);
    auto skinShadowVs = Compile(kSkinShadowVs, "vs_5_0", "lounge skin shadow vs", error);
    auto brightPs = Compile(kBrightPs, "ps_5_0", "lounge bloom bright ps", error);
    auto blurPs = Compile(kBlurPs, "ps_5_0", "lounge bloom blur ps", error);
    auto videoPs = Compile(kVideoPs, "ps_5_0", "lounge video ps", error);
    auto videoFullPs = Compile(kVideoFullPs, "ps_5_0", "lounge full video ps", error);
    if (!videoPs || !videoFullPs) { Shutdown(); return false; }
    if (!sceneVs || !scenePs || !screenVs || !skyPs || !tonePs || !textVs || !textPs || !shadowVs || !brightPs || !blurPs || !skinVs || !skinShadowVs) { Shutdown(); return false; }
    HRESULT hr = device->CreateVertexShader(sceneVs->GetBufferPointer(), sceneVs->GetBufferSize(), nullptr, &r.sceneVs);
    if (SUCCEEDED(hr)) hr = device->CreateVertexShader(shadowVs->GetBufferPointer(), shadowVs->GetBufferSize(), nullptr, &r.shadowVs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(brightPs->GetBufferPointer(), brightPs->GetBufferSize(), nullptr, &r.brightPs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(videoPs->GetBufferPointer(), videoPs->GetBufferSize(), nullptr, &r.videoPs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(videoFullPs->GetBufferPointer(), videoFullPs->GetBufferSize(), nullptr, &r.videoFullPs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(blurPs->GetBufferPointer(), blurPs->GetBufferSize(), nullptr, &r.blurPs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(scenePs->GetBufferPointer(), scenePs->GetBufferSize(), nullptr, &r.scenePs);
    if (SUCCEEDED(hr)) hr = device->CreateVertexShader(screenVs->GetBufferPointer(), screenVs->GetBufferSize(), nullptr, &r.screenVs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(skyPs->GetBufferPointer(), skyPs->GetBufferSize(), nullptr, &r.skyPs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(tonePs->GetBufferPointer(), tonePs->GetBufferSize(), nullptr, &r.tonePs);
    if (SUCCEEDED(hr)) hr = device->CreateVertexShader(textVs->GetBufferPointer(), textVs->GetBufferSize(), nullptr, &r.textVs);
    if (SUCCEEDED(hr)) hr = device->CreatePixelShader(textPs->GetBufferPointer(), textPs->GetBufferSize(), nullptr, &r.textPs);
    const D3D11_INPUT_ELEMENT_DESC scene[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TANGENT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 40, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"IROW", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"IROW", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"IROW", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"ITINT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"IGLOW", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64, D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    if (SUCCEEDED(hr)) hr = device->CreateInputLayout(scene, 9, sceneVs->GetBufferPointer(), sceneVs->GetBufferSize(), &r.sceneLayout);
    const D3D11_INPUT_ELEMENT_DESC skin[] = {
        scene[0], scene[1], scene[2], scene[3],
        {"BLENDINDICES", 0, DXGI_FORMAT_R8G8B8A8_UINT, 0, 48, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"BLENDWEIGHT", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 52, D3D11_INPUT_PER_VERTEX_DATA, 0},
        scene[4], scene[5], scene[6], scene[7], scene[8],
    };
    if (SUCCEEDED(hr)) hr = device->CreateVertexShader(skinVs->GetBufferPointer(), skinVs->GetBufferSize(), nullptr, &r.skinVs);
    if (SUCCEEDED(hr)) hr = device->CreateVertexShader(skinShadowVs->GetBufferPointer(), skinShadowVs->GetBufferSize(), nullptr, &r.skinShadowVs);
    if (SUCCEEDED(hr)) hr = device->CreateInputLayout(skin, 11, skinVs->GetBufferPointer(), skinVs->GetBufferSize(), &r.skinLayout);
    const D3D11_INPUT_ELEMENT_DESC textLayout[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
    };
    if (SUCCEEDED(hr)) hr = device->CreateInputLayout(textLayout, 3, textVs->GetBufferPointer(), textVs->GetBufferSize(), &r.textLayout);
    auto dynamic = [&](UINT bytes, UINT bind, ComPtr<ID3D11Buffer>& out) {
        D3D11_BUFFER_DESC b{};
        b.ByteWidth = bytes; b.Usage = D3D11_USAGE_DYNAMIC; b.BindFlags = bind; b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        return device->CreateBuffer(&b, nullptr, &out);
    };
    if (SUCCEEDED(hr)) hr = dynamic(sizeof(FrameCB), D3D11_BIND_CONSTANT_BUFFER, r.frameCb);
    if (SUCCEEDED(hr)) hr = dynamic(sizeof(MaterialCB), D3D11_BIND_CONSTANT_BUFFER, r.materialCb);
    if (SUCCEEDED(hr)) hr = dynamic(sizeof(BoneCB), D3D11_BIND_CONSTANT_BUFFER, r.boneCb);
    if (SUCCEEDED(hr)) hr = dynamic(sizeof(Mat4), D3D11_BIND_CONSTANT_BUFFER, r.textCb);
    if (SUCCEEDED(hr)) hr = dynamic(sizeof(TextVertex) * kTextVertices, D3D11_BIND_VERTEX_BUFFER, r.textBuffer);
    r.text.resize(kTextVertices);
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_BACK; rs.FrontCounterClockwise = FALSE;
    rs.DepthClipEnable = TRUE; rs.MultisampleEnable = TRUE;
    if (SUCCEEDED(hr)) hr = device->CreateRasterizerState(&rs, &r.cullBack);
    rs.CullMode = D3D11_CULL_NONE;
    if (SUCCEEDED(hr)) hr = device->CreateRasterizerState(&rs, &r.cullNone);
    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable = TRUE; ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL; ds.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
    if (SUCCEEDED(hr)) hr = device->CreateDepthStencilState(&ds, &r.depthWrite);
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    if (SUCCEEDED(hr)) hr = device->CreateDepthStencilState(&ds, &r.depthRead);
    ds.DepthEnable = FALSE;
    if (SUCCEEDED(hr)) hr = device->CreateDepthStencilState(&ds, &r.depthOff);
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    bd.RenderTarget[0].SrcBlend = bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlend = bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
    bd.RenderTarget[0].BlendOp = bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    if (SUCCEEDED(hr)) hr = device->CreateBlendState(&bd, &r.opaque);
    bd.RenderTarget[0].BlendEnable = TRUE;
    bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA; bd.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE; bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    if (SUCCEEDED(hr)) hr = device->CreateBlendState(&bd, &r.alpha);
    bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    if (SUCCEEDED(hr)) hr = device->CreateBlendState(&bd, &r.additive);
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_ANISOTROPIC; sd.MaxAnisotropy = 8;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sd.MaxLOD = D3D11_FLOAT32_MAX; sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (SUCCEEDED(hr)) hr = device->CreateSamplerState(&sd, &r.wrapSampler);
    for (int k = 0; k < 4 && SUCCEEDED(hr); ++k) {
        sd.AddressU = k & 1 ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
        sd.AddressV = k & 2 ? D3D11_TEXTURE_ADDRESS_CLAMP : D3D11_TEXTURE_ADDRESS_WRAP;
        hr = device->CreateSamplerState(&sd, &r.edgeSampler[k]);
    }
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.MaxAnisotropy = 1;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (SUCCEEDED(hr)) hr = device->CreateSamplerState(&sd, &r.clampSampler);
    const uint32_t white = 0xFFFFFFFFu;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{&white, 4, 0};
    ComPtr<ID3D11Texture2D> whiteTex;
    if (SUCCEEDED(hr)) hr = device->CreateTexture2D(&td, &init, &whiteTex);
    if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(whiteTex.Get(), nullptr, &r.whiteSrv);
    // what a material without a texture set samples: a normal straight out, full occlusion value, neutral roughness
    const uint32_t flatNormal = 0xFFFF8080u, neutralOrm = 0xFF0080FFu;
    ComPtr<ID3D11Texture2D> flatTex, ormTex;
    init.pSysMem = &flatNormal;
    if (SUCCEEDED(hr)) hr = device->CreateTexture2D(&td, &init, &flatTex);
    if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(flatTex.Get(), nullptr, &r.flatNormalSrv);
    init.pSysMem = &neutralOrm;
    if (SUCCEEDED(hr)) hr = device->CreateTexture2D(&td, &init, &ormTex);
    if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(ormTex.Get(), nullptr, &r.neutralOrmSrv);
    {   // the fighters' fine detail: one slice a kind, with mip levels
        D3D11_TEXTURE2D_DESC dd{};
        dd.Width = dd.Height = lounge_detail::Size; dd.MipLevels = 0; dd.ArraySize = lounge_detail::Kinds; dd.SampleDesc.Count = 1;
        dd.Format = DXGI_FORMAT_R8G8B8A8_UNORM; dd.Usage = D3D11_USAGE_DEFAULT;
        dd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; dd.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> detailTex;
        if (SUCCEEDED(hr)) hr = device->CreateTexture2D(&dd, nullptr, &detailTex);
        if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(detailTex.Get(), nullptr, &r.detailSrv);
        if (SUCCEEDED(hr)) {
            detailTex->GetDesc(&dd);
            for (int kind = 0; kind < lounge_detail::Kinds; ++kind) {
                const std::vector<uint8_t> picture = lounge_detail::Picture(lounge_detail::Kind(kind));
                r.context->UpdateSubresource(detailTex.Get(), D3D11CalcSubresource(0, UINT(kind), dd.MipLevels), nullptr, picture.data(), lounge_detail::Size * 4, 0);
            }
            r.context->GenerateMips(r.detailSrv.Get());
        }
    }
    // the sun's shadow map: one orthographic view of the whole courtyard
    {
        D3D11_TEXTURE2D_DESC sm{};
        sm.Width = sm.Height = kShadowSize; sm.MipLevels = sm.ArraySize = sm.SampleDesc.Count = 1;
        sm.Format = DXGI_FORMAT_R16_TYPELESS; sm.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> shadowTex;
        D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
        dv.Format = DXGI_FORMAT_D16_UNORM; dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
        sv.Format = DXGI_FORMAT_R16_UNORM; sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels = 1;
        if (SUCCEEDED(hr)) hr = device->CreateTexture2D(&sm, nullptr, &shadowTex);
        if (SUCCEEDED(hr)) hr = device->CreateDepthStencilView(shadowTex.Get(), &dv, &r.shadowDsv);
        if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(shadowTex.Get(), &sv, &r.shadowSrv);
        D3D11_SAMPLER_DESC cmp{};
        cmp.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        cmp.AddressU = cmp.AddressV = cmp.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        cmp.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; cmp.MaxLOD = D3D11_FLOAT32_MAX;
        if (SUCCEEDED(hr)) hr = device->CreateSamplerState(&cmp, &r.shadowSampler);
        D3D11_RASTERIZER_DESC sr{};
        sr.FillMode = D3D11_FILL_SOLID; sr.CullMode = D3D11_CULL_NONE; sr.DepthClipEnable = TRUE;
        sr.DepthBias = 24; sr.SlopeScaledDepthBias = 2.5f;
        if (SUCCEEDED(hr)) hr = device->CreateRasterizerState(&sr, &r.shadowRaster);
    }
    for (int i = 0; i < kQueries && SUCCEEDED(hr); ++i) {
        D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT, 0};
        hr = device->CreateQuery(&q, &r.disjoint[i]);
        q.Query = D3D11_QUERY_TIMESTAMP;
        if (SUCCEEDED(hr)) hr = device->CreateQuery(&q, &r.begin[i]);
        if (SUCCEEDED(hr)) hr = device->CreateQuery(&q, &r.end[i]);
    }
    if (FAILED(hr)) {
        char text[64];
        std::snprintf(text, sizeof(text), "D3D11 object creation failed (%08X)", unsigned(hr));
        error = text;
        Shutdown();
        return false;
    }
    if (!r.Atlas(error)) { Shutdown(); return false; }
    return true;
}

bool Renderer::SetScene(const lounge_assets::Scene& scene, const std::vector<Pixels>& images, std::string& error) {
    Impl& r = *impl_;
    r.ready = false;
    if (!r.device) { error = "renderer not initialised"; return false; }
    // geometry, with a unit cube appended for avatars and other dynamic boxes
    std::vector<lounge_assets::Vertex> vertices = scene.vertices;
    std::vector<uint32_t> indices = scene.indices;
    r.meshes = scene.meshes;
    r.materials = scene.materials;
    // the banners' pictures and, for each, the colour of its frame: its edge's strongly coloured pixels, as a cloth
    r.bannerArt.clear(); r.bannerTint.clear();
    for (int index : scene.bannerArt) {
        if (index < 0 || size_t(index) >= images.size()) continue;
        const Pixels& p = images[size_t(index)];
        double sum[3] = {0, 0, 0};
        const uint32_t bandX = (std::max)(p.width / 10, 1u), bandY = (std::max)(p.height / 20, 1u);
        for (uint32_t y = 0; y < p.height; ++y) {
            for (uint32_t x = 0; x < p.width; ++x) {
                if (x >= bandX && x + bandX < p.width && y >= bandY && y + bandY < p.height) continue;
                const uint8_t* q = &p.rgba[(size_t(y) * p.width + x) * 4];
                const int high = (std::max)({q[0], q[1], q[2]}), low = (std::min)({q[0], q[1], q[2]});
                if (q[3] < 128 || high - low < 70) continue;
                for (int k = 0; k < 3; ++k) sum[k] += std::pow(q[k] / 255.0, 2.2);
            }
        }
        const double most = (std::max)({sum[0], sum[1], sum[2]});
        std::array<float, 3> tint = {.58f, .035f, .055f};
        if (most > 0) for (int k = 0; k < 3; ++k) tint[size_t(k)] = float((std::max)(sum[k] / most * .5, .03));
        r.bannerArt.push_back(index);
        r.bannerTint.push_back(tint);
    }
    lounge_assets::Mesh cube;
    cube.name = "dynamic_cube";
    cube.firstVertex = uint32_t(vertices.size()); cube.firstIndex = uint32_t(indices.size());
    cube.material = int(r.materials.size());
    lounge_assets::Material paint;
    paint.name = "dynamic"; paint.roughness = .6f;
    r.materials.push_back(paint);
    const float faces[6][3][3] = {   // normal, u axis, v axis with cross(u, v) = normal (left-handed, clockwise front)
        {{0, 0, -1}, {0, 1, 0}, {1, 0, 0}}, {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}, {{-1, 0, 0}, {0, 0, 1}, {0, 1, 0}},
        {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {{0, 1, 0}, {0, 0, 1}, {1, 0, 0}}, {{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}};
    for (const auto& f : faces) {
        const uint32_t first = uint32_t(vertices.size()) - cube.firstVertex;
        for (int corner = 0; corner < 4; ++corner) {
            const float u = corner == 1 || corner == 2 ? .5f : -.5f, v = corner >= 2 ? .5f : -.5f;
            lounge_assets::Vertex vertex{};
            for (int k = 0; k < 3; ++k) { vertex.position[k] = f[0][k] * .5f + f[1][k] * u + f[2][k] * v; vertex.normal[k] = f[0][k]; vertex.tangent[k] = f[1][k]; }
            vertex.tangent[3] = 1;
            vertices.push_back(vertex);
        }
        for (uint32_t index : {0u, 1u, 2u, 0u, 2u, 3u}) indices.push_back(first + index);
    }
    cube.vertexCount = 24; cube.indexCount = 36; cube.radius = .87f;
    r.cubeMesh = int(r.meshes.size());
    r.meshes.push_back(cube);
    D3D11_BUFFER_DESC b{};
    b.Usage = D3D11_USAGE_IMMUTABLE;
    b.ByteWidth = UINT(vertices.size() * sizeof(lounge_assets::Vertex)); b.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init{vertices.data(), 0, 0};
    HRESULT hr = r.device->CreateBuffer(&b, &init, r.vertexBuffer.ReleaseAndGetAddressOf());
    b.ByteWidth = UINT(indices.size() * 4); b.BindFlags = D3D11_BIND_INDEX_BUFFER;
    init.pSysMem = indices.data();
    if (SUCCEEDED(hr)) hr = r.device->CreateBuffer(&b, &init, r.indexBuffer.ReleaseAndGetAddressOf());
    const size_t capacity = scene.instances.size() * 2 + kDynamicInstances;      // each static once for the camera, once for the mirror
    b = {};
    b.ByteWidth = UINT(capacity * sizeof(InstanceGpu)); b.Usage = D3D11_USAGE_DYNAMIC;
    b.BindFlags = D3D11_BIND_VERTEX_BUFFER; b.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (SUCCEEDED(hr)) hr = r.device->CreateBuffer(&b, nullptr, r.instanceBuffer.ReleaseAndGetAddressOf());
    if (FAILED(hr)) { error = "lounge geometry buffers failed"; return false; }
    r.stats.bufferBytes = vertices.size() * sizeof(lounge_assets::Vertex) + indices.size() * 4 + capacity * sizeof(InstanceGpu) + sizeof(TextVertex) * kTextVertices;
    r.visible.assign(capacity, {});
    r.batches.assign(r.meshes.size() + 1, {});
    r.mirrorBatches.assign(r.meshes.size() + 1, {});
    r.statics.clear();
    r.casters.clear();
    r.statics.reserve(scene.instances.size());
    for (const auto& in : scene.instances) {
        Impl::StaticInstance s{};
        Set4(s.gpu.r0, {in.axisX[0], in.axisY[0], in.axisZ[0]}, in.origin[0]);
        Set4(s.gpu.r1, {in.axisX[1], in.axisY[1], in.axisZ[1]}, in.origin[1]);
        Set4(s.gpu.r2, {in.axisX[2], in.axisY[2], in.axisZ[2]}, in.origin[2]);
        s.gpu.tint[0] = s.gpu.tint[1] = s.gpu.tint[2] = s.gpu.tint[3] = 1;
        const auto& mesh = scene.meshes[size_t(in.mesh)];
        for (int k = 0; k < 3; ++k)
            s.center[k] = in.origin[k] + in.axisX[k] * mesh.center[0] + in.axisY[k] * mesh.center[1] + in.axisZ[k] * mesh.center[2];
        s.radius = mesh.radius * (std::max)(Length3(in.axisX), (std::max)(Length3(in.axisY), Length3(in.axisZ)));
        s.mesh = in.mesh; s.cabinet = in.cabinet; s.part = in.part;
        r.statics.push_back(s);
    }
    // shadow casters: every static in one immutable buffer (the camera's culling does not apply to the sun), and the
    // sphere the sun's view has to cover
    {
        std::vector<InstanceGpu> all;
        all.reserve(r.statics.size());
        float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
        for (const auto& st : r.statics) {
            for (int k = 0; k < 3; ++k) { lo[k] = (std::min)(lo[k], st.center[k] - st.radius); hi[k] = (std::max)(hi[k], st.center[k] + st.radius); }
            const auto& material = r.materials[size_t(r.meshes[size_t(st.mesh)].material)];
            if (material.blend) continue;
            if (r.casters.empty() || r.casters.back().mesh != st.mesh) r.casters.push_back({st.mesh, uint32_t(all.size()), 0});
            ++r.casters.back().count;
            all.push_back(st.gpu);
        }
        float radius2 = 1;
        if (!r.statics.empty()) {
            radius2 = 0;
            for (int k = 0; k < 3; ++k) { r.sceneCenter[k] = (lo[k] + hi[k]) / 2; radius2 += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4; }
        }
        r.sceneRadius = std::sqrt(radius2);
        r.casterBuffer.Reset();
        if (!all.empty()) {
            D3D11_BUFFER_DESC cb{};
            cb.ByteWidth = UINT(all.size() * sizeof(InstanceGpu)); cb.Usage = D3D11_USAGE_IMMUTABLE; cb.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA data{all.data(), 0, 0};
            if (FAILED(r.device->CreateBuffer(&cb, &data, &r.casterBuffer))) { error = "lounge shadow caster buffer failed"; return false; }
        }
    }
    // textures: sRGB with a full mip chain
    r.textures.clear();
    r.sceneTextureBytes = 0;
    for (size_t i = 0; i < scene.images.size(); ++i) {
        ComPtr<ID3D11ShaderResourceView> srv;
        if (i < images.size() && !images[i].rgba.empty()) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = images[i].width; d.Height = images[i].height; d.MipLevels = 0; d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = scene.images[i].linear ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            ComPtr<ID3D11Texture2D> texture;
            if (FAILED(r.device->CreateTexture2D(&d, nullptr, &texture)) || FAILED(r.device->CreateShaderResourceView(texture.Get(), nullptr, &srv))) {
                error = "lounge texture " + scene.images[i].name + " failed";
                return false;
            }
            r.context->UpdateSubresource(texture.Get(), 0, nullptr, images[i].rgba.data(), images[i].width * 4, 0);
            r.context->GenerateMips(srv.Get());
            r.sceneTextureBytes += uint64_t(images[i].width) * images[i].height * 4 * 4 / 3;
        }
        r.textures.push_back(srv);
    }
    r.level = scene.level;
    r.ready = true;
    return true;
}

bool Renderer::HasFighter(const char* code) const { return impl_->FindFighter(code) >= 0; }

bool Renderer::SetFighter(const char* code, const lounge_assets::Scene& scene, const std::vector<Pixels>& images, std::string& error) {
    Impl& r = *impl_;
    if (!r.device || !code || !*code) { error = "renderer not initialised"; return false; }
    if (scene.vertices.empty() || scene.indices.empty()) { error = std::string("fighter ") + code + " has no geometry"; return false; }
    Impl::Fighter f;
    f.code = code;
    f.meshes = scene.meshes; f.materials = scene.materials;
    if (scene.skin.size() != scene.vertices.size() || scene.joints.size() < size_t(lounge_anim::MainJoints) || scene.joints.size() > size_t(lounge_anim::MaxJoints)) {
        error = std::string("fighter ") + code + ": not a skinned model (an older file? build it again with avatars.py)";
        return false;
    }
    f.skeleton.count = int(scene.joints.size());
    for (int j = 0; j < f.skeleton.count; ++j) {
        const auto& joint = scene.joints[size_t(j)];
        uint8_t kind = lounge_anim::Main;
        if (j >= lounge_anim::MainJoints) {                  // the kind is the start of the joint's name
            kind = !joint.name.rfind("hang", 0) ? lounge_anim::Hang : !joint.name.rfind("skirt", 0) ? lounge_anim::Skirt
                 : !joint.name.rfind("finger", 0) ? lounge_anim::Finger : !joint.name.rfind("lid", 0) ? lounge_anim::Lid
                 : !joint.name.rfind("stiff", 0) ? lounge_anim::Stiff : lounge_anim::Main;
        }
        if (j < lounge_anim::MainJoints ? joint.name != lounge_anim::kJointNames[j] : kind == lounge_anim::Main || !joint.hang) {
            error = std::string("fighter ") + code + ": unexpected joint " + joint.name + " (an older file? build it again with avatars.py)";
            return false;
        }
        f.skeleton.kind[j] = kind;
        f.skeleton.parent[j] = joint.parent;
        f.skeleton.pivot[j] = {joint.pivot[0], joint.pivot[1], joint.pivot[2]};
        f.skeleton.tip[j] = {joint.tip[0], joint.tip[1], joint.tip[2]};
    }
    if (!lounge_anim::Valid(f.skeleton)) { error = std::string("fighter ") + code + ": the joints do not form the expected skeleton"; return false; }
    std::vector<SkinVertex> skinned(scene.vertices.size());
    for (size_t v = 0; v < skinned.size(); ++v) {
        skinned[v].v = scene.vertices[v];
        std::memcpy(skinned[v].joint, scene.skin[v].joint, 4); std::memcpy(skinned[v].weight, scene.skin[v].weight, 4);
    }
    D3D11_BUFFER_DESC b{};
    b.Usage = D3D11_USAGE_IMMUTABLE;
    b.ByteWidth = UINT(skinned.size() * sizeof(SkinVertex)); b.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA init{skinned.data(), 0, 0};
    HRESULT hr = r.device->CreateBuffer(&b, &init, &f.vb);
    b.ByteWidth = UINT(scene.indices.size() * 4); b.BindFlags = D3D11_BIND_INDEX_BUFFER;
    init.pSysMem = scene.indices.data();
    if (SUCCEEDED(hr)) hr = r.device->CreateBuffer(&b, &init, &f.ib);
    if (FAILED(hr)) { error = std::string("fighter ") + code + ": geometry buffers failed"; return false; }
    f.bytes = skinned.size() * sizeof(SkinVertex) + scene.indices.size() * 4;
    for (size_t i = 0; i < scene.images.size(); ++i) {
        ComPtr<ID3D11ShaderResourceView> srv;
        if (i < images.size() && !images[i].rgba.empty()) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = images[i].width; d.Height = images[i].height; d.MipLevels = 0; d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = scene.images[i].linear ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; d.Usage = D3D11_USAGE_DEFAULT;
            d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET; d.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
            ComPtr<ID3D11Texture2D> texture;
            if (FAILED(r.device->CreateTexture2D(&d, nullptr, &texture)) || FAILED(r.device->CreateShaderResourceView(texture.Get(), nullptr, &srv))) {
                error = std::string("fighter ") + code + ": texture failed";
                return false;
            }
            r.context->UpdateSubresource(texture.Get(), 0, nullptr, images[i].rgba.data(), images[i].width * 4, 0);
            r.context->GenerateMips(srv.Get());
            f.bytes += uint64_t(images[i].width) * images[i].height * 4 * 4 / 3;
        }
        f.textures.push_back(srv);
    }
    f.used = ++r.fighterClock;
    if (const int at = r.FindFighter(code); at >= 0) r.fighters.erase(r.fighters.begin() + at);
    // the least recently drawn goes: at most 24 fighters and 512 MB (with its own normal and specular maps a fighter
    // takes about 35 MB)
    const auto held = [&] { uint64_t bytes = f.bytes; for (const auto& other : r.fighters) bytes += other.bytes; return bytes; };
    while (!r.fighters.empty() && (r.fighters.size() >= 24 || held() > (uint64_t(512) << 20))) {
        size_t oldest = 0;
        for (size_t i = 1; i < r.fighters.size(); ++i) if (r.fighters[i].used < r.fighters[oldest].used) oldest = i;
        r.fighters.erase(r.fighters.begin() + oldest);
    }
    r.fighters.push_back(std::move(f));
    r.avatarDraws.clear();
    return true;
}

bool Renderer::Render(const Frame& frame, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& vp) {
    Impl& r = *impl_;
    if (!r.ready || !target || vp.Width < 8 || vp.Height < 8) return false;
    LARGE_INTEGER t0;
    QueryPerformanceCounter(&t0);
    if (r.lastFrame.QuadPart) {
        r.intervals[r.intervalNext] = float(double(t0.QuadPart - r.lastFrame.QuadPart) * 1000.0 / double(r.frequency.QuadPart));
        r.intervalNext = (r.intervalNext + 1) % 120;
        float sum = 0, most = 0;
        for (float v : r.intervals) { sum += v; most = (std::max)(most, v); }
        r.stats.frameMs = sum / 120; r.stats.frameMaxMs = most;
    }
    r.lastFrame = t0;
    if (!r.Targets(uint32_t(vp.Width), uint32_t(vp.Height))) return false;
    ID3D11DeviceContext* c = r.context.Get();

    // ---- save every piece of state this function touches
    constexpr UINT kViews = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    struct Saved {
        ID3D11InputLayout* layout = nullptr; D3D11_PRIMITIVE_TOPOLOGY topology{};
        ID3D11Buffer* vb[2] = {}; UINT stride[2] = {}, offset[2] = {};
        ID3D11Buffer* ib = nullptr; DXGI_FORMAT ibFormat{}; UINT ibOffset = 0;
        ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr; ID3D11GeometryShader* gs = nullptr;
        ID3D11HullShader* hs = nullptr; ID3D11DomainShader* ds = nullptr;
        ID3D11Buffer *vsCb[4] = {}, *psCb[3] = {};
        ID3D11ShaderResourceView* srv[7] = {}; ID3D11SamplerState* sampler[4] = {};
        ID3D11RasterizerState* rs = nullptr; UINT viewports = kViews, rects = kViews;
        D3D11_VIEWPORT viewport[kViews]; D3D11_RECT rect[kViews];
        ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {}; ID3D11DepthStencilView* dsv = nullptr;
        ID3D11BlendState* blend = nullptr; float factor[4] = {}; UINT mask = 0;
        ID3D11DepthStencilState* depth = nullptr; UINT stencilRef = 0;
    } s;
    c->IAGetInputLayout(&s.layout); c->IAGetPrimitiveTopology(&s.topology);
    c->IAGetVertexBuffers(0, 2, s.vb, s.stride, s.offset); c->IAGetIndexBuffer(&s.ib, &s.ibFormat, &s.ibOffset);
    c->VSGetShader(&s.vs, nullptr, nullptr); c->PSGetShader(&s.ps, nullptr, nullptr); c->GSGetShader(&s.gs, nullptr, nullptr);
    c->HSGetShader(&s.hs, nullptr, nullptr); c->DSGetShader(&s.ds, nullptr, nullptr);
    c->VSGetConstantBuffers(0, 4, s.vsCb); c->PSGetConstantBuffers(0, 3, s.psCb);
    c->PSGetShaderResources(0, 7, s.srv); c->PSGetSamplers(0, 4, s.sampler);
    c->RSGetState(&s.rs); c->RSGetViewports(&s.viewports, s.viewport); c->RSGetScissorRects(&s.rects, s.rect);
    c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, s.rtv, &s.dsv);
    c->OMGetBlendState(&s.blend, s.factor, &s.mask); c->OMGetDepthStencilState(&s.depth, &s.stencilRef);

    const int q = r.queryNext;
    const bool timing = !r.queryBusy[q];
    if (timing) { c->Begin(r.disjoint[q].Get()); c->End(r.begin[q].Get()); }

    // ---- camera
    const float w = float(r.width), h = float(r.height);
    const Vec3 forward = Normalize(frame.target - frame.eye);
    const Vec3 worldUp = std::abs(forward.y) > .99f ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    const Vec3 right = Normalize(Cross(worldUp, forward)), up = Cross(forward, right);
    const float tanY = std::tan(frame.fovDegrees * lounge_level::Pi / 360), tanX = tanY * w / h;
    const float zn = .1f, zf = 400;
    const Mat4 view{{{right.x, up.x, forward.x, 0}, {right.y, up.y, forward.y, 0}, {right.z, up.z, forward.z, 0},
                     {-lounge_level::Dot(right, frame.eye), -lounge_level::Dot(up, frame.eye), -lounge_level::Dot(forward, frame.eye), 1}}};
    const Mat4 proj{{{1 / tanX, 0, 0, 0}, {0, 1 / tanY, 0, 0}, {0, 0, zf / (zf - zn), 1}, {0, 0, -zn * zf / (zf - zn), 0}}};
    const Mat4 viewProj = Mul(view, proj);
    float planes[6][4];                                  // inside: dot(plane, (p, 1)) >= 0
    for (int i = 0; i < 4; ++i) {
        planes[0][i] = viewProj.m[i][3] + viewProj.m[i][0]; planes[1][i] = viewProj.m[i][3] - viewProj.m[i][0];
        planes[2][i] = viewProj.m[i][3] + viewProj.m[i][1]; planes[3][i] = viewProj.m[i][3] - viewProj.m[i][1];
        planes[4][i] = viewProj.m[i][2];                    planes[5][i] = viewProj.m[i][3] - viewProj.m[i][2];
    }
    for (auto& p : planes) { const float l = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]); for (float& v : p) v /= l; }

    // ---- the mirror camera: the same camera reflected in the floor (y = 0), built upright, so its picture is the
    // mirror image upside down and the floor's shader flips the lookup
    const bool reflections = frame.reflections && r.reflRtv && frame.eye.y > .05f;
    const Vec3 mirrorEye{frame.eye.x, -frame.eye.y, frame.eye.z}, mirrorForward = Normalize({forward.x, -forward.y, forward.z});
    const Vec3 mirrorRight = Normalize(Cross(worldUp, mirrorForward)), mirrorUp = Cross(mirrorForward, mirrorRight);
    const Mat4 mirrorView{{{mirrorRight.x, mirrorUp.x, mirrorForward.x, 0}, {mirrorRight.y, mirrorUp.y, mirrorForward.y, 0}, {mirrorRight.z, mirrorUp.z, mirrorForward.z, 0},
        {-lounge_level::Dot(mirrorRight, mirrorEye), -lounge_level::Dot(mirrorUp, mirrorEye), -lounge_level::Dot(mirrorForward, mirrorEye), 1}}};
    const Mat4 mirrorViewProj = Mul(mirrorView, proj);
    float mirrorPlanes[6][4];
    for (int i = 0; i < 4; ++i) {
        mirrorPlanes[0][i] = mirrorViewProj.m[i][3] + mirrorViewProj.m[i][0]; mirrorPlanes[1][i] = mirrorViewProj.m[i][3] - mirrorViewProj.m[i][0];
        mirrorPlanes[2][i] = mirrorViewProj.m[i][3] + mirrorViewProj.m[i][1]; mirrorPlanes[3][i] = mirrorViewProj.m[i][3] - mirrorViewProj.m[i][1];
        mirrorPlanes[4][i] = mirrorViewProj.m[i][2];                          mirrorPlanes[5][i] = mirrorViewProj.m[i][3] - mirrorViewProj.m[i][2];
    }
    for (auto& p : mirrorPlanes) { const float l = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]); for (float& v : p) v /= l; }

    // ---- frame constants
    const auto& level = r.level;
    // the sun's view: an orthographic box around the scene's bounding sphere, depth 0 at the sun's side
    const bool shadows = r.casterBuffer && frame.shadows && level.sun.forward.y < -.05f;
    Mat4 sunViewProj{};
    {
        const Vec3 f = Normalize(level.sun.forward), sr = Normalize(Cross({0, 1, 0}, f)), su = Cross(f, sr);
        const Vec3 center{r.sceneCenter[0], r.sceneCenter[1], r.sceneCenter[2]};
        const float radius = r.sceneRadius;
        for (int k = 0; k < 3; ++k) {
            const float right = k == 0 ? sr.x : k == 1 ? sr.y : sr.z, upward = k == 0 ? su.x : k == 1 ? su.y : su.z, along = k == 0 ? f.x : k == 1 ? f.y : f.z;
            sunViewProj.m[k][0] = right / radius; sunViewProj.m[k][1] = upward / radius; sunViewProj.m[k][2] = along / (2 * radius);
        }
        sunViewProj.m[3][0] = -lounge_level::Dot(center, sr) / radius; sunViewProj.m[3][1] = -lounge_level::Dot(center, su) / radius;
        sunViewProj.m[3][2] = (radius - lounge_level::Dot(center, f)) / (2 * radius); sunViewProj.m[3][3] = 1;
    }
    const size_t lights = (std::min)(level.lights.size(), size_t(16));
    D3D11_MAPPED_SUBRESOURCE map{};
    FrameCB cb{};
    {
        cb.viewProj = viewProj;
        Set4(cb.eye, frame.eye, 1);
        Set4(cb.sunDir, Normalize(level.sun.forward * -1.0f));
        Set4(cb.sunColor, level.sun.color * (level.sun.value * .55f));
        Set4(cb.skyColor, {.24f, .15f, .30f}); Set4(cb.groundColor, {.09f, .05f, .06f});
        Set4(cb.fog, {.22f, .10f, .20f}, .0030f);
        Set4(cb.skyGlow, {1.9f, .62f, .20f}, frame.bloom ? .42f : 0.0f);
        Set4(cb.camRight, right * tanX); Set4(cb.camUp, up * tanY); Set4(cb.camForward, forward);
        cb.params[0] = float(frame.time); cb.params[1] = std::clamp(frame.dim, 0.0f, 1.0f); cb.params[2] = float(lights); cb.params[3] = frame.hud ? 1.0f + std::clamp(frame.hudBars, 0.0f, 1.0f) : 0.0f;
        Set4(cb.horizon, {.62f, .22f, .34f}, .9f); Set4(cb.zenith, {.035f, .03f, .15f});
        for (size_t i = 0; i < lights; ++i) {
            const float t = float(frame.time);
            const float flicker = level.lights[i].value > 30 ? 1 + .12f * std::sin(t * 9 + float(i) * 2.1f) * std::sin(t * 5.3f + float(i)) : 1;
            Set4(cb.lightPos[i], level.lights[i].position, level.lights[i].radius);
            Set4(cb.lightColor[i], level.lights[i].color * (level.lights[i].value * flicker));
        }
        cb.sunViewProj = sunViewProj;
        cb.shadowParams[0] = 1.0f / kShadowSize; cb.shadowParams[1] = shadows ? 1.0f : 0.0f; cb.shadowParams[2] = .07f;
        cb.pass[2] = 1 / w; cb.pass[3] = 1 / h;
    }
    // the camera's part of the constants changes between the mirror pass and the main pass
    auto uploadFrame = [&](const Mat4& matrix, Vec3 eye, Vec3 rightAxis, Vec3 upAxis, Vec3 forwardAxis, bool mirror) {
        cb.viewProj = matrix;
        Set4(cb.eye, eye, 1);
        Set4(cb.camRight, rightAxis * tanX); Set4(cb.camUp, upAxis * tanY); Set4(cb.camForward, forwardAxis);
        cb.pass[0] = mirror ? 1.0f : 0.0f; cb.pass[1] = !mirror && reflections ? 1.0f : 0.0f;
        if (SUCCEEDED(c->Map(r.frameCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            std::memcpy(map.pData, &cb, sizeof(cb));
            c->Unmap(r.frameCb.Get(), 0);
        }
    };
    uploadFrame(viewProj, frame.eye, right, up, forward, false);

    // ---- instances: frustum-culled statics in mesh order, then the dynamic boxes (the cube is the last mesh)
    uint32_t n = 0, batches = 0, culled = 0;
    auto cullStatics = [&](const float (*frustum)[4], std::vector<Impl::Batch>& list, uint32_t& listCount, uint32_t& outside) {
    for (const auto& st : r.statics) {
        bool inside = true;
        for (int side = 0; side < 6; ++side) { const float* p = frustum[side];
            if (p[0] * st.center[0] + p[1] * st.center[1] + p[2] * st.center[2] + p[3] < -st.radius) { inside = false; break; } }
        if (!inside) { ++outside; continue; }
        InstanceGpu& g = r.visible[n];
        g = st.gpu;
        if (st.cabinet >= 0 && (st.part == lounge_assets::Part::CabinetScreen || st.part == lounge_assets::Part::CabinetMarquee)) {
            const float gain = st.part == lounge_assets::Part::CabinetMarquee ? .75f : .5f;
            for (int k = 0; k < 3; ++k) g.glow[k] = frame.cabinetColor[st.cabinet][k] * gain;
            g.glow[3] = 1;
        }
        if (!listCount || list[listCount - 1].mesh != st.mesh) list[listCount++] = {st.mesh, n, 0};
        ++list[listCount - 1].count;
        ++n;
    }
    };
    cullStatics(planes, r.batches, batches, culled);
    const uint32_t firstDynamic = n;
    // The avatar: a figure of 14 boxes (shoes, legs, hips, torso in the player's colour, arms, hands, neck, head,
    // hair). Box positions are centres, relative to the feet, or to the seat when seated.
    const float skin[3] = {.93f, .79f, .65f}, dark[3] = {.10f, .11f, .16f}, hair[3] = {.07f, .06f, .07f}, sole[3] = {.85f, .85f, .88f};
    const int avatars = std::clamp(frame.avatarCount, 0, MaxAvatars);
    for (int i = 0; i < avatars; ++i) {
        const Avatar& a = frame.avatars[i];
        if (a.fighter[0] && r.FindFighter(a.fighter) >= 0) continue;        // drawn as its model, below
        const float breath = .006f * std::sin(float(frame.time) * 1.8f + float(i));
        const float y = a.seated ? -.75f : 0;                   // seated: the origin is the seat, so the upper body is .75 m lower
        if (a.seated) {
            for (float side : {-.11f, .11f}) {
                r.AddBox(n, a.position, a.yaw, {side, .06f, .2f}, {.15f, .15f, .5f}, dark);               // thigh
                r.AddBox(n, a.position, a.yaw, {side, -.2f, .4f}, {.14f, .5f, .15f}, dark);               // shin
                r.AddBox(n, a.position, a.yaw, {side, -.46f, .45f}, {.13f, .09f, .27f}, sole);
            }
        } else {
            for (float side : {-.11f, .11f}) {
                r.AddBox(n, a.position, a.yaw, {side, .48f, 0}, {.15f, .78f, .17f}, dark);
                r.AddBox(n, a.position, a.yaw, {side, .045f, .04f}, {.13f, .09f, .27f}, sole);
            }
        }
        r.AddBox(n, a.position, a.yaw, {0, y + .91f, 0}, {.38f, .14f, .21f}, dark);                          // hips
        r.AddBox(n, a.position, a.yaw, {0, y + 1.2f + breath, 0}, {.44f, .46f, .24f}, a.color);              // torso
        for (float side : {-.29f, .29f}) {
            if (a.seated) {                                                                              // arms forward to the controls
                r.AddBox(n, a.position, a.yaw, {side, y + 1.2f, .1f}, {.11f, .34f, .13f}, a.color);
                r.AddBox(n, a.position, a.yaw, {side * .8f, y + 1.2f, .3f}, {.1f, .1f, .34f}, skin);
            } else {
                r.AddBox(n, a.position, a.yaw, {side, y + 1.15f + breath, 0}, {.11f, .5f, .13f}, a.color);
                r.AddBox(n, a.position, a.yaw, {side, y + .84f + breath, 0}, {.1f, .12f, .11f}, skin);
            }
        }
        r.AddBox(n, a.position, a.yaw, {0, y + 1.46f + breath, 0}, {.12f, .08f, .12f}, skin);                // neck
        r.AddBox(n, a.position, a.yaw, {0, y + 1.62f + breath, 0}, {.23f, .25f, .24f}, skin);                // head
        r.AddBox(n, a.position, a.yaw, {0, y + 1.76f + breath, -.015f}, {.25f, .08f, .27f}, hair);
        r.AddBox(n, a.position, a.yaw, {0, y + 1.64f + breath, -.125f}, {.25f, .2f, .05f}, hair);
        {
            if (a.emote > 0 && !a.seated) r.AddBox(n, a.position, a.yaw, {.38f, 1.55f + .08f * std::sin(float(frame.time) * 10), 0}, {.14f, .6f, .14f}, a.color);
        }
    }
    // particles of the level's emitters: falling petals, rising embers. A function of the time alone, so every
    // frame, the mirror and the shadow pass agree and nothing is stored.
    {
        auto unit = [](uint32_t v) { v ^= v >> 16; v *= 0x7FEB352Du; v ^= v >> 15; v *= 0x846CA68Bu; v ^= v >> 16; return float(v & 0xFFFFFF) / 16777216.0f; };
        const float now = float(frame.time), pink[3] = {1.0f, .52f, .70f}, ember[3] = {1.0f, .42f, .08f};
        uint32_t made = 0, id = 0;
        for (const auto& e : r.level.emitters) {
            ++id;
            const bool petals = e.name.find("petal") != std::string::npos;
            if (!petals && e.name.find("ember") == std::string::npos) continue;
            const uint32_t count = petals ? 40 : 20;
            for (uint32_t k = 0; k < count && made < uint32_t(kParticles); ++k, ++made) {
                const uint32_t seed = id * 7919u + k * 104729u;
                const float life = petals ? 7 + 5 * unit(seed) : 1.6f + 1.2f * unit(seed);
                const float age = now / life + unit(seed + 1), t = age - std::floor(age);
                const uint32_t round = seed + uint32_t(std::floor(age)) * 2654435761u;       // a new path each time round
                const float angle = unit(round + 2) * 6.2832f, reach = e.radius * std::sqrt(unit(round + 3));
                Vec3 p = e.position + Vec3{std::cos(angle) * reach, 0, std::sin(angle) * reach};
                if (petals) {
                    p.y = e.position.y * (1 - t) + .03f;                                     // down to the courtyard floor
                    p.x += std::sin(now * .9f + angle * 3) * .35f + t * 1.6f;                // sway, and a breeze to the east
                    p.z += std::cos(now * .7f + angle * 5) * .3f;
                    r.AddBox(n, p, now * (1 + unit(seed + 4)) + angle, {0, 0, 0}, {.075f, .012f, .05f}, pink, .35f);
                } else {
                    p.y += t * 2.4f;
                    p.x += std::sin(now * 3 + angle * 7) * .12f * t;
                    const float s = .035f * (1 - t);
                    r.AddBox(n, p, angle, {0, 0, 0}, {s, s, s}, ember, 9 * (1 - t));
                }
            }
        }
    }
    const uint32_t dynamicEnd = n;
    // fighter avatars: one instance each, after the boxes (those are one batch of cubes)
    r.avatarDraws.clear();
    for (int i = 0; i < avatars; ++i) {
        const Avatar& a = frame.avatars[i];
        const int at = a.fighter[0] ? r.FindFighter(a.fighter) : -1;
        if (at < 0 || n >= r.visible.size()) continue;
        Impl::Fighter& f = r.fighters[size_t(at)];
        f.used = ++r.fighterClock;
        const Vec3 forward = lounge_level::Forward(a.yaw), side{forward.z, 0, -forward.x};
        InstanceGpu& g = r.visible[n];
        Set4(g.r0, {side.x, 0, forward.x}, a.position.x); Set4(g.r1, {0, 1, 0}, a.position.y); Set4(g.r2, {side.z, 0, forward.z}, a.position.z);
        g.tint[0] = g.tint[1] = g.tint[2] = g.tint[3] = 1;
        g.glow[0] = g.glow[1] = g.glow[2] = 0; g.glow[3] = 1;
        r.avatarDraws.emplace_back();
        Impl::AvatarDraw& draw = r.avatarDraws.back();
        draw.fighter = at; draw.instance = n++;
        lounge_anim::State anim = a.anim;
        anim.female = lounge_fighters::Female(a.fighter);
        lounge_anim::Pose(f.skeleton, anim, draw.bones.bones);
    }
    if (dynamicEnd > firstDynamic) r.batches[batches++] = {r.cubeMesh, firstDynamic, dynamicEnd - firstDynamic};
    uint32_t mirrorCount = 0, mirrorOutside = 0;
    if (reflections) {
        cullStatics(mirrorPlanes, r.mirrorBatches, mirrorCount, mirrorOutside);
        if (dynamicEnd > firstDynamic) r.mirrorBatches[mirrorCount++] = {r.cubeMesh, firstDynamic, dynamicEnd - firstDynamic};
    }
    if (n && SUCCEEDED(c->Map(r.instanceBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        std::memcpy(map.pData, r.visible.data(), n * sizeof(InstanceGpu));
        c->Unmap(r.instanceBuffer.Get(), 0);
    }

    // ---- text and glows (world space first, then the overlay in pixels)
    r.textCount = 0;
    const float white[4] = {2.6f, 2.6f, 2.6f, 1}, gold[4] = {2.8f, 2.0f, .7f, 1};
    const Vec3 worldY{0, 1, 0};
    char line[128];
    if (frame.video) {                                  // the watched match, as large as the screen holds it: first in the buffer
        const Vec3 f = lounge_level::Forward(level.screen.yaw), tr = Cross(worldY, f * -1.0f);
        const float tall = (std::min)(level.screenHeight * .97f, level.screenWidth * .97f * 9 / 16), wide = tall * 16 / 9;
        r.AddQuad(level.screen.position + f * .08f - tr * (wide / 2) - worldY * (tall / 2), tr * wide, worldY * tall, 0, 0, 1, 1, white);
    }
    const uint32_t videoEnd = r.textCount;
    for (int i = 0; i < lounge_level::Cabinets; ++i) {
        const Vec3 f = lounge_level::Forward(level.cabinets[size_t(i)].yaw), tr = Cross(worldY, f * -1.0f);
        std::snprintf(line, sizeof(line), "%02d", i + 1);
        r.AddText(line, level.cabinets[size_t(i)].position + Vec3{0, 1.76f, 0} + f * .525f, tr, worldY, .22f, white);
    }
    for (const auto& label : level.labels) {
        const Vec3 f = Normalize({label.forward.x, 0, label.forward.z}), tr = Cross(worldY, f * -1.0f);
        // "LABEL_06-10": the bank's letter comes from its first cabinet
        const char* range = label.name.size() > 6 ? label.name.c_str() + 6 : "";
        const int first = std::atoi(range);
        if (first >= 1 && first <= 20) std::snprintf(line, sizeof(line), "%c BANK  %s", 'A' + (first - 1) / 5, range);
        else std::snprintf(line, sizeof(line), "CABINETS %s", range);
        r.AddText(line, label.position, tr, worldY, .42f, gold);
    }
    {
        const Vec3 f = lounge_level::Forward(level.screen.yaw), tr = Cross(worldY, f * -1.0f);
        const float heights[ScreenLines] = {.85f, .62f, .5f, .42f};
        float y = level.screenHeight * .26f;
        for (int i = 0; i < ScreenLines; ++i) {
            if (frame.screen[i][0] && !frame.video) {
                const float fit = (std::min)(1.0f, level.screenWidth * .9f / (std::max)(r.TextWidth(frame.screen[i], heights[i]), .01f));
                r.AddText(frame.screen[i], level.screen.position + Vec3{0, y, 0} + f * .08f, tr, worldY, heights[i] * fit, i == 0 ? gold : white);
            }
            y -= heights[i] * 1.45f;
        }
    }
    for (int i = 0; i < avatars; ++i) {
        const Avatar& a = frame.avatars[i];
        if (a.name[0]) r.AddText(a.name, a.position + Vec3{0, a.seated ? 1.3f : 1.95f, 0}, right, up, .16f, white);
    }
    const uint32_t worldText = r.textCount;
    for (size_t i = 0; i < lights; ++i) {
        const auto& l = level.lights[i];
        if (l.name.find("fill") != std::string::npos) continue;        // light without a fixture: nothing to glow
        const float size = l.value > 30 ? 2.6f : 1.5f;
        const float color[4] = {l.color.x, l.color.y, l.color.z, l.value > 30 ? .55f : .4f};
        r.AddQuad(l.position - right * (size / 2) - up * (size / 2), right * size, up * size, r.glowUv[0], r.glowUv[1], r.glowUv[2], r.glowUv[3], color);
    }
    const uint32_t glowEnd = r.textCount;
    if (frame.devOverlay) {
        const float scale = (std::max)(1.0f, vp.Height / 1080), size = 20 * scale, x0 = 16 * scale, top = 150 * scale, pitch = size * 1.25f;
        const float back[4] = {0, 0, 0, .62f}, ink[4] = {.75f, 1, .8f, 1};
        r.AddQuad({x0 - 8 * scale, top + 6.5f * pitch, 0}, {600 * scale, 0, 0}, {0, -6.5f * pitch - 4 * scale, 0},
                  r.whiteUv[0], r.whiteUv[1], r.whiteUv[0], r.whiteUv[1], back);
        char lines[6][128];
        std::snprintf(lines[0], 128, "LOUNGE D3D11 NATIVE  %ux%u  MSAA %ux", r.width, r.height, r.samples);
        std::snprintf(lines[1], 128, "CPU %.2f ms   GPU %.2f ms   FRAME %.2f ms (max %.1f)", r.stats.cpuMs, r.stats.gpuMs, r.stats.frameMs, r.stats.frameMaxMs);
        std::snprintf(lines[2], 128, "DRAWS %u   TRIANGLES %u   INSTANCES %u (culled %u)", r.stats.draws, r.stats.triangles, r.stats.instances, r.stats.culled);
        std::snprintf(lines[3], 128, "TEXTURES %.1f MB   BUFFERS %.1f MB", double(r.stats.textureBytes) / 1048576.0, double(r.stats.bufferBytes) / 1048576.0);
        std::snprintf(lines[4], 128, "%s", frame.devLine[0]);
        std::snprintf(lines[5], 128, "%s", frame.devLine[1]);
        for (int i = 0; i < 6; ++i)
            r.AddText(lines[i], {x0, top + float(i + 1) * pitch, 0}, {1, 0, 0}, {0, -1, 0}, size, ink, false);
    }
    if (r.textCount && SUCCEEDED(c->Map(r.textBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        std::memcpy(map.pData, r.text.data(), r.textCount * sizeof(TextVertex));
        c->Unmap(r.textBuffer.Get(), 0);
    }

    ID3D11ShaderResourceView* none[6] = {};
    c->PSSetShaderResources(0, 6, none);
    c->HSSetShader(nullptr, nullptr, 0); c->DSSetShader(nullptr, nullptr, 0); c->GSSetShader(nullptr, nullptr, 0);
    ID3D11Buffer* cbs[4] = {r.frameCb.Get(), r.materialCb.Get(), r.textCb.Get(), r.boneCb.Get()};
    c->VSSetConstantBuffers(0, 4, cbs); c->PSSetConstantBuffers(0, 3, cbs);
    const UINT skinStrides[2] = {sizeof(SkinVertex), sizeof(InstanceGpu)}, skinOffsets[2] = {0, 0};
    auto joints = [&](const Impl::AvatarDraw& draw) {            // this avatar's joint matrices for the next draws
        D3D11_MAPPED_SUBRESOURCE boneMap{};
        if (SUCCEEDED(c->Map(r.boneCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &boneMap))) {
            std::memcpy(boneMap.pData, &draw.bones, sizeof(BoneCB));
            c->Unmap(r.boneCb.Get(), 0);
        }
    };
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    uint32_t draws = 1, triangles = 0;
    // ---- shadow pass: depth only, from the sun
    if (shadows) {
        const D3D11_VIEWPORT sv{0, 0, float(kShadowSize), float(kShadowSize), 0, 1};
        c->RSSetViewports(1, &sv);
        c->OMSetRenderTargets(0, nullptr, r.shadowDsv.Get());
        c->ClearDepthStencilView(r.shadowDsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        c->OMSetDepthStencilState(r.depthWrite.Get(), 0);
        c->OMSetBlendState(r.opaque.Get(), nullptr, 0xFFFFFFFF);
        c->RSSetState(r.shadowRaster.Get());
        c->IASetInputLayout(r.sceneLayout.Get());
        c->IASetIndexBuffer(r.indexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
        c->VSSetShader(r.shadowVs.Get(), nullptr, 0); c->PSSetShader(nullptr, nullptr, 0);
        const UINT strides[2] = {sizeof(lounge_assets::Vertex), sizeof(InstanceGpu)}, offsets[2] = {0, 0};
        ID3D11Buffer* statics[2] = {r.vertexBuffer.Get(), r.casterBuffer.Get()};
        c->IASetVertexBuffers(0, 2, statics, strides, offsets);
        for (const auto& batch : r.casters) {
            const auto& mesh = r.meshes[size_t(batch.mesh)];
            c->DrawIndexedInstanced(mesh.indexCount, batch.count, mesh.firstIndex, INT(mesh.firstVertex), batch.first);
            ++draws; triangles += mesh.indexCount / 3 * batch.count;
        }
        if (dynamicEnd > firstDynamic) {
            ID3D11Buffer* moving[2] = {r.vertexBuffer.Get(), r.instanceBuffer.Get()};
            c->IASetVertexBuffers(0, 2, moving, strides, offsets);
            const auto& mesh = r.meshes[size_t(r.cubeMesh)];
            c->DrawIndexedInstanced(mesh.indexCount, dynamicEnd - firstDynamic, mesh.firstIndex, INT(mesh.firstVertex), firstDynamic);
            ++draws; triangles += mesh.indexCount / 3 * (dynamicEnd - firstDynamic);
        }
        if (!r.avatarDraws.empty()) { c->IASetInputLayout(r.skinLayout.Get()); c->VSSetShader(r.skinShadowVs.Get(), nullptr, 0); }
        for (const auto& draw : r.avatarDraws) {                // hair cards cast their whole quad: no alpha test here
            const Impl::Fighter& f = r.fighters[size_t(draw.fighter)];
            ID3D11Buffer* own[2] = {f.vb.Get(), r.instanceBuffer.Get()};
            c->IASetVertexBuffers(0, 2, own, skinStrides, skinOffsets);
            c->IASetIndexBuffer(f.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            joints(draw);
            for (const auto& mesh : f.meshes) {
                const auto& material = f.materials[size_t(mesh.material)];
                if (material.blend || material.cutoff > 0) continue;
                c->DrawIndexedInstanced(mesh.indexCount, 1, mesh.firstIndex, INT(mesh.firstVertex), draw.instance);
                ++draws; triangles += mesh.indexCount / 3;
            }
        }
    }
    // ---- scene pass: the sky, then the meshes of a batch list; `mirror` is the floor's mirror image or null
    ID3D11SamplerState* samplers[4] = {r.wrapSampler.Get(), r.clampSampler.Get(), r.shadowSampler.Get(), r.wrapSampler.Get()};
    c->PSSetSamplers(0, 4, samplers);
    { ID3D11ShaderResourceView* const detail = r.detailSrv.Get(); c->PSSetShaderResources(6, 1, &detail); }
    auto scenePass = [&](const std::vector<Impl::Batch>& list, uint32_t listCount, ID3D11ShaderResourceView* mirror) {
    c->OMSetBlendState(r.opaque.Get(), nullptr, 0xFFFFFFFF);
    // sky
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->OMSetDepthStencilState(r.depthOff.Get(), 0);
    c->VSSetShader(r.screenVs.Get(), nullptr, 0); c->PSSetShader(r.skyPs.Get(), nullptr, 0);
    c->RSSetState(r.cullNone.Get());
    c->Draw(3, 0);
    // meshes: opaque, then blended
    c->IASetInputLayout(r.sceneLayout.Get());
    ID3D11Buffer* vbs[2] = {r.vertexBuffer.Get(), r.instanceBuffer.Get()};
    const UINT strides[2] = {sizeof(lounge_assets::Vertex), sizeof(InstanceGpu)}, offsets[2] = {0, 0};
    c->IASetVertexBuffers(0, 2, vbs, strides, offsets);
    c->IASetIndexBuffer(r.indexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
    c->VSSetShader(r.sceneVs.Get(), nullptr, 0); c->PSSetShader(r.scenePs.Get(), nullptr, 0);
    ID3D11ShaderResourceView* shared[2] = {shadows ? r.shadowSrv.Get() : r.whiteSrv.Get(), mirror ? mirror : r.whiteSrv.Get()};
    c->PSSetShaderResources(4, 2, shared);
    auto textureOr = [&](int index, ID3D11ShaderResourceView* fallback) {
        ID3D11ShaderResourceView* srv = index >= 0 && size_t(index) < r.textures.size() ? r.textures[size_t(index)].Get() : nullptr;
        return srv ? srv : fallback;
    };
    for (int pass = 0; pass < 2; ++pass) {
        c->OMSetDepthStencilState(pass ? r.depthRead.Get() : r.depthWrite.Get(), 0);
        c->OMSetBlendState(pass ? r.alpha.Get() : r.opaque.Get(), nullptr, 0xFFFFFFFF);
        for (uint32_t i = 0; i < listCount; ++i) {
            const auto& batch = list[i];
            const auto& mesh = r.meshes[size_t(batch.mesh)];
            const auto& material = r.materials[size_t(mesh.material)];
            if (material.blend != (pass == 1)) continue;
            const bool set = material.albedo >= 0 && material.normal >= 0 && material.orm >= 0;
            // a banner: every 14 s the next of the player's pictures, each banner a quarter of the way round from the last
            int image = material.image, turn = -1;
            if (material.banner >= 0 && !r.bannerArt.empty()) {
                const size_t n = r.bannerArt.size();
                turn = int((size_t(material.banner) * ((n + 3) / 4) + size_t((std::max)(frame.time, 0.0) / 14.0)) % n);
                if (image >= 0) image = r.bannerArt[size_t(turn)];
            }
            ID3D11ShaderResourceView* maps[4] = {textureOr(image, r.whiteSrv.Get()), textureOr(set ? material.albedo : -1, r.whiteSrv.Get()),
                textureOr(set ? material.normal : -1, r.flatNormalSrv.Get()), textureOr(set ? material.orm : -1, r.neutralOrmSrv.Get())};
            if (SUCCEEDED(c->Map(r.materialCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
                MaterialCB cb{};
                std::memcpy(cb.base, material.base, sizeof(cb.base));
                std::memcpy(cb.emissive, material.emissive, sizeof(material.emissive));
                cb.emissive[3] = material.roughness;
                if (turn >= 0 && material.image < 0) {             // its cloth: the colour of the picture's frame
                    for (int k = 0; k < 3; ++k) { cb.base[k] = r.bannerTint[size_t(turn)][size_t(k)]; cb.emissive[k] = cb.base[k] * .2f; }
                }
                cb.mparams[0] = material.metallic; cb.mparams[1] = material.glow; cb.mparams[2] = mirror ? material.reflect : 0.0f; cb.mparams[3] = material.cutoff;
                cb.surf[0] = 1 / (std::max)(material.tile, .01f); cb.surf[1] = set ? 1.0f : 0.0f; cb.surf[2] = .9f; cb.surf[3] = material.steam > 0 ? 4.0f : material.water > 0 ? 3.0f : material.flame > 0 ? 2.0f : 0.0f;
                std::memcpy(map.pData, &cb, sizeof(cb));
                c->Unmap(r.materialCb.Get(), 0);
            }
            c->PSSetShaderResources(0, 4, maps);
            c->RSSetState(material.doubleSided ? r.cullNone.Get() : r.cullBack.Get());
            c->DrawIndexedInstanced(mesh.indexCount, batch.count, mesh.firstIndex, INT(mesh.firstVertex), batch.first);
            ++draws; triangles += mesh.indexCount / 3 * batch.count;
        }
        // fighter avatars: each from its own buffers
        if (!r.avatarDraws.empty()) { c->IASetInputLayout(r.skinLayout.Get()); c->VSSetShader(r.skinVs.Get(), nullptr, 0); }
        for (const auto& draw : r.avatarDraws) {
            const Impl::Fighter& f = r.fighters[size_t(draw.fighter)];
            ID3D11Buffer* own[2] = {f.vb.Get(), r.instanceBuffer.Get()};
            c->IASetVertexBuffers(0, 2, own, skinStrides, skinOffsets);
            c->IASetIndexBuffer(f.ib.Get(), DXGI_FORMAT_R32_UINT, 0);
            joints(draw);
            for (const auto& mesh : f.meshes) {
                const auto& material = f.materials[size_t(mesh.material)];
                if (material.blend != (pass == 1)) continue;
                ID3D11ShaderResourceView* image = material.image >= 0 && size_t(material.image) < f.textures.size() ? f.textures[size_t(material.image)].Get() : nullptr;
                const auto own = [&](int at) { return at >= 0 && size_t(at) < f.textures.size() ? f.textures[size_t(at)].Get() : nullptr; };
                ID3D11ShaderResourceView* const bumps = own(material.normalImage), * const shine = own(material.specImage);
                const bool detailed = bumps && shine;           // the fighter's own normal and specular maps
                ID3D11ShaderResourceView* maps[4] = {image ? image : r.whiteSrv.Get(), r.whiteSrv.Get(), detailed ? bumps : r.flatNormalSrv.Get(), detailed ? shine : r.neutralOrmSrv.Get()};
                if (SUCCEEDED(c->Map(r.materialCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
                    MaterialCB cb{};
                    std::memcpy(cb.base, material.base, sizeof(cb.base));
                    cb.emissive[3] = material.roughness;
                    cb.mparams[3] = material.cutoff;
                    cb.surf[0] = 1; cb.surf[1] = detailed ? material.detail : 0.0f; cb.surf[2] = .9f; cb.surf[3] = detailed ? 1.0f : 0.0f;
                    std::memcpy(map.pData, &cb, sizeof(cb));
                    c->Unmap(r.materialCb.Get(), 0);
                }
                c->PSSetShaderResources(0, 4, maps);
                ID3D11SamplerState* const edge = r.edgeSampler[(material.clampS ? 1 : 0) | (material.clampT ? 2 : 0)].Get();
                c->PSSetSamplers(0, 1, &edge);
                c->RSSetState(material.doubleSided ? r.cullNone.Get() : r.cullBack.Get());
                c->DrawIndexedInstanced(mesh.indexCount, 1, mesh.firstIndex, INT(mesh.firstVertex), draw.instance);
                c->PSSetSamplers(0, 1, samplers);            // back to repeating for the level
                ++draws; triangles += mesh.indexCount / 3;
            }
        }
        if (!r.avatarDraws.empty()) {
            c->IASetInputLayout(r.sceneLayout.Get()); c->VSSetShader(r.sceneVs.Get(), nullptr, 0);
            c->IASetVertexBuffers(0, 2, vbs, strides, offsets);
            c->IASetIndexBuffer(r.indexBuffer.Get(), DXGI_FORMAT_R32_UINT, 0);
        }
    }
    };
    if (reflections) {
        uploadFrame(mirrorViewProj, mirrorEye, mirrorRight, mirrorUp, mirrorForward, true);
        const D3D11_VIEWPORT half{0, 0, float(r.reflW), float(r.reflH), 0, 1};
        c->RSSetViewports(1, &half);
        ID3D11RenderTargetView* image = r.reflRtv.Get();
        c->OMSetRenderTargets(1, &image, r.reflDsv.Get());
        c->ClearDepthStencilView(r.reflDsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
        scenePass(r.mirrorBatches, mirrorCount, nullptr);
        c->OMSetRenderTargets(0, nullptr, nullptr);
        c->PSSetShaderResources(0, 6, none);
        c->GenerateMips(r.reflSrv.Get());
        uploadFrame(viewProj, frame.eye, right, up, forward, false);
    }
    const D3D11_VIEWPORT full{0, 0, w, h, 0, 1};
    c->RSSetViewports(1, &full);
    ID3D11RenderTargetView* color = r.colorRtv.Get();
    c->OMSetRenderTargets(1, &color, r.depthDsv.Get());
    c->ClearDepthStencilView(r.depthDsv.Get(), D3D11_CLEAR_DEPTH, 1, 0);
    scenePass(r.batches, batches, reflections ? r.reflSrv.Get() : nullptr);
    // world text, then additive glows
    auto textPass = [&](uint32_t first, uint32_t count, ID3D11BlendState* blend, const Mat4& matrix) {
        if (!count) return;
        if (SUCCEEDED(c->Map(r.textCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) { std::memcpy(map.pData, &matrix, sizeof(matrix)); c->Unmap(r.textCb.Get(), 0); }
        c->OMSetBlendState(blend, nullptr, 0xFFFFFFFF);
        c->Draw(count, first);
        ++draws; triangles += count / 3;
    };
    c->PSSetShaderResources(0, 6, none);                // the shadow map must not stay bound past this pass
    c->IASetInputLayout(r.textLayout.Get());
    ID3D11Buffer* textVb = r.textBuffer.Get();
    const UINT textStride = sizeof(TextVertex), zero = 0;
    c->IASetVertexBuffers(0, 1, &textVb, &textStride, &zero);
    c->VSSetShader(r.textVs.Get(), nullptr, 0); c->PSSetShader(r.textPs.Get(), nullptr, 0);
    ID3D11ShaderResourceView* atlas = r.atlasSrv.Get();
    c->PSSetShaderResources(0, 1, &atlas);
    c->RSSetState(r.cullNone.Get());
    c->OMSetDepthStencilState(r.depthRead.Get(), 0);
    if (videoEnd) {
        c->PSSetShader(r.videoPs.Get(), nullptr, 0); c->PSSetShaderResources(0, 1, &frame.video);
        textPass(0, videoEnd, r.opaque.Get(), viewProj);
        c->PSSetShader(r.textPs.Get(), nullptr, 0); c->PSSetShaderResources(0, 1, &atlas);
    }
    textPass(videoEnd, worldText - videoEnd, r.alpha.Get(), viewProj);
    textPass(worldText, glowEnd - worldText, r.additive.Get(), viewProj);

    // ---- resolve, tone map and HUD onto the caller's target
    c->OMSetRenderTargets(0, nullptr, nullptr);
    if (r.samples > 1) c->ResolveSubresource(r.resolveTex.Get(), 0, r.colorTex.Get(), 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
    else c->CopyResource(r.resolveTex.Get(), r.colorTex.Get());
    c->OMSetDepthStencilState(r.depthOff.Get(), 0);
    c->OMSetBlendState(r.opaque.Get(), nullptr, 0xFFFFFFFF);
    c->RSSetState(r.cullNone.Get());
    c->IASetInputLayout(nullptr);
    c->VSSetShader(r.screenVs.Get(), nullptr, 0);
    ID3D11SamplerState* clamp = r.clampSampler.Get();
    c->PSSetSamplers(0, 1, &clamp);
    if (frame.bloom) {
        const D3D11_VIEWPORT quarter{0, 0, float(r.bloomW), float(r.bloomH), 0, 1};
        c->RSSetViewports(1, &quarter);
        auto blit = [&](ID3D11PixelShader* shader, ID3D11ShaderResourceView* from, ID3D11RenderTargetView* to, float dx, float dy) {
            Mat4 step{};
            step.m[0][0] = dx; step.m[0][1] = dy;
            if (SUCCEEDED(c->Map(r.textCb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) { std::memcpy(map.pData, &step, sizeof(step)); c->Unmap(r.textCb.Get(), 0); }
            c->PSSetShaderResources(0, 1, none);
            c->OMSetRenderTargets(1, &to, nullptr);
            c->PSSetShaderResources(0, 1, &from);
            c->PSSetShader(shader, nullptr, 0);
            c->Draw(3, 0);
            ++draws;
        };
        blit(r.brightPs.Get(), r.resolveSrv.Get(), r.bloomRtv[0].Get(), 1 / w, 1 / h);
        for (float reach : {1.0f, 2.5f}) {
            blit(r.blurPs.Get(), r.bloomSrv[0].Get(), r.bloomRtv[1].Get(), reach / float(r.bloomW), 0);
            blit(r.blurPs.Get(), r.bloomSrv[1].Get(), r.bloomRtv[0].Get(), 0, reach / float(r.bloomH));
        }
        c->PSSetShaderResources(0, 1, none);
    }
    c->OMSetRenderTargets(1, &target, nullptr);
    c->RSSetViewports(1, &vp);
    c->PSSetShader(r.tonePs.Get(), nullptr, 0);
    ID3D11ShaderResourceView* post[3] = {r.resolveSrv.Get(), frame.hud ? frame.hud : r.whiteSrv.Get(), frame.bloom ? r.bloomSrv[0].Get() : r.whiteSrv.Get()};
    if (frame.video && frame.videoFull) { post[0] = frame.video; c->PSSetShader(r.videoFullPs.Get(), nullptr, 0); }
    c->PSSetShaderResources(0, 3, post);
    c->Draw(3, 0);
    ++draws;
    if (r.textCount > glowEnd) {
        const Mat4 pixels{{{2 / vp.Width, 0, 0, 0}, {0, -2 / vp.Height, 0, 0}, {0, 0, 1, 0}, {-1, 1, 0, 1}}};
        c->IASetInputLayout(r.textLayout.Get());
        c->IASetVertexBuffers(0, 1, &textVb, &textStride, &zero);
        c->VSSetShader(r.textVs.Get(), nullptr, 0); c->PSSetShader(r.textPs.Get(), nullptr, 0);
        c->PSSetShaderResources(0, 6, none);
        c->PSSetShaderResources(0, 1, &atlas);
        textPass(glowEnd, r.textCount - glowEnd, r.alpha.Get(), pixels);
    }
    if (timing) { c->End(r.end[q].Get()); c->End(r.disjoint[q].Get()); r.queryBusy[q] = true; r.queryNext = (q + 1) % kQueries; }
    // finished queries, oldest first, without waiting for any
    for (int i = 0; i < kQueries; ++i) {
        const int k = (r.queryNext + i) % kQueries;
        if (!r.queryBusy[k]) continue;
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
        UINT64 a = 0, b = 0;
        if (c->GetData(r.disjoint[k].Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) break;
        if (c->GetData(r.begin[k].Get(), &a, sizeof(a), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) break;
        if (c->GetData(r.end[k].Get(), &b, sizeof(b), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) break;
        if (!dj.Disjoint && dj.Frequency) r.stats.gpuMs = float(double(b - a) * 1000.0 / double(dj.Frequency));
        r.queryBusy[k] = false;
    }

    // ---- restore
    c->PSSetShaderResources(0, 6, none);
    c->IASetInputLayout(s.layout); c->IASetPrimitiveTopology(s.topology);
    c->IASetVertexBuffers(0, 2, s.vb, s.stride, s.offset); c->IASetIndexBuffer(s.ib, s.ibFormat, s.ibOffset);
    c->VSSetShader(s.vs, nullptr, 0); c->PSSetShader(s.ps, nullptr, 0); c->GSSetShader(s.gs, nullptr, 0);
    c->HSSetShader(s.hs, nullptr, 0); c->DSSetShader(s.ds, nullptr, 0);
    c->VSSetConstantBuffers(0, 4, s.vsCb); c->PSSetConstantBuffers(0, 3, s.psCb);
    c->PSSetShaderResources(0, 7, s.srv); c->PSSetSamplers(0, 4, s.sampler);
    c->RSSetState(s.rs); c->RSSetViewports(s.viewports, s.viewport); c->RSSetScissorRects(s.rects, s.rect);
    c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, s.rtv, s.dsv);
    c->OMSetBlendState(s.blend, s.factor, s.mask); c->OMSetDepthStencilState(s.depth, s.stencilRef);
    auto release = [](IUnknown* p) { if (p) p->Release(); };
    release(s.layout); release(s.ib); release(s.vs); release(s.ps); release(s.gs); release(s.hs); release(s.ds);
    release(s.rs); release(s.dsv); release(s.blend); release(s.depth);
    for (auto* p : s.vb) release(p);
    for (auto* p : s.vsCb) release(p);
    for (auto* p : s.psCb) release(p);
    for (auto* p : s.srv) release(p);
    for (auto* p : s.sampler) release(p);
    for (auto* p : s.rtv) release(p);

    LARGE_INTEGER t1;
    QueryPerformanceCounter(&t1);
    r.stats.cpuMs = float(double(t1.QuadPart - t0.QuadPart) * 1000.0 / double(r.frequency.QuadPart));
    r.stats.draws = draws; r.stats.triangles = triangles; r.stats.instances = dynamicEnd + uint32_t(r.avatarDraws.size()); r.stats.culled = culled;
    r.stats.width = r.width; r.stats.height = r.height; r.stats.samples = r.samples;
    r.stats.textureBytes = r.sceneTextureBytes + r.targetBytes + uint64_t(kAtlasW) * kAtlasH + uint64_t(kShadowSize) * kShadowSize * 2;
    return true;
}
} // namespace lounge_render
#endif
