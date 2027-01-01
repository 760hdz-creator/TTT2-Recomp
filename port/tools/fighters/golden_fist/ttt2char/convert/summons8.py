"""A Tekken 8 fighter's summoned weapons and the points its moves hit from (Miary Zo's staffs, tail, horn and snakes;
every Tekken 8 fighter's hit boxes placed from its ground origin), the TTT2 side of what the runtime already poses
for Tekken 7 fighters (title/roster.cpp, weapons; convert/weapons.py):

* SUMMONS. Tekken 8 shows and hides an object of the fighter's with one property, SHOW_PROP: its value one bit (the
  object), value2 1 show / 0 hide, value3 the fade in frames; extra properties at a frame and end properties (hide as
  the move ends). Bit 1 << n is summon n of the fighter's weapons (Miary Zo: 1 the left staff, 2 the right one, 4 the
  tail, 8 the horn, 16 the snakes' point); prepare() rewrites each row into the Tekken 8 summon / dismiss ids the
  converter already turns into TTT2's (moveset.SUMMON_PROPS: 0x822E / 0x822F n, which the runtime reads, the end
  properties through PROP_OVERRIDE), value n. Bits past MAX_SUMMON (her Rage Art's cinematic objects) are left as
  they are (dropped: no TTT2 meaning).
* ROOT POINTS. A Tekken 8 hit box names two points (loc, loc2) with offsets a, b (mm); code ROOT_CODE is the
  fighter's ground origin, the offsets in its frame (x left, y up, z forward): the generic moves every fighter has
  hit from (125, 125) a (-100, 1000, 750) b (-100, 1000, 300) (1 m high, 0.3 .. 0.75 m ahead), Miary Zo's snake and
  staff sweeps from up to 2.3 m ahead. TTT2 has no such location (moveset.HIT_LOCATION sent it to the held item's
  slot 70, which nothing writes for an added fighter): roots() gives each move hitting from it (its summary's
  two hit boxes) its two first distinct offsets, and the fighter two hit-only weapons under HARA_ROT1 (weapons():
  pairs after the definition's, ROOT_SUMMON: never summoned, so never drawn and never cut at the held reach; the
  runtime writes the points of a weapon not shown into the slots no shown one wrote) whose pairs the clip of each
  such move carries (tekken8/anim.py pair_values: the offset from the ground origin each frame); prepare() writes
  ROOT_CODES into the move's hit box summary in place of the code (the nearest of the two offsets), which the
  weapons' points map to slots ROOT_SLOTS (weapons.points_of). A clip without the pairs (TTT2's own, a generic move's
  donor animation) leaves the points at ROOT_BIND, the generic moves' offsets from a standing fighter.
* THE SUMMARY. TTT2 tests two lines per move, its four hit bytes, with no radius, offsets or frames of their own
  (sub_03C74F50: a point and the other point, or 0, the point's path since the last frame); Tekken 8 gives a move up
  to eight hit boxes, and motbin.read keeps boxes 0 and 1 (Tekken 7's summary, the id maps' evidence). prepare(place)
  keeps box 0 and box 1 unless that one is empty or on box 0's TTT2 line (the same points: their offsets are lost; or
  two points TTT2 has one place for, a toe on its foot's bone: moveset.HIT_POINT8): then the first later box on
  another line (summary). Miary Zo's u/f+3 highs had the tail's lead twice, (121, 0) and (121, 0) with offsets, and
  missed the head their (121, 125) and (121, 33) reach; her b+1,4 the foot's path twice, its toe's on the foot.
  A definition's TEKKEN8['wide_root_boxes']: a later box round the ground origin with a radius takes box 1's place when
  box 0 has none (Victor's IAI.d+2: boxes 0 and 1 his fist with no reach, box 2 the real column 1.1 m ahead of him).
* MASKS. Victor shows and hides with two properties at once, MASK_SHOW and MASK_HIDE, value a mask over his objects
  (bit n: object n; a definition's SUMMON_MASKS). prepare() rewrites each such row into one SUMMON / DISMISS row per
  bit its WEAPONS know, on a copy of the move's property list at the table's end (the other bits' objects are in no
  mesh, or his Rage Art's: dropped).
* JOINT POINTS. A definition's HIT_JOINTS {code: (Tekken 8 joint, the body code at the joint or None)}: hit codes read
  in a joint's frame with offsets (mm, the PSKS frame). The offset its weapon's point has (WEAPONS' 'points' as
  {'offset': ...}) hits from the weapon's slot; an end with no offset hits from the body code; any other offset is a
  point of its own: prepare() makes it a root point whose pair follows the joint through the clip (a spot
  (JOINT_SPOT, joint, offset, delta): tekken8/anim.py pair_values). A sphere (both ends one point, a radius; or a thick
  line from the joint shorter than two radii: the sphere round its far end) has no TTT2 form: a line of its radius from
  the point forward, the second box's forward and up, from the body code (all inside Tekken 8's box: the body code
  sits at the joint).
* FAR BOXES (every Tekken 8 fighter; a definition's TEKKEN8['far_boxes'] False leaves them out). Tekken 8 gives a
  chain, a blade of light or a shockwave its reach with a later box (2 and on): a limb's point with an offset (d+1,1's
  gold chain, 1.5 m along his left forearm) or a line ahead of his ground origin (u/f+2's Radiant Blade, 0.2 to
  2.6 m); many plain punches and kicks have a zone there too, 200 to 400 mm under the fist (it catches a crouching or
  low flying opponent, and reaches no further). The summary above keeps boxes 0 and 1, the arm only, so such a move
  missed what its picture hits (Angel Jin's chains reached less far than Tekken 8's and dropped in combos).
  far_boxes() gives those moves the far box's line in place of one of their two: which one, and whether it is worth it,
  is measured on the pose of each active frame (farlines.py: nothing may come out shorter). Its ends are root points:
  at the limb's joint (LIMB_JOINTS) with the offset, or ahead of him, in the frames the box is active ('windows'), at
  the limb outside them. A move the definition chose joint or root points for (PREFABS hit points,
  HIT_JOINTS) keeps those.
  THICK ones: TTT2's lines have no thickness, so the chain's line (Tekken 8: 150 mm round it) passed a hand's breadth
  over an opponent doubled over by d+1 (every time over a short one). Such a move hits along two lines, the box's
  lower and upper edge (thick_lines), from four root points: the two spare places of a fighter without weapons.
  TEKKEN8['far_lower'] {'key:..': mm}: the lower edge of that move's clip hangs lower still, for a TTT2 opponent who
  bends lower than Tekken 8's. A high stays one: TTT2 asks the opponent's stance, not the line's height.

Written for this project from the files themselves (no third-party code).
"""
import re
import collections

