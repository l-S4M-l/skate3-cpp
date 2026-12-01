# DMO frame drops: walking, riding and grinding on placed objects (2026-11-17)

User report: "walking on park objects causes frame drops" (park objects = DMOs: the object dropper's / park editor's placed objects
and the open world's own props). Branch `dmo-frame-drops` (worktree `..\skate3-dmo-frame-drops`, off main e8ed345); test build
`.TESTING BUILDS\builds\dmo-frame-drops`, launcher `.TESTING BUILDS\dmo-frame-drops.bat`. Session notes, scripts and logs: the side
session notes folder's `dmo-frame-drops.md`, `dmo-frame-drops\` and `dmo-frame-drops-tu3.md`.

Labels: RECOVERED (read in TU3 code), INFERRED, HOST (port-only machinery, no retail rule changed).

## 1. Causes (measured, University, hidden uncapped runs, `SKATE3_FRAME_PROFILE=frames`)

Repro: `--spawn 294.6,77,-432.5 --dropper-live-test container1,0` (a 5000 kg Industrial container placed at the spawn; the board
lands on top), script `stand_on2.txt` (ride on top, get off, walk a little each way, run off the edge, walk beside it) with
`--script-live`; grind: `--spawn 294.641,74.55,-436.3 --dropper-live-test RailLongFlatLow,0`, `grind_rail.txt` (50-50 along the rail).

1. **Every frame a DMO body is awake, every prop was re-uploaded (HOST).** The skater's SkaterPool rows thaw the DMO under it nearly
   every step (the container: awake 15 of every 16 ticks, rocking about 1 mm; the rail during a grind: awake throughout). That is
   TU3's rule (a pair that wrote a row thaws its frozen side, 8277AEF8; entry_exit.md 5.13) and is kept. But `dropper_live::physics_tick`
   then called `rebuild()`: every live prop re-transformed on the CPU and `upload_dynamic_props` -> two `Impl::upload` -> each a
   `vkDeviceWaitIdle`, buffer destroy / create and a one-time submit. 3-16 ms per frame (prop_upload mean 2.8-6.2 ms over a ride on
   the container), worst when the GPU is busy. TU3 moves the DMO's presentation matrix (LWDynamicObjectMan::UpdateTransforms 82C49958).
2. **The off-board ground geometry search tested every DMO triangle near an edge (HOST).** The off-board / respawn `BoardWorld` copy
   (`start_world_copy`, main.cpp) appends the live props, the fused skate.Park and every passive open-world DMO (137957 triangles in
   University) to the map's triangles. `retail_collision_world` makes one query mesh per run of equal (mesh, cluster, group); a DMO
   instance keeps its model's local ids (mesh 0, cluster 0..) and the fused park is one mesh 0 / cluster 0, so neighbours merged into a
   few query meshes spanning the district. The geometry search's line batch (`SceneService::query_lines`: every triangle of each query
   mesh whose bounds overlap a line) then walked ~all of them whenever an edge was selected near a DMO: geo_lines 14-20 ms a tick while
   walking on the container's edge or 2-3 m beside it. On flat ground with no edge near, the search issues no lines (~0.2 ms).

The playtest tester runs with `world_dmos = off` (config.ini; the same switch as `--no-world-dmos`): the open-world maps then load
without their own streamed DMOs (no census, no passive world-DMO triangles in the off-board copy). Both causes remain with it: any
placed prop's body waking, and the merged query meshes of the placed props and, above all, of a skate.Park's fused park (4b).

## 2. TU3 (Sonnet subagent, IDA copy `sk83_tu3-dmofd.i64`, dumps `research/private/tu3/symbols/dmofd/r1..r10`)

- RECOVERED: every off-board line / box batch uses pool flags 7 (GroundPool + DMOPool + VehiclePool): `OffboardGroundAnalyzer` ctor
  0x82D81068 (box batch 0x82D8118C, line batch 0x82D811B0; updated each frame by 0x82D81610), the grind / hand-plant line test 0x82C20728
  (batch 0x82C205D8, `li r5,7` at 0x82C206A4), the single line test 0x82E0AAD0, the player's extra box batches 0x82DB23EC / 0x82DB2FF4.
  The skeleton line tests' batch (player+0x774) is one of World::Initialize's TestBatchManagers, also flags 7 (INFERRED). So TU3's walking
  queries do see every DMO where its body is, awake or frozen, as the port's copy does. 0x82D32808 is GrindData::BoxTest (rails only).
- RECOVERED: `ClusteredMeshLineBatch` (0x82775D38 -> 0x8276D7F0, job 0x8276D608 -> per-line walker 0x82770650) walks a collection's
  0xC0-byte mesh entries (through its octree when it has one), filters each by group (+180) and mask (+184), tests the line against the
  entry's transformed AABB (+80) and only then runs the triangle query 0x827719B8. Each DMO is culled by its own box; the port's merged
  query meshes had lost exactly that. NOT FOUND: whether the DMOPool collection builds an octree.

## 3. The fix (HOST, no retail rule changed)

