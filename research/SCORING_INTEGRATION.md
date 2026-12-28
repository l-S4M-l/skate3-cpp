# Retail scoring (Score2) in the deck viewer

**2026-11-05 (branch `skate3-scoring`):** the engine below was replaced by the TU3 ScoreModule port; rules, evidence
and the current inputs are in `research/SCORING_1TO1.md`. The file roles in this note still apply; the engine
description, the adapter's state mapping and the "not ported" list here describe driifty's 29d6cc5 version.

**Updated:** 2026-11-02. Nothing is committed.

The scoring was first built in `skate3-cpp-renderer` and then ported here. That repo's `docs/SCORING_HANDOFF.md` has the development history. This repo uses the scoring HUD it already had (`assets/trick_display.*`), which runs the original `trickdisplay2` scripts. The native HUD port from the renderer repo was not brought over.

## What is here

| File | Role |
| --- | --- |
| `include/skate3/scoring.hpp`, `src/scoring.cpp` (skate3_core) | Deterministic 60 Hz Score2 `ScoreModule`. Port of the Skate 1 source and the Skate 2 retail-parity rewrite, as described in `research/SCORING_SPEC_SCORE2.md`. |
| `assets/include/skate3/assets/scoring_vault.hpp`, `assets/src/scoring_vault.cpp` | Reads `scoring2_general`, `scoring2_states` and the 314 `scoring_trick` collections from the owned `db.big`. |
| `tools/deck_viewer/scoring_retail.hpp` | Turns the vault data into `ScoringTuning` and a `TrickDatabase` (300 scorable ids, 0 missing fields). |
| `tools/deck_viewer/score_feed.hpp` | Adapter. Each game tick it maps physical state, deck kinematics and the graph skater's published `score_trick` / `score_grab` names to `FrameInput`, then to `TrickDisplayInput`. It replaces `trick_feed.hpp`'s provisional scoring (no multiplier, no repetition, line = sequence). `trick_feed.hpp` remains for display names and as a fallback when there is no `db.big`. |
| `tools/deck_viewer/main.cpp` | Loads `ScoreFeed` from `--game-big-dir`/`db.big` (default `../data/big`), ticks it once per game tick and publishes to the trick display. |
| `tests/scoring_tests.cpp`, `tests/scoring_retail_tests.cpp` | CTest `scoring_rules` and `scoring_retail_vault`. |
| `research/SCORING_SPEC_SCORE2.md`, `SCORING_RETAIL_DATA_S3.md`, `TRICKDISPLAY2_HUD.md` | Evidence: formulas, vault values and IDA addresses, and the disassembled HUD class. |

## Retail values in use (CONFIRMED from db.big)

- **Multiplier:** x1.5 at 50 points, x2 at 450, x3 at 800. Momentum meter max 801, draining at 100/s.
- **Line timer:** 50 points/s, max 400.
- **Repeat penalty:** 1, 0.5, 0.25, 0.125, 0.06125.
- **Tap, flip and spin:** tap trick x0.3, 300 points per body flip, 80° allowance on spins.
- **Takeoff and bail:** a stationary takeoff (below 4) scales air points by 0.2, and a bail zeroes the combo.
- **Base scores:** read per trick, e.g. ollie 10, kickflip 100.

The structure (the formulas) is INFERRED for Skate 3: it comes from the Skate 1 source and the Skate 2 rewrite.

## Verified in this repo

- **Build:** `work/audio-focus-build` builds `skate3_deck_viewer.exe`, `skate3_scoring_tests` and `skate3_scoring_retail_tests` (Release).
- **Tests:** CTest `scoring_rules` and `scoring_retail_vault` pass.
- **Scripted game run:**

  ```
  skate3_deck_viewer.exe private/board-v4.s3deck private/University.skate --physical-skater --menu-open 0 --hidden --advance-ticks 60 --script-input tools/deck_viewer/scripts/push_ollie_kickflip_tre180.txt --record work/scoring-shots/rec
  ```

  - The ollie banks 10 and the kickflip 100, and the multiplier goes to x1.5.
  - The 360 flip combo is 430, banked at x1.5 = 645, giving line 745.
  - The line timer expires and the multiplier returns to x1.
  - 0 validation messages.
- **HUD frames:** `work/scoring-shots/rec/frame_00320.png` shows "360 Flip" 430 with the x1.5 ring. `frame_00410.png` shows the x1.5 ring with its timer and "LINE: 745".

## Second pass (2026-11-02): everything the game can feed

- **Stance.** `TickOutput::riding_switch` is newly published from the graph packet.
  - It feeds the Score2 takeoff and landing switch/fakie scales.
  - It also drives the HUD stance label: (1,1,_,0) shows switch and (0,1,_,0) shows fakie. Those flag values are PROVISIONAL inputs chosen to produce the right label.
