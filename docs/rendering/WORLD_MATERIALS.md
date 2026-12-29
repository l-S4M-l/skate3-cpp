# Original world pixel shaders and foliage coverage

2026-10-26. C++ renderer work; physics unchanged. RPCS3 screenshots supplied by
the user are a visual reference, not proof of Xbox render state.

## Implemented

The old world path loaded normal/specular textures but shaded most materials
with diffuse x lightmap and a generic tone curve. Nine original Xbox world PS
programs now execute through the existing ReXGlue/Xenia translation:

- defaultenvironment_defaultPS / baseenvironment_defaultPS
- decalenvironment_defaultPS / decalenvironment_tileable_defaultPS
- decalenvironment_simple_defaultPS / decalenvironment_simple_tileable_defaultPS
- alphatestdefaultenvironment_defaultPS
- baseenvironmentreflective_defaultPS / baseenvironmentreflective_simple_defaultPS

RECOVERED: equation bodies, literal float words, texture/constant names from the
owned shaders_final.big bundle. `tools/generate_world_shader.py` asserts exact
reverse substitution for every body, then writes ignored
`src/generated/world_native.glsl` and its private SHA256 proof JSON. No game ALU
is checked in. This is the same extraction boundary as the character adapter:
the translator's host alpha-test/render-target epilogue is replaced by the
renderer state, not presented as original game ALU.

RECOVERED data: `viewer/src/retail_world.cpp` resolves each original material
name through owned db.big. Its actual `effect` selects the supported program;
`m_params`, material_envattributes/default.g_envattributes[2], location sun and
per-mesh macro/detail parameters are read instead of adding highlight controls.
Original raw role bindings select diffuse, lightmap, normal, specular, decal,
detail, macrooverlay and full six-face reflection cubes. Partial/single-face
textures never become fabricated cubes. Unsupported effects or missing required
inputs retain the diagnostic renderer. University binds **6,108/8,546** materials;
2,438 remain on the diagnostic path, including foliage lighting/other families.

INFERRED input bridge: normalized authored sun -> g_vLightDir; authored default
exposure -> g_envattributes[2], multiplied by the explicit viewer exposure.
The default row's x is 1 here; the game's live exposure (SKY_POSTFX.md) writes it.
`embeddedDecal` property presence selects its VS Boolean (upload writer pending).
Fog inputs are explicitly (0,0,0,1) until the original world frame producer is
wired. Character inputs and pixel equations are unchanged.

## Layout and coordinates

One 256-wide RGBA8 texture preserves float/u32 bits (packUnorm4x8), 96 words per
original map material (64 before 2026-11-03). `SkateMaterial.native_world_params` is a HOST attachment,
not a file format change. `VisualMaterial` flag64 selects world PS; reserved[1]
holds the bank ID. Character bank rebasing remains separate.

Words0..3 m_params,4..7 envattributes2,8..11 sun;12..19 reserved fog inputs;
20 macroUVscale,21 detailUVscale,22 macroOpacity,23 embeddedDecal;
24 FNV1a32 program ID,25 VS interpolator layout,26 DMO marker (1),27 a DMO's `skatepark` program ID (24 = its `default`),31 schema marker;32..40 the 2D texture IDs
(diffuse, lightmap, normal, specular, decal, detail, macrooverlay, noise, normal2);
48..59 m_params[1..3]. Park programs only: 41 projected lightmap texture, 42 exponential
atlas (0 = white), 64..71 g_skateparkProjectedTransform, 72 g_CSMExpBias,
76 g_DynamicShadowColour, 80 g_ExponentialShadowColour, 84 i_tint_colour.
World and actor namespaces are tested together; a world bank is never read as
a character parameter strip by the vertex shader.

The converted package stores **binormal B** in its signed-byte frame. The HOST
vertex bridge recovers T=cross(B,N)*handedness and publishes N/T/B with the
original VS scalar outputs (macro/detail scales and opacity). It does not claim
native vertex fetch or full precision parity: conversion already normalized,
orthogonalized and quantized these streams. See RX2_WORLD.md.

Original baseenvironment_defaultVS publishes UV/LM,N,T,B,position,fog in o0..o5.
decalenvironment_defaultVS publishes decal UV in o5 and fog in o6; its position.w
is the embedded-decal selector. The initial integration mixed these slots,
creating colored terrain; the slots are corrected. The bad private capture is
retained only as diagnostic history, not a valid build.

