// See lounge_video.h.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "lounge_video.h"
#include "lounge_spectate.h"
#include <windows.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mferror.h>
#include <mftransform.h>
#include <codecapi.h>
#include <wmcodecdsp.h>                                   // ICodecAPI too (strmif.h)
#include <wrl/client.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace lounge_video {
namespace {
using Microsoft::WRL::ComPtr;
static_assert(Format{}.width == lounge_spectate::Width && Format{}.height == lounge_spectate::Height && Format{}.fps == lounge_spectate::FramesPerSecond);
size_t Nv12Bytes(const Format& f) { return size_t(f.width) * f.height * 3 / 2; }

// mfplat.dll is loaded by hand: the game must start on a Windows without it.
struct Platform {
    HRESULT (WINAPI* startup)(ULONG, DWORD) = nullptr;
    HRESULT (WINAPI* mediaType)(IMFMediaType**) = nullptr;
    HRESULT (WINAPI* sample)(IMFSample**) = nullptr;
    HRESULT (WINAPI* buffer)(DWORD, IMFMediaBuffer**) = nullptr;
    bool ok = false;
    Platform()
    {
        HMODULE m = LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!m) return;
        startup = reinterpret_cast<decltype(startup)>(GetProcAddress(m, "MFStartup"));
        mediaType = reinterpret_cast<decltype(mediaType)>(GetProcAddress(m, "MFCreateMediaType"));
        sample = reinterpret_cast<decltype(sample)>(GetProcAddress(m, "MFCreateSample"));
        buffer = reinterpret_cast<decltype(buffer)>(GetProcAddress(m, "MFCreateMemoryBuffer"));
        ok = startup && mediaType && sample && buffer && SUCCEEDED(startup(MF_VERSION, MFSTARTUP_LITE));
    }
};
Platform& Mf() { static Platform p; return p; }

bool Why(std::string& error, const char* what, HRESULT hr)
{
    char text[96];
    std::snprintf(text, sizeof(text), "%s (0x%08lX)", what, (unsigned long)hr);
    error = text;
    return false;
}
HRESULT VideoType(ComPtr<IMFMediaType>& type, const GUID& subtype, const Format& f)
{
    HRESULT hr = Mf().mediaType(&type);
    if (SUCCEEDED(hr)) hr = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(hr)) hr = type->SetGUID(MF_MT_SUBTYPE, subtype);
    if (SUCCEEDED(hr)) hr = type->SetUINT64(MF_MT_FRAME_SIZE, uint64_t(f.width) << 32 | uint64_t(f.height));
    if (SUCCEEDED(hr)) hr = type->SetUINT64(MF_MT_FRAME_RATE, uint64_t(f.fps) << 32 | 1);
    if (SUCCEEDED(hr)) hr = type->SetUINT64(MF_MT_PIXEL_ASPECT_RATIO, uint64_t(1) << 32 | 1);
    if (SUCCEEDED(hr)) hr = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    return hr;
}
HRESULT MakeSample(size_t bytes, ComPtr<IMFSample>& sample, ComPtr<IMFMediaBuffer>& buffer)
{
    HRESULT hr = Mf().buffer(DWORD(bytes), &buffer);
    if (SUCCEEDED(hr)) hr = Mf().sample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer.Get());
    return hr;
}
void SetCodec(IMFTransform* mft, const GUID& what, uint32_t value, bool boolean = false)
{
    ComPtr<ICodecAPI> api;
    if (FAILED(mft->QueryInterface(IID_PPV_ARGS(&api)))) return;
    VARIANT v{};
    if (boolean) { v.vt = VT_BOOL; v.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE; }
    else { v.vt = VT_UI4; v.ulVal = value; }
    api->SetValue(&what, &v);                             // one a Windows version does not know is left as it is
}
// One output of the transform into `bytes`. S_OK, MF_E_TRANSFORM_NEED_MORE_INPUT, MF_E_TRANSFORM_STREAM_CHANGE or an error.
HRESULT Pull(IMFTransform* mft, std::vector<uint8_t>& bytes, bool& key, const Format& f)
{
    MFT_OUTPUT_STREAM_INFO info{};
    HRESULT hr = mft->GetOutputStreamInfo(0, &info);
    if (FAILED(hr)) return hr;
    ComPtr<IMFSample> sample;
    ComPtr<IMFMediaBuffer> buffer;
    const bool own = !(info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES));
    if (own && FAILED(hr = MakeSample((std::max)(info.cbSize, DWORD(Nv12Bytes(f))), sample, buffer))) return hr;
    MFT_OUTPUT_DATA_BUFFER out{};
    out.pSample = sample.Get();
    DWORD status = 0;
    hr = mft->ProcessOutput(0, 1, &out, &status);
    if (out.pEvents) out.pEvents->Release();
    if (!own && out.pSample) sample.Attach(out.pSample);
    if (FAILED(hr)) return hr;
    if (!sample) return E_UNEXPECTED;
    UINT32 clean = 0;
    key = SUCCEEDED(sample->GetUINT32(MFSampleExtension_CleanPoint, &clean)) && clean;
    buffer.Reset();
    if (FAILED(hr = sample->ConvertToContiguousBuffer(&buffer))) return hr;
    BYTE* p = nullptr;
    DWORD n = 0;
    if (FAILED(hr = buffer->Lock(&p, nullptr, &n))) return hr;
    bytes.assign(p, p + n);
    buffer->Unlock();
    return S_OK;
}
uint8_t Byte(int v) { return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); }
// BT.601, studio range, both ways.
void ToNv12(const uint32_t* s, uint8_t* d, const Format& f)
{
    const int W = f.width, H = f.height;
    uint8_t* uv = d + size_t(W) * H;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
        {
            const uint32_t p = s[y * W + x];
            d[y * W + x] = uint8_t(((66 * int(p >> 16 & 255) + 129 * int(p >> 8 & 255) + 25 * int(p & 255) + 128) >> 8) + 16);
        }
    for (int y = 0; y < H; y += 2)
        for (int x = 0; x < W; x += 2)
        {
            int r = 0, g = 0, b = 0;
            for (const uint32_t p : { s[y * W + x], s[y * W + x + 1], s[(y + 1) * W + x], s[(y + 1) * W + x + 1] })
            { r += p >> 16 & 255; g += p >> 8 & 255; b += p & 255; }
            uint8_t* o = uv + y / 2 * W + x;
            o[0] = Byte(((-38 * r - 74 * g + 112 * b + 512) >> 10) + 128);
            o[1] = Byte(((112 * r - 94 * g - 18 * b + 512) >> 10) + 128);
        }
}
void FromNv12(const uint8_t* s, int stride, int rows, std::vector<uint32_t>& out, const Format& f)
{
    const int W = f.width, H = f.height;
    out.resize(size_t(W) * H);
    const uint8_t* uv = s + size_t(stride) * rows;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
        {
            const int c = 298 * (s[y * stride + x] - 16) + 128;
            const uint8_t* q = uv + y / 2 * stride + (x & ~1);
            const int u = q[0] - 128, v = q[1] - 128;
            out[size_t(y) * W + x] = 0xFF000000u | uint32_t(Byte((c + 409 * v) >> 8)) << 16 |
                                     uint32_t(Byte((c - 100 * u - 208 * v) >> 8)) << 8 | Byte((c + 516 * u) >> 8);
        }
}
} // namespace

