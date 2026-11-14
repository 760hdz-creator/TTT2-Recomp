"""Play a TTT2 body motion on a character: decode (mota.py), pose the BONE skeleton, skin (skin.py), render frames
(render.py) into a PNG strip and an animated GIF.

    python animate.py out_prefix <archive>:<BONE offset> <character> <move name> [--frames N] [--step S] [--root]
                      [--models a b c]
e.g. python animate.py alx_walk 15:272535232 ALEX Rg_sWALKFLp

Channel map of the 23-channel body motion (after Kiloutre's BlenderTekkenDirect TekkenAnimHelper.py, checked on
Alex: channel values sit near the bind rotations of the bones they drive): 0 root motion (x, -, z), 1 HARA_ROT1
translation, 2 unknown (0), 3 HARA_ROT1, 4 MUNE1, 5 KOSHI, 6 unknown float (-400, 0, 0), 7 KUBI, 8 ATAMA,
9-12 SAKOTSU/KATA/UDE/TE _R, 13-16 the same _L, 17-19 MOMO/HIZA/ASHI _R, 20-22 the same _L. Rotations are used
as local Euler XYZ replacing the bind rotation (like the BONE file's) - THIS IS WRONG for 0x64 motions (Alex comes
out upside down; see README "OPEN"); the frame offsets between motion and BONE joint frames are still unknown. The toes, MUNE2_jnt and every helper bone are not in
the motion: helpers follow the main bone their name points to (DRIVERS) rigidly; the game probably blends twist
helpers (KATA_50 etc.) but that is not known.
"""
import re
import sys

import numpy as np
from PIL import Image

import bone
import mota
import render
import skin

CHANNEL_BONES = {3: 'HARA_ROT1', 4: 'MUNE1_jnt', 5: 'KOSHI_jnt', 7: 'KUBI_jnt', 8: 'ATAMA_jnt',
                 9: 'SAKOTSU_R_jnt', 10: 'KATA_R_jnt', 11: 'UDE_R_jnt', 12: 'TE_R_jnt',
                 13: 'SAKOTSU_L_jnt', 14: 'KATA_L_jnt', 15: 'UDE_L_jnt', 16: 'TE_L_jnt',
                 17: 'MOMO_R_jnt', 18: 'HIZA_R_jnt', 19: 'ASHI_R_jnt', 20: 'MOMO_L_jnt', 21: 'HIZA_L_jnt',
                 22: 'ASHI_L_jnt'}

# helper bone name stem -> main bone stem (side suffix _R/_L kept)
DRIVERS = {'KATA': 'KATA', 'UDE': 'UDE', 'HIJI': 'UDE', 'MOMO': 'MOMO', 'SUNE': 'HIZA', 'HIZA': 'HIZA',
           'HIP': 'MOMO', 'KENKO': 'KATA', 'SAKOTSU': 'SAKOTSU', 'MUNE': 'MUNE2', 'KATABACK': 'MUNE2',
           'ude': 'UDE', 'hiji': 'UDE', 'kata': 'KATA', 'hiza': 'HIZA', 'momo': 'MOMO', 'fukura': 'HIZA',
           'KUBI': 'KUBI', 'ATAMA': 'ATAMA'}


def short(name):
    return name.split(':')[-1]


def driver_of(skel, k, main):
    """Index of the main bone helper bone k follows, or None (then it just follows its parent)."""
    n = short(skel['names'][k])
    if k in main or n.startswith('OPT'):
        return None
    parts = n.replace('slide_', '').split('_')
    stem = parts[0]
    side = 'R' if re.search(r'_[Rr](_|$)', n) else 'L' if re.search(r'_[Ll](_|$)', n) else None
    if stem not in DRIVERS:
        return None
    target = DRIVERS[stem]
    for j in main:
        m = short(skel['names'][j])
        if m.startswith(target + '_') or m == target or m == target + '_jnt':
            if side is None and ('_R_' in m or '_L_' in m):
                continue
            if side is not None and ('_%s_' % side) not in m:
                continue
            return j
    return None


def pose_world(skel, values, root=False):
    """World matrices of every bone for one frame of channel values (23 x 3)."""
    n = len(skel['names'])
    idx = {short(x): k for k, x in enumerate(skel['names'])}
    local = [bone.local_matrix(skel['pos'][k], skel['rot'][k]) for k in range(n)]
    main = set()
    for ch, name in CHANNEL_BONES.items():
        k = idx[name]
        main.add(k)
        t = skel['pos'][k] if name != 'HARA_ROT1' else values[1] + (values[0] * [1, 0, 1] if root else 0)
        local[k] = bone.local_matrix(t, values[ch])
    for name in ('MUNE2_jnt', 'TSUMASAKI_R_jnt', 'TSUMASAKI_L_jnt'):
        main.add(idx[name])
    bind = bone.world(skel)
    world = [None] * n
    for k in range(n):
        p = skel['parent'][k]
        d = driver_of(skel, k, main)
        if d is not None and d < k:
            world[k] = world[d] @ np.linalg.inv(bind[d]) @ bind[k]
        else:
            world[k] = local[k] if p < 0 else world[p] @ local[k]
    return world, bind


def skin_frame(models, skel, values, root=False):
    world, bind = pose_world(skel, values, root)
    mats = np.array([w @ np.linalg.inv(b) for w, b in zip(world, bind)])
    return skin.apply(models, mats)


def find_move(character, move):
    moves, aliases, k = mota.moveset(character)
    for n, an, aid in moves:
        if n == move:
            return an, aid, k
    raise KeyError(move)


if __name__ == '__main__':
    args = sys.argv[1:]

    def opt(flag, default, conv=str):
        if flag in args:
            j = args.index(flag)
            v = conv(args[j + 1]); del args[j:j + 2]
            return v
        return default
    nframes = opt('--frames', 12, int)
    step = opt('--step', 0, int)
    root = '--root' in args
    if root:
        args.remove('--root')
    names = ['alx_fac_1p', 'alx_upb_1p', 'alx_lob_1p']
    if '--models' in args:
        j = args.index('--models'); names = args[j + 1:]; del args[j:]
    out, where, character, move = args[:4]
    i, at = map(int, where.split(':'))
    skel = bone.load(i, at)
    an, aid, k = find_move(character, move)
    anim = mota.resolve(aid, k)
    step = step or max(1, anim.frames // nframes)
    print('%s plays %s (id %#x): type %#x, %d frames, every %d' % (move, an, aid, anim.type, anim.frames, step))
    models = [render.load(n) for n in names]
    view = (0, 950, 0.27) if not root else None
    frames = []
    for f in range(0, min(anim.frames, step * nframes), step):
        p = '%s_%03d.png' % (out, f)
        render.render(skin_frame(models, skel, anim.frame(f), root), p, yaw=60, W=400, H=600, view=view)
        frames.append(Image.open(p).convert('RGB'))
    strip = Image.new('RGB', (sum(f.width for f in frames), frames[0].height))
    x = 0
    for f in frames:
        strip.paste(f, (x, 0)); x += f.width
    strip.save(out + '_strip.png')
    frames[0].save(out + '.gif', save_all=True, append_images=frames[1:], duration=int(1000 * step / 60), loop=0)
    print(out + '.gif', out + '_strip.png')