import numpy as np

from ..tekken8 import motbin
from . import farlines

SHOW_PROP = 0x8410                  # Tekken 8: show / hide an object of the fighter's (value bit, value2 1 / 0)
MASK_SHOW, MASK_HIDE = 0x83a6, 0x83a7   # Tekken 8: show / hide a mask of the fighter's objects (Victor; value: bit n)
SUMMON, DISMISS = 0x8317, 0x8318    # the Tekken 8 summon ids moveset.SUMMON_PROPS converts (unused by Tekken 8 itself)
MAX_SUMMON = 4                      # bits 1 .. 16: summons 0 .. 4 (16 is the runtime's "dismiss all" as a value of
                                    # 0x822F, so no summon may be 16)
PROP_TABLES = ('extra_move_properties', 'move_begin_props', 'move_end_props')
VAR_TEST, VAR_SET = 332, 0x8092     # Tekken 8: a variable's test (332 + k, == param), its set (0x8092 + 3 k)
SLOT_TEST, SLOT_SET = 507, 0x815a   # Tekken 8's flag slots (moveset.FLAG8)
ROOT_CODE = 125                     # Tekken 8's hit location of the fighter's ground origin
JOINT_SPOT = 'joint'                # a root point's offset that is a joint's point: (JOINT_SPOT, joint, (x, y, z), delta)
SPHERE_RADIUS = 100                 # mm: a box on one point counts as a sphere from this radius
HAND_LINE = 200                     # mm: an end this near its joint's origin hits from the body code at the joint
AT_JOINT = 'joint'                  # HIT_JOINTS' body code for a joint that leaves the hand (Clive's R_Have, up to 3 m off
                                    # it in 18 moves: a shot's place): such an end hits from a root point following it
ROOT_CODES = (0xFA, 0xFB)           # the codes its two offsets get in the summary (no Tekken 8 hit box uses > 191)
ROOT_SLOTS = (2, 3)                 # their points' slots (TTT2 locations 72, 73)
MORE_CODES = (0xFC, 0xFD)           # two more for the thick far boxes (THICK above; root_codes)
MORE_SLOTS = (0, 1)                 # (TTT2 locations 70, 71: a weapon's points in a fighter with one)
ROOT_SUMMON = 63                    # never summoned (runtime: summon numbers < 64)
ROOT_PARENT = 'HARA_ROT1'
# where the root points sit without their pairs: the generic moves' offsets (every Tekken 8 fighter's #7xx moves) from
# a fighter's ground origin, as model-space positions of the bind (mm)
ROOT_BIND = (np.array([-100.0, 1000.0, 750.0]), np.array([-100.0, 1000.0, 300.0])) * 2     # (the second pair as the first)
MAX_PAIRS = 20                      # runtime: weapon bones OPT 800 .. 819 are posed by pairs
# Tekken 8 limb points TTT2 has no place for, made the points of TTT2's (moveset.HIT_POINT8 takes them): 138 / 139 the
# right / left arm's far point (paired with 9 / 37 and 13 / 39 in every fighter: the fists' front points, as 37 -> 40),
# 22 a head point (paired with the hips, the chest and the head: ATAMA)
HIT_POINTS = {138: 40, 139: 39, 22: 5}


def _table(k, name):
    """Tekken 8 moveset k's table `name` ([] when it has none)."""
    t = getattr(k, 'tables', None)
    return t.get(name, []) if isinstance(t, dict) else []


def line(h, place, roots=True):
    """The TTT2 line of Tekken 8 hit box h: (its point, its other point or 0), a point place(code) or at the ground
    origin ('origin', offset); None for a box on no point, or at the ground origin without root points (roots)."""
    if not h.loc and not h.loc2:
        return None
    ends = []
    for loc, off in ((h.loc, h.a), (h.loc2, h.b)):
        if loc == ROOT_CODE:
            if not roots:
                return None
            ends.append(('origin', tuple(float(x) for x in off)))
        else:
            ends.append(place(loc) if loc else 0)
    return tuple(ends)


def summary(boxes, place, roots=True, wide_roots=False):
    """The two of a Tekken 8 move's hit boxes its TTT2 summary takes: box 0, and box 1 unless that one is empty or on
    box 0's line (line(..., place, roots); a line is the same both ways round, and one point of it is on it), else
    the first later box on another line (none: box 1). wide_roots: a later box on the ground origin with a radius
    goes before box 1 when box 0 has no radius and is not on the ground origin itself."""
    first = line(boxes[0], place, roots)
    same = {first, first[::-1] if first and 0 not in first else first}

    def other(h):
        x = line(h, place, roots)
        return x is not None and x not in same and not (first and x[0] == x[1] and x[0] in first)
    if wide_roots and boxes[0].loc != ROOT_CODE and not boxes[0].radius:
        wide = next((h for h in boxes[1:] if h.loc == ROOT_CODE == h.loc2 and h.radius and other(h)), None)
        if wide is not None:
            return boxes[0], wide
    if other(boxes[1]):
        return boxes[0], boxes[1]
    return boxes[0], next((h for h in boxes[2:] if other(h)), boxes[1])


