"""Angel Jin from Tekken 8 (PC), in his one costume.

Only names, paths and rules live here; every byte of his model, textures, pictures, voice and moveset is read from
the player's own Tekken 8 and Tekken Tag Tournament 2 files when the importer runs. Tekken 8 keeps its movesets in an
encrypted archive: the running game's own reader saves his and Devil Jin's (tekken8/autodump.py, import_character.py
runs it); the import needs no Tekken 7.

His moveset is two fighters' (tekken8/merge.py): Tekken 8's Devil Jin whole (TEKKEN8_BASE: his moves, lists and
clips as Devil Jin plays them) with the moves of Angel Jin's own that the rules below reach. Tekken 8's Angel Jin
plays most of Devil Jin's moves on and on by themselves (a row at frame 1 or on hit that needs no input, into a copy
of the next move): here each such step is a press in the window Tekken 8 leaves it (on hit where Tekken 8 needs a hit),
the button the step is named for, else the one that started the string; holding back still stops it. His own moves
are as Tekken 8 has them, on inputs of their own (dir+2+3 and d/f+1+4: Devil Jin's own moves keep theirs).
"""
NAME = 'Angel Jin'
SHORT_NAME = 'ANGEL JIN'      # his name on the 2D screens (TTT2 shows short names: KAZUYA, HEIHACHI)
TEKKEN8_ID = 117              # his FighterId in Tekken 8 (autodump.ROSTER; a story fighter: autodump.STORY)
TEKKEN8_CODE = 'xxa'          # his code in Tekken 8's files (Character/Item/model/unique/xxa/)
CODE = 'anj'                  # his three-letter code in the pack (TTT2's Angel is 'ang')
SEX = 'male'

# The donor: a TTT2 fighter with a similar body. Its skeleton is the base of his, its moveset gives the generic and
# tag moves, its voice list, sound banks, item database and effects are used for him. Not TTT2's Devil Jin: his
# names would make Tekken 8's Devil Jin moves TTT2's (Dj_ names), and TTT2's wing code is his alone
DONOR = 'lar'                 # Lars Alexandersson: a slim male skeleton
DONOR_ROW = 38
MOVESET_SOURCE = 'tekken8'
# when his Tekken 8 moveset cannot be had (importer.with_stand_in)
STAND_IN = ('hei', 13)        # Heihachi Mishima

# ------------------------------------------------------------------------------------------------ moveset merge
# his teleports: Tekken 8's (f+3+4) forward, and a second one made of it that goes back (TEKKEN8_BASE 'copies': the key
# is ours, the hash of 'Xxa_TeleportB')
TELEPORT, TELEPORT_BACK = 'key:14c6ebdb', 'key:b93604ea'

