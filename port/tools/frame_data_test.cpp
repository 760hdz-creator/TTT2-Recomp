// Plays a TTT2_FIGHT_REC recording through frame_data.h and prints each contact's result.
//   clang++ -std=c++20 -I port/src/runtime/kernel port/tools/frame_data_test.cpp -o frame_data_test.exe
//   frame_data_test rec.bin [battle state, 21]
#include "frame_data.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

int main(int argc, char** argv)
{
    constexpr uint32_t kFighter = 0x2A00, kMove = 0x80, kSide = 8 + kFighter + kMove, kTick = 16 + 2 * kSide;
    std::FILE* f = argc > 1 ? std::fopen(argv[1], "rb") : nullptr;
    if (!f) return 2;
    const uint32_t state = argc > 2 ? uint32_t(std::atoi(argv[2])) : 21;     // 22: the command list's demo
    std::vector<uint8_t> b(kTick);
    frame_data::Tracker t;
    frame_data::Panel old[2];
    while (std::fread(b.data(), 1, kTick, f) == kTick)
    {
        const uint32_t* head = reinterpret_cast<const uint32_t*>(b.data());
        if (head[2] != state || head[3]) { if (head[2] != state) t.Reset(); continue; }
        frame_data::Fighter s[2];
        for (int i = 0; i < 2; ++i)
        {
            const uint8_t* p = b.data() + 16 + i * kSide;
            const uint8_t *g = p + 8, *m = g + kFighter;
            auto u = [](const uint8_t* q) { return uint32_t(q[0]) << 24 | q[1] << 16 | q[2] << 8 | q[3]; };
            auto fl = [&](const uint8_t* q) { const uint32_t v = u(q); float r; std::memcpy(&r, &v, 4); return r; };
            s[i] = { u(p), u(g + 280), u(g + 1148), int(u(g + 212)), g[522] << 8 | g[523], int(u(g + 444)), int(u(g + 448)),
                     int(u(g + 488)), int(u(g + 96) >> 16), int(u(g + 440)), int(u(m + 0x64)), int(u(m + 0x68)), int(u(g + 872)), fl(g), fl(g + 8) };
        }
        t.Tick(s);
        for (int i = 0; i < 2; ++i)
        {
            const auto& p = t.Side(i);
            if (p.hasAdvantage && (p.hasAdvantage != old[i].hasAdvantage || p.knockdown != old[i].knockdown))
            {
                static const char* const how[] = { "-", "hit", "COUNTER", "block", "throw" };
                static const char* const lvl[] = { "-", "high", "mid", "low", "s.low", "?" };
                std::printf("%6u P%d i%d-%d %-5s %-7s dmg %d combo %d (%d) adv %+d%s%s dist %.1f\n", head[1], i + 1, p.startup, p.activeEnd,
                            lvl[int(p.level)], how[int(p.contact)], p.hitDamage, p.comboDamage, p.hits, p.advantage, p.knockdown ? " KND" : "",
                            p.punish ? " PUNISH" : "", p.metres);
            }
            if (p.contact == frame_data::Contact::Throw && p.totalDamage != old[i].totalDamage)
                std::printf("%6u P%d throw dmg %d total %d\n", head[1], i + 1, p.hitDamage, p.totalDamage);
            old[i] = p;
        }
    }
}
