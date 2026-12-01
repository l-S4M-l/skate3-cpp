# Free Play characters: the pros' face rig

2026-11-11, branch `freeplay-characters` (Claude side session). Base-XEX/TU3 identity warning unchanged. Labels: R = RECOVERED (read
in TU3 code or data), I = INFERRED, P = PROVISIONAL.

## Symptom

Playtest 654014, Free Play picker (The Legend, Cuz, Seb, Shingo): with Cuz highlighted his head was a long skin-coloured spike going up
out of the frame; body, tee, shorts, shoes and board were right. Playing as Cuz, the face was dragged forward off the skull into a
beak shape. Same on main d2b340c (hidden runs, `research/private/freeplay_characters/`).

## Cause (R, from the bundles)

The pros come from the converted `private/npcs/pros_f/<recipe>.s3skater` bundles (S3SKTR06, `tools/cas/convert_fingers.py` over the old
recomp `character_glb`). A bundle lists the RX2 model's bones (the skin palette) and stores a joint's parent only when that parent is in
the palette too. 27 of the 35 Free Play skaters' palettes have no `Face` and no `Offset_Jaw` bone, so their 27 face joints (Jaw,
the lips, eyes, eyelids, brows, cheeks, creases, nose, mouth corners, upper lip) and, in the 18 with 101 joints, the four
`ShoulderHlp` / `UpLegHlp` helpers are stored as roots (parent -1; the 97-joint palettes have no helpers):

| Palette | Skaters |
| --- | --- |
| Face + Offset_Jaw present (103 / 99 joints) | Atiba Jefferson, Danny Way, Eric Koston, Jerry Hsu, Lucas Puig, Pat Duffy, PJ Ladd, Terry Kennedy |
| no Face / Offset_Jaw (101 / 97 joints) | the other 27, incl. Cuz, Seb, Shingo |
| other rig (81 joints, `Offset_*` face roots) | z_legend (Isaac, cheat-codes branch) |

The viewer poses a skin joint either from an animation bone of the same name or rigidly on its nearest skin ancestor that has one (the
face on Head). A root has no ancestor, so these joints fell back to the PHYSICAL skater's part 0 (`character_part`): in the picker the
physics skater is not where the CAS pose draws the body, so every vertex shared between Head and a face joint stretched between the
two (the spike); in gameplay the face sat on the physics part instead of Head's render pose (the beak).

## What TU3 does (R)

- `Sk8::SkaterPresEntity::InitSkinning` 82782178: for each LOD part's model, `Sk8::RemapBones` 827A53A0 (model, &max bones, the
  presentation `Andale::HierarchyData`, default `"Hips"`), then `Sk8::FillInvBPBuffer` (same hierarchy, `"Hips"`).
- `Sk8::RemapBones` 827A53A0 allocates `boneRemap` (4 x `tRModelData::m_iNumBones`) and maps every entry of the model's
  `m_pBoneNameTable` to `Andale::HierarchyData::GetBone(hierarchy, name)`; a name the hierarchy lacks gets the `"Hips"` bone. The
  model's bone table carries no parents: ancestry is the hierarchy's.
- `Sk8::SkaterPresentation::InitAnimation` 82787EA8 loads that hierarchy, `data/anim/SkaterPresentationDB.abin` (database
  "SkaterPresentationDB", 131 bones; the face bones are 82-130), and the face bind databases `data/anim/facebinds/rig_Tpose.abin`,
  `facebinds/CAC_male.abin`, `facebinds/CAC_female.abin` (database "SkaterFacePresDB"; sub_82C2ADB0 also builds `data\anim/facebinds/`
  paths).
- Every frame 8278CBA0 runs the helper joints (82474A80), `SetData` SQT and MATRIX, `AnimCmdSys::AnimCommandSystem::PoseWithMatMult`
  828CF000 and `ExtractData` MATRIX: matrices for the whole presentation skeleton, which the skin reads through `boneRemap`.

So in TU3 a face bone's matrix is its presentation-skeleton chain (Head -> Face -> Offset_Jaw -> Jaw -> lips ...), whether or not the
model's bone table holds Face. IDA dumps (copy `research/private/tu3/symbols/sk83_tu3-fpchars.i64`, script `fpchars_dump.py`):
`research/private/tu3/symbols/fpchars/`.

