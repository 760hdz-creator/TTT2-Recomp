"""Fit how TTT2's 0x64 body motion channels map onto BONE joint rotations, from a TTT2_SKIN_CAPTURE of the game.

The capture (skincap.py) holds the game's own skinning palettes S_k = W_k @ inverse(bind_k), so W_k (the pose the game
drew) is S_k @ bind_k; the captured local rotation of bone k is W_parent^-1 W_k. For each motion channel this script
finds the Euler order, axis permutation and signs and two fixed rotations A, B with

    L_k(t) = A @ E_order(sign * v[perm]) @ B        (v = channel value at motion frame (t + phase) mod frames)

MUNE1 and KOSHI are fitted against their world rotation (their parent HARA_ROT1, bone 0, is not in the palette; the
character's facing is absorbed by A). KUBI (the game overrides it, constant in the capture) and ASHI_L (channel 22
decodes noisily, see README) are left out.

    python fitcap.py <capture> <out.json> [--motion 0x4081] [--char 51]
"""
import itertools
import json
import sys

import numpy as np

import animate
import bone
import mota
import render
import skincap

ALEX_BONE = (15, 272535232)
CONVS = [(o, p, s) for o in map(''.join, itertools.permutations('xyz')) for p in itertools.permutations(range(3))
         for s in itertools.product([1, -1], repeat=3)]


def ang(a, b):
    return np.arccos(np.clip((np.einsum('...ij,...ij->...', a, b) - 1) / 2, -1, 1))


def rax(a, t):
    c, s, o, z = np.cos(t), np.sin(t), np.ones_like(t), np.zeros_like(t)
    m = {'x': [o, z, z, z, c, -s, z, s, c], 'y': [c, z, s, z, o, z, -s, z, c], 'z': [c, -s, z, s, c, z, z, z, o]}[a]
    return np.stack(m, -1).reshape(t.shape + (3, 3))


def euler(v, order):
    """Rotation of angles v (..., 3) applied in `order` ('xyz' = x first: Rz Ry Rx, the BONE file's convention)."""
    m = np.broadcast_to(np.eye(3), v.shape[:-1] + (3, 3))
    for a in order:
        m = rax(a, v[..., 'xyz'.index(a)]) @ m
    return m


def nearest_rotation(m):
    u, _, vt = np.linalg.svd(m)
    return u @ np.diag([1, 1, np.sign(np.linalg.det(u @ vt))]) @ vt


def fit_ab(L, Em, iters=30):
    """A, B minimising |A Em B - L| (alternating Procrustes); returns mean and max error in degrees, A, B."""
    a, b = np.eye(3), np.eye(3)
    for _ in range(iters):
        b = nearest_rotation(np.einsum('tji,jk,tkl->il', Em, a.T, L))
        a = nearest_rotation(np.einsum('tij,tkj->ik', L, Em @ b))
    r = np.degrees(ang(a @ Em @ b, L))
    return r.mean(), r.max(), a, b


def character_worlds(jobs, skel, models):
    """World matrices (frames x bones x 4 x 4, NaN below boneBase) of the character whose meshes are `models`,
    found by matching each job's first input vertex against the model vertices."""
    pos = np.concatenate([p['pos'] for objs in models for o in objs for p in o['polys']])
    mine = set()
    for j in jobs:
        if j['stride'] == 64 and j['inp'] not in mine:
            v = skincap.input_vertices(j)
            if v and np.min(np.linalg.norm(pos - v[0][0], axis=1)) < 0.01:
                mine.add(j['inp'])
    pal_of = {j['present']: j['palB_ptr'] for j in jobs if j['inp'] in mine}
    pals = skincap.palettes(jobs)
    bind = bone.world(skel)
    out = []
    for pr in sorted(pal_of):
        p = pals[(pr, pal_of[pr])]
        b0 = p['boneBase']
        out.append([np.full((4, 4), np.nan) if k < b0 else p['palB'][k - b0] @ bind[k] for k in range(len(bind))])
    return np.array(out)


def main():
    args = sys.argv[1:]
    motion = int(args[args.index('--motion') + 1], 0) if '--motion' in args else 0x4081
    char = int(args[args.index('--char') + 1]) if '--char' in args else 51
    skel = bone.load(*ALEX_BONE)
    idx = {animate.short(x): k for k, x in enumerate(skel['names'])}
    models = [render.load(n) for n in ('alx_fac_1p', 'alx_upb_1p', 'alx_lob_1p')]
    W = character_worlds(skincap.read(args[0]), skel, models)
    anim = mota.resolve(motion, char)
    F = np.array([anim.frame(f) for f in range(anim.frames)])
    T = len(W)

    def local(name, world=False):
        k = idx[name]
        return (W[:, k] if world else np.linalg.inv(W[:, skel['parent'][k]]) @ W[:, k])[:, :3, :3]

    # phase: the elbow is a one-axis hinge, so its angle curve pins the motion frame of capture frame 0
    L = local('UDE_R_jnt')
    c = ang(L[0], L)
    Em = euler(F[:, 11], 'xyz')
    M = ang(Em[:, None], Em[None, :])
    t = np.arange(T)
    phase = min(range(anim.frames), key=lambda ph: np.abs(c - M[ph, (ph + t) % anim.frames]).mean())
    fr = (phase + t) % anim.frames
    print('%d captured frames, motion %#x (%d frames), phase %d' % (T, motion, anim.frames, phase))
    table = dict(motion=motion, phase=phase, bones={})
    for ch, name in animate.CHANNEL_BONES.items():
        if name in ('HARA_ROT1', 'KUBI_jnt', 'ASHI_L_jnt'):
            continue
        world = name in ('MUNE1_jnt', 'KOSHI_jnt')
        L = local(name, world)
        best = min(((fit_ab(L, euler(F[fr][:, ch][:, list(pm)] * np.array(sg), o)), o, pm, sg)
                    for o, pm, sg in CONVS), key=lambda r: r[0][0])
        (m, mx, a, b), o, pm, sg = best
        table['bones'][name] = dict(channel=ch, world=world, order=o, perm=list(pm), sign=list(sg),
                                    A=a.tolist(), B=b.tolist(), mean_deg=m, max_deg=mx)
        print('%-13s ch%2d %s perm %s sign %s  error mean %.2f max %.2f deg' % (name, ch, o, pm, sg, m, mx))
    json.dump(table, open(args[1], 'w'), indent=1)


if __name__ == '__main__':
    main()
