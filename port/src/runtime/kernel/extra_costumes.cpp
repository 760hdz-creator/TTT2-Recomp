// The Wii U version's Nintendo suits as one more ready-made costume per fighter (forge issue #20).
// The game has the slot: six fighters have a guest artist's costume beside A and B (or A alone). <game>\wiiu-costumes.txt
// names the fighters that get one; the importer writes it and puts the costume's files into the player's own game:
//     <select id> <item>      # the suit's index in the fighter's item table, a full-body item
//
// - sub_82413AC0(manager, fighter, list) lists a fighter's ready-made costumes from the table at 0x8205DBD0
//   ({entries, count} per fighter, entry {type, unlock id}): type 0 = A, 1 = B, 2 = guest artist. The suit goes last,
//   so A and B keep their places. The chooser's pictures follow this order.
// - sub_8272E6B8 loads the Customize chooser's pictures in the fixed order A, guest artist, B.
// - sub_8271AE48(out, fighter, kind, record) dresses a fighter from a preset row at 0x82E17FD0 ({id, fighter, kind,
//   name}) and its text: field 9 = what to wear, "<position>_<item>_<colour>" (position 7 = full body), field 10 = the
//   positions to clear. Kind 1 = the guest artist's costume. A fighter without such a row borrows row 9 (Jin's B, kind 0)
//   for the length of the call.
// Online the outfit travels as its list of items, not as "costume C", so the other game only looks the item up. The
// lookup (sub_82726D88) searches the fighter's item table and says when there is none; the item is then left out and the
// fighter stands in A. A player without the suits, on any version, sees that. Checked for all 53 fighters.
// Without the file nothing changes.
#include "kernel_shared.h"
#include "added_fighters.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>

extern "C" PPC_FUNC(__imp__sub_82413AC0);
extern "C" PPC_FUNC(__imp__sub_8271AE48);
extern "C" PPC_FUNC(__imp__sub_8272E6B8);

const char* GameFilesRoot();            // kernel_io.cpp
bool XSessionAnyActive();               // xsession.cpp
namespace xlive { uint32_t GuestAlloc(uint32_t bytes); }

namespace {
constexpr uint32_t kCostumeTable = 0x8205DBD0, kFighters = 59;
constexpr uint32_t kGuestArtistType = 2, kUnlockBase = 66;    // the game's own guest-artist ids are 66 + select id
constexpr uint32_t kDonorRow = 0x82E17FD0 + 16 * 9;           // {9, 9 (Jin), 0, name}
constexpr uint32_t kDonorText = 0x820F2180;
constexpr char kDonor[] =
    ",9,8,,,,,-3,0,12_119_-1|13_112_-1,14,8_0_0_1349_1|9_0_0_321_0|9_1_0_1921_0,2_236,";

struct Extra { uint32_t item, list, count; };       // list = our copy of the fighter's entries, the suit last

std::map<uint32_t, Extra>& Extras(uint8_t* base)
{
    static std::map<uint32_t, Extra> extras = [base] {
        std::map<uint32_t, Extra> m;
        FILE* f = std::fopen((std::string(GameFilesRoot()) + "/wiiu-costumes.txt").c_str(), "r");
        if (!f) return m;
        const bool known = !std::memcmp(base + kDonorText, kDonor, sizeof kDonor) && GRead32(base, kDonorRow + 4) == 9
            && GRead32(base, kDonorRow + 8) == 0;
        char line[128];
        while (known && std::fgets(line, sizeof line, f))
        {
            unsigned fighter = 0, item = 0;
            if (std::sscanf(line, "%u %u", &fighter, &item) != 2 || fighter >= kFighters || item > 9999) continue;
            const uint32_t row = kCostumeTable + 8 * fighter, from = GRead32(base, row), count = GRead32(base, row + 4);
            // A, or A and B: the screens have room for three.
            if (count < 1 || count > 2 || GRead32(base, from) != 0 || m.count(fighter)) continue;
            if (count == 2 && GRead32(base, from + 8) != 1) continue;
            const uint32_t list = xlive::GuestAlloc(24);
            if (!list) continue;
            std::memcpy(base + list, base + from, 8 * count);
            GWrite32(base, list + 8 * count, kGuestArtistType);
            GWrite16(base, list + 8 * count + 4, uint16_t(kUnlockBase + fighter));
            m[fighter] = { item, list, count };
        }
        std::fclose(f);
        std::fprintf(stderr, "[costumes] %zu extra costume(s)%s\n", m.size(), known ? "" : ": unknown game version");
        return m;
    }();
    return extras;
}

} // namespace

PPC_FUNC(sub_82413AC0)
{
    // An added fighter the shop dresses has no row in the table (59 fighters). His Customize panel gets costume A, as
    // every fighter's has: the first fighter's first entry for the length of the call. The panel's picture of it is the
    // first one of the fighter's own costume pictures.
    if (added_fighters::CustomizePlain(base, ctx.r4.u32) && GRead32(base, kCostumeTable + 4) && GRead32(base, GRead32(base, kCostumeTable)) == 0)
    {
        const uint32_t from = GRead32(base, kCostumeTable), count = GRead32(base, kCostumeTable + 4);
        GWrite32(base, kCostumeTable + 4, 1);
        ctx.r4.u64 = 0;
        __imp__sub_82413AC0(ctx, base);
        GWrite32(base, kCostumeTable, from);
        GWrite32(base, kCostumeTable + 4, count);
        return;
    }
    const auto& extras = Extras(base);
    const auto it = extras.find(ctx.r4.u32);
    if (it != extras.end())
    {
        const Extra& e = it->second;
        const uint32_t row = kCostumeTable + 8 * it->first;
        GWrite32(base, row, e.list);
        GWrite32(base, row + 4, e.count + 1);
    }
    __imp__sub_82413AC0(ctx, base);
}

// r4 = A's picture id (0x5620<fighter>60), then guest artist and B: ids r5, r6, present r8, r9.
PPC_FUNC(sub_8272E6B8)
{
    const auto& extras = Extras(base);
    if (ctx.r4.u32 >> 16 == 0x5620 && ctx.r8.u32 && ctx.r9.u32 && extras.count((ctx.r4.u32 >> 8) & 0xFF))
    {
        std::swap(ctx.r5.u64, ctx.r6.u64);
        std::swap(ctx.r8.u64, ctx.r9.u64);
    }
    __imp__sub_8272E6B8(ctx, base);
}

PPC_FUNC(sub_8271AE48)
{
    const auto& extras = Extras(base);
    const auto it = extras.find(ctx.r4.u32);
    if (ctx.r5.u32 == 1 && XSessionAnyActive())
        std::fprintf(stderr, "[costumes] online: fighter %u, extra costume %s\n", ctx.r4.u32, it == extras.end() ? "not here: A" : "worn");
    if (it == extras.end() || ctx.r5.u32 != 1) { __imp__sub_8271AE48(ctx, base); return; }
    char text[sizeof kDonor] = {};
    std::snprintf(text, sizeof text, ",%u,6,,,,,-3,0,7_%u_-1,0|1|2|3|4|5|6|8|9|10|11|12|13|14,,,", it->first,
        it->second.item);
    std::memcpy(base + kDonorText, text, sizeof text);
    GWrite32(base, kDonorRow + 4, it->first);
    GWrite32(base, kDonorRow + 8, 1);
    __imp__sub_8271AE48(ctx, base);
    std::memcpy(base + kDonorText, kDonor, sizeof kDonor);
    GWrite32(base, kDonorRow + 4, 9);
    GWrite32(base, kDonorRow + 8, 0);
}