# Tekken 8's Devil Jin (roster 12, saved whole with him: characters.tekken8_parts) as the base of his moveset; the
# rules name moves by their name keys ('key:<+0x00>': they stay when an update of Tekken 8 adds moves). The inputs in
# the comments are the ones the merged moveset has
TEKKEN8_BASE = {
    'code': 'swl', 'id': 12,
    'copies': {TELEPORT_BACK: TELEPORT},
    # his copies of Devil Jin's moves and stance whose names differ (links to them lead to Devil Jin's)
    'pairs': {
        'key:caa94f55': 'key:99e4aaed',     # the stance
        'key:571f1021': 'key:e263fafc',
        'key:963f8722': 'key:572e233b',     # d+1
        'key:ff432c8c': 'key:1001b6af',     # f,f+2
        'key:80a4a382': 'key:0d0ceb2d',     # u/f+3+4
        'key:86c2ca83': 'key:28c012c9',     # u/f+3+4's second hit
        'key:a7d592f6': 'key:a43d9b79',     # 4,3's second hit
        'key:46598c71': 'key:a43d9b79',     # (its other version)
        'key:89ac5e28': 'key:22314489',     # b,f+2,1,2's last hit
        'key:d3bba081': 'key:5c29fa87',     # d+3
        'key:3dbf0d08': 'key:59bed8d6',     # f,n,d,d/f+1
        'key:4e958d51': 'key:5de28137',     # d+1+2
        'key:9c61db25': 'key:44a9b078',     # f,n,d,d/f+2
    },
    # his own moves (each on a new input below), and his own intro (played by the round start: MOVESET direct)
    'roots': ['key:06c4b6de', 'key:ac6536f1', 'key:9adcd015', 'key:999dc770', 'key:5f64976c', 'key:ef3e03ae',
              'key:b1400021', 'key:1425115d', 'key:1a8a75ae', 'key:3c26d8de', 'key:96b7f31e', 'key:33cac233',
              'key:83fdf554', 'key:bfb47339'],
    # automatic rows left out: f+2+3's routers by distance and state (each target has its own input)
    'drop': [('key:ac6536f1', t) for t in ('key:a4fb1e01', 'key:46598c71', 'key:e5954bb6', 'key:ef3e03ae')] +
            [('key:5f64976c', 'key:13642c49')],         # u/f+2's Radiant Blade variant on a test no TTT2 id has
    # his strings take the press after the hit too, up to Tekken 8's transition frame (or 10 frames past the hit when
    # Tekken 8 goes on at once), so a press on seeing the hit still plays the next step at Tekken 8's frame and it
    # connects; and his copies of Devil Jin's moves hit as Tekken 8 plays them for him (d+1 staggers for the chain)
    # whether the string goes on or not (merge 'late'). Before, the press had to come by the hit's own frames: his
    # chains stopped short and dropped in combos
    'late': 10,
    # (move whose list gets the rows, the move whose rows they are, [(target, the press, options)]): merge._Rules
    'extend': [
        # d+1 then 1 on hit (in a juggle its pause, on counter hit 4,3's second hit); its pause on hit or block (no
        # hit of its own) plays by itself as in Tekken 8, then 3 (in a juggle the other version, then 1)
        # (in a juggle the pause then plays into its next hit by itself, as in Tekken 8: it is the 1 just pressed)
        ('key:572e233b', 'key:963f8722', [('key:e2e9efde', '1', None), ('key:71978b15', '1', None),
                                          ('key:a7d592f6', '1', None)]),
        ('key:c05fafe4', 'key:c05fafe4', [('key:5385eab2', '3', None), ('key:b43ef47c', '3', None)]),
        ('key:b96ec49d', 'key:b96ec49d', [('key:485da5c7', '1', None)]),
        # d+1,1, then 1 in the pause (Tekken 8's own press there), then on hit d+1+2 (his version's row: 1 again, or
        # 1+2)
        ('key:24bf9708', 'key:24bf9708', [('key:5de28137', ('1', '1+2'), None)]),
        ('key:b43ef47c', 'key:b43ef47c', [('key:ee75af38', '1', None)]),
        # f,f+2 then 2 on block (without its test of a state TTT2 has no id for)
        ('key:1001b6af', 'key:ff432c8c', [('key:71978b15', '2', {'without': (352,)})]),
        # u/f+3+4 then 1+2 in the second hit (his version of Devil Jin's Heat follow-up, without Heat: its latch
        # one TTT2 has)
        ('key:28c012c9', 'key:86c2ca83', [
            ('key:99e4aaed', '1+2', {'has': 0x809E, 'latches': {0x809E: 0x80CE}}),
            ('key:dccab6ab', None, {'latches': {336: 361}}),
            ('key:55703881', None, {'latches': {336: 361}})]),
        # 4,3 then 1+2 (the same)
        ('key:a43d9b79', 'key:a7d592f6', [('key:99e4aaed', '1+2', {'has': 0x80C8}),
                                          ('key:8a843513', None, None)]),
        # b,f+2,1,2 then 1+2 (the same)
        ('key:22314489', 'key:89ac5e28', [('key:99e4aaed', '1+2', {'has': 0x80C8}),
                                          ('key:2f2f8792', None, None), ('key:a4a2dbf5', None, None)]),
        # d+3 then 3 on hit, then 4 (on hit or block)
        ('key:5c29fa87', 'key:d3bba081', [('key:317a7e0a', '3', None)]),
        ('key:317a7e0a', 'key:317a7e0a', [('key:0bdfa4ef', ('4', '3'), None)]),     # (3 again goes on too)
        # f,n,d,d/f+1 then 1: his version of the hit (the same animation from frame 21), whose throw on hit plays by
        # itself as in Tekken 8 (a second press could only come in its frames 21 to 24)
        ('key:59bed8d6', 'key:3dbf0d08', [('key:8ba56427', '1', None)]),
        # f,n,d,d/f+4 then 2+3 on contact (1+2 there is Devil Jin's own)
        ('key:f7907138', 'key:3881a862', [('key:1019c078', '2+3', None)]),
        # 1,1 / 3,1 then 1 (as Tekken 8); while rising 1 then 2+3 (its 1 is Devil Jin's own). Its pause on contact
        # (no hit of its own) plays by itself, as in Tekken 8: the 1 there is Tekken 8's own press
        ('key:6172543e', 'key:6172543e', [('key:32902ad3', None, None)]),
        ('key:d4673a3c', 'key:d4673a3c', [('key:32902ad3', None, None)]),
        ('key:b7bf0a52', 'key:b7bf0a52', [('key:32902ad3', None, {'press': '2+3'})]),
        ('key:1e9109fc', 'key:1e9109fc', [('key:5de28137', ('1+2', '1'), None)]),      # (1 again goes on too)
        ('key:20525d9b', 'key:20525d9b', [('key:5de28137', ('1+2', '1'), None)]),
        # f+4,4 (as Tekken 8)
        ('key:2bc95cc4', 'key:2bc95cc4', [('key:9ffb856f', None, None)]),
        # f+2+3 then 2 on hit, then 3, then 2 on hit
        ('key:ac6536f1', 'key:ac6536f1', [('key:90154b34', '2', None)]),
        ('key:90154b34', 'key:90154b34', [('key:25d7573f', '3', None)]),
        ('key:25d7573f', 'key:25d7573f', [('key:a1747406', '2', None)]),
        # u/f+2 (Radiant Blade) then 2 on counter hit (4,3's second hit), 1 or 2 again on hit (Ascending Strike)
        ('key:5f64976c', 'key:5f64976c', [('key:a43d9b79', '2', None), ('key:b1400021', ('1', '2'), None)]),
        # d/b+2+3 then 4 (on hit or block)
        ('key:1a8a75ae', 'key:1a8a75ae', [('key:0bdfa4ef', '4', None)]),
        # b,f+2,1 then 2+3 (Tekken 8's 2 there is Devil Jin's b,f+2,1,2)
        ('key:8ce37b67', 'key:8ce37b67', [('key:96b7f31e', None, {'press': '2+3'})]),
        # b+4 is his own at frame 1 (as Tekken 8): the same kick, but it launches a standing opponent where Devil Jin's
        # only staggers him
        ('key:cc3e467d', 'key:cc3e467d', [('key:e5954bb6', None, None)]),
        # run 3+4 (as Tekken 8)
        ('key:d8ba327e', 'key:d8ba327e', [('key:83fdf554', None, None)]),
        # u/f+2 is his Radiant Blade (and its chain), as Tekken 8 plays it for him: Devil Jin's
        # u/f+2 (Decapitating Sword) goes into it at frame 1 (without Tekken 8's own-fighter test)
        ('key:3da3c1c7', 'key:3da3c1c7', [('key:5f64976c', None, {'without': (224,)})]),
    ],
    # his own moves' inputs: first in Devil Jin's command groups (as his move `like`), or in a move's list
    'rows': [
        {'like': 'key:19372d97', 'input': 'n+2+3', 'to': 'key:06c4b6de'},
        {'like': 'key:0026f75f', 'input': 'f+2+3', 'to': 'key:ac6536f1'},
        {'like': 'key:dedd3232', 'input': 'b+2+3', 'to': 'key:9adcd015'},
        # (Tekken 8's d/f+2 and d/f+1: d/f+2+3 is Devil Jin's throw, every other pair is his somewhere, 1+3 / 2+4
        # throws, 3+4 / 1+2 his moves. d+1+4 and d/f+1+4 take only his 1+4 (Three Ring Alaya) with down or down-forward
        # held while he walks, dashes or has just pressed down: any direction + 1+4 there)
        {'like': 'key:6f009c7b', 'input': 'd+1+4', 'to': 'key:999dc770'},
        {'like': 'key:3da3c1c7', 'input': 'u/f+2+3', 'to': 'key:5f64976c'},
        {'like': 'key:faa87ac5', 'input': 'u/b+2+3', 'to': 'key:ef3e03ae'},
        {'like': 'key:737fc66c', 'input': 'u+2+3', 'to': 'key:b1400021'},
        {'like': 'key:572e233b', 'input': 'd+2+3', 'to': 'key:1425115d'},
        {'like': 'key:623d0dc0', 'input': 'd/b+2+3', 'to': 'key:1a8a75ae'},
        # his teleports are on Jinpachi's inputs (his Astral Projection's; the user's choice):
        # f+3+4 forward, b+3+4 back. Tekken 8 has the one on f+3+4 (forward), which Devil Jin's rows into Mourning Crow
        # pressed f+3+4 go to (his f+3 still enters Mourning Crow); his b+3+4 is b+3 once more in Tekken 8 (both rows
        # enter the same kick), so nothing is lost by the one back
        {'like': 'key:02b46317', 'input': 'f+3+4', 'to': TELEPORT, 'retarget': True},
        {'like': 'key:ea89de0e', 'input': 'b+3+4', 'to': TELEPORT_BACK, 'retarget': True},
        # ... and both as hands press them. TTT2 takes the first button as it comes, so the other one, the stick a moment
        # late or let go a moment early made f+3, b+3 or Fly (3+4) of it. The second button: up to 8 frames after f+3,
        # b+3 and b+4 (none of them has a string with it that early: f+3's 4 is taken from frame 20), 5 after f+4 and f,F+4
        # (f+4,3 is a string); the stick: up to 3 frames after the buttons (into Fly), or tapped and let go before them, 10
        # frames from its press (the moves a tap of f or b leaves him in: their frames go on from the step's)
        {'into': 'key:02b46317', 'input': '4', 'window': (1, 8, 1), 'to': TELEPORT},              # f+3
        {'into': 'key:2bc95cc4', 'input': '3', 'window': (1, 5, 1), 'to': TELEPORT},              # f+4
        {'into': 'key:ea89de0e', 'input': '4', 'window': (1, 8, 1), 'to': TELEPORT_BACK},         # b+3
        {'into': 'key:cc3e467d', 'input': '3', 'window': (1, 8, 1), 'to': TELEPORT_BACK},         # b+4 (Devil Jin's: frame 1)
        {'into': 'key:e5954bb6', 'input': '3', 'window': (1, 8, 1), 'to': TELEPORT_BACK},         # b+4 (his own from there)
        {'into': 'key:ffa73b09', 'input': 'hold f', 'window': (1, 3, 1), 'to': TELEPORT},         # Fly
        {'into': 'key:ffa73b09', 'input': 'hold b', 'window': (1, 3, 1), 'to': TELEPORT_BACK},
        {'into': 'key:4d42ebe7', 'input': 'n+3+4', 'window': (1, 10, 1), 'to': TELEPORT},         # f, let go
        {'into': 'key:e7d7939e', 'input': 'n+3+4', 'window': (1, 10, 1), 'to': TELEPORT_BACK},    # b, let go
        # from a dash (f,f+3+4), where f,F+4 took it
        {'into': 'key:3db39307', 'input': 'f+3+4', 'window': (1, 32767, 1), 'to': TELEPORT},
        {'into': 'key:1e1566f7', 'input': '3', 'window': (1, 5, 1), 'to': TELEPORT},              # f,F+4
        {'like': 'key:6f009c7b', 'input': 'd/f+1+4', 'to': 'key:33cac233'},
        # run b+3+4, in any of the run's four moves: back, as from his stance. Tekken 8 plays a vanish of its own there
        # (key:fa7a8180) whose appearance its engine moves to the opponent (0x82ab, no TTT2 form)
        *({'into': run, 'input': 'b+3+4', 'window': (1, 32767, 1), 'to': TELEPORT_BACK}
          for run in ('key:d8ba327e', 'key:55d466c8', 'key:b4050732', 'key:2b658105')),
        {'into': 'key:7ff2d715', 'like': 'key:c93cc54e', 'input': '2+3', 'to': 'key:3c26d8de'},   # f,n,d,d/f+2+3
        # (2+3 on the same frame as d/f, as an electric is pressed: the dash's first step, where Devil Jin's d/f+2+3
        # throw took it; from his stance d/f+2+3 is still the throw)
        {'into': 'key:99b85ca4', 'input': 'd/f+2+3', 'window': (1, 5, 1), 'to': 'key:3c26d8de'},
    ],
}

