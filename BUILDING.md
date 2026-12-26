# Building from source

Most players just want the installer from [Releases](https://gitlab.com/octagram-labs-group/TTT2-Recomp/-/releases/permalink/latest).
This page is for developers.

This is a static recompilation, so building needs your own copy of the game too: the recompiled
C++ is generated on your machine from your `Default.xex` + Title Update 3, and is never stored in
this repository (neither is anything else from the disc or the updates).

## Requirements

- Visual Studio 2022 Build Tools (MSVC x64)
- LLVM/Clang (clang-cl)
- CMake + Ninja (the copies bundled with Visual Studio are fine)
- Python 3.10+ (Pillow for the image tools)

The scripts expect the checkout at `C:\ttt2` (a junction is fine: `mklink /J C:\ttt2 <checkout>`),
because some tools choke on spaces and parentheses in paths.

## Steps

1. **Your game files.** Put your disc's `Default.xex` at `re\Default.xex`, put your title updates in
   `Updates\`, and extract them to `re\extracted_tu\` with `python port\tools\stfs.py`.
2. **The recompiler.** Clone [XenonRecomp](https://github.com/hedge-dev/XenonRecomp) (`--recursive`)
   into `tools\XenonRecomp`, check out `ddd128b`, apply `tools\patches\XenonRecomp.patch`
   (`git apply`), and run `tools\build_xenonrecomp.cmd`.
3. **Generate the C++** (into `re\ppc\`):
   1. XenonAnalyse on the TU3-patched image, then `python port\tools\gen_missing_switches.py`
   2. `XenonRecomp re\recomp\tekken.toml tools\XenonRecomp\XenonUtils\ppc_context.h`
   3. `python port\tools\gen_missing_functions.py`, and re-run XenonRecomp until no `// ERROR`
      sites remain
   4. `python port\tools\debug_probes.py` (applies the runtime's generated-code patches)
   5. `python port\tools\check_recomp_acceptance.py`
   6. `python port\tools\gen_kernel_stubs.py`
4. **FFmpeg** n7.1 source in `tools\ffmpeg_dl\FFmpeg-n7.1`, configured as described at the top of
   `port\third_party\ffmpeg_xma\CMakeLists.txt` (XMA decoding only).
5. **Steamworks SDK** 1.65 in `tools\steamworks_sdk_165\sdk` (optional; without it the build has
   no Steam online).
6. **SDL3** VC development package (zlib licence) from
   [libsdl-org/SDL releases](https://github.com/libsdl-org/SDL/releases), unpacked as
   `tools\SDL3-3.4.18` (optional; without it DualShock 4 / DualSense pads are not read natively).
   Another version: `-DTTT2_SDL3=<folder>`.
7. **Discord Social SDK** (optional; Discord Join / invites) from the Discord Developer Portal,
   unpacked so that `tools\discord_social_sdk\include\discordpp.h` or
   `tools\DiscordSocialSdk-<version>\discord_social_sdk\include\discordpp.h` exists. It is not
   redistributable as source, so it never goes in the repository. Your Application ID goes into
   the build directory's cache, not the repository: add `-DTTT2_DISCORD_APP_ID=<id>` to one
   configure run (or leave it empty and set `[Discord] ApplicationId` in settings.ini).
   `-DTTT2_BUNDLE_DISCORD=OFF` leaves `discord_partner_sdk.dll` out of the installer.
8. **Build**: `tools\build_port.cmd build-o1 1 8 ON` (the game, `port\build-o1\tekken_recomp.exe`),
   then `tools\build_setup.cmd build-o1 8` (the installer, `port\build-o1\setup\ttt2_setup.exe`).
   How the installer works: [port/INSTALLER.md](port/INSTALLER.md).

## Running a development build

To run a build without regenerating the game files, install a release once and point the build
at it:

```
set TTT2_VFS_ROOT=<install folder>\game
port\build-o1\tekken_recomp.exe "<install folder>\game\tekken.img"
```

The development exe is a console program and logs to stderr; redirect it to a file
(`... > run.txt 2>&1`) for long runs. `TTT2_NET=loopback` keeps online play on this PC (two
instances, no Steam).

## Linux (x86_64)

A native Linux build of the same game and runtime. The Linux support comes from upstream PR #47 by
iotlineage (DXVK Native + vkd3d-shader, SDL3, the POSIX TLS and server-password code); the Windows
build is not affected by any of it. On Linux:

- **Graphics**: the same D3D11 renderer, on [DXVK Native](https://github.com/Joshua-Ashton/dxvk-native)
  1.9.2b (Vulkan) with the patches in `tools/patches/dxvk-*.patch`; HLSL is compiled by vkd3d-shader.
- **Window, input, sound**: SDL3. The Win32 calls the runtime makes (threads, locks, files, INI
  files, virtual memory with write watch, vectored exception handlers) are provided by
  `port/src/runtime/linux/` (`win32_compat.h`); XAudio2 and XInput are small shims on SDL3.
- **Match video** (the lounge's screen, PAIR PLAY with a friend): H.264 through openh264 2.6.0 (BSD-2, linked in;
  `lounge_video_linux.cpp`) where Windows uses Media Foundation; each shows the other's video.
- **Online**: the same code as on Windows (Steam lobbies, the Fighting Lounge, rollback, community
  servers) with the same protocol (`ttt2-fork-12-rollback`), meant to let Linux and Windows players
  meet; Linux-to-Windows play has not been tested yet. Steam runs in the game process (no helper
  process); it needs `libsteam_api.so` (Steamworks SDK `redistributable_bin/linux64`, copied next to
  the game) and a running Steam client.
- **Installer**: `ttt2_setup` (`port/src/setup/setup_linux.cpp`) builds the `game` folder from the
  player's disc image and Title Update 3 with the Windows installer's own code and checks (XDVDFS,
  STFS, the TU3 image and its SHA-1, the archive expansion, DLC), into `game.installing`, renamed at
  the end; then the game prepares its shaders. `tools/package_linux.sh` packs it with the launcher
  (`port/tools/ttt2.sh`: `--install`, file pickers through zenity / kdialog, `--desktop`).
- **Not on Linux**: the Windows installer's program-files payload, shortcuts and uninstaller, the in-game updater (Options -> UPDATES says so; new builds come
  from the releases page), Discord Join, the Fighting Lounge's 3D courtyard view (the lounge uses its
  menu list), PlayStation / keyboard button icons (the game's Xbox icons stay) and the Windows-only
  diagnostics (stack dumps of other threads, hardware data watchpoints).

### Steps

1. The generated C++ (`re/ppc`), XenonRecomp (`tools/XenonRecomp`), FFmpeg n7.1 source
   (`tools/ffmpeg_dl/FFmpeg-n7.1`, with LF line endings: a Linux `git clone --branch n7.1` or the
   tarball, not a Windows checkout) and optionally the Steamworks SDK (`tools/steamworks_sdk_165/sdk`),
   as in steps 1-5 above. The generated C++ can be made on Windows and copied over.
2. Packages (Ubuntu 24.04 names): `clang cmake ninja-build meson glslang-tools pkg-config libssl-dev
   libvulkan-dev bison flex libjson-perl mingw-w64-tools`, plus SDL3's build dependencies
   (`libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev
   libwayland-dev wayland-protocols libdecor-0-dev libpulse-dev libpipewire-0.3-dev libasound2-dev
   libudev-dev libdbus-1-dev libdrm-dev libgbm-dev libegl-dev`).
3. `tools/build_linux.sh [build folder]` builds SDL3 (when the system has none), vkd3d-shader 1.17, openh264
   (faster with `nasm` installed) and DXVK Native into `~/.cache/ttt2-linux`, configures FFmpeg, then the game:
   `port/build-linux/tekken_recomp`. The inputs can live elsewhere: `TTT2_PPC_DIR`, `TTT2_XENON_DIR`,
   `TTT2_FFMPEG_SRC`, `TTT2_STEAMWORKS`. Clang is required (the generated code uses Clang builtins);
   the recompiled code is built like the Windows release (`-O1 -march=x86-64-v2 -ffp-contract=off`,
   plus clang-cl's `-fno-strict-aliasing -fms-volatile`).

### Running

`port/build-linux/ttt2_setup <disc.iso> <TU3 file> <folder>/game` builds the game files (or use a Windows
install's `game` folder). Then point the game at them, as with a development build on Windows:

```
TTT2_VFS_ROOT=<install>/game TTT2_GPU_HW=1 port/build-linux/tekken_recomp <install>/game/tekken.img
```

Settings, saves and logs go to `$XDG_DATA_HOME/TTT2Recomp` (else `~/.local/share/TTT2Recomp`), the
Linux counterpart of `%LOCALAPPDATA%\TTT2Recomp`. Write watch (which guest pages the CPU wrote) keeps guest pages
read-only between writes, which can need many memory mappings: if the log says "write watch off"
(`vm.max_map_count` reached), raise that sysctl; the game still runs, with textures re-uploaded on
every use. DXVK and vkd3d-shader are found through the build's
run path; for a copy elsewhere put `libdxvk_d3d11.so`, `libdxvk_dxgi.so`, `libvkd3d-shader.so.1`
and `libsteam_api.so` next to the executable or in a `lib/` folder beside it (its run path has both).
