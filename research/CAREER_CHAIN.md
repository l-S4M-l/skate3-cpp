# Career chain: PCU Tour -> Shingo's Turn -> skate.Park (2026-11-11)

Status labels: RECOVERED (read from the user's retail data or the TU3 image), INFERRED, PROVISIONAL (HOST stand-in).
Built from the user's own `../data` and `default.xex` + TU3 image (`research/private/tu3/tu3-mapped.bin`, listings with
`work/ppc-listing-build/Release/skate3_ppc_listing.exe`); nothing retail is committed. The base-XEX/TU3 identity caveat stands.

## 1. The chain (RECOVERED, progression.json completion actions)

| Challenge | World (S3MIS020) | ObjectiveFlow | Completion action |
|---|---|---|---|
| `ftl_univ_02` PCU Tour | dist_university | {0,1} | activate `photo_univ_08`, auto sign-up `photo_univ_08` |
| `photo_univ_08` Get Your Trick On | dist_university | {0,1} | activate `film_univ_05`, auto sign-up |
| `film_univ_05` This Is How We Do It | dist_university | {0,1} | activate `ftl_univ_03`, auto sign-up (then `trigger_baton_pass` NIS: not ported) |
| `ftl_univ_03` Shingo's Turn | dist_university | {0,1} | activate `film_univ_09` + the two prog-park teleports, auto sign-up `film_univ_09` (then `trigger_reda_leave` -> `trigger_startpark_intro`: no operations) |
| `film_univ_09` Movin' On Up | dist_startpark_progression | {1,1} | activate `film_skpk_univ_01`, auto sign-up |
| `film_skpk_univ_01` DIY Skate Park | dist_startpark_progression | {1,1} | `tut_skpk_univ_01_stategraph`: rewards `thrasher_single_photo`, `tutorial_single`; activate `photo_univ_05`, `tut_skpk_01`; `meet_photographers` swaps the prog-park teleports for the training-park ones. No auto sign-up. |
| `tut_skpk_01..05` Fun-in-a-box, Connect the Pipes, Hubba Builder, Cat-walking, Make your Mark | dist_startpark_tutorialsignup | {1,1} | each: reward `tutorial_single`, activate the next |

S3MIS020 packs the multi-state graphs (`Events.DeferEventsAndChangeState` followed to `complete`) and
`Unlock.UnlockProgressionReward` (logged as `CAREER_REWARD`; the reward unlock itself is not ported). 38 completion actions are
packed now (13 before).

## 2. Objective group activation (RECOVERED, TU3)

* `challenges.ObjectiveFlow` = attrib key `CE53161A0E754F51` (getter `82C5FEE0`), `tObjectiveFlow {type, count}`, handed to
  `cChallengeObjectivesManager::AddObjectiveChallenge 82C71270` (group +96 type / +100 count).
* `cChallengeObjectiveGroup::ActivateObjectives 82C6D168`: type 0 activates every objective; type 2 the first `count`; any other
  type (1) activates objectives until `count` succeeded and puts any later Enabled/Active one back to Disabled.
* `OnObjectiveCompleted 82C6F7D8` posts `objectivecomplete` then calls `ActivateObjectives` again -> the type-1 missions are
  sequential (one objective live at a time).
* `cChallengeObjective::ActivateObjective 82C75850`: Disabled -> Active when `ActivationMode` (attrib, accessor `82C5FA58`) is 0,
  else Enabled; Enabled / Active count as activated; Complete / Failed do not.
* Absent ObjectiveFlow (295 of 420 packed definitions): INFERRED {0,1}, the value the early University missions author explicitly.
* Mode 1 (ScoringBoundary) objectives of the chain have a null boundary: INFERRED to go live at once (the boundary-enter path is not
  ported). Mode 5 stays sequence-gated as before.

Port: `missions/src/objective_runtime.cpp` (`ObjectiveStatus`, `activate`, `activate_group`, `status()`, `group_complete()`).
A definition without an authored group keeps the pre-S3MIS020 probe behaviour (every objective evaluated, never completes).

## 3. Hint callbacks (RECOVERED; corrects MISSION_SYSTEM_AUDIT 2026-11-08)

* The objective list the audit called "FailureObjectives" (`Hash_ECAEB8E619A68AF3`) is read by the `cChallengeObjective` ctor
  `82C726E8` (loop at `82C731A8`) into the objective's +552 list, which only `ExecuteHintObjectives 82C755B8` runs: in order, the
  first callback returning true starts its presentation group (`StartPresentation 82DBACA0`). A hint never fails anything.
* The real FailureObjectives list is key `40D40861DD9A6CC6` (`Num_FailureObjectives 82C5FB90`; `EvaluateFailureObjectives 82C75490`
  scans +408 / +264). It is empty for the whole chain; 16 objectives elsewhere author one; not packed yet.
