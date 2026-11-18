// ttt2_setup for Linux: builds the game folder from the player's own disc image and Title Update 3,
// with the same steps and checks as the Windows installer (setup_main.cpp, RunInstall) and the same
// result in game/:
//   - the disc must hold the retail Default.xex (SHA-1), the title update must target 0.0.3.2;
//   - game/tekken.img: base Default.xex + TU3 Default.xexp, checked against the recompiled image's SHA-1;
//   - every top-level file of the disc's game partition except AvatarAssetPack, the 26 LZX archives
//     expanded to the sizes nrfo.bin gives (the others copied as they are);
//   - game/update/data100.bin (TU3's archive, expanded) and data100.ofs;
//   - optionally the player's downloadable content into game/dlc (dlc_install.cpp);
//   - then, like the Windows installer, the game prepares its shaders (`--build-shaders`, then
//     `--warm-driver all`); not fatal, the game does it at its next start otherwise.
// Not here (Windows only): the program files payload (the Linux archive carries them), shortcuts
// (ttt2.sh --desktop), Add or remove programs.
//
// Everything is written to <game folder>.installing and renamed to the game folder at the end; an
// existing game folder is never touched, and a failed install removes only its own staging folder.
#include "setup/dlc_install.h"
#include "setup/game_data.h"
#include "setup/stfs.h"
#include "setup/xdvdfs.h"

#include <windows.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <spawn.h>
#include <string>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

extern char** environ;
namespace fs = std::filesystem;
using namespace ttt2::setup;

namespace {
bool g_zenity = false;          // progress as zenity --progress input ("NN" / "# text" lines)
int g_shown = -1;
std::string g_lastText;

void Progress(int pct, const std::string& text)
{
    if (pct == g_shown && text == g_lastText) return;
    g_shown = pct;
    g_lastText = text;
    if (g_zenity) std::printf("%d\n# %s\n", pct, text.c_str());
    else std::printf("[%3d%%] %s\n", pct, text.c_str());
    std::fflush(stdout);
}
int Fail(const std::string& why)
{
    if (g_zenity) std::printf("# Error: %s\n", why.c_str());
    std::fprintf(stderr, "ttt2_setup: %s\n", why.c_str());
    std::fflush(stdout);
    return 1;
}
std::wstring W(const std::string& s) { return Win32Wide(s.c_str()); }
std::string N(const std::wstring& s) { return Win32Utf8(s.c_str()); }

// setup_main.cpp OpenTitleUpdate: the file, or a folder holding the updates (the one targeting 0.0.3.2).
bool OpenTitleUpdate(const std::string& path, StfsPackage& pkg, std::vector<uint8_t>& xexp, std::string& why)
{
    std::vector<std::string> candidates;
    std::error_code ec;
    if (!fs::exists(path, ec)) { why = "The title update file was not found."; return false; }
    if (fs::is_directory(path, ec)) {
        for (const auto& e : fs::directory_iterator(path, ec))
            if (e.is_regular_file(ec)) candidates.push_back(e.path().string());
        std::sort(candidates.begin(), candidates.end());
    } else candidates.push_back(path);
    std::string seen;
    for (const std::string& c : candidates) {
        std::string err;
        if (!pkg.Open(W(c).c_str(), err)) continue;
        if (pkg.TitleId() != kTitleId) { pkg.Close(); continue; }
        if (!pkg.ReadFile("Default.xexp", xexp)) { pkg.Close(); continue; }
        const std::string version = XexpTargetVersion(xexp);
        if (version == "0.0.3.2") return true;
        seen = version;
        pkg.Close();
    }
    if (!seen.empty())
        why = "That is the title update for game version " + seen + ". The port needs Title Update 3 "
              "(version 0.0.3.2, file name ending in \"O2\").";
    else
        why = "No Tekken Tag Tournament 2 title update was found there. Choose the Title Update 3 "
              "file (TU_174Q22P_0000008000000.00000000000O2) or the folder holding it.";
    return false;
}

bool WriteBytes(const std::string& path, const void* data, size_t size)
{
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data, 1, size, f) == size;
    return std::fclose(f) == 0 && ok;
}

