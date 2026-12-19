// ONLINE MODE -> FIGHTING LOUNGE (lounge.h).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "lounge_avatar_build.h"
#include "lounge.h"
#include "lounge_spectate.h"
#include "lounge_view.h"
#include "community_net.h"
#include "button_prompts.h"
#include "display_settings.h"
#include "menu_doc.h"
#include "menu_host.h"
#include "net_transport.h"
#include "profiles.h"
#include "ranked_match.h"
#include "sys_ui.h"
#include "lounge_music.h"
#include "toast.h"
#include "xlive.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace online2v2 {                                      // online_2v2_team.cpp, online_2v2_pick.cpp: character select
uint32_t SelectCursor(int side);
bool Selecting();
int ScreenSide(uint8_t* base);
uint16_t SelectStep(uint8_t* base, int cell, int target);
}

extern "C" PPC_FUNC(__imp__sub_82649F28);                     // stop all music
extern "C" PPC_FUNC(__imp__sub_8264B048);                     // play a track (holder, track, two flags)
extern "C" PPC_FUNC(__imp__sub_826A5C30);                     // lib::ExitOnlineLobby (the arena mode back to ONLINE MODE)
extern "C" PPC_FUNC(__imp__sub_82668C90);     // the stage draw (the hook at the end of this file)
extern "C" PPC_FUNC(__imp__sub_826A5A88);     // the arena lobby list's fill column (the hook at the end of this file)

namespace lounge {
namespace {

constexpr uint8_t kVersion = 1;
constexpr uint32_t kLoungeContext = 0x7E5E0010u;          // a session record's context: "this is a lounge" (port's id)
// ... and which of the lobby list's lounges, 1-5 (ArenaEnter). A record without it (a game from before the lobbies)
// is LOBBY 1's; such a game joins the fullest lounge whatever its lobby.
constexpr uint32_t kLobbyContext = 0x7E5E0011u;
std::atomic<int> g_lobby{ 1 };                             // the lobby this game's lounge is (to be) in
constexpr int kCabinets = 20, kMaxMembers = kArenaCapacity, kRows = 8;  // kRows: menu_doc.cpp kLoungeRows
constexpr size_t kChatLength = 80, kChatKept = 20;
constexpr int64_t kPingMs = 2000, kMemberTimeoutMs = 10000, kHostTimeoutMs = 12000, kSnapshotMs = 3000;
constexpr int64_t kMigrateJoinMs = 12000;                  // a host migration: how long the elected game has to answer
constexpr int kPickPresses = 90;                           // the same fighters again: presses in one character select, at most
constexpr uint16_t kUp = 0x0001, kDown = 0x0002, kStart = 0x0010, kA = 0x1000, kB = 0x2000, kX = 0x4000;
// A Result's winner: the match never started (its pinned search failed or was cancelled) - the host reopens the
// cabinet with both players seated. Never a peer id; a host of an older version takes it as "winner not known".
constexpr uint64_t kNeverStarted = ~0ull;
constexpr uint32_t kHintX = 57383;                         // the X key's help number (server_ui.cpp)

const char* const kFrame = "FrameOnlineLounge";
const char* const kMenu = "MenuOnlineLounge";
const char* const kOnlineMenu = "FrameOnlineMenu";
const char* const kOnlineMenuItems = "MenuOnlineMenu";
// WORLD ARENA's pages (game mode 36; menu_doc.cpp AddLoungeArena): the area menu and the first area's lobby list.
const char* const kArenaAreas = "FrameLobbyMenu";
const char* const kArenaLobbies = "FrameLobby01";
const char* const kPlayerMatchFrame = "FrameOnline0201-quick_match";   // PLAYER MATCH's page: QUICK MATCH first
const char* const kPlayerMatchMenu = "MenuOnline0201-quick_match";     // (a guessed name reads -1: taken as row 0)
// QUICK MATCH's page: BEGIN SEARCH first (A), then character select; the search runs after the pick (MEASURED 2026-11-06)
const char* const kQuickMatchFrame = "FrameOnline020101-start_create";
constexpr int kPlayerMatchPlace = 1;                       // PLAYER MATCH's row of MenuOnlineMenu
// After a cabinet match (MEASURED 2026-11-06): rows SEARCH AGAIN (cursor starts here), NEW SEARCH, LICENSE, RETURN TO MENU;
// RETURN TO MENU goes straight to the ONLINE MODE menu, no question
const char* const kMatchResultFrame = "FrameRankMatchResult";
const char* const kMatchResultMenu = "MenuRankMatchResult";           // (name confirmed, MEASURED 2026-11-06: the cursor read 3 on RETURN TO MENU; the blind DOWN path in Walk::Back is only a
//  fallback should the cursor read -1, it assumes the cursor starts on row 0)
constexpr int kReturnToMenuPlace = 3;

// Pose (to the host) and Poses (from it): where the avatars stand in the courtyard (lounge_pose.h), picture only.
// A build without them drops both (an unknown message is ignored), so the version stays.
enum Msg : uint8_t { Hello = 1, Snapshot = 2, Chat = 3, ChatOut = 4, Act = 5, Bye = 6, Start = 7, Result = 8, Closed = 9, Ping = 10,
                     PoseMsg = 11, PosesMsg = 12 };
enum Action : uint8_t { Sit = 1, Leave = 2, Ready = 3, StageNext = 4, StagePrev = 5 };
// A cabinet's stage (the user, 2026-12-18: "add the ability to chose a map"): the game's stage numbers with the names
// of its own table (sub_826E79E8: a switch over 0..50), in the stage select's order. kStageRandom: the game draws one.
constexpr uint8_t kStageRandom = 0xFF;
struct StageName { uint8_t id; const char* name; };
constexpr StageName kStages[] = {
    { 0, "Arena" }, { 1, "Festive Parade" }, { 2, "Eternal Paradise" }, { 3, "Historic Town Square" }, { 4, "Condor Canyon" },
    { 5, "Arctic Dream" }, { 6, "Dusk after the Rain" }, { 7, "Bountiful Sea" }, { 8, "Moonlit Wilderness" }, { 9, "Wayang Kulit" },
    { 10, "Fontana di Trevi" }, { 11, "Sakura Schoolyard" }, { 12, "Tempest" }, { 13, "Winter Palace" }, { 14, "Hall of Judgement" },
    { 15, "Naraku" }, { 16, "Heavenly Garden" }, { 17, "Fallen Garden" }, { 25, "Strategic Space" }, { 40, "Fireworks Over Barcelona" },
    { 41, "Coastline Sunset" }, { 42, "Riverside Promenade" }, { 43, "Tropical Rainforest" }, { 44, "Moai Excavation" },
    { 45, "Extravagant Underground" }, { 46, "Tulip Festival" }, { 47, "Modern Oasis" }, { 48, "Snoop Dogg" }, { 50, "Odeum of Illusions" },
};
constexpr int kStageCount = int(sizeof(kStages) / sizeof(kStages[0]));
int StageAt(uint8_t stage)
{
    for (int i = 0; i < kStageCount; ++i)
        if (kStages[i].id == stage) return i;
    return -1;
}
const char* StageText(uint8_t stage) { const int at = StageAt(stage); return at < 0 ? "Random" : kStages[at].name; }
// The next choice (step +1 / -1): Random, then the stages in order, around.
uint8_t StageStep(uint8_t stage, int step)
{
    const int n = kStageCount + 1, at = (StageAt(stage) + 1 + step + n) % n;       // 0: Random
    return at == 0 ? kStageRandom : kStages[at - 1].id;
}
enum CabinetState : uint8_t { Open = 0, Playing = 1 };

int64_t NowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Text from another game, made safe for the game's text system (printable ASCII without '~' and '%').
std::string Clean(const std::string& s, size_t maxLen)
{
    std::string out;
    for (unsigned char c : s)
        if (c >= 0x20 && c < 0x7F && c != '~' && c != '%') out.push_back(char(c));
    if (out.size() > maxLen) out.resize(maxLen);
    return out;
}
std::string Upper(std::string s)
{
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}
// 01..20: unique ids (the concept's four banks of five: 01-05, 06-10, 11-15, 16-20)
std::string CabinetName(int i) { return std::string(i + 1 < 10 ? "0" : "") + std::to_string(i + 1); }

// ---- messages
struct Writer
{
    std::vector<uint8_t> b;
    explicit Writer(Msg m) { b = { kVersion, uint8_t(m) }; }
    void U8(uint8_t v) { b.push_back(v); }
    void U32(uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); }
    void U64(uint64_t v) { U32(uint32_t(v)); U32(uint32_t(v >> 32)); }
    void Str(const std::string& s) { const size_t n = (std::min)(s.size(), size_t(255)); U8(uint8_t(n)); b.insert(b.end(), s.begin(), s.begin() + n); }
};
struct Reader
{
    const uint8_t* p;
    size_t n, at = 0;
    bool ok = true;
    Reader(const uint8_t* data, size_t size) : p(data), n(size) {}
    uint8_t U8() { if (at + 1 > n) { ok = false; return 0; } return p[at++]; }
    uint32_t U32() { uint32_t v = 0; for (int i = 0; i < 4; ++i) v |= uint32_t(U8()) << (8 * i); return v; }
    uint64_t U64() { const uint64_t lo = U32(); return lo | uint64_t(U32()) << 32; }
    std::string Str()
    {
        const size_t len = U8();
        if (!ok || at + len > n) { ok = false; return {}; }
        std::string s(reinterpret_cast<const char*>(p + at), len);
        at += len;
        return s;
    }
};

// ---- state
struct Cabinet
{
    uint64_t seat[2] = {};
    bool ready[2] = {};
    std::vector<uint64_t> queue;
    uint8_t state = Open;
    uint8_t stage = kStageRandom;                         // the match's stage, the seated players' choice
    uint32_t match = 0;
    std::string last;                                     // the last match's result, as the page shows it
    // the host's view of the match being played: the reports so far
    uint64_t winner = 0;
    int reports = 0;
    int64_t firstReportMs = 0;
    // the host: the same two play again (AgainLocked). againMs: when their last match ended (0: no next match
    // planned); againBothMs: since when both are back in the lounge (0: not yet); againSeat: who they are
    int64_t againMs = 0, againBothMs = 0;
    uint64_t againSeat[2] = {};
    // the host, for the server's public pages (ServerStateLocked): who won here last and how often in a row
    uint64_t champion = 0;
    uint8_t streak = 0;
};
struct Member
{
    uint64_t peer = 0; std::string name; int64_t heardMs = 0;
    lounge_pose::Pose pose;                               // its avatar in the courtyard, as last told
    int64_t poseMs = 0;                                   // when (0: never)
};
struct ChatLine { std::string name, text; };
enum class Phase { Off, Searching, Joining, In };
// The walk from the lounge to a cabinet's match and back (main thread).
// Abort: the match will not start - the search is cancelled (START, the window's A) and the player walked back.
enum class Walk { None, LeavePage, ToPlayerMatch, ToQuickMatch, Searching, InMatch, Back, ToLounge, Abort };

struct State
{
    Phase phase = Phase::Off;
    bool host = false;
    uint64_t hostPeer = 0, recordId = 0;
    int64_t hostHeardMs = 0, joinUntilMs = 0;
    int64_t nextHelloMs = 0;                              // a Hello again (joining, or left out of the host's list) not before this
    std::vector<uint64_t> tried;                          // lounge hosts that did not answer this search (a migration: the old host and the candidates that failed)
    bool migrating = false;                               // joining the game elected after the host left
    bool hostLeft = false;                                // the host sent Closed: migrate on the next upkeep
    std::vector<Member> members;
    Cabinet cab[kCabinets];
    std::deque<ChatLine> chat;
    uint32_t chatSerial = 0;
    std::string closedWhy;
    bool closePending = false;                            // the host closed the lounge to this game: closed once out of a match
    std::string closePendingWhy;
    // this game's cabinet match: told by the host (Start), walked to on the main thread
    bool startPending = false;
    int matchCab = -1;
    uint8_t matchStage = kStageRandom;                    // that match's stage (the cabinet's choice at its start)
    uint32_t match = 0;
    uint64_t opponent = 0;
    int winnerSide = -1;
    bool overPending = false;
    bool overEnded = false;
    bool matchStarted = false;                            // its session started (ranked::SessionStarted): never aborted then
    bool notStartedSent = false;                          // its kNeverStarted report went to the host (once a match)
    bool pinFailed = false;                               // its pinned search failed (ranked): walk back
    // this game's last report (Result), kept for a new host until a snapshot shows the cabinet moved on
    int resultCab = -1;
    uint32_t resultMatch = 0;
    uint64_t resultWinner = 0;
    bool posesDirty = false;                              // the host: a pose came since the last Poses
} g;
std::mutex g_m;
// The host (under g_m): what the community server was last told of the lounge (ServerStateLocked), when it may be
// told a change (at most every 2 s) and when it is told again anyway (every 30 s: the server forgets a silent lounge).
struct ServerSaid
{
    std::vector<uint8_t> state;
    int64_t nextMs = 0, againMs = 0;
} g_said;
std::atomic<bool> g_searchRunning{ false };
std::atomic<bool> g_walkActive{ false };                     // CabinetWalkActive (set by Frame, cleared by LeaveLounge)

uint64_t Self() { return xlive::LocalPeerId(); }

struct Out { uint64_t to; std::vector<uint8_t> bytes; };
void SendAll(const std::vector<Out>& out)
{
    for (const Out& o : out) XSocketSendLounge(o.to, o.bytes.data(), o.bytes.size());
}

const Member* MemberOf(uint64_t peer)
{
    for (const Member& m : g.members)
        if (m.peer == peer) return &m;
    return nullptr;
}
std::string NameOf(uint64_t peer)
{
    if (const Member* m = MemberOf(peer)) return m->name;
    return "?";
}
int SeatOf(const Cabinet& c, uint64_t peer)
{
    for (int s = 0; s < 2; ++s)
        if (c.seat[s] == peer) return s;
    return -1;
}

// ---- the host (under g_m): the whole state, and its handling of requests
Writer SnapshotLocked()
{
    Writer w(Snapshot);
    w.U8(uint8_t(g.members.size()));
    for (const Member& m : g.members) { w.U64(m.peer); w.Str(m.name); }
    for (const Cabinet& c : g.cab)
    {
        w.U64(c.seat[0]); w.U64(c.seat[1]);
        w.U8(uint8_t(c.ready[0] | c.ready[1] << 1));
        w.U8(c.state);
        w.U32(c.match);
        w.Str(c.last);
        w.U8(uint8_t(c.queue.size()));
        for (uint64_t q : c.queue) w.U64(q);
    }
    // the cabinets' stages, after everything a game without them reads (it ignores what follows)
    for (const Cabinet& c : g.cab) w.U8(c.stage);
    return w;
}
// The lounge as the host tells it to a community server (a LOUNGE_STATE's payload, server/PROTOCOL.md "Lounges"):
// the members, and every cabinet that is not idle. `closed`: the lounge's end (no members).
std::vector<uint8_t> ServerStateLocked(bool closed)
{
    std::vector<uint8_t> b;
    auto u8 = [&](uint8_t v) { b.push_back(v); };
    auto u32 = [&](uint32_t v) { for (int i = 0; i < 4; ++i) b.push_back(uint8_t(v >> (8 * i))); };
    auto u64 = [&](uint64_t v) { u32(uint32_t(v)); u32(uint32_t(v >> 32)); };
    u64(g.recordId);
    if (closed) { u8(0); u8(0); return b; }
    const size_t members = (std::min)(g.members.size(), size_t(kMaxMembers));
    u8(uint8_t(members));
    for (size_t k = 0; k < members; ++k) u64(g.members[k].peer);
    const size_t countAt = b.size();
    u8(0);
    for (int i = 0; i < kCabinets; ++i)
    {
        const Cabinet& c = g.cab[i];
        if (!c.seat[0] && !c.seat[1] && c.queue.empty()) continue;
        ++b[countAt];
        u8(uint8_t(i));
        u8(uint8_t((c.state == Playing ? 1 : 0) | (c.ready[0] ? 2 : 0) | (c.ready[1] ? 4 : 0)));
        u64(c.seat[0]); u64(c.seat[1]);
        u8(c.stage == kStageRandom ? uint8_t(0xFF) : c.stage);
        u8(uint8_t((std::min)(c.queue.size(), size_t(kMaxMembers))));
        u32(c.match);
        const bool here = c.champion && SeatOf(c, c.champion) >= 0;      // a champion who left the cabinet is none
        u64(here ? c.champion : 0);
        u8(here ? c.streak : uint8_t(0));
    }
    return b;
}
void BroadcastLocked(const Writer& w, std::vector<Out>& out)
{
    for (const Member& m : g.members)
        if (m.peer != Self()) out.push_back({ m.peer, w.b });
}
// Removes a player from every seat and queue (a seat of a match being played stays).
void UnseatLocked(uint64_t peer)
{
    for (Cabinet& c : g.cab)
    {
        std::erase(c.queue, peer);
        if (c.state == Playing) continue;
        for (int s = 0; s < 2; ++s)
            if (c.seat[s] == peer) { c.seat[s] = 0; c.ready[0] = c.ready[1] = false; }
    }
}
// Fills a free seat from the front of the queue.
void FillLocked(Cabinet& c)
{
    for (int s = 0; s < 2 && !c.queue.empty(); ++s)
        if (!c.seat[s]) { c.seat[s] = c.queue.front(); c.queue.erase(c.queue.begin()); c.ready[0] = c.ready[1] = false; }
}
void ChatLocked(const std::string& name, const std::string& text, std::vector<Out>& out);

// Two players alone at a cabinet keep playing: after their match the next one starts by itself, once both are back
// in the lounge (each one's pose says so, lounge_pose.h: a build that sends none gets no next match and presses
// Ready as before) and kAgainMs have passed, the time to press X. It ends when one of them leaves the cabinet. With
// a queue the cabinet rotates instead (FinishLocked). The plan shows in the cabinet's `last` text (kAgainMark), which
// is how the other games know it without a new snapshot field.
constexpr int64_t kAgainMs = 12000, kAgainGiveUpMs = 120000;
const char* const kAgainMark = " / NEXT MATCH SOON";      // lounge_view.h Again() looks for it
void CancelAgainLocked(Cabinet& c)
{
    c.againMs = c.againBothMs = 0;
    if (const size_t at = c.last.find(kAgainMark); at != std::string::npos) c.last.erase(at);
}
void StartLocked(int i, std::vector<Out>& out);
// True: a cabinet changed (a snapshot is due).
bool AgainLocked(int64_t t, std::vector<Out>& out)
{
    bool changed = false;
    for (int i = 0; i < kCabinets; ++i)
    {
        Cabinet& c = g.cab[i];
        if (!c.againMs) continue;
        const Member* a = MemberOf(c.seat[0]);
        const Member* b = MemberOf(c.seat[1]);
        if (c.state != Open || c.seat[0] != c.againSeat[0] || c.seat[1] != c.againSeat[1] || !a || !b || t - c.againMs > kAgainGiveUpMs)
        {
            std::fprintf(stderr, "[lounge] cabinet %s: no next match (a player left the cabinet or did not come back)\n", CabinetName(i).c_str());
            CancelAgainLocked(c);
            changed = true;
            continue;
        }
        if (a->poseMs <= c.againMs || b->poseMs <= c.againMs) continue;      // one is still on the way back
        if (!c.againBothMs) c.againBothMs = t;
        if (t - c.againBothMs < kAgainMs) continue;
        std::fprintf(stderr, "[lounge] cabinet %s: the same two play again\n", CabinetName(i).c_str());
        StartLocked(i, out);
        changed = true;
    }
    return changed;
}
void StartLocked(int i, std::vector<Out>& out)
{
    Cabinet& c = g.cab[i];
    CancelAgainLocked(c);
    c.state = Playing;
    ++c.match;
    c.winner = 0;
    c.reports = 0;
    c.firstReportMs = 0;
    std::fprintf(stderr, "[lounge] cabinet %s: match %u, %016llX vs %016llX\n", CabinetName(i).c_str(), c.match,
                 (unsigned long long)c.seat[0], (unsigned long long)c.seat[1]);
    for (int s = 0; s < 2; ++s)
    {
        Writer w(Start);
        w.U8(uint8_t(i));
        w.U32(c.match);
        w.U64(c.seat[1 - s]);
        w.U8(c.stage);                                    // after what a game without stages reads
        if (c.seat[s] == Self())
        {
            g.matchStage = c.stage;
            g.startPending = true;
            g.matchCab = i;
            g.match = c.match;
            g.opponent = c.seat[1 - s];
            g.matchStarted = g.pinFailed = g.notStartedSent = false;
        }
        else out.push_back({ c.seat[s], w.b });
    }
}

// The match at cabinet i is decided (winner 0: not known): the winner stays, the loser goes to the back of the queue
// and the next challenger sits down.
void FinishLocked(int i, std::vector<Out>& out)
{
    Cabinet& c = g.cab[i];
    c.state = Open;
    c.ready[0] = c.ready[1] = false;
    const int winSeat = c.winner ? SeatOf(c, c.winner) : -1;
    c.last = winSeat >= 0 ? Upper(NameOf(c.winner)) + " WON" : "MATCH OVER";
    if (winSeat >= 0)
    {
        c.streak = c.champion == c.winner ? uint8_t((std::min)(int(c.streak) + 1, 255)) : uint8_t(1);
        c.champion = c.winner;
    }
    std::fprintf(stderr, "[lounge] cabinet %s: match %u over, %s\n", CabinetName(i).c_str(), c.match, c.last.c_str());
    if (!c.queue.empty())
    {
        const int loseSeat = winSeat >= 0 ? 1 - winSeat : 1;     // no winner known: seat 2 rotates
        const uint64_t loser = c.seat[loseSeat];
        c.seat[loseSeat] = 0;
        if (loser) c.queue.push_back(loser);
        FillLocked(c);
    }
    else if (c.seat[0] && c.seat[1])
    {
        // nobody waits: the same two play again (AgainLocked)
        c.againMs = NowMs();
        c.againBothMs = 0;
        c.againSeat[0] = c.seat[0]; c.againSeat[1] = c.seat[1];
        c.last += kAgainMark;
    }
    (void)out;
}

// The match at cabinet i never started (a player's pinned search failed or was cancelled: kNeverStarted): the cabinet
// opens again as it was - both players seated, readiness reset, no rotation, no result. A seat whose player left the
// lounge meanwhile (seats of a match being played stay, UnseatLocked) is freed and filled from the queue.
void ReopenLocked(int i)
{
    Cabinet& c = g.cab[i];
    c.state = Open;
    c.ready[0] = c.ready[1] = false;
    c.winner = 0;
    c.reports = 0;
    c.firstReportMs = 0;
    CancelAgainLocked(c);
    for (int s = 0; s < 2; ++s)
        if (c.seat[s] && !MemberOf(c.seat[s])) c.seat[s] = 0;
    FillLocked(c);
    std::fprintf(stderr, "[lounge] cabinet %s: match %u never started - cabinet reopened, %016llX and %016llX still seated\n",
                 CabinetName(i).c_str(), c.match, (unsigned long long)c.seat[0], (unsigned long long)c.seat[1]);
}

void HostHandleLocked(uint64_t from, Msg type, Reader& r, std::vector<Out>& out)
{
    for (Member& m : g.members)
        if (m.peer == from) m.heardMs = NowMs();
    bool changed = false;
    switch (type)
    {
    case Hello:
    {
        const std::string name = Clean(r.Str(), profiles::kMaxName);
        if (!r.ok) return;
        if (!MemberOf(from))
        {
            if (int(g.members.size()) >= kMaxMembers)
            {
                Writer w(Closed);
                w.Str("The lounge is full.");
                out.push_back({ from, w.b });
                return;
            }
            g.members.push_back({ from, name.empty() ? std::string("PLAYER") : name, NowMs() });
            std::fprintf(stderr, "[lounge] %s (%016llX) joined, %zu here\n", name.c_str(), (unsigned long long)from, g.members.size());
            ChatLocked("LOUNGE", name + " joined.", out);
        }
        else std::fprintf(stderr, "[lounge] %s (%016llX) re-attached\n", NameOf(from).c_str(), (unsigned long long)from);
        changed = true;
        break;
    }
    case PoseMsg:
    {
        uint8_t wire[lounge_pose::WireSize];
        for (uint8_t& b : wire) b = r.U8();
        lounge_pose::Pose pose;
        if (!r.ok || !lounge_pose::Read(wire, sizeof(wire), pose)) return;
        for (Member& m : g.members)
            if (m.peer == from) { m.pose = pose; m.poseMs = NowMs(); g.posesDirty = true; }
        return;
    }
    case Ping:
        // a game this host timed out still pings: a snapshot without it makes it say Hello again
        if (!MemberOf(from)) out.push_back({ from, SnapshotLocked().b });
        return;
    case Bye:
    {
        const Member* m = MemberOf(from);
        if (!m) return;
        const std::string name = m->name;
        UnseatLocked(from);
        std::erase_if(g.members, [&](const Member& x) { return x.peer == from; });
        for (Cabinet& c : g.cab) FillLocked(c);
        ChatLocked("LOUNGE", name + " left.", out);
        changed = true;
        break;
    }
    case Chat:
    {
        const std::string text = Clean(r.Str(), kChatLength);
        if (!r.ok || text.empty() || !MemberOf(from)) return;
        ChatLocked(NameOf(from), text, out);
        return;
    }
    case Act:
    {
        const int i = r.U8();
        const uint8_t action = r.U8();
        if (!r.ok || i >= kCabinets || !MemberOf(from)) return;
        Cabinet& c = g.cab[i];
        const int seat = SeatOf(c, from);
        if (action == Sit && seat < 0 && std::find(c.queue.begin(), c.queue.end(), from) == c.queue.end())
        {
            UnseatLocked(from);                       // one cabinet at a time
            if (c.state == Open && !c.seat[0] && !c.seat[1]) c.stage = kStageRandom;   // a new pair: its own choice
            if (c.state == Open && !c.seat[0]) c.seat[0] = from;
            else if (c.state == Open && !c.seat[1]) c.seat[1] = from;
            else c.queue.push_back(from);
            c.ready[0] = c.ready[1] = false;
            changed = true;
        }
        else if (action == Leave)
        {
            UnseatLocked(from);
            FillLocked(c);
            changed = true;
        }
        else if (action == Ready && seat >= 0 && c.state == Open && c.seat[0] && c.seat[1])
        {
            c.ready[seat] = !c.ready[seat];
            if (c.ready[0] && c.ready[1]) StartLocked(i, out);
            changed = true;
        }
        else if ((action == StageNext || action == StagePrev) && seat >= 0 && c.state == Open)
        {
            // either seated player chooses; both ready up again, so nobody starts on a stage it did not see
            c.stage = StageStep(c.stage, action == StageNext ? 1 : -1);
            c.ready[0] = c.ready[1] = false;
            CancelAgainLocked(c);
            std::fprintf(stderr, "[lounge] cabinet %s: stage %s (%d), by %016llX\n", CabinetName(i).c_str(), StageText(c.stage),
                         c.stage == kStageRandom ? -1 : int(c.stage), (unsigned long long)from);
            changed = true;
        }
        break;
    }
    case Result:
    {
        const int i = r.U8();
        const uint32_t match = r.U32();
        const uint64_t winner = r.U64();
        if (!r.ok || i >= kCabinets) return;
        Cabinet& c = g.cab[i];
        if (c.state != Playing || c.match != match || SeatOf(c, from) < 0) return;   // late, duplicate or not a player
        if (winner == kNeverStarted)
        {
            // one report is enough: the other player may still wait in its search (the snapshot walks it back)
            ReopenLocked(i);
            changed = true;
            break;
        }
        if (!c.winner && SeatOf(c, winner) >= 0) c.winner = winner;
        if (++c.reports == 1) c.firstReportMs = NowMs();
        if (c.reports >= 2 || c.winner) FinishLocked(i, out);
        changed = true;
        break;
    }
    default:
        return;
    }
    if (changed) BroadcastLocked(SnapshotLocked(), out);
}

// ---- every member (under g_m)
void AddChatLocked(const std::string& name, const std::string& text)
{
    g.chat.push_back({ name, text });
    while (g.chat.size() > kChatKept) g.chat.pop_front();
    ++g.chatSerial;
    toast::Note note;
    note.title = Upper(name);
    note.lines = { text.size() > 40 ? text.substr(0, 40) : text };
    if (text.size() > 40) note.lines.push_back(text.substr(40));
    toast::Show(note, 6000);
}
void ChatLocked(const std::string& name, const std::string& text, std::vector<Out>& out)
{
    AddChatLocked(name, text);
    Writer w(ChatOut);
    w.Str(name);
    w.Str(text);
    BroadcastLocked(w, out);
}

bool ApplySnapshotLocked(Reader& r)
{
    std::vector<Member> members(r.U8());
    for (Member& m : members) { m.peer = r.U64(); m.name = Clean(r.Str(), profiles::kMaxName); }
    Cabinet cab[kCabinets];
    for (Cabinet& c : cab)
    {
        c.seat[0] = r.U64(); c.seat[1] = r.U64();
        const uint8_t ready = r.U8();
        c.ready[0] = ready & 1; c.ready[1] = (ready >> 1) & 1;
        c.state = r.U8();
        c.match = r.U32();
        c.last = Clean(r.Str(), 40);
        c.queue.resize(r.U8());
        for (uint64_t& q : c.queue) q = r.U64();
    }
    if (!r.ok) return false;
    if (r.at + kCabinets <= r.n)                          // a host without stages sends none: the game's draw
        for (Cabinet& c : cab) c.stage = r.U8();
    for (Member& m : members)                             // the poses are not in a snapshot: kept
        if (const Member* old = MemberOf(m.peer)) { m.pose = old->pose; m.poseMs = old->poseMs; }
    g.members = std::move(members);
    for (int i = 0; i < kCabinets; ++i) g.cab[i] = std::move(cab[i]);
    // the kept report is done with once its cabinet no longer plays that match
    if (g.resultCab >= 0 && (g.resultCab >= kCabinets || g.cab[g.resultCab].state != Playing || g.cab[g.resultCab].match != g.resultMatch))
        g.resultCab = -1;
    return true;
}

// A request to the host: handled here when this game hosts, else sent.
void Request(const Writer& w)
{
    std::vector<Out> out;
    {
        std::lock_guard l(g_m);
        if (g.phase != Phase::In) return;
        if (g.host)
        {
            Reader r(w.b.data() + 2, w.b.size() - 2);
            HostHandleLocked(Self(), Msg(w.b[1]), r, out);
        }
        else out.push_back({ g.hostPeer, w.b });
    }
    SendAll(out);
}

// ---- joining and leaving
std::vector<uint8_t> HelloBytes()
{
    Writer w(Hello);
    w.Str(Clean(profiles::Active().name, profiles::kMaxName));
    return w.b;
}

void PublishLocked()
{
    mm::SessionRecord r;
    r.id = g.recordId;
    r.hostPeer = Self();
    r.hostXuid = xlive::OnlineXuid();
    r.maxPublic = kMaxMembers;
    r.filledPublic = uint32_t(g.members.size());
    r.contexts.push_back({ kLoungeContext, kVersion });
    r.contexts.push_back({ kLobbyContext, uint32_t(g_lobby.load()) });
    // XSESSION_INFO: the session id (XNKID) and, in its XNADDR's abOnline (+0x20), the host's peer id, both
    // big-endian - a community server refuses a record whose info names another session or host and drops the
    // player (server/internal/record; MEASURED 2026-12-17 on the official server)
    for (int k = 0; k < 8; ++k) r.info[k] = uint8_t(r.id >> (56 - 8 * k));
    for (int k = 0; k < 8; ++k) r.info[0x20 + k] = uint8_t(r.hostPeer >> (56 - 8 * k));
    std::thread([r] { mm::Publish(r); }).detach();
}

void HostLocked()
{
    g.phase = Phase::In;
    g.host = true;
    g.hostPeer = Self();
    std::mt19937_64 rng{ std::random_device{}() };
    g.recordId = rng() | 1;
    g.members = { { Self(), Clean(profiles::Active().name, profiles::kMaxName), NowMs() } };
    for (Cabinet& c : g.cab) c = Cabinet{};
    PublishLocked();
    std::fprintf(stderr, "[lounge] hosting lounge %016llX (lobby %d)\n", (unsigned long long)g.recordId, g_lobby.load());
}

int LobbyOf(const mm::SessionRecord& record);

// Looks for a lounge of this game's lobby to join (a worker thread: listing may wait on Steam) - the fullest with
// room; none answering - this game hosts one.
void Search()
{
    if (g_searchRunning.exchange(true)) return;
    std::thread([] {
        XSocketStartTransport();
        std::vector<mm::SessionRecord> found;
        for (mm::SessionRecord& r : mm::List(32))
            if (IsLoungeRecord(r) && r.hostPeer != Self() && LobbyOf(r) == g_lobby.load()) found.push_back(std::move(r));
        std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
            const bool roomA = a.filledPublic < uint32_t(kMaxMembers), roomB = b.filledPublic < uint32_t(kMaxMembers);
            return roomA != roomB ? roomA : a.filledPublic > b.filledPublic;
        });
        std::vector<uint8_t> hello;
        uint64_t host = 0;
        {
            std::lock_guard l(g_m);
            if (g.phase == Phase::Searching)
            {
                for (const mm::SessionRecord& r : found)
                    if (std::find(g.tried.begin(), g.tried.end(), r.hostPeer) == g.tried.end()) { host = r.hostPeer; break; }
                if (host)
                {
                    g.phase = Phase::Joining;
                    g.hostPeer = host;
                    g.joinUntilMs = NowMs() + 5000;
                    g.nextHelloMs = NowMs() + kPingMs;
                    g.tried.push_back(host);
                    hello = HelloBytes();
                    std::fprintf(stderr, "[lounge] joining %016llX's lounge\n", (unsigned long long)host);
                }
                else HostLocked();
            }
        }
        if (host) XSocketSendLounge(host, hello.data(), hello.size());
        g_searchRunning = false;
    }).detach();
}

