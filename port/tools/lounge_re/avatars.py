"""Fighting Lounge avatars from the player's own game files: finds each fighter's default costume, face, textures and
skeleton in the installed game, poses it, and writes one GLB per fighter to a folder OUTSIDE the repository
(%LOCALAPPDATA%/TTT2Recomp/lounge_avatars by default). Nothing this writes may be committed or shipped.

    python avatars.py --list                 the roster and what was paired for each fighter
    python avatars.py kaz xia                build those fighters
    python avatars.py --all                  build every fighter
    python avatars.py --preview out.png kaz  a software render of the posed fighter (no GLB)

How a fighter is put together (MEASURED on the Xbox 360 files, 2026-12-15):
  - each fighter has an item table (BXML, see bxml.py) next to its models. Its items of type "default costume"
    are the first costume: each names its model files and gives each one's number (`mi`) among the models of the
    fighter's pack, counted in archive order. That number is the only link for models whose meshes are not named
    after the file (Miguel's hair, sashes, tails, cloth). An item can have a second model list (section B), used
    when one of the items it names is worn too. Items for one move only (wings, weapons, a phone) are left out;
  - the face (mesh `cha:kao_O_OBJ`) is in the fighter's base body model in archive 8. That model has no name; it is
    paired by the vertices it shares with the costume (the seams are bit-identical). Its other meshes are body
    pieces for costumes that show skin, in alternative lengths: the default costume carries its own skin, so only
    the face is taken;
  - a material has up to four textures: colour, normal map, specular map, tint mask (see detail_maps);
  - textures are NTXR entries named by a GIDX number; a number can occur more than once (the same texture in two
    packs), the occurrence nearest the model is used;
  - cloth colours: a material's NU_vReg_04 is a tint (its w is a palette number), applied where the fourth texture
    is red and not green. What green selects (NU_vReg_05?) is NOT known: those areas keep the texture's own colour;
  - every costume part indexes its own BONE skeleton (138 shared body bones, then that part's OPT bones). The item
    table gives its number (`bi` in the fighter's pack, `bci` in the shared pack); without a table it is chosen
    by fit (each vertex near its strongest bone's line).
"""
import json
import os
import pickle
import struct
import sys

import numpy as np

import bone
import bxml
import ndxr
import ntxr
import ttt2fs

HERE = os.path.dirname(os.path.abspath(__file__))
CACHE = os.path.join(HERE, 'avatar_cache.pkl')            # derived from game data: gitignored (*.pkl)
OUT = os.path.join(os.environ.get('LOCALAPPDATA', '.'), 'TTT2Recomp', 'lounge_avatars')
BODY_BONES = 138
DEFAULT_COSTUME = '\u30c7\u30d5\u30a9\u30eb\u30c8\u30b3\u30b9\u30c1\u30e5\u30fc\u30e0'   # an item's EquipType in the game's table
OWN_EFFECT = '\u30ad\u30e3\u30e9\u56fa\u6709\u30a8\u30d5\u30a7\u30af\u30c8'             # the Technique of wings
# Default items a standing fighter does not show: Kazuya's devil form, Devil Jin's wings (out for some moves only),
# the weapons Mokujin and Combot borrow.
NOT_WORN = ('kaz_tg2_', 'EvilHorn', 'exp_ExtraParts', 'exp_1p_all')   # in an item's label
NOT_WORN_FILES = ('dvj_exp_1pwing',)
NORMAL_GREEN = 1.0                                            # the sign of a normal map's green for the lounge's shader
HEAD, EYES = 106, (113, 116)                                   # body bones: ATAMA_Joint, L_Eye_Joint, R_Eye_Joint
NOT_OFFERED = ('ogr',)                                        # not in the lounge's list (lounge_fighters.h): Ogre renders too dark
HIDDEN = ('nondisplay', '_Dummy', '_dummy', '_sim_', '_Calc')    # meshes for the cloth simulation, never drawn
VERSION = 11                                                   # of the model files written: 2 = one skinned mesh


def _key(pos):
    return set(map(tuple, np.round(pos, 1)))


