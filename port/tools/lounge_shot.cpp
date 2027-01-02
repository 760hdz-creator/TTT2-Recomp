// Offscreen lounge renderer: loads a level GLB with the game's own loader and renderer, draws each CAM_ view into an
// off-screen texture and writes PNGs. No window, no swap chain, no screen capture. It also checks that Render() leaves
// the device context's state as it found it, and prints the renderer's own metrics.
//
// lounge_shot <level.glb> <output folder> [width height]
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lounge_assets.cpp"
#include "lounge_render_d3d11.cpp"
#include "lounge_mobs.h"
#include <cstdlib>

using Microsoft::WRL::ComPtr;

static bool SavePng(std::wstring path, uint32_t w, uint32_t h, const uint8_t* rgba, uint32_t pitch)
{
    for (auto& ch : path) if (ch == L'/') ch = L'\\';
    std::vector<uint8_t> bgra(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) {
        const uint8_t* in = rgba + size_t(y) * pitch + x * 4;
        uint8_t* out = bgra.data() + (size_t(y) * w + x) * 4;
        out[0] = in[2]; out[1] = in[1]; out[2] = in[0]; out[3] = 255;
    }
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    const char* step = "factory";
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr)) { step = "stream"; hr = factory->CreateStream(&stream); }
    if (SUCCEEDED(hr)) { step = "file"; hr = stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE); }
    if (SUCCEEDED(hr)) { step = "encoder"; hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder); }
    if (SUCCEEDED(hr)) hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) { step = "frame"; hr = encoder->CreateNewFrame(&frame, nullptr); }
    if (SUCCEEDED(hr)) hr = frame->Initialize(nullptr);
    if (SUCCEEDED(hr)) hr = frame->SetSize(w, h);
    WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
    if (SUCCEEDED(hr)) { step = "format"; hr = frame->SetPixelFormat(&format); }
    if (SUCCEEDED(hr) && format != GUID_WICPixelFormat32bppBGRA) hr = E_FAIL;
    if (SUCCEEDED(hr)) { step = "pixels"; hr = frame->WritePixels(h, w * 4, UINT(bgra.size()), bgra.data()); }
    if (SUCCEEDED(hr)) { step = "commit"; hr = frame->Commit(); }
    if (SUCCEEDED(hr)) hr = encoder->Commit();
    if (FAILED(hr)) std::fprintf(stderr, "png %s: %08X\n", step, unsigned(hr));
    return SUCCEEDED(hr);
}