void Enter()
{
    {
        std::lock_guard l(g_m);
        if (g.phase != Phase::Off) return;
        g.phase = Phase::Searching;
        g.host = false;
        g.tried.clear();
        g.migrating = g.hostLeft = g.closePending = false;
        g.resultCab = -1;
        g.closedWhy.clear();
        g.members.clear();
        for (Cabinet& c : g.cab) c = Cabinet{};
    }
    std::fprintf(stderr, "[lounge] entering (lobby %d)\n", g_lobby.load());
    Search();
}

void LeaveLounge()
{
    std::vector<Out> out;
    uint64_t record = 0;
    {
        std::lock_guard l(g_m);
        if (g.phase == Phase::Off) return;
        if (g.host)
        {
            Writer w(Closed);
            w.Str("The lounge's host left.");
            BroadcastLocked(w, out);
            record = g.recordId;
            if (const std::shared_ptr<community::Client> server = net::Community()) server->ReportLounge(ServerStateLocked(true));
            g_said.state.clear();
            g_said.nextMs = g_said.againMs = 0;
        }
        else if (g.phase == Phase::In || g.phase == Phase::Joining)
            out.push_back({ g.hostPeer, Writer(Bye).b });
        g.phase = Phase::Off;
        g.host = false;
        g.migrating = g.hostLeft = g.closePending = false;
        g.resultCab = -1;
        g.members.clear();
        g.startPending = g.overPending = false;
    }
    g_walkActive.store(false);
    std::fprintf(stderr, "[lounge] left\n");
    ranked::EndLoungePlan("left the lounge");
    SendAll(out);
    if (record) std::thread([record] { mm::Remove(record); }).detach();
}

