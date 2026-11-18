// Linux: the XAudio2 subset (linux/include/xaudio2.h) on SDL3 audio streams.
//
// The mastering voice opens the default playback device. Each source voice is an SDL_AudioStream
// (its format in, the device's out: SDL converts rate and channel layout) bound to that device.
// The device thread's get-callback moves queued XAUDIO2_BUFFERs into the stream as it needs data
// - one pass, like an XAudio2 processing pass: OnVoiceProcessingPassStart(bytes still missing),
// OnBufferStart, OnBufferEnd once a buffer's samples are copied, OnStreamEnd on an end-of-stream
// buffer. A stopped voice gives the device nothing (silence).
#include <xaudio2.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <deque>
#include <mutex>

namespace {
struct Engine;

struct SourceVoice final : IXAudio2SourceVoice
{
    Engine* engine = nullptr;
    SDL_AudioStream* stream = nullptr;
    IXAudio2VoiceCallback* callback = nullptr;
    SDL_AudioSpec spec{};
    UINT32 blockAlign = 1;
    std::mutex m;                       // queue, flags
    std::deque<XAUDIO2_BUFFER> queue;
    size_t offset = 0;                  // bytes of queue.front() already in the stream
    bool started = false;
    UINT64 samplesPlayed = 0;
    float volume = 1.0f, ratio = 1.0f;

    static void SDLCALL Pull(void* self, SDL_AudioStream* stream, int additional, int)
    {
        static_cast<SourceVoice*>(self)->Feed(stream, additional);
    }
    void Feed(SDL_AudioStream* s, int needed)
    {
        // `needed` is in the stream's input format (SDL asks for source bytes).
        std::unique_lock l(m);
        if (!started) return;
        size_t queuedBytes = 0;
        for (size_t i = 0; i < queue.size(); ++i) queuedBytes += queue[i].AudioBytes - (i ? 0 : offset);
        if (callback)
        {
            const UINT32 missing = needed > 0 && size_t(needed) > queuedBytes ? UINT32(size_t(needed) - queuedBytes) : 0;
            l.unlock();
            callback->OnVoiceProcessingPassStart(missing);
            l.lock();
        }
        while (needed > 0 && !queue.empty())
        {
            XAUDIO2_BUFFER b = queue.front();
            if (offset == 0 && callback)
            {
                l.unlock();
                callback->OnBufferStart(b.pContext);
                l.lock();
                // Flushed or replaced meanwhile (FlushSourceBuffers): start over with what is queued now.
                if (queue.empty() || queue.front().pContext != b.pContext || queue.front().pAudioData != b.pAudioData ||
                    offset != 0)
                    continue;
            }
            const size_t left = b.AudioBytes - offset;
            const size_t take = std::min(left, size_t(needed));
            SDL_PutAudioStreamData(s, b.pAudioData + offset, int(take));
            offset += take;
            needed -= int(take);
            samplesPlayed += take / blockAlign;
            if (offset >= b.AudioBytes)
            {
                queue.pop_front();
                offset = 0;
                if (callback)
                {
                    l.unlock();
                    callback->OnBufferEnd(b.pContext);
                    if (b.Flags & XAUDIO2_END_OF_STREAM) callback->OnStreamEnd();
                    l.lock();
                }
            }
        }
        if (callback) { l.unlock(); callback->OnVoiceProcessingPassEnd(); }
    }

