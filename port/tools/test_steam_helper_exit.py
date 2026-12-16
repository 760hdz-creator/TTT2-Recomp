"""The Steam helper process ends with the game.

The helper runs under the game's own name, so one left behind looks like a game that did not close (Task Manager).
It is started here without a game and without Steam (TTT2_STEAM_HELPER_FAKE=1), outside any job object, with its two
pipes and the process id of a stand-in "game":

  1. the stand-in ends while the pipes stay open -> the helper ends (it waits for that process);
  2. the pipe from the game closes while the stand-in lives -> the helper ends (end of its input);
  3. without a process id (a game of an older build) the helper still starts and ends with its pipe.

    python port/tools/test_steam_helper_exit.py [--exe port/build-o1/tekken_recomp.exe]
"""
import argparse, msvcrt, os, subprocess, sys, time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def start(exe, stand_in):
    """The helper with a pipe pair each way; returns (process, our write end, our read end)."""
    to_helper_r, to_helper_w = os.pipe()
    from_helper_r, from_helper_w = os.pipe()
    os.set_inheritable(to_helper_r, True)
    os.set_inheritable(from_helper_w, True)
    line = [str(exe), "--steam-bridge", "%X" % msvcrt.get_osfhandle(to_helper_r), "%X" % msvcrt.get_osfhandle(from_helper_w)]
    if stand_in is not None:
        line.append(str(stand_in.pid))
    env = dict(os.environ, TTT2_STEAM_HELPER_FAKE="1")
    helper = subprocess.Popen(line, env=env, close_fds=False, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                              stderr=subprocess.PIPE)
    os.close(to_helper_r)
    os.close(from_helper_w)
    return helper, to_helper_w, from_helper_r


def ready(read_end):
    """The helper's first frame (READY) has come: it is past its start."""
    return len(os.read(read_end, 5)) > 0


def ended(helper, seconds):
    try:
        helper.wait(seconds)
        return True
    except subprocess.TimeoutExpired:
        return False


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--exe", default=str(ROOT / "build-o1" / "tekken_recomp.exe"))
    args = parser.parse_args()
    exe = Path(args.exe)
    if not exe.exists():
        sys.exit("FAIL no game exe at %s" % exe)
    checks = 0

    def check(ok, what):
        nonlocal checks
        if not ok:
            sys.exit("FAIL " + what)
        checks += 1

    stand_in_line = [sys.executable, "-c", "import time; time.sleep(120)"]

    # 1. the game's process ends, its pipes still open (held here)
    stand_in = subprocess.Popen(stand_in_line)
    helper, write_end, read_end = start(exe, stand_in)
    try:
        check(ready(read_end), "the helper did not start")
        check(not ended(helper, 1.5), "the helper ended while its game ran")
        stand_in.kill()
        check(ended(helper, 5), "the helper outlived the game's process")
        check(b"the game's process ended" in helper.stderr.read(), "the helper did not say why it ended")
    finally:
        helper.kill(); stand_in.kill(); os.close(write_end); os.close(read_end)

    # 2. the game closes its pipe, its process still there
    stand_in = subprocess.Popen(stand_in_line)
    helper, write_end, read_end = start(exe, stand_in)
    try:
        check(ready(read_end), "the helper did not start (2)")
        os.close(write_end); write_end = None
        check(ended(helper, 5), "the helper outlived its pipe")
        check(helper.returncode == 0 and b"closed its pipe" in helper.stderr.read(), "the helper did not end by its pipe")
    finally:
        helper.kill(); stand_in.kill(); os.close(read_end)
        if write_end is not None:
            os.close(write_end)

    # 3. no process id in the command line
    helper, write_end, read_end = start(exe, None)
    try:
        check(ready(read_end), "the helper did not start without a process id")
        check(not ended(helper, 1.0), "the helper without a process id ended by itself")
        os.close(write_end); write_end = None
        check(ended(helper, 5), "the helper without a process id outlived its pipe")
    finally:
        helper.kill(); os.close(read_end)
        if write_end is not None:
            os.close(write_end)

    print("PASS %d Steam helper exit checks" % checks)


if __name__ == "__main__":
    main()