// ---- the page (main thread)
struct RowText { std::string label, value, help; bool visible = false; };
struct Ui
{
    std::string frame, candidate;
    bool arena = false;                                    // the page was opened from WORLD ARENA's lobby list (game mode 36)
    bool arenaReturn = false;                              // a match left the arena mode: the way back goes through it again
    int arenaTries = 0;                                    // Walk::ToLounge: A presses on the lounge's row
    int candidateFrames = 0;
    bool pageUp = false, drawn = false;
    int settle = 0, top = 0;
    RowText shown[kRows];
    uint16_t prev = 0, repeatKey = 0;
    int64_t repeatAt = 0;
    std::atomic<uint16_t> mask{ 0xFFFF };
    std::atomic<bool> quit{ false };                      // the player answered QUIT to AskQuit's window
    bool typing = false;
    bool grid = true, overlayInput = false;
    bool courtyardShown = false;                          // this stay in the lounge has opened the courtyard by itself
    // Walking: the speed goes up and down over a moment, and keeps its last heading while it runs out.
    float speed = 0, headingX = 0, headingZ = 1;
    bool runLock = false;                                 // the left stick's click: run until the stick is let go
    // The emote wheel (lounge_anim.h kEmotes): open, opened by the pad's trigger (its release plays), the slice under
    // the stick (-1 none) and the page.
    bool wheel = false, wheelPad = false, wheelHeld = false;
    int wheelSel = -1, wheelPage = 0;
    int wheelKind = 0;                                    // 0 the emotes, 1 the quick chat lines (lounge_view::kPhrases)
    // Chat typed in the lounge itself: the line so far (UTF-8), and which keys were down on the last frame.
    bool chatting = false;
    std::string draft;
    bool chatHeld[256] = {};
    int64_t eraseAt = 0;                                  // Backspace held: when it erases again
    uint32_t digits = 0;                                  // keys 1..8, held
    bool fighterMenu = false;                             // the fighter menu (lounge_fighters.h) and its cursor
    int pause = 0, pauseSel = 0;                          // the pause menu (lounge_view::View::pauseMenu) and its cursor
    int fighterSel = 0;
    int fighterOutfit = 0;                                // the outfit of the fighter under the cursor, 0 its first costume
    lounge_fighters::OutfitNames outfits;                 // every fighter's outfits, read when the menu opens
    uint32_t fighterBefore = 0;                           // the fighter to go back to when the menu is cancelled
    uint64_t fighterHave = 1;                             // the entries with a model on this PC, read when the menu opens
    bool watchMenu = false, watchFull = false;            // the big screen's list of matches; its picture over the whole view
    int watchSel = -1;                                    // the list's cursor: a cabinet, -1 stop watching
    std::pair<int, bool> fightShown{ -1, false };         // this game's match as last given to lounge_spectate
    uint32_t fighterSeen = 0;                             // and again when another is built (lounge_avatar_build.h)
    int selected = 0, seatCab = -1, seatSlot = -1;
    int64_t viewTickMs = 0;
    uint32_t keys = 0;
    lounge_view::Local local;
    uint32_t levelSerial = 0;                             // the level `local` stands in (lounge_level.h): a new one respawns
    bool devKey = false;                                  // F3 held (the metrics overlay toggles on its press)
    // the page's menu stays inactive after a window of ours closed over it (it waits for an answer of its own
    // window - MEASURED 2026-10-24: no cursor moves after LOUNGE CHAT): shown again, it takes input again
    std::atomic<bool> reshow{ false };
    // the walk to a match and back
    Walk walk = Walk::None;
    int64_t nextPulseMs = 0, walkUntilMs = 0, frameSinceMs = 0;
    int resultSteps = 0;                                  // Walk::Back on the result menu: DOWN presses made blind (> kReturnToMenuPlace: A sent)
    bool resultCursorSeen = false;                        // the result menu's cursor was read: no blind presses then
    int searchPresses = 0;                                // Walk::Searching: A presses made on BEGIN SEARCH (capped)
    int abortPresses = 0;                                 // Walk::Abort: presses made (the log's count)
    int abortLogged = 0;                                  // Walk::Abort: its waits, logged once each (1 datagrams, 2 join, 4 slower, 8 stopped)
    int abortStep = 0;                                    // Walk::Abort in the practice fight: 0 START next, 1 its box's A next
    bool abortReport = false;                             // Walk::Abort: its kNeverStarted report is due once past its guards
    std::string abortRaw;                                 // Walk::Abort: the RAW report and the pin's searches since abortRawSinceMs
    int abortSearches = 0;
    int64_t abortRawSinceMs = 0;
    bool pendingPageLogged = false;                       // BEGIN SEARCH's page during a pending pinned join: logged once a match
    // InMatch / Abort: since when the RAW report has named a page with no window and no pinned join search out (0: not)
    int64_t offSinceMs = 0;
    Walk lastWalk = Walk::None;                           // the walk as the last frame left it (its end ends the pin)
    int64_t nextPingMs = 0, nextSnapshotMs = 0, nextPublishMs = 0;
    int64_t nextPosesMs = 0, nextPosesAllMs = 0;          // the host: Poses to everyone
    // The same fighters again (PicksFrame): the cells the player's picks were made on in the last character select
    // of a cabinet match are chosen again in the next one by the port's presses, unless the player turned that off
    // to pick anew (R / BACK in the lounge).
    bool keepFighters = true;
    int pick[2] = { -1, -1 };                             // the remembered cells (character select's grid)
    int pickCount = 0;                                    // how many picks that select took (1 SOLO, 2 TAG; 0: none remembered)
    int picksSeen = 0;                                    // the picks made in the select running now
    int pickPresses = 0;                                  // presses made in it for the remembered fighters (capped)
    int64_t pickPressAt = 0;
    uint32_t pickState = ~0u;                             // the cursor's state as last logged
    bool pickDone = false;                                // its remembered picks were all made (logged once)
    bool pickReplay = false;                              // this match's select picks the remembered fighters (decided at its start)
    uint64_t lastOpponent = 0;                            // of this game's last cabinet match (0: none, or it left the cabinet)
    int64_t nextPoseMs = 0, poseSentMs = 0;               // this game's own Pose to the host
    lounge_pose::Pose poseSent;
} ui;

// Where B leads from the page: the arena's lobby list when it opened from there, else the ONLINE MODE menu.
const char* LeaveFrame() { return ui.arena ? kArenaLobbies : kOnlineMenu; }

std::string Two(int i) { return std::string(i < 10 ? "0" : "") + std::to_string(i); }

uint16_t Pressed()
{
    const uint16_t now = lounge_view::Available() && ui.walk == Walk::None ? HostPhysicalControllerButtons() : HostControllerButtons();
    uint16_t pressed = now & ~ui.prev;
    const uint16_t dirs = now & (kUp | kDown);
    const int64_t t = NowMs();
    if (dirs && dirs == ui.repeatKey && t >= ui.repeatAt) { pressed |= dirs; ui.repeatAt = t + 90; }
    else if (dirs != ui.repeatKey) { ui.repeatKey = dirs; ui.repeatAt = t + 400; }
    ui.prev = now;
    return pressed;
}

constexpr int kEntries = 1 + kCabinets;                   // LOUNGE CHAT, then the cabinets

RowText TextOf(int entry)
{
    RowText r;
    r.visible = true;
    std::lock_guard l(g_m);
    if (entry == 0)
    {
        r.label = "LOUNGE CHAT";
        switch (g.phase)
        {
        case Phase::Off: r.value = "CLOSED"; break;
        case Phase::Searching:
        case Phase::Joining: r.value = "SEARCHING..."; break;
        case Phase::In:
            r.value = std::to_string(g.members.size()) + (g.members.size() == 1 ? " PLAYER" : " PLAYERS") + (g.host ? " (HOST)" : "");
            break;
        }
        if (g.phase == Phase::Off && !g.closedWhy.empty()) r.help = g.closedWhy + " A: open the lounge again.";
        else if (!g.chat.empty()) r.help = Clean(g.chat.back().name + ": " + g.chat.back().text, 44);
        else r.help = "A: say something to everyone in the lounge.";
        return r;
    }
    const int i = entry - 1;
    const Cabinet& c = g.cab[i];
    r.label = "CABINET " + CabinetName(i);
    const int seated = int(c.seat[0] != 0) + int(c.seat[1] != 0);
    const int mine = SeatOf(c, Self());
    const bool queued = std::find(c.queue.begin(), c.queue.end(), Self()) != c.queue.end();
    if (c.state == Playing) r.value = "PLAYING";
    else if (seated == 0) r.value = "OPEN";
    else if (seated == 1) r.value = "WAITING 1/2";
    else r.value = "READY " + std::to_string(int(c.ready[0]) + int(c.ready[1])) + "/2";
    if (!c.queue.empty()) r.value += "  +" + std::to_string(c.queue.size());
    std::string help;
    if (seated)
        help = Upper(c.seat[0] ? NameOf(c.seat[0]) : std::string("-")) + " VS " + Upper(c.seat[1] ? NameOf(c.seat[1]) : std::string("-")) + ". ";
    if (mine >= 0 && c.state == Open)
        help += seated == 2 ? (c.ready[mine] ? "Ready! X: leave." : "A: ready  X: leave.") : "Waiting for a challenger. X: leave.";
    else if (queued)
    {
        const size_t at = size_t(std::find(c.queue.begin(), c.queue.end(), Self()) - c.queue.begin());
        help += "You are #" + std::to_string(at + 1) + " in line. X: leave.";
    }
    else if (mine < 0)
        help += c.state == Open && seated < 2 ? "A: sit down." : "A: join the queue.";
    if (!c.last.empty() && help.size() < 30) help += " Last: " + c.last + ".";
    r.help = Clean(help, 60);
    return r;
}

void DrawPage(PPCContext& ctx, uint8_t* base, bool force)
{
    for (int k = 0; k < kRows; ++k)
    {
        const int at = ui.top + k;
        const RowText want = at < kEntries ? TextOf(at) : RowText{};
        RowText& was = ui.shown[k];
        const std::string row = "MenuItemOnlineLng" + Two(k + 1);
        if (force || want.visible != was.visible)
        {
            menu_host::SetVisible(ctx, base, row, want.visible);
            menu_host::SetFocusable(ctx, base, row, want.visible);
            menu_host::SetVisible(ctx, base, "SelectValueOnlineLng" + Two(k + 1), want.visible);
        }
        if (force || want.label != was.label) menu_host::SetText(ctx, base, row, want.label.empty() ? " " : want.label);
        if (force || want.value != was.value) menu_host::SetText(ctx, base, "SelectValueOnlineLng" + Two(k + 1), want.value);
        if (force || want.help != was.help) menu_host::SetText(ctx, base, "StaticOnlineLng00" + std::to_string(k + 1), want.help);
        was = want;
    }
    menu_host::MovieVisible(ctx, base, "yajirushi_up", ui.top > 0);
    menu_host::MovieVisible(ctx, base, "yajirushi_down", ui.top + kRows < kEntries);
    ui.drawn = true;
}

void TypeChat()
{
    SysUiKeyboard kb;
    kb.title = "LOUNGE CHAT";
    kb.description = "Everyone in the lounge sees it.";
    kb.maxLength = kChatLength;
    ui.typing = true;
    kb.done = [](bool ok, const std::string& text) {
        ui.typing = false;
        ui.reshow = true;
        const std::string clean = Clean(text, kChatLength);
        if (!ok || clean.empty()) return;
        Writer w(Chat);
        w.Str(clean);
        Request(w);
    };
    if (!SysUiShowKeyboard(std::move(kb))) ui.typing = false;
}

// The presenter reads copies only; requests and guest menu calls stay on the game thread.
lounge_view::View LoungeView()
{
    lounge_view::View view;
    view.visible = ui.pageUp && ui.walk == Walk::None && !ui.typing && !SysUiBoxBusy();
    view.grid = ui.grid;
    view.selected = ui.selected;
    view.fighterMenu = ui.fighterMenu;
    view.pauseMenu = ui.pause; view.pauseSel = ui.pauseSel;
    if (ui.pause) { view.musicVolume = display_settings::GetLoungeMusicVolume(); view.musicFile = lounge_music::Wanted(); }
    view.wheel = ui.wheel; view.wheelSel = ui.wheelSel; view.wheelPage = ui.wheelPage; view.wheelKind = ui.wheelKind;
    view.chatting = ui.chatting; view.draft = ui.draft;
    view.fighterSel = ui.fighterSel;
    view.fighterHave = ui.fighterHave;
    if (ui.fighterMenu)
    {
        using Build = lounge_avatar_build::Phase;
        const auto& progress = lounge_avatar_build::progress;
        const Build phase = progress.phase.load();
        if (phase == Build::Scanning) view.fighterNote = "Reading the fighters from your game files: " + std::to_string(progress.percent.load()) + "%";
        else if (phase == Build::Building && progress.built.load() < progress.total.load())
            view.fighterNote = "Building the fighters: " + std::to_string(progress.built.load()) + " of " + std::to_string(progress.total.load()) + ". You can choose each one as soon as it lights up.";
        else if (phase == Build::Failed) view.fighterNote = "The fighters could not be built from your game files. %LOCALAPPDATA%\\TTT2Recomp\\log.txt says why.";
        view.fighterOutfit = ui.fighterOutfit;
        view.fighterOutfits = ui.outfits.Count(ui.fighterSel);
        view.fighterOutfitName = ui.fighterSel == 0 ? "-" : ui.fighterOutfit > view.fighterOutfits ? "OUTFIT " + std::to_string(ui.fighterOutfit)
            : ui.outfits.Name(ui.fighterSel, ui.fighterOutfit);
        // the outfit under the cursor has no model yet: the avatar shows in its first costume meanwhile
        if (ui.fighterOutfit && ((ui.fighterHave >> ui.fighterSel) & 1) && phase != Build::Failed)
        {
            const auto outfit = lounge_avatar_build::StateOf(lounge_fighters::WithOutfit(lounge_fighters::CodeOf(ui.fighterSel), ui.fighterOutfit));
            if (outfit == lounge_avatar_build::OutfitState::Waiting)
                view.fighterNote = phase == Build::Scanning ? "Building this outfit... (reading your game files: " + std::to_string(progress.percent.load()) + "%)" : "Building this outfit...";
            else if (outfit == lounge_avatar_build::OutfitState::Failed) view.fighterNote = "This outfit could not be built: the first costume is shown.";
        }
    }
    view.fighter = lounge_fighters::EntryOf(ui.fighterMenu ? ui.fighterBefore : lounge_view::state::fighter.load());
    view.local = ui.local;
    // the native renderer draws the courtyard and the avatar itself (lounge_view.h View::native)
    view.native = lounge_view::state::nativeReady.load() && lounge_level::Active().native;
    if (view.native)
    {
        view.local = {};
        if (!ui.grid)
        {
            view.nearCabinet = lounge_view::NearestCabinet(ui.local.position);
            if (view.nearCabinet < 0 && ui.local.bench < 0) view.nearBench = lounge_view::NearestBench(ui.local.position);
            view.nearPool = view.nearCabinet < 0 && view.nearBench < 0 && ui.local.bench < 0 && ui.local.pool < 0 && !ui.local.seated &&
                lounge_view::NearPool(lounge_view::PoolOf(lounge_level::Active()), ui.local.position);
            view.nearScreen = view.nearCabinet < 0 && view.nearBench < 0 && !view.nearPool && ui.local.bench < 0 && ui.local.pool < 0 && !ui.local.seated &&
                              lounge_view::NearScreen(ui.local.position);
        }
    }
    view.watching = lounge_spectate::Watching();
    view.watch = lounge_spectate::Status();
    view.watchMenu = ui.watchMenu; view.watchSel = ui.watchSel;
    view.watchFull = ui.watchFull && view.watch == lounge_spectate::Phase::Live;
    std::lock_guard l(g_m);
    view.connected = g.phase == Phase::In;
    view.host = g.host;
    view.members = int(g.members.size());
    view.connection = view.connected ? "SHARED CABINETS" : g.phase == Phase::Off ?
        (g.closedWhy.empty() ? "CLOSED / ENTER TO REJOIN" : g.closedWhy + " / ENTER TO REJOIN") : "SEARCHING FOR LOUNGE...";
    if (!g.chat.empty()) view.chat = g.chat.back().name + ": " + g.chat.back().text;
    for (size_t i = 0, n = (std::min)(g.chat.size(), view.chatLog.size()); i < n; ++i)
    {
        const auto& line = g.chat[g.chat.size() - n + i];
        view.chatLog[i] = line.name + ": " + line.text;
    }
    for (int i = 0; i < kCabinets; ++i)
    {
        const Cabinet& c = g.cab[i];
        auto& card = view.cards[i];
        const int seated = int(c.seat[0] != 0) + int(c.seat[1] != 0);
        card.status = lounge_view::Status(c.state == Playing, seated, c.ready[0], c.ready[1]);
        for (int s = 0; s < 2; ++s) { card.players[s] = c.seat[s] ? NameOf(c.seat[s]) : ""; card.ready[s] = c.ready[s]; }
        card.mine = SeatOf(c, Self());
        card.queue = int(c.queue.size());
        card.last = c.last;
        card.stage = StageText(c.stage);
        for (size_t q = 0; q < c.queue.size(); ++q)
        {
            if (q < 3) card.next[q] = NameOf(c.queue[q]);
            if (c.queue[q] == Self()) card.queued = int(q + 1);
        }
    }
    return view;
}

void CabinetAction(int i, bool leave, bool queueOnly = false)
{
    if (i < 0 || i >= kCabinets) return;
    uint8_t action;
    {
        std::lock_guard l(g_m);
        if (g.phase != Phase::In) return;
        // An active participant cannot acquire a second cabinet through the new grid.
        for (const Cabinet& c : g.cab)
            if (c.state == Playing && SeatOf(c, Self()) >= 0) return;
        const int mine = SeatOf(g.cab[i], Self());
        if (queueOnly && mine >= 0) return;
        action = leave ? Leave : mine >= 0 ? Ready : Sit;
    }
    Writer w(Act);
    w.U8(uint8_t(i)); w.U8(action);
    Request(w);
}

// The stage of the cabinet this player sits at: the next one / the one before (a request to the host).
void CabinetStage(int step)
{
    int at = -1;
    {
        std::lock_guard l(g_m);
        if (g.phase != Phase::In) return;
        for (int i = 0; i < kCabinets; ++i)
            if (g.cab[i].state == Open && SeatOf(g.cab[i], Self()) >= 0) at = i;
    }
    if (at < 0) return;
    Writer w(Act);
    w.U8(uint8_t(at)); w.U8(step > 0 ? StageNext : StagePrev);
    Request(w);
}

// START (the keyboard's Esc) is the one way out of the lounge: B does not leave, so a press too many while closing a
// menu or leaving a cabinet cannot drop the player out. The drawn lounge opens its pause menu (ViewFrame); this window
// is for the page without it. Either way PageFrame takes the answer (ui.quit).
void AskQuit(PPCContext& ctx, uint8_t* base)
{
    SysUiMessageBox box;
    box.text = "Quit the lounge?";
    box.buttons = { "QUIT", "STAY" };
    box.active = 1;
    box.cancel = 1;
    box.done = [](int choice) { if (choice == 0) ui.quit = true; };
    if (SysUiShowMessageBox(std::move(box))) menu_host::PlaySound(ctx, base, menu_host::SoundDecide);
}

