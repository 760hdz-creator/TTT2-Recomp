// Added fighters: roster places past the game's own 59. <game>\added-fighters.txt names them, one a line:
//     <code> <donor code> [<sex>]       # three letters each; sex 1 = female, 2 = male (none: the donor's)
// and their files are in the archives under names of their own code (<code>.xml .nud .nut .bon .mop .havok.xml .motion
// .moveset .mvl, costume parts as members of <code>/parts/<kind>). Without the file nothing changes.
//
// The game's select ids are 0..62 (59..62: dummy, empty cell, two mobs), 63 = random / none, so fighter k gets id
// 64 + k, records 140 + 2k and 141 + 2k (139 = none), a motion row no fighter has, and a cell after grid 1's 62.
// - Records {id, slot, picture place, motion row, sex, init, ..., in use}, 84 bytes: 139 rows at 0x82DC21B8, read only
//   through the getters below. The added ones live in our own memory. Their picture place is the donor's for now.
// - sub_82331B50 loads a record's files by the code at 0x82DD1CC8 (63 names, anything past them is refused): it is told
//   id 0 for the first question, and name 0 is ours meanwhile.
// - The file registry (*0x82EE0B5C: code, type -> key) is filled by six functions, sub_8245F628 last; the fighter list
//   ({id, motion row, name, code}) by 63 calls of sub_8247C480, id 62 last.
// - Grid 1 is data: {cells, count} at 0x8200C8C4, a cell = {id, ?, up, down, left, right, column, row}.
// - A side of the select screen (sub_8227DC40, side r4, id r7) keeps a 64-bit mask of the ids still free at +328. An
//   added id shifts out of it, so it never counts as free, and a pick of one changes nothing there. While one is
//   checked it goes under its donor's id with that bit lent, and the record looked up at the end is the added one's.
// Offline only: other games do not know the ids (Active() is for the callers that must ask).
#include "added_fighters.h"
#include "kernel_shared.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#define ORIGINAL(f) extern "C" PPC_FUNC(__imp__##f)
ORIGINAL(sub_822761A0); ORIGINAL(sub_822761D0); ORIGINAL(sub_82276200); ORIGINAL(sub_82276218); ORIGINAL(sub_82276270);
ORIGINAL(sub_822762A8); ORIGINAL(sub_822762E0); ORIGINAL(sub_82276310); ORIGINAL(sub_82276348); ORIGINAL(sub_82276380);
ORIGINAL(sub_82276408); ORIGINAL(sub_82276440); ORIGINAL(sub_82276628); ORIGINAL(sub_82331B50);
ORIGINAL(sub_8227DC40); ORIGINAL(sub_8227DB70);
ORIGINAL(sub_82555070); ORIGINAL(sub_82555168); ORIGINAL(sub_82554F08); ORIGINAL(sub_82657DB0); ORIGINAL(sub_82659F48);
ORIGINAL(sub_8245F628); ORIGINAL(sub_8247C480);
PPC_EXTERN_FUNC(sub_82429C58);   // CodeString(this, char*)
PPC_EXTERN_FUNC(sub_82336FC0);   // its end
PPC_EXTERN_FUNC(sub_8247DDB0);   // registry: add(this, &code)
PPC_EXTERN_FUNC(sub_8247A628);   // registry: (this, &code, type, &key)
PPC_EXTERN_FUNC(sub_82472220);   // registry: (this, &code, type, &key, index)
PPC_EXTERN_FUNC(sub_823011F8);   // std::string(this, char*)

const char* GameFilesRoot();         // kernel_io.cpp
bool XSessionAnyActive();
namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }

