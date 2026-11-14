"""Linear blend skinning of NDXR models on a BONE skeleton. NDXR vertices are stored in the bind pose (world space),
so each bone's skinning matrix is world_pose @ inverse(world_bind).

    python skin.py out.png <archive>:<BONE offset> name1 name2 ... [--rot bone=x,y,z (degrees, local, repeatable)]
e.g. Alex, right arm lowered 45 degrees at the shoulder:
    python skin.py alx_pose.png 15:272535232 alx_fac_1p alx_upb_1p alx_lob_1p --rot "cha:KATA_R_jnt=0,0,-45"
"""
import sys

import numpy as np

import bone


def skin_matrices(skel, local_pose):
    """Per-bone 4x4 skinning matrices for local pose matrices `local_pose` (list of 4x4)."""
    bind = bone.world(skel)
    pose = bone.world(skel, local_pose)
    return np.array([p @ np.linalg.inv(b) for p, b in zip(pose, bind)])


def apply(models, mats):
    """Copy of `models` (ndxr.parse results) with every vertex skinned by `mats`; normals by the 3x3 part."""
    out = []
    for objs in models:
        no = []
        for o in objs:
            o2 = dict(o)
            o2['polys'] = []
            for p in o['polys']:
                p2 = dict(p)
                b = np.clip(p['bones'], 0, len(mats) - 1)
                w = p['wts']
                m = np.einsum('vk,vkij->vij', w, mats[b])          # blended 4x4 per vertex
                v = np.concatenate([p['pos'], np.ones((len(p['pos']), 1))], 1)
                p2['pos'] = np.einsum('vij,vj->vi', m, v)[:, :3]
                p2['nrm'] = np.einsum('vij,vj->vi', m[:, :3, :3], p['nrm'])
                o2['polys'].append(p2)
            no.append(o2)
        out.append(no)
    return out


def find(skel, name):
    """Index of bone `name`, ignoring a 'par:' / 'cha:' style namespace prefix."""
    for k, n in enumerate(skel['names']):
        if n == name or n.split(':')[-1] == name.split(':')[-1]:
            return k
    raise KeyError(name)


def posed_locals(skel, extra):
    """Bind local matrices with an extra local rotation (radians, XYZ) per bone index in `extra`."""
    out = []
    for k in range(len(skel['names'])):
        m = bone.local_matrix(skel['pos'][k], skel['rot'][k])
        if k in extra:
            r = np.eye(4)
            r[:3, :3] = bone.euler_xyz(extra[k])
            m = m @ r
        out.append(m)
    return out


if __name__ == '__main__':
    import render
    args = sys.argv[1:]
    rots = {}
    while '--rot' in args:
        k = args.index('--rot')
        name, v = args[k + 1].split('=')
        rots[name] = np.radians([float(x) for x in v.split(',')])
        del args[k:k + 2]
    out, where, names = args[0], args[1], args[2:]
    i, at = map(int, where.split(':'))
    skel = bone.load(i, at)
    extra = {find(skel, n): r for n, r in rots.items()}
    mats = skin_matrices(skel, posed_locals(skel, extra))
    render.render(apply([render.load(n) for n in names], mats), out)
