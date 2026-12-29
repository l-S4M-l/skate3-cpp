# Follow-the-leader, sign-up and auto sign-up: full manifesto for Codex (2026-11-03)

This is the complete brief for finishing every follow-the-leader (FTL) mission, the challenge sign-up flow and the
auto sign-up chain in the Skate 3 native C++ port, including the leader skater's full animation. It supersedes and
extends `research/FTL_CODEX_PROMPT.md` (keep that for its build/run details) and works with
`research/FTL_MISSIONS_GUIDE.md` (reusable guide, chain table in section 7) and `research/FTL_LEADER.md`
(per-step evidence and run logs). Read all four before writing code.

Repo: `G:\Skate 3 recomp\skate3-cpp-playtest`, branch `main`. Target: Xbox 360 Skate 3, TU3.

---------------------------------------------------------------------------------------------------------------------

## 0. Ground rules (non-negotiable)

1. `CLAUDE.md` -> `AGENTS.md` -> `PROJECT_MEMORY.md` -> the **MUST READ BEFORE ANY WORK** block at the top of
   `HANDOFF.md`. Everything must build from the user's own ISO / `default.xex` + TU3 package. Runtime data comes from
   retail files read at runtime, or from repo scripts run by the installer (`tools/prepare_game.py`,
   `tools/prepare_tu3.py`, `tools/mission_data/*`). No hand-made / copied / Rust-converted assets without a
   retail-based generator. Every new runtime input -> `tools/installer_manifest.json` (producer + status; PROVISIONAL
   if not yet retail-based). IDA, the Skate 2 rewrite and captures are research aids only. Never ship / commit retail
   assets or game-derived listings (keep them in ignored `private/` or `research/private/`).
2. No commit / push without explicit user permission. Never touch RPCS3. Preserve other streams' uncommitted work.
   One shared `HANDOFF.md`: add a checkpoint line right after the MUST READ block before you stop.
3. Evidence labels: RECOVERED (read from retail data / code, give address or file offset), INFERRED (from data shape,
   the Skate 2 rewrite, or user captures), PROVISIONAL (host choice). Never hide a guess behind a constant.
4. Test with scratch saves only: `--profile-dir <copy>` and `--career-progress-save <copy>`.
5. Heredoc pitfall: a `'\n'` C++ char literal written through a shell heredoc becomes a real newline; write edit
   scripts with the file tool or repair `<<'` + newline afterwards.
6. Build: from PowerShell `cmake --build work/audio-focus-build --config Release --target skate3_deck_viewer -- /m /v:minimal`
   (VS 2026 CMake at `C:/Program Files/Microsoft Visual Studio/18/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe`).
   Run commands, flags, log tags and research tools are listed in `research/FTL_CODEX_PROMPT.md` sections 1 and 5.

## 1. Research tooling added for this work (reuse it)

- `tools/mission_data/ftl_dump.py <out.json>` - every follow_the_leaders challenge's local / global data (named,
  including the recovered sign-up camera field names) from the `private/mission-data` export. Output for all 7 records
  is saved at `research/private/ftl/ftl_all.json`.
- `tools/mission_data/stategraph_flow.py [prefix]` - every stategraph handler (state / event) -> its Lua call sequence
  with module.method(args) resolved through each prototype's constants. Default prefix
  `challenges/objectives_shared/`; full output saved at `research/private/ftl/objectives_shared_flow.txt` (92 lines).
  Use it on any stategraph (`challenges/race_shared/`, `progression_stategraph/...` via progression.json names).
- `tools/mission_data/autosignup_chain.py` - every `SignUp.SetAutoSignUp` in the game's Lua with owner, activations,
  target and next state.
- TU3: `work/ppc-listing-build/Release/skate3_ppc_listing.exe research/private/tu3/tu3-mapped.bin 82000000 START END`;
  symbols `private/symbol-research/sk83_tu3-resolved-names.json`; Lua binding tables can be found by searching the
  image for the method name string and its 16-byte registration entry `{0, 2, name*, function*}` (that is how
  `SetAutoSignUp` 827C4C80 was found at table entry 0x82311550).
- Attribute field names: `tools.asset_pipeline.vlt.hash64` in `G:/Skate 3 recomp/skate 3 recomp` (lookup8, EA seed);
  brute-force candidate names against `Hash_XXXXXXXXXXXXXXXX` keys (recovered this way: SignupCameraEnabled /
  Location / Direction / FOV, ChallengeIndex).
- Diagnostics: `skate3_attrib_class_layout.exe ../data/big/db.big <class> [collection]` (field offsets for native
  `instance + offset` reads), `skate3_big_grep.exe`, `skate3_rx2_texture_dump.exe`.
- Skate 2 rewrite reference (map only, verify on TU3): `G:/Skate 3 recomp/Skate 2 rust rewrite/crates/skate2-core/src/`
  `challenge/natives.rs` (AI.* natives incl. RepositionAI semantics), `challenge/teleport.rs`, `challenge/ai.rs`,
  `challenge/follow_the_leader.rs`, `ai/path_controller.rs` (PathController, rubber band, trick intents),
  `ai/controller.rs`, `docs/ai/README.md`.

