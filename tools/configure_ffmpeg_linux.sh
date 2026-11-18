#!/usr/bin/env bash
# Configure FFmpeg n7.1 for the Linux build's XMA decoder (port/third_party/ffmpeg_xma).
# Usage: tools/configure_ffmpeg_linux.sh [FFmpeg-n7.1 source] [output folder]
# Defaults: tools/ffmpeg_dl/FFmpeg-n7.1 -> tools/ffmpeg_dl/build-linux (CMake's FFMPEG_SRC / FFMPEG_BUILD).
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
src=$(cd -- "${1:-$root/tools/ffmpeg_dl/FFmpeg-n7.1}" && pwd)
out=${2:-$root/tools/ffmpeg_dl/build-linux}
mkdir -p "$out"
cd "$out"
"$src/configure" --target-os=linux --arch=x86_64 --cc="${CC:-clang}" \
    --disable-everything --disable-programs --disable-doc --disable-avdevice --disable-avformat \
    --disable-swresample --disable-swscale --disable-postproc --disable-avfilter --disable-network \
    --disable-asm --disable-debug --disable-autodetect \
    --enable-decoder=wmapro,xma1,xma2 --enable-parser=xma
echo "FFmpeg configured in $out"
