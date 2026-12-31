// A block is cut into quanta of 256 KB, those into chunks of 128 KB. A chunk is four entropy coded byte arrays (literals,
// commands, offsets, lengths) and a string of raw bits read from both ends; the commands then copy literals and matches.
#include "kraken.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

namespace importer {
namespace {

using Bytes = std::vector<uint8_t>;

[[noreturn]] void Bad(const char* what) { throw std::runtime_error(std::string("damaged Kraken data: ") + what); }
void Need(bool ok, const char* what) { if (!ok) Bad(what); }

struct Span
{
    const uint8_t* at;
    const uint8_t* end;
    size_t Left() const { return size_t(end - at); }
    uint8_t Byte() { Need(at < end, "too short"); return *at++; }
    uint32_t Big(int n) { Need(Left() >= size_t(n), "too short"); uint32_t v = 0; while (n--) v = v << 8 | *at++; return v; }
    uint32_t Little(int n) { Need(Left() >= size_t(n), "too short"); uint32_t v = 0; for (int i = 0; i < n; ++i) v |= uint32_t(*at++) << 8 * i; return v; }
    Span Cut(size_t n) { Need(Left() >= n, "too short"); Span s{ at, at + n }; at += n; return s; }
};

// Bits from the highest of each byte down; `step` -1 walks the bytes from the end to the start. Past the edge come zeros;
// where a reader stopped is checked by its user.
class HighBits
{
public:
    HighBits(Span s, int step) : m_s(s), m_step(step) {}
    uint32_t Peek32() const
    {
        uint64_t v = 0;
        for (size_t i = 0; i < 5; ++i) v = v << 8 | At(m_bit / 8 + i);
        return uint32_t(v >> (8 - m_bit % 8));
    }
    uint32_t Get(uint32_t n)
    {
        Need(n <= 32, "a field too long");
        const uint32_t v = n ? Peek32() >> (32 - n) : 0;
        m_bit += n;
        return v;
    }
    uint32_t Zeros() const { return uint32_t(std::countl_zero(Peek32())); }
    size_t BytesUsed() const { return (m_bit + 7) / 8; }

private:
    uint8_t At(size_t i) const { return i < m_s.Left() ? (m_step > 0 ? m_s.at[i] : m_s.end[-1 - ptrdiff_t(i)]) : 0; }
    Span m_s;
    int m_step;
    size_t m_bit = 0;
};

// Bits from the lowest of each byte up, the bytes in either direction.
class LowBits
{
public:
    LowBits(Span s, int step) : m_s(s), m_step(step) {}
    uint32_t Peek(uint32_t n)
    {
        while (m_have < n) { m_bits |= uint64_t(Next()) << m_have; m_have += 8; }
        return uint32_t(m_bits & ((uint64_t(1) << n) - 1));
    }
    void Skip(uint32_t n) { m_bits >>= n; m_have -= n; m_used += n; }
    uint32_t Get(uint32_t n) { const uint32_t v = Peek(n); Skip(n); return v; }
    size_t BytesUsed() const { return (m_used + 7) / 8; }

private:
    uint8_t Next() { const size_t i = m_at++; return i < m_s.Left() ? (m_step > 0 ? m_s.at[i] : m_s.end[-1 - ptrdiff_t(i)]) : 0; }
    Span m_s;
    int m_step;
    uint64_t m_bits = 0;
    uint32_t m_have = 0;
    size_t m_at = 0, m_used = 0;
};

int Signed(uint32_t v) { return int(v >> 1) ^ -int(v & 1); }       // 0, -1, 1, -2, 2 ..

struct Run { uint32_t symbol, count; };

// How many extra numbers describe the gaps between the used symbols.
uint32_t GapNumbers(HighBits& b, uint32_t symbols)
{
    if (symbols == 256) return 0;
    const uint32_t x = 2 * std::min(257 - symbols, symbols), n = uint32_t(std::bit_width(x - 1)), z = (1u << n) - x;
    const uint32_t v = b.Peek32() >> (32 - n);
    if (v >> 1 >= z) { b.Get(n); return v - z; }
    b.Get(n - 1);
    return v >> 1;
}

std::vector<Run> SymbolRuns(HighBits& b, uint32_t symbols, uint32_t gaps, const uint8_t* sizes)
{
    std::vector<Run> runs;
    uint32_t at = 0, used = 0;
    auto gap = [&b](uint32_t n) { Need(n < 8, "a symbol gap"); return b.Get(n + 1) + (1u << (n + 1)) - 1; };
    if (gaps & 1) at = gap(*sizes++);
    for (uint32_t i = 0; i < gaps / 2; ++i, sizes += 2)
    {
        Need(sizes[0] < 9, "a symbol run");
        const uint32_t n = b.Get(sizes[0]) + (1u << sizes[0]);
        runs.push_back({ at, n });
        used += n;
        at += n + gap(sizes[1]);
    }
    Need(at < 256 && used < symbols && at + symbols - used <= 256, "the symbol runs");
    runs.push_back({ at, symbols - used });
    return runs;
}

std::vector<uint8_t> Unary(HighBits& b, size_t n)
{
    std::vector<uint8_t> v(n);
    for (uint8_t& x : v)
    {
        uint32_t zeros = 0, z;
        while ((z = b.Zeros()) == 32) { b.Get(32); Need((zeros += 32) < 255, "a unary number"); }
        zeros += z;
        b.Get(z + 1 > 32 ? 32 : z + 1);
        Need(zeros < 256, "a unary number");
        x = uint8_t(zeros);
    }
    return v;
}

// ---- Huffman: codes of 1 to 11 bits, in three or six interleaved streams ----

constexpr uint32_t kCodeBits = 11;

struct Code { uint8_t symbol, length; };

// lengths[s] = the code length of symbol s, 0 = not used. Returns how many are used; `only` = the last one seen.
uint32_t CodeLengths(HighBits& b, uint8_t (&lengths)[256], uint8_t& only)
{
    std::memset(lengths, 0, sizeof lengths);
    auto set = [&](uint32_t s, int n) {
        Need(s < 256 && n >= 1 && n <= int(kCodeBits) && !lengths[s], "a code length");
        lengths[s] = uint8_t(n);
        only = uint8_t(s);
    };
    if (b.Get(1))
    {
        Need(!b.Get(1), "an unknown code table");
        const uint32_t extra = b.Get(2), symbols = b.Get(8) + 1, gaps = GapNumbers(b, symbols);
        const std::vector<uint8_t> high = Unary(b, symbols + gaps);
        std::vector<uint32_t> value(symbols);
        for (uint32_t i = 0; i < symbols; ++i) value[i] = uint32_t(high[i]) << extra;
        if (extra) for (uint32_t& v : value) v |= b.Get(extra);
        std::vector<int> length(symbols);
        int sum = 0x1E;
        for (uint32_t i = 0; i < symbols; ++i)
        {
            const int d = Signed(value[i]);
            length[i] = d + (sum >> 2) + 1;
            Need(length[i] >= 1 && length[i] <= int(kCodeBits), "a code length");
            sum += d;
        }
        size_t k = 0;
        for (const Run& r : SymbolRuns(b, symbols, gaps, high.data() + symbols))
            for (uint32_t i = 0; i < r.count; ++i) set(r.symbol + i, length[k++]);
        return symbols;
    }
    if (!b.Get(1))
    {
        const uint32_t symbols = b.Get(8);
        Need(symbols != 0, "an empty code table");
        if (symbols == 1) { only = uint8_t(b.Get(8)); return 1; }
        const uint32_t n = b.Get(3);
        Need(n <= 4, "a code table");
        for (uint32_t i = 0; i < symbols; ++i) { const uint32_t s = b.Get(8); set(s, int(b.Get(n)) + 1); }
        return symbols;
    }
    auto gamma = [&b] { const uint32_t z = b.Zeros(); Need(z < 8, "a code table"); return b.Get(2 * (z + 1)) - 1; };
    const uint32_t extra = b.Get(2);
    uint32_t at = 0, symbols = 0;
    int average = 32;
    bool skip = !b.Get(1);
    while (at != 256)
    {
        if (skip && (at += gamma()) >= 256) break;
        skip = true;
        const uint32_t n = gamma();
        Need(n && at + n <= 256, "a code table");
        symbols += n;
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint32_t z = b.Zeros();
            Need(z <= (20u >> extra), "a code table");
            const uint32_t v = b.Get(z + extra + 1) + (z << extra) - (1u << extra);
            const int length = Signed(v) + ((average + 2) >> 2);
            set(at++, length);
            average = length + ((3 * average + 2) >> 2);
        }
    }
    Need(at == 256 && symbols >= 2, "a code table");
    return symbols;
}

void HuffmanStreams(Span s, size_t split, const Code* codes, uint8_t* out, size_t size)
{
    Need(split <= s.Left(), "a stream's length");
    const Span first = s.Cut(split);
    LowBits a(first, 1), mid(s, 1), end(s, -1);
    LowBits* const order[3] = { &a, &end, &mid };
    for (size_t i = 0, k = 0; i < size; ++i, k = k == 2 ? 0 : k + 1)
    {
        const Code c = codes[order[k]->Peek(kCodeBits)];
        order[k]->Skip(c.length);
        out[i] = c.symbol;
    }
    Need(a.BytesUsed() == first.Left() && mid.BytesUsed() + end.BytesUsed() == s.Left(), "the streams do not end where they should");
}

void Huffman(Span s, uint8_t* out, size_t size, bool six)
{
    HighBits b(s, 1);
    uint8_t lengths[256], only = 0;
    if (CodeLengths(b, lengths, only) == 1) { std::memset(out, only, size); return; }
    Need(b.BytesUsed() <= s.Left(), "too short");
    s.at += b.BytesUsed();
    Code codes[1u << kCodeBits];
    uint32_t at = 0;
    for (uint32_t n = 1; n <= kCodeBits; ++n)
        for (uint32_t sym = 0; sym < 256; ++sym)
            if (lengths[sym] == n)
                for (uint32_t k = 1u << (kCodeBits - n); k; --k, ++at)
                {
                    Need(at < std::size(codes), "too many codes");
                    uint32_t r = 0;
                    for (uint32_t i = 0; i < kCodeBits; ++i) r |= (at >> i & 1) << (kCodeBits - 1 - i);
                    codes[r] = { uint8_t(sym), uint8_t(n) };
                }
    Need(at == std::size(codes), "too few codes");
    if (!six)
    {
        const uint32_t split = s.Little(2);
        HuffmanStreams(s, split, codes, out, size);
        return;
    }
    const size_t half = (size + 1) / 2;
    Span left = s.Cut(0);
    { const uint32_t n = s.Little(3); left = s.Cut(n); }
    const uint32_t splitLeft = left.Little(2), splitRight = s.Little(2);
    HuffmanStreams(left, splitLeft, codes, out, half);
    HuffmanStreams(s, splitRight, codes, out + half, size - half);
}

// ---- tANS: five states over one stream read from both ends ----

struct State { uint16_t base; uint8_t bits, symbol; };

std::vector<State> StateTable(HighBits& b, uint32_t tableBits)
{
    const uint32_t size = 1u << tableBits;
    std::vector<uint32_t> weight(256, 0);
    if (b.Get(1))
    {
        const uint32_t q = b.Get(3), symbols = b.Get(8) + 1;
        Need(symbols >= 2, "a state table");
        const uint32_t gaps = GapNumbers(b, symbols);
        const std::vector<uint8_t> high = Unary(b, symbols + gaps);
        const std::vector<Run> runs = SymbolRuns(b, symbols, gaps, high.data() + symbols);
        int average = 6;
        uint32_t sum = 0;
        size_t k = 0;
        for (const Run& r : runs)
            for (uint32_t i = 0; i < r.count; ++i)
            {
                const uint32_t n = q + high[k++];
                Need(n <= 15, "a weight");
                int v = int(b.Get(n)) + (1 << n) - (1 << q);
                const int quarter = average >> 2;
                int limit = 2 * quarter;
                if (v <= limit) v = quarter + Signed(uint32_t(v));
                limit = std::min(limit, v);
                average += limit - quarter;
                Need(v >= 0, "a weight");
                weight[r.symbol + i] = uint32_t(v) + 1;
                sum += uint32_t(v) + 1;
            }
        Need(sum == size, "the weights");
    }
    else
    {
        const uint32_t count = b.Get(3) + 1, deltaBits = b.Get(uint32_t(std::bit_width(tableBits)));
        Need(deltaBits && deltaBits <= tableBits, "a state table");
        uint32_t w = 0, sum = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t s = b.Get(8);
            w += b.Get(deltaBits);
            Need(w && !weight[s], "a weight");
            weight[s] = w;
            sum += w;
        }
        const uint32_t s = b.Get(8);
        Need(!weight[s] && sum < size && size - sum >= w && size - sum > 1, "the weights");
        weight[s] = size - sum;
    }

