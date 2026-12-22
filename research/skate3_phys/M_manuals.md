# Manuals: S2 reference vs our C++ (read-only static audit)

Scope: skate 2 rust rewrite (S2) `crates/skate2-core/src/physics/modes/skate3/**` + `vendor/skate3-engine/crates/skate-core/src/**`
vs `skate3-phys/tools/deck_viewer/*` and `skate3-phys/animation/*`. No repo file edited, nothing built or run.

## 0. Bottom line (read this first)

I could NOT find a kernel- or input-level defect that makes the regular (tail, nose-up) forward manual wrong.
CalcManualEffect, manual state/entry, SetManualAngle, speed-model manual terms, Balance sign, wheel-contact bits,
Manual/ManualBrake intents, noise inputs and the toolkit signs are line-for-line the same as S2 (table in section 3).
The one scripted manual run (manual_roll.log) behaves sanely: TailManual node entered, back wheels only (`wheels 0011`),
deck pitch 0 -> 16.8 deg, target ~ measured, speed 4.82 -> 4.53, `opp168 0`.

What IS different or unproven, ranked by how likely it is to explain "forward manuals are broken in play":

| id | what | ours vs S2 | symptom | confidence it is the bug |
|----|------|-----------|---------|-----|
| M1 | The full-pull (ManualBrake, stick length > 0.9) manual and the board-flipped (Processed2468 bit20 = 1) manual have NEVER run in any of our 37 scripts; manual_roll.txt is stance 0, stick 0.6, no brake. In the TU3 recordings those are the COMMON case (most of the ~60 sustained manual episodes have bit20 = 1 and/or ManualBrake ticks). | S2 has tests for the integrated path (vendor/.../tests/riding_manual_physical.rs); we only differential-test the kernel | Whatever is wrong in play is in a path our regression never touches | MEDIUM (process finding, cheapest to test) |
| M2 | `manual_opposition_168` -> `manual_exit` -> graph condition `PhysicsWantsManualExit` ends the manual. It is set only on the ManualBrake path when `0 > (rootZ . velocity416) * balance` and `corrective_force_enabled == false` (Easy). The root Z operand is our `effective_anim_z_224` (main.cpp:2375, 3210-3212), a hand-rolled copy of S2 `effective_anim_transform_192[2]`. A sign or staleness error there breaks exactly ONE direction: with root Z opposing travel, tail (balance>0) manuals exit at once, nose (balance<0) manuals are fine. | ours: `roots.animation_to_world[2]` x (mirrored ? -1 : 1), refreshed only inside `if(ground_settings)` of the ground-flag block, so stale on the first ground tick after landing. S2: input_phase/runtime.rs:168 `effective_animation_transform(physical.skeleton.anim_to_world_11920, flags_2476)` every tick | "pull the stick all the way back and the manual cancels / skater drops out of the manual pose", forward (tail) only | MEDIUM-LOW (untested; the only direction-asymmetric mechanism I found) |
| M3 | Ground reckoning (the frame the manual measures the deck pitch against) runs BEFORE the animation update and reads the PREVIOUS tick's Balance / BodySpin / coffin (`pa = I.processed`, graph_skater.cpp:642, used at :764). S2 runs it after ProcessInput with the CURRENT tick values. | one-tick lag in the deck-angle-usage gate (riding_reference.hpp:256 `animation_balance == 0`) | small up-vector transient at manual entry/exit; cannot make a manual "broken" | LOW |
| M4 | Not published: Processed2468 bits 11/12 (board At.y sign, S2 skeleton_motion.rs:83-95) and Processed2472 bits 24/25 (wheel-pair side, S2 input_phase/publication.rs:296-301). I found no reader in S2. | missing | none known | very low (informational) |
| M5 | Known open item (HANDOFF line ~2535): in a REVERSED tail manual (TailManual.Cycle.RollingBackwards, board reversed) the animated board Z.y has the opposite sign to the physical deck. Applies to backwards / flipped manuals, not to the RollingForwards clip. | animation side, unresolved | board/skater pose fights the physics in a backwards/flipped tail manual | LOW-MEDIUM for "backwards", n/a for forward |

Recommended order of work (no code change needed to find out):
1. Run a scripted full-pull tail manual in both stances (stick `right 0 -1.0` in stance 0, `right 0 +1.0` after a switch/flipped setup) and read the `GROUND ... opp168` column and the `Animation168 ticks` summary. Expected 0 in rolling-forward use (the TU3 recordings hold ManualBrake manuals for 10+ ticks without exit). Non-zero = M2.
2. Add the missing scripts (section 4/M1) so M1 is closed permanently.
3. Only then touch M3.

