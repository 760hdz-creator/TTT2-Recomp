// See lounge_native.h.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lounge_native.h"
#include "lounge_avatar_build.h"
#include "lounge_mobs.h"
#include "lounge_render_d3d11.h"
#include "lounge_spectate.h"
#include "lounge_view.h"
#include <windows.h>
#include <objbase.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace lounge_native {
namespace {
using Microsoft::WRL::ComPtr;
using lounge_level::Vec3;

struct Load {
    std::atomic<int> done{0};                 // 1 loaded, 2 failed
    lounge_assets::Scene scene;
    std::vector<lounge_render::Pixels> images;
    std::string error, path;
};
std::shared_ptr<Load> g_load;                 // kept after loading: a new device needs the scene again
std::shared_ptr<Load> g_artLoad;              // the same level again, once the game's art was built (lounge_avatar_build.h)
lounge_render::Renderer g_renderer;
ID3D11Device* g_device = nullptr;             // the device the renderer was built on (compared, never used)
ComPtr<ID3D11Texture2D> g_hudTexture;
ComPtr<ID3D11ShaderResourceView> g_hudSrv;
std::vector<uint32_t> g_hudPixels;
ComPtr<ID3D11Texture2D> g_videoTexture;       // the watched match (lounge_spectate.h)
ComPtr<ID3D11ShaderResourceView> g_videoSrv;
std::vector<uint32_t> g_videoPixels;
uint64_t g_videoSerial = 0, g_videoUploaded = 0;
uint64_t g_hudSerial = 0, g_hudUploaded = 0;   // painted / in the texture
bool g_failed = false, g_levelActive = false;
std::atomic<bool> g_deviceLost{false};
lounge_render::Frame g_frame;                 // large (64 avatars): not on the presenter's stack
const auto g_start = std::chrono::steady_clock::now();
uint64_t g_lastSent = 0, g_lastReceived = 0;
double g_rateAt = 0;
float g_sentRate = 0, g_receivedRate = 0;

// The local avatar's fighter model: built from the player's own game files into this folder (never shipped), loaded
// on a worker thread when chosen.
struct FighterLoad {
    std::atomic<int> done{0};
    uint32_t code = 0;
    lounge_assets::Scene scene;
    std::vector<lounge_render::Pixels> images;
    std::string error, path, name;                 // name: what the renderer keeps the model under
};
std::shared_ptr<FighterLoad> g_fighterLoad;
std::vector<std::pair<uint32_t, std::string>> g_fightersFailed;    // code and file, missing or bad: not tried again until a new one is built
uint32_t g_fightersBuilt = 0;              // lounge_avatar_build::progress.changed as last seen
uint32_t g_outfitAsked = 0;                // the local avatar's outfit as last asked of the builder
Vec3 g_walkFrom{};
float g_speed = 0;                             // the local avatar's ground speed, smoothed
double g_animAt = -1, g_cameraAt = 0;
lounge_anim::State g_anim;
// The other players (lounge_pose.h): the list the game thread published, what is drawn of each, and the fighters
// loaded for them (a few kinds only: each costs video memory; past that a player is the box figure).
lounge_pose::Remotes g_remotes;
lounge_pose::Shown g_shown[lounge_pose::MaxRemotes];
double g_remotesAt = -1;
constexpr size_t kRemoteKinds = 12;
std::vector<uint32_t> g_remoteKinds;
float g_drawnYaw = 0;                          // and its heading as drawn: it turns over a moment
float g_drawnY = 0;                            // the local avatar's height as drawn: steps are climbed, not jumped
float g_cameraReach = 1;                       // how far out the camera is, 0..1: in at once, out slowly

// <exe folder>/lounge/..., then up to three folders above it (a build tree), or TTT2_LOUNGE_LEVEL.
std::string LevelPath()
{
    if (const char* e = std::getenv("TTT2_LOUNGE_LEVEL"); e && *e) return e;
    char exe[MAX_PATH] = "";
    const DWORD n = GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string folder(exe, n);
    for (int up = 0; up < 4; ++up) {
        const size_t slash = folder.find_last_of("\\/");
        if (slash == std::string::npos) break;
        folder.resize(slash);
        const std::string candidate = folder + "\\lounge\\environments\\temple_courtyard\\temple_courtyard.glb";
        if (GetFileAttributesA(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) return candidate;
    }
    return {};
}
// TTT2_LOUNGE_SHOT=<folder>: evidence for a test run. Writes the presented lounge frame as lounge_native_NN.bmp
// once when the lounge first draws and again each time a file named "request" appears in that folder (it is deleted).
// Off (and free) without the variable; the one place that reads the GPU back.
void Shot(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& vp)
{
    static const char* folder = [] { const char* e = std::getenv("TTT2_LOUNGE_SHOT"); return e && *e ? e : nullptr; }();
    static int written = 0;
    static auto last = std::chrono::steady_clock::now() - std::chrono::seconds(10);
    if (!folder || written >= 500 || std::chrono::steady_clock::now() - last < std::chrono::milliseconds(100)) return;
    last = std::chrono::steady_clock::now();
    if (written) {
        const std::string request = std::string(folder) + "\\request";
        if (!DeleteFileA(request.c_str())) return;
    }
    ComPtr<ID3D11Resource> resource;
    target->GetResource(&resource);
    ComPtr<ID3D11Texture2D> source, staging;
    if (FAILED(resource.As(&source))) return;
    D3D11_TEXTURE2D_DESC d{};
    source->GetDesc(&d);
    if (d.SampleDesc.Count != 1) return;
    const bool bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    const bool rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if (!bgra && !rgba) { std::fprintf(stderr, "[lounge] TTT2_LOUNGE_SHOT: target format %d is not 8-bit\n", int(d.Format)); written = 500; return; }
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.MiscFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&d, nullptr, &staging))) return;
    context->CopyResource(staging.Get(), source.Get());
    D3D11_MAPPED_SUBRESOURCE map{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return;
    const LONG x0 = LONG(vp.TopLeftX), y0 = LONG(vp.TopLeftY);
    const LONG w = (std::min)(LONG(vp.Width), LONG(d.Width) - x0), h = (std::min)(LONG(vp.Height), LONG(d.Height) - y0);
    char path[MAX_PATH];
    std::snprintf(path, sizeof(path), "%s\\lounge_native_%02d.bmp", folder, written);
    if (FILE* f = w > 0 && h > 0 ? std::fopen(path, "wb") : nullptr) {
        const DWORD rowBytes = DWORD(w) * 3 + (4 - DWORD(w) * 3 % 4) % 4;
        BITMAPFILEHEADER file{}; BITMAPINFOHEADER info{};
        file.bfType = 0x4D42; file.bfOffBits = sizeof(file) + sizeof(info); file.bfSize = file.bfOffBits + rowBytes * DWORD(h);
        info.biSize = sizeof(info); info.biWidth = w; info.biHeight = h; info.biPlanes = 1; info.biBitCount = 24;
        std::fwrite(&file, sizeof(file), 1, f); std::fwrite(&info, sizeof(info), 1, f);
        std::vector<uint8_t> row(rowBytes);
        for (LONG y = h - 1; y >= 0; --y) {
            const uint8_t* in = static_cast<const uint8_t*>(map.pData) + size_t(y0 + y) * map.RowPitch + size_t(x0) * 4;
            for (LONG x = 0; x < w; ++x) {
                row[size_t(x) * 3] = in[x * 4 + (bgra ? 0 : 2)]; row[size_t(x) * 3 + 1] = in[x * 4 + 1]; row[size_t(x) * 3 + 2] = in[x * 4 + (bgra ? 2 : 0)];
            }
            std::fwrite(row.data(), 1, rowBytes, f);
        }
        std::fclose(f);
        std::fprintf(stderr, "[lounge] wrote %s (%ldx%ld)\n", path, long(w), long(h));
        ++written;
    }
    context->Unmap(staging.Get(), 0);
}
std::shared_ptr<Load> StartLoad(const std::string& path)
{
    auto load = std::make_shared<Load>();
    load->path = path;
    std::thread([load] {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        bool ok = lounge_assets::LoadGlb(load->path, load->scene, load->error);
        if (ok) {
            lounge_assets::UseGameArt(load->scene, lounge_fighters::Folder());
            ok = lounge_render::DecodeImages(load->scene, load->images, load->error);
        }
        if (SUCCEEDED(com)) CoUninitialize();
        load->done = ok ? 1 : 2;
    }).detach();
    return load;
}
void Fail(const std::string& why)
{
    g_failed = true;
    lounge_view::state::nativeReady = false;
    lounge_level::UseFallback();
    g_levelActive = false;
    std::fprintf(stderr, "[lounge] native courtyard unavailable: %s; using the legacy courtyard\n", why.c_str());
}
void DropGpu()
{
    g_renderer.Shutdown();
    g_hudTexture.Reset(); g_hudSrv.Reset(); g_videoSrv.Reset(); g_videoTexture.Reset();
    g_hudSerial = g_hudUploaded = 0; g_hudPixels.clear();
    g_device = nullptr;
}
} // namespace

