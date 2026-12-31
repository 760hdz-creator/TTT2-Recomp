// iostore_info <file.utoc>..: what a container holds and how it is packed (a check of src/importer/iostore.cpp).
#include "../src/importer/iostore.h"
#include <cstdio>
#include <exception>
#include <map>
int main(int argc, char** argv)
{
    int bad = 0;
    for (int a = 1; a < argc; ++a)
    try
    {
        const importer::IoStore s(argv[a]);
        std::map<std::string, size_t> methods, coders, fighters;
        for (const auto& b : s.Blocks()) ++methods[b.method < s.Methods().size() ? s.Methods()[b.method] : "?"];
        if (!s.Encrypted())
            for (size_t i = 0; i < s.Blocks().size(); i += s.Blocks().size() / 400 + 1)
                if (s.Blocks()[i].method) { char t[16]; const auto d = s.PackedBlock(i); std::snprintf(t, sizeof t, "%02X %02X", d.at(0), d.at(1)); ++coders[t]; }
        std::printf("%s: %zu chunks, %zu blocks, %zu files%s\n", argv[a], s.Chunks().size(), s.Blocks().size(), s.Files().size(), s.Encrypted() ? ", ENCRYPTED" : "");
        for (auto& [n, c] : methods) std::printf("   method '%s' %zu\n", n.c_str(), c);
        for (auto& [n, c] : coders) std::printf("   block starts %s: %zu\n", n.c_str(), c);
        int shown = 0;
        for (auto& [n, c] : s.Files()) if (n.find("zbr") != std::string::npos && shown++ < 4) std::printf("   %s (%llu bytes)\n", n.c_str(), (unsigned long long)s.Chunks()[c].length);
        std::printf("   files of zbr: %d\n", shown);
    }
    catch (const std::exception& e) { std::printf("%s: FAILED: %s\n", argv[a], e.what()); bad = 1; }
    return bad;
}
