# Follow-the-leader leader (2026-11-03)

Game/build: Xbox 360 Skate 3, retail disc data + TU3 code addresses. The base-XEX/TU3 identity/signature warning
in `PROJECT_MEMORY.md` still applies. No IDA run was needed for this step: the addresses quoted below are
the ones already recorded in `tools/livingworld/aipath_data.py` and `research/LIVING_WORLD.md`.

## Where retail keeps the leader

| Fact | Status | Evidence |
|---|---|---|
| Challenge AI lines are `content\aipaths\AIPATH_Challenge_<branch>.rx2`, loaded as AIPathID class 1 ("challenge") paths into `Sk8::AIPath::PathManager` | RECOVERED | TU3 824597B8 (aipath_data.py docstring, LIVING_WORLD.md "Paths") |
| The retail files sit in `data/big/miscload.big` as `data/content/aipaths/AIPATH_Challenge_ch_<mission id>.rx2` (FTL: univ_01/02/03, indu_01/02, dwtn_01; also 1up, race, film, photo, street, cap, demo) | RECOVERED | archive index of the user's `miscload.big`; `skate3_big_extract` |
| Each file is an RW4 arena with one `tAIPathData` record (type 0x00EB0014), the same layout as the district Sim streams | RECOVERED | directory of `ftl_univ_02.rx2`: 0x00EB0008 header, 0x00EB0014 at 0x230 (0x41A0 bytes), 0x00EB000B TOC; `aipath_data.parse_record` validates it with no layout issues |
| `ftl_univ_02` paths: 7, id class 1, tag `univ`, challenge type 6, index 2, serials 11, 2, 3, 7, 8, 9, 10; no branch tables; skater mask all profiles | RECOVERED | decoded record |
| The leader is the host character Giovanni Reda (local data HostCharacter 104; global spawn `giovanni_reda` at `ftl_univ_02_challengelocator_01`); description "follow Reda around" | RECOVERED | `private/mission-data` export, `private/npcs/reda-source.json` |
| Local data: `FTLEndVolume` = `ftl_univ_02_spotvolume_01` (GUID 2C70170600260329), `FTLMaxFollowDistance` 100.0, `ResetAILinesOnBail`, `ResetAILinesOnPlayerUseSessionMarker`, `ResetObjectivesOnPlayerUseSessionMarker` true, `AllowObjectiveFailure` false | RECOVERED | challenge_local_data `ftl_univ_02` |
| Follow indicator = `ribbon_indicator` "follow" (parent "signup") whose ribbon spline is `ribbon_spline` "followarrow" (field 1AFE1B981FB92727 = 0x00019AF003E38707) | RECOVERED (data identity only) | `private/npcs/follow-indicator.json`, `followarrow.json` |

## Shingo's Turn player/leader spawn pair (2026-11-07)

- **RECOVERED authored transform data:** the retained retail export `private/mission-data/mission-locators.json` has `ftl_univ_03_startlocator_01` in group `ftl_univ_03`, source `content/missions.big` / `cSim_Global.xsf`, source offset `0x710`. Its base locator position is `(118.149307, 64.164375, -231.350708)`. It has two spawn matrices: slot 0 at `(115.320877, 64.164375, -232.764923)` and slot 1 at the base position. Both have the same orientation basis.
- **INFERRED host role mapping, supported by user observation:** `tools/mission_data/prepare_district.py` currently packs slot 0 as the player start and slot 1 as `leader_start` for FTL records; `MissionHost` exposes those as separate transforms. The user reports Shingo's leader starts slightly ahead of the player. The authored slot displacement (slot 1 minus slot 0) is `(2.828430, 0, 1.414215)` m, horizontal separation `3.1623 m` (`10.37 ft`); its projection onto the locator matrix's local +Z basis `(0.707107, 0, 0.707107)` is `3.0000 m`. This matches the reported ahead placement if local +Z is the forward convention. The matrices prove two nearby positions; the exact retail actor-to-slot assignment and forward-axis convention are not independently recovered here.
- **Parity status:** the S3MIS017 University bundle contains separate player and leader transforms for Shingo, but no viewer runtime/capture was performed in this audit pass. This does not resolve the separate multi-branch AIPath selection or Reda animation gaps. Mission locator export and bundle generation still require the sibling Rust reader pipeline, so this authored data is not yet buildable from ISO/default.xex + TU3 alone.

## Route

INFERRED from the data shape: a challenge file's paths form chains (each link's first node lies within
0.7 m (univ_02) / 1.05 m (univ_01) of the previous link's last node). For `ftl_univ_02` the chain is
11 (3 s roll-in next to the challenge locator) → 2 → 3 → 7 → 8 → 9 → 10, 71.1 s in all, and the last node
(169.8, 63.9, -178.7) is inside the destination volume `ftl_univ_02_spotvolume_01`
(AABB 161.4..180.5, 63.9..68.9, -188.1..-169.0). In TU3 the PathController picks the next line at a
line's end with FindNewPath 8246C7F8 (a line with a node near the skater); on this data that is the next
link, so the port plays the chain explicitly.

Other FTL files do not reduce to one chain: `ftl_univ_03` (one path off the chain, 2 branch tables),
`ftl_indu_01` (4 heads), `ftl_indu_02` (12 branch tables), `ftl_dwtn_01` (21 paths, 7 heads). Those need
the branch tables / per-leader selection (Competitors, AIPathID index) before they play correctly; the log
marks such a route PROVISIONAL.

### FTL route support audit (2026-11-05)

- **RECOVERED, retail format:** `tools/livingworld/aipath_data.py::parse_record` decodes each path's
  branch records (path-relative branch table, source-node index, and 24-byte AIPathID/node/fraction destinations).
  `research/LIVING_WORLD.md` records the TU3 destination checks against the district paths.
- **RECOVERED, current host limitation:** `ChallengeLines` in `tools/deck_viewer/challenge_ai_lines.hpp` stores only
  decoded nodes, node times, serials and a synthetic `route` vector. Its archive reader does not read the 16-byte
  AIPathID beyond the trailing serial, and does not parse branch tables or the challenge `Competitors` field. Route
  construction instead picks a single un-fed head, then repeatedly takes the first unused path whose first node is
  within 2 m of the previous path's last node. This loses authored branch destinations and all alternate heads.
- **INFERRED impact:** that heuristic may appear correct for the single-chain PCU Tour, but cannot represent the
  recovered multi-path cases (`ftl_univ_03`, `ftl_indu_01`, `ftl_indu_02`, `ftl_dwtn_01`) or establish which line
  belongs to which leader. Exact per-challenge competitor-to-AIPathID selection and the native branch-choice
  conditions remain open; do not claim those missions' leader routes are correct.
- **PROVISIONAL:** all non-PCU FTL route selection in the current viewer. No runtime test was performed for this audit
  pass. The data parser is a research/export tool; the runtime path still needs a retail-produced representation that
  survives the strict ISO/default.xex + TU3 build gate.

## Port (deck viewer)

- `tools/deck_viewer/challenge_ai_lines.hpp`: reads the entry straight from the user's `miscload.big`
  (retail-direct, no prepared file), decodes the record (positions, per-frame velocities, compressed
  board/skater quaternions TU3 82459BF0, frames, events, flags, ext trick index) and builds the chain.
- `living_world_system.hpp`: a reserved leader AI slot (never an ambient spawn, never unspawned by
  distance) with `start_leader / reset_leader / stop_leader / leader_position / nearest_ai_distance`;
  playback is the existing AI-line playback (push / ride clips; link changes eased like a line join).
- `tools/deck_viewer/main.cpp` (missions block of the tick): on each accept, load the lines and spawn the
  leader; remove it when the challenge ends; rewind it on the wipeout edge (ResetAILinesOnBail) and on a
  session-marker return (ResetAILinesOnPlayerUseSessionMarker, which now also feeds
  `ObjectiveSessionMarker.JustUsedSessionMarker`); feed `Leader.GetDistanceToSkater` /
  `GetDistanceToNearestAISkater` (3D metres, leader / nearest active AI skater to the skater root).
- `--mission-follow-diag LAG`: HOST test stand-in for a human follower; every 2 s the T-reset teleport
  puts the skater LAG seconds behind the leader on its trail.

## Reda AI-line trick audit (2026-11-03)

- RECOVERED directly from the user's retail `miscload.big` `AIPATH_Challenge_ch_ftl_univ_02.rx2`: record parse has no
  layout errors; the seven route segments contain 343 nodes (serials 11/2/3/7/8/9/10, node counts
  9/44/20/42/61/38/129), 24 `event=1` trick nodes and 14 `event=2` markers. IDs below are the signed 16-bit value at
  node `ext + 0x24`; names are from the TU3 `scorable` table at `0x820862A8` (24-byte entries). Times are seconds within
  that segment from its first node, including the event node's own frame delta. Segment start times on the route are
  0.000 / 2.967 / 12.517 / 17.133 / 25.383 / 41.883 / 52.700 s.

| Segment | Node @ segment seconds | Scorable ID / internal name |
| --- | --- | --- |
| 2 | 7@3.517; 25@7.100; 28@7.400; 34@7.867; 35@7.950; 36@8.117; 38@8.583 | 96 kickflip; 67 gnd_bsgrab; 128 ollie; 54 bsgrab; 57 bsgrab_right; 55 bsgrab_down; 54 bsgrab |
| 3 | 2@1.383 | 124 popshuvit |
| 7 | 7@3.333; 16@4.183; 19@5.367 | 128 ollie; 26 fs_crook; 111 n_fspopshuvit |
| 8 | 9@4.417; 29@9.117; 37@10.233; 38@10.367 | 124 popshuvit; 67 gnd_bsgrab; 0 fspowerslide; 4 fsrevert |
| 9 | 17@6.783 | 92 heelflip |
| 10 | 39@7.117; 50@8.183; 51@8.367; 52@8.450; 53@8.633; 60@9.233; 61@9.267; 62@9.583 | 96 kickflip; 7 bs_50_50; 14 bs_nosegrind; 7 bs_50_50; 92 heelflip; 6 bs_5_o; 7 bs_50_50; 90 fs_popshuvit |