def _boxes(mv):
    """A Tekken 8 move's two summary hit boxes (prepare's summary, else boxes 0 and 1)."""
    return mv.get('summary') or mv['hitboxes'][:2]


def far_on(d):
    """Whether definition d's moves hit from their far boxes too (FAR BOXES): yes, unless it says no."""
    return bool(getattr(d, 'TEKKEN8', {}).get('far_boxes', True))


def root_codes(d):
    """((code, slot), ..) of definition d's root points: two, or four for the thick far boxes (FAR BOXES) of one
    whose weapons (WEAPONS) leave their places free."""
    out = tuple(zip(ROOT_CODES, ROOT_SLOTS))
    if not far_on(d):
        return out
    taken = {spec[1] for w in getattr(d, 'WEAPONS', []) for spec in w.get('points', {}).values()
             if isinstance(spec, tuple)}
    return out if taken & set(MORE_SLOTS) else out + tuple(zip(MORE_CODES, MORE_SLOTS))


def _offsets(mv):
    """The distinct offsets (mm) of a Tekken 8 move's summary hit boxes' points at the ground origin, in order (or the
    spots of a move prepare() gave joint points: joint_spots)."""
    if 'spots' in mv:
        return list(dict.fromkeys(x for x in mv['spots'] if isinstance(x, tuple)))
    out = []
    for h in _boxes(mv):
        for loc, off in ((h.loc, h.a), (h.loc2, h.b)):
            if loc == ROOT_CODE:
                o = tuple(float(x) for x in off)
                if o not in out:
                    out.append(o)
    return out


def uses_roots(k):
    """Whether a move of Tekken 8 moveset k hits from the ground origin (its summary hit boxes)."""
    return any(_offsets(mv) for mv in _table(k, 'moves'))


def roots(k, codes=ROOT_CODES):
    """RootPoints {clip key: [offset A, offset B?]} of the clips of Tekken 8 moveset k's moves (its banks attached)
    hitting from the ground origin: their first two distinct offsets (as many as `codes`, the fighter's root points'
    codes: root_codes); a clip two such moves play with other offsets
    keeps the first's (.conflicts counts the others, whose codes take the nearest of those), a move whose summary
    took a later box counting after the others (its clip's points stay where boxes 0 and 1 put them: Miary Zo's u+3
    follow-ups, an area 0.6 m up, after the box from the floor up in front of her); .moves {move: its clip key}."""
    out = RootPoints(codes)
    for i, mv in sorted(enumerate(_table(k, 'moves')), key=lambda x: 'summary' in x[1]):
        off = _offsets(mv)[:len(codes)]
        if not off:
            continue
        key = k.anim_ref(i)[0]
        if key is None:
            continue
        if key in out and out[key] != off:
            out.conflicts[key] += 1             # (its codes still take the clip's nearest points: prepare)
        else:
            out[key] = off
        out.moves[i] = key
    return out


class RootPoints(dict):
    def __init__(self, codes=ROOT_CODES):
        super().__init__()
        self.codes = tuple(codes)       # the codes of the fighter's root points (root_codes)
        self.moves = {}                 # move index -> its clip key
        self.conflicts = collections.Counter()


def weapons(d, k=None):
    """A Tekken 8 fighter's weapons: its definition's WEAPONS, then (k: its Tekken 8 moveset) the two root points'
    hit-only weapons when its moves hit from the ground origin (roots)."""
    out = [dict(w) for w in getattr(d, 'WEAPONS', [])]
    if k is None or not uses_roots(k):
        return out
    first = max([w[key] for w in out for key in ('pair', 'channels') if w.get(key) is not None] + [-1]) + 1
    codes = root_codes(d)
    if first + len(codes) > MAX_PAIRS:
        raise ValueError('no animation pairs left for the root points (%d used of %d)' % (first, MAX_PAIRS))
    for r, (code, slot) in enumerate(codes):
        out.append(dict(bone='root_%s' % 'abcd'[r], parent=ROOT_PARENT, pair=first + r, summon=ROOT_SUMMON, root=r,
                        points={code: ('origin', slot)}))
    return out


def split_rows(k, d, stats):
    """Definition d's SUMMON_ROWS, {a Tekken 8 property: {its value: ((summon, True to show / False to hide), ..)}}: the
    rows of a fighter whose objects have properties of their own (Kunimitsu, Leroy) -> SUMMON / DISMISS rows, as
    split_masks does."""
    split_masks(k, d, stats, d.SUMMON_ROWS)


def split_masks(k, d, stats, named=None):
    """Definition d's SUMMON_MASKS: the MASK_SHOW / MASK_HIDE rows of Tekken 8 moveset k's moves -> a SUMMON / DISMISS
    row per bit its WEAPONS summon, in copies of the moves' property lists (the tables' ends: other lists stay)."""
    known = {w['summon'] for w in getattr(d, 'WEAPONS', []) if w.get('summon') is not None}
    ends = {'extraprops': ('extra_move_properties', lambda r: r['id'] == 0 and r['frame'] == 0),
            'begin_props': ('move_begin_props', lambda r: r['id'] == motbin.END_REQ),
            'end_props': ('move_end_props', lambda r: r['id'] == motbin.END_REQ)}
    for field, (table, end) in ends.items():
        made = {}
        for mv in _table(k, 'moves'):
            start = mv.get(field)
            if start is None:
                continue
            if start not in made:
                rows = [r for _, r in k.iter_list(table, start, end)]
                if any(r['id'] in (named or (MASK_SHOW, MASK_HIDE)) for r in rows):
                    out = []
                    for r in rows:
                        if r['id'] not in (named or (MASK_SHOW, MASK_HIDE)):
                            out.append(r)
                            continue
                        if named:
                            to = named[r['id']].get(r['value'], ())
                            stats['%#x rows of values no weapon takes' % r['id']] += not to
                            out += [dict(r, id=SUMMON if show else DISMISS, value=n) for n, show in to]
                            continue
                        bits = [n for n in range(32) if r['value'] >> n & 1]
                        stats['%#x rows\' bits no weapon takes' % r['id']] += sum(n not in known for n in bits)
                        out += [dict(r, id=SUMMON if r['id'] == MASK_SHOW else DISMISS, value=n)
                                for n in bits if n in known]
                    made[start] = len(k.tables[table])
                    k.tables[table] += out
                    stats['property lists with masks made summons / dismissals (%s)' % table] += 1
                else:
                    made[start] = start
            mv[field] = made[start]


