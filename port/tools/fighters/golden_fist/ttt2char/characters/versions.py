"""The Tekken 7 and Tekken 8 versions of fighters Tekken Tag Tournament 2 has itself (8gram Labs, not of Golden Fist Launcher).

Each is a fighter of his own with his own moves, body and voice, and the donor all added fighters of his sex have. What such a definition says is
the same for all but names and paths, so it is made here from a line of versions.json (written by make_versions.py from the
names in the player's games; no data of theirs). FIXES holds what a fighter needs beyond that."""
import json
import os
import types

from ..tekken8 import motbin

_ITEM, _UI = '/Game/Character/Item', '/Game/UI_Common/Texture2D/ReplaceImages'

# Material templates: Jun's, as for every added fighter (they are only shaders)
_TEMPLATES = {
    'skin': ('jun.nud', 'ude_A_O_OBJ', 0),
    'mouth': ('jun.nud', 'cha:kao_O_OBJ', 0),
    'eye': ('jun.nud', 'cha:kao_O_OBJ', 2),
    'overlay': ('jun.nud', 'cha:kao_O_OBJ', 7),
    'cloth': (0xD4F28D09, 'jun_upb_1p_b', 0),
    'hair': (0x5F412CA4, 'jun_hed_1p', 1),
    'colour': (0xD4F28D09, 'jun_upb_1p_b', 2),
    'colour_alpha': (0xD4F28D09, 'jun_upb_1p_b', 1),
}
# part -> the bone its mesh is bound to as a whole, draw order
_PARTS = {'bdf': ('KOSHI_jnt', 0), 'fac': ('ATAMA_Joint', 0), 'bdl': ('KOSHI_jnt', 1), 'bdu': ('MUNE2_jnt', 2), 'hed': ('ATAMA_jnt_assist', 3),
          'hef': ('ATAMA_jnt_assist', 3), 'fah': ('ATAMA_jnt_assist', 4), 'har': ('ATAMA_jnt_assist', 5), 'gla': ('ATAMA_jnt_assist', 6),
          'oph': ('ATAMA_jnt_assist', 7), 'tail': ('KOSHI_jnt', 8), 'ext': ('KOSHI_jnt', 9), 'ex1': ('MUNE2_jnt', 10), 'ex2': ('MUNE2_jnt', 11), 'ex3': ('MUNE2_jnt', 12)}

_PARTS8 = {'bdf': ('KOSHI_jnt', 0), 'fac': ('ATAMA_Joint', 2), 'har': ('ATAMA_jnt_assist', 3), 'fah': ('ATAMA_jnt_assist', 4), 'hed': ('ATAMA_jnt_assist', 5),
           'hef': ('ATAMA_jnt_assist', 5), 'gla': ('ATAMA_jnt_assist', 6), 'ex0': ('KOSHI_jnt', 7)}