- The records carry more than trick IDs: each node has an event marker, flag byte and optional extension. For these 24
  trick nodes, the extension's signed spin field at `ext + 0x26` is always zero; extension flags at `ext + 0x27` include
  bit 0 for the launch/trajectory case. RECOVERED TU3 call-chain lead: `GenerateTrickIntents` 8246A2E0 consumes line
  trick intents; `CheckForImpendingTrick` 824691A0 is the scheduling path. Exact timing/trajectory ownership still needs
  mapping before reproducing the trick starts.
- Playback note superseding the earlier gap: `challenge_ai_lines.hpp::apply_scorables` now resolves class and variant
  from the TU3 scorable table. The leader plays exact recorded flip/ollie pop clips when a matching retail clip exists.
  A follow-up also adds retail leaf-clip bridges for class-4 grabs, the four class-5 named grinds in this route, the
  class-9 FS powerslide, and the class-11 FS revert. TU3 event 2 now ends an active leader trick action. These bridges
  improve visibility but remain INFERRED: they bypass retail phase-blend trees and do not reproduce physical/contact
  state, intent magnitude windows or full transitions. See "Reda animation parity audit" below.
- The 14 `event=2` markers (serial/node @ segment seconds / flags) are: 2: 13@4.083/4, 26@7.183/0, 32@7.633/6,
  39@8.717/4; 3: 9@1.917/5; 7: 12@3.800/5, 24@5.767/4; 8: 15@4.950/5, 31@9.350/3, 44@10.750/1;
  9: 23@7.367/4; 10: 45@7.667/4, 58@9.067/4, 69@9.983/5. The current update uses flag mask `0x04` to select
  airborne versus ground samples, but does not dispatch the event-2 markers as separate actions.
- Serial 10 contains 31 samples with flags `0x09` (switch/fakie bit `0x01` and off-board bit `0x08`). Current playback
  selects airborne state/frames from `flags & 0x04`; it does not switch to off-board locomotion/pose for those samples.
- Future implementation constraint: resolve scorable IDs and trajectory behavior from the user's TU3 image (or a
  retail-based installer producer and manifest entry); keep IDA/table dumps as research evidence only. Do not inject
  Rust-pipeline-converted runtime assets or invent trick substitutions.
- TEST SESSION: launched `work/audio-focus-build/tools/deck_viewer/Release/skate3_deck_viewer.exe` for interactive PCU
  Tour with `--mission-inspect ftl_univ_02 --menu-open 0 --mission-entry-input 20:up,40:accept --game-data ../data/big`
  and a long frame limit; `--profile-dir` and `--career-progress-save` point to `work/mission-trail-user-test/` copies.
  The viewer is now enumerated and foregrounded through Computer Use; its title reports `COMPLETED: PCU Tour`. The
  current window is post-completion and is not the ribbon diagnostic view; prior 700/1450 screenshots and completion
  evidence are documented in the follow-trail section above. No career save outside the scratch directory was used.

## Spawn, auto sign-up and Reda animation parity follow-up (2026-11-03)

### Authored player and Reda spawn slots

- **RECOVERED:** the PCU Tour arena locator record `7A81C86ACAE149E4` is at retail locator record base `2224`; the
  `StartLocation` entry begins at `2384`. The EB0009 record at `+0x60` carries 2 matrices and `+0x64` points to their
  table; each slot is 112 bytes. Slot 0 = player `(312.697113,74.117058,-441.032776)`, slot 1 = Reda
  `(310.058167,74.117058,-439.290405)`. Their separation is 2.891 m / 9.487 ft, matching the retail reference HUD
  reading 9.5 ft. Provenance: user's `content/missions.big`, parsed by `tools/mission_data/export.py`.
- `prepare_district.py` emits slot 0 as `Mission::local_start`, slot 1 as `Mission::leader_start` when the retail FTL
  follow distance is nonzero. S3MIS015 serializes the optional leader matrix after prior fields; older bundle versions
  still load. Viewer applies the player's existing +1 m HOST board lift and passes Reda's matrix to `start_leader`.
  **RECOVERED** source data / **INFERRED** host placement equivalence. Generated private output is ignored and not
  shipped.

### Cross-mission authored FTL start-slot census (2026-11-06)

**RECOVERED data:** the current private export of the user's `content/missions.big` has 18 mission-local locator records across six FTL groups. Each has a named `*_startlocator_01` record with spawn matrices; the current in-repo packer selects matrix 0 for the player and matrix 1 for the leader when `FTLMaxFollowDistance` is nonzero. Only the PCU Tour role assignment has been tied directly to retail evidence; other slot roles below remain **INFERRED** from the shared layout and packer convention.

| Mission | Start locator matrices | Slot 0–1 distance | Notes |
|---|---:|---:|---|
| `ftl_dwtn_01` — Chris Haslam | 2 | 4.778 m | two raw indexed transforms |
| `ftl_indu_01` — Mike Carroll | 2 | 4.800 m | two raw indexed transforms |
| `ftl_indu_02` — Lizard King | 3 | 6.664 m | slot 2 is 105.377 m from slot 0; role/selection unknown. Separate `ftl_indu_02_spawnloc_01` has one matrix. |
| `ftl_univ_01` — Rob Dyrdek | 2 | 3.162 m | separate `ftl_univ_01_kalis_locator_01` has one matrix; role/selection unknown |
| `ftl_univ_02` — PCU Tour / Reda | 2 | 2.891 m | slot 0 player / slot 1 Reda **RECOVERED**, detailed above |
| `ftl_univ_03` — Shingo's Turn | 2 | 3.162 m | slot 0 `(115.321, 64.164, -232.765)`; slot 1 `(118.149, 64.164, -231.351)` |
| `ftl_ind_01` — Mike Carroll | no record in this export | — | global `Location` string also has no exact locator match; this is an export gap, not proof the retail mission has no start |

**INFERRED with user corroboration:** Shingo's slot 1 minus slot 0 is `(2.828, 0, 1.414)` m. In the shared authored matrix basis this is 3.000 m along local +Z and 1.000 m along local +X, 3.162 m Euclidean. If the PCU Tour slot order carries over (slot 0 player, slot 1 leader), this matches the user's observation that Shingo starts slightly ahead with a small lateral offset. It is the strongest current source-backed spawn lead for that complaint, but no per-mission retail capture has independently assigned Shingo to slot 1. The three-slot Industrial `ftl_indu_02` record and the separate `spawnloc_01` / Kalis matrices are not consumed by the current two-slot host path and need a later targeted check only if that mission is implemented. Matrix positions/counts: `private/mission-data/mission-locators.json`; authored world archive and offsets are retained there. The exporter still has a sibling-reader dependency, so this is not yet an ISO/default.xex + TU3 installer output. No gameplay test was performed.

### Cross-mission distance and end-volume census (2026-11-07)

**RECOVERED cached retail-derived local-data fields:** joined the current seven `follow_the_leaders` catalog rows to their effective `challenge_local_data` records in `private/mission-data/missions/*.json`. The values below are authored mission data; they do not prove the host distance origin or failure behavior.

| Mission | `FTLMaxFollowDistance` | TU3 HUD red threshold (`>0.6 × max`) | Effective `FTLEndVolume` in export |
|---|---:|---:|---|
| `ftl_dwtn_01` — Chris Haslam | 40 m | >24 m | present |
| `ftl_ind_01` — Mike Carroll | 50 m | >30 m | no value in effective record |
| `ftl_indu_01` — Mike Carroll | 50 m | >30 m | present |
| `ftl_indu_02` — Lizard King | 50 m | >30 m | present |
| `ftl_univ_01` — Rob Dyrdek | 50 m | >30 m | present |
| `ftl_univ_02` — PCU Tour | 100 m | >60 m | present |
| `ftl_univ_03` — Shingo's Turn | 50 m | >30 m | present |

All seven effective local-data chains have `OutOfBoundsTime=5`, `AllowObjectiveFailure=false`, both AI/objective session-marker reset flags true, and `AllowSessionMarkersToBeSet=false`. The 5-second value belongs to the separately authored `ChallengeBoundary` path; it must not be substituted for the distance warning threshold or treated as a proven FTL distance-failure timer. The `ftl_ind_01` missing end-volume value is an export/data-join gap until checked against fresh retail archive parsing and its actual end transition. Source export is dated 2026-11-03 and requires sibling Rust readers; this cross-mission table is not a fresh ISO-only regeneration or a runtime comparison. The host's >maximum/1-second failure guard remains **PROVISIONAL** for all records.

### Auto sign-up input edge

- `SetAutoSignUp(photo_univ_08)` is **RECOVERED** from `ftl_univ_02_complete`. Continue processes the result-panel
  button and opens the next map poster in the same frame. Previously `MissionHost::input` could see the held A as a
  new edge on the next frame because the action was withheld before syncing `previous_buttons_`.
- The host now records the real pad state and suppresses mission-entry actions on the transition tick. **Verified**
  muted Release viewer, scratch profile/career only, inputs `20:up,40:accept,3400:accept`, 3500 frames: mission complete,
  Continue chosen, then map confirmation and auto-sign-up for `photo_univ_08`; the log has no `MISSION_ENTRY accept
  photo_univ_08`. Screenshot `work/ftl-parity-followup-continue-20261103/shot-3460.png` shows the poster awaiting A.
  Log: `work/ftl-parity-followup-continue-20261103/run.log`.

### Reda animation parity audit

- **RECOVERED:** `GenerateTrickIntents` TU3 `0x8246A2E0` consumes event 1 as trick start and event 2 as intent-end/clear.
  `CheckForImpendingTrick` `0x824691F0` anticipates classes 1/2. Class 4 grab and class 5 grind intents use the
  per-frame scorable-backed writer `0x82470ED0`; class 9 slides use joined-path deviation; class 11 reverts emit a
  one-shot intent. The TU3 scorable table at `0x820862A8`, `db.big` `scoring_trick`, and retail graph selection show:
  - IDs 67 `gnd_bsgrab`, 54 `bsgrab`, 55 `bsgrab_down`, 57 `bsgrab_right`: `RightAirGrab` / `RightGroundGrab` intents;
    ID 55 additionally writes `TweakY=-1`, ID 57 `TweakX=1`.
  - IDs 7 `bs_50_50`, 14 `bs_nosegrind`, 6 `bs_5_o`, 26 `fs_crook` select retail grind trees by physical grind state;
    their `scoring_trick` tuple arrays are empty, so the line's name alone does not recover exact physical grind contact.
  - ID 0 `fspowerslide` selects the slide tree; ID 4 `fsrevert` emits the one-shot revert intent.