class Game:
    """Indexes of the installed game, built once and cached."""

    def __init__(self):
        self.models = ttt2fs.ndxr_index(os.path.join(HERE, 'ndxr_index.json'))
        self.by_name = {}
        for i, at, size, n, names in self.models:
            for name in names:
                self.by_name.setdefault(name, (i, at, size))
        self.cache = pickle.load(open(CACHE, 'rb')) if os.path.exists(CACHE) else {}

    def save(self):
        pickle.dump(self.cache, open(CACHE, 'wb'))

    def model(self, name):
        i, at, size = self.by_name[name]
        return ndxr.parse(ttt2fs.read(i, at, at + size)), (i, at)

    def roster(self):
        """{code: [(file name, (archive, offset, size))]}: the models of each fighter's first costume."""
        if 'roster3' not in self.cache:
            out = {}
            self.cache['part_bones'] = {}
            for name in self.by_name:
                if name.endswith('_upb_1p') and len(name) == 10 and name[:3] + '_lob_1p' in self.by_name and name[:3] not in NOT_OFFERED:
                    c = name[:3]
                    out[c] = self.costume(c) or [(c + '_' + p, self.by_name[c + '_' + p]) for p in ('upb_1p', 'lob_1p', 'hed_1p', 'fac_1p') if c + '_' + p in self.by_name]
            self.cache['roster3'] = dict(sorted(out.items()))
            self.save()
        return self.cache['roster3']

    def part_bones(self, code):
        """{file name: (archive, offset)} of the BONE each part of the first costume uses, from the item table."""
        self.roster()
        return self.cache['part_bones'].get(code, {})

    def bone_lists(self):
        """{archive: sorted offsets of its BONE chunks}."""
        if 'bone_lists' not in self.cache:
            out = {}
            for i, at, n, names in bone.index():
                out.setdefault(i, []).append(at)
            self.cache['bone_lists'] = {i: sorted(v) for i, v in out.items()}
            self.save()
        return self.cache['bone_lists']

    # ---- the game's item tables
    def tables(self):
        """{code: (archive, offset, size)} of each fighter's item table."""
        if 'tables' not in self.cache:
            import mmap
            import re
            out = {}
            for i in range(64):
                p = ttt2fs.archive_path(i)
                if not os.path.exists(p):
                    continue
                with open(p, 'rb') as f:
                    m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
                    at = m.find(b'BXML')
                    while at != -1:
                        size = min(struct.unpack_from('>I', m, at + 4)[0] + 8, len(m) - at)
                        pool = struct.unpack_from('>I', m, at + 8)[0]
                        if 0x20 < pool < size < (8 << 20) and m[at + pool:at + pool + 13] == b'InstanceInfo\0':
                            named = re.search(rb'([a-z0-9]{3})/\1_(upb|lob)_1p\.nud', m[at:at + size])
                            if named:
                                out.setdefault(named.group(1).decode(), (i, at, size))
                        at = m.find(b'BXML', at + 4)
                    m.close()
            self.cache['tables'] = out
            self.save()
        return self.cache['tables']

    def costume(self, code, swim=False):
        """[(file name, (archive, offset, size))] of the first costume from the item table; [] without a table.
        swim=True: the fighter's swimsuit (the item `<code>_opi_dlc_mizugi`, one piece for the whole body) in place of
        the first costume's upper and lower body; [] when the table has none."""
        where = self.tables().get(code)
        if not where:
            return []
        i, at, size = where
        pack = sorted(m for m in self.models if m[0] == i)
        place = {m[1]: k for k, m in enumerate(pack)}
        items = bxml.parse(ttt2fs.read(i, at, at + size))[2]

        def file(group):
            return group[1]['Filename'].split('/')[-1].rsplit('.', 1)[0]

        # where the pack starts: the models that do carry their file's name vote
        votes = {}
        for item in items:
            for section in item[2]:
                for group in section[2] if section[0] == 'Model' else ():
                    if 'mi' in group[1] and file(group) in self.by_name and self.by_name[file(group)][0] == i:
                        for m in pack:
                            if file(group) in m[4]:
                                start = place[m[1]] - int(group[1]['mi'])
                                votes[start] = votes.get(start, 0) + 1
        if not votes:
            return []
        start = max(votes, key=votes.get)
        # A part's skeleton: `bi` is its number among the BONE chunks of the fighter's pack (a pack ends with its
        # item table, so it starts after the table before it), `bci` its number, from 1, among those of the shared
        # pack in archive 17. MEASURED: on the parts the fit agreed with, both rules hold for every fighter checked.
        import bisect
        lists = self.bone_lists()
        before = max((t[1] for t in self.tables().values() if t[0] == i and t[1] < at), default=0)
        first = bisect.bisect_left(lists.get(i, []), before)
        skeletons = self.cache.setdefault('part_bones', {}).setdefault(code, {})
        worn = []
        for item in items:
            data = [k[1] for k in item[2] if k[0] == 'Data']
            if not data or data[0].get('EquipType') != DEFAULT_COSTUME:
                continue
            # a `Technique` is an item for one move (Devil Jin's and Angel's entry is their wings and stays in)
            if data[0].get('Technique', OWN_EFFECT) != OWN_EFFECT or any(w in item[1]['label'] for w in NOT_WORN):
                continue
            if swim and any(w in item[1]['label'] for w in ('_upb_', '_lob_', '_exp_')):   # nor a weapon in the pool
                continue
            worn.append(item)
        if swim:
            suits = [item for item in items if item[1]['label'].endswith('_opi_dlc_mizugi')]
            if not suits:
                return []
            worn.append(suits[0])
        labels = {item[1]['label'] for item in worn}
        out = []
        for item in worn:
            sections = {k[1].get('section'): k[2] for k in item[2] if k[0] == 'Model'}
            second = [k[1]['Name'] for c in item[2] if c[0] == 'ModelBConditions' for k in c[2]]
            groups = sections['B'] if sections.get('B') and any(n in labels for n in second) else sections.get('A', [])
            for group in groups:
                k = start + int(group[1].get('mi', -1 - start))
                # `ei` is a glow effect, not a part
                if 'ei' in group[1] or not 0 <= k < len(pack) or file(group) in NOT_WORN_FILES:
                    continue
                entry = (file(group), (pack[k][0], pack[k][1], pack[k][2]))
                if entry not in out:
                    out.append(entry)
                    if 'bci' in group[1] and 0 < int(group[1]['bci']) <= len(lists.get(17, [])):
                        skeletons[file(group)] = (17, lists[17][int(group[1]['bci']) - 1])
                    elif 'bi' in group[1] and first + int(group[1]['bi']) < len(lists.get(i, [])):
                        skeletons[file(group)] = (i, lists[i][first + int(group[1]['bi'])])
        return out

    # ---- textures
    def textures(self):
        """{GIDX: [(archive, NTXR offset, number in it)]}: every occurrence."""
        if 'textures' not in self.cache:
            import mmap
            occ = {}
            for i in range(64):
                p = ttt2fs.archive_path(i)
                if not os.path.exists(p):
                    continue
                with open(p, 'rb') as f:
                    m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
                    at = m.find(b'NTXR')
                    while at != -1:
                        try:
                            count = struct.unpack_from('>H', m, at + 6)[0]
                            h = at + 0x10
                            for k in range(count):
                                total, _, _, header = struct.unpack_from('>IIIH', m, h)
                                g = m.find(b'GIDX', h, h + header)
                                if g >= 0:
                                    occ.setdefault(struct.unpack_from('>I', m, g + 8)[0], []).append((i, at, k))
                                if total <= 0:
                                    break
                                h += total
                        except struct.error:
                            pass
                        at = m.find(b'NTXR', at + 4)
            self.cache['textures'] = occ
            self.save()
        return self.cache['textures']

    def texture(self, gidx, near):
        """RGBA array of texture `gidx`, from the occurrence nearest to `near` = (archive, offset); None if absent."""
        occ = self.textures().get(gidx)
        if not occ:
            return None
        i, at, k = min(occ, key=lambda o: (o[0] != near[0], abs(o[1] - near[1])))
        d = ttt2fs.read(i, at, at + ntxr.size_at(lambda a, b: ttt2fs.read(i, a, b), at))
        return ntxr.decode(ntxr.parse(d)[k], tiled=False)

    # ---- the base body (face) of a fighter
    def bases(self):
        if 'bases' not in self.cache:
            out = []
            for i, at, size, n, names in self.models:
                if i == 8 and 'cha:kao_O_OBJ' in names:
                    objs = ndxr.parse(ttt2fs.read(i, at, at + size))
                    keys = set()
                    for o in objs:
                        for p in o['polys']:
                            keys |= _key(p['pos'])
                    out.append(((i, at, size), keys))
            self.cache['bases'] = out
            self.save()
        return self.cache['bases']

    def base_of(self, parts):
        """((archive, offset, size), shared vertex count, tied candidates) of the base body sharing most vertices."""
        keys = set()
        for objs in parts:
            for o in objs:
                for p in o['polys']:
                    keys |= _key(p['pos'])
        scores = sorted(((len(keys & k), where) for where, k in self.bases()), reverse=True)
        ties = [where for s, where in scores if s == scores[0][0]]
        return scores[0][1], scores[0][0], ties

    # ---- skeletons
    def skeletons(self):
        """[(archive, offset, skeleton dict with 'world' positions)] of every distinct BONE chunk with the body bones."""
        if 'skeletons' not in self.cache:
            out, seen = [], set()
            for i, at, n, names in bone.index():
                if n < BODY_BONES or not names[0].startswith('cha:'):
                    continue
                s = bone.load(i, at)
                sig = (tuple(s['names']), s['pos'].round(2).tobytes())
                if sig in seen:
                    continue
                seen.add(sig)
                s['world'] = np.array([m[:3, 3] for m in bone.world(s)])
                out.append((i, at, s))
            self.cache['skeletons'] = out
            self.save()
        return self.cache['skeletons']

    def skeleton_of(self, objs, exact=None):
        """The BONE of a model, as (score, archive, offset, skeleton, extra fit): the one at `exact` = (archive,
        offset) when the item table names it and it has enough bones, else the one the vertices fit best. For a model with
        vertices on bones past the shared body ones (they are what tells two costumes apart) the score is the mean
        distance in mm of such a vertex to its strongest bone's line (the bone to each of its children, or as far
        again past a last bone). Without such vertices: the mean distance of each vertex to its strongest bone.
        `extra fit` is the first score, or 0 when the model has no such vertices. A right skeleton scores well under
        200; over EXTRA_FIT nothing fits (Ogre) and rig() does not trust the extra bones."""
        polys = [p for o in objs for p in o['polys'] if len(p['pos'])]
        pos = np.concatenate([p['pos'] for p in polys]).astype(float)
        top = np.concatenate([p['bones'][np.arange(len(p['pos'])), p['wts'].argmax(1)] for p in polys])
        need = int(max(p['bones'][p['wts'] > 0].max() for p in polys))
        extra = [(k, pos[top == k]) for k in np.unique(top) if k >= BODY_BONES]
        count = sum(len(v) for k, v in extra)
        best = None
        candidates = self.skeletons()
        if exact:
            s = bone.load(*exact)
            if len(s['names']) > need:
                s['world'] = np.array([m[:3, 3] for m in bone.world(s)])
                # the named one first; the others are still looked at when it fits badly (Feng's trousers: 966 mm)
                candidates = [(exact[0], exact[1], s)] + candidates
        for i, at, s in candidates:
            n = len(s['names'])
            if n <= need:
                continue
            if extra:
                world, parent = s['world'], s['parent']
                kids = s.get('kids')
                if kids is None:
                    kids = s['kids'] = {}
                    for k in range(n):
                        if 0 <= parent[k] < n and parent[k] != k:
                            kids.setdefault(parent[k], []).append(k)
                total = 0.0
                for k, v in extra:
                    a = world[k]
                    ends = [world[c] for c in kids.get(k, ())]
                    if not ends and 0 <= parent[k] < n:
                        ends = [a + (a - world[parent[k]])]
                    near = np.linalg.norm(v - a, axis=1)
                    for e in ends:
                        ab = e - a
                        length = ab @ ab
                        if length > 1e-6:
                            t = np.clip(((v - a) @ ab) / length, 0, 1)
                            near = np.minimum(near, np.linalg.norm(v - (a + t[:, None] * ab), axis=1))
                    total += near.sum()
                    if best is not None and total / count > best[0]:
                        break
                score = total / count
            else:
                score = float(np.linalg.norm(pos - s['world'][top], axis=1).mean())
            if best is None or score < best[0]:
                best = (score, i, at, s, score if extra else 0.0)
            # only when it comes first: met again in the list, a better one may still follow (Feng's trousers)
            if exact and s is candidates[0][2] and (i, at) == tuple(exact) and best[4] <= 2 * EXTRA_FIT:
                break
        return best


EXTRA_FIT = 250.0                                             # mm: see Game.skeleton_of