The package flips UV V and texture rows. Native world ALU receives restored
original UVs; stored 2D asset fetches flip V and derivative Y at the resource
boundary. This matters for non-integer macrooverlay scales. Runtime CSM atlases
and cube fetches use separate wrappers and are not given a 2D asset-row flip.
CSM inputs come from the existing per-frame shadow block; J/K still control AO
and dynamic shadows.

## Foliage

REFERENCE / PROVISIONAL state, not recovered Skate 3 raster state:
Skate 2's apps/skate2-pc/src/gpu_renderer/simple_materials.wgsl foliage_colour
uses alpha >=30/255. Our package writer inferred >=0.5. The latter removes most
filtered pine foliage. Using the existing reference threshold restores canopies
in matched captures without changing geometry, textures or generated mips.
Both tree.default and animated.tree use that reference cutoff in presentation.
`--legacy-foliage` restores the package cutoff for comparison.

The original Skate 3 tree VS is passthrough, not billboard expansion. Its PS
returns diffuse alpha without a shader kill; exact raster alpha state is still
open. Skate 1's rewritten gameeffects.cpp contains other alpha references
(80/48), which were not treated as Skate 3 truth. TU3 preset debug-name searches
did not establish the tree state. Do not label30/255 as recovered TU3 evidence.
Original foliage mip chains, wind/LOD, native ViewDotLight lighting, MSAA and
blend/depth state remain to be recovered. No tree-normal lighting was invented.

## Build and validation

Regenerate with owned translated bundle before configuring/building:

```text
python -B tools/generate_world_shader.py OWNED_SHADER_MATH_BUNDLE src/generated/world_native.glsl
cmake --build build-vulkan-debug --config Release
ctest --test-dir build-vulkan-debug -C Release --output-on-failure
```

MSVC full Release build passed;43/43 CTest suites passed, rendering991 checks.
Nine real equation roundtrips pass. Independent world-only and character-only
fallback map.frag compile with glslc Vulkan1.3 -O -Werror and pass spirv-val.
Matched pine, ground and combined physical-skater captures exit cleanly with
zero Vulkan validation messages. Private captures:

- world-pines-final.png / world-pines-legacy.png (same camera, reference/package cutoff)
- world-ground-final.png / world-ground-legacy.png (same camera, native/diagnostic world)
- world-native-final-deck.png (final combined skater/world after UV bridge correction)

Map/deck/skater launchers use build-vulkan-debug Release. The viewer auto-detects
the sibling owned big folder; `--game-data DIR` overrides it. Default location is
university; choose the correct `--render-location KEY` for another world. Shader
and material default-technique selection is not a live Xbox frame capture.
`--legacy-world` disables native world PS for comparison.

## Remaining limits

Full raw RX2 vertex/mip path, sampler fetch/sign/swizzle/exponent state,
cube orientation/mip parity, live exposure/probes/fog,
foliage lighting/wind/state, water/sky and unsupported effects remain open.
(Static world shadows: no environment program reads `shadowWorld`, the world has
its lightmap; the map is for characters / DMOs / living world, research/SHADOWS.md 8.)
The renderer is visibly darker with authored defaults than the old approximation;
do not raise an invented global constant to hide the missing frame exposure.
Current captures do not reproduce the exact RPCS3 camera or PS3 target pipeline.
Base media1488D4E4 versus update5C087C2C and post-loader signature warning remain.
Nothing here is hardware-verified Xbox parity.

## Follow-up (2026-10-26)

SKY_POSTFX.md supersedes the earlier9-program/6108-material checkpoint: now12
programs and7289/8547 materials including original sky and native foliage PS.
Frame output now has recovered1.41 final multiplier, reference exposure baseline
and data-driven bloom. Frozen wind and grading/exposure limitations remain.

## skate.Park pieces (2026-11-03)

Placed park pieces (park template block A, `assets::merge_skate_object`) now run
the translated `environmentparkdecal_defaultPS`, `environmentparkdiffuse_defaultPS`
and `environmentparkalphatest_defaultPS` (effects of `material_environmentpark`
decal / diffuse / alphatest, 962 of the 1,090 parkassets materials). Evidence with
addresses: side-session notes `park-tint.md`; format: research/PARK_TEMPLATES.md.

