// Practice's training pictures (practice_training.cpp): both players' frame data and inputs, offline Practice only.
#pragma once
#include "kernel_shared.h"
#include <cstdint>
#include <initializer_list>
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

// The port's rows in the pause menu: page 01-09 is ADVANCED SETTINGS, 01-09-04 its HUD Information (menu_doc.cpp AddPracticeRows).
struct MenuRow
{
    const char *page, *number, *title, *help;
    std::initializer_list<const char*> values;  // none: ON, OFF
    int first;                                  // the value it has at first
    int (*get)();
    void (*set)(int);
};
extern const MenuRow kMenuRows[4];
// Their settings: once a frame, on the game's main thread.
void MenuFrame(PPCContext& ctx, uint8_t* base);
}