# ---- materials
def material_of(d, at, names_at):
    """{'textures': [GIDX...], 'alpha': 'opaque' | 'mask' | 'blend', 'cutoff', 'double', 'props': {name: [floats]}} of
    the NDXR material at d[at] (header 0x20 bytes: source blend factor at +8, texture count +0x0A, alpha test +0x0E,
    reference +0x10, cull mode +0x12; then 0x18 bytes a texture; then properties: size, name offset, count, floats).
    'clamp': whether the colour texture stops at its edge, across and down (a texture's bytes +0x0C and +0x0D.
    MEASURED on six fighters: 0 where the coordinates run far past 0..1, so it repeats; 2 where they stay inside,
    so it clamps. Hairline pieces reach a little past the edge and need the clamp, or the other edge shows)."""
    src, count, dst, test, func, ref, cull = struct.unpack_from('>HHHBBHH', d, at + 8)
    out = dict(textures=[struct.unpack_from('>I', d, at + 0x20 + k * 0x18)[0] for k in range(min(count, 16))],
               alpha='mask' if test else 'blend' if src else 'opaque', cutoff=ref / 255.0, double=cull == 0, props={})
    out['clamp'] = (count > 0 and d[at + 0x2C] == 2, count > 0 and d[at + 0x2D] == 2)
    q = at + 0x20 + count * 0x18
    while True:
        size, name, n = struct.unpack_from('>III', d, q)
        end = d.index(b'\0', names_at + name)
        out['props'][d[names_at + name:end].decode('latin1')] = list(struct.unpack_from('>%df' % (n & 0xFF), d, q + 0x10))
        if size == 0:
            break
        q += size
    return out


def names_start(d):
    a, b, c, e = struct.unpack_from('>iiii', d, 0x10)
    return a + 0x30 + b + c + e


def resize(img, w, h):
    from PIL import Image
    return np.asarray(Image.fromarray(img).resize((w, h), Image.BILINEAR))


def baked_texture(game, mat, near):
    """The material's colour map as RGBA with the cloth tint multiplied in (see the module text). None if absent."""
    if not mat['textures']:
        return None
    img = game.texture(mat['textures'][0], near)
    if img is None:
        return None
    img = img.copy()
    tint = mat['props'].get('NU_vReg_04')
    if tint and sum(tint[:3]) > 0 and len(mat['textures']) > 3:
        mask = game.texture(mat['textures'][3], near)
        if mask is not None:
            mask = resize(mask, img.shape[1], img.shape[0]).astype(float) / 255
            t = (mask[..., 0] * (1 - mask[..., 1]))[..., None]
            img[..., :3] = np.clip(img[..., :3] * (1 + t * (np.array(tint[:3]) - 1)), 0, 255).astype(np.uint8)
    if mat['alpha'] == 'opaque':
        img[..., 3] = 255
    return img


DETAIL_TILE = 100.0                                           # mm of surface to one repeat of the fine detail (lounge_detail.h)


def surface_kinds(image, spec):
    """Which kind of fine detail each texel of a specular map gets, as its alpha: 0 skin, 128 cloth, 255 hard
    (leather, metal). The game does not store this. Hard is where the map mirrors or shines strongly; skin is where
    the colour texture has a skin tone; cloth is the rest. A wrong guess costs little: the detail is faint."""
    from PIL import Image
    h, w = spec.shape[:2]
    colour = np.asarray(Image.fromarray(image).convert('RGB').resize((w, h), Image.LANCZOS)).astype(float) / 255
    high, low = colour.max(-1), colour.min(-1)
    sat = (high - low) / np.maximum(high, 1e-6)
    r, g, b = colour[..., 0], colour[..., 1], colour[..., 2]
    hue = np.degrees(np.arctan2(np.sqrt(3) * (g - b), 2 * r - g - b)) % 360
    hard = (spec[..., 2] > 64) | (spec[..., 0] > 115)
    skin = ~hard & ((hue < 45) | (hue > 350)) & (sat > 0.15) & (sat < 0.7) & (high > 0.25)
    kind = np.where(hard, 255, np.where(skin, 0, 128)).astype(np.uint8)
    return np.dstack([spec[..., :3], kind])


def detail_maps(game, mat, near):
    """(normal map, specular map) of a material with the game's four textures, as RGB arrays, or (None, None).
    MEASURED on the files: the second texture holds a tangent-space normal with x in alpha and y in green (red and
    blue are 0); the third has specular strength in red, a second strength in green that is only set on metal and
    silk (taken as how much the surface mirrors) and gloss in alpha. Written out as: a plain RGB normal map, and
    red = specular strength, green = roughness (1 - 0.7 gloss), blue = mirroring."""
    if len(mat['textures']) < 3 or mat['alpha'] != 'opaque':
        return None, None
    bumps, shine = game.texture(mat['textures'][1], near), game.texture(mat['textures'][2], near)
    if bumps is None or shine is None or bumps[..., 0].max() > 8 or bumps[..., 2].max() > 8:
        return None, None                                     # not in the normal map's packing
    x, y = bumps[..., 3] / 127.5 - 1, bumps[..., 1] / 127.5 - 1
    z = np.sqrt(np.clip(1 - x * x - y * y, 0, 1))
    normal = np.clip(np.stack([x, y * NORMAL_GREEN, z], -1) * 127.5 + 127.5, 0, 255).astype(np.uint8)
    gloss = shine[..., 3] / 255.0
    spec = np.stack([shine[..., 0], np.clip((1 - 0.7 * gloss) * 255, 0, 255).astype(np.uint8), shine[..., 1]], -1).astype(np.uint8)
    return normal, spec


# ---- posing: rotations about the bind positions of the main joints, in the model's own axes (mm, Y up, the
# fighter faces +Z, its left is +X). Every other bone follows a main one rigidly.
MAIN = {'HARA_ROT1': None, 'MUNE1_jnt': 'HARA_ROT1', 'MUNE2_jnt': 'MUNE1_jnt', 'KOSHI_jnt': 'HARA_ROT1',
        'KUBI_jnt': 'MUNE2_jnt', 'ATAMA_jnt': 'KUBI_jnt',
        'SAKOTSU_R_jnt': 'MUNE2_jnt', 'KATA_R_jnt': 'SAKOTSU_R_jnt', 'UDE_R_jnt': 'KATA_R_jnt', 'TE_R_jnt': 'UDE_R_jnt',
        'SAKOTSU_L_jnt': 'MUNE2_jnt', 'KATA_L_jnt': 'SAKOTSU_L_jnt', 'UDE_L_jnt': 'KATA_L_jnt', 'TE_L_jnt': 'UDE_L_jnt',
        'MOMO_R_jnt': 'KOSHI_jnt', 'HIZA_R_jnt': 'MOMO_R_jnt', 'ASHI_R_jnt': 'HIZA_R_jnt', 'TSUMASAKI_R_jnt': 'ASHI_R_jnt',
        'MOMO_L_jnt': 'KOSHI_jnt', 'HIZA_L_jnt': 'MOMO_L_jnt', 'ASHI_L_jnt': 'HIZA_L_jnt', 'TSUMASAKI_L_jnt': 'ASHI_L_jnt'}
# a helper bone's name stem -> the main bone it follows (side kept); after animate.py's DRIVERS
FOLLOW = {'KATA': 'KATA', 'UDE': 'UDE', 'HIJI': 'UDE', 'MOMO': 'MOMO', 'SUNE': 'HIZA', 'HIZA': 'HIZA', 'HIP': 'MOMO',
          'KENKO': 'SAKOTSU', 'SAKOTSU': 'SAKOTSU', 'MUNE': 'MUNE2', 'KATABACK': 'MUNE2', 'ude': 'UDE', 'hiji': 'UDE',
          'kata': 'KATA', 'hiza': 'HIZA', 'momo': 'MOMO', 'fukura': 'HIZA', 'KUBI': 'KUBI', 'ATAMA': 'ATAMA'}


def rot(axis, degrees):
    a = np.radians(degrees)
    c, s = np.cos(a), np.sin(a)
    m = np.eye(4)
    if axis == 'x':
        m[1:3, 1:3] = [[c, -s], [s, c]]
    elif axis == 'y':
        m[0, 0], m[0, 2], m[2, 0], m[2, 2] = c, s, -s, c
    else:
        m[0:2, 0:2] = [[c, -s], [s, c]]
    return m


def move(x, y, z):
    m = np.eye(4)
    m[:3, 3] = (x, y, z)
    return m


def short(name):
    return name.split(':')[-1]


MAIN_ORDER = list(MAIN)                                       # the palette's first joints, in this order
PALETTE = 96                                                  # joints a fighter can have (the renderer's limit)


def main_of_body(skel):
    """For each bone of the body skeleton, the number (in MAIN_ORDER) of the main joint it moves with: itself, the
    joint its name says it helps (FOLLOW), or the nearest main joint up its parents."""
    names = [short(n) for n in skel['names']]
    at = {n: k for k, n in enumerate(names)}
    out = [None] * len(names)

    def resolve(k, depth=0):
        if out[k] is not None:
            return out[k]
        name = names[k]
        if name in MAIN:
            out[k] = MAIN_ORDER.index(name)
            return out[k]
        stem = name.replace('slide_', '').split('_')[0]
        upper = name.upper() + '_'
        side = '_R_' if '_R_' in upper else '_L_' if '_L_' in upper else '_'
        target = FOLLOW.get(stem)
        for cand in ((target + side + 'jnt', target + '_jnt') if target else ()):
            if cand in MAIN and cand in at:
                out[k] = MAIN_ORDER.index(cand)
                return out[k]
        parent = skel['parent'][k]
        out[k] = resolve(parent, depth + 1) if 0 <= parent < len(names) and parent != k and depth < 64 else 0
        return out[k]

    for k in range(len(names)):
        resolve(k)
    return out


