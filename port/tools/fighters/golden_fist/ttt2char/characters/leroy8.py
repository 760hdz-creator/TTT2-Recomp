"""Leroy Smith from Tekken 8 (PC), in his default costume.

Only names, paths and rules live here; every byte of his model, textures, pictures, voice and moveset is read from
the player's own Tekken 8 and Tekken Tag Tournament 2 files when the importer runs (azucena.py explains the parts).
"""
NAME = 'Leroy Smith'
SHORT_NAME = 'LEROY'
TEKKEN8_ID = 26               # his FighterId in Tekken 8 (tekken8/autodump.py ROSTER)
TEKKEN8_CODE = 'jly'          # his code in Tekken 8's files
CODE = 'lry'                  # his three-letter code in the pack (not a code TTT2 or another added fighter has)
SEX = 'male'
DONOR = 'lar'
DONOR_ROW = 38
MOVESET_SOURCE = 'tekken8'
STAND_IN = ('hei', 13)        # the TTT2 fighter whose moveset he fights with while his own is not saved
# Tekken 8's costumes of this fighter, for the costume chooser
PRESETS = (
    ('1p', 'Default'),
    ('2p', 'Default 2P'),
    ('1p_p', '1p p'),
    ('1p_v1', '1p v1'),
    ('1p_v2', '1p v2'),
    ('80s_hiphop', '80s hiphop'),
)
REVISION = 2                  # as light as Tekken 7's Leroy (2)
SKIN_GAIN = (3.25, 3.95, 5.7)  # the nearest fighters' gain left him darker than Tekken 7's Leroy (93 65 52, not 114 78 64)

TEKKEN8 = {
    'costume': '1p',
    'costume_2p': '2p',
}
# his dreadlocks: chains of joints on his head modelled standing out, front ones forward past his ears, the others half
# a metre back; only Tekken 8's physics lets them fall. They hang over his shoulders and down his back and swing
# (tekken8/cloth.py bone_chains), but for the middle strand under the others, which hangs still
_HAIR = dict(flags=0x60, parameters=(50.0, 70.0, 50.0), limits=(0.3, -0.3, 1.2, -0.05), last=0.2)
TEKKEN8['bone_chains'] = [
    dict(root='PHY_Head_%s__%s001' % (side, name), hang=[(x, -1, z)], out=(x, 0, z), joints=joints, spring=_HAIR)
    for side, name, x, z, joints in (
        ('L', 'b', 0.35, 0.35, 5), ('L', 'a', 0.4, 0.2, 5), ('R', 'c', -0.35, 0.35, 5), ('R', 'd', -0.4, 0.2, 5),
        ('BL', 'm', 0.3, -0.35, 3), ('BR', 'e', -0.3, -0.35, 3), ('BL', 'l', 0.15, -0.42, 3),
        ('BR', 'g', -0.15, -0.42, 3), ('BL', 'k', 0.12, -0.36, 3), ('BR', 'f', -0.12, -0.36, 3),
        ('CB', 'j', 0, -0.45, 3))]
TEKKEN8['bone_chains'] += [dict(root='PHY_Head_CB__i001', hang=[(0, -1, -0.36)])]
# part -> (TTT2 mesh name, the bone the mesh is bound to as a whole, draw order)
MESHES = {
    'bdf': ('lry_bdf_1p', 'KOSHI_jnt', 0),
    'fac': ('lry_fac', 'ATAMA_Joint', 2),
    'har': ('lry_har_1p', 'ATAMA_jnt_assist', 3),
    'fah': ('lry_fah_1p', 'ATAMA_jnt_assist', 4),
    'gla': ('lry_gla_1p', 'ATAMA_jnt_assist', 6),
}

# Tekken 8 material instance -> (template, use its normal map, keep the colour texture's alpha); None: left out
MATERIALS = {
    'MI_CH_jly_tear': None,
    'MI_CH_jly_eyes_blur_ao': None,
    'MI_Cal_Mesh': None,
}