RECOVERED inputs: `i_tint_colour` = the piece's stored r, g, b with w 1 (terrain
reader 82868318; copied unchanged to the presentation entity +560 by 82869560;
set per mesh by 82868EB8), multiplied into the squared diffuse/decal mix; tag-1
files and user layouts without a tint use `xcore::tRGBA::kWhite`. The pieces have
no lightmap: their light is `skateparkProjectedLightmap`, one texture per park
world (world fields AA9212BDE5A603B4 name, A3845713F3CC3AE8 / 3B8116674904A528 /
81A067E9478EC244 / 1101273D0D2882B5 bounds; TheProjectedLightMapManager 8280FDC0,
transform 828101C0 from g_vLightDir), min'd with the CSM term lerped from
g_DynamicShadowColour (0.2, 0.2, 0.2, 1 at 8232FA70 outside the park editor).
The exponential (world) shadow term is exp(0) = 1 in gameplay because
cascade_shadowmap authors no g_CSMExpBias (Attrib default 0), so its unported
inputs are bound to zeros / the white slot. Fog stays explicitly off.
Correction (2026-11-07, research/SHADOWS.md 2 / 8, RECOVERED): outside Create-A-Skater
827FFFB0 selects `rendering/csm_park_edit` (S+0 = 1) in EVERY park world, riding
included, not only in the editor; csm_park_edit authors g_CSMExpBias (0.008, 0.008, 88),
so the exponential term is not 1 there. Open: the port still binds cascade_shadowmap.
(Round 12 binds csm_park_edit and renders the far set; research/SHADOWS.md 9.)

