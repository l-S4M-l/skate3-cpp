# Water: collision and the retail response (TU3)

Game/build: Skate 3 Xbox 360 TU3 candidate image (the unresolved base-XEX/TU3 identity warning in PARITY_STATUS.md
still applies). Evidence from a headless IDA 9.5 run on a scratch copy of `s3 partial debug symbols/sk83_tu3.i64`
(2026-11-14) and the port's own collision survey of the retail University stream. Labels: RECOVERED (read from the
TU3 code or data), INFERRED (follows from recovered pieces, not traced end to end), PROVISIONAL (a stand-in).

## 1. Water is collision geometry with physics surface type 12 (RECOVERED)

- The district collision (RWCM clustered meshes in the world stream) contains the water sheets. Each triangle's packed
  surface (`(tag >> 7) & 31`) is 12. University: 322 type-12 triangles (`skate3_surfaces_tests --survey`), tag `0637`,
  covering the water channel north-east of the spawn (y 67.94..71.00, matching the `water.flowing` render meshes) and
  the dam reservoir (y 217.87, under the 25 `ocean.default` materials).
- Under the sheets there is a bed: the channel has a type-1 floor 1..2 m lower (y ~65.8..67.2 at x 339.5); the
  reservoir has a type-6 (teleport) floor at y ~216.3 (`--survey-line` started just under the water).
- The world row's own water model (`DIST_Water*`, Industrial's sea and the far sea planes) is render-only in the port
  and in TU3's world info (`world_district.hpp` load_world_water); the solid part is the district's type-12 sheet.

## 2. Who collides with it: the surface culling table (RECOVERED)

- `Island` sub_82767D60 (called from the Island constructor 82763520) finds or builds the `rw::BitTable` resource
  `"surfcull%d"`: `BitTable::Initialize(numRows 0x15, numCols 0xE)` = 21 collision groups x 14 physics surface types,
  every word cleared, then two bits set (82767E90..82767EF4): index `7 * cols + 12` and `16 * cols + 12` (the second
  shift is written `subfic 12 - 16 * cols`, equal mod 32 because 16 * 14 is a multiple of 32). The table pointer goes
  to `+0x3A8` of the pipelines at Island `+0x559C` (SkaterGround) and `+0x5598` (DmoGround over the world
  collections), 82767F1C..82767F38.
  (Pipeline identities from InitWorld 82764FE8: each pipeline's job name string is set up just before its constructor,
  e.g. "SkaterGroundCollisionPipeline" 82765490 -> the pipeline built at 827654F0 with the SkaterPool and stored at
  +0x559C, whose Params 827654A8..B4 the port already uses.)
- `AssemblyGroundCollisionPipeline::Run` 827771E8 copies `+0x3A4` (the island group table, InitCullingTable) to job
  `+0x38` and `+0x3A8` to job `+0x40` (827773A0..827773C0); the ground worker 8277C5D8 puts them in the
  AssemblyTriangleIntersectionTester at `+0x28` / `+0x2C` (8277C8B0..8277C8F0).
- `AssemblyTriangleIntersectionTester::RunIntersectionTests` 8277BC58, per (triangle, volume entry): after the skip
  byte (+0xD8) and type-6 tests, 8277BD28..8277BDC4 read the triangle's packed surface (`+0x88`, `extrwi 5,20` =
  bits 7..11) and the entry's part group (`+0xD4`), and skip the pair when either the group-table bit
  `(stride * group + world column)` or the surface-table bit `(stride * group + surface)` is set
  (`bit = words[index >> 5] & (1 << (index & 31))`, words at table +12, stride at +4). The port's
  `dispatch_world_triangles_candidate` already had both gates (`WorldDispatchSettings::group_exclusions` /
  `surface_exclusions`); nothing supplied the surface table.
