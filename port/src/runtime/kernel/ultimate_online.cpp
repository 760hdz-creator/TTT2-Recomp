// ULTIMATE ONLINE (ultimate_online.h). The row opens the pages of PLAYER MATCH, as PAIR PLAY's does (online_2v2_pair.cpp).
// A session created there carries the fingerprint of the host's added fighters in its record (matchmaking.h, `ultimate`);
// searches list only the sessions with the searcher's own. Versions without the mode never match such a session: its game
// type and mode are stored mixed with the fingerprint (matchmaking.cpp), and on Steam its lobbies have a protocol of their own.
#include "ultimate_online.h"
#include "added_fighters.h"
#include "menu_doc.h"
#include "menu_host.h"
#include "server_ui.h"
#include <atomic>
#include <cstdio>

uint64_t XSessionCurrentId();                  // xsession.cpp
bool XSessionLocalHosts();
uint32_t XSessionHostUltimate();

namespace ultimate {
namespace {
std::atomic<bool> g_mode{ false }, g_armed{ false };       // armed: the ONLINE MODE menu's cursor is on the row
}

bool Mode() { return g_mode.load(); }
uint32_t Fingerprint() { return added_fighters::Fingerprint(); }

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
    server_ui::Tell(Fingerprint() ? "This is an ULTIMATE ONLINE room.\nIts player has other added fighters, or another version of them."
                                  : "This is an ULTIMATE ONLINE room.\nIt needs the added fighters, which are not installed here.");
    return false;
}

void Frame(PPCContext& ctx, uint8_t* base, const std::string& frame)
{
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
