# Contests: rounds, points, places, props (2026-12-22)

Families `street`, `vert`, `contests`, `demos` and the DLC contests; graph `contest_shared` (decompiled from the user's db.big; every rule
of section 1 is that script and runs in the port as retail wrote it). Addresses are TU3's. R = RECOVERED, I = INFERRED, P = PROVISIONAL.
The code: `tools/deck_viewer/challenge_rider.hpp` (the contestants on their lines, CAREER_STORY.md 55), `tools/deck_viewer/contest_ai.hpp` (their
tricks, falls and points), `viewer/examples/challenge_bridge.hpp` (`judge_rider`, "contests" blocks). Run a contest headless with
`skate3_challenge_bridge_check <DATA> street_univ_01 --contest 5000 --frames 60000`.

## 1. The rules (R, script)

* **Who**: `Competitors` + the player. With `Teams` the count doubles: the first half is the player's team. A demo has the player alone
  against `DemoTargetScore`.
* **Rounds**: `ContestRounds`, each with `RunType` (0 none = everybody at once, a jam; 1 SoloRun; 2 SoloRunCycle; 3 TimedRunSingle;
  4 TimedRunMulti), `ContestVariant` (0 sequence, 1 grab, 2 grind, 7 grind length, 9 air distance, 11 air height, 15 air only are the
  ones in the data), `RoundTime`, `CumulativeScoring`, `CumulativeMinScore`, `AIScoreAdjustment`, `SpotVolumes`, `Paths`.
* **A sequence counts** (`cMsgSequenceComplete`) unless it was wiped out or a session marker was used in it. Points = the sequence's
  score, 0 when he is outside `RoundBoundary`, when the round has spot volumes and he touched none, or when the variant's trick type
  is not in it. An AI's points are multiplied by `AIScoreAdjustment`.
  Not cumulative: the best one stays. Cumulative: added when at least `CumulativeMinScore`.
* **Metric rounds**: air height / distance from `cMsgAirCompleted` with `Wipedout` 0; grind length from `cMsgGrindCompleted`.
* **Manuals connect tricks only inside a spot volume** (`SetManualsAreConnectors` false for all at set-up, true on enter, false on exit).
* **Air only / grind only**: `DisableAllTrickTypes` 82844490 + `EnableTrickType` 828444E8 clear and set the 14-byte table (manager +416,
  +12) that 8275F5F0 copies into EVERY skater's scorer input; `ResetTrickTypeScoring` 82844558 sets all, as the end of the challenge does (82D5B5C8). The port ignored these three;
  now they reach the player's and the contestants' scorer (`street_dwtn_01` round 2 is the air-only round).
* **The clock**: at 0 the round ends at once, an open sequence is lost. `TimedRunSingle`: running out of time sets the round's score to 0
  (reach `PathEndVolume` first). **A bail**: that sequence gives nothing, the round goes on.
* **Solo rounds**: the script draws each AI's score with `Random.GetRandomNumberRange(SoloRunAIScoreMin, SoloRunAIScoreMax)`; the player
  has `SoloRunNum` runs, the best counts. No AI trick is scored there, in retail either.
* **Places**: sorted by round score; N competitors give the first N-1 points and so on, equal scores get equal points. Elimination
  contests take the lowest out instead. Teams: the round's better team gets 1.
* **Won**: demo: round score >= target. Elimination: still in. Teams: more round wins than the other (a tie is a loss). Else: the
  player's total equals the best total (a tie for first is a win). The script ends a contest only as **Owned** or **Abandoned**: there is
  no Killed contest (the data has no Killed target for one either, CAREER_STORY.md).

## 2. What the scorer hands over (R)