# Objects (convert/weapons.py). Tekken 7 keeps them in a mesh of their own, all drawn at once, and its moves show and hide
# them with properties that TTT2 has too under other numbers (0x8230 .. 0x8233, 0x823b and 0x81a4 there).
_SAWS = _ITEM + '/Meshes/asa/Base/asa_base/Meshes/SK_CH_asa_exp_1P'
_SAWS8 = '/Game/Character/Item/model/unique/mnt/extra/mnt_exp_1p/meshes/SK_CH_mnt_exp_1p_msl'
_KATANA = _ITEM + '/Meshes/yos/extra/yos_exp_1p/Meshes/SK_CH_yos_exp_1p'
_NGUN = '/Game/Demo/Ingame/Model/Props/ngun/meshes/SK_CH_ngun'
_SALMON = '/Game/Demo/Ingame/Model/Props/salmon/meshes/SK_CH_salmon'
_RAILGUN = '/Game/Demo/Ingame/Model/Props/railgun/meshes/SK_CH_railgun'
_WINGS = _ITEM + '/Meshes/dvj/extra/dvj_exp_1p/Meshes/SK_CH_dvj_exp_1p'
FIXES = {                       # {name: {field: value}}; a dict's entries are added to the field's
    # Alisa: 0 and 1 the saws, 2 and 3 the rockets' fins on her forearms, 4 and 5 the pack on her back she
    # flies with
    'alisa7': {
        'WEAPONS': [
            {'mesh': _SAWS, 'draw': True, 'bone': 'ATH_alisa_chainsaw_left', 'parent': 'UDE_L_jnt', 'pair': None, 'summon': 0,
             'points': {0x51: 63}},
            {'mesh': _SAWS, 'draw': True, 'bone': 'ATH_alisa_chainsaw_right', 'parent': 'UDE_R_jnt', 'pair': None, 'summon': 1,
             'points': {0x52: 63}},
            {'mesh': _SAWS, 'draw': True, 'bone': 'ATH_wing_L', 'parent': 'UDE_L_jnt', 'pair': None, 'summon': 2},
            {'mesh': _SAWS, 'draw': True, 'bone': 'ATH_wing_R', 'parent': 'UDE_R_jnt', 'pair': None, 'summon': 3},
            {'mesh': _SAWS, 'draw': True, 'bone': 'ATH_alisa_burnier_back1', 'parent': 'MUNE2_jnt', 'pair': None, 'summon': 4},
            {'mesh': _SAWS, 'draw': True, 'bone': 'ATH_alisa_burnier_back2', 'parent': 'MUNE2_jnt', 'pair': None, 'summon': 5},
        ],
        'SUMMON_ROWS': {0x8387: {2: ((4, True), (5, True))}, 0x8388: {2: ((4, False), (5, False))},
                        0x8389: {0: ((0, True),), 1: ((1, True),), 2: ((0, True), (1, True))},
                        0x838a: {0: ((0, False),), 1: ((1, False),), 2: ((0, False), (1, False))},
                        0x8392: {42: ((2, True),), 43: ((2, False),), 44: ((3, True),), 45: ((3, False),)}},
        # TTT2's own Alisa in this body: her moves' 0x8232 n shows a saw, 0x8233 n hides it, 0x8230 2 / 0x8231 2 the pack (seen in the
        # game: Aa_chainsaw, her stance's Co_Change_Kam, Aa_TsStep_chain). (property, value, changes)
        # The fins: her 0x823b takes Tekken 7's 0x8392 values in the same moves (Aa_missileP_n, Aa_roleP_n, Aa_spiral).
        'WORN': ((0x8232, 0, ('+0',)), (0x8232, 1, ('+1',)), (0x8233, 0, ('-0',)), (0x8233, 1, ('-1',)),
                 (0x8230, 2, ('+4', '+5')), (0x8231, 2, ('-4', '-5')),
                 (0x823b, 42, ('+2',)), (0x823b, 43, ('-2',)), (0x823b, 44, ('+3',)), (0x823b, 45, ('-3',))),
        'WITHOUT': (_SAWS,)},
    # Alisa of Tekken 8: the same six objects in one mesh of her costume (its bones ATH_mnt_*), which was drawn whole: saws and
    # pack always out. Her moves show and hide them with properties of her own, in Tekken 7's order (0x84d0 .. 0x84db for its
    # 0x8387 .. 0x8392; her leg thrusters, values 0 and 1 of the first two, are in no mesh).
    'alisa8': {
        'WEAPONS': [
            {'mesh': _SAWS8, 'bone': 'ATH_mnt_L_chainsaw', 'parent': 'UDE_L_jnt', 'still': True, 'summon': 0},
            {'mesh': _SAWS8, 'bone': 'ATH_mnt_R_chainsaw', 'parent': 'UDE_R_jnt', 'still': True, 'summon': 1},
            {'mesh': _SAWS8, 'bone': 'ATH_mnt_L_armwing', 'parent': 'UDE_L_jnt', 'still': True, 'summon': 2},
            {'mesh': _SAWS8, 'bone': 'ATH_mnt_R_armwing', 'parent': 'UDE_R_jnt', 'still': True, 'summon': 3},
            {'mesh': _SAWS8, 'bone': 'ATH_mnt_L_burnier_back', 'parent': 'MUNE2_jnt', 'still': True, 'summon': 4},
            {'mesh': _SAWS8, 'bone': 'ATH_mnt_R_burnier_back', 'parent': 'MUNE2_jnt', 'still': True, 'summon': 5},
        ],
        'SUMMON_ROWS': {0x84d0: {2: ((4, True), (5, True))}, 0x84d1: {2: ((4, False), (5, False))},
                        0x84d2: {0: ((0, True),), 1: ((1, True),), 2: ((0, True), (1, True))},
                        0x84d3: {0: ((0, False),), 1: ((1, False),), 2: ((0, False), (1, False))},
                        0x84db: {42: ((2, True),), 43: ((2, False),), 44: ((3, True),), 45: ((3, False),)}},
        # (TTT2's own Alisa in this body: as in the Tekken 7 one)
        'WORN': ((0x8232, 0, ('+0',)), (0x8232, 1, ('+1',)), (0x8233, 0, ('-0',)), (0x8233, 1, ('-1',)),
                 (0x8230, 2, ('+4', '+5')), (0x8231, 2, ('-4', '-5')),
                 (0x823b, 42, ('+2',)), (0x823b, 43, ('-2',)), (0x823b, 44, ('+3',)), (0x823b, 45, ('-3',)))},
    # Nina of Tekken 8: her two guns are no mesh of her costume but one item of its own rig, hung in each hand (BI_kal_ex0_ngun_l
    # on L_Have, BI_kal_ex1_ngun_r on R_Have), and no property shows them: they are out while her clip holds the joint
    # (convert/summons8.py hold_rows). The shell beside the slide (MI_CH_bullet, thrown out by the gun's own clips) is left out.
    'nina8': {
        'WEAPONS': [
            {'mesh': _NGUN, 'item': 'L_Have', 'bone': 'L_Have', 'parent': 'TE_L_jnt', 'pair': 0, 'summon': 0},
            {'mesh': _NGUN, 'item': 'R_Have', 'bone': 'R_Have', 'parent': 'TE_R_jnt', 'pair': 1, 'summon': 1},
        ],
        'HELD_SUMMONS': {'L_Have': 0, 'R_Have': 1},
        'MATERIALS': {'MI_CH_ngun': ('cloth', True, False), 'MI_CH_bullet': None},   # (the gun's material is a scene prop's, M_DM_RT_Base)
        # her poison mist (qcf+2+3 and its two other entries) is a beam of kind 1, as TTT2 Nina's own Ni_DVLKiss has
        # it (0x8145 1, 0x8146 its reach); without the kind map its reach row was dropped and no mist came (moveset BEAM8)
        'TEKKEN8': {'part_vertices': {'wpn0': 900, 'wpn1': 900}, 'beam': {1: 1}, 'mist_look': 'nin'}},
    # Kuma of Tekken 8: the salmon of his intro and win pose is an item of its own rig on R_Have (BI_rbt_ex0_salmon), shown as
    # Nina's guns are: while his clip holds the joint off its rest place.
    'kuma8': {
        'WEAPONS': [{'mesh': _SALMON, 'item': 'R_Have', 'bone': 'R_Have', 'parent': 'TE_R_jnt', 'pair': 0, 'summon': 0}],
        'HELD_SUMMONS': {'R_Have': 0}, 'HELD_MOVES': r'^rbt_[sw]\d\d$',
        'TEKKEN8': {'part_vertices': {'wpn0': 900}}},
    # Jack-8: his railgun (BI_ccn_ex0_railgun), the same way, in the two poses Tekken 8 has it in (ccn_sta_02, ccn_win_02).
    'jack8': {
        'WEAPONS': [{'mesh': _RAILGUN, 'item': 'R_Have', 'bone': 'R_Have', 'parent': 'TE_R_jnt', 'pair': 0, 'summon': 0}],
        'HELD_SUMMONS': {'R_Have': 0}, 'HELD_MOVES': r'^ccn_[sw]02$',
        'TEKKEN8': {'part_vertices': {'wpn0': 1200}}},
    # Yoshimitsu: the sword in his left hand is always out; 1 the second one in his right hand, 2 the same in its sheath
    'yoshimitsu7': {
        'WEAPONS': [
            {'mesh': _KATANA, 'draw': True, 'bone': 'ATH_katanaL_1st', 'parent': 'TE_L_jnt', 'pair': 0, 'points': {0x3d: 94, 0x3e: 94}},
            {'mesh': _KATANA, 'draw': True, 'bone': 'ATH_katanaR_1st', 'parent': 'TE_R_jnt', 'pair': 1, 'summon': 1,
             'points': {0x3f: 94}},
            {'mesh': _KATANA, 'draw': True, 'bone': 'ATH_katasaya_1st', 'parent': 'MUNE2_jnt', 'pair': None},
            {'mesh': _KATANA, 'draw': True, 'bone': 'ATH_katatuka', 'parent': 'MUNE2_jnt', 'pair': None, 'summon': 2},
            {'mesh': _KATANA, 'draw': True, 'bone': 'ATH_tuka_top', 'parent': 'KOSHI_jnt', 'pair': None},
        ],
        'SUMMON_ROWS': {0x8265: {1: ((1, True), (2, False)), 0: ((1, False), (2, True))}},
        'REST_SUMMONS': (2,), 'HANDS': 4,
        # (his mask and shell are called skin, but take none of the colours a person's does)
        'MATERIALS': {'MI_CH_yos_skin_%s' % part: ('cloth', True, False) for part in ('face', 'neck', 'body')}},
    # the code in their Tekken 7 voice events' names is not the fighter's (convert/voice.py Clips: _s_mon_atck_s01 is
    # Lili's short shout 1): found by trying every code against the events' ids
    'armorking7': {'VOICE_CODE': 'amk'}, 'bob7': {'VOICE_CODE': 'fat'}, 'miguel7': {'VOICE_CODE': 'mat'}, 'dragunov7': {'VOICE_CODE': 'col'}, 'feng7': {'VOICE_CODE': 'tai'},
    'leo7': {'VOICE_CODE': 'uni'}, 'lili7': {'VOICE_CODE': 'mon'}, 'xiaoyu7': {'VOICE_CODE': 'lin'},
    'zafina7': {'VOICE_CODE': 'qat'},
    # Julia of Tekken 7: the two braids of her old costume's hair (1p_old) are chains of six bones Tekken 7 swings, modelled
    # straight out behind her head (52 cm): unswung they stood out level. Posed hanging down her back, and swinging.
    'julia7': {'CHAINS': [('har', 'Hair_jul_1p_old_OPT%03d' % n,
                           [(0, -0.4, -1), (0, -1, -0.7), (0, -1, -0.3), (0, -1, -0.1), (0, -1, 0), (0, -1, 0)]) for n in (1, 7)]},
    # Kazuya of Tekken 8: his costumes list his devil form's wings and horns (ex0, ex1), which Tekken 8 shows only while he is
    # transformed. Drawn always, he fought as a man with wings and horns: left out.
    'kazuya8': {'MATERIALS': {'MI_CH_grl_exp_1p': None, 'MI_CH_grl_horn': None}},
    # Devil Jin's wings are no part of any costume's list
    'deviljin7': {'WITH': (('ext', _WINGS),)},
}

