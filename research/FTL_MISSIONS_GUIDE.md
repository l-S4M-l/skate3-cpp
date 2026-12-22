# Follow-the-leader missions: reusable guide (2026-11-03)

How every Skate 3 follow-the-leader (FTL) challenge is built in retail and in this port, learned on PCU Tour
(`ftl_univ_02`). Use it for `ftl_univ_01`, `ftl_univ_03`, `ftl_indu_01`, `ftl_indu_02` and `ftl_dwtn_01`. Detailed
evidence, addresses and run logs for PCU Tour: `research/FTL_LEADER.md`. Every input below must come from the
user's own ISO/XEX + TU3 (HANDOFF.md MUST READ); IDA/Rust/captures are research aids only.

Labels: RECOVERED (read from retail data/code), INFERRED (from data shape or the Skate 2 rewrite), PROVISIONAL (host).

## 1. Where each piece lives in the user's game

| Piece | Retail location | How the port reads it | Status |
|---|---|---|---|
| Mission record, objectives, local data | `db.big` challenge vaults (challengebanks/main, challenge_local_data/<id>.vlt) | `tools/mission_data/export.py` -> `prepare_district.py` -> `private/missions/<District>.s3mission` | scripted |
| Leader AI route | `data/big/miscload.big` `data/content/aipaths/AIPATH_Challenge_ch_<id>.rx2` (RW4 arena, `tAIPathData` 0x00EB0014) | runtime, `tools/deck_viewer/challenge_ai_lines.hpp` | retail-direct |
| Leader trick names | node ext +0x24 = scorable ID -> TU3 table 0x820862A8 (24-byte entries) | runtime from `private/menu/tu3-mapped.bin` (`prepare_tu3.py`), `load_scorables` | scripted; pops exact, grinds/slides open |
| Leader character | local data `HostCharacter`; global spawn record (e.g. `giovanni_reda`) | `private/npcs/leaders/<recipe>.s3skater` via `tools/cas/convert_fingers.py --only <recipe> --out private/npcs/leaders` | scripted-external (old pipeline) |
| Rubber band | `db.big` `ai_skater/default`: DCD5DE4BE3FC0942 scale 0.125, 0FCC7FAFFA888C9A min 5 m, 50442DAE22B63160 max 15 m, 3DA612F5835FD79C wipeout -1 | runtime (main.cpp MISSION_LEADER block) | retail-direct |
| Destination volume | local data `FTLEndVolume` (trigger GUID) = the objective's `ObjectiveTrigger.EnteredVolume` volume | mission bundle | scripted |
| Follow limits / warnings | local data `FTLMaxFollowDistance` (100 m), `OutOfBoundsTime`, `ChallengeBoundary`, `CentralMessageHALID*` | bundle S3MIS010+ carries them; behaviour partly ported | partial |
| Start transform | local data `StartLocation` -> mission-local locator in `missions.big` `<id>/cSim_Global.xsf` | bundle S3MIS011 | scripted |
| Endpoint arrow | objective `VisualIndicators` type 0 -> location `<id>_vi_01` + ribbon_spline GUID -> `visual_indicators_sk82.rx2` record 0x00EB0021 (cubic segments) | bundle S3MIS012 + viewer | scripted / retail-direct |
| Follow trail | ribbon_indicator `arrow_medium` (Offset 0,1,0), visualindicators `smallarrow`, ribbon_spline_colour textures `visual_indicator_blue/_bg_blue` in `miscboot.big` `data/content/textures/vitextures.rx2` | `tools/deck_viewer/follow_trail.hpp` + renderer ribbon pass | retail-direct (shape partly INFERRED) |
| HUD | `hud2/huddistance`, `hud2/hudobjective2`, `hud2/hudcentral` movies (fedata) | APT player screens (`assets/src/hud_central.cpp` etc.) | ported |
| End-of-challenge screen | `hudComponents/endchallenge_small` + `endchallengeoptions`; options from the stategraph | `assets/src/end_challenge.cpp` via PauseMenuHost | ported (A Continue / B Retry verified) |

## 2. Route rules (RECOVERED data, INFERRED chaining)

- Paths in a challenge file are AIPathID class 1 (`[1..4]` district tag, `[5]` challenge type, `[6]` index,
  `[14..15]` serial). In `ftl_univ_02` all 7 share type 6 / index 2.
