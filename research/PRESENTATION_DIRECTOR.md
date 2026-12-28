# The presentation director (TU3 cChallengePresentationDirector)

What a challenge shows and does besides its goals: lines of speech, callouts, waits, cutscenes, teleports back, pins, marker locks, pauses,
slow motion, input locks. Each is a presentation EVENT {type, arg1, arg2, mask}; events come in GROUPS: the challenge's own (intro,
outro, restart, contest rounds; the state graph builds and starts them) and those of its goals (activation, completion, failure, hints).
Everything here is RECOVERED from the TU3 code unless marked; the addresses are the TU3 image's.

## 1. One group at a time

* `StartPresentation` 82DBACA0. ONE group runs (the head, +3180); at most 8 wait (+3188). No head: the group becomes it and runs AT ONCE,
  in the same call. A head: the group joins the line unless it is the last in line (the head when nobody waits) or the line is full.
* The step 82DBADE8 runs the head's events in order; the per-frame call 82DBA778 asks the current event whether it is over and goes on.
  After the last event: status 2, cMsgPresentationEventGroupFinished {ChallengePresentationGroup}, the next group in line starts.
* The mask (the event's 4th word) is never looked at (director +12 stays 0): the 13 intros with mask 1 run like the others.
* `ChallengePresentation.RemoveAllPresentationGroups(self)` 82DBABA8 -> 82DBA8F8, also when the activity shuts down (82DBADC8): every event of
  the group is aborted. That un-pins the player, ends the pause / slow motion / input lock / freeze, stops a cutscene, puts the full
  scoring HUD back and hides the callout. Marker locks, the minimap, the meters and the fade stay as they are. No message.
  For 70 and 71 the undoing of a "False" sets the flag again, so the forced display may stay on behind such a challenge (order INFERRED).
  Not copied: the port lets go of both.
* A restart (82DBB060) undoes what the head group has done so far, backwards, and drops the activity's groups. For each event it makes the
  same three calls (handler +4, +20, +28) as a removal, so one clean-up serves both.
* Deleting ANY goal of a challenge (~cChallengeObjective 82C73C70 -> 82DBABA8) drops all of the challenge's groups too. The scripts delete goals
  only where they drop the groups anyway, or at a challenge's end: no effect in the data, not ported. A goal that is merely DONE drops nothing:
  a hint still in line starts afterwards. In the pump lesson that can freeze the picture for good; Restart in the pause menu gets out (as there).
* Port: `PresentationDirector` (viewer/examples/presentation_director.hpp), one for both kinds of groups.

## 2. The events

"At once" = the group goes on in the same step. The type numbers are the enum of init 82F905D0. The handlers' table is at 822FFBE0.

| type | what it does | holds the group |
|---|---|---|
| 0 FadeIn, 1 FadeOut | `StartEffect` of the challenge's effects manager over arg1 seconds (empty in all the data: at once) | until the effect is over |
| 2 Speech | character arg1 says line arg2 | until the line ends (10 s at most) |
| 3 SpeechNoWait | the same | no |
| 4 Wait | arg1 seconds, simulation frames | yes |
| 5 NIS | cutscene arg1 (arg2 "True": without going back to where the player was) | yes |
| 6 / 7 Pin / UnpinLocalPlayer | the same pin as AI.PinAI(0) | no |
| 8 TeleportLocalPlayer | place arg1 (world arg2): the teleport manager with 0.5 s (CAREER_STORY.md 49) | until the screen is back |
| 9 / 10 Show / HideHUD | the whole HUD | no |
| 11 - 14 | Enable / Disable SetSessionMarker (11 / 12), Enable / Disable UseSessionMarker (13 / 14) | no |
| 15 / 16 Show / HideMiniMap | the round minimap (CAREER_STORY.md 62) | no |
| 17 / 18 Enable / DisableHOMEffect | the Hall of Meat look | no |
| 19 Replay | the last arg1 seconds again, seen by scene arg2; can be skipped | yes |
| 20 / 21 Show / HideTutorialCalloutHUD | the callout: picture arg1 (a trick or a tutorial key), text arg2 | no |
| 22 - 25 | (Modified)(Custom)CentralMessage; 23 is the plain one | no |
| 28 GrantAchievement, 29 PreloadNIS | | no |
| 31 SetDynamicHullState | hull arg1, state arg2 | until it is there |
| 32 ClearDMOsWithinVolume | takes the movable objects out of volume arg1 until the challenge ends (MISSION_DMOS.md 9) | no |
| 35 / 36 Fix / UnfixSkaterInAir | section 3 | no |
| 37 - 42 | trick analyzer on / off, pump meter on / off, manual meter on / off (a "show" turns the other two off). They write the player's own On Screen Help setting, and nothing puts it back | no |
| 43 / 44 | goals are judged while the simulation is paused: on / off | no |
| 45 / 46 Pause / UnpauseSim | | no |
| 47 / 48 Set / RestoreSimRate | the game at arg1 Hz (30, 45, 60) / as always | no |
| 49 / 50 | the trick display without the multiplier and the score / with them (states 20 and 24 / 21 and 25) | no |
| 51 / 52 Enable / ClearInputRestrictions | arg1 is a bit mask, added to the ones before; 52 clears them | no |
| 53 - 57, 60, 61, 69 | the object dropper (CAREER_STORY.md 47). 56 "add all" leaves General_Pan and General_Elevate allowed | no |
| 58 / 59 WorldScriptCommand(AndWait) | tells world script arg1 the word arg2 (section 5) | 59 |
| 62 / 63, 64 | a progression graph, a movie (progression only) | 64 |
| 65 SFX | `PlayMenuSound(arg1)`; `tutorial_slowmo`, `_freeze`, `_pause` and `_off` make no sound but change the mix (CAREER_STORY.md 71) | no |
| 66 / 67 Add / RemoveIcon | an icon on the round minimap: `fe_map_icons` record arg1, at the place arg2 | no |
| 68 ShowMapTutorial | (progression only) | yes |
| 70, 71 | ForceGrindLengthDisplay (a big trick entry with the grind's length runs along while he grinds), ForceBailTimeDisplay (the bail score's time row shows below its threshold too): arg1 "True" | no |

Handler bodies: 82577400 - 8257CB00. A speaker is found by GetHashValue32 of his name (upper and lower case differ) in the sorted
eSk8Characters table, and the entry found is not compared: the misspelt `skatecoach` and `Slappy` name somebody else. Nothing changes by
that, their lines have ids from 5000 on, which are found by the id alone. `Unknown` is the challenge's `AudioCharacterOverride`.

In the port: `MissionHost::present_event` (speech, waits, callouts, the object dropper, the minimap and its icons) and `ChallengeBridge::present` (the rest).
Not presented: 9, 10, 17, 18, 22, 24, 25, 39, 40, 62, 63 (nowhere in the challenges' data), 31 (one test
challenge).

The lessons' displays (82579FD0, 82578A80, 82500EB0): `HUD2.SetTrickAnalyzerEnabled` / `SetManualMeterEnabled` (828532C0 / 82853328) write one byte
of the same setting, and the `tutorials` graph calls both with `false` in its last state: every Skate School and park lesson leaves the
player's On Screen Help off, in the original as here. 49 is in the intro of ten Skate School lessons, 50 at a goal's end.

## 3. What the gameplay side keeps (table 822FF598)

* **Pause** = `PauseMan::Push(5)` / `Pull(5)`. Hall of Meat's Pandora's Bails and Skate School's grab lesson pause at a hint, show what to
  hold and go on only when the goals' scripts, judged with the LIVE pad while paused (43), start the hint that unpauses.
* **SimRate** 8256E4F0: posts cMsgSetSimRate {rate, 1 tick} every tick while it is set.
* **Input restriction** 8256E4C0: mask |= arg (added up until 52). Bits: 0x1 kick turn / hard turn / turn, 0x2 body spin, 0x4 the raw left
  stick's Y, 0x8 front / back flip, 0x10 dark catch and the air gestures, 0x20 finger flips, 0x40 both pushes together / wipe-out request,
  0x80 brake, 0x100 slides, 0x200 manual, 0x400 off board, 0x800 push, 0x1000 every gesture but the ollies. Read by
  `ActionGraphInputListener::Fill` 825999F0 (actor+1908) and 82593640 (bit 2).
* **FixInAir**: asked for on every tick (actor+1904 |= 0x800000 -> Processed2468 bit 3) until the skater's state is no longer 200 (air): it
  ends by itself. KnownAir then does not move him along his line and the air's clock stands.
* A new run of the activity, its end and its reset clear all of it (8256E460).

## 4. Callout pictures (82661238 GetTutorialGesturesButtons)

arg1, in lower case, is a collection key: first in the class `scoring_trick` (6918469984A8C596), else in `scoring_tutorial` (C294E3D46E9A4CAC). Its
field 03ACC9F200807B87 (TrickButtonInputs) holds up to 4 slots {gesture, button, connector}, ended by one without gesture and button;
gestures 58 and 59 are none. The movie gets [count, then per slot the gesture's name, the button's name, the connector (1 plus, 2 arrow,
3 or)]. The screen's state (82667958): `clear` / `tutorial_clear` hide it, `none` / `tutorial_none` are state 11 (the text alone), every
other name, an empty one too, state 10 (the picture row). (Skate 2 has five more, one per flick lesson.) In the movie state 10 without a
slot looks like state 11, so the port has one path. A slot is `g_<gesture>` of controls/gesture_item (mirrored for a goofy player) or
`button_<name>_hud`; 1 / 2 / 3 / 4 slots start at x 390 / 260 / 130 / 0.
About 100 callouts name a picture, 83 of them in Skate School. The park lessons name none: their texts hold the button icons themselves
(`<B:X_hud> Create a new ramp`), and events 56 / 57 are the object dropper's input filter, not a button row.
In the port: `assets::trick_inputs` / `trick_input_row` (shared with the Trick Guide), `PauseMenuHost::set_callout`.

## 5. World scripts (events 58 / 59)

Small state graphs (db.big `worldscripting_stategraph` / `_state` / `_handler`) that put things into the world: the pylons and the barrier of
Connect the Pipes, the ten people at the bus stop of Commuter Calamity.

* **The instance** is a record 0x00EB0029 in the challenge's own stream (`content/missions.big`, `cSim_Global.xsf`): header +8 count,
  +0x20 offset of the instances; an instance is 0x90 bytes: matrix, box, key +0x60, id +0x68 (what the events name), flags +0x78,
  +0x7C / +0x80 offset / count of the graphs (16 bytes: u64 graph key, u32 event, u32 word), +0x84 / +0x88 of the named lists (16 bytes:
  name offset, entries offset, count). A list called `Model` holds 16-byte entries {u64 spline, u32 type, u32 name offset}, each named `Spline`:
  the scripts read them as `self.Model.Spline[n]`. The event and word hashes are FNV-1 32 of the lower-case word.
* **A command** (82D031D0): the graph of that word starts, afresh if it still runs. An id that is not loaded does nothing: Industrial's
  other Hall of Meats command the bus stop script of hom_indu_02 and nothing appears (INFERRED). A word without a graph does nothing.
* **`sharedvars`** is the instance's own table; it stays from command to command until the stream unloads. The goals read it with
  `WorldScripting.GetSharedVars(id)`: nil when no such instance is loaded.
* **When the stream unloads** everything the script spawned is removed.
* **People** (RECOVERED). `Pedestrian.GetAvailableModel()` 828A60E0: any pedestrian model that is loaded, nil without one. `Spawn(model, matrix)`
  828A57B8: the handle, 0 when it fails. The person is an ordinary pedestrian whose AI graph has the substate `WorldScripting` (826A8B88 /
  826A8CB0) in the place of the wandering: it stands where it was put, still warns, flees, chases, looks on and falls, and stands where it got
  up again (the speed back to its place is 0). `ShowVI(handle, indicator, colour, height)` 828A5BA0 puts a `ribbon_indicator` over it that goes
  along with it (828A80F8 -> 828A5A90: the person's place + `height`; the ribbon's own `Offset` comes on top); `HideVI`, `Unspawn` take it away.
* **`Pedestrian.GetState`** 828A9B18, asked by the goals: `KnockDown` (1) from the fall until the person starts to get up, and only when the local
  player's body or board touched it (82E38FB8; not a shove, another skater or a car); a stagger is no knock-down (8269DA00). Else `Idle` (0).
* A command graph lists its own `execute` first, then the default graph's `initial` (-> execute) and `complete`.
* `Spline.GetTransform(spline, t)` 828A7988: t is a percentage of the spline (0 .. 100).
* Used by: hom_indu_02 (start / stop), tut_skpk_02 (spawndmos; its `removedmos` is never sent), hom_dwtn_05 and hom_dwtn_09 (`_sp`: not in the
  story). tut_sksc_11 has an instance without graphs.
* **A district's own stream** holds one instance in the whole game and its packs: Skate School's 3202084649600094851. `onload` (unless a
  challenge runs) puts the entity `skate_coach` (Coach Frank, board in hand, model coach_frank) at the locator `tut_sksc_coach_frank`;
  `startmainactivity` takes the coach away and `shutdownmainactivity` brings the coach back: 82D03118 sends both words to every instance when a main activity
  starts (828A85D8) and when one is shut down (828A8610). Port: a row of the sign-up characters without a challenge (`retail_npcs.cpp`).
* Port: `challenge/src/world_scripts.cpp` runs them; `Dmo.Spawn / Unspawn` go to the live props, `Pedestrian.*` to the living world
  (`living_world_system.hpp` add_scripted_pedestrian / spawn_scripted). HOST: a second command takes away what the first one placed; the people
  are loaded with the district, also with the living world off: as many as the scripts of its open challenges put out, of the kinds that live
  at that place. Not bound: `Vehicle.*` and the moving splines of hom_dwtn_05 (not in the story: one Lua error per start).
