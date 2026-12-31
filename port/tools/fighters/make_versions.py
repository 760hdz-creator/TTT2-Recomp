"""make_versions.py <tekken 7> <tekken 8> <game> <data folder> [name ..]: golden_fist/ttt2char/characters/versions.json, for the developer.

Fills in what characters/versions.py needs for each Tekken 7 and Tekken 8 version of a fighter: the parts of the default costume, the
costume sets, how many intros and win poses, and which of his moves bound in TTT2. Names and paths only."""
import collections, importlib, json, os, re, string, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path[:0] = [os.path.join(HERE, 'golden_fist'), HERE]
OUT = os.path.join(HERE, 'golden_fist', 'ttt2char', 'characters', 'versions.json')
MOST = 14                                       # costumes a fighter can have in the chooser (convert/outfits.py)

# name: (his name, on the 2D screens, Tekken 7's id and code, our code, the costumes' prefix, TTT2's code and motion row, sex,
#        the face in the bust picture (eyes' centre x, y, eyes to chin), the same in CS_CH_L)
WHO = {
    'heihachi7': ('Heihachi Mishima', 'HEIHACHI', 8, 'hei', 'qhe', 'xb', 'hei', 13, 'male', (360, 270, 143), (640, 283, 150)),
    'paul7': ('Paul Phoenix', 'PAUL', 0, 'pau', 'qpu', 'xc', 'pau', 0, 'male', (340, 285, 142), (610, 284, 140)),
    'law7': ('Marshall Law', 'LAW', 1, 'law', 'qlw', 'xd', 'law', 1, 'male', (355, 264, 118), (620, 294, 130)),
    'king7': ('King', 'KING', 2, 'kin', 'qki', 'xf', 'kin', 3, 'male', (404, 216, 175), (624, 242, 172)),
    'yoshimitsu7': ('Yoshimitsu', 'YOSHIMITSU', 3, 'yos', 'qyo', 'xg', 'yos', 4, 'male', (358, 215, 195), (576, 230, 200)),
    'hwoarang7': ('Hwoarang', 'HWOARANG', 4, 'hwo', 'qhw', 'xh', 'hwo', 6, 'male', (405, 251, 145), (670, 286, 144)),
    'xiaoyu7': ('Ling Xiaoyu', 'XIAOYU', 5, 'xia', 'qxi', 'xj', 'xia', 7, 'female', (393, 249, 127), (660, 302, 128)),
    'jin7': ('Jin Kazama', 'JIN', 6, 'jin', 'qji', 'xk', 'jin', 9, 'male', (313, 262, 135), (600, 288, 136)),
    'bryan7': ('Bryan Fury', 'BRYAN', 7, 'bry', 'qbr', 'xl', 'bry', 12, 'male', (342, 191, 136), (634, 220, 140)),
    'kazuya7': ('Kazuya Mishima', 'KAZUYA', 9, 'kaz', 'qka', 'xm', 'kaz', 14, 'male', (300, 267, 127), (590, 300, 130)),
    'steve7': ('Steve Fox', 'STEVE', 10, 'ste', 'qst', 'xn', 'ste', 16, 'male', (295, 233, 144), (556, 280, 140)),
    'jack7': ('Jack-7', 'JACK-7', 11, 'jac', 'qja', 'xp', 'jac', 18, 'male', (336, 318, 140), (600, 320, 130)),
    'asuka7': ('Asuka Kazama', 'ASUKA', 12, 'ask', 'qas', 'xq', 'ask', 23, 'female', (258, 233, 131), (606, 292, 128)),
    'deviljin7': ('Devil Jin', 'DEVIL JIN', 13, 'dvj', 'qdv', 'xr', 'dvj', 26, 'male', (345, 289, 114), (620, 326, 118)),
    'feng7': ('Feng Wei', 'FENG', 14, 'fen', 'qfe', 'xs', 'fen', 28, 'male', (358, 238, 153), (610, 282, 138)),
    'lili7': ('Lili', 'LILI', 15, 'lil', 'qll', 'xt', 'lil', 30, 'female', (305, 238, 116), (600, 304, 116)),
    'dragunov7': ('Sergei Dragunov', 'DRAGUNOV', 16, 'dra', 'qdr', 'xv', 'dra', 31, 'male', (345, 204, 138), (610, 266, 138)),
    'leo7': ('Leo', 'LEO', 17, 'leo', 'qlo', 'xw', 'leo', 37, 'female', (342, 255, 113), (500, 326, 108)),
    'lars7': ('Lars Alexandersson', 'LARS', 18, 'lar', 'qla', 'xx', 'lar', 38, 'male', (355, 249, 136), (610, 308, 122)),
    'alisa7': ('Alisa Bosconovitch', 'ALISA', 19, 'asa', 'qaa', 'xz', 'asa', 39, 'female', (358, 267, 115), (620, 306, 104)),
    'nina7': ('Nina Williams', 'NINA', 28, 'nin', 'qni', 'yb', 'nin', 5, 'female', (382, 215, 127), (656, 282, 124)),
    'lee7': ('Lee Chaolan', 'LEE', 30, 'lee', 'qle', 'yc', 'lee', 15, 'male', (373, 233, 158), (620, 288, 152)),
    'bob7': ('Bob', 'BOB', 31, 'bob', 'qbo', 'yd', 'bob', 34, 'male', (382, 255, 136), (610, 286, 144)),
    'kuma7': ('Kuma', 'KUMA', 33, 'kum', 'qku', 'yf', 'kum', 11, 'male', (382, 176, 142), (590, 226, 138)),
    'panda7': ('Panda', 'PANDA', 34, 'pan', 'qpa', 'yg', 'pan', 32, 'female', (382, 249, 120), (570, 290, 130)),
    'eddy7': ('Eddy Gordo', 'EDDY', 35, 'edd', 'qed', 'yh', 'edd', 33, 'male', (364, 249, 151), (600, 310, 140)),
    'miguel7': ('Miguel Caballero Rojo', 'MIGUEL', 37, 'mig', 'qmi', 'yj', 'mig', 36, 'male', (464, 255, 136), (690, 304, 126)),
    'anna7': ('Anna Williams', 'ANNA', 45, 'ann', 'qan', 'yk', 'ann', 20, 'female', (464, 240, 129), (660, 310, 120)),
    'lei7': ('Lei Wulong', 'LEI', 46, 'lei', 'qli', 'yl', 'lei', 2, 'male', (404, 224, 167), (640, 266, 164)),
    'marduk7': ('Craig Marduk', 'MARDUK', 47, 'mar', 'qma', 'ym', 'mar', 17, 'male', (355, 273, 145), (600, 310, 146)),
    'armorking7': ('Armor King', 'ARMOR KING', 48, 'aki', 'qak', 'yn', 'aki', 29, 'male', (378, 200, 191), (610, 236, 184)),
    'julia7': ('Julia Chang', 'JULIA', 49, 'jul', 'qju', 'yp', 'jul', 10, 'female', (400, 231, 120), (670, 276, 112)),
    'zafina7': ('Zafina', 'ZAFINA', 51, 'zaf', 'qza', 'yq', 'zaf', 35, 'female', (291, 255, 131), (610, 284, 132)),
    'ganryu7': ('Ganryu', 'GANRYU', 52, 'gan', 'qga', 'yr', 'gan', 22, 'male', (405, 255, 155), (670, 286, 148)),
}
# the same for Tekken 8, whose codes and costumes are in tekken8/autodump.py ROSTER and its store; the base: TTT2's code, or the name of
# the added fighter from Tekken 7. The eyes' centre is in Makuai_Character_L's picture and in Character_Full's
WHO8 = {
    'paul8': ('Paul Phoenix', 'PAUL', 0, 'wpa', 'ys', 'pau', 'male', (850, 1175, 450), (750, 170, 96)),
    'law8': ('Marshall Law', 'LAW', 1, 'wlw', 'yt', 'law', 'male', (800, 1225, 435), (766, 280, 100)),
    'king8': ('King', 'KING', 2, 'wki', 'yv', 'kin', 'male', (980, 1145, 580), (764, 190, 150)),
    'yoshimitsu8': ('Yoshimitsu', 'YOSHIMITSU', 3, 'wyo', 'yw', 'yos', 'male', (785, 1260, 440), (740, 286, 104)),
    'hwoarang8': ('Hwoarang', 'HWOARANG', 4, 'whw', 'yx', 'hwo', 'male', (1000, 1260, 450), (896, 426, 100)),
    'xiaoyu8': ('Ling Xiaoyu', 'XIAOYU', 5, 'wxi', 'yz', 'xia', 'female', (965, 1260, 415), (750, 284, 90)),
    'jin8': ('Jin Kazama', 'JIN', 6, 'wji', 'jb', 'jin', 'male', (800, 1200, 450), (764, 210, 94)),
    'bryan8': ('Bryan Fury', 'BRYAN', 7, 'wbr', 'jc', 'bry', 'male', (875, 1150, 460), (750, 160, 110)),
    'kazuya8': ('Kazuya Mishima', 'KAZUYA', 8, 'wka', 'jd', 'kaz', 'male', (890, 1215, 485), (750, 226, 104)),
    'steve8': ('Steve Fox', 'STEVE', 9, 'wst', 'jf', 'ste', 'male', (750, 1340, 400), (600, 240, 110)),
    'jack8': ('Jack-8', 'JACK-8', 10, 'wja', 'jg', 'jac', 'male', (900, 1235, 425), (754, 290, 90)),
    'asuka8': ('Asuka Kazama', 'ASUKA', 11, 'was', 'jh', 'ask', 'female', (950, 1260, 350), (756, 210, 90)),
    'deviljin8': ('Devil Jin', 'DEVIL JIN', 12, 'wdv', 'jj', 'dvj', 'male', (900, 1275, 415), (756, 240, 90)),
    'feng8': ('Feng Wei', 'FENG', 13, 'wfe', 'jk', 'fen', 'male', (985, 1250, 425), (734, 484, 110)),
    'lili8': ('Lili', 'LILI', 14, 'wll', 'jl', 'lil', 'female', (915, 1200, 390), (750, 166, 88)),
    'dragunov8': ('Sergei Dragunov', 'DRAGUNOV', 15, 'wdr', 'jm', 'dra', 'male', (825, 1275, 435), (750, 166, 114)),
    'leo8': ('Leo', 'LEO', 16, 'wlo', 'jn', 'leo', 'female', (1075, 1190, 360), (846, 180, 90)),
    'lars8': ('Lars Alexandersson', 'LARS', 17, 'wla', 'jp', 'lar', 'male', (975, 1250, 345), (726, 256, 88)),
    'alisa8': ('Alisa Bosconovitch', 'ALISA', 18, 'waa', 'jq', 'asa', 'female', (915, 1200, 375), (746, 356, 94)),
    'claudio8': ('Claudio Serafino', 'CLAUDIO', 19, 'wcl', 'jr', 'claudio', 'male', (940, 1250, 375), (750, 180, 86)),
    'shaheen8': ('Shaheen', 'SHAHEEN', 20, 'wsh', 'js', 'shaheen', 'male', (975, 1190, 410), (740, 204, 86)),
    'nina8': ('Nina Williams', 'NINA', 21, 'wni', 'jt', 'nin', 'female', (725, 1175, 415), (714, 156, 94)),
    'lee8': ('Lee Chaolan', 'LEE', 22, 'wle', 'jv', 'lee', 'male', (900, 1290, 375), (744, 290, 84)),
    'kuma8': ('Kuma', 'KUMA', 23, 'wku', 'jw', 'kum', 'male', (790, 980, 540), (746, 236, 144)),
    'panda8': ('Panda', 'PANDA', 24, 'wpn', 'jx', 'pan', 'female', (925, 1135, 490), (746, 430, 200)),
    'zafina8': ('Zafina', 'ZAFINA', 25, 'wza', 'jz', 'zaf', 'female', (915, 1260, 375), (660, 296, 88)),
    'jun8': ('Jun Kazama', 'JUN', 27, 'wju', 'tb', 'jun', 'female', (815, 1210, 365), (776, 186, 100)),
    'raven8': ('Raven', 'RAVEN', 31, 'wra', 'tc', 'rav', 'male', (840, 1240, 410), (760, 250, 104)),
    'eddy8': ('Eddy Gordo', 'EDDY', 33, 'wed', 'td', 'edd', 'male', (885, 1225, 440), (746, 220, 100)),
    'lidia8': ('Lidia Sobieska', 'LIDIA', 34, 'wli', 'tf', 'lidia', 'female', (825, 1225, 390), (750, 256, 94)),
    'heihachi8': ('Heihachi Mishima', 'HEIHACHI', 35, 'whe', 'tg', 'hei', 'male', (910, 1250, 475), (750, 316, 100)),
    'anna8': ('Anna Williams', 'ANNA', 37, 'wnn', 'th', 'ann', 'female', (1125, 1165, 410), (864, 194, 90)),
    'fahkumram8': ('Fahkumram', 'FAHKUMRAM', 38, 'wfa', 'tj', 'fahkumram', 'male', (1260, 1090, 500), (820, 156, 124)),
    'armorking8': ('Armor King', 'ARMOR KING', 39, 'wak', 'tk', 'aki', 'male', (1000, 975, 550), (744, 150, 124)),
    'bob8': ('Bob', 'BOB', 42, 'wbo', 'tl', 'bob', 'male', (800, 1075, 400), (740, 180, 100)),
}
BUSTS = 'tk7_def', '7fr_def', '7fr_def_1'          # his Tekken 7 picture: the first there is
FOLDERS = {'face': 'fac', 'lower': 'bdl', 'upper': 'bdu', 'hair': 'har', 'face_hair': 'fah', 'head': 'hed', 'full_body': 'bdf',
           'full_head': 'hef', 'glasses': 'gla', 'hair_acc': 'oph', 'lower_acc': 'tail', 'extra': 'ext', 'base': 'ext'}
