"""Run the lounge Blender pipeline from system Python: generate + export, validate, render previews.

Blender's launcher returns before Blender has finished, so each stage is watched through a unique completion file
with a timeout. A stage that fails or hangs stops the pipeline with its error text.

python tools/lounge_blender/run_pipeline.py [--skip-previews] [--timeout 600]
"""
import argparse
import json
import os
import subprocess
import sys
import time
import uuid
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
ENV = ROOT / "lounge/environments/temple_courtyard"


def blender():
    for candidate in (os.environ.get("BLENDER"), Path(os.environ.get("LOCALAPPDATA", "")) / "Microsoft/WindowsApps/blender-launcher.exe"):
        if candidate and Path(candidate).exists():
            return str(candidate)
    raise SystemExit("Blender not found: set BLENDER to blender.exe or blender-launcher.exe")


def stage(name, command, timeout, log_dir):
    done = log_dir / ("%s-%s.done.json" % (name, uuid.uuid4().hex[:8]))
    log = log_dir / (name + ".log")
    start = time.time()
    with open(log, "w", encoding="utf-8", errors="replace") as out:
        process = subprocess.Popen(command + ["--done", str(done)], stdout=out, stderr=subprocess.STDOUT)
        while not done.exists():
            if time.time() - start > timeout:
                process.kill()
                raise SystemExit("%s: no completion file after %d s (log: %s)" % (name, timeout, log))
            time.sleep(0.5)
    result = json.loads(done.read_text(encoding="utf-8"))
    done.unlink()
    if not result.get("ok"):
        (log_dir / (name + ".error.log")).write_text(result.get("error", "unknown error"), encoding="utf-8")
        raise SystemExit("%s failed:\n%s" % (name, result.get("error")))
    print("%s: ok in %.1f s %s" % (name, time.time() - start, {k: v for k, v in result.items() if k not in ("ok", "previews")}))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--skip-previews", action="store_true")
    parser.add_argument("--timeout", type=int, default=600)
    args = parser.parse_args()
    logs = ENV / "logs"
    logs.mkdir(parents=True, exist_ok=True)
    blend = ENV / "source/temple_courtyard.blend"
    glb = ENV / "temple_courtyard.glb"
    # Blender prints a script's syntax error to a console that is gone before anyone reads it, and then no completion
    # file ever appears: compile every stage script here first
    import py_compile
    for script in sorted(HERE.glob("*.py")):
        py_compile.compile(str(script), doraise=True)
    exe = blender()
    import generate_textures
    print("textures: %d sets" % generate_textures.generate(ENV / "textures"))
    stage("generate", [exe, "-b", "--factory-startup", "--python", str(HERE / "generate_lounge.py"), "--",
                       "--blend", str(blend), "--glb", str(glb)], args.timeout, logs)
    subprocess.run([sys.executable, str(HERE / "validate_lounge.py"), str(glb)], check=True)
    if not args.skip_previews:
        stage("previews", [exe, "-b", "--factory-startup", str(blend), "--python", str(HERE / "render_previews.py"), "--",
                           "--out", str(ENV / "previews")], args.timeout, logs)


if __name__ == "__main__":
    main()
