// The fight's camera for things of our own in its scene (scene_view.cpp): the mushroom and Practice's hitboxes.
#pragma once
#include <cstdint>

namespace scene_view
{
// The game's thread. Frames are numbered by the swap that ends them: the one the game is making now.
uint32_t GameFrame();
void Note(uint8_t* base, uint32_t camera);      // the frame's camera has its matrices (photo_camera.cpp)

// The renderer's thread.
uint32_t DrawnFrame();                          // the frame being drawn
// c0-c3 of a draw into the scene: the view of a camera we know? Then `viewProj` is view * projection.
bool Match(const uint32_t* constants, float viewProj[16]);
}
