# Dynamic shadows: evidence and recovered rules

2026-10-26, Claude. The user asked for retail dynamic shadows and a retail
board shadow ("look how skate 3 does it so it's accurate instead of guessing").
Status labels follow AGENTS.md: RECOVERED (read from TU3 code or original data),
INFERRED, PROVISIONAL/HOST. The base-XEX/TU3 identity warning (media 1488D4E4
versus update 5C087C2C, post-loader signature mismatch) still applies to every
address below.

Tools used: ReXGlue listing `C:\Users\manni\AppData\Local\Temp\text.asm`,
`research/private/tu3/feature_dis.py` (vmx_audit decoder), owned
`skate 3 data/game/data/big/db.big` read with the Rust reference's read-only
`owned_game/big.py` + `asset_pipeline/vlt.py`, and the private shader-reader
bundle `%TEMP%/skate3-cpp/shader-math-20261026-verified/`. No game bytes were
copied into the repository.

## 1. Objects and call graph (RECOVERED)

- Render manager: global `*(0x82083C5C)`; GPU device/state: `*(0x82083C60)`.
- **Shadow pass manager** = render + 3696 (0xE70). Constructor `827F7CA8`
  (called from render init `827FDAE8` at `827FE014`) creates:
  - +28: 1536x512 depth target, format 0x2D200196 (D24S8) — the CSM atlas.
  - +32: 1536x512 colour target (formats 0x2D20AB8D / 0x2D200199) — the
    blurred atlas.
  - +36: 512x512 D24S8 — world (static) shadow map.
  - +40: 512x512 colour — blur ping-pong tile.
  - +108: the shadow post effect (blur/convert techniques).
  - `827F7F90`: +128 = 1024x512 two-tile colour target (park-edit far set).
  - `827F80D0`: clears +28/+32/+36/+128.
- Per frame `827FF7D0` calls, in order: CSM fitter `vtable[3]`
  (`827FC4D0`), world-shadow view `vtable[3]` (`827FD0E0`, Sort), then the pass
  `827F82F8(render+3696)`.
- **CSM fitter** object = render + 0xC9D0, vtable `0x82312128`
  (`[2]=827FBDC8` fit + cull, `[3]=827FC4D0` depth range + final matrices).
  **WorldShadowView** = render + 0x19940 (corrected 2026-11-07; "0x199C0" was
  a typo), vtable `0x82312140` (`[2]=827FCC60` fit + cull, `[3]=827FD0E0` Sort,
  `[4]=827FD170` Render). Section 8.
- **Settings block** S = render + 0x345C0, filled each frame by `827FFFB0`.

## 2. Settings block S (RECOVERED code, values RECOVERED data)

`827FFFB0` reads Attribulator class `rendering` (0x1FFDC8E3ACA07C1F). The
collection comes from render+32 when set; gameplay sets it to
`rendering/cascade_shadowmap` (`82531A38`, key 0xB9A92367E7AC68B9); park edit
uses `csm_park_edit`. `csm_freeskate`/`csm_cas_*` are only referenced from
`cac_camera` collections (Create-a-Skater cameras), not gameplay.

**Correction (2026-11-07, RECOVERED, section 8):** `82531A38` is
`CasCamera::AssumeControl` (Create-a-Skater). RenderMan+0x20 is an
Attrib::Instance override written only by the CAS camera (`82531868`
SetTargetState, `82531A38`, `8253AD38` CASPresManager::Update) and the trick
guide (`82618A40`); leaving them (`827064D8`, `82618CA8`) sets it to
FindCollection(rendering, -1) = null. With it null, `827FFFB0`
82800014..82800098 picks by the world's IsSkatePark (RenderMan+0x34786):
set, **S+0 = 1 and `rendering/csm_park_edit`** (0x403A4474313B9A01, a child
of cascade_shadowmap) — every park world, riding or editing; clear, S+0 = 0
and `cascade_shadowmap`. The port's park set (csm_park_edit, the far exponential
cascades, the world collection's heights / colours): section 9 (round 12).

| S offset | Source | cascade_shadowmap value | Use |
| --- | --- | --- | --- |
| +0 | 0 when render+32 set | 0 | 1 selects the park-edit far set |
| +16 | normalize(-sunDir) | — | light Z axis (sun travel) |
| +32 | normalize(Z x X) | — | light Y axis |
| +48 | normalize(Z x (0,1,0)) | — | light X axis |
| +64 | field 0x62C03852C5F4D2AB | (1,1,1) | centre offset mask |
| +80 | layout[100] 0xAED1DC92 | 12.0 | depth range margin (+-6) |
| +84/88/92 | 0x3DA30A65 / 0x43068E04 / 0x519DAFE0 | 1.8 / 7.2 / 28.8 | cascade half extents (m) |
| +96 | bool 0xFAABDFDD | 0 | fixed depth range override |
| +100/104 | layout[92]/[96] | 0 / 0 | override near/far |
| +108/112 | 0x15156791 / 0xA98B942A | 1.5 / 0.6 | blur sigmas (5-tap, 3-tap) |
| +128 | 0xDFF18F97 (.x only) | (0,…) | `g_CSMBlurBias` |
| +144 | 0x025E617C xyz, 0x02064C6B w | (0.0025,0.005,0.012,0.06) | `g_CSMSelfBias` |
| +160 | 0xBA703392 xyz | (0.004,0.004,0.004) | `g_CSMSelfBiasNIS` |
| +176 | 0x0FB8D6F7 | (0,0,0) | world shadow centre mask |
| +192 | 0x7CF59B35 | 28.8 | world shadow half extent |
| +240/244 | S+0==1 ? env : 0 / 50 | 0 / 50 | world-shadow / clear heights |
| +256/272/288 | S+0==1 ? env : (0.2,0.2,0.2,1) | 0.2 | `g_DynamicShadowColour`, `g_ExponentialShadowColour`, `g_SelfShadowColour` |
| +304..+367 | camera world matrix (`827A0C70`) | — | rows right/up/row2/position |

The sun vector is read from device + 0x44340. Parameter names come from
FNV-1 32-bit hashes registered in `827FE0D0..827FE1E4`:
`shadowAtlasDepth` 0x62D9D2F5 (atlas +28), `shadowAtlasBlurred` 0x78D79B4A
(+32), `shadowWorld` 0x8AB5C317 (+36), `g_CSMBlurBias` 0xB69BE806,
`g_CSMSelfBias` 0x543BAEDB, `g_CSMSelfBiasNIS` 0x5605C96F, `g_CSMExpBias`
0xD44C91A4 (S+224), and the three shadow colours. The names were resolved by
hashing the shader constant names from the private bundle.

## 3. Cascade fitting (RECOVERED, `827FB200`, `827FB608`, `827FC368`)

For cascade i with half extent s = S[84+4i]:
1. **Centre** P = camPos + s * (camRow2 ∘ S+64). INFERRED: camRow2 is the
   camera forward row; not yet proven from the camera object.
2. **Light world** rows X(S+48), Y(S+32), Z(S+16), P → `82530A70` inverse = V.
3. **Ortho** rows (1/s,0,0,0), (0,1/s,0,0), (0,0,0.001,0), (0,0,0,1).
4. **Depth range**: `827FC368` takes, over the casters culled into all three
   cascades, min of world-AABB min.y and max of max.y (min starts FLT_MAX,
   max starts FLT_MIN). Each cascade's range is padded by 5% of its height
   (0.05 at 0x82165A00); near = min, far = max over cascades. `827FC4D0` then
   pads by S+80/2 = 6 m on both sides (or uses S+100/104 when S+96 is set).
5. `827FB608` replaces V's column 2 with (0, -1/(f-n), 0, f/(f-n)) and the
   projection's row 2 with (0,0,1,0) (permute-table entry +128 inserts z).
   So **clip.z = (far - worldY) / (far - near)**: depth is a world height
   ramp, shared by all three cascades.
6. M = V x Proj (row-vector convention). **Texel snap**: M[3].x and M[3].y
   become floor(v * 256) / 256 (`82F4DE80` is floor; 256 = one texel of a
   512 tile in NDC).

