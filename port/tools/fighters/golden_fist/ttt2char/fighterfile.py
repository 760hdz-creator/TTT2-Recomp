"""Finished fighters in one file, to take them from one of the player's computers to another: import_character.py
--export writes it, --import puts its fighters into the characters folder, launcher.py file says what is in it. The
file holds the packs as they are (pack.py: finished files, the same on every computer), never anything of the Wii U
game, of the games' installations or of what was saved from them; it holds files made from the player's own games, so it
is for the player's own computers only.

The file is a zip archive (deflate, zip64 where needed), NAME_END at the end of its name:
    packs/<code>/<file>        every file of each fighter's pack
    manifest.json              {"kind": KIND, "version": VERSION, "launcher": "<version>" | null, "date": "YYYY-MM-DD",
                               "pack_format": pack.PACK_FORMAT, "size": the bytes of all files,
                               "fighters": [{"code", "name" (the importer's), "display", "place", "donor", "format",
                                 "revision", "look", "outfits", "stand_in", "without_subtitles",
                                 "subtitle_languages", "files": {"<file>": [bytes, "<SHA-256>"]}}]}
                               (written last: a file's check sums are made as it is read, once)
What all added fighters share (shared/) is not in it: it is made for the packs a computer has (shared.py), from the
copies each pack keeps of its game's pictures (source/): a pack without them is not exported.

A pack's files are made for its place (pack.place: model, texture, move and sound ids, its picture's cell), so a
fighter keeps its place on the other computer, and cannot go where another fighter already has that place (plan()).

open_file() checks all of it before anything is written: the file is refused (Refused) unless it is whole, of a
version this importer knows, and holds exactly the files its manifest lists, by names that stay in their pack's folder
on every system. What each fighter's character.ini says must be what the manifest says. unpack() then makes each
pack whole beside its place (.<code>.part), checks every file's check sum, and only then swaps it in
(pack.put_in_place): an import that stops leaves no half pack, and the packs that were there as they were.

Standard library only (exporting and checking a file work without numpy and without any game)."""
import contextlib
import datetime
import errno
import hashlib
import json
import os
import re
import shutil
import stat
import struct
import zipfile
import zlib

from . import InputError, pack, signals
from .characters import CHARACTERS, definition
from .texts import tr

KIND = 'golden-fist-fighters'
VERSION = 1                     # of this file format: a newer one is refused
NAME_END = '.fighters'
MANIFEST = 'manifest.json'
MAX_MANIFEST = 32 << 20         # bytes
MAX_FILES = 5000                # files of one pack
MAX_FILE = 200 * 10 ** 6        # bytes of one file
MAX_PACK = 500 * 10 ** 6        # bytes of one pack
MAX_INI = 64 << 10
MAX_NAME = 120                  # letters of a file's name in its pack
MAX_DIRECTORY = 256 << 20       # bytes of the archive's list of files
PART = re.compile(r'[A-Za-z0-9_-](?:[A-Za-z0-9._-]*[A-Za-z0-9_-])?')
RESERVED = re.compile(r'(?i)(con|prn|aux|nul|com[0-9]|lpt[0-9])(\..*)?')   # (Windows' device names)
NOT_IN_PACKS = ('keys', pack.SHARED)    # (the title's entries: the port would join a pack's to shared/'s)
CHUNK = 1 << 20
SHARED_ROOM = 300 * 10 ** 6     # bytes: shared/ made again beside the one there
TIME = (1980, 1, 1, 0, 0, 0)


class Refused(InputError):
    """A file that is not imported: kind is 'missing', 'not_ours', 'bad', 'newer' or 'older'."""

    def __init__(self, kind, text):
        super().__init__(text)
        self.kind = kind


def _bad(path, why):
    return Refused('bad', tr('worker.file_bad', '{file} is damaged, or was not made by Golden Fist Launcher ({why}). '
                                                'Copy it again, or export it again.', file=os.path.basename(path),
                             why=why))


def size_text(size):
    return '%.1f GB' % (size / 1e9) if size >= 1e9 else '%d MB' % max(1, round(size / 1e6))


def full_text(folder, size=None):
    """What to say of a folder without the room needed (size: how many bytes are)."""
    if size is None:
        return tr('worker.file_disk_full', 'There is no room left in {folder}: make some and try again.',
                  folder=folder)
    return tr('worker.file_no_room', '{folder} needs {size} of free space for this: make room and try again.',
              folder=folder, size=size_text(size))


