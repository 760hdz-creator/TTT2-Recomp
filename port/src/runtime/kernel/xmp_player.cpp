// The TEKKEN TUNES player (xmp_player.h). One worker thread owns a private XAudio2 engine (created at
// the first Play) and at most one source voice: it decodes the current file into a ring of 4 buffers
// of 4096 stereo float frames and keeps 3 of them queued (~250 ms at 48 kHz). The guest sees only
// Status(): it re-sends Play when the status drops to 0, which is how a song loops.
// Decoders: dr_wav, dr_mp3, dr_flac and stb_vorbis (third_party/dr_libs; public domain or MIT-0 / MIT),
// compiled into this file.
#define NOMINMAX
#define DR_WAV_IMPLEMENTATION
#define DR_MP3_IMPLEMENTATION
#define DR_FLAC_IMPLEMENTATION
#include "coop_play.h"
#include "dr_wav.h"
#include "dr_mp3.h"
#include "dr_flac.h"
#include "xmp_player.h"
#include <windows.h>
#include <xaudio2.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cwctype>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// stb_vorbis declarations only here; its implementation is included at the end of this file (it
// defines short macros that would leak into the code below).
#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY

namespace {

constexpr uint32_t kFrames = 4096;      // frames per buffer
constexpr uint32_t kRing = 4;           // buffers in the ring
constexpr uint32_t kQueued = 3;         // buffers kept queued; the 4th is the one being filled
constexpr uint32_t kMaxChannels = 8;

std::string Utf8(const std::wstring& w)
{
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

// ---- decoders: Read writes up to `frames` stereo float frames and returns the count; 0 = end -----
struct Decoder
{
    uint32_t rate = 0;
    virtual ~Decoder() = default;
    virtual uint32_t Read(float* out, uint32_t frames) = 0;

protected:
    uint32_t channels = 0;
    std::vector<float> tmp;
    // `n` frames of `channels` interleaved samples in tmp to stereo: mono goes to both sides, more
    // than two channels keep the first two (front left and right in WAV, FLAC and Vorbis order).
    void ToStereo(float* out, uint32_t n) const
    {
        for (uint32_t i = 0; i < n; ++i)
        {
            const float* s = tmp.data() + size_t(i) * channels;
            out[2 * i] = s[0];
            out[2 * i + 1] = channels > 1 ? s[1] : s[0];
        }
    }
    bool Setup(uint32_t ch, uint32_t sampleRate)
    {
        if (ch < 1 || ch > kMaxChannels || sampleRate < XAUDIO2_MIN_SAMPLE_RATE || sampleRate > XAUDIO2_MAX_SAMPLE_RATE) return false;
        channels = ch;
        rate = sampleRate;
        tmp.resize(size_t(kFrames) * ch);
        return true;
    }
};

struct WavDecoder : Decoder
{
    drwav wav{};
    bool open = false;
    bool Open(const std::wstring& path)
    {
        open = drwav_init_file_w(&wav, path.c_str(), nullptr);
        return open && Setup(wav.channels, wav.sampleRate);
    }
    ~WavDecoder() override { if (open) drwav_uninit(&wav); }
    uint32_t Read(float* out, uint32_t frames) override
    {
        const uint32_t n = uint32_t(drwav_read_pcm_frames_f32(&wav, (std::min)(frames, kFrames), tmp.data()));
        ToStereo(out, n);
        return n;
    }
};

struct Mp3Decoder : Decoder
{
    drmp3 mp3{};
    bool open = false;
    bool Open(const std::wstring& path)
    {
        open = drmp3_init_file_w(&mp3, path.c_str(), nullptr);
        return open && Setup(mp3.channels, mp3.sampleRate);
    }
    ~Mp3Decoder() override { if (open) drmp3_uninit(&mp3); }
    uint32_t Read(float* out, uint32_t frames) override
    {
        const uint32_t n = uint32_t(drmp3_read_pcm_frames_f32(&mp3, (std::min)(frames, kFrames), tmp.data()));
        ToStereo(out, n);
        return n;
    }
};

struct FlacDecoder : Decoder
{
    drflac* flac = nullptr;
    bool Open(const std::wstring& path)
    {
        flac = drflac_open_file_w(path.c_str(), nullptr);
        return flac && Setup(flac->channels, flac->sampleRate);
    }
    ~FlacDecoder() override { if (flac) drflac_close(flac); }
    uint32_t Read(float* out, uint32_t frames) override
    {
        const uint32_t n = uint32_t(drflac_read_pcm_frames_f32(flac, (std::min)(frames, kFrames), tmp.data()));
        ToStereo(out, n);
        return n;
    }
};

struct VorbisDecoder : Decoder
{
    stb_vorbis* vorbis = nullptr;
    bool Open(const std::wstring& path)
    {
        // stb_vorbis_open_filename takes a narrow name; _wfopen keeps non-ASCII paths working.
        FILE* f = nullptr;
        if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return false;
        int error = 0;
        vorbis = stb_vorbis_open_file(f, 1, &error, nullptr);   // closes f when freed (or on failure)
        if (!vorbis) return false;
        const stb_vorbis_info info = stb_vorbis_get_info(vorbis);
        return Setup(uint32_t(info.channels), info.sample_rate);
    }
    ~VorbisDecoder() override { if (vorbis) stb_vorbis_close(vorbis); }
    uint32_t Read(float* out, uint32_t frames) override
    {
        // Asked for the file's own channel count: with 2 asked of a mono file stb_vorbis leaves the
        // right side silent.
        const int n = stb_vorbis_get_samples_float_interleaved(vorbis, int(channels), tmp.data(),
                                                               int((std::min)(frames, kFrames) * channels));
        const uint32_t got = n > 0 ? uint32_t(n) : 0;
        ToStereo(out, got);
        return got;
    }
};

// The TTT2_TUNES_STUB songs: 30 s of silence.
struct SilenceDecoder : Decoder
{
    uint32_t left = 30 * 44100;
    SilenceDecoder() { rate = 44100; }
    uint32_t Read(float* out, uint32_t frames) override
    {
        const uint32_t n = (std::min)(frames, left);
        std::fill(out, out + size_t(n) * 2, 0.0f);
        left -= n;
        return n;
    }
};

std::unique_ptr<Decoder> OpenDecoder(const std::wstring& path)
{
    if (path.empty()) return std::make_unique<SilenceDecoder>();
    const size_t dot = path.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? L"" : path.substr(dot);
    for (wchar_t& c : ext) c = wchar_t(std::towlower(c));
    auto open = [&](auto decoder) -> std::unique_ptr<Decoder> {
        if (!decoder->Open(path)) return nullptr;
        return decoder;
    };
    if (ext == L".wav") return open(std::make_unique<WavDecoder>());
    if (ext == L".mp3") return open(std::make_unique<Mp3Decoder>());
    if (ext == L".flac") return open(std::make_unique<FlacDecoder>());
    if (ext == L".ogg") return open(std::make_unique<VorbisDecoder>());
    return nullptr;
}

// ---- the worker -------------------------------------------------------------------------------
std::mutex g_m;
std::condition_variable g_cv;
std::unique_ptr<Decoder> g_next;        // a Play waiting for the worker
bool g_stopRequest = false;
std::atomic<uint32_t> g_status{0};
std::atomic<float> g_volume{1.0f};
std::once_flag g_threadOnce;
std::atomic<bool> g_critical{false};    // the engine reported a critical error (device lost, ...)

// OnCriticalError runs on an XAudio2 thread: it only sets the flag. The worker drops the engine and
// builds a new one at the next Play.
struct EngineCallback : IXAudio2EngineCallback
{
    void STDMETHODCALLTYPE OnProcessingPassStart() noexcept override {}
    void STDMETHODCALLTYPE OnProcessingPassEnd() noexcept override {}
    void STDMETHODCALLTYPE OnCriticalError(HRESULT error) noexcept override
    {
        std::fprintf(stderr, "[xmp] player: XAudio2 critical error hr=%08X\n", unsigned(error));
        g_critical.store(true);
        g_cv.notify_one();
    }
};
EngineCallback g_engineCallback;

void Worker()
{
    IXAudio2* engine = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    const char* silent = std::getenv("TTT2_AUDIO_SILENT");
    const bool useAudio = !(silent && *silent == '1');
    if (!useAudio)
        std::fprintf(stderr, "[xmp] player: TTT2_AUDIO_SILENT=1, no voice (status timing only)\n");
    else if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
        std::fprintf(stderr, "[xmp] player: CoInitializeEx failed\n");
    auto createEngine = [&] {
        HRESULT hr = XAudio2Create(&engine);
        const char* operation = "XAudio2Create";
        if (SUCCEEDED(hr)) { operation = "RegisterForCallbacks"; hr = engine->RegisterForCallbacks(&g_engineCallback); }
        if (SUCCEEDED(hr)) { operation = "CreateMasteringVoice"; hr = engine->CreateMasteringVoice(&master); }
        if (FAILED(hr))
        {
            std::fprintf(stderr, "[xmp] player: %s failed hr=%08X, no voice (status timing only)\n", operation, unsigned(hr));
            if (engine) { engine->Release(); engine = nullptr; }
            master = nullptr;
        }
        else
            std::fprintf(stderr, "[xmp] player: XAudio2 ready (own engine)\n");
    };
    if (useAudio) createEngine();

    std::unique_ptr<Decoder> current;
    IXAudio2SourceVoice* voice = nullptr;
    std::vector<float> ring(size_t(kRing) * kFrames * 2);
    uint32_t ringIndex = 0;
    bool eof = false;
    float applied = -1.0f;
    // Without a voice: frames handed out vs the wall clock since the start.
    uint64_t submitted = 0;
    std::chrono::steady_clock::time_point start{};

    auto release = [&] {
        if (voice) { voice->DestroyVoice(); voice = nullptr; }  // waits for the voice's callbacks
        current.reset();
    };

    for (;;)
    {
        std::unique_ptr<Decoder> next;
        bool command = false;
        {
            std::unique_lock l(g_m);
            auto pending = [] { return g_next || g_stopRequest || g_critical.load(); };
            if (current) g_cv.wait_for(l, std::chrono::milliseconds(10), pending);
            else g_cv.wait(l, pending);                         // idle: sleep until Play or Stop
            if (g_next || g_stopRequest)
            {
                command = true;
                next = std::move(g_next);
                g_stopRequest = false;
            }
        }
        if (g_critical.exchange(false) && engine)
        {
            // The engine is dead: drop it (the mastering voice goes with it). The song ends with
            // status 0 unless a Play is waiting; the game then sends Play, which builds a new engine.
            release();
            if (master) master->DestroyVoice();
            engine->Release();
            engine = nullptr;
            master = nullptr;
            if (!next)
            {
                std::lock_guard l(g_m);
                if (!g_next && !g_stopRequest) g_status.store(0);
            }
        }
        if (command)
        {
            release();
            coop::MusicEnds();
            if (next)
            {
                if (useAudio && !engine) createEngine();
                current = std::move(next);
                eof = false;
                ringIndex = 0;
                submitted = 0;
                applied = -1.0f;
                start = std::chrono::steady_clock::now();
                if (engine)
                {
                    WAVEFORMATEX format{};
                    format.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
                    format.nChannels = 2;
                    format.nSamplesPerSec = current->rate;
                    format.wBitsPerSample = 32;
                    format.nBlockAlign = 8;
                    format.nAvgBytesPerSec = current->rate * 8;
                    const HRESULT hr = engine->CreateSourceVoice(&voice, &format);
                    if (FAILED(hr))
                    {
                        std::fprintf(stderr, "[xmp] player: CreateSourceVoice(%u Hz) failed hr=%08X, timing only\n", current->rate, unsigned(hr));
                        voice = nullptr;
                    }
                }
            }
        }
        if (!current) continue;

        const float volume = coop::Current() == coop::State::Guest ? 0.0f : g_volume.load();   // the friend's game is heard
        if (voice && volume != applied) { voice->SetVolume(volume); applied = volume; }
        coop::MusicPlays(nullptr, 0, 0, volume);

        uint32_t queued = 0;
        uint64_t played = 0;
        if (voice)
        {
            XAUDIO2_VOICE_STATE state{};
            voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            queued = state.BuffersQueued;
        }
        else
        {
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
            played = (std::min)(submitted, uint64_t(seconds * current->rate));
            queued = uint32_t((submitted - played + kFrames - 1) / kFrames);
        }
        while (!eof && queued < kQueued)
        {
            float* buffer = ring.data() + size_t(ringIndex) * kFrames * 2;
            const uint32_t n = current->Read(buffer, kFrames);
            if (!n) { eof = true; break; }
            coop::MusicPlays(buffer, n, current->rate, volume);
            if (voice)
            {
                XAUDIO2_BUFFER b{};
                b.AudioBytes = n * 8;
                b.pAudioData = reinterpret_cast<const BYTE*>(buffer);
                voice->SubmitSourceBuffer(&b);
                if (submitted == 0) voice->Start();
            }
            submitted += n;
            ringIndex = (ringIndex + 1) % kRing;
            ++queued;
        }
        if (eof && queued == 0)
        {
            const double seconds = double(submitted) / current->rate;
            release();
            if (!submitted)
            {
                // Nothing decoded: the status stays 1 until Stop, or the game would send Play (and
                // this file would be opened again) every frame.
                std::fprintf(stderr, "[xmp] player: no audio decoded; silent until Stop\n");
                continue;
            }
            std::lock_guard l(g_m);
            if (!g_next && !g_stopRequest) g_status.store(0);   // a newer Play keeps its 1
            std::fprintf(stderr, "[xmp] player: end of file (%.1f s played)\n", seconds);
        }
    }
}

} // namespace

namespace xmp_player {

bool Play(const std::wstring& path)
{
    std::unique_ptr<Decoder> decoder = OpenDecoder(path);
    if (!decoder)
    {
        std::fprintf(stderr, "[xmp] player: cannot open or decode \"%s\"\n", Utf8(path).c_str());
        return false;
    }
    std::call_once(g_threadOnce, [] { std::thread(Worker).detach(); });
    {
        std::lock_guard l(g_m);
        g_next = std::move(decoder);
        g_stopRequest = false;
        g_status.store(1);
    }
    g_cv.notify_one();
    return true;
}

void Stop()
{
    {
        std::lock_guard l(g_m);
        g_next.reset();
        g_stopRequest = true;
        g_status.store(0);
    }
    g_cv.notify_one();
}

bool CanDecode(const std::wstring& path)
{
    std::unique_ptr<Decoder> decoder = OpenDecoder(path);
    float probe[2 * 64];
    return decoder && decoder->Read(probe, 64) > 0;
}

uint32_t Status() { return g_status.load(); }

void SetVolume(float volume) { g_volume.store(volume); }

} // namespace xmp_player

#undef STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