void ViewFrame(PPCContext& ctx, uint8_t* base, uint16_t pressed, bool idle)
{
    enum : uint32_t { UpKey=1, DownKey=2, LeftKey=4, RightKey=8, AcceptKey=16, BackKey=32,
        TabKey=64, LeaveKey=128, ChatKey=256, InteractKey=512, QueueKey=1024, EmoteKey=2048, FighterKey=4096, KeepKey=8192,
        StageNextKey=16384, StagePrevKey=32768 };
    DWORD pid = 0;
    if (HWND front = GetForegroundWindow()) GetWindowThreadProcessId(front, &pid);
    // TTT2_LOUNGE_PAD_ONLY=1 (tests with several games on one PC): the lounge listens to the pad without the focus,
    // and never to the keyboard, which is another window's
    static const bool padOnly = [] { const char* e = std::getenv("TTT2_LOUNGE_PAD_ONLY"); return e && *e == '1'; }();
    const bool focused = padOnly || pid == GetCurrentProcessId();
    {
        // which window has the focus when it is not the game's, logged when it changes: the lounge ignores the pad and
        // the keys then, and the log says whose window it was
        static DWORD was = ~0u;
        const DWORD other = pid == GetCurrentProcessId() ? 0 : pid;
        if (other != was)
        {
            char title[96] = {}, cls[64] = {};
            if (HWND front = GetForegroundWindow()) { GetWindowTextA(front, title, sizeof(title)); GetClassNameA(front, cls, sizeof(cls)); }
            if (other) std::fprintf(stderr, "[lounge] focus lost to process %lu (window class \"%s\", title \"%s\")\n", other, cls, title);
            else if (was != ~0u) std::fprintf(stderr, "[lounge] focus back\n");
        }
        was = other;
    }
    auto down = [&](int key) { return focused && !padOnly && (GetAsyncKeyState(key) & 0x8000) != 0; };
    const int vk[] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT, VK_RETURN, VK_ESCAPE, VK_TAB, 'X', 'C', 'E', 'Q', 'G', 'F', 'R', 'M', 'N'};
    uint32_t held = 0;
    for (int i = 0; i < 16; ++i) if (down(vk[i])) held |= 1u << i;
    const uint32_t hit = ui.overlayInput ? held & ~ui.keys : 0;
    ui.keys = held;
    const bool devKey = down(VK_F3);
    if (devKey && !ui.devKey) lounge_view::state::devOverlay = !lounge_view::state::devOverlay.load();
    ui.devKey = devKey;
    // a level was loaded or dropped (the native renderer came up, or fell back): stand at its spawn
    if (const auto& level = lounge_level::Active(); level.serial != ui.levelSerial)
    {
        ui.levelSerial = level.serial;
        ui.local = {};
        ui.local.position = level.spawn.position;
        ui.local.yaw = ui.local.cameraYaw = level.spawn.yaw;
        ui.seatCab = ui.seatSlot = -1;
        // TTT2_LOUNGE_AT="x,z,yaw" (tests): stand there in place of the spawn (yaw in degrees, 0 = +Z)
        if (const char* at = std::getenv("TTT2_LOUNGE_AT"))
        {
            float x = 0, z = 0, yaw = 0;
            if (std::sscanf(at, "%f,%f,%f", &x, &z, &yaw) >= 2)
            {
                float ground = 0;
                ui.local.position = { x, lounge_level::GroundHeight(level, x, z, level.stepUp + 2, ground) ? ground : 0, z };
                ui.local.yaw = ui.local.cameraYaw = yaw * 3.14159265f / 180;
            }
        }
    }
    const int64_t now = NowMs();
    const float dt = ui.viewTickMs ? float(now - ui.viewTickMs) / 1000.0f : 0;
    ui.viewTickMs = now;
    if (!ui.overlayInput) pressed = 0;
    // The pad works without the focus, as it does in the rest of the game (the keyboard does not: `down` above). A
    // lounge that asked for the focus ignored the pad after the player had clicked or typed in another window.
    ui.overlayInput = idle;
    ui.mask = idle ? 0 : uint16_t(0xFFFF);
    if (!idle) return;
    auto view = LoungeView();
    // into the lounge: straight to the courtyard when it is drawn (the cabinet list is one button away)
    // (once per stay, as soon as both the lounge and the courtyard's renderer are there)
    if (!view.connected) ui.courtyardShown = false;
    else if (view.native && !ui.courtyardShown) { ui.grid = false; ui.courtyardShown = true; }
    int seatCab = -1, seatSlot = -1;
    for (int i = 0; i < kCabinets; ++i)
        if (view.cards[i].mine >= 0) { seatCab = i; seatSlot = view.cards[i].mine; break; }
    if (seatCab >= 0)
    {
        ui.local.bench = -1;
        ui.local.pool = -1;
        ui.local.position = lounge_view::SeatPosition(seatCab, seatSlot);
        ui.local.yaw = lounge_view::CabinetFacing(seatCab) + lounge_view::Pi;
    }
    else if (ui.seatCab >= 0)
    {
        ui.local.position = lounge_view::StandUp(ui.local.position, lounge_view::CabinetFacing(ui.seatCab),
            lounge_level::Active().seatStandOff);
    }
    if (seatCab < 0) ui.lastOpponent = 0;                 // off the cabinet: the next match there picks anew
    ui.seatCab = seatCab; ui.seatSlot = seatSlot;
    ui.local.seated = seatCab >= 0;
    const bool back = (hit & BackKey) || (pressed & kB);
    // The fighter menu takes every press while it is open. The fighter under the cursor is shown at once; Back
    // returns to the one before, Accept keeps it (saved by the page's frame). Local only: nothing is sent.
    if (ui.fighterMenu)
    {
        // the fighter under the cursor in the outfit chosen for it
        const auto worn = [] { return lounge_fighters::WithOutfit(lounge_fighters::CodeOf(ui.fighterSel), ui.fighterOutfit); };
        if (const uint32_t built = lounge_avatar_build::progress.changed.load(); built != ui.fighterSeen)
        {
            ui.fighterSeen = built;
            ui.fighterHave = lounge_fighters::Installed();
            if (!ui.outfits.loaded) lounge_fighters::ReadOutfits(ui.outfits);      // the builder has written the names since
            if ((ui.fighterHave >> ui.fighterSel) & 1) lounge_view::state::fighter = worn();
        }
        const int dx = int(bool((hit & RightKey) || (pressed & 0x0008))) - int(bool((hit & LeftKey) || (pressed & 0x0004)));
        const int dy = int(bool((hit & DownKey) || (pressed & kDown))) - int(bool((hit & UpKey) || (pressed & kUp)));
        const int next = lounge_fighters::Select(ui.fighterSel, dx, dy);
        if (next != ui.fighterSel)
        {
            ui.fighterSel = next;
            ui.fighterOutfit = 0;                         // another fighter starts in its first costume
            if ((ui.fighterHave >> next) & 1) lounge_view::state::fighter = worn();
        }
        // LB / RB, Q / E: the outfit before and the next one, round past the first costume
        const int turn = int(bool((hit & InteractKey) || (pressed & 0x0200))) - int(bool((hit & QueueKey) || (pressed & 0x0100)));
        if (const int outfits = ui.outfits.Count(ui.fighterSel); turn && outfits > 0)
        {
            ui.fighterOutfit = (((std::min)(ui.fighterOutfit, outfits) + turn) % (outfits + 1) + outfits + 1) % (outfits + 1);
            if ((ui.fighterHave >> ui.fighterSel) & 1) lounge_view::state::fighter = worn();
        }
        if (back)
        {
            lounge_view::state::fighter = ui.fighterBefore;
            ui.fighterMenu = false;
        }
        else if (((hit & AcceptKey) || (pressed & kA)) && ((ui.fighterHave >> ui.fighterSel) & 1))
        {
            lounge_view::state::fighter = worn();
            lounge_view::state::fighterChosen = true;
            ui.fighterMenu = false;
        }
        lounge_view::state::fighterMenu = ui.fighterMenu;
        return;
    }
    // The pause menu (START / Esc) takes every press while it is open. RESUME / RESPAWN (back to where the lounge is
    // entered, for a player who is stuck) / SETTINGS / QUIT THE LOUNGE, and in
    // SETTINGS the lounge music's volume: left and right change it in steps of 5, heard and saved at once.
    if (ui.pause)
    {
        const int rows = ui.pause == 1 ? 4 : 2;
        const int dx = int(bool((hit & RightKey) || (pressed & 0x0008))) - int(bool((hit & LeftKey) || (pressed & 0x0004)));
        const int dy = int(bool((hit & DownKey) || (pressed & kDown))) - int(bool((hit & UpKey) || (pressed & kUp)));
        const bool ok = (hit & AcceptKey) || (pressed & kA);
        if (dy) { ui.pauseSel = (ui.pauseSel + dy + rows) % rows; menu_host::PlaySound(ctx, base, menu_host::SoundCursor); }
        if (back || (pressed & kStart))
        {
            menu_host::PlaySound(ctx, base, menu_host::SoundCancel);
            if (ui.pause == 2 && !(pressed & kStart)) { ui.pause = 1; ui.pauseSel = 2; }
            else ui.pause = 0;
        }
        else if (ui.pause == 1 && ok)
        {
            menu_host::PlaySound(ctx, base, menu_host::SoundDecide);
            if (ui.pauseSel == 2) { ui.pause = 2; ui.pauseSel = 0; }
            else
            {
                if (ui.pauseSel == 1 && seatCab < 0)      // not from a cabinet's seat: X leaves that first
                {
                    const auto& spawn = lounge_level::Active().spawn;
                    ui.local.bench = ui.local.pool = -1;
                    ui.local.position = spawn.position;
                    ui.local.yaw = ui.local.cameraYaw = spawn.yaw;
                    ui.local.emote = 0;
                    ui.speed = 0;
                }
                if (ui.pauseSel == 3) ui.quit = true;
                ui.pause = 0;
            }
        }
        else if (ui.pause == 2 && ui.pauseSel == 1 && ok)
        {
            menu_host::PlaySound(ctx, base, menu_host::SoundDecide);
            ui.pause = 1; ui.pauseSel = 2;
        }
        else if (ui.pause == 2 && ui.pauseSel == 0 && dx)
        {
            const int volume = std::clamp(display_settings::GetLoungeMusicVolume() + dx * 5, 0, 100);
            display_settings::SetLoungeMusicVolume(volume);
            lounge_music::SetVolume(volume);
            menu_host::PlaySound(ctx, base, menu_host::SoundCursor);
        }
        return;
    }
    // A chat line is typed in the lounge itself: every key goes to the line. Enter sends it (the host's limits apply
    // as before), Esc drops it.
    if (ui.chatting)
    {
        if (!view.connected) { ui.chatting = false; return; }
        bool send = false, drop = false;
        const bool shift = down(VK_SHIFT);
        for (int vk = 8; vk < 256; ++vk)
        {
            const bool now = down(vk), fresh = now && !ui.chatHeld[vk];
            ui.chatHeld[vk] = now;
            if (vk == VK_BACK && now && (fresh || NowMs() >= ui.eraseAt))
            {
                ui.eraseAt = NowMs() + (fresh ? 420 : 45);
                while (!ui.draft.empty() && (uint8_t(ui.draft.back()) & 0xC0) == 0x80) ui.draft.pop_back();   // a whole character
                if (!ui.draft.empty()) ui.draft.pop_back();
                continue;
            }
            if (!fresh) continue;
            if (vk == VK_RETURN) { send = true; continue; }
            if (vk == VK_ESCAPE) { drop = true; continue; }
            if (vk < 0x20 || (vk >= VK_LSHIFT && vk <= VK_RMENU) || down(VK_CONTROL) != down(VK_MENU)) continue;
            // the key as the player's keyboard layout types it
            BYTE state[256] = {};
            if (shift) state[VK_SHIFT] = 0x80;
            if (down(VK_CONTROL) && down(VK_MENU)) state[VK_CONTROL] = state[VK_MENU] = 0x80;   // AltGr
            if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 1;
            wchar_t typed[4] = {};
            const int count = ToUnicode(UINT(vk), MapVirtualKeyW(UINT(vk), MAPVK_VK_TO_VSC), state, typed, 4, 0);
            for (int i = 0; i < count; ++i)
            {
                const unsigned c = typed[i];
                if (c < 0x20 || c == 0x7F || (c >= 0xD800 && c <= 0xDFFF)) continue;
                char utf8[3]; int bytes = 0;
                if (c < 0x80) utf8[bytes++] = char(c);
                else if (c < 0x800) { utf8[bytes++] = char(0xC0 | (c >> 6)); utf8[bytes++] = char(0x80 | (c & 0x3F)); }
                else { utf8[bytes++] = char(0xE0 | (c >> 12)); utf8[bytes++] = char(0x80 | ((c >> 6) & 0x3F)); utf8[bytes++] = char(0x80 | (c & 0x3F)); }
                if (ui.draft.size() + size_t(bytes) <= kChatLength) ui.draft.append(utf8, size_t(bytes));
            }
        }
        if (send || drop)
        {
            const std::string clean = Clean(ui.draft, kChatLength);
            if (send && !clean.empty())
            {
                Writer w(Chat);
                w.Str(clean);
                Request(w);
            }
            ui.chatting = false;
            ui.draft.clear();
            ui.keys = ~0u;                                // the keys that ended it are not presses of the lounge's own
        }
        return;
    }
    // A match over the whole view: A / B / Esc go back, chat goes on working, nothing else does. It also ends with
    // the picture (the match is over, or its video stopped).
    if (ui.watchFull && !view.watchFull) ui.watchFull = false;
    if (ui.watchFull && !ui.wheel && !(hit & ChatKey) && !(pressed & 0x0200))
    {
        if (back || (hit & (AcceptKey | InteractKey)) || (pressed & kA)) ui.watchFull = false;
        return;
    }
    // The big screen's list takes every press while it is open.
    if (ui.watchMenu)
    {
        const std::vector<int> list = lounge_view::LiveMatches(view.cards, view.watching >= 0);
        if (back || !view.connected || ui.grid) { ui.watchMenu = false; return; }
        if (list.empty()) { ui.watchSel = -1; return; }
        const auto it = std::find(list.begin(), list.end(), ui.watchSel);
        const bool there = it != list.end();              // its match may have ended: a press meant for it chooses nothing
        const int dy = int(bool((hit & DownKey) || (pressed & kDown))) - int(bool((hit & UpKey) || (pressed & kUp)));
        const int count = int(list.size());
        ui.watchSel = list[size_t(((there ? int(it - list.begin()) : 0) + dy + count) % count)];
        if (there && ((hit & (AcceptKey | InteractKey)) || (pressed & kA)))
        {
            if (ui.watchSel < 0) lounge_spectate::StopWatching();
            else if (ui.watchSel != view.watching) lounge_spectate::Watch(ui.watchSel);
            ui.watchMenu = false;
        }
        return;
    }
    // The emote wheel takes every press while it is open. Pad: hold the left trigger, point the left stick at a
    // slice, let the trigger go. Keyboard: G opens it, 1..8 play a slice, Left / Right choose and Enter (or G again)
    // plays. LB / RB or Up / Down turn the page. Back closes it.
    float stickX = 0, stickY = 0, leftTrigger = 0, rightTrigger = 0;
    HostControllerAnalog(stickX, stickY, leftTrigger, rightTrigger);
    {
        const bool held = leftTrigger > .4f, opened = held && !ui.wheelHeld;
        ui.wheelHeld = held;
        uint32_t digits = 0;
        for (int i = 0; i < lounge_anim::WheelSlices; ++i) if (down('1' + i)) digits |= 1u << i;
        const uint32_t digitHit = digits & ~ui.digits;
        ui.digits = digits;
        const bool standing = view.connected && !ui.grid && seatCab < 0 && ui.local.bench < 0 && ui.local.pool < 0;
        if (ui.wheel && (ui.wheelKind == 0 ? !standing : !view.connected)) ui.wheel = false;
        if (ui.wheel)
        {
            bool play = false, close = back;
            if (std::hypot(stickX, stickY) > .55f)
            {
                const float slice = 6.2831853f / lounge_anim::WheelSlices;
                const int at = int(std::floor(std::atan2(stickX, stickY) / slice + .5f));     // 0 at the top, clockwise
                ui.wheelSel = (at % lounge_anim::WheelSlices + lounge_anim::WheelSlices) % lounge_anim::WheelSlices;
            }
            if (const int turn = int(bool(hit & RightKey)) - int(bool(hit & LeftKey)))
                ui.wheelSel = ui.wheelSel < 0 ? 0 : (ui.wheelSel + turn + lounge_anim::WheelSlices) % lounge_anim::WheelSlices;
            if (ui.wheelKind == 1)
            {
                // the quick chat lines: RB again closes, Y opens the keyboard panel for a line of the player's own
                if (pressed & 0x0200) close = true;
                if (pressed & 0x8000) { ui.wheel = false; TypeChat(); return; }
            }
            else if (pressed & 0x8000) { ui.wheelKind = 1; ui.wheelPad = false; ui.wheelSel = -1; return; }   // Y: the quick chat lines
            else if (const int page = int(bool((hit & DownKey) || (pressed & 0x0200))) - int(bool((hit & UpKey) || (pressed & 0x0100))))
                ui.wheelPage = (ui.wheelPage + page + lounge_anim::WheelPages) % lounge_anim::WheelPages;
            for (int i = 0; i < lounge_anim::WheelSlices; ++i) if (digitHit & (1u << i)) { ui.wheelSel = i; play = true; }
            if ((hit & (AcceptKey | InteractKey | EmoteKey)) || (pressed & kA)) { if (ui.wheelSel < 0) ui.wheelSel = 0; play = true; }
            if (ui.wheelKind == 0 && ui.wheelPad && !held) { if (ui.wheelSel >= 0) play = true; else close = true; }
            const int emote = 1 + ui.wheelPage * lounge_anim::WheelSlices + ui.wheelSel;
            if (ui.wheelKind == 1)
            {
                if (play && ui.wheelSel >= 0)
                {
                    Writer w(Chat);
                    w.Str(lounge_view::kPhrases[ui.wheelSel]);
                    Request(w);
                    close = true;
                }
            }
            else if (play && ui.wheelSel >= 0 && emote < lounge_anim::Emotes)
            {
                ui.local.emoteId = emote;
                ui.local.emote = lounge_anim::kEmotes[emote].seconds;
                close = true;
            }
            if (close) ui.wheel = false;
            return;
        }
        if (standing && !ui.fighterMenu && (opened || (hit & EmoteKey)))
        {
            ui.wheel = true; ui.wheelKind = 0; ui.wheelPad = opened; ui.wheelSel = -1; ui.speed = 0;
            return;
        }
    }
    if ((hit & FighterKey) || (pressed & 0x0100))
    {
        if (ui.local.pool >= 0)                           // the menu shows the avatar from the front: out of the tub first
        {
            const auto& level = lounge_level::Active();
            const lounge_view::Pool pool = lounge_view::PoolOf(level);
            if (pool.have) ui.local.position = lounge_view::PoolExit(pool, ui.local.pool % lounge_view::PoolSpots, level.playerRadius);
            ui.local.pool = -1;
        }
        ui.fighterHave = lounge_fighters::Installed();
        ui.fighterBefore = lounge_view::state::fighter.load();
        ui.fighterSel = lounge_fighters::EntryOf(ui.fighterBefore);
        ui.fighterOutfit = lounge_fighters::OutfitOf(ui.fighterBefore);
        lounge_fighters::ReadOutfits(ui.outfits);
        ui.fighterMenu = true;
        lounge_view::state::fighterMenu = true;
        return;
    }
    if ((hit & TabKey) || (pressed & 0x8000)) { ui.grid = !ui.grid; return; }
    if ((hit & KeepKey) || (pressed & 0x0020)) ui.keepFighters = !ui.keepFighters;      // R / BACK: the same fighters next match, or pick anew
    // M / the right stick's click: the next stage of this player's cabinet; N / the left stick's click: the one before
    if ((hit & StageNextKey) || (pressed & 0x0080)) CabinetStage(1);
    else if ((hit & StagePrevKey) || (pressed & 0x0040)) CabinetStage(-1);
    if ((hit & BackKey) || (pressed & kStart))            // Esc / START: the pause menu. B does nothing here
    {
        menu_host::PlaySound(ctx, base, menu_host::SoundDecide);
        ui.pause = 1; ui.pauseSel = 0; ui.speed = 0;
        return;
    }
    // Chat stays in the lounge: the keyboard types a line here, the pad picks one of the quick lines from a wheel.
    if (hit & ChatKey)
    {
        if (view.connected)
        {
            ui.chatting = true; ui.draft.clear(); ui.speed = 0;
            for (int vk = 0; vk < 256; ++vk) ui.chatHeld[vk] = down(vk);     // the key that opened it types nothing
        }
        return;
    }
    if (pressed & 0x0200)
    {
        // the pad's chat button types a line (the keyboard panel). It opened the quick lines' wheel, which looks like
        // the emote wheel: that one is now a page of the emote wheel (Y there).
        if (view.connected) { ui.speed = 0; TypeChat(); }
        return;
    }
    const bool accept = (hit & AcceptKey) || (pressed & kA);
    if (!view.connected)
    {
        if (accept) Enter();
        return;
    }
    if (ui.grid)
    {
        int dx = int(bool((hit & RightKey) || (pressed & 0x0008))) - int(bool((hit & LeftKey) || (pressed & 0x0004)));
        int dy = int(bool((hit & DownKey) || (pressed & kDown))) - int(bool((hit & UpKey) || (pressed & kUp)));
        ui.selected = lounge_view::Select(ui.selected, dx, dy);
        if (accept) CabinetAction(ui.selected, false);
        else if ((hit & LeaveKey) || (pressed & kX)) CabinetAction(ui.selected, true);
        return;
    }
    ui.local.cameraYaw += (float(down(VK_RIGHT))-float(down(VK_LEFT)) + HostControllerRightStickX()) * (std::min)(dt, .1f) * 1.8f;
    // The left stick walks as far as it is pushed; the keys and the D-pad walk at the full pace. Run: Shift, the
    // right trigger held, or a click of the left stick (until the stick is let go).
    const uint16_t buttons = HostPhysicalControllerButtons();
    float x = stickX, z = stickY, amount = std::clamp(std::hypot(stickX, stickY), .3f, 1.0f);
    if (x == 0 && z == 0)
    {
        x = float(down('D') || (buttons & 0x0008)) - float(down('A') || (buttons & 0x0004));
        z = float(down('W') || (buttons & kUp)) - float(down('S') || (buttons & kDown));
        amount = 1;
    }
    const bool moving = x != 0 || z != 0;
    if (pressed & 0x0040) ui.runLock = !ui.runLock;
    if (!moving) ui.runLock = false;
    const bool sprint = down(VK_SHIFT) || rightTrigger > .4f || ui.runLock;
    if (moving)
    {
        if (seatCab >= 0)
        {
            const auto& c = view.cards[seatCab];
            if (c.status != lounge_view::CabinetStatus::Playing && (c.players[0].empty() || c.players[1].empty()))
                CabinetAction(seatCab, true);
            ui.speed = 0;
            return;
        }
        if (ui.local.bench >= 0)
        {
            ui.local.position = lounge_view::StandUp(ui.local.position, lounge_view::BenchFacing(ui.local.bench),
                lounge_level::Active().benchStandOff);
            ui.local.bench = -1;
        }
        if (ui.local.pool >= 0)
        {
            const auto& level = lounge_level::Active();
            const lounge_view::Pool pool = lounge_view::PoolOf(level);
            if (pool.have) ui.local.position = lounge_view::PoolExit(pool, ui.local.pool % lounge_view::PoolSpots, level.playerRadius);
            ui.local.pool = -1;
        }
        const float length = std::hypot(x, z);
        ui.headingX = x / length; ui.headingZ = z / length;
    }
    {
        // the pace is reached over a moment and runs out over a shorter one: no start or stop on the spot
        const float wanted = moving ? (sprint ? lounge_anim::kRunSpeed : lounge_anim::kWalkSpeed * amount) : 0.0f;
        const float step = (std::min)((std::max)(dt, 0.0f), .1f);
        ui.speed += (wanted - ui.speed) * (1 - std::exp(-(wanted > ui.speed ? 7.0f : 12.0f) * step));
        if (seatCab >= 0 || ui.local.bench >= 0 || ui.local.pool >= 0 || (!moving && ui.speed < .25f)) ui.speed = 0;
        if (ui.speed > 0) lounge_view::MoveAt(ui.local, ui.headingX, ui.headingZ, ui.speed, dt);
    }
    ui.local.emote = (std::max)(0.0f, ui.local.emote - dt);
    int nearest = lounge_view::NearestCabinet(ui.local.position);
    if (nearest >= 0) ui.selected = nearest;
    if (view.nearScreen)
    {
        const bool use = (hit & InteractKey) || accept, change = (hit & LeaveKey) || (pressed & kX);
        if (use && view.watch == lounge_spectate::Phase::Live) { ui.watchFull = true; ui.speed = 0; return; }
        if (use || (change && view.watching >= 0))
        {
            const std::vector<int> list = lounge_view::LiveMatches(view.cards, view.watching >= 0);
            ui.watchSel = list.empty() ? -1 : list.front();
            ui.watchMenu = true; ui.speed = 0;
            return;
        }
    }
    if ((hit & LeaveKey) || (pressed & kX)) { CabinetAction(ui.selected, true); return; }
    if ((hit & QueueKey) && nearest >= 0) CabinetAction(nearest, false, true);
    if ((hit & InteractKey) || accept)
    {
        if (nearest >= 0) CabinetAction(nearest, false);
        else if (seatCab < 0)
        {
            const int bench = lounge_view::NearestBench(ui.local.position);
            if (bench >= 0)
            {
                ui.local.bench = bench;
                ui.local.position = lounge_view::BenchPosition(bench);
                ui.local.yaw = lounge_view::BenchFacing(bench);
            }
            else if (ui.local.pool < 0)
            {
                // the hot pool: the free spot nearest to the player (a spot is taken by a player sitting at it)
                const lounge_view::Pool pool = lounge_view::PoolOf(lounge_level::Active());
                if (lounge_view::NearPool(pool, ui.local.position))
                {
                    int spot = -1;
                    float nearest = 1e9f;
                    std::lock_guard l(g_m);
                    for (int i = 0; i < lounge_view::PoolSpots; ++i)
                    {
                        bool taken = false;
                        for (const Member& m : g.members)
                            taken |= m.peer != Self() && m.poseMs && m.pose.soak && lounge_view::DistanceSq(m.pose.position, pool.spots[i].position) < .5f * .5f;
                        const float d = lounge_view::DistanceSq(ui.local.position, pool.spots[i].position);
                        if (!taken && d < nearest) { nearest = d; spot = i; }
                    }
                    if (spot >= 0)
                    {
                        ui.local.pool = spot;
                        ui.local.position = pool.spots[spot].position;
                        ui.local.yaw = ui.local.cameraYaw = pool.spots[spot].yaw;   // the view: from behind, across the water
                        ui.local.emote = 0;
                    }
                }
            }
        }
    }
}

