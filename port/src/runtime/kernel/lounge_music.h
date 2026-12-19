// The lounge's own music: a file of the player's, looped while the lounge's page is up in place of the game's menu
// music. Nothing is shipped: with no file the game's music plays as before.
//   %LOCALAPPDATA%\TTT2Recomp\lounge_music.mp3, else lounge_music.mp3 beside the exe (.wav / .wma / .m4a too)
#pragma once
#include <cstdint>

namespace lounge_music {

// A file was found (looked for once).
bool Wanted();
// The lounge's page opened / closed: loops the file / stops it. Any thread; the playing is on a thread of its own.
void Start();
void Stop();
bool Playing();
// How loud, 0..100 (display_settings' LoungeMusicVolume is where it starts): heard at once.
void SetVolume(int percent);

// The game's "play track" (sub_8264B048: holder, track, two flags), as last called from a menu. While the lounge's
// music plays the call is held back (returns true: do not play); Held gives the last one, to play on the way out.
bool HoldTrack(uint32_t holder, uint32_t track, uint32_t a, uint32_t b, bool fromStage);
bool Held(uint32_t& holder, uint32_t& track, uint32_t& a, uint32_t& b);

} // namespace lounge_music
