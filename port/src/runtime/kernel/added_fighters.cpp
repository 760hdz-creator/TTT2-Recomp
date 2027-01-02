// Added fighters: roster places past the game's own 59. <game>\added-fighters.txt names them, one a line:
//     <code> <donor code> [<sex>]       # three letters each; sex 1 = female, 2 = male (none: the donor's)
//     colour <n> <r g b> <r g b>        # of the fighter above: palette number n for player 1 and player 2, 0..1
//     prop <bone> <move> <x> <z>        # an object of its model, shown while the move of that name plays, x to the
//                                       # left and z ahead of the place the fighter stands in, mm (added_fighters_props.cpp)
//                                       # (<bone>: the one in its file; the object's vertices carry the number / 1024 as second weight)
//     puppet <bone> <move> <file>       # one that moves by itself, by a clip of fighters/<code>/ (ReadClip below)
//     held <bone> <move> <hand bone>    # one the fighter holds, and how it lies in the hand from a frame of the move on:
//     key <frame> <12 numbers>          # the object's space to the model's bind pose, four rows of three; between keys mixed
//     wardrobe                          # Customize's shop list has garments for it (the importer put them there)
// and their files are in the archives under names of their own code (<code>.xml .nud .nut .bon .mop .havok.xml .motion
// .moveset .mvl, costume parts as members of <code>/parts/<kind>). Without the file nothing changes.
//
// The game's select ids are 0..62 (59..62: dummy, empty cell, two mobs), 63 = random / none, so fighter k gets id
// 64 + k, records 140 + 2k and 141 + 2k (139 = none), a motion row no fighter has, and a cell after grid 1's 62.
// - Motion rows: five are free (kRows). The next fighters get rows from 69 on, past the table's end: while the game reads
//   the keys of such a row (sub_82590690, sub_825907F8) they are in the spare row 63 and it is told that number.
// - Cells: the top row's free ends, then new columns left and right of the grid (a cursor's place is reckoned from the
//   column and row, both signed), then a new row above the game's three.
// - Records {id, slot, picture place, motion row, sex, init, ..., in use}, 84 bytes: 139 rows at 0x82DC21B8, read only
//   through the getters below. The added ones live in our own memory.
// - sub_82331B50 loads a record's files by the code at 0x82DD1CC8 (63 names, anything past them is refused): it is told
//   id 0 for the first question, and name 0 is ours meanwhile.
// - The file registry (*0x82EE0B5C: code, type -> key) is filled by six functions, sub_8245F628 last; the fighter list
//   ({id, motion row, name, code}) by 63 calls of sub_8247C480, id 62 last.
// - Grid 1 is data: {cells, count} at 0x8200C8C4, a cell = {id, ?, up, down, left, right, column, row}.
// - A side of the select screen (sub_8227DC40, side r4, id r7) keeps a 64-bit mask of the ids still free at +328. An
//   added id shifts out of it, so it never counts as free, and a pick of one changes nothing there. While one is
//   checked it goes under its donor's id with that bit lent, and the record looked up at the end is the added one's.
// - Pictures go by a "picture place" 0..58: tables of labels and texture keys, two frames each of the big portraits, HUD
//   textures. An added fighter answers with its donor's place, and from that question on the donor's rows hold its
//   entries, until the next question about anyone. The select screen's cursors ask about both members before they draw
//   either, so there it has a place of its own far past the tables, where its labels are too (kOwnPlace).
// - Costume colours: rows {id, palette number, colour number} of one list a player, a colour number being a cell of the
//   game's colour grid. The added fighters' rows are put in when a list is read, with numbers of our own (kOwnColour).
// - Voice: one sound bank has a fighter's shouts, sound effects and win quotes. A bank is loaded by its number (262 of
//   them, four belong to no file: kFreeBanks) and played through a table {tone, bank, group, flags} by sound number, so
//   an added fighter gets rows of its own behind the game's and one of the four numbers while it is in a match.
// Offline only: other games do not know the ids (Active() is for the callers that must ask).
#include "added_fighters.h"
#include "kernel_shared.h"
#include "online_2v2.h"
#include "profiles.h"
#include "save_store.h"
#include "ultimate_online.h"
#include <bit>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <mutex>
#include <random>
#include <initializer_list>
#include <iterator>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#define ORIGINAL(f) extern "C" PPC_FUNC(__imp__##f)
ORIGINAL(sub_822761A0); ORIGINAL(sub_822761D0); ORIGINAL(sub_82276200); ORIGINAL(sub_82276218); ORIGINAL(sub_82276270);
ORIGINAL(sub_822762A8); ORIGINAL(sub_822762E0); ORIGINAL(sub_82276310); ORIGINAL(sub_82276348); ORIGINAL(sub_82276380);
ORIGINAL(sub_82276408); ORIGINAL(sub_82276440); ORIGINAL(sub_82276628); ORIGINAL(sub_82331B50); ORIGINAL(sub_8227CC70); ORIGINAL(sub_82719148); ORIGINAL(sub_82467F88); ORIGINAL(sub_824754A8); ORIGINAL(sub_82475680); ORIGINAL(sub_8247C638); ORIGINAL(sub_82590690); ORIGINAL(sub_825907F8); ORIGINAL(sub_822C9538);
ORIGINAL(sub_8227A0D8); ORIGINAL(sub_8227DC40); ORIGINAL(sub_8227DB70); ORIGINAL(sub_8227A190); ORIGINAL(sub_8227E400);
ORIGINAL(sub_82555070); ORIGINAL(sub_82555168); ORIGINAL(sub_82554F08); ORIGINAL(sub_82657DB0); ORIGINAL(sub_82659F48);
ORIGINAL(sub_8245F628); ORIGINAL(sub_8247C480);
ORIGINAL(sub_826417A0); ORIGINAL(sub_82386280); ORIGINAL(sub_82643A08); ORIGINAL(sub_826409E0); ORIGINAL(sub_8262B2D0); ORIGINAL(sub_8262BEE0);  ORIGINAL(sub_82AC4DE0);
ORIGINAL(sub_8227ED80); ORIGINAL(sub_827188A0); ORIGINAL(sub_82718930); ORIGINAL(sub_8227A078); ORIGINAL(sub_8270B2C0); ORIGINAL(sub_827116F0); ORIGINAL(sub_827188B8); ORIGINAL(sub_82725088);
PPC_EXTERN_FUNC(sub_8272B028);   // empties a customised costume file's records
ORIGINAL(sub_825A3318); ORIGINAL(sub_825A2F08); ORIGINAL(sub_825A2DF8); ORIGINAL(sub_82591360); ORIGINAL(sub_82591960);
ORIGINAL(sub_825A55F8); ORIGINAL(sub_825A5300); ORIGINAL(sub_825A6010); ORIGINAL(sub_825A0FD0); ORIGINAL(sub_825A3CD8);
ORIGINAL(sub_8265A3B0); ORIGINAL(sub_82658188); ORIGINAL(sub_825BF5A8); ORIGINAL(sub_8265AA28); ORIGINAL(sub_8265ACA0); ORIGINAL(sub_8256E210); ORIGINAL(sub_8227D5A0); ORIGINAL(sub_8227D6A8); ORIGINAL(sub_8227A800);
ORIGINAL(sub_8225D460); ORIGINAL(sub_82371D80); ORIGINAL(sub_8258CAE8); ORIGINAL(sub_8258CFE0);
ORIGINAL(sub_825933B0); ORIGINAL(sub_825936C0);
ORIGINAL(sub_8227CFC0); ORIGINAL(sub_8235E660); ORIGINAL(sub_8263C598); ORIGINAL(sub_822FAF50); ORIGINAL(sub_822FB4F8); ORIGINAL(sub_822BD040); ORIGINAL(sub_8231EC80);
ORIGINAL(sub_823C0190); ORIGINAL(sub_8249FD28); ORIGINAL(sub_82431E70); ORIGINAL(sub_823D4D38); ORIGINAL(sub_823D11B8);
PPC_EXTERN_FUNC(sub_82653478);   // a side of the match (gin_trace.cpp)
PPC_EXTERN_FUNC(sub_822814A0);   // the block of a side (shop, side)
PPC_EXTERN_FUNC(sub_824724C8);   // copies an entry of the fighter list (to, from)
PPC_EXTERN_FUNC(sub_82276760);   // is a fighter selectable (classic_offline.cpp)
PPC_EXTERN_FUNC(sub_8227B0A8);   // closes a side's costume list and lets its pictures go
PPC_EXTERN_FUNC(sub_82254A08);   // the pads
PPC_EXTERN_FUNC(sub_8228DA18);   // (pads, pad) -> the player's own, 9 to 12
PPC_EXTERN_FUNC(sub_82535D48);   // vector of 12-byte rows: append(vector, &row)
PPC_EXTERN_FUNC(sub_82A827F8);   // resource by key: (list, &key) -> {data, ...}
PPC_EXTERN_FUNC(sub_82429C58);   // CodeString(this, char*)
PPC_EXTERN_FUNC(sub_82336FC0);   // its end
PPC_EXTERN_FUNC(sub_8247DDB0);   // registry: add(this, &code)
PPC_EXTERN_FUNC(sub_8247A628);   // registry: (this, &code, type, &key)
PPC_EXTERN_FUNC(sub_82472220);   // registry: (this, &code, type, &key, index)
PPC_EXTERN_FUNC(sub_823011F8);   // std::string(this, char*)
PPC_EXTERN_FUNC(sub_8259E948);   // plays a sound by number
PPC_EXTERN_FUNC(sub_8259BAD8);   // the bank of a number: {.., +4 how many times loaded}
PPC_EXTERN_FUNC(sub_822659C8);   // the file cache
PPC_EXTERN_FUNC(sub_82A83D48);   // lets a cached file go: (cache, &key)

const char* GameFilesRoot();         // kernel_io.cpp
bool XSessionAnyActive();
namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }

