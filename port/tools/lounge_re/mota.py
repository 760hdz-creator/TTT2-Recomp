"""TTT2 body motions: MOTA containers and their 0x64 (compressed) / 0xC8 (raw float) animations, big-endian.

MOTA: 'MOTA', u32 0x00010000, u32 0x14, u32 count, u32 0, then count u32 offsets (from the magic) of animations.
Animation: u16 type (0x64 or 0xC8), u16 channel count (23 for the body), descriptors (u16 each for 0x64, u32 for
0xC8: 0x0B = 3 floats (a position), 4..7 = 3 shorts (a rotation, radians * 32769 / pi)), then
  0xC8: u32 frame count after the type/count (header 8 + 4n bytes), frames of n*3 big-endian floats.
  0x64: u16 frames, u8 shift, u8 float shift, u16 float channel count, f32 scale per float channel, a base pose,
        u32 keyframe offsets (one per 16 frames), bit-packed deltas. Decoder ported from Kiloutre's TKMovesets
        (Utils/Animations_T_x64.cpp, ParseAnimation0x64, written for Tekken 7 little-endian; same layout here).

Which animation a move plays: the character's moveset (archive 6, one per character, see moveset()) names every move
and its animation; anim id 0x4000|i = the character's own body MOTA entry i (archive 5, same character order),
0x8000|i = the shared MOTA entry i (archive 4, offset 256, 1875 animations). 60 frames a second.

    python mota.py <archive> <MOTA offset> <index>             header + first frame of one animation
    python mota.py --moves <character> [regex]                  moves of a character ('[ALEX]' style name, no brackets)
"""
import re
import struct
import sys

import numpy as np

import ttt2fs

MULT = 0.000095873802          # pi / 32769
COMMON_MOTA = (4, 256)         # the shared body motions every moveset's 0x8000 ids index


class Mota:
    def __init__(self, i, at):
        h = ttt2fs.read(i, at, at + 0x14)
        assert h[:4] == b'MOTA', h[:4]
        n = struct.unpack_from('>I', h, 0xC)[0]
        self.i, self.at, self.count = i, at, n
        self.offsets = struct.unpack_from('>%dI' % n, ttt2fs.read(i, at + 0x14, at + 0x14 + 4 * n))

    def raw(self, k, size=1 << 20):
        a = self.at + self.offsets[k]
        return ttt2fs.read(self.i, a, a + size)

    def anim(self, k):
        return Anim(self.raw(k))


class _Bits:
    """The bit reader of the 0x64 format (sub_1407316F0 in TKMovesets)."""

    def __init__(self, d, ptr, rem):
        self.d, self.ptr, self.rem, self.avail = d, ptr, rem, 2

    def read(self, n):
        avail, rem = self.avail, self.rem
        if avail < n:
            it = ((n - avail - 1) >> 3) + 1
            avail += 8 * it
            for _ in range(it):
                rem = (self.d[self.ptr] | (rem << 8)) & 0xFFFFFFFF
                self.ptr += 1
        v7 = avail - n
        self.avail = v7
        self.rem = rem & ~(0xFFFFFFFF << v7) & 0xFFFFFFFF
        r = (rem >> v7) & 0xFFFF
        return r - 0x10000 if r & 0x8000 else r          # returned as int16


_END = -0x10000000                                       # 0xF0000000 as int
_CODES = {1: (2, 1), 2: (2, -4), 3: (4, 5), 4: (4, -20), 5: (6, 21), 6: (6, -84), 7: (8, 85), 8: (8, -340),
          9: (10, 341), 10: (10, -1364), 11: (12, 1365), 12: (12, -5460), 13: (16, 0)}


def _delta(bits, st):
    """One delta (TK__Anim_64_sub_140733340); st = [repeat count, bit width, bias] carried between calls."""
    def repeat():
        x1, x2 = st[1], st[2]
        if x1 == 0:
            return 0
        if x1 == 99:
            return _END
        return x2 + bits.read(x1)
    if st[0]:
        st[0] -= 1
        return repeat()
    c = bits.read(4)
    if c == 0:
        st[1], st[2] = 0, 0
        return 0
    if c in _CODES:
        st[1], st[2] = _CODES[c]
        return st[2] + bits.read(st[1])
    if c == 14:
        st[0] = (bits.read(4) - 1) & 0xFFFF
        return repeat()
    st[1], st[2] = 99, 0                                 # 15
    return _END


def _s16(v):
    v &= 0xFFFF
    return v - 0x10000 if v & 0x8000 else v