HOLD_MOVED = 2.0                    # cm: a holding joint this far from its rest place holds its object (every fighter's
                                    # two generic clips near move 370 move it 1.4 cm with nothing in the hand)
HOLD_SOON = 3                       # a hold from a move's first frames starts with the move (a move entered later too)


def hold_rows(k, d, clip, stats):
    """Definition d's HELD_SUMMONS {a Tekken 8 holding joint: summon}: an item Tekken 8 hangs on the joint (Nina's guns
    on L_Have and R_Have; her moves have no row that shows them) is out while the
    fighter's clip keeps the joint off its rest place in the hand: her gun clips move it 3.4 cm along the hand from the
    frame she draws to the frame she puts the gun back (frames 2 to 80 of 86), her other clips 1.4 cm at most. Each
    move of such a clip gets a SUMMON row at the frame the hold begins, a DISMISS row at the frame it ends, and a
    DISMISS as the move ends (a move left early). clip: key -> the fighter's own animation (panm.Animation).
    A definition's HELD_MOVES (a pattern of move names) keeps it to those moves: Jack-8's clips move R_Have in moves
    without his railgun too (his fist flies off with it), so his and Kuma's items are for their intros and win poses."""
    held = getattr(d, 'HELD_SUMMONS', None)
    only = getattr(d, 'HELD_MOVES', None)
    if not held or clip is None:
        return
    tracks = {}
    for i in range(len(_table(k, 'moves'))):
        key, bank = k.anim_ref(i)
        if bank == 'own' and key not in tracks:
            joints = clip(key).joints()
            tracks[key] = {j: np.asarray(joints[j].translation, np.float64) for j in held if j in joints}
    holds = {}                                  # clip key -> [(summon, first frame, last frame, the clip's frames)]
    for j, n in held.items():
        first = collections.Counter(tuple(np.round(t[j][0], 1)) for t in tracks.values() if j in t and len(t[j]))
        if not first:
            continue
        rest = np.array(first.most_common(1)[0][0])
        for key, t in tracks.items():
            if j not in t:
                continue
            off = np.abs(t[j] - rest).max(1) > HOLD_MOVED
            edges = np.flatnonzero(np.diff(np.concatenate([[False], off, [False]]).astype(int)))
            holds.setdefault(key, []).extend((n, int(a), int(b) - 1, len(off)) for a, b in zip(edges[::2], edges[1::2]))
    ends = {'extraprops': ('extra_move_properties', lambda r: r['id'] == 0 and r['frame'] == 0),
            'end_props': ('move_end_props', lambda r: r['id'] == motbin.END_REQ)}
    last = {field: next((r for r in _table(k, table) if end(r)), None) for field, (table, end) in ends.items()}
    made = {}
    for i, mv in enumerate(_table(k, 'moves')):
        key, bank = k.anim_ref(i)
        if bank != 'own' or not holds.get(key) or None in last.values():
            continue
        if only and not re.search(only, k.move_name(i) or ''):
            continue
        skip = k.anim_skip(i)
        rows = {'extraprops': [], 'end_props': []}
        for n, a, b, frames in holds[key]:
            at = a + 1 - skip                   # (the move's frame f shows the clip's frame f - 1 + skip)
            rows['extraprops'].append(dict(last['extraprops'], frame=0x8001 if at <= HOLD_SOON else at, id=SUMMON, value=n))
            if b < frames - 2 and b + 2 - skip > 0:
                rows['extraprops'].append(dict(last['extraprops'], frame=b + 2 - skip, id=DISMISS, value=n))
            if not any(r['value'] == n for r in rows['end_props']):
                rows['end_props'].append(dict(last['end_props'], id=DISMISS, value=n))
        for field, (table, end) in ends.items():
            start = mv.get(field)
            new = tuple(tuple(sorted(r.items())) for r in rows[field])
            if (field, start, new) not in made:
                have = [r for _, r in k.iter_list(table, start, end)] if start is not None else [last[field]]
                made[field, start, new] = len(k.tables[table])
                k.tables[table] += have[:-1] + rows[field] + have[-1:]
            mv[field] = made[field, start, new]
        stats['moves whose clip holds an item: shown while it does (HELD_SUMMONS)'] += 1


def vars_as_slots(k, d, stats):
    """Definition d's TEKKEN8['var_slots'] {Tekken 8 variable: (flag slot, moves it lasts)}: requirement rows naming the
    variable name the flag slot (which moveset.FLAG8 keeps from move to move): Victor's 2,2 takes the last 2 pressed in
    it in variable 3, which its next move, the automatic third hit, tests. (Its end property's clear is not converted:
    the slot's lifetime ends it.)"""
    for var, (slot, life) in getattr(d, 'TEKKEN8', {}).get('var_slots', {}).items():
        for i, r in enumerate(k.tables['requirements']):
            if r['condition'] == VAR_TEST + var:
                k.tables['requirements'][i] = dict(r, condition=SLOT_TEST, param=slot, param2=r['param'])
                stats['Tekken 8 variable tests made flag slot tests'] += 1
            elif r['condition'] == VAR_SET + 3 * var:
                k.tables['requirements'][i] = dict(r, condition=SLOT_SET, param=slot, param2=life, param3=r['param'])
                stats['Tekken 8 variable sets made flag slot sets'] += 1