    void GetVoiceDetails(XAUDIO2_VOICE_DETAILS* d) override
    {
        *d = {};
        d->InputChannels = UINT32(spec.channels);
        d->InputSampleRate = UINT32(spec.freq);
    }
    HRESULT SetVolume(float v, UINT32) override { volume = v; if (stream) SDL_SetAudioStreamGain(stream, v); return S_OK; }
    void GetVolume(float* v) override { *v = volume; }
    void DestroyVoice() override;
    HRESULT Start(UINT32, UINT32) override { std::lock_guard l(m); started = true; return S_OK; }
    HRESULT Stop(UINT32, UINT32) override { std::lock_guard l(m); started = false; return S_OK; }
    HRESULT SubmitSourceBuffer(const XAUDIO2_BUFFER* b, const void*) override
    {
        if (!b || !b->pAudioData || !b->AudioBytes) return E_INVALIDARG;
        XAUDIO2_BUFFER copy = *b;
        // PlayBegin / PlayLength (in samples) select part of the buffer.
        if (copy.PlayBegin || copy.PlayLength)
        {
            const UINT32 begin = copy.PlayBegin * blockAlign;
            const UINT32 length = copy.PlayLength ? copy.PlayLength * blockAlign : copy.AudioBytes - begin;
            if (begin >= copy.AudioBytes) return E_INVALIDARG;
            copy.pAudioData += begin;
            copy.AudioBytes = std::min(length, copy.AudioBytes - begin);
        }
        std::lock_guard l(m);
        queue.push_back(copy);
        return S_OK;
    }
    HRESULT FlushSourceBuffers() override
    {
        std::deque<XAUDIO2_BUFFER> dropped;
        {
            std::lock_guard l(m);
            // The buffer partly in the stream stays (as XAudio2 keeps the playing buffer).
            if (!queue.empty() && offset) { dropped.assign(queue.begin() + 1, queue.end()); queue.resize(1); }
            else { dropped.swap(queue); offset = 0; }
        }
        if (callback) for (const auto& b : dropped) callback->OnBufferEnd(b.pContext);
        return S_OK;
    }
    HRESULT Discontinuity() override { return S_OK; }
    void GetState(XAUDIO2_VOICE_STATE* s, UINT32 flags) override
    {
        std::lock_guard l(m);
        s->pCurrentBufferContext = queue.empty() ? nullptr : queue.front().pContext;
        s->BuffersQueued = UINT32(queue.size());
        s->SamplesPlayed = (flags & XAUDIO2_VOICE_NOSAMPLESPLAYED) ? 0 : samplesPlayed;
    }
    HRESULT SetFrequencyRatio(float r, UINT32) override
    {
        ratio = r;
        if (stream) SDL_SetAudioStreamFrequencyRatio(stream, std::clamp(r, 0.01f, 100.0f));
        return S_OK;
    }
    void GetFrequencyRatio(float* r) override { *r = ratio; }
};

struct MasteringVoice final : IXAudio2MasteringVoice
{
    Engine* engine = nullptr;
    void GetVoiceDetails(XAUDIO2_VOICE_DETAILS* d) override;
    HRESULT SetVolume(float, UINT32) override { return S_OK; }
    void GetVolume(float* v) override { *v = 1.0f; }
    void DestroyVoice() override;
    HRESULT GetChannelMask(DWORD* mask) override;
};

struct Engine final : IXAudio2
{
    std::atomic<ULONG> refs{ 1 };
    SDL_AudioDeviceID device = 0;
    SDL_AudioSpec deviceSpec{};
    MasteringVoice master;
    bool haveMaster = false;
    IXAudio2EngineCallback* events = nullptr;

