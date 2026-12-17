// Fighting Lounge native renderer (Direct3D 11). It owns its colour and depth targets and every state it sets, and it
// leaves the device context exactly as it found it, so the game's presenter can call Render between its own passes.
// It knows nothing of the game's backend: the offscreen tool (port/tools/lounge_shot.cpp) drives the same class.
#pragma once
#ifdef _WIN32
#include "lounge_anim.h"
#include "lounge_assets.h"
#include <d3d11.h>
#include <memory>

namespace lounge_render {
constexpr int MaxAvatars = 64, ScreenLines = 4, LineLength = 64;
struct Avatar {
    lounge_level::Vec3 position;
    float yaw = 0, emote = 0;
    float color[3] = {.27f, .86f, .90f};
    bool seated = false;
    char name[32] = "";
    char fighter[8] = "";         // a fighter given to SetFighter: drawn in place of the box figure
    lounge_anim::State anim;      // what a fighter model is doing (lounge_anim::Advance each frame)
};
struct Stats {
    float cpuMs = 0, gpuMs = 0, frameMs = 0, frameMaxMs = 0;      // frameMs / frameMaxMs: pacing over the last 120 frames
    uint32_t draws = 0, triangles = 0, instances = 0, culled = 0, width = 0, height = 0, samples = 0;
    uint64_t textureBytes = 0, bufferBytes = 0;
};
struct Frame {
    lounge_level::Vec3 eye{0, 3, -20}, target{0, 2, 0};
    float fovDegrees = 55, dim = 0;                                // dim: 0..1, darkens the scene behind a full-screen panel
    double time = 0;
    float cabinetColor[lounge_level::Cabinets][3] = {};
    Avatar avatars[MaxAvatars];
    int avatarCount = 0;
    char screen[ScreenLines][LineLength] = {};                     // the featured screen's text: real runtime data only
    ID3D11ShaderResourceView* video = nullptr;                     // a watched match's picture (16:9), in place of that text
    bool videoFull = false;                                        // and over the whole view instead of on the screen
    ID3D11ShaderResourceView* hud = nullptr;                       // premultiplied overlay, stretched over the viewport
    float hudBars = 1;                                // 0..1: the dark bands behind the overlay's top and bottom text
    bool devOverlay = false;
    bool shadows = true;                              // the sun's shadow map
    bool reflections = true;                          // the wet floor mirrors the scene (a second, half-size scene pass)
    bool bloom = true;                                // glow around lanterns, neon and screens
    char devLine[2][96] = {};                                      // the caller's own metrics (update time, bandwidth)
};
// Decodes the scene's PNG / JPEG images to RGBA (Windows Imaging Component). Call on a thread with COM initialised.
struct Pixels { uint32_t width = 0, height = 0; std::vector<uint8_t> rgba; };
bool DecodeImages(const lounge_assets::Scene& scene, std::vector<Pixels>& out, std::string& error);

class Renderer {
public:
    Renderer();
    ~Renderer();
    // False with error set: the caller falls back to the legacy presentation.
    bool Init(ID3D11Device* device, ID3D11DeviceContext* context, std::string& error);
    bool SetScene(const lounge_assets::Scene& scene, const std::vector<Pixels>& images, std::string& error);
    bool Ready() const;
    // A fighter model (lounge_assets::LoadGlb with level = false: one skinned mesh, the joints of lounge_anim.h)
    // under a short code. Up to 24 are kept, the least recently drawn goes first. Call after SetScene, on the render thread.
    bool SetFighter(const char* code, const lounge_assets::Scene& scene, const std::vector<Pixels>& images, std::string& error);
    bool HasFighter(const char* code) const;
    // Draws the frame into target's viewport. The context's state is saved first and restored after.
    bool Render(const Frame& frame, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& viewport);
    const Stats& LastStats() const;
    void Shutdown();                                               // device loss or exit: releases every GPU object
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace lounge_render
#endif
