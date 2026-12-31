"""A command list (TTT2's MVLT, `<code>.mvl`: the practice mode's list) made from a fighter's converted moveset, for a
fighter whose game has no command list of its own (Tekken 8's Azazel: autodump.NO_COMMAND_LIST).

The definition's COMMANDS lists what the list shows, in order: a move (named as MOVESET names them: its name, or its
name key 'key:<8 hex digits>' for a Tekken 8 move) with the name we give it, or a plain string, a title line. The
names are the definition's own words; the inputs and the demos are not written anywhere: they are walked out of the
converted moveset's input rows, so a later change of a move's input shows in the list.

    COMMANDS = ['Strikes', ('key:0a1b2c3d', 'Claw'), ('key:4e5f6a7b', 'Claw Combo'), ...]
    (an entry may add options: ('key:...', 'Long Warp', {'distance': 7000}): the demo's distance in mm;
    {'from': 'key:...', 'motion': 'f,n,d,d/f+1'}: the walk starts from that move, which the motion enters, a motion
    the walk cannot make itself (the game's input buffers, a crouch dash, a run): the demo taps it, one frame a
    token, a token 'f*13' held that many frames (and on to the first press, which then shows no stick of its own);
    {'avoid': ['key:...', ...]}: the walk goes through none of those moves (Angel Jin's teleport, whose 1 goes on as
    his jab chain's fourth press: f+3+4,1 is not the chain's input))

The walk (paths): from the stance (alias 1) the fewest presses that reach the move. A press is a cancel row of the
current move (its groups inline) with buttons (a direction too, or any), a dash row (0x8001 f,f / 0x8002 b,b, the
moves they start take the next press) or an input-sequence row (0x800D + k: its inputs); automatic rows (no input,
requirements that always hold) are followed for free (a string's part the game goes on to by itself). A press row
that only sets latch k (its requirement list's 0x8096 + 3 k, LATCH_SET) with a later row of no button testing latch k
== that value (313 + k, LATCH_TEST: the attack hit, ... too) is one press into that row's move: how Tekken 8's Heat
follow-ups and a merged moveset's "press to go on" steps (tekken8/merge.py) take their buttons. A press is taken
by the first row of the list that fits it (direction, buttons, window), as in the game: a row whose requirements
always hold in the demo (ALWAYS, the player's own rows of TTT2's CPU test, a distance test that holds at the demo's
distance) takes it before the row walked, any other row is taken to be situational and passes it on. The row walked
may itself have requirements the walk does not know (the attack connected, ...: logged); it is never one that is false
in Practice (a CPU row, an item worn, a distance test failing at the demo's distance, TTT2's run carry: a moment after
a tag-in only). Of the presses that take a row
the list shows the plainest: neutral, then f b d, d/f d/b, u, u/f, u/b; fewer buttons.

The command text is TTT2's glyphs (convert/movelist.py's: U+E000 + 0..7 the directions d/b d d/f b f u/b u u/f, + 8 the
same held, U+E014 + mask the buttons), the same in every language (no words: nothing to translate); a dash's second
tap is shown held (f,F+2) when the press goes on holding it, as TTT2's own lists show it. The names stand in all
three name strings (Japanese, English, the reading). The demo plays the presses as TTT2's own demos do (one frame each,
the direction with the buttons, a dash as f, neutral, f), each follow-up at frame GAP of its move (or its window),
then waits for the last move to end (its list's end row; the moves its automatic rows go on to too: a throw's
connected part), at least TAIL frames (a throw LONG_TAIL), MOST at most. The demo stands DISTANCE apart, a throw (a
move with a row for the throw connecting) THROW_DISTANCE, or the entry's own distance option. Bound icons: an entry whose presses are
all plain ones is walked by convert/movelist.bound_hit like the converted lists; any other (a dash, an input sequence
or a state on the way) by its walked path (walked_bound): every move the definition makes a bound gets its mark.

Written for this project (no third-party code).
"""
import collections
import heapq
import struct

from . import idmaps as M
from . import tagsystem as TS
from .movelist import KIND_MOVE, KIND_TITLE, bound_hit, drop_empty_titles, summary, title_strings, write

STANDING = 0x8001                       # the stance's alias slot
DASH_FORWARD, DASH_BACK = 0x8001, 0x8002
SEQ0 = 0x800D                           # a cancel direction from here on names input sequence (direction - SEQ0)
PRESS_BITS, ANY_OF, RELEASE = 0x1FF, 0x20000000, 0x80000000
HELD_BITS = 0x1FF << 9                  # buttons a row needs held (not walked)
TAG = 0x100                             # the tag button (not in a command list)
ALWAYS = 0
CPU = 214                               # TTT2's "CPU-controlled" test: param 0 = a player's row (Tekken 8's 228)
NEAR, FAR = 35, 36                      # the opponent at most / at least param mm away
ITEM = 459                              # an item worn (an added fighter wears none)
CARRY = 235                             # moveset variable 3 at least param (convert/moveset.VAR_GE + 3): TTT2's run
                                        # carry, which only its tag-ins set (0 in a demo: Walk's demo)
NEUTRAL = 0x20
# a cancel row's stick bits in the order the list prefers them (neutral first: no glyph)
STICKS = [NEUTRAL, 0x40, 0x10, 0x4, 0x8, 0x2, 0x100, 0x200, 0x80]
GLYPH = {0x2: 0, 0x4: 1, 0x8: 2, 0x10: 3, 0x40: 4, 0x80: 5, 0x100: 6, 0x200: 7}       # U+E000 + n, + 8 held
HELD_GLYPH = 8
DEMO_STICK = {NEUTRAL: 0, 0x40: 0x20, 0x10: 0x80, 0x4: 0x40, 0x100: 0x10, 0x8: 0x60, 0x2: 0xC0, 0x200: 0x30,
              0x80: 0x90}               # a stick bit -> the demo input's (convert/movelist.DEMO_STICK the other way)
