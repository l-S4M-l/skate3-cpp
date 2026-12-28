# TU3's challenge objective engine

How the goals of a challenge are evaluated, read from TU3 (`cChallengeObjectivesManager`, `cChallengeObjectiveGroup`,
`cChallengeObjective`, 0x82C6A9E0-0x82C76D58) on 2026-12-22. The port's copy is `missions/src/objective_runtime.cpp`
(`ObjectiveRuntime`); `viewer/examples/mission_host.hpp` fills its `Frame` from the game's telemetry and
`challenge/src/managers.cpp` gives the state graphs their `Objectives.*` natives.

Everything is RECOVERED unless marked INFERRED (read from the data or the use, not from the code), PROVISIONAL or HOST.

## Objects

* A challenge's graph makes one group per list with `Objectives.MakeObjectivesFromGroup(player, index, attribute, type, _, hints)`
  (`ObjectivesOwned`, `ObjectivesKilledIt`) or `Objectives.MakeObjectives(player, attribute)` (`Objectives`; tutorials, Own the Lot
  activities, 1-Up). Group constructor 0x82C6CD28: evaluation on (+68), the hint flag at +537, +536 set when the challenge's
  `ChallengeType` is 31 (the story's Hall of Meat).
* Objective status: Disabled 1, Enabled 2, Active 4, Complete 8, Failed 16.
* A group with a `PointRequirement` above 0 gets one more objective at the end, the record `global_points_objective` (0x82C6D4D8):
  complete when the group's accumulated points reach the requirement.
* `ObjectiveFlow` (`challenge_global_data`, `{type, count}`, default `{0, 1}`): 0 every objective is live, 2 the first `count`
  non-points objectives that are not complete, 1 the first `count` that activate and the rest go back to Disabled. The points
  objective is activated last in every flow (0x82C6D168). Only team films and Skate School lessons author it.

## What an objective record holds (`challenge_objective`)

| field | meaning |
|---|---|
| `E13D9C326E4D98D5` | the script (`return true` = complete) and its text id (slot 12) |
| `D4965ED3BD43EC44` | ObjectiveTriggers: 14 bools, see below |
| `D7332063BE5CC0EB` | ActivationMode: 0 Global (Active at once), 1 ChallengeStart (Enabled until `Objectives.ActivateChallengeStartObjectives`), 2 / 3 ScoringBoundary (no record uses them), 4 Wipeout, 5 SequenceBegin |
| `41CBF3F0889DE6B3` | PointsValid: does a landed (or running) score count for the group |
| `40D40861DD9A6CC6` | failures: inline scripts |
| `B69AF085F7A6D275` | failures that are records of class `challenge_failure_objective` with presentation events of their own |
| `ECAEB8E619A68AF3` | hints: records of the same class |
| `E73C9CF0F75A6FCD`, `D404BA3319E2C389`, `607EC72F932997C1` | presentation events of the activation, the completion, the failure |
| `BC7D59ECBB20868D` | master: completing it completes the whole group |
| `E0B77CDE569C8C0B` | RequiresHighlight |
| `B053106604767956` | hints and failures run before the completion script |
| `2B245EC6D20A64AA` | Int16 above 1: the row shows "n/N" instead of a checkbox |
| `014F34B886D669A4` | DisplayInHUD |

Trigger bits: 0 WipedOut, 1 SequenceComplete, 2 TriggerEnter, 3 ChallengeComplete, 4 GroupObjectiveComplete, 5 SessionMarkerSet,
6 BrakedOrPushed, 7 SkaterStateChange, 8 ManualPumped, 9 AirComplete, 10 GrindComplete, 11 FailObjectiveOnBoundaryExit,
12 ContinuousStandard, 13 ContinuousWipeout.

**An Active objective's scripts run only when an event matches one of its own triggers.** 311 story goals have SequenceComplete
only (with mode 5): they are looked at once, when the line lands. Polling them every tick completes some too early and never
completes the ones that look at the landed line.

## One pass (`EvaluateCompletionObjetive` 0x82C6E4B0)

1. The list of newly completed objectives is emptied. Every objective in authored order that is Active *at that moment* and matches the
   trigger runs `DoFullCompletionTest` 0x82C752A8: completion, then hints, then failures; with `hints_first` hints and
   failures come first and a failure stops the completion.
2. Complete: a master completes every other objective first (without messages). Then `cMsgObjectiveComplete`.
   Failure: only `cMsgObjectiveFailed` {objective, failure index}; **the status stays Active**, the graph decides.
3. Something completed: all complete -> `cMsgAllObjectiveComplete`; then the flow activates the next ones.
4. Points objective present but not complete, every other complete, in the GroupObjectiveComplete pass, nothing new:
   `cMsgDidNotGetEnoughPoints`.

Hints (0x82C755B8) run only for the local player and only when the group was made with the hint flag (the graphs make it on for the
first try and off on a replay). The first hint that returns true starts its presentation. Failures with events run before plain
ones (0x82C75490); the failure index counts within the kind that fired.

`ExecuteScript` 0x82C75EC8: a script that does not compile, that fails, or that returns something else than a boolean counts as its
handler's ValueOnError: **true for the completion script**, false for PointsValid, hints and failures. Retail depends on it:
`otl_univ_03_trick_02_5` ("Grind the Outside Moon") tests a variable nothing ever sets, returns nil and completes that way;
`otl_indu_03_list_02_6` the same; `otl_dwmc_01_trick_01_6` completes at its first look.
In the port a script that asks for something the port cannot answer gives *no* value: the goal stays open and the gap is logged.

The Lua state has the standard base, table, string and math libraries. `vars` is one table per objective and lives in the
registry; a reset throws it away, also when the running script itself asks for the reset (`otl_dwtn_03_tag_03_0` relies on it).

## The events of a tick

Order in which the skater's messages are sent (0x82DF0878): pushes, auto pump, grind completed, air completed, manual / powerslide
completed, trick begun, trick complete, sequence begin, sequence complete, points awarded, bones broken, wipeout tweak,
**wipeout over**, line timer, **wipeout**, on / off board, manual pump, teleport complete.

* **Sequence begin** 0x82C6DA68: mode-5 objectives go Enabled -> Active, their volume list starts with the volumes the skater is in; every
  objective's in-sequence grind values start over.
* **Sequence complete** 0x82C6DB50, only when landed and no session marker was used: the in-sequence grind total and the score are kept; the
  SequenceComplete pass; PointsValid with the line's score; the GroupObjectiveComplete pass if something completed. Always (a bail
  too): mode-5 objectives forget their tricks and go back to Enabled.
