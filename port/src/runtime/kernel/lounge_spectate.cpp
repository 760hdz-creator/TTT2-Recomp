// See lounge_spectate.h: the two ends of a watched match, each with a worker thread of its own. Neither the game's
// main thread, nor the presenter, nor the transport ever waits for a worker: a frame that finds it busy is dropped.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "lounge_spectate.h"
#include "lounge_video.h"
#include "xlive.h"
#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#endif
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace lounge_spectate {
#ifdef _WIN32
namespace {
int64_t NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
std::atomic<uint8_t> g_version{ 0 };                      // the lounge protocol's (Tick)

// ---- the fighter's end
struct Sender {
    std::mutex m;
    std::condition_variable wake;
    int cabinet = -1;
    uint32_t match = 0;
    bool started = false, failed = false, running = false, full = false;
    std::vector<uint64_t> members;
    Viewers viewers;
    std::vector<uint32_t> picture;                        // the next frame, when `full`
    int64_t pictureMs = 0;
    // since somebody began to watch, for the log
    uint64_t frames = 0, bytes = 0, captures = 0;
    double presenterMs = 0, presenterMax = 0, encodeMs = 0;
} s;
std::atomic<bool> g_capture{ false };                     // the presenter's quick look
int64_t g_nextCapture = 0;                                // presenter thread only, microseconds

void EndSendingLocked(const char* why)
{
    if (!g_capture.exchange(false)) return;
    std::fprintf(stderr, "[lounge] video: stopped (%s): %llu frames, %.0f kB, presenter %.3f ms a frame (most %.2f), encoder %.2f ms\n", why,
                 (unsigned long long)s.frames, double(s.bytes) / 1000, s.captures ? s.presenterMs / double(s.captures) : 0.0, s.presenterMax,
                 s.frames ? s.encodeMs / double(s.frames) : 0.0);
    s.frames = s.bytes = s.captures = 0;
    s.presenterMs = s.presenterMax = s.encodeMs = 0;
    s.full = false;
}
void SendLoop()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    lounge_video::Encoder encoder;
    bool open = false;
    uint32_t seq = 0;                                     // never starts over: a viewer tells old from new by it
    std::vector<uint32_t> picture;
    std::vector<uint8_t> bits;
    for (;;)
    {
        std::vector<uint64_t> to;
        Video v;
        int64_t at = 0;
        bool key = false;
        {
            std::unique_lock l(s.m);
            s.wake.wait(l, [] { return s.full; });
            s.full = false;
            picture.swap(s.picture);
            at = s.pictureMs;
            const int64_t now = NowMs();
            s.viewers.Expire(now);
            if (s.viewers.Empty()) { EndSendingLocked("nobody watches"); continue; }
            to = s.viewers.Peers();
            key = s.viewers.TakeKey(now);
            v.cabinet = uint8_t(s.cabinet); v.match = s.match;
        }
        const auto t0 = std::chrono::steady_clock::now();
        std::string error;
        bool ok = open || (open = encoder.Open(error));
        if (ok && !encoder.Encode(picture.data(), at, key, bits, v.key)) { ok = open = false; error = "a frame failed"; }
        if (!ok)
        {
            std::fprintf(stderr, "[lounge] video: no encoder: %s\n", error.c_str());
            std::lock_guard l(s.m);
            s.failed = true;                              // viewers are told no from now on
            s.viewers.Clear();
            EndSendingLocked("no encoder");
            continue;
        }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ++seq;                                            // also for a frame that is not sent: the viewers see the hole
        if (!bits.empty() && bits.size() <= MaxVideoBytes)
        {
            v.seq = seq; v.data = bits.data(); v.size = bits.size();
            const std::vector<uint8_t> message = WriteVideo(g_version, v);
            for (const uint64_t peer : to) XSocketSendLoungeVideo(peer, message.data(), message.size());
        }
        std::lock_guard l(s.m);
        ++s.frames; s.bytes += bits.size() * to.size(); s.encodeMs += ms;
    }
}

// ---- the viewer's end
struct Bits { std::vector<uint8_t> data; uint32_t run = 0; };
struct Receiver {
    std::mutex m;
    std::condition_variable wake;
    Watcher watcher;
    std::deque<Bits> queue;
    uint32_t run = 0;                                     // one watched match; a picture of another is not shown
    uint32_t match = 0;
    bool running = false;
    std::vector<uint32_t> picture;
    uint64_t serial = 0;
    Phase logged = Phase::Off;
} r;

void NewRunLocked() { ++r.run; r.queue.clear(); r.picture.clear(); ++r.serial; }
void ReceiveLoop()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    lounge_video::Decoder decoder;
    uint32_t run = 0;
    bool open = false, told = false;
    std::vector<uint32_t> picture;
    for (;;)
    {
        Bits bits;
        {
            std::unique_lock l(r.m);
            r.wake.wait(l, [] { return !r.queue.empty(); });
            bits = std::move(r.queue.front());
            r.queue.pop_front();
        }
        std::string error;
        if (!open || bits.run != run) { open = decoder.Open(error); run = bits.run; }
        if (!open && !told) { told = true; std::fprintf(stderr, "[lounge] video: no decoder: %s\n", error.c_str()); }
        const bool ok = open && decoder.Decode(bits.data.data(), bits.data.size(), picture);
        std::lock_guard l(r.m);
        if (bits.run != r.run) continue;
        if (ok) { r.picture.swap(picture); ++r.serial; }
        else { open = false; r.queue.clear(); r.watcher.DecodeFailed(); }       // from the next whole picture on
    }
}
} // namespace

