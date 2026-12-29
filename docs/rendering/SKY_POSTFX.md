# Sky, final output, exposure and bloom

2026-10-26. C++ renderer only; Drifty physics work untouched.

## Evidence and implementation

RECOVERED: original owned sky mesh/panorama/sun gradient, exported under
installed assets/private/native-skies. tools/prepare_retail_sky.py packs the
230 vertices and380 triangles into private/retail-sky/University.s3skater,
retaining mesh/index order and texels. Source V/texture-row flips are accounted
for by the existing native resource bridge. Repro output is byte-identical:
SHA2561d3c00351345e6a29b1d170dd3054c4d4cf8c9b4d918a0a8cba58550ba2ad8cb.

Original sky_defaultPS executes, including HDR sun-gradient lookup and original
literal/tone math. Camera-relative dome uses horizontal camera translation and
owned anchor165; reverse-Z far placement follows the Rust reference (HOST).
Sky material has2 parameter rows; its PS reads the first. One-dimensional sun
lookup uses width-only fetch size and clamp sampling. No generated sky ALU is
published: world_native.glsl now contains12 original PS programs with exact
reverse resource-substitution checks. It and its proof JSON stay ignored.

RECOVERED: Xbox postfx_fast_uberPS instruction4 uses c254.x=bits3FB47AE1,
1.4099999666. That final scene multiplier was missing. The new final pass
applies scene*1.41 + bloom before frontend blur/UI. The decoded colour-cube
lookup follows the original GRB / inverted-R,31/32 + half-texel coordinates.
This avoids an arbitrary scene saturation multiplier.

EXPOSURE (RECOVERED 2026-12-27, PostFX 827F0D00): at the end of every frame's
bloom chain the game measures the frame before and moves its exposure:
  luminance = 2.515 / (w h) x sum over the coarsest bloom image of alpha x (1 - |x y|)^2
  exposure  = clamp(exposure x (1 + (target - luminance) x damping), min, max)
x and y run from -1 to 1 over the picture (827F0B78). The alpha is .3 R + .4 G +
.3 B of the mean of four squared scene texels (bloom_dof_tap4_minusthresholdPS),
averaged down (.._alphalumPS): the scene before the final 1.41 and the bloom.
One step per drawn frame, 30 a second. The record is the location's `rendering`
one (render_locations C345507C4B9B6F62): auto_exposure min .75, max 2.5, target
.25, damping .5; Create-A-Skater's exp_festart ends at 1.5. The result goes into
g_envattributes[2].x of the world and of the characters; an ICE take's own
TONEMAP_VALUE would replace it (827E0E68), no take of the game sets one.
Check: in a recording of the console game (University, 26 frames) 2.515 x the
unweighted mean stays at .42 to .46 in daylight, x 11/18 (the weights' mean) =
the target plus the bloom, whatever is shown; in the tunnel it falls to .1.
Port: render/live_exposure.hpp (LiveExposure, metered_luminance), FrameParams::
meter (the alpha of bloom.frag's stages 0 and 1, read back when the slot's fence
has passed: no stall, 2 or 3 frames late). HOST: only cutscenes use it
(DebugViewer::ReplayLook::scene), on the picture as drawn, the user's exposure
included; play stays at the authored maximum 2.5 (A3BC00DBC916B065), the look its
players know, unless --auto-exposure is given. SKATE3_EXPOSURE_TRACE=1 logs it.
--legacy-exposure restores the prior world default1; bracket keys remain an
explicit user exposure override. Character material scale is not multiplied by
the world baseline again; final scene output applies to all.

HOST user exposure (deck viewer, 2026-11-11): FrameParams::user_exposure =
2^exposure_ev (config.ini exposure_ev, --exposure-ev, Up / Down in play) scales
the frame exposure push value (extra.z), so every native world program, the sky
and the native character see it before ToneOut, bloom and the colour cube; the
stand-ins take it from ShadowFrame host_exposure. 1 = the retail image. Details:
tools/deck_viewer/README.md, "Exposure".

## Bloom

Owned post_fx/bloom data supplies threshold.4, saturation offset0, medium.1 and
fine.5 (fields1C226B5FDD1A430D,9EF7C9EADE67E97C,F3DCD6B381BCE484,
88EBAC70289B826D). Original bloom_dof_tap4_minusthresholdPS squares four scene
samples, thresholds/scales their average, then applies saturation. Native
combine3PS combines two visible bloom levels. Its coarse third level belongs
to exposure; no unsupported coarse glow is added.

renderer/shaders/bloom.frag transcribes that extraction/combine and reuses the
Skate2 reference nine-fetch/seventeen-tap Gaussian(sigma3, truncated weights not
renormalized). Quarter/sixteenth targets and native-style horizontal/vertical
passes feed the final composite. This is an INFERRED/reference render graph,
not complete TU3 pass-state/arithmetic verification. Exact Xenos sampling phase,
native target dimensions, radial blur and frame matrix remain open.
Current target sizes scale with internal render resolution (HOST policy).

Four small targets have explicit write/read transitions and are recreated on
resize. Composition runs after MSAA resolve and before FE blur/UI. --no-bloom
keeps final1.41 while excluding bloom from the result. Bloom resources remain
valid in that comparison mode. No fake sun flare or bloom painted into textures.

RECOVERED (2026-12-27): the strengths of the original's chain (827EFD98; blur
827F6DC0, combine 827F6AB0) are PostFX+416 / 420 / 424 = bloom_1 / bloom_2 /
bloom_3. The fine level is blurred at 1 and combined x bloom_1; the wide one is
blurred across x bloom_2 AND combined x bloom_2; the third, x bloom_3 both ways,
is not shown. 827EF1F0(threshold, saturation) sets the extraction.
- Play: the world's record as above, so the original's wide glow is .1 x .1.
  HOST: the port leaves out the second factor (BloomParams::wide = 1).