namespace added_fighters {
namespace {

constexpr uint32_t kCodes = 0x82DD1CC8, kRecords = 0x82DC21B8, kRecordSize = 84, kRecordCount = 139, kNoRecord = 139;
constexpr uint32_t kFaceJoints = 31;
constexpr uint32_t kFirstOutfit = 1024;                  // the outfits' numbers in the fighter list
constexpr uint32_t kMotionRows = 0x820A24B0, kGrid1 = 0x8200C8C4, kGridCells = 62, kRegistry = 0x82EE0B5C;
constexpr uint32_t kFirstId = 64, kFirstRecord = 140, kSlots = 2;
constexpr uint32_t kRows[] = { 58, 64, 61, 62, 65 };                     // motion rows no fighter has
constexpr uint32_t kSpareRow = 63, kFirstFarRow = 69;
constexpr struct { int column, row; } kPlaces[] = { { 19, 0 }, { 2, 0 }, { 20, 0 }, { 1, 0 }, { 21, 0 }, { 0, 0 }, { 22, 0 },   // top row's ends
                                                     { 23, 0 }, { -1, 0 }, { 23, 1 }, { -1, 1 }, { 23, 2 }, { -1, 2 }, { 24, 1 },
                                                     { -2, 1 }, { 24, 2 }, { -2, 2 }, { 24, 0 }, { -2, 0 },                        // new columns
                                                     { 12, -1 }, { 10, -1 }, { 13, -1 }, { 9, -1 }, { 14, -1 }, { 8, -1 }, { 15, -1 }, { 7, -1 }, { 16, -1 },
                                                     { 6, -1 }, { 17, -1 }, { 5, -1 }, { 18, -1 }, { 4, -1 }, { 19, -1 }, { 3, -1 }, { 20, -1 }, { 2, -1 },
                                                     { 21, -1 }, { 1, -1 }, { 22, -1 }, { 0, -1 }, { 23, -1 }, { -1, -1 }, { 24, -1 }, { -2, -1 } };   // a new top row
// The new top row is there only while a fighter's place is in it (the importer makes the layouts by the same rule): the
// layouts then have the game's rows one row lower and the '?' over all four, so the cursor's row 1 and the top '?' follow.
constexpr uint32_t kRowlessPlaces = 19, kRandomCell = 54, kCursorRowOne = 0x820D9770;
constexpr uint32_t kCursorAt = 0x43140000, kCursorRowLower = 0x43550000;   // 148.0 and 65.0 more
enum : uint32_t { kId = 0, kSlot = 4, kPicture = 8, kRow = 12, kSex = 16, kInit = 20, kInUse = 80 };

struct Colour { uint32_t palette; float rgb[2][3]; };
// Its bank: the donor's tones first, `quotes` the first win quote's, more shouts and effects at the places given.
struct Voice { uint32_t quotes, shout, shouts, effect, effects, name; };
struct Fighter { std::string code, donor; uint32_t id, row, donorId, records, codeString, sex; std::vector<Colour> colours; Voice voice; std::vector<added_fighters::Prop> props; std::vector<added_fighters::Weapon> weapons; uint32_t rest; added_fighters::Giant giant; added_fighters::GaugeRule gauge; uint32_t donorRow = 0; int version = 0, place = -1; std::string of; uint32_t base = 0; bool wardrobe = false;  std::vector<std::string> outfits; std::vector<std::array<float, 3>> face; std::vector<added_fighters::WornRule> worn; bool absent = false; };
// version: the game it is from (7, 8) when it is another version of a fighter with a cell (`of`, select id `base`); place: its cell, -1 for those
std::vector<Fighter> g_fighters;
bool g_numbered = false;                                 // the list says each id is the one of the fighter's place in the importer's ORDER, the same on every PC
// absent: a fighter this player has not installed. Its line keeps its number, so every fighter has the same id, motion row
// and record on every PC whatever is installed there. A room of ULTIMATE ONLINE has a roster (Roster below): the fighters
// all its players have; the others cannot be picked while it lasts.
std::atomic<uint64_t> g_selectAt{ 0 }, g_selectSince{ 0 };   // the select screen's last frame, and since when it runs
std::atomic<bool> g_rosterOn{ false };
std::atomic<uint64_t> g_roster[2];                // bit k: the fighter with id 64 + k is in the room's roster
bool Allowed(const Fighter& f)
{
    if (f.absent) return false;
    const uint32_t k = f.id - 64;
    return !g_rosterOn.load() || (g_roster[k >> 6 & 1].load() >> (k & 63) & 1);
}
thread_local const Fighter* t_pick = nullptr;     // the one whose pick is being checked
thread_local const Fighter* t_next = nullptr;     // the one who gets a place in Team Battle's next fight (sub_825BF5A8)
bool g_registered = false;
bool g_newRow = false;                            // the select grid has its fourth row
std::atomic<bool> g_gauges{ false };                      // some fighter has a gauge (asked by the renderer too)

// A file's key: CRC-32 with the register starting at zero.
uint32_t Key(const std::string& name)
{
    uint32_t r = 0;
    for (const unsigned char c : name)
    {
        r ^= c;
        for (int i = 0; i < 8; ++i) r = (r >> 1) ^ (r & 1 ? 0xEDB88320u : 0);
    }
    return ~r;
}

uint32_t String(uint8_t* base, const std::string& s)
{
    const uint32_t at = xlive::GuestAlloc(uint32_t(s.size()) + 1);
    if (at) std::memcpy(base + at, s.c_str(), s.size() + 1);
    return at;
}

int FighterOf(const uint8_t* base, const std::string& code)
{
    for (uint32_t id = 0; id < 59; ++id)
        if (code == reinterpret_cast<const char*>(base + GRead32(const_cast<uint8_t*>(base), kCodes + 4 * id))) return int(id);
    return -1;
}

constexpr size_t kMostProps = 128, kMostFighters = 128;

// A puppet's clip: "PUP1", how many joints, how many frames, then for each frame each joint's 12 numbers (added_fighters.h:
// PropClip), little-endian. Its joints are numbered as the object's vertices name them, at most 64.
std::shared_ptr<const added_fighters::PropClip> ReadClip(const std::string& code, const char* name)
{
    static std::map<std::string, std::shared_ptr<const added_fighters::PropClip>> read;       // (several moves play one)
    const std::string path = std::string(GameFilesRoot()) + "/fighters/" + code + "/" + name;
    const auto known = read.find(path);
    if (known != read.end()) return known->second;
    std::shared_ptr<added_fighters::PropClip> clip;
    if (std::FILE* f = std::fopen(path.c_str(), "rb"))
    {
        uint32_t head[3] = {};
        if (std::fread(head, 4, 3, f) == 3 && head[0] == 0x31505550u && head[1] && head[1] <= 64 && head[2] && head[2] <= 3600)
        {
            clip = std::make_shared<added_fighters::PropClip>();
            clip->joints = head[1];
            clip->frames = head[2];
            clip->m.resize(size_t(12) * head[1] * head[2]);
            if (std::fread(clip->m.data(), 4, clip->m.size(), f) != clip->m.size()) clip = nullptr;
        }
        std::fclose(f);
    }
    return read[path] = clip;
}

void Load(uint8_t* base)
{
    FILE* f = std::fopen((std::string(GameFilesRoot()) + "/added-fighters.txt").c_str(), "r");
    if (!f) return;
    char line[160];
    bool added = false;
    while (std::fgets(line, sizeof line, f))
    {
        if (g_fighters.empty() && line[0] == '#' && std::strstr(line, "numbers")) g_numbered = true;
        Colour c;
        if (std::sscanf(line, " colour %u %f %f %f %f %f %f", &c.palette, &c.rgb[0][0], &c.rgb[0][1], &c.rgb[0][2],
                        &c.rgb[1][0], &c.rgb[1][1], &c.rgb[1][2]) == 7)
        {
            if (added && g_fighters.back().colours.size() < 128) g_fighters.back().colours.push_back(c);
            continue;
        }
        Voice v;
        if (std::sscanf(line, " voice %u %u %u %u %u %u", &v.quotes, &v.shout, &v.shouts, &v.effect, &v.effects, &v.name) == 6)
        {
            if (added && v.quotes && (v.quotes | v.shout | v.shouts | v.effect | v.effects | v.name) < 1024) g_fighters.back().voice = v;
            continue;
        }
        if (char word[12]; std::sscanf(line, " %11s", word) == 1 && !std::strcmp(word, "absent"))         // not installed: only its number is kept
        {
            if (added) g_fighters.back().absent = true;
            continue;
        }
        if (char word[12]; std::sscanf(line, " %11s", word) == 1 && !std::strcmp(word, "wardrobe"))       // Customize has garments for it
        {
            if (added) g_fighters.back().wardrobe = true;
            continue;
        }
        added_fighters::Giant g;
        if (std::sscanf(line, " giant %f %f", &g.body, &g.height) == 2)
        {
            if (added && g.body > 1 && g.body <= 4 && g.height > 1900 && g.height <= 8000) g_fighters.back().giant = g;
            continue;
        }
        added_fighters::GaugeRule r;
        if (std::sscanf(line, " gauge %d %d %d %d %d %d %d", &r.most, &r.stock, &r.gain[0], &r.gain[1], &r.gain[2], &r.gain[3], &r.sound) >= 6)
        {
            if (added && r.stock > 0 && r.most >= r.stock && r.most <= 100000) g_fighters.back().gauge = r;
            continue;
        }
        added_fighters::Prop p{};
        if (std::sscanf(line, " prop %u %31s %f %f", &p.bone, p.move, &p.x, &p.z) == 4)
        {
            if (added && p.bone < 512 && g_fighters.back().props.size() < kMostProps) g_fighters.back().props.push_back(p);
            continue;
        }
        if (std::sscanf(line, " held %u %31s %u", &p.bone, p.move, &p.hand) == 3)
        {
            if (added && p.bone < 512 && p.hand && p.hand < 128 && g_fighters.back().props.size() < kMostProps) g_fighters.back().props.push_back(p);
            continue;
        }
        char clip[64] = {};
        if (std::sscanf(line, " puppet %u %31s %63s", &p.bone, p.move, clip) == 3)
        {
            if (!added || p.bone >= 512 || g_fighters.back().props.size() >= kMostProps || std::strpbrk(clip, "/\\:")) continue;
            p.clip = ReadClip(g_fighters.back().code, clip);
            if (p.clip) g_fighters.back().props.push_back(p);
            else std::fprintf(stderr, "[fighters] clip not read: %s\n", clip);
            continue;
        }
        added_fighters::PropKey key;
        if (std::sscanf(line, " key %d %f %f %f %f %f %f %f %f %f %f %f %f", &key.frame, &key.m[0], &key.m[1], &key.m[2], &key.m[3], &key.m[4],
                        &key.m[5], &key.m[6], &key.m[7], &key.m[8], &key.m[9], &key.m[10], &key.m[11]) == 13)
        {
            if (added && !g_fighters.back().props.empty() && g_fighters.back().props.back().hand)
            {
                std::vector<added_fighters::PropKey>& keys = g_fighters.back().props.back().keys;
                if (keys.size() < 64 && (keys.empty() || keys.back().frame < key.frame)) keys.push_back(key);
            }
            continue;
        }
        // weapon <bone> <parent> <summon, -1: always seen> <point>slot> ..   (a bone counts from 800; below 0: one of the model's own, such as wings)
        added_fighters::Weapon w{};
        int used = 0;
        if (std::sscanf(line, " weapon %d %u %d%n", reinterpret_cast<int*>(&w.bone), &w.parent, &w.summon, &used) == 3)
        {
            added_fighters::Weapon::Point at{};
            for (int n = 0; std::sscanf(line + used, " %u>%u%n", &at.number, &at.slot, &n) == 2; used += n) w.points.push_back(at);
            if (added && (w.bone < 50 || int(w.bone) >= -300 && int(w.bone) < 0) && w.parent < 256 && g_fighters.back().weapons.size() < added_fighters::kMostWeapons) g_fighters.back().weapons.push_back(w);
            continue;
        }
        // bind <bone> <turn, 9 numbers> <x> <y> <z>, at <bone> <point> <x> <y> <z>: the weapon's bone and its points on his own skeleton
        float q[12];
        int bone = 0;
        uint32_t point = 0;
        if (std::sscanf(line, " bind %d %f %f %f %f %f %f %f %f %f %f %f %f", &bone, q, q + 1, q + 2, q + 3, q + 4, q + 5, q + 6, q + 7, q + 8, q + 9, q + 10, q + 11) == 13)
        {
            if (added) for (added_fighters::Weapon& o : g_fighters.back().weapons) if (int(o.bone) == bone) { o.placed = true; std::copy(q, q + 12, o.bind); }
            continue;
        }
        if (std::sscanf(line, " at %d %u %f %f %f", &bone, &point, q, q + 1, q + 2) == 5)
        {
            if (added) for (added_fighters::Weapon& o : g_fighters.back().weapons) if (int(o.bone) == bone)
                for (added_fighters::Weapon::Point& p : o.points) if (p.number == point) std::copy(q, q + 3, p.at);
            continue;
        }
        // worn <property, hex> <value, *: any> <+summon | -summon> ..: what a property of TTT2's own fighter of his name shows and hides
        // of this body's weapons when that one wears it
        if (!std::strncmp(line, "worn ", 5))
        {
            added_fighters::WornRule rule{};
            char value[16] = {};
            int at = 0, n = 0, bit = 0;
            if (std::sscanf(line, "worn %x %15s%n", &rule.id, value, &at) == 2)
            {
                rule.any = value[0] == '*';
                rule.value = rule.any ? 0 : uint32_t(std::strtoul(value, nullptr, 0));
                for (char word[8]; std::sscanf(line + at, " %7s%n", word, &n) == 1; at += n)
                    if ((word[0] == '+' || word[0] == '-') && (bit = std::atoi(word + 1)) >= 0 && bit < 32) (word[0] == '-' ? rule.hide : rule.show) |= 1u << bit;
                if (added && g_fighters.back().worn.size() < 64) g_fighters.back().worn.push_back(rule);
            }
            continue;
        }
        if (!std::strncmp(line, "rest ", 5))
        {
            uint32_t bit;
            used = 5;
            for (int n = 0; added && std::sscanf(line + used, " %u%n", &bit, &n) == 1; used += n) if (bit < 32) g_fighters.back().rest |= 1u << bit;
            continue;
        }
        // outfits <code> ..: his other costumes, bodies of their own; the first one goes by his own code
        if (char first[8]; std::sscanf(line, " outfits %7s", first) == 1)
        {
            int at = 0, used = 0;
            char c[8] = {};
            std::sscanf(line, " outfits%n", &at);
            for (; added && std::sscanf(line + at, " %7s%n", c, &used) == 1; at += used)
                if (std::strlen(c) == 3 && FighterOf(base, c) < 0) g_fighters.back().outfits.push_back(c);
            continue;
        }
        // face <joint> <x y z> ..: how far his face joints are from those of TTT2's own fighter of his name, in mm
        if (unsigned joint; std::sscanf(line, " face %u", &joint) == 1)
        {
            int at = 0, used = 0;
            float x, y, z;
            std::sscanf(line, " face %*u%n", &at);
            for (; added && joint < kFaceJoints && std::sscanf(line + at, " %f %f %f%n", &x, &y, &z, &used) == 3; at += used, ++joint)
            {
                g_fighters.back().face.resize(kFaceJoints);
                g_fighters.back().face[joint] = { x, y, z };
            }
            continue;
        }
        // version <7 or 8> <fighter>: chosen in that fighter's costume list, no cell of its own
        int version = 0;
        char of[8] = {};
        if (std::sscanf(line, " version %d %7s", &version, of) == 2)
        {
            if (added && version > 0) g_fighters.back().version = version, g_fighters.back().of = of;
            continue;
        }
        added = false;
        if (g_fighters.size() == kMostFighters) break;
        char code[8] = {}, donor[8] = {};
        unsigned sex = 0;
        if (line[0] == '#' || std::sscanf(line, "%7s %7s %u", code, donor, &sex) < 2) continue;
        const int from = FighterOf(base, donor);
        bool taken = std::strlen(code) != 3 || from < 0 || FighterOf(base, code) >= 0;
        for (const Fighter& o : g_fighters) taken |= o.code == code;
        if (taken) { std::fprintf(stderr, "[fighters] line left out: %s", line); continue; }
        uint32_t record = kRecordCount;
        for (uint32_t r = 0; r < kRecordCount && record == kRecordCount; ++r)
            if (GRead32(base, kRecords + kRecordSize * r) == uint32_t(from) && GRead32(base, kRecords + kRecordSize * r + kInUse) == 1)
                record = r;
        const uint32_t k = uint32_t(g_fighters.size());
        const uint32_t row = k < std::size(kRows) ? kRows[k] : kFirstFarRow + k - uint32_t(std::size(kRows));
        Fighter n{ code, donor, kFirstId + k, row, uint32_t(from), xlive::GuestAlloc(kRecordSize * kSlots), String(base, code), sex, {}, {}, {}, {}, 0 };
        if (record == kRecordCount || !n.records || !n.codeString) continue;
        for (uint32_t s = 0; s < kSlots; ++s)
        {
            const uint32_t at = n.records + kRecordSize * s;
            std::memcpy(base + at, base + kRecords + kRecordSize * record, kRecordSize);
            GWrite32(base, at + kId, n.id);
            GWrite32(base, at + kSlot, s);
            GWrite32(base, at + kRow, n.row);
            if (sex == 1 || sex == 2) GWrite32(base, at + kSex, sex);
        }
        n.donorRow = GRead32(base, kRecords + kRecordSize * record + kRow);
        g_fighters.push_back(n);
        added = true;
    }
    std::fclose(f);
    // One whose fighter is not there (Tekken 8's Claudio without Tekken 7's) has a cell itself.
    int cells = 0;
    for (Fighter& n : g_fighters)
    {
        if (n.absent) { n.version = 0; continue; }
        const int from = n.version ? FighterOf(base, n.of) : -1;
        const auto own = std::find_if(g_fighters.begin(), g_fighters.end(), [&](const Fighter& o) { return n.version && !o.version && o.code == n.of; });
        if (from >= 0) n.base = uint32_t(from);
        else if (own != g_fighters.end()) n.base = own->id;
        else n.version = 0;
        if (n.version) continue;
        if (cells < int(std::size(kPlaces))) n.place = cells++;
        else std::fprintf(stderr, "[fighters] no cell left for %s\n", n.code.c_str());
    }
}
int Cells()
{
    int n = 0;
    for (const Fighter& f : g_fighters) n = std::max(n, f.place + 1);
    return n;
}

// The cells: the game's own copied, ours after them, every row and column a ring again (as the game's own are).
void BuildGrid(uint8_t* base)
{
    struct Cell { uint32_t w[8]; };
    std::vector<Cell> cells(kGridCells);
    const uint32_t from = GRead32(base, kGrid1);
    for (uint32_t i = 0; i < kGridCells; ++i)
        for (uint32_t j = 0; j < 8; ++j) cells[i].w[j] = GRead32(base, from + 32 * i + 4 * j);
    if (Cells() > int(kRowlessPlaces) && GRead32(base, kCursorRowOne) == kCursorAt)
    {
        g_newRow = true;
        cells[kRandomCell].w[7] = uint32_t(-1);
        GWrite32(base, kCursorRowOne, kCursorRowLower);
    }
    const uint32_t to = xlive::GuestAlloc(32 * uint32_t(kGridCells + g_fighters.size()));
    if (!to) return;
    for (const Fighter& f : g_fighters)
    {
        if (f.place < 0) continue;
        Cell c = cells[0];
        const auto place = kPlaces[f.place];
        c.w[0] = f.id;
        c.w[6] = uint32_t(place.column);
        c.w[7] = uint32_t(place.row);
        cells.push_back(c);
    }
    // the neighbour in a direction: the nearest cell on the same line, past the end the farthest the other way
    const auto next = [&](size_t i, int axis, int step) {
        const int line = int(cells[i].w[axis == 6 ? 7 : 6]), at = int(cells[i].w[axis]);
        int best = int(i), bestAt = 0, far = int(i), farAt = at;
        for (size_t j = 0; j < cells.size(); ++j)
        {
            if (j == i || int(cells[j].w[axis == 6 ? 7 : 6]) != line) continue;
            const int d = (int(cells[j].w[axis]) - at) * step;
            if (d > 0 && (best == int(i) || d < bestAt)) best = int(j), bestAt = d;
            if ((int(cells[j].w[axis]) - farAt) * step < 0) far = int(j), farAt = int(cells[j].w[axis]);
        }
        return uint32_t(best != int(i) ? best : far);
    };
    std::vector<Cell> linked = cells;
    int changed = 0;
    for (size_t i = 0; i < cells.size(); ++i)
    {
        const uint32_t to4[4] = { next(i, 7, -1), next(i, 7, 1), next(i, 6, -1), next(i, 6, 1) };
        for (int d = 0; d < 4; ++d)
        {
            changed += i < kGridCells && linked[i].w[2 + d] != to4[d];
            linked[i].w[2 + d] = to4[d];
        }
    }
    for (size_t i = 0; i < linked.size(); ++i)
        for (uint32_t j = 0; j < 8; ++j) GWrite32(base, to + 32 * uint32_t(i) + 4 * j, linked[i].w[j]);
    GWrite32(base, kGrid1, to);
    GWrite32(base, kGrid1 + 4, uint32_t(linked.size()));
    if (std::getenv("TTT2_FIGHTERS_TRACE"))               // (the test scripts walk to a fighter by it)
        for (uint32_t i = 0; i < linked.size(); ++i)
            std::fprintf(stderr, "[fighters] cell %u id %u %s: up %d down %d left %d right %d\n", i, linked[i].w[0],
                         linked[i].w[0] < 63 ? reinterpret_cast<const char*>(base + GRead32(base, kCodes + 4 * linked[i].w[0])) : "added", int(linked[i].w[2]), int(linked[i].w[3]), int(linked[i].w[4]), int(linked[i].w[5]));
    std::fprintf(stderr, "[fighters] select grid: %zu cells, %d links of the game's own cells changed\n", linked.size(), changed);
}

// The keys of a fighter's motion pack, moveset and command list, in a row of the game's table.
void MotionKeys(uint8_t* base, const Fighter& f, uint32_t row)
{
    const char* names[] = { ".motion", ".moveset", ".mvl" };
    for (uint32_t i = 0; i < 3; ++i) GWrite32(base, kMotionRows + 12 * row + 4 * i, Key(f.code + names[i]));
}

const std::vector<Fighter>& All(uint8_t* base)
{
    static std::once_flag once;
    std::call_once(once, [base] {
        Load(base);
        if (g_fighters.empty()) return;
        for (const Fighter& f : g_fighters)
        {
            if (f.row < kFirstFarRow) MotionKeys(base, f, f.row);
            std::fprintf(stderr, "[fighters] %s: id %u, motion row %u, donor %s\n", f.code.c_str(), f.id, f.row, f.donor.c_str());
        }
        BuildGrid(base);
        g_gauges = std::any_of(g_fighters.begin(), g_fighters.end(), [](const Fighter& f) { return f.gauge.most > 0; });
    });
    return g_fighters;
}

const Fighter* ById(uint8_t* base, uint32_t id)
{
    const auto& all = All(base);
    return id - kFirstId < all.size() ? &all[id - kFirstId] : nullptr;
}

// Online outside ULTIMATE ONLINE (ultimate_online.h), or on the way there. A search has no session until it has found or made one, so the kind of the match counts as
// well (mode manager +448: 16, 17 and 24 are the online ones), and the game's mode (32 a room's, 33 a search's).
bool Online(uint8_t* base)
{
    if (ultimate::Room()) return false;
    if (XSessionAnyActive()) return true;
    const uint32_t now = online2v2::CurrentMode();
    if (now == 32 || now == 33) return true;
    const uint32_t match = GRead32(base, 0x82E6C5A8), modes = match ? GRead32(base, match + 240) : 0;
    const uint32_t mode = modes ? GRead32(base, modes + 240) : 0, kind = mode ? GRead32(base, mode + 448) : 0;
    return kind == 16 || kind == 17 || kind == 24;
}

// The address of an added fighter's record, 0 for the game's own.
uint32_t Record(uint8_t* base, uint32_t record)
{
    const auto& all = All(base);
    const uint32_t n = record - kFirstRecord;
    return n < all.size() * kSlots ? all[n / kSlots].records + kRecordSize * (n % kSlots) : 0;
}

uint32_t FirstRecord(const Fighter& f) { return kFirstRecord + kSlots * (f.id - kFirstId); }

// A call of a guest function in the middle of another: the caller's registers stay as they are.
template <typename... A> void Call(PPCFunc* f, const PPCContext& ctx, uint8_t* base, A... args)
{
    PPCContext c = ctx;
    c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    PPCRegister* const r[] = { &c.r3, &c.r4, &c.r5, &c.r6, &c.r7 };
    size_t i = 0;
    ((r[i++]->u64 = args), ...);
    f(c, base);
}

void Register(const PPCContext& ctx, uint8_t* base)
{
    const uint32_t scratch = xlive::GuestAlloc(96), code = scratch, key = scratch + 80;
    const uint32_t registry = GRead32(base, kRegistry);
    if (!scratch || !registry) return;
    std::vector<std::pair<const Fighter*, std::string>> bodies;
    for (const Fighter& f : All(base)) if (!f.absent) bodies.push_back({ &f, f.code });
    for (const Fighter& f : All(base)) for (const std::string& c : f.outfits) bodies.push_back({ &f, c });
    for (const auto& [fighter, body] : bodies)            // an outfit has a body of its own and the fighter's other files
    {
        const Fighter& f = *fighter;
        Call(sub_82429C58, ctx, base, code, body == f.code ? f.codeString : String(base, body));
        Call(sub_8247DDB0, ctx, base, registry, code);
        const std::string parts = f.code + "/parts/";
        const std::pair<uint32_t, std::string> files[] = {
            { 0, body + ".nud" }, { 1, body + ".nut" }, { 2, body + ".bon" }, { 3, body + ".mop" },
            { 4, f.code + ".havok.xml" }, { 6, body + ".xml" }, { 7, parts + "model" }, { 8, parts + "texture" },
            { 9, parts + "bone" }, { 10, f.code + "/10" }, { 11, parts + "mop" }, { 13, f.code + "/13" },
            { 15, parts + "texture" }, { 12, parts + "bone" } };
        for (const auto& [type, name] : files)
        {
            GWrite32(base, key, Key(name));
            Call(sub_8247A628, ctx, base, registry, code, type, key);
        }
        for (uint32_t i = 0; i < 20; ++i)
        {
            GWrite32(base, key, Key(f.code + "/14/" + std::to_string(i)));
            Call(sub_82472220, ctx, base, registry, code, 14u, key, i);
        }
        Call(sub_82336FC0, ctx, base, code);
    }
}

// ---- pictures ----
constexpr uint32_t kLabels[][2] = { { 0x82E09A08, 4 }, { 0x82E09AF8, 4 }, { 0x82E0B358, 4 },   // char*, bytes a place
                                    { 0x82E11458, 8 }, { 0x82E1145C, 8 } };
constexpr uint32_t kStringSize = 28;                      // std::string: text or pointer, length at +16, room at +20
constexpr uint32_t kStrings[][2] = { { 0x82E0B660, 56 }, { 0x82E0B67C, 56 }, { 0x82E0D2E8, 28 }, { 0x82E0DE30, 28 },
                                     { 0x82E0E4A8, 28 }, { 0x82E0EF80, 28 }, { 0x82E0F688, 28 }, { 0x82E0FD00, 56 },
                                     { 0x82E0FD1C, 56 } };
constexpr size_t kSelectStrings = 6;                      // from here on: the select screen's cursors
constexpr struct { uint32_t table; const char* file; } kPortraitKeys[] = {
    { 0x820CD408, "/art/portrait_1p.nut" }, { 0x820CD40C, "/art/portrait_2p.nut" }, { 0x820CD5E0, "/art/portrait_mono.nut" },
    { 0x820CD7B8, "/art/portrait_green.nut" }, { 0x820CD990, "/art/portrait_green2.nut" } };
constexpr uint32_t kPortraits = 0x6CCDFC60, kPortraitFrames = 118;   // the big portraits: two a place, then the added ones'
constexpr uint32_t kHudTextures = 259, kHudContainer = 176;          // the HUD's textures: name, face 1, face 2 of each after them
constexpr uint32_t kTeamFaces = 0x82E0B178, kTeamItems = 132;          // Team Battle's small faces: {player 1, 2} a place, the sheet's own items
constexpr uint32_t kCostumePictures = 0x8200C7D0;                    // keys by id
constexpr uint32_t kCostumeLists = 0x8205DBD0;
constexpr uint32_t kOwnPlace = 0x200000;                  // table + place * size is unused memory for every size

struct Swap { uint32_t at; std::vector<uint8_t> ours, theirs; };
struct Art { std::vector<Swap> swaps; uint32_t frames[2] = {}; };
std::vector<Art> g_art;
int g_shown = -1;                                         // whose entries the donor's rows hold
int g_hud = -1;                                           // who the HUD's pictures being chosen are for
thread_local int t_portrait = -1;

uint32_t Place(uint8_t* base, const Fighter& f) { return GRead32(base, f.records + kPicture); }

std::string WithCode(std::string label, const Fighter& f)
{
    const size_t at = ("_" + label + "_").find("_" + f.donor + "_");
    return at == std::string::npos ? label : label.replace(at, f.donor.size(), f.code);
}

void MakeArt(uint8_t* base)
{
    if (!g_art.empty()) return;
    g_art.resize(g_fighters.size());
    const auto word = [](uint32_t v) { return std::vector<uint8_t>{ uint8_t(v >> 24), uint8_t(v >> 16), uint8_t(v >> 8), uint8_t(v) }; };
    const auto text = [base](uint32_t at) { return std::string(reinterpret_cast<const char*>(base + at)); };
    for (const Fighter& f : g_fighters)
    {
        const size_t k = size_t(&f - g_fighters.data());
        const uint32_t place = Place(base, f);
        std::vector<Swap>& swaps = g_art[k].swaps;
        for (const auto& [table, size] : kLabels)
        {
            const uint32_t at = table + size * place;
            swaps.push_back({ at, word(String(base, WithCode(text(GRead32(base, at)), f))), {} });
        }
        for (size_t i = 0; i < std::size(kStrings); ++i)
        {
            const auto [table, size] = kStrings[i];
            const uint32_t at = table + size * place;
            const std::string label = WithCode(text(GRead32(base, at + 20) < 16 ? at : GRead32(base, at)), f);
            std::vector<uint8_t> object(base + at, base + at + kStringSize);
            const uint32_t length = uint32_t(label.size());
            const std::pair<uint32_t, uint32_t> fields[] = { { 0, String(base, label) }, { 16, length }, { 20, length < 16 ? 16 : length } };
            for (const auto& [offset, value] : fields)
            {
                const auto w = word(value);
                std::copy(w.begin(), w.end(), object.begin() + offset);
            }
            if (i >= kSelectStrings) std::memcpy(base + table + size * uint32_t(kOwnPlace + k), object.data(), kStringSize);
            else swaps.push_back({ at, object, {} });
        }
        for (uint32_t side = 0; side < 2; ++side) swaps.push_back({ kTeamFaces + 8 * place + 4 * side, word(kTeamItems + 2 * uint32_t(k) + side), {} });
        for (const auto& [table, file] : kPortraitKeys) swaps.push_back({ table + 8 * place, word(Key(f.code + file)), {} });
    }
}

void Show(uint8_t* base, int k)
{
    if (k == g_shown) return;
    MakeArt(base);
    if (g_shown >= 0) for (const Swap& s : g_art[g_shown].swaps) std::memcpy(base + s.at, s.theirs.data(), s.theirs.size());
    if (k >= 0) for (Swap& s : g_art[k].swaps)
    {
        s.theirs.assign(base + s.at, base + s.at + s.ours.size());
        std::memcpy(base + s.at, s.ours.data(), s.ours.size());
    }
    g_shown = k;
}

// The answer to a question for a picture place, f the added fighter asked about or null.
void Answer(PPCContext& ctx, uint8_t* base, const Fighter* f, PPCFunc* original)
{
    const uint32_t from = uint32_t(ctx.lr);
    if (g_fighters.empty()) { original(ctx, base); return; }
    const int k = f ? int(f - g_fighters.data()) : -1;
    static const bool trace = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    if (static uint32_t last = 0; trace && f && from != last)
        std::fprintf(stderr, "[fighters] picture place of %s for %08X\n", f->code.c_str(), last = from);
    if (from >= 0x82369C08 && from < 0x8236A1B0) g_hud = k;
    if (f && from >= 0x82643A08 && from < 0x82644698) { MakeArt(base); ctx.r3.u64 = kOwnPlace + uint32_t(k); return; }
    if (f) ctx.r3.u64 = Place(base, *f);
    else original(ctx, base);
    Show(base, k);
    // The VS screen takes two members with one place for a solo fighter: two with the same donor, or one with its donor.
    // (After Show: it reads the second member's label next.)
    if (f && from >= 0x82634870 && from < 0x826348E0) ctx.r3.u64 = kOwnPlace + uint32_t(k);
}

} // namespace

bool Active() { return !g_fighters.empty(); }

bool Installed()
{
    FILE* f = std::fopen((std::string(GameFilesRoot()) + "/added-fighters.txt").c_str(), "r");
    if (f) std::fclose(f);
    return f != nullptr;
}

// Two PCs compute the same fight only with the same fighters under the same ids, the same files behind them and the same
// rules here (kRules: one more whenever a change in this file changes what happens in a fight). Looks, voices and pictures
// do not count. The files are read as they are stored in the fighter's archive (sub_823C0190 below) or, from an older importer,
// the update archive. An index (.ofs) is chunks {size, tag, ..}, "ofsi" {key, word} per file and "ofsd" one offset per file and
// the end, into the .bin from 0x100.
struct Archive
{
    explicit Archive(const std::string& at) : data(std::fopen((at + ".bin").c_str(), "rb"))
    {
        std::vector<uint8_t> index;
        if (FILE* f = std::fopen((at + ".ofs").c_str(), "rb"))
        {
            uint8_t block[4096];
            for (size_t n; (n = std::fread(block, 1, sizeof block, f)) != 0;) index.insert(index.end(), block, block + n);
            std::fclose(f);
        }
        const auto word = [&index](size_t p) { return p + 4 <= index.size() ? uint32_t(index[p]) << 24 | uint32_t(index[p + 1]) << 16 | uint32_t(index[p + 2]) << 8 | index[p + 3] : 0u; };
        size_t names = 0, offsets = 0;
        uint32_t count = 0;
        for (size_t p = 0; p + 8 <= index.size() && word(p) >= 8; p += word(p))
            if (word(p + 4) == 0x6F667369) { names = p + 8; count = (word(p) - 8) / 8; }              // "ofsi"
            else if (word(p + 4) == 0x6F667364) offsets = p + 8;                                      // "ofsd"
        for (uint32_t i = 0; names && offsets && i < count; ++i) files.try_emplace(word(names + 8 * i), word(offsets + 4 * i), word(offsets + 4 * i + 4));
    }
    ~Archive() { if (data) std::fclose(data); }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;

