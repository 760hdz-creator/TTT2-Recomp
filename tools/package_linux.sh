#!/usr/bin/env bash
# Package a Linux build as a release archive: ttt2-<version>-linux-x86_64.tar.gz
#
#   tools/package_linux.sh [build folder] [output folder]
#
# The archive holds the game (stripped), the shared libraries it needs that a distribution may lack (SDL3,
# DXVK Native, vkd3d-shader, Steam API) in lib/ (the game's run path has $ORIGIN/lib), their licenses, the
# installer (ttt2_setup: the game folder from the player's own disc image and title update), the launcher
# (port/tools/ttt2.sh), the icon and the Linux read-me. The game files themselves are never included.
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
build="${1:-$root/port/build-linux}"
out="${2:-$PWD}"
exe="$build/tekken_recomp"
[ -x "$exe" ] || { echo "no $exe: build first (tools/build_linux.sh)"; exit 1; }

version="$(tr -d '\r' < "$root/port/CMakeLists.txt" | sed -n 's/^set(TTT2_VERSION "\(.*\)")/\1/p')"
[ -n "$version" ] || { echo "TTT2_VERSION not found in port/CMakeLists.txt"; exit 1; }
name="ttt2-$version-linux-x86_64"
stage="$(mktemp -d)"
dir="$stage/$name"
mkdir -p "$dir/lib" "$dir/licenses"

# The game, stripped (the build keeps symbols for crash reports during development).
strip -o "$dir/tekken_recomp" "$exe"
# Only the archive's own folders on the run path, not this build machine's dependency folders.
patchelf --set-rpath '$ORIGIN:$ORIGIN/lib' "$dir/tekken_recomp"

# Each library ldd resolves for the game, copied by its soname.
lib_of() { ldd "$exe" | awk -v n="$1" '$1 == n { print $3 }'; }
for so in libSDL3.so.0 libdxvk_d3d11.so libdxvk_dxgi.so libvkd3d-shader.so.1 libsteam_api.so; do
    path="$(lib_of "$so")"
    [ -n "$path" ] && [ -f "$path" ] || { echo "ldd does not resolve $so for $exe"; exit 1; }
    cp -L "$path" "$dir/lib/$so"
done
strip --strip-unneeded "$dir/lib/libSDL3.so.0" "$dir/lib/libdxvk_d3d11.so" "$dir/lib/libdxvk_dxgi.so" \
    "$dir/lib/libvkd3d-shader.so.1"

# Licenses of what the archive carries (FFmpeg is linked into the game, as on Windows).
cache="${XDG_CACHE_HOME:-$HOME/.cache}"
lic() { # <name> <candidates...>: the first existing file
    local n="$1"; shift
    for f in "$@"; do [ -f "$f" ] && { cp "$f" "$dir/licenses/$n"; return; }; done
    echo "warning: no license file found for $n"
}
lic SDL3.txt "${TTT2_SDL3_SRC:-$HOME/ttt2-deps/sdl3/src}/LICENSE.txt"
lic DXVK.txt "$(python3 "$root/tools/prepare_dxvk_native.py" 2>/dev/null)/LICENSE" \
    $(ls -d "$cache"/ttt2-platform/shared-dxvk/source-*/LICENSE 2>/dev/null | head -1)
lic vkd3d.txt $(ls "$HOME"/ttt2-deps/vkd3d/vkd3d-*/COPYING 2>/dev/null | head -1)
lic openh264.txt "$HOME/ttt2-deps/openh264/LICENSE" "$cache/ttt2-linux/openh264/LICENSE"
lic FFmpeg.txt "${TTT2_FFMPEG_SRC:-$root/tools/ffmpeg_dl/FFmpeg-n7.1}/COPYING.LGPLv2.1" \
    $(ls "$HOME"/ttt2-inputs/tools/ffmpeg_dl/FFmpeg-n7.1/COPYING.LGPLv2.1 2>/dev/null | head -1)

# The installer (the game folder from the player's disc image + Title Update 3), the launcher and the icon.
setup="$build/ttt2_setup"
[ -x "$setup" ] || { echo "no $setup: build it first (cmake --build $build --target ttt2_setup)"; exit 1; }
strip -o "$dir/ttt2_setup" "$setup"
cp "$root/port/tools/ttt2.sh" "$dir/ttt2.sh"
# The 256-pixel image of the game's icon (a PNG inside port/src/setup/ttt2.ico).
python3 - "$root/port/src/setup/ttt2.ico" "$dir/ttt2.png" <<'PY'
import struct, sys
d = open(sys.argv[1], 'rb').read()
best = max((struct.unpack_from('<BBBBHHII', d, 6 + 16 * i) for i in range(struct.unpack_from('<H', d, 4)[0])),
           key=lambda e: e[0] or 256)
open(sys.argv[2], 'wb').write(d[best[7]:best[7] + best[6]])
PY
chmod +x "$dir/ttt2.sh" "$dir/tekken_recomp" "$dir/ttt2_setup"
cp "$root/port/tools/dist_README_linux.txt" "$dir/README.txt"

mkdir -p "$out"
tar -C "$stage" -czf "$out/$name.tar.gz" "$name"
rm -rf "$stage"
echo "$out/$name.tar.gz"