    // The symbols of weight 1 stand at the end; the others are dealt out in turn to four parts of the rest.
    std::vector<State> table(size);
    uint32_t singles = 0;
    for (uint32_t w : weight) singles += w == 1;
    const uint32_t rest = size - singles;
    uint32_t part[4] = { 0 };
    for (uint32_t j = 1; j < 4; ++j) part[j] = part[j - 1] + rest / 4 + (rest % 4 >= j);
    for (uint32_t s = 0, at = rest; s < 256; ++s)
        if (weight[s] == 1) table[at++] = { 0, uint8_t(tableBits), uint8_t(s) };
    uint32_t dealt = 0;
    for (uint32_t s = 0; s < 256; ++s)
    {
        const uint32_t w = weight[s];
        if (w < 2) continue;
        uint32_t x = w;                                 // the symbol's states are w .. 2w - 1, in the order of the parts
        auto put = [&](uint32_t j) {
            const uint32_t bits = tableBits - uint32_t(std::bit_width(x) - 1);
            Need(part[j] < rest, "a state table");
            table[part[j]++] = { uint16_t((x << bits) & (size - 1)), uint8_t(bits), uint8_t(s) };
            ++x;
        };
        for (uint32_t j = 0; j < 4; ++j)
            for (uint32_t n = (w + ((dealt - j - 1) & 3)) >> 2; n; --n) put(j);
        dealt += w;
    }
    return table;
}

