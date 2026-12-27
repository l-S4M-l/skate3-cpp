# Party Play (TU3) in the native port

Branch `party-play` (2026-11-14). Labels: **R** = RECOVERED from TU3 code or data, **I** = INFERRED, **P** = PROVISIONAL / HOST
(the port's own stand-in, not TU3). TU3 addresses are from the partial-symbol IDB (`research/private/tu3/symbols/sk83_tu3.i64`,
worked on a copy: `sk83_tu3-partyplay.i64`, batch tool `research/private/tu3/symbols/partyplay_run.ps1` + `partyplay_find.py`,
outputs under `research/private/tu3/symbols/partyplay/<name>/`).

## 1. How TU3 runs Party Play

- **R** Menu: SinglePlayer > Party Play is FE state 31 (`partyplay/partyplay`, crossbar row 0x8261C57C). `ReceiveInput`
  0x8260F0B8: page 0 players 2..4, page 1 each player's skater (the marquee list 0x830C1220: leaf `characters_marquee` with
  Hash_95E4332C22316FF9 and Hash_9A19F602E62EC9E0 set), page 2 the event, page 3 the location, A: 0x8260F838 sets GM_PartyPlay
  and starts that challenge in its world. Port: `assets/src/pause_submenus.cpp` PartyPlayScreen (2026-10-30), lists now read at
  run time (pause_menu_host.hpp `load_skaters` from db.big, `party_play::locations` from the challenges + missions.big).
- **R** The four events are challenges with a Lua stategraph (db.big `challenge_stategraph`), lists from ChallengeAIManager
  0x82518E50 by challenge type (0x82565B28), with three skipped keys (0x82565CF8):

  | Event | Type | Graph | States | Challenges (base game) |
  |---|---|---|---|---|
  | 0 Spot Battle | 53 | spot_battle | 14 | ots_*_ol (31) |
  | 1 S.K.A.T.E. | 4 | skate | 25 | skate_* (8) |
  | 2 Hall of Meat | 33 | hall_of_meat | 14 | hom_* |
  | 3 1-Up | 32 | 1up | 21 | 1up_* |

- **R** Handlers are `Attrib::Blob` Lua 5.1 chunks (big-endian, 4-byte size_t, float numbers) defining `h_<KEY16HEX>`, called by
  `cMessageHandler::ExecuteScriptedHandler` 0x82D06DF8 from 0x82D05D38 ("global" state first, then the current state) with
  `(self, message, vars, globalvars, extra)`. ChangeState is the closure 0x82D05F10 (queues cEventChangeState); 0x82D05980 runs
  stateexit / stateenter and does nothing for the same state.
- **R** Timers: `cChallengeTimerManager::AddTimer` 0x82D57B20 (frames = (int)(seconds * 60), ids from a counter); `Update`
  0x82D57960 fires `timerexpired {TimerID}` when frames <= 0, checked before the decrement.
- **R** GameMode enum: SinglePlayer 0, OnlineChallenge 1, PartyPlay 2 (BindEnum table, `missions/src/challenge_enums.inc`). In
  PartyPlay the graphs take their "online" branches: `Online.GetNumOnlineSkaters` = the players, `Online.GetSkaterName(i)`,
  `Online.GetLocalPlayerID` = GameInputManager vt+32 (the input player), set by `ChallengeManager.SwitchCamera` /
  `Online.SwitchCamera` (vt+40).
- **R** `GameModule::ResetGame` 0x826D7070 creates `Sk8::PartyPlayUI` (ctor 0x8289AEC0) for GM_PartyPlay; its Hermes handler
  0x8289B0B8 takes message 1221864495 (`ChallengeManager.SetPlayer`: mPlayerIndex, controller) and shows that player's skater.
  Loading: `PartyPlayLoadingState` 0x827086B8 (HUD group "partyplay_challenge").
- **R** Ready screen: `FrontEnd.OpenPressADialog` 0x828545D0 pushes FE state 32 (`partyplay/partyplay_start`, +60 player, +64
  round); `FEPartyPlay.GetRoundText` 0x825BACB0 (ID_PARTY_PLAY_ROUND) and `GetPlayerReadyText` 0x825BAD18
  (ID_PARTY_PLAY_PLAYER_READY). **I**: A closes it and the challenge gets `hudcomplete` (the graphs wait for it in round_setup /
  prepare_follower / countdown).
- **R** Teleports: `AI.RepositionAI` 0x8284A950 -> `cChallengeTeleportManager::TeleportPlayer` 0x82D54C90: with a transition time
  > 0.001 the requests are queued behind one FadeOut (t * 0.5), moved when it ends, then 30 updates and a FadeIn (t * 0.5)
  whose end sends one `teleporttransitionfinished` (section 7);
  `TeleportPlayerNow` 0x82D550A8. `skaterteleportcomplete` (kind 419471395) comes from `PhysOutModule_MissionSystem::Update`
  0x82DF18B0 when the skater was teleported. **I**: not for a player teleported again to the same locator in the same graph
  state entry (`ChallengeRuntime::state_entries`): spot_battle / hall_of_meat's countdown re-teleports everyone on every
  skaterteleportcomplete (it would never end), while 1up's setup_run waits for one from every competitor, including those
  already standing at the waiting spot (an earlier "not when already there" rule stalled 1-Up with 3+ players).
- **R** Trigger volumes: Lua sees `tTriggerVolumeInstanceID` (+8 u64) as a 16-digit lowercase hex string, in `self` fields and
  in `message.VolumeID`. Volumes and locators are in missions.big mission groups (Sim streams 0x00EB0019 volumes, 0x00EB0009
  locations): `assets::load_mission_spatial_index` reads all 401 groups (+70 DLC) in about a second.
- **R** Results: `FrontEnd.Results_SetPlayerData` 0x82854CD8 -> 0x825ECA28 writes 76-byte rows; the HUDComponents natives
  (`HUDComponentsCmdTranslator::Initialize` 0x8265B870) read them: `Results_GetLeaderboardDataBlock` 0x8265E950 (8 items a row:
  rank, int as text, float, +38 string, time, local, row index, name), `Results_GetNumPlayers` 0x8265E888,
  `Results_GetThrowdownType` (+2456; 2 for S.K.A.T.E.), column titles 0x8265F598. The versus results movie is
  `challenge/throwdownresults` (Mission.GetEndMissionThrowDownType 1 = 1-Up frames, 2 = S.K.A.T.E.; GetWinState; GetTitle;
  options A / B / X = slots 0 / 1 / 2).
- **R** End: spot_battle / hall_of_meat `leaderboard` state: Results_* then `SetEndChallengeOption` {Rematch 2, ExitPartyPlay 16,
  AdjustSettings 17} and `OpenContinueRetryDialog` -> `hudcontinue` / `hudretry`; skate `show_results` the same way. The 1up
  party branch calls only `Online.OnlineChallengeComplete` and `Online.LeaveGame` (Flow message 15).

## 2. The port

The Party Play screens (partyplay/partyplay, partyplay/partyplay_start) and their strings come from the "play" DLC pack
(`play_00000000.big`), read at run time like the other DLC front-end movies (pause_menu_host.hpp `load_movie` -> `dlc_fe_file`;
log line "FE movie source/screens/partyplay/partyplay from DLC ..."). Without that pack the port creates no PartyPlayScreen (not
tried without it).

| Piece | Where | Status |
|---|---|---|
| Lua runtime (TU3 chunk widening, cStateGraph order, timers, ChangeState) | `missions/src/challenge_runtime.cpp` | R, done |
| Challenge data from db.big + DLC (self / local / global data, refspecs, schema defaults) | `missions/src/challenge_data.cpp` | R, done |
| Natives (~230: Challenge, ChallengeManager, GameMode, Online, AI, ChallengeTimer, HUD2, FrontEnd Results, Skate, Trick, Teams, Random ...) | `missions/src/challenge_natives.cpp` | R / I per native (comments) |
| Headless game for the lab | `HeadlessPartyGame` in challenge_natives.cpp, `tools/challenge_lab` | P (test driver) |
| The game in the viewer | `tools/deck_viewer/party_play_host.hpp`, main.cpp `==== Party Play ====` | see below |
| Setup menu lists from the game data | pause_menu_host.hpp `load_skaters`, party_play_host.hpp `locations` | R lists; order: base by key, then DLC packs (matches retail; I packs, section 7) |
| Fades (challenge effects, faded teleports, FE loading fader) | `ChallengeFades` (challenge_natives.cpp), drawn by pause_menu_host `set_party_fade` | R (section 7) |
| Intro NIS (fly-through camera, grade, event banner) | party_play_host.hpp `start_nis` / `nis_take`, replay_host.hpp `nis_camera` / `nis_look`, trick_guide.cpp (ICE take), `HudSpotFoundScreen` (hud_spotfound.cpp) | R data / code, I timings (section 8) |
| Spot visual indicators (blue arrows) | VisualIndicators natives -> party_play_host.hpp `indicator_add`, drawn by main.cpp with `location_ribbon.hpp` | R (section 8) |
| Waiting players' ghosts | main.cpp `party_ghosts` (extra actors), DebugViewer `swap_with_extra_actors`; solid / knocked over: party_ghost_body.hpp | R look, P one simulated skater (section 8); R rules, H split simulation (section 12) |
| Countdown pin (AI.PinAI / UnpinAI) | party_play_host.hpp `pin_player`, main.cpp `control_tick` | R message, I neutral pad |
| Ready screen | `PartyPlayStartScreen` (pause_submenus.cpp), FE blur (normal floors) behind it | R natives, I A -> hudcomplete, I blur request |
| Central messages / timer | hud2/hudcentral, hud2/hudtimer (existing hosts) | R movies |
| 3-2-1-GO | hud2/hudcountdown, `HudCountdownScreen` (hud_countdown.cpp) | R movie / native, I count = whole seconds left |
| Leaderboard (scores, ranks, letters, turn) | hud2/leaderboardhud, `HudLeaderboardScreen` (hud_leaderboard.cpp), `ChallengeHud::Leaderboard` | R data / natives, I SetState order (section 6) |
| No career challenges in a party scene | main.cpp: no MissionHost with `--party-play` | I (GM_PartyPlay) |
| Versus results | `ThrowdownResultsScreen` (end_challenge.cpp) | R rows / options, I throwdown type from challenge type |

Two APT interpreter fixes the results movie needed (shared by every FE movie): (1) a frame action that sends its own clip to
the frame it is running on is not queued again (apt_renderer.cpp `queue_actions` / `run_action`): throwdownresults' constructor
does `mScreen.gotoAndPlay("intro")` from its root frame action, and re-running that action constructed the screen thousands of
times per flush (the game froze at the results); other gotos to the current frame still rerun its actions (core_menu). (2)
`String.slice` (FillData reads the letters with `"#5".slice(1)`; without it every strip showed 0 letters). The movie never calls
IntroComplete, so its input is live once open. Checked with `SKATE3_TEST_THROWDOWN=<frame>` (opens it with two rows) and
`SKATE3_TRACE_THROWDOWN=1` (natives, clip frames / labels): mcSkate1 at label "5" (frame 49) for 5 letters, screenshot.

Viewer host (party_play_host.hpp), **P** where noted:
- **P** One skater on show: at each `SetPlayer` / `SwitchCamera` the skater is swapped in place to that player's pro
  (`DebugViewer::replace_character`, the Free Play picker's way, marquee.big built at run time); each waiting player's spot is
  remembered. TU3 keeps one skater per player in the world.
- **P** Trigger volumes tested at the deck position; enter / exit sets reset for the skater when the graph changes state
  (**I** from cTriggerVolumeManager::ResetTriggerVolumeCollisionState 0x82DD7EB8 callers).
- Gameplay messages from the port's ScoreModule events: sequencebegin, aircompleted (first trick begun in the air; a bailed air
  sends Wipedout=1), sequencecomplete + objectivecomplete for enabled objective groups (1up_sequence_anywhere), wipeout /
  wipeoutalmostover / wipeoutover, skateroffboard.
- Hall of Meat: **R** `Trick.GetHOMScore` reads BailScoringOutData word 299 (PhysOut+60 +13532, see
  `ChallengeHOMManager::WipeoutOverMsg` 0x825694D8) = `WipeoutScorer::GetBoneScore` 0x82DAD448 + the bonus sum 0x82DADA30
  (written by `OutputBailData` 0x82DADC48). **P** The port gives the bone score only, from the existing `BailDamage`
  (UpdateBones 0x82DAE9A8 / DamageBone 0x82DAE6F0 over `scoring_wipeouts/default`); the bonus terms (moving-wipeout and drop time
  graphs, rotation 0x82DAD528, body tweaks, pedestrian / vehicle / DMO entity scorers) are 0. `bonesbroken`: **I** when a bone
  reaches BreakPart (the central 0x82DAF1D8 counts bones newly at level >= 4 into PhysOut+60 +208). Needs the profile's stats
  (`StatsFeed`) to be loaded.
