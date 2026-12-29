# Follow-the-leader: what happens when the player or the leader bails, and on session-marker use (2026-11-10)

Status labels: RECOVERED (read from the user's retail data / TU3), INFERRED, PROVISIONAL. Source: the `objectives_shared` stategraph
bytecode exported from the user's db.big (`private/mission-data/logic/bytecode/<sha>.txt`, disassembled; readable listing with
`C:/.../scratchpad/luadis.py`-style RK resolution), plus the TU3 symbol database. No game run.

All seven FTL records (`ftl_univ_01/02/03`, `ftl_indu_01/02`, `ftl_dwtn_01`, `ftl_ind_01`) share the relevant local data (RECOVERED,
research/FTL_SIGNUP_MANIFESTO.md sec. 2): ChallengeType 23, AllowPlayerBail **true**, ResetAILinesOnBail true,
ResetAILinesOnPlayerUseSessionMarker true, ResetObjectivesOnPlayerUseSessionMarker true, AllowObjectiveFailure false. So the rules below hold
for every follow mission.

## 1. The player bails (RECOVERED)

`challenge_running/wipeout` (`1c3139cb...`, objectives_shared):
1. ignores other players, a locked-out challenge, an expired film timer;
2. **if `AllowPlayerBail` is true it returns at once** (pc 10-12) - nothing else runs;
3. only when bails are not allowed: fails all owned / killed-it objectives, sets `ChallengeResult = Lose`; for SpotPhoto / AnywherePhoto /
   SpotFilm / Film / AnywhereFilm it starts `wipeoutTimerID` = 1.5 s (and wipeout speech for the film types); otherwise `challenge_cleanup`.

`challenge_running/timerexpired` (`8e808004...`), branch `wipeoutTimerID` (pc 216-305): re-enables pause, `ResetObjectives`, then (only for
SpotFilm / Film) `AI.RepositionAI(LocalPlayerID, StartLocation)` and, **if `ResetAILinesOnBail`**, `AI.SpawnAIAtLocation(FilmAIID[i],
StartLocation, FilmAIID[i])` for every competitor plus a 1.0 s `RestartAIPathTimerID`.

**Consequence for FTL:** `ResetAILinesOnBail` is never read for a follow challenge (the timer that reads it is only started when bails are
not allowed, and its AI branch is only for film types). When the player bails, the leader keeps riding his route; the player recovers by
the normal bail respawn. The only retail effect on the leader is the rubber band's wipeout floor while the follower is wiping out
(`CalculateRubberBandingForFollow 8246F300`, `ai_skater/default` wipeout -1: the leader slows down), already ported
(`set_leader_follower(position, wiping)`).

## 2. The player uses the session marker (RECOVERED)

`challenge_running/usemarker` (`90ec398f...`), local player, not locked out:
1. `ResetAILinesOnPlayerUseSessionMarker` true -> for each competitor `AI.SpawnAIAtLocation(FilmAIID[i], StartLocation, FilmAIID[i])`:
   the leader is put back at the challenge's start location (the same position slot as the countdown spawn), **not** rewound on his line;
2. if there are competitors and the type is not SpotFilm / Film / AnywhereFilm (FTL qualifies) -> `RestartAIPathTimerID =
   ChallengeTimer.AddCountdownTimer(1.0)`;
3. `ResetObjectivesOnPlayerUseSessionMarker` true -> `FailAllObjectiveStatus` on the owned / killed-it groups, highlights cleared,
   `SessionResetTimerID = AddCountdownTimer(1.0)`.

`timerexpired`: `RestartAIPathTimerID` -> `AI.StartPath(FilmAIID[i])` (the leader rides his route from its head again);
`SessionResetTimerID` -> `ResetObjectives` on both groups, then (ResetAILinesOnPlayerUseSessionMarker) a second `RestartAIPathTimerID`
of 0.2 s -> `AI.StartPath` again. INFERRED: both 1.0 s timers expire together, so the leader starts at ~1.0 s and is started once more
at ~1.2 s (whether a second StartPath on a running path restarts it is not traced).

The player is teleported to the marker (`Teleport.TeleportLocalPlayerToSessionMarker`), wherever that is; the leader always goes back to
the start.

## 3. The leader bails (RECOVERED structure)

(The port has it since the leader is physical: CAREER_STORY.md 44. It also goes down when the player runs into it.)

A retail leader bails only through its physics (research/follow_mission_animation/21 L-22): `PathController::HandleWipeouts 8246EF78`
reacts to the physics "wiping out" flag edge -> `WipeoutBegin 8246EE30` (max duration `ai_skater/default` follow 3.0 s,
`GetMaxWipeoutDurationInSeconds 8246E9B8`, clamp 7.9 s) -> `UpdateWipingOut 8246EA90` -> `FindRespawnNode 8246ED68` -> `TeleportToNode
8246E558` (back onto his line near where he fell, using the last good position saved at controller +112). The recorded FTL lines carry no
wipeout events, and the port's leader is a kinematic replay with no physics body, so he cannot bail; no bail is invented
(doc 19 B1, open: needs a physics / collision source). `AISkaterManager::WipeoutObservedEvent 8245E6C8` posts the AI wipeout record.

