# Board / free-deck viewer (physics-owned diagnostic)

## Graph-driven skater

The skater (and, without a physical skater, the board hook and pop) is driven
by the game's own stock graphs through the animation tree (`animation/`,
`research/ANIMATION_GRAPH.md`). This replaced the old HOST clip sequencer
(ride/crouch/ollie clips picked by host code, `OllieRunner`, `private/ollie.s3clips`
and `private/ollie.s3pose`). Each fixed physics tick (`graph_skater.cpp`):

1. **Input.** Every XInput slot (or the script) goes through the input module:
   `PadInput` (8296D5F8 conversion, pad history, stock gameplay map) ->
   `InputListener::tick` (Derived controller, riding/manual/trick/anticipation/
   wipeout/grind/off-board producers, flick-it recognisers on the seven stock PAT
   files) -> this tick's ActionGraph intents.
2. **Observations.** Every field `skate-game physics/animation_phase.rs`
   publishes is written from the completed lab output of the preceding tick
   (physics is read only), see the table below.
3. **Graphs.** `SkaterAnimation::advance`: stock ActionGraph, MotionGraph,
   playback trees with TU3 transition smoothing, pose evaluation (bind pose
   included), hierarchy, AnimOutPhysIn packet and ordered attribute list.
   Defaults: the TU3 generated-controller semantics (`Tu3Generated`, what
   TU3 builds for the skater: shared cached conditions, operand order,
   folded conditions; research/ANIMATION_GRAPH.md), TU3 VBR block-boundary
   key sampling, and the deferred ACS command encoding the in-game skater uses
   (clip times and Blend / ChannelBlend weights quantised as TU3's encoders do,
   `CommandEncoding::Deferred`; equal to TU3's deferred pipeline on every
   recorded tick).
4. **Pose -> physics.** `AnimationPartMap` (ProcessData 82BD8BB4, word-exact
   with S3POSE03, test `anim_parts_s3pose03`) maps the hierarchy to the 24
   physical parts; `target_clip_skater` feeds them to the skater drives at
   animation_to_world x part, the ported skeleton root (SkeletonRootFrames
   82BE0318, `skeleton_root.hpp`: predicted board position x reckoning
   system frame x heading alignment x the animation board's translation
   removed; ground ticks re-derive the heading alignment, the animated
   takeoff/air keeps it). In the air the hook target is the root's animated
   board target (82BDDA5C). So the board's flip / shuvit and the physical
   board's lag no longer turn the skater. Trick tour, largest hips rotation
   from takeoff (physical / clip's own target): 360 flip 25.3 / 25.5 deg (55
   with the old deck carrier), varial kickflip 19.7 / 20.0 (44), heelflip
   24.7 / 24.7 (43), hardflip 30.5 / 30.2 (44); the nollies' ~45 deg is the
   clip itself. `--skater-on-deck` restores the old deck carrier.

   **Hands** (2026-10-28, `==== hands ====`; research/HAND_ANIMATION.md). The
   fingers run TU3's hand path. Every tick, after the body's evaluation
   (SkaterManager::UpdateAnimation3 82596DB8), Sk8::Actor::DispatchHandsFaceAnim
   82593318 lets the current animation tree write a blend-pose buffer: every
   body clip carries authored LEFTHAND / RIGHTHAND / FACE streams (pose id keys
   over the clip's time, 3,322 of the 3,324 stock clips), Clip::EvalBlendPose
   82D26010 pushes the two keys around the clip's time and their blend weight,
   and the blend nodes push their own weights (PhaseBlend 82D24F38, BlendSpace
   82D23FB8, TransitionBlend 82B96300, ChannelBlend 82D26928; a Mirror node
   swaps the hands' streams). SetUpBlendPoseStream 82592C90 then runs each hand's
   stream on that hand's deferred ACS: the hand bank's 62 `POSES` frames
   (registered as fixed SQTs by Simulation::InitAnimation 82858810), two-key
   Blend / N-way NBlend, and `rig_TPose` added under the result (AddSQT). The
   17-bone `SkaterLeftHand` / `SkaterRightHand` hierarchies hang off the body's
   LeftHand / RightHand bones and drive the skin joints of the same names
   (`animation/{playback,host}`: `blend_pose.hpp`, `hand_animation.hpp`). The
   finger joints need the S3SKTR06 retail skin (RX2 finger joints, weights and
   inverse binds; `tools/glb_to_skater.py --skinned-character --native-frames`,
   see Hands below); with an older character the viewer prints `RETAIL_HANDS
   unavailable` and the fingers stay at the bind pose. `--host-hands` restores
   the old HOST relaxed curl with its idle flex (no game source); `--hands-trace`
   prints the bind check per joint and each tick's hand streams. The S3SKTR06
   helper and twist joints (seat, shoulders, arms) run TU3's presentation
   function 82474A80 (`==== helpers ====`; `--host-helpers` keeps them rigid;
   see Hands below). Presentation only: physics and the body pose are untouched.
5. **Jump.** The packet attributes go through `finalize_jump` (the jump subset
   of ProcessAnimAttributes 82BDA0D0, with the JumpHeightOverride cache). The
   game's state selection (see State selection and KnownAir) opens the
   takeoff: the trick's ForcePhysics(0) plus the animated board pitch selects
   GroundAnimation 103, whose Enter enables the angular-only hook (82C05658)
   following the skeleton root's animated board target. The edge-filtered
   `jump` (PostInput 82DB5588) in GroundAnimation calls 82D93618 through
   `lab.launch_jump` (COM +592 = physical skater COM) and launches the
   trajectory selector. The
   prepared velocity +704 is the REF Processed704 (input-phase 1184,
   motion_math prepared_jump_velocity): the PrepareJump tick snapshots the
   ground velocity (Processed416: deck velocity minus its component along the
   reckoning ground normal) and later ticks add only the slope's gravity, so the
   takeoff's tail scrape no longer costs the pop its speed (kickflip: 4.70 m/s
   in the air and 4.63 after landing, was 4.2 / 4.25 with the current deck
   velocity). Pop height in Easy does not depend on jump strength: the stock
   physics_mode easy JumpMinHeight and JumpMaxHeight are both 1.71 m (Normal
   1.33-1.71, Hardcore 1.21-1.71). While airborne the hook target keeps
   following the animation board part, so flip tricks rotate the board. The
   selector lands (KnownAir / PhysicsAir -> PhysicsGround: Ground Enter
   82D37538, see Ground riding, manuals and pivots). `--host-air-owner` restores the old HOST owner (PrepareJump
   opens the takeoff, `jump` launches, wheel contact after launch+10 ticks
   lands).
6. **Ground riding.** PhysicsGround's UpdateSkateboard (82D38800) runs on the
   lab: the graph's `push_contact` event requests 82D948B8's tag-3 push force,
   Balance / Spin (manuals, kick turns) run the manual controller and the
   heading torque, and the speed model, slide friction, foot forces, drag and
   corrections act through the force queue (see Ground riding, manuals and
   pivots, and Push).

The published physics state is the game's selected state (State selection
and KnownAir below): PhysicsGround **100**, GroundAnimation **103**,
PhysicsAir **200**, KnownAir **201**. The filtered category comes from the
reference `FilteredState::update` (82DE5BA0, skate-core
`physics/filtered_state.rs`) over that state and its category: 100 / 103 ->
Ground **1**; 200 -> Air **2** after the native air delay (more than 3 air
ticks), back to Ground on contact; 201 -> Air, Ground on contact after more
than 5 air ticks unless KnownAir targets a grind (213); the grind states
400..405 -> Grind **3** with the published GrindState (see Grinds). With
`--host-air-owner` the old HOST owner publishes 100 (ground, takeoff) / 200
(air). The MotionGraph trick states advance on clip expiry (`WillExpire`),
not on the physical category.

Missing data (banks, graphs, PATs or db.big) prints `GRAPH_SKATER unavailable
(...)` and the skater keeps the static bind pose (`target_static_skater`);
`--static-skater` selects that deliberately. Graph diagnostics (an exception
from `advance`) are printed in full and the viewer falls back to the bind pose.

Inputs: `--anim-assets DIR` (default the sibling recomp installation holding
`private/stock/data/{anim,state,joystick}`), `--anim-db FILE` (default
`<game data>/big/db.big`, then `private/game-data/big/db.big`). Removed with
the old path: `--ollie-clips`, `--ollie-poses`, `--ollie-test-ticks`,
`--crouch-test-ticks`, `--ollie-trace` (use `--script-input`), `--joystick`
(the PATs come from the animation assets) and `--gesture-difficulty` (the
reference AnimationProfile passes physics_mode easy = 0).

Console log: `ANIM tick N phys S cat C [trick] | <MotionGraph state path> |
<current tree>` whenever the state or tree changes; `GESTURE`, `GRAPH_SKATER
takeoff/pop/landed` events; `STATE tick N: old -> new | mode, boardZ.y, 2572,
bit10, wheels, contact, timer, 2472 | tree` for every selected change,
`FORCE_PHYSICS` mode changes, `STATE_SEQUENCE` per trick and `TIME_TO_LAND`
per air (published Air 184 and the HOST ballistic stand-in against the
actual landing), summaries after `SCRIPT_DONE`; `--anim-trace` adds the
ordered attribute list and the AG intents when they change, and the TRACE
line carries `state` and the published `air184`.

### Scripted input (headless)

`--script-input FILE [--script-ticks N]` runs a scripted controller for N fixed
ticks (default: the script length) before presentation, then prints
`SCRIPT_DONE` (launches, landings, graph diagnostics, state, tree). Format in
`script_input.hpp`; `scripts/ride_ollie_kickflip.txt` pushes, ollies and
kickflips; `scripts/air_body_spin.txt` ollies with the left stick held (body
spin, see Air reckoning). Flicks replay the stock PAT coordinates the same way the input
module's reference corpus does. `TICK launch SPEED [HEADING]` (HOST test start) sets every
board body and skater part's horizontal velocity to SPEED along HEADING degrees
(atan2(vx, vz), a TU3 trace row's travel) or the deck's forward, so a script can start at a
TU3 recording's speed; with `--spawn` on a rail or ledge it starts a grind at a known speed
(`research/grind_friction/`: `make_replay.py` cuts TU3 recordings that way, `sweep.py`
launches along University's grind runs). `--grind-friction-trace` prints a `GRIND_FRICTION`
line for each grind friction op (TU3 82D3FD88: family, kind, material and its multiplier,
curb bit, strength, load, FrictionVsTime, speed, force, board mass, and the board's contact materials;
research/GRIND_FRICTION.md). The grind material mode (82D89DC0, every on-board tick) replaces the released board's
material, as TU3's write does, so a caveman into a grind no longer scrapes with SkateboardFriction;
`--host-caveman-materials` keeps the old path (the released material on top of the grind triplets). `--hidden` creates the window without ever
showing it (no pop-up, no focus change; screenshots and `--record` frames are
byte-identical to a visible run), for scripted runs in the background. Combine
with `--start-paused --frames 5 --screenshot PNG` to capture the scripted state,
e.g. mid-air:

`--record DIR` (with `--script-input`) instead plays the script live in the
frame loop: exactly one fixed tick per frame, drawn at alpha 1 with the
retail camera, one `frame_NNNNN.png` per tick in DIR (60 fps real time;
HOST capture). `scripts/push_ollie_kickflip_tre180.txt` is the demo line
(push, ollie, kickflip, 360 flip with a ~188 deg body spin), and
`scripts/wipeout_bad_landing.txt` records a wipeout and its recovery,
`scripts/wallride.txt` a wall ride (see Wall rides), and
`scripts/powerslide.txt` / `scripts/revert_after_180.txt` a power slide and a
revert (see Slides and reverts; `lflick` replays a left-stick pattern),
`scripts/offboard_walk_remount.txt` gets off, runs and gets back on, `scripts/hippy_jump.txt`
hippy-jumps twice and `scripts/offboard_jump.txt` jumps on foot (see Off-board),
`scripts/surface_water.txt` drops into the water and `scripts/surface_grass.txt`
rolls on grass (see Surfaces); encode with
`ffmpeg -framerate 60 -i DIR/frame_%05d.png -c:v libx264 -crf 18 -pix_fmt yuv420p OUT.mp4`
and keep the output under the ignored `private/`.

```powershell
build-vulkan-debug/tools/deck_viewer/Release/skate3_deck_viewer.exe private/board-v4.s3deck MAP --physical-skater `
  --script-input tools/deck_viewer/scripts/ride_ollie_kickflip.txt --script-ticks 383 --start-paused --frames 5 `
  --no-menu --no-controller --standard-camera --screenshot research/private/anim-viewer/kickflip-side-t383.png
```

`scripts/trick_tour.txt` (run after `--advance-ticks 60`) crouches and flicks
heelflip, pop shuvit, FS pop shuvit, varial kickflip, hardflip, 360 flip,
nollie, nollie kickflip and an ollie with a right-trigger grab. A flick without
the preceding crouch pops at the graph's JumpHeightOverride floor (strength
0.2); after the crouch AnticStrength reaches 0.99 and TrickHeight selects
strength 1, as the stock data authors it.

### Feedback producers ported into the viewer

The physical feedback the riding families read is produced by reference
producers ported into `riding_reference.hpp` (viewer only; physics is read,
never written). Lab inputs are named; where a lab input itself has no native
owner it is a stand-in listed below.

| Producer (reference, TU3) | Lab / graph inputs | Feeds |
| --- | --- | --- |
| BoardGround sample_accelerations (82C082B8) | the seven board bodies' velocity words, previous tick | part accelerations |
| BoardDynamicNormal (82C02388) | wheels 0..2 contact flags and accelerations, body gravity words 36..38, previous ground speed; physics_reckoning Dynamic* | Ground64 (reckoning dynamic up) |
| GroundOrientation (82D8C8F0) + ReckoningFrames (82D8D688/D930/C4F8), PhysicsGround (ground and animated takeoff); the BodySpin ground caller records the previous PhysBodySpin attribute | wheel normal (REF BoardGround 82C07D20, see Wall rides; HOST with `--host-wallride`), Ground64, deck speed, wheel contact count, deck basis, effective forward, previous Balance / coffin / PhysBodySpin attributes, COM-to-deck (below); physics_reckoning curves | reckoning up (Reckoning96 / system up), ground frame (PhysOutGround 0..48), target lean, lateral tilt, BodySpin history |
| air reckoning: PhysicsAir advance (82D346C0) -> Reckoning::UpdateAirStates (82D8DBD8) with BodySpin (82D8BF58/C2D8), UpdateBodyFlip (82D8EC70), limit_angle (82BD3E78), heading rotation (82D8DFD4) and the complete CalculateTransform (body flip 1008, inverse 944); `air_reckoning.hpp`, PhysicsAir 200 and KnownAir 201, on the same filters and frames | PhysicsAir: landing normal = the trajectory selector's suggestion (`tick` parameter `air_suggested_normal`) else the reckoning up; blend gate (DontAlignAnglePhysicsAir / SpeedToAlignToGround_PhysAir, 0 on the first air tick); spin target = -BodySpin attribute (Processed2640) x MaxSpinSpeed x pi/180 x BodySpinInputFilter(2 x air time). KnownAir (82D35C58, `known_air.hpp`): the selection's landing normal, alignment weight 1 / frames-to-landing, CalculateBodySpinSpeed / CalculateBodyFlipSpeed targets, BeginBodyFlip / ResetBodyFlip; previous PhysBodySpin attribute (Processed2812); COM-to-deck; physics_mode easy; physics_reckoning / physics_bodyspin / physics_airstates | reckoning up, system frame (so body spins turn the skeleton root and the skater), ground frame, lateral tilt (TiltVs*Air), air spin speed / angle (Reckoning1572/1568); spin pair reset on PhysicsAir exit / Ground Enter (82D346A0 / 82D37538) |
| animation record com_to_deck_world (82BEBF88) | previous graph pose: COM minus board part, rotated by deck basis x board-part basis^T (the HOST carrier's root) | reckoning and pumping |
| Pumping update/calculate (82D8F228/F470), PhysicsGround only, reset on ground enter/exit | deck position, reckoning ground normal, COM-to-deck, previous PlayerControlledPump attribute; physics_pumping, physics_mode easy | crouching 188/516/520/528/532, pumping_acceleration |
| turn conditioner (82DEFF38, input module port) | deck speed, stance-signed target lean, previous Turn attribute (Processed2676), Carving attribute (2468 bit31), packet mirror; physics_animation | turning field_32/36/52/56/60 (PhysOutAnimation 32..60) |
| ground acceleration / IsBumped (82DF0508 / 82BA7310) | deck acceleration, deck frame, reckoning ground frame; anim_motion/bumps | bump_acceleration, bumped |
| AnimationFeedback lateral-tilt latch (82DEFB6C) | reckoning lateral tilt | Animation16 (prelanding) |
| CentreOfMassFilter (82DE56B0) | physical skater COM and velocity (Skeleton+16144/16176 = Reckoning64/16) | fakie external velocity (Reckoning0) |
| Skeleton Fill deck angles (82BE1AE8) | previous graph pose board part forward, packet board-flipped byte | deck_yaw_pitch (536/540) |
| Skeleton Fill twist (82BE2148..2268) | physical record parts 10/6, effective deck forward, reckoning up | grind twist (504) |

Verified effect (headless, `scripts/carve.txt`): carving right, the reckoning
lean reaches +0.39 rad, the conditioned turn -0.51/-0.50 and the graph's turning
blend parameter `ANGLE` moves 0 -> +0.56 with the `Carving` attribute; carving
left (earlier run) `ANGLE` reaches -0.54. Below about 4 m/s the stock
ActionGraph turns a held stick into `KickTurn`. On flat ground the reckoning up
stays vertical, so the lateral tilt (a slope term) stays 0. A collision at
speed raises `bumped` and the graph plays `RidingIdle.Bumped`.

### Air reckoning

PhysicsAir (state 200) runs the reference air reckoning
(`air_reckoning.hpp`: skate-core `air/reckoning`, `air/body_spin.rs`,
`air/body_flip.rs`; the caller rule of skate-game `physics/air_phase.rs`
advance) on the same GroundOrientation filters and ReckoningFrames as the
ground reckoning, so the reckoning up and the system frame (and with them the
skeleton root, the skater and the animated air board target) follow it. The
animated takeoff stays on the ground reckoning (PhysicsGround). Inputs: the
previous tick's `BodySpin` (negated, Processed2640) and `PhysBodySpin`
(Processed2812) attributes, which the stock graphs publish from the input
module's left-stick intents; the COM-to-deck vector; the air time (PhysicsAir
time_in_state, equal to the Processed2664 state timer there); physics_mode easy
(EasyBodySpins and PerfectBodyFlips both set). The landing normal is the
trajectory selector's suggestion (`tick` parameter `air_suggested_normal`,
passed from the viewer's selector in 200 / 201), else the current reckoning up.
KnownAir 201 runs its own call (Update 82D35C58, `known_air.hpp`, computed by
the viewer's state update and performed by the next graph tick's reckoning):
UpdateAirStates with the selection's landing normal (Air 64), the alignment
weight 1 / max(remaining frames - 3, 2), the target of
CalculateBodySpinSpeed 82D360B0 (0 while the stick is held unless Processed2472
bit 28; after release the landing-heading auto-alignment, clamped to
MaxAutoBodySpinSpeed) and the flip speed of CalculateBodyFlipSpeed 82D35F40.
BodySpin (82D8BF58) clamps a non-zero auto target to +-2 rad/s, so under
PhysicsAir a held spin caps at 2 rad/s; with KnownAir's zero target the
proportional branch (PropBodySpinVsTime) drives it. ResetBodyFlip 82D8E9E0
runs on KnownAir Enter / Exit and BeginBodyFlip 82D8EAB0 when
CalculateBodyFlipSpeed starts a flip (2468 FrontFlip / BackFlip with Grabbing /
Wants*AirGrab, collision time above Hash_AA79C93673533C5B, no OneFootIntent);
Exit clears the spin pair. CTest `known_air_vs_rust` replays the skate-core
functions (research/private/known-air-ref-stage: a recording KnownAirRuntime
with the skate-game math adapters) on 20,000 random cases: settings 5/5,
2,880,000 words, 0 mismatches. KnownAir's foot plant prediction 82D36728 runs
with the plant owner (see Plants). Not run (no owner): the grind air assist feet, COM-following skeleton (82BDE7B8) and head tracking.
Exit's RestoreVelocity 82D35998 runs (2026-10-29, from the TU3 listing; `known_air.hpp restore_velocity`): when the
next state (Processed2500) is PhysicsGround, the selected prediction's velocity at the follow index (index 0 as 1,
t = index x 1/60 from 820849C8) has its part along Processed464 removed and is scaled by
LandingSpeedScalarVsGroundNormalY (settings +240) at the normal's y, as far as it points down the slope
(cross(N, cross(N, up)), up = 82139A20; both units need a length above the 830BD350 epsilon, 1e-6 from 82181A88
through the static initialiser 82F826F8); the deck keeps its own velocity along the normal; Skateboard::SetVelocity
82C04168 sets the board, and Processed2612 (its dot with GetEffectiveTransform 82C01BF8's Z, the toolkit forward)
follows from the new velocity. On flat ground the scale is 1: the board lands with the trajectory's horizontal
velocity instead of whatever the hook-driven air left on it (an ollie at 4.84 m/s now rolls away at 4.81; the
pop_strength crouch after a landing no longer scrubs 0.5 m/s of sideways velocity).
KnownAir UpdatePostPhysics 82D36590's apex latch also runs (2026-10-29): KnownAir+208 is set once the deck
falls (0 > its velocity y), before the air / upside-down wipeout checks; the grind air adjust gate (82D35D00) reads
it, so a trajectory can start its grind assist after the apex, not only in the last FramesForGrindAirAssist
frames. All scripts unchanged; on the bank coping one nosegrind approach becomes a crooked grind.

Verification: CTest `air_reckoning_vs_rust` replays the private trace of a Rust
harness (`research/private/air-reckoning-ref-stage`, read-only path
dependencies on skate-core / skate-data; settings from the converted stock
vault, checked word for word against the db.big values the C++ loads): ground,
air and plant ticks (spins left/right in easy/normal/hardcore/test modes,
release, random sticks, suggested and steep landing normals, varying
COM-to-deck and timestep, perfect and timed body flips, direct/additive spin
selections) plus BodySpin, UpdateBodyFlip and limit_angle sweeps: 364,604
output words, 0 mismatches. The same replay shows the viewer's identity-flip
ground transform equals the complete one in value (only the sign of a zero
differs). `scripts/air_body_spin.txt` (left stick right through the ollie)
in KnownAir 201: the proportional branch ramps the spin to -7.5 rad/s 9 ticks
after the pop, peaks at -7.97 rad/s and stays below -6.6 rad/s while held; after
release KnownAir's auto-alignment target decelerates it by 0.2 rad/s per tick
(-5.4 rad/s at landing); the reckoning heading turns 301 deg in the 47 air
ticks and the skater's hips 178 deg from takeoff. The old PhysicsAir path
(`--host-air-owner`): held, the auto-spin branch holds -2 rad/s; after release
the proportional branch reaches -4.6 rad/s by landing; heading 96 deg, hips 75
deg (26 deg without the spin). Both land sideways and stop the board (0.2 m/s).

### State selection and KnownAir

The physics state is selected by the game's logic, not by a viewer owner
(main.cpp `game_owner_tick`, in skate-game `physics/frame.rs` order each fixed
tick):

1. The graphs run; the MotionGraph ForcePhysics request (82BB2868 Begin) is
   latched into Skeleton16420 (0 follow animation, 1 physics board, 2 animated
   board; constructed 0) and consumed.
2. ProcessInput: the flag reset 82BF9EF0 (2468 = 0x2000 | old & 8, 2472..2484
   = 0, 2488 &= 0x1FFFFF), this tick's attributes (`jump`, `PrepareJump`,
   DangerZone, LateTrick, NoDangerZone, ChristAir, FootJump) and the completed
   tick's PhysOut (wheel contact count 2556 = wheels 0..3 touching, 2468 bit 16
   deck / bit 17 truck contact, Air 441, Air 184 -> 2772, the GroundAnimation
   launch Air 442 / 128); the ground position 82C02840 (lowest wheel centre in
   the reckoning ground frame, Processed496) and the ground history (480 / 512).
3. PostInput 82DB5588 (`physical_player.hpp`): the state-frame counter
   (Player1304 -> Processed2572: +1 per tick, zeroed by the rising edge of
   `jump` while Player1296 bit 30 is armed or by FootJump, 100 after any state
   change), the `jump` edge filter, the trajectory selector Update 82D68800 ->
   2468 bit 10 (valid), and the latches 82DB5CF8 (2472 bit 2 PrepareJump, bits
   2 / 3 jump or LateTrick; they expire after more than 20 frames, on
   NoDangerZone, or when DangerZone drops).
4. CalcSuggestedState 82D8ADE8 (`state_selector.hpp`); on a change Player1304
   = 100 and SetPhysicsState 82DB8540: the state timer (1344 / 2664) zeroed,
   2504 / 2516 published, old Exit, new Enter.
5. The selected state's update. GroundAnimation 82D33E30 pops on the
   edge-filtered `jump` (82D93618, its inputs unchanged) and launches the
   trajectory selector (GetLaunchInfo with the jump velocity and player_jumped,
   7 trajectories under 2468 bit 13, Launch 82D67848 + Update; Fill 82D34150
   publishes Air 442 / 128). PhysicsAir 82D346C0 runs the trajectory owner
   (`PhysicsAirTrajectory::advance`: relaunch every 7 ticks, all-missed COM
   latch, Air 184 / 144), then (2026-10-29, from the TU3 listing 82D349A4..34A48)
   its skeleton and board parts: on the COM trajectory (PhysicsAir+173, set by
   Enter 82D34388 for a previous state other than 100 / 103 / 201) the skater is
   placed by Skeleton::UpdateKnownAir 82BDE600 at the trajectory position just
   stepped (root on the animation COM, board target root x board part, 82C04270
   board velocity), otherwise by 82BDDA10 (the slow animated board); then
   PhysicsAir::UpdateSkateboard 82D34AB0: the collision response 82D944E8 on
   Reckoning1216 -> tag 15 when it applies, else, off the COM trajectory and
   fewer than 12 frames after a GroundAnimation launch (Processed2576), every
   board body's linear velocity := CalcVelFromJump 82D34BC0 (82C04168), which
   keeps a pop on its ballistic path through a PhysicsAir stretch (the pop
   shuvit's 201 -> 200 -> 201). Before, PhysicsAir ran only the trajectory part
   and always the board-relative root (`--host-physics-air-board` restores it).
   KnownAir 82D35C58 (`known_air.hpp`):
   InitTrajectoryInfo on a changed selection, CalculateBodyFlipSpeed /
   CalculateBodySpinSpeed, the alignment weight and the time in state; its
   Reckoning call (UpdateAirStates, BeginBodyFlip) runs in the next graph
   tick's reckoning (see Air reckoning). Enter / Exit: GroundAnimation, PhysicsAir and
   KnownAir enable the angular-only hook (`lab.enter_air`), PhysicsGround
   disables it (Ground Enter 82D37538, `lab.enter_ground`); PhysicsAir Enter
   82D34388; KnownAir Enter 82D352D0 (ResetBodyFlip, InitTrajectoryInfo) and
   Exit 82D35920 (ResetBodyFlip, selector reset, spin pair cleared).
6. State timer += dt; the solve; the PhysOut the next tick's graphs read:
   State16 = the selected id; PhysicsAir: Air 184 = 4.0 while its all-missed
   latch holds else 0, Air 437 false, Air 144 = its landing normal; KnownAir:
   Air 184 = collision time - time in state, Air 437 true, Air 32 = Air 144 =
   the selection's landing normal; ground states: the reset values. The graph
   skater publishes them (prelanding, air legs, gameplay time-to-land, grind
   conditions air_time_184) and the selector's suggested normal goes to the air
   reckoning.

Viewer mapping: PhysicsGround -> ground (ground reckoning, root heading
re-derived), GroundAnimation -> the hook-driven takeoff (ground reckoning with
the retained heading, zero truck tilt), PhysicsAir / KnownAir -> air (air
reckoning, zero truck tilt). The skeleton root, the prepared jump velocity
(Processed704), COM +592, the REF truck steering, the camera hooks and the hips
diagnostics are unchanged. Module verification: CTest `state_selector_vs_rust`
(300,085 ticks) and `air_trajectory_vs_rust` (750,920 words) against the Rust.

Observed (University, `--advance-ticks 60`, the seven scripts): every trick
runs PhysicsGround -> GroundAnimation -> KnownAir -> PhysicsGround. Ollie in
`ride_ollie_kickflip`: ForcePhysics 1 -> 0 at tick 211 (B_OLLIE_G); 100 -> 103
at 218 (animated board part Z.y 0.044 > MaxDeckZAxisYForAnimatedDeck 0.02);
pop at 223 (same tick, pop and air speed as the HOST owner); 103 -> 201 at 224
(2572 = 1, 2468 bit 10); ForcePhysics 0 -> 2 at 239 (B_AIR_CYC); 201 -> 100 at
271 (wheel contact after the 0.04 s settle, latch clear; Land requests
ForcePhysics 1 the same tick): 48 air ticks, as before. The pop shuvit and FS
pop shuvit add 201 -> 200 -> 201 three ticks after the pop: a truck / deck
contact after 0.04 s while DangerZone holds the jump latch (2472 bit 2) selects
PhysicsAir, which relaunches the selector and returns to KnownAir the next
tick. launches = landings and 0 graph diagnostics in all seven scripts
(trick_tour 9, ride_ollie_kickflip 2, carve 0, shuvit_push 1, air_body_spin 1,
kickflip_camera 1, pop_strength 2); no unsupported state was requested.

Time-to-land: the KnownAir collision time at entry against the actual time
from entry to landing: ollie 0.868 vs 0.783 s, heelflip 0.868 vs 0.850, varial
kickflip 0.868 vs 0.767, hardflip 0.901 vs 0.983. Mean |published Air 184 -
actual remaining time| over the KnownAir ticks of the seven scripts: 0.052 s
(784 ticks); the old ballistic stand-in (deck to its takeoff height): 0.034 s
(787 ticks). On this flat ground the prediction usually lands 2 to 6 ticks
after the board does. The KnownAir time is the selector's COM-origin
trajectory against the world (TrajectoryRadius sphere). Since the KnownAir
COM-following skeleton is ported (skeleton_air.rs update_known_air: the root
82BDE7B8 places the animation COM at the trajectory-follow target COM
KnownAir+160, the hook target is root x board part 82BDE634, every board body
gets the velocity that carries the deck body there in one step 82C04270, the
applied board is the next prediction 82BDE748; `DeckLab::set_linear_velocity`),
the deck follows the selection: mean |Air 184 - actual| 0.021 s on the trick
tour (477 KnownAir ticks), 0.022 s on ride_ollie_kickflip, against 0.10-0.13 s
for the old ballistic stand-in. The board physics-to-animation blend is REF
(`board_animation.hpp`, board_animation.rs): every PhysicsGround tick captures
the rotation from the animated target to the deck (82C04368), and the animated
states' hook targets blend from it (82C041C0; GroundAnimation and KnownAir fast,
PhysicsAir slow, PhysToAnimFast/Slow), so the board no longer snaps at takeoff
(CTest board_animation_vs_rust: 2,000 cases, 24,000 blend steps, 520,000 words
exact). HOST there: the air dismount revert (packet 10932 bit 28) is not run.