# ------------------------------------------------------------------------------------------------ model
TEKKEN8 = {
    'costume': '1p',            # (Tekken 8 has no second costume of his: player 2's colours are 'colours_2p')
    # player 2's colours (the user's choice: Tekken 8 has none): his 1P costume's with the wings' and neck feathers'
    # gold (their ID01 colour, Fresnel colour and subsurface colour) pale silver-white; drawn by an added 2P colour
    # layer over each (they are drawn unlit: MATERIALS; TTT2's one per-player colour, the colourable cloth's palette, is
    # lit)
    'colours_2p': {m: {'ID01_Color': {'r': 0.93, 'g': 0.95, 'b': 1.0, 'a': 1.0},
                       'Fresnel Color': {'r': 0.85, 'g': 0.9, 'b': 1.0, 'a': 1.0},
                       'SSS_InSideColor': {'r': 0.85, 'g': 0.9, 'b': 1.0, 'a': 1.0}}
                   for m in ('MI_CH_xxa_exp', 'MI_CH_xxa_neck_feather')},
    'layers': (),
    # his wings' and neck feathers' 2P layers, added to them (convert/colours.py fit_add: player 1's adds nothing,
    # player 2's the blue and green that turn their gold silver-white, texel by texel), by these gains (R, G, B): TTT2
    # lights it as a cloth facing up (model.ADD_NORMAL), and on the Practice stage it adds more than in step with its
    # colour (with the stage's bloom) over his unlit wings' gold (~229 219 140 there): at 3 player 2's wings went
    # lavender and cyan (blue clipped on nine pixels in ten), at 0.7 cream (~229 225 180), at (0.7, 0.4, 1.6) lilac
    # (~230 223 237, blue clipped on four to six in ten), at (0.7, 0.9, 1.2) 230 231 220 with blue clipped on a
    # quarter of the wing (its long feathers below the coverts); blue clips from about 1.1 on (his unlit gold's red
    # stays at ~230 there: a whiter wing needs a blue over it). The stage's light takes the layer and the unlit gold
    # under it apart: against the Practice stage the Moai stage draws the gold x0.93 and the layer x1.9, Fallen Garden
    # x0.65 and x0.7 (any normal: lit from below, x1.75 and x1.6). At (0.7, 0.85, 1.05) his primaries were white on
    # the Practice stage (230 237 232) and lavender on Moai (183 188 227), at (0.7, 0.95, 0.92) cream on the Practice
    # stage (232 224 211), at (0.7, 1.4, 1.15) lilac (coverts 223 210 217, primaries' blue clipped on six pixels in
    # ten): white there takes about this much, a cool white on Moai (whose light no gain follows). His coverts take
    # less of the stage's light than his primaries (0.62 of it on the Practice stage, 0.86 on Moai, 0.8 on Fallen
    # Garden): at a blue that whitens them (1.6) his primaries' blue clipped on half of them, at 0.92 a cream band.
    # The Moai stage lights the layer x2.6 over his coverts and x1.9 over his primaries against the Practice stage: at
    # (0.7, 1.95, 0.83) (coverts ivory, primaries white on the Practice stage) his wings were cyan there, green and
    # blue clipped on three pixels in four; these draw them a warm white on the Practice stage, cool on Moai
    'layer_add': {'MI_CH_xxa_exp': (0.7, 1.27, 0.62), 'MI_CH_xxa_neck_feather': (0.7, 1.4, 1.0)},
    # his wings' layer at 1.55 over the top of their texture (his coverts and small feathers, his long feathers' tips),
    # 0.9 over its bottom half (his long feathers down to their quills): his primaries' blue clipped on a quarter of
    # them at 1.55 all over (each long feather runs from its tip high in the texture to its quill at its bottom: by
    # the model's height, the texels the feathers share mixed his coverts' height in, nothing changed)
    'layer_rows': {'MI_CH_xxa_exp': ((0.45, 1.55), (0.55, 0.9))},
    # his wings' and neck feathers' colours filled in under their alpha (dark texels round the feathers: bake.fill_under)
    'fill_under': ('MI_CH_xxa_exp', 'MI_CH_xxa_neck_feather'),
    # his wings and neck feathers glow (pale gold, near white at the feather tips): their emission baked into their
    # colour (tekken8/bake.py glowing_cloth), by these gains (the wings' whole glow made 43% of their texels white)
    'emission': {'MI_CH_xxa_exp': 0.35, 'MI_CH_xxa_neck_feather': 1.0},
    # his face's skin alone takes the skin's colours (the silver scales round it, tx03_MTM R, keep theirs: the skin's
    # hue turned them green-olive; a little warmer, 'other': TTT2's skin shader's sky took them to a cyan-blue), with
    # the gold lines on his temples and chin (its decal) painted in a pale gold-white (its own colour, DecalColor x 30,
    # is white through Tekken 8's tone curve, and the stage's green light took white to lime; (1, 0.72, 0.25) read
    # lemon yellow, (1, 0.85, 0.55) and (1, 0.9, 0.7) yellow-gold), the scales a little warm and less green ('other':
    # (1.05, 1, 0.88) left the cheek guard cyan-green on the Practice stage); his face and neck at gains of their own:
    # TTT2's skin shader draws a skin far more saturated than its texture (sRGB ~200 172 155 came out orange, ~171 98
    # 61, against Tekken 8's ashen ~175 141 136); at (1.08, 1.45, 1.7) his face read yellow-green on the Tulip stage
    # (~206 214 163) and white at the intro's close-up
    'skin_mask': {'MI_CH_xxa_face_skin': {'mask': ('tx03_MTM', 0), 'gain': (1.0, 1.15, 1.6),
                                          'decal': (1.0, 0.93, 0.8), 'other': (1.08, 0.96, 0.92)},
                  'MI_CH_xxa_body_skin': {'decal': False, 'gain': (0.95, 1.2, 1.65)}},
    # his armour (id4: tekken8/bake.py bake_id4's look): its crystals' gold glow kept gold and laid over the crystal
    # (Tekken 8's tone curve takes it to white, and added to the crystal's own colour it went paler: his chest's
    # emblem, horns and crest read cream and khaki), its metal a dark steel, cool (Tekken 8's near-black and slate,
    # blue of grey, sRGB ~29 29 33 to 65 65 76): its plain metal's texture ~76 80 94 (TTT2's stage light warms it
    # to R about G; at metal 0.35 and tint (1, 1.08, 1.75), ~112 110 137, he read lavender, a pale lilac chrome on
    # bright stages; at (1, 1.26, 1.75) his feet read periwinkle on the Practice stage, at (1, 1.24, 1.62) navy in the
    # Winter Palace); its crystals' gold lines at 2.5 times their glow, less of it towards white ('hue'; at 1 they read
    # an ochre smear at fight distance); his body's IDs' own glow left out ('fill'): the crystal's gold lines alone,
    # as Tekken 8's thin line-art emblem on his dark chest (its ID area's glow filled the emblem, stretched over his
    # whole chest: a butter-yellow plate at the close-up), its faint parts less ('lines': the crystal's glow by its
    # mask squared; any faint crystal glowed full gold in the bake); his body's half-metal patches (pale mauve, round
    # the emblem and inside his arms) drawn as his metal ('least_metal': TTT2 lit them rose-pink, as skin). His head
    # keeps its IDs' glow (the gems on his crest)
    'id4_look': {'MI_CH_xxa_body': {'hue': 0.45, 'glow': 2.5, 'over': 1.0, 'metal': 0.075, 'tint': (1.0, 1.03, 1.1),
                                    'fill': 0.0, 'lines': 2.0, 'least_metal': 0.85},
                 'MI_CH_xxa_head': {'hue': 1.0, 'over': 1.0, 'metal': 0.075, 'tint': (1.0, 1.03, 1.1)}},
    # his body's colour texture at 1024 texels (his chest's emblem is a small part of it, drawn over his whole chest:
    # at 256 its gold flames read as two pale plates)
    'big': {'MI_CH_xxa_body': 1024},
    # his armour's metal: TTT2's reflections went to white streaks down his thighs (as Clive's plates) and his feet to
    # a blue-white chrome on the Tulip stage at (0.7, 0.4) (at (0.35, 0.1) hardly darker there: its sun)
    'shine': {'MI_CH_xxa_body': (None, 0.5, 0.25, None)},
    # his wings (PREFABS) bound folded down his back as his list-3 clip 0 holds them at rest (their mesh is bound
    # spread, 3 m high and wide): tekken8/model.py rest_pose
    'rest_clip': (3, 0),
    # his wings' 18 feathers of 55 cm or more (their primaries, down to his knees) crossed (model.cross_cards: each
    # with a copy turned a right angle about its long axis): folded, they face 38 degrees off his left-right axis
    # towards his back, edge-on to a camera at his side and 40 to 60 degrees towards his front or back as in his
    # stance (the right wing's as player 1, the left one's as player 2): long thin straight lines from his hand and hip
    # to the wing tips. Turned to face his sides instead they read as feathers in his stance, but went edge-on (thin
    # strips) in moves that swing his wings
    'cross_cards': {'MI_CH_xxa_exp': 550},
    # his wings and neck feathers drawn unlit with one normal (model.flat_normals): TTT2 tints an unlit part by a hit's
    # light at its normal, and the crossed copies and their feathers took it card by card (salmon and sage stripes)
    'flat_normals': {'MI_CH_xxa_exp': (0.0, 1.0, 0.0), 'MI_CH_xxa_neck_feather': (0.0, 1.0, 0.0)},
    # his beams (Devil Jin's lasers, kind 0; his own from the chest, 22, the arm, 23, and the halo, 24) as TTT2 laser
    # kind 0 (Devil Jin's, from the forehead: convert/moveset.py BEAM8; no TTT2 kind starts at the chest or a hand,
    # and kind 14, half a metre ahead of the hips, draws no beam); None: a beam going on in the next move (Judgement
    # Wings, Wing Cannon and Hook Kick Blast leave their move three frames after it starts: TTT2's ends with the move)
    'beam': {0: 0, 22: 0, 23: 0, 24: 0, None: 0},
    # his chains and blades of light hit as far as Tekken 8 has them (convert/summons8.py FAR BOXES): d+1,1's and
    # 1,1,1's gold chain 2.05 m ahead of him (his fist: 0.82), u/f+2's Radiant Blade 2.6 m, u+2+3's blade up to 3.5 m;
    # the gold chain's lower edge 15 cm lower than Tekken 8's (a value chosen by live runs, not Tekken 8's): d+1's
    # stagger bends TTT2's opponents lower, and from d+1's full reach (the Practice demo's distance) the chain passed
    # 2 cm too high over Dr. Bosconovitch and just touched Xiaoyu
    'far_lower': {'key:71978b15': 150.0},
    # drawn with TTT2 Angel's laser (convert/moveset.py BEAM_LOOK)
    'beam_look': 'ang',
    # the lightning crawling up his body as a laser charges, a hand glows or he throws, left out (the donor's purple
    # lightning in TTT2, his body dark blue in it: convert/moveset.py PROP_DROP8)
    'drop': (0x8031,),
    # his effects end with the move that spawns them (his charge balls stayed on his hands through his stance:
    # convert/moveset.py EFFECTS_END8)
    'effects_end_with_move': True,
}