- Single-chain files (univ_01, univ_02): each path's first node sits within ~1 m of another's last node; the head is
  the path nobody feeds. The chain's last node lies inside `FTLEndVolume`.
- Multi-chain files: `ftl_univ_03` (1 path off-chain, 2 branch tables), `ftl_indu_01` (4 heads), `ftl_indu_02`
  (12 branch tables), `ftl_dwtn_01` (21 paths, 7 heads). These need the branch tables (`tAIPathData` branch
  destinations: 24-byte entries of AIPathID + node + frac) and per-competitor selection (global data `Competitors`,
  AIPathID index) - not ported. Expect several leaders or branching routes there; check the `Competitors` list and
  the stategraph before assuming one leader.
- Node: position, velocity in m/frame (x60 = m/s), compressed board/skater quaternions (byte/127.5 - 1, normalised),
  frames since previous node, flags (0x04 airborne, 0x08 off-board, 0x01 switch), event (1 trick, 2 marker).

## 3. Runtime behaviour (what the port does)

- On accept: load the lines, spawn the leader on a reserved living-world slot, play the chain at the recorded pace
  times the rubber band rate `1 + 0.125 * s` (s from the follower distance: 0 inside 5 m, 1 at 15 m, negative when
  behind the push direction, -1 while the player wipes out). The retail leader never stops to wait.
- Leader distance feeds `Leader.GetDistanceToSkater` / `GetDistanceToNearestAISkater`; the HUD distance meter turns
  red above 0.6 x max (TU3 0x826647E8, 0x3F19999A).
- Resets: `ResetAILinesOnBail` / `ResetAILinesOnPlayerUseSessionMarker` (PROVISIONAL reset point: start of current link).
- Falling behind (objectives_shared FTL): no distance fail. When the leader enters `FTLEndVolume` he is pinned, the
  distance meter hides and a 10 s HUD countdown starts (hud2/hudtimer); expiry = Lose -> "Challenge Failed" -> end screen
  (A Retry, B Quit, X Change Difficulty). FollowMe races (race_shared) are different: warning levels and FailureDistance.
- Completion: the objective Lua fires on `EnteredVolume(FTLEndVolume)`; the latch completes the challenge ->
  `CareerProgression::complete` -> hudcentral "Challenge Complete!" (state 4, success hook) -> end screen (section 4).
- Follow indicator: Lua `Leader.AddFollowIndicator(1)` + `Challenge.TurnOnFollowTheLeaderTrail`; trail =
  DynamicIndicator (point every 0.25 m, max 71, reset on > sqrt(5) m jump; Catmull-Rom 10 samples; width
  (+60 + +64) * 0.5 of visualindicators).

## 4. End-of-challenge screen (shared by every `objectives_shared` challenge)

RECOVERED from the `objectives_shared` stategraph Lua (`logic/bytecode/9016fb36...txt`) and TU3:
1. `Progression.LockForPresentation(...)`, `Pause.EnablePauseMenuAndBackpack()`.
2. `FrontEnd.Results_SetActiveResultsMenu(eResultGroupType.FinalResults)`, `Results_SetMainTitle(self.Title)`.
3. `SetEndChallengeOption(0, Continue_Retry)`, `(1, Retry_Quit)`, `(2, Unknown | ChangeDifficulty)`: slot 2 is
   `Unknown` (list end) when the result is Win or Kill, `ChangeDifficulty` otherwise; `OpenContinueRetryDialog(won, killed)`
    with won = Win or Kill. The authored/stategraph outcome path intends a won FTL to show A Continue, B Retry; a lost
    one A Retry, B Quit, X Change Difficulty. This expected route must still agree with the native option text/selection
    path below.
   Enum (BindEnum 82853BA8 order): Continue 0, Retry 1, Rematch 2, ViewPhotos 3, ViewReplay 4, SaveReplay 5,
   OnlineScores 6, ViewDemoPhotos 7, Quit 8, HighlightReel 9, Continue_Retry 10, Retry_Quit 11, Unknown 12 (list
   terminator), Next 13, Previous 14, ShowGamerCard 15, ExitPartyPlay 16, AdjustSettings 17, MoreActivities 18,
     ChangeDifficulty 19. **RECOVERED binding and discrepancy:** the native binding table at 0x82314D0C maps
     `OpenContinueRetryDialog` (string 0x82193918) to callback 0x82854360. That callback reads boolean arguments 1 and 2,
     storing argument 1 at `FrontEndState_EndChallengeOptions::this+61` and argument 2 at +60. The stategraph names these
     arguments `(won, killed)` with `won` true for Win or Kill. Therefore the raw option resolver and `OptionSelect` map
     Continue_Retry (10) to Retry on win and Continue on loss; Retry_Quit (11) maps to Retry on win and Quit on loss.
     The latter matches the expected route, while the first option is reversed. The reason is unresolved: verify the
     candidate XEX/TU3 identity, exact stategraph call arguments, APT option ordering and a retail win/loss capture before
     changing the port or treating this as intended retail behavior.
    `GetNumEndMissionOptions` 825BC6A0 scans four slots and excludes 12;
   `GetEndMissionOptionText` 825BC700 -> 128-byte table at 0x8221EB28 (ID_COMMON_CONTINUE, ID_COMMON_RETRY, ...,
   [8] ID_COMMON_QUIT, [19] ID_COMMON_CHANGE_DIFFICULTY).