- Current host bridges use retail OnBoard leaf clips when available and respect recorded event start/end. **INFERRED**
  only: class-4 grabs use neutral upright IN/CYC/OUT leaves; the four grinds use matching upright `G_*_CYC` leaves;
  powerslide uses low-speed FS slide leaves; revert uses `R_TURN_180SLIDE_FS_N_0_N`. Dynamic tree branches (twist,
  center-of-gravity, deceleration, ground/air blending), intent values/timing, and physical grind/contact selection
  are not evaluated. Do not describe these as full parity or prove by clip name alone.
- **RECOVERED:** TU3 `Node::GetMatrix` `0x82453AD0` / `0x82453C58` uses the recorded skater quaternion on flag `0x08`
  (off-board); `GetEffectiveBoardOrientationAsMatrix` `0x82453A58` negates basis X/Z on switch bit `0x01`. The host
  now follows these recorded orientation choices. `CheckForImpendingOffBoard` `0x824690B0` looks ahead fewer than 60
  frames and stores a future node before dismount, so changing locomotion only at the bit edge is **PROVISIONAL**;
  current host has not completed off-board graph or board visibility transitions.
- **RECOVERED:** Reda's retail S3SKTR06 model has 101 joints; `Head` binds to OnBoard bone 8, while 31 facial joints
  (including separate roots and Jaw descendants) have no OnBoard match. The earlier skin palette held those roots at
  the actor base while the Head moved during push clips, explaining the face deformation. A leader-only palette bridge
  now copies the animated Head skin-palette entry to these unanimated face joints, matching the existing player's
  rigid-ancestor rule. The implementation is source-backed; close moving-head visual validation is still required.
  All seven OnBoard ride/push clips also contain LEFTHAND, RIGHTHAND and FACE streams; the viewer still ignores those
  streams, so facial expression and procedural hand pose are not parity.
- **RECOVERED:** Reda's 101 joints include 24 direct OnBoard bindings, 34 finger joints, 12 twist/shoulder/upper-leg
  helper joints and 31 facial joints. The AI palette path previously omitted `helpers::update` TU3 `0x82474A80`, leaving
  the helper joints at the actor base and distorting body/limb motion. The leader now receives the same Retail
  `SkaterPresentationDB` bind, `animation/twistbones` ratios and helper update used by the player; the helper roots are
  composed under their authored OnBoard parents and their own RX2 inverse binds. Reda binding diagnostics show 20/20
  helper slot names resolve in the Reda model. Local player's 35-joint bundle has no S3SKTR06 inverse binds, so the
  player's helper-bind numerical comparison is correctly skipped; verify the actual Reda weighted render in close
  screenshots before treating limb behavior as visually proven.
- **Build/evidence:** VS 2026 MSBuild Release `skate3_deck_viewer.vcxproj` in `work/audio-focus-build` exited 0 after
  the Reda face, clip bridge and helper-pass edits. Muted helper smoke run `work/ftl-animation-helper-smoke-20261103/`
  exited 0 at 150 frames, reported `MISSION_LEADER presentation helpers 20/20 skin joints`, and clean Vulkan shutdown
  with zero validation messages. Screenshot `shot-70.png` shows Reda near the recovered spawn but is too early/far to
  validate the trick states. The 3500-frame full-route run after these edits is
  `work/ftl-final-route-verify-20261103/`; its final completion, auto-sign-up and no-auto-accept result must be recorded
  when it exits. Do not touch the user's career save.
- **Buildability blocker:** `private/npcs/leaders/giovanni_reda.s3skater` currently comes from
  `tools/cas/convert_fingers.py` with `--setup-source` pointing at the sibling Rust/recomp tree. It lacks an in-repo
  ISO/default.xex-only producer, so its manifest status is **PROVISIONAL**, playtest-only, and not installer-ready.
  Resolve this before claiming the final game is buildable from the user's own disc + TU3; never ship the converted
  model or other retail assets.

## Challenge complete message (2026-11-03)

- The original `hud2/hudcentral` movie runs in the APT player (`assets/src/hud_central.cpp`, loaded by
  `viewer/examples/pause_menu_host.hpp`). API RECOVERED from its bytecode (`private/hud-data/actions/..._hudcentral.txt`):
  `SetState(4)` = ShowMessage(mcMessageText, `HUDComponents.Central_GetMessageData()`, "center", true,
  `Central_GetAudioHook()`); `SetState(17)` celebratory; `SetState(5)` hides; message data `[0]` text, `[1]` colour
  (0 off-white, 1 red, 2 celebratory). The audio hook is compared against the movie's own `kAUDIOHOOK_*` constants.
- `ScreenManager.mColour_OffWhite` 0xFFFEEC / `mColour_Red` 0x97230B / `mColour_White` 0xFFFFFF: RECOVERED from
  `screenmanager.apt`'s init (PushInt before each SetMember).
- Text `ID_CHALLENGE_CENTRAL_MESSAGE_OBJECTIVE_CHALLENGECOMPLETE` (challenge_local_data `CentralMessageHALIDChallengeComplete`)
  renders "Challenge Complete!" from the movie's own localisation. INFERRED: state 4 with the success hook on
  MISSION_COMPLETE. PROVISIONAL: shown for 3 s (native hide timing not recovered); the movie's
  `Audio.PlaySound(FE_SOUND_CHALLENGE_SUCCESS)` reaches the FE sound dispatcher but the prepared FE bank has no
  `challenge_success` record yet; `Audio.PlayGenCentralMsge` (speech) is not answered.

## Leader rubber band (2026-11-03)

- Mechanism INFERRED from the Skate 2 rewrite (`path_controller.rs`: UpdateRubberBanding 0x824bfa00,
  CalculateRubberBandingForFollow 0x824bf6f8, AdjustDesiredSpeed 0x824bfb80): s = 0 within `min`, rising to 1 at `max`,
  negated when the follower is behind the leader's push direction, set to the wipeout floor while the follower wipes
  out; speed = desired * (1 + scale * s).
- Values RECOVERED from the user's `db.big` (`ai_skater` / `default`, read at runtime): scale 0.125 (DCD5DE4BE3FC0942),
  window 5..15 m (0FCC7FAFFA888C9A, 50442DAE22B63160), wipeout -1 (3DA612F5835FD79C). So the retail leader never stops:
  it rides at 0.875x..1.125x of the recorded pace.
- HOST: applied as the line's playback rate (the leader is not a physical AI skater here).

## Authored FTL end-volume arrival (2026-11-03)

- RECOVERED: each FTL mission's `challenge_local_data.FTLEndVolume` is now retained in S3MIS014 as the exact 64-bit
  trigger GUID. `tools/mission_data/prepare_district.py` resolves the final 8 bytes of the retail RW reference against
  that mission's exported trigger list; the University regeneration resolved all three FTL end volumes.
- PCU Tour's `FTLEndVolume` resolves to GUID `2C70170600260329`, named `ftl_univ_02_spotvolume_01` in the owned
  `private/mission-data-endpoint` export. Its authored box has center `(170.958,66.389,-178.542)`, half-extents
  `(6.8342,2.5002,6.6292)`, and axes from the retail trigger shape; shape/AABB consistency is true.
- HOST point-volume query: `MissionHost::leader_inside_end_volume` tests the leader world position against the exact
  bundled box. On first entry, `leader_arrived` starts the recovered 10 s countdown and `LivingWorldSystem::pin_leader`
  holds the leader, matching `objectives_shared`'s end-volume handler (AI.PinAI, hide meter, start timer). The endpoint
  spline draw is gated by this event, following the user's latest instruction that the arrow appears when Reda reaches
  the end.
- Verification: generated `private/missions/University-endvolume.s3mission` with
  `python -B tools/mission_data/prepare_district.py --catalog private/mission-data-endpoint --out private/missions/University-endvolume.s3mission`
  (S3MIS014, `ftl_end_volumes=3`, `mission_endpoints=3`). Release build: direct VS 2026 MSBuild of
  `work/audio-focus-build/missions/skate3_missions.vcxproj` and `work/audio-focus-build/tools/deck_viewer/skate3_deck_viewer.vcxproj`
  using `/t:Build /p:Configuration=Release /p:Platform=x64 /p:BuildProjectReferences=false /nr:false /v:minimal`;
  both passed. The prescribed `cmake --build ...` stalled at `Checking File Globs`, so direct MSBuild was used.
- After the trigger test passed, regenerated the normal ignored default bundle too: `private/missions/University.s3mission`
  is now S3MIS014 from the same retail export and carries the 3 FTL end-volume GUIDs. The previous default was older;
  this does not alter source control or the user's profile/career files.
- Hidden scratch run, audio muted (`--audio-volume 0`), no script/diagnostic follower, 3550 frames, copied profile and
  career sidecar: exit 0. Log `work/ftl-end-volume-20261103/arrival-proof-muted/run.log` records the exact GUID and
  leader position `(166.81,63.942,-183.637)`, timer start at presented frame 3369, followed by the expected failure
  path when the player remains far away. Screenshots `shot-3350.png` and `shot-3422.png` bracket arrival. The latter
  catches the player wiping out with the camera far from the end; it does **not** visually verify that the world arrow
  is on-screen or correctly oriented. That visual check remains open. Earlier post-retry shots are not arrow evidence.
- Remaining gaps: native overlap policy beyond this authored box test; exact arrow appearance/orientation/lifetime and
  on-screen visibility in a player-following retail-like capture; result-title/content parity; Reda's missing grind,
  powerslide, revert, off-board, face and rig animation paths; native spawn/path selection and auto-sign-up chain.

## Follow trail ribbon (2026-11-03)

