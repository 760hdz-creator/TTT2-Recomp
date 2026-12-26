// PAIR PLAY with a friend (coop_play.h): OFFLINE MODE's Y key invites a Steam friend who is in the game, the friend is
// asked, and both are told what happens. An invite from anyone who is not a Steam friend is never shown: any Steam
// player can send this game a packet.
#include "coop_play.h"
#include "menu_host.h"
#include "online_2v2.h"
#include "steam_net.h"
#include "sys_ui.h"
#include "toast.h"
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

bool XSessionAnyActive();                                 // xsession.cpp

namespace coop {
namespace {

constexpr const char* kOfflineMenu = "FrameMode002-01";
constexpr uint32_t kHintY = 57382;
constexpr uint16_t kButtonY = 0x8000;
constexpr int kSettle = 30;                               // frames a menu must stay to count (server_ui.cpp has why)
constexpr size_t kPerPage = 5;

std::atomic<bool> g_offer{ false };

// ---- the game's main thread only
struct List { std::mutex m; bool done = false; std::vector<steamnet::FriendInfo> friends; };
std::shared_ptr<List> g_list;                             // Steam is asked: for the picker, or for who invites
bool g_listForInvite = false;
int g_listTries = 0;
State g_last = State::Off;
std::string g_frame;
int g_calm = 0;
uint16_t g_buttons = 0;
bool g_asked = false;                                     // the invite's question is on screen

std::string Safe(const std::string& name)                 // the game's text system has '~' and '%' as marks
{
    std::string out;
    for (const unsigned char c : name) if (c >= 0x20 && c < 0x7F && c != '~' && c != '%') out.push_back(char(c));
    if (out.size() > 24) out = out.substr(0, 21) + "...";
    return out.empty() ? "STEAM FRIEND" : out;
}
void Note(const std::string& title, std::vector<std::string> lines, int ms)
{
    toast::Note n;
    n.title = title;
    n.lines = std::move(lines);
    toast::Show(n, ms);
}
void AskSteam(bool forInvite)
{
    g_list = std::make_shared<List>();
    g_listForInvite = forInvite;
    std::thread([list = g_list] {
        std::vector<steamnet::FriendInfo> friends = steamnet::Friends(4000);
        // TTT2_COOP_FRIEND=<peer> (tests, no Steam): a friend who is in the game
        if (const char* e = std::getenv("TTT2_COOP_FRIEND")) friends.push_back({ std::strtoull(e, nullptr, 16), "Test Friend", true });
        std::lock_guard l(list->m);
        list->friends = std::move(friends);
        list->done = true;
    }).detach();
}
void Info(const std::string& text)
{
    SysUiMessageBox b;
    b.text = text;
    b.buttons = { "OK" };
    b.cancel = 0;
    SysUiShowMessageBox(std::move(b));
}
void Pick(std::vector<steamnet::FriendInfo> friends, size_t page)
{
    const size_t first = page * kPerPage, last = (std::min)(friends.size(), first + kPerPage);
    SysUiMessageBox b;
    b.text = "BETA: play PAIR PLAY with a friend against the CPU.\nYour friend sees your game and has controller 2.";
    for (size_t i = first; i < last; ++i) b.buttons.push_back(Safe(friends[i].name));
    const bool more = friends.size() > kPerPage;
    if (more) b.buttons.push_back("MORE FRIENDS");
    b.buttons.push_back("CANCEL");
    b.cancel = int(b.buttons.size()) - 1;
    b.done = [friends, first, last, more, page](int choice) {
        const size_t pick = size_t(choice);
        if (more && pick == last - first) { Pick(friends, last < friends.size() ? page + 1 : 0); return; }
        if (pick >= last - first) return;
        const steamnet::FriendInfo& f = friends[first + pick];
        if (Invite(f.id, Safe(f.name))) Note("PLAY WITH A FRIEND", { "Inviting " + Safe(f.name) + "..." }, 60000);
        else Note("PLAY WITH A FRIEND", { "Not possible right now." }, 5000);
    };
    SysUiShowMessageBox(std::move(b));
}
void Listed(bool free)
{
    if (!g_list) return;
    std::vector<steamnet::FriendInfo> friends;
    {
        std::lock_guard l(g_list->m);
        if (!g_list->done || (!g_listForInvite && !free)) return;
        friends = std::move(g_list->friends);
    }
    g_list.reset();
    if (g_listForInvite)
    {
        const auto f = std::find_if(friends.begin(), friends.end(), [](const auto& x) { return x.id == Friend(); });
        if (Current() != State::Invited) return;
        if (friends.empty() && ++g_listTries < 3) { AskSteam(true); return; }        // Steam did not answer in time
        if (f == friends.end()) { std::fprintf(stderr, "[coop] not a friend: not shown\n"); Answer(false); return; }
        Named(Safe(f->name));
        Note("PAIR PLAY", { Safe(f->name) + " invites you to play against the CPU." }, 60000);
        return;
    }
    std::erase_if(friends, [](const auto& f) { return !f.inGame; });
    if (friends.empty()) Info("None of your Steam friends is in the game right now.");
    else Pick(std::move(friends), 0);
}
void Told(State now)                                      // the state changed
{
    const std::string name = FriendName();
    if (g_asked && now != State::Invited) { SysUiDismissBox(); g_asked = false; }
    if (now == State::Host)
        Note("PLAY WITH A FRIEND", { name + " has controller 2.", "Choose PAIR PLAY and stand on the same side." }, 10000);
    else if (now == State::Guest)
        Note("PLAY WITH A FRIEND", { "You are in " + name + "'s game.", "Hold BACK to leave." }, 10000);
    else if (now == State::Off)
    {
        if (name.empty()) toast::Hide();                  // an invite nobody was told about
        else if (HostPlaysBoth()) Note("PLAY WITH A FRIEND", { EndText(), "You play both fighters now." }, 8000);
        else Note("PLAY WITH A FRIEND", { EndText() }, 6000);
    }
    else if (now == State::Invited) { g_listTries = 0; AskSteam(true); }
}

} // namespace

void Frame(PPCContext& ctx, uint8_t* base)
{
    const std::string frame = menu_host::CurrentFrame(ctx, base);
    const bool calm = frame == g_frame && frame.rfind("Frame", 0) == 0 && !menu_host::WindowShowing(ctx, base) && !online2v2::PlacesActive();
    g_calm = calm ? (std::min)(g_calm + 1, kSettle) : 0;
    g_frame = frame;
    const bool free = g_calm >= kSettle && !SysUiBoxBusy() && !SysUiOwnsInput();
    const uint16_t buttons = HostControllerButtons(), pressed = buttons & ~g_buttons;
    g_buttons = buttons;

    const State now = Current();
    if ((g_calm >= kSettle && (frame == kOfflineMenu || frame == "FrameMainMenu")) || XSessionAnyActive()) BackInMenus();
    if (now != g_last) { g_last = now; Told(now); }
    Listed(free);
    if (now == State::Invited && !g_list && !g_asked && free && !FriendName().empty())
    {
        SysUiMessageBox b;
        b.text = FriendName() + " invites you to PAIR PLAY (BETA) against the CPU.\nYou see their game and play with controller 2.";
        b.buttons = { "JOIN", "NO" };
        b.cancel = 1;
        b.done = [](int choice) { g_asked = false; Answer(choice == 0); };
        g_asked = SysUiShowMessageBox(std::move(b));
    }
    const bool offer = free && frame == kOfflineMenu && now == State::Off && !g_list && !XSessionAnyActive() &&
                       (steamnet::Running() || std::getenv("TTT2_COOP_FRIEND"));
    g_offer = offer;
    if (!offer) return;
    menu_host::KeyHint(ctx, base, kHintY, "PLAY WITH A FRIEND (BETA)");
    if (pressed & kButtonY) { menu_host::PlaySound(ctx, base, menu_host::SoundDecide); AskSteam(false); }
}
uint16_t GameButtonMask() { return g_offer ? uint16_t(~kButtonY) : uint16_t(0xFFFF); }

} // namespace coop
