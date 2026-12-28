# Races, teleporters and the goto (TU3)

2026-12-22. **R** = RECOVERED (address or data record), **I** = INFERRED, **HOST** = the port's own stand-in. Addresses are TU3's.
Code: `challenge/src/managers.cpp` (`Managers::update_race`: standings), `tools/deck_viewer/challenge_rider.hpp` (the opponents on their
lines, CAREER_STORY.md 55), `viewer/examples/challenge_bridge.hpp` (boards, boxes, natives). Tests: `challenge_bridge_race_*`,
`challenge_rider_rules`, `challenge_ride_race_dwtn_02`, `challenge_bridge_teleport_*`, `challenge_bridge_goto`.

## 1. The script (graph `race_shared`, all R)

initial, setup_code, nis_overview, wait_for_assetload, dynamic_character_nis, setup_challenge, setup_heat, countdown, run_heat,
end_heat, killed_it, cleanup_heat, build_results, outro_nis, cleanup_challenge, complete.

- `Include321` is false in all 13 records: there is no 3-2-1 and no false start.
- `RaceGateSkipable` is true: a missed gate costs nothing, a split may be skipped forward. Bails are only counted.
  The opponents have them too, by the rule of CONTESTS.md 3 (the roll 8246A8D4 asks for no challenge type): of the 23 to 54 landings a race
  has, most are certain; `*_races` profiles lose one in ten. Up again 3.0 s (0C7F6466F4191E92) later, less the line's time back to the
  node behind the fall. In the port's rehearsal 0 to 6 falls a race.
- The camera is the high one from the race's start to its end, whatever Camera Angle says: the `races` record's
  `4AF3B2B0313D4F2B` (eChallengeCameraOverride) is 0, everything else inherits 2 = the player's own (CameraManager 82530318 sets
  +972 when the activity runs, 825303A8 takes it back at CompleteChallenge; 8252FEB0 reads it). Port: `ChallengeBridge::high_camera`.
- A racer who reaches the last split is pinned and timed. The heat ends when the local player finishes, or at `TimeLimit`.
  Racers still on the way then get their count-up time + `Race.GetEstimatedTimeToFinish`.
- Place points come from the script; a team race is decided by the team's sum. Won = place 1 (team race: team 1) with a time;
  Killed when the time is at most `KilledItTime`, else Owned; anything else fails (Retry / Quit).
- Objectives decide a race only for `RaceType` FollowMe, which none of the 13 is. But four races have one hidden goal (setup_code
  `MakeObjectives`, on from run_heat to the finish) for its hints' sake, see "Off the course".

| Race | Killed It s | Limit s | Gates | Splits | Opponents | Team | AI path file |
|---|---|---|---|---|---|---|---|
| dwtn_01 | 90 | 180 | 13 | 1 | 1 | | 8 paths |
| dwtn_01_ol | 90 | 180 | 13 | 1 | 0 | | none (nobody needs it) |
| dwtn_02 | 65 | 180 | 13 | 13 | 5 | | 27 |
| dwtn_03 | 130 | 180 | 10 | 11 | 2 + team mate | yes | 51 |
| dwtn_03_ol | 120 | 180 | 9 | 1 | 2 + team mate | yes | none of its own: they ride dwtn_03's |
| ind_01 | 0 | 60 | 0 | 1 | 1 | | none (graph `dummy`: 3 s, Owned) |
| indu_01 | 85 | 150 | 14 | 14 | 2 + team mate | yes | 27 |
| indu_02 | 75 | 150 | 13 | 1 | 3 | | 20 |
| indu_03 | 60 | 120 | 10 | 1 | 3 | | 25 |
| univ_01 | 75 | 180 | 12 | 1 | 3 | | 12 |
| univ_02 | 75 | 180 | 11 | 11 | 3 + 2 team mates | yes | 17 |
| univ_03 | 90 | 180 | 16 | 16 | 2 + team mate | yes | 16 |
| univ_04 | 100 | 210 | 16 | 16 | 5 | | 17 |

One heat and one leg each. dwtn_03 and ind_01 carry DebugOnly = true (what reads it was not looked for). Every race has a start
locator with six places, and every opponent's record names a character recipe that is in the user's data.

race_dwtn_01_ol never ended in the headless sweep because the sweep looked for boxes ending in `_ol`; its only split is
`race_dwtn_01_spotvolume_FINISH`. The game's rules were right. Party Play has no race among its four events (PARTY_PLAY.md 1).

