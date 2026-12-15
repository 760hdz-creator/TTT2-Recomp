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
        }
        CHECK(CodeOf(0) == 0 && EntryOf(0) == 0 && EntryOf(Pack("zzz")) == 0 && Pack("ab") == 0 && Pack("abcd") == 0 && Pack(nullptr) == 0);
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
        for (float move : {1.0f, 2.0f}) {
            const Gait g = GaitOf(move);
            CHECK(g.duty > .2f && g.duty < .8f && g.cycle == Cycle(move));
            float z0, z1, lift, pitch;
            Step(g, .1f * g.duty, z0, lift, pitch); CHECK(lift == 0);
            Step(g, .9f * g.duty, z1, lift, pitch); CHECK(lift == 0 && pitch > 0);              // the heel is up as it leaves
            CHECK(std::abs((z0 - z1) - .8f * g.duty * g.cycle) < 1e-5f);
            float last = 0;
            for (int i = 0; i <= 200; ++i) {                                                     // no jump anywhere in the cycle
                float z; Step(g, float(i) / 200, z, lift, pitch);
                CHECK(lift >= 0 && lift <= g.lift + 1e-5f && std::abs(z) <= g.duty * g.cycle * .5f + 1e-5f);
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
        for (float move : {1.0f, 2.0f}) {
            const Gait g = GaitOf(move);
            for (int raised = 0; raised < 2; ++raised) {
                Vec3 before{};
                for (int i = 0; i < 32; ++i) {
                    pose = {}; pose.move = move; pose.phase = float(i) / 32;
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
            pose = {}; pose.move = move; pose.phase = .05f;
            Pose(k, pose, m);
            CHECK(at(AshiR).z > .2f && at(AshiL).z < -.05f);                                     // the right foot has just landed ahead
            CHECK(at(TeR).z < at(TeL).z);                                                        // the arms the other way
            CHECK(Point(m[Panel], k.tip[Panel]).z > .2f);                                        // the skirt's front goes with that leg
            pose.phase = .55f;
            Pose(k, pose, m);
            CHECK(at(AshiL).z > .2f && at(TeL).z < at(TeR).z);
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
        pose = {}; pose.wave = 1;
        Pose(k, pose, m);
        CHECK(finite() && at(TeR).y > 1.6f && at(TeL).y < 1.05f);                                // the right hand up
        CHECK(Length(Point(m[Finger3], k.tip[Finger3]) - at(TeR)) > open);                       // and open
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
        view.fighterMenu = false; Publish(view);
    }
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
            for name in ("grid", "courtyard", "overlay", "fighters"):
                raw = (Path(folder) / (name + ".bgra")).read_bytes()
                Image.frombytes("RGBA", (1280, 720), raw, "raw", "BGRA").save(args.work_dir / ("lounge-" + name + ".png"))

if __name__ == "__main__":
    main()
