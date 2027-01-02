# Fighting Lounge 2.0: changelog

## Unreleased (branch `lounge-2.0`)

### Added
- **Nine emotes from real animations**: Wave, Bow, Cheer, Clap, Dance, Salute, Flex, Yes and No play Mesh2Motion's
  CC0 clips (`lounge_clips::EmoteClip`, `lounge_anim::ClipOf`) and last as long as their clips. The legs keep the
  stance. Laugh, Thumbs up, Point, Shrug, Come on, Facepalm and Cry keep their formulas: no fitting clip.
- The women stand with their arms down (`idle-subtle`); the hand on the hip (`idle-listening`) is gone.
- **Walk, run, standing and sitting from real animations** (`lounge_clips.h`, baked by `port/tools/lounge_clips` from
  Mesh2Motion's CC0 clips) in place of formulas. The women walk, run and stand with motions of their own
  (`lounge_fighters::Female`). Nothing to build again and nothing new on the network.
- **Fighter avatars** (`lounge_fighters.h`, `port/tools/lounge_re/avatars.py`): the lounge avatar can be one of 54
  fighters. `F` / `LB` opens the fighter menu; the fighter under the cursor is shown at once from the front, Enter / A
  keeps it, Esc / B cancels. Saved as `[Game] LoungeFighter`. The models are built on the player's PC from the
  installed game and read from `%LOCALAPPDATA%\TTT2Recomp\lounge_avatars\` (or `TTT2_LOUNGE_AVATARS`); none is in
  the repository or the build. Local only: other players do not see it. The parts of the first costume are read
  from the game's item table (`port/tools/lounge_re/bxml.py`), so hair, gloves, inner layers, glasses, masks, capes,
  wings and tails whose meshes are not named after the costume are there too (Miguel's hair, Leo's hands). Each
  part's skeleton comes from the same table instead of a best-fit guess.
- Fighter surface detail: the game's normal and specular maps are built into the model files and used by the fighter
  shader (cloth folds, stitching, muscle, metal and leather shine). Model file version 8; a fighter takes about
  30 MB of video memory, the renderer keeps at most 24 fighters and 512 MB.
- Fine detail on fighters (`lounge_detail.h`): generated skin, cloth and leather patterns over the fighter's own
  maps, visible close up. Model file version 9. Optional texture upscale in the builder (`TTT2_LOUNGE_UPSCALER`).
- Ogre is no longer offered (54 fighters); Angel's wings fold on their own bones.
- Trees: branching trunks with blossom sprays, pines with whorls of needle boughs (`generate_trees.py`), in place of
  spheres and cones. Level: 129 meshes, 782 instances, 106,984 triangles.
- Stage banners moved out to x = 13.7 (were 11.8): post and cloth stood inside the temple's corner and its column.
- Game logo on cabinet sides, fighter portraits on the banners: read at run time from `game_art*.png` that
  `avatars.py --art` cuts from the player's own install; the level file holds empty pictures and its own crest as
  the fallback.
- Banners: 16 portraits shown in turn (every 14 s), cloth takes the colour of the portrait's frame, cloth shortened
  to the portrait.
- Walk no longer limps at slow paces. Chat is typed inside the courtyard (C), with a quick-chat wheel on the pad
  (RB). Garden earth lies flush in its stone rims, with thicker grass.
- Controller: analog walking on the left stick, run on the right trigger or a click of the left stick. Walk and
  run paces lowered to 2.1 and 5.6 m/s, with a moment to speed up, slow down and turn.
- Emote wheel: sixteen emotes on two pages (left trigger + left stick, or G and 1 - 8). Other players see them
  (builds without the wheel see a wave).
- Motions reworked: idle, walk, run, sit and the wave.
- Entering the lounge opens the courtyard at once, with a light HUD (no title, no dark bands).
- Level art: grass on the garden beds, detailed stone and paper lanterns, a drier, less shiny floor.
- Cabinet matches remember the fighters a player picked and pick them again; `R` / `BACK` in the lounge switches to
  picking anew.
- Lounge UI: rounded panels, status pills, button glyphs that follow the controller in use (Xbox, PlayStation 4 / 5,
  keyboard); the right stick turns the courtyard camera.
- Two players alone at a cabinet keep playing: the next match starts by itself until one of them leaves the
  cabinet. With a queue the winner stays and the loser requeues, as before.
- Players see each other in the courtyard: every avatar's place, facing, seat, wave and fighter is shared through
  the lounge's host (picture only; cabinets stay host-authoritative; older builds ignore the new messages).
- Hot pool on the east side with moving water and steam, and four mobs sitting in it (Nina, Anna, Christie, Kunimitsu in
  their swimsuits, built from the player's install by `avatars.py --swim`; picture only, no game state).
- Courtyard centre: a lacquer and gold medallion picture on the floor (own drawing), crest or the player's logo on it.
- Braziers by the featured screen burn: a moving flame drawn by the shader over a bed of coals.
- Eight garden benches around the courtyard (decoration, with collision).
- Cabinets: shaped side panels with inlay and crest, framed screen, hooded marquee, full control deck, speakers,
  coin door, kick plate; padded stools. Level: 155 meshes, 1,822 instances, 151,624 triangles.
- Fighter textures stop at their edge where the game's material says so (model file version 10): no more lines
  across the forehead from hairline pieces. Shorter hair chains hang too (Nina's ponytail, Xiaoyu's pigtails).
- Long hair hangs (Feng's braid, Kunimitsu's ponytails, Raven's headband ends); tails and other long rigid pieces
  are lifted when they would go under the floor (`lounge_anim::Stiff`); Angel's wings are folded.
- **Fighter motion** (`lounge_anim.h`): idle, walk, run, sit and wave on the fighter's own skeleton, computed, with
  no motion data of the game; skinned on the GPU. Feet are placed on the floor and do not slide (the hip and the
  knee are solved for them), they stand on steps, skirts and coats move with the legs, fingers curl, eyes blink,
  sashes and tassels hang and trail and lie on the floor instead of going through it.
- The camera keeps a clear line to the avatar (`lounge_assets::SightClear`: the level's own triangles, not only the
  blockers), so a lantern, a banner or a tree no longer hides the view.
- Renderer: `SetFighter` / `HasFighter` (own buffers per fighter, least recently drawn of 24 dropped), skinned vertex
  shaders for the scene, mirror and shadow passes, alpha test (glTF `MASK`) and texture alpha in the scene shader,
  `Avatar::fighter` and `Avatar::anim`. The loader reads a glTF skin (`Scene::skin`, `Scene::joints`).
  `lounge_assets::LoadGlb(..., level = false)` loads a model with no level markers.
- **Level data** (`lounge_level.h`): cabinet, seat, bench, spawn and screen poses, cameras, lights, emitters, blocker
  boxes and walk surfaces, with ground height, step limit, blocker test and camera clipping. The layout the lounge had
  before is its fallback, with the same coordinates and the same movement.
- **Blender pipeline** (`tools/lounge_blender/`): generates the temple courtyard blockout, saves the `.blend`, exports
  the runtime GLB, validates it without Blender (markers, scale, winding, normals, tangents, collision, and that every
  cabinet, bench, the terrace and the stair landing can be reached on foot) and renders six previews. Each Blender
  stage is watched through a completion file with a timeout.
- **Level file** `lounge/environments/temple_courtyard/temple_courtyard.glb`: 79 meshes, 303 instances, 11,220
  triangles, one generated floor texture.
- **GLB loader** (`lounge_assets.{h,cpp}`, cgltf 1.15): converts to the game's left-handed space, reverses winding,
  reads markers and collision volumes, refuses a level without exactly 20 cabinets, 40 seats, 6 benches, 1 spawn and
  1 screen.
- **Native renderer** (`lounge_render_d3d11.{h,cpp}`): 4x MSAA RGBA16F colour and D32 depth at the output size,
  instanced indexed meshes, frustum culling, opaque and blended passes, texture sampling with mips, sun, hemisphere
  ambient and up to 16 point lights, sky gradient, distance fog, glyph-atlas text (cabinet numbers, bank labels,
  featured screen, name plates), light glows, tone mapping, HUD composite, GPU timestamp queries. It saves and restores
  the device context's state.
- **In the game** (`lounge_native.{h,cpp}`): loads the level on a worker thread the first time the lounge is opened,
  shows the painted courtyard until it is ready, then draws the 3D courtyard behind the existing panels and prompts.
  Third-person camera that moves in when a wall or roof is in the way.
- **Cabinet lights** from the shared cabinet state: red playing, purple queue, blue two seated, amber one seated,
  green empty. The featured screen shows the busiest running match or the number of players in the lounge.
- **F3** in the lounge: metrics overlay.
- **Setting** `[Game] LoungeRenderer=native|legacy` and `TTT2_LOUNGE_RENDERER` for one run.
  `TTT2_LOUNGE_LEVEL=<file.glb>` loads another level; `TTT2_LOUNGE_SHOT=<folder>` writes a presented lounge frame
  each time a file named `request` appears there. The log says what holds the lounge's input when it changes.
- **Tools**: `port/tools/render_lounge_views.py` (off-screen in-engine views and renderer checks),
  `port/tools/test_lounge_assets.py`.

- **Surfaces** (`tools/lounge_blender/generate_textures.py`): seven procedural, tileable texture sets (pavers, stone,
  plaster, wood, lacquer, roof tiles, metal), each a detail colour, a normal map and an occlusion + roughness map,
  512x512, written to `lounge/environments/temple_courtyard/textures/`. A glTF material names its set in its extras
  (`surface`, `tile` in metres); the loader reads the three files from the level's `textures` folder.
- **Shading**: the sets are projected in world space along the three axes (no texture coordinates needed), with
  normal mapping, GGX specular, a sky-coloured sheen, occlusion, and a 4096 x 4096 shadow map for the sun with 3x3
  filtering. Four lamps under the cabinet roofs (14 lights).

- **Dusk look**: sunset sky with procedural clouds and a low warm sun; a `flagstone` texture set with wetness; the
  floor mirrors the scene (material extra `reflect`, a second half-size scene pass); bloom; neon strips on banks,
  cabinets and the terrace edge; paper lanterns; dark metal bank walls; bank signs `A BANK  01-05` to
  `D BANK  16-20`. `Frame::reflections` and `Frame::bloom` switch the passes off.
- **World detail**: curved hipped roofs and a third temple tier; snow peak and hills in the sky; pines; more and
  fuller blossom trees; petals on the floor and in the air, embers over the braziers (the level's `FX_` markers,
  drawn as up to 640 small boxes); banner crest; guardian figures; cabinet cheeks, bezel, grille, sticks and
  buttons. Level: 111 meshes, 962 instances, 59,528 triangles.
- **Avatar**: a figure of 14 boxes with a seated pose, in place of the three-block one.
- `run_pipeline.py` compiles every stage script first: a syntax error used to hang the Blender stage until its
  timeout.

### Fixed (before any release)
- Walking slowly up the curved steps dropped the player through the terrace; the underside of the stage could be
  walked. Found in the first in-game run.

### Changed
- Leaving a seat or a bench puts the player in front of it by the cabinet's or bench's facing, on the floor there,
  instead of by a fixed offset per bank.
- `lounge_view.h` reads positions from the active level.
- The player's collision radius in a native level is 0.42 m (was 0.35 m), the width of the widest fighter bodies.
- The avatar faces the way it actually moved; against a wall it slides along, it faces along the wall.

### Not changed
- The lounge protocol, the cabinet rules, matchmaking, host migration and chat.
