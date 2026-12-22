# 21 — Follow Mission Animation Audit: work log (append-only) and guide for future follow missions

Name: **Follow Mission Animation Audit** (user-chosen name; folder `research/follow_mission_animation/`). Purpose (user request, 2026-11-09): keep an audit of all work on follow-mission skater parity so later sessions can extend it to the other follow missions without re-deriving anything. **Append new entries at the bottom of §2; never rewrite earlier entries** (add a dated correction instead). Companion documents: `00_MASTER_INDEX.md` (map), `19_FOLLOW_SKATER_MISSING_FEATURES.md` (what is still missing), `18_R0_EXTRACTION_RESULTS.md` (retail data and per-step results), `16_AGENT_HANDOFF.md`, root `HANDOFF.md`.

## 1. Current state in one screen (update this block when it changes)

| Area | State | Where |
|---|---|---|
| Retail architecture of AI/follow skaters | documented, VERIFIED from the TU3 image | `03`, `20` |
| Ground riding, push, brake, turn, coast, switch riding | driven by the stock Action/Motion graphs (leader) | `tools/deck_viewer/npc_graph_skater.hpp`, `living_world_system.hpp::graph_locomotion` |
| Landing after tricks | graph `BLEND_LAND` → riding (graph ticks silently during clip tricks) | `graph_background` |
| Pops (trick classes 1/2: ollie, flips, shuvits) | graph-driven (gesture pulse + hold pattern); verified on PCU Tour (L-14); grind-exit pops still clip | `ai_trick`, `graph_locomotion` |
| Grabs, grinds, slides, reverts | still clip bridges | `ai_trick` |
| Off-board segments, bail/respawn, obstacle avoidance, audio, post-mission ambient conversion, branch routes/competitors | missing | `19` |
| Retail rules as pure functions | rubber band, adjusted speed, push/brake, turn intent (unit-tested) | `tools/deck_viewer/npc_intents.hpp`, `npc_intents_tests.cpp` |
| Values read from the user's `db.big` at runtime | `ai_skater/default`: rubber band, turn 18°, speed gain 0.3, bail 3/3/2 s | `main.cpp` leader block, `System::set_leader_attributes` |

Standing goal (saved in memory): the follow skater must act entirely like retail. Keep going without pausing; verify in the **scratch build** only.

## 2. Chronological log

Format: ID, what changed (files), evidence/verification, commands/artifacts, open caveats.

- **L-01 Audit** (docs `00`–`17`): retail PathController/Actor/physics chain verified (`03`), CE pipeline traced (`02`), discrepancy matrix `10` (D-01…D-26), roadmap `13` (R0–R7). Tools: `tools/retail_lookup.py`, `dump_retail_ai_listings.ps1`, `challenge_line_stats.py`, `interp_error.py`, `orientation_vs_travel.py`, `aipath_line_stats.py`, `ai_inventory.py`, `dump_stategraph.py`, `telemetry_summary.py`. Disassembly output stays in ignored `research/private/follow_mission_animation/`.
- **L-02 R0 extraction** (`18` §1–§5): retail per-tick target orientation = effective BOARD orientation (X/Z negated on flag 0x01); authored locomotion transition values (riding 0.2 s, push-in 0.3 s, push-out 0.2 s, brake 0.2 s, kickturn 0.2 s ×1.15); push/riding/switch clip families.
- **L-03 Telemetry**: `SKATE3_LW_DIAG="telemetry=<csv>"` (`living_world_system.hpp::write_telemetry`); summary tool; verified by a PCU Tour smoke run (486 rows).
- **L-04 Stopgap step 1** (`18` §6): retail blend times, CYC1/CYC2 push alternation, board-frame root orientation on ground nodes (`leader_frame=skater` reverts).
- **L-05 Living-world audit** (`20`) and missing-features checklist (`19`).
- **L-06 `npc_intents.hpp` + tests**: rubber band `s`, `AdjustDesiredSpeed`, push/brake, turn intent; leader rubber band now calls it (identical scalar).
- **L-07 Switch riding stopgap**: `R_SWITCH_RIDE_N_0_N` on flag-0x01 ground nodes (now opt-in `leader_switch=clip`).
- **L-08 Graph driver** (`npc_graph_skater.hpp`, `npc_graph_smoke.cpp`, CMake `npc_graph_smoke`): one `anim::SkaterAnimation` per NPC fed by synthetic intents/observations modelled on `animation/host/tests/skater_animation_smoke.cpp`. Needed beyond that test: flat-ground `riding_conditions`, the `db.big` `anim_motion/pushing/disable_push_brake_at_slope` limit (else push/brake stay disabled).
- **L-09 Leader integration**: `Pedestrian::set_external` (`living_world.hpp`), `graph_locomotion`, lazy load `ensure_leader_graph`, 3 lines in `main.cpp` passing asset paths; fallback to the clip bridge on graph error or bone-count mismatch; `leader_graph=off` disables.
- **L-10 Fakie/switch fix**: `UpdateRidingFakie 82BB2330` needs `ground_projected_speed` as a positive magnitude and a negative velocity·axis projection; the actor's fakie flag is graph-owned; effective axis flips with the stance. Result: one `B_SWITCH` then stable (smoke + PCU Tour `graph_sw`).
- **L-11 Push foot** (user report "he's pushing backward"): alternating feet played the mongo clips. Now `LeftPush` normally, `RightPush` on switch-flagged nodes. PCU Tour telemetry `graph_foot2`: 0 `B_MONGO_PUSH_*` rows (was 39). (Mapping PROVISIONAL; retail `GetPushDirection 82468FC0` not yet read.)
- **L-12 Landing handover**: `graph_background` ticks the graph on air observations during clip tricks so touchdown plays `BLEND_LAND`. PCU Tour `graph_land`: landings at frames 444 and 536 via `graph:BLEND_LAND/Straight`.
- **L-13 `db.big` attributes**: turn normalisation, speed gain, bail durations read at runtime (`MISSION_LEADER ai_skater attributes (db.big): …` in the run log).
- **L-14 Graph pops**: smoke probe proved the injection sequence (one tick `Trick` + gesture + `GestureSpeed` + `TrickHeight`, then `HoldPattern` in the air) yields `B_OLLIE_G → B_OLLIE_A → B_AIR_CYC → BLEND_LAND` and `B_KICKFLIP_IN_G → IN_A → OUT1 → AIR_CYC`. Wired into `ai_trick`/`graph_locomotion` for trick classes 1/2 with the gesture mapped from the TU3 scorable name (`gesture_for_scorable`, `anticipation_for_gesture`). PCU Tour result (telemetry `graph_trick8`, hidden run, 1400 frames): 6 graph pops — Kickflip (256), Ollie (386), PopShuvit (505), Ollie (725), N_FSPopShuvit (793, a grind exit: stays on the clip bridge), PopShuvit (1038); the other five play full chains: `B_KICKFLIP_IN_G → IN_A → OUT1 → B_AIR_CYC → BLEND_LAND`, `B_OLLIE_G → B_OLLIE_A → B_AIR_CYC → BLEND_LAND`, `B_POPSHUVIT_G → _A → B_AIR_CYC/Sequence → BLEND_LAND`. Findings on the way (each a rule now in `graph_locomotion`): the graph ignores a Trick pulse while in brake states or `PushStart` (so no push start / brake intents within 60 line frames before a pop or while a trick is active — hidden runs step 2 ticks per frame, so telemetry frames are half line frames); the ordering bug where `graph_pushing` was overwritten before it was tested (fixed with `was_pushing`). Telemetry gained a `sig` column (P push, B brake, A anticipation, T trick pulse, ^ air, H hold). Screenshots (`graph_trick5`) show a crouched pop and an upright shuvit start without deformation.
- **L-15 Graph grabs** (`graph_grab_intents`, `ai_end_trick`; telemetry `graph_grab`): class-4 grabs `bsgrab`, `bsgrab_right` (TweakX 1), `bsgrab_down` (TweakY -1) hold `RightAirGrab`; `gnd_bsgrab` holds `GroundBSGrab`. PCU Tour: ollie → `B_AIR_CYC` → `GR_GRAB_N_BS_0_INTO` → `BLEND_BS_TWEAK/Cyc` → `GR_GRAB_N_BS_0_OUT` → `BLEND_LAND` → riding. Ground grabs do not leave `BTREE_RIDING` (the graph's ground-grab tree needs a crouch; open). Other grab kinds (mute, nose, tail, stale, seatbelt) still use the clip bridge.
- **L-16 Routes (all six FTL files)** (`challenge_ai_lines.hpp`, `tools/challenge_branches.py`, test `challenge_route_tests.cpp`): the route builder joined paths within 2 m; TU3's FindNewPath searches the 4 m `ai_skater` radius and the retail joins are up to ~3.7 m. At 2 m `ftl_indu_01` played 1 of 7 paths (the leader would have stopped after 15 s) and `ftl_dwtn_01` split into 7 heads. Now: 4 m radius, nearest candidate, every un-fed head tried, longest chain kept. Expected chains: univ_01 5, univ_02 7, univ_03 9 of 10 (paths 12/13 are twin takes linked by branch entries at node 0), indu_01 7 (90.9 s, no branch tables), indu_02 2 of 6 (the other four paths carry skater mask bit 52; the leader's paths 5→4 carry bit 34), dwtn_01 21 (140 s). Branch tables exist only in univ_03 (the twin) and indu_02 (three alternative takes of one stretch for another profile); real choices were not found. The skater mask (PathManager 82456970: usable if `mask & (1<<profile)`) is the retail way to partition paths per skater; the leader's profile id is not yet read from the data (open: needed when a file carries several leaders).
- **L-17 Full-route regression + brake band** (telemetry `route_full`, 86 s, all 7 PCU links): no graph failures, 95 % of rows graph-posed (only grinds, the slide and the revert use clips), 6 `B_SWITCH` entries (no flapping), 1.67 clip changes/s. Brake states were ~7 % of the time because the ±3 % band fires on rolling-friction speed noise of the recorded line (`tools/push_brake_band.py`: at ±3 % brake would trigger 17.6 % / 21.7 % / 19.3 % of ground time on univ_02 / univ_01 / dwtn_01, at 10 % 6.7 / 10.7 / 9.4 %, at 15 % 2.2 / 9.1 / 7.0 %). Brake threshold now `v > 1.10 × desired` (PROVISIONAL), push stays at `v < 0.97 × desired`. Result of the rerun: see the next entry.
- **L-18 Brake band result + stance-agnostic push foot**: with the brake threshold at 1.10 × desired the PCU Tour full route (telemetry `route_band`) has brake states 5.0 % and push states 27.2 % of the rows, no graph failures. Push foot: `LeftPush` normally, `RightPush` on switch-flagged nodes, flipped once per push episode (with an immediate restart) if the graph answers with a mongo (front-foot) push, so a goofy leader needs no stance record. Test switch `leader_goofy=1` (starts on the wrong foot): telemetry `goofy` shows one wrong push at the start (36 mongo rows, frames 56–91) and none afterwards (the first version without the once-per-episode rule flipped twice: 74 rows over 4.5 s). Caveat: the natural-stance record of each leader is still unread (`set_natural_stance` unused), so mirrored (goofy) idle/riding postures of other leaders are not guaranteed; check each mission's leader on a screenshot.