    bool Read(uint32_t key, std::vector<uint8_t>& bytes) const
    {
        const auto it = files.find(key);
        if (!data || it == files.end()) return false;
        const uint32_t from = it->second.first, to = it->second.second & ~15u, tail = from & 15, start = from & ~15u;
        bytes.resize(to < start ? 0 : tail ? (std::max)(to - start, 16u) - 16 + tail : to - start);
        if (_fseeki64(data, 0x100 + int64_t(start), SEEK_SET) || std::fread(bytes.data(), 1, bytes.size(), data) != bytes.size()) bytes.clear();
        return !bytes.empty();
    }

    FILE* data;
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> files;
};

constexpr uint32_t kRules = 3;
// One fighter: its line, its number, and the files a fight depends on.
static uint32_t HashOf(const Fighter& f, const Archive& shared, const std::string& update)
{
    uint64_t hash = 0xCBF29CE484222325ull;
    auto add = [&hash](const void* data, size_t size) {
        for (size_t i = 0; i < size; ++i) hash = (hash ^ static_cast<const uint8_t*>(data)[i]) * 0x100000001B3ull;
    };
    add(&kRules, sizeof kRules);
    std::string line = f.code + " " + f.donor + " " + std::to_string(f.id) + " " + std::to_string(f.sex);
    for (const Weapon& w : f.weapons)
    {
        line += " " + std::to_string(w.bone) + ":" + std::to_string(w.parent) + ":" + std::to_string(w.summon);
        for (const Weapon::Point& p : w.points) line += "," + std::to_string(p.number) + ">" + std::to_string(p.slot);
    }
    line += " " + std::to_string(f.rest);
    if (f.giant.height > 0) line += " giant " + std::to_string(f.giant.body) + " " + std::to_string(f.giant.height);
    if (f.gauge.most)
        for (const int v : { f.gauge.most, f.gauge.stock, f.gauge.gain[0], f.gauge.gain[1], f.gauge.gain[2], f.gauge.gain[3] }) line += " " + std::to_string(v);
    if (f.version) line += " version " + std::to_string(f.version) + " " + f.of;
    for (const std::string& o : f.outfits) line += " " + o;                          // (who owns fewer costumes could not show them)
    add(line.c_str(), line.size() + 1);
    const Archive own(update + "added/" + f.code);
    const auto file = [&](uint32_t key) {
        std::vector<uint8_t> bytes;
        if (!own.Read(key, bytes)) shared.Read(key, bytes);
        const uint32_t size = uint32_t(bytes.size());
        add(&size, sizeof size);
        add(bytes.data(), bytes.size());
        return size != 0;
    };
    for (const char* name : { ".moveset", ".motion", ".mvl", ".bon", ".mop", ".xml", ".havok.xml" })
        if (!file(Key(f.code + name))) std::fprintf(stderr, "[fighters] %s%s is not in the update archive\n", f.code.c_str(), name);
    const uint32_t folded = uint32_t(hash) ^ uint32_t(hash >> 32);
    return folded ? folded : 1;
}

// By fighter, 0 for one that is not installed. Read once (all the files: a second or two).
static const std::vector<uint32_t>& Hashes()
{
    static const std::vector<uint32_t> all = [] {
        const std::string update = std::string(GameFilesRoot()) + "/update/";
        const Archive shared(update + "data100");
        std::vector<uint32_t> made;
        for (const Fighter& f : g_fighters) made.push_back(f.absent ? 0 : HashOf(f, shared, update));
        return made;
    }();
    return all;
}

static uint32_t Compute()
{
    uint64_t hash = 0xCBF29CE484222325ull;
    const std::vector<uint32_t>& all = Hashes();
    for (size_t k = 0; k < all.size(); ++k)
        for (const uint32_t word : { uint32_t(k), all[k] })
            for (int i = 0; i < 4; ++i) hash = (hash ^ (word >> 8 * i & 0xFF)) * 0x100000001B3ull;
    const uint32_t folded = uint32_t(hash) ^ uint32_t(hash >> 32);
    return folded ? folded : 1;
}

uint32_t Fingerprint()
{
    if (g_fighters.empty()) return 0;
    static const uint32_t value = Compute();
    return value;
}

uint32_t Rules() { return kRules; }

std::vector<Owned> Own()
{
    std::vector<Owned> own;
    const std::vector<uint32_t>& all = Hashes();
    for (size_t k = 0; k < g_fighters.size(); ++k)
        if (!g_fighters[k].absent && g_fighters[k].code.size() == 3)
        {
            Owned o{ {}, uint8_t(k), all[k] };
            std::memcpy(o.code, g_fighters[k].code.data(), 3);
            own.push_back(o);
        }
    return own;
}

void Roster(const std::vector<Owned>* common)
{
    uint64_t bits[2] = {};
    if (common)
    {
        const std::vector<uint32_t>& all = Hashes();
        for (const Owned& o : *common)
            if (o.place < g_fighters.size() && !g_fighters[o.place].absent && all[o.place] == o.hash && !std::memcmp(o.code, g_fighters[o.place].code.data(), 3))
                bits[o.place >> 6 & 1] |= 1ull << (o.place & 63);
    }
    const bool on = common != nullptr;
    if (on == g_rosterOn.load() && bits[0] == g_roster[0].load() && bits[1] == g_roster[1].load()) return;
    g_roster[0] = bits[0];
    g_roster[1] = bits[1];
    g_rosterOn = on;
    size_t in = 0, installed = 0;
    std::string out;
    for (const Fighter& f : g_fighters)
    {
        if (f.absent) continue;
        ++installed;
        if (Allowed(f)) ++in;
        else if (out.size() < 400) out += " " + f.code;
    }
    if (on) std::fprintf(stderr, "[fighters] the room's roster: %zu of the %zu installed%s%s\n", in, installed, out.empty() ? "" : "; left out:", out.c_str());
    else std::fprintf(stderr, "[fighters] no room's roster: all %zu installed\n", installed);
}

size_t RosterCount(size_t* installed)
{
    size_t in = 0, all = 0;
    for (const Fighter& f : g_fighters) if (!f.absent) { ++all; in += Allowed(f); }
    if (installed) *installed = all;
    return in;
}

bool LeftOut(std::vector<std::pair<int, int>>& cells, bool& newRow, uint32_t& generation)
{
    const uint64_t now = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    // (the cells fly in for a second as the screen opens)
    if (!g_rosterOn.load() || now - g_selectAt.load() > 300 || now - g_selectSince.load() < 1300) return false;
    cells.clear();
    for (const Fighter& f : g_fighters)
        if (f.place >= 0 && !f.absent && !Allowed(f)) cells.push_back({ kPlaces[f.place].column, kPlaces[f.place].row });
    newRow = g_newRow;
    generation = uint32_t(g_roster[0].load() * 0x9E3779B97F4A7C15ull >> 32) ^ uint32_t(g_roster[1].load() * 0xC2B2AE3D27D4EB4Full >> 32) ^ (newRow ? 1u : 0u);
    return !cells.empty();
}

bool Selectable(uint8_t* base, uint32_t id)
{
    const Fighter* f = ById(base, id);
    return !f || Allowed(*f);
}

bool Has(uint8_t* base, uint32_t id) { return ById(base, id) || (t_pick && id == t_pick->donorId); }

bool Props()
{
    static const bool any = std::any_of(g_fighters.begin(), g_fighters.end(), [](const Fighter& f) { return !f.props.empty(); });
    return any;
}

bool IsPropBone(uint32_t bone)
{
    for (const Fighter& f : g_fighters)
        for (const Prop& p : f.props)
            if (p.bone == bone) return true;
    return false;
}

bool IsPuppetBone(uint32_t bone)
{
    for (const Fighter& f : g_fighters)
        for (const Prop& p : f.props)
            if (p.bone == bone && p.clip) return true;
    return false;
}

bool AnyWeapons()
{
    static const bool any = std::any_of(g_fighters.begin(), g_fighters.end(), [](const Fighter& f) { return !f.weapons.empty(); });
    return any;
}

const std::vector<Weapon>* WeaponsOf(uint32_t id)
{
    for (const Fighter& f : g_fighters)
        if (f.id == id) return &f.weapons;
    return nullptr;
}

bool AnyGiants()
{
    static const bool any = std::any_of(g_fighters.begin(), g_fighters.end(), [](const Fighter& f) { return f.giant.height > 0; });
    return any;
}

const Giant* GiantOf(uint32_t id)
{
    for (const Fighter& f : g_fighters)
        if (f.id == id) return f.giant.height > 0 ? &f.giant : nullptr;
    return nullptr;
}

bool AnyGauges() { return g_gauges; }

const GaugeRule* GaugeOf(uint32_t id)
{
    for (const Fighter& f : g_fighters)
        if (f.id == id) return f.gauge.most ? &f.gauge : nullptr;
    return nullptr;
}

const GaugeRule* GaugeOf(const std::string& code)
{
    for (const Fighter& f : g_fighters)
        if (f.code == code) return f.gauge.most ? &f.gauge : nullptr;
    return nullptr;
}

bool SameEverywhere(uint32_t id)
{
    if (!g_numbered) return false;
    for (const Fighter& f : g_fighters)
        if (f.id == id) return !f.absent;
    return false;
}

std::string CodeOf(uint32_t id)
{
    for (const Fighter& f : g_fighters)
        if (f.id == id) return f.code;
    return {};
}

const std::vector<WornRule>* WornOf(uint32_t body)
{
    for (const Fighter& f : g_fighters)
        if (f.id == body) return f.worn.empty() ? nullptr : &f.worn;
    return nullptr;
}

uint32_t RestSummons(uint32_t id)
{
    for (const Fighter& f : g_fighters)
        if (f.id == id) return f.rest;
    return 0;
}

const Prop* PropOf(uint32_t id, const char* move, uint32_t bone)
{
    for (const Fighter& f : g_fighters)
        for (const Prop& p : f.props)
            if (f.id == id && p.bone == bone && !std::strcmp(p.move, move)) return &p;
    return nullptr;
}

} // namespace added_fighters

using namespace added_fighters;

// ---- a record's fields -------------------------------------------------------------------------
PPC_FUNC(sub_822761A0)
{
    if (const uint32_t at = Record(base, ctx.r3.u32)) ctx.r3.u64 = at;
    else __imp__sub_822761A0(ctx, base);
}
#define RECORD_FIELD(f, field) \
    PPC_FUNC(f) \
    { \
        if (const uint32_t at = Record(base, ctx.r3.u32)) ctx.r3.s64 = int32_t(GRead32(base, at + field)); \
        else __imp__##f(ctx, base); \
    }
RECORD_FIELD(sub_822762A8, kSlot)
RECORD_FIELD(sub_82276310, kRow)
RECORD_FIELD(sub_82276408, kInUse)

PPC_FUNC(sub_82276270)                                    // the record's own function: every fighter's says 1
{
    if (Record(base, ctx.r3.u32)) ctx.r3.u64 = 1;
    else __imp__sub_82276270(ctx, base);
}

namespace { thread_local bool t_loading = false; }

bool CustomizeAsked(PPCContext& ctx, uint8_t* base);   // (below, with Customize)
PPC_FUNC(sub_822762E0)
{
    if (CustomizeAsked(ctx, base)) return;
    const uint32_t at = Record(base, ctx.r3.u32);
    if (uint32_t(ctx.lr) == 0x825BF7F0) t_next = at ? ById(base, GRead32(base, at + kId)) : nullptr;
    if (!at) { __imp__sub_822762E0(ctx, base); return; }
    ctx.r3.u64 = t_loading && uint32_t(ctx.lr) == 0x82331B78 ? 0 : GRead32(base, at + kId);
}

// ---- a fighter's records -----------------------------------------------------------------------
PPC_FUNC(sub_822761D0)
{
    if (ById(base, ctx.r3.u32)) ctx.r3.u64 = kSlots;
    else __imp__sub_822761D0(ctx, base);
}

PPC_FUNC(sub_82276200)
{
    if (const Fighter* f = ById(base, ctx.r3.u32)) ctx.r3.u64 = FirstRecord(*f);
    else __imp__sub_82276200(ctx, base);
}

PPC_FUNC(sub_82276218)
{
    if (t_pick && uint32_t(ctx.lr) == 0x8227DE5C && ctx.r3.u32 == t_pick->donorId) ctx.r3.u64 = t_pick->id;
    if (t_next && uint32_t(ctx.lr) == 0x825BFDB8 && ctx.r3.u32 == 62) ctx.r3.u64 = t_next->id;
    if (const Fighter* f = ById(base, ctx.r3.u32)) ctx.r3.u64 = FirstRecord(*f) + (ctx.r4.u32 < kSlots ? ctx.r4.u32 : 0);
    else __imp__sub_82276218(ctx, base);
}

