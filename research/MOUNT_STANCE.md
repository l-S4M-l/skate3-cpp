# The carried board: BipedGround's held-board target (mount-stance, 2026-11-13)

Branch `mount-stance`, merged into main as a1bbc85 on 2026-11-13 (its worktree, test build and launcher were removed
after the merge). Target: Skate 3 Xbox 360 TU3, Easy. Evidence labels as in `AGENTS.md`.

## What was wrong

A TU3 recording (TU3Trace `tu3-20261112-115425`, ticks 2585..2870: Y dismount, sprint, the board dropped, X + RB jump,
Y + d-pad down in the air, then a flip-trick jump with a front flip) replayed in the port with the same pad input ended
the mount riding at 2.9 m/s with the board flipped; TU3 rides at 17 m/s, unflipped. The next trick jump toggles the
stance in both, so the port's body flip went the opposite way (flip direction is Processed2468 bit 20 on the flip's first
tick: BeginBodyFlip 82D8EAB0 reads Processed2620).

## Chain of evidence (all on the replay; port tick = TU3 tick - 2515)

1. Port and TU3 agree tick for tick through 2663 (states, and the flag words 2476 / 2480 / 2484). At 2664 the port sets
   Processed2476 bit 8 = OffBoard 316 = the MotionGraph's `CanLandOnBoard`, which lets `OBAir.InAir` take its transition
   to `Mount.Air.IntoLandingOnBoard` (precondition `CanLandOnBoard`), whose `DoLandOnBoard` attribute (2480 bit 4) moves
   BipedAir 501 to LandingOnDeck 503. TU3's bit 8 stays clear for the whole 501 (2662..2710).
2. OffBoard 316 in 501 is LandingOnDeckManager::assist 82D78D30 (`offboard_air.hpp`): the velocity change needed to land on
   the board must be below a limit that is 3.5 m/s for the first two ticks of the state and falls to 0.5 by 0.194 s.
   Evaluated on both traces: TU3 3.74 / 3.83 m/s at 2663 / 2664 (no), port 3.20 / 3.21 (yes).
3. The inputs that differed were the dropped board's: TU3 2.5..2.6 m/s and 0.19 m further back than the port's 3.03 m/s.
   The skater's root and COM matched TU3.
4. Both let the board go on the same tick (2641, OB_ReleaseBoard, no throw). TU3's leaves the hand tilted and yawed (yaw
   -49.0, pitch -15.6, roll -27.5 deg) at 2.91 m/s, lands on an edge and settles at about 2.55 m/s along its own heading.
   The port's left the hand level and along its travel (yaw -60.1, pitch 0.3) at 3.21 m/s, landed on four wheels and
   rolled on at 3.03.
5. TU3's held board follows its target (Processed+0..63) within 1 - 3 deg and 0.01 - 0.14 m through the carry. The
   port's physical hand matched TU3's (every upper-body part within 1 - 2 cm on 2635..2647) and the frame its hand drive
   asked for matched TU3's deck (pitch -15, yaw -48), but the port's deck sat on its hook target, and from tick 2619 the
   hook target was level and pointing along the heading (`HELD_BOARD` trace, below).

## Cause (RECOVERED)

TU3's BipedGround skeleton update 82BDE060: unless Processed2484 bit 0 (BipedBoardOnGround), the retained board
Skeleton+16016 is copied from Skeleton+12624, the skeleton's drive frame 0, and the hook target is the new root times it
(written to Processed+0..63 and Skeleton+15952; ApplyBoardAnimation when Processed2480 bit 15 or 2484 bit 0). By then
ProcessData 82BD8918 has run UpdateOffboardAdjust 82BD8F10 (state category 500, not 503: the IK hand to animation hand
mapping, both timers 15) and UpdateSkateboardOffsetTransform, so Skeleton+12624 is the board IN THE HAND.

