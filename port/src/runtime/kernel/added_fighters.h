#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
struct PPCContext;
// Fighters past the game's own roster (added_fighters.cpp).
namespace added_fighters {
bool Active();      // some are installed: offline and in ULTIMATE ONLINE (ultimate_online.h) only
bool Installed();   // their list file is there (asked before it is read)
uint32_t Fingerprint();   // which, in their order, with the files a fight depends on (0: none)
// A room's roster (ultimate_online.cpp). Each installed fighter by its code, its place in the list (its id is 64 + place,
// the same on every PC) and the hash of what a fight depends on; Roster: the ones every player of the room has are the only
// ones that can be picked (nullptr: no room, all of them); RosterCount: how many can be, of how many installed.
struct Owned { char code[3]; uint8_t place; uint32_t hash; };
std::vector<Owned> Own();
void Roster(const std::vector<Owned>* common);
size_t RosterCount(size_t* installed);
uint32_t Rules();         // one more whenever a change in the port changes what happens in an added fighter's fight
bool Selectable(uint8_t* base, uint32_t id);
bool SameEverywhere(uint32_t id);      // an installed fighter's id, from a list whose ids are the same on every PC (the server's match results)
// While the select screen shows: the grid cells {column, row} of the fighters the room's roster leaves out (drawn dim by
// fight_overlay.cpp), whether the grid has its fourth row, and a number that changes with them. Any thread.
bool LeftOut(std::vector<std::pair<int, int>>& cells, bool& newRow, uint32_t& generation);      // false: an added fighter the room's roster leaves out
// Customize's character grid (menu_ext.cpp tells the screen and asks once a frame while the key hints are printed):
// the hint for X while the cursor is on a fighter with other versions that have a wardrobe, nullptr: none. X is read here.
void CustomizeScreen(const std::string& name);
const char* CustomizeGridFrame(PPCContext& ctx, uint8_t* base);
// Customize: the fighter is an added one the shop dresses, so his costume panel gets a plain costume A (extra_costumes.cpp).
bool CustomizePlain(uint8_t* base, uint32_t id);
bool Has(uint8_t* base, uint32_t id);      // select id of one of them (sub_82276760, classic_offline.cpp: selectable)
void SideIds(uint8_t* base, uint32_t at, uint32_t side);    // the ids of a side of the match (at), as picked
// The costume a player took last of an added fighter, in the game's table while it reads it.
struct RememberedCostume { uint8_t* ours = nullptr; uint32_t at = 0; uint8_t theirs = 0; };
RememberedCostume ShowRemembered(PPCContext& ctx, uint8_t* base, uint32_t side);
void HideRemembered(uint8_t* base, const RememberedCostume& kept);
// Objects in intros and win poses (added_fighters_props.cpp).
// One that stands (hand 0) at x z, or one held: at each key's frame of the move, the object's space to the model's bind pose
// (rows x y z and place, a row vector times them), from where the hand bone carries it.
struct PropKey { int32_t frame; float m[12]; };
// One that moves by itself (a dog): for each frame of the move, each of its own joints' matrix, in the same form, from its
// bind pose to the place the fighter stands in.
struct PropClip { uint32_t joints = 0, frames = 0; std::vector<float> m; };
struct Prop { uint32_t bone; char move[32]; float x, z; uint32_t hand; std::vector<PropKey> keys; std::shared_ptr<const PropClip> clip; };
bool Props();                                               // some fighter has one
bool IsPropBone(uint32_t bone);
bool IsPuppetBone(uint32_t bone);                           // an object that moves by itself
const Prop* PropOf(uint32_t id, const char* move, uint32_t bone);   // on that bone, if a fighter shows it in the move
// Around a skinning job: before it an object gets its matrices; one that moves by itself also gets vertices and matrices of
// its own, given back after it.
struct PropJob { uint32_t job = 0, was[5] = {}, room = 0; };
PropJob PlaceProp(uint8_t* base, uint32_t job);
void PropDone(uint8_t* base, const PropJob& kept);
// Weapons and what moves say of them (added_fighters_weapons.cpp).
constexpr uint32_t kMostWeapons = 32;
// bind, at: where its bone and its points are on the fighter's own skeleton, for the bodies that lack them (placed: known).
struct Weapon
{
    struct Point { uint32_t number, slot; float at[3]; };
    uint32_t bone, parent;
    int summon;
    std::vector<Point> points;
    bool placed;
    float bind[12];                                          // the turn (3 rows of 3), then the place
};
bool AnyWeapons();                                          // some fighter has one
const std::vector<Weapon>* WeaponsOf(uint32_t id);
uint32_t BodyOf(uint32_t player, uint32_t id);               // whose body the fighter in this place wears: his own id, or another's of his name
uint32_t RestSummons(uint32_t id);                          // the summons that stay out, a bit each
// What a property of TTT2's own fighter does to the weapons of the body he wears (a "worn" line of that body's fighter).
struct WornRule { uint32_t id, value, show, hide; bool any; };
const std::vector<WornRule>* WornOf(uint32_t body);
void MoveProperty(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass);
void ArcProperty(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass);   // added_fighters_arcs.cpp
// One much taller than the game's fighters (added_fighters_giant.cpp): how many times a man's size, and how high the
// camera has to see over its feet (mm).
struct Giant { float body = 1, height = 0; };
const Giant* GiantOf(uint32_t id);                          // null: none
bool AnyGiants();
// One with a gauge (added_fighters_gauge.cpp): the most it holds, a stock, what damage gives in percent, a full one's sound (-1: none).
struct GaugeRule { int most = 0, stock = 0, gain[4] = {}, sound = -1; };
bool AnyGauges();
const GaugeRule* GaugeOf(uint32_t id);                      // null: none
const GaugeRule* GaugeOf(const std::string& code);
std::string CodeOf(uint32_t id);
void GaugeProperty(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass);
bool GaugeTest(uint8_t* base, uint32_t player, uint32_t kind, uint32_t value, bool& holds);
void GaugeSituation(uint8_t* base, uint32_t which);
// Damage rules of Tekken 7's (added_fighters_damage.cpp).
void ThrowDamage(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass);
int32_t BlockedDamage(uint8_t* base, uint32_t player);      // of the attacks it blocked in this update
void DamageFrame(uint8_t* base);                            // an update is over
// A fighter's warps (added_fighters_warp.cpp).
void WarpProperty(uint8_t* base, uint32_t player, uint32_t id, uint32_t value, uint32_t pass);
void WarpSituation(uint8_t* base);
void WarpFrame(uint8_t* base);
void WarpColour(uint8_t* base, uint32_t player);
void HoldFrame(uint8_t* base);                              // thrown weapons (added_fighters_weapons.cpp)
void GrowBodies(uint8_t* base, uint32_t player, bool push); // after the game sized them: the 14 hit ones, or the 8 that push
bool GiantShot(uint8_t* base, uint32_t camera, bool ran);   // around a camera animation's frame; false: not a giant's
}
