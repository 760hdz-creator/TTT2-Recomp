#pragma once
#include <cstdint>
// Fighters past the game's own roster (added_fighters.cpp).
namespace added_fighters {
bool Active();      // some are installed: offline and in ULTIMATE ONLINE (ultimate_online.h) only
bool Installed();   // their list file is there (asked before it is read)
uint32_t Fingerprint();   // which, in their order, with the files a fight depends on (0: none)
bool Has(uint8_t* base, uint32_t id);      // select id of one of them (sub_82276760, classic_offline.cpp: selectable)
void SideIds(uint8_t* base, uint32_t at, uint32_t side);    // the ids of a side of the match (at), as picked
// Objects in intros and win poses (added_fighters_props.cpp).
struct Prop { uint32_t bone; char move[32]; float x, z; };
bool Props();                                               // some fighter has one
bool IsPropBone(uint32_t bone);
const Prop* PropOf(uint32_t id, const char* move);          // the one a fighter shows in it
void PlaceProp(uint8_t* base, uint32_t job);                // before a skinning job runs
}