void SetFight(int cabinet, uint32_t match, bool started, std::vector<uint64_t> members)
{
    std::lock_guard l(s.m);
    if (cabinet != s.cabinet || match != s.match || !started)
    {
        s.viewers.Clear();
        EndSendingLocked("the match is over");
    }
    s.cabinet = cabinet; s.match = match; s.started = started;
    s.members = std::move(members);
}
bool Handle(uint64_t from, const uint8_t* data, size_t size)
{
    if (size < 2 || data[1] < WatchMsg || data[1] > RefuseMsg) return false;
    const int64_t now = NowMs();
    if (data[1] == VideoMsg || data[1] == RefuseMsg)
    {
        std::lock_guard l(r.m);
        Video v;
        Refusal no;
        if (data[1] == RefuseMsg) { if (ReadRefusal(data, size, no)) r.watcher.Refused(from, no, now); }
        else if (ReadVideo(data, size, v) && r.watcher.Got(from, v, now))
        {
            if (r.queue.size() >= 10) { r.queue.clear(); r.watcher.DecodeFailed(); return true; }   // this PC cannot keep up
            r.queue.push_back({ { v.data, v.data + v.size }, r.run });
            if (!r.running) { r.running = true; std::thread(ReceiveLoop).detach(); }
            r.wake.notify_one();
        }
        return true;
    }
    Ask ask;
    if (!ReadAsk(data, size, ask)) return true;
    Refusal no{ ask.cabinet, ask.match, Why::No };
    bool refuse = false;
    {
        std::lock_guard l(s.m);
        if (int(ask.cabinet) != s.cabinet || ask.match != s.match) return true;
        if (std::find(s.members.begin(), s.members.end(), from) == s.members.end()) return true;
        if (data[1] == UnwatchMsg) { s.viewers.Remove(from); return true; }
        if (!state::sending || s.failed) refuse = true;
        else if (!s.started) { refuse = true; no.why = Why::NotYet; }
        else if (!s.viewers.Add(from, ask.key, now)) refuse = true;
        else if (!g_capture.exchange(true))
        {
            std::fprintf(stderr, "[lounge] video: %016llX watches this match\n", (unsigned long long)from);
            if (!s.running) { s.running = true; std::thread(SendLoop).detach(); }
        }
    }
    if (refuse)
    {
        const std::vector<uint8_t> b = WriteRefusal(data[0], no);
        XSocketSendLounge(from, b.data(), b.size());
    }
    return true;
}
bool CaptureDue()
{
    if (!g_capture.load(std::memory_order_relaxed)) return false;
    const int64_t now = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const int64_t step = 1000000 / FramesPerSecond;
    if (now < g_nextCapture - 4000) return false;         // a display's frame that comes a little early is taken
    g_nextCapture = now - g_nextCapture > step ? now + step : g_nextCapture + step;
    return true;
}
void Captured(const uint8_t* rows, size_t pitch, double presenterMs)
{
    std::lock_guard l(s.m);
    if (!g_capture) return;
    ++s.captures; s.presenterMs += presenterMs; s.presenterMax = (std::max)(s.presenterMax, presenterMs);
    if (s.full) return;                                   // the encoder is behind: this one is skipped
    s.picture.resize(size_t(Width) * Height);
    for (int y = 0; y < Height; ++y) std::memcpy(&s.picture[size_t(y) * Width], rows + size_t(y) * pitch, size_t(Width) * 4);
    s.pictureMs = NowMs();
    s.full = true;
    s.wake.notify_one();
}

