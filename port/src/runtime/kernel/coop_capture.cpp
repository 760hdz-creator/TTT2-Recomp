// The host's pictures for a friend's PAIR PLAY (coop_play.h), read from the GPU on a thread and a device of their own.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>
#include "coop_play.h"
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace coop {
namespace {
using Microsoft::WRL::ComPtr;

struct Reader
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> read;
    struct Slot { ComPtr<ID3D11Texture2D> tex; ComPtr<IDXGIKeyedMutex> mutex; };
    std::vector<Slot> slots;
    struct Drawn { int slot; uint32_t padSeq; int64_t at; };
    std::mutex m;
    std::condition_variable wake;
    std::deque<Drawn> drawn;

    void Run()
    {
        for (;;)
        {
            Drawn d;
            {
                std::unique_lock l(m);
                wake.wait(l, [this] { return !drawn.empty(); });
                d = drawn.front();
                drawn.pop_front();
            }
            Slot& s = slots[size_t(d.slot)];
            if (s.mutex->AcquireSync(1, 1000) != S_OK) { std::fprintf(stderr, "[coop] a picture never came from the GPU\n"); continue; }
            context->CopyResource(read.Get(), s.tex.Get());
            s.mutex->ReleaseSync(0);
            D3D11_MAPPED_SUBRESOURCE map{};
            if (FAILED(context->Map(read.Get(), 0, D3D11_MAP_READ, 0, &map))) continue;     // waits for the GPU: only this thread
            Captured(static_cast<const uint8_t*>(map.pData), map.RowPitch, d.padSeq, d.at);
            context->Unmap(read.Get(), 0);
        }
    }
};
Reader* g_reader = nullptr;                               // the presenter's thread; it stays for the game's life

} // namespace

bool CaptureOpen(IDXGIAdapter* adapter, void* const* shared, int count)
{
    auto r = std::make_unique<Reader>();
    HRESULT hr = D3D11CreateDevice(adapter, D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr, 0, D3D11_SDK_VERSION,
                                   &r->device, nullptr, &r->context);
    for (int i = 0; i < count && SUCCEEDED(hr); ++i)
    {
        Reader::Slot s;
        hr = r->device->OpenSharedResource(shared[i], IID_PPV_ARGS(&s.tex));
        if (SUCCEEDED(hr)) hr = s.tex.As(&s.mutex);
        r->slots.push_back(s);
    }
    if (SUCCEEDED(hr))
    {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = Width; d.Height = Height; d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        hr = r->device->CreateTexture2D(&d, nullptr, &r->read);
    }
    if (FAILED(hr)) { std::fprintf(stderr, "[coop] no picture reader (%08X)\n", unsigned(hr)); return false; }
    g_reader = r.release();
    std::thread([reader = g_reader] { reader->Run(); }).detach();
    return true;
}
void CaptureDrawn(int slot)
{
    const int64_t at = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    { std::lock_guard l(g_reader->m); g_reader->drawn.push_back({ slot, PadHeard(), at }); }
    g_reader->wake.notify_one();
}

} // namespace coop
