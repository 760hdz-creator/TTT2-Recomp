"""bundle.py <folder> --llvm <bin folder> --xma <xma.exe> --crt <folder> [--zip <file>]: the importer as players get it, with
everything it needs: Python, numpy, Pillow (their own releases, checked against the sums below), the converter's four C helpers,
the port's XMA decoder, and these scripts. No game file is in it. --zip: also as the file the installer carries
(port/tools/fighters/native/importer.zip, CMakeLists.txt)."""
import argparse, hashlib, os, shutil, subprocess, urllib.request, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
FILES = (           # name, address, SHA-256
    ('python-3.15.0-embed-amd64.zip', 'https://www.python.org/ftp/python/3.15.0/python-3.15.0-embed-amd64.zip', 'a6999bcbcbe56f937159ef79c2630260eca99f65f7860bc5cd20430324079a44'),
    ('numpy-2.5.4-cp315-cp315-win_amd64.whl', 'numpy==2.5.4', '332f3378fe077dd850e677ec01bdcc4f22368fb5d50ef10b2c79230b1bf5a592'),
    ('pillow-13.0.0-cp315-cp315-win_amd64.whl', 'pillow==13.0.0', 'd4737f50d23ddd11d6685faacbb9252887dde0bc7997127757247983d74399d6'))
C = os.path.join(HERE, 'golden_fist')
HELPERS = (         # name, source, options
    ('decimate.dll', 'ttt2char/convert/decimate.c', '-std=gnu11 -shared -static -lm'),
    ('oodle.dll', 'ttt2char/tekken8/oodle.c', '-std=gnu11 -shared -static -lpthread'),
    ('t7helper.exe', 't7helper/t7helper.c', '-static -mwindows -lws2_32'),
    ('t8helper.exe', 't8helper/t8helper.c', '-static -mwindows -lws2_32'))


def fetch(cache):
    os.makedirs(cache, exist_ok=True)
    for name, where, wanted in FILES:
        path = os.path.join(cache, name)
        if not os.path.exists(path):
            if where.startswith('https'):
                urllib.request.urlretrieve(where, path)
            else:
                subprocess.run(['python', '-m', 'pip', 'download', '-q', '--no-deps', '--only-binary', ':all:', '--python-version', '3.15',
                                '--platform', 'win_amd64', '-d', cache, where], check=True)
        with open(path, 'rb') as f:
            if hashlib.sha256(f.read()).hexdigest() != wanted:
                raise SystemExit('%s is not the file it should be' % name)
        yield path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder')
    parser.add_argument('--llvm', required=True, help='the bin folder of llvm-mingw')
    parser.add_argument('--cache', default=os.path.join(HERE, 'native', 'downloads'))
    parser.add_argument('--zip')
    parser.add_argument('--xma', required=True, help='xma.exe of the port\'s build (CMake target ttt2_xma)')
    parser.add_argument('--crt', required=True, help='the folder with Visual C++\'s msvcp140.dll and vcruntime140.dll')
    a = parser.parse_args()
    out = os.path.abspath(a.folder)
    if os.path.exists(out):
        raise SystemExit('%s is there already' % out)
    python = os.path.join(out, 'python')
    for path in fetch(a.cache):
        with zipfile.ZipFile(path) as z:
            into = python if 'embed' in os.path.basename(path) else os.path.join(python, 'Lib', 'site-packages')
            for n in z.namelist():
                if '/tests/' not in n and not n.endswith(('.pyi', '.lib')):          # nothing that runs needs them
                    z.extract(n, into)
    for name in os.listdir(python):
        if name.endswith('._pth'):              # with it Python ignores PYTHONHASHSEED (import_fighters.SAME)
            os.remove(os.path.join(python, name))
    os.makedirs(os.path.join(python, 'DLLs'))      # Python looks for it, and warns without it
    with open(os.path.join(python, 'DLLs', 'empty.txt'), 'w') as f:
        f.write('Python looks for this folder.\n')
    with open(os.path.join(out, 'import-fighters.cmd'), 'w', newline='\r\n') as f:       # as the launcher starts it: only this Python counts
        f.write('@echo off\nsetlocal\nset PYTHONHOME=%~dp0python\nset PYTHONPATH=\nset PYTHONNOUSERSITE=1\nset PYTHONDONTWRITEBYTECODE=1\n'
                '"%~dp0python\\python.exe" -X utf8 "%~dp0tools\\fighters\\import_fighters.py" %*\n')
    tools = os.path.join(out, 'tools')
    shutil.copytree(HERE, os.path.join(tools, 'fighters'), ignore=shutil.ignore_patterns('__pycache__', 'native', 'bundle.py'))
    costumes = os.path.join(tools, 'wiiu_costumes')
    os.makedirs(costumes)
    for name in os.listdir(os.path.join(HERE, '..', 'wiiu_costumes')):
        if name.endswith(('.py', '.json', '.txt')):
            shutil.copy(os.path.join(HERE, '..', 'wiiu_costumes', name), costumes)
    native = os.path.join(tools, 'fighters', 'native')
    os.makedirs(native)
    for name, source, options in HELPERS:
        subprocess.run([os.path.join(a.llvm, 'clang'), '-w', '-O2', '-s', '-o', os.path.join(native, name), source] + options.split(), check=True, cwd=C)
    shutil.copy(a.xma, native)
    ffmpeg = os.path.join(HERE, '..', '..', 'third_party', 'ffmpeg_xma')
    shutil.copy(os.path.join(ffmpeg, 'COPYING.LGPLv2.1'), os.path.join(native, 'xma-COPYING.LGPLv2.1.txt'))
    with open(os.path.join(native, 'xma-README.txt'), 'w', newline='\r\n') as f:
        f.write('xma.exe uses parts of FFmpeg n7.1 (https://ffmpeg.org), Copyright (c) the FFmpeg developers, under the GNU Lesser\n'
                'General Public License 2.1 or later (xma-COPYING.LGPLv2.1.txt). How it is built, with our changes to FFmpeg:\n'
                'port/third_party/ffmpeg_xma and port/tools/fighters/xma.cpp in https://gitlab.com/octagram-labs-group/TTT2-Recomp\n')
    for name in ('msvcp140.dll', 'vcruntime140.dll'):
        shutil.copy(os.path.join(a.crt, name), native)
    size = sum(os.path.getsize(os.path.join(r, f)) for r, _, fs in os.walk(out) for f in fs)
    print('%s: %.0f MB' % (out, size / 1e6))
    if a.zip:
        with zipfile.ZipFile(a.zip, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
            for folder, _, names in sorted(os.walk(out)):
                for name in sorted(names):
                    path = os.path.join(folder, name)
                    z.write(path, os.path.relpath(path, out).replace(os.sep, '/'))
        print('%s: %.0f MB' % (a.zip, os.path.getsize(a.zip) / 1e6))


if __name__ == '__main__':
    main()
