"""Puts converted fighters into the Xbox 360 game: <game>/update/added (an archive for each), <game>/update/data100 (what they
share), added-fighters.txt and <game>/fighters.

The packs are the converter's (Petexy's Golden-Fist-Launcher, MIT), made with game360.py from the player's own games. Here their
files become the 360's again, get the numbers of the fighter's place, and are written to archives the game reads after its own.
Costumes of the Wii U version that are in the archive stay. The runtime side is port/src/runtime/kernel/added_fighters*.cpp."""
import io, json, os, shutil, struct, sys, wave

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'wiiu_costumes'))
import bxmlw
import game360
import import_wiiu as W

MOST = 45                       # places of their own on the select screen (added_fighters.cpp kPlaces)
ALL = 120                       # with the versions of TTT2's own fighters, which share his place (kMostFighters: 128)
LIMIT = 2 ** 31                 # an archive's offsets are signed 32 bit numbers
KEYS = 'added-fighters.keys'    # in <game>/update: the archive entries that are ours, for the next time and for the launcher
PORTRAITS = 0x6CCDFC60

# The numbers the converter gives a pack's files for its place (model.py GIDX_BASE >> 12, outfits.py, art.py, voice.py)
BODY, OUTFIT, PREVIEW, OUR_PREVIEW, SOUND = 0x10408, 0x10500, 0xCD, 0x74, 1000


def read(*path):
    with open(os.path.join(*path), 'rb') as f:
        return f.read()


# ---- the Wii U's file forms -> ours
def item_table(d):
    """an item table (UTF-8) as ours (cp932)"""
    head, nodes, attrs, pool, gap = bxmlw.read(d)
    new, at = bytearray(), {}

    def text(o):
        if o not in at:
            at[o] = len(new)
            new.extend(pool[o:pool.index(b'\0', o)].decode('utf-8').encode('cp932') + b'\0')
        return at[o]
    nodes = [[text(n[0])] + n[1:] for n in nodes]
    attrs = [(text(a), text(b)) for a, b in attrs]
    new.extend(bytes(-len(new) % 16))
    return bxmlw.write(head, nodes, attrs, bytes(new), gap)


def ours(d):
    if d[:4] == b'NTP3':
        return W.texture_file(d, lambda t: t)
    if d[:4] == b'NDP3':
        return W.known_shaders(W.model_file(d, {}, {}))
    if d[:4] == b'BXML':
        return item_table(d)
    return d


def portraits(d):
    """the container of the big portraits"""
    b = bytearray(d)
    for i in range(struct.unpack_from('>I', d)[0]):
        o, size = struct.unpack_from('>II', d, 4 + 8 * i)
        if d[o:o + 4] == b'NTP3':
            b[o:o + size] = ours(d[o:o + size])
    return bytes(b)


def with_textures(old, add):
    """our texture file with those of a new one behind its own"""
    add, at = ours(add), 16
    n, m = (struct.unpack_from('>H', d, 6)[0] for d in (old, add))
    for _ in range(n):
        at += struct.unpack_from('>I', old, at)[0]
    at = (at + 15) & ~15
    return old[:6] + struct.pack('>H', n + m) + old[8:at] + add[16:] + old[at:]


# ---- the numbers of a place: two fighters with the same ones would draw each other's skin or stay silent
def texture_ids(d):
    at = 16
    for _ in range(struct.unpack_from('>H', d, 6)[0]):
        yield d.index(b'GIDX', at) + 8
        at += struct.unpack_from('>I', d, at)[0]


def texture_id(t, a, b):
    page, rest = t >> 12, t & 0xFFF
    if page == BODY + a:
        page = BODY + b
    elif OUTFIT + 16 * a <= page < OUTFIT + 16 * a + 16:
        page += 16 * (b - a)
    elif page >= BODY:
        raise ValueError('texture %x is not one of place %d' % (t, a))
    return page << 12 | rest


def moved(d, a, b):
    """a model or texture file of place a as one of place b"""
    o = bytearray(d)
    if d[:4] == b'NTXR':
        places = list(texture_ids(d))
    elif d[:4] == b'NDXR':
        places = [m + 0x20 + 0x18 * k for m in W.conv.mats(d) for k in range(struct.unpack_from('>H', d, m + 0xA)[0])]
    else:
        places = ()
    for p in places:
        struct.pack_into('>I', o, p, texture_id(struct.unpack_from('>I', d, p)[0], a, b))
    return bytes(o)


def moveset(d, a, b):
    from ttt2char.ttt2 import motbin
    tables = motbin.read(d).tables
    want = sum(r['id'] == 0x8180 and r['value'] >> 8 == 64 + a
               for t in ('extra_move_properties', 'move_begin_props', 'move_end_props') for r in tables[t])
    old, new = (struct.pack('>IBBB', 0x8180, 0, 0, 64 + n) for n in (a, b))
    if d.count(old) != want:
        raise ValueError('the moveset names its place %d times, not %d' % (d.count(old), want))
    return d.replace(old, new)