## 2. The seven FTL records (RECOVERED, `research/private/ftl/ftl_all.json`)

All use template `follow_the_leaders`, stategraph `objectives_shared`, ChallengeType 23, CountdownDelay 1.5,
OutOfBoundsTime 5, ChallengeBoundary = null RefSpec (no boundary volume), ResetAILinesOnBail / OnSessionMarker true,
ResetObjectivesOnPlayerUseSessionMarker true, AllowPlayerBail true, AllowObjectiveFailure false, SpawnOffboard false,
UseStaticCameras false, TimeToWaitBeforeReplay 2.0, PointRequirement 0, central messages
ID_CHALLENGE_CENTRAL_MESSAGE_OBJECTIVE_CHALLENGECOMPLETE / ...FAILED, SignupExtent (Hash_8022BA64CB8E431D) 3.0.

| id | title | host (HostCharacter) | FTLMaxFollowDistance | competitors | signup locator pos | sign-up camera (pos / dir / FOV deg) | end volume (FTLEndVolume) | notes |
|---|---|---|---|---|---|---|---|---|
| ftl_univ_02 | PCU Tour | 104 (Reda, giovanni_reda) | 100 m (300 ft) | 1 (0x3FAA) | (294.64, 74.12, -432.60) | (286.09, 77.19, -423.94) / (-0.939, -0.096, 0.329) / 33.33 | ftl_univ_02_spotvolume_01 AABB 161.4..180.5, 63.9..68.9, -188.1..-169.0 | MapCategoryTags GettingStarted; SignUpIndicator `follow`; ChallengeIndex 2 |
| ftl_univ_03 | Shingo's Turn | 104 (Reda) | 50 m (150 ft) | 1 (0x3FAA, same as PCU) | (121.28, 64.13, -228.22) | (121.63, 64.94, -223.40) / (0.844, 0.314, 0.436) / 43.17 | ftl_univ_03_spotvolume_01 460.1..479.4, 67.4..72.4, -341.4..-315.4 | GettingStarted; "Shingo is going to film you following Reda to the Chan Center"; ChallengeIndex 3 |
| ftl_univ_01 | Rob Dyrdek - Follow | 13 | 50 m | 1 (0x3F1E) | (136.03, 64.07, -226.74) | (131.63, 139.67, -223.71) / (0.370, -0.930, 0.0) / 77.70 | ftl_univ_01_spotvolume_01 23.4..42.9, 46.3..51.3, -229.6..-215.3 | Pro; IntroPresentationEvents (5,69,92) |
| ftl_indu_01 | Mike Carroll - Follow | 11 | 50 m | 1 (0x4032) | (-78.18, 13.10, -285.36) | (-79.11, 13.99, -288.94) / (0.612, 0.042, -0.790) / 21.73 | ftl_indu_01_spotvolume_01 -452.7..-439.2, 1.6..6.6, -312.0..-299.5 | Pro; IntroPresentationEvents (5,69,93) |
| ftl_indu_02 | Lizard King - Follow | 25 | 50 m | **2** (0x40C5, 0x40D4) | (190.79, 24.39, 141.68) | (194.36, 10.81, 85.87) / (0.966, 0.090, -0.029) / 32.22 | ftl_indu_02_spotvolume_01 + **ftl_indu_02_barriervolume_01** | Pro; "stay clear of Deer Man of Dark Woods" (second competitor); VisualIndicators differ (key F4F7728CEA0DC79B) |
| ftl_dwtn_01 | Chris Haslam - Follow | 3 | **40 m** | 1 (0x3D89) | (-223.27, 48.96, -183.76) | (-221.43, 50.01, -194.81) / (-0.941, -0.137, 0.309) / 53.18 | ftl_dwtn_01_spotvolume_01 -372.6..-356.7, 7.6..12.6, 656.7..669.4 | Pro; IntroPresentationEvents (5,67,90); global spawn record has two locator pointers |
| ftl_ind_01 | Mike Carroll - Follow | 104 | 50 m | none | none | camera disabled | none | test / cut record ("The guy will actually stand still. Good luck!") - ignore in the career |

AI lines per mission: `miscload.big` `data/content/aipaths/AIPATH_Challenge_ch_<id>.rx2` (univ_01: 5 paths single
chain; univ_02: 7 paths single chain, serials 11,2,3,7,8,9,10; univ_03: 10 paths, one off-chain, 2 branch tables;
indu_01: 7 paths, 4 heads; indu_02: 6 paths, 12 branch tables; dwtn_01: 21 paths, 7 heads). The global spawn record
`Hash_555C505A36C3353A` (tGlobalSpawnCharacterInfo) places the sign-up host character at the challenge locator.
`Competitors` entries (0x3FAA, ...) are pointers into the collection blob: decode them (they should name the AI
character / ai_characters records and maybe their path filters) - not decoded yet.

