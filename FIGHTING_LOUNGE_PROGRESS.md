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
| `python tools/lounge_blender/run_pipeline.py` | syntax check of the stage scripts, 8 texture sets, generate + export, 4,744 level checks, six previews |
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

## Tools

- Blender 5.3.1 through `%LOCALAPPDATA%\Microsoft\WindowsApps\blender-launcher.exe` (or set `BLENDER`). It returns
  early; `run_pipeline.py` waits for a completion file. Logs: `lounge/environments/temple_courtyard/logs/`.
- Tests compile with clang-cl through `port/tools/test_vcmpgtuh.py` `compile_one`.
- texconv, gltfpack and KTX tools are still not installed (not needed before phase 4).

## Next steps

1. **How to run it in the game for a check** (one instance; the lounge only takes input while its window has focus,
   and the user's own clicks take focus away, so set focus right before each group of presses):
   - Environment: `TTT2_SETTINGS_INI=<test ini: [Display] Mode=0, [Game] QuickStart=1>`,
     `TTT2_SAVE_ROOT=%LOCALAPPDATA%\TTT2Recomp\test_saves_A`, `TTT2_NET=loopback`, `TTT2_WINDOW_AT=-3300,120`
     (second monitor), `TTT2_FBDUMP=request`, `TTT2_AUDIO_SILENT=1`, `TTT2_AUTO_SIGNIN=1`, `TTT2_GPU_HW=1`,
     `TTT2_VFS_ROOT=<installed game>\game`, `TTT2_LOUNGE_SHOT=<folder>`; argument `<installed game>\game\tekken.img`;
     working folder `port`. (`re/game_files_x` no longer exists, so `tools/run_port.cmd` cannot start the game.)
   - Presses: `python port/tools/nav.py START`, `START`, `A`, `A` (wait 12 s), `UP A` enters the lounge; `Y` courtyard.
   - Frames: create a file named `request` in the `TTT2_LOUNGE_SHOT` folder; the next presented lounge frame is
     written as `lounge_native_NN.bmp`. `fbdump` does not contain the lounge.
   - stderr: `[lounge] native courtyard ready`, `[lounge] input held / free (...)`.
2. Still to check in the game (ask the user before a run): see "Not done" above. Two more loopback instances (`TTT2_INSTANCE=B`, own save root)
   cover the second player and the match.
3. Port the fighter builder (`port/tools/lounge_re/avatars.py`: NDXR, NTXR, BONE, face and bare-skin pairing, tint,
   GLB) to C++ so the game builds the models itself on first use. Then the game's own motions: the MOTA decoder
   (`port/tools/lounge_re/mota.py`) is not reliable yet; `lounge_anim.h` only needs joint angles from it.
3. Packaging: ship the GLB and its `textures` folder with the build (installer, `tools/publish.sh`, updater file list).
4. A `LOUNGE RENDERER` row in the settings menu (the getter and setter exist).
5. Commit in slices when the user asks: level + tests; pipeline + level file; loader; renderer + tools; integration.
6. Phase 4 (production art), then 5 to 8 as in `FIGHTING_LOUNGE_ROADMAP.md`.
7. Rebuild the `linux` and `android` branches once this merges there.