def free_space(folder):
    """The bytes free where `folder` is or will be made, or None when that cannot be told."""
    folder = os.path.abspath(folder)
    while not os.path.isdir(folder) and os.path.dirname(folder) != folder:
        folder = os.path.dirname(folder)
    try:
        return shutil.disk_usage(folder).free
    except OSError:
        return None


@contextlib.contextmanager
def _writing(folder):
    """A full disk said in plain words."""
    try:
        yield
    except OSError as error:
        if error.errno in (errno.ENOSPC, getattr(errno, 'EDQUOT', errno.ENOSPC)):
            raise InputError(full_text(folder)) from error
        raise


def known():
    """{code: the importer's name} of the fighters this importer has."""
    return {definition(name).CODE: name for name in CHARACTERS}


def display_of(d):
    return d.NAME.split(' (')[0]


# ---------------------------------------------------------------------------------------------------- writing
def exportable(folder, packs=None):
    """({importer's name: (place, pack)} of the added fighters a file can hold, {name: why not} of the others there)."""
    packs = pack.installed(folder) if packs is None else packs
    current = {p['code']: (k, p) for k, p in pack.loaded(packs)}
    names, can, cannot = known(), {}, {}
    for p in packs:
        name = names.get(p['code'])
        if name is None or name in cannot or name in can:
            continue
        d = definition(name)
        if p['code'] not in current:
            cannot[name] = tr('worker.export_newer', 'It was made by a newer version: update Golden Fist Launcher '
                                                     'first.') if p['newer'] else \
                tr('worker.export_older', 'It was made by an older version: update it first.')
        elif not pack.carries_source(current[p['code']][1]['path'], d) or \
                current[p['code']][1]['slot'] != current[p['code']][0]:
            cannot[name] = tr('worker.export_older', 'It was made by an older version: update it first.')
        else:
            can[name] = current[p['code']]
    return can, cannot


def lacks(p, d):
    """Why an added fighter (pack.installed p) should be updated before it is exported, or None: its pack is an older
    revision, has no subtitles, or fights with its stand-in's moves."""
    if p['revision'] < pack.revision(d):
        return 'it was made by an older version'
    if p['without_subtitles']:
        return 'it was made without its subtitles'
    if p['stand_in']:
        return 'it fights with its stand-in\'s moves'
    return None


def _names_of(path):
    """(the files of pack folder `path`, the ones left out: names a pack's file never has)."""
    names, left = [], []
    for top, folders, files in os.walk(path):
        folders.sort()
        for name in sorted(files):
            rel = os.path.relpath(os.path.join(top, name), path).replace(os.sep, '/')
            (names if not _unsafe(rel) and os.path.isfile(os.path.join(top, name)) else left).append(rel)
    return names, left


def target_file(path):
    """Where --export FILE writes: FILE, or in FILE when it is a folder, a name with today's date."""
    path = os.path.abspath(os.path.expanduser(path))
    if not os.path.isdir(path):
        return path
    base, n = 'golden-fist-%s' % datetime.date.today().isoformat(), 1
    while True:
        file = os.path.join(path, base + ('' if n == 1 else '-%d' % n) + NAME_END)
        if not os.path.lexists(file):
            return file
        n += 1