def main_pivots(skel):
    """Bind position of each main joint (a joint the skeleton lacks sits on its parent)."""
    names = [short(n) for n in skel['names']]
    world = bone.world(skel)
    out = []
    for name in MAIN_ORDER:
        if name in names:
            out.append(np.array(world[names.index(name)][:3, 3], dtype=float))
        else:
            out.append(out[MAIN_ORDER.index(MAIN[name])].copy() if MAIN[name] else np.zeros(3))
    return out


FINGERS = [f + n + side for side in ('_R', '_L') for f in ('OYA', 'HITO', 'NAKA', 'KUSU', 'KO') for n in '321']
LIDS = ['L_UwaMabuta_Joint', 'R_UwaMabuta_Joint']
LEGS = ('MOMO', 'HIZA', 'ASHI', 'TSUMASAKI')


def nearest_main(pivots, point):
    """The main joint whose bone (the joint to each joint under it) is nearest to `point`."""
    best = (1e30, 0)
    for k, name in enumerate(MAIN_ORDER):
        ends = [pivots[c] for c, other in enumerate(MAIN_ORDER) if MAIN[other] == name] or [pivots[k]]
        for e in ends:
            ab = e - pivots[k]
            length = ab @ ab
            t = np.clip(((point - pivots[k]) @ ab) / length, 0, 1) if length > 1e-6 else 0.0
            best = min(best, (float(np.linalg.norm(point - (pivots[k] + t * ab))), k))
    return best[1]


def rig(pieces, body):
    """Gives every piece 'joint': for each of its bones the palette joint that moves it. Returns the palette:
    [{'kind', 'parent': palette number or -1, 'pivot': xyz, 'tip': xyz or None}]. The first joints are MAIN_ORDER
    (kind 'main'). After them, as lounge_anim.h moves them:
      finger  the three bones of each finger of the body skeleton ('tip': where the next bone starts);
      lid     the two upper eyelids ('tip': a point ahead of the joint);
      skirt   a chain of a costume part's extra bones on the hips that points down (a skirt or coat panel);
      hang    any other such chain below the neck that does not point down in the bind pose (a sash, a tassel, a
              strap: the game's cloth simulation drops those); it turns about its root to point down. A chain
              that points up steeply stands on its root and stays as it is. On the head (hair) only a chain of
              150 mm or more hangs: a braid, a ponytail, the ends of a headband;
      stiff   a wing, a tail, or a chain too long for a sash: it keeps its shape, and is lifted about its root
              when its lowest point ('tip': the lowest vertex on it) would go under the floor.
    A chain is a bone outside a chain with the single line of bones under it (two or more, 120 mm or more, with
    vertices on them); where bones branch, each branch is looked at on its own."""
    names = [short(n) for n in body['names']]
    at = {n: k for k, n in enumerate(names)}
    world = bone.world(body)
    place = lambda name: np.array(world[at[name]][:3, 3], dtype=float)
    main_of = list(main_of_body(body))
    pivots = main_pivots(body)
    palette = [dict(kind='main', parent=MAIN_ORDER.index(MAIN[n]) if MAIN[n] else -1, pivot=pivots[k], tip=None) for k, n in enumerate(MAIN_ORDER)]
    used = set()
    for p in pieces:
        if len(p['skel']['names']) >= BODY_BONES:
            used.update(int(b) for b in np.unique(p['bones'][p['wts'] > 0]) if b < BODY_BONES)
    if all(f in at for f in FINGERS) and any(at[f] in used for f in FINGERS):
        for f in FINGERS:
            k = at[f]
            q = body['parent'][k]
            parent = main_of[q] if names[q] not in FINGERS else None
            if parent is None:
                parent = next(n for n, j in enumerate(palette) if j.get('bone') == q)
            child = [c for c in range(len(names)) if body['parent'][c] == k and names[c] in FINGERS]
            here = place(f)
            tip = place(names[child[0]]) if child else here + (here - np.array(world[q][:3, 3], dtype=float))
            palette.append(dict(kind='finger', parent=parent, pivot=here, tip=tip, bone=k))
            main_of[k] = len(palette) - 1
    for upper in LIDS:
        if upper in at and at[upper] in used:                 # the joint sits inside the eye: the lid turns about it
            palette.append(dict(kind='lid', parent=MAIN_ORDER.index('ATAMA_jnt'), pivot=place(upper), tip=place(upper) + np.array([0.0, 0.0, 10.0])))
            main_of[at[upper]] = len(palette) - 1
    neck = pivots[MAIN_ORDER.index('KUBI_jnt')][1]
    seen = {}
    for p in pieces:
        skel = p['skel']
        if id(skel) in seen:
            p['joint'] = seen[id(skel)]
            continue
        n = len(skel['names'])
        parent = skel['parent']
        joint = [main_of[k] if k < len(main_of) else 0 for k in range(max(n, BODY_BONES))]
        children = {}
        for k in range(BODY_BONES, n):
            children.setdefault(parent[k], []).append(k)
        weighted = set()
        for q in pieces:
            if q['skel'] is skel:
                weighted.update(int(b) for b in np.unique(q['bones'][q['wts'] > 0]))
        pivot = None
        wing = any('wing' in q.get('part', '') for q in pieces if q['skel'] is skel)
        decided = set()

        def stiff(k, root):
            """Bone k and all under it as one stiff joint, if any of it comes near the floor."""
            group, todo = [], [k]
            while todo:
                b = todo.pop()
                group.append(b)
                todo.extend(children.get(b, ()))
            decided.update(group)
            cloud = [q['pos'][(np.isin(q['bones'], group) & (q['wts'] > 0)).any(1)] for q in pieces if q['skel'] is skel]
            cloud = np.concatenate(cloud) if cloud else np.zeros((0, 3))
            if len(cloud) < 3 or len(palette) >= PALETTE:
                return
            low = cloud[cloud[:, 1].argmin()].astype(float)
            if low[1] > 900 or np.linalg.norm(low - root) < 250:
                return                                        # it cannot reach the floor, or it is too short to matter
            palette.append(dict(kind='stiff', parent=joint[parent[k]], pivot=root.copy(), tip=low))
            for b in group:
                joint[b] = len(palette) - 1

        if not all(q['trusted'] for q in pieces if q['skel'] is skel):
            # no skeleton fits this part's extra bones: each goes with the main bone its vertices are nearest to
            for k in range(BODY_BONES, len(joint)):
                cloud = [q['pos'][((q['bones'] == k) & (q['wts'] > 0)).any(1)] for q in pieces if q['skel'] is skel]
                cloud = np.concatenate(cloud) if cloud else np.zeros((0, 3))
                joint[k] = nearest_main(pivots, cloud.mean(0)) if len(cloud) else 0
            seen[id(skel)] = p['joint'] = np.array(joint)
            continue
        for k in range(BODY_BONES, n):
            q = parent[k]
            if not (0 <= q < k):
                joint[k] = 0
                continue
            joint[k] = joint[q]
            if k in decided:
                continue                                      # part of a chain or a stiff group that was looked at
            if joint[q] >= len(MAIN_ORDER) or len(palette) >= PALETTE:
                continue                                      # inside a chain already (or on a finger)
            if pivot is None:
                pivot = np.array([m[:3, 3] for m in bone.world(skel)])
            if wing:
                stiff(k, pivot[k])
                continue
            line = [k]
            while len(children.get(line[-1], ())) == 1:
                line.append(children[line[-1]][0])
            if len(line) < 2 or not weighted.intersection(line):
                continue
            decided.update(line[1:])                          # a chain that is turned down is not looked at again from its second bone
            d = pivot[line[-1]] - pivot[k]
            length = np.linalg.norm(d)
            if children.get(line[-1]):
                # the line is the stem of a tree. When what grows on it reaches much further than the stem (Ogre's
                # wings on their 250 mm roots) the whole keeps its shape
                under, todo = [], list(children[line[-1]])
                while todo:
                    b = todo.pop()
                    under.append(b)
                    todo.extend(children.get(b, ()))
                cloud = [q['pos'][(np.isin(q['bones'], under) & (q['wts'] > 0)).any(1)] for q in pieces if q['skel'] is skel]
                cloud = np.concatenate(cloud) if cloud else np.zeros((0, 3))
                if len(cloud) and np.linalg.norm(cloud - pivot[k], axis=1).max() > 2 * max(length, 120):
                    stiff(k, pivot[k])
                    continue
            on = MAIN_ORDER[joint[q]]
            hair = pivot[k][1] > neck
            # hair: 150 mm or more. A chain of bones in hair is there for the game to swing it, so one that lies level
            # in the bind pose (Nina's ponytail straight back, Xiaoyu's pigtails straight out) hangs in the game
            if length < (150 if hair else 120) or (hair and on not in ('ATAMA_jnt', 'KUBI_jnt')):
                continue
            down = -d[1] / length
            if on in ('HARA_ROT1', 'KOSHI_jnt') and down > 0.8:
                kind = 'skirt'
            elif down > (0.35 if on.split('_')[0] in LEGS else 0.8) or down < -0.5:
                continue                                      # it hangs already (on a leg: a hem, a boot strap), or
                                                              # it stands on its root (a trouser leg built from the ankle up)
            elif length > (1400 if hair else 1100) or (not hair and abs(pivot[k][0]) < 30 and d[2] / length < -0.5 and length > 600):
                stiff(k, pivot[k])                            # too long for a sash, or a tail: keeps its shape
                continue
            elif length > 500 and on.split('_')[0] in ('KATA', 'UDE', 'HIJI', 'TE'):
                continue                                      # a long piece along an arm is part of the arm (Ogre)
            else:
                kind = 'hang'
            palette.append(dict(kind=kind, parent=joint[q], pivot=pivot[k].copy(), tip=pivot[line[-1]].copy()))
            joint[k] = len(palette) - 1
        seen[id(skel)] = p['joint'] = np.array(joint)
    return palette


