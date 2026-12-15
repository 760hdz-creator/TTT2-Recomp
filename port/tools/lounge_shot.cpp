// Offscreen lounge renderer: loads a level GLB with the game's own loader and renderer, draws each CAM_ view into an
// off-screen texture and writes PNGs. No window, no swap chain, no screen capture. It also checks that Render() leaves
// the device context's state as it found it, and prints the renderer's own metrics.
//
// lounge_shot <level.glb> <output folder> [width height]
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "lounge_assets.cpp"
#include "lounge_render_d3d11.cpp"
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
    std::snprintf(frame.screen[0], lounge_render::LineLength, "NO ACTIVE MATCH");
    std::snprintf(frame.screen[1], lounge_render::LineLength, "20 CABINETS OPEN");
    std::snprintf(frame.devLine[0], sizeof(frame.devLine[0]), "UPDATE n/a (offscreen tool)");
    std::snprintf(frame.devLine[1], sizeof(frame.devLine[1]), "NET n/a (offscreen tool)");

    const D3D11_VIEWPORT vp{0, 0, float(width), float(height), 0, 1};
    const std::string out = argv[2];
    const char* order[] = {"top_down", "spawn_view", "center_courtyard", "cabinet_view", "featured_screen", "aerial_overview"};
    int failures = 0, written = 0;
    auto shoot = [&](const std::string& file) {
        for (int i = 0; i < 6; ++i) { frame.time = i / 60.0; renderer.Render(frame, rtv.Get(), vp); context->Flush(); }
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
            frame.time = i / 60.0;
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