LEFT_OUT = 'exp_hood_off',                      # the other state of something worn (Marduk's hood: his pictures have it on)


def pictures(files, t7):
    """the names of a fighter's pictures: big in the versus screen, whole in the chooser, his name, his first costume's"""
    have = {f.split('/')[-1][:-7] for f in files if '/replaceimages/' in f and f.endswith('.uasset')}
    first = lambda *names: next(n for n in names if n in have).upper()
    return {'bust': first(*('vs_ch_l_%s_%s' % (t7, b) for b in BUSTS)), 'body': first('cs_ch_l_' + t7, 'cs_ch_l_%s_1' % t7),
            'title': first('cs_ch_name_' + t7, 'cs_ch_name_%s_1' % t7), 'slot': first('cs_ch_slot_%s_01' % t7, 'cs_ch_slot_%s_defaultcos1p' % t7)}


def bounding(d, tagsystem):
    """the names of a TTT2 moveset's moves that bound"""
    out = set()
    for i, m in enumerate(d.tables['moves']):
        if m['hit_condition'] is not None and any(tagsystem.has(d.tables, h['req'], tagsystem.BOUND) for h in tagsystem.hits(d.tables, m['hit_condition'])):
            out.add(d.move_name(i))
    return out


def bounds(d, own, prefix, tagsystem):
    """those of the fighter's own that are in the Tekken 7 moveset too"""
    return sorted(n for n in bounding(d, tagsystem) if n in own and n.startswith(prefix))