## 1. Observed symptoms in our logs (manual_roll.log, reg/final2)

- Script: push, right stick (0,-0.6) held 100 ticks, release. Manual node entered at tick 151 (after PushEnd; stick had been held from 120).
- `balance 0.496063` constant (= -Manual intent; stick down -> Manual<0 -> Balance>0 -> nose-up tail manual).
- target 0.31 rad at start, jittering 0.20-0.31 (animation_noise = board At.y delta + sin noise); measured follows; pitch -0.01 -> 16.78 deg peak (tick 204), 13.7 deg when released (219).
- `wheels 1111 -> 0111 -> 0011` (back wheels only, 65 of 69 ticks), `opp168 0` on every tick, speed 4.82 -> 4.53, heading -1.2 deg.
- GROUND summary lines of all 37 scripts: `Animation168 ticks 0` in every log (the opposition path was never taken, but also never provoked).
- TU3 cross-check (steady, no brake): nose manual sw=0, raw ry 0.45: pitch -10..-12 (+-2 noise); tail manual sw=1, raw ry 0.40: +8..+13. Our raw 0.6 -> Balance 0.496 -> 16.7 deg. The input-map deadzone implied by our own numbers (0.6 -> 0.496, dz ~0.2) maps raw 0.45 -> Balance ~0.31 -> target ~13.7 deg vs TU3 ~11.5: consistent within noise, same conclusion as HANDOFF (44) ("manual / revert board |pitch| 5.5-15.7 deg (port 4.6-14.5)"). Steady-state forward manual magnitude is not the problem.

## 2. Convention map

- Intent: `produce_manual` (animation/input/src/intentions.cpp:212-229 = S2 input/manual_intentions.rs): Manual = +/-|right stick| (derived words 9/10 = actions 67/68 = RStickX/RStickY), + for stick up; ManualBrake when length > 0.9 (0x3f666666).
- Attribute: `Balance = -scalar` (graph_skater.cpp:1434 = S2 skeleton_input/scalar_attributes.rs:169). Stick DOWN -> Balance > 0 -> TAIL manual (raw deck nose up, + pitch). Stick UP -> Balance < 0 -> NOSE manual.
- Stance: `flipped_controls = control_sign = bit20 ? -1 : 1`; `scaled_balance = balance * control_sign`. TU3 trace confirms: bit20 = 1 + stick up gives a +pitch (raw nose-up) manual.
- Wheel bits (steering.hpp:100 = S2 input_phase/publication.rs:275-301): bit27 = outer tail (wheels 2,3) or outer nose when switched, bit26 the other. `positive_balance_contact` = bit27, `negative_balance_contact` = bit26.
- `pitch_deg` in the TU3 trace = RAW deck pitch, + = nose up (all tail-wheel episodes below are +).
- "Forward" = TailManual.Cycle.RollingForwardsOrStationary (PhysicsSpeedCompare alongSkateZ >= -0.5, alongSkateZ = deck velocity . effective Z); "backwards" = RollingBackwards.

## 3. Verified identical to S2 (do not re-audit)

