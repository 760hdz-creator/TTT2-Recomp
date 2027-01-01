#pragma once
#include <cstdint>
#include <string>
struct PPCContext;
// ULTIMATE ONLINE: its own row of the ONLINE MODE menu for players with added fighters (added_fighters.h). Its rooms are met
// only by players with the same ones; every other online mode stays the game's own roster.
namespace ultimate {
bool Mode();                 // its pages are open: what is created, searched for and picked there is ULTIMATE ONLINE's
bool Room();                 // this PC is in one of its rooms, or on its pages without a room yet: added fighters can be picked
uint32_t Fingerprint();      // the installed added fighters, as far as a fight depends on them (0: none installed)
void Frame(PPCContext& ctx, uint8_t* base, const std::string& frame);
std::string PagesText(uint32_t id);       // the Player Match pages' help lines while it has them open
// A room that was asked for by an invite, a Discord Join or its number: false when its fighters are not this PC's (0: an
// ordinary room, always true). Tells the player why.
bool CanJoin(uint32_t room);
// A room packet that is a player's list of added fighters (true: it was; online_2v2.cpp hands the packets round).
bool RosterReceive(uint64_t from, const uint8_t* data, size_t size);
}
