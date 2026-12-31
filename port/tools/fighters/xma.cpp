// xma <in: an XMA2 .wav, one stream> <out: 16-bit PCM, little endian>: the game's own sounds for the importer (game360.sound).
// The decoder is the port's (xma_core.h), driven like the console's: a context in memory, a ring of blocks for the samples.
#include "runtime/kernel/xma_core.h"
#include <cstdlib>
#include <string>

int wmain(int argc, wchar_t** argv)
{
    if (argc != 3) return 2;
    std::FILE* f = _wfopen(argv[1], L"rb");
    if (!f) return 2;
    std::vector<uint8_t> file;
    for (uint8_t part[65536]; const size_t n = std::fread(part, 1, sizeof(part), f);) file.insert(file.end(), part, part + n);
    std::fclose(f);
    const auto word = [&](size_t at, int n) { uint32_t v = 0; for (int i = n; i--;) v = v << 8 | file[at + size_t(i)]; return v; };
    uint32_t channels = 0, rate = 0, data = 0, size = 0;
    if (file.size() < 60 || std::memcmp(&file[0], "RIFF", 4)) return 3;
    for (size_t at = 12; at + 8 <= file.size();)
    {
        const uint32_t n = word(at + 4, 4);
        if (n > file.size() - at - 8) return 3;
        if (!std::memcmp(&file[at], "fmt ", 4) && n >= 8) channels = word(at + 10, 2), rate = word(at + 12, 4);
        if (!std::memcmp(&file[at], "data", 4)) data = uint32_t(at + 8), size = n;
        at += 8 + n + (n & 1);
    }
    uint32_t code = 0;
    while (code < 4 && xma::kRates[code] != rate) ++code;
    const uint32_t packets = size / xma::kPacketBytes;
    if (channels < 1 || channels > 2 || code == 4 || !packets || packets > 4095) return 3;

    constexpr uint32_t kArray = 0x1000, kRing = 0x10000, kInput = 0x20000, kBlocks = 30;
    std::vector<uint8_t> memory(kInput + size + 65536);
    std::memcpy(&memory[kInput], &file[data], size);
    const auto load = [&](uint32_t at) { const uint8_t* p = &memory[at]; return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; };
    const auto store = [&](uint32_t at, uint32_t v) { for (int i = 0; i < 4; ++i) memory[at + i] = uint8_t(v >> (24 - 8 * i)); };
    av_log_set_level(AV_LOG_QUIET);
    xma::Decoder decoder;
    decoder.Attach(memory.data(), kArray);
    const uint32_t c = decoder.Allocate();
    store(c, packets | 1u << 20 | kBlocks << 22);
    store(c + 4, code << 27 | (channels - 1) << 29 | 1u << 31);
    store(c + 8, xma::kPacketHeaderBits);
    store(c + 20, kInput);
    store(c + 28, kRing);

    std::FILE* out = _wfopen(argv[2], L"wb");
    if (!out) return 2;
    uint64_t total = 0;
    for (;;)
    {
        const uint32_t from = load(c) >> 27;
        store(c + 36, from);                                       // all read: the whole ring is free
        store(c + 4, load(c + 4) | 1u << 31);
        const uint64_t before = decoder.GetStats().bytesOut;
        decoder.Kick(c);
        const uint32_t made = uint32_t(decoder.GetStats().bytesOut - before);
        if (!made) break;
        for (uint32_t i = 0; i < made; i += 2)
        {
            const uint8_t* p = &memory[kRing + (from * xma::kBlockBytes + i) % (kBlocks * xma::kBlockBytes)];
            const uint8_t sample[2] = { p[1], p[0] };
            std::fwrite(sample, 1, 2, out);
        }
        total += made;
    }
    std::fclose(out);
    return total && !decoder.GetStats().decodeErrors ? 0 : 4;
}
