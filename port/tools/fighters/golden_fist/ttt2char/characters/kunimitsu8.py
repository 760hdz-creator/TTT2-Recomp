"""Kunimitsu from Tekken 8 (PC), in her default costume.

Only names, paths and rules live here; every byte of her model, textures, pictures, voice and moveset is read from
the player's own Tekken 8 and Tekken Tag Tournament 2 files when the importer runs (azucena.py explains the parts).
"""
NAME = 'Kunimitsu'
SHORT_NAME = 'KUNIMITSU'
TEKKEN8_ID = 41               # her FighterId in Tekken 8 (tekken8/autodump.py ROSTER)
TEKKEN8_CODE = 'ker'          # her code in Tekken 8's files
CODE = 'kut'                  # her three-letter code in the pack (not a code TTT2 or another added fighter has)
SEX = 'female'
DONOR = 'jun'
DONOR_ROW = 42
MOVESET_SOURCE = 'tekken8'
STAND_IN = ('hei', 13)        # the TTT2 fighter whose moveset she fights with while her own is not saved
# Tekken 8's costumes of this fighter, for the costume chooser
PRESETS = (
    ('1p', 'Default'),
    ('2p', 'Default 2P'),
    ('1p_p', '1p p'),
    ('school_uniform', 'School uniform'),
)
REVISION = 1
# (her blades alone are 40000 vertices in Tekken 8; at the usual budget her hair and face were cut to pieces)
VERTEX_BUDGET = 66000

TEKKEN8 = {
    'costume': '1p',
    'costume_2p': '2p',
}
# part -> (TTT2 mesh name, the bone the mesh is bound to as a whole, draw order)
MESHES = {
    'bdf': ('kut_bdf_1p', 'KOSHI_jnt', 0),
    'fac': ('kut_fac', 'ATAMA_Joint', 2),
    'har': ('kut_har_1p', 'ATAMA_jnt_assist', 3),
    'hed': ('kut_hed_1p', 'ATAMA_jnt_assist', 4),
    'gla': ('kut_gla_1p', 'ATAMA_jnt_assist', 5),
    'ex1': ('kut_scarf', 'MUNE2_jnt', 6),
}

# Tekken 8 material instance -> (template, use its normal map, keep the colour texture's alpha); None: left out
MATERIALS = {
    'MI_CH_ker_add_tealine': None,
    'MI_CH_ker_eye_ao': None,
    'MI_Cal_Mesh': None,
}

# ------------------------------------------------------------------------------------------------ weapons
# Her blades, one mesh. Her moves show (0x8370) and hide (0x8371) them by a number, her component's BoneTable
# (BP_Character_KER_Component): 0 the sword in her left hand, 1 the kunai she throws, 2 and 6 the joined swords in her left
# and right hand, 4 the blade in her right fist, 5 the sheath at her hips with 7 the knife and 8 the sword in it, 10 the
# sheathed sword in her right hand with 11 its sword (3 and 9 are her mask, off her face: not drawn).
_EXP = '/Game/Character/Item/model/unique/ker/extra/ker_exp_1p/meshes/SK_CH_ker_exp_1p_msl'
WEAPONS = [
    {'mesh': _EXP, 'bone': 'ATH_L_weapon001', 'parent': 'TE_L_jnt', 'pair': 0, 'summon': 0,
     'points': {0x74: ({'offset': (508, 17, 0)}, 0)}},
    {'mesh': _EXP, 'bone': 'ATH_L_weapon002', 'parent': 'TE_L_jnt', 'pair': 1, 'summon': 1},
    {'mesh': _EXP, 'bone': 'ATH_L_weapon_wsaber', 'parent': 'TE_L_jnt', 'pair': 2, 'summon': 2},
    {'mesh': _EXP, 'bone': 'ATH_L_weapon_wsaber_top', 'parent': 'ATH_L_weapon_wsaber', 'pair': 3, 'summon': 2},
    {'mesh': _EXP, 'bone': 'ATH_L_weapon_wsaber_end', 'parent': 'ATH_L_weapon_wsaber', 'pair': 4, 'summon': 2},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon001', 'parent': 'TE_R_jnt', 'pair': 5, 'summon': 4,
     'weights': ('ATH_R_weapon001', 'ATH_R_weapon001_top'), 'points': {0x75: ({'offset': (-347, 19, 0)}, 1)}},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon_wsaber', 'parent': 'TE_R_jnt', 'pair': 6, 'summon': 6},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon_wsaber_top', 'parent': 'ATH_R_weapon_wsaber', 'pair': 7, 'summon': 6},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon_wsaber_end', 'parent': 'ATH_R_weapon_wsaber', 'pair': 8, 'summon': 6},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon002', 'parent': 'KOSHI_jnt', 'pair': 9, 'summon': 5},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon002_hilp', 'parent': 'ATH_R_weapon002', 'still': True, 'summon': 7},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon002_top', 'parent': 'ATH_R_weapon002', 'still': True, 'summon': 8},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon_spear', 'parent': 'TE_R_jnt', 'pair': 10, 'summon': 10},
    {'mesh': _EXP, 'bone': 'ATH_R_weapon_spear_top', 'parent': 'ATH_R_weapon_spear', 'still': True, 'summon': 11},
]
SUMMON_ROWS = {0x8370: {n: ((n, True),) for n in (0, 1, 2, 4, 5, 6, 7, 8, 10, 11)},
               0x8371: {n: ((n, False),) for n in (0, 1, 2, 4, 5, 6, 7, 8, 10, 11)}}