def spot_joints(k, d):
    """The Tekken 8 joints the root points of moveset k's moves follow (prepare made them): the clips' forward
    kinematics need them (tekken8/anim.py Converter's spots)."""
    out = {j for j, _ in getattr(d, 'HIT_JOINTS', {}).values()}

    def walk(spot):
        if isinstance(spot, tuple) and spot and spot[0] == 'windows':
            for _, _, s in spot[1]:
                walk(s)
        elif isinstance(spot, tuple) and spot and spot[0] == JOINT_SPOT:
            out.add(spot[1])
    for mv in _table(k, 'moves'):
        for spot in mv.get('spots') or ():
            walk(spot)
    return sorted(out)


def standard_offsets(d):
    """{hit code: the offset (mm) of its weapon's point} of definition d's WEAPONS' points in the 'offset' form."""
    out = {}
    for w in getattr(d, 'WEAPONS', []):
        for code, spec in w.get('points', {}).items():
            where = spec[0] if isinstance(spec, tuple) else spec
            if isinstance(where, dict) and 'offset' in where:
                out[code] = tuple(float(x) for x in where['offset'])
    return out


def joint_spots(boxes, joints, standard, every=()):
    """What each end of a move's two summary hit boxes hits from, by the definition's HIT_JOINTS `joints`: [(a code,
    or a root offset / joint spot)] x 4 (see the module's notes), or None when no end is a joint point's. every: all
    the move's boxes (a sphere's radius: the largest of its spot's, its boxes grow over the window)."""
    def plain(off):
        return tuple(float(x) for x in off)

    def centre(h):                                      # the point a box is a ball round (None: it is a line)
        if h.loc != h.loc2:
            return None
        at, to = plain(h.a), plain(h.b)
        if at == to:
            return at
        # a thick line from the joint, shorter than its round ends: the ball round its far end, the end cap that
        # reaches out (Victor's b+2, his flashlight's box: the joint at his hand, the cap 0.18 m past it; from the
        # joint his line stopped that much short of Tekken 8's reach, and never met an opponent)
        if not any(at) or not any(to):
            far = to if not any(at) else at
            return far if float(np.linalg.norm(far)) <= 2 * h.radius else None
        return None
    radius = {}
    for h in tuple(boxes) + tuple(every):
        if h.loc in joints and centre(h) is not None and h.radius >= SPHERE_RADIUS:
            radius[h.loc, centre(h)] = max(radius.get((h.loc, centre(h)), 0.0), float(h.radius))
    out, odd = [], False
    for b, h in enumerate(boxes):
        ball = centre(h)
        sphere = radius.get((h.loc, ball)) if ball is not None else None
        for e, (loc, off) in enumerate(((h.loc, h.a), (h.loc2, h.b))):
            off = plain(off)
            if loc == ROOT_CODE:
                out.append(off)
                continue
            if loc not in joints:
                out.append(loc)
                continue
            joint, body = joints[loc]
            if body == AT_JOINT and e == 1 and sphere:
                out.append((JOINT_SPOT, joint, ball, (0.0, 0.0, 0.0)))
                odd = True
            elif sphere and e == 0:
                r = sphere * (1.0 if b == 0 else 0.7)
                out.append((JOINT_SPOT, joint, ball, (0.0, 0.0 if b == 0 else r, r)))
                odd = True
            elif body == AT_JOINT and float(np.linalg.norm(off)) <= HAND_LINE:
                out.append((JOINT_SPOT, joint, off, (0.0, 0.0, 0.0)))
                odd = True
            elif sphere or (body is not None and float(np.linalg.norm(off)) <= HAND_LINE):
                out.append(body if body is not None else loc)
                odd = True
            elif off == standard.get(loc):
                out.append(loc)
            else:
                out.append((JOINT_SPOT, joint, off, (0.0, 0.0, 0.0)))
                odd = True
    return out if odd else None


# --- far boxes (FAR BOXES above) ---
# the Tekken 8 joint of a limb's hit code (its offsets are in that joint's frame: d+1,1's chain, (12, 13) with
# (1500, 0, 0), runs on from the forearm's axis through the fist, 2.05 m ahead of him as it hits)
LIMB_JOINTS = {3: 'Hip', 8: 'R_LowerArm', 9: 'R_Hand', 12: 'L_LowerArm', 13: 'L_Hand', 15: 'R_LowerLeg', 16: 'R_Foot',
               18: 'L_LowerLeg', 19: 'L_Foot', 36: 'R_Hand', 37: 'R_Hand', 38: 'L_Hand', 39: 'L_Hand', 46: 'L_Foot',
               47: 'R_Foot'}
FAR = 300                           # mm: an offset from which a box reaches past the body part it names


def _plain(off):
    return tuple(float(x) for x in off)


def _length(off):
    return float(np.linalg.norm(off))


def is_far(h):
    """Whether hit box h reaches past the body: from the ground origin, or a limb's point FAR or more away from it."""
    if ROOT_CODE in (h.loc, h.loc2):
        return True
    return any(loc in LIMB_JOINTS and _length(off) >= FAR for loc, off in ((h.loc, h.a), (h.loc2, h.b)))


