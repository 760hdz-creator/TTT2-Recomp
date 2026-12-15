// See lounge_native.h.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lounge_native.h"
#include "lounge_render_d3d11.h"
#include "lounge_view.h"
#include <windows.h>
#include <objbase.h>
#include <wrl/client.h>
#include <atomic>
#include <chrono>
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
lounge_render::Renderer g_renderer;
ID3D11Device* g_device = nullptr;             // the device the renderer was built on (compared, never used)
ComPtr<ID3D11Texture2D> g_hudTexture;
ComPtr<ID3D11ShaderResourceView> g_hudSrv;
std::vector<uint32_t> g_hudPixels;
uint64_t g_hudSerial = 0, g_hudUploaded = 0;   // painted / in the texture
bool g_failed = false, g_levelActive = false;
std::atomic<bool> g_deviceLost{false};
lounge_render::Frame g_frame;                 // large (64 avatars): not on the presenter's stack
const auto g_start = std::chrono::steady_clock::now();
uint64_t g_lastSent = 0, g_lastReceived = 0;
double g_rateAt = 0;
float g_sentRate = 0, g_receivedRate = 0;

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
    g_hudTexture.Reset(); g_hudSrv.Reset();
    g_hudSerial = g_hudUploaded = 0; g_hudPixels.clear();
    g_device = nullptr;
}
} // namespace

void DeviceLost() { g_deviceLost = true; }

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
        auto load = std::make_shared<Load>();
        load->path = LevelPath();
        if (load->path.empty()) { Fail("level file lounge/environments/temple_courtyard/temple_courtyard.glb not found"); return false; }
        g_load = load;
        std::thread([load] {
            const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            const bool ok = lounge_assets::LoadGlb(load->path, load->scene, load->error)
                && lounge_render::DecodeImages(load->scene, load->images, load->error);
            if (SUCCEEDED(com)) CoUninitialize();
            load->done = ok ? 1 : 2;
        }).detach();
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
    const auto& level = lounge_level::Active();
    const lounge_view::Local local = lounge_view::Avatar();
    frame.avatarCount = 1;
    lounge_render::Avatar& me = frame.avatars[0];
    me.position = local.position; me.yaw = local.yaw; me.emote = local.emote;
    me.seated = local.seated || local.bench >= 0;
    if (view.grid) {
        // behind the cabinet panels: a slow turn around the courtyard, darkened
        const float a = float(time) * .05f;
        frame.eye = {std::sin(a) * 9, 10, -3 - std::cos(a) * 7};       // stays over the open middle of the courtyard
        frame.target = {std::sin(a) * -6, 2, -3 + std::cos(a) * 12};
        frame.fovDegrees = 55;
        frame.dim = 1;
    } else {
        // third person: behind and above the avatar, pulled in when a wall or a roof is in the way
        const Vec3 head = local.position + Vec3{0, me.seated ? 1.1f : 1.55f, 0};
        const Vec3 back = lounge_level::Forward(local.cameraYaw) * -1.0f;
        const Vec3 wanted = head + back * 5.4f + Vec3{0, 1.7f, 0};
        const float reach = (std::max)(lounge_level::ClipCamera(level, head, wanted) - .06f, .08f);
        frame.eye = head + (wanted - head) * reach;
        frame.target = head + back * -4.0f + Vec3{0, .2f, 0};
        frame.fovDegrees = 60;
        frame.dim = 0;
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
