// ONLINE MODE -> FIGHTING LOUNGE (TTT2 Fighting Lounge beta 0.0.1, a work in progress toward a 3D lounge - see
// FIGHTING_LOUNGE.md): a room the players of the network share, with
// 20 cabinets (01..20) and a text chat for everyone in it. A cabinet seats two players and keeps a queue; when both
// seated players are ready, their games play an unranked PLAYER MATCH against each other (ranked::PlanLoungeMatch: the next
// QUICK MATCH search pins them together, the online menus are walked there by button pulses), then go back to the lounge.
// The winner stays seated and the next queued player takes the loser's seat (the loser joins the back of the queue).
//
// One game hosts the lounge: it publishes a session record marked as a lounge (never one the game's own searches
// find) and decides every seat and queue; the others send it requests and get its whole state back. Messages go
// over the transport's reliable channel (xsocket.cpp Op::Lounge). Beta limit: one lounge per network (the first
// game in hosts it). The lounge does not close when its host leaves it: the lowest peer id of the last snapshot
// takes over as host (a member that does not answer is passed over).
//
// The page is a copy of the online menus' Search Session page (menu_doc.cpp AddLoungeFrame, as the server list):
// row 1 LOUNGE CHAT (A: type a message), rows 2..21 the cabinets (A: sit / queue / ready, X: leave), 8 on screen
// and scrolled here past either end.
#pragma once
#include "kernel_shared.h"
#include "matchmaking.h"
#include <cstddef>
#include <cstdint>

namespace lounge {

// The transport thread: a lounge message from `from` (xsocket.cpp).
void PeerMessage(uint64_t from, const uint8_t* data, size_t size);
// The game's main thread, every frame (menu_ext.cpp UiFrame): the page, the lounge's upkeep, the walk to a match.
void Frame(PPCContext& ctx, uint8_t* base);
// lib::LoungeArenaEnter (menu_ext.cpp): a lobby of WORLD ARENA's list was chosen - the lounge's page opens in the arena mode.
void ArenaEnter(PPCContext& ctx, uint8_t* base);
// WORLD ARENA's lobby list: LOBBY 1-5 are five lounges of kArenaCapacity players each, and every row shows its
// lounge's players ("3/32", lounge.cpp "the lobby list's players"). ArenaCount asks how many there are (a worker
// thread; the arena mode opens: arena_spike.cpp).
constexpr int kArenaCapacity = 32, kArenaLobbyCount = 5;
void ArenaCount();
void ArenaFillDrawn(PPCContext& ctx, uint8_t* base);   // the game wrote the list's fill column (the hook of sub_826A5A88)
// The stage the players of this game's cabinet match chose (the game's stage number; -1: none, the game draws one).
int MatchStage();
// The buttons the game may see (0xFFFF = all): the page answers A / X itself and scrolls at its ends.
uint16_t GameButtonMask();
// The page's key hints, in front of its own (menu_ext.cpp NativeLoungeKeyInfo).
void KeyHints(PPCContext& ctx, uint8_t* base);
// A session record that is a lounge's (xsession.cpp keeps it out of the game's searches).
bool IsLoungeRecord(const mm::SessionRecord& record);
// A lounge cabinet's match is over (ranked_match.cpp; `ended`: XSessionEnd, else deleted before its end).
void MatchOver(bool ended);
// The match's end (gin_trace.cpp, the ghost step): the side that won.
void MatchWinner(int side);
// ranked_match.cpp (any thread): the cabinet match's session started; its pinned search failed (the guest did not
// find the host's room, or the host's guest never came) - the search is cancelled and the player walked back, and
// the host reopens the cabinet with both players still seated.
void MatchStarted();
void PinFailed();
// The lounge is walking to, playing or walking back from a cabinet's match (any thread). That match is an unranked
// PLAYER MATCH whose end menu the lounge walks itself: upstream's rematch menu (online_rematch.cpp) stays out of it.
// Only while a cabinet match is pending or started (or the walk back from one, which gives up in time) and the player
// is in the lounge: a walk left behind never keeps a later Player Match from its REMATCH MENU.
bool CabinetWalkActive();

} // namespace lounge
