"""Adds the Wii U version's Nintendo costumes to the Xbox 360 game files, from the player's own Wii U copy.

    python import_wiiu.py <copy.wua> <game folder> [--only jin,law] [--remove]

The game folder is the one with nrfo.bin and update\\data100.bin. Only update\\data100.* change (the first run keeps the
originals as data100.*.before-wiiu and every run starts from those), plus wiiu-costumes.txt, which the port reads.
--remove puts the originals back.

Each fighter's suit is one item of the Wii U item table (<code>.xml): position "upper and lower body", guest artist
type. It goes into the 360 item table under a new number, with the models, textures, skeletons and physics it names.
A file the 360 already has in the same pack is used as it is; the others get new numbers behind the pack's last.
"""
import argparse, collections, json, os, re, shutil, struct, sys, time
import numpy as np
import archive, bxml, bxmlw, conv
from wua import Wua

HERE = os.path.dirname(os.path.abspath(__file__))
FULL_BODY, GUEST = '上半身下半身', '作家コスチューム'
PICTURES = 0x8200C7D0
KIND = {'m': 7, 't': 8, 'b': 9, 'e': 9, 'g': 10, 'p': 11}      # item attribute -> pack type in the game's registry
NEW_TEXTURE_IDS = 0x104F0000
key_of, member = archive.key_of, archive.member_key


