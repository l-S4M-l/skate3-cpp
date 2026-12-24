# Missions: open issues (user playtest, 2026-11-03)

Status of the University career chain (PCU Tour -> Get Your Trick On -> This Is How We Do It -> Shingo's Turn) after
the Claude session of 2026-11-03. The background is in `research/FTL_SIGNUP_MANIFESTO.md` section 8 and
`research/FTL_LEADER.md`. Evidence runs are in `work/ftl-claude-verify-20261103/`. Labels: RECOVERED / INFERRED /
PROVISIONAL, as in AGENTS.md.

Working now: auto sign-up chain on a first completion; held-A guard on Continue; PCU Tour spawn (player slot 0, Reda
slot 1); Get Your Trick On spawn; grind-ledge glow (S3MIS016 kind-1 indicators); end arrow up for the whole challenge
and facing the arriving skater; distance meter and out-of-range loss (PROVISIONAL); map Completed listing (rebuilt
after each completion; not yet confirmed on screen by the user).

## 1. Spawns still backwards in some areas

**SOLVED 2026-12-22:** `AI.RepositionAI` is traced; the player stands on position slot 0 of the start locator in every challenge type
(CAREER_STORY.md section 49). What follows is the state of 2026-11-03.

- **Symptom:** the user still gets spawned facing the wrong way at some challenges.
- **What is known:**
  - Spawns come from each challenge's StartLocation (EB0009 record, exported for every challenge since 2026-11-03).
  - FTL challenges use player slot 0.
  - Photo and film challenges use the locator position with slot 0's heading. Slot 0 is the camera AI (INFERRED from
    the slot layout and the user's corrections).
  - Challenges with no slots use the locator matrix as it is (unverified convention).
- **Suspects:**
  - Templates other than photo, film and FTL (own the spot, 1-up, hall of meat, races) may use slot roles differently.
  - Challenges without spawn slots may use another axis convention.
  - The mission spawn's natural-stance request (`request_checkpoint_stance(1)`) may not apply outside the respawn path,
    so a skater riding fakie or switch may still spawn reversed.
- **Next:**
  - Ask the user for the exact challenge ids.
  - Log `MISSION_SPAWN ... heading Z` per challenge and compare with retail captures.
  - Trace `AI.RepositionAI` (native) to read which slot and heading the player really takes; that would make this
    RECOVERED instead of INFERRED.
  - Verify the stance request in `graph_skater` / `SkaterAnimation::requested_stance` handling outside Teleporting.

## 2. NPC / leader animations broken

- **Symptom:** the user reports NPC animations as broken overall.
- **What is known:**
  - The leader (Reda) is rooted in the line's skater quaternion, and its board follows the recorded board quaternion
    (INFERRED).
  - Pop `_A` clips are time-fitted to the line's air time.
  - Grind and slide clips are fixed leaf picks (`G_5050_FS_HI_0_CYC`, `R_SLIDE_FS_LSP_*`); the retail OnBoard graph
    selection is not evaluated.
  - No landing clips: the leader goes straight back to riding.
  - On banks the body stays upright while the board tilts.
  - Face streams are not evaluated.
  - The Shingo's Turn leader model is still Reda: HostCharacter / Competitors mapping is not ported.
  - Ambient AI skaters and pedestrians use the same simplified bridges.
- **Next:**
  - Port the OnBoard motion graph evaluation for AI (the same path as the player graph) instead of hand-picked leaves.
  - Add landing clips.
  - Map HostCharacter to the leader model.
  - Use `--mission-leader-cam` and `MISSION_LEADER trick class` logs to review each trick type.

## 3. End screen not right

- **Symptom:** the user says the end screen "ain't all right". The exact differences are not yet described.
- **What is ported:**
  - Panels: `endchallenge_small` (Continue / Retry) and `challengefailed_small` (Retry / Quit / Change Difficulty), as
    APT movies.
  - Change Difficulty (since 2026-12-23): the Options page on Play Mode alone, over the result (825F13F8: FE state 45, +68 = 2,
    +79 = 1); B goes back to the result. HOST: the new mode comes with the Retry, which loads the district again for it.
- **Suspects:**
  - Score, time and medal fields are not filled.
  - Film challenges show the replay / film result (FilmAI) in retail.
  - Panel choice per template.
  - Transitions and audio.
- **Next:** get a retail capture of the end screen for each template (FTL, photo, film) and diff the APT state and
  fields.

## 4. Loading screens missing

- **Symptom:** no loading screens around challenge start, retry and auto sign-up travel.
- **What is known:**
  - The recovered objectives_shared flow calls `ChallengeAsset.ActivateChallengeAssetLoadScreen(...,
    Transition.eChallengeTransitionType.*)` before `spawn_player`, and `Challenge.CloseLoadingScreen()` after the
    reposition.
  - The port teleports instantly with no load screen.
- **Next:**
  - Find the loading-screen APT movie and its transition types (the FE loading screen used by map travel may already
    exist in `pause_menu_host.hpp`).
  - Show it across accept, retry and auto sign-up teleports.
  - Gate input until `CloseLoadingScreen`.

## 5. Trick registration on This Is How We Do It (film_univ_05)

- **Symptom:** objectives "Trick Off The First Ledge" and "Grind The Second Ledge" do not register reliably.
- **What is known:**
  - Objectives are evaluated by the retail predicates through `missions::ObjectiveRuntime`, with natives answered from
    the scoring telemetry (`fill_natives`, INFERRED semantics).
  - The ledge targets are world objects and volumes. The grind ledge is spline 2C701707002600AB in the challenge arena;
    the objective likely checks the grind's spline or volume id, or the trick's take-off volume.
- **Suspects:**
  - Volume ids not matched: 4 unsupported volumes in the bundle.
  - Grind telemetry (`grind_finished_length`) not tied to the specific ledge.
  - The "trick off" predicate needs the take-off volume and trick-landed edges.
- **Next:**
  - Run film_univ_05 with objective logging, dump the objective predicates (source payloads in
    private/mission-data-endpoint/logic), and list every native they call.
  - Check which natives return defaults.
  - Use `--fixed-camera` captures and `MISSION_INDICATOR` logs.

## Notes for whoever continues

- **Test start:** `--mission-inspect <id>` opens any challenge the restored career has unlocked. Copy
  `work/ftl-claude-verify-20261103/usertest7/` (profile + cp.s3host) for a save with PCU Tour and Get Your Trick On
  done.
- **Entry input timing:** scripted `--mission-entry-input` presses before about frame 120 are sometimes lost while the
  world loads, so use `120:up,140:accept` or later.
- **Bundle and exports:**
  - The bundle format is S3MIS016. Regenerate it with `python -B tools/mission_data/prepare_district.py --catalog
    private/mission-data-endpoint --out private/missions/University.s3mission`.
  - `mission-locators.json` and `mission-splines.json` were refreshed with export.py's `location_records` /
    `spline_records`.
- **Merge state:** origin/main 16ae495 was fast-forwarded on 2026-11-03 with the uncommitted work re-applied. One
  conflict in `viewer/examples/mission_host.hpp` (map offsets vs mission fields) was resolved by keeping both sides.
  Nothing is committed.