* **Points awarded** 0x82C71ED8, every tick in which the line's score grew: PointsValid with the growth (so a `return true` objective
  counts points as they grow and once more at the landing; retail does that).
* **Points counted** 0x82C6F2B8, all three ways (line, growth, bail): `cMsgObjectivePointsAdded` {ObjectiveGroup, ObjectiveIndex, the points} for every
  objective that counted more than 0. Only the Hall of Meat's graph listens (`hom_challenge/run_challenge`): that is how its score box counts.
* **Tricks** 0x82C74A20, **air** 0x82C74738, **grinds** 0x82C74528, **volumes** 0x82C74290: recorded on Active objectives only (32 tricks, 32 volumes,
  6 grind splines), then their own pass. Air data: height, spin (half turns x 180), body flips.
* **Wipeout** 0x82C71BD8: mode-4 objectives go Active. **While the bail is scored** ContinuousWipeout passes run, for ChallengeType 31 only.
* **Wipeout over** 0x82C71D20: PointsValid with the bail's score, the WipedOut pass, then mode-4 objectives back to Enabled. In the four
  challenges with field `59F6A63F5900A8C9` the running objectives then forget everything they saw.
* A scored bail (0x82DAE4F0) is physical state 4 without a teleport request or a respawn countdown; the end of that for any
  reason is "wipeout over". It does not depend on the skeleton's own "over" flag (`Wipeout.IsWipeoutOver`), and bone damage counts on
  every one of those ticks.
* **Session marker used / set** 0x82C722A0 / 0x82C6EE98: flags for one tick and a SessionMarkerSet pass; with field `A2A0A85FD02759BF` using
  it makes the running objectives forget what they saw.
* **Every tick** 0x82C6F998: the ContinuousStandard pass.

A group whose evaluation is off (`Objectives.SetEvaluationStatus(group, false)`) sees none of this. The graphs switch it off until the
countdown ends and while the skater is put back.

## Unique tricks (team films)

`challenge_local_data` field `70DB0D8920D16EFE` names a trick group (`film_dwtn_03` fliptricks, `film_indu_03` and `film_univ_01` grinds). At
each landing the first trick of the line in that group that the film has not counted yet becomes pending;
`Objectives.AddLastUniqueTrickToList` adds it (32 at most).

