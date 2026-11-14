# TTT2 asset research (Fighting Lounge 3D spike)

Python tools reading the installed game's archives (`ttt2fs.GAME`); nothing here contains game data. The `*.json`
caches are derived from game data and gitignored.

- `ttt2fs.py`: `nrfo.bin` (each archive's files by name hash and offset) and an index of every `NDXR` model.
  The nrfo offsets are approximate (a real file starts ~244 bytes later, after the archive's own `nrfi`/`imge`
  header); the tools find blocks by magic instead.
- `ndxr.py`: `NDXR` models (the Xbox 360 variant of Namco's NUD, layout after Smash Forge's NUD.cs; big-endian;
  faces are triangle strips with 0xFFFF restarts even with strip flag 0). Already reads bone indices and weights
  (vertex type 0x10: 4 u32 indices + 4 f32 weights, in the `vadd` block).
- `ntxr.py`: `NTXR` textures (the Xbox 360 NUT, version 0x100): DXT1/3/5 and 32-bit, data right after each header,
  16-bit words byte-swapped, NOT tiled. Each carries the `GIDX` hash the materials name.
- `render.py`: a bind-pose render to PNG, textured with each material's slot 0 (the colour map):
  `python render.py alx.png alx_fac_1p alx_upb_1p alx_lob_1p`. The first run builds `ndxr_index.json` and
  `ntxr_index.json` (all archives scanned, a few minutes). `view=` fixes the framing (animation frames).
- `bone.py`: `BONE` skeletons; `python bone.py 15 272535232` prints Alex's hierarchy, `--find <bone>` searches all.
- `skin.py`: linear blend skinning + hand-made poses: `python skin.py out.png 15:272535232 alx_fac_1p alx_upb_1p
  alx_lob_1p --rot "KATA_R_jnt=0,-45,0"` (right arm down 45 degrees).
- `mota.py`: `MOTA` motion containers, 0x64 / 0xC8 animations, movesets (move name -> animation).
  `python mota.py --moves ALEX "KAM|WALK"`.
- `animate.py`: motion -> pose -> skin -> PNG strip + GIF: `python animate.py out 15:272535232 ALEX Rg_sWALKFLp`.
  Still uses the wrong "replace the bind rotation" mapping; see "Ground truth" for the fitted one.
- `skincap.py`: reads a `TTT2_SKIN_CAPTURE` file (the game's CPU skinning jobs and bone palettes, diag_hooks.cpp).
- `fitcap.py`: fits the motion channel -> joint rotation mapping from such a capture:
  `python fitcap.py skin.cap table.json` (Alex idle by default).

## Findings (2026-10-24)

15,179 NDXR models (characters assembled from `<chr>_fac_1p` / `_upb_1p` / `_lob_1p` and costume parts; stages
from `stg...` pieces), 8,552 `NTXR` textures (NUT). Materials: 4 textures each (colour, normal map, a mask, a
fourth). The earlier "147 OMO / 682 MOTA / 6 VBN" counts were raw magic hits: there are no real VBN or OMO files.

## Skeletons (2026-11-07)

- Format `BONE`, little-endian (even on the 360), NOT Smash Forge's VBN. Header: `BONE`, u32 1, u32 100, u32 flags,
  u32 count, f32 scale (already baked into the positions), 7 u32 offsets from the magic: parents (s32), local
  translations (3 f32), local rotations (3 f32 radians, Maya XYZ: R = Rz Ry Rx), OPT list (u32 n + n u32), a
  second block (0 = absent), names (32 bytes each), end. 3,817 BONE chunks in the archives (`bone_index.json`).
- Every fighter shares 138 `cha:` bones (0..137: HARA_ROT1, MUNE1/2, KOSHI, KUBI, ATAMA, SAKOTSU/KATA/UDE/TE,
  MOMO/HIZA/ASHI/TSUMASAKI, twist/slide helpers 22..74, fingers 75..104, face 105..137), then the costume's OPT
  bones (hair, cloth, tail). NDXR vertex bone indices index this list directly. Units mm, Y up, character faces +Z.
- Alex: 143 bones (138 + OPT630_HARA_ROT1, OPT650..653_SIPPO = tail), scale 0.95, at archive 15 offset
  272535232 (same skeleton again at 17:692020624). Chosen by fit: eye joints (+-61, 1738, 139) sit on the eye
  vertices (+-60, 1737, 139); tail vertices weight to 139..142. The BONE right before the alx_* models
  (15:215534624, 146 bones, OPT neckless/eri/pantsBack) is NOT Alex's: hands 200 mm off. How the game pairs a
  costume with its BONE is not known (nrfo names are hashes).
- Weights: alx_fac/upb/lob weights sum to 1.000 on every vertex, max index 142 < 143.
- `skin.py` proof: Alex with KATA_R_jnt +45 degrees about local Y is the arm lowered at the shoulder (local X
  runs along the arm). Helper bones (KATA_0/50/100, UDE_50/100 ...) are siblings, not children, so the game drives
  them; `animate.py` makes them follow their main bone rigidly (DRIVERS table), which is a guess.

## Motions (2026-11-07)

- Characters' moves use `MOTA` (big-endian): `MOTA`, u32 0x00010000, u32 0x14, u32 count, u32 0, count u32
  offsets. Animation types 0x64 (compressed, 36k of them) and 0xC8 (raw floats, ~1k; the 42 body ones in the
  shared set are all the same T-pose placeholder). Body = 23 channels, descriptors `0b 0b 05 07 07 07 0b 07 07
  07 07 06 07 07 07 06 07 07 06 07 07 06 07` (0x0B = 3 floats, 4..7 = 3 shorts * pi/32769). Also 70-channel
  face, 4-channel (0xC8) and 5-channel sets per character. 0x64 decoder ported from Kiloutre's TKMovesets
  (Utils/Animations_T_x64.cpp); curves come out smooth (walk: root z +30 mm a frame, hip height ~1000 mm).
- Movesets: archive 6 holds 66 (`[Paul]`, `[LAW]` ... `[ALEX]` = index 51 ... `[Zako07]`), header `COM\0`,
  (offset, count) table at +0x13C, offsets and names relative to +520, moves 0x70 bytes: name, anim name, anim id.
  Aliases at +0x14 (alias 1 = the standing move). Anim id 0x4000|i = the character's own body MOTA entry i
  (archive 5, the first MOTA of each pack, same order as the movesets: every character's largest id fits its
  count), 0x8000|i = the shared MOTA at archive 4 offset 256 (1875 animations).
- Alex: stand `Rg_sKAM00_` -> `axyt_kamae` 0x4081 (111 frames, 0x64), walk start `Rg_sWALKF` -> 0x4000, walk loop
  `Rg_sWALKFLp` -> `ygco_fwalk01` 0x806d (20 frames). Body MOTA at 5:235079552 (506 animations).
- Channel map (after Kiloutre's BlenderTekkenDirect TekkenAnimHelper.py): 0 root motion, 1 HARA_ROT1 position,
  2 ?, 3 HARA_ROT1, 4 MUNE1, 5 KOSHI, 6 ? (float -400,0,0), 7 KUBI, 8 ATAMA, 9-12 SAKOTSU/KATA/UDE/TE _R,
  13-16 _L, 17-19 MOMO/HIZA/ASHI _R, 20-22 _L. The wrist channels are constant in every 0x64 body motion.
- (superseded by "Ground truth" below) The rotation convention. Using the 0x64 values as local XYZ Euler in place of the BONE rotations turns
  Alex upside down. The wrist is the clean test: 0x64 gives (0, pi/2, -pi/2) where BONE has (pi/2, 0, 0). No Euler
  order, axis permutation or sign flip maps one onto the other (they differ by a 90-degree Y turn), so the motion's
  local frames differ from the BONE joint frames by a per-bone offset. Next: get ground truth from the running
  game's bone matrices (done: see Ground truth; the kernel_video.cpp VS-constant bone capture cannot work, the
  game skins on the CPU), then fit replace / R_bind*R / R*R_bind or a per-bone
  offset table. Already tried (scratch scripts, not kept): a plausibility score (feet on the floor, head over
  hips, knees below hips) over 3 modes (replace, R_bind*R, R*R_bind) x 6 orders x 6 axis orders x 8 signs on
  Alex's idle and walk: best ~10x worse than a sane pose, so no global convention. Per-bone axis-aligned offsets
  O (L = R(v) O) fitted to the median of 268 shared 0x64 motions: only the wrists come out clean
  (O = Rz(90), 0.4 degrees); the other bones are 20-77 degrees off any axis-aligned O.
## Ground truth from the game (2026-11-07)

- TTT2 skins characters on the CPU (8 kernels hooked in diag_hooks.cpp, TTT2_SKIN_HOOK). The GPU only sees skinned
  vertices, so bone matrices are never in vertex shader constants. Capture instead with `TTT2_SKIN_CAPTURE=<file>`
  (+ `TTT2_SKIN_CAPTURE_FRAMES`, default 300): it starts when `skin_capture.go` appears in the working directory.
  Record format in skincap.py / the diag_hooks.cpp comment.
- Palettes: 64-byte row-vector matrices (out = x*r0 + y*r1 + z*r2 + r3), entry k = bone boneBase + k (Alex: base 1,
  153 entries; bone 0 HARA_ROT1 is not in it). The game's vertex bone indices are the NDXR indices = BONE indices.
  Four palette buffers rotate per character; find a character's palette by its meshes' input pointers.
- Checks on a 400-frame capture of Alex idle in Practice: palB reproduces the game's skinned vertices to 0.002 mm;
  palB @ bind gives world poses whose local translations equal BONE's (median 0.001 mm; only slide_* helpers
  move); `palA` differs from palB (normals or previous frame, not used).
- The idle repeats every 111 presents = `axyt_kamae` at one motion frame per present; capture frame 0 = motion
  frame 8.
- Mapping (fitcap.py): per bone, L = A @ E_order(sign * v[perm]) @ B. Elbows and knees: A = B = I, order xyz,
  z negated (0.07 degrees); wrists 0.02 degrees; ankle R 0.9; collarbones, shoulders, hips, head 1.3-3.7 degrees
  mean (fine for an avatar). MUNE1 / KOSHI fit against their world rotation (1.3 degrees). No single global rule:
  the transpose of the BONE Euler fits only the hinges.
- KUBI is constant in the game while channel 7 moves 28 degrees: the game overrides the neck (look-at?).
- Channel 22 (ASHI_L) decodes noisily (frame steps 5.8 degrees median vs 1.4 on the other leg channels, raw y
  0.4-2.4 rad) and matches no convention (28 degrees); ASHI_R fits. Shared-set animations show the same. The
  decoder matches TKMovesets line by line, so either TTT2's 360 stream differs for the last channel or the game
  drives the left foot itself. Not resolved.
- Walk capture (2026-11-07, Practice, Alex vs Alex, P1 holding forward; the dummy's palette is the second 153-bone
  one each frame, told apart by which one fits): the idle table does NOT carry over. Elbows and knees stay exact
  (0.1-1.5 degrees: L = E_xyz(x, y, -z), no offsets, the one solid rule); wrists, collarbones, shoulders, thighs
  come out 20-130 degrees off, because the idle barely moves them and the free A, B overfit. Fitted on idle + walk
  together: wrists 1, left collarbone / shoulders / left thigh / head 2.5-6, but right collarbone 44 and right
  thigh 23 degrees against every channel and every reference bone.
- Root cause found: the DECODER. Decoded 0x806d jumps where the game is smooth (ch19 85 degrees between frames
  10 and 11, ch17 and ch22 spikes; only capture frames matching motion frames 0-11 fit at all). The port matches
  TKMovesets' T7 decoder line by line, so TTT2's 360 stream differs somewhere. Next: hook the game's own 0x64
  decoder (find it in re/ppc from the MOTA consumers) and diff its per-frame output against mota.py, then redo the
  fit (fitcap.py) on idle + walk.

- Glove tint: the colour map is neutral grey, slot 3 is a red/yellow region mask, NU_vReg_05 = (0.2, 0.21,
  0.29). Most likely customisation colours supplied at runtime, not a NUD constant (a guess).