def palette_matrices(palette, pose):
    """The matrix of each palette joint for `pose` = {'root': 4x4, main bone name: 4x4 rotation} (the tool's own
    preview: hanging chains hang, skirts, fingers and eyelids stay as they are)."""
    out = []
    for k, j in enumerate(palette):
        base = pose.get('root', np.eye(4)) if j['parent'] < 0 else out[j['parent']]
        if j['kind'] == 'main':
            turn = pose.get(MAIN_ORDER[k])
            out.append(base if turn is None else base @ move(*j['pivot']) @ turn @ move(*-j['pivot']))
        elif j['kind'] == 'hang':
            d = base[:3, :3] @ (j['tip'] - j['pivot'])
            d /= np.linalg.norm(d)
            at = (base @ np.append(j['pivot'], 1))[:3]
            out.append(move(*at) @ arc(d, np.array([0.0, -1.0, 0.0])) @ move(*-at) @ base)
        else:
            out.append(base)
    return np.array(out)


def arc(a, b):
    """4x4 rotation taking unit vector a to unit vector b by the shortest way."""
    v, c = np.cross(a, b), float(np.dot(a, b))
    m = np.eye(4)
    if c < -0.9999:
        m[:3, :3] = np.diag([1.0, -1.0, -1.0]) if abs(a[0]) > 0.9 else np.diag([-1.0, -1.0, 1.0]) if abs(a[2]) > .9 else np.diag([-1.0, 1.0, -1.0])
        return m
    k = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    m[:3, :3] = np.eye(3) + k + k @ k / (1 + c)
    return m


def arms(lower, forward, elbow, swing=0.0):
    """Both arms: lowered from the T pose, swung forward at the shoulder, bent at the elbow (degrees)."""
    return {'KATA_R_jnt': rot('x', -swing - forward) @ rot('z', lower), 'UDE_R_jnt': rot('y', elbow),
            'KATA_L_jnt': rot('x', swing - forward) @ rot('z', -lower), 'UDE_L_jnt': rot('y', -elbow)}


def poses():
    out = {'stand': dict(arms(74, 4, 16))}
    sit = dict(arms(58, 38, 62))
    for side in 'RL':
        sit['MOMO_%s_jnt' % side] = rot('x', -84)
        sit['HIZA_%s_jnt' % side] = rot('x', 84)
    sit['root'] = move(0, -930, 0)                            # the seat's top at y = 0
    out['sit'] = sit
    for f in range(8):                                        # a walk cycle of eight poses
        ph = 2 * np.pi * f / 8
        p = dict(arms(74, 4, 22, swing=24 * np.sin(ph)))
        for side, sign in (('R', 1), ('L', -1)):
            s = sign * np.sin(ph)
            p['MOMO_%s_jnt' % side] = rot('x', -26 * s - 4)
            p['HIZA_%s_jnt' % side] = rot('x', 8 + 38 * max(0.0, np.sin(ph * 1 + (0.9 if sign > 0 else 0.9 + np.pi))))
        p['root'] = move(0, -14 * abs(np.sin(ph)) , 0)
        p['MUNE1_jnt'] = rot('y', 6 * np.sin(ph))
        out['walk%d' % f] = p
    return out


def covered(points, normals, tris, reach=80.0, inside=3.0):
    """For each point: does the ray from just under it along its normal meet one of `tris` (n, 3, 3) within `reach`?
    That is: is this piece of skin under the costume?"""
    out = np.zeros(len(points), dtype=bool)
    if not len(tris) or not len(points):
        return out
    a, e1, e2 = tris[:, 0], tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0]
    low, high = tris.min(1), tris.max(1)
    for k in range(len(points)):
        d = normals[k]
        o = points[k] - d * inside
        near = np.all((high > o - reach - inside) & (low < o + reach + inside), axis=1)   # triangles in the ray's box
        if not near.any():
            continue
        A, E1, E2 = a[near], e1[near], e2[near]
        h = np.cross(d, E2)
        det = np.einsum('ij,ij->i', E1, h)
        ok = np.abs(det) > 1e-9
        inv = np.where(ok, 1.0 / np.where(ok, det, 1.0), 0.0)
        t0 = o - A
        u = np.einsum('ij,ij->i', t0, h) * inv
        q = np.cross(t0, E1)
        v = (q @ d) * inv
        t = np.einsum('ij,ij->i', E2, q) * inv
        out[k] = bool(np.any(ok & (u >= -1e-4) & (v >= -1e-4) & (u + v <= 1.0001) & (t >= 0) & (t <= reach + inside)))
    return out


def near_any(points, cloud, reach):
    """For each point: is a point of `cloud` within `reach`? (a grid of cells `reach` wide)"""
    cells = {}
    for k, c in enumerate(map(tuple, np.floor(cloud / reach).astype(int))):
        cells.setdefault(c, []).append(k)
    out = np.zeros(len(points), dtype=bool)
    steps = [(x, y, z) for x in (-1, 0, 1) for y in (-1, 0, 1) for z in (-1, 0, 1)]
    for k, (pt, c) in enumerate(zip(points, np.floor(points / reach).astype(int))):
        for dx, dy, dz in steps:
            hit = cells.get((c[0] + dx, c[1] + dy, c[2] + dz))
            if hit and np.any(np.sum((cloud[hit] - pt) ** 2, axis=1) < reach * reach):
                out[k] = True
                break
    return out


def bare_skin(base_objs, costume):
    """The skin the costume leaves open (a bare forearm, a midriff): the base body has every limb in several cuts.
    Of the fullest cut of each (`ude` arms, `asi` legs, `kubi` neck, `hara` belly) this keeps the patches that are
    really bare. A vertex is hidden when it is one of the costume's own vertices, when cloth passes within 40 mm of
    it along its normal (in front or behind: the base body is thicker than tight cloth in places), or when a
    costume vertex is within 15 mm. A triangle with a corner that is not hidden is kept, and of those only the
    connected patches of 24 triangles or more that reach the costume's own vertices or come within 15 mm of them (a
    bare limb always does; a patch of leg inside a wide trouser leg does not). [(object, poly, kept triangles)]."""
    polys = [q for objs in costume for o in objs for q in o['polys'] if len(q['tris'])]
    if not polys:
        return []
    cloud = np.concatenate([q['pos'] for q in polys]).astype(float)
    keys = set(map(tuple, np.round(cloud, 1)))
    tris = np.concatenate([q['pos'][q['tris']] for q in polys]).astype(float)
    out = []
    for prefix in ('ude', 'asi', 'kubi', 'hara'):
        group = [o for o in base_objs if o['name'].startswith(prefix) and o['polys']]
        if not group:
            continue
        o = max(group, key=lambda o: sum(len(q['pos']) for q in o['polys']))
        for q in o['polys']:
            if not len(q['tris']):
                continue
            pos = q['pos'].astype(float)
            own = np.array([tuple(v) in keys for v in np.round(pos, 1)])
            hidden = own.copy()
            rest = np.flatnonzero(~own)
            if len(rest):
                hidden[rest] = near_any(pos[rest], cloud, 15.0)
                rest = np.flatnonzero(~hidden)
            joins = hidden.copy()                             # the costume's own vertices, or right at them
            if len(rest):
                n = q['nrm'][rest].astype(float)
                n /= np.maximum(np.linalg.norm(n, axis=1, keepdims=True), 1e-9)
                hidden[rest] = covered(pos[rest], n, tris, reach=80.0, inside=40.0)
            keep = np.flatnonzero(~hidden[q['tris']].all(1))
            if len(keep) < 24:
                continue
            # connected patches of the kept triangles (joined through the vertices they share by position)
            place = {}
            vertex = np.array([place.setdefault(tuple(v), len(place)) for v in np.round(pos, 1)])
            parent = list(range(len(place)))

            def find(x):
                while parent[x] != x:
                    parent[x] = parent[parent[x]]
                    x = parent[x]
                return x

            for t in q['tris'][keep]:
                r = [find(vertex[c]) for c in t]
                parent[r[1]] = r[0]
                parent[find(r[2])] = r[0]
            root = np.array([find(vertex[t[0]]) for t in q['tris'][keep]])
            good = []
            for r in set(root.tolist()):
                mine = keep[root == r]
                if len(mine) >= 24 and joins[q['tris'][mine]].sum() >= 3:
                    good.append(mine)
            if good:
                out.append((o, q, q['tris'][np.sort(np.concatenate(good))]))
    return out


