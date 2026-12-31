"""A Tekken 8 fighter built on another fighter's moveset (a definition's TEKKEN8_BASE): the base fighter's moveset
whole, as the base plays it, with the fighter's own moves added and linked in by rules the definition gives by move
key.

What it is for: a Tekken 8 fighter whose moveset is another fighter's with extras that play by themselves (a story
fighter's one-button combos: frame-1 rows into copies of the base's moves, then rows with no input that go on by
themselves, on a hit or at a frame, as long as back is not held). Converted as it is, every one of those would play
by itself in TTT2. Built here instead:
* the base's moveset is taken whole: its moves, lists, aliases, poses and identity (its moves keep their own
  animation-bank indices and move keys);
* of the fighter's own moveset, only the moves the rules reach are added (`roots`, the rules' targets, and every move
  their lists, hit conditions, reactions and transitions lead to). A link to one of its moves that the base also has
  (the same name key, or a pair the definition names: a copy of a base move) leads to the base's move instead, so the
  copies with their automatic rows never come over: going on from an added move returns to the base's moves;
* the fighter's tables are appended to the base's, their links moved by the base's table sizes, its moves' bank
  indices by the base's key lists (merged_bank writes the bank both index);
* the fighter's identity: its roster id (the base's own-fighter tests are made the fighter's) and code;
* 'copies' {a new key: move}: a second one of a move of the merged moveset under a name key of its own, for an input of
  its own (Angel Jin's teleport back: Tekken 8 has only one, TTT2's teleports go both ways); the rules below, and the
  definition's MOVESET, take its key as any other's;
* then the definition's rules:
    'drop'    [(move, target)]: the move's rows into the target are left out (an added move's routers);
    'extend'  [(move, source, [(target, input, options)])]: the source's rows into each target (the source: one of the
              fighter's moves, the move itself or the fighter's copy of it) go into the move's list, first, or in
              their place when the source is the move. With an input, a row with no input becomes a press of it:
              the press, in frames 1 up to the row's last frame (its start frame at most), sets one of the move's
              latches (LATCH_REQ), and the row plays as before with that latch among its conditions: at its own
              frames, on its own hit or block test, so the press is early, as the game's own press-early follow-ups
              are; a row that sets a latch itself (a press-early follow-up whose button the fighter dropped) takes
              the input as its button. The input's direction, if it has one, replaces the row's; a row with a "not
              back" direction keeps it on the row that plays (holding back still plays no extension). Options:
              'without': requirement ids left out of the rows' lists; 'latches': {requirement or property id: id},
              ids the converter has no rule for made latches it has (their lists' values as they are). The input
              may be a tuple of inputs, each a press of its own (the row is copied for each: any of them plays it);
    'late'    frames (opt-in, the whole definition): a press is also taken after the hit, as TTT2's own strings take
              theirs. A row with an input that tests the hit, contact or block (44 / 43 / 47) is tested to its
              transition frame (or that many frames past its own last frame when it transitions earlier), the press
              in frames 1 up to the same frame, and its test is the kept one (Tekken 8's 51 hit / 49 block: the
              converter keeps them in a latch from the hit's frame, HIT_HELD): a press any time before the
              transition plays at Tekken 8's frame. A copy whose base move switches into it at frame 1 with no input
              (Tekken 8 plays it for the fighter every time) gives the move its hits whether pressed or not;
    'rows'    {'into': move, 'like': move, 'input', 'to': target, 'window', 'conds'}: a new row first in the move's
              list; without 'into', first in the list of every move that reaches the base's move `like` by a press
              (its own rows or a command group's): where the base enters that move, the new input enters the target,
              as the fighter's own redirect in that move does in Tekken 8 (the stance, walks, dashes, sidesteps, the
              first frames after a down press, crouch-to-stand, the pre-jump frames, follow-ups). First, so a row the
              base has for the same press further down (Devil Jin's any+1+4 while walking) gives way: logged.
              With 'retarget': no new row: the base's own rows into `like` pressed with exactly that input (its
              buttons and direction, in the lists and the command groups) go to the target instead, where they are,
              with their windows and conditions (a move the base enters by several inputs keeps the others: Devil
              Jin's f+3 still enters Mourning Crow when f+3+4 goes to another move);
  A move is a key 'key:xxxxxxxx' (a name key: the base's move when both have it or a pair names it, else the
  fighter's); an input is '1' .. '4', '1+2', 'f+2+3', 'd/f+1+4', 'n+2' (directions: n f b u d u/f u/b d/f d/b; 'not
  back' / 'not forward' as the fighters' own rows have them; none: any), in a row of 'rows' with 'into' also 'hold f'
  (the stick alone, no button: a direction that comes after its buttons); conditions are names of COND ('hit',
  'contact', 'block', 'counter') or (requirement, param) pairs, all needed.

Written for this project from the files themselves (no third-party code).
"""
import copy
import os
import re
import struct

from .. import InputError
from . import motbin as m8
from ..convert.idmaps import hitconds

