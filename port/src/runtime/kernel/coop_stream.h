// The friend's video and sound on the wire (coop_play.h), with nothing of Windows or the game in it
// (port/tools/test_coop_stream.py). A frame goes out in small parts; after every ten come two made of them, so any two
// lost parts of the twelve cost nothing. Sound is IMA ADPCM, 4 bits a sample, and every packet stands on its own.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

namespace coop_stream {

constexpr size_t PartBytes = 1100, MaxFrameBytes = 1u << 20;
constexpr uint32_t Group = 10, Extra = 2;                 // data parts to so many recovery parts
constexpr int64_t WaitMs = 50;                            // a newer frame came this long ago: the missing one is lost. Time, not
                                                          // a count: after a big frame many small ones come at once

#pragma pack(push, 1)
struct PartHead { uint32_t frame, size, padSeq; uint16_t part; uint8_t key; };   // part: the data parts, then the recovery parts
#pragma pack(pop)

inline uint32_t DataParts(size_t size) { return uint32_t((size + PartBytes - 1) / PartBytes); }
inline uint32_t RecoveryParts(size_t size) { return (DataParts(size) + Group - 1) / Group * Extra; }
inline size_t RecoveryBytes(size_t size) { return (std::min)(size, PartBytes); }     // of one
inline size_t WireBytes(size_t size) { return size + RecoveryParts(size) * RecoveryBytes(size); }

// The two are the sums P = d0 + d1 + ... and Q = d0 + 2 d1 + 4 d2 + ... in GF(256), as RAID 6 has them.
namespace gf {
inline uint8_t Twice(uint8_t a) { return uint8_t(a << 1 ^ (a & 0x80 ? 0x1D : 0)); }
inline uint8_t Times(uint8_t a, uint8_t b) { uint8_t r = 0; for (; b; b >>= 1, a = Twice(a)) if (b & 1) r ^= a; return r; }
inline uint8_t Power(uint32_t n) { uint8_t r = 1; while (n--) r = Twice(r); return r; }
inline uint8_t Inverse(uint8_t a) { uint8_t r = 1; for (int i = 0; i < 254; ++i) r = Times(r, a); return r; }
}

// Calls send(head, bytes, size) for every part.
template <class Send> void Split(uint32_t frame, bool key, uint32_t padSeq, const uint8_t* data, size_t size, Send send)
{
    if (!size || size > MaxFrameBytes) return;
    const uint32_t parts = DataParts(size);
    PartHead h{ frame, uint32_t(size), padSeq, 0, uint8_t(key) };
    for (uint32_t first = 0; first < parts; first += Group)
    {
        uint8_t p[PartBytes] = {}, q[PartBytes] = {};
        const uint32_t last = (std::min)(first + Group, parts);
        for (uint32_t i = first; i < last; ++i)
        {
            const size_t at = size_t(i) * PartBytes, n = (std::min)(PartBytes, size - at);
            h.part = uint16_t(i);
            send(h, data + at, n);
        }
        for (uint32_t i = last; i-- > first;)
        {
            const size_t at = size_t(i) * PartBytes, n = (std::min)(PartBytes, size - at);
            for (size_t b = 0; b < PartBytes; ++b) q[b] = gf::Twice(q[b]);
            for (size_t b = 0; b < n; ++b) { p[b] ^= data[at + b]; q[b] ^= data[at + b]; }
        }
        h.part = uint16_t(parts + first / Group * Extra);
        send(h, p, RecoveryBytes(size));
        ++h.part;
        send(h, q, RecoveryBytes(size));
    }
}

struct Frame { uint32_t number = 0, padSeq = 0; bool key = false; std::vector<uint8_t> data; };

// Parts in, whole frames out, in order. After a loss nothing until the next whole picture (key): the decoder would show
// garbage.
class Assembler {
public:
    // False: the part is not one of ours. Whole frames are added to `out`.
    bool Add(const PartHead& h, const uint8_t* data, size_t size, int64_t now, std::vector<Frame>& out)
    {
        if (!h.size || h.size > MaxFrameBytes) return false;
        const uint32_t parts = DataParts(h.size), recovery = RecoveryParts(h.size);
        if (h.part >= parts + recovery) return false;
        if (size != (h.part + 1u == parts ? h.size - size_t(h.part) * PartBytes : h.part >= parts ? RecoveryBytes(h.size) : PartBytes)) return false;
        if (int32_t(h.frame - newest_) > 0) newest_ = h.frame;
        if (any_ && int32_t(h.frame - last_) <= 0) return true;                      // late
        if (any_ && int32_t(h.frame - last_) > 600) { frames_.clear(); synced_ = false; }
        Building& b = frames_[h.frame];
        if (b.got.empty())
        {
            b.head = h;
            b.data.resize(size_t(parts + recovery) * PartBytes);
            b.got.resize(parts + recovery);
        }
        if (b.head.size != h.size || b.got[h.part]) return true;
        std::memcpy(&b.data[size_t(h.part) * PartBytes], data, size);
        b.got[h.part] = true;
        Recover(b, h.part < parts ? h.part / Group : (h.part - parts) / Extra, parts);
        Deliver(h.frame, now, out);
        return true;
    }
    bool Synced() const { return synced_; }
    uint32_t Newest() const { return newest_; }           // of any frame a part has come of
    void Lost() { synced_ = false; }                      // the decoder failed
    void Reset() { *this = Assembler{}; }
private:
    struct Building { PartHead head{}; std::vector<uint8_t> data; std::vector<bool> got; uint32_t whole = 0; };
    static void Recover(Building& b, uint32_t group, uint32_t parts)
    {
        const uint32_t first = group * Group, last = (std::min)(first + Group, parts), extra = parts + group * Extra;
        uint32_t missing = 0, which[Extra] = {};
        for (uint32_t i = first; i < last; ++i) if (!b.got[i]) { if (missing == Extra) return; which[missing++] = i; }
        const bool haveP = b.got[extra], haveQ = b.got[extra + 1];
        if (!missing || missing > uint32_t(haveP) + haveQ) return;
        auto part = [&](uint32_t i) { return &b.data[size_t(i) * PartBytes]; };
        uint8_t p[PartBytes] = {}, q[PartBytes] = {};                                // the sums less the parts that came
        for (uint32_t i = last; i-- > first;)
        {
            for (size_t k = 0; k < PartBytes; ++k) q[k] = gf::Twice(q[k]);
            if (b.got[i]) for (size_t k = 0; k < PartBytes; ++k) { p[k] ^= part(i)[k]; q[k] ^= part(i)[k]; }
        }
        for (size_t k = 0; k < PartBytes; ++k) { p[k] ^= part(extra)[k]; q[k] ^= part(extra + 1)[k]; }
        uint8_t* one = part(which[0]);
        if (missing == 1 && haveP) std::memcpy(one, p, PartBytes);
        else
        {
            const uint8_t a = gf::Power(which[0] - first), c = missing == 2 ? gf::Power(which[1] - first) : 0;
            uint8_t over[256];                                                       // times 1 / a, or 1 / (a + c)
            const uint8_t inverse = gf::Inverse(uint8_t(a ^ c));
            for (int v = 0; v < 256; ++v) over[v] = gf::Times(uint8_t(v), inverse);
            if (missing == 1) for (size_t k = 0; k < PartBytes; ++k) one[k] = over[q[k]];
            else
            {
                uint8_t* two = part(which[1]);
                for (size_t k = 0; k < PartBytes; ++k) { two[k] = over[q[k] ^ gf::Times(p[k], a)]; one[k] = uint8_t(p[k] ^ two[k]); }
            }
        }
        for (uint32_t i = 0; i < missing; ++i) b.got[which[i]] = true;
    }
    static bool Whole(const Building& b)
    {
        for (uint32_t i = 0; i < DataParts(b.head.size); ++i) if (!b.got[i]) return false;
        return true;
    }
    void Give(std::map<uint32_t, Building>::iterator it, std::vector<Frame>& out)
    {
        Frame f{ it->first, it->second.head.padSeq, it->second.head.key != 0, std::move(it->second.data) };
        f.data.resize(it->second.head.size);
        any_ = synced_ = true;
        waits_ = false;
        last_ = f.number;
        out.push_back(std::move(f));
        for (auto old = frames_.begin(); old != frames_.end();)
            old = int32_t(old->first - last_) <= 0 ? frames_.erase(old) : std::next(old);
    }
    void Deliver(uint32_t newest, int64_t now, std::vector<Frame>& out)
    {
        for (bool more = true; more;)
        {
            more = false;
            const auto next = frames_.find(last_ + 1);
            if (synced_ && next != frames_.end() && Whole(next->second)) { Give(next, out); more = true; continue; }
            if (synced_ && int32_t(newest - last_) > 1)
            {
                if (!waits_) { waits_ = true; waitsAt_ = now; }
                if (now - waitsAt_ > WaitMs || int32_t(newest - last_) > 30) synced_ = false;
            }
            if (synced_) break;
            for (auto it = frames_.begin(); it != frames_.end(); ++it)
                if (it->second.head.key && Whole(it->second)) { Give(it, out); more = true; break; }
        }
        while (frames_.size() > 32) frames_.erase(frames_.begin());
    }
    std::map<uint32_t, Building> frames_;
    bool any_ = false, synced_ = false, waits_ = false;
    int64_t waitsAt_ = 0;
    uint32_t last_ = 0, newest_ = 0;
};

// ---- the host's end: how much may be on the way to the friend. Their controller packets tell the newest frame seen; the
// time it took, over the least that has been lately, is what waited in the line. The window of bytes on the way shrinks
// when that grows and widens when it was the limit and nothing waited, so any line speed finds its own rate.
class Line {
public:
    static constexpr int64_t WaitMs = 20, ProbeMs = 250;
    static constexpr double Least = 20000, Most = 400000;
    void Sent(uint32_t frame, size_t bytes, int64_t now)
    {
        total_ += double(bytes);
        sent_[frame & 255] = { frame, now, total_ };
        last_ = frame;
        lastAt_ = now;
    }
    void Seen(uint32_t frame, int64_t now)
    {
        const Out& o = sent_[frame & 255];
        if (!frame || o.frame != frame || int32_t(frame - seen_) <= 0) return;
        const double came = o.total - came_;
        seen_ = frame;
        came_ = o.total;
        const int64_t took = now - o.at;
        if (least_ >= 0 && now - leastAt_ > 1000) { least_ += 1; leastAt_ = now; }                // a line may become longer for good
        if (least_ < 0 || took < least_) { least_ = took; leastAt_ = now; }
        // One late packet is no queue (Wi-Fi, relays): what waits is what the quickest of the last 140 ms still had to.
        took_[at_++ % Few] = { now, took };
        int64_t quick = took;
        for (uint32_t i = 0; i < Few && i < at_; ++i)
            if (now - took_[i].at <= 140) quick = (std::min)(quick, took_[i].took);
        if (quick - least_ > WaitMs)
        {
            if (now - cutAt_ > took + 60) { window_ = (std::max)(Least, window_ * 0.8); cutAt_ = now; }   // once for what is on the way
        }
        else if (limited_) { window_ = (std::min)(Most, window_ + came * 0.5); limited_ = false; }
    }
    // Room for one more picture? When not, it is better not made at all: nothing breaks, and the delay does not grow.
    bool Room(int64_t now)
    {
        if (total_ - came_ < window_ || now - lastAt_ > ProbeMs) return true;      // or the last ones were all lost: try again
        limited_ = true;
        return false;
    }
    void Reset() { *this = Line{}; }
private:
    struct Out { uint32_t frame = 0; int64_t at = 0; double total = 0; };
    Out sent_[256];
    static constexpr uint32_t Few = 16;
    struct Took { int64_t at = 0, took = 0; };
    Took took_[Few];
    uint32_t last_ = 0, seen_ = 0, at_ = 0;
    int64_t lastAt_ = 0, least_ = -1, leastAt_ = 0, cutAt_ = 0;
    double total_ = 0, came_ = 0, window_ = 60000;
    bool limited_ = false;
};

// ---- sound: 512 stereo samples a packet
constexpr int SoundSamples = 512;
#pragma pack(push, 1)
struct Sound { uint32_t seq; struct { int16_t start; uint8_t index; } side[2]; uint8_t bits[SoundSamples]; };
#pragma pack(pop)

namespace detail {
inline const int16_t* Steps()
{
    static const int16_t s[89] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107,
        118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411,
        1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487,
        12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
    return s;
}
struct Coder {
    int value = 0, index = 0;
    void Take(int code)
    {
        static const int move[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
        const int step = Steps()[index];
        int d = step >> 3;
        if (code & 4) d += step;
        if (code & 2) d += step >> 1;
        if (code & 1) d += step >> 2;
        value = std::clamp(value + (code & 8 ? -d : d), -32768, 32767);
        index = std::clamp(index + move[code & 7], 0, 88);
    }
    int Make(int sample)
    {
        int d = sample - value, code = 0, step = Steps()[index];
        if (d < 0) { code = 8; d = -d; }
        for (int bit = 4; bit; bit >>= 1, step >>= 1) if (d >= step) { code |= bit; d -= step; }
        Take(code);
        return code;
    }
};
}
class SoundOut {
public:
    void Encode(uint32_t seq, const int16_t* stereo, Sound& s)
    {
        s.seq = seq;
        for (int c = 0; c < 2; ++c) { s.side[c].start = int16_t(side_[c].value); s.side[c].index = uint8_t(side_[c].index); }
        for (int i = 0; i < SoundSamples; ++i)
        {
            const int left = side_[0].Make(stereo[i * 2]);
            s.bits[i] = uint8_t(left | side_[1].Make(stereo[i * 2 + 1]) << 4);
        }
    }
private:
    detail::Coder side_[2];
};
inline bool DecodeSound(const Sound& s, int16_t* stereo)
{
    detail::Coder side[2];
    for (int c = 0; c < 2; ++c)
    {
        if (s.side[c].index > 88) return false;
        side[c].value = s.side[c].start;
        side[c].index = s.side[c].index;
    }
    for (int i = 0; i < SoundSamples; ++i)
        for (int c = 0; c < 2; ++c) { side[c].Take(s.bits[i] >> (4 * c) & 15); stereo[i * 2 + c] = int16_t(side[c].value); }
    return true;
}

// The friend's end: puts the packets in order again and decides how many wait in the player. A missing one is waited for
// until half of what should wait is played. A line that delivers late gets a longer queue, a calm one a shorter one again.
class SoundIn {
public:
    static constexpr size_t Least = 4, Most = 12;   // packets of 10.7 ms
    uint32_t heard = 0, missing = 0, late = 0, dry = 0;
    bool Playing() const { return playing_; }
    size_t Target() const { return target_; }
    // `waiting`: packets the player still has. emit(const int16_t* stereo) is given what comes next. `before`: the packet
    // before x once more, in case it was lost.
    template <class Emit> void Add(const Sound& x, const Sound* before, size_t waiting, Emit&& emit)
    {
        ++heard;
        if (playing_ && !waiting) { playing_ = false; ++dry; Longer(); }
        if (++calm_ > 3000 && target_ > Least) { --target_; calm_ = 0; }             // half a minute
        bool filler = false;
        if (!any_) { any_ = true; next_ = x.seq; }
        if (int32_t(x.seq - next_) < 0) { if (holes_[x.seq % 64] == x.seq) { ++late; filler = Longer(); } }   // its place has been played
        else if (x.seq - next_ > 64) { held_.clear(); next_ = x.seq; held_[x.seq] = x; }
        else held_[x.seq] = x;
        if (before && before->seq == x.seq - 1 && int32_t(before->seq - next_) >= 0) held_.emplace(before->seq, *before);
        while (!held_.empty())
        {
            const auto first = held_.begin();
            if (first->first != next_)
            {
                if (playing_ ? waiting > target_ / 2 : waiting + held_.size() < target_) break;
                holes_[next_ % 64] = next_;
                ++missing; ++next_; ++waiting;
                Fill(emit);
                continue;
            }
            const bool good = DecodeSound(first->second, last_);
            held_.erase(first);
            ++next_;
            if (waiting > target_ + 4) continue;                                     // far behind: keep it with the picture
            if (good) { emit(static_cast<const int16_t*>(last_)); gain_ = 256; } else Fill(emit);
            ++waiting;
        }
        if (filler && playing_) { Fill(emit); ++waiting; }
        if (!playing_ && waiting >= target_) playing_ = true;
    }
    void Reset() { *this = SoundIn{}; }
private:
    bool Longer() { calm_ = 0; if (target_ >= Most) return false; ++target_; return true; }
    // In place of a packet that is not there: the last one backwards, dying away. No click where it begins.
    template <class Emit> void Fill(Emit&& emit)
    {
        int16_t out[SoundSamples * 2];
        for (int i = 0; i < SoundSamples; ++i)
            for (int c = 0; c < 2; ++c)
                out[i * 2 + c] = int16_t(int(last_[(SoundSamples - 1 - i) * 2 + c]) * gain_ / 256 * (SoundSamples - i) / SoundSamples);
        gain_ = 0;
        emit(static_cast<const int16_t*>(out));
    }
    std::map<uint32_t, Sound> held_;
    uint32_t holes_[64] = {};                             // by seq: a filler was played for it
    uint32_t next_ = 0, calm_ = 0;
    size_t target_ = Least;
    int gain_ = 0;
    int16_t last_[SoundSamples * 2] = {};
    bool any_ = false, playing_ = false;
};

// ---- scene cuts. The encoder makes 300 to 600 KB of the first picture of a new scene, half a second of a usual line, and
// it takes no other limit while it runs. So the first pictures of a scene go to it softened, less with each: 0.15 s nobody
// sees, for a fifth of the bytes.
class Cuts {
public:
    // By how much this picture is to be softened (0: not at all). `whole`: it is sent whole, which costs the same.
    int Next(const uint32_t* bgra, int width, int height, bool whole)
    {
        static const int plan[] = { 8, 6, 5, 4, 3, 3, 2, 2, 2, 0 };
        int now[Rows * Columns], sum = 0;
        for (int r = 0; r < Rows; ++r)
            for (int c = 0; c < Columns; ++c)
            {
                int all = 0;                              // 64 points of the field: moving fighters change it little
                for (int y = 0; y < 8; ++y)
                    for (int x = 0; x < 8; ++x)
                    {
                        const uint32_t p = bgra[size_t((r * 8 + y) * height / (Rows * 8)) * width + size_t((c * 8 + x) * width / (Columns * 8))];
                        all += int((p & 255) + 2 * (p >> 8 & 255) + (p >> 16 & 255));
                    }
                now[r * Columns + c] = all / 256;
            }
        for (int i = 0; i < Rows * Columns; ++i) { sum += now[i] > was_[i] ? now[i] - was_[i] : was_[i] - now[i]; was_[i] = now[i]; }
        ++since_;
        sum /= Rows * Columns;
        // A round begins with three cuts in a row; a fade changes everything a little.
        if (whole || sum > 30 || (sum > 14 && since_ > 20)) { since_ = 0; ++found; }
        else if (sum > 9 && since_ > 20) { since_ = 4; ++found; }
        return since_ < 10 ? plan[since_] : 0;
    }
    uint32_t found = 0;
private:
    static constexpr int Rows = 9, Columns = 16;
    int was_[Rows * Columns] = {}, since_ = 1000;
};
// Averages of n x n points, and smooth between them.
inline void Soften(uint32_t* bgra, int width, int height, int n)
{
    const int w = (width + n - 1) / n, h = (height + n - 1) / n;
    std::vector<int> a(size_t(w) * h * 3), left(width), part(width);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            int c[3] = {}, count = 0;
            for (int v = y * n; v < (std::min)(height, y * n + n); ++v)
                for (int u = x * n; u < (std::min)(width, x * n + n); ++u, ++count)
                {
                    const uint32_t p = bgra[size_t(v) * width + u];
                    c[0] += p & 255; c[1] += p >> 8 & 255; c[2] += p >> 16 & 255;
                }
            for (int k = 0; k < 3; ++k) a[(size_t(y) * w + x) * 3 + k] = c[k] / count;
        }
    auto place = [n](int at, int cells) { return std::clamp((at * 2 + 1) * 128 / n - 128, 0, (cells - 1) * 256); };
    for (int x = 0; x < width; ++x) { const int p = place(x, w); left[x] = p >> 8; part[x] = p & 255; }
    for (int y = 0; y < height; ++y)
    {
        const int p = place(y, h), fy = p & 255;
        const int* top = &a[size_t(p >> 8) * w * 3];
        const int* low = &a[size_t((std::min)((p >> 8) + 1, h - 1)) * w * 3];
        for (int x = 0; x < width; ++x)
        {
            const int i = left[x] * 3, j = (std::min)(left[x] + 1, w - 1) * 3, fx = part[x];
            uint32_t o = 0xFF000000u;
            for (int k = 0; k < 3; ++k)
                o |= uint32_t(((top[i + k] * (256 - fx) + top[j + k] * fx) * (256 - fy) + (low[i + k] * (256 - fx) + low[j + k] * fx) * fy) >> 16) << (8 * k);
            bgra[size_t(y) * width + x] = o;
        }
    }
}

// ---- the music the port plays itself (TEKKEN TUNES), kept for the game's next sound: any rate in, 48000 out
class Music {
public:
    void Add(const float* stereo, size_t frames, uint32_t rate)
    {
        if (rate != rate_) { Clear(); rate_ = rate; }
        in_.insert(in_.end(), stereo, stereo + frames * 2);
        if (const size_t most = size_t(rate) * 2; in_.size() / 2 > most) { in_.erase(in_.begin(), in_.end() - ptrdiff_t(most)); at_ = 0; }
    }
    void Mix(float* stereo, size_t frames, float volume)
    {
        if (!rate_) return;
        const double step = double(rate_) / 48000;
        size_t i = 0;
        for (; i < frames; ++i, at_ += step)
        {
            const size_t k = size_t(at_);
            if ((k + 4) * 2 > in_.size()) break;
            const float x = float(at_ - double(k));
            for (int c = 0; c < 2; ++c)                   // a curve through four points
            {
                const float a = in_[k * 2 + c], b = in_[k * 2 + 2 + c], d = in_[k * 2 + 4 + c], e = in_[k * 2 + 6 + c];
                stereo[i * 2 + c] += volume * (b + 0.5f * x * (d - a + x * (2 * a - 5 * b + 4 * d - e + x * (3 * (b - d) + e - a))));
            }
        }
        const size_t done = (std::min)(size_t(at_), in_.size() / 2);
        in_.erase(in_.begin(), in_.begin() + ptrdiff_t(done * 2));
        at_ -= double(done);
    }
    void Clear() { in_.clear(); at_ = 0; }
private:
    std::vector<float> in_;
    uint32_t rate_ = 0;
    double at_ = 0;
};

} // namespace coop_stream