def preview(d, a, b):
    """The costume pictures. The converter counts on from the highest number of the game it reads: 0x73 in ours, 0xCC in the
    Wii U's. Always from the Wii U's here, so that they stay clear of the pictures of the Wii U costumes."""
    o = bytearray(d)
    for p in texture_ids(d):
        t, = struct.unpack_from('>I', d, p)
        for base in (OUR_PREVIEW, PREVIEW):
            if t == base + a:
                t = PREVIEW + b
                break
            if 0 <= t - base - 128 - 16 * a < 16:
                t += PREVIEW - base + 16 * (b - a)
                break
        else:
            raise ValueError('costume picture %x is not one of place %d' % (t, a))
        struct.pack_into('>I', o, p, t)
    return bytes(o)


def sound(d, a, b):
    j = d.rindex(b'BINF')
    p = j + 8 + struct.unpack_from('<I', d, j + 4)[0] - 4
    n, = struct.unpack_from('<I', d, p)
    if not 0 <= n - SOUND - 4 * a < 4:
        raise ValueError('sound bank %d is not one of place %d' % (n, a))
    o = bytearray(d)
    struct.pack_into('<I', o, p, n + 4 * (b - a))
    return bytes(o)


# ---- one fighter
def name_call(start, code, donor, clip):
    """the select screen's bank with the fighter's name call -> (bank, its tone). No clip: the donor's is heard."""
    from ttt2char.ttt2 import nus3bank
    bank = nus3bank.Bank(start)
    names = {bank.name(i): i for i in range(len(bank.tones))}
    link = names['sel_syvo_name_' + donor]
    tone = bank.renamed(link, 'sel_syvo_name_' + code)
    if clip is None:
        n = bank.append(tone)
        return bank.write(), n
    with wave.open(io.BytesIO(clip)) as w:
        form = w.getframerate(), w.getnchannels(), w.getnframes()
    for at, i in bank.links(link):
        j = bank.append(bank.renamed(i, bank.name(i).replace('_' + donor, '_' + code)), audio=clip)
        bank.replace(j, clip, *form)
        struct.pack_into('<I', tone, at, j)
    n = bank.append(tone)
    return bank.write(), n


def marked(d, props):
    """The corners of an object say in their weights which object they are (added_fighters_props.cpp): the game may number the
    bones anew."""
    lines = [x for x in (l.split() for l in props.splitlines()) if x[:1] in (['prop'], ['held'], ['puppet'])]
    for n in sorted({int(x[1]) for x in lines}):
        old, new = (struct.pack('>4I4f', *[n] * 4, 1 - w, w, 0, 0) for w in (0, n / 1024))
        if ['puppet', str(n)] in [x[:2] for x in lines]:
            old, new = old[:24], new[:24]                  # (its third and fourth weight: its own joints)
        if not d.count(old):
            raise ValueError('object %d has no corners' % n)
        d = d.replace(old, new)
    return d


def weapons(ini, bones=None):
    """his weapons' lines; bones: his skeleton, whose places of the weapons that hit are written too, for the costumes without them"""
    from ttt2char.ttt2 import bone
    out, s = '', bone.read(bones) if bones else None
    number = lambda n: next((i for i, name in enumerate(s['names']) if name.replace('cha:', '').startswith('OPT%d_' % n)), None)
    for w in ini.get('weapons', '').split():
        x = w.split(':') + [''] * 7
        if x[5] or x[6]:
            raise ValueError('weapon %s: channels and anchors are not known here' % w)
        points = [p.split('>')[:2] if '>' in p else (p, p) for p in x[2].split(',') if p]
        out += 'weapon %s %s %d%s\n' % (x[0], x[1], int(x[3]) if x[3] else -1, ''.join(' %s>%s' % tuple(p) for p in points))
        i = number(800 + int(x[0])) if s and points else None
        if i is not None and s['parent'][i] == int(x[1]):
            m = bone.local_matrix(s, i)
            out += ' bind %s %s\n' % (x[0], ' '.join('%.7g' % (v + 0.) for v in list(m[:3, :3].T.ravel()) + list(m[:3, 3])))
            for p, _ in points:
                j = number(850 + int(p))
                if j is not None and s['parent'][j] == i:
                    out += ' at %s %s %s\n' % (x[0], p, ' '.join('%.7g' % (v + 0.) for v in s['t'][j]))
    # worn: what the properties of TTT2's own fighter of his name show (+n) and hide (-n) of these weapons when that one wears this body
    for w in ini.get('worn', '').split():
        x = w.split(',')
        out += 'worn %s %s %s\n' % (x[0], x[1], ' '.join(x[2:]))
    return out + ('rest %s\n' % ini['rest_summons'] if 'rest_summons' in ini else '')