## 4. Pass (`827F82F8`, RECOVERED)

For each cascade i = 0..2: bind atlas +28, viewport x = 512i, 512x512, z 0..1;
scissor the same tile; clear depth to the depth of world height S+240 (0);
draw the cascade's casters (`827FC8E8`); write the **transposed rows 0..2**
of M_i into the shadow manager arrays (+0, +4, +8 → CSM_Mat_Row0..2).
Then blur: cascades 0/1 use a horizontal pass into the 512² tile (+40) and a
vertical pass back into the blurred atlas (+32) at x = 512i; cascade 2 uses a
different technique at x = 1024. Weights: `827F81E0` is a normalised
Gaussian, g(σ,x) = exp2(-x²/(2σ²)·log2 e)/(σ√(2π)); 5-tap weights at x=0,1,2
with σ = S+108 (1.5), 3-tap at x=0,1 with σ = S+112 (0.6), divided by the
symmetric sum.
After the loop, `827F94AC..827F9880` replaces CSM_Mat_Row0[1] and [2] by
packed sub-box transforms (scale.xy, offset.xy) of cascades 1 and 2 relative
to cascade 0 (C_i · inverse(C_0)), the layout the environment receivers use
(c0 = X row, c1/c2 = sub boxes, c3 = Y row, c4 = depth row).

## 5. Implemented (2026-10-26, uncommitted)

- `renderer/src/shadows.cpp`: fitter (basis, centres, ortho, height-ramp depth,
  1/256 snap, packed sub-boxes, Gaussian weights). The depth range is the
  player instance's AABB centre +- margin/2 (`827FC4D0`; that the flagged
  instance is the skater is INFERRED). Tests are in `rendering_tests` (979 checks).
- Vulkan (`vk_renderer.cpp`): 1536x512 D24S8 caster pass (skater and board
  from the dynamic stream). It writes stencil 0xFF as coverage (INFERRED ref)
  and clears to 1.0/0 (`82A7BDE8`). A HOST alias pass rebuilds the 8888 view.
  The translated `shadow_hblur/vblur_5` (cascade 0), `_3` (cascade 1) and
  `shadow_convert_format` (cascade 2) run into RG16 (k_16_16) targets.
  `tools/generate_shadow_shader.py` writes the ignored
  `src/generated/shadow_native.glsl`.
- Characters: `generate_character_shader.py` aliases `shadowAtlasDepth` to the
  atlas and reads CSM rows/`g_CSMSelfBias` per frame. `shadowWorld` is the
  static world-shadow map with its rows since 2026-11-07 (section 8; the DMOs'
  `dynamicobject*_defaultPS` too). The bank is byte-identical.
- World (`map.frag`, still a stand-in): the shadow term is transcribed from the
  `defaultenvironment_defaultPS` ucode, lightmap^2 = min(lightmap^2,
  s + (0.05,0.09,0.13)). The border sampler returns transparent black (INFERRED).
- **Board shadow = `postfx_deck_AO`** (found via the FNV-1 hash of
  `f_board_texture` = `board_occlusion.Texture`, 64x128 RGB565 in
  `miscboot.big/globaltextures.rx2`). The setup is `827F1710`: the deck matrix
  is camWorld x inverse(boardWorld), and params (1.6, 0.9, 5.0) come from
  `rendering/deck_ao`. colour.w = 4*b, where b is post-FX +1392.x; its only
  writer, `827EF1F0`, stores 0. Output = saturate(tex + |h|*5 + colour.w),
  multiplied over non-character pixels (multiply blend INFERRED).
- `HOST` footprint shader `board_shadow.*` removed. Viewer: J deck AO,
  K dynamic shadows, `--game-data`, `--no-dynamic-shadows`.

## 6. Still open

- Deck AO height: board-space y now adds the Skateboard_Root bind Y 0.089
  (RECOVERED; that the board matrix is the model origin is INFERRED). The
  capture private/shadows-deckao-fixed.png matches the retail close-up
  private/rpcs3-board-closeup.png qualitatively: a soft footprint, darker
  toward the trucks. No pixel-level match is claimed.
- Static world-shadow pass: done 2026-11-07 (section 8).
- camRow2 = forward (INFERRED); stencil ref, cull mode, sampler filters,
  ZFUNC and the deck-AO blend are INFERRED.
- RPCS3 references are copied to private/rpcs3-*. Only the board close-up
  has been compared, and only qualitatively.

## 7. Earlier open list (superseded)

- Shader translation of casters, blur, convert and receivers (next).
- Exact world-shadow pass (`827FD0E0`, `827FCC60`) and caster lists (done, section 8).
- Board shadow method (dynamic shadows off). Leads: `board_occlusion.Texture`
  (821A01BC), `rendering/deck_ao` collection.
- camRow2 direction (INFERRED forward).

## 6. Earlier reference notes

The read-only reference native renderer captures cascade matrices live, so it
lacks the fitting rule. Its notes agree with the above: three 512² tiles side
by side, finest covering cascade, uncovered texels lit, character receivers
with nine taps at ±1 texel and per-cascade bias, and a skipped hat.

## Receiver filtering correction (Codex, 2026-10-26)

User comparison shows a continuous soft edge in retail versus discrete blocks in
our world receiver. The blurred RG16 atlas was bound to a nearest-filtered
transparent-border sampler. Changed only that receiver sampler to bilinear; raw
depth PCF, alias and integer-offset blur taps remain point filtered. No blur
weights, cascade size, bias or shader equations changed. This sampler selection
is INFERRED from the visible reconstruction error and supplied retail reference,
not recovered native sampler-state evidence. The reference is RPCS3/PS3; it does
not establish the Xbox sampler state.

Fresh Release build-vulkan-debug deck viewer passed. Paused University tick180,
five frames: private/shadow-linear-receiver.png, zero Vulkan validation messages.
Compared against private/character-after-authored-frame.png: the visible shadow
edge now interpolates continuously. Full native softness remains to be matched;
no pixel-exact reference-camera comparison or moving playtest performed.

## 8. Static world-shadow map: WorldShadowView (2026-11-07, Claude)

IDA copy `research/private/tu3/symbols/sk83_tu3-pe-wshadow11.i64`; dumps, `wshadow.py` (render10's
script + name / type search) and `rm20.py` in `research/private/tu3/symbols/pe-wshadow11/` (run1..run14).
Shader facts from the private shader-math bundle. Labels as above.

### 8.1 TU3