void Tans(Span s, uint8_t* out, size_t size)
{
    Need(s.Left() >= 8 && size >= 5, "too short");
    HighBits b(s, 1);
    Need(!b.Get(1), "an unknown state table");
    const uint32_t tableBits = b.Get(2) + 8;
    const std::vector<State> table = StateTable(b, tableBits);
    Need(b.BytesUsed() < s.Left(), "too short");
    s.at += b.BytesUsed();
    LowBits fore(s, 1), back(s, -1);
    uint32_t state[5];
    state[0] = fore.Get(tableBits);
    state[1] = back.Get(tableBits);
    state[2] = fore.Get(tableBits);
    state[3] = back.Get(tableBits);
    state[4] = fore.Get(tableBits);
    for (size_t i = 0; i < size - 5; ++i)
    {
        uint32_t& x = state[i % 5];
        const State e = table[x];
        out[i] = e.symbol;
        x = (i % 10 < 5 ? fore : back).Get(e.bits) + e.base;
        Need(x < table.size(), "a state");
    }
    Need(fore.BytesUsed() + back.BytesUsed() == s.Left(), "the stream does not end where it should");
    for (int k = 0; k < 5; ++k)
    {
        Need(state[k] < 256, "a last state");
        out[size - 5 + size_t(k)] = uint8_t(state[k]);
    }
}