- Script side RECOVERED (FTL Lua): `Leader.AddFollowIndicator(1)`, `Challenge.TurnOnFollowTheLeaderTrail`, and the group
  from challenge_local_data `VisualIndicators`. PCU Tour resolves `ribbon_indicator`/`ribbon_spline` `arrow_medium`,
  Offset `(0,1,0)`, `visualindicators` `smallarrow`, and `ribbon_spline_colour` `default` with
  `visual_indicator_blue.Texture`, `visual_indicator_bg_blue.Texture`, tint `(1,1,1,1)`.
- Native AddFollowIndicator route RECOVERED: Leader method callback `0x82C6CC00` resolves the current activity's
  `cVisualIndicatorGroup` and adds a PlayerID record (`tFollowIndicator`) via `0x82D4F470`; that list's recovered direct
  consumer is VisualDirector replay serialization (`VD_FollowTargetInfo`), not an on-screen render call. Keep this
  target-indicator route separate from the blue ribbon until a native draw/source join is recovered. Full addresses and
  active-list limits are in `research/MISSION_SYSTEM_AUDIT.md`.
- RECOVERED (TU3 AddPoint 827B24F8): append only when squared distance exceeds 0.0625 (0.25 m); retain at most 71 points;
  a squared jump above 5.0 resets the indicator. RECOVERED (TU3 Update 827B2720 / Render 827B2BA8 and retail `db.big`
  `visualindicators/smallarrow` layout): width reads fields +60/+64 (0.2/0.15 m), and Render uses a sample count capped at
  10 from +96; +92 is 0.7. The current strip uses the matching 0.175 m total width / 0.0875 m half-width and ten samples.
  The point cap and sampling count yield a maximum 680 interpolated segments for a full 71-point trail.
- RECOVERED shader equation (`visualindicator_defaultPS` in `shaders_final.big`): RGB is the texture RGB multiplied by
  the tint/intensity factor; alpha is texture alpha times tint alpha. The `tools/shader_math.py` read validated both
  `visualindicator_defaultVS` and `visualindicator_defaultPS`. The host passes `sqrt(0.7)` in RGB and tint alpha 1.
- INFERRED geometry: Catmull-Rom interpolation between retained points, a camera-facing two-sided strip lifted by the
  recovered `(0,1,0)` offset, with the background texture alpha-blended then the blue texture additively blended. Fade,
  scroll rate and exact native sampler behavior beyond the capped sample count remain unverified. The host omits retail
  fog/tonemap. `visualindicators` `smallarrow` has other fields at +48..+88; their roles in lifetime/fade/scroll are not
  fully assigned, so no guessed animation was added.
- Root cause RECOVERED from startup ordering and renderer guard: the preloader uploaded 656 APT textures before the
  mission appended the two retail trail textures (indices 656/657). The same-host reuse path then skipped upload, and
  the renderer correctly rejected both batches as out of range. The viewer now compares the texture-table count around
  trail loading and reuploads when it changes, including the retained-preloader case. The runtime log confirms the table
  grows 656 -> 658 before drawing.
- Assets are read directly from the user's `data/big/miscboot.big` entry
  `data/content/textures/vitextures.rx2`, decoded with `assets::decode_rx2_texture`, and appended to the live APT table;
  no converted or copied retail texture is required. This is listed `retail-direct` in `tools/installer_manifest.json`.
- VERIFIED build: CMake cache `work/audio-focus-build` is rooted at this checkout and uses Visual Studio 18 2026. The
  CMake invocation `cmake --build work/audio-focus-build --config Release --target skate3_deck_viewer -- /m /v:minimal`
  stalled at `Checking File Globs` before compiling and was stopped. Direct MSBuild fallback succeeded (exit 0, compiled
  `main.cpp`): `& 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe'
  work/audio-focus-build/tools/deck_viewer/skate3_deck_viewer.vcxproj /t:Build /p:Configuration=Release /p:Platform=x64
  /p:BuildProjectReferences=false /nr:false /v:minimal`.
- VERIFIED run (exit 0, 2500 presented frames, clean shutdown, zero Vulkan validation messages): `work/mission-trail-check/run.log`.
  It uses a scratch copy of `private/profile` and `private/career-progress.s3host`, so the user's save is untouched.
  Log: `MISSION_TRAIL ribbon 8160 vertices, 2 batches` at frames 700 and 1450; `MISSION_OBJECTIVE complete` and
  `MISSION_COMPLETE ftl_univ_02` were reached. The save already marked the mission complete, so this replay did not
  change career progression.
- Screenshots: `work/mission-trail-check/frame-700.png` shows the blue ribbon visibly following the route behind Reda
  across the University plaza; `frame-1450.png` shows it continuing along the route by the ramp. The world pass has
  depth testing enabled (`GREATER_OR_EQUAL`, reverse-Z), depth writes off, and culling off for the ribbons.
- PROVISIONAL: Catmull-Rom curve shape, constant UV/point-distance progression, and tint placement are a visible host
  approximation where TU3 behavior is not fully recovered. The host does not yet port `Spline`/`SplineIndicator` asset
  loading for other indicators or all native lifetime, fade, scroll and post-processing behavior.

## Retail screenshot review and current fixes (2026-11-03)

- User-provided Xenia screenshots are the visual target: the authored signup card says `Stay within 300.0 ft`; gameplay
  shows the compact `PCU Tour` / `Stay within 300.0 ft` card at bottom-right, Reda riding ahead, and a player-to-leader
  distance readout. Further references show the native challenge-failed panel, a respawn at the skatepark, and a
  `Done Proper!` result panel with Continue/Retry.
- RECOVERED: `FTLMaxFollowDistance` is 100.0 in the user's `db.big` `challenge_local_data` record for
  `ftl_univ_02` (collection key `0x4A015D96CB5A928D`, field `0xDB80C761B8EBE94D`). INFERRED: the retail display
  conversion is 3.0 HUD feet per game metre, based on that value and the reference's `300.0 ft`. The signup objective
  and new `hudobjective2` adapter now use that runtime retail value to format `{0:distance.1}`; if the record cannot be
  read, the raw placeholder remains rather than inventing a value.
- RECOVERED: the PCU Tour mission bundle's start transform is the retail locator
  `ftl_univ_02_challengelocator_01` at `(294.641, 74.117, -432.601)`. On accept, the HOST resets the player at that
  position with a 1 m deck lift. The earlier screenshot of a center-screen mission-description banner did not match
  retail; that banner has been removed and the original `hud2/hudobjective2` movie is wired for the bottom-right card.
- The previous ribbon's `(0,1,0)` database Offset was incorrectly treated as a world-up metre. Current geometry uses
  zero added offset so it sits at the leader root / board height. Its oldest-to-newest alpha ramp is INFERRED from the
  user's decay reference. Exact retail spline age/fade and visible history length remain PROVISIONAL. TU3
  `DynamicIndicator::AddPoint` (`0x827B24F8`) confirms a 71-node storage ceiling with oldest-node eviction. The only
  direct caller is an unnamed VIPresentation helper (`0x827AEC80–0x827AEF04`), called each frame from
  `VIPresentation::Update` (`0x827AFA28`); `UpdateCustomizedSplines` is a separate sibling. Initialization at
  `0x827ADA30–0x827ADCE8` populates the helper's `this+400/+404` collection with four DynamicIndicators. Symbol data
  names both `mDynamicIndicator` and a `kRenderType_FollowTheLeader` category, but the exact entry/category and FTL AI
  producer joins remain unproven. The cap does not establish ordinary visible length or alpha fade. See
  `research/MISSION_SYSTEM_AUDIT.md` for the full trace.
  Reda's root transform has not yet been proven to coincide with the board deck at all animations, so this board-level
  placement is a screenshot-guided correction pending native pose recovery.
- The reference `Done Proper!`/Continue/Retry and failure/respawn paths are not implemented yet. The current generic
  `hudcentral` completion text says `Challenge Complete!`, which does not match this screenshot. Retail `endchallenge_small`
  source uses `Mission.Results_GetKilledIt` and `GetEndMissionOptionText`; an adapter for that movie and retry/respawn
  lifecycle still needs to be recovered and connected. Trick animation dispatch, Reda face deformation, and on-board
  push animation remain open (see AI-line trick audit above and model producer below).
- Build attempt after these HUD edits: `skate3_assets.vcxproj` Release `ClCompile` compiled `hud_central.cpp`; viewer
  `ClCompile` could not remove the existing `main.obj` due to a Windows sharing violation (`MSB6003`). No compiler/link
  result is claimed for `main.cpp`, and no screenshot verification was possible after these edits. No running
  MSBuild/CL/link/viewer process was visible at the time of retry. Preserve the old verified executable as stale evidence.

## HUD (2026-11-03)

- RECOVERED: `hudobjective2` at action offsets `0x3A70–0x3A7C` branches on the truthiness of `Objective_GetObjectiveType` (TU3 getter `0x8265CFA0`); active/inactive checkbox rows play `normal`, while type zero selects the fraction row. The mapped-TU3 row producer at `0x82664CC8` copies `cChallengeObjective+1284` to the APT type slot. Its constructor defaults that word to 1 and clears it only when hash-keyed Int16 field `2B245EC6D20A64AA` exceeds 1. The owned `ftl_univ_02_0` retail record omits that field throughout its inherited chain, so the default checkbox type is recovered for this exact PCU Tour row, matching the supplied retail close-up. The current host's follow-distance-based type selection happens to match this record but remains a PROVISIONAL shortcut for other missions; do not treat follow-distance as the retail row-type rule. The updater's runtime dispatcher and all other FTL records remain open. Historical verification for the host screenshot was scratch frame 150 under `work/mission-hud-audit-20261103/checkbox`; the 170-frame viewer run exited 0. The earlier build and five requested CTests verify that older snapshot only, not the later row-type source recovery.

- RECOVERED, source movie/action contract: `hud2/hudobjective2` uses `SetState(1)` for `introCycle`, `SetState(100)` for
  `Show + SetupObjectives`, `SetState(4..7)` to populate rows and `SetState(2)` for `outroCycle`. The adapter now enters
  with state 1 before populating. The title formatter receives the original activity title without adding a `#` lookup
  prefix; ordinary objective progress is an empty value, so the movie draws its native bullet and label without a
  trailing zero. Source: `private/hud-data/actions/data_fe_source_screens_hud2_hudobjective2.txt`.