// ---- encoder
struct Encoder::Impl { ComPtr<IMFTransform> mft; };
Encoder::Encoder(Format format) : format_(format) {}
Encoder::~Encoder() = default;
bool Encoder::Open(std::string& error)
{
    impl_.reset();
    if (!Mf().ok) { error = "Media Foundation is not on this Windows"; return false; }
    auto i = std::make_unique<Impl>();
    HRESULT hr = CoCreateInstance(CLSID_CMSH264EncoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&i->mft));
    if (FAILED(hr)) return Why(error, "no H.264 encoder", hr);
    SetCodec(i->mft.Get(), CODECAPI_AVLowLatencyMode, 1, true);
    SetCodec(i->mft.Get(), CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
    SetCodec(i->mft.Get(), CODECAPI_AVEncCommonMeanBitRate, format_.bitrate);
    SetCodec(i->mft.Get(), CODECAPI_AVEncMPVGOPSize, format_.keyEvery);
    ComPtr<IMFMediaType> out, in;
    hr = VideoType(out, MFVideoFormat_H264, format_);
    if (SUCCEEDED(hr)) hr = out->SetUINT32(MF_MT_AVG_BITRATE, format_.bitrate);
    if (SUCCEEDED(hr)) hr = out->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Base);
    if (SUCCEEDED(hr)) hr = i->mft->SetOutputType(0, out.Get(), 0);
    if (FAILED(hr)) return Why(error, "the H.264 encoder's output", hr);
    hr = VideoType(in, MFVideoFormat_NV12, format_);
    if (SUCCEEDED(hr)) hr = i->mft->SetInputType(0, in.Get(), 0);
    if (FAILED(hr)) return Why(error, "the H.264 encoder's input", hr);
    i->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    i->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    impl_ = std::move(i);
    return true;
}
void Encoder::SetBitrate(int bitrate)
{
    format_.bitrate = bitrate;
    if (impl_) SetCodec(impl_->mft.Get(), CODECAPI_AVEncCommonMeanBitRate, uint32_t(bitrate));
}
bool Encoder::Encode(const uint32_t* bgra, int64_t timeMs, bool key, std::vector<uint8_t>& out, bool& isKey)
{
    out.clear();
    isKey = false;
    if (!impl_) return false;
    if (key) SetCodec(impl_->mft.Get(), CODECAPI_AVEncVideoForceKeyFrame, 1);
    ComPtr<IMFSample> sample;                             // a new one each frame: the encoder may keep the last
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(MakeSample(Nv12Bytes(format_), sample, buffer))) return false;
    BYTE* p = nullptr;
    if (FAILED(buffer->Lock(&p, nullptr, nullptr))) return false;
    ToNv12(bgra, p, format_);
    buffer->Unlock();
    buffer->SetCurrentLength(DWORD(Nv12Bytes(format_)));
    sample->SetSampleTime(timeMs * 10000);
    sample->SetSampleDuration(10000000 / format_.fps);
    if (FAILED(impl_->mft->ProcessInput(0, sample.Get(), 0))) return false;
    std::vector<uint8_t> part;
    for (;;)
    {
        bool clean = false;
        const HRESULT hr = Pull(impl_->mft.Get(), part, clean, format_);
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return true;
        if (FAILED(hr)) return false;
        isKey |= clean;
        out.insert(out.end(), part.begin(), part.end());
    }
}

