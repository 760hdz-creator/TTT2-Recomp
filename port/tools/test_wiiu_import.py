"""The launcher's Wii U costume import against the Python importer, byte for byte, and its stop / wrong file / remove.

    python test_wiiu_import.py "<TTT2 Launcher.exe>" <copy.wua> <game folder> <empty scratch folder on the same drive>

The game folder is only read: the big archives are linked into throwaway folders, the update files copied.
"""
import ctypes, os, struct, subprocess, sys, threading, time
exe, wua, game, scratch = sys.argv[1:5]
HERE = os.path.dirname(os.path.abspath(__file__))
k = ctypes.WinDLL('kernel32', use_last_error=True)
k.CreateFileMappingW.restype = k.MapViewOfFile.restype = ctypes.c_void_p
k.CreateFileMappingW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_wchar_p]
k.MapViewOfFile.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_ulong, ctypes.c_size_t]
SIZE = 20 + 96 + 256
block = k.CreateFileMappingW(ctypes.c_void_p(-1), None, 4, 0, SIZE, 'Local\\TTT2Launcher-%d' % os.getpid())
view = k.MapViewOfFile(block, 0xF001F, 0, 0, SIZE)


def folder(name):
    root = os.path.join(scratch, name)
    os.makedirs(root + '/game/update')
    for n in os.listdir(game):
        if n.endswith('.bin'):
            os.link(os.path.join(game, n), f'{root}/game/{n}')
    for e in ('bin', 'ofs'):
        f = f'{game}/update/data100.{e}'
        f = f + '.before-wiiu' if os.path.exists(f + '.before-wiiu') else f
        open(f'{root}/game/update/data100.{e}', 'wb').write(open(f, 'rb').read())
    return root


def work(root, *args, stop_at=None):
    ctypes.memset(view, 0, SIZE)
    p = subprocess.Popen([exe, '--worker', str(os.getpid()), *args], env=dict(os.environ, TTT2_LAUNCHER_ROOT=root))
    while p.poll() is None:
        if stop_at is not None and ctypes.c_long.from_address(view).value >= stop_at:
            ctypes.c_long.from_address(view + 4).value = 1
        time.sleep(.005)
    percent, _, done, ok, suits = struct.unpack('<5i', ctypes.string_at(view, 20))
    assert done == 1
    return ok, suits, ctypes.string_at(view + 116).decode('mbcs')


def files(root):
    return {n: open(f'{root}/game/update/{n}', 'rb').read() for n in sorted(os.listdir(root + '/game/update'))}


a, b = folder('launcher'), folder('python')
before = files(a)
bad = os.path.join(scratch, 'bad.wua')
open(bad, 'wb').write(os.urandom(5000))
print('wrong file:', work(a, 'import', bad)); assert files(a) == before
cut = os.path.join(scratch, 'cut.wua')
with open(wua, 'rb') as f, open(cut, 'wb') as o:
    o.write(f.read(1 << 20)); f.seek(-(8 << 20), 2); o.write(f.read())
r = work(a, 'import', cut); print('damaged file:', r); assert not r[0] and files(a) == before
r = work(a, 'import', wua, stop_at=50); print('stopped:', r); assert not r[0]
now = files(a); assert all(now[n] == before[n] for n in before) and not os.path.exists(a + '/game/wiiu-costumes.txt')
t = threading.Thread(target=lambda: subprocess.run([sys.executable, HERE + '/wiiu_costumes/import_wiiu.py', wua, b + '/game'], check=True, stdout=subprocess.DEVNULL))
t.start(); r = work(a, 'import', wua); t.join()
print('import:', r); assert r[0] and r[1] == 53 and files(a) == files(b)
text = lambda x: open(x + '/game/wiiu-costumes.txt').read(); assert text(a) == text(b)
r = work(a, 'import', wua); assert r[0] and files(a) == files(b); print('again: the same')
r = work(a, 'remove'); assert r[0] and files(a) == before and not os.path.exists(a + '/game/wiiu-costumes.txt'); print('removed: the originals')
print('PASS')
