// Practice: what a move can hit and what it hits with (hitboxes.cpp).
#pragma once
#include <cstdint>
#include <d3d11.h>

void HitboxTick(uint8_t* base, bool show);      // every battle tick, held ones too, on the game's main thread

namespace hitboxes
{
// The renderer's thread.
bool On();
void Draw(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, const D3D11_VIEWPORT& vp, const float viewProj[16], uint32_t frame);
}
