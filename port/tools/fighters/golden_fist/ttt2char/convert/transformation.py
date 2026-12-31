"""The transformation in place of a tag out (TTT2's Jin <-> Devil Jin, up/back + Tag) for an added fighter who is one
of them too (Angel Jin): a definition's MOVESET['transformation'] = the TTT2 row whose moves it takes.

TTT2 keeps it in the moveset of both: the leaving one's Dj_jzTransf (50 frames: its shock wave, the swap at the last
frame by the properties 0x8244 = 100 and 0x824e), the coming one's Dj_ChgIn_trans (30 frames), which the hub every tag
enters through (Co_Change_Kam) starts for entry kind 100 (requirement 480), and the reaction to the shock wave,
sGrd_DjJzYA, which is the attacker's as every reaction is. No other fighter has any of them, so a converted moveset
(built on its donor's) has none: without this the runtime (title/transformation.cpp) finds no such move and the pair
tags out as any other. All of it is copied from the player's own game, ids and all (both are TTT2 movesets): only the
table links, the moves' numbers and the clips' numbers are new. The button itself is the runtime's, not a cancel row.

PARTS is one more of Devil Jin's, from the string the two do together: the runtime makes the pair's Tag Throw of its
clip and of moves he has (one man cannot hold the victim while the other kicks). Nothing leads to it, so it comes bare:
without hits and cancels.
"""
from . import idmaps as M, tagsystem as TS
from ..movesets import TTT2
from ..ttt2 import motion

OUT, IN, REACTION, HUB = 'Dj_jzTransf', 'Dj_ChgIn_trans', 'sGrd_DjJzYA', 'Co_Change_Kam'
PARTS = 'Jz_Dj_Mix1chgIN',
ENTRY_KIND, KIND = 480, 100                 # the hub's requirement on how the partner comes in; the transformation's
ANIM_COMMON, ANIM_PACK = 0x8000, 0x4000     # a move's clip: in the game's shared pack, in the fighter's own
ALIAS = 0x8000                              # a move number from here on is an alias slot, the same in every moveset
STANCE = ALIAS | 1                          # ... this one: the stance
PUSHBACKS = [name for name, _, _, link in TTT2['reactions'][1] if link == 'pushbacks']
REACTION_MOVES = [name for name, _, _, link in TTT2['reactions'][1] if link == 'move']


def apply(c):
    """Give moveset.Converter c (its moves finished) the transformation of c.transformation_reference = (TTT2
    moveset, its motion pack); nothing without MOVESET['transformation']."""
    if c.defn.MOVESET.get('transformation') is None:
        return
    Copy(c, *c.transformation_reference).run()
    c.stats['transformation in place of a tag: moves'] += 3 + len(PARTS)