Round 13 (2026-11-07, research/SHADOWS.md 10, RECOVERED): the static world switches technique too. WorldPresEntity /
WorldPresEntityOptimesh / LooseWorldPresEntity::Update 0x82791CC0 selects `skatepark` (0x935F85F9) while RenderMan+0x34786 (the
world's IsSkatePark), `default` otherwise. `tools/generate_world_shader.py` now also emits the `*_skateparkPS` of defaultenvironment,
baseenvironment, decalenvironment (+ _tileable, _simple, _simple_tileable), alphatestdefaultenvironment, baseenvironmentreflective
(+ _simple) and environmentdiffuse: the `default` program plus the park far set (shadowAtlasExponential through sampler 8307E028,
CSM_Mat_Row*_Exp, g_CSMExpBias, g_ExponentialShadowColour) and g_DynamicShadowColour (light^2 = min(4-tap lightmap^2,
lerp(g_ExponentialShadowColour, 1, exp), lerp(g_DynamicShadowColour, 1, near CSM))). Bank word 26 = 2 marks a static world material,
word 27 its `skatepark` program (0 for the sky, trees and water: their effects have none and keep the `default` pass); map.frag uses
word 27 while the frame's park_flags.x is set. In a park world the pieces' and DMOs' soft shadows now fall on the ground.

HOST: the projected UV is the VS's affine dot evaluated per fragment; N/T/B come
from the converted object's frame (tools/park/convert_park_objects.py now writes
the NORMAL / TANGENT / BINORMAL streams and the decal UV pair). DMOs (2026-11-07, research/park_editor/remaining.md
6.2.3): `dynamicobject*_skateparkPS` in a park world (RenderMan+0x34786 = the world's IsSkatePark, riding and editing) and
`dynamicobject*_defaultPS` elsewhere are generated (bank word 24 `default`, 27 `skatepark`; shadowAtlasDepth = the CSM depth
atlas, shadowWorld = the static world-shadow map and its rows since 2026-11-07, research/SHADOWS.md 8); the open world's live props are drawn from the park
model library's retail models. Round 12 (2026-11-07, remaining.md 6.2.5, RECOVERED): in a world without a projected lightmap
TheProjectedLightMapManager keeps its default (8280FD18): `missingtexture.Texture` (miscboot.big globaltextures.rx2, 256 x 256 DXT1,
XBox2GraphicsMan+0x12160) with the transform for the bounds (10000, 100000, 10000, 100000), now bank word 41 / 64..71 of every DMO
material there (the skatepark-based `highlight` / 0x14D5E4F4 programs read the card's grey edge, (134, 134, 134), as the light cap);
`dynamicobject_ghostPS` (technique 5, `i_params` = the per-prop opacity from the vertex) draws open-world DMOs fading between 75 and
90 m (livingworld_models/dynamicobjects) in two passes after the world. Not ported: `environmentparkwater`, TU3's black-tint /
terrain_no_tint_models palette substitution (index source not decoded) (the
`*_skatepark` techniques of world materials: ported in round 13, below). A world with no projected lightmap
(University) keeps park pieces on the diagnostic path.

Also fixed: a merged park object made `load_world_frames` reject the district's
.s3frames sidecar (vertex count / fingerprint), which disabled every native world
program in that world (the bloom-flooded Stadium Full). The merged tail is set
aside while the sidecar is applied (`SkateMap::unmerged_geometry`).

## Alpha water (2026-11-04)

`material_water/alpha` and `flowingalpha` (db.big effects `wateralpha` / `flowingwateralpha`) ran no native
program, so their meshes kept the diagnostic path: Danny Way's Hawaiian Dream pools (14 materials, a flat navy
fill) and DownTown's alpha water (24 + 11). `wateralpha_defaultPS` / `flowingwateralpha_defaultPS` are the water
programs with a blended alpha out (`max(r1.z, m_params[3].w)`, m_params[3].w = 0.5); same ALU, textures and VS.
Now generated (tools/generate_world_shader.py; the 18 existing bodies byte-identical, 20 exact roundtrips) and
selected like `water` / `flowingwater` (bank word 25 = 1 for the still pair). The converted map stores them
opaque, so the host sets `alpha_mode = 2` for the native ones: the sorted blend pass, SRC_ALPHA /
ONE_MINUS_SRC_ALPHA, INFERRED. The pools now show the animated surface over their dark interior
(`pool_D_interiorDarker`); how dark TU3 draws them is not checked against a capture.

## See-through lit signs (2026-12-26)

`incandescent.transparent` (db.big effect `transparentincandescent`) ran no native program and stayed opaque, so
every sign stood on its card's black: Downtown's neon cup, shop lettering and OPEN signs (80 materials, 1,212
triangles) and Industrial's (9, 290). No other map has one, the seven DLC maps included.
`transparentincandescent_defaultPS` is `baseincandescent_defaultPS` with the texture's alpha put out; now generated
and selected like it (bank word 25 = 8), with `alpha_mode = 2` as for the alpha water. RECOVERED: blend state
8307DEE0 (SRC_ALPHA / INV_SRC_ALPHA, no alpha test), depth state 8307DDA8 (LESSEQUAL, z write on). HOST: the sorted
blend pass writes no depth, for the signs as for glass; no world pass here reads the scene depth (only skate.Park's
`park_postfx.frag`). The Community Edition's light rays read it, so there the signs write it.

## The big screens (2026-12-29)

`incandescent.videoscreen` (db.big effect `videoscreen`) ran no native program, so the contests' screens showed the
picture their material names, the developers' crossed-out "JUMBO TRON TEMP". In TU3 they show the game's own picture.
RECOVERED: when a model's materials are set up (827E596C, after `cModelInstance::Init`), the texture of an effect with
the id 5DC93B4A (`videoscreen_effect`, 82CF1640) becomes the resolved picture of PostFX's main target (RenderMan
83083C5C + 488, its texture at +664; 827EBEF0: 1152 x 640, 8 bits a channel, one level), whatever the material binds.
Both last picture steps, the fast uber 827F2A50 and the park worlds' full one 827F2DC8, put the finished picture back into
that target; the lens pass 827EE180 and the HUD come after it (827F50B0). So a screen shows the frame before, without the
lens look and the HUD. Its program is `baseincandescent_defaultPS` / `VS` instruction for instruction, its m_params
(0, 0.25): a quarter of the picture's light.

Port: `load_retail_world_materials` gives those materials one texture, `__video_screen`, and the lit signs' program;
`record_video_screen` (vk_renderer.cpp) copies the frame into it after the post effects. HOST: the picture's 16:9 middle
(a wider window shows more, the original never does) and smaller levels, so that a far screen does not flicker.