# the vertices of his model the game skins (model.VERTEX_BUDGET): his body with head and face is one mesh of 54727, his
# wings (PREFABS) 7206 and their two 2P layers (TEKKEN8 'layer_add') twice that; four of him in a tag match fit the
# stream-out buffer a fight's first frame skins them all into (about 275000: roster.cpp kSkinningRoom)
VERTEX_BUDGET = 68000
# his skin's colour gain (skin.py): the measured one (~1.58 1.83 2.13, from the fighters nearest his pale face in
# brightness) took his face texture to sRGB ~221 202 176, paler and yellower than any other Tekken 8 fighter's (Victor
# Chevalier's 171 145 127, Reina's arms 206 167 156), and TTT2's skin shader drew it orange-yellow, clipped (sRGB ~255
# 172 84); Tekken 8's pictures show a pale skin (~185 150 132): this gain gives a texture of about 200 172 155 (his
# face and neck take their own: TEKKEN8 'skin_mask')
SKIN_GAIN = (1.26, 1.28, 1.63)

# his wings' and neck feathers' colour (a linear gain: model.py GAIN, R, G, B): TTT2 draws them (unlit) about a
# quarter brighter than their texture on the Practice stage: at their baked colour the wings' gold clipped to a flat
# pale yellow (sRGB 255 255 183 on screen, nine texels in ten), at this one their feathers' shading shows, a little
# warmer than the texture's (dimmed, Tekken 8's gold read olive). Each stage scales an unlit colour by its own factor
# (against the Practice stage: Tulip x1.75, Moai x0.93, Fallen Garden x0.65; Clive's glow material the same as this
# one): his wings clip on the brightest stages and dim on the darkest at any gain
GAIN = {'MI_CH_xxa_exp': (0.72, 0.66, 0.68), 'MI_CH_xxa_neck_feather': (0.78, 0.72, 0.74)}