- RECOVERED: `hud2/huddistance` state 1 shows, 2 hides, 3 invokes `HUDComponents.DistanceMeter_GetData`, 4 plays the
  flash timeline and 5 restores normal. Its native data is `[text, flag]`; the movie goes down the red text-color branch
  when `flag == 0` and leaves its white default when nonzero. `HUDComponentsCmdTranslator::sMethod_DistanceMeter_GetData`
  at `0x8265C978..0x8265C9FC` constructs that 2-element array from native text and integer fields (object offsets +60
  and +92). The host adapter runs this original movie and formats telemetry as one decimal `ft`.
- RECOVERED (TU3): `ChallengeFTLManager::GetDistanceBetweenSkaters` at `0x82569678..0x82569798` obtains both
  `cTriggerTester` base positions through virtual calls, subtracts the 3D positions and returns their Euclidean length;
  missing actors return the native sentinel. The C++ viewer currently supplies a HOST player-root / Reda-root distance,
  so its geometry is an INFERRED proxy for those tester bases pending a matching tester-base producer.
- Screenshot comparison against the user's reference: fresh `work/mission-hud-audit-20261103/distance-color-recheck/`
  frames 150 and 300 show the original compact `PCU Tour` card at lower right and distance text centered low in the
  gameplay viewport. In the reference, `9.5 ft` is white; host samples `37.1 ft` and `48.5 ft` are also white after
  correcting the movie's flag polarity. Vertical placement matches the reference after accounting for the Xenia title
  bar (reference content area begins ~50 px lower); the viewer render has no title bar. Earlier samples were red because
  the host supplied the wrong flag polarity.
- RECOVERED TU3 threshold (native refresh trace below): `mDistance / mMaxDistance > 0.6` sets the warning flag to 0
  (red); otherwise it is 1 (white). For PCU Tour's 100 m maximum the strict transition is above 60 m. The screenshots
  establish movie polarity/placement and white/red samples, but do not independently locate the transition frame.
- RECOVERED movie audit: `hud2/hudtimer` reads `Timer_GetData` and is not selected by PCU Tour's local data;
  `hud2/hudcountdown` reads `Countdown_GetCountdownTime`, uses `#3/#2/#1/#0`, checks `Countdown_IsInStadium` and calls
  original FE countdown sounds. The retail challenge Lua bytecode `0523ffd1...` only adds a HUD countdown in its
  `TeamsEnabled` branch and consumes `TeamIntroductionDelay` / `CountdownDelay`; PCU Tour's branch/event scheduling has
  not yet been wired to this movie. No substitute art is drawn.
- RECOVERED: the `hudcentral` complete-message key now comes from `Mission.central_complete` in the retail local data.
  Its 3-second host hide remains PROVISIONAL because native central-message queue timing is not recovered. Failure,
  return-to-area and team-indication HUD events still need the mission lifecycle event producer.

## Distance (2026-11-03)

- Endpoint presentation now waits for leader_finished() within the active mission. PROVISIONAL: route exhaustion is the current proxy for retail leader FTLEndVolume entry. The prior interactive scratch log reached MISSION_COMPLETE and showed the generic central message, so absence of the retail result panel is independent of the completion event.

- RECOVERED location-indicator range: `AddIndicatorsFromGroup` at `0x82D4F8A8` checks group byte +8776 and indicator byte +88 for value 1, then tests squared XYZ separation from the supplied query position against 400² (float 0x43C80000 at 0x820C6AF0). The comparison is strict at 0x82D4F950–0x82D4F978. Countdown prototype h_1194EBF421D1AC5E instructions 22–37 clears the indicator group and adds its authored entries. The query-position producer and group teardown still need tracing before porting this rule. Interactive Release playtest logged the 47-segment submission at (170.958,66.9383,-178.542), verifying the bundled transform reached the draw path. This log alone does not verify screen appearance.

- Endpoint viewer draw now evaluates owned cubic coefficients and applies the mission-local locator matrix. PROVISIONAL: camera-facing strip, texture style shared with the follow trail, and visibility during the active mission. The static arrow does not use the trail's history fade. Native SplineIndicator width, offset, animation and visibility still need recovery.

- S3MIS012 packs one unambiguous authored endpoint per FTL mission: type-0 objective indicator, ribbon collection to spline GUID, and mission-scoped locator matrix. Full owned-data export to private/mission-data-endpoint reported zero errors. University generation to private/missions/University-endpoint.s3mission reported three endpoint records. Older bundles carry no endpoint. The viewer inspection path now validates the selected mission's bundled GUID instead of using a PCU-specific constant.

- Verified the updated exporter spatial pass using owned data: 5001 arenas, 18 mission-local FTL locators, zero mission-locator parse errors. Output in work/mission-hud-audit-20261103/spatial-check/mission-locators.json includes both PCU Tour transforms with group, stream, arena and record offset. Global signup locator output remains separate. Bundle and viewer consumption are pending.

- RECOVERED world placement: enumerating decoded arenas in owned `data/content/missions.big` finds both authored transforms under group `ftl_univ_02`, stream `cSim_Global.xsf`, asset `7A81C86ACAE149E4`, record type `0x00EB0009`. Existing `export.location_records` decodes `ftl_univ_02_vi_01` at arena offset 2256, translation (170.95805, 66.93828, -178.54189), X axis approximately (-0.707107,0,-0.707106), Y axis up, Z axis approximately (0.707106,0,-0.707107). The same arena contains `ftl_univ_02_startlocator_01` at 2384, translation (310.05817,74.11706,-439.29041). This is distinct from the global signup locator currently packed in the bundle. The exporter presently parses only loose global locators for its locator catalog. Extend the existing arena pass to retain mission-local placements with group provenance, then bind the authored start and indicator records to them.

- RECOVERED placement producer: the PCU Tour record is type 0. Native AddVisualIndicator 0x82D4F7C4 passes +0x18 to 0x82D4F328, which hashes the relocated string at 0x8296EA10 and calls cLocationManager::GetLocationInfo at 0x82910CE8. The matrix is passed to AddLocationIndicator at 0x82D4F0B0 and copied into the indicator. The owned challengebanks/main.bin string at 0x52109 is ftl_univ_02_vi_01. The exporter decodes this field now. The current locator catalog lacks this name, so the native registration source for its transform remains open.

- The viewer now decodes the retail arrow coefficients through BigArchive in indicator_spline.hpp. Release MSBuild passed. The five-frame hidden PCU Tour diagnostic with scratch saves logged 47 decoded cubics and exited 0. The diagnostic uses the recovered PCU-specific GUID, pending general objective indicator selection and the native world placement path.

- RECOVERED arrow spline layout: the 64-byte Pegasus header starts at RX2 offset 0x15B0, with the GUID at +8, flags 9 at +0x30, count 47 at +0x34, and record-relative payload offset 0x15C50 at +0x38. Add the RW4 record base 0xF60 to reach RX2 offset 0x16BB0. TU3 0x827B0958–0x827B0A0C reads that fixed-up pointer and walks 64 bytes per segment, summing four vector coefficients to get each segment endpoint. The fourth vector is the segment start. Across the 46 boundaries, the maximum XYZ endpoint/start difference is 1.22e-7 using the record-relative pointer versus 2.76 units using an absolute RX2 offset. The first start is approximately (0.32533, 1.89858, 0). Geometry decoding is now grounded in owned data. World placement and native rendering still require implementation.

- RECOVERED arrow payload: decoding BIG entries reveals GUID `0001AE2203E38707` at `0x15B8` in `data/content/world/models/visual_indicators_sk82.rx2` inside the user's `data/big/miscload.big`. The RX2 is 218516 bytes. Its arena directory entry 27 has type `0x00EB0021`, offset `0xF60`, size `0x25990`, and contains this GUID. The next GUID at `0x15F8` is 64 bytes later. This was found with the read-only reference BIG decoder by searching decoded XST/XSF/RX2 entries across missions.big (1712 entries), worldDIST_University.big (638), miscboot.big (22), and miscload.big (82). The C++ runtime can use its existing BigArchive reader. Header boundaries, pointer fixups and point payload still need validation before rendering.

- RECOVERED spline header lead: `Spline::InitFromSplineHeader` at `0x827B0490` branches to `0x827B0684` for a non-null Pegasus record. It reads a big-endian word at +0x34, caps it at 64, and copies vector lanes from +0x10 and +0x20 into the spline object. The raw retail BIG search for GUID `0001AE2203E38707` returned no full matches in worldDIST_University.big, miscboot.big or miscload.big in either byte order. This search covers raw archive bytes only. Inspect decompressed stream entries and their asset directories before concluding the payload is missing.

- RECOVERED arrow asset lookup: the PCU Tour objective's `03E671FA364B1D9F` ribbon_indicator inherits through `6F3AF8B8C30B25B6` to default. Its field `8D090C8B5931547A` resolves to ribbon_spline `FB5FDAB5DC2BD228/B094183C726DEB4E`; that record's field `1AFE1B981FB92727` supplies world asset GUID `0001AE2203E38707`. Its tuning ref is visualindicators `2F57F64DD2B4F257/B6DA0E8349C5327F` and the authored offset is (0,1,0). These values independently corroborate the earlier arrow_medium trace. Resolve the GUID in the owned world asset streams and decode its Pegasus visual-indicator header through the native Spline constructor path. The archive filename index has no literal arrow_medium entry.

- RECOVERED endpoint investigation: both `AddTriggerIndicator(..., FollowMeTarget)` sites in `e4701b75…txt` (18–29) and `5a3311f4…txt` (902–920) are gated by RaceType FollowMe and take a leg split-time trigger. They cannot establish the PCU Tour arrow producer. PCU Tour's objective export instead includes an 80-byte authored VisualIndicators entry (source `data/db/challengebanks/main::59A34A6C5074F88A/823BBB3733299CA0`). It references ribbon_indicator class `3297556BECB605E2`, collection `03E671FA364B1D9F`, and ribbon_spline_colour class `F0DB8767D611AF94`. TU3 `cVisualIndicatorGroup::AddVisualIndicator` at `0x82D4F720` dispatches on the decoded record's first word, so the raw vault bytes require schema decoding before using that dispatch. The connection between this authored record and the arrow in the capture remains unverified.