The port's `update_ground` (`tools/deck_viewer/offboard_owner.hpp`) passed `(*c.parts)[0]`, the mapped animation record's
board, to `prepare_pose`. That is the same frame only while no board offset is armed. `update_air` / `update_landing`
(501 / 503) and the possession hand drives already used `o.drive_frames[0]`, which `main.cpp` sets from `drive_part_0`
after `board_offset.update()`. The record board in the dismount-into-run and drop clips goes level while the IK hand
keeps the board tilted, so the hook pulled the deck out of the hand's frame.

## Fix

`update_ground` passes `o.drive_frames[0]`. `--host-ground-record-board` restores the old argument (A/B only).
Diagnostics: see the last section.

## Result on the replay

| | TU3 | port before | port after |
| --- | --- | --- | --- |
| Board at release (2641): yaw / pitch, speed | -49.0 / -15.6, 2.91 | -60.1 / 0.3, 3.21 | -47.1 / -15.1, 2.96 |
| Board once landed (2662), speed | 2.52 | 3.04 | 2.58 |
| Landing assist test at 2663 / 2664 (limit 3.5 / 3.2) | 3.74 / 3.83 | 3.20 / 3.21 | 3.76 / 3.84 |
| BipedAir 501 | 2662..2710 | 2662..2663, then 503 | 2662..2710 |
| Board handed back (PhysicsAir 200) | 2711 | never (100 at 2702) | 2711 |
| Stance bit, ticks 2590..2866 | | differs from 2678 | equal on 277 of 277 |
| Riding speed after the mount | 17.4 m/s | 2.9 | 12.4 (see the next section) |
| PhysicsGround after the mount | 2732 | 2702 | 2716 |

The carried board's unblended target now matches TU3's within 1.4 deg and 0.02 m on 2632..2640, and the deck within
0.04 - 0.07 m from the release to the ground.

`r115425b.txt` (same recording from 2971, a simpler air mount at 11.9 m/s and two trick jumps, one with a front flip): every
state change on the same tick before and after the change, stance bit equal on 346 of 346 ticks.

## The speed after the hand-back (chased 2026-11-13, nothing changed)