- Groups: 4 = the riding board (SkateboardBody, `deck_lab.hpp`), 7 = the released board (wipeout Enter, off-board
  `released_board`, `offboard_possession.hpp`) and the skeleton in SkeletonController::EnterState 82D913C0 state 9
  (82D915CC: 82BE6D60, then assembly +0x18 and every part +0x5C = 7). The wipeout's ragdoll requests reach EnterState
  as state = request - 1 (`wipeout.hpp` Controller::select_request, 82D911A8), so the WATER request 10 is state 9 =
  group 7 (correction: an earlier draft of this note said 82BE3350(1) / group 6; that is request 11 -> state 10).
  6 = the ordinary ragdoll (request 8 -> state 7 -> 82BE3350(0) -> 82BE6D60), 5 = the skater riding, 17 / 18 = the biped legs / torso
  (already culled from the whole world by the group table), 12 / 14 = DMOs. Group 16 is not identified (no port body
  uses it).

So in TU3 a body in group 7 or 16 never touches water; every other group lands on the sheet.

## 3. What happens when the skater meets water (RECOVERED, ported earlier)

Already in the port (`tools/deck_viewer/surfaces.hpp`, `wipeout_owner.hpp`, README "Surfaces"):
- The riding board (group 4) touches the sheet: BoardGround's report sets CollisionInfo 808 bit 25 and the surface-12
  height; the wheel vote 82C08818 is forced to 12; ProcessOutput 82DB8120 publishes State65 (the graphs' wipeout) and
  the water flag / height (Collision 3481 / 28 -> Processed2488 bit 30 / 2924). Airborne (KnownAir 201: the trajectory
  selection's category 12 within 0.065 s), off board (500 / 502 the feet line tests, 501 BipedAir, 601 / 602 the plants)
  reach the same publication.
- Wipeout300: the water flag latches `special_surface` and the water height, requests ragdoll 10 (EnterState state 9:
  ragdoll group 7, so the body is culled from the water sheet), and every tick applies the buoyancy 82BE3998 (each part
  below the surface + 0.1 m is pushed up by `(depth * 0.6 + 0.1) * weight`, drag 0.1, else 0.005): the skater sinks
  into the water and floats by the buoyancy, not on the collision; the motion graph's WipeOut.Water
  (IsInWater, Splash_OnBack / OnFront) plays; the recovery ends in the Teleporting 702 respawn (State69).
- The surface_water script (tools/deck_viewer/scripts/surface_water.txt) showed the sequence: 100 -> 300 at tick 24,
  ~4 s of the water path, then the respawn teleport.

## 4. What was wrong in the port and the fix

Port bug: `DeckLab` built the SkaterGround dispatch without the surface table (`surface_exclusions = nullptr`) and gave
the skater's volumes group 0. Every body therefore collided with water: after a water wipeout the ragdoll (group 7)
lay on the water like ground, and after a wipeout or an off-board drop the released board (group 7) rested on it,
instead of both going into the water as in TU3.

Fix (2026-11-14, src/deck_lab.cpp, src/world_contacts.cpp, include/skate3/world_contacts.hpp):
- `native_surface_culling_table()`: the recovered 21 x 14 table (bits (7, 12) and (16, 12)).
- `DeckLab` passes it as `surface_exclusions` for both the board's and the skater's world dispatch, and the skater
  volumes carry their part group (`SkaterAssembly::pair_group`, the native entry +0xD4) instead of 0.
- Unchanged: ordinary ground (no other surface bits are set), the riding board landing on water and triggering the
  wipeout / water path, the ordinary (group 6) ragdoll, line / trajectory probes (they go through 82771D08 / the
  trajectory query, which keep the authored surface, including water).
- Not applied: the DmoGround pipeline also gets the table in TU3, but DMO groups are 12 / 14 (never culled), so the
  port's DMO world dispatch (viewer/examples/dmo_physics.hpp) is unchanged in effect and was not edited.

Test: `world_contacts_candidate` (tests/world_contacts_tests.cpp) checks the table's shape and two set bits, and that
a water triangle pair is culled for groups 7 / 16 only while a type-1 triangle is kept for every group.

## 5. Scripted runs (2026-11-14, user-requested; hidden, muted, no controller, scratch --profile-dir)

`build-vulkan-debug/tools/deck_viewer/Release/skate3_deck_viewer.exe private/board-v4.s3deck private/University.skate
--physical-skater --hidden --no-controller --profile-dir <scratch> --advance-ticks 60 --frames 1 --script-input <script>
--surfaces-trace [--contact-trace]`; all exit 0, SHUTDOWN clean, 0 validation messages, 0 graph diagnostics.

- `scripts/surface_water.txt` (the channel, x 341.5 z -320): same state sequence as before (201 -> 100 at 23, State65
  + water flag height 67.94 at 24, 100 -> 300, ragdoll group 7, teleport at 329 after 5.08 s; second drop 201 -> 300 at
  25). The board no longer contacts the water (board water flag 0 from tick 27); it settles on a type-1 floor (tag
  00C0) 5.4 cm under the sheet at y 67.888 (x 340..343 is a shallow ledge; the 1 m bed at 66.95 is west of it). Deck
  y 68.00 -> 67.975.
- A scratch copy of the script placed over the reservoir (`spawn -230 217.87 -1150`, 1.5 m of water over a type-6
  floor): wipeout on the water at 24 (ragdoll group 7, board group 7); the board sinks steadily (deck y 217.94 at 25 ->
  216.43 at 52, the floor); the first drop's momentum carried a skeleton part onto the type-6 floor at tick 51
  (SkeletonCollision material 6 -> State69) and the skater respawned after 0.45 s; the second drop floated on the
  buoyancy for 5.03 s (Splash_Back) and respawned through the normal wipeout recovery.
- Logs in the session scratchpad (`waterrun/after.log`, `contacts.log`, `reservoir.log`), not kept in the repo.

## 6. The camera and water (2026-11-14, user report: "it forces your camera above the water")

RECOVERED:
- GameCameraManager::CreateCameraManInstances 82DF6590 builds the CameraCollisionQueryServer (vtable 0x823295E8) with
  `+0x10..+0x1C = 0, 0, 0, 0x1000` and its line batch `Island::AcquireLineBatch(6, 7)` at +0x20. Its line calls
  (82DF30C0 one line, 82DF31C0 a list) pass `this + 0x10` as the 8th argument of the batch's AddLine (vt +0x1C).
- The ClusteredMesh line batch's AddLine 8276DA88 copies those 16 bytes into the line test (+48). The line kernel
  827719B8, after `TriangleLineSegIntersect` hits (82771B60..82771BC4), reads the triangle's packed surface and drops the
  hit when `mask[audio >> 5] & (1 << (audio & 31))` (audio = surface & 0x7F) or `mask[3] & (1 << physics)` (physics =
  (surface >> 7) & 31) is set. 0x1000 in word 3 = physics type 12: **the camera positioner's lines ignore water**.
  (The same word also holds audio ids 96..127, so audio id 108 is masked too; the kernel's word-3 index is
  `3 + rlwinm(s, 20, 12, 27)`, which is 0 for a 16-bit surface.)
- The DropPredictor (GatherDrops 82DF8B70) adds its lines with a null mask (r10 = 0): it still sees water. The camera's
  avoidance PathEvaluator goes through the TrajectoryPredictor 82DF9270 -> 82E099A0 with a 0 in the same argument slot
  (INFERRED: no mask), so it also sees water.

Port: `fat_line_query` took no mask, so the positioner's six fat lines (Positioner::resolve_collision) hit the water
sheet and held the camera above it. Fix: `LineSurfaceMask` / `line_surface_masked` / `kCameraPositionerSurfaceMask`
(include/skate3/camera_sweep.hpp, src/camera_sweep.cpp), `CameraRig::set_positioner_collision` used only by those six
lines (src/camera_rig.cpp), set by the deck viewer with the mask (tools/deck_viewer/main.cpp). The drop predictor and
the avoidance paths keep the unmasked query. Test: CTest `camera_sweep_water_mask` (a water sheet over a type-1 floor:
the masked line passes the water, the plain one stops on it; only type 12 is masked).

## 7. Which drawn water is water (2026-11-14, user report: "the falling in water does not apply to all of the water areas")

`skate3_surfaces_tests --survey-water <data> <District>` casts down at the centroid of every drawn `water.*` / `ocean.*`
triangle (district stream + the world row's water model) and reports 20 m cells whose first collision hit is not a
type-12 sheet within 0.5 m; `--survey-water-model <data> world/models/<name>` decodes a water model's own collision.
Results (retail data, user's game files):
- University: 325 of 370 drawn water triangles are over a sheet. Without one: a few reservoir bank triangles (type 6,
  teleport) and channel patches at x 320..340 / 440..460 (type 1 ledges, type 9 bail).
- DownTown: 574 of 1067. The streams / fountains (`water.flowingalpha`, `water.alpha`) partly sit on type 2 (rough),
  type 5 or type 9 collision, or have no collision under the drawn water.
- Industrial: 0 of 295. The sea is the world row's `DIST_Water` model; the district has no collision under it (500 m),
  and the model's own ClusteredMesh (7,468 triangles) has types 0 / 1 / 7 only (quays, ships, a floor down to y -47.6),
  no type 12. DIST_Water_DownTown: types 0 (the far plane at y -61.8) and 1; DIST_Water_University: no triangles.
- TU3 has no other water mechanism in the symbols (water names are render effects, the pedestrians'
  `usewaterfountain` graph and the wipeout graph's IsInWater); the only way into the water path is a type-12 contact
  (82DB8120). INFERRED: in retail too, drawn water over another collision type behaves as that type (ride on it, bail
  on type 9, teleport on type 6), and the Industrial sea has no water path. Not changed in the port: the user chose
  "Keep it like retail" (2026-11-14), so only type-12 collision starts the water path; do not add a drawn-water rule. Not checked: whether
  TU3 adds the water model's ClusteredMesh to the physics world (the loader 82476AC8 only sends SendPresRegArenaMsg for
  it); the port does not, so the quays / ships in that mesh are not solid in the port.

## 7b. The Chan Center fountains (2026-11-14, user: "its still not applying on the fountain at the chan center")

The Chan Center lot (otl_univ_01, ~420 69.5 -279) has the two water features above: the long strip (x 339.5..343,
z -330..-283, sheet y 67.94) and the small pool (x 448..450.5, z -302..-294, sheet y 68.16; a sliver at 69.81). Both are
type 12 over their whole drawn area. Static probes (`--survey-ray`, `--survey-line`) and hidden scripted runs (user-
approved; scratch profiles, muted, no controller; logs in the session scratchpad `waterrun/`):
- A thin rail (type 1, tag 0x0090, ~9 cm deep, top ~0.9 m above the deck) fences the plaza sides: the long strip's south
  edge at z -330.66 (top y 70.84 over the 69.93 plaza) and the small pool at z -304.3 (top 70.09 over 69.19). Rolling at
  them at 4.7 m/s (`boost 5` after a push), the skater's spine / arm parts hit the rail and the run stops dead (no
  wipeout); at walking speed the biped stops at the 2 m edge. The east side of the long strip has only a 20 cm curb
  (68.23 over the 68.03 plaza), which stopped the board at 3 m/s.
- The long strip is only 5.4 cm deep for x 340..343 (a type-1 floor at y 67.888); the 1 m bed (66.95) is at x < 340.
- So in the port the water path is reached by landing on the sheet (riding drop or air; the scripted drops above) or by a
  ragdoll touching it (SkeletonCollision material 12 -> Collision 217, wired), not by rolling into the fenced sides.
- Correction (same day, after the user asked to port the impact bail): it is already ported. The ground checks 82D8F9E0
  (`wipeout.hpp check_ground`: squash 18, pose displacement 1, regional contact force 0 via 82BD88A0) run with the db.big
  `physics_wipeout` values (Wipeout_GroundSkeletonMaxContact 8.5, MaxDisp 0.4). Hidden runs into the strip's rail with
  `--wipeout-trace` (the script's `boost` counts script ticks after the 60 warm-up ticks): 4.7 m/s -> peak regional force
  4.3, pose 0.12, no bail; 7.4 m/s -> 6.6, no bail; 10.4 m/s -> 9.7 > 8.5 -> request 0, WipeoutGround, and the ragdoll
  fell back onto the plaza (no water contact), teleport after 4.9 s. So the rail needs a hard hit to bail and does not
  throw the skater into the water. Unverified: whether TU3's force values at a given speed equal the port's (no
  capture); docs/TESTING_THE_SKATER.md's "Getting knocked over by impacts" note is stale for walls (it may still hold
  for people / vehicles).
- Follow-up (same day, user: "the pool to the left of the stairs when going to the chan center through the pcu library
  spawn"). The map spawn is 294.64 74.12 -432.60; going +Z, left is +X. The long strip is the pool left of the stairs at
  x 321..338 (z -330..-319 and -302..-291): a 2 m wall (top 71.1, cascade sheet 71.00 / 69.31 / 68.23 at x 339.2..339.9)
  separates it from the stairs, so it is entered from the east plaza over the 20 cm curb (x 343.1..343.9). The small pool
  (x 448..450.7) is raised: west floor 67.93, a 30 cm lip (68.23) at x 447.8, water 68.16; south / east 1 m drops behind
  rails; north a 2 m planter wall. `--survey-water-box` / `--survey-shaders` (skate3_surfaces_tests) confirm that every
  drawn water triangle there is over a type-12 sheet except the vertical waterfall faces, and that the planters west of the
  stairs are not water. Hidden scripted runs (scratch profiles; `--spawn X,Y,Z --spawn-yaw DEG`, push, `boost 4`):
  strip from 358 68.03 -300 facing -X: no ollie -> stopped at the curb; ollie at script 150 / 160 -> State65 water
  wipeout on the sheet at tick 267, teleport; ollie at 170 / 180 -> too late, stopped at the curb. Off-board run in
  (348 68.03 -300, `hold Y`, stick forward) -> two State65 water wipeouts, 13 water ticks, teleport. Small pool from
  432 67.93 -298 facing +X: no ollie -> stopped at the lip; ollie at 160 -> State65 from KnownAir; at 170 -> State65 from
  PhysicsGround (rolled onto the water after the lip); at 180 -> too late. Both pools behave per the water path in the
  port (build 1E3888..., the same as the Playtest). Not reproduced: whatever the user did that did not start it.
- The user's actual complaint (same day): "u dont sink into the water there at all". Both pools are shallow in the
  retail data, drawn and collision alike: the strip's drawn bottom (environmentsimple.default) and its type-1 collision
  floor are both at 67.89 under water at 67.94 (5 cm) for all of x 340..343; the small pool's drawn bottom and floor are
  at 68.09 under water at 68.16 (7 cm). So there is nothing to sink into; the skater lies in the shallow water (splash,
  buoyancy, teleport), unlike the reservoir (1.5 m) or the University channel bed. INFERRED: the same in TU3, which uses
  this data (no capture). Not changed (user rule "keep it like retail").

## 8. Open

- Whether TU3 also lets a 1 m drop carry the skater onto the reservoir's teleport floor (the buoyancy amount per
  tick is ported, the outcome was not compared with a capture).
- Group 16's owner is not traced.