- RECOVERED endpoint transition: volume-entry prototype `h_7D651E5976F7947C` (`fcc98125…txt`, instructions 24–79) compares the event VolumeID against FTLEndVolume and checks competitor index 1 before pinning the leader. Its all-leaders-finished path hides the DistanceMeter and sets up the remaining-time HUD timer. This is a distinct transition from player objective completion. The endpoint arrow still needs its own retail indicator asset and show/hide trace.

- RECOVERED cutoff: TU3 refresh at `0x826647E8` reads current distance (+0xC) and maximum (+0x10) from the data pointer at object +8. At `0x8266481C` it divides with `fdivs`, and at `0x82664824` loads `0x3F19999A` (0.6f) from `0x821EE79C`. The strict greater-than branch stores 0 (red) at object +0x5C, otherwise 1 (white). For PCU Tour's positive 100 m limit, this confirms the existing 60 m threshold and supersedes the earlier Skate 2 inference below. The host still guards against zero limits, while TU3's compare at `0x82664814` skips division only for negative limits. The cutoff is a recovered code constant, so there is no new installer input. This trace does not establish the host distance origin or exact display conversion.

- RECOVERED: countdown Lua prototype `h_1194EBF421D1AC5E` (listing `3f374581…txt`), instructions 139–169, gates distance setup on challenge type Follow. It sets the actor IDs, shows the DistanceMeter for the active group, calls `HUD2.SetupDistanceHUDData(group, FTLMaxFollowDistance, FollowTheLeader.GetDistance())`, then starts distance updates. TU3 binding `0x82850320` parses the two numeric arguments into f30 (maximum) and f31 (current), resolves the group's HUD record, writes current distance at +0xC (`0x82850428`) and maximum at +0x10 (`0x8285043C`), and invokes vtable slot +0x10 after each write. These inputs feed the native component refresh and its recovered `>0.6` color predicate documented above.

- RECOVERED: `FTLMaxFollowDistance=100.0` and `OutOfBoundsTime=5.0` for PCU Tour come from the retail `db.big`
  `challenge_local_data` export. `tools/mission_data/prepare_district.py` now writes S3MIS010 and
  `missions/src/catalog.cpp` reads the FTL scalar, countdown/team delays, OOB/replay waits, booleans, central IDs and
  audio IDs. The generated district report is `private/missions/University.json`; the private bundle is regenerated by
  the retail-data producer and is never shipped.
- RECOVERED distance plumbing: `Lua::ModuleFollowTheLeader::GetDistance` at `0x8284C2C0` exposes manager distance;
  getters for min/max, warning/recovery speech IDs, warning delay and repeat time are at `0x8284C380`, `0x8284C3E8`,
  `0x8284C450`, `0x8284C4B8`, `0x8284C520`, `0x8284C588`. `SetWarningInfo` is `0x8284C318`; start/stop/reset and
  callback methods are in `private/symbol-research/sk83_tu3-resolved-names.json`. The `tFollowTheLeaderWarningInfo`
  runtime producer and exact timing values are still unresolved.
- RECOVERED stategraph distinction: `private/mission-data/logic/bytecode/715895...txt` reads `OutOfBoundsTime` and
  `ChallengeBoundary`, calls `ChallengeTimer.AddCountdownTimer`, displays
  `CentralMessageHALIDReturnToChallengeArea`, then starts the OOB effect. This is the physical challenge-boundary path;
  the five-second timer is not a recovered 100 m follow-distance timer. The boundary object/teleport completion path is
  not yet connected to the host.
- PROVISIONAL viewer distance inputs: the 3D display uses player physics root and Reda root, not native
  `cTriggerTester` base points. The UI conversion `3.0 ft/m` is INFERRED from the reference's 300.0 ft and retail 100 m
  limit. Distance status polarity is RECOVERED from the APT branch, and the strict TU3 `>0.6` transition is RECOVERED
  from the native component refresh above; warning/recovery speech triggers remain open. No value is published when
  leader distance is unavailable.

## Teleports (2026-11-03)

- The S3MIS011 bundle now carries the recovered mission-local StartLocation independently of the global signup transform. University regeneration exported three mission-local starts. The viewer prefers the local start on acceptance, with its existing provisional +1 m deck lift. S3MIS001–010 still load and fall back to the previous transform.

- RECOVERED TU3 symbol ranges: `cChallengeTeleportManager::TeleportPlayer` `0x82D54C90..0x82D54EAC`,
  `TeleportPlayerNow` `0x82D550A8..0x82D5527C`, `OnChallengeSelect` starts `0x82D55BF0`, and
  `SetSessionMarker` is `0x82D55AE8`. The outer teleport queues while delayed or busy; the immediate path dispatches
  through the challenge teleport manager. A queued request stores delay, target location and flags; exact actor/event
  semantics still need a complete call-site audit.
- RECOVERED retail data: PCU Tour `StartLocation=ftl_univ_02_startlocator_01`, `SpawnOffboard=false`,
  `ResetAILinesOnBail=true`, `ResetAILinesOnPlayerUseSessionMarker=true`,
  `ResetObjectivesOnPlayerUseSessionMarker=true`, and `TimeToWaitBeforeReplay=2.0`. These now survive in S3MIS010.
- INFERRED/PROVISIONAL host behavior: start uses the bundled retail locator through the existing player teleport/drop path,
  with the viewer's 1 m board lift. Session-marker use resets Reda's AI-line player to route start; TU3's precise reset
  target has not been proven. Retry/result UI, the two-second restart delay/audio, challenge return-to-area teleport,
  and `Actor::SetTransform` AI placement are not yet fully wired. No new physics path was introduced.

## Reference comparison and latest verification (2026-11-03)

- The user's Xenia reference screenshots show the original `PCU Tour` signup card at x≈96..500 and y≈104..719 in a
  1282x772 window, then the compact objective card lower-right and distance centered low in gameplay. In the viewer's
  1280x720 render, the original signup/objective movie uses the same horizontal card bounds; adding back the Xenia
  title bar (~50 px) aligns the card top/bottom and low-center distance baseline. The old `frame-30-signup.png` is an
  early signup transition and should not be used as the final alignment sample. Latest gameplay images are
  `work/mission-hud-audit-20261103/distance-color-recheck/frame-150.png`, `frame-300.png`, and
  `work/mission-hud-audit-20261103/final-completion-2/frame-700.png`, `frame-1450.png`.
- White comparison: reference `9.5 ft` / `47.4 ft`; viewer `37.1 ft`, `48.5 ft`, `90.5 ft`, `109.8 ft` are white.
  Red probe: viewer `264.6 ft` is red (`work/mission-hud-audit-20261103/distance-red-probe/frame-500.png`).
  The screenshots confirm movie flag polarity and placement, but do not independently locate the transition. The exact
  strict `> 0.6` native predicate and 60 m cutoff for PCU Tour are RECOVERED from TU3 `DistanceMeter` refresh at
  `0x826647E8–0x82664844` (see the native refresh trace above), not inferred from Skate 2.
- RECOVERED input settings remain in the generated `S3MIS010` retail bundle. Distance formatting stays INFERRED at 3.0
  HUD feet per game metre (retail 100 m / screenshot 300.0 ft). The viewer uses host physics-root distance, not TU3
  `cTriggerTester` bases, and its 1.5 s follower is a host teleport stand-in; the run does not verify human gameplay.
- Latest completion run, exit 0, 5200 frames, fresh copy of `private/profile` and `private/career-progress.s3host`:
  `work/mission-hud-audit-20261103/final-completion-2/run.log`. Exact invocation from the repo root (the profile and
  career files are copies made under the named scratch directory):

  ```powershell
  & "work/audio-focus-build/tools/deck_viewer/Release/skate3_deck_viewer.exe" private/board-v4.s3deck private/University.skate --physical-skater --mission-inspect ftl_univ_02 --menu-open 0 --hidden --mission-entry-input "20:up,40:accept" --script-input work/scoring-scripts/ftl_follow.txt --mission-follow-diag 1.5 --game-data ../data/big --frames 5200 --profile-dir "work/mission-hud-audit-20261103/final-completion-2/profile" --career-progress-save "work/mission-hud-audit-20261103/final-completion-2/career-progress.s3host" --mission-shot-at 700 "work/mission-hud-audit-20261103/final-completion-2/frame-700.png" --mission-shot-at 1450 "work/mission-hud-audit-20261103/final-completion-2/frame-1450.png" --mission-shot-at 5000 "work/mission-hud-audit-20261103/final-completion-2/frame-5000.png"
  ```

  Exit 0. It reached the route end, `MISSION_OBJECTIVE complete`, `MISSION_COMPLETE ftl_univ_02`, and
  `HUD_CENTRAL challenge complete shown`; 5000 is after the current provisional hide. The repeated 3900..4150 capture
  run confirms the central message is already hidden by frame 3900, so a dedicated screenshot of its visible window is
  still missing. The result remains the wrong generic `Challenge Complete!` movie for the user's `Done Proper!` reference.
- Requested CTests: `mission_objective_runtime`, `mission_entry_lifecycle`, `mission_career_progress_save`,
  `scoring_rules`, `scoring_retail_vault` all passed when run with `TEMP` and `TMP` set to `work/ctest-temp`. The default
  AppContainer temp directory caused `MoveFileEx` replacement to fail in the career sidecar test; the code passed with
  a writable scratch temp path. Exact test command from the repo root:
  ```powershell
  $env:TEMP = "work/ctest-temp"; $env:TMP = "work/ctest-temp"
  & 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe' --test-dir work/audio-focus-build -C Release -R '^(mission_objective_runtime|mission_entry_lifecycle|mission_career_progress_save|scoring_.*)$' --output-on-failure
  ```
  Release build was already verified via VS 2026 MSBuild for missions/assets/viewer;
  `cmake --build work/audio-focus-build --config Release --target skate3_deck_viewer -- /m /v:minimal` stalls at
  `Checking File Globs`.