| item | ours | S2 / TU3 |
|------|------|----------|
| CalcManualEffect 82C047F0 incl. Normalize 8258DB98, constants 0x3C8EFA35 / 0x3D4CCCCD / 0x3F733333 / 0x42652EE1, clamp_symmetric, wheel_scale 0.5, wrong_contact, start torque, 400 N correction, output `-ref_x * correction` | tools/deck_viewer/ground_riding.hpp:118-287 (calculate :216-262, apply_correction :200-211) | vendor skate-core physics/manual/controller.rs (calculate, apply_correction), angle.rs |
| Manual state reset / Ground Enter slice 82D376F4..7750 | ground_riding.hpp:158-178; main.cpp:2262 | physics/manual/state.rs enter_ground; ground_runtime/entry.rs:89-99 |
| RemoveVelIntoGroundForManual 82D37960 | ground_riding.hpp:266-285 | riding/grounded/manual_entry.rs |
| SetManualAngle Update 82BA8C60 (curve 82481E10, clamps) | animation/host/src/core/manual.cpp; motion/stock_gameplay.cpp:292-300 | animation/manual.rs |
| Manual / ManualBrake intents | intentions.cpp:212-229 | input/manual_intentions.rs |
| `Balance=-scalar`, `ManualBrake -> 2468 bit29`, `Spin=-scalar` | graph_skater.cpp:1434-1445 | scalar_attributes.rs:169-176 |
| speed model manual terms (manual_state_276 = angular_correction, direction, within / negative_within, FrictionVsSpeed_Manual when balance != 0, enable mask 0x6201_0000) | ground_riding.hpp:421-470, call :1145 | riding/speed_model.rs:80-170, grounded/state/ordinary.rs:44 |
| BoardToolkit (control_sign, forward, horizontal, transverse) | main.cpp:2216-2236 | physics/board_toolkit.rs |
| manual::Input fields: balance (current tick), flipped_controls, noise time = Processed2664, absolute_speed, animation_noise = board At.y delta (parts[0][9] = row 2, col 1), dt, braking = 2468 bit29, wheel contacts, reversed_point_selection = bit20, reference_x/z = ground frame columns 0/2, deck_z = RAW deck Z, angular_velocity_world = Processed416, truck correction points | main.cpp:2405-2417 (ground), :2571-2582 (revert); graph_skater.cpp:1654-1657 | ground_runtime/input.rs:229-253; skeleton_motion.rs:83-95 |
| Processed416 = v - n (v.n), n = reckoning ground normal | main.cpp:2308-2312 | board_motion_output.rs:36-48 |
| Ground reckoning heading = raw deck Z; calculate_tilt reverse stance = bit20 | graph_skater.cpp ~729 | riding_outputs.rs:150-190 |
| Ground tick order (heading, anti-flip, manual, drag, queued manual force, nudge, ground forces) | ground_riding.hpp:1139-1213 | riding/grounded/state/ordinary.rs |
| 2472 bits 27/26 from the completed tick's solver contact reports | main.cpp:3105-3111, 3198-3201; steering.hpp:100 | publication.rs:275-301 |
| `manual_opposition_168` from `opposing_motion_without_correction`, consumed as PhysicsWantsManualExit | main.cpp:4181; graph_skater.cpp:1028; stock_gameplay.cpp:346-371 | animation_phase.rs:37; publication.rs:198 |
| ground_force crouch inputs 2776/2780 hard-coded 0 | main.cpp:2397, 2623 | S2 passes p.crouch_2776 but nothing writes it outside tests: equal |
| Processed2724 = 0 | main.cpp:2416 | ground_phase.rs:36-52 |
| Revert and Slide reuse the same manual kernel (powersliding = true only for Slide) | main.cpp:2571-2582 | revert_state.rs:186, slide_state/update.rs:76-84 |

HOST / PROVISIONAL stand-ins touching the manual path (all default off or equal in effect):
- `--host-manual-noise-time` (off by default): the noise time from before a state change; TU3 zeroes Processed2664 there (research/PHYSICS_PARITY.md).
- `--host-board-contacts` / `--host-wallride` / deck-only board: wheel contacts fall back to the lab narrowphase list incl. speculative contacts (main.cpp:2161-2164, 3105-3110). The public build must print `BOARD_CONTACTS ... from BoardGround 82C07D20` (manual_roll.log line 92 does).
- Truck correction points only set when `lab.full_board()` (main.cpp:2412-2414); harmless unless braking + opposition + correction enabled.
- host_controls.hpp PROVISIONAL: raw sticks with deadzone 0 go through the retail gameplay expressions (GameplayActions), so the Manual intent has the retail deadzone.
- `PHYSICAL_SKATER HOST deck carrier` (log line 69): ground physics runs on the lab bodies, not the TU3 rigid-body solver. Any residual pitch-rate difference would live there, not in the kernel.

## 4. Details of the differences

### M1 untested paths
- Only one manual script exists (tools/deck_viewer/scripts/manual_roll.txt): stance 0, stick (0,-0.6), no brake, no fakie, no switch/goofy, no manual from air landing, no ollie out of a manual.
- Add scripts: `manual_full_pull.txt` (right 0 -1.0 for 120 ticks), `manual_nose.txt` (right 0 +0.6 and +1.0), `manual_switch.txt` (flipped stance, stick up 0.6 and 1.0), `manual_fakie.txt` (rolling backwards, both directions), `manual_landing.txt` (air -> tail manual landing, TU3 11295-11305). Assert `Animation168 ticks 0` for the forward cases, wheel string ends `0011` / `1100`, pitch sign equal to the TU3 tables below.

