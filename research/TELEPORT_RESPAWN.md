# Teleport / respawn: TU3's TeleportPlayerNow and the port's arrivals

Status 2026-11-11 (branch `teleport-respawn`). The user's playtest of build 654014 reported: Go To Marker (LB + D-pad up)
sometimes makes the character explode (the ragdoll / skeleton blows apart) or walk forward during the teleport, and
Challenge Map > Locations and the walk-in teleports sometimes explode or bail the skater instead of spawning normally.
Sources: the TU3 partial-symbol IDA copy `research/private/tu3/symbols/sk83_tu3-tprespawn.i64` (decompiles and listings in
`research/private/tu3/symbols/tprespawn/`), the earlier teleport-reset report (side-session notes `teleport-tick-reset.md`,
dumps in `research/private/tu3/symbols/tpreset/`), research/SESSION_MARKER.md and the TU3Trace pad recordings
(`Skate3Recomp-Windows/Mods/TU3Trace/recordings`). Labels: RECOVERED (read in TU3 code / data), INFERRED, PROVISIONAL (HOST).
The base-XEX / TU3 identity warning in PROJECT_MEMORY.md still applies.

## 1. TU3: every arrival is the same teleport (RECOVERED)

| Arrival | Route into the actor | isOnBoard |
|---|---|---|
| Go To Marker (LB + D-pad up held) | PlayerUI::UpdateSessionMarker 82898FC8 -> Flow TeleportToPosition -> SkaterManager::OnCommand 82597A70 case 5 | the mark's |
| Challenge Map > Locations (same world) | cTeleportManager::TeleportLocalToWorldLocation 82864628 (onboard 0, large 1) -> TeleportLocalPlayer 82864918 | 0 |
| Challenge Map > Locations (other world) | the same, through the loading screen: StateLoading::DoTeleport 82706F50 -> SendTeleportMsg -> case 5 | 0 |
| Walk-in teleport (Lua `Teleport.ToWorldFileLocation` 82D5C8F0) | TeleportLocalToWorldLocation(.., onboard 1, large 0); same world: TeleportLocalPlayer -> TeleportPlayer 82864038 -> Actor::Teleport(matrix, onboard, 1) | 1 |
| Bail recovery | Wipeout300 ManageRecovery 82D3EAE0 -> State69 -> Teleporting 702 asks the actor for a checkpoint (82592518) | the checkpoint's |