NUMBERS = None                  # build: {pack: its fighter's number}


def numbered(packs):
    """[(number, pack)]. A fighter's id is 64 + its number, and its files carry the number. build's `numbers` make it the fighter's
    place among everyone the importer knows (import_fighters.ORDER), so that it is the same on every PC whichever fighters are
    installed there: two players with different sets can then fight with the ones both have (the room's roster,
    ultimate_online.cpp). Without them it is the place among the packs."""
    return [(NUMBERS[p] if NUMBERS else k, p) for k, p in enumerate(packs)]


def settings(pack):
    with open(os.path.join(pack, 'character.ini'), encoding='utf-8') as f:
        return dict(l.strip().split(' = ', 1) for l in f if ' = ' in l)


def fighter(pack, place, archives, start, extra, packs):
    """-> (archive entries, the lines for added-fighters.txt, the select screen's bank); extra: the folder for loose files"""
    from ttt2char.ttt2 import nut
    k, ini = W.key_of, settings(pack)
    code, donor, made, new = ini['code'], ini['donor'], int(ini.get('slot', 0)), {}
    has = lambda *f: os.path.exists(os.path.join(pack, *f))
    listed = lambda *f: sorted(os.listdir(os.path.join(pack, *f))) if has(*f) else ()
    props = read(pack, 'props.txt').decode() if has('props.txt') else ''
    for x in ('nud', 'nut', 'bon', 'mop', 'xml', 'motion', 'moveset', 'mvl'):
        if x != 'mop' or has(code + '.mop'):
            new[k('%s.%s' % (code, x))] = ours(read(pack, '%s.%s' % (code, x)))
    new[k(code + '.moveset')] = moveset(new[k(code + '.moveset')], made, place)
    for x in ('nud', 'nut'):
        new[k('%s.%s' % (code, x))] = moved(new[k('%s.%s' % (code, x))], made, place)
    new[k(code + '.nud')] = marked(new[k(code + '.nud')], props)
    if archives.has(k(donor + '.havok.xml')):              # some of our fighters have none (Lars)
        new[k(code + '.havok.xml')] = archives.raw(k(donor + '.havok.xml'))
    for n in ('se_Chr_', 'rm_Dst_', 'rm_Dwi_'):
        name = '%s%s.nus3bank' % (n, code)
        new[k(name)] = sound(game360.bank_back(read(pack, name)), made, place)
    start, call = name_call(start, code, donor, read(pack, 'source', 'name_call.wav') if os.path.exists(os.path.join(pack, 'source', 'name_call.wav')) else None)
    text = '%s %s %d\nvoice %s' % (code, donor, 1 if ini['sex'] == 'female' else 2, ini['chr_tones'])
    for n in ('voice_extra', 'sound_extra'):
        tones = [int(x) for x in ini.get(n, '').split()]
        if tones != list(range(tones[0], tones[0] + len(tones)) if tones else ()):
            raise ValueError('%s are not one behind the other' % n)
        text += ' %d %d' % ((tones or [0])[0], len(tones))
    text += ' %d\n' % call
    if has('colours.json'):
        for n, (a, b) in json.loads(read(pack, 'colours.json')).items():
            text += 'colour %s %s\n' % (n, ' '.join('%.5f' % x for x in a + b))
    if 'body' in ini:
        text += 'giant %s %s\n' % (ini['body'], ini['camera'])
    if has('shop.bxml'):                       # (wardrobe.SHOP_FILE: Customize has garments for it)
        text += 'wardrobe\n'
    to = os.path.join(extra, code)
    if 'gauge' in ini:
        text += 'gauge %s\n' % ini['gauge']
        os.makedirs(to, exist_ok=True)
        shutil.copyfile(os.path.join(pack, 'gauge', 'gauge.ini'), os.path.join(to, 'gauge.ini'))
        picture = nut.decode(nut.read(read(pack, 'gauge', 'gauge.nut'))['textures'][0])
        with open(os.path.join(to, 'gauge.rgba'), 'wb') as f:
            f.write(struct.pack('<II', picture.shape[1], picture.shape[0]) + picture.tobytes())
    text += weapons(ini, read(pack, code + '.bon')) + props + version_line(code) + face_lines(code, read(pack, code + '.bon'), archives, packs)
    # his other costumes: bodies of their own under codes of their own (the first is the body above)
    others = ini.get('outfits', '').split()[1:]
    for c in others:
        for x in ('nud', 'nut', 'bon', 'mop', 'xml'):
            new[k('%s.%s' % (c, x))] = moved(ours(read(pack, '%s.%s' % (c, x))), made, place)
    if others:
        text += ' outfits %s\n' % ' '.join(others)
    for f in listed('puppets'):
        os.makedirs(to, exist_ok=True)
        shutil.copyfile(os.path.join(pack, 'puppets', f), os.path.join(to, f))
    for kind in ('model', 'texture', 'bone', 'mop'):
        for f in listed('parts', kind):
            new[W.member(k('%s/parts/%s' % (code, kind)), int(f.split('.')[0]))] = moved(ours(read(pack, 'parts', kind, f)), made, place)
    for f in listed('art'):
        d = read(pack, 'art', f)
        d = ours(badged(d, code) if f == 'costumes.nut' else d)
        new[k('%s/art/%s' % (code, f))] = preview(d, made, place) if f == 'costumes.nut' else d
    for folder, folders, files in os.walk(os.path.join(pack, 'alo')):
        folders.sort()
        for f in sorted(files):
            p = os.path.join(folder, f)
            d, name = ours(read(p)), os.path.relpath(p, pack).replace(os.sep, '/')
            # (a costume is a body under a code of its own, and the game names a body's effect files after its code: without
            # them under each costume's code, a fighter in any costume but his first had no fireball, mist or trail)
            for c in [code] + others:
                new[k('%s/%s' % (c, name))] = d
    return new, text, start


