"""The game's own fighter builder (lounge_avatar_build.cpp) against the Python tool it was ported from.

    python test_lounge_avatars.py <game folder> <reference folder> <output folder> [codes]

The reference folder holds models written by lounge_re/avatars.py. Every fighter is built with the C++ code and compared
part by part: the node tree, materials, every vertex and index, and every texture's pixels, then the pool mobs (_swim)
and the game's art (art) the same way. Both folders hold data from
the game: keep them outside the repository.
"""
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
KERNEL = ROOT / 'port/src/runtime/kernel'
MAIN = r'''
#include "lounge_avatar_build.cpp"
#include <chrono>
int main(int argc, char** argv) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto start = std::chrono::steady_clock::now();
    auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); };
    int bad = 0, last = -1;
    lounge_avatar_build::Callbacks call;
    call.scanned = [&](int p) { if (p / 25 != last) { last = p / 25; std::printf("scan %d%% at %.1f s\n", p, seconds()); std::fflush(stdout); } };
    call.done = [&](const std::string& code, const std::string& error) {
        if (!error.empty()) { ++bad; std::printf("%s FAILED: %s\n", code.c_str(), error.c_str()); }
    };
    std::string error;
    const bool ok = lounge_avatar_build::Build(argv[1], argv[2], std::vector<std::string>(argv + 3, argv + argc), call, error);
    std::printf("%s in %.1f s, %d failed %s\n", ok ? "done" : "STOPPED", seconds(), bad, error.c_str());
    return ok && !bad ? 0 : 1;
}
'''
TYPES = {5126: '<f4', 5125: '<u4', 5121: 'u1'}
WIDTH = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}


class Glb:
    def __init__(self, path):
        d = path.read_bytes()
        n = struct.unpack_from('<I', d, 12)[0]
        self.doc, self.blob = json.loads(d[20:20 + n]), d[28 + n:]
        assert struct.unpack_from('<I', d, 8)[0] == len(d)

    def view(self, k):
        v = self.doc['bufferViews'][k]
        return self.blob[v['byteOffset']:v['byteOffset'] + v['byteLength']]

    def array(self, k):
        a = self.doc['accessors'][k]
        out = np.frombuffer(self.view(a['bufferView']), TYPES[a['componentType']]).reshape(-1, WIDTH[a['type']])
        assert len(out) == a['count']
        return out

    def image(self, texture):
        t = self.doc['textures'][texture['index']]
        picture = Image.open(io.BytesIO(self.view(self.doc['images'][t['source']]['bufferView'])))
        return np.asarray(picture).astype(int), self.doc['samplers'][t['sampler']]