# ------------------------------------------------------------------------------------------------ weapons
# His cane, one mesh: ATH_cane at his right hip, ATH_R_folding001 to 006 the staff it unfolds to in his right hand. His
# component (BP_Character_JLY_Component) takes one number of his moves' property 0x8355 (show) / 0x8356 (hide): 0 the
# staff, and the cane at his hip the other way round (number 1 is not one of these objects). Each section hangs on the
# hand by itself: the staff is 1.4 m long in one of his moves and 2.1 m in the others, and it hits with its end.
_CANE = '/Game/Character/Item/model/unique/jly/extra/jly_exp_1p/meshes/SK_CH_jly_exp_1p_msl'
WEAPONS = [
    {'mesh': _CANE, 'bone': 'ATH_R_folding001', 'parent': 'TE_R_jnt', 'pair': 0, 'summon': 0},
    {'mesh': _CANE, 'bone': 'ATH_R_folding002', 'parent': 'TE_R_jnt', 'pair': 1, 'summon': 0},
    {'mesh': _CANE, 'bone': 'ATH_R_folding003', 'parent': 'TE_R_jnt', 'pair': 2, 'summon': 0},
    {'mesh': _CANE, 'bone': 'ATH_R_folding004', 'parent': 'TE_R_jnt', 'pair': 3, 'summon': 0},
    {'mesh': _CANE, 'bone': 'ATH_R_folding005', 'parent': 'TE_R_jnt', 'pair': 4, 'summon': 0},
    {'mesh': _CANE, 'bone': 'ATH_R_folding006', 'parent': 'TE_R_jnt', 'pair': 5, 'summon': 0,
     'points': {0x73: ({'offset': (212, 0, 0)}, 0)}},
    {'mesh': _CANE, 'bone': 'ATH_cane', 'parent': 'KOSHI_jnt', 'still': True, 'summon': 1},
]
SUMMON_ROWS = {0x8355: {0: ((0, True), (1, False))}, 0x8356: {0: ((0, False), (1, True))}}
REST_SUMMONS = (1,)
WEAPON_DISMISS = r'^Nb_sKAM00_$'

# Material templates in the donor's files: (archive entry name or key, mesh, polygon); Jun's, as for every woman
TEMPLATES = {
    'skin': ('jun.nud', 'ude_A_O_OBJ', 0),        # skin with a normal map
    'mouth': ('jun.nud', 'cha:kao_O_OBJ', 0),     # mouth and teeth
    'eye': ('jun.nud', 'cha:kao_O_OBJ', 2),
    'overlay': ('jun.nud', 'cha:kao_O_OBJ', 7),   # a blended layer over the face
    'cloth': (0xD4F28D09, 'jun_upb_1p_b', 0),     # a costume part of Jun's (her model pack, member 95)
    'hair': (0x5F412CA4, 'jun_hed_1p', 1),        # (member 7): alpha-tested, two-sided
    'colour': (0xD4F28D09, 'jun_upb_1p_b', 2),    # colourable cloth (2P colour layers)
    'colour_alpha': (0xD4F28D09, 'jun_upb_1p_b', 1),   # its alpha-tested variant (the layers take its alpha test)
}
# where the templates' own textures are (their average colours fill the slots Tekken 8 has nothing for)
TEMPLATE_TEXTURES = ['jun.nut', 0x24F8AE59, 0x277C7A37, 0xAD9B60F0, 0x900FD8C4]

# ------------------------------------------------------------------------------------------------ pictures
_UI = '/Game/UI/Rep_Texture'
ART = {
    'bust': (_UI + '/Makuai_Character_L/T_UI_Makuai_Character_L_jly', (796, 1190, 430)),
    'body': (_UI + '_Other/ST01_Arena/Character_Full/T_jly_1p_C', (771, 175, 105)),
    'name': _UI + '/HUD_Character_Name/T_UI_HUD_Character_Name_jly',
    'costume': _UI + '/CS_Slot_Thumb/jly/T_UI_CS_Character_Slot_jly_1p',
}
VOICE = 'jly'

MOVESET = {
    'name': '[LEROY]',
    'keep_body_handoffs': True,
    'drop_moves': r'^Nb_Direct$',
    # TTT2 bounds (Tekken 8 has none): the moves that were bounds in the Tekken 7 recipe (leroy.py)
    # (by their keys, for TTT2 has no such names: Nb_jpWK02F, u+3+4 then 1+2, and Nb_t_sWP00)
    'bounds': dict.fromkeys(('Nb_WK_4LP', 'Nb_WK_6RK', 'key:5532841f', 'key:94196037'), True),
    'pose_from': {'jly_w02': 380},               # (12 s long, and it ends in the middle of his dog's jump, as the win screen does)
    'own_moves': r'^jly_[sw]\d',             # intros and win poses are named by the fighter's code, not the prefix
    'direct': [(r'^La_sKAM00_$', 'move', ['Nb_sKAM00_']),                      # Lars's stance -> his
               (r'^(la|mk)_s', 'anim', ['jly_s%02d' % k for k in range(3)]),    # intros
               (r'^la_w', 'anim', ['jly_w%02d' % k for k in range(3)])],        # win poses
}
