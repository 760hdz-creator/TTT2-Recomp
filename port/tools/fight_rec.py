"""Read a TTT2_FIGHT_REC recording (practice_training.cpp): one line for each tick where a watched field changes.

    python port/tools/fight_rec.py rec.bin [first tick] [last tick]
"""
import struct
import sys

FIGHTER, MOVE = 0x2A00, 0x80
SIDE = 8 + FIGHTER + MOVE
TICK = 16 + 2 * SIDE


class Side:
    def __init__(self, b):
        self.at, self.move_at = struct.unpack_from('<2I', b)
        self.f, self.m = b[8:8 + FIGHTER], b[8 + FIGHTER:]

    def u32(self, o): return struct.unpack_from('>I', self.f, o)[0]
    def s16(self, o): return struct.unpack_from('>h', self.f, o)[0]
    def f32(self, o): return struct.unpack_from('>f', self.f, o)[0]
    def move(self, o): return struct.unpack_from('>I', self.m, o)[0]


def ticks(path):
    with open(path, 'rb') as f:
        while len(b := f.read(TICK)) == TICK:
            magic, tick, state, paused = struct.unpack_from('<4I', b)
            assert magic == 0x43455246, 'lost at tick %d' % tick
            yield tick, state, paused, (Side(b[16:16 + SIDE]), Side(b[16 + SIDE:]))


def row(s):
    return ('hp %4d/%4d mv %08X fr %3d last %3d base %3d lvl %08X combo %3d pos %3X ev %08X can %d hit %3d act %2d-%2d mlvl %08X' % (
        s.s16(96), s.s16(100), s.move_at, s.u32(212), s.s16(522), s.u32(444), s.u32(448), s.u32(488), s.u32(872) & 0xFFF,
        s.u32(1152), s.u32(1160) >> 8 & 1, s.u32(1180), s.move(0x64), s.move(0x68), s.move(0x10)))


if __name__ == '__main__':
    first, last = (int(a) for a in (sys.argv[2:] + ['0', '999999999'][len(sys.argv) - 2:]))
    before = None
    for tick, state, paused, sides in ticks(sys.argv[1]):
        if not first <= tick <= last: continue
        key = [(s.move_at, s.u32(1152), s.u32(1160) >> 8 & 1, s.u32(488), s.s16(96)) for s in sides]
        if key != before:
            print('%6d st %d p%d' % (tick, state, paused))
            for s in sides: print('      ', row(s))
        before = key