The grind investigation 1248 / 1488 / 1516 is REF (GrindManager 82D8AB08 over
the map's grind edges, see Grinds). HOST inputs that stay neutral: the
external path 1776 = 0 (Slide 2732 / Revert 2744 are REF since the slide /
revert owners, see Slides and reverts; 0 with `--host-slide-revert`),
off-board / biped / hippy-jump attribute flags 0 (the plant and boneless flags
are REF with the plant owners, see Plants),
2468 bits 1 / 3 / 15 = 0 (bit 15, Collision 3478, has no producer in the
reference either). Processed464 is the BoardGround 82C07D20 wheel normal (see
Wall rides; the HOST mean lab wheel contact normal with `--host-wallride`). The wheel-line
distance SkateboardBody+856 is REF: the four zero-radius lines 82C07788 (0.2 m
from each wheel along -Reckoning1152 up, started before the graphs) against
the map through the exact triangle_segment (`TrajectoryWorld::
thin_line_fraction`, board_world.rs query_thin_line, static fatness 0),
published as 82C079E0 does (nearest hit distance, 0.2 when all miss). So the
selector's natural-air branches (NaturalAirMaxDist 0.12 m / MinDist 0.06 m)
are live: rolling off a ledge selects PhysicsAir, and the spawn drop (1 m) is
now an air (200 -> 201 -> 100, one extra landing per script). Time without
wheel contact (7692) comes from the lab wheel contacts. Not run: the Teleporting / respawn path (GroundAnimation's non-jump forces and its
Exit velocity re-application 82D33DB8 now run, see Ground riding): a request_teleport (more than
300 air frames) resets like the T key, and a selected state the viewer cannot
run is reported while the current state is kept. Before the first completed
tick the graphs read State16 100 (the game: the constructed zeros).

`--host-air-owner` restores the old owner for comparison; its logs equal the
previous viewer's tick for tick on all seven scripts.

### Ground riding, manuals and pivots

PhysicsGround (100) runs the game's ground update on the lab
(`ground_riding.hpp`, ported from skate-core `riding/**`, `physics/manual/**`,
`riding/grounded/**`, `physics/force_queue.rs`, `physics/point_force.rs`,
`physics/deck_angular_correction.rs` and the skate-game `ground_runtime`
services / settings; main.cpp `ground_update`, called from `game_owner_tick`):

1. PreUpdate 82D37C50 clears the push suppression; Update 82D37C88 captures the
   spawn position, resets its per-tick fields (begin_update) and, after
   UpdateSkateboard, advances the ground time (2648).
2. UpdateSkateboard 82D38800. Its steering prefix runs in the graph skater
   (`ground::steer`): SteeringTilt 82D92440 -> **SpeedWobble 82C0DBE8** (COM
   height 82D38838 = |Skeleton11008|, signed speed 2612, the CAS record's truck
   tightness (0.7 without one), the selected physics_mode's activation /
   amplitude; checked against TU3 recordings in research/SPEED_WOBBLE.md,
   `--wobble-trace` prints one WOBBLE line per ground tick) -> truck targets 82C040F0. The
   rest (`ground::update_after_steering`): wheel materials (the selected
   surface's WheelStatic / DynamicFriction), the wall-ride contact response
   82D93DF0, the ground body torque 82D389DC, the collision response 82D944E8,
   then the ordinary path: propulsion (braking 82D94AE0 tag 2, push 82D948B8
   tag 3), the foot forces 82D931E8 (tags 4 / 5), the speed model 82C04F68
   (tag 6), slide friction 82D92970 (tag 1), the pump force 82D933D0 (tag 8),
   straighten 82D92B60 and the heading torque 82D92CF8 (both through 82C07000),
   anti-flip 82D94190 and the manual controller CalcManualEffect 82C047F0 (both
   through 82C075B8), the anti-flip nudge 82D39338 (tag 17), the wall contact
   force (tag 16) or the manual correction force (tag 7), the linear drag
   82D94A20 through SetLinearDrag 82D9CD60, the speed-model reset, hang-ups
   82D39510, halfpipe wheel catches 82D39868 and spawn pinning 82D39A18.
3. Enter 82D37538: SetStandard's deck angular drag, the deck angular velocity
   projected on the ground normal, the speed-model target speed, the manual
   state slice (scaled from 100-category states, else reset) and
   RemoveVelIntoGroundForManual 82D37960 (deck, then the contact-controlled
   wheel / truck groups) while Balance is held, the straighten scale and the
   ground timers; the graph skater resets the wobble, 2640 = 1 and 2644 = 0.
   Exit 82D37B20: drag 0, standard wheel material (2640 / 2644 / pumping in the
   graph skater).
4. FillPhysOut 82D3A388: Animation168 (`manual_exit`) is the manual
   controller's opposing-motion byte (REF in the observation table).
   Manual controller audit (2026-10-29, Nate pop phase 3): CalcManualEffect
   82C047F0 (with Angle::Normalize 8258DB98, AngleBetween 8296EC98 and the reset
   82C04EEC), the Enter slice 82D376F4..7750, RemoveVelIntoGroundForManual
   82D37960, the anti-flip 82D94190, the nudge 82D39338 and the apply path
   82C075B8 match TU3 instruction by instruction (constants from the image;
   physics_manual +160..+252 and the anti-flip curves are printed by
   `skate3_ground_riding_tests --stock`: settings +1816 = physics_feet
   AntiFlipTorqueX scales Processed64 from the deck-Z / pitch angle and is off
   while Balance is held, +1896 = AntiFlipTorqueZ scales Processed96 from the
   roll angle, 0 below 18.6 deg and 0.4 rad of displacement past 81 deg). The
   manual's reference frame is Reckoning 752 / 784, built (82D8D884) from the
   filtered ground normal 1216 and the heading 1200 = Processed96 at every
   ground caller (82D3A8C0 / 82D43150 / 82D435D8 / 82D47988), so the target is
   always relative to the ground plane: MaxTiltAngle 24 deg (BrakeTiltAngle 30)
   x (0.25 + 0.75 |Balance|) plus noise. ManualScalar_D (-0.8) is accumulated
   into the persistent correction (Board+276), so it acts as a spring back to
   the entry angle while P (0.05 on an error clamped to MaxAngleDiff 0.1) and I
   (0.03) ramp the command: a nose manual reaches -5 deg after 18 ticks and
   settles at ~-17 deg after ~40 (TU3 arithmetic). The noise time is
   Processed2664, which SetPhysicsState zeroes together with Player+1344
   (measured, research/PHYSICS_PARITY.md); `--host-manual-noise-time` reads the
   timer from before a state change.
5. GroundAnimation (103) runs 82D33E30's non-jump branch the same way (foot
   forces with argument 1, slide friction on the state timer, braking, drag)
   and its Exit 82D33DB8 (drag 0, standard wheels, the jump velocity re-applied
   to every part, clamped to the current speed: air/state/math.rs
   clamp_jump_velocity).

Lab APIs added (`include/skate3/deck_lab.hpp`): `queue_force` / `clear_forces`
/ `forces` (the 21-record queue 82C03EF0; `tick()` applies it to the deck
through 82C03718 -> 82C037DC with the deck inverse mass and the physicsdeck
"debug" collection's DeckForceYOffset (stock: absent, so 0; the Skateboard
binds "debug", not "default" with its 0.05, research/WISPP_ANIM_FIXES.md)
before the contacts copy the accumulators; GeneralUpdate
82C02360's clear is called at the start of every fixed tick),
`apply_angular_target` (82C07000), `apply_angular_displacement` (82C075B8),
`apply_ground_body_torque` (82D389DC), `set_linear_drag` (82D9CD60, drag x
822F860C) / `set_linear_drag_coefficient`, `set_deck_angular_drag`,
`total_mass` (82C06F58), `part_linear_velocity` / `set_part_linear_velocity`,
`set_deck_angular_velocity`, `truck_base_translations` (the manual correction
points) and `set_wheel_material` / `standard_wheel_material`; the math is also
exposed as free functions on body words for the test.

Inputs (REF unless named): ProcessAnimAttributes of this tick (Balance 2720,
Spin 2672, Brake 2728, Turn 2676, RawTurn 2712, HardTurn, ManualBrake 2468 bit
29, NoInput 2472 bit 23, Carving, coffin, PlayerControlledPump, GrabWorld,
PlayingLanding, the push_contact event 2468 bits 24..27 and push speed 2608,
brake_contact bits 23 / 28 / 30), publish_wheel_contacts (2472 bits 27 / 26),
the input-phase timers (time on ground 2752 + 2472 bit 13, signed ground time
2756 from Ground's flag_84, time since input 2748, spin same-direction frames
2580), the BoardToolkit 82C013F0 on the completed deck, BoardMotionOutput
speeds 2612 / 2616 / 2652 / 2656 / 416 with the reckoning ground normal, the
reckoning ground frame / up / ground normal, Processed2740 (82DB5E10), the
pumping absorption / acceleration, board-at-Y delta 2768
(publish_adjusted_board), Processed192 (previous skeleton root Z, effective),
the state timer 2664, frames since teleport 2584, physics_mode easy, the
wheel normal 464 (BoardGround 82C07D20) and the wall probe record of 82D93DF0
(see Wall rides; both HOST with `--host-wallride`), the surface profile of
Processed2540 (see Surfaces; smooth with `--host-surfaces`). HOST: wheel hardness /
truck tightness 0.7 (initial equipment 82593988/94, as the reference), no grind edges (Processed1516 = 0: hang-ups / halfpipe catches
idle), crouch 2776 = 0 (no reference writer), external path 1776 = 0, manual
drag 2724 = 0 (only the 82BFA35C reset writes it). Not run: the contact-state
tracking 82D38430 and the hook-body half of UpdatePredictedSkateboardPos 82D38630.

Collision response (2026-10-29, from the TU3 listing). Skeleton::ProcessData
82BD8E54..8E88 publishes Processed2472 bit 17 from SkeletonCollision+4070 (a
compliant skater part touching the world in the completed tick's SkeletonCollision
Update 82BD4A30; the skater's own board is not reported, 82768418) and, while
+4077, Processed736 from Skeleton16272 (the normal-response pose error 82BE2438);
ProcessedPhysIn::Reset zeroes 736 each tick (82BFA1A0). The wipeout owner's
post-physics observation already computed both (`skeleton_feedback.hpp`); main.cpp
now publishes them. The collision response 82D944E8 (`ground::collision_response`,
transcribed from 82D944E8..48B0): the part of Processed736 off the caller's
Reckoning1216 gives a push direction (nothing below 1.5258789e-5 m); the board's
Processed416 velocity along it is set to TargetDisplacementVel (1 m/s) unless already
faster, x CollisionForceScalar (1), force = Processed2660 mass x the change / dt,
clamped to MaxVelDelta (8 m/s), at the deck point (0, ForceYOffset -0.05, 0); below a
0.01 m/s change it returns false with a zero force; the yaw displacement is
Processed544 x CollisionTorqueVsAngle(|angle(Processed448, direction)| / pi)
(physics_collision; field binding INFERRED by the reference's names; Processed448 =
the toolkit travel direction, INFERRED source). When it applies, PhysicsGround
takes its existing collision branch (tag 15, 82C07000 with the yaw, the 2652
countdown, speed-model flag 1360 bit 31, 2722), GroundAnimation's non-jump update
(82D340A8) queues only tag 15 and leaves the drag, SlideGround (82D3AF98) only tag
15, PhysicsAir (82D34B50) tag 15; RevertGround leaves for PhysicsGround on bit 17
(82D8ADE8, already in the selector). The grind substate / Nonspecific callers stay
unwired (no grind collision owner). In the scripts it answers when a foot or leg
meets a wall, kerb side or bank (normals near horizontal; e.g. `ride_ollie_kickflip`
tick 337, part 19 against (-0.97, 0, -0.25)) and pushes the board away from it at
1 m/s. `--host-skeleton-collision` publishes neither input (the previous behaviour);
`--collision-response-trace` prints each answer (contact parts and plane normals).
Now run (2026-10-29, from the TU3 listing): 82D38630's board prediction step (the
queued forces x 1/Processed2660 x dt, tangential to Processed464, x dt again, added
to Skeleton16112 = roots.predicted_board_position unless Ground+2720 / +2732), the
category-200 landing wobble 82BF2F18 (deck_wobble.trigger, as before) and the
LandingOnDeck 503 force (see Off-board, "Hippy landing back on the board").

Verification: CTest `ground_riding_vs_rust` replays the private Rust trace
(`research/private/ground-riding-ref-stage`: the read-only skate-core
functions on deterministic random inputs, and `board.rs update` against a
recording service mock for 2,500 four-tick compositions): 281,000 cases,
14,613,663 output words, 0 mismatches (NaN payloads compared as NaN); every
module above, the DeckLab body services and the 82D38800 composition
(animated, collision and ordinary branches, the tag-7 manual correction, a
full queue) are covered. `ground_riding_stock_settings` loads every binding
from the stock db.big (physics_mode easy, physics_surfaces smooth).

Observed (University, `--advance-ticks 60`; `GROUND` lines while Balance /
Spin are held (scripted runs, or `--ground-trace` in live play),
`GROUND_EPISODE` summaries, `GROUND summary` after
`SCRIPT_DONE`):

- `scripts/manual_roll.txt` (push, right stick 60 % back): the MotionGraph
  enters `Riding.Turning.Manual.TailManual.Cycle.RollingForwardsOrStationary`
  (B_TAIL_MANUAL_LOW) at tick 151, when the push ends; Balance 0.5; the
  manual controller's target (0.20..0.41 rad with the procedural noise) is
  tracked by the measured deck angle, the deck pitches up to Z.y 0.290 (16.9
  deg) on its back wheels (51 of 69 ticks on the tail wheels only) at 4.71 ->
  4.74 m/s and comes down when the stick is released (tick 220, Idle). The
  previous viewer reached the same graph state with the deck flat (Y.y
  0.99999).
- `scripts/pivot_left.txt` (at rest, left stick left then right): `Riding.
  KickTurn.Left` (B_BS_KICKTURN) at tick 80 with Balance 0.3 and Spin 0.39 ->
  0.75; the deck pops onto its back wheels (Z.y 0.222, 12.8 deg; 42 of 60
  ticks tail wheels only) and the manual branch of the heading torque
  (SpinVsSpeed, ManualSpinBlendSpeed) turns it +130.5 deg in 60 ticks;
  `KickTurn.Right` (B_FS_KICKTURN) at 180 turns it -124.1 deg. The speed
  model's manual spin term (SpinCorrectiveForce while 2580 < 30) rolls the
  board forward meanwhile (0.13 -> 1.02 m/s, 0.90 -> 1.63 m/s). The previous
  viewer: the same graph states, deck flat, heading turned 1.3 deg.
- Pushes (now the tag-3 force): one mongo push from rest reaches 4.84 m/s (the
  previous viewer's velocity change with the profile's linear drag: 3.54); the
  second push in `shuvit_push` 3.17 -> 6.43 m/s (was 1.97 -> 4.30). The ground
  drag is the game's (0 while riding, ManualSpinDrag in slow manuals, 1 when
  braking slowly); speed is lost through the speed model's surface friction.
- `scripts/carve.txt`: carving right turns the deck -60.9 deg (4.70 -> 3.98
  m/s; was -39.1 deg, 3.54 -> 3.18); below 4 m/s the left carve becomes a kick
  turn that now pivots +70.6 deg (it did not turn before, +0.4 deg).
- All scripts keep launches and landings (each lands the spawn drop once more
  than it launches) and 0 graph diagnostics: trick_tour 9 / 10,
  ride_ollie_kickflip 2 / 3, carve 0 / 1, shuvit_push 1 / 2, air_body_spin 1 /
  2, kickflip_camera 1 / 2, pop_strength 2 / 3 (was 2 / 5: two natural airs
  are gone), manual_roll 0 / 1, pivot_left 0 / 1. The wobble did not activate
  (its threshold is above the scripts' speeds). Mean |published Air184 -
  actual| on the trick tour 0.021 s (was 0.031).

`--host-air-owner` keeps the old owner and its HOST push / drag restore.
### Grinds

The TU3 grinds run from the game's own selection (2026-10-28; Rust reference
skate-game `physics/grind*`, `player_input/grind*`, `grind_world*`,
`air_trajectory/grind.rs`, skate-core `physics/grind_contact*`,
`physics/grind_forces*`, `air/trajectory/grind*`, read only):

- `grind_world.*`: the map's static grind provider. The `.skate` rails (native
  cubic payloads) and the WMET source identities (DebugViewer::map_rails /
  map_grind_extensions) build the Pegasus spline blob (82C1E568 / 82C1F098:
  chord D -> (A+B)+(C+D), near-vertical flag), one loose octree per source
  section (82AD6830 insertion, 82476158 LIFO query) and the bounded static
  query 82C1EAD8 (at most 40 primitives). University: 4,201 rails, 27,008
  primitives, 121 source sections.
- `grind_core.*`: the skate-core leaves: truck / deck / tip / inverted probe
  rectangles (82C1FDC0, 82C1FB98, 82C20130, 82C1F968), family admission
  (50-50 82D89150, boardslide 82D889A8, 5-0 82D89898, tipslide 82D89428,
  darkslide 82D88E88, entry kinds 82D886B8), the investigator 82D875A8,
  TweakGeometry 82D880D0, gravity relief 82D8ACF0, the jumper 82D739D8 /
  launch 82D73AB0, balance 82D86318 / 82D86808 / 82D86C88, engagement
  82D86DE8, one-truck control 82D89F58, the grind surface investigation
  82C20728..82C213F4 and landing orientation 82C21930, the trajectory grind
  acquisition (82D6A398, 82D6A168, 82D6A840, 82D6AF58), and the force /
  orientation / noise / slide / release leaves (82D3FA18, 82D3FD88,
  82D40080..401F8, 82D40290, 82D40890 with foot_ik interpolate 82BD3150,
  82D40580, 82D419A0, 82D3F850).
- `grind_game.*`: the grind line batches 82C20728 / 82E0AAD0 over the collision
  world (nearest hit, zero triangle fatness, face normal 82ACA4E0), the
  trajectory selector's GrindEvaluator (air_trajectory/grind.rs: 82D69D68
  nearest distance, acquisition, admission, trajectory adjustment and landing
  publication; KnownAir's selection locks onto the edge, Air 443 = selector
  9653) and the GrindManager: PreUpdate 82D8A828 in ProcessInput (permission,
  history, materials 82D89DC0, investigator, submitted surface probes) and
  PostUpdate 82D8AB08 first in PostInput (geometry, balance, engagement,
  controls, jumper; Processed1104..1519, 2476 jumper bit, 2468 bit 18).
- `grind_state.*`: the physical states 400..405 and Nonspecific 701: Enter
  82D3F318 (hook off, feet 19/15/20/16 collision off 82D91330, deck angular
  drag 0x40666665) / Exit 82D3F430, the common Update 82D3F4E8 (substate
  82D40AF8: pop with the grind jumper and SetVelocity on every part, entry
  velocity, the family contact bodies, the release bodies and tip nudge
  82D421B0), Nonspecific 82D42DF0, Fill 82D40EA0 (+ family overrides), the
  orientation RNG, the chromosome 82DEE508 with the 384 grind names 82DE6678
  and the contact conditioner 82DF0640.
- `grind_owner.hpp` + main.cpp `game_owner_tick`: the frame order above, the
  selection inputs 1248 / 1488 / 1516, the lab adapters (forces through
  `DeckLab::add_deck_world_force` = AddWorldForce 82C03F98, the hook
  transform with its angular-only / disabled modes, `set_angular_drag`,
  `set_grind_materials` = the zero grind triplet 82C090C0,
  `SkaterAssembly::collision_disabled`), the Fill's Air 442 / 128 pop
  publication, and after the solve the grinding 316 / chromosome / camera
  conditions read by the next graph tick. The graph skater runs
  UpdateGrindStates 82D8E3E0 (grind_forces/reckoning.rs) on the ground
  reckoning's filters and frames (PhysicalPhase::grind) and publishes the
  FilteredState grind, grind_physical, grind_conditions, grind_contact and the
  grind attribute subset (ExitGrind, GrabWorld, coffin, IsDark, GrindTrick,
  PhysGrind* scalars).

Verification: CTest `grind_vs_rust` replays the private recording
(research/private/grind-ref-stage: the read-only crates, the skate-game files
included verbatim by #[path], and a recording transcription of the grind state
glue over the original state / RNG / settings / Fill files) on University:
provider primitives and metadata (27,008) and 6,000 queries, 3,000 surface
investigations, 6,000 evaluator calls (1,029 grind targets), 16,800 manager
pre/post ticks (601 investigator candidates; valid after PostUpdate: 50-50
36, boardslide 220, tipslide 20, 5-0 204, backslash 16, no darkslide), the
force / orientation / interpolate / slide / release / launch / AddWorldForce
leaves, the RNG, names, chromosome and camera, and 36,000 grind state ticks:
167,195 records, 19,323,664 words, 0 mismatches.

Observed (`--advance-ticks 60`): `scripts/grind_ledge.txt` pushes north, ollies
at the round planter and the selector locks onto its ledge edge: STATE_SEQUENCE
100->103->201->401->403->701->200->201->100 (KnownAir -> GrindFiftyFifty at tick
421, `Motion.OnBoard.Grinding.FS_50_50.Cycle` / B_GRIND5050, 5-0 along the
curved edge at 452 with `Grinding.FS_5_O.Cycle` / B_GRIND5_O,
`Trick.TailTrick.Ollie.Takeoff.FromGrind` / B_OLLIE_G at 475 (still in 403), the
grind pop from the 5-0 at 479, Nonspecific at 481, PhysicsAir / KnownAir at 484
/ 485, landing at 516. Re-timed 2026-10-28, both crouches and ollies 11 ticks
earlier, for the BoardGround contact flags' ground speed model: at the old
timing the 5-0 reached the end of the edge at tick 472, before the ollie, which
then left from PhysicsAir 200 with a 1.9 m/s pop); `scripts/grind_rolloff.txt`
holds the 50-50 until the edge friction stops it (100->103->201->401->701->100,
exit at tick 548, then a 200 -> 100 roll-off hop at 555..562; unchanged). Both:
0 graph diagnostics, 0 unsupported requests. The seven older scripts are
unchanged (launches, landings, speeds and selected ids equal to the previous
build).

#### KnownAir grind air assist (GrindAirAdjust)

`grind_air_adjust.hpp` (2026-10-29), RECOVERED from the TU3 listing and
tu3-mapped.bin constants, settings from db.big; native VMX operation order, the
project's HOST IEEE estimates; no differential, not hardware verified (the Rust
skate-core physics/grind_air.rs was read for orientation only; it reads other
deck settings and limits differently). It turns and shifts the animated board
in the last frames of a KnownAir that locked a grind, so the board meets the
edge in the grind it is closest to:

- Start 82D34FE8 (KnownAir Enter 82D3544C, selector grind lock 9653): the
  acquired primitive (selector 2944 / 2960) and its landing orientation
  (selector 9568, 82C21930) become GrindAirAdjustIn; +288 started. KnownAir
  Update 82D35D28 activates it (+289) when KnownAir+212 latches (apex or
  FramesForGrindAirAssist); Exit 82D35978 clears both.
- Settings 82D72B40: physics_grinds_air (GlobalAttributeCollection +168),
  physicsdeck DeckMidLength / Hash_49F429AE2E66F063 / Hash_00E949F6D567BB10
  (+148), physicstrucks TruckZPosFront / TruckYPos (+220). Five deck-local
  contact points (centre, nose tip, front truck, back truck, tail tip) and seven
  grind types: 0 / 3 boardslide (centre, 90 deg), 1 nose tip and 2 tail tip
  (tipslide / backslash, 90 deg), 4 50-50 (front truck, 0 deg), 5 / 6 5-0 (front /
  back truck, 0 deg), each with its AngleRange*, MaxDist* x truck distance and
  AngleYAssist*.
- UpdateGrindAdjust 82D712E0 at ProcessData (Processed2476 bit 8 clear; zeroed by
  2480 bit 26, 2472 bit 15 or 2468 bit 3): the grind frames 82D718F8, ProjectPoints
  82D71430 (NumFramesToTest 8 board frames under the angular velocity, gravity and
  StompAccelerationAdjust; the deck heading to the rail per frame 82D71F40),
  SelectContactPoint 82D721A0 (where each point first comes down through the rail
  height, and its distance from the rail), SelectGrind 82D723D0 /
  IsThisGrindTypeWithinRange 82D724E8 (IsDark: type 0 only; else the first type 1..4
  in range wins, 5 / 6 the nearer; a boardslide keeps a previous tip type), the
  offset 82D72610 (MaxOffsetDeltaPerFrame / MaxOffsetDist) and UpdateAngle
  82D72810 (yaw about the grind normal to 90 / 0 deg with AngleYAssist, roll about
  the rail to the target orientation 82D71D50, the slide types' deck correction
  82D71BB0; MaxAngleDeltaPerFrame).
- Skeleton::UpdateGrindAirAdjust 82BDCFB0: the board offset transform (root x
  rotations about the physical board Z, the rail and the grind normal x inverse
  root, about the animated board position, plus the offset in animation space),
  both timers 15. UpdateSkateboardOffsetTransform 82BDD630 blends it to identity
  over the following 15 ticks and applies it to drive frame 0 (Skeleton12624:
  the board KnownAir's hook follows, the GroundAnimation / PhysicsAir hook
  targets, the is-animated Z.y) and to the IK targets (AddOffsetTransform
  82BF1C68). KnownAir 82D35D38: targeting a grind and adjusting disables the
  foot volumes 15..17 / 19..21 for 2 ticks (plants' SkeletonCollision countdown).

Dead in TU3 (not ported): the 82BDCFD8 branch that sets Processed2484 bit 15
and 2644 from GrindAirAdjustOut +49 / +52 (UpdateGrindAdjust never sets them).
The other board offset owners (UpdateOffboardAdjust 82BD8F10,
UpdateLandingOnSkateboardAdjust 82BDCC28, UpdateLandingAdjust 82BD9028) run
since 2026-10-29: see "Board offset owners" below (Skitching 82D4A0C0 is not a
viewer state). ProcessData's own DangerZone (82BD8CB0..8D2C, every tick
before the offset owners): |X.y| of the animated board (Skeleton12624, drive
frame 0) beyond 820C6AE4 (0.71) sets Processed2472 bit 15 on top of the graph's
DangerZone attribute, so the assist stops during a roll and every other reader
of the bit sees it (`--host-danger-zone`: the attribute only, the previous
behaviour). `--host-grind-air` disables the assist; `--grind-air-trace`
prints its selection per tick. Observed (trick matrix, `research/TRICK_PARITY.md`):
it engages 4..9 ticks before contact; bank coping now also reaches FS_5_O,
FS_FEEBLE and FS_NOSEGRIND, ledge 1504 reaches BS_SALAD / BF_BS_SALAD / BF_BS_5_O /
BF_BS_50_50 (all 18 cases bailed before); the planter picks the tail tip type but
lands FS_BLUNT as before; a quarter turn onto ledge 1504 with the board centre
about 0.3 m short of the edge reaches BS_TAILSLIDE (GrindTipslide 402,
`trick_matrix/tipslide_cases.txt`); no noseslide yet. Of the 37 scripts
only `boneless` changes (its planter 5-0 now rolls away instead of bailing).

HOST / not run: the grind Post
82D43098 wipeout checks and the grind wipeout requests (engagement reasons 9 /
13 / 14, leaving 17, slide rail 10) now go to the wipeout owner (see Wipeouts;
reported only with `--host-wipeout`), but the slide rail's Wipeout16 impulse is
not published (Processed2472 bit 11 / 816, MoveBoard: WipeoutGround applies no
board offset force); the collision response 82D944E8 (force 15 and its
prediction) in the grind substate and Nonspecific (no Processed736 collision
displacement owner); Nonspecific's anti-flip 82C075B8; the grind head tracking
(look-ahead); Grinds 322 has no producer (reset 0, as in the reference); moving
grind providers are absent (as in the reference). PhysicsAirSecondary 202
(GrindTrick) runs since 2026-10-29 (below); with `--host-grind-trick` it is
reported and the grind state kept, as before.

#### Grind tricks (GrindTrick 202)

`grind_trick.hpp` (2026-10-29), RECOVERED from the TU3 listing (the Rust
reference has no 202 state). A darkslide flip-out (the DarkSlideTrick graph:
`darkslideout_FS/BS straight / left / right`, any trick intent with IsDark in a
grind; it creates the GrindTrick attribute -> Processed2484 bit 20) makes
CalcSuggestedState pick 202 from the grind (82D8B784..B794) and keep it while
bit 20 holds, then PhysicsAir 200 (82D8B748..B758). Before, the viewer kept the
grind state under the flip-out animation and the board body went nonfinite (the
user's play test: FS darkslide on the bowl coping, flick out, exit 1).

- The state object: PhysicalPlayerHiLOD 82DB18A0 builds it inline at
  82DB2760..2824 (80 bytes, Player+1716, vtable 82327174; its allocation name is
  a second "PhysState_PhysicsAir" string, a copy-paste in the game). GetId
  82D33160 = 202, GetName 82D33168 = PHYSICS_STATE_GRIND_TRICK. No FillPhysOut
  (slot 9 is the empty 82B61BB8).
- Enter 82D335F8 = GroundAnimation's Enter 82D33BF8 (hook angular-only 82C05658,
  Wipeout mode 1 / balance 0, Skeleton16505) plus its own fields: +48 the
  animation velocity, +64 a no-contact tick count, +68 the airborne latch.
- Update 82D336F8: the count (Processed2468 bit 14 = Collision3477, wheels /
  trucks / deck in contact, 82DB4C74 and 82C03438..3468; four ticks without
  contact set the latch); the animation velocity = Skeleton11920 (the root
  before this update) x (the motion trajectory Skeleton12048's translation x
  60.0, a literal); Reckoning1200 (heading) = normalize(Skeleton12048 rotation x
  heading); GroundAnimation's reckoning (82D8E5C0 + 82D8C8F0); the animated board
  82BDDA10 with the FAST blend; UpdateSkateboard 82D33928: truck targets with a
  zero tilt (82C040F0), the surface wheel material (Processed2552), the collision
  response 82D944E8 (type 15) or else the linear drag 82D94A20. No foot forces,
  brake, friction or jump.
