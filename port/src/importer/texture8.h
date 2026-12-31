// Tekken 8's textures (cooked Unreal Engine 5 UTexture2D), decoded to RGBA.
#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace importer {

struct Picture
{
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

// One mip of a block compressed or plain format (PF_DXT1, PF_DXT5, PF_BC5, PF_BC7, PF_B8G8R8A8, PF_G8). BC5's third channel
// is made from the other two (a normal map).
Picture DecodePixels(const std::string& format, uint32_t width, uint32_t height, std::span<const uint8_t> data);

// The largest mip of a .uasset that is at most `largest` pixels wide and high; `bulk` = its .ubulk, if it has one.
Picture ReadTexture8(std::span<const uint8_t> asset, std::span<const uint8_t> bulk, uint32_t largest = 0xFFFFFFFFu);

}
