// The Fighting Lounge's native courtyard inside the game's presenter: loads the level on a worker thread, owns the
// renderer and the HUD texture, and turns the published lounge view into a frame. Presenter thread only, except
// where noted. The legacy painter stays the fallback: every failure here returns false and says why once.
#pragma once
#ifdef _WIN32
#include <d3d11.h>

namespace lounge_native {
// Draws the lounge into target's viewport. False: not wanted, not loaded yet, not visible or failed; the caller
// then runs the legacy presentation.
bool Draw(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& viewport);
// TTT2_LOUNGE_SHOT for a picture without the lounge (Practice's panels, gpu_hw_d3d11.h).
void ShotOf(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& vp);
// Any thread: the device is gone or the backend failed. GPU objects are dropped on the next Draw.
void DeviceLost();
} // namespace lounge_native
#else
namespace lounge_native {                                 // Linux: the lounge is its menu list
template <class... A> bool Draw(A&&...) { return false; }
template <class... A> void ShotOf(A&&...) {}
inline void DeviceLost() {}
} // namespace lounge_native
#endif