# part -> (TTT2 mesh name, the bone the mesh is bound to as a whole, draw order): his body holds his head and face
MESHES = {
    'bdf': ('anj_bdf_1p', 'KOSHI_jnt', 0),
}

# ------------------------------------------------------------------------------------------------ wings
# His wings (the costume's ex0, the mesh of Tekken 8's Devil Jin's wings) on his body's rig, moved by the list-3 clips
# his moves' 0x8683 rows name (convert/prefabs8.py A WING): spread, flapping and folded in Wing Burst (2+3), f+2+3,
# Judgement Wings, Hook Kick Blast, Wing Cannon, Devil Jin's intros and win poses and his own intro; folded down his
# back when no clip plays (bound so: TEKKEN8 'rest_clip'; REST_SUMMONS: out), open in the air ('airborne_clips'). No
# body clip of his moves them.
PREFABS = {
    'tables': '/Game/Character/Blueprints/DataTable/MissileAnimData/xxa/MAD_xxa_%s',     # (no creature of his: unused)
    'kinds_order': (),
    'models': [
        # (14 joints, 7 a wing, and Spine2, all weighted; 7206 vertices of 252 feather pieces kept whole: decimated,
        # the feathers came apart, as Clive's)
        {'name': 'wng', 'weapon': 'pf_wng', 'mesh': '/Game/Character/Item/model/unique/xxa/extra/xxa_exp/meshes/'
         'SK_CH_xxa_exp_1p', 'kinds': ('*body',), 'summon': 0, 'bones': 15, 'vertices': 7206, 'body_clips': True,
         'top': 'Spine2', 'under': 'MUNE2_jnt'},
    ],
    # in the air they open, flap and fold as he lands, as TTT2's program does with its own Devil Jin's (prefabs8 WINGS IN
    # THE AIR), by the clips Tekken 8 keeps for it at the head of their list and starts from no move
    'airborne_clips': {'open': 1, 'loop': 3, 'close': 4, 'height': 500},
}
# the wings' still weapon on his chest (numbered below their bones: the game makes inverse binds in number order)
WEAPONS = [
    {'bone': 'pf_wng', 'parent': 'MUNE2_jnt', 'still': True, 'summon': 0, 'number': 599, 'prefab': True},
]
REST_SUMMONS = (0,)                      # his wings: always out (no move of his hides them)
# (Lars's own effect, a purple lightning: in Victor's moves it came up as a white square a metre wide)
DONOR_EFFECTS = False

# ------------------------------------------------------------------------------------------------ effects
# the Tekken 8 effects his moves spawn (0x8039; convert/effects8.py): id -> the body part they are drawn at (TTT2's
# records: 4 KUBI, 5 ATAMA, 8 / 12 UDE right / left, 9 / 13 TE right / left), (0, 'floor'): from the floor under him,
# 'row': the part each Tekken 8 row names (an id spawned at several). Left out: the ids his effect table has not (Devil
# Jin's: Tekken 8 draws nothing for them on him); 25, the fires along a laser's way (each placed by a row only the arcs
# read: all seven would burn at his hips); 15-17 (the electric's: it has Kazuya's lightning, moveset.electric_rows)
TEKKEN8_EFFECTS = {
    90: 5,                      # his halo, behind his head (offset below): beams, Wing Burst, Radiant Blade, ...
    60: 8,                      # Wing Burst's barrier, before his right forearm
    22: 4,                      # the feathers flying off his back in Wing Burst, Seraph Kick and Devil Jin's rushes
    21: 8,                      # ... their lightning round his right forearm
    23: (0, 'floor'),           # ... the chain lashing down to the floor
    62: 9,                      # Radiant Palm's (f+2+3) and Angel Heel's rising wind, from his right hand
    64: (0, 'floor'),           # the warp of his teleports on hit (u/b+2+3, Hook Kick Blast, Jab Chain)
    65: (0, 'floor'),           # Thunder Chain's shockwave on the floor
    66: 8, 68: 12,              # the light blades along his right (u/f+2+3) and left (u+2+3) forearm
    67: 'row',                  # ... their sparks as they swing (right forearm, left forearm)
    19: 12,                     # the chain from his left forearm (Devil Jin's Infernal Shackle family, d+1 strings)
    24: 'row',                  # Gates of Hades' chains, at six parts
    1: 'row', 4: 'row',         # Demon's Lance's charged ball and its hit, at the hand the row names
}
TEKKEN8_TRAILS = True           # the trails of his claws and light blades (0x831c; convert/trails8.py)
# their joints (his KisekiList's: claws on the index fingers' last joint, blades along the forearms) on his body:
# Tekken 8's L/R_Index3 is TTT2's HITO1, at that place in TE's frame (mm); LowerArm is UDE
TEKKEN8_TRAIL_SOCKETS = {'L_Index3': ('body', 'TE_L_jnt', (220.8, 0.0, 51.7)),
                         'R_Index3': ('body', 'TE_R_jnt', (220.8, 0.0, 51.7)),
                         'L_LowerArm': ('body', 'UDE_L_jnt', (0.0, 0.0, 0.0)),
                         'R_LowerArm': ('body', 'UDE_R_jnt', (0.0, 0.0, 0.0))}
# how they are drawn (convert/trails8.py bake): lights added to the picture (add), gold as Tekken 8's (tint: the
# filmic curve turns its gold cream): the claws (kinds 0 and 2) the six thin streaks their texture draws (lines: an
# Alpha of 10 filled them into one band 2 to 4 m long); the blades' sweep (kind 4) its last layer a rim, the light
# through it a quarter (a 2 m sheet hid the stage), darker (a white band to the screen's edge as the blade swept),
# trailing the blade by 10 frames (tail: by Tekken 8's 30 the whole swing stayed, a bar to the screen's edge).
# Nothing left in the air (clean: Devil Jin's red claws 1 and 3 draw almost nothing, the blades are light, not fire;
# they left orange clouds and embers along each swing)
TEKKEN8_TRAIL_LOOKS = {0: dict(add=True, lines=True, body=0.6, tint=(1.0, 0.8, 0.45)),
                       1: dict(clean=True),
                       2: dict(add=True, lines=True, body=0.6, tint=(1.0, 0.8, 0.45)),
                       3: dict(clean=True),
                       4: dict(edge=True, body=0.25, add=True, tint=(0.75, 0.58, 0.32), clean=True, tail=10)}