- Exact build attempts from the repo root:
  ```powershell
  & 'C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe' --build work/audio-focus-build --config Release --target skate3_deck_viewer -- /m /v:minimal
  ```
  CMake stalled at `Checking File Globs` for about 60 seconds and was interrupted. Direct VS 2026 `MSBuild.exe` Release
  Build passed for `missions/skate3_missions.vcxproj`, `assets/skate3_assets.vcxproj`, and
  `tools/deck_viewer/skate3_deck_viewer.vcxproj`, all with `/p:Platform=x64 /p:BuildProjectReferences=false /nr:false /v:minimal`.
- Remaining requirements from the pasted goal: native distance bases; warning/speech and
  too-far failure/return/teleport path; challenge countdown/team-intro event routing; actual retry/result `endchallenge_small`
  movie; exact `hudcentral` hide and `PlayGenCentralMsge` success/fail sound behavior; AI reset target; and screenshots of
  those missing states. Do not infer them from `OutOfBoundsTime=5`, which belongs to physical `ChallengeBoundary` per the
  recovered stategraph. Keep these open items PROVISIONAL until their TU3/retail producer is verified.

## End-of-challenge screen (2026-11-03, Claude)

- RECOVERED (objectives_shared stategraph Lua `logic/bytecode/9016fb36...`): on the challenge result the handler sets
  option slots `Continue_Retry`, `Retry_Quit`, then `Unknown` for a Win / Kill (else `ChangeDifficulty`), the
  `PlaceNameStringTime` leaderboard columns, the win / fail speech, `OpenContinueRetryDialog(won, killed)` and
  `ChangeState("complete")`. Enum order from `BindEnum<eSk8BEEndMissionOptions>` 82853BA8 (names at 0x821937D8..).
- RECOVERED (TU3): `GetNumEndMissionOptions` 825BC6A0 (counts up to 4 until 12), `GetEndMissionOptionText` 825BC700 +
  resolver 825ECF80 and 128-byte ID table at 0x8221EB28. The `OpenContinueRetryDialog(won, killed)` binding writes `won`
  directly to the end-options state's +61 byte. Raw resolver behavior: `Continue_Retry` -> Continue when +61=0 / Retry
  when +61=1; `Retry_Quit` -> Quit when +61=0 / Retry when +61=1. The first combined option is therefore reversed
  against the stategraph's expected win/loss route; reason remains unresolved. See `research/MISSION_SYSTEM_AUDIT.md`
  before treating any port behavior as retail-confirmed.
- RECOVERED (movie bytecode `hudComponents/endchallenge_small`): option 0 on A, 1 on B, 2 on X; random
  `ID_CHALLENGE_COMPLETE_COMMENT0..18`; `Mission.Results_GetKilledIt` picks the killed / owned panel; FE_SOUND_RESULTS_SCREEN.
- Port: `assets/src/end_challenge.cpp` (EndChallengeScreen runs the original movie), hosted by `PauseMenuHost`
  (`open_end_challenge` / `end_challenge_input`); `tools/deck_viewer/main.cpp` opens it when the central
  "Challenge Complete!" hides, routes A / B / X (Enter / Backspace, scripted accept / decline), Retry ->
  `MissionHost::restart` -> the accept edge re-places the player at the authored start and respawns Reda.
- INFERRED: an FTL completion is eChallengeFlow.Win (not Kill), so Killed It = false and the options are A Continue,
  B Retry. PROVISIONAL: the 3 s central-message hold before the screen; the game keeps running behind the screen
  (retail `Pause.EnablePauseMenuAndBackpack` / `Progression.LockForPresentation` not ported); no win speech.
- Verified (Release `skate3_deck_viewer`, work/audio-focus-build, scratch saves): `MISSION_END_SCREEN endchallenge_small
  opened (A Continue, B Retry)`; screenshot shows the retail "Stomped!" panel with A Continue / B Retry; scripted B ->
  `MISSION_END_SCREEN choice ID_COMMON_RETRY`, `MISSION_ENTRY retry ftl_univ_02`, Reda respawned.

## Leader tricks (2026-11-03, Claude)

- The challenge lines' scorable IDs are resolved at accept through the TU3 scorable table read from the user's
  `private/menu/tu3-mapped.bin` (scripted producer `tools/prepare_tu3.py`; manifest `executable_image` used_by added):
  `challenge_ai_lines.hpp` `load_scorables` / `apply_scorables` set each node's trick class / variant (pack_aipaths rules).
- The leader pops the recorded trick by name (INFERRED: challenge routines keep their trick, unlike ambient RandomSwap;
  clip base from the scorable name: `n_` -> `N_`, underscores dropped, then the bank's `_IN` / `_D` variants).
- Verified: `MISSION_LEADER tricks: 24 line nodes resolved`; `exact pops 10` = every pop on the route (kickflip x2,
  heelflip x2, ollie x2, popshuvit x2, fs_popshuvit, n_fspopshuvit).
- Still open: grinds (bs_50_50, bs_nosegrind, bs_5_o, fs_crook), the ground grab gnd_bsgrab, fspowerslide, fsrevert
  (no AI clip path yet); air grabs use the existing grab-cycle path; serial 10's off-board samples (flags 0x08).

## Too-far-behind path (2026-11-03, Claude)

- RECOVERED: PCU Tour's stategraph (`objectives_shared`) never fails on the follow distance. Every objectives_shared
  script was scanned: the distance only feeds the DistanceMeter (countdown `h_1194EBF421D1AC5E`); the warning-level /
  `FailureDistance` / `PlayerLost` callbacks belong to `race_shared` (FollowMe races: `70aad447`, `e4701b75`, `cff1a2cc`).
  `ChallengeBoundary` for ftl_univ_02 is a null RefSpec, so the out-of-bounds path (`479f4690`, `8e808004`) has no volume.
- RECOVERED (volume handler `h_7D651E5976F7947C`, `fcc98125...txt`): when the leader (competitor index 1) enters
  `FTLEndVolume`: `AI.PinAI`, hide the DistanceMeter, `FollowTheLeaderDistanceUpdateTimer = -1`,
  `FollowTheLeaderRemainingTimer = ChallengeTimer.AddHUDCountdownTimer(10.0)`, show TimerHUD, `StartTimer`. The timer's end
  is the challenge end evaluated by `h_F391D911B79101B2` (`59f00904`): ChallengeResult Lose ->
  `ShowCentralMessage(CentralMessageHALIDChallengeFailed)` -> the end screen (objectives_shared result handler:
  slots Continue_Retry, Retry_Quit, ChangeDifficulty -> A Retry, B Quit, X Change Difficulty when lost).
- RECOVERED timer HUD: movie `hud2/hudtimer` (states 1 show, 2 hide, 3 UpdateTimerHUD from `HUDComponents.Timer_GetData`
  [text, red flag], 4 flash/big, 5 normal); `TimerHUD::UpdateTime` 82663940: red and state 4 below 10.0 s (0x821963E4),
  state 5 back above. INFERRED: text "M:SS.hh" (GetTimeFromFloat 82663BC0 splits h/m/s/fraction; formatter template at
  0x82FDE25E).
- Port: `MissionHost::leader_arrived` / `follow_remaining` / failure edge (`viewer/examples/mission_host.hpp`),
  `assets/src/hud_timer.cpp` (HudTimerScreen), PauseMenuHost `hud_timer_screen`, main.cpp presentation (failed central
  message in red with the fail hook, then the lost end screen; Retry restarts the failed mission). PROVISIONAL: the leader
  entering FTLEndVolume is detected as the end of his route (`leader_finished()`; the route ends inside the volume);
  `AI.PinAI` = the existing hold at the last node; Change Difficulty is logged (difficulty screen not ported).
- A loss opens `hudComponents/challengefailed_small` (FrontEndState_EndChallengeOptions screen 45; same Mission natives,
  ID_CHALLENGE_FAILED_COMMENT0..4), a won challenge `endchallenge_small` (42). Screenshot: "So you lost, big deal." with
  B Quit, A Retry, X Change Difficulty; scripted A -> `MISSION_END_SCREEN choice ID_COMMON_RETRY`, `MISSION_ENTRY retry`,
  `MISSION_SPAWN accepted at retail locator`. NOT yet confirmed by screenshot: the hud2/hudtimer countdown itself
  (the capture frames came after the timer had expired).
- Verified (Release skate3_deck_viewer, no follow stand-in, scratch saves): `MISSION_FOLLOW leader in FTLEndVolume ...
  10 s remaining timer started`, `MISSION_FAILED ftl_univ_02 (FollowTheLeaderRemainingTimer expired: eChallengeFlow.Lose)`,
  `HUD_CENTRAL challenge failed shown`, `MISSION_END_SCREEN endchallenge_small opened after failure (A Retry, B Quit,
  X Change Difficulty)`.

- PROVISIONAL host loss edge (2026-11-03): to restore the user's requested out-of-distance failure, the active FTL host
  now calls the same loss/result-screen path when the measured player-to-Reda distance is strictly greater than the
  bundled `follow_max_distance_meters` value. PCU Tour's 100.0 value is RECOVERED from retail `db.big`
  `challenge_local_data` and packed by the retail-data mission exporter; this new distance-only failure is not recovered
  retail behavior. The recovered objectives_shared audit above found no distance-only loss callback, and the 100.0 m
  limit is distinct from the inferred 300 ft card display conversion. Keep this branch labelled PROVISIONAL until the
  native FTL failure/warning path is found.
- **Current host guard (source recheck 2026-11-07):** `viewer/examples/mission_host.hpp` accumulates 1 second while
  player-root/Reda-root separation is strictly greater than the bundled maximum; it resets the accumulation while the
  player is wiping out or back in range, and disables this check after the leader-end transition or during the 10 s
  remaining timer. This is a PROVISIONAL implementation of the user's out-of-range failure report, not a recovered
  retail failure rule. Keep it separate from the RECOVERED HUD warning: TU3 makes the distance text red when
  `distance / maximum > 0.6` (for PCU Tour, strictly over 60 m), and separate again from the 5 s
  `OutOfBoundsTime` physical challenge-boundary timer. Retail tester-base distance, warning/recovery speech timing, and
  an actual native too-far loss callback remain unresolved.
- Verified after the change: Release `skate3_deck_viewer` built successfully with the command below. A muted, hidden,
  scratch-profile run (1,200 frames, no follow stand-in) logged `MISSION_FAILED ftl_univ_02 (PROVISIONAL leader distance
  exceeded FTLMaxFollowDistance)` and `MISSION_END_SCREEN challengefailed_small opened`; `SHUTDOWN clean presented=1200`
  and the audio summary reported zero nonzero output blocks. The no-follower 5,200-frame run also exited 0. A separate
  muted 3,600-frame follow-diagnostic run reached `MISSION_COMPLETE` without tripping the distance guard. Its copied
  profile already had PCU Tour complete, so it did not exercise a fresh auto-sign-up. Existing fresh-progression proof
  remains `work/ftl-final-route-verify-20261103/run.log`: Continue opened `photo_univ_08`'s poster and did not accept it.
- Exact Release build command (VS 2026 MSBuild):
  `& 'C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe' 'work\audio-focus-build\tools\deck_viewer\skate3_deck_viewer.vcxproj' /t:Build /p:Configuration=Release /p:Platform=x64 /p:BuildProjectReferences=false /nr:false /v:minimal`
- Muted failure check command:
  `work\audio-focus-build\tools\deck_viewer\Release\skate3_deck_viewer.exe private/board-v4.s3deck private/University.skate --physical-skater --mission-inspect ftl_univ_02 --menu-open 0 --hidden --audio-volume 0 --mission-entry-input "20:up,40:accept" --game-data ../data/big --frames 1200 --profile-dir work/ftl-distance-loss-muted-20261103/profile --career-progress-save work/ftl-distance-loss-muted-20261103/career-progress.s3host`

## Timer HUD on screen, Reda start, sign-up flow (2026-11-03, Claude)

- Timer HUD verified by screenshot: "0:04.98" in the original hud2/hudtimer red font, bottom centre, beside the objective
  card. Two fixes: the movie's root frame action hides the root (ScreenManager owns visibility, screenmanager.apt 0x678),
  so the host keeps it visible while shown; and RECOVERED from TimerHUD::UpdateTime (82663A2C..82663A7C: the rounded
  old / new times are compared with vcmpeqfp) state 4 (flash + big) is sent on every whole-second change below 10 s - the
  movie's flash is a 60-frame fade that stops at alpha 0, so the digits pulse once per second, each with its tick (fe
  `timer_end`, 82663AB0).
