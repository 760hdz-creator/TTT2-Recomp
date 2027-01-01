// ULTIMATE ONLINE (ultimate_online.h). The row opens the pages of PLAYER MATCH, as PAIR PLAY's does (online_2v2_pair.cpp).
// A session created there carries the fingerprint of the host's added fighters in its record (matchmaking.h, `ultimate`);
// searches list only the sessions with the searcher's own. Versions without the mode never match such a session: its game
// type and mode are stored mixed with the fingerprint (matchmaking.cpp), and on Steam its lobbies have a protocol of their own.
#include "ultimate_online.h"
#include "added_fighters.h"
#include "menu_doc.h"
#include "menu_host.h"
#include "server_ui.h"
#include "toast.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

uint64_t XSessionCurrentId();                  // xsession.cpp
bool XSessionLocalHosts();
uint32_t XSessionHostUltimate();
bool XSocketSend2v2(uint64_t peer, const void* data, size_t size);       // xsocket.cpp
size_t XSocketRoomPeers(uint64_t* out, size_t max, uint64_t except);

namespace ultimate {
namespace {
std::atomic<bool> g_mode{ false }, g_armed{ false };       // armed: the ONLINE MODE menu's cursor is on the row
}

bool Mode() { return g_mode.load(); }
// What a room is found by: the same for every player with added fighters and these rules, whichever they have installed.
// Which of them the room plays with is settled inside it (the roster, below).
uint32_t Fingerprint() { return added_fighters::Active() ? 0x52530000u | added_fighters::Rules() : 0; }

bool Room()
{
    if (!added_fighters::Active()) return false;
    if (!XSessionCurrentId() || XSessionLocalHosts()) return g_mode.load();
    const uint32_t host = XSessionHostUltimate();
    return host && host == Fingerprint();
}

std::string PagesText(uint32_t id)
{
    if (!g_mode.load() && !g_armed.load()) return {};
    if (id == 0xB1) return "Quickly join an open ULTIMATE ONLINE session.";
    if (id == 0xB3) return "Create an ULTIMATE ONLINE session.";
    return {};
}

bool CanJoin(uint32_t room)
{
    if (!room || room == Fingerprint()) return true;
    std::fprintf(stderr, "[ultimate] room of other fighters refused: %08X, here %08X\n", room, Fingerprint());
    server_ui::Tell(Fingerprint() ? "This is an ULTIMATE ONLINE room.\nIts player has another version of the game: both need the same update."
                                  : "This is an ULTIMATE ONLINE room.\nIt needs the added fighters, which are not installed here.");
    return false;
}

// ---- the room's roster. Every player of a room tells the others twice a second which added fighters it has (code, place,
// hash of what a fight depends on). The fighters all of them have, the same to the last byte, are the roster: the only added
// ones that can be picked there. A player nothing was heard from yet leaves none. The cells of the others are passed by the
// cursor (classic_offline.cpp, sub_82276760) and their rows are left out of the costume lists (added_fighters.cpp).
namespace {
constexpr uint32_t kAnnounce = 0x54535255u;               // "URST"
#pragma pack(push, 1)
struct Announce { uint32_t magic; uint64_t session; uint32_t rules; uint16_t count; };       // then `count` added_fighters::Owned
#pragma pack(pop)
struct Heard { std::vector<added_fighters::Owned> has; int64_t at = 0; };
std::mutex g_rosterLock;
std::map<uint64_t, Heard> g_heard;                        // by peer
uint64_t g_rosterSession = 0;
int64_t Ms() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

void RosterFrame()
{
    static int64_t next = 0;
    static size_t told = ~size_t(0);
    const int64_t now = Ms();
    const uint64_t session = XSessionCurrentId();
    if (!session || !Room())
    {
        std::lock_guard l(g_rosterLock);
        if (g_rosterSession) { g_rosterSession = 0; g_heard.clear(); added_fighters::Roster(nullptr); told = ~size_t(0); }
        return;
    }
    if (now < next) return;
    next = now + 500;
    std::vector<added_fighters::Owned> common = added_fighters::Own();
    std::vector<uint8_t> packet(sizeof(Announce) + common.size() * sizeof(added_fighters::Owned));
    const Announce a{ kAnnounce, session, added_fighters::Rules(), uint16_t(common.size()) };
    std::memcpy(packet.data(), &a, sizeof a);
    if (!common.empty()) std::memcpy(packet.data() + sizeof a, common.data(), common.size() * sizeof(added_fighters::Owned));
    uint64_t peers[8];
    const size_t n = XSocketRoomPeers(peers, 8, 0);
    for (size_t i = 0; i < n; ++i) XSocketSend2v2(peers[i], packet.data(), packet.size());
    size_t unheard = 0;
    {
        std::lock_guard l(g_rosterLock);
        if (g_rosterSession != session) { g_rosterSession = session; g_heard.clear(); told = ~size_t(0); }
        // a player that is silent for a while (a stage loads: no packets for some seconds) still counts with what it said
        for (auto it = g_heard.begin(); it != g_heard.end();) it = now - it->second.at > 45000 ? g_heard.erase(it) : std::next(it);
        for (size_t i = 0; i < n; ++i)
            if (!g_heard.count(peers[i])) { ++unheard; common.clear(); }
        for (const auto& [peer, heard] : g_heard)
        {
            std::vector<added_fighters::Owned> both;
            for (const added_fighters::Owned& o : common)
                for (const added_fighters::Owned& p : heard.has)
                    if (!std::memcmp(&o, &p, sizeof o)) { both.push_back(o); break; }
            common.swap(both);
        }
    }
    added_fighters::Roster(&common);
    size_t installed = 0;
    const size_t in = added_fighters::RosterCount(&installed);
    if (unheard || in == told) return;
    told = in;
    if (in == installed) return;
    toast::Note note;
    note.title = "ULTIMATE ONLINE";
    note.lines = { std::to_string(in) + " of your " + std::to_string(installed) + " added fighters can be picked in this room.",
                   "The others are not installed on every player's PC." };
    toast::Show(note, 7000);
}
}

bool RosterReceive(uint64_t from, const uint8_t* data, size_t size)
{
    Announce a;
    if (size < sizeof a) return false;
    std::memcpy(&a, data, sizeof a);
    if (a.magic != kAnnounce) return false;
    if (size != sizeof a + a.count * sizeof(added_fighters::Owned)) return true;
    std::lock_guard l(g_rosterLock);
    if (!g_rosterSession || a.session != g_rosterSession) return true;       // another room
    Heard& h = g_heard[from];
    h.has.resize(a.rules == added_fighters::Rules() ? a.count : 0);          // (other rules: nothing in common)
    if (!h.has.empty()) std::memcpy(h.has.data(), data + sizeof a, h.has.size() * sizeof(added_fighters::Owned));
    h.at = Ms();
    return true;
}

void Frame(PPCContext& ctx, uint8_t* base, const std::string& frame)
{
    RosterFrame();
    static std::string last;
    static bool on = false;
    if (frame == "FrameOnlineMenu")
    {
        on = menu_doc::MenuUltimatePlace() > 0 && added_fighters::Active() &&
             menu_host::Cursor(ctx, base, "MenuOnlineMenu") == menu_doc::MenuUltimatePlace();
        g_armed = on;
        if (g_mode.exchange(false)) std::fprintf(stderr, "[ultimate] back on the ONLINE MODE menu: off\n");
    }
    else if (frame == "FrameOnline0201-quick_match" && last == "FrameOnlineMenu" && on)
    {
        g_mode = true;
        std::fprintf(stderr, "[ultimate] its pages opened, fighters %08X\n", Fingerprint());
    }
    if (frame != "FrameOnlineMenu") g_armed = false;
    last = frame;
}
}
