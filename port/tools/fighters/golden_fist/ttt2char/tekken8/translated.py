"""Tekken 8's decompressor on a Linux computer whose processor is not an x86-64 one (ARM64).

The decompressor is the game's own x86-64 code (oodle.c), which such a processor cannot run by itself. Steam's games
run there in a translator, and so does oodle_helper, a small x86-64 program around oodle.c: it opens the player's
exe, then the importer hands it one compressed block after the other through its pipes (oodle_helper.c says how).

    ways()        how x86-64 programs can be started here, the best first:
                  - the kernel does it (a translator is registered with binfmt_misc), or the translator by its name
                    (FEX, box64, qemu-user): where memory pages have 4 KiB, as these translators expect them;
                  - muvm: a small virtual machine with 4 KiB pages for systems that have larger ones (Fedora Asahi
                    Remix on Apple's processors, 16 KiB), with the translator in it.
    available()   whether the decompressor can be run here: a way, and the helper (prebuilt, or Clang and LLD)
    Helper(exe)   the running helper: into() decompresses a block

muvm's first command becomes the virtual machine and its output goes nowhere; the next ones can have their pipes
passed on (-i) once the machine is up, which ends by itself with its last command. So `sleep` is started first, as
the one that brings it up (when one runs already, Steam's for example, it only sleeps there).

Written for this project (no third-party code).
"""
import filecmp
import os
import select
import shutil
import struct
import subprocess
import tempfile
import threading
import time

from .. import InputError, native

BINFMT = '/proc/sys/fs/binfmt_misc'
PAGE = 4096                                 # x86-64's page size
TRANSLATORS = ('FEX', 'FEXInterpreter', 'box64', 'qemu-x86_64', 'qemu-x86_64-static')
VIRTUAL_MACHINE = 'muvm'
MACHINE_UP = 90                             # seconds the virtual machine may take to be there
ANSWER = 30                                 # seconds the started helper may take to open the exe
KEEP_UP = 30                                # seconds the machine's first command keeps it up for the helper
MESSAGE_TAIL = 600                          # characters of the programs' messages an error quotes


def page_size():
    return os.sysconf('SC_PAGE_SIZE')


def _registered():
    """Whether the kernel hands x86-64 programs to a translator."""
    try:
        return any('x86_64' in n or 'x86-64' in n or 'box64' in n for n in os.listdir(BINFMT))
    except OSError:
        return False


def ways():
    """[command an x86-64 program is started with] (an empty one: the program itself)."""
    found = []
    if page_size() == PAGE:
        if _registered():
            found.append([])
        found += [[path] for path in map(shutil.which, TRANSLATORS) if path]
    machine = shutil.which(VIRTUAL_MACHINE)
    if machine:
        found.append([machine, '-i', '--'])
    return found


def available():
    return bool(ways()) and bool(native.prebuilt('oodle_helper') or native.cross_compiler())


def helper_path(virtual_machine=False):
    """The helper, built when the launcher's kit does not have it. The virtual machine sees the system's folders but
    not the ones mounted for this user (the launcher's AppImage): it gets a copy in the cache."""
    path = native.build('oodle_helper', os.path.join('tekken8', 'oodle_helper.c'), kind='x86-64',
                        dependencies=[os.path.join('tekken8', n) for n in ('oodle.c', 'oodle_alone.h')])
    if not virtual_machine or path == native.output_path('oodle_helper', 'x86-64'):
        return path
    copy = os.path.join(native.CACHE, 'oodle_helper.copy')
    if not (os.path.isfile(copy) and filecmp.cmp(path, copy, shallow=False)):
        os.makedirs(native.CACHE, exist_ok=True)
        fd, tmp = tempfile.mkstemp(prefix='.oodle_helper.', dir=native.CACHE)
        os.close(fd)
        try:
            shutil.copyfile(path, tmp)
            os.chmod(tmp, 0o755)
            os.replace(tmp, copy)
        finally:
            if os.path.exists(tmp):
                os.unlink(tmp)
    return copy


_machines = []                              # the virtual machine's first commands, which may outlive the helper


class _Ended(Exception):
    """The helper ended, or did not answer."""