- Reda start (RECOVERED locators, checked): PCU Tour's challenge-local EB0009 has a player spawn matrix in slot 0
  `(312.697113,74.117058,-441.032776)` and Reda's in slot 1 `(310.058167,74.117058,-439.290405)`, 2.891 m / 9.487 ft
  apart. Both locators are retained in S3MIS015 and read by the viewer. The first route node is separate; the living-world
  actor now starts from Reda's authored transform and blends into the route over its existing 0.5 s join window (INFERRED
  presentation bridge; avoids snapping to the path head at the first AI update). The sign-up host (global spawn giovanni_reda at
  `ftl_univ_02_challengelocator_01`, (294.64, 74.12, -432.60)) is a separate standing NPC 16.9 m away; it is not
  spawned by the port.
- Continue after completion: the retail completion action of ftl_univ_02 activates `photo_univ_08` (Get Your Trick On),
  whose sign-up locator (160.8, 64.4, -168.3) is 14 m from PCU Tour's end volume. In a scripted run A Continue
  returned to free skate with no confirmation opened (`MISSION_END_SCREEN choice ID_COMMON_CONTINUE`, no
  `MISSION_ENTRY confirmation`); the interactive report of the next sign-up opening is not reproduced yet.
- Sign-up camera: not ported (the gameplay camera stays). Leads: native flow (no Lua calls OpenSignUpPoster):
  cChallengeSignUpManager PlayerAcceptChallenge 82D52C98 / PlayerDeclineChallenge 82D52D68 /
  SetupDPadUpHUDDataFromColliding 82D52EC0, FrontEndState_SignUpPoster (OnLeave 82608F58), cMsgChallengeCamera /
  cMsgNISChallengeCameraInfo, ChallengeManager.SwitchChallengeCamera 828449A8; local data UseStaticCameras false.

## PROVISIONAL / open

- Reset point: the leader goes back to the start of its current link; which point TU3 resets AI lines to
  is not recovered.
- Native `cTriggerTester` base-point producer, warning/recovery speech timing,
  follow-distance failure/return behavior and physical challenge-boundary event routing are not recovered. The S3MIS010
  retail bundle now carries the relevant local fields, but carrying data is not proof the runtime behavior is ported.
- Leader tricks are not animated (the line's trick class comes from the TU3 scorable table, not read here).
- Leader model: only Reda (`private/npcs/leaders/giovanni_reda.s3skater`, `tools/cas/convert_fingers.py`, needs the old recomp
  pipeline) exists; other leaders are not spawned. The older `private/npcs/reda.s3skater` (no finger rig) crashed the viewer
  (access violation a few frames in) when bound to the AI slot; `--mission-leader-model` overrides the path.
- Diagnostic: a wipeout within 90 frames of a `--mission-follow-diag` teleport does not reset the leader (each teleport
  made the standing stand-in wipe out, which looped the leader back to link 2). The `MISSION_LEADER tick` log uses
  `lab.ticks()`, which restarts at every teleport, so its distances are sampled at odd moments.
- Follow indicator renderer is separate from this HUD task. The renderer was verified drawing the original retail
  `visual_indicator_blue` / `visual_indicator_bg_blue` textures; see the ribbon section above. Lifetime/fade alignment
  and model board-root alignment remain provisional.

## Verification

Fresh build: `work/audio-focus-build`, Release, target `skate3_deck_viewer` (VS 2026 CMake), exit 0. Run:

```
workudio-focus-build	ools\deck_viewer\Release\skate3_deck_viewer.exe private/board-v4.s3deck private/University.skate --physical-skater --mission-inspect ftl_univ_02 --menu-open 0 --hidden --mission-entry-input "20:up,40:accept" --script-input work/scoring-scripts/ftl_follow.txt --mission-follow-diag 1.5 --game-data ../data/big --frames 5200
```

Exit 0. Log: `MISSION_LEADER ftl_univ_02 spawned on data/content/aipaths/AIPATH_Challenge_ch_ftl_univ_02.rx2: 7 paths, route serials
11,2,3,7,8,9,10, 71.1 s`, follow indicator requested 1, the leader advancing link 1 -> 6 to the route end (169.8, 63.9, -178.7),
`MISSION_OBJECTIVE complete ftl_univ_02 ftl_univ_02_0 (1/1)`, `MISSION_COMPLETE ftl_univ_02 (career progression applied)`,
`MISSION_LEADER removed`. Not verified: a human following by pad (the follow is the HOST teleport stand-in); session-marker reset in
game; CTest suites not rerun for this change.

Later run (same build folder, after the central message and rubber band; `--profile-dir` / `--career-progress-save` on
scratch copies so the user's career is untouched): `MISSION_LEADER rubber band (db.big ai_skater): scale 0.125 window
5..15 m, wipeout -1`, leader at rate 0.875 while the stand-in trails 20-35 m behind, `MISSION_COMPLETE ftl_univ_02`,
`HUD_CENTRAL challenge complete shown (SetState 4, kAUDIOHOOK_SUCCESS)`; screenshot shows "Challenge Complete!" in
off-white centre screen. The career line says "already completed" because the scratch profile was copied after the
first test run had already completed PCU Tour in the real `private/` career save.

## Claude re-verify and air-frame fix (2026-11-03)

- New HOST diagnostic `--mission-leader-cam` (tools/deck_viewer/main.cpp, after the sign-up camera block): the presented
  camera frames the FTL leader. `--inspection-offset` / `--inspection-look` adjust the framing. The leader's pops are now
  logged as `MISSION_LEADER pop <clip> at frame N (line trick class C, air S s)`.
- Bug: during KICKFLIP_IN_HIGH off the PCU stairs (around frame 290), Reda folded face-down over the board.
  Cause: `living_world_system.hpp` rooted the body in the recorded **board** quaternion for every non-off-board sample.
  In the air that quaternion carries the flip spin, while the pop clip already animates the board.
  Fix (INFERRED): airborne samples (flag bit 2) now use the **skater** quaternion, as the code's own comment intended.
  Ground samples keep the board frame and the switch basis, and off-board samples (bit 3) are unchanged (RECOVERED 82453AD0).
  Evidence: `work/ftl-claude-verify-20261103/leadercam/dense/sheet.png` (before) vs `.../fixed/sheet.png` (after).
- Pushing (R_PUSHLSP/HSP) looked correct in the close-ups. Reda's face looked normal at the countdown
  (`.../face/f-60.png`), but face streams are still not evaluated, so expressions are static.
- The 10 pops seen in one run were kickflip, ollie, pop shuvit, nollie FS pop shuvit, heelflip and FS pop shuvit
  (several twice). Not reviewed: grab and grind leaves (class 4/5) and the landing (straight back to ride, no land clip).
- Playtest fixes, later the same day (INFERRED unless marked):
  - Superseded by the user's latest retail-reference correction: show the endpoint arrow when Reda reaches the authored FTLEndVolume; host visibility is now gated on that event but still needs a live comparison.
  - **Historical note superseded:** a pass removed the PROVISIONAL distance loss because the scanned
    `objectives_shared` scripts did not show a distance-failure callback. A later user correction reported that retail
    does fail a follower out of range, and the host guard was restored with a 1 s hold. Current source behavior and its
    evidence limit are recorded in “Current host guard” above; the retail loss rule itself remains unverified.
  - The distance meter text refreshes at most every 0.5 s (PROVISIONAL).
  - The leader's air board follows the recorded line board quaternion, and the pop `_A` clip is time-fitted to the
    line's air. This fixes the "dark catch" look on kickflips: `work/ftl-claude-verify-20261103/fix4/sheet.png`.
