// Practice's training panels (practice_training.cpp): frame data for both players, offline Practice only.
#pragma once
#include "kernel_shared.h"
#include <cstdint>
#include <vector>

namespace practice_training
{
// The panels to show now, for the presenter's thread; false: none. `generation` changes with their content.
bool Shown(uint32_t& generation);
// One side's panel as premultiplied BGRA for a picture `outH` pixels high (made with GDI).
bool Paint(int side, int outH, std::vector<uint32_t>& pixels, int& width, int& height);
// The pause menu's FRAME DATA row (menu_doc.cpp AddFrameDataRow): once a frame, on the game's main thread.
void MenuFrame(PPCContext& ctx, uint8_t* base);
}