## 3. Retail FTL challenge flow (RECOVERED, objectives_shared stategraph; full listing `research/private/ftl/objectives_shared_flow.txt`)

Handler path = `challenges/objectives_shared/<state>/<event>`, Lua hash in brackets.

1. `initial/stateenter` [d46aac74]: `ChangeState('pin_player')`.
2. `pin_player/stateenter` [3ddda5ce]: `Online.GetLocalPlayerID`, `Challenge.GetChallengeType`, `AI.PinAI(LocalPlayerID)`,
   `Pause.DisablePauseMenuAndBackpack`, `SessionMarker.DisableUseSessionMarker`, -> `make_objectives` (then the
   challenge-asset load: `wait_for_assetload` [eaa868e6 / 54dc9fdf] `ChallengeAsset.ActivateChallengeAssetLoadScreen`
   with a Transition type, `IsChallengeAssetLoadComplete`, `DeactivateChallengeAssetLoadScreen` -> `spawn_player`).
3. `spawn_player/stateenter` [b89b9e9b]: `AI.EnterAiBasedChallenge()`, **`AI.SpawnAIAtLocation(FilmAIID, StartLocation, FilmAIID)`**
   -> `check_ai` (or `countdown`).
4. `check_ai/stateenter` [74175b1c]: `Entity.DoesSkaterExist(FilmAIID)`, **`AI.PinAI(FilmAIID)`** -> `countdown`, else
   `wait` (`wait/stateenter` timer 0.25 s, `wait/timerexpired` -> `check_ai`).