4. Leaderboard `Results_SetResultsMenuType(PlaceNameStringTime)`, columns RANK / SKATER (or NAME) / COMPLETION / TIME,
   `Results_SetNumPlayers(0)`.
5. Speech `ChallengeSpeech.PlayNPCSpeechUsingAttribute(AudioPlayerWonChallenge | ...Failed... | ...Bailed...)`.
6. `FrontEnd.OpenContinueRetryDialog(...)`, then `ChangeState("complete")`.
Movies: `hudComponents/endchallenge_small` (Mission.GetNumEndMissionOptions / GetEndMissionOptionText,
HUDComponents.Results_GetKilledIt, FE_SOUND_RESULTS_SCREEN, ID_CHALLENGE_COMPLETE_COMMENT0..18) and
`endchallengeoptions`. TU3 state: `FrontEndState_EndChallengeOptions` (OnEnter 825F0CE8, OptionSelect 825F13F8).

## 5. Checklist to bring up another FTL mission

1. Export: confirm the mission is in the regenerated `.s3mission` (start, endpoint, FTL local fields).
2. Lines: run the chain check (see `research/FTL_LEADER.md` "Route") - single chain or branches/competitors?
3. Leader model: find the HostCharacter / global spawn recipe; convert it with `convert_fingers.py` into
   `private/npcs/leaders/`; never use the older non-finger `.s3skater` (crashes the AI slot).
4. Indicators: read the mission's `VisualIndicators` (ribbon_indicator / visualindicators / colour) - they differ
   per mission; do not reuse PCU Tour's `arrow_medium`/`smallarrow` blindly.
5. Test with scratch saves: `--profile-dir <copy> --career-progress-save <copy>`; `--mission-follow-diag LAG` stands in
   for a follower; `--mission-shot-at FRAME PATH` captures frames. Expect `MISSION_LEADER <id> spawned`,
   `MISSION_COMPLETE <id>`.
6. Record evidence in research and a checkpoint at the top of HANDOFF.md.

## 6. Still open for all FTL missions

Leader trick/grind/grab playback from the scorable IDs; off-board segments (flags 0x08); branching routes and
several competitors; native FTLEndVolume entry test for the leader (route end used); native AI-line reset point; trail fade /
lifetime; leader grinds / ground grabs / powerslide / revert clips; pausing the game behind the end screen; the
sign-up camera (FrontEndState_SignUpPoster / cChallengeSignUpManager, see FTL_LEADER.md); the timer tick sound.
Timer HUD: keep hud2/hudtimer root visible while shown; state 4 on every whole-second change under 10 s.
Leader start: the route head (first node of the chain head) sits beside the mission-local start locator.

## 7. Auto sign-up chain (RECOVERED from the retail progression Lua, 2026-11-03)