// ---- the byte arrays ----

size_t Array(Span& s, uint8_t* out, size_t room);

// Runs of one byte between literals: commands from the end, literals from the start.
void Runs(Span s, uint8_t* out, size_t size)
{
    if (s.Left() == 1) { std::memset(out, *s.at, size); return; }
    Need(s.Left() > 1, "too short");
    Bytes own;
    if (*s.at == 0)
        ++s.at;
    else
    {
        own.resize(0x40000);
        const size_t n = Array(s, own.data(), own.size());
        own.resize(n);
        own.insert(own.end(), s.at, s.end);
        s = { own.data(), own.data() + own.size() };
    }
    uint8_t value = 0;
    size_t at = 0;
    while (s.at < s.end)
    {
        const uint32_t c = s.end[-1];
        size_t copy = 0, fill = 0;
        if (c == 0 || c >= 0x30) { --s.end; copy = ~c & 15; fill = c >> 4; }
        else if (c == 1) { --s.end; value = s.Byte(); continue; }
        else
        {
            Need(s.Left() >= 2, "too short");
            s.end -= 2;
            const uint32_t v = s.end[0] | c << 8;
            if (c >= 0x10) { copy = (v - 0x1000) & 63; fill = (v - 0x1000) >> 6; }
            else if (c >= 9) fill = size_t(v - 0x8FF) * 128;
            else copy = size_t(v - 0x1FF) * 64;
        }
        Need(copy <= s.Left() && copy <= size - at && fill <= size - at - copy, "a run");
        std::memcpy(out + at, s.at, copy);
        s.at += copy;
        at += copy;
        std::memset(out + at, value, fill);
        at += fill;
    }
    Need(at == size, "the runs");
}