def export(folder, names, path, launcher=None, step=lambda *words: None, log=print):
    """Writes the fighters `names` (exportable() ones) of characters folder `folder` into file `path`: whole in
    <path>.part first, which then gets its name. step('fighter', name, i, n), step('progress', done, total, 'packing')
    (KiB), step('added', name), step('finish'). -> the file's size."""
    can, _ = exportable(folder)
    chosen = [(name,) + can[name] for name in names]
    if os.path.lexists(path) and not is_fighter_file(path):
        raise InputError(tr('worker.export_exists', '{file} is there already and holds no fighters: choose another '
                                                    'name.', file=path))
    listed = {}
    for name, _, p in chosen:
        listed[name], left = _names_of(p['path'])
        if left:
            log('Left out of %s: %s (no file of a pack)' % (name, ', '.join(left[:5]) + (', ...' if left[5:] else '')))
    sizes = {name: sum(os.path.getsize(os.path.join(p['path'], *f.split('/'))) for f in listed[name])
             for name, _, p in chosen}
    where = os.path.dirname(path)
    if not os.path.isdir(where):
        raise InputError(tr('worker.export_no_folder', 'There is no folder {folder}.', folder=where))
    free = free_space(where)
    if free is not None and free < sum(sizes.values()) * 0.3:       # (they pack to about half)
        raise InputError(full_text(where, sum(sizes.values()) // 2))
    manifest = {'kind': KIND, 'version': VERSION, 'launcher': launcher, 'date': datetime.date.today().isoformat(),
                'pack_format': pack.PACK_FORMAT, 'size': 0, 'fighters': []}
    part = path + '.part'
    try:
        with _writing(where), open(part, 'wb') as out:
            with _zip_writing(out) as archive:
                for i, (name, place, p) in enumerate(chosen):
                    step('fighter', name, i + 1, len(chosen))
                    d, done, files = definition(name), 0, {}
                    for file in listed[name]:
                        source = os.path.join(p['path'], *file.split('/'))
                        info = _info('packs/%s/%s' % (p['code'], file))
                        info.file_size = os.path.getsize(source)
                        digest, size = hashlib.sha256(), 0
                        with open(source, 'rb') as f, archive.open(info, 'w') as member:
                            while data := f.read(CHUNK):
                                digest.update(data)
                                member.write(data)
                                size += len(data)
                                done += len(data)
                                step('progress', done >> 10, max(1, sizes[name] >> 10), 'packing')
                        files[file] = [size, digest.hexdigest()]
                    manifest['fighters'].append({
                        'code': p['code'], 'name': name, 'display': display_of(d), 'place': place, 'donor': p['donor'],
                        'format': p['format'], 'revision': p['revision'], 'look': p['look'], 'outfits': p['outfits'],
                        'stand_in': p['stand_in'], 'without_subtitles': p['without_subtitles'],
                        'subtitle_languages': None if p['subtitle_languages'] is None
                        else list(p['subtitle_languages']), 'files': files})
                    manifest['size'] += sum(size for size, _ in files.values())
                    step('added', name)
                step('finish')
                archive.writestr(_info(MANIFEST), json.dumps(manifest, indent=1).encode('utf-8'))
            out.flush()
            os.fsync(out.fileno())              # (a USB stick: whole on it before it is said to be)
        with open_file(part):                   # (never a file that --import would refuse)
            pass
        with signals.deferred():
            os.replace(part, path)
    finally:
        with contextlib.suppress(OSError):
            os.remove(part)
    return os.path.getsize(path)


@contextlib.contextmanager
def _zip_writing(out):
    """A zip written into `out`. Stopped half way (a stop can land in the zip's
    own code, as a file in it closes), the archive is left as it is: the part
    file is removed anyway, and a close that fails on the file left open must
    not hide why it stopped."""
    archive = zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED, allowZip64=True, compresslevel=6)
    try:
        yield archive
    except BaseException:
        with contextlib.suppress(Exception):
            archive.close()
        raise
    archive.close()


def _info(name):
    info = zipfile.ZipInfo(name, TIME)
    info.compress_type = zipfile.ZIP_DEFLATED
    info.external_attr = (stat.S_IFREG | 0o644) << 16
    info.create_system = 3
    return info


# ---------------------------------------------------------------------------------------------------- reading
def is_fighter_file(path):
    """Whether `path` is a file --export wrote (so that a new one may take its place)."""
    try:
        with open_file(path):
            return True
    except Refused as error:
        return error.kind in ('newer', 'older')
    except (InputError, OSError):
        return False


def _unsafe(name):
    """Why `name` is no pack file's name ("art/portrait_l.nut"), or None. (Links, absolute paths, "..", backslashes
    and device names all fail these.)"""
    parts = name.split('/')
    if len(name) > MAX_NAME or len(parts) > 3 or not all(PART.fullmatch(p) for p in parts) or \
            any(RESERVED.fullmatch(p) for p in parts):
        return 'a file name no pack has'
    if len(parts) > 1 and parts[0].lower() in NOT_IN_PACKS:
        return 'a folder no pack has'
    return None


class FighterFile:
    """An open file (open_file): path, size (its own bytes), launcher, date, and fighters, a list of dicts: the
    manifest's entries as checked, with name (None: a fighter this importer does not know), display, size (its files'
    bytes) and files {name: (bytes, SHA-256)}."""

    def __init__(self, path, stream):
        self.path, self.stream = path, stream
        self.size = os.fstat(stream.fileno()).st_size
        self._check_directory()
        try:
            self.archive = zipfile.ZipFile(stream)
            members = self.archive.infolist()
        except (zipfile.BadZipFile, ValueError, struct.error, EOFError, NotImplementedError, UnicodeError) as error:
            raise self._unreadable(error)
        self.members = {}
        for info in members:
            if info.filename != info.orig_filename:         # (a NUL; on Windows, a backslash)
                raise self.bad('a file name no pack has')
            if info.filename in self.members:
                raise self.bad('a file is in it twice')
            if not 0 <= info.header_offset <= self.size - 30:       # (30: a member's own header)
                raise self.bad('a file in it starts outside it')     # (a damaged end record; the seek would fail)
            kind = stat.S_IFMT(info.external_attr >> 16)
            if info.is_dir() or kind not in (0, stat.S_IFREG) or info.flag_bits & 1 or \
                    info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
                raise self.bad('it holds something that is no plain file')
            self.members[info.filename] = info
        self._read_manifest()

    def bad(self, why):
        return _bad(self.path, why)

    def _unreadable(self, error):
        self.stream.seek(0)
        if self.stream.read(4) == b'PK\3\4':
            return self.bad('%s: %s' % (type(error).__name__, error) if str(error) else type(error).__name__)
        return self._not_ours()

    def _not_ours(self):
        return Refused('not_ours', tr('worker.file_not_ours', '{file} is no file of fighters that Golden Fist Launcher '
                                                              'exported.', file=os.path.basename(self.path)))

    def _check_directory(self):
        """The archive's end record: how long its list of files is, before zipfile reads that whole."""
        tail_size = min(self.size, 22 + 0xFFFF)
        self.stream.seek(self.size - tail_size)
        tail = self.stream.read(tail_size)
        at = tail.rfind(b'PK\5\6')
        if at < 0 or len(tail) - at < 22:
            raise self._unreadable(EOFError('it has no end'))
        length = struct.unpack_from('<L', tail, at + 12)[0]
        locator = self.size - tail_size + at - 20
        if length == 0xFFFFFFFF and locator >= 0:
            self.stream.seek(locator)
            found = self.stream.read(20)
            if found[:4] == b'PK\6\7':
                self.stream.seek(min(struct.unpack_from('<Q', found, 8)[0], self.size))
                record = self.stream.read(56)
                length = struct.unpack_from('<Q', record, 40)[0] if len(record) == 56 else length
        if length > min(MAX_DIRECTORY, self.size):
            raise self.bad('its list of files is too long')

    def _read(self, name, limit):
        """A small member's bytes, checked to be as many as the archive says and no more than `limit`."""
        info = self.members[name]
        if info.file_size > limit:
            raise self.bad('%s is too long' % name)
        try:
            with self.archive.open(info) as f:
                data = f.read(info.file_size + 1)
        except READ_ERRORS as error:
            raise self.bad('%s: %s' % (name, error)) from error
        if len(data) != info.file_size:
            raise self.bad('%s is not as long as said' % name)
        return data

    def _read_manifest(self):
        if MANIFEST not in self.members:
            raise self._not_ours()
        try:
            m = json.loads(self._read(MANIFEST, MAX_MANIFEST).decode('utf-8'))
        except (ValueError, RecursionError) as error:
            raise self.bad('its list cannot be read') from error
        if not isinstance(m, dict) or m.get('kind') != KIND:
            raise self._not_ours()
        version, pack_format = m.get('version'), m.get('pack_format')
        if not _count(version, 1 << 31) or not _count(pack_format, 1 << 31):
            raise self.bad('its list names no version')
        if version > VERSION or pack_format > pack.PACK_FORMAT:
            raise Refused('newer', tr('worker.file_newer', '{file} was exported by a newer Golden Fist Launcher: update '
                                                           'the launcher on this computer first.',
                                      file=os.path.basename(self.path)))
        if pack_format < pack.PACK_FORMAT:
            raise Refused('older', tr('worker.file_older', '{file} was exported by an older Golden Fist Launcher, and '
                                                           'its fighters no longer work. On the computer with the '
                                                           'games, update the launcher and the fighters and export '
                                                           'them again.', file=os.path.basename(self.path)))
        self.launcher = m['launcher'] if _word(m.get('launcher')) else None
        self.date = m['date'] if _word(m.get('date')) else None
        listed = m.get('fighters')
        if not isinstance(listed, list) or not 0 < len(listed) <= pack.MAX_FIGHTERS:
            raise self.bad('it lists no fighters')
        self.fighters = [self._fighter(entry, m) for entry in listed]
        for key in ('code', 'place'):
            if len({f[key] for f in self.fighters}) != len(self.fighters):
                raise self.bad('two of its fighters have the same %s' % key)
        expected = {MANIFEST}
        for f in self.fighters:
            for name, (size, _) in f['files'].items():
                member = 'packs/%s/%s' % (f['code'], name)
                expected.add(member)
                if member not in self.members:
                    raise self.bad('%s is missing' % member)
                if self.members[member].file_size != size:
                    raise self.bad('%s is not as long as said' % member)
        if len(expected) != len(self.members):
            raise self.bad('it holds files its list does not name')
        for f in self.fighters:
            self._check_ini(f)

    def _fighter(self, entry, manifest):
        if not isinstance(entry, dict) or not isinstance(entry.get('code'), str) or \
                not pack.CODE.fullmatch(entry['code']) or RESERVED.fullmatch(entry['code']):
            raise self.bad('a fighter without a code')
        code, files = entry['code'], entry.get('files')
        if not _count(entry.get('place'), pack.MAX_FIGHTERS) or not _count(entry.get('revision'), 1 << 31) or \
                entry.get('format') != manifest['pack_format'] or not _word(entry.get('donor')):
            raise self.bad('%s: no place, revision or donor' % code)
        if not isinstance(files, dict) or not 0 < len(files) <= MAX_FILES:
            raise self.bad('%s: no files, or too many' % code)
        out, lower, folders = {}, set(), set()
        for name, listed in files.items():
            why = _unsafe(name)
            if why is None and not (isinstance(listed, list) and len(listed) == 2 and _count(listed[0], MAX_FILE + 1)
                                    and isinstance(listed[1], str) and re.fullmatch(r'[0-9a-f]{64}', listed[1])):
                why = 'a file too long, or without its check sum'
            if why is None and name.lower() in lower:
                why = 'two names that differ in case only'
            if why is not None:
                raise self.bad('%s: %s' % (code, why))
            lower.add(name.lower())
            parts = name.lower().split('/')
            folders.update('/'.join(parts[:n]) for n in range(1, len(parts)))
            out[name] = (listed[0], listed[1])
        if lower & folders:
            raise self.bad('%s: a file and a folder of one name' % code)
        size = sum(s for s, _ in out.values())
        if size > MAX_PACK:
            raise self.bad('%s: too much data' % code)
        missing = [code + end for end in pack.FILES if code + end not in out]
        if 'character.ini' not in out or missing:
            raise self.bad('%s: %s is missing' % (code, missing[0] if missing else 'character.ini'))
        name = known().get(code)
        shown = display_of(definition(name)) if name else entry.get('display')
        languages = entry.get('subtitle_languages')
        return {'code': code, 'name': name, 'display': shown if _word(shown, 40) else code, 'place': entry['place'],
                'donor': entry['donor'], 'revision': entry['revision'],
                'look': entry['look'] if _word(entry.get('look')) else None,
                'outfits': entry['outfits'] if _count(entry.get('outfits'), 100) else 0,
                'stand_in': _word(entry.get('stand_in')), 'without_subtitles': entry.get('without_subtitles') is True,
                'subtitle_languages': [x for x in languages if _word(x)] if isinstance(languages, list) else None,
                'size': size, 'files': out}

    def _check_ini(self, f):
        """character.ini says what the manifest says: the place above all (the port gives the pack the one it
        names)."""
        data = self._read('packs/%s/character.ini' % f['code'], MAX_INI)
        values = pack.ini_values(data.decode('utf-8', 'replace'))
        if hashlib.sha256(data).hexdigest() != f['files']['character.ini'][1]:
            raise self.bad('%s: character.ini is not as exported' % f['code'])
        if (values.get('code'), values.get('donor'), pack.number(values.get('slot')),
                pack.number(values.get('format')), pack.number(values.get('revision'))) != \
                (f['code'], f['donor'], f['place'], pack.PACK_FORMAT, f['revision']):
            raise self.bad('%s: character.ini is another fighter\'s' % f['code'])

    def unpack_into(self, f, part, tick=lambda size: None):
        """The files of fighter f (an entry of fighters) written into the new folder `part`, character.ini last, each
        one's check sum checked; tick(bytes) as they come. Never more than the manifest says is read."""
        for name in sorted(f['files'], key=lambda n: (n == 'character.ini', n)):
            left, digest = f['files'][name]
            path, h = os.path.join(part, *name.split('/')), hashlib.sha256()
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'xb') as out:
                try:
                    member = self.archive.open(self.members['packs/%s/%s' % (f['code'], name)])
                except READ_ERRORS as error:
                    raise self.bad('%s: %s' % (name, error)) from error
                with member:
                    while True:
                        try:
                            data = member.read(min(CHUNK, left + 1))
                        except READ_ERRORS as error:
                            raise self.bad('%s: %s' % (name, error)) from error
                        if not data:
                            break
                        if len(data) > left:
                            raise self.bad('%s is longer than said' % name)
                        h.update(data)
                        out.write(data)
                        left -= len(data)
                        tick(len(data))
            if left or h.hexdigest() != digest:
                raise self.bad('%s/%s is not as exported' % (f['code'], name))


