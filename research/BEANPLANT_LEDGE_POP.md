# Bean Plant ledge pop (branch `beanplant-ledge-pop`, 2026-11-12; merged into main 8617af9 on 2026-11-13 after the user's test: "works")

User report (playtest 654014): "bean plant ledge pops dont work". Retail: a Bean Plant done at the edge of a medium ledge
(user: "you literally just do a beanplant at the edge of medium ledge like 1/3 to 1/2 and it pops you") launches the skater
far higher than an ollie (user video 2026-11-12, Black Box park: Air Height 50 ft; RPCS3 clip
`research/private/retail-clips/beanplant-ledge-pop-rpcs3.mp4`: up over the University rooftops). Labels: RECOVERED (TU3
code / data / recordings), INFERRED, HOST. Easy mode, University, hidden runs. The base-XEX / TU3 identity warning stands.

## What the trick is

- RECOVERED: the HUD's "Bean Plant" (localization key 1FE36096, `h = h * 33 + c`, seed 0xFFFFFFFF) is the hash of
  `ID_TRICK_BS_BONELESS` (scoring id 216, boneless_class). It is the BS Boneless: ground grab (trigger) + A, physics state
  PhysState_Boneless 602, not FootPlant 601.
- In both retail videos the skater rides crouched (ground grab), the trick registers as the board reaches the ledge, then
  the skater and the held board jump in one frame and keep climbing.

## The TU3 launch (all RECOVERED; IDA copy removed after the merge, listings kept in `research/private/tu3/symbols/beanplant-out/`, VMX via feature_dis.py)

- Boneless Enter 82D4C900: hook linear hard drive (60 / 0 / 3600 / 2, the animated board reached in one step) + angular
  soft; the planted toe (Processed2468 bit 26: part 19, else 15) anchored at the physical record's toe, Skeleton+8016
  (SkeletonState+1552) + 64 * part + 48 = Skeleton+9280 / +9024.
- Boneless Update 82D4C9B8 -> Skeleton::UpdateFixedWorldPositionOfBone 82BDEC48 -> UpdateRootTransformsFixedPart 82BDEEB8:
  root translation (Skeleton+11968) = anchor - R x bone, the bone read at Skeleton+12624 + 64 * part + 48 (82BDEF38..EFC8);
  the board target = root x animation board part (ApplyBoardAnimation, no TargetPositionWithVelocity). On FootJump
  (Processed2480 bit 13) DoJump 82D4CB18.
- Skeleton+12624 holds, during the state update, THIS tick's mapped animation pose: Skeleton::ProcessData 82BD8918 (from
  Update1_ProcessInput 82DB4048) refills all 24 frames from the AnimOut pose buffer through the part table in the loop
  82BD8BD8..82BD8CAC and passes them to UpdateAnimRecord 82BEBF88 (82BD8D8C..8D98, r4 = Skeleton+12624). The foot IK writes
  them only later, in GeneralUpdate 82BDCA38 (UpdateDriveFrames 82BF0198, then SkeletonDrives::Update 82BEB488 with
  r4 = Skeleton+12624, 82BDCB34).
- So the Boneless anchor pins the ANIMATED toe while the physical toe is where the IK'd drive put it: on the entry tick the
  root, the hard-hooked board and (through the feet and hands) the physical skater jump by that offset.
- Processed592 / 608 = Skeleton+16144 / +16176, the record COM and its finite difference (UpdateRecords 82BD9FB0, called
  from Skeleton::UpdatePostPhysics 82BD80D8 after UpdatePhysicsRecords 82BD9EA8). The entry jump shows as a one-tick 608 spike.
- CalcBonelessJump 82D4CC18: v = blend(b, a) from the four Hash_CCB95A83C78B4FF9 curves (3 m/s up at most on flat ground),
  then `if |len(v) - len(Processed608)| > 10 -> v = Processed608` (82D4D094..D0B0, the 10.0 at 821963E4), then
  the 1.92 m/s forward floor. DoJump starts the trajectory at the COM projected to toe height + 0.25 m (82D4CBC8..CBFC).
  A FootJump that reads the entry spike, with the spike more than 10 m/s above the computed jump, launches at the spike.

TU3 evidence of the entry jump (TU3Trace recordings, deck and target = Processed+48 = mSkateboardOrientation):
- `tu3-20261031-182128` row 12603 (no comply, 13.8 m/s): deck 0.198 m back, 0.225 m up in the 602 entry tick (velocity
  (-4.87, 2.49, -12.88) -> (3.98, 13.49, 11.16)).
- `tu3-20261112-115425` row 3379 (9.3 m/s): 0.13 m back, 0.165 m up; Processed608 next row (7.84, 9.39, 0.10) = the deck
  velocity; the physical COM (pcom) moves with it. Same in `tu3-20261112-094126` row 2736.
- In those flat runs the FootJump comes 6-7 ticks later, after the spike, so the launch is the normal one.

## The port before