// ---- pictures ----------------------------------------------------------------------------------
PPC_FUNC(sub_82276348) { Answer(ctx, base, ById(base, ctx.r3.u32), __imp__sub_82276348); }        // the picture place by id
PPC_FUNC(sub_82276380)                                                                           // and by record
{
    const uint32_t at = Record(base, ctx.r3.u32);
    Answer(ctx, base, at ? ById(base, GRead32(base, at + kId)) : nullptr, __imp__sub_82276380);
}

PPC_FUNC(sub_826409E0)                                    // the cursors' big portrait: (screen, member, place)
{
    const uint32_t k = ctx.r5.u32 - kOwnPlace;
    if (k < g_fighters.size()) { t_portrait = int(k); ctx.r5.u64 = Place(base, g_fighters[k]); }
    __imp__sub_826409E0(ctx, base);
    t_portrait = -1;
}

PPC_FUNC(sub_8262BEE0)                                    // lists the big portraits' frames by place
{
    const uint32_t object = ctx.r3.u32;
    const PPCContext caller = ctx;
    __imp__sub_8262BEE0(ctx, base);
    if (g_fighters.empty()) return;
    MakeArt(base);
    PPCContext c = caller;
    c.r1.u32 = (caller.r1.u32 - 256) & ~15u;
    const uint32_t key = c.r1.u32 + 128;
    GWrite32(base, key, kPortraits);
    c.r3.u64 = GRead32(base, object + 44);
    c.r4.u64 = key;
    sub_82A827F8(c, base);
    const uint32_t container = c.r3.u32 ? GRead32(base, c.r3.u32) : 0;
    for (size_t k = 0; k < g_art.size(); ++k)
        for (uint32_t side = 0; side < 2; ++side)
        {
            const uint32_t frame = kPortraitFrames + 2 * uint32_t(k) + side;
            g_art[k].frames[side] = container && GRead32(base, container) > frame ? container + GRead32(base, container + 4 + 8 * frame) : 0;
        }
}

// The button guide (one object for every menu, the only one of its class at its height) lies over the grid's lowest row
// once there are four: while the grid is shown it is drawn lower. Only its drawing sees the other place.
constexpr uint32_t kGuideClass = 0x820349C0, kLineY = 36;
constexpr int kGuideY = -52, kGuideDown = 40;
std::atomic<int> g_gridShown{ 0 };                        // the guide's drawings left since the grid's last frame

PPC_FUNC(sub_826417A0)                                    // the select grid's cursors, every frame
{
    if (g_newRow) g_gridShown = 3;
    __imp__sub_826417A0(ctx, base);
}

PPC_FUNC(sub_82386280)                                    // draws a line of text
{
    const uint32_t line = ctx.r3.u32;
    const bool lower = g_gridShown > 0 && line && GRead32(base, line) == kGuideClass && int16_t(GRead16(base, line + kLineY)) == kGuideY;
    if (lower) { --g_gridShown; GWrite16(base, line + kLineY, uint16_t(kGuideY + kGuideDown)); }
    __imp__sub_82386280(ctx, base);
    if (lower) GWrite16(base, line + kLineY, uint16_t(kGuideY));
}

PPC_FUNC(sub_8262B2D0)                                    // shows one: (list, place, member), members 0 and 1 player 1's
{
    const uint32_t side = ctx.r5.u32 < 2 ? 0 : 1, frame = t_portrait >= 0 ? g_art[t_portrait].frames[side] : 0;
    const uint32_t at = frame ? GRead32(base, ctx.r3.u32 + (side ? 24 : 4)) + 4 * ctx.r4.u32 : 0;
    const uint32_t theirs = frame ? GRead32(base, at) : 0;
    if (frame) GWrite32(base, at, frame);
    __imp__sub_8262B2D0(ctx, base);
    if (frame) GWrite32(base, at, theirs);
}

// The HUD's texture for an added fighter in place of its donor's: name, face as player 1, as player 2.
static uint32_t HudTexture(uint8_t* base, int k, uint32_t texture)
{
    const uint32_t place = Place(base, g_fighters[size_t(k)]), first = kHudTextures + 3 * uint32_t(k);
    return texture == 30 + place ? first : texture == 105 + place ? first + 1 : texture == 164 + place ? first + 2 : texture;
}

PPC_FUNC(sub_82AC4DE0)                                    // a texture of a container: (container, number)
{
    if (g_hud >= 0 && ctx.r3.u32 == kHudContainer && uint32_t(ctx.lr) >= 0x82369C08 && uint32_t(ctx.lr) < 0x8236A1B0)
        ctx.r4.u64 = HudTexture(base, g_hud, ctx.r4.u32);
    __imp__sub_82AC4DE0(ctx, base);
}

// In fights sub_823D4D38 (hud, texture, ...) draws them, right after the question for the place. It refuses the numbers
// past the game's own textures, so the added one's goes in below it.
namespace { thread_local uint32_t t_hudTexture = 0; }
PPC_FUNC(sub_823D4D38)
{
    if (g_shown >= 0)
        if (const uint32_t own = HudTexture(base, g_shown, ctx.r4.u32); own != ctx.r4.u32) t_hudTexture = own;
    __imp__sub_823D4D38(ctx, base);
    t_hudTexture = 0;
}
PPC_FUNC(sub_823D11B8)                                    // (hud, container, texture, ...)
{
    if (t_hudTexture && ctx.r4.u32 == kHudContainer) ctx.r5.u64 = t_hudTexture;
    __imp__sub_823D11B8(ctx, base);
}

// ---- costume colours ---------------------------------------------------------------------------
namespace { constexpr uint32_t kOwnColour = 0x7E000000; }  // | fighter << 16 | colour << 1 | player; the game's end at 0x5040

PPC_FUNC(sub_8249FD28)                                    // reads a list: (manager, file, size, list), 0 and 1 the players'
{
    const uint32_t manager = ctx.r3.u32, list = ctx.r6.u32;
    const PPCContext caller = ctx;
    __imp__sub_8249FD28(ctx, base);
    if (list > 1) return;
    PPCContext c = caller;
    c.r1.u32 = (caller.r1.u32 - 256) & ~15u;
    const uint32_t row = c.r1.u32 + 128;
    for (const Fighter& f : All(base))
        for (size_t i = 0; i < f.colours.size(); ++i)
        {
            GWrite32(base, row, f.id << 16);
            GWrite32(base, row + 4, f.colours[i].palette);
            GWrite32(base, row + 8, kOwnColour | uint32_t(&f - g_fighters.data()) << 16 | uint32_t(i) << 1 | list);
            Call(sub_82535D48, c, base, manager + 40 + 20 * list, row);
        }
}

PPC_FUNC(sub_82431E70)                                    // a colour object takes a number: (object, number)
{
    const uint32_t object = ctx.r3.u32, number = ctx.r4.u32, k = number >> 16 & 0xFF, i = (number & 0xFFFF) >> 1;
    if ((number & 0xFF000000) != kOwnColour || k >= g_fighters.size() || i >= g_fighters[k].colours.size())
    {
        __imp__sub_82431E70(ctx, base);
        return;
    }
    GWrite32(base, object + 136, 1);                      // a cell and the step that leaves its colour as it is
    GWrite32(base, object + 140, 1);
    GWrite32(base, object + 144, 9);
    for (uint32_t j = 0; j < 6; ++j)                      // its two colours
    {
        uint32_t bits;
        std::memcpy(&bits, &g_fighters[k].colours[i].rgb[number & 1][j % 3], 4);
        GWrite32(base, object + 148 + 4 * j, bits);
    }
}

PPC_FUNC(sub_82276440)                                    // the record by motion row
{
    for (const Fighter& f : All(base))
        if (f.row == ctx.r3.u32) { ctx.r3.u64 = FirstRecord(f); return; }
    __imp__sub_82276440(ctx, base);
}

// The readers of a motion row's keys, (holder, row): all three files, and the command list alone. A row past the table
// is read from the spare one.
void ReadFarRow(PPCContext& ctx, uint8_t* base, void (*original)(PPCContext&, uint8_t*))
{
    if (ctx.r4.u32 >= kFirstFarRow)
        for (const Fighter& f : All(base))
            if (f.row == ctx.r4.u32) { MotionKeys(base, f, kSpareRow); ctx.r4.u64 = kSpareRow; break; }
    original(ctx, base);
}
PPC_FUNC(sub_82590690) { ReadFarRow(ctx, base, __imp__sub_82590690); }
PPC_FUNC(sub_825907F8) { ReadFarRow(ctx, base, __imp__sub_825907F8); }

PPC_FUNC(sub_82276628)                                    // a fighter in a fight takes its record's values
{
    const uint32_t player = ctx.r3.u32, at = Record(base, GRead32(base, player + 88));
    if (!at) { __imp__sub_82276628(ctx, base); return; }
    GWrite32(base, player + 84, GRead32(base, at + kId));
    GWrite32(base, player + 80, GRead32(base, at + kRow));
    GWrite32(base, player + 1036, GRead32(base, at + 24));
    GWrite32(base, player + 1040, GRead32(base, at + 28));
    std::memcpy(base + player + 1044, base + at + 32, 48);
}

// Fight code that indexes a table of 63 by a player's id (+84) with no bound, or leaves ids from 63 on out: the donor's
// id while it runs.
class Lent
{
public:
    Lent(uint8_t* base, std::initializer_list<uint32_t> players) : base_(base) { for (uint32_t p : players) Add(p); }
    Lent(const Lent&) = delete;
    Lent& operator=(const Lent&) = delete;
    ~Lent()
    {
        for (uint32_t i = 0; i < count_; ++i)
            if (GRead32(base_, lent_[i].player + 84) == lent_[i].f->donorId) GWrite32(base_, lent_[i].player + 84, lent_[i].f->id);
    }
    void Add(uint32_t player)
    {
        const Fighter* f = player && count_ < std::size(lent_) ? ById(base_, GRead32(base_, player + 84)) : nullptr;
        if (!f) return;
        lent_[count_++] = { player, f };
        GWrite32(base_, player + 84, f->donorId);
    }
private:
    struct One { uint32_t player; const Fighter* f; };
    uint8_t* base_;
    One lent_[8]{};
    uint32_t count_ = 0;
};

PPC_FUNC(sub_822FAF50)                                    // the 8 bodies the fighters push each other apart with
{
    const uint32_t player = ctx.r3.u32;
    {
        const Lent lent(base, { player });
        __imp__sub_822FAF50(ctx, base);
    }
    added_fighters::GrowBodies(base, player, true);
}

// The 14 bodies an attack has to meet, for a fighter and those chained to it (+168): from one table on its feet, from
// another lying (+875 is 12 or 13). Past its end the second gives none, so every size was 0: nothing hit a lying one.
PPC_FUNC(sub_822FB4F8)
{
    const uint32_t player = ctx.r3.u32;
    {
        Lent lent(base, {});
        for (uint32_t p = player, n = 0; p && n < 4; p = GRead32(base, p + 168), ++n) lent.Add(p);
        __imp__sub_822FB4F8(ctx, base);
    }
    for (uint32_t p = player, n = 0; p && n < 4; p = GRead32(base, p + 176) & 0x40000000 ? GRead32(base, p + 168) : 0, ++n)
        added_fighters::GrowBodies(base, p, false);
    static const bool trace = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    if (!trace) return;
    const Fighter* f = ById(base, GRead32(base, player + 84));
    static uint32_t last = 0;
    const uint32_t posture = GRead8(base, player + 875);
    if (!f || (posture != 12 && posture != 13) || posture == last) return;
    last = posture;
    const auto size = [&](uint32_t at) { const uint32_t bits = GRead32(base, player + at); float v; std::memcpy(&v, &bits, 4); return v; };
    std::fprintf(stderr, "[fighters] body of %s lying (%u): %.0f %.0f %.0f\n", f->code.c_str(), posture, size(2168 + 20), size(2168 + 4 * 24 + 20), size(2168 + 8 * 24 + 12));
}

PPC_FUNC(sub_822BD040)                                    // the CPU's distances for the four players and who they face
{
    constexpr uint32_t kPlayers = 0x82E88878;
    Lent lent(base, {});
    for (uint32_t i = 0; i < 4; ++i)
        if (const uint32_t p = GRead32(base, kPlayers + 4 * i)) { lent.Add(p); lent.Add(GRead32(base, p + 152)); }
    __imp__sub_822BD040(ctx, base);
}

// The CPU's play of a fighter: tables of moves by its motion row (68 rows, some asked with no bound). An added
// fighter's moveset keeps the donor's moves at the donor's numbers, so the donor's row is asked meanwhile.
PPC_FUNC(sub_822C9538)
{
    const uint32_t player = ctx.r3.u32;
    const Fighter* f = ById(base, GRead32(base, player + 84));
    if (!f || GRead32(base, player + 80) != f->row) { __imp__sub_822C9538(ctx, base); return; }
    const uint32_t row = f->donorRow;
    GWrite32(base, player + 80, row);
    __imp__sub_822C9538(ctx, base);
    if (GRead32(base, player + 80) == row) GWrite32(base, player + 80, f->row);
}

PPC_FUNC(sub_8231EC80)                                    // where two fighters stand for a pose: (one, .., other, ..)
{
    const Lent lent(base, { ctx.r3.u32, ctx.r5.u32 });
    __imp__sub_8231EC80(ctx, base);
}

// ---- the select screen -------------------------------------------------------------------------
// The costume (row + 1) each player took last, by id: 63 bytes for each of four players and other objects right behind
// them. An added id's byte would be another player's, or theirs. Ours are kept here, and one stands in the game's
// table only while the game reads it.
namespace {
constexpr uint32_t kRemembered = 0x82E70D88, kRememberedSize = 4 * 63;
uint8_t g_remembered[4][kMostFighters];                   // the game's main thread

// The Tekken 7 and Tekken 8 versions of a fighter are rows of his costume list, behind his costumes. A press on one closes
// the list as any choice does, then the version's own list opens in its place: while a side is in steps 7 to 9 (wait for
// the pictures, build the list, input) its cell says the version's id.
constexpr uint32_t kNextPage = 0x200, kPageBefore = 0x100;  // RB, LB
constexpr uint32_t kStep = 316, kWait = 300, kListRows = 92, kListCount = 88, kMostRows = 17, kPadRow = 3;     // kPadRow: the kind of a customised costume's row, which come last
struct Chooser
{
    uint32_t first = 0, cell = 0, shown = 0;              // the first version's row; our copy of the cell; the side's +60 before
    std::vector<uint32_t> rows;                           // the versions listed
    uint32_t pressed = 0, version = 0;                    // chosen, its list not open yet; the one whose list it is
    int page = -1;                                        // whose costumes the list shows (an id); -1: his own
    std::vector<std::string> looks;                       // the body of each row, "" for his own as the game loads it
    uint32_t remembered = 0;                              // the row step 13 takes
};
Chooser g_chooser[2];
Chooser* t_step = nullptr;                                // of the side whose step runs
uint32_t t_side = 0;
bool t_list = false;                                      // the list's input runs

std::vector<uint32_t> VersionsOf(uint32_t id)
{
    std::vector<uint32_t> ids;
    for (const Fighter& f : g_fighters) if (f.version && f.base == id) ids.push_back(f.id);
    return ids;
}
void Step(PPCContext& ctx, uint8_t* base, uint32_t side)  // before a side's step
{
    Chooser& c = g_chooser[GRead32(base, side + 320) & 1];
    t_step = &c;
    t_side = side;
    const uint32_t step = GRead32(base, side + kStep);
    static uint32_t s_step[2];
    if (std::getenv("TTT2_FIGHTERS_TRACE") && s_step[&c - g_chooser] != step)
    {
        s_step[&c - g_chooser] = step;
        std::fprintf(stderr, "[fighters] step %u cell %u id %u %u wait %u rows %u, pressed %u version %u\n", step, GRead32(base, side + 56), GRead32(base, side + 60),
                     GRead32(base, side + 64), GRead32(base, side + kWait), GRead8(base, side + kListCount), c.pressed, c.version);
    }
    if (c.version && step - 7 > 2)
    {
        GWrite32(base, side + 60, c.shown);
        c.version = 0;
    }
    if (step == 4) c.page = -1;
    if (!c.pressed) return;
    if (step != 10) { c.pressed = 0; c.page = -1; return; }
    if (GRead32(base, side + kWait) < 5) return;          // (the sixth frame closes the list)
    if (!c.cell) c.cell = xlive::GuestAlloc(32);
    PPCContext call = ctx;
    call.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    call.r3.u64 = side;
    sub_8227B0A8(call, base);
    c.version = c.pressed;
    c.pressed = 0;
    c.shown = GRead32(base, side + 60);
    GWrite32(base, side + 60, c.version);                 // ('?' has no fighter of its own and says it here)
    call = ctx;
    call.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    call.r3.u64 = side;
    call.r4.u64 = c.version;
    sub_8227DB70(call, base);
    GWrite32(base, side + kStep - 4, 7);                  // (the step it is in; kStep: the next one)
    GWrite32(base, side + kStep, 7);
}
int PlayerOf(const PPCContext& ctx, uint8_t* base, uint32_t pad)   // whose row; -1: nobody's
{
    PPCContext c = ctx;
    c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    sub_82254A08(c, base);
    c.r4.u64 = pad;
    sub_8228DA18(c, base);
    return c.r3.u32 - 9 < 4 ? int(c.r3.u32 - 9) : -1;
}
}

PPC_FUNC(sub_8227A190)                                    // all forgotten
{
    std::memset(g_remembered, 0, sizeof g_remembered);
    __imp__sub_8227A190(ctx, base);
}

PPC_FUNC(sub_8227A0D8)                                    // (screen, cell) -> its {id, ..}
{
    const uint32_t cell = ctx.r4.u32;
    __imp__sub_8227A0D8(ctx, base);
    if (!t_step || !t_step->version || !t_step->cell || cell != GRead32(base, t_side + 56) || GRead32(base, t_side + kStep) - 7 > 2) return;
    std::memcpy(base + t_step->cell, base + ctx.r3.u32, 32);
    GWrite32(base, t_step->cell, t_step->version);
    ctx.r3.u64 = t_step->cell;
}

// The fighters whose costumes this one can wear: himself, then the others of his name (TTT2's, Tekken 7's, Tekken 8's).
static std::vector<uint32_t> Wardrobe(uint8_t* base, uint32_t id)
{
    const Fighter* f = ById(base, id);
    const uint32_t first = f && f->version ? f->base : id;
    std::vector<uint32_t> ids{ id };
    if (first != id) ids.push_back(first);
    for (const uint32_t other : VersionsOf(first))
        if (const Fighter* o = ById(base, other); other != id && o && Allowed(*o)) ids.push_back(other);
    return ids;
}