5. `countdown/stateenter` [3f374581]: `Pause.EnablePauseMenuAndBackpack`, `HUD2.SetActiveGroup`, show ObjectiveHUD,
   `VisualIndicators.ClearAllIndicators` + **`VisualIndicators.AddIndicator(group, VisualIndicators)`** (the endpoint
   arrow and trail group are created HERE, i.e. visible from the start - matches the user's correction),
   **`AI.RepositionAI(LocalPlayerID, StartLocation | AltStartLocation, LocalPlayerID, true, 1.0, false, SpawnOffboard)`**
   (player; AltStartLocation only when AllowAltStartLocation), "Anywhere restart" path (`Teleport.TeleportLocalPlayerToSessionMarker`),
   `SessionMarker.SetSessionMarker`, `Challenge.CloseLoadingScreen`, `ChallengeTimer.AddCountdownTimer(0.0)`,
   **`AI.RepositionAI(FilmAIID[i], StartLocation, FilmAIID[i], false, 0.0)`** (each leader; third argument is the
   position index into the location - see 6.2), **`FollowTheLeader.SetActorIDs(FilmAIID, 1.0)`**,
   `HUD2.Show(DistanceMeter,true)`, `HUD2.SetupDistanceHUDData(group, FTLMaxFollowDistance, FollowTheLeader.GetDistance())`,
   `FollowTheLeader.StartDistanceUpdates(Name)`.
6. `countdown/teleporttransitionfinished` [6a0888e8]: photo/film HUDs (ABD / DPO, not FTL), `Challenge.CloseLoadingScreen`,
   **`ChallengeTimer.AddHUDCountdownTimer(CountdownDelay)`** (the 1.5 s pre-start countdown), restart speech,
   `Objectives.SetEvaluationStatus(..., true)`.
7. `countdown/timerexpired` [3eab71e2]: `HUD2.StartCountdown`, film timers (not FTL), **`AI.UnpinAI(LocalPlayerID)`,
   `AI.UnpinAI(FilmAIID)`, `AI.StartPath(FilmAIID)`** - the leader starts riding only now -,
   `Objectives.ActivateChallengeStartObjectives`, `SetEvaluationStatus(true)` -> `challenge_running`.
8. `challenge_running`:
   - `stateenter` [6f2b6acf]: `SessionMarker.EnableUseSessionMarker`, `Challenge.NotifyChallengeRunning`.
   - `triggerentercollision` [fcc98125]: player volume / boundary handling; when **competitor index 1 (the leader)
     enters FTLEndVolume**: `AI.PinAI(leader)`, `HUD2.Show(DistanceMeter,false)`,
     `FollowTheLeaderRemainingTimer = ChallengeTimer.AddHUDCountdownTimer(10.0)`, `HUD2.Show(TimerHUD,true)`,
     `HUD2.StartTimer` (ported).
   - `triggerexitcollision` [479f4690]: left the challenge boundary -> speech, `AddCountdownTimer(OutOfBoundsTime)`,
     `ShowCentralMessage(ReturnToChallengeArea)` (FTL: no boundary volume authored).
   - `timerexpired` [8e808004]: result selector, time-up / out-of-bounds central messages, `AI.RepositionAI(player, StartLocation, ...)`
     on out-of-bounds, fail / reset objectives (the FTL 10 s timer lands here -> Lose).
   - `objectivecomplete` [1be6df06] / `allobjectivecomplete` [7c2a044f]: speech, `Effects.StartKilledItEffect`,
     KilledItHUD, result selector -> `challenge_cleanup`.
   - `objectivefailed` [94c965c0], `wipeout` [1c3139cb] (fails objectives only when the challenge disallows bails),
     `usemarker` [90ec398f] (**`AI.SpawnAIAtLocation(FilmAIID, StartLocation)`** + reset objectives on session-marker use
     -> this is ResetAILinesOnPlayerUseSessionMarker: the leader is respawned at the StartLocation, not rewound on his line),
     `linetimer*`, `leftobjectivescoringboundary`, `didnotgetenoughpoints` (other families).
9. `challenge_cleanup` -> `end_options/stateenter` [9016fb36] (end screen; ported - see FTL_MISSIONS_GUIDE section 4),
   `end_options/hudcontinue` [fa126342]: `Broadcasters`, `Pause`, `ChallengeSpeech`, `NIS`, -> `complete`;
   `end_options/hudretry` [b595b733]: ..., `AI`, -> `restarted`.
10. `complete/stateenter` [07dd7db2]: unload AI path ("Challenge is now done unloading AI path"), HOM, objectives,
    timers, HighlightReel, HUD2, VisualIndicators, SessionMarker, Pause, ChallengePresentation, Challenge cleanup.
    Then the progression completion action runs (section 5).

Run `tools/mission_data/stategraph_flow.py` for the states not quoted (make_objectives, restarted, challenge_cleanup,
intro NIS, etc.) and port the FTL-relevant ones handler by handler.

## 4. Sign-up system (RECOVERED from TU3 + data; port status in brackets)

- Data per challenge: global `Location` / `MapStartLocation` (the sign-up locator), SignupExtent
  (Hash_8022BA64CB8E431D, passed to GenerateLocationActivityBBox; 40 when not positive) [bundled as
  signup_half_extent], `SignUpIndicator` ribbon_indicator (`follow` for the GettingStarted FTLs, `pro` for the Pro ones)
  [not drawn], sign-up camera fields (section 4.3) [bundled S3MIS013], `IgnorePrereqForGlobalStart`, prerequisites.
- `Sk8::Challenge::cChallengeSignUpManager` (ctor 82D522F8, vtable 0x82327C98):
  - `GameLoad` 82D52758, `GameUnload` 82D527E8, `Reset` 82D527F0, `RegisterSubController(ISignupSubController&, bool)` 82D528A8
    (sub-controller list at +7928..+7932, a second list at +8200..+8204), `AddActivity` 82D52948, `RemoveActivity` 82D52A10,
    `ReevaluateActivityPrereqs` 82D53F70.
  - `PerformBBoxTests(cTriggerTester*)` 82D53B38 (player inside a sign-up box), `SetupDPadUpHUDDataFromColliding` 82D52EC0,
    `HideDPadUpHUD` 82D52FC8 (the "D-pad up to sign up" prompt) [port: EntryController + actionoverlay2].
  - `IsAllowedToSignup()` 82D53058: activity controller (+4) vtable+4 AND every sub-controller at +7928 vtable+16 AND every
    entry at +8200 vtable+16.
  - **Start sign-up 82D52D68** (symbol says PlayerDeclineChallenge - wrong): if IsAllowedToSignup: +8480 = 82D53E50(activity),
    +8481 = flag (r5), +8476 = activity, **state +8472 = 4**, clear byte +8776 of the object at +7908, send event hash
    0x7949DAC1 (param 1) through the broadcaster at +7924, call every sub-controller vtable+20 (OnSignUp(activity)),
    HideDPadUpHUD.
  - `PlayerAcceptChallenge` 82D52C98, (real) decline elsewhere in 82D52C98..82D52D68 - verify names by behaviour.
  - Update 82D531A0: runs while byte +7893 == 1, calls 82D53B38-style tests, then switches on state +8472 (1..13, jump
    table at 0x82D531F4); state 1 resets the activity fields and, when allowed, goes to 3; state 13 = pending auto sign-up
    (section 5.2). A second classifier 82D53140 treats states 4..13 (table 0x82D53168) as "busy".
  - FE: `FrontEndState_SignUpPoster` (OnLeave 82608F58), `SignUpPosterCmdTranslator` natives (GetTitle / GetSubTitle /
    GetBody / GetTime / GetSignUpMissionType / Path / ChallengeTypeName / IconName / GetTeleportTitle / GetSignUpHasStats /
    GetSignUpOption / GetNumSignUpOptions / SetSignupSelection / HasTutorialNIS / GetTutorialNISHalName / IsBettingChallenge /
    HasEnoughForMinBet, 825B7338..825C1FE8) [port: MissionEntryScreen over challenge/challenge_signup]. Note
    `GetTeleportTitle`: the poster knows about a teleport (5.3).
- 4.3 Sign-up camera: `SignupCameraEnabled` A972EAEFC6C106B6 (bool), `SignupCameraLocation` B4F74CB7A94FC13B (vec3),
  `SignupCameraDirection` D94A3802549310F3 (unit vec3), `SignupCameraFOV` 9BAF23F097645AB2 (degrees) - challenge global
  data; 56 University challenges have one. [Port: S3MIS013 + held while the poster is open.] RECOVERED: the poster itself
  asks for it once it is up (825EDCE8, message cMsgChallengeCamera 95A7A8D8) and takes it back when it goes; the camera's
  handler (827A0E90) cuts to it, without a blend, and GetFOVY (827A0DD8) returns the FOV as it is: vertical degrees.
- Lua side: `FrontEnd.OpenSignUpPoster` 82854570 exists but no shipped Lua calls it; the normal flow is native.

## 5. Auto sign-up (RECOVERED)

5.1 Script side: completion scripts call `SignUp.SetAutoSignUp("<challenge>")` (13 handlers; table in
`research/FTL_MISSIONS_GUIDE.md` section 7; regenerate with `tools/mission_data/autosignup_chain.py`):
Skate School `tut_sksc_01 -> 02 -> 06 -> 03 -> 04` (event `initial/hudcomplete`), the Skate School exit prompt resolver
`tut_sksc_basic/prompt_skateschool_exit/hudyes` (Lua ea49d844, conditional on career flags CompletedFirstFTL /
CompletedFirstPhoto / CompletedFirstFilm / CompletedSecondFTL / CompletedMovingTutorial ...: resumes the chain),
University `ftl_univ_02 -> photo_univ_08 -> film_univ_05 -> ftl_univ_03 -> film_univ_09 -> film_skpk_univ_01`
(`initial/stateenter`; film_univ_05 continues to `trigger_baton_pass`, ftl_univ_03 to `trigger_reda_leave` - NIS
states), milestone_1 / press_milestone_1 -> `photo_anyw_11`, public school exit resolver (Lua 032f8d8b: photo_univ_05,
hom_univ_04_sp, hom_univ_02_sp, otl_univ_01 by flags CompletedFirstThrasher / CompletedMeatTrain / CompletedClockHoM /
CompletedChanOTL). The completion scripts also set those `Completed*` flags on the career table (`SETTABLE` on the 5th
handler argument) - port them as career state; the resolvers read them.
The user's Xenia captures confirm: PCU Tour -> Continue -> Get Your Trick On poster; Get Your Trick On -> This Is How We
Do It; This Is How We Do It -> Shingo's Turn.

5.2 Native side:
- `SignUp.SetAutoSignUp` binding 827C4C80 (registration entry 0x82311550 in the `SignUp`/progression table, next to
  SendMessage / Show101 / UnlockTier / ActivateAction): skips when 82743FC0() is true (likely online / party play),
  hashes the name string (82B73AC0), takes the sign-up manager from upvalue -10004, calls **82D52E58**.
- 82D52E58 (`cChallengeSignUpManager::SetAutoSignUp`, unnamed): looks the activity up by hash through the activity
  controller (+4, vtable+20); if found: **state +8472 = 13**, +8476 = activity, +8480 = +8481 = 0.
- Update state 13 (82D53860): when `IsAllowedToSignup()` AND the object at +7912 vtable+24 returns false (not busy -
  identify it: probably the challenge / FE / presentation manager), call **82D52D68(activity, 0)** = the same start
  sign-up as pressing D-pad up (state 4, OnSignUp to sub-controllers, poster).
- So the poster opens as soon as sign-up becomes allowed after the challenge has completed and the end screen closed;
  nothing waits for the player to walk there. The move to the challenge's sign-up (user: "it sends you off") and the
  sign-up camera come from the sub-controllers / poster state - recover which one teleports (look for `GetTeleportTitle`,
  the teleport manager `cChallengeTeleportManager`, and what OnSignUp does in each registered sub-controller).
- Persistence: the pending state lives in the manager; check whether a save stores it (career save / SKATER.P) or
  whether the exit-prompt resolvers (ea49d844 / 032f8d8b) rebuild it after a load.

5.3 Current port (partly working, user test failed - section 7.1): exporter keeps `SignUp.SetAutoSignUp` from
`initial/stateenter` completion handlers (and now any single terminal ChangeState) [`prepare_district.py`];
`CareerProgression` stores it (`auto_signup_`, `take_auto_signup`); after the end screen's Continue
`tools/deck_viewer/main.cpp` teleports to the challenge (`MissionHost::teleport_to`) and calls `map_signup`. Replace the
Continue hook with the native model: a pending auto sign-up state in the host that opens the poster when "allowed"
(no active challenge, end screen closed, no FE / loading), persisted with the career.

## 6. The leader skater (spawn, ride, animation)

6.1 Data: lines from `AIPATH_Challenge_ch_<id>.rx2` (tAIPathData 0x00EB0014): per node position, velocity (m/frame),
compressed board / skater quaternions, frames, event (1 trick, 2 marker), flags (0x04 air, 0x08 off board, 0x01 switch),
ext (scorable trick id at +0x24, spin +0x26, flags +0x27, ext vectors). Route = chain; branch tables for univ_03 / indu_02.

6.2 Spawn position (user: retail Reda is AHEAD of the player). RECOVERED script: the leader is spawned with
`AI.SpawnAIAtLocation(FilmAIID, StartLocation, FilmAIID)` and repositioned in the countdown with
`AI.RepositionAI(FilmAIID[i], StartLocation, FilmAIID[i], false, 0.0)`; the player with
`AI.RepositionAI(LocalPlayerID, StartLocation, LocalPlayerID, true, 1.0, false, SpawnOffboard)`. In the Skate 2 rewrite
`RepositionAI(player, location, posID = player, repositionMarker, transitionTime, setCamera)` ->
`cChallengeTeleportManager::TeleportPlayer` -> `TeleportPlayer { location, pos_id }`: the third argument is a
**position index inside the location**. So `ftl_univ_02_startlocator_01` (tLocationData, arena record 0x00EB0009 in
`missions.big` `ftl_univ_02/cSim_Global.xsf`, asset 7A81C86ACAE149E4, offset 2384) very likely holds several positions:
index 0 = the local player, the leader's id = the spot ahead of the player. Decode the full tLocationData record
(count + per-position matrices) and `cLocationManager::GetLocationInfo` 0x82910CE8 / the S3 `AI.RepositionAI` binding
8284A950 / `SpawnAIAtLocation` 8284A248 to confirm, then spawn the leader at that position (the port currently starts
him at the chain head, 0.94 m beside the player). Also confirm how `AI.StartPath` (8284A708) chooses the path and node
(nearest node of the challenge lines to the spawn? AIPathID filter?) - the leader must join his line from the spawn
position, and he must stay **pinned through the countdown** (PinAI in check_ai, UnpinAI + StartPath at countdown expiry).

6.3 Riding: retail AI skaters are full physical skaters driven by `Sk8::AI::AIController` / `PathController`
(PathController 0x3C0 bytes, vtable 822FBA1C; Update 8246FA30; GenerateTrickIntents 8246A2E0; CheckForImpendingTrick
824691A0; AdvanceAndBranch 8246D3C0; FindNewPath 8246C7F8; UpdateRubberBanding 0x824bfa00 in S2 numbering; physics
`Skateboard::UpdateAIPathFollowing` 0x82b35fe8 S2 / PhysState_FollowPath 105) feeding intents into the same
skater / board / animation stack the player uses. The port plays the line kinematically (time playback + a few clips:
ride idle, push strokes, ollie / flip pops by scorable name, air grab cycles) in
`tools/deck_viewer/living_world_system.hpp` (`AiSlot`, `ai_trick`, `ai_locomotion`). **Full parity = the leader
animated by the real skater graph**: every recorded trick (flips, shuvits, grinds bs_50_50 / bs_nosegrind / bs_5_o /
fs_crook, ground grab gnd_bsgrab, powerslide fspowerslide, revert fsrevert, manuals), pushing, carving / lean, landing,
off-board walking for serial 10's 31 off-board samples (flags 0x08), switch / fakie stance (flag 0x01), bails if any,
board flip animation and the finger / hand poses. Plan:
- Recover the AI intent pipeline in TU3 (S3 addresses of PathController, AIController::OnUpdateActionGraphIntent,
  FollowPathMove) using the S2 rewrite `crates/skate2-core/src/ai/*` as the map (`docs/ai/README.md` lists 85
  PathController functions).
- Decide with the user whether the leader should run a second instance of the player's skater stack (graph skater +
  physics, as in `tools/deck_viewer/main.cpp`'s `graph`, `lab`) driven by recovered intents (true parity), or the
  kinematic line with the recorded board / skater quaternions plus the action graph for the body animation (cheaper,
  closer than now). Ask before committing to either.
- Whatever the drive, the animation must come from the retail graphs / clip banks (`private/stock/data/anim/OnBoard.abin`
  etc. are produced by the retail animation pipeline - check the manifest) - no invented clip substitutions.

6.4 Model / host: Reda `private/npcs/leaders/giovanni_reda.s3skater` (convert_fingers.py; scripted-external). Other
leaders: HostCharacter 13 (Dyrdek), 11 (Carroll), 25 (Lizard King), 3 (Haslam) + the second ftl_indu_02 competitor
(Deer Man): map HostCharacter / Competitors -> recipe names (character-spawns.json / skater collections) and convert
each. The standing sign-up host at the challenge locator (global spawn record) is not spawned by the port.

6.5 Resets: `ResetAILinesOnBail` -> ? (find the native consumer of the local-data flag); session marker ->
`usemarker` handler respawns the leader at StartLocation via `AI.SpawnAIAtLocation` (RECOVERED) - replace the port's
"rewind to link start" (PROVISIONAL) with that.

## 7. Bugs from the user's latest playtest (fix first)

7.1 **No auto sign-up of Get Your Trick On after PCU Tour on a save where PCU Tour was NOT completed** (user ran it).
Debug the chain end to end with logs: bundle used (`--mission-bundle private/missions/University-auto.s3mission` vs the
default S3MIS011 `University.s3mission` - the default has no auto sign-up / camera; regenerate the default as S3MIS013
with `python -B tools/mission_data/prepare_district.py --catalog private/mission-data-endpoint --out private/missions/University.s3mission`
once verified), `CareerProgression::complete` true?, action `ftl_univ_02_complete` present in `actions_` and not in
`fired_` for that save (career_start activates it; check the SKATER.P / career-progress restore), `auto_signup_` set,
the end screen Continue path reached, `teleport_to("photo_univ_08")` not throwing (available? start?). Then move to the
native model of section 5.2.
7.2 **Reda spawn**: section 6.2.
7.3 **Endpoint arrow rotated 90 degrees about the vertical axis** (lies flat, points the wrong way): fix the transform of
the retail spline (indicator_spline.hpp / main.cpp endpoint block) from the native path: AddLocationIndicator 0x82D4F0B0,
Spline::InitFromSplineHeader 0x827B0490, SplineIndicator::SetLocalToWorldMatrix 0x827B14E0, SplineIndicator::Update
0x827B1B70, location matrix of `ftl_univ_02_vi_01` (X ~(-0.707,0,-0.707), Z ~(0.707,0,-0.707), T (170.958, 66.938,
-178.542)). Likely a row / column or axis-order mismatch; do not hard-code 90 degrees.
7.4 Sign-up poster description truncated to its first line (PCU Tour shows "Now that you are back on your board,").

## 8. Remaining parity list (after section 7)

1. Countdown parity: pin player + leader, 1.5 s HUD countdown (`hud2/hudcountdown`?) before StartPath; distance meter
   from the start; `FollowTheLeader.SetActorIDs` distance between base positions (cTriggerTester) - port uses roots.
2. Leader FTLEndVolume entry: real volume test (`triggerentercollision` with competitor index 1) instead of route end.
3. `complete` state cleanup, end_options continue / retry handlers (NIS, Broadcasters, speech), pause behind the end
   screen, FE sounds (`challenge_success`, `FE_SOUND_RESULTS_SCREEN`, timer tick event 0xA2855FF0ABBBE111,
   `Audio.PlayGenCentralMsge`), central-message hold time (PROVISIONAL 3 s).
4. Follow trail exact shape / fade (DynamicIndicator Update / Render), SignUpIndicator ribbons over sign-up spots.
5. Auto sign-up chain completeness: hudcomplete tutorial handlers, the two conditional resolvers, Completed* flags,
   NIS states trigger_baton_pass / trigger_reda_leave (`NIS.*`, IntroNIS / IntroPresentationEvents data).
6. The other FTL missions: per-mission leader model, branch tables, multiple competitors (ftl_indu_02), barrier volume,
   their VisualIndicators, sign-up cameras, intro presentation events.
7. Keep `tools/installer_manifest.json` current: mission bundle (S3MIS013 producer), `miscboot.big`
   content/textures/vitextures.rx2, tu3-mapped.bin used_by, any new leader models.

## 9. Done means

From a career where PCU Tour is not completed: walk up to the sign-up -> D-pad up -> poster from the authored sign-up
camera -> accept -> player at the StartLocation, Reda pinned AHEAD of the player at his location position, distance
meter, objective card, endpoint arrow and trail visible and correctly oriented -> 1.5 s countdown -> Reda starts his
line and animates every recorded trick with the retail skater animation -> follow -> Reda reaches the end volume (10 s
timer) -> player enters -> "Challenge Complete!" -> "Stomped!" -> A Continue -> Get Your Trick On's poster opens by
itself (moved there, its own sign-up camera) -> the chain continues to This Is How We Do It and Shingo's Turn (with the
baton-pass presentation). Screenshots / logs for every step, evidence labels in research, manifest entries, a HANDOFF
checkpoint, no commit.