## 4. Port (implemented 2026-11-10, unverified in the game)

`tools/deck_viewer/main.cpp`:
* player bail: the earlier "rewind the leader to the start of his current link" (PROVISIONAL) is removed; the log line is
  `MISSION_LEADER player bail: leader keeps riding ...`; the rubber band's wipeout floor stays.
* session marker: `lw_system->start_leader(route, active_leader_spawn_transform())` (the StartLocation slot 1 matrix), pinned, and the
  existing countdown unpin after 1.0 s (`leader_start_countdown = 1`); log `MISSION_LEADER respawned at StartLocation ...`. The second
  0.2 s StartPath is not modelled. Objective reset on marker use was already handled by `note_session_marker_used`.

(What happens when the player falls too far behind: section 8.)

## 5. Where the leader respawns, every case (summary, 2026-11-10)

| event | retail (all FTL) | label | port now |
|---|---|---|---|
| player bails | **no respawn**: the leader keeps riding, slowed by the rubber band's wipeout floor while the player is wiping out | RECOVERED (objectives_shared wipeout / timerexpired) | same |
| player uses the session marker | `AI.SpawnAIAtLocation(leader, StartLocation)` = the challenge's start slot (the countdown spawn), route restarts from its head after 1.0 s | RECOVERED (usemarker) | same |
| challenge failed / Retry | `end_options/hudretry` -> `restarted` -> the countdown setup again: `AI.RepositionAI(FilmAIID, StartLocation, ...)`, pinned through the 1.5 s CountdownDelay, `AI.StartPath` | RECOVERED (FTL_SIGNUP_MANIFESTO sec. 3) | same (accept counter re-runs `start_leader` at the authored spawn) |
| the leader bails himself | `FindRespawnNode 8246ED68`: for challenge types 19 / 20 (race) the node two ahead of his current node (+816, or the later +756 when flag +943 and it is within 20 nodes), clamped to the last node; for every other type, FTL included, the line node chosen by `824553D8` from controller +652 (INFERRED: the node nearest the stored point, i.e. back on his own line where he fell); `TeleportToNode 8246E558` places him | RECOVERED branch / INFERRED meaning of +652 | cannot happen (no physics body) |

## 6. Falling behind (2026-11-10)

RECOVERED: the follow objective `<id>_0` adds the follow trail (`Leader.AddFollowIndicator(1)`) and completes on the FTLEndVolume;
its failure objectives only play Reda speech through `tChallengePresentationEvent` SpeechNoWait (type 3, character "Reda"): `_0_0`
>= 15 m behind (every 60 frames) -> line 309, `_0_1` 3..15 m -> line 308, `_0_2` <= 3 m (passing) -> line 310; `_0_3` fires once ->
ShowTutorialCalloutHUD `ID_CHALLENGE_TUT_SCHOOL_HINT_01`, Wait 10 (strings resolved from challengebanks/main.bin). AllowObjectiveFailure
is false, so none of them fails the challenge. The native FTL manager update (`825523E0`) measures `GetDistanceBetweenSkaters 82569678`
each frame and writes it into the HUD's `distance` field; no loss branch there. objectives_shared has no distance loss either.
CONFLICT (settled, section 8): the port's out-of-range loss (`mission_host.hpp`, beyond FTLMaxFollowDistance for 1 s, not while wiping
out) comes from the user's retail playtest of 2026-11-03; no data / code path for it is recovered. The speech lines are not played by the
port.

## 7. Fall-behind loss: user confirmation and where the trace stopped (2026-11-10)

The user confirms retail fails the challenge when the player falls far behind the leader, so the port's loss stays (still PROVISIONAL
in its exact distance / timing: beyond FTLMaxFollowDistance for 1 s, not while wiping out). Ruled out as its source: objectives_shared
bytecode, the follow failure objectives (speech only), the native FTL manager update `825523E0` (distance into the HUD), and the
`hud2/huddistance` movie's actions (only `DistanceMeter_GetData`, colour / timer display; no loss command). Next places to look:
`HUDComponentsCmdTranslator::sMethod_DistanceMeter_GetData 8265C978` and its data producer, `ModuleHUD2::SetupDistanceHUDData 82850320`
(it is given FTLMaxFollowDistance), and any message the HUD distance component posts when the distance reaches its maximum.
Work stopped here at the user's request (no more follow-mission work).

## 8. Falling behind, settled (2026-12-28)

RECOVERED: there is no loss by distance. The only code or data that uses FTLMaxFollowDistance (DB80C761B8EBE94D) is the script
`objectives_shared/countdown/stateenter`, which hands it to `HUD2.SetupDistanceHUDData`: the distance turns red above 0.6 of it. What a
player who fell behind sees is the leader's arrival: when it enters the FTLEndVolume (`challenge_running/triggerentercollision`), it stops,
the distance goes and `ChallengeTimer.AddHUDCountdownTimer(10.0)` starts; at its end `challenge_running/timerexpired` says "Player LOSES!".
The state's other losses: the film's time, 'out of bounds' after leaving the ChallengeBoundary, and too few points. Since 2026-11-15 the
port runs these scripts; the 1 s rule of `mission_host.hpp` is left only in the fallback without them.