def far_ends(h, d=None):
    """The two ends of far box h as a TTT2 line: [(x, y, z) from the ground origin, a joint's spot, or a hit code that
    is there already: a weapon's point, a part of the body without an offset of its own] x 2; a thick box (its radius
    SPHERE_RADIUS or more) to its round ends: TTT2's lines have no thickness. d: the definition, whose HIT_JOINTS say
    which joint a weapon's code follows (as joint_spots reads them)."""
    r = float(h.radius) if h.radius >= SPHERE_RADIUS else 0.0
    joints, standard = getattr(d, 'HIT_JOINTS', {}), standard_offsets(d)

    def end(loc, off):
        off = _plain(off)
        if loc == ROOT_CODE:
            return off
        if loc in joints:
            joint, body = joints[loc]
            if off == standard.get(loc):
                return loc
            if body not in (None, AT_JOINT) and _length(off) <= HAND_LINE:
                return body
            return (JOINT_SPOT, joint, off, (0.0, 0.0, 0.0))
        if loc not in LIMB_JOINTS:
            return loc
        if _length(off) >= FAR and r:                       # (the cap past the far end, along the box)
            off = tuple(x * (1 + r / _length(off)) for x in off)
        return (JOINT_SPOT, LIMB_JOINTS[loc], off, (0.0, 0.0, 0.0))
    a = end(h.loc, h.a)
    b = end(h.loc2, h.b) if h.loc2 else a
    if r and not h.loc2 and isinstance(a[0] if isinstance(a, tuple) else None, str) and _length(h.a) >= FAR:    # (a ball:
                                                                                                   # the line across it)
        b = (JOINT_SPOT, a[1], tuple(x * (1 - r / _length(h.a)) for x in _plain(h.a)), a[3])
    if r and h.loc == ROOT_CODE and h.loc2 in (0, ROOT_CODE):   # (across it, as prefabs8.thick_roots)
        side, up = (a[0] + b[0]) / 2, (a[1] + b[1]) / 2
        return [(side, up, min(a[2], b[2]) - r), (side, up, max(a[2], b[2]) + r)]
    return [a, b]


def thick_lines(h, lower=0.0):
    """The lower and the upper edge of thick far box h (its radius SPHERE_RADIUS or more) as two TTT2 lines, [lower
    near end, far end, upper near end, far end], each end moved along the box to its round end; None for a thin box
    and for a ball (one point, or shorter than its radius: far_ends' line across it). A chain's lines start at the
    forearm's joint, whose own line they take the place of. lower: the lower edge hangs that many mm further down."""
    r = float(h.radius)
    if r < SPHERE_RADIUS or not h.loc2:
        return None
    if h.loc == ROOT_CODE == h.loc2:
        a, b = sorted((np.asarray(_plain(h.a)), np.asarray(_plain(h.b))), key=lambda x: x[2])
        length = float(np.linalg.norm(b - a))
        if length < r:
            return None
        along = (b - a) / length * r
        return [tuple(float(x) for x in end + (0.0, up, 0.0)) for up in (-r - lower, r) for end in (a - along, b + along)]
    far = next(((loc, _plain(off)) for loc, off in ((h.loc, h.a), (h.loc2, h.b))
                if loc in LIMB_JOINTS and _length(off) >= FAR), None)
    if far is None or ROOT_CODE in (h.loc, h.loc2) or _length(far[1]) < r:
        return None
    joint, off = LIMB_JOINTS[far[0]], far[1]
    end = tuple(x * (1 + r / _length(off)) for x in off)
    return [(JOINT_SPOT, joint, at, (0.0, up, 0.0)) for up in (-r - lower, r) for at in ((0.0, 0.0, 0.0), end)]


def _reach(h):
    """How far box h reaches, then how low (of two as far, the lower one meets a falling opponent)."""
    ends = [off if loc == ROOT_CODE else (0.0, 0.0, _length(off)) for loc, off in ((h.loc, h.a), (h.loc2, h.b))]
    return round(max(e[2] for e in ends) + h.radius), -round(sum(e[1] for e in ends))


def far_line(boxes, window, d=None):
    """The far boxes of a move's `boxes` (its frames `window` (first, last)) as one TTT2 line, or None: its two ends,
    each a root point or ('windows', ((first clip frame, end, root point), ..)) when the boxes are not all active
    through the window. Of boxes active together the one reaching furthest. Clip frame f - 1 is the move's frame f;
    a window lasts one more, until the next begins. An end that is a hit code (far_ends) is it throughout."""
    far = [h for h in boxes if is_far(h)]
    if not far:
        return None
    first, last = window
    by_frame = {}
    for f in range(first, last + 1):
        here = [h for h in far if h.first <= f <= h.last]
        if here:
            by_frame[f] = max(here, key=_reach)
    if not by_frame:
        return None
    whole = set(by_frame) == set(range(first, last + 1))
    ends = {h: far_ends(h, d) for h in set(by_frame.values())}
    if whole and len({tuple(e) for e in ends.values()}) == 1:
        return list(next(iter(ends.values())))
    slices = []
    for f, h in sorted(by_frame.items()):
        if slices and slices[-1][1] == f - 1 and slices[-1][2] == h:
            slices[-1][1] = f
        else:
            slices.append([f - 1, f, h])
    stops = [s[0] for s in slices[1:]] + [1 << 20]
    slices = [(a, min(b + 1, stop), h) for (a, b, h), stop in zip(slices, stops)]
    rest = next((LIMB_JOINTS[h.loc] for h in boxes if h.loc in LIMB_JOINTS), 'Hip')
    out = []
    for e in range(2):
        code = next((ends[h][e] for _, _, h in slices if isinstance(ends[h][e], int)), None)
        if code is not None:
            out.append(code)
            continue
        at, rows = 0, []
        for a, b, h in slices:
            if a > at:
                rows.append((at, a, (JOINT_SPOT, rest, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0))))
            rows.append((a, b, ends[h][e]))
            at = b
        rows.append((at, 1 << 20, (JOINT_SPOT, rest, (0.0, 0.0, 0.0), (0.0, 0.0, 0.0))))
        out.append(('windows', tuple(rows)))
    return out