void PageFrame(PPCContext& ctx, uint8_t* base)
{
    if (ui.settle > 0) { --ui.settle; Pressed(); return; }
    if (ui.reshow.exchange(false))
    {
        menu_host::ShowFrame(ctx, base, kFrame);
        ui.settle = 2;
        ui.drawn = false;
        return;
    }
    const bool force = !ui.drawn;
    const uint16_t pressed = Pressed();
    const int c = menu_host::Cursor(ctx, base, kMenu);
    const bool idle = !ui.typing && !SysUiBoxBusy() && !menu_host::WindowShowing(ctx, base) && ui.walk == Walk::None;
    {
        // what holds the lounge's input, logged when it changes (a lounge that ignores keys says why)
        static int held = -1;
        const int now = int(ui.typing) | int(SysUiBoxBusy()) << 1 | int(menu_host::WindowShowing(ctx, base)) << 2 | int(ui.walk != Walk::None) << 3;
        if (now != held)
            std::fprintf(stderr, "[lounge] input %s (typing %d, box %d, window %d, walk %d)\n", now ? "held" : "free", now & 1, now >> 1 & 1, now >> 2 & 1, now >> 3 & 1);
        held = now;
    }
    if (idle && ui.quit.exchange(false))                  // QUIT in AskQuit's window: out of the lounge
    {
        menu_host::PlaySound(ctx, base, menu_host::SoundCancel);
        lounge_view::Publish({});
        menu_host::ShowFrame(ctx, base, LeaveFrame());
        return;
    }
    if (lounge_view::Available() && ui.walk == Walk::None)
    {
        ViewFrame(ctx, base, pressed, idle);
        return;
    }
    ui.overlayInput = false;
    if (idle)
    {
        if ((pressed & kDown) && c == kRows - 1 && ui.top + kRows < kEntries) { ++ui.top; menu_host::PlaySound(ctx, base, menu_host::SoundCursor); }
        else if ((pressed & kUp) && c == 0 && ui.top > 0) { --ui.top; menu_host::PlaySound(ctx, base, menu_host::SoundCursor); }
        const int entry = c >= 0 && c < kRows ? ui.top + c : -1;
        Phase phase;
        {
            std::lock_guard l(g_m);
            phase = g.phase;
        }
        if (pressed & kStart) AskQuit(ctx, base);         // the page's own B does nothing (MEASURED 2026-10-24)
        else if (entry == 0 && (pressed & kA))
        {
            menu_host::PlaySound(ctx, base, menu_host::SoundDecide);
            if (phase == Phase::In) TypeChat();
            else if (phase == Phase::Off) Enter();
        }
        else if (entry >= 1 && entry <= kCabinets && (pressed & (kA | kX)) && phase == Phase::In)
        {
            menu_host::PlaySound(ctx, base, menu_host::SoundDecide);
            const int i = entry - 1;
            uint8_t action;
            {
                std::lock_guard l(g_m);
                const Cabinet& cab = g.cab[i];
                const int mine = SeatOf(cab, Self());
                if (pressed & kX) action = Leave;
                else if (mine >= 0) action = Ready;
                else action = Sit;
            }
            Writer w(Act);
            w.U8(uint8_t(i));
            w.U8(action);
            Request(w);
        }
    }
    DrawPage(ctx, base, force);
    // on the way to a match the page leaves the buttons alone: the walk's pulses only reach an unmasked game
    ui.mask = ui.walk != Walk::None ? uint16_t(0xFFFF) : uint16_t(0xFFFF & ~kA & ~kB & ~kX & ~kStart & ~(c == kRows - 1 ? kDown : 0) & ~(c == 0 ? kUp : 0));
}

// ---- a cabinet match that will not start (main thread)
// Off the search screens: the RAW report names a page, no window shows and no pinned join search is out, this long
// (Frame keeps ui.offSinceMs). A page passed on the way (the game between a search's answer and the next screen) is not.
constexpr int64_t kOffSearchMs = 1000;
int64_t OffSearchMs(int64_t t) { return ui.offSinceMs ? t - ui.offSinceMs : -1; }

void CouldNotStartNote()
{
    toast::Note n;
    n.title = "FIGHTING LOUNGE";
    n.lines = { "The match could not start.", "Back to the lounge." };
    toast::Show(n, 6000);
}

// The host reopens the cabinet with both players seated (a Result with kNeverStarted, kept for a new host as any
// report): sent once a match - when the pin fails (the other player is freed at once), or at ReportNotStarted.
void SendNotStarted(const char* why, int64_t onlyMatch = -1)
{
    int cab;
    uint32_t match;
    {
        std::lock_guard l(g_m);
        if (g.matchCab < 0 || g.matchStarted || g.notStartedSent || (onlyMatch >= 0 && g.match != uint32_t(onlyMatch))) return;
        g.notStartedSent = true;
        cab = g.matchCab;
        match = g.match;
        g.resultCab = cab;
        g.resultMatch = match;
        g.resultWinner = kNeverStarted;
    }
    std::fprintf(stderr, "[lounge] cabinet %s: match %u never started (%s): reported to the host\n", CabinetName(cab).c_str(), match, why);
    Writer w(Result);
    w.U8(uint8_t(cab));
    w.U32(match);
    w.U64(kNeverStarted);
    Request(w);
}

// This game is off the search screens (or the walk ended): its match cannot start now. The pin ends, and the host
// hears of it if it has not yet (SendNotStarted).
void ReportNotStarted(const char* why)
{
    uint32_t match;
    {
        std::lock_guard l(g_m);
        if (g.matchCab < 0 || g.matchStarted) return;
        match = g.match;
    }
    SendNotStarted(why, match);
    {
        // the same match only (a Start for the next one may have come between the locks)
        std::lock_guard l(g_m);
        if (g.matchCab < 0 || g.matchStarted || g.match != match) return;
        g.matchCab = -1;
        g.pinFailed = false;
    }
    ranked::EndLoungePlan(why);
}

// The pin failed here (`report`: the host hears of it as soon as Walk::Abort is past its guards - not while the
// match may be starting), or the cabinet reopened (the other player's failed or was cancelled): cancel the search and
// walk back. The pin stays failed (searches find nothing, the room stays reserved) until off the search screens.
void StartAbort(const char* why, bool report)
{
    std::fprintf(stderr, "[lounge] pin failed (%s): aborting, walk %d\n", why, int(ui.walk));
    ranked::AbortLoungePlan();
    ui.abortReport = report;
    ui.walk = Walk::Abort;
    ui.abortPresses = ui.abortLogged = ui.abortStep = 0;
    ui.abortRaw.clear();
    ui.walkUntilMs = NowMs() + 30000;                     // then slower, never given up (Walk::Abort)
    ui.nextPulseMs = NowMs() + 1000;                      // a guest's search thread sees the failed pin first
    CouldNotStartNote();
}

// The walk to a cabinet's match (unranked): off the page, PLAYER MATCH on the ONLINE MODE menu (UP / DOWN until
// there, A), then QUICK MATCH (A), then BEGIN SEARCH (A); the players pick their fighters and the search finds the
// cabinet opponent alone (ranked::PlanLoungeMatch). After the match: back to the ONLINE MODE menu (B, a question's
// first answer A) and into the lounge.
// Character select of a cabinet match, every frame: remembers the cells the player picked, and picks them again in
// the next select (the cursor object's words are MEASURED in online_2v2_pick.cpp: +0x38 its cell, +0x154 the picks made,
// +312 its state: 1 / 2 the TAG / SOLO window, 19 picking). The port's presses walk the cursor to each remembered cell
// by the grid's own neighbours and confirm it. The TAG / SOLO window is answered with A: the game's own cursor there
// (NOT measured whether it starts on the last choice).
void PicksFrame(uint8_t* base, int64_t t)
{
    if (!online2v2::Selecting()) return;
    const int side = online2v2::ScreenSide(base);
    const uint32_t cursor = side >= 0 ? online2v2::SelectCursor(side) : 0;
    if (!cursor) return;
    const int cell = int32_t(GRead32(base, cursor + 0x38)), picks = int32_t(GRead32(base, cursor + 0x154));
    const uint32_t state = GRead32(base, cursor + 312);
    if (state != ui.pickState)
    {
        std::fprintf(stderr, "[lounge] character select: state %u, cell %d, %d picks\n", state, cell, picks);
        ui.pickState = state;
    }
    const bool replay = ui.pickReplay && !ui.pickDone;
    if (picks > ui.picksSeen && picks >= 1 && picks <= 2)
    {
        if (!ui.pickReplay)
        {
            // the player's own pick: remembered
            ui.pick[picks - 1] = cell;
            if (picks == 1) ui.pick[1] = -1;
            ui.pickCount = picks;
            std::fprintf(stderr, "[lounge] character select: pick %d on cell %d remembered\n", picks, cell);
        }
        else if (picks >= ui.pickCount)
        {
            ui.pickDone = true;
            std::fprintf(stderr, "[lounge] character select: the same fighters picked (cells %d, %d)\n", ui.pick[0], ui.pick[1]);
        }
    }
    ui.picksSeen = picks;
    if (!replay || ui.pickDone || t < ui.pickPressAt || ui.pickPresses >= kPickPresses) return;
    if (state == 1 || state == 2)
    {
        HostPulseButtons(kA);
        ++ui.pickPresses;
        ui.pickPressAt = t + 900;
        return;
    }
    if (state != 19 || picks < 0 || picks >= ui.pickCount) return;
    const int target = ui.pick[picks];
    if (target < 0) return;
    if (cell != target)
    {
        const uint16_t step = online2v2::SelectStep(base, cell, target);
        if (!step) return;
        HostPulseButtons(step);
        ui.pickPressAt = t + 180;
    }
    else
    {
        HostPulseButtons(kA);
        ui.pickPressAt = t + 700;
    }
    ++ui.pickPresses;
}