READ_ERRORS = (zipfile.BadZipFile, zlib.error, EOFError, NotImplementedError, RuntimeError, ValueError, struct.error)


def _count(value, below):
    return type(value) is int and 0 <= value < below


def _word(value, longest=32):
    """Whether a manifest's text is a short plain one."""
    return isinstance(value, str) and 0 < len(value) <= longest and value.isprintable()


@contextlib.contextmanager
def open_file(path):
    """The FighterFile at `path`, checked (Refused: why it is not one, or not one for this importer)."""
    path = os.path.abspath(os.path.expanduser(path))
    if not os.path.isfile(path):
        raise Refused('missing', tr('worker.file_missing', 'There is no file {path}.', path=path))
    try:
        stream = open(path, 'rb')
    except OSError as error:
        raise Refused('missing', tr('worker.file_unreadable', '{path} cannot be read ({why}).', path=path,
                                    why=error.strerror or error)) from error
    with stream:
        yield FighterFile(path, stream)


# ---------------------------------------------------------------------------------------------------- where they go
def outdated_here(f):
    """Whether fighter f of a file is an older revision than this importer makes."""
    return f['name'] is not None and f['revision'] < pack.revision(definition(f['name']))


def plan(file, folder, names=None):
    """Which fighters of an open file can go into characters folder `folder` -> (groups, refused): refused {code:
    (kind, why)}; groups [[entry, ...]], in the order of their places: each group goes in at once. names: only those
    (the importer's names; None: all).

    A fighter goes to the place its files are made for. Another fighter there keeps it: the new one is refused then
    ('place'), unless the one there comes from the file too and goes to a place of its own: those that change places
    with each other are a group. A fighter whose pack here is newer is left as it is ('newer_here')."""
    packs = pack.installed(folder)
    here = {}                           # {code: its newest pack here, as a revision; 2**31: of a later format}
    for p in packs:
        if p['valid'] and (p['current'] or p['newer']):
            here[p['code']] = max(here.get(p['code'], 0), p['revision'] if p['current'] else 1 << 31)
    holders = {}                        # {place: the codes of the packs that have it, or name it}
    for k, p in pack.placed(packs):
        holders.setdefault(k, set()).add(p['code'])
    for p in packs:
        if p['valid'] and p['slot'] is not None:
            holders.setdefault(p['slot'], set()).add(p['code'])
    refused, going = {}, {}
    for f in file.fighters:
        if names is not None and f['name'] not in names:
            continue
        d = definition(f['name']) if f['name'] else None
        if d is None or f['revision'] > pack.revision(d):
            refused[f['code']] = ('launcher_older', tr(
                'worker.file_launcher_older', 'This launcher does not know this version of {name} yet: update Golden '
                                              'Fist Launcher on this computer first.', name=f['display']))
        elif not all(pack.SOURCE + '/' + pack.source_name(p) in f['files'] for p in pack.source_pictures(d)):
            refused[f['code']] = ('older', tr(
                'worker.file_fighter_older', '{name} in this file is too old. On the computer with the games, update '
                                             'it and export it again.', name=f['display']))
        elif here.get(f['code'], 0) > f['revision']:
            refused[f['code']] = ('newer_here', tr('worker.file_newer_here', '{name} here is newer than the one in the '
                                                                             'file.', name=f['display']))
        else:
            try:
                pack.target_of(folder, d)
                going[f['code']] = f
            except InputError as error:
                refused[f['code']] = ('link', str(error))
    names_here = known()
    while True:
        stuck = [(f, min(holders.get(f['place'], set()) - set(going) - {f['code']}, default=None))
                 for f in going.values()]
        stuck = [(f, other) for f, other in stuck if other]
        if not stuck:
            break
        for f, other in stuck:
            shown = display_of(definition(names_here[other])) if other in names_here else other
            refused[f['code']] = ('place', tr(
                'worker.file_place', '{other} has the place that the files of {name} are made for. Remove {other}, '
                                     'import {name}, then add {other} again.', other=shown, name=f['display']))
            del going[f['code']]
    group = {code: {code} for code in going}
    for code, f in going.items():
        for other in holders.get(f['place'], set()) - {code}:       # (all of them are going, too)
            if group[other] is not group[code]:
                group[code] |= group[other]
                for c in group[code]:
                    group[c] = group[code]
    groups, done = [], set()
    for f in sorted(going.values(), key=lambda f: f['place']):
        if f['code'] not in done:
            done |= group[f['code']]
            groups.append(sorted((going[c] for c in group[f['code']]), key=lambda f: f['place']))
    return groups, refused