- **Gaps.**
  - Each tick a HOST ray finds the deck's height above the ground and that ground's physics surface type (`Triangle::surface >> 7 & 31`).
  - Surface 8 = stairs (RECOVERED from the FilteredState stairs counter); 9 = grass (INFERRED from audio material 9).
  - The drop gaps use the vault's 3 m / 6 m heights.
- **Clearing pedestrians, vehicles and skaters.**
  - `lw::System::entities_under()` reports which groups are under the deck. Its shapes are PROVISIONAL.
  - The engine applies the vault values: ped ×1.15 +200, vehicle ×1.5 +500, skater group off (`score_over_skaters` false, as in S2).
  - **Not exercised:** this data folder's living world has 0 census keys and 0 roads, so nothing spawns.
- **Handplant collector** (S2 handplant.rs; INFERRED for S3):
  - PhysicalState 600 scores the plant scorable plus `HandplantHeightScore(max height)` as id 253.
  - Its countdown fractions are 0.2/0.2 (vault).
  - The time graph in the vault is all zero.
- **States that continue the combo as air** (INFERRED): FootPlant 601, Boneless 602, BipedAir 501 and LandingOnDeck 503.
  - Walking and running off the board (500/502) end it.
  - S2's Offboard collector (hippy spin) is not ported.
- **Big-trick popups.**
  - `ScoreModule` publishes `FinishedMetrics` and `metrics_finished` events.
  - The feed compares them with the 15 `ScoreThresholdDataSet` entries (CONFIRMED values; EScoreThresholdType order from the S2 binding table, INFERRED).
  - It then shows the localized `ID_SCORETHRESHOLDTYPE_*` label (e.g. "Stair Gap 4.2 m") for 2 s via `TrickDisplay.ContextTrickDone`. Entity popups show `ID_CONTEXTENTITYGROUP_*`.
  - Big vs huge presentation is UNKNOWN. GrabTime and AirTime have no label string.
- **Tests:** retail CTests are extended with a stair gap (4 m → 100) and a handplant (base 100 + 4.5 m height 150).
- **Scripted game runs** (`work/audio-focus-build`, Release, `--hidden --advance-ticks 60 --script-input tools/deck_viewer/scripts/<s>.txt`), all exit 0 with 0 validation messages:

  | Script | Result |
  | --- | --- |
  | push_ollie_kickflip_tre180 | 10 / 100 / 645, line 745 |
  | manual_roll | 69 |
  | powerslide | 62 |
  | revert_after_180 | 190, then 30 at x1.5 |
  | hippy_jump | 60 |
  | footplant | 100 |
  | handplant | 18: the script grinds FS 50-50 → Nosegrind for ~0.3 s, both tapped ×0.3 = 6 + 12 (retail rule); it never reaches state 600 |
  | grind_ledge | grind pops 0 in this build (gameplay, not scoring) |

- **Still not wired: sketchy landings.** No sketchiness analysis is published by the graphs, so CLEAN is shown whenever a landing reward is banked.

## Adapter choices to verify (INFERRED)

- **Takeoff speed** is a damped average (0.15/tick) of the grounded horizontal deck speed. Retail uses the damped centre-of-mass velocity.
  - Using the raw deck speed on the pop tick was wrong: it dips to about 3 m/s while riding at 4.8, which turned every trick into a "stationary" ×0.2.
- **Manual** = Balance attribute (Processed2720) is non-zero. Nose is identified by scorable id 2; anything else is treated as tail.
- **Powerslide and revert direction signs** are guesses.
- **Grab** id replaces the flip id while published.
- **Body spin** = deck yaw change in the air.
- **States mapped to Other** (they end the combo): plants (600s), biped (500s), skitching and teleport. The Handplant and Offboard collectors are not ported.
- **Clean / sketchy:** clean = the landing reward was banked; sketchy is not detected.

## Next actions

1. Get a retail capture of the same line and compare the points and HUD timing.
2. Confirm the `Hash_` field roles and the HUD sender from TU3 IDA. Starting points: ScoreModule::Update 0x82DA33E0, CheckSequence 0x82DA37B0, CalculateGapScore 0x82DA88E8, TrickDisplayManager::Update 0x825E4F40.
3. Publish a landing sketchiness signal from the graphs, then set `FrameInput.landing_sketchy`.
4. Test clearances with a populated living world (census/roads data).
5. Port the Offboard collector, the hippy-flip bonus (states `Hash_1CA631042D292121` = 4) and Hall of Meat (`scoring_wipeouts`).
6. Fix the `grind_ledge` script or its gameplay, then re-check grind scoring over a long grind.

## Physics rework: scoring integration contract (2026-11-02)