void WalkFrame(PPCContext& ctx, uint8_t* base, const std::string& frame)
{
    const int64_t t = NowMs();
    if (ui.walk == Walk::InMatch) PicksFrame(base, t);
    // Walk::Abort never gives up: the walk's end would end the pin while the search may still run (a stranger's room)
    if (ui.walk != Walk::None && ui.walk != Walk::InMatch && ui.walk != Walk::Abort && t > ui.walkUntilMs)
    {
        std::fprintf(stderr, "[lounge] walk %d gave up on frame %s\n", int(ui.walk), frame.c_str());
        ui.walk = Walk::None;
    }
    if (t < ui.nextPulseMs) return;
    switch (ui.walk)
    {
    case Walk::LeavePage:
        // from the arena mode: out of it first (lib::ExitOnlineLobby, sub_826A5C30 - the game returns to ONLINE MODE)
        if (frame == kFrame && ui.arena) { ui.arena = false; ui.arenaReturn = true; ui.arenaTries = 0; lounge_view::Publish({}); menu_host::ShowFrame(ctx, base, kArenaAreas); __imp__sub_826A5C30(ctx, base); ui.nextPulseMs = t + 1500; }
        else if (frame == kFrame) { menu_host::ShowFrame(ctx, base, kOnlineMenu); ui.nextPulseMs = t + 1500; }
        else if (frame == kOnlineMenu) { ui.walk = Walk::ToPlayerMatch; ui.nextPulseMs = t + 400; }
        break;
    case Walk::ToPlayerMatch:
    {
        // a menu just shown ignores presses for a moment (MEASURED 2026-10-24: an A 0.4 s after the switch was lost)
        if (frame != kOnlineMenu || t - ui.frameSinceMs < 1500) break;
        const int at = menu_host::Cursor(ctx, base, kOnlineMenuItems);
        if (at >= 0 && at != kPlayerMatchPlace) { HostPulseButtons(at > kPlayerMatchPlace ? kUp : kDown); ui.nextPulseMs = t + 250; }
        else
        {
            HostPulseButtons(kA);
            ui.walk = Walk::ToQuickMatch;
            ui.nextPulseMs = t + 1500;
            std::fprintf(stderr, "[lounge] PLAYER MATCH chosen\n");
        }
        break;
    }
    case Walk::ToQuickMatch:
        // a tip window on the way (A), then QUICK MATCH (A)
        if (menu_host::WindowShowing(ctx, base)) { HostPulseButtons(kA); ui.nextPulseMs = t + 1200; }
        else if (frame == kPlayerMatchFrame && t - ui.frameSinceMs >= 1200)
        {
            if (menu_host::Cursor(ctx, base, kPlayerMatchMenu) > 0) { HostPulseButtons(kUp); ui.nextPulseMs = t + 250; }
            else
            {
                HostPulseButtons(kA);
                ui.walk = Walk::Searching;
                ui.searchPresses = 0;
                ui.walkUntilMs = t + 20000;
                ui.nextPulseMs = t + 1500;
                std::fprintf(stderr, "[lounge] QUICK MATCH chosen\n");
                toast::Note n;
                n.title = "FIGHTING LOUNGE";
                n.lines = { "Finding your cabinet opponent...", "Unranked: your rank does not change." };
                toast::Show(n, 6000);
            }
        }
        else if (frame == kOnlineMenu && t - ui.frameSinceMs >= 3000) ui.walk = Walk::ToPlayerMatch;   // the A was lost
        break;
    case Walk::Searching:
        // QUICK MATCH's questions while it searches (the host's "create a session?") take their first answer
        if (frame == kPlayerMatchFrame && menu_host::WindowShowing(ctx, base)) { HostPulseButtons(kA); ui.nextPulseMs = t + 1200; }
        else if (frame == kQuickMatchFrame)
        {
            // BEGIN SEARCH is row 0; A again every 3 s (a lost A), at most 3 presses, each refreshing the give-up
            // timer. ui.frame stays kQuickMatchFrame through character select and the fight (those screens report no
            // "Frame" name - MEASURED 2026-11-06), so the RAW report decides: A only while it still names BEGIN SEARCH's
            // page, and once it has left (after a press) the walk is in the match - character select (the players' own
            // time) is never pressed and not cancelled by the give-up timer
            if (ui.searchPresses > 0 && ui.candidate != kQuickMatchFrame && ui.candidateFrames >= 8)
            {
                ui.walk = Walk::InMatch;
                ui.nextPulseMs = t + 2500;                // character select comes up
                std::fprintf(stderr, "[lounge] left BEGIN SEARCH's page (now '%s'): in the match%s\n", ui.candidate.c_str(),
                             ui.pickReplay ? " (the same fighters are picked here)" : "");
            }
            else if (menu_host::WindowShowing(ctx, base)) { HostPulseButtons(kA); ui.nextPulseMs = t + 1200; }
            else if (ui.candidate == kQuickMatchFrame && t - ui.frameSinceMs >= 1200 && ui.searchPresses < 3)   // a menu just shown ignores presses for a moment
            {
                HostPulseButtons(kA);
                ++ui.searchPresses;
                ui.nextPulseMs = t + 3000;
                ui.walkUntilMs = t + 20000;
                std::fprintf(stderr, "[lounge] BEGIN SEARCH chosen (press %d)\n", ui.searchPresses);
            }
        }
        else if (frame != kPlayerMatchFrame && t - ui.frameSinceMs >= 1500) ui.walk = Walk::InMatch;   // in the room
        break;
    case Walk::Back:
        if (frame == kOnlineMenu) { ui.walk = Walk::ToLounge; ui.nextPulseMs = t + 400; }
        else if (frame == kMatchResultFrame && !menu_host::WindowShowing(ctx, base))
        {
            // the result menu: RETURN TO MENU is its last row; a menu just shown ignores presses for a moment
            if (t - ui.frameSinceMs < 1200) break;
            const int at = menu_host::Cursor(ctx, base, kMatchResultMenu);
            if (at >= 0) ui.resultCursorSeen = true;
            if (at >= 0 && ui.resultSteps <= kReturnToMenuPlace)
            {
                if (at != kReturnToMenuPlace) { HostPulseButtons(at > kReturnToMenuPlace ? kUp : kDown); ui.nextPulseMs = t + 250; }
                else
                {
                    HostPulseButtons(kA);
                    ui.resultSteps = kReturnToMenuPlace + 1;  // the A is sent once: the frame may read the same for a few ticks after it
                    ui.nextPulseMs = t + 1500;
                    std::fprintf(stderr, "[lounge] RETURN TO MENU chosen (cursor %d)\n", at);
                }
            }
            else if (at < 0 && !ui.resultCursorSeen)
            {
                if (ui.resultSteps < kReturnToMenuPlace) { HostPulseButtons(kDown); ++ui.resultSteps; ui.nextPulseMs = t + 250; }
                else if (ui.resultSteps == kReturnToMenuPlace)
                {
                    HostPulseButtons(kA);
                    std::fprintf(stderr, "[lounge] RETURN TO MENU chosen (blind, %d DOWNs)\n", ui.resultSteps);
                    ui.resultSteps = kReturnToMenuPlace + 1;      // a lost A is not repeated: the cursor must not pass RETURN TO MENU
                    ui.nextPulseMs = t + 1500;
                }
            }
        }
        else if (!menu_host::WindowShowing(ctx, base)) { HostPulseButtons(kB); ui.nextPulseMs = t + 700; }
        else { HostPulseButtons(kA); ui.nextPulseMs = t + 700; }          // a question on the way: its first answer
        break;
    case Walk::ToLounge:
        if (frame == kFrame) { ui.walk = Walk::None; ui.arenaReturn = false; break; }
        // The lounge was open in the arena mode: back into it by the lounge's row of ONLINE MODE (A: the game's own
        // entry, mode 36 and its hello), then from the area menu straight to the page - B then leaves by the lobby
        // list and the area menu again, not to ONLINE MODE in one press (the user, 2026-12-18). Three A's without
        // the area menu (the arena's server not answered): the page at once, as before.
        if (ui.arenaReturn && menu_doc::MenuLoungeArena() && ui.arenaTries < 3)
        {
            if (frame == kArenaAreas)
            {
                if (t - ui.frameSinceMs < 800) break;
                ui.arenaReturn = false;
                ui.arena = true;
                std::fprintf(stderr, "[lounge] back in the arena mode: the page\n");
                menu_host::ShowFrame(ctx, base, kFrame);
                ui.nextPulseMs = t + 1500;
            }
            else if (frame == kOnlineMenu && t - ui.frameSinceMs >= 1500)
            {
                if (menu_host::WindowShowing(ctx, base)) { ui.nextPulseMs = t + 500; break; }   // "Communicating..."
                const int place = menu_doc::MenuPairPlayRow() ? 3 : 2;                         // the lounge's row
                const int at = menu_host::Cursor(ctx, base, kOnlineMenuItems);
                if (at >= 0 && at != place) { HostPulseButtons(at > place ? kUp : kDown); ui.nextPulseMs = t + 250; }
                else
                {
                    HostPulseButtons(kA);
                    ++ui.arenaTries;
                    ui.walkUntilMs = (std::max)(ui.walkUntilMs, int64_t(t + 20000));
                    ui.nextPulseMs = t + 4000;
                    std::fprintf(stderr, "[lounge] FIGHTING LOUNGE chosen (press %d)\n", ui.arenaTries);
                }
            }
            break;
        }
        if (frame == kOnlineMenu) { ui.arenaReturn = false; menu_host::ShowFrame(ctx, base, kFrame); ui.nextPulseMs = t + 1500; }
        break;
    case Walk::InMatch:
    {
        {
            bool started;
            {
                std::lock_guard l(g_m);
                started = g.matchCab >= 0 && g.matchStarted;
            }

            // a started match whose end never came (no MatchOver: its session ended unseen): back on the ONLINE MODE menu
            // for 3 s, or on the main menu, the walk ends there - into the lounge, or (main menu) out of it
            if (started && !menu_host::WindowShowing(ctx, base) &&
                ((frame == kOnlineMenu && t - ui.frameSinceMs >= 3000) || frame == "FrameMainMenu"))
            {
                std::fprintf(stderr, "[lounge] the cabinet match's end was not seen (now on %s): the walk ends\n", frame.c_str());
                // the host still has the cabinet PLAYING: report the end as the normal path does (Frame's `over`), with
                // no winner known (0) - two reports, or one and 30 s, free it; kept for a new host as well
                int cab = -1;
                uint32_t match = 0;
                {
                    std::lock_guard l(g_m);
                    cab = g.matchCab;
                    match = g.match;
                    g.matchCab = -1;
                    g.matchStarted = false;
                    g.resultCab = cab;
                    g.resultMatch = match;
                    g.resultWinner = 0;
                }
                if (cab >= 0)
                {
                    Writer w(Result);
                    w.U8(uint8_t(cab));
                    w.U32(match);
                    w.U64(0);
                    Request(w);
                }
                if (frame == kOnlineMenu)
                {
                    ui.walk = Walk::ToLounge;
                    ui.walkUntilMs = t + 30000;
                    ui.nextPulseMs = t + 400;
                }
                else ui.walk = Walk::None;
                break;
            }
        }
        // back on QUICK MATCH's pages before the match started (the RAW report: ui.frame still names BEGIN SEARCH's
        // page): the player cancelled the search by hand, or left character select - the pin ends, the cabinet reopens.
        // MEASURED 2026-11-07: while a pinned join search is out the game shows BEGIN SEARCH's page - not a cancel; so
        // only after a second there with no window and no join search out (OffSearchMs)
        if (OffSearchMs(t) < kOffSearchMs ||
            (ui.candidate != kQuickMatchFrame && ui.candidate != kPlayerMatchFrame && ui.candidate != kOnlineMenu))
            break;
        bool pending;
        {
            std::lock_guard l(g_m);
            pending = g.matchCab >= 0 && !g.matchStarted;
        }
        if (!pending) break;
        std::fprintf(stderr, "[lounge] search cancelled by hand (now on %s): back to the lounge\n", ui.candidate.c_str());
        CouldNotStartNote();
        ReportNotStarted("search cancelled by hand");
        ui.walk = Walk::Back;
        ui.resultSteps = 0;
        ui.resultCursorSeen = false;
        ui.walkUntilMs = t + 60000;
        ui.nextPulseMs = t + 700;
        break;
    }
    case Walk::Abort:
    {
        // MEASURED 2026-11-06: in the search's practice fight (RAW report "(none)") START opens "Cancel search?"
        // (A: OK), which returns to BEGIN SEARCH's page; from a named page on, Walk::Back. Character select (also
        // "(none)", no search yet) is left with B. START never while a window shows or once the match started.
        // The pin ends only once off the search screens (a named page, no window, no join search out, for a second);
        // until then it stays failed (searches find nothing, the room stays reserved). Past 30 s the presses come every
        // 5 s instead of giving up: a walk that ended would end the pin, and the lounge would take the player as idle.
        bool started;
        uint64_t opponent;
        {
            std::lock_guard l(g_m);
            started = g.matchStarted;
            opponent = g.opponent;
        }
        if (started)
        {
            ui.walk = Walk::InMatch;
            std::fprintf(stderr, "[lounge] abort walk: the match started meanwhile - not aborted\n");
            break;
        }
        auto once = [](int bit, const char* text) {
            if (ui.abortLogged & bit) return;
            ui.abortLogged |= bit;
            std::fprintf(stderr, "[lounge] abort walk: %s\n", text);
        };
        // the opponent's match datagrams come (a guest joining the room): nothing pressed, the match may start
        const int64_t silence = opponent ? XSocketMatchSilenceMs(opponent) : -1;   // match packets only (lounge pings flow anyway)
        if (opponent && XSocketMatchPeer() == opponent && silence >= 0 && silence < 3000)
        {
            once(1, "the opponent's match datagrams come - waiting, nothing pressed");
            ui.nextPulseMs = t + 500;
            break;
        }
        // a pinned join search is out (BEGIN SEARCH's page): the failed pin ends its wait within a second
        if (ranked::LoungeJoinPending())
        {
            once(2, "the pinned join search is still out - waiting for it to return, nothing pressed");
            ui.nextPulseMs = t + 500;
            break;
        }
        // past the guards (not starting, no match datagrams, no join search out): the host reopens the cabinet now
        if (ui.abortReport)
        {
            ui.abortReport = false;
            SendNotStarted("the pinned search failed");
        }
        const int64_t slow = t > ui.walkUntilMs ? 5000 : 0;
        if (slow) once(4, "30 s without leaving the search screens - pressing every 5 s from now (the pin stays failed)");
        // two minutes on the same unnamed screen with no new search: an unknown screen - stop pressing (the pin stays
        // failed), and go on once the RAW report or the search count changes
        const int searches = ranked::LoungeSearches();
        if (ui.candidate != ui.abortRaw || searches != ui.abortSearches)
        {
            ui.abortRaw = ui.candidate;
            ui.abortSearches = searches;
            ui.abortRawSinceMs = t;
            ui.abortLogged &= ~8;
        }
        if (ui.candidate.rfind("Frame", 0) != 0 && ui.abortStep == 0 && t - ui.abortRawSinceMs >= 120000)
        {
            once(8, "2 minutes on an unnamed screen with no new search - nothing pressed until it changes (the pin stays failed)");
            ui.nextPulseMs = t + 1000;
            break;
        }
        const bool window = menu_host::WindowShowing(ctx, base);
        const bool named = ui.candidate.rfind("Frame", 0) == 0;
        if (ui.abortStep == 1 && named)
        {
            // the START already left the practice fight (or never reached it): an A on a page would choose BEGIN SEARCH
            ui.abortStep = 0;
            std::fprintf(stderr, "[lounge] abort walk: the box's A skipped - already on %s\n", ui.candidate.c_str());
        }
        if (ui.abortStep == 1)
        {
            // MEASURED 2026-11-07: "Cancel search?" does not show as a window (WindowShowing false): its A comes 1.2 s
            // after the START regardless, then 3 s for the RAW report to change before the next START
            HostPulseButtons(kA);
            ui.abortStep = 0;
            ui.nextPulseMs = t + (std::max)(int64_t(3000), slow);
            std::fprintf(stderr, "[lounge] abort walk: A (the \"Cancel search?\" box, window %d, press %d)\n", int(window), ++ui.abortPresses);
        }
        else if (!window && named)
        {
            if (ui.candidateFrames < 8 || OffSearchMs(t) < kOffSearchMs) { ui.nextPulseMs = t + 200; break; }   // settling: nothing pressed
            std::fprintf(stderr, "[lounge] abort walk: off the search screens (on %s)\n", ui.candidate.c_str());
            ReportNotStarted("the pin failed");
            ui.walk = ui.candidate == kFrame ? Walk::None : Walk::Back;
            ui.resultSteps = 0;
            ui.resultCursorSeen = false;
            ui.walkUntilMs = t + 60000;
            ui.nextPulseMs = t + 700;
        }
        else if (window)
        {
            HostPulseButtons(kA);
            ui.nextPulseMs = t + (std::max)(int64_t(1500), slow);
            std::fprintf(stderr, "[lounge] abort walk: A (a window, press %d)\n", ++ui.abortPresses);
        }
        else if (searches > 0 && !named)                  // START only off the named pages (the practice fight)
        {
            HostPulseButtons(kStart);
            ui.abortStep = 1;                             // its box's A next (WindowShowing does not see the box)
            ui.nextPulseMs = t + 1200;
            std::fprintf(stderr, "[lounge] abort walk: START (the search's practice fight, press %d)\n", ++ui.abortPresses);
        }
        else
        {
            HostPulseButtons(kB);
            ui.nextPulseMs = t + (std::max)(int64_t(700), slow);
            std::fprintf(stderr, "[lounge] abort walk: B (no search yet - character select, press %d)\n", ++ui.abortPresses);
        }
        break;
    }
    default:
        break;
    }
}