def assemble(game, code, swim=False):
    """[(pos, nrm, uv, bones, wts, tris, material dict, image RGBA or None, part skeleton)] and the body skeleton.
    swim=True: in the fighter's swimsuit (Game.costume)."""
    worn = game.costume(code, swim=True) if swim else game.roster()[code]
    if not worn:
        raise ValueError('no swimsuit for ' + code)
    parts = [name for name, where in worn]
    loaded = []
    for name, (i, at, size) in worn:
        d = ttt2fs.read(i, at, at + size)
        objs = [o for o in ndxr.parse(d) if not any(h in o['name'] for h in HIDDEN)]
        loaded.append((objs, d, (i, at)))
    body = None
    # The face is in the fighter's base body (a `fac` part is a beard or a face decal, not the face). Animals and
    # robots share no seam with any base: they have no separate face.
    (i, at, size), shared, ties = game.base_of([l[0] for l, name in zip(loaded, parts) if '_fac_' not in name])
    if shared > 0:
        d = ttt2fs.read(i, at, at + size)
        base_objs = ndxr.parse(d)
        face = [o for o in base_objs if o['name'].startswith('cha:kao')]
        # the body skeleton is the first BONE after the base model
        after = [(a, n) for j, a, n, names in bone.index() if j == 8 and a > at]
        body = bone.load(8, min(after)[0])
        skin = {}
        for o, q, tris in bare_skin(base_objs, [l[0] for l in loaded]):
            skin[id(q)] = tris
        loaded.append((face, d, (i, at)))
        if skin:
            loaded.append(([o for o in base_objs if any(id(q) in skin for q in o['polys'])], d, (i, at)))
    # A part without bone weights is placed by an offset the item table only names (Raven's sunglasses). The offsets
    # themselves were not found: glasses go in front of the eyes, where the glasses that are bound to the head sit
    # (measured on four fighters: 20..38 mm in front of the eye joints, 1..19 mm below); anything else is left out.
    for (objs, d, near), name in zip(loaded, parts):
        for o in objs:
            for p in o['polys']:
                if len(p['pos']) and (p['bones'][p['wts'] > 0] < 0).all():
                    if body is not None and '_meg' in name:
                        world = bone.world(body)
                        eyes = (world[EYES[0]][:3, 3] + world[EYES[1]][:3, 3]) / 2
                        p['pos'] = p['pos'] + (eyes + np.array([0.0, -3.0, 25.0])).astype(p['pos'].dtype)
                        p['bones'] = np.zeros_like(p['bones'])
                        p['bones'][:, 0] = HEAD
                        p['wts'] = np.zeros_like(p['wts'])
                        p['wts'][:, 0] = 1
                    else:
                        p['tris'] = p['tris'][:0]
    pieces = []
    for (objs, d, near), part in zip(loaded, parts + [''] * len(loaded)):
        base_skin = shared > 0 and objs and not objs[0]['name'].startswith('cha:kao') and d is loaded[-1][1] and objs is loaded[-1][0] and bool(skin)
        exact = game.part_bones(code).get(part)
        fit = None if base_skin else game.skeleton_of(objs, exact)
        skel = body if base_skin else fit[3]
        trusted = fit is None or fit[4] <= EXTRA_FIT or (exact is not None and fit[1:3] == tuple(exact))
        if body is None:
            body = skel
        mats, images = {}, {}
        for o in objs:
            for p in o['polys']:
                if base_skin:
                    if id(p) not in skin:
                        continue
                    p = dict(p, tris=skin[id(p)])
                if not len(p['tris']):
                    continue
                key = p['tex'][0]
                if key not in mats:
                    mats[key] = material_of(d, key, names_start(d))
                    images[key] = (baked_texture(game, mats[key], near),) + detail_maps(game, mats[key], near)
                pieces.append(dict(pos=p['pos'], nrm=p['nrm'], uv=p['uv'], bones=p['bones'], wts=p['wts'], tris=p['tris'],
                                   mat=mats[key], image=images[key][0], normal=images[key][1], spec=images[key][2], skel=skel, key=(near, key), trusted=trusted, part=part))
    fold_wings(pieces)
    return pieces, body


def fold_wings(pieces):
    """Angel's wings are spread in the bind pose (2.9 m across); the game folds them with its own motion. Here each
    wing is folded on its own bones: the whole wing turns 20 degrees in about the vertical at its root and droops
    15 degrees, and its outer part (from the bone named ...2nd) turns in 45 degrees more and 60 degrees down. Those
    angles were searched for: the smallest wing that keeps clear of the legs' swing, the body and the floor (about
    0.49 m to each side, 0.79 m back, 0.27 m above the floor). An estimate of a folded wing, not the game's pose."""
    def about_y(t):
        c, s_ = np.cos(t), np.sin(t)
        return np.array([[c, 0, s_], [0, 1, 0], [-s_, 0, c]])

    def about(axis, a):
        axis = axis / np.linalg.norm(axis)
        K = np.array([[0, -axis[2], axis[1]], [axis[2], 0, -axis[0]], [-axis[1], axis[0], 0]])
        return np.eye(3) + np.sin(a) * K + (1 - np.cos(a)) * K @ K

    posed = {}
    for p in pieces:
        if 'wing' not in p.get('part', '') or p.get('folded'):
            continue
        skel = p['skel']
        if id(skel) not in posed:
            n, parent = len(skel['names']), skel['parent']
            world = np.array([m[:3, 3] for m in bone.world(skel)])
            mats = [np.eye(4) for _ in range(n)]
            for k in range(BODY_BONES, n):
                m = mats[parent[k]].copy() if parent[k] >= BODY_BONES else np.eye(4)
                side = 1.0 if world[k][0] > 0 else -1.0
                turn = None
                if parent[k] < BODY_BONES and 'wing' in skel['names'][k]:
                    turn = about(np.cross([0.0, 0.0, -1.0], [0.0, 1.0, 0.0]), np.radians(-15.0)) @ about_y(side * np.radians(20.0))
                elif skel['names'][k].endswith('2nd') and k + 1 < n and parent[k + 1] == k:
                    along = world[k + 1] - world[k]
                    along[1] = 0
                    turn = about_y(side * np.radians(45.0))
                    turn = about(np.cross(turn @ along, [0.0, 1.0, 0.0]), np.radians(-60.0)) @ turn
                if turn is not None:
                    t = np.eye(4)
                    t[:3, :3], t[:3, 3] = turn, world[k] - turn @ world[k]
                    m = m @ t
                mats[k] = m
            posed[id(skel)] = np.array(mats)
        mats = posed[id(skel)]
        pos, nrm = np.array(p['pos'], dtype=float), np.array(p['nrm'], dtype=float)
        new_pos, new_nrm = np.zeros_like(pos), np.zeros_like(nrm)
        for j in range(p['bones'].shape[1]):
            m = mats[np.clip(p['bones'][:, j], 0, len(mats) - 1)]
            w = np.asarray(p['wts'][:, j], dtype=float)[:, None]
            new_pos += w * (np.einsum('nij,nj->ni', m[:, :3, :3], pos) + m[:, :3, 3])
            new_nrm += w * np.einsum('nij,nj->ni', m[:, :3, :3], nrm)
        total = np.maximum(np.asarray(p['wts'], dtype=float).sum(1, keepdims=True), 1e-9)
        new_nrm /= np.maximum(np.linalg.norm(new_nrm, axis=1, keepdims=True), 1e-9)
        p['pos'], p['nrm'], p['folded'] = (new_pos / total).astype(np.float32), new_nrm.astype(np.float32), True


def skinned(pieces, palette, pose):
    """Positions and normals of every piece in `pose` (the tool's own preview; the game poses the palette itself)."""
    m = palette_matrices(palette, pose)
    out = []
    for p in pieces:
        b = p['joint'][np.clip(p['bones'], 0, len(p['joint']) - 1)]
        blend = np.einsum('vk,vkij->vij', p['wts'], m[b])
        pos = np.einsum('vij,vj->vi', blend, np.concatenate([p['pos'], np.ones((len(p['pos']), 1))], 1))[:, :3]
        nrm = np.einsum('vij,vj->vi', blend[:, :3, :3], p['nrm'])
        nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
        out.append((pos, nrm))
    return out


