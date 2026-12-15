# Fighting Lounge 2.0: changelog

## Unreleased (branch `lounge-2.0`)

### Added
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

### Not changed
- The lounge protocol, the cabinet rules, matchmaking, host migration and chat.