class Game:
    """The 360 files: the update archive first, then the disc's."""
    def __init__(self, folder):
        self.folder, self.at = folder, {}
        up = os.path.join(folder, 'update', 'data100')
        for e in ('bin', 'ofs'):
            if not os.path.exists(f'{up}.{e}.before-wiiu'):
                shutil.copy2(f'{up}.{e}', f'{up}.{e}.before-wiiu')
        self.up = up
        self.ofs, self.bin = (open(f'{up}.{e}.before-wiiu', 'rb').read() for e in ('ofs', 'bin'))
        for key, _, start, size in archive.parse_index(self.ofs):
            self.at.setdefault(key, (None, 0x100 + start, size))
        d = open(os.path.join(folder, 'nrfo.bin'), 'rb').read()
        for i in range(struct.unpack_from('>I', d, 0)[0]):
            off, size = struct.unpack_from('>II', d, 4 + i * 8)
            if size and os.path.exists(self.path(i)) and b'ofsi' in archive._chunks(d[off:off + size]):
                for key, _, start, length in archive.parse_index(d[off:off + size]):
                    self.at.setdefault(key, (i, 0x100 + start, length))
        self.files = {}

    def path(self, i):
        return os.path.join(self.folder, 'data%03d.bin' % i)

    def read(self, key, offset=0, size=None):
        i, start, length = self.at[key]
        size = length - offset if size is None else min(size, length - offset)
        if i is None:
            return self.bin[start + offset:start + offset + size]
        f = self.files.get(i) or self.files.setdefault(i, open(self.path(i), 'rb'))
        f.seek(start + offset)
        return f.read(size)

    def texture_ids(self):
        ids = set()
        for key, (_, _, length) in self.at.items():
            if length < 0x60:
                continue
            head = self.read(key, 0, 0x60)
            if head[:4] != b'NTXR':
                continue
            at = 0x10
            for k in range(struct.unpack_from('>H', head, 6)[0]):
                h = head[at:at + 0x50] if at + 0x50 <= len(head) else self.read(key, at, 0x90)
                total, header = struct.unpack_from('>I', h)[0], struct.unpack_from('>H', h, 12)[0]
                if header > len(h):
                    h = self.read(key, at, header)
                g = h.find(b'GIDX')
                if g >= 0:
                    ids.add(struct.unpack_from('>I', h, g + 8)[0])
                if not total:
                    break
                at += total
        return ids

    def write(self, new):
        o, b = self.ofs, bytearray(self.bin)
        own = {e[0]: e for e in archive.parse_index(self.ofs)}
        for key in set(new) & set(own):         # one of the update's own files: only one as long, in its place
            _, _, start, size = own[key]
            assert len(new[key]) == size, 'an update entry would be hidden'
            b[0x100 + start:0x100 + start + size] = new[key]
        new = {key: data for key, data in new.items() if key not in own}
        c = archive._chunks(o)
        (pi, si), (po, so) = c[b'ofsi'], c[b'ofsd']
        off = list(struct.unpack_from('>%dI' % (so // 4), o, po))
        off[-1], old, names = len(b) - 0x100, len(b), bytearray(o[pi:pi + si])
        for key, data in new.items():
            off[-1] |= len(data) % 16
            b += data + bytes(-len(data) % 16)
            off.append(len(b) - 0x100)
            names += struct.pack('>II', key, 0)
        spans = struct.pack('>%dI' % len(off), *off)
        n = (o[:pi - 8] + struct.pack('>I4s', len(names) + 8, b'ofsi') + names
             + struct.pack('>I4s', len(spans) + 8, b'ofsd') + spans + o[po + so:])
        at = b.index(b'imge') - 4
        struct.pack_into('>I', b, at, struct.unpack_from('>I', b, at)[0] + len(b) - old)
        for key, _, start, size in archive.parse_index(n)[-len(new):]:
            assert b[0x100 + start:0x100 + start + size] == new[key]
        for e, data in (('bin', b), ('ofs', n)):
            open(f'{self.up}.{e}.new', 'wb').write(data)
        for e in ('bin', 'ofs'):
            os.replace(f'{self.up}.{e}.new', f'{self.up}.{e}')
        return len(b)


class WiiU:
    def __init__(self, path):
        self.w, self.at = Wua(path), {}
        for name in self.w.files:
            if name.endswith('.ofs') and name[:-3] + 'bin' in self.w.files:
                for key, _, start, size in archive.parse_index(self.w.read(name)):
                    self.at.setdefault(key, (name[:-3] + 'bin', 0x100 + start, size))

    def read(self, key):
        name, start, size = self.at[key]
        return bytes(archive.unpack(self.w.read(name, start, size), key))


def textures(d):
    """[(offset, size)] of a texture file's pictures."""
    at, out = 0x10, []
    for _ in range(struct.unpack_from('>H', d, 6)[0]):
        size = struct.unpack_from('>I', d, at)[0]
        out.append((at, size))
        at += size
    return out


def texture_file(d, new_id):
    """A Wii U texture file (NTP3) as a 360 one: 16-bit byte order swapped, ids through new_id(id)."""
    assert d[:4] == b'NTP3'
    b = bytearray(d)
    b[:4] = b'NTXR'
    for at, _ in textures(d):
        size, header = struct.unpack_from('>IH', d, at + 8)
        p = at + header
        b[p:p + size] = np.frombuffer(d[p:p + size], np.uint8).reshape(-1, 2)[:, ::-1].tobytes()
        g = d.find(b'GIDX', at, p) + 8
        struct.pack_into('>I', b, g, new_id(struct.unpack_from('>I', d, g)[0]))
    return bytes(b)


def model_file(d, ids, unknown):
    """A Wii U model (NDP3) as a 360 one (NDXR), its texture ids through the map `ids`."""
    assert d[:4] == b'NDP3'
    seen = lambda j, v, p: unknown.update([(j, v)]) if (j, v) not in KNOWN and j not in (10, 11) else None
    b = bytearray(conv.nud(d, seen))
    for m in conv.mats(d):
        for k in range(struct.unpack_from('>H', d, m + 0xA)[0]):
            p = m + 0x20 + k * 0x18
            t = struct.unpack_from('>I', d, p)[0]
            if t in ids:
                struct.pack_into('>I', b, p, ids[t])
    return bytes(b)


def known_shaders(d):
    """A 360 model whose materials use shaders the 360 has.

    The suits brought one new shader, 0x2340xxxx (a plain cloth shader with a rim light). The 360's shader files hold its
    sibling 0x23600019, which reads one more value, NU_vReg_03; (0, 0, 0, 0.5) is what the game's own materials give it
    when they do not use it. Each such material is written again, with that value, before the polygon data.
    """
    old = [m for m in conv.mats(d) if struct.unpack_from('>H', d, m)[0] == 0x2340]
    if not old:
        return d
    clump, polys, verts, extra = struct.unpack_from('>4i', d, 0x10)
    names = 0x30 + clump + polys + verts + extra
    block, moved, name = bytearray(), {}, len(d) - names
    for m in old:
        moved[m] = 0x30 + clump + len(block)
        first = m + 0x20 + struct.unpack_from('>H', d, m + 0xA)[0] * 0x18
        end = first
        while struct.unpack_from('>I', d, end)[0]:
            end += struct.unpack_from('>I', d, end)[0]
        end += 0x10 + 4 * (struct.unpack_from('>I', d, end + 8)[0] & 0xFF)
        block += struct.pack('>HH', 0x2360, 0x0019) + d[m + 4:first]
        block += struct.pack('>IIII4f', 0x20, name, 4, 0, 0, 0, 0, 0.5) + d[first:end]
        block += bytes(-len(block) % 16)
    b = bytearray(d[:0x30 + clump] + block + d[0x30 + clump:] + b'NU_vReg_03\0')
    b += bytes(-len(b) % 16)
    struct.pack_into('>I', b, 4, len(b))
    struct.pack_into('>i', b, 0x10, clump + len(block))
    meshes = struct.unpack_from('>H', d, 0xA)[0]
    count = sum(struct.unpack_from('>H', d, 0x30 + i * 0x30 + 0x2A)[0] for i in range(meshes))
    for i in range(count):
        for j in range(4):
            p = 0x30 + meshes * 0x30 + i * 0x30 + 0x10 + 4 * j
            m = struct.unpack_from('>i', d, p)[0]
            if m in moved:
                struct.pack_into('>i', b, p, moved[m])
    return bytes(b)


class Importer:
    def __init__(self, game, wiiu):
        self.g, self.w, self.new = game, wiiu, {}
        self.packs = {(c, t): k for c, t, s, k in json.load(open(HERE + '/registry.json')) if s == 0 and k}
        self.fighters = json.load(open(HERE + '/fighters.json'))      # [code, picture file key] by select id
        self.next, self.same, self.done, self.effects = {}, {}, {}, None
        self.used = game.texture_ids()
        self.next_id, self.unknown, self.notes = NEW_TEXTURE_IDS, collections.Counter(), []

    def number(self, pack, kind, data):
        """The number under which `data` is a file of the 360 pack: an existing one with the same bytes, or a new one."""
        p = self.packs[pack, kind]
        if p not in self.same:
            last, sizes = -1, collections.defaultdict(list)
            for i in range(2000):
                k = member(p, i)
                if k in self.g.at:
                    last = i
                    sizes[self.g.at[k][2]].append(i)
            self.same[p], self.next[p] = sizes, last + 1
        for i in self.same[p][len(data)]:
            k = member(p, i)
            if (self.new[k] if k in self.new else self.g.read(k)) == data:
                return i
        i = self.next[p]
        while member(p, i) in self.g.at or member(p, i) in self.new:
            i += 1
        self.next[p] = i + 1
        self.new[member(p, i)] = data
        self.same[p][len(data)].append(i)
        return i

    def texture(self, pack, i):
        """(360 number, {old id: new id})"""
        if (pack, i) not in self.done:
            d = self.w.read(member(self.packs[pack, 8], i))
            plain, before = texture_file(d, lambda t: t), len(self.new)
            p = self.packs[pack, 8]
            n = self.number(pack, 8, plain)
            ids = {}
            if len(self.new) > before:                 # not a file the 360 has: ids that are taken get new ones
                def new_id(t):
                    if t not in self.used:
                        ids[t] = t
                    while t not in ids:
                        if self.next_id not in self.used:
                            ids[t] = self.next_id
                        self.next_id += 1
                    return ids[t]
                self.new[member(p, n)] = texture_file(d, new_id)
                self.used |= set(ids.values())
            self.done[pack, i] = n, ids
        return self.done[pack, i]

    def group(self, code, attrs):
        """An item's file group with 360 numbers."""
        out, ids = dict(attrs), {}
        for a in attrs:
            if a in ('ti', 'tci'):
                n, ids = self.texture('cmn' if a == 'tci' else code, int(attrs[a]))
                out[a] = str(n)
        for a in attrs:
            if a in ('Filename', 'ti', 'tci') or a[-1] != 'i':
                continue
            pack = 'cmn' if len(a) == 3 else code
            if a[0] not in KIND:
                raise ValueError('unknown file reference %s in %s' % (a, attrs))
            d = self.w.read(member(self.packs[pack, KIND[a[0]]], int(attrs[a])))
            if a[0] == 'm':
                d = known_shaders(model_file(d, ids, self.unknown))
            out[a] = str(self.number(pack, KIND[a[0]], d))
        return out

    def missing_effect(self, name):
        """An effect that no item of the 360 version names (the 360 keeps effects elsewhere than the Wii U)."""
        if self.effects is None:
            self.effects = set()
            for code, _ in self.fighters:
                self.effects |= set(re.findall(rb'[\w/]+\.alo', self.g.read(key_of(code + '.xml'))))
        return name.endswith('.alo') and name.encode() not in self.effects

    def fighter(self, select):
        code, picture = self.fighters[select]
        xml = key_of(code + '.xml')
        raw = self.g.read(xml)
        mine = bxml.parse(raw)[2]
        labels, numbers = {i[1]['label'] for i in mine}, [int(i[1]['index']) for i in mine]
        assert bxmlw.write(*bxmlw.read(raw)) == raw
        data = lambda i: next(k[1] for k in i[2] if k[0] == 'Data')
        suits = [i for i in bxml.parse(self.w.read(xml), 'utf-8')[2] if i[1]['label'] not in labels
                 and data(i)['EquipPos'] == FULL_BODY and data(i)['EquipType'] == GUEST]
        if len(suits) != 1:
            raise ValueError('%s: %d suits in the Wii U item table' % (code, len(suits)))
        g3, g8 = self.g.read(picture), self.w.read(picture)
        p3, p8 = textures(g3), textures(g8)
        if len(p3) > 2:
            return None                                # has a guest artist's costume already: no slot left
        number = max(numbers) + 1

        def element(e):
            name, attrs, kids = e
            for a in ('Filename', 'effect'):
                if name != 'Instance' and self.missing_effect(attrs.get(a, '')):
                    note = '%s: left out %s (not on the 360)' % (code, attrs[a])
                    if note not in self.notes:
                        self.notes.append(note)
                    return None
            if name == 'Group':
                attrs = self.group(code, attrs)
            elif name == 'Instance':
                attrs = dict(attrs, index=str(number))
            return name, list(attrs.items()), [k for k in map(element, kids) if k]
        suit = element(suits[0])
        table = bxmlw.append(raw, suit)
        # Where a held or worn part sits is a named entry of the table's second list; the suit's own ones come along.
        entry = lambda e: (dict(e[1])['Name'], dict(e[1])['Path'])
        uses = {entry(o) for m in suit[2] for q in m[2] for o in q[2] if o[0] == 'Offset'}
        have = {entry(e) for e in bxmlw.tree(raw, 'cp932', 1)[2]}
        theirs = {entry(e): e for e in bxmlw.tree(self.w.read(xml), 'utf-8', 1)[2]}
        for o in sorted(uses - have):
            table = bxmlw.append(table, theirs[o], 1)
        assert uses <= {entry(e) for e in bxmlw.tree(table, 'cp932', 1)[2]}
        assert bxml.parse(table)[2][:-1] == mine
        self.new[xml] = table
        at, size = p8[len(p3)]                         # the 360's pictures, then the suit's
        whole = texture_file(g8, lambda t: t)
        head = bytearray(g3[:0x10])
        struct.pack_into('>H', head, 6, len(p3) + 1)
        self.new[picture] = bytes(head) + b''.join(g3[a:a + n] for a, n in p3) + whole[at:at + size]
        return number


def main():
    a = argparse.ArgumentParser()
    a.add_argument('wiiu')
    a.add_argument('game')
    a.add_argument('--only')
    a.add_argument('--remove', action='store_true')
    a = a.parse_args()
    listing = os.path.join(a.game, 'wiiu-costumes.txt')
    if a.remove:
        up = os.path.join(a.game, 'update', 'data100')
        for e in ('bin', 'ofs'):
            os.replace(f'{up}.{e}.before-wiiu', f'{up}.{e}')
        if os.path.exists(listing):
            os.remove(listing)
        print('removed')
        return
    t = time.time()
    im = Importer(Game(a.game), WiiU(a.wiiu))
    print('files indexed, %.0f s' % (time.time() - t))
    only, lines, full = a.only and a.only.split(','), [], []
    for select, (code, _) in enumerate(im.fighters):
        if only and code not in only:
            continue
        number = im.fighter(select)
        if number is None:
            full.append(code)
        else:
            lines.append('%d %d' % (select, number))
    size = im.g.write(im.new)
    open(listing, 'w').write('# fighter (select id), the suit\'s number in its item table\n' + '\n'.join(lines) + '\n')
    print('%d suits, %d files, data100.bin %.0f MB, %.0f s' % (len(lines), len(im.new), size / 1e6, time.time() - t))
    print('no free slot:', ' '.join(full) or 'none')
    print('\n'.join(im.notes))
    if im.unknown:
        print('material values never seen in the games\' shared models:', dict(im.unknown))


RULES = {(j, v): x for j, v, x in json.load(open(HERE + '/mj.json')) if j not in (10, 11)}
RULES[107, 0x206] = 6                        # alpha test "greater or equal": GL's number here, the bare test on the 360
KNOWN = set(RULES)
conv.MJ.update(RULES)
if __name__ == '__main__':
    main()