- `plant_advance` (tools/deck_viewer/main.cpp, Boneless) anchored with `plants->drive_frames[toe]`: LAST tick's IK'd drive
  frame, which the physical toe had reached (port: within ~7 mm). The anchored root reproduced the current board: on the
  entry tick the board stopped dead (14 m/s no comply `research/nocomply/pnc_edge21.txt`: velocity 13.9 -> 0.02, position
  unchanged) and Processed608 had no spike, so no launch could ever take the > 10 m/s branch.
- Everything else on the path already matched TU3 code: Enter / Update / DoJump / CalcBonelessJump (plants.hpp
  boneless_launch), the COM publication, the state selection (GroundAnimation -> Boneless on 2480 bit 14).

## The fix

`plant_advance`: the fixed bone is this tick's mapped animation part (`out.parts[toe]`, what ProcessData leaves at
Skeleton+12624), not the previous tick's IK'd drive frame. `--host-plant-drive-bone` keeps the old anchor for A/B.
`--plants-trace` prints `PLANTS_ROOT` (anchor, animation bone, board target, deck) for the plant roots.

## Verification

Hidden runs, University, Easy, `--advance-ticks 60`, scratch profile, build `.TESTING BUILDS\builds\beanplant-ledge-pop`.

| case | entry tick deck jump | TU3 |
|---|---|---|
| 14 m/s no comply (`pnc_edge21.txt`), before | 0 (board stops, v 0.02 m/s) | 0.198 back / 0.225 up |
| same, after | 0.184 back / 0.211 up (v 16.8 m/s), next ticks +0.047 / +0.080 / +0.107 m | +0.036 / +0.079 / +0.108 m |

Regression (every Boneless 602 script, before = `--host-plant-drive-bone`, NOCOMPLY_SPEED.md metrics via
`research/nocomply/table.py`): the FootJump launch velocity is identical to 1e-6 in all of them (the FootJump comes 6-8
ticks after the entry spike). The entry jump grows with speed, and the physical COM apex and the air time move toward TU3
(TU3 at 13.8 m/s: apex 1.11 m, 62 ticks; at 9.66 m/s: apex 0.72 m, 50 ticks):

| script | speed m/s | entry jump up / horizontal (m) | COM apex before / after (m) | air ticks before / after |
|---|---|---|---|---|
| pnc_slow21 | 2.6 | 0.033 / 0.015 | 0.393 / 0.424 | 38 / 40 |
| pnc_med21 | 4.8 | 0.048 / 0.031 | 0.396 / 0.415 | 38 / 39 |
| pnc_fast21 | 7.8 | 0.127 / 0.093 | 0.446 / 0.504 | 42 / 44 |
| pnc_mid21 | 9.5 | 0.161 / 0.127 | 0.537 / 0.614 | 40 / 44 (lands in a grind) |
| pnc_edge21 | 14.0 | 0.210 / 0.184 | 0.945 / 1.036 | 60 / 62 |
| nc_fast (LT+A) | 7.8 | 0.099 / 0.055 | 0.449 / 0.448 | 41 / 41 |

So the fix also closes most of NOCOMPLY_SPEED.md's open item (TU3's COM rising higher after the no comply launch).
`boneless.txt` (LT + A next to the round planter) and `pnc_mid21` land into a grind in both builds; the grind sequence
after that landing differs (boneless: 403 701 100 -> 403 401).

Ledge runs (University 0.58 m platform at x 298..303, z -475..-490, top 74.58, entered down the bank from
`--spawn 306,76,-482 --spawn-yaw -65`, RT held, A swept): a press 2 ticks before the board leaves the edge lets the boneless
continue through the drop; GroundAnimation -> Boneless happens on the landing and the FootJump fires one tick later and
reads the entry spike (Processed608 vy 8.4 m/s). In these runs the spike stays under the 10 m/s margin (|608| 9.1 vs
|v| 5.8), so no pop yet: the landing tilts the reckoning frame ~25 deg (up544 (-0.38, 0.91, 0.17)), which turns most of
the animated toe's 0.53 m drop sideways (animation bone (-0.24, -0.53, -0.66) -> world (0.68, -0.21, -0.52)).

## Open

- The exact retail ledge geometry was not reproduced in a scripted run (no TU3 recording of a ledge pop exists). Whether
  TU3's reckoning frame tilts on that landing, and how far the planted foot is from its animated position there, needs a
  TU3Trace recording of the trick (watch Skeleton+12624 + 64 * 19 + 48 and Processed608 at the FootJump), or the user's
  hands-on test of this build.
- Seen in passing, not changed: the port's on-board bone drives always get collision weight 1 (`target_clip_skater`,
  PHYSICAL_SKATER.md "collision weight fixed at 1"). TU3's GeneralUpdate passes SkeletonCollision's weight
  (mUnrideableContact, 82BD4A30) to SkeletonDrives::Update 82BEB488 in every state: under 1 the selected bones run on their
  collision strengths (mode 3). The port already computes it (`wipeout->feedback.drive_weight`) and uses it off board only.
  It stayed 1 in every run here, so it is not part of this fix.