## The port

- `helpers::presentation_skin_parents` (tools/deck_viewer/presentation_helpers.hpp): every skin root whose name the presentation
  skeleton has gets the nearest skeleton ancestor the skin has; stored parents, names the skeleton lacks and the skeleton's own roots
  (Hips) are kept; a repair that would close a cycle is dropped. R (the ancestry is the skeleton's, by name, as RemapBones binds it).
- main.cpp `presentation_skeleton()`: SkaterPresentationDB.abin's names and parents once per process (--anim-assets, else
  private/stock/data/anim, the file the helper joints already read). `character_skin_parents` feeds the physical-part fallback, the
  gameplay render pose's rigid ancestors and the picker's rigid ancestors. Log: `SKIN_ANCESTRY <n> skin roots under their
  presentation-skeleton ancestor: Jaw->Head LeftLowerLip->Jaw LeftEye->Head ... RightShoulderHlp->Spine3 ...`.
- Cuz: picker `SCENE_POSE joints on CAC bones: 58/101, 43 rigid on their nearest posed ancestor` (was 58 + 8, 35 on the physics
  skater); gameplay `RENDER_POSE ... 24/101 joints on hierarchy bones, 77 rigid` (was 24 + 42).
- I: with the FACE blend-pose stream and the facebinds poses not ported, a face bone keeps its bind local, so its skin matrix is its
  nearest posed ancestor's (Head, or Jaw for the lips). This is the same rule the render pose already used for the 8 skaters whose
  palette has Face. Expressions / lip movement are not ported (as before).
- Unit checks: presentation_helpers_units (synthetic Cuz-like palette, stored parents kept, unknown names, cycle guard).

## Checks

Hidden, muted runs on a scratch copy of the playtest save; before = build-main d2b340c, after = this branch. Every Free Play skater
(The Legend, the 35 pros_f skaters, z_legend) in the picker set (`--scene-picker --character <bundle>`, the arguments the picker's own
model swap uses, 150 frames) and in University (fixed front camera 295.5,75.5,-430.6, 90 frames): 148 shots, all SHUTDOWN clean.

| Joints | Skaters | Picker before (CAC + rigid) | Picker after | Gameplay after (hierarchy + rigid) | Repaired roots |
| --- | --- | --- | --- | --- | --- |
| 101 | 18 incl. Cuz, Seb, Shingo | 58 + 8 | 58 + 43 | 24 + 77 | 31 (27 face + 4 helpers) |
| 97 | 9 | 58 + 8 | 58 + 39 | 24 + 73 | 27 |
| 103 | 7 pros + The Legend | 58 + 41 | 58 + 45 | 24 + 79 | 4 helpers |
| 99 | PJ Ladd | 58 + 41 | 58 + 41 | 24 + 75 | 0 |
| 81 | z_legend (Isaac) | 58 + 8 | 58 + 23 | 24 + 57 | 15 (`Offset_*` face roots; the helmet hides the face) |

After the fix every joint of every skater is posed. Picker shots of the unaffected skins (The Legend, Atiba) are 0 px different
before / after; gameplay shots differ by run-to-run noise only (the same exe twice: 19.5k px, max 69). Contact sheets:
`research/private/freeplay_characters/freeplay_characters_{picker,picker_head,game,game_head}.png` (left before, right after),
plus `cuz_picker_{before_main,after}.png`. ctest 168/168 (-j 1).

## Materials and boards: the pros built from marquee.big (2026-11-12)

User, with retail screenshots of Benny Fairfax, Chris Haslam, Dan Drehobl and Terry Kennedy against ours: every pro wore the default
skater's grey jeans, white shoes and skin (Terry Kennedy white) and held the stock blue CAS board.

Cause (R, by experiment): the bundles' own textures were right (Benny's pants black, shoes blue/black in pros_f). The native character
shader takes its textures from the material map (`attach_material_maps`, kinds 5-10), matched by slot name only, and for a pro that map
was the default skater's (`private/cas/character-native-scene.s3matx`): Retail_Pants / Retail_Feet / Retail_Rostral got the default
skater's. Drifty's fix (0b5e024, 2026-10-31) is in main and reads per-pro `private/npcs/native-inputs/<recipe>.s3matx` and
`private/npcs/boards/<recipe>.s3skater`, but those came from his converter scripts (export_pro_materials.py, export_pro_boards.py) on
his PC and were never in the team pack or on this PC, so the code fell back silently. `--no-world-textures` (no texture swap) gave the
same grey jeans: not the 2026-11-10 texture-original pass.