# directions (Tekken 7's bits, as the rows carry them)
DIRECTIONS = {'': 0, 'n': 0x20, 'f': 0x40, 'b': 0x10, 'u': 0x100, 'd': 0x4, 'u/f': 0x200, 'u/b': 0x80,
              'd/f': 0x8, 'd/b': 0x2, 'not back': 0x3EE, 'not forward': 0x3BE}
NOT_BACK = 0x3EE
PRESS = 0x40000000                          # a press of the buttons in the low bits (mask 1 2 4 8 = 1 2 3 4)
COND = {'hit': 44, 'contact': 43, 'block': 47, 'counter': 130}
# 'late': the hit / contact / block tests of a row and the kept ones it tests instead (Tekken 8's 51: the move hit, 49:
# it hit or was blocked; convert/moveset.py HIT_HELD keeps them in a latch from the hit's frame)
HELD_TEST = {44: 51, 43: 51, 47: 49}
OWNER_TESTS = (220, 221, 224)               # the moveset's own fighter is / is not (param: a roster id)
END_REQ = m8.END_REQ
LIST_END = m8.LIST_END
GROUP, GROUP_END = m8.GROUP, m8.GROUP_END
STANCE = 0x8001                             # the alias of the stance (what action rows go to: they stay in the move)
ACTION = 0x2800                             # a cancel extra of a row that runs its list's actions and stays
# latches: per-move variables, cleared as a move starts (convert/moveset.py LATCH_REQ): k tested == param by
# LATCH_REQ + k, set to its value by LATCH_SET + 3 k
LATCHES, LATCH_REQ, LATCH_SET = 4, 358, 0x80c5
# extra properties whose value is an index into a key list of the fighter's animation bank: {property: list}
BANK_LIST_PROPS = {0x8610: 1, 0x8611: 1, 0x8683: 3, 0x8684: 3, 0x8685: 3}
ANIM_FLAGS = 0xC000                         # a move's anim field: bits 14 and 15 are flags
KEY_RE = re.compile(r'^key:([0-9a-fA-F]{8})$')
# a row's link fields per table (LAYOUTS' links; 'move' links are move ids)
LINKS = {t: [(f[0], f[3]) for f in fields if f[3] is not None] for t, (_, fields) in m8.LAYOUTS.items()}


def parse_input(text):
    """(direction, button) of an input written as above."""
    t = text.strip().lower()
    m = re.match(r'^(?:(not back|not forward|n|f|b|u/f|u/b|d/f|d/b|u|d)\+)?([1-4](?:\+[1-4])*)$', t)
    if not m:
        raise ValueError('an input like 1+2 or f+2+3 or d/f+1: %r' % text)
    mask = 0
    for b in m.group(2).split('+'):
        mask |= 1 << (int(b) - 1)
    return DIRECTIONS[m.group(1) or ''], PRESS | mask


def parse_row_input(text):
    """parse_input, or 'hold <direction>': the stick held there, no button."""
    t = text.strip().lower()
    if t.startswith('hold ') and DIRECTIONS.get(t[5:]):
        return DIRECTIONS[t[5:]], 0
    return parse_input(text)


def key(ref):
    """The name key of a 'key:xxxxxxxx' reference."""
    m = KEY_RE.match(ref) if isinstance(ref, str) else None
    if not m:
        raise ValueError('a move is named by its key (key:xxxxxxxx): %r' % (ref,))
    return int(m.group(1), 16)


class Merged(m8.Moveset8):
    """A merged moveset: the base's moves first, then the fighter's added ones; per move its code (move keys are
    CityHash32 of '<CODE>_' + its name: movenames checks them per move) and its name lengths (two name blocks)."""

    def move_code(self, i):
        return self.tables['moves'][i]['code8']

    def name_lengths(self, i):
        return self.tables['moves'][i]['lengths8']


def _rebase_row(row, table, shift, moves):
    """A row of the fighter's tables with its links moved: shift {table: offset}; moves(old move id) -> new."""
    r = dict(row)
    if table in ('cancels', 'group_cancels') and m8.SEQ0 <= r['direction'] < 0x10000:
        r['direction'] += shift['input_sequences']          # (an input sequence's row: SEQ0 + its index)
    if table == 'moves':
        for f in ('cancel2', 'cancel3', 'cancel4'):        # (links the layout does not name)
            if r[f] is not None:
                r[f] += shift['cancels']
    for name, link in LINKS.get(table, ()):
        v = r.get(name)
        if v is None:
            continue
        if link == 'move':
            if table in ('cancels', 'group_cancels') and r.get('direction') == GROUP:
                r[name] = v + shift['group_cancels']
            else:
                r[name] = moves(v)
        else:
            r[name] = v + shift[link]
    return r


def _cancels(k, start):
    if start is None:
        return []
    return [r for _, r in k.iter_list('cancels', start, lambda c: c['direction'] == LIST_END)]


def _group(k, start):
    return [r for _, r in k.iter_list('group_cancels', start, lambda c: c['direction'] == GROUP_END)]