// ---- host migration (main thread, under g_m: it sets the upkeep's timers)
// This game was elected: it hosts the lounge from its last snapshot, without the gone peers (g.tried). A new record
// id (the old host's record may still be listed, or be removed by it). Not HostLocked: that wipes members and cabinets.
void PromoteLocked(uint64_t oldHost, std::vector<Out>& out)
{
    const std::string oldName = NameOf(oldHost), selfName = NameOf(Self());
    g.phase = Phase::In;
    g.host = true;
    g.hostPeer = Self();
    g.migrating = g.hostLeft = false;
    std::mt19937_64 rng{ std::random_device{}() };
    g.recordId = rng() | 1;
    auto gone = [](uint64_t peer) { return peer && std::find(g.tried.begin(), g.tried.end(), peer) != g.tried.end(); };
    for (uint64_t p : g.tried)
    {
        UnseatLocked(p);
        std::erase_if(g.members, [&](const Member& m) { return m.peer == p; });
    }
    std::fprintf(stderr, "[lounge] hosting lounge %016llX after %016llX left (%zu players)\n", (unsigned long long)g.recordId,
                 (unsigned long long)oldHost, g.members.size());
    for (int i = 0; i < kCabinets; ++i)
    {
        Cabinet& c = g.cab[i];
        // the reports went with the old host: counted again from here
        c.winner = 0;
        c.reports = 0;
        c.firstReportMs = 0;
        if (c.state == Playing && (gone(c.seat[0]) || gone(c.seat[1])))
        {
            // its other player lost the opponent: the match is dead, the survivor stays seated (not FinishLocked:
            // with no winner it rotates seat 2, which may be the survivor)
            for (int s = 0; s < 2; ++s)
                if (gone(c.seat[s])) c.seat[s] = 0;
            c.state = Open;
            c.ready[0] = c.ready[1] = false;
            c.last = "MATCH OVER";
            std::fprintf(stderr, "[lounge] cabinet %s: match %u dropped (player gone)\n", CabinetName(i).c_str(), c.match);
        }
        else if (c.state == Playing)
            std::fprintf(stderr, "[lounge] cabinet %s: match %u still playing\n", CabinetName(i).c_str(), c.match);
        else c.ready[0] = c.ready[1] = false;                 // a half-ready seat is confirmed again
        FillLocked(c);
    }
    // grace: members that notice the move later are not timed out before they re-attach
    for (Member& m : g.members) m.heardMs = NowMs() + kHostTimeoutMs;
    ui.nextSnapshotMs = ui.nextPublishMs = 0;                  // this upkeep broadcasts and publishes at once
    ChatLocked("LOUNGE", oldName + " left. " + selfName + " hosts the lounge.", out);
    BroadcastLocked(SnapshotLocked(), out);
    // this game's own report of a match still played: to itself, now the host
    if (g.resultCab >= 0)
    {
        Writer w(Result);
        w.U8(uint8_t(g.resultCab));
        w.U32(g.resultMatch);
        w.U64(g.resultWinner);
        g.resultCab = -1;
        Reader r(w.b.data() + 2, w.b.size() - 2);
        HostHandleLocked(Self(), Result, r, out);
    }
}

// The host left (Closed) or went silent, or the elected game did not answer: the next host is the lowest peer id of
// the last snapshot that is not the old host or a failed candidate. Self is never passed over, so the election ends
// at this game at the latest when it is in that list (if not: the fallback close).
void MigrateLocked(int64_t t, std::vector<Out>& out, bool& closed)
{
    std::vector<uint64_t> tried = g.tried;
    if (g.migrating) tried.push_back(g.hostPeer);
    else tried = { g.hostPeer };
    uint64_t next = 0;
    for (const Member& m : g.members)
        if (m.peer && std::find(tried.begin(), tried.end(), m.peer) == tried.end() && (!next || m.peer < next)) next = m.peer;
    if (!next)
    {
        // not in its own member list (should not happen): closed as before, once back from a match
        if (ui.walk != Walk::None) return;
        g.phase = Phase::Off;
        g.closedWhy = g.hostLeft ? "The lounge's host left." : "The lounge's host is gone.";
        g.migrating = g.hostLeft = false;
        closed = true;
        return;
    }
    if (g.migrating) std::fprintf(stderr, "[lounge] %016llX did not answer as new host\n", (unsigned long long)g.hostPeer);
    else if (g.hostLeft) std::fprintf(stderr, "[lounge] host %016llX left: electing a new host\n", (unsigned long long)g.hostPeer);
    else std::fprintf(stderr, "[lounge] host %016llX silent for %lld ms: electing a new host\n", (unsigned long long)g.hostPeer,
                      (long long)(t - g.hostHeardMs));
    g.tried = std::move(tried);
    g.hostLeft = false;
    if (next == Self())
    {
        PromoteLocked(g.tried.front(), out);
        return;
    }
    g.phase = Phase::Joining;
    g.hostPeer = next;
    g.migrating = true;
    g.joinUntilMs = t + kMigrateJoinMs;
    g.hostHeardMs = t;
    std::fprintf(stderr, "[lounge] new host %016llX: rejoining\n", (unsigned long long)next);
    out.push_back({ next, HelloBytes() });
    g.nextHelloMs = t + kPingMs;
}

// The lounge's upkeep: pings, the host's checks of its members, its record and snapshots.
void Upkeep()
{
    std::vector<Out> out;
    bool closed = false, rejoin = false;
    {
        std::lock_guard l(g_m);
        const int64_t t = NowMs();
        if (g.phase == Phase::Joining && t > g.joinUntilMs)
        {
            if (g.migrating) MigrateLocked(t, out, closed);
            else
            {
                std::fprintf(stderr, "[lounge] %016llX did not answer\n", (unsigned long long)g.hostPeer);
                g.phase = Phase::Searching;
                rejoin = true;
            }
        }
        // a Hello again while joining (a lost one, or a candidate that has not noticed yet): a member's Hello gets a snapshot back
        if (g.phase == Phase::Joining && t >= g.nextHelloMs) { out.push_back({ g.hostPeer, HelloBytes() }); g.nextHelloMs = t + kPingMs; }
        // the host closed the lounge to this game (Closed while left out of its list): closed out of a match only
        if (g.closePending && g.phase == Phase::In && !g.host && ui.walk == Walk::None)
        {
            g.closePending = false;
            g.closedWhy = g.closePendingWhy;
            g.phase = Phase::Off;
            g.members.clear();
            std::fprintf(stderr, "[lounge] closed: %s\n", g.closedWhy.c_str());
        }
        if (g.phase == Phase::In && !g.host)
        {
            if (t >= ui.nextPingMs) { out.push_back({ g.hostPeer, Writer(Ping).b }); ui.nextPingMs = t + kPingMs; }
            // no walk gate: a member in a match migrates in the background (the fallback close keeps it); not one
            // whose close waits (its member list is stale)
            if (!g.closePending && (g.hostLeft || t - g.hostHeardMs > kHostTimeoutMs)) MigrateLocked(t, out, closed);
        }
        if (g.phase == Phase::In && g.host)
        {
            bool changed = false;
            for (size_t k = g.members.size(); k-- > 0;)
            {
                const Member& m = g.members[k];
                if (m.peer == Self() || t - m.heardMs <= kMemberTimeoutMs) continue;
                std::fprintf(stderr, "[lounge] %s timed out\n", m.name.c_str());
                const std::string name = m.name;
                const uint64_t peer = m.peer;
                UnseatLocked(peer);
                g.members.erase(g.members.begin() + std::ptrdiff_t(k));
                ChatLocked("LOUNGE", name + " left.", out);
                changed = true;
            }
            // a match whose second report never came (a player's game lost the way back): decided by the first
            for (int i = 0; i < kCabinets; ++i)
                if (g.cab[i].state == Playing && g.cab[i].reports == 1 && t - g.cab[i].firstReportMs > 30000)
                {
                    FinishLocked(i, out);
                    changed = true;
                }
            changed |= AgainLocked(t, out);
            if (changed || t >= ui.nextSnapshotMs)
            {
                BroadcastLocked(SnapshotLocked(), out);
                ui.nextSnapshotMs = t + kSnapshotMs;
            }
            if (t >= g_said.nextMs)
            {
                std::vector<uint8_t> state = ServerStateLocked(false);
                if (state != g_said.state || t >= g_said.againMs)
                {
                    const std::shared_ptr<community::Client> server = net::Community();
                    if (server && server->ReportLounge(state))
                    {
                        g_said.state = std::move(state);
                        g_said.againMs = t + 30000;
                    }
                    g_said.nextMs = t + 2000;
                }
            }
            // the avatars' poses, to everyone: soon after one changed, and all of them once a second (a new member,
            // and one that stopped sending drops out)
            if ((g.posesDirty && t >= ui.nextPosesMs) || t >= ui.nextPosesAllMs)
            {
                Writer w(PosesMsg);
                const size_t countAt = w.b.size();
                w.U8(0);
                int count = 0;
                for (const Member& m : g.members)
                {
                    if (!m.poseMs || t - m.poseMs > lounge_pose::kStaleMs) continue;
                    uint8_t wire[lounge_pose::WireSize];
                    lounge_pose::Write(m.pose, wire);
                    w.U64(m.peer);
                    for (uint8_t b : wire) w.U8(b);
                    ++count;
                }
                w.b[countAt] = uint8_t(count);
                BroadcastLocked(w, out);
                g.posesDirty = false;
                ui.nextPosesMs = t + lounge_pose::kSendMs;
                ui.nextPosesAllMs = t + lounge_pose::kKeepMs;
            }
            if (changed || t >= ui.nextPublishMs)
            {
                PublishLocked();
                ui.nextPublishMs = t + 20000;
            }
        }
    }
    SendAll(out);
    if (rejoin) Search();
    if (closed)
    {
        toast::Note n;
        n.title = "FIGHTING LOUNGE";
        n.lines = { "The lounge closed: its host left." };
        toast::Show(n, 5000);
    }
}

// This game's avatar, to the host: when it changed (at most ten times a second) and once a second while it stands.
void SendPose()
{
    const int64_t t = NowMs();
    if (t < ui.nextPoseMs) return;
    lounge_pose::Pose pose;
    pose.position = ui.local.position;
    pose.yaw = ui.local.yaw;
    pose.seated = ui.local.seated || ui.local.bench >= 0 || ui.local.pool >= 0;
    pose.soak = ui.local.pool >= 0;
    pose.waving = ui.local.emote > 0;
    pose.emote = pose.waving ? uint8_t(std::clamp(ui.local.emoteId, 1, int(lounge_anim::Emotes) - 1)) : uint8_t(0);
    pose.fighter = lounge_view::state::fighter.load();
    if (!lounge_pose::Differs(pose, ui.poseSent) && t - ui.poseSentMs < lounge_pose::kKeepMs) return;
    ui.nextPoseMs = t + lounge_pose::kSendMs;
    ui.poseSentMs = t;
    ui.poseSent = pose;
    uint8_t wire[lounge_pose::WireSize];
    lounge_pose::Write(pose, wire);
    Writer w(PoseMsg);
    for (uint8_t b : wire) w.U8(b);
    Request(w);
}
// The other players, for the presenter: one seated at a cabinet is on its seat (the host's snapshot says so, also
// during its match and for a build that sends no pose); anyone else where its last pose put it, while that is fresh.
void PublishRemotes()
{
    lounge_pose::Remotes remotes;
    {
        std::lock_guard l(g_m);
        const int64_t t = NowMs();
        if (g.phase == Phase::In && lounge_level::Active().native)
            for (const Member& m : g.members)
            {
                if (m.peer == Self() || remotes.count >= lounge_pose::MaxRemotes) continue;
                lounge_pose::Remote remote;
                remote.peer = m.peer;
                remote.pose = m.pose;
                bool shown = m.poseMs && t - m.poseMs <= lounge_pose::kStaleMs;
                if (!shown) remote.pose.waving = false;
                for (int i = 0; i < kCabinets; ++i)
                    if (const int seat = SeatOf(g.cab[i], m.peer); seat >= 0)
                    {
                        remote.pose.position = lounge_view::SeatPosition(i, seat);
                        remote.pose.yaw = lounge_view::CabinetFacing(i) + lounge_view::Pi;
                        remote.pose.seated = true;
                        shown = true;
                    }
                if (!shown) continue;
                std::snprintf(remote.name, sizeof(remote.name), "%s", m.name.c_str());
                remotes.list[remotes.count++] = remote;
            }
    }
    lounge_view::PublishRemotes(remotes);
}

// The matches' video (lounge_spectate.h): this game's own fight for its viewers, and the match watched here.
void SpectateFrame()
{
    if (!ui.pageUp || ui.walk != Walk::None)              // on the way to a match, or out of the lounge
    {
        ui.watchMenu = ui.watchFull = false;
        lounge_spectate::StopWatching();
    }
    const int watched = lounge_spectate::Watching();
    lounge_spectate::Table table;
    std::vector<uint64_t> members;
    int cabinet = -1;
    uint32_t match = 0;
    bool started = false, in = false;
    {
        std::lock_guard l(g_m);
        in = g.phase == Phase::In;
        if (in && g.matchCab >= 0)
        {
            cabinet = g.matchCab; match = g.match;
            started = g.matchStarted && !g.overPending;
            for (const Member& m : g.members) if (m.peer != Self()) members.push_back(m.peer);
        }
        if (in && watched >= 0 && watched < kCabinets)
        {
            const Cabinet& c = g.cab[watched];
            table = { c.state == Playing, c.match, { c.seat[0], c.seat[1] } };
        }
    }
    if (cabinet >= 0 || ui.fightShown != std::pair{ cabinet, started })
    {
        ui.fightShown = { cabinet, started };
        lounge_spectate::SetFight(cabinet, match, started, std::move(members));
    }
    if (!in) lounge_spectate::StopWatching();
    lounge_spectate::Tick(table, kVersion);
}

} // namespace

bool IsLoungeRecord(const mm::SessionRecord& record)
{
    for (const mm::Context& c : record.contexts)
        if (c.id == kLoungeContext) return true;
    return false;
}

namespace {
int LobbyOf(const mm::SessionRecord& record)
{
    for (const mm::Context& c : record.contexts)
        if (c.id == kLobbyContext && c.value >= 1 && c.value <= uint32_t(kArenaLobbyCount)) return int(c.value);
    return 1;
}

// ---- the lobby list's players
// WORLD ARENA's lobby list has a fill column: the game writes players * 100 / capacity there, rounded up to a
// multiple of 5 ("100%"; "-----" for a lobby it has no numbers for) - sub_826A5A88, from the entries of the lobby
// list (arena_spike.cpp). Every row shows its lounge's players themselves ("3/32"): those of the lounge this game is
// in, else of the one it would join there (the fullest with room, as Search picks it; 32 when every lounge of the
// lobby is full) - 0 when there is none and this game would host one. Asked when the arena mode opens and every few
// seconds while the list is on screen.
constexpr int64_t kArenaCountMs = 3000;
std::atomic<int> g_arenaPlayers[kArenaLobbyCount];         // by lobby - 1; -1: not known yet (ArenaUnknown)
std::atomic<bool> g_arenaKnown{ false };
std::atomic<bool> g_arenaCounting{ false };
int64_t g_arenaNextMs = 0;                                 // game thread, as g_arenaShown
std::string g_arenaShown[kArenaLobbyCount];                // the text on each row (empty: the game's own)

std::string ArenaWidget(int lobby) { return "MenuItemLobbyCapacity01-0" + std::to_string(lobby); }   // "%sCapacity0%d-0%d": area 1

// The players the list shows for a lobby (1-5); -1: not known yet.
int ArenaPlayers(int lobby)
{
    {
        std::lock_guard l(g_m);
        if (g.phase == Phase::In && g_lobby.load() == lobby) return (std::min)(int(g.members.size()), kArenaCapacity);
    }
    return g_arenaKnown ? g_arenaPlayers[lobby - 1].load() : -1;
}

void ArenaFillShow(PPCContext& ctx, uint8_t* base, bool force)
{
    for (int lobby = 1; lobby <= kArenaLobbyCount; ++lobby)
    {
        const int players = ArenaPlayers(lobby);
        const std::string text = (players < 0 ? std::string("-") : std::to_string(players)) + "/" + std::to_string(kArenaCapacity);
        if (!force && text == g_arenaShown[lobby - 1]) continue;
        g_arenaShown[lobby - 1] = text;
        menu_host::SetText(ctx, base, ArenaWidget(lobby), text);
    }
}
} // namespace

// A lobby of the list was chosen (A): its lounge's page opens - unless every lounge there is full.
void ArenaEnter(PPCContext& ctx, uint8_t* base)
{
    const int lobby = menu_host::Cursor(ctx, base, "MenuLobby01") + 1;
    if (lobby < 1 || lobby > kArenaLobbyCount || ArenaPlayers(lobby) >= kArenaCapacity)
    {
        menu_host::PlaySound(ctx, base, menu_host::SoundCancel);
        return;
    }
    g_lobby = lobby;
    ui.arena = true;
    std::fprintf(stderr, "[lounge] opened from the arena's lobby list: lobby %d\n", lobby);
    menu_host::ShowFrame(ctx, base, kFrame);
}

void ArenaFillDrawn(PPCContext& ctx, uint8_t* base) { ArenaFillShow(ctx, base, true); }

void ArenaCount()
{
    if (g_arenaCounting.exchange(true)) return;
    std::thread([] {
        XSocketStartTransport();
        int most[kArenaLobbyCount] = {};
        bool any[kArenaLobbyCount] = {}, room[kArenaLobbyCount] = {};
        for (const mm::SessionRecord& r : mm::List(32))
        {
            if (!IsLoungeRecord(r) || r.hostPeer == Self()) continue;
            const int k = LobbyOf(r) - 1;
            any[k] = true;
            if (r.filledPublic < uint32_t(kArenaCapacity)) { room[k] = true; most[k] = (std::max)(most[k], int(r.filledPublic)); }
        }
        for (int k = 0; k < kArenaLobbyCount; ++k) g_arenaPlayers[k] = any[k] && !room[k] ? kArenaCapacity : most[k];
        g_arenaKnown = true;
        g_arenaCounting = false;
    }).detach();
}