// ---- decoder
struct Decoder::Impl {
    ComPtr<IMFTransform> mft;
    Format format;
    int stride = 0, rows = 0;
    int64_t time = 0;
    HRESULT ChooseOutput()
    {
        for (DWORD k = 0;; ++k)
        {
            ComPtr<IMFMediaType> type;
            HRESULT hr = mft->GetOutputAvailableType(0, k, &type);
            if (FAILED(hr)) return hr;
            GUID subtype{};
            type->GetGUID(MF_MT_SUBTYPE, &subtype);
            if (subtype != MFVideoFormat_NV12) continue;
            UINT64 size = 0;
            if (FAILED(hr = type->GetUINT64(MF_MT_FRAME_SIZE, &size))) return hr;
            stride = int(size >> 32); rows = int(size & 0xFFFFFFFF);
            UINT32 given = 0;
            if (SUCCEEDED(type->GetUINT32(MF_MT_DEFAULT_STRIDE, &given)) && int(given) >= stride) stride = int(given);
            // only this video's own size: anything else did not come from Encoder
            if (stride < format.width || rows < format.height || stride > 4096 || rows > 4096) return E_INVALIDARG;
            return mft->SetOutputType(0, type.Get(), 0);
        }
    }
};
Decoder::Decoder(Format format) : format_(format) {}
Decoder::~Decoder() = default;
bool Decoder::Open(std::string& error)
{
    impl_.reset();
    if (!Mf().ok) { error = "Media Foundation is not on this Windows"; return false; }
    auto i = std::make_unique<Impl>();
    i->format = format_;
    HRESULT hr = CoCreateInstance(CLSID_CMSH264DecoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&i->mft));
    if (FAILED(hr)) return Why(error, "no H.264 decoder", hr);
    ComPtr<IMFAttributes> attributes;
    if (SUCCEEDED(i->mft->GetAttributes(&attributes))) attributes->SetUINT32(CODECAPI_AVLowLatencyMode, 1);
    ComPtr<IMFMediaType> in;
    hr = VideoType(in, MFVideoFormat_H264, format_);
    if (SUCCEEDED(hr)) hr = i->mft->SetInputType(0, in.Get(), 0);
    if (FAILED(hr)) return Why(error, "the H.264 decoder's input", hr);
    if (FAILED(hr = i->ChooseOutput())) return Why(error, "the H.264 decoder's output", hr);
    i->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    i->mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
    impl_ = std::move(i);
    return true;
}
bool Decoder::Decode(const uint8_t* data, size_t size, std::vector<uint32_t>& bgra)
{
    if (!impl_ || !size) return false;
    ComPtr<IMFSample> sample;
    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(MakeSample(size, sample, buffer))) return false;
    BYTE* p = nullptr;
    if (FAILED(buffer->Lock(&p, nullptr, nullptr))) return false;
    std::memcpy(p, data, size);
    buffer->Unlock();
    buffer->SetCurrentLength(DWORD(size));
    impl_->time += 10000000 / format_.fps;
    sample->SetSampleTime(impl_->time);
    sample->SetSampleDuration(10000000 / format_.fps);
    if (FAILED(impl_->mft->ProcessInput(0, sample.Get(), 0))) return false;
    bool got = false;
    std::vector<uint8_t> raw;
    for (int rounds = 0; rounds < 16; ++rounds)
    {
        bool key = false;
        const HRESULT hr = Pull(impl_->mft.Get(), raw, key, format_);
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) { if (FAILED(impl_->ChooseOutput())) return false; continue; }
        if (FAILED(hr)) break;                            // more input wanted, or a broken frame
        if (raw.size() < size_t(impl_->stride) * impl_->rows * 3 / 2) continue;
        FromNv12(raw.data(), impl_->stride, impl_->rows, bgra, format_);
        got = true;
    }
    return got;
}
} // namespace lounge_video
#endif