Case 5 runs AdjustSpawnPosition 82598428 (a ray from w + 0.75 m, 500 m down; a hit puts w at hit + 0.15 m), then
`Actor::Teleport` 825926F8. Actor::Teleport with its last argument set (the direct TeleportPlayer path) runs AdjustSpawnPosition
itself (825926F8's `a4 != 0` branch), so every arrival is adjusted. It stores the matrix and isOnBoard and sets the actor's
teleport bit (0x20000000). The next input raises Processed2468 bit 1, CalcSuggestedState selects Teleporting 702, its Fill
publishes the next state (100 on board, 500 off board), and the input after that runs TeleportPlayerNow 82DB8998 inside
Update1_ProcessInput 82DB4048 (82DB42DC -> 82DB88C8). TU3Trace shows 702 x1, 100 x2, 500 for an off-board return.

## 2. TeleportPlayerNow 82DB8998, in order (RECOVERED; full detail in teleport-tick-reset.md)

1. SkeletonController state 6; the board reset matrix: the target's Z flattened and normalised, Y up, w + (0, 0.1, 0).
2. Per-player timers / latches zeroed, PhysIn / PhysOut defaults restored (82DE53F0), SkateboardController let-go / retrieval reset.
3. `Skateboard::TeleportReset` 82C05F50: the board bodies placed flat at the new spot; every board part's linear and angular
   velocity and torque zeroed (SkateboardBody::TeleportReset 82C0D680).
4. `sub_82BE3508` (82DB8D30): the skeleton members reset, among them the board offset (identity frames, timers),
   SkeletonBody 82BE7078 (SkeletonCollision::Reset, the 24 per-part counters) and **`SkeletonIK::Reset` 82BED780**
   (82BE35AC): mDoIK on, the four limbs' blends 0, external targets cleared, the IK contacts WAITING with zero offsets,
   every IK target / parent / part frame identity, the last foot positions 0.
5. **`ResetSystems` 82DB92D0 (82DB8D38)**: HandPlantManager::Reset, then the Reckoning:
   - `Reckoning::Reset` 82D8C3A8 (82DB92F4): +1136 / 1152 / 1168 / 1216 = (0, 1, 0), +1184 / 1248 / 1264 = 0,
     +1200 = (1, 0, 0), the spin pair +1568..1580 = 0. The ground-normal / up filters keep their history.
   - `Part::GetTransform` of the board root part (82DB9310), then 82D8E5C0 builds the ground-reckoning inputs (82DB932C),
     **+1136 = J (82DB9344) and +1200 = the board part's Z axis (82DB9348)**, then
     `Reckoning::UpdateGroundStatesFixedHeading` 82D8C8F0 (82DB9350) with that heading kept.
   - then the trajectory selector / grind / air-adjust / push / grab-spline resets (82DB9354..).
   So the reckoning (the skeleton root's heading source) faces the NEW board before anything reads it.
6. `Skeleton::ProcessData` 82BD8918 on THIS tick's AnimOut (the graph ran earlier in SimUpdate1 82859E70): the drive frames
   re-mapped, frame 0 with the (now identity) board offset.
7. Skeleton+16508 = 1, `UpdateGroundSkateboard` 82BDF7C0 (82DB8D64): UpdateRootTransforms 82BE0318 from the new board and the
   reset reckoning, then GeneralUpdate 82BDCA38 takes the `ResetSkeleton` 82BE2798 branch (UpdateHookPositions 82BE1618 is
   false while +16508 is set): the 24 parts at this tick's animation pose x the new root, rates and torque zeroed,
   SkeletonState::Reset 82BEBBB0 (the COM / record history restarts at rest).
   This GeneralUpdate runs while the physics state is still 702 (SetPhysicsState(100) comes later, step 8), so it skips
   every IK stage (`if (state != 702) UpdateIKData`): the drive targets are exactly the pose the parts were reset to.
8. Wipeout cooldown 0.4 s (82DB8DB4), PhysOutConditioners::ResetAll, SetPhysicsState(100), the standard board, SetUpNormal 82BE7280.

After the solve of the teleport tick, "4-Adjust" (Update4_PostEngineAdjust 82DB6CF0) runs
`Skeleton::UpdatePostPhysics_PostWipeoutCheck` 82BD83E0, which skips DoPostPhysicsFootIK 82BF0680 and DoPostPhysicsHandIK
(82BD8714 / 82BD8734) while Processed2508 == 702 (82BD8508: `lwz r11, 0x9CC`, `addi r8, r11, -0x2BE`). Processed2508 is the
completed tick's state, copied by ProcessInput before TeleportPlayerNow, so on the teleport tick it is 702: no post-physics
IK writes on the just-reset IK state (RECOVERED).

After ProcessInput the stage runner 8275EB10 calls 8275E6E8, which starts the skeleton line tests (vtable slot +76,
StartSkeletonLineTests 82DB63C0; the toes / hips), and 8275E928 ends them (slot +84, EndSkeletonLineTests 82DB6580) after
"Post 3-State". So on the teleport tick the line tests start from the parts ResetSkeleton just placed (RECOVERED call order;
slot identities INFERRED from the two adjacent vtable entries 82367360 / 82367368).

TU3Trace (tu3-20261031-143423 rows 1123..1135, an off-board Go To Marker): the physical COM moves 6 mm between the two 100
ticks, the root yaw is the marker's (-152.7 deg) on the first 100 tick, Processed608 is 0.32 m/s at the 500 entry. Nothing
moves.

## 3. What the port did differently (the bugs)

Reproduced with hidden scripted runs on the user's build (main d2b340c), University, Easy (scripts and logs in the session
scratchpad; the user's own `last_run.log` of build 654014 shows the same lines: 65 respawn teleports in that session; of the 30
off-board marker returns 26 entered 500 at > 2 m/s, 19 were walking / running within 20 ticks and 3 bailed; 5 of the 35 bail
respawns bailed again within 2 s; the one Challenge Map location kicked the skater off and bailed):

1. **The reset faced the old direction (the explosion).** The port's teleport input re-placed the board and reset the
   skater to this tick's pose, but the skeleton root (`SkeletonRootFrames::update`) read the graph tick's reckoning, whose
   heading was still the pre-teleport one: the skater was reset facing where it had been going (e.g. 113 deg while the
   marker faced -1 deg). Two ticks later the ground reckoning re-derived the heading from the deck and the root swung round
   by up to 115 deg in one tick; the drives dragged the 24 parts after it (COM 25..40 m/s, parts up to 78 m/s), and the
   next check called it a wipeout. Mid-bail returns: COM 9.7 m/s, parts 37 m/s, an 85 deg root snap.
2. **The reset used the old board offset (a jolt).** The drive frame 0 that the root was derived from had this tick's
   board offset (BoardOffset owners, e.g. after a bail) applied before the teleport reset the offset, so the skater was
   reset ~0.3 m off the deck and yanked back on the next tick (COM 15 m/s at the auto respawn after a bail: the root heading
   was already right there, the hips started 0.29 m to the side of the deck). INFERRED attribution (this and fix 1 were
   tested together; the RECOVERED part is TU3's order: 82BE3508 then ProcessData before the root update).
3. **A return from walking lost its standing reset (the walk forward).** The marker / location return keeps an
   off-board target (`manual_on_board`, the S2 port's HOST helper behind P7: the graph's biped family on the two 100 ticks,
   then Processed608 = 0 and the standing pose at the BipedGround Enter). Its "arrived" test ran on the input that consumed
   the reply, whose completed state was still the walk (500), so the target was dropped before Teleporting ever ran:
   the skater entered 500 with the stale walk velocity and sprinted off (8 m/s in the user's log), then bailed.
3a. **The feet kicked on the first ticks (a foot at 14..92 m/s).** On the teleport input the port had already entered 100,
   so foot IK ran on the reset pose (TU3: 702, no IK) and moved the feet off it; the IK kept its pre-teleport history
   (no SkeletonIK::Reset); and the toe line tests of the teleport tick had started at tick start from the OLD toes, so the
   first IK update after the teleport pulled a foot towards the old place (the farther the teleport, the larger the kick:
   91.6 m/s for a ~360 m location teleport). And the post-physics foot IK ran after the teleport tick's solve (the port's
   state already 100; TU3 skips it on Processed2508 == 702) on the reset IK state, whose part positions are 0: it moved both
   feet onto the deck's centre, and the next solve threw them back (22 m/s).
4. **The district's own Challenge Map locations never teleported.** `MissionHost::teleport_to` gave the locator matrix only
   for the district-map rows, not the active district's `fe:` location rows, so main.cpp fell back to its HOST drop at the
   locator (+1 m, no 702, no skeleton reset). A riding or airborne skater was kicked off the board and bailed (user log:
   `fe:dist_university_practice` -> 501 BR_KICKOUT_INTO_NB_AIR -> 300 on the next tick).
5. **Walk-in teleports never teleported.** The same-world branch called the HOST `teleport_here` drop; the other-world
   arrival started the new district with the viewer's start drop only.

## 4. The port now (branch teleport-respawn)

- `GraphSkater::reset_reckoning(board Z)` (tools/deck_viewer/graph_skater.*): ResetSystems' reckoning part (Reset words,
  heading = the board's Z, dynamic up = J, CalculateTransform / dynamic lean). PROVISIONAL: the one GroundOrientation step
  of 82D8C8F0 on 82D8E5C0's inputs is not run (from up = J it moves the up vector by at most one bounded step).
- main.cpp's wipeout / respawn teleport input (`teleport_output_ready`): after the board placement, `reset_reckoning` with
  the placed deck's Z, the board offset cleared and drive frame 0 re-mapped from this tick's graph output, then the root
  update and ResetSkeleton (`reset_skater_to_animation`) as before. Every respawn teleport takes this path (marker,
  locations, walk-ins, bail recovery).
- main.cpp teleport input: its drive frames are built as state 702 (`teleport_drives_702`: FootIk::update returns the mapped
  animation drives, and the toe contact normal 1152 is not refreshed, as GeneralUpdate skips UpdateIKData in 702), and it
  re-starts the tick's skeleton line tests (foot and off-board) from the reset parts (`teleport_restart_line_tests`); the
  same tick's post-physics IK (`foot_ik_post_physics`) runs as Processed2508 = 702 (`teleport_post_ik_702`: no feet / hands
  writes).
- main.cpp `teleport_player_state` (the port's 82BE3508 spot, next to the board offset reset): `foot_ik->state =
  FootIkState{}` = SkeletonIK::Reset 82BED780.
- main.cpp `finish_manual_reset`: not evaluated on the input that consumes the reply.
- viewer/examples/mission_host.hpp `teleport_to`: the active district's `fe:` rows give their locator matrix.
- main.cpp `location_teleport(m, on_board)`: map Locations off board (0), walk-ins on board (1); the same-world walk-in
  branch uses it (HOST drop only without the game owners); a walk-in to another world passes `--spawn-teleport` to the new
  scene, whose arrival runs the same teleport on board after the start drop (HOST start, TU3 arrival).
- HOST diagnostics: `--teleport-trace` (TP_TRACE per tick for 90 ticks after each respawn teleport: state, COM speed,
  fastest part, body spread, deck / root yaw) and `--location-test TICK:ID[:1]` (a Challenge Map location / on-board
  arrival at a script tick).

## 5. Evidence (verification)

Hidden scripted runs, University (and DownTown / Industrial / MegaPark arrivals), Easy, the user's playtest config.ini (online
speed, 1.0 bounce pop) and a copy of the playtest save, `--advance-ticks 60`, `--teleport-trace`. Each teleport is classified
from its TP_TRACE lines (90 ticks): BAIL = a 300 within 3 s; EXPLODE = COM > 4 m/s, any part > 12 m/s or the body spread > 1.3 m
in the first 30 ticks; WALK = the hips > 0.5 m from the 500 entry by tick 89 (no stick input after the return); ROOTSNAP = the
root-vs-deck yaw jumping > 30 deg in the first 10 ticks. The state each teleport left is its `X -> 702` line (the script names
are not trusted: on current main the wipeout_bad_landing line no longer bails and the flat "air" script never ollies).

Baseline = main d2b340c + the trace only (same scripts):
- off-board mark, return while running: BAIL 5 ticks after the arrival, COM 33 m/s, a part at 75..78 m/s, the root snapping
  114..115 deg (2 of 2), and the bail respawn after it COM 15 m/s at tick 1;
- returns from the ledge line (air / grind, on-board mark): COM 9..10 m/s, parts 37..38 m/s, root snap 81..85 deg (2 of 2).

Fixed build (exe = this branch, `.TESTING BUILDS\builds\teleport-respawn`): 71 teleports, 0 BAIL / EXPLODE / WALK / ROOTSNAP:

| left from | marker | location / walk-in |
|---|---|---|
| 100 PhysicsGround (riding, pushes) | 23 | 7 |
| 100 within 0.5 s of a landing | 7 | 2 |
| 200 PhysicsAir | 6 | - |
| 201 KnownAir | 4 | - |
| 403 GrindFiveO | 5 | - |
| 500 BipedGround (walking / running off the board; off- and on-board marks) | 16 | - |

The locations: fe:dist_university_practice / observatory / clocktower (off board), stadium / library with isOnBoard 1 (the
walk-in route), DownTown fe:dist_downtown_mall and Industrial fe:dist_industrial_quarry (`--mission-inspect`, the other-district
arrival), MegaPark `--spawn-teleport` (an other-world walk-in, on board). The first 100 tick after a ~360 m location teleport:
fastest part 0.55 m/s (was 22..92). Off-board arrival: Processed608 0.36 m/s at the 500 entry (TU3Trace 0.32), the hips within
~0.1 m of the arrival spot (the spawn dismount step), as TU3.

Real bails: on current main the wipeout_bad_landing line lands on the ledge and grinds; with a HOST script `boost` of +5..14 m/s
in the air (script tick 336) it overshoots and wipes out every time (WipeoutGround from 201 / 103). On that line:

| | baseline | fixed |
|---|---|---|
| Go To Marker from 300 WipeoutGround, on-board mark | 6 / 6 EXPLODE (COM 8 m/s, a part 35 m/s, root snap 81 deg) | 11 / 11 ok |
| Go To Marker from 300, off-board mark (`--marker-preset`) | 1 / 1 EXPLODE (COM 4.2, part 35, snap 82 deg) | 6 / 6 ok |
| bail auto-respawn (State69 -> 702) | 3 / 3 ok | 10 / 10 ok |

(The auto-respawns on this line went to history checkpoints and were clean in both; in the user's own session 5 of 35 bail
respawns bailed again, the one at "the current position" with COM 40 m/s at the 500 entry.)

In total the fixed build ran 98 respawn teleports in these sweeps (marker, location, walk-in, bail recovery) with no bail,
explosion, walk-off or root snap.

ctest (`.TESTING BUILDS\builds\teleport-respawn`, Release, `-j 1`): 168 / 168 (cas_material_tests failed once on a temp file another
session's run held, `%TEMP%\cas_material_female.s3matx`, and passed alone).

Riding regression (no teleport in them): ride_ollie_kickflip, trick_tour, grind_ledge, offboard_walk_remount, powerslide and
wallride from tools/deck_viewer/scripts, baseline vs fixed exe: 6 / 6 identical (every STATE / landing / STATE_SEQUENCE line and
SCRIPT_DONE with its speeds).

## 6. Open

- The 82D8C8F0 step at the reset (section 4) and the 82D8E5C0 input block are not ported.
- `manual_on_board` remains the S2 port's HOST helper (P7); TU3 needs no such target because its physical skater does not
  move during the two 100 ticks. With the heading and offset fixes the port's Processed608 at the 500 entry is 0.36 m/s
  (TU3 0.32) even before that helper zeroes it.
- The start of a new scene (map load) still drops the deck 1 m (HOST), also before a walk-in arrival's teleport.