def preview(game, code, out, pose='stand', yaw=25, swim=False):
    import render
    pieces, body = assemble(game, code, swim)
    posed = skinned(pieces, rig(pieces, body), poses()[pose])
    objs = []
    for k, (p, (pos, nrm)) in enumerate(zip(pieces, posed)):
        uid = 'avatar%d' % k
        render._TEX[uid] = p['image']
        objs.append(dict(polys=[dict(pos=pos, tris=p['tris'], uv=p['uv'], textures=[uid])]))
    render.render([objs], out, yaw=yaw, W=400, H=600)


# ---- GLB
def upscaled(arrays):
    """Colour textures at twice the size, made by an upscaler the player has installed: the path of
    realesrgan-ncnn-vulkan.exe in TTT2_LOUNGE_UPSCALER (its general model, four times, then halved). Optional: with
    no upscaler the textures stay as the game has them. Only textures of up to 512 a side, so none passes 1024.
    Results are kept next to the model files (folder 'upscaled'), by the hash of the source, so a rebuild is quick."""
    import hashlib, subprocess, tempfile
    from PIL import Image
    tool = os.environ.get('TTT2_LOUNGE_UPSCALER', '')
    if not tool or not os.path.isfile(tool):
        return {}
    keep = os.path.join(OUT, 'upscaled')
    os.makedirs(keep, exist_ok=True)
    names = {}
    for a in arrays:
        if max(a.shape[:2]) <= 512 and min(a.shape[:2]) >= 32:
            names[hashlib.sha1(a.tobytes() + str(a.shape).encode()).hexdigest()] = a
    todo = {n: a for n, a in names.items() if not os.path.isfile(os.path.join(keep, n + '.png'))}
    if todo:
        with tempfile.TemporaryDirectory() as work:
            src, dst = os.path.join(work, 'in'), os.path.join(work, 'out')
            os.makedirs(src), os.makedirs(dst)
            for n, a in todo.items():
                Image.fromarray(a).save(os.path.join(src, n + '.png'))
            subprocess.run([tool, '-i', src, '-o', dst, '-n', 'realesrgan-x4plus', '-s', '4', '-f', 'png'],
                           cwd=os.path.dirname(tool), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
            for n, a in todo.items():
                made = os.path.join(dst, n + '.png')
                if os.path.isfile(made):
                    big = Image.open(made).convert('RGBA' if a.shape[2] == 4 else 'RGB')
                    big = big.resize((a.shape[1] * 2, a.shape[0] * 2), Image.LANCZOS)
                    if a.shape[2] == 4:                       # a cut-out's edge stays the game's: only the colour is new
                        big.putalpha(Image.fromarray(a[..., 3]).resize(big.size, Image.BICUBIC))
                    big.save(os.path.join(keep, n + '.png'))
    out = {}
    for n, a in names.items():
        f = os.path.join(keep, n + '.png')
        if os.path.isfile(f):
            out[id(a)] = np.asarray(Image.open(f).convert('RGBA' if a.shape[2] == 4 else 'RGB'))
    return out


def write_glb(path, code, pieces, palette):
    """One skinned mesh in the bind pose (a primitive per material) with embedded PNG textures, and the palette as
    the skin's joints: the main joints in MAIN_ORDER, then the others, named by their kind (`finger12`, `lid52`, `skirt54`,
    `hang60`), each with a child node `tip`.
    glTF space: metres, the fighter faces -Z (so the game's loader, which negates z, has it face +Z)."""
    import io
    from PIL import Image
    blob = bytearray()
    views, accessors, images, textures, materials, meshes, nodes = [], [], [], [], [], [], []

    def view(data, target=None):
        while len(blob) % 4:
            blob.append(0)
        views.append(dict(buffer=0, byteOffset=len(blob), byteLength=len(data), **({'target': target} if target else {})))
        blob.extend(data)
        return len(views) - 1

    def accessor(array, kind, component, target=None, bounds=False):
        a = dict(bufferView=view(array.tobytes(), target), componentType=component, count=len(array), type=kind)
        if bounds:
            a['min'], a['max'] = array.min(0).tolist(), array.max(0).tolist()
        accessors.append(a)
        return len(accessors) - 1

    def place(v):
        return (np.asarray(v, dtype=float) * [-0.001, 0.001, -0.001])

    material_of_key, image_of, pixels = {}, {}, [0]

    samplers = []

    def stored(array, clamp=(False, False)):
        stamp = (hash(array.tobytes()), tuple(map(bool, clamp)))
        if stamp not in image_of:                             # the same picture under several materials: stored once
            picture = Image.fromarray(array)
            if max(picture.size) > 1024:                      # video memory: the renderer keeps up to 24 fighters
                picture.thumbnail((1024, 1024), Image.LANCZOS)
            buf = io.BytesIO()
            picture.save(buf, 'PNG')
            images.append(dict(bufferView=view(buf.getvalue()), mimeType='image/png'))
            entry = dict(wrapS=33071 if clamp[0] else 10497, wrapT=33071 if clamp[1] else 10497)
            if entry not in samplers:
                samplers.append(entry)
            textures.append(dict(source=len(images) - 1, sampler=samplers.index(entry)))
            image_of[stamp] = len(textures) - 1
            pixels[0] += picture.size[0] * picture.size[1]
        return image_of[stamp]

    finer = upscaled([p['image'] for p in pieces if p['image'] is not None])
    colour = lambda p: finer.get(id(p['image']), p['image'])

    for p in pieces:
        if p['key'] in material_of_key:
            continue
        m = dict(name='M_%s_%d' % (code, len(materials)), doubleSided=bool(p['mat']['double']),
                 pbrMetallicRoughness=dict(metallicFactor=0.0, roughnessFactor=0.75))
        edge = p['mat'].get('clamp', (False, False))
        if p['mat']['alpha'] == 'mask':
            m['alphaMode'], m['alphaCutoff'] = 'MASK', round(min(p['mat']['cutoff'], 0.6), 3)
        elif p['mat']['alpha'] == 'blend':
            m['alphaMode'] = 'BLEND'
        if p['image'] is not None:
            m['pbrMetallicRoughness']['baseColorTexture'] = dict(index=stored(colour(p), edge))
        if p.get('normal') is not None and p.get('spec') is not None:
            # the lounge's own reading of the second map (see detail_maps), not glTF's occlusion-roughness-metal
            m['normalTexture'] = dict(index=stored(p['normal'], edge))
            shine = surface_kinds(p['image'], p['spec']) if p['image'] is not None else p['spec']
            m['pbrMetallicRoughness']['metallicRoughnessTexture'] = dict(index=stored(shine, edge))
            # how often the fine detail repeats across the texture: from the mm of surface one texture repeat covers
            area = flat = 0.0
            for q in pieces:
                if q['key'] == p['key']:
                    a, b, c = (np.asarray(q['pos'], dtype=float)[q['tris'][:, k]] for k in range(3))
                    ta, tb, tc = (np.asarray(q['uv'], dtype=float)[q['tris'][:, k]] for k in range(3))
                    area += np.linalg.norm(np.cross(b - a, c - a), axis=1).sum()
                    e, f = tb - ta, tc - ta
                    flat += np.abs(e[:, 0] * f[:, 1] - e[:, 1] * f[:, 0]).sum()
            if p['image'] is not None and flat > 1e-9:
                m['extras'] = dict(detail=round(float(np.clip(np.sqrt(area / flat) / DETAIL_TILE, 0.5, 200.0)), 2))
        materials.append(m)
        material_of_key[p['key']] = len(materials) - 1
    prims = []
    for p in pieces:
        joints = p['joint'][np.clip(p['bones'], 0, len(p['joint']) - 1)].astype('<u1')
        weights = np.asarray(p['wts'], dtype='<f4')
        weights = weights / np.maximum(weights.sum(1, keepdims=True), 1e-9)
        if joints.shape[1] < 4:
            pad = 4 - joints.shape[1]
            joints = np.concatenate([joints, np.zeros((len(joints), pad), '<u1')], 1)
            weights = np.concatenate([weights, np.zeros((len(weights), pad), '<f4')], 1)
        joints = np.where(weights[:, :4] > 0, joints[:, :4], 0).astype('<u1')     # glTF: an unused slot names joint 0
        prims.append(dict(attributes=dict(POSITION=accessor(place(p['pos']).astype('<f4'), 'VEC3', 5126, 34962, True),
                                          NORMAL=accessor((p['nrm'] * [-1, 1, -1]).astype('<f4'), 'VEC3', 5126, 34962),
                                          TEXCOORD_0=accessor(p['uv'].astype('<f4'), 'VEC2', 5126, 34962),
                                          JOINTS_0=accessor(np.ascontiguousarray(joints), 'VEC4', 5121, 34962),
                                          WEIGHTS_0=accessor(np.ascontiguousarray(weights[:, :4]), 'VEC4', 5126, 34962)),
                          indices=accessor(p['tris'].astype('<u4').reshape(-1), 'SCALAR', 5125, 34963), material=material_of_key[p['key']]))
    meshes.append(dict(name='fighter', primitives=prims))
    # joints: a node each, at its bind position under its parent
    for k, j in enumerate(palette):
        at = place(j['pivot']) - (place(palette[j['parent']]['pivot']) if j['parent'] >= 0 else 0)
        nodes.append(dict(name=MAIN_ORDER[k] if j['kind'] == 'main' else '%s%d' % (j['kind'], k), translation=at.tolist()))
    for k, j in enumerate(palette):
        if j['parent'] >= 0:
            nodes[j['parent']].setdefault('children', []).append(k)
        if j['tip'] is not None:
            nodes.append(dict(name='tip', translation=(place(j['tip']) - place(j['pivot'])).tolist()))
            nodes[k].setdefault('children', []).append(len(nodes) - 1)
    inverse = np.tile(np.eye(4, dtype='<f4'), (len(palette), 1, 1))
    for k, j in enumerate(palette):
        inverse[k, 3, :3] = -place(j['pivot'])                # column-major: the translation is the last column
    skin = dict(joints=list(range(len(palette))), inverseBindMatrices=accessor(inverse.reshape(-1, 16), 'MAT4', 5126), skeleton=0)
    nodes.append(dict(name='fighter', mesh=0, skin=0))
    roots = [k for k, j in enumerate(palette) if j['parent'] < 0] + [len(nodes) - 1]
    doc = dict(asset=dict(version='2.0', generator='TTT2 lounge avatars'), scene=0, scenes=[dict(nodes=roots)],
               nodes=nodes, meshes=meshes, skins=[skin], materials=materials, textures=textures, samplers=samplers, images=images, accessors=accessors,
               bufferViews=views, buffers=[dict(byteLength=len(blob))], extras=dict(fighter=code, version=VERSION))
    js = json.dumps(doc, separators=(',', ':')).encode()
    js += b' ' * (-len(js) % 4)
    while len(blob) % 4:
        blob.append(0)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + '.tmp', 'wb') as f:
        f.write(struct.pack('<III', 0x46546C67, 2, 12 + 8 + len(js) + 8 + len(blob)))
        f.write(struct.pack('<II', len(js), 0x4E4F534A) + js)
        f.write(struct.pack('<II', len(blob), 0x004E4942) + bytes(blob))
    os.replace(path + '.tmp', path)
    return len(images), pixels[0]