# the light blades' (66 right, 68 left). Their charge, the spirals and rings that close in round the forearm, is 2 to 5 m
# across by the files' numbers, in a system whose own box is 0.8 m round the arm: here it lay over the whole picture. Only
# dimmed (by the bright Fiji stage) it was still a veil over both fighters on a dark one, hiding
# almost everything, so each is brought to about 0.6 m round the arm; what stands 2.5 m and more out along the blade is left
# out. Judged on the darkest stages (Winter Palace, Fallen Garden)
_BLADE = ((r'^(ring_aura01|flow_color_01)$', {'drop': True}),   # (rings 19 m out; a 3.7 to 5.6 m spiral, turned at random)
          (r'^charge_aura$', {'size': 0.12, 'dim': 0.2}),       # (a 4.9 m sheet, turned at random)
          (r'^charge_aura_L$', {'size': 0.2, 'dim': 0.2}),      # (a 5 m spiral)
          (r'^charge_aura001$', {'size': 0.55, 'dim': 0.2}),
          (r'^ring_aura_charge', {'size': 0.5, 'dim': 0.3}),    # (its rings a white oval over him)
          (r'^beam_blade', {'dim': 0.15}), (r'^Core$', {'dim': 0.5}),   # (the blade gold, not a white sheet when it
                                                                        # points at the camera)
          # (GPU sparks guessed as 20 cm glows, hundreds: his body a white shape in them; its glows)
          (r'^(charge_particel|blade_Particle)$', {'size': (3.0, 1.0), 'dim': 0.4}),
          (r'^(CoreAura|CoreBurst|Glow001|haze_)', {'dim': 0.3}))
# how they are drawn (convert/effects8.py): as the emitters' own scripts draw them; GPU emitters' numbers are not in the
# files (approximated by role, tuned by the frames)
TEKKEN8_EFFECT_TUNE = {
    'measured': True,
    'skip_materials': r'^.*VAT_',                   # (animated meshes: a still pose is a blob)
    'offset': {90: (-30.0, 30.0, 20.0)},            # (cm: ahead, right, up) the halo's emitters sit 30 cm to one side
                                                    # in the head's frame (ATH_Head_Top: x his side, y ahead): behind
                                                    # the head here, at the top of it
    'bone_frame': (66, 67, 68),                     # the blades and their sparks along the forearm, not ahead of him
    'system_roles': {
        # (the halo's ring lies flat in Tekken 8, turned at random about its own axis only: the mesh's x up, no tilt)
        90: ((r'^Pattern02001$', {'pre': (0.0, 90.0, 0.0), 'turn': (0.0, 0.0, 0.0)}),),
        60: ((r'^(Aura_Yellow|Ring_Aura)', {'dim': 0.25}),),    # (the barrier's dome hid him whole, then the opponent)
        # (GPU sprites guessed as round 20 cm glows: flat white discs at his chest and hands)
        22: ((r'^(Dust|Line|Aura003)$', {'drop': True}),),
        21: ((r'^Dust$', {'drop': True}),),
        # (Demon's Lance: a 2.8 m sprite of a picture-bending material, a chromatic flare and a lightning mesh at 200 a
        # second, drawn as their textures: a chrome slab of black and white noise)
        1: ((r'^(Core001|chromatic|LightningBallRed)$', {'drop': True}),),
        4: ((r'^Aura$', {'drop': True}),),
        # (the warp's rising lines and the floor line, white in the hundreds, outlived the move (before
        # effects_end_with_move), then dropped: he vanished with nothing to show it; its floor swirls and glows a white
        # disc 2 m wide round his feet at full strength; GPU sparks guessed as 20 cm glows)
        64: ((r'^(tail001|Line_)$', {'dim': 0.3}), (r'^Wind_Ring$', {'dim': 0.15}),
             (r'^Glow$', {'dim': 0.3}), (r'^Glow001$', {'dim': 0.35}), (r'^windBottom002$', {'dim': 0.2}),
             (r'^Aura_Around$', {'dim': 0.7}), (r'^Particle001$', {'size': (3.0, 1.0)})),
        # (its lavender swirl, 1.5 m, and gold streaks, 3 m: a white slab, then a white column rising over 25 frames)
        62: ((r'^Impact_Purple$', {'dim': 0.06}),                # (with the tail below: a white blot over him)
             (r'^Impact002$', {'dim': 0.1}), (r'^Aura003$', {'dim': 0.3}),
             (r'^(wind|windBottom002)$', {'drop': True}),       # (a flat white cloud 1.3 m wide on the column)
             (r'^Shitaji001$', {'dim': 0.3}),
             (r'^Line001$', {'drop': True})),                   # (a dark veil: a muddy band 2.6 m tall here)
        66: _BLADE, 68: _BLADE,
        # (the chain's cones and tube, 1.2 to 2 m out along no chain: yellow hourglasses past the opponent with a
        # black star at their tips; Ring001, a tube 3.5 m wide: Gates of Hades' glow round him, six at once;
        # AuraPurple02, Devil Jin's dark aura: a yellow cloud with black blots over half the screen)
        19: ((r'^(Tube|Burst001|Ring001|AuraPurple02)$', {'drop': True}), (r'^Core$', {'dim': 0.3}),
             (r'^Aura001$', {'dim': 0.25}), (r'^Aura002$', {'dim': 0.4})),
        24: ((r'^(Tube|Burst001|Ring001|AuraPurple02)$', {'drop': True}), (r'^Core$', {'dim': 0.2}),
             (r'^Chain(Main|Small)$', {'dim': 0.25}),
             (r'^Aura00[12]$', {'dim': 0.25}), (r'^tail001$', {'dim': 0.08})),
    },
    'roles': ((r'^tail', {'dim': 0.15}),),          # the streaks of light (rising wind, warp, chains: hundreds in
                                                    # Tekken 8's units) were white blots in the frames
}
# Lars's tops would take his head and face, which are in his body mesh (convert/wardrobe.py)
WARDROBE = False

# Tekken 8 material instance -> (template, use its normal map, keep the colour texture's alpha); None: left out.
# Only exceptions: tekken8/bake.classify picks the kind from the material's base material and name.
MATERIALS = {
    # his wings glow in Tekken 8 (pale gold, near white at the feather tips: their emission, baked into their colour by
    # TEKKEN8 'emission'); lit by TTT2's stages they came out olive (their camera side lit at about a seventh of their
    # colour, as Clive's lit summons came out dark): drawn unlit, alpha-tested
    'MI_CH_xxa_exp': ('glow_cut', False, True),
    'MI_CH_xxa_neck_feather': ('glow_cut', False, True),   # (his nape's feathers, the same: lit they were olive strands)
    'MI_CH_ant_add_tealine': None,                # the wet line along the lower eyelids (an additive layer)
    'MI_CH_ant_eye_ao': None,                     # the eyes' ambient occlusion shell (a blurred dark layer)
    'MI_Cal_Mesh': None,                          # an invisible mesh the game measures the body with
}

# Material templates in the donor's files: (archive entry name or key, mesh, polygon); Jun's, as for every Tekken 8
# fighter
TEMPLATES = {
    'skin': ('jun.nud', 'ude_A_O_OBJ', 0),        # skin with a normal map
    'mouth': ('jun.nud', 'cha:kao_O_OBJ', 0),     # mouth and teeth
    'eye': ('jun.nud', 'cha:kao_O_OBJ', 2),
    'overlay': ('jun.nud', 'cha:kao_O_OBJ', 7),   # a blended layer over the face
    # unlit, alpha-tested, skinned: Mokujin's sword's core, mok_1p_sword in data014 (Clive's, his wings)
    'glow_cut': (0xC27C81BA, 'mok_1p_sword_O_OBJ_nomerge', 1),
    'cloth': (0xD4F28D09, 'jun_upb_1p_b', 0),     # a costume part of Jun's (her model pack, member 95)
    'hair': (0x5F412CA4, 'jun_hed_1p', 1),        # (member 7): alpha-tested, two-sided
    'colour': (0xD4F28D09, 'jun_upb_1p_b', 2),    # colourable cloth (2P colour layers)
    'colour_alpha': (0xD4F28D09, 'jun_upb_1p_b', 1),   # its alpha-tested variant (the layers take its alpha test)
}
# where the templates' own textures are (their average colours fill the slots Tekken 8 has nothing for)
TEMPLATE_TEXTURES = ['jun.nut', 0x24F8AE59, 0x277C7A37, 0xAD9B60F0, 0x900FD8C4]

