"""What some converted fighters need before assemble.py: eyelids that do not turn black, and the objects of their scenes (Reina's
throne, Azucena's cup and pen, Leroy's dog and training post, Noctis's phone, rod and bench).

An object is a mesh <code>_prop<n> of the fighter's own model, all of it on one bone that nothing else is drawn with. props.txt
in the pack says which moves show it and where it is (port/src/runtime/kernel/added_fighters_props.cpp):
  prop <bone> <move> <x> <z>            it stands there, mm from the fighter's place
  held <bone> <move> <hand's bone>      it lies in a hand; `key <frame> <12 numbers>` lines: its space (mm) to the bind pose
  puppet <bone> <move> <clip>           it has joints of its own, moved by puppets/<clip>
Everything is read from the player's own Tekken 7 and Tekken 8, which do not run for it."""
import contextlib, copy, os, re, struct
import numpy as np
from PIL import Image

T8 = '/Game/Demo/Ingame/Model/Props/'


def strips(indices):
    run = []
    for i in indices:
        if i == 65535:
            run = []
            continue
        run.append(int(i))
        t = run[-3:]
        if len(t) == 3 and len(set(t)) == 3:
            yield t if len(run) % 2 else [t[1], t[0], t[2]]


@contextlib.contextmanager
def small_ornaments():
    """the mesh reducer allows sharper changes than on a body"""
    from ttt2char.convert import decimate
    names = 'NORMAL_COS', 'FLIP_COS', 'CORNER_COS'
    before = [getattr(decimate, n) for n in names]
    decimate.NORMAL_COS, decimate.FLIP_COS, decimate.CORNER_COS = -.6, -.1, .5
    try:
        yield decimate
    finally:
        for n, v in zip(names, before):
            setattr(decimate, n, v)


def small(picture, size):
    if not isinstance(picture, Image.Image):
        picture = Image.fromarray(picture)
    return np.asarray(picture.convert('RGB').resize((size, size), Image.LANCZOS)).astype(float)


def normal_map(rgb):
    n = np.zeros(rgb.shape[:2] + (4,))
    n[..., 3], n[..., 1] = rgb[..., 0], 255 - rgb[..., 1]
    return n


def shine(rough, metal, hollow):
    s = np.zeros(rough.shape + (4,))
    s[..., 0] = (1 - rough) * (.5 + .5 * hollow)
    s[..., 1] = .6 * metal * (1 - rough)
    s[..., 3] = .95 - .3 * rough
    return s.clip(0, 1) * 255


def opaque(rgb):
    return np.dstack([rgb, np.full(rgb.shape[:2], 255.)])


CLOTH = 0x24600099                                  # a material's flags: colour, normal and gloss pictures


