// PAIR PLAY with a friend (coop_play.h): the host's picture and sound to the friend. 1280x720 at 60 frames a second,
// H.264 through Windows' own encoder (lounge_video.h); parts, recovery and the sound's format are coop_stream.h's.
// A picture waits nowhere: a newer one takes the place of one the encoder has not begun, and the friend's game shows the
// newest it has.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <xaudio2.h>
#include "coop_play.h"
#include "coop_stream.h"
#include "lounge_video.h"
#include "../audio_output.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace coop {
namespace {

constexpr lounge_video::Format kFormat{ Width, Height, 60, 4500000, 3600 };
// A whole picture is made when asked for, and once a minute: with a far longer interval the encoder never comes back from a
// lower bit rate (measured: 20 dB for good after 4.5 -> 1.2 -> 4.5 Mbit/s; with 3600 frames 35 dB again).
constexpr int kLeastBitrate = 1200000;
constexpr int64_t kKeyAskMs = 150, kKeyRestMs = 300, kLogMs = 5000;
// A big frame leaves at this pace, under the send limit Steam gets for it (steam_net.cpp): it drops what waits above 512 KB.
constexpr double kBurstBytes = 96 * 1024, kBytesPerMs = 1100;

int64_t NowUs() { return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int64_t NowMs() { return NowUs() / 1000; }

// ---- the host's end
struct Sender {
    std::mutex m;
    std::condition_variable wake;
    std::vector<uint32_t> picture;
    uint32_t padSeq = 0;
    int64_t at = 0;                                       // us
    bool full = false, running = false;
} s;
std::atomic<bool> g_keyWanted{ false }, g_noVideo{ false };
std::atomic<int64_t> g_keySent{ 0 };                      // ms: the last whole picture has left
std::mutex g_lineLock;
coop_stream::Line g_line;

void SendLoop()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    lounge_video::Encoder encoder(kFormat);
    bool open = false;
    uint32_t frame = 0;
    int64_t logAt = NowMs(), judgedAt = logAt;
    uint64_t skipped = 0;
    int judged = 0, full = 0, bitrate = kFormat.bitrate, calm = 0;
    bool wasTight = false;
    double burst = 0;
    int64_t burstAt = NowUs();
    uint64_t frames = 0, bytes = 0, keys = 0, biggest = 0;
    double encodeMs = 0, waitMs = 0;
    std::vector<uint32_t> picture;
    std::vector<uint8_t> bits;
    coop_stream::Cuts cuts;
    uint32_t cutsThen = 0;
    for (;;)
    {
        uint32_t padSeq;
        int64_t at;
        {
            std::unique_lock l(s.m);
            s.wake.wait(l, [] { return s.full; });
            s.full = false;
            picture.swap(s.picture);
            padSeq = s.padSeq;
            at = s.at;
        }
        const int64_t now = NowMs(), t0 = NowUs();
        {
            // Every second: a line that was full for a tenth of the pictures two seconds running gets less (one big picture
            // is no reason), one with room for 3 s more again.
            std::lock_guard l(g_lineLock);
            const bool room = g_line.Room(now);
            ++judged;
            full += !room;
            if (now - judgedAt >= 1000)
            {
                const bool tight = full * 10 > judged;
                calm = full ? 0 : calm + 1;
                const int want = tight && wasTight ? (std::max)(kLeastBitrate, bitrate * 3 / 4) : calm >= 3 ? (std::min)(kFormat.bitrate, bitrate * 5 / 4) : bitrate;
                if (want != bitrate) { bitrate = want; encoder.SetBitrate(bitrate); calm = 0; }
                wasTight = tight;
                judged = full = 0;
                judgedAt = now;
            }
            if (!room) { ++skipped; continue; }
        }
        std::string error;
        if (!open && !(open = encoder.Open(error)))
        {
            std::fprintf(stderr, "[coop] no video: %s\n", error.c_str());
            g_noVideo = true;
            Leave("This PC cannot make the video.");
            continue;
        }
        const bool key = g_keyWanted.exchange(false);
        bool isKey = false;
        if (const int by = cuts.Next(picture.data(), Width, Height, key)) coop_stream::Soften(picture.data(), Width, Height, by);
        if (!encoder.Encode(picture.data(), t0 / 1000, key, bits, isKey)) { open = false; g_keyWanted = true; continue; }
        encodeMs += double(NowUs() - t0) / 1000;
        waitMs += double(t0 - at) / 1000;
        if (bits.empty()) continue;
        { std::lock_guard l(g_lineLock); g_line.Sent(++frame, coop_stream::WireBytes(bits.size()), now); }
        coop_stream::Split(frame, isKey, padSeq, bits.data(), bits.size(), [&](const coop_stream::PartHead& h, const uint8_t* d, size_t n) {
            for (;;)
            {
                const int64_t t = NowUs();
                burst = (std::max)(0.0, burst - double(t - burstAt) / 1000 * kBytesPerMs);
                burstAt = t;
                if (burst < kBurstBytes) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            burst += double(n) + 80;
            SendMedia(Media::Video, &h, sizeof(h), d, n);
        });
        if (isKey) g_keySent = NowMs();
        ++frames; bytes += bits.size(); keys += isKey; biggest = (std::max)(biggest, uint64_t(bits.size()));
        if (now - logAt >= kLogMs)
        {
            std::fprintf(stderr, "[coop] sending: %.1f frames a second, %.0f kbit/s, %llu whole pictures (biggest %llu bytes), encoder %.2f ms, waited %.2f ms; %llu skipped for a full line, set to %d kbit/s, %u scene cuts\n",
                         double(frames) * 1000 / double(now - logAt), double(bytes) * 8 / double(now - logAt), (unsigned long long)keys,
                         (unsigned long long)biggest, encodeMs / double(frames), waitMs / double(frames), (unsigned long long)skipped, bitrate / 1000, cuts.found - cutsThen);
            cutsThen = cuts.found;
            frames = bytes = keys = biggest = skipped = 0;
            encodeMs = waitMs = 0;
            logAt = now;
        }
    }
}

// ---- the friend's end
struct Receiver {
    std::mutex m;
    std::condition_variable wake;
    coop_stream::Assembler parts;
    std::deque<coop_stream::Frame> queue;
    struct Shown { std::vector<uint32_t> bgra; uint32_t padSeq = 0; };
    std::deque<Shown> pictures;                           // decoded, not shown yet
    std::vector<std::vector<uint32_t>> spare;             // their memory, used again
    int early = 0;                                        // presents in a row that left one waiting
    uint64_t serial = 0;
    int64_t askAt = 0;
    uint32_t breaks = 0, slow = 0;                        // slow: of them, the ones this PC is to blame for
    bool running = false;
} r;

void ReceiveLoop()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    lounge_video::Decoder decoder(kFormat);
    bool open = false, told = false;
    std::vector<uint32_t> picture;
    for (;;)
    {
        coop_stream::Frame f;
        {
            std::unique_lock l(r.m);
            r.wake.wait(l, [] { return !r.queue.empty(); });
            f = std::move(r.queue.front());
            r.queue.pop_front();
        }
        std::string error;
        if (!open && f.key) open = decoder.Open(error);
        if (!error.empty() && !told)
        {
            told = true;
            std::fprintf(stderr, "[coop] no video: %s\n", error.c_str());
            Leave("This PC cannot show the video.");
        }
        const bool ok = open && decoder.Decode(f.data.data(), f.data.size(), picture);
        std::lock_guard l(r.m);
        if (ok)
        {
            r.pictures.push_back({ std::move(picture), f.padSeq });
            picture = {};
            if (!r.spare.empty()) { picture = std::move(r.spare.back()); r.spare.pop_back(); }
        }
        else { open = false; r.queue.clear(); r.parts.Lost(); }
    }
}

// ---- the game's sound
struct SoundTap {
    std::mutex m;
    std::vector<int16_t> samples;
    std::deque<std::array<float, 512>> other;             // the game's second sound client, mixed in
    coop_stream::SoundOut out;
    uint32_t seq = 0;
    coop_stream::Sound before{};
    coop_stream::Music music;
    std::atomic<float> musicVolume{ 0 };
} t;
struct SoundPlay {
    std::mutex m;
    IXAudio2* audio = nullptr;
    IXAudio2MasteringVoice* master = nullptr;
    IXAudio2SourceVoice* voice = nullptr;
    std::deque<std::vector<int16_t>> buffers;             // alive until XAudio2 has played them
    coop_stream::SoundIn in;
    bool failed = false;
} p;
std::FILE* SoundDump()                                    // TTT2_COOP_SOUND=<file> (tests): 16-bit stereo; the friend's end plays at volume 0
{
    const char* e = std::getenv("TTT2_COOP_SOUND");
    return e ? std::fopen(e, "wb") : nullptr;
}

} // namespace

