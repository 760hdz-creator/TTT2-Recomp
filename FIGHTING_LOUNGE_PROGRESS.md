# Fighting Lounge 2.0: progress and resume point

Last update: 2026-12-15, 2:40 AM. Read this file first. It replaces re-reading the audit and the lounge source.
Background, only if needed: `FIGHTING_LOUNGE_TECHNICAL_AUDIT.md`.

## Where things stand

- Branch `lounge-2.0`, created from `master` at `b96c234` (0.2.19). **Nothing committed or pushed yet**: everything
  below is in the working tree.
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
| `python port/tools/test_lounge_view.py --work-dir W` | 46 layout, status, movement and native-level checks |
| `... --paint` | 29 painter, cache, overlay-alpha, cabinet-colour and screen-text checks |
| `... --host` | 28 readiness, queue and rotation checks (unchanged code) |
| `... --input` and `--input --negative-control` | 25 input checks (F3, level respawn added); the negative control still fails as it must |
| `python port/tools/test_menu_input.py --work-dir W` | 36 checks |
| `python tools/lounge_blender/run_pipeline.py` | syntax check of the stage scripts, 8 texture sets, generate + export, 5,492 level checks, six previews |
| `python port/tools/test_lounge_assets.py --work-dir W` | 152,504 loader checks (texture sets included) on the real GLB, including walks through `lounge_view::Move` |
| `python port/tools/render_lounge_views.py --work-dir W` | 8 in-engine views; state restore, resize, re-initialise; 0.78 ms GPU and 0.08 ms CPU per frame at 1600x900 with 4x MSAA on this PC's GPU |

Evidence: `lounge/environments/temple_courtyard/previews/` (Blender) and `engine_views/` (the game's renderer,
off-screen; cabinet colours and avatars there are a test pattern of the tool).

### Not done in this milestone

- Not checked in the game: the dusk look (sky, mirror floor, bloom, neon), a second player (colours blue / red / purple, the featured screen's match text), a full
  cabinet match and the walk back, benches, the south stairs, the toast and voice icons after the lounge, fullscreen
  and 4K, a level file that fails to load.
- The avatar is a box figure, the local player only. No other players are drawn (phase 7).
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
2. Still to check in the game (ask the user before a run): the dusk look first, then see "Not done" above. Two more loopback instances (`TTT2_INSTANCE=B`, own save root)
   cover the second player and the match.
3. Packaging: ship the GLB and its `textures` folder with the build (installer, `tools/publish.sh`, updater file list).
4. A `LOUNGE RENDERER` row in the settings menu (the getter and setter exist).
5. Commit in slices when the user asks: level + tests; pipeline + level file; loader; renderer + tools; integration.
6. Phase 4 (production art), then 5 to 8 as in `FIGHTING_LOUNGE_ROADMAP.md`.
7. Rebuild the `linux` and `android` branches once this merges there.
