// Fighting Lounge: watching a cabinet's match on the courtyard's big screen. A fighter's game sends small video of
// its fight (lounge_video.h) straight to the lounge players who ask for it; a viewer's game asks the cabinet's
// first player, then its second. This header is the messages and the bookkeeping of both ends, with nothing of
// Windows or the game in it (port/tools/test_lounge_spectate.py); lounge_spectate.cpp runs it.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace lounge_spectate {

constexpr int Width = 640, Height = 360, FramesPerSecond = 30, MaxViewers = 4;
// The lounge's message numbers after PosesMsg (lounge.cpp): a build without them ignores all four.
constexpr uint8_t WatchMsg = 13, UnwatchMsg = 14, VideoMsg = 15, RefuseMsg = 16;
constexpr size_t VideoHeader = 12, MaxVideoBytes = 60000;      // one message: the loopback's datagrams hold 65507
constexpr int64_t AskMs = 1000, ViewerTimeoutMs = 4000, SilenceMs = 5000, KeyMs = 1000, WaitNextMs = 180000;
// Why a fighter sends nothing: it serves all it can or is switched off, or its match has not begun yet.
enum class Why : uint8_t { No = 1, NotYet = 2 };

// ---- messages: version, type, then the fields, little endian
struct Ask { uint8_t cabinet = 0; uint32_t match = 0; bool key = false; };
struct Refusal { uint8_t cabinet = 0; uint32_t match = 0; Why why = Why::No; };
struct Video { uint8_t cabinet = 0; uint32_t match = 0, seq = 0; bool key = false; const uint8_t* data = nullptr; size_t size = 0; };

namespace detail {
inline void Put32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }
inline uint32_t Get32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
inline std::vector<uint8_t> Small(uint8_t version, uint8_t type, uint8_t cabinet, uint32_t match, uint8_t last)
{
    std::vector<uint8_t> b(8);
    b[0] = version; b[1] = type; b[2] = cabinet; Put32(&b[3], match); b[7] = last;
    return b;
}
}
inline std::vector<uint8_t> WriteAsk(uint8_t version, const Ask& a) { return detail::Small(version, WatchMsg, a.cabinet, a.match, a.key); }
inline std::vector<uint8_t> WriteStop(uint8_t version, uint8_t cabinet, uint32_t match) { return detail::Small(version, UnwatchMsg, cabinet, match, 0); }
inline std::vector<uint8_t> WriteRefusal(uint8_t version, const Refusal& r) { return detail::Small(version, RefuseMsg, r.cabinet, r.match, uint8_t(r.why)); }
inline std::vector<uint8_t> WriteVideo(uint8_t version, const Video& v)
{
    std::vector<uint8_t> b(VideoHeader + v.size);
    b[0] = version; b[1] = VideoMsg; b[2] = v.cabinet;
    detail::Put32(&b[3], v.match); detail::Put32(&b[7], v.seq); b[11] = v.key;
    if (v.size) std::memcpy(&b[VideoHeader], v.data, v.size);
    return b;
}
// `data` is the whole message (version and type are the caller's to check). The video's bytes stay in it.
inline bool ReadAsk(const uint8_t* data, size_t size, Ask& a)
{
    if (size != 8) return false;
    a = { data[2], detail::Get32(data + 3), data[7] != 0 };
    return true;
}
inline bool ReadRefusal(const uint8_t* data, size_t size, Refusal& r)
{
    if (size != 8 || (data[7] != uint8_t(Why::No) && data[7] != uint8_t(Why::NotYet))) return false;
    r = { data[2], detail::Get32(data + 3), Why(data[7]) };
    return true;
}
inline bool ReadVideo(const uint8_t* data, size_t size, Video& v)
{
    if (size <= VideoHeader || size > VideoHeader + MaxVideoBytes) return false;
    v = { data[2], detail::Get32(data + 3), detail::Get32(data + 7), data[11] != 0, data + VideoHeader, size - VideoHeader };
    return true;
}

// ---- the fighter's end: who watches
class Viewers {
public:
    // A player asks (again: they do so every AskMs). False: no room for one more.
    bool Add(uint64_t peer, bool key, int64_t now)
    {
        for (Entry& e : list_)
            if (e.peer == peer) { e.heard = now; keyWanted_ |= key; return true; }
        if (list_.size() >= size_t(MaxViewers)) return false;
        list_.push_back({ peer, now });
        keyWanted_ = true;                                // a picture to start from
        return true;
    }
    void Remove(uint64_t peer) { std::erase_if(list_, [&](const Entry& e) { return e.peer == peer; }); }
    void Expire(int64_t now) { std::erase_if(list_, [&](const Entry& e) { return now - e.heard > ViewerTimeoutMs; }); }
    void Clear() { list_.clear(); keyWanted_ = false; }
    bool Empty() const { return list_.empty(); }
    std::vector<uint64_t> Peers() const { std::vector<uint64_t> out; for (const Entry& e : list_) out.push_back(e.peer); return out; }
    // A whole picture is due now. At most one a KeyMs: one viewer on a bad line must not use up the others' rate.
    bool TakeKey(int64_t now)
    {
        if (!keyWanted_ || (keyAt_ && now - keyAt_ < KeyMs)) return false;
        keyWanted_ = false; keyAt_ = now;
        return true;
    }
private:
    struct Entry { uint64_t peer; int64_t heard; };
    std::vector<Entry> list_;
    bool keyWanted_ = false;
    int64_t keyAt_ = 0;
};