PPC_FUNC(sub_8227E400)                                    // the list's input: (side, pressed, held, .., pad in r9); a choice is remembered
{
    const uint32_t side = ctx.r3.u32;
    if (All(base).empty()) { __imp__sub_8227E400(ctx, base); return; }
    if (std::getenv("TTT2_FIGHTERS_TRACE") && ctx.r4.u32)
    {
        std::fprintf(stderr, "[fighters] list input: pressed %08X, masks", ctx.r4.u32);
        for (uint32_t at = 0x82172380; at < 0x82172400; at += 4) std::fprintf(stderr, " %X", GRead32(base, at));
        std::fputc('\n', stderr);
    }
    if (t_step && !Online(base) && ctx.r4.u32 & (kNextPage | kPageBefore))          // the costumes of another version of him
    {
        const uint32_t id = t_step->version ? t_step->version : GRead32(base, side + 64);
        const std::vector<uint32_t> pages = Wardrobe(base, id);
        const auto now = std::find(pages.begin(), pages.end(), t_step->page < 0 ? id : uint32_t(t_step->page));
        if (pages.size() > 1 && now != pages.end())
        {
            const size_t n = size_t(now - pages.begin()) + (ctx.r4.u32 & kNextPage ? 1 : pages.size() - 1);
            t_step->page = n % pages.size() ? int(pages[n % pages.size()]) : -1;
            t_step->pressed = id;
            ctx.r3.u64 = 1;
            return;
        }
    }
    const int player = PlayerOf(ctx, base, ctx.r9.u32);
    uint8_t before[kMostFighters];
    const uint32_t row = kRemembered + 63 * std::max(player, 0) + kFirstId;
    std::memcpy(before, base + row, sizeof before);
    t_list = true;
    __imp__sub_8227E400(ctx, base);
    t_list = false;
    const Fighter* f = ctx.r3.u32 & 0xFF ? ById(base, GRead32(base, side + 64)) : nullptr;
    if (!f || player < 0) return;
    const uint32_t k = f->id - kFirstId;
    // (a costume of another version is not remembered: the list opens again)
    if (!t_step || !t_step->pressed) g_remembered[player][k] = t_step && t_step->page >= 0 ? 0 : GRead8(base, row + k);
    GWrite8(base, row + k, before[k]);
}

// Around a side's step (sub_8227F108, hooked by online_2v2_pick.cpp): step 13 takes the remembered costume.
added_fighters::RememberedCostume added_fighters::ShowRemembered(PPCContext& ctx, uint8_t* base, uint32_t side)
{
    if (g_fighters.empty()) return {};
    // (the select screen shows its grid: LeftOut. A room's steps: 17, 18 the SOLO / TAG box, 1, 2, 19 the grid, 20, 22 the
    // pick; from 27 on the stages and the wait for the other player)
    if (GRead32(base, side + 316) <= 22)
    {
        const uint64_t now = uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
        if (now - g_selectAt.load() > 500) g_selectSince = now;
        g_selectAt = now;
    }
    Step(ctx, base, side);
    const Fighter* f = GRead32(base, side + 316) == 13 ? ById(base, GRead32(base, side + 64)) : nullptr;
    const int player = f ? PlayerOf(ctx, base, GRead32(base, side + 320) ? 10 : 9) : -1;
    const uint32_t at = player < 0 ? kRememberedSize : 63 * player + f->id;
    if (at >= kRememberedSize) return {};
    uint8_t& ours = g_remembered[player][f->id - kFirstId];
    const RememberedCostume kept{ &ours, kRemembered + at, GRead8(base, kRemembered + at) };
    GWrite8(base, kept.at, ours ? ours : 1);
    t_step->remembered = ours ? ours - 1u : 0;
    return kept;
}
void added_fighters::HideRemembered(uint8_t* base, const RememberedCostume& kept)
{
    t_step = nullptr;
    if (!kept.at) return;
    *kept.ours = GRead8(base, kept.at);
    GWrite8(base, kept.at, kept.theirs);
}

PPC_FUNC(sub_8227DC40)
{
    const uint32_t side = ctx.r4.u32;
    if (std::getenv("TTT2_FIGHTERS_TRACE"))
        std::fprintf(stderr, "[fighters] pick: id %u costume %u step %u, list %d, versions' first row %u of %zu, version %u\n", ctx.r7.u32, ctx.r8.u32,
                     GRead32(base, side + kStep), int(t_list), t_step ? t_step->first : 99, t_step ? t_step->rows.size() : 0, t_step ? t_step->version : 0);
    if (t_list && t_step && (ctx.r8.u32 & 0xFF) - 1 - t_step->first < t_step->rows.size())
    {
        t_step->pressed = t_step->rows[(ctx.r8.u32 & 0xFF) - 1 - t_step->first];
        t_step->page = -1;
        GWrite32(base, side + 64, t_step->pressed);
        ctx.r3.u64 = 1;
        return;
    }
    const Fighter* f = ById(base, ctx.r7.u32);
    if (f && !Allowed(*f)) f = nullptr;                   // not in the room's roster: refused
    for (uint32_t i = 0; f && i < GRead32(base, side + 340) && i < 8; ++i)          // the side has it already: refused
        if (GRead32(base, side + 348 + 4 * i) - FirstRecord(*f) < kSlots) f = nullptr;
    if (!f || t_pick || Online(base)) { __imp__sub_8227DC40(ctx, base); return; }
    const uint32_t word = side + 328 + (f->donorId < 32 ? 4 : 0), bit = 1u << (f->donorId & 31);
    const uint32_t own = GRead32(base, word) & bit;
    GWrite32(base, word, GRead32(base, word) | bit);
    ctx.r7.u64 = f->donorId;
    // asked to take the remembered costume (caller's +92, the pad at +84): it reads the donor's
    const uint32_t wanted = ctx.r1.u32 + 92;
    const int player = GRead32(base, wanted) ? PlayerOf(ctx, base, GRead32(base, ctx.r1.u32 + 84)) : -1;
    const uint32_t donors = kRemembered + 63 * std::max(player, 0) + f->donorId;
    const uint8_t theirs = GRead8(base, donors);
    if (player >= 0)                                      // (no room to show one past the table: the list opens instead)
        GWrite8(base, donors, 63 * player + f->id < kRememberedSize ? g_remembered[player][f->id - kFirstId] : 0);
    t_pick = f;
    __imp__sub_8227DC40(ctx, base);
    t_pick = nullptr;
    if (player >= 0) GWrite8(base, donors, theirs);
    GWrite32(base, word, (GRead32(base, word) & ~bit) | own);
    if (GRead32(base, side + 64) == f->donorId) GWrite32(base, side + 64, f->id);
}

// The added fighters a side can still be given at random. TTT2_FIGHTERS_DRAW=1 gives them before any other.
static std::vector<uint32_t>* t_drawn = nullptr;          // the game's main thread
static std::vector<const Fighter*> Drawable(uint8_t* base, uint32_t side)
{
    std::vector<const Fighter*> ours;
    if (All(base).empty() || Online(base)) return ours;
    for (const Fighter& f : g_fighters)
    {
        bool has = false;
        for (uint32_t i = 0; i < GRead32(base, side + 340) && i < 8; ++i)
            has |= GRead32(base, side + 348 + 4 * i) - FirstRecord(f) < kSlots;
        if (t_drawn) for (const uint32_t id : *t_drawn) has |= id == f.id;
        has |= f.place < 0;                               // (a version is not drawn: its fighter is)
        has |= !Allowed(f);
        if (!has) ours.push_back(&f);
    }
    return ours;
}
static bool DrawFirst() { static const bool on = std::getenv("TTT2_FIGHTERS_DRAW") != nullptr; return on; }

// "?" goes round the ids a side can have (+60, every third frame) and a press takes the one shown: added ones after 62.
PPC_FUNC(sub_8227A800)                                    // (manager, now)
{
    const uint32_t manager = ctx.r3.u32, sides[2] = { GRead32(base, manager + 48), GRead32(base, manager + 56) };
    uint32_t was[2] = {};
    for (int i = 0; i < 2; ++i) if (sides[i]) was[i] = GRead32(base, sides[i] + 60);
    __imp__sub_8227A800(ctx, base);
    for (int i = 0; i < 2; ++i)
    {
        const uint32_t now = sides[i] ? GRead32(base, sides[i] + 60) : 0;
        if (!sides[i] || now == was[i] || (now > was[i] && !DrawFirst())) continue;       // not moved, or not past the end
        for (const Fighter* f : Drawable(base, sides[i]))
        {
            if (f->id <= was[i] && !DrawFirst()) continue;
            GWrite32(base, sides[i] + 60, f->id);
            break;
        }
    }
}

// When the time runs out the game draws one of the 63 ids until it is selectable and still in the side's set (+328). An
// added fighter has the same chance as each of those, and none comes twice on a side. These draws are not all put in the
// side's list (+348), so they are remembered.
PPC_FUNC(sub_8227D5A0)                                    // (manager, side) -> record
{
    const uint32_t side = ctx.r4.u32;
    const std::vector<const Fighter*> ours = Drawable(base, side);
    if (!ours.empty())
    {
        static std::mt19937 random{ std::random_device{}() };
        uint32_t theirs = 0;
        for (uint32_t id = 0; id < 63 && !DrawFirst(); ++id)
        {
            if (!(GRead32(base, side + 328 + (id < 32 ? 4 : 0)) >> (id & 31) & 1)) continue;
            PPCContext c = ctx;
            c.r3.u64 = id;
            sub_82276760(c, base);
            theirs += c.r3.u32 != 0;
        }
        const uint32_t which = random() % (theirs + uint32_t(ours.size()));
        if (which < ours.size())
        {
            const Fighter& f = *ours[which];
            if (t_drawn) t_drawn->push_back(f.id);
            std::fprintf(stderr, "[fighters] random: %s (%u of the game's own)\n", f.code.c_str(), theirs);
            ctx.r3.u64 = FirstRecord(f);
            return;
        }
    }
    __imp__sub_8227D5A0(ctx, base);
}

PPC_FUNC(sub_8227D6A8)                                    // the time is up: the sides' missing fighters are drawn
{
    std::vector<uint32_t> drawn;
    t_drawn = &drawn;
    __imp__sub_8227D6A8(ctx, base);
    t_drawn = nullptr;
}

// ---- the voice ---------------------------------------------------------------------------------
namespace {
constexpr uint32_t kSounds = 0x82DE8C28, kSoundCount = 8252, kFirstSound = 8434;   // numbers between are remapped by the game
constexpr uint32_t kShoutLists = 0x82DE86F8;             // {entries, count, id} by id; an entry: {0, sound, value, u16 categories}
constexpr uint32_t kCategories = 0x820AAED0;             // a category's bit
constexpr uint32_t kEffects = 0x82DE75D0;                // {sound numbers, count} by id
constexpr uint32_t kFreeBanks[] = { 1, 95, 201, 259 };
constexpr uint32_t kSelectBank = 148;                    // the select screen's announcer
constexpr uint32_t kIntroLines[] = { 0x820A3188, 0x820A33A8 }, kLongQuotes = 0x820A32A8;   // file keys by id
constexpr uint32_t kFightLists = 3, kLastFightList = 7, kBankLists = 0x82F087A8;           // {begin, end, ..} of {key, bank, ..}

struct Sounds
{
    std::vector<uint32_t> rows;                          // those that play from its bank
    std::unordered_map<uint32_t, uint32_t> moved;        // the donor's sound -> its own
    std::vector<uint32_t> effects;
    uint32_t shouts = 0, count = 0, name = 0;            // its entries and how many; the select screen's call
};
std::vector<Sounds> g_sounds;
uint32_t g_soundTable = 0, g_soundCount = 0;
int g_bound[std::size(kFreeBanks)] = { -1, -1, -1, -1 };
thread_local bool t_quote = false, t_letGo = false;

uint32_t Result(PPCFunc* f, const PPCContext& ctx, uint8_t* base, uint32_t a, uint32_t b = 0)
{
    PPCContext c = ctx;
    c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    c.r3.u64 = a;
    c.r4.u64 = b;
    f(c, base);
    return c.r3.u32;
}

void BuildSounds(const PPCContext& ctx, uint8_t* base)
{
    static std::once_flag once;
    std::call_once(once, [&] {
        const auto& all = All(base);
        g_sounds.resize(all.size());
        std::vector<std::array<uint32_t, 4>> rows;
        const auto add = [&](Sounds& s, uint32_t like, uint32_t tone, bool own) {
            rows.push_back({ tone, own ? ~0u : GRead32(base, like + 4), GRead32(base, like + 8), GRead32(base, like + 12) });
            const uint32_t n = kFirstSound + uint32_t(rows.size()) - 1;
            if (own) s.rows.push_back(n);
            return n;
        };
        for (size_t k = 0; k < all.size(); ++k)
        {
            const Fighter& f = all[k];
            const Voice& v = f.voice;
            Sounds& s = g_sounds[k];
            if (!v.quotes) continue;
            const uint32_t shouts = Result(__imp__sub_825A55F8, ctx, base, f.donorId);
            const uint32_t quotes = Result(__imp__sub_825A5300, ctx, base, 2, f.donorId);
            for (uint32_t n = 0; n < kSoundCount; ++n)
            {
                const uint32_t row = kSounds + 16 * n, bank = GRead32(base, row + 4);
                if (bank == shouts || bank == quotes) s.moved[n] = add(s, row, GRead32(base, row) + (bank == quotes ? v.quotes : 0), true);
            }
            const auto own = [&](uint32_t n) { const auto i = s.moved.find(n); return i == s.moved.end() ? n : i->second; };
            const uint32_t list = GRead32(base, kShoutLists + 12 * f.donorId), count = GRead32(base, kShoutLists + 12 * f.donorId + 4);
            uint32_t last = 0;
            for (uint32_t i = 0; i < count; ++i) if (GRead16(base, list + 16 * i + 12) & 0x20) last = list + 16 * i;
            const uint32_t to = xlive::GuestAlloc(16 * (count + v.shouts));
            if (!to) continue;
            s.shouts = to;
            s.count = count + (last ? v.shouts : 0);
            for (uint32_t i = 0; i < s.count; ++i)
            {
                const uint32_t from = i < count ? list + 16 * i : last, sound = GRead32(base, from + 4);
                std::memcpy(base + to + 16 * i, base + from, 16);
                GWrite32(base, to + 16 * i + 4, i < count ? own(sound) : add(s, kSounds + 16 * sound, v.shout + i - count, true));
                if (i >= count) GWrite16(base, to + 16 * i + 12, 0x20);
            }
            const uint32_t items = GRead32(base, kEffects + 8 * f.donorId), theirs = GRead32(base, kEffects + 8 * f.donorId + 4);
            for (uint32_t i = 0; i < theirs; ++i) s.effects.push_back(own(GRead32(base, items + 4 * i)));
            for (uint32_t i = 0; theirs && i < v.effects; ++i)
                s.effects.push_back(add(s, kSounds + 16 * GRead32(base, items), v.effect + i, true));
            const uint32_t call = Result(__imp__sub_825A3CD8, ctx, base, f.donorId, 1);
            if (v.name && call < kSoundCount && GRead32(base, kSounds + 16 * call + 4) == kSelectBank)
                s.name = add(s, kSounds + 16 * call, v.name, false);
        }
        if (rows.empty()) return;
        const uint32_t count = kFirstSound + uint32_t(rows.size()), table = xlive::GuestAlloc(16 * count);
        if (!table) { g_sounds.assign(all.size(), {}); return; }
        for (uint32_t n = 0; n < count; ++n)
            for (uint32_t i = 0; i < 4; ++i)
                GWrite32(base, table + 16 * n + 4 * i, n < kSoundCount ? GRead32(base, kSounds + 16 * n + 4 * i)
                    : n < kFirstSound ? (i == 3 ? 0x01000000u : ~0u) : rows[n - kFirstSound][i]);
        g_soundCount = count;
        g_soundTable = table;
        std::fprintf(stderr, "[fighters] %zu sounds of added fighters\n", rows.size());
    });
}

// The added fighter's sounds, null for the game's own fighters and one without a voice.
Sounds* SoundsOf(const PPCContext& ctx, uint8_t* base, uint32_t id)
{
    if (!ById(base, id)) return nullptr;
    BuildSounds(ctx, base);
    Sounds& s = g_sounds[id - kFirstId];
    return s.shouts ? &s : nullptr;
}

uint32_t BoundBank(int k)
{
    for (size_t i = 0; i < std::size(kFreeBanks); ++i) if (g_bound[i] == k) return kFreeBanks[i];
    return ~0u;
}

// A number for a fighter's bank: the one it has, or one nobody has loaded or asked for.
uint32_t BindBank(const PPCContext& ctx, uint8_t* base, int k)
{
    if (const uint32_t has = BoundBank(k); has != ~0u) return has;
    const auto used = [&](uint32_t bank) {
        const uint32_t lists = GRead32(base, kBankLists);
        for (uint32_t l = kFightLists; lists && l <= kLastFightList; ++l)
            for (uint32_t at = GRead32(base, lists + 24 * l); at && at < GRead32(base, lists + 24 * l + 4); at += 20)
                if (GRead32(base, at + 4) == bank) return true;
        const uint32_t object = Result(sub_8259BAD8, ctx, base, bank);
        return !object || GRead32(base, object + 4) != 0;
    };
    for (size_t i = 0; i < std::size(kFreeBanks); ++i)
    {
        if (g_bound[i] >= 0 && used(kFreeBanks[i])) continue;
        g_bound[i] = k;
        for (const uint32_t n : g_sounds[k].rows) GWrite32(base, g_soundTable + 16 * n + 4, kFreeBanks[i]);
        return kFreeBanks[i];
    }
    return ~0u;
}
}

PPC_FUNC(sub_825A3318)                                    // the sound table (r3: where its size goes)
{
    if (!All(base).empty()) BuildSounds(ctx, base);
    if (!g_soundTable) { __imp__sub_825A3318(ctx, base); return; }
    if (ctx.r3.u32) GWrite32(base, ctx.r3.u32, g_soundCount);
    ctx.r3.u64 = g_soundTable;
}

PPC_FUNC(sub_825A2F08)                                    // how many shouts of a category: (id, category)
{
    const Sounds* s = SoundsOf(ctx, base, ctx.r3.u32);
    if (!s || ctx.r4.u32 > 9) { __imp__sub_825A2F08(ctx, base); return; }
    const uint32_t bit = GRead32(base, kCategories + 4 * ctx.r4.u32);
    uint32_t n = 0;
    for (uint32_t i = 0; i < s->count; ++i) n += (GRead16(base, s->shouts + 16 * i + 12) & bit) != 0;
    ctx.r3.u64 = n;
}

PPC_FUNC(sub_825A2DF8)                                    // one of them: (id, category, which); category 6 from the last on
{
    const Sounds* s = SoundsOf(ctx, base, ctx.r3.u32);
    if (!s || ctx.r4.u32 > 9) { __imp__sub_825A2DF8(ctx, base); return; }
    const uint32_t category = ctx.r4.u32, bit = GRead32(base, kCategories + 4 * category);
    std::vector<uint32_t> of;
    for (uint32_t i = 0; i < s->count; ++i)
        if (category >= 8 || (GRead16(base, s->shouts + 16 * i + 12) & bit)) of.push_back(s->shouts + 16 * i);
    const uint32_t which = ctx.r5.u32;
    ctx.r3.u64 = which >= of.size() ? 0 : of[category == 6 ? of.size() - 1 - which : which];
}

PPC_FUNC(sub_82591360)                                    // a move's sound: (which, kind, player), kind 1 the fighter's own
{
    const Sounds* s = ctx.r4.u32 == 1 && ctx.r5.u32 ? SoundsOf(ctx, base, GRead32(base, ctx.r5.u32 + 84)) : nullptr;
    if (!s || GRead32(base, ctx.r5.u32 + 76) >= 4) { __imp__sub_82591360(ctx, base); return; }
    if (ctx.r3.u32 >= s->effects.size() || s->effects[ctx.r3.u32] == ~0u) return;
    ctx.r3.u64 = s->effects[ctx.r3.u32];
    sub_8259E948(ctx, base);
}

