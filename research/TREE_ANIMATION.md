# Tree animation: treeanimate_defaultVS

2026-11-11, branch `tree-animate` (merged into main as a083058, 2026-11-12; built on `ticker`, which ported g_fAnimationTime: research/UV_SCROLL_TICKER.md). The port drew the
world's `animated.tree` foliage at a frozen animation time 0. Labels: RECOVERED (read in TU3 code / retail data), INFERRED, HOST.
TU3 image `private/menu/tu3-mapped.bin`; IDA work copy `research/private/tu3/symbols/sk83_tu3-ticker.i64` (outputs
`research/private/tu3/symbols/ticker/r7`, `r8`); shader listings from `skate3_xenos_translate <data> <program> --disasm`
(shaders_final.big). The base-XEX / TU3 identity warning applies (PROJECT_MEMORY.md).

## 1. Which materials (RECOVERED, data)

- db.big `material_animated` collections (collections.jsonl): key CC8734BAB1D5BFB0 and C3BE5CD7BC53C2FF have `effect` =
  `treeanimate`, m_params = (0, 1, 0, 0.025), (10, 10, 10, 0.025), (1, 2, 4, 0.025); D7EDBD362D7D2152 (the parent) and
  3276FEFA5747098C have `effect` = `vertexanimate` (m_params (0, 1, 0, 0.1), (10, 9, 5, 0.1), (1, 6, 5, 0.2) for the latter).
