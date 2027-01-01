"""Adds fighters from the player's own Tekken 7 and Tekken 8 to the Xbox 360 version of Tekken Tag Tournament 2.

  import_fighters.py list    --game FOLDER              `@fighter name code title game dlc ready made tested why version`, with tabs, for each
  import_fighters.py save                               their moves, from the running games (session.py)
  import_fighters.py convert --game FOLDER NAME ..      their files, made from the player's games; changes nothing in the game
  import_fighters.py apply   --game FOLDER NAME ..      exactly these fighters are the added ones from now on
  import_fighters.py again   --game FOLDER CODE ..      the same with the codes of added-fighters.txt (the launcher, after it changed the costumes)
  import_fighters.py add     --game FOLDER NAME ..      convert and apply
  import_fighters.py remove  --game FOLDER              none; Wii U costumes stay
all with [--data FOLDER], where the fighters' files are kept.

The converter is Petexy's Golden-Fist-Launcher (golden_fist/, MIT License). Progress for the launcher, one a line: `@progress
<percent> <what>`, `@error <text>`, `@done <the set's code>`. Two players with the same code can meet in ULTIMATE ONLINE."""
import argparse, hashlib, json, os, shutil, subprocess, sys, threading

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, 'golden_fist'), HERE]
VERSION = {'Tekken 7': 3, 'Tekken 8': 3}     # by game, one more whenever its packs come out differently: they are made again then

# Everyone the importer knows, in the order of their places. The order is the same for all players, whatever they own: a set is
# the same set only with the same fighters in the same places. New ones go behind the last.
ORDER = ('reina victor azucena azazel kazumi chloe claudio akuma gigas josie katarina master_raven shaheen geese noctis angel_jin '
         'leroy8 kunimitsu8 eliza fahkumram leroy lidia kunimitsu2 negan miary_zo clive').split()
# Then TTT2's own fighters as they are in Tekken 7 and Tekken 8, chosen in their costume lists (characters/versions.py)
VERSIONS = ('heihachi7 paul7 law7 king7 yoshimitsu7 hwoarang7 xiaoyu7 jin7 bryan7 kazuya7 steve7 jack7 asuka7 deviljin7 feng7 lili7 '
            'dragunov7 leo7 lars7 alisa7 nina7 lee7 bob7 kuma7 panda7 eddy7 miguel7 anna7 lei7 marduk7 armorking7 julia7 zafina7 '
            'ganryu7 paul8 law8 king8 yoshimitsu8 hwoarang8 xiaoyu8 jin8 bryan8 kazuya8 steve8 jack8 asuka8 deviljin8 feng8 lili8 '
            'dragunov8 leo8 lars8 alisa8 claudio8 shaheen8 nina8 lee8 kuma8 panda8 zafina8 jun8 raven8 eddy8 lidia8 heihachi8 '
            'anna8 fahkumram8 armorking8 bob8').split()
ORDER += VERSIONS
UNTESTED = set('miary_zo clive lee8 kuma8 panda8 zafina8 jun8 raven8 bob8 eddy8 lidia8 heihachi8 anna8 fahkumram8 armorking8'.split())   # not tried here yet

# The converter's numbers have to be the same on every PC, to the last digit: skeletons and motions decide a fight, and a match
# needs the same ones on both sides. So one kind of arithmetic, on one core, whatever the processor.
SAME = {'OPENBLAS_CORETYPE': 'Haswell', 'OPENBLAS_NUM_THREADS': '1', 'NPY_DISABLE_CPU_FEATURES': 'X86_V4', 'PYTHONHASHSEED': '0',
        'PYTHONIOENCODING': 'utf-8'}

# The two helpers the converter otherwise compiles on the player's PC, when they are here ready made
for helper in ('decimate', 'oodle'):
    if os.path.exists(os.path.join(HERE, 'native', helper + '.dll')):
        os.environ.setdefault('TTT2_NATIVE_' + helper.upper(), os.path.join(HERE, 'native', helper + '.dll'))


class Problem(Exception):
    pass


def say(kind, *text):
    print('@' + kind, *text, flush=True)