class Copy:
    def __init__(self, c, reference, pack):
        self.c, self.r = c, reference
        self.source = {reference.move_name(i): i for i in range(len(reference.tables['moves']))}
        missing = [n for n in (OUT, IN, REACTION, HUB, *PARTS) if n not in self.source]
        if missing:
            raise ValueError('the transformation\'s moves are not in TTT2 row %s: %s' % (
                c.defn.MOVESET['transformation'], ', '.join(missing)))
        self.pack = pack
        self.start, size = motion.pack_items(pack)[0]
        self.offsets = motion.mota_offsets(pack, self.start)[1]
        self.ends = sorted(set(self.offsets)) + [size]
        self.pushbacks = {}

    def run(self):
        c = self.c
        taken = {c.move_name(i) for i in range(len(c.T['moves']))} & {OUT, IN, REACTION, *PARTS}
        if taken:
            raise ValueError('the moveset has moves of the transformation\'s names: ' + ', '.join(sorted(taken)))
        self.made = {name: c.add('moves', None) for name in (REACTION, OUT, IN, *PARTS)}
        for name, i in self.made.items():
            c.T['moves'][i] = self.move(name)
        self.enter()

    # --- a move and its lists
    def move(self, name):
        c, r = self.c, self.r
        src = r.tables['moves'][self.source[name]]
        cancels = TS.cancels(r.tables, src['cancel'])
        if name in PARTS:
            src = dict(src, transition=STANCE, hit_condition=0)
            cancels = [dict(cancels[-1], move_id=STANCE)]
        row = dict(src, name=c.string(name), anim_name=c.string(r.anim_name(self.source[name])),
                   anim=self.clip(src['anim']), transition=self.target(src['transition']),
                   cancel=TS.write(c.T, 'cancels', [self.cancel(x) for x in cancels]),
                   hit_condition=self.hits(src['hit_condition']), begin_props=None, end_props=None)
        if any(src[x] for x in ('cancel2', 'cancel3', 'cancel4')) or \
                any(src[x] is not None for x in ('begin_props', 'end_props')):
            raise ValueError('%s has lists this copy does not know' % name)
        if src['extraprops'] is not None:
            row['extraprops'] = TS.write(c.T, 'extra_move_properties',
                                         [dict(p) for p in TS.props(r.tables, src['extraprops'])]
                                         + [dict(frame=0, id=0, value=0)])
        if src['voiceclip'] is not None:
            row['voiceclip'] = TS.write(c.T, 'voiceclips', [
                dict(value=v) for v in TS.voices(r.tables, src['voiceclip']) if v != 0xFFFFFFFF]
                + [dict(value=0xFFFFFFFF)])
        return row

    def clip(self, anim):
        """The move's clip in the new motion pack (a shared clip is every fighter's)."""
        if anim & ANIM_COMMON:
            return anim
        start = self.offsets[anim & ANIM_PACK - 1]
        end = next(x for x in self.ends if x > start)
        c = self.c
        c.new_anims.append(bytes(self.pack[self.start + start:self.start + end]))
        return ANIM_PACK | (c.pack0_count + len(c.new_anims) - 1)

    def target(self, i):
        """Move i of the reference in the new moveset: itself among the copies, else the donor's of that name (the
        generic ones have the same names in every TTT2 moveset)."""
        if i >= ALIAS:
            return i
        name = self.r.move_name(i)
        if name in self.made:
            return self.made[name]
        if name not in self.c.dn:
            raise ValueError('the transformation needs a move the donor does not have: ' + name)
        return self.c.dn[name]

    def requirements(self, i):
        return TS.write(self.c.T, 'requirements', [dict(condition=a, param=b) for a, b in TS.reqs(self.r.tables, i)]
                        + [dict(condition=TS.TT_END, param=0)])

    def cancel(self, row):
        c = self.c
        if row['direction'] == M.GROUP:
            raise ValueError('the transformation has a cancel group this copy does not know')
        value = self.r.tables['cancel_extras'][row['extradata']]['value']
        if value not in c.extra_index:
            c.extra_index[value] = c.add('cancel_extras', dict(value=value))
        return dict(row, req=self.requirements(row['req']), extradata=c.extra_index[value],
                    move_id=self.target(row['move_id']))

    def hits(self, i):
        """A move's hit list with its reactions (entry 0, the list of a move that hits nobody, stays entry 0)."""
        return i and TS.write(self.c.T, 'hit_conditions', [
            dict(h, req=self.requirements(h['req']), reactions=self.reaction(h['reactions']))
            for h in TS.hits(self.r.tables, i)])

    def reaction(self, i):
        if i is None:
            return None
        src = self.r.tables['reactions'][i]
        return self.c.add('reactions', dict(
            src, **{n: self.pushback(src[n]) for n in PUSHBACKS}, **{n: self.target(src[n]) for n in REACTION_MOVES}))

    def pushback(self, i):
        if i is None or i in self.pushbacks:
            return self.pushbacks.get(i)
        c, t = self.c, self.r.tables
        src = t['pushbacks'][i]
        first = len(c.T['pushback_extras'])
        c.T['pushback_extras'] += [dict(x) for x in
                                   t['pushback_extras'][src['extradata']:src['extradata'] + src['loops']]]
        self.pushbacks[i] = c.add('pushbacks', dict(src, extradata=first))
        return self.pushbacks[i]

    # --- the way in
    def enter(self):
        """The hub's row for entry kind KIND, last before its end row (each of its rows asks for one kind)."""
        c, r = self.c, self.r.tables
        rows = [x for x in TS.cancels(r, r['moves'][self.source[HUB]]['cancel'])
                if (ENTRY_KIND, KIND) in TS.reqs(r, x['req'])]
        if len(rows) != 1 or self.target(rows[0]['move_id']) != self.made[IN]:
            raise ValueError('the transformation\'s way in is not the known one')
        hub = c.T['moves'][c.dn[HUB]]
        own = list(TS.cancels(c.T, hub['cancel']))
        hub['cancel'] = TS.write(c.T, 'cancels', [dict(x) for x in own[:-1]] + [self.cancel(rows[0]), dict(own[-1])])