Scoring is isolated from physics. `ScoreModule` (src/scoring.cpp) only consumes one `scoring::FrameInput` per 60 Hz game tick. `tools/deck_viewer/score_feed.hpp` builds that input from `TickOutput` plus `ScoreFrame`, and `ScoreFrame` is filled in one block in `main.cpp` (search `gs::ScoreFrame frame;`).

When the reworked physics lands, replace only the HOST stand-ins below. Neither the engine nor the HUD needs to change.

| FrameInput / ScoreFrame field | Retail source (Score2 reads) | Current stand-in in main.cpp / score_feed.hpp |
| --- | --- | --- |
| `state` (collector) | Filtered physics state: GROUND/AIR/GRIND/WIPEOUT/other, plus Handplant | `PhysicalStateId` category mapping. 601/602/501/503 count as air (INFERRED). |
| `takeoff_tangential_speed` | Damped COM velocity minus its up component, sampled at takeoff | PROVISIONAL damped (0.15/tick) horizontal deck speed while grounded. Replace with the real damped COM velocity. |
| `wheels_in_contact` | Collision wheel_count (Processed2556) | Already the physics `wheel_count` (`score_wheel_count`, set where Processed2556 is computed). |
| `deck_x/y/z`, `deck_speed` | Deck position and speed | `lab.body()[4..6]`, `[8..10]` |
| `player_spin_delta_deg` | Skeleton-root rotation tracker. Board spin is ignored during flips and grabs. | Graph `reckoning_heading` yaw delta while airborne. Switch to the skeleton root once the rework exposes it. |
| `body_flip` | Inverted body-flip state (air flag 377/381) | Not fed |
| `landing_sketchy`, `side_speed` | Anim analysis sketchy result, plus side speed above `MinSideSpeedForSketchyLanding` 0.5 | Motion state `...Land.Normal.Sketchy`, plus deck velocity along the deck right axis |
| `nose_manual`, `tail_manual` | Anim manual bits | Balance attribute (Processed2720) non-zero; nose from scorable id 2 |
| `powerslide`, `revert_*` | Anim powerslide and revert bits | SlideGround 101 / RevertGround 102. Direction signs are INFERRED. |
| `trick_id`, `grind_id` | Anim analysis scorable id | Graph `score_trick` / `score_grab` / `score_handplant` names mapped to vault collection ids |
| `riding_switch`, `riding_fakie` | Anim stance | Graph packet (`TickOutput::riding_switch/riding_fakie`) |
| `takeoff_n*`, `height_above_ground`, `over_grass/stairs` | Takeoff ground or grind normal; AirGroundData 82df44d8 | n = (0,1,0). A HOST debug ray gives height and the physics surface (8 stairs, 9 grass). |
| `entities_under` | Over-context entity UIDs (S2 air_lifecycle) | `lw::System::entities_under()` with PROVISIONAL shapes |
| `reset` | ScoreModule reset flag on respawn and teleport | Not fed. Wire it to the respawn/marker reset when touching that code. |

**Diagnostics.** `--score-trace FILE` writes one TSV row per scoring tick: physical state, collector, trick/grind id, manual, sketchy animation, side speed, HUD score, banked score, live score, multiplier, line, events and motion state.

**Regression after the rework:**
- Run `ctest -R scoring`.
- Run the scripted lines in the second-pass table above. The expected trick line is 10 / 100 / 645, line 745.
- Run `work/scoring-scripts/kickflip_manual.txt` (push, kickflip, land into a manual).

**Known physics-side open item (2026-11-02).** In the current physics the kickflip_manual script lands flat ("Land.Normal.Straight", 4 wheels), and the TailManual only starts ~40 ticks later. So the combo banks at landing (100) and the manual starts a new combo. This is the reported "score drops in a manual". With retail physics a held manual lands on 2 wheels, and Score2 keeps the sequence (`wheelsInContact < 3`). Re-check this first after the rework.

## Fixes after the user's play session (2026-11-02)

- **Engine bug (fixed): +12 points every tick while rolling slowly with the manual Balance attribute set.**
  - Cause: the manual scorable was started before the S1 in-state gates ran (slow and unannounced outside a sequence, the connector rule). So every rejected tick ended a fresh manual as a tap: 40 × 0.3 = 12.
  - Fix: the gates now run before `StartNewManual`, so a rejected manual never exists.
  - Test: `scoring_retail_vault` checks that a slow manual outside a combo awards nothing.
  - Found with `--score-trace` on `wipeout_bad_landing.txt`.
- **Respawn reset:** entering Teleporting 702 resets the ScoreModule (S2 PhysOut reset → `Scoring2.SetResetValues`; INFERRED).
- **Not done:** the hippy-flip bonus (states `Hash_1CA631042D292121` = 4 × BaseScore). It needs an "is hippy flipping" signal, which the published offboard attributes don't identify. Hippy-jump tricks themselves score through their scorable ids.
- **After the fix:** CTest scoring 2/2 pass. Scripts score as follows:

  | Script | Result |
  | --- | --- |
  | wipeout_bad_landing | 0; it never reaches WipeoutGround in this build |
  | manual_roll | 69 |
  | trick line | 10 / 100 / 645 |
  | revert_after_180 | 190 / 30 |

