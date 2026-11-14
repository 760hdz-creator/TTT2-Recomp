"""Read a TTT2_SKIN_CAPTURE file (diag_hooks.cpp): the game's CPU skinning jobs with their bone palettes.

Record: 14 little-endian u32 (magic 'SKN1', present, kernel, output stride, job, vertex count, boneBase, boneCount,
palA, palB, input ptr, output ptr, flags, 0), 768 raw guest bytes from the input, 8 * stride raw bytes from the
output, then (flags bit 0) boneCount 64-byte matrices from palA and from palB (big-endian floats). Palette entry k is
bone boneBase + k. The 4-bone kernel (82B10F40) multiplies row vectors: out = x*r0 + y*r1 + z*r2 + r3, so the
column-vector matrix (skin.py's convention) is the transpose.

    python skincap.py <capture file>      summary: kernels, palettes per frame, bone counts
"""
import struct
import sys
from collections import Counter

import numpy as np

MAGIC = 0x314E4B53


def read(path):
    """List of job dicts; 'palA'/'palB' (n x 4 x 4 column-vector matrices) only where the record carries them."""
    d = open(path, 'rb').read()
    at, out = 0, []
    while at + 56 <= len(d):
        h = struct.unpack_from('<14I', d, at)
        assert h[0] == MAGIC, 'bad magic at %d' % at
        at += 56
        j = dict(present=h[1], kernel=h[2], stride=h[3], job=h[4], count=h[5], boneBase=h[6], boneCount=h[7],
                 palA_ptr=h[8], palB_ptr=h[9], inp=h[10], outp=h[11], flags=h[12])
        j['input'] = d[at:at + 768]
        at += 768
        j['output'] = d[at:at + 8 * j['stride']]
        at += 8 * j['stride']
        if j['flags'] & 1:
            n = j['boneCount'] * 16
            for key in ('palA', 'palB'):
                m = np.array(struct.unpack_from('>%df' % n, d, at)).reshape(-1, 4, 4)
                j[key] = m.transpose(0, 2, 1)
                at += n * 4
        out.append(j)
    return out


def palettes(jobs):
    """{(present, palB_ptr): job with palettes}."""
    return {(j['present'], j['palB_ptr']): j for j in jobs if 'palB' in j}


def input_vertices(j):
    """Position + 4 bone indices + 4 weights of the first records of a 4-bone (96-byte) job's input.
    Layout guessed from the kernel: +0 position (3 f32), +64 four u32 bone indices, +80 four f32 weights."""
    v = []
    for k in range(min(8, j['count'])):
        r = j['input'][k * 96:(k + 1) * 96]
        if len(r) < 96:
            break
        v.append((np.array(struct.unpack_from('>3f', r, 0)), struct.unpack_from('>4I', r, 64),
                  np.array(struct.unpack_from('>4f', r, 80))))
    return v


def output_positions(j):
    return [np.array(struct.unpack_from('>3f', j['output'], k * j['stride'])) for k in range(min(8, j['count']))]


if __name__ == '__main__':
    jobs = read(sys.argv[1])
    pals = palettes(jobs)
    print('%d jobs, %d palettes, presents %d..%d' % (len(jobs), len(pals), min(j['present'] for j in jobs),
                                                    max(j['present'] for j in jobs)))
    print('kernels', Counter('%08X/%d' % (j['kernel'], j['stride']) for j in jobs))
    print('palette sizes (boneBase, boneCount)', Counter((j['boneBase'], j['boneCount']) for j in pals.values()))
    print('palB pointers', Counter(j['palB_ptr'] for j in pals.values()).most_common(8))
