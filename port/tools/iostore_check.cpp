// iostore_check [-n every] <file.utoc>..: unpacks every n-th chunk of a container and compares it with the BLAKE3 hash the
// container itself keeps: a check of src/importer/iostore.cpp and kraken.cpp against the player's own Tekken 8.
#include "../src/importer/iostore.h"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <map>
#include <mutex>
#include <thread>
namespace {
constexpr uint32_t IV[8] = { 0x6A09E667, 0xBB67AE85, 0x3C6EF372, 0xA54FF53A, 0x510E527F, 0x9B05688C, 0x1F83D9AB, 0x5BE0CD19 };
struct Node { uint32_t cv[8], block[16]; uint64_t counter; uint32_t length, flags; };
void Compress(const Node& n, uint32_t (&out)[8])
{
    static constexpr int P[16] = { 2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8 };
    uint32_t v[16], m[16], t[16];
    std::memcpy(v, n.cv, 32); std::memcpy(v + 8, IV, 16); std::memcpy(m, n.block, 64);
    v[12] = uint32_t(n.counter); v[13] = uint32_t(n.counter >> 32); v[14] = n.length; v[15] = n.flags;
    auto g = [&v](int a, int b, int c, int d, uint32_t x, uint32_t y) {
        v[a] += v[b] + x; v[d] = std::rotr(v[d] ^ v[a], 16); v[c] += v[d]; v[b] = std::rotr(v[b] ^ v[c], 12);
        v[a] += v[b] + y; v[d] = std::rotr(v[d] ^ v[a], 8); v[c] += v[d]; v[b] = std::rotr(v[b] ^ v[c], 7);
    };
    for (int r = 0; r < 7; ++r)
    {
        g(0, 4, 8, 12, m[0], m[1]); g(1, 5, 9, 13, m[2], m[3]); g(2, 6, 10, 14, m[4], m[5]); g(3, 7, 11, 15, m[6], m[7]);
        g(0, 5, 10, 15, m[8], m[9]); g(1, 6, 11, 12, m[10], m[11]); g(2, 7, 8, 13, m[12], m[13]); g(3, 4, 9, 14, m[14], m[15]);
        for (int i = 0; i < 16; ++i) t[i] = m[P[i]];
        std::memcpy(m, t, 64);
    }
    for (int i = 0; i < 8; ++i) out[i] = v[i] ^ v[i + 8];
}
Node Tree(const uint8_t* d, size_t size, uint64_t chunk)
{
    Node n{};
    std::memcpy(n.cv, IV, 32);
    if (size <= 1024)
    {
        for (size_t at = 0;; at += 64)
        {
            const size_t k = std::min<size_t>(64, size - at);
            std::memset(n.block, 0, 64); std::memcpy(n.block, d + at, k);
            n.counter = chunk; n.length = uint32_t(k); n.flags = (at ? 0 : 1) | (at + 64 >= size ? 2 : 0);
            if (at + 64 >= size) return n;
            uint32_t cv[8]; Compress(n, cv); std::memcpy(n.cv, cv, 32);
        }
    }
    const size_t left = std::bit_floor((size - 1) / 1024) * 1024;
    uint32_t a[8], b[8];
    Compress(Tree(d, left, chunk), a); Compress(Tree(d + left, size - left, chunk + left / 1024), b);
    std::memcpy(n.block, a, 32); std::memcpy(n.block + 8, b, 32);
    n.length = 64; n.flags = 4;
    return n;
}
}
int main(int argc, char** argv)
{
    size_t every = 1; int a = 1, bad = 0;
    if (argc > 2 && !std::strcmp(argv[1], "-n")) { every = std::max(1, std::atoi(argv[2])); a = 3; }
    for (; a < argc; ++a)
    try
    {
        const importer::IoStore s(argv[a]);
        std::atomic<size_t> next{ 0 }, good{ 0 }, wrong{ 0 }, bytes{ 0 };
        std::map<std::string, size_t> errors; std::mutex lock; std::vector<std::thread> threads;
        for (int t = 0; t < 8; ++t) threads.emplace_back([&] {
            for (size_t i; (i = next.fetch_add(every)) < s.Chunks().size();)
            try
            {
                const auto d = s.Read(i);
                Node n = Tree(d.data(), d.size(), 0); n.flags |= 8;
                uint32_t h[8]; Compress(n, h);
                const bool ok = s.Hash(i) && !std::memcmp(h, s.Hash(i), 20);
                ++(ok ? good : wrong); bytes += d.size();
            }
            catch (const std::exception& e) { const std::lock_guard g(lock); ++errors[e.what()]; }
        });
        for (auto& t : threads) t.join();
        std::printf("%s: %zu right, %zu wrong, %zu MB\n", argv[a], good.load(), wrong.load(), bytes.load() >> 20);
        for (auto& [e, n] : errors) std::printf("   %zu x %s\n", n, e.c_str());
        bad |= wrong || !errors.empty();
        std::fflush(stdout);
    }
    catch (const std::exception& e) { std::printf("%s: FAILED: %s\n", argv[a], e.what()); bad = 1; }
    return bad;
}