While such a film runs the graph shows S.K.A.T.E.'s column at the left edge (component ABDHUD, movie `hud2/hudabd`) with its list alone,
moved up ("Already been done:"): `ABDHUDRefreshFilmTrickList` 0x82852730 puts the first five of the group's counted tricks there at
every completed goal, a bail, the session marker and a restart empty it. Meanwhile the trick display's lines for big tricks and for
things jumped over are off (`HUD2.ShowTrickDisplayContext(false)` 0x82852A20: byte +140 of its HUD instance, asked by 0x82773418 and
0x82773548).

## The objective card (HUD filler 0x82664CC8, `HudObjectiveScreen`)

**Which goals** (`cChallengeObjectiveGroup::GetDisplayedObjectives` 0x82C6D5E8 = `ObjectiveRuntime::shown_goals`). RECOVERED. Three fields of the challenge's
local data go into its goal groups (MakeObjectives 0x82C60700, MakeSpecificObjectives 0x82C60B18), the first two as bits of eObjectiveStatus (disabled 1,
enabled 2, active 4, complete 8, failed 16; no value = all):

| key | field | meaning |
|---|---|---|
| 2837E2DD59106C10 | ObjectiveStatusShownOnHUD (0x82C5FDE0) | goals with such a status stay on the card |
| 291D6D1B65AEFFD2 | ObjectiveNotificationShownOnHUD (0x82C5FD60) | a goal that has just changed to such a status is news: shown for 60 updates (+1276 `mNotifyWindow`) |
| E82A28BE11734CFA | Bool | false: while there is news, the enabled and active goals are not shown |

In authored order, at the most four; never one with `DisplayInHUD` false nor the points objective. The pause menu's objectives page (0x825BF358) uses the same
rule without a limit. The window opens at every change of a status (0x82C73FC8, also those by a reset and by the flow) and runs down once per update, whether the
goals are evaluated or not (0x82C75D30).

| status, news | challenges |
|---|---|
| 30, 30 | films, photos, follow challenges: a step that is not due is not shown |
| 22, 30 | the Halls of Meat, film_indu_02: a goal that is done leaves a second later |
| 6, 8 | Own the Lot's trick lists (8 to 10 tricks): the same, and the next trick moves up |
| 30, 0 | Own the Spot |
| 14, 14 (or 14, 15; 6, 14), Bool false | the Skate School and park lessons: what was done is shown alone for a second, then the next step |
| all, 0 | everything else |

**When** it is up: while the graph has it switched on (`HUD2.Show(group, ObjectiveHUD, on)`): from `countdown` on in films, photos, follow challenges; from
`challenge_running` in lessons; from the HUD's loading in a Hall of Meat; from `display_hud` in an Own the Spot, not while the player is away from the spot;
from `setup_challenge` in Own the Lot's games; in contests only in the demos (their own list `Objectives`: "Stoke the crowd"); never in a 1-Up, nor in a race
(only in one of the kind FollowMe, and no record is). It is on screen over the park editor too (CAREER_STORY.md 51).

