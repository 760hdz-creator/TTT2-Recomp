# Fighting Lounge 2.0: progress and resume point

Last update: 2026-12-15, 8:30 AM. Read this file first. It replaces re-reading the audit and the lounge source.
Background, only if needed: `FIGHTING_LOUNGE_TECHNICAL_AUDIT.md`.

## Where things stand

- Branch `lounge-2.0`, created from `master` at `b96c234` (0.2.19). Commit `08d2b2b` (the native courtyard, the dusk
  look, the pipeline, the tests) is pushed to gitlab, forge and github. **The fighter avatars and their menu (below)
  are in the working tree only, not committed.**
- **Fighter avatars and the fighter menu** (2026-12-15, checked in the game, one loopback instance): `F` / `LB`
  opens CHOOSE YOUR FIGHTER (54 fighters and DEFAULT FIGURE, four columns). The camera turns to the avatar's front,
  the fighter under the cursor shows at once, Enter / A keeps it, Esc / B puts the old one back. The choice is saved
  as `[Game] LoungeFighter=<code>` in the settings file. Seen in the game: the menu, the live preview (Armor King,
  Alex, Asuka loaded one after the other), the chosen fighter standing in the courtyard from behind, the saved
  setting. Also seen there for the first time: the dusk look (sky, mirror floor, bloom, lanterns, petals).
  - The models are **never shipped**: `python port/tools/lounge_re/avatars.py --all` builds one `<code>.glb` per
    fighter from the player's installed game into `%LOCALAPPDATA%\TTT2Recomp\lounge_avatars\`. Each is one skinned
    mesh in the bind pose (file version 8) of the fighter's first costume: every part the game's item table lists
    for it (hair, upper body, lower body, and gloves, inner layers, glasses, masks, sashes, tails, capes), the face
    from the fighter's base body, the skin the costume leaves bare (also from the base body: patches of 24 triangles
    or more that are not within 15 mm of the costume, have no cloth within 40 mm along the normal, and join the
    costume's edge; Christie's forearms came from this), the cloth colours baked into the textures, hair with alpha
    test. Every vertex is bound to at most four of up to 96 joints: the 22 main joints, 30 finger bones, 2 upper
    eyelids, skirt and coat panels on the hips, hanging chains (sashes, tassels, straps, and hair of 300 mm or more:
    braids, ponytails, headband ends) and stiff pieces (tails, long rigid parts: they keep their shape and are
    turned up about their root when their lowest point would go under the floor). 24 to 75 joints.
  - **Surface detail** (2026-12-15): the game's materials have four textures; the avatars used only the first.
    The builder now also writes the second as a normal map (the game packs x in alpha and y in green) and the
    third as specular strength, roughness and mirroring, and the fighter shader uses both (the tangent frame comes
    from screen derivatives, so the skinned mesh needs no tangents). Hair and see-through materials keep the old
    shading. About 30 MB of video memory a fighter (was 13); the renderer keeps up to 24 fighters and 512 MB.
    **Fine detail** (2026-12-15, file version 9, `lounge_detail.h`): three tiling patterns made from arithmetic
    in the renderer (skin creases, a cloth weave, leather grain; no file, nothing from the game) are added over the
    fighter's own maps, 0.1 m of surface to a repeat, and fade with distance through their mip levels. The builder
    says which pattern a texel gets in the specular map's alpha (hard where the map mirrors or shines strongly,
    skin where the colour texture has a skin tone, cloth for the rest: a guess, the game does not store it) and
    how often the pattern repeats across each material's texture (`extras.detail`, from the mesh's surface area).
    **Optional upscale**: with `TTT2_LOUNGE_UPSCALER` set to the path of `realesrgan-ncnn-vulkan.exe` the builder
    doubles colour textures of up to 512 a side on the player's PC (results kept in `lounge_avatars/upscaled`).
    Measured on Miguel: 69 MB of video memory instead of 34, 16 s more build time, and from 1.5 m the gain is
    small (slightly sharper creases and denim); the weave pattern does more. Off unless the variable is set.
    **Texture edges** (2026-12-15, file version 10): a texture entry of a game material says, in its bytes +0x0C
    and +0x0D, whether the texture repeats (0) or stops at its edge (2), across and down. MEASURED on six
    fighters: every material whose coordinates run far past 0..1 has 0, every 2 stays inside. The builder writes
    it as the glTF sampler and the renderer uses it. Without it hairline pieces, whose coordinates reach a little
    past the edge, showed the texture's other edge as lines across the forehead (Nina).
    **Hair that hangs**: a chain of hair bones of 150 mm or more (was 300) hangs. Nina's ponytail lies straight
    back in the bind pose and Xiaoyu's pigtails straight out; the game swings them down.
    NOT verified: the sign of the normal map's two axes (raised or sunk detail). A check on the maps themselves
    (are they the slopes of one height field?) gave no clear answer; the renders look right for cloth folds.
  - **Which parts a fighter wears** comes from the game's own item table (a binary XML file per fighter, format
    in `port/tools/lounge_re/bxml.py`): its "default costume" items name each model file and give its number among
    the models of the fighter's pack. Until 2026-12-15 the builder took only the models whose mesh is named
    `<code>_upb_1p`, `_lob_1p`, `_hed_1p`, `_fac_1p`, which missed every part named otherwise: Miguel's hair,
    Leo's inner shirt with the hands, Devil Jin's forearms, Christie's gloves, the glasses of Dr. B, Sebastian,
    Violet, P. Jack and Raven, Kunimitsu's mask, Yoshimitsu's sword, Lars's cape, Angel's wings, King's tail,
    sashes and cloth panels. Left out on purpose: items for one move (Alisa's chainsaws, Lars's phone, Ogre's
    snake, Devil Jin's wings), Kazuya's devil form, the weapons Mokujin and Combot borrow, glow effects, and
    the meshes that only drive the cloth simulation. Raven's sunglasses have no bones and are placed by an offset
    that was not found: they are put in front of the eyes where other fighters' glasses sit (an estimate).
    Jack-6, Miharu, Tiger and Unknown have tables too but are not in the lounge's list of 54. Ogre was
    taken out of the list on 2026-12-15: his materials are packed differently, he renders nearly black and has no
    detail maps; a saved choice of Ogre falls back to the default figure.
  - **Which skeleton a costume part uses** is in the item table too (found 2026-12-15): `bi` is the BONE's number
    in the fighter's pack, `bci` its number, from 1, in the shared pack (archive 17). The fit below is only the
    fallback now (Combot, Forest Law's upper body, Feng's trousers, where the named one has too few bones or fits badly).
    With the right skeletons Ogre's parts are bound correctly, and Angel's wings turned out to be spread in the
    bind pose (2.9 m across): the builder folds each wing on its own bones (angles searched for: clear of the
    legs' swing, the body and the floor; 0.49 m to each side, 0.79 m back), an estimate of the folded shape.
    Before that, the builder picked the BONE file whose extra
    bones lie along the part's vertices (mean distance of a vertex to its strongest bone's line; a right match
    scores under about 160 mm). The first measure (distance to the bone's joint only) picked a wrong skeleton for
    Miguel's trousers: one trouser leg was bound to the other leg's bones, which only showed once the legs moved.
    Where nothing fits (over 250 mm: Ogre) the extra bones are not trusted and each goes with the nearest main
    bone. Tails, wings and chains over 1.1 m are never treated as hanging cloth.
  - **Motion** (`lounge_anim.h`, 2026-12-15, redone the same day): idle with breathing and head movement, walk,
    run, sit, wave, blended by a small state (speed picks walk or run). **No motion data of the game is used**:
    these are not the fighters' own walks or stances. What is in it:
    - *Feet that do not slide.* The legs are not turned by angles. Each foot has a place: while it carries the body
      it is on the floor and goes back by exactly the ground the body covers (the step cycle advances with the
      distance walked), then it swings forward. The hip and the knee are solved for that place; a foot the leg
      cannot reach comes off the floor instead of sliding. Heel first, off over the toes.
    - *The floor under the feet.* `lounge_native.cpp` samples the level's floor at five places along the avatar's
      facing; a foot stands on the step ahead, never under the floor, and the drawn height follows a step over a
      few frames. Seated, the feet rest on the floor under the seat.
    - *Skirts and coats.* A panel on the hips goes forward with a leg that is ahead and back with one that is
      behind (0.6 and 0.4 of the leg's angle, all of it when seated).
    - *Hands and eyes.* Fingers are a little curled, a fist when running, open in the wave. A blink every 3.7 s.
    - *Hanging chains* point down in every pose, trail when moving, and lie on the floor instead of going through it.
    Skinning on the GPU (`kSkinVs`, joint matrices in constant buffer b3), also in the shadow and the mirror pass.
  - **Nothing through walls** (2026-12-15):
    - The camera keeps a clear line to the avatar: `lounge_assets::SightClear` casts it against the triangles the
      level draws (a lantern, a banner, a tree; see-through materials do not count), as well as the blockers. It
      comes in at once and goes back out slowly.
    - The avatar faces the way it really went, so along a wall it walks along the wall and its stride does not go
      through it (`lounge_view::Move`).
    - The player's radius is 0.42 m (was 0.35): measured over the 55 models, the widest bodies (Bob, Ganryu, Kuma,
      Panda, Roger) reach 0.40 to 0.44 m from the middle. All seats and walk surfaces stay reachable (asset test).
  - Seen (2026-12-15). Off-screen renderer, `TTT2_LOUNGE_SHOT_FIGHTERS=aaa,bbb,ccc` with `render_lounge_views.py`,
    20 views: rows of eight moments of walk, run, idle, sit and wave for 20 fighters, close views of hands and of a
    blink, a seated fighter at a real cabinet from two sides, a walking fighter with a foot on the terrace steps.
    In the game (one loopback instance): idle, walking, running, the wave, and the camera coming in when a lantern
    and a banner were in the way (the same key presses that hid the avatar behind them before).
  - **Limits, stated plainly**: the motions are generic, the same for every fighter. The face only blinks. Cloth
    is not simulated: a long dress opens with the stride and a leg still shows through it at the widest moment of
    a run (Anna); hair is stiff. A foot is planted in the avatar's own space, so it turns with the avatar in a
    sharp turn. Parts that stick out far behind or beside the body are not part of the collision and can go into
    a wall the fighter stands against: Ogre's wings (1.9 m), tails (Alex, Roger), capes and long hair (Armor
    King, Feng, Michelle, Kunimitsu, Jinpachi). Leo's and Devil Jin's fingers are bound to the hand in the game's
    data and do not curl; Combot, Kunimitsu, Mokujin, Ogre and Yoshimitsu have no eyelids to blink. The builder
    is a Python tool: a player without Python and the repository has no models and sees every fighter greyed out,
    with the box figure as avatar. Other players' avatars are still not drawn (phase 7), so nobody else sees the
    choice. A fighter whose two candidate faces share one body (Xiaoyu, Law, Jun, Lee / Violet) takes the first;
    that looked right for the ones checked. Not in the list (no costume parts found under the names searched):
    Jack-6, Miharu, Tiger, Unknown.
- First milestone status: **the native courtyard runs in the game** (checked 2026-12-15, one loopback instance,
  1280x720 window): level loads on entering the lounge, cabinet grid over the turning courtyard, Tab / Y to the
  third-person view, walking, the curved steps up to the terrace, the cabinet prompt, sit (cabinet 03 turned amber,
  WAITING), Ready, leave (stands in front of the seat), back to ONLINE MODE, entering again, F3 metrics
  (60 FPS, GPU 0.2 to 0.8 ms). `TTT2_LOUNGE_RENDERER=legacy` gave the lounge without loading the level.
  Frames: `lounge/environments/temple_courtyard/ingame/`.
- Found in the game and fixed: a player walking slowly fell through the terrace at the top of the curved steps (a
  3 cm sliver between the step ramps and the terrace where only the courtyard floor was found), and the stage had no
  solid body, so its underside could be walked. The step ramps now run under the terrace and the stage and terrace
  are blockers below their surface. `test_lounge_assets.py` walks the steps at five frame times and nine positions.
- **Textured world** (2026-12-15, asked by the user: "can we build the world with shaders/textures"): seven
  procedural texture sets, world-space projection, normal mapping, GGX, sun shadows. Seen in the game (one run:
  `ingame/08_textured_courtyard.png`, `09_textured_island.png`) and in `engine_views/`. 0.46 ms GPU per frame at
  1600x900 off-screen; 137 MB of textures and targets, 32 MB of it the shadow map. No quality switch yet.
  Known: a bright highlight of the roof lamps on the lacquer back walls; wood grain and roof tiles are not aligned
  to each object (world-space projection); Blender previews stay flat-coloured.
- **Dusk look** (2026-12-15, after the user sent a concept picture: "these are the textures and look im going
  for"). Target: sunset sky, wet dark flagstones that mirror the lights, red temple with many paper lanterns, dark
  cabinet banks with red and cyan neon, glow around lights. Built so far, **seen only in the off-screen renderer
  (`engine_views/`), not yet in the game**:
  - sky: warm band towards the sun, violet overhead, drifting procedural clouds, sun disc; low orange sun from
    behind the temple's east end; dusk ambient and fog;
  - floor: new `flagstone` set (irregular slabs, wetness in the blue channel of `_orm.png`); material extra
    `reflect` makes the floor mirror the scene (second scene pass at half size with the camera reflected in y = 0,
    mips for rough stone, pushed by the normal map);
  - bloom (bright pass at a quarter size, two blur rounds), slight saturation and vignette in the tone map;
  - neon strips on each bank (red and cyan eaves, red floor line), on every cabinet (red sides and deck, cyan top)
    and on the terrace edge; 5 paper lanterns per bank, 9 on the temple; bank back walls are dark metal panels;
    bank signs read `A BANK  01-05` to `D BANK  16-20`; blossom glows faintly.
  - second pass (same night, the user asleep, "keep on creating the world"): roofs are curved meshes (concave
    slope, lifted corners) and the temple has a third tier; a snow peak and far hills in the sky shader; pines in
    the garden beds; four more blossom trees in stone rings against the side walls (`COL_ring_n` blockers), fuller
    two-tone crowns with boughs; petals lying on the floor (two scatter meshes) and falling from every tree, embers
    rising from the braziers (the level's `FX_` markers are drawn now: up to 640 small boxes, positions a function
    of time only); banners carry an own gold crest (diamond and bars); the guardian figures have a mane, chest,
    legs, paws and ears; cabinets have side cheeks, a bezel, a grille, and two sticks with three buttons each; the
    avatar is a figure of 14 boxes (shoes, legs, hips, torso in the player's colour, arms, hands, neck, head,
    hair) with a seated pose, hands on the controls. Still no walk animation.
  - `Frame::reflections` and `Frame::bloom` switch the two passes off; nothing sets them yet (no quality menu).
  - Cost: 0.86 ms GPU per frame at 1600x900 off-screen (was 0.46 before the dusk look); 143 MB textures and
    targets. Level: 111 meshes, 962 instances, 59,528 triangles (was 79 / 303 / 11,220).
  - **Trees that look like trees** (2026-12-15, `tools/lounge_blender/generate_trees.py`): the blossom trees were
    a cylinder with spheres and the pines a stack of cones. Now a blossom tree is a leaning trunk that forks into
    four limbs, each into branches and twigs (bent, tapering tubes), with a crown of about 300 small cut-out cards
    of flower sprays in two tones; a pine is a tapering trunk with whorls of sagging branches that shorten to the
    top, each carrying flat boughs of needles. The three card pictures (256 x 256, with alpha) are drawn by the
    same script and packed into the level file: nothing is loaded from outside. One mesh set per tree size (six
    blossom sizes, five pine heights), each tree turned by its name. Cut-outs are glTF masks seen from both sides.
    Level now: 129 meshes, 782 instances, 106,984 triangles, 3 pictures in the file.
    Not done: the cards do not sway, and a card casts its whole square as shadow (the shadow pass has no cut-out).
  - **Cabinets with detail** (2026-12-15, `generate_cabinets.py`): a cabinet was a box with 22 plain parts. The
    box stays (1.2 x 1.9 x 0.9 m: collision and seats are laid out for it) and is dressed with shaped side panels
    (deck nose, screen recess, hood, sloped back) carrying a lacquer inlay and the gold crest, a framed and
    recessed screen, a hood with rails and lamps over the marquee, a control deck with a dark plate and gold nose
    rail, per player a stick on a washer, six buttons in two rows on rims and a start button, speakers, vent
    slats, a coin door with two lit slots, a kick plate, feet and back slats. Stools are a padded seat on a
    column with a foot ring and a base (were plain cylinders). 66 parts a cabinet on 35 shared meshes; the screen
    and marquee parts keep their names, so the status colours and numbers work as before.
    Level now: 155 meshes, 1,822 instances, 151,624 triangles.
  - **Game logo on cabinets and banners** (2026-12-15): the sides of the cabinets and both faces of the four
    banners carry a picture, material `M_game_art`. In the level file that picture is empty (4 x 4 clear pixels),
    so the level holds no game art and shows its own gold crest (`M_crest`) as before. `avatars.py --art` (also
    run by `--all`) cuts the title logo out of the player's own install (first full-screen picture of archive 7,
    black screen removed, dark rim kept) and writes `game_art.png` next to the avatars. On load,
    `lounge_assets::UseGameArt` puts that file in the picture's place and takes the crests out. Banner logos run
    down the cloth; cabinet logos are 1.04 m wide over the inlay. New material extra `glow` (a picture that gives
    off part of its own colour) keeps the logo readable in the shade. Checked in the engine renderer with and
    without the file. Level now: 158 meshes, 1,870 instances, 151,720 triangles. Frames that show the logo hold
    game art: never commit them.
  - **Banners and benches** (2026-12-15): the logo is off the banners (it stays on the cabinets). Each banner face
    now has its own picture, materials `M_game_art_banner0` .. `7`, empty in the level file like the logo's:
    `avatars.py --art` cuts eight tall fighter portraits from the player's install (textures 0x100218A4,
    0x100218A5, 0x10021905, a quarter of the width each) into `game_art_banner<n>.png`, and
    `UseGameArt(scene, folder)` now fills every `M_game_art*` material that has a file. Without files the banners
    show the gold crest. The stage banners moved out to x = 13.7: they stood inside the temple's corner.
    Eight garden benches (`L.GARDEN_BENCHES`: two by each island, two before the south beds, two under the stage),
    slats on iron ends, each with a blocker. They are to look at: sitting is still only on the two long benches
    (the six BENCH_ markers). Level now: 166 meshes, 1,886 instances, 153,640 triangles, 105 blockers.
  - **Banners that switch** (2026-12-15), replacing the per-face pictures above: `avatars.py --art` now cuts 16
    portraits (`game_art_banner0.png` .. `15`; 0x100218A6 added). `UseGameArt` adds them to the scene's images
    and lists them in `Scene::bannerArt`. A banner's cloth (`M_banner_cloth0` .. `3`) and picture
    (`M_game_art_banner0` .. `3`, both faces the same) carry the material extra `banner`; the renderer shows the
    next picture every 14 s, each banner a quarter of the list on from the last, and gives the cloth the colour
    of the picture's frame (its edge's strongly coloured pixels: red or blue). It reads only the frame's time:
    no game state. The cloths are as long as the picture plus a margin (3.38 m and 3.02 m, were 5.4 m and
    3.8 m); posts 6.2 m and 5.2 m. `TTT2_LOUNGE_SHOT_TIME=<seconds>` takes the off-screen views at a later
    time, to see the switch. Level now: 164 meshes, 1,886 instances.
  - **Fire in the braziers** (2026-12-15): the glowing ball is now a flat bed of coals with a flame over it:
    three crossed cards with material `M_flame` (extra `flame`), on which the scene shader draws tongues that
    taper, sway and rise with the frame's time (noise in the shader, no texture; `surf.w` = 2). Two-sided, cut
    out, no shadow. The brazier lights and embers were there already. Level now: 165 meshes, 1,892 instances.
  - **Floor medallion** (2026-12-15, `generate_floor_art.py`): the plain stone disc in the middle of the courtyard
    carries a picture 8 m across, drawn with numpy (1024 x 1024, in the level file): a sixteen-ray red burst with
    gold edges inside a toothed ring, a ring of knots and an eight-pointed star. The lounge's crest lies on its
    middle; with the player's logo (`game_art.png`) the logo lies there instead, 3.2 m wide, top to the north.
    Level now: 168 meshes, 1,895 instances, 153,740 triangles.
  - **Garden benches are the seats, the pool moved** (2026-12-19): the two long benches by the side walls are gone.
    Sitting is on the eight garden benches, two seats each: `BENCH_1` .. `BENCH_16` (`layout.bench`,
    `lounge_level::Benches` = 16; the loader reads two-digit numbers). The hot pool moved from (26.6, 4.0), where it
    stood 0.7 m from a tree ring and 1.2 m from the cabinets' posts and players got stuck, to the open middle of
    the east side at (24.5, -1.5). Level now: 197 meshes, 2,038 instances, 218,024 triangles, 105 blockers.
  - **Hot pool with mobs** (2026-12-15, `generate_jacuzzi.py`, `lounge_mobs.h`): a round stone tub (inner radius
    1.75 m) with a wooden rim, a step, lamps under the water, a towel rack and a teal light, on the east side
    at (26.6, 4.0) between the long bench and cabinets 11-15; two blockers. The water is a disc and the steam
    three crossed cards the scene shader draws moving (material extras `water`, `steam`; `surf.w` 3 and 4:
    ripples that tilt the surface, sky at a low angle, bubbles in patches; drifting wisps). Four `MOB_` markers
    (`LevelData::mobs`) are where mobs sit: `lounge_mobs::Add` puts a seated fighter at each into the frame's
    avatars (Kuma, Panda, Heihachi, Lili, from the player's install like every fighter), with the new pose
    `lounge_anim::Soak` (on the pool's floor, legs out, arms along the rim; `State::soak`), a wave in turn every
    44 s. Picture only: built per frame on the render thread from the level and the clock, not sent, no game
    state. `lounge_native.cpp` now loads the player's fighter and then the mobs' one at a time; a file that fails
    is not tried again. Off-screen tool: mobs are shown with `TTT2_LOUNGE_SHOT_FIGHTERS`;
    `TTT2_LOUNGE_SHOT_EYE="x,y,z,tx,ty,tz"` adds a view `21_free_view`.
    Level now: 179 meshes, 1,915 instances, 156,390 triangles, 107 blockers, 15 lights (the shader takes 16).
    Not done: mobs do not react to players. Players can get in since 2026-12-19 (four spots between the mobs,
    `lounge_view.h` Pool; E / A beside it, moving gets out; in their own costume).
  - **Pool mobs in swimsuits** (2026-12-15), replacing Kuma, Panda, Heihachi and Lili: Nina, Anna, Christie and
    Kunimitsu, each in the swimsuit of her own item table (item `<code>_opi_dlc_mizugi`, one piece for the whole
    body; MEASURED: 24 fighters' tables have one and the models are on the disc). `Game.costume(code, swim=True)`
    wears it in place of the first costume's upper and lower body and leaves weapons out; the bare skin comes
    from the base body as for any costume that shows skin. `avatars.py --swim` (also run by `--all`) writes
    `<code>_swim.glb` next to the avatars; the lounge keeps each under `<code>_s`, apart from the same fighter as
    a player's avatar. Without the files the pool is empty.
  - Not from the concept yet: portrait cards and status plates per cabinet, the floating cabinet card, the
    title and player counter in the concept's style, real character models (the avatar is a box figure). The concept picture shows game
    characters and logo-style art: none of it is copied, and the picture is not in the repository.
- The user answered "yes" (2026-12-15) to: run the game for the check, the blueprint candidate is the approved
  blueprint, and the south banks' seats stay on the courtyard side.
- Build (exit 0, no warnings): `cmd //c "tools\build_port.cmd build-o1 1 16"` from `C:\ttt2` in Git Bash, giving
  `port/build-o1/tekken_recomp.exe`. The level file is found from the executable's folder or up to three folders
  above it, so the build tree runs as it is. **Packaging is open**: a release must ship
  `lounge/environments/temple_courtyard/temple_courtyard.glb` next to the executable (installer and `tools/publish.sh`
  not touched yet).

### Tested (all pass, 2026-12-15)

`W` is any existing work folder.

| Command | Result |
|---|---|
| `python port/tools/test_lounge_view.py --work-dir W` | 3,349 layout, status, movement, native-level, fighter-table and fighter-motion checks (foot placement, floor, skirts, fingers, blink) |
| `... --paint` | 32 painter, cache, overlay-alpha, cabinet-colour, screen-text and fighter-menu checks |
| `... --host` | 28 readiness, queue and rotation checks (unchanged code) |
| `... --input` | 44 input checks (F3, level respawn, the fighter menu: open, preview, cancel, choose, no walking or chat under it). `--input --negative-control` still fails as it must |
| `python port/tools/test_menu_input.py --work-dir W` | 36 checks |
| `python tools/lounge_blender/run_pipeline.py` | syntax check of the stage scripts, 8 texture sets, generate + export, 9,944 level checks, six previews |
| `python port/tools/test_lounge_assets.py --work-dir W` | 158,472 loader checks (texture sets included) on the real GLB, including walks through `lounge_view::Move` |
| `python port/tools/render_lounge_views.py --work-dir W` | 8 in-engine views; state restore, resize, re-initialise; 0.78 ms GPU and 0.08 ms CPU per frame at 1600x900 with 4x MSAA on this PC's GPU |

Evidence: `lounge/environments/temple_courtyard/previews/` (Blender) and `engine_views/` (the game's renderer,
off-screen; cabinet colours and avatars there are a test pattern of the tool).

### Not done in this milestone

- Not checked in the game: the dusk look (sky, mirror floor, bloom, neon), a second player (colours blue / red / purple, the featured screen's match text), a full
  cabinet match and the walk back, benches, the south stairs, the toast and voice icons after the lounge, fullscreen
  and 4K, a level file that fails to load.
- The avatar is the local player only: a fighter model where one was built (see above), else a box figure. No other
  players are drawn (phase 7). The fighter builder is not part of the game yet (Python tool).
- Fighter avatars not checked in the game: sitting at a cabinet and walking up the steps (both seen in the
  off-screen renderer only, with the floor sampled the same way), a device loss while a fighter is loaded, the
  legacy renderer with the menu open. The game frames were taken from behind at the game's camera distance: the
  feet, the hands and the blink are confirmed in the off-screen renderer's close views, not in the game.
- Movement is still digital (keys / D-pad), camera on Left / Right (phase 6).
- No DDS, texconv, gltfpack or KTX yet: the blockout has one small PNG texture, decoded with WIC.
- Linux and Android branches not rebuilt. The new renderer files are inside `#ifdef _WIN32`; `lounge_level.h`,
  `lounge_assets.*` and the `lounge_view.h` changes are portable but unbuilt there.

## What the user asked for (the brief, condensed)

First milestone, before advanced effects or avatar networking: a native D3D11 renderer showing a fully walkable 3D
blockout that matches the blueprint, with all 20 existing cabinets functional. Deliver a compiled test build and
screenshots. Do not stop at a plan. After each phase: compile, test, fix regressions, capture evidence, update this
file, continue. Never report untested work as working.

Approved:
- Vendor cgltf, support DDS, install texconv / gltfpack / KTX tools as needed (trusted sources, check licences). No
  unnecessary runtime dependencies.
- The original temple courtyard replaces the "extracted TTT2 stage first" plan.
- Avatars: original rigged Blender characters, in a modular system that can take other formats later.
- Design for 64 players; keep the live cap at 32 until compatibility and bandwidth tests pass.
- One versioned `AvatarState` lounge message. Verify old clients ignore it before sending it to mixed versions. The
  match protocol stays unchanged.

Must be preserved: host-authoritative cabinets, numbering 01-20, both press Ready, winner stays, loser requeues, pinned
matchmaking, match timeouts, host migration, chat limits, input safety, native menu fallback, existing tests, Linux and
Android build compatibility, no game-state mutation from the render thread. Keep a selectable legacy lounge renderer.

Phases:
0. Foundation: metrics (CPU and GPU frame time with async timestamp queries, draws, triangles, texture memory, update
   time, bandwidth, pacing), developer overlay toggle, `LoungeLevelData`.
1. D3D11 renderer: native resolution, own colour and depth targets, indexed buffers, opaque and transparent passes,
   texture sampling, directional and ambient light, face and frustum culling, instancing, resize and device
   recreation, full state save/restore, no readbacks or per-frame allocations, grid and UI as a separate overlay.
2. Blender pipeline: generate, export, validate, previews. Completion files, error logs and timeouts. Automated tests
   for scale, winding, normals, tangents and marker orientation.
3. Blueprint blockout. Exactly 20 cabinet, 40 seat, 6 bench, 1 spawn and 1 featured-screen markers. Walkable elevation
   and camera collision. Previews `01_top_down`, `02_spawn_view`, `03_center_courtyard`, `04_cabinet_view`,
   `05_featured_screen`, `06_aerial_overview` (.png), plus equivalent in-engine views.
4. Production art: blue hour, warm lanterns, dark red lacquer, curved tiled roofs, gold accents, pink blossom. CC0
   preferred. Credits file with URL, author, licence and modifications.
5. PBR, shadows, HDR, tone mapping, bloom, AO, FXAA, fog, petals, embers, wind. Low / Medium / High / Ultra.
6. Analog movement, mouse and right-stick camera with sensitivity, camera obstruction, idle/walk/run/sit animation,
   prompts, nameplates, GPU skinning.
7. Avatar sync: unreliable channel, sequence numbers, interpolation, bounded extrapolation, teleports, interest
   filtering, size and host validation. Simulate 32 / 40 / 64 players. Stalled-host split and discovery cap: separate
   fixes with regression tests.
8. Cabinet state colours and the featured information screen. Show only real runtime data, no fake gameplay. Leave an
   interface for a future video texture.

Targets to profile against: 60 FPS at 1080p on a mid-range GPU, about 300 draws, 1.5 M triangles, 512 MB, 40+ avatars.
Suspend lounge rendering during matches.

Files to maintain: `FIGHTING_LOUNGE_ROADMAP.md`, `FIGHTING_LOUNGE_PROGRESS.md`, `FIGHTING_LOUNGE_CHANGELOG.md`,
`FIGHTING_LOUNGE_ASSET_CREDITS.md`. All four exist.

## Blueprint

`C:\ttt2\references\lounge_blueprint.webp` does not exist. A layout image in Downloads (ChatGPT Image, Oct 24) matches
the brief's quadrant description and was copied to `references/lounge_blueprint_candidate.png`. **The user has not
confirmed that it is the approved blueprint**, so dimensions are provisional until they do. The image carries a TEKKEN
logo and banner text: do not put those in the world, and do not commit the image.

Provisional mapping: 19 px = 1 m (this keeps the existing 3 m cabinet pitch); world x = (px - 668) / 19,
z = (520 - py) / 19. North (the screen) is +Z.

| Element | Position (m) |
|---|---|
| Medallion | centre (0, 0), radius 6.8 |
| Spawn / return | (0, -15), facing +Z; gate and descending stone stairs to the south, z -17 to -21 |
| Cabinets 01-05 / 11-15 | z 10.4; x -29 to -17 / 17 to 29; face south |
| Cabinets 06-10 / 16-20 | z -11.5; same x ranges; face north |
| Seats | 2 per cabinet, x ±0.45, 1.1 m in front, on the courtyard side |
| Curved watch-zone steps | z 6.5 to 10.5, |x| up to 9.4; 6 steps of 0.2 m up to a 1.2 m terrace |
| Featured screen | z about 16.6, with the temple behind it up to z 24 |
| Braziers / lions / north banners | (±9.2, 15.3) / (±14.9, 14.7) / (±11.8, 16.8) |
| Garden islands | (±13.2, -2.1), radius 2.9 |
| Benches | x ±25, seats at z -0.6, -2.0, -3.5, facing inward |
| South banners | (±7.3, -10.5) |
| South lanterns | (±10.4, -10.5) and (±5.2, -13.8) |
| Outer walls | x ±32, z -20 to 24 |

Seat side for the south banks: the image draws the seat circles below (south of) those cabinets, but its walking arrows
end on the courtyard side, and the current code seats players on the courtyard side. Chosen: courtyard side. Mention
this to the user.

## Design (as built)

Layout numbers live in one place, `tools/lounge_blender/layout.py`; the generator and the validator both read it.

Runtime files in `port/src/runtime/kernel/`:

1. `lounge_level.h` (header-only, portable): `LevelData`, `Fallback()` (the old layout, asserted by
   `test_lounge_view.py`), `Active()`, `SetActive()`, `UseFallback()`, `GroundHeight`, `Blocked`, `ClipCamera`.
   Header-only because the standalone tests compile `lounge_view.h` alone.
   - Player radius 0.35 m, height 1.7 m, step-up 0.5 m. Ground is the highest walk surface not above feet + step-up.
     Native movement runs in pieces of at most 0.15 m, so a slow frame cannot turn a ramp into a wall.
   - Each loaded level gets a new `serial`. `lounge.cpp` `ViewFrame` respawns the player when it changes.
2. `lounge_view.h`: helpers read `Active()`; `StandUp()`; `View::native`, `nearCabinet`, `nearBench`;
   `CabinetColor`, `Native` (plain data for the renderer), `state::` switches and counters, `PublishAvatar`.
   `lounge_view.cpp`: `PaintOverlay` (panels and prompts as premultiplied BGRA: drawn on black and on white, the
   difference is the transparency), `CurrentNative`.
3. `lounge_assets.{h,cpp}`: GLB to `Scene` (vertices, indices, meshes, materials, encoded images, instances sorted
   by mesh, `LevelData`).
4. `lounge_render_d3d11.{h,cpp}`: `lounge_render::Renderer` (`Init`, `SetScene`, `Render`, `Shutdown`) and
   `DecodeImages` (WIC). Independent of the game's backend.
5. `lounge_native.{h,cpp}`: the presenter's side. Worker thread loads the level when `state::pageUp` first goes true;
   `Draw` builds the frame (camera, colours, screen text, HUD texture) and returns false whenever the painted
   courtyard must be used instead. Called at the top of `DrawLounge` in `gpu_hw_d3d11.h`.
6. `display_settings.cpp`: `[Game] LoungeRenderer`, `GetLoungeNative` / `SetLoungeNative` (no menu row yet).

In the native mode the grid of cabinet cards is the same painter output, drawn over the dimmed, slowly turning
courtyard; Tab / Y shows the courtyard with the third-person camera.

`.gitignore` now lets in the four documents, `lounge/` (without `source/` and `logs/`) and `tools/lounge_blender/`.

### Coordinates

Game: metres, left-handed, X right, Y up, +Z forward, yaw = atan2(fx, fz).
- Blender (x, y, z) = game (x, z, y). glTF (x, y, z) = game (x, y, -z).
- Matrices: game = S * M * S with S = diag(1, 1, -1).
- Reverse triangle winding on load (D3D front = clockwise). Test: cross(b-a, c-a) must agree with the vertex normal.
- A marker's forward is Blender local +Y = game local +Z.

### Marker names

`SPAWN_main`, `CAB_01`..`CAB_20`, `SEAT_nn_A/B`, `BENCH_1`..`BENCH_6`, `SCREEN_featured` (extras `width`, `height`),
`CAM_*` (`fov`), `FX_*` (`rate`, `radius`), `LIGHT_*` (`color`, `intensity`, `radius`), `SUN_main`, `LABEL_<text>`,
`COL_*` (blocker box) and `WALK_*` (walk surface). COL and WALK are cube empties; the node scale is the half extent. Cabinet meshes are linked
duplicates named `cabNN.*`, so glTF shares the mesh and the loader can tint each one by cabinet status.

### Cabinet colours

Red playing, purple queue > 0, blue two seated, amber one seated, green empty; checked in that order.

## Two players in the game (checked 2026-12-15, two loopback instances on one PC)

Passed: A hosted, B found and joined the lounge ("2 PLAYERS" on both); both sat at cabinet 01 and each saw the
other's seat; both pressed Ready; both were walked to PLAYER MATCH, picked fighters, the pinned search paired them
(`found ...'s room after 0 s`), the fight ran on both, both reported `side 0 won`, the host recorded
`cabinet 01: match 1 over, TTT2 WON`, both were walked back and were still seated. B's process stopped: the host
logged `TTT2 timed out`.
Found:
- **A player did not see the other player in the courtyard** (the messages carried no position and no fighter).
  **Fixed the same day** (`lounge_pose.h`): each game sends its avatar's pose to the host (message `PoseMsg` 11:
  13 bytes: position in cm, yaw, seated, waving, fighter; when it changed, at most 10 a second, and once a second
  while it stands); the host sends every fresh pose on to all (`PosesMsg` 12: soon after one changed, all of them
  once a second; a pose older than 3 s is dropped). Picture only: a pose touches no seat, queue or match, and the
  host still decides those. A player seated at a cabinet is drawn on that seat from the snapshot, also during its
  match and for a build that sends no pose. The protocol version is unchanged: an older build ignores both
  messages. The game thread publishes the list (`lounge_view::PublishRemotes`); the presenter moves each figure
  smoothly after its pose (`lounge_pose::Step`), with the walk, run, sit and wave of `lounge_anim`, the player's
  name over it, its fighter when this PC has the model (at most 12 different fighters of other players are
  loaded; the amber box figure otherwise). Checked with two loopback instances: A saw B's fighter walk across the
  courtyard, B saw A's box figure walk in, names over both.
  Not checked: more than two players, Steam, a player with a fighter this PC has no model of, host migration.
- **Two players alone at a cabinet keep playing** (2026-12-15, `lounge.cpp` `AgainLocked`): when a match ends
  with nobody queued, the host plans the next one for the same two. It starts by itself once both are back in
  the lounge (each one's pose has come since the match ended) and 12 s have passed; it ends when one of them leaves
  the cabinet (X), or does not come back within 2 minutes. A pressed Ready by both starts it sooner. With a queue
  the cabinet rotates as before (winner stays, loser to the back). The plan shows as " / NEXT MATCH SOON" in the
  cabinet's `last` text (no new snapshot field); the panel and the prompt then say how to stop. A game does not
  begin its walk to a match while it still walks back from the last one. A build that sends no pose gets no next
  match and presses Ready as before. Checked with two loopback instances: match 1, both walked back, match 2
  started by itself and was played, B pressed X after it, the host logged "no next match" and no third match came.
- **The same fighters again** (2026-12-15, `lounge.cpp` `PicksFrame`): in a cabinet match's character select the
  cells the player picked are remembered (the cursor object of `online_2v2_pick.cpp`: +0x38 cell, +0x154 picks,
  +312 state; MEASURED here: state 2 is the TAG / SOLO window, 19 picking, 39 after the picks). In the next
  cabinet match the port's presses answer the TAG / SOLO window with A, walk the cursor to each remembered cell
  by the grid's own neighbours (`online2v2::SelectStep`) and confirm it. `R` / `BACK` in the lounge switches
  between "same fighters" and "pick fighters" (then the player picks and those are remembered). Session only.
  Checked with two loopback instances: matches 2 and 3 picked cells 10 and 11 again on both games, the fight
  showed the same fighters. NOT measured: whether the TAG / SOLO window starts on the last choice (a SOLO player
  may get TAG); costumes are not remembered.
- **Lounge UI and controller prompts** (2026-12-15, `lounge_view.cpp`): rounded panels, a status strip and a
  queue count on each cabinet card, a mark on the player's own cabinet, status pills, a chat bar, and every
  hint as a button glyph with its label. The glyphs follow `button_prompts::Current()` (the controller player 1
  last used, or `[Input] ButtonPrompts`): Xbox letters, PlayStation shapes with L1 / R1 and SHARE (PS4) or
  CREATE (PS5), keyboard key caps (`View::prompts`). The right stick turns the courtyard camera
  (`HostControllerRightStickX`). No pad button yet for Queue only (Q). (Run and the emotes got pad buttons in
  the next entry.)
  Checked: painter test (styles differ only in the hints), and in the game with a DualSense connected (PS5
  glyphs) and `ButtonPrompts=PlayStation` (PS4 glyphs). The right stick was not checked in the game.
- **Courtyard feel, emote wheel, motions, level art** (2026-12-15, after the first play test: "it feels like
  I'm still in the menus", no run on a controller, the wave and the gaits looked stiff, flat grass, shiny floor,
  plain lanterns).
  - *Controller* (`kernel_xam.cpp` `HostControllerAnalog`, `lounge.cpp` `ViewFrame`): the left stick walks as far
    as it is pushed (the physical pads only, radial dead zone 0.24); run is the right trigger held, or a click of
    the left stick (until the stick is let go), or Shift. The voice panel stays on the right stick's click.
  - *Movement*: walk 2.1 m/s, run 5.6 m/s (`lounge_anim::kWalkSpeed` / `kRunSpeed`; they were 3 and 6, a jog
    and a sprint). The pace is reached over a moment and runs out over a shorter one; the avatar turns over a
    moment (`lounge_native.cpp` `g_drawnYaw`) in place of snapping to its heading.
  - *Emote wheel*: sixteen emotes on two pages of eight (`lounge_anim::kEmotes`: Wave, Bow, Cheer, Clap, Laugh,
    Dance, Thumbs up, Point, Shrug, Come on, Salute, Flex, Facepalm, Cry, Yes, No). Pad: hold the left trigger,
    point the left stick, let the trigger go; LB / RB turn the page. Keyboard: G opens it, 1 - 8 play, Left /
    Right choose, Enter (or G again) plays, Up / Down turn the page, Esc closes. Walking ends an emote. The
    emote's number rides in bits 2..6 of the pose's flags byte (`lounge_pose.h`): `kVersion` unchanged, a build
    without the wheel shows every emote as the wave and its own wave is read as the wave. Emotes are for a
    standing avatar; a seated one has none (as before).
  - *Motions* (`lounge_anim.h`): an emote gives each arm as the directions of its two bones in the avatar's own
    space and is laid over the pose below (`EmoteOf`, `Lay`); the hips can shift over planted feet
    (`Angles::hipX / hipZ`); the fingers curl per hand, the thumb and the first finger on their own. Idle shifts
    its weight; the walk sways over the standing foot, drops the hip of the swinging leg and bends the arm
    that comes forward; a slow walk takes shorter steps (`State::stride`); the run leans, drives the arms and
    kicks the heel up; sitting has the hands on the thighs, slack in the back, and leans over the knees while
    going down and getting up. Still formulas of time, no motion data of the game.
  - *Courtyard HUD* (`lounge_view.cpp` `Courtyard`, `Wheel`): entering the lounge opens the courtyard at once
    (once per stay; Y / Tab still opens the cabinet list). There the title, the two dark bands (`Frame::hudBars`)
    and the long hint line are gone: the player count, the cabinet prompt when near one, the chat's last line
    and one row of outlined key hints remain.
  - *Level art* (`tools/lounge_blender`): the garden beds, islands and tree rings carry grass
    (`generate_grass.py`: about 3,700 tufts of cut-out cards whose pictures are drawn by the script, taller
    seeding grass and small flowers among them, a "grass" texture set on the soil). The stone lanterns are
    six-sided with a stepped foot, collars, a paper fire box in a wooden frame, a roof with a turned-up edge and
    a jewel; the hanging paper lanterns are ribbed barrels with caps, gilt rims, a cord and a tassel. The floor
    is drier: a few shallow puddles and damp joints in place of a wet yard (`generate_textures.py`), roughness
    0.8. The level is 197 meshes, 2,038 instances, 203,688 triangles (was 179 / 1,915 / 156,390).
  - Checked: level pipeline PASS 11,405; asset test PASS 163,558; view test PASS 4,041 (emote poses finite with
    whole legs, emote start / change / seat, stride, wire); painter PASS 48 (courtyard HUD, wheel); host 54,
    input 44, menu input 36, input polling 566. Engine renders of the level, of all sixteen emotes and of the
    gaits were looked at. In the game (one instance, keyboard): the courtyard opened by itself, the wheel
    opened, turned and played Bow and Facepalm, W walked, Shift + D ran.
  - NOT checked in the game: everything on a pad (analog walk, right trigger, stick click, left-trigger wheel):
    the test scripts press buttons only. Emotes between two games (the wire form is tested, the picture is not).
    No frame-rate measurement with the grass on the real game (the offscreen tool: 1.35 ms GPU a frame at
    1600x900).
- **Second play test: limp, chat, grass platforms** (2026-12-15).
  - *The walk looked like a limp.* Cause: a slow walk (a stick pushed part of the way) keeps part of the idle
    pose, and the idle leans the hips over one foot for seconds at a time, so the body hung over one leg while
    the legs stepped. `lounge_anim::Idle(t, weight)` now drops that lean as soon as the avatar moves. The walk's
    own sway was halved too and the chest no longer leans over the standing foot. New test: at four paces and
    several moments, the pose half a cycle on is the mirror image (head, hips, chest, knees, ankles within
    4 mm). The old code fails it.
  - *Chat opened another window.* Chat is now typed in the courtyard (`lounge.cpp` `ViewFrame`, `ui.chatting`):
    C opens a line over the chat log, every key goes to the line (the player's keyboard layout, Shift, Caps,
    AltGr; Backspace repeats), Enter sends, Esc drops it. The last three lines stay on screen above the key
    hints. On a pad, RB opens a wheel of eight quick lines (`lounge_view::kPhrases`: left stick, A sends); Y in
    that wheel still opens the old keyboard panel for a line of the player's own. The host's chat limits are
    unchanged (same `Chat` request).
  - *Green platforms under the grass.* The earth of the two islands and the four tree rings stood 6 - 8 cm above
    its stone rim as a green step; it now lies flush in the rim. The two long beds behind the arcades are a
    stone kerb with a coping, filled with earth. The earth is darker (0.055, 0.12, 0.06) and the grass about
    twice as thick (15 tufts a square metre), so no flat green shows through. Level: 199 meshes, 2,042
    instances, 218,072 triangles.
  - Checked: level PASS 11,425; assets PASS 163,568; view PASS 4,149; painter PASS 52 (quick-chat wheel, chat
    log, typed line); input PASS 52 (typing takes every key, held key types once, Backspace, Esc drops, Enter
    sends and does not ready up); host 54, menu input 36, input polling 566. In the game (one instance,
    keyboard): C opened the line, "gg w!" was typed (the W did not walk), Enter sent it and the line showed in
    the log. Renders of the islands and rings looked at.
  - NOT checked in the game: the pad's quick-chat wheel; the walk on an analog stick (the cause was found in the
    code and by the mirror test, not seen on a pad).
- After the match the host got the game's box "Failed to connect to the WORLD TEKKEN FEDERATION website"; the lounge
  takes no input until it is closed (`window 1`). B did not get it.
- Character select refuses the same fighter twice; a scripted test must move the cursor before the second pick.
Not checked: Steam (two accounts on two PCs needed), chat, the queue with a third player, host migration with the
new renderer, the fighter menu with two players.

## Tools

- Blender 5.3.1 through `%LOCALAPPDATA%\Microsoft\WindowsApps\blender-launcher.exe` (or set `BLENDER`). It returns
  early; `run_pipeline.py` waits for a completion file. Logs: `lounge/environments/temple_courtyard/logs/`.
- Tests compile with clang-cl through `port/tools/test_vcmpgtuh.py` `compile_one`.
- texconv, gltfpack and KTX tools are still not installed (not needed before phase 4).

## Watching a match on the big screen (2026-12-17, branch `lounge-spectate`)

- A fighter's game sends 640x360 H.264 video (Media Foundation, 30 fps, at most about 1 Mbps) to each lounge player who
  asks, four at most; `lounge_spectate.h` (rules), `lounge_spectate.cpp` (threads), `lounge_video.cpp` (codec),
  `CaptureForViewers` in `gpu_hw_d3d11.h`, messages 13-16 over `Op::Lounge`. No sound. `[Game] LoungeSpectate=0` stops sending.
- At the screen: A / E the list, then full screen; X changes the match. Between matches it waits for the cabinet's next.
- Passed without the game: `test_lounge_spectate.py` (rules, codec, both ends with threads and 5% loss),
  `test_lounge_view.py` (all modes; `--input` was broken before this, repaired), `lounge_shot` views 22 and 23.
- Seen in the game (three loopback instances on one PC): the prompt, the list, "about to start", the live match on the
  screen and in full screen, leaving and joining again mid-match, "waiting for the next match" after it.
- Cost on the fighter's game (dev PC, 1280x720): presenter 0.10 ms a frame (most 0.35), encoder 1.5 ms on its own thread,
  about 0.9 Mbps. Over 251 s the sending game had 2 slow frames, its opponent (same match, not sending) 3.
- `TTT2_LOUNGE_PAD_ONLY=1`: the lounge takes injected pad presses without the focus, and no keyboard (for such tests).
- Not checked: Steam between two PCs, an Intel laptop, several viewers at once, the next match at the same cabinet in the
  game (passed in the test harness). Design and plan: `docs/superpowers/` (local).

## Next steps

1. **How to run it in the game for a check** (one instance; the lounge only takes input while its window has focus,
   and the user's own clicks take focus away, so set focus right before each group of presses):
   - Environment: `TTT2_SETTINGS_INI=<test ini: [Display] Mode=0, [Game] QuickStart=1>`,
     `TTT2_SAVE_ROOT=%LOCALAPPDATA%\TTT2Recomp\test_saves_A`, `TTT2_NET=loopback`, `TTT2_WINDOW_AT=-3300,120`
     (second monitor), `TTT2_FBDUMP=request`, `TTT2_AUDIO_SILENT=1`, `TTT2_AUTO_SIGNIN=1`, `TTT2_GPU_HW=1`,
     `TTT2_VFS_ROOT=<installed game>\game`, `TTT2_LOUNGE_SHOT=<folder>`; argument `<installed game>\game\tekken.img`;
     working folder `port`. (`re/game_files_x` no longer exists, so `tools/run_port.cmd` cannot start the game.)
   - Presses: `python port/tools/nav.py START`, `START`, `A`, `A` (wait 12 s), `DOWN DOWN DOWN A` opens the lounge's arena mode (the WORLD ARENA row since 2026-12-17), `A` picks 8GRAM LABS SERVER (wait 5 s), `A` on LOBBY 1 enters the lounge (`TTT2_LOUNGE_ARENA=0`: the first `A` enters it at once); `Y` courtyard.
   - Frames: create a file named `request` in the `TTT2_LOUNGE_SHOT` folder; the next presented lounge frame is
     written as `lounge_native_NN.bmp`. `fbdump` does not contain the lounge.
   - stderr: `[lounge] native courtyard ready`, `[lounge] input held / free (...)`.
2. Still to check in the game (ask the user before a run): see "Not done" above. Two more loopback instances (`TTT2_INSTANCE=B`, own save root)
   cover the second player and the match.
3. Done 2026-12-16 (released in 0.2.21): the fighter builder is in the game (`lounge_avatar_build.cpp`, worker in
   `lounge_avatar_worker.cpp`). The first time the lounge opens, a low-priority thread builds the missing fighters from
   the installed game (about 12 s to read the archives and 22 s for everything on the dev PC, about 340 MB on disk); it stops
   while the lounge is closed. `port/tools/test_lounge_avatars.py` compares it with `avatars.py`: 59 of 59 the same
   (model version 11: Feng's trousers had a wrong skeleton; an older `fen.glb` is built again by itself)
   (54 fighters, 4 pool mobs, the art).
   Checked without a window: the worker, the models in the off-screen renderer. Seen in the game with an empty
   folder: the menu's progress line, fighters lighting up, picking one, the banners appearing live. The pool mobs and the art (cabinet logo, banners) are built too;
   the open lounge takes the art in by loading its level again.
   Next: the game's own motions: the MOTA decoder
   (`port/tools/lounge_re/mota.py`) is not reliable yet; `lounge_anim.h` only needs joint angles from it.
3. Packaging: ship the GLB and its `textures` folder with the build (installer, `tools/publish.sh`, updater file list).
4. A `LOUNGE RENDERER` row in the settings menu (the getter and setter exist).
5. Commit in slices when the user asks: level + tests; pipeline + level file; loader; renderer + tools; integration.
6. Phase 4 (production art), then 5 to 8 as in `FIGHTING_LOUNGE_ROADMAP.md`.
7. Rebuild the `linux` and `android` branches once this merges there.
