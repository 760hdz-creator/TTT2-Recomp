# Fighting Lounge 2.0: roadmap

A native 3D lounge for the TTT2 PC port: an original temple courtyard with 20 match cabinets, drawn by the port's own
Direct3D 11 renderer. The cabinet rules of the first lounge do not change (see `FIGHTING_LOUNGE.md`): the host decides
seats and queues, both players press Ready, the winner stays and the loser requeues.

Status words: **done** means built and tested as described in `FIGHTING_LOUNGE_PROGRESS.md`; **partly** names what is
missing; **open** means not started.

| Phase | Content | Status |
|---|---|---|
| 0 | Foundation: level data, metrics, developer overlay | partly: GPU and CPU frame time, draws, triangles, instances, texture and buffer memory, pacing, update time and lounge bandwidth are measured and shown with F3; not yet profiled in a live lounge |
| 1 | D3D11 renderer | done (own targets, instancing, culling, text, state restore, resize, re-initialise); runs in the game with one player |
| 2 | Blender pipeline: generate, export, validate, previews | done for the blockout |
| 3 | Blueprint blockout: 20 cabinets, 40 seats, 6 benches, spawn, featured screen, walkable collision | done; blueprint confirmed by the user 2026-12-15 |
| 4 | Production art: blue hour, lanterns, lacquer, tiled roofs, gold, blossom | partly: procedural texture sets on every surface; the shapes are still the blockout |
| 5 | PBR, shadows, HDR pipeline, bloom, AO, FXAA, fog, petals, embers, quality levels | partly: normal-mapped GGX shading, sun shadow map, HDR with tone mapping, fog; no bloom, screen-space AO, particles or quality levels |
| 6 | Analog movement, mouse and right-stick camera, animation, prompts, nameplates, GPU skinning | open (camera obstruction and prompts exist) |
| 7 | Avatar sync: one versioned `AvatarState` message, interpolation, 32 / 40 / 64 player simulation | open |
| 8 | Cabinet state colours and the featured information screen | partly: colours and the screen's text come from the real lounge state; no video texture yet |

Targets to profile against: 60 FPS at 1080p on a mid-range GPU, about 300 draws, 1.5 M triangles, 512 MB, 40+ avatars.
The live player cap stays at 32 until the compatibility and bandwidth tests of phase 7 pass.

Kept through every phase: the legacy painted courtyard (`[Game] LoungeRenderer=legacy` or
`TTT2_LOUNGE_RENDERER=legacy`), the native menu list as the last fallback, the existing lounge tests, and builds for
Linux and Android (the renderer files are Windows-only; the level, collision and movement code is portable).