- University: 148 meshes use `animated.tree` (the port's `TREE_ANIMATION materials=148`); no mesh uses a vertexanimate material
  (`SKATE3_DECL_DUMP=animated.` lists only animated.tree).
- `treeanimate` has only `treeanimate_defaultVS/PS` and `treeanimate_heatmapPS` in shaders_final.big: no shadow program, so the
  tree's shadow passes draw with other (still) programs. The port's shadow casters stay still too.

## 2. The vertex program (RECOVERED, treeanimate_defaultVS, 114 ucode dwords)

Constants: c0..c3 g_matVP, c4 g_vViewPos, c5 / c6 fog, c7 g_fAnimationTime, c8..c10 m_params[0..2], c254 = (-pi, 2pi, 0, 0),
c255 = (-0.5, 0.5, 1, 1/2pi). Fetches (run-time placeholders: formats from the mesh's declaration): r0._xyz position, r2.xy
TEXCOORD0, r3 TEXCOORD1 (all four components).

```
 7  r1.xy = r3.zw + -0.5 ;  s = r3.z + r3.w
 8  r2.zw = |r3.xy|      ;  r1.z = -1 - (-s)               (weights w = TEXCOORD1.zw; r1 = (w.x - .5, w.y - .5, w.x + w.y - 1))
 9  r3.xyz = -r1 + t                                        (t = g_fAnimationTime.x)
10  r4 = r1.xyzz * m2                                       (r4.w = r1.z * m2.w)
11  r3.xyz = r3 * m1.xyz + r4.xyz
12  r3.xyz = r3 * 1/2pi + 0.5 ;  13 frc
14  r3.xyz = r3.xzy * 2pi + -pi                             (angles: x <- comp x, y <- comp z, z <- comp y)
15  amp_y = r1.y * m1.w ; sin(r3.y)   16 dz = r4.w * sin    17 dy = amp_y * sin(r3.z) ; amp_x = m0.w * r1.x
19  dx = amp_x * sin(r3.x)
20  position' = position + (dx, dy, dz)                      21..24 oPos
27  o2.xy = -(dx, dz) * g_fAnimationTime.y + uv              28 o0 = (uv, |TEXCOORD1.xy|)   o1 fog
```

`treeanimate_defaultPS` samples i_noise at o2.xy, i_diffuse at o0.xy and i_lightmap at o0.zw: the sway moves the leaves and drags
the noise (light) pattern with them. With University's m_params the leaves flutter at 10 rad/s (period 2 pi / 10 s = 37.7 ticks),
amplitude 0.025 x the weight offset (x and y at most 1.25 cm, z, from the summed weights, at most 2.5 cm).

## 3. The vertex weights (RECOVERED, data)

`SKATE3_DECL_DUMP=animated.` (HOST diagnostic in assets/src/world_district.cpp): every University animated.tree mesh has one
declaration, stride 24: position float32 x3 (fmt 57) @0, TEXCOORD0 float16 x2 (31) @12, TEXCOORD1 16_16_16_16 signed normalized
(26) @16. x / y are the lightmap uv the port already read (abs), z / w the weights (e.g. 0x3F46 / 0x4074 = 0.494 / 0.504; the
mesh nearest the spawn spans 0..1). The loader read them as the lightmap's shorts (int16 / 32767.0; INFERRED: the vfetch's signed
normalization mode is in the run-time patch, not the placeholder) and, before this branch, dropped z / w.

## 4. g_fAnimationTime.y (RECOVERED)

`Sk8::WorldPresentation::WorldPresentation` 0x82790FA0: 0x82791074..0x8279108C build `Attrib::Gen::rendering` at this+0x1D4 from
the collection key 0xCC8734BAB1D5BFB0; `Update` 0x82791628 copies its field 0xA5EBB314832D0BBB into g_fAnimationTime.y each frame
(0x830D0850's 0.0 when absent). db.big: the only collection with that field is `rendering` / `tree` (key CC8734BAB1D5BFB0), 1.0.
So in TU3 the noise uv moves by the full sway. The port read it as 0 before (the ticker branch left .y = 0).

## 5. Port

| Piece | Where | Label |
| --- | --- | --- |
| animated.* meshes with a signed normalized short4 TEXCOORD1: z / w into the vertices' decal_uv; `SkateMaterial::host_animation_weights` | assets/src/world_district.cpp | RECOVERED data, HOST carrier |
| treeanimate materials with the weights: m_params[1..2] in bank words 48 / 52 (row 0 is words 0..3), `SkateMaterial::tree_animation`; log `TREE_ANIMATION` (counts, the m_params, the mesh nearest the spawn) | viewer/src/retail_world.cpp | RECOVERED values |
| g_fAnimationTime.y = rendering / tree 0xA5EBB314832D0BBB from db.big at run time (`RetailWorldLighting::animation_time_y` -> the frame block's water_time.y) | viewer/src/retail_world.cpp, viewer/src/debug_viewer.cpp | RECOVERED |
| `visual_material_flags::tree_animate` (bit 12, only with the material's native bank) | renderer visual_map | HOST |
| The sway in map.vert (the listing above, separate multiplies / adds, `precise`); world_position = the moved position; o2 to map.frag (location 12) as the treeanimate program's inputs[2]; the frozen bridge stays for trees without the inputs | renderer/shaders/map.vert, map.frag | RECOVERED equation, HOST bridge (TU3's v = 1 - the port's uv.y) |

Not ported: vertexanimate_defaultVS (no University mesh; its fetch order differs: r0.zxyw, phase m2 added rather than multiplied);
fog (off for every world program); the converted-package path (`--skate-package`) keeps the frozen trees (no weights).

## 6. Checks (2026-11-11)

Build `.TESTING BUILDS\builds\tree-animate`; hidden runs `--hidden --mute-audio --no-controller --no-character`, scratch profile,
Easy, University from worldDIST_University.big; camera `--fixed-camera 312,80,-425 290,84,-445` (the plaza tree by the spawn),
`--record` of idle scripts (one tick per frame).

- Load log: `TREE_ANIMATION materials=148 still=0 g_fAnimationTime.y=1 (rendering/tree field 0xA5EBB314832D0BBB)`.
- Period: the canopy (a box round the tree, the marker text masked) against frame 10: +19 / +56 / +94 ticks (0.5 / 1.5 / 2.5
  periods) mean 2.40 / 2.44 / 2.43 levels, 2570 .. 2671 px over 8 levels; +38 / +75 / +113 ticks (1 / 2 / 3 periods) 0.140 / 0.168 /
  0.069, 71 / 81 / 34 px: the 10 rad/s of m_params[1]. Sky, hill pines and plaza: 0 px changed at every offset.
- A/B: the `ticker` build (trees frozen) at the same camera: the canopy changes 0 px over 19 ticks (the only changes there are the
  board's cyan overlay, a known noise source).
- Evidence: research/private/tree-animate-2026-11-11/ (tree_sheet.png: frames 10, 29, 48 and |29 - 10| x 8; frame_00010 / 00029.png).
- Fresh Release build clean; ctest 168/168 (-j 1), rendering_scene with `test_tree_animate_material`.

Not checked: against retail footage; other worlds' animated trees / flags; a visible window.