# The lounge's pool mobs (lounge_mobs.h): these fighters in their swimsuits, written as <code>_swim.glb.
SWIM = ('nin', 'ann', 'chr', 'knm')


def build(game, code, folder=OUT, swim=False):
    pieces, body = assemble(game, code, swim)
    palette = rig(pieces, body)
    path = os.path.join(folder, code + ('_swim' if swim else '') + '.glb')
    count, pixels = write_glb(path, code, pieces, palette)
    return path, sum(len(p['tris']) for p in pieces), count, pixels, len(palette)


def report(game, codes):
    for c in codes:
        parts = [n for n, where in game.roster()[c]]
        loaded = [ndxr.parse(ttt2fs.read(i, at, at + size)) for n, (i, at, size) in game.roster()[c]]
        line = '%s  %-34s' % (c, ' '.join(n[4:] for n in parts))
        if not any('_fac_' in n for n in parts):
            where, shared, ties = game.base_of(loaded)
            line += ' face 8:%-10d shared %5d%s' % (where[1], shared, ' TIE x%d' % len(ties) if len(ties) > 1 else '')
        for n, objs in zip(parts, loaded):
            score, i, at, s, extra = game.skeleton_of(objs)
            line += '  %s %d:%d (%d bones, %.0f mm)' % (n[4:7], i, at, len(s['names']), score)
        print(line, flush=True)


# Tall pictures of fighters for the lounge's banners, shown in turn: four textures of four each, side by side.
BANNER_ART = tuple((gidx, quarter) for gidx in (0x100218A4, 0x100218A5, 0x100218A6, 0x10021905) for quarter in range(4))


def banner_art(game):
    """Writes game_art_banner0.png, 1, ... next to the avatars; returns how many. The lounge reads them from 0 up
    to the first that is missing, so they are numbered without a gap."""
    from PIL import Image
    os.makedirs(OUT, exist_ok=True)
    made = 0
    for k, (gidx, quarter) in enumerate(BANNER_ART):
        a = game.texture(gidx, (1, 0))
        if a is None or a.shape[:2] != (512, 1024):
            continue
        Image.fromarray(np.ascontiguousarray(a[:, quarter * 256:quarter * 256 + 256])).save(os.path.join(OUT, 'game_art_banner%d.png' % made))
        made += 1
    return made


def game_art():
    """Writes game_art.png next to the avatars: the title logo of the player's own install, cut out of its black
    screen. The lounge shows it on the sides of the cabinets (lounge_assets.h, UseGameArt); without
    the file it shows its own crest. Never committed or shipped, like the avatars."""
    import mmap
    from PIL import Image, ImageFilter
    path = ttt2fs.archive_path(7)                             # the archive of the menus
    found = None
    with open(path, 'rb') as f:
        m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        at = m.find(b'NTXR')
        while at != -1 and at < (64 << 20) and found is None:   # the title screen's set is the archive's first
            try:
                d = ttt2fs.read(7, at, at + ntxr.size_at(lambda a, b: ttt2fs.read(7, a, b), at))
                a = ntxr.decode(ntxr.parse(d)[0], tiled=False)
                if a.shape[:2] == (720, 1280):
                    found = a
            except Exception:
                pass
            at = m.find(b'NTXR', at + 4)
    if found is None:
        raise ValueError('no title screen in ' + path)
    lit = found[..., :3].max(axis=2) > 40
    ys, xs = np.where(lit)
    if len(xs) < 20000 or not found[ys, xs, 0].astype(int).sum() > found[ys, xs, 2].astype(int).sum():
        raise ValueError('the first full-screen picture of %s is not the title logo' % path)
    pad = 14
    box = (max(xs.min() - pad, 0), max(ys.min() - pad, 0), min(xs.max() + pad, 1279) + 1, min(ys.max() + pad, 719) + 1)
    # its dark rim belongs to it: everything within a few pixels of a lit one stays, the screen's black goes
    mask = Image.fromarray((lit * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(13)).filter(ImageFilter.GaussianBlur(1.2))
    out = Image.fromarray(np.ascontiguousarray(found[..., :3])).convert('RGBA')
    out.putalpha(mask)
    os.makedirs(OUT, exist_ok=True)
    out = out.crop(box)
    out.save(os.path.join(OUT, 'game_art.png'))
    return os.path.join(OUT, 'game_art.png'), out.size


if __name__ == '__main__':
    args = sys.argv[1:]
    if args == ['--art']:
        where, size = game_art()
        print('%s: %d x %d' % (where, size[0], size[1]), flush=True)
        print('banner pictures: %d of %d' % (banner_art(Game()), len(BANNER_ART)), flush=True)
        sys.exit(0)
    game = Game()
    if args and args[0] == '--list':
        report(game, args[1:] or list(game.roster()))
    elif args and args[0] == '--preview':
        pose = 'stand'
        if '--pose' in args:
            k = args.index('--pose'); pose = args[k + 1]; del args[k:k + 2]
        preview(game, args[2], args[1], pose)
    else:
        if args == ['--all']:
            try:
                print('game art: %s, %d banner pictures' % (game_art()[0], banner_art(game)), flush=True)
            except Exception as e:
                print('game art: FAILED %s: %s' % (type(e).__name__, e), flush=True)
        swim = args[:1] == ['--swim']                         # --swim [codes]: the pool mobs' swimsuit models
        todo = [(c, True) for c in (args[1:] or SWIM)] if swim else [(c, False) for c in (list(game.roster()) if args == ['--all'] else args)]
        if args == ['--all']:
            todo += [(c, True) for c in SWIM]
        for code, swim in todo:
            try:
                path, tris, count, pixels, joints = build(game, code, swim=swim)
                print('%s: %d triangles, %d joints, %d textures (%.0f MB of video memory), file %.1f MB' % (code, tris, joints, count, pixels * 4 * 4 / 3 / 1e6, os.path.getsize(path) / 1e6), flush=True)
            except Exception as e:                            # one odd fighter must not stop the rest
                print('%s: FAILED %s: %s' % (code, type(e).__name__, e), flush=True)