    ~Engine()
    {
        if (device) SDL_CloseAudioDevice(device);
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
    }
    ULONG AddRef() override { return ++refs; }
    ULONG Release() override { const ULONG r = --refs; if (!r) delete this; return r; }
    HRESULT RegisterForCallbacks(IXAudio2EngineCallback* c) override { events = c; return S_OK; }
    void UnregisterForCallbacks(IXAudio2EngineCallback* c) override { if (events == c) events = nullptr; }
    HRESULT StartEngine() override { return S_OK; }
    void StopEngine() override {}
    void GetPerformanceData(XAUDIO2_PERFORMANCE_DATA* d) override { *d = {}; }
    HRESULT CreateMasteringVoice(IXAudio2MasteringVoice** voice, UINT32, UINT32, UINT32, const wchar_t*, const void*, int) override
    {
        if (!device)
        {
            device = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr);
            if (!device)
            {
                std::fprintf(stderr, "[audio] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
                return E_FAIL;
            }
            int frames = 0;
            SDL_GetAudioDeviceFormat(device, &deviceSpec, &frames);
            std::fprintf(stderr, "[audio] SDL output \"%s\" (%s): %d channels at %d Hz, %d-frame buffer\n",
                         SDL_GetAudioDeviceName(device) ? SDL_GetAudioDeviceName(device) : "default",
                         SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?", deviceSpec.channels,
                         deviceSpec.freq, frames);
        }
        master.engine = this;
        haveMaster = true;
        *voice = &master;
        return S_OK;
    }
    HRESULT CreateSourceVoice(IXAudio2SourceVoice** out, const WAVEFORMATEX* f, UINT32, float, IXAudio2VoiceCallback* callback,
                              const void*, const void*) override
    {
        if (!out || !f || !device) return E_INVALIDARG;
        SDL_AudioSpec spec{};
        spec.channels = f->nChannels;
        spec.freq = int(f->nSamplesPerSec);
        WORD tag = f->wFormatTag;
        if (tag == WAVE_FORMAT_EXTENSIBLE && f->cbSize >= 22)
            tag = WORD(reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(f)->SubFormat.Data1);
        if (tag == WAVE_FORMAT_IEEE_FLOAT && f->wBitsPerSample == 32) spec.format = SDL_AUDIO_F32;
        else if (tag == WAVE_FORMAT_PCM && f->wBitsPerSample == 16) spec.format = SDL_AUDIO_S16;
        else if (tag == WAVE_FORMAT_PCM && f->wBitsPerSample == 8) spec.format = SDL_AUDIO_U8;
        else if (tag == WAVE_FORMAT_PCM && f->wBitsPerSample == 32) spec.format = SDL_AUDIO_S32;
        else return E_INVALIDARG;
        auto* v = new SourceVoice();
        v->engine = this;
        v->spec = spec;
        v->blockAlign = std::max<UINT32>(1, f->nBlockAlign);
        v->callback = callback;
        v->stream = SDL_CreateAudioStream(&spec, &deviceSpec);
        if (!v->stream) { std::fprintf(stderr, "[audio] SDL_CreateAudioStream: %s\n", SDL_GetError()); delete v; return E_FAIL; }
        SDL_SetAudioStreamGetCallback(v->stream, &SourceVoice::Pull, v);
        if (!SDL_BindAudioStream(device, v->stream))
        {
            std::fprintf(stderr, "[audio] SDL_BindAudioStream: %s\n", SDL_GetError());
            SDL_DestroyAudioStream(v->stream);
            delete v;
            return E_FAIL;
        }
        AddRef();
        *out = v;
        return S_OK;
    }
};

void SourceVoice::DestroyVoice()
{
    // Destroying the stream unbinds it; the device lock it takes waits out a running callback.
    if (stream) SDL_DestroyAudioStream(stream);
    stream = nullptr;
    Engine* e = engine;
    delete this;
    if (e) e->Release();
}
void MasteringVoice::GetVoiceDetails(XAUDIO2_VOICE_DETAILS* d)
{
    *d = {};
    d->InputChannels = UINT32(engine->deviceSpec.channels);
    d->InputSampleRate = UINT32(engine->deviceSpec.freq);
}
void MasteringVoice::DestroyVoice() { if (engine) engine->haveMaster = false; }
HRESULT MasteringVoice::GetChannelMask(DWORD* mask)
{
    static const DWORD masks[] = { 0, 0x4, 0x3, 0x7, 0x33, 0x37, 0x3F, 0x13F, 0x63F };
    const int c = engine->deviceSpec.channels;
    *mask = c >= 0 && c < 9 ? masks[c] : 0;
    return S_OK;
}
} // namespace

HRESULT XAudio2Create(IXAudio2** engine, UINT32, UINT32)
{
    if (!engine) return E_POINTER;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
    {
        std::fprintf(stderr, "[audio] SDL audio unavailable: %s\n", SDL_GetError());
        return E_FAIL;
    }
    *engine = new Engine();
    return S_OK;
}