void PeerMessage(uint64_t from, const uint8_t* data, size_t size)
{
    lounge_view::state::netReceived += size;
    if (size < 2 || data[0] != kVersion) return;
    if (lounge_spectate::Handle(from, data, size)) return;
    Reader r(data + 2, size - 2);
    const Msg type = Msg(data[1]);
    std::vector<Out> out;
    {
        std::lock_guard l(g_m);
        if (g.host && g.phase == Phase::In)
        {
            HostHandleLocked(from, type, r, out);
        }
        else if (from == g.hostPeer && (g.phase == Phase::In || g.phase == Phase::Joining))
        {
            g.hostHeardMs = NowMs();
            switch (type)
            {
            case Snapshot:
            {
                // the old host's name, from the member list the snapshot replaces
                const std::string oldName = g.migrating && !g.tried.empty() ? NameOf(g.tried.front()) : std::string();
                const bool applied = ApplySnapshotLocked(r);
                if (g.phase == Phase::In)
                {
                    // timed out by this host (a long stall): back in with a Hello, before the silence timer runs out
                    const int64_t t = NowMs();
                    if (applied && g.closePending && MemberOf(Self()))
                    {
                        // let in again (a seat came free): the close that waited for the walk is off
                        g.closePending = false;
                        g.closePendingWhy.clear();
                        std::fprintf(stderr, "[lounge] back in the host's member list: close cancelled\n");
                    }
                    if (applied && !MemberOf(Self()) && t >= g.nextHelloMs)
                    {
                        std::fprintf(stderr, "[lounge] not in the host's member list: rejoining\n");
                        out.push_back({ from, HelloBytes() });
                        g.nextHelloMs = t + kPingMs;
                    }
                }
                else if (g.phase == Phase::Joining && applied)
                {
                    g.phase = Phase::In;
                    if (!g.migrating)
                        std::fprintf(stderr, "[lounge] in %016llX's lounge (%zu players)\n", (unsigned long long)from, g.members.size());
                    else
                    {
                        g.migrating = false;
                        std::fprintf(stderr, "[lounge] rejoined after host migration: in %016llX's lounge (%zu players)\n",
                                     (unsigned long long)from, g.members.size());
                        // the new host's line, should its ChatOut have come while this game still had the old host
                        const std::string line = oldName + " left. " + NameOf(from) + " hosts the lounge.";
                        if (g.chat.empty() || g.chat.back().name != "LOUNGE" || g.chat.back().text != line) AddChatLocked("LOUNGE", line);
                        // a report the old host never counted (or that Request dropped while joining): to the new host
                        const int i = g.resultCab;
                        if (i >= 0 && i < kCabinets && g.cab[i].state == Playing && g.cab[i].match == g.resultMatch)
                        {
                            Writer w(Result);
                            w.U8(uint8_t(i));
                            w.U32(g.resultMatch);
                            w.U64(g.resultWinner);
                            out.push_back({ from, w.b });
                            std::fprintf(stderr, "[lounge] resent result: cabinet %s match %u winner %016llX\n", CabinetName(i).c_str(),
                                         g.resultMatch, (unsigned long long)g.resultWinner);
                        }
                    }
                }
                break;
            }
            case PosesMsg:
            {
                // every pose the host knows; a member it leaves out has none any more
                const int64_t t = NowMs();
                const int count = r.U8();
                for (Member& m : g.members) m.poseMs = 0;
                for (int k = 0; k < count && r.ok; ++k)
                {
                    const uint64_t peer = r.U64();
                    uint8_t wire[lounge_pose::WireSize];
                    for (uint8_t& b : wire) b = r.U8();
                    lounge_pose::Pose pose;
                    if (!r.ok || !lounge_pose::Read(wire, sizeof(wire), pose)) break;
                    for (Member& m : g.members)
                        if (m.peer == peer) { m.pose = pose; m.poseMs = t; }
                }
                break;
            }
            case ChatOut:
            {
                const std::string name = Clean(r.Str(), profiles::kMaxName), text = Clean(r.Str(), kChatLength);
                if (r.ok) AddChatLocked(name, text);
                break;
            }
            case Start:
            {
                const int i = r.U8();
                const uint32_t match = r.U32();
                const uint64_t opponent = r.U64();
                if (!r.ok || i >= kCabinets) break;
                g.matchStage = r.at < r.n ? r.U8() : kStageRandom;
                g.startPending = true;
                g.matchCab = i;
                g.match = match;
                g.opponent = opponent;
                g.matchStarted = g.pinFailed = g.notStartedSent = false;
                // as the host's next snapshot will say: a snapshot from before it is not "the cabinet reopened"
                g.cab[i].state = Playing;
                g.cab[i].match = match;
                break;
            }
            case Closed:
            {
                const std::string why = Clean(r.Str(), 60);
                if (g.migrating)
                {
                    // the elected game refused (not in a lounge any more): the next one on the upkeep
                    g.joinUntilMs = 0;
                    std::fprintf(stderr, "[lounge] %016llX refused as new host: %s\n", (unsigned long long)from, why.c_str());
                }
                else if (g.phase == Phase::In && MemberOf(Self()))
                {
                    // the host left: members and cabinets kept for the election (Upkeep, main thread); a game left out
                    // of the list (its Hello again answered "full") closes instead, as before
                    g.hostLeft = true;
                    std::fprintf(stderr, "[lounge] host left: %s\n", why.c_str());
                }
                else if (g.phase == Phase::In)
                {
                    // possibly in a match: closed by the upkeep once the walk is over (ui is main-thread state)
                    g.closePending = true;
                    g.closePendingWhy = why;
                }
                else
                {
                    g.closedWhy = why;
                    g.phase = Phase::Off;
                    g.members.clear();
                    std::fprintf(stderr, "[lounge] closed: %s\n", g.closedWhy.c_str());
                }
                break;
            }
            default:
                break;
            }
        }
        else if (type == Hello && g.phase != Phase::In && !g.migrating)
        {
            // someone found a lounge record of ours that is gone, or came while this game still searches (not while
            // migrating: a member that elected this game waits, it may still promote; its Hello comes again)
            Writer w(Closed);
            w.Str("That lounge is gone. Try again.");
            out.push_back({ from, w.b });
        }
    }
    SendAll(out);
}

void MatchWinner(int side)
{
    std::lock_guard l(g_m);
    if (g.matchCab < 0) return;
    g.winnerSide = side;
    std::fprintf(stderr, "[lounge] match end: side %d won\n", side);
}

void MatchStarted()
{
    std::lock_guard l(g_m);
    if (g.matchCab < 0) return;
    g.matchStarted = true;
    g.pinFailed = false;
    std::fprintf(stderr, "[lounge] cabinet %s: match %u started\n", CabinetName(g.matchCab).c_str(), g.match);
}

void PinFailed()
{
    std::lock_guard l(g_m);
    if (g.matchCab < 0 || g.matchStarted) return;
    g.pinFailed = true;
}

void MatchOver(bool ended)
{
    std::lock_guard l(g_m);
    if (g.matchCab < 0) return;
    g.overPending = true;
    g.overEnded = ended;
}

// The player's own music in the lounge (lounge_music.h). In: the game's music stops and the file plays. Out: the file
// stops, and on the way back to the menus (not to a cabinet's match, whose stage starts its own track) the menu's
// track plays again - the game does not start it itself, it never knew it had stopped.
void LoungeMusic(PPCContext& ctx, uint8_t* base, bool in)
{
    if (!lounge_music::Wanted()) return;
    const PPCContext saved = ctx;
    if (in)
    {
        __imp__sub_82649F28(ctx, base);
        lounge_music::Start();
    }
    else
    {
        lounge_music::Stop();
        uint32_t holder, track, a, b;
        if (ui.walk == Walk::None && lounge_music::Held(holder, track, a, b))
        {
            ctx.r3.u64 = holder; ctx.r4.u64 = track; ctx.r5.u64 = a; ctx.r6.u64 = b;
            __imp__sub_8264B048(ctx, base);
        }
    }
    ctx = saved;
}

void Frame(PPCContext& ctx, uint8_t* base)
{
    // the lounge's share of the game thread's frame, for the metrics overlay (F3)
    struct Timer
    {
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        ~Timer() { lounge_view::state::updateMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count(); }
    } timer;
    const std::string reported = menu_host::CurrentFrame(ctx, base);
    if (reported != ui.candidate) { ui.candidate = reported; ui.candidateFrames = 0; }
    else if (ui.candidateFrames < 8) ++ui.candidateFrames;
    if (ui.candidateFrames == 8 && ui.candidate.rfind("Frame", 0) == 0 && ui.candidate != ui.frame)
    {
        ui.frame = ui.candidate;
        ui.frameSinceMs = NowMs();
        if (ui.frame == kMatchResultFrame) { ui.resultSteps = 0; ui.resultCursorSeen = false; }
        if (ui.walk != Walk::None) std::fprintf(stderr, "[lounge] walk %d: frame %s\n", int(ui.walk), ui.frame.c_str());
        if (ui.frame == kOnlineMenu) ui.arena = false;
    }
    const std::string& frame = ui.frame;

    // the lobby list's players (LOBBY 1's row)
    if (frame == kArenaLobbies)
    {
        if (const int64_t t = NowMs(); t >= g_arenaNextMs) { g_arenaNextMs = t + kArenaCountMs; ArenaCount(); }
        ArenaFillShow(ctx, base, false);
    }
    else for (std::string& shown : g_arenaShown) shown.clear();

    // a match to walk to, and the way back
    {
        bool start = false, over = false;
        int cab = -1;
        uint32_t match = 0;
        uint64_t opponent = 0, winner = 0;
        {
            std::lock_guard l(g_m);
            // not while this game still walks back from its last match (the next one at the same cabinet): it waits
            if (g.startPending && ui.walk == Walk::None)
            {
                g.startPending = false;
                start = true;
                opponent = g.opponent;
                g.winnerSide = -1;
            }
            if (g.overPending)
            {
                g.overPending = false;
                over = true;
                cab = g.matchCab;
                match = g.match;
                // the side numbers follow the room: its host (the lower peer id, ranked::BeforeSearch) plays side 0
                const int mySide = Self() < g.opponent ? 0 : 1;
                if (g.winnerSide == 0 || g.winnerSide == 1) winner = g.winnerSide == mySide ? Self() : g.opponent;
                g.matchCab = -1;
                // kept for a new host, should this one leave before it counts it
                g.resultCab = cab;
                g.resultMatch = match;
                g.resultWinner = winner;
            }
        }
        if (start)
        {
            ranked::PlanLoungeMatch(opponent);
            ui.lastOpponent = opponent;
            ui.pickPresses = 0; ui.picksSeen = 0; ui.pickDone = false; ui.pickState = ~0u;
            ui.pickReplay = ui.keepFighters && ui.pickCount > 0;
            ui.walk = Walk::LeavePage;
            ui.pendingPageLogged = false;
            ui.walkUntilMs = NowMs() + 30000;
            ui.nextPulseMs = NowMs() + 300;
            std::fprintf(stderr, "[lounge] match against %016llX: walking to PLAYER MATCH\n", (unsigned long long)opponent);
            toast::Note n;
            n.title = "FIGHTING LOUNGE";
            n.lines = { "Both players are ready.", "Starting the match..." };
            toast::Show(n, 5000);
        }
        if (over)
        {
            Writer w(Result);
            w.U8(uint8_t(cab));
            w.U32(match);
            w.U64(winner);
            Request(w);
            ui.walk = Walk::Back;
            ui.resultSteps = 0;
            ui.resultCursorSeen = false;
            ui.walkUntilMs = NowMs() + 60000;
            ui.nextPulseMs = NowMs() + 4000;              // the result screens first
            std::fprintf(stderr, "[lounge] cabinet match over (winner %016llX): walking back\n", (unsigned long long)winner);
        }
    }
    // InMatch / Abort: how long off the search screens (OffSearchMs)
    if (ui.walk == Walk::InMatch || ui.walk == Walk::Abort)
    {
        const bool window = menu_host::WindowShowing(ctx, base);
        const bool joinPending = ranked::LoungeJoinPending();
        if (joinPending && reported == kQuickMatchFrame && !ui.pendingPageLogged)
        {
            ui.pendingPageLogged = true;
            std::fprintf(stderr, "[lounge] debug: BEGIN SEARCH's page while the pinned join search is out (window %d, walk %d)\n",
                         int(window), int(ui.walk));
        }
        const bool off = reported.rfind("Frame", 0) == 0 && !window && !joinPending;
        if (!off) ui.offSinceMs = 0;
        else if (!ui.offSinceMs) ui.offSinceMs = NowMs();
    }
    else ui.offSinceMs = 0;
    // a match that will not start: its pin failed here, or the host reopened the cabinet (the other player's pin failed
    // or its search was cancelled). The cabinet's match number tells a snapshot from before Start apart; a match that
    // started is never aborted (a normal end opens the cabinet while the slower player still is on its result screens).
    {
        bool failed = false, reopened = false;
        {
            std::lock_guard l(g_m);
            if (g.matchCab >= 0 && !g.matchStarted)
            {
                failed = g.pinFailed;
                const Cabinet& c = g.cab[g.matchCab];
                reopened = g.phase == Phase::In && (c.match == g.match ? c.state != Playing : int32_t(c.match - g.match) > 0);
            }
            g.pinFailed = false;
        }
        const bool toMatch = ui.walk == Walk::LeavePage || ui.walk == Walk::ToPlayerMatch || ui.walk == Walk::ToQuickMatch ||
                             ui.walk == Walk::Searching || ui.walk == Walk::InMatch;
        if ((failed || reopened) && toMatch) StartAbort(failed ? "the pinned search failed" : "the host reopened the cabinet", failed);
    }
    WalkFrame(ctx, base, frame);
    // the walk's end (back in the lounge, or given up) ends the pin; a match that never started is reported
    if (ui.walk == Walk::None && ui.lastWalk != Walk::None)
    {
        ReportNotStarted("the walk ended");
        ranked::EndLoungePlan("the walk ended");
    }
    ui.lastWalk = ui.walk;
    {
        bool cabinet, in;
        {
            std::lock_guard l(g_m);
            cabinet = g.matchCab >= 0;
            in = g.phase != Phase::Off;
        }
        const bool back = ui.walk == Walk::Back || ui.walk == Walk::ToLounge;   // both give up in time (walkUntilMs)
        g_walkActive.store(in && ui.walk != Walk::None && (cabinet || back));
    }

    // the page
    if (frame == kFrame)
    {
        if (!ui.pageUp)
        {
            ui.pageUp = true;
            ui.settle = 2;
            ui.drawn = false;
            ui.top = 0;
            ui.prev = HostControllerButtons();           // the A that opened the page is not ours
            ui.overlayInput = false;
            ui.quit = false;
            ui.pause = 0;
            ui.viewTickMs = 0;
            {
                std::lock_guard l(g_m);
                if (g.phase == Phase::Off) { ui.local = {}; ui.grid = true; ui.selected = 0; ui.seatCab = -1; ui.lastOpponent = 0; }
            }
            Enter();
            LoungeMusic(ctx, base, true);
        }
        PageFrame(ctx, base);
    }
    else if (ui.pageUp && frame.rfind("Frame", 0) == 0)
    {
        ui.pageUp = false;
        LoungeMusic(ctx, base, false);
        // left by B (not on the way to a match): out of the lounge
        if (ui.walk == Walk::None) LeaveLounge();
    }
    if (!ui.pageUp) ui.mask = 0xFFFF;
    // out of ONLINE MODE altogether
    if (frame == "FrameMainMenu" && ui.walk == Walk::None) LeaveLounge();
    Upkeep();
    lounge_view::state::pageUp = ui.pageUp;
    if (lounge_view::state::fighterChosen.exchange(false)) display_settings::SetLoungeFighter(lounge_view::state::fighter.load());
    if (!ui.pageUp && ui.fighterMenu)                     // the page closed under the menu: as if cancelled
    {
        lounge_view::state::fighter = ui.fighterBefore;
        ui.fighterMenu = false;
        lounge_view::state::fighterMenu = false;
    }
    SpectateFrame();
    PublishRemotes();
    if (!ui.pageUp || ui.walk != Walk::None)
        lounge_view::Publish({});
    else
    {
        SendPose();
        auto view = LoungeView();
        view.visible = view.visible && !menu_host::WindowShowing(ctx, base) && frame == reported && ui.settle == 0;
        view.prompts = int(button_prompts::Current());
        view.keepFighters = ui.keepFighters;
        lounge_view::PublishAvatar(ui.local);
        lounge_view::Publish(view);
    }
}

uint16_t GameButtonMask() { return ui.mask.load(); }

void KeyHints(PPCContext& ctx, uint8_t* base)
{
    if (!ui.pageUp || !ui.drawn) return;
    const int c = menu_host::Cursor(ctx, base, kMenu);
    if (c >= 0 && ui.top + c >= 1) menu_host::KeyHint(ctx, base, kHintX, "LEAVE CABINET");
}

bool CabinetWalkActive() { return g_walkActive.load(); }

int MatchStage()
{
    std::lock_guard l(g_m);
    return g.matchCab >= 0 && StageAt(g.matchStage) >= 0 ? int(g.matchStage) : -1;
}

} // namespace lounge

// The stage draw of a found match (r3: where the drawn stage goes; QUICK MATCH's only call is sub_82612D58's at
// 0x82612DDC, which puts it in S+772 right after and sends this PC's entry). A cabinet's match with a chosen stage
// takes that one on both PCs - the game host's is the match's. The draw itself runs as always: the game's random
// numbers step as in every match.
PPC_FUNC(sub_82668C90)
{
    const uint32_t lr = uint32_t(ctx.lr);
    __imp__sub_82668C90(ctx, base);
    if (lr != 0x82612DE0u) return;
    const int stage = lounge::MatchStage();
    if (stage < 0 || !ctx.r3.u32) return;
    std::fprintf(stderr, "[lounge] stage: the cabinet's choice %d in place of the game's draw %d\n", stage, int32_t(PPC_LOAD_U32(ctx.r3.u32)));
    PPC_STORE_U32(ctx.r3.u32, uint32_t(stage));
}

// The arena lobby list's fill column was written (every lobby's percentage, or "-----"): LOBBY 1's row takes the
// lounge's players in its place ("the lobby list's players" above).
PPC_FUNC(sub_826A5A88)
{
    __imp__sub_826A5A88(ctx, base);
    lounge::ArenaFillDrawn(ctx, base);
}