- UpdatePostPhysics 82D33A70: the GroundAnimation wipeout check 82D8F918 with
  the opposing-contact scale 0.5 once airborne, else 2.0; then, unless
  Processed2472 bit 15 (DangerZone), the deck body's velocity v becomes
  (v - p) + 1.26 a + 0.1 p, with a the animation velocity and p the part of v
  along a (0.9 x 1.4 and 1 - 0.9; 82098F70 / 8208EA90).
- Exit 82D33678: linear drag 0 on every part and the standard wheel material.
- The motion graph's filtered state: FilteredState::update 82DE5BA0 maps 202 to
  Air (82DE5F58..5F60 -> 82DE5DDC); the viewer had kept the previous category
  (grind), so the flip-out's end went back to the darkslide cycle instead of
  InAir.

HOST / INFERRED: the viewer runs the reckoning before its animation update, so
the heading turn uses the preceding tick's trajectory (one tick late, like the
KnownAir reckoning call); Skeleton12048 is taken as `pose_globals[0]` (the
viewer's trajectory bone, as the off-board motion velocity), with Skeleton12176
identity because every skeleton update ends by resetting it (RECOVERED for
82BDDA10 at 82BDDC38 and the Biped 82BDE2C0; INFERRED for the grind update
before the entry). Reckoning1136 = Processed528 (82D33898) is left out: 82D8C8F0
writes the same value from its input. `--grind-trick-trace` prints every update
(contact count, latch, animation velocity, deck position / velocity / up.y).
Repros: `trick_matrix/fix_cases.txt` `a_dslide_out_330` / `a_dslide_out_345`
(the darkslide cases plus an Ollie flick in the slide): before, a crash at the
flip-out (exit 1, `ERROR: Nonfinite board body state`); now 405 -> 202 (19
updates; the board turns from up.y -0.96 to +0.86, the latch sets after 4 ticks)
-> 200 -> 201 -> PhysicsGround, `Land.Normal.Spin` (B_LAND_NICE), riding away.

### Board offset owners (Skeleton::ProcessData)

`board_offset_owners.hpp` (2026-10-29), RECOVERED from the TU3 listing and
tu3-mapped.bin constants (settings: physics_animation/default from db.big, field
names resolved from the layout offsets); no Rust reference read; native operation
order, not hardware verified. ProcessData 82BD8918 runs, after this tick's
attributes (ProcessAnimAttributes 82BDA0D0), Skeleton12624 <- the record, the
DangerZone test and SkeletonIK::CalculateTargetTransforms 82BF1990, in this order:

1. UpdateOffboardAdjust 82BD8F10: in a 500 state other than LandingOnDeck 503
   (Processed2512 / 2508), the offset = SkeletonIK::GetIKHandToAnimHandMapping
   82BF1A78: the inverse of the hand's IK target bone ({Left,Right}Hand_Reparented,
   SkeletonIK+852 / 856 from Init 82BED688) times the hand's animated bone (part 3 /
   7's record bone, SkeletonIK+524 / 528 = Skeleton+4684 / 4700), both from the pose
   globals (AnimOutPhysIn+0); Processed2476 bit 2 picks the left hand. Both timers
   15, both set flags, so the carried board follows the animated hand and blends
   back over 15 ticks after the 500s. Measured: 1..4 cm, a few degrees.
2. Processed2476 bit 8 (OffBoard 316, can land on the deck): with bit 16 clear
   (OffBoard 315) UpdateLandingOnSkateboardAdjust 82BDCC28, with it set no owner;
   bit 8 clear: UpdateGrindAirAdjust 82BDCFB0 (above). 82BDCC28, while the published
   COM velocity (Skeleton16176) falls and Processed2480 bit 1 (OffBoard 318) is
   clear: InterpolateMatrix44Affine 82E0A570 (SLerp 82BD3150, the existing
   foot_ik.hpp port; translation linear) from drive frame 0 to the physical board
   (Processed64..127) in animation space (Skeleton11984), translated to drive frame
   0's position plus Processed864 (LandingOnDeckManager+176, the landing IK offset)
   rotated into animation space, its y the physical board's height above the
   animated one when positive (else 0); weight physics_animation
   Hash_6AEA4C4EFBBA747B (layout 96, 8 points: 1 at 0, 0 from 0.16) at Processed2832
   (OffBoard 32, the time to land). The offset = inverse(drive frame 0) x that,
   its translation y NEGATED (x Math::VECFLOAT_NEG_ONE 830BD4A0, -1 from 8216DEE0 at
   82F825F0: as in TU3), both timers 15.
3. UpdateLandingAdjust 82BD9028 (state Skeleton16512..16544; physics_animation
   LandingAdjust*): on a filtered-category change (Processed2524 = PhysOut_Filtered+0,
   82DB4D48) starts a spring on the COM height above the board: coffin bounce
   (InCoffin and air -> ground / the grind start), manual (air -> ground with
   Balance), ground (air or off-board -> ground with PlayingLanding, 2476 bit 28),
   grind (air -> grind without Grabbing). Start height = the physical COM above the
   deck part along Processed544 (SkeletonState 4464 - 3216), velocity = the COM
   velocity along 544 (the previous tick's for grind / coffin) in [-MaxVel, 0].
   Each tick (1/60 steps): K1 / K2 towards LandingAdjustDesiredCom 0.85 (Ground
   60 / 6, Manual 60 / 17.5, Grind 60 / 10; grind after 0.15 s towards the animation
   COM height at 0.01 a tick), velocity in [-8, 8] (ground [-8, 0]: the ground
   landing only compresses), height at least LandingAdjustMinYPos 0.5; coffin:
   CoffinBounceHeight(t / 0.04) x min(|v| / 5, 1) + 0.2. It writes only the
   translation y: (animation COM y (Skeleton10960 of the previous ProcessData) -
   board y - height) x blend (ground / coffin 1; ManualBlend / GrindBlend graphs),
   timer 15 (coffin 7; PrepareJump: 6 and stop). It stops when the filtered category
   changes, on Grabbing in a grind, after 1.5 s, when the ground type's animation
   COM rises after 0.05 s, after the coffin time, or below a 0.05 blend.
4. UpdateSkateboardOffsetTransform 82BDD630 (grind_air_adjust.hpp) applies it to
   drive frame 0 and the IK targets; then UpdateAnimRecord 82BEBF88 computes
   Skeleton10960 from the drive frames (frame 0 after the offset), and 82BD8DEC
   copies drive frame 0 to Skeleton11728, which UpdateRootTransforms 82BE0318 reads
   (11760 heading Z, 11776 translation): the viewer's skeleton root now uses drive
   frame 0 after the offset (before: the record's board part). The board target
   UpdateAnimatedSkateboard 82BDDA38 (and KnownAir 82BDE61C) builds from
   Skeleton12624 is stored at Processed+0..63 (82BDDB5C) and is what the wipeout
   deck error check 82D909B0 compares with the deck, so the wipeout view's board
   target also takes drive frame 0 after the offset (before: the record's). Part 0
   has record mass fraction 0 (research/PHYSICAL_SKATER.md), so Skeleton10960 is
   the graph's COM; the landing adjust reads the previous ProcessData's.

Observed (37 scripts, `--board-offset-trace`): every landing into ground starts the
ground type (the spawn drop too); its height compresses from ~0.73..0.89 m to
0.5 m and the animated board rises up to 0.29 m against the animation, so the
skater lands lower on the deck for ~15 ticks plus 15 of blending. Of the 37
scripts 22 change, all still exit 0 with 0 graph diagnostics and the same final
phase / state; by single flags: `hippy_jump` ends at 3.76 m/s instead of 4.18
(82BDCC28: the animated board turns onto the physical board in the last 0.16 s,
Z.y at the 503 -> 100 landing 0.0055 instead of 0.0203), `offboard_walk_remount` /
`offboard_throw_mount` (82BD8F10's hand offset still blending after the mount:
the board leaves the ground one tick earlier, 100 -> 200 -> 100 with an extra
landing instead of 100 -> 103 -> 100), `ride_ollie_kickflip` 0.86 m/s instead of
1.15 and `pop_strength` 2.27 instead of 2.35 (82BD9028), `surface_grass` /
`surface_water` wipe out on the same surfaces 18 / 1 ticks later / earlier, the
other off-board scripts and the remaining landings by mm / hundredths of m/s.
`--host-offset-owners` reproduces the previous logs (37 of 37); singly
`--host-offboard-adjust`, `--host-landing-on-board-adjust`, `--host-landing-adjust`
and `--host-root-board` (the root and the wipeout board target on the record's
board part). `--board-offset-trace` prints every owner write. Trick matrix
(research/TRICK_PARITY.md): the 30 flips and the 11 tipslide cases are unchanged;
of the grind sets 7 cases change: after a grind the ground landing compresses
instead of bouncing (bank_spin `b_246_0_m0.7_14`, ledge 1504 `x_n_70_R`, grind
`g_235_n` now FS_NOSEGRIND and rides out, `g_240_p` lands instead of wiping out;
`b_240_0_L18` lands switch after its FS_LIP, so its bounce back into
BF_FS_OVERCROOK / BS_FEEBLE, the matrix's only BS_FEEBLE, is gone; `b_246_0_m-0.5_18`
hops twice after its 50-50); the four darkslide cases still reach BS_DARKSLIDE_B
(`d_250_0_Kickflip_B12` wipes out after its run-out dismount). The root alone (without
the board target change) made every darkslide wipe out on its first 405 tick (the
deck error check against the record's board while the grind air offset still turned
the board), which is why the board target follows drive frame 0 too.

HOST / not run: Processed2768 and 2468 bits 11 / 12 (82BD8E14..8E50 read the
post-offset copy Skeleton11764; the viewer takes the board Z.y delta from the
record's board part and sets neither bit); Skitching 82D4A0C0; Processed2524 is the
viewer's FilteredState port (REF, graph_skater.cpp); Skeleton9680 (the record's deck
part) is the lab deck (deck mass frame identity, INFERRED as in PHYSICAL_SKATER.md);
the landing adjust state is kept across the viewer's teleports (82BE3508 leaves it,
as in TU3).

### Wipeouts

The TU3 wipeout owner runs on the physical skater (2026-10-28; Rust reference
skate-core `player/wipeout*`, `player/wipeout_state*`, `player/teleport_state.rs`,
`physics/skeleton_collision*`, `physics/board_ground*`, read only). Bad
landings, grind wipeout requests and body collisions now put the skater into
the game's states instead of being logged:

- `wipeout.hpp` (namespace `reference::wipeout`): the request accumulator
  (34 reasons, values, count, cooldowns 0.04 s initial / 0.4 s after a
  teleport, contact frames, balance, mode), IsWipeout 82DB9100 / IsRunout
  82DB9188 (one trigger of reason 2 (closing velocity), 10 (grind slide rail)
  or 24 with an upright skater, |up.y| > 0.81, is a runout), the checks Ground 82D8F9E0, GroundAnimation
  82D8F918, Air 82D90358 (bad landing 82D90D08: the landing-angle graph,
  MaxSpeedIntoGround, MaxSpeedIntoStairs on surface 8 / collision flag bit 31),
  air collision 82D8FEE8, plants 82D8FDC0, grind Post 82D43098 and the KnownAir
  upside-down check 82D36650; WipeoutGround 300 (Enter 82D3B5E8, Update
  82D3B9C8, Exit 82D3B990, post-physics 82D3ED30, Fill 82D3EEE8) with
  UpdateWipeout 82BDFA88 (root transforms 82BDFBE8, weights and targets,
  UpdateRagdoll 82BEB0C8), the root drives 82BEB790 / 82D3BE98, the contact
  responses (materials 10 / 11) and the recovery 82D3EAE0 / 82D3E980; the
  SkeletonController request gate (82D911A8) and the ragdoll joint limits.
- `skeleton_feedback.hpp`: SkeletonCollision feedback 82BD4A30 from the solved
  contact rows through the contact spy (82AE1608), the pose errors 82BEBEA8,
  the normal response 82BE2438 (filter 82BD5A00), the wheel line publication
  82C079E0 and BoardGround 82C07D20 (closing velocity, opposing contact,
  overall normal, collision flags); the travel angle 82C030B8 (Processed2736).
- `wipeout_owner.hpp`: every setting from db.big through StockCollections
  (physics_wipeout, physics_mode, physics_wipeout_control,
  physics_skeleton_drives / _joints, physics_skeleton, physics_collision,
  physics_reckoning), the ragdoll collision modes (requests 8..11 -> modes
  7..10: 82BE6D60 ragdoll masses / inertia / drags / FrictionRagdoll and Head
  materials, collision group 6, the board in group 7 while wiping out, mode 9
  group 7, mode 10 normal limits; SetUpNormal 82BE7280 at the teleport), the
  WipeoutGround prediction through the trajectory world query, the update
  order and Teleporting 702 (Enter 82D431D8 / Update 82D431F0 / Fill 82D43280).
- main.cpp `game_owner_tick` / `fixed_tick` (delimited `==== wipeout ====`):
  the Processed inputs, the post-physics observations in finish_skater order,
  the per-state checks, State 59 / 65 / 78 and the Wipeout300 Fill for the next
  graph tick; State65 -> MG OnBoard -> WipeOut (the graph's Wipeout attribute,
  Processed2468 bit 18) -> CalcSuggestedState 300; the recovery's State69 ->
  Processed2472 bit 18 -> Teleporting 702 -> the teleport (SetPhysicsState 100,
  ResetSystems, SetUpNormal). IsWipeout blocks the skeleton error correction
  (Skeleton16388 stays pending) and feeds the foot IK. `graph_skater.*`: the
  FilteredState categories Wipeout (300) and Teleport (702), no reckoning in
  those phases, the wipeout attribute subset (Wipeout, ControlledWipeout,
  WipeOutRecover, StrongWipeoutLegs / Arms, IsWipeoutPushOff(Impulse),
  IsStumbling, WipeoutControlX/Y, WipeoutGestureStickX/Y) and the zeroed truck
  steering of Enter. DeckLab / SkaterAssembly: collision groups, the board and
  per-part material overrides and the solved contact rows.

Verification: CTest `wipeout_vs_rust` replays the private Rust trace
(research/private/wipeout-ref-stage: the read-only crates through path
dependencies; 12,000 request cases, 7,800 WipeoutGround operations over 26
functions, 800 ragdoll drive builds, 500 contact responses, 600 collision
feedback updates, 4,000 contact spies, 4,000 BoardGround updates and the
stock settings): 29,701 records, 10,606,944 words, 0 mismatches. The drive
builds compare under the Rust interpolation policy (split mode-5 subtraction);
the viewer runs the native fused one. `wipeout_rust_tests` (unit checks from
the reference tests) and `wipeout_stock_settings` (db.big: MaxSpeedIntoGround
11.2 m/s, MaxSpeedIntoStairs 5 m/s, GroundMaxAngularDeckError 1.1 rad,
TeleportMinTimeForAutoReset 3.5 s).

Observed (`--advance-ticks 60`; re-timed 2026-10-28 for the BoardGround contact
flags' ground speed model): `scripts/wipeout_bad_landing.txt` ollies off the top
of the stairs west of the spawn (the turn toward the stairs is 37 ticks of
stick, was 41: the kick turn turns faster now); the board clatters down the
steps and the last impact goes into the stairs while rolling at 5.30 m/s: a
regional contact force of 5.46 over the air limit (reason 0 in KnownAir; the
earlier text here quoted reason 6, but the closing speed into the surface is 2.6
m/s, under MaxSpeedIntoStairs, so the stairs-speed check does not fire),
IsWipeout, 201 -> 300 at tick 441 (Motion.WipeOut.Air.Flailing -> BraceForImpact
-> RestAndRecover, ragdoll group 6 / board group 7, 1 ragdoll request), the
recovery's State69 after 4.77 s -> Teleporting 702 at tick 727 (Motion.Teleport,
checkpoint captured at 728), the teleport at 729, then riding again (200 201 100
103 201 300 702 100 200 201 100); 0 graph diagnostics. The window is narrow: 34
or 38 ticks of turn clear the steps and ride on, 35 and 36 wipe out on the
ground after landing (reason 16). The other scripts keep their state sequences
and final speeds with and without the owner. The demo
`push_ollie_kickflip_tre180` was re-timed: with its old timing the 360 flip
landed sketchy with one wheel on the planter's sloped edge (contact normal y
0.80) and the deck tipped off the edge, 1.109 rad from the animated board 4
ticks later (> GroundMaxAngularDeckError 1.1) and still rising to ~1.55: reason
3 -> WipeoutGround at tick 409 (it rode on before). The kickflip and 360 flip
now go 10 / 20 ticks earlier and all three land on the flat. `--host-wipeout`
reproduces the previous logs' sequences.

**Checkpoint history (respawn)** (2026-10-28, `respawn.hpp`, main.cpp `==== respawn ====`;
Rust reference skate-core `player/respawn.rs`, skate-game `physics/respawn.rs`,
`physics/offboard/contact_queries.rs`, `physics/input_teleport.rs`, read only).
Every completed tick (frame.rs `respawn::observe`, after the post-physics owners)
the history observes: the conditioner sample count since the last teleport, the
skeleton root and physical COM, State69, the state and its PreState count
(Player1312), Processed grind 1516 bit 27, the Biped contact correction, the wheel
surface vote (82C08818 over BoardGround's wheel contacts and wheel lines), the solved
deck (82C01BF8, flipped by 2468 bit 20, raised 0.2 m, turned to the travel heading
by 82591E30) and the effective skeleton root. History::observe (82BFB1E0 /
82BFB3F8) records a candidate after 120 samples, at most every 21 ticks, 1.5 m away
from every entry, in 100 / 104 after more than 15 state frames on an allowed
surface (score 100 / 50 / 20 by category) or in 500 / 502 without the contact
correction, when the scene accepts it: no authored static edge within 0.3 m
(82C1EAD8; the retail University world has none) and ground under it (82BFBC18:
a 10 m ray from 0.1 m above, normal y >= 0.75, drop <= 1 m, not surface 5 / 6 / 9 /
12 / 13, the 0.5 m capsule 0.4 m above clear). Settings from db.big
(Hash_12B64C0E804B0853: height 0.4, radius 0.5, drop 1, normal y 0.75, minimum
frames 15). Teleporting 702's actor request (82592518) takes History::automatic
(82BFC9B0): the current COM with the last riding orientation if the scene accepts
it there (on surface 8 the y snaps to the ground and the checkpoint is off board),
else the best history entries (newest wins ties; the newest -100, older than five
-200; a selected entry is removed), else the newest / initial entry; its stance
goes to ResetToGivenStance (82592C08). The reply (825926F8) is the next input's
Processed1536 / byte 1600 / 2468 bit 1; 702 captures it (next state 100, or 500 for
an off-board checkpoint) and the teleport (input_teleport.rs reset_player) puts the
deck on horizontal_spawn(matrix) (At flattened, +0.1 m, the switch flip matched)
through BoardRuntime::reset_physical (authored parts, cleared rates,
set_board_transform). The physical skater is reset to the animation pose at the new
root (update_teleport's reset_physical_pose -> reset_to_animation 82BE27B0) and the
root derivative restarts there. update_teleport runs after the player's
ResetSystems 82DB92D0 and the real ProcessData (skeleton_input_teleport.rs), so the
pose is the post-reset graph's: the viewer's teleport input still carries
Motion.Teleport and returns before the solve, so the pose reset waits for the next
graph tick (`respawn_pose_reset_pending`, before that tick's solve). An off-board checkpoint's State8 500 reaches
Processed2496, and State77 (82DB78A8..78DC: three dismount-request publications)
makes the graph dismount (Motion.Dismount.Ground.SpawnDismount, the stock respawn
dismount); the reset continuation itself enters 100, as the reference's
enter_after_teleport does for the automatic reply. `--host-respawn` keeps the old
reply (the viewer's reset spot, on the board, dropped like T).

Verification: CTest `respawn_camera_vs_rust` (private harness
`research/private/respawn-camera-ref-stage`: skate-core History and a copy of
respawn.rs with two accessors, checked step by step against each other, the
skate-game scene / probe query / teleport spawn copied verbatim, the University
world and the offboard harness's variant (9,600 static edges, pools, matching groups,
island flags 3) and park worlds): 2,700 probe queries, 2,700 ground and 1,800 edge
predicates, 4,000 each of heading / flip / horizontal_spawn + match_board_stance,
62 history sessions (18,513 observations with 373 insertions, 635 recording_due,
197 inserts, 743 automatic selections, 307 of them at the current position) and the
settings; with the camera records 90,548 records, 2,433,682 words, 0 mismatches.

Observed (`scripts/wipeout_bad_landing.txt`): nine checkpoints are recorded on the
way to the stairs (one every 21..26 ticks, score 100); the bail ends at the bottom
of the steps, and 702's request takes the current position (the ragdoll COM at
272.89, 73.50, -428.97 on the stairs, surface 8, so off board) with the last riding
heading (-86 deg); the deck is placed 0.1 m above it, 702 publishes next state 500,
the teleport enters 100 and State77 dismounts (SpawnDismount, 100 -> 500 two ticks
after the teleport), and the skater stands on the steps holding the board
(Locomotion.Stand.WithBoard): selected ids ... 201 300 702 100 500 (before the
port: 300 702 100 200 201 100, the T-style drop riding away; `--host-respawn` gives
that sequence). Fixed 2026-10-28: the port first reset the physical skater to the
teleport tick's Motion.Teleport pose, so the next tick's riding pose moved the COM
0.23 m and the Biped Ground entry started the controller at ~13.8 m/s (sprint,
launch, BipedAir wipeout reason 31); with the post-reset pose the entry velocity
is (0.007, -0.29, -0.005) m/s.
The other 33 scripts log identically up to SCRIPT_DONE with and without
`--host-respawn --host-offboard-camera` (the RESPAWN / camera lines aside; 0 graph
diagnostics in all 34); none of them reaches 702.

HOST / not run: (respawn) the scene's location / occupants predicates are true (normal
world, no living-world actors, as the reference), no alternate world, and the foot
surface records Processed2596 / 2600 are 0 (the reference has no producer), so
off-board candidates score 0; the request_teleport path (more than 300 air frames)
and T still reset like T (they bypass 702); the rest of update_teleport (its
GeneralUpdate with the teleport flag, the IK / pose-error / collision-mode resets)
is not run, and the extra COM followers 24 / 25 are put at the targets' COM frame.
(wipeout) 702 runs no skeleton update (the ragdoll holds for its two ticks) and its
State61 is not published (its State8 is, as Processed2496); the KnownAir apex latch of the
upside-down check (water / special surfaces, Processed2488 bit 30 / 2924, are REF
since the surface port, see Surfaces); the living-world
push (2468 bit 2 / 1520) and the interaction probe (1792); MoveBoard (2472 bit
11 / 816, the grind's Wipeout16 impulse is not published; WipeoutGround
throws if it ever appears); the skeleton controller's ground / air driven
requests and the skateboard controller's partial-ragdoll request (State63 is
the off-board owner's; BoardGround's wheel angular drag is now written by the
wall ride's riding outputs); the
C++ contact bodies carry no feedback subscription (contact word 11 bit 3), so
the owner sets it on its observed copy of the solved rows; Exit restores the
lab's standard wheel material (not the profile's); WipeoutGround's target 1 /
COM lift start at 0 (the riding targets carry no COM lift). (Corrected 2026-10-31:
the off-board states run now, so a runout plays Dismount.Ground.Runout and goes to
BipedGround 500 by the graph attributes, as TU3 does.)

**Bail camera and the bail's left stick** (2026-10-31, `==== bails ====`, from the
TU3 listing; every address in research/BAILS.md). The audit of the whole bail path
against the listing (requests, IsWipeout / IsRunout, WipeoutGround 300, the drive
weights, the recovery, Teleporting 702, runouts) found it matching; two pieces
were missing:
- The camera graph's first state, WipeOut (IsWipingOut = State59): Freefall ->
  `wipeout` (in 0.1), the body tweaks (the latched Wipeout300 profile, Animation148)
  -> `wipeout_cannonball` / `_judokick` / `_swandive` / `_torpedo`, SlowMo (HOST
  false: no Hall of Meat bone scorer) -> `wipeout_slowmo`. While State59 the subject
  root is the effective skeleton root (82DF80D8; the wipeout root keeps it on the
  ragdoll) instead of the deck, and during 300 Air452 / the predicted impact feed the
  follow compass. So a bail now pulls the camera back to 3.4 m, 35 deg up, following
  the skater's COM, instead of chasing the flying board at 1.8 m. The HOST "jump >
  2 m" camera reset skips the tick where the followed point switches between the deck
  and the wipeout root (TU3 resets only at TeleportPlayerNow). `--host-wipeout-camera`
  keeps the old camera.
- State+83 (Wipeout300 Fill 82D3EF84; FootPlant Fill when its 626 || 627, 82D7112C):
  with State75 clear, PlayerUI 82898B80..8BE0 remaps the left stick camera-relative,
  as off the board. The bail's WipeoutControlX / Y (profile input, tilt, air control,
  push-off) now follow the camera; before they were raw stick axes used as world X / Z.
  `--host-state83` keeps the raw stick.
Check: `--camera-trace 1` on a 9 m drop shows `wipeout state=WipeOut.Freefall` from
the bail tick, distance 2.0 -> 3.4 and elevation 5 -> 35 deg over about a second, then
`bl_chase` at the teleport; the manual bail chord (LT + RT full, LS + RS) in the air
with the left stick held gives different hips paths with and without `--host-state83`.

### Wall rides

The TU3 wall ride runs from the game's own selection and contact response
(2026-10-28; Rust reference skate-core `physics/board_probes.rs`,
`riding/ground_contact_response.rs`, `physics/board_ground.rs`,
`physics/board_toolkit.rs`, `physics/contact_feedback/board_reports.rs`,
`riding/grounded/state/board.rs`, skate-game `physics/riding_outputs*`,
`ground_runtime/launch.rs`, `ground_exit.rs`, `player_state/*`, read only). There
is no dedicated input: an ollie toward a wall lets the trajectory selector score
the wall (AddWallRideScores, already ported), KnownAir carries the board onto it,
PhysicsGround rides it and the contact response jumps off it.

