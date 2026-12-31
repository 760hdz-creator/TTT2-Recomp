"""Saves the moves of the player's Tekken 7 and Tekken 8 fighters, which only the running games have, and whose DLC is owned.

The games run by themselves for some minutes, with Steam offline: Steam, both games and this program are blocked from the
internet for that time. The block is made by whoever starts this, with administrator rights (the launcher; port/src/launcher/
net_block.h): this program says `@block` with the folders and goes on only after it reads `blocked` and has seen for itself that
nothing gets out; it says `@unblock` when Steam and the games have ended, and reads `cleared`. `stop`, or the end of its input,
stops it in the same orderly way. Nothing starts while Steam or a game runs already. The games' settings are put back afterwards."""
import _thread, json, os, queue, shutil, socket, subprocess, sys, threading, time

HERE = os.path.dirname(os.path.abspath(__file__))
STEAM_WAIT, QUIET = 240, 8                      # seconds
GAMES = 'Polaris-Win64-Shipping.exe', 'TEKKEN 8.exe', 'TekkenGame-Win64-Shipping.exe', 'TEKKEN 7.exe'


class Problem(Exception):
    pass


def say(kind, *text):
    try:
        print('@' + kind, *text, flush=True)
    except OSError:             # whoever started this is gone; what is left to do is done all the same
        pass


class Answers:
    """the lines the starter sends; `stop` or the end of them interrupts the work once"""
    def __init__(self):
        self.lines, self.stopped = queue.Queue(), False
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in iter(sys.stdin.readline, ''):
            if line.strip() == 'stop':
                break
            self.lines.put(line.strip())
        self.lines.put('')
        self.stopped = True
        _thread.interrupt_main()

    def wait(self, wanted, seconds):
        try:
            return self.lines.get(timeout=seconds) == wanted
        except queue.Empty:
            return False


def reaches_itself():
    """whether this program still reaches itself: it talks to its helper in the games that way"""
    try:
        with socket.create_server(('127.0.0.1', 0)) as s:
            socket.create_connection(s.getsockname(), 4).close()
        return True
    except OSError:
        return False


