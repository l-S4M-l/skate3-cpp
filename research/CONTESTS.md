# Contests: rounds, points, places, props (2026-12-22)

Families `street`, `vert`, `contests`, `demos` and the DLC contests; graph `contest_shared` (decompiled from the user's db.big; every rule
of section 1 is that script and runs in the port as retail wrote it). Addresses are TU3's. R = RECOVERED, I = INFERRED, P = PROVISIONAL.
The code: `tools/deck_viewer/contest_ai.hpp` (the contestants' rides and points), `viewer/examples/challenge_bridge.hpp` ("contests" blocks),
`tools/deck_viewer/world_dmos.hpp` (`run_operation`). Run a contest headless with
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
output. `SetScoreBiasMultiplier` 8284A658 (row +96 -> ExternalInput +0xAE0 -> 82DAC678) scales it. So a contestant's points are what his own
tricks score. The port rode him along a recorded line already; now the SAME line goes through the port's ScoreModule.

What he rides (R unless marked):
* `AI.FilterPaths` 8284A4C8: the round's `Paths` (200 names, 824570F0; `ch_<type>_<world>_<nn>_<name>_<serial>` = the path id).
* FindNewPath 8246C7F8: unlocked paths whose first node is within 4 m (82458968), else the nearest head; at most 16.
* PickBestPath 8246C1C8, the lowest cost of 8246C230: angle to the next node in rad x 572.958 (over 50 degrees refused, 822F91B0) +
  rand x 400 + 1024 per other skater within 5 nodes + 1000 when the path's flags 0..2 are all set. Refused in the air or at an event
  (8246C4F8). At every node with branches CheckForBranch 8246BEE0 asks the same function.
* He bails: at the end of an air, once, for its last flip / finger flip / grab (8246A8D4 -> 82460460): rand x 100 >
  pct[difficulty] x factor^(180s turned) from his `ai_skater_profiles` record (class E9407D230E506420, reached by field 1540C7101EAEF5A6 of
  his `ai_characters` record; the trick's difficulty is `scoring_trick` +0x74). The open sequence and that air's reward are lost.
* He gets up at respawn_node 824553D8 after clamp(2.0 s + the line's time to it, 1.5, 7.9) (8246EF78 / 8246EE30 / 8246EA90), or at his
  start slot when the round asked for it (`AI.SetAIRespawnBehaviour`).

I, not proven: TU3's contestant is a physical skater steered along that line. The port feeds the scorer from the recorded nodes, so these
are missing: falls his physics makes, the clean / sketchy landing scale, gap points, whether he rides fakie. The size is right: over all contests the 60 s totals lie on
the scale of the authored solo ranges (table below); a real capture of a round's standings would settle it.

| round | contestants' totals | authored solo range |
|---|---|---|
| street_univ_01 R1 | 2.3 - 7.0k | 2 - 3.5k |
| vert_univ_01 R1 | 4.7 - 9.3k | 4 - 6k |
| vert_skp5_01 R1 | 14 - 23k | 12.5 - 17k |
| vert_dwmc_01 R3 | 11 - 31k | 18 - 24k |
| vert_indu_01 R2 | 3.5 - 4.6k | 5.5 - 7.5k |

(Prototype, before the spot-volume rule.)

The old model (a draw from the ranges) stays for the rounds without a usable line: `street_dwtn_04`, `street_dwgh_01`, `vert_dwgh_01`, `vert_ind_01`
(no path file), `vert_dwtn_03` round 3 (its names are not in the file). Unknown: `tRoundPaths` +804 (params +60); the round
`vert_univ_04` names no paths, all of the file's are used (I); a teammate's own bail profile (the default one is used).
Shortcut: a contestant the script repositions in mid-round is planned again alone, so the others do not keep off his new line.

## 4. Props

* A round's own props (`street_*_props_rN`) are challenge hulls: `RequiredChallengeHulls` -> LoadAdditional / UnloadAdditionalChallengeHull ->
  `take_hull_requests`. That was done already.
* `DMO.RunDMOOperations` is about the OPEN WORLD's props in the way: MISSION_DMOS.md section 9.

## 5. Not acted on, nothing to see

`SequenceConnector.SetContestRound` 82856CF8 rebuilds the round's spot list and resets those volumes at set-up; `run_round` resets them itself.