PPC_FUNC(sub_82591960)                                    // a win quote: (3, which, player)
{
    const Sounds* s = ctx.r5.u32 ? SoundsOf(ctx, base, GRead32(base, ctx.r5.u32 + 84)) : nullptr;
    if (s) ctx.r4.u64 = ctx.r4.u32 + All(base)[s - g_sounds.data()].voice.quotes;
    t_quote = s;
    __imp__sub_82591960(ctx, base);
    t_quote = false;
}

PPC_FUNC(sub_825A55F8)                                    // the number of a fighter's shout bank: asked when a fight loads
{
    t_letGo |= ctx.r3.u32 == 0;
    if (const Sounds* s = SoundsOf(ctx, base, ctx.r3.u32)) { ctx.r3.u64 = BindBank(ctx, base, int(s - g_sounds.data())); return; }
    __imp__sub_825A55F8(ctx, base);
}

PPC_FUNC(sub_825A5300)                                    // and of its win quotes: (2, id), the same bank
{
    if (const Sounds* s = SoundsOf(ctx, base, ctx.r4.u32))
    {
        ctx.r3.u64 = t_quote ? BoundBank(int(s - g_sounds.data())) : ~0u;
        return;
    }
    __imp__sub_825A5300(ctx, base);
}

PPC_FUNC(sub_825A6010)                                    // the file of a bank number
{
    for (size_t i = 0; i < std::size(kFreeBanks); ++i)
        if (ctx.r3.u32 == kFreeBanks[i] && g_bound[i] >= 0) { ctx.r3.u64 = Key("se_Chr_" + All(base)[g_bound[i]].code + ".nus3bank"); return; }
    __imp__sub_825A6010(ctx, base);
}

PPC_FUNC(sub_825A0FD0)                                    // between fights every fighter's bank files are let go
{
    t_letGo = false;
    __imp__sub_825A0FD0(ctx, base);
    if (!t_letGo || !g_soundTable) return;                // (only when no fight has any left)
    static const uint32_t key = xlive::GuestAlloc(4);
    const uint32_t cache = Result(sub_822659C8, ctx, base, 0);
    for (size_t k = 0; key && k < g_sounds.size(); ++k)
    {
        if (!g_sounds[k].shouts) continue;
        GWrite32(base, key, Key("se_Chr_" + All(base)[k].code + ".nus3bank"));
        Result(sub_82A83D48, ctx, base, cache, key);
    }
}

PPC_FUNC(sub_825A3CD8)                                    // the announcer's call of a name: (id, 1 the select screen's)
{
    const Fighter* f = ById(base, ctx.r3.u32);
    if (!f) { __imp__sub_825A3CD8(ctx, base); return; }
    if (t_list && t_step && t_step->pressed) { ctx.r3.u64 = 8256; return; }   // (not picked yet: the list's own sound)
    const Sounds* s = SoundsOf(ctx, base, f->id);
    const bool select = ctx.r4.u8 != 0;
    ctx.r3.u64 = f->donorId;
    __imp__sub_825A3CD8(ctx, base);
    const auto own = s ? s->moved.find(ctx.r3.u32) : decltype(s->moved.find(0)){};
    ctx.r3.u64 = !s ? ~0u : select ? (s->name ? s->name : ~0u) : own != s->moved.end() ? own->second : ~0u;
}

// Streamed lines, by keys in tables of 63: the donor's row has the added fighter's meanwhile.
template <PPCFunc* original> static void Streams(PPCContext& ctx, uint8_t* base)
{
    const Fighter* f = ById(base, ctx.r3.u32);
    if (!f || !f->voice.quotes) { original(ctx, base); return; }
    const uint32_t at[] = { kIntroLines[0] + 4 * f->donorId, kIntroLines[1] + 4 * f->donorId, kLongQuotes + 4 * f->donorId };
    const uint32_t theirs[] = { GRead32(base, at[0]), GRead32(base, at[1]), GRead32(base, at[2]) };
    for (int i = 0; i < 3; ++i) GWrite32(base, at[i], Key((i < 2 ? "rm_Dst_" : "rm_Dwi_") + f->code + ".nus3bank"));
    ctx.r3.u64 = f->donorId;
    original(ctx, base);
    for (int i = 0; i < 3; ++i) GWrite32(base, at[i], theirs[i]);
}
PPC_FUNC(sub_825933B0) { Streams<__imp__sub_825933B0>(ctx, base); }
PPC_FUNC(sub_825936C0) { Streams<__imp__sub_825936C0>(ctx, base); }

// ---- its results: wins, losses, rank -----------------------------------------------------------
// The profile has 63 rows of 76 bytes (+9216, by id) and other saved fields behind them. A match copies the rows of a
// side's two members into the side, counts there and copies back. An added fighter's row is in a file of ours, one for
// each profile: "TTT2ADF1", then {code, 16 bytes, row, 76 bytes, as the game has it}. By code: the ids follow the order
// of the pack. Player 2 and the computer's sides are of other kinds (byte 0 of the side) and have no rows.
namespace {
struct Span { uint32_t row, member, size; };
constexpr Span kShort[] = { { 0, 4740, 1 }, { 2, 4742, 2 }, { 4, 4744, 3 }, { 12, 4756, 8 } };         // what 82657DB0 copies
constexpr Span kRest[] = { { 20, 4820, 1 }, { 24, 4824, 2 }, { 26, 4826, 3 }, { 32, 4832, 28 } };      // and the full copy
constexpr uint32_t kRowBytes = 76, kCodeBytes = 16, kEntry = kRowBytes + kCodeBytes;
constexpr char kMagic[] = "TTT2ADF1";
using Row = std::array<uint8_t, kRowBytes>;
std::mutex g_rowsLock;
std::unordered_map<std::string, Row> g_rows;              // those of the profile g_rowsOf
std::filesystem::path g_rowsOf;

bool Rows()                                               // (g_rowsLock held) false: nobody signed in
{
    std::filesystem::path file;
    if (SaveUserRoot(file)) return false;
    file /= L"added-fighters.dat";
    if (file == g_rowsOf) return true;
    g_rowsOf = file;
    g_rows.clear();
    FILE* f = _wfopen(file.c_str(), L"rb");
    if (!f) return true;
    char entry[kEntry];
    if (std::fread(entry, 1, 8, f) == 8 && !std::memcmp(entry, kMagic, 8))
        while (std::fread(entry, 1, kEntry, f) == kEntry)
        {
            Row row;
            std::memcpy(row.data(), entry + kCodeBytes, kRowBytes);
            g_rows[std::string(entry, strnlen(entry, kCodeBytes))] = row;
        }
    std::fclose(f);
    return true;
}

void StoreRows()                                          // (g_rowsLock held) a whole new file, then in the old one's place
{
    std::error_code ec;
    std::filesystem::create_directories(g_rowsOf.parent_path(), ec);
    std::filesystem::path part = g_rowsOf;
    part += L".tmp";
    FILE* f = _wfopen(part.c_str(), L"wb");
    bool ok = f && std::fwrite(kMagic, 1, 8, f) == 8;
    for (const auto& [code, row] : g_rows)
    {
        char entry[kEntry] = {};
        std::memcpy(entry, code.data(), std::min<size_t>(code.size(), kCodeBytes));
        std::memcpy(entry + kCodeBytes, row.data(), kRowBytes);
        ok = ok && std::fwrite(entry, 1, kEntry, f) == kEntry;
    }
    if (f && std::fclose(f)) ok = false;
    if (ok) std::filesystem::rename(part, g_rowsOf, ec);
    if (!ok || ec) std::fprintf(stderr, "[fighters] the results could not be saved\n");
}

bool HasRows(uint8_t* base, uint32_t side) { return GRead8(base, side) == 1 || GRead8(base, side) == 3; }

void CopyRow(uint8_t* base, uint32_t side, uint32_t m, Row& row, bool toSide, bool all)
{
    const auto copy = [&](uint8_t* theirs, uint32_t at, uint32_t size) {
        if (toSide) std::memcpy(theirs, row.data() + at, size);
        else std::memcpy(row.data() + at, theirs, size);
    };
    for (const Span& s : kShort) copy(base + side + 4288 * m + s.member, s.row, s.size);
    if (!all) return;
    for (const Span& s : kRest) copy(base + side + 4288 * m + s.member, s.row, s.size);
    copy(base + side + 14948 + 16 * m, 60, 16);
}

// Member m of a side is this fighter: the game's copy has made it 62 and given it that row (a mob nobody plays, so a
// fighter without results starts as every fighter does).
void Fill(uint8_t* base, uint32_t side, uint32_t m, const Fighter& f, bool all)
{
    GWrite8(base, side + 640 + 4288 * m, uint8_t(f.id));
    if (!HasRows(base, side)) return;
    std::lock_guard lock(g_rowsLock);
    if (!Rows()) return;
    const auto row = g_rows.find(f.code);
    if (row != g_rows.end()) CopyRow(base, side, m, row->second, true, all);
    static const bool trace = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "[fighters] results of %s to side %08X member %u%s: rank %u, %u W %u L\n", f.code.c_str(), side, m,
                            row == g_rows.end() ? " (none yet)" : "", GRead8(base, side + 4288 * m + 4740),
                            GRead32(base, side + 4288 * m + 4756), GRead32(base, side + 4288 * m + 4760));
}

void Keep(uint8_t* base, uint32_t side, uint32_t m, const Fighter& f, bool all)
{
    std::lock_guard lock(g_rowsLock);
    if (!Rows()) return;
    const auto old = g_rows.find(f.code);
    Row row{};
    if (old != g_rows.end()) row = old->second;
    else std::memcpy(row.data(), base + side + 9216 + kRowBytes * 62, kRowBytes);
    CopyRow(base, side, m, row, false, all);
    static const bool trace = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    if (trace) std::fprintf(stderr, "[fighters] results of %s from side %08X member %u: rank %u, %u W %u L\n", f.code.c_str(), side, m,
                            GRead8(base, side + 4288 * m + 4740), GRead32(base, side + 4288 * m + 4756), GRead32(base, side + 4288 * m + 4760));
    if (old != g_rows.end() && old->second == row) return;
    g_rows[f.code] = row;
    StoreRows();
}
}

PPC_FUNC(sub_8265A3B0)                                    // fills a side: (side, id, id)
{
    const uint32_t side = ctx.r3.u32, ids[2] = { ctx.r4.u32, ctx.r5.u32 };
    __imp__sub_8265A3B0(ctx, base);
    for (uint32_t m = 0; m < 2; ++m) if (const Fighter* f = ById(base, ids[m])) Fill(base, side, m, *f, true);
}

PPC_FUNC(sub_82658188)                                    // the short copy: (side, id, id)
{
    const uint32_t side = ctx.r3.u32, ids[2] = { ctx.r4.u32, ctx.r5.u32 };
    __imp__sub_82658188(ctx, base);
    for (uint32_t m = 0; m < 2; ++m) if (const Fighter* f = ById(base, ids[m])) Fill(base, side, m, *f, false);
}

// Team Battle's next fight: (match, side) gives the side's places to the next of its team, the last one left both. A new
// one goes from record to id, ids above 62 become 62 in the side, and back to a record: without the hooks above an added
// fighter came in as that mob (Paul's picture, no intro) and the fight never began.
PPC_FUNC(sub_825BF5A8)
{
    const uint32_t match = ctx.r3.u32, s = ctx.r4.u32;
    __imp__sub_825BF5A8(ctx, base);
    t_next = nullptr;
    const uint32_t game = s < 2 ? GRead32(base, 0x82E6C5A8) : 0, sides = game ? GRead32(base, game + 256) : 0;
    const uint32_t side = sides ? GRead32(base, sides + 60 + 4 * s) : 0;
    if (!side) return;
    for (uint32_t m = 0; m < 2; ++m)
    {
        const uint32_t at = Record(base, GRead32(base, match + 432 + 4 * (s + 2 * m)));
        const Fighter* f = at ? ById(base, GRead32(base, at + kId)) : nullptr;
        if (f && GRead8(base, side + 640 + 4288 * m) == 62) Fill(base, side, m, *f, true);
    }
}

// The select screen's slots (sub_82640D08: the side in r24, the screen in r28) ask for the row of a picture place, the
// first member's from +172 and the second's from +180. It finds no record of an added fighter's place and asks for id 0.
PPC_FUNC(sub_82371D80)                                    // (rows, id) -> row
{
    const uint32_t from = uint32_t(ctx.lr);
    if (!g_fighters.empty() && from >= 0x82640D08 && from < 0x82641300 && ctx.r24.u32 < 2)
    {
        static const uint32_t own = xlive::GuestAlloc(kRowBytes);
        const uint32_t rows = ctx.r3.u32, k = GRead32(base, ctx.r28.u32 + (from < 0x826410BC ? 172 : 180) + 4 * ctx.r24.u32) - kOwnPlace;
        if (k < g_fighters.size() && own)
        {
            std::memcpy(base + own, base + rows + kRowBytes * 62, kRowBytes);
            std::lock_guard lock(g_rowsLock);
            if (HasRows(base, rows - 9216) && Rows())
                if (const auto row = g_rows.find(g_fighters[k].code); row != g_rows.end()) std::memcpy(base + own, row->second.data(), kRowBytes);
            ctx.r3.u64 = own;
            return;
        }
    }
    __imp__sub_82371D80(ctx, base);
}

// ---- the match set-up --------------------------------------------------------------------------
// A side of the match (also the player's profile: two members of 4288 bytes, the id a byte at +640) gets the ids from
// several places, each writing 62 for anything above. The mode manager has the records, so whoever asks for a side
// finds an added fighter's id put back.
void added_fighters::SideIds(uint8_t* base, uint32_t at, uint32_t side)   // (from sub_82653478, the side: gin_trace.cpp)
{
    if (!at || side > 1 || g_fighters.empty()) return;
    const uint32_t match = GRead32(base, 0x82E6C5A8), modes = match ? GRead32(base, match + 240) : 0;
    const uint32_t mode = modes ? GRead32(base, modes + 240) : 0;
    for (uint32_t m = 0; mode && m < 2; ++m)
    {
        const uint32_t byte = at + 640 + 4288 * m;
        if (GRead8(base, byte) != 62) continue;
        if (const uint32_t record = Record(base, GRead32(base, mode + 432 + 4 * (side + 2 * m))))
            if (const Fighter* f = ById(base, GRead32(base, record + kId))) Fill(base, at, m, *f, true);
    }
}

// Online nothing has the records yet: the byte of a side is what is sent to the other PC, and what came from there (whole
// words) is written to the byte the same way. Each time the id is put back right after the game wrote 62.
static void PutId(const PPCContext& ctx, uint8_t* base, uint32_t side, uint32_t m, uint32_t id, bool own)
{
    const Fighter* f = ById(base, id);
    const uint32_t match = f && side < 2 && m < 2 ? GRead32(base, 0x82E6C5A8) : 0, sides = match ? GRead32(base, match + 256) : 0;
    if (!sides || Online(base)) return;
    PPCContext c = ctx;
    c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    c.r3.u64 = sides;
    c.r4.u64 = side;
    sub_82653478(c, base);
    if (!c.r3.u32) return;
    if (own) Fill(base, c.r3.u32, m, *f, true);
    else GWrite8(base, c.r3.u32 + 640 + 4288 * m, uint8_t(id));
}

PPC_FUNC(sub_8227CFC0)                                    // a pick is made: (select side, record, costume, sound)
{
    const uint32_t from = ctx.r3.u32, m = GRead32(base, from + 340), record = Record(base, ctx.r4.u32), side = GRead32(base, from + 320);
    __imp__sub_8227CFC0(ctx, base);
    if (record) PutId(ctx, base, side, m, GRead32(base, record + kId), true);
}

// (side, name plate), called right after a side got the ids of the exchange: sub_826689C8, r29 what that PC sent, and
// sub_82614808, r29 the session with this PC's own.
PPC_FUNC(sub_8235E660)
{
    const uint32_t from = uint32_t(ctx.lr), side = ctx.r3.u32, r29 = ctx.r29.u32;
    __imp__sub_8235E660(ctx, base);
    if (g_fighters.empty()) return;
    const uint32_t ids = from > 0x826689C8 && from < 0x82668C84 ? r29 : from > 0x82614808 && from < 0x82614A70 ? r29 + 8444 : 0;
    for (uint32_t m = 0; ids && m < 2; ++m) PutId(ctx, base, side, m, GRead32(base, ids + 4 * m), false);
}

// After a fight each member's results go to the profile's row of its id, 76 bytes each from +9216. There are 63 rows and
// other saved fields after them, so the game puts an added fighter's in row 62 (a mob nobody plays), which is then put
// back; they are kept in our own file.
template <PPCFunc* original, bool all> static void WriteResults(PPCContext& ctx, uint8_t* base)
{
    const uint32_t profile = ctx.r3.u32, spare = profile + 9216 + 76 * 62;
    uint8_t ids[2] = {}, row[76];
    bool any = false;
    for (uint32_t m = 0; m < 2 && !g_fighters.empty(); ++m)
    {
        ids[m] = GRead8(base, profile + 640 + 4288 * m);
        if (ids[m] < 63) continue;
        any = true;
        GWrite8(base, profile + 640 + 4288 * m, 62);
    }
    if (any) std::memcpy(row, base + spare, sizeof row);
    original(ctx, base);
    if (!any) return;
    std::memcpy(base + spare, row, sizeof row);
    for (uint32_t m = 0; m < 2; ++m)
    {
        if (ids[m] < 63) continue;
        GWrite8(base, profile + 640 + 4288 * m, ids[m]);
        if (const Fighter* f = HasRows(base, profile) && !(m && ids[0] == ids[1]) ? ById(base, ids[m]) : nullptr) Keep(base, profile, m, *f, all);
    }
}
// The result screens of Survival, Time Attack and Team Battle (+40: 0, 1, 2) name their fighters' faces from tables of 59
// by id. While one runs, an added fighter on it goes by the number of a fighter who is not, whose row has its labels.
PPC_FUNC(sub_8263C598)
{
    constexpr uint32_t kFaces[2] = { 0x82E0C480, 0x82E0C5A8 }, kFacesLost = 0x82E0CB58, kNames = 0x82E0CD30, kCount = 59;
    const uint32_t screen = ctx.r3.u32, kind = GRead32(base, screen + 40);
    const uint32_t rows = kind == 0 ? 1 : kind == 1 ? 12 : kind == 2 ? 15 : 0, size = kind == 2 ? 20 : 24, ids = kind == 2 ? 4 : 2;
    std::vector<std::pair<uint32_t, uint32_t>> before;    // what is put back: {address, word}
    std::vector<uint32_t> added;                          // where added fighters are
    uint64_t taken = 0;
    for (uint32_t r = 0; r < rows; ++r)
        for (uint32_t i = 0; i < ids; ++i)
        {
            const uint32_t at = screen + 44 + size * r + 4 * i, id = GRead32(base, at);
            if (id < kCount) taken |= uint64_t(1) << id;
            else if (ById(base, id)) added.push_back(at);
        }
    std::unordered_map<uint32_t, uint32_t> number;        // the added fighter's id -> the one it goes by
    const auto put = [&](uint32_t at, uint32_t word) { before.push_back({ at, GRead32(base, at) }); GWrite32(base, at, word); };
    for (const uint32_t at : added)
    {
        const Fighter* f = ById(base, GRead32(base, at));
        const auto [n, first] = number.try_emplace(f->id, 0);
        if (first)
        {
            uint32_t free = 0;
            while (free < kCount - 1 && (taken >> free & 1)) ++free;
            taken |= uint64_t(1) << free;
            n->second = free;
            static std::unordered_map<std::string, uint32_t> labels;        // made once each
            const auto label = [&](const std::string& text) {
                uint32_t& made = labels[text];
                if (!made) made = String(base, text);
                return made;
            };
            for (const uint32_t table : kFaces) put(table + 4 * free, label("face_" + f->code));
            put(kFacesLost + 8 * free, label("face_" + f->code));
            put(kFacesLost + 8 * free + 4, label("face_" + f->code + "_lose"));
            put(kNames + 4 * free, label("chara_name_s_" + f->code));
        }
        put(at, n->second);
    }
    __imp__sub_8263C598(ctx, base);
    for (auto b = before.rbegin(); b != before.rend(); ++b) GWrite32(base, b->first, b->second);
}