- A cutscene (SetParameters 827F3D20's ICE branch, 827F42F4-827F4558): threshold
  = half the take's (1.4 un-keyed: .7), saturation 1, bloom_1 = bloom_2 = 4 x the
  take's intensity (.5 un-keyed: 2). Only what is above .84 of the scene target
  (white is .71) glows, but strongly. Ported for scenes (ReplayLook::scene).
- Both: twice the ramp of a BLOOM_TO_WHITE transition (82795AC8) comes off the
  threshold. The port fades with a white quad instead (HOST).
- Lens ghosts (`bloom_dof_bloom_ghostPS`, the chain's last pass, always): the
  result's luminance (.33 each), mirrored about the centre at post_fx/flare's six
  scales (.8, 1.6, 1.75, 2, 6, 0) x six colours (.2 red, red, green, blue, red;
  black; which goes with which: INFERRED from the fields' order), fading out for
  spots in the picture's outer fifth. NOT ported.

## Colour LUT selection

The location/database requests colour_cube/default = cc_financial.rgb, which
is not shipped in the owned BIGs inspected. Default grading therefore reports
COLOUR_GRADE off. miscboot.big contains one cube:data/colourcubes/cc_petes.rgb.
It is available ONLY via --shipped-colour-cube; its runtime selection is INFERRED,
not established by its presence or appearance. --no-grade disables lookup.

Cube decoding ports the existing Skate2 tiled32^3 RGB address formula; every
source address is checked for a complete32768-texel permutation. A1024x32 2D
layout implements trilinear3D sampling without changing game RGB values.
Native selection, upload channel/tiling parity and real tint enable remain
unverified. The optional candidate visibly warms the scene and is not silently
substituted for the missing legacy filename. Do not call saturation matched.

RECOVERED (2026-11-07, research/park_editor/remaining.md 6.2.4): PostFX 0x827F4D28
clears the effect set's 0x10 bit unconditionally (0x827F4FFC), so SetUberParams
writes f_bTint.x = 0 in every set: TU3 never applies the colour cube in either
uber. The port's `--colour-grade` / `--shipped-colour-cube` stay HOST options.

## Park worlds: post-effect set 286

RECOVERED: while RenderMan+0x34786 (the world's IsSkatePark) TU3 runs set 286
(0x10E after the 0x10 clear) instead of the fast uber: bloom, effect 0x100
`postfx_visualfxPS` (scene x 1.41412354 + bloom into the 1152 x 640 offscreen
target, alpha = the camera motion-blur weight), effect 8 (downsample, a 9-tap
blur along the motion, a vertical 9-tap pass into the 576 x 320 DOF target),
the edge pass on the offscreen target, then the full `postfx_uberPS`
(lerp(offscreen, DOF, DOF.a); HOM, vignette, overlay, tint inactive with the
default constants). renderer/shaders/park_postfx.frag transcribes the five
programs from the translated listings; the constants come from db.big
(postfx/main, post_fx/colour_matrix, the bloom collection) and TU3's code
(viewer/src/debug_viewer.cpp load_park_postfx); the blur matrices and 9-tap
weights are built per frame by the renderer. In play f_maxCoC is 0 (postfx/main; a
cutscene's camera sets it: research/CAREER_STORY.md section 20, the focus), so
the CoC depth of field is off: what shows is camera motion blur of the world
(characters, stencil 255, and marked park items stay sharp). HOST: the depth /
stencil adapters, the port's bloom graph as f_bloom_texture, output alpha 1.
`SKATE3_FAST_UBER=1` keeps set 21 everywhere (A / B comparison).

## Foliage inputs

Original tree_defaultPS and treeanimate_defaultPS now execute. Authored
rendering/default direction(0.5,0,-.879,0), response(.5,.2,0,0) and the two
scalars 0.02 / 0.4 come from D900AEF7EA4D75A2,222CBA2D46EA6839,9CDB53D164E5DA30,
0279CCE002B46BC4. g_ViewDotLight = (response.x + response.y * dot(camera axis,
direction), field 9CDB (0.02), field 0279 (0.4), 0): RECOVERED from the TU3
writer 828012D0 (828018B8..C8, stored at +0xF0; w is v126 = 0 from 8280150C).
Until 2026-11-04 the port sent y / z swapped (the Skate2 order), so the tree PS's
max(lightmap^2, c0.y) floor was 0.4 instead of 0.02: trees in baked shade came
out flat (After Dark's whole canopy). Camera-axis sign INFERRED.
This replaces the generic foliage lighting that washed out at higher exposure.
Animated noise is sampled at base UV, the original o2 at explicit frozen time0;
wind/vertex displacement remains unimplemented. Raster cutoff30/255 remains
provisional reference state (WORLD_MATERIALS.md). Native material count is now
7289/8547 including the sky;1258 retain diagnostic shading.

## Reproduction and checks

Python here: sibling Rust target/package-venv/Scripts/python.exe, always -B.

```text
python -B tools/prepare_retail_sky.py OWNED/native-skies/University.json private/retail-sky/University.s3skater
python -B tools/generate_world_shader.py OWNED_SHADER_MATH_BUNDLE src/generated/world_native.glsl
cmake --build build-vulkan-debug --config Release
ctest --test-dir build-vulkan-debug -C Release --output-on-failure
```

Converter refuses overwriting and requires a private/ output. Current bundle
is already prepared. VIEW_MAP.cmd/VIEW_SKATER.cmd use build-vulkan-debug Release.
Default capture: private/sky-post-default.png. Optional LUT candidate:
sky-tree-light-final.png / sky-bloom-cube-candidate.png. Earlier captures
sky-exposure-first/sky-exposure-bound/bloom-first document intermediate states;
do not use them as final validation.

Full MSVC Release build passed. CTest43/43, rendering991 checks. Twelve original
PS equation roundtrips exact. Default5-frame capture,15-frame4xMSAA/menu capture
and76-frame resize/minimise/restore(5 swapchain recreations): clean shutdown,
zero Vulkan validation messages. Private sky packing reproducibility verified.
Exact RPCS3 camera match, Xbox hardware verification, live exposure, colour-LUT
selection, fog and full bloom/native sampler state remain open. Base-media/
TU3 signature warning in PARITY_STATUS.md remains unresolved.
