"""Standalone lounge layout, input, status and painter checks; no game assets required."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from test_vcmpgtuh import compile_one

KERNEL = Path(__file__).resolve().parents[1] / "src/runtime/kernel"
CHECKER = r'''
#include "lounge_view.h"
#include <cstdio>
#include <cmath>
using namespace lounge_view;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
    int checks = 0;
    CHECK(CabinetPosition(0).x == -22 && CabinetPosition(4).x == -10);
    CHECK(CabinetPosition(5).z == -14 && CabinetPosition(9).x == -10);
    CHECK(CabinetPosition(10).x == 10 && CabinetPosition(14).x == 22);
    CHECK(CabinetPosition(19).x == 22 && CabinetPosition(19).z == -14);
    CHECK(SeatPosition(0, 0).z < CabinetPosition(0).z);
    CHECK(SeatPosition(5, 1).z > CabinetPosition(5).z);
    CHECK(BenchPosition(0).x == -18 && BenchPosition(5).x == 18);
    CHECK(Select(0, -1, 0) == 4 && Select(0, 0, -1) == 15);
    CHECK(Select(19, 1, 0) == 15 && Select(19, 0, 1) == 4);
    CHECK(Status(false, 0, false, false) == CabinetStatus::Empty);
    CHECK(Status(false, 1, true, false) == CabinetStatus::Waiting);
    CHECK(Status(false, 2, false, false) == CabinetStatus::Waiting);
    CHECK(Status(false, 2, true, false) == CabinetStatus::Waiting);
    CHECK(Status(false, 2, true, true) == CabinetStatus::Ready);
    CHECK(Status(true, 2, true, true) == CabinetStatus::Playing);
    std::array<Card, 20> cards{};
    CHECK(Featured(cards) == -1);
    cards[2].status = CabinetStatus::Playing; cards[2].queue = 1;
    cards[7].status = CabinetStatus::Playing; cards[7].queue = 3;
    CHECK(Featured(cards) == 7);
    cards[7].status = CabinetStatus::Empty;
    CHECK(Featured(cards) == 2);
    cards[2].status = CabinetStatus::Empty;
    CHECK(Featured(cards) == -1);
    Local local;
    CHECK(local.position.z == -28 && NearestCabinet(local.position) == -1);
    Move(local, 1, 1, false, 0.1f);
    CHECK(std::abs(std::hypot(local.position.x, local.position.z + 28) - 0.3f) < 0.0001f);
    local = {}; Move(local, 0, 1, true, 0.1f);
    CHECK(std::abs(local.position.z + 27.4f) < 0.0001f);
    local = {}; Move(local, 0, 1, true, 10.0f);
    CHECK(local.position.z <= -27.4f); // stalled frames cannot teleport
    local = {}; Move(local, 0, 1, true, -1.0f);
    CHECK(local.position.z == -28);
    local.position = {-22, 0, 8};
    CHECK(NearestCabinet(local.position) == 0);
    for (int i = 0; i < 100; ++i) Move(local, 0, 1, true, .1f);
    CHECK(local.position.z < 9); // cabinet collision
    local.position = {0, 0, 0};
    for (int i = 0; i < 200; ++i) Move(local, 1, 0, true, .1f);
    CHECK(local.position.x <= 27);
    CHECK(NearestBench(BenchPosition(5)) == 5);
    // leaving a seat or a bench: in front of it, on the floor
    Vec3 up = StandUp(SeatPosition(0, 0), CabinetFacing(0), lounge_level::Active().seatStandOff);
    CHECK(up.y == 0 && std::abs(up.z - (SeatPosition(0, 0).z - .8f)) < 1e-4f && std::abs(up.x - SeatPosition(0, 0).x) < 1e-4f);
    up = StandUp(BenchPosition(4), BenchFacing(4), lounge_level::Active().benchStandOff);
    CHECK(up.y == 0 && std::abs(up.x - 16.9f) < 1e-4f);
    // a level file: its own floor, ramp, step limit, blockers and camera clip
    {
        using namespace lounge_level;
        LevelData level = Fallback();
        level.spawn = {{0, 0, 0}, 0};
        level.walk.push_back({{0, -.5f, 0}, {10, .5f, 10}});                       // floor, top at y 0
        level.walk.push_back({{0, .5f, 14}, {10, .5f, 2}});                        // terrace, top at y 1, z 12..16
        Surface ramp{{-5, 0, 11}, {2, .05f, std::sqrt(2.0f) / 2 * 2}};             // z 10..12, rising 0 to 1 towards +z
        const float k = std::sqrt(.5f);
        ramp.ay = {0, k, -k}; ramp.az = {0, k, k};
        ramp.center = Vec3{-5, .5f, 11} - ramp.ay * ramp.half.y;
        ramp.half.z = std::sqrt(2.0f);
        level.walk.push_back(ramp);
        level.blockers.push_back({{5, 1, 0}, {1, 1, 1}, 0});
        SetActive(level);
        CHECK(Active().native && Active().serial == 1);
        float h = -1;
        CHECK(GroundHeight(Active(), 0, 0, 0, h) && h == 0);
        CHECK(!GroundHeight(Active(), 20, 0, 0, h));                               // off the floor
        CHECK(!GroundHeight(Active(), 0, 13, 0, h));                               // terrace is 1 m up: too high a step
        CHECK(GroundHeight(Active(), 0, 13, 1, h) && std::abs(h - 1) < 1e-4f);
        CHECK(GroundHeight(Active(), -5, 11, .4f, h) && std::abs(h - .5f) < 1e-3f); // half way up the ramp
        CHECK(Blocked(Active(), {4.2f, 0, 0}) && !Blocked(Active(), {3.5f, 0, 0}));
        CHECK(!Blocked(Active(), {5, 2, 0}));                                      // standing on top of it
        lounge_view::Local l; l.position = {0, 0, 0};
        for (int i = 0; i < 100; ++i) lounge_view::Move(l, 1, 0, true, .1f);
        CHECK(l.position.x > 3.5f && l.position.x < 3.7f);                         // stops at the blocker
        l.position = {0, 0, 0};
        for (int i = 0; i < 100; ++i) lounge_view::Move(l, 0, 1, true, .1f);
        CHECK(l.position.z > 9.4f && l.position.z <= 10.0f && l.position.y == 0);   // floor edge: terrace too high
        l.position = {-5, 0, 0};
        for (int i = 0; i < 100; ++i) lounge_view::Move(l, 0, 1, true, .1f);
        CHECK(l.position.z > 15.4f && std::abs(l.position.y - 1) < 1e-3f);         // up the ramp to the terrace
        for (int i = 0; i < 100; ++i) lounge_view::Move(l, 0, -1, true, .1f);
        CHECK(l.position.y == 0);                                                  // and back down
        CHECK(std::abs(ClipCamera(Active(), {0, 1, 0}, {8, 1, 0}) - .5f) < 1e-4f);
        CHECK(ClipCamera(Active(), {0, 1, 0}, {0, 1, 8}) == 1);
        CHECK(ClipCamera(Active(), {0, 3, 0}, {8, 3, 0}) == 1);
        UseFallback();
        CHECK(!Active().native && CabinetPosition(0).x == -22);
    }
    std::printf("PASS %d lounge layout/status/movement checks\n", checks);
}
'''
PAINTER = r'''
#include "lounge_view.cpp"
#include <cstdio>
#include <fstream>
using namespace lounge_view;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main(int argc, char** argv) {
    int checks = 0;
    std::vector<uint32_t> pixels;
    uint64_t serial = 0;
    CHECK(!Paint(pixels, serial));
    View view;
    view.visible = true; view.connected = true; view.members = 2;
    view.cards[0].players = {"PLAYER ONE", "PLAYER TWO"};
    view.cards[0].status = CabinetStatus::Waiting;
    Publish(view);
    CHECK(Paint(pixels, serial));
    CHECK(pixels.size() == Width * Height);
    CHECK(pixels[0] != pixels[360 * Width + 640]);
    CHECK((pixels[100] >> 24) == 255);
    const auto grid = pixels;
    if (argc > 1) std::ofstream(std::string(argv[1])+"/grid.bgra", std::ios::binary).write(reinterpret_cast<const char*>(pixels.data()), pixels.size()*4);
    const auto old = serial;
    Publish(view);
    CHECK(Paint(pixels, serial) && serial == old); // unchanged view keeps cached texture
    view.grid = false;
    Publish(view);
    CHECK(Paint(pixels, serial) && serial != old && pixels != grid);
    if (argc > 1) std::ofstream(std::string(argv[1])+"/courtyard.bgra", std::ios::binary).write(reinterpret_cast<const char*>(pixels.data()), pixels.size()*4);
    view.local.position = {0, 0, 22}; view.local.cameraYaw = 3.14f;
    Publish(view);
    CHECK(Paint(pixels, serial)); // near-plane clipping must be safe
    view.visible = false; Publish(view);
    CHECK(!Paint(pixels, serial));
    CHECK(!Available());
    SetAvailable(true); CHECK(Available());
    SetAvailable(false); CHECK(!Available());
    // the native renderer's overlay: panels opaque, background clear, text edges in between; colours and screen text
    Native native;
    CHECK(!CurrentNative(native));
    std::vector<uint32_t> overlay; uint64_t overlaySerial = 0;
    CHECK(!PaintOverlay(overlay, overlaySerial));
    view = {}; view.visible = true; view.connected = true; view.native = true; view.members = 3;
    view.cards[0].players = {"PLAYER ONE", ""};  view.cards[0].status = CabinetStatus::Waiting;
    view.cards[1].players = {"A", "B"};          view.cards[1].status = CabinetStatus::Waiting;
    view.cards[2].players = {"A", "B"};          view.cards[2].status = CabinetStatus::Waiting; view.cards[2].queue = 1;
    Publish(view);
    CHECK(PaintOverlay(overlay, overlaySerial) && overlay.size() == Width * Height);
    CHECK((overlay[5 * Width + 1270] >> 24) == 0 && (overlay[5 * Width + 1270] & 0xFFFFFF) == 0);   // empty corner: clear
    CHECK((overlay[200 * Width + 100] >> 24) == 255);                                               // a cabinet card: opaque
    size_t partial = 0, clear = 0;
    for (uint32_t p : overlay) { const uint32_t a = p >> 24; partial += a > 0 && a < 255; clear += a == 0; }
    CHECK(partial > 500 && clear > Width * Height / 4);
    for (uint32_t p : overlay) {                                                                    // premultiplied: no channel above alpha
        const uint32_t a = p >> 24;
        if ((p & 0xFF) > a + 2 || ((p >> 8) & 0xFF) > a + 2 || ((p >> 16) & 0xFF) > a + 2) { std::fprintf(stderr, "FAIL overlay not premultiplied\n"); return 1; }
    }
    const auto overlayOld = overlaySerial;
    CHECK(PaintOverlay(overlay, overlaySerial) && overlaySerial == overlayOld);
    view.grid = false; view.nearCabinet = 0; Publish(view);
    CHECK(PaintOverlay(overlay, overlaySerial) && overlaySerial != overlayOld);
    CHECK((overlay[540 * Width + 640] >> 24) == 255 && (overlay[300 * Width + 640] >> 24) == 0);    // the prompt box; the courtyard shows through
    if (argc > 1) std::ofstream(std::string(argv[1])+"/overlay.bgra", std::ios::binary).write(reinterpret_cast<const char*>(overlay.data()), overlay.size()*4);
    CHECK(CurrentNative(native) && native.visible && !native.grid);
    CHECK(native.cabinetColor[0][0] == 1.0f && native.cabinetColor[0][1] == .62f);                  // one seated: amber
    CHECK(native.cabinetColor[1][2] == 1.0f && native.cabinetColor[2][0] == .65f);                  // two seated: blue; queue: purple
    CHECK(native.cabinetColor[3][1] == .85f);                                                       // empty: green
    CHECK(std::string(native.screen[0]) == "NO ACTIVE MATCH" && std::string(native.screen[1]) == "3 PLAYERS IN THE LOUNGE");
    view.cards[2].status = CabinetStatus::Playing; view.cards[2].next[0] = "C"; Publish(view);
    CHECK(CurrentNative(native) && native.cabinetColor[2][0] == 1.0f && native.cabinetColor[2][1] == .16f);   // playing: red
    CHECK(std::string(native.screen[0]) == "FEATURED MATCH  /  CABINET 03" && std::string(native.screen[1]) == "A  VS  B" && std::string(native.screen[2]) == "NEXT UP: C");
    view.visible = false; Publish(view);
    CHECK(!CurrentNative(native) && !PaintOverlay(overlay, overlaySerial));
    std::printf("PASS %d lounge painter/cache checks\n", checks);
}
'''

HOST = r'''
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>
namespace profiles { constexpr size_t kMaxName = 24; }
namespace xlive { uint64_t LocalPeerId() { return 1; } }
namespace toast { struct Note { std::string title; std::vector<std::string> lines; }; void Show(const Note&, int) {} }
void XSocketSendLounge(uint64_t, const uint8_t*, size_t) {}
@CORE@
@ACTION@
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
    int checks = 0;
    g.host = true; g.phase = Phase::In;
    g.members = {{1,"ONE",0},{2,"TWO",0},{3,"THREE",0},{4,"FOUR",0}};
    std::vector<Out> out;
    auto action = [&](uint64_t peer, int cabinet, Action a) {
        Writer w(Act); w.U8(uint8_t(cabinet)); w.U8(a);
        Reader r(w.b.data()+2, w.b.size()-2); HostHandleLocked(peer, Act, r, out);
    };
    action(1,0,Sit); action(2,0,Sit);
    CHECK(g.cab[0].seat[0] == 1 && g.cab[0].seat[1] == 2);
    CHECK(g.cab[0].state == Open && !g.startPending);
    action(1,0,Ready);
    CHECK(g.cab[0].state == Open && g.cab[0].ready[0] && !g.cab[0].ready[1]);
    action(1,0,Ready); CHECK(!g.cab[0].ready[0]);
    action(2,0,Ready); CHECK(g.cab[0].state == Open);
    action(1,0,Ready); CHECK(g.cab[0].state == Playing && g.startPending);
    CabinetAction(1, false); CHECK(g.cab[1].seat[0] == 0);
    action(3,0,Sit); action(4,0,Sit); action(3,0,Sit);
    CHECK(g.cab[0].queue == std::vector<uint64_t>({3,4}));
    g.cab[0].winner = 2; FinishLocked(0, out);
    CHECK(g.cab[0].seat[1] == 2 && g.cab[0].seat[0] == 3);
    CHECK(g.cab[0].queue == std::vector<uint64_t>({4,1}));
    CHECK(!g.cab[0].ready[0] && !g.cab[0].ready[1] && g.cab[0].state == Open);
    auto snapshot = SnapshotLocked();
    g.cab[0] = {};
    Reader r(snapshot.b.data()+2,snapshot.b.size()-2); ApplySnapshotLocked(r);
    CHECK(g.cab[0].seat[0] == 3 && g.cab[0].seat[1] == 2 && g.cab[0].queue.size() == 2);
    CabinetAction(-1, false); CabinetAction(20, false);
    CHECK(g.cab[0].seat[0] == 3);
    // a match that never started (kNeverStarted): both stay seated, readiness reset, no rotation, no result
    auto result = [&](uint64_t peer, uint32_t match, uint64_t winner) {
        Writer w(Result); w.U8(0); w.U32(match); w.U64(winner);
        Reader r(w.b.data()+2, w.b.size()-2); HostHandleLocked(peer, Result, r, out);
    };
    action(3,0,Ready); action(2,0,Ready);
    CHECK(g.cab[0].state == Playing && g.cab[0].match == 2);
    const std::string last = g.cab[0].last;
    result(4, 2, kNeverStarted); CHECK(g.cab[0].state == Playing);   // not a player of it
    result(3, 1, kNeverStarted); CHECK(g.cab[0].state == Playing);   // an older match
    result(3, 2, kNeverStarted);
    CHECK(g.cab[0].state == Open && g.cab[0].seat[0] == 3 && g.cab[0].seat[1] == 2);
    CHECK(!g.cab[0].ready[0] && !g.cab[0].ready[1] && g.cab[0].last == last && g.cab[0].reports == 0);
    CHECK(g.cab[0].queue == std::vector<uint64_t>({4,1}));
    result(2, 2, kNeverStarted);                                       // the other player's report, late
    CHECK(g.cab[0].state == Open && g.cab[0].seat[1] == 2 && g.cab[0].queue.size() == 2);
    action(3,0,Ready); CHECK(g.cab[0].ready[0] && g.cab[0].state == Open);   // ready again
    // a plain winner-0 report still waits for the second, then rotates seat 2
    action(2,0,Ready); CHECK(g.cab[0].state == Playing && g.cab[0].match == 3);
    result(3, 3, 0); CHECK(g.cab[0].state == Playing && g.cab[0].reports == 1);
    result(2, 3, 0);
    CHECK(g.cab[0].state == Open && g.cab[0].last == "MATCH OVER" && g.cab[0].seat[0] == 3 && g.cab[0].seat[1] == 4);
    CHECK(g.cab[0].queue == std::vector<uint64_t>({1,2}));
    // a seated player who left the lounge during a match that never started: the seat is filled from the queue
    action(3,0,Ready); action(4,0,Ready); CHECK(g.cab[0].state == Playing && g.cab[0].match == 4);
    UnseatLocked(4); std::erase_if(g.members, [](const Member& m) { return m.peer == 4; });
    CHECK(g.cab[0].seat[1] == 4);
    result(3, 4, kNeverStarted);
    CHECK(g.cab[0].state == Open && g.cab[0].seat[0] == 3 && g.cab[0].seat[1] == 1 && g.cab[0].queue == std::vector<uint64_t>({2}));
    std::printf("PASS %d live lounge readiness/queue/rotation/request checks\n", checks);
}
'''

INPUT = r'''
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "lounge_view.h"
#include <atomic>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <deque>
#include <mutex>
namespace profiles { constexpr size_t kMaxName = 24; }
namespace xlive { uint64_t LocalPeerId() { return 1; } }
namespace toast { struct Note { std::string title; std::vector<std::string> lines; }; void Show(const Note&, int) {} }
void XSocketSendLounge(uint64_t, const uint8_t*, size_t) {}
@CORE@
struct PPCContext {};
@UI@
std::array<bool, 256> keys{};
uint16_t physical = 0;
bool front = true;
int chats = 0, backs = 0;
namespace menu_host {
constexpr int SoundCancel = 0;
void PlaySound(PPCContext&, uint8_t*, int) {}
void ShowFrame(PPCContext&, uint8_t*, const char*) { ++backs; }
}
bool SysUiBoxBusy() { return false; }
void Enter() {}
void TypeChat() { ++chats; ui.typing = true; }
uint16_t HostControllerButtons() { return physical | (keys['W'] ? 0x0200 : 0) | (keys['S'] ? 0x2000 : 0) | (keys['A'] ? 0x1000 : 0) | (keys['X'] ? 0x8000 : 0); }
uint16_t HostPhysicalControllerButtons() { return physical; }
bool lounge_view::Available() { return true; }
void lounge_view::Publish(const lounge_view::View&) {}
HWND Foreground() { return reinterpret_cast<HWND>(1); }
DWORD Process(HWND, DWORD* p) { *p = GetCurrentProcessId() + (front ? 0 : 1); return 1; }
SHORT Key(int k) { return keys[k] ? SHORT(0x8000) : 0; }
#define GetForegroundWindow Foreground
#define GetWindowThreadProcessId Process
#define GetAsyncKeyState Key
@PRESSED@
@VIEW@
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
    int checks = 0;
    PPCContext ctx;
    g.host = true; g.phase = Phase::In;
    g.members = {{1,"ONE",0},{2,"TWO",0}};
    ui.pageUp = true;
    auto tick = [&](bool idle = true) { ui.viewTickMs = NowMs()-100; ViewFrame(ctx,nullptr,Pressed(),idle); };
    keys[VK_RETURN] = true; tick(); // Entry edge must not seat a player.
    CHECK(g.cab[0].seat[0] == 0);
    keys.fill(false); tick(); keys[VK_RETURN] = true; tick();
    CHECK(g.cab[0].seat[0] == 1);
    tick(); CHECK(!g.cab[0].ready[0]);
    keys.fill(false); tick(); keys['X'] = true; tick();
    CHECK(ui.grid && g.cab[0].seat[0] == 0); // X leaves, not keyboard-mapped Y.
    keys.fill(false); tick(); keys[VK_TAB] = true; tick();
    CHECK(!ui.grid); tick(); CHECK(!ui.grid);
    keys.fill(false); tick();
    float z = ui.local.position.z;
    keys['W'] = true; tick(); CHECK(ui.local.position.z > z && chats == 0);
    keys.fill(false); keys['S'] = true; tick(); CHECK(!ui.grid && backs == 0);
    keys.fill(false); keys['A'] = true; tick(); CHECK(ui.local.position.x < 0 && g.cab[0].seat[0] == 0);
    keys.fill(false); tick(); physical = 0x8000; tick(); CHECK(ui.grid);
    physical = 0; tick(); physical = 0x1000; tick(); CHECK(g.cab[0].seat[0] == 1);
    physical = 0; tick();
    keys['C'] = true; tick(); CHECK(chats == 1);
    tick(false); keys.fill(false); keys[VK_RETURN] = true; tick(false);
    ui.typing = false; g.cab[0].seat[1] = 2;
    tick(); CHECK(!g.cab[0].ready[0]); // Closing a dialog cannot confirm readiness.
    keys.fill(false); tick(); keys[VK_RETURN] = true; tick();
    CHECK(g.cab[0].ready[0] && g.cab[0].state == Open);
    keys.fill(false); tick(); front = false; keys[VK_ESCAPE] = true; tick();
    CHECK(backs == 0);
    front = true; tick(); CHECK(backs == 0);
    keys.fill(false); tick(); keys[VK_ESCAPE] = true; tick(); CHECK(backs == 1);
    // F3 toggles the metrics overlay on its press only
    keys.fill(false); tick(); keys[VK_F3] = true; tick(); CHECK(lounge_view::state::devOverlay.load());
    tick(); CHECK(lounge_view::state::devOverlay.load());
    keys.fill(false); tick(); keys[VK_F3] = true; tick(); CHECK(!lounge_view::state::devOverlay.load());
    keys.fill(false); tick();
    // a level file coming up (or dropping out): the camera takes the level's spawn heading; a seated player stays on
    // their seat, anyone else stands on the spawn
    {
        lounge_level::LevelData level = lounge_level::Fallback();
        level.spawn = {{3, 0, 4}, 1.0f};
        level.walk.push_back({{0, -.5f, 0}, {50, .5f, 50}});
        CHECK(g.cab[0].seat[0] == 1);
        lounge_level::SetActive(level);
        tick();
        CHECK(ui.levelSerial == lounge_level::Active().serial && ui.local.cameraYaw == 1.0f && ui.local.seated);
        CHECK(ui.local.position == lounge_view::SeatPosition(0, 0));
        g.cab[0] = {};                                     // unseated by the host
        lounge_level::UseFallback();
        tick();
        CHECK(ui.levelSerial == 0 && ui.local.position.x == 0 && ui.local.position.z == -28 && ui.local.cameraYaw == 0 && !ui.local.seated);
        lounge_level::SetActive(level);
        tick();
        CHECK(ui.local.position.x == 3 && ui.local.position.y == 0 && ui.local.position.z == 4 && ui.local.bench == -1);
        lounge_level::UseFallback();
        tick();
    }
    std::printf("PASS %d lounge keyboard/controller/focus/dialog checks\n", checks);
}
'''

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--paint", action="store_true")
    parser.add_argument("--host", action="store_true")
    parser.add_argument("--input", action="store_true")
    parser.add_argument("--negative-control", action="store_true", help="Require the input test to reject a broken key-edge guard")
    parser.add_argument("--capture", action="store_true", help="Save painter test PNGs in --work-dir (requires Pillow)")
    args = parser.parse_args()
    if args.negative_control and not args.input:
        parser.error("--negative-control requires --input")
    checker = PAINTER if args.paint else CHECKER
    if args.host or args.input:
        source = (KERNEL / "lounge.cpp").read_text(encoding="utf-8-sig")
        # Compile the production state owner unchanged; only the external transport and toast sinks are inert.
        core = source[source.index("constexpr uint8_t kVersion"):source.index("// ---- joining and leaving")]
        action = source[source.index("void CabinetAction("):source.index("void ViewFrame(")]
        checker = HOST.replace("@CORE@", core).replace("@ACTION@", action)
        if args.input:
            ui = source[source.index("struct RowText"):source.index("std::string Two(")]
            pressed = source[source.index("uint16_t Pressed()"):source.index("constexpr int kEntries")]
            view = source[source.index("lounge_view::View LoungeView()"):source.index("void PageFrame(")]
            checker = INPUT.replace("@CORE@", core).replace("@UI@", ui).replace("@PRESSED@", pressed).replace("@VIEW@", view)
    if args.negative_control:
        guard = "const uint32_t hit = ui.overlayInput ? held & ~ui.keys : 0;"
        assert guard in checker
        checker = checker.replace(guard, "const uint32_t hit = held;")
    with tempfile.TemporaryDirectory(prefix="lounge-test-", dir=args.work_dir) as folder:
        exe = compile_one(Path(folder), "lounge", checker,
                          [KERNEL], "/link gdi32.lib user32.lib" if args.paint else "")
        result = subprocess.run([str(exe)] + ([folder] if args.capture and args.paint else []), capture_output=True, text=True)
        print(result.stdout + result.stderr, end="")
        if args.negative_control:
            if result.returncode == 0 or "FAIL" not in result.stderr:
                raise RuntimeError("Negative control did not fail its assertion")
            print("PASS negative control: broken entry/held-key guard detected")
        else:
            result.check_returncode()
        if args.capture and args.paint:
            from PIL import Image
            for name in ("grid", "courtyard", "overlay"):
                raw = (Path(folder) / (name + ".bgra")).read_bytes()
                Image.frombytes("RGBA", (1280, 720), raw, "raw", "BGRA").save(args.work_dir / ("lounge-" + name + ".png"))

if __name__ == "__main__":
    main()
