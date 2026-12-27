# Shared project memory

Stable facts and user preferences; current execution state lives in `HANDOFF.md`.
Last reviewed: 2026-10-27.

## Target and approach

- **Hard requirement (user, 2026-11-03): everything must be designed so the whole
  game can be built from a user-supplied Skate 3 ISO or `default.xex` (plus the TU3
  update).** No feature may rely on files that cannot be regenerated from those.
  Rule, checklist and status: `AGENTS.md` "BUILD FROM THE USER'S OWN GAME",
  `tools/installer_manifest.json`, `research/RETAIL_BUILD_PIPELINE_AUDIT.md`.
- Native **C++**, retail **Skate 3 Xbox 360 TU3, Easy**. Physics/feel comes first.
  The long-term goal is 1:1 behavior; it has not been hardware verified.
- Use existing implementations and original Xbox evidence before approximating.
  IDA is installed and licensed at `C:\Program Files\IDA Professional 9.5`.
  Headless analysis is available. ReXGlue's VMX128 decoder is an independent
  cross-check: IDA has displayed extended-register and operand-order errors.
- The user wants one shared handoff usable by both Codex and Claude, maintained
  as work progresses. It must include failures and uncertainties, not just wins.
- **Mission-audit priority (user, 2026-11-05):** mission objective HUDs, ending/result
  screens, rewards/progression, game modes, and timers/game-time behavior are the
  highest-priority audit areas. Record mission-by-mission/family evidence and gaps
  in `research/MISSION_SYSTEM_AUDIT.md`; do not present static handler discovery as
  a passed runtime test. Keep the single current checkpoint in `HANDOFF.md`.
- **Mission-audit depth (user, 2026-11-06):** make the audit practical for starting
  mission implementation and bug testing. Cover mission families and key flows
  broadly, label evidence and unknowns, and avoid spending another day tracing
  byte-level internals when the recovered behavior is already sufficient to guide
  a focused implementation. This is not a byte-for-byte remake requirement.
- For the startup sequence, the user wants close retail experience parity rather
  than byte-for-byte matching. Their friend will supply the skater editor; keep
  the surrounding team/profile flow on PC keyboard input. Default viewer gain is
  2%; honor headless testing when requested and never touch RPCS3. Do not use a
  Sol 6.1 agent unless delegation is truly necessary.
- User prefers Luna for straightforward delegated work, with harder physics,
  native analysis and architecture handled by the primary agent.
- On 2026-10-25 the user requested consolidation to `main`. All four old remote
  feature/physics branches were verified merged and deleted, along with the
  local physics branch. No automatic commits/pushes.
- **Playtest zips are the user's job (2026-11-08):** "dont rebuild the zip idrc ill
  do that ... ill always rebuild the zip". "Put it in the playtest" means refresh
  `build-dist\Skate3Native-playtest` in place (exe, data, BUILD_ID, README "NEW in"
  line, HANDOFF entry). Never run `tools/make_playtest_zip.py` or write a zip unless
  the user asks for one in that request.
- **Test builds live in `.TESTING BUILDS` (2026-11-09):** user: "in future put all alternate builds in
  .TESTING BUILDS\builds and then each testing should make a bat in .TESTING BUILDS called something relavant to
  the build eg the natepoptests would have .TESTING BUILDS\nate-pop.bat". Every build other than `build-main`
  (main's own build, the playtest source), `build-vulkan-debug` (the tools' default build: BUILD_VIEWER.cmd,
  VIEW_STARTUP.cmd, retail_paths.py, shader_math.py) and `build-dist` (the playtest) goes in
  `.TESTING BUILDS\builds\<name>` (configure with `-S <your worktree> -B "<repo>\.TESTING BUILDS\builds\<name>"`;
  no more `build-*` folders in the repo root or inside worktrees). Worktrees stay `..\skate3-<name>`. Each test
  build the user can play gets a launcher `.TESTING BUILDS\<name>.bat` (a short relevant name, e.g. `nate-pop.bat`,
  `cheat-codes.bat`): model it on the playtest's `_internal\launch.bat`, run from the repo root (the exe reads
  `private\` and `work\` from the working directory), point at that build's `skate3_deck_viewer.exe`, and use a
  copy of the save (never `build-dist\...\game_data\profile` itself). When the branch is merged or dropped, delete
  its build folder and its .bat with the branch and worktree. The folder is git-ignored.
  Since 2026-11-17 (user: "make all test builds have sound" / "a global config file in the root of the testing build
  cause i want the same settings for all"): launchers have SOUND (no `--mute-audio`; automated `--hidden` runs stay
  silent) and all pass `--config "%~dp0config.ini"`, the shared `.TESTING BUILDS\config.ini` (the builds' own
  `test-data\config.ini` files are no longer read).
- **Cleanup 2026-11-09:** user: "if its been merged get rid of it and remove all the random builds". Merged
  branches + their worktrees and every stray `build-*` folder were deleted; kept: `build-main`, `build-vulkan-debug`,
  `build-dist`, and the unmerged branches' worktrees.
- **Living world: measure it, and where its animation data is (2026-11-12):** check the population with hidden runs, not
  by eye: `--script-input FILE --script-live` (one tick a frame, the population live; a script of `7200 end` stands
  still) and `SKATE3_LW_DIAG="events=1;snaps=1"` (+ `zombie=1`, `car_ahead=D`, `ped_ahead=D;no_avoid=1`). A stuck
  pedestrian is a `LIVING_WORLD_PED` track that does not move in mode 0; a pose snap is a `LIVING_WORLD_SNAP` line.
  The pedestrian clips, branch windows and speed rows are in db.big `livingworld_entity_animation` (read at run time),
  the pedestrian motion graph is readable XML in miscload.big `data/state/livingworldentities/pedestrian/`
  (ported as code: tools/deck_viewer/living_world_locomotion.hpp). Headless IDA for all of it: `idat.exe -A -L<log>
  -S<symbols>\cheats_dump.py <own copy>.i64` started with `-WindowStyle Hidden` and the `SKATE_SYMBOL_*` variables.
  research/LIVING_WORLD.md "Bug pass 2026-11-12".
- **The ambient AI skaters are the pros (2026-11-12):** TU3 draws its ambient free-skate skaters from the usable
  `characters_marquee` records of db.big (layout byte +9, `Hash_9A19F602E62EC9E0`: the 31 pros, Cuz, Seb; plus created
  teammates and, online, community skaters), not from the generic `ai_skater_NN` (those are challenge characters, whatever
  the group name `ambient_skaters` suggests). The port reads that pool at start-up and builds a cast from
  `content/marquee.big` at run time (the Free Play pros' builder, cache `private/cas/marquee`); do not read
  `private/livingworld/aiskaters` again. An extra actor without its own material maps silently gets the PLAYER
  character's maps (viewer/src/debug_viewer.cpp): check that first when an NPC looks wrong.
  research/LIVING_WORLD.md "Third request 2026-11-12c".

## Reference locations on Manni's machine

Workspace parent: `M:\Skate 3 Modding and saves\Native build`.

| Folder | Role |
| --- | --- |
| `skate 3 cpp` | Active C++ repository, origin `https://github.com/l-S4M-l/skate3-cpp.git` |
| `skate 3 recomp` | Skate 3 Rust reference; read only |
| `skate 2 rust rewrite` | Skate 2 Rust port, workspace version 0.2.8 when inspected; read only |
| `skate 1 codebase` | Partial reconstructed Skate 1 source; structure/symbol clues |
| `Skate3Recomp-Windows` | Existing ReXGlue Skate 3 build/reference |
| `skate 3 data`, `recomp build` | Existing extracted/converted private data and playable package (superseded by `skate 3 files`, research/DEV_SETUP.md) |