namespace added_fighters {
namespace {

constexpr uint32_t kCodes = 0x82DD1CC8, kRecords = 0x82DC21B8, kRecordSize = 84, kRecordCount = 139;
constexpr uint32_t kMotionRows = 0x820A24B0, kGrid1 = 0x8200C8C4, kGridCells = 62, kRegistry = 0x82EE0B5C;
constexpr uint32_t kFirstId = 64, kFirstRecord = 140, kSlots = 2;
constexpr uint32_t kRows[] = { 58, 64, 61, 62, 65 };                     // motion rows no fighter has
constexpr struct { int column, row; } kPlaces[] = { { 19, 0 }, { 2, 0 }, { 20, 0 }, { 1, 0 }, { 21, 0 } };   // top row's ends
enum : uint32_t { kId = 0, kSlot = 4, kPicture = 8, kRow = 12, kSex = 16, kInit = 20, kInUse = 80 };

struct Fighter { std::string code, donor; uint32_t id, row, donorId, records, codeString; };
std::vector<Fighter> g_fighters;
thread_local const Fighter* t_pick = nullptr;     // the one whose pick is being checked
bool g_registered = false;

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

void Load(uint8_t* base)
{
    FILE* f = std::fopen((std::string(GameFilesRoot()) + "/added-fighters.txt").c_str(), "r");
    if (!f) return;
    char line[128];
    while (std::fgets(line, sizeof line, f) && g_fighters.size() < std::size(kRows))
    {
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
        Fighter n{ code, donor, kFirstId + k, kRows[k], uint32_t(from), xlive::GuestAlloc(kRecordSize * kSlots), String(base, code) };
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
        g_fighters.push_back(n);
    }
    std::fclose(f);
}

// The cells: the game's own copied, ours after them, every row and column a ring again (as the game's own are).
void BuildGrid(uint8_t* base)
{
    struct Cell { uint32_t w[8]; };
    std::vector<Cell> cells(kGridCells);
    const uint32_t from = GRead32(base, kGrid1);
    for (uint32_t i = 0; i < kGridCells; ++i)
        for (uint32_t j = 0; j < 8; ++j) cells[i].w[j] = GRead32(base, from + 32 * i + 4 * j);
    const uint32_t to = xlive::GuestAlloc(32 * uint32_t(kGridCells + g_fighters.size()));
    if (!to) return;
    for (const Fighter& f : g_fighters)
    {
        Cell c = cells[0];
        const auto place = kPlaces[&f - g_fighters.data()];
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
    std::fprintf(stderr, "[fighters] select grid: %zu cells, %d links of the game's own cells changed\n", linked.size(), changed);
}

const std::vector<Fighter>& All(uint8_t* base)
{
    static std::once_flag once;
    std::call_once(once, [base] {
        Load(base);
        if (g_fighters.empty()) return;
        for (const Fighter& f : g_fighters)
        {
            const char* names[] = { ".motion", ".moveset", ".mvl" };
            for (uint32_t i = 0; i < 3; ++i) GWrite32(base, kMotionRows + 12 * f.row + 4 * i, Key(f.code + names[i]));
            std::fprintf(stderr, "[fighters] %s: id %u, motion row %u, donor %s\n", f.code.c_str(), f.id, f.row, f.donor.c_str());
        }
        BuildGrid(base);
    });
    return g_fighters;
}

const Fighter* ById(uint8_t* base, uint32_t id)
{
    const auto& all = All(base);
    return id - kFirstId < all.size() ? &all[id - kFirstId] : nullptr;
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
    for (const Fighter& f : All(base))
    {
        Call(sub_82429C58, ctx, base, code, f.codeString);
        Call(sub_8247DDB0, ctx, base, registry, code);
        const std::string parts = f.code + "/parts/";
        const std::pair<uint32_t, std::string> files[] = {
            { 0, f.code + ".nud" }, { 1, f.code + ".nut" }, { 2, f.code + ".bon" }, { 3, f.code + ".mop" },
            { 4, f.code + ".havok.xml" }, { 6, f.code + ".xml" }, { 7, parts + "model" }, { 8, parts + "texture" },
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

} // namespace

bool Active() { return !g_fighters.empty(); }

bool Has(uint8_t* base, uint32_t id) { return ById(base, id) || (t_pick && id == t_pick->donorId); }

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
RECORD_FIELD(sub_82276380, kPicture)
RECORD_FIELD(sub_82276408, kInUse)

PPC_FUNC(sub_82276270)                                    // the record's own function: every fighter's says 1
{
    if (Record(base, ctx.r3.u32)) ctx.r3.u64 = 1;
    else __imp__sub_82276270(ctx, base);
}

namespace { thread_local bool t_loading = false; }

PPC_FUNC(sub_822762E0)
{
    const uint32_t at = Record(base, ctx.r3.u32);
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
    if (const Fighter* f = ById(base, ctx.r3.u32)) ctx.r3.u64 = FirstRecord(*f) + (ctx.r4.u32 < kSlots ? ctx.r4.u32 : 0);
    else __imp__sub_82276218(ctx, base);
}

PPC_FUNC(sub_82276348)                                    // the picture place by id
{
    if (const Fighter* f = ById(base, ctx.r3.u32)) ctx.r3.u64 = GRead32(base, f->records + kPicture);
    else __imp__sub_82276348(ctx, base);
}

PPC_FUNC(sub_82276440)                                    // the record by motion row
{
    for (const Fighter& f : All(base))
        if (f.row == ctx.r3.u32) { ctx.r3.u64 = FirstRecord(f); return; }
    __imp__sub_82276440(ctx, base);
}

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

// ---- the select screen -------------------------------------------------------------------------
PPC_FUNC(sub_8227DC40)
{
    const uint32_t side = ctx.r4.u32;
    const Fighter* f = ById(base, ctx.r7.u32);
    for (uint32_t i = 0; f && i < GRead32(base, side + 340) && i < 8; ++i)          // the side has it already: refused
        if (GRead32(base, side + 348 + 4 * i) - FirstRecord(*f) < kSlots) f = nullptr;
    if (!f || t_pick || XSessionAnyActive()) { __imp__sub_8227DC40(ctx, base); return; }
    const uint32_t word = side + 328 + (f->donorId < 32 ? 4 : 0), bit = 1u << (f->donorId & 31);
    const uint32_t own = GRead32(base, word) & bit;
    GWrite32(base, word, GRead32(base, word) | bit);
    ctx.r7.u64 = f->donorId;
    t_pick = f;
    __imp__sub_8227DC40(ctx, base);
    t_pick = nullptr;
    GWrite32(base, word, (GRead32(base, word) & ~bit) | own);
    if (GRead32(base, side + 64) == f->donorId) GWrite32(base, side + 64, f->id);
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
            GWrite8(base, byte, uint8_t(GRead32(base, record + kId)));
    }
}

// After a fight each member's results go to the profile's row of its id, 76 bytes each from +9216. There are 63 rows and
// other saved fields after them, so an added fighter's go to row 62 (a mob nobody plays), which is then put back.
template <PPCFunc* original> static void WriteResults(PPCContext& ctx, uint8_t* base)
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
    for (uint32_t m = 0; m < 2; ++m) if (ids[m] >= 63) GWrite8(base, profile + 640 + 4288 * m, ids[m]);
}
PPC_FUNC(sub_82657DB0) { WriteResults<__imp__sub_82657DB0>(ctx, base); }
PPC_FUNC(sub_82659F48) { WriteResults<__imp__sub_82659F48>(ctx, base); }

PPC_FUNC(sub_8227DB70)                                    // the costume list's pictures: a table by id
{
    if (const Fighter* f = ById(base, ctx.r4.u32)) ctx.r4.u64 = f->donorId;
    __imp__sub_8227DB70(ctx, base);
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

// ---- its files ---------------------------------------------------------------------------------
PPC_FUNC(sub_82331B50)
{
    const uint32_t record = ctx.r5.u32, at = Record(base, record);
    const Fighter* f = at ? ById(base, GRead32(base, at + kId)) : nullptr;
    if (!f) { __imp__sub_82331B50(ctx, base); return; }
    static const bool trace = std::getenv("TTT2_FIGHTERS_TRACE") != nullptr;
    const uint32_t loader = ctx.r3.u32, slot = ctx.r4.u32, name = GRead32(base, kCodes);
    GWrite32(base, kCodes, f->codeString);
    t_loading = true;
    __imp__sub_82331B50(ctx, base);
    t_loading = false;
    GWrite32(base, kCodes, name);
    if (trace) std::fprintf(stderr, "[fighters] load %s: loader %08X slot %u record %u -> %u\n", f->code.c_str(), loader, slot, record, ctx.r3.u32);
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
    __imp__sub_8247C480(ctx, base);
    if (id != 62 || g_registered) return;
    g_registered = true;
    for (const Fighter& f : All(base))
    {
        const uint32_t name = xlive::GuestAlloc(64), code = name + 32;
        if (!name) return;
        Call(sub_823011F8, caller, base, name, f.codeString);
        Call(sub_823011F8, caller, base, code, f.codeString);
        Call(__imp__sub_8247C480, caller, base, list, f.id, f.row, name, code);     // (it ends both strings)
    }
}