PPC_FUNC(sub_82657DB0) { WriteResults<__imp__sub_82657DB0, false>(ctx, base); }
PPC_FUNC(sub_82659F48) { WriteResults<__imp__sub_82659F48, true>(ctx, base); }

// The costume list (side, id): its pictures' container by id, asked for by sub_8227DB70 and taken by sub_8227ED80, which
// also takes the costumes from {entries, count} rows by id. An added fighter has one costume: the donor's first. One with
// versions has a container of ours: the versions' pictures first, then his own as they were.
template <PPCFunc* original> static void CostumeList(PPCContext& ctx, uint8_t* base)
{
    const Chooser& c = g_chooser[GRead32(base, ctx.r3.u32 + 320) & 1];
    const uint32_t id = c.page >= 0 && !Online(base) ? uint32_t(c.page) : ctx.r4.u32;      // whose costumes
    const Fighter* f = ById(base, id);
    const bool versions = !Online(base) && !VersionsOf(id).empty() && (f || id < 59);
    ctx.r4.u64 = id;
    if (!f && !versions) { original(ctx, base); return; }
    const uint32_t game = f ? f->donorId : id;
    const uint32_t key = kCostumePictures + 4 * game, count = kCostumeLists + 8 * game + 4;
    const uint32_t theirs[2] = { GRead32(base, key), GRead32(base, count) };
    const std::string code = f ? f->code : reinterpret_cast<const char*>(base + GRead32(base, kCodes + 4 * id));
    GWrite32(base, key, Key(versions ? "versions/" + code + ".nut" : code + "/art/costumes.nut"));
    if (f) GWrite32(base, count, 1);
    ctx.r4.u64 = game;
    original(ctx, base);
    GWrite32(base, key, theirs[0]);
    GWrite32(base, count, theirs[1]);
}
PPC_FUNC(sub_8227DB70) { CostumeList<__imp__sub_8227DB70>(ctx, base); }
PPC_FUNC(sub_8227ED80)
{
    const uint32_t side = ctx.r3.u32, id = ctx.r4.u32;
    CostumeList<__imp__sub_8227ED80>(ctx, base);
    Chooser& c = g_chooser[GRead32(base, side + 320) & 1];
    c.rows.clear();
    c.looks.clear();
    if (!(ctx.r3.u32 & 0xFF) || Online(base)) return;
    const uint32_t owner = c.page >= 0 ? uint32_t(c.page) : id;
    c.rows = VersionsOf(id);
    uint32_t rows = GRead8(base, side + kListCount);
    const auto at = [&](uint32_t row) { return side + kListRows + 12 * row; };       // {kind, his own costume's number, picture}
    c.first = 0;
    while (c.first < rows && GRead32(base, at(c.first)) != kPadRow) ++c.first;
    if (const Fighter* f = ById(base, owner))             // his bodies: the pictures lie one behind the other
    {
        const uint32_t pictures = GRead32(base, at(0) + 8), more = VersionsOf(owner).empty() ? 0 : uint32_t(VersionsOf(owner).size());
        c.looks = f->outfits;
        c.looks.insert(c.looks.begin(), owner == id ? std::string() : f->code);
        c.looks.resize(std::min<size_t>(c.looks.size(), 14));              // (the game takes no costume number above 13)
        std::vector<std::array<uint8_t, 12>> made;        // the rows of his customised costumes, which come after his bodies
        for (uint32_t row = c.first; row < rows; ++row)   // (a version's page: the store was read again for it)
            std::memcpy(made.emplace_back().data(), base + at(row), 12);
        rows = c.first = uint32_t(c.looks.size());
        for (uint32_t row = 0; row < rows; ++row)
        {
            GWrite32(base, at(row), 0);
            GWrite8(base, at(row) + 4, 0);
            GWrite32(base, at(row) + 8, pictures + row + (owner == id ? 0 : more));
        }
        for (size_t k = 0; k < made.size() && rows < kMostRows; ++k, ++rows) std::memcpy(base + at(rows), made[k].data(), 12);
        GWrite8(base, side + kListCount, uint8_t(rows));
    }
    else if (owner != id)                                 // TTT2's own costumes on another version: none of the made ones
    {
        rows = c.first;
        const uint32_t more = uint32_t(VersionsOf(owner).size());
        c.looks.assign(rows, reinterpret_cast<const char*>(base + GRead32(base, kCodes + 4 * owner)));
        for (uint32_t row = 0; row < rows; ++row) GWrite32(base, at(row) + 8, GRead32(base, at(row) + 8) + more);
        GWrite8(base, side + kListCount, uint8_t(rows));
    }
    if (owner != id) { c.rows.clear(); return; }
    // the versions' pictures lie in their order before his own, so a row keeps its version's place among them (which) when
    // the room's roster leaves others out
    const uint32_t versions = uint32_t(c.rows.size());
    std::vector<uint32_t> which;
    for (uint32_t k = 0; k < versions; ++k)
        if (const Fighter* v = ById(base, c.rows[k]); v && Allowed(*v)) { c.rows[which.size()] = c.rows[k]; which.push_back(k); }
    c.rows.resize(which.size());
    if (c.rows.size() > kMostRows - c.first) c.rows.resize(kMostRows - c.first);
    if (!versions || !c.first) { c.rows.clear(); return; }
    if (std::getenv("TTT2_FIGHTERS_TRACE")) std::fprintf(stderr, "[fighters] list of %u: %u of his own, then %zu versions\n", id, c.first, c.rows.size());
    const uint32_t more = uint32_t(c.rows.size()), pictures = GRead32(base, at(0) + 8);
    rows = std::min(rows + more, kMostRows);
    for (uint32_t row = rows; row-- > c.first + more;) std::memmove(base + at(row), base + at(row - more), 12);
    for (uint32_t row = 0; row < c.first; ++row) GWrite32(base, at(row) + 8, pictures + versions + row);
    for (uint32_t k = 0; k < more; ++k)
    {
        GWrite32(base, at(c.first + k), 0);
        GWrite8(base, at(c.first + k) + 4, 0);
        GWrite32(base, at(c.first + k) + 8, pictures + which[k]);
    }
    GWrite8(base, side + kListCount, uint8_t(rows));
}

// The best 50 of Time Attack and of Survival are in the save data with the two ids of the team, 60 for no partner. Ids
// above 62 were stored as 62, a mob. The donor's id stands for an added fighter: it also means something to the plain game.
static void DonorIds(PPCContext& ctx, uint8_t* base)      // (data, result, id, id)
{
    if (const Fighter* f = ById(base, ctx.r5.u32)) ctx.r5.u64 = f->donorId;
    if (const Fighter* f = ById(base, ctx.r6.u32)) ctx.r6.u64 = f->donorId;
}
PPC_FUNC(sub_8265AA28) { DonorIds(ctx, base); __imp__sub_8265AA28(ctx, base); }
PPC_FUNC(sub_8265ACA0) { DonorIds(ctx, base); __imp__sub_8265ACA0(ctx, base); }

// The Replay Theater's list asks for a fighter's record by (list, line, side, member) and has no face for an added one: Armor
// King stood there. It gets the donor's. The replay itself keeps and plays the added fighter.
PPC_FUNC(sub_8256E210)
{
    __imp__sub_8256E210(ctx, base);
    const uint32_t at = Record(base, ctx.r3.u32);
    const Fighter* f = at ? ById(base, GRead32(base, at + kId)) : nullptr;
    if (!f) return;
    ctx.r3.u64 = f->donorId;
    ctx.r4.u64 = 0;
    __imp__sub_82276218(ctx, base);
}

// Customised costumes: set 12 of the save data, one file per id, 63 of them, each read into one of the store's two places
// ({state, id, .., the file's bytes from +16, .., read at all}) by sub_8272A5F0 and written from it by sub_8272A3C8. An
// added fighter's is a file of ours beside the save data, read and written at once: the game's own way waits for the
static bool CustomizeTrace() { static const bool on = std::getenv("TTT2_CUSTOMIZE_TRACE") != nullptr; return on; }
constexpr uint32_t kStorePlace = 0x4FF30, kStoreBytes = 0x4FF10, kStoreRead = 0x4FF20;
// save data, which has no such file.

static std::filesystem::path StoreFile(const Fighter& f)
{
    const wchar_t* given = _wgetenv(L"TTT2_SAVE_ROOT");
    const wchar_t* local = _wgetenv(L"LOCALAPPDATA");
    std::filesystem::path root;
    if (given && *given) root = given;
    else if (local && *local) root = std::filesystem::path(local) / L"TTT2Recomp" / L"saves";
    else return {};
    wchar_t hex[17];
    swprintf(hex, 17, L"%016llX", static_cast<unsigned long long>(profiles::ActiveXuid()));
    return root / hex / ("customize-" + f.code + ".dat");      // (a file: a folder there would be taken for save content)
}

PPC_FUNC(sub_827188A0)                                    // (manager, place, id): load it
{
    const Fighter* f = ById(base, ctx.r5.u32);
    const uint32_t store = GRead32(base, ctx.r3.u32 + 32), place = store + kStorePlace * ctx.r4.u32;
    if (CustomizeTrace()) std::fprintf(stderr, "[customize] store: load %u to place %u (from %08X)\n", ctx.r5.u32, ctx.r4.u32, uint32_t(ctx.lr));
    if (!f || !store || ctx.r4.u32 > 1 || GRead32(base, place)) { if (f) ctx.r5.u64 = 62; __imp__sub_827188A0(ctx, base); return; }
    Call(sub_8272B028, ctx, base, place + 16);            // (nothing customised, as the game starts its own read)
    GWrite32(base, place + 4, f->id);
    GWrite8(base, place + kStoreRead, 0);
    std::vector<uint8_t> bytes(kStoreBytes);
    std::error_code failed;
    const std::filesystem::path file = StoreFile(*f);
    if (file.empty() || std::filesystem::file_size(file, failed) != kStoreBytes || failed) return;
    if (FILE* in = _wfopen(file.c_str(), L"rb"))
    {
        if (std::fread(bytes.data(), 1, bytes.size(), in) == bytes.size())
        {
            std::memcpy(base + place + 16, bytes.data(), bytes.size());
            GWrite8(base, place + kStoreRead, 1);
        }
        std::fclose(in);
    }
}

PPC_FUNC(sub_827188B8)                                    // (manager, place, id): store it
{
    const Fighter* f = ById(base, ctx.r5.u32);
    const uint32_t store = GRead32(base, ctx.r3.u32 + 32), place = store + kStorePlace * ctx.r4.u32;
    if (!f || !store || ctx.r4.u32 > 1) { __imp__sub_827188B8(ctx, base); return; }
    std::error_code failed;
    const std::filesystem::path file = StoreFile(*f), part = file.wstring() + L".part";
    if (file.empty()) return;
    std::filesystem::create_directories(file.parent_path(), failed);
    FILE* out = _wfopen(part.c_str(), L"wb");
    if (!out) return;
    const bool written = std::fwrite(base + place + 16, 1, kStoreBytes, out) == kStoreBytes;
    if (std::fclose(out) == 0 && written) std::filesystem::rename(part, file, failed);
    if (std::getenv("TTT2_FIGHTERS_TRACE")) std::fprintf(stderr, "[fighters] %s's customised costumes are stored\n", f->code.c_str());
}

PPC_FUNC(sub_82718930)                                    // (manager, side, side, id): the decals of it, which go by the donor
{
    if (const Fighter* f = ById(base, ctx.r6.u32)) ctx.r6.u64 = f->donorId;
    __imp__sub_82718930(ctx, base);
}

// The shop's names of a fighter's items are a file of his, its key from a list by id: the donor's, whose items they are
// (the fighter's rows of the shop list are the donor's, by the same labels).
PPC_FUNC(sub_82725088)                                    // (shop): ask for the names of the fighter at +60
{
    const uint32_t shop = ctx.r3.u32, id = GRead32(base, shop + 60);
    const Fighter* f = ById(base, id);
    if (f) GWrite32(base, shop + 60, f->donorId);
    __imp__sub_82725088(ctx, base);
    if (f) GWrite32(base, shop + 60, id);
}

// Saved ghosts: set 8 of the save data, one of 64 KB per select id, 63 of them. Added fighters have none: a request for
// one is never answered (the VS screen waits for it), and storing one would go past the set.
PPC_FUNC(sub_82554F08)                                    // (wanted ids, id): add it
{
    if (g_fighters.empty() || ctx.r4.u32 < 63) __imp__sub_82554F08(ctx, base);
}

PPC_FUNC(sub_82555070)                                    // (store, id): is there one
{
    if (!g_fighters.empty() && ctx.r4.u32 >= 63) ctx.r3.u64 = 0;
    else __imp__sub_82555070(ctx, base);
}

PPC_FUNC(sub_82555168)                                    // (store, ghost): keep it under its fighter's id
{
    if (!g_fighters.empty() && ctx.r4.u32 && GRead32(base, ctx.r4.u32 + 20) >= 63) return;
    __imp__sub_82555168(ctx, base);
}

// How often each fighter was used: a table of 59 counters in the save data, with other fields behind it.
PPC_FUNC(sub_8258CAE8)                                    // (counters, id, by how many)
{
    if (!ById(base, ctx.r4.u32)) __imp__sub_8258CAE8(ctx, base);
}

PPC_FUNC(sub_8258CFE0)                                    // and each pair: 59 x 59 (counters, id, id, by how many, which)
{
    if (!ById(base, ctx.r4.u32) && !ById(base, ctx.r5.u32)) __imp__sub_8258CFE0(ctx, base);
}

// The game's own complaint about an id past its tables (it goes on with it): research, to find readers of such a table.
PPC_FUNC(sub_8225D460)
{
    static const bool trace = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    if (trace && !g_fighters.empty())
        std::fprintf(stderr, "[fighters] the game complains: %s, line %u (lr %08X)\n", reinterpret_cast<const char*>(base + ctx.r3.u32), ctx.r6.u32, uint32_t(ctx.lr));
    __imp__sub_8225D460(ctx, base);
}

// ---- its files ---------------------------------------------------------------------------------
// The game's archives: sub_823C0190 (list, device, is it the title update) reads the index of each, by names of a table: 42 of the
// disc, one of the update, "data100". An archive's offsets are signed, so one holds 2 GB. An added fighter has one of his own,
// update:\added\<code>.ofs and .bin, read as one more of the update's. (A file in two archives is the last one's.)
PPC_FUNC(sub_823C0190)
{
    constexpr uint32_t kUpdateName = 0x8204BF90;          // char*
    const PPCContext call = ctx;
    __imp__sub_823C0190(ctx, base);
    if (!(call.r5.u32 & 0xFF)) return;
    const PPCContext answer = ctx;
    const uint32_t name = GRead32(base, kUpdateName);
    int read = 0;
    for (const Fighter& f : All(base))
    {
        std::error_code e;
        if (!std::filesystem::exists(std::string(GameFilesRoot()) + "/update/added/" + f.code + ".ofs", e)) continue;
        const uint32_t own = String(base, "added\\" + f.code);
        if (!own) break;
        GWrite32(base, kUpdateName, own);
        ctx = call;
        __imp__sub_823C0190(ctx, base);
        ++read;
    }
    GWrite32(base, kUpdateName, name);
    ctx = answer;
    if (read) std::fprintf(stderr, "[fighters] %d archives of added fighters\n", read);
}

// The block of 4096 bytes that says what a member wears: made by the pick, sent to the other PC, read when the body is built.
static uint32_t Outfit(const PPCContext& ctx, uint8_t* base, uint32_t side, uint32_t m)      // 0: no match yet
{
    const uint32_t match = side < 2 && m < 2 ? GRead32(base, 0x82E6C5A8) : 0, sides = match ? GRead32(base, match + 256) : 0;
    if (!sides) return 0;
    PPCContext c = ctx;
    c.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    c.r3.u64 = sides;
    c.r4.u64 = side;
    sub_82653478(c, base);
    return c.r3.u32 ? c.r3.u32 + 640 + 4288 * m + 4 : 0;
}
static void DumpOutfit(uint8_t* base, uint32_t at, const char* when, uint32_t a, uint32_t b, uint32_t c)
{
    static const char* folder = std::getenv("TTT2_FIGHTERS_OUTFITS");                       // (development)
    static int n = 0;
    if (!folder) return;
    uint32_t sum = 0;
    for (uint32_t i = 0; at && i < 4096; ++i) sum = sum * 31 + base[at + i];
    std::fprintf(stderr, "[fighters] outfit %d %s %u %u %u at %08X sum %08X\n", n, when, a, b, c, at, sum);
    if (FILE* f = at ? std::fopen((std::string(folder) + "/outfit_" + std::to_string(n) + ".bin").c_str(), "wb") : nullptr)
    {
        std::fwrite(base + at, 1, 4096, f);
        std::fclose(f);
    }
    ++n;
}
// The last 8 bytes of the block, which the game does not use, say whose body a member wears: a mark and a code. The block goes
// where a customised costume goes, to the other PC and to the next fight of a team too.
constexpr uint32_t kLook = 4088, kLookMark = 0x4C4F4F4B;
static std::string g_look[2];                             // of the pick being made, by side
PPC_FUNC(sub_82719148)                                    // (shop, side, number, id): fills the block of a side
{
    const uint32_t shop = ctx.r3.u32, side = ctx.r4.u32;
    const PPCContext caller = ctx;
    __imp__sub_82719148(ctx, base);
    if (CustomizeTrace() && side < 2)
        std::fprintf(stderr, "[customize] block of side %u: costume %u of %u, %s (the store's place holds %u)\n", side, caller.r5.u32, caller.r6.u32,
                     GRead8(base, shop + 96 + 4096 * side) ? "customised" : "plain", GRead32(base, shop + 32) ? GRead32(base, GRead32(base, shop + 32) + kStorePlace * side + 4) : 0);
    if (side > 1 || g_fighters.empty()) return;
    PPCContext c = caller;
    c.r1.u32 = (caller.r1.u32 - 256) & ~15u;
    c.r3.u64 = shop;
    c.r4.u64 = side;
    sub_822814A0(c, base);
    if (!c.r3.u32) return;
    char code[4] = {};
    std::memcpy(code, g_look[side].c_str(), std::min<size_t>(g_look[side].size(), 3));
    GWrite32(base, c.r3.u32 + kLook, code[0] ? kLookMark : 0);
    std::memcpy(base + c.r3.u32 + kLook + 4, code, 4);
}

