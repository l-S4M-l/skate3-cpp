# Pro skater materials and boards

2026-10-29, Xbox 360 owned asset export. Local implementation checkpoint;
not a claim of hardware parity. Base-XEX/TU3 identity warning remains unresolved.

## Recovered inputs

Marquee recipes bind component LOD0 model IDs and material IDs in original XML.
The XML material type is an authoring label: obtain the runtime shader collection
from the original RX2 `character.<variant>` string instead. Resolve
`material_character/<variant>` through the original skatercollections inheritance
chain for `effect` and `m_params`. Shared `Retail_Arm` etc. names do not make
the default player material valid for a pro.

Examples: Coach Frank skin uses `character_skin`, his hair uses `defaulthair`;
Andrew Reynolds OuterTorso uses `defaultcharacter_ropa`. Original RGBA normals
must reach the native shader, rather than the processed GLB normal/roughness maps.
Coach Frank Feet also has an original `decal2` texture omitted by the old pipeline.

`tools/cas/export_pro_materials.py` emits private `*.inputs.json` with original
recipe/model/texture hashes, material links, resolved shader parameters and raw
decoded textures. Additional required textures are extracted from the owned
marquee archive using the existing decoder. Do not edit the reference tree.
`tools/generate_character_shader.py --program-inputs ...` keeps the union of
program families in the shared ignored include while writing a recipe-specific
sidecar. Actual decal/decal2 inputs are now preserved. Input files must have a
different name from the sidecar's generated JSON report.

## Each skater's board

The marquee `SkateBoard` RX2 contains the complete board and seven named bones,
not just a diffuse deck graphic. Coach Frank and Andrew original meshes each
expand to 7,524 triangle-corner vertices. Some vertices have original byte-derived
blends between deck/trucks/wheels; assigning the largest weight alone loses these.

`tools/cas/export_pro_boards.py` preserves positions, UVs, tangent/binormal streams,
original bind matrices and all four original skin weights. It maps original bone
names into the existing physical seven-body order. `S3SKTR07` extends V6 with the
existing V4 skin block, constrained to seven joints. Compatibility ownership bytes
are retained but runtime skinning uses every weight. Existing recovered global
physics_skeleton board settings are copied from the validated original board.
No shape or dimensions are substituted. The existing host CPU float skinning
backend is still presentation arithmetic, not Xbox VMX numerical parity.

Viewer resolves private `npcs/boards/<recipe>.s3skater` and
`npcs/native-inputs/<recipe>.s3matx` from the selected pro model, in both CAS and
gameplay. An explicit `--board-model` remains an intentional debug override.
All 32 available pro recipes now have original material/board exports, including
Terry Kennedy. Only a subset has been individually viewed; conversion success
does not verify every recipe's complete morphology or visual parity. Missing
exports outside that available set retain the previous fallback.

## Preview loading responsiveness

Preview replacement skips the loading overlay intentionally. It must still
install a loading callback: `DebugViewer::pump_shared_window` processes Win32
messages while CPU asset steps run through `offload`. The callback preserves the
prior frame and handles close, without drawing a tiploader. Material sidecar
decode/attachment and CAS light setup also use this worker path. GPU upload
stalls are not ruled out by message pumping.

The old picker additionally advanced gameplay physics to settle a placeholder
skater. Authored CAS animation now positions the visible model independently;
gameplay simulation is held throughout `scene_picker` to avoid expensive catch-up
ticks after replacement. This does not pause the authored CAS animation clock.

Actual long-stall reproduction: Terry ->Ryan Smith ->Ryan Gallant measured
14.874 seconds request-to-first-present; 14.412 seconds were Vulkan pipeline
creation. Changing per-skater descriptor image counts invalidated compatibility
and forced driver compilation of the large shared shader. Small scenes now use
a stable 128-image layout when supported, padding unused descriptors with white.
Compatible four-pipeline/layout sets survive uploads; material references still
validate against actual images, and new descriptor sets bind each new model.
Incompatible/larger layouts and renderer destruction retain full cleanup.
Retest measured 448/436/452 ms for Ryan Smith/Gallant/Rob, zero validation.
First compilation of a new layout can still take seconds during initial loading.
The CAS-only gameplay-graph cache saves repeated stock imports but was not the
cause of that reproduced 14-second delay. `CAS_LOAD` logs measure graph import,
total load readiness and request-to-first-present separately.

## Remaining uncertainty

Recipe-specific modulation currently uses white: binary marquee colour upload
producer has not been recovered. SH/instance/global producers retain the existing
documented limitations. Geometry morph/assembly and animation skin bindings need
further audit per character. Skin bindings, 2026-11-11: 27 of the 35 bundles store
their face joints as roots (no Face / Offset_Jaw in the palette); the viewer now
parents them through TU3's presentation skeleton (research/FREEPLAY_CHARACTERS.md). Unlock gating remains separate unfinished work.
The board settings producer is global; no per-character physics tuning inferred.

## Verification

Focused `rendering_scene` covers a synthetic deck/truck blended vertex, preserving
UV/material and rejecting incomplete palettes. Existing rigid board tests remain.
`freeskate_options_authored_ui` covers highlight movement and menu routes. Private
finite Vulkan captures exercise actual exported files; see HANDOFF for the latest
build/capture results. Proprietary data, generated equations and captures stay
ignored; no commit or upload was made.