## 3. How to reproduce and verify (scratch build; never overwrite `work/audio-focus-build`)

1. Build: `cmake --build work/telemetry-build --config Release --target skate3_deck_viewer` (configured once with the options of `work/audio-focus-build`: Visual Studio 18 2026, x64, Release, `SKATE3_STOCK_ASSET_ROOT` / `SKATE3_JOYSTICK_DIR` pointing at the recomp install, animation modules data;graph;playback).
2. Run (hidden, scratch profile and save copies from `work/ftl-final-route-verify-20261103/`):
   `skate3_deck_viewer.exe private/board-v4.s3deck private/University.skate --physical-skater --mission-inspect ftl_univ_02 --mission-bundle private/missions/University-auto.s3mission --menu-open 0 --hidden --mission-leader-cam --mission-follow-diag 4 --mission-entry-input "20:up,60:accept" --game-data ../data/big --frames N --profile-dir <scratch>/profile --career-progress-save <scratch>/career-progress.s3host [--mission-shot-at FRAME PNG]...` with `SKATE3_LW_DIAG="telemetry=<csv>"`. (`--mute` is not accepted.) Log files are UTF-16.
3. Inspect: `research/follow_mission_animation/tools/telemetry_summary.py <csv>`; telemetry column `clip` shows `graph:<tree>/<state>` when the graph drives the pose; screenshots via `Read`.
4. Unit/smoke tests: `skate3_npc_intents_tests`; `skate3_npc_graph_smoke <repo root> <game data root>` (needs `private/stock` and `db.big`).
5. Diagnostics switches (all via `SKATE3_LW_DIAG`, `;`-separated): `telemetry=`, `leader_graph=off`, `leader_switch=clip`, `leader_frame=skater`.
6. Handoff hygiene: snapshot with `tools/mission_data/snapshot_audit.ps1`, edit `HANDOFF.md` byte-safe (CRLF, prepend), verify with `verify_audit_preservation.ps1`.

## 4. Applying this to the other follow missions (`ftl_univ_01`, `ftl_univ_03`, `ftl_indu_01`, `ftl_indu_02`, `ftl_dwtn_01`)

