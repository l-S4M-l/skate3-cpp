# Career story: the whole career playable (branch `career-story`)

Started 2026-11-14 (Claude side session). Goal, set by the user that day: the complete Skate 3 career playable in the
port from a new profile to the ending, every DLC pack included, TU3-faithful, reading the game's own files at run time.
The full goal text and "done when" list are in the session notes (`career-story/NOTES.md` in the shared notes folder)
and summarised in `HANDOFF.md` (entry CAREER STORY). This file is the plan, the design and the running log.
`research/CAREER_CHAIN.md` stays the per-challenge list (goal item 5).

Labels: RECOVERED (read from the user's retail data or the TU3 image), INFERRED, PROVISIONAL (HOST stand-in).
TU3 addresses are from the partial-symbol database (own copy `research/private/tu3/symbols/sk83_tu3-career-story.i64`,
dumps under `research/private/tu3/symbols/career-story/`); names there are supplied annotations, checked against code.

## 1. Where the port stood (2026-11-14, main c57eb08)

* Challenge data came from a converted bundle `private/missions/*.s3mission` made offline by
  `tools/mission_data/prepare_district.py` from a Python export of db.big (`private/mission-data`). On this PC the bundle
  was S3MIS017 (5 Nov): older than the S3MIS020-022 career-chain work, which had only ever run on Drifty's machine.
* `MissionHost` (viewer/examples/mission_host.hpp) completes a challenge when every owned objective's Lua predicate has
  latched. There is no challenge state machine: no countdown, timers, scores, rounds, opponents or fail paths except
  Follow-the-Leader's. Families with nothing behind them: race / Deathrace, Hall of Meat, Own the Spot / Lot scoring,
  street / vert contests, 1-Up, Domination, S.K.A.T.E., team challenges, Anywhere films.
* Completion handlers were "followed" statically by the packer (straight-line calls only); reward unlocks, teammates,
  brand tiers, NIS and movies were dropped or logged.
* The deck viewer (the game) plays no movie; only `skate3_startup_viewer` does (viewer/src/startup_movie.hpp).

## 2. What the retail data holds (RECOVERED)

* db.big: 493 `challenges` records (347 single-player candidates: University 95, DownTown 88, Industrial 83, SkateSchool
  13, Maloof 13, Black Box 11, StartPark 7, no district 37), 114 `challenge_stategraph`, 398 `challenge_states`,
  955 `challenge_messagehandlers`, 1,369 progression records (280 completion actions). The DLC packs add 190 records
  (Maloof 41, San Van Party Pack 44, After Dark 18, Skate.Create 6, Danny Way 81).
* A challenge's behaviour is its state graph: states, each with message handlers; a handler is a Lua 5.1 bytecode blob.
  Example `objectives_shared` (films, photos, Own the Spot, Follow-the-Leader ...): initial, pin_player, make_objectives,
  prefilm_display, nis_overview, wait_for_assetload, check_ai, wait, countdown, challenge_running (timerexpired, wipeout,
  linetimer*, trigger*collision, allobjectivecomplete, objectivecomplete, leftobjectivescoringboundary,
  didnotgetenoughpoints, objectivefailed, sequencebegin, usemarker), challenge_cleanup, killed_it, highlight_reel,
  end_options (hudretry, hudcontinue), restarted, global (restartchallenge, abandonchallenge), complete, setup,
  spawn_player. Other graphs: 1up, contest, contest_shared, domination, hall_of_meat(_sp, _sp_flow_manager),
  hom_challenge, race, tutorials, teleport, goto, freeskate*, createaspot, the progression graphs.
* Every handler chunk has one statement: `function h_<handler key>(self, message, vars, sharedvars, globalvars)`
  (929 of 965 chunks; 36 take `(self, message, vars, globalvars)`; names from the chunks' debug records). Global calls:
  `ChangeState` (672), `print`, `assert`, `cMsgEnterRealTime`.
* The bytecode uses 72 Lua modules / 558 distinct members (counts in the notes' `bytecode-natives.json`): HUD2 69,
  FrontEnd 34, Objectives 33, Online 29, AI 26, Trick 22, Challenge 20, CreateASpot 17, FollowTheLeader 16,
  VisualIndicators 15, Race 13, GameMode 13, ChallengeTimer 11, DMO 11, Service 11, ChallengeStatus 9, ChallengeSpeech 9,
  NIS 9, HighlightReel 8, Progression 8, Spline 8, Map 7, ... Unlock (MilestoneEarned, UnlockProgressionReward,
  UnlockTeammate), Actions.ActivateAction, Events (Defer / ExecuteEventsAndChangeState), TeamBrand, Achievement, SkateFeed.
* Objectives are Lua SOURCE strings (1,828), compiled by the game's Lua at run time.
* Lua: 5.1.4 (version string 0x8216EB28), lua_Number = 4-byte float (chunk header 1B 4C 75 61 51 00 01 04 04 04 04 00),
  number format "%.14g" (0x82FDDE4C).

## 3. How TU3 runs it (RECOVERED unless marked)

* `ChallengeRuntime::cLuaPostOffice::RouteMessage` 0x82D04D48: a message id -> the subscribed `cStateGraph`s; each gets
  the message (`sub_82D05D38`).
* `ChallengeRuntime::cMessageHandler::ExecuteScriptedHandler` 0x82D06DF8: formats `h_%016I64X` with the handler's key,
  fetches that global, pushes five values already on the stack (self, message, vars, sharedvars, globalvars) and calls
  it with 0 results.
* `self` is a userdata with the metatable `MultiDataProviderMetaTable`; its `__index`
  (`cLuaStateManager::MultiDataProviderMetaTable__index` 0x82D9ED98) hashes the key string (Attrib::hash64) and looks the
  field up in the graph's data containers in order (`cStateGraph::AddDataContainer` 0x8274C820: the challenge's Attrib
  instances), pushing the first hit through `cLuaAttributes::PushAttributeValue` 0x82D9D420.
* `vars`: the activity's table, kept in the Lua registry under the activity's name, created with `kActivityID`
  (`cStateGraph::PushActivityVars` 0x82D057C0); persistent copies go through `PersistentDataSerializer` (0x82E92DB0 /
  0x82E92F50 / 0x82E93068).
* Managers behind the modules: `Sk8::Challenge::cActivityManager` (StartMainChallenge 0x82BD0490, RestartMainChallenge
  0x82BD2008, CompleteChallenge 0x82BD2090), cChallengeObjectivesManager, cChallengeRaceManager, ChallengeHOMManager,
  ChallengeAIManager, cChallengeCharacterManager, cChallengeDMOManager, cChallengeTimerManager (AddTimer 0x82D57B20),
  cChallengeCalloutManager, cChallengeCrowdManager, cFilmManager, cHighlightReelManager, cChallengeDLCManager,
  cChallengePresentationDirector, cVisualIndicatorManager, cChallengeTeleportManager, cChallengeSignUpManager ...;
  Lua modules are `Lua::Module<Name>`.

## 4. Design

Run the game's own state graphs and progression handlers instead of re-implementing each challenge family or packing
"followed" operations:

1. **Lua as TU3 builds it** (done): float lua_Number (missions/CMakeLists.txt copies the Lua sources into the build tree
   with only luaconf.h's number type changed); `missions/src/lua_chunk.cpp` re-emits a retail chunk for the x64 host
   (size_t 4 -> 8 in string lengths, nothing else).
2. **Retail challenge database at run time**: db.big's challenge / progression / stategraph banks plus the DLC packs'
   vaults through `assets::AttribDatabase` (load_attrib_database_with_dlc + add_collections); locators, trigger volumes
   and props from the world streams and missions.big (readers exist: world_district.cpp, load_group_locations, world
   DMOs). Replaces `private/missions/*.s3mission`, `private/mission-data/*` and worlds.tsv (research/RETAIL_DIRECT.md).
3. **State-graph runtime** (`missions/src/state_graph.cpp`): activities, states, the post office, ChangeState, timers,
   `self` data providers, vars / sharedvars / globalvars, persistent data; natives are registered per module; a native
   the port does not have yet is reported once (`MISSION_NATIVE missing Module.Function`) so coverage is measurable.
4. **Managers** behind the natives, each ported from its TU3 manager, reusing what the port has (objective runtime,
   leader AI, scoring feed, HUD movies, living world, park editor, save hooks).
5. **Presentation**: HUD2 / FrontEnd natives onto the retail movies the port already loads; NIS from scene.big; movies
   through viewer/src/startup_movie.hpp in the game exe.
6. **Progression** by running the progression graphs (Actions / ChallengeStatus / Unlock / TeamBrand / Achievement ...)
   against SKATER.P through the save hooks, so every completion awards what TU3 awards.
7. **DLC**: the packs' vaults merged the way TU3 does it (cChallengeDLCManager, LoadUnlocksFromFiles 0x82505220,
   IsUnlocked 0x82503AE0; to trace), in the dev tree and the playtest layout.

## 5. Order of work

A. Foundation: 1-3 above, a console test that loads every retail chunk and walks every graph. 
B. `objectives_shared` end to end on University (films, photos, Own the Spot, FTL): setup -> countdown -> running ->
   fail / retry / kill it -> end options -> complete, with the retail result screens. University playable: tell the user.
C. The other graphs: tutorials + Skate School, race / Deathrace, Hall of Meat, 1-Up, contests (street / vert), Own the
   Lot + its activities, S.K.A.T.E., Domination, Anywhere photo / film, team challenges.
D. Progression: milestones, teammates, sponsors, rewards / unlock screens, save and reload.
E. NIS and movies up to the ending and credits; new career + Coach Frank + Skate 101.
F. DownTown, Industrial, the parks; then DLC pack by pack.
G. The scripted tests: every challenge to completion, and new profile -> ending.

## 6. Log

* 2026-11-14: branch, worktree, test build `.TESTING BUILDS\builds\career-story` (Release, built clean). Surveys of the
  runtime, the inventory, movies and DLC (notes folder: survey-*.md, inventory.tsv, progression_graph.tsv).
  Float Lua + chunk loader added.
* 2026-11-14 (later): `assets::ChallengeDb` (702 vaults, base + DLC, one database per vault), `skate3_challenge` library
  (`challenge/`): `graph_data` (find_challenge over the main bank and the packs' banks: 679 definitions, 24 graphs),
  `runtime` (the state-graph runtime, section 7 below), `lua_values` (`self`, arrays, RefSpecs, uint64 ids). Every native
  TU3 binds is a reporting stub (907 functions / 106 modules, research/TU3_LUA_BINDINGS.tsv); the 64 constant tables are
  filled (684 constants, research/TU3_LUA_ENUMS.tsv). Tools: `skate3_challenge_db_check` (ctest challenge_db_retail) and
  `skate3_challenge_run <data> <challenge> [--trace] [--frames N] [--post F:cMsgName[:Field=n]]`.
  First retail graph running: film_univ_05 (objectives_shared) goes initial -> pin_player -> make_objectives ->
  prefilm_display with the scripts' own prints and 0 Lua errors, then waits for natives that are not bound yet.
  Work list: the single-player graphs call 374 native functions in 49 modules (HUD2 52, FrontEnd 26, AI 25, Objectives 23,
  Online 19, Trick 19, FollowTheLeader 16, VisualIndicators 13, Challenge 12, Race 11, ...); objectives_shared alone ~115.
* 2026-11-14 (night): the 374 native functions the single-player graphs call were traced in TU3 (arguments, results,
  messages posted, evidence: session notes `tu3-natives-{ui,objectives,actors,presentation}.md` + `.tsv`).
  `challenge/offline_natives` (TU3's retail no-op stubs, offline answers of Online / SimulPlay) and `challenge/managers`
  (section 8) are in. A whole retail challenge now runs headless:
  `skate3_challenge_run "..\skate 3 data\game\data" film_univ_05 --trace --frames 900 --force 60 --force 90 --post 600:cMsgHUDContinue`
  goes initial -> pin_player -> make_objectives -> prefilm_display (HUD group, hudloaded) -> nis_overview -> setup ->
  wait_for_assetload -> spawn_player -> countdown -> challenge_running -> both objectives (forced) -> the 0.5 s
  Owned-pending timer -> challenge_cleanup -> killed_it -> highlight_reel -> end_options (results + continue / retry
  dialog) -> complete -> Challenge.CompleteChallenge type 1, with 0 Lua errors.
  Family sweep, headless, nothing forced: photos (photo_skate2), Anywhere photos, the skate.Park and Skate School
  tutorials (tutorials) reach challenge_running; Follow-the-Leader waits on its countdown delay; Own the Spot, race,
  Hall of Meat, street / vert contests and 1-Up stop in their setup state on a handful of natives not bound yet
  (Challenge.GetGameMode, Online.GetNumOnlineSkaters, Teams.GetName, ChallengeStatus.GetHighScore,
  Discovery.GetDiscoveryStatus, ChallengeManager.SetResetScoring, ChallengeSFX.PlayChallengeSFX,
  LivingWorld.ForceCullLivingWorld, SimulPlay.GetBestSimulPlayScore).
  The constant tables had 113 values read as float bit patterns; repaired (tools/challenge/fix_enum_float_bits.py).
  Not connected yet: objective EVALUATION (the predicates complete nothing; the dry run forces them), the game exe.
* 2026-11-14 (late): `challenge::build_retail_catalog` (the offline packer ported to run time; 545 missions, 0
  differences against a Python-built reference) and the deck viewer now builds its catalogue from the retail archives
  (`MISSION_CATALOG retail archives:` in the log; `--mission-bundle` keeps the converted bundle). Launcher
  `.TESTING BUILDS\career-story.bat`. Objective groups made by the retail graphs are evaluated by the challenge's own
  predicates (`Managers::set_catalog` / `evaluate(frame)` over `missions::ObjectiveRuntime`'s new group API). NIS natives.
  The progression graphs run (section 9): `skate3_progression_run <data> --start --complete <id>[:killed] ...`.
  User report: NPCs missing in the first challenge. Cause: the sign-up characters, leaders, sign-up indicators and mission
  props came from converted sidecars (private/missions/*.tsv, private/npcs/leaders) that exist only on another machine;
  being replaced by run-time reads (`challenge/retail_npcs`, in progress).

## 9. Progression (challenge/progression.hpp)

RECOVERED (tu3-stategraph-runtime.md section 7): the career is the Observatory's actions plus the progression state
graphs (`progression_stategraph` / `progression_state` / `progression_handler` in data/db/progressionbanks/main and each
DLC pack's progression bank: 247 graphs, 529 states, 327 handlers, 284 actions).

* An action (`progression_action`): a trigger list (field 40417FF1EFEFD7DB: `tObservatoryTrigger` {u32 kind, u32, u64
  target, u64 value}), a bool (EC7A860A5187B15D) and a state-graph reference. `Actions.ActivateAction(name)`
  (sub_82C1BF50) evaluates it at once (sub_82C1CA48: every trigger must hold) and keeps it in the active list when it
  does not fire. Trigger kinds: 0 reward counters [0..3] summed >= value (board sales), 1 at least `value` completed
  challenges of a `progression_group` (members: field EC1C213BBDBF1A68), 2 a challenge completed (status != 2), 3 never
  (script only), 4 counter [5] >= value, 5 counter [4] >= value, others ignored. A fired action runs its state graph.
  Re-evaluation: on a challenge status change, the active actions that watch it (sub_82C1C698); all of them
  (sub_82C1C178).
* The evaluator (sub_82C1AF88 / sub_82C1B048 / sub_82C1B1A8): graphs run strictly one at a time, first in first out,
  each until it enters `complete`; then it is reset and destroyed and the next pending one starts. Their handlers get
  `self` = {}, `vars` per graph, `sharedvars` = {}, `globalvars` = ONE persistent table (the only Lua table in the save).
* `ChallengeStatus.EChallengeCompletionLevel`: Owned 0, Killed 1; 2 = not completed.
* `Events.*` work on the current state's own `Events` list (`tChallengePresentationEvent` {type, arg1, arg2, mask}; the
  args are strings in the vault). Seen in the retail graphs: type 5 = NIS (02_Reda_Passes_Baton, 03_Reda_Leaves_Shingo,
  04_Meet_Photographers, Create_start_intro), 8 = teleport to a locator in a world, 64 = movie (skate_park_flyby),
  28 and 68 not named yet. `ExecuteEventsAndChangeState` changes state when the group is released,
  `DeferEventsAndChangeState` at once (the deferred group is started later by the game).
* What the port runs today, headless: a new career (`starting_stategraph`) activates tut_sksc_01, the Skate School
  teleports and ftl_univ_02; each completion fires its retail `*_complete` action: the next challenge, its auto sign-up,
  the NIS / movie events, `Unlock.UnlockProgressionReward`, `TeamBrand.UnlockTier`, `Unlock.MilestoneEarned` /
  `UnlockTeammate`, `SkateFeed.SendMessage`. The Kill It branch of photo_univ_05 (sbm_single_photo_kill vs _own) is
  taken by the script itself. Each DLC pack's `*_starting_stategraph` activates its challenges at every career load until
  it has fired (section 10). What each reward / unlock / tier / teammate is in the save and on screen: sections 10, 16, 17, 50.

## 8. Managers and host (challenge/managers.hpp)

The natives' observable state lives in the library; what the game shows or does goes through `Host`:
`request` (do / show it: HUD2.Show, AI.PinAI, ChallengeSpeech.* ...), `query` (a value only the game knows; without an
answer the native returns what TU3 returns when there is nothing) and `finished` (whether a HUD group has loaded, a
presentation group / highlight reel has played, a teleport fade has ended; default: at once). RECOVERED contracts:

* Objective groups are handles (TU3: the cChallengeObjectiveGroup pointer as lightuserdata), the same value as the
  `ObjectiveGroup` field of every objective message. `MakeObjectives(player = -1, attribName = "Objectives", mask)`
  reuses the (activity, player) group; `MakeObjectivesFromGroup(player, index (1-based), attribName, mask, flag5, flag6)`
  always makes one from element `index` of ObjectivesOwned / ObjectivesKilledIt (a challenge_objectives_group whose
  Objectives are added; its PointRequirement 0C0CFEFB9FC6EB73 adds the points objective); `CreateObjectiveGroup` +
  `AddObjective(group, RefSpec)`. These natives take no `self`: the activity is the one being delivered to.
* `ActivateObjectives` 0x82C6D168 by ObjectiveFlow {type, count}: 0 all, 2 the first `count`, else sequential;
  Disabled -> Active when the objective's activation mode is 0, else Enabled; `objectiveactivate` per objective.
* Completion (`ForceComplete` 0x82C6F8C0 / evaluation): Complete, `objectivecomplete {ObjectiveGroup, ObjectiveIndex
  (0-based), RequiresHighlight, IsPointObjective}`, then `allobjectivecomplete {ObjectiveGroup}` when every objective is
  Complete, then the flow again. All objective messages are queued, never sent immediately.
  `FailAllObjectiveStatus` only sets Failed; `ResetObjectives` sets Disabled and re-activates; `ResetObjective` does not.
* HUD groups: `HUD2.CreateGroup(name, count, {eHUDComponent...})`; `cMsgHUDLoaded {GroupHash}` is queued once the
  group's components have loaded (a group without components never announces itself offline); `HUD2.GetGroupHash(name)`
  and GroupHash are both float((int32)h), h = 0xFFFFFFFF, h = h * 33 + c.
* End screen: `FrontEnd.Results_*` and `SetEndChallengeOption(slot, eSk8BEEndMissionOptions)` fill a results model,
  `OpenContinueRetryDialog` opens it; the answer comes back as `hudcontinue` / `hudretry` (/ `hudcomplete`).
* Presentation groups: `AddPresentationGroup(self)`, `AddPresentationEvent(group, event struct)`, `StartPresentation`;
  `cMsgPresentationEventGroupFinished {ChallengePresentationGroup}` queued after the last event.
* Highlight reels: pins by id; an empty reel completes at once; `cMsgHighlightReelComplete` is sent immediately.
* `AI.RepositionAI` -> teleport fade -> `cMsgTeleportTransitionFinished` queued (the whole rule: section 49); `AI.PinAI / UnpinAI` flag the slot
  (0 = the career human); `AI.LoadPaths` is a stub returning 0.
* Simplifications still in managers.cpp (each marked there): fraction objectives are counted like plain ones;
  RequiresHighlight, the unique-trick group and the failure HAL text come from host queries; the points objective's
  accumulation is not fed; ActivateChallengeStartObjectives / SetObjectiveStatus do not start the objective's own
  presentation or indicators.

## 7. The state-graph runtime as ported (RECOVERED rules; trace notes: `tu3-stategraph-runtime.md` in the session notes)

* A state's run-time key is the 64-bit FNV-1 of its Name (`ChangeState` 0x82D05F10, template build 0x82D066E0). Three
  states are special by name: `global`, `initial`, `complete`.
* A handler matches a message by the u32 id in its record (6931057318D2132E), never by Name. The id is EventSys::Hash32
  0x82B92B98 (Bob Jenkins lookup2, a = b = 0x9E3779B9, c = 0xABCDEF00) of the message class name: cMsgStateEnter F0D714B1,
  cMsgStateExit 67D6355C, cMsgTimerExpired 69572ED6, restartchallenge 1CFE4364, terminatechallenge 112AD959.
* Delivery (sub_82D05D38): the current state's handlers with that id in array order, then `global`'s; all run. Arguments
  built once per graph per message: message table, `self`, `vars`, `sharedvars`, `globalvars`; the global `ChangeState` is
  re-bound to the graph first. TU3 calls unprotected; the port uses pcall and reports `CHALLENGE_LUA error`.
* A graph is subscribed only to the ids its current state and `global` handle (sub_82D05328); recipients of a message are
  fixed when routing starts (RouteMessage 0x82D04D48).
* `ChangeState(name)` is deferred: an event on the same FIFO queue as posted messages (EventSys queue 6), drained once
  per sim frame after the challenge update, looping until empty (0x82B92890). The transition (sub_82D05980): dropped when
  the graph is inactive or the state is unchanged; `stateexit` to the old state (synchronous, this graph only, empty
  message table); unsubscribe; set the key (even when the state does not exist: the graph is then dead until reset);
  subscribe; `stateenter`; entering `complete` fires the native completion callback.
* Start (sub_82D051A8): active, queued ChangeState("initial"); a graph that kept a state is only re-subscribed.
  Reset (sub_82D05250): inactive, unsubscribed, `vars` cleared, no state.
* `vars`: Lua registry table keyed "0x%016I64x" of the challenge record's key, created with `kActivityID` (that u64 as a
  float); one per graph; cleared only by reset (not by restart); never saved. For challenge graphs `sharedvars` and
  `globalvars` are fresh empty tables on every delivery (no retail challenge handler uses them). Progression graphs:
  `self` = {}, `globalvars` = one persistent table (the only Lua table in the save), one graph at a time, FIFO, each
  until `complete`.
* `self` (MultiDataProviderMetaTable__index 0x82D9ED98): the challenges record, then its global data, then its local
  data; the first whose CLASS defines the field supplies it (absent everywhere: nil). Type table
  (BuildAttributeTypeTable 0x82D9D100): numbers, booleans, text; enums of the game table as numbers; RefSpec userdata
  (ClassKey / CollectionKey / IsDynamic, any other name = an attribute of the referenced collection); arrays 1-based with
  `.Count`; tTriggerVolumeInstanceID as uint64 userdata; struct types as a lightuserdata pointer to the element (natives
  read them); other types nil.
* A field its class defines but no record of the chain fills is nil as well, a number or a boolean too (82D9D420 finds no
  node, 82D9D508 pushes nil; an array is one without elements). The game's own C++ readers take 0 / false there, the scripts
  test `== nil`. Until 2026-12-27 the port gave them 0 / false, which showed in three places: a Hall of Meat's
  `cleanup_challenge` (`EndTeleport == nil`, all 25) puts the player back at the sign-up place; a demo that reached its
  `DemoTargetScore` shows its reel (`KilledItScore ~= nil` leads to a branch without one); the ten anywhere films have
  `TotalFilmTime` 30 but no `FilmTimerLowLimit`, so nobody says after 30 seconds that time is running out.
* The arguments of a native: a whole number is ROUNDED, half away from zero (GetInt 829252F0, with a default 82925390), so a
  pro's adjusted score of 1234.6 stands as 1235 in the standings and on the results page; a yes / no with a default counts
  only when it is a real one (GetBool 82925280), a missing one is the default, which is true for `LeaderboardSetTurn` 3 and 4,
  `LeaderboardHUDSetShowPlayers`, `LeaderboardHUDSetTeamHighlight`, `LeaderboardHUDSetVariantType`, `EnterNISUsingDefinition` 4,
  `ResetObjective(s)`, `MakeObjectivesFromGroup` 5 and 6 and `GetCurrentNumCompletedObjectives`. All calls of all graphs were
  compared with this on 2026-12-27: only the rounding was missing.
* Timers (cChallengeTimerManager 0x82D57960): sim frames (`(int)(seconds * 60.0f)`, times back as frames * 0.016666668f,
  -1 for an unknown id); a countdown posts `timerexpired {TimerID}` to every subscribed graph on the update that finds it
  at 0 and is erased at the next update unless ResetCountdownTimer revived it.
* Activities (cActivityManager): StartMainChallenge 0x82BD0490 (the previous main goes to the pending-reset list; the new
  graph starts at an update once the host is ready), RestartMainChallenge 0x82BD2008 (`restartchallenge` synchronously at
  the next update unless told not to), CompleteChallenge 0x82BD2090 (reset pending when global-data field
  0x122DB7B0F026DBEC is 0 or 3; the host's sub-controllers are told; the graph itself gets no message), terminate
  (`terminatechallenge` synchronously, then reset). Global activities (the octree of walk-in challenges, suspend / resume
  around a main challenge) are the host's here: the Own the Spots and the walk-in teleports (sections 58, 59), the world's own scripts in
  `challenge::WorldScripts`.
* HOST differences, deliberate: handlers run under pcall; `print` (a no-op in TU3) is shown while tracing; a dispatch
  that queues more than 100,000 events is cut.

## 10. Rewards, unlocks, the team (challenge/src/progression_rewards.cpp; trace notes `tu3-natives-progression.md`)

All RECOVERED from TU3 (addresses beside each rule in the code and in the trace notes).

* **Completion** (ProgressionManager sub-controller 0x827CDB10, called by cActivityManager::CompleteChallenge with
  Challenge.EActivityCompletionType: 0 Abandoned, 1 Owned, 2 Killed): `Progression::complete_challenge(id, type)`.
  Abandoned does nothing. Else 0x827CDDD8 pays: the challenge's global data has two
  `Observatory::tObservatoryProgressionReward` blocks `{u32 cash, u32 boardSales, RefSpec[] -> progression_rewards}`:
  block A (field 047ED7FFBB024AB8) on the FIRST completion, block B (67699C4B88712759) for a Killed completion of a
  challenge that is not Killed yet. Board sales go to RewardData tuples 0 (A) and 1 (B), cash to the balance (tuple 4) and
  the lifetime total (tuple 5); the board-sales / cash actions are evaluated. Then 0x82C1D878 records the tier
  (ChallengeStatus level 0 Owned / 1 Killed), evaluates the actions that watch the challenge and takes it off the active
  list. An Own the Lot activity (global-data field 9233A3E52805D3FC = its parent challenge) pays its parent as Owned when
  the parent is not completed and every activity of the parent is. Example (data): photo_univ_05 A {0, 7500}, B {0, 1875}.
* **Unlockables** (Sk8::BE::UnlockablesBackEnd): ONE table for the 13 categories (LOCATIONS 0, CHARACTERS 1, REPLAY 2,
  EGGS 3, GESTURES 4, CLOTHING_UNLOCK 5, CLOTHING_SPONSOR 6, SKATEPARK_SET 7, ENTITLEMENTS 8, WORLDS 9, CHALLENGES 10,
  MOVIE 11, DLC_PRODUCT 12), an item = FNV-1 32 of its name. A reward is a `progression_rewards` record (Category and Name
  through its parent collections): `Unlock(category, FNV(name))`. The saved array (500 slots) is `Progression::unlocks`;
  the packs' `data/unlocks/*.unlock` lines fill `dlc_unlocks` at every start (never saved).
* **Natives**: `Unlock.UnlockProgressionReward(name, show)` (unlock + the reward key into the saved "to show" list when
  `show`, else the transient list of the reward summary), `Unlock.MilestoneEarned()` (a counter that keeps the reward
  flow pending), `Unlock.UnlockTeammate()` (next team member active; members 1..4 set brand bits 401..404),
  `TeamBrand.UnlockTier(asset)` (BitIndex of the `challenge_team_brand` record, class in data/db/skatercollections, in the
  512-bit set), `Notifications101.Show101` (Skate 101 popup; closing it posts cMsgHUDComplete, which the tutorial graphs
  wait for).
* **Career start / load**: `game_load()` = SetFlags(4) 0x827CCFA0: every persistent leaf `progression_action` that has not
  fired is activated (the base `starting_action` and each pack's own starting action), then every active action is
  evaluated. `activate_unlocked_challenges()` = 0x827CFE50: a `challenges` record whose name is unlocked in category 10
  becomes active (the presell pack's otl_bbx_01 / 1up_bbpk_01).
* **Reward screens** (not in the game yet): once a completion set `dirty` and no progression graph runs, a non-empty
  tracker pins the player and opens FERewardSummary (FE state 64: owned / killed board sales and cash, total, the unlock
  categories of the transient list); Continue plays the first reward speech, then state 65 (the saved list) and 66 (the
  teammate popup) while their counters are set.
* Check: `skate3_progression_run <data> --start --complete tut_sksc_01 --complete ftl_univ_02 ... [--list]` prints what
  each completion pays and unlocks.

## 11. The game side (viewer/examples/challenge_bridge.hpp, mission_host.hpp)

* `ChallengeBridge` is the deck viewer's `challenge::Host`: it owns the challenge Runtime + Managers, starts the accepted
  challenge's graph, adopts MissionHost's objective runtime (the predicates keep running on the real telemetry), posts the
  game's messages (cMsgWipeout; cMsgTriggerEnterCollision for the leader in FTLEndVolume and the player in the boundary
  volumes; cMsgHUDContinue / RestartMainChallenge + cMsgHUDRetry from the end dialog; cMsgAbandonChallenge from Quit), and
  exposes what the graph asked for (pins, HUD components, timers, central messages, the end dialog, the result).
* MissionHost in retail-graph mode: `graph_won` (the result presentation edge: `presented_wins()`), `graph_failed`,
  `graph_completed` (the career, after the end dialog's Continue reached `complete`), `graph_abandoned`,
  `graph_retry` (Retry; the graph moves everyone itself: section 49).
* `skate3_challenge_bridge_check <data> <id> [...]` drives both without the renderer; `--all` runs every catalogue
  challenge (2026-11-14: 100 of 545 end Owned: films, follow, Hall of Meat, tutorials, 1-Up; where the other families stop
  is in the session notes `bridge-sweep-20261114.tsv`).

## 12. Own the Lot and the DLC templates (2026-11-14 evening)

* The lot (`own_the_lots`, graph `freeskate`) has an empty graph: one `initial` handler that returns. Its activities
  (`freeskate_activities_*`, graphs `freeskate_ol_gap_tag / accumulation / trick_list / simultaneous_trick / survival`,
  ChallengeType 42, Global 0) carry the play; the lot is paid as Owned when every activity of its
  `OnlineFreeSkateActivities` list is completed (0x827CDB10; `Progression::index_lots`). Contracts: session notes
  `graphs\freeskate-contract.md`, `graphs\freeskate_ol-contract.md`.
* RECOVERED from the data: an activity's parent field `9233A3E52805D3FC` is a ClassRefSpec (16 bytes, the key FIRST; the key
  is the hash of the lot's record name). `OTL.GetOTLChallengeParent(self.Name)` (0x82857190) returns the lot's `self`; the
  scripts read `.Name` and `.OnlineFreeSkateActivities` from it. The survival activities name a lot that does not list them
  (not offered); `otl_ind_01_*` name no lot at all (the retail script would dereference nil).
* The activity's objective group is `Objectives.MakeObjectives(0)` over `challenge_global_data.Objectives`; in a one-skater
  session the simultaneous-trick graph replaces it with `MakeObjectives(0, "ObjectivesSolo")`. The catalogue gives the
  activity that list as its group (ObjectivesSolo when the record has one).
* The graphs ask `ChallengeStatus.IsChallengePassed(name)` about the lot and every sibling (progress message
  `ID_CHALLENGE_OTL_ACTIVITY_PROGRESS` n / count, the More Activities option) and `Trick.GetCompletedSequenceScore(0)` /
  `GetCompletedSequenceGrindDistance(0)` while handling the objective message of a completed sequence (accumulation,
  simultaneous trick): the bridge answers from the career and from the player's last sequence.
* The lot's sign is the list of its activities, the player picks one: section 58. The end screen's More Activities (option 18, 825F13F8) is the
  Continue path plus `SignUp.SetAutoSignUp(<lot>)`: the list opens again, where the player is (an Own the Lot moves nobody, 82D55BF0) and
  before the game's own view (825F18B8: no sign-up camera this once).
* RECOVERED from the packs: a DLC record's parent template is in one of its pack's own vaults
  (`data/db/dlc_mmcn_local_data_framework`, `data/db/dlc_dwgh_local_data_framework`,
  `data/db/challenge_local_data/dlc_play_freeskate_activities_*`, the packs' banks). `ChallengeDb::parent` searched only the
  record's vault and the three main vaults, so every DLC challenge lost its inherited fields (TimeLimit read as nothing: the
  pack's lot activities timed out in the first frame). Now the pack vaults are searched (once per class and key).
  `skate3_challenge_db_check <data> --challenge <id> --field <Name>` prints where each record gets a field.
* Headless state: `skate3_challenge_bridge_check <data> --all` 303 of 545 end Owned / Killed (was 180); the full career with
  every lot activity pays all 17 lots (board sales 2,083,191, 9 milestones, 141 unlocks, no stalled graph).

## 13. Pro 1-Ups, trigger labels, the story's teleports (2026-11-14 evening)

* The career's 1-Ups are the six pro ones (`1up_dwtn_01`, `1up_dwtn_05`, `1up_univ_01`, `1up_sksc_01`, `1up_bbpk_01`,
  `1up_dwgh_01`: a `Competitors` entry, `ProGoesFirst`); the other 1-Up records are Party Play events. Contract: session notes
  `graphs\1up-contract.md`. The graph makes one objective group per skater (`Objectives.MakeObjectives(id)`) over the shared
  list `1up_sequence_anywhere`, whose predicate is `return true`: TU3 evaluates it in the SequenceComplete pass
  (OnSequenceComplete 0x82C6DB50), so it means "a landed sequence". The port polls predicates every tick, so in the
  challenges whose graph groups the list itself (`Mission::graph_group`: 1-Ups, Own the Lot activities) an always-true
  predicate counts only on the tick a sequence is landed without a wipeout (INFERRED).
* `Objectives.ResetObjective` on a completed objective makes it live again (82C73EB8; the 1-Up and Domination graphs reset the
  objective after every `objectivecomplete` and add several sequences up).
* The pro rides the challenge's recorded lines and scores what it lands there, times `AI.SetScoreBiasMultiplier` (easy 0.95 ... extreme 1.15), through
  its own ScoreModule as a contest's skaters do (CONTESTS.md 3; until 2026-12-26 the points were made up). What it does not land
  throws it off its board, and `cMsgWipeout` (82DF0878 sends everybody's) ends its run as the player's does: "<name> bailed", three
  seconds, the next turn. Where nobody rides (the headless checks without `--ride` / `--contest`) a SCORE MODEL (HOST) stands in: three landed sequences across the run whose total is
  base(level) x bias x (0.92 .. 1.08), base from the challenge's own `AIPathScoreThresholdMedium / Hard / VeryHard / Extreme`
  (Easy 0.55 M, Medium 0.9 M, Hard (H + V) / 2, VeryHard 1.1 V, Extreme 1.25 X). The graph itself raises the level from the
  player's last run score. Each landing completes the pro's group and `Trick.GetCompletedSequenceScore(id)` answers it.
  Headless: `skate3_challenge_bridge_check <data> 1up_dwtn_01 --frames 30000 --sequence-every 500:1400 --choice 29000:continue`
  ends Owned (the pro takes three letters).
* `ObjectiveTrigger.EnteredVolume / IsInVolume (guid, "<district>|<name>")`: the label is the editor's; TU3 looks the id up
  (0x82C65438). Some DLC records carry another district's label, so only the id decides now.
* Progression `Events` type 8 {locator, world} (the story's teleports: after the baton pass, to the DIY park, back from the
  park flyby, to a billboard ...): applied when the end screen is left and no auto sign-up follows (the sign-up arrival
  places the player otherwise): Actor::Teleport in the same world, a world load into another (as the walk-in teleports).
  The other event types (NIS 5, FMV 64, achievement 28, map tutorial 68) still finish at once.

## 14. Contest AI scores, the score rows, the player's scoring feed (2026-11-14 night)

* Contests (`contest_shared`: street, vert, demos; 29 challenges, 72 rounds; per-round table and message contract: session
  notes `graphs\contest-ai-scoring-contract.md`). Solo rounds: the script sets each AI's score itself
  (`Random.GetRandomNumberRange(SoloRunAIScoreMin, SoloRunAIScoreMax)`; several records store the range descending, which
  TU3's formula handles and the port's clamp did not: every solo AI scored exactly Max; fixed). Rounds where everybody skates:
  the graph only sees each skater's own `cMsgSequenceBegin / cMsgSequenceComplete / cMsgAirCompleted / cMsgGrindCompleted`
  and spot-volume trigger messages. A rider posts them as it lands its recorded line's tricks (CONTESTS.md 3). Where nobody rides (no line
  file, a headless run without `--ride`), `ChallengeBridge` posts them from a MODEL (INFERRED, a stand-in): per AI and round 4 sequences (cumulative) or 3 attempts (best single); round total =
  family rate x RoundTime, the rate (points per second) taken from the solo ranges of the same family (street University /
  Downtown 22-39, vert 44-67, street Industrial and demos 83-167, vert Industrial 56-94, Maloof 48-68, skate.Park 5 500-686,
  Danny Way DLC 300-400); best-single rounds 0.45 of that (the tuning knob); the metric rounds (air height / distance,
  grind length: no number in the data) plain ranges in metres. Posted values are divided by `AIScoreAdjustment` (the script
  multiplies an AI's points by it). Result rule (script): rank points per round, win = the local total equals the best.
* RECOVERED from the scripts: `cMsgAirCompleted` / `cMsgGrindCompleted` carry `Wipedout` as a NUMBER (`== 0` in
  contest_shared, `== 1` in skate), `cMsgSequenceComplete` as a boolean. The port sent a boolean in all three: the player's
  airs and grinds never counted in the contest's metric rounds. Fixed.
* The player's answers the contest needs: `Trick.GetNumTrickType(0, type)` from the trick groups of the sequence's tricks
  (by name; fallback a grind / any air), `Trick.GetCompletedAirHeight(0)` from the scoring telemetry,
  `Trick.GetCompletedAirHorizontalDistance(0)` from take-off to landing (HOST measure).
* Score HUD: the DPO HUD (title + one or two numbers: the 1-Up's leader / run score, an Own the Lot target) and the leaderboard HUD (value + rank
  per skater, a 1-Up's letters) of the graphs have the game's own movies (hud2/dpo, hud2/leaderboardhud). Central messages with `{0}` / `{1:points}` placeholders are filled from
  the graph's arguments. Objectives with `DisplayInHUD` false have no row.
* Seen in the game (hidden runs `oneup1`, `contest2`): a pro 1-Up through two rounds; a street contest's first round.

## 15. The story's movies and the milestone pages in the game (2026-11-14 night)

* Progression `Events` type 64 (FMV, 0x822FFF70: `FrontEndState_MoviePlayer::mMovieKey = hash64(arg1)`, FE state 24).
  RECOVERED from the data: the key is an `fe_movie` record of `data/db/skatercollections`; its `FileName` is the movie file
  (`<FileName>_english_ntsc.vp6` under `movies\`), its `volume` the level. The four story movies: `skate_park_flyby` ->
  `skate_park` (after DIY Skate Park), `create_industrial_intro` (milestone 2), `create_plaza_intro` (milestone 4),
  `filmer_end_outro` -> `film_ender_outro` (the final milestone: the ending); `create_stadium_intro` with the Monster contest.
* The game plays them when the end screen is left, in the order of section 50: the startup viewer's movie reader
  (`viewer/src/startup_movie.hpp`: VP6 through FFmpeg on PATH, EA-XA audio), the picture in a reserved UI texture drawn over
  everything. After 5 s A or Start brings up the game's "A Skip / B Cancel", A again skips (section 56; HOST: also the films TU3 never lets
  you skip). HOST stand-in for the FE movie player state. `--play-movie <fe_movie name>` plays one at
  frame 200 (test hook).
* FE state 65 (`screens/unlock/unlock_milestone`): one page per reward the progression saved with
  `Unlock.UnlockProgressionReward(name, true)` (the board-sales milestones); `FERewardSummary.GetMilestoneUnlockInfo()`
  gives the names / icons / descriptions. It opens after the rewards overlay; A pages it and leaves after the last page,
  which clears the saved list (0x826504E0 / 0x827CD150). `--test-milestone <reward>` shows one (test hook). The teammate
  screen (state 66): section 17.

## 16. The whole career in the game; what the story reaches (2026-11-14 night)

* Test hook `--career-complete all` (or a comma list): at start-up, pass after pass, every challenge the retail career has
  made available is completed (Killed It) through `Progression::complete_challenge`, as if played: a lot through its listed
  activities, an Own the Spot once discovery is allowed, never a Domination (it cannot be won). When nothing new opens the
  hook prints what it never reached, and from presented frame 200 the game presents what the completions queued. On a new
  profile (hidden run `ending2`): 304 challenges in 8 passes, all 17 lots paid, the five movies in story order
  (`skate_park_flyby`, `create_industrial_intro`, `create_plaza_intro`, `filmer_end_outro` = the ending,
  `create_stadium_intro`), the milestone pages, then the story's last teleport by a world load.
* What the story never reaches (42 catalogue challenges; RECOVERED: no progression action or group activation names them):
  `film_dwtn_08`, `film_dwtn_cplaza_01`, `hom_dwtn_05_sp / 07_sp / 09_sp`, `photo_dwtn_07`, `race_dwtn_03` (its `_ol` twin is
  the career's), `race_dwtn_01_ol`, `street_dwtn_04`, `vert_dwtn_03`, the six `*_ind_01` placeholders and `ots_ind_01`,
  `hom_indu_05 / 06`, `tut_school_01`, `tut_skpk_dwtn_01`, `tut_skpk_indu_01`, `tut_sksc_09`, `tut_univ_02`, `film_univ_06`,
  `photo_univ_09`, `street_univ_03`, `vert_univ_03`, and the 15 location 1-Ups (Party Play events).
* RECOVERED: progression group `race` = `race_dwtn_02`, `race_indu_01 / 02 / 03`, `race_univ_02 / 03`, `race_dwtn_03_ol`; the
  action `race_series_complete` (7 of the group) opens the last race `race_univ_04`. The port had refused every `_ol` id, so
  the last race could never open. The rule is gone: the other online variants are never made available by the career.
* Own the Spot: not activated by the progression. TU3 (`cChallengeOtsDiscoveryManager`; session notes
  `tu3-walkin-activities.md`): `Discovery.AllowDiscovery` (the action after `photo_anyw_11_complete`) enables discovery; a
  spot is discovered when the player is inside its `OTSTriggerBoundary` with no challenge running; an undiscovered spot has no
  sign-up and no map row. The port now does this (`Mission::spot_trigger_volume_id`, `RetailCareer::discovery_allowed /
  discovered / discover`, `MissionHost::career_available`). HOST gap: TU3 saves the map; here "allowed" is also derived from
  `photo_anyw_11` being completed, a completed spot counts as discovered, the rest lives for the session.
* What a progression graph waits on is shown when a player is there; a hidden run answers it at once (No / closed). `Popup.ShowYesNoPopup` is
  the game's popup (popup/sk8popup). `Notifications101.Show101(title, description)`, asked by the action after each of eleven Skate School lessons,
  is FE state 30 (`FrontEndState_Challenge101`, screen 37 `tutorials/skate101`: Coach Frank beside the text; the movie never asks for the title):
  its own sound `skate_101_screen` at 825EC698, A = `cMsgHUDComplete` at 825EC6E8, nothing else closes it. (Until 2026-12-26 the port showed the note on
  sk8popup, and the pause menu came up after every question or note asked in play: a popup over the world goes back to the world now.)
* Save and reload of the whole career (hidden runs `save2`: `--career-complete all` on a new profile, then a second start on
  the same scratch profile): 321 completed challenges, 165 unlocks, 5 team members, the brand tiers, the rewards still to
  show and 24 discovered spots are written to SKATER.P / the career file and load back. The Own the Spot discovery map is
  the save's own `cChallengeDiscoveryManager` section (0x5F4CAD58: challenge key -> 1 Discovered, 2 SeenIntro: its cutscene is not shown again).

## 17. The story's popups and the teammate screen in the game (2026-11-14 night)

* The progression graph waits until a note is closed, then shows the next one (hidden run `popup1`, `--career-popups on`; the note was still on sk8popup).
* FE state 66 (`screens/unlock/unlock_teammate`, "New Teammate!"): shown after the milestone pages when the story signed a
  teammate (the RewardTracker's teammate counter). Natives: `TeamManagement.GetTeamData / Unlock_GetTeammateToEdit /
  GetIsUnlockScreenInTransition`, a global `GetPlatform`. Movie states: 1 (set up, intro), 0 (sign team member), 10 (photo).
  Its three rows (Customize Teammate, Preset Skaters, Continue): section 48. Leaving it clears the tracker's saved part (0x827CD150). `--test-teammate 1` shows it (test hook). Seen in the game (run `teammate1`).

## 18. Cutscenes (NIS), stage 1: the scene cameras (2026-11-14 night)

Survey with the TU3 code read on a copy of the database: session notes `nis-survey.md` (data layouts, the original player's
flow, a staged plan).

* RECOVERED: a cutscene is not an attribute-database record. `miscboot.big data/scene/scene_000.bin` is the scene directory
  (`Sk8::Scene::SceneBinDirectory`: 503 scenes of 104 bytes with name hash, type, location, direction, length, cast count; 1282
  cast entries of 180 bytes with the character, its category and its clip); `scene.big data/scene/ice_000.bin` holds each
  scene's camera take and its effect / audio channels by scene hash (`h = -1; h = h * 33 + c`); `scene.big scene/anim/*.abin`
  the actors' clips. A challenge's `tNISPlaybackDefinition` starts with the scene name.
* RECOVERED: with DLC packs both files are the newest pack's. `FindSceneDataFile` 82823898 and `FindICEDataFile` 82827DE8 list
  `data\scene\scene_*` / `ice_*` on every mounted device and take the highest number: 002 Maloof, 003 Danny Way, 004 After Dark,
  005 Skate.Create, 006 San Van. Each holds the base game's scenes unchanged and those of the packs before it; the 57 new ones are
  camera flights: the intros of the packs' challenges and one before every round of their contests. Their speech (Cuz 9001 to 9007,
  Danny Way 9009 to 9023) is in the packs too: streams in `data/audio/english/`, headers in `dlc_*_resident.big` beside them.
  Port: `trick_guide::scene_file`, `nis_speech::Bank`.
* The story's cutscenes (progression Events type 5; TU3 `RunBasicNIS` 0x8285E968): `02_Reda_Passes_Baton` (9 cast),
  `03_Reda_Leaves_Shingo` (3), `Create_start_intro` (0), `04_Meet_Photographers` (8), `billboard_1..5` (0),
  `06_Coach_Frank_Intro` (2). Challenge graphs ask for theirs with `NIS.EnterNISUsingDefinition` or as event type 5 of a
  presentation group (`ChallengePresentation.StartPresentation`): spot / film / photo intros and fly-throughs are
  camera-only (51 of the 74 scene names the challenges use); race start / end celebrations have a cast.
* STAGE 1 in the game (HOST player, `main.cpp` StoryNis): the scene's camera take is played (the take reader of the trick
  guide reads any scene), the HUD is not drawn, the player is pinned, A skips after 2 s, the world streams around the camera.
  A story cutscene plays in the movie queue's order when the end screen is left; a challenge's cutscene plays when its graph
  asks and the graph waits for it (`cMsgNISChallengeNotify` / the presentation group's finish) - only when the scene has no
  cast (the directory says so); a scene with a cast still finishes at once there.
* Since then: the cast (section 20), the sound tracks and the spoken lines (sections 53 and 70).
* Seen in the game (hidden runs): `nis1` `billboard_1` (7 s, the Hartley Stadium billboard), `nis3` accepting `ots_univ_01`
  plays `ots_univ_01_intro` (7 s) and the graph goes on. Test hook: `--play-movie nis:<scene>`.

## 19. Every catalogue challenge accounted for: story or not (2026-11-14 late)

* The story's challenge list is `research/career_story_ids.txt`: the 304 `CAREER completed <id>` lines of a game run with
  `--career-complete all` on a new profile (every challenge the progression makes available, pass after pass). With the 17
  lots (paid through their activities) that is 321 of the 545 catalogue records.
* `research/CAREER_CHAIN.md` now has a Story column and a summary (`tools/challenge/career_chain_table.py sweep.tsv doc
  research/career_story_ids.txt`). All 321 story records run start to finish in the headless sweep. The other 224 are not part
  of the career: Party Play / online events (spot battles, Hall of Meat battles, S.K.A.T.E., 1-Up and domination online
  twins), free-skate locations and teleporters (walk-in records with no result), survival activities no lot offers, and
  records no progression action ever activates.
* RECOVERED game fix: the career's Downtown race `race_dwtn_03_ol` had no trigger volumes in the port's catalogue (its
  trigger group is filed under the single-player twin's name). An `_ol` record now takes its twin group's volumes, so the
  race's gates and finish exist in the game.
* Sweep test player (tool only): rides a race's gates in number order then the finish; scores any accumulation-graph
  activity, a grind length included (`otl_indu_03_tag_01`); in a timed-run contest round (`Contest.eRunType` 3 / 4, where
  TU3 voids the score if the round timer ends before the run's end volume) visits the challenge's volumes after 20 s
  (`vert_univ_04`).

## 20. Cutscenes, stage 2: the cast (2026-11-14 late)

Map of the port's character pipeline for this: session notes `nis-actors-pipeline.md`.

* RECOVERED (scene_000.bin, read at run time): after the 503 scene rows come 1282 cast entries of 180 bytes: character name
  (`current_player`, a marquee.big recipe, a livingworld entity or prop), category, the clip file under `data/` in
  scene.big, the clip name, an offset and a clip start time. The scene row holds the scene's location.
* RECOVERED (the clip files): a clip is a delta over the bind pose record named after the character (`GIOVANNI_REDA_PROP`,
  `CAC_MALE` ...), every rig has the same bind, the units are metres; the hips carry the motion (TRAJECTORY is identity).
* INFERRED, checked by eye: an actor's world = translation to the scene's location x the clip as authored (no turn): the
  scene camera then frames the actors (`02_Reda_Passes_Baton`: Reda 3.4 m in front of the camera's first position).
* In the game (HOST player, `main.cpp` StoryNis / NisActor / CutsceneActor):
  * a marquee cast member is its own model instance, built from marquee.big like the challenge leaders, loaded with the
    world for the story scenes still ahead (`film_univ_05` -> `02_Reda_Passes_Baton`, `ftl_univ_03` ->
    `03_Reda_Leaves_Shingo`, `film_skpk_univ_01` -> `04_Meet_Photographers`: 8 models on a new profile) and for the
    `--play-movie nis:<scene>` hook; posed each frame by `lw::ClipBank` (from the clip file's bytes) + `lw::Binding`;
    hidden when the scene ends;
  * `current_player` is the live skater (TU3 `InstanceCharacter` 8282C9A0 borrows his presentation entity): his skin
    follows the CAC clip, his board the clip's `SKATEBOARD_ROOT` bone.
* A female created skater plays the scene's `_Female` file (TU3 828248E8 swaps `_Player` / `_Male` in the file name).
* Since then: passers-by (in the first colour of each of their model's two lists, `ColorizedSkaterPresEntity` 82784DD0; without a record 0.5
  grey) and props of a cast, the twist joints (section 53), speech, the cutscenes a CHALLENGE asks for with their cast
  (2026-12-27: no scene of 25 challenges in a row left a member out).
* A scene without the player (the Skate Coach's, all of the School's lessons, Fairfax's intro) draws its cast all the same: the viewer lays the
  player's board and body far below the world and the shadow maps take their height range from the cast. (From 2026-12-23 to 27 nobody was
  drawn there: the player had been taken out of those scenes, and the viewer drew the others only beside a posed board.)
* Fades (RECOVERED, session notes `nis-fade.md`; in the game): every fade is 1.0 s, linear (`StartTransition`
  0x82795720). `RunBasicNIS` fades to black, the scene fades up while it already plays; `StopNIS` 82820978 fades to black,
  unloads the scene at full black, gameplay fades up; a skip takes the same path; PHOTO_OUTRO scenes have no fade. HOST:
  replay / film scenes bloom to white in TU3, the port fades them to black too.
* Letterbox (RECOVERED): bar height = 0.125 x the take's LETTERBOX element (`ICEUserChannelLetterBox` 0x82677BA8), and NO
  take of ice_000.bin keys it (scan of every take), so no scene has bars; `FrontEndState_NIS` loads no movie.
* The camera (RECOVERED: `ICE::RegisterElements` 82903840, `ICETake::GetSlope` 828F0990; the takes of the story's 201 scenes counted 2026-12-27). Besides
  eye, look and lens a take has, each channel with its own keys:
  * DUTCH, the tilt: other than 0 in some 125 takes, nearly every challenge intro (photo_indu_01 ends at -17.8 degrees);
  * LENS_LENGTH_AUX, which IS the lens while the interval's LENS_OVERRIDE is on (`ICEUserChannelLens::UpdateFrameEnd` 82676D48): 27 takes, the zooms of the
    pros' intros and of the celebrations (07_ProChallenge_Dyrdek goes from 51 to 106 mm; its LENS_LENGTH says 24 throughout);
  * CLIPPING_NEAR, the near plane, 0.05 to 0.66 m, always applied (CLIPPING_FAR never is);
  * the hand shake (`UpdateShake` 828F2410, REPLAY_EDITOR.md 4): 26 scenes, the pros' intros mostly type 6, celebrations 2 and 13.
  A key's TANGENT_* scales its slope (0: the move eases in and out there); an element whose description names no CUBIC_* runs straight from key to key.
  Port: `trick_guide::evaluate`, `nis_camera` in viewer/examples/replay_host.hpp (Party Play's intros too).
* The light (RECOVERED): while a scene lasts (RenderMan +0x34784) the world casts no shadow on its figures (827F8368; port: `ReplayLook::scene`). Not
  ported, all small: the take's own sun (channel 29: X / 90 - 1, Y / 180, Z / 90 - 1, in 14 scenes, 40 to 75 degrees off the world's; 828012D0 lights the
  figures with it), the shadow cascades framed by the take (channel 24, 27 scenes: 827FFFB0 takes 1, 4 and 16 x its scale and its own centre), the
  figures' and props' `nis` programs (RenderMan +0x34788, also in a replay).
* The focus (RECOVERED: channel 3, `ICEUserChannelRawFocus::UpdateFrameEnd` 826765C0 -> CameraPresentation +4076 .. +4088, which `Scene::Init` puts in charge ->
  `PostFX::SetParameters` 827F4220): 142 takes blur what lies beyond it. With m the middle of NEAR_FOCUS and FAR_FOCUS (RAWFOCUS_RELATIVE: the distance to what the
  camera looks at) and d their distance the blur begins at m / 2 + d metres and is full 2 x BLUR_FALLOFF further on; f_maxCoC = 15 x BLUR_INTENSITY. Nearly
  every challenge intro blurs its far background a little (0.09); the celebrations blur nearly everything (0.2 from 0.2 m on) from the moment their
  results lie over them; the photo scenes blur nothing until the picker's X adds to it. Port: `CameraPose::blur`, `nis_blur`, the park worlds' blur
  passes (park_postfx.frag). Channel 2 (a focus by aperture) is keyed by no take.
* Edited scenes (RECOVERED: `ICEManager::SetPlaybackCamera` 828F49D0, `ICETake::SetSubTake` 828F11C0, `ICEManager::Update` 828F4D10): a group may hold an
  "assembly" take beside its ordinary ones (channel 35), and then that is what is played: per interval a take (TAKE_NUMBER), the moment it is entered at
  (TAKE_START) and whether there is one at all (CONTAINS_SUBTAKE). Every cut sets the SCENE's time to that moment, so the cast jumps with the camera; the
  subtitles' clock (8282BA80) and the sounds that are already playing run on. The interval without a take ends the scene (`HandleCameraFinished`
  82827558). Six of the story's scenes are edited: 14_ProChallenge_Koston (three pieces, 30.8 s) and the lessons' intros tut_sksc_01 (five pieces of
  four takes, 11.4 s instead of 22.3), _06 (11.3), _07 (15.0), _10 (16.9), _11 (11.4). Port: `CameraTrack::edit`.
* The picture (RECOVERED): `Scene::Init` 8282A8F8 switches the ICE picture on for every scene (Presentation +32256; `Scene::Purge` 8282B348 switches it off), so
  from its first frame until it is unloaded in the black `PostFX` 827F4D28 draws it with post-effect set 4414: the lens with its round dark edge
  (PARTY_PLAY.md 13), and in `SetParameters` 827F3D20 the take's own colours where it keys them, else those of play (SetDefaults 827A73C8 equals
  post_fx/colour_matrix). Keyed: contrast, saturation, tint and bloom in the 24 Own the Spot intros (blue and grey shots with a white flash at every
  cut), brightness in Koston's (white at its cuts) and at the end of 03_Reda_Leaves_Shingo (black from 40.9 s to 43.8 s: "later"), the lens
  in the win celebrations (a quarter to three quarters of it, so hardly a dark edge). Port: `nis_look` in viewer/examples/replay_host.hpp,
  for every scene. The glow is the original's too (docs/rendering/SKY_POSTFX.md "Bloom"): in a scene only what is far brighter than white
  glows, but strongly. The figures take all of it like the world, and the camera's own motion blurs nothing (827F48A0; in play the
  figures keep their own colours and a park's picture has motion blur).
* The picture's brightness (RECOVERED: `PostFX` 827F0D00, docs/rendering/SKY_POSTFX.md "EXPOSURE"): the original measures every picture and moves its exposure
  until the average is right, so faces and white shirts in the sun keep their drawing. At the fixed maximum 2.5 of the port they were burnt white. Port: every
  scene has the original's live exposure (`LiveExposure`), which settles in the black before the scene comes up. HOST: play keeps the maximum.
* A scene that has ended stops (8282BA80 PLAY_STATE_STOPPED): camera and cast stand while it fades to black; one that is skipped plays on in the fade. The
  fade up at its start lasts one second of real time (82795720), however slowly the scene itself runs or whether it stands (a photo's flashes).

## 21. The story's presentations keep their order across teleports (2026-11-14 late)

* RECOVERED (the progression graphs' deferred event lists, in firing order): `film_univ_05/trigger_baton_pass` = cutscene 02
  then a teleport in University; `ftl_univ_03/trigger_reda_leave` = cutscene 03 then a teleport to the training park
  (`dist_startpark_progression`); `ftl_univ_03/trigger_startpark_intro` = cutscene `Create_start_intro`;
  `tut_skpk_univ_01/initial` = the movie `skate_park_flyby` then a teleport back to University;
  `tut_skpk_univ_01/meet_photographers` = cutscene 04, an achievement, a teleport in University. So a teleport sits BETWEEN
  presentations: `Create_start_intro` plays in the training park, 04 plays in University.
* In the game: `RetailCareer` keeps the teleports in the presentation queue; the Continue tail plays the movies / cutscenes up to the
  next teleport, the teleport is applied (in place or by a world load), and the rest plays after the arrival (HOST timing after a
  world load: one second of black; TU3 goes on under its load fade). The cast of the cutscenes still queued is loaded with the new
  world. Where the reward screens come in: section 50.

## 22. Unlock accounting, the teammates, and the first playtest (2026-11-14 night)

* UNLOCKS, every one accounted for: `research/UNLOCK_ACCOUNTING.md` + `research/unlock_accounting.tsv` (survey of the retail
  data against a full story run). 261 named unlockables in 13 categories; the story grants 162 (+3 reward-display
  placeholders = the 165 of the full-career check). The other 99: 43 are TU3's NEW-PROFILE seeds (reset routine 0x825046B0:
  7 characters, 36 gestures), 28 come only from DLC pack `.unlock` files, 3 from DLC or a graph the story never fires, 10 are
  cheat / promo / online, 15 are referenced by data and granted by nothing found (dev / test tags, promo park pieces, four
  location names). Nothing the career grants is unreferenced.
* DONE from it: a new profile (no UnlockablesBackEnd in SKATER.P) now gets the 43 starting unlocks, as TU3 seeds them when a
  profile is created (`main.cpp`, UNLOCK_SAVE new profile). INFERRED: the records' "new" byte.
* Left from it: the actions `otl_complete` (reward `skate_ambassador`), `tutorial_unlock_complete` (`cac_path_tutorial`) and
  `branding_level_10_complete` (logo tier 10) never become active, in TU3's data either; `cac_path_adfilm` needs the ten team
  films below; `SKATE_SHARE_PACK` opens the online sharing pages (8261BC30, 8261E4A0, 8271CED8 ...), `filmpack` rows of the replay
  editor (8250B218): nothing in the port reads these two, places and worlds are locked (section 67); `cac_shoe_emerica_promo` is granted as
  CLOTHING_UNLOCK while the part gates on CLOTHING_SPONSOR.
* THE TEAM FILMS: the catalogue left out the ten `film_anyw_*` records (template `anywhere_films`, no world stream), the
  teammates' films the progression activates when teammates join. They are in the catalogue now (555 challenges); they start
  and run headless (`challenge_running`, no missing native; how they are started: the next section).
  `research/career_story_ids.txt` / CAREER_CHAIN.md predate them. `skate3_retail_catalog_check --left-out` lists every
  challenge row the catalogue does not hold (138 of 683: class templates, the DLC rows whose world stream no archive ships).
* A NEW TEAMMATE'S SKATER (TU3 state 66, session notes `tu3-teammate-unlock.md`): when the "New Teammate!" screen is ready
  and the teammate's Create-A-Skater slot is empty, TU3 installs a random one of ten presets
  (`data/cacrecipes/SavedRecipe<0..9>.bin` in miscload.big). The port does that when the screen opens and writes SKATER.P.
  The name keyboard every row opens first: section 23; Customize Teammate and the Preset Skaters list: section 48.
* FIRST PLAYTEST (the user, PCU Tour `ftl_univ_02`, 2026-11-14 22:30): "Reda's animations are extremely jittery and buggy
  and the distance is completely off; if you go back to the start he bugs out". Found: the challenge code took the DECK as the
  player's position for the follow distance, the leader's rubber band, the trigger volumes and the world view, and the
  board lay behind the on-foot player. Now the skater's own position (hips less the bind hip height) while he is off the
  board. The Challenge Map row showed the raw `{0:distance.1}`; it is formatted now. NOT CONFIRMED by the user yet; Reda's
  animation while he waits, the restart, and the board left on the ground after a dismount are still to be looked at.
* A cutscene take authored around the player (the race win highlight, SPACE 2 / PlayerHips) now gets the skater's position.

## 23. The unfired unlock actions are retail's, the team films, the teammate's name (2026-11-15)

* THE THREE UNLOCK ACTIONS THAT NEVER FIRE (session notes `tu3-unfired-actions.md`; TU3 82C1CA48 / 82C1BF50 / 827CEA60 /
  82C1C178 / 82C1C698 / 82C1D878 decompiled and compared): the port's activation and trigger evaluation MATCH TU3, and the
  three do not fire in the original either.
  * RECOVERED: only 5 actions carry the persistent flag (`starting_action` and the four DLC starting actions); TU3 activates
    an action by that flag, by a Lua `ActivateAction` (all 173 call sites use literal names), by the saved pending list,
    or by one native hard-code (`public_starting_action`, the demo). A new career has 25 active actions in the port = the 25
    pending actions of real fresh-career saves. Trigger kinds 0..5 match (the data uses 0, 1, 2, 5).
  * `otl_complete` (reward `skate_ambassador`): never activated, and unsatisfiable: seven of its eleven kind-1 thresholds
    exceed the size of the pool they count.
  * `tutorial_unlock_complete` (`cac_path_tutorial`): never activated by anything (INFERRED: a retail omission).
  * `branding_level_10_complete` (logo tier 10): activated, but its trigger is kind 5 = the CASH balance (the other twenty
    levels are kind 0 = board sales): a retail data typo; `research/SAVE_CAREER.md` has it pending in 257 of 259 real saves.
  * So these stay as they are (TU3 is the truth). The other never-fired actions with a graph belong to the demo, press and
    public chains, the Danny Way test actions, or waited on the team films (below).
* THE TEAM FILMS are startable: `MissionHost::anywhere()` covers `anywhere_films` like the Anywhere photos (no location,
  started in place from the Challenge Map). A new-profile whole-career run completes 314 challenges, the ten team films
  included, which lets `team_film_unlock_complete` / the completionist actions count them. Story = 331 of 555 records
  (`research/career_story_ids.txt`, CAREER_CHAIN.md).
  * Their objectives (RECOVERED, session notes `team-films-diagnosis.md`): each sub objective is one landed sequence with a
    `multi_trick` trick (a bail, going off the board or using the session marker resets it); a master "Do any N tricks"
    (N = 2..6) counts them; `film_anyw_11` is a single "Do any trick". No teammate, filmer, volume or locator.
  * Two defects kept them from completing, both fixed: their `challenge_objectives_group` record lives only in the vault
    `data/db/skatercollections`, which `ChallengeDb::follow` did not search (the graph's group was empty); and seven films
    list the same objective record several times, which the catalogue de-duplicated (each repeat is now its own objective,
    named `<name>@<n>`). All ten complete in the sweep (all 331 story records do), `team_film_unlock_complete` fires in the
    full-career check and grants `cac_path_adfilm` (166 unlocks), and `film_anyw_11` runs in the game (hidden run tfilm1:
    the objective box "Team Film Part 01 / Do any trick").
* THE NEW TEAMMATE'S NAME: every row of the "New Teammate!" screen first opens the keyboard "Enter Skater's Name" (TU3
  OnMenuSelect 8264FB90), the entry popup of the Team Management names; the accepted name goes to the TeamData member record
  t-1 (OnUpdate 8264F750) and the row then runs (section 48). A scripted hidden run is not asked.
  FIXED with it: `save_hooks::read_team / collect_team` treated member record 0's name as the player's and wrote the
  player's name there; in TU3 record t-1 is teammate t's name (825C38F0; 146 of 148 real saves, research/CALL_SKATER.md)
  and the player's name is ProfileData's only. The team screen no longer overwrites teammate 1's name.

## 24. Contest win celebrations, first cut (2026-11-15)

Trace: session notes `tu3-celebration-scenes.md`.

* RECOVERED: a won single-player contest with an `OutroNIS` (28 story challenges: `Sk3_Win_Med_3_Stoked`,
  `Sk3_Win_Med_2_Surprised`, `Sk3_Win_Big_2_Number1`, `Online_Celeb_*`) submits the standings' characters and plays the
  scene at the definition's LocationOverride. The scene's frame is `ComputeTransform` 0x825316E8: Z = -normalize(direction),
  X = normalize(up x Z), Y = Z x X with up = (0,1,0), translation = location; the default direction (0,0,-1) is the
  identity (what the story scenes already used). A take keyed in the scene frame (ICE SPACE 3: every celebration take) and
  every actor are carried into the world by that frame. `dynamic` cast entry k is the k-th submitted character (standings
  order: entry 0 is the winner); entries past the submitted count are not shown; the entry's own name is unused. The crowd
  is 19-20 `livingworld` entries with their own offsets, orientations and start times. Black fade, skippable at once,
  the end sends `cMsgNISChallengeNotify {1}` and the graph completes the contest without a dialog. (Corrected in section 53: the
  graphs start it unskippable and the scene itself opens the results; without that overlay the end does complete the contest.)
* In the game: `NIS.EnterNISUsingDefinition` hands the override to the game (`ChallengeBridge::nis_override`), `main.cpp`
  builds the frame (`career_story_scene_matrix`), carries a SPACE 3 take by it, and the PLAYER plays the winner's clip
  (the scene's first `dynamic` entry; the clip files' bind pose record is `SK83_TPOSE`). Seen (hidden run celeb1,
  `--play-movie nis:Sk3_Win_Med_3_Stoked`, which plays a celebration where the skater stands): the camera frames the
  winner's celebration; all 103 skin joints bound.
* The other standings' skaters, the crowd and the races' celebrations (each heat's `NISOutroDefinition`): section 53.

## 25. The contest standings box and results table are the game's movies (2026-11-15)

Spec: session notes `tu3-contest-hud-results.md` (movies, their natives, TU3's data objects; dumps beside it).

* RECOVERED: the Leaderboard HUD (HUD2 component 10) is `screens/hud2/leaderboardhud` (screen 49), the DPO HUD (component
  15) `screens/hud2/dpo` (52); the results table with the Continue / Retry buttons is `hudComponents/endchallengeoptions`
  (screen 33: a WIN with at least two rows; a loss opens `challengefailed_small`, a 1-Up `challenge/throwdownresults`,
  teams `endchallenge_teams`). TU3's leaderboard state object always exists, so `FrontEnd.Results_*` always write; rows go
  into the block that is active at the call (final standings / a round's results); the contest graph fills Final and then
  Round, so the screen opens on the round's table and Next shows the final standings. The table IS the dialog.
* RECOVERED: this movie, `endchallenge_small` and `challengefailed_small` read everything in their constructor (the table with their own
  `SetState(6)`), so each opening needs a movie built afresh, as TU3's OpenScreen loads one (`EndChallengeScreen`, `rebuild_each_open_`).
* RECOVERED: the buttons (`SetEndChallengeOption` 82855548) belong to the active block too, and `GetNumEndMissionOptions` 825BC6A0,
  `GetEndMissionOptionText` 825BC700 and the input 825F12E8 read them there: a round has Next and Highlight Reel, the standings Continue and
  Previous. Highlight Reel posts `cMsgHUDGotoHighlightReel`: the graph plays the reel once more and opens its results again. When the page
  closes (`OnLeave` 825F1020, 825ECD18) both blocks are emptied, their buttons are Continue_Retry / Retry_Quit and the final block is the
  active one; a team contest's last page, whose script gives the round's block no buttons, has those.
* In the game:
  * `LeaderboardHudScreen` (assets/hud_leaderboard) runs the retail standings movie from the graph's
    `LeaderboardHUDInit / SetInt / SetFloat / SetRank / SetVariantString` values (title, variant, ranked rows, the player's
    row highlighted); the text rows in the objective box are gone.
  * `ChallengeBridge` keeps the two results blocks (`Results_SetActiveResultsMenu / SetNumPlayers / SetMainTitle /
    SetResultsMenuType / SetColTitle / SetPlayerData / SetPlayerStatus / SetPlayerTime`); a won dialog with two or more rows
    opens `EndChallengeScreen` on the table movie (`set_tables`; Next / Previous page between the round and the final table).
  * A contest's opponents are named after their pros (the 8-byte `Competitors` items are string offsets of `ai_characters`
    names; since 2026-12-24 the text their record names, section 57).
  * Test flag: `--challenge-test-sequence FRAME:SCORE[,..]` lands scripted sequences (to win rounds in hidden runs).
* Seen (hidden runs lbhud1 / lbhud2 / table1, `street_univ_01`): the standings box "Carverton Shredathon / Solo Run" with
  Kalis, Reynolds, Puig and the player; after the round the table "Round Results" (Rank / Name / Score; Player 5,000,
  Kalis 3,374, Reynolds 3,077, Puig 2,706) with A Next and B Highlight Reel.
* The DPO HUD (HUD2 component 15) is the retail `hud2/dpo` movie too (`DpoHudScreen`, assets/hud_dpo): title, "a / b"
  texts by `eDPOFormat`, the status states, stacked above the standings box by `_global.LeaderboardHUD_Height`. Seen (hidden
  run dpo1, `1up_univ_01`): "Cardiel 1,133 / 0 pts" above "John Cardiel - 1-Up" with the 1-UP letter strips. The local
  player's row carries the profile name (the Team Management screen's player name).
* WHOLE CONTEST in the game (hidden run contest1, `street_univ_01`, scripted scores and accepts): round intro fly-through,
  two rounds each ending on the results table, the win, the celebration `Sk3_Win_Med_3_Stoked` at the definition's
  LocationOverride with the player as the winner, completion with the reward (board sales 10,000). (The results over the
  celebration: section 53.)
* RECOVERED: a distance on the results pages (`NumberToDistance` 826635F8, 825BCC10) is ID_COMMON_DISTANCE in the player's units, "24.3 ft" or "8.1 m".
* RECOVERED: a team's page (`GetTeamResultsDataBlock` 825BD5A8, rows 825BD398): the members with the best score first (825BCDC8), each with the rank among BOTH
  teams (825BCE90: equal scores of the two share one and the next is left out), name, score (a distance for type 11), time (below 0 ID_RACE_DNF). `Results_SetPlayerTime` /
  `_SetPlayerStatus` / `_SetSecondLBPlayerTime` name the ROW. `Results_SetIsFinalResults` stands at true until a script says otherwise (825ECD18): only the
  contest's rounds do, so a team race's page is a final one (it was taken for a round's: no winner on it, and the game never heard of the win or loss).
* INFERRED / HOST: the no-variant text, the DPO distance text (number grouping: section 57).
* Until 2026-12-26 (story audit) both tables had the round's buttons, Highlight Reel only went on, a round the player did not lead opened the "challenge
  failed" page (a stand-in from before the table was there), and the results outlived their page: a lesson won after a contest showed the
  contest's standings. Tests: `asset_loading` (the page), `challenge_bridge_check --props` (RESULTS of a contest).

## 26. The user's second playtest: eleven reports (2026-11-15, commit db20743)

The user played `career-story.bat` (build 437d925) and reported eleven things. Causes and changes; everything below was
checked in hidden scripted runs only (session notes NOTES.md, runs ftl4, moa1..moa4).

* **Movin' On Up (`film_univ_09`, Start Park) arrived as a T-pose, "no menu"** (REPRODUCED, run moa1: 0 physics ticks in the
  scene). The auto sign-up's arrival opened the poster on frame 0 while the story's presentations behind the teleport
  (`Create_start_intro`) were still queued. The poster is modal, the simulation is held, the skater never got a pose, and
  the scene then played over the hidden poster (pad presses reached the poster). Now the arrival's sign-up waits until the
  presentation queue is empty and gameplay has faded up (`RetailCareer::tail_pending`, `deferred_signup` in main.cpp).
  The poster's view is the challenge's own sign-up camera (the gap between the ramps), not the skater.
* **No outline / arrows for the dumpster** (RECOVERED, session notes mission-pres-report.md). `tut_univ_01` has no
  presentation geometry. The visuals are objective-level VisualIndicators of the challenge's objective records: two
  `left_chevron` ribbons, the kind-1 box spline `2C7017070026004F` around `tut_univ_01_target_volume_01`, an `arrow` over
  dumpster 1002, and an `arrow` over the target for the next objective. The port already draws these, but
  `retail_catalog.cpp` looked the group's volumes, locators and splines up under the challenge id while the missions.big
  group is the ASSET GROUP of the challenge's Location (`film_univ_09` -> `tut_univ_01`; also `film_skpk_univ_01`,
  `tut_skpk_01..05`, `hom_*_sp`), so all were dropped. The asset group is now the fallback. Run moa4: 5 spline indicators,
  the box (34 segments), chevrons and arrow on screen, both dumpsters spawned.
* **The dumpsters**: the placement reader was right (2 x `bc_DMO_UN_DumpsterClosed`); the join was wrong:
  `DMOs.AddDMOVolumeTester(guid)` took the k-th placed prop for the k-th distinct GUID, which swapped them. The GUID is
  the placement's id (+0x60 of the group's DMO table, `MissionDmo::script_guid`); the tester now matches it.
* **No voice lines in cutscenes** (RECOVERED, session notes nis-speech-report.md). A scene's ICE take carries its audio on
  channels 32 (AUDIO_SPEECH) / 33 (AUDIO_POST): command + speech id. The id names a stream of
  `data/audio/<language>/nis.big` (`TT_IIII_TAG_N.sns`, 8-byte headers in the nested `nisresident.big`), EA-XMA, 48 kHz;
  the story scenes' `99_60xx` streams are the scene's whole 5-channel mix. `assets::trick_guide::CameraTrack::audio` reads
  the events; `tools/deck_viewer/nis_speech.hpp` indexes the bank, decodes the stream with the port's own decoder on a
  worker and plays it on the audio engine at the scene's clock (HOST: a host source, not SndPlayer1 + a stream pool),
  with the Dialogue slider. Seen: `99_6013` (02_Reda_Passes_Baton, 25.0 s), `99_6020` (03, 50.1 s), `40_8756`
  (Create_start_intro). INFERRED: the 5-channel order L C R Ls Rs. Scenes that are movies (01, 06, 08) have their sound in
  the movie. Not heard by a person yet. (Corrected in section 70: a recording belongs to its speaker, and the 91xx tracks are in `post.big`.)
* **Pause menu / controls in cutscenes**: the menu's pad, the LB quick menu / marker shortcuts and the sign-up input are
  off while a scene, a story movie or its fade runs (A still skips).
* **Follow character flicker**: the AI skaters advanced and were posed only on physics ticks. Their palettes of the last
  two simulation steps are now blended at the frame's tick fraction (`lw::System::pose(viewer, alpha, steps)`,
  `pose_between`), as the player's poses are.
* **Can't collide with the leader**: the AI skaters' capsules were in the solve (trunk only, 60 kg) but nothing reacted.
  The body capsule now covers the whole skater (75 kg) and a touch of the player's skeleton at a closing speed of 2.5 m/s
  or more bails the player through the living-world push (HOST threshold, INFERRED; TU3: both are full actors and the
  ordinary impact feedback bails). A challenge's opponent and the leader go down too (section 55). Until section 55's way round a challenge's opponents never looked
  out for the player and ran them over from behind.
* **Challenge start teleport "bugs out sometimes"**: an accept on the board used the host deck drop (it only replaced the
  deck's transform). It now uses the game's teleport (Teleporting 702 -> 100), as the story's teleports and the session
  marker do. Not reproduced before the change; not exercised on the board by a scripted run (the scripted player is off
  the board at the accept).
* **First Thrasher photo (`photo_univ_05`), the photographer is missing before and after**: the photographer is the
  world's sign-up character (michael_burnette, OnStart 2) and the port removed him when his challenge started. TU3
  `IsAllowedToSpawnWithCurrentChallengeState` 82556A68 removes only OnStart 0. He now stays (at his
  alternate locator `photo_univ_05_photographer`: section 28). The PHOTO_INTRO / PHOTO_OUTRO scenes are camera-only.
  The photo's own scene and the picker: sections 27 and 28.
* **Killed Its don't exist** (session notes killedit-contesttype-photo-report.md, poster-killit-report.md): the Killed path
  worked, but nothing showed that a Kill It goal exists. The poster and the Challenge Map detail are the same control
  (`controls/challenge_info`); it reads `SignUp_GetNumObjectives(killed)` / `SignUp_GetObjectiveTitle(i, killed)` (map:
  `FEChallengeMap` twins) and `Mission.IsChallengeKillable / IsChallengeOwned / IsChallengeKilled`: killable and not owned
  -> the Own it and Kill it lists cross-fade, killable and owned -> the Kill it list. The models now carry both lists and
  the standing; map rows get the `owned` / `killed` icon. Facts: only some challenges are killable (photo 27 of 38, film 25
  of 38, no follow challenge, no contest; races by time, Own the Spot by score). What the two list exactly: section 57. A completed challenge has no walk-in sign-up (user request
  2026-11-11), so a Kill It replay starts from the Challenge Map.
* **Street contests, the type line (bottom right of the standings box)**: only `LeaderboardHUDSetVariantString` was
  handled. `HUD2.LeaderboardHUDSetVariantType(group, Contest.eContestType, normal)` now gives the string id (RECOVERED TU3
  0x828519E8: `ID_CONTEST_VARIANT_` + SEQUENCE, SEQUENCE_GRAB, SEQUENCE_GRIND, SEQUENCE_FLIP, SEQUENCE_FOOTPLANT,
  SEQUENCE_HANDPLANT, SEQUENCE_HIPPYJUMP, GRIND_LENGTH, SPEED, AIR_DISTANCE, AIR_GRAB_TIME, AIR_HEIGHT, AIR_SPIN; `_JAM`
  when not normal); the variant is cleared by LeaderboardHUDInit. Not seen in a run.
* **"Shingo in Shingo's Turn is Reda"**: NOT changed. The retail record of `ftl_univ_03` names Giovanni Reda as the leader
  (HostCharacter 104, the same competitor record as PCU Tour) and its description says Shingo films the player following
  Reda. Shingo would be the filmer, which the port does not spawn. To settle against retail footage.
* Found on the way (done in section 27): 44 of 401 challenge groups hold real static geometry in `cPres_Global.xsf` (contest props:
  `street_univ_01`, `street_dtwn_01`, `street_indu_*_props`, `vert_*`, `promo_jump_shark_hull_*`, some photo / film / otl /
  hom groups).

## 27. Poster rewards, the 1-Up result, challenge hulls, the photo ending (2026-11-15 evening)

Commits 434a23c, fe63156, a6fa250, e616f35. Checked in hidden scripted runs only.

* **Poster reward lines** (434a23c): `Mission.AreRewardsShownForChallenge` / `GetBoardSalesReward(isMap, killedBlock)` are
  answered from the challenge's BlockOwned / BlockKilled board sales (`Progression::reward_preview`); the movie's
  InitRewards shows them. Seen: First Thrasher Photo "Own it ... Reward 7500" cross-fading with "Kill it ... Reward 9375".
* **Street contest type line**: seen in a run ("Campus Competition / Jam", `street_univ_02`). That contest is a TEAM contest
  (`LeaderboardHUDInit(..., 4, teams = true)`, two Competitors): the fourth name is the player's teammate and the box
  is the team layout (sections 25 and 54).
* **The 1-Up result screen** (fe63156; `challenge/throwdownresults`, FE screen 24). The freeze was the UI player, not the
  movie: frame 0's action constructs the screen and the constructor ends with `gotoAndPlay('intro')` = frame 0;
  `AptInstance::goto_frame` queued the frame's actions again for a goto to the current frame, so the constructor ran for
  ever (REPRODUCED in a standalone harness, session notes throwdown-hang-report.md). A goto to the frame whose own action
  is running no longer queues it (`AptPlayer::running_action_of`). `String.slice` was missing. Seen: a lost 1-Up ends on
  the game's panel (names, letter strips, Retry / Quit). Full test suite 193 of 194 (anim_stock_collections fails on a
  vault vs json comparison this branch does not touch).
* **Challenge hulls** (a6fa250; session notes challenge-props-design.md). RECOVERED: 44 of the 401 asset groups of
  missions.big hold real static geometry in `cPres_Global.xsf` (world space, own textures) with collision (clustered
  meshes) and grind rails (0xEB0004) in `cSim_Global.xsf`: the contests' ramps and props. The link is data:
  `challenge_global_data` field 876BF0819AA58858 (tRequiredChallengeHull: the challenge's own group, then an extra props
  hull) and `challenge_contest_round.RequiredChallengeHulls` (per-round props, loaded by
  `ChallengeAsset.LoadAdditionalChallengeHull` in setup_round, unloaded in cleanup_round). The port has no run-time world
  mesh streaming, so: the viewer reads the world's challenge groups with the world (`DebugViewerOptions::mission_hulls`,
  `assets::load_district` on the group's directory; materials and textures join the visual map before the native world
  step) and the game switches a hull on through the dynamic props, the dynamic collision and the placed grind splines
  (`dropper_live::active_hulls`): own hulls from the accept to the end, a round's props on the graph's calls.
  `skate3_mission_hull_check <data> <group>` reads one group; `--challenge-hull GROUP` switches one on without its
  challenge. Seen: University reads 31 groups, 11 with geometry (199,592 vertices, 108,385 collision triangles, 383
  rails) in 64 ms; `street_univ_01` shows its bleachers, barriers and course; `street_univ_02` loads
  `street_univ_02_round_01_props` when the graph asks. NOT checked: riding the collision, the rails, other worlds and the
  DLC parks, blend materials in the dynamic pass, z-fight with the district floor.
* **The photo challenges' ending** (e616f35; session notes photo-outro-flow.md). RECOVERED: the "outro" is a highlight:
  on completion the graph adds one highlight from the objective record's HighlightDefinition (field 928F9D693922D585: two
  tNISPlaybackDefinitions, +16 success / +80 failure), `display_photo` plays the reel = the photo scene
  (`photo_univ_05`: `photo_generic_mid`, 5 s, at its LocationOverride, the camera at that point looking at the skater),
  then `NIS.GetPhotoNISCount` (the take's FREEZE_CMD token-4 PhotoShot marks, 8) and `FrontEnd.OpenPhotoSelection(n)`:
  the picker's picture is the held scene itself, Continue / Retry live in the picker, `NIS.KillNIS` ends it. The port
  now answers the definition and the count, plays the reel's scene (not skippable) and holds its last frame under the
  result until Continue / Retry (the picker screen `challenge/photoselect`: section 28; the magazine page, FE state 69, and
  what comes after it: section 37). Also RECOVERED: `<challenge>_photographer` is the sign-up character's AlternateLocation
  (OnStart 2): section 28.

## 28. The photo picker, opponents, teams, voice lines, and the user's third / fourth reports (2026-11-15 night)

Commits fdbfb23 .. 461a885 and the one after them on `career-story`. Session notes: photoselect-report.md,
contest-opponents-report.md, team-contests-report.md, challenge-speech-report.md, reda-apose-report.md.

* **The photo picker** (fdbfb23, 6b358af). The result of a photo challenge is the game's `challenge/photoselect` movie
  over the held photo scene: RT / LT step the shot (the take's FREEZE_CMD token-4 PhotoShot marks; the scene stands at
  that mark), the brightness and saturation rows drive the replay look. Later: contrast (section 30), the camera sticks
  (section 38), the magazine page (section 37). (Depth of field: section 38.)
* **A sign-up character's second spot** (1c95113). An OnStart 2 character (the photographers) stands at his
  `<challenge>_photographer` AlternateLocation while his challenge runs.
* **Opponents are the challenge's own competitors** (992fa33, b7c5f10). RECOVERED: `Competitors` -> `ai_characters` ->
  field 4B60FF565334CCD6 -> a `characters_marquee` recipe. Contest, race and 1-Up riders take the competitor's own model
  (all of the district's are loaded: section 54) and `AI.RepositionAI(id != 0)` puts a rider on his slot (section 49), from where he takes a
  line of the round (section 55). HOST: its score is the bridge's timer model, not its tricks.
* **Team challenges** (461a885 and the result screen after it). The Competitors list is the OPPOSING team; `Online.SetTeam`
  / `Teams.SetName` give the sides and names; the standings box uses the movie's team layout; the result is screen 35
  `hudComponents/endchallenge_teams` (both panels, team scores). The teammate is the one the player picks, with its own model.
* **Voice lines.** RECOVERED: every ChallengeSpeech native ends in `AudioSystem::PlayMissionSpeech(character, id, param)`.
  An id of 5000 or more is a stream of `nis.big`, by its speaker (one line at a time; played through `nis_speech`: seen
  `challenge line 30/8575` at the start of Shingo's Turn). A lower id is an SPCH event of one of four projects:
  `spch_speech.hpp` reads `<project>_Events.evt` and the banks from the game's archives (`skate3_spch_check <data>
  --mission ID --parm I:MASK` prints the draw and decodes it; parameter indices are 1-based). The game plays the camera
  man's lines (character 40; parameter 1 = who hosts: camera man 1, Reda 2, Skate Coach 4) and the announcers' (35 Cuz /
  36 Cyrus; parameter 1 = the announcer, parameter 2 = bit `1 << (param - 1)` of the call's own parameter; some lines have
  other words: section 68) as 2D voices
  at the Dialogue volume, the phrases of a sentence joined and brought to 48 kHz. Seen: the Maloof round start
  `403_35_Start + 497_35_Silence_10 + 401_35_RoundStartMeh_rnd2`. At the sign-up of a film (line 703) or an Own the Spot (704) the
  camera man calls the player over, once per challenge and session (8255C310, `challenge_global_data` C1FC992A38DB8136: not at the
  story's own films such as film_univ_05). What the original says without a script: section 68. Subtitles: section 72.

### The user's third and fourth reports

* **"points just aren't counting" (the Maloof jam).** `contest_shared` gives a sequence its points only when the
  competitor has `hitSpotVol`, which a `triggerentercollision` of one of the round's SpotVolumes sets. Rounds 1 and 2 of
  `street_mmcn_01` score inside sections of the course; ROUND 3 has one spot volume over the whole park and the round
  starts inside it. The bridge's volume watch only recorded where the player first stood, and the graph's
  `Trigger.ResetTriggerVolumeState(spot)` (run_round's state enter) was not acted on: no enter, so every line of the
  final round scored 0. Now the reset forgets who is inside that volume and the player standing in it enters it on the
  next test (82DD7EB8; TU3 does the same at the start of an activity, 8256CA5C, and of a round, 82856DB8). Seen headless
  (`skate3_challenge_bridge_check <data> street_mmcn_01 --frames 13200 --choice 5800:continue --choice 12300:continue`):
  `[12636] player enters volume 0x2c701706003d093a`, then `ChallengeManager.SetManualsAreConnectors(true, 0)`. The
  check's `--sequence` posted the enter itself, which is why it always scored.
* **A round's section markers.** RECOVERED: `setup_round` adds `CurRound.VisualIndicators[i]`, the same 80-byte
  tVisualIndicator records as an objective's (round 1 of the Maloof jam: one kind-1 arena spline around the section and
  six ribbon indicators over its rails). The catalogue now follows `ContestRounds` through the game's database and gives
  a round's indicators the tag `Mission::kRoundIndicator + round`; the game draws them from the round's set-up until its
  results page is left (`cleanup_round`). Seen: the blue outline and the six arrows in an overhead shot of round 1. Without
  them a player could not tell where a line scores. NOT checked: other contests' rounds in play. What is drawn, and the 4
  lines of `street_dwtn_03` that are in no arena: section 76.
* **"characters are still missing in the cutscene" (04_Meet_Photographers).** The look slot (colourise + opacity)
  belongs to a model's bundle and is shared by its instances; the living world writes opacity 0 for a sign-up character
  that is not shown, and the cast member of the same model (Atiba, the ambassador) then drew at opacity 0 while still
  casting a shadow. The scene's cast now writes opacity 1 after the living-world pass. Not culling (same picture with
  `--no-frustum-cull` and `--no-anti-frustums`). Seen: Burnette and Atiba in `--play-movie nis:04_Meet_Photographers`.
* **"ending playback ... shows the current game".** A highlight reel's scenes (HIGHLIGHT type 4, PHOTO type 6) now show
  the recorded run: the skater's joints and the board come from the Replay Editor's recording (`ReplayRecorder`, 5400
  frames), the camera's player avatar is the recorded hips, and nothing is recorded while a reel scene plays. Which frames:
  section 52 (2026-12-22; before, always the last seconds of the recording).
* **"Reda is sliding while off his board" (Shingo's Turn).** RECOVERED from the route: `ftl_univ_03`'s only off-board
  nodes are the last 1.9 s (path serial 11, nodes 25 to 40), starting 0.35 s after a landing. The graph was still in
  `BLEND_LAND / Straight`, which has no off-board exit, so he held the landing frame while the root went on, then stood
  frozen in it at the end. HOST: the ground-riding observation goes on until the graph has left the landing, then the
  off-board one (line replay: `BLEND_LAND -> NB_SPRINT_FWD_CYC -> NB_RUN_FWD_CYC -> NB_WALK_FWD_CYC`); held at the end
  of the route the graph gets speed 0; a leader placed again (a retry) gets a new graph. TU3's own switch
  (ResolveOffBoardStatus 824712E0: a 5-frame debounce, then ToggleOffBoardState) is NOT ported. The "A-pose" half of the
  report has no found cause (no bind-pose source in the pose path; the held landing frame and a stale graph after a
  retry were the candidates).

## 29. Main cast voices, the 1-Up pro and camera, and two items closed (2026-11-15 late night)

Commits 08c83c2 and the one after it on `career-story`. Session notes: filmer-report.md, NOTES.md.

* **The main cast speaks** (EALayer3). `viewer/src/rwac/ealayer3.hpp` is a C++ port of the Rust engine's
  `rwac/ealayer3` (the Skate 2 port's decoder, itself checked against the 2009 debug executable); `CodecDecoder::create`
  now answers codecs 5 / 6 / 7. Every sample of a 1561-sample sweep of `maincastspeech.big` decodes to its declared
  length (all mono 44.1 kHz but ten stereo samples of `1016_30_wrap_idea`); NOT checked bit for bit against the Rust.
  The game plays a main cast line by SPEAKER: `Project::pick_speaker` takes the sentences of the mission line whose
  first bank is named `<id>_<speaker>_...` (HOST: TU3 selects by the speaker's Pro_ID / IP_ID masks of
  `aud_characteristics`; the bank names carry the same speaker). Presentation events of type 3
  (`Objectives.PresentationEvent(.., 3, "Reda", "308")`: Reda = 30, SkateCoach = 31) feed the same path. HOST gates in
  place of the per-event tuning (`aud_speecheventtuning`, NOT read): the same (speaker, line) not again within 12 s and
  3 s of quiet after a line. Seen with the audio engine on a null device: `308_30_follow_chatter` and
  `309_30_follow_behind` in Shingo's Turn, `1307_37_Burn_start` and `1011_37_burn_succ_PC` in a photo challenge. NOT
  heard by anyone yet (levels, timing). Living-world voices are still not wired.
* **The announcer's new-leader line** (08c83c2). `PlayNPCSpeechUsingAttributeAndSkaterIndex(rec, index)` is bound; the
  player (index 0) is SPCH parameter 4 = 1 (`411_35_Newlead_Plyr`); a pro's line needs his `pro_id_ANN` mask: silent.
* **The 1-Up pro rides and the camera goes to him.** `1up_univ_01` found "0 AI path chains" although its AIPATH file has
  12 paths: every path is fed by another, so the head search found none. A file without a head now gives each path as
  its own route (HOST: which line TU3 gives the pro each turn is not recovered). `Online.SwitchCamera(id)` /
  `ChallengeManager.SwitchCamera(id)` put the camera on that rider (its own gameplay camera since 2026-12-28, section 78).
  A record names a locator that begins with a digit with a leading underscore
  (`_1up_univ_01_startlocator_round_1`); both spellings are tried for `AI.RepositionAI` (that locator was not found in the
  challenge's group then: a district locator; solved in section 49). Seen: Cardiel rides the pool
  on his turn with the camera on him, his score counts up, "The Legend, your turn!" brings the camera back.
* **The photo picker's contrast** (D-pad left / right, the Replay Editor's contrast value; neutral 0 INFERRED).
* **Closed: the filmer.** The retail scripts and data never spawn one: no filmer / camera-man / follow-player native
  exists, the films without `Competitors` spawn nothing, and Shingo's Turn's one AI is Reda. "Shingo films you" is text
  and the camera man's voice (character 40). A visible filmer would be a port invention.
* **Closed: `1up_dwmc_01`.** The headless sweep over all 555 challenges ends this DLC 1-Up early with a Lua error: none
  of its records has a `Competitors` field ("No NPC found for single-player challenge!"), so it is an online / party
  1-Up without a pro in the retail data.

## 30. The 1-Ups' own data, teammates as themselves, the photo picker's tables (2026-11-15, after 0bdcdef)

Session notes: teammate-report.md, photo-picker-rest-report.md.

* **A challenge whose id begins with a digit keeps its missions.big group under `_<id>`** (`_1up_univ_01`, locators
  `_1up_univ_01_startlocator_round_1`). The catalogue looked the group up by the id, so none of the fifteen 1-Ups had a
  trigger volume, a locator or a start slot (the catalogue's volume count goes from 3253 to 3275). `own_group` is now
  `_<id>` when only that spelling exists. Seen: the pro is placed at each round's own start locator and rides the
  recorded line that begins there (round 1: 0.84 m from the locator; round 2 at another spot, 1.34 m).
* **A teammate rides a team challenge as himself.** RECOVERED from the port's own save code: teammate t is
  Create-A-Skater slot t of the profile and TeamData member t - 1; `Online.SetTeam` puts AI id 1 on the player's side.
  The first two teammates' models are built from their CAC records when the world loads (`call_skater_model`, the Call
  Skater path) and load beside the leader; `ChallengeBridge::teammate_index(id)` gives the rider his model. HOST: two
  at most (which of them come along: section 57). Team logos are asked only
  by the result screen (`Game.ImageRenderer_LoadTeamLogo`) and exist only as converted files: left out (the
  never-convert rule).
* **The photo picker's effects are steps of the game's tables.** RECOVERED (TU3 input handler sub_82617458): each
  effect is an index into a float table of the Attrib collection `nis_custom_photo` (class 5CFA2765DFA23B43,
  data/db/skatercollections): D-pad up / down brightness (`C8D671C4`) -0.2 .. 0.2 (9 steps), D-pad left / right contrast
  (`6B442E64`) -0.5 .. 1.0 (9), LB / RB saturation (`810D2AF9`) -1 .. 1 (9), clamped at the ends and starting at the 0 entry;
  Y resets; RT / LT wrap round the shots. The game reads the tables from db.big at run time (the retail values stand in when
  the collection is missing). Depth of field (X, `B1AD85CB`: 5 steps, round and round): section 38. The camera sticks: section 38, the magazine page: section 37.
* **Living-world voices.** A mission line whose speaker has no sentence in the main cast bank is looked up in
  `livingworldspeech.big` by the same speaker rule (not seen in a run yet).

## 31. The A-pose after a retry, the announcer's names, the speech tuning records (2026-11-15, after f82ca1d)

Session notes: speech-tuning-report.md, team-logo-report.md.

* **"Sliding along in A pose": found.** After a retry the leader stood on his board with his arms straight out through
  the countdown. `place_leader` called `ride()`, which hands the skater the graph's pose when the graph is "ready"; a
  graph that has not been evaluated yet (the skater is pinned until the countdown ends) still holds its reference pose.
  At the first start the skater had no clip yet, so the clip path ran and he stood normally; a retry (and any placed
  rider that had ridden before) took the graph path. A placed skater now starts the idle ride CLIP and the graph's pose
  takes over with its first update. Seen in a hidden fail + retry run with the leader camera (runs ftlretry): arms out
  before, a normal stance after. The landing frame held over the last two seconds of the route (section 28) was the
  other half of the report.
* **The announcer names the pro who takes the lead** (e3b0d96). A line about a skater that finds no sentence by the
  SPCH parameters is picked by NAME: `Project::pick_named` takes the sentences whose first bank is
  `<line>_<announcer>_..._<Abbr>`, where Abbr abbreviates the pro's recipe name (a start of the first name followed by a
  start of the last: `Kost`, `Dnav`, `LizK`, `Chas`, `Bray`; `ColeB` / `KostG` = the pro's team). HOST: TU3 selects by the pro's `pro_id_ANN` mask. Seen:
  `411_35_Newlead_Buse` and `411_35_Newlead_LizK` in a Maloof run.
* **The speech tuning is the game's.** RECOVERED: Attrib class `aud_speecheventtuning` (9C1F48F5D637E275,
  data/db/skatercollections), one record per event (not per speaker), read through the inheritance chain;
  `tSpeechTuning` is 64 bytes: +8 the speaker's minimum gap, +20 probability %, +24 the minimum repeat of the event by
  that speaker, +32 / +36 the player's speed window (km/h), +52 / +56 the repeat when the Skate Coach / Reda speaks
  (TU3 sub_824A8C78, then sub_824A75F0: repeat, gap, probability, speed). `spch_speech::TuningTable` reads the 242
  event records from db.big and the game applies those four gates in that order; the 12 s / 3 s stand-ins are gone.
  E.g. Reda's follow chatter 308: repeat 10 s, gap 13 s, speed of 21 km/h or more; 309 / 310: repeat 10 s, gap 4 s,
  10 km/h or more; the announcer's 411: repeat 15 s. Seen: with a standing test player the follow chatter stays silent
  (the speed gate) and the wrap line 1010 and the announcer's lines play. INFERRED: +0 as a start delay (applied,
  clamped to 3 s). The other gates: section 68.
* **The player's team logo on the team result screen.** `Game.ImageRenderer_LoadTeamLogo(0, slot)` loads the player's
  own logo (TeamData logo = attrib_hash64 of a `challenge_team_logos` name) through the image the team screens
  registered. NOT seen in a run (the test save has the default logo). The opposing team's logo is not bound: no data
  field or native names it. STILL CONVERTED: the logo images come from `private/menu/teamlogos` (since: section 32).

## 32. Team logos from the game (2026-11-15, after 1c1b73c)

Commits f3168c1 and the next. Session notes: team-logo-report.md.

* **The logo pictures are read from the game.** The menu host takes the logo choices from db.big's
  `challenge_team_logos/predefined` (the children: name `logo_<x>`, asset id text in field C25F26D48CEABD7C); the team
  screen gets that list (`TeamManagementScreen::set_logos`). The converted `private/menu/teamlogos` list is only the
  fallback when the archives are not there. Seen at start-up: `TEAM_LOGOS 42 logos + 9 brand logos`.
* **The picture is the texture of that id** (RECOVERED 2026-12-29): createacharacter.big's
  `data/content/createacharacter/texture/<id>.rx2`, 256 x 128, DXT5, cut out. `LoadTeamLogo` 825A5B20 loads
  `content/createacharacter/texture/<id text>` for an unranked team and the team's own logo by its id
  (`FEImageRenderer::AddTextureByAssetID` 825E1DC8); `LoadAsset` 825A5948 (the logo grid) does the latter. Until then the
  port had fedynamic.big's `data/fe/cas/logos/logo_object_team_logo_<x>_mat.rx2`, picked by its name: Edit Skater's
  128 x 128 thumbnail of the logo, on a dark tile, which came out as a black box and squashed in the 2 : 1 slot.
* **The opposing team's logo.** No data field or native names it. RECOVERED from the data: the game has exactly seven
  opposing team names (`D_TEAMNAME_BAKER`, `BLACKBOX`, `CLICHE`, `DELUXE`, `GIRL`, `HESH`, `PLANB`) and fedynamic.big
  has exactly seven `logo_object_team_brand_logo_<x>_mat.rx2` files with those names. INFERRED from that one-to-one
  match: the opposing team's logo is the brand logo of its name (the shown name, lower case, letters and digits only),
  a child of `challenge_team_logos/brands` (nine: goofy and regular have a texture too, and no such thumbnail).
  Seen: the team result of `street_univ_02` shows the Girl logo over the opposing panel.
* The player's own logo (TeamData logo -> the predefined list) is bound the same way; NOT seen (the test save has the
  default logo and no team name).

## 33. The poster's teammates (2026-11-15, commit ae508c9)

Session notes: pick-teammate-report.md (the control `controls/pick_teammate` disassembled in full).

* RECOVERED from the movies: the poster (`screens/challenge/challenge_signup`) and the Challenge Map import the control;
  `challenge_info` shows the chosen teammates when `Mission.ShowCareerTeammates(isMap)` is true (`InitTeammates`: the
  "Teammates:" block). The natives' shapes: `TeammateSelect.GetSelectedTeammates()` / `GetAvailableTeammates()` =
  `[count, name ...]` (plain names), `GetNumTeammatesForChallenge()` = 1 or 2 (the control has two slots),
  `GetTeamName()`, `Mission.HasUnlockedEnoughTeammatesForChallenge(isMap)`, `Mission.GetTeammateSelectionIndex(isMap)`,
  `Mission.SetTeammateMenuIndex(isMap, index)`; the pick itself arrives as `Game.OnMenuSelect(menu, value, text)` with
  value = the teammate's index + 1. The chooser is the poster's state 30 and the map's state 22.
* The port answers the poster's natives from data: a challenge is a team challenge when its global record has `Teams`;
  the teammates needed = `Competitors.Count - 1` (INFERRED: no field holds the number; the native bodies are not
  decompiled); the names are the profile's roster; the ones who come along are the first of it. Seen: the Campus
  Competition poster shows the Teammates block for a profile with one teammate.
* The chooser and the count that Accept asks for: section 57.

## 34. The NPC animation review (2026-11-15, after 700e54c)

Session notes: npc-animation-review.md (a review of ambient skaters, challenge riders and pedestrians with the living
world's telemetry: `SKATE3_LW_DIAG=snaps=1;events=1;telemetry=<csv>`). The user's words: "in general the animations that
the npc are doing is just really ass".

* **A skater stayed off his board for good** (the review's finding 1; 3 of 6 ambient runs and the contest run). After
  an off-board stretch of a line (node flag 8: he runs beside the board) the next riding node found the graph still in
  a no-board tree, and he slid along the line, through grinds and airs, as a standing figure until he unspawned. The
  port never writes TU3's mount (ResolveOffBoardStatus 824712E0 -> ToggleOffBoardState: NOT ported). HOST: on a riding
  node with the graph in an `NB_` tree the skater gets a new graph, which starts riding (a cut, no mount animation).
  Seen (telemetry of a 6300-frame team contest): 843 rows of `NB_RUN / NB_SPRINT` on flag-8 nodes over four skaters and
  no row of an `NB_` clip on a riding node; each went on riding.
* **Challenge riders turned 90 to 180 degrees at flip-trick landings** (finding 2). A rider (a contest / 1-Up / race
  opponent) had the follow leader's root rule (the board frame on the ground, the skater frame in the air), but a rider
  is any pro on a line another skater recorded, as an ambient skater is: he now takes the ambient root rule (the
  recorded skater frame, his own facing kept). Seen in the same contest scenario: pose snaps of the riders 25 before
  (Koston 12, Carroll 9, Cole 4), 2 after (Koston 2), over a longer ride.
* **A contest rider on a one-path chain stood still when it ended** (finding 3; replaced by section 55). A contest rider's route now goes on
  with the recorded path that begins nearest the end of the last one, within the 4 m of TU3's FindNewPath search
  (another path first, else the same one), up to 150 s. HOST: TU3's AI picks among the round's FilterPaths set. (The
  graph also puts a rider back on his start locator during the round: seen at about 63 s.)
* NOT changed (the review's lower findings): a 90-degree facing pop on the first pose of a placed rider; an ambient
  skater that finds no line to join stands at the end of his line; AI skaters unspawn at 120 m at full opacity;
  pedestrians' stand-turn clips pivot with a little foot slide. No reference pose (A / T pose) was seen on ambient
  skaters or pedestrians; the leader's two cases are sections 28 and 31.
* Also: the Challenge Map answers the teammate natives as the poster does (section 33). NOT seen in a run.

## 35. Contest scores land with the riders; what is left and why (2026-11-15, after f180fca)

* **A contestant's modelled sequence lands with his rider.** The living world reports a rider's landed line (tricks
  since the last landing, then 0.4 s on the ground off any rail: `take_rider_landings`); the bridge's contest score
  model lands that contestant's next sequence on such a landing, from 6 s before the model's time, or 8 s after it when
  no line was landed. A contestant without a rider (the DLC parks have no AI paths) keeps the timer. The AMOUNTS are
  still the model's (the round's data ranges). NOT done: TU3 scores the AI's own tricks through the trick system (the
  scoring vault has `BaseScore` by `ScorableID`, and the path nodes carry scorable ids; a sum of base scores would
  leave out the modifiers and under-score the pros, so it was not used). Seen: the team contest's round still lands
  nine model sequences. A solo-run round (`street_univ_01` round 1) has no model: the script draws the AI scores.
  **Superseded 2026-12-22**: the contestants now score the tricks of their own lines with the scorer (`research/CONTESTS.md`); the
  model stays only for the rounds without a usable line.

### Left open on this branch, and why

* (Photo picker: depth of field done 2026-12-27, section 38.) The magazine page: section 37.
* Folding in the party-play branch: the user's decision (that branch waits for his own test).
* Everything here is checked in hidden scripted runs, telemetry and headless tools only; the user has not played it.

## 36. The poster's teammate chooser (2026-11-15, after 726d63c)

A team challenge's poster (`screens/challenge/challenge_signup`) has a second body, state 30
(`mState_Teammate_Selection`): the control `controls/pick_teammate` in its sign-up mode, with a `controls/menu_picker`
list of the profile's teammates and one "N." row per teammate slot of the challenge. The port now runs it.

What comes from the game:

- The screen, its list, the highlight, the slot rows and the "Pick Teammates" header are the retail movie's own
  ActionScript. The host only answers its natives: `TeammateSelect.GetAvailableTeammates` / `GetSelectedTeammates`
  (`[count, name ...]`), `GetNumTeammatesForChallenge`, `GetTeamName`, `Mission.GetTeammateSelectionIndex` (the number
  picked so far), `Mission.SetTeammateMenuIndex(isMap, index)` (the menu reports its highlight after every input) and
  `Game.OnMenuSelect(menu, value, text)` (value = teammate + 1).
- Input is `UpdateInput(key, controller)` on the screen. `menu_picker` compares the key with the globals `AptUp`,
  `AptDown` and `AptNext`, so the poster's movies now answer the Apt key table (`CrossbarTables::apt_keys`, read from
  the TU3 image: AptUp 0xE, AptDown 0xF, AptNext 0x12E) through `MissionEntryScreen::set_apt_keys`. Without those
  globals the menu ignored every key (the first version's "down does nothing").
- Teammate names are the save's TeamData member names; the slot count is the challenge's `Teams` / `Competitors` data
  (section 33).

When it opens, what A and B do and which teammates come along without it: section 57 (the first version opened it with every A and started
the challenge with the last pick; the table below is of that version). The picks are roster indices. The rider that the graph calls teammate
k takes the model of pick k, and the standings' teammate rows take the picked names in pick order.

Host state lives in `tools/deck_viewer/main.cpp` statics (`team_picking`, `team_picks`, `team_choice`, ...), because
`MissionHost::fill` rebuilds the poster model every frame; the screen's answers (`picks`, `menu_option`) are read at
input time on the next frame.

Test hooks: `--test-teammate N` unlocks N teammates at once; `SKATE3_TEST_TEAMMATE_NAMES=a,b` names unnamed teammates
(a hidden run cannot type in the name popup); `--mission-entry-input` takes `up` / `down` / `accept` / `decline`; the
log prints `MISSION_ENTRY teammate chooser opened`, `chooser key N (highlight M)`, `teammate K picked`, `teammates
chosen: ...`.

Checked in hidden runs (street_univ_02, one teammate slot):

| profile | input | result |
|---|---|---|
| 2 teammates | A, down, A | list shows both names, highlight moves, `teammates chosen: 2`, rider 1 is `teammate_02_...` |
| 2 teammates | A, B, A, A | B returns to the poster body, second A re-opens, `teammates chosen: 1`, rider 1 is `teammate_01_...` |
| 1 teammate | A | no chooser, the challenge starts with `teammate_01_...` |
| 2 teammates, ftl_univ_01 (no team) | A | no chooser, the challenge starts |
| 3 teammates, race_univ_02 (2 slots) | A, A, A, down, A | first pick 1, the same again is refused, `teammates chosen: 1 2`, riders 1 and 2 are `teammate_01_...` and `teammate_02_...` |

## 37. The magazine page of a cover photo challenge (2026-11-16, after 0faa67c)

After the photo picker of a cover challenge retail shows the photo on a magazine page or a billboard. The port now does
too. Evidence: session notes `magazine-cover-report.md` and `magazine-layers-report.md` (TU3 decompiles), and the
game data itself.

What TU3 does (RECOVERED unless marked):

- The picker's confirm (A, `sub_82617FE8`) tests the challenge: the `photo_effects` record (Attrib class
  `0x60510D20032AEBE9`) that its LOCAL data name, field `52FC1A3F4D7EF1D8` (a RefSpec; the parent `photos` names `default`), must descend from
  `magazine` (`sub_8264EB48`) or `billboard` (`sub_8264EC18`). If not: no page (the last point below). It is mostly the record with the challenge's
  own name, but photo_univ_07 names photo_univ_08's, photo_univ_08 names `default`, and the packs' photos name records of the base game. (Until
  2026-12-27 the port went by the name: a page after the story's first photo, none after photo_univ_07 and the packs' eight.)
- The picker itself shows what the page will cut off (`Mission.GetChallengePhotoLayout` 825C0338 -> 826186D8): for a single page (0, 1, 2) the picture is
  darkened left of x 358 and right of x 922 of 1280 with a dotted line at both edges, for two pages (3, 4) the fold is a dotted line, a billboard and a photo without a
  page have nothing (in the port since 2026-12-27).
- The page class (`sub_8264ECE8`, first ancestor found in this order): `magazine_singlepage_fullpage` 0,
  `magazine_singlepage_thrasher` 1, `magazine_singlepage_sbm` 2, `magazine_twopage` 3 (4 widescreen), `billboard` 5
  (6 widescreen). It is the SetState value of the movie `screens/mags_promo/mags_promo` (FE state 69
  `FrontEndState_MagazinePromo`, screen 115).
- The picture: the render thread draws the collection's layer array (field `0x0D381BFD790DB130`, 64-byte
  `Sk8::Render::PhotoEffectLayer`, a challenge's own array replaces its parent's: INFERRED) over the captured scene
  frame in array order, then cuts the crop rectangle out. Rectangles are in a 1280 x 720 frame. Layer types: 1 crop, 2
  a picture by name (`data\fe\source\images\magazine\<name>.rx2`, the whole texture stretched to the rectangle, tinted),
  3 a colour rectangle, 4 a fixed text, 5 the player's team logo, 6 the team name, 7 a skater's name, 8 an output size.
- Type 7's name: the challenge's `challenge_global_data` Int8 `0x0AF3F024F18EAB9D`, 0 (or absent) = the profile name, N =
  teammate N. In the data it is N for `photo_anyw_N1` / `photo_anyw_N2` (and the team films `film_anyw_N1` / `_N2`).
- Text: word +4 picks the font (2 futuraoverprint, 3 the debug font, else futuraheavy), word +8 the alignment (2 right,
  3 centre, else left), +12 a shadow flag, +52 a rotation in degrees. The font's own drawing code was not read, so the
  anchor ((x, y) = top left of the line), the size (w = h = text height) and the pivot ((x, y)) are INFERRED; in the
  runs the names land inside the caption bands of the page art, tilted like the bands.
- The movie loads the picture with `MagazinePromo.GetPhotoMemcardAsset()` and shows button help Y Edit / B Retry /
  A Continue. Offline input (8264EA88): A finishes, Y goes back to the picker, B opens a confirm popup (217) and then retries.
  The picker itself (input 82617458) has no B: a photo is retried from the page after it.
- **What comes after it** (2026-12-26). The magazine page leaves with its answer (8264E9E8, 8264F1B0). Then, or at once when there is no page, 826181C8 stops the
  photo's song (not before a Retry) and lets the front end's black (section 49) rise for 400 ms, to about half; 82618428 goes on: a Continue pops the scene and sends
  `cMsgHUDContinue`, a Retry restarts the challenge in full black, and **a photo without a page has its scene cut away and gets the small end page** (FE state 4, screen
  34) with the graph's Continue / Retry over the world, which stands still. The black goes back as it came. The picker stays as it is until then (its `SetState(-10)` asks a
  clip for a label it does not have). The Retry of such a photo has another song (825F1AF0, 8249C488: types 37 and 38 that are no cover).

The cover list, by the field in db.big and in the packs: 29 challenges of the base game, eight of the packs (`skate3_magazine_check <data dir>` lists the records).

| page | challenges |
|---|---|
| 0 full page | photo_anyw_02 / 12 / 22 / 32 / 42, photo_dwtn_03 / 05 / 06, photo_indu_01 / 03, photo_univ_01 / 02 / 03 / 05 / 06 / 07; photo_artg_02 / 03, photo_dark_01, photo_dwmc_01, photo_mmcn_01 (photo_univ_01's page), photo_mmcn_02 (photo_univ_02's), photo_dwmc_02 (photo_dwtn_03's) |
| 1 Thrasher | photo_univ_04 |
| 2 SBM | photo_indu_06 |
| 3 / 4 two pages | photo_dwtn_01 / 02 / 04, photo_indu_02 / 04 / 05; photo_artg_01 (photo_dwtn_01's) |
| 5 / 6 billboard | photo_anyw_01 / 11 / 21 / 31 / 41 |

Not covers (they name `default`): photo_dwtn_07, photo_ind_01, photo_univ_08 (the story's first photo), photo_univ_09, photo_dwgh_01.

The port:

- `tools/deck_viewer/magazine_cover.hpp`: `read_cover` (page class and layers of `Mission::photo_effects`, from the skatercollections vault at run
  time) and `compose` (the layers over a frame, on the CPU). HOST: TU3 composes on the GPU into its own photo target;
  the port captures ONE presented frame without the UI layer (`DebugViewer::request_capture(cb, true)`, with the
  picker's brightness / contrast / saturation look on it) and composes at that frame's resolution, on the centred 16:9
  part of it.
- Page art is read from the retail `fedynamic.big` when the photo is taken. The team logo is the Create-A-Character
  texture of the logo, as retail's (section 32). Texts use the front end's bitmap fonts with the fe_fonts row scale, as
  the menus do. The debug font (word 3) does not exist in the port: futuraheavy stands in (no record uses it on a cover).
- `EndChallengeScreen::set_magazine` hosts the movie; `PauseMenuHost` keeps the picker up until the picture is ready,
  then swaps it for the page (`set_magazine_page`, `take_magazine_capture`, `show_magazine`); the picture is the FE
  image `photo:career`. The held photo scene stays behind the page. The port renders widescreen: pages 4 and 6.
- Sounds: page shown 0x93A305B8, A 0xEA167A71, B 0x4CC8B818 (the state's own).
- The answer goes to `ChallengeBridge::photo_taken` (the dip, then `end_choice` or the end page). Until 2026-12-26 the picker's A was Continue for a photo without a page:
  no end page, no Retry. The PHOTO row of `challenge_bridge_check --props`.
- The photo the player goes on with is kept in the save when a wall of the city shows it (75).

Checked:

- `skate3_magazine_cover_tests` (ctest `magazine_cover`): crop, picture, colour and text layers on synthetic frames, and
  the page classes of six records from the user's db.big. The picker's three layouts: crossbar_tests.cpp.
- Hidden runs (scratchpad `run_mag1.ps1`, `run_mag4.ps1`; force_complete, then the picker):
  photo_univ_05 -> `MAGAZINE photo_univ_05: a cover, page 0`, the page with the Thrasher art, the photo and the profile
  name "The Legend" in the caption band, A -> `ID_COMMON_CONTINUE`; photo_univ_04 -> page 1; photo_anyw_11 (teammate 1's
  billboard, a three-teammate profile) -> page 6 with the teammate's name in the band.
- Not seen in a run: the team name and team logo layers (the test profiles have no team name or logo), a two page
  spread in the game (only as a composite from the check tool), the picker's look values on a page.

## 38. The photo picker's camera rotate and zoom (2026-11-16, after 8f0451d)

The picker movie shows the hints "LS Rotate camera" and "RS Zoom camera". Until now the sticks did nothing.

- RECOVERED (2026-12-22): the screen's update 82617100, 60 times a second. A left stick past 0.2 (either axis) sends
  `cMsgNISPhotoAvatarMove {LX x -0.4, LY x -0.4}` degrees, a right stick past 0.2 `cMsgNISPhotoAdjustLens {RY x -0.2}` degrees.
  `ScenePhotoCustomizer` adds them up, each angle within +-30 (8282A250), the lens within +-10 (828378B8). The camera stays where the
  photographer stands and TURNS: from there to the hips, first down by the second angle, then about world up by the first (avatar 6,
  GetAvatarPosition 82673560); the lens angle is added to the field of view (82676D48). `cMsgNISPhotoReset` (82617BD8: the picker opens,
  Y) puts both back; stepping to another shot does not. (Until then the port circled the skater, with rates of its own.)
- The magazine page keeps what was set (the photo behind and on the page is the same view).
- Test hook: `--mission-entry-input F:photo_rotate` (12 degrees to the right) and `F:photo_zoom` (5 degrees closer).

Depth of field (X, since 2026-12-27): TU3 cycles 0, 0.05, 0.1, 0.15, 0.2 and posts `cMsgNISPhotoAdjustDOFIntensity` (82822F80 -> ScenePhotoCustomizer),
which 826766B4 adds to the take's BLUR_INTENSITY (0 in every photo take): the background blurs from half the distance to the skater plus 10 m on
(section 20, the focus).

## 39. The follow leader against retail: feet, body, start, trail, end countdown (2026-11-16, user report 5)

The user played Shingo's Turn (`ftl_univ_03`, the leader is Reda) in the port and in retail and sent both clips
(`M:\videos\Videos\our version.mp4`, `M:\videos\Videos\2026-11-16 18-52-34.mp4`). Their words: "the shingos turn
animations are soo off man / the feet keep clipping in the board / the tricks are wrong / angles of the skater is off",
then "the line has like smoothing it fades on the bit thats close to me / the ender timer is different its like the
normal countdown / the start is really buggy in our in retail he just starts like on his board / i think you need to
add the same shit you do for the player character to fix this".

### What was wrong (measured)

The leader replays a recorded line. His deck is drawn at the line's recorded orientation; his body is the stock graph's
pose. Two things the player's skater has were missing for him:

1. Nothing put his feet on the drawn deck. `SKATE3_LW_DIAG=board_gap=1` prints the angle between the drawn deck and
   the pose's own deck joint per graph tree: 5 degrees in plain riding and pushing (constant), salad grind 10,
   noseslide 16, 50-50 8 (peaks of 58), ollie 20 (peaks of 50). The feet stand on the pose's deck, so they cut through
   the drawn one.
2. His body was rooted in the recorded BOARD frame at the line point. So the body leaned with every pitch and roll of
   the deck (a salad grind's nose-up, a 50-50's tilt) and took the deck's turn in slides on top of the turn the slide
   pose already holds.

The constant 5 degrees came from the deck's rest rotation being captured once from the live pose, at a tick where the
pose was still blending out of the placement clip `R_IDLE_RIDE_N_0_CYC`, whose deck joint points the other way round
than the graph poses' (measured: 175 degrees apart).

### What retail does, and the port's version of it

- RECOVERED (the player's port, `tools/deck_viewer/skeleton_root.hpp`, TU3 `Skeleton::UpdateRootTransforms` 82BE0318):
  `animation -> world = T(board position) x reckoning x heading alignment x T(-animation board translation)`. The
  animation's deck joint sits on the board; the heading alignment turns the animation so its deck points along the
  real deck (re-derived every ground tick, kept in the air); the attitude is the reckoning frame's, not the deck's.
- RECOVERED (the player's port, `foot_ik.hpp`, TU3 foot IK 82BEDCF8 ...): the feet are solved onto the physical deck.
- Retail's AI skater is a physical skater, so both apply to it. The port's leader has no physics, so:
  - `living_world_system.hpp`: the leader's root follows the same formula. HOST stand-in for the reckoning: the up of
    the line's recorded SKATER frame and the facing of the earlier rule. The heading comes from the pose's deck joint
    (the nearer of its two half-turns); the air keeps the last heading and deck offset. The drawn board sits at the
    line point. `leader_root=board` restores the old root.
  - `npc_feet.hpp` (HOST model of the foot IK, not a port of the physical solve): a foot standing on the pose's deck
    (inside the deck's outline, near its top) is carried by the rotation pose-deck -> drawn-deck and its leg is bent
    with a two-bone solve that keeps the knee's side; eased out over the first 0.08 s of an air and in over 0.12 s
    on the ground. `leader_feet=off` disables it. ctest `npc_feet`.
  - The deck's rest rotation comes from the bank's riding pose (turned half round to match the graph pose's deck).
- After: the gap is 3.4 degrees riding, 2.3 pushing, 2.6 in the noseslide; on the 50-50 ledge grind by the bookstore
  he stands upright, sideways, with both feet on the board, as in the retail clip (before: bent over, tilted with the
  board). Session notes `runs\rootA\compare3.jpg`.

### The start

- Retail: the screen comes back with Reda standing on his board about 10 ft ahead, one foot on the ground (that is a pinned skater's ForceBrake, section 55
  "Held"); he waits about 1.5 s and pushes off.
- The port: the ambient spawn's 1 s fade-in left him a ghost through the countdown: a challenge's skater now starts
  at full opacity. His start slot floats 0.13 m over the ground (the locator's height): he now stands at the line's
  deck height. Seen in a hidden run: visible and standing from the first frame.
- NOT fixed: after a RESTART the player's camera frames the player left of centre and the player's own body hides
  Reda for the countdown (he is there: the leader camera shows him). Retail frames the player right of centre. That
  is the player camera's framing after a teleport, not the leader.

### The trail

Retail's trail is a short pale streak behind the leader's board, a few metres long, gone before it reaches a follower
who is close. The port drew all 71 points (about 17 m) as a solid blue band. HOST (guided by the clip; the follow
indicator's own visual record and its fade graph were never read): opacity falls from the newest point to nothing
over 4.5 m, the alpha pass under the additive band is weak, the band is 0.6 of the `smallarrow` width
(`tools/deck_viewer/follow_trail.hpp`).

### The end

- Retail shows the end countdown as whole seconds, big and red ("10", "09" ...). It is hud2/hudtimer (`HUD2.StartTimer`;
  section 54, "The clock"); the port's text there read `0:09.58`, which was the port's own mistake.
- The finish ARROW: retail shows the large down arrow at the end from the start of the challenge. The graph runs
  presentation event 66 (`race_final`, the indicator `ftl_univ_03_vi_01`) on the first objective's activation; the port
  logged it as "not run" and showed its endpoint arrow only once the leader had arrived. Event 66 now shows it
  (`MissionHost::endpoint_shown`). Seen in a hidden run: the arrow over the finish, the red "9" of the countdown.
- NOT done: the OWNED emblem animation (the port shows "Challenge Complete!" first), and Reda's bench grind at the
  very end of the route (the port's leader ends beside the bench).

### Not looked at yet

- Flip tricks in the air: the board spins from the record, the body plays the graph's flip clip; whether each recorded
  trick is the one retail shows was not compared frame by frame.
- Contest / 1-Up riders and ambient skaters do not have the feet step or the new root (only the follow leader).

### Method

Hidden runs of `ftl_univ_03` with `--mission-leader-cam --mission-follow-diag 0.5` (under 1 s the stand-in is put
on the leader's trail every 40 frames, so the challenge does not fail) and `--mission-shot-at`; presented frame = the
log's "graph grind ... at frame N" + about 75. The user had the test build open, so the exe was linked beside it as
`skate3_deck_viewer_dev.exe` (session scratchpad `build_dev.ps1`; `run_hidden.ps1` takes `SKATE3_TEST_EXE_NAME`).

## 40. Riders, the OWNED crest, the leader's ride-out, the restart framing (2026-11-17, after 7a3f3d0)

Follow-ups of user report 5 (section 39).

### Challenge riders get the leader's rules (ae8305b)

- Contest / 1-Up / race riders are leader slots, so they already had the feet step; now they also take the leader's
  root (Skeleton::UpdateRootTransforms placement, section 39).
- New for all of them: on the ground the drawn deck is the recorded deck or the same deck turned half round about its
  up axis, whichever is nearer the pose's own deck; the choice is kept through the air. A rider rides any pro's
  recorded line, often switch / fakie, and the recorded deck pointed against the pose's for about a third of the ride
  (1-Up, Cardiel, `board_gap=1`: 180 degrees), so the feet step would have carried the feet to the other ends. Retail's
  effective deck turns half round the same way on the fakie flag (82453A58). Ground riding 39 -> 8 degrees mean.
- Air: the gap stays large (60 to 110 degrees during flips, 75 on the air cycle of the 1-Up's vert airs): the drawn
  board spins with the recorded trick while the body plays the graph's own flip / air clip. Not addressed.
- street_univ_02 with `snaps=1`: rider pose snaps unchanged (2 each, all at placements and repositions).

### The OWNED crest (ff234c8)

Retail (the user's clip) shows a large crest with "OWNED" over the skater when a challenge is won; the port showed the
plain "Challenge Complete!" text. RECOVERED (session notes `owned-emblem-report.md`, Sonnet, one IDA run on a fresh
copy): HUD2 component 24 OwnedItHUD = `screens/challenge/ownthespot` (screen 26), component 25 KilledItHUD =
`screens/challenge/killedit` (screen 27); one native class (vtable 82305F38): Show 8266A520 sends `SetState(0)` then
`SetState(1)` (the movie's "Start": visible, gotoAndPlay), Hide 8266A588 `SetState(0)`; the word is fixed in each movie
(ID_COMMON_OWNED / ID_CELEBRATE_KILLED). The port now shows ownthespot for a win (3.1 s, OwnedItHUDDisplayTime) and
drives killedit the same way (it used the constant `kIntro_TopLeft`, which is 1 by value: same effect).
`screens/nis/owned` is a different thing (a left-side banner with the spot owner's name).

### The follow leader rides out his line (ff234c8)

Retail: after entering the end volume Reda keeps rolling, finishes the bench grind and stops a few metres on. The port
pinned him on entry, which froze him in that tick's pose (arms out, mid-landing) for the whole countdown. He now
rides the rest of his line (path serial 11 ends 10 m past the end volume) and the route end stands him still.

### The restart framing: not a port bug

After a restart the player camera framed the player left of centre and the player's body hid Reda; retail frames the
player right of centre. The test profile's skater is goofy (log: `CAS_RECORD ... stance goofy`); the user's retail
character rides regular. The camera's side follows the stance, so the framing mirrors. Not changed.

### "The tricks are wrong"

The leader's tricks are the recorded line's (resolved through the TU3 scorable table). Comparing the user's two clips
trick by trick is not reliable (different player paths, rubber band, a bail in the retail one). What was visibly wrong
in the tricks was the feet and body against the board (section 39). Still different: in the air the board follows the
record while the body plays the graph's clip (see Riders above).

### The board in the air is the animation's (2026-11-17 later)

In the air the leader's and riders' board is now the pose's own deck (the flip clip's board), not the recorded board
quaternion: retail places an airborne skater's board on the animation's board part (the hook target,
SkeletonRootFrames::animated_board_target 82BDDA5C; the player's port does the same). Drawn from the record the board
spun its own way while the body did the graph's flip (runs `flipR` / `flipP`, Shingo's Turn kickflip and varial
kickflip: before, the board stood on end a foot away from the feet; now it flips under them and is caught). The
2026-11-03 "dark catch" that made the record the choice came from the clip bridge's time-fitted pop clips; the graph's
flip trees run INTO / OUT and the catch completes. `SKATE3_LW_DIAG=leader_air_board=record` restores the old board.
Not changed: on the 1-Up's vert airs Cardiel goes nearly upside down over the coping (the root follows the recorded
skater frame); not compared with retail.

## 41. Challenge natives the game now acts on (2026-11-17, after de2172c)

The user's "keep going, test it yourself": run logs of the career challenges listed `CHALLENGE_HOST not acted on: ...`
for natives whose effect the player would see. These are now acted on (each checked in a hidden run):

* **`--mission-leader-cam` on races** (8fd1411): with no follow leader the camera takes challenge rider 1.
* **`HUD2.ShowTeamCentralMessage`** (0403850): the args are s1..s4 (the team names, `#` stripped; the fallback is the
  team's own name), so the banner no longer shows a raw `{0:s}`. **`HUD2.ShowCustomTeamCentralMessage`** (d28d20b) too.
* **SessionMarker overrides** (02c467e): `Disable/EnableSetSessionMarker` and `Disable/EnableUseSessionMarker`
  (0x82D4E4E0 / 488, 0x82D4E590 / 538: the challenge teleport manager's per-activity overrides) block the player's own
  marker set / use while on; `SetSessionMarker` (0x82D4E3D8) sets one at the player; `ClearSessionMarker` (0x82D4E400)
  clears it. Reset at each challenge start. Checked on photo_anyw_11 (log `MARKER set refused`).
* **Race position** (479676a): `Race.GetEstimatedTimeToFinish(0)` answered 1 s, so the player was always first. Now
  everybody's is the original's: the metres left through the splits at 9 m/s (section 54, "The race manager"; RACES.md).
* **`ChallengeSpeech.PlaySkaterSpeech(index, id, n)`** (n: section 68; b73bc50, RECOVERED 0x82843C58 -> ChallengeAudioManager::
  PlaySkaterSpeech 82D54658): index 0 is the player (character 0), else the rider's characters_marquee record field
  117BF4CD5C49C4C5 (eSk8Characters; vault data/db/skatercollections; Cardiel 18, Busenitz 15), Unknown 0x27 without
  one, then PlayMissionSpeech(character, id). The race's pass taunt plays (`908_18_Card_AiPssPc started`).
* **Race gates and the race's chevrons** (7980e72). The race graph adds its gates with
  `VisualIndicators.AddTriggerIndicator(group, GateVolume, IndicatorType, RibbonInstance)` (mode 2 a gate, 4 the
  finish with `self.RaceFinalGateRibbon`) and its own `self.VisualIndicators` (8 chevrons on race_univ_02) with
  `AddIndicator`. RECOVERED (session notes race-gate-indicators-report.md, Sonnet IDA pass):
  - tTriggerIndicator: +0 the trigger instance, +4 mode, +8 ribbon_indicator key (extra +8), +0x10 ribbon_spline_colour
    key (extra +0x20), +0x18 enabled. The extra record is a tSplineBankObject (two RefSpecs).
  - Drawing: AddIndicatorsFromGroup 0x82D4FB48 -> GetVisibleIndicators<tTriggerIndicator> 0x82D5D858 ->
    VDWriter::AddRaceGate 0x827A9F48 (32 slots; modes 1 / 2 / 4) -> VIPresentation::UpdateGateSplines 0x827AF4E0. The
    shape is the ribbon_indicator's ribbon_spline (racegate 0x0001AE2703E38707 in miscload.big
    visual_indicators_sk82.rx2, flags 2), placed at the volume's centre in the volume's orientation, each axis scaled
    by 2 x the volume extent / the spline's bounding-box size (GetTransformMatrix 0x827AF330): the gate fills the box.
    Not billboarded, no range limit or sort (unlike location ribbons: 400 m, nearest 22). The colour key picks the
    ribbon_spline_colour front / back textures.
  - RemoveTriggerIndicator / RemoveByType / DeleteGroup take gates away; nothing hides a gate on pass by itself.
  Port: the bridge keeps the trigger nodes by volume (`trigger_indicators()`), each gate's style from the gate record's
  RibbonInstance (local data RaceHeats[] -> Legs[] -> Gates[]; the finish RaceFinalGateRibbon); main.cpp draws them
  with the sign-up emblems' SplineBlock path at the mission volume's box. The challenge's own VisualIndicators are a
  catalogue list too (`kChallengeIndicator`); drawn is exactly what the graph has put up, in its own look and colour (section 76).
  Every ribbon_spline_colour texture pair is read from miscboot.big vitextures.rx2 (the finish is red).
  race_univ_02: 10 gates + the finish drawn (blue gate frames across the ditch, the red finish), 8 chevrons.
  No difference: SplineIndicator::Update's own distance cull (827B1B70: where the far fade ends) and flag bits 29 / 30 (gate / finish; UpdateGateSplines 827AF4E0
  does not read them). The random flicker and wobble of that function are off in every style a ribbon_indicator names. In a skate.Park the far fade ends ten times
  further away; the location ribbons (the anywhere photo's camera) are drawn there too. The minimap's race icons: section 62.

Checked and not a bug: in leader-cam runs a racer 700 m from the player seems to crouch with no board. The world
there is drawn at the far LOD (streaming centres on the player) whose ground lies above the real surface; telemetry
has him riding (BTREE_RIDING, flags 0 / 2) the whole time.

Still not acted on in a race (no visible effect yet, or a larger task): `ChallengeMusic.PlayMusic` (race music),
`HUD2.DPO*` icon / colour, `HUD2.LeaderboardHUDSetShowPlayers`,
`NIS.PreloadNIS` / player indexes, `ChallengeReplay.ResetReplayBuffer`, `AI.FilterPaths` / `StartLapPaths`.

## 42. Challenge music from the graphs; race music on game.mpf (2026-11-17, 80275ee)

`ChallengeMusic.PlayMusic(self, trigger)` (0x82845670 -> AudioInterface vtbl[13], Lua TriggerMissionMusic 8248B198) was
not acted on; the port started a challenge song itself for every non-race challenge. RECOVERED (side-session notes
sounds-music-tu3.md 1.1 / 1.3, sounds-music-modes-tu3.md 1.2, sounds-pathfinder-events.md):

* Only two retail graphs call it (graph-natives.tsv): **contest_shared** (Countdown, Start, AlmostOver, Over, Abort)
  and **race_shared** (Start in run_heat, Win or Lose in end_heat). (Corrected 2026-12-26: most other challenges have songs of their
  own, which another native starts: section 69.) The bridge queues the calls
  (`take_music_triggers()`, `race` = the calling graph is race_shared) and main.cpp maps them through
  TriggerMissionMusic's table (8248B258): Countdown -> COUNTDOWN, Start -> START, Abort -> ABORT, AlmostOver ->
  ENDROUND, Over -> OVER, Win -> WIN, Lose -> LOSE. EXIT (back to the default music): a contest's comes with its last state
  (section 69), a race's is the host's, 3 s after the challenge stops. The old host rule stays only for runs without the challenge bridge.
* Contests: ChallengeTrigger 8249E1E8 (state 8, ipod project), with the list the contest's record names (section 69).
* **Races**: RaceTrigger 8249E498, state 6 on the game project (track 0x12000001), volume type Race (1):
  - COUNTDOWN, or START with no node playing: the initial controller 77 (aud_race layout +4), event 0x23BE42D = one
    of the 8 race songs (section 5 + RANDOMSHORT % 8), its 1st start marker (the intro). The intro's end marker
    leads to the 2nd start (the body). The body is two parallel chains (the controller <= 70 mix A, > 70 mix B);
    its last node is index **0xFFFC** (a sample-less hop the reader did not accept: game.mpf failed to load with
    "node sample out of range") into a section-63 0xFFFE node that jumps back to one of six points of the body at
    random, so a race song loops for as long as the race runs.
  - WIN -> event 0x2C17631 = the 3rd start (win ending), LOSE / ABORT -> 0x288B48E = the 4th (lose ending); soft:
    behind the playing sample and the next one, 1.1 to 3.0 s after the finish (the stream takes a new request only while
    it holds at most one: 8295DC58, 8295E2F8); the ending's end marker stops the track. ENDROUND / OVER = PATH_stop.
  - **The cymbal (2026-12-28):** right before that event 8249F130 plays one more sound, on the next beat of the playing
    sample (`PATHSTATUS.timeleftinbeat`; every node of a race song is one bar of four beats). Which one: each song has a
    node with index **0xFFFD** behind its first start ("post an event"), which sets the named value `raceoverlay` to 0..7;
    8249E680 sees it, 8249F028 loads `data/audio/music/overlays.big|<name>.snr` (8249EEA0: aud_music `overlays`, field
    2834CACED3DB5A4E: all eight are `Cymbal_Overlay`) and sets the value back to -1. Loudness: the Race volume x 1.2
    (BD415D2388E07070), set once. It is a slow swell, loudest 2 s after it starts: about when the ending comes in.
    overlays.big is a plain BIG4 archive; its sixteen `*_Overlay_Ending_*` are used by nothing, `Chase_Scratch` belongs to
    the security chase. The port keeps its queue longer (below), so an ending first drops what waits behind the next sample.
  - The controller every update (CalculateRaceIntensity 8249E9B8, speed mode, aud_race `default`, which every race's
    record names; read from db.big): held 5 s at 77, then 127 x the 8-point graph of clamp(speed km/h / 75, 0, 1),
    slew-limited 1.0 up / 1.7 down per update; 0 at once while bailed, also in the first 5 s, and up again from there.
  - End markers with branches on game.mpf follow them; a marker with repeat R decides by a counter loaded with R
    (INFERRED: once per stay on that marker). The ipod / world projects keep stopping at end markers.

* HOST: the music stream is kept 3.5 s ahead by time (TU3: the playing sample and one more, asked for once less than the
  3 s track latency is left, PATHI_seeknextnode 829582A0, on a thread of its own): race samples are 1.1-1.5 s and the
  two-piece queue ran dry on frame hitches (a whole race: 1.39M underrun frames, ~8 %; now 0). So a race song follows the
  speed up to 2 s later than in TU3.

Checked (hidden runs, `--audio-out null`, race_univ_02): START -> `MUSIC race song: game.mpf section 6 controller 75` (77 since 2026-12-28),
volume type 1 (Race); the player standing -> controller 69 (mix A) after the hold; the race lost on time ->
`MUSIC race 7` / `lose ending`; a whole race with 0 underruns (run music5). Not heard by a person yet. The win ending
and the cymbal (2026-12-28): the ctest `challenge_music` and a recording of the engine alone (song 12: the ending 1.7 s
after the win, the cymbal loudest 1.9 s after it; before 4.5 s and no cymbal); not yet in the game. Contest street_univ_01 (run music6): countdown -> `MUSIC challenge 1`
(music off), run_round -> `MUSIC challenge 2`, a challenge_playlist song, volume type 2 (Contest). ctest 195 / 196 (the
unrelated anim_stock_collections).

## 43. Shingo's Turn report 6: the nose manual, the start, pedestrians, the finish arrow (2026-11-17, after 01d9335)

User (2026-11-17): "redas nose manual near the end is still really broken his animations are still off on alot of tricks",
"the start is still off reda like bugs tf out then starts skating", "red is not colliding with peds", "the ending arrow doesnt
dissapear after the mission is over". Checked in hidden runs of ftl_univ_03 (base1 before, fix1 / fix2 after; leader cam,
`--mission-follow-diag 0.5`).

* **Manuals (trick class 8).** The route has one: scorable `nosemanual`, about 34 s in (run base1 frame 2343), 30 frames
  after an ollie. The port did nothing with class 8, so Reda rolled on in the riding pose while the line held the wheelie.
  RECOVERED (doc 26 sec. 3, ai_skater default): state 8 writes `Manual = +836` every update until EndTrick; the value is
  `AI::CalculateManualIntentValue 82469338` = 0.5 (`742E1EE3337D654E`). The stock motion graph reads `Manual > 0` as the nose
  manual and `< 0` as the tail manual and engages only after `ManualEngageTime > 0.2` (MotionGraphIncludes/ground.xml
  Turning.Manual; the graph derives it from the held intent). Now: `Manual = +-0.5` (sign from the name: INFERRED) from the
  manual node to event 2 / the next StartTrick; while the manual is impending and the skater is airborne or landed under 5
  frames ago the value already goes out, and in the air `BoardAdjustAngle` 0.257 (tail) / -2.677 (nose) with `BoardAdjustMag`
  0.5 tips the board for it (GenerateTurnIntentsAir 8246B358 -> SetBoardAdjust; values from the Skate 2 Rust port's
  path_controller.rs, same engine: INFERRED equal in TU3). No push / brake / anticipation / crouch while it is held.
  The board adjust matters: the graph lands straight in a manual only from InAir.BoardAdjusts (air.xml, priority med
  beside Land); without it Reda took the normal landing and reached the manual 20 frames later (run fix1), with it he
  tips the nose in the air (BLEND_ADJUST_NOSE) and lands in B_NOSE_MANUAL / RollingForwards until the line drops off the
  ledge (run fix2). Smoke: `SMOKE_MANUAL=nose|tail|ground` in npc_graph_smoke (ctest npc_graph_smoke_manual; HoldPattern
  in the air blocks the board adjust, and the leader never sends it). Log `MISSION_LEADER graph manual nose`,
  telemetry sig `M`.
* **Start.** Telemetry base1: slot 1 (118.15, -231.35) is 6.7 m from the line's first node, straight ahead of Reda; the
  generic 0.5 s join slid him over it at 13 m/s while B_PUSH_INTO started ("bugs out then starts skating"). Retail's leader
  is a physical skater that AttemptToJoinPath / BlendToPath steer onto the line as he pushes off (the line is followed in
  space). HOST: the leader's start join takes the gap at 2.5 m/s on top of the line's motion, smoothstep (at rest at both
  ends), and the graph gets the speed he is shown moving at during it. Run fix1: 0 -> 9 m/s over 2 s, pushing, no jump.
* **Pedestrians.** Pedestrians only reacted to the player. TU3's AI skaters are physical skaters, so SkaterAvoidance and
  PedestrianColliding (8269DA00) answer them too (the Rust port: pedestrian_collision_contacts.rs, the same contact path).
  Now every active AI skater (leader, riders, ambient) gets the pedestrians' avoid step / jump and, inside the contact radius,
  the stumble / knockdown (HOST: radius test, the AI is not in the port's physics solve; the AI skater does not bail).
  Log `LIVING_WORLD AI skater hit pedestrian` (run fix2: Reda into male_ambassadors_big at 5.2 m/s).
* **Finish arrow.** The completion and fail paths of MissionHost did not clear `leader_end_volume_reached_` /
  `endpoint_event_` (event 66), so the endpoint arrow stayed drawn after the challenge (through the OWNED crest, the end
  screen and free skate afterwards). Now `MissionHost::finish_arrow_shown()`: drawn from event 66 / the leader's arrival
  until the graph shows its result (graph_won / graph_failed set `result_in_`), and never without a running challenge
  (INFERRED: retail's indicator lives in the challenge's asset group and goes with the challenge's end).
* Rust comparison (session notes rust-npc-animation-report.md, Sonnet): the Rust port runs AI skaters as full physical
  skaters (PathController port + a capped physics nudge), catches grinds with physics, toggles off-board with
  ToggleOffBoardState pulses and recovers a lost AI by a teleport to a safe node + settle frames. The port's leader stays a
  kinematic replay with a graph-driven pose (R6 not done): the remaining "tricks look off" gap is there.

## 44. The follow leader as a physical skater (2026-11-17, after 70fca09)

User (after report 6): "Physical Reda now". Retail's AI skater is an ordinary skater actor: its own board physics and Action /
Motion graphs, fed the intents a pad would write by AI::PathController (Actor::GenerateActionGraphIntents 82594310 ->
PathController::Update 8246FA30), plus a small per-tick pull of the board toward the recorded line. The port's leader was a
replay of the recorded line with a graph-driven pose; that is the cause of most "his tricks look off" reports.

Sources (session notes): rust-ai-controller-spec.md (the Skate 2 Rust port's PathController, read as a porting spec),
tu3-ai-path-physics.md (TU3: UpdateAIPathFollowing 82C05EC0, BlendToPath 8246DB50 / GeneratePhysicsInput 8246DE38 /
AddTrajectory 8246DA18, AIPathIsUseable 82D67B50 / LaunchAIPath 82D67A00, the physics_ai and ai_skater default records of
db.big), physical-skater-survey.md (what the port's player skater is made of), rust-challenge-reading-report.md.

* `tools/deck_viewer/physical_leader.hpp` (`Leader`, built by main.cpp after the player's graph; on by default,
  `SKATE3_PHYSICAL_LEADER=0` keeps the replay leader): a second DeckLab (board only: no SkaterAssembly, no DMO pool) on the
  shared collision world, a second GraphSkater whose pad intents are replaced by the controller's
  (`GraphSkater::set_intent_override`, `pose_sqt`), SkeletonRootFrames (82BE0318) for the body on the simulated board, the
  board animation blend for the air. The living world talks to it through `lw::PhysicalLeaderIo` (`System::set_physical_leader`,
  `physical_update`): the slot shows its pose on its root and its simulated deck (`AiSlot::physical_deck`; the feet are planted
  on it as before) and keeps the route link / seconds the mission code reads.
* Controller (RECOVERED structure, Rust spec sections 1-4; TU3 values): the spatial projection of the deck onto the line (the
  approximated point), the predicted point one frame ahead at the rubber-banded speed, look-aheads 2 / 30 / 45 frames; join
  inside the width or 0.5 m, leave outside the width and over 1.0 m; deviation = the mean of the angle to the line's heading and
  to the 45-frame point (the latter alone over 1.0 m, hard-coded in TU3); Turn = BodySpin = KickTurn = -sign(dev) min(1, |dev| /
  18 deg); push (Right / LeftPush + NewPush + Pushing) below 0.95 of the desired speed (0.3 near a trick, x 0.3 downhill), brake
  above 3.3x, both inside 40 deg; OffPathMinimumSpeed 4 m/s past 2 m; AnticMag / AnticAngle the whole impending window of a pop;
  Crouch from node flag 2; the pop as one tick of Trick + gesture + GestureSpeed + TrickHeight + DontMirrorTrick; grabs and slides
  held to EndTrick; reverts as one tick; Manual +-0.5 held, early in the air with BoardAdjust; 30 settle ticks at the start
  (no intents, no pull).
* The line pull (UpdateAIPathFollowing 82C05EC0, RECOVERED values): velocity every grounded joined tick (blend 0.5, cap
  0.2 m/s) unless off the path (not comfortable and over 0.4 m); position (blend 1.0, cap 0.02 m) and heading (blend 0.5, cap
  2 deg) only outside 0.6 of the width; none in the air. HOST: applied before the tick's solve (retail: after the ground solve),
  horizontal only, the heading turned about world up.
* HOST stand-ins (marked in the code): the pop is the viewer's --host-air-owner path (PrepareJump opens the takeoff, `jump`
  launches through 82D93618, landing on wheel contact), the launch velocity then set to the line's recorded one and the pop
  started 13 ticks before the recording's first airborne node (TU3's selector takes the recorded trajectory: AIPathIsUseable
  within |error|^2 < 5.04, speed ratio 1/3..3); the ground uses the graph's truck targets and push velocity (not yet the game's
  ground riding owner, so the board does not tip in a manual); grinds publish state 400 with the grind's name and a rail-heading
  reckoning call to the graph while the board is carried along the recorded rail (not retail's grind physics); no wipeouts,
  no off-board walking yet.

Checked (hidden runs, ftl_univ_03, leader cam): phys2: the whole route, 13 pops all landed, the challenge Owned It; phys3:
BS_SALAD, BS_NOSESLIDE, FS_50_50 grinds (upright 50-50 on the grass ledge by the Cove), the nose manual started; phys4:
the whole route with every grind (incl. the BS 5-0 / 50-50 / 5-0 at the end), Owned It; phys6: the nose manual held from the
landing (BLEND_ADJUST_NOSE in the air -> B_NOSE_MANUAL RollingForwards), the early Manual now held to the manual node. The
path width is width_left byte 37 | width_right byte 38 (challenge_ai_lines.hpp read only the left byte), the side the deck is
on and the narrowest of the next four nodes decide the comfortable zone (path_controller.rs calculate_path_width_ratio).
OPEN: the game's ground riding owner (manual pitch, propulsion, carving), retail grind physics, wipeouts and their respawn
(FindSafeNodeIndex(current + 2), 8 settle ticks, 0.5 x node velocity), off-board stretches, the riders and ambient skaters
(still replays).
* 2026-11-18: the GAME's ground riding owner on the leader's board (PhysicsGround Update 82D37C88: ground_riding.hpp
  update_after_steering with the player's settings, ground enter / exit, the ProcessInput subset it reads: flags 2468 / 2472 /
  2476 / 2488, wheel-contact bits, the ground timers, the effective animation Z) instead of the graph's push velocity; the board
  force queue is cleared every tick (GeneralUpdate 82C02360; it was never cleared). HOST: no wall-ride record, collision
  response, hang-ups or wipeout requests. Runs ground1..3: the route Owned It, 4 line leaves (was 7), the nose manual tips the
  board (manual target -13..-14 deg, measured -15 deg against the reckoning ground; -32 deg world pitch down the plaza bank) and
  holds 5.2..6.2 m/s like the recording.
* 2026-11-18: the GAME's grind owner on the leader (physical_leader.hpp select_state / grind_update; main.cpp attach_grinds
  after the player's ViewerGrind): his own ViewerGrind on the map's static rails and his own TrajectoryWorld, GrindManager
  PreUpdate 82D8A828 / PostUpdate 82D8AB08, PostInput 82DB5588 (run_post_input: the jump edge filter and latches),
  CalcSuggestedState 82D8ADE8 (state_selector.hpp) choosing grind states 400..405 / Nonspecific 701 from the manager's
  investigation, the grind Enter / Exit / Update (common 82D3F4E8, Nonspecific 82D42DF0) with the lab adapters, Fill 82D40EA0,
  the chromosome 82DEE508 / contact conditioner 82DF0640 and the Grinds PhysOut to his graph, Grinds 318 / 322 -> 2468 bits 9 / 8.
  Grind nodes no longer force a grind (Rust PC: "grind entry is physics"); the recorded grind name only shows in the log.
  HOST: (1) no trajectory selector / KnownAir for the leader: a pop is aimed (LaunchAIPath / AIPathIsUseable stand-in, take-off
  within 2.245 m of the recorded one) at the recorded flight's end (first non-airborne node or grind start) in the recorded
  flight time and the deck is kept on that ballistic path until then (the animated board's hook otherwise lifted it ~0.6 m
  over the first ledge); the same for a grind pop once the state leaves for the air; (2) a pop crossed while airborne waits
  until 8 ticks on a rail / 3 on the ground (dropped after 0.6 s); (3) ground <-> air changes stay the leader's own (only the
  grind / 701 results of the selector are taken); (4) no wipeout owner (requests logged), no foot volumes, no placed park rails.
  Runs grind1..5 (ftl_univ_03): BS_SALAD -> FS 5-0 15 ticks then the ollie out (recording: 15), FS_50_50 on the Cove ledge
  50 ticks then the kickflip out (recording: 50), the closing BS 5-0 / 50-50 / 5-0 run by the grind owner itself; Owned It,
  3 line leaves. Missed: BS_NOSESLIDE (the board comes in straight: a slide needs the air spin across the ledge that retail's
  KnownAir grind targeting / the trick's intent tuples give; the manager then offers a nosegrind for 3 ticks).
* 2026-11-18: wipeouts and respawn on the leader (PathController, RECOVERED in the session notes tu3-ai-path-physics.md 5):
  WipeoutBegin 8246EE30 (the follow challenge's 3.0 s + the frames to the respawn node, clamped [1.5, 7.9]), UpdateWipingOut
  8246EA90, FindRespawnNode 8246ED68 (current node + 2 -> Path::FindSafeNodeIndex, ported from the Skate 2 port's path.rs),
  TeleportToNode 8246E558 (+ FullReset, settle 8, the node velocity x 0.5 at settle 1 when within 5 cm), the stuck counters
  (update_approximated_node: < 2.5 % of the expected advance; > 300 requests a wipeout, > 360 respawns; 150 before the path start;
  none at the route's end). Triggers: stuck, the grind owner's wipeout requests, SKATE3_LEADER_BAIL_AT=<tick> (test). The graph
  runs its wipeout phase with PhysOut state 300 (B_WIPEOUT_FLAIL_GESTURES) and gets one Teleporting 702 tick after the teleport
  (TELEPORT tree -> riding; without it the graph stayed in the flail tree and he never rode off). HOST until the ragdoll (next): no
  physical body, the body stays at the bail point while the board goes free; no physics bail rules (wo::check_*) yet.
  Runs wipe1..3: forced bail at 1500 -> respawn 2 nodes ahead after 3.7 s, rides on, Owned It; unforced run unchanged.
* 2026-11-18: the leader's PHYSICAL BODY and RAGDOLL bails (physical_leader.hpp attach_body / place_skater / wiping_tick /
  wipeout_post_physics / ragdoll_pose; main.cpp calls attach_body under --physical-skater with the player's skater-rig /
  skater-parents files; the session notes' ragdoll-wiring-map.md maps the player's wiring):
  - his own SkaterAssembly on his board lab (main.cpp lab.attach_skater: normal self-collision table), driven toward his graph's
    pose every riding tick (place_skater / target_clip_skater: carrier, animation world pose, fractional-weight COM, targets);
    the teleport / start places it with the deck (drop_at) and snaps it onto that tick's animation (reset_skater_to_animation);
  - the player's wipeout owner (wipeout_owner.hpp: StockSettings, verify_normal_limits) with its Processed filled from his tick,
    the post-physics BoardGround / SkeletonCollision feedback (observe_contacts), observations and the state's checks (Ground
    82D8F9E0, GroundAnimation 82D8F918, PhysicsAir 82D90358, grind Post 82D43098), the IsWipeout / IsRunout publication to his
    graph, the Wipeout attribute -> Processed2468 bit 18 -> WipeoutGround (Enter 82D3B5E8, Update 82D3B9C8 = wpo::advance, the
    ragdoll; Fill 82D3EEE8; the recovery's State69 ends the AI wipeout early); the teleport restores the normal body
    (restore_normal, requests reset / teleport);
  - drawing: while ragdolling his pose's 24 mapped bones come from the physical parts in animation space (the player's render pose
    82DB95E8: part x inverse physics frame, mapped locals against the nearest physical ancestor), foot planting off.
  HOST: no foot IK (mapped parts drive directly, as --host-foot-ik), no board offset owner, Processed496 = the deck position, no
  KnownAir checks (he has no KnownAir), no random AI landing bails (profile odds not recovered).
  Runs body1, rag1..4, cam2: with the body the route still rides (3 grind spots, Owned It, 3 line leaves); the bail rules raise
  nothing on the whole route once the body starts on the animation (rag1 found the start bail: pose error 240 before that snap);
  a forced bail ragdolls (group 6, B_WIPEOUT_FLAIL -> BRACE, head from 65.6 to 63.9 m below the hips, lying still), respawns
  after 3.6 s and the route ends Owned It; cam2 (fixed camera) shows the ragdoll falling with the arms up.
* 2026-11-18: the player's FOOT IK on the leader's body (main.cpp foot_ik_drive_words / foot_ik_post_physics / the skeleton line
  tests: fik::FootIk on his graph's skeleton, the drive frames from FootIk::update with Skeleton12496 = the deck on the ground /
  the hooked board target in the air, the two foot line tests started from the physical toes and ended before the solve
  (fat_line_query), PostWipeoutCheck's IK passes writing the parts / record, the next graph tick's FootIkObservation), and his
  render pose now always comes from the physical parts (the player's render pose 82DB95E8; the npc_feet planting is off for him).
  Runs fik1 (route Owned It, 3 grind spots, no bail requests, 3 line leaves), cam3 (fixed camera at the Cove ledge: the pop onto
  the ledge with the board under the feet, the 50-50, rolling away).
* 2026-11-18: air turning on the leader (TurnInAir 82471188: the root's Z against the recorded skater orientation two frames ahead,
  AirTurnDeadZone 2 deg, AirFullTurn 10 deg, Turn = BodySpin = KickTurn; HOST: relative to the take-off, from the launch on). Runs
  spin1..3: the root follows the recorded turn within a few degrees on most airs; three airs (the first kickflip, the ollie out of the
  salad, the ollie at tick ~3240) still end 70..90 deg off the recording (cause open: not the air turn, which starts after the launch);
  the noseslide spot now gives a 50-tick FS willy grind (still no slide); closing ledge FS instead of BS. Owned It.
  --mission-leader-chase (HOST capture camera, main.cpp): a trailing camera on the follow leader; with --record and a neutral
  --script-input it records his run (scratchpad run_video.ps1 / encode_video.py; video1: the whole challenge, Owned It).
* 2026-11-18: the leader's AIR ROTATIONS (user: "look into why your rotations are off"). SKATE3_LEADER_AIR_TRACE=1 (per-tick root /
  deck / recorded skater and board yaw, Turn / BodySpin, Processed2640, the air spin speed; and the airborne nodes at the start).
  Findings: (1) the recording itself spins: the first kickflip's nodes 10..18 turn the recorded skater 360 deg upright (34 -> 132 ->
  -166 -> -48 -> 12 deg), the ollie out of the salad -107 deg, the ollie at ~3240 -53 deg (the recorded player's spins, not the AI's);
  (2) TurnInAir chased that turn, but in PhysicsAir the BodySpin attribute becomes the auto-spin target clamped to +-2 rad/s
  (air_reckoning.hpp body_spin update_air), so he turned 70..90 deg and landed that far off; (3) retail's AI flies its pop in KnownAir
  on the AI path's trajectory (LaunchAIPath), where calculate_body_spin_speed ignores the BodySpin input unless Processed2472 bit 28
  (never set) and otherwise auto-spins the heading to the trajectory's landing travel direction. Fix: the aimed flights now give the
  graph KnownAir's Reckoning call (enter_known_air / known_air_reckoning: contact time = the flight time, landing normal up (HOST),
  landing heading = the flight's horizontal velocity at contact, ka::calculate_body_spin_speed, alignment 1 / max(frames - 5, 2)), and
  TurnOnGround now also runs through the pop's wind-up (the board is still on the ground). Runs rot1..6: the root holds within ~5 deg of
  its take-off heading through every air (was 70..90 deg off on three), Owned It. OPEN: the noseslide ledge now ends in an air body
  contact bail (request 0) because the board is not turned across the ledge: retail's KnownAir grind lock (TRAJECTORY_ENTERS_GRIND) starts
  GrindAirAdjust 82D34FE8, which needs the trajectory selector's LaunchAIPath (not ported) and its grind acquisition; the Cove ledge comes
  out BS 50-50 and the closing ledge FS (recording: FS / BS).
* 2026-11-20 (user: "figure out why redas bailing / when reda bails he should respawn there ... and will fail u / sometimes in a
  challenge it spawns me in switch"; the user's playtest last_run.log, 903107):
  - The fail: Reda's body bump bailed the PLAYER (living-world HOST bump rule, closing 3.4 m/s >= 2.5) and while the player was in
    WipeoutGround "the player" for the challenge code was the board, which the bump had thrown 999 m: the retail graph's distance
    failure (Shingo >= 50 m) fired at once. Fix (main.cpp player_at): the skeleton root also in WipeoutGround / Teleporting
    (path_relative_position, Actor 110). Run take1: 18 player wipeouts during the follow, the distance never over 42 m, no failure.
    Test switch SKATE3_PLAYER_TAKEDOWN_AT=<tick> (the bump's takedown on the player, once a challenge runs).
  - Reda's own bail (the noseslide ledge, air body contact request 0): CalculateRequiredBoardAdjustForLanding 0x824be6f8 (at take-off,
    the landing node's board vs skater heading folded to +-90 deg; over 18 deg BoardAdjustAngle +-pi/2, Mag |d| x 2/pi), the grind lock
    for flights whose path leads to a grind (DoesNextTrajectoryLeadToGrind 0x824c1090 port; the flight's world query 82E099A0 and the
    grind evaluator's acquisition -> GrindAirAdjust 82D34FE8 started, activated at the apex / FramesForGrindAirAssist, its board
    offset applied to drive frame 0). Run fix23: BS_NOSESLIDE on the noseslide ledge (the recording's trick), no bails, Owned It.
  - His respawn: the route position is held while he wipes out (the projection had advanced him onto the next link, so node 35 of
    the WRONG link put him ~55 m ahead: the distance failure) and FindRespawnNode's link is the one he bailed on; the skeleton root
    starts at the placed deck (an identity root drew him at the world origin for the teleport tick: ~390 m, the failure again).
  - Switch spawns: the on-board accept teleported with leading foot 1 (= regular, switch for a goofy skater); both accept teleports now
    use natural_checkpoint_stance() (1 regular, 0 goofy), as the map's Location teleport (the profile stance).

## 45. Cutscene boards and props (2026-11-20; user: "shingo is missing his board bro in the cutscenes ... your missing a decent amount of assets")

RECOVERED (TU3, session notes `nis-props-report.md`): a cutscene has no prop or board attach code and no per-scene set-piece list.
`SceneBinDirectory::AddLoaders` 0x82823EA8 loads one character + one clip per cast entry; `SceneCharacterLoader::Load` 0x82824610
maps the category (`Character::gCategoryMapping`: marquee / livingworld / vehicle; `dynamic` loads nothing) to the recipe
`data/content/recipe/<category>/<schema>` (`Character::GetRecipeFileName` 0x82C21F40), and `CreateCharacterRenderable` 0x8282D1F0
builds every recipe component (body, SkateBoard, Accessory / WristItem / Hat) skinned BY NAME to the clip file's hierarchy
(`RemapBones(..., "Hips")`). So a cast member's board follows the clip's SKATEBOARD_ROOT, the `_prop` recipes' camera is their own
Accessory part on the clip's PROP bones, and a `livingworld` entry (pedestrian or `zprop_*`) is its livingworld.big recipe posed by
its clip. No hide code was found: the board is always drawn (INFERRED from its absence).

Census of the story scenes (scene_000.bin; `current_player` counted as placed), before -> after:
| scene | cast | placed before | after | boards after |
|---|---|---|---|---|
| 02_Reda_Passes_Baton | 9 | 5 (Reda, Shingo, ai_skater_03/04, player; 4 pedestrians missing) | 9 | 4 + the player's |
| 03_Reda_Leaves_Shingo | 3 | 3 | 3 | 2 + the player's |
| 04_Meet_Photographers | 8 | 4 (zprop dumpster / garbage can / picnic table / rail missing) | 8 | 3 + the player's |
| 06_Coach_Frank_Intro | 2 | 0 (the cast was never loaded: camera only) | 2 | 2 |
Boards before: only the player's. The `_prop` cameras were already drawn (parts of the marquee build).

In the game (`main.cpp` cutscene cast): each marquee cast member's own recipe board (`<recipe>.board.s3skater`, built with him from
marquee.big) is a model instance posed rigidly on the clip's SKATEBOARD_ROOT (HOST simplification of the by-name skinning: the
wheel bones are not driven), the living world's way of carrying an AI skater's board; pedestrians take the living world's
pedestrian bundles (still the converted `private/livingworld/peds`, RETAIL_DIRECT list), each cast entry its own instance; a
`zprop_*` is built at run time from livingworld.big (`build_marquee_skater(..., "livingworld")`, cached with the marquee builds in private/cas/marquee;
the rail and garbage can have no translated `livingworld_stamp_defaultPS`: approximate shading from their diffuse); the Skate
School map loads 06_Coach_Frank_Intro's cast. Checks: hidden runs `nisprops02/03/04/06` (`--play-movie nis:<scene>`), boards traced
with `SKATE3_NIS_BOARD_TRACE=1` (every board within ~1 m of its rider's hips; Reda's lies on the ground beside him in 02, one leans
on the bench in 03). Not done: the scenes the story never plays (01_Reda_Welcome, 07_*, 08_*, Dwnnt_Hotel_*, Memorial_*,
00_JumpTheShark_*), vehicles.

## 46. The photo result as retail plays it (2026-11-21; the user's clips our.mp4 / retail animation.mp4 of First Thrasher Photo)

* Objective card on a Retry: objectives_shared make_objectives (bcdc99d4) stores the completion type and 8090c369 binds the
  Owned group 1 when it is Abandoned, else the Killed group 1 (RECOVERED, session notes hud-objective-killit-report.md); one
  group per attempt, never both. The port re-picks it in MissionHost::graph_retry: after this session's Owned / Killed
  result the Retry lists the Kill It rows (the graph records the career result only at Continue).
* OWNED / KILLED stamp: the movie was right, the host hid it after 186 / 198 PRESENTED FRAMES (3.1 / 3.3 s only at 60 fps; about
  0.5 s at the game's real rate). HUD display timers now run on seconds (hud_clock), also the central messages and Party Play's.
* The photo scene (photo-viewfinder-report.md; all RECOVERED unless marked):
  * RunReplayNIS 0x8285EC08 BeginTransition(6) -> presentation 0x82795428 BLOOM_TO_WHITE: 1 s up over the game, 1 s down while the
    scene plays. Port: a white quad (HOST for the bloom ramp) on every replay scene.
  * Each PhotoShot key of the scene's FREEZE channel (the track's photo_marks; photo_generic_mid: 8 at 1.338 .. 3.675 s) runs
    ICEUserChannelFreeze::FireEvent 0x8267F168: the scene stands FREEZE_TIME 10 frames (INFERRED 1/3 s), sub_8267F778 installs the
    photo grade (saturate -1, contrast 2.0, midpoint 0.4; the brightness block 1.0 / 0.2 read as neutral, INFERRED: +0.2 burnt the
    picture white), kept to the picker, and cMsgNISFEEvent shows hudComponents/phototreatment (screen 39): SetState(1) =
    FE_SOUND_PHOTO_FLYTHROUGH + the `snapshot` flash (focus rectangle, corner brackets, focus circle; ~0.31 s).
  * The round dark lens edge is every scene's (section 20): it lasts through the held frame under the picker; off for the magazine page's capture
    frame (HOST).
* Open: retail's two short colour wide shots between the B&W shots and the picker (not resolved in the trace); the picker's
  darkened left / right thirds.

## 47. The user's list of 2026-11-25 (session notes: marker-on-spawn-report.md, menu-tutorial-tsm-report.md, diy-park-report.md)

* Session marker at the challenge start (RECOVERED): AI.RepositionAI 0x8284A950's 4th argument repositionMarker ->
  cChallengeTeleportManager::TeleportPlayer 0x82D54C90 -> TeleportPlayerNow 0x82D550A8 posts cMsgSetSessionMarker after the move;
  PlayerUI::ReceiveSetSessionMarkerMsg 0x82899E08 sets it forced, on board. objectives_shared make_objectives passes true. Port:
  ChallengeBridge::take_marker_spawn, once he stands there -> marker_step places it 3 marker steps later.
* Map tutorial (RECOVERED): photo_univ_05 (First Thrasher Photo) -> Events type 68 ShowMapTutorial -> FE state 71 -> screen 99
  tutorial_videos/map_tutorial (no input, ~1395 frames, ends at ScreenManager.OutroComplete; Progression.TriggerMapTutorialSpeech
  825B0F50 = Reda's line 8536 of nis.big). Port: "mapt:" in the story queue, PauseMenuHost::start_map_tutorial over the FE blur (dark), the game held.
* Second skater (RECOVERED): photo_univ_02's payout fires milestone_01_complete -> milestone_1: UnlockTeammate, the New Teammate
  screen, ActivateChallenge(photo_anyw_11) + SetAutoSignUp(photo_anyw_11) (Billboard Photo 1, an Anywhere team challenge) and a
  type 8 teleport. After the teleport its poster comes up there (section 58; until 2026-12-27 it was started without asking, which only the
  Challenge Map does). The New Teammate rows: section 48.
* DIY Skate Park (film_skpk_univ_01; RECOVERED director commands, init 82F905D0): 55 / 56 / 57 Clear / AddAll /
  RemoveObjectDropperInputFilter on E+536 (bits fe.md 6.2), 53 / 54 Show / HideObjectDropperUI, 60 / 61 Disable / Enable, 69
  HideObjectDropperCursor; entering the dropper in a challenge sets E+536 = -1. Port: MissionHost keeps them, ParkEditModel::
  input_filter gates dropper_tu3_input per mode / key, and hand_locks (825C9580 -> G+6000) the cursor, turning and LT's free turning; Start asks Restart / Quit (66);
  SetCatalogFilter rebuilds the open catalogue (one row: the ramp); the challenge graph ticks inside the dropper; a hint starts
  its presentation once while it stays true (INFERRED edge); the challenge's ribbons stay under the editor's marker ribbons.

## 48. New Teammate rows and the DIY target (2026-11-25; teammate-rows-report.md, isinvolume-report.md)

* New Teammate (FE 66) rows, reported by the movie through Game.OnMenuSelect: 0 ID_CREATE_CUSTOM_TEAMMATE, 1
  ID_PRESET_LISTING_TITLE, 2 ID_COMMON_CONTINUE (RECOVERED OnMenuSelect 0x8264FB90).
  * Preset Skaters: FE 68 ImportSkater (TeamSkater_Selection/import_skater) in mode 1: the Presets group (header + ID_TEAMMATE_PRESET_01..10);
    A asks popup 293 (No is marked, B does nothing), Yes installs data/cacrecipes/SavedRecipe<row-1>.bin in CAC slot t; then, or with B in
    the list, the New Teammate page is back with no second name prompt.
  * THE TEAMMATE'S PHOTO (RECOVERED 82650170, 8264F750, the photo service 82652C38 / 82652DA8 / 82652EB8): the page shows it. When the save has none,
    also after a preset was chosen, the page loads the skater and has `team_profile`, `team_banner` and `cas_profile` taken one after the other,
    its wheel turning; a new name typed for Continue has them taken again (the banner carries the name). HOST (2026-12-28): the character-creator
    set takes the first two before the page opens, the screen black with the wheel as for Import Skater; a new name goes over the photo that was kept.
    A new career's preset player gets theirs the same way, before Coach Frank's film; their names are laid over it when the answers are written.
  * Customize Teammate: CasSession::cac_slot / switch_slot(t) (FrontEndState_CaC +6004 = slot, mode 0); the character-creator set
    shows the teammate's record; Finish takes the photo team_profile_0<t> (825372F8, member = CAS +24084), writes slot t (no record.txt mirror,
    no CAS statistics) and the New Teammate page is back, the name kept (it pops to state 66).
  * Continue (0x8264FCF8): ++dword_83025EC8; the next new teammate's page while there are more (t = the active members + that count - the
    tracker's), else the story goes on. (Until 2026-12-24 the port showed one page for all of them and none after Customize.)
  * The page's picture is GetTeamData's entry 3 + t (movie state 10, which also ends its loading wheel), its logo the team's.
  * A player who never saved a skater has none in slot 0: after a teammate's turn in Create-A-Skater the session takes up the
    skater it had read for the player again (CasSession::started_with), else the next Edit Skater would have written into the teammate's slot.
* Terrain.IsInVolume (adapter 0x8255D768, RECOVERED): the piece's local AABB as an oriented box by its matrix, in when its world
  centre is inside or it overlaps the volume (Volume::overlaps_box, 15-axis SAT). ObjectDropper.Is*SimilarToSelectedItem: dot > 0.999
  on rows 0 / 1, |dy| < 0.15, distance under arg 3 (default 0.1). With these the DIY ramp (lowered with Elevate onto the outlined pad)
  passes hint 5 and places.


## 49. Where a challenge puts everyone, and the fade around it (2026-12-22, story audit)

RECOVERED unless marked; the slot rule also from a recording of the real game (photo_univ_05: the player stands 0.44 m from slot 0 and
4.02 m from the locator itself).

* **A place's position slots.** `cLocationManager::GetSpawnLocation(name, index)` 82910DC0 / 82910EB0 answers every place a skater is
  put at. A locator record has slots (count +96, pointer +100, 112 bytes each, matrix first). `index` in range: that slot, as it is.
  Out of range: slot 0 with -5 m x index along the world's Z. No slots: the locator itself, likewise. An unknown name: the origin.
  The local player's id is 0, so **the player always stands on slot 0**; AI skater n on slot n. That holds for the challenge starts,
  the district's own locators ("Go there", the Location rows, walk-in teleports, the story's teleports) and the session marker. 268 of
  the 1023 global locators have a slot 0 away from their centre: 2-4 m in front of the sign-up character, turned to him.
  `Catalog::place` is that function; `GetLocationPosition` 82911008 (`AI.SkaterDistanceFromLocation`) is the locator's own position.
* This replaces the November rule for photo and film challenges (the locator's centre with slot 0's heading, FTL_SIGNUP_MANIFESTO.md
  8.1): Get Your Trick On and This Is How We Do It start 3 m further back, facing the same way. 53 other challenges started 0.6 to
  135 m from their place (photo_indu_02 135 m, ots_indu_04 68 m, photo_indu_01 .. 06 36-63 m, race_indu_02 21 m).
* **The move.** `AI.RepositionAI(id, location, position = id, repositionMarker = false, time = 1.0, makeLocal, offboard)` 8284A950 ->
  `cChallengeTeleportManager::TeleportPlayer` 82D54C90. With a time, or while a transition runs, the request waits in line: FadeOut over
  half the time -> everyone in line is moved -> 30 ticks of black -> FadeIn over half the time -> cMsgTeleportTransitionFinished, once.
  With time 0 and no transition: at once, and NO transition message. cMsgSkaterTeleportComplete {PlayerID} follows each move (INFERRED
  sender: the simulation). Any FadeOut that ends while a transition runs moves the line, also the graph's own. The place becomes the
  session marker when asked for, after the move. `AI.ClearTeleports` 82D55E88 drops the line and ends the transition.
* **The sign-up's own move.** Signing up calls `OnChallengeSelect` 82D55BF0: the same move to `MapStartLocation`, else `Location`, on the
  board and with 1 s. Not for ChallengeType 9 (Own the Spot), 35, 37 and 39 (anywhere photos and films) and 52 (Own the Lot, which has no
  graph of its own). In TU3 that is the D-pad up, before the poster (section 58); the port does it at the accept (HOST), where the graph's
  first `AI.RepositionAI` joins it.
* **The effects manager** (82D5BB80, 60 Hz; OOB 0, FadeIn 1, FadeOut 2, FadeOutFadeIn 3): cMsgEffectFinished {Effect} when a FadeOut
  reaches black (it then stays black) and six ticks after the others end. A FadeIn clears a black FadeOut; a FadeOut asked for while the
  screen is black reports at once. The end of the main challenge clears it.
* **What a fade covers.** Its value goes with the tick's recorded data (859AECE8 -> VDManager 827A9CA0 -> VDWriter 827AAF10 -> VDReader
  827AB790) to `PostFX::VisualFX_Animation` 827F6150, which blends the picture's colour matrices to black: under the HUD, the menus and the
  cutscenes' own transitions. While a cutscene plays, `PostFX::SetParameters` 827F3D20 writes the take's colours over them, so a scene is seen
  although the graph holds the black (every contest's `cleanup_round` fades out, the next round's scene follows, the FadeIn comes after it).
* **What it switches off.** `StartEffect` 82D5BEB0 of any effect but OOB hides the whole HUD (HUDManager2 +24, bit 8) and sets
  StateManagerFrontEnd +130, the byte of `Pause.DisablePauseMenuAndBackpack`: no Start, no Back (825EB998), no quick menu (825EBFF8). The
  effect's end (82D5BFB0) clears both, whoever set the byte. `1up/setup_code` switches the pause menu off and nothing in that graph
  switches it on: the end of `setup_run`'s FadeIn does.
* **The front end's black is over everything, with the loading wheel in it** (2026-12-26). The fader (FrontEndManager +304) has a mask of reasons for black
  at +20 (0 a front-end page, 1 a challenge, 3 a scene holds it, 5 `Progression.HideScreen`) and moves 0.04 per game frame (825E69A0): 0.83 s each way on
  a console at 30 frames. Above 0.9 `EnableLoadingTag(true, 256)` 825DF470 turns the wheel, but not under the save icon. It covers the HUD and the sign-up
  poster (seen in a recording of the original: ftl_univ_03, 2.7 s of black).
  * It opens at every accept (82561C88, for every challenge). The poster is dark by then: A there fades to black first and only then accepts (825ED410,
    825EE188), and the map goes black before it starts a challenge (82649710). A Retry on an end page is black at once (825F1A08); the pause menu's
    Restart only in a lesson (`tutorials/restarted`, `Challenge.OpenLoadingScreen` 82840578).
  * The graph ends it when everything is in place: `Challenge.CloseLoadingScreen` 82840460, in films, photos and follow challenges when the player's move is over
    (`countdown`), in lessons likewise (`challenge_running`), in a contest when the round's announcement is over (`setup_round`), in a race in `setup_heat`,
    in a 1-Up under its own fade (`setup_run`), in a lot's game and a Hall of Meat at the countdown, in an Own the Spot after a few ticks.
  * A scene in between is seen: it takes the fader over (8285F9B0) and gives it back, black again, when its own last second begins (8285FCD0).
  * Port: `ChallengeBridge::{loading_fade, dark}`, `MissionHost::{poster_fades, poster_accepted}`, `PauseMenuHost::set_challenge_effects`. HOST: the map and a world load
    are black at once; D-pad up at a sign opens the poster without the fade it has there (section 58).
* Port: `Managers::{teleport, start_effect, update_screen, fade}`; the bridge resolves the places (`place`, `place_ai`), the main loop
  moves the player (`take_player_move`, `place_player`) and says when he stands there (`player_arrived`). HOST: the black lasts until he
  does. The leader and the riders go where the graph puts them and start with its `AI.StartPath`. Restart and Retry move nobody
  themselves any more: the graph does, in the dark (`MissionHost::restarted`, `graph_retry`).
* Until this the player stood at the challenge's sign-up in every contest round, 1-Up and S.K.A.T.E. turn (up to 633 m from the round's own
  start), and each of those moves reset the attempt.
* A restarted anywhere film or photo goes back to the session marker (`Teleport.TeleportLocalPlayerToSessionMarker` 82D5CA98).
* **The sign-up zone** is a cube about the LOCATOR'S OWN position (`GenerateLocationActivityBBox` 82BD2858; half extent = field
  8022BA64CB8E431D: 3 m by default, tutorials 4, teleports 3.5, Own the Spot 10). `PerformBBoxTests` 82D53B38 meets it with the skater's
  box (`GenerateTesterBBox` 82DD7F68: his position -/+ 0.29 m in x and z, 1.74 m tall), not with a point. Slot 0 is often just outside:
  of 420 challenges with a place, 129 "Go there" arrivals stand in front of the character and the player walks up to him, as in retail;
  23 more are inside for the body and were outside for the port's point.

## 50. What comes after a completion, and in which order (2026-12-22, story audit)

RECOVERED (827CF570, the progression manager's update; 827CD298, the end of the reward screens; 827C5B68 / 827CFC58, the deferred groups):

1. The completion's progression graphs run, one after the other. Nothing else happens while one runs or waits (a yes / no question, a
   Skate 101 note). What a graph gives to `Events.ExecuteEvents*` plays at once. In the whole career that is only the unveiling of the
   five billboards (`photo_anyw_01 / 11 / 21 / 31 / 41`: a teleport, then the cutscene `billboard_N`).
2. The reward screens: the overlay (FE state 64), the milestone pages (65), a new teammate (66). The three movies read their numbers and texts
   while they are built, and TU3's screen manager loads a movie at every opening; the port kept the first one until 2026-12-25, so every
   later page of the same scene showed the first challenge's rewards again.
3. What the graphs gave to `Events.DeferEvents`, one group after the other: every other story cutscene, movie and teleport.
4. The auto sign-up (`SignUp.SetAutoSignUp`), and the autosave. The screen goes black before it (827CFC58, the end of the hold the reward screens had on the
   game: with a waiting sign-up it asks the fader for black, reason 5; the game runs on meanwhile), and the poster comes up out of the black.

What is deferred without a completion (a graph that runs at load) waits for the next one.

* **Board sales count from the first Thrasher photo on** (`coremenu.GetProgressionData` 825B73D8 with 827CD728 / 827CD8D0 / 827CD9A0): the milestone
  is -2 before `film_skpk_univ_01` and -1 before `photo_univ_05` is done, then the number of `milestone_actions` that fired, but for those whose
  page (65) is still to come; with it go how many there are, what the last and the next one take (nothing after the last) and the sales.
  The pause menu's panel shows the game's logo below 0, "Board Sales Goal n/6" with its bar up to 5 and the mogul's page after the sixth;
  the overlay (64) has no board sales part below 0. Port: `Progression::milestone_progress`. The port never gave the panel its numbers (it
  always showed the logo) and drew an empty bar on the opening chain's overlays.
* Until this the port played step 3 before step 2.
* Port: `RetailCareer` keeps two lists (executed / deferred); `tail_pending`, `rewards_due`, `shown_rewards_done`. The main loop's tail takes
  one step per pass and holds the screen black between two steps. HOST: one second of black before it goes on after a world load.
* **"Yes" to leaving Skate School** (`tut_sksc_basic`, after the last basic lesson: 01, 02, 06, 03, 04) is `Teleport.TeleportLocalToWorld(location,
  world, true)` 82D5C948 plus `SignUp.SetAutoSignUp`, both of the record `Attrib.RefSpec(Attrib.ClassName.challenges, name)`: the first of
  the six opening challenges whose flag is false; with none left the start in University. The port had no `Attrib`: the script failed and
  its graph never ended, so no later unlock, reward scene or sign-up of the story ran again in that session.
* **The story's flags** are the one Lua table every progression graph gets as `globalvars` (save component 0x51B2EBB6, SAVE_CAREER.md 3.6).
  They are loaded before the first graph runs and saved when a graph changed them. A port save from before that has none: the ones a
  script reads are derived from the completed challenges.

## 51. The HUD group of a challenge (2026-12-22, story audit)

RECOVERED (82C0FDD0 FixupActiveComponents, 82C0F870 HUDManager2::Update, 828501E0 HUD2.ShowGroup):

* The active HUD groups are a list, the newest first, "main" the last. For each component the FIRST group that has it decides.
* A component starts hidden in its group (`HUD2.CreateGroup`). So one the challenge lists and never shows is HIDDEN, and one it does not
  list stays as "main" has it. This matters for the trick display (component 8): `hom_challenge` lists it and shows `false`, `race_shared`
  lists it and never shows it, so no trick names in a Hall of Meat or a race; `contest_shared`, the dominations, Own the Lot's own graph
  and the online kinds show it; `objectives_shared`, `tutorials`, `ownthespot`, `photo_skate2` and `1up` do not list it (main's stays);
  `skate` hides main's.
* `HUD2.ShowGroup(name, on)` sets every component of the group. Only `contest_shared/end_round` uses it: the HUD leaves for the results of
  a round, `setup_round` and `run_round` show it again.
* Every graph makes ONE group, so the port keeps one table of components (`ChallengeBridge::components_`).
* A bail's score (`hud2/homscoring`, component 13) belongs to the group the graph names with `SetHOMHudGroup` (8284FD30; `hom_challenge`
  names its own at `hudloaded` and takes the name back in `cleanup_challenge_specific`): a bail shows it there and hides that group's
  minimap. When it shows: PARTY_PLAY.md section 22.
* The whole HUD is off while one of HUDManager2's bits (+24) is set: 1 the front end, 4 a cutscene, 8 a challenge's fade, 0x10 / 0x20 loading, 0x40 the results
  (827CFBA8 / 827CFC58). The front end's bit goes with its state table (83026088, 24 bytes a state, +8): on in every page but the object dropper's and the park
  editor's (states 53, 54), and those switch it on themselves only without a running challenge (825C79E0). So a park lesson's goals and the minimap stay on
  screen while the player builds, and nothing of the HUD stands beside a sign-up poster (27), the rewards (64-66) or the map tutorial (71): no trick or
  stance name, no place name. The components' own updates run on below (82C0F870).
* The group filter (+796): only groups of that name are shown. The one user is the LB quick menu: open it sets "phonelist" (82668A40), a group with nothing
  else in it, closed "all" again (82668998, 82667EB8). So nothing else of the HUD is on screen beside it, in free roam too.

## 52. Replays: the highlight at a challenge's end, the photos, the `Replay` event (2026-12-22, story audit)

RECOVERED unless marked. A replay is a SCENE (a camera take, `RunReplayNIS` 8285EC08) over RECORDED frames, while the game stands.

**Which frames.** The recorder writes one frame per 60 Hz tick (DataSysMan 82726170: 5400 frames in 11,534,336 bytes);
`ChallengeReplay.GetLastFrameNumberWritten` is the newest. A graph remembers one at `sequencebegin` or at its start, and PINS the run when
a goal is done: `HighlightReel.AddHighlightUsingDefinition(group, definition, failure, last, base = last, releaseOldIfTooLong, skater,
before, after)` 82BCCEB0 keeps the frames [base - before x 60, last + after x 60]. The definition (144 bytes) has the seconds (+0 before, +4
after; the arguments win when they are above 0) and the scene for a success (+16) and a failure (+80). It returns -1 and pins nothing when
the start is not before `last` (82BCDAA8), with four pins already there (RequestPin 82DBF900), or when all pins together would take 0.6 of
the recorder's memory (PinFrames 82DBE360; the port counts frames, 3240 of 5400: INFERRED equal).

| graph | pinned | seconds before / after |
|---|---|---|
| objectives_shared, a goal with RequiresHighlight and AllowAutoHighlightTiming | from the sequence's start; Killed It keeps its own | 0.5 / 0.5, killed 2.5 / 0.5; photos 0.25 / 0.25, killed 2 / 0.25 |
| the same without auto timing | around the goal | the definition's |
| ownthespot | from the sequence's start | 2 / 0.25 |
| hom_challenge, dominations | from the bail's start to its end (or 3 s before it) | the definition's |
| contest_shared, 1-Ups | the player's best run of the round (the older pin goes) | the definition's |
| skate | around the letter | the definition's |

`PlayHighlightReel` 82BCDDE8 plays the pins in the order they were added, `PlayHighlightReelWithSpecifiedOrder` 82BCE3C8 (contests, S.K.A.T.E.,
turn-based games) the given ones in the given order. An empty reel is over at once. A skipped highlight ends the whole reel (82BCDFC0).
The event `Replay` (19) of a lesson's hint shows the last arg1 seconds by the scene arg2 (8257ACA0).

**How long.** A replay scene is as long as its frames, 1.5 s at least (Scene::Init 8282A8F8), and the camera take is stretched to that
(ConnectScene 826726A8, ICEManager::Update 828F4D10), so are a photo's flashes, which are parts of the take. The run is shown at its own
speed; behind the last frame it stands (SceneReplayTimeController 8282A318). Take 0 is played: no highlight has the random flag (+5).

**Where the camera stands.** `ICECameraMover::TransformToWorld` 828F36B0 takes the eye and the look EACH by its own SPACE: 1 the world, 2 an
avatar's position plus the offset, 3 the scene's frame (the definition's LocationOverride; without a direction it looks along +z), 0 the
avatar's frame. AVATAR 0 (the camera anchor 82674CE0) and 1 are the root of the skater's presentation, at his feet; 4 his hips; 6 the hips
turned by the photo picker. `Replay_Generic_*` and `Replay_Film_Generic_*`: the eye over the authored place, the look 0.9 m over his feet;
`highlight_generic_*`, `film_generic`: both around the hips; `photo_*`: from the photographer's place at the hips.

**Fades** (StopNIS 82820978). A replay comes in through white, 1 s up over the game and 1 s down while it plays; the next highlight starts
under the white the last one left; it goes out through white too, except a photo, which has no fade. Every other scene: black.
Replays can be skipped from the first frame, except photos (IsNISSkippable 82820068: only story, spot and pro intros ask for 2 s).

**The game stands** under every cutscene (`PauseMan` 826DB498 pushed by RunBasicNIS 8285E968 and RunReplayNIS). The port holds it under a
replay; under the other scenes it only pins the player and lets the rest run (visible as moving cars).

**Photos** (scene type 6). FREEZE_CMD 4 (PhotoShot): the scene stands 10 frames, the black-and-white grade, the flash. The picker then steps
through those eight. FREEZE_CMD 5 (PhotoShot_FixedFrame; `photo_generic_seq_*`: photo_dwtn_02, photo_dwtn_04, photo_artg_01): the same, with the
flash's second sound, only with the skater in the picture, and **a copy of him stays standing where he was** (UpdateFrameEnd 8267EDF8,
SceneCharacterManager::InstanceFrozenSkater 8282CEE8; 32 at most). `NIS.GetPhotoNISCount` counts only the 4s, so the picker of a sequence has
nothing to step through: Continue on the last picture with all eight. The picker's sticks: section 38.

**Billboard and ad photos** (`photo_anyw_*`). B in the quick menu puts a CAMERA down where the player stands (AnywherePhotoManager: position
+48 and forward +32 of his transform); the location indicator `anywhere_photo` marks it, nobody appears. `PlayHighlight` 82BCE0D8 then plays
`photo_anywhere_located` from there, whatever the definition says. `GetDistanceToPhotographer` 82568300 is -1 without a camera.

**What is heard.** RECOVERED: a replay plays the ride's own sounds again (IsInReplay keeps the mixer's Pause object off, 824E1D00; under every other scene of the paused game,
a win celebration too, the skater is silent). In a photo's scene they are 20 dB lower (NIS input 2). A film's sound as through its camera: while a scene of type 23 shows a replay
and the challenge's local `4C89D137B3D2944E` is set (all films and anywhere films but film_skpk_univ_01 and film_univ_09), SFXObj_Master (824D5868) sets the chain of the SFX Master
(828DDF78: clip, gain, low-pass, high-pass) to the record aud_general `film_replay`'s clip 0.08 (`B0178C76089D0448`) and gain 1.1 (`42481BE2E5DEA74A`), a high-pass that rises to 300 Hz
in two and a half seconds and a low-pass that stays at 25 kHz (its mixer outputs 10 and 9). Music and voices have masters of their own and stay clean. Port: the Replay Editor's
recording (`viewer/src/replay_sound.hpp`, REPLAY_EDITOR.md) runs along with the reel, `ReplayTreatment` does the rest; before this the reels were silent, and a loop that sounded when
the run ended went on under them and under the celebrations. HOST: the sounds are as loud as they were recorded, those of the menus among them; TU3 mixes them anew (in most challenges
with the weight of a x3 line, local `9DDC567540219ACC`). What lies more than two minutes back is silent.

**Port.** `Managers` keeps the pins (`play_reel`, `pinned_frames`), `ChallengeBridge` lines the scenes up with their frames (`Nis`), `ReplayRecorder::keep`
holds pinned samples back when the recording goes on past them, main.cpp plays the scene over them: skater, board, people and cars. Before
this the picture was the last seconds before the reel whatever was pinned, reels in a given order were over at once, the reel after a
Retry was stopped at its first frame (the graph's KillNIS for the end screen stayed pending), and the camera of the film, lot and Hall of
Meat replays looked past the skater (eye and look were both carried by the eye's space).
NOT ported: the definition's speed flag (+4, photo_indu_06). HOST: the copies of a sequence wear what the skater wore when
the district was loaded.

## 53. Cutscenes: who is in the picture, what is written over it, a won contest's results (2026-12-22, story audit)

RECOVERED unless marked.

**The overlays.** User channel 7 of a camera take (element 109, `CameraTrack::overlays`: start parameter, id). When the id changes and the
scene is not standing, `ICEUserChannelOverlays::UpdateFrameBegin` 82675B68 sends cMsgNISFEEvent 4EB59F71, and `FrontEndState_NIS::SetState`
825EFFD8 closes the screen that is up and opens the id's one, from the table its constructor 825EF748 fills. `OnLeave` 825EFEE0 closes the
last one under the black.

| id | screen | used by |
|---|---|---|
| 0 | nothing (closes) | |
| 2-5 | `challenge/spotfound` (25), state 4 / 0 / 6 / 2 to open, 5 / 1 / 7 / 3 to close | id 2: every `ots_*_intro`, 5.5 s to its end |
| 6-10 | none (-1) | |
| 11, 47 | `hudComponents/phototreatment` (39), state 1 / 2 | the photos (section 46) |
| 12, 14-16 | the Killed It screen, when one is set | |
| 13 | `nis/filmoverlay` (124) | the films' replays |
| 17 | the results: `PushState(4)` | the win celebrations, 0.2 to 0.7 s in |
| 18 / 19 | `nis/gvrreg` (95) / `nis/gvrgoofy` (96) | `Goofy_vs_Regular` |
| 20 / 21 | `nis/teamred` (119) / `nis/teamblue` (120) | `dom_intro`, `dom_intro_01`, 3.1 s and 5.8 s |
| 22-24 | `nis/players_choice`, `nis/owned`, `nis/team_celebrate` (121-123) | nothing that is played |
| 25-29 | `nis/billboard1` ... `5` (125-129) | `billboard_1` ... `5` |
| 30-46, 48 | `nis/pros_titling` (130), state id - 29, Deerman 18 | the pro challenges' intros: the name card |

All `nis/` movies take SetState(1) to come in and -1 to leave. A team card shows `Mission.GetTeamInfo(team)` 825BD218: the name and the motto
of the team records at `dword_830670AC` + 456 x team (team 0 the player's), each behind a '#'. Nothing in the story writes a motto. The logo:
`challenge_local_data` E10D67CDC096505D, two `challenge_team_logos` (825A5B20 / 82561D50); without the field, a random one of
`logo_team_red_1..8` / `logo_team_blue_1..8`. The name card moves up when the subtitles are on (`Audio.HasSubtitles` 825A2D78).

**The results over a celebration.** The contest's and the race's end states fill the results tables and options, then start the celebration
with the standings' ids, unskippable (their fourth argument). The scene opens the results itself (overlay 17: won, opened by the NIS), without
blur and without the presentation lock (the graph takes that with the answer). Freeze token 7 sends the take back before its end, so it goes
round until the player answers. `FrontEndState_EndChallengeOptions::OnLeave` 825F1020 then ends the scene by force (`SkipNIS(true)`), 1 s to
black while it still plays, and the answer goes to the graph. A celebration without the overlay (`Online_Celeb_03` in street_indu_03)
ends by itself, and with it the contest. No contest and no race shows the OWNED crest: `HUD2.Show(OwnedItHUD)` is in the objectives graphs only.

**A Retry of a won result asks first**: popup 0xD9 (WARNING / ID_REMATCH_CONFIRM_MESSAGE / No, Yes), `OptionSelect` 825F13F8 and the magazine
page's B (section 37). A lost one does not.

**The end options' buttons.** Each option is picked with its button's sound (`PlayCorrectButtonSound` 825F11B0: A 0xEA167A71, B 0x4CC8B818,
X 0x55E36C95), none for View Replay, Save Replay and an empty slot. X on a lost result is Change Difficulty (825F13F8 case 19): the Options page
(FE 45) on Play Mode alone, over the result; B goes back to it, and the new mode is there at once (PAUSE_SUBMENUS.md). A result or reward page is a
front-end state of its own: Start opens no pause menu over it and Back no replay editor (825EB998).

**Stands** (`ICEUserChannelFreeze::FireEvent` 8267F168). Tokens 1 and 3: the scene stands for the frames / 30 s (`dom_intro`, `dom_intro_01`,
`Goofy_vs_Regular`: 1 s at 3.22 s and 6.07 s, `highlight_generic_killed`); 2: until it is ended; 4 / 5 the photos; 7: back to that time, each
time it is reached (the celebrations, 11 to 27 s in).

**The take.** Always the first: `RunBasicNISDefinition` 8285EE18 never reads the definition's RandomCameraTrack (+5, set in 112), and
`ScenePlayer::SelectTrack` 82827A60 takes the scene's own number, 0 in all 503.

**The pro challenges' intros.** 17 scenes of type 15 (`NN_ProChallenge_<pro>`), started by the first event (type 5, NIS) of the challenge's
`IntroPresentationEvents`, not by its graph; A skips them after 2 s.

**The cast** (`AddEntities` 82823F88). `dynamic` entry k (k counts the whole list) is the k-th id the graph submitted, as that skater looks;
nobody when it is -1 or missing. `current_player` is the live skater. Everybody else is loaded for the scene. An entry stands at
ComputeTransform(offset, orientation without its y) in the scene's frame, its clip starts at the entry's own second, and one with the flag at
+176 is put on the ground (`SceneLocationSnapper` 82830178, from 1 m above). A scene's own ground bit (+5, 1) only waits for the ground around it.

**Who is drawn** (`RenderMan::UpdateVisibleTypes` 827FFE30). In a fly-through or a photo's intro (types 2 and 5) no skaters, pedestrians or
cars; in a scene with characters (`IsSceneWithCharacters` 82823510: every other type but 0, 6, 13 and the replays) no movable props either,
unless its bit 4 is set (828235F0). In both only the scene's own cast is there, so not the player when he has no part. The glowing markers are
off in all but the fly-throughs (82823480). A photo's picture leaves out its two photographers, and a sequence photo everybody but the player
(827F9D40).

**Goofy vs Regular** (street_indu_03) puts the player on the side of their natural stance (`AI.GetIfSkaterIsRegularStance` 8284B910; the pros
on both sides: section 57).

**Port.** `assets/nis_overlay.*` (the table and the `nis/` movies), `PauseMenuHost::set_nis_overlay`, the scene loop of main.cpp (`StoryNis`),
`ChallengeBridge::open_scene_results`, `cast_scene` (the challenge's riders are lent to the scene by `lw::System::lend_rider`; the others are
loaded with the district: `Mission::scenes`). HOST: the scenes' characters stay loaded for the whole district; the world stands only under
a replay and a celebration (TU3: under every cutscene); after an answer it runs again only when the scene is black.
A skater's clip leaves out the 12 twist and helper joints of arms, shoulders and hips; `SceneCharacterAnim::EvalCurrAnim` 8282EDB8 works them out as in play
(82474A80, HAND_ANIMATION.md "Helper joints"; for every hierarchy with a Skateboard_Root): `NisActor::twist`. (Until 2026-12-27 they stayed at their bind: 10 to 30
degrees off, so shoulders, forearms and seats looked pinched.)
NOT ported: the player's step back to the last safe place at the start of a story scene (`TeleportToLastBreadCrumb` 8285EF78, types 18 and 26).

## 54. The challenge HUD: messages, score boxes, the race's standings (2026-12-23, story audit)

All RECOVERED from TU3 and the movies' own bytecode, unless marked.

**Central messages** (component 82663F38..826643C0, update 82664550; movie `hud2/hudcentral`). Three kinds, each with its own place in the movie
and its own clock, so a plain and a modified one can be on screen together:

| Native | Arguments | Movie state | Goes after | Sound |
|---|---|---|---|---|
| `ShowCentralMessage` 82850618, `ShowCustomCentralMessage` 82850968 | key, colour, s1..s4 (custom: one comma list), audio hook | 4 | 180 updates (5) | the hook's |
| `ShowModifiedCentralMessage` 82850770, `ShowModifiedCustomCentralMessage` 82850A38 | key, colour, s1..s4 (custom: a list), stay up | 10 | 180 updates (11), or never when it is to stay | none |
| `ShowTeamCentralMessage` 82850AF0, `ShowCustomTeamCentralMessage` 82850C58 | key, team (0 red, 1 blue), eTeamMessageType, s1..s4 (custom: a list), audio hook | Normal 13, Assignment 15, Winning 16 | 120 updates (14, only for 13; the others leave by their timeline) | none: the movie passes kAUDIOHOOK_NONE |

- eMessageColour Green (2) is not a colour: the movie shows its big glowing banner (`ShowCelebratory`) in place of the line, `+208..` = its offset.
- Hooks: Default FE_SOUND_CENTRAL_MESSAGE_DEFAULT, Fail FE_SOUND_CHALLENGE_FAILED, Owned FE_SOUND_OWNED_DOM_MESSAGE; Success asks for
  FE_SOUND_CHALLENGE_SUCCESS, which has no `fe` record: silent in TU3 too.
- `ClearModifiedCentralMessage` 828508E0: state 88, and the stay-up flag goes.
- `ShowChallengeFailedMessage` 82850E28 sends state 7 and, 120 updates later, 8. The movie has neither: a lost race shows no red line in TU3.
- While a front-end screen is on top (82663E40) new messages are dropped and shown ones removed. The port only removes the shown ones, when the
  end screen opens (its screens close later than TU3's).

**The score boxes** (component 15, `DPOHUDData`; movie `hud2/dpo`). Two slots of 412 bytes (+16 format, +20 status, +28 highlight, +32 team, +36 / +40 the
two numbers, +300 title) and at +840 whether the second one is used. Every setter's last argument is the slot, 0 or 1, default -1 = both:
`DPOSetFormatType` 82852B80, `DPOSetStatus` 82852C68, `DPOSetParams` 82852D20, `DPOSetTitle` 82852E78, `DPOSetIcon` 82852FD0 (never read by the movie),
`DPOUseSecondDPO` 828530B8, `DPOSetHighlight` 82853138, `DPOSetTeamColour` 828531F0 (red 4, blue 5, else 1). With two, the second takes the first one's
place and the first moves up 70. The movie localizes the titles itself, and hides the first number of the box titled ID_CHALLENGE_RACE_KILLED_IT_TIME.
Own the Spot: 0 = Target (the Owned score while the best one is below it, then the Killed one, then the best one itself), 1 = Personal Best. A race:
0 = Killed It Time, 1 = Position (teams only). A Hall of Meat whose goal wants points (hom_dwtn_06, hom_indu_03, hom_univ_03, hom_univ_07; hom_dwtn_03 once
it is owned): what its bails have brought over the target, from `cMsgObjectivePointsAdded` (OBJECTIVE_ENGINE.md).

**The clock** (component 0, `HUD2.StartTimer(name, timer)` 82850540; movie `hud2/hudtimer`; `TimerHUD::UpdateTime` 82663940, every 5th update). The
whole seconds left, rounded up; a timer that is gone reads 00 until the graph puts the clock away (`cChallengeTimerManager::GetTime` 82D57DE0 gives -1).
Below 10 s it is red and every new second flashes and ticks (82663AB0: fe `timer_end`); there is no sound of its own at zero. In the story: a contest's
round, a 1-Up's run, an Own the Lot game, the Hall of Meats with a time limit, the last 30 s of a heat, the last 10 s of a Follow the Leader, "Deactivating
Spot in". (The user's retail clip of ftl_univ_03, 2026-11-16: "10", then "09", big and red, each fading.)

**Times and distances as text** (RECOVERED). Every time goes through `BuildTimeFormatString` 8290EB38 with the widths of ID_COMMON_TIME_FORMAT "hh:mm:ss.ff"
(8290E800 counts the letters): two digits a field, a leading field that is 0 is left out: "09.58", "01:05.50", on the clock "01:20". (Until 2026-12-26 the port
wrote "1:05.50".) Every distance is ID_COMMON_DISTANCE in the player's units, printed as "%.1f" metres before it becomes feet (`fe_distance`): the results, the
standings box of a contest round counted by air or grind length (RankNameFloatscore, 8265DF38), the score box of a lot game counted in metres (only
otl_indu_03_tag_01 "Can you Cope?", 70 m) and the statistics. The follow challenge's meter alone keeps the full number ("%f", 826647E8) and shows a new one on
every fifth update, 12 times a second (826648D0; the user's recording of the original, 2026-11-16, changes every five of its 60 pictures a second).

**The 3-2-1-GO** (component 4, `HUD2.StartCountdown(name, timer)` 82850468; movie `hud2/hudcountdown`; 82664AB0, 82664990). The same whole seconds; each new one
is a ShowCountdown with its sound, 0 = GO, and after that the timer is not followed any more. A countdown that starts at 0 shows nothing (PrefilmTime 0:
films, photos, lessons, Follow the Leader; the same clip shows none). 3 s: contests, 1-Ups, story Hall of Meats, Own the Lot; 1 s: the anywhere films
and photos. Races have none (Include321 false). GO is one picture per language: at 0 the movie goes to the frame labelled `FELanguage.GetLanguage()`
("English", "French", ...: 825AA7F0, capital first letter). The port's lower-case name found no frame, so the "1" stayed (fixed 2026-12-23).

**The race manager** (`cChallengeRaceManager`, `Race.StartRaceStats(start, heat, show the Killed It time, indicator group)` 82856708 -> 8255FDF0). A leg is
the point it starts at, then the centres of its `SplitTimeTriggers`; the next one starts where it ends. Every tick (82560170):

- metres left (82560790 / 82560A88) = how far the next split is in front of the racer along the way to it, + the ways between the rest. A split the
  racer is past without having gone through it is left out.
- the estimate = metres / 9 (0.11111111 s a metre), 0 when finished. Order (8255FB38): finished (as they came in), then by estimate, the
  disconnected last. Gap = estimate - the first one's, + own timer - the first one's finish time when that one is in.
- `Race.GetRank` / `GetEstimatedTimeToFinish` answer from it; the graph builds its results with them.
- its HUD (82560468): without teams every row's rank and value every 30 ticks, the finish time or the gap; with teams only the two teams' ranks, by the sum
  of (racers + (racers <= 4 ? 1 : 0) - rank) over the team's racers but the last one, a tie going to the team of the first racer. Box 1 (0 without a Killed It time):
  own rank, racers. Box 0: time so far, time left; status Off when it is over, Success when in on time, Close below 10 s.
- the first racer carries a trail like the leader's in Follow the Leader (82D4F470).

**The standings** (component 10; movie `hud2/leaderboardhud`). `LeaderboardHUDInit` 82851018 keeps what the rows have; `LeaderboardHUDReset` 8266A5D0 clears all.
A RankNameTime row's text (8265DFD8 / 8265DDF8): in = its time; first = "--"; a gap of nothing = ID_RACE_LEADER ("-:--"); else "+" the gap, with hundredths.
`LeaderboardSetTurn` 828513C8 (name, skater, on, nobody else: INFERRED default true) = the arrow at a 1-Up's row. The round's line has 17 types (0x83025D30, the
jam ones 0x83025D78).

**The hint box** (`hud2/hudtutorial`, presentation event 20) stands at 360 and makes room for the score boxes under it when it comes up: the movies leave
their heights in `_global.LeaderboardHUD_Height` and `DPO_Height` (a box is 85, a second one 70 more, on the standings or 163), and `AdjustHeight` moves it up by what is
more than 296 less half its own height. "Stay out of the bowl!" of the first street contest and the races' hints lay over the boxes before.

**What a contest round counts.** `Trick.GetNumTrickType(skater, eTrickType)` 8283C938 reads Scoring2 +0x1676, where `ScoreHolder::EndSequence` 82DA6538
leaves the finished sequence's tricks per type. The contest's handler (549b7d6848) gives a Sequence_Grab / _Grind / _Footplant / _Handplant / _Hippyjump run
without one of its kind nothing, and after a few says "Wrong Trick Type!". `Trick.GetCompletedAirHorizontalDistance` 8283D2D8 = Scoring2 +0x264C.

**The pause menu of a running challenge** is one of its own (the hub's selector 8261B1F0 takes mode 3 before the park test; vtable
82303D2C): `ID_CROSSBAR_SINGLE_PLAYER_CHALLENGE_MODE_TITLE`, no Multiplayer tab, and Create / Learn / Options hold only the Replay Editor,
the Trick Guide and Game Settings / Sign In. Its first list is made at every look (8261F790): Restart Challenge except in an Own the Spot
(ChallengeType 9), Challenge Objectives when `challenge_global_data` 4C807B9C7F6C6F47 is set (films, photos, follow the leader, Hall of
Meat, an Own the Lot's activities; not contests, races, Own the Spots, lessons, 1-Ups), Quit Challenge. Restart and Quit ask first (No / Yes over the menu:
`ID_OPTIONS_MENU_RETRY_CHALLENGE`, `ID_QUIT_CHALLENGE_MESSAGE`). Challenge Objectives is FE state 70 (825EC7E8, only B: 8260AF60), the
movie `challenge/challenge_objectives`: the displayed goals of the Owned and the Killed group with a tick at each one done, and the board
sales of the tiers not yet earned; only the Kill It list when a killed challenge is replayed from the map to kill it.

**Outside the boundary.** Off a contest round's `RoundBoundary` or a Hall of Meat's `ChallengeBoundary` the graph starts `Effects.StartEffect(OOB, 5)`:
every tick (82D5BB80) the share of the time that is gone goes to the noise pass of the session marker's teleport (cMsgOutOfBoundaryAmount ->
827A9C60 -> 827EDE58), so the picture sinks into static until the skater is back (`ResetEffect`) or the time is over.

**Spot Found.** The first time the player is inside an Own the Spot's `OTSTriggerBoundary` (8255BD38) the next update (8255BC28) shows ID_EVENT_SPOT_FOUND
as the green banner with the default sound, 100 lower while the sign-up prompt is up.

**The other skaters.** `Competitors` names them, the graph spawns them (`AI.SpawnAIAtLocation`); a race, a contest or a 1-Up has no leader. The three big
districts need 18 to 20 different pros. HOST: the port loads all of a district's with it.

**Port.** `HudTimerScreen`, `HudCountdownScreen::follow`, `HudCentralScreen` (show, show_modified, show_team), `DpoHudScreen`, `LeaderboardHudScreen`; `Managers::update_race`; `ChallengeBridge::show_race`,
`set_dpo`, `leaderboard_model`; `FinishedMetrics::sequence_types`. HOST: a racer who is not in the world stands at the last split gone through; the leader's trail
looks like the Follow the Leader's (TU3: its own record `trail_skatewith`).

## 55. How the opponents ride (2026-12-23, story audit)

RECOVERED from TU3's assembly unless marked (`Sk8::AI::PathController`, `NavMeshController`). A challenge's AI skaters ride recorded lines
(`AIPATH_Challenge_ch_<kind>_<world>_<number>.rx2`: miscload.big, or the DLC pack that brings the challenge: street_mmcn_01, vert_dwmc_01, demo_dwmc_01 / 02).
The name is not the challenge's id: 82566548 puts it together from the type (table 8302C9E0, names 830432B0), the world record's four letters
(`C978FE3DBACCBB4A`) and the global data's number `ED61FAD882B39551`. All ids of the career spell the same but the last Downtown race's:
`race_dwtn_03_ol` has the number 3, so it rides the lines of `race_dwtn_03`.

**Which lines.** One filter for all of a challenge's AI skaters. `AI.FilterReset` 8284A598 = every line. `AI.FilterPaths(self, tRoundPaths)` 8284A4C8 = the
round's own: 200 names (`ch_<id>_<description>_<serial>`, the description may be missing) and at +800 "every line of this challenge"; matched on
description and serial (82458138, 82457620). A contest's rounds list 6 to 83 names; every race but race_indu_01 takes all. +804 above 0 = the skaters do
other tricks than the recorded ones (mode RandomSwap at `AI.StartPath(id, may branch)` 8284A708). vert_dwtn_03's round 3 names 22 lines its file does not have:
the opponents stand, in TU3 too. street_dwtn_04 has no file (its number is the default 1; the original has it switched off).

**The next line** (`FindNewPath` 8246C7F8), at `AI.StartPath` and at a line's end: the lines of the filter that START within 4.0 m (ai_skater
4F87E7A70DA11691) of where the last one ended, 16 at most; else the one that starts nearest, however far. **A branch** (`CheckForBranch` 8246BEE0): at a node with a
branch entry, not in the air, a grind, a flip or just before a pop, staying competes with every destination; it joins at the nearest of the
node named and the three before it. `PickBestPath` 8246C1C8 takes the lowest cost (8246C230):

- the angle between the way the skater faces and the way from it to the line's next node, in tenths of a degree; from 50 degrees on (0.87266463 rad,
  8246C3C0) the line cannot be taken there; nor, but for a line's first node, next to a node in the air or with a trick event (8246C4F8);
- + a random 0..399;
- + 1024 for each other AI skater on that line within 5 nodes (82456A38). (Skill, pattern and flag terms are the same for all recorded lines.)

**Too far away.** At a line's end, and while it is on a node, `sub_82468DD8(metres)` asks whether the skater is farther than 4.5 m (6.0 m on the way) from the node and from
both edges of its lane, and slower than 14 m/s. Offline (never in an online game, manager +0x260) it then gets off its board and RUNS there over the
walkable mesh (`SwapControllers` 824661A8 -> `NavMeshController::DoActivate` 82467508, `GenerateMoveIntents` 82467B00): full stick from 1.4 m on = 6 m/s, back on the
board within 1.0 m of the node and 22.5 degrees of its direction (82467E48). Whole stretches of street_dwtn_01 / 02 / 03, street_univ_02, vert_indu_02 are joined
this way (35 to 114 m), and the recorded lines have the same runs in them, at the same 6 m/s. Without a way over the mesh it stays on the board and steers there. A skater
that gets nowhere is put onto its line in the end (8246F818 case 6, `TeleportToNode` 8246E558): race_dwtn_02's line 16 ends in a car park without a
walkable way out.

**The lane.** Each node has two bytes, its lane's width to either side in 1/50 m, along velocity x up (82454648): 2 to 5 m at most starts, none in the air
or on a rail.

**Whoever is in its way** (`ObstacleAvoider`, run by `UpdateNodes` 8246D560; never in an online game, manager +0x260). Every other skater, the player too, within 8 m
(`AddSkaterObstacles` 82464968: 64 = squared; a fallen one's body as well) and within 40 degrees of the way it rides, or 88 degrees when nearer than 2.5 m
(`TestObstacle` 82463A40), closes the lane a metre to either side of where the lane passes it (`CalculatePathObstruction` 824629A8: size 1.0 / 2 + 0.5,
ai_skater 8EF4FB9D11A9358A). While any stretch of the lane is free it goes round, at its own speed, for the middle of the one nearest to its side
(`PickOptimumAvoidanceWidth` 82465280, `AdjustDesiredDestinationNode` 82464E30); else it passes ahead or behind by its speed, and brakes for who stands there.
Pedestrians (82463C08), vehicles (82464000, which it can also skitch) and props (82464448: run over, jumped, or it gives up and bails) are looked out for alike.

**A race's pace** (`CalculateRubberBandingForRace` 8246F0F0, `AdjustDesiredSpeed` 82470830): gap = the player's estimated time to the finish - the racer's.
Within 2 s nothing; from there to 5 s up to 12.5 % faster when the player is ahead, slower when behind; while the player bails, slower.

**Falls** (CONTESTS.md 3): a landing that fails, in a contest, a 1-Up and a race alike; and, INFERRED, when it and the player run into one another (both are full
actors with the same feedback; the port takes the player's own condition, 2.5 m/s). Leaders and the player's team mates never fail a landing (their profiles say
100 %). A race puts a fallen one back behind the fall, everything else ahead of it. Its body falls in a simulation of its own (`lw::System::let_fall`,
`party_ghost::tumble`; HOST) and lies there, solid for the player, until it fades.

**Port.** `challenge_rider.hpp` (`Rider`: the choice, the way over, the lane, the pace), `ChallengeLines` (names, branches, DLC packs), `ChallengeBridge::ai_filter` /
`race_gap`, `npc_intents::race_rubber_band`, `lw::System::ride_on`. HOST: the skater is computed, not simulated. It goes over on a curve of its own at a skater's acceleration
(on foot 6 m/s, bends as tight as in the recorded runs), what is left of a gap fades as it rides on, it keeps the side of the lane it started on, goes round the player and the
other riders (`Rider::way_round`; a quarter of a metre a metre, and back before the lane closes), where there is no room slows down for them (a quarter, before and in a jump at
most 15 %; it does not stop), rolls on straight behind the finish while it brakes, and is put onto the line where the ground does not lead there. People, cars and props are not looked out for.
Until this every opponent followed one chain of lines and stood still where that ended, two could ride inside one another, none did a trick in the air (their lines'
tricks were not looked up in the scorable table), and the DLC contests' stood all the time.

Check: `skate3_challenge_bridge_check <data> <id> --ride SEED --ground FOLDER` rides a whole challenge on its district's ground and reports who stood, overlapped,
jumped, floated or went through a wall. All 38 races, contests and 1-Ups with three seeds (2026-12-23): two skaters touch for 1 to 1.8 s in street_mmcn_01, street_mmcp_01,
street_indu_02 and vert_mmcp_01 (once per contest); put onto a line: race_dwtn_02, race_indu_02 (a canyon between two lines), vert_dwmc_01 (back up the mega ramp), 1up_bbpk_01.
With the way round (2026-12-27, one seed): a player who only stands where the challenge puts them is run into 11 times (30 before), two riders are inside one another for 8.1 s in all
(10.0). A player put into a rider's way 2.5 s ahead of it, in eight of them, is passed in 40 of 80 cases (8 of 92) and run over in 34 (69): on ledges and rails, before a pop, and in
lanes under a metre, where the original has no way round either.

**Everywhere (2026-12-28).** The skaters' animation bank (`OnBoard.abin`) was read only for a district with a follow leader, a called skater or ambient AI skaters. So with
`living_world = off` (the default) nobody rode in the Skate School (1up_sksc_01), the Black Box park (1up_bbpk_01), the Maloof parks (street_mmcp_01, vert_mmcp_01, street_mmcn_01), the
Mega Park (vert_skp5_01) and the Danny Way compound (demo_dwmc_01, demo_dwmc_02, vert_dwmc_01): their opponents scored by the score model, unseen, and a 1-Up's camera stayed on the
player. It is read now wherever a challenge brings opponents. The log line of the fault: "CHALLENGE_RIDER N: no free AI skater to ride".

**Held (2026-12-28).** Races, contests, 1-Ups and follow challenges pin their AI skaters before every start and after every end (`AI.PinAI` 8284ADC8: `Sk8::Actor` +1904 bit
0x4000000). `Actor::GenerateActionGraphIntents` 82594310 then leaves the skater's own intents out and sets `ForceBrake` alone, every tick, for an AI skater as for the player: it
brakes with a foot, then stands on the board with one foot on the ground (`R_STAND_IDLE2_N_0_CYC`), until the run's first push. Seen in the user's recording of ftl_univ_03 (Reda, before
the start). The port's opponents and its follow leader stood on the riding pose, both feet on the board. ctest `npc_graph_smoke_pinned`. HOST: an opponent still brakes at a fixed 6 m/s2.

**Where a line's recorder fell (2026-12-29).** 26 of the 1,637 lines, in nine challenges (1up_dwtn_01, 1up_dwtn_05, photo_dwtn_03, race_dwtn_02, race_indu_02, street_dwtn_01, _02, _03,
vert_dwtn_02), hold a fall of the person who recorded them: from there on both quaternions of a node lie or roll, mostly to the line's end. At ten places in eight of them the recorder was
then put back somewhere, 1 to 25 m away within a frame; one velocity there has the jump in it (28 to 744 m/s). The data has no mark for either. The original's skater is a physical one that is
only pulled along the line's board way (`GeneratePhysicsInput` 8246DE38) and leaves it when it is more than a metre off (`BlendToPath` 8246DB50): it rides through upright. The port's rider is where
the recording is, so it lay on its side and slid (behind the finish of race_indu_02 for over a minute). HOST: `challenge_rider::stand_up` mends the lines as they are loaded: the skater stands, the
board is on its wheels, both facing as before; at such a place the rider goes over to the rest of the line, or to the next one when the recorder never got going again there. Handplants (trick
class 6) are upside down by right and stay. Left as recorded: the half metre by which a node drops where the recorder steps off the board in the air (the walker's root is lower than the
board), and vert_dwtn_02's line 2, whose put-back place cannot be reached by riding: the rider is put there.

**Between two recorded points (2026-12-29).** The recordings are thinned out: a whole flight can be stored as little more than its two ends. `AIPath::Node::SetInterpolated` 82454DB0
goes from node to node on a cubic curve, through both places along both recorded velocities (`GetCurveMatrix` 82454020), at that curve's own speed (`GetInterpolatedDirection` 82454210),
the board and the skater turned along the shortest arc (824548A0, 82454B28). The port went straight from point to point, each time at one speed. Of the 129,703 pieces of the
493 challenges 8,991 were off by more than 10 cm, big airs by up to 1.6 m: race_indu_03's line 23, or vert_dwtn_03's line 1, which flew flat at the height of the lip for 68 frames.
`sample_path` is now on the curve (opponents, the follow leader's targets, ambient skaters). Checked against the districts' own collision, in the middle of 24,735 pieces on the ground of 12
frames or more: 6 / 5 / 5 mm off the surface on average (University / DownTown / Industrial), straight 22 / 12 / 16; where one of the two is off by over 10 cm the curve is the nearer one 1,113
times and the farther one 42 times. HOST: the flags are those of the node before (TU3: of the nearer one), because a rider's jumps and tricks begin and end at nodes.

**Over the top (2026-12-29).** An opponent's body was turned half round in the air of a vert contest, and back a moment later: 98 times in the air and 63 times after a landing on the recorded lines of
the 60 challenges that have any (vert_univ_02 and vert_mmcp_01 46 each). The rule that keeps its facing looked at the horizontal part of its forward axis, whose sign changes by itself where the body passes
the upright. It compares the whole attitude now (`going_on`; LIVING_WORLD.md "Root of an ambient graph skater"): no half turn is left on any line.

**A recorded trick's buttons (2026-12-29).** TU3's AI presses what the trick's own `scoring_trick` record lists, tick by tick (82470ED0; doc 26 section 9 of follow_mission_animation), and begins every
grab, one-foot, foot plant and grind with a hand a quarter of a second before its recorded moment. A double or triple flip is the plain flip's flick held on (`HoldPattern`) until the skater's own score
shows the trick; a late flip is an ollie's flick and a second one in the air. The port knew four of the 44 grabs that occur in the 493 challenges, one of them (`gnd_bsgrab`, 1,755 times) under a name
nobody reads; the others were fixed clips held to the landing, finger flips, one-feet, foot plants and bonelesses were not shown, and a late flip was a second pop with any flip. Opponents, the ambient
skaters and the clip-driven leader now press the same buttons (`npc_graph::RunningTrick`, `living_world::recorded_pop`). A skater whose `ai_skater_profiles` record says so (`6DBAF7AD6CDE6A16`, layout
+400: Dyrdek, Kennedy, Busenitz, Smith, Ladd, Fairfax in some challenges) does no grabs, finger flips and bonelesses, as in TU3.
Who lands with a tweaked grab still in hand goes down: the graph's own rule (`HasTweak`), true for two of the 4,788 recorded landings (vert_dwtn_01's line 26, photo_dwtn_03's line 6). Before, its graph
stayed in the bracing pose for the rest of the run; a rider that gets up starts with a fresh graph now. Checked with `skate3_npc_line_replay` on the chained lines of 51 challenges:
1,411 of 1,471 grabs shown (the others are taps of a few ticks), 727 of 748 pops, 299 of 305 grinds; vert_dwtn_01 alone pops 11 of 11 (before 4), grinds 27 of 28 (before 6). Not shown, INFERRED as in
the original: a late flip recorded less than about 0.45 s after its flick (the graph takes one only from `B_AIR_CYC`), and a late shove-it comes out as a late kickflip (the graph's own order). Not shown
here either: 13 of the 3,672 recorded pops, whose moment lies after the take-off. A power slide goes on to its EndTrick the same way (`graph_slide_intents`):
it ended after 0.8 s, and recorded ones last up to 2.35 s (ftl_univ_01's line 2).

**Hand plants (2026-12-29).** 32 are recorded, in eight challenges (vert_univ_03 twelve, vert_dwtn_01 ten, 1up_univ_01, demo_indu_01, vert_dwtn_02 and vert_dwtn_03 two each, 1up_bbpk_01 and street_indu_03
one), with 58 changes of pose. TU3's AI holds `GrabWorld` alone for class 6; its physics finds the lip (state 600, `HandPlantManager`; `tools/deck_viewer/plants.hpp`) and the clips follow the seconds to
the highest point. The port played nothing: at the lip an opponent hung upside down in its riding pose. Now its graph gets the same state and clock from the recording (`living_world::recorded_plant`):
the first clip 0.75 s before the top, still on the ramp, then the plant until the recorded landing, the board in the pose's own hand as in the air. TU3 takes the side (FS / BS) from the lip lying
before or behind the body (82D613B0), so a rider that stands the other way round than its recorder does it on its other side. HOST: the changes of pose (a lean, one foot off the board, both), which a
replayed line needs because the recorded board hangs where that pose had it; TU3's own AI has none. Checked: the graph scores 88 of the 90 recorded names itself, for both stances (the other two are
leans of 0.08 s on the way to the next); a rider that stands as its recorder did has its board 3 to 20 degrees off the recorded one in most plants, and its hand 3 to 20 cm off the real lip in the
districts' collision, without IK. ctest `npc_line_replay_plants`.

## 56. A new career's first start (2026-12-23, story audit)

Until this a new profile was simply dropped at University's start behind Press Start. The original has a beginning there. RECOVERED: the new-career state's message
filter 82704A40 and its steps; FE numbers are the front end's own states (table 825E8C40).

| Step | Shown | What it does |
| --- | --- | --- |
| 82704BA8 | FE 9 `bootflow/welcomescreen` | Difficulty (state 0: Easy, Normal = preselected, Hardcore; A 82609D38 -> profile +0xB4), then the camera (states 1 low / 2 high: left and right toggle, A 82609BA0 -> +0xBC). No way back |
| 82704C30 | FE 24, film `intro_movie` | 384 s |
| 82704D30 | FE 10, the same movie's state 10 | `ID_BOOTFLOW_PICK_TEAM_NAME` ("... Time to pick a name and a logo!"), A goes on |
| 82704DD8 | FE 46, the keyboard | `ID_WELCOME_NEW_TEAM_HEADER`, text `ID_WELCOME_NEW_TEAM_NAME` ("New Team"), 16 characters; B keeps that name (82705528) |
| 82704F30 | FE 63 `team_management` in its state 30 | the grid of team logos, A chooses (826524B8) |
| 82704FD8 | FE 67 `team_management_boot` | the first team member: Customize / Presets / Play Skate 3 |
| 827051A0 | FE 24, film `coach_frank_intro` | 25 s |
| 827052C0 | FE 11 `bootflow/coachfrank` | Coach Frank's question (8260A288): Yes = `fe_locations/schoolstart` (Skate School), No = `fe_locations/gamestart` (ftl_univ_02's locator) |

Then the loading screen, and the first sign-up opens by itself: when a world is loaded and the profile's `mNewProfile` (+104) still stands, 827CF960 calls
`SetAutoSignUp` (section 58) with `tut_sksc_01` in the Skate School, else with `ftl_univ_02`, and clears the flag. B on its poster leaves the player where they stand.

- **The camera question** has two silent films beside it, both at once and looping (82609F30): `cameraLow` / `cameraHigh`, 256 x 144 around (504, 420) and (776, 420) of 1280 x 720.
- **The first team member** (82650EC0, 826513E8): the first row chosen asks the player's name (`ID_KEYBOARD_PROFILE_NAME_HEADER`, "The Legend", 16 characters; an empty one is asked
  again, 82639890), once per profile (+108 & 4: until then the page shows none, 825A5528). In French the two names offered are the code's own, "La Legende" and
  "Nouv. Equipe" (82650EC0, 82704DD8). Then row 0 opens Create-A-Skater, row 1 the ten preset skaters (FE 68; A asks popup 293 `ID_CONFIRM_USE_PRESET`, which starts on No and which B does not leave), row 2 goes on. The page's menu is shown
  once (82FC8849): whoever comes back to it, with a skater or without, goes on to the film.
  Before it is shown the wheel turns until the player's skater has been loaded and photographed (82650BA0: `team_profile`, `team_banner` and `cas_profile`, 82651020); its picture
  stands beside "This is you, boss". Coming back with another skater, the three are taken again.
- **Skipping a film** (ReceiveInput 8260B240, IsInterruptible 825E0680): once it has run longer than the threshold, A or Start shows "A Skip / B Cancel"
  (`main/fmv_popup`); then A skips and B puts the prompt away. Start alone never skips. The threshold is `ea_intro`'s 5 s for both films: `FEMoviePlayer::Play` 825E0790 reads a
  record's InterruptTime only when the record's `82D90FC57883ACCB` is 0, and it is set in theirs. A film without that flag (`ea_intro`, `filmer_end_outro`,
  `create_plaza_intro`, `create_industrial_intro`, `create_stadium_intro`) is never skipped; it only leaves its InterruptTime behind for the next ones.
- **No soundtrack** under the boot screens and the films (the film player holds it, 82487F48 / 82487F98; a recording of the retail boot has none up to and
  including the pages behind Press Start).

**Port.** `viewer/examples/new_career_flow.hpp`: the pages, the original's own movies (`PauseMenuOptions::new_career`). `tools/deck_viewer/main.cpp`: when (a readable
save whose `mNewProfile` still stands and that has no team name, no skater of the player's own and no completed challenge, so an older one is not asked), the films, the trip to
Create-A-Skater (the first for the photos of the default skater, before that page: step `member_photo`, 2026-12-28) and the end (boot stage 20), whose trip carries the first sign-up (`MapTravelRequest::signup`). The answers are written once, when the last page is gone (`write_startup_profile`); a first start that is broken off begins again
(the save's profile data are written before the first page and mark it).

HOST: B at the player's name and B in the preset list go back to the page (the original goes on to the film without a skater); an empty team name keeps the default (the original: popup
0x12E); "No" starts at the port's own measured University start, a few steps from `gamestart`; Create-A-Skater asks its ordinary question at the end, not `ID_CAC_CANCEL_BOOTFLOW_WARNING`; the
preset is built and the district loaded once more at the end. Not in the port: the films' subtitles; Press Start's attract movie.

Two things beside it: the game now starts in the profile's saved Play Mode (`--physics-mode` wins; without a Settings block Easy), and the team's name, logo and the player's
name are read from the save when the menus load, not when Edit Skaters is first opened.

Check: ctest `new_career_flow_authored_ui` goes through every page of the original movies.

## 57. Posters, map details, teammates and names (2026-12-24)

**A goal's text** is the text id at +12 of its definition, formatted once with the values at +16 (a string, split at commas) when the goal is
made (`cChallengeObjective` 82C726E8 at 82C73894, formatter 8290C9A0). The types (registered at 824FE054 ff. and 8290BEB8): `d`, `points`
824FEA28, `f`, `distance` 824FE848 (metres, or times 3.0 and "ft" when the profile's units say so), `time` 824FE900 ("s"), `speed`, `s`; whole
numbers are grouped as `ID_COMMON_NUMBER_FORMAT` says ("XXX,XXX.XX"). The poster, the map, the central messages, the distance readout and
the score boxes use the same formatter. Port: `assets::fe_format` / `fe_number` (fe_format.hpp), `missions::Objective::label_args`.

**What a poster and the map list** (8264C9C8 how many, 8264CD98 which, 8264D130 the text): the goals of the `ObjectivesOwned` and
`ObjectivesKilledIt` groups whose `DisplayInHUD` is true or not authored; a race its own two lines `ID_OBJECTIVE_DEATH_RACE_OWN` / `_KILL` (with
KilledItTime); an Own the Spot (only on the map, it has no poster) `ID_OBJECTIVE_BEAT_SCORE` with its two scores. Nothing at all for contests, 1-Ups, lots, lessons and the demo
(global field 858D73CD6085C8EC, `Mission.IsObjectivesEnabled`). Killable (827CDA70) = a race, or a challenge with a Kill It list. Port:
`MissionHost::goal_rows`, `Mission::poster_goals / own_line / kill_line`.

**The map's details** (rows 82648908 / 82648468, action 82648AB0): "Sign up" (an Own the Spot "Play OTS"), "Teleport" (not for an Own the Spot or
an anywhere photo or film, 37 / 39), "Pick Teammates" (a challenge with `Teams`, not Goofy vs Regular). A team challenge that needs more
teammates than are unlocked has only "Teleport"; so has a location. "Sign up" (82648C28, 82649710) goes to the challenge's place and STARTS it
there, without its poster; only an Own the Lot (52) opens its poster. From the Completed tab a challenge with a Kill It goal first asks
`ID_OWN_OR_KILL_IT_REPLAY_ATTEMPT` (popup 304): "Try owning it" / "Try killing it"; a race (19) never does and starts to be owned. The answer is
what `Challenge.IsReplayingChallenge` / `Progression.GetDesiredReplayType` say until the challenge ends, also over a Retry. "Teleport" only
travels. HOST: the map's lists are made again when the pause menu opens and something in them has changed.

**The poster's menu** (825ED410; rows 825EE890 / 825EEA68, shown only when there is more than one): "Start Challenge" and, under the same rule
as on the map, "Pick Teammates". A on the first starts, and does nothing without enough teammates (825EE7A8); A on the second opens the
chooser (state 30, on the map 22). There A takes the highlighted teammate (one already taken is greyed out, 825ED218 / 82646D18), B gives the
last one back or leaves; with every place filled the poster or the details are back. The challenge does not start by itself. Without a choice
`teammate_01` and `teammate_02` come along (8256D4F0, set again every time a poster or the details open). Sounds: records challenge_accept,
challenge_decline, core_a_button, core_b_button. HOST: after the chooser the menu stands on "Start Challenge" again.

**Goofy vs Regular** (`IsGVR`, only street_indu_03) has a list of three pros for each stance instead of `Competitors`: goofy 59256683F52EC31E
(Busenitz, Kalis, Koston), regular 28A62C38AF3D1420 (Cole, Reynolds, Lizard King). The player's two teammates are drawn from the list of their
own stance (8256D4F0), the opponents are all three of the other (8256D970); `Competitors` (Szafranski, Barbee, Cole) only says how many ride. It
still needs two unlocked teammates. Port: `challenge::kGoofyTeam`, `kRegularTeam`, `ChallengeBridge::ai_character`, `side_mate`. HOST: the pair is
drawn after each run instead of at each poster.

**A skater's name** (`Online.GetSkaterName` 828464C8, filled by `PlayersBackEnd::UpdatePlayerName` 824FF158): the player's profile name; a
teammate's TeamData name; a pro the text of their `ai_characters` record, field B95F05E301B01FFB ("ID_COMMON_DANNY_WAY"). Port:
`challenge::Competitor::name` (posters), `ChallengeBridge::character_name`.

## 58. Signing up (2026-12-24)

**The manager** (`ChallengeSignUpManager`, update 82D531A0, state at +8472): 2 / 3 the prompt is up and signing up is refused / allowed, 4 / 5
D-pad up was pressed and the sub-controllers are asked whether they are done, 6 the poster, 8 / 9 accepted, 10 / 11 declined, 12 the challenge
starts, 13 an auto sign-up waits until it is allowed. The names in the symbol table are off by one function here: SELECT (D-pad up) is
82D52D68, ACCEPT 82D52B60, DECLINE 82D52C98. An Own the Spot (type 9) has no poster: after the select it is accepted at once (82D5354C).

**A sign-up that opens by itself** (82D52E58 `SetAutoSignUp`: thirteen of the story's scripts, "More Activities" 825F18B8, a lot on the map 82649958):
once signing up is allowed and no progression graph runs, state 13 selects the challenge as D-pad up would, and every type but an Own the Spot gets
its poster, also an anywhere photo or film (37 / 39; only the map starts those without one, 82649710). It stands before the game's own view when
the challenge has no sign-up camera (A972EAEFC6C106B6). **The poster's black:** opening one asks the fader for black, reason 1 (825EE0D8, a lot's list
825EE270); the page is pushed when the screen is dark (825EE160) and takes the black back when its movie is there (825EDCE8), so it comes up out
of it in 0.83 s. The record challenge_signup is heard as it begins, before the black. Port: main.cpp `dark_for_poster`, `poster_due`, `poster_black`;
`EntryController::open` lets a challenge without a place open. HOST: only the sign-ups that open by themselves and a lot's list from the map have the
black; D-pad up at a sign opens its poster at once, and a trip to another world has its loading screen at once, the black after it.

**When it is refused** (`IsAllowedToSignup` 82D53058: every sub-controller is asked): in a scene (82552A70), while a guard chases the player
(825616B0, `ChaseIsOn`), in a bail (82568FA8), in a world change. And while a challenge runs there is no sign-up at all. Port:
`MissionHost::set_signup_allowed` (an arrow in the state "chase" over anybody; WipeoutGround / Teleporting), `nearby_signups()` empty over a
running challenge. (Before, D-pad up inside any sign-up after a Retry or in an anywhere photo or film opened a poster nobody could see, and
the game stood still until B.)

**The prompt** (`SignUpHUD` 82665E88, states of the movie `hud2/actionoverlay2`): 1 "Sign up" over the title, or over "Multiple Challenges"; 5
"Activate Spot" over the title, for one Own the Spot; 2 a walk-in teleport's title alone; 6 "Please Wait" over the title while it is
refused; 4 a prop to grab. Port: `MissionEntryModel::prompt`. The park's own teleporters use state 2 too (INFERRED).

**Several at one place** (82665DA0, 826660F0): D-pad up asks "Please select a challenge:" with up to four titles; B leaves. In the story that
is hom_indu_04 / hom_indu_05 (the same place) and film_indu_02 / photo_indu_02, and the edges of a few more zones.

**A walk-in teleport** asks "Are you sure?" under its title (stategraph `teleport`, state wait_for_confirmation; No is the first row).

**An Own the Lot's sign** (type 52, 825EE270) is a list of its games: the poster's state 10. 825EED48 sorts the lot's `OnlineFreeSkateActivities` by
kind (global data 85D6B2C6AE61DD8B; the lot's own order within one kind) and puts a heading in front of each: Accumulation, Gap Challenge, Tag the
Spots, Solo Shot, Survival, Trick List (825EE3E0, table 8302CAB8). A game that is owned has the "owned" icon; the menu always begins on the first
game, done or not. A (825ED410) brings the game's own poster with its goals and rewards (state 20), B there goes back to the list, and A there
starts it: the lot's sign-up is given up for the game's (825EE188, 82D52B60). B in the list declines, with the lot's own line. Port:
`MissionHost::lot_rows`, `lot_choice`, `MissionEntryModel::lot_games`. HOST: `accept_selected` without a pick (the headless checks) and `restart` of a lot
take its next game to do. The page's menus take the D-pad and the left stick with their repeat, as every front-end page (input.cfg).

**What is heard** (`ChallengeAudioManager`, table 82327C6C). D-pad up 82D54738: the `fe` record `challenge_signup`. On the poster, when the
FadeIn behind it is over (825ED368, about 1.1 s; so not for the types that are not moved): `challenge_screen_amb` and the global record's line
C1DAC73C643641E5. A or B stops every voice (824A4EA0), then the line A395EE23289D5D92 (accepted, 82D54860) or 7FDD51505C384C8E (declined,
82D54900). A tSpeechInfo is the character (32 bits) and the line's number (16 bits); character 104 or number 0 says nothing. 22 posters
speak: the photographers (37 Burnette, 38 Atiba, 26), the camera man (40) at Movin' On Up, DIY Skate Park and the park lessons, a pro at
film_indu_05 (14) and ftl_indu_02 (25). Turned down: the challenge's own pro or photographer (line 1703), the camera man for a film (801),
Coach Frank for a lesson (5706). Port: `missions::Mission::{poster_line, accept_line, decline_line}`.

**Not in the port:** the fade to black and the move to the start before the poster opens (82D55BF0 at the D-pad up; so in TU3 a declined
player stands at the challenge's start). The port moves the player at the accept.

## 59. Own the Spot: what counts, and what is on screen (2026-12-22)

RECOVERED from the graph `ownthespot_shared_mlui`, the 25 records and TU3; "was" = the port until this date.

* Targets: `ObjectivesOwned[1].PointRequirement` and `ObjectivesKilledIt[1].PointRequirement` (Planter Madness 1000 / 1500). One line is one
  score, never a sum; no time limit. The current goal is Own, then Kill, then a friend's score, then the personal best.
* A line counts when it lands without a bail in the spot's volume (`EnteredVolume` 82C65438) AND began while the objectives were judged.
  Group +68 is the judging flag (82C61500 -> 82C6CF90); OnSequenceBegin 82C71E28 -> 82C6DA68 and OnSequenceComplete 82C71E80 -> 82C6DB50 are
  skipped while it is 0. A mode-5 objective goes Enabled -> Active at a begin (with the volumes the skater is in, 82C75960) and back to
  Enabled at the end, bailed or not. The graph turns the flag off outside the area, during a bail and for 0.5 s after a line that was too
  low. Was: any line that ended in the volume counted, wherever and whenever it began.
* Points: the objective's points script (every spot: IsSequenceNewlyCompletePoints 82C652A0) banks the line (82C6F2B8). Under the target:
  cMsgDidNotGetEnoughPoints; the graph keeps it as the personal best when it is one, and resets the group.
* The score is a whole number (PARTY_PLAY.md section 3).
* The score panel has two rows (PARTY_PLAY.md section 15): "Target" score / current target, "Personal Best" score / best. Was: the second
  row overwrote the first, so the target was never shown.
* The objective box: `Objectives.ChangeObjectiveText` 82C61010 replaces the objective's text (+1292) with "Own the spot", "Kill the Spot",
  "Beat your Personal Best" (or "Beat Your Friend's Score"). Was: not acted on; 14 of the 25 records have no text of their own, so their
  row was empty.
* Discovery 8255BD38: entering `OTSTriggerBoundary` with discovery allowed and no challenge running sets the spot to Discovered and +8496;
  the manager's update 8255BC28 then shows ID_EVENT_SPOT_FOUND ("Spot Found") as a green central message without sound, 100 lower while the
  sign-up prompt is up (8255BCB4..BD08: the sign-up manager's state 3, or a list of sign-ups). Was: found silently.
* ots_indu_02..05 have activation mode 0: always live, no seeding. A low line's reset (82C6F430 -> 82C73EB8) empties the entered list and
  82C73FC8 does not fill it again, so the player has to leave the volume and come back before a line counts. The port does the same.
* Open: TU3 drops a volume entered while the flag is off; the port reports it when the flag comes on again. Only ots_indu_02..05 (mode 0,
  always Active) could tell. `ots_ind_01` is an unplaced leftover without volumes.
* Check: `skate3_challenge_bridge_check <data> --all --only ots_` (ctest challenge_bridge_own_the_spots).

**Its first line is a clean one.** The set-up (`ownthespot_shared_mlui/setup`) calls `ChallengeManager.SetResetScoring(true, player)`
82844648: byte +118 of the player's scoring row, which `RunPhysicsJobs` 8275F1E8 hands to the scorer once as the external reset bit
0x02000000. A line begun before the sign-up does not count. RECOVERED; no other graph calls it.

## 60. The whole career walked without the game (2026-12-22): what stopped the story, what the save lost, what was never paid

`skate3_career_walk <data>` (tools/deck_viewer/career_walk.cpp, ctests career_walk_*) plays one career from the first action to the
last through RetailCareer + MissionHost: only what the career offers is started, every challenge is won, nothing is forced.
`--yes`, `--killed`, `--no-dlc`, `--order reverse|N`, `--reload N` (save + load every N challenges and quit at every popup, compared
with a career that never was), `--rewards` (every challenge's payments against its records).

* THE STORY STOPPED for good after "leave Skate School?" was answered Yes (14 challenges played, 244 never offered).
  tut_sksc_basic_stategraph/prompt_skateschool_exit/hudyes (Lua E78B9B3C8291D9E7; public_school's 032f8d8b the same way) looks the next
  challenge up with Attrib.RefSpec(Attrib.ClassName.challenges, id). TU3 adds the global `Attrib` for the progression Lua only
  (0x827CF370: RefSpec = 0x82649118, ClassName.challenges = hash64 of the class name); the port did not have it, the handler
  stopped in an error, the graph never reached `complete`, and the queue (one graph at a time) waited for it for ever. RECOVERED, fixed.
  The same handler then calls Teleport.TeleportLocalToWorld(Location, World.Name, true) (0x82D5C948) and SignUp.SetAutoSignUp: Yes
  takes the player out of the school to the next challenge's poster. The port only logged it; it is now applied as an Events type 8
  teleport (RetailCareer).
* The Monster contest (vert_skp5_01), activated by milestone_final, could not be signed up for: its World is dist_megapark, its
  Location vert_skp5_01_sign_up_univ_01 stands in University, and the port wanted both in one world. TU3 places the sign-up by the
  locator's name (0x82D54110). Now Mission::signup_district says where the poster is, and accepting it loads the Stadium (the
  World switch of 2026-11-19; the loading presentation is INFERRED). It was the only challenge of that kind. (Until 2026-12-29 the
  accept ended the game while the Stadium loaded: the arrival put the player at the challenge's sign-up, which is not in that world,
  and MissionHost::teleport_to threw. Now the scene starts at the park's own spawn and the contest's scripts place the player.) With it
  stadium_contest_complete and monster_achievement_complete can fire: the last two actions of the story.
* 59 challenges are never offered, by retail's own data: no progression graph or used group names them (the dominations but
  dom_univ_01, the 1-Ups but the first of each district, *_ind_01, tut_school_01, hom_pool_b / hom_pool_c members ...). They are the
  online / free-skate and test entries. Walked: 199 challenges played, 205 actions fired. Never fired: branding_level_10_complete
  (its trigger is kind 5, a cash balance of 250000; the whole career pays 23750 for Owned) and 73 records nothing in the career
  activates (the press, public, gpmm and dwgh demo careers and the empty parent records).
* Board sales were too low, so milestones came late. What an Own the Lot pays for itself (0x827CDDD8 on the lot, after its last
  activity) and everything a DLC challenge pays never reached the save, and the save's totals then replaced the live ones. Owned
  walk: 2124750 boards instead of 1388750 (base game alone 1669750 instead of 1378750); 50000 of them are the Monster contest's.
* Order of evaluation (RECOVERED): ActivateAction 0x82C1BF50 puts the action at the list's HEAD; a payment evaluates the cash
  actions (0x82C1C498: kinds 4, 5) before the board sales are added, then the board-sales actions (0x82C1C2A0: kind 0).
* `new` (ChallengeStatusData +96): 0x82C1D7D0 adds an offered challenge, 0x827CD038 takes it off when it is started (and its lot).
  The Challenge Map's row icon is "new" for it (0x826481B8), and it stands first in its group (CHALLENGE_MAP_PANEL.md 5).
* Rewards, all 678 challenges with records: abandoned pays nothing; Owned pays block 0x047ED7FFBB024AB8 once; Owned -> Killed pays
  block 0x67699C4B88712759 once; Killed at once pays both; a replay pays nothing and an Owned replay leaves Killed. 0 wrong.
* Progression natives: UnlockTier, UnlockTeammate, MilestoneEarned, Show101, ShowYesNoPopup, AllowDiscovery, career photos and now
  Attrib.RefSpec / TeleportLocalToWorld act. Without effect: Achievement.GrantAchievement (Xbox LIVE), SkateFeed.SendMessage (the
  online feed), Progression.HideScreen / UnhideScreen (0x82838628: the fader held black around the billboard cutscenes),
  Discovery.SetDiscoveryStatus (only dwgh_starting_stategraph, which nothing starts). The brand tiers: section 75.

## 61. The scenes of a first sign-up (2026-12-24): the Own the Lot ambassador, the contest series, every lot's own

`challenge_global_data` field 96A46E5F831631C6 is a list of presentation events (all of type 5, a cutscene) that belong to the first
sign-up of a challenge. RECOVERED:

* ChallengePresentation.ActivityHasSignupPresentationEvents(self) 82856F70 -> 8255CAA8: the list is not empty and Discovery does not have
  the challenge's name as SeenIntro (2). street_univ_01 and vert_univ_01 share ONE name, "contest_intro" (its hash C816E7143CB9F8E3 stands
  in the code beside the two challenges' own), so whichever is played first shows the scene.
* AddSignupPresentationEventsToGroup(self, group) 82856FE0 -> 8255CB68: the events go into the group, the name is set to SeenIntro. The
  career's save keeps it with the spots' (cChallengeDiscoveryManager).
* Who asks: contest_shared setup_code (single player; before the contest's own introduction, nis_overview waits for the group) and
  freeskate_ol* show_nis, for the PARENT lot: the lot's first game shows them and goes on at once. In TU3 the cutscene has the game
  paused, so that game's one second at the start does not count down before the scene is over.
* Data: street_univ_01, vert_univ_01 "07_Street_Tranny_Series" (Cuz, Seb, two skaters, 29.5 s); otl_univ_01 "05_Meet_OTL_Ambassador"
  (42.2 s), then "otl_univ_01_intro"; every other lot a flight over it with its own name (otl_mmcp_01 "maloof_otl", otl_bbx_01
  "blackbox_otl"); a lot without one inherits "dom_intro" from own_the_lots. DLC contests and lots have theirs too.

Port: `Managers` binds both natives (they were always answered "no", so none of these scenes was ever shown), `Mission::signup_scenes`
lets the district load the cast while a scene is still due, and `Runtime::timers_held` stops the graphs' timers under every cutscene of a
challenge, as TU3 does. HOST: in a career saved before this, a finished lot or first contest counts as shown.

## 62. The round minimap (2026-12-25, story audit)

`hud2/hudminimap` is the glass dial at the top right (1128, 110 of 1280 x 720); its script only shows and hides it (SetState 1 / 2; its
labels "hudintro" / "hudoutro" are asked for by nobody). The game draws into its clip of the type MiniMapComponent. RECOVERED unless marked:

* When. 826652B8: always in the career, never in Party Play, by Game Settings > Mini-map (+0x9E) in every other mode, in Free Play also by
  > HUD (+0xA4). A bail takes it away (StartWipeout 82774E88) until scoring is back (ReactivateScoring 82774648). A challenge whose HUD group
  has the component (6) decides over it (section 51): `contest_shared` hides it, `hom_challenge` shows it; the others leave main's, which the
  presentation events 16 / 15 hide and show (the lessons, at the goal that needs the screen). Not under a poster, a result card or a page.
* The middle is the skater; the top is what is ahead (82665388, once a picture, 30 a second): above 1 m/s its way over the ground,
  ahead = normalised(0.85 ahead + 0.15 way), else 0.85 ahead + 0.15 look (the board's nose, off it the hips'), not during a bail. The needle
  `north_pointer` (32 x 200 units) goes after that with the same smoothing once more (82665848) and points north.
* Icons (8268CB40): a metre is a unit, 0.629 of a pixel of 1280 x 720; 32 units wide. More than 71.2811 m away one stands on the rim, alpha
  1 - (distance - 60) / 290, and beyond its record's range (`fe_map_icons` 2CF25B33B439DDCD, 0 = 1000 m) it is not shown. The picture
  FCFE787CCF2F775E is a texture of `images/icons/minimap.rx2`.
* Between challenges: the ChallengeIcon of every sign-up and teleport of the world that can be used (8254DF70), but not of S.K.A.T.E., Own the
  Spot, freeskate activities, dominations, nor of a 1-Up without the map tag "Pro" or "Map"; and of every Own the Spot that was found
  (8255BAB8; owned ones too).
* In a challenge those are gone. The other skaters of a race and the one to follow are dots (8254E540; AI.SpawnAIAtLocation 8284A248 marks them
  by the challenge's global field B7D4C1528E49806D, true in the templates `races` and `follow_the_leaders` alone; the player never is one): icon
  "skater" in the skater's colour (824FF8A8), a team's in a team challenge. Presentation events 66 / 67 add and remove a named icon at a named
  place (the follow challenges' finish, "race_final"). A race adds its gates (`Map.AddRaceGate(volume, icon = "race_gate")` 82849B78, the one
  after next grey), the split it ends at (AddRaceCheckPoint, "race_spotgate") or the finish (AddRaceFinish, "race_final"), hides all but the
  next ones with `Icon.SetVisibility`, and the challenge's group draws the nearest `MaxMiniMapIcons` of the visible ones (local data, races 3;
  8254DB30, 8268DF68). A Domination adds its spots (section 77).

Port: `assets/src/hud_minimap.cpp` (the dial), `MissionHost::minimap_icons`, `ChallengeBridge::minimap_icons` / `minimap_shown`, main.cpp.
HOST: the middle is the board's place, the original takes the drawn skater's hips.

## 63. The team's photos and films are skated as the teammate (2026-12-25, story audit)

`challenge_global_data` 0AF3F024F18EAB9D (Int8, 8255B238) is the teammate a challenge is about: photo_anyw_N1 / N2 and film_anyw_N1 / N2 = N
(1..4), the four photo_anyw_0x / film_anyw_0x = 0, the player; no other challenge and no pack has it. RECOVERED:

* The skater. A sub controller of its own (vtable 822FF828, built at 825503BC). Accepted (82568660): with N the player is unloaded
  (Character::PlayerLoaderImpl::Unload 827D8BE0) and loaded again from Create-A-Skater record N (827D8810, loader +32 = 1, +104 = N); a slot
  without a skater gives a stock one. The challenge's state graph waits for it (ready? 825686F8, asked by 82BD0E98). ApplyPlayerAttributes(N)
  827D8450 brings that record's trucks, wheels, stance, style, posture and gestures. A Restart keeps the teammate (RestartMainChallenge 82BD2008
  has no such step). When the challenge ends, finished or left, the same way back to record 0 (82568740), the pause menu and the backpack off
  (StateManagerFrontEnd +130) until the player is themselves again.
* The texts. FEBackEnd::Init 824FDFC0 registers the localizer type TEAMMATE (824FEAB8): the name of teammate N in the team's record, the text
  "ID_COMMON_UNKNOWN" for 0 or a teammate who is not signed. It stands in exactly these 16 descriptions ("Get a photo of {0:TEAMMATE} and Reda
  will get it put up."), which are formatted with N alone (825C2018, 825BC368, 826448D8). FormatString 8290C9A0 hands its arguments to the indices
  a text uses in rising order: "{3:TEAMMATE}" takes the first and only one.

Port: `Mission::teammate`, main.cpp `skate_as`, `MissionHost::described` (the map's row and the poster). HOST: a load of the same place each way (as Resume Career's), the
way back before the story goes on.

## 64. The session marker and the LB quick menu in a challenge (2026-12-25, story audit)

RECOVERED (SessionMarker::Update 8289B358 every tick, PlayerUI::UpdateSessionMarker 82898FC8; the keys are `challenge_local_data`'s, inherited, a
missing one counts as false):

* Setting. 8289BA10: `AllowSessionMarkersToBeSet` of the running challenge, and no `DisableSetSessionMarker` of its graph or its events. False
  for the 1-Ups, races, follow challenges, dominations, film_indu_01..06, six Hall of Meats and every Skate School lesson but 04 and 07. The
  refusal has a sound (B602918C), the same as in free roam.
* Using. 8289BAE0: 91506D129D7148B7 (false for the 1-Ups, races, follow challenges, dominations and those lessons), no graph override, and
  DD99F44939E70AF9 or no wipeout: in the films nobody gets out of a bail by the marker. A refused use is silent.
* The end. CompleteChallenge 82D573D8, finished or left: with 533BAABDFE3B8A70 (false for films, lessons, gotos and the park challenges) the
  marker is gone, by the message of `SessionMarker.ClearSessionMarker`. It empties the replay buffer as well; HOST: the port keeps it, so the
  finished run can still be opened in the replay editor.
* The Challenge Map's teleport and "Sign up" (82649958) put a new marker where the player arrives.
* The LB quick menu (82668BD8; input gate 825EBFF8, the byte of section 49): shut under the OWNED / KILLED crest, while the 3-2-1-GO has time left,
  while a sign-up is answered, and whenever the pause menu is off. Its two marker rows go grey with the rules above (82667F90).

Port: `ChallengeBridge::marker_set_allowed / marker_use_allowed / quick_menu_allowed`, main.cpp `marker_step`, `mark_at`.

## 65. Where a challenge's end puts the player, and a park that is as it was (2026-12-25, story audit)

RECOVERED (`cChallengeTeleportManager`, vtable 823279D8; the fields are `challenge_global_data`'s, inherited):

* The end place. CompleteChallenge 82D554E8 -> 82D553B0: with `EndTeleport` the player goes to the place 89ADD2C42D6D58AE (a world's collection and a
  locator), on foot (82864628), when the challenge was won, and with BD75A7E5CE4A6560 also when it was lost or given up. That is before the rewards and
  the story's own teleports. A loading screen only when the place's surroundings are not loaded (82864C40), else at once.
* The world loaded anew. With E9FB885383E71486 giving the challenge up loads its world again (82864DF8), with 14B9CB1A659C5417 every restart and retry
  does (82D55548, `restarted` of the graph follows): every piece the player moved, placed or removed is back.

Thirteen challenges have an end place, no pack's:

| challenge | world | locator | also given up | world anew |
|---|---|---|---|---|
| ftl_univ_02, photo_univ_08, photo_univ_09, film_univ_05, film_univ_06 | dist_university | `<id>_end_locator_01` | no | no |
| vert_skp5_01 (the Stadium contest) | dist_university | `vert_skp5_01_end_locator_01` | yes | no |
| film_univ_09 | dist_startpark_progression | `tut_univ_01_end_locator_01` | no | at a restart |
| film_skpk_univ_01 | dist_startpark_progression | `tut_skpk_univ_01_challengelocator_01` | yes | given up, at a restart |
| tut_skpk_01 .. 05 | dist_startpark_tutorialsignup | `tut_park_0N_challengelocator_0N` | yes | given up, at a restart |

Port: `Mission::end_place`, `Mission::fresh_world_on_restart`, `ChallengeBridge::take_end_place / take_fresh_world`, `RetailCareer::end_at` (the first
step of what follows a challenge), main.cpp `fresh_park`: the park's own layout again, in place and in the dark, with its locks and undo history gone.
HOST: a second of black for the move in place; the way back from the Stadium is an ordinary trip and ends on the board; the session marker stays where
the original clears it with a loading screen.

## 66. The park editor and the object dropper in a challenge (2026-12-25, story audit)

RECOVERED (825C79E0 entering, 825CB440 leaving; `research/park_editor/entry_exit.md` 2.6 and 3.3):

* Entering the editor while a challenge runs puts no start marker piece into the park, opens the catalogue on its sub categories and leaves the
  buttons to the challenge's own filter (events 55-57). The cursor passes loose props by, unless the challenge's local data say 17D8F0E3E507C280:
  only tut_skpk_02 "Connect the Pipes" does.
* Leaving it puts the player and the session marker at the challenge's own place, the location 2995EDD8B9A656CC of its local data (tut_skpk_01
  `tut_park_01_spawn_indicator`, 02 .. 05 `tut_park_0N_spawnpoint`, film_skpk_univ_01 `tut_skpk_univ_01_spawnpoint`), without one at the park's start;
  never at the spot under the editor's view. The park's start is not rewritten.

* Start inside the editor asks Restart Challenge / Quit Challenge (825C91F8, B closes it), and the answer once more. A park lesson lets B leave only in
  its last step, so this is the way out of all the others (`research/park_editor/fe.md` 11.3).

Port: `Mission::editor_exit / editor_takes_props`, `MissionHost::dropper_exit / dropper_takes_props`, `ParkEditModel::challenge_question`, main.cpp's enter
and leave of the editor.

* Who may open it (82668EB8; the LB quick menu's B row is grey and does nothing otherwise). A running challenge only when its global data say
  `EnableObjectDropper`, and not between its events 60 and 61: DIY Skate Park and the park lessons. The career without a challenge once DIY Skate Park
  (film_skpk_univ_01) is completed, or at once with the store product CCF0003 (827CE400). Free Play always. The pause menu's Create > skate.Park row
  asks the same question (8261F850).
* CCF0003 stands in no pack's unlock files; its offer is the one shown for what the story still locks ("ed_prg"). INFERRED: "Time is Money"; the port
  takes that pack's `unlockall_00000000.big` for it.

Port: `Mission::object_dropper`, `MissionHost::dropper_allowed`, `RetailCareer::object_dropper`, `CrossbarFacts::skate_park_locked`. Not ported: until
then the original's pause menu inside a park is the career's, not the park's own (8261B1F0).

## 67. The places the story opens (2026-12-25, story audit)

(The clothes it opens in Edit Skater: `research/CREATE_A_SKATER.md`, "Locks and new marks".)

RECOVERED. Two pages ask what the player has been given (`UnlockablesBackEnd` 82503AE0: the profile's own unlocks, then the packs'):

* skate.Park > New Park (825D2B18): a lot whose `Unlock` {WORLDS, id} is missing shows a lock in place of its picture; A opens popup 0xBA ("The park
  you're trying to access has not yet been unlocked in your career ...", 0xBB when a pack that is there offers it), whose Yes is the store.
* The Challenge Map's Locations tab (map_filter `location`): a place is listed when its `fe_locations` record is `Unlocked` or its name is an unlocked
  LOCATIONS item (82839C38), a park when the `Unlock` of its world has been given (82839E50). Skate School's own record is never open; TU3 lists its open
  child `schoolstart`, the same place under the same name. `gamestart` (a second "PCU Library") is never listed.

| given by | New Park | Locations tab |
|---|---|---|
| film_skpk_univ_01 "DIY Skate Park" | Start Park | its two parks |
| milestone 2 (50,000 board sales) | Team HQ | Team HQ |
| milestone 3 (100,000) | | Maloof Money Cup, street course |
| milestone 4 (300,000) | Downtown Park | Downtown Park |
| vert_skp5_01, the Stadium contest | Mega Park | Mega Park |
| Time is Money | all four | all of these and the Maloof vert course, which the story never opens |
| the Black Box pack | | Black Box Skate Park |

Port: `MapLocation::unlock`, `MissionHost::unlocked`, `ParkSetupScreen::unlocked`; main.cpp asks the save's unlocks, then the packs'. HOST: only the career
keeps them locked, Free Play has them all (in TU3 the lock is the profile's, whatever the mode); the store does not open.

## 68. What the camera man, Reda and the announcers say by themselves (2026-12-25, story audit)

RECOVERED. A script asks for few lines; most of what is heard in a film or a contest TU3's audio system says by itself, from what the player and the
contest do. The rules with their addresses are in `tools/deck_viewer/challenge_reactions.hpp`; their thresholds are the record `aud_speech/default`
(data/db/skatercollections) and are read from it. A line is asked for by its number; whether it is said is up to the gates below.

| when | the announcers of the contest (host 35 Cuz, 36 Cyrus) | the camera man, Reda or the Skate Coach |
|---|---|---|
| a line is landed (one of its last four tricks is drawn) | over 200 points, once the contest has counted it: 443 the trick's name, 417 how good, 419 style | over 450 points: 101 |
| an air is landed badly | 427 | 1005 (Reda's photos) |
| a bail is over | 432 groin, 431 head, 471 the trick that failed, 347 off a rail or 422 | 818, 817, 716 hit by a car, 104 |
| a grind: 0.4 s, 1 s, over with 100 / 225 / 400 points more, the third rail in a row | 313, 314, 315, 348 | |
| a line with a 540 or more, a late flip, a finger flip, an underflip, a grab only tapped; the first two bailed | 451, 452, 454, 453, 456; 472, 473 | |
| a jump 1.96 m over its start (477: down on flat ground); its landing | 475 / 477; 476 / 478 | |
| off the board for 3 s, 9 s; running out a landing for 0.4 s | 320, 321; 479 | |
| a contestant falls within 12 m | 480 with the name | |
| every second | 414 nobody runs away with it, 499 the leading team | |
| 21 s of a round | 433 the sponsor (local data 3C660B69FEC6AE3D) | |
| the same leader for 18 s, 10 % ahead | 488 the player (by board sales), 489 a pro | |
| half of the clock | 496 how the player does | |
| the player climbs, jumps to the top, leads early by 35 % | 490, 487, 412 | |
| 70 % of a demo's clock | 440 by the points, 441 | |
| the leading team's best scores | 450 with the name | |
| the results page turns to the overall standings for the first time (not in a team contest) | 426 with the name, or 445 "no change" | |
| every 15 s of a challenge | | 713 the time |
| each second of a photo with Reda, until a replay has been shown | | 1002, 1014 |
| the pad untouched for five minutes; touched again | | 835, 837 |
| eight minutes in the city without a challenge (ftl_univ_03 done, under 100,000 board sales) | | Reda's stream 8533 |

* **Who speaks.** The announcers only in a contest or demo they host (`HostCharacter`). The camera man's lines (824ACD00): in a challenge only when the
  camera man (40), Reda (30) or the Skate Coach (31) hosts it, else always; the speaker is the host. Until "This Is How We Do It" (film_univ_05) is
  done it is Reda who films: every camera man line outside is Reda's.
* **The gates** (824A8C78, 824A75F0, in this order; `aud_speecheventtuning`): in a replay only with byte 48; the event's repeat time and the speaker's
  gap; the NotFollow list (other events the speaker said a moment ago); the probability; the speed window; the challenge types it is blocked in
  (D4332E21D03D7541); seconds of the clock gone (+40) and left (+44); byte 49 not in a team contest, 50 not in a round skated one by one, 51 not where there are points
  to reach. They hold for the lines the scripts ask for too. So the camera man says nothing about tricks in free skate, contests, races, Own the Spot,
  Hall of Meat, 1-Ups, lessons and the Anywhere photos and films: 55, 32, 19, 31, 52, 9, 39, 0, 8, 15, 37 are blocked.
* **One voice per speech project** (TU3 has a SpeechInstance for each): the camera man and a skater can talk at the same time, two camera man's lines
  cannot. A line cuts off the one being said only with the interrupt bit and a higher priority (824A73F0).
* **The words of a script's line** (824AA378, 824ACBC0). 702 "try again" has parameter 2 = 4 and 705 "you did it" the script's number: without them no
  sentence fits, so in the port both had always been silent, in every film. 498, a team contest's round: parameter 2 = the leading team's bit, parameter 3 = the round's; the port had
  the round in parameter 2 and named a wrong team. 425 / 426 / 403: the round's bit. The team's bit: 1 for the player's, `1 << (n - 1)` for the other
  (local data BD6238F76B018F7A); Goofy vs Regular has 9 and 10, by the player's stance. 403, the start of a round, also makes one of the skaters
  there taunt the player (line 400, 824F8248, chosen as in section 70's scenes: three times in four a pro where a teammate could speak too). A teammate cheers instead: the
  living world's `414_Team_Start` for 400, 912 for 910 (824A50D4). The port had only ever let a pro speak, and in a scene the teammate said the rivals' 910. HOST: only the
  challenge's own skaters can be drawn; the original draws among all who are out skating.
* **The pros of the story's 1-Ups** (lines 1201 to 1231, `PlaySkaterSpeech(index, id, n)` -> 824AC050) have a third parameter, `1 << (n - 1)`: 1205 how far
  the player leads, 1207 / 1215 / 1216 how hard the score is to beat, 1223 the letter just given; with n = 0 nothing fits and the pro is silent. The port left it out and
  drew one of all of them, so a pro could call the "P" when it was the "1". The script (`end_round`, c912346544) compares the number of letters with 1
  three times: only the first letter is ever called out.
* Points to reach = the first round's C8ADFE5CD4E0E26B (demos). Which sentences of 426 fit a round: the local list FC19949149740049 (six contests; the
  others never say the leader's name there).

Port: `reactions::Reactions` (fed once per physics tick by main.cpp `react_to_play`), `ChallengeBridge::speech_facts`, `spch_speech::Gate`, main.cpp
`speak_challenge_lines`; ctests `challenge_reaction_rules`, `challenge_voice_lines` (`skate3_spch_check <data> --reactions`: the lines against the banks), and
the VOICES row of `challenge_bridge_check --props`.
HOST: over a cutscene only its own take's lines are said (section 70), over a replay what byte 48 lets through; a line of its own waits for a stream of nis.big; pros are found by the banks'
names; the taunt is one of the contest's own pros, never a passer-by. INFERRED: "the pad is used" = a button, or a stick or trigger over 0.24.
Not ported: the song the announcers name (495), what is said when two skaters crash into or shove each other (117, 118, 423, 474; 718, 335, 336, 346), message
F3C5F35C "win speech" (sender 8283FE08).

## 69. A challenge's own songs (2026-12-26, story audit)

Section 42 took the scripts' `ChallengeMusic.PlayMusic` calls for all there is, so every challenge but contests and races kept the world's music. The start of a
run also reaches the music by itself: `Challenge.NotifyChallengeRunning` (82840600) is TriggerMissionMusic(11, the challenge), and the end page's Continue and
Quit are trigger 12 (825F13F8). The bridge had only logged the first ("not acted on").

It also ends what the camera man or an announcer is still saying about the start (8248B918 sets the AudioSystem's +941, 82485588 then calls
`StopAllSpeechOnInstance(1)` 82C5F1F8), where local data D35023F4C43A6421 is on: all contests, ftl_univ_02 / 03, photo_univ_08 / 09 and film_skpk_univ_01.
A line the same handler asks for afterwards (a contest's elimination round) is said.

RECOVERED (MusicSystem = `*830CFDE4`, AudioSystem = `*830CFDC4`):

* **What a challenge plays** = its local data `44754347A934FDCD` (AudioSystem +1048; 0 without a challenge): **3 songs of its own** (221 records: films and photos,
  1-Ups, the story's Halls of Meat, Own the Spots, the Skate School's lessons, and the battles and dominations of Party Play), 1 a contest, 2 a race, else the
  world's music goes on (follow challenges, the lots' games, the park lessons, film_univ_09, film_skpk_univ_01, film_anyw_02, 1up_bbpk_01).
* **Only with World music** (+1204 = 4). In the Music Player's mode the player's songs go on in every challenge, contests and races included (ChallengeTrigger
  8249E1E8 and RaceTrigger 8249E498 begin with the same question), and Off stays silent. The port cut the player's songs in contests and races.
* **8249B9A0, every update.** The type becomes 1, 2 or 3: the world's song fades out (8249B668) and goes on unheard. It leaves 3, or a stop was asked for:
  the fade, 2.5 s of silence, then EnvironmentTrigger = a new world song. The fades are three aud_music records: `dj_delayedfadeout` ...F916CF25 (from the
  world's song), `challenge_delayedfadeout` ...ACABBA8A, `photo_delayedfadeout` ...E3CE9B5D (types 37 and 38): a graph over 1.0 / 1.0 / 0.4 s that reaches 0
  at 7/8 of it, near linear.
* **The run's start** (8249FB70): state 9 with a song of aud_playlists `challenge_playlist` (46 songs, shuffled); a song that ends is followed by the next
  (8249FCF0). A Retry or a Restart keeps the song, but for the pause menu's Restart in the Skate School's lessons (local Bool `BEAFE2539CC67A68`): the next run
  has another. Volume type 7; SFXObj_Music input 9 (824D1208).
* **How loud each kind of music is.** SFXObj_Music::ProcessUpdate 824D17F0 fills its volumes of the types 0 to 8 from the object's outputs 0, 1, 2, 3, 25, 4, 5, 18
  and 21 (outputs 6 to 11, 19, 22 and 26 are its low-pass frequencies): chase -5, race -11.1, contest -8.5, DJ -12.5, skatepark -8, the zones' lists -12, Music
  Player -10, a challenge's own songs -9, film replay -10 dB, all of them linear in the Music slider. The port took the type itself as the output number: right for
  the first four, 2 dB too loud for the zones' lists, and a frequency for the Music Player (the slider did nothing there) and the challenges' songs.
  A zone's list with channel map 4 (`all_licensed`, `deerman_playlist`) is a skate park's, type 4 (GetMusicVolType 824A02E0): 4 dB louder than the port had it until 2026-12-28.
* **A contest's songs** come from the list its record names, `874EC914B4D34708`: `contest_playlists` in all 29 (the same 46 songs, 12 of them at another
  loudness). The port took `challenge_playlist`.
* **A contest's end.** Its last state (`complete` 81c5c1f052) plays `ChallengeSFX` ContestUnload: PlayMissionSFX 8248AD20 case 5 stops the crowds and is
  CHALLENGE_EXIT, so the world has a new song at once. The port waited 3 s more.
* **A contest's Restart and its best moments** (2026-12-28). Restart (8248B7D0) raises the MusicSystem's +1621 = SFXObj_Music input 8: the mixer takes a contest's song,
  and no other kind of music, to nothing within a second, and the next round's start brings it back. A race's song stops at once (CHALLENGE_OVER). Under a contest's
  highlight reel (CheckForContestReplay 8249FA08: a scene of the recorded run with a contest loaded) plays the last part of the round's own song: event 0x437F4CB, `replay` =
  the song's number, a start marker of ipod.mpf's section 2, 36 to 148 s long and so longer than any reel. Then it stops, with +1621 again. The port kept the song
  going after a Restart until the countdown, and had silence under the reel.
* **Restart Song** in the LB quick menu (8249C168) starts the same song again, with World music too. The port took a new one.

Port: `MusicSystem::mission_music`, `mission_running`, `mission_restarted`, `stop_mission_music`, `contest_replay`, `loading`; `ChallengeBridge::music` and its triggers 11, 12 and -1; main.cpp's
music block. With music Off a film, a loading screen or a replay brought the music back (`resume`): not any more. Tests: ctest `challenge_music`
(`skate3_music_system_tests`: the real lists and songs on the silent output) and the MUSIC row of `challenge_bridge_check --props`.
HOST: the fades are linear and without TU3's distortion; a contest or race left before its countdown has the world's song back at once (TU3: silent until the next
one). The Retry of a photo without a magazine page brings another song too (section 37). Not ported: Continue in
ftl_univ_03 fades a DJ zone's song (8249BB00). Party Play keeps the world's music: its host has no bridge.

## 70. The sounds of a cutscene (2026-12-26, story audit)

A camera take has its sounds on two channels: 32 "speech" (command, who, id) and 33 "post" (command, id), the scene's sound track, whose speaker is always 99. The first
look at them (section 18, 2026-11-15) had it that a recording is found by its id alone, that an id without a file in nis.big is silent in the game too, and that an
event which is only queued sounds. None of that is so.

RECOVERED (AudioSystem's vtable 822FBE30: +104 load / +108 play a track, +116 load / +120 play a line; AudioSpeech = `*830CFDDC`):

* **Command 2 plays, command 1 only loads** (what stands at time 0 before the scene starts, 82826C98; the rest on entering its interval, 8268B108 / 8268B838).
* **A recording is found by who speaks and id** (824A63F0), the scripts' lines included. Asked for, but recorded by nobody or by somebody else, so silent: the
  pros' (39, 5000) in Win_Med_3_EnergeticWin (the port played Coach Frank's), the host's 5001 in photo_univ_07, the coach's 5033.
* **The sound tracks of the race starts, the celebrations, the team introductions, the billboards and the spots' own scenes are in `data/audio/post.big`** (38
  streams, 9100 to 9138, headers in `postresident.big`; 1, 3, 5 or 6 channels). The port never opened it. The story scenes' (99_50xx to 99_63xx) are in nis.big.
* **A track ends what is being said** when it is loaded (824A63F0 stops the speech streams 0 and 1), before the scene is on show. The scene's end stops its
  recordings (824A6850); a line of the speech projects is heard out.
* **Who says what** (82482E28, in this order). Speaker 0 with line 7257 has the challenge's own line, local data `E217420CB92B15D8` (AudioSystem +936), or none:
  `dom_intro`, the introduction of every team contest and of two team races, asks for 7257, which is street_univ_02's. Speaker 0 is the challenge's host. An id
  below 5000 is a line of the speech projects, as if a script had asked for it.

| team contest | the announcer's line | | team contest | the announcer's line |
|---|---|---|---|---|
| street_dwtn_02 | 36_7320 | | vert_dwtn_01 | 35_7331 |
| street_indu_01 | 36_7279 | | vert_dwtn_02 | 35_7336 |
| street_indu_02 | 36_7285 | | vert_indu_02 | 35_7301 |
| street_univ_02 | 36_7257 | | vert_univ_02 | 35_7270 |

* **The lines of the speech projects**: 491, the announcers' cheer in a celebration (in a race's, which has no host, nobody's), 901 "race chat" at a race's start and
  910 after a race or a contest, twice in most scenes, by 39 = one of the pros there. 824F7708 takes it from the second to the fifth skater of the scene, never the
  first (the winner; on the grid the player): three times in four a pro (speech characters 1 to 29) where there is a street voice (89 and up) too. A teammate has a
  street voice by its place in the team (characters_marquee `337CF781F31C8877`) and gender: 90, 91, 92, 89 or 94, 95, 93, 96 (824A9DC8). The player never talks.
  The gates of section 68 hold; byte 48 is about replays, and a cutscene is none.
* **Two tracks have music in them** (aud_music `default`, list `DAAD323592F6A45D`): 6046 (the lots' ambassador) and 6059 (the contest series). With World music on the
  song fades out as they are loaded (8249C2D8) and the next one begins when the fade's 2.5 s are over, under the scene.

Port: `nis_speech::Bank` / `Scene`, `ChallengeBridge::scene_line` and `say_in_scene`, `MusicSystem::scene_track`, main.cpp's scene loop. Tests: `skate3_spch_check <data>
--reactions` (ctest `challenge_voice_lines`), the VOICES row of `challenge_bridge_check --props`, ctest `challenge_music`.
HOST: the recordings fade out with the picture; a contest's first scene leaves the world's music out until the contest has its own; no subtitles. INFERRED: the order of 3 and 6
channels (L, C, R, Ls, Rs, LFE). Not done: Party Play's own scenes are still without their tracks (its host plays them, PARTY_PLAY.md).

## 71. How loud (2026-12-26, story audit)

Every spoken line, every cutscene and every lesson played at full level into the mix, with nothing but the Dialogue slider on it, and none of the other sounds made room.

RECOVERED. In TU3 the voices and the music each have a sub mix of their own that goes at full level into the final one, so the volumes below are the balance one hears.
The first factor is an output of the game's mixer file (MixMapSK8.mxb, MAIN state), the second belongs to who speaks (UpdateVoiceInfo 824A7FA0):

| voice | mixer output | factor |
|---|---|---|
| announcers | SFXObj_Announcer 2: -9 dB | aud_speech `49AE841BE63F9EB7`: Cuz 1.1, Cyrus 1.25; at the contests of the Maloof park and the Mega Park (local data `F819DAE74AA347B5`) `60E0221FD3D6F04B`: 0.9, 1.0 (other languages have lists of their own) |
| the camera man's lines | SFXObj_CameraMan 2: about -5 dB, up with loud music | aud_speech `F0B826200D2E52A4`: the camera man 1.2, Reda 1.1, Coach Frank 1.0 |
| recordings (ids from 5000) | SFXObj_NIS 0: -4 dB | aud_characteristics `80EFBB04F0A8114F` of the speaker: Coach Frank 0.85, Terry Kennedy 0.43 ... 1.15 |
| the pros' lines (main cast) | SFXObj_NIS 11: -5 dB | aud_characteristics `D82E565ACD00AF80` |
| the street voices' | SFXObj_NIS 10: -12.2 dB | aud_characteristics `2087A3290483BB4F` |
| a cutscene's sound track | SFXObj_NIS, by the kind of scene (GetNISType 824E1950, GetNISVol 824E1868): story and Own the Spot -3, fly-through and a lesson's start -4, a win and a team's introduction -5, a race's start and end -7, the rest -6 dB | none |

All of them follow the Dialogue slider in a straight line. So the announcers were 7 to 8 dB too loud, the camera man 3 to 5, Terry Kennedy 11.

* **Who makes room.** While an announcer speaks the world's sounds go down 3 dB (Announcer input 0). A story scene, a pro's introduction, a race's start and end, a
  fly-through, a lesson's introduction, a win and a team's introduction silence the board (NIS inputs 0, 4, 5, 10, 13), all but the last also the Music Player's
  songs; a photo's scene takes 20 dB off the board, a film's 2 to 4 dB, a contest's best moments 2 dB off its song and 6 off the crowd, Own the Spot 3 off the
  ambience. In a contest the Music Player's songs and the ambience are 3 dB lower (Challenge input 1); the Maloof park's two have the announcers 2 and the songs 1.5 dB
  louder (input 6, local data `F80366582AB8737F`).
* **Slow motion is heard.** The Master object has the game's speed (input 4, from the rate of SetSimRate: 82DBDE48): at half the speed every sound of the world is half an octave
  lower and the emitters lose 6 dB. That holds for the lessons (30 and 45 Hz) and for the slow motion over the mega ramp.
* **The SFX tutorial_slowmo, _freeze, _pause and _off** of the lessons' presentations are no sounds: they set the audio state 8, 9, 10 and 7 (+1060, 82495B78), which takes 4.5, 5 and
  4 dB off the lesson's song and the ambience (Challenge inputs 7 to 9); in state 8 the board also gets the weight it has in a x3 line (Music input 3).

Port: `viewer/src/story_mix.hpp` (`nis_kind`, `story_inputs`), `spch_speech::VoiceLevels`, `ChallengeBridge::sound`; main.cpp `loudness` and the block before the volume sliders
(log line STORY_MIX). Tests: ctest `challenge_music` (the real mixer file), `challenge_voice_lines` (the factors), the VOICES row of `challenge_bridge_check --props`.
HOST: a pro's line is always a voice-over (TU3 lets some of them, 901 and 1201 to 1231 among them, come from where the skater is, and drops them when nobody of that name is there). Not
ported: the announcers' echo (output 5 of their object is the send to the reverb), the inputs of the replay editor.

## 72. Subtitles (2026-12-26, story audit)

Game Settings > Subtitles could be switched on, and nothing came of it. In Italian, Spanish and Dutch, which have no voices of their own, the game switches it on by itself.

RECOVERED. The box is `source/screens/main/subtitle` (a dark band and one centred text, up to three lines), which the root movie keeps over every page and under the popups;
`Subtitle.RefreshSubtitle` asks `Game.GetMovieSubtitleString` (825A55D8). The front end's side is FrontEndManager +320, two sources through `cMsgSetSubtitle`:

* **A cutscene's or a film's own list**: `data/fe/subtitles/subtitles.big`, `SubTitles_English/<the scene's or film's name>.sub` for 186 of them (67 of the story's scenes, all six films).
  Rows of 8 bytes, little endian: u16 tenths of a second, u16 -, u32 the text's hash (the localizer's: `SUBTITLE_NIS_...`; the hash of "NULL": the words go), the last row 0xFFFF
  (SubTitler 8263E268, Load 8263E368, Update 8263E6B0). While a scene or film is on, words stay until the next row; its beginning and its end clear the box (825EFE38, 825EFEE4, 825E0790,
  825E0AB8).
* **A recording that begins to speak** (nis.big, in a scene or by a challenge's script): the text `SPEECH_SCRIPTED_<its name without .snr, in capitals>` (82481FE8, 824A5490, 824A6728). 807 of them have
  one, Coach Frank most of all. It may hold pages: `[3000]for three seconds[5000]and for five`; without marks it stays 45 ms a character and one second more (825E0F60). When a script's
  line is over its words go at once (824A54D0). The sentences of the speech projects (announcers, camera man, street voices) have no texts.

With the option on the pros' name cards and the film's "Skip" prompt move up (`Audio.HasSubtitles` 825A2D78).

Port: `assets::SubtitleScreen`, `PauseMenuHost::follow_subtitles` / `say_subtitle`. HOST: in French and German TU3 shows the words of three films (attract, intro, Coach Frank's) with the
option off as well (`fe_movie` 2914BCA40BC7DE58), because it has not dubbed them; the port has English voices only and leaves that to the option. Leftovers, not read: the Danny Way pack's
three lists hold lesson 1's words.

## 73. The sounds of result pages, questions and menus (2026-12-26, story audit)

All RECOVERED from the front-end states' own code (`GlobalFEPlaySound` with an `fe` record). What a movie names itself (a list's `core_nav_*` and
`core_a_button`) was there before.

| Where | Sound |
|---|---|
| A result page opens (825F1F88, the end of `EndChallengeOptions::OnEnter` 825F0CE8) | a team's page: `contest_leaderboard` after a round, at the end `team_red_wins` when red's place is the better one, else `team_blue_wins` (a draw too). Another page: nothing with one player, `contest_leaderboard` for a round's table, else `contest_win` / `contest_lose`. Next and Previous make none, the page that is back after Highlight Reel makes it again, the photo picker has none |
| A question or notice (825EF440, movie sk8popup) | `core_popup`; A `core_a_button`; B, where it cancels, `core_b_button` |
| The pause menu (state 56) | see docs/rendering/PAUSE_MENU.md |
| Reward page (82650738), milestone page (82650450, 826504E0) | A `core_a_button`; a milestone page opens with `milestone_popup`. Only A leaves the reward page |
| Photo page (82617458, 82617FE8) | RT / LT `photo_choose`, D-pad `photo_bright` / `photo_contrast`, LB / RB `photo_saturation` (at the end of the range too), A `photo_pick`, Y none |
| Profile (8264C608) | B `core_b_button`, RT / LT `core_tab`, up / down `profile_career_scroll` |
| Edit Skaters (82651EE0) | B `core_b_button`, Y `core_y_button` on the cards, X none |
| Preset Skaters (82654270), Trick Guide (82618F38), Video Calibration (8260E890) | B `core_b_button`; the last one's A `core_a_button` |
| New Park (825D28C0), My Parks (82621778) | the D-pad `core_nav_*`, B `core_b_button`; New Park's A `core_a_button`, not on a locked lot |
| Manual Meter (8255E080) | `manual_good` once a manual has been held for 0.2 s, `manual_bad` when it is then leaned past 0.9 |
| Object dropper with a piece in the hand (825C84A8) | `sp_object_snap_together` when it snaps on, `sp_rotate_horizontal` / `sp_rotate_vertical` for a turned step |

`assets::end_page_sound`, `ChoicePopup`, `CrossbarScreen`; tests in `crossbar_tests.cpp`. Not ported: how loud they are. TU3 plays them through the
game's one mixer (`UpdateFEHudSplices` 824958F0, Master outputs 0 / 1: 3 dB softer under an announcer, 4 dB louder during 3-2-1-GO); the port's menus have a
mixer of their own that never moves. Party Play's result pages (host's own calls) have no sound yet.

## 74. The names of the places (2026-12-26, story audit)

Ride into one of the districts' 42 named places and its name stands at the bottom of the screen for 3.2 seconds: "PCU Library", "Aletown", "The Tanker". It also comes up
where a career starts (the user's recording of the original's boot, 2026-11-21: "PCU Library" on the first frame of play). The port never showed one.

RECOVERED. The world is painted with layers of 128 m tiles (LIVING_WORLD.md "Region layers"); layer 5, `district_locations`, holds the places (University 15, Downtown 15,
Industrial 12). LayerMan::Update 82C0EA00 (each SimUpdate2, at the local player) tells every change with `cMsgWorldPainter_KeyChange`; the front end's handler 825DE9B8 takes the
ones into a place that is not the last one it took, and UpdateDistrictZoneName 825DE7F0 reads the text of `worldpainter_fe_location_triggers` (vault `data/db/skatercollections`,
field 29302E3C6B9C3A87) into `_global.districtzone` and has `hud2/hudcentral` show it (SetState 12, clip `mcDistrict`).

* During a challenge none comes up, and the last one is forgotten: afterwards the next place that is entered is named again, not the one the player stands in.
* Nothing while a page, a poster or a cutscene is up. In Free Play the HUD option hides them with the rest of the central messages (StartInGame 825D99C8).

Port: `audio_region_data.hpp` builds the layer's tiles from the district's world stream beside the sounds' layers (`places`), `HudCentralScreen::show_place`, main.cpp next to the
round minimap; log line `PLACE <name>`. Tests: ctest `place_names`, `crossbar_tests.cpp`. The DLC worlds' own names are not read (their streams are inside the packs), Party Play
shows none.

## 75. Your team around the city (2026-12-28, story audit)

With the board sales the team's logo and its posters come up on walls, signs, shop fronts, flags and billboards. The port kept and saved the tiers and drew none of it.

RECOVERED. A model of the world may hold an object of type 0x00EB0028: {count, 16, 0, 0}, then {model, material, texture, `challenge_team_brand` record} as four u64
each (RegArena 827C9A30). TeamBrandPresentation gives every texture parameter of that material which holds that texture the record's picture (827CA188), while the record
is always visible (Bool F256F51F547BECD6) or its bit (4632B6D0D476D3AB) is set in the profile's 512 (827C9BE8). If not, or when there is no such picture, the surface keeps
its material's own texture: mostly `2C70170A00060009`, 16 x 16 and transparent; 221 begin with a real advertisement or poster.

| Type (5F64C810E0CBABD3) | Picture |
|---|---|
| 1 | the team's logo: text C25F26D48CEABD7C of its `challenge_team_logos` record (both `current` and `current_park` are the profile's), `createacharacter.big` `texture/<id>.rx2`, 256 x 128 with alpha |
| 8 | the team's poster, tall or wide (93E37058C47BFF0F): `skater_photo` / `photo_effects` records `teambrand_poster_tall` / `_wide` (827CB598): a finished picture from fedynamic.big with the logo laid on it; nobody is photographed |
| 4 | the photo of a member of the team (03892E2C3BDAEA39; 0 the player): TeamData slot 2 x member, the `team_banner` photo |
| 2 | the player's own picture of a billboard challenge (photo_anyw_01 / 11 / 21 / 31 / 41; the record's `Challenge`): the career photo with the number A4473FA9B19FAEC9 of its `challenge_global_data` (30, 32, 34, 36, 38; 827CA698) |
| 16 | a challenge's own picture (street_indu_03, street_dwtn_03, vert_indu_03): in none of the game's archives, so these walls never change |

Bits: 204 to 223 = level 1 to 20, one bit for the level's logos and both posters; 100 to 104 the billboards; 400 the player's photo (always visible), 401 to 404 the team
mates'; 203 the logo in the skate parks (always visible). The story gives 25 tiers; level 10 is never given (UNLOCK_ACCOUNTING.md).

Where: University 897 surfaces (90 records of the stream), Downtown 1,500 (98), Industrial 660 (65), and six pieces of the skate parks (`an_BrandedPoleFlag`,
`ao_BrandedMediatower`, `ba_BrandedBillboardWide`, `ar_BrandedTent_SVM`, `bf_BrandedBillBoardWallMount`, `bg_BillBoardStand`): the logo as the decal of a black banner.

Port: `assets::team_brands` reads the objects, `use_team_surface` gives each record and start texture a slot of its own in the map (`SkateMap::team_surfaces`),
`DebugViewer::set_team_pictures` puts pictures into the slots without a world load, `tools/deck_viewer/team_brand.hpp` says which. Log line `TEAM_BRAND`; ctest `team_brand`
(the disc's counts, the parks' pieces, the tiers, the posters). HOST: a team without a logo shows the class's default (checkerboard and bones). NOT YET: in Party Play,
which has no career here, the walls keep their own pictures.

**The billboards.** Winning one of the five challenges unlocks its record, and a scene of 7 s (`billboard_1` to `_5`) shows the billboard: with the photo just taken. The
port kept no photo, so the scene and the billboards showed their placeholder. TU3 (82618290, called at 82617194 once the photo page is answered) saves the finished picture
as a career photo under the challenge's number, except after a Retry (state +100 = 2): the last photo the player goes on with. The port does the same at the page's Continue
(`TeamBrand::save_photo`): folder `CFOTO_SKATER` of the profile, the console's own format (SAVE_PHOTOS_REPLAYS_PARKS.md 3.3); without a saved photo a billboard keeps its
picture. Only these five are kept: the other career photos are shown by skate.Reel alone. Log line `TEAM_BRAND photo of <challenge> saved as <number>`.

**The team's photos.** One wall for each member in University and one in Industrial. The photo is taken with the one for the Edit Skaters card, when Edit Skater ends
(827CB3B8, CAS_SKATER_PHOTO.md): another pose and camera, the member's name upwards on the left, the team's logo below. The port now takes both (`lay_photo_layers`, also
the magazine page's); a save of the original shows its own at once. The name and the logo stay as they were when the photo was taken, in the original too. Its saves hold
an all black player's photo in 63 of 118 cases (I: taken before the skater of a new career was there); the port shows such a photo as it is.

## 76. Goal markers (2026-12-28, story audit)

The arrows, barricades, chevrons and brackets at the spots of a goal, a round or a challenge. The port drew a strip of its own for them, and only for the shapes that turn
to the camera: 716 goal markers and 50 markers of contest rounds were never drawn (`film_univ_04`, `film_dwtn_01`, `street_dwtn_01`, about 38 games of the lots, ...). The
others were always blue and never faded; the big arrow stood 0.34 m too high, the medium one 0.16 m too low, the photographer's and people's a metre too low.

RECOVERED:

* **The record** (`tVisualEditorData`, 80 bytes): +0 kind (0 at a locator, 1 a line of an arena), +4 its `eChallengeIndicators` number (only `RemoveByType` asks for it),
  +16 the line's GUID, +24 the locator's name, +40 the `ribbon_indicator`, +64 the `ribbon_spline_colour`.
* **Natives.** `AddIndicator` 82D500A8 -> 82D4F720: a place has one marker in a group, the first stays. `RemoveIndicator` 82D500F8 -> 82D4F7E8.
  `ChangeIndicatorColour` 82D50148 and `ChangeRibbonIndicator` 82D50208 change a marker that is up. Drawn: those of the running challenge's groups within 400 m, the
  nearest 22 (82D5D478). One whose keys are not all known is skipped (827A9E18): a few of the packs' lots name no colour.
* **Place.** 827AB790 adds the `ribbon_indicator`'s `Offset` (4374C0E6F4CB45ED) along the locator's own axes; the CENTRE of the shape's box stands there (827B0490 takes it
  off, 827B14E0 is the place's matrix as it is). Bit 0 of the shape's header: it turns to the camera (827B1A00); every other one keeps the locator's axes. About the locator:
  `arrow` -0.36 to 2.36 m, `arrow_medium` 0.17 to 1.83 m, `barricade` -1.36 to 1.36 m.
* **Seen** from 2 to 13 m on (it fades in) up to 90 to 100 m, by the `visualindicators` record the ribbon_indicator names; ten times as far in a skate.Park.
* **A line** keeps nothing but its GUID: look and colour are always `default`, whatever its record names (827AA288, 827AE4C8, 827AE9C8); at most 16.
* **Colours.** `ribbon_spline_colour` front 8E38A3CD0186F8DA, back FF4DCA217E05B9BC; one that is missing is `visual_indicator_orange` / `visual_indicator_background`
  (827ACFE8, 827ACF38). `domination` (grey) has only a front.
* **When.** A goal's while it is enabled or active (OBJECTIVE_ENGINE.md); a round's from `setup_round` to `cleanup_round`, so they stand behind its results page; the
  challenge's own as its graph adds them. The goals of a Domination (`VisualIndicatorMode` 16F350C53880EAA9 = 1) never by themselves: the graph adds them.
* **Where a place is looked for**: in the arenas that are loaded, so the challenge's own, those of `RequiredChallengeHulls` and the world's. For a place that is in none of
  them the marker gets the identity (82D4F328): it stands in the world's origin.

Port: `ChallengeBridge::markers()` = what the graph has put up; `location_ribbon.hpp` `look_of`, `place`, `line` draw every marker (sign-ups and Party Play too). The
catalogue looks in the loaded arenas, so the places of hom_dwtn_02 / 05, hom_univ_03 / 04 / 05, tut_sksc_11, five of street_dwtn_02 and 19 of the Art Gallery's lot are
there now, and the 17 lines of that lot, which are in its world's cells. Log lines `MISSION_INDICATOR`; check: the MARKERS row of `skate3_challenge_bridge_check --props`.

Left out, with a warning of the catalogue: 60 markers that name the place of another challenge (street_dwtn_04's 24, film_dwtn_06, otl_indu_01_gap_02, otl_univ_03_trick_02,
...: copied lists) or one that is nowhere (the follow challenges' `ftl_dt_01_dest_vi_01`), 30 of the test placeholders, 4 lines of street_dwtn_03 that are in no arena. The
original heaps those markers up in the world's origin. HOST: the finish arrow of a follow challenge waits for its leader. The old converted bundle (`--mission-bundle`) names
neither look nor colour: its markers are no longer drawn.

## 77. Goals nobody judged (2026-12-28, story audit)

A graph that makes its goals' group with `Objectives.MakeObjectives(player)` takes the challenge's `Objectives` list. The catalogue gave that list to tutorials, the lots'
games, 1-Ups and demos only; for the other two kinds that have one, `Managers::attach` found no group ("no catalogue group matches") and nothing in it was ever judged:

* four races, whose hidden goal puts a racer back who fell off the course (RACES.md 1, "Off the course");
* the dominations: only `dom_univ_01` is part of the story, its 119th challenge. Nothing reacted to what was landed at a spot.

A Domination alone, RECOVERED (graph `domination`; 180 s; it always ends Abandoned, so it can be played but not won): nine spots, each a goal that is tested when a line
lands (`EnteredVolume` of its box, most with a grind in the line). A line that beats the spot's best score takes the spot: `CentralMessageHALIDDominationOwned` the first
time, `...ScoreIncreased` later, "dominating" with all nine; its markers turn from the grey arrow into the crown (`domination_object`) in the skater's colour; the board
counts the spots; the goal is reset for the next line. Inside a spot's `ScoringBoundary` the score box shows its owner and "line / best". The round minimap has an icon
per spot: `Map.AddObjectiveVisualIndicatorToMap(group, goal, marker)` 82849DE8 puts the `fe_map_icons` record `challenge_friendfilm_visualindicator` (picture
`mini_teleport`) at that marker's locator (nothing for a line or a goal without markers), `ChangeMapIconPlayerColour(icon, skater)` 82849F40 gives it the skater's colour,
white for -1, `RemoveObjectiveVisualIndicatorFromMap` 82849FE0 takes it away. The record's Bool F9517DA499A8AE45, which it alone has as false, is read by nothing that was
found. Check: the SPOTS row of `skate3_challenge_bridge_check --props`.

Every other `Objectives` list of the data belongs to one of the kinds above or is a template's or a placeholder's own (`anywhere_films`, `follow_the_leaders`, `hom_ind_01`).
`LineTerminationCondition` of `street_indu_02`'s first round is only read for the contest kind `Best_Line`, which no round has.

## 78. The camera on a 1-Up's pro (2026-12-28)

The pro's turn was watched by a stand-in: 4 m behind, 1.2 m up, straight through walls (in v0.1.3 too). RECOVERED: `Online.SwitchCamera` / `ChallengeManager.SwitchCamera`
82844960 make that skater the game's current one (input manager, vtable +40), and `CameraManager::OnLocalSkaterChanged` 82530250 gives it new camera men (82DF6590,
82DF7B28: a hard cut, nothing of the player's camera). A skater that is not the player's is watched in "observer mode" (CAMERA.md): the Low graph with all its states,
the walls and the trackers, whatever the player's Camera Angle says, and no look stick. The shot named `observer` in the camera data is used by no graph.

Here a second `CameraRig` (`rider_camera.hpp`) is fed every tick with what the living world knows of that skater (`living_world_system.hpp` `rider_subject`): the recorded
board, its jumps (`jump_at`: take-off, top and landing are the line's own nodes, so the prediction is exact), its body's hips, head, feet and centre of mass, its graph's
stance, pushing, steering and manual, a grind, a run on foot, and its tumbling body when it falls. HOST: the up of the recorded skater stands for the ground's normal (the
recorded board is tipped for the pop when it takes off: 21 degrees at the median, 54 at the 90th percentile, and still settles when it lands), a ledge has no side, the
Turn intent counts unconditioned. The stream focus stays with the player. A jump of over 2 s (the Skate School 1-Up has one) is seen in slow motion, as the player's (PARTY_PLAY.md 18; not at the online
speed).

Checked without a picture, with a simple upright body: 3,000 ticks of each of the story's five 1-Ups on the pro's own lines: 1.9 m behind and 0.5 m over the board (median while it
rides), never a wall between them, no jump but the walls' own pushes. Only those five (bbpk_01, dwtn_01, dwtn_05, sksc_01, univ_01) have a pro: the other 14 records name no
`Competitors`, the story never offers them, and offline their script ends in the error of section 29.
