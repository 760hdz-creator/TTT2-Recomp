// lounge_video.h on Linux: H.264 through openh264 (BSD, built by tools/build_linux.sh). The Windows build's frames and
// these are for each other: same colours (BT.601, studio range), one frame in and one frame out.
#include "lounge_video.h"
#include <wels/codec_api.h>
#include <algorithm>
#include <cstring>

namespace lounge_video {
namespace {
uint8_t Byte(int v) { return uint8_t(v < 0 ? 0 : v > 255 ? 255 : v); }
}

struct Encoder::Impl {
    ISVCEncoder* encoder = nullptr;
    std::vector<uint8_t> yuv;
    bool first = true;
    ~Impl() { if (encoder) { encoder->Uninitialize(); WelsDestroySVCEncoder(encoder); } }
};
Encoder::Encoder(Format format) : format_(format) {}
Encoder::~Encoder() = default;
bool Encoder::Open(std::string& error)
{
    impl_.reset();
    auto i = std::make_unique<Impl>();
    if (WelsCreateSVCEncoder(&i->encoder) || !i->encoder) { error = "the H.264 encoder did not open"; return false; }
    SEncParamExt p;
    i->encoder->GetDefaultParams(&p);
    p.iUsageType = CAMERA_VIDEO_REAL_TIME;
    p.iPicWidth = format_.width;
    p.iPicHeight = format_.height;
    p.fMaxFrameRate = float(format_.fps);
    p.iTargetBitrate = format_.bitrate;
    p.iMaxBitrate = UNSPECIFIED_BIT_RATE;
    p.iRCMode = RC_BITRATE_MODE;
    p.uiIntraPeriod = unsigned(format_.keyEvery);
    p.iComplexityMode = LOW_COMPLEXITY;
    p.iEntropyCodingModeFlag = 0;
    p.eSpsPpsIdStrategy = CONSTANT_ID;
    p.bEnableFrameSkip = false;                           // every picture in is one out
    p.bEnableSceneChangeDetect = false;                   // whole pictures only when asked for
    p.bEnableBackgroundDetection = false;
    p.iMultipleThreadIdc = 4;
    p.iTemporalLayerNum = p.iSpatialLayerNum = 1;
    SSpatialLayerConfig& l = p.sSpatialLayers[0];
    l.iVideoWidth = format_.width;
    l.iVideoHeight = format_.height;
    l.fFrameRate = p.fMaxFrameRate;
    l.iSpatialBitrate = format_.bitrate;
    l.iMaxSpatialBitrate = UNSPECIFIED_BIT_RATE;
    l.uiProfileIdc = PRO_BASELINE;                      // with Main its own decoder is a picture late (it waits for reordered ones)
    l.sSliceArgument.uiSliceMode = SM_FIXEDSLCNUM_SLICE;
    l.sSliceArgument.uiSliceNum = 4;
    if (i->encoder->InitializeExt(&p)) { error = "the H.264 encoder did not take the picture's size"; return false; }
    int quiet = WELS_LOG_QUIET;
    i->encoder->SetOption(ENCODER_OPTION_TRACE_LEVEL, &quiet);
    impl_ = std::move(i);
    return true;
}
void Encoder::SetBitrate(int bitrate)
{
    format_.bitrate = bitrate;
    SBitrateInfo b{ SPATIAL_LAYER_ALL, bitrate };
    if (impl_) impl_->encoder->SetOption(ENCODER_OPTION_BITRATE, &b);
}
bool Encoder::Encode(const uint32_t* bgra, int64_t timeMs, bool key, std::vector<uint8_t>& out, bool& isKey)
{
    out.clear();
    isKey = false;
    if (!impl_) return false;
    const int W = format_.width, H = format_.height;
    std::vector<uint8_t>& yuv = impl_->yuv;
    yuv.resize(size_t(W) * H * 3 / 2);
    uint8_t* u = &yuv[size_t(W) * H];
    uint8_t* v = u + size_t(W) * H / 4;
    for (size_t i = 0; i < size_t(W) * H; ++i)
        yuv[i] = uint8_t(((66 * int(bgra[i] >> 16 & 255) + 129 * int(bgra[i] >> 8 & 255) + 25 * int(bgra[i] & 255) + 128) >> 8) + 16);
    for (int y = 0; y < H; y += 2)
        for (int x = 0; x < W; x += 2)
        {
            int r = 0, g = 0, b = 0;
            for (const uint32_t p : { bgra[y * W + x], bgra[y * W + x + 1], bgra[(y + 1) * W + x], bgra[(y + 1) * W + x + 1] })
            { r += p >> 16 & 255; g += p >> 8 & 255; b += p & 255; }
            u[y / 2 * (W / 2) + x / 2] = Byte(((-38 * r - 74 * g + 112 * b + 512) >> 10) + 128);
            v[y / 2 * (W / 2) + x / 2] = Byte(((112 * r - 94 * g - 18 * b + 512) >> 10) + 128);
        }
    if (key && !impl_->first) impl_->encoder->ForceIntraFrame(true);
    impl_->first = false;
    SSourcePicture s{};
    s.iColorFormat = videoFormatI420;
    s.iPicWidth = W;
    s.iPicHeight = H;
    s.iStride[0] = W;
    s.iStride[1] = s.iStride[2] = W / 2;
    s.pData[0] = yuv.data();
    s.pData[1] = u;
    s.pData[2] = v;
    s.uiTimeStamp = timeMs;
    SFrameBSInfo info{};
    if (impl_->encoder->EncodeFrame(&s, &info)) return false;
    isKey = info.eFrameType == videoFrameTypeIDR;
    for (int n = 0; n < info.iLayerNum; ++n)
    {
        const SLayerBSInfo& l = info.sLayerInfo[n];
        size_t size = 0;
        for (int k = 0; k < l.iNalCount; ++k) size += size_t(l.pNalLengthInByte[k]);
        out.insert(out.end(), l.pBsBuf, l.pBsBuf + size);
    }
    return true;
}

struct Decoder::Impl {
    ISVCDecoder* decoder = nullptr;
    ~Impl() { if (decoder) { decoder->Uninitialize(); WelsDestroyDecoder(decoder); } }
};
Decoder::Decoder(Format format) : format_(format) {}
Decoder::~Decoder() = default;
bool Decoder::Open(std::string& error)
{
    impl_.reset();
    auto i = std::make_unique<Impl>();
    if (WelsCreateDecoder(&i->decoder) || !i->decoder) { error = "the H.264 decoder did not open"; return false; }
    SDecodingParam p{};
    p.eEcActiveIdc = ERROR_CON_DISABLE;
    p.sVideoProperty.eVideoBsType = VIDEO_BITSTREAM_AVC;
    if (i->decoder->Initialize(&p)) { error = "the H.264 decoder did not start"; return false; }
    int quiet = WELS_LOG_QUIET;
    i->decoder->SetOption(DECODER_OPTION_TRACE_LEVEL, &quiet);
    impl_ = std::move(i);
    return true;
}
bool Decoder::Decode(const uint8_t* data, size_t size, std::vector<uint32_t>& bgra)
{
    if (!impl_ || !size) return false;
    uint8_t* plane[3] = {};
    SBufferInfo info{};
    if (impl_->decoder->DecodeFrameNoDelay(data, int(size), plane, &info) != dsErrorFree || info.iBufferStatus != 1) return false;
    const SSysMEMBuffer& b = info.UsrData.sSystemBuffer;
    const int W = format_.width, H = format_.height;
    if (b.iWidth != W || b.iHeight != H) return false;    // only this video's own size: anything else did not come from Encoder
    bgra.resize(size_t(W) * H);
    for (int y = 0; y < H; ++y)
    {
        const uint8_t* l = plane[0] + size_t(y) * b.iStride[0];
        const uint8_t* us = plane[1] + size_t(y / 2) * b.iStride[1];
        const uint8_t* vs = plane[2] + size_t(y / 2) * b.iStride[1];
        for (int x = 0; x < W; ++x)
        {
            const int c = 298 * (l[x] - 16) + 128, u = us[x / 2] - 128, v = vs[x / 2] - 128;
            bgra[size_t(y) * W + x] = 0xFF000000u | uint32_t(Byte((c + 409 * v) >> 8)) << 16 | uint32_t(Byte((c - 100 * u - 208 * v) >> 8)) << 8 |
                                      Byte((c + 516 * u) >> 8);
        }
    }
    return true;
}
} // namespace lounge_video