def cells_of(codes):
    """{number: place in the select grid, or None for another version of a fighter who has a cell: it is chosen in his costume
    list} of the fighters with these codes, by the rule of added_fighters.cpp (Load)"""
    from ttt2char import characters
    known = {d.CODE: d for d in map(characters.definition, characters.CHARACTERS)}
    own = {c for c in codes if c in known and not getattr(known[c], 'VERSION', 0)}
    cells, n = {}, 0
    for k, c in enumerate(codes):
        d = known.get(c)
        if d and getattr(d, 'VERSION', 0) and (d.BASE in own or d.BASE not in known):
            cells[k] = None
        else:
            cells[k], n = n, n + 1
    return cells


def version_of(code):
    """the definition of another version of a fighter, else None"""
    from ttt2char import characters
    return next((d for d in map(characters.definition, characters.CHARACTERS) if d.CODE == code and getattr(d, 'VERSION', 0)), None)


def version_line(code):
    d = version_of(code)
    return ' version %d %s\n' % (d.VERSION, d.BASE) if d else ''


def face_lines(code, bones, archives, packs):
    """how far a version's face joints are from those of the fighter it is a version of (TTT2's, or one of the added: packs), for the
    costumes the versions share"""
    from ttt2char.convert import skeleton
    from ttt2char.ttt2 import bone
    d = version_of(code)
    added = next((p for p in packs if d and settings(p)['code'] == d.BASE), None)
    if not d or not added and not archives.has(W.key_of(d.BASE + '.bon')):      # (the fighter is not there: no costumes to share)
        return ''
    places = []
    for b in (bones, read(added, d.BASE + '.bon') if added else archives.read_name(d.BASE + '.bon')):
        s = bone.read(b)
        names = [n[4:] if n.startswith('cha:') else n for n in s['names']]
        places.append(np.array([s['t'][names.index(j)] for j in skeleton.FACE], np.float64))
    away = places[0] - places[1]
    if np.abs(away).max() < 0.05:
        return ''
    return ''.join(' face %d %s\n' % (k, ' '.join('%.2f' % v for v in away[k:k + 4].ravel())) for k in range(0, len(away), 4))


def badged(pictures, code):
    """a version's costume pictures, each with the number of its game"""
    from ttt2char.ttt2 import nut
    d = version_of(code)
    if not d:
        return pictures
    made = [nut.make_texture(badge(nut.decode(t), d.VERSION), t['gidx'], t['fmt'], mips=len(t['mips'])) for t in nut.read(pictures)['textures']]
    return nut.write(made)


# the pictures of each of the game's fighters' costume list, by his code (keys at 0x8200C7D0 by id)
LISTS = dict(x.split('=') for x in """
    pau=2d96fbc0 law=f7285e1a lei=b36935ef kin=b32c170a yos=0d442ac3 nin=e11438ad hwo=867847cc xia=674a0688
    chr=ee8ff04b jin=155b1cbe jul=1b8f8d3e kum=8098af3a bry=9d65eb13 hei=472611fc kaz=ca1fa425 lee=7699d8ee
    ste=2f85e5f7 mar=99bfdade mok=ce454e5d jac=01985a62 rog=9a234f7b ann=0a5978fc wan=ff0163dd gan=98dfff13
    ask=7df1e6c9 bru=58950612 bae=bd37e1a5 dvj=4264716d rav=fda99039 fen=a539b6b1 aki=e8b4355f lil=0c4b7ae4
    dra=ae25026a edd=153d6728 bob=351d5cc5 zaf=aea649dc mig=ddec4041 leo=3c29c04f lar=3fc8d16a asa=3741fe68
    ji8=a20826d5 ogr=d87928ea jun=614fde5e pan=3aa65d53 uju=156924a4 knm=e9895d62 sli=05f08800 flw=efc6128a
    mih=5fbcd790 cbt=c054268d ang=07491a8d mic=286ce681 pja=d2313a41 alx=a831bbd5 gre=6a4dbe37 vio=8845c3b4
    bcv=d7bfadfc seb=552fe8d9 tig=2faa995c
""".split())