with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'versions.json'), encoding='utf-8') as _f:
    TABLE = json.load(_f)
NAMES = tuple(TABLE)
DONORS = {'male': ('lar', 38, 'La', 'la'), 'female': ('jun', 42, 'Ju', 'ju')}    # code, motion row, prefix of moves and of scenes
PREFIXES = {v['code']: v['outfits'] for v in TABLE.values()}    # of the costumes' three letter codes (convert/outfits.py)
_made = {}


# the codes of the added fighters who have a version of their own (versions.json has their names)
ADDED = {'claudio': 'ita', 'shaheen': 'arb', 'lidia': 'nsd', 'fahkumram': 'nsc'}


def definition(name):
    if name not in _made:
        _made[name] = _make(name, TABLE[name])
    return _made[name]


def _make(name, v):
    fixes = FIXES.get(name, {})
    with_, without = fixes.get('WITH', ()), {p.lower() for p in fixes.get('WITHOUT', ())}
    if with_ or without:
        v = dict(v, parts=[p for p in v['parts'] if p[1].lower() not in without] + [list(p) for p in with_])
    d = _make8(name, v) if v['game'] == 8 else _make7(name, v)
    for field, value in fixes.items():
        have = getattr(d, field, None)
        setattr(d, field, dict(have, **value) if isinstance(have, dict) else value)
    return d


