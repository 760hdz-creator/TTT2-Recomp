// The free camera (forge #18): offline fights only. F8, or both sticks pressed in, stops the fight and hands the camera
// over; the same again gives everything back.
//
// - The camera manager M is [[sub_822569E0()] + 724]; its camera set S = [M+436] holds 12 cameras at S+340 and the index of
//   the one on screen at S+316. A camera's picture is at +16: eye, target, up (16 bytes each), near +48, far +52, field of
//   view in degrees +56, shape +60. sub_82545EE0(camera) makes its matrices (+96, +160, +224) from that.
// - sub_82542338(M, move) is the frame's camera update: it ends with sub_82545EE0 for the camera on screen and for slots 2
//   and 3, then hands the +160 matrix on (sub_82295608). So ours goes in just before the matrices are made, and the
//   game's own values go back when the next update starts: the game's camera never moves on from ours.
// - The fight stands still through the battle tick's own argument (sub_822D36C8, r3 = paused, diag_hooks.cpp), as under
//   the pause menu; leaving the whole update out would leave the fighters out of the picture. A paused fight's picture is
//   drawn once and kept (sub_82263B28 counts on the render task's +160 flag), so the flag is cleared
//   after the tick while we hold it.
// - HUD: the finished picture is copied to colour base 0 and the 2D sprites are blended onto it with no depth test;
//   those draws are left out (gpu_render.cpp, PhotoHidesHud).
// While an online session exists none of this happens.
#include "kernel_shared.h"
#include "toast.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

extern "C" PPC_FUNC(__imp__sub_82542338);
extern "C" PPC_FUNC(__imp__sub_82545EE0);

bool XSessionAnyActive();               // xsession.cpp
void MushroomCamera(uint8_t* base, uint32_t camera);                         // mushroom.cpp: its matrices are made
uint16_t HostPhysicalControllerButtons();                                    // kernel_xam.cpp: no keyboard
void HostControllerAnalog(float& stickX, float& stickY, float& leftTrigger, float& rightTrigger);
void HostControllerRightStick(float& x, float& y);

namespace
{
constexpr uint32_t kShot = 16, kShotBytes = 60;     // eye .. field of view
constexpr uint32_t kRenderTask = 0x82E6B6F8;        // -> the render task; +640: the fight is paused
constexpr float kDeg = 3.14159265f / 180;

// The game's main thread only, unless atomic.
std::atomic<bool> g_on{ false }, g_hud{ true };
std::atomic<bool> g_releasing{ false };             // left by a button that is still down: not the fight's
std::atomic<int64_t> g_lastTick{ 0 };               // ms: a fight is on while its ticks come
bool g_held = false;                                // this tick is ours to hold
bool g_run = false, g_step = false;                 // the fight goes on / for one tick
bool g_placed = false;                              // pos .. fov are set (from the game's camera at the first frame)
float g_pos[3], g_yaw, g_pitch, g_fov;
uint32_t g_camera = 0, g_onScreen = 0;              // the camera whose own values are in g_saved; the set being updated
uint8_t g_saved[kShotBytes];

bool Foreground()
{
    DWORD process = 0;
    const HWND w = GetForegroundWindow();
    if (w) GetWindowThreadProcessId(w, &process);
    return w && process == GetCurrentProcessId();
}
int64_t NowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
float GetF(uint8_t* base, uint32_t a) { const uint32_t v = PPC_LOAD_U32(a); float f; std::memcpy(&f, &v, 4); return f; }
void PutF(uint8_t* base, uint32_t a, float f) { uint32_t v; std::memcpy(&v, &f, 4); PPC_STORE_U32(a, v); }

void ShowHelp()
{
    toast::Note n;
    n.title = "FREE CAMERA";
    n.lines = { "Move: left stick, LT / RT  (W A S D, Q / E)", "Look: right stick  (arrow keys)", "Zoom: LB / RB  (Page Up / Down)",
                "A / Space: fight goes on or stops", "X / F: one frame    Y / H: hide the HUD", "B / F8: leave" };
    toast::Show(n, 8000);
}

void Leave() { g_on = false; g_hud = true; g_run = g_step = false; toast::Hide(); }

// The frame's controls: once a battle tick.
void Controls(bool gamePaused)
{
    static uint16_t lastPad = 0;
    static uint32_t lastKeys = 0;
    const bool front = Foreground();
    auto key = [&](int vk) { return front && (GetAsyncKeyState(vk) & 0x8000) != 0; };
    const uint16_t pad = HostPhysicalControllerButtons();
    const uint32_t keys = (key(VK_F8) ? 1u : 0) | (key(VK_SPACE) ? 2u : 0) | (key('F') ? 4u : 0) | (key('H') ? 8u : 0);
    const uint16_t hit = pad & ~lastPad;
    const uint32_t keyHit = keys & ~lastKeys;
    const bool sticks = (pad & 0x00C0) == 0x00C0 && (lastPad & 0x00C0) != 0x00C0;
    lastPad = pad; lastKeys = keys;
    if (!g_on)
    {
        if (gamePaused || !(sticks || (keyHit & 1))) return;
        g_on = true; g_hud = true; g_placed = g_run = g_step = false;
        ShowHelp();
        return;
    }
    if (sticks || (keyHit & 1) || (hit & 0x2000)) { g_releasing = true; Leave(); return; }
    if ((hit & 0x1000) || (keyHit & 2)) g_run = !g_run;
    if ((hit & 0x4000) || (keyHit & 4)) { g_run = false; g_step = true; }
    if ((hit & 0x8000) || (keyHit & 8)) { g_hud = !g_hud; if (!g_hud) toast::Hide(); }
    if (!g_placed) return;

    float lx, ly, rx, ry, lt, rt;
    HostControllerAnalog(lx, ly, lt, rt);
    HostControllerRightStick(rx, ry);
    auto pair = [&](int plus, int minus) { return float(key(plus)) - float(key(minus)); };
    const float speed = key(VK_SHIFT) ? 150.f : 50.f;
    const float side = (lx + pair('D', 'A')) * speed, ahead = (ly + pair('W', 'S')) * speed;
    const float rise = (rt - lt + pair('E', 'Q')) * speed;
    const float turn = g_fov / 50 * 1.6f;                        // zoomed in: finer
    g_yaw -= (rx + pair(VK_RIGHT, VK_LEFT)) * turn;
    g_pitch = std::clamp(g_pitch + (ry + pair(VK_UP, VK_DOWN)) * turn, -85.f, 85.f);
    g_fov = std::clamp(g_fov + ((pad & 0x0100) ? .6f : 0) - ((pad & 0x0200) ? .6f : 0) + pair(VK_NEXT, VK_PRIOR) * .6f, 8.f, 110.f);
    // yaw 0 looks along -z; right of it is +x
    const float s = std::sin(g_yaw * kDeg), c = std::cos(g_yaw * kDeg), p = std::cos(g_pitch * kDeg);
    g_pos[0] += -s * p * ahead + c * side;
    g_pos[1] += std::sin(g_pitch * kDeg) * ahead + rise;
    g_pos[2] += -c * p * ahead - s * side;
}
}

