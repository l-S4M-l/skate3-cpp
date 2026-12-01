# UV scroll: the University stadium ticker (scrollincandescent)

2026-11-11, branch `ticker` (merged into main as a083058, 2026-11-12). The user's screenshot: the yellow-on-black "PORT CARVERTON LAND SHARKS" band round the stadium
next to Linage Hall (University) was static in the port. In TU3 it scrolls. Labels: RECOVERED (read in TU3 code / retail
data), INFERRED, HOST (port-side bridge), PROVISIONAL. Game: Skate 3 Xbox 360 TU3; image `private/menu/tu3-mapped.bin`
(base 0x82000000); IDA work copy `research/private/tu3/symbols/sk83_tu3-ticker.i64` (copied from `sk83_tu3-copy.i64`; scripts
`ticker_dump.py`, `ticker_scan.py`, `ticker_range.py`; outputs `research/private/tu3/symbols/ticker/r1..r6`). The usual
base-XEX / TU3 identity and signature warning applies (PROJECT_MEMORY.md).

## 1. It is a material, not marquee.big

- RECOVERED (data): the band's meshes use the Attribulator material `incandescent.backlituvscroll`, whose `effect` is
  `scrollincandescent` (docs/rendering/ATTRIBULATOR_MATERIALS.md table; the port's `assets::resolve_material` from db.big at run
  time). The meshes' RX2 material tables carry the floats `uAnimationSpeed` / `vAnimationSpeed` (w1 = 0x20000; University:
  0.25 / 0.0, see 5).
- `content/marquee.big` is not involved: it holds the marquee (pro / AI skater) character recipes and their models / textures
  (research/LIVING_WORLD.md, research/FREEPLAY_SYSTEMS_CATALOG.md). "Marquee" in TU3 means those characters.
- Why it was static: the port's native world path has no `scrollincandescent` program (tools/generate_world_shader.py
  PROGRAMS), so the material is drawn by map.frag's diagnostic path with the stored UVs; nothing applied the vertex shader's
  scroll.

## 2. The vertex program (RECOVERED, shaders_final.big)

`skate3_xenos_translate <data> scrollincandescent_defaultVS --disasm` (69 ucode dwords; constants c0..c3 g_matVP, c4 g_vViewPos,
c5 g_FogK1, c6 g_FogColour, c7 i_uAnimationSpeed, c8 i_vAnimationSpeed, c9 g_fAnimationTime):

```
 3  vfetch_full r2.xyz1   position          4  vfetch_full r0._xy_  uv0         5  vfetch_full r1.__xy  uv1
10  mul  r1.x___, c9.xxxx, c7.xxxx         g_fAnimationTime.x * i_uAnimationSpeed.x
11  maxs r0._, c9.xx                        (scalar: g_fAnimationTime.x)
12  muls_prev r1._y__, c8.x                 * i_vAnimationSpeed.x
13  add  r1.xy__, r1.xyyy, r0.yzzz          + uv0
14  max  o0, r1, r1                         o0 = (uv0 + t * (su, sv), uv1)
15..21  fog (o1)
```

So o0.xy = uv0 + g_fAnimationTime.x * (i_uAnimationSpeed.x, i_vAnimationSpeed.x): a product then a sum, no fused op.
`scrollincandescent_defaultPS` has the same translated listing as `baseincandescent_defaultPS` (48 ucode dwords each; the ucode
hashes differ, e1df4f6959d7aabc / 83e9a66e6b864e2c; squared diffuse x m_params.y, fog, g_envattributes[2] tone, sqrt): the
difference between the two effects is the VS scroll.

## 3. The speeds: per instance (RECOVERED)

- The effect's generated instance code: SetParameter at 0x82CE4EF8 compares the parameter hash with FNV-1 0x9E32E162
  (`i_vAnimationSpeed`) and 0xD9C283E5 (`i_uAnimationSpeed`) and stores the supplied pointer at instance +8 / +4, or, for a null
  pointer, the zero vector at 0x8307DF80 (16 bytes of 0.0). The bind 0x82CE4E60 XMemCpys +4 to the VS constant block +0x7F0 (c7)
  and +8 to +0x800 (c8). The matching effect bind 0x82CE4D68 copies the effect's +0x3C (the `g_fAnimationTime` device parameter,
  bound by the device-parameter switch at 0x82CF565C -> +0x3C) to +0x810 (c9), +0x40 / +0x44 to c6 / c5, +0x84 to c4 and +0x68 to
  c0..c3. The constructor 0x82CE4FB0 names the instance `scrollincandescent_instance` / `scrollincandescent_effect`.
