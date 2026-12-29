#pragma once
#include <cstdint>
// Fighters past the game's own roster (added_fighters.cpp).
namespace added_fighters {
bool Active();      // some are installed: offline and in ULTIMATE ONLINE (ultimate_online.h) only
uint32_t Fingerprint();   // which, in their order, with the files a fight depends on (0: none)
bool Has(uint8_t* base, uint32_t id);      // select id of one of them (sub_82276760, classic_offline.cpp: selectable)
void SideIds(uint8_t* base, uint32_t at, uint32_t side);    // the ids of a side of the match (at), as picked
}