The actual Skate 2 tree was copied into its named folder during the 2026-10-25
review; an earlier observation of a stale C++ copy no longer applies.

## Developer setup: game files and no private inputs (2026-11-17, research/DEV_SETUP.md)

User rule: a GitHub clone plus your own game files must be everything a developer needs; nobody shares files outside
GitHub. Your files go in the ignored `skate 3 files\` (ISO / extracted disc, Title Update, DLC); `SETUP.cmd` hashes them
(`tools/setup/known_files.json`), extracts them unchanged into `skate 3 files\prepared`, fetches the pinned ReXGlue
disassembler source into `.deps\`, and builds / tests the `game` preset (`build\game`). The game and the build map
`default.xex` + TU3 with the in-repo XEX2 reader (`xex/`, research/XEX_READER.md): no ReXGlue SDK, no `rexruntime.dll`. The build makes the TU3
transcriptions and native world / shadow shaders into `build\<preset>\generated` (no more stale `src/generated`); the game
builds its stock tree and skater / board / camera profiles at startup into `local\cache
etail` (deck viewer PROFILE
`retail`); your own files (saves, profile, career progress, icon, online key) live in `local\`. Worktrees: set the env var
`SKATE3_FILES` to one prepared `skate 3 files` instead of junctions. Never add a read of `private/`, a sibling folder or an
absolute path (ctest `no_new_private_reads`). Both disc editions (media IDs 1488D4E4 and 5C087C2C) give the same TU3 image.

## Save files (2026-11-01)

- The port's profile is a real Skate 3 `SKATER.P` (`assets/profile_save.hpp`), the same payload on Xbox (MC02-wrapped,
  inside a console-signed STFS `ALIAS_SKATER` package) and PS3 (bare). Overview, code map and how to add a system:
  `research/SAVE_FORMAT.md`. Every component has a lossless typed codec and a documented `on_*` hook (`save_hooks.hpp`).
- The game's loader matches the top-level groups in registry order, lock step: never drop or reorder a group.
- Sample saves (read only, the user's): `M:\Skate 3 Modding and saves\logos\THE NEW WEBSITE\saves` (PS3 profiles),
  `...\xbox modding` (Xbox packages, `SPARK_SKATER`), `...\ps3 modding` (PS3 savedata incl. REPLY / CFOTO); ctest
  `memcard_save_tests` runs over them. Test with copies only.

## Skate 2 reference: what to remember

See `research/SKATE2_REFERENCE.md` for the inspected source map and limitations.

- Its source identifies the **17 January 2009 Skate 2 Xbox debug build**
  `sk82_na_m.xex` as its main reference. These addresses are not Skate 3 TU3 VAs.
- Particularly useful next: six-joint board construction, truck transforms and
  drives, attached-part mass, Horus contact/joint/drive ordering, and input history
  flowing through animation into queued forces. Search these before starting a
  fresh Skate 3 implementation, then verify against the Skate 3 image/data.
- `docs/evidence/drive-normalization-source.md` describes a pre-Build drive-frame
  normalization stage. This is a concrete investigation lead, **not an explanation
  yet** for our default-policy drive-builder scaling mismatch.
- Read integration caveats in each module: several inspected functions still
  explicitly say they await scheduling/admission or are unregistered drafts.
  Source presence and focused tests do not prove a path is used by the live game.
- Its README calls it work in progress. Playable online uses **replacement
  replay-frame netcode**, not the original deterministic input lockstep. Do not
  store the user's near-100% estimate as a measured result or assume original
  networking parity. No runtime/online validation was performed during review.
- The checkout carries an MIT license. Preserve applicable attribution/notices
  if source is reused; that license does not turn external game assets into
  redistributable project files.

## Existing C++ boundaries

- Isolated native body/contact/feature/world-query kernels, joint/drive passes
  and optional generated row builders exist. Do not rewrite them from scratch.
- The free-deck lab and rendered/XInput playtest are distinct. The rendered
  playtest still uses provisional movement/push guards. The seven-body solver is
  now connected in DeckLab and the physics-owned deck viewer, not that controller.
- Board topology is implemented in the lab: deck, two trucks, four wheels; six
  joints and two truck drives. See `research/BOARD_ASSEMBLY.md`, `research/JOINTS.md`
  and `research/BOARD_PRIMITIVES.md`. S3DECK03 now optionally adds the separate
  static animated-target hook and recovered jump routines. Physical-skater
  candidate steps1–7 now exist (data,26 bodies,spawn,22 joints,48 drives,
  shared live solve/world contacts and physical COM publication into the pop).
  Physics is set aside for renderer work; resume research/PHYSICS_RETURN.md.
  See PHYSICAL_SKATER.md,SKATER_JOINTS.md,SKATER_DRIVES.md and
  SKATER_SOLVE.md. V3 includes joint free-mode flags;
  V4 adds21 standalone drive attributes absent from the raw layouts;
  nearest physical ancestors come from the actual rig hierarchy.
- Drive mode5 uses native fused fmsubs for endpoint differences and shares one
  invocation counter between LOCAL/ROOT. Rust's split subtraction is an explicit
  differential policy; do not change native arithmetic to force a match.
- Normal board group4/skater group5 exclude own-board contacts in native
  TU3 collision masks; don't force feet/deck contacts. Self-culling constructor
  input stays explicit until live owner+8227 is recovered. VIEW_SKATER.cmd
  now poses the skinned skater with the stock ActionGraph/MotionGraph
  (tools/deck_viewer/graph_skater.cpp; observation table in its README) through
  the HOST deck-locked carrier. Native root/IK remains incomplete.
  (2026-10-28: skeleton root and foot IK are now ported: skeleton_root.hpp,
  foot_ik.hpp; the post-physics IK pass moves live skater parts, so physical
  COM / pops shift by millimetres. `--host-foot-ik` is the comparison path.)
  VIEW_DECK keeps the existing board-only mode; H toggles physics volumes.
- User wants the existing Low camera on by default, behind the board. Deck and
  skater viewer now opt into it, binding to deck7/free-deck1 rather than wheel2.
  Heading follows deck +Z, not the sideways skater stance; existing friend
  camera math/tuning reused. L toggles; --standard-camera opts out for inspection.
- Board/skater display poses interpolate previous/current completed physics
  ticks using accumulator phase (one tick presentation buffering). Camera target,
  retail board,debug rig and arrow must use that same phase; don't return to
  raw60Hz snapshots at higher render rates. This is HOST presentation only,
  not native physics/tuning. --raw-poses provides a comparison path.
- Extra capsule followers82BE18B8 use recovered60-scaled displacement and
  native82BD3D90 cap40; no extra guessed hold forces. Targets are inputs;
  physical record/COM publication is now connected after the shared solve.
- Correction: Rust reciprocal_sqrt::estimate ALSO forwards exact1/sqrt.
  Do not inject native estimates into a Rust-policy preparation diagnostic.
  Earlier3888-word drive differential was before preparation, not compiled rows.
- The ollie COM export must compose **RIG_TPOSE** before hierarchy/physics-part
  mapping. Raw motion keys alone falsely put COM below the board; do not fix
  this with an axis flip or height constant. See `research/OLLIE_POSE.md`.
  S3POSE03 adds24mapped parts to the provenance-bearing samples; the older
  S3POSE02 export is retained privately. Stock board pose drives the hook;
  physical skater COM feeds the pop when attached. Graph sequencing/world
  carrier and other missing skater observations remain explicitly provisional.
- Processed+592's native owner is the PHYSICAL skater COM, not animation COM.
  It is connected through SkaterAssembly::observe; the board-only path still
  uses HOST animation COM. Do not revert the attached physical skater to it.
- Raw reference-decoder RIG_TPOSE has scale; native joint/spawn candidates
  produce up to5.74mm initial anchor separation. Explicit rigid test inputs
  meet. Recover initialization-pose ownership; do not invent normalization or
  anchor offsets to hide it. See SKATER_JOINTS.md.
- On 2026-10-25 the complete free board passed simultaneous four-wheel support
  and repeatable 1200-tick trajectories in Release/Debug (15/15 suites each).
  This is candidate evidence, not hardware verification. The optional older
  drive-builder arithmetic mismatch remains open.
- DeckLab's viewer now renders the hash-checked retail fallback deck/trucks/
  wheels from owned Xbox archives. See `research/BOARD_RENDER_ASSETS.md`.
  V3 now carries original bone bind frames and owned physics_skeleton settings;
  see `research/BOARD_POSE_CONTROLS.md`. Render-only wheel spin projection fixes
  the physical/visual axle mismatch. Truck posing uses the recovered common -X
  axle reference; the earlier constructor-rest override was wrong and buried a
  wheel by about24mm. See `research/WHEEL_GROUND_CONTROLLER.md`. Full animated
  carrier/wobble remains absent. XInput is now the default board test input:
  LS steer, A/X push, B brake, Back reset, Start pause, RB step, Y arrow.
  Cyan marker shows deck +Z forward; U toggles it from keyboard. Held arrows
  remain secondary fixed-step HOST TEST push/steering through native drives;
  they are not the retail controller. J toggles an approximate contact shadow.
  Do not guess physics changes to fix render poses.
- TU3 candidate provenance remains unresolved: base media ID `1488D4E4` versus
  update reference `5C087C2C`, plus the post-loader signature warning. Matching
  reconstructed outputs are candidate evidence, not Xbox verification.
- Old `docs/rendering/HANDOFF.md` includes historical machine/branch assumptions.
  Root `HANDOFF.md` supersedes its current-state instructions.
- Compiled character pixel equations now run by default for the current retail
  appearance. Hair needs continuous strand alpha in two opposite-cull blended
  color passes with depth writes off; don't apply the GLB's inferred0.5 MASK
  cutoff. Native profile word11 selects this route; keep hair separate from
  opaque/generic blend indices. See docs/rendering/HAIR_COVERAGE.md for reference
  evidence and unverified S3/MSAA/stencil state. No invented dither pattern.
  L cycles existing Low/standard follow/free cameras (Low default);
  free detaches, including F and follow(nullopt). Physics/camera tuning unchanged.
  Native diffuse now stays original: recipe base/highlight floats are separate
  inputs, not an RGBA8 bake before shader squaring. S3 v6 records/IDs are verified;
  upload mapping follows the Skate 2 reference pending S3 CPU writer recovery.
  Live exposure/world SH probes remain unresolved; current shadows are in research/SHADOWS.md; do not mistake authored
  default g_charattributes exposure for the original runtime value. See
  docs/rendering/CHARACTER_INPUTS.md. Hair uses UV1 for alpha and UV0 for diffuse/normal;
  preserve both signed streams. Old installed GLBs omit TEXCOORD_1: use glb_to_skater's explicit
  RX2 recovery options (docs/rendering/HAIR_UVS.md). Never duplicate UV0 for hair.
  Character lightmap_uv storage carries the second UV; do not apply the world's
  abs convention to it. No vertex/bundle ABI change was needed.
  See docs/rendering/NATIVE_CHARACTER.md. Private generated include
  and S3MATX input bank must stay ignored and be regenerated together. Native
  equation preservation does not establish pipeline parity: S3 color upload mapping,
  default SH, incomplete native vertex/skin bridge, shadow state and sampler/target state
  remain explicit. --approximate-character selects the old comparison path.

- Drifty pause-menu/Challenge Map and scene MSAA are integrated. Deck/Skater
  defaults4x MSAA; --no-aa disables it. Start/Tab opens the menu. UI/blur remain
  single-sampled. tools/prepare_pause_menu.py builds ignored work/retail-ui from
  owned BIG archives; frontend data and generated shaders must stay out of Git.

- Character V5 bundles preserve original RX2 full-float tangent/binormal streams; never overwrite them with UV/SNORM reconstruction. See docs/rendering/CHARACTER_FRAMES.md. Debug inspection camera is independent of the gameplay shadow camera; Drifty owns current physics work.

- World shader equations and inputs: docs/rendering/WORLD_MATERIALS.md. Owned
  material effect/m_params select nine original programs; no guessed specular
  knobs. Generated world_native.glsl stays ignored. Converted frames contain B,
  not T; reconstruct the correct world frame. Native ALU uses original UVs and
  fetch wrappers account for converted texture-row flips (runtime atlases do not).
  Foliage30/255 is a PROVISIONAL Skate 2 reference state, not recovered TU3;
  --legacy-foliage restores the package cutoff and --legacy-world compares the
  old world path. (2026-10-27: the user lifted the "Drifty owns physics" rule;
  physics edits are allowed in this repo.)

- Sky/postFX: docs/rendering/SKY_POSTFX.md. Preserve the recovered final scene
  multiplier1.41 (postfx_fast_uberPS bits3FB47AE1); material native PS outputs
  need that step. Sky geometry/panorama/sun are owned assets, regenerated with
  tools/prepare_retail_sky.py. Native trees need authored g_ViewDotLight, not
  generic foliage lighting. World baseline2.5 is fixed reference/authored max,
  not live exposure. Default LUT selection remains unresolved: requested
  cc_financial.rgb absent; cc_petes.rgb stays opt-in --shipped-colour-cube.
  Bloom runs before UI/FE blur, with original threshold/intensity inputs.

- World districts and streaming (2026-11-10, branch world-streaming; research/WORLD_STREAMING_TEXTURES.md sections 8-9): the game
  runs a district from the retail world stream (content/worldDIST_<map>.big or the DLC pack): geometry, materials, lightmaps,
  frames, collision, rails, start and textures (stored DXT / 565 / 8888 with the game's mips, Vulkan BCn) are read at run time by
  assets/world_district.cpp; a map path `<District>.skate` only names the district (the file need not exist). The converted
  .skate is a HOST fallback behind `--skate-package` (field-identical for all 10 base districts except environmentsimple frames,
  which natively all take their stored RX2 frame). TU3's Tex stream swaps high-resolution copies in around the skater (4 nearest
  100 m Tex cells, each read whole on request; no index, no cache file). Collision and geometry stay resident (HOST).
  `--no-world-textures` keeps the package's RGBA for comparisons. Time load / pipeline numbers WITHOUT `--validation` (the layer
  adds ~1.3 s to the map pipelines); count validation messages in separate runs. New code that needs a district map should test
  `viewer::map_available(path)`, not `std::filesystem::exists(path)`.
- g_fAnimationTime (2026-11-11, merged a083058, research/UV_SCROLL_TICKER.md): `FrameParams::water_time` IS TU3's g_fAnimationTime
  (XBox2GraphicsMan+0x443D0), one clock for the water, the vertex-shader UV scroll of `scrollincandescent` materials (University's
  stadium ticker), the treeanimate sway (research/TREE_ANIMATION.md) and, when ported, vertexanimate. It steps
  by Sk8::WorldPresentation::Update 0x82791628's rule (render::world_presentation_step) from the host's 60 Hz tick count + pose alpha
  (`DebugViewer::set_presentation_clock`), so it stops while the game is held. A new host that draws the world should set that clock
  (without it the viewer falls back to real time). Its .y is db.big rendering / tree field 0xA5EBB314832D0BBB (1.0), read at run time.
- Map pipelines and load times (2026-11-11, branch `loading-times`; research/LOADING_TIMES.md): every visual map uses ONE
  fixed descriptor layout (16384 textures / 64 environment cubes, spare slots white); its 11 map pipelines compile once per
  build / driver, starting when the renderer is created (~21 s with an empty cache on the RTX 4070 Ti SUPER, ~1 s from
  `private/vulkan-map-*-L16384x64.cache`). Do not size the map layout per map again: each new (textures, cubes) size
  recompiled all eleven (the user's intermittent "loading takes ages"). TU3 loads shaders_final.big once at boot (render init
  0x826DD6B8 -> 0x8280A0C8). `SKATE3_LOADING_AB=old` gives the old loading behaviour for A / B; `SKATE3_TEST_TELEPORT=
  "FRAME:fe:id;..."` drives Challenge Map travel in hidden runs (`list` prints the ids); `LOAD_TIMING ... first_frame
  from_request_ms` is the request-to-first-frame time of each scene.
- Back-face culling (2026-11-04): TU3's cull state is per effect / technique / pass, never per material (research/CULLING.md).
  World effects cull back faces (Xenos cullmode 5 = VK BACK here) except tree / treeanimate / vertexanimate / trafficlight /
  park alpha test; `environmentsimple.alphatest` DOES cull, and the user chose to keep that (no host two-sided exception,
  2026-11-04). Shadow technique = FRONT. Hidden-run GPU_TIMING needs
  SKATE3_SWAPCHAIN_IMAGES=8 (else frame_ms includes the swapchain-image wait) and A/B interleaving (GPU clocks drift).

## Skater hands (2026-10-28)

Fingers are TU3's blend-pose path, not a HOST curl: body clips carry LEFTHAND /
RIGHTHAND / FACE pose-id streams, the animation tree writes a BlendPoseBuffer
(DispatchHandsFaceAnim 82593318) and SetUpBlendPoseStream 82592C90 blends the
hand banks' 62 POSES on RIG_TPOSE. RAW compressed rotations are
RawDiscretize::QuatDecompress 8258AD20 (r = low 11 bits / 2047, not the middle
field). The finger skin needs the S3SKTR06 export (RX2 joints, weights, inverse
binds). See research/HAND_ANIMATION.md; `--host-hands` keeps the old HOST curl.

S3SKTR06's 12 helper / twist joints (ArmTwist, ForeArmTwist(1), ShoulderHlp,
UpLegTwist, UpLegHlp) are not in any animation bank: TU3's presentation derives
them every frame (82474A80 from 8278CBA0; twist ratios from Attribulator
`animation` / `twistbones`; bind = SkaterPresentationDB RIG_TPOSE). Leaving them
rigid makes the butt poke out of the jeans in a crouch. Viewer: `==== helpers ====`,
`--host-helpers` for the old rigid look (research/HAND_ANIMATION.md "Helper and
twist joints").

## World shader bridge (2026-10-27)

See docs/rendering/WORLD_FIXES_WATER.md. Native non-tileable decals must clamp;
repeat produces stair-triangle stains. Alpha-tested spherical shrubs use
environmentsimple.alphatest, require only diffuse/lightmap, and use the simple
VS layout(position at o1, fog at o2). Their old guessed0.5 mask was thinning
coverage;30/255 remains a provisional S3 raster policy. Original water programs
and TU3 PCA table hashes are documented there. Bank layout is now64words/material;
regenerate private world_native.glsl with matching source. Frame/water sidecars
have public owned-data regeneration tools and remain private. Drifty owns physics.

## Supplied Skate 3 annotation databases (27 October 2026)

On frdri's machine, `G:\Skate 3 recomp\s3 partial debug symbols` contains two
IDA databases and their input XEX. Treat them read-only. The fuller database has
substantial type information as well as method names; see
[PARTIAL_DEBUG_SYMBOLS.md](research/PARTIAL_DEBUG_SYMBOLS.md) and
`private/symbol-research/README.md`. Offline inspection works even though the
local idalib initialization exits2. Original IDB input hashes match the supplied
XEX; mapped code/data aboveoffset1000 match our earlier image exactly.

Names/types are supplied annotations, not automatically compiler-verified truth.
Some data labels conflict with original bytes and some enum definitions omit
retail additions. Verify field-name hashes, native function boundaries, callback
registration and actual values before transferring behavior. Float literal
names are a known trap (2026-11-07): 43 of the 254 `__real@XXXXXXXX` names do
not hold the value they spell (0x82257308 `__real@40a14518` is 4.0, not 5.04;
0x8206D108 `__real@4e6e6b28` is FLT_MAX, not 1e9; 0x820B4124 is 12.0, not 11.0),
and Hex-Rays prints the name. Read every constant from the TU3 image (`build\<preset>\generated\tu3\tu3-mapped.bin`,
base 0x82000000); the stale list is research/private/tu3/symbols/stale_real_names.txt (checker check_real_names.py). The old826004A8
crossbar handler lead is withdrawn by new boundary/symbol evidence. The user's
physics cleanup remains in force; symbol availability is not authorization to
restore archived physics implementations. All original/derived payloads stay
ignored and local; no commits/uploads without explicit instruction.

## Worlds and DLC (2026-11-03)

- 17 loadable worlds (10 base + 7 DLC), all reachable as TU3 travels: research/WORLDS.md. The world table is data
  (`world` collections of db.big + each DLC pack's db -> private/missions/worlds.tsv); never hard-code district lists.
  Base maps come from the recomp install's maps/, DLC maps from private/maps/ (reference converter, read only).
- DLC packs: Xenia-extracted `.big`s at `M:\Skate 3 Modding and saves\xbox modding\Skate_3_DLC_(Xenia)\0000000000000000\454108E6\00000002\<hash>\`
  (STFS originals in `skate 3 data\dlc`, byte-identical). Catalogue: research/DLC_CONTENT.md; exporters tools/dlc/ and
  tools/mission_data/export_dlc.py. Edit Skater reads them at run time (assets/src/cas_sources.cpp, cumulative cas_db _015).
- Promo-code CAS items are always unlocked as a PORT POLICY (assets/include/skate3/assets/cas_unlock_policy.hpp), at the user's request
  (the codes are no longer sold). Not retail behaviour.

- 2026-11-05 (branch `skate3-scoring`): trick scoring must match TU3 1:1 (competition use). The engine is a port of TU3's
  ScoreModule (0x82DA14A0..0x82DB0E00); tunables are read from the vault layout images at TU3's own offsets, base scores
  per lower-cased scoring_trick collection name, and the scorable table (0x820862A8) from the user's TU3 image
  (mapped from default.xex + TU3 at run time). Keep TU3's float order (fused ops, fsel, truncation). Rules, evidence and open
  inputs: `research/SCORING_1TO1.md`.
- 2026-11-13: that older `skate-audio` build is NOT Wispp's Skate 2 Rust rewrite (`..\skate 2 rust rewrite\crates\skate2-audio`), which the user told us to follow for the sound engine ("Sound" section at the end of this file).
- 2026-11-02: user said the Rust skate-audio build is "way off" and must not be used as an audio reference. Use the retail binary (IDA on a scratch copy of the TU3 i64), retail data files and retail captures instead.

## Mission audit merged scope and preservation rule (2026-11-07)

The user merged the active mission-system audit with the attached master mission architecture/reconstruction/parity specification. The unified target is the complete retail **single-player** mission/career experience: audit, then implement evidence-backed gaps and verify observable behavior. Multiplayer and Party Play are excluded from implementation/parity for now; inspect shared behavior only where a single-player path depends on it or compatibility requires it. See `research/MISSION_AUDIT_SCOPE_MERGE.md` for scope, deliverables crosswalk, current gaps and phased roadmap. The original attachment is specification, not evidence about retail behavior.

**Never delete or overwrite any existing mission-audit text by accident.** The master audit, shared `HANDOFF.md`, and this memory record are append-only. Correct old facts with a dated appended correction, preserving the old statement. Before editing, run `tools/mission_data/snapshot_audit.ps1`; after editing run `tools/mission_data/verify_audit_preservation.ps1 -SnapshotDirectory <verified-snapshot>`, then whitespace/diff checks and a post-edit snapshot. Never prune or overwrite timestamped audit backups. These local copies do not protect against loss of the entire disk/backup directory. The earlier reported ~300 KB uncommitted audit body remains unrecovered; never claim the current reconstruction restores it.
## Mission-audit scope and preservation rule (user, 2026-11-07)
- Unified objective and roadmap: `research/MISSION_AUDIT_SCOPE_MERGE.md` merges the existing active audit with the user-supplied “MASTER MISSION SYSTEM AUDIT, RECONSTRUCTION & RETAIL PARITY” prompt. Keep the user's existing priorities (HUD/objectives/results, rewards/progression, modes/timers, signup/spawns/events, FTL, Death Race, indicators/splines, DMOs and retail build provenance) and extend through evidence-backed implementation and observable verification for the complete single-player mission experience. Multiplayer and Party Play implementation remain out of scope.
- **Never delete, truncate, replace or regenerate over any existing audit finding.** Before editing `research/MISSION_SYSTEM_AUDIT.md`, `HANDOFF.md` or `PROJECT_MEMORY.md`, run `tools/mission_data/snapshot_audit.ps1`; make additive edits only; run `verify_audit_preservation.ps1 -SnapshotDirectory <snapshot>`, `git diff --check`, then create a post-edit snapshot. Keep every backup. Correct old statements by appending a dated correction that references them. If preservation verification fails, stop and restore from the verified snapshot before proceeding.
## Mission audit preservation (user instruction, 2026-11-07)

The mission audit scope and implementation objective are consolidated in research/MISSION_AUDIT_SCOPE_MERGE.md. **Never accidentally delete, truncate, replace or overwrite existing audit content.** Keep the mission audit, shared handoff and project memory append-only; record corrections as dated addenda that preserve the original. Snapshot before changing these records and verify the full prior text remains present afterward with tools/mission_data/verify_audit_preservation.ps1. This rule is a hard part of the active mission goal.

## Text entry (2026-11-12)

- RULE (user, 2026-11-12): any UI that needs typing uses the one text-entry framework. Do not add per-screen key handling and
  do not type on a menu screen. The framework is three parts:
  - `assets::TextEntryPopup` (pause_submenus.hpp): the port's stand-in for TU3's keyboard state 46 (which shows the console's
    keyboard), on the retail `popup/sk8popup` movie, drawn over the screen that asked. A accepts, B cancels.
  - `assets::TextEdit` (assets/include/skate3/assets/text_edit.hpp, ctest `text_edit_tests`): the editing behind it: caret,
    selection, clipboard, length limit, valid characters.
  - the key queue: `Win32Window::set_text_keys / consume_text_keys / text_clipboard` (through `DebugViewer::set_text_input /
    consume_text_keys / text_clipboard`): characters (WM_CHAR, so the user's keyboard layout) and editing keys in the order
    typed, with Windows' key repeat.
- Users today: Extras > Enter Cheat Code (`ExtrasScreen::code_popup`), Edit Skaters' team name and teammate name
  (`TeamManagementScreen::name_popup`), Create > Save Park (`PauseMenuHost::save_park_`). The new career's team / profile names
  (`skate3_startup_viewer`, viewer/src/startup_preview.cpp) keep their own framed sk8popup rows but edit through the same
  `TextEdit` and key queue.
- Adding one: recover what TU3 passes `FrontEndState_Keyboard::SetData` 0x826397D8 (r4 title, r5 text, r6 callbacks instead of
  flow messages 124 / 125, r7 accept callback, r8 cancel callback, r9 mask, r10 length, stack byte "an empty text is accepted";
  masks 0 / 1 take the localized `ALL_VALID_ALPHANUMERIC_CHARACTERS`; table of the recovered callers in
  research/PAUSE_SUBMENUS.md "Text entry"). Give the screen a `TextEntryPopup*` it opens, updates, draws after itself and routes
  A / B to (as `ExtrasScreen` does), create the popup in `PauseMenuHost::build`'s sk8popup block and add it to
  `PauseMenuHost::typing()`. The deck viewer's one keyboard block and the `--menu-input` actions (`type=`, `key=`, `paste=`,
  `enter_code`) then work for it with no further code.
- HOST parts (TU3 leaves the editing to the console keyboard): the caret shown as `|` and a selection as `[...]` in the popup's
  one text line (none of the three is in TU3's valid set, so they are never mistaken for typed text), ASCII only, the valid
  characters checked per key instead of TU3's popup 0x107 after accept.
- Testing: hidden runs cannot press keys, so drive entries with `--menu-input`; its `key=copy / cut / paste` and `paste=TEXT`
  use a clipboard of the script's own. Never read or write the user's clipboard from a test.

## Confirmation menus (2026-12-01)

- RULE (user, 2026-12-01): "any confirmation menus should be immidiatly interactable": every confirmation or choice popup takes input from the
  frame it opens, never only after its intro animation. `assets::ChoicePopup` (pause_submenus.hpp) does that; `PauseMenuHost::confirm_crossbar_row`,
  `show_park_popup` and the end page's `open_end_popup` use it. A new confirmation uses it too, or does the same.

## Replay Editor (2026-11-06)

- Create > Replay Editor is a port of TU3's ICELITE take editor (FE state 12, FEReplayMenu natives): evidence, addresses
  and R / I / H / M labels in `research/REPLAY_EDITOR.md`; code in `assets/src/replay_editor.cpp` (edit model, cameras,
  timeline overlay) and `viewer/examples/replay_host.hpp` (5400-sample recorder with presentation timestamps, TU3 blend
  rules, ICE camera -> FreeFlyCamera). The recording is cleared when the editor closes (StateReplay leave ResetSystem).
- Apt custom controls (a clip whose load event sets `_type`) draw in their own display-list slot, as TU3's render list does:
  override `AptHost::custom_control(type, draw)` (the replay timeline "CustomTimeline" does); never draw them as an overlay
  after the whole movie, or the movie's art above the control ends up underneath. TU3 draws no geo LINE units.
- Testing it: hidden runs present at ~30 fps and the sim runs on real time (`--screenshot` fixes only the editor dt), so
  scripted rides are not frame-exact run to run. The branch's F8-ride hooks (`--f8-replay`, `--f8-test-at`,
  `--replay-test`) did not survive the merge into main (2026-11-08): main had removed the F8 replay with the playtest
  debug keys, and the flags are now ignored. Drive the editor with `--menu-input "FRAME:action,..."` instead (`replay`,
  `rpad=HEX;LT;RT;LX;LY;RX;RY;FRAMES`, `quit`, at absolute presented frames).
  `--replay-trace` prints one REPLAY_FRAME line per editor frame, `SKATE3_REPLAY_SHOTS=DIR|N,...` saves screenshots at
  editor frames and `SKATE3_REPLAY_DEBUG=1` prints the camera collision per frame.
- Back (PS Select) during play opens the editor as TU3's FE pre-handler 0x825EB998 does (same Flow message 144 as the hub row,
  no hub under it, needs >= 150 recorded frames; gates in research/REPLAY_EDITOR.md section 1, `PauseMenuHost::back_replay_refusal`;
  `--replay-trace` prints BACK_REPLAY open / refused lines). Scripted presses: `--menu-input "F:pad=back/N"` (the menu's pad) or a
  virtual PS pad, `--virtual-pad dualsense --virtual-pad-input "FROM-TO:select+cross,..."` (poll() frames; replaces its default script).
- TU3 has two Replay Editors (2026-11-11, branch replay-camera-menu): with the Skate.Create DLC product `CCF0007` granted
  (`data/unlocks/creator0_product00000000.unlock` in `creator_00000000.big`) it loads `replay2/replay_editor3` + `replay_help2`
  from that pack and runs the `sub_82518AD0(.., "CCF0007")` branches (channel tabs on Y, "Camera" / Speed / Shake / colour panels,
  X = menu, B = quit); without it the stock `replay_editor2` "Pro Edit Menu". Retail with the pack (the user's setup and the
  playtest, which ships every DLC) shows editor3: research/REPLAY_EDITOR_SKATE_CREATE.md. While the editor is on, TU3 renders with
  post-effect set 4414 (the park set-286 passes; port: `FrameParams::ice_postfx`), the colour channels feed the visualfx colour matrix,
  Tint is a scene quad under the UI, and Replay Settings (Green Screen / visibility) are RenderMan flags (`DebugViewer::set_replay_look`).
  Pass `--menu-input` scripts with
  `rpad=` from PowerShell, not through `cmd` arguments (cmd splits them at `;` and `=`); `--replay-trace` must not be the last
  argument (the parser then asks it for a value).
- FE text: in a multiline Apt text field `^` is a forced line break (TU3 FE text builder 0x82CA14D0, gated on
  AptAllocateStringParameters.bMultiline, not bWordWrap); `AptInstance::text_lines` follows it. A `RetailScreen` whose movie
  reads native state only in its constructor can set `rebuild_each_open_` to load the movie per open, as ScreenManager does.

## Follow leader stance facts (2026-11-10, Claude; research/follow_mission_animation/22, 32, 33)
* AnimationState starts GOOFY; set_natural_stance(0) toggles bits 31 and 30. board_flipped = bit31 != mirrored. Skeleton root = recorded deck turned 180 degrees while bit 31 is set.
* Line node flag bits: 0x01 recorded board_flipped, 0x02 crouch, 0x04 air, 0x08 off-board. Retail steers to the EFFECTIVE deck (82453A58: X / Z negated on 0x01).
* Route links are separate recordings: at a seam the raw deck can turn 180 degrees while the effective deck is continuous; read such a link turned (deck + flag bit 0) so the leader's deck stays continuous.
* Retail pushes while fakie (GetPushDirection negates the deck Z while IsRidingFakie); HoldPattern is only for swapped tricks; SkaterFacePres holds one face pose per character.
* Console check without starting the game: `skate3_npc_line_replay . ../data private/menu/tu3-mapped.bin regular <ftl ids>`.

## World DMOs (2026-11-10, Claude; research/WORLD_DMOS.md)
* The open world's own placed props (benches, bins, newspaper boxes, vending machines) are the tDMOData (0x00EB001D) of each `content/worldDIST_<District>.big` cSim cell: University 479, DownTown 800, Industrial 180. Table `private/livingworld/world-dmos.tsv` from `tools/livingworld/export_world_dmos.py`; the viewer spawns them at map load (`world_dmos` in tools/deck_viewer/main.cpp) as live props with a locator, frozen in the DMO pool.
* A streamed DMO's locator id is its tDMOData entry +0x60 (`id_a`), RECOVERED from GetStreamedLocator 82C50888; the SKATER.P persistence records are keyed by it and win over the authored spot. The +0x68 guid is what waypoint groups reference.
* Console check: `skate3_mission_dmo_check ../data/content/parkassets.big private/livingworld/world-dmos.tsv University` (479/479 resolve).


## Active mission implementation scope (2026-11-10)

- User requested the early career mission chain through the skate.Park editor challenges. Scope includes the first four University missions, the post-Shingo transition to Movin' On Up and DIY Skate Park, and all challenges in skate.Park / editor worlds. Do not launch the game or viewer unless asked. Preserve the shared audit by appending only and snapshotting before audit updates.

## Startup mission HUD follow-up (2026-11-10)

Get Your Trick On (`photo_univ_08`) has a retail-authored objective call to `ObjectivePoints.IsSequenceNewlyCompletePoints()`. The runtime now maps it to the one-tick `sequence_points` event from the score feed; this is INFERRED and requires retail runtime comparison. Audit detail is in `research/MISSION_SYSTEM_AUDIT.md`, section â€œ2026-11-10 startup-chain implementation: Get Your Trick On sequence event.â€
## Mission result HUD host fix (2026-11-10)

Before clearing its runtime on completion/failure, MissionHost now preserves the retail authored central message and success/failure audio hook so the existing hudcentral movie can display them after teardown. The end-screen delay/options remain provisional and this path still needs user-visible verification. See `research/MISSION_SYSTEM_AUDIT.md` for build evidence and limits.
## Sequence-gated mission HUD rows (2026-11-10)

The objective HUD host now represents mode-5 rows as inactive until the score feed reports an active sequence, while keeping completion latched separately. This is INFERRED from the candidate TU3 activation mapping; native indexed-state writer and in-game visibility are still unverified. See the latest startup-chain HUD section in `research/MISSION_SYSTEM_AUDIT.md`.
## Start Park native stream census (2026-11-10)

The retail Start Park Pres stream has 6 model arenas, 55 meshes/materials, and 45 textures; Sim has 18 arenas including 6 model/instance/collision groups. Native parsing works, but no first-party assembler joins those to a playable SkateMap yet. Details and reproduction command are in the latest Start Park section of `research/MISSION_SYSTEM_AUDIT.md`.

## Particles (2026-11-11)

- TU3 has one particle system; its catalogue is the leaf `particleeffects` collections in db.big and effects are created by the
  collection's `type` field, not the enum names (type 9 = `splash`). No sparks / rain / exhaust / HoM / HUD particles exist.
  World-placed emitters (record 0x00EB001C) have no placements in the base game. Evidence, port map and gaps: research/PARTICLES.md.
- The IDA symbol types for AudioSurfaceMap-adjacent records drift: AudioPresentation::SkaterData is 544 bytes in TU3 (type says
  512) and PhysOut_Collision fields after +0xCC0 sit 0x20 later than the type says. Trust code offsets over symbol layouts.

- Career chain (2026-11-11, research/CAREER_CHAIN.md): objective activation follows challenges.ObjectiveFlow (attrib CE53161A0E754F51, TU3 82C6D168); the objective list under attrib ECAEB8E619A68AF3 is the hint list (presentation only), the real FailureObjectives key is 40D40861DD9A6CC6. APT PushByte is signed (hudtutorial's 246 / 236 are SetState -10 / -20). Mission bundle is S3MIS020 (prepare_district.py --all-worlds).

- Mission bundle must be S3MIS020 (2026-11-11): tools/private_build_bundle.py imports missions/University.s3mission from the team pack and can overwrite it with an older format; the viewer prints MISSION_BUNDLE WARNING. Regenerate with prepare_district.py --all-worlds. Retail FTL failures are FailureObjectives (attrib 40D40861DD9A6CC6): PCU >= 100 m, Shingo >= 50 m.

- Team bundle import (tools/private_build_bundle.py) also replaces src/generated/world_native.glsl and character_native.glsl with the pack's copies: after an import re-run `python -B tools/generate_world_shader.py "G:/Skate 3 recomp/private/shader-math-20261110" src/generated/world_native.glsl` (47 programs; the pack's 45 lack the incandescent signs, which then draw magenta) and prepare_district.py --all-worlds for the S3MIS020 mission bundle. Playable copy for the user: G:\Skate 3 recomp\Skate 3 Playtest\Play Skate 3.bat (exe + rexruntime.dll copied from work\audio-focus-build; runs from the repo).

## FE movies and the park editor: rules found on park-editor-ui (2026-11-13)

- FE text fields (research/FE_TEXT_FIELD_RULE.md): TU3's Apt text renderer 0x82CA14D0 draws a string that starts with `#` as a
  literal and ANY other string as a localizer id; an unknown id is a blank. So retail never draws authored placeholder text or
  a native's text that lacks the `#`. One function holds it, `AptInstance::set_field_text`: authored text in every movie,
  script-set text only in hosts whose `AptHost::strict_field_text()` is true (the park editor's two screens so far). Before
  making another host strict, mark the display text its natives hand over (the per-host list is in that file, section 4):
  `SKATE3_TEXT_RULE=tu3` shows what would go blank, `SKATE3_TEXT_AUDIT=1` traces every string the two rules show differently.
- Script names in the FE movies are compared WITHOUT CASE, as TU3's Apt does (AptNativeHash::Lookup 0x82E81968, hash
  0x82E63868 folds to lower case): members, methods, variables, child clips (`AptNameLess` orders `AptObject::props`). A movie
  that calls `SetSubTitle` reaches `SetSubtitle`. Built-in property names and host native names are still matched exactly.