bool CaptureDue()
{
    if (Current() != State::Host || g_noVideo) return false;
    static int64_t next = 0;                              // the presenter's thread only
    const int64_t now = NowUs(), step = 1000000 / kFormat.fps;
    if (now < next - 4000) return false;
    next = now - next > step ? now + step : next + step;
    return true;
}
void Captured(const uint8_t* rows, size_t pitch, uint32_t padSeq, int64_t atUs)
{
    std::lock_guard l(s.m);
    s.picture.resize(size_t(Width) * Height);
    for (int y = 0; y < Height; ++y) std::memcpy(&s.picture[size_t(y) * Width], rows + size_t(y) * pitch, size_t(Width) * 4);
    s.padSeq = padSeq;
    s.at = atUs;
    s.full = true;
    if (!s.running) { s.running = true; std::thread(SendLoop).detach(); }
    s.wake.notify_one();
}

bool Picture(std::vector<uint32_t>& bgra, uint64_t& serial)
{
    static int64_t logAt = 0;                             // the presenter's thread only
    static double sum = 0, most = 0;
    static uint32_t pictures = 0, breaksThen = 0;
    if (Current() != State::Guest) return false;
    std::lock_guard l(r.m);
    if (!r.running) return false;
    // One picture a present: they come unevenly, and two in one present would be a jump. Never more than one is kept
    // waiting, and that one not for longer than half a second on end.
    auto drop = [] { r.spare.push_back(std::move(r.pictures.front().bgra)); r.pictures.pop_front(); };
    while (r.pictures.size() > 2) drop();
    if (r.pictures.size() < 2) r.early = 0;
    else if (++r.early > 30) { drop(); r.early = 0; }
    if (r.pictures.empty()) return r.serial != 0;
    bgra.swap(r.pictures.front().bgra);
    const uint32_t padSeq = r.pictures.front().padSeq;
    drop();
    serial = ++r.serial;
    const int64_t now = NowMs();
    if (const int64_t sent = PadSentAt(padSeq))
    {
        const double ms = double(NowUs() - sent) / 1000;
        sum += ms; most = (std::max)(most, ms);
    }
    ++pictures;
    if (now - logAt >= kLogMs)
    {
        if (logAt && pictures)
            std::fprintf(stderr, "[coop] showing: %.1f pictures a second, the friend's own delay %.0f ms (most %.0f), %u breaks (%u for a slow PC so far)\n",
                         pictures * 1000.0 / double(now - logAt), sum / pictures, most, r.breaks - breaksThen, r.slow);
        breaksThen = r.breaks; sum = most = 0; pictures = 0; logAt = now;
    }
    return true;
}