Every `SignUp.SetAutoSignUp` in the game's scripts (progression_stategraph handlers; the stategraph is named after the
challenge that was just completed). After the end screen's Continue the named challenge's sign-up poster opens, and the
player is moved to its sign-up location (user Xenia captures: Get Your Trick On, This Is How We Do It, Shingo's Turn).

| Completed (stategraph) | Handler event | Lua | Auto sign-up | Next state |
|---|---|---|---|---|
| tut_sksc_01 | initial/hudcomplete | db487001 | tut_sksc_02 Ollie Timing | complete |
| tut_sksc_02 | initial/hudcomplete | af2a8eca | tut_sksc_06 Flipping Wood | complete |
| tut_sksc_06 | initial/hudcomplete | 5f2ce962 | tut_sksc_03 Grinding | complete |
| tut_sksc_03 | initial/hudcomplete | 5450e55f | tut_sksc_04 Sessioning | complete |
| tut_sksc_basic (Skate School exit prompt) | prompt_skateschool_exit/hudyes | ea49d844 | conditional on Completed* flags: resumes the University chain | complete |
| ftl_univ_02 PCU Tour | initial/stateenter | 5f246000 | photo_univ_08 Get Your Trick On | complete |
| photo_univ_08 | initial/stateenter | fe66e52b | film_univ_05 This Is How We Do It | complete |
| film_univ_05 | initial/stateenter | c2936948 | ftl_univ_03 Shingo's Turn | trigger_baton_pass (NIS + teleport) |
| ftl_univ_03 | initial/stateenter | d97716a9 | film_univ_09 Movin' On Up (+ PCU training park teleports) | trigger_reda_leave (NIS + teleport) |
| film_univ_09 | initial/stateenter | 1b627df0 | film_skpk_univ_01 DIY Skate Park | complete |
| milestone_1 / press_milestone_1 | initial/stateenter | bb5401ad / 6c0274cf | photo_anyw_11 Billboard Photo 1 | - |
| public_school (exit prompt) | prompt_school_exit/hudyes | 032f8d8b | conditional (photo_univ_05, hom_univ_04_sp, hom_univ_02_sp, otl_univ_01) | complete |

Port status: `tools/mission_data/prepare_district.py` exports SetAutoSignUp from initial/stateenter completion handlers
(single terminal ChangeState, any next state; next states other than complete are warned as not ported). Not yet:
the `hudcomplete` tutorial handlers, the conditional exit-prompt resolvers (ea49d844, 032f8d8b), the NIS next states.
Runtime: CareerProgression records the target; after Continue the viewer teleports to its sign-up and opens the poster.

## 8. Leader animation: what carries over to every FTL mission (2026-11-10)
The follow leader's animation audit lives in `research/follow_mission_animation/` (index `00_MASTER_INDEX.md`, append-only log `21`).
Before bringing up another FTL mission's leader, read doc 33 sec. 8 (lessons) and run the console check (no game run):
`skate3_npc_line_replay . ../data private/menu/tu3-mapped.bin regular <ftl id>` (options in doc 33 secs. 1, 6, 7). Stance model: doc 22;
flip tricks: doc 32; intents: docs 25 / 26; steering: doc 31 + doc 33 sec. 7 (the leader uses the travel heading, not its replayed deck).

## 9. Mission props (DMOs) (2026-11-10)
Retail FTL props come from the challenge's mission group in missions.big (`tDMOData`); `ftl_univ_02` has one broken picnic table,
`ftl_indu_02` three dumpsters and two plywood ramps, the other FTL groups none. The viewer spawns them while the challenge is active.
Reference and tools: `research/MISSION_DMOS.md`.

## 10. Bails and session marker (2026-11-10)
Player bail: the leader keeps riding (AllowPlayerBail true; no AI reset). Session marker: the leader respawns at StartLocation and restarts
his route after 1.0 s. The leader's own bail needs a physics source. Reference: `research/FTL_BAIL_AND_RESPAWN.md` (supersedes the
PROVISIONAL "start of current link" reset in sec. 3 / 6).

## Corrections (2026-12-22)

* "Falling behind: no distance fail" above is wrong: each mission authors a distance failure (research/FTL_BAIL_AND_RESPAWN.md 7.1).
* `trigger_baton_pass` and `trigger_reda_leave` are ported (research/CAREER_STORY.md 21). skate3_progression_run shows both being deferred:
  cutscene `02_Reda_Passes_Baton` + teleport `film_univ_05_end_locator_01`; `03_Reda_Leaves_Shingo` + teleport
  `tele_chan_to_start_prog_dest_locator_01`. The "not ported" lines in FTL_SIGNUP_MANIFESTO.md and
  MISSION_SYSTEM_AUDIT.md are older.
* Only `ftl_indu_02` has a second AI skater: its graph spawns AI 2 (the Deerman) at start slot 2 and FollowTheLeader.SetActorIDs(1) keeps the
  Lizard King as leader. Four of its six paths carry a skater mask of their own (+0x48, 0x82456970): one way back and three ways up, a loop.
