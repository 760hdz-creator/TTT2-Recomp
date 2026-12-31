// iostore_get <folder of containers> <part of a path> [output folder]: lists the files whose path has that text, or saves them.
#include "../src/importer/iostore.h"
#include <cstdio>
#include <exception>
#include <fstream>
int main(int argc, char** argv)
try
{
    if (argc < 3) return std::puts("iostore_get <containers> <text> [output folder]"), 2;
    for (const auto& e : std::filesystem::directory_iterator(argv[1]))
    {
        if (e.path().extension() != ".utoc") continue;
        const importer::IoStore s(e.path());
        for (const auto& [name, chunk] : s.Files())
        {
            if (name.find(argv[2]) == std::string::npos) continue;
            std::printf("%s %llu %s\n", e.path().stem().string().c_str(), (unsigned long long)s.Chunks()[chunk].length, name.c_str());
            if (argc < 4) continue;
            const std::filesystem::path to = std::filesystem::path(argv[3]) / e.path().stem() / name;
            std::filesystem::create_directories(to.parent_path());
            const auto d = s.Read(chunk);
            std::ofstream(to, std::ios::binary).write(reinterpret_cast<const char*>(d.data()), std::streamsize(d.size()));
        }
    }
}
catch (const std::exception& e) { std::printf("FAILED: %s\n", e.what()); return 1; }
