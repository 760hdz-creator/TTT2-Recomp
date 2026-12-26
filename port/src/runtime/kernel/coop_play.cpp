// PAIR PLAY with a friend (coop_play.h): the session and the controller.
#include "coop_play.h"
#include "net_transport.h"
#include "steam_net.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <random>
#include <thread>

bool XSessionAnyActive();                                 // xsession.cpp
bool XSocketStartTransport();                             // xsocket.cpp
bool XSocketSend2v2(uint64_t peer, const void* data, size_t size);

namespace coop {
namespace {

constexpr uint32_t kMagic = 0x31504F43u;                  // "COP1": another version is not heard at all
enum class Type : uint8_t { Invite = 1, Accept, Decline, Bye, Pad, Alive };
#pragma pack(push, 1)
struct Head { uint32_t magic; Type type; uint8_t pad[3]; uint32_t session; };
struct PadPacket { Head head; uint32_t seq, seen; uint16_t buttons; uint8_t lt, rt; int16_t lx, ly, rx, ry; };
#pragma pack(pop)

constexpr int64_t kAskMs = 1000, kAskForMs = 60000, kSilentMs = 5000, kPadEveryMs = 8, kPadLateMs = 250, kLeaveHoldMs = 1500;
constexpr uint16_t kBack = 0x0020;

std::mutex g_m;
std::atomic<State> g_state{ State::Off };
std::atomic<uint64_t> g_peer{ 0 };
std::string g_name, g_end;                                // under g_m from here
uint32_t g_session = 0;
int64_t g_since = 0, g_heard = 0;
Pad g_pad;
uint32_t g_padSeq = 0;
int64_t g_padAt = 0;
std::atomic<uint32_t> g_padHeard{ 0 };
std::atomic<int64_t> g_padSent[256];                     // friend: us, by seq % 256
std::atomic<uint32_t> g_padSentSeq[256];
std::atomic<bool> g_both{ false };                        // HostPlaysBoth
std::atomic<bool> g_fresh{ false };                       // joined with the JOIN button still down: not the host's press
std::atomic<bool> g_releasing{ false };                   // left with a button still down: not this game's press

int64_t NowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
Head MakeHead(Type type, uint32_t session) { return { kMagic, type, {}, session }; }
void SendSmall(uint64_t peer, Type type, uint32_t session)
{
    const Head h = MakeHead(type, session);
    XSocketSend2v2(peer, &h, sizeof(h));
}
uint64_t TestPeer(const char* role)                       // TTT2_COOP_TEST=host:<peer> / guest:<peer>
{
    static const std::string e = [] { const char* v = std::getenv("TTT2_COOP_TEST"); return std::string(v ? v : ""); }();
    const std::string want = std::string(role) + ":";
    return e.rfind(want, 0) == 0 ? std::strtoull(e.c_str() + want.size(), nullptr, 16) : 0;
}
void EnterLocked(State s, int64_t now)
{
    g_since = g_heard = now;
    g_pad = {};
    g_padSeq = 0;
    g_padAt = 0;
    if (s == State::Host || s == State::Guest) MediaStart();
    g_state = s;
}
void EndLocked(const char* why)
{
    if (g_state == State::Off) return;
    std::fprintf(stderr, "[coop] over: %s\n", why);
    g_end = why;
    if (g_state == State::Guest) g_releasing = true;
    if (g_state == State::Host) g_both = true;
    g_state = State::Off;
    g_peer = 0;
}

// Asks again until there is an answer, keeps the other end told that this one is there, and ends what went silent.
void Keeper()
{
    int64_t sent = 0;
    bool fast = false;
    for (;; std::this_thread::sleep_for(std::chrono::milliseconds(50)))
    {
        const int64_t now = NowMs();
        if (const uint64_t p = TestPeer("host"); p && g_state == State::Off && now - g_since > 3000) Invite(p, "Test");
        const State s = g_state;
        // Steam sends 256 KB a second at most by default: more while the picture goes out, told again each second (its
        // helper may have been started anew).
        const bool host = s == State::Host || s == State::Inviting;
        if (host ? !fast || now - sent >= kAskMs : fast) { fast = host; steamnet::FastSend(fast); }
        if (s == State::Off) continue;
        if (XSessionAnyActive()) { Leave("Online play began."); continue; }
        uint64_t peer = 0;
        uint32_t session = 0;
        {
            std::lock_guard l(g_m);
            if (s != g_state) continue;
            peer = g_peer;
            session = g_session;
            if (s == State::Inviting && now - g_since > kAskForMs) { EndLocked("No answer."); continue; }
            if (s != State::Inviting && now - g_heard > kSilentMs) { EndLocked("The connection was lost."); continue; }
        }
        if (now - sent < kAskMs) continue;
        sent = now;
        if (s == State::Inviting) SendSmall(peer, Type::Invite, session);
        else if (s != State::Invited) SendSmall(peer, Type::Alive, session);
    }
}
void Start()
{
    static std::once_flag once;
    std::call_once(once, [] { std::thread(Keeper).detach(); });
}
const bool g_test = [] {
    if (std::getenv("TTT2_COOP_TEST"))
        std::thread([] { std::this_thread::sleep_for(std::chrono::seconds(8)); XSocketStartTransport(); Start(); }).detach();
    return true;
}();

} // namespace

State Current() { return g_state; }
uint64_t Friend() { return g_peer; }
std::string FriendName() { std::lock_guard l(g_m); return g_name; }
void Named(const std::string& name) { std::lock_guard l(g_m); g_name = name; }
std::string EndText() { std::lock_guard l(g_m); return g_end; }

bool Invite(uint64_t peer, const std::string& name)
{
    if (!peer || XSessionAnyActive() || !XSocketStartTransport()) return false;
    std::lock_guard l(g_m);
    if (g_state != State::Off) return false;
    g_session = std::random_device{}() | 1;
    g_peer = peer;
    g_name = name;
    EnterLocked(State::Inviting, NowMs());
    std::fprintf(stderr, "[coop] inviting %016llX\n", (unsigned long long)peer);
    Start();
    return true;
}
void Answer(bool yes)
{
    std::lock_guard l(g_m);
    if (g_state != State::Invited) return;
    SendSmall(g_peer, yes ? Type::Accept : Type::Decline, g_session);
    if (!yes) { EndLocked("Declined."); return; }
    g_fresh = true;
    EnterLocked(State::Guest, NowMs());
    std::fprintf(stderr, "[coop] playing on %016llX's game\n", (unsigned long long)g_peer.load());
}
void Leave(const char* why)
{
    std::lock_guard l(g_m);
    if (g_state == State::Off) return;
    SendSmall(g_peer, g_state == State::Invited ? Type::Decline : Type::Bye, g_session);
    EndLocked(why);
}

bool Receive(uint64_t from, const uint8_t* data, size_t size)
{
    Head h;
    if (size < sizeof(h)) return false;
    std::memcpy(&h, data, sizeof(h));
    if (h.magic != kMagic) return false;
    const int64_t now = NowMs();
    std::unique_lock l(g_m);
    if (h.type == Type::Invite)
    {
        if (from == g_peer && h.session == g_session)
        {
            g_heard = now;
            if (g_state == State::Guest) SendSmall(from, Type::Accept, h.session);      // the first one was lost
            return true;
        }
        if (g_state != State::Off || XSessionAnyActive()) { SendSmall(from, Type::Decline, h.session); return true; }
        g_peer = from;
        g_session = h.session;
        g_name.clear();
        EnterLocked(State::Invited, now);
        std::fprintf(stderr, "[coop] %016llX invites\n", (unsigned long long)from);
        Start();
        if (TestPeer("guest") == from) std::thread([] { Answer(true); }).detach();
        return true;
    }
    // Everything else counts only from the one friend of this session.
    if (from != g_peer || h.session != g_session || g_state == State::Off) return true;
    g_heard = now;
    switch (h.type)
    {
    case Type::Accept:
        if (g_state != State::Inviting) break;
        EnterLocked(State::Host, now);
        std::fprintf(stderr, "[coop] %016llX joined as controller 2\n", (unsigned long long)from);
        break;
    case Type::Decline: EndLocked("Your friend cannot join right now."); break;
    case Type::Bye: EndLocked("The other player left."); break;
    case Type::Pad:
    {
        if (g_state != State::Host || size != sizeof(PadPacket)) break;
        PadPacket p;
        std::memcpy(&p, data, sizeof(p));
        VideoSeen(p.seen);
        if (g_padAt && int32_t(p.seq - g_padSeq) <= 0) break;                        // late or twice
        g_padSeq = p.seq;
        g_padHeard = p.seq;
        g_padAt = now;
        g_pad = { p.buttons, p.lt, p.rt, p.lx, p.ly, p.rx, p.ry };
        break;
    }
    default:
        if (g_state == State::Guest ? h.type == Type(Media::Video) || h.type == Type(Media::Sound) : g_state == State::Host && h.type == Type(Media::NeedKey))
        {
            l.unlock();                                   // it may answer (SendMedia)
            MediaReceive(Media(h.type), data + sizeof(h), size - sizeof(h));
        }
        break;
    }
    return true;
}

bool SendMedia(Media type, const void* a, size_t an, const void* b, size_t bn)
{
    uint8_t packet[1400];
    if (sizeof(Head) + an + bn > sizeof(packet)) return false;
    uint64_t peer;
    uint32_t session;
    {
        std::lock_guard l(g_m);
        if (g_state != State::Host && g_state != State::Guest) return false;
        peer = g_peer;
        session = g_session;
    }
    const Head h = MakeHead(Type(type), session);
    std::memcpy(packet, &h, sizeof(h));
    if (an) std::memcpy(packet + sizeof(h), a, an);
    if (bn) std::memcpy(packet + sizeof(h) + an, b, bn);
    return XSocketSend2v2(peer, packet, sizeof(h) + an + bn);
}
uint32_t PadHeard() { return g_padHeard; }
int64_t PadSentAt(uint32_t seq) { return seq && g_padSentSeq[seq & 255] == seq ? g_padSent[seq & 255].load() : 0; }

bool HostPad(Pad& pad)
{
    pad = {};
    if (g_state != State::Host) return false;
    std::lock_guard l(g_m);
    // Late: nothing held, but still connected - to the game a controller that goes away is a player who left.
    if (g_padAt && NowMs() - g_padAt <= kPadLateMs) pad = g_pad;
    return true;
}

bool HostPlaysBoth() { return g_both && g_state != State::Host; }
void BackInMenus() { g_both = false; }
bool Playing() { return g_state == State::Guest || g_releasing; }

bool GuestPad(const Pad& pad)
{
    Pad own = pad;
    const int64_t now = NowMs();
    if (g_state != State::Guest)
    {
        if (!g_releasing) return false;
        if (!own.buttons && own.leftTrigger < 30 && own.rightTrigger < 30) g_releasing = false;
        return true;
    }
    if (g_fresh)
    {
        if (!own.buttons) g_fresh = false;
        else own = {};
    }
    static int64_t backSince = 0, sentAt = 0;
    static uint32_t seq = 0;
    static Pad last{};
    if (!(own.buttons & kBack)) backSince = 0;
    else if (!backSince) backSince = now;
    else if (now - backSince > kLeaveHoldMs) { backSince = 0; Leave("You left."); return true; }
    const bool same = own.buttons == last.buttons && own.leftTrigger == last.leftTrigger && own.rightTrigger == last.rightTrigger &&
                      own.lx == last.lx && own.ly == last.ly && own.rx == last.rx && own.ry == last.ry;
    if (same && now - sentAt < kPadEveryMs) return true;
    last = own;
    sentAt = now;
    PadPacket p{};
    uint64_t peer;
    {
        std::lock_guard l(g_m);
        if (g_state != State::Guest) return true;
        p.head = MakeHead(Type::Pad, g_session);
        peer = g_peer;
    }
    p.seq = ++seq;
    p.seen = VideoNewest();
    g_padSentSeq[seq & 255] = 0;
    g_padSent[seq & 255] = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    g_padSentSeq[seq & 255] = seq;
    p.buttons = own.buttons; p.lt = own.leftTrigger; p.rt = own.rightTrigger;
    p.lx = own.lx; p.ly = own.ly; p.rx = own.rx; p.ry = own.ry;
    XSocketSend2v2(peer, &p, sizeof(p));
    return true;
}

} // namespace coop