def compare(a, b):
    """The differences of two models as text, and the largest differences in position (m) and pixel value."""
    out, far, shade = [], 0.0, 0
    na, nb = a.doc['nodes'], b.doc['nodes']
    if [(n['name'], n.get('children')) for n in na] != [(n['name'], n.get('children')) for n in nb]:
        return ['node tree %d / %d' % (len(na), len(nb))], 0, 0
    for x, y in zip(na, nb):
        if 'translation' in x:
            far = max(far, float(np.abs(np.subtract(x['translation'], y['translation'])).max()))
    pa, pb = a.doc['meshes'][0]['primitives'], b.doc['meshes'][0]['primitives']
    if len(pa) != len(pb) or len(a.doc['materials']) != len(b.doc['materials']):
        return ['%d / %d primitives, %d / %d materials' % (len(pa), len(pb), len(a.doc['materials']), len(b.doc['materials']))], far, 0
    for k, (x, y) in enumerate(zip(pa, pb)):
        for name in ('JOINTS_0', 'TEXCOORD_0', 'indices', 'WEIGHTS_0', 'NORMAL', 'POSITION'):
            u, v = (g.array(q[name] if name == 'indices' else q['attributes'][name]) for g, q in ((a, x), (b, y)))
            if u.shape != v.shape:
                out.append('primitive %d %s: %s / %s' % (k, name, u.shape, v.shape))
            elif name in ('JOINTS_0', 'TEXCOORD_0', 'indices'):
                if not np.array_equal(u, v, equal_nan=name == 'TEXCOORD_0'):
                    out.append('primitive %d %s differs in %d places' % (k, name, (u != v).sum()))
            else:
                worst = float(np.abs(u - v).max())
                if name == 'POSITION':
                    far = max(far, worst)
                if not worst < 1e-5:
                    out.append('primitive %d %s differs by %g' % (k, name, worst))
        if x['material'] != y['material']:
            out.append('primitive %d: material' % k)

    def plain(m):
        m = json.loads(json.dumps(m))
        for t in (m.get('normalTexture'), m['pbrMetallicRoughness'].get('baseColorTexture'), m['pbrMetallicRoughness'].get('metallicRoughnessTexture')):
            if t:
                t['index'] = 0
        return m

    for k, (x, y) in enumerate(zip(a.doc['materials'], b.doc['materials'])):
        if plain(x) != plain(y):
            out.append('material %d: %s / %s' % (k, plain(x), plain(y)))
            continue
        for t in ('baseColorTexture', 'metallicRoughnessTexture', 'normalTexture'):
            u, v = (m.get(t) or m['pbrMetallicRoughness'].get(t) for m in (x, y))
            if u:
                (iu, su), (iv, sv) = a.image(u), b.image(v)
                if iu.shape != iv.shape or su != sv:
                    out.append('material %d %s: %s / %s' % (k, t, iu.shape, iv.shape))
                elif np.abs(iu - iv).max() > 1:               # one level of 255: rounding in a resized tint mask (Feng)
                    shade = max(shade, int(np.abs(iu - iv).max()))
                    out.append('material %d %s: %d pixels differ, by up to %d' % (k, t, (iu != iv).any(-1).sum(), np.abs(iu - iv).max()))
    if len(a.doc['images']) != len(b.doc['images']):
        out.append('%d / %d images' % (len(a.doc['images']), len(b.doc['images'])))
    if far > 1e-5:
        out.append('a joint or vertex is %g m off' % far)
    return out, far, shade


def main():
    game, reference, made = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    codes = sys.argv[4:] or ['art'] + sorted(p.stem for p in reference.glob('*.glb'))
    with tempfile.TemporaryDirectory() as work:
        source, exe = Path(work, 'build.cpp'), Path(work, 'build.exe')
        source.write_text(MAIN, encoding='utf-8')
        subprocess.run([r'C:\Program Files\LLVM\bin\clang-cl.exe', '/std:c++20', '/O2', '/EHsc', '/W4', '/D_CRT_SECURE_NO_WARNINGS', '/I' + str(KERNEL), str(source),
                        '/Fe' + str(exe), '/Fo' + str(Path(work, 'build.obj')), '/link', 'ole32.lib', 'windowscodecs.lib'], check=True)
        result = subprocess.run([str(exe), game, str(made)] + codes).returncode
    wrong = 0
    for code in codes:
        if code == 'art':
            out = []
            for p in sorted(reference.glob('game_art*.png')):
                a, b = (np.asarray(Image.open(f)).astype(int) if f.exists() else None for f in (p, made / p.name))
                if b is None or a.shape != b.shape:
                    out.append('%s missing or of another size' % p.name)
                elif np.abs(a - b).max() > 1:
                    out.append('%s: %d pixels differ, by up to %d' % (p.name, (a != b).any(-1).sum(), np.abs(a - b).max()))
        elif not (made / (code + '.glb')).exists():
            out = ['not built']
        else:
            out, far, shade = compare(Glb(reference / (code + '.glb')), Glb(made / (code + '.glb')))
        wrong += bool(out)
        if out:
            print('%s: %s' % (code, '; '.join(out[:6])))
    print('%d of %d entries the same as the tool\'s' % (len(codes) - wrong, len(codes)))
    return 1 if result or wrong else 0


if __name__ == '__main__':
    sys.exit(main())