REST_SUMMONS = (4, 5, 8)
# her mask is twice in its mesh: on her face (ATH_Head_mask) and off it in her left hand (ATH_L_hand_mask), and Tekken 8 shows
# one of the two. Both were drawn: she held a second mask in every move. The one in her hand is left out, as Kunimitsu II's.
HIDE = [('gla', 'ATH_L_hand_mask')]
WEAPON_DISMISS = r'^Kt_sKAM00_$'
# her joined swords' hit codes, read in their ends' frames with offsets (summons8.joint_spots)
HIT_JOINTS = {147: ('ATH_R_weapon_wsaber_top', None), 148: ('ATH_L_weapon_wsaber_end', None),
              149: ('ATH_R_weapon_wsaber_end', None)}
# her three kunai throws: Tekken 8 flies the kunai by its bone, which TTT2 cannot follow at range (kunimitsu2.py)
_KUNAI = {'mesh': _EXP, 'bone': 'ATH_L_weapon002', 'tip': 'ATH_L_weapon001_top'}
_THROW = dict(forward=1200, up=350, speed=460, frames=12, radius=150, height=250, item=_KUNAI, trail=40)
THROWN = {'key:08f86408': dict(_THROW, frame=16), 'key:5a78e0f0': dict(_THROW, frame=15),
          'key:56ad5482': dict(_THROW, frame=26)}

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
    'bust': (_UI + '/Makuai_Character_L/T_UI_Makuai_Character_L_ker', (919, 1261, 413)),
    'body': (_UI + '_Other/ST01_Arena/Character_Full/T_ker_1p_C', (735, 214, 98)),
    'name': _UI + '/HUD_Character_Name/T_UI_HUD_Character_Name_ker',
    'costume': _UI + '/CS_Slot_Thumb/ker/T_UI_CS_Character_Slot_ker_1p',
}
VOICE = 'ker'

MOVESET = {
    'name': '[KUNIMITSU]',
    'keep_body_handoffs': True,
    'drop_moves': r'^Kt_Direct$',
    # TTT2 bounds (Tekken 8 has none): of the Tekken 7 recipe's (kunimitsu2.py) the one she still has
    'bounds': {'Kt_236RP': True},
    'own_moves': r'^ker_[sw]\d',             # intros and win poses are named by the fighter's code, not the prefix
    'direct': [(r'^Ju_sKAM00_$', 'move', ['Kt_sKAM00_']),                      # Jun's stance -> hers
               (r'^(ju|mk)_s', 'anim', ['ker_s%02d' % k for k in range(3)]),    # intros
               (r'^ju_w', 'anim', ['ker_w%02d' % k for k in range(3)])],        # win poses
}