PPC_FUNC(sub_8227CC70)                                    // (screen, side, member, number, id): what a pick wears
{
    const uint32_t side = ctx.r4.u32, m = ctx.r5.u32, number = ctx.r6.u32, id = ctx.r7.u32;
    const PPCContext caller = ctx;
    if (side < 2 && t_step == &g_chooser[side] && t_side)
    {
        const Chooser& c = *t_step;
        const uint32_t step = GRead32(base, t_side + kStep), row = step == 13 ? c.remembered : GRead32(base, t_side + 84);
        const bool list = step == 9 || step == 13;
        if (list && row < c.looks.size()) g_look[side] = c.looks[row];
        if (list && c.page >= 0) ctx.r7.u64 = uint32_t(c.page);
    }
    __imp__sub_8227CC70(ctx, base);
    if (side < 2) g_look[side].clear();
    DumpOutfit(base, Outfit(caller, base, side, m), "pick", side * 2 + m, id, number);
}

// Whose name a fighter goes by: TTT2's own id for the Tekken 7 and Tekken 8 ones of him.
static uint32_t Name(uint8_t* base, uint32_t id)
{
    const Fighter* f = ById(base, id);
    return f && f->version ? f->base : id;
}
// The body the member of a slot wears instead of his own, "" for none. Only one of the same name's counts.
static std::string Look(const PPCContext& ctx, uint8_t* base, uint32_t slot, uint32_t id)
{
    const uint32_t at = slot < 4 ? Outfit(ctx, base, slot & 1, slot >> 1) : 0;
    if (!at || GRead32(base, at + kLook) != kLookMark) return {};
    const std::string code(reinterpret_cast<const char*>(base + at + kLook + 4), 3);
    const int stock = FighterOf(base, code);
    if (stock >= 0) return uint32_t(stock) == Name(base, id) && uint32_t(stock) != id ? code : std::string();
    for (const Fighter& f : g_fighters)
        if (!f.absent && (f.code == code || std::find(f.outfits.begin(), f.outfits.end(), code) != f.outfits.end()))
            return Name(base, f.id) == Name(base, id) && !(f.id == id && f.code == code) ? code : std::string();
    return {};
}

static uint32_t g_ownRows[64];                               // the motion rows of TTT2's own fighters
struct Wearer { std::string code; uint32_t id, row, number; };    // number: the body's own in the fighter list
static Wearer g_wearers[5];                               // by slot; no code: he wears his own

// The face animations are the wearer's and place each face joint where it is on his own head; on the head of another
// costume it belongs somewhere else (King's mask: 109 mm), so it moves by what lies between the two.
static const std::vector<std::array<float, 3>>* FaceOf(uint8_t* base, const std::string& code, uint32_t id)
{
    for (const Fighter& f : g_fighters)
        if (code.empty() ? f.id == id : f.code == code || std::find(f.outfits.begin(), f.outfits.end(), code) != f.outfits.end())
            return f.face.empty() ? nullptr : &f.face;
    return nullptr;
}

PPC_FUNC_IMPL(__imp__sub_824B7B10);
PPC_FUNC(sub_824B7B10)                                    // (figure, out): 70 values of 16 bytes, the joints' places and turns first
{
    const uint32_t figure = ctx.r3.u32, out = ctx.r4.u32;
    const PPCContext caller = ctx;
    __imp__sub_824B7B10(ctx, base);
    if (g_fighters.empty() || ctx.r3.s32 != 70) return;
    PPCContext c = caller;
    c.r3.u64 = figure;
    PPC_LOOKUP_FUNC(base, GRead32(base, GRead32(base, figure) + 28))(c, base);
    constexpr uint32_t kPlayers = 0x82E88878;
    for (uint32_t i = 0; i < 4; ++i)
    {
        if (GRead32(base, kPlayers + 4 * i) != c.r3.u32) continue;
        const Wearer& w = g_wearers[i];
        if (w.code.empty()) return;
        const auto *worn = FaceOf(base, w.code, 0), *own = FaceOf(base, {}, w.id);
        for (uint32_t j = 0; j < kFaceJoints; ++j)
            for (uint32_t k = 0; k < 3; ++k)
            {
                const uint32_t at = out + 32 * j + 4 * k;
                GWrite32(base, at, std::bit_cast<uint32_t>(std::bit_cast<float>(GRead32(base, at)) + (worn ? (*worn)[j][k] : 0.f) - (own ? (*own)[j][k] : 0.f)));
            }
        return;
    }
    static bool s_told = false;
    if (!s_told && std::getenv("TTT2_FIGHTERS_TRACE")) s_told = true, std::fprintf(stderr, "[fighters] a face of nobody: %08X\n", c.r3.u32);
}

uint32_t added_fighters::BodyOf(uint32_t player, uint32_t id)
{
    if (player >= 4 || g_wearers[player].code.empty()) return id;
    const std::string& code = g_wearers[player].code;
    for (const Fighter& f : g_fighters)
        if (f.code == code || std::find(f.outfits.begin(), f.outfits.end(), code) != f.outfits.end()) return f.id;
    return ~0u;                                           // one of TTT2's own
}

// (loader, slot, record, ..): called again and again until the body is there; it does nothing for the record it has.
PPC_FUNC(sub_82331B50)
{
    const uint32_t loader = ctx.r3.u32, slot = ctx.r4.u32, record = ctx.r5.u32, at = Record(base, record);
    if (g_fighters.empty() || record == 119) { __imp__sub_82331B50(ctx, base); return; }
    DumpOutfit(base, Outfit(ctx, base, slot & 1, slot >> 1), "load", slot, record, ctx.r6.u32);
    const Fighter* f = at ? ById(base, GRead32(base, at + kId)) : nullptr;
    PPCContext c = ctx;
    c.r3.u64 = record;
    sub_822762E0(c, base);
    const uint32_t id = c.r3.u32;
    static std::string worn[5];
    const std::string look = Look(ctx, base, slot, id);
    if (slot < 5) g_wearers[slot] = { look, f ? f->id : id, f ? f->row : id < 64 ? g_ownRows[id] : 0, 0 };
    if (slot < 5 && worn[slot] != look)                   // the same fighter in another costume, or it came late from the other PC
    {
        worn[slot] = look;
        const uint32_t entry = loader + 52 * slot;
        if (GRead32(base, entry + 52) == record) GWrite32(base, entry + 52, kNoRecord);
        if (GRead8(base, entry + 41) && GRead32(base, entry + 48) == record) GWrite8(base, entry + 41, 0);
    }
    if (!f && (look.empty() || id > 62)) { __imp__sub_82331B50(ctx, base); return; }
    static std::unordered_map<std::string, uint32_t> names;
    uint32_t body = f ? f->codeString : 0;
    if (!look.empty())
    {
        uint32_t& made = names[look];
        if (!made) made = String(base, look);
        body = made;
    }
    static const bool trace = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    const uint32_t entry = kCodes + 4 * (f ? 0 : id), name = GRead32(base, entry);
    GWrite32(base, entry, body);
    t_loading = f != nullptr;                             // (it goes by id 0 there)
    __imp__sub_82331B50(ctx, base);
    t_loading = false;
    GWrite32(base, entry, name);
    if (trace && ctx.r3.u32)
        std::fprintf(stderr, "[fighters] load %s: loader %08X slot %u record %u -> %u\n", f ? f->code.c_str() : reinterpret_cast<const char*>(base + name),
                     loader, slot, record, ctx.r3.u32);
    if (trace && ctx.r3.u32 && !look.empty()) std::fprintf(stderr, "[fighters] slot %u wears %s\n", slot, look.c_str());
}

// The body manager is told in words what to load, and finds {id, motion row, name, code} by the code. A fighter in another body
// keeps his own id and row.
static thread_local std::string t_words;
static thread_local Wearer t_wearer;                      // of the words being read

static std::string GuestString(uint8_t* base, uint32_t at)
{
    const uint32_t size = GRead32(base, at + 16), text = GRead32(base, at + 20) >= 16 ? GRead32(base, at) : at;
    return std::string(reinterpret_cast<const char*>(base + text), std::min(size, 255u));
}

PPC_FUNC(sub_82467F88)                                    // (manager, words)
{
    t_words = g_fighters.empty() ? std::string() : GuestString(base, ctx.r4.u32);
    if (std::getenv("TTT2_FIGHTERS_TRACE") && !g_fighters.empty()) std::fprintf(stderr, "[fighters] told: %s\n", t_words.c_str());
    __imp__sub_82467F88(ctx, base);
    t_words.clear();
    t_wearer.code.clear();
}

PPC_FUNC(sub_8247C638)                                    // (list, number) -> its entry; the files are named after the code there
{
    if (t_wearer.code.empty() || GRead32(base, ctx.r4.u32) != t_wearer.id) { __imp__sub_8247C638(ctx, base); return; }
    static const uint32_t words = xlive::GuestAlloc(80), entry = words + 16;
    if (!words) { __imp__sub_8247C638(ctx, base); return; }
    GWrite32(base, words, t_wearer.number);
    ctx.r4.u64 = words;
    const PPCContext caller = ctx;
    __imp__sub_8247C638(ctx, base);
    Call(sub_824724C8, caller, base, entry, ctx.r3.u32);  // (a copy: the list stays as it is; its strings are short, nothing to free)
    GWrite32(base, entry, t_wearer.id);
    GWrite32(base, entry + 4, t_wearer.row);
    ctx.r3.u64 = entry;
}

PPC_FUNC(sub_824754A8)                                    // (manager, entry, code): is there one
{
    const uint32_t entry = ctx.r4.u32;
    const std::string code = g_fighters.empty() ? std::string() : GuestString(base, ctx.r5.u32);
    __imp__sub_824754A8(ctx, base);
    if (code.empty() || !(ctx.r3.u32 & 0xFF)) return;
    unsigned player = 0;
    if (std::sscanf(t_words.c_str(), "%*s PLAYER%u", &player) == 1 && player - 1 < std::size(g_wearers) && g_wearers[player - 1].code == code)
    {
        t_wearer = g_wearers[player - 1];
        t_wearer.number = GRead32(base, entry);
        GWrite32(base, entry, t_wearer.id);
        GWrite32(base, entry + 4, t_wearer.row);
    }
    if (std::getenv("TTT2_FIGHTERS_TRACE"))
        std::fprintf(stderr, "[fighters] %s is %u, row %u\n", code.c_str(), GRead32(base, entry), GRead32(base, entry + 4));
}

PPC_FUNC(sub_82475680)                                    // (manager, entry, row): the same by the row
{
    const uint32_t entry = ctx.r4.u32, row = ctx.r5.u32;
    __imp__sub_82475680(ctx, base);
    if (!g_fighters.empty() && ctx.r3.u32 & 0xFF && std::getenv("TTT2_FIGHTERS_TRACE"))
        std::fprintf(stderr, "[fighters] row %u is %u, %s (from %08X)\n", row, GRead32(base, entry), GuestString(base, entry + 36).c_str(), uint32_t(ctx.lr));
}

// Customize (mode 21). Its character grid is the menu script's: it names a fighter by id and asks for the costume panel
// (sub_82570FF8), whose pictures' container comes from a table of 63 keys by id.
PPC_FUNC(sub_8227A078)
{
    if (const Fighter* f = ById(base, ctx.r3.u32)) ctx.r3.u64 = Key(f->code + "/art/costumes.nut");
    else __imp__sub_8227A078(ctx, base);
}



// The versions of a fighter have no cell. The importer's cursor script tells which fighter the cursor is set on
// (MNgetFighterFromModelNo(-100000 - id), a number no model has) and asks which one that cell means
// (-200000 - id): X on the grid goes to the next version that has a wardrobe, and back to the cell's own after the
// last. The script has the version's id from then on, so its panel, store and model are that fighter's.
extern "C" PPC_FUNC(__imp__sub_82570FF8);
extern "C" PPC_FUNC(__imp__sub_8256BB30);
PPC_EXTERN_FUNC(sub_8256DA68);                            // the menu pad's keys pressed this frame
namespace {
constexpr uint32_t kModeCustomize = 21, kKeyX = 0x4000;   // (the pad's own bit)
struct Chosen { uint32_t cell = ~0u; size_t at = 0; std::vector<uint32_t> ids; bool grid = false, panel = false; std::string hint; };
Chosen g_chosen;
std::mutex g_chosenLock;
}
bool CustomizeAsked(PPCContext& ctx, uint8_t* base)      // one of the cursor script's two questions: answered
{
    const int32_t asked = ctx.r3.s32;
    if (asked > -100000) return false;
    const bool told = asked > -199999;
    const int32_t id = (told ? -100000 : -200000) - asked;
    ctx.r3.s64 = told ? 0 : id;
    std::lock_guard l(g_chosenLock);
    Chosen& c = g_chosen;
    if (online2v2::CurrentMode() != kModeCustomize)     // the other menus' grids (rankings, replays) have the game's fighters only
    {
        c = {};
        if (!told && id > 62) ctx.r3.s64 = -1;
        return true;
    }
    if (!told)
    {
        if (uint32_t(id) == c.cell && c.at < c.ids.size()) ctx.r3.s64 = c.ids[c.at];
        return true;
    }
    c.panel = false;
    if (std::find(c.ids.begin(), c.ids.end(), uint32_t(id)) != c.ids.end()) return true;      // (set on the same cell again)
    c.cell = uint32_t(id);
    c.at = 0;
    c.ids.assign(1, c.cell);
    for (const uint32_t v : VersionsOf(c.cell))
        if (const Fighter* f = ById(base, v); f && f->wardrobe) c.ids.push_back(v);
    return true;
}
namespace added_fighters {
void CustomizeScreen(const std::string& name)
{
    std::lock_guard l(g_chosenLock);
    g_chosen.grid = name == "FrameCharacterSelect";
    if (!g_chosen.grid) g_chosen.panel = false;
}
bool CustomizePlain(uint8_t* base, uint32_t id)
{
    if (online2v2::CurrentMode() != kModeCustomize) return false;
    const Fighter* f = ById(base, id);
    return f && f->wardrobe;
}

const char* CustomizeGridFrame(PPCContext& ctx, uint8_t* base)
{
    std::lock_guard l(g_chosenLock);
    Chosen& c = g_chosen;
    if (online2v2::CurrentMode() != kModeCustomize || !c.grid || c.panel || c.ids.size() < 2) return nullptr;
    PPCContext call = ctx;
    call.r1.u32 = (ctx.r1.u32 - 256) & ~15u;
    sub_8256DA68(call, base);
    if (call.r3.u32 & kKeyX) c.at = (c.at + 1) % c.ids.size();
    const Fighter* f = ById(base, c.ids[c.at]);
    c.hint = !f || !f->version ? "VERSION: TEKKEN TAG 2" : "VERSION: TEKKEN " + std::to_string(f->version);
    if (c.ids.size() > 2) c.hint += " (" + std::to_string(c.at + 1) + "/" + std::to_string(c.ids.size()) + ")";
    return c.hint.c_str();
}
}
PPC_FUNC(sub_82570FF8)                                    // the script's MenuCharacterSelectCostumePanelSetupKick(id): the panel opens
{
    { std::lock_guard l(g_chosenLock); g_chosen.panel = true; }
    __imp__sub_82570FF8(ctx, base);
}
PPC_FUNC(sub_8256BB30)                                    // ..PanelReleaseKick(): back on the grid
{
    { std::lock_guard l(g_chosenLock); g_chosen.panel = false; }
    __imp__sub_8256BB30(ctx, base);
}

// The shop's item pictures: two files by the fighter's id (key tables of 63 in sub_82717200 and sub_82716D78, the id at +0
// of the object). An added fighter sells his donor's items, so he shows the donor's pictures.
ORIGINAL(sub_82717200); ORIGINAL(sub_82716D78);
PPC_FUNC(sub_82717200)                                    // (pictures, id): ask for the first file
{
    const uint32_t pictures = ctx.r3.u32, id = ctx.r4.u32;
    const Fighter* f = ById(base, id);
    if (f) ctx.r4.u64 = f->donorId;
    __imp__sub_82717200(ctx, base);
    if (f) GWrite32(base, pictures, id);
}
PPC_FUNC(sub_82716D78)                                    // (pictures): the first file is there: ask for the second
{
    const uint32_t pictures = ctx.r3.u32, id = GRead32(base, pictures);
    const Fighter* f = ById(base, id);
    if (f) GWrite32(base, pictures, f->donorId);
    __imp__sub_82716D78(ctx, base);
    if (f && GRead32(base, pictures) == f->donorId) GWrite32(base, pictures, id);
}

PPC_FUNC(sub_8270B2C0)                                    // the script's loadCharacter(model number, ..)
{
    if (CustomizeTrace()) std::fprintf(stderr, "[customize] loadCharacter %u %u\n", ctx.r3.u32, ctx.r4.u32);
    __imp__sub_8270B2C0(ctx, base);
}

PPC_FUNC(sub_827116F0)                                    // (masters, entry, model number): the fighter's entry by it
{
    const uint32_t list = GRead32(base, ctx.r3.u32 + 8), wanted = ctx.r5.u32;
    if (static bool once = false; CustomizeTrace() && !once && list)
    {
        once = true;
        uint32_t n = 0;
        for (uint32_t node = GRead32(base, list); node && node != list && n < 400; node = GRead32(base, node), ++n)
            std::fprintf(stderr, "[customize] master %u: %u %u %u '%s' '%s'\n", n, GRead32(base, node + 12), GRead32(base, node + 16),
                         GRead32(base, node + 20), GuestString(base, node + 24).c_str(), GuestString(base, node + 52).c_str());
    }
    __imp__sub_827116F0(ctx, base);
    if (CustomizeTrace()) std::fprintf(stderr, "[customize] master of model %u: %s\n", wanted, ctx.r3.u32 & 0xFF ? "found" : "none");
}

PPC_FUNC(sub_8245F628)
{
    __imp__sub_8245F628(ctx, base);
    if (!All(base).empty()) Register(ctx, base);
}

PPC_FUNC(sub_8247C480)
{
    const uint32_t list = ctx.r3.u32, id = ctx.r4.u32;
    const PPCContext caller = ctx;
    if (id < std::size(g_ownRows)) g_ownRows[id] = ctx.r5.u32;
    __imp__sub_8247C480(ctx, base);
    if (id != 62 || g_registered) return;
    g_registered = true;
    const auto add = [&](uint32_t number, uint32_t row, uint32_t string)
    {
        const uint32_t name = xlive::GuestAlloc(64), code = name + 32;
        if (!name) return;
        Call(sub_823011F8, caller, base, name, string);
        Call(sub_823011F8, caller, base, code, string);
        Call(__imp__sub_8247C480, caller, base, list, number, row, name, code);     // (it ends both strings)
    };
    for (const Fighter& f : All(base)) if (!f.absent) add(f.id, f.row, f.codeString);
    // a body is found by its code here: an outfit has a number nobody else uses, the same on every PC (32 a fighter)
    for (const Fighter& f : All(base))
        for (size_t i = 0; i < f.outfits.size() && i < 32; ++i) add(kFirstOutfit + 32 * (f.id - kFirstId) + uint32_t(i), f.row, String(base, f.outfits[i]));
}