- Fades are drawn (section 7); the intro NIS and its banner play (section 8). **P** NIS scenes with characters (the teams'
  dom_intro, 1-Up's 02_ProChallenge_Cardiel) and highlight reels are not drawn: they complete at once. Speech is silent.
- **P** The random numbers (`Random.GetRandomNumber`) use a fixed-seed generator.

## 3. Modes

### Spot Battle (spot_battle, type 53)
Rules, **R** from the graph `spot_battle` and the 43 records (checked 2026-12-22, no difference left in the port):
- `self.NumRounds` rounds (3 in every record); a random player starts, each plays once a round in turn order.
- A turn is `self.NumSequencesToEndTurn` lines (1; ots_dwtn_05_ol 10, ots_univ_02_ol 2) or `self.TimeLimit` seconds (15 to 65), then
  2 s; the last turn's line ends it at once.
- A line counts when it is the active player's, lands without a bail and was in a `SpotVolumes` volume (or left it with the line
  begun). The score is the best line. The 24 Session Spots (`CumulativeScoring` true) add a turn's lines and keep the best turn.
- A tie keeps the earlier holder; rank 1 wins. End: leaderboard state -> results + Rematch / Exit Party Play / Change Settings.
- `Objectives.Count` is 0 in all 43 records: the graph's bonus objectives never run.
- The line's score is a whole number: `cMsgSequenceComplete` 781C092D (fields 822F0CB0) carries ScoringOut +108, which EndSequence
  82DA6538 stores with fctidz (82DA659C / 82DA65B8). The port sent the float until 2026-12-22: 82.5 beat 82.
- Why the challenge sweep saw every battle stop in `countdown`: `countdown/skaterteleportcomplete` starts a 0.5 s timer that places
  everyone again. This host does not report that repeat (**INFERRED**: what ends the loop in TU3 was not found; cMsgSkaterTeleportComplete
  1900A023 is sent by 82DF18B0). The career bridge reports each teleport, so it loops; the game never runs a battle there.

### S.K.A.T.E. (skate, type 4)
Leader sets a trick inside `SpotVolumes` within the time limit (fail: out of bounds, repeated trick, bail, time); the follower must
copy it (`wait_for_copy`, compared by the trick's scorable id); a miss gives a letter; five letters eliminates; last player wins.
Central messages: Set the trick, Player N is the leader, Trick set!, Copy the trick, Repeated Trick!, Tricked out of bounds, Bailed!

### Hall of Meat (hall_of_meat, type 33)
Turns of one bail each from the start locator; the turn's score is `Trick.GetHOMScore` at `wipeoutover`; best score per player,
2 rounds; same leaderboard end as Spot Battle.

### 1-Up (1up, type 32)
A player sets a score with a line (`1up_sequence_anywhere` objective, `sequencecomplete`), the next must beat it ("one up") or
gets a letter; letters eliminate; last player wins. In PartyPlay the end is `Online.OnlineChallengeComplete` + `LeaveGame`.

## 4. How it was tested

Headless lab (`skate3_challenge_lab <db.big> <challenge> --party N --auto`, HeadlessPartyGame plays each state with a fixed
policy; no viewer):
- skate_dwtn_01, ots_univ_01_ol, hom_univ_01, 1up_univ_01 with 2, 3 and 4 players: all 12 reach `complete` with 0 Lua errors
  and 0 missing natives (2 players: frames 4703 / 4864 / 9910 / 11677; 4 players: 10933 / 9604 / 19696 / 24043).
- Every base-game party location (72 challenges, 2 players): all finish, 0 errors.
- `--party-all 2` with the 9 DLC packs (`--dlc`): all 90 placed party challenges (base + DLC worlds: Maloof, Danny Way, the
  Dyrdek / Black Box packs ...) finish with 0 errors.
- ctest `party_play_skate_dwtn_01`, `party_play_ots_univ_01_ol`, `party_play_hom_univ_01`, `party_play_1up_univ_01` (3 players).

Hidden viewer runs (`--hidden --mute-audio --no-controller`, a scratch copy of private\profile, one at a time; helper
`party-play-run.ps1` in the session notes folder; pads are `--script-input` files, menus `--menu-input`):
- Menu path (no debug flag): `career/120:screen=PartyPlay` (the crossbar row), select (2 players), down / right / right (player 2
  = pat_duffy), select, right (S.K.A.T.E.), select, select (location 0 = skate_dwtn_01): "PARTY_PLAY 33 skaters from db.big",
  "43 Spot Battle, 12 S.K.A.T.E., 17 Hall of Meat, 18 1-Up" (with the DLC packs), travel to DownTown, the party starts on
  arrival with mike_carroll / pat_duffy, turns alternate, ready screens answered by `ready/F:select`.
Final validated runs (2026-11-14, `--validation`, VK_LAYER_KHRONOS_validation present; every scene `validation_messages=0`;
`ready/F:select` answers the ready screens, `end/F:<select|back|option>` picks Rematch / Exit / Change Settings, `free/600:quit`
ends the scene the party returns to; `SKATE3_PARTY_SHOTS` PNGs):
- Menu path (menu2): crossbar row -> setup (33 skaters; 43 / 12 / 17 / 18 locations incl. DLC) -> skate_dwtn_01 -> travel to
  DownTown -> party starts, ready screens rounds 1..4.
- S.K.A.T.E. (skate11, skate_indu_03, standing-flick pad): letters to 5, versus results (Player 1 rank 1, Player 2 5 letters),
  Rematch -> `show_results -> restarted -> setup_skate`, a second game; 10500 frames.
- Spot Battle (spot2, ots_dwtn_10_ol, DownTown, standing-flick pad): 3-2-1-GO, "Spot Owned!", lines scored in the spot, 2 rounds,
  `leaderboard -> complete` at 11986, Player 1 522 v Player 2 469; Exit Party Play -> back in DownTown without the party.
- Hall of Meat (hom5, hom_univ_01, University; pad with the HOST `launch 14` test command so the skater goes off the pavilion
  roof): 6 turns ended by bails, scores Player 1 8950, Player 2 2850 (bone score), standings + end options; Change Settings ->
  the Party Play setup opens in the returned scene.
- 1-Up (oneup4, 1up_univ_01, University, standing-flick pad): "Player 1, Set Your Score!", "Score Set: 481", "Player 2 is
  Leading the Round: 481 pts", "Player 1 is eliminated", "Player 2 Wins!", versus results (Player 2 rank 1 1 letter, Player 1
  rank 2 3 letters), Exit Party Play.
Fixes these runs found (all committed): the results movie froze the game (APT re-entrant goto) and showed 0 letters
(String.slice); the career MissionHost hid party central messages; Spot Battle's countdown repeated its teleports forever
(teleport-complete reported for a settling skater); 1-Up never saw gameplay (SwitchCamera-only turns); "%s,%d" message
parameters; Spot Battle / Hall of Meat used the throwdown screen (TU3: types 1 / 2 only).

Earlier runs (development):
- S.K.A.T.E., skate_indu_03 (Industrial, `--party-play skate_indu_03:mike_carroll,chris_cole`), pad = a flick from standing
  every 120 ticks cycling through the 28 skater.pat flip / shuvit patterns (no pushing, so the leader stays in the spot):
  "Set the trick" / "Trick set!" / "It's Player 2's turn." / "Trick not copied" x5, `process_round -> show_results` at frame
  7275 ("Challenge Complete!"), the versus results screen with 3 options: row 1 Player 1 rank 1, 0 letters; row 2 Player 2
  rank 2, 5 letters. A pad that pushes leaves the spot ("Tricked out of bounds") and at skate_dwtn_01 the leader bails on every
  attempt, so no letters: use the standing pad for a quick game.

## 5. Not done

- **HUD movies during play**: all hosted (hudabd since section 14, hudthrowmes / dpo / homscoring since section 15). Drawn: the
  leaderboard, the central messages, the timer, the 3-2-1-GO, the ready screen, the results, the S.K.A.T.E. column, the letters, the
  DPO bar and Hall of Meat's bail score.
- The LeaderboardHUD component's own update (which SetState it sends when) was not found; the host's order is INFERRED from the
  movie script (section 6).
- Hall of Meat bonus points (82DADA30): ported in section 17, the body tweaks and the heavy landing in section 19, the things hit in section 21. The `scoring_wipeouts` bonus
  graphs are in research/SCORING_RETAIL_DATA_S3.md 2.3 but their layout offsets (749 / 757 / 549 / 557) are not mapped to
  field hashes.
- Party Play needs the "play" DLC pack (the screens); the 1-Up end after `Online.LeaveGame` offers the party options (INFERRED).
- One skater is simulated (pro swapped per turn); the waiting players stand as see-through actors playing the stock idle
  (section 8); since section 12 their own physical skeleton is solid and is simulated near the live skater (knocked over by TU3's
  wipeout rules), but not as full skaters (no riding, no recovery after a fall). Not drawn: NIS scenes with characters, highlight reels, speech;
  the intro NIS's audio (99_9133_ots_carve) and dutch roll (section 8; the fisheye vignette and the bloom flashes: section 13).
- The ITeleportManager test TeleportPlayer asks first (vt+20, with the location hash: when true it teleports at once and only
  waits 30 updates) was not identified; the port always fades out.
- Locations of DLC worlds whose start locator is only in a `.loc` table (4 of 90) keep no start and cannot be travelled to.

## 6. The leaderboard HUD (hud2/leaderboardhud)

- **R** LeaderboardHUDData (`ChallengeHud::Leaderboard`): `Reset` 0x8266A5D0 (six 60-byte rows at +12: rank = i + 1, int 0,
  team -1, index i, floats 0, name "#", flags 0; count +412 = 0, +560 dirty, +562 teams 0, +563 show players 1). The HUD2 natives
  write: `LeaderboardHUDInit` 0x82851018 (+556 layout, +412 count, +562 teams; per player row+24 "#" + PlayersBackEnd name,
  row+56 = local player, row+8 team), `SetRank` 0x82851598 row+0, `SetInt` 0x82851680 row+4, `SetFloat` 0x828517D0 row+16,
  `SetIgnoreStatus` 0x82851708 row+57, `SetPlayerHighlight` 0x82851B20 row+56, `LeaderboardSetTurn` 0x828513C8 row+58 (with
  its 4th argument only that row), `SetVariantString` 0x82851AA0 -> `SetContestVariantNameString` 0x8266A800 (+424 = the
  localized text; "#Unknown" for ID_COMMON_UNKNOWN or "#Unknown", which Reset passes: corrected 2026-11-15, section 12). The graphs call Reset then Init (skate check_players, spot / hom reset, 1up
  check_players). Layouts (BindEnum 0x8284DF88): IntStringInt 0 (Spot Battle, Hall of Meat), ThrowDown 1 (1-Up), Skate 7.
- **R** The movie's natives (HUDComponentsCmdTranslator): `Leaderboard_GetSetupDataBlock` 0x8265DBC8 [+412, +384, +556, +424,
  +562, online, +563]; `Leaderboard_GetLeaderboardNameBlock` 0x8265E510 [the names in rank order, 2 team names];
  `Leaderboard_GetLeaderboardDataBlock` 0x8265DFD8 [per rank: rank, int, the value text (switch on (unsigned)(layout - 4): 0 time
  0x8265DDF8 of +20, 2 / 5 / 6 distance 0x8265DF38 of +16 ("%.1f" + ID_COMMON_DISTANCE), else FormatNumber of +4;
  ID_SCORE_NOT_COUNTED when ignored, 0x8265DCF0), highlight (+58 in GM_PartyPlay, else +56), the +58 flag, team + 1, the index
  in its team (or rank - 1), +12; then 2 team blocks]. `FELeaderboard.GetVoipStatus` is only used online.
- **R** Movie SetState: 1 Show(true), 2 Show(false), 3 SetupScreen, 4 / 5 RefreshAll, 6 UpdateVOIPIcons. **I** Host order:
  shown while any HUD group has HUD2.Show(group, LeaderboardHUD = 10, true): 3, 1, 5 on show; 3 again when the count or layout
  changes; 5 whenever the data changes; 2 on hide. **P** FormatNumber groups thousands with "," (2,850); the time / distance
  text layouts are not used by Party Play and are approximations.
- Checked (hidden, `--validation`, 0 messages; `SKATE3_PARTY_SHOT_FRAMES` screenshots): S.K.A.T.E. (title, both players, the
  SKATE strips filling as letters come, the turn marker moving), Spot Battle (rank / name / score 522 / 469, the variant line,
  the timer beside it; it stays up with the final standings beside the end options, so the earlier HOST standings message was
  removed), Hall of Meat (2,850 / 2,350), 1-Up (the 1UP strips).

## 7. Checked against a retail capture (RETAIL PP.mp4, 2026-11-14)

