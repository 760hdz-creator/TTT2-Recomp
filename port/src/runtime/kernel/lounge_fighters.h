// The fighters a lounge avatar can be. Their models are never shipped: each is built on the player's own PC from
// the installed game (port/tools/lounge_re/avatars.py) into Folder(), one <code>.glb per fighter, and loaded from
// there at run time. A fighter with no file cannot be chosen; the avatar is then the box figure.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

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
inline uint32_t CodeOf(int entry) { return entry >= 1 && entry < Entries ? Pack(kFighters[entry - 1].code) : 0; }
inline int EntryOf(uint32_t packed) {
    for (int i = 0; i < Count; ++i) if (Pack(kFighters[i].code) == packed) return i + 1;
    return 0;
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
    char code[4];
    Unpack(packed, code);
    return Folder() + "/" + code + ".glb";
}
// Bit n: entry n can be chosen (its model file is there). Bit 0 is always set.
inline uint64_t Installed() {
    uint64_t have = 1;
    for (int entry = 1; entry < Entries; ++entry)
        if (std::FILE* f = std::fopen(Path(CodeOf(entry)).c_str(), "rb")) { std::fclose(f); have |= uint64_t(1) << entry; }
    return have;
}
} // namespace lounge_fighters
