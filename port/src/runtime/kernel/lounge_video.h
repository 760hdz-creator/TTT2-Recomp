// The lounge's small match video (lounge_spectate.h): H.264 at 640x360 through Windows' own Media Foundation
// transforms, one frame in and one frame out. Pictures are BGRA, top row first. One thread per object, with COM
// initialised on it. Windows editions without the media parts (the N ones) fail in Open with a reason.
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace lounge_video {

// The picture's size (even numbers), rate and bits a second. The lounge's own; a friend's PAIR PLAY has a bigger one
// (coop_video.cpp).
struct Format { int width = 640, height = 360, fps = 30, bitrate = 1000000;
                int keyEvery = 120; };                    // frames between whole pictures nobody asked for

class Encoder {
public:
    explicit Encoder(Format format = {}); ~Encoder();
    bool Open(std::string& error);
    void SetBitrate(int bitrate);                         // from the next frame on
    // `out` is the frame's H.264 bytes (empty: none came out). `key` asks for a whole picture; isKey: it is one.
    bool Encode(const uint32_t* bgra, int64_t timeMs, bool key, std::vector<uint8_t>& out, bool& isKey);
private:
    Format format_;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

class Decoder {
public:
    explicit Decoder(Format format = {}); ~Decoder();
    bool Open(std::string& error);                        // again: starts over
    // True: `bgra` is a new picture.
    bool Decode(const uint8_t* data, size_t size, std::vector<uint32_t>& bgra);
private:
    Format format_;
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lounge_video