def worn(costume, store, t8, preset):
    try:
        return bool(costume.costume(store, t8, preset)['parts'])
    except Exception as error:
        print('   no costume', t8, preset, str(error)[:60])
        return False


def moves8(t8, old, before, tagsystem):
    """A returning fighter keeps the letters of his moves in Tekken 8 (King Kg_sKAM00_) while his intros and win poses go by
    his code there (pgn_s00) -> (those letters, the letters of his _Direct, the bound moves of TTT2 and of his Tekken 7 self
    that he still has); the first two None when his moves are not saved."""
    from ttt2char.tekken8 import autodump, motbin, movenames
    files = autodump.saved_files(t8, autodump.MOVESETS)
    if not files or not os.path.exists(files['motbin']):
        return None, None, []
    m = motbin.read(open(files['motbin'], 'rb').read(), open(files['fields'], 'rb').read(), t8)
    letters = [a + b for a in string.ascii_uppercase for b in string.ascii_lowercase + string.digits] + [t8.capitalize()]
    asked = sorted(before | (bounding(old, tagsystem) if old else set()))
    movenames.name_known(m, [(p + end).encode() for p in letters for end in ('_sKAM00_', '_Direct')] + [n.encode() for n in asked])
    has = {m.move_name(i) for i in range(len(m.tables['moves']))}
    one = lambda end: next((p for p in letters if p + end in has), None)
    return one('_sKAM00_'), one('_Direct'), [n for n in asked if n in has] or tornados(m)[:FEW_TORNADOS]