- A movie's menu_picker list moves its own highlight: keys the FE state does not handle must go on to the movie
  (`update_input`), and the picker reports through `Game.OnMenuHilight / OnMenuSelect / OnMenuGetItemEnabled(menu, row)`.
  Its `Update()` reports the current row every time it runs, also while the list is being filled.
- The park editor's simulation (GodHand 0x8288BAF0, state 53's OnUpdate) is a fixed 1 / 60 tick with per-tick speeds: tick it
  from a 60 Hz clock, never once per drawn frame (research/park_editor/fe.md 13). Scripted (`--menu-input`) and
  `--screenshot` runs tick once per frame; `--park-edit-realtime` makes a scripted run use the clock.
- Marker pieces (the eight teleporter pieces, the start marker) are the terrain_vi collections; TU3 never fuses them into the
  skater's ground (`park_session::no_fuse`). While skating a complete teleporter pair is a `teleports` challenge entry whose
  sign-up emblem (ribbon_indicator `teleport`, a camera-facing door) stands at the START; ends show nothing
  (research/park_editor/remaining.md 7.4).
- The stencil-128 mark of park items (`renderer/shaders/park_mask.frag`) applies the material's alpha test, so cut-out texels
  are not kept sharp by the masked FE blur.
- Testing: hidden runs are held to 30 fps unless `SKATE3_HIDDEN_UNCAPPED=1` (then `--max-frame-rate` applies);
  `--on-screen-help meter|analyzer` saves that setting into the run's profile directory (use a separate profile for it).