| message / native | Scoring2 / PhysOut | port |
|---|---|---|
| cMsgSequenceComplete SequenceScore, Wipedout | +108, 82DF0878 | score_feed / contest_ai |
| Trick.GetNumTrickType 8283C938 | +5750 + type; EndSequence 82DA65E8 copies the counts EndTrickGeneric 82DA6198 made | contestants here; the player: career-points track |
| cMsgAirCompleted Wipedout | +9862 == 0 | `air_wiped` (was always 0: an air whose reward a bail took still counted in an air round) |
| GetCompletedAirHeight 8283D048 | +9812 (collector +796, take-off to peak) | was right |
| GetCompletedAirHorizontalDistance 8283D2D8 | +9804 (collector +792) | `air_distance` (was the host's own measure between ground ticks) |

## 3. The contestants' points

R: there is no AI branch in the scoring. 82DF18B0 walks every actor, GenerateScoringMessages 82DF0878 posts the messages from his own Scoring2
output. `SetScoreBiasMultiplier` 8284A658 (row +96 -> ExternalInput +0xAE0 -> 82DAC678) scales it. So a contestant's points are what the
contestant's own tricks score. The port scores the skater that is seen: every node its rider comes to (`living_world_system.hpp` `rider_judge`)
goes through a ScoreModule of its own (`contest_ai::Contestant`, 60 Hz).

What a contestant rides (R unless marked):
* `AI.FilterPaths` 8284A4C8: the round's `Paths` (200 names, 824570F0; `ch_<type>_<world>_<nn>_<name>_<serial>` = the path id).
* FindNewPath 8246C7F8: unlocked paths whose first node is within 4 m (82458968), else the nearest head; at most 16.
* PickBestPath 8246C1C8, the lowest cost of 8246C230: angle to the next node in rad x 572.958 (over 50 degrees refused, 822F91B0) +
  rand x 400 + 1024 per other skater within 5 nodes + 1000 when the path's flags 0..2 are all set. Refused in the air or at an event
  (8246C4F8). At every node with branches CheckForBranch 8246BEE0 asks the same function.
* A bail: at the end of an air, once, for its last flip / finger flip / grab (8246A8D4 -> 82460460): rand x 100 >
  pct[difficulty] x factor^(180s turned) from the `ai_skater_profiles` record (class E9407D230E506420, reached by field 1540C7101EAEF5A6 of
  the `ai_characters` record; the trick's difficulty is `scoring_trick` +0x74). The open sequence and that air's reward are lost.
  In the port the skater then steps off, runs its speed out along the line and stands (HOST: TU3's tumbles, its own physics).
* Up again at respawn_node 824553D8 after clamp(2.0 s + the line's time to it, 1.5, 7.9) (8246EF78 / 8246EE30 / 8246EA90), or at the
  start slot when the round asked for it (`AI.SetAIRespawnBehaviour`).

I, not proven: TU3's contestant is a physical skater steered along that line. The port feeds the scorer from the recorded nodes, so these
are missing: falls its physics makes, the clean / sketchy landing scale, gap points, whether it rides fakie. The size is right: over all contests the 60 s totals lie on
the scale of the authored solo ranges (table below, made with lines planned for a whole round at its start: the same rules); a real capture of
a round's standings would settle it.

| round | contestants' totals in the headless run | authored solo range of the same contest |
|---|---|---|
| street_univ_01 R2 | 6.9 - 9.6k | 2 - 3.5k (R1) |
| vert_univ_01 R2 | 6.3 - 12.1k | 4 - 6k (R1) |
| vert_skp5_01 R2 | 17.6 - 22.5k | 12.5 - 17k (R1) |
| vert_mmcp_01 R2 | 14.5 - 21.1k | (R1 is one best grind) |
| street_dwtn_01 R1 / R2 / R3 | 5.0 - 9.0k / 1.3 - 1.8k (one air) / 4.9 - 12.5k | none |
| vert_dwtn_01 R1 (grind metres, team) | 9.0 against 5.6 + the player's | none |

The old model (a draw from the ranges) stays for a contestant without a rider: the rounds without a usable line (`street_dwtn_04`,
`street_dwgh_01`, `vert_dwgh_01`, `vert_ind_01`: no path file; `vert_dwtn_03` round 3: its names are not in the file) and the headless tools without
`--ride` / `--contest`. Unknown: the round `vert_univ_04` names no paths, all of the file's are used (I); a teammate's own bail profile (the default one
is used). The recorded tricks are scored also in a round whose skaters swap theirs (`tRoundPaths` +804, HOST).

## 4. Props

* A round's own props (`street_*_props_rN`) are challenge hulls: `RequiredChallengeHulls` -> LoadAdditional / UnloadAdditionalChallengeHull ->
  `take_hull_requests`. That was done already.
* `DMO.RunDMOOperations` is about the OPEN WORLD's props in the way: MISSION_DMOS.md section 9 (`take_prop_operations`).

## 5. Not acted on, nothing to see

`SequenceConnector.SetContestRound` 82856CF8 rebuilds the round's spot list and resets those volumes at set-up; `run_round` resets them itself.

## 6. Found on the way and fixed

* **`street_dwtn_01` (a story contest) could not be won**: no volume, no start slot, so no sequence counted and nobody rode. The game's data
  spells its mission group `street_dtwn_01`, its Location says `street_dwtn_01_challengeLocator_02`; only its RequiredChallengeHulls field
  (0x876BF0819AA58858) names the group that exists. The catalogue now falls back to it (R, data).
* **Rounds after a round of several solo runs**: the bridge counted `run_round` entries, so round 2 of `vert_mmcp_01` was taken for round 4:
  no contestant scored in it. The number now comes from `SequenceConnector.SetContestRound`, which the script calls at each set-up.
* **Grind length**: a recorded grind ends at its end event too, not only at the next air (66 m -> 9 m for the AI team of `vert_dwtn_01`).
* `RoundTime` is a 16-bit value (`vert_ind_01`: 15 s).

## 7. Headless results (2026-12-22)

`--contest 60000` wins all 29 contests of the graph but `vert_univ_04`, which needs `--goto 3000:spotvolume_010` (its path end), and `--contest 100`
loses all but `street_univ_03` and `vert_univ_03`: those two have no competitors in the data and are never activated by the career.
`vert_mmcp_01 --contest 1760` is second, then first, ties at 9 points and wins. Seven of these runs are ctests (`challenge_bridge_*_won / _lost / _tie`).
