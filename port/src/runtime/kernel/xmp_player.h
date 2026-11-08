// The TEKKEN TUNES player (docs/tekken_tunes_plan.md section 3, "Playback"): one music file decoded on
// its own thread into its own XAudio2 engine and source voice, apart from audio_output.cpp (whose
// render clients pace the guest). Float32 stereo at the file's native rate; XAudio2 resamples and
// mixes to the device. TTT2_AUDIO_SILENT=1 (or no audio device) keeps the timing without a voice.
#pragma once
#include <cstdint>
#include <string>

namespace xmp_player {

// Opens `path` (.mp3 .ogg .flac .wav) and starts playing it from the beginning, replacing what was
// playing. An empty path plays 30 s of silence (the TTT2_TUNES_STUB songs). False when the file does
// not open or decode; then nothing plays.
bool Play(const std::wstring& path);

// True when `path` opens and its first frames decode (an empty path, the stub silence, is true).
bool CanDecode(const std::wstring& path);

// Stops playback. Idempotent.
void Stop();

// 1 from Play until the last decoded buffer has played, or until Stop; otherwise 0.
uint32_t Status();

// The voice volume, already scaled ([Tunes] Gain applied). Kept for the next file too.
void SetVolume(float volume);

} // namespace xmp_player
