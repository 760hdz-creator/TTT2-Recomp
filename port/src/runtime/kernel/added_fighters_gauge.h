#pragma once
// The gauge of an added fighter, drawn over the picture (added_fighters_gauge.cpp).
#include <d3d11.h>

namespace fighter_gauge {
// The renderer's thread, once a picture shown. True: it changed the pipeline.
bool Draw(ID3D11Device* device, ID3D11DeviceContext* ctx, ID3D11RenderTargetView* rtv, const D3D11_VIEWPORT& vp);
}