def merge(base, own, spec, lists, log=print):
    """The merged moveset (Merged) of `base` (the base fighter's, tekken8.motbin.read) and `own` (the fighter's), by
    spec (the definition's TEKKEN8_BASE: 'pairs' {the fighter's move: the base's} besides equal name keys, 'roots'
    [the fighter's moves to add], 'drop', 'extend', 'rows': the docstring). lists: bank_lists of the base's bank (the
    fighter's bank indices go after them). Neither input is changed; the moves have no names yet
    (movenames.name_moves)."""
    bm, om = base.tables['moves'], own.tables['moves']
    by_key = {mv['name_key']: i for i, mv in enumerate(bm)}
    own_by_key = {}
    for i, mv in enumerate(om):
        own_by_key.setdefault(mv['name_key'], i)
    pairs = {i: by_key[mv['name_key']] for i, mv in enumerate(om) if mv['name_key'] in by_key}
    for a, b in spec.get('pairs', {}).items():
        if key(a) not in own_by_key or key(b) not in by_key:
            raise InputError('the moves %s / %s are not in the saved movesets: dump the fighters again' % (a, b))
        pairs[own_by_key[key(a)]] = by_key[key(b)]
    paired_key = {om[o]['name_key']: bm[b]['name_key'] for o, b in pairs.items()}

    def canonical(ref):
        """The name key a reference has in the merged moveset."""
        k = key(ref)
        return paired_key.get(k, k)

    def own_move(ref, need=True):
        k = key(ref)
        if k in own_by_key:
            return own_by_key[k]
        if need and k not in by_key:
            raise InputError('neither saved moveset has the move %s: dump the fighters again' % ref)
        return None
    drops = {(canonical(a), canonical(b)) for a, b in spec.get('drop', ())}

    # the fighter's moves to add: the roots and the rules' targets, then what their lists reach
    todo = [own_move(r) for r in spec.get('roots', ())]
    for _, _, steps in spec.get('extend', ()):
        todo += [own_move(t, False) for t, _, _ in steps]
    for rule in spec.get('rows', ()):
        todo.append(own_move(rule['to'], False))
    todo = [i for i in todo if i is not None and i not in pairs]
    added = set()

    def dropped(where, target):
        return (paired_key.get(om[where]['name_key'], om[where]['name_key']),
                paired_key.get(om[target]['name_key'], om[target]['name_key'])) in drops

    def reach(where, mid, automatic=False):
        r = own.resolve_alias(mid) if mid >= 0x8000 else mid
        if r is None or r >= len(om) or r in pairs or r in added:
            return
        if automatic and dropped(where, r):
            return
        todo.append(r)
    for where, source, _ in spec.get('extend', ()):     # (a copy's hits come with its presses: _Rules.hits_of)
        o = own_move(source, False)
        if o is not None and (o in pairs or canonical(source) != canonical(where)):
            for _, _, reactions in hitconds(own, om[o]['hit_condition']):
                if reactions is not None:
                    for f in m8._REACTION_MOVES:
                        reach(o, own.tables['reactions'][reactions][f])
    while todo:
        i = todo.pop()
        if i in added:
            continue
        added.add(i)
        mv = om[i]
        reach(i, mv['transition'])
        for f in ('cancel', 'cancel2', 'cancel3', 'cancel4'):
            for c in _cancels(own, mv[f]):
                if c['direction'] == GROUP:
                    for g in _group(own, c['move_id']):
                        if g['direction'] != GROUP_END:
                            reach(i, g['move_id'])
                elif c['direction'] != LIST_END:
                    reach(i, c['move_id'], not c['button'])
                for r in own.reqs(c['req']):
                    if r[0] in m8.MOVE_PARAMS:
                        reach(i, r[1])
        for _, _, reactions in hitconds(own, mv['hit_condition']):
            if reactions is not None:
                for f in m8._REACTION_MOVES:
                    reach(i, own.tables['reactions'][reactions][f])
    added = sorted(added)
    # the dropped rows of his added moves' lists, by their place in his cancels (their targets may not be added: the
    # rebased rows would lead to the stance)
    dropped_rows = set()
    for i in added:
        for f in ('cancel', 'cancel2', 'cancel3', 'cancel4'):
            if om[i][f] is None:
                continue
            for j, c in own.iter_list('cancels', om[i][f], lambda c: c['direction'] == LIST_END):
                if c['direction'] in (GROUP, LIST_END) or c['button']:
                    continue
                r = own.resolve_alias(c['move_id']) if c['move_id'] >= 0x8000 else c['move_id']
                if r is not None and r < len(om) and dropped(i, r):
                    dropped_rows.add(j + len(base.tables['cancels']))

    m = Merged()
    for a in ('namebuf', 'animbuf', 'anim_offsets', 'anim_size', 'movelist', 'header'):
        setattr(m, a, copy.deepcopy(getattr(base, a)))
    m.code, m.character_name, m.own_prefix = own.code, own.code, own.own_prefix
    m.prefixes8 = (own.own_prefix, base.own_prefix)     # (both fighters' own move names: movenames, classify8)
    m.character_id = own.character_id
    m.aliases8, m.current_aliases8 = list(base.aliases8), list(base.current_aliases8)
    m.unknown_aliases, m.aliases = list(base.unknown_aliases), list(base.aliases)
    m.direct_aliases = copy.copy(base.direct_aliases)
    m.name_block = base.name_block + own.name_block
    m.offsets = dict(base.offsets)
    m.dropped = base.dropped + own.dropped
    m.rows8 = {}

    new_index = {o: len(bm) + n for n, o in enumerate(added)}

    def moves(v):
        if v >= 0x8000:
            return v                              # (the base's alias slots: its stance, round start, ...)
        if v in pairs:
            return pairs[v]
        if v in new_index:
            return new_index[v]
        return STANCE                             # (a move not added: only dropped rows lead to it)
    shift = {t: len(base.tables[t]) for t in m8.ORDER}
    m.tables = {}
    for t in m8.ORDER:
        if t != 'moves':
            m.tables[t] = [dict(r) for r in base.tables[t]] + [_rebase_row(r, t, shift, moves)
                                                               for r in own.tables[t]]
    for r in m.tables['requirements'][shift['requirements']:]:
        if r['condition'] in m8.MOVE_PARAMS:
            r['param'] = moves(r['param'])
    for r in m.tables['requirements'][:shift['requirements']]:      # (the base's own-fighter tests: the fighter's)
        if r['condition'] in OWNER_TESTS and r['param'] == base.character_id:
            r['param'] = own.character_id
    for p in m.tables['projectiles'][shift['projectiles']:]:
        for f, t in (('hit_condition', 'hit_conditions'), ('cancel', 'cancels')):
            if p.get(f) is not None:
                p[f] += shift[t]
        m8._projectile_raw(p)
    for t in ('extra_move_properties', 'move_begin_props', 'move_end_props'):     # (bank indices: merged_bank)
        for r in m.tables[t][shift[t]:]:
            if r['id'] in BANK_LIST_PROPS:
                r['value'] += lists[BANK_LIST_PROPS[r['id']]]
    m.tables['moves'] = []
    for i, mv in enumerate(bm):
        x = dict(mv)
        x['code8'], x['lengths8'] = base.code, base.name_lengths(i)
        m.tables['moves'].append(x)
    for o in added:
        x = _rebase_row(om[o], 'moves', shift, moves)
        x['name'] += base.name_block
        x['anim_name'] += base.name_block
        x['anim'] = ((x['anim'] & ~ANIM_FLAGS & 0xFFFFFFFF) + lists[0]) | (x['anim'] & ANIM_FLAGS)
        x['code8'], x['lengths8'] = own.code, own.name_lengths(o)
        m.tables['moves'].append(x)
    for new, source in spec.get('copies', {}).items():
        i = next((i for i, mv in enumerate(m.tables['moves']) if mv['name_key'] == canonical(source)), None)
        if i is None or any(mv['name_key'] == key(new) for mv in m.tables['moves']):
            raise InputError('no copy %s of the move %s: it is not there, or the key is taken' % (new, source))
        m.tables['moves'].append(dict(m.tables['moves'][i], name_key=key(new), move_key=key(new)))
    m.names, m.anim_names, m.banks = {}, {}, (None, None)
    m.added8 = dict(new_index)                  # {the fighter's move: its index here}
    m.pairs8 = dict(pairs)                      # {the fighter's move: the base's move it is}
    _index(m)
    m.set_names({})
    _Rules(m, own, shift, canonical, own_move, log).run(spec, drops, dropped_rows)
    _index(m)
    m.set_names({})
    for p in m.tables[m8.POSES]:
        p['move'] = m._by_key.get(p['name_key'])
    log('merged moveset: %d moves of %s whole, %d of %s\'s own added (%d of its moves are %s\'s)'
        % (len(bm), base.code, len(added), own.code, len(pairs), base.code))
    return m


