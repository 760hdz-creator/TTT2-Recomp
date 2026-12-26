// The lounge's mobs: fighters that sit in the pool at the level's MOB_ markers. They belong to the picture only: built
// for each frame from the level and the clock, on the render thread, never sent anywhere and never part of the game's
// state. A mob is drawn only once its fighter model is loaded (the player's own install, lounge_fighters.h).
#pragma once
#ifdef _WIN32
#include "lounge_fighters.h"
#include "lounge_render_d3d11.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace lounge_mobs {
// Who sits at marker 0, 1, ...; then round again. Each in her swimsuit: the model <code>_swim.glb that
// lounge_avatar_build.h builds next to the avatars. `name` is what the renderer keeps it under,
// apart from the same fighter as a player's avatar.
struct Mob { const char* code; const char* name; };
inline constexpr Mob kMobs[] = {{"nin", "nin_s"}, {"ann", "ann_s"}, {"chr", "chr_s"}, {"knm", "knm_s"}};
constexpr int Codes = int(sizeof(kMobs) / sizeof(kMobs[0])), Most = 8;
inline const char* CodeOf(int mob) { return kMobs[mob % Codes].name; }
inline std::string PathOf(int mob) { return lounge_fighters::Folder() + "/" + kMobs[mob % Codes].code + "_swim.glb"; }
// a number for the name, apart from every fighter's packed code (three bytes, and an outfit of at most 15 in the top one);
// never sent: lounge_fighters::EntryOf does not know it
inline uint32_t KeyOf(int mob) { return lounge_fighters::Pack(kMobs[mob % Codes].code) | 0x53000000u; }
inline int Count(const lounge_level::LevelData& level) { return int((std::min)(level.mobs.size(), size_t(Most))); }
// Adds the level's mobs to the frame's avatars: those for which has(code) is true and for which there is room.
template <class Has> inline int Add(lounge_render::Frame& frame, const lounge_level::LevelData& level, double time, Has has) {
    int added = 0;
    for (int i = 0; i < Count(level); ++i) {
        const char* code = CodeOf(i);
        if (frame.avatarCount >= lounge_render::MaxAvatars) break;
        if (!has(code)) continue;
        lounge_render::Avatar& a = frame.avatars[frame.avatarCount++];
        a = lounge_render::Avatar{};
        a.position = level.mobs[size_t(i)].position; a.yaw = level.mobs[size_t(i)].yaw;
        a.seated = true;
        std::snprintf(a.fighter, sizeof(a.fighter), "%s", code);
        a.anim.sit = 1;
        a.anim.soak = i % 2 ? .45f : 1.0f;                     // every other one keeps the arms off the rim
        a.anim.time = float(std::fmod(time + i * 1.7, 3600.0));
        const double turn = std::fmod(time + i * 11.0, 44.0);  // a wave of three seconds now and then, each in turn
        a.anim.wave = turn < 3 ? float(std::sin(turn / 3 * 3.14159265)) : 0.0f;
        ++added;
    }
    return added;
}
} // namespace lounge_mobs
#endif
