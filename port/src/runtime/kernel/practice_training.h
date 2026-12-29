// Practice's training pictures (practice_training.cpp): both players' frame data and inputs, offline Practice only.
#pragma once
#include "kernel_shared.h"
#include <cstdint>
#include <vector>

namespace practice_training
{
// What is drawn, each a texture of its own: a side's frame data panel; its input being held now, whose frame count changes
// every tick; and the inputs before that.
constexpr int kPieces = 6;                      // panel 0 / 1, input now 2 / 3, inputs before 4 / 5
struct Place { float x, y; bool right; };       // of 1280 x 720; x from the right edge when `right`
Place PlaceOf(int piece);
// Whether to show a piece now, for the presenter's thread. `generation` changes with its content.
bool Shown(int piece, uint32_t& generation);
// It as premultiplied BGRA for a picture `outH` pixels high (made with GDI).
bool Paint(int piece, int outH, std::vector<uint32_t>& pixels, int& width, int& height);

// The port's rows in the pause menu, ADVANCED SETTINGS -> HUD Information (menu_doc.cpp AddPracticeRows).
struct MenuRow { const char *number, *title, *help; bool on; bool (*get)(); void (*set)(bool); };
extern const MenuRow kMenuRows[2];
// Their settings: once a frame, on the game's main thread.
void MenuFrame(PPCContext& ctx, uint8_t* base);
}
