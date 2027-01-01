// Drawn over fights: the combo counter (every mode but Practice, which has its own panels) and, online, a bar with the
// connection's numbers (fight_overlay.cpp). Both read the game only. Options -> GRAPHICS SETTINGS switches them.
#pragma once
#include "overlay_canvas.h"

namespace fight_overlay
{
constexpr int kPieces = 4;                      // the sides' combos 0 / 1, the connection 2, the select grid's resting cells 3
overlay::Place PlaceOf(int piece);
// As practice_training.h's: for the presenter's thread, `generation` changes with the content.
bool Shown(int piece, uint32_t& generation);
bool Paint(int piece, int outH, std::vector<uint32_t>& pixels, int& width, int& height);

// The connection, from the rollback session once an update (rollback_session.cpp). -1: not known.
struct Net { int ping = -1, delay = -1, rollback = 0, otherFps = -1; bool operator==(const Net&) const = default; };
void SetNet(const Net& n);
}
