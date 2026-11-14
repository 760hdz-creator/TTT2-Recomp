"""TTT2 `BONE` skeletons (little-endian even on the Xbox 360; NOT Smash Forge's VBN). Header: 'BONE', u32 1, u32 100,
u32 flags, u32 count, f32 scale (already baked into the positions), then offsets from the magic: parents (s32 each),
local translations (3 f32), local rotations (3 f32 radians, Maya XYZ: R = Rz Ry Rx), the OPT list (u32 n, n u32
OPT numbers), a second block (0 = absent), names (32 bytes each, 'cha:' prefix for the shared body bones), end.

Every character model set uses the same 138 'cha:' body/hand/face bones (0..137) followed by the costume's OPT bones
(cloth/hair/tail); NDXR vertex bone indices index this list directly.

    python bone.py <archive> <offset>     print the hierarchy of the BONE chunk at that file offset
    python bone.py --find <bone name>     list every indexed BONE chunk that has that bone (builds bone_index.json)
"""
import json
import os
import struct
import sys

import numpy as np

import ttt2fs


def parse(d, at=0):
    """{'names', 'parent', 'pos', 'rot', 'scale', 'opt'} of the BONE chunk at d[at:]."""
    assert d[at:at + 4] == b'BONE', d[at:at + 4]
    ver, _, flags, n = struct.unpack_from('<IIII', d, at + 4)
    scale = struct.unpack_from('<f', d, at + 0x14)[0]
    o_par, o_pos, o_rot, o_opt, o_x, o_name, o_end = struct.unpack_from('<7I', d, at + 0x18)
    parent = list(struct.unpack_from('<%di' % n, d, at + o_par))
    pos = np.array(struct.unpack_from('<%df' % (3 * n), d, at + o_pos)).reshape(n, 3)
    rot = np.array(struct.unpack_from('<%df' % (3 * n), d, at + o_rot)).reshape(n, 3)
    nopt = struct.unpack_from('<I', d, at + o_opt)[0]
    opt = list(struct.unpack_from('<%dI' % nopt, d, at + o_opt + 4))
    names = [d[at + o_name + 32 * k:at + o_name + 32 * k + 32].split(b'\0')[0].decode('latin1') for k in range(n)]
    return dict(names=names, parent=parent, pos=pos, rot=rot, scale=scale, flags=flags, opt=opt, size=o_end)


def euler_xyz(e):
    """Rotation matrix of Maya XYZ euler angles (x applied first)."""
    x, y, z = e
    cx, sx, cy, sy, cz, sz = np.cos(x), np.sin(x), np.cos(y), np.sin(y), np.cos(z), np.sin(z)
    rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
    ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
    rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
    return rz @ ry @ rx


def local_matrix(t, r):
    m = np.eye(4)
    m[:3, :3] = euler_xyz(r)
    m[:3, 3] = t
    return m


def world(skel, local=None):
    """World 4x4 of every bone; `local` = per-bone 4x4 (default: the bind pose). Parents come before children."""
    n = len(skel['names'])
    if local is None:
        local = [local_matrix(skel['pos'][k], skel['rot'][k]) for k in range(n)]
    out = [None] * n
    for k in range(n):
        p = skel['parent'][k]
        out[k] = local[k] if p < 0 else out[p] @ local[k]
    return out


def index(path=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'bone_index.json')):
    """Every BONE chunk: [(archive, offset, count, names)], cached in `path`."""
    import mmap
    if os.path.exists(path):
        return json.load(open(path))
    out = []
    for i in range(64):
        p = ttt2fs.archive_path(i)
        if not os.path.exists(p):
            continue
        with open(p, 'rb') as f:
            m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
            at = m.find(b'BONE')
            while at != -1:
                try:
                    ver, hundred, _, n = struct.unpack_from('<IIII', m, at + 4)
                    if ver == 1 and hundred == 100 and 0 < n < 1024:
                        size = struct.unpack_from('<I', m, at + 0x30)[0]
                        s = parse(m[at:at + size])
                        out.append((i, at, n, s['names']))
                except (struct.error, AssertionError, UnicodeDecodeError, ValueError):
                    pass
                at = m.find(b'BONE', at + 4)
    json.dump(out, open(path, 'w'))
    return out


def load(i, at):
    head = ttt2fs.read(i, at, at + 0x40)
    size = struct.unpack_from('<I', head, 0x30)[0]
    return parse(ttt2fs.read(i, at, at + size))


def dump(s):
    w = world(s)
    print('%d bones, scale %.3f, OPT %s' % (len(s['names']), s['scale'], s['opt']))
    depth = []
    for k, name in enumerate(s['names']):
        p = s['parent'][k]
        depth.append(0 if p < 0 else depth[p] + 1)
        print('%3d %s%-28s parent %3d  t %s  r %s  world %s' % (
            k, '  ' * depth[k], name, p, np.round(s['pos'][k], 2), np.round(s['rot'][k], 3), np.round(w[k][:3, 3], 1)))


if __name__ == '__main__':
    if sys.argv[1] == '--find':
        for i, at, n, names in index():
            if sys.argv[2] in names:
                print(i, at, n, [x for x in names if not x.startswith('cha:')][:12])
    else:
        dump(load(int(sys.argv[1]), int(sys.argv[2])))