### M2 opposition path (the only direction-asymmetric mechanism)
Kernel (identical both sides, ground_riding.hpp:200-211 / controller.rs apply_correction):
`local_z = frame_z . velocity416; if (!braking || !(0 > local_z * balance)) return; if (!corrective_force_enabled) opposing_motion_without_correction = true;`
- `braking` = Processed2468 bit29 = ManualBrake attribute = stick length > 0.9 (the normal "pull the stick all the way" case).
- `frame_z` = Processed192 column 2 (+224) = previous skeleton root Z, X/Z negated when 2476 bit2.
- Ours: main.cpp:2375 (decl), 3210-3212 (`roots.animation_to_world[2]` times `out.ground.mirrored_2476_bit2 ? -1 : 1`), consumed at :2415 and :2579.
- S2: input_phase/runtime.rs:168-169 `effective_animation_transform(physical.skeleton.anim_to_world_11920, output.flags_2476)`; publication.rs:304-312 negates rows 0 and 2 for bit 2.
- To verify: (a) ours is written only in the `if(ground_settings)` block (ground states), so the first ground tick after a landing uses a stale vector, S2 refreshes every tick; (b) the 2476 bit2 used must be this tick's published word (check ordering of main.cpp:3174-3213); (c) `roots.animation_to_world[2]` must be the Z axis row, same as `anim_to_world_11920[2]`.
- If wrong: `local_z` flips sign, a full-pull tail manual is classified as opposing motion, Animation168 = 1, graph leaves the manual. Nose manual unaffected -> matches "forwards are broken, noses ok".
- Diagnostic: print `local_z`, `balance`, `corrective_force_enabled` (physics_mode Hash_F8CBC0F5FEF2240E) on every braking tick. Expected in rolling-forward use: `local_z * balance >= 0`.
- Fix if confirmed: compute `effective_anim_z_224` every tick (move it out of the `if(ground_settings)` block into the per-tick Processed publication) and cross-check the row against `anim_to_world_11920`.

### M3 reckoning ordering
- Ours graph_skater.cpp:642 `const auto pa = I.processed;` (comment :640 "previous animation tick") feeding :764 `in.animation_balance = pa.balance` and the BodySpin history (`pa.physical_body_spin`, ~:733); S2 frame.rs:200-212 `update_ground_reckoning(..., skater.animation_input.fields.balance, ...)` after `animation_phase::advance` (frame.rs:76-117) and `input_phase::advance` of the SAME tick (frame.rs:122-140).
- Effect: the deck-angle-usage blend toggles one tick late at manual entry/exit. At entry the deck is level (no effect); at exit S2 follows the pitched deck one tick sooner.
- Fix (low priority): run the attribute scan (graph_skater.cpp ~1320-1500) before the ground reckoning block, or feed this tick's balance/body_spin into it.

## 5. TU3 manual episodes usable as replay targets

Source: `M:\Skate 3 Modding and saves\Native build\Skate3Recomp-Windows\Mods\TU3Trace\recordings\<name>.trace.tsv` (+ `<name>.script.txt` pad script). Selection: phys 100, exactly one of proc_2472 bit26/bit27 set for >= 10 consecutive rows. `tail/nose` uses the stance-swapped wheel rule. `pitch` = RAW deck pitch (+ nose up). The `tree` / `action` columns are '-' in EVERY recording (no node names), so episodes were found from proc_2468 / proc_2472 / phys. Port rows run one tick later than TU3 rows (HANDOFF: port row k+1 = TU3 row k). sw = 2468 bit20, brk = rows with ManualBrake (2468 bit29), "->103" = ended by an ollie.