class Pack:
    """a pack's model and textures, with objects added"""
    def __init__(self, folder, material=3):
        from ttt2char.ttt2 import bone, motbin, nud, nut
        self.folder = folder
        self.code = next(f[:3] for f in sorted(os.listdir(folder)) if re.fullmatch(r'\w{3}\.moveset', f))
        self.model, self.textures = nud.read(self.read('.nud')), nut.read(self.read('.nut'))
        self.bones, self.moves = bone.read(self.read('.bon')), motbin.read(self.read('.moveset'))
        if os.path.exists(folder + '/parts/model/900.nud'):
            self.like = nud.read(self.read('/parts/model/900.nud'))['meshes'][0]['polys'][material]['materials'][0]
        else:                                       # (a fighter with a body in one piece: his own cloth's)
            self.like = next(p['materials'][0] for m in self.model['meshes'] for p in m['polys'] if p['materials'][0]['flags'] == CLOTH)
        self.next = (min(t['gidx'] for t in self.textures['textures']) & ~0xFFF) + 0xA00
        if any(t['gidx'] >= self.next for t in self.textures['textures']):
            raise ValueError('%s has no room for the textures of objects' % self.code)
        self.white = self.texture(np.full((32, 32, 4), 255.), 0)
        self.props = []

    def read(self, name):
        with open(self.folder + (name if name[0] == '/' else '/' + self.code + name), 'rb') as f:
            return f.read()

    def texture(self, picture, form):
        from ttt2char.ttt2 import nut
        self.textures['textures'].append(nut.make_texture((picture + .5).clip(0, 255).astype(np.uint8), self.next, form, mips=3))
        self.next += 1
        return self.next - 1

    def material(self, colour, normal, gloss):
        return [self.texture(colour, 0), self.texture(normal, 2), self.texture(gloss, 2)]

    def moves_of(self, clip):
        """the moves that play a clip"""
        return [self.moves.move_name(i) for i, r in enumerate(self.moves.tables['moves']) if r['anim'] == clip]

    def add(self, bone, streams, parts, most, skeleton=None, sphere=None, uv_tangents=False):
        """streams: the corners' arrays (TTT2's axes, mm); parts: [(name, triangles, texture ids)]; most: corners to keep.
        skeleton: the object's own joints (names, parents, bind matrices) for a puppet. sphere: None: its own."""
        from ttt2char.convert import strips as strip
        from ttt2char.ttt2 import nud
        n = sum(m['name'].startswith(self.code + '_prop') for m in self.model['meshes'])
        count, ids = len(streams['pos']), {name: i for name, _, i in parts}
        if not skeleton:
            streams = dict(streams, joints=np.zeros((count, 8), np.int64), weights=np.eye(8)[np.zeros(count, int)])
        joints = skeleton or (['root'], [-1], np.eye(4)[None])
        whole = dict(prims=[dict(streams, tris=t.astype(np.int64), name=name, part='prop', material=name) for name, t, _ in parts],
                     parts={'prop': {'first': 0}}, bones=dict(zip(('names', 'parents', 'world'), joints)))
        with small_ornaments() as decimate:
            less = decimate.decimate(whole, most) if most and (skeleton or decimate.count(whole) > most) else whole
        polys = []
        for p in less['prims']:
            used, new = np.unique(p['tris'], return_inverse=True)
            t = new.reshape(-1, 3)
            pos, nrm, uv = p['pos'][used], p['nrm'][used], p['uv'][used]
            face = np.cross(pos[t[:, 1]] - pos[t[:, 0]], pos[t[:, 2]] - pos[t[:, 0]])
            if ((face * nrm[t].sum(1)).sum(1) < 0).mean() > .5:
                t = t[:, [0, 2, 1]]
            nrm = nrm / np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
            a, b, c = t.T
            e1, e2, u1, u2 = pos[b] - pos[a], pos[c] - pos[a], uv[b] - uv[a], uv[c] - uv[a]
            det = u1[:, 0] * u2[:, 1] - u2[:, 0] * u1[:, 1]
            ok = abs(det) > 1e-12
            size = np.where(ok, det, 1)[:, None]
            along, across = np.zeros_like(pos), np.zeros_like(pos)
            du, dv = (e1 * u2[:, 1:] - e2 * u1[:, 1:]) / size, (e2 * u1[:, :1] - e1 * u2[:, :1]) / size
            for i in (a, b, c):
                np.add.at(along, i[ok], du[ok])
                np.add.at(across, i[ok], dv[ok])
            if uv_tangents:                       # (the uv in use is not the one the tangents were made for)
                tan = along - nrm * (along * nrm).sum(1, keepdims=True)
                none = np.linalg.norm(tan, axis=1) < 1e-6
                tan[none] = np.cross(nrm[none], [.3, .9, .1])
            else:
                tan = p['tan'][used][:, :3]
                tan = tan - nrm * (tan * nrm).sum(1, keepdims=True)
            tan /= np.maximum(np.linalg.norm(tan, axis=1, keepdims=True), 1e-9)
            bit = np.cross(nrm, tan)
            bit *= np.where((bit * -across).sum(1) >= 0, 1.0, -1.0)[:, None]
            v = np.zeros(len(pos), nud.vertex_dtype(0x13, 0x10))
            v['pos'] = pos
            if 'pw' in v.dtype.names:
                v['pw'] = 100.0
            for name, x in (('nrm', nrm), ('tan', tan), ('bitan', bit)):
                v[name][:, :3], v[name][:, 3] = x, 1
            v['bones'], v['w'][:, 0], v['uv'][:, 0] = bone, 1, uv
            if skeleton:                          # its joints: the heaviest three, weights in 255ths
                w, j = np.asarray(p['weights'])[used], np.asarray(p['joints'])[used]
                order = np.argsort(-w, 1)[:, :3]
                w, j = np.take_along_axis(w, order, 1), np.take_along_axis(j, order, 1)
                w = w / w.sum(1, keepdims=True)
                j = np.where(w > 0, j, 0)
                w1, w2 = (np.rint(w[:, i] * 255).astype(int) for i in (1, 2))
                v['w'][:, 2] = (j[:, 0] + 64 * j[:, 1] + 4096 * w1) / 2 ** 20
                v['w'][:, 3] = (j[:, 2] + 64 * w2) / 2 ** 14
            s = strip.stripify(t)
            if not strip.check(t, s) or len(s) >= 0x10000:
                raise ValueError('an object of %s has too many triangles' % self.code)
            m = copy.deepcopy(self.like)
            for slot, i in zip(m['textures'], ids[p['name']] + [self.white]):
                slot['id'] = i
            polys.append(dict(vtype=0x13, uvtype=0x10, pflag=4, tail=bytes(12), indices=np.array(s, np.uint16), verts=v, materials=[m]))
        sphere = sphere or nud.bounding_sphere(np.concatenate([p['verts']['pos'] for p in polys]))
        self.model['meshes'].append(dict(name='%s_prop%d' % (self.code, n), sphere=sphere, center=sphere[:3], sort_bias=0.0, zero=0,
                                         boneflag=44, singlebind=3, polys=polys))
        self.model['bone_last'] = max(self.model['bone_last'], bone)

    def held(self, bone, move, hand, keys):
        self.props.append('held %d %s %d\n' % (bone, move, hand) + ''.join(
            'key %d %s\n' % (f, ' '.join('%.5g' % x for x in m[:3].T.ravel())) for f, m in keys))

    def write(self):
        from ttt2char.ttt2 import nud, nut
        for name, d in (('.nud', nud.write(self.model)), ('.nut', nut.write(self.textures))):
            with open('%s/%s%s' % (self.folder, self.code, name), 'wb') as f:
                f.write(d)
        with open(self.folder + '/props.txt', 'w', newline='\n') as f:
            f.write(''.join(self.props))


# ---- Tekken 8
def streams8(g):
    from ttt2char.convert.model import _ue_to_ttt2_dirs as turn, _ue_to_ttt2_points as points
    return dict(pos=points(g['positions']).astype(np.float64) * 1000, nrm=turn(g['normals']).astype(np.float64),
                tan=np.concatenate([turn(g['tangents'][:, :3]), g['tangents'][:, 3:]], 1).astype(np.float64),
                uv=g['uvs'][:, 0].astype(np.float64))


def picture8(store, path, size):
    from ttt2char.tekken8 import texture
    return small(texture.Texture2D(store, path).decode(1024), size)