* `DoFullCompletionTest 82C752A8`: attrib `B053106604767956` == 1 runs hints (+ failures) before the completion predicate, else
  after it while the objective is incomplete. Scripts get the objective's persistent vars (`PushVars 82E93068` by objective key):
  hints and the completion predicate share one `vars` table (authored dependency: DIY Skate Park's `hintObjective0bCompleted`).
* Consequence for the FTL missions: Reda's / Shingo's "fall behind / passing" callbacks are speech hints (event 3), not failures.

Port: one Lua state per objective holding its predicate and hints, one `vars` table; table values allowed in vars (deep copy,
4 levels, for the transaction rollback).

## 4. Presentation events (RECOVERED encoding; INFERRED timing)

`tChallengePresentationEvent` = {type, arg1, arg2}; the args are string-pool offsets into the record's vault
(`raw/db/data/db/challengebanks/main.bin`), 16 = none. S3MIS020 resolves them. ActivationEvents = `E73C9CF0F75A6FCD` (accessor
`82C5F9E8`). The host plays 20 ShowTutorialCalloutHUD (arg2 HAL id), 21 HideTutorialCalloutHUD, 3 SpeechNoWait (speaker, line id:
logged, playback not ported), 4 Wait (arg1 seconds, holds the rest of the group). Others (6, 7, 11, 12, 54, 56, 57, 60, 61, 66, 69 ...)
are logged as not run (2026-12-22: most run now, PRESENTATION_DIRECTOR.md; 56 / 57 are the object dropper's input filter).

## 5. HUD

* Objective card (`hud2/hudobjective2`): row states from the objective status (RECOVERED mapping: Disabled -> DISABLED 4, Enabled ->
  INACTIVE 2, Active -> ACTIVE 3, Complete -> SUCCESS 1, Failed -> FAIL 0; values from the movie constants). `Mission.IsInSkateParkTutorial`
  answers true for StartPark tutorials (INFERRED).
* Tutorial callout (`hud2/hudtutorial`, new `assets::HudTutorialScreen`): RECOVERED from the movie bytecode; PushByte is signed, so
  the show / hide states are SetState(-10) (AdjustHeight + visible) and SetState(-20); SetState(11) fills the text from
  `HUDComponents.GetTutorialHalText()` (the HAL id; the label localizes it from the game's strings: "Coach Frank Says / Set Session
  Marker"). Gesture rows (state 10, `GetTutorialGesturesButtons`) are not filled.
* Central message, end screens (`endchallenge_small` / `challengefailed_small`), distance meter and FTL timer: unchanged.

## 6. Park / DMO natives (PROVISIONAL HOST adapters)

Answered by `MissionHost::native` from a per-tick `MissionWorldView` (main.cpp):
* `DMOs.AddDMOVolumeTester / IsDMOTesterReady / IsDMOInVolume / ReleaseDMOVolumeTester` (RECOVERED 2026-12-22, 8255F458 / 8255F5C0): a tester
  is a GUID; the prop is looked up by it at every question (a challenge's prop by the id its placement record holds, a park prop by its serial). A GUID
  without a prop gives `InvalidTesterID` (-1). In a volume = the prop's box touches it.
* `DMOs.IsGrabbingDMO` = the off-board grab/push of a live prop; `IsOnDMO / IsOverDMO(type)`: OBJECTIVE_ENGINE.md, "Props under the skater".
* `ObjectDropper.IsInDropper / IsIn{FreeCam,Catalog,Manipulate,GroupSelect,QuickMenu}Mode` from the editor FE mode (E+68),
  `IsHoldingItemOfModelID / IsHighlightingItemOfModelID / GetNumberOfItems* / Get*ItemTerrainID`: held / hovered GodHand items, model
  id = recipe `<mod id>` (`523590938363651` = `0x0001DC3403E38703`).
* `Terrain.IsInVolume(piece, volume)`, `Grind.IsGrindingGUID(id)`: the grind's rail-header spline GUIDs (`GrindOutputFields`
  +224/+232). The ids the goals ask for are the second spline id in the pieces' rail files (read 2026-12-22): DIY rail `0x2C70170700030023`,
  lesson 1's rail `0x2C7017070003000B`.
* Mission props come from the challenge's `missions.big` group: S3MIS020 `asset_group`, INFERRED from the Location locator
  (`tut_univ_01_challengelocator_01` -> `tut_univ_01`).
* Script-referenced trigger volumes missing from the record (they live in the world stream) are joined from `triggers.json` by GUID
  (187 across the bundle).
* The rest of the park natives: section 10, and section 10.4 for what TU3's code says about them.

## 7. Travel and pause menu

* Shingo's Continue: the cross-district auto sign-up accepted only a converted `.skate` on disk; it now accepts the district's retail
  world stream (`viewer::map_available`), and enters the stream as the challenge's world (`--world dist_startpark_progression` ->
  `startpark_progression.park`, 251 pieces). The training-park tutorials use `dist_startpark_tutorialsignup` (256 pieces, 3 objects).
* Career Challenge crossbar: Restart Challenge runs `global/restartchallenge` (the challenge again from its start locator); Quit
  Challenge runs `global/abandonchallenge` (no pass, no end screen; the quit speech is not played). Challenge Objectives opens the
  retail `challenge/challenge_objectives` page. (Since 2026-12-23 the menu is TU3's own and both rows ask first: CAREER_STORY.md section 54.)

## 8. Verification (hidden, muted runs; scratch profile + career sidecar)

`--mission-entry-input FRAME:force_objective|force_complete` is a HOST test hook (TU3's debug `Objectives.ForceObjectiveComplete`
82C61838): it completes the live objective and everything after it runs as a predicate's completion would.
* Fresh profile, University: PCU Tour -> Get Your Trick On -> This Is How We Do It -> Shingo's Turn, each Continue opening the next
  sign-up poster (SignUp.SetAutoSignUp).
* Shingo's Continue travels to Start Park (`dist_startpark_progression`) and opens Movin' On Up's poster.
* Start Park: Movin' On Up objectives activate one at a time with their callouts; Continue -> DIY Skate Park -> rewards logged,
  `tut_skpk_01` activated; Fun-in-a-box in its own park world completes and activates `tut_skpk_02`.
* Screenshots: the objective card (active / disabled rows), the Coach Frank callout, the Career Challenge pause menu.
* `skate3_mission_tests` (flow, hints, host natives, force, retail-bundle walk through Movin' On Up) pass.
* Not verified by hand: real gameplay completion of each objective (following Reda / Shingo, pushing the dumpster, the editor steps),
  callout gesture rows, speech.

## 9. Open items

1. Park tutorials: `Terrain.Spawn` and the locator-based dropper checks need the DIST_StartPark global locators at run time.
2. (Done: the Challenge Objectives screen, CAREER_STORY.md section 54.)
3. Speech playback (event 3), the callout's button rows (56/57), the unnamed event types, the NIS transitions.
4. Real FailureObjectives (`40D40861DD9A6CC6`) for the 16 objectives that author them.
5. Retail tutorials end in `show_results` (OwnedItHUD 3.5 s) rather than the film end screen; the host uses the film end screen.
6. The mission-DMO GUID join (section 6) needs the undecoded tDMOData field.


## 10. Second pass (2026-11-11 evening): the open items implemented

* **Park tutorial natives** (tut_skpk_01..05). Locators: the district's `content/global_locators/**/<stream>/*.rx2` plus the challenge
  group's `missions.big data/content/missions/<group>` Sim stream (`assets::load_group_locations`, 0x00EB0009 records; the tutorials'
  spawn / rotate points live there: 36 for tut_park_02). `Terrain.Spawn(model, locator)` commits the recipe piece at the locator into
  the live park (AddPiece) and rebuilds; `Terrain.Lock / Unlock / LockTerrainPiecesInVolume / UnlockTerrain` keep a lock set that blocks
  the editor's pick-up and delete; `Terrain.CullTerrainPiecesInVolume` removes the pieces inside; `Terrain.GetTintColour` returns
  {r,g,b,a} (natives may now return Lua tables); `ObjectDropper.SetCatalogFilter` limits the catalogue rows; `SetCachedOrientation` turns
  new catalogue items to the locator's axes; `IsOrientation / IsLocatorHeight / IsTransformSimilarToSelectedItem` compare the held item
  with the locator (PROVISIONAL tolerances 15 deg / 0.25 m / 0.5 m: the dropper manager behind the bindings has no recovered symbols;
  the binding table entries are RECOVERED: 0x823237E0.. {type, name, fn, 0}, vtable slots e.g. +60 orientation, +64 locator height);
  `IsInQuickMenu / IsInVisualCustomization` from the editor quick menu (submenu Q+112: 2..4 = colour / branding / style, INFERRED);
  `DMOs.IsTemporaryDMOInVolume` for held / placed DMOs; `WorldScripting.GetSharedVars` + `Dmo.GetGuid` hand the park's DMOs to
  `AddDMOVolumeTester` (PROVISIONAL). `DMOs.InvalidTesterID` is a function (binding 0x82323BF0). All editor controls are released
  when the challenge ends. Verified: Connect the Pipes culls / locks, spawns its quarter pipe at `tut_park_02_qp1_spawnpoint1` once.
* **Vars on error**: a script that already changed the world (Terrain.Spawn, a lock / cull / filter request) keeps its partial vars when
  a later call errors, as retail Lua would; otherwise the rollback re-spawned every tick.
* **Callout button rows** (WRONG, removed 2026-12-22: PRESENTATION_DIRECTOR.md section 4): events 56 (clear) / 57 (add a park-editor action from the editor's action table 0x8302C56C) build the
  `GetTutorialGesturesButtons` list ([count, gesture, button, connector] per item, FillTrickData) and the callout uses SetState(10);
  actions map to buttons from the editor input routing (research/park_editor/fe.md; INFERRED); stick actions (Pan, Elevate, Reset)
  are left out (gesture names not decoded); event 54 unresolved.
* **Challenge Objectives** (pause row; replaced by the original's page, CAREER_STORY.md section 54): the running challenge's challenge_info (title, description, objectives) in the original
  challenge_signup poster, read only, the game paused; A or B closes it. INFERRED stand-in for challenge/challenge_objectives (its
  constants show a panel around the same challenge_info control).
* **FailureObjectives packed and run** (S3MIS020): attrib 40D40861DD9A6CC6 holds inline handlers {source, text slots}; 16 in the bundle.
  RECOVERED retail FTL failures: PCU Tour `GetDistanceToNearestAISkater() >= 100`, Shingo `>= 50`, Chris Haslam (ftl_dwtn_01) `>= 40`,
  `ftl_indu_02` `GetDistanceToSkater(1) >= 50`; photo_univ_01 "Hit the hip!". The first true handler fails the objective: objectives_shared
  fails the challenge with the handler's text (else CentralMessageHALIDChallengeFailed); tutorials reset the objective. The PROVISIONAL
  1-second out-of-range failure now only runs for challenges without handlers.
* **Objective evaluation gate**: a follow challenge's objectives run only once the leader is out and its CountdownDelay expired
  (objectives_shared countdown/timerexpired -> Objectives.SetEvaluationStatus(true), RECOVERED 3eab71e2), and its "nearest AI" is the
  leader (INFERRED: ambient AI skaters are not part of the challenge).
* **Accept spawn off board**: RepositionAI(LocalPlayerID, StartLocation, ..., SpawnOffboard) is a real teleport. Accepting while off the
  board (the map arrival is off board) moved only the deck and launched the skater (58 m/s, 80 m) into the new retail distance failure;
  the accept now takes the Actor::Teleport route (Teleporting 702) when off board or SpawnOffboard.
* **Bundle overwrite**: the team bundle import (tools/private_build_bundle.py, FEATURE_FILES missions/University.s3mission) installed the
  pack's S3MIS017 bundle over S3MIS020 at 18:37; the viewer now warns (MISSION_BUNDLE WARNING) for a bundle older than S3MIS020.
  The team pack needs re-exporting with the S3MIS020 bundle.

Still open: the gesture (stick) icons and event 54; tutorials ending in show_results / OwnedItHUD instead of the film end screen
(the tutorials graph's end_options state is not in the exported graph); speech; NIS transitions; the similarity tolerances.

### 10.1 Verification of the second pass (hidden, muted, work/audio-focus-build Release)

* Shingo's Turn, standing still after accept: the accept teleports off board (`MISSION_SPAWN ... via Actor::Teleport`), Shingo rides
  out after the countdown, his hint speech fires (lines 308 / 309), and the retail handler fails the challenge at `leader 50.004 m`.
* DIY Skate Park: the "New object" callout opens with a button row (state 10) but the button icon does not draw: the hudtutorial
  button item resolves only A / B images in button_item2 (`A_hud`, `B_hud`); the X / RB / LT names need the button art the retail
  native supplies (not traced). The row is laid out, the icon is missing.
* Challenge Objectives: (since 2026-12-24 the retail page, CAREER_STORY.md section 54) the poster showed the challenge title and its four
  objectives; its button help read "B Decline".
* Connect the Pipes: cull / lock / quarter-pipe spawn at its spawn point, once.

### 10.2 Third pass (2026-11-11 night)

* Completed challenges: no walk-in sign-up, marker or sign-up character (EntryController walk-in filter, MissionHost::challenge_signup_shown); the Challenge Map and Retry still open them (HOST policy, user request).
* The park editor unspawns the skater (no physics tick): the running challenge's objectives now step every editor frame with a dropper view, so ObjectDropper.* objectives complete inside the editor (verified: DIY Skate Park 'Open the Park Editor').
* challenges.World: a challenge whose world has another .park than the loaded one reloads as that world and is accepted on arrival (the park tutorials; both Start Park walk-in teleports exit into dist_startpark_progression, RECOVERED key 70366B8AEE681F34). Verified: Connect the Pipes from the progression park.
* Chain sign-up / start locators and the four Start Park teleports (exit world, locator, entry volume) are asserted in skate3_mission_tests.

### 10.4 The park natives after TU3's code (2026-12-22)

RECOVERED from 825CC700-825CE000 (ObjectDropper), 8255CC00-8255E4D8 (Terrain) and 8288D840 (the editor's item lists). The five lessons could not
be finished before: lesson 1's rail stayed locked, lesson 4 never counted a group, lesson 5 never saw its rail, and a piece out of the
catalogue could be lost (first point; also in DIY Skate Park, which is in the main story).

* **A script's numbers are floats** (Lua built with a float `lua_Number`), exact up to 16,777,216. Ids of new items (a catalogue preview, a clone, a
  paste) start at 0x800000; before, 0x40000001 and up all read as 0x40000000, so only the first preview of a session could be found again.
* `Terrain.CullTerrainPiecesInVolume` / `LockTerrainPiecesInVolume` (8255D060) take a piece when the centre of its box is in the volume or the box touches
  it; `IsInVolume` the same. `LockTerrainPiecesInVolume(volume, false)` unlocks. `Terrain.Spawn` answers -1 when it could not.
* `GetSelectedItemTerrainID / GetSelectedItemObjectID / GetHighlightedItemTerrainID(n)`: the n-th item (0 first), -1 for none or one of the other
  kind. The highlighted ones are the group's members while a group is being selected, else the item under the cursor.
* `IsInVisualCustomization` is the quick menu's colour page only. `DMOs.IsTemporaryDMOInVolume` tests the held prop's box.
* A locked piece (flag 4) is not under the cursor at all: the terrain pick 8287C260 passes through it.
* The challenge's input filter reaches the quick menu and its colour page too, and the hold of A that starts a group (park_editor/fe.md 4.3).

### 10.3 Trick Into the Bank when the nollie starts inside the trigger

- RECOVERED: `photo_univ_05_0` requires the two entered-volume IDs
  2439932331394822 and 2439936626362118 plus `multi_trick`. The original
  `nollies` group directly includes `nollie` and inherits membership through
  `ground_tricks` to `multi_trick`. The separate `photo_univ_05_1` killed-it
  predicate is outside this fix.
- RECOVERED: `OnSequenceBegin` at `82C6DA68` enables the mode-5 objective
  and calls `GetAllCurrentlyCollidingTriggers` at `82C6DB2C`. `82C75960`
  clears and seeds objective +0x6A0, the same list `EnteredVolume` reads
  at `82C65438`. The old host cleared the list and waited for a new entry.
  `ObjectiveRuntime` now seeds the list with the triggers that contain the
  player at the sequence start, and keeps subsequent entry edges.
- Release `skate3_mission_tests` passed with the original photo predicate,
  entering volume 1 before sequence begin and volume 2 afterward. The test
  still requires a qualifying trick. `skate3_scoring_retail_tests` passed
  with a completed `nollie` in both `nollies` and `multi_trick`.
- `cmake --build build-vulkan-debug --config Release --target skate3_mission_tests skate3_scoring_retail_tests skate3_deck_viewer --parallel 4`
  passed. `build-vulkan-debug/tools/deck_viewer/Release/skate3_deck_viewer.exe`, 16,454,144 bytes, SHA-256 `056E8E671006FB4F23D7708DC112A91C15092FECD9A79E862EAED1195C0D3661`.
  Copied the verified executable into `G:/Skate 3 recomp/Skate 3 Playtest`
  after checking that the viewer was idle. Its `rexruntime.dll` already
  matched the Release DLL. The previous executable is in ignored
  `work/handoff/skate3_deck_viewer-before-bank-fix-20261111.exe`.
  The fix awaits a live player attempt. No viewer launch or save edit.


## 11. Kill It objective groups, replay and save (2026-11-12)

- RECOVERED. The retail `challenge_global_data` references `ObjectivesOwned` and
  `ObjectivesKilledIt` separately. Each references a `challenge_objectives_group`
  with objective indices and `PointRequirement`. `objectives_shared/make_objectives`
  (`bcdc99d4`) constructs the groups separately and selects replay display flags
  from stored completion. `allobjectivecomplete` (`7c2a044f`, PCs 20–74, 117–177)
  recognizes the completing group, gives Kill precedence, and starts a 0.5 s
  Owned Pending timer for the Owned path. The retail Death Race eligibility
  check (`827CDA70`) also admits ChallengeType 19 through separate race rules.
- S3MIS021 packs 420 definitions from the existing retail-derived catalog.
  It resolves 80 Kill It groups in 80 packed definitions (20 films, 20 photos,
  16 Own the Spot, 24 Hall of Meat). Four other definitions with Kill It
  groups have no world stream in the current catalog (`film_dwtn_cplaza_01`,
  `film_ind_01`, `ots_ind_01`, `photo_ind_01`) and stay outside the normal bundle.
  The reader accepts S3MIS020 and older formats. `worlds.tsv` was byte-identical.
- INFERRED host policy. Evaluate each Kill It group with its own Lua vars,
  trigger history, status and score. A complete alternative group can win on
  its own. The Owned result waits 30 objective ticks when a Kill It group
  exists. A completed challenge replay targets Kill It, showing its first
  group's objectives in the replay signup, objective card and pause view.
  The full retail replay selector and group presentation routes are still open.
- RECOVERED score admission lead. Native `OnSequenceComplete` (`82C6DB50`)
  evaluates objectives and sends the finished sequence score to
  `EvaluatePointsValid` (`82C6F2B8`), whose `82C75690` adds the points at
  objective +700 when the separate points-validity callback approves.
  INFERRED host admission uses qualifying predicate ticks to bank landed
  scores and gates the final row on the authored group point requirement.
  Planter Madness uses 1,000 / 1,500 from the group data. The separate native
  points-validity Lua callback and full mode-specific score policies remain open.
- `Flow.GetObjectiveStatus`, `Flow.ActivateObjective`, `Flow.DeactivateObjective`,
  `Flow.ResetObjective` and `Reset.ResetAllObjectives` now operate within the
  calling objective's group. The host uses zero-based indices as in the retail
  film and HoM predicates. Script edits are applied after the protected callback,
  with rollback on Lua errors. Exact synchronous native timing is INFERRED.
  Gameplay adapters supply Scoring2 trick-begun events, air state, current
  sequence trick history for mode 5, and the graph's fakie and wipeout-over flags.
- `EndChallengeSmall` receives the earned Kill It boolean. The existing native
  profile adapter writes tier 1 for Kill It (`827CDB10` result 2), awards its
  authored upgrade once, preserves higher tiers on later completions, and
  leaves Observatory actions one-shot. The native career/stats screen reads
  this tier through the existing save path.
- Verified Release `build-vulkan-debug` with
  `cmake --build build-vulkan-debug --config Release --target skate3_deck_viewer skate3_mission_tests --parallel 4`.
  Mission tests passed with S3MIS020 and S3MIS021. They ran the actual predicates
  for the bank (plain nollie Owned It, nollie flip Kill It, no prior-combo
  leakage), PCU sign (grind Owned It, manual Kill It), and Planter Madness
  (1,499 Owned It, 1,500 Kill It). Separate tests cover alternate groups,
  shared objective records, and script-controlled group activation and reset.
  Retail stats and reward persistence checks passed on the mapped TU3 and stock
  `db.big`. The deployed viewer's silent 1,060-frame scratch run used the
  `force_complete`/`force_kill` test hooks to verify Owned It, retry targeting
  Kill It, both result panels, and a single tier-1 entry in the resulting SKATER.P.
  Full live skating of the two Thrasher photos remains unverified.
- Playtest copy `G:\Skate 3 recomp\Skate 3 Playtest\skate3_deck_viewer.exe` refreshed while closed.
  Release viewer 16,468,992 bytes, SHA-256 `B738511F058C7B1A3D2EB8871819ED80B4B295C652BE67060ED740D77499F1FE`.
  Bundle 1,939,994 bytes, SHA-256 `79E018231EA4EE1C735108ACE45F853E0FDA8D4BFEE73306DA7FF4A3F89A36A0`.
  Previous executable and bundle in `work/handoff/before-kill-it-20261112-001329-985`.
  The user's requested reset backed up and cleared the default SKATER.P, career
  sidecar and legacy CAS record. Verified backup under
  `private/save-backups/before-reset-20261111-234936-115`. All viewer tests used
  scratch saves, muted audio and disabled real controller input.
- Remaining. Complete Hall of Meat scoring and damage/tweak/entity Lua feeds,
  Death Race runtime and result selection, missing mission-family schedulers,
  mode-specific score admission and presentation, and full live mission passes.
  The current retail-derived mission packer still uses its existing exporter
  path. Candidate base-XEX/TU3 identity caveat stands.

## 12. After the Thrasher photos: S3MIS022 career triggers (2026-11-12)

- User report: the bank photo (`photo_univ_05`) showed no Kill It result
  and kept respawning the mission; the PCU sign (`photo_univ_02`) never came
  up. The user's SKATER.P already held `photo_univ_05` at tier 1 (9,375 board
  sales = 7,500 + 1,875), but the career sidecar never unlocked `photo_univ_02`.
- RECOVERED cause: `photo_univ_05_complete` (the stategraph handler
  `3fce2d61...luac`) has one `if GetChallengeCompletionLevel('photo_univ_05') ==
  Owned` branch (bytecode PCs 169-188) choosing the reward `sbm_single_photo_own`
  or `sbm_single_photo_kill`. The packer dropped every handler with control
  flow, so its 48 straight-line operations never ran. These are 40
  `Actions.ActivateAction` (branding levels, path unlocks), `ActivateChallenge
  photo_univ_02`, `photo_univ_02_complete`, and `activate_milestones`, which
  activates `milestone_01..05/final_complete`.
- Packer (`tools/mission_data/prepare_district.py`):
  - A handler whose only control flow is forward if/else blocks keeps its
    straight-line calls. A branch may contain only reward unlocks or not-ported
    calls, which are listed in the warnings.
  - Not-ported presentation/brand calls (TeamBrand.*, Achievement, SkateFeed,
    Notifications101, MilestoneEarned, UnlockTeammate,
    Progression.Hide/UnhideScreen, Discovery.AllowDiscovery) no longer reject
    a handler.
  - `ChallengeStatus.ActivateChallengeGroup(name)` expands to its
    progression_group members (INFERRED).
  - `Events.ExecuteEventsAndChangeState` is a state change.
  - A state waiting for its presentation message (`hudcomplete` /
    `challengeteambrandimagecomplete`, handler: `if message.RequestID ==
    vars.RequestID then change state`, RECOVERED) is followed as if the screen
    finished (INFERRED; the screen is not ported). This unlocks
    `photo_anyw_11_complete`'s `challenge_activation`, which opens 25
    challenges.
- S3MIS022 packs every `tObservatoryTrigger` (24 bytes: kind, pad, target,
  value; RECOVERED 82C1CA48, research/SAVE_CAREER.md 3.1):
  - Kind 2: a challenge is complete.
  - Kind 1: at least `value` members of a progression_group are complete
    (members packed by name).
  - Kinds 0/4/5: RewardData board sales / lifetime cash / cash.
  - Kind 3: fired by script only.
  167 completion actions are packed now (79 before the branch/not-ported
  changes). S3MIS021 and older still load as single kind-2 triggers.
- `CareerProgression::evaluate` fires every activated, unfired action whose
  triggers hold (82C1C178). It runs after a completion, after a save restore
  (so old saves heal), and after the SKATER.P payout. Each time, the host feeds
  RewardData totals (board sales = tuples 0+1+2+3, cash, lifetime cash) from
  SKATER.P (main.cpp career save block; INFERRED order relative to 827CDDD8).
- RECOVERED retail chain: the two photos pay 7,500 board sales each (block
  A, scalar 1). After `photo_univ_02`, the total reaches 15,000, so
  `milestone_01_complete` (kind 0, 15,000) activates `photo_anyw_11` and auto
  sign-up. Its completion (`photo_anyw_11_complete`) opens photo_anyw_12,
  film_anyw_11/12, race_univ_01, film_univ_02, hom_univ_04_sp, otl_univ_01
  (+ group otl_first), 1up_dwtn_01, ftl_univ_01, film_dwtn_06, ftl_dwtn_01,
  ftl_indu_01, film_indu_02, film_univ_07, street_univ_01, photo_univ_01,
  photo_univ_03 and vert_univ_01. `milestone_02` (50,000) opens the Team HQ
  teleports.
- Trigger volumes: `ObjectiveRuntime` now tests a swept vertical capsule
  (radius 0.3 m, 0.5 m below to 1.5 m above the tracked body point; no sweep
  across a > 4 m jump) instead of a single point (`Volume::overlaps`;
  PROVISIONAL sizes; the native overlap is the physics trigger's,
  TriggerEnterMsg 0x82C74290). `photo_univ_05_volume_1` is a 0.4 m slab whose
  floor (67.92 m) sits at deck height. The PCU sign volume is 1.33 m tall
  around the ledge, so a point test could miss either.
- Verified:
  - `skate3_mission_tests` passed. New checks: a one-tick step across the bank
    slab counts as an enter; career photo_univ_05 -> photo_univ_02 -> 14,999
    board sales (no team photo) -> 15,000 (photo_anyw_11 + auto sign-up) ->
    photo_anyw_11 opens film_univ_02 / race_univ_01 / street_univ_01.
  - Hidden, muted, scratch copies of the user's save, Release
    `build-vulkan-debug` (SHA-256 29713B47...0916, bundle A5F488D3...145B):
    - Restore fired `photo_univ_05_complete` (17 available).
    - `photo_univ_02` force_kill gave `MISSION_COMPLETE photo_univ_02 Killed
      It` and the `endchallenge_small` (Killed It) screen. Board sales reached
      18,750, `milestone_01_complete` fired, 18 available.
  - Live skating of both photos with the swept trigger is not yet verified.
- Open: `photo_anyw_11` and the other Anywhere photos need
  `AnywherePhoto.HasUserPlacedPhotographer` / `GetDistanceToPhotographer`, the
  bumper inputs, and photographer placement (not ported). The reward unlocks,
  brand tiers, billboard celebration screen and teammate unlock are not
  ported.

### 12.1 Killed It stamp; why nothing follows the first TSM photo (2026-11-12)

- User report: after the first TSM photo (`photo_univ_02`) there was no Kill It screen, no Kill It effects, no rewards and no further missions.
  The user's SKATER.P shows `photo_univ_02` completed and `photo_anyw_11` (Billboard Photo 1) available (8 completed, 18 available), so the
  career did advance.
- RECOVERED: `screens/challenge/killedit` (fedata.big) is KilledItHUD.
  - It shows the "KILLED IT" stamp (ID_CELEBRATE_KILLED). It is driven by `SetState(killedit.kIntro_TopLeft/TopRight/BottomLeft/BottomRight)`
    and `SetState(kOutro)`. The values are read from the movie's class.
  - Its Show plays FE_SOUND_KILLEDIT_INTRO.
  - It calls `Mission.SetKilledItShakeActivation(true/false)` and can ask `Render.SetEffect` / `EnableRenderEffect`.
  - All 493 challenge_local_data records author KilledItHUDDisplayTime 3.3 s and OwnedItHUDDisplayTime 3.1 s.
- Now (`assets::KilledItScreen`, `PauseMenuHost::killed_it_screen`, main.cpp central-message block):
  - A Killed It completion shows the stamp instead of the central "Challenge Complete!" text. Replacing the text is INFERRED; the corner
    is INFERRED as kIntro_TopLeft.
  - Owned It keeps the central message.
  - The end screen opens after 3.3 s for Killed It and 3.1 s for Owned It (previously a fixed 3 s).
  - The camera shake and render effect requests are logged as `KILLED_IT movie request` and are not ported.
- Verified: a hidden scratch run (photo_univ_02 force_kill) logged KILLED_IT shown, then endchallenge_small (Killed It), then KILLED_IT hidden.
  The screenshot shows the original stamp.
  - Release viewer SHA-256 DD7D7C8ECAD200E100C748CC576A2784B23B9B148FAB77C803C345A01634D7B4, copied to the Playtest folder.
  - The previous exe is in `work/handoff/before-killedit-20261112-022533`.
- Why no mission follows, RECOVERED/verified: the Anywhere challenges have no world stream, so `prepare_district.py` does not pack them.
  `photo_anyw_11` is therefore not in the bundle and has no sign-up or map entry.
  - In retail the player starts it from the Challenge Map and places the photographer from the LB quick menu.
  - TU3 strings: AnywherePhotoManager, HasUserPlacedPhotographer, GetDistanceToPhotographer, IsPhotographerTakingPictures,
    GetPhoneListCanShowPhotographerOption. hudphonelist already asks the last one; the port answers false.
  - No challenge stategraph handler calls AnywherePhoto natives (checked all 1,467 stategraph records), so placement is native code.
  - Its objective: place the photographer, then land a `multi_trick` sequence at least 1 m from the camera (failure-handler vars).
- Rewards, RECOVERED: the post-challenge rewards screen is `screens/unlock/unlockoverlay`. It is driven by `FERewardSummary.*`:
  GetPrevBoardSaleMilestone, GetNextBoardSaleMilestone, GetOwnedBoardSalesReward, GetKilledBoardSalesReward, GetTotalBoardSales, and the
  unlock categories. Not ported yet.

### 12.2 Anywhere photos playable (2026-11-12)

- Packer: `--all-worlds` now also packs the 10 `anywhere_photos` challenges (photo_anyw_01/02/11/12/21/22/31/32/41/42, Billboard and Ad
  photos). They have an empty district and no start (430 missions). `Catalog::read` accepts an empty district for that family only. The
  Anywhere films are still left out.
- Challenge Map: the retail `promotional` filter ("Team Promos", ChallengeType AnywherePhoto 37 / AnywhereFilm) lists them. Selecting one
  starts it where the player is (`MissionHost::start_anywhere`; there is no location to travel to).
- Photographer, RECOVERED:
  - `hudphonelist`: row 2 (B_hud) reads ID_PHONELIST_PLACE_PHOTOGRAPHER while
    `HUDComponents.GetPhoneListCanShowPhotographerOption` is true.
  - TU3 has AnywherePhotoManager, HasUserPlacedPhotographer, GetDistanceToPhotographer, IsPhotographerTakingPictures.
  - No challenge stategraph handler places him; placement is native and not traced.
- Photographer, port:
  - The option is on while an Anywhere photo runs. LB + B puts the camera down where the player stands, facing his heading. The retail
    objective text says "Place the camera", and the callout says the camera placement can be updated at any time, so placing again moves
    it.
  - The objective runtime routes `AnywherePhoto.*` and `Input.*` to the host: HasUserPlacedPhotographer, GetDistanceToPhotographer (player
    body point; -1 when not placed), IsLeft/RightBumperHeld from the pad.
  - Traced 2026-12-22 (CAREER_STORY.md 52): nobody appears at the camera, the location indicator `anywhere_photo` marks it, and the photo at
    the end is taken from there. The stand-in photographer (Atiba Jefferson) is gone.
- Objectives as authored: photo_anyw_11_1 "Place the camera" (HasUserPlacedPhotographer). photo_anyw_11_2 "Do any trick" is a `multi_trick`
  this frame plus SequenceCompleted, with its hint keeping TooCloseToCamera for distance < 1 m.
- Verified, hidden scratch run from a save with photo_univ_02 done (`--anywhere-test photo_anyw_11 500 560`, `force_complete` for the trick):
  - The start showed callout ID_CHALLENGE_PHOTO_ANYWHERE_INSTRUCTION1. The placement completed objective 1, and the screenshot shows the
    photographer, the objective card and Coach Frank's reminder.
  - Completion paid 6,250 board sales (25,000 total, branding_level_03 fired). photo_anyw_11_complete opened the University challenges:
    42 available, up from 18.
  - Release viewer SHA-256 4A0CC791BA55A6FB26495366070F07F93F8F64EF1B948C079ADE06BFB87AF43D (Playtest copy refreshed, previous exe in
    `work/handoff/before-anywhere-20261112-025829`). Bundle SHA-256 66AA102B6940B598F61E23D13621B0C97C3A7B95F535AAD2DADF4CA8712AB86E.
- Not ported: the photo capture itself (shutter, the photo shown in the result), IsPhotographerTakingPictures / reviewing, the billboard
  celebration screen, the Anywhere films (film_anyw_*), and the unlockoverlay rewards screen.

### 12.3 Kill It screen filter and the rewards overlay (2026-11-12)

- Kill It filter, RECOVERED chain:
  - `Effects.StartKilledItEffect` (binding at 0x823277DC -> 0x82D5B8B8) reads the challenge's `tKilledItEffect` (challenge_local_data
    5A3736171601C40C; (0.2, -0.4, 1.5, 15.0) in all 492 records that author it) and posts cMsgKilledItEffect 0xD9F0E119.
  - The handler 0x82727E50 stores the on flag and the four floats at RenderMan+0xE46 / +0xE48..0xE54 (PostFX+0xD46..) and resets the
    counter +0xE58. `StopKilledItEffect` (0x82D5B9B8) clears it.
  - VisualFX_Animation 0x827F607C, while the flag is on: counter += 1.0 per call (one per rendered frame); p = min(counter / 15, 1).
    Both FxMatrix sets are lerped from the defaults to ApplyFX_NEW 0x827F13D8 (contrast 1.5, midpoint 0.5, saturation 0.2, add -0.4 x3,
    modulate 1 x3).
  - Each matrix row is c * Sat (luma 0.3 / 0.6 / 0.1) with offset sum Sat (b + m (1 - c)) = -0.65: a desaturated, high-contrast,
    darker grade. `killedit_bloom` / `killedit_logo` / `fade_to_white` are audio event names, not render presets.
- Port:
  - `render::FrameParams::killed_it_rows / killed_it_mix`. Park worlds lerp their visualfx FxMatrix rows (`write_park_post_uniform`).
  - The open world's fast uber (`bloom.frag` stage 5, flag 4) applies lerp(identity, rows) to scene x 1.41 + bloom, before the LUT.
    HOST: TU3 switches to post set 4414 there, which the port does not run.
  - main.cpp starts the effect with the KILLED IT stamp and stops it when the stamp leaves (killed_it/timerexpired).
  - Verified: the hidden scratch screenshot under the stamp is desaturated and high-contrast.
  - Owned It does not start it (INFERRED; the result selector's branch is not traced).
- Rewards overlay:
  - `screens/unlock/unlockoverlay` with the native FERewardSummary (`assets::RewardSummaryScreen`, `assets/src/reward_summary.cpp`).
  - Answers: GetOwnedBoardSalesReward / GetKilledBoardSalesReward come from the SKATER.P RewardData change of the payout (tuple 0 / 1
    deltas around `record_offline_result`). GetTotalBoardSales is the new total. GetPrev / NextBoardSaleMilestone use the RECOVERED
    milestones 15,000 / 50,000 / 100,000 / 300,000 / 600,000 / 1,000,000, relative to the total before the payout (INFERRED).
    coremenu.GetProgressionData gives the milestone index (count, start, goal, board sales).
  - GetLocalizedFormatStringCustom expands the array the movie passes (ID_CROSSBAR_BOARD_SALES_MILESTONE "{0:d}/{1:d}").
  - Online bonus 0.
  - Unlock categories are empty, so the movie takes its "No Unlocks" path. The reward items (path_*, bs_group_*, milestone_*) are only
    logged; the unlock data is not ported.
  - It opens on the result screen's Continue when the challenge paid board sales. A or B closes it. The entry SetState(1) is INFERRED.
  - Verified hidden: photo_univ_02 Killed It -> Continue showed "Rewards: Owned 7,500, Killed It 1,875" and a bar from 9,375 towards
    the 15,000 milestone ("Board Sales Milestone 1/6").
- Release viewer SHA-256 F4B4F64A996B998ED1592898EB41F8424E1E1DECAC386070C89DE246E58C0D91, copied to the Playtest folder. The
  previous exe is in `work/handoff/before-rewards-20261112-031628`.

<!-- BEGIN GENERATED CHALLENGE LIST (tools/challenge/career_chain_table.py) -->

## Every challenge (generated)

Source of every row: the `challenges` record of that name in the vault of its group (db.big `data/db/challengebanks/main`, or the
pack's own bank), its `StateGraph` (column Graph: `data/db/challenge_stategraph/<graph>`), read at run time. Status = the outcome of
`skate3_challenge_bridge_check <data> --all` (the game-side flow without the renderer; objectives completed by force), i.e. how far
the retail graph gets with what the game answers today. Test = that sweep for every row; `<id> --expect owned` for one.

Last sweep: `CHALLENGE_BRIDGE sweep: challenges=555 killed=24 killed (no sign-up poster)=13 owned=108 owned (no sign-up poster)=237 running (no sign-up poster)=173`

The story (column Story; `--career-complete all` on a new profile): 331 of the 555 catalogue challenges; 331 of them run start to
finish in the sweep. The others are not part of the career: Party Play / online events, free-skate locations and teleporters
(no result by design), and records no progression action ever activates.

### Base game (460)

| Challenge | Family | District | Graph | Status | Story |
|---|---|---|---|---|---|
| `film_anyw_01` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_02` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_11` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_12` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_21` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_22` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_31` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_32` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_41` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `film_anyw_42` | anywhere_films |  | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_01` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_02` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_11` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_12` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_21` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_22` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_31` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_32` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_41` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `photo_anyw_42` | anywhere_photos |  | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `1up_bbpk_01` | 1ups | DIST_BlackBoxPark | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `1up_dwtn_01` | 1ups | DIST_DownTown | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `1up_dwtn_02` | 1ups | DIST_DownTown | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_dwtn_03` | 1ups | DIST_DownTown | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_dwtn_04` | 1ups | DIST_DownTown | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_dwtn_05` | 1ups | DIST_DownTown | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `1up_indu_01` | 1ups | DIST_Industrial | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_indu_02` | 1ups | DIST_Industrial | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_indu_03` | 1ups | DIST_Industrial | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_indu_04` | 1ups | DIST_Industrial | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_sksc_01` | 1ups | DIST_SkateSchool | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `1up_univ_01` | 1ups | DIST_University | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `1up_univ_02` | 1ups | DIST_University | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_univ_03` | 1ups | DIST_University | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `1up_univ_04` | 1ups | DIST_University | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `otl_bbx_01_accu_01` | freeskate_activities_accumulation | DIST_BlackBoxPark | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_accu_01` | freeskate_activities_accumulation | DIST_DownTown | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_accu_01` | freeskate_activities_accumulation | DIST_DownTown | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_accu_02` | freeskate_activities_accumulation | DIST_DownTown | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_accu_01` | freeskate_activities_accumulation | DIST_DownTown | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_ind_01_accu_01` | freeskate_activities_accumulation | DIST_Industrial | freeskate_ol_accumulation | retail graph stops in `cleanup_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | never activated by the progression |
| `otl_indu_01_accu_01` | freeskate_activities_accumulation | DIST_Industrial | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_indu_01_accu_02` | freeskate_activities_accumulation | DIST_Industrial | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_02_accu_01` | freeskate_activities_accumulation | DIST_Industrial | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_accu_01` | freeskate_activities_accumulation | DIST_Industrial | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_tag_01` | freeskate_activities_accumulation | DIST_Industrial | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_accu_01` | freeskate_activities_accumulation | DIST_MaloofMoneyCup | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_01_accu_01` | freeskate_activities_accumulation | DIST_University | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_univ_01_accu_02` | freeskate_activities_accumulation | DIST_University | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_accu_01` | freeskate_activities_accumulation | DIST_University | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_accu_02` | freeskate_activities_accumulation | DIST_University | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_03_accu_01` | freeskate_activities_accumulation | DIST_University | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_04_accu_01` | freeskate_activities_accumulation | DIST_University | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_bbx_01_gap_01` | freeskate_activities_gap_tag | DIST_BlackBoxPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_bbx_01_gap_02` | freeskate_activities_gap_tag | DIST_BlackBoxPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_bbx_01_gap_03` | freeskate_activities_gap_tag | DIST_BlackBoxPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_bbx_01_gap_04` | freeskate_activities_gap_tag | DIST_BlackBoxPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_bbx_01_tag_01` | freeskate_activities_gap_tag | DIST_BlackBoxPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_gap_01` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_gap_02` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_gap_03` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_gap_04` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_tag_01` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_gap_01` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_gap_02` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_gap_03` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_tag_01` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_gap_01` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_gap_02` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_gap_03` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_gap_04` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_tag_01` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_tag_02` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_tag_03` | freeskate_activities_gap_tag | DIST_DownTown | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_ind_01_gap_01` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph stops in `cleanup_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | never activated by the progression |
| `otl_ind_01_tag_01` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph stops in `cleanup_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | never activated by the progression |
| `otl_indu_01_gap_01` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_01_gap_02` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_indu_01_gap_03` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_01_tag_01` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_01_tag_02` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_01_tag_03` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_01_tag_04` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_02_gap_01` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_02_gap_02` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_indu_02_gap_03` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_02_gap_04` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_02_tag_01` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_02_tag_02` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_indu_02_tag_03` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_indu_02_tag_04` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_gap_01` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_gap_02` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_gap_03` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_simul_01` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_tag_02` | freeskate_activities_gap_tag | DIST_Industrial | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_gap_01` | freeskate_activities_gap_tag | DIST_MaloofMoneyCup | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_gap_02` | freeskate_activities_gap_tag | DIST_MaloofMoneyCup | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_gap_03` | freeskate_activities_gap_tag | DIST_MaloofMoneyCup | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_tag_01` | freeskate_activities_gap_tag | DIST_MaloofMoneyCup | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_tag_02` | freeskate_activities_gap_tag | DIST_MaloofMoneyCup | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_01_gap_01` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_01_gap_02` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_univ_01_gap_03` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_univ_01_gap_04` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_univ_01_tag_01` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_01_tag_02` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_gap_01` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_gap_02` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_gap_03` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_tag_01` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_univ_03_gap_01` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_03_gap_02` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_03_gap_03` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_03_tag_01` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_03_tag_02` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_univ_03_tag_03` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_04_gap_01` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_04_gap_02` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_04_gap_03` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_04_tag_01` | freeskate_activities_gap_tag | DIST_University | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_bbx_01_simul_01` | freeskate_activities_simultrick | DIST_BlackBoxPark | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_simul_01` | freeskate_activities_simultrick | DIST_DownTown | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_simul_02` | freeskate_activities_simultrick | DIST_DownTown | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_simu_01` | freeskate_activities_simultrick | DIST_DownTown | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_simul_02` | freeskate_activities_simultrick | DIST_DownTown | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_simul_03` | freeskate_activities_simultrick | DIST_DownTown | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_simul_01` | freeskate_activities_simultrick | DIST_DownTown | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_ind_01_simul_01` | freeskate_activities_simultrick | DIST_Industrial | freeskate_ol_simultaneous_trick | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_indu_01_simul_01` | freeskate_activities_simultrick | DIST_Industrial | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_02_simul_01` | freeskate_activities_simultrick | DIST_Industrial | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_simul_01` | freeskate_activities_simultrick | DIST_MaloofMoneyCup | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_simul_02` | freeskate_activities_simultrick | DIST_MaloofMoneyCup | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_01_simul_01` | freeskate_activities_simultrick | DIST_University | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_simul_01` | freeskate_activities_simultrick | DIST_University | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_simul_02` | freeskate_activities_simultrick | DIST_University | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_03_simul_01` | freeskate_activities_simultrick | DIST_University | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_04_simul_01` | freeskate_activities_simultrick | DIST_University | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_bbx_01_surv_01` | freeskate_activities_survival | DIST_BlackBoxPark | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_dwtn_01_surv_01` | freeskate_activities_survival | DIST_DownTown | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_dwtn_02_surv_01` | freeskate_activities_survival | DIST_DownTown | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_dwtn_03_surv_01` | freeskate_activities_survival | DIST_DownTown | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_ind_01_surv_01` | freeskate_activities_survival | DIST_Industrial | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_indu_01_surv_01` | freeskate_activities_survival | DIST_Industrial | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_indu_02_surv_01` | freeskate_activities_survival | DIST_Industrial | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_indu_03_surv_01` | freeskate_activities_survival | DIST_Industrial | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_mmcp_01_surv_01` | freeskate_activities_survival | DIST_MaloofMoneyCup | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_univ_02_surv_01` | freeskate_activities_survival | DIST_University | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_univ_03_surv_01` | freeskate_activities_survival | DIST_University | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_univ_04_surv_01` | freeskate_activities_survival | DIST_University | freeskate_ol_survival | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | not offered by any lot |
| `otl_bbx_01_trick_01` | freeskate_activities_tricklist | DIST_BlackBoxPark | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_01_trick_01` | freeskate_activities_tricklist | DIST_DownTown | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `otl_dwtn_01_trick_02` | freeskate_activities_tricklist | DIST_DownTown | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_02_trick_01` | freeskate_activities_tricklist | DIST_DownTown | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwtn_03_trick_01` | freeskate_activities_tricklist | DIST_DownTown | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_ind_01_list_01` | freeskate_activities_tricklist | DIST_Industrial | freeskate_ol_trick_list | retail graph stops in `cleanup_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | never activated by the progression |
| `otl_indu_01_list_01` | freeskate_activities_tricklist | DIST_Industrial | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_02_list_01` | freeskate_activities_tricklist | DIST_Industrial | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_list_01` | freeskate_activities_tricklist | DIST_Industrial | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_indu_03_list_02` | freeskate_activities_tricklist | DIST_Industrial | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcp_01_trick_01` | freeskate_activities_tricklist | DIST_MaloofMoneyCup | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_01_trick_01` | freeskate_activities_tricklist | DIST_University | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_02_trick_01` | freeskate_activities_tricklist | DIST_University | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_03_trick_01` | freeskate_activities_tricklist | DIST_University | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_03_trick_02` | freeskate_activities_tricklist | DIST_University | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_univ_04_trick_01` | freeskate_activities_tricklist | DIST_University | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `freeskate_dlc_blackbox` | freeskate_locations | DIST_BlackBoxPark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_dmo_limit_test` | freeskate_locations | DIST_DownTown | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_downtown_central` | freeskate_locations | DIST_DownTown | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_downtown_commercial` | freeskate_locations | DIST_DownTown | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_downtown_memorial` | freeskate_locations | DIST_DownTown | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_downtown_north` | freeskate_locations | DIST_DownTown | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_downtown_south` | freeskate_locations | DIST_DownTown | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_downtown_west` | freeskate_locations | DIST_DownTown | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_downtown_empty` | freeskate_locations | DIST_DownTownSkatePark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_downtown_full` | freeskate_locations | DIST_DownTownSkatePark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_industrial_docks` | freeskate_locations | DIST_Industrial | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_industrial_east` | freeskate_locations | DIST_Industrial | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_industrial_north` | freeskate_locations | DIST_Industrial | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_industrial_south` | freeskate_locations | DIST_Industrial | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_industrial_spillway` | freeskate_locations | DIST_Industrial | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_industrial_empty` | freeskate_locations | DIST_IndustrialSkatePark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_industrial_full` | freeskate_locations | DIST_IndustrialSkatePark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_dlc_maloof` | freeskate_locations | DIST_MaloofMoneyCup | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_megapark_empty` | freeskate_locations | DIST_MegaPark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_megapark_full` | freeskate_locations | DIST_MegaPark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_sksc_hub` | freeskate_locations | DIST_SkateSchool | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_startpark` | freeskate_locations | DIST_StartPark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_start_empty` | freeskate_locations | DIST_StartPark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_start_full` | freeskate_locations | DIST_StartPark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_park_start_progression` | freeskate_locations | DIST_StartPark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_testdmo` | freeskate_locations | Dist_Test_Dmo | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_univ_dmotest` | freeskate_locations | DIST_University | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_university_central` | freeskate_locations | DIST_University | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_university_east` | freeskate_locations | DIST_University | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_university_megapark` | freeskate_locations | DIST_University | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_university_south` | freeskate_locations | DIST_University | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_university_west` | freeskate_locations | DIST_University | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `otl_bbx_01` | own_the_lots | DIST_BlackBoxPark | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_dwtn_01` | own_the_lots | DIST_DownTown | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_dwtn_02` | own_the_lots | DIST_DownTown | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_dwtn_03` | own_the_lots | DIST_DownTown | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_indu_01` | own_the_lots | DIST_Industrial | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_indu_02` | own_the_lots | DIST_Industrial | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_indu_03` | own_the_lots | DIST_Industrial | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_mmcp_01` | own_the_lots | DIST_MaloofMoneyCup | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_univ_01` | own_the_lots | DIST_University | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_univ_02` | own_the_lots | DIST_University | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_univ_03` | own_the_lots | DIST_University | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_univ_04` | own_the_lots | DIST_University | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `dom_dwtn_01` | dominations | DIST_DownTown | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_dwtn_02` | dominations | DIST_DownTown | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_dwtn_03` | dominations | DIST_DownTown | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_dwtn_04` | dominations | DIST_DownTown | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_dwtn_05` | dominations | DIST_DownTown | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_indu_01` | dominations | DIST_Industrial | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_indu_02` | dominations | DIST_Industrial | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_indu_03` | dominations | DIST_Industrial | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_indu_04` | dominations | DIST_Industrial | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_univ_01` | dominations | DIST_University | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_univ_02` | dominations | DIST_University | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_univ_03` | dominations | DIST_University | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `dom_univ_04` | dominations | DIST_University | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `domination_test_01` | dominations | DIST_University | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `film_dwtn_01` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_dwtn_02` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_dwtn_03` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_dwtn_04` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_dwtn_05` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_dwtn_06` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_dwtn_07` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_dwtn_08` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `film_dwtn_cplaza_01` | films | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `film_ind_01` | films | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `film_indu_01` | films | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_indu_02` | films | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_indu_03` | films | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_indu_04` | films | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_indu_05` | films | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_indu_06` | films | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_skpk_univ_01` | films | DIST_StartPark | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_univ_09` | films | DIST_StartPark | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_univ_01` | films | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_univ_02` | films | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_univ_03` | films | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_univ_04` | films | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_univ_05` | films | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_univ_06` | films | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `film_univ_07` | films | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_univ_08` | films | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `ftl_dwtn_01` | follow_the_leaders | DIST_DownTown | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `ftl_ind_01` | follow_the_leaders | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `ftl_indu_01` | follow_the_leaders | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `ftl_indu_02` | follow_the_leaders | DIST_Industrial | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `ftl_univ_01` | follow_the_leaders | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `ftl_univ_02` | follow_the_leaders | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `ftl_univ_03` | follow_the_leaders | DIST_University | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `hom_dwtn_01_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_dwtn_02_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_dwtn_03_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_dwtn_04_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_dwtn_05_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `hom_dwtn_06_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_dwtn_07_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `hom_dwtn_08_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_dwtn_09_sp` | hall_of_meats | DIST_DownTown | hom_challenge | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `hom_ind_01` | hall_of_meats | DIST_Industrial | hall_of_meat_sp | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `hom_indu_01` | hall_of_meats | DIST_Industrial | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_indu_02` | hall_of_meats | DIST_Industrial | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_indu_03` | hall_of_meats | DIST_Industrial | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_indu_04` | hall_of_meats | DIST_Industrial | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_indu_05` | hall_of_meats | DIST_Industrial | hom_challenge | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `hom_indu_06` | hall_of_meats | DIST_Industrial | hom_challenge | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `hom_indu_07` | hall_of_meats | DIST_Industrial | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_indu_08` | hall_of_meats | DIST_Industrial | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_univ_01_sp` | hall_of_meats | DIST_University | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_univ_02_sp` | hall_of_meats | DIST_University | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_univ_03_sp` | hall_of_meats | DIST_University | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_univ_04_sp` | hall_of_meats | DIST_University | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_univ_05_sp` | hall_of_meats | DIST_University | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_univ_06_sp` | hall_of_meats | DIST_University | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_univ_07_sp` | hall_of_meats | DIST_University | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_univ_08_sp` | hall_of_meats | DIST_University | hom_challenge | retail graph runs start to finish (objectives forced) | story |
| `hom_dwtn_01` | hall_of_meats_battles | DIST_DownTown | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_dwtn_02` | hall_of_meats_battles | DIST_DownTown | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_dwtn_03` | hall_of_meats_battles | DIST_DownTown | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_dwtn_04` | hall_of_meats_battles | DIST_DownTown | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_dwtn_05` | hall_of_meats_battles | DIST_DownTown | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_indu_01_ol` | hall_of_meats_battles | DIST_Industrial | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_indu_02_ol` | hall_of_meats_battles | DIST_Industrial | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_indu_03_ol` | hall_of_meats_battles | DIST_Industrial | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_indu_04_ol` | hall_of_meats_battles | DIST_Industrial | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_indu_05_ol` | hall_of_meats_battles | DIST_Industrial | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_univ_00` | hall_of_meats_battles | DIST_University | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_univ_01` | hall_of_meats_battles | DIST_University | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_univ_02` | hall_of_meats_battles | DIST_University | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_univ_03` | hall_of_meats_battles | DIST_University | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_univ_04` | hall_of_meats_battles | DIST_University | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `hom_univ_05` | hall_of_meats_battles | DIST_University | hall_of_meat | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_01` | own_the_spots | DIST_DownTown | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dwtn_02` | own_the_spots | DIST_DownTown | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dwtn_03` | own_the_spots | DIST_DownTown | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dwtn_04` | own_the_spots | DIST_DownTown | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dwtn_05` | own_the_spots | DIST_DownTown | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dwtn_06` | own_the_spots | DIST_DownTown | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_ind_01` | own_the_spots | DIST_Industrial | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `ots_indu_01` | own_the_spots | DIST_Industrial | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_indu_02` | own_the_spots | DIST_Industrial | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_indu_03` | own_the_spots | DIST_Industrial | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_indu_04` | own_the_spots | DIST_Industrial | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_indu_05` | own_the_spots | DIST_Industrial | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_univ_01` | own_the_spots | DIST_University | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_univ_02` | own_the_spots | DIST_University | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_univ_03` | own_the_spots | DIST_University | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_univ_04` | own_the_spots | DIST_University | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_univ_05` | own_the_spots | DIST_University | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dwtn_01_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_02_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_03_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_04_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_05_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_06_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_10_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_11_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_12_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_13_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwtn_14_ol` | own_the_spots_battles | DIST_DownTown | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_ind_01_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_01_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_02_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_03_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_04_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_05_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_06_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_07_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_08_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_09_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_10_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_indu_11_ol` | own_the_spots_battles | DIST_Industrial | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_01_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_02_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_03_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_04_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_05_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_10_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_11_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_12_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_13_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_univ_14_ol` | own_the_spots_battles | DIST_University | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `photo_dwtn_01` | photos | DIST_DownTown | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_dwtn_02` | photos | DIST_DownTown | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_dwtn_03` | photos | DIST_DownTown | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_dwtn_04` | photos | DIST_DownTown | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_dwtn_05` | photos | DIST_DownTown | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_dwtn_06` | photos | DIST_DownTown | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_dwtn_07` | photos | DIST_DownTown | photo_skate2 | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `photo_ind_01` | photos | DIST_Industrial | photo_skate2 | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `photo_indu_01` | photos | DIST_Industrial | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_indu_02` | photos | DIST_Industrial | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_indu_03` | photos | DIST_Industrial | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_indu_04` | photos | DIST_Industrial | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_indu_05` | photos | DIST_Industrial | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_indu_06` | photos | DIST_Industrial | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_01` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_02` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_03` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_04` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_05` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_06` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_07` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_08` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_univ_09` | photos | DIST_University | photo_skate2 | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `race_dwtn_01` | races | DIST_DownTown | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_dwtn_01_ol` | races | DIST_DownTown | race_shared | retail graph stops in `run_heat`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | never activated by the progression |
| `race_dwtn_02` | races | DIST_DownTown | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_dwtn_03` | races | DIST_DownTown | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `race_dwtn_03_ol` | races | DIST_DownTown | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_ind_01` | races | DIST_Industrial | dummy | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `race_indu_01` | races | DIST_Industrial | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_indu_02` | races | DIST_Industrial | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_indu_03` | races | DIST_Industrial | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_univ_01` | races | DIST_University | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_univ_02` | races | DIST_University | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_univ_03` | races | DIST_University | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `race_univ_04` | races | DIST_University | race_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `skate_dwtn_01` | s_k_a_t_e | DIST_DownTown | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_dwtn_02` | s_k_a_t_e | DIST_DownTown | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_dwtn_03` | s_k_a_t_e | DIST_DownTown | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_dwtn_04` | s_k_a_t_e | DIST_DownTown | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_indu_01` | s_k_a_t_e | DIST_Industrial | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_indu_02` | s_k_a_t_e | DIST_Industrial | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_indu_03` | s_k_a_t_e | DIST_Industrial | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_univ_01` | s_k_a_t_e | DIST_University | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_univ_02` | s_k_a_t_e | DIST_University | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `skate_univ_03` | s_k_a_t_e | DIST_University | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `street_dwtn_01` | street | DIST_DownTown | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_dwtn_02` | street | DIST_DownTown | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_dwtn_03` | street | DIST_DownTown | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_dwtn_04` | street | DIST_DownTown | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `street_indu_01` | street | DIST_Industrial | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_indu_02` | street | DIST_Industrial | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_indu_03` | street | DIST_Industrial | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_mmcp_01` | street | DIST_MaloofMoneyCup | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_univ_01` | street | DIST_University | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_univ_02` | street | DIST_University | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `street_univ_03` | street | DIST_University | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `tele_dwtn_to_dwtnskpk` | teleports | DIST_DownTown | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_dwtnskpk_to_dwtn` | teleports | DIST_DownTownSkatePark | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_indu_to_teamhq` | teleports | DIST_Industrial | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_teamhq_to_indu` | teleports | DIST_IndustrialSkatePark | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_stadium_to_world` | teleports | DIST_MegaPark | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_school_to_world` | teleports | DIST_SkateSchool | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_sksc_01` | teleports | DIST_SkateSchool | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_sksc_02` | teleports | DIST_SkateSchool | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_sksc_03` | teleports | DIST_SkateSchool | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_sksc_04` | teleports | DIST_SkateSchool | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_prog_park_to_world` | teleports | DIST_StartPark | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_train_park_to_world` | teleports | DIST_StartPark | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_world_to_prog_park` | teleports | DIST_University | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_world_to_school` | teleports | DIST_University | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_world_to_stadium` | teleports | DIST_University | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `tele_world_to_train_park` | teleports | DIST_University | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `vert_dwtn_01` | vert | DIST_DownTown | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_dwtn_02` | vert | DIST_DownTown | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_dwtn_03` | vert | DIST_DownTown | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `vert_ind_01` | vert | DIST_Industrial | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `vert_indu_01` | vert | DIST_Industrial | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_indu_02` | vert | DIST_Industrial | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_indu_03` | vert | DIST_Industrial | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_mmcp_01` | vert | DIST_MaloofMoneyCup | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_skp5_01` | vert | DIST_MegaPark | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_univ_01` | vert | DIST_University | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_univ_02` | vert | DIST_University | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `vert_univ_03` | vert | DIST_University | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `vert_univ_04` | vert | DIST_University | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `demo_indu_01` | demos | DIST_Industrial | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `goto_ind_01` | gotos | DIST_Industrial | goto | retail graph stops in `wait_for_location`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `unlock_ind_01` | unlocks | DIST_Industrial | unlock | retail graph stops in `(no state)`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | never activated by the progression |
| `tutorial` | main | DIST_SkateSchool | tutorials | retail graph stops in `challenge_running`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | never activated by the progression |
| `tut_school_01` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `tut_skpk_dwtn_01` | tutorial | DIST_SkateSchool | tutorials | retail graph stops in `challenge_running`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | never activated by the progression |
| `tut_skpk_indu_01` | tutorial | DIST_SkateSchool | tutorials | retail graph stops in `challenge_running`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | never activated by the progression |
| `tut_sksc_01` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_02` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_03` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_04` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_05` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_06` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_07` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_08` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_09` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | never activated by the progression |
| `tut_sksc_10` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_11` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_sksc_12` | tutorial | DIST_SkateSchool | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_univ_02` | tutorial | DIST_StartPark | tutorials | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | never activated by the progression |
| `tut_skpk_01` | tutorial | DIST_StartPark | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_skpk_02` | tutorial | DIST_StartPark | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_skpk_03` | tutorial | DIST_StartPark | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_skpk_04` | tutorial | DIST_StartPark | tutorials | retail graph runs start to finish (objectives forced) | story |
| `tut_skpk_05` | tutorial | DIST_StartPark | tutorials | retail graph runs start to finish (objectives forced) | story |

### Maloof Money Cup 2010 NYC (24)

| Challenge | Family | District | Graph | Status | Story |
|---|---|---|---|---|---|
| `1up_mmcn_01` | dlc_mmcn_1ups | DIST_MaloofMoneyCupDLC | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `dom_mmcn_01` | dlc_mmcn_dominations | DIST_MaloofMoneyCupDLC | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `otl_mmcn_01_accu_01` | dlc_mmcn_freeskate_activities_accumulation | DIST_MaloofMoneyCupDLC | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_02_accu_01` | dlc_mmcn_freeskate_activities_accumulation | DIST_MaloofMoneyCupDLC | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_01_gap_01` | dlc_mmcn_freeskate_activities_gap_tag | DIST_MaloofMoneyCupDLC | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_01_gap_02` | dlc_mmcn_freeskate_activities_gap_tag | DIST_MaloofMoneyCupDLC | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_01_tag_01` | dlc_mmcn_freeskate_activities_gap_tag | DIST_MaloofMoneyCupDLC | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_02_gap_01` | dlc_mmcn_freeskate_activities_gap_tag | DIST_MaloofMoneyCupDLC | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_02_gap_02` | dlc_mmcn_freeskate_activities_gap_tag | DIST_MaloofMoneyCupDLC | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_02_tag_01` | dlc_mmcn_freeskate_activities_gap_tag | DIST_MaloofMoneyCupDLC | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_01_simul_01` | dlc_mmcn_freeskate_activities_simultrick | DIST_MaloofMoneyCupDLC | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_02_simul_01` | dlc_mmcn_freeskate_activities_simultrick | DIST_MaloofMoneyCupDLC | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_01_trick_01` | dlc_mmcn_freeskate_activities_tricklist | DIST_MaloofMoneyCupDLC | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_mmcn_02_trick_01` | dlc_mmcn_freeskate_activities_tricklist | DIST_MaloofMoneyCupDLC | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `freeskate_dlc_maloof_nyc` | dlc_mmcn_freeskate_locations | DIST_MaloofMoneyCupDLC | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `otl_mmcn_01` | dlc_mmcn_own_the_lots | DIST_MaloofMoneyCupDLC | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_mmcn_02` | dlc_mmcn_own_the_lots | DIST_MaloofMoneyCupDLC | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `ots_mmcn_01` | dlc_mmcn_own_the_spots | DIST_MaloofMoneyCupDLC | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_mmcn_02` | dlc_mmcn_own_the_spots | DIST_MaloofMoneyCupDLC | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_mmcn_01_ol` | dlc_mmcn_own_the_spots_battles | DIST_MaloofMoneyCupDLC | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_mmcn_02_ol` | dlc_mmcn_own_the_spots_battles | DIST_MaloofMoneyCupDLC | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `photo_mmcn_01` | dlc_mmcn_photos | DIST_MaloofMoneyCupDLC | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_mmcn_02` | dlc_mmcn_photos | DIST_MaloofMoneyCupDLC | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `street_mmcn_01` | dlc_mmcn_street | DIST_MaloofMoneyCupDLC | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |

### Danny Way's Hawaiian Dream (31)

| Challenge | Family | District | Graph | Status | Story |
|---|---|---|---|---|---|
| `1up_dwmc_01` | dlc_dwgh_1ups | DLC_DW_MegaCompund | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `demo_dwmc_01` | dlc_dwgh_demos | DLC_DW_MegaCompund | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `demo_dwmc_02` | dlc_dwgh_demos | DLC_DW_MegaCompund | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `dom_dwmc_01` | dlc_dwgh_dominations | DLC_DW_MegaCompund | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `film_dwmc_01` | dlc_dwgh_films | DLC_DW_MegaCompund | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_dwmc_02` | dlc_dwgh_films | DLC_DW_MegaCompund | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `otl_dwmc_01_accu_01` | dlc_dwgh_freeskate_activities_accumulation | DLC_DW_MegaCompund | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_02_accu_01` | dlc_dwgh_freeskate_activities_accumulation | DLC_DW_MegaCompund | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_01_gap_01` | dlc_dwgh_freeskate_activities_gap_tag | DLC_DW_MegaCompund | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_01_tag_01` | dlc_dwgh_freeskate_activities_gap_tag | DLC_DW_MegaCompund | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_01_tag_02` | dlc_dwgh_freeskate_activities_gap_tag | DLC_DW_MegaCompund | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_02_gap_01` | dlc_dwgh_freeskate_activities_gap_tag | DLC_DW_MegaCompund | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_02_tag_01` | dlc_dwgh_freeskate_activities_gap_tag | DLC_DW_MegaCompund | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_01_simul_01` | dlc_dwgh_freeskate_activities_simultrick | DLC_DW_MegaCompund | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_02_simul_01` | dlc_dwgh_freeskate_activities_simultrick | DLC_DW_MegaCompund | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_01_trick_01` | dlc_dwgh_freeskate_activities_tricklist | DLC_DW_MegaCompund | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_dwmc_02_trick_01` | dlc_dwgh_freeskate_activities_tricklist | DLC_DW_MegaCompund | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `freeskate_dlc_dwmc` | dlc_dwgh_freeskate_locations | DLC_DW_MegaCompund | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `otl_dwmc_01` | dlc_dwgh_own_the_lots | DLC_DW_MegaCompund | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `otl_dwmc_02` | dlc_dwgh_own_the_lots | DLC_DW_MegaCompund | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `ots_dwmc_01` | dlc_dwgh_own_the_spots | DLC_DW_MegaCompund | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dwmc_02` | dlc_dwgh_own_the_spots | DLC_DW_MegaCompund | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dwmc_01_ol` | dlc_dwgh_own_the_spots_battles | DLC_DW_MegaCompund | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dwmc_02_ol` | dlc_dwgh_own_the_spots_battles | DLC_DW_MegaCompund | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `photo_dwmc_01` | dlc_dwgh_photos | DLC_DW_MegaCompund | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_dwmc_02` | dlc_dwgh_photos | DLC_DW_MegaCompund | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `teleport_dwmc_01` | dlc_dwgh_teleports | DLC_DW_MegaCompund | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `teleport_dwmc_02` | dlc_dwgh_teleports | DLC_DW_MegaCompund | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `teleport_dwmc_03` | dlc_dwgh_teleports | DLC_DW_MegaCompund | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `teleport_dwmc_04` | dlc_dwgh_teleports | DLC_DW_MegaCompund | teleport | retail graph stops in `wait_for_teleport_volume`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | teleporter (walk-through, has no result) |
| `vert_dwmc_01` | dlc_dwgh_vert | DLC_DW_MegaCompund | contest_shared | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |

### After Dark (9)

| Challenge | Family | District | Graph | Status | Story |
|---|---|---|---|---|---|
| `1up_dark_01` | dlc_dark_1ups | DIST_SanitariumDLC | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `dom_dark_01` | dlc_dark_dominations | DIST_SanitariumDLC | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `film_dark_01` | dlc_dark_films | DIST_SanitariumDLC | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `freeskate_afterdark_sanitarium` | dlc_dark_freeskate_locations | DIST_SanitariumDLC | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `ots_dark_01` | dlc_dark_own_the_spots | DIST_SanitariumDLC | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dark_02` | dlc_dark_own_the_spots | DIST_SanitariumDLC | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_dark_01_ol` | dlc_dark_own_the_spots_battles | DIST_SanitariumDLC | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_dark_02_ol` | dlc_dark_own_the_spots_battles | DIST_SanitariumDLC | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `photo_dark_01` | dlc_dark_photos | DIST_SanitariumDLC | photo_skate2 | retail graph runs start to finish (objectives forced) | story |

### San Van Party Pack (27)

| Challenge | Family | District | Graph | Status | Story |
|---|---|---|---|---|---|
| `1up_artg_01` | dlc_play_1ups | DIST_AGPark | 1up | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |
| `dom_artg_01` | dlc_play_dominations | DIST_AGPark | domination | retail graph stops in `run_challenge`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event (one is offered in the career; no single-player result) |
| `film_artg_01` | dlc_play_films | DIST_AGPark | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_artg_02` | dlc_play_films | DIST_AGPark | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `film_artg_03` | dlc_play_films | DIST_AGPark | objectives_shared | retail graph runs start to finish (objectives forced) | story |
| `otl_artg_01_accu_01` | dlc_play_freeskate_activities_accumulation | DIST_AGPark | freeskate_ol_accumulation | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_artg_01_gap_01` | dlc_play_freeskate_activities_gap_tag | DIST_AGPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_artg_01_gap_02` | dlc_play_freeskate_activities_gap_tag | DIST_AGPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_artg_01_gap_03` | dlc_play_freeskate_activities_gap_tag | DIST_AGPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_artg_01_tag_01` | dlc_play_freeskate_activities_gap_tag | DIST_AGPark | freeskate_ol_gap_tag | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_artg_01_simul_01` | dlc_play_freeskate_activities_simultrick | DIST_AGPark | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_artg_01_simul_02` | dlc_play_freeskate_activities_simultrick | DIST_AGPark | freeskate_ol_simultaneous_trick | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `otl_artg_01_trick_01` | dlc_play_freeskate_activities_tricklist | DIST_AGPark | freeskate_ol_trick_list | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story |
| `freeskate_dlc_artgallery` | dlc_play_freeskate_locations | DIST_AGPark | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_dlc_zenplaza_empty` | dlc_play_freeskate_locations | Dist_Zen | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_dlc_zenplaza_full` | dlc_play_freeskate_locations | Dist_Zen | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `otl_artg_01` | dlc_play_own_the_lots | DIST_AGPark | freeskate | retail graph runs start to finish (objectives forced); no walk-up sign-up in the host (started directly) | story (through its activities) |
| `ots_artg_01` | dlc_play_own_the_spots | DIST_AGPark | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_artg_02` | dlc_play_own_the_spots | DIST_AGPark | ownthespot_shared_mlui | retail graph runs start to finish (objectives forced) | story |
| `ots_artg_01_ol` | dlc_play_own_the_spots_battles | DIST_AGPark | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_artg_02_ol` | dlc_play_own_the_spots_battles | DIST_AGPark | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_artg_03_ol` | dlc_play_own_the_spots_battles | DIST_AGPark | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `ots_artg_04_ol` | dlc_play_own_the_spots_battles | DIST_AGPark | spot_battle | retail graph stops in `countdown`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | Party Play / online event |
| `photo_artg_01` | dlc_play_photos | DIST_AGPark | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_artg_02` | dlc_play_photos | DIST_AGPark | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `photo_artg_03` | dlc_play_photos | DIST_AGPark | photo_skate2 | retail graph runs start to finish (objectives forced) | story |
| `skate_artg_01` | dlc_play_s_k_a_t_e | DIST_AGPark | skate | retail graph stops in `wait_for_leader`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly); 1 script error(s) | Party Play / online event |

### Skate.Create Upgrade Pack (4)

| Challenge | Family | District | Graph | Status | Story |
|---|---|---|---|---|---|
| `freeskate_dlc_backlotpark_empty` | dlc_creator_freeskate_locations | DIST_BackLotParkDLC | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_dlc_backlotpark` | dlc_creator_freeskate_locations | DIST_BackLotParkDLC | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_dlc_dtpark_night_empty` | dlc_creator_freeskate_locations | DIST_DownTownSkateParkNightDLC | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |
| `freeskate_dlc_dtpark_night` | dlc_creator_freeskate_locations | DIST_DownTownSkateParkNightDLC | freeskate | retail graph stops in `initial`: the game does not send what it waits for yet; no walk-up sign-up in the host (started directly) | free-skate location (walk-in, has no result) |

<!-- END GENERATED CHALLENGE LIST -->