def games():
    """the folders of Tekken 7 and Tekken 8, or None"""
    from ttt2char.tekken7 import autodump as dump7
    from ttt2char.tekken8 import autodump as dump8
    out = []
    for find, wrong in ((lambda: dump7.tekken7_library()[2], dump7.DumpError), (lambda: dump8.tekken8_library()[2], dump8.DumpError)):
        try:
            out.append(find())
        except wrong:
            out.append(None)
    return out


def known(data):
    """[{name, code, title, from, dlc, ready, why}]: ready to be added, or why not"""
    os.environ['TTT2_DATA_DIR'] = data
    import convert
    from ttt2char import characters
    from ttt2char.tekken7 import autodump as dump7
    from ttt2char.tekken8 import autodump as dump8
    said, (tekken7, tekken8), out = convert.owned(data), games(), []
    for name in ORDER:
        d = characters.definition(name)
        new = characters.game_of(d) == 'tekken8'
        dump, number = (dump8, d.TEKKEN8_ID) if new else (dump7, d.TEKKEN7_ID)
        why = ''
        if not (tekken8 if new else tekken7):
            why = '%s is not installed' % characters.GAMES[characters.game_of(d)]
        elif name in said and not said[name]:
            why = 'its DLC is not owned'
        elif name not in said:
            why = 'its moves are not saved yet'
        elif new and not all(os.path.exists(os.path.join(data, 'tekken8', 'movesets', code + '.anmbin')) for _, code in characters.tekken8_parts(d)):
            why = 'not all of its moves are saved: read the games again'
        out.append(dict(name=name, code=d.CODE, title=d.SHORT_NAME.title() if name in VERSIONS else d.NAME.split(' (')[0], game='Tekken 8' if new else 'Tekken 7', dlc=number in dump.DLC,
                        ready=not why, why=why, tested=name not in UNTESTED, version=name in VERSIONS))
    return out


def stamp(data, game):
    """what a pack is made from: this importer, and the version of the game whose moves were saved"""
    try:
        with open(os.path.join(data, 'builds.json')) as f:
            return '%d %s' % (VERSION[game], json.load(f).get(game, ''))
    except OSError:
        return '%d ' % VERSION[game]


def made(data, code, game):
    """the finished pack of a fighter, if it is there and still the one that would be made"""
    folder = os.path.join(data, 'packs', code)
    try:
        with open(os.path.join(folder, 'importer.txt')) as f:
            return folder if f.read().strip() == stamp(data, game).strip() else None
    except OSError:
        return None