Where they are (a count over the 17 world streams, 471 challenge groups and 795 park models): the Maloof Money Cup
stadium (six), the Mega Park (a cube of four), 20 round arenas of 13 contests (boards of 6.7 x 3.8 m, front and back:
demo_indu_01, street_dwtn_01, _03, street_indu_01-03, street_univ_01, vert_dwtn_01, _02, vert_indu_01-03, vert_univ_02),
the New York Maloof contests' `Contest_Props` (seven) and two skate.Park pieces (0x2c70170700030575, ...579). All join
the map before the loader's step, so all show the picture. Tested by `cas_scene_lighting_owned`.

## Map shader variants (2026-11-07)

HOST build / pipeline change: no program body, generated file, pipeline state or draw changed. `map.frag` was one
SPIR-V module (6.0 MB) with every translated world program (`world_native.glsl`, 73k lines) and every character
program (`character_native.glsl`, 40k lines), and every map pipeline compiled all of it. After round 13's 20
`*_skateparkPS` programs a cold load (no `private/vulkan-map-*.cache`) spent 261 s (Starter Full) / 265 s (University)
in `LOADING gpu phase=pipelines`: the driver's compile time grows much faster than the module.

- `renderer/CMakeLists.txt` builds `map_world.frag` (`SKATE3_MAP_SPLIT` + `SKATE3_NATIVE_WORLD`: world programs only,
  2.7 MB) and `map_character.frag` (`SKATE3_MAP_SPLIT` + `SKATE3_NATIVE_CHARACTER`: character programs only, 3.3 MB),
  plus `map_world.vert` = `map.vert` without the character fog output (location 7: only character programs read it
  and the world variant has no input for it). The character pipelines keep `map.vert` (byte-identical SPIR-V).
- Routing (`vk_renderer.cpp`): the world pipelines (`map_opaque` / `map_blend`, park `foreground` pass 0, the DMO
  ghost passes) draw the map and prop buffers; the character pipelines (`char_opaque` / `char_blend`, the two hair
  passes) draw the actor and board ranges. `build_visual_map` guarantees the split: a map or dropper material only
  gets a native bank together with the `native_world` flag; the appended skater-model materials (skater, board,
  living-world actors) never have it. `upload_visual_map` logs `LOADING map shader variants: ... needing the other
  variant N` (0 in Starter Full and University).
- Same code path per material: the DMO props carry `dynamic_lit` with their world bank, so the joined shader's
  `native_character` was true for them (it skips the cutoff discard after the world program); the split world variant
  computes the same flag but has no character branch. Only theoretical difference: a DMO whose state-0 program word is
  0 used to run the character dispatcher on its world bank (the default case, magenta); the world variant takes the
  HOST stand-in instead, as the map.frag comment intends. No such material in the tested worlds (`NATIVE_DMO`: 0
  skatepark-only, 0 unsupported).
- Cache key: `vulkan-map-<map.vert hash>-<hash of the three variant modules>-<device>.cache`; 13.5 MB per descriptor
  capacity (was 18.9 MB).
- The pipelines compile on parallel workers (hardware threads / 2, at most 11; `SKATE3_MAP_PIPELINE_WORKERS=N`
  overrides, HOST). The NVIDIA driver compiles a module once per state class (opaque, blend, ghost RGB-mask blend,
  depth only) and shares it between concurrent pipelines of the same class (the hair passes reuse the blend compile,
  `foreground` the opaque one).

Measured on the RTX 4070 Ti SUPER (driver 2559295488), no concurrent builds; cold = modules new to the app cache
and to the driver's own cache (salted copies; deleting only the app cache gives the same cold time, so the driver's
disk cache does not help):

| `LOADING gpu phase=pipelines` | Starter Full | University |
| --- | --- | --- |
| before: one module, sequential | 260.9 s | 265.3 s |
| variants, 1 worker | 82.3 s | 82.6 s |
| variants, parallel (11 workers) | 20.4 s (20.2, 20.4) | 20.4 s (20.3, 20.4) |
| warm (app cache) | 1.5 s before, 0.9 s after | 1.5 s before, 1.0 s after |

The remaining 20 s is the character variant's opaque / blend compiles (18 s each, overlapped); the world variant's
take 14.5 s each. Peak private memory of a cold load: Starter Full 3.3 GB before, 4.4 GB parallel (2.6 GB with one
worker); University 6.6 GB before, 7.9 GB parallel (6.0 GB with one worker). Pixel comparisons (Starter Full and
University `--record` rides, the object dropper in both worlds): identical outside the run-to-run noise of the
wall-clock HUD ring and the loading-screen fade.