def _posed(d, place):
    """(loc, offset or None: the code's own) -> the point as farlines.Poses takes it: a weapon's code its joint's, the
    others the TTT2 code they become; 0 for none."""
    joints, standard = getattr(d, 'HIT_JOINTS', {}), standard_offsets(d)

    def end(loc, off=None):
        if loc in joints:
            return (JOINT_SPOT, joints[loc][0], _plain(standard.get(loc, (0, 0, 0)) if off is None else off), (0.0,) * 3)
        return place(loc) if loc else 0
    return end


def _old_lines(mv, end):
    """A move's two lines without its far box: [(point, its other point or 0)] x 2 (end: _posed)."""
    if mv.get('spots'):
        ends = [end(x) for x in mv['spots']]
        return [tuple(ends[n:n + 2]) for n in (0, 2)]
    return [(end(h.loc, h.a), end(h.loc2, h.b)) for h in _boxes(mv)]


def far_boxes(k, d, place, stats, log=print, poses=None):
    """The moves of Tekken 8 moveset k whose summary leaves out a box that reaches past the body hit from it too (FAR
    BOXES above: mv['spots'], mv['far']); for a definition without them (far_on) they are counted only. poses: the
    fighter posed on his clips (farlines.Poses), which say which of the move's two lines gives way to the far one, and
    whether it is worth one (None: the limb's line stays)."""
    on = far_on(d)
    four = len(root_codes(d)) > len(ROOT_CODES)
    posed = _posed(d, place)
    hang = getattr(d, 'TEKKEN8', {}).get('far_lower', {})           # (by clip: the points lie in the clip)
    lower = {k.anim_ref(i)[0]: hang['key:%08x' % mv['name_key']] for i, mv in enumerate(_table(k, 'moves'))
             if 'key:%08x' % mv.get('name_key', 0) in hang} if hang else {}
    if len(lower) != len(hang):
        raise ValueError('TEKKEN8 far_lower: not a move, or two of one clip: %s' % sorted(hang))
    for i, mv in enumerate(_table(k, 'moves')):
        hb = [h for h in mv.get('hitboxes') or () if h.loc or h.loc2]
        if not hb or not mv.get('last_active') or any(isinstance(x, tuple) for x in mv.get('spots') or ()):
            continue                    # (no hit, or points the definition chose)
        if four:
            far = [h for h in hb if is_far(h)]          # (one thick box, all through the move's active frames)
            lines = None
            if len(far) == 1 and far[0].first <= mv['first_active'] and far[0].last >= mv['last_active']:
                lines = thick_lines(far[0], lower.get(k.anim_ref(i)[0], 0.0) if lower else 0.0)
            if lines is not None:
                mv['spots'] = lines
                mv['hitbox'] = bytes([ROOT_CODE] * 4)
                mv['far'] = True
                stats['moves hitting along both edges of a thick far box'] += 1
                continue
        if any(ROOT_CODE in (h.loc, h.loc2) for h in _boxes(mv)):
            continue
        line2 = far_line(hb, (mv['first_active'], mv['last_active']), d)
        if line2 is None:
            continue
        if not on:
            stats['moves whose far reaching box is left out (TEKKEN8 far_boxes)'] += 1
            continue
        choice = None
        if poses is not None:
            window = mv['first_active'], mv['last_active']
            active = [f for f in range(window[0], window[1] + 1)
                      if any(is_far(h) and h.first <= f <= h.last for h in hb)]
            choice = poses.choose(k.anim_ref(i)[0], _old_lines(mv, posed),
                                  tuple(posed(x) if isinstance(x, int) else x for x in line2), window, active,
                                  k.anim_skip(i) if hasattr(k, 'anim_skip') else 0)
            if choice is None:
                stats['moves with a far box on a point not known (the limb\'s line kept)'] += 1
            elif choice.keep is None:
                stats['moves whose far box adds nothing to their two lines'] += 1
                continue
            elif choice.short > farlines.SAME:
                stats['moves reaching less far for their far box'] += 1
        # the limb's own line: two points of the body, else box 0's
        near = [h for h in hb[:2] if not is_far(h)]
        near.sort(key=lambda h: not (h.loc2 and place(h.loc2) != place(h.loc)))
        arm = [near[0].loc, near[0].loc2] if near else [hb[0].loc, 0]
        if choice:
            arm = list(mv['spots'] if 'spots' in mv else mv['hitbox'])[2 * choice.keep:2 * choice.keep + 2]
        mv['spots'] = arm + line2
        mv['hitbox'] = bytes(arm + [x if isinstance(x, int) else ROOT_CODE for x in line2])
        mv['far'] = True
        stats['moves hitting from a far box too (a chain, a blade, a shockwave)'] += 1
# --- end of far boxes ---


def summon_of(bit):
    """The summon number of a SHOW_PROP value (one bit), or None."""
    if bit <= 0 or bit & (bit - 1):
        return None
    n = int(bit).bit_length() - 1
    return n if n <= MAX_SUMMON else None


# --- fades (convert/summonfade.py): a summon or dismissal value carries Tekken 8's fade frames (value3) ---
FADE_SHIFT = 8                      # value = n | frames << FADE_SHIFT (the runtime: frames 0 or 1 at once)
FADE_MAX = 0xFF
SUMMON_MASK = (1 << FADE_SHIFT) - 1  # the summon number's bits of a value


def fade_value(n, frames):
    """The TTT2 summon / dismissal value of summon n fading over `frames` frames (Tekken 8's value3; 0 or 1: at
    once, the value n as before)."""
    frames = min(max(int(frames or 0), 0), FADE_MAX)
    return n | frames << FADE_SHIFT if frames > 1 else n
# --- end of fades ---