- `wallride.hpp` (namespace `reference::wallride`): the wall line 82C01F10
  (Skateboard UpdatePostPhysics 82C02158: Processed2508 100 / 101, |Processed464.y|
  < 0.5, Processed544 . 464 > 0.71, Processed2752 > 0.01; from 0.05 m off the wall
  at the input-phase deck position Processed112, 4 m down the wall plane), queried
  as StartBoard's sixth line (zero radius, static world: `TrajectoryWorld::
  thin_line_hit`, which now also returns the hit point) and published as 82C079E0
  publishes (a miss keeps the previous point / normal / surface); the contact
  response 82D93DF0 (physics_feet WallRide*: the tag-16 anti-gravity force
  WallRideAntiGravityVsTime(time on ground) x toolkit mass x Processed2648, and
  the auto jump when the floor is not parallel to the wall and the predicted
  height, floor distance + vertical velocity x WallRideVelTimeToConsider, is below
  WallRideAutoJumpHeight, the signed ground time is past WallRideMaxTime, or the
  contact has just begun); the wall-jump packet (GetLaunchInfo's fill with both
  velocities replaced by Ground+2688 and byte 268 set); the Ground Exit restore
  82D37BAC..82D37C30; the toolkit's filtered normal (PrepareBoardToolkit 82C013F0,
  retained 192 -> Processed576, the pop's filtered ground normal, previously world
  up); the board contact reports (board_reports.rs collect over DeckLab's solved
  rows); and `RidingOutputs`: BoardGround 82C07D20 after each solve with the
  wheel lines, the velocity history and the wheel angular drag (82C08634, inertia
  +36 of wheels 0..3: 0 in contact, 0.04 x 60 while the board wipes out, 0.006 x
  60 off the ground), its teleport reset (Board 82C0D680) and Skateboard Reset
  82C060B0.
- main.cpp (delimited `==== wallride ====`): the toolkit normal and this tick's
  Processed values at ProcessInput; the wall query with the other StartBoard
  lines; 82D93DF0 inside UpdateSkateboard 82D38800 (`GroundServices::
  contact_response`: Processed464 / 544 / 400, toolkit mass, 2648, 2652, 2556);
  its animated branch (`GroundServices::animated`: 82C04168 on every part,
  SetLinearDrag 0, TrajectorySelector Launch 82D67848 + Update 82D68800 with
  Processed404 = the jump's vertical velocity); Ground Exit's restore; Ground316
  (Ground+2720, the wall-ride exit) and Air 444 (the selection's wall ride) in
  the PhysOut; Ground316 -> PostInput's state-frame reset (Processed2572 = 1, so
  CalcSuggestedState leaves PhysicsGround for KnownAir / PhysicsAir); after the
  solve BoardGround with the wheel drag writes and the wall line for the next
  tick. `graph_skater.*`: BoardGround's wheel / overall normal replace the HOST
  contact means (`set_board_ground`: Processed464 for the ground reckoning, the
  speed-and-slope factor, the push / brake and riding conditions' Ground80, the
  landing quality's Collision+32), FilteredState 100 with Ground316 -> Air, and
  prelanding Air 444 (the prelanding override 825954C0).

Verification: CTest `wallride_vs_rust` replays the private Rust trace
(research/private/wallride-ref-stage: the read-only skate-core functions, the
skate-game launch packet included verbatim by #[path], transcriptions of the
probes.rs wall half, the ground_exit.rs restore and the settings loader, and a
cropped University world of 13,120 triangles for the probe composition): stock
settings, 40,000 wall lines, 4,000 probe-record sequences, 60,000 contact
responses (31,155 active, 17,033 auto jumps), 20,000 filtered normals, 5,000
launch packets, 10,000 exit restores and 6,000 three-tick probe compositions
against the world (8,254 floor hits): 145,001 records, 2,119,740 words, 0
mismatches. `wallride_rust_tests` ports the reference unit tests;
`wallride_stock_settings` loads db.big (WallRideMaxDotFloorWall 0.5,
WallRideFootForceTime 0.09 s, AutoJumpHeight 0.6 m, MaxTime 1 s,
VelTimeToConsider 0.25 s, AutoJumpYDownScalar 0.66, AutoJumpForce 3 m/s,
AntiGravityVsTime 0.1 -> 0 over the first 0.1 s; MaxAllowedGroundNormalFromUp
80 deg). The BoardGround update itself is covered by `wipeout_vs_rust`.

Observed (`--advance-ticks 60`; re-timed 2026-10-28 for the BoardGround contact
flags' ground speed model, see "Board contact publication"):
`scripts/wallride.txt` kick-turns ~8 deg right (9 ticks of stick; the kick turn
now turns about twice as far: 13 ticks gave ~16 deg instead of ~8 and missed the
wall), pushes twice (6.15 m/s) past the planter toward the curved retaining wall
NNW of the spawn and ollies about 2.3 m before it (crouch at script tick 545,
pop at tick 648 = 23 ticks earlier than at the old 5.8 m/s). The selector scores
the wall (Air 444, landing normal -0.628, 0, -0.778; the wall is 3.4 m high
there), KnownAir carries the board onto it (a first touch at 652 bounces 201 ->
100 -> 200 -> 201 again) and PhysicsGround takes over at tick 673 with the
BoardGround wheel normal on the wall; the wall probe finds the floor 1.07 m
below, 82D93DF0 applies the anti-gravity force (11.3 -> 0 N over 0.1 s) for 12
contact ticks (675..686) with the deck on the wall (deck up Y ~0) while the
stock riding animation plays in the wall's reckoning frame, then auto-jumps at
tick 686 (predicted height under 0.6 m): wall-jump velocity (-4.61, -1.08,
-0.14), FilteredState Air (MotionGraph InAir), KnownAir at 687, and a landing at
tick 703 (Land.Normal.Spin, B_LAND_NICE); it then rolls into the wall's curve
and slows to 0.47 m/s. State sequence 200 201 100 103 201 100 200 201 100 201
100, 0 graph diagnostics. The window is narrow (crouch and pop 22..24 ticks
earlier than the old timing ride the wall; 21 or fewer and 25 or more end in
WipeoutGround 300). With `--host-wallride` (no riding outputs, so also the HOST
board contacts and the old 5.8 m/s ground speeds) the same script rams the wall
on the ground and wipes out (100 -> 103 -> 300, reason 20, tick 646): no wall
ride.

The other 21 scripts keep 0 graph diagnostics; `--host-wallride` reproduces the
previous binary's logs exactly. With the feed, 16 keep their state sequences
(final speeds within a few cm/s, except where the board stops at a balance point:
grind_rolloff's roll-off from the planter ledge ends at 0.02 m/s, was 1.78);
the five that change all ride over the round planter's ledge or the stairs, where
a few-mm difference decides which edge is touched first: carve_after_Ollie's ollie
lands straight into the planter grinds (201 -> 403 -> 401 -> 403 -> 401 -> 403 ->
701 -> 100; it landed and then grinded the same ledge), carve_after_PopShuvit adds
a 200 -> 100 roll-off after its two grinds, grind_ledge re-grinds once more
(401 -> 403 -> 701 -> 403 -> 701 -> 200 -> 201 -> 100), pop_strength's last roll
grinds the ledge (401 -> 701 -> 100 instead of a 200 -> 100 natural air), and
wipeout_bad_landing loses a 200 -> 100 bounce on the steps (the reason-6 wipeout
and the Teleporting recovery are unchanged). The physics changes behind them,
measured one at a time: the wheel angular drag (the profile leaves the wheels
at 0; BoardGround now writes 0.36 to any wheel that was off the ground for a
tick, e.g. after the spawn drop: 0.1597 vs 0.1615 m/s at tick 24), the BoardGround wheel normal (per-wheel
highest contact normal plus close wheel-line normals instead of the mean of all
contacts: 3.2603 vs 3.2596 m/s in a push) and Processed576 (pop velocities
within 0.0003 m/s).

HOST / not run: the deck probe (StartBoard's fifth query; no consumer in the
reference); SlideGround 101's wall riding (no slide owner in the viewer; the wall
line admits state 101); the probes' dynamic-object queries (static world only, as
the reference); the wall line uses the viewer's input-phase deck translation for
Processed112 and out.reckoning_up for Processed544 (the conventions of the other
ports); the wipeout owner keeps its own BoardGround instance (identical inputs;
only the riding outputs write the wheel drag).
### Slides and reverts

The TU3 power slide (SlideGround 101) and revert (RevertGround 102) owners run
on the game's selection (2026-10-28; Rust reference skate-core
`player/slide_state`, skate-game `physics/revert_state.rs`,
`physics/slide_state*`, `ground_runtime/pumping.rs`, read only). Before, the
selector's Processed2732 / 2744 inputs were the HOST neutral 0 and the states
were never selected.

- `slide_revert.hpp` (namespace `reference::slide_revert`): RevertState (Enter
  82D43488, the delayed velocity capture and travel sign, the remaining-angle
  correction 82D43800 with the stock speed curve, tolerance curve and gain, the
  duration end) and its stock layout 018E8A2E5028AB3F; the revert pumping deck
  angle (update_revert 82D435FC..36A0: |(|angle(deck Z, Reckoning up)|) - pi/2|,
  0 with a Balance); `revert_board` (correction, AntiFlip 82D94190, CalcPumpForce
  82D933D0, CalcManualEffect 82C047F0); SlideState (Enter 82D3A700 / Exit
  82D3A828), the angular correction 82D3AB14..AE4C, the sliding force 82D925E0
  (tag 9), the two foot-force factors 82D3AEC0..AF10 and `slide_board`
  (UpdateSkateboard 82D3A900 after its steering prefix: manual with powersliding,
  correction, manual x PowerSlideScalar, foot forces 4 / 5, sliding force);
  SlideStock (physics_slide, physicswheels, physics_manual and the five
  physics_surfaces power-slide curves and wheel materials). Every setting comes
  from db.big through StockCollections.
- `graph_skater.*` (delimited `==== slide/revert ====`): the kind-0 attributes
  Slide (Processed2732 = -Slide) and the ProcessAnimAttributes accumulator's
  Revert / RevertDir (Processed2744 = RevertDir, default 1, only with Revert;
  RevertDir sets Processed2472 bit 21); PhysicalPhase `slide` / `revert`: the
  ground reckoning with the deck heading (Slide Update 82D3A890 -> 82D8C8F0),
  the Slide state's own SteeringTilt pair (no SpeedWobble; Enter / Exit set 1 /
  0) then the truck targets, no steering in the revert (targets hold), the revert
  pumping (controller Update with Processed2604), the spin pair cleared by Slide
  Enter and by Ground Enter after either state. `riding_reference.hpp`: the
  pumping Update takes the caller's timestep (the ground keeps 0x3C888889).
- main.cpp (delimited `==== slide/revert ====`): Enter / Update / Exit in
  frame.rs order, the skeleton ground update and error capture as for
  PhysicsGround, the hook off (Enter disables the board animation), Fill State66
  (revert active) -> the next tick's Processed2472 bit 21 (publish_post_skeleton
  replaces a set RevertDir bit), Slide Fill State84 (wall riding) -> the signed
  ground step, the Ground wipeout check as their Post, `--host-slide-revert`.
- Collision 3475 / 3472 (Processed2468 bits 16 / 17) are REF while the completed
  tick ran RevertGround: the deck / truck parts of the wipeout owner's BoardGround
  82C07D20 (positively loaded reports). The viewer's general stand-in is the lab
  narrowphase list, which also holds unloaded speculative deck / truck contacts
  during ordinary riding; with it RevertGround's exit (2468 bit 16 -> 100) ended
  every revert after one tick.
- Inputs: the power slide is the left stick held back-left / back-right at full
  deflection above slide_speed_threshold 1 m/s (input listener 825999F0,
  riding_intentions.rs: magnitude > 0.9, RightSlideStart / LeftSlideStart within
  0.91 rad of straight back, the continuous RightSlide / LeftSlide values; the
  MotionGraph's Sliding.Right / Left with CanEnterSlide and CreateSlide). The
  revert is the left-stick gesture SlideFs180 / SlideBs180 (skaterls.pat: a
  half circle through the back of the stick) in Riding.Turning.Idle or a slide
  (MotionGraph Revert.Fs / Bs, B_FS_REVERT / B_BS_REVERT, RevertDir -1 / +1).
  The scripts' `lflick NAME [FILE]` replays a left-stick pattern (default
  skaterls.pat).

Verification: CTest `slide_revert_vs_rust` replays the private Rust trace
(research/private/slide-revert-ref-stage: the read-only crates through path
dependencies, the crate-private skate-game pieces copied verbatim; 28,000
revert corrections, 5,000 revert Update sequences, 7,000 revert pumping
sequences, 28,000 angular corrections, 28,000 sliding forces, 5,000 Slide
Enter / Update / Exit sequences with the steering prefix, the stock settings
line against db.big): 101,001 records, 5,499,924 words, 0 mismatches.
`slide_revert_rust_tests` (the Rust unit tests of both modules) and
`slide_revert_stock_settings` (revert gain 0.06, delay 0 s, duration 1 s;
AngularForceScalar 0.04, PowerSlideForceYOffset -0.12, PowerSlideScalar 1,
smooth Powerslide_YawStrength 1 / YawDamping -0.05).

Observed (`--advance-ticks 60`): `scripts/powerslide.txt` pushes, then holds the
stick back-right: MG Sliding.Right.RightSlide (SL_FS_INTO, SL_FS_CYC), 100 ->
101 at tick 211 (Processed2732 -0.41), 44 Slide updates, the deck turns 127 deg
while it runs 23-25 deg across its travel, 3.57 -> 1.88 m/s (3.48 -> 1.87 before
the BoardGround contact flags); the release ends Slide (2732 = 0) -> 100 at 255,
then SL_FS_OUT. `scripts/revert_after_180.txt` lands a 180 riding fakie, then
SlideFs180: MG Revert.Fs (B_FS_REVERT) at 334, 100 -> 102 at 337 (direction -1),
the deck turns 171 deg in 23 updates (3.13 -> 1.85 m/s), the owner completes on
its tolerance curve, State66 clears 2472 bit 21 and the selector exits normally
-> 100 at 360 (state sequence 200 201 100 103 201 100 102 100); 0 graph
diagnostics in both. The gesture was moved 12 ticks earlier (2026-10-28): with
the ground speed model the fakie roll ends in Turning.Switch.NoPush (the board
flips under the skater) 75 ticks after the landing, tick 343, and Switch has no
Revert transition, so a gesture at the old 344 never reverted. The 21 older
scripts produce identical logs (every line up to SCRIPT_DONE) with and without
the owner, and `--host-slide-revert` reproduces the previous binary's logs.

The power-slide surface (Powerslide_YawStrength / YawDamping) and wheel
material are Processed2540 - 1's (see Surfaces; smooth with `--host-surfaces`).
HOST / not run: no BoardProbes
wall-contact record, so 82D93DF0 returns the reset response (no wall riding,
no Slide wall launch 82D3AB10, a zero tag-16 force); the collision response
82D944E8 answers from the skeleton collision publication (see Ground riding,
"Collision response"; never with `--host-skeleton-collision`); Processed2472 bit
16 (the revert's intentional pumping) has no producer (the reference publishes
none either); Skeleton16505 has no consumer; the reckoning, steering prefix
and revert pumping run in the next graph tick (the viewer's order for every
state, so a 100 -> 101 / 102 change runs that tick's PhysicsGround prefix);
Collision 3475 / 3472 are REF in every state since the board contact
publication below (the RevertGround-only override is now the same value).

### Board contact publication (Collision 3296..3299 / 3472 / 3475 / 3477)

Skateboard::FillPhysOut 82C02A80 (skate-core `physics/board_input_output.rs`)
publishes BoardGround 82C07D20's per-part in_contact, i.e. the positively loaded
contact reports of the completed solve: wheels 0..3 -> Collision 3296..3299 and
the wheel count (Processed2556), the trucks -> 3472 (Processed2468 bit 17), the
deck -> 3475 (bit 16), any of them -> 3477 (the filtered state's
anything_in_contact). Since 2026-10-28 the viewer feeds all of them from the
riding outputs' BoardGround (`board_part_contacts` in main.cpp, `BoardGround
Observation::part_contact` in the graph skater): ProcessInput's 2468 bits, the
wheel count and time without wheels, the 2472 wheel bits 27 / 26, the grind
manager's wheel contacts, the foot IK's board contact flag 868, the gameplay
wheel / trucks-or-deck contacts, the dynamic normal and FilteredState. The old
stand-in was the lab narrowphase list, which also holds the unloaded speculative
deck contacts of ordinary riding, so 2468 bit 16 was always set and the
PhysicsGround speed model (UpdateSpeedModel 82C04F68 runs only with `(2468 &
0x62010000) == 0`: surface friction, slope gravity, no-input and manual friction,
tag 6) never ran. `--host-board-contacts` (and `--host-wallride`, which has no
riding outputs) keeps the stand-in; with it every script reproduces the previous
logs.

Effect with the speed model running: every ground speed changes (carve ends at
3.26 m/s instead of 3.50, steer_left 0.25 instead of 0.85, pivot_left 0.61
instead of 1.59) and landings settle sooner (trick_tour's
KnownAir -> PhysicsAir -> KnownAir re-launches mostly become clean 201 -> 100
landings). Scripts timed on the old speeds drifted; HANDOFF section 1 (2026-10-28,
branch retime-scripts) lists the ones that were re-timed: revert_after_180,
wallride, wipeout_bad_landing, grind_ledge, footplant.
### Plants

The TU3 plant states run on the physical skater (2026-10-28; Rust reference
skate-game `physics/boneless.rs`, `plant_skeleton.rs`, `footplant*`,
`handplant*`, skate-core `air/known/footplant.rs`,
`physics/skeleton_air_frames.rs` update_plant_roots, read only). The state
selector already chose them (state_selector.hpp); the viewer used to report the
request and keep its state. `plants.hpp` holds the pure updates, main.cpp's
"==== plants ====" blocks the lab / skater glue:

- **Boneless 602** (vtable 82327434): GroundAnimation 103 -> 602 on
  AnimSkateboard (Processed2480 bit 14, the B_*_BONELESS / FASTPLANT clips).
  Enter 82D4C900 sets the hook (animated, linear HardDrive Globals12 / 912,
  82C0D5C0 angular soft; `DeckLab::hook_enable_linear_and_angular_soft`) and
  anchors the planted toe (Processed2468 bit 26: right toe 19, else 15) at its
  last physical position. Update 82D4C9B8: the plant skeleton on that toe, the
  foot held as an external IK target with its three volumes out of collision for
  3 frames, and on FootJump (2480 bit 13) the launch 82D4CB18 / 82D4CC18: the
  four Hash_CCB95A83C78B4FF9 curves turn the prepared jump velocity (Processed704)
  into the start velocity (10 m/s change limit, 1.92 m/s forward floor along
  Processed224) from the toe height + 0.25 m, then the trajectory selector
  Launch + Update -> KnownAir 201. The root pins this tick's animated toe
  (`out.parts[toe]`: ProcessData 82BD8918 refills Skeleton+12624 before the state
  update, 82BDEEB8 reads it), not last tick's IK'd drive frame, so the entry tick
  jumps the board and skater like TU3 (the Bean Plant = BS Boneless ledge pop,
  research/BEANPLANT_LEDGE_POP.md); `--host-plant-drive-bone` keeps the old anchor,
  `--plants-trace` prints PLANTS_ROOT.
- **FootPlant 601**: KnownAir's update_footplant 82D36728 (OneFootAir 2480 bit
  26, no body flip, more than 0.1 s in state) runs the FootPlantManager
  prediction 82D6FD60 (a physical toe outside DeckBB), lock 82D6F5F0 (the launch
  direction limited to 35 deg about the current down) and pose 82D6F910: the
  1 s, 0.04 m trajectory world query of the predicted foot, the nearby grind
  edges 82D6FBB0 (ledge filter 82C1F310, descending plane time), contact
  activation at 0.11..0.3 s, FootPlanting (2480 bit 23) requesting the local
  foot target 82D70070 and the perform test. Fill 82D71040 publishes Air 447 /
  448 -> 2480 bits 25 / 24: KnownAir -> 601. Enter: hook angular-only, the four
  foot volumes out (82D91330), Start 82D704B0 (the radial release curve and its
  collision frames); Update 82D70E40 moves the plant COM along the curve
  (BodyAdjustX / Z, 82D70CE0) with the planted foot held, and launches from the
  foot (+0.2 m) at the end; 601 leaves when 2480 bit 24 clears. Post-physics
  82D4C6D8: 82D8FDC0 and the descending / horizontal speed requests 6 / 23.
- **HandPlant 600**: in PhysicsGround with GrabWorld (2476 bit 22) the
  HandPlantManager query 82D38430 (ascending above the minimum speed on a slope
  over 45 deg, |Ny| <= 0.95; PositionSelector 82D63D40 over the provider's grind
  edges, the velocity window 82D64420 and the clipping 82D651E0, the direction
  hint) and 82D37F38 (grind_surface investigate / prepare, Launch 82D613B0: apex,
  trajectories, frames, flags 0x80000000 | new | front | committed); 2476 bit 0
  (Air 446) with the committed bit (2480 bit 30, two wheels or fewer) or no
  wheel contact selects 600. Enter: hook angular-only, the entry trajectory and
  the outgoing selection 82D66318 / 66948 (six recorded trajectory queries).
  Update 82D4C3D8: the hands out of collision for 2 frames (82D91298), the time
  warp / apex estimate, the plant COM / up / heading 82D625C0 (curve 82D62408,
  frame blend 82BD3150), Reckoning::update_plant 82D8E1C0 (made by the next
  graph tick's reckoning, like KnownAir's), the hand IK 82D633B0 / 82BD9728 and
  the plant skeleton. State 74 (continuation) -> 2480 bit 31 keeps it; the
  filtered category is Air for 600 / 601.
- **Plant skeleton** (82BDEC48 / 82BDF090): update_plant_roots 82BDEEB8 (the
  bone or the record COM at the world anchor, heading kept), the board target
  through the fast physics-to-animation blend on the hook (82C041C0), the COM
  plants' board velocity 82C04270, then the skater placement (GeneralUpdate:
  IK and drives). The SkeletonCollision disable counts (collision_mode.rs) tick
  after the solve (82BD8364).

Published: the AnimSkateboard / OneFootAir / FootPlanting / NewHandPlant /
AnimCommittedHandPlant flags and BodyAdjustX / Z (extended_attributes.rs, every
non-contact attribute kind), Air 446 / 447 / 448, the committed and State 74
bits, and the graphs' Air 324 / 320 / 448 / 212 / 208 (gameplay conditions
IsHandPlanting, IsFootPlanting, ShouldPrepareOneFootAirForFootplant,
HasNewHandPlantPos, ShouldPlayHandPlantAnim). `--host-plants` restores the old
behaviour (plant states reported and kept, plant bits 0); `--plants-trace`
prints the KnownAir foot plant and the GrabWorld hand plant query per tick.

HOST / not run: the driven skeleton collision request of the next state's Enter
(82D911A8 -> normal_collision 82BE70D8) - the viewer re-enables the four foot
volumes when FootPlant exits (unless a count holds them); Processed464 is the
HOST wheel normal, so the hand plant's slope gate and the grind_surface probes
see the lab's mean contact normal; the plant reckoning and the plant roots use
the reckoning frame of the completed tick (one graph tick later than the game,
as for KnownAir); the plant scoring is not run (the special-surface footplant
path, 82DB8120's 601 / 602 branches, runs since the surface port, see Surfaces); the HandPlantManager's actor query context
(Processed2948 / 2952) is not carried into the surface probes.

Verification: CTest `plants_vs_rust` (private harness
`research/private/plants-ref-stage`: the skate-game plant code copied verbatim
over read-only skate-core, recorded query / probe callbacks): 30,097 records,
3,201,254 words, 0 mismatches, settings (245 words: Hash_CCB95A83C78B4FF9,
physics_footplantmanager, physics_handplantmanager, Hash_55B5940075F78842,
anim_handplant, physics_grinds DeckCenterToTruck) equal to the db.big loads.
Scripts (run after `--advance-ticks 60`): `boneless.txt` (LT ground grab + A:
100 -> 103 -> 602 -> 201 -> 100, the FootJump launch at 3.24 m/s forward),
`footplant.txt` (FSGrab + A one foot air over the round planter: 201 -> 601 on
the planter top at y 74.39 -> 201 -> 100), `handplant.txt` (`0 spawn`, the
skatepark quarter pipe at z -623.4, four pushes, RB: 100 -> 600
HandPlantAir.FS -> 100). With `--host-plants` the same inputs end in wipeouts
(boneless 103 -> 200 -> 103 -> 200 -> 300, footplant 201 -> 103 -> 300,
handplant 100 -> 200 -> 100 -> 300). Every other script keeps its state
sequence and 0 graph diagnostics.

**Road (speed) camera** (2026-11-08, `==== speed camera ====`; research/CAMERA.md "Road camera"). On a RAIN road
(TU3 SkaterIsOnRoad, `camera_road.hpp`) the Low graph's `Road` state picks `bl_road`: the chase below 8 m/s, TU3's low close
`road_fast` from 15 m/s. Data: `private/livingworld/<District>.s3roads` from `tools/livingworld/pack_road_edges.py` (DownTown,
Industrial, University; other maps have no roads, the log says "Camera: no road surface"). Checks:
`tools/deck_viewer/scripts/camera/road_hill_roll.txt` (DownTown `--spawn 99.8,38.2,15.2 --spawn-yaw 87.6`) and
`road_push_coast.txt` (University `--spawn -127.6,49.6,15.4 --spawn-yaw -47.2`) with `--camera-trace 1`: the trace's `state=Road.*`
and `blend=` (the speed the bl_road blend has filtered).

**Hand plant camera** (2026-10-28, `==== camera ====`). Why it framed only the
board: the viewer's camera graph transcribed only the stock Low graph's OnBoard
Air / Ground states, and the HOST camera subject published the deck for every
reference point (COM / hips = deck + 0.95 m along the reckoning up, the head above
it, the feet on the deck) with the riding frame held, so 600 stayed in
Ground.Forwards (`bl_chase`, the Skateboard anchor = deck + 0.3 m) looking down at
the board held over the coping (pitch -37 deg, 1.8 m). Now 600 publishes the TU3
subject (skate-game camera/publication.rs, as off-board below: the physical COM and
record, the effective skeleton root, in_ground_physics false, no KnownAir
trajectory) and the graph's OnBoard HandPlant state (after Air: FrontsideAngle < 0
-> `handplant_fs`, else `handplant_bs`: COM reference, Hips anchor 1 = the COM,
compass 1, 2.5 m, heading +-90 deg, 5 deg framing pitch). `handplant.txt`:
HandPlant.Frontside from tick 396 (the plant starts at 391): the camera eases out
to 2.5 m and swings toward the side, level with the skater's COM (pitch +4 deg),
back to `bl_chase` after 600. `--host-offboard-camera` keeps the old framing. HOST:
HighBoneless / FootPlant / Boneless are not transcribed (601 / 602 keep the OnBoard
air / ground shots and the HOST subject).
### Off-board (BipedGround 500, BipedAir 501, LandingOnDeck 503, board possession)

The TU3 off-board owner runs on the physical skater (2026-10-28; Rust reference
skate-core `player/offboard/**`, skate-game `physics/biped_ground*`,
`physics/biped_air*`, `physics/landing_on_deck*`, `physics/offboard/**`, read
only). Getting off the board, standing, walking, running and sprinting on foot,
carrying, dropping, throwing and retrieving the board, jumping on foot, the air
mount, the hippy jump and getting back on are the game's states and the stock
graphs:

- `offboard_controller.hpp`: the Biped ground controller (dispatcher 82D7C818,
  constructor 82D7AFD8, reset 82D7B1C0, placement 82D7B7A0: cadence 82D80720,
  movement intent / velocity, ground motion 82D7EDC8, surface frame, slide,
  contact correction 82D7C9E0, frame / position output 82D80360 / 82D80548), Ground
  entry, input, job (PreUpdate 82D30D30, prefix 82D31040, geometry 82D31620),
  Sync 82D31E64, the geometry consume side, the Biped reckoning call 82D8E3E0,
  PostPhysics 82D32AA0 and Fill 82D32D38; the stock physics_biped /
  physics_state_offboard / physics_wipeout settings and the walk / run / sprint
  clip metrics (ANIMTRANSZ of NB_*_FWD_CYC in the stock OffBoard.abin).
- `offboard_contacts.hpp/.cpp`: the OffboardGroundAnalyzer contact toolkit
  (82D81068 / 82D811C8: probes, collection, infill, profile, candidates,
  classification, publication) and the Ground geometry queries (seven lines and
  edges, 82C209E4 / 82D321CC) over the static BoardWorld (skate_world.rs
  retail_collision_world over the viewer's RWCM decode, the query pools /
  matching groups / rejection masks of skate-core board_world).
- `offboard_possession.hpp`: the SkateboardController (HoldSkateboard 82D75370,
  LetGoOfSkateboard 82D75440, StopController 82D75EA0, UpdateState 82D75F00,
  update 82DB6150, FillPhysOut 82D76D20, the throw velocity / torques, the hand
  drive frames 82D751D8 / 82D74FD8), SetPhysicsState's controller branch, the Ground
  carried-board update 82D31D1C, the Ground state56 feet manager and the grab
  manager (82D73FC0..; the viewer registers no grab objects, so it runs empty).
- `offboard_air.hpp`: Ground FeetIK (82D77330 / 82D775D8 around the recovered feet
  update, 82D770D8 enter), the Ground air launch 82D32338, the ONE persistent
  off-board AirSelector (82D6BD78..82D6EA6C: launch candidates, scoring, ledge,
  requery, animation adjustment; consumed by 82DB3C78 at the top of every fixed
  step), BipedAir 501 (the recovered 82D2E5C0 / EF38 / FFF8 / 30300 / EF20: air
  feet, orientation, collision restart, height, cadence, checks, Fill), the
  LandingOnDeckManager 68 (82D78B28..82D79E30, shared by 501 and 503), the hippy
  jump velocity 82D79F00 and LandingOnDeck 503 (82D4D418..82D4E100: spin, accurate
  landing time, feet gate, Fill) with their skeleton placements 82BDDD70 / 82BDE428.
- `offboard_owner.hpp`: the viewer glue in skate-game order: the board SetTransform
  82C0B2C8 (board_pose.rs), the Effects board (hook modes, standard / released
  board materials, collision groups 4 / 7, deck drag, volume flags, velocity /
  position / hook frame / torque), the driven collision policy (request 4 ->
  select_biped 82D914B0: assembly group 6, legs 17 / torso 18 / extras 20, partial
  ragdoll; Ground Enter's request 6 restores the normal policy), the skeleton line
  tests 82DB63C0 (hips / toes, full records), the Biped skeleton update 82BDE060
  (frames.rs prepare_pose: the old-root skate root and COM lift .24, the root reset
  to the Biped frame, the retained board, apply_board while carried, the hook
  targets, GeneralUpdate's IK / drives with the partial ragdoll and drive weight),
  the BipedAir / LandingOnDeck lifecycles in skate-game order (biped_air.rs enter /
  update / post / exit / fill, landing_on_deck.rs enter / advance / skeleton / post /
  exit / fill: request 4 / 7 / 6, the skeleton's skate root and COM lift on the
  OLD root, the new root, apply_board while carried, the 82D8E3E0 call with the
  toolkit deck forward) and the PhysOut publication (State63 = 503 board flip).
- `main.cpp` (`==== offboard ====`): ProcessInput (the toolkit's begin_input, the
  off-board attribute subset and the AnimOut 10932 / OffBoard PhysOut bits,
  Processed192, SkeletonMotion process_trajectory, Skeleton12624), the grab
  manager's execute / publish / PreState sync, SetPhysicsState's controller branch
  and the 500..503 Enter / Exit (an off-board Enter reads the previous tick's
  roots: the viewer's early on-board root update is undone first), the 500 / 502 /
  501 / 503 updates, the possession update and hand drives before the solve, the
  post-physics checks (Biped reasons 0 / 1 / 7 / 18 / 28 / 31 / 32; BipedAir 0 / 1
  / 18 / 26 / 30 / 31 / 32 / 33; LandingOnDeck 24 / 27 and the air collision check
  into the wipeout owner), the selector consume at the top of the fixed step, the
  OffBoard publication and the teleport (reset_for_teleport, the selector and
  Biped resets, finish_teleport). `graph_skater.*`: the
  off-board attribute subset (OB_* flags and scalars, BipedStartAngle, the Anim*
  scalars, IsStumbling), the FilteredState off-board categories, the Biped
  reckoning phase, and every OffBoard observation (table below). DeckLab: volume
  flags, hook linear disable, body / inertia access, the two hand drives in the
  shared solve, the per-part skater pair groups (SkaterAssembly part_enabled /
  part_group). `--host-offboard` keeps the old behaviour (500..503 unsupported,
  the OffBoard observations reset); `--hippy-trace` (==== hippy ====) the per-tick deck /
  root / COM / hips / feet heights and the `HIPPY_REF` 503 dump; `--offboard-trace` prints the Biped, BipedAir,
  LandingOnDeck and selector per tick.

Verification: five CTests replay private Rust traces word for word
(research/private/offboard-ref-stage, a cargo workspace on the read-only crates):
`offboard_controller_vs_rust` 132,721 records / 10,464,870 words,
`offboard_contacts_vs_rust` 42,872 / 7,113,525 (University and a park world),
`offboard_possession_vs_rust` 112,577 / 17,952,650, `offboard_air_vs_rust`
100,676 / 20,533,551, `offboard_integration_vs_rust` 22,064 / 2,358,800 (the
glue: board SetTransform, prepare_pose, hook targets, collision policy, line
tests over University); 0 mismatches. Words where both sides are NaN with a
different sign / payload (x86 NaN propagation order of the two compilers) are
counted separately: 3,492 (controller), 178 (contacts), 9 (possession), 0 (air,
integration); every non-NaN word is bit-exact. `hippy_jump_vs_rust`
(research/private/hippy-ref-stage, a cargo package on read-only skate-core: 20,004
generated 82BDA0D0 jump passes through process_attributes::process, incl. the
tick-185 HippyJumping / TrickHeight set, 80,016 words; the two dumped hippy
entries, 34 words, and 88 503 updates, 3,168 words): 0 mismatches, and the
viewer's dumped 503 position / root equal the replay at all 88 updates.

Observed (`--advance-ticks 60`): `scripts/offboard_walk_remount.txt`: Y ->
Dismount.Ground.UserDismount (100 -> 103 -> 500 at tick 74, the controller holds
the board: 448 = 1), Stand.WithBoard, the left stick -> StandToRun -> Run_Flat
.WithBoard at 6.0 m/s (Biped cadence 0 -> 2), release -> RunToStand, Y ->
Mount.Ground.IntoMount.FromWalk -> 500 -> 200 -> 201 -> 100 -> 103 -> 100 riding
(tick 280; see Remount release below).
`scripts/offboard_drop_pickup.txt`: LT drops the board (448 1 -> 2, Stand.NoBoard;
the board stays on the ground as a released physical body: group 7,
SkateboardFriction), Run_Flat.NoBoard away from it, LT retrieves it (448 4: the
hook carries it back over RetrievalTimeVsDist, then 1 WithBoard), Y mounts from
the stand. `scripts/offboard_throw_mount.txt`: RT throws it (ThrownSkateboard*
velocity and the 8-tick torques; it rolls away at 2.7 m/s), Y mounts from the walk
(the mount retrieval brings it back from where it rolled).
`scripts/offboard_jump.txt`: X while running: the Ground launch 82D32338 (OffBoard
328) goes to the AirSelector (9 candidates, kind 6, all hitting the ground at
74.00), 500 -> 501 (tick 211, OBAir.InAir.FromRun, the COM arc 75.02 -> 75.84 m
over 0.85 s), BR_LAND_BIG_FWD_25_INTO_RUN_FWD -> 500; the standing jump the same
(FromStand, 501 at 321 -> 500 at 373); Y mounts. `scripts/offboard_air_mount.txt`:
Y in the running jump: Mount.Air.IntoBSGrabMount puts the board under the feet,
501 -> 200 -> 201 -> 100 riding at 4.4 -> 5.2 m/s. `scripts/hippy_jump.txt`: A + X
held 25 ticks then released: HippyJumpAntic / HippyJumping (2480 bit 12) ->
LandingOnDeck 503 (tick 185, B_HIPPYJUMP_INTO, the hippy wobble; strength =
TrickHeight 0.4615, launch 3.91 m/s), the rider rises 0.72 m above the rolling board
on the landing manager's trajectory (COM apex 1.49 m above the deck) and lands on it
(OffBoard 315 near deck -> 2476 bit 16 -> 100 at 229, LandingOnBoard.Default); the
second from the roll (345 -> 389). See "Hippy takeoff" below. Runouts: IsRunout 82DB9188 (State78) is the
wipeout owner's (one of reasons 2 / 10 / 24 with an upright animation, or
Processed2484 bit 12 OB_Toggle in the grind category); the stock graph's runout
then publishes OB_Traj / OB_Air and the selector takes the off-board states.
`scripts/offboard_grind_runout.txt`: Y on the planter ledge (50-50 401) ->
SS_RUNOUT_GROUND -> 401 -> 500 at tick 446 with the board let go (448 = 2, group 7)
and kicked away, Stand.NoBoard; Y again: the mount retrieves the board
(BR_WALK_FWD_INTO_MOUNT, 500 -> 200 -> 201 -> 100 at 601). LandingOnDeck's
rejection 24 (no landing contact) is the hippy's runout through the same path;
the scripts here do not provoke reasons 2 / 10 / 24 alone. 0 graph diagnostics in
all; the 21 older scripts keep their sequences and logs (`--host-offboard`
identical). With `--host-offboard` the new scripts take the old paths (no
500..503: 103 -> 200 / 201, the runout's 500 unsupported, and wipeouts).

Air dismount (Y while falling: KnownAir 201 -> 501 kickout), fixed 2026-10-28 from
the TU3 listing. BipedAir Enter 82D2E5C0 launches (selector not preinitialized;
82D7BA78 with current 0 -> mode 2, one candidate) and the same tick's Update runs the
requery 82D6E798, which queries the reset selection (+6080, zeroed by 82D6BD78)
into the same slot (+48) as candidate 0 (82D6CC24 loop: +48 + i*240). The Rust
reference never suppresses that requery, so the landing was lost (valid 0, 10 s
remaining, the root fell through the floor -> reason 26 / 18 wipeouts). In TU3 its
only gate that matters is Processed2488 bit 22 (82D6E7D4..E0; its only reader),
transferred every tick from Player1296 bit 18, which the PhysicalPlayerHiLOD
constructor 82DB18A0 sets through CollideNormally 82DB8F60 (82DB3030..307C; the
teleport handler 82DB8E44 repeats the choice) for the normally colliding player;
CollideWithWorldOnly 82DB8E90 would clear it. The viewer now publishes the bit every
tick (main.cpp ProcessInput): `scripts/ollie_kickout.txt` goes 201 -> 501 at tick
185, the launch lands at frame 30 (y 74.0002) and 501 -> 500 at 215
(NB_LAND_SML_FWD_75_INTO_RUN_FWD). No other script changes.

Remount release (2026-10-28, from the TU3 listing). Leaving 500 / 501 for PhysicsAir
200 or PhysicsGround 100, the new state's Update runs the skeleton root update in the
same tick: PhysState_PhysicsAir::Update 82D346C0 -> 82BDDA10 -> UpdateRootTransforms
82BE0318 (the ground update 82BDF530 -> 82BDF558 likewise), with the heading
re-initialised (Skeleton+16417: the Biped update sets it every tick at 82BDE0FC, and
82D34388, unnamed but the PhysicsAir Enter by its place and its call to
PhysicsAir::CalcVelFromJump 82D34BC0, sets it for any previous state but 100 / 103 /
201). The
Biped and BipedAir updates (82BDE060, 82BDDD70) never call 82BE0318, so
animation_to_board and the board prediction stay as the last on-board tick left them.
The viewer runs its root update before selection and skips it on Biped ticks, so on
the exit tick the hook target came from that stale frame: the released board snapped
to the dismount heading for a step (24.5 deg in `offboard_walk_remount`, 47 deg after
walking off to the side), fell tail-first, scraped and bounced. main.cpp now runs the
root update right after that transition. `offboard_walk_remount` releases with the
board on the clip (no step above 8 deg) and goes 201 -> 100 -> 103 -> 100 riding at
tick 280 on two wheels; only the off-board mount scripts change.

Riding board after a remount (2026-10-29, from the TU3 listing). StopController's
LetGoOfSkateboard 82D75440 releases the board on the way out of 500 (Board+8384 |=
0x80, angular drag, 82C09160: group 7 and SkateboardFriction on every volume).
SetStandard 82C03AF8 undoes it (clears 0x80, 82C091F8 / 82C090C0 group 4 and the
standard materials, 82C06ED8 the volumes); its callers are PhysicsGround Enter
82D37538 (its first call, unconditional), WipeoutGround Exit 82D3B990, the
LandingOnDeck enter 82D4D418, HoldSkateboard 82D75370 and 82D75AC8. The viewer's
ground Enter only ran its angular drag, so after a walk / stand / throw / drop
remount the board rode on as released: ollies wiped out (request 20, deck contact
at the pop), a manual sped up (6.36 -> 8.62 m/s, then Bumped), rolling gained speed
and the remount scripts ended in Switch.NoPush. Ground Enter now runs the full
standard board through the off-board owner's effects. Remount-then-manual slows
6.52 -> 6.19 m/s like a manual without a remount (4.83 -> 4.53), remount-then-ollie
launches and lands; scripts that never leave the board are unchanged.

Hippy takeoff (2026-10-28, `==== hippy ====`). Ported: the ProcessAnimAttributes
82BDA0D0 suffix's HippyJumping strength (skate-core attribute_finalization.rs
finish: with Processed2480 bit 12 from this tick's HippyJumping attribute,
jump_strength = the last TrickHeight, after the JumpHeightOverride step;
`research::process_jump_attributes`, called by graph_skater; HOST: off with
`--host-offboard`, like the other HippyJumping consumers). The 503 Enter reads it as
the hippy strength: desired height (1 - s) 1.35 + s 1.65 (82D79F00). The viewer
used 0 (no `jump` attribute), so every hippy launched at the MINI height (3.55 m/s,
COM apex 1.35 m) while the graph played the TrickHeight 0.46 (LOW) clips; now 3.91
m/s, 1.49 m, 503 lasts 5 ticks longer (both jumps). Reported "the feet come off the
board before you actually go up": the reference does the same. Skeleton 82BE0858
places the animation root so the animated record COM sits on the manager's
trajectory, which InitTraj starts at the physical COM (Processed592) with the full
launch velocity, so the body rises 5.8 (old) / 6.4 cm on the first tick; Enter's
clear_ik turns the feet off until time_to_land < 0.2; the graph's Into state
creates HippyJumping at its first tick and blends B_HIPPYJUMP_INTO in over 0.1 s
(speed 1.1) from the crouched anticipation pose: the COM-to-foot distance grows
only 0.7 / 0.5 / 1.0 / 1.8 / 3.1 cm in the first five ticks. The physical skater follows its targets
(hips / feet within 0.1 mm). Per tick (`--hippy-trace`, heights above the deck,
the physical foot parts 15 / 19 and hips): tick 185 (last 100) feet 0.044 / 0.043,
hips 0.636; 503 ticks 186 / 187 / 188 / 190 / 193: feet 0.101 / 0.157 / 0.206 / 0.266 /
0.330, hips 0.701 / 0.761 / 0.817 / 0.918 / 1.054 (with strength 0: feet 0.095 /
0.145 / 0.187 / 0.235 / 0.282). research/private/hippy-ref-stage replays the dumped
takeoffs (`HIPPY_REF` lines) through the read-only skate-core State::enter, the
trajectory and update_root: the same numbers, and the viewer's dumped position /
root equal the reference's at every 503 tick (88 of 88; 77 of 77 with strength 0).
None of the HOST items below runs at the takeoff (82BDCC28, ported since, only while
descending; the 82BD9028 landing adjustment only on landings into ground / grind; see
"Board offset owners"), the AirDismounting revert not in this graph path, and the
bone-0 reset reaches only the disabled foot IK. `--hippy-trace` prints the heights per tick and the dump.

Air dismount revert (2026-10-29, from the TU3 listing): grab + Y with more than 0.3 s to land enters the grab's
ToOffBoard state, whose AirDismounting operation (82BB93E0 / 82BB94C0, the motion host's execute_air_dismounting)
raises AnimOut 10932 bit 28 with the frame count AnimOut 10800 while the clip carries "airdismountrevert". The
KnownAir root (82BDE7B8, 82BDE8F4..9D0) then turns the heading by pi / frames a tick (positive under Processed2476
bit 2), and the LandingOnDeck root (82BDE428) receives the same frames; before, the viewer passed neither. With the
FS grab (BR_DISMOUNT_L) on the 9 m drop case the root turns pi / 13 for 14 ticks (`AIR_DISMOUNT_REVERT`); the BS
grab clip carries no revert attribute. No script uses a grab dismount; all are unchanged.

Hippy landing back on the board (2026-10-29, from the TU3 listing): PhysicsGround Enter 82D37538 entered from
LandingOnDeck 503 (82D37790..78A8) adds a skateboard force (AddSkateboardForce 82C03EF0 type 19): the skater's
velocity relative to the board (Processed608 - Processed400) without its part along Processed544, x physics_feet
Hash_D5E239291AA44155 (0.8) x Processed2660 (the board mass) / (1/60), at (0, physics_feet Hash_62A60BAEAE01ED89
(-0.04 m), 0). physics_feet is the class behind the physics settings object's +188 (8289ED48: class key
5338958C408B6009); the two fields have no known names. `hippy_jump` (the only script that lands 503 -> 100) ends
at 4.18 m/s instead of 4.28; every other script is unchanged.

HOST / not run: grab objects (none registered); the board steering helper
82C040F0(0) of BipedAir (the graph skater's non-ground truck update, as in 500);
the AirDismounting revert (AnimOut 10932 bit 28 / revert frames: the viewer's graph
host has no AirDismounting operation, the LandingOnDeck skeleton gets none; ported
since, see "Air dismount revert"); the LandingOnDeck packet bone-0 reset reaches the foot IK's globals only (its one
consumer in the tick); Processed1776 external physics (0); Processed2540 is REF
(see Surfaces; smooth with `--host-surfaces`);
AnimOut 10880 / Player1280 are only reset by the reference (0); GeneralUpdate's gravity displacement and
the target discontinuity reset 82BE2798 (not run for any state in the viewer); the
off-board collision
plane override (Processed880 / 896 under 2480 bit 1); OffBoard 334 / 144..240
(306 / 307 / 144 / 148 feed 82DB8120, see Surfaces), Ground 312 / 322 / 323,
Collision 48 / 3482, Reckoning 144 / 164 and State 36 / 40 / 86 are computed by
the Fills but not read by the viewer (OffBoard 152 / 156 / 160 / 176 / 208 / 224 /
240 and Ground322 now are: the camera below); with `--host-wipeout` the board
collision flags 872 / wheel surfaces / hand contacts / extra pose errors are not
observed (0). Runtime data: none beyond the private bundle (db.big, the stock
OffBoard.abin / graphs, the map).

**Camera-relative stick on foot** (2026-10-28; skate-game `physics/controls.rs`
update_for_physics, PlayerUI 82898D20). With the completed tick in category 500,
not grabbing an object (OffBoard 304) and not LandingOnDeck 503, the left stick
(actions 64 / 65) is remapped through the completed presentation camera frame's
basis (82898D98..8FAC: `[-LR, 0, UD]` along right / up / forward, the pad-channel
split) before the input listener, so OB_BipedWorldX / Z are camera-relative world
X / Z (`input::offboard_camera_axes` / `OffboardActionMap`, fed by
`GraphSkater::set_camera_basis` after every camera update). Before this the remap
existed but was never applied: on foot the raw stick reached the intents, so left /
right were mirrored (the game's `-LR`) and directions ignored the camera. Checked
with a scripted dismount: stick right / down / left move within 8 / 5 / 13 deg of
the camera's right / toward-the-camera / left (the rest is the turn and the camera
swing). Without a camera rig the raw stick is used (HOST).

**Camera subject while riding** (2026-10-28, `==== camera ====`; skate-game
`camera/publication.rs` snapshot). On the board the subject transform stays the solved
deck with the effective basis, but the points the shots aim at are now the skater's:
the physical COM (Reckoning64) and its CentreOfMassFilter position (damped COM), the
physical record's head / hips / feet (parts 1 / 23 / 15 / 19), the live reckoning up,
BoardGround's wheel normal, and KnownAir Fill 82D36880's jump arc (apex Air 0, landing
16 / 32, launch 48, heading 80, time 176, duration 180, apex time 196, valid 437; the
launch normal Ground96). It replaces the HOST board-tied stand-in (COM 0.95 m above the
deck, a ballistic arc from the deck), which `--host-board-camera` keeps. Measured with
`--camera-trace 1` (camera position second difference): in the air the 95th percentile
drops from 22 mm to 4 mm (ride_ollie_kickflip) and 22 mm to 10 mm (trick_tour); riding
is unchanged (the deck itself moves < 1 mm). The landing lift (~10 cm in one tick,
then back over ~7 ticks) is TU3's own logic, checked in the listing: the landing shot
change low_ollie -> bl_chase switches the anchor DampedCOM (#5) -> Skateboard (#0);
RigFraming 82E03560 then stores the measured camera-to-anchor distance as the rig
distance (82E037A0 `stfs f10,344`), Positioner::resolve 82E01BA0 publishes it as the
available distance (82E01BC0 `stfs f0,320`), and the next bind_shot 82DFF4FC..53C
compares it with the new shot's distance: (1.8 - 1.68) / 1.8 -> a 3.4 deg collision
elevation target, stepped up at 50 deg x 0.0667 per update and released at 0.5 deg.
No collision line hits anything there.

**Camera off the board** (2026-10-28, `==== camera ====`; Rust reference skate-game
`camera/publication.rs`, skate-core `camera/subject_pose.rs`, `compass.rs`,
`compass_orbit.rs`; the stock `cameragraph_low.xml`). The camera used to follow the
board on foot: the HOST subject published the deck (and the riding frame held since
the dismount) and the graph had no OffBoard states, so `bl_chase` kept anchoring the
left / carried board. Now, in category 500 (500 / 501 / 502 / 503), main.cpp
publishes the TU3 subject: State75 makes 82DF80D8 take the effective skeleton root
(82BE3650: animation_to_world, X / Z negated with 2476 bit 2) as the subject
transform instead of the one-frame-delayed physical deck transform; the root's
translation is the "board" reference point and its Y the air anchor's up; the
physical record's head / hips / feet (parts 1 / 23 / 15 / 19); the physical COM
(Reckoning64) and its CentreOfMassFilter position (82DE56B0, run on the completed
tick's COM) as the damped COM; the live effective deck transform / velocity for the
board anchors; BoardGround's wheel normal (Ground80 / 96); the live reckoning up;
off_board; in_ground_physics = category 100; and OffBoard 331's trajectory (92 / 152 /
156 / 160 / 176 / 192 / 208 / 224 / 240). `camera_rig.cpp` runs the Low graph's
OffBoard branch (IsOffboard: the off-board subject or Processed2480 bit 2 running
out; transcribed like its OnBoard states): DroppingIn, OffboardAir
(offboard_low_air_From_Low_ollie / offboard_low_air / offboard_air_follow),
HippyHurdle, HippyJump Low / High, MovingObject (502), Default `offboard_ground`
(DampedCOM anchor 5 and reference, compass 6, 3 m, 25 deg up). Compass headings 6
(the free-look orbit 82DF4100), 7 (follow) and 8 were never computed (no chosen
shot used them); `include/skate3/camera_compass.hpp` computes them exactly (native
atan / sin / cos / reciprocals). On foot the camera now follows the skater's damped
COM 3 m out and stays where the orbit compass keeps it (it only swings round past 30
deg from the last camera direction), not the board. `offboard_walk_remount`:
OffBoard.Default from the dismount (IsOffboard already holds in its 103 through 2480
bit 2), the camera follows the run (its anchor moves 5.8 m with the skater), back to
`bl_chase` at the remount; in `offboard_drop_pickup` the board stays at its drop
point while the camera follows the skater. Verified: CTest `respawn_camera_vs_rust`
(24,000 compass updates over 120 sessions against skate-core Compass::update,
3,000 effective roots, 3,000 subject transform selections against
SubjectPosePublisher; word for word). `--host-offboard-camera` keeps the HOST
subject and graph. HOST: dropping-in (the graph host publishes no
AnimationControlOutput bit 22, so DroppingIn is never chosen); the WipeOut branch
ahead of OffBoard is transcribed since 2026-10-31 (Wipeouts, "Bail camera"); the
fixed-in-air subject (452) is published only by the wipeout's retained-velocity phase;
the on-board categories keep the HOST subject (the board-tied COM, the held frame).

**Look stick off the board** (2026-10-30, `==== camera ====`, from the TU3 listing only; details and every address in
research/CAMERA.md "Look stick"). On foot the right stick moves the camera as in TU3: main.cpp publishes the completed
tick's Processed2704 / 2708 (the stock graph's `OB_LookAtX / Y` attributes, PhysOutSkeleton +552 / +556) as the
subject's look stick (Subject+576, 82DF76DC..773C) in every REF category, negated by `--camera-invert-x` / `-y` (the
game's axis invert options, off in a fresh profile). `offboard_ground` uses compass 6 and OptionUseFreeCamStick, so:
X turns the orbit compass 82DF4100 (dead zone 0.3 after the pad's own 0.25, a full stick 180 deg/s, smoothing 0.9 while
turning / 0.95 idle, so it coasts about 60 deg after release, held within 30 deg of the camera's actual direction);
Y drives FreeCamManager 82E084A0 (camera/freecam: +-30 deg at full stick, eased at 2/s, clamp 85 deg) whose pitch adds to
the rig's elevation offset (Rig+360, 82DFF73C): stick up raises the camera and looks down. Released, the pitch eases back
to 0; the heading stays where the orbit left it. Back on the board (bl_chase: compass 0, no free-cam option) the orbit
resets to the camera and the pitch eases out. Check: `--camera-trace 1` prints `look=(x y) orbit_delta heading6
freecam_pitch elev_offset`; scratch script `0 hold Y 6` / `120 right 1 0 60` / `240 right 0 1 60` gives delta
-0.005236 on the first tick (-0.05236 held), pitch 1.000 / 1.967 deg on the first two up ticks, 26.08 deg after 1 s.
CTest `camera_rig_retail_profile` checks those values.

#### Air mount hand-back (board retrieval, rider contacts, air collision requests)

Audited 2026-10-29 from the TU3 listing after the user's play test (cannonball speed glitch, late flip after an
air mount). Board retrieval matches TU3 and is unchanged:
InitSkateboardRetrieval 82D75720 reads DistanceForMountedReturn while Processed2480 bit 19 (OB_Mounting) is set,
else DistanceForBoardReturn (64-bit keys 3076CD606165BBEC / EA33D94184358327 at 82D758FC..592C, checked against the
attribute hash). If the board is further away, or state 448 is 3, it moves the start to that distance on the
board-to-target line and calls Skateboard::SetPosition (82D7593C..5990). This is the port's `e.position` teleport,
so it is TU3 behaviour, not a port cap. The duration is RetrievalTimeVsDist(distance) (34E2F89331F2EB83), capped
while mounting by MinTimeToRetrieveBoardWhileMounting (4BF44E392C384895, `fsel` at 82D75AA0 = min).
UpdateSkateboardRetrieval 82D75D58 steps +1/60, warps the fraction with RetrievalSpeedCurve, interpolates start ->
PART_SKATEBOARD_ROOT, calls Part::SetTransform on the hook and then TargetPositionWithVelocity 82C04270 (every
board body's linear velocity = (target - deck body position) / dt, W kept). UpdateState 82D75F00 holds once
progress >= 1: SetVelocity(0) first, then HoldSkateboard 82D75370. LetGoOfSkateboard 82D75440 zeroes the velocity
only from 448 = 4. Update3_State 82DB6120 orders these as the port does. Measured in `c_cannonball_early`: the
board at 7 m is moved to 5 m and arrives in 0.1 s (6 ticks, 9 -> 138 m/s on the last step), then held with zero
velocity. `Sk8::Behaviours::MapButtonPressToChangeVel` 82BAD658 is called only by ComputeFirstPushStrength
82BAD7A8 and PushCycle 82BADE38, so it affects the push after landing and is not on the mount path.

Two port bugs were fixed, both from the listing:

- **Rider contacts are not board ground contacts.** SkateboardBody::UpdatePostPhysics 82C07D20 runs over the board's
  contact records. When the other body (record+76) is a Sk8::Physics::Body with the same entity as the board
  (Body+32, written as the Entity* by the SkateboardBody / SkeletonBody constructors at 82C067F4 / 82BE4620), it
  skips the rest of the record (82C07F38..7F4C -> 82C0822C). That record sets no part contact (844 + part at
  82C0819C), no normal or point, and no surface. The deck projection range and the closing velocity are taken
  before the test. The reference's board_reports.rs routes every attached body into BoardGround, so in the viewer
  the rider's own skater parts set Collision 3472 / 3475 (Processed2468 bits 16 / 17) whenever the two collide.
  That happens when the board is released (group 7, which collides with skater group 5 / 6 / 17) or the skater uses
  the Biped policy. After an air mount, the feet resting on the released board looked like ground contact.
  KnownAir "landed" 0.05 s after the mount, with the deck up to 1 m in the air, bounced through PhysicsGround ->
  PhysicsAir, and a late flip turned the contact into a run-out (play test 3: 736 contact, 740 run-out, 744 reason
  31). `BoardContactReport::own_entity` now marks attached (skater) bodies, and BoardGround::update skips them after
  the closing velocity (skeleton_feedback.hpp; both report builders, wallride.hpp and wipeout_owner.hpp).
- **The air Enters' skeleton collision requests.** PhysicsAir Enter 82D34388 sets SkeletonController+18 = 1 and
  calls Request(7), then Request(6) (82D34398..343C0). KnownAir Enter 82D352D0 sets +18 and calls Request(7)
  (82D352EC..352FC). Through selector 82D913C0, mode 6 is 82BE3700 and mode 5 is SetUpNormalCollision 82BE70D8 +
  partial ragdoll off. The viewer ran only Ground Enter's Request(6), so a mount (501 -> 200 -> 201) kept the Biped
  policy (request 4: group 6, legs 17 / torso 18 / extras 20, partial ragdoll) until the next Ground Enter. Both
  Enters now send their requests (main.cpp). The normal policy is the viewer's default, so riding states are
  unchanged.

Results: in `c_cannonball_early` KnownAir now lasts 320 -> 335 and lands once (before: a contact landing at 323
with the deck 1 m up, a bounce to 200, and landing at 341). `d_airmount_lateflip` (Y two ticks after the running jump,
L_F_Kickflip 4 ticks into KnownAir): B_LATE_KICKFLIP plays 312 -> 335 and lands riding at 340. Before, KnownAir
"landed" at 311 and the flick was lost. `d_airmount_lateflip_short` (flick one tick into a 15-tick KnownAir) used to
run out at once (201 -> 200 -> 500 -> reason 31, the play-test sequence). The flip now starts. The board is still turning at the real
landing 15 ticks later (338, request 2), which ends in WipeoutGround. Late-Y air mounts (the cannonball timing:
`c_cannonball_late`) complete when Y comes at least 14 ticks before the Biped landing. That is the 15-frame
BR_*_AIR_INTO_MOUNT_BSGRAB clip; `c_cannonball_too_late` wipes out through IntoBSGrabMount's `PhysFilteredState
offboard` transition, as in TU3 (82DE60AC: 501 -> category 6 once OffBoard 320 = time remaining <= dt, 82D30354).
They roll away at about 4.9 m/s from a 7 m/s jump (4.6 with the HOST flags).

The cannonball's speed gain (found 2026-10-31 from TU3 recomp traces, HANDOFF item 45): it IS the COM-trajectory
placement. The first PhysicsAir tick after the 501 hand-back is on the COM trajectory and 82C04270 gives every board body
the one-step velocity to the board target (root x board part, the root at the COM trajectory), ~47 m/s in the user's
backwards attempt. What the port lacked to keep it: Processed2468 bit 14 (Collision3477, any board contact; ProcessInput
82DB4C74..4C80), which takes PhysicsAir off the COM trajectory from its second tick (82D348F8..3490C;
`--host-any-contact`); PreState 82DB6050, which roots the skater at deck + velocity x dt every tick, so the carried rider
keeps up and the released board does not run into its legs (`--host-prestate`); and PhysicsAir Enter's heading
re-initialisation 82D34560 consumed by UpdateKnownAir 82BDE7B8 on the hand-back tick (`--host-mount-heading`). The
backwards variant also needs the spawn immunity of an off-board Go To Marker return (TeleportPlayerNow's wipeout cooldown
0.4 s, frozen off board; research/SESSION_MARKER.md), else the bad-landing check 82D90D08 wipes it out (in TU3 too).
Verified: build-vulkan-debug Release builds clean (/W4 /WX). All 37 scripts run `--hidden`, exit 0 with 0 graph
diagnostics. Thirty-four are identical to the previous logs. Three change, and all still end riding:
`offboard_air_mount` (KnownAir 240 -> 256 and one landing; it used to land at 243 and bounce 200 -> 100 at 262, the
open "bounces once" item), `offboard_throw_mount` (one landing at 343, no 103 hop) and `offboard_walk_remount`
(lands at 278, then a 2-tick GroundAnimation under the mount clip's ForcePhysics mode 0; it used to land at 275 and
bounce 200 -> 100 at 283). With both HOST flags the 37 logs are identical to the previous ones.
`--host-board-own-contacts` and `--host-air-collision-request` restore the previous behaviour. `--offboard-trace` now
also prints a `POSSESSION` line per tick while the controller runs and for 60 ticks after it stops: 448, mounting,
the retrieval progress, deck position and velocity, skater group and partial ragdoll, and the board part contacts.

The carried board's hook target in BipedGround (2026-11-13, research/MOUNT_STANCE.md): TU3's skeleton update 82BDE060
retains Skeleton12624, drive frame 0 after ProcessData has applied the off-board hand adjust (UpdateOffboardAdjust
82BD8F10 + UpdateSkateboardOffsetTransform 82BDD630), so the hook target is the board in the IK hand. `update_ground`
now passes that frame (`o.drive_frames[0]`, as 501 / 503 and the hand drives did) instead of the mapped record board;
before, the deck followed a level hook target out of the hand from the drop clip on, left the hand flat and fast, and a
run + jump next to it passed the landing assist 82D78D30 and went 501 -> 503. `--host-ground-record-board` restores the
old argument. While the board is held (448 = 1) `--offboard-trace` also prints `HELD_BOARD tick N`: the hook target, the
deck frame the hand HardDrive asks for (physical hand x inverse parent frame), the deck, the drive words, the unblended
target (TU3Trace `target_z*` / `target_p*`) and the BoardAnimation blend state.

Pose dump for the held-board target (`--board-offset-trace`, diagnostic only; nothing extra is evaluated without the
flag): `BOARD_FRAME tick N` prints drive frame 0 before and after the board offset, the offset and the root;
`GraphSkater::set_pose_trace` prints `POSE_SKELETON` once (the bone chains of the board's record bone, both hands and
both Hand_Reparented IK targets) and per tick `POSE_CMDS` (the pose command list: clips with their times, blend and
channel weights), `POSE_BONES` (those five bones of the evaluated pose) and the same bones for variants of the command
list: `POSE_FROM` / `POSE_TO` (the first Blend's weight forced to 0 / 1: the transition's operands), `POSE_CHk_OFF`
(channel k's weight 0), `POSE_BASE` (no channels), `POSE_SWAP` (the other foot's BR_LF_ / BR_RF_AIR_INTO_MOUNT_* clip).
The target is root x board bone x inverse(hand target bone) x hand bone, so the notes-folder tools (`pose.py`,
`variants.py`) rebuild it for every variant and compare it with a TU3Trace recording's `target_*` columns. When
replaying a TU3 recording, pass the recorded player's gesture slots (`--gesture-selections U,D,L,R`): a D-pad press
in the off-board air plays a gesture on the arm that carries the board and moves the target by 0.1 - 0.2 m.

#### Mirrored stance (Processed2476 bit 2)

Fixed 2026-10-29 (user play test: getting off after riding fakie / switch, or
getting back on after such a dismount, blew the skater up). ProcessInput
82DB4524..4530 publishes Processed2476 bit 2 from AnimOut 10370, the packet's
mirrored stance, every tick (`rlwimi r9,r8,2,29,29`; no later ProcessInput
writer touches the bit). RECOVERED. The viewer never set the bit in its flag
word (it kept the stance only as `mirrored_2476_bit2`), so every reader of
`flags_2476 & 4` saw 0, while Processed192 (GetEffectiveAnimToWorldTransform
82BE3650) negated X / Z from the stance itself. BipedGround Enter 82D30808
places the Biped frame at Processed192 (X / Z negated when mirrored) and the
Biped skeleton update 82BDE060 negates them again for the root under the same
bit; without the bit the first 500 root came out turned 180 deg from the
physical skater: on its first post-physics tick the pose error was 0.73..0.98 m
(request 18, squash), WipeoutGround and the ragdoll. The same bit sets the
BipedAir / landing frames, the KnownAir air dismount revert direction (82BDE8F4)
and the respawn frame's flip. A mirrored dismount that did not trip the check
left the Biped root turned, and the remount's root jumped back (the play tests'
two mount wipeouts, reasons 5 / 2, came after such dismounts).

Repros (`trick_matrix/fix_cases.txt`): `b_switch_dismount` (the 180 of
`spin180_16`, `Turning.Switch.NoPush`, then Y), `b_fakie_dismount` (Y in the
fakie roll: FakieDismount -> RegDismount) and `b_switch_remount` (the switch
dismount, a walk, Y again). Before: 100 -> 103 -> 500 -> 300 on the first
Biped tick (pose error 0.966 switch / 0.985 fakie; deck error 2.65 rad). Now the first 500 tick has
pose error 0.0006 (at most 0.021 while on foot) and deck error 0.05 rad; the
dismounts stand, and the remount rides away (500 -> 200 -> 201 -> 100).
`--host-mirror-2476` leaves the bit unpublished (the previous behaviour).

Late air dismount and the 1.0 "bounce pop" (2026-11-11, research/V10_BOUNCE_POP.md). TU3 added two
wipeout gates to KnownAir's selection (82D8B5B0..B5DC and 82D8B69C..B6BC, absent from the 1.0 base 82D5FF10):

- An off-board request with the trajectory collision under 0.05 s away bails.
- A touchdown while OB_Unmounting, OB_Dismount or the preceding tick's OB_Dismount is set bails.

The preceding-tick bit is Processed2480 0x10000, written by ProcessInput 82DB4128..4138 from Player1296 0x20000
(PostInput 82DB5DDC). It is a TU3 addition, and the viewer now publishes it; `--host-dismount-latch` leaves it
unpublished.

`--v10-bounce-pop` (config.ini `v10_bounce_pop`, F5 in play) runs the 1.0 selection, without the gates:

- `scripts/v10_bounce_pop.txt` (360 pop shove-it, FS grab, Y about 0.4 s before the landing, downhill) bails at tick 163
  in TU3 (201 -> 300).
- With the toggle it lands into 100 and the next tick's PhysicsAir throws the rider about 9 m up (COM 75.3 -> 85.0 m).
  The landing is 201 -> 100 on the flat lane.

### Surfaces

The TU3 surface types run from the map's collision (2026-10-28; Rust reference
skate-core `physics/contact_feedback/collision_info.rs`, `physics/board_ground.rs`,
`player/input_phase/{publication,special_surface}.rs`, `physics/filtered_state.rs`,
skate-game `ground_runtime/{surface,settings}.rs`, `player_input/initial.rs`,
`player_state/publication.rs`, `slide_state/*`, read only). Every collision
triangle carries a packed surface; its physics type is `(tag >> 7) & 31`
(University: 1 smooth paving, 2 rough, 3 slow and 5 veryslow lawns, 7 trees, 8
stairs, 12 water, 6 / 9 / 13 elsewhere; `skate3_surfaces_tests --survey` lists
them). Before this port the viewer always ran physics_surfaces smooth.

- `surfaces.hpp` (namespace `reference::surfaces`): the wheel surface vote
  82C08818 (`choose_surface`: each wheel line's physics type, 82C079E0, counts 4
  with a contact and 1 without, ties keep the lower ID, 14 / 15 never win, no
  hit is smooth, BoardGround's water flag CollisionInfo 808 bit 25 forces 12);
  ProcessInput's selection (82DB4484..82DB4514: the state variant's +60 byte,
  physics_mode Hash_5548109D7B0CB70C, maps 1..3 -> 1, 5 -> 3, 13 -> 2; then
  SurfacePhysics 82D86018: 1..5 stay, 6 -> 3, anything else -> 1, plus the 2544 /
  2552 record offsets); the special-surface writer 82DB8120 (riding states 100..104
  / 503: Collision+16 6 -> State69 (teleport), 9 / 12 -> State65 (wipeout) and
  Collision 3481 / 28 = BoardGround's water flag / height; KnownAir 201: the
  trajectory selection's surface category 12 under 0.065 s to land; WipeoutGround
  300: SkeletonCollision's material 6 / 12 contacts, else Wipeout300's imminent
  water; BipedGround / pushing 500 / 502: the feet's line tests; BipedAir 501;
  FootPlant 601; Boneless 602); publish_physical_outputs' Processed2488 bit 30 /
  2924 from Collision 3481 / 28; the FilteredState stairs counter (`!(category
  100 && surface 8)`); and `Profiles` (the five physics_surfaces ground profiles of
  the selected physics_mode, the five state variants' override byte).
- RECOVERED link the reference leaves open: input_phase/types.rs names
  ProcessInput's default surface `player+1896 -> +0 -> +24 -> +16` but keeps it in a
  host field nothing writes (`surface_default_mode`), so the reference always
  selects smooth. In TU3 player+1896 is the SurfacePhysics object (constructor
  82D85D08 called at 82DB1CD0..1CE4 with +0 = player+1800, the PhysOut, and +4 =
  player+1804, Processed), PhysOut+24 is the collision record (82DE4AEC..4B00;
  FillPhysOut 82C02A80 writes Collision 3296.. through it) and 82C02FD8..2FE0 stores
  the vote (CollisionInfo+776) at its +16. So Processed2540 is the completed tick's
  vote, one tick late, as the viewer runs it.
- main.cpp (delimited `==== surfaces ====`): the vote after the solve (riding
  outputs: this tick's wheel lines and BoardGround) -> the PhysOut's Collision+16;
  the next ProcessInput selects Processed2540 and with it the ground profile
  (frame.rs GroundProfiles: PhysicsGround, GroundAnimation, RevertGround and
  SlideGround read every surface binding, BrakingScalar, Friction_MaxSpeedChange,
  FrictionVsSpeedNew, StraightenOut_ForceTime / _Scalar, SideFriction_Scalar and
  the wheel material WheelStatic / DynamicFriction) and Slide's power-slide surface
  / wheel material (2544 / 2552); 82DB8120 after the state Fills (State65 joins
  IsWipeout's publication, State69 the recovery's teleport request, Collision
  3481 / 28 -> the next Processed2488 bit 30 / 2924 for WipeoutGround's special
  surface: Enter's ragdoll request 10 and Update's buoyancy 82BE3998);
  LandingOnDeck's can-land gate reads Processed2540; `graph_skater.*`: Collision+16
  -> the FilteredState stairs counter, the off-board publication carries OffBoard
  306 / 307 / 144 / 148. `SURFACE` lines log every vote / Processed2540 change and
  special-surface request, `SURFACES summary` the ticks per profile;
  `--surfaces-trace` prints the vote every tick. `--host-surfaces` keeps the old
  behaviour (smooth, no vote, no special surfaces; every script's log equals the
  previous binary's, after the volatile load / camera / post-script IK lines).

Stock data (db.big, `surfaces_stock_settings`): smooth / rough / slow / slippery /
veryslow BrakingScalar 1 / 1.2 / 2 / 0.5 / 2, Friction_MaxSpeedChange 0.3 / 0.2 /
0.1 / 0.7 / 0.4, SideFriction_Scalar 70 / 80 / 100 / 70 / 100, StraightenOut_Scalar
0.018 (slippery 0.005), wheel friction 0.8 / 0.7, 0.85 / 0.75, 0.9 / 0.8, 0.7 / 0.5,
1 / 0.99. Only easy has the state variant override, so in easy rough and slow ride
as smooth and veryslow as slow; normal (the viewer's default) and hardcore use
the voted profile directly. The grind states read no surface-dependent setting
(Nonspecific's tilt blending / anti-flip are surface independent), so grinds
behave the same on every surface (GrindTrick 202, the flip-out after a grind,
uses the profile's wheel material, Processed2552, as GroundAnimation does); the graph skater's steering prefix reads no surface
binding either.

Verification: CTest `surfaces_vs_rust` replays the private Rust trace
(`research/private/surfaces-ref-stage`: the read-only skate-core choose_surface,
publish_special_surface and FilteredState; select_surface / select_surface_mode /
replace_byte and the ground_runtime surface bindings copied verbatim; 40,000
votes, 20,000 selections, 60,000 special-surface publications, 10,000 output
publications, 400 FilteredState sequences, 2,000 composed vote -> special surface
-> next ProcessInput sequences with the stock variant table, the 15 stock
profile lines and the variant table): 132,416 records, 1,076,520 words, 0
mismatches. `surfaces_rust_tests` (special_surface.rs's tests, the input_phase
selection test and vote edges) and `surfaces_stock_settings`.

Observed (`--advance-ticks 60`, physics_mode normal): `scripts/surface_water.txt`
(HOST placement above the water channel north-east of the spawn): the board lands
on the water at tick 23, the vote forces 12 and 82DB8120 publishes State65 and the
water flag (height 67.94): 100 -> WipeoutGround 300 at 24 with no request (the
graphs' wipeout), the special-surface ragdoll, 382 ticks with Processed2488 bit 30,
the recovery teleports after 4.07 s; the second drop takes the KnownAir branch
(201 -> 300 at 24). With `--host-surfaces` the board lands on the water and stays
(200 201 100). `scripts/surface_grass.txt` (HOST placement at the top of the
veryslow lawn north of the spawn, ~7 % downhill): Processed2540 5 from the
landing (tick 26), one push peaks at 3.6 m/s, the board is at 0.64 m/s 50 ticks
later and creeps at 0.11 m/s (veryslow's FrictionVsSpeedNew holds it on the
slope); smooth (`--host-surfaces`) rolls on (7.05 m/s at the end of the push, 9.7
m/s down the slope) and runs out into the wall at the bottom (100 -> 500 -> 300 at
tick 284).
The 34 older scripts keep their state sequences and 0 graph diagnostics; the
planter rims north of the spawn are rough (type 2), so the scripts that land or
grind on them select rough for those ticks (carve_after_Ollie 51, grind_ledge 65,
grind_rolloff 116, carve_after_PopShuvit 24, footplant 5, offboard_grind_runout 20)
and wipeout_bad_landing votes stairs (8 -> smooth); only carve_after_PopShuvit's
speeds change (its 50-50 entry 5.97 -> 5.95 m/s, final 5.187 -> 5.178 m/s: two
landing ticks on the rough rim). No script needed re-timing.

HOST / not run: the vote needs the riding outputs (`--host-wallride` keeps smooth);
the respawn checkpoint's ground category (respawn.rs active_surface; the viewer's
teleport reply is the HOST reset spot) and the audio record (board surface,
rolling sounds) are not run; with `--host-wipeout` the graphs still read a surface State65 (the
selector's 300 is then reported and the state kept) and State69 has no consumer
(Processed2472 bit 18 is the wipeout owner's); the off-board line tests (Processed960 /
1008 / 1056) exist only with the off-board owner, so 82DB8120's 500 / 502 / 602
branches read the reset (no hit) without it.

### Push

The graph drives the push. The ordered tree attributes carry a kind-3
`push_contact` event (status & 12, contact_events.rs 82BDAAA0..ACE4): strength
1 requests the push (Processed2468 bit25) and its target speed is the
trajectory bone's per-tick translation over the animation timestep. Ground
propulsion `Toolkit_CalcPushAcceleration` 82D948B8 then limits the speed gap
with physics_mode easy MaxPushDVStart/End (1.5 m/s per tick) and
physics_push MaxPushableSpeed (8.5 m/s), along the effective deck forward. The
native force is mass_sum x change / dt, queued on the deck (tag 3) and applied
with the deck inverse mass by 82C03718: the ground update now queues it
(`ground_riding.hpp` propulsion, REF; see Ground riding) instead of the old
uniform `lab.add_velocity(forward x change)` (kept only with
`--host-air-owner`). With the graph active, A/X no longer adds the HOST
impulse; `--test-push` remains a HOST TEST input. Measured:
one mongo push from rest reaches 4.84 m/s.

### Skeleton IK (foot IK)

`foot_ik.hpp` ports skate-core `animation/foot_ik` (TU3 GeneralUpdate 82BDCA38
and its six stages: UpdateStatus 82BEDCF8, UpdateBlendValues 82BEEC00,
CalculateExternalIKOffset 82BEE390, CalculateInitialPartTransforms 82BEDF08,
BlendTransforms 82BEEEB8, foot contact 82BEFC80, UpdateDriveFrames 82BF0198 /
SolveDrives 82BF0FA8 with Math::_TwoBoneIKSolve 8296F8C0) and PostWipeoutCheck's
IK passes (feet 82BF0680 with CheckFootAgainstBoard 82BF0D70, hands 82BF0C28,
external 82BEDC10, SolvePhysical 82BF1480), plus skate-game
`physics/foot_ik.rs` (settings from physics_skeletonik / physics_animation /
physicsdeck / animation in db.big, physical-ancestor parents 82BD3720, the
reparented toe / hand targets 82BED688) and `foot_ik_queries.rs` (the toe line
tests 82DB63C0, swept with the camera's fat-line query). Per tick
(`main.cpp`, frame.rs order): the toe line tests start from the physical toes
and are published before the solve (the next tick's Processed960 / 1008); the
graph tick's mapped parts, hierarchy globals and contact bone (Processed2560)
go through the IK with the skeleton root, Skeleton12496 (the actual deck on
the ground, the blended animated board target in GroundAnimation / PhysicsAir,
the effective KnownAir board) and the processed flags (2468 incl. the contact
events' bits 23..30, 2472 hand grabs, 2480 DisableFeetTargetIK); the IK's drive
frames replace the mapped parts in `update_animation`; after the solve and the
record / COM publication the post-physics pass re-solves the physical legs so
the feet sit on the deck (SetPartTransform 82BE2A38 on the live parts and the
record). The graphs then read the IK's support failure (push / brake disable)
and the Skeleton Fill toe positions. Ground / PhysicsAir / KnownAir Enter set
SkeletonIK464.

Evidence: CTest `foot_ik_vs_rust` replays the private Rust trace
(`research/private/foot-ik-ref-stage`: 1,500 FootIkState updates over 60
random skeleton / settings cases covering all four limb modes, contact hits /
misses and support failures, 20,000 two-bone solves incl. extended / invalid
paths, 20,000 interpolation / inverse cases) word for word: 2,794,000 words, 0
mismatches. `foot_ik_rust_tests` ports skate-core `foot_ik/tests.rs` and the
post_contact tangent test plus synthetic stage checks; `foot_ik_stock_settings`
loads the stock settings (IK angles 20..165, FeetIKMaxBlendDelta 0.25,
IKBoneOnDeckBBox 0.2 / 0.07 / 0.45, deck half width 0.12, half lengths 0.295 /
0.425, PostIKMinYAxisVal 0.05, FeetRelativeHeightOnDeck 0.06). The
post-physics pass has no Rust differential (it needs a SkeletonBody); it is a
line-by-line port checked by the synthetic tests. Riding (trick_tour, 787
ground ticks): the physical foot volumes sit 1.3-1.8 cm higher over the deck
on average (the front foot no longer sinks through the deck edge).

HOST: the board offset 82BDD630 reaches the IK only from the grind air assist
(drive frame 0 and the targets through AddOffsetTransform 82BF1C68, see Grinds);
its landing / off-board owners are not run, so otherwise the record parts and
targets are the unadjusted mapped ones; IsWipeout comes from the wipeout owner
(see Wipeouts; false with `--host-wipeout`); no deck wobble record for the post-physics board
(the deck part transform); Processed2484 / 2520 = 0; the ground runtime's
flag_2722 support failure and the LandingOnDeck / biped / climbing / plant
owners that disable or retarget limbs are not run (no external / local targets
are ever set). `--host-foot-ik` (alias `--no-foot-ik`) keeps the old
behaviour exactly (mapped parts drive the skater, no post-physics pass, HOST
toes / push-brake support); `--foot-ik-trace` prints per-tick modes, blends,
flags, contact offsets, post-physics writes, the skater's world contacts and
deck-local foot positions.

### Hands

TU3 animates the fingers from data the body clips already carry (evidence and
addresses: research/HAND_ANIMATION.md; summary under Graph-driven skater, step
4). Each body clip has LEFTHAND / RIGHTHAND / FACE blend-pose streams: pose id
keys over the clip's length (`PUSHOFF_LEGS` LEFTHAND `0:2 2867:5 8191:0`, the
backside grab cycle RIGHTHAND `0:9 8191:9`). Every tick the current animation
tree turns them into a small postfix program per hand (clip keys, the blend
nodes' weights, Mirror swapping the hands) and SetUpBlendPoseStream runs it on
the hand's ACS over the 62 `POSES` frames of `SkaterLeftHand.abin` /
`SkaterRightHand.abin` (frame 0 a relaxed hand, 2..4 progressive curls, 9 the
grab grip, 32 / 57 / 58 fists), adding the result on the hand's `RIG_TPOSE`.
The viewer composes the 17 finger bones of each hand under the body's
LeftHand / RightHand bone and skins the S3SKTR06 finger joints with them.

Character: the finger joints exist only in the S3SKTR06 export (Codex,
`tools/glb_to_skater.py --native-frames`: the RX2 joints, per-vertex weights and
inverse binds instead of the GLB's collapsed 35-joint preview skin). Regenerate
it with the Pillow environment (`../skate 3 recomp/target/package-venv`, `-B`):

```text
python -B tools/glb_to_skater.py OWNED/assets/private/skater.glb private/skater-skinned.s3skater
  --skinned-character --native-frames
  --rx2-model-root OWNED/assets/private/stock/data/content/createacharacter/model/cas_db
  --rx2-parser-dir "../skate 3 recomp/tools/vendor/skate3_anim"
```

(OWNED = `../recomp build/data/installations/eca3010fa39e4723a617c970ef0e0190`;
SHA-256 DC9A254A..39704BC, 7,130 vertices, 103 joints.) In this worktree the
active `private/skater-skinned.s3skater` is that S3SKTR06 file; the previous
S3SKTR05 is `private/skater-skinned-v5.s3skater`. With an S3SKTR05 character the
viewer prints `RETAIL_HANDS unavailable` and the fingers keep the bind pose.
Every S3SKTR06 joint is skinned with its RX2 inverse bind (the model's own
skin); those binds sit within 2 cm / ~1 deg of the stock RIG_TPOSE through the
render bind transform (feet worst, hands consistent; `--hands-trace` lists every
joint).

Startup line: `RETAIL_HANDS 34/34 hand bones on skin joints; ...`. Flags:
`--host-hands` (the old HOST relaxed curl and idle flex, no game source; finger
joints then follow their hand), `--hands-trace` (bind check per joint, then each
tick's stream length, pose count, mirror flag and tree), `--inspection-offset
X,Y,Z` / `--inspection-look X,Y,Z` (HOST capture framing for the scripted
inspection camera, offsets from the deck centre).

Results (2026-10-28, hidden runs, Easy): all 36 scripts with the S3SKTR06
character, with the S3SKTR05 character (no hands) and with `--host-hands` exit
cleanly with 0 graph diagnostics and print identical logs up to `SCRIPT_DONE`
(the hands are presentation only). Close-ups (`--hands-trace` gives the hand's
world position, `--inspection-look` / `--inspection-offset` frame it) show the
authored poses: the backside grab's fingers wrap the deck edge (trick_tour,
script tick 1138 after `--advance-ticks 60`), the kickflip's free hand opens and
spreads (ride_ollie_kickflip 376), pushing and riding keep a relaxed curl (80,
270), and off the board the carrying hand hooks over the deck while the free hand
relaxes (offboard_walk_remount 110 after `--advance-ticks 60`). The old HOST
curl bent every finger the same way and pushed straight fingers through the
deck in the grab.

**Helper and twist joints** (2026-10-29, `==== helpers ====`;
research/HAND_ANIMATION.md "Helper and twist joints"). S3SKTR06 also weights the
seat, hips, shoulders and arms to 12 joints that no animation bank names:
ArmTwist, ForeArmTwist, ForeArmTwist1, ShoulderHlp, UpLegTwist and UpLegHlp, on
each side. They used to stay rigid on their physical part, which made the butt
poke out of the jeans in a crouch. TU3's presentation computes them every frame
(82474A80, called from 8278CBA0):

- the twist joints keep a fraction of their driver's x-axis twist (Attribulator
  `animation` / `twistbones`: arm -0.55, forearm -0.5, forearm1 -0.3, up-leg -0.9);
- the shoulder helpers follow part of the shoulder's swing and shrink uniformly
  past 9.343°;
- the up-leg helpers follow the thigh with part of its x swing removed.

All of this is measured against the SkaterPresentationDB RIG_TPOSE bind. The
viewer runs the same function (`presentation_helpers.hpp`) on the render pose.

- The startup line is `HELPERS TU3 twist / helper joints (82474A80): 12/12 on
  skin joints; twistbones ratios ...; RX2 binds vs rest helpers 0.013`.
- `--host-helpers` keeps the old rigid helpers.
- `--hands-trace` adds `HELPERS_BIND`, the per-joint bind check, and
  `HELPERS_WORLD`, the hips and up-legs in world space for capture framing.

Hidden comparison captures were taken in the push, the ollie anticipation crouch,
a Biped walk step, a kickflip and a grab. Each compares S3SKTR06 before the port,
S3SKTR06 after it, and S3SKTR05. With the port the seat stays round and the
shoulders stay smooth, matching S3SKTR05. The face joints are not driven: they
stay rigid on the head, as with S3SKTR05.

**Face fix** (2026-10-29). The S3SKTR06 face rig (Face, Jaw, eyes, nose, lips,
cheeks: 33 joints under Head) has no animation bone. Those joints used to fall
back to the physical head part's pose and the HOST rig bind, while Head itself
took the render pose with the RX2 binds. The two disagree whenever the head
moves, so the nose, eyes and mouth slid off the skull (user clip, crouching).
Now every skin joint without a hierarchy bone takes the palette matrix of its
nearest skin ancestor that has one: the face rides on Head. Fingers and twist /
helper joints start there and are then overwritten as before. Startup line:
`RENDER_POSE ... 24/103 joints on hierarchy bones, 75 rigid on their nearest
posed ancestor`. A hidden front close-up of the ollie crouch
(ride_ollie_kickflip tick 148) shows the face back in place.

Provenance: RECOVERED the buffer, the node writers, the stream interpreter, the
hand banks' registration and the RAW rotation fields; INFERRED the RAW
per-channel order (from the data), the ACS error on a blend without operands and
the local player's LOD 0; HOST arithmetic in the RAW rotation decode (host
sin / cos / sqrt for the XMVector polynomials and vrsqrtefp) and HOST
presentation (finger locals composed in the evaluated tick, simulation
translations instead of the presentation banks' identical offsets; the face
stream is evaluated but not drawn).

Helper joints:

- **RECOVERED:** 82474A80 and its callees, the twistbones ratios and the
  PresDB bind.
- **INFERRED:** the helper translations stay at the bind; the helper SQTs use
  the same SQT-to-matrix as the other bones; the driver locals are the render
  pose's.
- **HOST:** the driver rotations are read back from the render matrices, and the
  host's acos / atan / sin / cos / sqrt are used.

### Observation table

`animation_phase.rs` field -> what this viewer publishes. **REF** = the
reference producer formula on lab output (inputs that are themselves stand-ins
are named); **HOST** = explicit stand-in for a native producer the lab lacks
(also labelled `HOST` in `graph_skater.cpp`). No field is left absent: every
family reads its publication and throws on an absent producer.

| Field (C++ / reference) | Kind | Value | Native producer / missing owner |
| --- | --- | --- | --- |
| dt | REF | `lab.timestep()` | simulation time step |
| score_packet | REF | reset each tick | (per-tick reset, not an observation) |
| manual_exit | REF | PhysicsGround Fill 82D3A388: the manual controller's opposing-motion byte (CalcManualEffect 82C047F0 result+81, `ground_riding.hpp`); false outside PhysicsGround and with `--host-air-owner` (HOST) | Animation168 |
| deck_yaw_pitch | REF | 82BE1AE8 on the previous pose's board-part forward | Skeleton 536/540 |
| offboard_cadence_phase / locomotion_state / ground_slope_type / biped_ground_thin | REF | the completed tick's OffBoard 80 / 84 (ProcessOutput 82DB7218..7258 from the shared Biped cadence 720 / 716, every state) and 88 / 330 (BipedGround Fill 82D32D38; the reset outside 500 / 502) (`--host-offboard`: the HOST reset) | OffBoard 80/84/88/330 (`offboard_owner.hpp`) |
| action.dropping_in | REF | Grinds 324 of the completed tick (tipslide drop-in byte, Fill 82D42788; reset false; `grind_state.hpp`) | Grinds 324 |
| toggle_board.grabbing_object | REF | OffBoard 304 of the BipedGround Fill (false: the viewer registers no grab objects; the grab manager runs empty) (`--host-offboard`: the HOST reset) | OffBoard 304 |
| toggle_board.holding_board / free_board / retrieval_active | REF | SkateboardController FillPhysOut 82D76D20 of the completed tick: state_448 == 1 / 2..4 / 4 (`offboard_possession.hpp`; false with `--host-offboard`) | OffBoard 311/312/313 |
| toggle_board.retrieval_blocked | REF | state flag 87 = Processed2484 bit 10 (IsStumbling) (`--host-offboard`: the HOST reset) | State87 |
| toggle_board.yaw_radians | REF | 82D76D20: the quadrant angle of the board (or the hidden retrieval start) about the effective root, from bone 11 (root x drive frame 11) (`--host-offboard`: the HOST reset) | OffBoard 36 |
| toggle_board.pitch_radians | REF | 0 | Fill writes 0.0 |
| runout.offboard_flag_331 / offboard_velocity_128 | REF | OffBoard 331 (BipedAir Fill 82D30300 true / LandingOnDeck Fill 82D4DFC8 the manager's trajectory, else the reset) / OffBoard 64 (the shared Biped velocity 512 every state; BipedAir's sampled velocity in 501) (`--host-offboard`: the HOST reset) | OffBoard 331 / 64 |
| runout.reckoning_velocity_16 | REF | Skeleton+16176 COM velocity (deck velocity without a skater: HOST) | Reckoning16 |
| runout.reckoning_up_96 | REF | reckoning up | Reckoning96 |
| runout.skeleton_vector_0 | REF | the effective skeleton root Z of the completed tick (the way the skater faces, negated while mirrored); before the first root: effective deck Z (HOST) | PhysOutSkeleton 0 (82BBA60C..620) |
| runout.animation_mirrored | REF | actor stance | ISkaterAnim virtual 28 |
| wipeout.over_599 / no_support_time_548 / profile_148 / below_surface_82 / hips_right_angle_496 / hips_up_angle_500 | REF | Wipeout300 Fill 82D3EEE8 of the completed tick in WipeoutGround (`wipeout_owner.hpp` fill: recovery over / no-support time / control profile / below-surface flag / hips angles against the contact normal), else the reset values (false / 0); `--host-wipeout`: reset values (HOST) | Wipeout300 Fill, state flag 82 |
| wipeout.collision_time_144 | REF | Wipeout300 Fill: the predicted collision time of the wipeout prediction (trajectory world query), else FLT_MAX (82DE3F38 reset); `--host-wipeout`: FLT_MAX (HOST) | Wipeout300 Fill |
| wipeout.orientation_y | REF | physical record pose[23] Y.y (deck Y.y without a skater: HOST) | Skeleton Fill 82BE1E94 |
| landing.height | REF | dot(COM - deck position, reckoning up) | PhysOutAnimation 72 (82DB7A38) |
| landing.spin / kind | REF | `CalcLandingQuality` 82DE61D0, reset every tick; inputs the overall normal (Collision+32, BoardGround 82C07D20; HOST lab contact mean with `--host-wallride`) and the air reckoning spin speed (Reckoning1572; Ground Enter clears it first) | conditioner 92/96 |
| landing.last_good_landing_velocity | REF | MotionHost riding state | Specific MG +3156 |
| prelanding.air_444 | REF | the common ProcessOutput 82DB7044: the trajectory selection's wall ride (selector 9661, see Wall rides); `--host-wallride`: false (HOST) | Air 444 |
| prelanding.offboard_316 / offboard_319 / offboard_time_32 | REF | OffBoard 316 (the landing manager publication 82D79420 in 501 / 503) / 319 (no producer: the reset) / 32 (BipedGround Fill, BipedAir time remaining, LandingOnDeck time to land) (`--host-offboard`: the HOST reset) | OffBoard 316/319/32 |
| prelanding.air_normal_144_y / air_normal_36 | REF | Air 144 / Air 32 landing normal Y of the completed tick: PhysicsAir Fill 82D34E90 (144 = its landing normal), KnownAir Fill 82D36880 (32 = 144 = the selection's landing normal), else the ProcessOutput reset (world up / 0); `--host-air-owner`: overall contact normal Y (HOST) | PhysicsAir / KnownAir Fill (`air_trajectory.hpp`) |
| prelanding.animation_16_x | REF | previous lateral tilt | AnimationFeedback 82DEFB6C |
| prelanding.com_velocity_y | REF | Reckoning16.Y | Skeleton+16176 |
| prelanding.air_437 / air_remaining_184 | REF | KnownAir: true / collision time - time in state (`known_air.hpp`, the trajectory selector's world query); PhysicsAir: false / 4.0 while its all-missed latch holds, else 0; ground: false / 0; `--host-air-owner`: ballistic (HOST) | KnownAir 437 / 184, PhysicsAir Fill 184 |
| prelanding.animation_height_72 | REF | as landing.height | PhysOutAnimation 72 |
| air_leg.com_velocity / com_position / system_up / animation_height | REF | Reckoning16 / Reckoning64 / reckoning up / as landing.height | Skeleton+16176/16144, Reckoning1152 |
| air_leg.right_toe / left_toe | REF | Skeleton Fill 82BE1D98: physical toe parts 19 / 15 through the adjacent inverse part frames 20 / 16 (`foot_ik.hpp` physical_toe_positions); `--host-foot-ik`: record parts 20 / 16 translations (HOST) | foot IK owner |
| air_leg.offboard_316 | REF | OffBoard 316 (the landing manager publication in 501 / 503, else the reset) (`--host-offboard`: the HOST reset) | OffBoard 316 |
| air_leg.remaining_air_time | REF | Air 184 as above (`--host-air-owner`: ballistic, HOST) | Air 184 |
| action.physical_conditions.requests_dismount | REF | state flag 77 (player_state publication.rs 82DB78A8..78DC): Teleporting 702's published next state 500 (Processed2496, an off-board checkpoint of the respawn history) refreshes three dismount-request publications (`--host-respawn` / `--host-offboard`: false, the teleport is on the board) | State77 |
| action.physical_conditions.state, gameplay.state | REF | the selected state of the completed tick: CalcSuggestedState 82D8ADE8 + SetPhysicsState 82DB8540 (`state_selector.hpp`, main.cpp `game_owner_tick`): 100 / 101 / 102 / 103 / 200 / 201, the grind, wipeout and plant states and the off-board 500 / 501 / 503; `--host-air-owner`: 100 ground/takeoff, 200 air (HOST) | PhysOut State16 |
| gameplay.wants_runout / physics_wiping / wants_wipeout | REF | IsRunout 82DB9188 (State78) / Processed2468 bit 18 (State59, the graph's Wipeout attribute) / IsWipeout 82DB9100 (State65) after the completed tick's checks (`wipeout.hpp`); State63 = LandingOnDeck's board flip (82D4E0E8: turning and time to land < .02; `--host-offboard`: false); `--host-wipeout`: false (HOST) | state flags 78/59/63/65 |
| gameplay.body_flipping | REF | air reckoning flip_active (`air_reckoning.hpp`), started by BeginBodyFlip 82D8EAB0 from KnownAir's CalculateBodyFlipSpeed 82D35F40 (`known_air.hpp`) | Air 441 (82DB70D0) |
| gameplay.bumped | REF | IsBumped 82BA7310 on the conditioned deck acceleration | anim_motion/bumps |
| gameplay.grabbing_object / retrieving_board / dropping_board / in_biped_air / hippy_hurdling | REF | OffBoard 304 / 328 (BipedGround Fill; 328 also BipedAir Fill), 323 / 322 (SkateboardController Fill), 317 (the landing manager publication in 501 / 503) (`--host-offboard`: the HOST reset) | OffBoard 304/323/322/328/317 |
| gameplay.handplant_flags / handplant_time | REF | the HandPlantManager animation flags (bits 28..31) / its phase of the completed tick (common ProcessOutput 82DB7130..7180, `plants.hpp`); `--host-plants`: 0 (HOST) | Air 324 / 320 |
| gameplay.handplant_thresholds | REF | anim_handplant/default (db.big) | HandPlantManager settings |
| gameplay.footplant_active / duration / contact_time | REF | FootPlantManager Fill 82D71040 of the completed tick (perform or the planted release, Start's duration, the predicted contact time; reset values without a hit, `plants.hpp`); `--host-plants`: false / 0 / 0 (HOST) | Air 448 / 212 / 208 |
| gameplay.time_to_skitch | REF | -1 | ground update writes -1 without a skitch target |
| gameplay.skitch_transition_time | REF | anim_skitching LongSkitchIntoReachTime | AnimationProfile |
| gameplay.time_to_land / time_to_land_valid | REF | Air 184 / Air 437 as above (`--host-air-owner`: ballistic, HOST) | Air 184 / KnownAir 437 |
| gameplay.offboard_* (time_to_land, air_scalar_92, air_translation, landing_normal, committed_to_motion, obstacle_distance, edge_distance, trajectory_time, trajectory_valid) | REF | OffBoard 32 / 329 / 112 / 116 (BipedGround Fill); 92 / 96 / 192 / 331 (BipedAir Fill; 92 / 192 / 331 also LandingOnDeck Fill); 120 (no producer: the reset) (`--host-offboard`: the HOST reset) | OffBoard 32/92/96/192/329/112/116/120/331 |
| gameplay.reached_apex | REF | Reckoning16.Y < 0 | 82BA5C78 |
| gameplay.can_land_on_board / landing_turning | REF | OffBoard 316 (the landing manager publication in 501 / 503) / 318 (LandingOnDeck Fill) (`--host-offboard`: the HOST reset) | OffBoard 316/318 |
| gameplay.grind_contact | REF | Grinds 318 (tipslide / 5-0 / backslash front end, Fill) or 322 (no producer, reset 0) | Grinds 318/322 |
| gameplay.wheel_contact / trucks_or_deck_contact | REF | BoardGround wheel / truck-deck part in_contact (FillPhysOut 82C02A80; lab contacts with --host-board-contacts) | Collision 3296..3299 / 3472/3475 |
| gameplay.tricks_blocked_on_stairs / moving_object | REF | false / state == 502 | constants of the reference |
| action.gameplay_conditions | REF | copy of gameplay | (same publication) |
| native.centre_of_mass_velocity / system_up | REF | Reckoning16 / reckoning up | Skeleton board frames, Reckoning1152 |
| native.board_reckoning(_z) | REF | reckoning ground frame | Reckoning752 (82DB70A0) |
| bump_acceleration | REF | 82DF0508 on the deck acceleration | PhysOutAnimation 112 |
| gesture.ground321 | REF | Processed2480 bit 12 of the preceding ProcessInput = the HippyJumping attribute (extended_attributes.rs); `--host-offboard`: false (HOST) | 82DB74D8 |
| gesture.state_offboard75 / selections / suppress_up / force_brake_bypass | REF | category == 500 / [0,1,2,3] / false / false | category 500; AnimationProfile |
| shove.interaction_trigger | HOST | false | interaction probe (Processed 1792 owner) |
| shove.direction / in_biped_category / board_on_ground / animation_height | REF | 0 / false / false / as landing.height | 82DB7E38, State75, OffBoard 311 |
| grind.grinding / grind_name / crouch | REF | FilteredState 82DE5BA0 grind: category 3 in 400..405 with the cached GrindState (Grinds 156 chromosome name, 132 crouch); reset false / "" / 0 otherwise | FilteredState grind |
| grind.ground_axis / board_axis / ground_flag_273 / animation_mirrored / height | REF | deck velocity / effective Z / flipped / stance / as landing.height | Motion80, Basic128, Motion273 |
| grind.twist | REF | 82BE2148 on physical record parts 10/6 (0 without a skater: HOST) | Skeleton 504 |
| grind_conditions.filtered_grinding_80 | REF | filtered grinding (as grind.grinding) | filtered output |
| grind_conditions.blunting / approach / trick_out / air_grind / dropping_in | REF | Grinds 136 (published family, reset u32::MAX) / animation chromosome 268[0] / Grinds 240 (classification 104) / Air 443 = selector 9653 grind lock / Grinds 324 (`grind_owner.hpp`) | Grinds 136/268/240, Air 443, Grinds 324 |
| grind_conditions.air_time_184 | REF | Air 184 as above (`--host-air-owner`: ballistic, HOST) | Air 184 |
| conditions.speeds.speed / forward_speed | REF | \|v - n(v.n)\| with the reckoning ground normal / v . effective Z | SkateboardMotion 164 / 168 |
| conditions.speeds.speed_and_slope | REF | 82DB5E10 with physics_heading curves; wheel normal Y (BoardGround; HOST with `--host-wallride`) | SkateboardMotion 192 |
| conditions.physical_state.category / grinding / grind_name | REF | FilteredState 82DE5BA0 over the published state / filtered grinding / filtered grind name text; its stairs counter reads Collision+16 (the wheel surface vote, see Surfaces; `--host-surfaces`: HOST surface 0, the counter always advances) | filtered output |
| conditions.time_since_last_input | HOST | 0 | Processed2748 (bit 2472.23 has no producer; the reference also publishes 0) |
| conditions.mirrored / riding_fakie | REF | actor stance | 82BA4C30 / 82BA4C78 |
| conditions.push_brake.ground_axis_y | REF | Ground80 Y: BoardGround 82C07D20 wheel normal of the completed tick (wheel contacts and line queries, `wallride.hpp`); `--host-wallride`: the mean lab wheel contact normal (HOST) | Ground80 |
| conditions.push_brake.skeleton_disables_push_brake | REF | SkeletonIK3185 support failure of the completed tick's IK update (`foot_ik.hpp`); `--host-foot-ik`: false (HOST) | foot IK owner |
| conditions.push_brake.maximum_ground_angle_degrees | REF | anim_motion/pushing disable_push_brake_at_slope | AnimationProfile |
| riding_conditions.com_velocity / skate_up_y | REF | Reckoning16 / deck Y.y | Skeleton+16176, deck basis |
| riding_conditions.skeleton_x / skeleton_z | REF | previous tick's skeleton root X / Z, GetEffectiveRoot 82BE3650 (skeleton_root.hpp) | PhysOutSkeleton 432/464 |
| riding_conditions.surface_up_y | REF | Ground80 Y as above (`--host-wallride`: HOST) | Ground80 |
| feedback.turning.field_32/36/52/56/60 / body_168 | REF | turn conditioner 82DEFF38 / forward speed | PhysOutAnimation 32..60 |
| feedback.crouching.body_84 / body_164 / animation_height_72 | REF | deck velocity Y / ground speed / as landing.height | 82DB6EC0 |
| feedback.crouching.body_188 / force_516 / ground_force_520 / minimum_crouch_528 / deck_angle_532 | REF | Pumping 82D8F228 (deck-angle input 0: HOST carrier) | Pumping +44/56/60/64/68 |
| feedback.pumping_acceleration | REF | Pumping | Ground 268 |
| body_tilt.lateral_tilt / filtered_category | REF | ReckoningFrames 82D8C4F8 / filtered category | Reckoning1248 |
| body_tilt.body_spin_speed | REF | air reckoning spin speed (BodySpin 82D8BF58 in UpdateAirStates 82D8DBD8; 0 on the ground: Ground Enter / PhysicsAir exit clear it) | Reckoning1572 |
| fakie.category / doing_trick / deck_velocity / ground_projected_speed | REF | filtered category / MG flag / deck velocity / ground speed | |
| fakie.external_velocity | REF | CentreOfMassFilter 82DE56B0 | Reckoning0 |
| fakie.grind_state | REF | the selected state (as gameplay.state) | State16 (PhysicalPlayer) |
| fakie.board_axis | REF | previous tick's effective skeleton root Z (82BE3650) | Skeleton+0 |
| physical_stance | REF | previous packet (regular_stance, riding_switch) | AnimOut 10374/10371 |
| foot_frame.left_foot / right_foot | REF | physical record parts 15 / 19 | Skeleton record |
| foot_frame.deck_position / deck_y / deck_z / skateboard_flipped | REF | deck body + basis, previous packet board_flipped | 82C02D0C, Processed2468 bit 20 |
| board_present / physical_28_byte75 / time_since_teleport | REF | OffBoard 311 / category == 500 / MG riding state | OffBoard 311, category 500 |
| AG: grind + off-board discrete intents | REF | input module producers | 825999F0 |
| AG: off-board analog effective skeleton Z | REF | previous tick's effective skeleton root Z (82BE3650) | Skeleton+0 |
| AG: off-board analog biped correction | REF | the Biped contact correction direction while active (OffBoard 288 iff 333) of the completed tick | OffBoard 288/333 |
| AG: off-board discrete air reckoning byte | REF | false: the ProcessOutput reset (82DB6EE8 -> 82DE53F0) clears it every tick; KnownAir Fill 82D36880 sets it only under Processed2468 bit 3 (no producer in the viewer) and the Wipeout300 Fill (output.rs) does not write it | Air 452 |
| listener context (magnitude threshold, bumper states, actor flags, push preferences, capabilities 0x1C0, difficulty easy 0, TU3 bail X) | REF | db.big / reference PlayerControls defaults | |
| listener physical_state | REF | the selected state (as gameplay.state) | State16 |

Shared lab inputs: the **wheel normal** (Ground96/80 -> Processed464) and the
**overall normal** (Collision+32) are REF since the wall ride port: BoardGround
82C07D20 after each solve over the solved contact rows and the wheel lines
(see Wall rides). With `--host-wallride` they are the old HOST stand-ins: the
normalised mean of the tick's wheel contact normals (normal Y > 0.5) and of all
board-part contact normals, held while nothing touches. **Time-to-land**
is REF: KnownAir's world trajectory query (Air 184 / 437 / 32 / 144, see State
selection and KnownAir); the old stand-in, the deck's ballistic time to the
last grounded deck height under the body gravity word, is published only with
`--host-air-owner` and otherwise logged for comparison.
**SpeedWobble+36** (turn conditioner input) is REF: the amplitude of the
SpeedWobble 82C0DBE8 the ground steering now runs (completed tick).

Totals over the 180 individually published fields (including `dt` and the four
AG intent-merge inputs; grouped rows above): **178 REF**, **2 HOST**, **0
absent** (before the feedback ports: 70 / 110 / 0; before the skeleton root
port: 99 / 81; before the air reckoning port: 103 / 77; before the state
selection / KnownAir integration: 106 / 74; before the skeleton IK, ground
riding and grind ports: 117 / 63; before the wipeout owner: 128 / 52; before
the wall ride feed: 138 / 42; before the plant owners: 141 / 39; before the
off-board owner: 146 / 34; the slide / revert owners change no row: they make
the selector inputs Processed2732 / 2744 REF and add states 101 / 102 to the
published state; the surface port, the respawn history and the camera subject
change no row either (the surface port makes the FilteredState stairs counter's
Collision+16 REF and feeds State65 (wants_wipeout) from the special surfaces, see
Surfaces; State77 keeps its REF row, now with its producer for an off-board
checkpoint); `--host-offboard` gives back the off-board owner's 32 rows,
`--host-plants` the plants' 5, `--host-wipeout` the wipeout's 10,
`--host-foot-ik` the IK's 3, `--host-wallride` the wall ride's 3,
`--host-air-owner` returns to 106 / 74). The skeleton root
(SkeletonRootFrames 82BE0318, `skeleton_root.hpp`) now also places the physical
skater (every part at animation_to_world x part, ground and air) and gives the
animated air board target (82BDDA5C) for the hook; the reckoning frame it reads
follows the air reckoning in the air (see Air reckoning). The remaining HOST
fields by missing owner: unidentified producer 1 (Processed2748); interaction
probe 1. (Off-board / biped / board possession 28, the state flags 77 / 87, the
runout drive frame 0 and Processed2480 bit 12 -> 0 with the off-board owner;
hand / foot plants 5 -> 0 with the plant owners, see Plants; BoardGround wheel
normal 2 -> 0 and Air 444 1 -> 0 with the wall ride feed, see Wall rides; air
state and KnownAir 9 -> 0 and PhysicalPlayer state
selection 3 -> 0 with the state selection; grinds 7 -> 0 with the grind owners,
see Grinds; foot IK 3 -> 0 with the skeleton IK; wipeout state 10 -> 0 with
the wipeout owner, see Wipeouts; hand / foot plants 5 -> 0 with the plant
owners, see Plants; the ground manual owner's Animation168 is REF
since the ground riding port.)

`S3DECK02` profiles run the full seven-body board: four wheel spheres, two truck
capsules, six joints, two truck drives and the existing deck. Every fixed tick
runs contact -> joint -> drive passes, then body integration. Retail board
geometry now follows all seven bodies through original per-vertex bone
ownership. Optional GP volumes come from actual world-space collision records.

`S3DECK01` still deliberately runs the old free-deck lab. There is no automatic
physics fallback. This is not a skater controller: arrows add velocity as an
explicit host test input. With the graph skater, A/X pushes through the graph
(see Push above). Original island/broadphase
scheduling remains outside this viewer. See `research/BOARD_ASSEMBLY.md` and
`research/JOINTS.md`.

## Build and run

Regenerate the ignored joint/drive row-builder includes first. Generate
`private/board.s3deck` from retail db.big and the existing legacy deck profile
using `tools/physics_attrib_dump`. The deck viewer links the animation tree:
the root option `SKATE3_BUILD_ANIMATION` (default: the value of
`SKATE3_BUILD_DECK_VIEWER`) adds `animation/` with all five modules after the
viewer's `skate3_assets`, and its tests join the root CTest (data-gated on the
owned stock install and `../skate 3 data/game/data/big/db.big`).

```powershell
cmake -S . -B build-vulkan-debug -G "Visual Studio 17 2022" -A x64 -DSKATE3_BUILD_VIEWER=ON -DSKATE3_BUILD_DECK_VIEWER=ON
cmake --build build-vulkan-debug --config Release --target skate3_deck_viewer
build-vulkan-debug/tools/deck_viewer/Release/skate3_deck_viewer.exe private/board.s3deck PATH/University.skate
```

`VIEW_DECK.cmd` selects `private/board.s3deck`. Pass
`scripts/Run-Viewer.ps1 -Mode Deck -Profile private/deck.s3deck` for a deliberate
legacy free-deck test. The retail assets use the shared viewer/renderer; the
playable controller is separate.

Export the stock board from owned Xbox archives once (Pillow and NumPy needed):

```powershell
python tools/retail_board_export.py --reference-root "../skate 3 recomp" --game-data "../skate 3 data/game/data" --attrib-dump build/tools/physics_attrib_dump/Release/skate3_physics_attrib_dump.exe --output private/retail-board
```

The launcher automatically loads `private/retail-board/board.s3skater` when
present. Geometry, textures and provenance remain ignored/private. See
`research/BOARD_RENDER_ASSETS.md` for source hashes and binding limitations.

## Living world

`--living-world` adds the population: census pedestrians, traffic on the RAIN roads and ambient AI skaters on the
district's recorded lines, at the Free Play sliders' density (pause menu > Free Play > X Settings). Inputs, TU3 rules,
what is still HOST, verification and the other `--lw-*` flags: research/LIVING_WORLD.md "Port (deck viewer)".
Regenerate the inputs with tools/livingworld/convert_{peds,vehicles}.py, pack_population.py and pack_aipaths.py
(research/LIVING_WORLD.md "Data" / "Models"). The ambient AI skaters need no converted input: their characters are the
game's usable `characters_marquee` records (db.big: the pros, Cuz, Seb), a cast of 5 drawn at start-up and built from
`content/marquee.big` at run time into the cache `private/cas/marquee` (`--lw-ai-cast a,b,c` fixes the cast for a test;
research/LIVING_WORLD.md "Third request 2026-11-12c"). `--lw-list-clips` prints the pedestrian and skater bank clip names (to check
the clip names the population plays). Each spawn draws its clothing / paint colours from the model's colour lists (the
S3CENSUS2 `model` lines) and fades with the camera distance (pedestrians 45 -> 55 m, vehicles 65 -> 75 m; dithered, HOST);
AI skaters fade in over a second and join another line within 4 m at the end of theirs. The `LIVING_WORLD tick` trace
counts `line joins` and skaters `at a line end` (research/LIVING_WORLD.md "Colours and fade"). Pedestrians walk the game's
navmesh (`<map>.s3navmesh` from tools/livingworld/navmesh_data.py + pack_population.py; TU3's NoRoadWander targets, A* paths;
research/LIVING_WORLD.md "Pedestrian navmesh"); cars drive the intersection passages and stop at the unlit intersections.
The pedestrians within 5 m of the skater put their skater collision capsules into the board / skater solve (DeckLab
`set_external_capsules`, group 11; the S3CENSUS3 `collision` lines): the board and the skater's body hit them, TU3's
skeleton feedback bumps the skater or makes it bail on the usual contact limits, and a touched pedestrian is knocked
down. The trace counts `knockdowns (N by capsule contact)`, and `events=1` prints each `skater contact` (research/LIVING_WORLD.md "The
skater hitting pedestrians").
More capture diagnostics: `drive=1` with `stand_in` (the population follows the stand-in; `follow=drive` puts the camera
behind it) and `events=1` (`LIVING_WORLD_EVENT` lines for every visible pop with distance, angle and reason, vehicle jumps,
pedestrian steps off the navmesh, and `LIVING_WORLD_PED` tracks to plot over the mesh). Capture diagnostics come from the environment, `SKATE3_LW_DIAG="key=value;..."`
(living_world_system.hpp `Diagnostics`): `follow=ai|ped|car` (camera; use with `--standard-camera --no-retail-camera
--advance-ticks 1` so the camera is free), `ped_ahead=D;ped_side=S;ped_face=DEG` (a pedestrian placed in front of the
moving skater), `stand_in=V;stand_in_heading=DEG` (pedestrians react to a point moving at V m/s from the player instead:
a hidden run cannot push the graph skater, `--test-push` is HOST-only and `--script-input` runs before the population;
`--script-input` with `--record DIR` plays the script live, so the real skater can ride into a `ped_ahead` pedestrian),
`no_avoid=1` (pedestrians do not step or jump aside: a skater collision test), `no_give_way=1` (no give-way between pedestrians),
`ped_toward=D` (while the skater is stopped, a pedestrian walks at it from D m away every 15 s; prints the closest approach),
`freeze=ai_air|ai_flip|ai_push|ai_grab|ped_avoid|ped_fall|ped_down|ped_getup|car_stop` (the population stops at that moment
for a still screenshot; the player keeps going, so keep `--frames` short). Example (a knockdown):
Second pass (2026-11-12b) keys: `float=1` (`LIVING_WORLD_FLOAT`: pedestrian feet against TU3's ground line test), `ground=old` (the previous
height rule, to compare), `ai_graph=off` (ambient AI skaters on the clip state machine instead of the stock-graph pose), `freeze=ai_grind|ai_land|
ped_attack`, `freeze_after=N` (skip the first N AI moments); with `zombie=1` the trace counts chases and takedowns and `events=1` prints each one.
`SKATE3_LW_DIAG="follow=ped;ped_ahead=2;stand_in=6;freeze=ped_fall"` with `--living-world --hidden --standard-camera
--no-retail-camera --advance-ticks 1 --no-controller --frames 3000 --screenshot out.png`.

Since the 2026-11-12 bug pass (research/LIVING_WORLD.md "Bug pass 2026-11-12"): pedestrians start, stop and turn with the
game's transition clips (TU3's IntentGen and pedestrian motion graph, living_world_locomotion.hpp; the clips, branch windows
and speed rows come from db.big `livingworld_entity_animation` at run time: the `LIVING_WORLD animation set` lines), cross the
navmesh's tile borders (`navmesh N polygons (M tile-border bridges)`), give way by TU3's rules of the road; vehicles are solid
boxes in the board / skater solve (collision group 8: a hit over 9 m/s bails, a slower one bumps) and AI skaters solid
capsules; a contact staggers a pedestrian under a 3 m/s closing speed and knocks it down above; in zombie mode the
pedestrians take the `zombie` animation set with the zombie arm layer, run at the skater beyond 15 m and walk within.
More diagnostics keys: `snaps=1` (a `LIVING_WORLD_SNAP` line whenever a pedestrian's or AI skater's pose or placement jumps
between two updates, with the clips, and a `LIVING_WORLD_SNAPS` summary every 600 updates; limits `snap_bone` m/s,
`snap_turn` deg/s, `snap_root` m/s), `zombie=1` (zombie mode without the cheat code or Free Play), `car_ahead=D` (a census
car parked D m ahead of the moving skater, side on); `events=1` also prints `stuck pedestrian` lines (the HOST safety net)
and the update's cost. Two more environment probes: `SKATE3_LW_CLIP_PROBE=<clip>[,<bone>...]` (every stored frame's trajectory
and bone positions of a pedestrian clip) and `SKATE3_LW_CLIP_LINKS=<clip>,<clip>,...` (for every ordered pair, how far the
first clip's last frame is from the second's first, and its nearest frame: which clips chain). A hidden run that needs the
population to react to live input plays its script with `--script-input FILE --script-live` (one tick a frame).
The `LIVING_WORLD tick` trace also counts `vehicles hit`, `AI skater contacts` and the contact shapes in the solve.

## Session marker

The game's marker, using the same buttons as TU3 (input.cfg):
- **Hold LB** to open the original LB quick menu (hud2/hudphonelist).
- **LB + D-pad down** places the marker at the board.
- **LB + D-pad up, held** returns to the marker. The hold needed is 0.2 s up to 100 m away, growing to 1 s at 1000 m;
  nothing happens within 0.5 m. One return per hold.

The return is the game's teleport (Actor::Teleport -> Teleporting 702 -> TeleportPlayerNow), the same route as the bail
respawn and the Challenge Map Locations teleports: the skater arrives on the board (or standing, for a mark placed on foot)
in the animation pose on the teleport tick, and the camera cuts. As in TU3, no return while teleporting, once a bail's
reset is committed, or once a bail has settled into its automatic respawn (a bail still tumbling may return). While the
buttons are held TU3's TV static (postfx_basictex_fisheye_noisePS) replaces the scene with the hold, fully over the cut
(the noise texture itself is a HOST hash stand-in).
While LB is held, D-pad up belongs to the quick menu, not a nearby sign-up.

`--marker-test A,B` places at tick A and holds the return from tick B for 2 s, logging `MARKER frame N placed` /
`teleport`.

TU3 functions, the quick-menu movie API and what is still HOST: research/SESSION_MARKER.md.

## Pause menu submenus

The pause crossbar rows open the game's own screens (research/PAUSE_SUBMENUS.md lists each one with its TU3 evidence):
- **Learn > Trick Guide**: categories, tricks, descriptions and the stick gestures / buttons for each trick.
- **Learn > On Screen Help**: A opens the two options; *Enable Trick Analyzer* shows the gesture of each trick you land,
  *Manual Meter On* shows the manual balance meter (right stick). Picking one turns the other off and closes the menu.
- **SinglePlayer > skate.Profile: Career**: progression, stats and personal bests (LB / RB tabs). No career save yet, so the
  numbers are zero.
- **Options > Game Settings**: Difficulty (Play Mode), Audio, Video (with Video Calibration), Control and Online settings.
  Changing **Play Mode** (Easy / Normal / Hardcore) reloads the district in place with that physics when you close the menu.
  The **HUD** setting (free skate video settings) hides the trick display. Other values are kept for the session only.
- **Options > Music Player**: volume, Interactive / Playlist mode and the song list (Down enters the list, X turns a song
  on / off, A marks it playing). Song names are not decoded yet and there is no music playback.
- **Options > Extras**: Enter Cheat Code opens an entry popup over Extras (the game's `popup/sk8popup` movie, titled with TU3's
  `ID_EXTRA_CHEAT_CODE`; HOST: it stands in for the console keyboard TU3 pushes there, research/CHEAT_CODES.md 1a). Type the code
  on the keyboard (codes are case-sensitive as in TU3; the keys are under **Typing** below), Enter or A accepts, Esc or B cancels
  and leaves Extras as it was. After the popup has closed TU3's result popup shows and the cheat is applied (research/CHEAT_CODES.md):
  `streetsweeper` (moved world objects back, their SKATER.P records cleared), `zombie` (Free Play only: pedestrians chase you,
  needs `--living-world`), `miniskaters` / `mcfly` (Free Play only: small big-headed skater / board without trucks and wheels;
  enter again to switch off; leaving Free Play switches them off), `deadspacetoo` (Isaac Clarke unlocked), `dontbesomayo`
  (Miracle Whip park objects and clothing unlocked). Unlocks are saved to the profile; the switches last the session. Credits,
  Videos list.

- **Create > Replay Editor**: the last 3 minutes of play are recorded (30 fps). RB plays / pauses, LT / RT scrub, D-pad
  left / right jump to the start / end, A opens the Pro Edit Menu (Follow / Tripod / Game camera, Speed, Shake), B leaves.
  In the Follow camera the right stick turns the view. People and cars stand still during a replay.
- **SinglePlayer > Edit Skaters > Edit Skater**: Create-A-Skater with the game's parts (hats, tops, pants, shoes, boards ...).
  Pick parts, back out and close the pause menu: the skater is rebuilt (about 3 s, needs the old recomp project's
  package-venv) and the district reloads with it. No live preview yet.
- **Create > skate.Park > New Park**: pick a lot and template, A takes you to that park. In a park, **LB + B** opens the
  park editor: the left stick moves the cursor (the camera follows it), the right stick turns the camera, A / X choose an
  object (Terrain / Other / Props tabs on LB / RB), up / down nudge it, left / right turn it, A places it (its outline shows
  where), Y deletes the nearest placed object, B leaves; the park then reloads with your objects (solid, rideable, and their
  rails and ledges grindable). Layouts are kept in `private/parks/<map>.layout`.

- **SinglePlayer > Party Play** (the DLC's screens): left / right the number of players, A; up / down a player, left / right
  their pro, A; left / right the event (Spot Battle, S.K.A.T.E., Hall of Meat, 1-Up), A; left / right the location, A takes you
  to that challenge's spot (its district reloads there). B goes back a page. The party rounds themselves are not in yet.

One-time data: `tools/park/convert_park_objects.py` (park objects), `tools/cas/cas_setup.py` (Create-A-Skater), both with the
old recomp project's package-venv python, `python tools/menus/prepare_party_play.py [DLC data folder]` (Party Play's movies and
strings from the extracted DLC), then `python tools/menus/export_menu_data.py`.

- **SinglePlayer > Edit Skaters**: your card shows a picture of your skater (taken from one frame about 1.5 s after a map
  loads, so you may see a one-frame camera cut then). X names the team and Change Name renames your skater: each opens the name
  popup over the screen (TU3's titles `ID_TEAM_MANAGEMENT_ENTER_NEW_TEAM_NAME` / `..._TEAMMATE_NAME`, the current name to start
  from, 16 characters; **Typing** below). Y picks a team logo, Import Skater shows the import list (empty: there are no other profiles' saves). Kept in
  `private/cas/team.txt`.
- **Create > Save Park** (in a park): type a name for the park in the name popup (Enter saves, Esc cancels; **Typing** below);
  My Parks then lists it under that name. **Create > skate.Reel > My Replays / My Photos** open the game's browser (empty: replays and photos are not saved yet).
- **Create > skate.Park > My Parks** lists the parks you have placed objects in (A loads one); **Tutorial** takes you to the
  park tutorial's sign-up spot in StartPark.
- **Typing** (the cheat code, the team and skater names, a park's name): every text entry is the same popup over the screen
  that asked (HOST: TU3 shows the console keyboard there), and they all take the same keys. `|` is the caret; a selection
  shows between `[` and `]`. Characters type as your keyboard layout gives them, and a held key repeats at your Windows rate.
  Backspace and Delete erase, Left / Right / Home / End move the caret (hold Shift to select), Ctrl+A selects all, Ctrl+C
  copies and Ctrl+X cuts the selection, Ctrl+V pastes (only the characters the entry takes, as many as fit; Ctrl+Insert,
  Shift+Delete and Shift+Insert work too). Enter or A accepts, Esc or B cancels. The pad itself only has A and B. A new text
  entry must use this popup (AGENTS.md, PROJECT_MEMORY.md "Text entry").

Not available: the Party Play rounds, the park tutorial's challenge, Community parks, and the online rows.

Pad recording (`--pad-record BASE`, playtest launcher `play-natepop.bat`): every physics tick of play, from the first tick
after a map loads, is written to `BASE-<map>-<time>.script.txt` (the raw XInput state the tick's graph read, as `TICK pad
BUTTONS_HEX LT RT LX LY RX RY` lines for ticks with input, then `N end`; replay with `--script-input` from the same start and
physics mode) and `BASE-<map>-<time>.trace.tsv` (per tick: the pad, physics state, phase, trick flag, animation state / tree /
action state, the trick display's trick, deck position, velocity, speed, pitch / roll / yaw in degrees). Ticks count up across
resets and respawns (lab.ticks() restarts at both); each restart is a comment in the script (`# tick N: ...`), and a replay is
only faithful up to the first one. Each map load starts a new pair. Replay WITHOUT `--advance-ticks` (the recording's tick 0 is
the first physics tick after the load; `--advance-ticks 60` shifts the script 60 ticks). Verified: recording `grind_ledge.txt`
and replaying the recording gives identical STATE / ANIM transitions and SCRIPT_DONE; the tester's first Nate pop recording
segment (979 ticks, 2026-10-30) replays with identical pads, states and deck positions.

The F8 replay (`--f8-replay` / `--f8-test-at`) was removed on 2026-11-08 with the other debug keys; replay a pad
script with `--script-input` (hidden) instead.

Comparison aids: `--spawn-yaw DEG` turns the spawn deck about +Y (heading = atan2(forward.x, forward.z), the trace's yaw_deg),
so a TU3 recording replays from its exact start (`--spawn X,Y,Z --spawn-yaw DEG --script-input ...`). `--animated-board-trace`
prints ANIMATED_BOARD lines per tick (the selector's animated-board input Skeleton12656 Z.y, mode 16420, board flipped, the
animated / deck Z, the root heading alignment and the reckoning Z) and HOOK_TARGET lines (the animated board target against the
deck, reckoning and root headings).

Test flags: `--menu-screen ROW` opens a row's screen at start and prints its missing native calls at exit;
`--menu-input "frame:action,..."` sends FE inputs (up down left right select back option legend tab_next tab_previous pause
type=TEXT key=NAME paste=TEXT enter_code screen=ROW spawn_picker; a `career/`, `picker/` or `freeplay/` prefix runs a token only
in that mode, so one script survives the Free Play picker's trip through the character-creator set). `type=TEXT` types into the
open text entry (a team / skater name or Save Park's name, where `_` is a space, or the cheat code popup, where the characters go
in as given), `key=NAME` sends it an editing key (`backspace delete left right home end`, with `shift+` before the last four to
select, `selectall copy cut paste`; each prints the text with its caret), `paste=TEXT` pastes TEXT and `enter_code` presses A
on it. `copy` / `cut` / `paste` use a clipboard of the script's own: a script never reads or writes the system clipboard. For
a cheat code: `screen=Extras`, `select` (the Enter Cheat Code row opens the popup), `type=zombie`, `enter_code` once the popup's
intro has played (about 30 frames after the row's `select`; earlier it is ignored with a `MENU_INPUT ... still opening` line),
then `select` on the result popup; `back` instead of `enter_code` cancels. `--menu-trace` adds the movies' trace output and the live clip tree; `--on-screen-help analyzer|meter`
presets On Screen Help. Menu data comes from `python tools/menus/export_menu_data.py` (writes `private/menu/*.txt`).

## Controls and automation

- **XInput controller (default):** left stick steers; hold **A/X** to push
  (through the graph's push animation and 82D948B8's tag-3 force on the
  ground update; without the graph skater it is the HOST impulse);
  **B** brakes without commanding reverse; **Start** opens the pause menu. First
  connected controller among slots 0..3 drives the HOST steer/brake and is the
  graphs' device; every connected slot feeds the input module's pad history.
  The graphs see the whole pad: right-stick flick-it tricks (stock PATs, Easy),
  triggers for grabs, bumpers etc., exactly as the input module maps them.
  An open pause menu leaves the graphs' pad neutral.
- **PlayStation pads and RPCS3 controller configs (2026-11-08, `skate3_pad_input`, include/skate3/input):** the slots come
  from `pad::Manager` (pad_manager.hpp). Without a config file in the input configs folder (`--input-configs DIR`, default
  `input_configs` next to the exe; the playtest's `_internal\input_configs`) XInput pads are polled exactly as before and every
  DualShock 4 / DualSense / DualShock 3 (DS3: DsHidMini driver in SXS mode) found over HID (Win32 SetupAPI + hid.dll, USB or
  Bluetooth) takes the next free slot with RPCS3's default mapping for its handler. With a config (RPCS3's layout: copy RPCS3's
  `config\input_configs` contents in; lookup order per-game `BLUS30464` / `BLES00760\Default.yml`, the active global profile
  in `active_input_configurations.yml`, `global\Default.yml`, a lone `*.yml`) players 1-4 are slots 0-3 through RPCS3's
  handlers and mapping math (deadzone / anti-deadzone, squircling, multipliers, trigger thresholds, combos `&`, alternatives
  `,`, analog limiter, pressure intensity, keyboard lerp; SDL players go through the native handler of the same pad). The PS
  pad becomes the Xbox word by position (Cross A, Circle B, Square X, Triangle Y, L1 / R1 LB / RB, L2 / R2 triggers, Select
  Back, PS Guide). `--controller-profile NAME` (config.ini `[controls] controller_profile`) picks `global\NAME.yml`;
  `--pad-trace` (config.ini `pad_trace = on`) logs a `PAD_STATE` line per change; `--virtual-pad ds4|dualsense|ds3[:bt]` feeds
  a scripted pad through the real report parser (hidden tests, works with `--no-controller`). PAD lines in the log name
  each slot's source. The config is edited outside the game with `skate3_controller_config.exe` (tools/controller_config,
  launched by controller_config.bat: RPCS3's Gamepad Settings dialog, dark), and the manager reloads the files within two
  seconds of a change (`PAD config reloaded`). Research: research/RPCS3_INPUT_CONFIG.md, research/RPCS3_PAD_HANDLERS.md.
- **Keyboard (2026-11-08):** the game is played on the controller only. The keyboard keeps **F1** (hide / show the console
  window the launcher opened; an error exit shows it again), **F3** (frame-rate cap on / off), **Alt+Enter** (borderless window
  on / off), **Up / Down arrow** (picture exposure in play, 2026-11-11, see Exposure below), **F5** (1.0 bounce pop) and typing in the name / cheat-code boxes (letters, digits, Space, Shift, Backspace; Enter accepts, Esc cancels;
  Enter also accepts the startup profile / team name). Everything else was removed for the playtesters: Esc-to-quit, F8 replay, Space pause, N step, T / Back reset, H overlay, Q = LB, Delete, Tab / arrows /
  Enter / Backspace menu stand-ins, the keyboard drive, the startup screens' keyboard navigation and the DebugViewer keys
  (1-6 Z C G X J K R B O M V [ ] F L I P, WASD free camera, LMB pick: `DebugViewerOptions::debug_controls = false`; the world
  and feature viewers keep them). The 720p parity render and its F2 toggle are gone: every pass renders at the window size
  (`--window-size 1280,720` for a TU3-sized image).
- **Playtest config (`--config FILE`, playtest_config.hpp):** the playtest's `config.ini` next to run.bat (launch.bat passes
  `--config "%ROOT%\config.ini"`; a missing file is written with the defaults). `max_fps = 300` is the frame-rate cap (0 =
  uncapped; it replaces launch.bat's `--max-frame-rate 300`), `online_speed = on / off` the comp community's online speed
  (also `--online-speed`): the PS3 game paces its frames on a 60 Hz period global, 16666 us (BLUS30464 0x0194FC94), which their
  RPCS3 trainer sets to 16410 us (byte 0x41 -> 0x40 at 0x0194FC96, 1.56%) and their S3Native comp menu to 16154 us (41 1A ->
  3F 1A, 3.17%). The real game online (research/ONLINE_SPEED.md, RECOVERED in TU3): OnlineNetwork::UpdateInputRate 82746FC0
  sets the game timer to 62 Hz with another player in the session (each tick still 1/60 s), so 62 / 60 = 3.33% faster: game
  time runs `online_speed_percent` (default 3.33) faster than the clock. Flags after `--config` override it. CONFIG lines in
  the log report what was read. The `[dev]` section ("do not touch", testing settings): `online_speed_percent = 3.33` (default,
  TU3's 62 / 60; also `--online-speed-percent P`), `debug_camera = on / off` (also `--debug-camera`) and the speed wobble
  tuning (HOST, 2026-11-12, research/SPEED_WOBBLE.md; defaults are TU3 and leave the run bit for bit as before):
  `speed_wobble_strength = 1` (0..5, also `--speed-wobble-strength X`: x on the mode's amplitude multiplier, so on the trucks'
  wobble, and on the SpeedWobble+36 the turn conditioner reads; 0 = no shake, though above the start speed the steering tilt is
  still halved as SpeedWobble 82C0DBE8 does), `speed_wobble_start = 0` (-20..50 m/s, also `--speed-wobble-start M`: added to
  the mode's activation term, so it moves the start and end speed) and `speed_camera_shake = 1` (0..5, also
  `--speed-camera-shake X`: x on camera_shake/default AmplitudeMin / Max, the Iris::ShakeEffect speed shake; the landing impulse
  keeps its size). A changed value logs a `SPEED_WOBBLE tuning` / `Camera shake: speed shake` line.
- **Input delay (config.ini [dev] `input_delay_ms`, `--input-delay-ms MS`; HOST test setting, 2026-11-18):** the game reads each
  controller poll that many milliseconds late (0..500, 0 = none): every frame takes the newest pad-manager poll that is at least
  that old (until the scene's first poll is, the oldest one), for every slot and the menus. Scripted input is not delayed. A
  non-zero value logs `INPUT_DELAY <ms> ms on every controller`.
- **Pad poll rate (config.ini [dev] `pad_poll_hz`, `--pad-poll-hz N`; 2026-11-18, research/PAD_POLL_RATE.md):** how often the
  scene loop reads the pad manager. `60` (default) = once per game tick, as TU3 reads the pad once per timer tick (RECOVERED:
  XamInputGetState's only caller chain ends in Sk8AppMan::TimerCallback 826D6098 on the timer thread): a frame that will run a
  tick reads first, so each tick gets a fresh read (60 a second; 62 with online_speed; fewer in slow motion), and while the
  game is held (menus, pause, the Free Play picker, the debug camera) a clock at the timer rate reads. `0` = every presented
  frame (the old behaviour: up to max_fps). Other values = that many reads a second on a plain clock (0..1000). Frames between
  reads keep the last read, so menus see each read once. The input delay line holds these reads; `--virtual-pad` scripts and
  `PAD_STATE frame=` count them; with `--pad-trace` a `PAD_POLL` line a second gives reads / frames / game ticks per second.
- **Exposure (config.ini `exposure_ev`, `--exposure-ev N`, Up / Down arrow in play; HOST, 2026-11-11):** picture brightness in EV
  stops, -3..3, default 0 = the retail image bit for bit. The scale 2^EV multiplies the frame exposure the game feeds its lit
  programs (`g_envattributes[2].x` = world exposure x basic exposure, push constant `extra.z` x `extra.y`): every native world
  program (sky, water, trees, DMOs and skate.Park pieces included) and the native character, before the game's tone chain
  (ToneOut), so bloom extraction and the colour cube see the brighter / darker scene like a change of the game's own exposure;
  highlights roll off through ToneOut instead of clipping, and the grade stays the grade. The stand-ins that do not read that
  input take the same scale through map.frag `s3_frame.host_exposure` (the approximate character before its tone chain; the
  living-world pedestrian / vehicle stand-in and the glass response by sqrt(2^EV), their output being gamma-space). The HUD and
  menus are not affected; the Create-A-Skater set is a 3D scene and is. In every cutscene, and in play with
  `--auto-exposure`, the game's live exposure (docs/rendering/SKY_POSTFX.md) measures the picture with this scale in it, so there
  the setting only shows where the exposure is at one of its ends. In play (no menu up) **Up** adds and **Down**
  takes 0.25 EV (on the 0.25 grid; a held key repeats after 0.45 s every 0.12 s); the window title shows
  `exposure +0.5 EV (Up/Down)` while it is not 0 (and for 3 s after a change), and the log an `EXPOSURE` line. A change is
  written back to the `--config` file 0.75 s after the last press (and when the scene ends): only the `exposure_ev` line
  changes (its inline comment stays); an older file without the key gets it, with a comment, above its first `[section]` and
  the comment block over it (the playtest's "# Controllers..." stays with `[controls]`);
  comments, other keys and CRLF / LF line endings stay. Order: the keys' value of this launch (it survives scene / map travel)
  > `--exposure-ev N` > config.ini > 0. The arrows stay off (one `EXPOSURE keys off` line) while a Keyboard-handler player in
  the RPCS3 input config binds Up or Down (RPCS3's keyboard default puts the D-pad there), so they never act as a D-pad and
  an exposure key at once; the shipped `_internal\input_configs` has XInput players only. The TU3 Game Settings screens have
  no brightness row (Video Calibration is three static pages), so there is no pause-menu slider: a row there would be an
  invented label in a retail screen. `--exposure-key-test FRAME,STEPS` (hidden tests) makes STEPS Up (+) / Down (-) presses
  from that presented frame, one a frame, through the same path. ctest `playtest_config_exposure` covers the read / write.
- **Discord status (HOST, 2026-11-14, `discord_presence.hpp`; config.ini `discord_status = on / off`, unset = on):** while the
  game runs, the player's Discord profile shows "Playing Skate 3" with the game icon and the time played; a playtest build
  (launch.bat's `BUILD_ID` environment variable, or `--build-id N`) adds "Playtest build N" and a "Join the playtest Discord"
  button (`playtest_invite_url`). No library: Discord's local RPC over `\\.\pipe\discord-ipc-0..9` (handshake, SET_ACTIVITY,
  ping / pong), on a background thread that retries every 15 s while Discord is closed; the status clears when the game
  exits. The name, icon and the `icon` art asset belong to the Discord application whose Application ID is
  `discord_presence::application_id` (empty = no status; the art is `private/branding/skate3-discord-1024.png`, made from
  skate3.ico). `--no-discord` turns it off; a `--hidden` run never sets it unless `--discord`. One `DISCORD` line in the
  log says what happened. ctest `discord_presence` runs the client against a stand-in Discord on a private pipe.
- **Debug camera (`[dev] debug_camera = on`):** F2 freezes the game and flies TU3's own Manual Cam (`manual_cam.hpp`,
  CameraPresentation::UpdateManualCam 827A0490, a retail leftover: research/RETAIL_DEBUG_LEFTOVERS.md) with its Vault tuning
  (debugmanager D7EDBD362D7D2152): left stick flies (RT faster), right stick looks, D-pad up / down rises / sinks, D-pad left /
  right zooms. B or Esc spawns the skater on board below the camera, facing its heading, through the game's spawn-at-position
  path (AdjustSpawnPosition 82598428; TU3's Manual Cam B sends the same Flow TeleportToPosition); F2 again goes back without
  moving. While it flies the menus, marker and skater see a neutral pad. `--debug-camera-test ON,SPAWN` (hidden tests) presses
  F2 / B at those presented frames with the left stick forward and half RT.
- **Steering (REF, `steering.hpp`):** with the graph skater the truck targets
  come from the game's ground steering, not the raw stick: SteeringTilt
  82D92440 on the animation's Turn (the ActionGraph's FakieTurn intent through
  SetTurning) / HardTurn / Balance attributes, times the BoardToolkit control
  sign (-1 while Processed2468 bit 20, which the MotionGraph sets for a board
  flipped by a 180 shuvit and when it switches to Switch while rolling
  backward), then the truck targets 82C040F0 (each truck follows the tilt only
  while its own wheels touch: Processed2472 bits 27/26, stance-relative).
  GroundAnimation (takeoff) and the air pass a zero tilt. Physics constants from
  physics_steering / physics_manual; truck tightness 0.7 (initial equipment,
  82593988/94). SpeedWobble 82C0DBE8 runs between the tilt and the trucks
  (`ground_riding.hpp` steer, REF). Checked: a held left stick turns the board counterclockwise after an
  ollie (+26 deg) and after a pop shuvit with the board flipped (+31 deg).
  `--host-steering` restores the old raw-stick steering.
  The lab's engine step drives the trucks with the PREVIOUS tick's targets, as TU3 does (MEASURED 2026-12-19 in the real
  game's blocks: SkateboardBody+7680/+7684 are written in Update3, the truck drive frames +1EB0.. only after the engine step,
  and the truck bodies start turning one tick after the first target). Before, the same tick's targets were used and the
  board answered the left stick one tick early (every turn onset / release ~1.2 deg ahead of TU3). `--host-truck-same-tick`
  = the old hand-off. The leader / NPC skaters (physical_leader.hpp) do the same.
- `--host-air-owner` (diagnostic): the old HOST air/ground owner instead of
  the game's state selection (published 100 / 200, ballistic time-to-land;
  see State selection and KnownAir).
- `--host-wipeout` (diagnostic): no wipeout owner, the previous behaviour
  (wipeout requests only reported, State 59 / 63 / 65 / 78 false, the wipeout
  attributes ignored); `--wipeout-trace` prints the per-tick check inputs,
  bad-landing inputs and WipeoutGround state (see Wipeouts).
- `--host-grind-air` (diagnostic): no KnownAir grind air assist (no
  GrindAirAdjust, no board offset transform), the previous behaviour;
  `--grind-air-trace` prints its contact times / distances, selected grind type,
  heading, roll, angles and offset per active tick (see Grinds).
- `--host-skeleton-collision` (diagnostic): no Processed2472 bit 17 /
  Processed736 publication, so the collision response 82D944E8 never answers
  (the previous behaviour; see Ground riding, "Collision response").
  `--host-physics-air-board` (diagnostic): PhysicsAir runs only its trajectory
  part (no UpdateSkateboard 82D34AB0, no 82BDE600 placement on the COM
  trajectory; see State selection and KnownAir). Both together reproduce the
  previous logs. `--collision-response-trace` prints every 82D944E8 answer and
  each PhysicsAir CalcVelFromJump board velocity.
- `--host-manual-noise-time` (diagnostic): CalcManualEffect's procedural
  noise time is the timer from before a state change, the previous behaviour
  (see Ground riding, "Manual controller audit").
- `--host-live-motion` (diagnostic): the Update reads the live deck's velocity after a state change moved it, the behaviour before
  2026-12-21, instead of the words ProcessInput filled (Processed400 / 416 / 720 / 2616; research/PHYSICS_PARITY.md).
- `--host-air-reckoning-order` (diagnostic): the air states' reckoning one tick late, after an extra ground update on the take-off tick, the
  previous behaviour (research/NATE_POP_TIMING.md 7, research/PHYSICS_PARITY.md).
- `--tu3-words OUT` / `--tu3-force IN` / `--tu3-force-pre` (diagnostic): one-tick comparison of the board with a TU3 blocks recording
  (tu3_words.hpp, tools/recomp_trace_mod/tu3_words.py, research/PHYSICS_PARITY.md).
- `--host-manual-pop` (diagnostic): the GroundAnimation pop's 82D93618 input without Processed2484 / 2488,
  the previous behaviour. By default the jump kernel gets Processed2484 (bit 0x800 TrickFromManual selects
  physics_mode +64 as the minimum target height: Easy 1.53 m instead of 1.71) and Processed2488 (bit
  0x10000000, the forward x 2.3 branch), as TU3 reads them. Pops out of a nose manual drop from 3.58..3.67 to
  3.20..3.30 m/s (deck rise 0.72..0.80 -> 0.61..0.64 m); flat-ground pops are unchanged.
- `--host-danger-zone` (diagnostic): Processed2472 bit 15 from the graph's
  DangerZone attribute only, without ProcessData's animated board roll test
  (82BD8CB0, see Grinds), the previous behaviour.
- `--host-offset-owners` (diagnostic): none of UpdateOffboardAdjust 82BD8F10,
  UpdateLandingOnSkateboardAdjust 82BDCC28 and UpdateLandingAdjust 82BD9028, and the
  skeleton root / wipeout board target on the record's board part: the previous
  behaviour (see Board offset owners). Singly: `--host-offboard-adjust`,
  `--host-landing-on-board-adjust`, `--host-landing-adjust`, `--host-root-board`.
  `--board-offset-trace` prints every owner write (hand offset, landing-on-board
  weight, landing adjust start / height / velocity / blend / offset y / end).
- `--host-grind-trick` (diagnostic): no GrindTrick 202 owner, the previous
  behaviour (the selector's 202 is reported and the grind state kept; a
  darkslide flip-out then ends in a nonfinite board). `--grind-trick-trace`
  prints every 202 update (see Grinds, "Grind tricks").
- `--host-mirror-2476` (diagnostic): Processed2476 bit 2 (the mirrored stance,
  82DB452C) is not published in the flag word, the previous behaviour (a
  switch / fakie dismount then turns the Biped root 180 deg; see Off-board,
  "Mirrored stance"). With `--host-grind-trick` it reproduces the previous logs.
- `--host-board-own-contacts` (diagnostic): the board's contacts with the rider's own skater parts count as board
  part contacts in BoardGround 82C07D20 (Collision 3472 / 3475, the wheel count). This was the previous behaviour,
  the reference's routing. TU3 skips them at 82C07F38..7F4C. `--host-air-collision-request` (diagnostic):
  PhysicsAir Enter (requests 7, 6) and KnownAir Enter (request 7) send no skeleton collision request 82D911A8, the
  previous behaviour. Together they reproduce the previous logs (see Off-board, "Air mount hand-back").
- Case-authoring diagnostics (`research/TRICK_PARITY.md`): `--grind-edges R`
  prints every grind primitive within R m of the spawn (`GRIND_EDGE owner start
  end length`); `--action-trace` prints the ActionGraph state path whenever it
  changes; `--pos-trace N` prints the deck position, velocity and forward axis
  and the physics state every N ticks; `--ground-trace` prints the per-tick
  `GROUND` line in live play too (scripted runs always print it; live play
  otherwise prints only the `GROUND_EPISODE` summary, since a console line per
  tick caused frame spikes during manuals). The `GRAPH_SKATER pop` line also gives
  the animation COM and deck heights at the pop (see research/OLLIE_PATH.md
  "Height check").
- `--host-deck-force-offset` (diagnostic): board forces act 5 cm above the deck's
  centre of mass (physicsdeck "default" DeckForceYOffset 0.05), the previous
  behaviour; TU3 reads the "debug" collection, stock 0 (research/WISPP_ANIM_FIXES.md).
  `SKATE3_TRACE_CLIP=<name part>` (environment) prints a `CLIP` line for every sampled
  clip whose name contains it: sampled time and previous time after the deferred
  encoding, frame position, frame pairs (`vbr` = across an 8-frame block).
  `SKATE3_TRACE_CROUCH=1` (environment) prints a `CROUCH` line for every Crouching
  update (TU3 82BB7DA0): the published height (the DISTTOCOG parameter the push,
  riding and landing trees blend on), the crouch fraction and its physical inputs.
  Pushes from rest want a settled skater (`--advance-ticks 400` or more): the spawn
  drop's landing lasts until tick 73, and a push started inside it begins Crouching
  from the landing pose (fraction 0.42), which blends in the slower crouched push
  clips (research/WISPP_ANIM_FIXES.md, "CYC1 contact phase and rate").
- `--host-wallride` (diagnostic): no wall ride feed, the previous behaviour
  (empty wall-contact record, the HOST mean lab wheel / overall contact
  normals, Processed576 = world up, Ground316 / Air 444 false, no BoardGround
  wheel angular drag writes); `--wallride-trace` prints the wall line, probe
  and contact response every PhysicsGround tick (see Wall rides).
- Camera: Drifty's retail Low camera (`src/camera_rig.cpp`, research/CAMERA.md)
  when `private/camera.s3cam` exists, else the built-in low follow. Generate the
  profile with `skate3_camera_profile DB.big private/camera.s3cam
  private/camera-names.txt` (names: the string literals of the Rust camera
  loader) and the shake samples with `skate3_big_extract miscload.big 1.shk
  private/stock/data/camera/1.shk` (same for 2.shk). `--no-retail-camera`,
  `--no-camera-shake`, `--camera-goofy`, `--camera-profile`, `--camera-trace N`.
  Off the board the right stick moves the camera (TU3 look stick, see Off-board, "Look stick off the board");
  `--camera-invert-x` / `--camera-invert-y` are the game's camera axis invert options (off by default, as in a new profile).
- `--host-respawn` (diagnostic): no checkpoint history; Teleporting 702's reply is
  the viewer's reset spot on the board and the teleport drops it like T (see
  Wipeouts, "Checkpoint history").
- `--host-offboard-camera` (diagnostic): the HOST camera subject and graph off the
  board and in the hand plant (the camera on the board; see Off-board, "Camera off
  the board", and Plants, "Hand plant camera").
- `--host-wipeout-camera` / `--host-state83` (diagnostics): no WipeOut camera states
  (the board chase during a bail) / the raw left stick in a bail or foot plant (see
  Wipeouts, "Bail camera").
- Player frame (HOST subject): the camera and the HOST push/brake use the
  skater's frame, not the board's. On the ground it is the
  effective deck transform (GetEffectiveTransform 82C01BF8: deck X/Z negated
  while the animation reports the board flipped, e.g. after a 180 shuvit); from
  takeoff to landing it is held at its takeoff value, so flips and shuvits do
  not turn the camera. (The game's camera reads the skeleton root; on the board the
  viewer's ported root is not yet fed to Drifty's single-frame camera subject; off the
  board and in the hand plant it is, with the rest of the TU3 subject.) The camera up is the graph's REF
  ground reckoning up; push/anticipation camera flags come from the MotionGraph
  state (HOST). `scripts/shuvit_push.txt` checks it: the frame holds through
  the air, the board flips at tick 232 and the next push accelerates forward.
- Without the graph skater (or with `--host-steering`): the pad's A/X pushes along the
  player frame, B brakes, the stick steers the truck drives directly (negated while the
  board is flipped). These are HOST TEST inputs.
  Push is applied per fixed physics tick, independent of rendering frame rate.
- Default test push acceleration is explicitly 1.5 m/s^2 (`--push-acceleration`).
  Steering magnitude uses the profile's TruckTwistAngle (`--steer-degrees` override).
- The GP/contact overlay and the reference gizmos are hidden by default with the retail model.
  `--no-board-shadow` disables the approximate soft contact shadow.
- `--board-model PATH` selects an articulated S3SKTR03 bundle;
  `--no-board-model` deliberately selects the GP-only diagnostic.
- `--wire-volumes` starts with the collision/contact overlay enabled.
- Cyan volumes: wheels; blue: trucks; orange: deck. Yellow contact A->B and
  green normals come from the last solved tick. Default per-body axis markers
  are suppressed so the actual volumes remain visible.
- Rendering is uncapped by default (IMMEDIATE present mode, MAILBOX where IMMEDIATE is missing); `--vsync` caps it at the display
  refresh (FIFO). `--no-vsync` is accepted and changes nothing. `--max-frame-rate N` (also `-max-frame-rate`) holds frame starts
  1 / N s apart (high-resolution waitable timer to 1 ms before the deadline, then a spin; a frame more than one period late restarts
  the schedule) and F3 turns that cap off and on in play (`FRAME_CAP` line). Simulation remains on the profile timestep either way. Hidden runs
  stay capped near 30 fps (DebugViewer::frame) unless `SKATE3_HIDDEN_UNCAPPED=1`; `SKATE3_GPU_TIMING=1` also prints a
  `FRAME_TIMING` line (frame interval / fps, time blocked in the fence, acquire and present, host time, present mode, images).
  Uncapped modes ask for minImageCount + 2 swapchain images (one more than FIFO): with + 1 the compositor held the free
  image and each frame's GPU work stalled on image_available. At native resolution IMMEDIATE ran ~4% ahead of MAILBOX and 6 images
  matched 4 (visible A/B, 2026-11-03). Diagnostics: `SKATE3_PRESENT_MODE=fifo|fifo_relaxed|mailbox|immediate`,
  `SKATE3_SWAPCHAIN_IMAGES=N`. A never-shown (`--hidden`) window throttles MAILBOX / IMMEDIATE presents to about half the refresh,
  so measure frame rates in a visible window: `LAUNCH_FPS.cmd` (repo root; scripts/Launch-Fps.ps1) runs the newest build
  uncapped with timing on, on a copy of the save, logs to private/fps-logs and prints scripts/Summarize-FrameTiming.ps1
  when the game closes (`-Log a.log, b.log` compares runs).
- `--validation` enables Vulkan layer checks.
- `--map-view lit|albedo|lightmap|material|decal` starts in a debug map view (V cycles them in a window); for hidden diagnostic
  screenshots. The material view colours `hash(id * 0x9e3779b9)` (map.frag), so a pixel decodes back to the map's material id.
- `--msaa N` sets scene anti-aliasing samples (default 4, clamped to the GPU); `--no-aa` turns it off.
  The pause-menu blur and UI draw single-sampled after the resolve, so they are unchanged.
- `--upscale nearest|linear|bicubic` picks how the 1280x720 image is enlarged into a bigger
  window (presentation only; the game still renders at 720p). Default `bicubic`: a Catmull-Rom
  pass (`renderer/shaders/present.frag`, nine bilinear taps) clamped to the four nearest source
  pixels, so edges stay sharp without halos. `linear` is a plain bilinear blit (softer).
  `nearest` is the old look: it shows the true internal pixels, uneven at 1.25x / 1.5x, and is
  for debugging. Shrinking (a supersampled `fixed` render) is always linear, and a window
  that matches the render size is a plain copy. Captures (`--screenshot`, P) are still the
  internal 1280x720 image unless `--screenshot-window` is given, which saves the presented
  window image after the upscale.
- `--window-size W,H` sets the initial window client size (default 1600,900).
  `SKATE3_GPU_TIMING=1` prints the averaged GPU frame time and the time of the presentation
  step every 120 frames (`GPU_TIMING frame_ms .. present_ms .. present bicubic 1280x720 -> WxH`).
- Any window aspect fills the window (widescreen fix, `renderer/include/skate3/render/render_resolution.hpp`):
  the game keeps 720 lines and takes the window's aspect (2560x1080 -> 1706x720, 3440x1440 -> 1720x720,
  1920x1200 -> 1152x720, 1024x768 -> 960x720); a 16:9 window still renders exactly 1280x720. This extends TU3's
  own 4:3 mode (960x720): the 3D keeps its vertical FOV (Hor+; 4:3 / 16:10 crop the sides as TU3 does) and the
  UI keeps its 720-line scale, centred, so nothing is stretched. Edge-anchored UI moves by the game's own
  `Screen_EdgeOffset` (`assets::apt_hud_edge_offset` / `apt_screen_edge_offset`): the gameplay HUD (trick
  display, phone list, action overlay) reaches the screen edges on wider screens; menus keep the 16:9 layout
  centred there; below 16:9 both use TU3's value (136 at 4:3). The HUD takes the offset when it is built, so
  after resizing the window it moves on the next map load. `--aspect pillarbox` restores the old 16:9 image
  with bars (`--aspect fill` is the default).
- `--advance-ticks N` performs N fixed ticks before presentation, then uses a
  static close inspection camera. It does not change the physics timestep.
- `--frames N --screenshot private/board.png` automates presentation/capture.
  Keep screenshots private. Snapshot rejection is reported as an error.
- `--start-paused` freezes the initial presented state. `--drive-ticks N` runs
  fixed test-input ticks after `--advance-ticks`; `--test-push -1..1` and
  `--test-steer -1..1` supply reproducible inputs (positive steer means left).
- `--no-controller` makes automation independent of attached pad inputs.
  `--inspection-height .08`
  gives a low contact inspection camera after `--advance-ticks`.

The title/console distinguishes seven-body versus free-deck mode. Both are
TU3 candidates with an unresolved base-image identity warning, not
hardware-verified Xbox parity. V3 projects physical wheel spin onto retail bone
axles and uses the game's common -X reference for both solved truck axles;
the full animated carrier
and wobble controller are absent. The contact shadow is approximate, not native
Xbox shadow rendering. See `research/BOARD_POSE_CONTROLS.md`.
The later wheel-ground correction and controller checks are documented in
`research/WHEEL_GROUND_CONTROLLER.md`.
