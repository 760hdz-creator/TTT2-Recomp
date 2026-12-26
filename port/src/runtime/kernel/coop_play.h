// PAIR PLAY with a friend over the internet, against the CPU (forge #15). Only the host's game plays: its offline
// PAIR PLAY takes the friend's controller as controller 2, and the friend sees and hears the host's game as video. So
// nothing has to stay in step between two games, and the game's own offline modes work as they are.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct IDXGIAdapter;
struct PPCContext;
namespace coop_stream { struct Sound; }

namespace coop {

struct Pad { uint16_t buttons = 0; uint8_t leftTrigger = 0, rightTrigger = 0; int16_t lx = 0, ly = 0, rx = 0, ry = 0; };
enum class State { Off, Inviting, Invited, Host, Guest };   // Invited: a friend asks, no answer yet

State Current();
uint64_t Friend();
std::string FriendName();

// The host asks a friend (a peer of net_transport.h). False: not now (online, or already in one).
bool Invite(uint64_t peer, const std::string& name);
void Answer(bool yes);                                    // the friend's answer to an invite
void Leave(const char* why);
void Named(const std::string& name);                      // who invites, once known
std::string EndText();                                    // why the last one ended, for the player

// The menus (coop_ui.cpp): the game's main thread, every frame; and the buttons the game may see there.
void Frame(PPCContext& ctx, uint8_t* base);
uint16_t GameButtonMask();

// xsocket.cpp, the transport's thread: true when the packet is one of ours.
bool Receive(uint64_t from, const uint8_t* data, size_t size);

// kernel_xam.cpp, the pad poll thread.
bool HostPad(Pad& pad);                                   // the friend's controller is controller 2 (neutral when it is late)
// The friend left the host's fight: controller 2 stays, with the host's own presses, until the menus. Without it the game
// pauses in a menu that only controller 2 can answer (measured: the host was stuck in it).
bool HostPlaysBoth();
void BackInMenus();
bool Playing();                                           // on a friend's game, or its last button still down: nothing for this one
bool GuestPad(const Pad& own);                            // true: this PC's controller plays on the host, not here

// ---- picture and sound (coop_media.cpp)
constexpr int Width = 1280, Height = 720;
enum class Media : uint8_t { Video = 20, NeedKey, Sound };
bool SendMedia(Media type, const void* a, size_t an, const void* b, size_t bn);   // to the friend; false: no session
void MediaStart();
// The port's own music (xmp_player.cpp), for the friend too.
void MusicPlays(const float* stereo, size_t frames, uint32_t rate, float volume);
void MusicEnds();
void VideoSeen(uint32_t frame);                           // the host: the newest frame the friend has heard of
uint32_t VideoNewest();                                   // the friend: that frame
void MediaReceive(Media type, const uint8_t* data, size_t size);
void PlaySound(const coop_stream::Sound& packet, const coop_stream::Sound& before);
uint32_t PadHeard();                                      // the host: the newest controller packet
int64_t PadSentAt(uint32_t seq);                          // the friend: when it was sent (us; 0 not known any more)
// The presenter's thread. CaptureDue: the friend is due a picture. CaptureOpen: the shared textures (keyed mutexes: 0 the
// presenter's, 1 the reader's). CaptureDrawn: a picture is in one of them (coop_capture.cpp reads it). Picture: the
// host's next, copied when it is another than `serial`.
bool CaptureDue();
bool CaptureOpen(IDXGIAdapter* adapter, void* const* shared, int count);
void CaptureDrawn(int slot);
// The reader's thread: a picture, BGRA rows, with the PadHeard and time (us) of the moment it was drawn.
void Captured(const uint8_t* rows, size_t pitch, uint32_t padSeq, int64_t atUs);
bool Picture(std::vector<uint32_t>& bgra, uint64_t& serial);
// kernel_audio.cpp: one sound frame of the game's (256 samples, 6 channels). False: it is not to be heard here.
bool GameSound(uint32_t client, const uint8_t* guest);

} // namespace coop