## 8. Mission chain work log (Claude, 2026-11-03), PCU Tour -> Shingo's Turn

8.1 Start locators (RECOVERED data, INFERRED slot roles)
- `tools/mission_data/export.py` exported EB0009 location records only from `ftl_*` arenas. Every non-FTL challenge
  therefore spawned at its sign-up locator, and players saw "backwards" spawns. The filter is gone: every missions.big
  challenge arena is exported (3051 locators, 335 groups); `mission_local_starts` is now 49.
- objectives_shared `spawn_player` (RECOVERED): `AI.RepositionAI(LocalPlayerID, AltStartLocation | StartLocation, ...)`,
  else `Teleport.TeleportLocalPlayerToSessionMarker()`. Photo and film challenges also `SpawnAIAtLocation(FilmAIID,
  StartLocation)`.
- Slot roles (INFERRED from layout): FTL uses slot 0 for the player and the locator itself (= slot 1) for the leader.
  Photo and film locators have one slot, the camera AI, about 3 m from the locator and facing
  across it. The player stands on the locator position with slot 0's heading: the camera starts behind the skater.
  The user rejected both the plain locator heading and the slot position. `prepare_district.py` encodes this rule.
- SUPERSEDED 2026-12-22 (CAREER_STORY.md section 49): TU3 puts the player on slot 0 of every place, and a recording of the real game
  shows him there (photo_univ_05). The one slot of a photo or film challenge is his, not the camera AI's. The table is the old rule.