int main(int argc, char** argv)
{
    if (argc < 3) { std::fprintf(stderr, "usage: lounge_shot <level.glb> <output folder> [width height]\n"); return 2; }
    const uint32_t width = argc > 4 ? uint32_t(std::atoi(argv[3])) : 1600, height = argc > 4 ? uint32_t(std::atoi(argv[4])) : 900;
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    lounge_assets::Scene scene;
    std::string error;
    if (!lounge_assets::LoadGlb(argv[1], scene, error)) { std::fprintf(stderr, "FAIL load: %s\n", error.c_str()); return 1; }
    for (const auto& warning : scene.warnings) { std::fprintf(stderr, "FAIL load: %s\n", warning.c_str()); return 1; }
    // TTT2_LOUNGE_SHOT_TIME: seconds into the lounge the level views are taken at (what changes with time: the banners)
    const double shotTime = std::getenv("TTT2_LOUNGE_SHOT_TIME") ? std::atof(std::getenv("TTT2_LOUNGE_SHOT_TIME")) : 0.0;
    // with fighters the frames hold game art anyway (never committed): then the level's game art goes in as well
    if (const char* list = std::getenv("TTT2_LOUNGE_SHOT_FIGHTERS"); list && *list) {
        const char* local = std::getenv("LOCALAPPDATA");
        lounge_assets::UseGameArt(scene, std::string(local ? local : ".") + "\\TTT2Recomp\\lounge_avatars");
    }
    std::vector<lounge_render::Pixels> images;
    if (!lounge_render::DecodeImages(scene, images, error)) { std::fprintf(stderr, "FAIL images: %s\n", error.c_str()); return 1; }

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL wanted = D3D_FEATURE_LEVEL_11_0;
    const char* driver = "hardware";
    HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, &wanted, 1, D3D11_SDK_VERSION, &device, nullptr, &context);
    if (FAILED(hr)) { driver = "WARP"; hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &wanted, 1, D3D11_SDK_VERSION, &device, nullptr, &context); }
    if (FAILED(hr)) { std::fprintf(stderr, "FAIL D3D11CreateDevice %08X\n", unsigned(hr)); return 1; }

    lounge_render::Renderer renderer;
    if (!renderer.Init(device.Get(), context.Get(), error) || !renderer.SetScene(scene, images, error)) {
        std::fprintf(stderr, "FAIL renderer: %s\n", error.c_str());
        return 1;
    }
    // Fighter avatars, when this PC has them (built from the installed game by port/tools/lounge_re/avatars.py).
    // Frames that show them contain game art: never commit those.
    const char* fighterCodes[3] = {"", "", ""};
    if (const char* list = std::getenv("TTT2_LOUNGE_SHOT_FIGHTERS"); list && std::strlen(list) >= 11) {
        static char codes[3][4];
        const char* local = std::getenv("LOCALAPPDATA");
        for (int k = 0; k < 3; ++k) {
            std::memcpy(codes[k], list + k * 4, 3); codes[k][3] = 0;
            lounge_assets::Scene model;
            std::vector<lounge_render::Pixels> pixels;
            const std::string path = std::string(local ? local : ".") + "\\TTT2Recomp\\lounge_avatars\\" + codes[k] + ".glb";
            if (lounge_assets::LoadGlb(path, model, error, false) && lounge_render::DecodeImages(model, pixels, error) && renderer.SetFighter(codes[k], model, pixels, error)) {
                fighterCodes[k] = codes[k];
                std::printf("ok   fighter %s: %zu meshes, %zu vertices, %zu images\n", codes[k], model.meshes.size(), model.vertices.size(), model.images.size());
            } else {
                std::fprintf(stderr, "FAIL fighter %s: %s\n", codes[k], error.c_str());
                return 1;
            }
        }
    }
    D3D11_TEXTURE2D_DESC d{};
    d.Width = width; d.Height = height; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM; d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target, staging;
    ComPtr<ID3D11RenderTargetView> rtv;
    hr = device->CreateTexture2D(&d, nullptr, &target);
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(target.Get(), nullptr, &rtv);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (SUCCEEDED(hr)) hr = device->CreateTexture2D(&d, nullptr, &staging);
    if (FAILED(hr)) { std::fprintf(stderr, "FAIL target %08X\n", unsigned(hr)); return 1; }

    // A test pattern for the tool only: every cabinet colour, a standing, a waving and a seated avatar.
    // Red playing, purple queue, blue two seated, amber one seated, green empty.
    const float status[5][3] = {{.15f, .85f, .40f}, {1.0f, .62f, .12f}, {.20f, .50f, 1.0f}, {.65f, .25f, 1.0f}, {1.0f, .16f, .18f}};
    lounge_render::Frame frame;
    for (int i = 0; i < lounge_level::Cabinets; ++i) std::memcpy(frame.cabinetColor[i], status[i % 5], sizeof(status[0]));
    frame.avatarCount = 3;
    frame.avatars[0].position = scene.level.spawn.position; frame.avatars[0].yaw = scene.level.spawn.yaw;
    std::snprintf(frame.avatars[0].name, sizeof(frame.avatars[0].name), "PLAYER ONE");
    frame.avatars[1].position = {-19.5f, 0, 5.5f}; frame.avatars[1].yaw = -2.4f; frame.avatars[1].emote = 1;
    frame.avatars[1].color[0] = 1.0f; frame.avatars[1].color[1] = .55f; frame.avatars[1].color[2] = .15f;
    std::snprintf(frame.avatars[1].name, sizeof(frame.avatars[1].name), "PLAYER TWO");
    frame.avatars[2].position = scene.level.seats[4].position; frame.avatars[2].yaw = scene.level.seats[4].yaw; frame.avatars[2].seated = true;
    std::snprintf(frame.avatars[2].name, sizeof(frame.avatars[2].name), "PLAYER THREE");
    for (int k = 0; k < 3; ++k) std::snprintf(frame.avatars[k].fighter, sizeof(frame.avatars[k].fighter), "%s", fighterCodes[k]);
    frame.avatars[1].anim.move = 1; frame.avatars[1].anim.phase = .3f;
    frame.avatars[2].anim.sit = 1;
    // the floor under each avatar's feet, as lounge_native.cpp samples it
    auto floorFor = [&](lounge_render::Avatar& a) {
        const lounge_level::Vec3 facing = lounge_level::Forward(a.yaw);
        for (int i = 0; i < lounge_anim::FloorSamples; ++i) {
            const float along = float(i - lounge_anim::FloorSamples / 2) * lounge_anim::kFloorStep;
            float ground = 0;
            a.anim.floor[i] = lounge_level::GroundHeight(scene.level, a.position.x + facing.x * along, a.position.z + facing.z * along, a.position.y, ground)
                ? std::clamp(ground - a.position.y, -1.5f, .6f) : 0;
        }
    };
    for (int k = 0; k < 3; ++k) floorFor(frame.avatars[k]);
    // the mobs, as the game adds them, when fighters are shown at all
    if (fighterCodes[0][0]) {
        const char* local = std::getenv("LOCALAPPDATA");
        for (int i = 0; i < lounge_mobs::Count(scene.level); ++i) {
            const char* code = lounge_mobs::CodeOf(i);
            if (renderer.HasFighter(code)) continue;
            lounge_assets::Scene model;
            std::vector<lounge_render::Pixels> pixels;
            const std::string path = lounge_mobs::PathOf(i);
            if (!(lounge_assets::LoadGlb(path, model, error, false) && lounge_render::DecodeImages(model, pixels, error) && renderer.SetFighter(code, model, pixels, error)))
                std::fprintf(stderr, "mob %s not shown: %s\n", code, error.c_str());
        }
        const int added = lounge_mobs::Add(frame, scene.level, shotTime, [&](const char* code) { return renderer.HasFighter(code); });
        std::printf("ok   %d mobs\n", added);
    }
    std::snprintf(frame.screen[0], lounge_render::LineLength, "NO ACTIVE MATCH");
    std::snprintf(frame.screen[1], lounge_render::LineLength, "20 CABINETS OPEN");
    std::snprintf(frame.devLine[0], sizeof(frame.devLine[0]), "UPDATE n/a (offscreen tool)");
    std::snprintf(frame.devLine[1], sizeof(frame.devLine[1]), "NET n/a (offscreen tool)");

    const D3D11_VIEWPORT vp{0, 0, float(width), float(height), 0, 1};
    const std::string out = argv[2];
    const char* order[] = {"top_down", "spawn_view", "center_courtyard", "cabinet_view", "featured_screen", "aerial_overview"};
    int failures = 0, written = 0;
    auto shoot = [&](const std::string& file) {
        for (int i = 0; i < 6; ++i) { frame.time = shotTime + i / 60.0; renderer.Render(frame, rtv.Get(), vp); context->Flush(); }
        context->CopyResource(staging.Get(), target.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) { ++failures; return; }
        uint64_t sum = 0; uint32_t low = 255, high = 0;
        for (uint32_t y = 0; y < height; y += 7) for (uint32_t x = 0; x < width; x += 7) {
            const uint8_t* p = static_cast<const uint8_t*>(map.pData) + size_t(y) * map.RowPitch + x * 4;
            const uint32_t luma = (p[0] * 2 + p[1] * 5 + p[2]) / 8;
            sum += luma; low = (std::min)(low, luma); high = (std::max)(high, luma);
        }
        const std::string path = out + "/" + file + ".png";
        const bool saved = SavePng(std::wstring(path.begin(), path.end()), width, height, static_cast<const uint8_t*>(map.pData), map.RowPitch);
        context->Unmap(staging.Get(), 0);
        const auto& st = renderer.LastStats();
        const bool flat = high - low < 40;                       // a blank or single-colour frame is a failure
        std::printf("%s %-22s cpu %.2f ms gpu %.2f ms draws %u tris %u instances %u culled %u luma %u..%u\n", saved && !flat ? "ok  " : "FAIL",
            file.c_str(), st.cpuMs, st.gpuMs, st.draws, st.triangles, st.instances, st.culled, low, high);
        if (!saved || flat) ++failures; else ++written;
    };
    for (int i = 0; i < 6; ++i) {
        const lounge_level::Marker* camera = nullptr;
        for (const auto& c : scene.level.cameras) if (c.name == std::string("CAM_") + order[i]) camera = &c;
        if (!camera) { std::fprintf(stderr, "FAIL missing CAM_%s\n", order[i]); ++failures; continue; }
        frame.eye = camera->position; frame.target = camera->position + camera->forward * 10.0f; frame.fovDegrees = camera->value;
        char name[64];
        std::snprintf(name, sizeof(name), "%02d_%s", i + 1, order[i]);
        shoot(name);
    }
    // third-person view behind the spawn avatar with the developer overlay, as the game frames it
    frame.devOverlay = true;
    frame.eye = scene.level.spawn.position + lounge_level::Vec3{0, 3.2f, -6.5f};
    frame.target = scene.level.spawn.position + lounge_level::Vec3{0, 1.6f, 2.0f};
    frame.fovDegrees = 60;
    shoot("07_third_person_dev_overlay");
    frame.dim = 1; frame.devOverlay = false;
    shoot("08_dimmed_for_panel");
    frame.dim = 0;
    {   // a watched match (a test picture: bars, a grey ramp, a white corner) on the screen and over the whole view
        std::vector<uint32_t> px(640 * 360);
        const uint32_t bars[] = {0xFFC0C0C0, 0xFFC0C000, 0xFF00C0C0, 0xFF00C000, 0xFFC000C0, 0xFFC00000, 0xFF0000C0, 0xFF101010};
        for (int y = 0; y < 360; ++y) for (int x = 0; x < 640; ++x)
            px[size_t(y) * 640 + x] = y < 60 && x < 120 ? 0xFFFFFFFF : y < 260 ? bars[x / 80] : 0xFF000000u | uint32_t(x * 255 / 639) * 0x010101u;
        D3D11_TEXTURE2D_DESC t{};
        t.Width = 640; t.Height = 360; t.MipLevels = t.ArraySize = t.SampleDesc.Count = 1;
        t.Format = DXGI_FORMAT_B8G8R8A8_UNORM; t.Usage = D3D11_USAGE_IMMUTABLE; t.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA init{px.data(), 640 * 4, 0};
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> srv;
        if (FAILED(device->CreateTexture2D(&t, &init, &texture)) || FAILED(device->CreateShaderResourceView(texture.Get(), nullptr, &srv))) { std::fprintf(stderr, "FAIL video texture\n"); return 1; }
        frame.video = srv.Get();
        const auto& screen = scene.level.screen;
        const lounge_level::Vec3 out2 = lounge_level::Forward(screen.yaw);
        frame.eye = {screen.position.x + out2.x * 13, 3.2f, screen.position.z + out2.z * 13};
        frame.target = screen.position; frame.fovDegrees = 60;
        shoot("22_watched_match");
        frame.videoFull = true;
        shoot("23_watched_match_full");
        frame.video = nullptr; frame.videoFull = false;
    }
    // TTT2_LOUNGE_SHOT_EYE="x,y,z,tx,ty,tz": one more view from there to there
    if (const char* at = std::getenv("TTT2_LOUNGE_SHOT_EYE")) {
        float v[6];
        if (std::sscanf(at, "%f,%f,%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6) {
            frame.eye = {v[0], v[1], v[2]}; frame.target = {v[3], v[4], v[5]}; frame.fovDegrees = 55;
            shoot("21_free_view");
        }
    }
    // The motions of lounge_anim.h, when fighters are loaded: rows of one fighter at eight moments of each motion
    // (game art: never commit these frames).
    if (fighterCodes[0][0]) {
        const lounge_render::Frame keep = frame;
        auto row = [&](const char* file, const char* code, bool fromSide, void (*set)(lounge_anim::State&, int)) {
            frame.avatarCount = 8;
            for (int k = 0; k < 8; ++k) {
                lounge_render::Avatar& a = frame.avatars[k];
                a = {};
                a.position = {(float(k) - 3.5f) * 1.15f, 0, -6};
                a.yaw = fromSide ? 1.5708f : 3.6f;
                std::snprintf(a.fighter, sizeof(a.fighter), "%s", code);
                set(a.anim, k);
                a.position.y = -a.anim.floor[lounge_anim::FloorSamples / 2];   // a seated one is on its seat's top
            }
            frame.eye = {0, 1.25f, -13.2f}; frame.target = {0, .95f, -6}; frame.fovDegrees = 42;
            shoot(file);
        };
        row("09_motion_walk", fighterCodes[0], true, [](lounge_anim::State& s, int k) { s.move = 1; s.phase = float(k) / 8; });
        row("10_motion_run", fighterCodes[1], true, [](lounge_anim::State& s, int k) { s.move = 2; s.phase = float(k) / 8; });
        row("11_motion_walk_front", fighterCodes[2], false, [](lounge_anim::State& s, int k) { s.move = 1; s.phase = float(k) / 8; });
        row("12_motion_idle_sit_wave", fighterCodes[0], false, [](lounge_anim::State& s, int k) {
            s.time = float(k) * .9f;
            if (k >= 2 && k < 5) { s.sit = k == 2 ? .5f : 1; for (float& f : s.floor) f = -.45f * s.sit; }   // as on a seat
            if (k >= 5) { s.wave = 1; s.time = float(k) * .12f; }
        });
        // the seat and the stand, three fighters from ahead (25) and from the side (26)
        for (int view = 0; view < 2; ++view) {
            frame.avatarCount = 6;
            for (int k = 0; k < 6; ++k) {
                lounge_render::Avatar& a = frame.avatars[k];
                a = {};
                a.position = {(float(k) - 2.5f) * 1.3f, 0, -6}; a.yaw = view ? 1.5708f : 3.1416f;
                std::snprintf(a.fighter, sizeof(a.fighter), "%s", fighterCodes[k % 3]);
                a.anim.time = 2;
                if (k >= 3) { a.anim.sit = 1; for (float& f : a.anim.floor) f = -.45f; a.position.y = .45f; }
            }
            frame.eye = {0, 1.25f, -13.2f}; frame.target = {0, .95f, -6}; frame.fovDegrees = 38;
            shoot(view ? "26_stand_sit_side" : "25_stand_sit");
        }
        // TTT2_LOUNGE_SHOT_WALK="<metres a second> <frames>": two fighters crossing the courtyard at 30 frames a second,
        // from the side (walk_side_000 ..) and from ahead (walk_front_000 ..), to be joined into a film. Speed 0: they
        // stand for a while, walk, run and stop.
        if (const char* walk = std::getenv("TTT2_LOUNGE_SHOT_WALK")) {
            float speed = 0; int frames = 0;
            if (std::sscanf(walk, "%f %d", &speed, &frames) == 2 && speed >= 0 && frames > 0 && frames < 1000) {
                lounge_anim::State states[2];
                for (int i = 0; i < 60; ++i) for (auto& s : states) lounge_anim::Advance(s, 1 / 30.0f, speed, false, 0);
                const bool tour = speed == 0;
                float x = tour ? -7.0f : -speed * float(frames) / 60;
                for (int i = 0; i < frames; ++i) {
                    if (tour) {
                        const float part = float(i) / float(frames), wanted = part < .22f || part > .82f ? 0 : part < .58f ? lounge_anim::kWalkSpeed : lounge_anim::kRunSpeed;
                        speed += (wanted - speed) * .3f;      // about as the lounge's own movement eases in
                        if (wanted == 0 && speed < .05f) speed = 0;
                    }
                    x += speed / 30;
                    frame.avatarCount = 2;
                    for (int k = 0; k < 2; ++k) {
                        lounge_anim::Advance(states[k], 1 / 30.0f, speed, false, 0);
                        lounge_render::Avatar& a = frame.avatars[k];
                        a = {};
                        a.position = {x + (k ? -.75f : .75f), 0, k ? -5.4f : -6.2f};
                        a.yaw = 1.5708f;
                        std::snprintf(a.fighter, sizeof(a.fighter), "%s", fighterCodes[k]);
                        a.anim = states[k];
                    }
                    char name[32];
                    frame.fovDegrees = 40;
                    frame.eye = {x, 1.2f, -10.4f}; frame.target = {x, .92f, -6};
                    std::snprintf(name, sizeof(name), "walk_side_%03d", i); shoot(name);
                    frame.eye = {x + 4.6f, 1.5f, -7.6f}; frame.target = {x, .92f, -5.9f};
                    std::snprintf(name, sizeof(name), "walk_front_%03d", i); shoot(name);
                }
            }
        }
        // the emotes of the wheel, a page to a picture, each a little way in; TTT2_LOUNGE_SHOT_EMOTE=<n>: that one
        // at eight moments
        static int emotePage = 0, emoteOne = 0;
        for (emotePage = 0; emotePage < lounge_anim::WheelPages; ++emotePage)
            row(emotePage ? "23_emotes_b" : "22_emotes_a", fighterCodes[0], false, [](lounge_anim::State& s, int k) {
                const int emote = 1 + emotePage * lounge_anim::WheelSlices + k;
                if (emote >= lounge_anim::Emotes) return;
                s.wave = 1; s.emote = emote; s.emoteTime = lounge_anim::kEmotes[emote].seconds * .42f; s.time = s.emoteTime;
            });
        if (const char* one = std::getenv("TTT2_LOUNGE_SHOT_EMOTE"); one && std::atoi(one) > 0 && std::atoi(one) < lounge_anim::Emotes) {
            emoteOne = std::atoi(one);
            row("24_emote_moments", fighterCodes[0], false, [](lounge_anim::State& s, int k) {
                s.wave = 1; s.emote = emoteOne; s.emoteTime = lounge_anim::kEmotes[emoteOne].seconds * (float(k) + .5f) / 8; s.time = s.emoteTime;
            });
        }
        // close: a blink, open eyes, the run's fists and the open waving hand; then the hands and the feet
        auto close = [&](const char* file, const char* code, float height, float distance) {
            frame.avatarCount = 4;
            for (int k = 0; k < 4; ++k) {
                lounge_render::Avatar& a = frame.avatars[k];
                a = {};
                a.position = {(float(k) - 1.5f) * .95f, 0, -6};
                a.yaw = k == 2 ? 2.6f : 3.4f;
                std::snprintf(a.fighter, sizeof(a.fighter), "%s", code);
                a.anim.time = k == 0 ? .08f : 1.0f;
                if (k == 2) { a.anim.move = 2; a.anim.phase = .1f; }
                if (k == 3) a.anim.wave = 1;
            }
            // TTT2_LOUNGE_SHOT_CLOSE: another distance in metres, to judge the textures from nearer
            if (const char* nearer = std::getenv("TTT2_LOUNGE_SHOT_CLOSE"); nearer && std::atof(nearer) > .3) distance = float(std::atof(nearer));
            frame.eye = {0, height + .05f, -6 - distance}; frame.target = {0, height, -6}; frame.fovDegrees = 30;
            shoot(file);
        };
        close("13_motion_close_faces", fighterCodes[0], 1.55f, 3.6f);
        close("14_motion_close_hands", fighterCodes[0], 1.0f, 3.6f);
        for (int which = 0; which < 2; ++which) {            // two heads: a blink beside open eyes
            frame.avatarCount = 2;
            for (int k = 0; k < 2; ++k) {
                lounge_render::Avatar& a = frame.avatars[k];
                a = {};
                a.position = {k ? .3f : -.3f, 0, -6};
                a.yaw = 3.3f;
                std::snprintf(a.fighter, sizeof(a.fighter), "%s", fighterCodes[which]);
                a.anim.time = k == 0 ? .08f : 1.0f;
            }
            const float height = which ? 1.6f : 1.68f;
            frame.eye = {0, height, -8.2f}; frame.target = {0, height, -6}; frame.fovDegrees = 14;
            shoot(which ? "16_motion_blink_b" : "15_motion_blink_a");
        }
        frame = keep;
        // the seated fighter at its cabinet, from the side and from the front-left: nothing through the seat or the floor
        {
            const lounge_render::Avatar& seat = frame.avatars[2];
            const lounge_level::Vec3 facing = lounge_level::Forward(seat.yaw), right{facing.z, 0, -facing.x};
            frame.target = seat.position + lounge_level::Vec3{0, .1f, 0} + facing * .3f; frame.fovDegrees = 40;
            frame.eye = seat.position + right * 3.0f + lounge_level::Vec3{0, .5f, 0} + facing * .3f;
            shoot("17_seat_side");
            frame.eye = seat.position + right * -2.2f + facing * -2.2f + lounge_level::Vec3{0, 1.3f, 0};
            shoot("18_seat_behind");
            // on the terrace steps: a walking fighter, its feet on the steps
            lounge_render::Avatar& walker = frame.avatars[1];
            const lounge_render::Avatar before = walker;
            for (int k = 0; k < 2; ++k) {
                walker.position = {k ? .6f : -.6f, 0, 0}; walker.yaw = 0;
                float ground = 0;
                for (float z = -8; z < 14; z += .05f) {      // the first place ahead of the middle where the floor rises
                    float here = 0, ahead = 0;
                    if (lounge_level::GroundHeight(scene.level, walker.position.x, z, 3, here) && lounge_level::GroundHeight(scene.level, walker.position.x, z + .3f, 3, ahead) && ahead > here + .05f) {
                        walker.position.z = z + (k ? .25f : .1f); break;
                    }
                }
                if (lounge_level::GroundHeight(scene.level, walker.position.x, walker.position.z, 3, ground)) walker.position.y = ground;
                walker.anim = {}; walker.anim.move = 1; walker.anim.phase = k ? .52f : .02f;
                floorFor(walker);
                std::fprintf(stderr, "steps walker at %.2f %.2f %.2f floor %.2f %.2f %.2f %.2f %.2f\n", walker.position.x, walker.position.y, walker.position.z,
                    walker.anim.floor[0], walker.anim.floor[1], walker.anim.floor[2], walker.anim.floor[3], walker.anim.floor[4]);
                frame.target = walker.position + lounge_level::Vec3{0, .5f, 0}; frame.fovDegrees = 40;
                frame.eye = walker.position + lounge_level::Vec3{3.2f, .9f, -.4f};
                shoot(k ? "20_steps_left_foot" : "19_steps_right_foot");
            }
            walker = before;
        }
        frame = keep;
    }

    // State restore: bind recognisable state, render, read it back.
    {
        D3D11_RASTERIZER_DESC rd{}; rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = D3D11_CULL_FRONT; rd.ScissorEnable = TRUE;
        D3D11_BLEND_DESC bd{}; bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;
        D3D11_DEPTH_STENCIL_DESC dd{}; dd.StencilEnable = TRUE; dd.StencilReadMask = 0x3C;
        dd.FrontFace.StencilFunc = dd.BackFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
        dd.FrontFace.StencilPassOp = dd.FrontFace.StencilFailOp = dd.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
        dd.BackFace = dd.FrontFace;
        D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_MIRROR; sd.MaxLOD = 1;
        D3D11_BUFFER_DESC cd{}; cd.ByteWidth = 64; cd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        ComPtr<ID3D11RasterizerState> rs; ComPtr<ID3D11BlendState> blend; ComPtr<ID3D11DepthStencilState> depth; ComPtr<ID3D11SamplerState> sampler;
        ComPtr<ID3D11Buffer> cb0, cb1;
        device->CreateRasterizerState(&rd, &rs); device->CreateBlendState(&bd, &blend); device->CreateDepthStencilState(&dd, &depth);
        device->CreateSamplerState(&sd, &sampler); device->CreateBuffer(&cd, nullptr, &cb0); device->CreateBuffer(&cd, nullptr, &cb1);
        const float factor[4] = {.1f, .2f, .3f, .4f};
        const D3D11_VIEWPORT odd{3, 5, 111, 77, .25f, .75f};
        const D3D11_RECT clip{1, 2, 33, 44};
        ID3D11RenderTargetView* mine = rtv.Get();
        ID3D11Buffer* cbs[2] = {cb0.Get(), cb1.Get()};
        ID3D11SamplerState* smp = sampler.Get();
        const UINT stride = 64, offset = 16;
        context->OMSetRenderTargets(1, &mine, nullptr);
        context->RSSetState(rs.Get()); context->RSSetViewports(1, &odd); context->RSSetScissorRects(1, &clip);
        context->OMSetBlendState(blend.Get(), factor, 0x0F0F0F0F); context->OMSetDepthStencilState(depth.Get(), 0x5A);
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP); context->IASetInputLayout(nullptr);
        context->IASetVertexBuffers(0, 1, cbs + 1, &stride, &offset);   // any buffer pointer will do for the comparison
        context->PSSetConstantBuffers(0, 2, cbs); context->VSSetConstantBuffers(0, 2, cbs); context->PSSetSamplers(0, 1, &smp);
        context->VSSetShader(nullptr, nullptr, 0); context->PSSetShader(nullptr, nullptr, 0);
        renderer.Render(frame, rtv.Get(), vp);
        ComPtr<ID3D11RasterizerState> rs2; ComPtr<ID3D11BlendState> blend2; ComPtr<ID3D11DepthStencilState> depth2; ComPtr<ID3D11SamplerState> smp2;
        ComPtr<ID3D11Buffer> ps0, ps1, vs0, vb; ComPtr<ID3D11RenderTargetView> rtv2; ComPtr<ID3D11DepthStencilView> dsv2;
        ComPtr<ID3D11VertexShader> vs; ComPtr<ID3D11PixelShader> ps; ComPtr<ID3D11InputLayout> layout; ComPtr<ID3D11ShaderResourceView> srv;
        float factor2[4]; UINT mask2 = 0, ref2 = 0, count = 1, rects = 1, stride2 = 0, offset2 = 0;
        D3D11_VIEWPORT vp2{}; D3D11_RECT clip2{}; D3D11_PRIMITIVE_TOPOLOGY topology{};
        ID3D11Buffer* got[2] = {};
        context->RSGetState(&rs2); context->RSGetViewports(&count, &vp2); context->RSGetScissorRects(&rects, &clip2);
        context->OMGetBlendState(&blend2, factor2, &mask2); context->OMGetDepthStencilState(&depth2, &ref2);
        context->OMGetRenderTargets(1, &rtv2, &dsv2); context->IAGetPrimitiveTopology(&topology); context->IAGetInputLayout(&layout);
        context->IAGetVertexBuffers(0, 1, &vb, &stride2, &offset2);
        context->PSGetConstantBuffers(0, 2, got); ps0.Attach(got[0]); ps1.Attach(got[1]);
        context->VSGetConstantBuffers(0, 1, &vs0); context->PSGetSamplers(0, 1, &smp2);
        context->VSGetShader(&vs, nullptr, nullptr); context->PSGetShader(&ps, nullptr, nullptr); context->PSGetShaderResources(0, 1, &srv);
        const bool same = rs2 == rs && blend2 == blend && depth2 == depth && smp2 == sampler && ps0 == cb0 && ps1 == cb1 && vs0 == cb0
            && rtv2 == rtv && !dsv2 && !vs && !ps && !layout && !srv && vb == cb1 && stride2 == stride && offset2 == offset
            && std::memcmp(factor, factor2, sizeof(factor)) == 0 && mask2 == 0x0F0F0F0F && ref2 == 0x5A
            && std::memcmp(&vp2, &odd, sizeof(odd)) == 0 && std::memcmp(&clip2, &clip, sizeof(clip)) == 0
            && topology == D3D11_PRIMITIVE_TOPOLOGY_LINESTRIP;
        std::printf("%s device context state restored after Render\n", same ? "ok  " : "FAIL");
        if (!same) ++failures;
    }
    // Resize: other sizes must render, and coming back must too.
    {
        d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_RENDER_TARGET; d.CPUAccessFlags = 0;
        bool ok = true;
        for (const auto& size : {std::pair<uint32_t, uint32_t>{1280, 720}, {2560, 1440}, {640, 1080}, {width, height}}) {
            d.Width = size.first; d.Height = size.second;
            ComPtr<ID3D11Texture2D> t; ComPtr<ID3D11RenderTargetView> v;
            ok = ok && SUCCEEDED(device->CreateTexture2D(&d, nullptr, &t)) && SUCCEEDED(device->CreateRenderTargetView(t.Get(), nullptr, &v));
            const D3D11_VIEWPORT sized{0, 0, float(size.first), float(size.second), 0, 1};
            ok = ok && renderer.Render(frame, v.Get(), sized) && renderer.LastStats().width == size.first && renderer.LastStats().height == size.second;
        }
        std::printf("%s resize 1280x720 -> 2560x1440 -> 640x1080 -> %ux%u\n", ok ? "ok  " : "FAIL", width, height);
        if (!ok) ++failures;
    }
    // Device recreation: shut down, initialise again on the same device, render.
    {
        renderer.Shutdown();
        bool ok = !renderer.Ready() && !renderer.Render(frame, rtv.Get(), vp);
        ok = ok && renderer.Init(device.Get(), context.Get(), error) && renderer.SetScene(scene, images, error) && renderer.Render(frame, rtv.Get(), vp);
        std::printf("%s shutdown and re-initialise\n", ok ? "ok  " : "FAIL");
        if (!ok) ++failures;
    }
    // A short timed run at the output size: what a frame costs once everything is warm.
    {
        float cpu = 0, gpu = 0;
        for (int i = 0; i < 240; ++i) {
            frame.time = shotTime + i / 60.0;
            frame.eye = {std::sin(i * .026f) * 24, 6, std::cos(i * .026f) * -24};
            frame.target = {0, 2, 2};
            renderer.Render(frame, rtv.Get(), vp);
            context->Flush();
            if (i >= 120) { cpu += renderer.LastStats().cpuMs; gpu += renderer.LastStats().gpuMs; }
        }
        const auto& st = renderer.LastStats();
        std::printf("timed %ux%u MSAA %ux on %s: cpu %.3f ms, gpu %.3f ms per frame (120 frames); textures %.1f MB, buffers %.1f MB\n",
            st.width, st.height, st.samples, driver, cpu / 120, gpu / 120, double(st.textureBytes) / 1048576.0, double(st.bufferBytes) / 1048576.0);
    }
    std::printf("%s %d views written, %d failures\n", failures ? "FAIL" : "PASS", written, failures);
    return failures ? 1 : 0;
}