def until(true, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        if true():
            return True
        time.sleep(.5)
    return False


def online():
    """whether this program reaches the internet: two well known name servers, by number"""
    for address in ('1.1.1.1', '9.9.9.9'):
        try:
            socket.create_connection((address, 443), 4).close()
            return True
        except OSError:
            pass
    return False


def connections():
    """what Steam and the games are connected to outside this PC"""
    text = ("$p=(Get-Process | Where-Object {$_.Name -match 'steam|polaris|tekken'}).Id; Get-NetTCPConnection -State Established "
            "-ErrorAction SilentlyContinue | Where-Object {$p -contains $_.OwningProcess -and $_.RemoteAddress -notin '127.0.0.1','::1'} "
            "| ForEach-Object {$_.RemoteAddress}")
    return subprocess.run(['powershell', '-NoProfile', '-Command', text], capture_output=True, text=True, creationflags=0x08000000,
                          stdin=subprocess.DEVNULL).stdout.split()


class Steam:
    """the player's Steam, started by us, offline"""
    def __init__(self, folder, running):
        self.exe, self.running = os.path.join(folder, 'steam.exe'), lambda: running('steam.exe')
        self.log = os.path.join(folder, 'logs', 'steamui_login.txt')
        self.at, self.started = self.size(), False

    def size(self):
        return os.path.getsize(self.log) if os.path.exists(self.log) else 0

    def signed_in(self):
        """by its own log since our start: offline it reaches Success"""
        if not self.running() or not os.path.exists(self.log):
            return False
        with open(self.log, 'rb') as f:
            f.seek(self.at if self.size() >= self.at else 0)
            text = f.read().decode('utf-8', 'replace')
        return 'Start offline' in text and 'SetLoginState: Success' in text

    def start(self):
        self.started = True
        subprocess.Popen([self.exe, '-silent'], creationflags=8)
        if not until(self.signed_in, STEAM_WAIT):
            raise Problem('Steam did not start in offline mode. Start Steam once with internet and "Remember me" on, close it, then try again.')
        time.sleep(QUIET)
        out = connections()
        if out:
            raise Problem('Steam or a game is connected to the internet although it is blocked (%s).' % out[0])

    def stop(self):
        if self.started and self.running():
            subprocess.run([self.exe, '-shutdown'], creationflags=0x08000000)
        return until(lambda: not self.running(), 40)


def build(game):
    """a game's version, from Steam's own note about it"""
    steamapps = os.path.dirname(os.path.dirname(os.path.abspath(game)))
    for name in os.listdir(steamapps):
        if name.startswith('appmanifest_') and name.endswith('.acf'):
            with open(os.path.join(steamapps, name), encoding='utf-8', errors='replace') as f:
                text = f.read()
            if '"%s"' % os.path.basename(os.path.abspath(game)).lower() in text.lower():
                return text.split('"buildid"')[1].split('"')[1]
    return ''


def kept(saved, data):
    """a copy of a game's settings folder, to put back"""
    to = os.path.join(data, 'settings-before', os.path.basename(os.path.dirname(saved)).replace(' ', '') + time.strftime('-%Y%m%d-%H%M%S'))
    if not os.path.isdir(saved):
        return None
    shutil.copytree(saved, to)
    return to


def save(data, order, log=print):
    """-> {fighter: owned}; also in <data>/owned.json"""
    from ttt2char import characters, importer, paths
    from ttt2char.tekken7 import autodump as dump7, windows as host
    from ttt2char.tekken7.pak import Paks
    from ttt2char.tekken8 import autodump as dump8
    local = os.environ['LOCALAPPDATA']
    settings = {'8': (local + '/TEKKEN 8/Saved', 'Config/Windows'), '7': (local + '/TekkenGame/Saved', 'Config')}
    fighters, there, owned = {'7': {}, '8': {}}, {}, {}
    missed = []

    def unread(text):
        """a fighter a game did not hand over: the end of it for players, whose fighters must all be there; the developer's
        reading of everyone (TTT2_FIGHTERS_ALL) goes on with the others and names them at the end"""
        if not os.environ.get('TTT2_FIGHTERS_ALL'):
            raise Problem(text)
        missed.append(text)
        log('NOT READ: ' + text)
    for kind, find, wrong in (('7', dump7.find_tekken7, dump7.DumpError), ('8', dump8.find_tekken8, dump8.DumpError)):
        try:
            there[kind] = find()
        except wrong:
            pass
    for name in order:
        d = characters.definition(name)
        kind = '8' if characters.game_of(d) == 'tekken8' else '7'
        if kind in there:
            fighters[kind][d.TEKKEN8_ID if kind == '8' else d.TEKKEN7_ID] = name
    if not there:
        raise Problem('Neither Tekken 7 nor Tekken 8 is installed in Steam on this PC.')
    if '8' in there and not dump8.known_build(there['8'].game):
        raise Problem('Tekken 8 had an update this importer does not know yet.')
    for exe in ('steam.exe',) + GAMES:
        if host.running(exe):
            raise Problem('Close %s first, then try again.' % ('Steam' if exe == 'steam.exe' else 'Tekken'))
    if not online():            # then "nothing gets out" below would prove nothing
        raise Problem('This PC has no internet connection right now, so it cannot be checked that the block works. Nothing was started.')
    root = host.steam_roots()[0]
    steam, backs, answers = Steam(root, host.running), {}, Answers()
    say('block', '|'.join(os.path.abspath(x) for x in [root] + [there[k].game for k in sorted(there)]))
    if not answers.wait('blocked', 300):
        raise Problem('The internet could not be blocked, so nothing was started.')
    try:
        if online():
            raise Problem('The internet block does not work on this PC, so nothing was started.')
        if not reaches_itself():
            raise Problem('The internet block also stops this program from talking to itself, so nothing was started.')
        for kind in there:
            backs[kind] = kept(settings[kind][0], data)
        say('progress', 2, 'Starting Steam offline')
        steam.start()
        if '8' in there:
            say('progress', 10, 'Tekken 8 runs by itself')
            ids = list(fighters['8'])                  # and whom they are made with (Angel Jin: Devil Jin), whole too
            ids += [i for i in dict.fromkeys(i for n in fighters['8'].values() for i, _ in characters.tekken8_parts(characters.definition(n)))
                    if i not in ids]
            done, not_done = dump8.dump(ids, log=log, references=[i for i in dump8.reference_ids(ids) if i not in dump8.DLC])
            for i, name in fighters['8'].items():
                owned[name] = i in done
                if i in not_done and not_done[i] != dump8.NOT_OWNED:
                    unread('%s could not be read from Tekken 8: %s' % (name, not_done[i]))
            for i in ids:
                if i not in fighters['8'] and i not in done:
                    unread('A fighter others are made with (%s) could not be read from Tekken 8: %s' % (i, not_done.get(i)))
        if '7' in there:
            say('progress', 60, 'Tekken 7 runs by itself')
            paks, names, files = Paks(importer.tekken7_paks(there['7'].game), saved=dump7.FILES), {}, {}
            for i, name in fighters['7'].items():
                d = characters.definition(name)
                names[i], locked = (d.TEKKEN7_CODE, d.NAME), dump7.unsaved_files(paks, d.TEKKEN7_CODE)
                if locked:
                    files[i] = (d.NAME, locked)
            said = []
            done, not_done = dump7.dump(names, paths.movesets(), log=lambda *x: (said.append(' '.join(map(str, x))), log(*x)), files=files,
                                        paks=paks, subtitles=names, saved=dump7.FILES)
            if any('WARNING: the subtitles' in x for x in said):    # a fighter's moves name its lines: all players need all of them
                raise Problem('Tekken 7 did not hand over every fighter\'s lines. Try again.')
            for i, name in fighters['7'].items():
                owned[name] = i in done
                if i in not_done and 'not owned' not in str(not_done[i]):
                    unread('%s could not be read from Tekken 7: %s' % (name, not_done[i]))
        out = connections()
        if out:
            log('connected at the end: %s' % out)
        with open(os.path.join(data, 'builds.json'), 'w') as f:
            json.dump({'Tekken %s' % k: build(there[k].game) for k in there}, f)
        with open(os.path.join(data, 'owned.json.new'), 'w', encoding='utf-8') as f:
            json.dump(owned, f)
        os.replace(os.path.join(data, 'owned.json.new'), os.path.join(data, 'owned.json'))
    except (dump7.DumpError, dump8.DumpError) as e:
        raise Problem(str(e))
    except KeyboardInterrupt:
        raise Problem('Stopped.')
    finally:
        ended = steam.stop() and until(lambda: not any(host.running(x) for x in GAMES), 20)
        if not ended:
            say('unblock', 'left')          # whoever made the block ends what is left of them before it goes
            ended = until(lambda: not any(host.running(x) for x in ('steam.exe',) + GAMES), 60)
        for kind, back in backs.items():
            folder, part = settings[kind]
            if back and ended and os.path.isdir(os.path.join(back, part)):       # (the games rewrite their display settings)
                shutil.copytree(os.path.join(back, part), os.path.join(folder, part), dirs_exist_ok=True)
                log('settings of Tekken %s put back' % kind)
        say('unblock', 'clean')
        if not answers.stopped:
            log('block gone: %s, internet again: %s' % (answers.wait('cleared', 90), online()))
    if missed:
        log('%d not read: %s' % (len(missed), '; '.join(missed)))
    return owned
