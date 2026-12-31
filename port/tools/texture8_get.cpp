// texture8_get <file.uasset> <out.rgba> [largest]: a Tekken 8 texture as raw RGBA, its size printed (a check of texture8.cpp).
// texture8_get -raw <format> <width> <height> <in> <out.rgba>: pixels without a file around them.
#include "../src/importer/texture8.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
static std::vector<uint8_t> Load(const std::filesystem::path& p)
{
    std::ifstream f(p, std::ios::binary);
    return { std::istreambuf_iterator<char>(f), {} };
}
int main(int argc, char** argv)
try
{
    if (argc < 3) return 2;
    importer::Picture p;
    const char* out = argv[2];
    if (!std::strcmp(argv[1], "-raw") && argc == 7) { p = importer::DecodePixels(argv[2], uint32_t(std::atoi(argv[3])), uint32_t(std::atoi(argv[4])), Load(argv[5])); out = argv[6]; }
    else p = importer::ReadTexture8(Load(argv[1]), Load(std::filesystem::path(argv[1]).replace_extension(".ubulk")), argc > 3 ? uint32_t(std::atoi(argv[3])) : 0xFFFFFFFFu);
    std::ofstream(out, std::ios::binary).write(reinterpret_cast<const char*>(p.rgba.data()), std::streamsize(p.rgba.size()));
    std::printf("%u %u\n", p.width, p.height);
}
catch (const std::exception& e) { std::printf("FAILED: %s\n", e.what()); return 1; }
