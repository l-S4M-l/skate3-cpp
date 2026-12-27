# Object dropper (skate.Park DMO objects): retail recovery and first native slice (2026-11-04)

Game/build: Xbox 360 Skate 3, user's own retail data folder (`G:/Skate 3 recomp/data`) plus the TU3 image's string
table. The base-XEX/TU3 identity/signature warning in `PROJECT_MEMORY.md` still applies. No retail bytes are committed.
Private extraction output: ignored `private/dropper/`. Research helpers: ignored `work/dropper-extract/` (`big_extract`,
`rx2_probe`, linking `skate3_assets.lib`).

## What the retail feature is made of

| Piece | Where | Label |
|---|---|---|
| Object catalog: 119 `<mod>` entries grouped by `<comp>` (DMO_Barriers, DMO_Bins, DMO_Boxes, DMO_Misc, DMO_Rails, DMO_Ramps, DMO_Tables) | `data/content/parkassets.big` → `data/content/recipe/dynamic/dynamic_db_x946ad45d_000.xml` ("Skate Park Recipe v1.0", `type="Dynamic"`, built by `sk8build` on 11 March 2010) | RECOVERED |
| Per object: `id`, name (`bq_DMO_glbl_KickerRampMedium`; the two-letter prefix is the sort order), `lod idx=0 arenaid` = model file, `matinst/matvar` = material | same XML | RECOVERED |
| Capability fields per object: `cap.AdvanceSnap`, `AllowCollision`, `DescriptionID`, `DlcID`, `FPSCost`, `IgnoreFuser`, `IsColorizable`, `IsHidden`, `IsLogoable`, `Unlock`. Only 8 objects set any: 6 `FPSCost=11000`, `skatepark_unlock_tmobile_1` (T-Mobile manual pad), `skatepark_unlock_drpepper_3` | same XML | RECOVERED values; meaning of each flag INFERRED from the name |
| Materials: `<mat type="dynamicObject">` / `dynamicObjectAlphaTest` with `diffuse`, `normal`, `detailnormal`, `specular` (plus `transparency`) texture ids → `dynamic/texture/<id>.rx2` | same XML | RECOVERED |
| Models: 119 RX2 model arenas under `data/content/dynamic/model/dynamic/dmo_<group>/<arenaid>.rx2` (+ 4 empty `.loc` LocationTables) | `parkassets.big` | RECOVERED |
| Pack layout: `dynamic.layout` (`dlcLayout`), plus `.parts`/`.strings`/`.unlocks`/`.toc`/`.recipe`/`.txt` (memory report) companions | `parkassets.big` | RECOVERED (names); `.recipe` binary not decoded |
| Collision: every probed DMO model has one RX2 dictionary object of type `0x00080006`, a RenderWare ClusteredMesh with the same big-endian layout our world RWCM reader decodes (AABB, granularity 0.001 at +56, cluster table, triangle count at +40; e.g. KickerRampMedium: 128 triangles). Siblings `0x00080001` (0x60 bytes, identity-matrix volume header) and two `0x00080002` objects are present but not decoded | model RX2 | Layout RECOVERED (decode succeeds and the count agrees); 0x80001/0x80002 roles UNKNOWN (likely the physics volume/aggregate wrappers) |
| Static skate.Park pieces (rails, vert, plaza, street, premade, hubbas, mega, branded, teleports, spawner, ...) | `parkassets.big` `static/model/static/*`, `recipe/static/*` | RECOVERED (not used yet) |
| UI: `objectdropper.apt/.const/.geo`, `objectquickmenu.apt/.const` | `data/big/fedata.big` (also `fedynamic.big`), `data/fe/source/screens/objectdropper/` | RECOVERED |
| UI behaviour hints (APT constant names): modes `FEObjectDropperScreenMode_FreeCam/RefreshInfo/RefreshFengShui/ShowSelection/HideSelection/RefreshDuplicate`; shift buttons Duplicate / FineTune / LockAxis / Rotate; super/sub categories with tabs; size / style / colour swatch / bounce; "Feng Shui" budget bar with `ID_SKATEPARK_OBJECTLIMIT_WARNING`, smackable vs terrain bars; `ID_PHONELIST_RESET_ALL_OBJECTS`, `ID_SKATEPARK_RESET_OBJECT`, `ID_SKATEPARK_PICK_OBJECT`, `ID_SKATEPARK_ACTIVATE_GROUP_SELECTION`, `IsWorldSpawner` | APT strings | INFERRED from names; script logic not run yet |
| Controls ("GodHand"): cursor move = left stick cubed, elevate = D-pad up/down held, camera rotate = right stick cubed, zoom = D-pad right/left, object rotate = left stick with `GodHand_AdvancedModifier = LTrigger.held`; "Simple" variants use `.repeat` stepping | `data/big/miscboot.big` `data/config/input.cfg` lines 328-370 | RECOVERED |
| Executable: TU3 symbol tables only name the strings (`aGodhand*`, `aObjectdropper*`, `aIsfengshuishow`); no dropper function names were found in `private/symbol-research/sk83_tu3-resolved-names.json` | TU3 image | RECOVERED (absence of names); the placement code still needs locating through the string xrefs |
| Saves: placed objects in the open world / parks are stored in skate.Park content saves; the existing parser is `assets/include/skate3/assets/content_save.hpp` (terrain pieces / DMOs, `arena_from_saved`) | see `research/SAVE_PHOTOS_REPLAYS_PARKS.md` | Format RECOVERED there; link from saved DMO ids to catalog `mod id` not yet checked |

The DMO family name ("dynamic/movable object") matches `research/RETAIL_CODE_CURIOSITIES.md`; those world-stream DMOs in
`worlddmo.big` are a different, map-authored set.

## First native slice (this change)

- `assets/include/skate3/assets/object_dropper.hpp`, `assets/src/object_dropper.cpp`: parses the dynamic recipe at
  runtime (catalog, category, model, material → diffuse id, unlock, FPSCost), loads a model's RX2 render mesh, its DXT1
  diffuse (local Xenos tiled DXT1 decoder; BC1 3-colour rule INFERRED), and keeps the `0x00080006` ClusteredMesh bytes.
- `viewer` `DebugViewerOptions::MapObject` gains `retail` / `spawn_relative` / `anchor`; `debug_viewer.cpp` merges the
  render mesh through `merge_skate_object` and decodes the **retail** collision (`decode_rwcmset` over a one-mesh
  RWCMSET1 wrapper) into the world triangles, so the board/off-board/respawn worlds all see it. Surface words and edge
  cosines are kept as decoded (INFERRED: same surface encoding as world collision).
- `skate3_deck_viewer --drop-object NAME[,FORWARD[,RIGHT[,YAW_DEG]]]` (repeatable; name matching ignores the sort prefix,
  e.g. `KickerRampMedium`) and `--dropper-list`. `parkassets.big` is found next to `--game-data` (`<data>/content/`).

PROVISIONAL / HOST in the slice: placement is a load-time drop (offset in the spawn frame, `--spawn`/`--spawn-yaw`
honoured), the object's XZ render footprint is centred on the drop point (retail pivot not recovered; the kicker's model
origin is a corner), and a brute-force downward ray snaps it to the highest surface below. Flat face normals (packed retail
normals not decoded), one material, no normal/specular maps, no grind splines yet (`0x00EB0004` tSplineData decoder
exists only in the old Python pipeline; rails are therefore not grindable yet), no live cursor/UI, no save write.

## Verification (2026-11-04)

Build: VS 2026 CMake `work/audio-focus-build`, Release, target `skate3_deck_viewer` (fresh build, no warnings or errors).
Runs: `private/board-v4.s3deck private/University.skate --physical-skater --game-data "G:/Skate 3 recomp/data/big"
--audio-volume 0 --hidden --no-menu`, logs and PNGs in ignored `work/dropper-verify/`.

- `--dropper-list`: `DROPPER catalog 119 objects`; all categories listed.
- `--drop-object KickerRampMedium,4`: `render tris 128, retail collision tris 128`, ground hit y=74.0018; screenshot
  `kicker-spawn.png` shows the textured kicker ahead of the skater.
- Script `work/dropper-verify/ride-kicker.txt` (three pushes, `--pos-trace 10`):
  - yaw 0 (`ride-kicker-y0.log`): deck y 74.09 → 74.88 with the nose pitched up to forward.y 0.52 over ticks 110-170,
    then lands back on 74.09 at tick 200, i.e. the skater rode up and off the kicker.
  - yaw 180 (`ride-kicker-y180.log`, `kicker-blocked.png`): the skater hits the vertical back face at z ≈ -429.88 and stops
    (velocity ~0, then rolls back) — solid collision.
  - control without the object (`ride-none.log`): y stays 74.09 and the path is straight.
- All runs: `SHUTDOWN clean`, `validation_messages=0`, exit 0.

## Next steps

1. Find the dropper/GodHand code through the TU3 string xrefs (input actions, `IsFengShuiShowingWarning`) for the retail
   pivot, snap (`AdvanceSnap`), FPS/Feng-Shui budget and placement validity rules.
2. Live in-game placement: GodHand cursor/camera with the recovered `input.cfg` bindings, add/remove at runtime (needs a
   rebuildable collision world instead of the load-time merge).
3. Decode the tSplineData rails in C++ so DMO rails/ledges are grindable; decode packed normals, normal/specular maps.
4. Map `content_save.hpp` DMO records to catalog ids and load/save placed objects.
5. Run the `objectdropper.apt` screen through the existing APT renderer.

## Update (2026-11-04, second pass): LB + B menu in the open world, brightness fix

- **Menu.** LB + B now opens the existing retail `objectdropper.apt` screen (`assets::ObjectDropperScreen`, previously park-only)
  in any district. When no exported `private/menu/park_catalog.txt` exists, `PauseMenuHost::set_dropper_catalog` builds the
  catalogue at runtime from retail data: super/sub categories from `db.big` `fe_park_categories` (super flag
  `Hash_24F106C93466A143`, label `Hash_551FA5F0841F22A9`, `icon`, sort `Hash_EBF090FD5D04A1C6`: the fields
  `tools/menus/export_menu_data.py` reads; RECOVERED labels such as "Props" / "Benches and Barriers"), items from the
  dynamic recipe (`<comp>` = sub name). 1 super ("Props", dmo1), 117 items; the two career-unlock objects are left out.
  Item rows show the recipe name: no `ID_SKATEPARK_OBJECT_*` string matched (PROVISIONAL label).
- **Placement.** The editor's cursor, camera, A place / Y delete and preview are the existing park-editor code; the preview
  box now uses the retail object's bounds. Placing writes `dmo:<name> x y z yaw` to `private/parks/<map>.layout` (HOST save,
  not the retail content save) and closing the editor reloads the district in place; at load the layout's `dmo:` lines are
  merged with retail render mesh + retail ClusteredMesh collision, footprint centred on the stored cursor point.
- **Brightness bug (fixed).** Merging object vertices into the map before the native world step changed the geometry
  fingerprint of `private/<map>.s3frames`, so `NATIVE_WORLD` and `RETAIL_SKY` were silently skipped and the map fell back to
  the washed-out stand-in lighting. Retail object render merges are now deferred until after `load_retail_world_materials`.