**Off the course** (R; `Objectives` of `race_univ_04`, `race_dwtn_02`, `race_indu_01`, `race_indu_03`; the volumes' ids stand as decimal
text in the hints' scripts, so a search for the bytes finds nobody who names them). A hint that comes true plays event 8
TeleportLocalPlayer (PRESENTATION_DIRECTOR.md): 0.5 s of black and the player stands at its place; the race and its clock go on. Gates 1 to 3 of
indu_01 are `..._spotvolume_05` to `07`.

| Race | Where | When | Back at |
|---|---|---|---|
| univ_04 | `race_univ_04_reset_01_vol` (the big gap) | been in it, no line landed since, up again after a bail; once | `race_univ_04_reset_01_locators` |
| dwtn_02 | `race_dwtn_02_bail_gap_1 / _2_volume_1` | bails into it and is up again; once each | `..._respawn_1` |
| indu_01 | `..._barriervolume_01` before gate 1, `04` always | been in it and touches the ground, is off the board or up again | `..._spawnloc_01`, `04` |
| indu_01 | `..._barriervolume_02` between gates 1 and 2 | been in it and is off the board or up again | `..._spawnloc_02` |
| indu_01 | `..._barriervolume_03` after gate 1 | as 01 | `..._spawnloc_02` before gate 2, `03` between gates 2 and 3 |
| indu_01 | `..._barriervolume_08`, `09` | been in it, has not ridden outside since, up again after a bail | `..._spawnloc_08`, `09` |
| indu_03 | `..._barriervolume_05`, `..._pedkiller_04` | bails into it and is up again; once | `..._spawnloc_05` |
| indu_03 | `..._barriervolume_06` | as 08 of indu_01; "Fell of the path, resetting on path" for 2 s | `..._spawnloc_06` |

indu_01 also shows a tip for 10 s, 300 evaluations into the race: RB to hit other riders. Its goal is complete, and the hints end, at
`race_indu_01_spotvolume_08`; the goals of the other three never complete (indu_03's is a copy that asks for that same volume of indu_01).
Port: the catalogue gives a race the group (`Mission::graph_group`); check: the BACK ON THE COURSE row of
`skate3_challenge_bridge_check --props`.

## 2. The race manager (cChallengeRaceManager, all R)

- StartRace 0x8255FDF0, legs 0x82560BC8: a leg's points are the start location and the centre of each `SplitTimeTriggers` box. The
  gates are not used for the standings.
- Remaining distance 0x82560790 / 0x82560A88 / 0x825608B8: along the segment to the next split (a racer already past its plane is
  measured to the one after), then straight from split to split, then the later legs.
- Tick 0x82560170: estimated time = remaining x 1/9 s (0x822F9118, 9 m/s). Order 0x8255FB38: finished first in the order they came,
  then the estimate, disconnected last. Gap = estimate - the leader's, + (own timer - the leader's finish time) after they finish.
- Racer record: +4 estimate, +8 gap, +12 finish time, +16 rank, +20 timer, +24 leg, +28 last split, +32 team - 1 (AddPlayerToRace's
  third argument), +36 finished, +37 disconnected, +38 counts for the Killed It box.
- HUD 0x82560468: the board every 30 ticks (finish time or gap); the Killed It box every tick (time left; states: 3 in time, 4 over,
  1 under 10 s, 0x821963E4); team races a second box with the team's rank. Texts 0x8265E158 / 0x8265DDF8, data 0x8265D420.
- Time-out: the AI's countdown (180 s) expires an update before the player's (150 + 30 s pair; 0x82D57960 posts through the queue,
  0x82B938D8), so the results list the player first with time -2; the heat still counts as lost. (**I** for TU3's screen.)

## 3. The opponents' lines (cAIPathController, all R unless marked)

- Paths: `content/aipaths/AIPATH_Challenge_ch_<id>.rx2` in miscload.big; branch tables at path +56 / +60.
- AdvanceAndBranch 0x8246D3C0. At a branch node 0x8246BEE0: stay, or a destination that the challenge's filter (0x82458860) and the
  skater mask (0x82456970) allow; join at the nearest of the four nodes that end at the destination's (0x82455BB0).
- FindNewPath 0x8246C7F8 at the start and at a path's end: heads within 4 m (16 at most), else the nearest head (0x82458968 mode 1);
  a racer outside the corridor is put on it (0x82468DD8, 0x8246FE38).
- PickBestPath 0x8246C1C8, cost 0x8246C230: 10 per degree off the heading (over 50 degrees, or beside an air or trick node: refused)
  - rand x 400 + 1024 per other racer within 5 nodes (0x82456A38) + 30 per metre to the player, 1500 at most (0x8246C5D8).
- FilterPaths 0x8284A4C8; the records' `tRoundPaths` filter only indu_01 and univ_01, and there they name every path.
- Before, riders followed chains joined only head to end: in dwtn_03, univ_01 and univ_03 no chain from the grid reached the finish. The port
  now chooses at every branch and every path end as above, and off a line that ends far from the next one it goes on foot
  (CAREER_STORY.md 55). Opponents' times by the lines alone: dwtn_01 85-86, dwtn_02 56-84, dwtn_03 110-132, indu_01 73-77, indu_02 66-76,
  indu_03 54-58, univ_01 68-78, univ_02 66-72, univ_03 87-96, univ_04 93-100 s; the rubber band (section 55) comes on top.

Not decoded: the +872 mode.

## 4. Teleporters, goto, unlock (graphs `teleport`, `goto`; R)

- `teleport` (20 challenges) never completes: it rests in wait_for_teleport_volume. Inside `TeleporterTrigger` D-pad Up sends
  cMsgTeleporterSignUp (0x826660F0); with one exit Popup.ShowYesNoPopup(Title, ID_PAUSEMENU_CONFIRM) (0x828556D8), No first; cMsgHUDYes
  calls Teleport.ToWorldFileLocation (0x82D5C8F0), then it waits again. All 20 have exactly one exit. The viewer does the walk-in,
  the question and the travel itself (mission_host.hpp, main.cpp) and does not run the graph: HOST.
- `goto` (goto_ind_01) rests in wait_for_location. Entering `OTSTriggerBoundary` asks IsChallengeAboutToStartDuringLoad (0x82840318,
  the flag at 0x830B7C29) and IsSigningup (0x828403C0), plays its presentation and completes as Owned. The first native was not
  bound, so nothing happened. The host still has no walk-up start for it (CAREER_CHAIN.md): started directly only.
- `unlock_ind_01` has no graph state: "(no state)" is normal.