def at_once():
    """How many fighters are converted at the same time: each takes a core and up to 3 GB, and the PC stays usable."""
    import ctypes

    class Memory(ctypes.Structure):
        _fields_ = [('size', ctypes.c_uint32), ('load', ctypes.c_uint32)] + [(n, ctypes.c_uint64) for n in 'abcdefg']
    m = Memory(size=ctypes.sizeof(Memory))
    free = m.b if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(m)) else 0
    return max(1, min(6, (os.cpu_count() or 2) // 3, int(free / 2 ** 30 - 2) // 3))


def convert_all(todo, game, data, tekken7, tekken8, progress):
    """todo: [(name, code, 'Tekken 7' or 'Tekken 8')]"""
    packs, logs = os.path.join(data, 'packs'), os.path.join(data, 'logs')
    for folder in (packs, logs):
        os.makedirs(folder, exist_ok=True)
    share, failed, running, lock = {x[0]: 0. for x in todo}, {}, set(), threading.Lock()
    slots = threading.Semaphore(at_once())

    def one(name, code, source):
        with slots:
            if failed:
                return
            making, last = os.path.join(packs, 'making-' + name), ''
            shutil.rmtree(making, ignore_errors=True)
            p = subprocess.Popen([sys.executable, '-X', 'utf8', os.path.join(HERE, 'convert.py'), name, game, data, tekken7 or '', tekken8 or ''],
                                 env=dict(os.environ, **SAME), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                 encoding='utf-8', errors='replace', creationflags=0x08000000 | 0x4000)   # no window, below normal
            with lock:
                running.add(p)
            with open(os.path.join(logs, name + '.txt'), 'w', encoding='utf-8') as log:
                for line in p.stdout:
                    log.write(line)
                    word = line.split()
                    if word[:1] == ['@progress'] and len(word) > 2 and float(word[2]):
                        with lock:
                            share[name] = max(share[name], min(.99, float(word[1]) / float(word[2])))
                            progress(sum(share.values()) / len(share), name)
                    elif word[:1] == ['@error']:
                        last = line[7:].strip()
                    elif line.strip() and not last.startswith('@'):
                        last = last if word[:1] and word[0][0] == '@' else line.strip()
            code_ = p.wait()
            with lock:
                running.discard(p)
                if code_:
                    failed.setdefault(name, last)
                    return
            with open(os.path.join(making, code, 'importer.txt'), 'w') as f:
                f.write(stamp(data, source) + '\n')
            shutil.rmtree(os.path.join(packs, code), ignore_errors=True)
            os.rename(os.path.join(making, code), os.path.join(packs, code))
            shutil.rmtree(making, ignore_errors=True)
            with lock:
                share[name] = 1.
                progress(sum(share.values()) / len(share), name)
    threads = [threading.Thread(target=one, args=x) for x in todo]
    try:
        for t in threads:
            t.start()
        for t in threads:
            t.join()
    except BaseException:                   # stopped by the player: nothing goes on behind their back
        failed.setdefault('', 'stopped')
        for p in list(running):
            p.kill()
        raise
    if failed:
        name, why = next(iter(failed.items()))
        raise Problem('%s could not be made: %s' % (name, why))


def set_code(game, data):
    """What decides a fight, in eight letters: the same files the game itself compares before a match (added_fighters.cpp,
    Fingerprint). Looks, voices and pictures do not count. logs/set.txt has every file's own sum: with two players' lists side by
    side it shows what is not the same."""
    import assemble
    h, fighters, lines = hashlib.sha256(), [], []
    with open(os.path.join(game, 'added-fighters.txt')) as f:
        for line in f:
            word = line.split()
            if len(word) == 3 and len(word[0]) == 3 and word[2] in '12':
                fighters.append(word[0])
            if word == ['absent']:                      # (not installed: the line before only keeps its number)
                fighters.pop()
            if word and word[0] not in ('#', 'voice', 'colour', 'prop', 'held', 'key', 'puppet', 'bind', 'at'):
                h.update(line.encode())
                lines.append(line.strip())
    for code in fighters:
        files = assemble.entries(game, own=code)
        for name in ('.moveset', '.motion', '.mvl', '.bon', '.mop', '.xml', '.havok.xml'):
            d = files.get(assemble.W.key_of(code + name), b'')
            h.update(b'%d:' % len(d) + d)
            lines.append('%s%s %d %s' % (code, name, len(d), hashlib.sha256(d).hexdigest()[:16]))
    code = h.hexdigest()[:8].upper()
    with open(os.path.join(data, 'logs', 'set.txt'), 'w', encoding='utf-8') as f:
        f.write('set %s, importer %s, %s\n%s\n' % (code, stamp(data, 'Tekken 7'), stamp(data, 'Tekken 8'), '\n'.join(lines)))
    return code


def numbers_of(codes):
    """(the numbers of the fighters with these codes, [(number, code, donor)] of everyone else): a fighter's number is its place
    in ORDER whatever is installed, so every PC gives it the same id and two players can fight with the fighters both have"""
    from ttt2char import characters
    everyone = [characters.definition(n) for n in ORDER]
    place = {d.CODE: k for k, d in enumerate(everyone)}
    if sorted(codes, key=place.get) != list(codes):
        raise Problem('the fighters are not in the order of their places')
    return [place[c] for c in codes], [(k, d.CODE, d.DONOR) for k, d in enumerate(everyone) if d.CODE not in codes]


def choice(game, data, names):
    """the fighters of these names, in their places"""
    unknown = [n for n in names if n not in ORDER]
    if unknown or not names:
        raise Problem('no such fighter: %s' % ', '.join(unknown) if unknown else 'no fighter was chosen')
    for f in ('nrfo.bin', 'tekken.img', 'update/data100.bin'):
        if not os.path.exists(os.path.join(game, f)):
            raise Problem("This is not the game's folder: %s is missing." % f)
    everyone = {f['name']: f for f in known(data)}
    return [everyone[n] for n in ORDER if n in names]


def convert(game, data, names):
    chosen = choice(game, data, names)
    todo = [(f['name'], f['code'], f['game']) for f in chosen if not made(data, f['code'], f['game'])]
    for f in chosen:
        if not f['ready'] and any(x[0] == f['name'] for x in todo):
            raise Problem('%s: %s' % (f['title'], f['why']))
    title = {f['name']: f['title'] for f in chosen}
    say('progress', 0, 'Reading the games')
    if todo:
        convert_all(todo, game, data, *games(), lambda part, name: say('progress', int(90 * part), title[name]))
    say('progress', 90, 'The fighters are made')


def apply(game, data, codes):
    """into the game, in a process of its own: the pictures' numbers have to be as exact as the fighters'"""
    for code in codes:
        if not os.path.exists(os.path.join(data, 'packs', code, 'importer.txt')):
            raise Problem('The files of the added fighter "%s" are not on this PC any more: add the fighters again.' % code)
    say('progress', 90, 'Putting them into the game')
    p = subprocess.run([sys.executable, '-X', 'utf8', os.path.abspath(__file__), 'assemble', '--game', game, '--data', data] + codes,
                       env=dict(os.environ, **SAME), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                       encoding='utf-8', errors='replace', creationflags=0x08000000)
    with open(os.path.join(data, 'logs', 'assemble.txt'), 'w', encoding='utf-8') as f:
        f.write(p.stdout)
    if p.returncode:
        raise Problem((p.stdout.strip().splitlines() or ['it ended with %d' % p.returncode])[-1].removeprefix('@error '))
    say('done', set_code(game, data))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('what', choices=('list', 'save', 'convert', 'apply', 'again', 'add', 'remove', 'assemble'))
    parser.add_argument('names', nargs='*')
    parser.add_argument('--game', default='')
    parser.add_argument('--data', default=os.path.join(os.environ.get('LOCALAPPDATA', '.'), 'TTT2Recomp', 'fighters'))
    a = parser.parse_args()
    if not a.game and a.what != 'save':
        parser.error('--game is needed')
    a.game, a.data = (os.path.abspath(x).replace(os.sep, '/') for x in (a.game, a.data))
    os.makedirs(os.path.join(a.data, 'logs'), exist_ok=True)
    os.environ['TTT2_DATA_DIR'] = a.data
    try:
        if a.what == 'save':
            import session
            for helper in ('t7helper', 't8helper'):
                if os.path.exists(os.path.join(HERE, 'native', helper + '.exe')):
                    os.environ.setdefault('TTT2_' + helper.upper(), os.path.join(HERE, 'native', helper + '.exe'))
            with open(os.path.join(a.data, 'logs', 'save.txt'), 'w', encoding='utf-8') as log:
                try:
                    session.save(a.data, ORDER, lambda *x: print(*x, file=log, flush=True))
                except session.Problem as e:
                    print(e, file=log)
                    raise Problem(e)
            say('done')
        elif a.what == 'list':
            for f in known(a.data):
                f['made'] = bool(made(a.data, f['code'], f['game']))
                print('@fighter', *[int(f[k]) if isinstance(f[k], bool) else f[k] for k in 'name code title game dlc ready made tested why version'.split()], sep='\t')
        elif a.what in ('convert', 'apply', 'add'):
            if a.what != 'apply':
                convert(a.game, a.data, a.names)
            if a.what != 'convert':
                chosen = choice(a.game, a.data, a.names)
                for f in chosen:
                    if not made(a.data, f['code'], f['game']):
                        raise Problem('%s is not made yet.' % f['title'])
                apply(a.game, a.data, [f['code'] for f in chosen])
        elif a.what == 'again':
            apply(a.game, a.data, a.names)
        else:
            import assemble
            if a.what == 'remove':
                assemble.remove(a.game)
                say('done')
            else:
                numbers, absent = numbers_of(a.names)
                assemble.build(a.game, [os.path.join(a.data, 'packs', c).replace(os.sep, '/') for c in a.names], numbers=numbers,
                               absent=absent)
    except (Problem, ValueError, OSError) as e:
        say('error', e)
        sys.exit(1)


if __name__ == '__main__':
    main()