FEW_TORNADOS = 5            # as many moves as TTT2's fighters have that bound, about


def tornados(m):
    """the moves of a Tekken 8 moveset that cause a tornado, by their keys: where Tekken 8 extends a juggle TTT2 has its bound"""
    from ttt2char.convert import moveset
    from ttt2char.tekken8 import motbin
    reqs, hits, out = m.tables['requirements'], m.tables['hit_conditions'], []

    def asks(i):
        c = []
        while i is not None and i < len(reqs) and reqs[i]['condition'] != motbin.END_REQ:
            c.append(reqs[i]['condition'])
            i += 1
        return c
    for move in m.tables['moves']:
        i = move['hit_condition']
        while i is not None and i < len(hits):
            c = asks(hits[i]['req'])
            if moveset.SCREW['t8'] in c:
                out.append('key:%08x' % move['name_key'])
            if moveset.SCREW['t8'] in c or not c:
                break
            i += 1
    return list(dict.fromkeys(out))


def newcomer(name):
    """what a fighter Tekken 7 added (Claudio) says of himself, as a version's row"""
    try:
        d = importlib.import_module('ttt2char.characters.' + name)
    except ModuleNotFoundError:
        return {}
    return {'bounds': [n for n, bound in d.MOVESET.get('bounds', {}).items() if bound]}