- INFERRED: the instance's values are the mesh material's own floats `uAnimationSpeed` / `vAnimationSpeed` (the `i_` prefix of
  instance inputs, as `detailNormalUVScale` -> `i_detailNormalUVScale`). A mesh without them scrolls at 0 (the zero default).

## 4. The time: g_fAnimationTime (RECOVERED)

- Device parameter 0xE5A76988 (FNV-1 of `g_fAnimationTime`), registered by the graphics manager init sub_826DD6B8 (0x826DD818)
  at XBox2GraphicsMan (dword_83083C60) + 0x443D0, one vector.
- Its only writer: `Sk8::WorldPresentation::Update(float)` 0x82791628 (called from the presentation update sub_8279E350, from
  `GameModule::Render` 0x826D7E20). Listing 0x827916E4..0x82791850:
  - Outside an NIS: the presentation's data-system clock (Presentation+0x70 = the IDataSysClient, ctor 0x8279C9A8; vtable +0x10
    then +4 fill {int frame, float fraction}). d = float(frame) - mPrevFrame (+0x50). If d >= 15.0 (0x820BD16C) or d <= -15.0
    (0x822F9480) then dT = 0.0 (0x82165A10); else dT = |((fraction - mPrevDelta (+0x54)) + d) * 0.016666668 (0x820849C8)| (fsubs,
    fadds, fmuls, fsel). In an NIS: dT = the ScenePlayer's SetTimeElapsed(GetTimeDelta()).
  - g_fAnimationTime.x += dT (lvx128 / vspltw128 / vaddfp128 / stvx128; IDA prints the VMX128 operands v95 / v93 where the
    encoding is v63 / v61, the known extended-register misprint), with no wrap; .y = the float of the world collection
    (this+0x1D4) field 0xA5EBB314832D0BBB (Attrib's null 0.0 at 0x830D0850 when absent); .z / .w untouched.
  - `cPCAWaterAnimationData::Update(&mPCAData, dT)` (0x82791824) with the same dT; then mPrevFrame / mPrevDelta = this pair.
- INFERRED: the {frame, fraction} pair is the data system's time controller's 60 Hz sim frame and interpolation fraction (the 1/60
  scale, the 15-frame jump cut; IDataSysClient's controllers include SceneLiteReplayTimeController, whose replay frame is scene
  time x 60, research/REPLAY_EDITOR.md). So the time advances with game time and stops while the game is held.
- Other readers: the water programs (.x) and, not ported yet, `treeanimate_defaultVS` / `vertexanimate_defaultVS` (both declare
  g_fAnimationTime; the port runs treeanimate at a frozen time 0).

## 5. Port

| Piece | Where | Label |
| --- | --- | --- |
| Speeds into bank words 28 / 29 for every `scrollincandescent` material (missing value = 0, TU3's default); `SkateMaterial::uv_scroll_params` = the bank; log `UV_SCROLL ...` with the speeds, material count and the geometry's bounds | viewer/src/retail_world.cpp | RECOVERED values, HOST storage |
| `visual_material_flags::uv_scroll` (bit 11), reserved[1] = the bank; the pixel path is unchanged (diagnostic shading) | renderer/src/visual_map.cpp, visual_map.hpp | HOST |
| The VS scroll: uv = (u + t su, v - t sv), t = the frame block's g_fAnimationTime.x (`water_time`, offset 336, asserted); the v term is subtracted because the port's uv is TU3's (u, 1 - v) | renderer/shaders/map.vert; vk_renderer.cpp (binding 10 visible to the vertex stage) | RECOVERED equation, HOST bridge |
| g_fAnimationTime stepped as 0x82791628 (`render::world_presentation_step`, renderer/include/skate3/render/animation_time.hpp) from the host's presentation clock (`DebugViewer::set_presentation_clock(frame, fraction)`; deck viewer: completed 60 Hz ticks + the drawn poses' alpha); the PCA water frames take the same dT; `SKATE3_ANIM_TIME_TRACE=1` prints `ANIM_TIME` per frame | viewer/src/debug_viewer.cpp, tools/deck_viewer/main.cpp | RECOVERED rule, INFERRED clock source |

HOST / not ported: the NIS branch (ScenePlayer time); g_fAnimationTime.y (field 0xA5EBB314832D0BBB; no port program reads it);
a host that never sets the clock keeps the old real-time step; the first clock pair only sets the baseline. The incandescent
pixel programs stay on the diagnostic path. skate.Park objects with a scroll material (park_models.cpp classifies the family) are
not wired.

## 6. Checks (2026-11-11)

University from the retail `content/worldDIST_University.big` (no converted map), build `.TESTING BUILDS\builds\ticker`, every run
`--hidden --mute-audio --no-controller --no-character`, a scratch profile, Easy. The runs used the branch build from just before the
step was moved into `render::world_presentation_step` (same arithmetic, now unit-tested); ctest 168/168 (-j 1) on the final build.

- Load log: `UV_SCROLL incandescent.backlituvscroll (effect scrollincandescent) uAnimationSpeed 0.25 vAnimationSpeed 0`;
  `UV_SCROLL materials=5 vertices=188 bounds 365.042,86.724,-154.505 .. 465.183,90,35.753` (the ring round Hartley Stadium; all five
  materials have the same speeds).
- Fixed camera `--fixed-camera 325,91,-70 366,88,-60` (west of the stadium, the band face-on), `--script-input` of an idle 300-tick
  script with `--record`: one tick per frame, one PNG per tick, `SKATE3_ANIM_TIME_TRACE=1`: every recorded frame steps
  0.0166667, so `frame_k` shows g_fAnimationTime = 0.1 + k / 60.
  - The text moves right to left (new letters enter on the right) and reads correctly: sheet
    `research/private/ticker-2026-11-11/band_sheet.png` (frames 60, 75, 90, 105, 120 and 299), full frames `frame_00060.png` /
    `frame_00120.png` there (60 ticks = 1 s apart: a quarter of the texture).
  - Period: the band left and right of the "PCU Tour" marker against frame 30: offsets 1, 15, 30, 60, 90, 120, 180, 239 and 241
    ticks differ (mean 4.7 .. 10.6 levels, 4000 .. 9500 px over 8 levels), 240 ticks (4.0 s = 1 / 0.25) matches: 0 px over 8
    levels, at most 2 levels anywhere on the band (the float sum of 240 steps is 4.000007). The scene below (no scroll material)
    is identical frame to frame (0 px over 240 ticks from frame 50).
- Live play (no `--record`, `--frames 400 --menu-input "200:pause,300:back"`): the clock advances 2 ticks per hidden ~30 fps frame
  (101 -> 302 over 100 frames, 3.38 s of g_fAnimationTime), holds at tick 403 while paused (60 frames, steps 0) and resumes after
  `back`. Every run SHUTDOWN clean, validation_messages=0.
- Unit tests (rendering_scene): `test_uv_scroll_material`, `test_world_presentation_step` (the 1/60 step, the fraction, the
  15-frame cut both ways, the fsel abs, a held clock, the frame word's float rounding).

Not checked: against retail footage (none of the stadium was looked up); the NIS branch; DLC worlds or skate.Park objects with
a scroll material (none searched); a visible window (hidden frames are identical).

## 7. Follow-ups

- `treeanimate_defaultVS` / `vertexanimate_defaultVS` read g_fAnimationTime too. treeanimate is ported (branch `tree-animate`, merged with this one)
  (research/TREE_ANIMATION.md, which also reads g_fAnimationTime.y from db.big); vertexanimate is not.
- The incandescent pixel programs (`baseincandescent_defaultPS` = `scrollincandescent_defaultPS` listing) could join
  tools/generate_world_shader.py (layout: o0 = uv / uv1, o1 = fog, as proxyworld's layout 5) so the band is shaded by TU3's
  equation instead of the diagnostic path.