// The game next to this program runs a shader step; its "[shaders] N/M" / "[warm] N / M" lines move
// the bar from `from` to `to`. Not fatal (as on Windows): false only when it could not run.
bool PrepareShaders(const std::string& exe, const std::string& gameDir, bool warm, int from, int to)
{
    if (access(exe.c_str(), X_OK) != 0) return false;
    int fds[2];
    if (pipe(fds)) return false;
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, fds[1], 1);
    posix_spawn_file_actions_adddup2(&actions, fds[1], 2);
    posix_spawn_file_actions_addclose(&actions, fds[0]);
    const std::string image = gameDir + "/tekken.img";
    std::vector<std::string> args = warm ? std::vector<std::string>{ exe, "--warm-driver", "all" }
                                         : std::vector<std::string>{ exe, "--build-shaders", gameDir, image };
    std::vector<char*> argv;
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    // The installed layout's defaults (main.cpp InstalledLayout) for the warm-up, which reads the game files.
    setenv("TTT2_VFS_ROOT", gameDir.c_str(), 0);
    pid_t pid = 0;
    const int r = posix_spawn(&pid, exe.c_str(), &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(fds[1]);
    if (r) { close(fds[0]); return false; }
    const char* what = warm ? "Preparing the graphics driver (one time, for smooth play)"
                            : "Preparing the game's shaders (one time, for smooth play)";
    Progress(from, std::string(what) + "...");
    std::string pending;
    char buf[4096];
    ssize_t n;
    while ((n = read(fds[0], buf, sizeof buf)) > 0) {
        pending.append(buf, size_t(n));
        for (size_t eol; (eol = pending.find('\n')) != std::string::npos; pending.erase(0, eol + 1)) {
            unsigned done = 0, total = 0;
            if (std::sscanf(pending.substr(0, eol).c_str(), warm ? "[warm] %u / %u" : "[shaders] %u/%u", &done, &total) != 2 || !total)
                continue;
            const int pct = from + int(uint64_t(done) * (to - from) / total);
            Progress(pct, std::string(what) + ": " + std::to_string(done) + " of " + std::to_string(total) + "...");
        }
    }
    close(fds[0]);
    int status = 0;
    waitpid(pid, &status, 0);
    return true;
}

void Usage()
{
    std::printf(
        "Usage: ttt2_setup [options] <disc image> <title update> [game folder]\n"
        "\n"
        "Builds the game folder from your own Tekken Tag Tournament 2 (USA, Europe) Xbox 360 disc image\n"
        "(.iso) and Title Update 3 (the file TU_174Q22P_0000008000000.00000000000O2, or the folder holding\n"
        "your title updates). The game folder must not exist yet; default: ./game next to this program.\n"
        "\n"
        "Options:\n"
        "  --dlc <file or folder>   also install your downloadable content packages (may be repeated)\n"
        "  --no-shaders             skip the one-time shader preparation (the game does it at its first start)\n"
        "  --zenity                 progress in zenity --progress format\n");
}
} // namespace