void MediaStart()                                         // a session began
{
    g_keyWanted = true;
    g_keySent = 0;
    { std::lock_guard l(g_lineLock); g_line.Reset(); }
    { std::lock_guard l(r.m); r.parts.Reset(); r.queue.clear(); r.pictures.clear(); r.serial = 0; r.askAt = 0; }
    { std::lock_guard l(t.m); t.samples.clear(); t.other.clear(); t.music.Clear(); }
    { std::lock_guard l(p.m); p.in.Reset(); if (p.voice) { p.voice->Stop(); p.voice->FlushSourceBuffers(); } }
}
void VideoSeen(uint32_t frame) { std::lock_guard l(g_lineLock); g_line.Seen(frame, NowMs()); }
uint32_t VideoNewest() { std::lock_guard l(r.m); return r.parts.Newest(); }
void MediaReceive(Media type, const uint8_t* data, size_t size)
{
    if (type == Media::NeedKey) { if (NowMs() - g_keySent > kKeyRestMs) g_keyWanted = true; return; }   // else one is still on its way
    if (type == Media::Sound) { if (size == sizeof(coop_stream::Sound) * 2) { coop_stream::Sound x[2]; std::memcpy(x, data, size); PlaySound(x[0], x[1]); } return; }
    if (type != Media::Video || size <= sizeof(coop_stream::PartHead)) return;
    coop_stream::PartHead h;
    std::memcpy(&h, data, sizeof(h));
    bool ask = false;
    {
        std::lock_guard l(r.m);
        std::vector<coop_stream::Frame> out;
        const bool was = r.parts.Synced();
        r.parts.Add(h, data + sizeof(h), size - sizeof(h), NowMs(), out);
        if (was && !r.parts.Synced()) ++r.breaks;
        for (coop_stream::Frame& f : out)
        {
            // This PC cannot keep up. Not a few: a big picture holds up the ones after it, and they all come at once.
            if (r.queue.size() >= 20) { r.queue.clear(); r.parts.Lost(); ++r.breaks; ++r.slow; break; }
            r.queue.push_back(std::move(f));
        }
        if (!r.running) { r.running = true; std::thread(ReceiveLoop).detach(); }
        if (!r.parts.Synced() && NowMs() - r.askAt >= kKeyAskMs) { r.askAt = NowMs(); ask = true; }
        if (!r.queue.empty()) r.wake.notify_one();
    }
    if (ask) SendMedia(Media::NeedKey, nullptr, 0, nullptr, 0);
}