A. Regular forward tail manual, sw=0, stick DOWN (the reported case)
| rec | rows | n | entry | end | pitch | speed | right stick | brk |
|-----|------|---|-------|-----|-------|-------|-------------|-----|
| tu3-20261031-182128 | 29285-29306 | 22 | air 201 | ->103 | 10.9..16.9 | 5.21->4.49 | ry -1.00..-0.31, rx -0.89..0.41 | 12 |
| tu3-20261031-182128 | 29749-29775 | 27 | air 201 | ->103 | 0.4..9.5 | 8.89->8.51 | ry -1.00..-0.13 | 10 |
| tu3-20261031-182128 | 15791-15811 | 21 | air 201 | ->103 | 17.2..26.5 | 18.50->16.92 | ry -1.00..-0.20 | 11 |
| tu3-20261031-182128 | 18665-18678 | 14 | air 201 | ->103 | 7.8..10.1 | 10.24->10.49 | ry -0.99..-0.14 | 6 |
| tu3-20261031-182128 | 11295-11305 | 11 | air 201 | ->100 | 0..20.5 (landing) | 8.91->7.97 | ry -1.00..0.09 | 0 |
| tu3-20261031-182128 | 8327-8362 | 36 | ground 100 | ->103 | -11.1..1.9 (sign odd, inspect) | 11.28->9.60 | ry -1.00..-0.19 | 11 |
Row dumps already read: 29285-29306 (ManualBrake from 29294, no exit, pitch 13.8 -> 10.9 -> 16.9), 15791-15811 (pitch 18 -> 26.5, speed -1.6 m/s in 20 rows).

B. Board-flipped (sw=1), stick UP gives the raw nose-up (tail-wheel) manual; steady, NO brake (best for kernel/physics comparison)
| rec | rows | n | pitch | speed | right stick |
|-----|------|---|-------|-------|-------------|
| tu3-20261031-182128 | 25321-25357 | 37 | 3.4..13.5 (settles 10-12) | 13.56->12.76 | ry 0.38-0.43, rx -0.18..-0.12 |
| tu3-20261031-182128 | 17208-17223 | 16 | 9.0..16.3 | 11.18->11.15 | ry 0.40-0.43 |
| tu3-20261031-182128 | 17195-17206 | 12 | 3.0..16.9 | 10.92->11.09 | ry 0.45-0.54 |
| tu3-20261031-182128 | 27402-27418 | 17 | 1.3..10.7 | 9.96->10.03 | ry 0.41-0.43 |
| tu3-20261031-182128 | 16239-16288 | 50 | 0.1..10.7 | 10.73->9.71 | ry sweep -0.04..0.99 |
| tu3-20261031-182128 | 10193-10259 | 67 | 0..20.9 | 12.83->11.31 | mixed (long) |

C. Nose manual, sw=0, stick UP (negative pitch)
| rec | rows | n | pitch | speed | right stick | brk |
|-----|------|---|-------|-------|-------------|-----|
| tu3-20261031-182128 | 5775-5824 | 50 | -12.1..-1.9 (steady -10..-12) | 6.70->6.16 | ry 0.45-0.47, rx -0.12..-0.07 | 0 |
| tu3-20261031-182128 | 3191-3259 | 69 | -18.9..-0.7 | 4.70->2.91 | ry 0.26..1.00 | 8 |
| tu3-20261031-182128 | 18509-18591 | 83 | -17.1..-1.3 | 10.83->9.22 | ry -0.34..1.00 | 13 |
| tu3-20261031-182128 | 25903-25966 | 64 | -12.5..0 | 6.54->3.24 | ry 0.07..1.00 | 1 |
| tu3-20261031-182128 | 38189-38247 | 59 | -14.9..-5.5 | 3.15->3.13 | ry 0..1.00 | 9 |
| tu3-20261031-143423 | 554-607 | 54 | -18.4..-10.3 | 6.60->5.11 | ry 0.31..1.00 | 8 |

D. Nose manual, sw=1 (stick DOWN): tu3-20261031-182128 29914-29932 (19 rows, pitch -9.2..-0.6, ry -1.00..-0.22, 9 brk, ->103), 30029-30064 (36 rows, -11.4..2.6, 10 brk, ->103).

E. Very slow (< 2 m/s), large pitch: tu3-20261101-114723 824-835 (tail sw=1, pitch 20.6..23.6, 1.39->0.86), tu3-20261101-174824 1732-1742 (tail sw=1, 21.7..24.2), 5123-5149 (nose sw=0, -29.8..0).

Port-side recipe: replay `<name>.script.txt` from the TU3 placement (HANDOFF "NEXT"), log `GROUND ... balance/target/measured/pitch/opp168/wheels`, compare per row. First check: `opp168` on every ManualBrake row of tables A and D.

## 6. Not verified
- Nothing was run; M1/M2 are hypotheses. Section 3 identities are from reading both sources, not from binary diffs.
- The retail input-map deadzone (raw stick -> Balance) was inferred from our own log (0.6 -> 0.496); it is shared with S2.
- The HOST deck-carrier physics response vs the TU3 solver was not examined.