def material8(pack, store, path, size):
    """path: with %s for the picture's kind"""
    rma = picture8(store, path % 'RMA', size // 2) / 255
    return pack.material(opaque(picture8(store, path % 'C', size)), normal_map(picture8(store, path % 'N', size // 2)),
                         shine(rma[..., 0], rma[..., 1], rma[..., 2]))


def reina(folder, tekken8, tekken7, movesets):
    from ttt2char.tekken8 import mesh
    store = tekken8()
    eyelids(folder, (190, 134, 130))
    pack = Pack(folder, 4)
    bone = next(i for i, n in enumerate(pack.bones['names']) if n.startswith('cha:OPT803'))
    m = mesh.SkeletalMesh(store, T8 + 'rchair/meshes/SK_CH_rchair')
    g, parts = m.geometry(0), []
    # (its own material's name would do as hair: MI_CH_rcHAIR)
    for i, (t, section) in enumerate(zip(g['triangles'], m.lods[0].sections)):
        number = m.material_name(section.material_index)[-1]
        parts.append(['throne%d' % i, t, (number, i)])
    for p in parts:
        p[2] = material8(pack, store, T8 + 'rchair/textures/T_CH_rchair_0' + p[2][0] + '_%s', 512)
    pack.add(bone, streams8(g), parts, 40000)
    # where it stands: the intro's clip has it at the origin, the win pose's 3.16 m behind; the last three hold the win pose's last
    # frame with her at the origin, so it is as far from her as at that clip's end
    at = {0x4354: (0, 0), 0x4357: (-48.2, -3157.5), 0x435F: (19.5, 48), 0x4360: (19.5, 48), 0x4361: (19.5, 48)}
    for i, r in enumerate(pack.moves.tables['moves']):
        if r['anim'] in at:
            pack.props.append('prop %d %s %.1f %.1f\n' % ((bone, pack.moves.move_name(i)) + at[r['anim']]))
    pack.write()


def azucena(folder, tekken8, tekken7, movesets):
    """A Tekken 8 scene hangs such an object on the fighter's joint L_Have / R_Have, which moves in the hand's frame."""
    from ttt2char.tekken8 import anim, anmbin, mesh, panm
    from ttt2char.ttt2 import animation
    store = tekken8()
    eyelids(folder, (126, 96, 74))
    pack = Pack(folder)
    cup, pen = 192, 194                 # (190, 191: a weapon of Noctis and a part of the tiger of Kazumi hang on those)
    for name, bone, most, size in (('amug', cup, 1400, 256), ('apen', pen, 350, 128)):
        g = mesh.SkeletalMesh(store, T8 + '%s/meshes/SK_CH_%s' % (name, name)).geometry(0)
        look = material8(pack, store, T8 + '%s/textures/T_CH_%s' % (name, name) + '_%s', size)
        # (the sphere: all of her, as the object is where her hand is, not at its own origin)
        pack.add(bone, streams8(g), [('%s%d' % (name, i), t, look) for i, t in enumerate(g['triangles'])], most,
                 sphere=(0., 1000., 0., 1500.))
    bank = anmbin.Bank(os.path.join(movesets, 'cat.anmbin'))
    clips, frames = bank.keys(0), anim.HandFrames(anim.load_skeleton(store, 'cat'), pack.bones)
    turns, places = frames.dst.bind_world()
    for clip, index, joint, bone, size, at in ((0x434C, 1303, 'L_Have', cup, 1.1, (0, 30, 60, 90, 120, 150)),
                                               (0x4350, 1307, 'R_Have', cup, 1.1, (0,)),
                                               (0x4351, 1308, 'R_Have', pen, 1.0, (200, 203, 206, 209, 212, 215, 219))):
        j = panm.Animation(bank.blob(0, clips[index])).joints()[joint]
        place, turn = np.asarray(j.translation) * 10, animation.quaternion_to_matrix(anim._quaternions(j.rotation))
        hand, own, keys = frames.dst.index[anim.WRISTS[joint[0]]], frames.wrist[joint[0]], []
        for f in at:
            lies, bind = np.eye(4), np.eye(4)
            lies[:3, :3], lies[:3, 3] = own.T @ turn[f] * size, own.T @ place[f]        # object -> TTT2's hand bone
            bind[:3, :3], bind[:3, 3] = turns[hand], places[hand]
            keys.append((f, bind @ lies))
        for move in sorted(set(pack.moves_of(clip))):
            pack.held(bone, move, hand, keys)
    pack.write()


def poses(local, parents):
    """local poses (frames, joints, 10: quaternion, place, scale) through the hierarchy"""
    from ttt2char.ttt2 import animation
    frames, n = local.shape[:2]
    m = np.zeros((frames, n, 4, 4))
    m[..., 3, 3] = 1
    m[..., :3, :3] = animation.quaternion_to_matrix(local[..., :4].reshape(-1, 4)).reshape(frames, n, 3, 3) * local[..., None, 7:10]
    m[..., :3, 3] = local[..., 4:7]
    for i in range(n):
        if parents[i] >= 0:
            m[:, i] = m[:, parents[i]] @ m[:, i]
    return m


AXES = np.eye(4)[[0, 2, 1, 3]]                      # Unreal's x y z -> TTT2's x z y


def leroy(folder, tekken8, tekken7, movesets):
    from ttt2char.convert import idmaps
    from ttt2char.tekken8 import anim, anmbin, bake, costume, material, mesh, motbin as motbin8, panm, ue5anim
    store = tekken8()
    pack = Pack(folder)
    known, pictures = material.Materials(store), material.Textures(store)
    clips, out = os.path.join(folder, 'puppets'), {}
    os.makedirs(clips, exist_ok=True)

    def path_of(e, *names):
        for n in names:
            p = e['textures'].get(n)
            if p and str(p) != 'None' and pictures.exists(p):
                return p

    def look(e, size):
        rgb, _ = bake.bake_albedo(e, pictures)
        if rgb is not None:
            colour = small((bake.linear_to_srgb(np.clip(rgb, 0, 1)) * 255 + .5).astype(np.uint8), size)
        else:
            colour = picture8(store, path_of(e, 'Base Color', 'BaseColorMap'), size)
        half = size // 2
        n, r = path_of(e, 'BaseNormal_A', 'Base Normal', 'NormalMap'), path_of(e, 'RMA_A', 'RMA')
        normal = picture8(store, n, half) if n else np.full((half, half, 3), 128.)
        if r:
            r = picture8(store, r, half) / 255
            gloss = shine(r[..., 0], r[..., 1], r[..., 2])
        else:                                       # fur, eyes
            gloss = shine(np.full((half, half), .8 if 'eye' not in e['base'].lower() else .25), np.zeros((half, half)), np.ones((half, half)))
        return pack.material(opaque(colour), normal_map(normal), gloss)

    def puppet(path, bone, most, scenes):
        """scenes: {clip's file: (Tekken 8's clip, frames - 1)}. A clip holds, for each frame at 60 a second, each joint's matrix
        from the bind pose to the scene (rows x y z place, mm); the scene's origin is the fighter's place."""
        m = mesh.SkeletalMesh(store, path)
        g, k = m.geometry(0), m.skeleton
        corners, width = g['joints'].shape
        weights, joints = np.zeros((corners, 8)), np.zeros((corners, 8), np.int64)
        weights[:, :width], joints[:, :width] = g['weights'], g['joints']
        weights /= weights.sum(1, keepdims=True)
        paths = {material.short(x): x for x in costume.mesh_materials(store, path)}
        bind = poses(np.asarray(k['pose'], float)[None], k['parents'])[0]
        world, looks, parts = AXES @ bind @ AXES, {}, []
        world[:, :3, 3] *= 10
        for section, t in zip(m.lods[0].sections, g['triangles']):
            name = m.material_name(section.material_index)
            if 'tealine' in name.lower():           # a wet film over the eyes and mouth: TTT2 has nothing like it
                continue
            if name not in looks:
                looks[name] = look(known.effective(paths[name]), 512)
            parts.append((name, t, looks[name]))
        pack.add(bone, dict(streams8(g), joints=joints, weights=weights), parts, most, (k['names'], k['parents'], world),
                 (0., 1000., 0., 12000.))
        back, skeleton = np.linalg.inv(bind), dict(names=k['names'], parents=k['parents'], pose=k['pose'])
        for f, (clip, last) in scenes.items():
            local = ue5anim.local_poses(ue5anim.read_clip(store, clip), skeleton)
            local = local[::max(1, round((len(local) - 1) / last))]
            a = AXES @ (poses(local, k['parents']) @ back) @ AXES
            a[..., :3, 3] *= 10
            with open(os.path.join(clips, f), 'wb') as to:
                to.write(b'PUP1' + struct.pack('<2I', len(k['names']), len(local)) + np.swapaxes(a, -1, -2)[..., :3].astype('<f4').tobytes())

    dog, post, scene = 196, 198, '/Game/cinematics/demo/polaris/jly/'
    dogs = {'sta01.pup': (scene + 'sta/01/jly_sta_01_dog', 394), 'win00.pup': (scene + 'win/00/jly_win_00_dog', 439),
            'win01.pup': (scene + 'win/01/jly_win_01_dog', 439), 'win02.pup': (scene + 'win/02/jly_win_02_jly_dog', 722)}
    posts = {'sta00.pup': (scene + 'sta/00/jly_sta_00_mokujintou', 379)}
    puppet('/Game/Character/Item/model/unique/jly/extra/jly_exp_dog/meshes/SK_CH_jly_exp_dog_1p', dog, 6000, dogs)
    puppet('/Game/Demo/Ingame/Model/Props/mokujintou/meshes/SK_CH_mokujintou', post, 0, posts)
    # The moves that show them: every one that plays the scene's clip; the parts a pose goes on to, which hold its last frame
    # (convert/moveset.py pose_sequence), show the clip's last frame. Such a part has no ground displacement of its own, and the
    # game puts him back on his place: the object goes with him.
    bank = anmbin.Bank(os.path.join(movesets, 'jly.anmbin'))
    body = anim.Converter(anim.load_skeleton(store, 'jly'), pack.bones)
    theirs = motbin8.read(*(open(os.path.join(movesets, 'jly.motbin' + e), 'rb').read() for e in ('', '.fields.bin')), 'jly')
    keys = bank.key_lists
    keys = list(keys.values() if isinstance(keys, dict) else keys)[0]

    def last_hips(move):
        return body.fk(panm.Animation(bank.blob(0, int(keys[theirs.tables['moves'][move]['anim']]))))[2][-1, body.sub.index['Hip']]
    rows = pack.moves.tables['moves']
    names = [pack.moves.move_name(i) or '' for i in range(len(rows))]

    def after(i):
        family, seen = names[i].split('_')[0].lower() + '_', [i]
        for m in seen:
            for x in idmaps.cancels(pack.moves, rows[m]['cancel']) if rows[m]['cancel'] is not None else ():
                t = x['move_id']
                if t < len(rows) and t not in seen and re.match(re.escape(family) + '[sw]', names[t], re.I):
                    seen.append(t)
        return seen[1:]
    for bone, f, own, their in ((dog, 'sta01.pup', 'jly_s01', 2299), (dog, 'win00.pup', 'jly_w00', 2302), (dog, 'win01.pup', 'jly_w01', 2303),
                                (dog, 'win02.pup', 'jly_w02', 2305), (post, 'sta00.pup', 'jly_s00', 2298)):
        plays = {rows[i]['anim'] for i in range(len(rows)) if names[i] == own}
        if not plays:
            raise ValueError('the moveset has no %s' % own)
        first, hold = [i for i in range(len(rows)) if rows[i]['anim'] in plays], f.replace('.pup', '_end.pup')
        with open(os.path.join(clips, f), 'rb') as x:
            d = x.read()
        joints, frames = struct.unpack_from('<2I', d, 4)
        end, hips = np.frombuffer(d[-48 * joints:], '<f4').reshape(joints, 4, 3).copy(), last_hips(their)
        end[:, 3, 0] -= hips[0]
        end[:, 3, 2] -= hips[2] - 11
        held = d[:8] + struct.pack('<I', 1) + end.tobytes()
        if own == 'jly_w02':
            # The scene ends in the middle of the dog's jump, and TTT2 holds the last pose for LATE frames more: the dog comes that
            # much later, its last frames in the held part, where Leroy sits still with his hands out.
            LATE = 118
            a = np.frombuffer(d, '<f4', offset=12).reshape(frames, joints, 4, 3)
            late = a[frames - LATE:].copy()
            late[:, :, 3, 0] -= hips[0]
            late[:, :, 3, 2] -= hips[2] - 11
            held = d[:8] + struct.pack('<I', LATE) + late.tobytes()
            with open(os.path.join(clips, f), 'wb') as x:
                x.write(d[:12] + a[np.maximum(0, np.arange(frames) - LATE)].tobytes())
        with open(os.path.join(clips, hold), 'wb') as x:
            x.write(held)
        for i in first:
            out[bone, names[i]] = f
        for i in first:
            for m in after(i):
                if rows[m]['anim'] not in plays and not pack.moves.anim_name(m).startswith('co_') and (bone, names[m]) not in out:
                    out[bone, names[m]] = hold
    pack.props = ['puppet %d %s %s\n' % (bone, move, f) for (bone, move), f in out.items()]
    pack.write()


# ---- Tekken 7
def noctis(folder, tekken8, tekken7, movesets):
    """Tekken 7's scenes give an object's path in the fighter's own space (cm, z up); phone and rod keep their place in the right
    hand to a few mm."""
    from ttt2char.convert import retarget
    from ttt2char.convert.model import _ue_to_ttt2_dirs as turn, _ue_to_ttt2_points as points
    from ttt2char.tekken7 import anim, mesh, staticmesh, texture, uasset
    from ttt2char.ttt2 import animation, motion
    paks, pack = tekken7(), Pack(folder)
    home = next(k for k in paks.index if '/itemmesh/mrz/' in k).split('itemmesh/')[0] + 'itemmesh/mrz/'
    package = lambda n: uasset.Package(paks.read(home + n + '.uasset'), home + n + '.uasset')
    picture = lambda n: np.asarray(texture.Texture2D(package(n)).decode())[..., :4].astype(float)
    bytes_of = lambda a: a[..., :3].clip(0, 255).astype(np.uint8)
    phone, rod, bench = 176, 182, 186
    flat = np.zeros((8, 8, 3)) + [0, 110, 255]

    def look(colour, normal, special, size):
        """Tekken 7's specular picture: metal, roughness, cavity"""
        n = max(64, size // 2)
        if normal is None:
            bumps = np.zeros((n, n, 4))
            bumps[..., 3] = bumps[..., 1] = 128
        else:
            bumps = normal_map(small(bytes_of(normal), n))
        s = small(bytes_of(special), n) / 255
        return pack.material(opaque(small(bytes_of(colour), size)), bumps, shine(s[..., 1], s[..., 0], s[..., 2]))

    def add(bone, name, positions, normals, tangents, parts, most):
        """parts: (uv, triangles, textures), all with one set of corners as the mesh reducer wants"""
        pack.add(bone, dict(pos=points(positions).astype(np.float64) * 1000, nrm=turn(normals[:, :3]).astype(np.float64),
                            tan=np.concatenate([turn(tangents[:, :3]), tangents[:, 3:]], 1).astype(np.float64),
                            uv=parts[0][0].astype(np.float64)),
                 [('%s%d' % (name, i), t, ids) for i, (_, t, ids) in enumerate(parts)], most, sphere=(0., 1000., 0., 2500.),
                 uv_tangents=True)

    # phone: its body, and the screen with one of six pictures (its material: 3 x 2, number 0; the uv is on it already)
    f, m = 't7_sk_mrz_demo_phone/t7_t_mrz_demo_phone0', mesh.SkeletalMesh(package('t7_sk_mrz_demo_phone/sk_ch_mrz_demo_phone'))
    joints, g = {phone: m.skeleton}, m.geometry(0)
    uv = g['uvs'][:, 0]
    add(phone, 'phone', g['positions'], g['normals'], g['tangents'],
        [(uv, g['triangles'][0], look(picture(f + '1_d'), picture(f + '1_n'), picture(f + '1_s'), 256)),
         (uv, g['triangles'][1], look(picture(f + '2_d'), None, flat, 512))], 1300)
    f, m = 't7_sk_mrz_demo_lod/t7_t_', mesh.SkeletalMesh(package('t7_sk_mrz_demo_lod/sk_ch_mrz_demo_lod'))
    joints[rod], g = m.skeleton, m.geometry(0)
    uv = g['uvs'][:, 0]
    add(rod, 'rod', g['positions'], g['normals'], g['tangents'],
        [(uv, g['triangles'][0], look(picture(f + 'demo_lod_line_d'), None, flat, 64)),
         (uv, g['triangles'][1], look(*(picture(f + 'mrz_demo_lod_' + x) for x in 'dns'), 256)),
         (uv, g['triangles'][2], look(*(picture(f + 'demo_lod_02_' + x) for x in 'dns'), 256))], 4500)

    # bench with Kenny Crow: his colours are a palette (uv 0) under decals (uv 1, by alpha)
    f, b = 't7_sm_mrz_demo_bench/t7_t_demo_kenny_', staticmesh.StaticMesh(package('mrz/t7_sm_mrz_demo_bench/sm_ch_mrz_demo_bench'[4:]))
    triangles = [b.indices[s['first']:s['first'] + 3 * s['triangles']].reshape(-1, 3) for s in b.sections]
    size, statue = 1024, triangles[1]

    def at(image, u):
        h, w = image.shape[:2]
        return image[np.floor(np.mod(u[..., 1], 1) * h).astype(int) % h, np.floor(np.mod(u[..., 0], 1) * w).astype(int) % w]
    palette, decals, palette_s, decals_s = (picture(f + x) for x in ('color_d', 'd', 'color_s', 's'))
    colour, special = small(bytes_of(decals), size), small(bytes_of(decals_s), size)
    got = np.zeros((size, size), bool)
    grid = np.array([(i / 6, j / 6, 1 - (i + j) / 6) for i in range(7) for j in range(7 - i)])
    dressed = at(decals, np.einsum('kj,tjc->tkc', grid, b.uvs[statue, 1]))[..., 3].max(1) / 255 > .12
    # a decal's triangles: palette under decal, painted at the decal's own uv; the others: the palette alone
    for t in statue[dressed]:
        low = b.uvs[t, 1].min(0)
        p = (b.uvs[t, 1] - low + np.mod(low, 1)) * size - .5
        lo, hi = np.floor(p.min(0)).astype(int) - 1, np.ceil(p.max(0)).astype(int) + 2
        x, y = np.meshgrid(np.arange(lo[0], hi[0]), np.arange(lo[1], hi[1]))
        e1, e2 = p[1] - p[0], p[2] - p[0]
        det = e1[0] * e2[1] - e1[1] * e2[0]
        if abs(det) < 1e-9:
            continue
        dx, dy = x - p[0, 0], y - p[0, 1]
        u, v = (dx * e2[1] - dy * e2[0]) / det, (dy * e1[0] - dx * e1[1]) / det
        edge = 2 / max(np.linalg.norm(e1), np.linalg.norm(e2), 4)
        near = (u >= -edge) & (v >= -edge) & (u + v <= 1 + edge)
        inside = ((u >= 0) & (v >= 0) & (u + v <= 1))[near]
        x, y = x[near] % size, y[near] % size
        new = inside | ~got[y, x]
        x, y, inside = x[new], y[new], inside[new]
        if not len(x):
            continue
        under, spot = b.uvs[t, 0].mean(0), np.stack([(x + .5) / size, (y + .5) / size], 1)
        d = at(decals, spot)
        w = d[:, 3:] / 255
        colour[y, x] = at(palette, under)[:3] * (1 - w) + d[:, :3] * w
        special[y, x] = at(palette_s, under)[:3] * (1 - w) + at(decals_s, spot)[:, :3] * w
        got[y[inside], x[inside]] = True
    # (a corner both kinds of triangles use is there twice, as it has two uvs)
    both, count = np.intersect1d(np.unique(statue[dressed]), np.unique(statue[~dressed])), len(b.positions)
    twin = {int(v): count + i for i, v in enumerate(both)}
    more = lambda x: np.concatenate([x, x[both]])
    uv, used = more(b.uvs[:, 0].copy()), np.unique(statue[dressed])
    uv[used] = b.uvs[used, 1]
    plain = np.vectorize(lambda v: twin.get(int(v), int(v)))(statue[~dressed])
    add(bench, 'bench', more(b.positions), more(b.normals), more(b.tangents),
        [(uv, triangles[0], look(*(picture(f + 'chair_' + x) for x in 'dns'), 512)), (uv, statue[dressed], look(colour, None, special, 512)),
         (uv, plain, look(palette, None, palette_s, 128))], 6500)

    # how they lie in the hand
    body = retarget.ttt2_skeleton(pack.bones)
    turns, places = body.bind_world()
    hand, swap, bind = body.index['TE_R_jnt'], np.array([[1, 0, 0], [0, 0, 1], [0, 1, 0.]]), np.eye(4)
    bind[:3, :3], bind[:3, 3] = turns[hand], places[hand]
    clips = pack.read('.motion')
    start = clips.find(b'MOTA')
    _, offsets = motion.mota_offsets(clips, start)
    rows = pack.moves.tables['moves']
    clip_of = lambda name: next(r['anim'] for i, r in enumerate(rows) if pack.moves.move_name(i) == name)

    def path(name, parents):
        """the object's third joint through a clip, Unreal's axes, cm"""
        a, world = anim.decode(package(name)), {}
        for i in range(3):
            p, q = a['tracks'].get(i, (np.zeros((a['frames'], 3)), np.tile([0, 0, 0, 1.], (a['frames'], 1))))
            m = np.tile(np.eye(4), (a['frames'], 1, 1))
            m[:, :3, :3], m[:, :3, 3] = np.array([mesh.quat_to_mat(x) for x in q]), p
            world[i] = m if parents[i] < 0 else world[parents[i]] @ m
        return world[2]
    for move, clip, bone, step in (('mz_s02', 's02_phone', phone, 40), ('mz_w02', 'w02_phone', phone, 40), ('mz_w03', 'w02_phone', phone, 40),
                                   ('mz_w04', 'w04_phone', phone, 60), ('mz_w00', 'w00_lod', rod, 10)):
        number, k = clip_of(move), joints[bone]
        his = animation.decode(clips[start + offsets[number - 0x4000]:])
        values = np.asarray(his['values'])
        turned, placed = retarget.pose(body, values[:, :23], his.get('type', his.get('kind')))
        way = path('t7_mo_mrz_' + clip, k['parents'])
        # (the clip poses the joint; the mesh is as its joints are bound)
        back, keys = np.linalg.inv(np.asarray(mesh.global_matrices(k['pose'], k['parents'])[2], float)), []
        for f in range(0, min(len(values), len(way)), step):
            m, lies = way[f] @ back, np.eye(4)
            lies[:3, :3] = turned[f, hand].T @ swap @ m[:3, :3] @ swap
            lies[:3, 3] = turned[f, hand].T @ (swap @ m[:3, 3] * 10 - placed[f, hand])
            keys.append((f, bind @ lies))
        for name in sorted(set(pack.moves_of(number))):
            pack.held(bone, name, hand, keys)
    pack.props += ['prop %d %s 0 0\n' % (bench, name) for name in sorted(set(pack.moves_of(clip_of('mz_w01'))))]
    pack.write()


def scene_objects(folder, tekken7, objects, late=0):
    """Objects of Tekken 7's intros and win poses that move by themselves (its BP_Drama_<fighter> shows them; a scene's origin is the
    fighter's place). objects: [(bone, model's path, corners to keep (0: all), {the fighter's move: the object's clip})], paths below
    Content/Character/ without .uasset. The parts a pose goes on to, which hold its last frame, show the clip's last frame."""
    from ttt2char.convert import idmaps, retarget
    from ttt2char.convert.model import linear_to_srgb
    from ttt2char.source import Tekken7Source
    from ttt2char.tekken7 import anim, material, mesh, texture, uasset
    from ttt2char.ttt2 import animation, motion
    paks, pack = tekken7(), Pack(folder)
    source, home = Tekken7Source(paks), next(k for k in paks.index if '/dramadata/' in k.lower()).lower().split('dramadata/')[0]
    known, pictures = source.materials(), source.textures()
    index = {k.lower(): k for k in paks.index}
    package = lambda n: uasset.Package(paks.read(index[os.path.normpath(home + n).replace(os.sep, '/').lower() + '.uasset']), n)
    clips, out = os.path.join(folder, 'puppets'), {}
    os.makedirs(clips, exist_ok=True)

    def picture(e, *names):
        """a material's own picture, not one of the shaders' empty ones"""
        for n in names:
            p = e['textures'].get(n)
            if p and '/shader/' not in str(p) and pictures.exists(p):
                return np.clip(linear_to_srgb(pictures.linear(p)[0]) * 255 + .5, 0, 255).astype(np.uint8)

    def look(e, size):
        rgb, half = None, size // 2
        if 'glass' in e['base'].lower() or 'window' in e['name'].lower():            # (TTT2's objects are solid: a dark pane)
            return pack.material(opaque(np.full((8, 8, 3), (26., 30., 34.))), np.full((8, 8, 4), 128.),
                                 shine(np.full((8, 8), .15), np.zeros((8, 8)), np.ones((8, 8))))
        rgb, _ = source.bake_albedo(e, pictures)
        colour = picture(e, 'BaseColorMap') if rgb is None else (linear_to_srgb(np.clip(rgb, 0, 1)) * 255 + .5).astype(np.uint8)
        colour = small(np.zeros((8, 8, 3), np.uint8) + 90 if colour is None else colour, size)
        n, s = e['textures'].get('Normal'), picture(e, 'specluar', 'SRMH')
        if n and pictures.exists(n):
            bumps = normal_map(small(np.asarray(texture.Texture2D(uasset.load(paks, material.short_ref(str(n)).split('.')[0])).decode())[..., :3].astype(np.uint8), half))
        else:
            bumps = normal_map(np.zeros((half, half, 3)) + (128, 128, 255))
        if s is not None and 'SRMH' in e['textures']:       # (a car's paint: specular, roughness, metal)
            s = small(s, half) / 255
            return pack.material(opaque(colour), bumps, shine(s[..., 1], s[..., 2], np.ones((half, half))))
        return pack.material(opaque(colour), bumps, shine(np.full((half, half), .75), np.zeros((half, half)), np.ones((half, half))))

    # his own clips' last hips: where the scene leaves him
    body = retarget.ttt2_skeleton(pack.bones)
    motions = pack.read('.motion')
    begin = motions.find(b'MOTA')
    _, offsets = motion.mota_offsets(motions, begin)
    rows = pack.moves.tables['moves']
    names = [pack.moves.move_name(i) or '' for i in range(len(rows))]

    def last_hips(clip):
        his = animation.decode(motions[begin + offsets[clip - 0x4000]:])
        _, placed = retarget.pose(body, np.asarray(his['values'])[-1:, :23], his.get('type', his.get('kind')))
        return placed[0, body.index[next(n for n in body.index if n.upper().startswith('KOSHI'))]]

    def after(i):
        family, seen = names[i].split('_')[0].lower() + '_', [i]
        for m in seen:
            for x in idmaps.cancels(pack.moves, rows[m]['cancel']) if rows[m]['cancel'] is not None else ():
                t = x['move_id']
                if t < len(rows) and t not in seen and re.match(re.escape(family) + '[sw]', names[t], re.I):
                    seen.append(t)
        return seen[1:]

    for bone, path, most, scenes in objects:
        m = mesh.SkeletalMesh(package(path))
        g, k = m.geometry(0), m.skeleton
        corners, width = g['joints'].shape
        weights, joints = np.zeros((corners, 8)), np.zeros((corners, 8), np.int64)
        weights[:, :width], joints[:, :width] = g['weights'], g['joints']
        weights /= np.maximum(weights.sum(1, keepdims=True), 1e-9)
        rest, parents = np.asarray(k['pose'], float), k['parents']
        bind = poses(rest[None], parents)[0]
        world, looks, parts = AXES @ bind @ AXES, {}, []
        world[:, :3, 3] *= 10
        for section, t in zip(m.lods[0].sections, g['triangles']):
            e = known.effective(material.short_ref(m.materials[section.material_index]['material']))
            if 'eye_add' in e['base'].lower() or 'yodare' in e['name'].lower():    # (light on the eyes and drool: TTT2 has nothing like it)
                continue
            if e['name'] not in looks:
                looks[e['name']] = look(e, 512)
            parts.append((e['name'], t, looks[e['name']]))
        # how each joint goes from the bind pose, frame by frame; joints that go alike become one (the engine has room for 64)
        back, ways = np.linalg.inv(bind), {}
        for own, clip in scenes.items():
            a = anim.decode(package(clip))
            local = np.tile(rest, (a['frames'], 1, 1))
            for b, (p, q) in a['tracks'].items():
                local[:, b, :4], local[:, b, 4:7] = q, p
                local[:, b, 7:10] = a['scales'].get(b, local[0, b, 7:10])
            ways[own] = AXES @ (poses(local, parents) @ back) @ AXES
            ways[own][..., :3, 3] *= 10
            ways[own] = ways[own][np.maximum(np.arange(len(ways[own])) - late, 0)]
        names_of = k['names']
        if len(parents) > 64:
            # (their turns as far as they move a point half a metre away, mm)
            together = np.concatenate([(w[:, :, :3] * [500, 500, 500, 1]).transpose(1, 0, 2, 3).reshape(len(parents), -1) for w in ways.values()], 1)
            for near in (.5, 1, 2, 4, 8, 16, 32):
                kept, new = [], np.zeros(len(parents), int)
                for j in np.unique(joints[weights > 0]):
                    same = next((i for i, x in enumerate(kept) if abs(together[x] - together[j]).max() < near), len(kept))
                    if same == len(kept):
                        kept.append(int(j))
                    new[j] = same
                if len(kept) <= 64:
                    break
            else:
                raise ValueError('%s has %d joints that move' % (path, len(kept)))
            joints, ways = new[joints], {own: w[:, kept] for own, w in ways.items()}
            names_of, parents, world = [names_of[j] for j in kept], [-1] * len(kept), world[kept]
        turn = lambda v: np.asarray(v[:, [0, 2, 1]], float)
        pack.add(bone, dict(pos=turn(g['positions']) * 10, nrm=turn(g['normals']), uv=np.asarray(g['uvs'][:, 0], float),
                            tan=np.concatenate([turn(g['tangents'][:, :3]), -np.asarray(g['tangents'][:, 3:], float)], 1),
                            joints=joints, weights=weights), parts, most, (names_of, parents, world), (0., 1000., 0., 12000.))
        for own, way in ways.items():
            put = lambda x: b'PUP1' + struct.pack('<2I', x.shape[1], len(x)) + np.swapaxes(x, -1, -2)[..., :3].astype('<f4').tobytes()
            plays = {rows[i]['anim'] for i in range(len(rows)) if names[i] == own}
            if not plays:
                raise ValueError('the moveset has no %s' % own)
            f = '%d_%s' % (bone, own.split('_', 1)[1])
            hips, held = last_hips(next(iter(plays))), way[-1:].copy()
            held[..., 0, 3] -= hips[0]
            held[..., 2, 3] -= hips[2] - 11
            for name, x in ((f + '.pup', way), (f + '_end.pup', held)):
                with open(os.path.join(clips, name), 'wb') as to:
                    to.write(put(x))
            first = [i for i in range(len(rows)) if rows[i]['anim'] in plays]
            for i in first:
                out[bone, names[i]] = f + '.pup'
            for i in first:
                for x in after(i):
                    if rows[x]['anim'] not in plays and not pack.moves.anim_name(x).startswith('co_') and (bone, names[x]) not in out:
                        out[bone, names[x]] = f + '_end.pup'
    pack.props = ['puppet %d %s %s\n' % (bone, move, f) for (bone, move), f in out.items()]
    pack.write()


def leroy7(folder, tekken8, tekken7, movesets):
    dog = 'dramadata/itemmesh/nsb/t7_sm_nsb_dog/anim/t7_mo_nsb_dog_'
    scene_objects(folder, tekken7, [
        (196, 'characterally/nsbdog/mesh/sk_ch_nsb_dog_a', 6000, {'nb_s00': dog + 's00', 'nb_w00': dog + 'w00', 'nb_w01': dog + 'w01'})])


def lidia(folder, tekken8, tekken7, movesets):
    home = 'dramadata/itemmesh/nsd/'
    scene_objects(folder, tekken7, [
        (196, '../stage/stg32/mesh/vehicle/car/sk_car_nsd', 9000, {'nd_s01': home + 't7_sk_nsd_car/anim/t7_mo_nsd_car_s01'}),
        (198, home + 't7_sk_nsd_cellular/meshes/sk_ch_nsd_cellular', 0, {'nd_s01': home + 't7_sk_nsd_cellular/anim/t7_mo_nsd_cellular_s01'}),
        (200, home + 't7_sk_nsd_file/meshes/sk_ch_nsd_file', 0, {'nd_s01': home + 't7_sk_nsd_file/anim/t7_mo_nsd_file_s01'})], late=10)      # (they keep to her hands so)


# ---- eyelids
def eyelids(folder, shadow, body=None):
    """The upper lids' paint lifted. A closed lid stretches the few rows of dark liner over the whole eye, and TTT2's skin shader
    turns that black. The rows get the eyeshadow's colour, the edge at the lashes stays dark."""
    from ttt2char.convert import face
    from ttt2char.ttt2 import bone, nud, nut
    own = next(f[:3] for f in sorted(os.listdir(folder)) if re.fullmatch(r'\w{3}\.moveset', f))
    code = body or own
    read = lambda e: open('%s/%s.%s' % (folder, code, e), 'rb').read()
    names, textures = face._names(bone.read(read('bon'))), nut.read(read('nut'))
    part = next((m for m in nud.read(read('nud'))['meshes'] if re.fullmatch(r'\w{3}_fac', m['name'])), None)
    if body and not part:
        return                                              # (a costume with a mask)
    part = part['polys'][0]
    t = next(x for x in textures['textures'] if x['gidx'] == part['materials'][0]['textures'][0]['id'])
    image = np.asarray(nut.decode(t)).astype(float)
    h, w = image.shape[:2]
    v = part['verts']
    share = np.asarray(v['w'], float)
    share = (share * np.isin(v['bones'], [names.index(x) for x in face.LIDS[:2]])).sum(1) / np.maximum(share.sum(1), 1e-9)
    uv = np.asarray(v['uv'], float).reshape(len(v), -1)[:, :2] * (w, h)
    lid = np.zeros((h, w))
    for tri in strips(part['indices']):
        if share[tri].max() < .05:
            continue
        x, y = uv[tri].T
        d = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0])
        if abs(d) < 1e-9:
            continue
        for gy in range(max(int(y.min()) - 1, 0), min(int(y.max()) + 2, h)):
            for gx in range(max(int(x.min()) - 1, 0), min(int(x.max()) + 2, w)):
                a = ((gx + .5 - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (gy + .5 - y[0])) / d
                b = ((x[1] - x[0]) * (gy + .5 - y[0]) - (gx + .5 - x[0]) * (y[1] - y[0])) / d
                if min(a, b, 1 - a - b) > -.15:
                    lid[gy, gx] = max(lid[gy, gx], share[tri[0]] * (1 - a - b) + share[tri[1]] * a + share[tri[2]] * b)
    lid = np.clip(lid, 0, 1)
    much = .8 * np.clip(lid / .35, 0, 1) * np.clip((1.0 - lid) / .12, .25, 1)
    much *= np.clip((140 - image[..., :3].mean(2)) / 60, 0, 1)
    image[..., :3] = image[..., :3] * (1 - much[..., None]) + np.array(shadow) * much[..., None]
    t['mips'] = nut.make_texture(np.clip(image, 0, 255).astype('uint8'), t['gidx'], t['fmt'], mips=len(t['mips']))['mips']
    with open('%s/%s.nut' % (folder, code), 'wb') as f:
        f.write(nut.write(textures))


SHADOWS = {'rei': (190, 134, 130), 'azu': (126, 96, 74)}         # whose lids are lifted, and the colour


def outfits_of(folder):
    with open(folder + '/character.ini', encoding='utf-8') as f:
        return next((l.split(' = ', 1)[1].split()[1:] for l in f if l.startswith('outfits = ')), [])


def dress(folder, code):
    """The fighter's other costumes, bodies of their own, get what his first one got. An object keeps its number (in the second
    weight, as assemble.py's `marked` writes it) and hangs on a bone that costume draws nothing with."""
    from ttt2char.ttt2 import bone, nud, nut
    def read(name):
        with open('%s/%s' % (folder, name), 'rb') as f:
            return f.read()
    model, pictures = nud.read(read(code + '.nud')), {t['gidx']: t for t in nut.read(read(code + '.nut'))['textures']}
    objects = [m for m in model['meshes'] if m['name'].startswith(code + '_prop')]
    for body in outfits_of(folder):
        if code in SHADOWS:
            eyelids(folder, SHADOWS[code], body)
        worn, textures = nud.read(read(body + '.nud')), nut.read(read(body + '.nut'))
        if any('_prop' in m['name'] for m in worn['meshes']):
            continue                                        # (dressed before)
        drawn = {int(b) for m in worn['meshes'] for p in m['polys'] for b in np.unique(p['verts']['bones'][p['verts']['w'] > 0])}
        free = [b for b in range(23, len(bone.read(read(body + '.bon'))['names'])) if b not in drawn]
        used = first = max(t['gidx'] for t in textures['textures'])
        new, hangs = {}, {}
        for m in copy.deepcopy(objects):
            number = int(m['polys'][0]['verts']['bones'][0, 0])
            if number not in hangs:
                hangs[number] = free.pop()
            m['name'] = m['name'].replace(code, body, 1)
            for p in m['polys']:
                p['verts']['bones'], p['verts']['w'][:, 0], p['verts']['w'][:, 1] = hangs[number], 1 - number / 1024, number / 1024
                for t in (t for x in p['materials'] for t in x['textures']):
                    if t['id'] in pictures:
                        if t['id'] not in new:
                            new[t['id']] = used = used + 1
                        t['id'] = new[t['id']]
            worn['meshes'].append(m)
        if used >> 12 != first >> 12:
            raise ValueError('%s has no room for the textures of objects' % body)
        textures['textures'] += [dict(copy.deepcopy(pictures[i]), gidx=j) for i, j in new.items()]
        worn['bone_last'] = max([worn['bone_last']] + list(hangs.values()))
        for name, d in (('.nud', nud.write(worn)), ('.nut', nut.write(textures))):
            with open('%s/%s%s' % (folder, body, name), 'wb') as f:
                f.write(d)


TOUCHES = {'rei': reina, 'azu': azucena, 'lry': leroy, 'mrz': noctis, 'nsb': leroy7, 'nsd': lidia}


def touch(folder, code, tekken8, tekken7, movesets):
    """tekken8, tekken7: functions that open the player's games (Store, Paks); movesets: the folder of the saved Tekken 8 moves"""
    if code in TOUCHES and not os.path.exists(folder + '/props.txt'):
        TOUCHES[code](folder, tekken8, tekken7, movesets)
        dress(folder, code)