def prepare(k, d, log=print, place=None, poses=None, clip=None):
    """Tekken 8 moveset k (motbin.read, its id maps made) made ready for the converter, in place: SHOW_PROP rows
    -> SUMMON / DISMISS n (a definition with summoned weapons), each move's summary hit boxes (place: a hit location
    code -> TTT2's, the converter's hit_location; None keeps boxes 0 and 1) and their codes, those from the ground
    origin -> ROOT_CODES (roots). poses: far_boxes'. -> {clip key: root offsets} (roots) for the animation provider."""
    stats = collections.Counter()
    vars_as_slots(k, d, stats)
    if getattr(d, 'SUMMON_MASKS', False):
        split_masks(k, d, stats)
    if getattr(d, 'SUMMON_ROWS', None):
        split_rows(k, d, stats)
    hold_rows(k, d, clip, stats)                # (a definition's HELD_SUMMONS; clip: key -> its own animation)
    if place is not None:
        at_root = uses_roots(k)                 # (as the model step found it: its root points, or none)
        wide = getattr(d, 'TEKKEN8', {}).get('wide_root_boxes', False)
        for mv in _table(k, 'moves'):
            hb = mv.get('hitboxes') or ()
            if len(hb) < 2:
                continue
            pick = summary(hb, place, at_root, wide)
            if pick[1] is not hb[1]:
                mv['summary'] = pick
                mv['hitbox'] = bytes((pick[0].loc, pick[0].loc2, pick[1].loc, pick[1].loc2))
                stats['moves whose summary takes a later hit box (box 1 empty or on box 0\'s line)'] += 1
        if getattr(d, 'PREFABS', None):       # (the definition's own picks: convert/prefabs8.py)
            from . import prefabs8
            prefabs8.summaries(k, d, stats)
        joints = getattr(d, 'HIT_JOINTS', None)
        if joints:
            standard = standard_offsets(d)
            for mv in _table(k, 'moves'):
                if len(mv.get('hitboxes') or ()) >= 2:
                    spots = joint_spots(_boxes(mv), joints, standard, mv['hitboxes'])
                    if spots:
                        mv['spots'] = spots
                        stats['moves hitting from joint points (root points following a joint, spheres as lines)'] += 1
        if getattr(d, 'PREFABS', None):       # (the definition's own ends win over the joints')
            from . import prefabs8
            prefabs8.named_spots(k, d, stats)
        far_boxes(k, d, place, stats, log, poses)
    if any(w.get('summon') is not None for w in getattr(d, 'WEAPONS', [])):
        for table in PROP_TABLES:
            for row in _table(k, table):
                if row['id'] != SHOW_PROP:
                    continue
                n = summon_of(row['value'])
                if n is None:
                    stats['%s rows left out (bit %d: no summon)' % (hex(SHOW_PROP), row['value'])] += 1
                    continue
                row['id'] = SUMMON if row.get('value2') else DISMISS
                row['value'] = fade_value(n, row.get('value3', 0))
                stats['%s rows made summons / dismissals (%s)' % (hex(SHOW_PROP), table)] += 1
                if row['value'] != n:
                    stats['%s rows fading (%s over %d frames)' % (hex(SHOW_PROP), 'in' if row.get('value2') else 'out',
                                                                  row['value'] >> FADE_SHIFT)] += 1
    if place is not None and getattr(d, 'PREFABS', None):     # (hit points on the hold clips' paths: convert/prefabs8.py)
        from . import prefabs8
        prefabs8.scene_spots(k, d, stats)
        prefabs8.thick_roots(k, stats)
    found = roots(k, [code for code, _ in root_codes(d)])
    if place is not None:                   # (a shared clip's root points frame by frame: convert/prefabs8.py)
        from . import prefabs8
        prefabs8.root_windows(k, found, stats, far_only=not getattr(d, 'PREFABS', None))
    for mv in _table(k, 'moves'):           # (joint points all on body codes: no root points for the rows below to fill)
        if 'spots' in mv and all(isinstance(x, int) for x in mv['spots']):
            mv['hitbox'] = bytes(mv['spots'])
    if len(weapons(d, k)) > len(getattr(d, 'WEAPONS', [])):
        for i, key in found.moves.items():
            mv = k.tables['moves'][i]
            codes = list(mv['hitbox'])
            if 'spots' in mv:                   # (joint points: each end's code or root point)
                for c, spot in enumerate(mv['spots']):
                    if isinstance(spot, tuple):
                        codes[c] = found.codes[found[key].index(spot)] if spot in found[key] else ROOT_CODES[-1]
                    else:
                        codes[c] = spot
                mv['hitbox'] = bytes(codes)
                stats['moves hitting from root points'] += 1
                continue
            # (its clip's root points as offsets; a clip another move fills with joint points has others, or none)
            off = {n: np.asarray(o) for n, o in enumerate(found[key]) if o[0] != JOINT_SPOT}
            hb = _boxes(mv)
            spots = [(hb[0].loc, hb[0].a), (hb[0].loc2, hb[0].b), (hb[1].loc, hb[1].a), (hb[1].loc2, hb[1].b)]
            for c, (loc, at) in enumerate(spots):
                if loc == ROOT_CODE and codes[c] == ROOT_CODE:
                    near = min(off, key=lambda n: np.linalg.norm(np.asarray(at, np.float64) - off[n]), default=-1)
                    codes[c] = found.codes[near] if near >= 0 else ROOT_CODES[-1]
            mv['hitbox'] = bytes(codes)
            stats['moves hitting from root points'] += 1
        if found.conflicts:
            stats['moves hitting from root points another move\'s clip has elsewhere (the nearest taken)'] += sum(
                found.conflicts.values())
    for key, n in sorted(stats.items()):
        log('%s: %d' % (key, n))
    return dict(found)