// Several arrays behind each other.
void Pieces(Span s, uint8_t* out, size_t size)
{
    const uint32_t head = s.Byte(), n = head & 0x7F;
    Need(n >= 2, "an array in pieces");
    if (head & 0x80) throw std::runtime_error("Kraken arrays that share their entropy tables are not read yet");
    size_t at = 0;
    for (uint32_t i = 0; i < n; ++i) at += Array(s, out + at, size - at);
    Need(at == size && !s.Left(), "an array in pieces");
}

// Reads one array; returns its size and moves s behind it.
size_t Array(Span& s, uint8_t* out, size_t room)
{
    Need(s.Left() >= 2, "too short");
    const uint32_t kind = s.at[0] >> 4 & 7;
    const bool brief = s.at[0] >= 0x80;
    if (kind == 0)
    {
        const uint32_t n = brief ? s.Big(2) & 0xFFF : s.Big(3);
        Need(n <= room, "an array's size");
        const Span d = s.Cut(n);
        std::memcpy(out, d.at, n);
        return n;
    }
    size_t packed, size;
    if (brief)
    {
        const uint32_t v = s.Big(3);
        packed = v & 0x3FF;
        size = packed + (v >> 10 & 0x3FF) + 1;
    }
    else
    {
        const uint32_t top = s.Byte(), v = s.Big(4);
        packed = v & 0x3FFFF;
        size = ((v >> 18 | top << 14) & 0x3FFFF) + 1;
        Need(packed < size, "an array's size");
    }
    Need(size <= room, "an array's size");
    const Span d = s.Cut(packed);
    switch (kind)
    {
        case 1: Tans(d, out, size); break;
        case 2: Huffman(d, out, size, false); break;
        case 3: Runs(d, out, size); break;
        case 4: Huffman(d, out, size, true); break;
        case 5: Pieces(d, out, size); break;
        default: Bad("an unknown array");
    }
    return size;
}

Bytes Array(Span& s, size_t room)
{
    Bytes d(room);
    d.resize(Array(s, d.data(), room));
    return d;
}

// ---- matches ----

void Chunk(Span s, bool plain, const uint8_t* start, uint8_t* out, size_t size)
{
    uint8_t* const end = out + size;
    Need(s.Left() >= 13, "too short");
    if (out == start)
    {
        Need(size >= 8, "too short");
        std::memcpy(out, s.Cut(8).at, 8);
        out += 8;
    }
    Need(!(*s.at & 0x80), "an unknown chunk");
    const Bytes literals = Array(s, size), commands = Array(s, size);
    Need(s.Left() >= 3, "too short");
    uint32_t scale = 0;
    if (*s.at & 0x80) scale = s.Byte() - 127u;
    const Bytes packedOffsets = Array(s, commands.size());
    Bytes low;
    if (scale > 1) { low = Array(s, packedOffsets.size()); Need(low.size() == packedOffsets.size(), "the offsets"); }
    const Bytes packedLengths = Array(s, size / 4);

    HighBits fore(s, 1), back(s, -1);
    const uint32_t zeros = back.Zeros();
    Need(zeros <= 18, "the long lengths");
    back.Get(zeros);
    const uint32_t longs = back.Get(zeros + 1) - 1;
    std::vector<int32_t> offsets(packedOffsets.size());
    for (size_t i = 0; i < offsets.size(); ++i)
    {
        HighBits& b = i & 1 ? back : fore;
        const uint32_t c = packedOffsets[i];
        if (scale)
        {
            Need(c >> 3 <= 26, "an offset");
            const int64_t v = 8 - int64_t((8 + (c & 7)) << (c >> 3) | b.Get(c >> 3));
            offsets[i] = int32_t(v * (scale > 1 ? int64_t(scale) : 1) - (scale > 1 ? low[i] : 0));
        }
        else if (c < 0xF0)
        {
            const uint32_t n = (c >> 4) + 4;
            offsets[i] = -int32_t(((b.Get(n) | 1u << n) << 4) + (c & 15) - 248);
        }
        else
        {
            const uint32_t n = c - 0xF0 + 4;
            const uint32_t v = b.Get(n) | 1u << n;
            offsets[i] = -int32_t(8322816 + (v << 12) + b.Get(12));
        }
    }
    Need(longs <= packedLengths.size(), "the long lengths");
    std::vector<uint32_t> longLengths(longs);
    for (size_t i = 0; i < longs; ++i)
    {
        HighBits& b = i & 1 ? back : fore;
        const uint32_t z = b.Zeros();
        Need(z <= 12, "a long length");
        b.Get(z);
        longLengths[i] = b.Get(z + 7) - 64;
    }
    Need(fore.BytesUsed() + back.BytesUsed() == s.Left(), "the bits do not end where they should");
    std::vector<uint32_t> lengths(packedLengths.size());
    size_t nextLong = 0;
    for (size_t i = 0; i < lengths.size(); ++i)
    {
        lengths[i] = packedLengths[i] + 3u;
        if (packedLengths[i] == 255) { Need(nextLong < longs, "the long lengths"); lengths[i] += longLengths[nextLong++]; }
    }
    Need(nextLong == longs, "the long lengths");

    size_t literal = 0, length = 0, offset = 0;
    int32_t recent[3] = { -8, -8, -8 };
    auto literalsTo = [&](size_t n) {
        Need(n <= size_t(end - out) && n <= literals.size() - literal, "the literals");
        const uint8_t* from = literals.data() + literal;
        if (plain) std::memcpy(out, from, n);
        else for (size_t i = 0; i < n; ++i) out[i] = uint8_t(from[i] + out[ptrdiff_t(i) + recent[0]]);
        out += n;
        literal += n;
    };
    auto next = [&] { Need(length < lengths.size(), "the lengths"); return lengths[length++]; };
    for (const uint8_t c : commands)
    {
        literalsTo((c & 3) == 3 ? next() : c & 3u);
        const uint32_t which = c >> 6;
        int32_t back0;
        if (which == 3) { Need(offset < offsets.size(), "the offsets"); back0 = offsets[offset++]; }
        else back0 = recent[which];
        if (which >= 2) recent[2] = recent[1];
        if (which >= 1) recent[1] = recent[0];
        recent[0] = back0;
        const size_t n = (c >> 2 & 15) == 15 ? 14 + next() : (c >> 2 & 15) + 2u;
        Need(back0 < 0 && -int64_t(back0) <= out - start && n <= size_t(end - out), "a match");
        for (size_t i = 0; i < n; ++i) out[i] = out[ptrdiff_t(i) + back0];
        out += n;
    }
    Need(size_t(end - out) == literals.size() - literal, "the last literals");
    literalsTo(size_t(end - out));
    Need(length == lengths.size() && offset == offsets.size(), "lengths or offsets left over");
}