class Anim:
    def __init__(self, d):
        self.d = d
        self.type, self.n = struct.unpack_from('>HH', d, 0)
        if self.type == 0xC8:
            self.frames = struct.unpack_from('>I', d, 4)[0]
            self.desc = struct.unpack_from('>%dI' % self.n, d, 8)
            self.data = 8 + 4 * self.n
        elif self.type == 0x64:
            self.desc = struct.unpack_from('>%dH' % self.n, d, 4)
            p = 4 + 2 * self.n
            self.post = p
            self.frames = struct.unpack_from('>H', d, p)[0]
            self.shift = d[p + 2] & 0x7F
            self.fshift = d[p + 3]
            nf = struct.unpack_from('>H', d, p + 4)[0]
            self.fscale = struct.unpack_from('>%df' % nf, d, p + 6)
            q = p + 4 * nf + 6
            self.base, self.base16 = [], []
            for k in range(self.n):
                if 4 <= self.desc[k] <= 7:
                    v = struct.unpack_from('>3h', d, q); q += 6
                    self.base.append([x * MULT for x in v])
                    self.base16.append([x >> self.shift for x in v])
                else:
                    self.base.append(list(struct.unpack_from('>3f', d, q))); q += 12
                    self.base16.append([0, 0, 0])
            self.keys = q
        else:
            raise ValueError('animation type %#x' % self.type)

    def frame(self, f):
        """Channel values (n x 3) of frame f (0-based)."""
        f = max(0, min(f, self.frames - 1))
        if self.type == 0xC8:
            a = self.data + f * self.n * 12
            return np.array(struct.unpack_from('>%df' % (3 * self.n), self.d, a)).reshape(self.n, 3)
        if f == 0:
            return np.array(self.base)
        d = self.d
        sub, kf = f & 15, f >> 4
        ptr = self.keys + struct.unpack_from('>I', d, self.keys + 4 * kf)[0]
        st = [0, 0, 0]
        out = np.zeros((self.n, 3))
        fk = 0
        for j in range(self.n):
            short = 4 <= self.desc[j] <= 7
            for ax in range(3):
                c = d[ptr]
                bits = _Bits(d, ptr + 1, c & 3)
                st[0] = 0
                v = _s16(self.base16[j][ax] + _delta(bits, st))
                if sub:
                    s = 0
                    for _ in range(sub):
                        r = _delta(bits, st)
                        if r == _END:
                            break
                        s += r
                        v = _s16(v + s)
                if short:
                    out[j, ax] = (v << self.shift) * MULT
                else:
                    out[j, ax] = (v << self.fshift) * self.fscale[fk] + self.base[j][ax]
                ptr += c >> 2
            if not short:
                fk += 1
        return out


# ---- movesets (archive 6): names of moves and the animation each one plays ----

def movesets():
    """[(start of the 'COM' header, character name)] for every moveset in archive 6."""
    d = open(ttt2fs.archive_path(6), 'rb').read()
    out = []
    for m in re.finditer(rb'COM\0\0\0\0\0', d):
        b = m.start() + 520
        out.append((m.start(), d[b:b + 40].split(b'\0')[0].decode('latin1').strip('[]')))
    return out


def moveset(name):
    """(moves [(name, anim name, anim id)], aliases, character index) of a character. Layout: header at F, offsets
    relative to F + 520 (names too), table of (offset, count) pairs at F + 0x13C, moves at pair 12 (0x70 bytes)."""
    sets = movesets()
    k = [n.lower() for _, n in sets].index(name.lower())
    F = sets[k][0]
    with open(ttt2fs.archive_path(6), 'rb') as f:
        f.seek(F)
        d = f.read(4 << 20)
    B = 520
    t = struct.unpack_from('>48I', d, 0x13C)
    mv, mc = t[24], t[25]

    def s(a):
        return d[B + a:d.index(b'\0', B + a)].decode('latin1')
    moves = []
    for j in range(mc):
        n, an, aid = struct.unpack_from('>3I', d, B + mv + j * 0x70)
        moves.append((s(n), s(an), aid))
    aliases = struct.unpack_from('>56H', d, 0x14)
    return moves, aliases, k


def character_mota(index):
    """The body MOTA (archive 5) of the character with moveset index `index`: the first MOTA of each motion pack,
    in moveset order (MEASURED: every character's largest 0x4000 id fits its MOTA's count)."""
    import mmap
    with open(ttt2fs.archive_path(5), 'rb') as f:
        m = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
        found, at = [], m.find(b'MOTA')
        while at != -1:
            ver, hs, n = struct.unpack_from('>III', m, at + 4)
            if ver == 0x10000 and hs == 0x14 and n >= 400:
                found.append(at)
            at = m.find(b'MOTA', at + 4)
    return Mota(5, found[index])


def resolve(anim_id, char_index):
    """Anim object of a move's anim id."""
    if anim_id >> 12 == 8:
        return Mota(*COMMON_MOTA).anim(anim_id & 0xFFF)
    if anim_id >> 12 == 4:
        return character_mota(char_index).anim(anim_id & 0xFFF)
    raise ValueError('anim id %#x' % anim_id)


if __name__ == '__main__':
    np.set_printoptions(precision=3, suppress=True, linewidth=160)
    if sys.argv[1] == '--moves':
        moves, aliases, k = moveset(sys.argv[2])
        pat = re.compile(sys.argv[3]) if len(sys.argv) > 3 else None
        print('character %d, aliases %s' % (k, aliases[:8]))
        for j, (n, an, aid) in enumerate(moves):
            if pat is None or pat.search(n) or pat.search(an):
                print(j, n, an, hex(aid))
    else:
        a = Mota(int(sys.argv[1]), int(sys.argv[2])).anim(int(sys.argv[3]))
        print('type %#x channels %d frames %d desc %s' % (a.type, a.n, a.frames, a.desc))
        print(a.frame(0))