The user's retail Party Play video (Spot Battle, The Ninth Dimension, 2 players) against the port:

- **Setup defaults and order.** OnEnter 0x8260EAB8 puts every index at 0; the retail screen opens on John Rattray for every
  player and on "Wrong Hole" for Spot Battle, then steps through Park This, Splitter, Kube Bowl, Sherwin Pool, Drainage Ditch,
  The Carvatron, Grinds of Destiny, Drydocks Duel, The Wall, Twin Pools, The Ninth Dimension, Rock Blocks: exactly the base
  game's challenges by ascending attrib key (ots_dwtn_02_ol 026C54A9930EC93B, ots_indu_03_ol 0CA73BAF.., ...), with none of the
  DLC spots (Twin Spires 0AE9D296.., Money Banks 0F5A39FF.., ...) between them. Skaters: characters_marquee by ascending key
  (john_rattray 01E75E70D00E5847 first). **R** 0x82565CF8 appends one challenge collection to its event's list (types 53 / 4 /
  33 / 32) and 0x82565E10 erases one: a pack's collections are added / removed one by one. The port: base by key, then each
  DLC pack's by key (`ChallengeDatabase::Challenge::source`). **I**: the base walk is in key order and the packs append in load
  order (who calls the pair was not found: no direct reference in the image).
- **Fades** (`ChallengeFades`, used by the viewer host and the lab's HeadlessPartyGame):
  - **R** cChallengeEffectsManager: StartEffect 0x82D5BEB0, update 0x82D5BB80, 0x82D5BFB0 (finish; also Lua
    `Effects.ResetEffect` 0x82D5B860). Four 20-byte slots at +24 (OOB 0, FadeIn 1, FadeOut 2, FadeOutFadeIn 3): active +0,
    finishing +1, time +4, total +8, persistent +12, delay +16. Each 60 Hz update takes 0.016666668 off a running slot and sends
    the fade amount (message -1.4569116e-35f bits, 20 bytes): FadeIn t / T, FadeOut (T - t) / T or 1 once persistent,
    FadeOutFadeIn (T - t) / (T / 2) over the first half and t / (T / 2) over the second; OOB sends its own message. A FadeOut
    that runs out becomes persistent and sends `effectfinished { Effect = 2 }` at once; the others set delay 5, finish when it
    counts out, and the next update clears the slot and sends `effectfinished`. StartEffect while the FadeOut is persistent: a
    FadeOut only repeats its effectfinished, any other effect but OOB clears the FadeOut slot.
  - **R** Faded teleports: TeleportPlayer 0x82D54C90 queues a teleport when the transition is > 0.001 s or one is running; the
    first sets +52 (in transition), +56 = t / 2 and starts FadeOut(t / 2). The effect listener 0x82D55940: FadeOut finished ->
    0x82D55FA8 moves the queue, +60 = 30; FadeIn finished -> +52 = 0, the queue moves, message -2012647376 (16 bytes, no fields:
    `teleporttransitionfinished`). The update 0x82D55A20 counts +60 down and starts FadeIn(+56) at 0. `GetTeleportFadeInProgress`
    0x828402D0 returns +52.
  - **R** FE loading fader (FrontEndManager event entry [1][8]): `Challenge.OpenLoadingScreen` 0x82840578 sets reason bit 1
    (+20) and, below alpha 1 (+12), speed (+16) 1.0 when instant else 0.04; `CloseLoadingScreen` 0x82840460 ->
    0x825E6BF8(fader, 1, 0) clears the bit and, with no reason left and alpha or speed above 0, sets speed -0.04 (-1 when the
    +1 byte asks for an instant close).
  - **I** The fade amount is the black over the game for that update (it is sent again every update while a slot runs, a
    persistent FadeOut keeps sending 1, and nothing runs after `ResetEffect(FadeOut)` while spot_battle's end_turn opens the
    loading screen in the same handler), so the port draws this update's amount and 0 when none was sent. The fader steps once
    per front-end update, which is once per game frame (**R** 825E69A0: 30 a second on a console), and stops at 0 / 1. (Corrected in section 8: the fader is not black when a
    party challenge starts; the intro NIS's own black is, and the capture shows the world around the fly-through.)
  - Drawing: the effect fade under the HUD (the retail capture keeps the "Spot Battle" banner over a black world), the loading
    fader over the HUD; **I** both under the ready / end screens. (In the story it is over the front end's pages: CAREER_STORY.md 49. Not
    looked at again here.)
  - The turn change this gives Spot Battle (as in the capture, about 3-4 s of black): the run's timer -> FadeOut(0.5) ->
    end_turn (2 s, 1.5 s on the last run) -> ResetEffect(FadeOut) + OpenLoadingScreen(true) -> 0.5 s -> countdown -> the
    teleports -> 1 s -> CloseLoadingScreen (0.83 s fade) -> 0.5 s -> the ready screen.
- **The next player at the teleport.** **R** `AI.RepositionAI` 0x8284A950 passes its 6th argument as TeleportPlayer's last:
  instant -> after the move `SetLocalIndex(player)` and, when +48 == 16 (**I** Party Play), the SetPlayer message 1221864495;
  faded -> kept at +64 and applied when the queue moves (0x82D55FA8). spot_battle / hall_of_meat's countdown passes true for the
  active player, so the fade-in already shows the next player (it was swapped in at the later SetPlayer before). The host now
  also keeps the skater position it just set (the countdown calls SetPlayer for each waiting player in the same update).
- **Ready screen per turn.** FE state 32's OnEnter sets the screen every time, so its movie starts fresh and asks
  GetRoundText / GetPlayerReadyText again; the port kept the first movie and every turn read "Player 1 ready!". The screen is
  rebuilt on each open now. **I** The in-game HUD movies are not drawn while it is up (the capture has no leaderboard behind
  "Player 2 ready!" though spot_battle never hides it), as for the pause menu.
- **Countdown pin.** **R** `AI.PinAI` 0x8284ADC8 / `UnpinAI` 0x8284AF20: for a human player's skater (not a network game) the
  simulation broadcaster gets message 2034883265 with byte 1 / 0 and no player id (AI skaters: skater flag 0x4000000). Graphs:
  spot_battle / hall_of_meat pin after the countdown teleports and unpin at challenge_running; skate pins before its ready
  screens and unpins on hudcomplete; 1up unpins in perform_run. **I** The port keeps one flag and gives the skater a neutral pad
  while it is set (the capture shows the skater standing through the 3-2-1).
- **Ready screen overlay.** The capture shows the world blurred and dark behind "Round 1 / Player 2 ready! Press A to
  begin.": the FE background blur. FE state 32's OnEnter 0x8260FD88 only calls SetScreen(68, 0); **I** who requests the blur for
  it was not found. The port holds the blur while the screen is open (and not while the pause menu has it). Corrected on
  2026-11-15 (section 11): at its NORMAL tint floors (90 / 85 / 81), not the dark floor (30) first used here.
- **Timer text.** **R** TimerHUD::UpdateTime 0x82663940 -> GetTimeFromFloat 0x82663BC0: ceil(max(t, 0)) whole seconds, hundredths
  always 0; EA::Localizer BuildTimeFormatString 0x8290EB38 prints a field only when it is non-zero or after a printed field; a
  field's digits are max(its TimeFormatInfo width, the value's digits) and the seconds field is 2 wide. The capture shows "20",
  "19", ...; the port's earlier "0:11.55" text is gone ("20", "01:20", and "02" under 10 s since 2026-11-15, section 11; the first
  version printed "2"). The movie's text
  refresh (SetState 3) is sent only when the whole second changes. This is the shared TimerHUD, so career timers change too.
- Not matched: the opening fly-through (blue-tinted overview, then the "Spot Battle / The Ninth Dimension" banner), the waiting
  player's ghost, the spot's blue chevrons. Round 1 started with Player 2 in the capture: spot_battle draws its start index from
  `Random.GetRandomNumber` (the port's generator has a fixed seed).

## 8. The intro, the spot indicators and the waiting players (2026-11-14)

The retail capture's intro (0.5 s steps): loading screen, about 1 s of black, a 5 s fly-through around the spot (cuts, blue grey
shots with bright flashes and a round fisheye vignette), the last shot with the "Spot Battle / The Ninth Dimension" banner,
a fade to black under the banner, the players at the waiting spot (see-through), black, the ready screen. Blue down arrows
mark the spot once the turn runs.