void DeviceLost() { g_deviceLost = true; }

void ShotOf(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& vp) { Shot(device, context, target, vp); }
bool Draw(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* target, const D3D11_VIEWPORT& vp)
{
    if (g_deviceLost.exchange(false)) DropGpu();
    if (!lounge_view::state::nativeWanted.load()) {
        if (g_levelActive) {                  // switched off in the settings: back to the legacy courtyard
            lounge_view::state::nativeReady = false;
            lounge_level::UseFallback();
            g_levelActive = false;
        }
        return false;
    }
    if (g_failed) return false;
    if (!g_load) {
        if (!lounge_view::state::pageUp.load()) return false;     // nothing is loaded before the lounge is first opened
        const std::string path = LevelPath();
        if (path.empty()) { Fail("level file lounge/environments/temple_courtyard/temple_courtyard.glb not found"); return false; }
        g_load = StartLoad(path);
        return false;
    }
    const int done = g_load->done.load();
    if (done == 0) return false;
    if (done == 2) { Fail(g_load->error); return false; }
    if (!g_renderer.Ready() || device != g_device) {
        DropGpu();
        std::string error;
        if (!g_renderer.Init(device, context, error) || !g_renderer.SetScene(g_load->scene, g_load->images, error)) { DropGpu(); Fail(error); return false; }
        g_device = device;
        for (const auto& warning : g_load->scene.warnings) std::fprintf(stderr, "[lounge] %s\n", warning.c_str());
        std::fprintf(stderr, "[lounge] native courtyard ready: %s (%zu meshes, %zu instances, %zu triangles)\n", g_load->path.c_str(),
            g_load->scene.meshes.size(), g_load->scene.instances.size(), g_load->scene.triangles);
    }
    // the game's art came after the level was loaded: the same level with it takes the scene's place (the players stay)
    if (lounge_avatar_build::progress.art.exchange(false)) g_artLoad = StartLoad(g_load->path);
    if (g_artLoad && g_artLoad->done.load()) {
        const std::shared_ptr<Load> load = std::move(g_artLoad);
        g_artLoad.reset();
        if (load->done.load() == 1) {
            g_load = load;
            std::string error;
            if (!g_renderer.SetScene(g_load->scene, g_load->images, error)) { DropGpu(); Fail(error); return false; }
            std::fprintf(stderr, "[lounge] courtyard now with the game's art\n");
        }
    }
    if (!g_levelActive) {
        lounge_level::SetActive(g_load->scene.level);
        g_levelActive = true;
        lounge_view::state::nativeReady = true;
    }
    lounge_view::Native view;
    if (!lounge_view::CurrentNative(view)) return false;

    // the HUD: the painter's panels and prompts, premultiplied, uploaded only when they change
    if (!lounge_view::PaintOverlay(g_hudPixels, g_hudSerial)) return false;
    if (!g_hudTexture) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = lounge_view::Width; d.Height = lounge_view::Height;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(device->CreateTexture2D(&d, nullptr, &g_hudTexture)) || FAILED(device->CreateShaderResourceView(g_hudTexture.Get(), nullptr, &g_hudSrv))) {
            DropGpu(); Fail("HUD texture creation failed"); return false;
        }
        g_hudUploaded = 0;
    }
    if (g_hudUploaded != g_hudSerial) {
        context->UpdateSubresource(g_hudTexture.Get(), 0, nullptr, g_hudPixels.data(), lounge_view::Width * 4, 0);
        g_hudUploaded = g_hudSerial;
    }

    lounge_render::Frame& frame = g_frame;
    const double time = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_start).count();
    frame.time = time;
    frame.hud = g_hudSrv.Get();
    std::memcpy(frame.cabinetColor, view.cabinetColor, sizeof(frame.cabinetColor));
    static_assert(sizeof(frame.screen) == sizeof(view.screen), "featured screen text layout");
    std::memcpy(frame.screen, view.screen, sizeof(frame.screen));
    frame.video = nullptr;
    frame.videoFull = view.watchFull;
    if (lounge_spectate::Picture(g_videoPixels, g_videoSerial)) {
        if (!g_videoTexture) {
            D3D11_TEXTURE2D_DESC d{};
            d.Width = lounge_spectate::Width; d.Height = lounge_spectate::Height;
            d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
            d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            if (FAILED(device->CreateTexture2D(&d, nullptr, &g_videoTexture)) ||
                FAILED(device->CreateShaderResourceView(g_videoTexture.Get(), nullptr, &g_videoSrv))) { g_videoTexture.Reset(); g_videoSrv.Reset(); }
            g_videoUploaded = 0;
        }
        if (g_videoSrv && g_videoUploaded != g_videoSerial) {
            context->UpdateSubresource(g_videoTexture.Get(), 0, nullptr, g_videoPixels.data(), lounge_spectate::Width * 4, 0);
            g_videoUploaded = g_videoSerial;
        }
        frame.video = g_videoSrv.Get();
    }
    const auto& level = lounge_level::Active();
    const lounge_view::Local local = lounge_view::Avatar();
    frame.avatarCount = 1;
    lounge_render::Avatar& me = frame.avatars[0];
    lounge_view::Remotes(g_remotes);
    me.position = local.position; me.yaw = local.yaw; me.emote = local.emote;
    me.seated = local.seated || local.bench >= 0 || local.pool >= 0;
    lounge_avatar_build::Start();
    if (const uint32_t built = lounge_avatar_build::progress.changed.load(); built != g_fightersBuilt) {
        g_fightersBuilt = built;
        std::erase_if(g_fightersFailed, [](const auto& f) {       // those that have their file now
            std::FILE* file = std::fopen(f.second.c_str(), "rb");
            if (file) std::fclose(file);
            return file != nullptr;
        });
    }
    // the chosen fighter: loaded once per choice, the box figure until it is there (or when its file is missing)
    me.fighter[0] = 0;
    {
        auto failed = [](uint32_t code) { return std::any_of(g_fightersFailed.begin(), g_fightersFailed.end(), [code](const auto& f) { return f.first == code; }); };
        if (g_fighterLoad && g_fighterLoad->done.load()) {       // a finished load goes to the renderer
            std::shared_ptr<FighterLoad> load = std::move(g_fighterLoad);
            g_fighterLoad.reset();
            std::string error = load->error;
            const char* loaded = load->name.c_str();
            if (load->done.load() == 1 && g_renderer.SetFighter(loaded, load->scene, load->images, error)) {
                std::fprintf(stderr, "[lounge] fighter %s ready (%zu meshes, %zu vertices)\n", loaded, load->scene.meshes.size(), load->scene.vertices.size());
            } else {
                if (!failed(load->code)) g_fightersFailed.emplace_back(load->code, load->path);
                std::fprintf(stderr, "[lounge] fighter %s unavailable: %s\n", loaded, error.c_str());
            }
        }
        // true once the renderer has the model under `name`; else starts its load when none runs
        // an outfit with no file here is asked of the builder first, and loaded when that has made it
        auto want = [&](uint32_t wanted, const char* name, const std::string& path) {
            if (g_renderer.HasFighter(name)) return true;
            if (lounge_fighters::EntryOf(wanted) && lounge_avatar_build::Request(wanted) != lounge_avatar_build::OutfitState::Ready) return false;
            if (g_fighterLoad || failed(wanted)) return false;
            auto load = std::make_shared<FighterLoad>();
            load->code = wanted;
            load->name = name;
            load->path = path;
            g_fighterLoad = load;
            std::thread([load] {
                const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
                const bool ok = lounge_assets::LoadGlb(load->path, load->scene, load->error, false)
                    && lounge_render::DecodeImages(load->scene, load->images, load->error);
                if (SUCCEEDED(com)) CoUninitialize();
                load->done = ok ? 1 : 2;
            }).detach();
            return false;
        };
        // a fighter in an outfit that is not there (yet, or at all) shows in its first costume
        auto wear = [&](uint32_t wanted, char out[8]) {
            char model[8]; lounge_fighters::ModelOf(wanted, model);
            if (want(wanted, model, lounge_fighters::Path(wanted))) { std::memcpy(out, model, 8); return; }
            if (!lounge_fighters::OutfitOf(wanted)) return;
            const uint32_t plain = lounge_fighters::FighterOf(wanted);
            lounge_fighters::ModelOf(plain, model);
            if (want(plain, model, lounge_fighters::Path(plain))) std::memcpy(out, model, 8);
        };
        const uint32_t mine = lounge_view::state::fighter.load();
        // the outfit before this one, when the builder has not started on it: the player went on in the menu
        if (g_outfitAsked && g_outfitAsked != mine) lounge_avatar_build::Forget(g_outfitAsked);
        g_outfitAsked = lounge_fighters::OutfitOf(mine) ? mine : 0;
        if (mine) wear(mine, me.fighter);
        // the mobs (lounge_mobs.h): their fighters after the player's own, then into the frame
        for (int i = 0; i < lounge_mobs::Count(level); ++i) want(lounge_mobs::KeyOf(i), lounge_mobs::CodeOf(i), lounge_mobs::PathOf(i));
        // then the other players' fighters
        for (int i = 0; i < g_remotes.count; ++i) {
            const uint32_t wanted = g_remotes.list[i].pose.fighter;
            if (!wanted) continue;
            if (std::find(g_remoteKinds.begin(), g_remoteKinds.end(), wanted) == g_remoteKinds.end()) {
                if (g_remoteKinds.size() >= kRemoteKinds) continue;
                g_remoteKinds.push_back(wanted);
            }
            char model[8] = "";
            wear(wanted, model);
        }
    }
    // the motion follows the ground covered between frames (the game thread moves the avatar at its own rate, so
    // the speed is smoothed); a jump (a seat, a respawn) is not movement
    {
        const float dt = g_animAt >= 0 ? float(time - g_animAt) : 0;
        g_animAt = time;
        const float dx = local.position.x - g_walkFrom.x, dz = local.position.z - g_walkFrom.z, step = std::sqrt(dx * dx + dz * dz);
        g_walkFrom = local.position;
        if (dt > 0 && dt < .5f) {
            const float now = step < 1 ? step / dt : 0;
            g_speed += (now - g_speed) * (1 - std::exp(-14 * dt));
            lounge_anim::Advance(g_anim, dt, g_speed, me.seated, local.emote > 0 ? (std::max)(local.emoteId, 1) : 0);
            g_anim.soak += ((local.pool >= 0 ? lounge_pose::kSoak : 0.0f) - g_anim.soak) * (1 - std::exp(-5 * dt));
        }
        // a step up or down is taken over a few frames; a seat or a respawn is a jump
        const float rise = local.position.y - g_drawnY;
        if (me.seated || !(dt > 0 && dt < .5f) || std::abs(rise) > 1.2f || step >= 1) g_drawnY = local.position.y;
        else g_drawnY += rise * (1 - std::exp(-16 * dt));
        me.position.y = g_drawnY;
        if (me.seated || !(dt > 0 && dt < .5f) || step >= 1) g_drawnYaw = local.yaw;
        else g_drawnYaw = lounge_pose::WrapAngle(g_drawnYaw + lounge_pose::WrapAngle(local.yaw - g_drawnYaw) * (1 - std::exp(-11 * dt)));
        me.yaw = g_drawnYaw;
        // the floor along the avatar's facing, for its feet (lounge_anim.h); under a seat it is the floor below
        const Vec3 facing = lounge_level::Forward(g_drawnYaw);
        for (int i = 0; i < lounge_anim::FloorSamples; ++i) {
            const float along = float(i - lounge_anim::FloorSamples / 2) * lounge_anim::kFloorStep;
            float ground = 0;
            const bool found = lounge_level::GroundHeight(level, local.position.x + facing.x * along, local.position.z + facing.z * along, local.position.y, ground);
            g_anim.floor[i] = found ? std::clamp(ground - g_drawnY, -1.5f, .6f) : 0;
        }
        me.anim = g_anim;
    }
    // the other players: each goes smoothly after the pose its game last sent
    {
        const float dt = g_remotesAt >= 0 ? float(std::clamp(time - g_remotesAt, 0.0, .5)) : 0;
        g_remotesAt = time;
        for (lounge_pose::Shown& s : g_shown) s.seen = false;
        for (int i = 0; i < g_remotes.count && frame.avatarCount < lounge_render::MaxAvatars; ++i) {
            const lounge_pose::Remote& remote = g_remotes.list[i];
            lounge_pose::Shown* shown = nullptr;
            for (lounge_pose::Shown& s : g_shown) if (s.peer == remote.peer) shown = &s;
            if (!shown)
                for (lounge_pose::Shown& s : g_shown) if (!s.peer) { s = lounge_pose::Shown{}; s.peer = remote.peer; shown = &s; break; }
            if (!shown) continue;
            shown->seen = true;
            lounge_pose::Step(*shown, remote.pose, dt);
            const Vec3 facing = lounge_level::Forward(shown->yaw);
            for (int k = 0; k < lounge_anim::FloorSamples; ++k) {
                const float along = float(k - lounge_anim::FloorSamples / 2) * lounge_anim::kFloorStep;
                float ground = 0;
                const bool found = lounge_level::GroundHeight(level, shown->position.x + facing.x * along, shown->position.z + facing.z * along, shown->position.y, ground);
                shown->anim.floor[k] = found ? std::clamp(ground - shown->position.y, -1.5f, .6f) : 0;
            }
            lounge_render::Avatar& a = frame.avatars[frame.avatarCount++];
            a = lounge_render::Avatar{};
            a.position = shown->position; a.yaw = shown->yaw;
            a.seated = remote.pose.seated;
            a.emote = remote.pose.waving ? 1.0f : 0.0f;
            a.color[0] = 1.0f; a.color[1] = .62f; a.color[2] = .22f;      // the box figure of another player: amber
            std::snprintf(a.name, sizeof(a.name), "%s", remote.name);
            if (remote.pose.fighter) {                               // in its outfit, else in its first costume
                char model[8]; lounge_fighters::ModelOf(remote.pose.fighter, model);
                if (!g_renderer.HasFighter(model)) lounge_fighters::ModelOf(lounge_fighters::FighterOf(remote.pose.fighter), model);
                if (g_renderer.HasFighter(model)) std::memcpy(a.fighter, model, 8);
            }
            a.anim = shown->anim;
        }
        for (lounge_pose::Shown& s : g_shown) if (!s.seen) s.peer = 0;
    }
    lounge_mobs::Add(frame, level, time, [](const char* code) { return g_renderer.HasFighter(code); });
    // The camera stays where the avatar can be seen: not inside a blocker and not behind anything the level draws
    // (a lantern, a banner, a tree). It comes in at once and goes back out slowly.
    const float cameraDt = float(std::clamp(time - g_cameraAt, 0.0, .1));
    g_cameraAt = time;
    auto sight = [&](Vec3 from, Vec3 wanted, bool smooth) {
        float clear = lounge_level::ClipCamera(level, from, wanted);
        if (g_load) {
            const float a[3] = {from.x, from.y, from.z}, b[3] = {wanted.x, wanted.y, wanted.z};
            clear = (std::min)(clear, lounge_assets::SightClear(g_load->scene, a, b));
        }
        const Vec3 span = wanted - from;
        const float length = std::sqrt(lounge_level::Dot(span, span));
        float reach = length > 1e-4f ? std::clamp((clear * length - .25f) / length, (std::min)(.35f / length, 1.0f), 1.0f) : 1.0f;
        if (smooth) {
            if (reach < g_cameraReach) g_cameraReach = reach;
            else g_cameraReach += (reach - g_cameraReach) * (1 - std::exp(-3 * cameraDt));
            reach = g_cameraReach;
        }
        return from + span * reach;
    };
    if (lounge_view::state::fighterMenu.load()) {
        // the fighter menu: the avatar from the front, on the right of the picture (the names are on the left)
        const Vec3 facing = lounge_level::Forward(local.yaw), right{-facing.z, 0, facing.x};
        const Vec3 aim = me.position + Vec3{0, me.seated ? .55f : .95f, 0} + right * -1.15f;
        const Vec3 wanted = aim + facing * 3.7f + Vec3{0, .35f, 0};
        frame.eye = sight(aim, wanted, false);
        frame.target = aim;
        frame.fovDegrees = 50;
        frame.dim = 0;
    } else if (view.grid) {
        // behind the cabinet panels: a slow turn around the courtyard, darkened
        const float a = float(time) * .05f;
        frame.eye = {std::sin(a) * 9, 10, -3 - std::cos(a) * 7};       // stays over the open middle of the courtyard
        frame.target = {std::sin(a) * -6, 2, -3 + std::cos(a) * 12};
        frame.fovDegrees = 55;
        frame.dim = 1;
    } else {
        // third person: behind and above the avatar, pulled in when a wall or a roof is in the way
        // in the tub the view starts over its wall (the blocker around it is 1.4 high: from inside it the camera
        // would be pulled all the way in)
        const Vec3 head = me.position + Vec3{0, local.pool >= 0 ? 1.65f : me.seated ? 1.1f : 1.55f, 0};
        // in the tub the view's direction is the spot's: on the side of a cabinet bank the camera would sit under
        // the bank's roof, so the view turns aside (as little as it takes) to where the sky is over the camera
        static float poolTurn = 0;
        float turn = 0;
        if (local.pool >= 0 && g_load) {
            static const float kTurns[] = {0, .6f, -.6f, 1.2f, -1.2f};
            for (const float t : kTurns) {
                const Vec3 at = head + lounge_level::Forward(local.cameraYaw + t) * -5.4f + Vec3{0, 1.7f, 0};
                const float a[3] = {at.x, at.y, at.z}, b[3] = {at.x, at.y + 8.0f, at.z};
                if (lounge_assets::SightClear(g_load->scene, a, b) >= 1.0f) { turn = t; break; }
            }
        }
        poolTurn += (turn - poolTurn) * (1 - std::exp(-4 * cameraDt));
        if (local.pool < 0) poolTurn = 0;
        const Vec3 back = lounge_level::Forward(local.cameraYaw + poolTurn) * -1.0f;
        const Vec3 wanted = head + back * 5.4f + Vec3{0, 1.7f, 0};
        frame.eye = sight(head, wanted, true);
        frame.target = head + back * -4.0f + Vec3{0, .2f, 0};
        frame.fovDegrees = 60;
        frame.dim = 0;
        frame.hudBars = 0;                                 // the courtyard is seen whole: its few prompts bring their own backing
    }
    frame.devOverlay = lounge_view::state::devOverlay.load();
    if (frame.devOverlay) {
        if (time - g_rateAt >= 1.0) {
            const uint64_t sent = lounge_view::state::netSent.load(), received = lounge_view::state::netReceived.load();
            const float span = float(time - g_rateAt);
            g_sentRate = g_rateAt > 0 ? float(sent - g_lastSent) / span : 0;
            g_receivedRate = g_rateAt > 0 ? float(received - g_lastReceived) / span : 0;
            g_lastSent = sent; g_lastReceived = received; g_rateAt = time;
        }
        std::snprintf(frame.devLine[0], sizeof(frame.devLine[0]), "LOUNGE UPDATE %.3f ms   AVATAR %.1f %.1f %.1f", double(lounge_view::state::updateMs.load()),
            double(local.position.x), double(local.position.y), double(local.position.z));
        std::snprintf(frame.devLine[1], sizeof(frame.devLine[1]), "NET UP %.0f B/s   DOWN %.0f B/s (lounge messages)", double(g_sentRate), double(g_receivedRate));
    }
    const bool drawn = g_renderer.Render(frame, target, vp);
    if (drawn) Shot(device, context, target, vp);
    return drawn;
}
} // namespace lounge_native
#endif