| Challenge | Locator base (pos, yaw) | Slots | Player uses |
|---|---|---|---|
| ftl_univ_02 PCU Tour | (310.1, 74.1, -439.3), -75 | 0: (312.7, -441.0), -75; 1: base | slot 0 |
| photo_univ_08 Get Your Trick On | (168.5, 63.9, -164.0), 105 | 0: (171.4, -164.8), -75 (photographer) | base pos, -75 |
| film_univ_05 This Is How We Do It | (85.2, 64.9, -143.7), 0 | 0: (85.2, -140.7), -180 (filmer) | base pos, -180 |
| ftl_univ_03 Shingo's Turn | (118.1, 64.2, -231.4), 45 | 0: (115.3, -232.8), 45; 1: base | slot 0 |

8.2 Auto sign-up: works on a first completion. User playtest `usertest7`: PCU -> Get Your Trick On -> This Is How We Do
It. The one-shot career action does not refire on a replay (INFERRED retail behaviour). A held A cannot accept the
poster: the edge latch syncs on the Continue tick.
8.3 Fail rules:
- There is no loss by distance (FTL_BAIL_AND_RESPAWN.md 8); the one of 1 s beyond FTLMaxFollowDistance is only in the fallback without the
  retail scripts.
- The 10 s FTLEndVolume timer is RECOVERED.
- The distance meter text refreshes on every fifth 60 Hz update (826648D0, RECOVERED 2026-12-26).
8.4 Leader animation (INFERRED): the leader is rooted in the line's recorded skater quaternion. Its board follows the
recorded board quaternion with a riding rest offset, and the pop `_A` clip is time-fitted to the line's air time.
This fixed the fold-over, the dark catch and boards on edge. Known gaps: body upright on banks; grind and slide leaf
clips approximate; the Shingo's Turn leader model is still Reda (HostCharacter mapping not ported).
8.5 Map: completed challenges go to the Completed listing (map_listing completed predicate).
8.6 Evidence: `work/ftl-claude-verify-20261103/` (chain3, anim4, fix4, range, usertest5-7).
8.7 Objective VisualIndicators (S3MIS016)
- Kind 0, type 3297556becb605e2: a ribbon_spline at a locator. In the data this is the same 47-segment arrow shape as the
  FTL endpoint. 545 such indicators are packed per objective and drawn with the trail strip while the objective is open.
  The draw style is HOST.
