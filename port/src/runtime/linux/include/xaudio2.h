// Linux: the XAudio2 subset the runtime uses, on SDL3 audio streams (../xaudio2_sdl.cpp).
// A source voice is an SDL_AudioStream bound to the default playback device; the device's pull
// callback hands it the queued buffers in order and reports OnBufferEnd once a buffer's samples
// are in the stream (its memory may then be reused, as after XAudio2's OnBufferEnd).
#pragma once
#include <windows.h>

#define WAVE_FORMAT_PCM 1
#define WAVE_FORMAT_IEEE_FLOAT 3
#define WAVE_FORMAT_EXTENSIBLE 0xFFFE
#pragma pack(push, 1)
typedef struct tWAVEFORMATEX {
    WORD wFormatTag, nChannels;
    DWORD nSamplesPerSec, nAvgBytesPerSec;
    WORD nBlockAlign, wBitsPerSample, cbSize;
} WAVEFORMATEX, *PWAVEFORMATEX, *LPWAVEFORMATEX;
typedef struct {
    WAVEFORMATEX Format;
    union { WORD wValidBitsPerSample, wSamplesPerBlock, wReserved; } Samples;
    DWORD dwChannelMask;
    GUID SubFormat;
} WAVEFORMATEXTENSIBLE, *PWAVEFORMATEXTENSIBLE;
#pragma pack(pop)
#define SPEAKER_FRONT_LEFT 0x1
#define SPEAKER_FRONT_RIGHT 0x2
#define SPEAKER_FRONT_CENTER 0x4
#define SPEAKER_LOW_FREQUENCY 0x8
#define SPEAKER_BACK_LEFT 0x10
#define SPEAKER_BACK_RIGHT 0x20
#define SPEAKER_SIDE_LEFT 0x200
#define SPEAKER_SIDE_RIGHT 0x400

#define COINIT_MULTITHREADED 0x0
#define COINIT_APARTMENTTHREADED 0x2
inline HRESULT CoInitializeEx(void*, DWORD) { return S_OK; }
inline HRESULT CoInitialize(void*) { return S_OK; }
inline void CoUninitialize() {}

#define XAUDIO2_DEFAULT_FREQ_RATIO 2.0f
#define XAUDIO2_MAX_FREQ_RATIO 1024.0f
#define XAUDIO2_MIN_SAMPLE_RATE 1000
#define XAUDIO2_MAX_SAMPLE_RATE 200000
#define XAUDIO2_QUANTUM_NUMERATOR 1
#define XAUDIO2_QUANTUM_DENOMINATOR 100
#define XAUDIO2_DEFAULT_CHANNELS 0
#define XAUDIO2_DEFAULT_SAMPLERATE 0
#define XAUDIO2_DEFAULT_PROCESSOR 0x00000001
#define XAUDIO2_COMMIT_NOW 0
#define XAUDIO2_END_OF_STREAM 0x0040
#define XAUDIO2_VOICE_NOSAMPLESPLAYED 0x0100
#define XAUDIO2_PLAY_TAILS 0x0020
#define XAUDIO2E_DEVICE_INVALIDATED ((HRESULT)0x88960004)

typedef struct XAUDIO2_BUFFER {
    UINT32 Flags, AudioBytes;
    const BYTE* pAudioData;
    UINT32 PlayBegin, PlayLength, LoopBegin, LoopLength, LoopCount;
    void* pContext;
} XAUDIO2_BUFFER;
typedef struct XAUDIO2_VOICE_STATE { void* pCurrentBufferContext; UINT32 BuffersQueued; UINT64 SamplesPlayed; } XAUDIO2_VOICE_STATE;
typedef struct XAUDIO2_VOICE_DETAILS { UINT32 CreationFlags, ActiveFlags, InputChannels, InputSampleRate; } XAUDIO2_VOICE_DETAILS;
typedef struct XAUDIO2_PERFORMANCE_DATA {
    UINT64 AudioCyclesSinceLastQuery, TotalCyclesSinceLastQuery;
    UINT32 MinimumCyclesPerQuantum, MaximumCyclesPerQuantum, MemoryUsageInBytes, CurrentLatencyInSamples,
        GlitchesSinceEngineStarted, ActiveSourceVoiceCount, TotalSourceVoiceCount, ActiveSubmixVoiceCount,
        ActiveResamplerCount, ActiveMatrixMixCount, ActiveXmaSourceVoices, ActiveXmaStreams;
} XAUDIO2_PERFORMANCE_DATA;