## Missions driven by scoring (2026-11-03)

- **Build:** `work/audio-focus-build` was configured with `SKATE3_BUILD_MISSIONS=OFF`, so the newest game had no mission host. It is now ON (Lua 5.1.5 from `private/third-party`).
- **Trick groups** (`Tricks.DidSpecificTrickGroup`):
  - Read at runtime from the retail vault class `challenge_trick_group` (field `Hash_033C23A65A34839D`, RefSpec[] → scoring_trick) in `assets/src/scoring_vault.cpp`. That gives 87 groups.
  - `TrickGroups` (`tools/deck_viewer/scoring_retail.hpp`) resolves membership through descendant groups; the group has to list the trick itself, a parent record does not count (RECOVERED, `cChallengeTrickGroupManager::IsTrickInGroup` 0x82D58320). Only the callout group `fingerflips` lists a parent record, and no story goal uses it.
  - Retail-test checks: kickflip ∈ fliptricks, fs_50_50 ∈ grinds, nosemanual ∈ manual_group, bs_tailslide ∈ just_slides and grinds.
- **Telemetry:** `ScoreFeed::telemetry()` → `GameplayTelemetry` → `MissionHost::step` (`viewer/examples/mission_host.hpp`). It covers:
  - in sequence; sequence completed (banked, not bailed, not teleport); wiping out; went off board;
  - a 32-entry completed-trick history (S2 cChallengeObjective `mCompletedTricks`);
  - the generic natives: Grind.*, ObjectiveAir.*, ObjectivePoints.*, ObjectiveInfo.*, Manual.*, ObjectiveLocomotion.IsOffBoard / IsOnGround, Tricks.DidSpecificTrick(ThisFrame), ObjectiveGameInfo.*.
  - Semantics come from S2 `objective_natives.rs` (INFERRED for Skate 3). New runtime API: `Frame::values / booleans / memberships`.
- **Leader module** (`missions/src/objective_runtime.cpp`):
  - AddFollowIndicator / RemoveFollowIndicator are recorded as host state (`ObjectiveRuntime::follow_indicator`). PROVISIONAL: no trail is drawn and no leader AI spawns.
  - The distance natives remain missing telemetry.
- **Completion** (INFERRED from the S2 objective-group flow): an owned objective whose original predicate returns true latches.
  - When all owned objectives have latched: `CareerProgression::complete()` → `MISSION_COMPLETE`. The career snapshot already saves to SKATER.P on change.
  - Fixed: the latch compared the objective id against `PredicateResult::objective`, which holds the objective *name*.
- **Verified:**
  - In game (`--mission-inspect ftl_univ_02 --mission-entry-input "20:up,40:accept" --script-input work/scoring-scripts/mission_tricks.txt --record DIR`): PCU Tour signup and accept work, and the owned objective evaluates without errors.
  - `skate3_mission_lab ... --mission ftl_univ_02 --trace work/scoring-scripts/pcu_tour_trace.tsv`: ftl_univ_02_0 returns true on the tick the destination volume `ftl_univ_02_spotvolume_01` is entered.
  - CTest `mission_objective_runtime`, `mission_entry_lifecycle`, `mission_career_progress_save` and `scoring_*` pass.
  - `mission_entry_authored_ui` and `mission_map_catalog` do not compile in this build folder: a pre-existing windows.h min/max clash in `viewer/src/startup_fe_sound.hpp` and `mixmap_*.hpp`.
- **Audit** (`--audit`, empty frame): 141 predicates need natives that the host now supplies in game. 56 reference trigger volumes the bundle does not attach to that mission, mostly Hall of Meat, `domination_test_01` and online variants, plus one in `tut_univ_02`. Still unported: IsLastPumpUserControlled, ObjectiveHOM, Input, Flow, IsGrindingGUID / DidSpecificGrind (grind spline GUIDs), GetGroupPointsRequirement, GetTimeToGrind, GetNumPushes, BeganTrickGroup.
- **Follow-the-leader:** completion only needs the destination volume. But the retail leader is an AI skater on recorded AI lines (local data `ResetAILinesOnBail`, HostCharacter 104), and this data folder has no AI lines (`private/livingworld` holds only region files). A retail-based AI-line producer plus a leader spawn are needed for parity.
- **Not verified:** completing a mission by actually skating there in game (only the predicate trace and the latch logic); the Get Your Trick On follow-on after completion.
- **Manifest:** `tools/installer_manifest.json` lists the `db.big` scoring classes (retail-direct) and `private/missions/<District>.s3mission` (scripted: `prepare_district.py`).