bool GameSound(uint32_t client, const uint8_t* guest)
{
    const State state = Current();
    if (state == State::Guest) return false;              // the friend hears the host's game, not their own
    if (state != State::Host) return true;
    std::array<float, AUDIO_PCM_VALUES> six;
    ConvertAudioPcm(guest, six);
    std::array<float, AUDIO_PCM_SAMPLES * 2> two;
    for (size_t i = 0; i < AUDIO_PCM_SAMPLES; ++i)        // front, centre and back; the bass channel is left out
    {
        const float* c = &six[i * AUDIO_PCM_CHANNELS];
        two[i * 2] = c[0] + 0.707f * (c[2] + c[4]);
        two[i * 2 + 1] = c[1] + 0.707f * (c[2] + c[5]);
    }
    coop_stream::Sound x, before;
    {
        std::lock_guard l(t.m);
        if (client) { if (t.other.size() < 8) t.other.push_back(two); return true; }
        if (!t.other.empty())
        {
            for (size_t i = 0; i < two.size(); ++i) two[i] += t.other.front()[i];
            t.other.pop_front();
        }
        t.music.Mix(two.data(), AUDIO_PCM_SAMPLES, t.musicVolume);
        for (const float v : two) t.samples.push_back(int16_t(std::clamp(v, -1.0f, 1.0f) * 32767));
        if (t.samples.size() < size_t(coop_stream::SoundSamples) * 2) return true;
        t.out.Encode(++t.seq, t.samples.data(), x);
        static std::FILE* const dump = SoundDump();
        if (dump) std::fwrite(t.samples.data(), 2, t.samples.size(), dump);
        t.samples.clear();
        before = t.before;
        t.before = x;
    }
    SendMedia(Media::Sound, &x, sizeof(x), reinterpret_cast<const uint8_t*>(&before), sizeof(before));   // not under the lock: a session's start takes both
    return true;
}
void MusicPlays(const float* stereo, size_t frames, uint32_t rate, float volume)
{
    t.musicVolume = volume;
    if (!frames || Current() != State::Host) return;
    std::lock_guard l(t.m);
    t.music.Add(stereo, frames, rate);
}
void MusicEnds() { std::lock_guard l(t.m); t.music.Clear(); }
void PlaySound(const coop_stream::Sound& x, const coop_stream::Sound& before)
{
    static const bool silent = [] { const char* e = std::getenv("TTT2_AUDIO_SILENT"); return e && *e == '1' && !std::getenv("TTT2_COOP_SOUND"); }();
    static std::FILE* const dump = SoundDump();
    std::lock_guard l(p.m);
    if (silent || p.failed) return;
    if (!p.voice)
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        WAVEFORMATEX f{ WAVE_FORMAT_PCM, 2, 48000, 48000 * 4, 4, 16, 0 };
        HRESULT hr = XAudio2Create(&p.audio);
        if (SUCCEEDED(hr)) hr = p.audio->CreateMasteringVoice(&p.master);
        if (SUCCEEDED(hr)) hr = p.audio->CreateSourceVoice(&p.voice, &f);
        if (SUCCEEDED(hr) && dump) p.voice->SetVolume(0);
        if (FAILED(hr)) { p.failed = true; p.voice = nullptr; std::fprintf(stderr, "[coop] no sound output (%08lX)\n", (unsigned long)hr); return; }
    }
    XAUDIO2_VOICE_STATE state{};
    p.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    while (p.buffers.size() > state.BuffersQueued) p.buffers.pop_front();
    const bool was = p.in.Playing();
    if (was && !state.BuffersQueued) p.voice->Stop();     // ran dry: a few are gathered again
    const uint32_t dry = p.in.dry;
    p.in.Add(x, &before, state.BuffersQueued, [&](const int16_t* stereo) {
        p.buffers.emplace_back(stereo, stereo + size_t(coop_stream::SoundSamples) * 2);
        if (dump) std::fwrite(stereo, 2, p.buffers.back().size(), dump);
        XAUDIO2_BUFFER b{};
        b.AudioBytes = UINT32(p.buffers.back().size() * 2);
        b.pAudioData = reinterpret_cast<const BYTE*>(p.buffers.back().data());
        if (FAILED(p.voice->SubmitSourceBuffer(&b))) p.buffers.pop_back();
    });
    if (p.in.Playing() && (!was || p.in.dry != dry)) p.voice->Start();
    if (p.in.heard % 1000 == 0)
        std::fprintf(stderr, "[coop] sound: %u packets, %u missing, %u late, ran dry %u times, %zu waiting (aim %zu)\n",
                     p.in.heard, p.in.missing, p.in.late, p.in.dry, p.buffers.size(), p.in.Target());
}

} // namespace coop
