// The mushroom in the picture (mushroom.cpp): the renderer's side.
#pragma once
#include <cstdint>
#include <d3d11.h>

namespace mushroom
{
bool On();
bool Match(const uint32_t* constants, float viewProj[16]);
void Draw(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, const D3D11_VIEWPORT& vp, const float viewProj[16],
          bool farFirst);        // the scene's depth: greater is nearer
}