def _index(m):
    m._by_key, m._by_move_key = {}, {}
    for i, mv in enumerate(m.tables['moves']):
        m._by_key.setdefault(mv['name_key'], i)
        m._by_move_key.setdefault(mv['move_key'], i)


# ---------------------------------------------------------------------------------------------------- the rules
class _Rules:
    def __init__(self, m, own, shift, canonical, own_move, log):
        self.m, self.own, self.shift, self.canonical, self.own_move, self.log = m, own, shift, canonical, own_move, log
        self.extras = {}
        self.late = None                           # (the definition's 'late': run)

    def move(self, ref):
        i = self.m._by_key.get(self.canonical(ref))
        if i is None:
            raise InputError('the merged moveset has no move %s' % ref)
        return i

    def target_key(self, row):
        t = self.m.resolve_alias(row['move_id'])
        return self.m.tables['moves'][t]['name_key'] if t is not None and t < len(self.m.tables['moves']) else None

    def extra(self, value):
        """The index of a cancel extra of that value (added if none has it)."""
        if value not in self.extras:
            t = self.m.tables['cancel_extras']
            found = next((i for i, r in enumerate(t) if r['value'] == value), None)
            if found is None:
                t.append({'value': value})
                found = len(t) - 1
            self.extras[value] = found
        return self.extras[value]

    def reqs(self, at):
        """A requirement list's rows (without its end)."""
        if at is None:
            return []
        return [dict(r) for _, r in self.m.iter_list('requirements', at, lambda r: r['condition'] == END_REQ)
                if r['condition'] != END_REQ]

    def put_reqs(self, rows):
        at = len(self.m.tables['requirements'])
        self.m.tables['requirements'] += [dict(r) for r in rows] + [
            {'condition': END_REQ, 'param': 0, 'param2': 0, 'param3': 0, 'param4': 0}]
        return at

    @staticmethod
    def req(condition, param=0):
        return {'condition': condition, 'param': param, 'param2': 0, 'param3': 0, 'param4': 0}

    def put_list(self, rows):
        at = len(self.m.tables['cancels'])
        self.m.tables['cancels'] += [dict(r) for r in rows]
        return at

    def own_list(self, ref):
        """The fighter's move's cancel list as the merged tables hold it (rows rebased)."""
        o = self.own.tables['moves'][self.own_move(ref)]
        if o['cancel'] is None:
            return []
        start = o['cancel'] + self.shift['cancels']
        return [r for _, r in self.m.iter_list('cancels', start, lambda c: c['direction'] == LIST_END)]

    def latches_used(self, rows):
        used = set()
        for r in rows:
            for q in self.reqs(r['req']):
                c = q['condition']
                if LATCH_REQ <= c < LATCH_REQ + LATCHES:
                    used.add(c - LATCH_REQ)
                if LATCH_SET <= c < LATCH_SET + 3 * LATCHES:
                    used.add((c - LATCH_SET) // 3)
        return used

    def run(self, spec, drops, dropped_rows=()):
        m = self.m
        self.late = spec.get('late')
        for i, mv in enumerate(m.tables['moves']):          # drops first: an added move's routers
            if mv['cancel'] is None:
                continue
            rows = list(m.iter_list('cancels', mv['cancel'], lambda c: c['direction'] == LIST_END))
            kept = [r for j, r in rows if r['direction'] in (GROUP, LIST_END) or r['button'] or
                    (j not in dropped_rows and (mv['name_key'], self.target_key(r)) not in drops)]
            if len(kept) != len(rows):
                mv['cancel'] = self.put_list(kept)
        for where, source, steps in spec.get('extend', ()):
            self.extend(where, source, steps)
        for rule in spec.get('rows', ()):
            self.new_row(rule)

    def extend(self, where, source, steps):
        m = self.m
        mv = m.tables['moves'][self.move(where)]
        rows = [dict(r) for r in _cancels(m, mv['cancel'])] or [
            {'direction': LIST_END, 'button': 0, 'req': None, 'extradata': self.extra(0x80), 'win_start': 0,
             'win_end': 0, 'start_frame': 0, 'move_id': STANCE, 'option': 0}]
        o = self.own_move(source, False)
        if o is None:                               # (the base's own move: its rows, in place)
            if self.canonical(source) != self.canonical(where):
                raise InputError('%s: rows come from the fighter\'s moves or the move itself' % source)
            in_place = True
        else:
            in_place = self.m.added8.get(o) == self.move(where)
        src = rows if in_place else self.own_list(source)
        free = sorted(set(range(LATCHES)) - self.latches_used(rows + src))
        latch_of = {}
        pressed = set()                            # (latch, value) the presses set
        out = []                                   # (rows to put first, when not in place)
        end_row = next((r for r in src if r['direction'] == LIST_END), None)      # (the rows' move's end)
        for target, inp, opts in steps:
            opts = opts or {}
            tk = self.canonical(target)
            chosen = [r for r in src if r['direction'] not in (GROUP, LIST_END) and self.target_key(r) == tk and
                      (opts.get('has') is None or opts['has'] in [q['condition'] for q in self.reqs(r['req'])])]
            if not chosen:
                raise InputError('the move %s has no row into %s' % (source, target))
            inputs = tuple(inp) if isinstance(inp, (tuple, list)) else (inp,)
            for r in chosen:
                new = dict(r)
                q = [x for x in self.reqs(r['req']) if x['condition'] not in opts.get('without', ())]
                for x in q:
                    x['condition'] = opts.get('latches', {}).get(x['condition'], x['condition'])
                made, copies = [], []
                if r['button'] and opts.get('press'):
                    direction, new['button'] = parse_input(opts['press'])
                    if direction:
                        new['direction'] = direction
                elif inp is not None and not r['button']:
                    direction, button = parse_input(inputs[0])
                    if any(LATCH_SET <= x['condition'] < LATCH_SET + 3 * LATCHES for x in q):
                        new['button'] = button                   # (it sets a latch: it is the press)
                        if direction:
                            new['direction'] = direction
                        pressed.update(((x['condition'] - LATCH_SET) // 3, x['param']) for x in q
                                       if LATCH_SET <= x['condition'] < LATCH_SET + 3 * LATCHES and
                                       not (x['condition'] - LATCH_SET) % 3)
                    else:
                        last = max(1, min(r['win_end'], max(r['start_frame'], r['win_start'])))
                        late = self.late_end(r, end_row) if self.late is not None and any(
                            x['condition'] in HELD_TEST for x in q) else None
                        if late is not None:            # ('late': tested to the transition, on the kept hit test)
                            last = new['win_end'] = late
                            for x in q:
                                x['condition'] = HELD_TEST.get(x['condition'], x['condition'])
                        for one in inputs:
                            if one not in latch_of:
                                if not free:
                                    raise InputError('the move %s has no latch left for %s' % (where, one))
                                k = free.pop(0)
                                d, b = parse_input(one)
                                latch_of[one] = k, {'direction': d, 'button': b,
                                                    'req': self.put_reqs([self.req(LATCH_SET + 3 * k, 1)]),
                                                    'extradata': self.extra(ACTION), 'win_start': 1, 'win_end': last,
                                                    'start_frame': 1, 'move_id': STANCE, 'option': 0}
                                made.append(latch_of[one][1])
                            k, press = latch_of[one]
                            press['win_end'] = max(press['win_end'], last)      # (one press for every row it plays)
                            pressed.add((k, 1))
                            copies.append([self.req(LATCH_REQ + k, 1)] + q)
                new['req'] = self.put_reqs(copies[0] if copies else q)
                more = [dict(new, req=self.put_reqs(c)) for c in copies[1:]]
                if in_place:
                    r.clear()
                    r.update(new)
                    out += made
                    if more:
                        at = rows.index(r) + 1
                        rows[at:at] = more
                else:
                    out += made + [new] + more
        # (the presses first: a press row runs its actions and stays, the rows after it still play)
        mv['cancel'] = self.put_list(out + rows)
        if not in_place and pressed:
            self.hits_of(where, mv, o, pressed)

    def late_end(self, r, end_row):
        """'late': the last frame a row with a press is tested (and its press taken): its transition frame - 1, or
        'late' frames past its own last frame when that is later; before the move's end."""
        end = max(r['win_end'], r['start_frame'] - 1, r['win_end'] + self.late)
        if end_row is not None and end_row['start_frame'] > r['win_end']:
            end = min(end, end_row['start_frame'] - 1)
        return end

    def switched(self, where, o):
        """Whether the fighter's own version of the base's move `where` goes into its copy o at frame 1 with no input
        and no condition but the fighter's own (Tekken 8 plays the copy for the fighter every time)."""
        own = self.own
        i = self.own_move(where, False)
        if i is None or i == o:
            return False
        for c in _cancels(own, own.tables['moves'][i]['cancel']):
            if c['direction'] in (GROUP, LIST_END) or c['button'] or c['win_start'] > 1:
                continue
            t = own.resolve_alias(c['move_id']) if c['move_id'] >= 0x8000 else c['move_id']
            if t == o and all(q[:2] in ((0, 0),) or q[0] in OWNER_TESTS[2:] and q[1] == own.character_id
                              for q in own.reqs(c['req'])):
                return True
        return False

    def hit_rows(self, start):
        """A hit-condition list's rows (to the one of no requirement)."""
        out, t = [], self.m.tables['hit_conditions']
        while start is not None and start < len(t):
            out.append(t[start])
            if not self.reqs(t[start]['req']):
                break
            start += 1
        return out

    def hit_key(self, row):
        """What a hit-condition row does: its requirements, damage and reactions (pushbacks and moves by content)."""
        m = self.m
        moves = m.tables['moves']
        rx = m.tables['reactions'][row['reactions']] if row['reactions'] is not None else {}
        out = []
        for name, link in LINKS['reactions']:
            v = rx.get(name)
            if link == 'pushbacks' and v is not None:
                p = m.tables['pushbacks'][v]
                at = p['extradata']
                extras = () if at is None else tuple(
                    e['value'] for e in m.tables['pushback_extras'][at:at + min(p['loops'], 64)])
                v = (p['duration'], p['displacement'], p['loops'], extras)
            elif link == 'move' and v is not None:
                t = m.resolve_alias(v) if v >= 0x8000 else v
                v = moves[t]['name_key'] if t is not None and t < len(moves) else ('alias', v)
            out.append(v)
        for name, _, _, link in m8.LAYOUTS['reactions'][1]:
            if link is None:
                out.append(rx.get(name))
        reqs = tuple(tuple(sorted(q.items())) for q in self.reqs(row['req']))
        return reqs, row['damage'], row['h_0c'], tuple(out)

    def hits_of(self, where, mv, o, pressed):
        """A press into the rows of the fighter's move o (a copy of mv): mv hits as o does, its hit conditions with
        the press's latch test first (Tekken 8's copy has its own: Angel Jin's d+1 keeps them standing for the next
        hit, Devil Jin's knocks down), then mv's own (no press: the base's move as it is). None when they hit alike."""
        start = self.own.tables['moves'][o]['hit_condition']
        if start is None:
            return
        theirs = self.hit_rows(start + self.shift['hit_conditions'])
        mine = self.hit_rows(mv['hit_condition'])
        if [self.hit_key(r) for r in theirs] == [self.hit_key(r) for r in mine]:
            return
        t = self.m.tables['hit_conditions']
        if self.late is not None and self.switched(where, o):      # ('late': the copy's hits, pressed or not)
            mv['hit_condition'] = len(t)
            t += [dict(r) for r in theirs]
            self.log('merge: %s hits as the fighter\'s #%d (its copy from frame 1 in Tekken 8)' % (where, o))
            return
        rows = []
        for k, value in sorted(pressed):
            for r in theirs:
                rows.append(dict(r, req=self.put_reqs([self.req(LATCH_REQ + k, value)] + self.reqs(r['req']))))
        mv['hit_condition'] = len(t)
        t += rows + [dict(r) for r in mine]
        self.log('merge: %s hits as the fighter\'s #%d once pressed (latch %s)'
                 % (where, o, ', '.join(str(k) for k, _ in sorted(pressed))))

    def new_row(self, rule):
        """A rule of 'rows': {'into': a move (else the stance's command groups), 'like': the base's move whose row
        (in that list, or in a group the stance reaches it through) gives the window, start frame and conditions
        unless 'window' / 'conds' are given, 'input', 'to': the target}."""
        m = self.m
        direction, button = parse_row_input(rule['input'])
        if not button and not rule.get('into'):
            raise InputError('%s: a direction alone only goes into a move' % rule['input'])
        target = self.move(rule['to'])
        like = self.move(rule['like']) if rule.get('like') else None
        if rule.get('into'):
            mv = m.tables['moves'][self.move(rule['into'])]
            rows = _cancels(m, mv['cancel'])
            model = next((r for r in rows if r['direction'] < 0x8000 and m.resolve_alias(r['move_id']) == like),
                         None) if like is not None else None
            mv['cancel'] = self.put_list([self.row(rule, model, direction, button, target)] +
                                         [dict(r) for r in rows])
            return
        if like is None:
            raise InputError('%s: a new row goes where the base enters a move (like) or into a move' % rule['input'])
        if rule.get('retarget'):
            self.retarget(rule['input'], like, direction, button, target)
            return
        moved, shadowed = {}, {}
        for mv in m.tables['moves']:
            start = mv['cancel']
            if start is None:
                continue
            if start not in moved:
                rows = _cancels(m, start)
                seen = [r for c in rows for r in (_group(m, c['move_id']) if c['direction'] == GROUP else [c])
                        if r['direction'] < 0x8000 and r['button']]
                into = [r for r in seen if m.resolve_alias(r['move_id']) == like]
                if not into:
                    moved[start] = None
                    continue
                # (the window and conditions of its row into `like` that holds the new input's direction, else of
                # the first: u/f+2+3 like Devil Jin's u/f+2 takes his u/f row, not his u/b one)
                model = next((r for r in into if direction and r['direction'] & direction), into[0])
                moved[start] = self.put_list([self.row(rule, model, direction, button, target)] +
                                             [dict(r) for r in rows])
                for r in seen:
                    t = m.resolve_alias(r['move_id'])
                    q = tuple(q[:2] for q in m.reqs(r['req']) if q[:2] != (0, 0))
                    if t != target and r['button'] == button and (not r['direction'] or not direction or
                                                                  r['direction'] & direction) and not self.never(q):
                        shadowed[t, q] = shadowed.get((t, q), 0) + 1
            if moved[start] is not None:
                mv['cancel'] = moved[start]
        if not any(v is not None for v in moved.values()):
            raise InputError('no move reaches move #%d by a press' % like)
        self.log('merge: %s -> %s in %d lists' % (rule['input'], m.move_name(target) or '#%d' % target,
                                                 sum(v is not None for v in moved.values())))
        for (t, q), n in sorted(shadowed.items()):
            self.log('merge: %s -> %s: in %d of them it comes before a row into %s%s' % (
                rule['input'], m.move_name(target) or '#%d' % target, n, m.move_name(t) or '#%d' % t,
                ' (requirements %s)' % list(q) if q else ''))

    def retarget(self, text, like, direction, button, target):
        """'rows' with 'retarget': every row (of a list or a command group) into move `like` pressed with exactly
        that direction and those buttons goes to `target` instead."""
        m = self.m
        n = 0
        for table in ('cancels', 'group_cancels'):
            for r in m.tables.get(table) or ():
                if r['direction'] < 0x8000 and r['button'] == button and r['direction'] == direction and \
                        m.resolve_alias(r['move_id']) == like:
                    r['move_id'] = target
                    n += 1
        if not n:
            raise InputError('%s: no row enters move #%d by that input' % (text, like))
        self.log('merge: %s -> %s instead of %s: %d rows' % (text, m.move_name(target) or '#%d' % target,
                                                           m.move_name(like) or '#%d' % like, n))

    def never(self, reqs):
        """Whether a requirement list is false for this fighter in TTT2 whatever happens: another fighter's own row,
        a Tekken 8-only state the converter makes false (Heat, ...)."""
        from ..convert.moveset import REQ_FALSE, REQ_T8ONLY
        own = self.m.character_id
        for c, v in reqs:
            if c in (220, 224) and v != own or c == 221 and v == own or c in REQ_FALSE['t8'] or \
                    c in REQ_T8ONLY and REQ_T8ONLY[c][0] == 'param' and v != REQ_T8ONLY[c][1]:
                return True
        return False

    def row(self, rule, model, direction, button, target):
        if model is None and ('window' not in rule):
            raise InputError('%s: no row into %s to take the window from' % (rule.get('into'), rule.get('like')))
        start, end, frame = rule['window'] if 'window' in rule else (model['win_start'], model['win_end'],
                                                                     model['start_frame'])
        if 'conds' in rule or model is None:
            req = self.put_reqs([self.req(COND[c]) if isinstance(c, str) else self.req(*c)
                                 for c in rule.get('conds', ())])
        else:
            req = self.put_reqs(self.reqs(model['req']))
        return {'direction': direction, 'button': button, 'req': req,
                'extradata': model['extradata'] if model is not None else self.extra(0), 'win_start': start,
                'win_end': end, 'start_frame': frame, 'move_id': target, 'option': 0}


# ---------------------------------------------------------------------------------------------------- the bank
def bank_lists(base_bank):
    """{key list: its length} of the base's bank (motbin.read_bank): where the fighter's indices start."""
    return {c: len(base_bank.keys[c]) for c in range(m8.CATEGORIES)}


def merged_bank(base_path, own_path, common_path, base_id, own_id, out_path, log=print):
    """Writes the bank the merged moveset indexes (its key lists: the base's, then the fighter's) to out_path: every
    entry of both banks (the base's first; a key both have once, the one with data), and where an entry is served by
    the shared bank for the base's fighter but not for this one, the shared animation itself; every entry's mask gets
    the fighter's bit. Kept when out_path is newer than its three sources."""
    from . import anmbin
    if os.path.exists(out_path) and all(os.path.getmtime(out_path) > os.path.getmtime(p)
                                        for p in (base_path, own_path, common_path)):
        return out_path
    b, o, com = anmbin.Bank(base_path), anmbin.Bank(own_path), anmbin.Bank(common_path)
    try:
        cats = []                                   # per category [(entry, source bank, its fighter)]
        for c in range(anmbin.CATEGORIES):
            have, rows = {}, []
            for bank, fid in ((b, base_id), (o, own_id)):
                for k in bank.keys(c):
                    e = bank.entry(c, k)
                    if k in have:
                        j = have[k]
                        if not rows[j][0].blob and e.blob:
                            rows[j] = (e, bank, fid)
                        continue
                    have[k] = len(rows)
                    rows.append((e, bank, fid))
            cats.append(rows)
        key_lists = [b.key_lists[c] + o.key_lists[c] for c in range(anmbin.CATEGORIES)]
        head = anmbin.HEADER_SIZE
        entry_at = []
        for rows in cats:
            entry_at.append(head)
            head += anmbin.ENTRY_SIZE * len(rows)
        key_at = []
        for keys in key_lists:
            key_at.append(head)
            head += 4 * len(keys)
        head = (head + 15) & ~15
        tmp = out_path + '.part'
        os.makedirs(os.path.dirname(out_path) or '.', exist_ok=True)
        copied = 0
        index = bytearray(head)
        struct.pack_into('<I', index, 0, head)
        struct.pack_into('<6I', index, 4, *[len(r) for r in cats])
        struct.pack_into('<6I', index, 0x1C, *[len(k) for k in key_lists])
        struct.pack_into('<6Q', index, 0x38, *entry_at)
        struct.pack_into('<6Q', index, 0x68, *key_at)
        with open(tmp, 'wb') as f:
            f.write(bytes(head))
            pos = head
            for c, rows in enumerate(cats):
                for j, (e, bank, fid) in enumerate(rows):
                    data, mask = None, list(e.mask)
                    if e.blob:
                        data = bank.blob(c, e.key)
                    else:
                        s = com.entry(c, e.key)
                        if s is not None and s.blob and s.serves(fid) and not s.serves(own_id):
                            data = com.blob(c, e.key)
                            copied += 1
                    blob = 0
                    if data:
                        blob = pos
                        f.write(data)
                        pos += len(data)
                    mask[own_id // 32] |= 1 << (own_id % 32)
                    struct.pack_into('<IIQQ8I', index, entry_at[c] + anmbin.ENTRY_SIZE * j, e.key, 0, blob, 0, *mask)
            for c, keys in enumerate(key_lists):
                struct.pack_into('<%dI' % len(keys), index, key_at[c], *keys)
            f.seek(0)
            f.write(index)
        os.replace(tmp, out_path)
    finally:
        for x in (b, o, com):
            x.close()
    log('merged animation bank: %s (%d shared animations copied in)' % (out_path, copied))
    return out_path