| Address | Role | Label |
| --- | --- | --- |
| `827F7CA8` | shadow manager: **+36 = 512 x 512 D24S8 depth-stencil target used as a texture** (zCull index 5, no colour target) = `shadowWorld` 0x8AB5C317; +24 = the WorldShadow_MatRow array | R |
| `827FCA10` (from `827FDAE8`) | WorldShadowView ctor at **RenderMan+0x19940**, vtable `0x82312140`: +8 `827FCC60`, +12 Sort `827FD0E0`, +16 Render `827FD170`; caster-list fixed vector at +0x4EE8, culling job at +0x5000, matrices at +0x5360 (final) / +0x53A0 (view) / +0x53E0 (projection), near / far at +0x4EC0 / +0x4EC4 | R |
| `82790FA0` | WorldPresentation ctor: AddRenderView(the scene view) and AddRenderView(RenderMan+0x19940): every WorldPresentation entity (the static world's instances: `WorldPresEntity`, `WorldPresEntityOptimesh`) is in the world-shadow view; no other code adds 0x19940 (displacement scan) | R |
| `826D7E20` 826D8114..826D8160 | every game render tick: scene view vt+8 (pre-cull `827F9FE0`: entity +321 = `827F9D40`, the type-mask / NIS / vt+68 renderable test, not a camera test), `827FFFB0`, **WorldShadowView vt+8 = `827FCC60`**, CSM view vt+8 | R |
| `827FCC60` | **fit**: `827FB200` with half extent **S+192** (0x7CF59B3581056A13: cascade_shadowmap 28.8; csm_park_edit 50), centre mask **S+176** (0x0FB8D6F785615EBE: (0, 0, 0): the box is centred on the camera), the light basis S+16/32/48 and the camera matrix S+304, exactly as a cascade; `ComputeFrustum` `82809600` of that combined matrix into device+0xF190, `8280A028`; cull `827FCD28`; `827FB608`(+0x5360, view, projection, near, far) | R |
| `82809600` | the 6 planes col3 + col0, col3 - col0, col3 - col1, col3 + col1, **col3 + col2**, col3 - col2 of the row-vector matrix (z in [-w, w]: with the ortho's z scale 0.001 the box reaches 1000 m to both sides of the camera along the light) | R |
| `827FCD28` | for every entity of the view with +321 set: its world AABB (+192 / +208) through `Sk8::VectorizedCullingJob`; each visible entity: vt+52 (Optimesh `82792148`: queues its island cull with `m_ShadowCullParams`; plain WorldPresEntity: none), listed at +0x4ED8, and **min of AABB min.y / max of max.y** (start FLT_MAX / FLT_MIN); then **near = min - 0.15 (max - min), far = max + 0.15 (max - min)** (827FD0AC..827FD0C8) | R |
| `827FD0E0` | Sort: the caster list (+0x4EE8) = each visible entity's vt+36 list (Optimesh `827921C0` GetShadowCulledMeshList: per mesh the islands the shadow cull kept; plain entity `827ACE50`: the whole current-LOD mesh list) | R |
| `827FD170` | Render: `82CA5D10`(device+0x4421C, 3) applies the states of the **WorldShadow effect** (`826DD6B8` 826DDC40: hash 0x0386FA83, created without a vertex descriptor), **SetPixelShader(NULL)**, then per MeshContext its vertex program (+0xC), index / vertex buffers and one DrawIndexedVertices per island | R |
| `82CF4200` / `82CF4720` | WorldShadow `default` (0x2EA8FB98) pass: depth-stencil **8307DDAC** (`82CF5A10` 82CF5D40: LESSEQUAL, z write, stencil on, ALWAYS / REPLACE, ref 0xFF, masks 0xFF), blend 8307DEF8, rasterizer **830782E0** (cullmode 5), VS 83084D1C = `WorldShadow_defaultVS.vpo` (four dp4 of the position with g_matVP c0..c3, 27 dwords), PS 83084D20 = `WorldShadow_defaultPS.fpo` (unused: 827FD170 nulls it); parameters `82CDAF38` (copies the camera's 64-byte g_matVP) | R |
| `827F82F8` 827F92CC..827F9470 | inside the shadow pass, after the cascades and their blur, **only while S+0 != 1**: viewport and scissor 512 x 512, z 0..1; `827E8C48`(+36, 0); XBox2GraphicsMan::Clear **mode 0** = the device's default clear `82A7BDE8` (depth 1.0, stencil 0; the depth of world height S+240 computed just before goes to f1, which mode 0 ignores); camera 10 = identity view + WorldShadowView's matrix; **WorldShadowView vt+16 while RenderMan+0x34784 == 0 and RenderMan+0xA0's render_locations layout byte +1 is set**; the transposed rows 0..2 of the matrix -> the shadow manager's +24 (**WorldShadow_MatRow[0..2]**); Resolve(depth) | R |
| `827FFFB0` 82800014..82800098 | S+0 = 0 with the RenderMan+0x20 override (CAS / trick guide only, section 2 correction); else **S+0 = IsSkatePark** (RenderMan+0x34786): every park world (riding and the editor) skips the world-shadow block, the open world (state 55 included) runs it | R |
| render_locations `use_world_onto_object_shadow` 0xAA2F34032ACF5BFF | set in every gameplay location and park, clear in cas / cas_photo / trick_guide (db.big). That 827F82F8's layout byte +1 is this bool is I: TU3's layout holds two bools (use_world_sh_probes, then this one); the partial-symbol type (another build) lists four | I |
| RenderMan+0x34784 | read by 827F82F8, 827FFFB0, 827FC4D0, 827F4D28, UpdateLODs, 828012D0, 82801990; set by every scene: `Scene::Init` 8282B08C, cleared by `Scene::Purge` 8282B500 (`ReplayLook::scene`) | R |
| readers | `shadowWorld` + WorldShadow_MatRow: the character programs (cac_*, cacstamp_*, character_skin, defaultcharacter*, defaulthair*), the DMOs' `dynamicobject_defaultPS` / `_ghostPS` / `alphatestdynamicobject_defaultPS`, the living world (defaultlivingworld, livingworld_stamp, crowdimposter) and vehicles; **no static-world (environment) program reads it** (the world has its lightmap) | R (bundle bindings) |
| receiver (dynamicobject_defaultPS 46..67) | 4 taps at +-0.5 texel around (Row0 . p, Row1 . p) * (0.5, -0.5) + 0.5, lit where stored >= Row2 . p, **no bias** | R |

Consequences. The map stores the world's height ramp ((far - y) / (far - near), the cascades' depth) of the
casters within 28.8 m of the camera (light X / Y) and 1000 m along the light, cleared to 1.0. Cullmode 5 in the
light camera's window space (same mapping as the scene: x right, y down = (light x, -light y)) removes the
surfaces facing the sun, so the map holds the highest sun-AWAY-facing surface per texel: a receiver on a lit
surface compares against nothing of its own (no acne without a bias), a receiver behind an occluder compares
against the occluder's far side (I: derived from the port's sun-vector sign, the same as the cascades'; the dump
below has no ground, only trees, posts and railings). Alpha-tested casters (foliage) cast solid: there is no pixel
shader. The update rate is every frame (fit in the game tick, Sort / pass in the render frame).

### 8.2 Port (2026-11-07)

- `renderer/shadows.{hpp,cpp}`: `WorldShadowSettings` (S+192 / S+176), `WorldShadowBlock` +
  `world_shadow_blocks` (HOST caster ranges: <= 256 consecutive triangles of caster materials with their
  AABB, standing in for TU3's entity / island AABBs), `fit_world_shadow` = 827FCC60: the cascade light camera
  (`light_cull_matrix`, the 827FB200 ortho with z scale 0.001 and the 1/256 snap), ComputeFrustum's planes
  (`frustum_planes`), an AABB-vs-plane cull (INFERRED test of DoFrustumCulling; its 1489.92 distance term at
  Frustum+0x1600 is not ported), the 15 % height padding, `cascade_matrix` (827FB608), the rows = columns 0..2,
  the Vulkan caster transform (clip y negated, as the cascades). No visible caster: depth row zero (the IEEE
  result of 827FCD28's sentinels); one flat height: the same (HOST, TU3 divides by zero).
- `renderer/vk_renderer.cpp` (shadow code only): the 512 x 512 depth-stencil image (the atlas's format) with a
  depth view; `world_shadow_caster_pipeline` = the CSM caster path (`shadow_caster.vert`: clip = M (p, 1), the
  math of WorldShadow_defaultVS; depth-only, no fragment stage as 827FD170's null PS) with 8307DDAC's state
  (the atlas caster state) and cullmode 5 = BACK; the caster blocks at map upload (the map's opaque range,
  then its blended range: every mesh of the entity, opaque or not; not the sky, family 40, a SkyPresEntity of
  its own: I); `fit_world_shadow_frame` (cull + merged draw runs + rows) and `record_world_shadow_pass` after
  the cascades (clear depth 1.0 / stencil 0; draw while `draw`); `ShadowUniform::world_row[3]`; map set
  binding 11. Diagnostic: `SKATE3_WORLD_SHADOW_DUMP=<png>` (+ `_DUMP_FRAME`, default 300) writes the map once
  (grey = 1 - depth) and logs the rows; a one-time `WORLD_SHADOW` log line describes the 120th fit.
- `renderer/shaders/map.frag`: `shadow_world_depth` (binding 11), `s3_frame.world_row[3]`.
- `tools/generate_character_shader.py`, `tools/generate_world_shader.py`: shadowWorld -> `shadow_world_depth`,
  WorldShadow_MatRow[k] -> `s3_frame.world_row[k]`; `src/generated/character_native.glsl` (12 programs, 72
  lines; bodies, sidecar banks and `private/character-native-programs.json` unchanged) and
  `world_native.glsl` (the two DMO `default` programs, 12 lines) regenerated from the user's bundle.
- Host: `viewer/src/retail_shadows.cpp` reads S+176 / S+192 from cascade_shadowmap and the location's
  `use_world_onto_object_shadow`; `debug_viewer.cpp` sets `FrameParams::world_shadow` (pass = !IsSkatePark,
  draw = that bool; HOST: K / `--no-dynamic-shadows` turn it off too; the cascades' camera). A park world: no
  pass, the map cleared and the rows zero (HOST: TU3 leaves the last open-world map and rows in place;
  827F80D0, called from 8278E960, clears the map: I at world load), so every tap is lit as before.
- Tests: `rendering_tests` `test_world_shadow` (blocks, cull, 15 % range, centring, scale, height ramp,
  Vulkan transform, empty case; 1066 checks).

### 8.3 Verified (hidden runs, `build-parkvalid` Release; PNGs in the session scratchpad `ws11/`)

- University, skater spawned in a tree's baked ground shadow (`--spawn 310.2,74.5,-419.1 --spawn-yaw 114.5
  --spawn-ground`): the skater's sun-lit skin / jeans darken (`u_tree_before.png` / `u_tree_after2.png`, diff
  `u_tree_diff.png`); a picnic table DMO there (`--dropper-live-test PicnicTable,2.5,0`): bright red before,
  shadowed like the ground under it after (`u_dmo_*.png`); the table placed 8 m ahead straddles the shadow edge
  and is split lit / shadowed where the ground's baked shadow ends (`u_edge_pair.png`). At the default spawn
  (sun) the skater and the two restored barriers are unchanged (4235 px > 8, the skater's run-to-run pose edges).
- The map dump (`wsmap_u.png`, rows logged): trees, lamp posts and railings, no ground; `mask.py` predicts the
  ground shadows from it, and the predicted tree shadow is where the skater / table darken.
- Starter Full park gameplay and editor state 53: no world-shadow pass (no log line); gameplay differs from
  before by 3808 px > 8, the same as two before runs (3383 px: animation noise); editor free cam 0 px.
  University state 55 (free cam, catalogue): 0 px (nothing in shadow there).
- `--validation`: 0 messages with MSAA (University tree spot, state 55, Starter Full gameplay / editor) and
  `--no-aa` (University table).
- Frame time (University tree spot, `SKATE3_GPU_TIMING`, 1000 frames): GPU frame 1.088 -> 1.136 ms, CPU
  draw 0.856 -> 0.931 ms (University: 6430 blocks; at the tree spot 123 visible, 41 draws, 31 k caster triangles,
  height range -32.2 .. 269.6 m: tall terrain within 1000 m along the light).
- Regressions (scratch `seam3_run.sh`): (a) the reference's 332 trace lines identical (one / two extra resting
  ticks at the end from frame pacing), (b) first 120 lines identical; ctest 160 / 160 (`build-parkvalid`).
- The final build (with another agent's post-effect work in the tree) logs 1 validation message in every run,
  a vertex-output / fragment-input interface warning of a pipeline with a fragment stage (not the vertex-only
  world-shadow caster); the build with only this change (`after2`) had 0.

### 8.4 Open

- Caster granularity: blocks of the flattened converted map instead of TU3's entities / Optimesh islands, the
  entity +321 renderable flag, the current LOD and DoFrustumCulling's exact test / distance term; the converted
  map's split into WorldPresentation vs other presentations (only the sky is excluded; park pieces merged into an
  open world would cast, TU3's do not: I).
- The sun-vector sign (device+0x44340 toward the sun, as for the cascades) decides which faces cullmode 5 keeps:
  INFERRED; the ground-shadow agreement above supports it.
- Park worlds: TU3's stale map / rows across a world change (827F80D0 caller 8278E960 not traced). The CSM's
  park set (csm_park_edit, S+0 = 1, the second cascade loop): ported in round 12, section 9.
- (RenderMan+0x34784's writer: settled, section 8.) The render_locations layout offset (I above); living-world / vehicle programs are
  not generated in the port, so they do not read the map yet.

## 9. Park worlds: csm_park_edit, the far exponential set (2026-11-07, Claude, round 12)

IDA copy `research/private/tu3/symbols/sk83_tu3-pe-csm12.i64`; dumps + `csm.py` (wshadow.py plus caller / enum dumps) in
`research/private/tu3/symbols/pe-csm12/` (run1..run9). Data: the user's db.big (exported `private/mission-data/collections.jsonl`,
read at run time through the attrib reader). Labels as above.

### 9.1 TU3

| Address / data | What | Label |
| --- | --- | --- |
| `827FFFB0` 82800014..82800098 | RenderMan+0x20 null (no CAS camera / trick guide): **S+0 = RenderMan+0x34786** (the world's IsSkatePark) and FindCollection(rendering, 0x403A4474313B9A01 `csm_park_edit` / 0xB9A92367E7AC68B9 `cascade_shadowmap`) | R |
| csm_park_edit (child of cascade_shadowmap) | authors only: S+192 7CF59B3581056A13 = 50, **S+196 FF7F52CA13CD5102 = 18, S+200 E9B2CEF1205B99B8 = 50** (far half extents), **S+204 ABB3EEA57D1BF3EB = 0.9, S+208 951EC55AB0D289EC = 0.4** (far blur sigmas), **g_CSMExpBias S+224 = (391A7E928342838E 0.008, 355F099BB1E17D37 0.008, 9F411DAF1C905D9A 88, 0)**, C3A8710B1E21B6FC = 0.4 (not read by 827FFFB0); everything else (the near set: 1.8 / 7.2 / 28.8, margin 12, sigmas 1.5 / 0.6, S+64 (1,1,1), self bias) is inherited unchanged | R (data) |
| `827FFFB0` 82800AE8..82800D5C (defaults 82800D60..82800DB4) | while S+0 == 1 and sGameInfo.worldFile is set: `82453620` = FindCollection(world class 0xBC69C54E6E102D88, the world key): **S+240 249F91DD6BAA9EEA, S+244 737993802836B365, g_DynamicShadowColour S+256 281597C51E312AFC, g_ExponentialShadowColour S+272 C26D37D18EF0D13E, g_SelfShadowColour S+288 0BE437DB23DB8B29**; else 0 / 50 / (0.2, 0.2, 0.2, 1) x 3 | R |
| world collections (db.big) | the five fields are authored only on default_skateparks 299283C42DCF99EA (0 / 50 / (0.027, 0.042, 0.081) / (0.038, 0.059, 0.111) / 0) and the four stream parents: MegaPark 1817F8B164860537, **StartPark C44D63A62881E444 (0 / 10 / (0.0479, 0.0884, 0.1289, 0) / (0.0720, 0.1063, 0.1406, 0) / 0)**, DownTownSkatePark CD2330669DB5F99D, IndustrialSkatePark 6F528A3198E417C3 | R (data) |
| `827FFFB0` 82800E20 | S+0 turning 1: `827F7F90` creates the shadow manager's +128 (1024 x 512, G16R16, FILTERMODE_LINEAR, no depth); turning 0 releases it | R |
| `827FDAE8` 827FE0D0..827FE1E4 | device parameters: g_CSMBlurBias S+128, g_CSMSelfBias S+144, 0x5605C96F S+160, **g_CSMExpBias 0xD44C91A4 S+224, 0x05C63F06 S+256, 0x1D0598D0 S+272, 0x460C7085 S+288** (the colours); textures shadowAtlasDepth (+28), shadowWorld (+36), shadowAtlasBlurred (+32) | R |
| `827F7CA8` | shadow manager rows: +0 / +4 / +8 = CSM_Mat_Row0 (3) / Row1 / Row2 (device +0x44400..), **+12 / +16 / +20 = the far rows (2 vectors each: CSM_Mat_Row0_Exp[0..1], Row1_Exp, Row2_Exp)**, +24 WorldShadow_MatRow; blur techniques a1[28..31] (near) and **a1[41..44] = 0xF279726B / 0x44A821D9 / 0x72BD0AB1 / 0xEB398EE3** (cull/techs.json: PS 83084BE4 / BEC / BE8 / BF0 = shadow_hblur_exp_5PS / _3PS, shadow_vblur_exp_5PS / _3PS) | R (names by the bundle's program order: I) |
| `827FBDC8` (fitter vt[2]) | near cascades i = 0..2: 827FB200(S+64, S+48 / 32 / 16, S+84 + 4i), ComputeFrustum, cull 827FC0E0; **then while S+0 == 1, far cascades i = 0..1: 827FB200(the same S+64 mask and basis, half extent S+196 + 4i) into fitter +0xCE70 / +0xCEB0 (827FBFD8..827FC0BC), ComputeFrustum, cull 827FC220** (the same VectorizedCullingJob, far flag arrays) | R |
| `827F9FE0` / entity +8 | the shadow view's renderable entities and their world AABBs (fitter +0x4EA0 list); entity types (enum Sk8::eEntityType, partial symbols): Static 1, Dynamic 2, Skinned 0x22, **DynObj 0x42**, CAC 0xA2, **Skater 0x122**, Pedest 0x222, Vehicle 0x422, NISChar 0x822, Crowd 0x2022, HOM skater 0x4022 | R |
| shadow-view members (AddRenderView callers, `8279DBE0`) | the skater presentation (SkaterPresEntity 0x122 incl. the board, CAC 0xA2, HOM 0x4022, NIS 0x822), the living-world manager (`827B8C50`: peds 0x222, vehicles 0x422, **cPresDynamicObject 0x42**, props 1), **the skate.Park presentation (Presentation +0x8020; `82869560` creates TerrianPresEntity 0x42 with the render record byte +0x60, which `82866980` always writes 1, so `82868C10` adds it to all of the presentation's views)**, CAS / NIS characters; WorldPresentation is not (it has the world-shadow view) | R |
| `827FC4D0` (fitter vt[3]) | per cascade k < (S+0 != 1) + 2: an entity goes to the near list k when (S+0 != 1 or type & **0x2F80**) and its near flag is set, else (S+0 == 1, no such bit) to the far list k when its far flag is set: **a park world's near cascades 0 / 1 hold only CAC / skater / ped / vehicle / NIS / crowd entities, near cascade 2 none; DMOs, terrain pieces and props go to the far set** | R |
| `827FC4D0` near range | unchanged (S+96 fixed, else the flagged player instance's AABB centre +- S+80 / 2, else 827FC368) and 827FB608 for the three near cascades | R |
| `827FC4D0` 827FC800..827FC8D8 | far range: highest = max over the 0x4EA0 AABB list of max.y (start FLT_MIN 0x00800000), **far = 1.05 x highest (double 1.05 at 0x822F8F20) stored at +0x4EE0, then fsel: far = max(S+244, far); near = S+240**; 827FB608 for the two far cascades (fitter +0xCDF0 + 64 i) | R |
| `827FC8E8`(fitter, i, far) | draws list i (near +0xB610 + 16 i / far +0xB640 + 16 i) with technique `shadow` 0xBB34865D: rasterizer 830782EC (cull raw 6) for every caster effect except environmentparkalphatest / alphatestdynamicobject (830782E4, raw 4: none) | R |
| `827F82F8` loop | iteration 0 only while S+0 == 1 (v262 = 1): far cascades 0..1 into the atlas +28 tiles 0 / 1 (clear mode 1 = 82A7BDE8 with the depth of height S+240, i.e. 1.0, S+240 being the near plane), rows -> +12 / +16 / +20, the h pass (a1[41 + i], weights of S+204 (5 taps) / S+208 (3 taps), param 0x74A3A0C9) into +40 and the v pass (a1[43 + i]) into **+128 at x = 512 i**; iteration 1: the near set as before (rows +0 / +4 / +8, convert for cascade 2); after the loop the near sub-box packing and, while S+0 == 1, the far cascade 1 packed against far cascade 0 into +12 [1] (827F9880..) | R |
| `8280A8C8` | XBox2GraphicsMan::Clear: mode 0 = 82A7BDE8 (depth 1, stencil 0); mode 1 = the same with the clear depth temporarily f1 | R |
| shadow_hblur_exp_5PS / _3PS | depth from the D24S8 8888 view (dp3 with (1.52e-5, 0.996, 0.0039)), out = ln(sum w_k e^(c d_k)) / c with c = g_CSMExpBias.z (log2 / exp2 with log2 e and ln 2 literals); vblur the same on .x | R (bundle) |
| receivers | shadowAtlasExponential + CSM_Mat_Row*_Exp + g_CSMExpBias + g_ExponentialShadowColour: the environment / park / DMO / character `*_skateparkPS` programs, environmentpark*_defaultPS / _highlight / _ghost, dynamicobject_highlightPS (47 programs); term = sat(exp2(c log2e (stored - (Row2_Exp . p - ExpBias.x / .y)))), colour = lerp(g_ExponentialShadowColour, 1, term); **with ExpBias.z = 0 (cascade_shadowmap) the term is exactly 1** | R (bundle) |

### 9.2 Port (2026-11-07)

- `renderer/shadows.{hpp,cpp}`: `ParkShadowSettings` (the far set + g_CSMExpBias + the world's heights / colours), `fit_park_shadows`
  (827FBDC8 far cascades with S+64 and S+196 / S+200, 827FC4D0's far range near = S+240, far = max(S+244, float(1.05 x top)), 827FB608,
  the rows and the far sub-box packing, the S+204 / S+208 weights), `park_near_type_mask` 0x2F80; the near packing shared
  (`packed_sub_box`, results unchanged). Test `test_park_shadows` (15 checks; rendering_tests 1081).
- `viewer/src/retail_shadows.{hpp,cpp}`: csm_park_edit (near set inherited, far fields, ExpBias), the world collection of the map's stream
  (HOST: the port knows the stream, not the world variant; every variant of a stream resolves the same values in db.big).
- `renderer/src/vk_renderer.cpp` (shadow sections): `fit_park_shadow_frame` (S+0 = `ParkShadowParams::park`), the shadowAtlasExponential
  image (1024 x 512 R16G16_UNORM), 827F82F8's iteration 0 before the near set (`record_shadow_atlas` shared by both: tiles, clear, HOST
  alias), the four exp blur programs (shadow_post programs 5..8 with g_CSMExpBias), far casters = the merged skate.Park objects' map
  triangles (`VisualMapData::park_vertex_first`) and the whole dynamic props buffer (the dropper's DMOs and the live park's pieces / objects
  / held items), each run with its `shadow` technique cull (FRONT, or none for the alpha-test effects: a second caster pipeline); in a park
  world the near tiles 0 / 1 draw only the board / character / actor stream and tile 2 nothing; frame block: Row*_Exp, g_CSMExpBias,
  the three colours (open world: 0 and (0.2, 0.2, 0.2, 1)); map set binding 12. The atlas is cleared while the far set is off.
- `renderer/shaders/map.frag` (ShadowFrame + binding 12), `tools/generate_world_shader.py` (shadowAtlasExponential -> `shadow_atlas_exp`
  through the runtime-atlas fetch, g_CSMExpBias / colours / Row*_Exp -> the frame block instead of bank words 72..83 / zeros),
  `tools/generate_shadow_shader.py` + `shadow_post.frag` (the four exp programs, an `exp_bias` argument), both generated files
  regenerated from the user's bundle (9 shadow programs; world_native.glsl last regenerated with the ghost agent's program in, 32 roundtrips).
- `viewer/src/debug_viewer.cpp`: `park_shadow_world()` (IsSkatePark outside the "cas" location), csm_park_edit's near set in park
  worlds, `FrameParams::park_shadow` (character top = the posed board / character / actor stream), HOST A / B switch
  `SKATE3_PARK_CSM_OFF=1`; `renderer/visual_map.{hpp,cpp}`: `park_vertex_first` (one field). Diagnostics (HOST):
  `SKATE3_PARK_SHADOW_DUMP=<png>` (the exponential atlas's .x, grey = 1 - stored, at `SKATE3_WORLD_SHADOW_DUMP_FRAME`),
  `SKATE3_PARK_FAR_CASTERS=0` (no far casters).
- The receivers' sampler states (round 12, 9.3) replace the port's INFERRED clamp / border choices.

### 9.3 The shadow receivers' sampler states (round 12, R)

The material effects bind renderengine::SamplerState objects per fetch slot in each pass's sampler function (`Device::SetState(SamplerState,
id)` 82A7B4D0 -> Xbox2SetGpuTextureFetchRegister 82A7A228); the objects are made once by the state factory `82CF5A10`
(SamplerState::Initialize 82A78340 with renderengine::SamplerState::Parameters; defaults `82CF59C8`: wrap, point mag / min, mip point,
min mip 13, max aniso 1, black border).

| state | Parameters (82CF5A10) | bound to | label |
| --- | --- | --- | --- |
| 8307E02C | 82CF8044..82CF8098: addressU / V = D3DTADDRESS_BORDER (6), mag / min POINT, mip NONE (2), max aniso 1, **bordercolorWhite = true** | shadowAtlasDepth and shadowWorld: dynamicobject `default` 82CD1098 (ids 0 / 1), character_skin 82CC2070 (ids 0 / 1) and the other character / DMO pass functions (62 references) | R |
| 8307E024 | 82CF7F58..82CF7FBC: BORDER, mag / min LINEAR, mip NONE, **bordercolorWhite = false** | shadowAtlasBlurred: defaultenvironment 82CCC848 (id 0), environmentparkdiffuse 82CD61C8 (id 0) | R |
| 8307E028 | 82CF7FCC..82CF8030: BORDER, LINEAR, mip NONE, **bordercolorWhite = true** | shadowAtlasExponential: environmentparkdiffuse 82CD61C8 (id 2) | R |
| 8307E034 | 82CF810C..82CF8160: D3DTADDRESS_CLAMP (2) | skateparkProjectedLightmap (82CD61C8 id 1) | R |

So a receiver outside the maps: **dynamicobject_defaultPS** has no range test on shadowWorld (listing 46..52: uv = (Row0 . p, Row1 . p)
x (0.5, -0.5) + 0.5, four ±0.5-texel taps compared with Row2 . p): outside the 512 x 512 map every tap reads the white border = depth 1
-> lit (for heights inside the map's range). Its CSM part selects the finest cascade whose |coords| < 0.99 (c247.z), cascade 2 first,
then 1, then 0 (listing 37..45); outside all three the compare value stays c250.w = 0 and the uv c250.z = -1, so all four taps pass:
lit. The park programs' exponential lookup (environmentparkdiffuse 41..53) fades to lit at the far set's edge (sat(-0.83 + max) x
6.666) and, outside both far cascades, compares against 0 (lit). Port: map.frag binding 6 = `shadow_receiver_point` (NEAREST,
CLAMP_TO_BORDER, FLOAT_OPAQUE_WHITE; was clamp-to-edge, INFERRED, which repeated the map's edge casters onto every receiver past it:
the dark open-world DMOs at 80 m), binding 13 = `shadow_exp_sampler` (LINEAR, CLAMP_TO_BORDER, opaque white; was clamp), binding 7
unchanged (LINEAR, transparent-black border: now R except the border alpha). The blur passes keep their point / clamp sampler (TU3's
state for the shadow effect's blur programs not traced).

### 9.4 Verified (hidden runs, `build-parkworld` Release; PNGs in the session scratchpad `csm12/`)

- Starter Full riding, spawn, frame 200 (`sf_static_off.png` = `SKATE3_PARK_CSM_OFF=1` / `sf_static_after.png`, crop
  `sf_static_crop_pair.png`; `nocast.png` = `SKATE3_PARK_FAR_CASTERS=0`): the quarter pipes' sun-lit lower bands and the left one's end
  fall into the other pieces' exponential shadows (gone without far casters), and the sun-away faces take the StartPark world's shadow
  colours ((0.2, 0.2, 0.2) -> (0.072, 0.106, 0.141) / (0.048, 0.088, 0.129): bluer, darker; also without casters); the ground (environment
  programs) is unchanged. `PARK_SHADOW far set ... 19030 dynamic prop / live park triangles, height 0..11.53 (top 10.98), exp_bias
  0.008,0.008,88`; the atlas (`exp_dump.png`): the pieces' tops, soft-edged by the log-space blur.
- Starter Full carve (`pf11/carve.txt`, `--record`, tick 200: `rec_off/` / `rec_on/frame_00200.png`, crop `carve_crop_pair.png`): a soft
  piece shadow across the quarter pipe's end, the back ledge and its rails in the world's shadow colour; the ground, the skater and his
  shadow identical (every difference inside y 83..461).
- Editor state 53 free cam (`ed_off.png` / `ed_on.png`, `ed_stack.png`): piece-on-piece shadows (the fun box's ramp end, the far quarter
  pipe below its deck); catalogue (`edcat_*`): the held preview no longer casts a hard near-cascade shadow onto the ground (TU3 lists
  it in the far set; the port's ground does not read that set, 9.5).
- Open-world DMOs far from the camera (the ghost agent's framing, University picnic table, fixed camera, `SKATE3_DMO_FADE=0`;
  `far/ud60_*` / `far/ud84_*`, strip `far/far_strip.png`): at 84 m the table was dark maroon (clamp: the world-shadow map's edge
  casters) and is now the bright red of the 60 m view; 60 m unchanged (1 px > 8).
- University spawn: against the round-11 build (`r13/viewer.exe`) 1610 px > 8 with the clamp samplers, the same-build repeat 1168 px
  (the skater's pose); with the border samplers 544 px > 8 outside the skater's box (run-to-run speckle).
- `--validation`: 0 messages (Starter Full static / carve, editor free cam and catalogue, University, the far-DMO runs, the final build's
  Starter Full / editor / University). Regressions: (a) the 332 reference lines identical, (b) the first 120 identical; ctest 160 / 160;
  rendering_tests 1081 checks; `private/parks/*.layout` unchanged / restored.

### 9.5 Open

- Caster granularity and culling: the pieces' triangle runs (HOST) for TU3's per-entity AABBs, cascade culls (827FC0E0 / 827FC220) and
  the 827FC4D0 height scan over entity AABBs (here: vertices); the alpha-tested casters' `shadow` pixel shader (drawn solid, as the
  near set's); the CAS / trick-guide override (RenderMan+0x20) is the port's "cas" location only.
- Which receivers read the far set in a park world: the port's park-world environment runs `*_defaultPS` (no exponential set) and its
  characters `*_defaultPS`. TU3 has `*_skateparkPS` variants of both; `82792900` (a PresentationEntity virtual whose class was not
  identified: not in WorldPresEntity's / Optimesh's first 24 vtable slots) picks `skatepark` 0x935F85F9 / `default` by RenderMan+0x34786:
  whether the static world switches is I. If it does, the park's ground receives the pieces' and DMOs' exponential shadows (and loses
  the near cascades' DMO shadows, as here).
- TU3's +128 is freed / recreated when S+0 changes (the port keeps it); the stale-map question of 8.4 applies to it too.
- Round 13 (section 10): the static world's and the characters' `skatepark` programs (they read the far set in a park world), the
  alpha-tested casters' `shadow` pixel program and the GodHand camera's previous matrix are done; the near rule for the held item is
  confirmed (R).

## 10. Park worlds: who reads the far set, the alpha-tested casters, the editor's previous camera (2026-11-07, Claude, round 13)

IDA copy `research/private/tu3/symbols/sk83_tu3-pe-recv13.i64` (a copy of pe-csm12); dumps + `recv.py` (csm.py plus `SHADE_VTOWN`: the
vtable around a slot and its constructors) in `research/private/tu3/symbols/pe-recv13/` (run1..run12). Shader facts from the private
bundle; technique tables from `research/private/tu3/symbols/cull/techs.json`. Labels as above.

### 10.1 TU3

| Address / data | What | Label |
| --- | --- | --- |
| `82349618` | the only data reference to `82792900` is an **.pdata entry** (function start + packed length 0x40005305), not a vtable; the dword scan of the image finds the pointer in one vtable, `82310C70` | R |
| vtable `82310C60` (ctor `82792420`, dtor `827926B8`) | **`Sk8::SkyPresEntity`**: +0x10 = `82792900` = its Update: SetTechnique(RenderMan+0x34786 ? `skatepark` 0x935F85F9 : `default`), +0x200 = device+0x44360 with w = 1 (the camera position: I) and y = the location's sky field 0x2E9AAECD1C29F81F (the port's `skyAnchor`), then vt+44 (SetLocalToWorldMatrix) with identity axes there; +0x48 = `82792810` (vt+72: the `default` technique and the parameter 0x91F7B223 at +0x200) | R |
| `82791CC0` (not an IDA function; made with add_func) | **the Update (vt+0x10) of `WorldPresEntity` (vtable 82310BB0), `WorldPresEntityOptimesh` (82310C08) and `LooseWorldPresEntity` (82310CB8)**: SetTechnique `827A5A78`(this, RenderMan+0x34786 ? `skatepark` : `default`), two tail calls (82791CE4 / 82791CF0) | R |
| SceneRenderView vtable `823120F8` +8 = `827FA7F0` | for every entity of the view with a visible count: vt+48 (cull / LOD against the view), **vt+16 (Update)**, then its key list (vt+28); invisible skinned entities (type & 0x22 == 0x22) get vt+16 too. Called every render tick from `826D7E20` (section 8) | R |
| SkaterPresEntity vtable `82310E18` / ColorizedSkaterPresEntity `82310D28` +0x10 = `827823D8`; CACPresEntity::Update `82793B70` calls it | `nis` 0x1E7BA14D while RenderMan+0x34788, else `ghost_skatepark` / `ghost` while entity +0x786, else **`skatepark` / `default` by RenderMan+0x34786** | R |
| DmoPresentationEntity vtable `823000F8` +0x10 = `8258B370` | the DMOs' (dropper) technique: `ghost_skatepark` / `ghost`, `highlight` / 0xB3962B84, `skatepark` / `default`, all by RenderMan+0x34786 (round 10's 827C1188 is the living-world one) | R |
| `827A6658` (vt+72 of the entities) | `default` and parameter 0x7DDF552B (entity +0x1A0, 4 floats) on every mesh; WorldPresEntity's ctor `82791B00` calls it | R |
| effects (cull/techs.json) | **`skatepark` technique**: advertisement, alphatestdefaultenvironment, baseenvironment(reflective(_simple)), baseterrain, decal2environment, decalenvironment(_simple)(_tileable), decalterrain, defaultenvironment, environmentdiffuse, the four transparent* environment effects; every character effect except the hair ones (cac_*, cacstamp_*, character_skin, defaultcharacter(_light, _ropa); defaulthom's is its `default` PS); dynamicobject / alphatestdynamicobject. **None**: sky, tree, treeanimate, water, flowingwater(alpha), wateralpha, ocean, proxyworld, the park pieces' environmentpark* effects, the hair effects | R |
| a generated SetTechnique, e.g. sky `82CE84D0`, defaultenvironment `82CCD108` | (vt+8 = SetPass) a technique key the effect does not have returns without touching the pass: the previous pass state stays (the sky / trees / water keep their `default` programs in a park world) | R (code); the effect's vt+4 storing the key: I |
| bundle | `*_skateparkPS` of the environment effects = the `default` program + shadowAtlasExponential (fetch 2), CSM_Mat_Row*_Exp, g_CSMExpBias, g_ExponentialShadowColour and **g_DynamicShadowColour** (defaultenvironment_skateparkPS 50..51 and 79..87: light^2 = min(4-tap lightmap^2, lerp(g_ExponentialShadowColour, 1, exp term), lerp(g_DynamicShadowColour, 1, near CSM term)); the `default` program has the literal (0.05, 0.09, 0.13) instead); the characters' `*_skateparkPS` drop shadowWorld / WorldShadow_MatRow and add the projected lightmap (fetch 1, g_skateparkProjectedTransform[0..1] applied to the world position, 80..82), the far set and g_SelfShadowColour, with their own register layout | R |
| `82CCC910` (defaultenvironment `skatepark` samplers), `82CC2148` (character_skin `skatepark`) | id 2 (shadowAtlasExponential) = **8307E028** (linear, BORDER, white border), id 0 = 8307E024 (env) / 8307E02C (characters), the characters' id 1 (skateparkProjectedLightmap) = 8307E034 (CLAMP) | R |
| `shadow` technique of environmentparkalphatest (`82CD3D08`) / alphatestdynamicobject (`82CAB738`) | depth 8307DDAC, blend **8307DE88** (colour writes off), raster 830782E4 (raw 4: none), VS 83084A60 / 8308472C = `*_simpleVS` (oPos = part matrix x g_matVP, o0.xy = uv0), PS 83084A68 / 83084738 = `*_shadowPS`: `tfetch2D r0._w__, r0.xy, tf3 (i_diffuse)`, `subsc r0.x, -c255.x, -r0.y`, `kill_gt c255.y, r0.x` with c255.x = 0x3DF5C28F: **killed where diffuse alpha < 0.12**; samplers `82CF15E0`: fetch 3 = **8307E020** (82CF5A10 82CF7EDC..82CF7F48: addressU / V / W 0 = WRAP, mag / min 4, mip 1 = LINEAR, max anisotropy 4, +0x3C = 3; 4 = anisotropic by the Xbox 360 D3DTEXF enum: I) | R |
| `827FC4D0` near rule (round 12) and the held item | a park world's near cascades take only entities with a type bit in 0x2F80; the editor's held item is the piece's own `TerrianPresEntity` (82869560, type 0x42; the catalogue's held item is a temporary item made by the provider, 82889A98 releases it) or the DMO's `cPresDynamicObject` (827BC4C8 / 827C3C48, 0x42): no bit of 0x2F80, so it casts only into the far set, which the ground now reads | R |
| `8288DF10` (the GodHand render hand-off, from Presentation::Update `8279E350`, once per render tick from `826D7E20`) | while the mailbox +40 is set: CameraPresentation::SetICEMatrix(mailbox camera +48..+96); entering sets CameraPresentation **+0xF52 = 1 and +0xF53 = 1**, leaving +0xF52 = 0 | R |
| `82530C68` SetICEMatrix | +0xF53 set: clear it, +0xFA0 = +0x1040 = the new matrix; else **+0xFA0 = +0xF60 (the previous call's matrix)**, +0x1040 = that too; then +0xF60 = +0x1000 = the new matrix | R |
| `827E1E30` GetMatrixPrevious / `827A0C70` GetMatrix | +0xF52 set: previous = **+0xFA0**, current = +0xF60 (GetMatrix checks the ghost camera and the ICE flag first): the editor's motion blur compares the GodHand camera with the one handed over one render tick earlier, reset to itself on the entry | R |
| CameraFrame +0x40 (mMatrixPrevious) of the gameplay cameras | BasicCamera vt+32 `828E0490` copies only a 64-byte matrix to +0x20; the writer inside the Iris camera instances is still NOT FOUND | NOT FOUND |

Consequences. In a park world (riding and the editor) the static ground and walls, the sky's effect aside, draw with their
`skatepark` programs: the pieces' and DMOs' exponential shadows (the far set) land on the ground in the world's exponential shadow
colour, and the near cascades' darkening uses the world's g_DynamicShadowColour. The skater / CAS characters read the park's projected
lightmap and the far set. The held item's ground shadow in state 53 is the far set's soft one (never a near-cascade one).

### 10.2 Port (2026-11-07)

- `tools/generate_world_shader.py`: `SKATEPARK_ENVIRONMENT` adds the ten environment `*_skateparkPS` of the effects the port's world
  draws natively (defaultenvironment, baseenvironment, decalenvironment (+ _tileable, _simple, _simple_tileable),
  alphatestdefaultenvironment, baseenvironmentreflective (+ _simple), environmentdiffuse); shadowAtlasExponential -> `shadow_atlas_exp`
  with `shadow_exp_sampler` (8307E028); the far set's constants and g_DynamicShadowColour from the frame block (as the park programs).
  `src/generated/world_native.glsl` regenerated from the user's bundle: 42 roundtrips, the 32 earlier programs byte-identical, only
  additions (the ten bodies, their dispatch cases).
- `tools/generate_character_shader.py`: `SKATEPARK_EFFECTS` / `PARK_CONSTANTS`; for every translated effect with a `skatepark`
  technique its `*_skateparkPS` (ten of the twelve: not the hair) with `adapt(.., bank_meta=)`: each shared float input is read from the
  material bank at the `default` program's register of the same name (HOST adapter: the banks keep the `default` layout, no value
  changes), the park inputs from the frame (`s3_frame.exp_*`, `self_shadow_colour`, `park_projected[0..1]`), shadowAtlasExponential ->
  `shadow_atlas_exp` / `shadow_exp_sampler`, skateparkProjectedLightmap -> `textures[s3_frame.park_flags.y]` / `samplers[1]` (clamp,
  8307E034) through a V-flip bridge (`s3_projected_grad` / `_lod`, the texture is stored row-flipped like the world's; the roundtrip check
  reverses it). Dispatch: `s3_native_character_program(program, ..)`, `s3_native_character_skatepark(default id)`. Regenerated with the
  round-11 arguments: 22 programs, the 12 earlier byte-identical; banks, sidecar and `private/character-native-programs.json` untouched.
  Test: `tools/test_generate_character_shader.py` `test_skatepark_program_reads_the_default_bank`.
- `viewer/src/retail_world.cpp`: every static world material gets bank word 26 = 2 and word 27 = its effect's `skatepark` program (0
  without one); the park world's projected lightmap is pushed whenever the world has one (also without park / DMO materials) and returned
  in `RetailWorldLighting::projected_texture` / `projected_rows`; log `NATIVE_WORLD skatepark: N static world materials ...`.
- `renderer/shaders/map.frag`: word 27 for a word-26-2 material while `park_flags.x` (RenderMan+0x34786); the characters run
  `s3_native_character_skatepark(word 7)` while `park_flags.x`; ShadowFrame `park_projected[2]`, `park_flags.y` = the projected texture.
  `vk_renderer.hpp` `ParkShadowParams::projected_texture` / `projected_rows`, `vk_renderer.cpp` `write_shadow_uniform`, `debug_viewer.cpp`
  (from the world lighting).
- Alpha-tested casters: `renderer/shaders/shadow_caster_alpha.vert` / `.frag` (the simpleVS math; kill `0 > alpha - 0.12`),
  `vk_renderer.cpp` `shadow_alpha_caster_pipeline()` (map layout, no culling, 8307DDAC's depth / stencil; one per map layout) and
  `draw_caster_run` for every run without back-face culling: the far set (park objects + dynamic props) and, in an open world, the
  near set's dropper props (now in their technique's runs: FRONT or the alpha pass, was one FRONT draw). HOST: the sampler is the map's
  base sampler (repeat, trilinear, aniso 8) for TU3's 8307E020 (wrap, aniso 4, linear mip); runs = the effects that do not cull (the
  park / DMO alpha-test effects). HOST A / B: `SKATE3_SHADOW_ALPHA_SOLID=1`; the `PARK_SHADOW` log line counts the alpha-tested triangles.
  `renderer/CMakeLists.txt`: the two shaders (one line).
- Motion blur (`vk_renderer.cpp` `write_park_post_uniform`): the previous-drawn-frame fallback is SetICEMatrix's rule for the GodHand
  camera (R); on the frame the host's tick camera stops being drawn (the editor's entry) the previous is the current one (+0xF53).

### 10.3 Verified (hidden runs, `build-parkworld` Release; PNGs in the session scratchpad `recv13/`; before = the round-12 build)

- Logs: `NATIVE_WORLD skatepark: 55 static world materials` (Starter Full; MegaPark 66), `NATIVE_PARK projected lightmap for characters:
  texture 865`.
- Editor state 53 free cam (`ed_before.png` / `ed_after1.png`, pair `ed1_pair.png`, diff `ed1_diff.png`; 24,324 px > 8): the fun box's
  and the quarter pipes' soft shadows now lie on the hall's ground (before: the ground read no far set); the pieces themselves unchanged.
  Catalogue (`edcat_*`): the same. `ed_after2` = `ed_after1` (0 px: the character / alpha-pass changes do not touch that view).
- Starter Full riding with a live picnic table 4 m ahead (`--dropper-live-test PicnicTable,4,25`; `dmo_PicnicTable_before.png` /
  `_alpha.png`, crop pair `table_ab_pair.png`): before, the table stands without a ground shadow (a DMO casts only into the far set in a
  park world); now its soft shadow lies on the ground.
- Riding at the spawn (`sf_before` / `sf_after2`, crop `sf2arm_pair.png`) and the carve (`--record`, tick 200, `rec_before` /
  `rec_after2`, crop `carve2sk_pair.png`): the skater through `*_skateparkPS` is a little darker / cooler in his shadowed parts (torso
  box mean (146.6, 127.6, 116.6) -> (143.0, 124.0, 112.7)), the shirt's dark speckles gone; the ground strip under the back ramps takes
  its shadow; the rest within run-to-run noise.
- Alpha-tested casters: DownTownSkatePark full (`dist_downtownpark_full`: `PARK_SHADOW ... 2288 alpha-tested`; Starter Full, Industrial
  and MegaPark full have none): the exponential atlas with the `shadow` pixel program vs `SKATE3_SHADOW_ALPHA_SOLID=1`
  (`dt_atlas_alpha.png` / `dt_atlas_solid.png`, crop `dtatlas_crop_pair.png`): 1,408 texels change, the planter trees' canopy outlines;
  in the editor view (`dted_crop_pair.png`) 255 px of the trees' ground shadows. No validation message from the pass.
- University spawn (`uni_before` / `uni_after2`): 3,500 px > 8, the skater's pose edges and speckle (the open world draws `default`).
- `--validation`: every after2 run logs 2 messages, both "VERTEX Output Location 2 (uint) without a fragment input" at pipeline creation
  (startup and the APT re-upload): a ribbon / UI pipeline of the parallel ribbon work in the tree (ribbon.vert's `texture_id`), not
  this change (the after1 build, without that work, had 0; the alpha-caster pipeline has no location 2).
- Regressions: (a) the 332 reference lines identical (one more at-rest line at the end), (b) the first 120 identical; ctest 160 / 160;
  `tools/test_generate_character_shader.py` 3 / 3; `private/parks/*.layout` unchanged / restored.
- Pipeline compile: the first run of a new map.frag compiles cold. Earlier rounds' cold compiles took 31..51 s; with the ten world
  programs 73.5 s (after1); with the ten character programs as well 312 s (after2, measured while an MSBuild and ctest -j 4 ran: not
  representative, but the uber-shader is much bigger: map.frag SPIR-V 11.5 -> 14.7 MB exe). Warm (the app's pipeline cache): 3.6 s.

### 10.4 Open

- The gameplay cameras' CameraFrame mMatrixPrevious writer (NOT FOUND, round 12); the GodHand camera's is R (10.1).
- The alpha-tested casters' sampler (TU3 8307E020: wrap, aniso 4, linear mip; the port: the map's base sampler, aniso 8: HOST) and the
  runs (the effects that do not cull = the park / DMO alpha-test effects: the far set's runs are the merged objects' and props'
  materials, HOST blocks as in 9.5).
- The sky's SetTechnique(`skatepark`) on an effect without one keeps the `default` pass (R in the SetPass code); that the effect's vt+4
  only stores the key is I.
- Cold pipeline compile time of the larger map.frag (10.3): DONE 2026-11-07, map.frag is built as a world and a character variant and the
  pipelines compile in parallel (docs/rendering/WORLD_MATERIALS.md "Map shader variants": 261 s -> 20 s cold).