DEMO_BUTTON = {1: 0x80, 2: 0x10, 4: 0x40, 8: 0x20}
THROWS = (5, 10)                        # 1+3, 2+4 (the long wait)
DISTANCE = 2000                         # the demo's distance (TTT2's own demos 1500 to 3000)
THROW_CONTACT = frozenset(range(3, 10))  # a row's "the throw connected from a side, within param mm": a throw
THROW_DISTANCE = 1000                   # a throw's demo distance: close (big bodies stop where they touch: 1.6 m)
GAP = 7                                 # a follow-up's press frame (TTT2's converted demos: a press, 5 neutral)
TAIL, LONG_TAIL, MOST = 120, 200, 600   # frames waited after the last press (at least / a throw / at most)
END = 30                                # ... and after the last move's end
NONE = 0xFFFF                           # an entry without a demo
FRAMES = 255                            # a demo input's frames at most
# an entry's option 'state': the move the walk starts from instead of the stance, as the demo enters it: (the stick
# held to enter it (also the move: 'crouch' = the crouch's alias, else where the stance's row for that stick alone
# goes), the frames the demo holds it before that move begins, the frame of that move the first press is made at;
# the stick stays held up to that press). The text starts with that stick shown held. Such a walk also takes a row
# with a direction alone (the stick held on into the next move: a move that turns into another while it is held)
STATES = {'crouch': (0x4, 21, 1), 'jump': (0x100, 3, 10), 'rising': (0x4, 21, 2)}
HOLD_FRAMES = 2                         # a held stick's frames in the demo (the row's window is often one frame)
LET_GO = 2                              # taps: the first frame of a move the stick is let go at
KEEP_FRAME = 0x400                      # a row's cancel value: the move it goes on to counts on from this one's frame
KEPT = None                             # a path step's start for such a row (taps: the demo's frames go on, a frame later)
# 'rising' (rising from the crouch): the walk starts from the crouch as 'crouch' does, but the demo lets the stick go
# for a frame before the first press (its press is made with the stick let go) and the text shows TTT2's own words
# for it (state_words) in place of the held stick. 'back': the walk starts from the stance turned away from the
# opponent (rows that test it hold), the demo starts him so (its setup's BACK_SLOT) and the text starts with
# TTT2's words for it. Option 'taps': the walk also takes rows with a stick alone, the stick let go among them
# (a dash of steps: f, N, d, d/f), each tapped for a frame in the demo and shown (the let-go as NEUTRAL_MARK).
# Option 'setup': where the demo places the opponent (SETUPS), a throw's text starting with TTT2's own words for a
# throw from there.
BACK_TURNED = 69                        # TTT2's requirement: turned away from the opponent
OPPONENT_DOWN = 124                     # TTT2's requirement: the opponent down, lying or juggled (a setup's lying
                                        # opponent: true)
DOWN_NEAR = 126                         # TTT2's requirement: the opponent lying on the floor within param (a setup's
                                        # lying opponent within the walk's distance: true)
LYING = (5, 6)                          # a setup's opponent actions: lying face up, face down
NEUTRAL_MARK = '\u2606'                 # TTT2's lists' mark for the stick let go between two inputs
SETUP_SLOTS, BACK_SLOT = 7, 5           # a demo's setup: (opponent action, distance, angle, ?, ?, back turned, ?)
QUARTER = 0x4000                        # a setup angle's quarter turn (a u16 turn)
# a setup option -> (the opponent's action: 0 standing, 5 lying face up, 6 lying face down; the quarter turns
# around the fighter it is placed at)
SETUPS = {'front': (0, 0), 'right': (0, 1), 'behind': (0, 2), 'left': (0, 3),
          'face up feet': (5, 0), 'face up side': (5, 1), 'face up head': (5, 2),
          'face down head': (6, 0), 'face down right': (6, 1), 'face down feet': (6, 2), 'face down left': (6, 3)}
THROW_BUTTONS = (5, 10)                 # the throws' buttons (1+3, 2+4): a throw's command
COMMANDS = 9                            # the command languages of a list (jp en fr it de es ru ko zh)

# the latches (convert/moveset.py LATCH_REQ / LATCH_PROP, TTT2's numbers): 313 + k tests latch k == param, 0x8096 + 3 k
# sets it (+1 adds, +2 subtracts)
LATCH_TEST, LATCH_SET, LATCHES = 313, 0x8096, 4
HIT_NOW = 46                            # TTT2: the move's attack hit on this frame (convert/moveset.py HIT_NOW)
MOTION_STICKS = {'n': NEUTRAL, 'f': 0x40, 'b': 0x10, 'd': 0x4, 'd/f': 0x8, 'd/b': 0x2, 'u': 0x100, 'u/f': 0x200,
                 'u/b': 0x80}


ROUND = [0x40, 0x8, 0x4, 0x2, 0x10, 0x80, 0x100, 0x200]      # the sticks around (f, d/f, d, ...)


def _turn(a, b):
    """How far apart two sticks are around (0..4; the stick let go: 2 from any)."""
    if NEUTRAL in (a, b):
        return 0 if a == b else 2
    k = abs(ROUND.index(a) - ROUND.index(b))
    return min(k, len(ROUND) - k)


def motion_inputs(text):
    """An entry's 'motion' ('f,n,d,d/f+1', 'f,n,f,f*13') -> [(stick, buttons, frames)]."""
    out = []
    for token in text.lower().replace(' ', '').split(','):
        token, _, frames = token.partition('*')
        stick, _, buttons = token.partition('+') if token[:1] not in '1234' else ('', '', token)
        mask = 0
        for b in filter(None, buttons.split('+')):
            mask |= 1 << (int(b) - 1)
        if (stick and stick not in MOTION_STICKS) or not (stick or mask):
            raise ValueError('a motion like f,n,d,d/f+1 or f,n,f,f*13: %r' % text)
        out.append((MOTION_STICKS[stick] if stick else NEUTRAL, mask, int(frames or 1)))
    return out