void Watch(int cabinet)
{
    std::lock_guard l(r.m);
    r.watcher.Start(cabinet, NowMs());
    NewRunLocked();
    std::fprintf(stderr, "[lounge] watching cabinet %02d\n", cabinet + 1);
}
void StopWatching()
{
    std::lock_guard l(r.m);
    if (r.watcher.State() == Phase::Off) return;
    r.watcher.Stop();
    NewRunLocked();
}
int Watching() { std::lock_guard l(r.m); return r.watcher.Cabinet(); }
Phase Status() { std::lock_guard l(r.m); return r.watcher.State(); }
void Tick(const Table& table, uint8_t version)
{
    g_version = version;
    Watcher::Send send;
    {
        std::lock_guard l(r.m);
        send = r.watcher.Step(table, NowMs());
        const Phase now = r.watcher.State();
        if (table.match != r.match || (now != Phase::Live && r.logged == Phase::Live)) { r.match = table.match; NewRunLocked(); }
        if (now != r.logged)
        {
            static const char* const names[] = { "off", "asking", "the match is starting", "live", "between matches", "no video" };
            std::fprintf(stderr, "[lounge] watching: %s\n", names[int(now)]);
            r.logged = now;
        }
    }
    if (send.leave) { const auto b = WriteStop(version, send.leaveCabinet, send.leaveMatch); XSocketSendLounge(send.leave, b.data(), b.size()); }
    if (send.ask) { const auto b = WriteAsk(version, { send.cabinet, send.match, send.key }); XSocketSendLounge(send.ask, b.data(), b.size()); }
}
bool Picture(std::vector<uint32_t>& bgra, uint64_t& serial)
{
    std::lock_guard l(r.m);
    if (r.watcher.State() != Phase::Live || r.picture.empty()) return false;
    if (serial != r.serial) { bgra = r.picture; serial = r.serial; }
    return true;
}
#else
// No video elsewhere yet: nothing is sent, and nothing can be watched.
void SetFight(int, uint32_t, bool, std::vector<uint64_t>) {}
bool Handle(uint64_t, const uint8_t* data, size_t size) { return size >= 2 && data[1] >= WatchMsg && data[1] <= RefuseMsg; }
bool CaptureDue() { return false; }
void Captured(const uint8_t*, size_t, double) {}
void Watch(int) {}
void StopWatching() {}
int Watching() { return -1; }
Phase Status() { return Phase::Off; }
void Tick(const Table&, uint8_t) {}
bool Picture(std::vector<uint32_t>&, uint64_t&) { return false; }
#endif
} // namespace lounge_spectate