# ------------------------------------------------------------------------------------------------ pictures
# his Tekken 8 UI pictures (convert/art.py): Tekken 8 has no bust or costume thumbnail of his: the bust is his curtain
# head (on a transparent background), his whole body the arena's; each with where his face is in it (the eyes' centre
# x, y and eyes-to-chin, in its pixels); the costume picture is cut from the whole body (left, top, right, bottom)
_UI = '/Game/UI/Rep_Texture'
ART = {
    'bust': ('/Game/UI/Widget/Makuai_xxa/Texture/T_UI_Makuai_xxa_ch_head', (830, 890, 390)),
    'body': (_UI + '_Other/ST01_Arena/Character_Full/T_xxa_1p_C', (748, 379, 110)),
    'name': _UI + '/HUD_Character_Name/T_UI_HUD_Character_Name_xxa',
    'costume': (_UI + '_Other/ST01_Arena/Character_Full/T_xxa_1p_C', (150, 150, 1350, 1950)),
}

# ------------------------------------------------------------------------------------------------ voice
# his Tekken 8 voice events (tekken8/voice.py): Play_XXA_Attack_S_001 .. (shouts, damage, KO, special); he has no
# intro or win lines and no announcer call: he plays Devil Jin's intros and win poses and says their lines
# (VOICE_POSES); his Devil Jin moves play the sound ids of Devil Jin's and story Devil Jin's sound data (VOICE_FROM),
# his own event of the same name where he has one
VOICE = 'xxa'
VOICE_POSES = 'swl'
VOICE_FROM = ('swl', 'xxe')

# his name call on the select screen (Tekken 8's announcer has none of his), joined from TTT2's own calls
# (convert/namecall.py words_joined: needs TTT2 only): TTT2's "Angel" to the end of its "l", then the "Jin" of "Devil
# Jin" (from the closure of its J to its end: its pitch falls as a name's end does; the "Jin" of "Jin Kazama" rises on
# into "Kazama"), crossfaded with no silence between them, as "Devil" runs into "Jin"
NAME_CALL_JOIN = {'words': [('ang', 'whole'), ('dvj', 'last')], 'crossfade': 0.015}

# ------------------------------------------------------------------------------------------------ moveset
MOVESET = {
    'name': '[ANGEL_JIN]',      # the moveset's name (in its header)
    # his throws' victims stay where Tekken 8 leaves them as they go down, facing as they lie (convert/moveset.py
    # handoffs8), as for every Tekken 8 fighter since Clive
    'keep_body_handoffs': True,
    # he is Jin: in a team with Jin or Devil Jin he transforms as TTT2's two do, with its Devil Jin's moves (row 26;
    # convert/transformation.py), once the player turns the option on (the runtime's title/transformation.cpp)
    'transformation': 26,
    # his reactions of an opponent in the air keep Tekken 8's own moves (convert/moveset.py own_air8): his juggles
    # float, land and push as Tekken 8's (2+3's 13 frames, u+2+3's spike to the floor, u/f+2+3's own float) instead of
    # TTT2's air hits the reaction evidence put there (38 frames up, the donor's after-bound hop)
    'own_air_reactions8': True,
    # Thunder Chain's throw (f,n,d,d/f+1,1: its victim's own points, Tekken 8's 30; convert/moveset.py throw_points8):
    # 14, so the chain deals 50 in Practice (its hit 30 at Practice's 120%, 36, then the throw), the user's
    # limit; Tekken 8's own data is 30 + 30
    'throw_points8': {'key:3cbbe67a': 14},
    # Demon's Hoof (f,n,d,d/f+3, Dj_sjk02) on a standing or crouching opponent: a hit and a knockdown, the victim slammed
    # straight down and lying (sDm_KAK10_, TTT2's heel-drop slam: never off the floor), where its own reaction (Tekken
    # 8's and TTT2's Devil Jin's dw_nog00 clip) flips the victim over, body off the floor for 25 frames: he seemed to
    # jump (convert/move_overrides.py ground_reaction; its air hit stays)
    'ground_reactions': {'key:1e576f28': 'sDm_KAK10_'},
    # Radiant Blade (u/f+2: 30 damage and a launch) guarded: 20 frames behind, so attacks of up to 20 frames punish it
    # (the user's choice; Tekken 8's guard, sGrd_Toro38, holds the opponent 38 frames: he was only 2 behind)
    'guard_advantage': {'key:5f64976c': {'reaction': 'sGrd_mM20', 'frames': -20}},
    # Thunder Chain's throw (f,n,d,d/f+1,1: his pair of moves, Xxa_#2340 / #2341) flies both 14 m up, which Tekken 8
    # films with a throw camera of its own; TTT2's camera follows them and showed the stage from above. Flown at most
    # 2.5 m high (his hips; the victim about 3 m, a juggle's height: at 3.5 m the camera still rose to the horizon,
    # run K4), its timing, slam and damage as they were (tekken8/anim.py flight_limits)
    'flight_limit8': {('key:8ec06c77', 'key:3cbbe67a'): 2500},
    # his teleports (f+3+4, run b+3+4, and the warps of u/b+2+3, b+2+3, Hook Kick Blast and Jab Chain) fade him out and in
    # with the runtime's warp and its light (convert/moveset.py TELEPORT8: (fade frames, flash frames)): TTT2's hide
    # alone took him away at once: he disappeared with nothing to show it
    # (in: whole again 9 frames after Tekken 8's show; a flash longer than the fade, 12 over 10, held him a blue ghost)
    'teleport_warp8': {'out': (10, 10), 'in': (8, 8)},
    # ... and both are moves of their own (convert/move_overrides.py teleport_clip): Tekken 8's f+3+4 is Mourning Crow's
    # clip (f+3) with a vanish in it, so every teleport began and ended as his f+3. A teleport is to be a move
    # of its own (the user's choice). He steps into a dash, forward or back, fades out in it and comes back at its end, on
    # foot, as Tekken 8's other teleport of his (from a run) does it. 3.9 m forward, as that clip went; 3 m back (ours:
    # Jinpachi's goes 1.84 m). The state is an ordinary dash's all the way, so an attack stops them, also while he is
    # not seen (the user's choice: nothing hits Tekken 8's from frame 2 to 19). 37 and 42 frames, 18 and 23 of them
    # after he is back
    'teleport_clips': {
        TELEPORT: {'clip': 'key:3db39307', 'way': 3900, 'hidden': (10, 19), 'resume': 12, 'vuln': 0x90842},
        TELEPORT_BACK: {'clip': 'key:4efd1c70', 'way': -3000, 'hidden': (10, 19), 'resume': 12, 'vuln': 0xa0842}},
    # f+3+4 carries him to the opponent, not through him (convert/move_overrides.py near_travel: 0.8 m short of him, in
    # steps of 0.4 m): from 1.2 m it shoved the standing opponent 1.7 m back while he was invisible: he seemed to vanish
    # and come back to the same spot. Mourning Crow (f+3, 02b46317), Devil Jin's swoop without a
    # hit, likewise (4 m; he bulldozed him 1.9 m back)
    'near_travel': {key: (800, (1000, 1400, 1800, 2200, 2600, 3000, 3400, 3800, 4200))
                    for key in (TELEPORT, 'key:02b46317')},
    # d+1 in a juggle, 1 pressed on: he vanishes (the same clip) and comes back with the overhead, but d+1 sends the
    # opponent bouncing 3 m away meanwhile and the overhead came down 0.7 m short of him: the vanish takes him half as
    # far again (a tuned value: Tekken 8 moves him in its program)
    'travel_scale': {'key:e2e9efde': 1.5},
    # Lift Kick Blast's (u/f+3+4,1+2) victim: Tekken 8 cuts its camera at frame 31, where he goes from hanging upside
    # down to his knees in one frame; led from the one to the other over the 8 frames before
    'smooth_cuts': {'key:cdb97229': (22, 30)},
    # Devil Jin's moves carry TTT2's Devil Jin names (Dj_sKAM00_, Dj_lpf, ...), not a Tekken 8 code: they are his
    # own (classify8 would call them generic ones the donor lacks, and his stance slot kept Lars's stance)
    'own_moves': r'^Dj_',
    # the round-start moves (the donor's is kept: their mode checks are Tekken 8's)
    'drop_moves': r'^(Swl|Xxa|Dj)_Direct$',
    # the donor's round-start list keeps its targets except its own moves: Lars's stance -> Devil Jin's (his stance
    # here), Lars's intros -> Devil Jin's three and his own, Lars's win poses -> Devil Jin's three
    'direct': [(r'^La_sKAM00_$', 'move', ['key:99e4aaed']),
               (r'^(la|mk)_s', 'anim', ['key:6b59f816', 'key:01ecf68d', 'key:50431a64', 'key:bfb47339']),
               # (a team's win: the same pose for the one who won and for the partner, as Lars's. In the third he
               # flies off: filmed by Lars's shot he was out of the picture, and stayed up there in the last part)
               (r'^la_we', 'anim', ['key:d9cdc1c0']),
               (r'^la_w', 'anim', ['key:d9cdc1c0', 'key:14974ea4', 'key:96cd12fc'])],
    # TTT2 bounds (Tekken 8 has none): where TTT2's own Devil Jin bounds (its data006 row's 467 hit conditions), the
    # six of his eight bound moves Tekken 8's Devil Jin keeps (the same names: Dj_t_slrpF and Jz_Dj_Mix4 are gone);
    # an air hit of one slams the opponent into the floor once per juggle (convert/move_overrides.py set_bound)
    'bounds': {
        'key:2fe106f5': True,         # 1,2,3,4 Shoot the Works: its 3 (Dj_kakatL)
        'key:a9465a5f': True,         # 1,2,3,4: its 4 (Dj_mrkS)
        'key:dd20b80a': True,         # d/f+1,2 Dark Twin Lancer: its 2 (Dj_lusako)
        'key:487101c7': True,         # u/f+3 Reaper's Scythe (Dj_4lk00)
        'key:10880c87': True,         # f,n,d,d/f+4,4 Spinning Demon Scythe: its 4 (Dj_sjk03h)
        'key:dce7865d': True,         # During Fly 3 Amara (Dj_AIR_kick)
    },
}