def version8(store, rows, old, seven, tagsystem, shown, short, number, code, outfits, base, sex, bust, body):
    from ttt2char.tekken8 import autodump, costume
    t8 = autodump.ROSTER[number][0]
    prefix, direct, bound = moves8(t8, old(rows[base]) if rows.get(base) is not None else None, set(seven.get('bounds', ())), tagsystem)
    parts = costume.costume(store, t8, '1p')['parts']
    named = lambda pattern, *folder: [f.split('/')[-1].split('.')[0] for f in store.find(pattern)]
    shots = {n.split('_%s_' % t8)[1] for n in named('*/T_UI_CS_Character_Slot_%s_*.uasset' % t8)}
    presets = [p for p in ['1p', '2p'] + sorted(shots - {'1p', '2p'}) if worn(costume, store, t8, p)]      # (some have a picture alone)
    line = lambda kind: sorted({int(m[1]) for n in named('*/Play_%s_%s_*' % (t8, kind)) for m in [re.fullmatch(r'\w+_%s_(\d\d)' % kind, n)] if m})
    codes = {t8} | {m[1] for _, path in parts for m in [re.search(r'/SK_CH_(\w{3})_', path)] if m}
    hidden = sorted({n for c in codes for n in named('*/MI_CH_%s_*.uasset' % c) if re.search(r'tea(r)?line|(_|_blur_)ao(_devil)?$', n, re.I)})
    return dict(game=8, name=shown, short=short, id=number, tekken8=t8, code=code, outfits=outfits, base=base, row=rows.get(base), sex=sex,
                bust=bust, body=body, parts=[[t, path] for t, path in parts], presets=presets[:MOST], hidden=hidden, intros=line('sta'),
                wins=line('win'), prefix=prefix or seven.get('prefix') or t8.capitalize(),
                direct=direct or prefix or seven.get('prefix') or t8.capitalize(), bounds=bound)


