"""Which two lines a Tekken 8 move with a far hit box hits along in TTT2 (convert/summons8.py FAR BOXES).

A Tekken 8 move lists up to eight hit boxes, a TTT2 move two lines. The far box's line (a chain, a blade, a zone in
front of or under the fist) takes the place of one of the two the move has without it, and what that one alone reached
is lost: a line (point, 0) is the way its point went since the frame before (Reina's foot in her Sentai 3+4: 440 mm in
one frame), (39, 0) the fist's own 100 mm ahead of the hand. Which one went was a fixed choice until 2026-12-10 (the
limb's two points stayed), and some moves came out 75 to 97 mm shorter than without their far box; for others the far
box only covers the limb the line is on already. Here the fighter is posed on each active frame and the choice measured:

* gain: how far the far line gets from both old lines.
* for each old line kept beside the far one: how much nearer its furthest point is (short), and how far anything the old
  two covered is from what is left (bare). The one with the least of both stays.
* how much further out the far line's end is than the old lines' (further). A far line that reaches further always goes
  in; one that only fills in (Tekken 8's zones 200 to 400 mm under a fist, which catch a crouching or low flying
  opponent) goes in when its gain is WORTH or more and more than what is lost: else the move keeps its two lines.

Points nearer than NEAR to the fighter's hips do not count for either: no opponent stands there.

Points are in TTT2's axes, mm, in the clip's own space, as tekken8/anim.py root_point places them."""
import collections

import numpy as np

WORTH = 60.0                        # mm: a far line nearer than this to the lines there are adds nothing
SAME = 25.0                         # mm: furthest points as far as each other
NEAR = 400.0                        # mm (level) from his hips: inside the two fighters' own room
SAMPLES = 9                         # points looked at along a line

# The Tekken 8 joint of a TTT2 hit code of the body, and how far past it (from the joint before it) its point is: the
# hand's bone is the wrist, its point the fist (82 mm on in game: Clive's 2,1 and his tenth string, whose far lines
# begin at the wrist), 39 / 40 the fist's points ahead of it
BODY = {1: ('Spine1', None, 0), 2: ('Spine2', None, 0), 3: ('Hip', None, 0), 4: ('Head', None, 0),
        7: ('R_UpperArm', None, 0), 8: ('R_LowerArm', None, 0), 9: ('R_Hand', 'R_LowerArm', 82),
        11: ('L_UpperArm', None, 0), 12: ('L_LowerArm', None, 0), 13: ('L_Hand', 'L_LowerArm', 82),
        14: ('R_UpperLeg', None, 0), 15: ('R_LowerLeg', None, 0), 16: ('R_Foot', None, 0),
        17: ('L_UpperLeg', None, 0), 18: ('L_LowerLeg', None, 0), 19: ('L_Foot', None, 0),
        39: ('L_Hand', 'L_LowerArm', 182), 40: ('R_Hand', 'R_LowerArm', 182)}
JOINTS = sorted({j for joint, before, _ in BODY.values() for j in (joint, before) if j})

Choice = collections.namedtuple('Choice', 'keep further gain short bare')   # keep: 0 or 1, None: both stay


def _segment(p, a, b):
    """The distance of points p (n, 3) from the line a -> b."""
    d = b - a
    dd = float(d @ d)
    t = np.clip((p - a) @ d / dd, 0.0, 1.0)[:, None] if dd > 1e-9 else np.zeros((len(p), 1))
    return np.linalg.norm(p - (a + t * d), axis=1)


def _level(points, hip):
    """The points' level distances from the hips."""
    return np.hypot(points[:, 0] - hip[0], points[:, 2] - hip[2])


def _away(points, lines, hip):
    """How far the worst of `points` (those NEAR or more from the hips) is from the nearest of `lines` [(a, b)]."""
    points = points[_level(points, hip) >= NEAR]
    return float(np.min([_segment(points, a, b) for a, b in lines], axis=0).max()) if len(points) else 0.0


def _along(line):
    a, b = line
    return a + np.linspace(0.0, 1.0, SAMPLES)[:, None] * (b - a)