**The rows.** Per row: `#n/N` for a fraction row
(`ObjectiveGameInfo.SetFractionValue` over the authored Int16; a step of exactly one plays the menu sound 0x1B560B43), the
state (Disabled 4, Enabled 2, Active 3, Complete 1, Failed 0). A row whose state is not the one it showed last gets movie state `4 + row` (animation and
sound), then the movie gets 3 (every row's text), or 100 (every row from the start, silent) when the group's byte +538 is set: by a reset, and when a goal's
window has run out. OnShow (0x82664C70) adds state 1, the intro; OnHide (0x82666FF0), or no goal left to show, state 2, the outro.
`Mission.IsInSkateParkTutorial` (0x825C0550; the card stands 56 units higher) = the running challenge has `EnableObjectDropper`.
The strip with the kind of lot game (`HUD2.SetupObjectiveHUDData`'s 4th argument) is only asked for with more than one skater: never offline.

## Guide lines (`VisualIndicators` of a goal)

`SetObjectiveStatus` 0x82C73FC8 puts a goal's lines up when it becomes Enabled or Active and takes them away in every other state. A goal has
lines at all only when its group was made with them: argument 5 of `MakeObjectivesFromGroup` (0x82C60CC0 -> `AddObjective` 0x82C6D070 ->
byte +3977 of the goal), true by default; every other native passes true. `objectives_shared`, `photo_skate2` and `hom_challenge` pass false
for the group that is not on the card (the Kill It goals of a first play, the Own It goals when it is played again to kill it: 43 challenges
have lines in both). So a film or a lesson with steps (`ObjectiveFlow`) shows the lines of the step that is due, not of all of them. The
challenge's hulls are always loaded by then (`IsChallengeAcceptOperationDone` 0x82DD5920). `VisualIndicatorMode` Manual (dominations alone)
leaves them to the graph: it adds each one itself (`AddIndicator`) and calls `VisualIndicators.SetObjectiveVisualIndicator` 0x82D508B0 only with
false, at its end. The catalogue lists no lines for these goals. How a marker looks and where it stands: CAREER_STORY.md section 76.

## Volumes

`ObjectiveTrigger.IsInVolume(id, label)` looks at the id alone. An id without a trigger record is a volume nobody is ever in
(`ftl_indu_02`, `tut_sksc_02` name some). The authored bounds of a trigger are the original axis-aligned shape's; 16 records store a box that was
fitted to it, turned a little and larger, with the same centre. What is tested is the stored box (the trigger's own collision model, 82DD8498),
after a look at whether the authored bounds are near enough (the tree of volumes, 82DD90E0).

**The skater in a volume** (RECOVERED; `cTriggerVolumeMessageGroup::Update` 82DD70E8, each tick, for the player and every AI skater): not a point
but a cylinder, `TriggerVolumeUtils::GenerateTesterVolume` 82DD80B8, of 0.34 m radius. Its axis is the line from the feet through the centre
of mass, so it lies down with a fallen skater; it begins 2 cm under the feet and is as long as the feet are away from the neck, plus 10 cm. The
three points are the actor's: `GetBasePosition` 82594618 (the skeleton's root, Skeleton+416; in the physical state 300, a fall, the middle between
the toes), `GetTopPosition` 82594720 (Neck1), `GetCentreOfMass` 82594770. Nothing is tested while the skater teleports, and nothing is swept: at
0.68 m across the body cannot step over a volume in a tick. What was not in the last tick's list and is in this one's is posted as
`cMsgTriggerEnterCollision`, the other way round as `cMsgTriggerExitCollision`, each twice (the volume's global and its local id). The goals'
`ObjectiveTrigger.*`, the graphs' handlers, the discovery of an Own the Spot (8255BD38) and the walk-in teleporters all live on these messages.
In the port `missions::Body` and `Volume::overlaps`; HOST: the riders and the headless checks stand upright, and the graphs' own test also looks at
the way since the last frame (a slow frame's ticks all find the skater at its end). Until 2026-12-26 the port used an upright capsule that
reached 0.8 m under the deck and 1.8 m over it: a volume counted while the skater was still flying over it.
Signing up asks a plain box instead: `GenerateTesterBBox` 82DD7F68, 0.29 m to each side and 1.74 m up from the feet.

## Props under the skater

`DMOs.IsOnDMO(type)` / `IsOverDMO(type)` (82C64DD8 / 82C64EB8, `MissionHost::at_prop`): a prop with that `EEntityType` in the scoring context's list, while the
skater is not in the air / is in the air. The list (CollectNearbyEntitiesForScoring 82761460, AddDMOContextData 82DA6F58) holds the prop being
ground and every prop under the skater: the line from the hips (with a hit below them, neither on the ground nor grinding) or else from the
deck, 10 m down, crosses the prop's local box, and the ground found under that point is more than 1 mm above where the line leaves the box
(82DA6DB8, `above_prop`). A prop's type: `livingworld_dynamicobject_characteristics` -> its `scoring_entities` record -> `EEntityType`
(field 8B670C504A363A7C). The numbers (TU3's table, also what the records hold): people 0-15, vehicles 16-20, props Barrier 21, Bench, Box, Chair,
Dumpster 25, GarbageBin, Keg 27, Mailbox, ManniePad, NewspaperBox, OilDrum 31, Planter, Pylon 33, QuarterPipe, Rail 35, Ramp, Table 37,
VendingMachine, Staircase, Shopping 40; static objects from 41.

## Not produced by the port

`ObjectiveAir.IsDoingSpecificBoardAdjust` (hints of two lessons only), wipeouts that are physics teleports.
(`Gesture.IsGesturing` 82C69260, "Thorax Crunch": a D-pad hand gesture plays, also in a bail. The score module, 82DA33E0, keeps the gesture the
animation's CharacterGesture behaviour publishes, 37 = none; the port hands on the motion graph's own publication since 2026-12-22.)
(`ObjectiveHOM.GetNumDMOsHit` / `GetNumVehiclesHit` / `GetNumPedestriansHit`, how many different ones the bail hit, 8 at most:
since 2026-12-22 from `hom::BailBonus::hits`, `research/PARTY_PLAY.md` section 21.) `skate3_challenge_bridge_check <data> --scripts` runs every script of the catalogue against scripted telemetry and lists
what is still unanswered.
