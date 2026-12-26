#!/usr/bin/env bash
# Build the native Linux game (x86_64): its libraries, then port/ with CMake + Ninja.
#
#   tools/build_linux.sh [build folder]          (default: port/build-linux)
#
# Inputs, as for the Windows build (BUILDING.md): re/ppc (the generated C++), tools/XenonRecomp,
# tools/ffmpeg_dl/FFmpeg-n7.1 (LF line endings: a Linux checkout or the tarball), optionally
# tools/steamworks_sdk_165/sdk. Each can be elsewhere: TTT2_PPC_DIR, TTT2_XENON_DIR,
# TTT2_FFMPEG_SRC, TTT2_STEAMWORKS. Dependencies go to ${TTT2_DEPS:-~/.cache/ttt2-linux}:
#   SDL3 3.4.x (built from source when no system SDL3 >= 3.2 is found), vkd3d-shader 1.17
#   (D3DCompile), DXVK Native 1.9.2b + tools/patches (D3D11 on Vulkan, SDL3 windows).
# Packages (Ubuntu 24.04): clang ninja-build cmake meson glslang-tools pkg-config libssl-dev
#   libvulkan-dev bison flex libjson-perl mingw-w64-tools, and SDL3's build dependencies
#   (libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev
#   libwayland-dev wayland-protocols libdecor-0-dev libpulse-dev libpipewire-0.3-dev
#   libasound2-dev libudev-dev libdbus-1-dev libdrm-dev libgbm-dev libegl-dev).
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
build=${1:-$root/port/build-linux}
deps=${TTT2_DEPS:-${XDG_CACHE_HOME:-$HOME/.cache}/ttt2-linux}
jobs=${TTT2_BUILD_JOBS:-$(nproc)}
ppc=${TTT2_PPC_DIR:-$root/re/ppc}
xenon=${TTT2_XENON_DIR:-$root/tools/XenonRecomp}
ffsrc=${TTT2_FFMPEG_SRC:-$root/tools/ffmpeg_dl/FFmpeg-n7.1}
steam=${TTT2_STEAMWORKS:-$root/tools/steamworks_sdk_165/sdk}
mkdir -p "$deps"

# SDL3
sdl_prefix=""
if ! pkg-config --atleast-version=3.2.0 sdl3 2>/dev/null; then
    sdl_prefix=$deps/sdl3/install
    if [[ ! -f $sdl_prefix/lib/cmake/SDL3/SDL3Config.cmake ]]; then
        [[ -d $deps/sdl3/src ]] || git clone --depth 1 --branch release-3.4.18 https://github.com/libsdl-org/SDL.git "$deps/sdl3/src"
        cmake -S "$deps/sdl3/src" -B "$deps/sdl3/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_INSTALL_PREFIX="$sdl_prefix" -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
        cmake --build "$deps/sdl3/build" --target install -j "$jobs"
    fi
    export PKG_CONFIG_PATH="$sdl_prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
    export CMAKE_PREFIX_PATH="$sdl_prefix${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
    export LIBRARY_PATH="$sdl_prefix/lib${LIBRARY_PATH:+:$LIBRARY_PATH}"
    export CPATH="$sdl_prefix/include${CPATH:+:$CPATH}"
fi

# vkd3d-shader 1.17 (the release tarball carries its generated sources)
vkd3d=$deps/vkd3d
if [[ ! -f $vkd3d/install/lib/libvkd3d-shader.so ]]; then
    mkdir -p "$vkd3d/build"
    [[ -f $vkd3d/vkd3d-1.17.tar.xz ]] || curl -sSfL -o "$vkd3d/vkd3d-1.17.tar.xz" https://dl.winehq.org/vkd3d/source/vkd3d-1.17.tar.xz
    [[ -d $vkd3d/vkd3d-1.17 ]] || tar -C "$vkd3d" -xf "$vkd3d/vkd3d-1.17.tar.xz"
    widl=$(command -v widl || ls /usr/bin/*-widl 2>/dev/null | head -1 || true)
    (cd "$vkd3d/build" && WIDL="$widl" ../vkd3d-1.17/configure --prefix="$vkd3d/install" --disable-tests \
        --disable-demos --with-xcb=no --with-opengl=no --with-ncurses=no && make -j "$jobs" && make install)
fi

# DXVK Native 1.9.2b with this repository's patches (tools/prepare_dxvk_native.py)
dxvk_src=$(python3 "$root/tools/prepare_dxvk_native.py")
dxvk=$deps/dxvk
if [[ ! -f $dxvk/install/lib/x86_64-linux-gnu/libdxvk_d3d11.so && ! -f $dxvk/install/lib/libdxvk_d3d11.so ]]; then
    meson setup "$dxvk/build" "$dxvk_src" --buildtype release --prefix "$dxvk/install" -Denable_tests=false \
        -Denable_d3d9=false -Denable_d3d10=false -Ddxvk_native_wsi=sdl3
    ninja -C "$dxvk/build" -j "$jobs"
    meson install -C "$dxvk/build"
fi

# openh264 (BSD-2): the match video of the lounge's screen and of PAIR PLAY with a friend. Its assembler parts need nasm.
h264=$deps/openh264
if [[ ! -f $h264/libopenh264.a ]]; then
    [[ -d $h264 ]] || git clone --depth 1 --branch v2.6.0 https://github.com/cisco/openh264.git "$h264"
    make -C "$h264" -j "$jobs" OS=linux ARCH=x86_64 USE_ASM="$(command -v nasm >/dev/null && echo Yes || echo No)" BUILDTYPE=Release libopenh264.a
fi

# FFmpeg (XMA decoder only)
ffbuild=$deps/ffmpeg-build
[[ -f $ffbuild/config.h ]] || bash "$root/tools/configure_ffmpeg_linux.sh" "$ffsrc" "$ffbuild"

cmake -S "$root/port" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="${CC:-clang}" -DCMAKE_CXX_COMPILER="${CXX:-clang++}" \
    ${sdl_prefix:+-DCMAKE_PREFIX_PATH="$sdl_prefix"} \
    -DPPC_DIR="$ppc" -DXENON_UTILS="$xenon/XenonUtils" -DSIMDE_DIR="$xenon/thirdparty/simde" \
    -DFFMPEG_SRC="$ffsrc" -DFFMPEG_BUILD="$ffbuild" \
    -DTTT2_DXVK_NATIVE_ROOT="$dxvk/install" -DTTT2_DXVK_NATIVE_INCLUDE="$dxvk_src/include/native" \
    -DTTT2_OPENH264="$h264" -DTTT2_VKD3D_ROOT="$vkd3d/install" -DTTT2_STEAMWORKS="$steam"
cmake --build "$build" --target tekken_recomp -j "$jobs"
echo "Built $build/tekken_recomp"