- `dropper_live::move_in_place` (main.cpp) and `park_session::move_objects_in_place` (park_session.hpp): `physics_tick` rewrites only
  the moved props' / park objects' vertices (positions and normals; materials, opacity / technique bytes and indices untouched) through
  `update_dynamic_prop_vertices` (vkCmdUpdateBuffer at the start of the next frame's command buffer, no host wait). `rebuild()` records
  each prop's vertex range (`prop_vertex_ranges`) and keeps `uploaded` for every upload; `append_geometry` records each object's range
  and technique (`objects_drawn`). Any mismatch (another viewer, no range, another vertex count or technique, the renderer refusing)
  falls back to the full `rebuild()` as before. A / B: `SKATE3_DMO_INPLACE=0`.
- `board_world::split_query_runs(triangles, first, 64, 8 m)` (offboard_contacts.cpp), run by the world-copy worker over everything after
  the map's own triangles: new query-mesh ids so a run holds at most 64 triangles within 8 m on every axis and restarts at every source
  (mesh, cluster, group) change. The triangle order is kept and a split mesh's bounds still contain each of its triangles, so every
  query returns the same triangles in the same order (ties keep the first). A / B: `SKATE3_DMO_SPLIT=0`. The live collision world is
  not renumbered (the collision overlay needs mesh ids < 0x10000).
- Diagnostics: `SKATE3_FRAME_PROFILE=frames` prints one `FRAME_PROFILE_FRAME` line per frame (the sections that ran, then tick,
  state, deck, pool size, awake bodies); new sections `prop_upload` (rebuild), `prop_place` (move_dynamic), `world_copy`.

## 4. Checks

- ctest `board_world_split_query_runs` (data-free): a 3200-triangle static grid plus 300 scattered boxes and a 600-triangle fused strip
  with model ids; merged 401 query meshes (all 4200 appended triangles in one) -> split 1034; 1500 queries with 7 lines each:
  `line_candidates` and `SceneService::query_lines` hits (fraction, surface, position, normal) identical.
- Gameplay identical with and without the fix: in each interleaved pair (same exe, A / B env) the ANIM / RESPAWN / GRIND / DMO wake and
  sleep / SCRIPT_DONE lines are identical (container and grind scenarios, two pairs each).
- Rendering identical: `--record` of ticks 40-130 on the container (640x360), old vs fixed: every frame pixel-identical except the
  HUD's save spinner (wall-clock timed).
- Frame times (ms; mean / p95 / max; two interleaved pairs each, ranges over both):

| scenario | old | fixed |
|---|---|---|
| on board on the container (its body awake) | 14.2-15.3 / 26-28 / 36-39 | 7.3-8.3 / 7.8-9.7 / 15-18 |
| off board walking on top of it | 10.8-12.2 / 33-37 / 38-53 | 6.1-7.2 / 6.7-8.0 / 11-13 |
| off board walking beside it | 8.4-11.3 / 21-23 / 28-49 | 5.9-7.0 / 6.4-8.2 / 10-15 |
| grinding a RailLongFlatLow DMO | 10.2-10.9 / 12-14 / 22-32 | 7.3-7.5 / 8.0-8.8 / 9.1-9.3 |

## 4b. skate.Park (a full park)

- The base park worlds load empty templates; a full one is `private\maps\BackLotParkDLC.skate --world dist_backlotpark_full`
  (backlot_full.park in creator_00000000.big: 453 pieces, 47 objects; the fuse makes 148126 triangles, park_fuse writes them all as
  mesh 0 / cluster 0).
- **Crash (pre-existing on main e8ed345, same with the unchanged exe):** loading that park exits with `ERROR: Invalid RWCM collision
  triangle`. The off-board world (offboard_owner.hpp) is built from the live collision, which holds the fused park, and
  `retail_collision_world` threw on the 4598 fused slivers that TU3's triangle_from_volume (82AC75B8) rejects (the Rust reference errs;
  retail RWCM has none). Now `retail_collision_world(asset, &invalid)` leaves such triangles out and counts them at the three host call
  sites (load-time owner, respawn world, world-copy worker: `OFFBOARD world: N invalid triangles left out`); without the counter it
  still throws (the vs_rust tests). INFERRED: TU3's query builds no volume for such a triangle, so it can never be hit. Open: the port's
  fuse keeps slivers that TU3's bake drops (degenerate removal 0x82AC2010).
- Query meshes of the off-board copy (the world-sync log line now prints them): Back Lot full old 366 meshes, the largest 147704
  triangles (the whole fused park and its objects) -> fixed 4319, largest 594 (a retail map cluster); University with the container and
  the world DMOs old 5715 / largest 13681 -> 8007 / 521.
- `SKATE3_QUERY_LINES_PROBE=1` times one 7-line ground-geometry batch at the deck on each rebuilt copy (what one tick costs when the
  edge search selects an edge): Back Lot full at -198, 0, 47.6: old 326 / 134 ms -> fixed 0.20-0.22 ms; University beside the
  container: old 19.5-26.4 ms -> fixed 0.15-0.57 ms (same hit counts). So in a full skate.Park a walking skater near a ledge or rail
  lost a third of a second per such tick before.
