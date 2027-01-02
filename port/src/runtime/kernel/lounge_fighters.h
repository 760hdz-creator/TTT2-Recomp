// The fighters a lounge avatar can be. Their models are never shipped: each is built on the player's own PC from
// the installed game (lounge_avatar_build.h) into Folder(), one <code>.glb per fighter, and loaded from
// there at run time. A fighter with no file cannot be chosen; the avatar is then the box figure.
//
// A fighter can wear an outfit other than its first costume: outfit n (1..MaxOutfits) of the list the builder reads
// from the fighter's item table, in the file <code>_o<n>.glb, built when it is first asked for. The names of the
// outfits are in Folder()/outfits.txt. An outfit that is not there (yet) shows as the fighter's first costume.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace lounge_fighters {
struct Fighter { const char* code; const char* name; };   // code: the game's own three-letter name of the fighter's files
inline constexpr Fighter kFighters[] = {
    {"aki", "ARMOR KING"}, {"alx", "ALEX"}, {"ang", "ANGEL"}, {"ann", "ANNA"}, {"asa", "ALISA"}, {"ask", "ASUKA"},
    {"bae", "BAEK"}, {"bcv", "DR. B"}, {"bob", "BOB"}, {"bru", "BRUCE"}, {"bry", "BRYAN"}, {"cbt", "COMBOT"},
    {"chr", "CHRISTIE"}, {"dra", "DRAGUNOV"}, {"dvj", "DEVIL JIN"}, {"edd", "EDDY"}, {"fen", "FENG"}, {"flw", "FOREST LAW"},
    {"gan", "GANRYU"}, {"gre", "ANCIENT OGRE"}, {"hei", "HEIHACHI"}, {"hwo", "HWOARANG"}, {"ji8", "JINPACHI"}, {"jin", "JIN"},
    {"jul", "JAYCEE"}, {"jun", "JUN"}, {"kaz", "KAZUYA"}, {"kin", "KING"}, {"knm", "KUNIMITSU"}, {"kum", "KUMA"},
    {"lar", "LARS"}, {"law", "LAW"}, {"lee", "LEE"}, {"lei", "LEI"}, {"leo", "LEO"}, {"lil", "LILI"},
    {"mar", "MARDUK"}, {"mic", "MICHELLE"}, {"mig", "MIGUEL"}, {"mok", "MOKUJIN"}, {"nin", "NINA"},
    {"pan", "PANDA"}, {"pau", "PAUL"}, {"pja", "P. JACK"}, {"rav", "RAVEN"}, {"rog", "ROGER JR."}, {"seb", "SEBASTIAN"},
    {"sli", "SLIM BOB"}, {"ste", "STEVE"}, {"vio", "VIOLET"}, {"wan", "WANG"}, {"xia", "XIAOYU"}, {"yos", "YOSHIMITSU"},
    {"zaf", "ZAFINA"}};
constexpr int Count = int(sizeof(kFighters) / sizeof(kFighters[0]));
// Who walks, runs and stands as the women do (lounge_anim.h State::female).
inline constexpr const char* kFemale[] = {"ang", "ann", "asa", "ask", "chr", "jul", "jun", "knm", "leo", "lil", "mic", "nin", "xia", "zaf"};
// `model`: a fighter's code, with or without what follows it in a model's name ("nin", "nin_o2", "nin_s").
inline bool Female(const char* model) {
    if (!model || !model[0] || !model[1] || !model[2] || (model[3] && model[3] != '_')) return false;
    for (const char* code : kFemale) if (model[0] == code[0] && model[1] == code[1] && model[2] == code[2]) return true;
    return false;
}
// The menu: entry 0 is the box figure, entry n the fighter n - 1; four columns, read across.
constexpr int Entries = Count + 1, Columns = 4, Rows = (Entries + Columns - 1) / Columns;