struct IXAudio2VoiceCallback {
    virtual void OnVoiceProcessingPassStart(UINT32 bytesRequired) = 0;
    virtual void OnVoiceProcessingPassEnd() = 0;
    virtual void OnStreamEnd() = 0;
    virtual void OnBufferStart(void* context) = 0;
    virtual void OnBufferEnd(void* context) = 0;
    virtual void OnLoopEnd(void* context) = 0;
    virtual void OnVoiceError(void* context, HRESULT error) = 0;
};
struct IXAudio2EngineCallback {
    virtual void OnProcessingPassStart() = 0;
    virtual void OnProcessingPassEnd() = 0;
    virtual void OnCriticalError(HRESULT error) = 0;
};
struct IXAudio2Voice {
    virtual void GetVoiceDetails(XAUDIO2_VOICE_DETAILS* details) = 0;
    virtual HRESULT SetVolume(float volume, UINT32 operationSet = 0) = 0;
    virtual void GetVolume(float* volume) = 0;
    virtual void DestroyVoice() = 0;
};
struct IXAudio2SourceVoice : IXAudio2Voice {
    virtual HRESULT Start(UINT32 flags = 0, UINT32 operationSet = 0) = 0;
    virtual HRESULT Stop(UINT32 flags = 0, UINT32 operationSet = 0) = 0;
    virtual HRESULT SubmitSourceBuffer(const XAUDIO2_BUFFER* buffer, const void* wma = nullptr) = 0;
    virtual HRESULT FlushSourceBuffers() = 0;
    virtual HRESULT Discontinuity() = 0;
    virtual void GetState(XAUDIO2_VOICE_STATE* state, UINT32 flags = 0) = 0;
    virtual HRESULT SetFrequencyRatio(float ratio, UINT32 operationSet = 0) = 0;
    virtual void GetFrequencyRatio(float* ratio) = 0;
};
struct IXAudio2MasteringVoice : IXAudio2Voice {
    virtual HRESULT GetChannelMask(DWORD* mask) = 0;
};
struct IXAudio2 {
    virtual ULONG AddRef() = 0;
    virtual ULONG Release() = 0;
    virtual HRESULT RegisterForCallbacks(IXAudio2EngineCallback* callback) = 0;
    virtual void UnregisterForCallbacks(IXAudio2EngineCallback* callback) = 0;
    virtual HRESULT CreateSourceVoice(IXAudio2SourceVoice** voice, const WAVEFORMATEX* format, UINT32 flags = 0,
                                      float maxFrequencyRatio = XAUDIO2_DEFAULT_FREQ_RATIO,
                                      IXAudio2VoiceCallback* callback = nullptr, const void* sends = nullptr,
                                      const void* effects = nullptr) = 0;
    virtual HRESULT CreateMasteringVoice(IXAudio2MasteringVoice** voice, UINT32 channels = 0, UINT32 sampleRate = 0,
                                         UINT32 flags = 0, const wchar_t* deviceId = nullptr,
                                         const void* effects = nullptr, int category = 6) = 0;
    virtual HRESULT StartEngine() = 0;
    virtual void StopEngine() = 0;
    virtual void GetPerformanceData(XAUDIO2_PERFORMANCE_DATA* data) = 0;
};
HRESULT XAudio2Create(IXAudio2** engine, UINT32 flags = 0, UINT32 processor = XAUDIO2_DEFAULT_PROCESSOR);