## Sound (2026-11-13, branch `sounds`, merged)
- Every gameplay and FE sound plays on `viewer/src/rwac/`: a C++ port of TU3's sound engine (RenderWare Audio Core, Splicer,
  AEMS, Nicotine MixMap, GlobalEffects) taken from Wispp's Skate 2 Rust rewrite (GPL-3.0, credit Wispp; user 2026-11-13: "see
  how its doing and then do that for all our sound") and corrected to TU3 where TU3 differs. It reads the retail audio files at
  run time. `SKATE3_OLD_AUDIO=1` = the old per-class renderers (decoded `private\game-audio`). Music playback, world emitters
  and the startup FE are still on the old paths. Plan, TU3 addresses and probes: `research/AUDIO_CORE_PORT.md`.
- TU3 has ONE mixer (the MixMap, `MixMapSK8.mxb`): a sound class must read the game's instance (BoardRollingAudio's). A private
  copy with pinned inputs misses the SFX slider (Master DMix input 2), the jitterers, the music VU duck and the combo
  multiplier; that was the "mix is off" bug of 2026-11-13 (flips + cloth 20 dB loud at the user's 10 % SFX).
- Test sound on a COPY of the user's save (SFX 10 %, music off), not a fresh one, and compare with retail by replaying a
  TU3Trace pad (`--script-realtime --script-input`, `--hidden --audio-out wav:<file>`; `SKATE3_AUDIO_CAPTURE`,
  `SKATE3_ENGINE_STEMS=1`). Levels are compared over each recording's ambience floor (capture gains differ).
- A `--hidden` run is muted unless `--hidden-audio` (the real device, audio work only) or `--audio-out <null | wav:path>`
  (sound objects live, nothing reaches the speakers). `--script-live` = one scripted tick a frame; `--script-realtime` =
  scripted ticks at game speed (use this one for anything about sound).
- The game spells its multiplier FE sounds "multiplyer" (`multiplyer_2`, `multiplyer_3`): search the data for both spellings.

## Party Play / TU3 challenge stategraphs (2026-11-14, branch `party-play`, not merged)
- TU3 challenges (Party Play's four events, and every career challenge) are Lua 5.1 stategraphs in db.big; the port runs them
  as TU3 does: `missions/challenge_runtime` (cStateGraph order, timers), `challenge_data` (self / local / global data from
  db.big + DLC), `challenge_natives` (~230 natives, R / I / P labelled). `skate3_challenge_lab <db.big> <challenge> --party N
  --auto` plays one headless (ctest `party_play_*`). Write-up: `research/PARTY_PLAY.md`.
- Locators / trigger volumes of a challenge: missions.big mission groups (`assets::load_mission_spatial_index`, ~1 s); a
  challenge's start (`Location`) is in `content/global_locators/**/<stream>/*.rx2`. Lua sees trigger ids as 16 lowercase hex
  digits.
- Hidden test runs can scope `--menu-input` tokens to the party screens: `ready/F:select`, `end/F:back`.
- Party Play screen fades are TU3's (`missions::ChallengeFades`: effects manager, faded teleports, FE loading fader) and the
  setup lists are base-by-key then DLC; both checked against the user's retail capture (research/PARTY_PLAY.md section 7).
- Party Play's intro NIS (ICE take from scene.big + spotfound banner), spot arrows (location_ribbon.hpp) and waiting-player
  ghosts (extra actors; DebugViewerOptions::swap_with_extra_actors) are ported: research/PARTY_PLAY.md section 8.