int main(int argc, char** argv)
{
    std::signal(SIGPIPE, SIG_IGN);
    std::vector<std::string> positional, dlcRoots;
    bool shaders = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "-h" || a == "--help") { Usage(); return 0; }
        if (a == "--zenity") g_zenity = true;
        else if (a == "--no-shaders") shaders = false;
        else if (a == "--dlc" && i + 1 < argc) dlcRoots.push_back(argv[++i]);
        else if (a.rfind("--", 0) == 0) { Usage(); return 2; }
        else positional.push_back(a);
    }
    if (positional.size() < 2 || positional.size() > 3) { Usage(); return 2; }
    char self[PATH_MAX] = {};
    const ssize_t selfLen = readlink("/proc/self/exe", self, sizeof self - 1);
    const fs::path exeDir = selfLen > 0 ? fs::path(std::string(self, size_t(selfLen))).parent_path() : fs::current_path();
    std::error_code ec;
    const fs::path dest = fs::absolute(positional.size() == 3 ? fs::path(positional[2]) : exeDir / "game", ec).lexically_normal();
    const fs::path staging = dest.string() + ".installing";
    if (fs::exists(fs::symlink_status(dest, ec)))
        return Fail("The game folder " + dest.string() + " already exists. Choose another folder, or move it away first.");

    std::string err, why;
    Progress(1, "Reading the disc image...");
    XdvdfsImage img;
    if (!img.Open(W(positional[0]).c_str(), err)) return Fail(err);
    const IsoEntry* xexEntry = img.Find("Default.xex");
    std::vector<uint8_t> baseXex;
    if (!xexEntry || !img.ReadEntry(*xexEntry, baseXex))
        return Fail("That disc image is not Tekken Tag Tournament 2 (no Default.xex).");
    if (Sha1Hex(baseXex.data(), baseXex.size()) != kBaseXexSha1)
        return Fail("That disc image is not the Tekken Tag Tournament 2 (USA, Europe) retail disc this port "
                    "was made for, or the image is damaged.");

    Progress(2, "Reading the title update...");
    StfsPackage tu;
    std::vector<uint8_t> xexp, tuArchive, tuIndex;
    if (!OpenTitleUpdate(positional[1], tu, xexp, why)) return Fail(why);
    if (!tu.ReadFile("data100.bin", tuArchive) || !tu.ReadFile("data100.ofs", tuIndex))
        return Fail("The title update file is incomplete or damaged.");
    const uint64_t tuExpanded = RecordExpandedSize(tuIndex);
    if (tuArchive.size() < 16 || !IsLzxContainer(tuArchive.data()) || !tuExpanded)
        return Fail("The title update file is incomplete or damaged.");

    std::vector<DlcPackage> dlcs;
    for (const std::string& root : dlcRoots) {
        Progress(2, "Looking for downloadable content...");
        int damaged = 0;
        const auto found = FindDlc(W(root), &damaged);
        if (found.empty())
            return Fail(damaged ? "The downloadable content in " + root + " could not be read: the packages are damaged or incomplete."
                                : "No Tekken Tag Tournament 2 downloadable content was found in " + root + ".");
        for (const auto& p : found)
            if (std::none_of(dlcs.begin(), dlcs.end(), [&](const DlcPackage& q) { return q.name == p.name; })) dlcs.push_back(p);
    }

    Progress(3, "Applying Title Update 3 to the game...");
    std::vector<uint8_t> image;
    if (!BuildGameImage(baseXex, xexp, image, err)) return Fail(err);

    // What to install: every top-level file of the game partition except the avatar pack.
    const IsoEntry* nrfoEntry = img.Find("nrfo.bin");
    std::vector<uint8_t> nrfo;
    if (!nrfoEntry || !img.ReadEntry(*nrfoEntry, nrfo)) return Fail("The disc image is incomplete (no nrfo.bin).");
    std::vector<std::string> archives;
    for (const IsoEntry& e : img.Entries())
        if (!e.dir && e.path.find('\\') == std::string::npos && e.path.size() == 11 &&
            strncasecmp(e.path.c_str(), "data", 4) == 0 && strcasecmp(e.path.c_str() + 7, ".bin") == 0)
            archives.push_back(e.path);
    std::sort(archives.begin(), archives.end(), [](const std::string& a, const std::string& b) { return strcasecmp(a.c_str(), b.c_str()) < 0; });
    if (archives.size() != 42) return Fail("The disc image is incomplete (expected 42 game archives).");
    const auto sizes = ArchiveSizes(nrfo, archives);

    struct Planned { const IsoEntry* entry; uint64_t outBytes; bool expand; };
    std::vector<Planned> plan;
    uint64_t total = image.size() + tuExpanded + tuIndex.size();
    for (const IsoEntry& e : img.Entries()) {
        if (e.dir || e.path.find('\\') != std::string::npos || strcasecmp(e.path.c_str(), "AvatarAssetPack") == 0) continue;
        uint8_t head[4] = {};
        if (e.size >= 4 && !img.ReadAt(e.offset, head, 4)) return Fail("The disc image could not be read.");
        Planned p{ &e, e.size, false };
        const auto it = sizes.find(e.path);
        if (e.size >= 16 && IsLzxContainer(head)) {
            if (it == sizes.end() || !it->second) return Fail("The disc image does not match the expected game data.");
            p.outBytes = it->second;
            p.expand = true;
        }
        plan.push_back(p);
        total += p.outBytes;
    }
    for (const DlcPackage& p : dlcs) total += p.bytes;

    // Free space where the game folder goes (the staging folder is its sibling, on the same file system).
    fs::create_directories(dest.parent_path(), ec);
    struct statvfs vfs{};
    if (statvfs(dest.parent_path().c_str(), &vfs) == 0 && uint64_t(vfs.f_bavail) * vfs.f_frsize < total + (256ull << 20)) {
        char msg[200];
        std::snprintf(msg, sizeof msg, "There is not enough free space in %s: about %.1f GB is needed.",
                      dest.parent_path().c_str(), double(total + (256ull << 20)) / 1e9);
        return Fail(msg);
    }

    Progress(4, "Creating the install folder...");
    fs::remove_all(staging, ec);   // ours, left by an interrupted install
    if (!fs::create_directories(staging / "update", ec)) return Fail("Could not create " + staging.string() + ": " + ec.message());
    auto abandon = [&](const std::string& why) {
        std::error_code ignored;
        fs::remove_all(staging, ignored);
        return Fail(why);
    };

    uint64_t done = 0, shownBytes = 0;
    auto report = [&](const std::string& what, uint64_t extra) {
        if (done + extra - shownBytes > (16u << 20) || extra == 0) {
            shownBytes = done + extra;
            Progress(5 + int((done + extra) * 75 / (total ? total : 1)), what);
        }
        return true;
    };
    std::vector<uint8_t> buf(1u << 20);
    for (const Planned& p : plan) {
        const std::string name = p.entry->path, out = (staging / name).string();
        if (p.expand) {
            const std::string what = "Unpacking " + name + "...";
            const IsoEntry* e = p.entry;
            if (!ExpandContainer([&](uint64_t off, void* b, uint32_t n) { return img.ReadAt(e->offset + off, b, n); },
                                 e->size, p.outBytes, W(out), [&](uint64_t w) { return report(what, w); }, err))
                return abandon("Could not unpack " + name + ": " + err + ".");
        } else {
            const std::string what = "Copying " + name + "...";
            FILE* f = std::fopen(out.c_str(), "wb");
            if (!f) return abandon("Could not write to " + staging.string() + ".");
            uint64_t left = p.entry->size, at = 0;
            bool ok = true;
            while (left && ok) {
                const uint32_t n = uint32_t(std::min<uint64_t>(left, buf.size()));
                ok = img.ReadAt(p.entry->offset + at, buf.data(), n) && std::fwrite(buf.data(), 1, n, f) == n;
                at += n;
                left -= n;
                if (ok) report(what, at);
            }
            if (std::fclose(f) != 0) ok = false;
            if (!ok) return abandon("The disc image could not be read, or the disk is full.");
        }
        done += p.outBytes;
    }
    std::vector<std::wstring> written;
    std::vector<std::string> skipped;
    for (const DlcPackage& p : dlcs) {
        const std::string what = "Installing downloadable content: " + N(p.display) + "...";
        if (!InstallDlc(p, W(staging.string()), [&](uint64_t w) { return report(what, w); }, written, err))
            skipped.push_back(N(p.display) + ": " + err);
        done += p.bytes;
    }

    Progress(80, "Installing Title Update 3 data...");
    if (!ExpandContainer([&](uint64_t off, void* b, uint32_t n) {
                             if (off + n > tuArchive.size()) return false;
                             std::memcpy(b, tuArchive.data() + off, n);
                             return true;
                         }, tuArchive.size(), tuExpanded, W((staging / "update" / "data100.bin").string()), {}, err))
        return abandon("Could not unpack the title update: " + err + ".");
    if (!WriteBytes((staging / "update" / "data100.ofs").string(), tuIndex.data(), tuIndex.size()) ||
        !WriteBytes((staging / "tekken.img").string(), image.data(), image.size()))
        return abandon("Could not write to " + staging.string() + " (the disk may be full).");

    // Complete: the staging folder becomes the game folder (rename(2) refuses an existing non-empty folder).
    if (fs::exists(fs::symlink_status(dest, ec))) return abandon("The game folder " + dest.string() + " appeared during the install.");
    fs::rename(staging, dest, ec);
    if (ec) return abandon("Could not rename " + staging.string() + " to " + dest.string() + ": " + ec.message());
    if (!skipped.empty()) {
        std::printf("Downloadable content left out (damaged or incomplete):\n");
        for (const auto& s : skipped) std::printf("  %s\n", s.c_str());
    }

    if (shaders) {
        const std::string game = (exeDir / "tekken_recomp").string();
        if (PrepareShaders(game, dest.string(), false, 82, 92)) PrepareShaders(game, dest.string(), true, 92, 99);
        else std::printf("(the game was not found next to ttt2_setup: it prepares its shaders at its first start)\n");
    }
    Progress(100, "Done. The game is in " + dest.string());
    return 0;
}