- **Intro NIS** (R: data and call chain; I: where marked). spot_battle / hall_of_meat `nis_flythrough` runs
  `NIS.EnterNISUsingDefinition(self.NISFlythroughDefinition)` 0x828490C8: the definition (`Sk8::tNISPlaybackDefinition`, 0x34
  bytes: +0 SceneName Text, +4 IgnoreTeleportToLastBreadcrumb, +5 UseLocationOverride, +0x10 / +0x20 the override) is now
  decoded (challenge_data.cpp); an empty SceneName completes at once. ots_dwtn_10_ol -> `ots_dwtn_10_intro`, hom_univ_01 ->
  `HOM_univ_01`. skate / 1up run `ChallengePresentation` groups (AddPresentationGroup 0x82856E00, AddPresentationEvent
  0x82856EE0 -> cChallengePresentationGroup::AddPresentationEvent 0x82DBB458, StartPresentation 0x82856F30 -> director
  0x82DBACA0 / sub_82DBADE8, events in order, then presentationeventgroupfinished); their `IntroPresentationEvents` hold one NIS
  event (type 5; `tChallengePresentationEvent` {Type, Param1, Param2}) naming `skate_indu_03` / `02_ProChallenge_Cardiel`.
  - The scene: miscboot.big `data/scene/scene_000.bin` (big endian 'scen', 104-byte records: +0 hash = trick_guide::scene_hash,
    +4 type, +0x20 length, +0x24 entity count) and its ICE take in scene.big `data/scene/ice_000.bin` (the trick guide's reader).
    NISManager::RunBasicNIS 0x8285E968 starts a black NIS load screen; SceneManagerImpl::UpdateNIS 0x8281FB00 runs the take;
    StopNIS 0x82820978 starts a BLACK_FADE, StopNISTransitionInCallback 0x82820828 / OutCallback 0x828208F0 restore the game and
    send the completion once faded back in.
  - The port's NIS player (party_play_host.hpp): black, the take (its camera on the gameplay camera, its TIME_SCALE), the fade out
    (camera held), the fade in, then the completion (nischallengenotify / the presentation's next event). **I** 0.5 s for the
    load black and for each half of the BLACK_FADE (untraced; the capture shows about that). **P** a scene with characters (entity
    count > 0: dom_intro, 02_ProChallenge_Cardiel) is not played (completes at once). While it plays the pad is neutral and the
    in-game HUD is off (TU3 RunBasicNIS pushes PauseMan state 0xC: the game is paused).
  - The take's grade (R): channel 18 contrast (elements 53-56 far / far midpoint / near / near midpoint, flag 120), 19 saturate
    (57 / 58, flag 121), 20 tint (59-61 near X Y Z, 62-64 far, flags 122 / 123, 124 on), quantised as ICE::RegisterElements;
    ICEUserChannelTint::UpdateFrameEnd 0x8267A840 turns X Y Z into a colour with ICE::XYZ2HSV 0x828ED5C0 (hue = ICE::ATan(Y, X) as a
    16-bit turn, saturation = min(sqrt(X^2 + Y^2), 1), value = Z) and ICELITE::HSV2RGB 0x82C872B8. ots_dwtn_10_intro keys contrast
    0.79, saturate -1 and a light blue tint (near (0.72, 0.78, 1.0)) for 0.846-3.371 s: the capture's blue grey shots. The port
    applies it through the viewer's ICE post-fx look (`set_replay_look`: contrast / midpoint / saturate, the tint as the colour
    matrices' modulate). Linear between an interval's keys (R: no CUBIC_* element); **I** flags 122 / 123 read as near / far, both applied when 124 is on.
  - The banner (R trigger, I movie mapping): the take's overlay channel 7 (element 109, per interval) posts cMsgNISFEEvent 0x4EB59F71
    with the eSk8HUDNISState id (ICEUserChannelOverlays::UpdateFrameBegin 0x82675B68); id 2 SpotFound_BottomLeft comes at 5.533 s;
    FrontEndManager::ReceiveNISFEEventMsg 0x825DDA88 -> FrontEndState_NIS 0x825EFFD8 / 0x825F0028 sends the screen state 4.
    `HudSpotFoundScreen` hosts challenge/spotfound (fedata.big): Mission.GetIsPartyPlayMission true, GetTitle = the challenge's
    localized title, SetState 4 at id 2, SetState 5 (its BottomLeft outro) when the NIS leaves, **I** here as the BLACK_FADE
    starts. The NIS state's table opens spotfound for the ids 2-5 (R, CAREER_STORY.md section 53).
  - Not done here (done in section 13: the round fisheye / dark circular vignette, the bloom threshold flashes at the cuts), the
    take's audio (channel 33: id 9133 = audio/post.big 99_9133_ots_carve), the
    camera's dutch roll (the trick guide ignores it too). Hall of Meat's takes are camera only (no grade, no banner).
- **Spot visual indicators** (R): VisualIndicators.CreateGroup 0x82D50598, AddIndicator 0x82D500A8 ->
  cVisualIndicatorGroup::AddVisualIndicator 0x82D4F720 (one node per locator: its matrix, the item's ribbon_indicator and
  ribbon_spline_colour keys), RemoveIndicator 0x82D500F8 -> 0x82D4F7E8 (by locator), DeleteGroup 0x82D50628. A
  `tVisualEditorData` item is 80 bytes: +0 type (0 location, 1 spline), +0x10 spline guid, +0x18 Locator, +0x20 ribbon_indicator
  RefSpec, +0x38 ribbon_spline_colour RefSpec. GetVisibleIndicators 0x82D5D478 always takes the running challenge's groups,
  nearest 22 within 400 m. Spot Battle: 4 locators (ots_dwtn_10_vis_1..4), ribbon_indicator `arrow` (spline 0001AE2203E38707 of
  miscload.big visual_indicators_sk82.rx2, Offset (0, 1, 0), not a billboard), colour `default` (visual_indicator_blue /
  _bg_blue). Drawn as TU3's location ribbon (VDWriter::AddLocationRibbon -> VIPresentation 0x827AEF08 -> SplineIndicator; the
  sign-up emblems' code, now shared in tools/deck_viewer/location_ribbon.hpp). **I** the locator's rotation as the shape's axes
  and the Offset added in world space (SetLocalToWorldMatrix 0x827B14E0 not traced). Type 1 items (skate's arena spline): section 14.
- **Waiting players' ghosts**: TU3 draws a skater that is not collidable at opacity 0.5 (sub_8278C4D8; technique `ghost`, a
  depth pre-pass then SrcAlpha / InvSrcAlpha), and Ghost::UpdateActorInfo 0x8266CA50 ghosts a teleported skater standing still
  (R; who spawns the Ghost object offline was not found). **P** One skater is simulated, so each waiting player (placed, not on
  show) stands at his spot as an extra actor: his pro built from marquee.big with his own board, the stock OnBoard bank's
  R_STAND_IDLE2_N_0_CYC stand with a foot down (section 9), opacity 0.5 (the viewer's actor dither, not TU3's blend); ghosts
  at one locator stand 1.5 m apart by their posID (HOST). The viewer's in-place character swap now keeps extra actors
  (DebugViewerOptions::swap_with_extra_actors: each bundle's materials and textures are kept and appended after the new character).
- Also: the pros are read ahead at the start (the swap is ready for each SetPlayer), and player 1 is on show from the start (I).
- Checked (hidden, `--validation`, 0 messages): Spot Battle intro shots (black, cuts, blue grey grade, the banner "Spot Battle /
  Rosalita Park", fade back), the arrows after "Go!", a waiting ghost on its board (fixed camera); whole games of every mode
  (Spot Battle to its end screen, S.K.A.T.E. with its camera-only intro and the waiting ghost beside the active player, Hall of
  Meat with its 5 s fly-through, 1-Up with its character intro skipped); lab --party-all 2 / 4: all 72 finish; ctest 198 / 198.

## 9. Physics mode and the stance while waiting (the user's retail play, 2026-11-14)

- **Normal physics.** Retail Party Play plays Normal, not the profile's Play Mode. R: `Character::PlayerLoaderImpl::ApplyPlayerAttributes`
  0x827D8450 copies the profile's Play Mode (ProfileBackEnd +180; the Options row 0x8260DE60 changes it) into a player's
  PlayersBackEnd row (+172) only when the row's type (+24) is 1, the profile's own player; the party's players keep their row's value.
  I: that value is TU3's factory Normal (the user's play; PAUSE_SUBMENUS.md: the factory Play Mode is Normal). The port loads a
  `--party-play` scene with physics_mode normal (main.cpp, this scene only: the arguments keep the player's mode for the way back).
- **Countdown stance.** The capture's pinned skater stands with one foot on the board and one on the ground. R: AI.PinAI / UnpinAI
  send cMsgPinPlayer (0x7949DAC1; also ForceLocalPlayerStop / ForceLocalPlayerAndAIStop 0x8284AB18 / 0x8284ABF0) ->
  `Sk8::PlayerUI::ReceivePinMsg` 0x82899C90 -> a skater command {player, pin}. The stock graphs (private/stock/data/state): the
  ActionGraph state `OnBoardGeneral/ForceBrake` (ActionGraphIncludes/onboardgeneral.xml, on the AG intent ForceBrake, not while
  teleporting) creates the MG intents Brake + ForceBrake; the MotionGraph goes Brake.Stationary (B_STAND_INTO / CYC) -> `ForceBrake`
  (MotionGraphIncludes/forcebrake.xml: R_STAND_IDLE2_N_0_CYC, mongo R_STAND_IDLE_MONGO_0_CYC), and the ForceBrake intent keeps
  gestures from starting (CharacterGesture). I: the pin command raises that AG intent. The port: `GraphSkater::set_force_brake`
  adds the ForceBrake action intent each tick while the party pin is on (the pad stays neutral too).
- **Gestures while held (2026-12-07, Community Edition; user: "i mean when its doing the 3 2 1"; ported 2026-12-22).**
  R: ForceBrake does not stop a D-pad gesture starting in play: CharacterGesture's start test is `!(ForceBrake && !bypass)` and the
  bypass (Actor +44 virtual 24) is true outside FE states 55 / 27 (animation/host motion/gesture.cpp, graph_skater.cpp's
  `force_brake_bypass`). The port's hold made the whole pad neutral, so no gesture could start during the 3-2-1. main.cpp's hold now
  keeps the D-pad's four buttons (the pin still stops the skater: no sticks, triggers, face buttons); not during a cutscene (the
  game is paused) or while the pause menu or Party Play's end options / results are up (they take the D-pad). INFERRED: the rest
  of the pad stays neutral as before.
- **Waiting players.** The capture's waiting player stands the same way. R: ActionGraph `NoInputBrake` (TimeSinceLastInput > 10 s,
  noinputbrake.xml: MG intent Brake) takes an idle skater to the stationary brake stand. The ghosts play R_STAND_IDLE2_N_0_CYC
  (I: the B_STAND tree's leaf).

## 10. The waiting players are fully visible, on the ground (the user's retail play, 2026-11-14)

- The user: the waiting player is completely visible and stands on the floor. The port drew him at opacity 0.5 (section 8) and
  at the raw locator height (floating where a locator sits above the ground). Now: identity look (opaque); upright on the
  locator's heading; stood on the first surface below locator + 1.5 m (a 4 m collision ray down, as the living world's AI
  skaters: HOST ground placement).
- Section 8's TU3 reading stays recovered (sub_8278C4D8 draws a non-collidable skater at 0.5), but it needs a Sk8::Ghost and
  nothing was found that spawns one offline; the capture's see-through skaters were close to the camera. **I** that is a
  near-camera character fade (not traced, not ported).
- Corrected in section 11: the 4 m ray from 1.5 m above the locator missed the floor at ots_dwtn_10 (the locator is 2.8 m up), so
  that waiting player stood in the air at the locator's height; where it hit, the board sank 9 cm into the floor.

## 11. Ready screen darkness, timer digits, the waiting player's wheels (the user's retail play, 2026-11-15)

- **Ready screen darkness (R code, R capture).** The user: the Press A screen is far too dark. FeBlur sub_825C08B0 has two floor
  sets: 90 / 85 / 81 and, with the global flag at Presentation+0x7FFC, 30 / 30 / 30; the tint multiplies both blur passes
  (FE_MENU_REFERENCE.md 3.3), so the world keeps (tint / 255)^2 of its value: x0.125 / 0.111 / 0.101 or x0.014. The retail
  capture (RETAIL PP.mp4, 60 fps, 27.53-27.65 s and 28.47-28.55 s; each frame least-squares fitted against the frame just before
  the screen opens / just after it closes, 800+ flat 10 px blocks outside the text) darkens in equal steps on every channel, x0.893,
  0.597, 0.421, 0.271, 0.159 = tint 240, 195, 165, 135, 105 (15 per FE update; 2 or 3 updates per video frame because the capture's
  game ran at ~145 fps, its counter in the corner), then holds R > G > B at x0.114 / 0.100 / 0.080 (offset -5 / 255: the video's
  black level) and comes back the same way after A. Only the normal floors split the channels; the dark set stays grey at 0.014.
  The port held the dark set; it now holds the normal floors (`hold_pause_blur(false)`): measured x0.124 / 0.111 / 0.101 on its
  own ready screen (spot11 frame 770 v 900), against retail's 0.114 / 0.100 / 0.080 (the video's dark end reads 5-20 % lower;
  the old dark version measured 0.013). **I** who requests the blur for FE state 32 (as before). The port's FE update is 30 Hz
  (11 updates to the floor, 0.37 s); the capture's quicker fade is its frame rate.
- **Timer digits (R).** BuildTimeFormatString 0x8290EB38: a field is max(TimeFormatInfo width, digits) wide and every width is 2
  (ID_COMMON_TIME_FORMAT "hh:mm:ss.ff"): "02" under 10 s (the user), "20", "01:20". rendering_tests checks "02", "09", "20",
  "01:20", "00". In game (timer1, Spot Battle's 20 s TimeLimit): "20" at the turn start, a red "08"
  at 7.5 s. Not compared: under 10 s the movie's state 4 flash fades the digits out about 0.5 s after each change; the capture's
  only timer stretch (38-41 s) ends at "13" (white, solid).
- **Waiting player on the floor (R ray, HOST lift).** The live player's teleport to the same TurnBasedWaitingLocation runs TU3's
  AdjustSpawnPosition (SkaterManager::OnCommand 0x82597A70: 0.75 m above the locator, 500 m down, the retail thin line test). The
  waiting player now uses that ray (TrajectoryWorld::thin_line_hit): at ots_dwtn_10 he moves from the locator's 33.38 m to the floor
  at 30.55 m, where the live player arrives (30.70 = deck 0.15 above). Then the whole pose rises until the lowest corner of the
  board bundle's bind-space box (`extra_actor_bind_bounds`) through its attachment matrix meets the floor: +0.092 m for the
  R_STAND_IDLE2 stand (the 9 cm the wheels sank). HOST: TU3's waiting player is a simulated skater on its wheels; the port's is an
  animated actor, so the board's box stands in for the wheel contact. Side-on fixed camera (wheels3): wheels on the floor, the
  planted shoe on the floor; the log gives the planted foot's toe-base joint 0.038 m and ankle 0.121 m above the floor (inside the
  shoe), the board foot's 0.12 / 0.21 m. spot12 (a whole Spot Battle, 6 turns, results): every waiting player placed the same
  way, 0 validation messages.

## 12. The waiting players can be hit and knocked over; the leaderboard's variant line (the user's retail play, 2026-11-15)

- **The user** (retail capture `M:\videos\Videos\players cant be hit.mp4`, Wrong Hole = ots_dwtn_02_ol, an emulator window at 1280x720): the
  live player ollies at about 5 m/s into the waiting player standing on his board; both bail and lie side by side. The port's
  waiting players were drawn only (no collision).
- **TU3 (R, traced 2026-11-15 on the IDB copy; side-session note party-play-skater-hit.md).** Every party skater is simulated.
  There is no skater-on-skater rule beyond the ordinary skeleton feedback: no skater OnEntityCollision (only Vehicle 82C3C150,
  DynamicObject 82C54618, Pedestrian 82E38FB8), no message, no impulse (Processed2488 bit 21 / 944 is the on-foot walking velocity
  a bail starts from, BAILS.md 9.2, the 1792 block is the AI skaters' trajectory input). SkeletonCollision 82BD4A30: a contact with another skater's riding
  skeleton (group 5) is |relative velocity . normal| x physics_collision SkaterSkeletonScalar (0.5) and makes the ground
  thresholds x SkaterSkaterThresholdScalar (1.5, check_ground 82D8F9E0); a wiping-out skater's ragdoll (groups 6 / 7) is the
  generic case, unscaled against the plain Wipeout_GroundSkeletonMaxContact 8.5. The native group table pairs skeletons (5-5)
  and boards (4-4), never a riding board with a skeleton (4-5). Island::InitWorld 82764FE8 builds a SkaterSkater pipeline.
- **Port** (`tools/deck_viewer/party_ghost_body.hpp`, main.cpp `party_set_shapes` and the tick loop after `lab.tick`; the story's opponents fall with the same code):
  - Solid (R shapes): each shown waiting player's skeleton is the skater physics profile's 24 parts (SkaterAssembly, SetUpNormal
    82BE7280: group 5, animated masses) posed on his stand animation through map_animation_parts (anim_parts.hpp; checked: the
    skeleton's hips part 0.921 m above the floor = the drawn HIPS joint), plus his board as one box (group 4, the board bundle's
    bounds); given to the live solve as DeckLab external bodies. The live skater's side is the existing TU3 feedback and wipeout
    checks (it bails or bumps by TU3's rule).
    HOST: a waiting player is solid only once the live skater has been 1.5 m clear of him this turn: the port's one skater changes
    pro where the last player stood, on top of the player who just became a waiting one (TU3 has two skaters there); without this
    the live skater bailed in the intro (conflicting contacts, spot13). A teleport of the live skater (his ticks restart or his hips
    jump 3 m) clears that, and a waiting player not yet simulated is left out while the live hips are within 1 m of his.
  - Simulated near the live skater (H): within 2.5 m between the hips his skeleton runs in a DeckLab of its own with his board,
    driven to the stand pose as the live skater's skeleton is to its animation (update_animation + the four root targets);
    contacts slacken the bone drives for CollisionEffectTime (82BD4A30's timer, the drive weight). The live solve stays the only
    place the two skeletons meet: his parts are refreshed every tick (`party_set_shapes`) and each part takes the velocity the
    live solve gave it (new `DeckLab::SolvedContacts::external_velocities`). Back to the animation past 4 m once still.
  - Knocked over (R rules): TU3's ground check on his side: pose error (PoseErrors 82BEBEA8 over parts 23, 17, 18, 16, 21, 22, 20,
    1) over Wipeout_GroundMaxSquash 0.6, or the strongest contact on a skeleton part (the hitter's part velocity . normal; x0.5
    from a riding skeleton against 8.5 x 1.5 = 12.75, unscaled from a ragdoll against 8.5; arms against ...MaxContactArms 30).
    I: his own velocity is zero (a stationary skater). Then WipeoutGround Enter (wipeout_owner enter 82D3B5E8: SetUpRagdoll,
    board group 7) on that skeleton, and every tick update_weights + ragdoll_strengths (82BEB0C8). H: the bone drives aim at the
    stand pose (TU3: the wipeout state's clips); no control profiles; no recovery: he lies until his next placement (the next turn).
  - Drawn: every joint follows its physical part rigidly (from the stand target while standing, from the fall once down).
  - Diagnostics: `SKATE3_PARTY_GHOST_AHEAD=<m>` keeps the waiting players on the live skater's line until 2.5 m away (tests only);
    `SKATE3_PARTY_TRACE=1` prints the contacts and pushes.
  - Stack (HOST build): main.cpp run_viewer's frame is about 620 KB and the owners it calls add about 200 KB, so the default 1 MB
    main-thread stack was a few KB from overflowing; this work's additions tipped it (0xC00000FD loading the free-play scene after
    a party). The viewer now links with /STACK:16777216 (tools/deck_viewer/CMakeLists.txt); the header's functions are noinline
    and each waiting player's skeleton is on the heap.
- **Checked** (hidden, Wrong Hole at 1280x720, `--validation`, 0 messages; scratch runs hit*/fast*/knock1):
  - a straight push: the live board stops on his board box (no body contact, as the native table);
  - an ollie into his head at 5.6 m/s: he is shoved 0.40 m off his pose (a visible stagger) and stays up;
  - three pushes and an ollie into him: the hitter bails on the contact (requests 1), his ragdoll hits the waiting player's leg at
    8.92 m/s > 8.5, the waiting player falls (hips from 0.92 m to 0.16 m above the floor) and both lie side by side, as the
    retail capture; he stands at his spot again at the next turn.
  - The pure riding-contact path rarely knocks anyone over (x0.5 against 12.75); the retail-like case is the bail into him.
- **The leaderboard's empty line (R).** Retail at Wrong Hole shows the title then the rows; the port showed an empty band under
  the title. LeaderboardHUDData Reset 0x8266A5D0 calls SetContestVariantNameString 0x8266A800 with ID_COMMON_UNKNOWN, which copies
  the literal "#Unknown" (0x821F5A90; also for "#Unknown" itself); the movie's SetupScreen hides the variant line only for
  "#Unknown" / "ID_COMMON_UNKNOWN" (and in 1-Up / S.K.A.T.E.). The port sent "#", so every board without a variant had the empty
  line (Spot Battle spots 01-06, Hall of Meat). Fixed in hud_leaderboard.cpp. Spot Battle sets ID_VARIANT_SESSIONSPOT only when
  the challenge's CumulativeScoring is true (spot_battle reset: `if vars.UseCumulativePoints`): spots 10-14 and dwtn_05 ("Session
  Spot" is right at Rosalita Park, ots_dwtn_10_ol), not 01-06. Side by side with the user's crop at 1280x720: same box.

## 13. Leaving / restarting a party, the next player's stance, the intro's fisheye (the user's retail play, 2026-11-15)

- The user: the waiting players' collision works; there is no way out of Party Play (no menu row); after a turn that ended in a
  bail the next player stood on the wrong foot; the intro needs its fisheye and filters.
- **The pause menu: Restart Challenge / Exit Party Play (R, side notes party-play-pause.md).** The user could not leave Party Play: the
  port showed the career crossbar in a party scene. TU3's crossbar selector `sub_8261B1F0` (run on every open) takes mode 7 for
  GM_PartyPlay with no other condition: "#Party Play" (vtable 0x82303EBC, title 0x82620930), rows SinglePlayer [6 RestartChallenge,
  48 ExitPartyPlay], Create [ReplayEditor], Learn [TrickGuide], Options [GameSettings, SignIn]; its row predicate 0x82620870 enables
  every row. Row dispatch `sub_8261BC30` (jump table 0x8261BD24):
  - ExitPartyPlay (0x8261C5AC): a popup WARNING / ID_QUIT_GAME_MESSAGE_NO_DATA_LOSS ("Are you sure you want to quit?"), ID_COMMON_NO /
    ID_COMMON_YES over the crossbar; No (or B) closes it, the crossbar stays. Yes (`sub_8261CC60`): PlayersBackEnd back to the one local
    player, Flow message 30, `sub_8261AFA0` (unpause, pop the crossbar). Message 30 (StateMainGameFlow::FilterImpl 0x8270B3D0 case 30):
    the loading screen, cChallengeAssetManager::UnloadAll, sGameInfo.gameMode = GM_SinglePlayer, GameModule::ResetGame, the career
    skater's attributes again (ApplyPlayerAttributes(0)), PostLoadingState: no world reload, no teleport. The results screen's Exit
    (EndChallengeOptions 0x825F13F8 case 16, popup 0xD5) does the same.
  - RestartChallenge (0x8261C0E4, the career row's code): popup 0x10C WARNING / ID_OPTIONS_MENU_RETRY_CHALLENGE ("Are you sure you wish
    to restart the current challenge?"), No / Yes; Yes (RetrySelectedCallback 0x8261D600): cActivityManager::RestartMainChallenge(mgr,
    0) 0x82BD2008, unpause, pop. The graph's global/restartchallenge (turn_based_uniform: DisablePauseMenuAndBackpack, restarted ->
    setup) plays the whole challenge again with the same players (I: the restart reaches the graph as that message).
  - When Start opens it (0x825EB998): not while StateManagerFrontEnd+0x82 is set, the byte `Pause.DisablePauseMenuAndBackpack` /
    `EnablePauseMenuAndBackpack` (0x82840A28 / 0x82840A58) set and clear. turn_based_uniform disables it in `initial` and enables it
    at the countdown's timerexpired: no pause in the intro, the ready screen's setup or the 3-2-1 (I: the ready screen is also an FE
    state, which refuses Start).
  - Port: a party scene's crossbar is "#Party Play" (main.cpp `menu_options.crossbar_mode`); the two rows keep the crossbar up and the
    host asks first (`PauseMenuHost::confirm_crossbar_row`, the park flows' sk8popup popup); Yes closes the front end, then Exit leaves
    the party at once (the end screen's district reload at the skater's position, HOST for TU3's in-place unload) and Restart posts
    `restartchallenge` to the graph. Start does not open the menu while the graph has the pause disabled.
  - Over the crossbar (2026-11-16): StateManagerFrontEndBase::OpenPopup puts the popup on the FE's popup list over the current state, so
    the crossbar (state 56) stays up under it. `PauseFrontEnd::push_crossbar_popup` keeps the crossbar drawn and current under the popup,
    gives the popup the input, and Start is ignored while it is up (the popup list, as over the park editor); before, the popup replaced
    the crossbar and the screen behind it was black.
  - The end options' popups (R, FrontEndState_EndChallengeOptions::OptionSelect 0x825F13F8): Exit Party Play (option 16) always opens
    popup 0xD5 (template 0x8302804C + 56 x 213: ID_COMMON_WARNING_TITLE / ID_QUIT_GAME_MESSAGE_NO_DATA_LOSS / ID_COMMON_NO, ID_COMMON_YES,
    callback sub_825F1B08); Retry / Rematch (1 / 2) open popup 0xD9 (template 217: WARNING / ID_REMATCH_CONFIRM_MESSAGE / No, Yes,
    callback sub_825F1A08) when the state's +61 is set, else run sub_825F1A08(0, 1) at once. +61 is FrontEnd.OpenContinueRetryDialog's
    first argument (0x82854360): spot_battle and hall_of_meat pass true, 1up challengeWon, skate true unless the winner is an npc, so a
    party's Rematch asks. Only Yes runs the option; No closes the popup and the end options stay (the state is not popped). Port:
    `EndChallengeScreen` / `ThrowdownResultsScreen::option_for` (the option a button picks, unpicked), `PauseMenuHost::open_end_popup`
    (its own sk8popup ChoicePopup drawn over the end screens), main.cpp asks before the choice and applies it on Yes; the end popup moves
    with the D-pad or the left stick. B does nothing in either, nor in the crossbar's confirmations (R, 2026-12-24: the templates' +12, which
    Popup.IsPopupCancelable 825AA1C8 answers, is 0); the end screen 1-Up shows after
    Online.LeaveGame (no OpenContinueRetryDialog) keeps +61 clear, so its Rematch does not ask.
  - The popup's No / Yes (R, fixed 2026-11-15 after the user's test: the pad could not move): sk8popup's UpdateInput (movie 0x17E3)
    passes every key but a cancelling AptPrevious to `mcPanel.mMenuPicker.UpdateInput`, which moves the highlight and reports the
    row with `Game.OnMenuHilight(menu, row)`. `assets::ChoicePopup` now forwards up / down and keeps that row (its own clamped step is
    the fallback, I); before, it only stepped its own index, so the highlight stayed on the first option in every ChoicePopup.
- **The intro's fisheye and filters (R pass / shader / texture, I constants).** The retail capture's fly-through shots are barrel-warped
  with a dark round lens edge, and flash white at the cuts. Not an ICE channel: the take keys no FISHEYE (channel 15), and the live
  fisheye block (ICEPostFX +0x130..+0x154) is read nowhere but its WarpMultiplier (+0x150) in SetParameters (side notes
  party-play-fisheye.md).
  - R: the final post pass `sub_827EE180` (from 0x827F50B0 when PostFX+3429) picks its effect from PostFX+3420: 0x80 the
    fisheye + noise program (the session marker's TV static), else 0x20 / 0x1000 `postfx_basictex_fisheyePS` (effect 0x20559385), else
    a plain copy. 0x827F4D28 sets 3420 every frame: 5 in gameplay (plain), 4414 (0x113E: 0x20 and 0x1000) while the ICE post-fx are
    active (Presentation +32256, which every scene sets: `Scene::Init` 0x8282A8F8), the ICELITE editor is on, or in zombie mode (the living-world
    manager's virtual +156, LIVING_WORLD.md; first read here as the NIS manager's).
  - R: `postfx_basictex_fisheyePS` (translated ucode, literals c254 (-1, 0.5, 0, 0), c255 (-0.5, -0.8888889, 1, 1.7777778)):
    p = ((u - 0.5) * 16/9, v - 0.5); rr = (u - 0.5)^2 + (v - 0.5)^2; scene = tex(screen, (uv - 0.5) * (Warp.x * rr^2 + Warp.y) + 0.5);
    vig = tex(f_vignette_texture, (VignetteUVOffset.x + 1 - |p| * Warp.z, VignetteUVOffset.y)); out = scene * ((sat(vig +
    VignetteUVOffset.w) - 1) * bTint.y + 1).
  - R: f_vignette_texture is `vignette_gradient.Texture` (PostFX::SetTexturePointers 827ED6A0, PostFX+3048) in miscboot.big
    data/content/textures/globaltextures.rx2: 512 x 2, row 0 black at u < 0.06 rising to white by u = 0.31.
  - I: f_Fisheye_Warp = postfx/main's three floats SetParameters loads into PostFX+0x440 every frame (Hash ..5E35E90C 0.72,
    ..09FC3D00 0.9, ..5DF6C989 1.0): the effect's parameter table binds by a name hash that was not resolved, so the member behind c1
    is inferred; the ICE branch lerps +0x440 with the WarpMultiplier (default 1, read as unchanged). f_VignetteUVOffset (0, 0.25, 0,
    0) and f_bTint (0, 1, 0, 0) (PostFX+0xD66 = 1, as the uber pass's): with Warp.z = 1 the vignette's black edge is at |p| = 0.94,
    which is where the retail capture (2560 x 1440) has it on every clean ray (0.916 - 0.942).
  - Bloom (R data, I / HOST mapping): the take's channel 13 (override 114 on in every interval) writes ICEUserChannelBloom's live
    threshold / intensity (82678780; ICE defaults 1.4 / 0.5). ots_dwtn_04_intro: intensity 1.0, threshold 1.40 -> 0.60 over each
    shot, 0.60 -> -0.23 into the cut (the dip lands on the camera cut, 0.836 s), back to 1.40 within 0.13 s. SetParameters' ICE
    branch halves the live threshold (827F3D20: bloomThreshold * 0.5) before the bloom setup 827EF1F0, whose mapping onto the pass
    was not traced. The port moves the bloom collection's threshold by 0.5 x (take - 1.4) and scales the bloom by intensity / 0.5
    (HOST). Checked against the retail capture's first cut (frame means, Ninth Dimension): the full offset whitened the frame
    0.3 s too early, the take's value used as the threshold stayed far below retail's flash; with 0.5 the bloom builds through the
    shot and washes the frame at the cut like retail (a little weaker at the peak, a little stronger mid-shot). Test aids
    SKATE3_LENS_BLOOM_K=<k>, SKATE3_LENS_BLOOM_DIRECT=1.
  - Port: `renderer/shaders/fisheye.frag` (the program above) as a final pass before the FE blur and the UI (`FrameParams::lens`,
    `VulkanRenderer::set_vignette_texture`, the texture read at run time with the board occlusion sprite); the party host turns it on
    for the whole take (DebugViewer::ReplayLook::fisheye) with the take's bloom (`nis_look` in viewer/examples/replay_host.hpp, the story's
    scenes too); the bloom's keys are curved (CUBIC_BLOOM_*, 115 / 116); ICE channels 13 / 15 now load with the takes (trick_guide.cpp). Test aids: SKATE3_PARTY_NIS_SHOTS=t,t (shots at take times), SKATE3_NO_LENS=1.
    Not done: the take's audio, the dutch roll; SetParameters' VMX use of the ICE fisheye block (fisheyeH/VWarpMultiplier,
    VignetteMultiplier, VUpscaler, WarpMultiplier x 20, WarpPower x 11.25, stored to PostFX +0x1A0 / +0x330..+0x350) was not run
    through vmx_run.py, so whether it changes the shader constants in an NIS is open.
  - Checked (hidden, ots_dwtn_04_ol, retail capture aligned by the banner's onset 23.017 s = take 5.533 s and the first cut 3
    frames later than the take's): the same shots, barrel and round black edge; 0 validation messages.
- **The next player's stance (R chain, I source).** The user: after a turn that ended in a bail (riding switch), the next player
  stood through the 3-2-1 with the wrong foot on the ground. The port has one skater and kept the stance it was in (location
  teleport = the current checkpoint stance), and it never gave a swapped-in pro his own natural stance.
  - R: a party teleport is `cChallengeTeleportManager::TeleportPlayerNow` 0x82D550A8 -> `cTeleportManager::TeleportPlayer`
    0x82864330 / 0x82864038, which in GameMode PartyPlay (sGameInfo.gameMode == 2) always posts `cMsgTeleport` (0x8FCDC5E2: matrix,
    onboard, session-marker byte; no stance) unless the skater takes Actor::Teleport directly. `PlayerUI` 0x82899560 turns it into
    `PlayerTeleportData {player, footForward = PlayerUI+192, matrix, onboard, marker}`; `SkaterManager::OnCommand` 0x82597A70 case 5:
    AdjustSpawnPosition, CensusMan::ClearPoint, `Actor::SpawnFootForwardStance` 0x82592C08 (actor+1876 = foot, the animation's
    given stance), `Actor::Teleport` 0x825926F8 -> ResetToGivenStance. So every turn starts in a spawn stance, never the ridden one.
  - I: PlayerUI+192 is the spawn stance `cMsgSetSpawnStance` (0x8BAC4885, Deliver 0x8238D1B8) last set (StateLoading::SendTeleportMsg
    0x827070C0 posts it before its teleport with the profile's stance); who sets it in a party was not traced. Each TU3 player has
    his own skater with his pro's natural stance, and the user's retail play shows the natural foot down: the port spawns each turn
    in the shown pro's natural stance.
  - Port: at each SetPlayer (`show_player`) the skater takes the pro's natural stance from his characters_marquee leaf (the regular
    flag A43E91B7F8380244, `PauseMenuHost::marquee_regular_stance`, the field Free Play's rows read), and the party teleport asks for
    that stance's leading foot (`GraphSkater::natural_checkpoint_stance`: 1 regular, 0 goofy) instead of the current one. The waiting
    players' stand plays mirrored for a regular pro (the OnBoard bank is goofy-authored; `lw::Pedestrian::base_mirror`), so each
    waiting player stands on his own natural foot too (before: every waiting player stood goofy).
- Checked (hidden, `--validation`, 0 messages): Exit Party Play through its popup leaves for the district in the Career mode (scratch
  pause_exit); Restart Challenge through its popup runs challenge_cleanup -> reset -> the intro -> countdown -> play (pause_restart);
  a whole Spot Battle (stance1: Mike Carroll goofy, stance 0 at each of his turns; Chris Cole regular, stance 1).

## 14. S.K.A.T.E.'s HUD, spawn slots, arena lines; the party's loading stalls (the user's retail play, 2026-11-15)

- **The user** (retail clip `M:\videos\Videos\2026-11-15 16-44-28\2026-11-15 16-44-28_BOTTOM.mp4`, Piers of SKATE = skate_indu_02):
  no multiplier or trick text during S.K.A.T.E.; the tricks are listed down the left side ("Already been done:", then "Set the trick" /
  "Copy the trick" with a right-stick gesture glyph and the trick's name, red when not copied, green when copied); blue lines outline
  the arena on the ground; the port's spawn on the pier was wrong; loading into a party had a bad frame rate.
- **The trick display (R, side notes party-play-skate-hud.md).** skate's `setup_skate/stateenter` calls `HUD2.Show('main',
  TrickDisplayHUD, false)` (and `HOM.EnableHOMVisuals(false)`), `complete/stateenter` turns both back on. HUD2.Show 0x82850138 sets the
  in-game group "main"'s TrickDisplayHUD (gHUDComponentNames[8], movie hud2/trickdisplay2) visible byte; HUDManager2::Update 0x82C0F870
  sends it OnHide and its update 0x82666BC0 stops: no trick text, spins, multiplier or score for the whole game. The port's HUD2.Show
  only knew challenge groups: now `ChallengeHud::trick_display`, and PauseMenuHost::set_trick_display_hidden stops the trick display's
  movie (reset when the party's scene ends). HOM.EnableHOMVisuals: section 15.
- **The ABD column (R).** `hud2/hudabd` (fedata / fedynamic), component ABDHUD (index 14, vtable 0x82305CD8): OnShow 0x82667450 state 1
  (show + update all), OnHide 0x82666FF0 state 2, Update 0x826675E0 while ABDHUDData is dirty: list 4, set trick 5, copy trick 6, list
  visible 7 / hidden 8. The movie reads `HUDComponents.ABD_GetNumTricksInList`, `ABD_GetTrickHalNames` (the names then the spins),
  `ABD_GetTrickSetData` / `ABD_GetTricCopyData` ([HAL name, gesture, spin]), `ABD_GetMoveToUpperPosition` (false) and
  `PlayerStance_IsRegular`, shows a spin as "NAME 360", and compares the copy with the set itself (success / failed animations, the
  FE_SOUND_GESTURE_COPY_SUCCESS / _FAIL cues). The data (HUD2.ABDHUDRefreshSetTrick 0x82852858 / CopyTrick 0x828528D0 / TrickList
  0x82852678, ABDHUDSetListVisible 0x82852AF0): a trick is TrickScoringSettings' HAL name, gFETrickGuideGestures[TrickButtonInputs[0]]
  (58 / 59 -> none) and 180 x |completed air 180s|; empty = "#", "none", 0; the list is the ring of `limit` (at most 5) slots in slot
  order, "#" rows included. Skate.AddTrickToAlreadyBeenDoneList 0x8256CE20 refuses the same trick with the same spin count and advances
  the ring (index + 1 mod limit), setting the set item. Port: `assets::HudAbdScreen` (hud_abd.cpp, a RetailScreen: the localizer,
  sounds, edge offset and gesture_item come with it), `ChallengeHud::Abd` (TU3's ABDHUDData with serials for its dirty bytes), the
  HAL name from the scoring_trick's TrickName_HAL (`ScoreFeed::trick_hal`), the gesture from db.big's scoring_trick
  TrickButtonInputs (`PauseMenuHost::trick_gesture`, Hash_03ACC9F200807B87, read at run time). The skate graph shows ABDHUD in
  round_setup, hides the list while a follower copies (prepare_follower) and deletes the group in complete.
- **Spawn slots (R).** cLocationManager::GetSpawnLocation 0x82910EB0: a locator with spawn slots (its record's +0x60 count, +0x64
  offset; 112-byte entries, the matrix first) gives slot posID, out of range slot 0 moved (0, 0, -5 posID) in world axes; without
  slots the locator moved the same way. The port read only the locator: S.K.A.T.E.'s leader (skate_indu_02_startlocator_01, 6 slots)
  now spawns at slot 0, 11 m further along the pier (where the retail clip has him), the follower at the wait locator's slot 1. Every
  party teleport goes through it (`assets::spawn_location`); the waiting players lost the port's 1.5 m posID spread (HOST).
- **The arena lines (R data, I style).** skate's VisualIndicators item of type 1 names a world-space spline: an EB0021 record in the
  challenge's own mission group in missions.big (skate_indu_02's 2C70170700400002: data/content/missions/skate_indu_02/cSim_Global.xsf,
  the Sim stream, 16 segments, header flags 8; `party_play::Host::arena_spline` searches the group named after the challenge, then the
  groups holding its trigger volumes, every stream; `skate3_attrib_field_probe --arena-splines missions.big GROUP` lists them). The
  port's finder had only taken world-space splines with flag bit 0 or 1; looked up by id it now takes any flags. Built as Spline::InitFromSplineHeader 0x827B0490 does (find_indicator_spline_tu3) and drawn with the location ribbon's
  SplineBlock at the spline's centre on world axes. INFERRED: the item has no ribbon_indicator of its own, so the class's `default`
  collection (D7EDBD362D7D2152) gives the ribbon, as an Attrib lookup of an empty RefSpec does; colour `default` (visual_indicator_blue).
- **Loading stalls (HOST).** SKATE3_FRAME_PROFILE on a party load: the steady frame time equals a party-less scene's; the stalls were a
  2 s frame when the party started (the challenge database and the 471 mission groups read on the game thread) and about 0.6 s per pro
  swap (DebugViewer::replace_character rebuilds and re-uploads the whole visual map), three of them around the intro (the career
  skater -> player 1 in the fly-through, then player 2 and back to player 1 as the countdown's SetPlayer calls go through each player).
  Now: the data is read on a worker from the scene's load (`party_play::Host::prepare`); the scene's own skater is player 1's pro
  (built behind the loading screen, so no swap in the intro); a swap waits until the wanted pro has held for 20 frames (the countdown's
  back-and-forth costs none). A real turn change still swaps once, under the turn change's black.
- **Checked** (hidden, `--validation`, 0 messages; scratch runs skate1..5, pad_skate_push.txt pushes into the arena before each flick):
  the leader spawns on the boardwalk between the banner lamp posts (retail's spot), the blue outline lies on the concrete ahead, the
  column shows "Set the trick", then after the leader's Heelflip "Already been done: Heelflip" and "Copy the trick" with the RS
  gesture glyph and "Heelflip"; the follower's turn hides the list (the Copy block stays); no trick text, score or multiplier. The
  load: no 2 s or 0.6 s stalls through the intro (worst frame 272 ms, the scene's first).

## 15. The other in-play HUD movies: the letters, the DPO bar, Hall of Meat's bail score (2026-11-16)

Traced by a research agent on its own IDA copy (side notes party-play-hud-more.md: addresses, graph pcs, data offsets). Port:
`assets/src/hud_party.cpp` (three RetailScreen hosts of the original movies), fed from `ChallengeHud` in main.cpp like the ABD column.
- **ThrowDownMessageHUD (19, hud2/hudthrowmes) (R).** The movie reads no natives. HUD2.ShowSkateMessage(group, n, skate = true, local =
  false) 0x82850F18 writes the component's data (+16 n, +12 skate, +13 local); its Update 0x82669468 -> 0x826692F8 sends SetState(n)
  (S.K.A.T.E.: the n-th letter) or SetState(n + 5) (1-Up) and plays one native FE sound: S.K.A.T.E. 0x4490DB56 (letters 1..4) /
  0x5221C726 (5); 1-Up letters 1 / 2 / 3: the local player's 0xCB9624A4 / 0x59708C04 / 0xBB725A63, the other's 0x806E8F25 / 0xA64002B7
  / 0x29E6ED21. Update ignores the visibility and no graph shows the component: the movie shows itself (any state but -2). skate gives
  `SkatersList[j].letters`, 1up end_run `(NumLetters, false, CurrentCompetitorIndex == LocalPlayerIndex)`. Port: `HudThrowMesScreen`.
- **Two DPOs (R, 2026-12-22).** The data is two 412-byte slots; DPOUseSecondDPO 828530B8 sets byte +840 and then DPO_GetParams returns ten
  values, slot 0's five and slot 1's. DPOSetParams 82852D20, DPOSetTitle 82852E78 and DPOSetFormatType 82852B80 take the slot last,
  both slots without it. Own the Spot shows the target in slot 0 and the personal best in slot 1.
- **DPOHUD (15, hud2/dpo) (R).** A "numerator / denominator" bar with a title and an icon. OnShow 0x82667758 states 1 (SetupDPO) and 3,
  OnHide state 2, Update 0x82667880 only while shown: 3 when dirty. DPO_GetParams (sub_8265D420; IDA's sMethod_DPO_GetParams 0x8265D540 is
  DPO_IsUsingTwoDPOs) = [text A, text B, title, icon, highlight]. The texts (0x8266AF68, each rebuilt only when its value changes; the
  ctor 0x8266ADA8 starts both values at -1): A = FormatNumber(a) (formats Ints 0 / Points 1 / Players 4), "%.1f" + ID_COMMON_DISTANCE
  (3), a time (2); B = ID_COMMON_NUMBER (0) / ID_DPO_STR_POINTS (1) / ID_DPO_STR_FINISHED (4) with b, distance, time. DPOSetParams
  0x82852D20 reads a missing number as 0. SetupDPO moves the bar to 684 - _global.LeaderboardHUD_Height when that is above 163: TU3's
  one _global holds the leaderboard movie's height (leaderboardhud 0x8C10), so the host reads it from that movie. Users: 1-Up (setup:
  DPOSetFormatType Points; each run: title = the round leader's "#name" or the set-score message, params (run best, round best); shown
  at setup_run, hidden at end_round) and Spot Battle's Session Spots (UseCumulativePoints: ID_COMMON_SCORE, (turn score, best total)).
  Port: `HudDpoScreen` (the texts built in main.cpp; Time is PROVISIONAL, no party graph uses it).
- **HOMScoringHUD (13, hud2/homscoring) (R).** Not the graphs' (they only hide it): it lives in the "main" group and PhysOutModule_Hud
  drives it. StartWipeout 0x82774E88 shows it at a bail's start when the physics external-input word has 0x200, UpdateHoM 0x82774828
  writes the data each tick of the bail, ReactivateScoring 0x82774648 hides it when the skater recovers. States 1 / 2 / 3 (show, hide,
  update while shown), 999 / 1000 (a HoM challenge completed in the bail: red background; not in Party Play). Natives HOM_GetScore
  (d+12 = BailScoringOutData word 299), HOM_GetMultiplier, HOM_GetBonusScores / HOM_GetBonusData (five metric pairs: speed, drop, air
  time, bail duration, rotation), HOM_GetBonusCollisionData / HOM_GetBonusCollisionScore (cars, DMOs, pedestrians; [" "] when empty).
  The movie shows a metric only above its threshold (mSpeedThreshold 1, drop 1, air time 5, bail time 1, rotation 9) or with its flag.
  Port: `HudHomScoringScreen` (the score and the metric rows: sections 17 to 19; the rows for hits and tweaks: section 22).
- **HOM.EnableHOMVisuals (R).** 0x82856BE8 -> ChallengeHOMManager (Simulation +0xDC +0x200) 0x82569450: byte +0x2C = the flag (+0x28 = the
  activity when off). The activity's start (0x82568EE0, I: the name) calls it with type == 31 || type == 33, so Hall of Meat has it on
  without Lua; skate's setup_skate / 1up / spot_battle turn it off, skate's complete on. Its reader 0x8275F430 builds the physics
  external-input word: 0xFFFFFFF7 with a main challenge and the flag (0x4 broken-bone slow motion, 0x200 the homscoring HUD, 0x800 HoM
  stats), else 0x1C0, or 0xFFFFF7F7 out of challenges with the Game Settings "Hall of Meat mode" on. Port: `ChallengeContext::hom_visuals`
  gates the homscoring HUD, the broken-bone slow motion (section 17) and, since 2026-12-21, the bail's screen effect and bones x-ray
  (HOM_BAIL_VISUALS.md). Free skate's Hall of Meat mode: section 18; the story: section 22.
- **Checked** (hidden, `--validation`, 0 messages; scratch runs_hud15 / runs_hud16): 1-Up (1up_univ_01) the bar above the leaderboard
  "Set a Score 0 / 0 pts", then "Player 1 115 / 0 pts" during the run (the leaderboard's height moves it up, as SetupDPO does); Hall of
  Meat (hom_univ_01) "THRASHER Hall of Meat 1,450" at the bottom left through each bail, hidden at the recovery (the score through
  FELanguage.GetLocalizedFormatNumberString, the movie adds the '#'); S.K.A.T.E. (skate_indu_02) the big SKATE with the S lit after the
  follower missed the Heelflip.

## 16. S.K.A.T.E.: the timer between turns, a landed-then-bailed set (the user's clip, 2026-11-16)

- **The user** (`M:\videos\Videos\2026-11-16 19-17-52.mp4`, Piers of SKATE): the countdown ran on (red 10, 09, 08 ...) through the
  ready screen into the next player's turn; a 360 Flip landed on the board and bailed straight after showed "Trick set!".
- **The timer (R).** HUD2.StartTimer 0x82850540 points the group's "timer" data at the timer id and makes the timer instance visible
  (+8 = 1); skate's `wait_for_scoring/stateexit` and `wait_for_copy/stateexit` call `HUD2.Show(self.Name, TimerHUD, false)` while the
  ChallengeTimer keeps running until it expires. The port showed any running timer: `ChallengeHud::Timer::group` + StartTimer's
  `shown[0] = true`, and the host draws the timer only while that group's TimerHUD is visible.
- **aircompleted's Wipedout (R).** PhysOutModule_MissionSystem::GenerateScoringMessages 0x82DF0878 sends cMsgAirCompleted (kind
  0x33B34DCC: +16 PlayerID, +20 Wipedout, +24 UsedSessionMarker, +28 FirstScorableId, +32 WasSketchy; cMsgAirCompleted_BuildMessageTable
  0x8239CB58) when the score output's byte +0x3932 is set, which ScoreHolder::RewaredAirSequence 0x82DA6468 does when it pays the air
  (copying AirPeriodData, holder +0x12B0, to the output +0x1CE0). Wipedout = (output +0x2686 == 0) = ScoreHolder +0x1C56 (`landed_ok`),
  cleared when a wipeout, runout or off-board takes the reward inside its 2-frame delay (CheckSequence 82DA3840). skate's
  `wait_for_scoring/aircompleted` ignores a Wipedout air, and its `wipeout` handler fails the leader. The port sent every reward as
  landed: `ScoreEvent::landed_ok` now carries +0x1C56 and party_play_host sends Wipedout = !landed_ok. Test: scoring_retail_vault
  (clean landing 1, wipeout in the reward delay 0).
- **Checked** (hidden, `--validation`, 0 messages; scratch runs_timer2 skate_timer1): the timer goes off at leader_success /
  follower_not_copy and starts again at 15 with the next attempt; a follower's bailed air logged as "bailed out of", not landed.

## 17. Hall of Meat's bail bonus and the broken-bone slow-motion camera (2026-11-17)

- **Before:** the Hall of Meat score (Trick.GetHOMScore = BailScoringOutData word 299) was the bone score alone (section 5, P).
- **The bonus (R).** HoM::WipeoutScorer::Update 82DAE4F0; the bonus sum 82DADA30 (decompiled, scratch
  research/private/tu3/symbols/pp-hom/h1) = the run-up score 82DAD528 + six stored scores (+2052 / +2044 / +2188 / +2184 / +2220 / +2216:
  max rotation, bail speed, current and accumulated drop height / time) + curve(+2180, response strength sum +2092) + curve(+2980,
  moving wipeout frames +2020 / 60) + the pedestrian / vehicle / DMO scorers (+16 / +20 / +24 ->+124). 82DAD528 = curve(+2340, tweak
  entity hits) + curve(+2100, tweak 1 time) + curve(+2740 / +2660, whole spins floor((rotation + 90) / 360) of tweaks 3 / 0) + the
  body tweak score. Both match the Skate 2 port's Skate 3 mode (`skate 2 rust rewrite`, scoring/wipeout_skate3.rs), whose window,
  in-wipeout and air drop code (82DAEDC8, 82DAF1D8, 82DAECB8, EndAir 82DAEBC0, rotation 82DAD640, RotationTracker banking 82DF0CF8)
  the port follows.
- **The curves (R, scoring_wipeouts/default, PointNegGraphData8 from layout +2100, 80 bytes apart):** bail speed (+2820) from 10 m/s
  (750) to 50 m/s (10000); drop height (+2580) from 7 m; airtime (+2500) from 1.5 s; rotation in the window (+2260) from 180 deg, in
  the wipeout (+2900) from 720 deg; moving bail duration (+2980) from 5 s; response strength sum (+2180) 100 at 1 .. 10000 at 10.
- **Port:** `tools/deck_viewer/hom_bail.hpp` (`hom::BailBonus`), stepped once per game tick after the score module (its FrameInput:
  filtered state, air lock, damped centre of mass), with the hips frame (pose part 23) and the wipeout fill's Skeleton +599 / +580,
  State +68 / +69 and bone contacts (airborne = no bone on the world with normal.y > 0.33). The party's HoM score = bone + bonus; the
  homscoring HUD gets the five metric pairs. PROVISIONAL: body tweaks (the wipeout gesture), entity hits and the heavy landing have no
  port source (0); INFERRED: the hips columns' order, the damped COM velocity for the bail speed, which output words the HUD's five
  metric pairs are. Test: `hom_bail_bonus` (12 m/s run-up, 10 m / 1.5 s fall, 6 s bail: 2150 + 1178 + 766 + 5000 = 9094).
- **Broken-bone slow motion (R / I).** 82DAF1D8's end: a bone reaching damage level 4 holds +2036 at 30 ticks, the output's +200 is
  1.0 while it runs (+208 = bones broken this tick). The camera's IsBrokenBoneSlowMo (Subject+688) = output +200 > 0 and the external
  input word's bit 4 (8275F430: 0xFFFFFFF7 with a main challenge whose ChallengeHOMManager +0x2C is set, 0xFFFFF7F7 out of challenges
  with Game Settings' Hall of Meat mode; Skate 2 port publication.rs). The port feeds the camera's WipeOut.SlowMo branch (wipeout_slowmo)
  and, as the Skate 2 port's camera manager does, the first slow-motion frame kicks the one-shot shake x 20. (Corrected in section 18:
  TU3 has no game-time slow motion here; its one is the big-air camera state's.) Checked: the hold in `hom_bail_bonus` (30 ticks); the
  scripted Hall of Meat bails (hom_bonus1 / 2) break no bone and stay under every curve's start (7.9 / 8.9 m/s, 1.1 / 2.2 s, 231 / 275 deg).

## 18. Game-time slow motion; Hall of Meat's score in free skate (2026-11-17)

- **Correction to section 17 (R).** The broken-bone slow motion is a camera shot only: cameragraph_low.xml's WipeOut.SlowMo has just
  CameraChooseShot `wipeout_slowmo`; nothing posts a sim rate for it, and PlayerPhysics +0xDC is not its source. TU3's only senders of
  `cMsgSetSimRate` are `Sk8::Behaviours::SlowMotionController` and the Lua message binding (no retail script posts it: every .big
  searched, research/private/tu3/symbols/pp-slowmo/s1). The Hall of Meat tutorial's "Hold L Trigger to trigger slow motion bails"
  (miscboot English table) has no code found behind it (no L-trigger read reaches the rate, the slow-motion names or the input word).
- **The slow motion TU3 has (R).** The Low graph's one SlowMotionController is `Air.MegaParkAirBugFix` (PredictedAirTime > 2 s, not
  after a grind): Begin 82BB1DD8 / Update 82BB1EE0 / End 82BB20A8 post `cMsgSetSimRate` (+0x10 fSimTime, +0x14 TicksOfSlowMotion).
  Begin: progress 0; Update: time += the graph's dt; while PhysOut Air +184 (the entity's physical +1808, vtable +92, +8) is <= 0 (or
  NaN) progress 0.1 and, before the latch, the pre-prediction time grows; the first positive value is latched; progress = time /
  (pre-prediction time + latched air time); the rate = 1 / (timescale(progress) x (fps_at_scale_one - 60) + 60), 1 tick. End: 1/60,
  0 ticks. Nothing is posted in an online game. slowmotion_controller/default (db.big, read at run time): fps_at_scale_one 35, the
  timescale PointGraphData16 rises from 0 at 0.001 to 1.0 at 0.199 and falls back to 0 at 0.711.
- **The clock (R).** Simulation::OnRequestSetSimRate 82857EC8: 1/60 in a network game; +0x7C = the rate; +0x80 = 0 for exactly 1/60,
  else ticks + 1 (180 for ticks <= 0); ExecutionMan::SetTimerHz((int)(1 / rate + 0.5)). SimUpdate2 8285A3C0 (flags bit 0): +0x80 -= 1,
  at 0 the rate is 1/60 and the timer 60 Hz. So each tick still steps 1/60 s and the game loop wakes at 35..60 Hz: the game slows to
  35 / 60 at the curve's peak. The StateGraph controller runs the old state's End, the new state's Begin, then every Update in one
  frame (the Skate 2 port's skate-core graph/controller.rs).
- **Port.** camera_rig.cpp (`slow`, `slow_rate`, `take_sim_rates`; settings through `set_slow_motion`), tools/deck_viewer/sim_rate.hpp
  (the handler and the countdown), main.cpp: the queue is dispatched at the start of each control tick, the countdown runs before the
  camera tick, the real-time accumulator advances at `timer_hz / 60`. HOST: the port's online speed stands for the network game (no
  slow motion), as the Skate 2 port does. INFERRED: the graph's dt is the tick's 1/60 (the camera graph runs once per tick); TU3's
  queue reaches the handler at the next tick (Skate 2's SimController::Update1). `--script-live` and `--record` still step one tick
  per frame (the slow motion shows in real-time play only); `SKATE3_SIM_RATE_LOG` logs every rate change.
- **Checked.** Test `sim_rate` (the hold, the two-tick reset, End, 0 ticks = 180, the network game). Hidden run slow1 (DownTown,
  `launch 6 90 14`: a 2.87 s KnownAir jump, Air184 2.848 s): the timer goes 59 Hz at tick 124 (Begin at 123, dispatched next tick),
  35 Hz at ticks 154..161 (progress ~0.2), 59 Hz at 213, 60 Hz at 224 (progress 0.59), landing at 293; 0 validation messages.
  The script command `launch SPEED HEADING UP` (UP = vertical m/s) is a HOST test aid.
- **Free skate's Hall of Meat mode (R).** PhysOutModule_Hud::StartWipeout 0x82774E88 sets homscoring's visibility from the input
  word's bit 0x200 (Scoring2's copy), which 8275F430 sets with a Hall of Meat challenge (0xFFFFFFF7) and, out of challenges, with
  Game Settings' Hall of Meat mode (0xFFFFF7F7). The port now runs the bail score (bone score + bonus) and hud2/homscoring outside
  parties with the option on (a running career challenge: section 22). `SKATE3_TEST_HOM_MODE` turns the option on for a
  hidden run. Checked: homfree1 (University pavilion, `launch 32`): "FREE_SKATE HoM score shown", broken-bone camera at tick 126,
  hidden at the recovery with 12,850.
- **The metric rows' text (R).** The movie writes statText with FELanguage natives: speed = GetLocalizedFormatStringCustom
  ("ID_HOM_SPEED_VALUE", String(m/s)), drop = (..."ID_COMMON_METRIC_METERS", m), air time and bail duration = GetLocalizedTime(s) +
  GetLocaleText("ID_COMMON_METRIC_TIME"), rotation = "#". LanguageCmdTranslator: GetLocaleText 0x825AA818 (the localized string),
  GetLocalizedFormatStringCustom 0x825AAAA8 (the pattern with one string argument), GetLocalizedTime 0x825AAC08 (seconds clamped at
  0 -> BuildTimeFormatString 0x8290EB38 with hours / minutes / seconds / hundredths). Field types: FEBackEnd::ProcessSpeed 0x824FE968
  (imperial x 2.25 + ID_COMMON_MPH, metric x 3.6 + ID_COMMON_KMPH, "%s %s"), ProcessDistance 0x824FE848, ProcessTime 0x824FE900
  (+ ID_COMMON_METRIC_TIME). Port: `HudHomScoringScreen` (`units`, `time_text`); the speed row was "undefined" before. INFERRED: the
  time separators ':' / '.', the widths, a field's ".N" as its decimals. Checked: homfree3 frame 440 "30 MPH 3,000" (imperial
  profile), rendering test for `time_text`.

## 19. Hall of Meat: body tweaks, the heavy landing, the drop height (2026-11-17)

- **Body tweaks (R).** UpdateBodyTweaks 82DAD728 (in the air drop 82DAECB8, so only while airborne, before or in the wipeout): the
  PhysOut Trick wipeout gesture (Processed2916 / 2920, WipeoutGestureStickX / Y) past the threshold (scoring_wipeouts
  0x9C494E9614FA5ED6) picks the authored tweak (0x5717CFCCCA59BD47, BodyTweakAttribData 0x18: ID, direction, hold frames,
  points; four in the retail data, tweak 0 = 15 frames / 500 points) within pi / 4 of it; holding the same one counts frames, its
  slot's time and rotation (the combined rotation since +2100), and reaching its hold frames adds its points once. The run-up
  82DAD528 = curve(+2340, tweak-2 entity hits) + curve(+2100, tweak 1's time) + curve(+2740 / +2660, whole spins of tweaks 3 / 0)
  + the points. Ported from the Skate 2 port's wipeout_skate3.rs into hom_bail.hpp; test `hom_bail_bonus` holds tweak 0 for its 15
  frames (500). The things hit: section 21.
- **Heavy landing (R).** Wipeout request 6 (the bad landing, its value the speed into the ground; the Fill's special wipeout info:
  kind 1 / 2 when the left / right foot was planting, else 0 both feet) -> 82DAEDC8 keeps the feet's speeds 3 ticks -> 82DADB48 on
  entering the wipeout: bone 15 (left foot) curve(+2420, speed) x the damage scale (+3068), bone 14 (left toe) that x the toe scale
  (+3064, 0.4), 19 / 18 the right foot's, through DamageBone 82DAE6F0. Port: main.cpp at Enter WipeoutGround (`BailDamage::hit`,
  `StatsFeed::heavy_landing`). INFERRED: kind 0 (the port publishes no PhysOut Air foot-planting flags).
- **Drop height (fix).** The score feed never set the input's damped COM, so every drop read 0 m (sections 15 / 17's runs). The
  Hall of Meat frame now takes the skater's physical COM (INFERRED: SystemReckoning +64 as the camera subject's Reckoning64).
- **Checked (hidden, free skate with SKATE3_TEST_HOM_MODE, DownTown).** tweak2 (`launch 6 90 14`, manual bail LT+RT+LS+RS at tick
  150, right stick up held): 16,015 = speed 3,770 (15.0 m/s) + drop 1,245 (10.5 m) + air 4,500 (3.08 s) + body tweaks 500 + the
  bones; heavy1 (`launch 2 90 22`, landing on the board): "HOM heavy landing at 21.7 m/s: each foot 31.3 damage", bones broken at
  once (slow-motion camera the next tick), 27,409. 0 validation messages.

## 20. The intro fly-through's dutch roll (2026-11-17)

- **R.** ICECameraMover::UpdateTransformationMatrix 0x828F2C38 passes the take's DUTCH (a 16-bit turn) to CreateWorldCameraMatrix
  0x828F3450: forward = look - eye, the side and up rows from the scene up, then ICE::SinCos(dutch) turns the side and up rows about
  the forward one: the same rotation as the replay's ICELITE matrix, which replay_host.hpp turns into FreeFlyCamera roll = dutch x
  2 pi (exact at any pitch: the unrolled up is the projected world up). Decompiles: research/private/tu3/symbols/trickguide/r5.
- **Port.** main.cpp's NIS camera sets `roll = dutch x 2 pi` (it was 0). The Ninth Dimension intro (ots_dwtn_04_intro) rolls 4.9 deg.
- **Checked against the retail capture** (party-play-fisheye-retail-vs-port.png, the banner shot at take 6.52 s): the orange bar's
  top edge falls 19 px over 400 px in retail (325 -> 344 at x 200..600 of the 800-wide panel); the port's was flat (346 -> 347) and
  now falls 19 px (338 -> 357). Hidden run dutch1: 0 validation messages.
- Still not done: the take's audio (99_9133_ots_carve).

## 21. Hall of Meat: the people, vehicles and props a bail hits (2026-12-22)

- **What counts (R).** Pedestrian 82E38FB8, Vehicle 82C3C150 and DynamicObject 82C54618 ::OnEntityCollision set the skater's bit in the
  thing's collision flags for every solved contact with his body or his board (cleared each frame, 826BE4F0).
  CollectNearbyEntitiesForScoring 82761460 hands the scorer those within 3 m (people) or 8 m (vehicles, props), 8 of a kind at most.
- **The scorers (R).** Only in the wipeout (82DAF1D8, after the end of an air part and before the drop): a colliding thing the tracker does
  not hold yet is added (EntityTracker::Add 82DAF820, 8 at most) with its points, and counts for tweak 2 (+2168) while that body tweak is
  the current or the previous one. Reset with the rest at the bail's start (82DAD0A8).
- **Points (R, scoring_wipeouts/default).** People 1000, type 11 (security guard) 500: 9E620977A93D37BA, default 96276C7210F1FDD2. Vehicles
  1500, types 19 (suv) and 20 (truck) 2000: FF1CED9B60B28CDA, FC8A190E55A10559. Props 0 / 500 / 1000 / 1500 for categories 0 to 3, default
  1000: D0E1C97AF413A1D3, F54CF3579C22165B; a prop's own points (livingworld_dynamicobject_characteristics 86C688789D40C9D5) go first when
  they are not -1. A person's or vehicle's type: livingworld_entities -> ScoringEntityType (E356ED00ABF1D7F0) -> EntityType.
- **Port.** `hom::BailBonus::hits` / `points` (hom_bail.hpp); main.cpp reads the solve's rows right after the tick (`hom_touching`). A row with an
  impulse stands for the contact spy; the distance limits have no use there (a touching thing is nearer than that). Test `hom_bail_bonus`.

## 22. Hall of Meat in the story: the bail's score, its rows for hits and tweaks (2026-12-22, story audit)

- **Which challenges (R).** The rule of section 15 holds for every activity: 82568EE0 turns the visuals on for the challenge types 31 (the
  story's Hall of Meat) and 33 (its battles) and off for the rest. The other graphs switch them off once more in their setup and on again in
  `complete`; `objectives_multiplayer/setup_code_common`, which `hom_challenge` runs, does so only for a challenge with `DisableHOM`.
  Until this the port knew the flag only in a party, so no Hall of Meat of the story ever showed a bail's score or its slow-motion shot.
- **The rows for hits and tweaks (R, the movie's UpdateBonusScoring).** HOM_GetBonusCollisionData = [cars, props, tweak (boolean), people,
  skaters]: how many are NEW; HOM_GetBonusCollisionScore = [each new car's points, each new prop's, the tweak's points (a number), each
  person's, each skater's], an empty list = [" "]. The movie adds what it gets to its own totals, so every hit is handed over once.
  Port: `hom::BailBonus::take_news` -> `HudHomScoringScreen::News`. They were always empty, in a party and in free skate too.
- **A metric row shows (R, UpdateMetricsScoring)** above its threshold, or when its flag (HOM_GetBonusData [5 + i]) is set.
- **`Trick.GetHOMScore(id)` (R, 8283DDE0)** = BailScoringOutData word 299, the number on the display. `hom_challenge`'s
  `run_challenge/wipeoutover` compares it with the best bail so far and pins the better one for the highlight reel.
- **Port.** main.cpp has one block for a party, a challenge and free skate (`hom_visuals`: the external-input word's bits 4 and 0x200);
  `ChallengeBridge::hom_visuals`. Log: "HoM score shown", "HoM score hidden (...)", "HoM score bonus: ..." (before: PARTY_PLAY / FREE_SKATE
  in front). Not ported: states 999 / 1000 (nothing in the story needs them) and the free-skate activity `hall_of_meat_sp_flow_manager`,
  which ChallengeHOMManager starts after a bail that is a personal best. Test: ctest `challenge_bridge_hom_univ_01`, `hom_bail_bonus`.