def put(file, folder, group, tick=lambda done, total: None):
    """Puts a group of plan() into characters folder `folder`: each pack made whole in its hidden folder, then all
    of them in their places at once. tick(done, total): the bytes unpacked."""
    total, done = sum(f['size'] for f in group), 0
    targets = [pack.target_of(folder, definition(f['name'])) for f in group]
    parts = [pack.make_room(real, f['display']) for real, f in zip(targets, group)]

    def more(size):
        nonlocal done
        done += size
        tick(done, total)
    try:
        with _writing(folder):
            for f, part in zip(group, parts):
                file.unpack_into(f, part, more)
    except BaseException:
        for part in parts:
            shutil.rmtree(part, ignore_errors=True)
        raise
    pack.put_in_place(targets)


def room_needed(groups, shared=True):
    return sum(f['size'] for group in groups for f in group) + (SHARED_ROOM if shared else 0)


def describe(path, folder):
    """launcher.py file: what is in the file at `path` and what of it can go into characters folder `folder`."""
    out = {'path': os.path.abspath(os.path.expanduser(path)), 'error': None, 'kind': None, 'size': None,
           'launcher': None, 'date': None, 'free': free_space(folder), 'shared_room': SHARED_ROOM, 'fighters': []}
    try:
        with open_file(path) as file:
            out.update(size=file.size, launcher=file.launcher, date=file.date)
            _, refused = plan(file, folder)
            packs = {p['code']: p for _, p in pack.loaded(pack.installed(folder))}
            for f in sorted(file.fighters, key=lambda f: f['place']):
                here, (kind, why) = packs.get(f['code']), refused.get(f['code'], (None, None))
                out['fighters'].append({
                    'name': f['name'] or f['code'], 'display': f['display'], 'code': f['code'], 'size': f['size'],
                    'outfits': f['outfits'], 'can': kind is None, 'kind': kind, 'why': why,
                    'older': outdated_here(f), 'without_subtitles': f['without_subtitles'],
                    'stand_in': f['stand_in'], 'installed': here is not None,
                    'same': here is not None and same(file, f, here['path']),
                    'better': kind is None and (here is None or _rank(f) > _rank(here))})
    except Refused as error:
        out.update(error=str(error), kind=error.kind)
    return out


def _rank(p):
    """What makes one pack of a fighter better than another: its revision, its subtitles, its own moves."""
    return p['revision'], not p['without_subtitles'], not p['stand_in']


def same(file, f, path):
    """Whether fighter f of the file is the pack at `path`: the same character.ini and files of the same lengths."""
    names, _ = _names_of(path)
    if sorted(names) != sorted(f['files']):
        return False
    try:
        with open(os.path.join(path, 'character.ini'), 'rb') as ini:
            if hashlib.sha256(ini.read()).hexdigest() != f['files']['character.ini'][1]:
                return False
        return all(os.path.getsize(os.path.join(path, *name.split('/'))) == f['files'][name][0] for name in names)
    except OSError:
        return False