// ---- the viewer's end
// The frames that can be decoded: whole pictures (key), and the one right after the last taken. After a lost frame
// nothing until the next whole picture: the decoder would show garbage.
class Gate {
public:
    bool Accept(uint32_t seq, bool key)
    {
        const int32_t ahead = int32_t(seq - last_);
        if (any_ && ahead <= 0) return false;             // late or twice
        if (!key && (!synced_ || ahead != 1)) { synced_ = false; return false; }
        any_ = synced_ = true; last_ = seq;
        return true;
    }
    bool Synced() const { return synced_; }
    void Lost() { synced_ = false; }                      // the decoder failed on a frame
    void Reset() { *this = Gate{}; }
private:
    bool any_ = false, synced_ = false;
    uint32_t last_ = 0;
};

struct Table { bool playing = false; uint32_t match = 0; uint64_t seat[2] = {}; };   // the watched cabinet, as the lounge has it
// Off: not watching. Asking: no answer yet. Starting: the fighters are still picking. Live: a picture is coming.
// Between: the cabinet's next match is waited for. NoVideo: neither fighter's game sends any.
enum class Phase { Off, Asking, Starting, Live, Between, NoVideo };

class Watcher {
public:
    struct Send { uint64_t ask = 0, leave = 0; uint32_t match = 0, leaveMatch = 0; uint8_t cabinet = 0, leaveCabinet = 0; bool key = false; };
    void Start(int cabinet, int64_t now) { Stop(); cabinet_ = cabinet; phase_ = Phase::Between; since_ = now; }
    void Stop()
    {
        Send bye = bye_;                                  // the next Step tells the player asked so far
        Leave(bye);
        *this = Watcher{};
        bye_ = bye;
    }
    int Cabinet() const { return cabinet_; }
    Phase State() const { return phase_; }

    // Called often. What to send now: an ask to one player, a goodbye to another.
    Send Step(const Table& t, int64_t now)
    {
        Send send = bye_;
        bye_ = {};
        send.cabinet = uint8_t(cabinet_);
        if (phase_ == Phase::Off) return send;
        if (!t.playing || !t.seat[0] || !t.seat[1])
        {
            if (phase_ != Phase::Between) { Leave(send); phase_ = Phase::Between; since_ = now; gate_.Reset(); }
            else if (now - since_ > WaitNextMs) Stop();
            return send;
        }
        if (phase_ == Phase::Between || t.match != match_)
        {
            Leave(send);
            match_ = t.match; seat_ = 0; tried_ = 0; askAt_ = 0; phase_ = Phase::Asking; heard_ = now; gate_.Reset();
        }
        if (phase_ == Phase::NoVideo) return send;
        if (now - heard_ > SilenceMs || refused_)
        {
            refused_ = false;
            Leave(send);
            gate_.Reset();
            if (++tried_ >= 2) { phase_ = Phase::NoVideo; return send; }
            seat_ ^= 1; askAt_ = 0; phase_ = Phase::Asking; heard_ = now;
        }
        peer_ = t.seat[seat_];
        const bool lost = phase_ == Phase::Live && !gate_.Synced();
        if (!askAt_ || now - askAt_ >= AskMs || (lost && !lostAsked_))
        {
            askAt_ = now; lostAsked_ = lost;
            send.ask = peer_; send.match = match_; send.key = !gate_.Synced();
        }
        return send;
    }
    void Refused(uint64_t from, const Refusal& r, int64_t now)
    {
        if (!Mine(from, r.cabinet, r.match)) return;
        if (r.why == Why::NotYet) { heard_ = now; if (phase_ == Phase::Asking) phase_ = Phase::Starting; }
        else refused_ = true;
    }
    // True: the frame goes to the decoder.
    bool Got(uint64_t from, const Video& v, int64_t now)
    {
        if (!Mine(from, v.cabinet, v.match)) return false;
        heard_ = now;
        if (!gate_.Accept(v.seq, v.key)) return false;
        phase_ = Phase::Live; tried_ = 0; lostAsked_ = false;
        return true;
    }
    void DecodeFailed() { gate_.Lost(); }
private:
    bool Mine(uint64_t from, uint8_t cabinet, uint32_t match) const
    {
        return (phase_ == Phase::Asking || phase_ == Phase::Starting || phase_ == Phase::Live) && from && from == peer_ &&
               int(cabinet) == cabinet_ && match == match_;
    }
    void Leave(Send& send) { if (peer_) { send.leave = peer_; send.leaveMatch = match_; send.leaveCabinet = uint8_t(cabinet_); } peer_ = 0; }
    int cabinet_ = -1, seat_ = 0, tried_ = 0;
    uint32_t match_ = 0;
    uint64_t peer_ = 0;
    Phase phase_ = Phase::Off;
    int64_t since_ = 0, askAt_ = 0, heard_ = 0;
    bool refused_ = false, lostAsked_ = false;
    Gate gate_;
    Send bye_;
};

// ---- the running lounge (lounge_spectate.cpp)
namespace state { inline std::atomic<bool> sending{true}; }   // [Game] LoungeSpectate: this PC sends its matches to viewers

// The game's main thread, every frame. This game's own cabinet match (cabinet -1: none; started: the fight's session
// runs) and who is in the lounge: only they are served.
void SetFight(int cabinet, uint32_t match, bool started, std::vector<uint64_t> members);
void Watch(int cabinet);
void StopWatching();
int Watching();                                           // the cabinet, -1 none
Phase Status();
void Tick(const Table& table, uint8_t version);
// The transport thread: true when the message is one of the four above, whatever came of it.
bool Handle(uint64_t from, const uint8_t* data, size_t size);

// The presenter's thread. CaptureDue: somebody watches and the next frame is due. Captured: one picture, BGRA rows.
bool CaptureDue();
void Captured(const uint8_t* rows, size_t pitch, double presenterMs);
// The watched match's newest picture, copied when it is another than `serial`. False: nothing to show.
bool Picture(std::vector<uint32_t>& bgra, uint64_t& serial);

} // namespace lounge_spectate