def badge(rgba, digit):
    """a costume picture with the number of the game it is from in its corner"""
    from PIL import Image, ImageDraw, ImageFont
    im = Image.fromarray(rgba).convert('RGBA')
    size = max(12, im.width // 3)
    draw, font = ImageDraw.Draw(im), ImageFont.load_default(size)
    x0, y0, x1, y1 = draw.textbbox((0, 0), str(digit), font=font, stroke_width=max(1, size // 10))
    draw.text((im.width - (x1 - x0) - size // 5 - x0, size // 6 - y0), str(digit), font=font, fill=(255, 210, 60, 255),
              stroke_width=max(1, size // 10), stroke_fill=(0, 0, 0, 255))
    return np.asarray(im)


def version_lists(packs, archives, costumes, files):
    """The lists of the fighters with other versions: the versions' pictures first, then their own as they are.
    costumes: the Wii U costumes' files, files(code, name): one of an added fighter's -> {key: our file}"""
    from ttt2char import characters
    from ttt2char.ttt2 import nut
    known = {d.CODE: d for d in map(characters.definition, characters.CHARACTERS)}
    codes = [settings(p)['code'] for p in packs]
    lists = {}
    for k, cell in cells_of(codes).items():
        if cell is not None:
            continue
        d = known[codes[k]]
        t = nut.read(read(packs[k], 'art', 'costumes.nut'))['textures'][0]
        lists.setdefault(d.BASE, []).append(nut.make_texture(badge(nut.decode(t), d.VERSION), 0x10E00000 + k, t['fmt'], mips=len(t['mips'])))
    new = {}
    for code, pictures in lists.items():
        key = int(LISTS[code], 16) if code in LISTS else None
        own = files(code, 'art/costumes.nut') if key is None else costumes.get(key) or archives.disc(key)
        new[W.key_of('versions/%s.nut' % code)] = with_textures(ours(nut.write(pictures)), own)
    return new


def shop_list(packs, archives):
    """Customize's shop list with a Fighter element for every pack that has one of its own (its donor's rows that it can
    wear, made by the converter), under the fighter's id -> {key: the list}"""
    from ttt2char.convert import wardrobe
    from ttt2char.ttt2 import bxml
    if not archives.has(wardrobe.SALE_KEY):
        return {}
    fighters = bxml.parse(archives.read(wardrobe.SALE_KEY))
    known = len(fighters)
    for place, p in numbered(packs):
        if os.path.exists(os.path.join(p, wardrobe.SHOP_FILE)):
            for own in bxml.parse(read(p, wardrobe.SHOP_FILE)):
                fighters.append(dict(own, attrs=[(k, str(64 + place) if k == 'id' else v) for k, v in own['attrs']]))
    return {wardrobe.SALE_KEY: bxml.write(fighters)} if len(fighters) > known else {}


GRID_SCRIPT, GRID_MOVES = 0xB43EB78F, 0x4615C394       # the menus' cursor class (source), Customize's menu (compiled)
GRID_COLUMNS, GRID_ROWS = 26, 4                        # the cursor's columns and rows once ours are in (the game: 22 and 3)


def _grid_moves():
    """Customize's four cursor moves as compiled: (bytes, offset of the number in them, the number for our grid)"""
    def move(axis, back, limit):
        own, least = bytes([0x2E, 1, 0, axis]), bytes([3, 2, 0]) if back else bytes([3, 2, limit])
        return (own + bytes([3, 2, 1, 0x0E if back else 0x0D, 0, 1, 2, 3, 0, 0x2F, 0, 0, axis]) + own + least
                + (bytes([0x1F, 1, 2, 3]) if back else bytes([0x1F, 2, 1, 3])) + bytes([0x1D, 0, 0, 6, 0, 0x0D, 3, 0])
                + bytes([limit if back else 0, 0x2F, 0, 0, axis]))
    out = []
    for axis, old, ours in ((0, 21, GRID_COLUMNS - 1), (1, 2, GRID_ROWS - 1)):
        out.append((move(axis, True, old), 36, ours))               # below 0: to the last
        out.append((move(axis, False, old), 23, ours))              # past the last: to 0
    return out


def customize_grid(packs, archives, log=print):
    """Customize's character grid is a menu script's: a cursor over 22 columns and 3 rows that names the fighter of
    a cell. Ours has the added fighters' cells too, for those whose pack has a shop list: the new columns after the
    game's (22 and 23 right of them, 24 and 25 left), the new top row as row 3. Both files keep their length.
    -> {key: file}, none when the game's scripts are not the ones this knows"""
    import re
    from ttt2char import pack as packs_of
    from ttt2char.convert import wardrobe
    if not (archives.has(GRID_SCRIPT) and archives.has(GRID_MOVES)):
        return {}
    source, moves = (archives.stored(*archives.where[k]) for k in (GRID_SCRIPT, GRID_MOVES))
    cells = cells_of([settings(p)['code'] for p in packs])
    new_row = packs_of.needs_new_row(k for k in cells.values() if k is not None)
    table = [[-1] * GRID_COLUMNS for _ in range(GRID_ROWS)]
    for k, (number, p) in enumerate(numbered(packs)):
        at = packs_of.place(cells[k]) if cells[k] is not None else None
        if at is None or at['column'] is None or not os.path.exists(os.path.join(p, wardrobe.SHOP_FILE)):
            continue
        c, r = at['column'], at['grid_row']
        table[GRID_ROWS - 1 if r < 0 else r][GRID_COLUMNS + c if c < 0 else c - 1 if c > 11 else c] = 64 + number
    start, end = source.find(b'global::CharacterSelectCursor : class'), source.find(b'global::CharacterSelect : singleton')
    body = source[start:end]
    first, rest = body.find(b'GetCursorPosX( x )'), body.find(b'CursorSetCharacter( x, y, strPrefix )')
    parts = body[:first], body[first:rest], body[rest:]
    last = b'return chr_line[y][x];'
    if start < 0 or end < start or not 0 <= first < rest or parts[2].count(last) != 1:
        log('Customize: the menu script is not the one the importer knows; the added fighters stay out of its grid')
        return {}
    ours = """GetCursorPosX( x )
{
c : x;
if ( c > 23 ) { c = c - 26; }
px : -523 + c * 48;
if ( c > 10 ) { px = px + 40; }
return px;
}
GetCursorPosY( y )
{
%s
}
AddedFighter( x, y )
{
add_line : [
%s
];
return add_line[y][x];
}
IsFocusableCharacter( x, y )
{
if ( x < 0 || x > 25 || y < 0 || y > 3 ) { return false; }
if ( y == 3 || x > 21 || ( y == 0 && ( x < 3 || x > 17 ) ) ) { return GetFighterID( x, y ) >= 0; }
if ( y == 0 ) { if ( lib::MNcheckFighterRelease( GetFighterID( x, y ) ) ) { return true; } else { return false; } }
return true;
}
""" % ('if ( y > 2 ) { return 148 - 65; }\nreturn 148 + y * 65;' if new_row else 'return 148 - 65 + y * 65;',
       ',\n'.join('[ %s ]' % ', '.join(map(str, row)) for row in table))
    # The port hears the cell the cursor is set on and says which fighter a cell means now: a version of its fighter, once
    # the player has gone to one (MNgetFighterFromModelNo with numbers no model has; added_fighters.cpp, CustomizeAsked).
    named = (b'id : -1; if ( y > 2 || x > 21 || ( y == 0 && ( x < 3 || x > 17 ) ) ) { id = AddedFighter( x, y ); } '
             b'else { id = chr_line[y][x]; } return lib::MNgetFighterFromModelNo( -200000 - id );')
    head = re.match(rb'CursorSetCharacter\( x, y, strPrefix \)\s*\{', parts[2])
    if not head:
        log('Customize: the menu script is not the one the importer knows; the added fighters stay out of its grid')
        return {}
    told = b' lib::MNgetFighterFromModelNo( -100000 - GetFighterID( x, y ) );'
    text = parts[0] + ours.replace('\n', '\r\n').encode() + head.group(0) + told + parts[2][head.end():].replace(last, named)
    # the same length: the lines' indentation goes, what is missing then is spaces at the end
    if len(text) > len(body):
        text = re.sub(rb'\n[ \t]+', b'\n', text)
    if len(text) > len(body):
        text = re.sub(rb'[ \t]*//[^\n]*(?=\r\n)', b'', text)
    if len(text) > len(body):
        log('Customize: the grid does not fit the menu script; the added fighters stay out of its grid')
        return {}
    source = source[:start] + text + b' ' * (len(body) - len(text)) + source[end:]
    for old, at, number in _grid_moves():
        if moves.count(old) != 1:
            log('Customize: the menu is not the one the importer knows; the added fighters stay out of its grid')
            return {}
        k = moves.index(old) + at
        moves = moves[:k] + bytes([number]) + moves[k + 1:]
    return {GRID_SCRIPT: source, GRID_MOVES: moves}


def shared_pictures(packs, archives, log=None):
    """the pictures all added fighters share: names, cells, portraits, the fight's display -> {key: our file}"""
    from ttt2char import characters, pack as packs_of, shared
    from ttt2char.convert import art
    known = {d.CODE: d for d in map(characters.definition, characters.CHARACTERS)}
    listed = []
    for place, p in numbered(packs):
        listed.append((place, known[settings(p)['code']], p))
    sources, _ = shared.own_sources(listed, lambda d: None)
    cells = cells_of([settings(p)['code'] for p in packs])
    cells = {place: cells[k] for k, (place, _) in enumerate(numbered(packs))}
    from ttt2char.convert import wardrobe
    # (Customize's grid shows without colours the fighters it stays closed to: those whose pack has no shop list)
    closed = {d.CODE for _, d, p in listed if not os.path.exists(os.path.join(p, wardrobe.SHOP_FILE))}
    files = art.shared_files(lambda d: sources[d.CODE], archives, None, [(place, d) for place, d, _ in listed], log=log,
                             new_row=packs_of.needs_new_row(k for k in cells.values() if k is not None), cells=cells,
                             closed=closed)
    new = {}
    for name, d in files.items():
        if not name.startswith('keys/'):
            continue
        key = int(name[5:13], 16)
        if name.endswith('.add'):
            new[key] = with_textures(archives.disc(key), d)
        else:
            new[key] = portraits(d) if key == PORTRAITS else d
    return new


# ---- the game folder
def entries(folder, kept='', own=''):
    """the files {key: bytes} of the update archive, or of the added fighter `own`'s"""
    name = os.path.join('added', own) if own else 'data100'
    index = os.path.join(folder, 'update', name + '.ofs' + kept)
    d = read(folder, 'update', name + '.bin' + kept)
    return {key: d[0x100 + at:0x100 + at + size] for key, _, at, size in W.archive.parse_index(read(index))}


def write_archive(game, path, new):
    """<path>.bin and .ofs with these files {key: bytes}, headed as the game's own update archive"""
    chunks = lambda d: W.archive._chunks(d)
    index, head = (read(game, 'update', 'data100.' + e) for e in ('ofs', 'bin'))
    c = chunks(index)
    b, off, names = bytearray(head[:0x100]), [], bytearray()
    for key, data in new.items():
        off.append(len(b) - 0x100 | len(data) % 16)
        b += data + bytes(-len(data) % 16)
        names += struct.pack('>II', key, 0)
    if len(b) >= LIMIT:
        raise ValueError('%s needs more than 2 GB' % os.path.basename(path))
    off.append(len(b) - 0x100)
    (names_at, _), (offsets_at, offsets_size) = c[b'ofsi'], c[b'ofsd']
    n = (index[:names_at - 8] + struct.pack('>I4s', len(names) + 8, b'ofsi') + names
         + struct.pack('>I4s', 4 * len(off) + 8, b'ofsd') + struct.pack('>%dI' % len(off), *off) + index[offsets_at + offsets_size:])
    at = b.index(b'imge', 0, 0x100) - 4
    struct.pack_into('>I', b, at, struct.unpack_from('>I', b, at)[0] + len(b) - len(head))
    for key, _, start, size in W.archive.parse_index(n):
        if b[0x100 + start:0x100 + start + size] != new[key]:
            raise ValueError('an archive came out wrong')
    for e, d in (('bin', b), ('ofs', n)):
        with open('%s.%s' % (path, e), 'wb') as f:
            f.write(d)


def others(game):
    """What is in the update archive that is neither the game's nor ours: the Wii U costumes."""
    kept = os.path.join(game, 'update', 'data100.ofs.before-wiiu')
    if not os.path.exists(kept):
        return {}
    own, keys = entries(game, '.before-wiiu'), os.path.join(game, 'update', KEYS)
    mine = {int(x, 16) for x in read(keys).split()} if os.path.exists(keys) else set()
    if not mine and os.path.exists(os.path.join(game, 'added-fighters.txt')):
        raise ValueError('This game has added fighters this importer did not make. Remove them first.')
    return {key: d for key, d in entries(game).items() if key not in own and key not in mine}


def build(game, packs, log=print, numbers=None, absent=()):
    """These packs, in this order, are the game's added fighters from now on. All or nothing: the game changes at the end.
    numbers: each pack's number (numbered), rising; absent: [(number, code, donor)] of the fighters that are not installed, whose
    numbers the list keeps."""
    global NUMBERS
    from ttt2char.convert import subtitles
    NUMBERS = dict(zip(packs, numbers)) if numbers else None
    if numbers and (len(set(numbers)) != len(packs) or list(numbers) != sorted(numbers) or set(numbers) & {n for n, _, _ in absent}):
        raise ValueError('the fighters\' numbers are not in order, or one is there twice')
    own = sum(version_of(settings(p)['code']) is None for p in packs)
    if own > MOST or max([len(packs)] + [n + 1 for n in numbers or ()] + [n + 1 for n, _, _ in absent]) > ALL:
        raise ValueError('%d fighters, %d with a place of their own: there is room for %d and %d' % (len(packs), own, ALL, MOST))
    costumes, update = others(game), os.path.join(game, 'update')
    archives = game360.use(game)[0]()
    new, seen, lines, text, listed_files = {}, set(), {}, {n: '%s %s 1\n absent\n' % (c, d) for n, c, d in absent}, {}
    extra = os.path.join(game, 'fighters.new')
    own = os.path.join(update, 'added.new')
    for folder in (extra, own):
        shutil.rmtree(folder, ignore_errors=True)
    os.makedirs(own)
    start_key = W.key_of('se_Slt_StartChar.nus3bank')
    start = archives.disc(start_key)
    for place, p in numbered(packs):
        files, more, start = fighter(p, place, archives, start, extra, packs)
        if set(files) & seen:
            raise ValueError('two fighters have the same file')
        seen |= set(files)
        write_archive(game, os.path.join(own, settings(p)['code']), files)
        pictures = W.key_of('%s/art/costumes.nut' % settings(p)['code'])
        if pictures in files:
            listed_files[pictures] = files[pictures]
        text[place] = more
        lines[64 + place] = subtitles.read_lines(p)
        log('%s: %d files' % (settings(p)['code'], len(files)))
    text = '# code donor sex, numbers 1\n' + ''.join(text[n] for n in sorted(text))
    new[start_key] = start
    new[subtitles.KEY] = subtitles.table(archives.disc(subtitles.KEY), lines, subtitles.glyph_codes(archives.disc(subtitles.FONT)))
    new.update(shared_pictures(packs, archives, log))
    new.update(shop_list(packs, archives))
    new.update(customize_grid(packs, archives, log))
    new.update(version_lists(packs, archives, costumes, lambda code, name: listed_files[W.key_of('%s/%s' % (code, name))]))
    archives.close()
    both = (set(new) | seen) & set(costumes)
    if both:
        raise ValueError('%d files are both of a fighter and of a costume' % len(both))
    size = os.path.getsize(os.path.join(update, 'data100.bin' + ('.before-wiiu' if costumes else '')))
    size += sum((len(d) + 15) & ~15 for part in (new, costumes) for d in part.values())
    if size >= LIMIT:
        raise ValueError('What the fighters share needs %.2f GB, the game takes 2 GB. Choose fewer.' % (size / 2 ** 30))
    # from here on the game changes: without its list first, so that a game stopped in between has no fighters, not broken ones
    listed = os.path.join(game, 'added-fighters.txt')
    if os.path.exists(listed):
        os.remove(listed)
    with open(os.path.join(update, KEYS), 'w', newline='\n') as f:
        f.write(''.join('%08x\n' % key for key in new))
    W.Game(game).write({**new, **costumes})
    shutil.rmtree(os.path.join(update, 'added'), ignore_errors=True)
    os.rename(own, os.path.join(update, 'added'))
    shutil.rmtree(os.path.join(game, 'fighters'), ignore_errors=True)
    if os.path.isdir(extra):
        os.rename(extra, os.path.join(game, 'fighters'))
    with open(listed + '.new', 'w', newline='\n') as f:
        f.write(text)
    os.replace(listed + '.new', listed)


def remove(game):
    """no added fighters any more; the Wii U costumes stay"""
    update, costumes = os.path.join(game, 'update'), others(game)
    for f in ('added-fighters.txt',):
        if os.path.exists(os.path.join(game, f)):
            os.remove(os.path.join(game, f))
    if costumes:
        W.Game(game).write(costumes)
    elif os.path.exists(os.path.join(update, 'data100.ofs.before-wiiu')):
        for e in ('bin', 'ofs'):
            os.replace(os.path.join(update, 'data100.%s.before-wiiu' % e), os.path.join(update, 'data100.' + e))
    if os.path.exists(os.path.join(update, KEYS)):
        os.remove(os.path.join(update, KEYS))
    shutil.rmtree(os.path.join(update, 'added'), ignore_errors=True)
    shutil.rmtree(os.path.join(game, 'fighters'), ignore_errors=True)