What is shared (works for every follow mission once the leader exists): the graph pose, push/brake/turn rules, landing handover, db.big attributes, rubber band, telemetry.
What is per mission (do not assume PCU Tour's data):
1. **Lines / routes:** `ftl_univ_03` has branch tables, `ftl_indu_01` 4 heads, `ftl_indu_02` 12 branch tables, `ftl_dwtn_01` 21 paths/7 heads (`FTL_LEADER.md`). The route chain in `challenge_ai_lines.hpp` is a heuristic; the branch parser/competitor selection is missing (19 B7). Run `challenge_line_stats.py <id>` first (counts, speeds, flags; table in `03` F-R14) and check `orientation_vs_travel.py`.
2. **Leader model:** `private/npcs/leaders/<recipe>.s3skater` via `tools/cas/convert_fingers.py` (PROVISIONAL producer); verify the bone count equals the OnBoard bank (36) or the graph pose is rejected (`leader_graph_ready`).
3. **Natural stance:** the graph driver uses the default natural stance; goofy leaders need `set_natural_stance`/mirroring (open item; the push-foot rule L-11 assumes regular).
4. **Start slots, distances, end volumes:** `FTL_LEADER.md` census tables (three-matrix records need role mapping).
5. **Trick vocabulary:** run `challenge_line_stats.py` events and `load_scorables` names; only classes 1/2 with a name in the 30-gesture table go through the graph; grabs/grinds/slides/reverts stay clip bridges.
6. **Off-board segments:** present in `ftl_univ_02` (9 %), `ftl_univ_03` (3.5 %), `ftl_indu_01` (7.6 %), `ftl_indu_02` (4.7 %) — not handled yet.
7. **Verification per mission:** repeat §3 with the mission id, collect telemetry, look for graph errors (`graph pose failed` in the log), `B_MONGO_*` rows, flapping (`B_SWITCH` repeats), pop/landing pairs, and screenshots at a push, a switch stretch, a trick and a landing.

## 5. Known caveats to carry forward
Turn-intent sign and the ±3 % push/brake dead band are PROVISIONAL; push-foot mapping PROVISIONAL; TrickHeight mapping from air time PROVISIONAL; anticipation window (12 frames) PROVISIONAL; `X` in the speed rule unknown (U-03); everything above verified only in the scratch build on PCU Tour; no retail capture comparison exists (`12` §5).

### L-19 (2026-11-09) Slides and reverts through the stock graph
- Class 9 `fspowerslide` holds `Sliding` + `RightSlide`/`LeftSlide` with a one-tick `…SlideStart`; class 11 `fsrevert` holds `SlideFs180`/`SlideBs180` ~0.5 s. Intents wait for the first grounded update (the recorded event node can sit in the landing's air tail). When the line's flag 0x01 (switch) is set, left/right and Fs/Bs are mirrored. No push/brake while slide intents are held.
- Telemetry run `slide6` (PCU Tour, 3400 frames): frames 1226-1245 read `SL_FS_INTO` -> `B_FS_REVERT` under flag 1 (was `B_BS_REVERT` before mirroring). Status: graph-driven; hold times PROVISIONAL.
- BS-named slide/revert events still use the clip bridge. Still open: grinds, off-board walking, bail/respawn, obstacle avoidance, ambient conversion, leader audio, IK, hands/face, per-mission leader data.

### L-20 (2026-11-09) Grinds through the stock graph
- Class 5 events now set the leader's `grind_name` (scorable name upper-cased: FS_CROOK, BS_50_50, BS_NOSEGRIND, BS_5_O). `npc_graph_skater.hpp` publishes the filtered physical state grind (category 3, physics state 400, grinding + name, grind_contact) and the grind physical/conditions blocks; the event's end (event 2) clears it. Family / approach / trick-out chromosome fields stay at reset values (PROVISIONAL; the stock `T_Grind*.xml` states select on name only).
- Run `grind1` (PCU Tour): frames 746-799 read `B_FS_GRINDCROOKS`; 2059-2091 read `B_GRIND5050` / `B_GRIND5_O`, with pops out of the grind and landing through the graph. No graph failures. BF_ (back-foot) names are not mapped yet; unmapped names fall back to the clip bridge.
- Initial wiring bug (found by telemetry): my first edit left the old clip branch running after the graph grind started; fixed by restoring the `else if` chain.

### L-21 (2026-11-09) Off-board walking (compiled, NOT run)
- Line flag 0x08 now feeds the graph an off-board observation: category 6, physics state 501, `OB_SteerMagnitude/OB_Mag/OB_BipedStickMag/OB_BipedWorldZ` from the ground speed, `OB_Steer` from the turn intent, `OB_Sprint` above 5.5 m/s, locomotion state Stand/Walk/Run/Sprint (thresholds 0.3/2.5/5.5 m/s PROVISIONAL), gait phase advanced with speed (PROVISIONAL), `board_present=false`, no push/brake intents.
- Status: builds; not verified in a run. The user asked (2026-11-09) that I stop launching the game, so verification is left to the user's playtest: watch PCU Tour near the end (frames ~2326-2519 at lag 4) for the leader walking/running beside the board, and report any T-pose or stuck stand.

### Standing rule (2026-11-09)
Do not run the viewer (hidden, muted or otherwise) unless the user asks; it interferes with their game. Audit statically; the user playtests. Telemetry runs recorded above (L-15..L-19, `grind1`) predate this rule.

### L-22 (2026-11-09) Retail AI bail / wipeout: how it is triggered (static, no game run)
- Source: `PathController::HandleWipeouts` `8246EF78` (listing: research/private/follow_mission_animation/hw_wipeouts.txt, git-ignored). RECOVERED structure: it reads the actor's physics output flag (byte +59 of the physics-out block, "wiping out"), keeps the previous value in controller byte +924, and acts on the edges:
  * rising edge (now wiping, was not) -> `WipeoutBegin` `8246EE30`;
  * falling edge -> clears the recovery fields (actor +1872 float, controller +29 / +756 / +760 / +943 reset);
  * while wiping -> `UpdateWipingOut` `8246EA90`; while not wiping with the countdown at +888 > 0 it decrements (unless +922 is set) and saves the actor position into controller +112 (the last-good position used for respawn).
- Consequence: a retail leader bails **because its physics wipes out** (collisions, bad landings, the player), not because the recorded line says so (U-06: the recorded PCU Tour lines hold only events 0/1/2). The CE leader is a kinematic replay with no physics body, so it has no wipeout source. This matches the ratings in doc 10 D-14: not a port gap of animation, but a missing physics input.
- Decision: no leader bail is invented (it would not be retail-correct and would break the authored route). The stock graph already contains the wipeout states (`wipeout.xml`; physical wipeout fields), so when a collision source exists (player hit, obstacle volume) the producer only needs to set `PhysFilteredState wipeout` + the wipeout physical block and use db.big bail times (follow/race/ambient 3/3/2 s, already read). Marked **OPEN: needs a physics/collision source**. U-06 answer: leaders can wipe out in retail only through physics events; none occur on the authored route.

### L-23 (2026-11-09) Post-mission ambient conversion: design only (not implemented)
- CE today: when the mission ends `main.cpp` calls `stop_leader()` (`living_world_system.hpp`), which deactivates the leader slot ("challenge over"). Retail `ConvertToAmbientSkater` keeps the skater riding as an ambient AI.
- Intended change (deliberately not made blind): a `convert_leader_to_ambient()` that clears `leader` / `reserved` on the slot, keeps it active on its current line, and lets the ambient logic despawn it at the line's end. It touches the leader-only code paths (graph pose, `a.leader` checks, rubber band), so it must be verified in a playtest; the user asked on 2026-11-09 that the agent stop booting the game, so it is left as the next verified step. Suggested guard: `SKATE3_LW_DIAG="leader_ambient=1"` first, then default on once seen.

### L-24 (2026-11-09) Ambient release flag (compiled, NOT run)
- `SKATE3_LW_DIAG="leader_ambient=1"`: `stop_leader()` no longer just removes the leader; the slot drops its leader/reserved flags and line pointer and returns to the ambient pool (`was_leader` lets `start_leader` take it back for the next mission). The ambient spawner may then place the character on a living-world line. Default stays off (removed). Not play-tested: to try, set the variable before launching `PLAY_PCU_TOUR.cmd`, finish the mission, and look for the leader character appearing as an ambient skater (log line: gone = "converted to ambient").

### L-25 (2026-11-09) Playtest report: switch/fakie glitchy, backward pushes, high early ollie, face clipping (static analysis, NO run)
User report from a playtest of the scratch build. Analysed from the existing telemetry CSVs (run `grind1`, 2468 rows) and the stock graphs; the game was not launched.
- **Backward push / walking (fixed, unverified):** flag 9 (switch + off-board) rows (76) have the recorded skater yaw 179.0 deg off the travel direction (median -179.0, 100 % beyond 90 deg); flag 1 rows are 0.1 deg. Off-board nodes under the switch flag therefore use the same 180-degree convention as the board's flag 0x01, but the skater quaternion was used as recorded, so the leader faced backwards there (the run showed `B_PUSH_*` and `B_BRAKE_MONGO_OUT` on flag 9 rows). Fix: apply the 180-degree rotation to the skater quaternion when `(flags & 9) == 9` (`living_world_system.hpp`, next to the board's flag-1 negation). Off-board rows also get no push/brake intents (L-21).
- **Switch / fakie (changed, unverified):** the stance used `(flags & 12) == 0`, so it reverted to regular during every airborne switch tick (flags 5) and returned on landing, feeding the graph a fakie flap around each switch pop. The stance now survives the air (`flags & 8` only excludes off-board). The graph's own transitions looked clean in the CSV (BLEND_LAND -> B_SWITCH 3 frames later at 539 / 1060 / 2124).
- **High early ollie (not changed):** the ollie at frames 380-433 rises 2.03 m (y 72.3 -> 74.4) on the recorded line and the position is the retail recording, so the height is not synthesized. Suspects that remain: `TrickHeight` (PROVISIONAL 0.9 vs 0.4 from the air time) choosing a big body lift in `B_OLLIE_A`, and the ground rise of that stretch. To check in the next playtest: `SKATE3_LW_DIAG` has no switch for TrickHeight yet; if it still looks too high, lower `a.trick_height` for class-1 ollies first.
- **Face / eyes behind the head (NOT fixed, cause unknown):** all 36 graph bones are finite with unit scale (SMOKE_DUMP probe, `npc_graph_smoke` with `SMOKE_DUMP=1`), so no bone collapses. Facial joints are rigidly attached to the Head joint (`Binding::face_follow_head`, an opt-in presentation fix, not the retail FACE stream). The break most likely comes from the skull and the face rig not following the same joint under the graph's head pose. Next step needs a close-up of the head with `leader_graph=off` vs graph; the smoke probe now prints the per-bone SQT for any phase to compare.

### L-26 (2026-11-09) Face fix attempt; high ollie withdrawn (static, NO run)
- **High ollie:** the user says the Pickwick bench (a DMO object that has not spawned yet) is why Reda ollies that high on the recorded line. Withdrawn: no change needed, nothing is wrong with the leader (L-25 suspect list closed).
- **Face probe results** (`npc_graph_smoke` with `SMOKE_CLIP=R_IDLE_RIDE_N_0_CYC`, console only): the graph's coast pose vs the old clip pose differs on the head chain only in rotation (Head bone 8: 27.5 deg more pitch, bone 7 33.7 deg) and the head-chain translations are identical (no bone-length difference), so the head geometry itself is not broken. An existing close-up (graph pose, push, `graph_on/shot-300.png`) shows a normal face in profile.
- **Hypothesis (INFERRED, unverified):** the leader's face attachment (`Binding::face_follow_head`) only catches joints by name tokens or by being descendants of those; separately rooted facial pieces with other names kept following a root ancestor and trailed behind the head once the graph pitched it further than the clip did. Change: in `Binding::make` (leader only) every unbound joint that sits above the Head joint's bind origin (dy >= -0.03 m) and within 0.45 m of it now also follows the Head palette (fingers are far, shoulder / upper-leg helpers sit below). Compiles; not seen. If eyes still trail, the next thing to read is the per-joint list of the S3SKTR06 skin (names, parents, bind positions) and which joints are still on `rigid_ancestor`; a log of that list would be quick to add behind a flag.

### L-27 (2026-11-09) Playtest 2: fakie that sticks, backward pushes on the bank, instant stance flip around a shuvit (static, NO run)
- **Graph semantics (RECOVERED from the stock XML, `MotionGraphIncludes/ground.xml` lines 311-319, `switch.xml`):** `Riding.Turning.Switch` (B_SWITCH, 0.1 s, "Switching" score augment) is entered when `IsRidingFakie` AND (`IsRidingSwitch` OR `InParentStateForTime > 0.6`). So a board that lands reversed (after a pop shuvit) rides FAKIE first and only after 0.6 s does the actor take the switch stance (mirror toggle); when the board is forward again while already mirrored, `IsRidingSwitch` is true, so the toggle back is immediate. `PushFromFakie` (mongo push) exists for pushes while fakie. Reproduced offline with the console harness (`SMOKE_SWITCH=1 skate3_npc_graph_smoke`): landing fakie -> BLEND_LAND 42 ticks -> BTREE_RIDING -> B_SWITCH at +79 ticks (one toggle); stance bit back -> B_SWITCH on the next tick.
- **Root cause of the visible glitch:** the leader's world orientation applied the 180-degree "effective root" turn from the LINE's flag 0x01 (instantly, at touchdown), while the pose stayed in the un-mirrored stance for the 0.6 s fakie dwell (and the graph pushed with `PushFromFakie`). Result: body facing travel while the graph played fakie / mongo pushes ("pushes backwards", "stuck in fakie"), then at B_SWITCH the pose mirrored with no matching root change ("switches stance and back"). Retail `GetEffectiveRoot 82BE3650` negates the root axes exactly while the actor is MIRRORED.
- **Fix:** `GraphDriver::stance_toggled()` (actor mirrored vs its initial state); `living_world_system.hpp` now negates the recorded board frame iff the graph is mirrored (`leader_switch=clip` or no graph keeps the old flag rule). During the 0.6 s fakie dwell the board now rolls tail-first with the rider carried by the board, as the retail player does; at B_SWITCH root and pose change together. Telemetry yaw-vs-travel for flag-1 stretches will therefore read ~180 deg off during the dwell (expected).
- **Status:** compiled, not run. Open if it still looks wrong: (a) whether the retail physics reports `IsRidingSwitch` earlier than the 0.6 s fakie dwell for AI skaters (the packet's `riding_switch` / `physical_stance` is not fed by the NPC driver); (b) the air portion: the stance bit flips mid-air on a shuvit.

### L-28 (2026-11-09) L-27 RETRACTED after playtest; stance now matched to the line (static + console harness, NO game run)
- **Playtest 3 result:** L-27 (world orientation follows the graph's mirrored state) made it worse (user). Reverted: the world orientation negates the recorded board frame by the line's flag 0x01 again (82453A58). Reason it was wrong: the recorded SKATER root faces the travel from the touchdown of a switch landing (flag-1 ground yaw within 0.1 deg), so the retail actor is already switched on landing; waiting for the graph's own toggle gives root and pose different stances for the dwell.
- **Mechanism measured (console harness, `SMOKE_SWITCH=1` prints the actor's stance bits):** the shuvit's air animation sets `board_backward` and the fakie flag; `B_SWITCH` toggles `mirrored` + `relative_switch` together (`AnimationState::apply_stance_events 82B98980`, attributes "mirrored" and "switch"). Entering B_SWITCH needs IsRidingFakie AND (IsRidingSwitch OR `InParentStateForTime > 0.6`); the parent-state timer restarts with sub-state entries (pushes), so on a stretch with pushes the toggle can fail to arrive: stuck fakie playing `PushFromFakie` (the reported backward pushes on the bank).
- **Change:** `GraphDriver::toggle_stance()` applies the same two attributes; `graph_locomotion` calls it on the first grounded tick whenever the graph's stance differs from the line's flag (never while grinding or off-board). Harness result with the forced toggle: landing = `BLEND_LAND` -> `BTREE_RIDING`, no `B_SWITCH`, fakie 0, and the same silent toggle when the bit returns (`SMOKE_SWITCH=1 SMOKE_FORCE=1`). The mirror toggles on the landing tick (a pose pop on the first land frame is possible; unverified).
- **Not verified in the game.** Still unknown: whether retail's AI reports IsRidingSwitch earlier through the physics stance packet (the NPC driver does not feed `physical_stance`), the `board_backward` bit across a second shuvit, and the face joints (L-26).

### L-29 (2026-11-09) Switch / fakie: follow what retail actually does (L-28's forced toggle removed)
- **Evidence (static, retail binary):** `82453A58` (listing research/private/follow_mission_animation/getmatrix_a.txt, git-ignored) builds the node's basis (`82453970`) and, when the node's flag byte (+40) bit 0 is set, XORs the sign bits of the first and third axis vectors (offsets +0 and +32), i.e. negates X and Z = a 180-degree turn about Y. This is the matrix the PathController steers the physical board toward (03_RETAIL_ARCHITECTURE F-R, `82453AD0`). RECOVERED consequence: on a flag-0x01 stretch the retail NPC's physical board is steered to point ALONG the travel, so it rides forward; it is not fakie. The recorded reversed board is only the recording of the player's pop shuvit. Consistent with the recorded skater root facing the travel (flag-1 ground yaw 0.1 deg).
- **So** the retail graph only sees fakie where the physical board really points against the travel (after a revert, a 180); the stance (mirrored + switch) then follows from `IsRidingFakie` + the 0.6 s dwell exactly as for the player. The line flag must not be fed to the graph as fakie. Both earlier attempts (L-27 orientation by the graph's stance, L-28 forcing the stance at touchdown) were guesses around that and are withdrawn.
- **Change:** `living_world_system.hpp` computes `geo_fakie` from the applied world Z axis against the node's horizontal velocity (cos < -0.5 reversed, > 0.5 forward, hysteresis in between, ignored below 0.3 m/s); the graph's fakie input and the push foot use it; `toggle_stance` is no longer called (kept in `npc_graph_skater.hpp` for the harness). World orientation is the flag rule (82453A58) again. Expected: flag-1 stretches (PCU Tour 535-791, 1038-1262, 2085-2519 in line frames) ride forward in the regular stance with no B_SWITCH; only the revert aftermath (1232-1262) and the 7 frames at 607-613 read as fakie. Compiled; not run in the game.

### L-30 (2026-11-09) Audit-first pass: stance / board-flip audit (doc 22), no code change
User instruction: prioritise a full audit over implementing. Result: `22_STANCE_FAKIE_BOARD_FLIP_AUDIT.md` — node flag bit 0 = the recorded `board_flipped` (GetEffectiveTransform 82C01BF8 / Node::GetMatrix 82453A58), `GeneratePhysicsInput 8246DE38` keeps the physical deck's 180-degree side (target = effective node matrix, negated again when it opposes the deck), the stance graph (`ground.xml` Switch, `AnimationState::apply_stance_events`), and an inventory of 14 inputs the NPC driver publishes as zero (S-01..S-14), including the slide direction (zero reckoning Z -> arbitrary FS/BS, S-08), the foot frame (S-09) and the flat-ground observation (S-12).

### L-31 (2026-11-09) Audit: Reda's natural stance (doc 22 section 9), no code change
Reda is REGULAR (roster field 5 = 1, same column the Free Play picker uses; retail `GetCACSettings 82590B50` byte +120). The npc graph is initialised GOOFY (`AnimationState` default, never set), which explains the mongo pushes, the push-foot / slide-direction compensations (`foot_flip`, L-19 mirroring) and part of the stance trouble. Highest-value next implementation once audit-first is lifted: `set_natural_stance(0)` + recapture `initial_mirrored_` + drop the compensations.

### L-32 (2026-11-09) Audit: retail push / brake rules + face notes (doc 22 sections 8 and 10), no code change
`GeneratePushIntents`: no push when moving backwards relative to the push direction (retail never pushes fakie), threshold 0.97 (0.99 for challenge type 23) x desired, x0.3 per condition (recent flag, +923 timer, downhill < -0.22, speed > 11 m/s), steering gate, foot chosen from stance state (no alternation). `GenerateBrakeIntents`: continuous strength, scale 0.3 / 0.12 / x0.4 uphill. Fakie tracker `UpdateRidingFakie` (repo core): eligible after 3 s from teleport, ground or air, not while doing a trick; true at once when ground speed > high threshold and deck velocity . board axis < -0.5, or after 0.2 s above the low threshold. Face: only streams (doc 22 sec. 8); the leader's helper (twist) pass already follows external poses.

### L-33 (2026-11-09) Audit: PathController frame order, gradient, speed intents (doc 23), no code change
`23_PATHCONTROLLER_FRAME_ORDER_AND_SPEED_INTENTS.md`: the 7-step order of `Update 8246FA30`, `CalculateGradient 8246B9C0` (rise over horizontal run; feeds the push/brake thresholds), `GenerateSpeedIntents` gate (physics byte +438), the turn path through `OnBoardMotion` requests, and gaps P-01..P-06.

### L-34 (2026-11-09) Audit: AI trick intent pipeline (doc 24), no code change
`24_AI_TRICK_INTENT_PIPELINE_AUDIT.md`: `CheckForImpendingTrick` (60-frame look-ahead, `+776` frames to the event, impending flag for pop types 1/2, nollie marker pi, push gate 40 frames via a x0.3 threshold), `SetTrickIntent`, `GenerateTrickIntents` structure, `UpdateAirborneStatus` landing plan; gaps T-01..T-06. Also: the harness got `SMOKE_NAMES` (encoded intent names) and `SMOKE_CLIP` / `SMOKE_DUMP` / `SMOKE_SWITCH` probes; the retail FastString keys are built at static init, so intent names cannot be read from the image directly.

### L-35 (2026-11-09) Audit: the AI -> graph intent contract (doc 25), no code change
Intent keys are named globals, so every intent an AI function writes could be resolved (lis/addi pairs over 82468000-82472000). Findings that matter for the playtests: retail trick intents are GestureSpeed = 1.0, TrickHeight = 1.0 and DontMirrorTrick = 1.0 for pop types (CE sends 0.75 / 0.4-0.9 and no DontMirrorTrick: the pop may be mirrored in switch), anticipation is AnticMag / AnticAngle, the aerial trick holds Trick + HoldPattern, revert is Trick + SlideFs180/Bs180, slides have no Sliding, off-board writes OB_Mag / OB_MagHeld / OB_Steer (+ OB_Sprint), and WipeOutRequest is written by UpdateAirborneStatus / UpdateRubberBanding / Update. This retracts the doc 24 remark that intent names cannot be read.

### L-36 (2026-11-09) Audit: how the graphs consume the AI trick intents (doc 25 sec. 4)
`DontMirrorTrick` selects between the Regular and the Switch variant of every gesture trick (ActionGraph `T_Trick.xml`, MotionGraph `Tricks/T_*`): retail AI always sets it for pops, CE never does, so pops are mirrored while the leader's graph is mirrored. `AnticMag` (> 0.9) + `AnticAngle` (ollie <= 0.52 rad, nollie >= 2.62, shuvit windows) choose the anticipation and drive `Compression`; CE bypasses both with the named intent.

### L-37 (2026-11-09) Audit: WipeOutRequest / AI_ForceOffBoard writers and the OB_Mag chain (doc 25 sec. 5)
Retail AI can bail on its own tricks (UpdateAirborneStatus rolls a per-profile failure and writes WipeOutRequest), the unstick state machine and a controller flag +938 also write it; AI_ForceOffBoard is script-set only. OB_Mag (action graph) becomes OB_SteerMagnitude (motion graph) through CreateMGIntentFromAGIntent; CE's L-21 wrote OB_SteerMagnitude into the action-graph map (ignored) plus OB_BipedStickMag / OB_BipedWorldZ which retail AIs never write. U-06 (leader bails?) revised: possible, depends on the leader's trick-failure profile data.

### L-38 (2026-11-09) Audit: GeneratePerFrameTrickIntents (doc 26), no code change
Retail anticipation is Ollie / Nollie only (AnticAngle 0 or pi) for every pop type, written the whole impending window while not pushing and |steering error| < 45 deg; Crouch, Manual and GrabWorld intents exist; the per-state jump table (state = trick class); the powerslide writes LeftSlide = -0.42 and RightSlide = +0.42 together and picks the Start side from the sign of the steering error (no Sliding intent). Gaps A-01..A-07 in doc 26.

### L-39 (2026-11-09) Audit: AI steering gates resolved against data (doc 26 sec. 7), no code change
The 64-bit GetData keys in the AI code were resolved against the `ai_skater` default record: turn 18 deg (CE matches), push steering gate 40 deg (CE's PROVISIONAL value is correct), brake steering gate 40 deg (CE has none), brake strength range 0.1, speed gates 2.0 / 4.0. Full 38-field record listed. Open: the follow-challenge `ai_skater` override and the remaining 28 field meanings.

### L-40 (2026-11-09) Audit: all ai_skater keys read by the AI code, AdjustDesiredSpeed in full (doc 26 sec. 8)
21 of the 38 `ai_skater` default fields have a code site (turn 18, steering gates 40/40, brake range 0.1, speed gates 2/4, rubber band constants, gains 0.3 / 0.125, wipeout seconds). `AdjustDesiredSpeed`: desired * (1 + 0.3 X + 0.125 s), X = AIController+52 (external modifier), then profile min / max speed clamp by mode. U-03 reduced to the writer of AIController+52.

### L-41 (2026-11-09) Audit: position-based path following, signed speed, obstacle avoidance inventory (doc 27), no code change
Retail follows the recorded line by the physical position (nearest / approximated node + fraction), not by time; `UpdateVelocity` gives a SIGNED speed along the effective deck; the obstacle block (skater / pedestrian / vehicle / dynamic obstacles, speed adjust, skitching, safe position, avoidance strategy and width, destination node adjust) is listed with addresses. Gaps F-01..F-05. Symbol facts: 82453A58 = GetEffectiveBoardOrientationAsMatrix.

### L-42 (2026-11-09) IMPLEMENTED from the audit (user: "add it and I will test it"); verified only in the console harness, not in the game
Changes (scratch build `work/telemetry-build`; harness = `skate3_npc_graph_smoke`, no game):
1. **Natural stance REGULAR** (doc 22 sec. 9): `GraphDriver::load(..., regular = true)` calls `set_natural_stance(0)` before capturing `initial_mirrored_`. Harness: RightPush -> `B_PUSH_*` (regular), LeftPush -> `B_MONGO_PUSH_*`; switched: LeftPush is the regular push. The push foot is now `RightPush` un-mirrored / `LeftPush` mirrored (`!stance_toggled()`), the mongo-detect `foot_flip` auto flip is removed (`leader_goofy=1` still inverts it for diagnosis).
2. **No push while fakie** (doc 22 sec. 10): `push` requires `!geo_fakie`.
3. **Retail trick intents** (doc 25 sec. 1): `GestureSpeed` = 1.0, `TrickHeight` = 1.0 for every pop, `DontMirrorTrick` = 1.0 on the pulse and while airborne.
4. **Anticipation** (doc 26 sec. 1): the named `*Anticipation` intents are replaced by `AnticMag` = 1 + `AnticAngle` = 0 (pi for a nollie) for the 60-frame impending window while not pushing, |steering error| < 45 deg, no grab / grind / off-board. Harness SMOKE_TRICK: Kickflip, PopShuvit, Heelflip, N_Kickflip, 360Flip all go `B_ANTIC_INTO -> B_ANTIC_CYC -> FromAntic -> <trick>_G -> _A -> land`.
5. **Powerslide / revert** (doc 26 sec. 5): `LeftSlide` -0.42 + `RightSlide` +0.42, no `Sliding`; Start pulse by FS / BS and the graph's stance (un-mirrored Left = SL_FS, Right = SL_BS; mirrored swapped, harness SMOKE_SLIDE / SMOKE_SLIDETOGGLE); reverts `SlideFs180` / `SlideBs180` swapped likewise.
6. **Off-board intents** (doc 25 sec. 5): only `OB_Mag`, `OB_MagHeld`, `OB_Steer`, `OB_Sprint` (harness SMOKE_OFF: NB_STAND -> NB_WALK_FWD -> NB_RUN_FWD -> NB_SPRINT_FWD -> NB_STAND, identical to the old extra intents).
7. Kept (PROVISIONAL, deviations from retail, noted): the 60-frame brake / new-push suppression before a pop (the graph drops the Trick pulse in brake / push-start states), the 0.97 push threshold (retail 0.97 / 0.99 and the x0.3 conditions: gradient, 40-frame pre-trick), the boolean brake, the time-based replay.
Also in the harness: `SMOKE_NAMES`, `SMOKE_FOOT`, `SMOKE_MIRRORPUSH`, `SMOKE_OFF`, `SMOKE_SLIDE`, `SMOKE_TRICK`, `SMOKE_SWITCH`, `SMOKE_FORCE`, `SMOKE_DUMP`, `SMOKE_CLIP`. Unit tests (`npc_intents_tests`, `challenge_route_tests`) run clean.

### L-43 (2026-11-09) Playtest of L-42: whole run backwards (fixed, unverified); "instant 180 kickflip" still reported (open)
* **Whole run backwards + backward pushes:** `set_natural_stance(0)` makes the regular rider MIRRORED in its base state (it XORs flag bits 31 and 30, `skater_animation.cpp:237-243`; the repo's player path says the same: `main.cpp:2240` "regular rider ... toggled by switch"). Retail `GetEffectiveRoot 82BE3650` negates the skeleton root X/Z while mirrored (`graph_skater.cpp:598-605`), i.e. the posed skeleton faces the physical effective orientation turned 180 degrees about Y. The leader placed the skeleton with the physical orientation only, so a mirrored (regular) leader faced backwards all run. Fix: `GraphDriver::mirrored()` (absolute); the placement turns the actor world 180 degrees about Y while the graph is mirrored (`living_world_system.hpp`, next to the flag-1 board rule); the physical forward is kept in `AiSlot::phys_forward` and used by `geometric_fakie` so the extra turn is not read as fakie. A real switch (graph toggles mirrored) now also flips the root, as in retail.
* **Diagnostic:** `SKATE3_LW_DIAG="leader_regular=0"` builds the graph GOOFY again (the pre-L-42 state: forward, the old foot rule via `foot_flip`), `leader_graph=off` the clip bridge. Use them to bisect which of the L-42 changes causes what.
* **Harness fact worth keeping:** with the regular (mirrored) base a `Kickflip` gesture WITHOUT `DontMirrorTrick` plays `B_HEELFLIP_*` (the Switch variant of the trick, ActionGraph `T_Trick.xml`); with `DontMirrorTrick` it plays `B_KICKFLIP_*` (`SMOKE_TRICK=Kickflip` / `SMOKE_NODM=1`). So the retail AI's `DontMirrorTrick` is what keeps the recorded trick name for a mirrored rider; the L-42 intent is right.
* **"Instant 180 kickflip" (open, cause unknown):** world yaw is continuous across the kickflip in telemetry (frames 246-292: heading error within 5 degrees, line flags 0 -> 4 -> 0), so it is not the root orientation. Candidates: (1) the mirrored root (now changed, may already be the cause: before L-42 the base was un-mirrored and the same symptom was reported, so probably not the only cause), (2) the leader board: `leader_board` applies the recorded board quaternion x `board_rest` (calibrated once while riding regular) in the air, so a bad calibration shows as the board snapping 180 degrees at the pop, (3) the Regular / Switch trick variant clips authored for a different handedness, (4) the pop clip's own root yaw. Next audit step: the SKATEBOARD_ROOT bone orientation in the ride pose vs the recorded board quaternion over one kickflip (harness probe with the telemetry line) and the board bone while mirrored.

### L-44 (2026-11-09) "He keeps spawning in goofy" in the clip-only run: clip bridge now plays mirrored for a regular leader
* Cause: the clip bank (OnBoard.abin, `RIG_TPOSE` base) is the goofy / un-mirrored authoring; `leader_graph=off` (and every clip-bridge pose inside the graph mode: non-gesture pops, bridge grabs, BS slides) played it as is, so Reda rode goofy there. Only the graph's own pose was made regular (L-42).
* Change: `Pedestrian::base_mirror` (set from `leader_regular`, default regular) mirrors every clip sample and its root motion (`mirrored != base_mirror`); the skater bank's mirror axis is set to X (`ClipBank::set_lateral_x(true)` in `main.cpp`; the skater riding clips face +Z, the pedestrian bank detects its own axis). The graph's external pose is untouched. The mirrored-root 180-degree turn of L-43 now applies only while the actor displays the external graph pose (`a.actor.external`), so bridge poses are not rotated.
* UNVERIFIED in the game: the mirror axis for the skater bank is an assumption (mode 1); if the clip-only leader looks twisted rather than regular, the axis is wrong (mode 2). `leader_regular=0` restores the old goofy clips.

### L-45 (2026-11-09) Playtest 5: much better; kickflips / heelflips still "instantly change stance in the air" (bisecting)
* User: regular + forward + pushes fixed; kickflip / heelflip still change stance instantly in the air.
* Harness evidence (no game): the graph's stance bits are constant through a kickflip (`SMOKE_TRICK=Kickflip`: toggled 0, mirrored_abs 1, board_backward 1 throughout) and the model-space foot positions keep the same handedness through riding -> antic -> kickflip air -> landing, with and without `DontMirrorTrick` (`SMOKE_FEET=1`: right foot stays the front foot, left foot z -0.08 -> -0.33 -> -0.09). So the graph POSE does not switch stance in the air.
* Line data (ftl_univ_02 path 0, kickflip event node 39): the recorded BOARD rotates 38 / 44 / 77 / 91 / 145 / 44 degrees between consecutive nodes (4-9 frames apart; 401 degrees total) while the skater quaternion moves 2-12 degrees; the leader's board follows the recorded board quaternion x `board_rest` every frame (`leader_board`), the body follows the graph. A board that flips 145 degrees in 9 frames under a body that does not is the likely thing read as "instantly changes stance".
* Bisect tool: `SKATE3_LW_DIAG="leader_board=clip"` (launcher `PLAY_PCU_TOUR_BOARDCLIP.cmd`) makes the board follow the pose / clip instead of the recorded quaternion. If the instant change is gone, the cause is the recorded-board override (next: retail's board under the stock flip animation, `B_KICKFLIP_IN_A` board bone vs the line).

### L-46 (2026-11-09) Playtest 6: board override ruled out; "body turns 180 in the air" explained and fixed (unverified)
* `leader_board=clip` (user): broke the working fakie / switch and did not fix the kickflip, so the recorded-board override is needed and is not the cause. User's answer to "what snaps": the BODY turns 180 degrees in the air and back on landing.
* Telemetry (run `grind1`, per contiguous air segment): air segments at frames 1652-1674 (heelflip), 2013-2036 (kickflip), 2050-2065 (heelflip), 2081-2101 (FS pop shuvit) have the applied yaw 180 degrees from the travel, while the first kickflip (259-285) and the other air segments are forward. Those backwards segments sit in the stance-bit-0 stretch after the revert (frames 1263-2084) and the following switch stretch: the recorded SKATER quaternion embeds the recorded actor's mirrored state (the same 180-degree convention as off-board flag 9), but on the ground the leader uses the BOARD frame, so the body differed by 180 degrees between ground and air and turned around at every takeoff / landing. (The python `fwd()` of `orientation_vs_travel.py` gives implausible absolute numbers for the skater quaternion: do not use it for this.)
* Change: in the skater-frame case (air / off-board) the recorded skater quaternion is turned 180 degrees when it faces away from the previous physical forward (`AiSlot::phys_forward`), keeping the body continuous through takeoff, flips and landing. Compiled; not run in the game.

### L-47 (2026-11-09) Audit: FACE streams really exist in the stock data (doc 28)
2632 of 2672 OnBoard clips carry a FACE blend-pose stream (10 634 keys, ~100 pose ids); `SkaterFacePres.abin` holds the 49-bone face hierarchy and 102 expression poses, `SkaterFaceSimPres.abin` the 31 Reda face joints. CE shows a frozen neutral face glued to the Head. Implementation path written down (doc 28 sec. 3); probe `SMOKE_STREAMS=1`.

### L-48 (2026-11-09) Hands and face for the leader (implemented; console-verified up to the data, not seen in the game)
* **Fingers:** `GraphDriver` now owns the stock `HandAnimation` (SkaterLeft/RightHand.abin); after every graph tick the clip's LEFTHAND / RIGHTHAND blend-pose streams are dispatched (harness: 17 bones per hand, 2 poses pushed per frame, finite). `apply_leader_fingers` composes each hand chain under the body's LeftHand / RightHand bone and writes the 34 finger skin joints (the player's `==== hands ====` path in main.cpp; before, the fingers rode rigidly on the hand: straight, stiff). Disable: `leader_hands=off`.
* **Face:** `SkaterFacePres.abin` poses are PER CHARACTER (`GIOVANNI_REDA`, `SHINGO`, ...: the face rig placement for that skater; doc 28). `apply_leader_face` composes the leader's face pose (FK over the 49-bone face hierarchy) under the body's Head bone and drives the matched skin joints. It validates itself at runtime: predicted bind positions vs the skin's inverse binds must agree within 2 cm, otherwise the old rigid attachment stays; the log line is `MISSION_LEADER face pose <NAME>: N joints, worst bind-position error X m -> applied / REJECTED`. Neutral expression only (the FACE stream keys are not evaluated). Disable: `leader_face=off`.
* Diagnostic launcher: `work/telemetry-run-20261109/PLAY_PCU_TOUR_NOHANDFACE.cmd` (`SKATE3_LW_DIAG="leader_hands=off;leader_face=off"`; the separator is `;`).
* Also this session: air-orientation continuity (L-46), regular stance with the mirrored-root turn (L-43), clip-bridge mirroring (L-44).

### L-49 (2026-11-09) Audit: AI observed-event records (doc 29), no code change
AIOut event records (flag bits + payload offsets) for wipeout / trick / respawn and `GetCharacterFromObservedIndex` -> character row; `UpdateAudioEvents` posts them per observed AI skater within a distance gate. CE posts nothing. IK was already audited (doc 07).

### L-50 (2026-11-09) Audit: PathController field map (doc 30); node flag 0x02 = recorded crouch
Field census of offsets 560-946 with read / write sets and inferred names (steering error +824, path-width ratio +828, signed speed +808, crouch flag byte +648 bit 1, ...). Telemetry: node flag 0x02 occurs in 3 runs (before the ollie at 362-372, during the ollie / grab 385-416, before the ground grab 1181-1192): retail writes `Crouch` for it; CE ignores it.

### L-51 (2026-11-09) Audit: steering error / path deviation (doc 31), no code change
Retail steering error = signed angle between the effective DECK forward and the vector to a target point (predicted node, pulled toward the path centre line when the lateral offset ratio exceeds 0.4, fully at 3.0); CE uses velocity heading vs a 15-frame look-ahead. Gaps E-01..E-03.

### L-52 (2026-11-10) Audit: how skater and body react to flip tricks, goofy vs regular (doc 32)
Harness matrix of 30 gestures x {regular, goofy} x {DontMirrorTrick on / off}: with DontMirrorTrick every gesture plays its own clip in both stances; without it a mirrored actor plays the mirror-partner clip (Kickflip<->Heelflip, PopShuvit<->FSPopShuvit, Hardflip<->InwardHeelflip, 360Flip<->Laserflip ...). `board_backward` toggles once exactly for the 180-degree tricks (Pop Shuvit, FS Pop Shuvit, Varial Kick/Heelflip, Hardflip, Inward Heelflip, N_ pop shuvits), in both bases, matching the recorded flag-bit-0 toggles of PCU Tour; the body keeps its front foot through every flip; B_SWITCH must not fire after a 180 shuvit.

### L-53 (2026-11-10) Merge with origin/main (no game run)
main fast-forwarded 29d6cc5 -> e2ce134 with the local work kept uncommitted on top (backup `work/pre-merge-20261110/`). Both sides had
bumped the mission bundle to S3MIS017 with different fields: the merged writer is S3MIS018 (`prepare_district.py`, `catalog.cpp`: teleports
read from 17, objective checkbox row type from 18). Private shaders regenerated from `private/shader-math-20261110` (world / shadow); the
character program has a hand stopgap (`LOCAL_STOPGAP_20261110`: park worlds keep the default character program) because the generator fails on
the old `character-native-inputs.json` (KeyError instance_modulate_colors).

### L-54 (2026-11-10) Full check of L-01..L-52 + retail-rule parity edits (unverified in the game)
Corrections table in doc 33 sec. 3 (fakie pushing, HoldPattern, face poses, doc 32 wording, L-42 revert / slide mapping, brake band). Implemented
retail push / brake gates, fakie push direction, held NewPush, RightPush iff mirrored, crouch flag, antic only before pops, no HoldPattern,
reverts by name, roster natural stance (doc 33 sec. 4). Harness and unit tests unchanged-pass.

### L-55 (2026-11-10) Offline line replay; link-seam deck continuity (unverified in the game)
New console tool `skate3_npc_line_replay` (doc 33 sec. 1). It found that at 11 route seams the recorded deck turns 180 degrees in one node
while the effective deck runs on: each produced a one-tick body turn plus an immediate B_SWITCH. Fix `AiSlot::deck_turn` (read the new link
turned when its deck opposes the ridden deck, flag bit 0 inverted with it). Six FTL routes: yaw jumps 11 -> 0, B_SWITCH 29 -> 18, facing
96.8-100 %. `mission_map_catalog` fails on both the merged S3MIS018 pack (district location counts) and the pre-merge pack (objective index):
mission-data pipeline, not this work.

### L-56 (2026-11-10) Replay pass 2: revert one-shot; fakie / mongo / slide-side findings (unverified in the game)
Doc 33 sec. 6. Facing metric made fakie-aware (99.5-100 % on all routes). Remaining stance disagreement is B_SWITCH timing vs the human
recording (left). 13 mongo pushes are all the graph's `FromFakie` leaf after `B_SWITCH`, not a foot error. Revert changed to retail's one-shot
(Trick + SlideFs180/Bs180 for one tick, no hold, push no longer blocked); the smoke harness shows the same revert tree. Slide start side keeps
the name rule (agrees with the recorded deck swing 5/6; the error-sign rule needs a physical leader).

### L-57 (2026-11-10) Playtest 7: "so much better", small jitter while riding -> steering error from the travel heading
User: everything else right (seams, flips, reverts, face), slight jitter while moving. Replay jitter metric: the deck-based steering error of
L-54 flipped the turn intents 35-48 times a minute (recorded deck wobble, no closed loop); travel heading 3-10. Error now from the travel
heading (HOST deviation, doc 33 sec. 7); push direction still gates pushing. Reusable lessons for other follow missions: doc 33 sec. 8.
Viewer rebuilt; not yet re-tested by the user.

### L-58 (2026-11-10) PCU Tour mission DMO: the retail picnic table Reda ollies over
User: delete the test DMOs, add the retail mission DMOs. Retail `ftl_univ_02` places one prop, `cd_DMO_glbl_PicnicTableBroken` at
(248.08, 72.00, -415.32), the bench of the "high ollie" report. Now spawned while the challenge is active; the 4 test props in
`private/parks/University.layout` are removed. Reference for every mission: `research/MISSION_DMOS.md`. Not yet seen in the game.

### L-59 (2026-11-10) Mission DMO timing and physics audit
objectives_shared waits for ChallengeAsset.IsChallengeAssetLoadComplete before spawn_player: mission assets (and the group's DMOs) load at
accept; CompleteChallenge (after the result screen) releases them. The viewer now keeps the props through the end screen. Mission props are
already knockable (live props join the DMO pool frozen). MISSION_DMOS.md sec. 7.

### L-60 (2026-11-10) Prop sets around PCU Tour; retry
freeskate_* DMO groups are online Free Skate location spots (not career). The open world's own placed props (University world streams,
479 tDMOData: bins, benches, newspaper boxes) are not spawned by the port at all: separate gap. Retry keeps knocked mission props where they
fell (INFERRED from RestartChallenge; port matches). MISSION_DMOS.md sec. 8.

### L-61 (2026-11-10) Leader per FTL mission; pop metric
Retail leaders: Reda (univ_02, univ_03), Rob Dyrdek + Josh Kalis (univ_01), Mike Carroll + Lucas Puig (indu_01), Lizard King + Terry
Kennedy (indu_02, Lizard King not converted), Chris Haslam (dwtn_01). The port always loads Reda: right for PCU Tour only. The two
"pops not played" were pops out of grinds (graph goes straight to `_A`): 108/108 now. Doc 33 sec. 9.

### L-62 (2026-11-10) Open-world placed props (world DMOs)
The University world's own 479 props (bins, newspaper boxes, benches, vending machines) now spawn at map load, frozen in the DMO pool,
so routes like PCU Tour have their street furniture in free roam and in missions (e.g. bins at 249,72,-388 and 241,70,-393, within 30 m of the
mission picnic table). Locator = tDMOData +0x60 (GetStreamedLocator 82C50888); SKATER.P records win. Reference research/WORLD_DMOS.md. Not seen in the game.
For other follow missions: nothing to do per mission; DownTown (786/800) and Industrial (162/180) resolve too.

### L-62 (2026-11-10) Per-mission leader model at launch
`--mission-inspect <ftl id>` now loads that challenge's own retail leader (mission-leaders.tsv from the global spawn records; models from
private/npcs/leaders or pros). Lizard King has no converted model (falls back). Later accepts keep the start-up rider (HOST limit). Doc 33 sec. 10.
Also this turn: the open-world props session finished (University's 479 world props spawn at load; research/WORLD_DMOS.md).

### L-63 (2026-11-10) Sign-up characters audit
The global spawn records are the characters standing at a challenge's sign-up spot (OnStartType 0 Remove / 1 Keep / 2 AlternateLocation at
accept). Reda stands without a board (marquee, IP_HRL_STND_*), the other FTL pros hold the board (marquee_board, IP_HRL_STNDWBOARD_*). The
port spawns none of them. Doc 33 sec. 11.

### L-64 (2026-11-10) Bail and session-marker respawn (all follow missions)
objectives_shared bytecode: a player bail does nothing to the leader in a follow challenge (wipeout handler exits while AllowPlayerBail is
true; ResetAILinesOnBail is only read by the film bail timer). Session marker: SpawnAIAtLocation(leader, StartLocation), StartPath after
1.0 s. Port: bail rewind removed; marker respawns the leader at the start slot, pinned 1.0 s. Leader's own bail needs physics (L-22).
Reference: research/FTL_BAIL_AND_RESPAWN.md.

### L-65 (2026-11-10) Where the leader respawns; falling behind
FindRespawnNode: race types two nodes ahead, other types (FTL) the line node chosen from the stored point (back on his line). Player bail:
no respawn; marker: StartLocation; retry: StartLocation with the countdown. Falling behind only plays Reda speech (309 / 308 / 310 at
>= 15 m / 3..15 m / <= 3 m); no recovered loss path, so the port's 100 m loss stays PROVISIONAL (from the user's playtest).
FTL_BAIL_AND_RESPAWN.md secs. 5-6.

### L-66 (2026-11-10) Follow-mission work stopped (user)
User confirmed retail fails a follower who falls far behind; the source is not found yet (ruled out: stategraph, failure objectives, FTL
manager update, huddistance movie actions; next: DistanceMeter_GetData 8265C978 / SetupDistanceHUDData 82850320). The user then asked to
stop all follow-mission work. State: everything since L-53 is built but unverified in the game except the user's "looking good" on the
mission props run; nothing committed. FTL_BAIL_AND_RESPAWN.md sec. 7.

### L-67 (2026-11-11) Career chain pass touched PCU Tour / Shingo's Turn (user asked for the career chain)
The ECAEB8E619A68AF3 callbacks of ftl_univ_02 / ftl_univ_03 are RECOVERED as hint callbacks (ExecuteHintObjectives 82C755B8): the
fall-behind / passing ones start Reda's speech (event 3, logged as MISSION_SPEECH, playback not ported); ftl_univ_02_0_3 shows
ID_CHALLENGE_TUT_SCHOOL_HINT_01 in hud2/hudtutorial for 10 s (Wait 4). They do not fail the follow. The PROVISIONAL out-of-range
failure is unchanged. Shingo's Continue now travels to Start Park. research/CAREER_CHAIN.md.

### L-68 (2026-11-11) Retail follower failure found (career chain pass)
The FailureObjectives list (attrib 40D40861DD9A6CC6) carries the FTL distance failures: PCU Tour nearest AI >= 100 m, Shingo >= 50 m,
Chris Haslam >= 40 m (research/CAREER_CHAIN.md 10). The host runs them (objectivefailed -> challenge failed) once the countdown ends;
the PROVISIONAL 1 s out-of-range failure stays only for challenges without them. Accepting off board now teleports (it launched the
skater at 58 m/s before).

### L-69 (2026-12-22) All follow missions checked against their data; the Deerman; hand-overs (user asked for every mission system)
| Mission | Competitors | Loss (FailureObjectives, RECOVERED) | FTLMaxFollowDistance | Intro cutscene |
|---|---|---|---|---|
| ftl_univ_01 | dyrdek_ftl | nearest AI >= 50 m | 50 | 07_ProChallenge_Dyrdek |
| ftl_univ_02 | reda_ftl | nearest AI >= 100 m | 100 | none |
| ftl_univ_03 | reda_ftl | nearest AI >= 50 m | 50 | none (one twin path, L-16) |
| ftl_indu_01 | carroll_ftl | nearest AI >= 50 m | inherited | 03_ProChallenge_Carroll |
| ftl_indu_02 | lizardking_ftl + deerman_ftl | GetDistanceToSkater(1) >= 50 m | 50 | none |
| ftl_dwtn_01 | xgames_chris_haslam | nearest AI >= 40 m | 40 | 09_ProChallenge_Haslam |
| ftl_ind_01 | none (cut test record) | nearest AI >= 500 m | inherited | none |

* All: every 60 ticks the leader speaks by distance (309 from 15 m, 308 from 3 m, 310 nearer), the end arrow comes with event 66 and goes
  with 67 on completion, the win is EnteredVolume(<id>_spotvolume_01) and there are no Kill It objectives, so the only win is Owned.
* The leader's warnings use his own voice name (Dyrdek, Caroll, LizKing, Haslam): only Reda, SkateCoach and CameraMan were known before.
* ftl_indu_02's second skater rides now (challenge_ai_lines.hpp `other_skater_route`): paths with a skater mask of their own (+0x48,
  0x82456970), start slot 2. RECOVERED for later: FindNewPath 0x8246C7F8 takes the nearest NODE within 4 m of up to 16 paths, PickBestPath
  0x8246C1C8 the lowest cost 0x8246C230 = turn in radians x 572.96 (refused from 0.8727 = 50 degrees) + random 0..400 + difficulty gap x 250
  + 100. The port still chains whole paths; its order for the Deerman is HOST.
* Not run by the port: the two warm-up `PreloadNIS` events (nothing to load ahead) and the follow HUD natives beyond the distance.
* `trigger_baton_pass` / `trigger_reda_leave`: ported before (CAREER_STORY.md 21), the older "not ported" notes are stale.
* Headless (skate3_challenge_bridge_check, nothing forced): the six real missions end Owned when the leader has arrived and the player enters
  the end volume, and end failed on the tick the distance reaches the authored number, not 1 m before it. `ftl_ind_01` can only be lost: its
  end volume's GUID resolves to nothing in the user's files (cut record). The warning volume, the barrier bail and its teleport of
  ftl_indu_02 fire from their hints.
* Not verified in the game: how the Deerman looks, and the leaders' voices.
