# World DMOs: the open world's streamed dynamic map objects (2026-11-09)

User (2026-11-09): "go through and get all the dmo data for the world so the maps have dmos now". Game/build: Skate 3 Xbox 360 TU3,
the user's retail data; the base-XEX/TU3 identity warning of `PROJECT_MEMORY.md` applies. Labels: **R** RECOVERED (read in TU3 code
or data), **I** INFERRED, **P** PROVISIONAL / HOST, **NF** NOT FOUND.

IDA: copy `research/private/tu3/symbols/sk83_tu3-worlddmo.i64` (from `sk83_tu3-pe-last.i64`), dump `worlddmo/run1` (826B9D58,
82C4F1A0, 826BAD98, 82C52A10, 82C528B0, 826B7D60 and callees); the earlier dumps `pe-dmo-mm/run1` (82C9B540, 8285B080, 8285AC70,
82BFDD08), `pe-entry/run1` / `run16`, `pe-phys8/run4..6`, `pe-phys10/run2` / `run4`, `pe-ops/run6`, `pe-last/run2` / `run6`. The
function-by-function read of those dumps: the shared notes `world-dmos-tu3.md` (session notes folder), summarised here.

## 1. The data (R)

* Every 100 m Sim cell of a world stream (`content/world<Stream>.big` `data/content/world/stream/<Stream>/cSim_*.xsf`, a DLC pack for
  a DLC world) holds RW4 arena records; type **0x00EB001D `tDMOData`** (Unfix 82961078 / Fixup 829610E0) is a header (u32 0, u32
  count, u32 count, u32 entries offset 0x20, u32 strings offset) and 128-byte entries: 4 vec4 rows (axes, position), vec4 aabb
  min / max, u64 **+0x60 locator id**, u64 +0x68 guid (= tWayPointData's dmo_guid), u64 **+0x70 model id**, u32 +0x78 slot (cleared by
  Fixup), u32 +0x7C name offset (`<instance>_<ids>::[<ids>]_HighLOD`).
* University 479 entries (42 models), DownTown 800 (45), Industrial 180 (31) (tools/livingworld/waypoint_data.py and the port's
  reader agree).
* The model id is the model's arena id = its Instance_DMO record +0x68 (the LW ModelMan key, `GetSimModelIDFromInstanecID` 82C57310),
  compared as a full u64: 90 of the 96 distinct ids appear in the worlddmo.big packs' Instance_DMO records (`DMO_Global`,
  `DMO_<District>`; the other 6 not there). The same id names the model's own `0x<id>.rx2` in `content/parkassets.big`
  (`data/content/dynamic/model/dynamic/dmo_*/`): 1427 of the 1459 instances have it (all of University, DownTown 786 / 800, Industrial
  162 / 180). Missing there: UR_MailBox_DMO, UR_Bench_DMO, TrafficBarrier_DMO, PicnicTable_Wood, DMO_RailLong_Low, DMO_Glbl_woodenPalette
  (they exist only in the worlddmo.big packs, which bundle several models per Pres asset: not decoded by the port).

## 2. What TU3 does with it (R unless marked)