class Helper:
    """The helper with the decompressor of `exe` ready. One block at a time, from any thread."""

    def __init__(self, exe):
        self._lock = threading.Lock()
        self._process = None
        why = []
        for way in ways():
            machine = os.path.basename(way[0]) == VIRTUAL_MACHINE if way else False
            try:
                refused = self._start(way, machine, exe)
            except (OSError, _Ended) as e:
                why.append('%s: %s' % (' '.join(way) or 'started by the kernel', e))
                continue
            if refused:
                self.close()
                raise InputError('Tekken 8\'s decompressor could not be loaded from %s (%s): verify the integrity of '
                                 'Tekken 8\'s files in Steam; if this persists, the game update changed it and the '
                                 'importer needs an update' % (exe, refused))
            return
        raise InputError('Tekken 8\'s files are unpacked by its own x86-64 code, and this computer\'s translator for '
                         'x86-64 programs could not run it (%s). Its fighters can be added on an x86-64 PC, exported '
                         'there and imported here.' % ('; '.join(why) or 'there is none'))

    # ------------------------------------------------------------------------------------------- starting
    def _start(self, way, machine, exe):
        """Start it; "" when it is ready, else why the decompressor cannot be loaded. _Ended: it did not run."""
        command = way + [helper_path(machine), os.path.abspath(exe)]
        if not machine:
            return self._greeting(command)
        deadline = time.monotonic() + MACHINE_UP
        with tempfile.TemporaryFile() as messages:
            # (a session of its own: what the player starts in this machine meanwhile does not end with the importer)
            first = subprocess.Popen([way[0], '--', 'sleep', str(KEEP_UP)], stdin=subprocess.DEVNULL,
                                     stdout=subprocess.DEVNULL, stderr=messages, start_new_session=True)
            _machines.append(first)
            while True:
                time.sleep(0.5)
                try:
                    return self._greeting(command)
                except _Ended:
                    if first.poll():
                        raise _Ended(_tail(messages) or 'ended with code %d' % first.returncode) from None
                    if time.monotonic() > deadline:
                        raise

    def _greeting(self, command):
        self._messages = tempfile.TemporaryFile()
        try:
            self._process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                             stderr=self._messages, bufsize=0)
        except OSError:
            self._messages.close()
            raise
        try:
            length, = struct.unpack('<I', self._get(4, ANSWER))
            if length > 4096:                                   # (something else wrote to its output)
                raise _Ended('not the helper\'s answer')
            return self._get(length, ANSWER).decode('utf-8', 'replace')
        except _Ended:
            self.close()
            raise

    # ------------------------------------------------------------------------------------------- talking
    def _get(self, n, seconds=None):
        data = bytearray(n)
        self._get_into(memoryview(data), seconds)
        return bytes(data)

    def _get_into(self, view, seconds=None):
        out = self._process.stdout
        while len(view):
            if seconds is not None and not select.select([out], [], [], seconds)[0]:
                raise _Ended('no answer in %d seconds' % seconds)
            got = out.readinto(view)
            if not got:
                raise _Ended(_tail(self._messages) or 'it ended')
            view = view[got:]

    def _put(self, view):
        view = memoryview(view)
        while len(view):
            view = view[self._process.stdin.write(view):]

    def into(self, src, dst):
        """Decompress `src` into all of `dst` (memoryviews of bytes); why not, or None when it is done."""
        with self._lock:
            if self._process is None:
                raise IOError('the helper that unpacks Tekken 8\'s files is not running')
            try:
                self._put(struct.pack('<II', len(src), len(dst)) + bytes(src))
                result, = struct.unpack('<i', self._get(4))
                if result == len(dst):
                    self._get_into(dst)
                    return None
                length, = struct.unpack('<I', self._get(4))
                return self._get(length).decode('utf-8', 'replace')
            except (OSError, _Ended) as e:
                self.close()
                raise IOError('the helper that unpacks Tekken 8\'s files stopped (%s)' % e) from None

    def close(self):
        p, self._process = self._process, None
        if p is None:
            return
        for pipe in (p.stdin, p.stdout):
            try:
                pipe.close()
            except OSError:
                pass
        try:
            p.wait(2)                                           # (it ends when its input does)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
        self._messages.close()


def _tail(messages):
    messages.seek(0)
    return messages.read().decode('utf-8', 'replace').strip()[-MESSAGE_TAIL:]