def _make7(name, v):
    upper, code, own = v['tekken7'].upper(), v['code'], v['prefix']
    sets = _ITEM + '/Sets/%s/CS_%s_' % (upper, upper)
    scene = v['voice']          # his intros, win poses and round start can go by other letters than his moves (Steve: bo_s00, Uk_lp00)
    turns = lambda kind: ['%s_%s%02d' % (scene, kind, k) for k in v[{'s': 'intros', 'w': 'wins'}[kind]]]
    donor, row, theirs, scenes = DONORS[v['sex']]
    d = types.SimpleNamespace(
        __name__=__name__ + '.' + name,
        NAME=v['name'], SHORT_NAME=v['short'], VERSION=7, BASE=v['base'],
        TEKKEN7_ID=v['id'], TEKKEN7_CODE=v['tekken7'], CODE=code, REVISION=1, SEX=v['sex'],
        DONOR=donor, DONOR_ROW=row, RETURNING=True,
        PRESETS=tuple((p, _label(p)) for p in v['presets']),
        TEKKEN7={'costume': sets + 'DefaultCos1P', 'costume_2p': sets + 'DefaultCos2P',
                 'parts': [tuple(p) for p in v['parts']],
                 'merge_order': sorted((p[0] for p in v['parts']), key=lambda t: _PARTS[t][1])},
        MESHES={t: ('%s_%s' % (code, t),) + _PARTS[t] for t, _ in v['parts']},
        MATERIALS={}, TEMPLATES=dict(_TEMPLATES),
        TEMPLATE_TEXTURES=['jun.nut', 0x24F8AE59, 0x277C7A37, 0xAD9B60F0, 0x900FD8C4],
        ART={'bust': (_UI + '/VS_CH_L/' + v['bust'][0], tuple(v['bust'][1])), 'body': (_UI + '/CS_CH_L/' + v['body'][0], tuple(v['body'][1])),
             'name': _UI + '/CS_CH_NAME/' + v['title'], 'costume': _UI + '/CS_CH_SLOT/' + v['slot']},
        VOICE_PREFIX=v['voice'],
        # the id maps: himself in both games first, then Heihachi in both, then the generic moves
        ALIGN=[('self', v['row']), ('heihachi', 13), ('self', 13), ('heihachi', 14), ('self', row), ('heihachi', 9), ('self', 23)],
        MOVESET={
            'name': '[%s]' % v['short'],
            'bounds': dict.fromkeys(v['bounds'], True),     # the moves that bound in TTT2 under the same name
            # his by their name: Tekken 7's Heihachi is what shared moves are told by, and a donor can be the fighter's TTT2 self
            'own_moves': r'^(%s|%s|%s|%s)_' % (own, own.lower(), scene, scene.capitalize()),
            'drop_moves': r'^(%s|%s)_Direct$|^(%s|%s)_sp' % (own, scene.capitalize(), own.lower(), scene),
            'direct': [(r'^%s_sKAM00_$' % theirs, 'move', ['%s_sKAM00_' % own]),
                       (r'^(%s|mk)_s' % scenes, 'anim', turns('s')),
                       (r'^%s_w' % scenes, 'anim', turns('w'))],
        })
    return d