// A code as one number (its three letters, the first lowest): 0 is "no fighter".
inline uint32_t Pack(const char* code) {
    if (!code || !code[0] || !code[1] || !code[2] || code[3]) return 0;
    return uint32_t(uint8_t(code[0])) | uint32_t(uint8_t(code[1])) << 8 | uint32_t(uint8_t(code[2])) << 16;
}
inline void Unpack(uint32_t packed, char out[4]) {
    out[0] = char(packed & 0xFF); out[1] = char((packed >> 8) & 0xFF); out[2] = char((packed >> 16) & 0xFF); out[3] = 0;
}
// The outfit is the number's top byte, 0 for the first costume: a fighter without one is the same number as before.
constexpr int MaxOutfits = 15;
inline uint32_t FighterOf(uint32_t packed) { return packed & 0xFFFFFF; }
inline int OutfitOf(uint32_t packed) { return int(packed >> 24); }
inline uint32_t WithOutfit(uint32_t packed, int outfit) {
    return FighterOf(packed) && outfit >= 1 && outfit <= MaxOutfits ? FighterOf(packed) | uint32_t(outfit) << 24 : FighterOf(packed);
}
inline uint32_t CodeOf(int entry) { return entry >= 1 && entry < Entries ? Pack(kFighters[entry - 1].code) : 0; }
// The entry of a known fighter in any outfit 0..MaxOutfits; 0 for anything else.
inline int EntryOf(uint32_t packed) {
    if (OutfitOf(packed) > MaxOutfits) return 0;
    for (int i = 0; i < Count; ++i) if (Pack(kFighters[i].code) == FighterOf(packed)) return i + 1;
    return 0;
}
// What a model is called, in its file's name and in the renderer: "kaz", or "kaz_o2" in outfit 2.
inline void ModelOf(uint32_t packed, char out[8]) {
    char code[4];
    Unpack(packed, code);
    if (OutfitOf(packed)) std::snprintf(out, 8, "%s_o%d", code, OutfitOf(packed) & 0xFF);
    else std::snprintf(out, 8, "%s", code);
}
inline const char* NameOf(int entry) { return entry >= 1 && entry < Entries ? kFighters[entry - 1].name : "DEFAULT FIGURE"; }
// One step in the menu; the edges wrap, and a step never lands past the last entry.
inline int Select(int entry, int dx, int dy) {
    int column = entry % Columns, row = entry / Columns;
    column = (column + dx + Columns) % Columns;
    row = (row + dy + Rows) % Rows;
    int next = row * Columns + column;
    while (next >= Entries) {                       // the last row can be short
        if (dy > 0) next = column;                  // down: on to the top
        else if (dy < 0) next -= Columns;           // up: the row above
        else next = dx > 0 ? row * Columns : Entries - 1;   // sideways: round to the row's first, or back to its last
    }
    return next;
}
inline std::string Folder() {
    if (const char* e = std::getenv("TTT2_LOUNGE_AVATARS"); e && *e) return e;
    const char* local = std::getenv("LOCALAPPDATA");
    return std::string(local && *local ? local : ".") + "/TTT2Recomp/lounge_avatars";
}
inline std::string Path(uint32_t packed) {
    char model[8];
    ModelOf(packed, model);
    return Folder() + "/" + model + ".glb";
}
// The names of every fighter's outfits, written once by the builder when it has read the game's files: a first line
// "outfits <version>", then a line "<code> <n> <NAME>" for each. `of[entry]` holds the names of outfits 1, 2, ...
constexpr int OutfitsVersion = 1;
inline std::string OutfitsPath() { return Folder() + "/outfits.txt"; }
struct OutfitNames {
    bool loaded = false;                            // the file was there
    std::vector<std::string> of[Entries];
    int Count(int entry) const { return entry >= 1 && entry < Entries ? int(of[entry].size()) : 0; }
    const char* Name(int entry, int outfit) const { return outfit >= 1 && outfit <= Count(entry) ? of[entry][size_t(outfit) - 1].c_str() : "DEFAULT"; }
};
inline bool ReadOutfits(OutfitNames& out) {
    out = OutfitNames{};
    std::FILE* f = std::fopen(OutfitsPath().c_str(), "rb");
    if (!f) return false;
    char line[96];
    int version = 0;
    if (std::fgets(line, sizeof(line), f) && std::sscanf(line, "outfits %d", &version) == 1 && version == OutfitsVersion) {
        out.loaded = true;
        while (std::fgets(line, sizeof(line), f)) {
            char code[8] = "", name[32] = "";
            int n = 0;
            if (std::sscanf(line, "%3s %d %31[^\r\n]", code, &n, name) != 3) continue;
            const int entry = EntryOf(Pack(code));
            if (entry && n == out.Count(entry) + 1 && n <= MaxOutfits) out.of[entry].push_back(name);     // in order, without a gap
        }
    }
    std::fclose(f);
    return out.loaded;
}
// Bit n: entry n can be chosen (its model file is there). Bit 0 is always set.
inline uint64_t Installed() {
    uint64_t have = 1;
    for (int entry = 1; entry < Entries; ++entry)
        if (std::FILE* f = std::fopen(Path(CodeOf(entry)).c_str(), "rb")) { std::fclose(f); have |= uint64_t(1) << entry; }
    return have;
}
} // namespace lounge_fighters