| Address | Role |
|---|---|
| 82C9B540 ProcessDMOData | registers each record as a Sim registry asset (type 0x1F, id = the TOC guid); nothing per entry |
| 8285B080 RegDMOArena | a world cell (`userdata & 4` clear): `LWDynamicObjectLocatorMan::AddStreamedLocatorData(chunk, flags, persistence 1, priority tracking 1, static 0)` (the skate.Park / online path, `& 4`, goes to the DmoSimManager instead) |
| 82C4F228 AddLocatorsForStreamedLocatorChunk | per entry: locator id = +0x60, transform = initial stream transform = the matrix, model = +0x70; an existing locator is kept; else a persistence record of the id (SKATER.P `DynamicObjectsBackEnd::Data`) replaces the transform; CreateLocator 82C4F5B8 puts it into the passive 2-D (X / Z) KD tree; flags 0x80 / 0x40 / 0x20 |
| 826B71F0 EvaluateCensus | round robin pedestrians / vehicles / dynamic objects / props, one per call (all on the initial fill) |
| 826B7980 EvaluateDynamicObjectCensus | `livingworld_census_ranges/dynamicobjects` (two tLWCensusCircle: low E0C6647F889A71FC, high D993B45FFEB335F6 = {inner 0, outer 90, cull 100, shift 0, 0 km/h} both; skatepark_dynamicobjects 0 / 150 / 200, extended_challenge_dynamicobjects 0 / 100 / 130), speed lerp 826B7D60 when low.speed < high.speed, centre = skater + normalize(velocity) x shift; cull 826BAD98 then spawn 826B9D58 |
| 826BAD98 | every live census-managed DynamicObject (core +0xF0 & 0x80) outside the cull radius -> RequestExplicitRecursiveCull -> OnCullRequested 82C528B0 -> DetachObjectFromLocator 82C50748 (the locator passive again) |
| 826B9D58 EvaluativeSpawnDynamicObjects | budget 49 (`li 0x31`), 100 on the initial fill (`li 0x64`); `FindNear(centre.xz, outer, max 0x100)` nearest first (82C57AF8), entries nearer than inner skipped (not on the initial fill); per locator: skip unless enabled (0x80), no object (+0x94 == 0) and not deleted (flag 4 clear); the model must be in ModelMan; GeneratePriorityIndexForLocator / BuildModelOverlapIDList (an overlapping lower-priority DMO or vehicle is culled, a higher one blocks); SpawnDynamicObject with the locator's transform and model, `--budget` on success |
| 826B8830 SpawnDynamicObject | fails at >= 49 live dynamic objects (`liveCount >= 0x31`) |
| 82C52718 OnSpawnComplete | AttachObjectToLocator (out of the passive tree) |
| 82C50950 UpdateObjectPersistentData | each frame a moved object's transform goes into its persistence record (cap 512); the record is read back when the cell streams in again |
| 82C4F408 RemoveLocatorsForStreamedLocatorChunk | cell stream-out: a locator without a live object is destroyed unless it has a persistence record |

The BodyState a spawned object's collision starts in is 4 (asleep), or 1 (fixed) when the locator has flag 0x08 mbStatic (82C4D440; only a
challenge's own props: MISSION_DMOS.md 9). Flag 0x80 = enabled: a challenge switches the locators of a volume off and on (82C51540).
NF: the priority / safety numbers; the source of the world stream's `userdata` 0x80 (immediate cull on stream-out).

## 3. The port