def _make8(name, v):
    own, code, ui = v['tekken8'], v['code'], '/Game/UI/Rep_Texture'
    donor, row, theirs, scenes = DONORS[v['sex']]
    motbin.OLD_PREFIXES[own] = v['prefix']            # his moves keep the letters they had before Tekken 8
    return types.SimpleNamespace(
        __name__=__name__ + '.' + name,
        NAME=v['name'], SHORT_NAME=v['short'], VERSION=8, BASE=ADDED.get(v['base'], v['base']),
        TEKKEN8_ID=v['id'], TEKKEN8_CODE=own, CODE=code, REVISION=1, SEX=v['sex'],
        DONOR=donor, DONOR_ROW=row, RETURNING=True, MOVESET_SOURCE='tekken8',
        STAND_IN=(v['base'], v['row']) if v['row'] is not None else ('hei', 13),        # his TTT2 self when his moves cannot be had
        PRESETS=tuple((p, _label(p)) for p in v['presets']),
        TEKKEN8={'costume': '1p', 'costume_2p': '2p'},
        MESHES={t: ('%s_%s' % (code, t),) + (_PARTS8.get(t) or _PARTS8.get(t.rstrip('0123456789'), ('KOSHI_jnt', 8))) for t, _ in v['parts']},
        MATERIALS=dict.fromkeys(v['hidden'] + ['MI_Cal_Mesh']),     # the wet line at the eyelids, the eyes' shadow, a measuring mesh
        TEMPLATES=dict(_TEMPLATES),
        TEMPLATE_TEXTURES=['jun.nut', 0x24F8AE59, 0x277C7A37, 0xAD9B60F0, 0x900FD8C4],
        ART={'bust': (ui + '/Makuai_Character_L/T_UI_Makuai_Character_L_' + own, tuple(v['bust'])),
             'body': (ui + '_Other/ST01_Arena/Character_Full/T_%s_1p_C' % own, tuple(v['body'])),
             'name': ui + '/HUD_Character_Name/T_UI_HUD_Character_Name_' + own,
             'costume': ui + '/CS_Slot_Thumb/%s/T_UI_CS_Character_Slot_%s_1p' % (own, own)},
        VOICE=own,
        MOVESET={
            'name': '[%s]' % v['short'],
            'keep_body_handoffs': True,
            'own_moves': r'^%s_[sw]\d' % own,         # (intros and win poses go by his code, not by his letters)
            'drop_moves': '^(%s|%s|%s)_Direct$' % (v['prefix'], v['direct'], own.capitalize()),
            'direct': [(r'^%s_sKAM00_$' % theirs, 'move', [v['prefix'] + '_sKAM00_']),
                       (r'^(%s|mk)_s' % scenes, 'anim', ['%s_s%02d' % (own, k) for k in v['intros']]),
                       (r'^%s_w' % scenes, 'anim', ['%s_w%02d' % (own, k) for k in v['wins']])],
            'bounds': dict.fromkeys(v['bounds'], True),
        })


def _label(preset):
    known = {'DefaultCos1P': 'Default', 'DefaultCos2P': 'Default 2P', '1p': 'Default', '2p': 'Default 2P'}
    return known.get(preset) or preset.replace('_', ' ').capitalize()