def choose(old, far, hips):
    """Which of a move's two lines stays beside its far one. old: ({frame: (a, b)}, {frame: (a, b)}), a line's end b
    where its point is on that frame; far: {frame: (a, b)} (the frames its box is active); hips: {frame: point}."""
    gain = max(_away(_along(far[f]), [old[0][f], old[1][f]], hips[f]) for f in far)

    def furthest(lines):
        return max(float(_level(np.asarray(line[f]), hips[f]).max()) for line in lines for f in line)
    had = furthest(old)
    further = max(0.0, furthest([far]) - had)
    best = None
    for n, kept in enumerate(old):
        left = {f: [kept[f]] + ([far[f]] if f in far else []) for f in kept}
        bare = max(_away(np.concatenate([_along(line[f]) for line in old]), left[f], hips[f]) for f in left)
        short = max(0.0, had - furthest((kept, far)))
        order = (short if short > SAME else 0.0, round(bare), n)
        if best is None or order < best[0]:
            best = order, Choice(n, further, gain, short, bare)
    choice = best[1]
    return choice if further >= WORTH or gain >= max(WORTH, choice.bare) else choice._replace(keep=None)


class Poses:
    """Where points of the fighter are through his clips. clip: animation key -> the clip (panm.Animation); converter:
    tekken8/anim.py Converter whose skeleton holds JOINTS and the definition's hit joints."""

    def __init__(self, clip, converter):
        self.clip, self.conv, self.poses = clip, converter, {}

    def _pose(self, key):
        if key not in self.poses:
            from ..tekken8 import anim
            from ..ttt2 import animation
            from . import retarget
            c = self.conv
            clip = self.clip(key)
            _, WR, Wp = c.fk(clip)
            world, root, D, yaw, leg, _ = c.pose(clip)
            values = retarget.body_channels(c.cal, world, root, D, yaw, c.leg / leg, c.kind)
            turn = animation.local_rotation(values[:, retarget.TURN], c.kind)
            self.poses[key] = (WR, Wp, Wp[:, c.sub.index[anim.TOP]] @ c.cal.C.T, turn)
        return self.poses[key]

    def frames(self, key):
        return len(self._pose(key)[0])

    def at(self, key, spot, n, skip=0):
        """Point `spot` (a body hit code, an offset from the ground origin, a joint's point, or windows of these) on
        frame n (from 0) of a move playing the clip from its frame `skip`; None for a point that is none of them."""
        WR, Wp, top, turn = self._pose(key)
        if isinstance(spot, tuple) and spot[0] == 'windows':
            spot = next((s for a, b, s in spot[1] if a <= n < b), spot[1][-1][2])
        n = min(max(n + skip, 0), len(WR) - 1)
        idx, C = self.conv.sub.index, self.conv.cal.C
        if isinstance(spot, int):
            joint, before, past = BODY.get(spot, (None, None, 0))
            if joint is None:
                return None
            p = Wp[n, idx[joint]]
            if past:
                way = p - Wp[n, idx[before]]
                p = p + way * (past / float(np.linalg.norm(way)))
            return p @ C.T
        if isinstance(spot[0], str):
            if spot[0] != 'joint' or spot[1] not in idx:
                return None
            j = idx[spot[1]]
            return (Wp[n, j] + WR[n, j] @ np.asarray(spot[2], np.float64)) @ C.T + np.asarray(spot[3], np.float64)
        return top[n] + turn[n] @ np.asarray(spot, np.float64)

    def lines(self, key, ends, first, last, skip=0):
        """{move frame: (a, b)} of the line `ends` (a point, its other point or 0: the way it went since the frame
        before) over the move's active frames (frame f is clip frame f - 1), or None."""
        out = {}
        for f in range(first, last + 1):
            b = self.at(key, ends[0], f - 1, skip)
            a = self.at(key, ends[0], f - 2, skip) if ends[1] == 0 else self.at(key, ends[1], f - 1, skip)
            if a is None or b is None:
                return None
            out[f] = a, b
        return out

    def choose(self, key, old, far, window, active, skip=0):
        """choose() for a move of clip `key`: old: its two lines' ends, far the far line's, window (first, last) its
        active frames, active the ones the far box is active on, skip the
        clip's frames it leaves out (motbin anim_skip). None when a point of theirs is not known."""
        lines = [self.lines(key, ends, *window, skip) for ends in (*old, far)]
        if None in lines:
            return None
        hips = {f: self.at(key, 3, f - 1, skip) for f in lines[0]}
        return choose(lines[:2], {f: lines[2][f] for f in active}, hips)


def poses(sk, target, clip, d):
    """Poses of fighter d (its definition): sk its Tekken 8 skeleton, target bone.read() of its TTT2 one, clip: animation
    key -> panm.Animation."""
    from ..tekken8 import anim
    from . import summons8
    joints = set(JOINTS) | set(summons8.LIMB_JOINTS.values()) | {j for j, _ in getattr(d, 'HIT_JOINTS', {}).values()}
    return Poses(clip, anim.Converter(sk, target, spots=sorted(j for j in joints if j in sk.index)))