- Scripted walks in the park did not happen to select an edge (no geometry lines ran in those runs); their gameplay lines are
  identical old vs fixed.

## 5. Open

- The census (spawn / cull of open-world DMOs while moving) and fade re-steps still do a full `rebuild()` (prop_upload 3-10 ms, once
  every few seconds while moving): a change of the prop set needs new index ranges; not addressed here.
- The world copy takes ~850 ms on its worker (University with the passive world DMOs): for that long after a placement or a body
  freezing elsewhere the off-board copy lacks the change (pre-existing). Test scripts must give it time (`stand_on2.txt` dismounts at
  tick 180; uncapped frames run a tick each much faster than real time).
- The user also reported "dmos flash". Not reproduced: the container / grind recordings are pixel-identical frame to frame between the
  old and the fixed path, and the old path's per-frame re-upload drops the spawner's held preview but the spawner redraws it in the same
  frame. Ruled out: stale prop ranges (each upload resets them), the held-preview drop, fade toggling in these runs. Hypotheses left: a
  census spawn / cull oscillation where the 2-D spawn test (< 90 m in X / Z) and the 3-D cull test (>= 100 m, INFERRED from a garbled
  decompile) disagree on steep height differences; a body rocking by millimetres on coplanar ground (z-fighting). Needs the user's
  description (which objects, when). The user's answer: "all of at once" (every DMO together). Checked after that: the default prop
  range draws with map_opaque_pipeline bound (no stale pipeline), the fade eye is the rendering camera, DMO shadows are drawn every
  frame (no cache), the character scene lighting is set once at load; real-time captures (`--script-realtime`, 60 fps, every frame
  saved through the new `SKATE3_SHOT_EVERY=N` / `SKATE3_SHOT_DIR=DIR` diagnostic, a fixed camera on University's vending machines and
  benches while the container's body was awake out of view, so the old path re-uploaded every prop each frame): a static frame
  changes by ~28 px, no frame where the DMOs change and change back, old and fixed alike. Separately, the bug-stuff session found that
  placed multi-hull-box DMOs (barrier, kicker, bench) never fall asleep on flat ground and creep (dmo_physics; theirs to follow up).

## 6. "DMOs flash": found and fixed (2026-11-17, later)

The user's clip (`M:\videos\Videos\Replay 2026-11-17 18-13-39.mp4`, the test build with `SKATE3_DMO_INPLACE=0`, `--living-world`)
and its `last_run.log` showed it. The census-hypothesis above was right; the upload path has nothing to do with it (the user's first
test-build session just never ran long enough after a kickout).

- Trigger: a mid-air dismount (`BR_KICKOUT_INTO_NB_AIR`, Y in the air) or any runout, then running on without the board. Once the board
  is more than `MaxDistance` (30 m) from the skater, TU3's SkateboardController hides it: state 3 places the board
  `DistanceToHideSkateboard` (1000 m) along `hide_direction` from the player frame (`offboard_possession.hpp` update case 3, 82D755E0).
  That is straight above the skater, at his own X / Z.
- The DMO census centred on `lab.body()` (the board's body). The living world and the stream focus used `local_skater()`, which
  switched to the skater's body only when he was more than 1.5 m from the board in X / Z, so a board hidden overhead still counted as
  "beside him".
- Result, at 74 + 1000 m: the cull (3-D, >= 100 m) removed every world DMO, the next census turn spawned them all again (X / Z within
  90 m), and so on every 4th tick until the skater got back on the board. The pedestrians were culled too (the living world census:
  15 -> 0). This matches what the user saw: "all disappear for a sec then continue to flash for as long as im playing", "happens more
  with peds on".
- User log: kickout at tick 3254, landed 3297, all 19 culled at 3482, then +19 / -19 alternating every 4 ticks to the end (134 census
  uploads in 75 s). Repro `kickout_run.txt` (launch, Ollie, Y at tick 130, run 15 s; session notes): centre `290.3,1074,-403.4`, 184
  census uploads, 0 pedestrians by tick 600.
- Fix (HOST): `local_skater` measures "away" in 3-D from the feet (COM - 0.9 m) to the board, and the DMO census uses `local_skater`
  like the living world does (the stream-focus commit 16f54aa was cherry-picked onto this branch for it). INFERRED: TU3 centres
  both censuses on the local actor (826BE7D0), never a hidden board. The same repro with the fix, still on the old upload path: centre
  `294.1,74.07,-427.8`, 4 census lines (normal spawns while running), 15 pedestrians throughout. Gameplay lines up to the kickout are
  identical. Five on-board flip tricks (`tricks_on_board.txt`) gave no STREAM_FOCUS switch, so the 3-D rule doesn't flip-flop while he rides.
- Still INFERRED: the cull's 3-D distance (garbled decompile). With the skater as the centre, it only matters for objects more
  than ~44 m above or below him.