// The battle tick starts (diag_hooks.cpp): true = run it paused.
bool PhotoHoldsFight(bool gamePaused)
{
    g_held = false;
    g_lastTick = NowMs();
    if (XSessionAnyActive()) { if (g_on) Leave(); return false; }
    Controls(gamePaused);
    if (!g_on || g_run) return false;
    if (g_step) { g_step = false; return false; }
    return g_held = true;
}

// The battle tick is done: its last call has marked the fight as paused for the renderer.
void PhotoTickDone(uint8_t* base)
{
    if (g_held) PPC_STORE_U8(PPC_LOAD_U32(kRenderTask) + 640, 0);
}

namespace { bool Active() { return g_on && NowMs() - g_lastTick < 500; } }
bool PhotoOwnsInput()                   // the pad's reader: the game gets nothing
{
    if (g_releasing && (HostPhysicalControllerButtons() == 0 || NowMs() - g_lastTick >= 500 || XSessionAnyActive())) g_releasing = false;
    return g_releasing || Active();
}
bool PhotoHidesHud() { return !g_hud && Active(); }                       // the renderer

PPC_FUNC(sub_82542338)
{
    if (g_camera) { std::memcpy(base + g_camera + kShot, g_saved, kShotBytes); g_camera = 0; }
    const uint32_t set = PPC_LOAD_U32(ctx.r3.u32 + 436), move = ctx.r4.u32;
    if (!Active())                      // off, or the fight is over
    {
        if (g_on) Leave();
        __imp__sub_82542338(ctx, base);
        MushroomCamera(base, PPC_LOAD_U32(set + 340 + PPC_LOAD_U32(set + 316) * 4));
        return;
    }
    g_onScreen = set;
    __imp__sub_82542338(ctx, base);
    if (!move && !g_camera)             // held: the update leaves the matrices as they are
    {
        const uint32_t camera = PPC_LOAD_U32(set + 340 + PPC_LOAD_U32(set + 316) * 4);
        ctx.r3.u64 = camera;
        sub_82545EE0(ctx, base);
        ctx.r3.u64 = camera + 160;
        sub_82295608(ctx, base);
    }
    g_onScreen = 0;
    MushroomCamera(base, PPC_LOAD_U32(set + 340 + PPC_LOAD_U32(set + 316) * 4));
}

PPC_FUNC(sub_82545EE0)
{
    const uint32_t camera = ctx.r3.u32;
    if (g_onScreen && !g_camera && camera == PPC_LOAD_U32(g_onScreen + 340 + PPC_LOAD_U32(g_onScreen + 316) * 4))
    {
        const uint32_t p = camera + kShot;
        float eye[3], to[3];
        for (int i = 0; i < 3; ++i) { eye[i] = GetF(base, p + i * 4); to[i] = GetF(base, p + 16 + i * 4); }
        if (!g_placed)
        {
            const float x = to[0] - eye[0], y = to[1] - eye[1], z = to[2] - eye[2];
            std::memcpy(g_pos, eye, sizeof(eye));
            g_yaw = std::atan2(-x, -z) / kDeg;
            g_pitch = std::atan2(y, std::sqrt(x * x + z * z)) / kDeg;
            g_fov = GetF(base, p + 56);
            g_placed = true;
        }
        std::memcpy(g_saved, base + p, kShotBytes);
        g_camera = camera;
        const float c = std::cos(g_pitch * kDeg);
        const float dir[3] = { -std::sin(g_yaw * kDeg) * c, std::sin(g_pitch * kDeg), -std::cos(g_yaw * kDeg) * c };
        // the target stays as far away as the game's (the fighters): the picture is sharp there
        float away = 0;
        for (int i = 0; i < 3; ++i) away += (to[i] - g_pos[i]) * dir[i];
        away = (std::max)(away, 500.f);
        for (int i = 0; i < 3; ++i)
        {
            PutF(base, p + i * 4, g_pos[i]);
            PutF(base, p + 16 + i * 4, g_pos[i] + dir[i] * away);
            PutF(base, p + 32 + i * 4, i == 1 ? 1.f : 0.f);
        }
        PutF(base, p + 56, g_fov);
    }
    __imp__sub_82545EE0(ctx, base);
}