def main(tekken7, tekken8, game, data, *names):
    os.environ['TTT2_DATA_DIR'] = data
    import game360
    game360.use(game)
    from ttt2char import importer, paths
    from ttt2char.convert import model, tagsystem
    from ttt2char.tekken7 import autodump as dump7, tkmvst
    from ttt2char.tekken7.material import short_ref
    from ttt2char.tekken7.pak import Paks
    from ttt2char.ttt2 import motbin
    archives, paks = game360.use(game)[0](), Paks(importer.tekken7_paks(tekken7), saved=dump7.FILES)
    files, saved = [str(x) for x in paks.index], tkmvst.saved_movesets(paths.movesets())
    with open(OUT, encoding='utf-8') as f:
        table = json.load(f)
    old = lambda row: motbin.read(archives.entry('data006', row))
    own_of = lambda all: collections.Counter(m[1] for n in all for m in [re.match(r'([A-Z][a-z0-9])_', n)] if m and m[1] != 'Co').most_common(1)[0][0]
    all_names = lambda d: {d.move_name(i) for i in range(len(d.tables['moves']))}
    rows = {v[6]: v[7] for v in WHO.values()} | {'jun': 42, 'rav': 27}
    eight = [n for n in names or WHO8 if n in WHO8]
    if eight:
        from ttt2char import source
        store = source.open_tekken8(tekken8).store
        for name in eight:
            table[name] = version8(store, rows, old, table.get(name[:-1] + '7') or newcomer(name[:-1]), tagsystem, *WHO8[name])
            print(name, [t for t, _ in table[name]['parts']], table[name]['presets'], table[name]['intros'], table[name]['wins'], table[name]['prefix'], table[name]['direct'], table[name]['bounds'])
    for name in names or WHO:
        if name in WHO8:
            continue
        shown, short, number, t7, code, outfits, donor, row, sex, bust_face, body_face = WHO[name]
        art = pictures(files, t7)
        voice = next(m[1] for f in files for m in [re.search(r'/voice/%s/([a-z0-9]+)_s\d\d\.uasset$' % t7, f)] if m)
        sets = '/Game/Character/Item/Sets/%s/CS_%s_' % (t7.upper(), t7.upper())
        parts = []
        for item in model.costume_items(paks, sets + 'DefaultCos1P', follow=True):
            ref = short_ref(item.get('SourceSkeletalMesh'))
            if ref and item.get('MeshType') in (None, 'SkeletalMeshAnim'):
                path = ref.split('.')[0]
                tag, have = FOLDERS[re.search(r'/Meshes/\w+/(\w+)/', path)[1].lower()], [t for t, _ in parts]
                if path.endswith(LEFT_OUT):
                    continue
                parts.append((tag if tag not in have else next(e for e in ('ex1', 'ex2', 'ex3') if e not in have), path))      # (Alisa's arms)
        presets = sorted({m[1] for f in files for m in [re.search(r'/sets/%s/cs_%s_(\w+)\.uasset$' % (t7, t7), f)] if m})
        presets = [p for p in presets if not p.startswith('defaultcos')]
        shots = {m[1] for f in files for m in [re.search(r'/cs_ch_slot_%s_(\w+)\.uasset$' % t7, f)] if m}
        presets = ['DefaultCos1P', 'DefaultCos2P'] + [p for p in presets if p in shots]
        lines = {k: sorted(int(m[1]) for f in files for m in [re.search(r'/voice/%s/%s_%s(\d\d)\.uasset$' % (t7, voice, k), f)] if m) for k in 'sw'}
        mine = all_names(tkmvst.read(saved[number])) if number in saved else None      # not saved yet: named as in TTT2, no bounds
        own = own_of(mine or all_names(old(row)))
        table[name] = dict(game=7, name=shown, short=short, id=number, tekken7=t7, code=code, outfits=outfits, base=donor, row=row, sex=sex,
                           prefix=own, voice=voice, bust=[art['bust'], bust_face], body=[art['body'], body_face], title=art['title'], slot=art['slot'], parts=parts, presets=presets[:MOST],
                           intros=lines['s'], wins=lines['w'], bounds=bounds(old(row), mine, own + '_', tagsystem) if mine else [])
        print(name, {k: v for k, v in table[name].items() if k in ('presets', 'intros', 'wins', 'bounds')}, len(parts), 'parts')
        if len(presets) > MOST:
            print('   left out:', presets[MOST:])
    with open(OUT, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(table, f, indent=1)


main(*sys.argv[1:])
