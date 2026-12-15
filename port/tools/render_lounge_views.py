"""Build the offscreen lounge tool and render the in-engine views of a level GLB (no window, no screen capture).

python port/tools/render_lounge_views.py --work-dir <existing dir> [--out <dir>] [--size 1600 900]
The tool also checks state restore, resize and re-initialisation; a failure there fails this script.
"""
import argparse
from pathlib import Path
import subprocess

from test_vcmpgtuh import compile_one

ROOT = Path(__file__).resolve().parents[2]
KERNEL = ROOT / "port/src/runtime/kernel"
ENV = ROOT / "lounge/environments/temple_courtyard"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-dir", type=Path, required=True)
    parser.add_argument("--glb", type=Path, default=ENV / "temple_courtyard.glb")
    parser.add_argument("--out", type=Path, default=ENV / "engine_views")
    parser.add_argument("--size", type=int, nargs=2, default=[1600, 900])
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    source = (Path(__file__).parent / "lounge_shot.cpp").read_text(encoding="utf-8")
    exe = compile_one(args.work_dir, "lounge_shot", source, [KERNEL],
                      "/link d3d11.lib d3dcompiler.lib dxguid.lib windowscodecs.lib ole32.lib gdi32.lib user32.lib")
    result = subprocess.run([str(exe), str(args.glb), str(args.out), str(args.size[0]), str(args.size[1])], capture_output=True, text=True)
    print(result.stdout + result.stderr, end="")
    result.check_returncode()


if __name__ == "__main__":
    main()