- Kind 1 (RECOVERED record): raw[0..4] = 1, raw[8..12] = locator id (`film_univ_05_vi_02`), raw[16..24] = the GUID of an
  EB0021 spline record in the challenge's own arena (`content/missions.big` `data/content/missions/<id>/cSim_Global.xsf`;
  the arena is section-compressed and decoded by the export). film_univ_05 objective 1 ("Grind The Second Ledge"):
  GUID 2C701707002600AB, header flags 2, one world-space cubic from (83.527, 64.546, -192.613) to (83.527, 64.546,
  -217.542). That is the ledge edge, and it is the retail glow.
  - Pipeline: `export.py` `spline_records()` now writes `mission-splines.json` with all 236 splines across 73 groups,
    including spline-only arenas (fixed after the earlier 234-row export missed two referenced records). The earlier
    University package resolved 66 spline indicators from its incomplete catalog; that is not archive-wide coverage.
    `prepare_district.py` packs resolved records as S3MIS016 indicator source 1 with their segments. The viewer draws
    them with the trail strip while the objective is open; draw style is HOST.
  - Unresolved: some kind-1 GUIDs (tut_skpk_01 2C7017070024007D...) are not in the challenge arena; the warnings in
    University.json list them.
  - Indicator objective indices count only challenge_objective records (an off-by-one with groups was fixed).
- Tools: `skate3_big_grep hex:<bytes>` searches binary data; the signed/unsigned byte compare is fixed. The HOST capture
  flag `--fixed-camera x,y,z lx,ly,lz` was added. Evidence: `work/ftl-claude-verify-20261103/film/ledge-200.png`.
- Test helper: `--mission-inspect <id>` now opens a challenge that the restored career has unlocked.
8.8 Follow-ups from the playtest (2026-11-03)
- Challenge map: the Active and Completed listings were built once at startup (`populate_map`, main.cpp), before the
  save restore and before any completion. They are now rebuilt whenever the completion count changes and on the
  first frame.
- Indicator shapes (visual_indicators_sk82 arrows): INFERRED 90-degree turn about local Y, (x, y, z) -> (-z, y, x), so
  the shape faces the locator's +X. The PCU end arrow by the clock tower (ftl_univ_02_vi_01, yaw 135, +X to the
  south-west) now faces the arriving skater (`work/ftl-claude-verify-20261103/arrow/sw-250.png`). SUPERSEDED (2026-12-28,
  CAREER_STORY.md section 76): 0x827B14E0 takes the locator's matrix as it is; that arrow turns to the camera (header bit 0).
