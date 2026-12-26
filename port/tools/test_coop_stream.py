"""A friend's PAIR PLAY video and sound on the wire (coop_stream.h): parts, recovery, order, loss; no game needed."""
from pathlib import Path
import subprocess
import tempfile

from test_vcmpgtuh import compile_one

KERNEL = Path(__file__).resolve().parents[1] / "src/runtime/kernel"
SOURCE = r'''
#include "coop_stream.h"
#include <cmath>
#include <cstdio>
#include <random>
using namespace coop_stream;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); return 1; } } while (0)
struct Part { PartHead h; std::vector<uint8_t> d; };
std::vector<uint8_t> Made(uint32_t n, size_t size) { std::vector<uint8_t> v(size); std::mt19937 r(n); for (auto& b : v) b = uint8_t(r()); return v; }
std::vector<Part> Cut(uint32_t n, bool key, size_t size) {
    std::vector<Part> p; const auto d = Made(n, size);
    Split(n, key, n * 10, d.data(), d.size(), [&](const PartHead& h, const uint8_t* b, size_t s) { p.push_back({h, {b, b + s}}); });
    return p;
}
constexpr int64_t Up = 1064438000;                                               // a PC's clock does not begin at 0
int main() {
    int checks = 0;
    for (size_t size : {size_t(1), PartBytes - 1, PartBytes, PartBytes + 1, PartBytes * 10, PartBytes * 10 + 1, PartBytes * 11 + 7, size_t(394000)}) {
        const auto parts = Cut(1, true, size);
        CHECK(parts.size() == DataParts(size) + RecoveryParts(size));
        for (size_t lost = 0; lost < parts.size() && lost < 24; ++lost) for (size_t also = lost; also < parts.size() && also < 24; ++also) {   // any two parts may go missing, in any order
            Assembler a; std::vector<Frame> out;
            for (size_t i = parts.size(); i-- > 0;) if (i != lost && i != also) CHECK(a.Add(parts[i].h, parts[i].d.data(), parts[i].d.size(), 1, out));
            CHECK(out.size() == 1 && out[0].key && out[0].padSeq == 10 && out[0].data == Made(1, size));
        }
    }
    {   // late frames wait for the one before; twice is once
        Assembler a; std::vector<Frame> out; int64_t now = 5000;
        auto add = [&](const std::vector<Part>& p) { for (const Part& x : p) a.Add(x.h, x.d.data(), x.d.size(), now, out); };
        add(Cut(2, false, 500)); CHECK(out.empty() && !a.Synced());
        add(Cut(1, true, 9000)); CHECK(out.size() == 2 && out[1].number == 2 && a.Synced());
        add(Cut(4, false, 3000)); CHECK(out.size() == 2);
        add(Cut(3, false, 3000)); CHECK(out.size() == 4 && out[2].number == 3 && out[3].number == 4);
        add(Cut(3, false, 3000)); CHECK(out.size() == 4);
        add(Cut(6, false, 3000)); add(Cut(7, false, 3000)); CHECK(a.Synced() && out.size() == 4);   // 5 may still come
        for (uint32_t f = 12; f < 24; ++f) add(Cut(f, false, 900));
        CHECK(a.Synced() && out.size() == 4);                                      // many at once are no loss
        now += 61; add(Cut(8, false, 3000)); CHECK(!a.Synced() && out.size() == 4);                            // no: a whole picture is needed
        add(Cut(9, false, 3000)); CHECK(out.size() == 4);
        add(Cut(10, true, 20000)); CHECK(a.Synced() && out.size() == 5 && out[4].number == 10);
        add(Cut(11, false, 100)); CHECK(out.size() == 18 && out[17].number == 23);
    }
    {   // what another PC could send
        Assembler a; std::vector<Frame> out; uint8_t b[PartBytes] = {};
        CHECK(!a.Add({1, 0, 0, 0, 1}, b, 0, 1, out) && !a.Add({1, 0xFFFFFFFF, 0, 0, 1}, b, PartBytes, 1, out));
        CHECK(!a.Add({1, 5000, 0, 7, 1}, b, PartBytes, 1, out) && !a.Add({1, 5000, 0, 0, 1}, b, 7, 1, out) && !a.Add({1, 5000, 0, 4, 1}, b, PartBytes, 1, out));
        CHECK(a.Add({1, 5000, 0, 0, 1}, b, PartBytes, 1, out) && a.Add({1, 1000, 0, 0, 1}, b, 1000, 1, out) && out.empty());
    }
    for (double loss : {0.001, 0.01, 0.03}) {                                       // 60 frames a second of 10 kB, a new key 6 frames after a loss
        Assembler a; std::vector<Frame> out; std::mt19937 r(5); std::uniform_real_distribution<> u(0, 1);
        int keyAt = 1, breaks = 0, shown = 0, plain = 0; bool was = true; const int n = 3600;
        for (int f = 1; f <= n; ++f) {
            const bool key = f == keyAt; bool hit = false;
            for (const Part& p : Cut(f, key, key ? 60000 : 10000)) { if (u(r) < loss) { hit |= p.h.part < DataParts(p.h.size); continue; } a.Add(p.h, p.d.data(), p.d.size(), f * 17, out); }
            plain += hit; for (const Frame& x : out) CHECK(x.data == Made(x.number, x.data.size()));
            shown += int(out.size()); out.clear();
            if (!a.Synced() && (was || f > keyAt + 6)) { breaks += was; keyAt = f + 6; }
            was = a.Synced();
        }
        std::printf("%.1f%% loss: %d of %d frames shown, %d breaks a minute (%d frames were hit)\n", loss * 100, shown, n, breaks, plain);
        CHECK(shown > n * (loss < 0.02 ? 0.99 : 0.93));
    }
    for (int kb : {250, 500, 1000}) {                                              // a line of that many KB a second, 30 ms long: the delay stays small
        Line line; double freeAt = 0, worst = 0; int sent = 0; std::vector<std::pair<double, uint32_t>> way; uint32_t f = 0;
        for (int64_t now = 1; now < 20000; ++now) {
            while (!way.empty() && way.front().first + 30 <= now) { line.Seen(way.front().second, Up + now); way.erase(way.begin()); }
            if (now % 17 || !line.Room(Up + now)) continue;
            ++sent; line.Sent(++f, 12000, Up + now); freeAt = (std::max)(freeAt, double(now)) + 12000.0 / kb; way.push_back({freeAt + 30, f});
            if (now > 3000) worst = (std::max)(worst, freeAt - now);
        }
        std::printf("line of %d KB/s: %.0f pictures a second, waits at most %.0f ms\n", kb, sent / 20.0, worst);
        CHECK(worst < 200 && sent > (kb >= 1000 ? 1100 : kb * 1000 / 12000 * 15));
    }
    for (int jitter : {0, 20, 40}) for (int way1 : {30, 50}) {                       // a good line whose packets take 0..jitter ms more, each way
        Line line; uint32_t rnd = 7; auto more = [&] { rnd = rnd * 1664525 + 1013904223; return jitter ? int((rnd >> 8) % uint32_t(jitter + 1)) : 0; };
        std::vector<std::pair<double, uint32_t>> video, pads; double freeAt = 0; uint32_t f = 0, seen = 0; int sent = 0;
        for (int64_t now = 1; now < 20000; ++now) {
            for (auto& v : video) if (v.first <= now && v.second > seen) seen = v.second;
            std::erase_if(video, [&](auto& v) { return v.first <= now; });
            if (now % 8 == 0) pads.push_back({double(now + way1 + more()), seen});
            for (auto& p : pads) if (p.first <= now) line.Seen(p.second, Up + now);
            std::erase_if(pads, [&](auto& p) { return p.first <= now; });
            if (now % 17 || !line.Room(Up + now)) continue;
            ++sent; line.Sent(++f, 9400, Up + now); freeAt = (std::max)(freeAt, double(now)) + 9.4; video.push_back({freeAt + way1 + more(), f});
        }
        std::printf("good line, %d ms one way, 0..%d ms jitter: %.0f pictures a second\n", way1, jitter, sent / 20.0);
        CHECK(sent > 1080);
    }
    for (int jitter : {0, 20}) for (int small : {3000, 6000}) {                     // small pictures and a scene cut every 3 s, on a line of 1000 KB/s
        Line line; uint32_t rnd = 9; auto more = [&] { rnd = rnd * 1664525 + 1013904223; return jitter ? int((rnd >> 8) % uint32_t(jitter + 1)) : 0; };
        std::vector<std::pair<double, uint32_t>> video, pads; double freeAt = 0; uint32_t f = 0, seen = 0; int sent = 0, burst = 0;
        for (int64_t now = 1; now < 30000; ++now) {
            for (auto& v : video) if (v.first <= now && v.second > seen) seen = v.second;
            std::erase_if(video, [&](auto& v) { return v.first <= now; });
            if (now % 8 == 0) pads.push_back({double(now + 25 + more()), seen});
            for (auto& p : pads) if (p.first <= now) line.Seen(p.second, Up + now);
            std::erase_if(pads, [&](auto& p) { return p.first <= now; });
            if (now % 3000 == 0) burst = 3;
            if (now % 17 || !line.Room(Up + now)) continue;
            const size_t bytes = burst ? 70000 : size_t(small); burst -= burst > 0;
            ++sent; line.Sent(++f, bytes, Up + now); freeAt = (std::max)(freeAt, double(now)) + double(bytes) / 1000; video.push_back({freeAt + 25 + more(), f});
        }
        std::printf("scene cuts, 0..%d ms jitter, pictures of %d bytes: %.0f pictures a second\n", jitter, small, sent / 30.0);
        CHECK(sent > 30 * 53);
    }
    {   // nothing is ever heard, or the last ones are lost: it goes on trying
        Line line; int sent = 0; for (int64_t now = 1; now < 3000; ++now) if (line.Room(Up + now)) line.Sent(uint32_t(++sent), 12000, Up + now);
        CHECK(sent >= 10 && sent < 40);
    }
    {   // sound
        SoundOut o; int16_t in[SoundSamples * 2], back[SoundSamples * 2]; double err = 0, sig = 0;
        for (uint32_t s = 0; s < 40; ++s) {
            for (int i = 0; i < SoundSamples; ++i) { const double t = (s * SoundSamples + i) / 48000.0; in[i * 2] = int16_t(9000 * std::sin(t * 2765)); in[i * 2 + 1] = int16_t(7000 * std::sin(t * 9000) + 3000 * std::sin(t * 700)); }
            Sound p; o.Encode(s, in, p);
            if (s % 3 == 1) continue;                                              // a lost packet hurts no other
            CHECK(DecodeSound(p, back));
            if (s) for (int i = 0; i < SoundSamples * 2; ++i) { err += std::pow(in[i] - back[i], 2); sig += std::pow(in[i], 2); }
        }
        std::printf("sound: %.1f dB signal to noise\n", 10 * std::log10(sig / err)); CHECK(sig / err > 300);
        Sound bad{}; bad.side[1].index = 200; CHECK(!DecodeSound(bad, back));
    }
    for (int jitter : {0, 20, 40}) for (int loss : {0, 1}) {                       // two minutes of sound: 0..jitter ms late, lost at random, played at its own pace
        SoundIn in; SoundOut o; static int16_t pcm[SoundSamples * 2]; uint32_t rnd = 11; auto next = [&] { rnd = rnd * 1664525 + 1013904223; return rnd >> 8; };
        const double each = 512 / 48.0; struct Both { Sound now, before; }; std::vector<std::pair<double, Both>> way; double mostWait = 0; uint32_t lost = 0; Sound was{};
        for (uint32_t s = 0; s < 11250; ++s) {
            Both p; p.before = was; o.Encode(s, pcm, p.now); was = p.now;
            if (loss && next() % 100 < uint32_t(loss)) { ++lost; continue; }
            way.push_back({s * each + (jitter ? double(next() % uint32_t(jitter * 10 + 1)) / 10 : 0), p});
        }
        std::stable_sort(way.begin(), way.end(), [](auto& a, auto& b) { return a.first < b.first; });
        double queued = 0, then = 0; uint32_t dryAt = 0;                            // packets the player has, the part played too
        for (auto& w : way) {
            if (in.Playing()) queued = (std::max)(0.0, queued - (w.first - then) / each);
            then = w.first;
            in.Add(w.second.now, &w.second.before, size_t(std::ceil(queued)), [&](const int16_t*) { queued += 1; });
            mostWait = (std::max)(mostWait, queued * each);
            if (w.first < 20000) dryAt = in.dry;
        }
        std::printf("sound, 0..%d ms jitter, %d%% loss: %u lost, %u missing, %u late, ran dry %u times (after 20 s: %u), waits at most %.0f ms\n", jitter, loss, lost, in.missing, in.late, in.dry, in.dry - dryAt, mostWait);
        CHECK(in.missing <= lost / 10 + 6 && in.dry - dryAt <= 2 && in.dry <= 8 && mostWait < 190);
    }
    {   // scene cuts: a moving picture is none, a new one is, once; softening keeps the brightness
        const int w = 1280, h = 720; std::vector<uint32_t> a(w * h), b(w * h), p; std::mt19937 r(3);
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const int v = 90 + int(60 * std::sin(x * .021) * std::cos(y * .017)) + int(r() % 40), z = (x / 90 + y / 70) % 2 ? 200 : 30;
            a[y * w + x] = v * 0x10101u; b[y * w + x] = uint32_t(z + r() % 40) * 0x10101u; }
        Cuts c; int soft = 0;
        for (int f = 0; f < 200; ++f) {
            const auto& s = f < 100 ? a : b; p.resize(s.size());
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) p[y * w + x] = s[y * w + (x + f * 4) % w];
            if (f >= 150) for (auto& v : p) v = 0;
            const int by = c.Next(p.data(), w, h, false); soft += by > 0; if (f == 100 || f == 150) CHECK(by == 8);
        }
        CHECK(c.found <= 3 && soft <= 27);
        CHECK(c.Next(p.data(), w, h, false) == 0 && c.Next(p.data(), w, h, true) == 8 && c.Next(p.data(), w, h, false) == 6);
        c.Next(a.data(), w, h, false); c.Next(b.data(), w, h, false); p.assign(p.size(), 0xFFFFFFFF); CHECK(c.Next(p.data(), w, h, false) == 8);   // cuts in a row
        for (int n : {2, 3, 4, 5, 6, 8}) { p = a; Soften(p.data(), w, h, n); double x = 0, y = 0; for (int i = 0; i < w * h; ++i) { x += a[i] & 255; y += p[i] & 255; } CHECK(std::fabs(x - y) / (w * h) < 1.5); }
    }
    for (uint32_t rate : {32000u, 44100u, 48000u}) {                               // the port's music: the same tone at 48000, nothing lost
        Music m; std::vector<float> in; double at = 0, err = 0, sig = 0; size_t got = 0, fed = 0;
        for (int block = 0; block < 1000; ++block) {
            while (double(fed) / rate < (block + 20) * 256 / 48000.0) { in.clear(); for (int i = 0; i < 1024; ++i) { const float v = float(.4 * std::sin(double(fed++) / rate * 6283.2)); in.push_back(v); in.push_back(-v); } m.Add(in.data(), 1024, rate); }
            float out[512] = {}; m.Mix(out, 256, 0.5f);
            for (int i = 0; i < 256; ++i, ++got) { const double want = .2 * std::sin((double(got) / 48000 + 1.0 / rate) * 6283.2); err += std::pow(out[i * 2] - want, 2) + std::pow(out[i * 2 + 1] + want, 2); sig += 2 * want * want; }
        }
        std::printf("music at %u: %.0f dB signal to noise\n", rate, 10 * std::log10(sig / err)); CHECK(sig / err > 1000);
    }
    std::printf("PASS %d checks\n", checks);
}
'''

if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="coop-test-") as folder:
        exe = compile_one(Path(folder), "coop", SOURCE, [KERNEL], "")
        r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
        print(r.stdout + r.stderr, end="")
        r.check_returncode()