- **Auto exposure (experimental, off by default).** `--auto-exposure` drives the world exposure from the retail
  `rendering/auto_exposure` tuning (RECOVERED: min 0.75, max 2.5, target luminance 0.25, damping 0.5) with HOST frame-readback
  metering. Its luminance units are unconfirmed (it settles at the 2.5 maximum on University), so the default stays the
  authored maximum. (Since 2026-12-27 the switch runs the game's own rule: docs/rendering/SKY_POSTFX.md.)
- Verified (muted, hidden, `work/dropper-verify/menu2.log`, `menu-catalog.png`, `menu-after-reload.png`,
  `kicker-fixed-light.png`): menu opens via `--dropper-open-at` (test stand-in for LB + B), catalogue → item → place → close,
  reload places `ae_DMO_Glbl_BarrierPlastic` with 264 retail collision triangles; native world frames and retail sky present;
  validation 0. The test layout was deleted afterwards.
- Open: live placement without the reload, objects use the plain material path (no native world shading/lightmaps, look
  flatter/brighter than the map), off-board walking and respawn use the collision copy taken at load (fine after the reload).

## Update (2026-11-04, third pass): open-world dropper with live props

User report: the second pass was the park editor (only meant for parks), objects stayed invisible until the editor closed, and
then had no collision. Causes and fixes:

- **Open-world mode.** `objectdropper.apt` serves both tools: right after `kIsSpawner` / `SkatePark.IsWorldSpawner` its script
  uses `ID_PHONELIST_RESET_ALL_OBJECTS` and the `dropper` label (the park editor uses `editor`). The host always answered
  `IsWorldSpawner=false, AreWeInSkatePark=true`. `ParkEditModel::world_spawner` is now set outside `*Park` crossbar modes, so the
  movie shows its world-spawner HUD (Props bar only, Reset All Props, A Place / X New object / Y Delete). INFERRED from the
  constant order; the native implementation is still HOST. (`objectquickmenu.apt` is the properties panel: copy / paste /
  undo / style / colour; not used yet.)
- **No collision after the reload (root cause).** An in-place reload reuses the cached district `CollisionWorld`
  (`debug_viewer.cpp` retained_district_collision), so triangles merged into the rebuilt asset were discarded. All dropper
  collision now goes through new `CollisionWorld::set_dynamic` triangles (appended after the static ones, tested linearly by
  `query_bounds` / `debug_raycast`, no BVH rebuild), re-applied for every viewer.
- **Live props (no reload).** Placing in world-spawner mode adds the object to a per-map live list
  (`tools/deck_viewer/main.cpp` `dropper_live`): its retail render mesh goes to the new `VulkanRenderer::upload_dynamic_props`
  buffer (drawn with the map's opaque pipeline right after the map), its retail ClusteredMesh into the dynamic collision. The held
  object is previewed at the cursor the same way. All 119 objects' materials / textures are registered with the visual map at
  load (`DebugViewerOptions::dropper_palette`). Live props survive an in-place reload; they are session-only (not saved).
- **Too bright.** Objects had no lightmap, so the world shader showed raw albedo through the world tone chain at exposure 2.5.
  Dropper materials now set the HOST `SkateMaterial::host_dynamic_lit` flag → the sun + hemisphere-ambient path the skater uses.

Verified (fresh Release build, muted, hidden, `--no-controller`; logs in `work/dropper-verify/`):
- `live4.log`: LB + B stand-in → catalogue → Ramps → KickerRampMedium → A: `DROPPER live placed` at the cursor, collision probe
  15/25 downward rays hit live-prop triangles, top 0.64 m (kicker height); `live-preview.png` shows the held kicker at the cursor.
- `live8.log` (`--dropper-live-test KickerRampMedium`, same live path, then the push script): deck y 74.09 → 74.81 with the nose
  up 0.57 while climbing, airborne (state 201) peaking at 75.19, landing at tick 469 — ridden and launched with no reload.
- Validation 0 on all runs. Note for tests: the editor cursor reads the real XInput pad (use `--no-controller`), and scripted
  runs with `--menu-input` moved the cursor in one case; `--dropper-live-test` avoids that.

Open: off-board walking and respawn use collision copies taken at load (they do not see live props); props cast no shadows;
no grind splines; retail placement validity / Feng Shui budget / pivots still unrecovered; Reset All Props row not wired.

## Update (2026-11-04, fourth pass): the remaining gaps

- **Reset All Props.** Back while LB is held (the LB quick menu row) or while the dropper is open, Delete on the keyboard.
  The quick menu's object dropper / reset rows (PhoneListModel) are no longer greyed out. Verified: `rail2.log`
  "DROPPER reset all props (1)", worlds re-synced to the base 1,133,649 triangles, layout entry removed.
- **Saved.** Every place / delete / reset rewrites the `dmo:` lines of `private/parks/<map>.layout` (other lines kept); at load
  they come back as live props (once per map per process, so in-place reloads keep the live list). HOST save, not the retail
  content save.
- **Off-board walking and respawn.** When props change, the off-board `BoardWorld` (and the respawn world) is rebuilt from the
  live collision (`retail_collision_world(world.asset())`, which now includes the dynamic triangles). Cost ~440 ms per change
  on University (a hitch on place / delete; PROVISIONAL, could move to a worker thread).
- **Shadows.** Props are drawn in the shadow caster pass with the board / actor stream.
- **Grind rails.** `load_dropper_object` decodes the model's tSplineData (0x00EB0004) into native rails (RECOVERED layout, as
  TU3 GrindData::Add reads it); live props' rails are placed with `merge_skate_object` and the grind provider is rebuilt in place
  (`ViewerGrind::rebuild_provider`). Verified: RailLongFlatLow (9 m, 2 rails) adds 2 primitives (27,008 → 27,010) and both
  edges sit 0.51 m up along the rail at the right world position. **Not verified:** an actual grind on a dropped rail — the
  reference `scripts/grind_ledge.txt` planter grind also does not grind in the current build (its ollie no longer fires), so
  grinding needs its own investigation before dropped-rail grinds can be confirmed.
- Test hooks: `--dropper-live-test NAME[,DIST[,YAW]]` (spawn-relative, once per process), `--dropper-reset-at FRAME`.

## Update (2026-11-04, fifth pass): moving props

- **In the dropper.** With the cursor within 1.5 m of a placed prop it is outlined (cyan) and A picks it up
  (`ParkEditModel::pick_available` / `pick_request`; the screen goes to its manipulate state): stick moves it, left / right turn
  45°, up / down nudge 0.5 m, A places it again. Backing out (B / X / Y) puts it back where it was. HOST: the retail selection
  path (`ID_SKATEPARK_PICK_OBJECT`, highlight / group select) is not recovered. Verified (`move.log`): picked up, turned −45°,
  moved 0.5 m, placed and saved, its grind rail moved with it.
- **As the skater: hold RB.** Grabs the nearest prop within 3 m (on the board: the deck; off the board: the TU3 off-board marker
  transform) and carries it at the same offset and relative turn, snapped to the static ground under it; it is not solid
  while carried. Releasing RB makes it solid there and saves. HOST: retail has no recovered prop-drag input; RB was the user's
  request. Verified (`drag.log`, `--dropper-drag-test FROM,TO` stand-in): carried 24 m with the skater, collision removed on grab
  (base 1,133,649 triangles) and restored on release (1,133,777), new spot saved.

## Update (2026-11-04, sixth pass): retail object moving (recovered design; replaces the HOST RB carry)

The user rejected the RB carry. The retail mechanic, from the TU3 symbols, db.big and the Skate 2 Rust port of the same routine:

- **RECOVERED (TU3 names):** `Sk8::Physics::PhysState_OffBoard_Pushing::MoveObject` 82D45318; `PhysState_PhysicsGround::
  CheckForGrabbableObject` 82D39BB8; `GrabSplineQueryManager::GetDynamicObjectGrabSpline` 8275F858 /
  `ApplyForceToGrabSplineObject(Deferred)` 82760710 / 8275FF00; `GrabSpline::Init(eGrabbableObjectType, int, pegasus::tGrab*,
  Matrix44Affine, Vector3, rw::physics::Assembly)` 82585F58; `LWGrabbableObject::AddGrabSpline` 82E10160 (DMOs register through
  `LWDynamicObjectMan`'s `LWGrabbableObjectMan` interface); `Input::MoveObjectRumbleEvent` 8259D128;
  `PhysOutModule_Hud::UpdateHUDsAndObjectGrabbing` 82773788.
- **RECOVERED (data):** `physics_state_offboard_pushing/default` holds the MoveObject tuning (hash keys identical to the Skate 2
  Rust port): forward limit 3 (0x2258076B612569A9), backward 2 (0xF1C038722EC7D0C6), sideways 2.5 (0x096A4FA6489E5541), maximum
  torque 6 (0xAD327350D151B1E3), maximum force 20 (0x791421DDAF54C2D5), rotation curves 0xE4FF0185DA44CDBD / 0xBFB3BEF0BB2661C0,
  idle force curve 0x456327819B750B4E, normal tolerance 0x557FA142008FD7CE, height scale 0xFDE807D9B85A6AC2. Also
  `anim_moveobjects/default`, `rumble/move_object`, `scoring_tutorial/tutorial_moveobject`, speech 326..328 `dmo_move_*`.
- **INFERRED from the Skate 2 Rust port (MoveObject 82D923D0, verify against TU3 82D45318 before transfer):** off the board the
  skater qualifies against a grab spline authored on the object, holds it with both hands, and the stick (through the animation
  graph's MoveObjectZ / MoveObjectX / MoveObjectRot outputs) drives a vector PID on object velocity and a scalar PID on yaw rate;
  the clamped, jerk-limited, smoothed force and torque go to the object's physics assembly as a deferred ApplyForce message.
  The object is pushed physically; it is never carried.
- **Already in the C++ port:** the off-board grab scene (records, qualification CanGrabSpline 82E08DB8/82E08EE8, PlayerGrabSpline
  82D73FC0..) in `tools/deck_viewer/offboard_possession.hpp`, but its registry is created empty (`Registry::create({}, {}, {})`
  in `offboard_owner.hpp`), so nothing is grabbable.
- **Missing:** (1) the DMOs' `pegasus::tGrab` splines (RX2 section not yet identified among 0x00EB000x types); (2) a TU3
  transcription of OffBoard_Pushing (MoveObject and its state entry / exit); (3) the animation-graph MoveObject outputs;
  (4) a physics body for each DMO receiving the force / torque (no DMO body solver exists in either reference; mass and
  inertia must come from the DMO's RenderWare physics objects 0x00080001 / 0x00080002).
- The HOST RB carry is now off by default (`--host-prop-drag` restores it for comparison).

### Retail object moving: port progress (2026-11-04)

- **Stage 1 done: tGrab located and decoded (RECOVERED layout).** RX2 section 0x00EB001F in 102 of the 119 DMO models; absent
  exactly on props retail never grabs by hand (balls, vending machines, shipping containers, pylons, domino, I-beam, cracked ground,
  broken tile, garbage bag, cardboard box, miracle whip balloon). Layout: header {u32 grab count, u32 total points, u32 0, u32 ?,
  u32 record table (0x20), u32 point table, u32 approach table, u32 end}; 80-byte records {vec4 bounds min, vec4 bounds max, vec4 0,
  u32 points offset, u32 0, u32 approach offset, u32 word_60 (+0x3C), u32 0, u8 point count (+0x44), u8 0, u8 approach count,
  u8 0, …}; points vec4 w = 1 (pairs, e.g. the 9 m rail: 2 grabs × 4 points along the rail at y 0.5), approach vectors vec4 w = 0
  (the rail: (1,0,0) and (−1,0,0), one per side). This is exactly `grab_scene::Geometry {points, approach_vectors, word_60}`.
  `DropperObject::grabs` decodes it.
- **Stage 2 done: registration.** Live props are registered with the off-board grab registry (`offboard->grab_registry`, which was
  always empty) on every prop change: one `grab_scene::Object` per prop (frame = the prop's placement, object_vector_128 = its
  drop point), one `Spline` per tGrab record. Verified: RailLongFlatLow → "1 grabbable props / 2 tGrab splines", records accepted
  by `Record::from_geometry` validation. INFERRED / HOST: descriptor kind 1 for DMOs, `Dmo{0, 0, true}` provider fields, no
  physical assembly yet; the grab line sweep is still the `NoGrabWorld` stub (reports no occluder).
- **Remaining:** (3) transcribe TU3 `PhysState_OffBoard_Pushing` (entry / MoveObject 82D45318 / exit) from the TU3 image and verify
  against the Skate 2 Rust port; (4) the animation-graph MoveObjectZ / X / Rot outputs; (5) a DMO physics body (mass / inertia from
  RX2 0x00080001 / 0x00080002) that integrates ApplyForce (82760710) and feeds back the spline velocity and body position MoveObject
  reads; (6) confirm with a scripted off-board walk-up-and-push.
- **Stage 3 groundwork (2026-11-04).** TU3 listings produced with `skate3_ppc_listing` from `research/private/tu3/tu3-mapped.bin`
  into ignored `private/pushing/`: `MoveObject_82D45318.asm` (646 instructions) and the whole `PhysState_OffBoard_Pushing` class
  range 82D43B90..82D47278 (3,514 instructions: ctor 82D43B90, Reset 82D43D70, Enter 82D442D0, UpdateSpline 82D444A0,
  ComputePushNormal 82D448D8, MoveObject 82D45318, ComputeTargetHandIK 82D45D30, Start/UpdateTargetHandIKBlend 82D46218 /
  82D463D8, CalculateSkeletonPosition 82D46610; vtable 82327364, slots 2 / 5 = 82D44A10 / 82D449B8, 9..11 = 82D46FD0 / 82D46F68 /
  82D47108). RECOVERED: TU3 MoveObject loads the same attrib keys as the Skate 2 Rust port (`lis 0x2258` forward limit,
  `lis 0xF1C0` backward limit), so the Skate 2 modules are a valid structural guide when checked step by step. Port size: Skate 2
  `physical_player_pushing_{geometry,move,position}.rs` + `physical_player_offboard_pushing_{state,skeleton}.rs` ≈ 1,680 lines,
  plus the PlayerGrabSpline message route, the animation-graph MoveObject outputs and a DMO body.

## Update (2026-11-04, seventh pass): retail object moving works end to end (stages 3-6)

Walk up to a live prop off the board, hold **RB**, and push it with the left stick. Verified with a muted, hidden scripted
run (below). Code: new `tools/deck_viewer/offboard_pushing.hpp`, the `pushing_tick` hook in `tools/deck_viewer/main.cpp`
(after `fixed_tick()` in `control_tick`), and three fixes in existing code that blocked the chain.

### How the chain runs (and what was broken)

1. **Input.** RB → action-graph intent `GrabWorld` → Processed2476 bit 22 (`graph_skater.cpp`). INFERRED from the Skate 2
   action input fill (`action_graph_input_fill.rs`: `right_bumper → "GrabWorld"`); the C++ input already did this. So the
   retail grab button is RB, which is also what the user asked for originally.
2. **Ground qualification** (`grab::sync`, 82D324B0). Two bugs fixed:
   - The live-prop registration used descriptor kind 1 and no assembly. **RECOVERED:** query 82760508 mode 4 returns only
     kind-2 splines and skips objects without a ready assembly. Now kind 2, `assembly_ready`, assembly identity = object id
     (INFERRED), matching group −1 (wildcard).
   - `offboard_owner.hpp finish_ground` built the hips bone by composing the physical record pose, which is already
     world space, through `animation_to_world` again (bone ≈ 656,149,−808 for a skater at 294,74,−430). It now uses the
     animation record (`c.parts[23]`), as grab.rs specifies. Nothing could ever qualify before this fix.
3. **State 502.** The existing selector path (flag 304 → 2476 bit 21 → `OffBoardPushing`) now fires. The motion graph enters
   `Motion.OffBoard.MovingObjectNew` (`MVOBJ_HANDS_ON`, `MVOBJ_PUSH_*`).
4. **Motion graph.** It stopped at the first push tick on the unsupported condition `AngleAdjustByAnimationEndLessThan`.
   That condition is now in `animation/host` (`conditions.hpp/.cpp`) with the Skate 2 formula (82C9DB98: |wrap(blend target −
   last full angle)| / remaining frames < MaxDeltaAngle°). PROVISIONAL: the MovingObject behaviour's coefficients are not
   ported, so both angles stay 0 and the result is just "MaxDeltaAngle > 0". After the graph stopped, `checkpoint_stance()`
   dereferenced the dropped skater and crashed; `GraphSkater::checkpoint_stance` / `request_checkpoint_stance` now check it.
5. **Pushing** (`offboard_pushing::State`). Enter uses the descriptor qualified on the last BipedGround tick; the shared
   Ground Enter clears 152/156. Each tick: UpdateSpline, MoveObject, the DMO body, the skater follow, the registry frame
   update, and the continue decision. Pushing's Fill publishes `grab_object` as 304. The hook also writes
   `publication.offboard.flag_304` because this tick's Fill has already run.
6. **Exit** (selector back to 500): Freeze (body velocities zeroed), prop solid again, layout saved.

### Labels

- **RECOVERED (TU3 / db.big):** every tuning value (`Tuning::load`: limits 3 / 2 / 2.5, force 20, torque 6, tolerance 0.1,
  height scale 0, correction strength 0, skeleton distance 0.7, max skeleton speed 8, PID {20, 0, 40, 0.1} for both
  controllers, the curves for mass→force scale, tensor→torque scale, tensor→max rotation, rotation from push, rotation
  speed, idle force and skeleton movement, end exclusion 0.25 from `physics_state_offboard`). The TU3 MoveObject listing loads
  the attribute keys in the same order as the Skate 2 port. The correction-strength key (0xD982..) is absent in TU3, and its
  value is 0 anyway.
- **INFERRED (Skate 2 port 82D923D0 structure, checked against the TU3 load order):** the MoveObject maths order (vector
  PID P+I then D with an accumulating output; scalar PID D+I then P; the push-from-turn fnmsubs; the large/small-turn normal
  latch; the idle fade; the jerk limit; the smoothing; feeding the force back into the PID output). Also the Reset field set,
  UpdateSpline's swap/grip clamp and ComputePushNormal.
- **PROVISIONAL (host):**
  - Input cvars use their Skate 2 initial values (ForceSmoothing 0.1, PushFromTurn −0.25, MaxJerk 4).
  - Controls: left stick Y = MoveObjectZ, −X = MoveObjectRot, X = 0 (the anim_moveobjects graph node is not transcribed).
  - Hips = the Biped frame.
  - The continue test is "RB held and grip within 2.5 m" (stands in for IsSplineGrabbable / 8CC bit 24).
  - The skeleton follow keeps only the anchor term of CalculateSkeletonPosition, applied to the Biped controller's frame_0 /
    published 64 / Ground 80.
  - The DMO body: mass = render-bounds volume × 20 kg/m³ clamped to 5..200 kg, box inertia, planar Euler integration of
    force and Y torque, Y snapped to the static ground.
  - **Mass is not in the model's 0x00080001 / 0x00080002.** Decoded with the new `skate3_attrib_field_probe --dmo
    PARKASSETS NAME` mode, those are the RW collision Volume (96 bytes, type 6) and AggregateVolume (child box volumes).
    `livingworld_dynamicobject_characteristics` has only one generic collection.
  - CalculateCollisionResponse, the emergency exit, hand IK and the crouch are not ported.

### Verification (2026-11-04)

Command: `skate3_deck_viewer private/board-v4.s3deck private/University.skate --physical-skater --game-data
"G:/Skate 3 recomp/data/big" --audio-volume 0 --hidden --no-menu --no-controller --frames 30 --dropper-live-test
RailLongFlatLow,3,90 --script-input work/push-verify/push.txt`. Script steps: Y to step off, walk with RB held, push,
push and turn, release. `--dropper-live-test` now also places the prop and builds the grab registry before a
`--script-input` run. Log: `work/push-verify/push-final.log`.

- Ground qualifies at tick 258. `500 BipedGround -> 502 OffBoardPushing | MVOBJ_HANDS_ON`, then `PUSHING enter`: mass
  92.1 kg (PROVISIONAL), tensor 629.6, force scale 0.997, torque scale 0.468, max rot 0.886.
- Stick forward: force +19.95 N (clamped at the maximum), body speed 0 → 0.81 m/s. Stick released: braking −19.95 N. Turn
  input: torque −2.81 (6 × 0.468).
- The skater follows: 0.75 m behind the prop the whole push (prop z −429.60 → −427.65, skater −431.49 → −428.57).
- `PUSHING let go tick 601: GrabWorld released` → 500. `PUSHING exit: moved 1.95 m, turned −0.49°`. Collision rebuilt, saved.
- `GRAPH_SKATER summary: ... diagnostics=0`, `SHUTDOWN clean ... validation_messages=0`. The user's
  `private/parks/University.layout` was backed up (`work/push-verify/University.layout.user-backup`) and restored
  byte-identical.
- Not checked visually (hidden run). The 9 m rail turns very slowly with the provisional inertia.

### Diagnostics

`SKATE3_PUSH_TRACE=1` prints `PUSH_TRACE` (Ground grab chain every 5 ticks from tick 200) and `GRAB_QUALIFY` (the
qualification inputs: endpoints, approach, bone, box, local point).

### Next

1. ~~Port the MovingObject motion behaviour (82CA3A30 Update / 82CB3B40 Begin, coefficients, `anim_obj_mov_*` / force / crouch
   PhysOut fields from Pushing's Fill). This makes the angle condition and the push blend real.~~ Done 2026-11-06 (TU3 addresses
   82BB6A20 / 82BB6860; see the update below).
2. ~~Transcribe ComputeTargetHandIK, the hand IK blend and the full CalculateSkeletonPosition from the TU3 listing.~~ Done
   2026-11-06 (see "pushing's skeleton position, hands and stick" below).
3. Find the DMO body's real mass / inertia (the rw::physics assembly built at DMO spawn: trace `LWDynamicObjectMan` creation).
4. ~~Read the TU3 cvar initializers for kMOVOBJ_ForceSmoothing / kPushFromTurnScalar / kMaxJerkPerFrame.~~ Done 2026-11-06: TU3
   has no such cvars (folded literals, below).
5. Body-vs-world collision for the pushed prop (it currently slides through static geometry).

## Update (2026-11-06): the HOST open-world spawner is replaced by TU3's FE state 55

The LB + B open-world dropper (the passes above: free cursor, 45-degree turns, cyan pick box, Back = immediate reset) is gone from
`tools/deck_viewer/main.cpp`. The open world now runs the recovered FE state 55 (research/park_editor/entry_exit.md 5, port notes 5.10):
flow 122, the GodHand with the leash, the TU3 inputs / natives, CanPlace, the Reset All Objects popup, and the props in SKATER.P
(DynamicObjectsBackEnd::Data v4; `private/parks/<map>.layout` stays as the HOST copy). The live props (`dropper_live`), their collision,
rails, grab splines and RB pushing are unchanged.

## Update (2026-11-06): the MovingObject motion family is ported (the MVOBJ push cycles run as in TU3)

Code: `animation/host/include/skate3/anim/motion/moving_object.hpp`, `animation/host/src/motion/moving_object.cpp`; wiring in
`stock_gameplay`, `conditions`, `instances`, `settings`, `motion_host.hpp`; test `animation/host/tests/motion_family_moving_object.cpp`.

- **RECOVERED (TU3 listings, feature_dis.py):** InitMovingObjects::Begin 82BB63D8 (reset of SkaterAnim's MovingObjectsCoefficients at
  +15280, flags byte keeps bits 0..6); MovingObject ctor 82BB64B8 (`direction` strings PUSHLEFT .. PULLToPUSHRIGHT = 1..12, "still" or
  anything else 0; `BlendOutOverNextCycle`), Begin 82BB6860, Update 82BB6A20, ClampAngle 82BB79D8; AngleAdjustByAnimationEndLessThan
  factory 82BC6398 (MaxDeltaAngle default 2.0) and Activation 82BA7598; IsMovingObject factory 82BC4D60 (anglestart / angleend in degrees
  x 0x3C8EFA35, default 0) and Activation 82BA6038 (|movement| > 0.1, atan2(-x, z) in the inclusive, possibly wrapping arc). ISkaterAnim
  vtable 8231E170: vt+32 FootForward 82B97388 (natural / relative stance both 0 or both 1), vt+40 SetMirrorNextAnim 82B98788 (flags
  bits 22 / 21, consumed by the next Play's add_bind_pose), vt+88 / vt+92 get / set the block (82DFD7F0 / 82B971D8). Update's constants
  (2 degrees per tick, strength 0.01, speed / crouch 0.03, raw speed max 2.5, 60 fps) and its five attribute writes were compared
  instruction by instruction with the Skate 2 port's Skate 3 mode (motion_moving_object.rs): no difference. The strength curve is class
  0x97B0272A2A7E54F8 / "default" / 0xC3A15E5DE438066F, the layout +0xA0 PointNegGraphData8 the ctor's attrib instance points Update at.
- **Changed from the Skate 3 Rust reference:** its InitMovingObjects / MovingObject path registry is removed (TU3 reads no path there),
  and its IsMovingObject = "state == 502" is replaced by the TU3 sector test. The reference never enters MovingObjectNew, so the graph
  parity replays are unchanged (217 / 217).
- **Input record** (`stock::GameplayConditions::moving_object_record`): PhysOut OffBoard +0 / +4 / +8 / +C / +1C from Pushing's
  FillPhysOut 82D46FD0: the approximate skeleton speed and the smoothed force dotted with the hands' Z and -X axes, then the crouch.
  The viewer publishes it from `offboard_pushing::State::anim_object_record()`; zero in every other state (the OffBoard reset).
  INFERRED: the approximate-speed structure of CalculateSkeletonPosition (Skate 2 82D93690). PROVISIONAL: kMOVOBJ_ApproxSpeedBlend 0.15
  and kMOVOBJ_NoSpeedTimeout 0.1 s (Skate 2 initial values), the crouch (Reset's 0.5; its terms are not ported) and the current hands
  frame standing in for the blended one.
- **Host bug fixed:** `offboard_pushing::State::update_spline` gets a freshly rebuilt spline every tick, so its reach-side reversal
  ran every tick and toggled the grip offset: the hands jumped along the spline on alternate ticks (MoveObject's lever arm and the
  skater follow saw it too). It now re-applies the retained reversal first, as TU3's stored spline does.

Verification (hidden, build-parked Release, University from the recomp installation, `--dropper-live-test RailLongFlatLow,3,90`,
`--profile-dir` / `--career-progress-save` in a scratch folder): 500 -> 502 at tick 88; `MVOBJ_HANDS_ON` -> `MVOBJ_HANDS_ON_CYC` (not
moving: IsMovingObject false -> MVOBJ_Still) -> `MVOBJ_PUSH_CYCA` / `CYCB` while pushing (heading about 0 degrees); the rail moved
4.57 m; let go at 581; graph diagnostics 0; SHUTDOWN clean. Not observed live: the pull and transition directions (the
PROVISIONAL body rarely moves against the hands) and which AngleAdjust sub-state (Immediate / DelayedCycle) runs.

Next for this family: ~~CalculateSkeletonPosition's crouch terms (anim_crouch), the blended hands, and the anim_moveobjects graph node
that should produce MoveObjectZ / X / Rot from the stick~~ done the same day (next section; the stick mapping turned out to be the
input listener's, not an anim_moveobjects node).

## Update (2026-11-06): pushing's skeleton position, hands and stick are TU3 ports

Code: `tools/deck_viewer/offboard_pushing.hpp` (State), the pushing hook `pushing_tick` in `tools/deck_viewer/main.cpp`,
`animation/input` (`produce_object_move`), `tools/deck_viewer/graph_skater.{hpp,cpp}` (curves, OB_ObjectMv attributes). Tests: new
`tools/deck_viewer/offboard_pushing_tests.cpp` (ctest `offboard_pushing_units`, `offboard_pushing_stock`) and `object_move()` in
`animation/input/tests/input_unit_tests.cpp`. Two Sonnet subagents read the listings (reports kept in the session scratchpad);
the key points were re-checked by hand.

### MoveObjectZ / X / Rot come from the input listener (RECOVERED)

- There is no anim_moveobjects stick node. `anim_moveobjects` (class hash 0x97B0272A2A7E54F8) is the MovingObject behaviour's
  attribute class, already ported. The stick mapping is the ActionGraph input listener's helper **8259C4B0**, called by Fill
  825999F0 at 8259AAA0 right after 8259C260 with (left active byte, &{lx, ly, rx}, |left| = magnitude(fma(ly, ly, lx * lx))).
  It takes the left-stick angle (atan(lx / -ly), the shared quadrant code), wraps it to [-pi, pi] (x 0x3E22F983, floor, minus 1
  above 0.5, x 2 pi), uses |angle| / pi (0x3EA2F983) as the input of three inputlistener/default curves (keys 0x9ADFC2E222938C1E
  16 points, 0x1A1A7AC37A72DF87 8, 0x05BA8B52C23B3481 8; the Skate 2 port's OBJECT_ROTATE / X / Z), and publishes, always:
  OB_ObjectMvZ = curveZ * ly, OB_ObjectMvX = curveX * lx, OB_ObjectMvRot = clamp(right X + curveRot * sign * |left|, -1, 1).
- The graphs carry them: ActionGraph OffBoard `CreateMGIntentFromAGIntent` -> MotionGraph `MovingObjectNew` `AttachIntent` ->
  ProcessAnimAttributes handlers 82BDBBC4 / 82BDBBE8 / 82BDBC0C (unnegated) -> Processed 2784 / 2788 / 2792, which MoveObject
  reads at 82D4546C / 82D45470 / 82D454DC.
- Retail data: the rotation curve's y values are all 0, so **only right stick X turns a pushed object**; the X curve is 1
  everywhere (X = left X), and the Z curve is 1 near straight forward / back, dipping to about 0.54 on the diagonals.
- The Skate 3 Rust reference has no such producer, so `ListenerContext::object_move` is opt-in: the viewer passes the curves;
  the reference-parity contexts leave it empty.

### The pushing cvars are TU3 literals (RECOVERED)

TU3 has no cvar strings, storage or initializers for Physics_States_OffBoard_Pushing: the release build folded them into .rdata
literals, three of them pre-squared. Every value equals the Skate 2 port's initial value: ApproxSpeedBlend 0.15 (820994B4),
NoSpeedTimeout 0.1 / Crouch_Scalar 0.1 / worldPositionMinBlend 0.1 / ForceSmoothing 0.1 (820641A8), Crouch_Scalar_Initial 0.5
(8209975C), HandsZOffset 0.125 (820998F0), MaxHeightAboveGround +-0.025 (822F919C / 8208E9D8), worldPositionMinDelta 0.01 as 1e-4
squared (8209BE90), PushFromTurn -0.25 (8208ED00), MaxJerk 4 (82257308), CollisionBlendOut / In 0.95 / 0.5, MinHookToHips 0.005 as
2.5e-5 (822F8BE0), MinHookToHipsForExit 0.2 as 0.04 (822F92D4), OBP_MaxTimePartialRagdoll 0.4, PushingMaxArmLengthForIK 0.65.
HandsLevelToBeginIKBlend 0.1 is INFERRED (the 82D46B90..C80 compare not confirmed on its own). No bool is read: the emergency exit
and repush limit always run, the debug draw and kStayInState do not exist. Hand-checked: 82D45A54 `lfs 0x82257308` = 4.0,
82D46C9C `lfs 0x820641A8` = 0.1.

### CalculateSkeletonPosition, ComputeTargetHandIK and the hand blend (RECOVERED structure)

- **CalculateSkeletonPosition 82D46610** matches the Skate 2 port's 82D93690 instruction for instruction except that TU3 never adds
  the collision offset here (82D46EA0..82D46EEC: clamp, store +288, add (0, -height, 0), the 1e-4 minimum test x 0.1; hand-checked).
  Inputs: Processed+192 (effective matrix), Processed+2664 (state timer), OffBoard FeetIK +296 (the viewer's
  `feet.scalars_288_to_296[2]`). Keys in order: 96EC.. (twice), 702F.., 1348.., in the initial-grab branch 1348.. then 702F..,
  023D.. (alignment), 4E91.. (movement), 4243.. (max speed 8). It moves the raw-hand midpoint to the grip (not the hips 0.7 m out),
  integrates the crouch by -0.1 x (grip y - hands mid y) clamped to [0, 1] (Reset 0.5), blends from the authored reach point
  effective * (0, 1.2, 0.7216 + 0.125) while state timer <= 1.0 s (the later curve end), marks the hand IK targets valid when the
  position blend has fallen below 0.9, and turns by wrap(plane angle(effective X, spline direction)) x the alignment curve
  (0.18 -> 1 over 0.5 s).
- **ComputeTargetHandIK 82D45D30**, **UpdateTargetHandIKBlend 82D463D8** (affine blend 82E0A570 = the viewer's
  `foot_ik::interpolate_affine`) and **ComputePushNormal 82D448D8**: same as the Skate 2 port. **StartTargetHandIKBlend 82D46218**
  differs: under one frame it also clears the blend flag (82D463B0..82D463C8); TU3 reads the speed once from the OffBoard block +448
  (key not resolved). UpdateTargetHandIKBlend has no negative-coefficient assertion; its end test is signed (coefficient < adjust *
  0.001), so with a negative adjust the flag stays set at coefficient 0 (= the current hands).
- **FillPhysOut 82D46FD0** reads the BLENDED hands (+208) for OffBoard +0..+C and the crouch accumulator (+1136) for +1C; MoveObject
  reads the blended translation (+100) and the CURRENT hands' axes. Not ported: its extra OffBoard +0x10 (|turn x 60|, +1192), +0x14
  (+1196), byte +332 (flag bit 0 of +1200), +24 (object mass) and Ground+296 (repush delay).
- **Update 82D44A10** order: emergency exit, partial ragdoll timer, FeetIK, grab box, holding (Processed 2476 & 0x00400000),
  still-grabbable, collision response, then UpdateSpline / ComputeTargetHandIK / UpdateTargetHandIKBlend, CSP, MoveObject, the hand IK
  blend (+-0.2, [0, 1]), SetGrabHandTargets (left +560, right +576, max arm 0.65), Skeleton::UpdateOffBoardPushing 82BDF268 with the
  delta, the turn and a smoothed hold point (+416: hips + push normal x 0.65 at effective y + 0.72, stepped towards by approximate
  speed / 60; the skeleton clamps its position to within a distance of it), the grab notifications (unconditional in TU3), then time
  on the spline += 1/60.

### Labels in the port

- RECOVERED: the stick chain and curves, the literals above, the Update order, the CSP / hand IK / blend structure, the inputs'
  Processed offsets, the PointGraph evaluator (all pushing curves now use the TU3 82481E10 evaluator, not the host one).
- PROVISIONAL (viewer): the skeleton update is still the Biped controller: CSP's X / Z delta and the alignment turn (about +Y) are
  applied to its frame_0 / published 64 / Ground 80 frames; the Y term and the +416 hold-point clamp are not applied. The collision
  response and emergency exit (no HookToHips source), the re-grab of another spline (so StartTargetHandIKBlend is never reached), the
  grab hand IK that consumes the hand targets, and FillPhysOut's extra fields are not ported. The raw parts are the graph's animation
  record of the tick composed with the current skeleton root.

### MoveObject re-transcribed from TU3 (same day)

`offboard_pushing::State::move_object` is now a transcription of TU3 82D45318 (645 instructions, read by hand; every step cites
its addresses in the code). The first pass had followed the Skate 2 port's 82D923D0 structure, which TU3 does not share:

- **Speed limits, not force, are mass-scaled.** The forward / backward / sideways limits are multiplied by +1152, which UpdateSpline
  82D445A4 sets from the mass curve 0x57D3.. (the "force mass scale"). The port multiplied the output force by it instead.
- **No correction torque, no idle fade, no torque scale.** TU3 never loads 0xD982.. (correction strength) or 0x4563.. (idle-force
  curve) anywhere in 82D43000..82D48000. The small-turn branch only re-latches the target normal when |wrap(angle(current, target))|
  > the tolerance (82D456D0). The time without a force request (+1172) is counted but never read. The torque scale (+1156,
  UpdateSpline 82D4460C) is written and never read. Those two keys are dropped from `Tuning`.
- **The jerk limit acts on the force.** It is the change from the last applied force (+672), clamped to 4 N per tick (82BD3D90 with
  82257308). The port went through an acceleration with mass and scale conversions. The smoothing is 0.1 / 0.9 literals (+640). The
  vector PID's output (+1024) is set to the applied force. The vector PID 82D4E118 itself matches the C++ `VectorPid` exactly
  (integral blend, then P + I, then D, output accumulates).
- **Yaw PID rounding.** The error is rotation speed - (turn x 59.999996) with the product rounded first. The I and D terms fuse as
  fma(I, integral, D x derivative). There is no idle blend on the output. The torque is (0, output, 0) clamped again to the maximum
  torque and sent unscaled with the force and its point (deferred ApplyForce through [this+68]+12816, vtable +36).
- **Smaller points.** fma(rotation from push, Z, Rot) is fused. `ble` sends Z <= 0 to the backward limit, and an unordered Z goes
  to the forward one. An unordered rotation speed takes the small-turn path (bge). The angle wrap is TU3's floor form (fraction
  above floor, minus 1 above 0.5; +pi stays +pi). CSP's alignment uses the same wrap.
- **Record word 272** (GrabSpline::Init's last argument, 82586110). When nonzero it doubles the target velocity, sets +1200 bit 0
  and stores |velocity| at +1196. FillPhysOut publishes that flag as OffBoard byte 332 and the speed as +0x14, and +1192 =
  |turn rate| as +0x10. The DMO provider 82589130 passes 0 (`li r10,0` at 8258946C), so dropped props never take it. It may come from
  the LivingWorld provider 82C4BE80 (not checked).
- **Collision response.** Under +1200 bit 4 the velocity along half the skeleton collision offset (+656) is raised to at least that
  half-offset's length, then flattened (82D458F4..82D459D0). It is ported, but the viewer never activates it (no HookToHips source).
- Record fields MoveObject reads (retained spline at +720): +128 the object velocity (+848), +160 the body position (+880).
  Processed+496 is the ground position for the force point's height.

Effect in the viewer (92 kg PROVISIONAL rail, force scale 0.997, torque scale 0.468): the target speeds are practically
unchanged. The torque is no longer scaled down by 0.468, so the rail turns about twice as hard. The force now ramps by 4 N per tick:
the old acceleration limit of 4 m/s^2 per tick on 92 kg allowed 368 N per tick, so it never bit. Releasing the stick brakes with the
full PID force instead of a faded one.

### Verification (2026-11-06)

`ctest -C Release -j 4` (build-parked): see HANDOFF.md. Hidden push run (the recipe of `moving-object-port.md` in the side-session
notes, script `push3.txt`: walk, forward, forward + right stick both ways, sideways, back): 500 -> 502 at tick 87; MVOBJ_HANDS_ON ->
HANDS_ON_CYC -> PUSH_CYCA / CYCB; crouch 0.24 at the grab, 0 during the reach blend, then rising to 1 by 0.5 s and staying there
(at full crouch the animated hands are still about 0.1 m above this 0.5 m rail, so the integrator saturates; the hands came down
about 0.35 m as it rose); hands midpoint converged onto the grip in X / Z within 0.5 s; alignment angle -5 degrees at the grab,
then about 0.3 degrees; the raw-hips reach base within about 1 cm of the old Biped stand-in in X / Z; MoveObjectRot 0.78 from right
stick 0.8 (torque +-2.81); rail moved 4.99 m; let go at 621; graph diagnostics 0; SHUTDOWN clean.

## Update (2026-11-06): the pushing skeleton update (Skeleton::UpdateOffBoardPushing 82BDF268) replaces the Biped stand-in

Code: new `tools/deck_viewer/offboard_pushing_skeleton.hpp`; `offboard_pushing.hpp` (hold point, collision response, emergency exit);
main.cpp's OffBoardPushing case and `pushing_state_update`; `offboard_owner.hpp publish` (502 Fill). Tests in `offboard_pushing_tests.cpp`.

- **RECOVERED (TU3 listings, read by hand):**
  - **Update's hold point +416** (82D4508C..82D45180):
    - target = the current grip (+192) + 0.65 (820BB0EC) x the target push normal, at effective root y + 0.72 (8220E144);
    - hold += 82BD41B0(target - hold, approximate speed / 60, 0.1);
    - Enter (82D442F4) seeds it from Skeleton15872.
  - **82BD41B0** (no .pdata) is clamp_point(point r4, origin r5, maximum f1). **82BDEE08** (no .pdata) is the skate root 15760 =
    root 11920 x record board 6480.
  - **82BDF268:**
    - COM placement = clamp_point(hold, Skeleton15872 + motion, 0.3 [820D06C0]) through 82BDE310 with lift 0 (ComLift::update) on
      the OLD root;
    - trajectory = identity rotation + world-to-animation rotation x motion;
    - 82BE1058 with the turn, a zero correction and a zero COM blend;
    - Processed2468 |= 0x80000; Processed0..48 = root x drive frame 0;
    - Processed2480 bit 15: the held-board blend 82C041C0 from skeleton 11696 vt+116 (frame not resolved: PROVISIONAL target);
    - GeneralUpdate 82BDCA38; the next trajectory = identity.
    - Called at 82D451A0 while grabbing and at 82D45260 with zero motion / turn otherwise.
  - **82BE1058** (UpdateRootTransformsOffBoard; only caller 82BDF3B8; the Skate 2 port's 82B4492C):
    1. 82BE0CC0 on the root: Y off world up -> 10 % 82E0A570 blend towards upright, two VECFLOAT_SMALL tests.
    2. root x (trajectory x yaw {(c,0,-s),(0,1,0),(s,0,c)}, permute 822FB890), then 825C5710.
    3. The HookToHips correction: Skeleton16272 longer than 0.01 (820D0330) raises the root's move along it to cover 0.2
       (820D0334) of the rest.
    4. The COM-velocity step (zero for pushing).
    5. The trajectory / root poses reset; + (0, -0, 0) (822F88B4); world-to-animation = rigid inverse.
  - **CalculateCollisionResponse** (inlined, 82D44D3C..82D44DF0): offset +656 = offset x 0.95 + Skeleton16304 x 0.5; active (+1200
    bit 4) above 0.005 m. **ConsiderEmergencyExit** (82D44A28..): |Processed736| > 0.2 m latches the exit.
  - **The Pushing Fill** has no Ground Fill. Its FeetIK publication 82D785F8 (82D470EC) writes the feet bytes 306 / 307. **Pushing's
    Update** calls the FeetIK update 82D77330 (82D44AF4) and no UpdateGrindStates / Biped reckoning (82D8E3E0).
- **Viewer structure.** The 502 case runs the FeetIK update, the grab work (`pushing_state_update`: Enter, the continue decision,
  UpdateSpline .. MoveObject, the hold point, the DMO body), the TU3 skeleton update and GeneralUpdate. The Biped controller is not
  stepped in 502, as in TU3; the Ground Enter re-places it from the skeleton on the way back to 500.
- **PROVISIONAL / not ported:** the held-board branch's target, the Ground Enter the viewer still runs on entering 502, and the
  host continue test. (The board drop of Pushing::Enter is ported since 2026-11-07, below.)
- **Release wipeout of 2026-11-06: resolved 2026-11-07, test pollution, not this change.**
  - Each hidden run saved its pushed rail into the scratch profile's SKATER.P, so later runs had old rails where the pushed rail
    ends up.
  - The skater's following-COM body (part 25) stuck against one. Skeleton16304 = part 25 - the COM target grew to ~1.2 m, and the
    first Ground tick after release turned it into a launch.
  - With the user's profile copied fresh before every run, releases are clean and runs deterministic. 16304 stays ~0.
  - The board drop of Pushing::Enter was not needed for this; it was ported separately (next section).

## Update (2026-11-07): Pushing::Enter's board drop

- **RECOVERED (TU3 listing 82D44300..82D44364, inlined in Enter 82D442D0).** After Reset, the hold point and the FeetIK enter
  82D770D8, before the skeleton request 4, Enter switches on the SkateboardController's 448 (the state links it at +76, ctor
  82D43C50; `mtctr` / `bdzf` chain):
  - 0 / 1 / 5 (stopped / held / carried): word444 = 0, LetGoOfSkateboard 82D75440, 448 = 2;
  - 4 (returning): word444 = 0, 82D755E0, 448 = 3. 82D755E0 is the existing port's `State::hide`, checked against the listing:
    volumes off (82C06E58), the linear drive zeroed (+960 = 0 / 0 / 0, type 2), Board+8384 bit 6 cleared, the hand drive off,
    then 82D74D30's retrieval reset;
  - 2 / 3 (free / hiding) and anything above 5: nothing (word444 kept).
- Nothing else in the Pushing class (82D43B90..82D47278) reads +76. The Exit 82D47108 sends the Freeze message; vtable 82327364
  slot 5 (82D449B8) only clears skeleton flags. So after the release the board stays free in 500 until UpdateState 82D75F00
  retrieves it (OB_RetrieveBoard, or a mount through 2480 bit 19) or hides it (beyond MaxDistance, or board state 6). The
  Skate 2 port's pushing Enter makes the same RequestDropBoard call.
- **Port:** `tools/deck_viewer/offboard_possession.hpp` `pushing_board::enter` (the switch over the ported let_go / hide), called
  through `offboard_owner.hpp` `enter_pushing` from main.cpp's 502 Enter (log `PUSHING tick N: board drop, controller 448 a -> b`).
  Units in `offboard_pushing_tests.cpp` (`board_drop`: each state, the effect order, the hand release, the hide's retrieval reset,
  the untouched states).
- **Hidden runs** (muted, `--hidden`, scratch profile copied fresh each run):
  - At the grab (tick 85) 448 goes 1 -> 2 and the board group 4 -> 7 (released). The board lands on its wheels and rolls slowly
    away under the existing free-board physics.
  - The push is unchanged: the rail moves 5.01135 m / -3.35381 deg, the same as the no-drop run.
  - After the release the walk cycle is NB_WALK_FWD_CYC (no board) instead of BR_WALK_FWD_CYC.
  - Walking back and pressing Y retrieves the board (2 -> 4 -> 1 in 6 ticks), then BR_WALK_FWD_INTO_MOUNT and riding away
    (3.27 m/s after A). Deterministic, 0 graph diagnostics, no wipeout.

## Update (2026-11-09): the grab pushes the DMO's own rigid body (TU3), hands on the grip, no re-sync hitch

User report on the world-dmos build (their clip `M:\videos\Videos\2026-11-09 18-13-49.mp4` and a retail RPCS3 clip of the same
University bin being dragged): "frame drops still there hands dont attach at the correct point, the dmos dont have physics like falling
over for example the bin and also dmos like flicker". In retail the skater hugs the top of the bin and drags it tilted onto its edge;
here the skater pushed the side of an upright bin that slid.

### What was wrong (HOST)

- The old RB carry block (`--host-prop-drag` / `--drag-test` only) ended every retail grab one frame after Pushing's Enter: it saw
  `dropper_live::dragging` with RB "not held" by its own test, printed `DROPPER drag end`, made the prop solid against the skater again
  and re-synced the world copies (258 ms). The prop's pool body then rejoined the pool, the skater woke it, and the PROVISIONAL planar
  stand-in and the pool body both moved the prop: the held object's jitter / flicker and the buggy collision. The block now only ends
  drags it started (`host_drag`).
- Every grab, release and prop freeze rebuilt the off-board / respawn BoardWorld copy (1.13 M + 138 k passive world DMO triangles) on
  the main thread: one 260..480 ms frame each (the ~0.4 s freezes in the clip).
- The push moved the prop with the planar stand-in (`offboard_pushing::Body`: render-bounds mass, yaw only, Y snapped), so nothing could
  tip, and the grab hand IK was not consumed.

### TU3 (RECOVERED, IDA copy research/private/tu3/symbols/sk83_tu3-worlddmo.i64, dumps worlddmo/push1..push14)

- MoveObject's force / torque go to the grabbed DMO's own rw::physics body. ApplyForceToGrabSplineObjectDeferred 8275FF00 queues
  {descriptor, force, point, torque, type 1} at GrabSplineQueryManager +0xA40; 827601F0 (vtable +8) processes it:
  - vt+0x48 82760698 -> LWDynamicObjectMan (grabbable interface) slot +0x10 82C4C370 -> DynamicObject 82C52DC0 -> 82D9CC78:
    Part::Activate, RigidBody +0x90 += force. +0x90 is the external acceleration DynamicUpdate resets to gravity (port: body words
    36..38, `body[36+k]=simulation[36+k]`); the force is NOT divided by the mass (Body::AddForce 82D9CA30 multiplies by mInvm +0x7C,
    this path does not). The point is not used.
  - vt+0x4C 82760710 -> slot +0x14 82C4C3E0 -> DynamicObject 82C52E68 (skipped while +0x10E0 bit 0x40) -> 82C52EE0 -> 82D9CCF0:
    Part::Activate, RigidBody +0xA0 = torque (set; words 40..42, cleared by DynamicUpdate).
  So the clamped force (<= 20) and torque (<= 6) are a linear and an angular ACCELERATION of the pool body; friction, contacts and
  tipping come from the one simulation.
- The grab record's object velocity (+128 -> +848) is GetPartVelocity(0) (DynamicObject Entity vtable +0x78, 82C565C0), passed by
  LWDynamicObjectMan::GetGrabSpline 82C4B960 to GrabSpline::Init 82585F58: the body's centre-of-mass linear velocity.
- Update 82D44A10 calls SkeletonController::DisableHandCollision(5) 82D91298 every tick (82D44B14) and, after MoveObject, the hand IK
  blend +1132 (+-0.2) and Skeleton::SetLeft / RightHandIKTargetPosition 82BD9728 / 82BD97D0 with +560 / +576, max arm 0.65.
- Exit = vtable 82327364 +0x14 = 82D449B8: it only clears skeleton flags; nothing is sent to the object (the body goes on under the
  simulation). The earlier note that 82D47108 sends a Freeze message is wrong: 82D47108 (+0x2C) is the sync-log CRC.
- Every Update also sends a type-2 message (8275FF90 -> 82760780 -> slot +0x18 82C4C450 -> the object's vt+0x78 82C485D0 (1)): it
  sets DynamicObject +0x10E0 bit 0x20 (reader not found).

### Port

- `dmo_physics::push(key, force, torque)` (82D9CC78 / 82D9CCF0 semantics), `point_velocity`, `tensor_y` (INFERRED: UpdateSpline's
  Y tensor = 1 / the world inverse inertia about +Y).
- main.cpp `pushing_state_update`: Enter takes the prop's pool body (mass = the characteristics mass, tensor Y), keeps it solid and in
  the pool (`dropper_live::drag_in_pool`), no collision rebuild; each tick the record's body position / COM velocity, MoveObject, then
  `dmo_physics::push`; the prop follows its body (physics_tick). The spline and the grab registry frame use the prop's full rows (a
  tilted prop's spline tilts). A prop without a pool body (no recovered hull, e.g. the cylinder bins) keeps the PROVISIONAL stand-in.
- The 502 case applies DisableHandCollision(5) (the same five volumes as the HandPlant case) and the hand targets as SkeletonIK
  external targets of limbs 2 / 3 with the blend, clamped within 0.65 of the animation's hand target (INFERRED as plants.hpp reads
  82BD9728), before GeneralUpdate.
- HOST world copies off the main thread: the BoardWorld is built on a worker from a snapshot (the map's own triangles shared once per
  map, the props / park triangles copied, the passive world DMOs placed by the worker) and swapped in when ready; then the grab
  registry and grind rails follow. Main thread per change: snapshot 0.5..11 ms + swap ~5 ms; the copy lags the change by ~0.3 s.
- Diagnostics: `--frame-timing` (FRAME_SLOW lines over 20 ms with the host rebuilds), `--script-live` (a script one tick per frame in
  the frame loop, as `--record` without PNGs).

### Checked (hidden, Easy, scratch profiles, University; build .TESTING BUILDS\builds\world-dmos)

- Rail push (push3, RailLongFlatLow, 125 kg pool body): grab and release cause no re-sync; the rest re-sync ran on the worker (main
  thread 0.5 + 4.6 ms); slowest frame 60 ms (one frame after the grab) against the 480 ms freeze before; body speed 2.82 m/s against the
  3 m/s limit x 0.94; hand IK blend reaches 1.
- Newspaper box (15 kg, box hull): under the forward push it tips onto its side and is dragged lying at ~2 m/s; no wipeout. A first
  run with the grip-point velocity (the stand-in's) flung it and wiped the skater out; the COM velocity (82C565C0) does not.
- Bin (GarbageCanContemporary, no pool body): the stand-in path, grab / release re-sync on the worker (main thread 6..7 ms).
- Screenshots mid-push: the hands are on the box at the grab.

### Open

- 27 parkassets DMO models have no pool body because their hull has cylinder volumes (RW type 5; also capsules): the bins
  (GarbageCanContemporary, SOHOGarbageCan, GarbageCanSquare, Ind garbageBin, DT garbageBinAngular, TinTrash), OilDrum, MetalKeg,
  mailboxes, benches, barriers, potty, dumpster, patio table, shopping cart, lamp pole... The TU3 cylinder GP is recovered in the
  session notes' cylinder-gp.md (layout, GP construction, bounds, features, intervals, mass); the separating-direction helpers
  RimToEdge 82AD02A8 / RimToRim 82AD0708 are not transcribed yet.
- The +0x10E0 bit 0x20 "grabbed" flag's reader; the bin renders darker grey than retail's white bin (not investigated).

## Update (2026-11-09, later): cylinder, capsule and sphere hulls get pool bodies (the bin can fall over)

- 27 parkassets DMO models had no pool body because their hull has cylinder volumes (RW type 5) and the loader rejected the type;
  capsule and sphere entries were never pipeline entries either. The TU3 cylinder GP is recovered and ported (research/CYLINDER_GP.md);
  `dmo_physics::make_shape` now takes every enabled sphere / capsule / box / cylinder volume as a hull entry and the cylinder / capsule
  mass branches of ComputeSimpleInertia 82AE7228.
- Checked hidden (University, DownTown, Industrial idle): every census-spawned world DMO has a pool body (19 / 30 / 14, none without);
  clean shutdowns. The bin (25 kg, characteristics uni_garbagecancontemporary, one cylinder entry): pushed forward it tips over and
  rolls ahead of the skater; pulled back it leans toward the skater (~15 degrees, the retail clip's drag) until the skater's body meets
  it and ConsiderEmergencyExit lets go; nudged by the board it settles upright and sleeps. The bin is white in sunlight (the grey in the
  user's clip was shade).
- Open: AddRimToRimCandidates (cylinder pairs); whether the retail drag keeps the bin leaning on the skater's chest longer (the skater
  body / DMO contact during 502 and the emergency exit); no rolling drag (a rolling bin rolls on until it meets something, as TU3's
  drag-free DMO bodies would).

## Update (2026-11-17, branch bug-stuff): "object dropper is very buggy" play-through

User report without details. The open-world dropper (FE state 55, LB + B outside a park) was played in hidden runs on
University: `--dropper-open-at N`, and the real LB + B through `--record DIR --script-input` (`30 hold LB 15`, `35 hold B 3`;
`--menu-input pad=` presses do not reach the LB + B check, which reads the real pad or the record script), the in-menu
presses with `--menu-input "F:pad=x/2,..."`.

Worked as TU3 describes (no change): flow 122 (PinPlayer, stop gate, start ring), catalogue (X), pick (A), move (LS), rotate
(RT + LS), camera (RS), raise (D-pad), place (A), pick up a placed prop (A on hover), delete (Y), Reset All (Back -> the
ID_DMO_RESET_CONFIRMATION popup -> A: the spawned props go, world objects stay), leave (B), enter again; skating into a placed
construction barrier bumps the skater (`RidingIdle.Bumped`).

Fixed:
- **Debug lines over the open-world dropper.** main.cpp switched the viewer's reference gizmos ON whenever FE 55 was open (a
  leftover from the HOST dropper, whose held preview was drawn as debug lines): the 50 m world axes at the origin, the spawn
  arrow at the skater's start and the map's bounding box were drawn across the screen. The TU3 GodHand draws only its own axis
  gizmo (park_editor_host.hpp `gizmo`); now only the HOST dropper without a GodHand sim shows the reference lines.

Found, not fixed here (DMO physics, viewer/examples/dmo_physics.hpp):
- **Placed multi-box props never fall asleep.** A GodHand placement holds the item ~0.7 m above the ground and the body drops
  into place. `--dropper-live-test NAME,4,0,0.7` (a 0.7 m drop): the Pylon (1 hull box) freezes on landing; the
  ConstructionBarrier (3 boxes), KickerRampMedium (15) and BenchBarcelona keep |v| 0.01-0.07 m/s, |w| 0.02-0.07 rad/s and an
  energy of 1e-3..1e-2 (MinEnergy 1e-5) for 800+ ticks with 4-12 ground rows a tick; the barrier crept 0.33 m on flat ground in
  10 s. Every awake body is re-moved every frame (the dmo-frame-drops branch makes that cheap). The coplanar 4-row reduction
  (world_contacts.cpp, 82779EB0) and the solve are TU3 transcriptions.
  Follow-up the same day (`SKATE3_DMO_RAW` / `SKATE3_DMO_ROWS` / `SKATE3_DMO_TRACE`): only the barrier's base box touches; its rows
  come from several ground triangles of University's spawn plaza whose normals differ by ~2e-4, so the 4 kept rows (they span the
  whole 3.6 x 0.74 m footprint) sit 0..2 mm above the ground. Where a row's predicted separation stays positive, the contact target
  (publish_contact_candidate, contact_builder.cpp) applies the row's restitution (min(prop, world) = 0.4): the body hops by
  0.4 x one step of gravity, |v| = 0.4 x 9.8 / 60 = 0.065 m/s, every step, and the sleep energy (sleep_tail, body_update.cpp:
  |v|^2-type, not mass-weighted) never gets under MinEnergy 1e-5. The 1 kg pylon (restitution 0.35, a 0.3 m footprint) damps out
  and sleeps. Every step of this is the transcribed TU3 path (as research/park_editor/entry_exit.md found for the KickerRampMedium:
  without the reduction it slept), so TU3 is INFERRED to keep such a prop awake on this ground too. Not changed: a sleep clamp or a
  restitution threshold would be a guessed rule in solver code the skater shares. Needs retail evidence (a capture of a barrier
  dropped on the University spawn plaza) before any change.
- Each place / delete costs ~45 ms on the main thread (world copy snapshot ~28-35 ms + swap ~17-20 ms): a hitch per change
  (the dmo-frame-drops branch's area, listed there as open).

## Update (2026-11-17 evening, branch bug-stuff): entering "sometimes just doesn't work", the open lag, grabbing

User: "when i enter it sometimes just doesnt work and even when i do it lags for a little when opening" and "prop grabbing is still so
broken ... the orentation when grabbing is off and the grab point".

**Entry (fixed).** Flow 122 (8270A5F0) opens state 55 only when the skater's speed squared is <= 0.0025 within 4 s
(research/park_editor/entry_exit.md). RECOVERED (Sonnet subagent, dumps research/private/tu3/symbols/bugstuff/pin1):
- cMsgPinPlayer 0x7949DAC1 -> `PlayerUI::ReceivePinMsg` 82899C90 -> `Command(PlayerPinData)` type 7 -> `SkaterManager::OnCommand`
  82597A70 case 7: the local Actor's +0x770 |= 0x04000000 (unpin clears it).
- `Actor::GenerateActionGraphIntents` 82594310: the intents are cleared; the pad Fill runs only when that bit is clear (or the PhysOut
  byte +0x4B is 0: not identified); a pinned actor gets `Skater::ForceBrakeIntent` (830BE1C8) = 1. ActionGraph_OnBoard's ForceBrake
  state makes the MG intents Brake and ForceBrake = 1, so the skater brakes to a stop (the MotionGraph's Brake.Moving ->
  Brake.Stationary -> ForceBrake).
- D in phase 1 is SkaterManager+0x148 (the local Actor); vt+0x18 = `Actor::GetVelocity` 82592940 (the PhysicalPlayer output
  velocity), compared as dot3. A wiped-out player exits at once. A timeout or a failed ring shows nothing (no popup, no sound).
- The port only zeroed the player's pad: a rolling skater coasted (4.5 m/s after 4 s on flat ground), and nothing opened, after the
  controls had been frozen for 4 s. Now `GraphSkater::set_pinned` (main.cpp, from `world_spawner::pinned()`) skips the listener and
  publishes ForceBrake = 1, and flow 122's 4 s clock counts game ticks (`Frame::game_dt` = steps / 60; it counted frame time, which
  in hidden scripted runs is 33 ms per tick). Hidden runs: LB + B at 8.5 m/s brakes (B_BRAKE_CYC -> B_STAND_TRANS) and opens 130 ticks
  later; standing, standing off the board and walking open at once.

**The open lag.** No frame over 20 ms at the open (`--frame-timing`, `SKATE3_HIDDEN_UNCAPPED=1`, first open of the session). The lag
was the pinned wait above. TU3 also turns on a loading tag for the wait (phase 0 `EnableLoadingTag(FE, true)`; not ported).

**Grabbing (first pass: not reproduced; the user then named the RB grab and the causes were found, next subsection).** Neither the
dmo-frame-drops nor the dropper-held work touched the grab facing or grip.
- RB grab (state 502) of RailLongFlatLow: qualifies ~1.7 m from the grip, CalculateSkeletonPosition pulls the skater in over 0.5 s,
  the alignment ends at 0 degrees, both hands on the rail (top-view stills).
- The bin's tGrab: 8 arcs on the rim at 1.24 m, each 12 points stored per segment as P0, P0, P1, P1 (so 4 distinct points, 3
  segments), one outward diagonal approach vector each. Walking past a bin never qualified (CanGrabSpline's |forward . chord| < 0.8
  and side tests). `polyline::nearest_distance` resets its running length on a zero-length segment (transcribed as TU3's post-add
  zero select), so with these duplicated points the qualify grip lands at the last segment's start: worth checking against TU3
  82D2CFE8 if the bin grip looks wrong.
- Dropper pick-up (A on hover, FE 55): a barrier at yaw 30 is held at exactly its rows, the cursor jumps to its centre (0x82889B40),
  and it is placed back unchanged. The prop's live record follows its body every tick (`physics_tick` -> `follow`).
- Diagnostics: `SKATE3_PUSH_TRACE=N` traces the Ground grab chain from tick N; with it, `GRAB_SPLINE` lines print each live prop's
  tGrab in world space (first four props).

### RB grab: the qualified tGrab and Pushing's own post-physics (2026-11-17, later; user: "RB grab on foot")

Two port-side causes of "the orientation when grabbing is off and the grab point", both fixed:

- **The wrong tGrab.** RECOVERED (Sonnet subagent, dumps research/private/tu3/symbols/bugstuff/gid1..3): every tGrab is its own
  grab spline with its own id. `Sk8::DynamicObject::InitSplines` 82C535C0 gives each record `LivingWorldEntity::mNextGrabSplineID++`
  (`LWGrabbableObject::AddGrabSpline` 82E10160); the DMO body provider 82589130 uses `(part id << 8) + index`. A query record is one
  spline; the Ground decision 82D324B0 stores the qualified record's descriptor {2, spline id} at +152 / +156; the data request
  resolves exactly that spline (`LWDynamicObjectMan::GetGrabSpline` 82C4B960 -> `LWGrabbableObject::GetGrabSpline` 82E10370, an
  exact map lookup); `PhysState_OffBoard_Pushing::Enter` 82D442D0 copies the resolved record and does not re-select. The port gave
  every spline of a prop the descriptor {2, object id}, so Enter picked the spline whose midpoint was nearest the hips (HOST): on
  the ConstructionBarrier that is #5, the bottom edge (approach -Y, 6 cm under the ground), while the skater had qualified #1, the
  top edge on his side. The hands went down to the ground and the skater turned to that edge. Now each spline's descriptor id is
  `(object id << 8) | (index + 1)` (= its geometry id) and Enter uses the qualified index; the Ground's retained descriptor in 502
  is the same id. Checked hidden: barrier grab 5 -> 1 (grip 0.20 m below the hands' midpoint, was 0.57 m), rail grab 0 (qualified
  0), newspaper box grab 0.
- **BipedGround's bail checks during a push.** RECOVERED: the Pushing vtable 82327364 +40 (post-physics) is 82D46F68: the shared
  collision check 82D90148 (`ground_lifecycle::check_collision`), then wipeout request 25 when the FeetIK's byte 305 is set (both
  feet lost for > 20 ticks or history > 40, 82D775D8: `ManagerState::flags_304_to_307[1]`). The port ran BipedGround's post
  82D32AA0 in 502 as well, whose skeleton-displacement request 32 bailed the skater 20 ticks into pushing the newspaper box (the
  15 kg box tips onto its side against his body). Now 502 runs 82D46F68's checks. The box is pushed 9.4 m lying on its side, released
  with RB, no bail (stills: side-session notes bug-stuff-rb-grab-after.jpg).

## Update (2026-12-04, branch object-dropper): the world ticks under the dropper / editor, the place hitch, set object to marker, Reset Props

User report: "placing objects stutters the game, cant set object to marker, object dropper stops the game ticking so props dont move
make sure the game ticks, and park editor has the same issues as object dropper but also resets props doesnt work". TU3 evidence from
two IDA passes on copies of the partial-symbol database (side-session notes `ce-object-dropper-ida-a.md` / `-ida-b.md`, dumps
`research/private/tu3/symbols/dropper-a`, `dropper-b` in the cpp checkout). Labels as above.

### The world keeps ticking (FE states 53, 54, 55)

- **RECOVERED.** The FE state manager pushes PauseMan only for states whose row in the table `byte_83026088` (stride 24, by state id)
  has byte 0 = 1: `StateManagerFrontEndBase::UpdateOnEnter` 82D09998 -> vt+0x20 825EBE18 = `PauseMan::Push(3 FRONTEND)`, the leave
  82D09848 -> vt+0x24 825EB290 = Pull. Byte 0 is 0 for 53 (the park editor), 54 (its quick menu) and 55 (the open-world spawner), 1 for
  56 (the pause menu); flows 119 / 121 / 122 push nothing either. `SimController::Update1` 8285C928 runs `Simulation::SimUpdate1`
  82859E70 (the DMO update 82883738, the islands, the living world, AI skaters, the challenge timers) whenever PauseMan bit 1 is clear,
  so the whole simulation runs under 53 / 55. The "pause" of 55's OnEnter 825C5B78 is `Sk8AppMan+0x98` = **DataSysMan** vt+0x4C 82726BF0
  (`DataMan+0x34 mSubmissionsAllowedState = 0`: no replay / rewind frames are recorded; its leave 825C5FA8 calls ResetSystem and turns
  them on again; 53's leave 825C8410 calls `EraseAllButLastNFrames(2)`). 55 keeps the skater, pinned (flow 122's cMsgPinPlayer: the pad
  listener skipped, `ForceBrakeIntent` 1.0, physics as usual); 53 has none (cMsgUnspawnPlayer -> DestroyPlayer).
- **Port before.** `PauseMenuHost::holds_game()` counted the dropper's screen, so the frame loop held every tick (main.cpp `held`):
  a placed prop hung where the GodHand left it until the dropper closed, nothing else moved (the hidden runs' tick counter stopped at the
  entry: base logs below).
- **Port now** (main.cpp `editor_world` / `spawner_world_ticks` / `editor_world_only`): 55 is not held: the game ticks with the pinned
  skater. 53 holds the (unspawned) skater, and the DMO pool steps alone at 60 Hz each frame (`dropper_live::physics_tick`'s own clock).
  Not in a TAS run or a demo playback; a recording is already marked unverifiable while the dropper is open (`history_watch`), so demos,
  TAS, Party Play and online re-simulation are untouched. The Replay Editor captures no frames while the dropper is open (DataSysMan).
  HOST / not ported: 55's leave ResetSystem (the replay buffer) and 53's EraseAllButLastNFrames(2).

### The place hitch (HOST costs, measured)

TU3 builds collision volumes off the game thread (the fuserJob) and places a DMO as one entity. The port's costs on a place, hidden,
capped (~33 ms frames; FRAME_PROFILE / --frame-timing / --park-edit-timing; logs in the session scratchpad `base-*` vs `new-*`):
- **Open world (55, University, two barriers).** The world-copy snapshot (`start_world_copy`) copied the whole collision asset
  (1.13 M static triangles) whenever a prop body was awake, and a prop just placed always is: 11.2 ms on the place frame (28-35 ms in
  older notes). Now `dropper_live::resting_dynamic` copies only the dynamic tail and the passive world DMOs' model meshes are cached
  across copies: 0.19-0.23 ms. The copy's swap freed the replaced 1.27 M triangle BoardWorld on the main thread (5.7-7 ms, twice per
  placed prop: when it lands and when it falls asleep); it is freed on a detached worker now.
- **Park editor (53, Starter Full: `retail StartPark.skate --world dist_startpark_full`, 256 pieces).** Each pick-up / place uploaded
  the dynamic collision with a fresh tree over the 57,002 fused triangles, 8.1-10 ms, on the frame the fuser job landed. Now
  `CollisionWorld::set_dynamic` keeps the tree when its triangles are unchanged (a DMO placed / picked up / moved), and the fuser job
  builds the fused part's tree on its worker (`CollisionWorld::build_dynamic_tree`, taken by `set_dynamic` only when its indices and
  points match; the same tree as the in-place build: ctest `collision_contract`): 1.0-1.4 ms. The park's object meshes come from
  `park_session::local_collision`'s cache instead of decoding every object's ClusteredMesh on each edit.
- Left: the dynamic props' vertex upload (1.7-4 ms CPU when the editor's buffer changes) and the open-world copy's worker build
  (~0.4 s on the worker; the copy lags the change, as before).

### Set object to marker: the object HUD (RECOVERED unless marked)

- **The HUD.** `PhysOutModule_Hud::UpdateHUDsAndObjectGrabbing` 82773788 shows the "signup" component (`Sk8::HUD::SignUpHUD`, data type 1
  = a DMO, +0x30 the object id) every frame while the skater is off the board with an object to grab (the owner of the held / qualified
  grab spline, or the interactable object), and hides "phonelist" meanwhile; `hud2/actionoverlay2` state 4 (`kActionOverlayState_DMOGrab`):
  `InitDMOHUD` reads `HUDComponents.DMO_GetParams` 8265D2E0 = [cannot upright, cannot reset, a marker is placed, the object is on the
  marker, false]: DMO0 (upright) / DMO1 (reset) alpha 30 when they cannot, DMO2 = `ID_ACTIONOVERLAY_ADD` (D-pad right) or
  `ID_ACTIONOVERLAY_REMOVE` (D-pad left). The HUD's input `sub_82666430`: D-pad up = Upright (sound 0x2BDE9C0A, cMsgUprightDMO
  0x905C8249), down = Reset (needs CanReset; 0x773962FD, cMsgResetDMO 0x31806EF2), right = Add (0xBC07C945, cMsgAddDMOToSessionMarker
  0x573CEC45), left = Remove (0xF7C02DF1, 0x9E9C95A1). INFERRED: the D-pad bit mapping (the FE button table order).
- **The marker's set.** SessionMarker (vtable 0x82315940) keeps `mDynamicObjectLocatorInfoMap` (+4, 50 nodes). PlayerUI's Add handler
  82899ED8 needs a placed marker and the object's **locator**: an Object Dropper spawn has the null asset id (82899F64) and is not added
  (only its sound plays). Add 8289BC90 saves the locator's current transform and re-saves overlapping marked ones (tolerance 0.05);
  locator +0x98 |= 0x10. A successful Set clears the set (82898FC8 -> slot 0x3C). Go To Marker runs
  `ResetDynamicObjectLocatorsInSessionMarker` 8289C1B8 just before the teleport: what sits on each saved spot goes to its initial stream
  transform (locator-less objects culled), the saved object to its saved transform.
- **Reset / Upright.** `CanResetDynamicObject` 82C4B000: the reset list's (82C4A788) initial-transform boxes do not overlap the local
  skater's capsule (height 0.35, radius NOT FOUND); `ResetDynamicObject` 82C4B5F0 sends them home (an Object Dropper spawn is culled).
  Upright 82C4B8C0 runs `sub_82C56780` each tick for up to 2 s (until within 10 degrees): mTorque (+0xA0, set) = 60 (axis s - (along +
  0.1 perp)), s = A (3 + 2u), A = max(min(angle, 70 deg) - 5 deg, 0); `*(Part+0x48)` (u, the fallback axis) NOT FOUND.
- **Port.** `tools/deck_viewer/dmo_marker.hpp` (the set, the reset list, the restore; ctest `dmo_marker_units`), main.cpp: the HUD's prop
  (`dmo_hud_prop`: the Ground's qualified tGrab in BipedGround, i.e. RB held, or the pushed prop in 502), the D-pad actions (only while LB
  is up: HOST, LB + D-pad is the marker's), `apply_dmo_moves`, the marker hooks (`marker_step`: placed clears, teleport restores); the
  HUD through `MissionEntryModel::View::dmo` (`assets/src/mission_entry.cpp`: state 4, `DMO_GetParams`, InitDMOHUD again when the rows
  change); Upright in `dmo_physics.hpp` (`request_upright` / `upright_drive`). PROVISIONAL: the volumes (the render-bounds box for the
  hi-LOD volume, the skater capsule's radius 0.3 at the Biped frame), P = the model's half extents. A reset of the held object ends the grab
  (its spline is gone). Not ported: the interactable-object half of the HUD (no DMO assemblies in the port's interactable line batch), the
  board hide of ResetDynamicObject (RequestHideSkateboard 825924C0), skate.Park objects (not in the port's grab registry).

### Reset Props in a skate.Park (RECOVERED unless marked)

- The LB quick menu's Y row (`ID_PHONELIST_RESET_ALL_OBJECTS`, PhonelistHUD 826682B0 mask 256, gate 826691D0 = a skate.Park world,
  offline): fe sound 0xF338B735, the phone closes, `LWDynamicObjectLocatorMan::ResetAllLocators` 82C51140: every locator, no filter,
  culled and put back at its initial stream transform, flag 4 cleared, the passive KD tree rebuilt; persistence records rewritten, never
  removed. A park object's locator transform is the park record's or the last editor commit's (82883C98 / 82884398; physics never moves
  it). Dropper spawns (null id) are untouched. No confirmation.
- Port before: the row was bound to LB + **Back** (HOST, the old pass) and erased the dropped props; Y did nothing.
- Port now: LB + Y while the quick menu is open in a park world -> `dropper_live::reset_park_props`: every park object back at
  `ParkObject::placed` (set at the load and by every editor commit; physics moves only `rows`), bodies re-added (INFERRED: one that had
  moved joins awake, the rest frozen). Not ported: objects the editor deleted this session are not brought back.

### Checks (hidden, Easy, scratch profiles; this worktree's build/game Release)

- Ticking: `new-ow3` (University, two ConstructionBarriers placed in 55): the barriers fall 0.69 m and sleep at t 71-72 while the
  spawner is open (base: the tick counter stays at 84 from the entry); `new-pkdmo` (Starter Full, the park rail picked up and placed in
  53): the rail ticks and sleeps at t 112 in the editor (base: no tick until the editor closes).
- Set to marker (`marker_bin.txt`, University bin ah_DMO_UN_GarbageCanContemporary): marker placed off board, RB grab -> `DMO_HUD up
  [marker 1, on the marker 0]`, D-pad right -> saved at 263.38,73.9994,-431.199, rows `on the marker 1`; pushed 0.57 m and tipped
  (up 0.45); Go To Marker -> the bin asleep at 263.38,73.9994,-431.199, upright. Reset (D-pad down): the bin back home, the grab ends.
  Upright (D-pad up): a tipped bin (up y 0.84) rights itself (0.995) and sleeps.
- Reset Props (`park_reset2.txt` + editor inputs): `QUICK_MENU reset all props ... (1 had moved)`, the rail back at its committed
  transform (the raised held matrix) and falling again.
- Not tried by hand in the game: any of it (hidden runs only); the HUD's look on screen was not captured.

## Update (2026-12-09, branch dropper-time): the skate.Park editor (FE 53) ticks the game too

User: "make it so object dropper dont pause time" (where not said). Checked first (hidden, Easy, scratch profiles; main's build
f62972c2): the open-world dropper (FE 55) already ticked since the 2026-12-04 update: University, `--dropper-open-at 150
--menu-input 230:back`, a screenshot every frame (`SKATE3_SHOT_EVERY=1`): every frame 1..300 advanced the tick, the entry and the
leave included. The skate.Park editor (FE 53) held the game: StartPark (`retail StartPark.skate --world dist_startpark_full`), the
tick stayed at 334 from the entry (frame 150) to the leave (frame 260); only the props stepped (by the frame clock), the world sound
was off (`set_world_open(!held)`) and everything in the tick (`fixed_tick`: the emitters, ambience, reverb, the challenge's tick work)
stopped. The port has no time-of-day clock (the weather's runs on the frame time either way).

- **Change** (main.cpp): `held` leaves out FE 53 as FE 55 (`spawner_world_ticks = editor_world`; TU3 runs SimUpdate1 under both,
  RECOVERED above). HOST: TU3 destroys 53's player (cMsgUnspawnPlayer); the port keeps him, now pinned (`graph->set_pinned`, ForceBrake;
  the pads were already neutral under the menu) and still not drawn (the editor's publish without bodies, empty joint poses); the
  leave respawns him as before. The props step with the game's ticks (the frame-clock stepping for 53 is gone); the challenge
  objectives step on the game's tick with the editor's view (in_dropper / fe_mode / held / hover); the editor's own 60 Hz objective
  step only runs while the game is held. The world DMO census skips while the editor is open (as for the spawner).
- **Checks** (this branch's build/game Release): StartPark, the tick runs on in the editor (366 -> 626 over frames 150..250); catalogue
  (X), pick (A), raise (D-pad up) and place (A) twice: `PARK_EDITOR placed 1 item(s)` x2, the fuser jobs land; leave (B) respawns the
  skater; he stays in state 100 (no bail, no score) the whole time. University (FE 55): unchanged.
- **Left / HOST**: the kept skater still collides while unspawned (a piece placed over his spot, a prop dropped on him) and his
  sounds play from his spot (he stands braked, so little is heard); the off-board / respawn world copy is still synced only after the
  editor closes.
