"""Standalone lounge layout, input, status and painter checks; no game assets required."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from test_vcmpgtuh import compile_one

KERNEL = Path(__file__).resolve().parents[1] / "src/runtime/kernel"
CHECKER = r'''
#include "lounge_view.h"
#include "lounge_anim.h"
#include "lounge_detail.h"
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
    {   // the other players' poses (lounge_pose.h): the wire form, and the picture going after a pose
        lounge_pose::Pose p; p.position = {-21.37f, .42f, 16.05f}; p.yaw = 2.5f; p.seated = true; p.waving = true;
        p.fighter = lounge_fighters::Pack("jin");
        uint8_t wire[lounge_pose::WireSize]; lounge_pose::Write(p, wire);
        lounge_pose::Pose q;
        CHECK(!lounge_pose::Read(wire, lounge_pose::WireSize - 1, q) && lounge_pose::Read(wire, sizeof(wire), q));
        CHECK(std::abs(q.position.x - p.position.x) < .006f && std::abs(q.position.y - p.position.y) < .006f && std::abs(q.position.z - p.position.z) < .006f);
        CHECK(std::abs(q.yaw - p.yaw) < .001f && q.seated && q.waving && q.fighter == p.fighter);
        // the emote rides in the flags' upper bits: a build without the wheel sends none and reads a wave
        CHECK(q.emote == 0);
        p.emote = lounge_anim::Dance; lounge_pose::Write(p, wire); CHECK(lounge_pose::Read(wire, sizeof(wire), q) && q.emote == lounge_anim::Dance && q.waving && q.seated);
        CHECK((wire[8] & 3) == 3 && lounge_pose::Differs(p, lounge_pose::Pose{p.position, p.yaw, true, true, false, 0, p.fighter}));
        p.waving = false; lounge_pose::Write(p, wire); CHECK(lounge_pose::Read(wire, sizeof(wire), q) && q.emote == 0 && !q.waving);
        wire[8] = uint8_t(2 | (31 << 2)); CHECK(lounge_pose::Read(wire, sizeof(wire), q) && q.waving && q.emote == 0);      // an emote this build does not know
        p.waving = true; p.emote = 0; lounge_pose::Write(p, wire); CHECK(lounge_pose::Read(wire, sizeof(wire), q));
        CHECK(!lounge_pose::Differs(p, q));
        lounge_pose::Pose far = p; far.position.x = 1e9f; far.yaw = NAN; far.fighter = 0x00FFFFFF;   // nonsense in: clamped, no fighter
        lounge_pose::Write(far, wire); CHECK(lounge_pose::Read(wire, sizeof(wire), q));
        CHECK(std::abs(q.position.x - 327.67f) < .01f && q.yaw == 0 && q.fighter == 0);
        // an outfit travels in the fighter's top byte; a number past the last outfit (the mobs' own 0x53) is no fighter
        p.fighter = lounge_fighters::WithOutfit(lounge_fighters::Pack("jin"), 15); lounge_pose::Write(p, wire);
        CHECK(lounge_pose::Read(wire, sizeof(wire), q) && q.fighter == p.fighter && wire[12] == 15 && lounge_pose::Differs(p, lounge_pose::Pose{p.position, p.yaw, true, true, false, 0, lounge_fighters::Pack("jin")}));
        wire[12] = 16; CHECK(lounge_pose::Read(wire, sizeof(wire), q) && q.fighter == 0);
        wire[12] = 0x53; CHECK(lounge_pose::Read(wire, sizeof(wire), q) && q.fighter == 0);
        p.fighter = lounge_fighters::Pack("jin");
        lounge_pose::Pose moved = p; moved.position.x += .05f; CHECK(lounge_pose::Differs(p, moved));
        moved = p; moved.fighter = 0; CHECK(lounge_pose::Differs(p, moved));
        CHECK(std::abs(lounge_pose::WrapAngle(3.5f) - (3.5f - 2 * lounge_pose::kPi)) < 1e-5f);
        lounge_pose::Shown s; lounge_pose::Pose a; a.position = {1, 0, 1};
        lounge_pose::Step(s, a, .016f);
        CHECK(s.position.x == 1 && s.position.z == 1 && !s.fresh);                     // the first pose: at once
        a.position = {2, 0, 1}; a.yaw = 1.57f;
        lounge_pose::Step(s, a, .016f);
        CHECK(s.position.x > 1 && s.position.x < 1.3f && s.yaw > 0 && s.yaw < .5f);   // then after it, not on it
        for (int i = 0; i < 120; ++i) lounge_pose::Step(s, a, .016f);
        CHECK(std::abs(s.position.x - 2) < .01f && std::abs(s.yaw - 1.57f) < .01f && s.speed < .3f);
        a.position = {2.5f, 0, 1};                                                    // walking: a speed, and the walk cycle runs
        for (int i = 0; i < 30; ++i) { a.position.x += 3.0f * .016f; lounge_pose::Step(s, a, .016f); }
        CHECK(s.speed > 2 && s.speed < 4 && s.anim.move > .5f);
        a.position = {20, 0, 1}; lounge_pose::Step(s, a, .016f);
        CHECK(s.position.x == 20);                                                    // a far jump: at once
        a.position = {20.5f, .5f, 1}; a.seated = true; lounge_pose::Step(s, a, .016f);
        CHECK(s.position.x == 20.5f && s.position.y == .5f);                          // a seat: at once
    }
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
    CHECK(std::abs(std::hypot(local.position.x, local.position.z + 28) - lounge_anim::kWalkSpeed * .1f) < 0.0001f);
    local = {}; Move(local, 0, 1, true, 0.1f);
    CHECK(std::abs(local.position.z + 28 - lounge_anim::kRunSpeed * .1f) < 0.0001f);
    local = {}; Move(local, 0, 1, true, 10.0f);
    CHECK(local.position.z <= -28 + lounge_anim::kRunSpeed * .1f + .0001f); // stalled frames cannot teleport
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
        CHECK(l.position.x > 4 - Active().playerRadius - .16f && l.position.x < 4 - Active().playerRadius + .01f);                         // stops at the blocker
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
    {   // the fighters' fine detail (lounge_detail.h): each pattern repeats without a seam and is neutral on average
        using namespace lounge_detail;
        for (int kind = 0; kind < Kinds; ++kind) {
            const std::vector<uint8_t> picture = Picture(Kind(kind));
            CHECK(picture.size() == size_t(Size) * Size * 4);
            double slopeX = 0, slopeY = 0, colour = 0; int low = 255, high = 0;
            for (size_t i = 0; i < picture.size(); i += 4) {
                slopeX += picture[i]; slopeY += picture[i + 1]; colour += picture[i + 2];
                low = (std::min)(low, int(picture[i + 2])); high = (std::max)(high, int(picture[i + 2]));
            }
            const double count = double(Size) * Size;
            CHECK(std::fabs(slopeX / count - 127.5) < 3 && std::fabs(slopeY / count - 127.5) < 3);   // no overall tilt
            CHECK(std::fabs(colour / count - 127.5) < 3 && high - low > 40);                          // neither lighter nor darker overall, and not flat
            for (int k = 0; k < 64; ++k) {
                const float t = (float(k) + .37f) / 64;
                CHECK(std::fabs(lounge_detail::Height(Kind(kind), 0.0f, t) - lounge_detail::Height(Kind(kind), 1.0f, t)) < 1e-3f);
                CHECK(std::fabs(lounge_detail::Height(Kind(kind), t, 0.0f) - lounge_detail::Height(Kind(kind), t, 1.0f)) < 1e-3f);
                CHECK(lounge_detail::Height(Kind(kind), t, 1 - t) >= 0 && lounge_detail::Height(Kind(kind), t, 1 - t) <= 1.0001f);
            }
        }
    }
    {   // the fighter menu's table and cursor (lounge_fighters.h)
        using namespace lounge_fighters;
        const auto step = [](int entry, int dx, int dy) { return lounge_fighters::Select(entry, dx, dy); };
        CHECK(Count == 54 && Entries == 55 && Columns * Rows >= Entries);
        CHECK(EntryOf(Pack("ogr")) == 0);                                          // Ogre is not offered: a saved choice falls back to the box figure
        for (int i = 0; i < Count; ++i) {
            CHECK(Pack(kFighters[i].code) != 0 && EntryOf(Pack(kFighters[i].code)) == i + 1 && CodeOf(i + 1) == Pack(kFighters[i].code));
            for (int j = 0; j < i; ++j) CHECK(Pack(kFighters[i].code) != Pack(kFighters[j].code));
            CHECK(EntryOf(WithOutfit(Pack(kFighters[i].code), MaxOutfits)) == i + 1 && EntryOf(Pack(kFighters[i].code) | 16u << 24) == 0);
        }
        CHECK(CodeOf(0) == 0 && EntryOf(0) == 0 && EntryOf(Pack("zzz")) == 0 && Pack("ab") == 0 && Pack("abcd") == 0 && Pack(nullptr) == 0);
        {   // outfits: the model's name, and no outfit for the box figure or past the last
            char model[8]; ModelOf(WithOutfit(Pack("kaz"), 12), model); CHECK(std::string(model) == "kaz_o12");
            ModelOf(Pack("kaz"), model); CHECK(std::string(model) == "kaz");
            CHECK(WithOutfit(0, 3) == 0 && WithOutfit(Pack("kaz"), 16) == Pack("kaz") && WithOutfit(Pack("kaz"), -1) == Pack("kaz"));
            CHECK(OutfitOf(WithOutfit(Pack("kaz"), 7)) == 7 && FighterOf(WithOutfit(Pack("kaz"), 7)) == Pack("kaz") && WithOutfit(WithOutfit(Pack("kaz"), 7), 0) == Pack("kaz"));
        }
        char code[4]; Unpack(Pack("kaz"), code); CHECK(std::string(code) == "kaz");
        CHECK(std::string(NameOf(0)) == "DEFAULT FIGURE" && std::string(NameOf(EntryOf(Pack("kaz")))) == "KAZUYA");
        CHECK(step(0, 1, 0) == 1 && step(0, -1, 0) == 3 && step(0, 0, 1) == 4 && step(0, 0, -1) == (Rows - 1) * Columns);
        for (int entry = 0; entry < Entries; ++entry)       // every step stays inside the table and can be undone or wraps
            for (int d = 0; d < 4; ++d) {
                const int next = step(entry, d == 0 ? 1 : d == 1 ? -1 : 0, d == 2 ? 1 : d == 3 ? -1 : 0);
                CHECK(next >= 0 && next < Entries && next != entry);
            }
        CHECK(Path(Pack("kaz")).find("kaz.glb") != std::string::npos && (Installed() & 1));
    }
    {   // fighter motion (lounge_anim.h): the matrix helpers, the state, the step cycle, and what a pose does to a plain skeleton
        using namespace lounge_anim;
        Skeleton k;
        for (int j = 0; j < MainJoints; ++j) k.parent[j] = kParent[j];
        k.pivot[Hara] = {0, 1.05f, 0}; k.pivot[Mune1] = {0, 1.15f, 0}; k.pivot[Mune2] = {0, 1.3f, 0}; k.pivot[Koshi] = {0, 1.0f, 0};
        k.pivot[Kubi] = {0, 1.5f, 0}; k.pivot[Atama] = {0, 1.6f, 0};
        for (int side = 0; side < 2; ++side) {
            const float x = side ? -1.0f : 1.0f;
            const int arm = side ? SakoL : SakoR, leg = side ? MomoL : MomoR;
            k.pivot[arm] = {.05f * x, 1.45f, 0}; k.pivot[arm + 1] = {.23f * x, 1.5f, 0}; k.pivot[arm + 2] = {.56f * x, 1.5f, 0}; k.pivot[arm + 3] = {.81f * x, 1.5f, 0};
            k.pivot[leg] = {.1f * x, .99f, 0}; k.pivot[leg + 1] = {.1f * x, .55f, 0}; k.pivot[leg + 2] = {.1f * x, .13f, 0}; k.pivot[leg + 3] = {.1f * x, .03f, .12f};
        }
        enum { Sash = MainJoints, Train, Panel, Finger1, Finger2, Finger3, Eyelid, Tail, Wing, Count };
        auto extra = [&](int j, uint8_t kind, int parent, Vec3 pivot, Vec3 tip) { k.kind[j] = kind; k.parent[j] = parent; k.pivot[j] = pivot; k.tip[j] = tip; };
        extra(Sash, Hang, Koshi, {.2f, 1.0f, 0}, {.7f, 1.0f, 0});                  // sideways in the bind pose
        extra(Train, Hang, Koshi, {-.2f, 1.0f, 0}, {-1.5f, 1.0f, 0});              // longer than its root is high
        extra(Panel, Skirt, Koshi, {.1f, 1.0f, .1f}, {.1f, .4f, .1f});             // the front of a skirt, on the right
        extra(Finger1, Finger, TeR, {.9f, 1.5f, 0}, {.94f, 1.5f, 0});
        extra(Finger2, Finger, Finger1, {.94f, 1.5f, 0}, {.97f, 1.5f, 0});
        extra(Finger3, Finger, Finger2, {.97f, 1.5f, 0}, {.99f, 1.5f, 0});
        extra(Eyelid, Lid, Atama, {.03f, 1.66f, .08f}, {.03f, 1.66f, .09f});
        extra(Tail, Stiff, Koshi, {0, .9f, -.15f}, {0, .05f, -.9f});                // its low point is near the floor
        extra(Wing, Stiff, Mune2, {.1f, 1.4f, -.1f}, {.3f, 1.0f, -.9f});            // never near the floor while standing
        k.count = Count;
        CHECK(Valid(k));
        {
            Skeleton bad = k; bad.parent[UdeR] = Hara; CHECK(!Valid(bad));
            bad = k; bad.count = 5; CHECK(!Valid(bad));
            bad = k; bad.count = MaxJoints + 1; CHECK(!Valid(bad));
            bad = k; bad.parent[Sash] = Finger1; CHECK(!Valid(bad));               // a chain hangs on a main joint
            bad = k; bad.parent[Tail] = Finger1; CHECK(!Valid(bad));               // so does a stiff piece
            bad = k; bad.parent[Finger2] = Finger3; CHECK(!Valid(bad));            // a parent comes first
            bad = k; bad.parent[Finger1] = Koshi; CHECK(!Valid(bad));              // a finger is on a hand
            bad = k; bad.parent[Eyelid] = Kubi; CHECK(!Valid(bad));
            bad = k; bad.kind[Panel] = Main; CHECK(!Valid(bad));
            bad = k; bad.kind[Koshi] = Hang; CHECK(!Valid(bad));
            bad = k; bad.tip[Sash].x = std::nanf(""); CHECK(!Valid(bad));
        }
        auto near = [](Vec3 a, Vec3 b, float e = 1e-4f) { return std::abs(a.x - b.x) < e && std::abs(a.y - b.y) < e && std::abs(a.z - b.z) < e; };
        CHECK(near(Point(About({1, 2, 3}, Euler(30, 40, 50)), {1, 2, 3}), {1, 2, 3}));           // the pivot stays
        CHECK(near(Direction(Euler(0, 0, -90), {1, 0, 0}), {0, -1, 0}));                         // the right arm down
        CHECK(near(Direction(Euler(-90, 0, 0), {0, -1, 0}), {0, 0, 1}));                         // a leg forward
        CHECK(near(Direction(Euler(0, -90, 0), {1, 0, 0}), {0, 0, 1}));                          // the right forearm forward
        const Vec3 pairs[4][2] = {{{1, 0, 0}, {0, 1, 0}}, {{0, 0, 1}, {0, 0, -1}}, {{1, 0, 0}, {-1, 0, 0}}, {{.6f, .8f, 0}, {0, -1, 0}}};
        for (const auto& pair : pairs) CHECK(near(Direction(Arc(pair[0], pair[1]), pair[0]), pair[1]));
        CHECK(near(Point(Mul(About({0, 1, 0}, Euler(0, 0, 90)), About({0, 0, 0}, Euler(0, 0, -90))), {1, 0, 0}), {2, 1, 0}));   // the second matrix first
        CHECK(near(Direction(Turn({0, 0, 1}, 90), {1, 0, 0}), {0, 1, 0}) && near(Direction(Turn({0, 0, -1}, 90), {1, 0, 0}), {0, -1, 0}));
        CHECK(near(Direction(Turn({1, 0, 0}, 30), {0, 1, 2}), Direction(Euler(30, 0, 0), {0, 1, 2})));
        CHECK(near(Point(Carry({1, 2, 3}, {4, 5, 6}, Euler(10, 20, 30)), {1, 2, 3}), {4, 5, 6}));
        // the state: speed picks walk or run, a seat stops both, the phase stays a fraction, bad input changes nothing
        State s;
        for (int i = 0; i < 120; ++i) Advance(s, 1 / 60.0f, 3, false, false);
        CHECK(s.move > .95f && s.move < 1.05f && s.sit < .01f && s.phase >= 0 && s.phase < 1 && std::abs(s.time - 2) < .01f);
        for (int i = 0; i < 120; ++i) Advance(s, 1 / 60.0f, 6, false, false);
        CHECK(s.move > 1.95f);
        for (int i = 0; i < 120; ++i) Advance(s, 1 / 60.0f, 0, true, true);
        CHECK(s.move < .05f && s.sit > .95f && s.wave < .01f);                                   // no wave on a seat
        for (int i = 0; i < 120; ++i) Advance(s, 1 / 60.0f, 0, false, true);
        CHECK(s.sit < .05f && s.wave > .95f);
        { const State before = s; Advance(s, std::nanf(""), 3, false, false); Advance(s, -1, 3, false, false); CHECK(s.phase == before.phase && s.time == before.time); }
        { State far; Advance(far, 10, std::nanf(""), false, false); CHECK(far.phase == 0 && std::abs(far.time - .1f) < 1e-5f); }
        {   // one second at a steady speed moves the phase by speed / cycle
            State steady; steady.move = 1;
            for (int i = 0; i < 60; ++i) Advance(steady, 1 / 60.0f, 3, false, false);
            const float turns = 3 / kWalkCycle;
            CHECK(std::abs(steady.phase - (turns - std::floor(turns))) < 1e-3f && Cycle(1) == kWalkCycle && Cycle(2) == kRunCycle && Cycle(9) == kRunCycle);
        }
        {   // the floor samples: between them a straight line, past them the last one, nonsense reads as level
            State f; const float heights[FloorSamples] = {.4f, .2f, 0, -.1f, -.3f};
            for (int i = 0; i < FloorSamples; ++i) f.floor[i] = heights[i];
            CHECK(std::abs(FloorAt(f, 0)) < 1e-6f && std::abs(FloorAt(f, -kFloorStep) - .2f) < 1e-6f && std::abs(FloorAt(f, kFloorStep * .5f) + .05f) < 1e-6f);
            CHECK(std::abs(FloorAt(f, -9) - .4f) < 1e-6f && std::abs(FloorAt(f, 9) + .3f) < 1e-6f);
            f.floor[2] = std::nanf(""); CHECK(FloorAt(f, -.1f) == 0);
        }
        // the step cycle of one foot: on the floor it goes back by exactly the ground the body covers
        for (bool female : {false, true}) for (float move : {1.0f, 1.5f, 2.0f}) {
            const Gait g = GaitOf(move, female);
            CHECK(g.duty > .2f && g.duty < .8f && g.cycle == Cycle(move));
            float z0, z1, lift, pitch;
            Step(g, .1f * g.duty, z0, lift, pitch); CHECK(lift == 0);
            Step(g, .9f * g.duty, z1, lift, pitch); CHECK(lift == 0 && pitch > 0);              // the heel is up as it leaves
            CHECK(std::abs((z0 - z1) - .8f * g.duty * g.cycle) < 1e-5f);
            float last = 0;
            for (int i = 0; i <= 200; ++i) {                                                     // no jump anywhere in the cycle
                float z; Step(g, float(i) / 200, z, lift, pitch);
                CHECK(lift >= 0 && lift <= g.lift + 1e-5f && std::abs(z) <= g.duty * g.cycle * .66f);   // a swinging foot goes a little past both ends
                if (i) CHECK(std::abs(z - last) < .06f);
                last = z;
            }
        }
        Mat m[MaxJoints];
        auto finite = [&] { for (int j = 0; j < k.count; ++j) for (float v : m[j].m) if (!std::isfinite(v)) return false; return true; };
        auto at = [&](int joint) { return Point(m[joint], k.pivot[joint]); };
        auto hangs = [&] {                                                                       // the sash points down
            const Vec3 root = at(Sash), tip = Point(m[Sash], k.tip[Sash]);
            return root.y - tip.y > .45f && near(root, Point(m[Koshi], k.pivot[Sash]), 1e-3f);
        };
        auto legsWhole = [&] {                                                                   // bones keep their length and stay joined
            for (int leg : {int(MomoR), int(MomoL)}) {
                if (std::abs(Length(at(leg + 1) - at(leg)) - .44f) > 2e-3f || std::abs(Length(at(leg + 2) - at(leg + 1)) - .42f) > 2e-3f) return false;
                if (!near(Point(m[leg], k.pivot[leg + 1]), at(leg + 1), 2e-3f) || !near(Point(m[leg + 1], k.pivot[leg + 2]), at(leg + 2), 2e-3f)) return false;
                if (!near(Point(m[leg + 2], k.pivot[leg + 3]), at(leg + 3), 2e-3f)) return false;
                if (!near(at(leg), Point(m[Koshi], k.pivot[leg]), 1e-3f)) return false;
            }
            return true;
        };
        // a stiff piece keeps its shape (the low point stays as far from the root) and its low point is never under the floor
        auto stiff = [&](const State& s) {
            for (int j : {int(Tail), int(Wing)}) {
                const Vec3 root = Point(m[j], k.pivot[j]), low = Point(m[j], k.tip[j]);
                if (std::abs(Length(low - root) - Length(k.tip[j] - k.pivot[j])) > 1e-3f) return false;
                if (!near(root, Point(m[k.parent[j]], k.pivot[j]), 1e-3f)) return false;
                if (low.y < FloorAt(s, low.z) + .02f - 2e-3f) return false;
            }
            return true;
        };
        State pose;
        Pose(k, pose, m);
        CHECK(finite() && hangs() && legsWhole() && stiff(pose));
        CHECK(near(Point(m[Wing], k.tip[Wing]), Point(m[Mune2], k.tip[Wing]), 1e-4f));          // a piece clear of the floor is not turned
        {
            State low; low.sit = 1;                                                              // seated: the hips come down, the tail is lifted
            for (float& f : low.floor) f = 0;
            Pose(k, low, m);
            CHECK(finite() && stiff(low));
            for (float& f : low.floor) f = .5f;                                                  // and with the floor raised under it
            Pose(k, low, m);
            CHECK(finite() && stiff(low));
            Pose(k, pose, m);
        }
        CHECK(at(TeR).y < 1.05f && at(TeL).y < 1.05f && at(TeR).x > 0 && at(TeL).x < 0);        // idle: the hands are down
        CHECK(std::abs(at(AshiR).y - .13f) < .01f && std::abs(at(TsumaR).y - .03f) < .01f);      // and the feet on the floor
        for (bool female : {false, true}) for (float move : {1.0f, 2.0f}) {
            const Gait g = GaitOf(move, female);
            for (int raised = 0; raised < 2; ++raised) {
                Vec3 before{};
                for (int i = 0; i < 32; ++i) {
                    pose = {}; pose.female = female; pose.move = move; pose.phase = float(i) / 32;
                    for (float& f : pose.floor) f = raised ? .2f : 0;
                    Pose(k, pose, m);
                    CHECK(finite() && hangs() && legsWhole() && stiff(pose));
                    for (int leg : {int(MomoR), int(MomoL)}) {
                        CHECK(at(leg + 3).y > pose.floor[0] + .03f - 2e-3f && at(leg + 2).y > pose.floor[0] + .05f);   // never under the floor
                        CHECK(at(leg + 1).z > (at(leg).z + at(leg + 2).z) * .5f - 1e-3f);        // a knee never bends backwards
                    }
                }
                // while the right foot is flat on the floor it does not slide: it goes back as the body goes forward
                for (float u : {.3f, .4f, .5f}) {
                    pose.phase = u * g.duty;
                    Pose(k, pose, m);
                    const Vec3 ball = at(TsumaR);
                    CHECK(std::abs(ball.y - (pose.floor[0] + .03f)) < 1e-3f);
                    if (u > .3f) CHECK(std::abs((before.z - ball.z) - .1f * g.duty * g.cycle) < 1e-3f);
                    before = ball;
                }
            }
            pose = {}; pose.female = female; pose.move = move; pose.phase = .05f;
            Pose(k, pose, m);
            CHECK(at(AshiR).z > (move > 1 ? .05f : .2f) && at(AshiL).z < -.05f);                                     // the right foot has just landed ahead
            CHECK(at(TeR).z < at(TeL).z);                                                        // the arms the other way
            CHECK(Point(m[Panel], k.tip[Panel]).z > (move > 1 ? .12f : .2f));          // the skirt's front goes with that leg
            pose.phase = .55f;
            Pose(k, pose, m);
            CHECK(at(AshiL).z > (move > 1 ? .05f : .2f) && at(TeL).z < at(TeR).z);
        }
        {   // the women's motions are their own, standing, walking and running; both stand with their feet on the floor
            for (float move : {0.0f, 1.0f, 2.0f}) {
                Mat other[MaxJoints];
                pose = {}; pose.move = move; pose.phase = .3f; Pose(k, pose, other);
                pose.female = true; Pose(k, pose, m);
                CHECK(finite() && legsWhole() && !near(Point(other[TeR], k.pivot[TeR]), at(TeR), .03f));
            }
            for (bool female : {false, true}) for (float when = 0; when < 20; when += .37f) {
                pose = {}; pose.female = female; pose.time = when; Pose(k, pose, m);
                CHECK(finite() && legsWhole() && std::abs(at(TsumaR).y - .03f) < 2e-3f && std::abs(at(TsumaL).y - .03f) < 2e-3f);
            }
            for (bool female : {false, true}) {
                Vec3 foot[2], ball[2];                       // an emote starts and ends: the feet stay where they stand
                for (int i = 0; i <= 20; ++i) {
                    pose = {}; pose.female = female; pose.time = 3; pose.wave = float(i) / 20; Pose(k, pose, m);
                    const Vec3 now[2] = {at(AshiR), at(AshiL)}, tip[2] = {at(TsumaR), at(TsumaL)};
                    for (int side = 0; side < 2; ++side) {
                        if (i) CHECK(near(now[side], foot[side], 2e-3f) && near(tip[side], ball[side], 2e-3f));
                        else { foot[side] = now[side]; ball[side] = tip[side]; }
                    }
                }
                Vec3 hand[2], hips;                          // from a short walk into a run: no jump where the run begins
                for (int i = 0; i < 2; ++i) {
                    pose = {}; pose.female = female; pose.stride = .56f; pose.phase = .2f; pose.move = i ? 1.0005f : .9995f; Pose(k, pose, m);
                    hand[i] = at(TeR); (i ? hips = hips - at(Koshi) : hips = at(Koshi));
                }
                CHECK(near(hand[0], hand[1], 4e-3f) && Length(hips) < 2e-3f);
                // standing to walking, to a seat and to a wave: an arm goes the short way
                for (int way = 0; way < 3; ++way) for (int arm : {int(UdeR), int(UdeL)}) {
                    Vec3 before{}; float w = 0, most = 0;
                    for (int i = 0; i < 90; ++i, w += (1 - w) * .125f) {
                        pose = {}; pose.female = female; pose.time = 3; (way == 0 ? pose.move : way == 1 ? pose.sit : pose.wave) = w; pose.phase = .25f; Pose(k, pose, m);
                        const Vec3 along = lounge_anim::Unit(at(arm + 1) - at(arm));
                        if (i) most = (std::max)(most, std::acos(std::clamp(lounge_level::Dot(along, before), -1.0f, 1.0f)) * 57.3f);
                        before = along;
                    }
                    if (most > 30) std::printf("female %d way %d joint %d: %.1f degrees a frame\n", female, way, arm, most);
                    CHECK(most < 30);                          // the way itself, at an eighth of it a frame: up to 25
                }
            }
            for (float bad : {std::nanf(""), INFINITY, -INFINITY, 1e30f, -1e-9f}) for (int field = 0; field < 8; ++field) {
                pose = {}; pose.move = 1.5f; pose.wave = .5f;
                *(float*[]){&pose.phase, &pose.move, &pose.sit, &pose.wave, &pose.emoteTime, &pose.stride, &pose.soak, &pose.time}[field] = bad;
                Pose(k, pose, m);
                CHECK(finite());
            }
            using lounge_fighters::Female;
            CHECK(Female("nin") && Female("nin_o2") && Female("nin_s") && Female("xia") && !Female("jin") && !Female("") && !Female(nullptr) && !Female("ni") && !Female("nina"));
            for (const char* code : lounge_fighters::kFemale) CHECK(lounge_fighters::EntryOf(lounge_fighters::Pack(code)) > 0);
        }
        {   // steps: the foot ahead stands on the higher floor ahead
            pose = {}; pose.move = 1; pose.phase = .02f;
            pose.floor[3] = pose.floor[4] = .15f;
            Pose(k, pose, m);
            CHECK(finite() && legsWhole() && at(TsumaR).y > .1f && at(TsumaL).y < .12f);
        }
        pose = {};
        Pose(k, pose, m);
        CHECK(near(Point(m[Panel], k.tip[Panel]), Point(m[Koshi], k.tip[Panel]), .04f));         // standing: the skirt hangs as built
        {   // the long chain lies on the floor instead of going through it
            const Vec3 tip = Point(m[Train], k.tip[Train]);
            CHECK(tip.y > .02f && tip.y < .1f && std::abs(Length(tip - at(Train)) - 1.3f) < 1e-3f);
        }
        const float open = Length(Point(m[Finger3], k.tip[Finger3]) - at(TeR));                  // a little curled
        CHECK(open < .18f - .003f && open > .12f);
        CHECK(near(at(Eyelid), Point(m[Atama], k.pivot[Eyelid]), 1e-5f));
        CHECK(near(Point(m[Eyelid], k.tip[Eyelid]), Point(m[Atama], k.tip[Eyelid]), 1e-5f));     // time 0 is not in a blink
        pose.time = .08f;
        Pose(k, pose, m);
        CHECK(Point(m[Eyelid], k.tip[Eyelid]).y < Point(m[Atama], k.tip[Eyelid]).y - .004f);     // the lid comes down
        pose = {}; pose.move = 2;
        Pose(k, pose, m);
        CHECK(Length(Point(m[Finger3], k.tip[Finger3]) - at(TeR)) < open - .02f);                // a fist when running
        for (int seat = 0; seat < 2; ++seat) {
            pose = {}; pose.sit = 1;
            for (float& f : pose.floor) f = seat ? -.45f : 0;                                    // on a seat, and with no floor known
            Pose(k, pose, m);
            CHECK(finite() && legsWhole() && Point(m[Sash], k.tip[Sash]).y > pose.floor[0] + .02f && Point(m[Sash], k.tip[Sash]).y < at(Sash).y);
            CHECK(std::abs(at(MomoR).y - .06f) < .02f);                                          // the hips at the seat's top
            CHECK(at(HizaR).z > .3f && at(TsumaR).y > pose.floor[0] + .03f - 2e-3f && at(TsumaL).y > pose.floor[0] + .03f - 2e-3f);
            if (seat) CHECK(at(AshiR).y < -.2f);                                                 // the feet hang below the seat
            CHECK(Point(m[Panel], k.tip[Panel]).z > .35f);                                       // the skirt lies on the thighs
        }
        pose = {}; pose.wave = 1; pose.emoteTime = 2;                                            // the wave is a clip: its hand is up after a second
        Pose(k, pose, m);
        CHECK(finite() && at(TeR).y > 1.25f && at(UdeR).y < at(TeR).y && at(TeL).y < 1.05f);  // the right hand up, over its elbow
        CHECK(Length(Point(m[Finger3], k.tip[Finger3]) - at(TeR)) > open);                       // and open
        // every emote of the wheel, at several moments and half laid on: whole legs, finite, the feet not under the floor
        CHECK(WheelPages * WheelSlices >= Emotes - 1 && kEmotes[Wave].seconds > 1 && std::string(kEmotes[Dance].name) == "Dance");
        for (int emote = Wave; emote < Emotes; ++emote)
            for (float moment : {0.0f, .3f, .9f, 2.0f})
                for (float weight : {.5f, 1.0f}) {
                    pose = {}; pose.wave = weight; pose.emote = emote; pose.emoteTime = moment; pose.time = moment;
                    Pose(k, pose, m);
                    CHECK(finite() && legsWhole() && at(TsumaR).y > -.03f && at(TsumaL).y > -.03f && at(Atama).y > 1.0f);
                }
        {   // an emote's time starts when it is asked for, and again when another one is; a seat stops it; a bool is the wave
            State e;
            for (int i = 0; i < 30; ++i) Advance(e, 1 / 60.0f, 0, false, int(Dance));
            CHECK(e.emote == Dance && std::abs(e.emoteTime - .5f) < .01f && e.wave > .9f);
            Advance(e, 1 / 60.0f, 0, false, int(Bow));
            CHECK(e.emote == Bow && e.emoteTime < .02f);
            for (int i = 0; i < 120; ++i) Advance(e, 1 / 60.0f, 0, true, int(Bow));
            CHECK(e.wave < .01f && e.emote == Bow);
            Advance(e, 1 / 60.0f, 0, false, true);
            CHECK(e.emote == Wave && e.emoteTime < .02f);
            Advance(e, 1 / 60.0f, 0, false, 99);
            CHECK(!e.emoting && e.emote == Wave);
        }
        {   // a walk is the same on both sides at any pace: half a cycle on, the body is its own mirror image. (The
            // idle's lean to one side used to stay in a slow walk: a limp.)
            for (bool female : {false, true}) for (float pace : {.7f, 1.2f, kWalkSpeed, kRunSpeed})
                for (float when : {3.0f, 7.5f, 11.0f})
                    for (float phase : {.05f, .3f, .62f}) {
                        State w; w.female = female; w.move = pace >= kRunFrom ? 2.0f : 1.0f; w.stride = StrideAt(pace); w.time = when; w.phase = phase;
                        Mat a[MaxJoints], b[MaxJoints];
                        Pose(k, w, a); w.phase = phase + .5f; Pose(k, w, b);
                        auto mirrored = [&](int right, int left, float within = .004f) {
                            const Vec3 p = Point(a[right], k.pivot[right]), q = Point(b[left], k.pivot[left]);
                            return std::abs(p.x + q.x) < within && std::abs(p.y - q.y) < within && std::abs(p.z - q.z) < within;
                        };
                        CHECK(mirrored(Atama, Atama) && mirrored(Koshi, Koshi) && mirrored(Mune2, Mune2));
                        CHECK(mirrored(AshiR, AshiL) && mirrored(HizaR, HizaL));
                        CHECK(mirrored(KataL, KataR, .015f) && mirrored(TeR, TeL, .03f));   // the idle looks around a little and holds one elbow more bent
                    }
        }
        {   // a slow walk takes shorter steps; from the full walk up the cycle is Cycle()
            CHECK(StrideAt(kWalkSpeed) == 1 && StrideAt(9) == 1 && StrideAt(.8f) < .8f && StrideAt(0) > .5f && kRunFrom > kWalkSpeed && kRunFrom < kRunSpeed);
            State slow; slow.move = 1;
            for (int i = 0; i < 240; ++i) Advance(slow, 1 / 60.0f, .8f, false, false);
            CHECK(std::abs(slow.stride - StrideAt(.8f)) < 1e-3f && slow.move > .95f);
        }
        {   // the angles of a rotation give the rotation back
            float a[3];
            for (const Mat& r : {Euler(20, -35, 70), Euler(-110, 10, -40), Arc({1, 0, 0}, Unit({.2f, .9f, .3f})), Euler(40, 90, 0)}) {
                EulerOf(r, a);
                CHECK(near(Direction(Euler(a[0], a[1], a[2]), {.3f, -.5f, .8f}), Direction(r, {.3f, -.5f, .8f})));
            }
        }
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
    {   // the hints follow the controller in use: Xbox letters, PlayStation shapes, keyboard key caps
        view.cards[0].mine = 0; Publish(view); CHECK(Paint(pixels, serial));
        const auto xbox = pixels;
        view.prompts = 2; Publish(view); CHECK(Paint(pixels, serial) && pixels != xbox);
        const auto ps = pixels;
        if (argc > 1) std::ofstream(std::string(argv[1])+"/grid_ps.bgra", std::ios::binary).write(reinterpret_cast<const char*>(pixels.data()), pixels.size()*4);
        view.prompts = 3; Publish(view); CHECK(Paint(pixels, serial) && pixels != xbox && pixels != ps);
        if (argc > 1) std::ofstream(std::string(argv[1])+"/grid_kb.bgra", std::ios::binary).write(reinterpret_cast<const char*>(pixels.data()), pixels.size()*4);
        size_t differ = 0, outside = 0;                    // only the hint glyphs and labels change: the cabinet cards do not
        for (int y = 0; y < Height; ++y) for (int x = 0; x < Width; ++x)
            if (pixels[y * Width + x] != xbox[y * Width + x]) { ++differ; outside += x < 900 && y < 600; }
        CHECK(differ > 300 && outside == 0);
        const auto keep = pixels;
        view.keepFighters = false; Publish(view); CHECK(Paint(pixels, serial) && pixels != keep);   // "pick fighters" shows
        view.keepFighters = true; view.cards[0].last = "A WON / NEXT MATCH SOON"; Publish(view);
        CHECK(Again(view.cards[0]) && Paint(pixels, serial) && pixels != keep);                     // the next match is announced
        view.cards[0].status = CabinetStatus::Playing; CHECK(!Again(view.cards[0]));
        view.cards[0].status = CabinetStatus::Waiting; view.cards[0].mine = -1; CHECK(!Again(view.cards[0]));
        view.cards[0].last.clear(); view.prompts = 0; Publish(view); CHECK(Paint(pixels, serial));
    }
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
    {   // the courtyard keeps the picture open: no title, only the player count, the prompt and a row of outlined keys
        auto opaque = [&](int x0, int y0, int x1, int y1) { int n = 0; for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) n += (overlay[y * Width + x] >> 24) == 255; return n; };
        CHECK(opaque(0, 0, 700, 110) == 0 && opaque(900, 10, 1270, 60) > 500 && opaque(0, 680, 900, 712) > 300);
        // the emote wheel: eight slices round a hub, in place of the prompt; a slice lights up; the second page differs
        View wheel = view; wheel.wheel = true; wheel.wheelSel = -1;
        Publish(wheel);
        CHECK(PaintOverlay(overlay, overlaySerial) && (overlay[318 * Width + 640] >> 24) == 255 && (overlay[150 * Width + 640] >> 24) == 255);
        CHECK(opaque(0, 0, 300, 110) == 0 && (overlay[318 * Width + 150] >> 24) == 0);
        const auto plain = overlay;
        wheel.wheelSel = 2; Publish(wheel);
        CHECK(PaintOverlay(overlay, overlaySerial) && overlay != plain);
        if (argc > 1) std::ofstream(std::string(argv[1])+"/wheel.bgra", std::ios::binary).write(reinterpret_cast<const char*>(overlay.data()), overlay.size()*4);
        const auto first = overlay;
        wheel.wheelPage = 1; Publish(wheel);
        CHECK(PaintOverlay(overlay, overlaySerial) && overlay != first);
        wheel.prompts = 3; Publish(wheel);
        CHECK(PaintOverlay(overlay, overlaySerial));
        if (argc > 1) std::ofstream(std::string(argv[1])+"/wheel_kb.bgra", std::ios::binary).write(reinterpret_cast<const char*>(overlay.data()), overlay.size()*4);
        // the quick chat lines use the same wheel, with wider slices and no pages
        wheel.wheelKind = 1; wheel.wheelPage = 0; wheel.wheelSel = 1; wheel.prompts = 0; Publish(wheel);
        CHECK(PaintOverlay(overlay, overlaySerial) && overlay != first && (overlay[318 * Width + 640] >> 24) == 255);
        if (argc > 1) std::ofstream(std::string(argv[1])+"/quick.bgra", std::ios::binary).write(reinterpret_cast<const char*>(overlay.data()), overlay.size()*4);
        // chat in the courtyard: the last lines above the keys, and over them the line being typed
        View talk = view; talk.chatLog = {"AAA: hello", "BBB: good game", "AAA: one more?"}; talk.chat = talk.chatLog[2];
        Publish(talk);
        CHECK(PaintOverlay(overlay, overlaySerial));
        const auto said = overlay;
        CHECK(opaque(20, 600, 400, 676) > 200 && opaque(20, 540, 330, 596) == 0 && (overlay[540 * Width + 640] >> 24) == 255);   // the prompt stays
        talk.chatting = true; talk.draft = "see you at cabinet 4"; Publish(talk);
        CHECK(PaintOverlay(overlay, overlaySerial) && overlay != said && opaque(20, 552, 780, 596) > 8000 && (overlay[530 * Width + 640] >> 24) == 0);   // the line's box in place of the prompt
        if (argc > 1) std::ofstream(std::string(argv[1])+"/chat.bgra", std::ios::binary).write(reinterpret_cast<const char*>(overlay.data()), overlay.size()*4);
        {   // the big screen: its prompt, its list, and a match over the whole view
            View w = talk; w.chatting = false; w.draft.clear(); w.wheel = false; w.grid = false; w.native = true; w.connected = true; w.nearCabinet = w.nearBench = -1;
            for (auto& c : w.cards) c = {};
            for (int i : {2, 8, 17}) { w.cards[i].status = CabinetStatus::Playing; w.cards[i].players = {"PLAYER ONE", "PLAYER TWO"}; }
            auto shot = [&](const char* name) {
                Publish(w);
                if (!PaintOverlay(overlay, overlaySerial)) return false;
                if (argc > 1) std::ofstream(std::string(argv[1])+"/"+name+".bgra", std::ios::binary).write(reinterpret_cast<const char*>(overlay.data()), overlay.size()*4);
                return true;
            };
            w.nearScreen = true; CHECK(shot("screen"));
            w.watching = 8; w.watch = lounge_spectate::Phase::Starting; CHECK(shot("screen_wait"));
            Native n; CHECK(CurrentNative(n) && !n.watchFull && std::string(n.screen[0]) == "WATCHING CABINET 09" && std::string(n.screen[2]) == "The match is about to start");
            w.watchMenu = true; w.watchSel = 17; CHECK(shot("matches"));
            w.watchMenu = false; w.watch = lounge_spectate::Phase::Live; w.watchFull = true; CHECK(shot("full") && CurrentNative(n) && n.watchFull);
            CHECK((overlay[size_t(300) * Width + 640] >> 24) == 0);          // the match itself stays clear
        }
        Publish(view);
        CHECK(PaintOverlay(overlay, overlaySerial));
    }
    CHECK(CurrentNative(native) && native.visible && !native.grid);
    CHECK(native.cabinetColor[0][0] == 1.0f && native.cabinetColor[0][1] == .62f);                  // one seated: amber
    CHECK(native.cabinetColor[1][2] == 1.0f && native.cabinetColor[2][0] == .65f);                  // two seated: blue; queue: purple
    CHECK(native.cabinetColor[3][1] == .85f);                                                       // empty: green
    CHECK(std::string(native.screen[0]) == "NO ACTIVE MATCH" && std::string(native.screen[1]) == "3 PLAYERS IN THE LOUNGE");
    view.cards[2].status = CabinetStatus::Playing; view.cards[2].next[0] = "C"; Publish(view);
    CHECK(CurrentNative(native) && native.cabinetColor[2][0] == 1.0f && native.cabinetColor[2][1] == .16f);   // playing: red
    CHECK(std::string(native.screen[0]) == "FEATURED MATCH  /  CABINET 03" && std::string(native.screen[1]) == "A  VS  B" && std::string(native.screen[2]) == "NEXT UP: C");
    {   // the fighter menu: a panel on the left, the right of the picture stays clear for the avatar
        const auto before = overlay;
        view.fighterMenu = true; view.fighterSel = 5; view.fighter = 2; view.fighterHave = 1 | 1ull << 2 | 1ull << 5;
        Publish(view);
        CHECK(PaintOverlay(overlay, overlaySerial) && overlay != before);
        CHECK((overlay[300 * Width + 100] >> 24) == 255 && (overlay[300 * Width + 1000] >> 24) == 0);
        if (argc > 1) std::ofstream(std::string(argv[1])+"/fighters.bgra", std::ios::binary).write(reinterpret_cast<const char*>(overlay.data()), overlay.size()*4);
        const auto five = overlay;
        view.fighterSel = 6; Publish(view);
        CHECK(PaintOverlay(overlay, overlaySerial) && overlay != five);
        const auto six = overlay;                                 // the outfit row: another outfit is another picture
        view.fighterOutfits = 4; view.fighterOutfit = 1; view.fighterOutfitName = "SCHOOL"; Publish(view);
        CHECK(PaintOverlay(overlay, overlaySerial) && overlay != six);
        if (argc > 1) std::ofstream(std::string(argv[1])+"/outfit.bgra", std::ios::binary).write(reinterpret_cast<const char*>(overlay.data()), overlay.size()*4);
        view.fighterMenu = false; Publish(view);
    }
    view.visible = false; Publish(view);
    CHECK(!CurrentNative(native) && !PaintOverlay(overlay, overlaySerial));
    std::printf("PASS %d lounge painter/cache checks\n", checks);
}
'''

HOST = r'''
#include "lounge_pose.h"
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
constexpr int kArenaCapacity = 32, kArenaLobbyCount = 5;     // lounge.h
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
    {   // two players alone at a cabinet keep playing until one leaves it; with a queue the cabinet rotates as before
        auto pose = [&](uint64_t peer, int64_t at) { for (Member& m : g.members) if (m.peer == peer) m.poseMs = at; };
        auto leave = [&](uint64_t peer, int cab) { Writer w(Act); w.U8(uint8_t(cab)); w.U8(Leave); std::vector<Out> out;
            Reader r(w.b.data()+2, w.b.size()-2); HostHandleLocked(peer, Act, r, out); };
        auto res = [&](uint64_t peer, uint32_t match, uint64_t winner) { Writer w(Result); w.U8(5); w.U32(match); w.U64(winner); std::vector<Out> o;
            Reader r(w.b.data()+2, w.b.size()-2); HostHandleLocked(peer, Result, r, o); };
        g.members.push_back({7, "SEVEN", NowMs()}); g.members.push_back({8, "EIGHT", NowMs()});
        action(7,5,Sit); action(8,5,Sit); action(7,5,Ready); action(8,5,Ready);
        Cabinet& c = g.cab[5];
        CHECK(c.state == Playing && c.match == 1 && !c.againMs);
        res(7, 1, 7); res(8, 1, 7);
        CHECK(c.state == Open && c.seat[0] == 7 && c.seat[1] == 8 && c.againMs && c.last == "SEVEN WON / NEXT MATCH SOON");
        std::vector<Out> out;
        const int64_t t0 = c.againMs;
        CHECK(!AgainLocked(t0 + 60000, out) && c.state == Open);                 // nobody back yet: it waits
        pose(7, t0 + 100);
        CHECK(!AgainLocked(t0 + 60000, out) && c.state == Open && !c.againBothMs);   // one back: it waits
        pose(8, t0 + 200);
        CHECK(!AgainLocked(t0 + 1000, out) && c.againBothMs == t0 + 1000);       // both back: the time to press X runs
        CHECK(!AgainLocked(t0 + 1000 + kAgainMs - 1, out) && c.state == Open);
        CHECK(AgainLocked(t0 + 1000 + kAgainMs, out) && c.state == Playing && c.match == 2 && !c.againMs);
        CHECK(c.last == "SEVEN WON" && out.size() == 2);                         // a Start to each of the two
        res(7, 2, 8); res(8, 2, 8);
        CHECK(c.state == Open && c.againMs && c.last == "EIGHT WON / NEXT MATCH SOON");
        pose(7, c.againMs + 1); pose(8, c.againMs + 1);
        leave(8, 5);                                                             // one gets off: it ends
        CHECK(c.seat[1] == 0);
        CHECK(AgainLocked(c.againMs + 5, out) && !c.againMs && c.state == Open && c.last == "EIGHT WON");
        CHECK(!AgainLocked(NowMs() + 100000, out) && c.state == Open && c.match == 2);
        // a pressed Ready starts it sooner, and the plan is off
        action(8,5,Sit); action(7,5,Ready); action(8,5,Ready);
        CHECK(c.state == Playing && c.match == 3);
        res(7, 3, 7); res(8, 3, 7);
        CHECK(c.againMs);
        action(7,5,Ready); action(8,5,Ready);
        CHECK(c.state == Playing && c.match == 4 && !c.againMs);
        // a player who does not come back: given up, both still seated
        res(7, 4, 7); res(8, 4, 7);
        const int64_t t1 = c.againMs;
        pose(7, t1 + 1); pose(8, 0);
        CHECK(!AgainLocked(t1 + kAgainGiveUpMs, out) && c.againMs);
        CHECK(AgainLocked(t1 + kAgainGiveUpMs + 1, out) && !c.againMs && c.state == Open && c.seat[0] == 7 && c.seat[1] == 8);
        // with a queue: the winner stays, the loser goes to the back, no next match planned
        g.members.push_back({9, "NINE", NowMs()});
        action(7,5,Ready); action(8,5,Ready); action(9,5,Sit);
        CHECK(c.state == Playing && c.queue == std::vector<uint64_t>({9}));
        res(7, 5, 7); res(8, 5, 7);
        CHECK(c.state == Open && !c.againMs && c.seat[0] == 7 && c.seat[1] == 9 && c.queue == std::vector<uint64_t>({8}) && c.last == "SEVEN WON");
        leave(7, 5); leave(9, 5); leave(8, 5);
        std::erase_if(g.members, [](const Member& m) { return m.peer >= 7; });
    }
    {   // a pose (picture only): kept for its member, no seat or queue touched, nothing from a stranger
        lounge_pose::Pose p; p.position = {3, 0, -4}; p.yaw = 1; p.fighter = lounge_fighters::Pack("jin");
        uint8_t wire[lounge_pose::WireSize]; lounge_pose::Write(p, wire);
        Writer w(PoseMsg); for (uint8_t b : wire) w.U8(b);
        const Cabinet before = g.cab[0];
        std::vector<Out> out;
        { Reader r(w.b.data()+2, w.b.size()-2); HostHandleLocked(3, PoseMsg, r, out); }
        CHECK(out.empty() && g.posesDirty && MemberOf(3)->poseMs != 0 && MemberOf(3)->pose.fighter == p.fighter);
        CHECK(std::abs(MemberOf(3)->pose.position.x - 3) < .01f && std::abs(MemberOf(3)->pose.position.z + 4) < .01f);
        CHECK(g.cab[0].seat[0] == before.seat[0] && g.cab[0].seat[1] == before.seat[1] && g.cab[0].queue == before.queue && g.cab[0].state == before.state);
        g.posesDirty = false;
        { Reader r(w.b.data()+2, w.b.size()-2); HostHandleLocked(99, PoseMsg, r, out); }
        CHECK(!g.posesDirty && !MemberOf(99));
        { Reader r(w.b.data()+2, 5); HostHandleLocked(1, PoseMsg, r, out); }          // cut short: dropped
        CHECK(!g.posesDirty && MemberOf(1) && MemberOf(1)->poseMs == 0);
        // a snapshot keeps the poses
        Writer snap = SnapshotLocked();
        { Reader r(snap.b.data()+2, snap.b.size()-2); CHECK(ApplySnapshotLocked(r)); }
        CHECK(MemberOf(3)->poseMs != 0 && MemberOf(3)->pose.fighter == p.fighter);
    }
    result(3, 4, kNeverStarted);
    CHECK(g.cab[0].state == Open && g.cab[0].seat[0] == 3 && g.cab[0].seat[1] == 1 && g.cab[0].queue == std::vector<uint64_t>({2}));
    std::printf("PASS %d live lounge readiness/queue/rotation/request checks\n", checks);
}
'''

INPUT = r'''
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include "lounge_avatar_build.h"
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
constexpr int kArenaCapacity = 32, kArenaLobbyCount = 5;     // lounge.h
@CORE@
// the watched match, as lounge_spectate.cpp would report it
int watched = -1; lounge_spectate::Phase watchPhase = lounge_spectate::Phase::Off;
void lounge_spectate::Watch(int cabinet) { watched = cabinet; watchPhase = Phase::Asking; }
void lounge_spectate::StopWatching() { watched = -1; watchPhase = Phase::Off; }
int lounge_spectate::Watching() { return watched; }
lounge_spectate::Phase lounge_spectate::Status() { return watchPhase; }
struct PPCContext {};
#include <functional>
int musicVolume = 70, boxes = 0;
namespace display_settings { int GetLoungeMusicVolume() { return musicVolume; } void SetLoungeMusicVolume(int v) { musicVolume = v; } }
namespace lounge_music { bool Wanted() { return false; } void SetVolume(int) {} }
struct SysUiMessageBox { std::string text; std::vector<std::string> buttons; int active = 0, cancel = -1; std::function<void(int)> done; };
bool SysUiShowMessageBox(SysUiMessageBox) { ++boxes; return true; }
@UI@
std::array<bool, 256> keys{};
uint16_t physical = 0;
bool front = true;
int chats = 0, backs = 0;
namespace menu_host {
constexpr int SoundCancel = 0, SoundDecide = 1, SoundCursor = 2;
void PlaySound(PPCContext&, uint8_t*, int) {}
void ShowFrame(PPCContext&, uint8_t*, const char*) { ++backs; }
}
bool SysUiBoxBusy() { return false; }
void Enter() {}
void TypeChat() { ++chats; ui.typing = true; }
uint16_t HostControllerButtons() { return physical | (keys['W'] ? 0x0200 : 0) | (keys['S'] ? 0x2000 : 0) | (keys['A'] ? 0x1000 : 0) | (keys['X'] ? 0x8000 : 0); }
uint16_t HostPhysicalControllerButtons() { return physical; }
float HostControllerRightStickX() { return 0; }
void HostControllerAnalog(float& x, float& y, float& l, float& r) { x = y = l = r = 0; }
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
    // chat is typed in the lounge itself: every key goes to the line, none walks or acts; the keyboard panel stays shut
    keys['C'] = true; tick(); CHECK(chats == 0 && ui.chatting && ui.draft.empty());
    tick(); CHECK(ui.draft.empty());                                  // the key that opened it types nothing
    keys.fill(false); tick(); keys['H'] = true; tick(); CHECK(ui.draft.size() == 1);
    tick(); CHECK(ui.draft.size() == 1);                              // held: typed once
    {
        const auto place = ui.local.position;
        keys.fill(false); tick(); keys['W'] = true; tick(); tick(); CHECK(ui.draft.size() == 2 && ui.local.position == place);
        keys.fill(false); tick(); keys[VK_ESCAPE] = true; tick(); CHECK(!ui.chatting && ui.draft.empty() && ui.grid && ui.pageUp);   // Esc drops the line only
        keys.fill(false); tick(); keys['C'] = true; tick(); keys.fill(false); tick(); CHECK(ui.chatting);
        keys['I'] = true; tick(); keys.fill(false); tick(); keys[VK_BACK] = true; tick(); CHECK(ui.draft.empty());
        keys.fill(false); tick(); keys['O'] = true; tick(); keys.fill(false); tick();
    }
    g.cab[0].seat[1] = 2;
    keys[VK_RETURN] = true; tick(); CHECK(!ui.chatting && ui.draft.empty());
    tick(); CHECK(!g.cab[0].ready[0]); // Sending a line cannot confirm readiness.
    keys.fill(false); tick(); keys[VK_RETURN] = true; tick();
    CHECK(g.cab[0].ready[0] && g.cab[0].state == Open);
    keys.fill(false); tick(); front = false; keys[VK_ESCAPE] = true; tick();
    CHECK(backs == 0);
    front = true; tick(); CHECK(backs == 0);
    // Esc / START open the pause menu; nothing leaves the lounge but its QUIT row. B alone does nothing.
    keys.fill(false); tick(); ui.pause = 0;      // (the Esc held while the focus came back counted as a press)
    keys.fill(false); tick(); keys[VK_ESCAPE] = true; tick(); CHECK(backs == 0 && ui.pause == 1 && ui.pauseSel == 0);
    keys.fill(false); tick(); keys[VK_DOWN] = true; tick(); CHECK(ui.pauseSel == 1);
    const auto seatWas = g.cab[0].seat[0]; g.cab[0].seat[0] = 0;       // off the cabinet: RESPAWN leaves a seated player be
    ui.local.position = {3, 0, 4};
    keys.fill(false); tick(); keys[VK_RETURN] = true; tick();                                                 // RESPAWN
    CHECK(ui.pause == 0 && backs == 0 && ui.local.position.x == lounge_level::Active().spawn.position.x && ui.local.position.z == lounge_level::Active().spawn.position.z);
    g.cab[0].seat[0] = seatWas;
    keys.fill(false); tick(); keys[VK_ESCAPE] = true; tick(); CHECK(ui.pause == 1);
    keys.fill(false); tick(); keys[VK_DOWN] = true; tick(); keys.fill(false); tick(); keys[VK_DOWN] = true; tick(); CHECK(ui.pauseSel == 2);
    keys.fill(false); tick(); keys[VK_RETURN] = true; tick(); CHECK(ui.pause == 2 && ui.pauseSel == 0);      // SETTINGS
    keys.fill(false); tick(); keys[VK_LEFT] = true; tick(); CHECK(musicVolume == 65);
    keys.fill(false); tick(); keys[VK_RIGHT] = true; tick(); CHECK(musicVolume == 70);
    keys.fill(false); tick(); keys[VK_ESCAPE] = true; tick(); CHECK(ui.pause == 1 && ui.pauseSel == 2);
    keys.fill(false); tick(); keys[VK_ESCAPE] = true; tick(); CHECK(ui.pause == 0 && !ui.quit.load() && backs == 0);
    keys.fill(false); tick(); physical = 0x2000; tick(); CHECK(ui.pause == 0 && backs == 0 && !ui.quit.load());   // B
    physical = 0; tick(); physical = 0x0010; tick(); CHECK(ui.pause == 1);                                          // START
    physical = 0; tick(); physical = 0x0002; tick(); physical = 0; tick(); physical = 0x0002; tick(); physical = 0; tick(); physical = 0x0002; tick(); CHECK(ui.pauseSel == 3);
    physical = 0; tick(); physical = 0x1000; tick(); CHECK(ui.pause == 0 && ui.quit.load() && backs == 0);       // QUIT THE LOUNGE
    physical = 0; tick(); ui.quit = false;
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
    {   // the big screen: its list, the full view, and the way back; nothing else acts meanwhile
        lounge_level::LevelData level = lounge_level::Fallback();
        level.spawn = {{0, 0, 17}, 0};
        level.walk.push_back({{0, -.5f, 0}, {50, .5f, 50}});
        lounge_level::SetActive(level); lounge_view::state::nativeReady = true;
        for (auto& c : g.cab) c = {};
        ui.grid = false; ui.courtyardShown = true;
        auto press = [&](int key) { keys.fill(false); tick(); keys[key] = true; tick(); keys.fill(false); tick(); };
        keys.fill(false); physical = 0; tick();
        const auto place = ui.local.position;
        CHECK(LoungeView().nearScreen && !LoungeView().watchFull);
        press('E'); CHECK(ui.watchMenu && watched < 0);                     // no match: an empty list that closes again
        press('E'); CHECK(ui.watchMenu && watched < 0);
        press(VK_ESCAPE); CHECK(!ui.watchMenu && !ui.grid);
        for (int i : {4, 11}) { g.cab[i].state = Playing; g.cab[i].seat[0] = 20 + i; g.cab[i].seat[1] = 40 + i; }
        press('E'); CHECK(ui.watchMenu && ui.watchSel == 4);
        press(VK_DOWN); CHECK(ui.watchSel == 11);
        press(VK_DOWN); CHECK(ui.watchSel == 4);                            // around, with no "stop" while none is watched
        press(VK_UP); g.cab[11] = {};                                       // the match under the cursor ends as A is pressed
        keys[VK_RETURN] = true; tick(); CHECK(ui.watchMenu && watched < 0 && ui.watchSel == 4);
        press(VK_RETURN); CHECK(!ui.watchMenu && watched == 4);
        press('E'); CHECK(ui.watchMenu && !ui.watchFull); press(VK_ESCAPE);  // no picture yet: the list, not a black view
        watchPhase = lounge_spectate::Phase::Live;
        press('E'); CHECK(ui.watchFull && LoungeView().watchFull);
        keys['W'] = true; tick(); tick(); CHECK(ui.local.position == place); keys.fill(false);
        press('C'); CHECK(ui.chatting); press(VK_ESCAPE); CHECK(!ui.chatting && ui.watchFull);
        press(VK_ESCAPE); CHECK(!ui.watchFull && !ui.grid && watched == 4);
        physical = 0x1000; tick(); CHECK(ui.watchFull); physical = 0; tick();
        watchPhase = lounge_spectate::Phase::Between; tick(); CHECK(!ui.watchFull);       // the match ended under it
        press('X'); CHECK(ui.watchMenu && watched == 4);
        press(VK_UP); CHECK(ui.watchSel == -1); press(VK_RETURN); CHECK(!ui.watchMenu && watched < 0);
        g.cab[4].seat[0] = 1;                                               // the player's own match is not offered
        CHECK(lounge_view::LiveMatches(LoungeView().cards, false).empty());
        for (auto& c : g.cab) c = {};
        lounge_view::state::nativeReady = false; lounge_level::UseFallback(); tick();
        CHECK(!lounge_view::NearScreen({0, 0, 5}) && !lounge_view::NearScreen({0, 0, 24}) && !lounge_view::NearScreen({12, 0, 20}) && lounge_view::NearScreen({3, 0, 18}));
    }
    {   // the fighter menu: F / LB opens it, the cursor previews a fighter that has a model, Esc puts the old one
        // back, Enter keeps the choice; while it is open nothing else acts
        using namespace lounge_fighters;
        char temp[MAX_PATH] = "";
        GetTempPathA(MAX_PATH, temp);
        const std::string folder = std::string(temp) + "ttt2_lounge_avatars_test_" + std::to_string(GetCurrentProcessId());
        CHECK(CreateDirectoryA(folder.c_str(), nullptr));
        SetEnvironmentVariableA("TTT2_LOUNGE_AVATARS", folder.c_str()); _putenv_s("TTT2_LOUNGE_AVATARS", folder.c_str());
        for (const char* name : {"/alx.glb", "/asa.glb"}) { std::FILE* f = std::fopen((folder + name).c_str(), "wb"); CHECK(f); std::fclose(f); }
        const uint64_t have = Installed();
        CHECK(have == (1ull | 1ull << EntryOf(Pack("alx")) | 1ull << EntryOf(Pack("asa"))));
        lounge_view::state::fighter = 0; lounge_view::state::fighterChosen = false;
        ui.grid = false;
        keys.fill(false); physical = 0; tick();
        const auto place = ui.local.position;
        const int backsBefore = backs, chatsBefore = chats;
        const auto seatBefore = g.cab[0].seat[0];
        keys['F'] = true; tick(); CHECK(ui.fighterMenu && ui.fighterSel == 0 && lounge_view::state::fighterMenu.load());
        tick(); CHECK(ui.fighterMenu);                                   // held: no second action
        keys.fill(false); keys['W'] = true; keys['C'] = true; tick();
        CHECK(ui.local.position == place && chats == chatsBefore);        // no walking, no chat under the menu
        keys.fill(false); tick(); keys[VK_RIGHT] = true; tick();
        CHECK(ui.fighterSel == 1 && lounge_view::state::fighter.load() == 0);   // ARMOR KING: no model, not shown
        keys.fill(false); tick(); keys[VK_RETURN] = true; tick();
        CHECK(ui.fighterMenu && !lounge_view::state::fighterChosen.load());    // and cannot be chosen
        keys.fill(false); tick(); keys[VK_RIGHT] = true; tick();
        CHECK(ui.fighterSel == 2 && lounge_view::state::fighter.load() == Pack("alx"));   // previewed
        keys.fill(false); tick(); keys[VK_ESCAPE] = true; tick();
        CHECK(!ui.fighterMenu && lounge_view::state::fighter.load() == 0 && backs == backsBefore && !lounge_view::state::fighterChosen.load());
        CHECK(!lounge_view::state::fighterMenu.load() && !ui.grid);
        keys.fill(false); tick(); physical = 0x0100; tick(); CHECK(ui.fighterMenu);       // LB
        physical = 0; tick(); physical = 0x0002; tick(); CHECK(ui.fighterSel == 4);       // d-pad down
        physical = 0; tick(); physical = 0x0008; tick(); CHECK(ui.fighterSel == 5 && lounge_view::state::fighter.load() == Pack("asa"));
        physical = 0; tick(); physical = 0x1000; tick();
        CHECK(!ui.fighterMenu && lounge_view::state::fighter.load() == Pack("asa") && lounge_view::state::fighterChosen.load());
        CHECK(LoungeView().fighter == 5 && g.cab[0].seat[0] == seatBefore);
        physical = 0; tick(); keys['F'] = true; tick(); CHECK(ui.fighterMenu && ui.fighterSel == 5);   // opens on the current one
        keys.fill(false); tick(); keys[VK_ESCAPE] = true; tick(); CHECK(lounge_view::state::fighter.load() == Pack("asa"));
        keys.fill(false); tick();
        lounge_view::state::fighter = 0; lounge_view::state::fighterChosen = false;
        for (const char* name : {"/alx.glb", "/asa.glb"}) DeleteFileA((folder + name).c_str());
        RemoveDirectoryA(folder.c_str());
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
        action = source[source.index("void CabinetAction("):source.index("// START (the keyboard's Esc) is the one way out")]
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
                          [KERNEL], "/link gdi32.lib user32.lib" if args.paint else "/link user32.lib" if args.input else "")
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
            for name in ("grid", "grid_ps", "grid_kb", "courtyard", "overlay", "fighters", "outfit", "wheel", "wheel_kb", "quick", "chat", "screen", "screen_wait", "matches", "full"):
                raw = (Path(folder) / (name + ".bgra")).read_bytes()
                Image.frombytes("RGBA", (1280, 720), raw, "raw", "BGRA").save(args.work_dir / ("lounge-" + name + ".png"))

if __name__ == "__main__":
    main()
