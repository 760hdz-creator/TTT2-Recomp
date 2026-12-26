"""Watching a lounge match: the messages, both ends' bookkeeping, and the video codec; no game or network needed."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from test_vcmpgtuh import compile_one

KERNEL = Path(__file__).resolve().parents[1] / "src/runtime/kernel"
RULES = r'''
#include "lounge_spectate.h"
#include <cstdio>
using namespace lounge_spectate;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
    int checks = 0;
    {   // messages: there and back, and what is cut short or too long is refused
        const uint8_t bytes[5] = {1, 2, 3, 4, 5};
        auto b = WriteVideo(7, {19, 0x12345678, 0xFFFFFFFE, true, bytes, 5});
        Video v;
        CHECK(b[0] == 7 && b[1] == VideoMsg && ReadVideo(b.data(), b.size(), v));
        CHECK(v.cabinet == 19 && v.match == 0x12345678 && v.seq == 0xFFFFFFFE && v.key && v.size == 5 && v.data[4] == 5);
        for (size_t n = 0; n <= VideoHeader; ++n) CHECK(!ReadVideo(b.data(), n, v));
        b.resize(VideoHeader + MaxVideoBytes + 1); CHECK(!ReadVideo(b.data(), b.size(), v));
        Ask a; b = WriteAsk(7, {3, 9, true});
        CHECK(ReadAsk(b.data(), b.size(), a) && a.cabinet == 3 && a.match == 9 && a.key && !ReadAsk(b.data(), 7, a));
        Refusal r; b = WriteRefusal(7, {3, 9, Why::NotYet});
        CHECK(ReadRefusal(b.data(), b.size(), r) && r.why == Why::NotYet);
        b[7] = 9; CHECK(!ReadRefusal(b.data(), b.size(), r));
    }
    {   // the fighter: four viewers, a fifth is refused, a silent one goes, key frames are rationed
        Viewers w;
        CHECK(w.Empty());
        for (uint64_t p = 1; p <= 4; ++p) CHECK(w.Add(p, false, 1000));
        CHECK(!w.Add(5, true, 1000) && w.Add(4, false, 1000) && w.Peers().size() == 4);
        CHECK(w.TakeKey(1000) && !w.TakeKey(1001));
        CHECK(w.Add(1, true, 1200) && !w.TakeKey(1200) && w.TakeKey(1000 + KeyMs));
        w.Expire(1000 + ViewerTimeoutMs); CHECK(w.Peers().size() == 4);
        w.Expire(1001 + ViewerTimeoutMs); CHECK(w.Peers().size() == 1 && w.Peers()[0] == 1);
        CHECK(w.Add(5, false, 6000)); w.Remove(1); w.Remove(5); CHECK(w.Empty());
    }
    {   // lost, repeated and reordered frames; the counter running over
        Gate g;
        CHECK(!g.Accept(5, false) && g.Accept(6, true) && g.Accept(7, false));
        CHECK(!g.Accept(7, false) && !g.Accept(6, true) && g.Synced() && g.Accept(8, false));
        CHECK(!g.Accept(10, false) && !g.Synced() && !g.Accept(11, false) && g.Accept(12, true) && g.Accept(13, false));
        g.Lost(); CHECK(!g.Accept(14, false) && g.Accept(15, true));
        Gate o; CHECK(o.Accept(0xFFFFFFFF, true) && o.Accept(0, false) && o.Accept(1, false));
    }
    const Table t{true, 9, {100, 200}};
    const uint8_t one = 1;
    auto video = [&](uint32_t match, uint32_t seq, bool key) { return Video{2, match, seq, key, &one, 1}; };
    {   // watching: asks once a second, takes only its fighter's frames of this match
        Watcher w; CHECK(!w.Step(t, 0).ask && w.State() == Phase::Off);
        w.Start(2, 1000);
        auto s = w.Step(t, 1000); CHECK(s.ask == 100 && s.match == 9 && s.key && w.State() == Phase::Asking);
        CHECK(!w.Step(t, 1500).ask && w.Step(t, 2000).ask == 100);
        CHECK(!w.Got(200, video(9, 1, true), 2100) && !w.Got(100, video(8, 1, true), 2100) && w.State() == Phase::Asking);
        Video other = video(9, 1, true); other.cabinet = 3; CHECK(!w.Got(100, other, 2100));
        CHECK(w.Got(100, video(9, 1, true), 2100) && w.State() == Phase::Live);
        s = w.Step(t, 3000); CHECK(s.ask == 100 && !s.key);
        // a lost frame: a whole picture is asked for at once, once, then with the usual asks
        CHECK(!w.Got(100, video(9, 3, false), 3100));
        s = w.Step(t, 3101); CHECK(s.ask == 100 && s.key && !w.Step(t, 3102).ask);
        s = w.Step(t, 4200); CHECK(s.ask == 100 && s.key);
        CHECK(w.Got(100, video(9, 9, true), 4300));
        // the next match at the same cabinet: nothing of the old one shows any more
        Table n = t; n.match = 10;
        s = w.Step(n, 4400); CHECK(s.leave == 100 && s.leaveMatch == 9 && s.ask == 100 && s.match == 10 && w.State() == Phase::Asking);
        CHECK(!w.Got(100, video(9, 10, true), 4500) && w.Got(100, video(10, 11, true), 4500));
        // the match is over: the next one is waited for, not for ever
        n.playing = false;
        s = w.Step(n, 5000); CHECK(s.leave == 100 && !s.ask && w.State() == Phase::Between);
        CHECK(!w.Got(100, video(10, 12, false), 5001));
        w.Step(n, 5000 + WaitNextMs); CHECK(w.State() == Phase::Between);
        w.Step(n, 5001 + WaitNextMs); CHECK(w.State() == Phase::Off);
    }
    {   // refused, or an older build that never answers: the other fighter, then no video
        Watcher w; w.Start(2, 0); w.Step(t, 1);
        w.Refused(200, {2, 9, Why::No}, 2); CHECK(!w.Step(t, 3).ask);
        w.Refused(100, {2, 9, Why::No}, 4);
        auto s = w.Step(t, 5); CHECK(s.leave == 100 && s.ask == 200);
        w.Step(t, 5 + SilenceMs); CHECK(w.State() == Phase::Asking);
        s = w.Step(t, 6 + SilenceMs); CHECK(s.leave == 200 && !s.ask && w.State() == Phase::NoVideo);
        Table n = t; n.match = 10; CHECK(w.Step(n, 7 + SilenceMs).ask == 100);            // their next match: asked again
    }
    {   // still at character select: waited for as long as it takes
        Watcher w; w.Start(2, 0); w.Step(t, 1);
        for (int64_t now = 100; now < 60000; now += 1000) { w.Refused(100, {2, 9, Why::NotYet}, now); w.Step(t, now + 1); CHECK(w.State() == Phase::Starting); }
        CHECK(w.Got(100, video(9, 1, true), 60000) && w.State() == Phase::Live);
        // the fighter goes silent mid-match: the other one takes over
        auto s = w.Step(t, 60001 + SilenceMs); CHECK(s.leave == 100 && s.ask == 200 && s.key);
        CHECK(w.Got(200, video(9, 70, true), 60100 + SilenceMs));
    }
    std::printf("PASS %d rule checks\n", checks);
}
'''
CODEC = r'''
#define NOMINMAX
#include <windows.h>
#include "lounge_video.h"
#include "lounge_spectate.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace lounge_spectate;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
static void Paint(std::vector<uint32_t>& p, int f) {
    p.resize(Width * Height);
    for (int y = 0; y < Height; ++y) for (int x = 0; x < Width; ++x) {
        int r = x * 255 / Width, g = y * 255 / Height, b = 96;
        if (std::abs(x - 40 - f * 6 % 560) < 30 && std::abs(y - 180) < 60) { r = 230; g = 40; b = 30; }
        if (y < 30 && (x / 20 + f / 10) % 2) { r = g = b = 240; }
        p[y * Width + x] = 0xFF000000u | r << 16 | g << 8 | b;
    }
}
static double Error(const std::vector<uint32_t>& a, const std::vector<uint32_t>& b) {
    double sum = 0;
    for (size_t i = 0; i < a.size(); ++i) for (int s = 0; s < 24; s += 8) sum += std::abs(int(a[i] >> s & 255) - int(b[i] >> s & 255));
    return sum / double(a.size() * 3);
}
int main() {
    int checks = 0;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string error;
    lounge_video::Encoder enc; lounge_video::Decoder dec, late;
    CHECK(enc.Open(error)); CHECK(dec.Open(error)); CHECK(late.Open(error));
    std::vector<uint32_t> src, out;
    std::vector<uint8_t> bits;
    size_t total = 0, biggest = 0; int shown = 0, lateShown = 0, keys = 0; double encMs = 0, decMs = 0, worst = 0;
    for (int f = 0; f < 150; ++f) {
        Paint(src, f);
        bool key = false;
        auto a = std::chrono::steady_clock::now();
        CHECK(enc.Encode(src.data(), f * 1000 / 30, f == 75, bits, key));
        auto b = std::chrono::steady_clock::now();
        CHECK(!bits.empty());                                  // low latency: a frame in, a frame out
        CHECK(f != 0 || key); CHECK(f != 75 || key);
        keys += key; total += bits.size(); biggest = (std::max)(biggest, bits.size());
        if (dec.Decode(bits.data(), bits.size(), out)) { ++shown; worst = (std::max)(worst, Error(src, out)); }
        decMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - b).count();
        encMs += std::chrono::duration<double, std::milli>(b - a).count();
        if (f >= 75 && late.Decode(bits.data(), bits.size(), out)) { ++lateShown; CHECK(Error(src, out) < 12); }
    }
    std::printf("frames %d/150, joined late %d/75, keys %d, %.0f kbit/s, biggest %zu, worst error %.1f, encode %.2f ms, decode %.2f ms\n",
        shown, lateShown, keys, total * 8.0 / 5 / 1000, biggest, worst, encMs / 150, decMs / 150);
    CHECK(shown >= 148 && lateShown >= 73 && worst < 12 && biggest <= MaxVideoBytes && total * 8 / 5 < 1500000);
    // junk: no crash, and the decoder is usable again after Open
    std::srand(1);
    for (int n = 0; n < 200; ++n) { bits.resize(1 + std::rand() % 5000); for (auto& x : bits) x = uint8_t(std::rand()); dec.Decode(bits.data(), bits.size(), out); }
    CHECK(dec.Open(error));
    bool key = false; Paint(src, 3);
    int again = 0;
    for (int f = 0; f < 4; ++f) { CHECK(enc.Encode(src.data(), 6000 + f * 33, f == 0, bits, key)); again += dec.Decode(bits.data(), bits.size(), out); }
    CHECK(again >= 2 && Error(src, out) < 12);
    std::printf("PASS %d codec checks\n", checks);
}
'''

LIVE = r'''
// Both ends with their real threads and codec in one process: peer 1 fights at cabinet 3 against peer 2, peer 3 watches.
#define NOMINMAX
#include <windows.h>
#include "lounge_spectate.h"
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <thread>
using namespace lounge_spectate;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); std::fflush(stderr); std::_Exit(1); } } while (0)
std::atomic<int> sent{0}, lost{0}, lossPct{0}, refused{0}; std::atomic<uint64_t> bytes{0};
bool XSocketSendLounge(uint64_t peer, const void* d, size_t n) {
    const uint8_t* p = static_cast<const uint8_t*>(d);
    if (p[1] == RefuseMsg) { ++refused; return Handle(1, p, n); }
    return peer == 1 && Handle(3, p, n);                                  // peer 2 never answers: an older build
}
bool XSocketSendLoungeVideo(uint64_t peer, const void* d, size_t n) {
    ++sent; bytes += n;
    if (std::rand() % 100 < lossPct) { ++lost; return true; }
    return Handle(1, static_cast<const uint8_t*>(d), n);
}
int main() {
    int checks = 0;
    std::vector<uint32_t> px(Width * Height), got; uint64_t serial = 0;
    Table table{true, 7, {1, 2}};
    int f = 0, shown = 0;
    auto run = [&](int ms) {                                              // a 60 Hz game
        shown = 0;
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < until) {
            ++f;
            if (CaptureDue()) {
                for (int y = 0; y < Height; ++y) for (int x = 0; x < Width; ++x)
                    px[y * Width + x] = 0xFF000000u | uint32_t(x * 255 / Width) << 16 | uint32_t(y * 255 / Height) << 8 | (std::abs(x - f * 3 % Width) < 20 ? 255 : 60);
                Captured(reinterpret_cast<const uint8_t*>(px.data()), Width * 4, 0);
            }
            Tick(table, 1);
            const uint64_t before = serial;
            if (Picture(got, serial) && serial != before) ++shown;
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
        }
    };
    SetFight(3, 7, false, {2, 3}); Watch(3); run(1500);
    CHECK(Status() == Phase::Starting && !CaptureDue() && refused > 0);    // still picking fighters
    SetFight(3, 7, true, {2, 3}); run(3000);
    CHECK(Status() == Phase::Live && shown > 45);
    double error = 0;
    for (int y = 0; y < Height; ++y) error += std::abs(int(got[y * Width + 320] >> 8 & 255) - y * 255 / Height) + std::abs(int(got[y * Width + 320] >> 16 & 255) - 127);
    CHECK(error / Height < 12);
    std::printf("live: %d pictures in 3 s, %d frames sent, %.0f kB\n", shown, sent.load(), bytes / 1000.0);
    lossPct = 5; run(6000);
    std::printf("5%% loss: %d pictures in 6 s, %d of %d lost\n", shown, lost.load(), sent.load());
    CHECK(Status() == Phase::Live && shown > 60);
    lossPct = 0; StopWatching(); Tick(table, 1);
    CHECK(Watching() == -1 && !Picture(got, serial));
    run(200); const int after = sent; run(700); CHECK(sent == after && !CaptureDue());   // a goodbye stops the fighter's work
    Watch(3); run(2500); CHECK(Status() == Phase::Live);
    SetFight(-1, 0, false, {}); table.playing = false; run(300); CHECK(Status() == Phase::Between && !Picture(got, serial) && !CaptureDue());
    SetFight(3, 8, true, {2, 3}); table = {true, 8, {1, 2}}; run(2500); CHECK(Status() == Phase::Live && shown > 25);   // the next match, by itself
    state::sending = false; StopWatching(); Tick(table, 1); Watch(3); run(400); CHECK(Status() == Phase::Asking && !CaptureDue());
    run(5500); CHECK(Status() == Phase::NoVideo);                        // switched off here, and the other never answers
    state::sending = true; SetFight(3, 9, true, {2}); table.match = 9; run(300); CHECK(!CaptureDue());                   // not a member: not served
    std::printf("PASS %d live checks\n", checks); std::fflush(stdout); std::_Exit(0);
}
'''


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rules-only", action="store_true")
    args = ap.parse_args()
    with tempfile.TemporaryDirectory(prefix="spectate-test-") as folder:
        runs = [("rules", RULES, "")]
        if not args.rules_only:
            runs.append(("codec", CODEC + '\n#include "lounge_video.cpp"\n', "/link ole32.lib mfuuid.lib wmcodecdspuuid.lib"))
            runs.append(("live", LIVE + '\n#include "lounge_video.cpp"\n#include "lounge_spectate.cpp"\n', runs[-1][2]))
        for name, source, link in runs:
            exe = compile_one(Path(folder), name, source, [KERNEL], link)
            result = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
            print(result.stdout + result.stderr, end="")
            result.check_returncode()


if __name__ == "__main__":
    main()