void Quantum(Span s, const uint8_t* start, uint8_t* out, size_t size)
{
    while (size)
    {
        const size_t n = std::min<size_t>(size, 0x20000);
        Need(s.Left() >= 4, "too short");
        if (!(*s.at & 0x80))
            Need(Array(s, out, n) == n, "a chunk's size");
        else
        {
            const uint32_t head = s.Big(3), packed = head & 0x7FFFF, mode = head >> 19 & 15;
            const Span d = s.Cut(packed);
            if (packed < n) { Need(mode <= 1, "an unknown chunk"); Chunk(d, mode == 1, start, out, n); }
            else { Need(packed == n && mode == 0, "a chunk's size"); std::memcpy(out, d.at, n); }
        }
        out += n;
        size -= n;
    }
    Need(!s.Left(), "bytes left over");
}

}

void UnpackKraken(const uint8_t* packed, size_t packedSize, uint8_t* out, size_t size)
{
    Span s{ packed, packed + packedSize };
    const uint8_t* const start = out;
    bool stored = false, sums = false;
    for (size_t at = 0; at < size;)
    {
        if (at % 0x40000 == 0)
        {
            const uint32_t a = s.Byte(), b = s.Byte();
            Need((a & 0x3F) == 0x0C, "no block header");
            if ((b & 0x7F) != 6) throw std::runtime_error("packed with another Oodle method than Kraken");
            stored = a & 0x40;
            sums = b & 0x80;
        }
        const size_t n = std::min<size_t>(size - at, 0x40000);
        if (stored) std::memcpy(out + at, s.Cut(n).at, n);
        else
        {
            const uint32_t v = s.Big(3), low = v & 0x3FFFF;
            if (low == 0x3FFFF)
            {
                Need(v >> 18 == 1, "an unknown quantum");
                std::memset(out + at, s.Byte(), n);
            }
            else
            {
                if (sums) s.Big(3);
                const Span d = s.Cut(size_t(low) + 1);
                if (d.Left() == n) std::memcpy(out + at, d.at, n);
                else Quantum(d, start, out + at, n);
            }
        }
        at += n;
    }
    Need(!s.Left(), "bytes left over");
}

}