The replay rode at 12.4 m/s after the mount against TU3's 17.4. Where that comes from, in the order it was found
(tools in the notes folder `mount-stance\`: `pose.py`, `variants.py`, `fitlayer.py`, `handback.py`, `handloss.py`,
`mounts.py`, `portmount.py`, `mkreplay.py`; new traces under `--board-offset-trace`, below):

1. **Most of the hold difference was the replay, not the port (RECOVERED from the trace).** The player presses D-pad down
   with Y at 2700 and TU3 starts gesture 7 (DUNNO; trace columns `gesture_id` / `gesture_on`, on for 2700..2703). The
   replay ran on a scratch profile without a Create-A-Skater record, so the gesture slots were GestureSet::Reset's
   {0,1,2,3}; the player's TU3 skater has {18,7,12,10}. The held-board target is root x board bone x the hand mapping
   (82BF1A78): the record board alone is 0.4 - 0.7 m from TU3's target, the mapping carries it to the animated hand
   (SKATEBOARD_ROOT is a child of TRAJECTORY, LEFT / RIGHTHAND_REPARENTED children of SKATEBOARD_ROOT), so a gesture on
   that arm moves the target. With `--gesture-selections 18,7,12,10` the target matches TU3 within 0.02 - 0.06 m and
   1 - 4 deg on 2701..2709 (default set: 0.12 - 0.23 m, 9 - 16 deg), and deck - root, target - root and hips - root
   match within 0.01 - 0.05 m on every tick 2704..2710.
2. **TU3 code re-read, all equal to the port (RECOVERED):** UpdateSkateboardOffsetTransform 82BDD630 (decay
   ((n-1)/n)^2 toward identity, Gram-Schmidt, lane 1 on its own timer, the offset on Skeleton12624 and on the four IK
   targets through 82BF1C68), UpdateOffboardAdjust 82BD8F10, GetIKHandToAnimHandMapping 82BF1A78 (bone ids +844 / +516,
   k = (mirrored == 0) + 2), TransitionBlend 82B96058 / Eval 82B961F8 / GetBlend 82B963D8 (smoothstep from 0.05 s),
   MatchCadence 82BBA938 / 82BBAA00, the BipedAir skeleton update 82BDDD70.
3. **The riding speed did not move (12.4).** What is left sits on the hand-back tick 2711 (port tick 196):

   | | TU3 | port |
   | --- | --- | --- |
   | One-step request (target - deck before) x 60, horizontal | 18.5 m/s | 16.9 |
   | Kept after the step | 17.1 (92 %) | 13.5 (80 %) |
   | PhysicsAir before PhysicsGround | 21 ticks | 5 |
   | Riding 10 ticks after landing | 17.4 | 12.4 |

   - The request is 9 % lower from 3 - 5 cm: target - root x -0.19 against -0.22, the hold's end -0.06 against -0.05,
     with the whole skater yawed about 3.5 deg from TU3's by then.
   - Both boards are driven into the ground on that tick (target 6 - 7 cm under the riding height). TU3's loss is
     friction-shaped: along the travel direction, 0.40 of the vertical change, = the released board's SkateboardFriction
     0.36 (LetGoOfSkateboard 82D75440 at SetPhysicsState(200); the port does the same). The port's step also has the deck
     against skater body 23 (part 16, the left foot; `--contact-trace`: `c6/23`, normal 0.145,-0.689,-0.710, impulse 0.38
     against 1.08 for the ground): the board clips the foot on its way under the rider. Foot - deck before the step:
     TU3 (0.06, 0.16, 0.17), port (0.07, 0.14, 0.12); a 2 cm clearance.
   - TU3 then stays in PhysicsAir for 21 ticks, which is the exception: at state time 0.0833 (the selector's first
     `colliding` test, 82D8ADE8) its low wheels graze the ground (deck 2.5 cm up, roll -13.8 deg), the rider's COM
     overshoots to 17.8 m/s and pulls the board from 15.9 to 18.0 before it lands. The port's deck is 1 cm lower at that
     test and lands, as TU3 does in 11 of its 13 recorded hand-backs.
4. **TU3's own scatter** (13 hand-backs in the 2026-11-07..13 recordings): hand-back 11.9 - 28.5 m/s, riding 7 - 27 m/s for
   the same kind of attempt; kept 91 - 99 % of the request in all 13 (98 - 99 % when the target is above the ground,
   91 - 95 % when it is under it). Spawn-yaw nudges of 0.5 - 2 deg give the port the same numbers rotated.
5. **A second attempt** (`tu3-20261107-203931`, hand-back 563; script `m563c.txt`, `--spawn 308.682,74.0875,-438.965
   --spawn-yaw -63.28`, port tick = TU3 - 355, same gesture set): every state change on TU3's tick (103@90 500@95 501@160
   200@208 100@213 103@241). No ground or foot contact, 98 % kept in both, but the request is 12.2 against 16.1 m/s and
   the ride 11.8 against 15.3: the held-board target is 0.04 - 0.15 m from TU3's through the hold. That attempt has D-pad
   up (gesture 18, 531..548) and the right stick (AirBodyTweak) on top of the mount clip. Evaluating the port's pose with
   each layer removed, with the transition's operands alone and with the other foot's mount clip (`variants.py`) gives no
   variant closer to TU3 than the real pose (mean 0.094 m; channels off 0.30 - 0.77, the other foot 0.087), so no single
   layer is wrong; the target is already 0.09 - 0.10 m off before the mount clip starts (545..548, gesture at full
   weight). Same skeleton in both (torso parts equal to 1 % at rest).

So: no rule difference was found; with the player's own gesture slots the mount replays tick for tick and the hold
matches to centimetres, and the remaining 25 - 30 % in speed comes from 3 - 10 cm of arm pose under layered channels (the
one-step placement turns 1 cm into 0.6 m/s) plus, on replay A, one grazing foot contact. That is the 2026-11-01 "sprint
family / spread eagle runs low" item, and TU3's recordings cannot resolve it further: they carry the target and the
physical parts, not the pose buffer or the channel weights. A TU3Trace watch on the gesture / AirBodyTweak channel weights
and clip times during a mount would.

Player-facing: the D-pad gesture pressed during a mount changes the speed it gives, in TU3 and in the port, and the port
takes the slots from the saved Create-A-Skater record (a pro or a profile without one has {0,1,2,3}).

Trick jump after the mount on replay A: the port is 7 m short of TU3's spot at 2793 (TU3 clears a 2 m drop there, 68
ticks of air; the port's jump lasts 48 with a predicted 0.752 s, under the 0.8 s body-flip gate), so that flip is not
comparable on replay A. It is on `r115425b.txt`, where it matches.

## Diagnostics added (kept, behind existing flags)

- `--offboard-trace`: `HELD_BOARD tick N` while the board is held (448 = 1): the hook target, the deck frame the hand
  HardDrive asks for, the deck, the drive words, the unblended target and the BoardAnimation blend state.
- `--board-offset-trace`: `BOARD_FRAME tick N` (drive frame 0 before / after the board offset, the offset, the root) and
  the pose dump `GraphSkater::set_pose_trace`: `POSE_SKELETON` once (the board, hand and Hand_Reparented bone chains),
  then per tick `POSE_CMDS` (the pose command list: clips with times, blend and channel weights), `POSE_BONES` (board
  bone, both hands, both hand targets of the evaluated pose) and the same bones for variants of the command list:
  `POSE_FROM` / `POSE_TO` (the first Blend's weight 0 / 1), `POSE_CHk_OFF` (channel k's weight 0), `POSE_BASE` (no
  channels), `POSE_SWAP` (BR_LF_ / BR_RF_AIR_INTO_MOUNT_* exchanged). Nothing is evaluated without the flag.

## How to reproduce

Replay scripts and the comparison tools are in the side-session notes folder (`mount-stance\`): `r115425a.txt` with
`--spawn 308.682,74.0875,-438.964 --spawn-yaw -63.26`, `r115425b.txt` with `--spawn 246.86,72.11,-411.18 --spawn-yaw -62`;
both `--physical-skater --no-vsync --no-menu --no-controller --advance-ticks 60 --hidden --mute-audio --pos-trace 1
--offboard-trace --parts-trace --anim-trace` on University, Easy. `stance.py`, `deckdrop.py`, `assist.py`, `hand.py`,
`arm.py`, `hold.py` compare a run's log with the TU3 trace. The port's `POS` / `PARTS` lines print the state one tick
later than TU3Trace's row for the same tick.
Give the replay the recorded player's gesture slots (`--gesture-selections 18,7,12,10`): a scratch profile has
{0,1,2,3} and any D-pad press in the air then plays another gesture. The port's `PARTS` part 0 is the board
record, not the deck body (use the `POS` deck); TU3Trace's `part00` is the deck. `mkreplay.py` cuts a replay
for a hand-back tick of a recording that starts from rest at a session marker.

TU3 addresses read (IDA copy and the ReXGlue listing): 82BDE060, 82BD8918, 82BD8F10, 82D78D30 (through the port),
82D75370, 82D74FD8, 82D751D8, 82DB6120, 82C04708, 82C0D5C0, 82C04368 / 82C041C0 call sites.

## The slow walk's step onto the board (2026-12-21)

User: "when in reg and sometimes pretty rarely in goofy when doing a slow walk to a roll in on your board the animation of
throwing your board down on the ground and then rolling bugs out and someitmes just throws u in fakie or makes u glitch out and
bonce a little". Branch `rollin-mount`; the user's demo `broken roll ins.s3demo` (Industrial, marker returns off the board).

**What the mount is.** Y early in a slow walk picks `Motion.Mount.Ground.IntoMount.StepIntoMount` (BR_STEP_INTO_MOUNT): the board
is put on the ground and stepped on, and the state goes 500 BipedGround -> 100 PhysicsGround directly (IsGroundMount /
BipedBoardOnGround), then 103 / 100 while the clip ends. Later in a walk Y picks FromWalk, from a stand FromStand; both go 500 ->
200 -> 201 -> 100 through the air and were never affected.

**Cause (RECOVERED order, port wiring).** The root (`SkeletonRootFrames`) of a PhysicsGround tick re-derives its heading from the
animated board alone (82BDF550 / 82BE0318) and composes it with the reckoning system frame. TU3's PhysicsGround Update completes
that tick's ground reckoning (PreUpdate 82D38018 submits the job, 82D37F38 copies it back) BEFORE the skeleton ground update
82BDF530 places the root on it, whatever state the tick left (skate 2 rust `frame.rs`: `submit_ground_reckoning`,
`complete_ground_reckoning`, then `input_phase::update_ground` on `riding.reckoning_frames.system`). The port's air landings
already did this (`apply_ground_entry_reckoning`, the nate pop work); the 500 -> 100 branch in `main.cpp` placed the root on the
graph tick's reckoning, i.e. the Biped's: up / forward = the Biped root's own axes, X / Z negated under 2476 bit 2 for a regular
skater. A regular skater's animated board points backwards in his (mirrored) root, so aligning it with a root-based forward
applied the half turn twice: the root came out 180 deg off (root - deck -176 -> +6 deg). GroundAnimation then drove the deck round
to match it (24 - 170 deg in 5 ticks): he rode away tail first ("board flipped", `Riding.Turning.Switch`, fakie) or bailed. For
goofy the Biped forward is the walk direction, close to the deck's, so it only goes wrong when they differ by more than 90 deg:
"rarely in goofy". Off-board marker returns with stance 1 (left foot forward) give the regular flags too.

**Fix.** `main.cpp` `ground_entry_root` (one helper for both): the 500 -> 100 tick runs the ground entry reckoning before its root
update, as the air landing does. `--host-mount-reckoning` = the old order (A/B only).

**Checked** (hidden, Easy, build/game Release from origin/main 87d60b45 + the fix):
- the user's demo replayed (its Quick Change to regular is not in demos: replayed once as recorded, goofy, and once with the
  header set to regular; after the marker both have the regular flags): before, "board flipped" and Switch after the step-on;
  after, the root keeps root - deck -177 deg, the deck turns 1 deg, rides nose first at 2.7 m/s, no flip.
- `tools/deck_viewer/scripts/offboard_step_mount.txt` (Y 30 / 40 / 50 ticks into a half-stick walk, University):

  | stance | order | root - deck before / after the mount | deck turn in 12 ticks | deck vs travel 40 ticks on | result |
  | --- | --- | --- | --- | --- | --- |
  | regular | old | -176 / +6 | 24 deg | 103 deg | wipeout (x3) |
  | regular | fixed | -176 / -177 | 1 deg | 0 deg, 3.05 m/s | rides forward (x3) |
  | goofy | old | -4 / -6 | 1 deg | 0 deg | rides forward (x3) |
  | goofy | fixed | -4 / -3 | 1 deg | 0 deg | rides forward (x3) |
- Nothing else moves: per-tick state hashes (`--state-hash`) equal bit for bit between origin/main's `main.cpp` and the fix on
  `research/demo/clip_ride.txt` (2526 ticks: pushes, ollies, five flips, a manual, landings), `offboard_walk_remount`,
  `offboard_air_mount` and `offboard_drop_pickup`.
- Not checked: by hand; a TU3 recording of a step-on (none of the recordings has a 500 -> 100).