| TU3 | port | label |
|---|---|---|
| the cells' tDMOData | `skate3::assets::load_world_dmos` (assets/src/park_world_data.cpp): the world's own Sim stream (the base `world<Stream>.big`, else the first DLC pack holding it) read at map load, each unique Sim arena once | R |
| locators (82C4F228) | `world_dmos::locators_of` (tools/deck_viewer/world_dmos.hpp): id +0x60, model +0x70, transform = initial = the matrix; the first entry of a repeated id kept | R |
| persistence records | `world_spawner::record_transforms` (every SKATER.P record by locator id, any model) replaces a locator's transform at load; restore()'s catalogue records of this world's locators stay in the live list as their objects, other worlds' records leave it | R (the world test: TU3 reads the record's world field, the port the locator set) |
| ModelMan | the model's `0x<id>.rx2` from parkassets.big through the dropper loader (render mesh, own collision, hull boxes, grind rails, grab splines, Instance_DMO characteristics); the park palette (retail materials) | R (key); P (the parkassets copy of the model, not the worlddmo.big pack's) |
| the census | `world_dmo_census` (main.cpp) after each frame's DMO physics tick and each script tick: every 4th lab tick of the lab's whole life (the round robin's third slot; `DeckLab::total_ticks()`. Until 2026-12-28 it counted with `ticks()`, which every respawn, teleport and Go To Marker starts over: the place you arrived at stayed without its objects until the count had passed its highest value so far), the first evaluation of a map = the initial fill; centre = the lab body position / velocity (the living world's census centre); `world_dmos::evaluate`: the cull (3-D distance >= cull radius, I: 826BAD98's distance term read from a garbled decompile), FindNear in X / Z within the outer radius nearest first (max 256), inner skip, deleted skip, budget 49 / 100, cap 49 live props (every live prop counts, as LWEntityMan<DynamicObject, 50> does) | R; I (cull distance) |
| the spawned object | a live prop (`dropper_live::Drop`, locator = the id) at the locator's transform: a body in the DMO pool (asleep, `physics_tick`), drawn with the distance fade (0x827C1188: opaque to 75 m, transparent at 90 m), solid, grindable (park grinds' placed objects), grabbable / pushable off-board | R; P (asleep at spawn) |
| the cull | the prop removed; its locator keeps the object's last transform | I (no cell streaming in the port: TU3's persistence record does the same when the cell streams in again) |
| flag 4 (the dropper's delete) | a locator whose object left the live list without a cull: not respawned this session | R (flag); I (detected by absence) |
| priority / overlap / eviction (826B9D58) | not ported | P |
| the world copies (off-board / respawn BoardWorld) | built with every passive locator's object at its transform too (not the deleted and the switched-off ones), so a census change needs no re-sync (only the grab registry: `dropper_live::census_dirty`); a freeze elsewhere re-syncs as before | P (HOST copies) |
| saving | the profile save rewrites a record of a live object or of a culled one with a record (`world_spawner::persist`); new records for moved objects are not added | R (rewrite); P (no new records: priority / safety / world fields of a new record NF) |
| skate.Park worlds | not loaded (their DMOs come from the park; TU3's RegDMOArena `& 4` path) | R |

Flags: `--no-world-dmos` (HOST diagnostic: the old behaviour), `--world-dmo-trace` (a line per spawn / cull and census turn).
Log lines: `WORLD_DMOS <world> (...): N tDMOData entries, L locators, M of K models from parkassets.big; census ...`,
`WORLD_DMOS census tick T (initial fill): +S spawned, -C culled, ...`.

## 4. Checks (hidden, Easy, build-dropper-held Release; logs private/world-dmos/)

* University (fresh scratch profile): `479 tDMOData entries, 479 locators, 42 of 42 models from parkassets.big` (375 ms); the initial
  fill spawns the 19 locators within 90 m of the spawn (294.6, -432.6), nearest first (bins, newspaper dispensers, vending machines, a
  mailbox), on the ground at their authored transforms; 4959 vertices, 4225 collision triangles; bodies asleep (models without
  decodable hull boxes stay static). DownTown: 800 / 40 of 45 models (14 instances have no parkassets.big model), +29 then +1.
  Industrial: 180 / 28 of 31 (18 without), +14; the off-board copy holds 36406 passive world-DMO triangles.
* Moving (University, `--spawn -127.6,49.6,15.4 --spawn-yaw -47.2`, scripts/camera/road_push_coast.txt): objects beyond 100 m culled
  and locators within 90 m spawned while pushing along the road, about 2 ms per change, no full world-copy sync.
* The fade (DownTown, standing): 48 full re-uploads before the in-place path; after it 4 full and 43 in-place opacity rewrites.
  `--validation`: 0 messages.
* The locator id against the game's own saves: a copy of the user's PS3 profile `2 Pixel Black Box` holds 512 records; 328 of their
  ids are University stream locators, 148 DownTown, 36 Industrial: all 512 are streamed world DMOs keyed by entry +0x60 (R, data).
  restore() had put every record inside a map's bounds into each district (the bounds overlap: 510 / 465 / 498 props); a record now
  belongs to the map whose stream holds its locator (182 / 317 / 462 other worlds' props removed), and the census culls the far
  ones: University 18 record objects + 2 spawned live, DownTown 30, Industrial 14. An autosave (`--autosave-at 120`) leaves the
  DynamicObjectsBackEnd::Data leaf unchanged (persist's early return, no record line).
* The 37 regression scripts (University, `--frames 1 --script-input`, each with and without `--no-world-dmos`, same exe): 36 / 37
  identical SCRIPT_DONE. wallride.txt without its documented `--advance-ticks 60` differs (with DMOs the trajectory selector picks the
  wall at tick 590, without it the board bumps: the path passes the census's newly spawned DMOs); in its documented setup both are
  identical (and neither rides the wall: the script is stale on main as well).
* `world_dmos_census` (tools/deck_viewer/world_dmos_tests.cpp): nearest-first order, the outer circle, budgets 49 / 100, the 49 cap
  counting every live object, the cull circle, the inner skip, deleted / model-less locators, the speed lerp.

## 5. Open

* The 8 models only in the worlddmo.big packs (32 instances in DownTown / Industrial): the packs' Pres assets bundle several models
  (vertex / index buffers per model, research/DMO_BLENDER_EXPORT.md); decoding a bundle into the dropper's object is not done.
* 826B9D58's priority / overlap rules and the full-pool eviction; new persistence records (AddLocatorToPersistence's safety /
  priority test and the record's world field).
* Mission DMOs (`content/missions.big` streams) and the DLC worlds' streams: the reader handles any WorldStream, not run on DLC maps.

---

# Merged 2026-11-11: the playtest checkout's local revision (kept whole; it was untracked when main brought the file above)

# World DMOs (the open world's own placed props): reference (2026-11-10)

Status labels: RECOVERED (read from the user's retail data / TU3 binary), INFERRED, PROVISIONAL, HOST. Built from the user's own
`../data` (content/worldDIST_<District>.big, content/parkassets.big) and their TU3 image (`private/menu/tu3-mapped.bin`, research only).
No retail bytes are committed. The game was not started for this work. Companion of research/MISSION_DMOS.md (the per-challenge props).

## 1. Where retail keeps them (RECOVERED)

* Each district's world streams `content/worldDIST_<District>.big` (`DIST_<District>_Sim.xst` + one `cSim_<x>_<z>_high.xsf` per 100 m
  cell) hold `tDMOData` records (arena type 0x00EB001D, Unfix 82961078): 128-byte entries = 4x4 transform rows (local x / y / z axes in
  world space, origin), world AABB, `+0x60 id_a`, `+0x68 guid`, `+0x70 model_id`, runtime slot, instance name. Byte layout:
  `tools/livingworld/waypoint_data.py` docstring; research/LIVING_WORLD.md "Pedestrian waypoints, DMO instances and locators".
* Counts (this user's data, `export_world_dmos.py`): University 479 (49 kinds), DownTown 800 (49), Industrial 180 (33), BlackBoxPark 12,
  MaloofMoneyCup 31; the skate parks (StartPark, MegaPark, the two district skate parks, SkateSchool) have none (their objects are the
  park template's). id_a and guid are unique over all 1502 rows.
* University's biggest kinds: DMO_UN_GarbageCanContemporary 63, SOHO_GarbageCan_DMO 38, NewsPaperBox_DMO 36, DMO_UN_BenchContempSimple 22,
  Bench_DMO 22, DMO_Glbl_BarrierPlastic 21, DMO_UN_GarbageCanSquare 20, DMO_UN_ADBench 19, DMO_UN_BikeRack 18, ...
* Models: the LW ModelMan packs (`worlddmo.big` DMO_Global + DMO_<district>, research/park_editor/entry_exit.md 5.12,
  `world_spawner_host.hpp load_world_dmo_models`) register the same model arena ids as the dynamic catalogue of `parkassets.big`
  (the object dropper's, research/OBJECT_DROPPER.md), so a row resolves to a catalogue object by `model_id` == the catalogue item's LOD-0
  arena id, exactly as the mission props do.

## 2. The locator id (RECOVERED)

TU3 makes each streamed DMO entry a LWDynamicObjectLocatorMan locator. `LWDynamicObjectLocatorMan::GetStreamedLocator(cAssetID) const`
82C50888 walks the loaded locator chunks; for each chunk's tDMOData (`lwz r9,4(r11)` count, `lwz r11,12(r11)` entries) it compares
`ld r8,96(r11)` (entry +0x60) with the asked id and steps `addi r11,r11,128`. So the locator id of a world prop is its entry's **id_a
(+0x60)**, not the guid (+0x68, which the waypoint groups use). The persistence table (`tPersistentLocatorData`, SKATER.P
DynamicObjectsBackEnd::Data, entry_exit.md 5.9) keys its records by that locator id (+64) and keeps the model id (+72) and the initial
stream transform (+32 / +48). Listing: `work/ppc-listing-build/Release/skate3_ppc_listing.exe private/menu/tu3-mapped.bin 0x82000000
0x82C50888 0x82C5094C`. Symbols from private/symbol-research/sk83_tu3-functions.json (also `RegDmoLocator` 82586E18,
`AddStreamedLocatorData` 82C4EFF0, `AddLocatorsForStreamedLocatorChunk` 82C4F228, not traced further).

## 3. What the port does (implemented 2026-11-10)

1. `python -B tools/livingworld/export_world_dmos.py --setup-source "../skate 3 recomp" --game-root ../data` ->
   `private/livingworld/world-dmos.tsv`: `district instance model_id x y z r00..r22` (the 15 columns of
   private/missions/mission-dmos.tsv) `+ guid id_a cell`. Every `worldDIST_*.big` (or `--district NAME`, repeatable).
2. `tools/deck_viewer/main.cpp` `namespace world_dmos`, called from the world spawner block at map load right after
   `world_spawner::restore` (SKATER.P): for an open world (not a skate.Park world) whose map stem equals the district (case-insensitive),
   each row becomes a live prop (`dropper_live::Drop`, `at` = footprint centre, `rot` = the row's axes, `locator` = id_a) once per map
   per process. Log: `WORLD_DMO table: N retail world props ...`, `WORLD_DMO <map>: R retail world props, S spawned (K at their
   SKATER.P record), A already live from SKATER.P[, not in the dynamic catalogue: ...]`. `SKATE3_WORLD_DMO_LIST=1` adds one line per
   prop; `SKATE3_WORLD_DMOS=0` turns the system off (HOST A / B switch).
3. Physics: like every live prop with a collision shape they join the DMO pool frozen (`dropper_live::physics_tick`), so they can be
   knocked over, pushed (OffBoard_Pushing) and ground on (their tSplineData rails go to the grind provider like dropped props).
4. Saves: they are world objects (locator != 0), so
   * the HOST layout never holds them (open-world `dropper_live::save` returns early; mission-style);
   * `world_spawner::persist` only rewrites an existing SKATER.P record of the same locator id and never adds one: an untouched (or a
     knocked) world prop is not written to SKATER.P by the port (PROVISIONAL: TU3 adds a record through AddLocatorToPersistence
     82C50BC0 when a locator gets persistence; when exactly is not traced);
   * the spawner's Reset All (82884100, null-locator spawns only) and a world unload (828A2A08 -> 82883D48) keep them, as TU3 keeps
     world objects (entry_exit.md 5.16); the spawner's CanPlace budget no longer counts locator props (the DmoSimManager set holds only
     null-locator spawns, 82883918..82883988), otherwise 479 world props would block every placement.
5. **SKATER.P wins (task step 3).** For each row the DynamicObjectsBackEnd records are searched for the same locator id (id_a,
   RECOVERED above) or, as a HOST fallback, the same model id whose initial stream position is within 5 cm of the authored origin. If
   `world_spawner::restore` already made that record a live prop (a catalogue model inside the map), the row is not spawned again;
   otherwise the row spawns at the record's current transform with the record's locator id. Either way the record's transform wins over
   the authored spot, and later profile saves keep updating that record.
6. Reset All Props (LB + Back, the phone's reset, `ResetAllLocators` 82C51140 = every locator back to its initial stream transform,
   entry_exit.md 4.2): world props go back to their authored row (and rejoin the pool frozen there); mission props now stay (their
   challenge owns them; before this change the host cleared them too); spawned props are removed as before.

## 4. Checks (console, no game run)

* `skate3_mission_dmo_check ../data/content/parkassets.big private/livingworld/world-dmos.tsv University` resolves every row to the
  catalogue, loads the object and prints bounds, collision size, origin and footprint centre (it reads the 15 leading columns;
  prints `DMO rows: ...`). Results 2026-11-10: University 479 / 479 resolved, 0 load failures; DownTown 786 / 800 (not in the dynamic
  catalogue: DMO_RailLong_Low x1, PicnicTable_Wood x2, TrafficBarrier_DMO x2, UR_Bench_DMO x3, UR_MailBox_DMO x6); Industrial 162 / 180
  (DMO_Glbl_woodenPalette x10, PicnicTable_Wood x5, TrafficBarrier_DMO x3); BlackBoxPark 12 / 12; MaloofMoneyCup 31 / 31. The
  unresolved names overlap the mission list's (MISSION_DMOS.md sec. 1): their models are in the LW packs but not in the dynamic recipe.
* The viewer logs the per-map summary above at load.

## 5. PROVISIONAL / open

* Lifetime: retail streams the locators with the cells and the LW census spawns the objects near the player (KDTree FindNear 82C57AF8,
  research/park_editor/entry_exit.md 5.16); the port spawns the whole district at load and keeps every prop live (drawn with the DMO
  distance fade, collidable, a frozen pool body). Frame cost of ~500 frozen pool bodies not measured (the pool's pair loop skips
  frozen-frozen pairs; `dmo_physics::step` returns when all are frozen, but the lab's SkaterPool tick still builds every body's volumes).
* Records: the port never creates a record for a world prop (sec. 3.4); whether a knocked world prop survives a restart in retail
  depends on AddLocatorToPersistence's trigger (not traced).
* Unresolved models (sec. 4): need the LW pack models outside the dynamic recipe (same gap as the mission list's three).
* Living-world use: waypoint groups (trash bins, vending machines; benches / newspaper boxes from model hotpoints) are decoded
  (research/LIVING_WORLD.md) but pedestrians do not use the props yet.
* Not seen in the game: placement, fade and knock behaviour are statically derived only.

## Frame-rate fix (2026-11-10, Claude; user: "I have lost a lot of fps")

With the ~480 world props as live props, three per-frame costs in `tools/deck_viewer/main.cpp` `dropper_live` (HOST code, no retail rule changed):
1. `fade_tick` re-ran `rebuild()` (re-transform + re-upload every prop's vertices) whenever any prop's distance-fade opacity byte changed,
   i.e. nearly every frame while the camera moved. The byte is now in 16 steps (0, 17, .., 255), so a rebuild happens only when a prop
   crosses a step or changes opaque / ghost / hidden.
2. Props fully faded out (opacity byte 0) were still uploaded and drawn invisible; they are no longer drawn (they still collide), as the
   living-world actors at opacity 0.
3. `physics_tick` ran two O(n^2) scans every frame (per prop a linear `dmo_physics::find`; per body a scan of the live list); both are now
   hash-set lookups.
Not measured in the game yet. A / B: `SKATE3_WORLD_DMOS=0` (no world props), `SKATE3_DMO_FADE=0` (no distance fade).

## Frame-rate pass 2: the sleeping pool (2026-11-11, Claude)

Measured with SKATE3_FRAME_PROFILE=1 (`viewer/examples/frame_profile.hpp`): `dmo_physics::generate`, called by the DeckLab every
skater tick, rebuilt the volumes and swept boxes of every body and ran the full i < j pair scan even with every prop frozen
(~2.7 ms per frame with University's ~480 props). Now a frozen body's volumes / boxes are reused while its body words are
unchanged (a pure function of them), and the DMO-DMO candidate pairs are built from the awake bodies and sorted into the same
i, j order, so rows, their order and every result are unchanged (HOST optimisation only). Measured after: 0.12 ms per frame.
Still open: a fade rebuild (at most 10 Hz) re-uploads the whole prop batch, up to ~6 ms when it runs.