def _button_glyph(buttons):
    return chr(0xE014 + buttons)


def _stick_glyph(stick, held=False):
    return chr(0xE000 + GLYPH[stick] + (HELD_GLYPH if held else 0))


class Walk:
    """The input rows of a converted moveset (tables, aliases as movesets.py reads them) as the walk sees them."""

    def __init__(self, tables, aliases, distance=DISTANCE, state=None, taps=False, frames=None, lying=False,
                 demo=False, start=None, motion=None, avoid=frozenset()):
        self.T, self.aliases, self.distance, self.frames, self.lying = tables, aliases, distance, frames, lying
        # (a demo's walk (convert): no tag-in starts it, the run carry is false, and it takes the steps a player makes
        # but the game's lists do not need: on the hit, through a latch. The walk that pairs two games' moves by
        # their commands (tekken3/moveset3.py) is none: what it learns must not change with the lists' rules)
        self.demo = demo
        self.avoid = frozenset(avoid)       # (moves the walk does not go through: an entry's 'avoid')
        # (an entry's 'state' (STATES): the move walked from, the frame of it the first press is made at, and rows
        # with a direction alone taken as held sticks; 'back' and taps: see STATES)
        self.state, self.start, self.start_frame, self.held = state, None, 1, False
        self.back, self.taps = state == 'back', taps
        if state in STATES:
            stick, _, self.start_frame = STATES[state]
            self.start, self.held = self.state_move(state, stick), state != 'rising'
        self.held = self.held or taps
        self.found = state not in STATES or self.start is not None     # (the state's move found: it can be walked)
        # (an entry's 'from' and 'motion': the move walked from, its first press at GAP, after the motion's inputs)
        self.motion = motion_inputs(motion) if motion else None
        if start is not None:
            self.start, self.start_frame = start, GAP

    def state_move(self, state, stick):
        """The move a state starts from: the crouch's alias, else the target of the stance's first row for the stick
        alone that always holds (None: none)."""
        if state in ('crouch', 'rising'):
            return TS.resolve(self.aliases, STANDING + 1)
        for r in self.rows(TS.resolve(self.aliases, STANDING)):
            if r['direction'] == stick and not r['button'] and self.holds(r):
                return self.target(r)
        return None

    def rows(self, i):
        for r in TS.cancels(self.T, self.T['moves'][i]['cancel']):
            if r['direction'] == M.GROUP:
                yield from TS.chain(self.T['group_cancels'], r['move_id'], lambda g: g['direction'] == M.GROUP_END)
            elif r['direction'] != M.LIST_END:
                yield r

    def throw(self, move):
        """Whether the move is a throw: a row of it goes on when the throw connected (THROW_CONTACT)."""
        return any(c in THROW_CONTACT for r in self.rows(move) for c, _ in TS.reqs(self.T, r['req']))

    def target(self, r):
        t = TS.resolve(self.aliases, r['move_id'])
        return t if t < len(self.T['moves']) else None

    def _truth(self, condition, param):
        """True / False when the walk knows the requirement in Practice's demo, else None."""
        if condition == ALWAYS:
            return True
        if condition == CPU:
            return param == 0
        if condition == NEAR:
            return self.distance <= param
        if condition == FAR:
            return self.distance >= param
        if condition == ITEM:
            return False
        if condition == CARRY and self.demo:
            return param <= 0
        if condition == BACK_TURNED and self.back or condition == OPPONENT_DOWN and self.lying:
            return True
        if condition == DOWN_NEAR and self.lying:
            return self.distance <= param
        return None

    def holds(self, r):
        """Every requirement of the row always holds in the demo (it takes a press before the row walked)."""
        return all(self._truth(c, p) is True for c, p in TS.reqs(self.T, r['req']))

    def possible(self, r):
        """(no requirement of the row is false in the demo: it can be walked, the requirements the walk does not
        know)."""
        truths = [(c, self._truth(c, p)) for c, p in TS.reqs(self.T, r['req'])]
        return all(t is not False for _, t in truths), [c for c, t in truths if t is None]

    # ------------------------------------------------------------------------------------------------ steps
    @staticmethod
    def kind(r):
        """'press', 'dash', 'sequence', 'auto' or None (a row the walk does not take: direction only, held buttons,
        the tag button, a release)."""
        d, b = r['direction'], r['button']
        if d in (DASH_FORWARD, DASH_BACK):
            return 'dash' if not b else None
        if d >= SEQ0 and d not in (M.GROUP, M.GROUP_END):
            return 'sequence' if not b else None
        if d >= M.LIST_END:
            return None
        if not b:
            return 'auto' if not d else None
        if b & (RELEASE | HELD_BITS) or not b & PRESS_BITS or b & TAG:
            return None
        return 'press'

    def presses(self, r):
        """The (stick, buttons) presses a press row fits, plainest first."""
        bits = r['button'] & PRESS_BITS
        buttons = [1 << k for k in range(4) if bits & (1 << k)] if r['button'] & ANY_OF else [bits]
        sticks = [s for s in STICKS if not r['direction'] or r['direction'] & s]
        return [(s, b) for b in buttons for s in sticks]

    def takes(self, r, step, frame):
        kind = self.kind(r)
        if kind is None and self.held and self.stick_alone(r):
            kind = 'hold'
        if kind is None or kind == 'auto' or not r['win_start'] <= frame <= r['win_end']:
            return False
        if step[0] != kind:
            return False
        if kind == 'press':
            stick, buttons = step[1]
            bits = r['button'] & PRESS_BITS
            return bool((not r['direction'] or r['direction'] & stick)
                        and (bits & buttons if r['button'] & ANY_OF else bits == buttons))
        if kind == 'hold':                   # (a row of sticks takes each of them)
            return bool(r['direction'] & step[1])
        return r['direction'] == step[1]

    def first(self, move, step, frame, walked):
        """The row of `move` that takes the step at that frame: `walked` when no earlier row that always holds does."""
        for r in self.rows(move):
            if r is walked:
                return True
            if self.takes(r, step, frame) and self.holds(r):
                return False
        return False

    def sequence(self, d):
        """[(stick, buttons)] of input sequence row direction d (buttons 0: a direction only)."""
        s = self.T['input_sequences'][d - SEQ0]
        out = []
        for x in self.T['inputs'][s['inputs']:s['inputs'] + s['amount']] if s['inputs'] is not None else []:
            b = x['button']
            out.append((x['direction'] & 0x3FE, 0 if b & RELEASE else b & PRESS_BITS))
        return out

    @staticmethod
    def stick_alone(r):
        """A row with a direction alone (no button, not a dash, an input sequence or the list's end)."""
        d = r['direction']
        return bool(d) and not r['button'] and d < M.LIST_END and d not in (DASH_FORWARD, DASH_BACK) and d < SEQ0

    def edges(self, move, entered):
        """The steps out of a move: [(rank, target, step, frame, start, unknown)]: the step (None: an automatic row)
        made at that frame of `move`, the frame of `move` the target begins at, the requirements of the row the walk
        does not know; entered: the step that began `move` (after a dash the next press is made at once)."""
        out = []
        let_go = self.let_go(move) if self.taps else None
        if self.taps:                        # (the move it goes on to as it ends, not the stance or the crouch: as
            # its clip ends, not before its list's end row's frame; not when letting the stick go takes him first)
            stances = {TS.resolve(self.aliases, a) for a in (STANDING, STANDING + 1)}
            length = self.frames(move) if self.frames else None
            for r in TS.cancels(self.T, self.T['moves'][move]['cancel']):
                t = self.target(r) if r['direction'] == M.LIST_END else None
                if t is not None and t != move and t not in stances and self.holds(r) and length:
                    at = max(r['win_start'], length)
                    if let_go is None or at <= let_go:
                        out.append(((0, 0, 0), t, None, at, at, ()))
        for r in self.rows(move):
            kind, t = self.kind(r), self.target(r)
            if t in self.avoid:
                continue
            if kind is None and self.held and t is not None and self.stick_alone(r):
                kind = 'hold'
            if kind is None or t is None:
                continue
            if kind == 'auto':
                if let_go is not None and r['win_start'] > let_go:
                    continue
                begin = KEPT if self.keeps(r) else max(r['win_start'], r['start_frame'])
                if self.holds(r):
                    out.append(((0, 0, 0), t, None, r['win_start'], begin, ()))
                elif self.demo:
                    # (a row that goes on by itself on the hit: walked only where no path of rows that always hold
                    # reaches the move, Angel Jin's jab chain's pause on contact before its fourth press)
                    ok, unknown = self.possible(r)
                    if ok and unknown and set(unknown) == {HIT_NOW}:
                        out.append(((1, 0, 0, 0), t, None, r['win_start'], begin, tuple(unknown)))
                continue
            ok, unknown = self.possible(r)
            if not ok:
                continue
            if kind == 'press':
                steps = [('press', p) for p in self.presses(r)]
            elif kind == 'dash':
                steps = [('dash', r['direction'])]
            elif kind == 'hold':
                steps = [('hold', s) for s in STICKS if (s != NEUTRAL or self.taps) and r['direction'] & s]
                if self.taps and entered is not None and entered[0] == 'hold':
                    # (let go, else rolled on: the nearest stick first)
                    steps.sort(key=lambda x: (x[1] != NEUTRAL, _turn(entered[1], x[1])))
            else:
                inputs = self.sequence(r['direction'])
                if not inputs or not inputs[-1][1] or not all(s in DEMO_STICK or not s for s, _ in inputs):
                    continue
                steps = [('sequence', r['direction'])]
            for step in steps:
                frame = self.frame(r, move, entered)
                if frame is None or not self.first(move, step, frame, r):
                    continue
                if let_go is not None and frame > let_go:
                    continue                 # (taps: the stick let go while waiting for it is taken first)
                if step[0] == 'press':
                    rank = (1, STICKS.index(step[1][0]), bin(step[1][1]).count('1'))
                elif step[0] == 'hold':
                    rank = (1, STICKS.index(step[1]), 0)
                elif step[0] == 'dash':
                    rank = (3 if self.taps else 2, 0, 0)                    # (taps: f, N, f)
                elif self.demo:             # (an input sequence after any plain press of as many steps: the
                    rank = (1, len(STICKS), bin(inputs[-1][1]).count('1'))  # super dash's f,f,f+1 was not 1,1,1)
                else:
                    rank = (1, 0, 0)
                if self.taps and unknown:    # (taps: a row that holds for sure before one that may not)
                    rank = (rank[0], rank[1] + len(STICKS), rank[2])
                out.append((rank, t, step, frame, KEPT if self.keeps(r) else max(frame, r['start_frame']),
                            tuple(unknown)))
                break
        return out + self.latched(move, entered) if self.demo else out

    def latched(self, move, entered):
        """The "press to go on" steps out of a move (the module docstring): [(rank, target, step, frame, start,
        unknown)] as edges'; the press at its frame, the target beginning where the testing row takes it."""
        setters, automatic = self.latch_sets(move)
        out = []
        if not setters:
            return out
        for r in self.rows(move):
            d, t = r['direction'], self.target(r)
            if r['button'] or d >= M.LIST_END or (d and not d & NEUTRAL) or t is None or t in self.avoid:
                continue
            reqs = TS.reqs(self.T, r['req'])
            latch = [(c - LATCH_TEST, p) for c, p in reqs if LATCH_TEST <= c < LATCH_TEST + LATCHES]
            pressed = [x for x in latch if x in setters]
            # (the other latches tested: 0 as every move starts, or set by a row of no button, the hit's, the
            # block's: Cannon Blast goes on as b,f+2,1,2's 1+2 set latch 1 and its contact latch 3)
            rest = [x for x in latch if x not in setters]
            truths = [(c, self._truth(c, p)) for c, p in reqs
                      if not LATCH_TEST <= c < LATCH_TEST + LATCHES and c < 0x8000]
            if len(pressed) != 1 or any(v and x not in automatic for x, v in [(y, y[1]) for y in rest]) or \
                    any(v is False for _, v in truths):
                continue
            setter = setters[pressed[0]]
            unknown = tuple(c for c, v in truths if v is None) + tuple(LATCH_TEST + k for k, v in rest if v)
            for step in [('press', x) for x in self.presses(setter)]:
                frame = self.frame(setter, move, entered)
                if frame is None or frame > r['win_end'] or not self.first(move, step, frame, setter):
                    continue
                out.append(((1, STICKS.index(step[1][0]), bin(step[1][1]).count('1')), t, step, frame,
                            max(r['win_start'], r['start_frame']), unknown))
                break
        return out

    def keeps(self, r):
        """Whether the move the row goes on to counts on from the frame it was taken at (taps: the demo's timing
        follows it; else the walk times it as a move of its own, as it always has)."""
        extras = self.T.get('cancel_extras')
        return self.taps and r['extradata'] is not None and extras is not None and \
            bool(extras[r['extradata']]['value'] & KEEP_FRAME)

    def let_go(self, move):
        """The first frame after the first (LET_GO) a row of the move for the stick let go alone takes (taps: the
        demo lets the stick go between inputs), or None."""
        found = [max(r['win_start'], LET_GO) for r in self.rows(move)
                 if self.stick_alone(r) and r['direction'] & NEUTRAL and self.holds(r) and r['win_end'] >= LET_GO]
        return min(found) if found else None

    def latch_sets(self, move):
        """({(latch, value): the press row of the move setting it}, {(latch, value) rows of no button set})."""
        setters, automatic = {}, set()
        for r in self.rows(move):
            kind = self.kind(r)
            for c, p in TS.reqs(self.T, r['req']):
                if LATCH_SET <= c < LATCH_SET + 3 * LATCHES and not (c - LATCH_SET) % 3:
                    if kind == 'press':
                        setters.setdefault(((c - LATCH_SET) // 3, p), r)
                    elif not r['button']:
                        automatic.add(((c - LATCH_SET) // 3, p))
        return setters, automatic

    def end(self, move, depth=4):
        """The frame a move ends at (its list's end row's, else its animation's length), or that of the moves its
        automatic rows go on to (a string's later hits, a throw's connected part), whichever is later; not those
        of the rows a press goes on by (a latch only a press sets: the demo stops before that press)."""
        done = [r['win_start'] for r in TS.cancels(self.T, self.T['moves'][move]['cancel'])
                if r['direction'] == M.LIST_END and r['win_start']]
        last = max(done + [self.T['moves'][move].get('anim_len') or 0])
        stances = {TS.resolve(self.aliases, a) for a in (STANDING, STANDING + 1)}
        if depth:
            automatic = self.latch_sets(move)[1]
            for r in self.rows(move):
                t = self.target(r)
                pressed = any(LATCH_TEST <= c < LATCH_TEST + LATCHES and p and (c - LATCH_TEST, p) not in automatic
                              for c, p in TS.reqs(self.T, r['req']))
                if self.kind(r) == 'auto' and t is not None and t not in stances and t != move and not pressed \
                        and self.possible(r)[0]:
                    last = max(last, max(r['win_start'], r['start_frame']) - 1 + self.end(t, depth - 1))
        return last

    def frame(self, r, move, entered):
        """The frame of `move` a step is made at (None: none fits the row's window)."""
        if move == TS.resolve(self.aliases, STANDING):
            want = 1
        elif move == self.start:
            want = self.start_frame
        elif entered is not None and (entered[0] == 'dash' or entered[0] == 'hold' and self.taps):
            want = 2                        # (a dash's or a tap's follow-up: at once, the stick still held)
        else:
            want = GAP
        frame = min(max(want, r['win_start']), r['win_end'])
        return frame if r['win_start'] <= frame <= r['win_end'] else None


def paths(walk, targets, start=None, entered=None):
    """{target move: [(step, frame, start, from move, unknown requirements)]}: the fewest presses from the stance
    that reach each target (the plainest when several do); a target the walk cannot reach is left out. A walk with
    a state (Walk's state) starts from its move instead; start: from that move (entered: the step that began it)."""
    if start is None:
        start = TS.resolve(walk.aliases, STANDING) if walk.start is None else walk.start
    best = {start: (0, 0, 0, 0)}
    heap = [((0, 0, 0, 0), 0, start, entered, [])]
    count = 1
    found = {}
    while heap and len(found) < len(targets):
        cost, _, move, entered, path = heapq.heappop(heap)
        if best.get(move) != cost:
            continue
        if move in targets and path and move not in found:
            found[move] = path
        for rank, t, step, frame, begin, unknown in walk.edges(move, entered):
            rank = rank if len(rank) == 4 else (0,) + rank     # (first: the steps that go on by themselves on a hit)
            c = tuple(a + b for a, b in zip(cost, rank))
            if t in best and best[t] <= c:
                continue
            best[t] = c
            count += 1
            # (the step that began the move: an automatic row's keeps the one before, but for taps, whose next
            # input after a tap comes at once: a move the walk waited into gets the usual gap)
            began = step if step is not None else None if walk.taps else entered
            heapq.heappush(heap, (c, count, t, began, path + [(step, frame, begin, move, unknown)]))
    return found


# ------------------------------------------------------------------------------------------------ text and demo
def _takes_to(walk, move, step, frame, target):
    """Whether the step at that frame of `move` is taken by a row going to `target` (before any row that always holds
    takes it elsewhere)."""
    for r in walk.rows(move):
        if walk.takes(r, step, frame):
            if walk.target(r) == target:
                return True
            if walk.holds(r):
                return False
    return False


def render(walk, path):
    """(command text, demo inputs [bytes], plain presses [(stick, buttons, demo frame)] or None (a dash, an input
    sequence or a state on the way: the bound icon by the path, walked_bound), the demo frame after the last input,
    the demo frame the last move began at)
    of a walked path. A walk with a state (Walk's state) first holds its stick (shown held), and a stick held on
    into the next move (a 'hold' step at its first frame) is pressed with the press before it when that press's row
    takes it too (d/b+3+4 then d/b still held)."""
    glyphs, inputs, plain = [], [], []
    now = 0                                  # the next free demo frame
    begun = 0                                # the demo frame the current move's frame 1 is at
    ahead = [s[0] for s in path]
    waits = [NEUTRAL]                        # the stick a wait holds (a state's stick, until its first press)
    if walk.state == 'rising':               # (the crouch held, then let go a frame: no glyph, the words say it)
        stick, frames, _ = STATES[walk.state]
        inputs += [bytes([0, DEMO_STICK[stick], frames, 0]), bytes([0, DEMO_STICK[NEUTRAL], 1, 0])]
        now, begun = frames + 1, frames
        plain = None
    elif walk.state in STATES:
        stick, frames, _ = STATES[walk.state]
        glyphs.append(_stick_glyph(stick, True))
        inputs.append(bytes([0, DEMO_STICK[stick], frames, 1]))
        now = begun = frames
        plain = None
        waits[0] = stick                     # (a jump let go early is a different, shorter jump)
    elif walk.state is not None or walk.taps:
        plain = None
    dashed = None                            # the stick of the dash just made (its second tap shown held)
    if walk.motion is not None:             # (its neutral shown as the converted lists show it: f ☆ d d/f+2)
        for stick, buttons, frames in walk.motion:
            glyphs.append(_stick_glyph(stick, frames > 1) if stick != NEUTRAL else NEUTRAL_MARK)
            if buttons:
                glyphs.append(_button_glyph(buttons))
            inputs.append(bytes([sum(v for b, v in DEMO_BUTTON.items() if buttons & b), DEMO_STICK[stick], frames,
                                 1 + bool(buttons)]))
        now = sum(x[2] for x in walk.motion)
        begun = now - 1                      # (the move it leads into begins at its last input, as at a press)
        plain = None
        if walk.motion[-1][2] > 1:          # (held on to the first press: its stick is not shown again)
            waits[0] = dashed = walk.motion[-1][0]

    def wait(n):
        while n > 0:
            inputs.append(bytes([0, DEMO_STICK[waits[0]], min(n, FRAMES), 0]))
            n -= FRAMES

    def tap(stick, buttons, lit):
        inputs.append(bytes([sum(v for b, v in DEMO_BUTTON.items() if buttons & b), DEMO_STICK[stick], 1, lit]))

    for n, (step, frame, start, _, _) in enumerate(path):
        if step is None:                     # an automatic row: the next move begins at its frame
            begun += 1 if start is KEPT else start - 1
            continue
        at = max(begun + frame - 1, now)
        wait(at - now)
        waits[0] = NEUTRAL
        kind = step[0]
        if kind == 'dash':
            stick = 0x40 if step[1] == DASH_FORWARD else 0x10
            following = next((s for s in ahead[n + 1:] if s is not None), None)
            held = following is not None and following[0] == 'press' and following[1][0] == stick
            glyphs += [_stick_glyph(stick), _stick_glyph(stick, held)]
            tap(stick, 0, 1)
            tap(NEUTRAL, 0, 0)
            tap(stick, 0, 1)
            last = at + 2                    # (the row is taken at the second tap)
            plain, dashed = None, (stick if held else None)
        elif kind == 'sequence':
            seq = walk.sequence(step[1])
            held = 0
            for j, (stick, buttons) in enumerate(seq):
                stick = stick or NEUTRAL
                shown = stick != NEUTRAL
                if shown:
                    glyphs.append(_stick_glyph(stick))
                if buttons:
                    glyphs.append(_button_glyph(buttons))
                tap(stick, buttons, int(shown) + bool(buttons))
                if shown and not buttons and j < len(seq) - 1 and (seq[j + 1][0] or NEUTRAL) != NEUTRAL:
                    # (a direction right before another let go for a frame, as the games' own demos tap b,f+2: b
                    # then f+2 at once was taken as f+2 by the back walk b had begun)
                    tap(NEUTRAL, 0, 0)
                    held += 1
            last = at + len(seq) + held - 1
            plain, dashed = None, None
        elif kind == 'hold' and walk.taps:   # (a tap: one frame, shown as it is; not before a press with it at once)
            stick = step[1]
            following = ahead[n + 1] if n + 1 < len(ahead) else None
            if not (following is not None and following[0] == 'press' and following[1][0] == stick
                    and path[n + 1][1] == LET_GO and stick != NEUTRAL):
                glyphs.append(NEUTRAL_MARK if stick == NEUTRAL else _stick_glyph(stick))
            inputs.append(bytes([0, DEMO_STICK[stick], 1, 1]))
            last = at
            dashed = None
        elif kind == 'hold':
            stick = step[1]
            if not (n and ahead[n - 1] is not None and ahead[n - 1][0] == 'press' and ahead[n - 1][1][0] == stick):
                glyphs.append(_stick_glyph(stick, True))
            inputs.append(bytes([0, DEMO_STICK[stick], HOLD_FRAMES, 0]))
            last = at
            dashed = None
        else:
            stick, buttons = step[1]
            following = ahead[n + 1] if n + 1 < len(ahead) else None
            if following is not None and following[0] == 'hold' and path[n + 1][1] == 1 \
                    and _takes_to(walk, path[n][3], ('press', (following[1], buttons)), frame, path[n + 1][3]):
                stick = following[1]
                ahead[n] = ('press', (stick, buttons))
            lit = 1
            if stick != NEUTRAL and stick != dashed:
                glyphs.append(_stick_glyph(stick))
                lit = 2
            glyphs.append(_button_glyph(buttons))
            tap(stick, buttons, lit)
            if plain is not None:
                plain.append((stick, buttons, at))
            last = at
            dashed = None
        now = last + 1
        if start is KEPT:                    # (the frame it went on from is counted again in game)
            begun += 1
        else:
            begun += max(last - begun + 1, start) - 1  # (later than planned when a press had to wait)
    return ''.join(glyphs), inputs, plain, now, begun


def walked_bound(bounds, path, move):
    """The bound icon's hit of a walked path to `move` whose presses alone do not walk it (a dash, an input sequence
    or a state on the way): its n-th press (a press or an input sequence) whose row goes to a move the definition
    makes a bound, or whose automatic rows go on to one (bounds.reaches: move_overrides.command_bounds); 0: none."""
    reaches = getattr(bounds, 'reaches', None)
    if reaches is None:
        return 0
    marked, n = bounds.moves(), 0
    for k, (step, _, _, _, _) in enumerate(path):
        if step is None or step[0] not in ('press', 'sequence'):
            continue
        n += 1
        if reaches(path[k + 1][3] if k + 1 < len(path) else move, marked):
            return n
    return 0


# ------------------------------------------------------------------------------------------------ the list
def entries_of(commands, index_of, log=print):
    """The definition's COMMANDS -> [title text | (move index, name, options)]; a move the moveset does not have
    (index_of(ref) None: not found, or dropped) is logged and left out, as is an entry whose option 'via' (a move
    its walk goes through: ref) it does not have."""
    out = []
    for x in commands:
        if isinstance(x, str):
            out.append(x)
            continue
        ref, name = x[0], x[1]
        options = x[2] if len(x) > 2 else {}
        i = index_of(ref)
        if i is None:
            log('command list: %s (%s) is not in the moveset: left out' % (ref, name))
            continue
        if options.get('via') is not None:
            via = index_of(options['via'])
            if via is None:
                log('command list: %s (%s) goes through %s, not in the moveset: left out' % (ref, name, options['via']))
                continue
            options = dict(options, via=via)
        if options.get('from') is not None:
            if not options.get('motion'):
                log('command list: %s (%s) starts from %s with no motion into it: left out' % (ref, name,
                                                                                              options['from']))
                continue
            start = index_of(options['from'])
            if start is None:
                log('command list: %s (%s) starts from %s, not in the moveset: left out' % (ref, name,
                                                                                          options['from']))
                continue
            options = dict(options, start=start)
        if options.get('avoid'):
            avoid = [index_of(a) for a in options['avoid']]
            if None in avoid:
                log('command list: %s (%s) avoids a move not in the moveset: left out' % (ref, name))
                continue
            options = dict(options, avoid=frozenset(avoid))
        out.append((i, name, options))
    return out


def via_path(walk, via, move):
    """The walk to `move` through `via` (the fewest presses to it, then from it), or None."""
    first = paths(walk, {via}).get(via)
    if not first:
        return None
    entered = next((s[0] for s in reversed(first) if s[0] is not None), None)
    rest = paths(walk, {move}, start=via, entered=entered).get(move)
    return first + rest if rest else None


def _walk_key(options):
    """The Walk arguments of an entry's options (distance, state, taps, lying, start, motion, avoid)."""
    lying = options.get('setup') is not None and SETUPS[options['setup']][0] in LYING
    return (options['distance'], options.get('state'), bool(options.get('taps')), lying, options.get('start'),
            options.get('motion'), options.get('avoid') or frozenset())


def state_key(options):
    """The state_words key of an entry's options: 'rising', 'back', ('throw', action, quarter turns) for a throw's
    setup (the throw's own words: only for an entry whose command is a throw), or None."""
    if options.get('state') in ('rising', 'back'):
        return options['state']
    if options.get('setup') is not None:
        return ('throw',) + SETUPS[options['setup']]
    return None


def convert(tables, aliases, entries, log=print, bounds=None, words=None, frames=None, parts=False):
    """The TTT2 command list (MVLT bytes) of entries (entries_of's) walked through a converted moveset (tables and
    aliases as movesets.py reads them); None when no move entry is left. bounds: the definition's bound moves for the
    bound icons (move_overrides.command_bounds; None: no icons); words: state_words' of TTT2's own lists (an entry
    of a state with none is left out: its glyphs alone would show another input; a throw's setup without them
    shows no words); frames(move index): its clip's frame count (None: not known; the walk of an entry with taps
    goes on as a move ends at it). parts: (entries, demos, inputs) instead of the bytes (convert/movelist.py joined)."""
    probe = Walk(tables, aliases, demo=True)
    entries = [x if isinstance(x, str) else (x[0], x[1], dict(x[2], distance=x[2].get(
        'distance', THROW_DISTANCE if probe.throw(x[0]) else DISTANCE))) for x in entries]
    walked = {}                              # _walk_key -> {move: path or None}
    for x in entries:
        if not isinstance(x, str):
            walked.setdefault(_walk_key(x[2]), {})[x[0]] = None
    walks = {}
    for key, found in walked.items():
        distance, state, taps, lying, start, motion, avoid = key
        walks[key] = Walk(tables, aliases, distance, state, taps, frames, lying, True, start, motion, avoid)
        found.update(paths(walks[key], set(found)) if walks[key].found else {})
    out, demos, all_inputs = [], [], []
    dropped = {'no input from the stance': 0, 'no words of TTT2\'s for its state': 0, 'empty title lines': 0}
    for x in entries:
        if isinstance(x, str):
            out.append(dict(strings=title_strings([x] * 9), demo=NONE, count=0, kind=KIND_TITLE, demo_kind=0,
                            icons=(0, 0)))
            continue
        move, name, options = x
        distance = options['distance']
        key = _walk_key(options)
        path = walked[key][move] if options.get('via') is None else \
            via_path(walks[key], options['via'], move) if walks[key].found else None
        if not path:
            log('command list: no input from the stance reaches %s (move %d): left out' % (name, move))
            dropped['no input from the stance'] += 1
            continue
        lead = (words or {}).get(state_key(options))
        if lead is None and options.get('state') in ('rising', 'back'):
            log('command list: %s: TTT2\'s lists have no words for %s: left out' % (name, options['state']))
            dropped['no words of TTT2\'s for its state'] += 1
            continue
        unknown = sorted({c for s in path for c in s[4]})
        if unknown:
            log('command list: %s: walked through rows with requirements %s (taken to hold)'
                % (name, ', '.join(map(str, unknown))))
        text, inputs, plain, now, begun = render(walks[key], path)
        last = next((s[0] for s in reversed(path) if s[0] is not None), None)    # (None: the motion's move goes on
        least = LONG_TAIL if probe.throw(move) or last is not None and last[0] == 'press' and \
            last[1][1] in THROWS else TAIL                                       # by itself into it)
        tail = min(max(begun + walks[key].end(move) - now + END, least), MOST)
        while tail > 0:
            inputs.append(bytes([0, 0, min(tail, FRAMES), 0]))
            tail -= FRAMES
        if bounds is None:
            hit = 0
        elif plain is not None:
            hit = bound_hit(bounds, plain, len(plain)) if plain else 0
        else:
            hit = walked_bound(bounds, path, move)
        setup = [0, distance] + [0] * (SETUP_SLOTS - 2)
        if options.get('setup') is not None:
            action, quarters = SETUPS[options['setup']]
            setup[0], setup[2] = action, quarters * QUARTER
        setup[BACK_SLOT] = int(options.get('state') == 'back')
        demos.append((setup, len(inputs), len(all_inputs)))
        all_inputs.extend(inputs)
        commands = [w + text for w in lead] if lead is not None else [text] * COMMANDS
        out.append(dict(strings=[name, name, name] + commands, demo=len(demos) - 1, count=1, kind=KIND_MOVE,
                        demo_kind=1, icons=(0, hit << 8)))
    kept, dropped['empty title lines'] = drop_empty_titles(out)
    if not any(x['kind'] != KIND_TITLE for x in kept):
        log('command list: no move of COMMANDS has an input: none made')
        return None
    log(summary(kept, demos, dropped))
    if parts:
        return kept, demos, all_inputs
    return write(kept, demos, all_inputs)


# ------------------------------------------------------------------------------------------------ TTT2's state words
GLYPHS = (0xE000, 0xF8FF)                  # the private-use glyphs (directions, buttons) of a command
NAME_SLOTS = 3                             # the strings before the commands (names, reading)


def read_list(data):
    """A TTT2 command list (MVLT bytes) -> [(its 12 strings, its kind, the first demo's setup or None, that demo's
    inputs [(buttons, stick, frames, lit)])]."""
    _, _, _, n, _, so, eo, do, io = struct.unpack_from('>4sHHIIIIII', data, 0)
    out = []
    for i in range(n):
        at = eo + 92 * i
        strings = []
        for o in struct.unpack_from('>12I', data, at):
            end = data.index(b'\0', so + o)
            strings.append(data[so + o:end].decode('utf-8', 'replace'))
        demo, count, kind, _ = struct.unpack_from('>HHHH', data, at + 64)
        setup, inputs = None, []
        if count and demo != NONE:
            d = struct.unpack_from('>7HHI', data, do + 20 * demo)
            setup = list(d[:SETUP_SLOTS])
            inputs = [struct.unpack_from('>4B', data, io + 4 * (d[8] + k)) for k in range(d[7])]
        out.append((strings, kind, setup, inputs))
    return out


def _lead(text):
    """The words of a command before its first glyph (spaces kept), or None (no glyph after them, or no words)."""
    for k, c in enumerate(text):
        if GLYPHS[0] <= ord(c) <= GLYPHS[1]:
            return text[:k] if text[:k].strip() else None
    return None


def _rising(inputs):
    """Whether a demo's inputs hold the stick down, let it go, then press with it let go (rising from a crouch)."""
    k = 0
    down, let_go = DEMO_STICK[0x4], DEMO_STICK[NEUTRAL]
    while k < len(inputs) and inputs[k][0] == 0 and inputs[k][1] == down:
        k += 1
    return 0 < k < len(inputs) - 1 and inputs[k][:2] == (0, let_go) and inputs[k + 1][0] and \
        inputs[k + 1][1] == let_go


def _throw(command):
    """Whether a command's first button is a throw's (THROW_BUTTONS)."""
    buttons = [ord(c) - 0xE014 for c in command if 0xE014 <= ord(c) < 0xE014 + 16]
    return bool(buttons) and buttons[0] in THROW_BUTTONS


def state_words(lists):
    """{state_key: the words before the glyphs in each of the COMMANDS languages} read from TTT2's own command lists
    (MVLT bytes): 'rising' (a move whose demo rises from the crouch: _rising), 'back' (its demo starts him back
    turned), ('throw', action, quarter turns) (a throw whose demo places the opponent so); for each, the English
    words most such entries start with, then in each language the words most of those entries have there."""
    found = collections.defaultdict(list)                  # key -> [commands]
    for data in lists:
        for strings, kind, setup, inputs in read_list(data):
            if kind != KIND_MOVE or setup is None:
                continue
            commands = strings[NAME_SLOTS:NAME_SLOTS + COMMANDS]
            if _lead(commands[1]) is None:
                continue
            if setup[BACK_SLOT]:
                found['back'].append(commands)
            elif _throw(commands[1]):
                found[('throw', setup[0], round(setup[2] / QUARTER) % 4)].append(commands)
            elif not setup[0] and _rising(inputs):
                found['rising'].append(commands)
    words = {}
    for key, commands in found.items():
        english = collections.Counter(_lead(c[1]) for c in commands).most_common(1)[0][0]
        same = [c for c in commands if _lead(c[1]) == english]
        words[key] = [collections.Counter(_lead(c[k]) or '' for c in same).most_common(1)[0][0]
                      for k in range(COMMANDS)]
    return words

