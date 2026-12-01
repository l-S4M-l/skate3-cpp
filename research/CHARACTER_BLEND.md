# Character blend states: the Create-A-Skater glasses (`cac_alpha`) — 2026-11-17

Game: Skate 3 Xbox 360 TU3 (`sk83_tu3.xex`; the base-XEX/TU3 identity/signature warning still applies). Evidence from a private
copy of the partial-symbol IDA database (`research/private/tu3/symbols/sk83_tu3-bugstuff.i64`, dumps in
`research/private/tu3/symbols/bugstuff/blend1`) and the per-effect pass table of `research/CULLING.md`
(`research/private/tu3/symbols/cull/techs.json`).

User report (2026-11-17): "glasses rendering is completly off". Edit Skater > Merchandise > Accessories > Glasses: the port drew
the lenses solid and glowing white over the eyes; the retail thumbnails show tinted lenses the eyes show through.

## 1. What a Glasses part is (RECOVERED, game data)

`SKATE3_CAS_TRACE=1` (tools/deck_viewer/cas_live_skater.hpp) prints each built part's model, material and the RX2's
`character.<variant>` strings. Every Glasses part checked is ONE mesh with ONE material:

- RX2 variant `character.alpha` -> VLT `material_character.alpha` -> effect `cac_alpha` (program `cac_alpha_defaultPS`, already
  translated in `src/generated/character_native.glsl`);
- cas_db `<mat type="cac_alpha">` with textures `diffuse` (RGB + an A gloss-like channel), `normal`, `alpha`;
- the `alpha` map (DXT1, grey in RGB): 255 on the frame, ~0.55-0.73 on the lenses. The program's output alpha carries it.

## 2. TU3's state for `cac_alpha` (RECOVERED)

The effect's generated SetTechnique gives pass 0 of `default`: depth state **8307DDAC**, blend state **8307DE98**, rasterizer
830782E0 (cull back). 8307DE98 is used by `cac_alpha` alone; every other character effect (cac_cloth, cac_face, cacstamp_*,
defaultcharacter...) uses blend 8307DE80; hair (passes 0 / 1) and vehicle_glass use 8307DEA0.

`Sk8ProgramStateFactory` 82CF5A10 builds them with `renderengine::BlendState::Initialize` from a Parameters block it resets
(sub_82CF58E0) before each state. The decompiler types that block as a DepthStencil Parameters, so the field names are wrong:
the word it calls `zfunc` is the Xenos RB_BLENDCONTROL word, the byte it calls HIBYTE(`stencilwritemask`) is the blend enable,
and sub_827E0260(p, 0, r, g, b, a) is the colour write mask.

| state | enable | RB_BLENDCONTROL | colour | alpha | write mask | users |
|---|---|---|---|---|---|---|
| 8307DE80 | 0 | default | — | — | RGBA | cloth, face, defaultcharacter, ... |
| 8307DE98 | 1 | 0x07060706 (alpha comb kept) | SRC_ALPHA (6) ADD INV_SRC_ALPHA (7) | SRC_ALPHA / INV_SRC_ALPHA | RGBA (default) | **cac_alpha** |
| 8307DEA0 | 1 | 0x07060706 | SRC_ALPHA ADD INV_SRC_ALPHA | SRC_ALPHA / INV_SRC_ALPHA | sub_827E0260(0,1,1,1,0) | hair p0 / p1, vehicle_glass |
| 8307DEA4 | 1 | 0x01000100 | ZERO / ONE | ZERO / ONE | none | hair p2 (depth only) |

Depth states (same factory): 8307DDAC = z test LESSEQUAL, **z write on**, stencil REPLACE 255 (cac_alpha, cloth, face,
defaultcharacter); 8307DDD8 = z test, **z write off** (hair, vehicle_glass).

So TU3 draws the glasses alpha-blended with the alpha map, writing depth, back faces culled.

## 3. What the port did, and the fix

- The old pipeline's rule (`glb_to_skater` alphaMode MASK, kept by `CasLiveSkater::build` / `marquee_skater.hpp`): a part whose
  material binds an `alpha` map is alpha-tested at 0.5 and drawn opaque. The lenses (alpha >= 0.55) were drawn solid; the
  translated program's lens colour (bright, glossy) covered the eyes.
- Fix (`assets/src/skater_model.cpp` `attach_material_maps`, where every native skater gets its banks: the Edit Skater set, the
  saved skater, pros, teammates): a material whose bank word 7 is `program_id("cac_alpha_defaultPS")` = 3829058586 gets
  alpha_mode 2 (the character blend pipeline, SrcAlpha / InvSrcAlpha, back faces dropped in map.frag by culls_back) and
  `blend_depth_write`. No cached skater needs a rebuild.
- Depth write: `visual_material_flags::blend_depth_write` puts those triangles at the start of the actor blend range
  (`VisualMapData::actor_blend_depth_count`); the renderer draws them with `char_blend_depth_pipeline` (the char blend with
  depth write), then the other actor blends (vehicle glass: no write, as 8307DDD8). Without it the hair, drawn after the blends,
  painted over the glasses' arms.

## 4. Checked / not checked

- Hidden CAS run (Edit Skater from My Career > Team, `--menu-input "150:select|150:down,200:select,240:down,...(9 downs, 12
  frames apart),368:select,428:select,480:right"`): before / after crops show the lenses see-through with the eyes visible
  (session scratchpad `runs/cas6/before_after.png`).
- The lens tint is a little lighter than the Edit Skater thumbnails (studio renders); the character lighting inputs are still
  PROVISIONAL (docs/rendering/NATIVE_CHARACTER.md). Not compared with retail gameplay footage of glasses (none in the DRK clips
  close enough).
- TU3 sorts its transparent draws by key; the port keeps mesh order inside the actor blend range (one glasses part per skater).