What TU3 reads (R, marquee.big): `data/content/recipe/marquee/<recipe>.xml` ("Skate Character Recipe v6.0", the cas_db schema: `<mat>`
variants with channel textures, `<comp>` parts with LOD 0 / 2 models and their material variant), the part models
`data/content/marquee/model/<recipe>/<Slot>/0x<arena>.rx2` (each names its runtime shader `character.<variant>`), the textures
`data/content/marquee/texture/0x<id>.rx2`. All 41 Free Play roster entries have a recipe (the 7 without a converted bundle too:
Lizard King, the Deerman, Dem Bones, Reda, Steak, the Skate Ambassador, Dr Pepper).

The port (tools/deck_viewer/marquee_skater.hpp), the way Edit Skater builds the player (cas_live_skater.hpp):
- `assets::parse_cas_db` on the recipe; per part `read_cas_part_geometry` (LOD 0; marquee parts skip the CAS hair's TEXCOORD_1
  requirement: the Deerman's head has none), `decode_cas_texture` for diffuse / normal / specular / alpha / decal / decal2,
  `build_cas_part_material` (the RX2's character.<variant> -> VLT material_character effect + m_params -> the effect's translated
  program and bank). `compose_cas_skater` with no morphs. A part whose bank cannot be built keeps its own diffuse (never white).
- His board: the SkateBoard part's seven RX2 bones (Right/Left_WheelFront / Back, Truck_Front / Back, Skateboard_Root) in the physical
  body order, positions and bind frames relative to Skateboard_Root, the RX2's four blend weights per vertex, the stock board's four
  physics settings (global): S3SKTR09, the weighted board the viewer already loads. A one-piece board (the Deerman's) puts the missing
  bodies on the root frame.
- Cached at run time (AGENTS.md allows runtime caches of retail files): `private/cas/marquee/<recipe>.s3skater` + `.native.s3matx` +
  an empty `.materials.s3matx` + `.board.s3skater` + `.key` (marquee.big path / size / time, builder version); ~140 ms per skater.
  main.cpp `marquee_character()` swaps a `private/npcs/pros_f/<recipe>.s3skater` argument (the picker's and Go Skate's) for it; the
  existing "a built skater carries its own banks" path then keeps the default skater's maps off him, and his own board is used in the
  set and in game. The converted bundle plays only when marquee.big or the bank inputs are missing (logged `MARQUEE_SKATER`).
- The picker enables a row whose recipe is in marquee.big (pause_menu_host.hpp), not only one with a converted bundle.
- Shader programs: the pros use four effects the generated character shader did not translate: `defaulthair` (48 parts),
  `defaultcharacter_ropa` (32), `defaulthair_ropa` (3), `defaultcharacter_light` (1, Isaac). No Edit Skater part (base game + the 9 DLC
  packs) uses them. `src/generated/character_native.glsl` regenerated with them (generate_character_shader.py --extra-programs, the
  shader-math bundle %TEMP%/skate3-cpp/shader-math-20261026-verified): a strict superset (0 lines removed, 7,428 added; the 12 old
  programs' metadata byte-identical) and `private/character-native-programs.json` updated to the 16 (old copy in the session scratchpad).
  Main's src/generated must be regenerated the same way when this branch merges (installer_manifest.json has the command).
- PROVISIONAL: modulate colours white (no recipe colour record recovered; the .recipe binary beside each .xml is not read); no CAS
  morphs on marquee parts.
- Check: `marquee_skater_tests` builds all 41 roster recipes from the retail marquee.big: every part its own native bank, a base colour,
  a skin on every vertex, 41 boards on seven bodies with normalised weights, S3SKTR09 round trip (87,585 checks).

## The picker: free scrolling, and the seven new skaters selectable (2026-11-12, later)

User, after the marquee build: "i cant scroll without it freezing on every skater, you should be able to freely scroll and only load
if the player stops on a specific player" and "some skaters are missing like the dear man of the dark woods".

Causes (R, main.cpp):
- Freezing: every time the highlight rested 30 frames the picker reloaded the whole character-creator set with that skater
  (`MapTravelRequest::scene_swap`: a viewer restart, about a second with a frozen frame, plus the marquee read). The 2026-10-28 entry
  (HANDOFF "HIGHLIGHT SHOWS THE PRO") already named the hot swap as the proper fix.
- Missing: the picker's swap and Go Skate both required the converted `private/npcs/pros_f|pros/<recipe>.s3skater` to exist, so the
  seven skaters with no converted file (the Deerman, Lizard King, Dem Bones, Reda, Steak, the Skate Ambassador, Dr Pepper) were listed
  (pause_menu_host.hpp enables a row whose recipe is in marquee.big) but never shown, and Go Skate refused them. The day's sweep passed
  `--character` directly and so never went through that check.

The port:
- The highlight rest is unchanged (30 frames, a HOST value: TU3's delay is not traced). After it a worker thread reads the skater:
  `marquee_character` (cache, else the marquee build; bank inputs from Edit Skater's context when it is open, else the worker's own,
  `marquee_worker_banks`), his board (`character_board`: his own, else the stock board) and maps (`skater_material_maps`: the set's
  shared maps, then his own beside him), then `DebugViewer::load_character_swap`, which is the same bundle reader the set's load runs
  (`load_bundles`: the maps in order, the game's own textures in place of the bundles' RGBA). The menu keeps taking input meanwhile.
- When the read is done and the highlight is still on that row, `DebugViewer::replace_character` swaps him in place (Edit Skater's
  path), now also replacing the board (`live_board`, the posed board's CPU copy and its vertex count). A read for a row the highlight
  has left is dropped; the next rested row starts a new read. The set reloads only for a skater the swap cannot take (logged).
- The live joint table is kept (the host's pose mapping is by index). The new skin's joints are renumbered onto it by name, and the
  joints it adds ride on their nearest posed ancestor (`ride_on_posed_ancestor`, which also follows parents that were added). Their
  parents are the presentation skeleton's (`presentation_skin_parents` on the read), so a pro's face joints stay on Head. The
  swapped-in skater is grounded again on the set floor, as a reloaded set grounds him.
- `freeplay_row_model` / `freeplay_model_available`: a row's model is `private/npcs/pros_f/<recipe>.s3skater` even with no converted
  file (the name carries the recipe; the load builds him from marquee.big), and it can be shown when that file exists or marquee.big
  has the recipe. Go Skate uses the same test.

Checks (hidden, muted, no controller, scratch profile; `SKATE3_SCENE_INPUT`):
- 12 presses 8 frames apart: no read while scrolling, one read when the highlight stopped on the Deerman (0.8-1.4 s on the worker), a
  38-69 ms swap on the main thread, no reload. Same shot as the reloaded set (the board too).
- Deerman, then Busenitz, then a row left 6 frames into its read (Koston: dropped), then Jason Dill, then Steak (wrapping past the
  top): every swap in place, Steak the same as his reloaded set. The Legend (the player's model and the stock board) swaps in place too.
- Career, Pause > Free Play (SoloFreeskate), 12 presses to the Deerman, Go Skate: Free Play loads with the marquee-built Deerman on
  his own board (University). The same trip with Busenitz.

## Not done / seen on the way

- Call Skater and other living-world skaters: `living_world.hpp` `Binding::make` gets the stored parents
  (`extra_actor_joint_parents`); a root face joint with no OnBoard bone is set to the actor `base` (line ~283) unless the actor is the
  mission leader (Reda's head bridge). Called pros with a 101 / 97-joint palette will show the same stretch. Passing
  `presentation_skin_parents` there is the same fix (call-skater session's area; not changed here). Called pros also still use the
  converted pros_f bundles and the shared default maps (living world: the bundle's own <name>.s3matx else the shared maps), so they
  wear the default skater's trousers / shoes / skin; `marquee_character()` + its .native.s3matx would fix them the same way.
- The face fix (first section) is at run time and leaves the converted bundles alone; the picker and gameplay no longer read them
  (marquee.big), Call Skater and the leaders still do (research/RETAIL_DIRECT.md "Character models").
- Boards and materials: fixed 2026-11-12 (section above).