# ------------------------------------------------------------------------------------------------ command list
# entries of Devil Jin's list (by their name and command text keys) whose input now plays his own move (merge
# 'extend' above): Decapitating Sword (u/f+2: Radiant Blade)
COMMANDS_LEFT_OUT = (
    ('TEXT_000_MOVELIST_NAME_SWL_040', 'TEXT_000_MOVELIST_COMMAND_CMN_070'),
)
# his command list in Practice: Tekken 8's Devil Jin's (his .mvl, converted), then these, walked out of the merged
# moveset's rows (convert/movelist_rows.py): his own moves and the presses that go on with Devil Jin's strings. The
# names are ours
# (the crouch dash, the electrics and the run are entered through the game's input buffers, which the walk does
# not follow: those entries start from that move, after its motion: movelist_rows' 'from' and 'motion')
COMMANDS = [
    'Angel Arts',
    ('key:06c4b6de', 'Wing Burst'),                 # n+2+3
    ('key:ac6536f1', 'Radiant Palm'),               # f+2+3
    ('key:90154b34', 'Radiant Palm Combo'),         # f+2+3,2
    ('key:25d7573f', 'Radiant Palm Kick'),          # f+2+3,2,3
    ('key:a1747406', 'Radiant Palm Finish'),        # f+2+3,2,3,2
    ('key:9adcd015', 'Heart Beam'),                 # b+2+3
    ('key:999dc770', 'Twin Piston'),                # d+1+4
    ('key:5f64976c', 'Radiant Blade', {'from': 'key:3da3c1c7', 'motion': 'u/f+2'}),   # u/f+2 (u+2, u/b+2 too)
    ('key:ef3e03ae', 'Halo Beam'),                  # u/b+2+3
    ('key:b1400021', 'Ascending Strike'),           # u+2+3
    ('key:1425115d', 'Seraph Kick'),                # d+2+3
    ('key:1a8a75ae', 'Angel Heel'),                 # d/b+2+3
    ('key:3c26d8de', 'Judgement Wings', {'from': 'key:7ff2d715', 'motion': 'f,n,d,d/f'}),   # f,n,d,d/f+2+3
    ('key:96b7f31e', 'Wing Cannon'),                # b,f+2,1,2+3
    ('key:33cac233', 'Lance Jab'),                  # d/f+1+4
    # (the demos of the run's moves from 6 m: at the usual 2 m he is on the opponent before he runs, and the buttons
    # gave his dash's kick)
    ('key:83fdf554', 'Gliding Kick', {'from': 'key:d8ba327e', 'motion': 'f,n,f,f*13', 'distance': 6000}),    # run 3+4
    (TELEPORT, 'Teleport'),                         # f+3+4
    (TELEPORT_BACK, 'Teleport Back'),               # b+3+4
    'Extensions',
    ('key:71978b15', 'Low Thrust Chain'),           # d+1,1
    ('key:5385eab2', 'Low Thrust Chain 2'),         # d+1,1,3 (after the pause; in a juggle d+1,1,3,1: no demo)
    ('key:dccab6ab', 'Lift Kick Blast'),            # u/f+3+4, 1+2
    ('key:8a843513', 'Scythe Blast'),               # 4,3,1+2
    ('key:2f2f8792', 'Cannon Blast'),               # b,f+2,1,4,1+2
    ('key:317a7e0a', 'Sweep Chain'),                # d+3,3
    ('key:0bdfa4ef', 'Angel Heel Chain'),           # d/b+2+3,4 (and d+3,3,4: the list shows the shorter)
    ('key:8ba56427', 'Thunder Chain', {'from': 'key:59bed8d6', 'motion': 'f,n,d,d/f+1'}),          # f,n,d,d/f+1,1
    ('key:1019c078', 'Hook Kick Blast', {'from': 'key:f7907138', 'motion': 'f,n,d,d/f+4'}),  # f,n,d,d/f+4,2+3
    ('key:32902ad3', 'Jab Chain'),                  # 1,1,1
    ('key:1e9109fc', 'Jab Chain 2', {'avoid': [TELEPORT, TELEPORT_BACK]}),     # 1,1,1,1 (after the pause; the teleport's 1
                                                                       # goes on to it too)
    ('key:9ffb856f', 'Front Kick Chain'),           # f+4,4
]
