# Sound: running progress log (branch `sounds`)

Multi-day task (user, 2026-11-09: "start a agent thats full implementing sounds"): the game's sound,
complete and the way TU3 does it. This file is the running log: what is done, what works, how it was
checked, what is next. Newest entry first under "Log". Detailed older evidence stays in
`SOUND_SYSTEM_CONTINUATION.md`, `AUDIO_EVENT_COVERAGE.md` and `PLAYER_FOOTSTEP_AUDIO.md`.

Setup: worktree `..\skate3-sounds` (junctions `private`, `work`, `research\private`, `src\generated` to
the main checkout); build `skate 3 cpp\.TESTING BUILDS\builds\sounds` (VS 2022 generator, Release,
`--parallel 4`, idle priority). IDA: copy `research\private\tu3\symbols\sk83_tu3-sounds.i64`, script
`sounds_dump.py` (same env interface as `cheats_dump.py`), outputs in `symbols\sounds\<run>\`.

## Rules for this work (from the brief)

- TU3 code and data only; record RECOVERED / INFERRED / PROVISIONAL. The Rust `skate-audio` crate is
  NOT an audio reference (user 2026-11-02, PROJECT_MEMORY).
- Never play sound on the user's speakers in tests: `--audio-out null` or `--audio-out wav:<file>`.
- Hidden viewer runs: `--hidden --no-controller`, scratch `--profile-dir` / `--career-progress-save`
  copies, Easy, one at a time, idle priority. Builds `--parallel 4`, `ctest -j 4`, idle priority.
- Decoded audio and banks stay in ignored `private/`. Commit only on `sounds`; never merge or push.

## Findings (2026-11-09)

### Backend

- TU3 (names in the partial-symbol IDB, `symbols\sounds\names1\log.txt`): EA RenderWare Audio Core
  (`rw::audio::core`: `System`, `Dac`, `SndPlayer1`, `GenericPlayer`, `EaXmaDec`, `Layer3Dec` /
  `EALayer3Core`, `ReverbModel1`, `Fir64`, `TimeStretch`) under the game layer `Sk8::Audio`
  (`AudioSystem`, `AudioCore`, `AudioAssetManager`, `MusicSystem` / `MusicCore`, `SpeechSystem`,
  `EmitterSystem` / `Sk8EmitterSystem`, `GlobalEffects`, `NFSMixMap`, and the `SFXObj_*` owners:
  SkateBoard, Contacts, Wheels, Tricks, Clothing, OffBoard, Collision, HandGrabs, Cracks, Whoosh,
  SenseOfSpeed, Ambience, Crowd, Reverb, Emitter, Speaker, Dynamic, Moving, PedestrianSFX /
  PedestrianSpeech, TrafficEngine, Bloom, NIS; controllers SFXCTL_PlayerPhysics / SFXCTL_3DObjPos).
  Music: `Path::PathTrackRWAudioCore*` (EA PathFinder: the `.mpf` project + `.mus` EALayer3 streams)
  driven by `Sk8::Audio::MusicSystem`; Music Player FE is `Sk8::FE::MusicPlayerCmdTranslator`.
  Replay Editor audio channels: `ICELITEUserChannelAudio{Music,Effect,Post,Speech}`.
- C++ port: no shared mixer. Each feature renders its own PCM and opens its own WinMM `waveOut`
  device (`grain_audio_output.hpp` BoardRollingAudio + AEMS class mixer, `aems_flip_audio.hpp`,
  `contacts_audio_stream.hpp`, `world_ambience_output.hpp`, `startup_fe_sound.hpp` FE one-shots (one
  device per one-shot) and press-start bed, `startup_movie.hpp`). MixMap (`mixmap_*.hpp`) is a full
  port of the retail `.mxb` graph; AEMS / Splice evaluators exist per class. All are created in
  `tools/deck_viewer/main.cpp` (~2040-2160) and ticked ~6580-6770; FE in `pause_menu_host.hpp`.

### What decodes

- `tools/prepare_audio.py GAME` runs 14 steps with the pinned vgmstream r2117 (zip SHA-256
  `6c4a8a38...dc6c`) and `skate3_big_extract`: grains (14), collision banks (Skate_Collisions,
  Skate_Metal, HOM_Set_1), sk8_foley, flip-tricks, cloth-tricks, grinds, foot-drag, squeaks,
  wheel-skid, footsteps, board-scrapes, board-rolling (4 Class_rolling banks), ambience (24 beds),
  startup (sk8_menu 63 + press-start bed). `tools/prepare_audio_regions.py` packs the ambience region
  trees from `private/livingworld/<district>.regions.json`.
- Not decoded / no reader at all: music (`audio/music/{Game,World,Ipod}_Stream.mus` + `game.mpf`,
  `world.mpf`, `ipod.mpf`, `overlays.big`), localized speech (`audio/<lang>/`), `post.big`,
  `wheels.big`, the other ~360 AEMS banks (HOM sets 2-5, traffic, peds, emitters, treatments...).

### Which events fire (C++ today; per `AUDIO_EVENT_COVERAGE.md`, last real work 2026-11-02)

- Wired: FE nav up/down + A select (sk8_menu); continuous rolling grains; Class_rolling texture;
  takeoff pop / ollie; landing impact, per-wheel touchdown, surface-pair; push-foot plant; foot-board
  taps / scuffs; dark-catch foot catch; Class_Flips + cloth A/B; grind loop + on/off; foot drag;
  wheel squeaks; wheel skid; c_board_slide; off-board footsteps (shoe AEMS) + jump / apex; region
  ambience beds (University, DownTown, Industrial).
- Absent: seams, sense-of-speed wind / rattles, body slide, cloth falls / flaps, Treatment / long air,
  body / deck / bail collisions, hand grabs, whoosh, cracks, map emitters / crowd / speakers, peds,
  NPC skaters, traffic, speech / announcer, music, Music Player playback, FE back / tab / most of
  the 237 FE records, marker (cellphone) cues, Replay Editor audio, shared buses / reverb / eEQ.

### Why the playtest is silent ("Audio is off in this setup, same as the current playtest")

- No mute flag is involved (`launch.bat` passes no `--mute-audio`). Every gameplay output is created
  only when its decoded folder `private/game-audio/<x>` exists and `<game-data>/../audio/audiofiles.big`
  exists; otherwise it prints `... unavailable` and the game runs silent.
- On this machine `private/game-audio` did not exist (the earlier decode lived on the old G: drive),
  and `private/tools/vgmstream` was gone too. The playtest ships neither `game-audio` nor
  `audio/audiofiles.big` (`--game-data private\game-data\big` has only big/), so it is silent too.
- FE menu sounds: the default decoded folder was `%USERPROFILE%\Documents\Codex\private\startup-audio\
  sk8_menu` (does not exist here); `private/startup-audio/sk8_menu` (which exists) was never tried.

### Why the Music Player plays nothing

- `MusicPlayerScreen` (`assets/src/pause_submenus.cpp` ~355-420) is a UI shell over the settings
  (playlist flags, music volume); song names are placeholders because `ipod.mpf` is not decoded.
  There is no `.mpf` / `.mus` reader, no EALayer3 decoder use and no music stream player in the tree.

## Plan (order from the brief)

1. Audio on end to end in normal play: decoded data present, FE path fixed, one switch for test
   output (`--audio-out`), check every output starts and renders in a hidden run.
2. Skating: wheels by surface/speed, push, pop, landings, grinds/slides, bails, board hits.
3. FE / UI: menus, popups, Replay Editor.
4. Music: PathFinder `.mpf` + XMA2 `.mus` streams, MusicSystem, Music Player, now-playing popup.
5. Ambient / world / living world.
6. Marker-teleport TV static. Ids (marker-static session via the coordinator, 2026-11-09; not yet
   re-checked here): TU3 `UpdateSessionMarker` 82898FC8 calls `GlobalFEPlaySound` with 0xB91C828F
   (marker placed), 0xB602918C (placing refused), 0xD28F7F21 (teleport). That function plays nothing
   for the hold itself (the static hiss); if TU3 has one, look at the listeners of
   `cMsgTeleportEffectAmount` 0xFAF37902 (untraced; cf. the Treatment teleport-amount crackle in
   AUDIO_EVENT_COVERAGE.md). Visual: branch `marker-static` 80b0372, `research/SESSION_MARKER.md`
   "The noise pass" on that branch.
7. `.TESTING BUILDS\sounds.bat` once something is audible (sound ON, save copy, no --hidden).

## Log

### 2026-12-06 - footplant sounds: "our footplants sounds are wrong client side" (Community Edition, branch `online-sync`)

TU3's SFXObj_OffBoard read again for plants (IDB copy `sk83_tu3-footplantsnd.i64`, dumps `symbols/footplantsnd/`; the long
table is in the session notes, `ce-online-sync-tools/footplant_tu3.md`). Addresses: UpdateParams 824E9270, CheckForJumps
824E9678, CheckForCloth 824E9D10, CheckForFootSteps 824E9FD8, UpdateJumps 824E9AB8, UpdateFootSteps 824EAEA8; the audio
PlayerPhysics fill sub_824B0DA8; `AudioPresentation::FillSkaterData` 827A1B78 (not 827F4C48, which is PostFX); the landing
conditioner 82772B88, UpdateHippyJumpStrength 82772D30.

- RECOVERED, NOT CHANGED: a boneless and a no comply (Boneless 602) have no foot sound of their own. The plant publications
  Air 447..450 / 224 are written only by sub_82D71040 from the FootPlantManager, whose "imminent" (626) the KnownAir approach
  sets (82D70070: armed and <= 0.017 s to contact) and whose "in plant" (627) only PhysState_FootPlant::Enter sets (82D704B0 <-
  82D4C568). PhysState_Boneless (Update 82D4C9B8, DoJump, CalcBonelessJump) touches none of them, and 600..602 are
  PHYSICS_CATEGORY_GROUNDTRICK (GetPhysicsCategory 82D2D908), not off board (500..599): CheckForCloth (off board only,
  824E95A8) does not run, the feet bytes 306 / 307 have no writer there (82D785F8 is the off-board states'), and CheckForJumps
  has no edge. What a boneless sounds like in TU3 is what the port had: the level 0 pop (audio tricks 33 / 34) and the landing.
- RECOVERED, NOT CHANGED: the board's landing (LandGround, the L4 layer) at the moment of an aerial footplant is TU3's. The
  record's in-air bit is Air 438, and Update5_ProcessOutput 82DB7604..766C writes it as "state in 200..299 and no wheel in
  contact", so FootPlant 601 ends the air for Contacts and the plant's exit starts it again (no pop: audio trick 31 is excluded).
- FOUND, the plant's foot step played as the LARGEST landing. sub_824B0DA8 forces the landing bucket to 1 unless the filtered
  state was OFFBOARD_AIR within 20 ticks (+0x2CE reloads +720); nothing there reads Air 448. The port kept that window open
  while a plant was on (marked INFERRED), so a plant out of board air stepped with bucket 4 (run `fp_before`:
  `FOOTPLANT_AUDIO tick 447 ... bucket=4`). FIXED (main.cpp): the window is the off-board air's only -> bucket 1.
- FOUND, missing: the jump cloth of a plant's end and of the hippy jump. CheckForJumps starts a jump-up cloth on (1) the rising
  edge of OFFBOARD_AIR while off board (aud_clothing 200AB82413E0FF3D = sk8_foley 65), (2) the rising edge of "the scorable is
  ID_TRICK_HIPPYJUMP, 234" (PlayerPhysics +0x174), (3) the tick a foot plant ends (+0x300, Air 448, fell; any skater, no
  off-board or local test). (2) and (3) pick by the hippy jump strength (+0x130): 0 -> FCBAFB90598F3B83 = 67, 1 ->
  65E8997F265A4191 = 69, 2 -> 76DE6529A45AC896 = 71; the strength is kept (+0x1D8). The jump-up splice (+0x1BC) is freed only by
  the next start or by the apex (UpdateJumps never frees it when it runs out): the tick the vertical speed stops being positive
  with one held, both splices go and the jump-down plays: 66 (A3A1BB4E3ACD6927) after (1), else 68 / 70 / 72
  (F0F46BA2D527E511 / 9913D205D51E5F24 / 8AA9F40C9CEABCA6). The port had (1) only, and ended it on leaving the off-board air.
  ADDED (collision_audio_output.hpp `update_offboard_foley`, `OffboardJumpFrame`; cues read from db.big `aud_clothing default`).
- RECOVERED, the hippy jump strength: UpdateHippyJumpStrength 82772D30 compares PhysOut_Ground +0x12C with aud_clothing
  468752B0BEE65CDB = [0.45, 0.75] (above [1] = 2, above [0] = 1, else 0), and Update5_ProcessOutput 82DB74E4..EC copies
  Processed 2624, the animation's jump strength, to Ground +0x12C. `CollisionAudioTuning::hippy_level(out.jump.jump_strength)`.
- FOUND: while a plant is on (Air 448) FillSkaterData gives BOTH feet the plant contact's surface (Air 224); the port gave it
  to the planted foot only (INFERRED). FIXED.
- FOUND: the shoe step's "initiate jump" (UpdateFootSteps: its ten ticks after a plant, OR a jump-up splice held) stayed true for
  the rest of the session after the first off-board jump (`offboard_jump_held_` was never cleared). FIXED: it is the held splice.
- The other players' skater (branch online-sync): the heard skater's OffBoard gets the same three starts from its record
  (`raw_scorable_id == 234`, `is_foot_planting`, `hippy_jump_strength`), and this port now sends `hippy_jump_strength` (it was 0).
- RUN (hidden, `--script-realtime`, sound to a WAV, University, Easy; `tools/deck_viewer/scripts`):
  * `footplant.txt` (100 -> 103 -> 201 -> 601 -> 201 -> 100): before `bucket=4` at the plant and no cloth; after `bucket=1`,
    `CONTACTS_ENGINE offboard plant_jump cue=67` the tick the plant ends, `jump_apex cue=68` 14 ticks later.
  * `hippy_jump.txt`: `hippy_jump cue=69` then `jump_apex cue=70`, twice (none before).
  * `offboard_jump.txt`: `jump cue=65` / `jump_apex cue=66` and the walk / carry steps as before. `boneless.txt`: no OffBoard line,
    `takeoff level=0`, as before.
  * Start-up line: `COLLISION_AUDIO jump cloth: up=65,67,69,71 down=66,68,70,72 hippy=0.45,0.75 (10 of 10 from db.big)`.
  * Two clients on the local server, the rider doing the footplant: the watcher logs `plant_jump cue=67` and `jump_apex cue=68`.
- NOT DONE: TU3's "filtered" physics state (OFFBOARD_AIR) is the port's `state == BipedAir`; the step cloth is off board by
  category in TU3 (500..599, BipedAir included), `is_biped` (500 / 502) here; the shoe splice tables sub_82493E60 / 82493690
  were not read. A held jump-up splice with no apex (walking off a kerb) waits for the next one, as TU3's code does.

### 2026-12-05 - the DJ music follows the score multiplier (Community Edition, branch `music-x3-remix`)

Report (pasted by the user): "Freeroam music should switch to the song's remix when entering 3x score mode, as it does in Skate 3
... Freeroam music should pause while the in-game menu is open". TU3 (sounds-music-modes-tu3.md 3 / 3.1, sounds-pathfinder-events.md
in the cpp sound session's notes):
- The "remix" is the DJ songs' second mix (world.mpf: every node branches to the other chain above controller 75). The licensed
  songs (ipod.mpf) have one chain, no second mix, in TU3 too. DJ songs play in DJ zones (University's `all_outdoor` zones, after
  30 km/h held 5 updates).
- DONE, `MusicSystem::update_interactive` = UpdateInteractiveMusic 8249D578: the multiplier word (0x8000 x1.5, 0x4000 x2, 0x2000
  x3, main.cpp `audio_combo_flags`) picks aud_interactive `nomultiplier` / `times15` / `times2` / `times3`, read from db.big at run
  time (fields by the low 32 bits of their keys, the class schema gives the full key): base 15 / 77 / 112 / 111-127, hold 3 / 10 /
  10 / 5 s, boosts x1.5 +1500 -> 76 for 20 s, x2 +1000 -> 115 for 5 s (the line score: INFERRED for TU3's +0xA4), calm 21 after
  3 s bailed. Any multiplier -> the second mix; the drop back waits for the hold / boost timers.
- DONE, `MusicSystem::update_x3`: x3's "big moment" (event 0x162EA22): a hard cut, the song's section-2 stinger, then node D_k in
  its second-mix half (the 25 D_k decoded from the event), latched, again only after 10 s (aud_interactive 0xCDF8A8BD).
- Test aid: `SKATE3_TEST_COMBO=<hex>@<from>-<to>` (lab ticks) pins the multiplier for a stretch of a run.
- RUN (hidden, bug-fix test folder, University, `--audio-out wav:`, pushing 30 s): x1.5 at tick 900-1100: DJ song 9 MB_SkateOn_Main,
  controller 77, node 1760 -> 1920 (second mix), 10 s later 15, 1926 -> 1768 (first mix, the same place). x3 at 900-1200: song 7
  Del_MannyMania_Main, controller 126, big moment = stinger node 5818 (5800 + 3 x 6, as decoded) then node 1556, back to the first
  mix after the 5 s hold (1557 -> 1465).
- cpp (branch `music-x3-remix` from cpp main fa188317, the same change; user: "Yes, cpp too"): hidden University run of the dev
  build, x3 at 900-1200: song 23 JK_Khan_Main, stinger node 5866 (5800 + 3 x 22), then node 5018, the first mix after the hold.
- NOT changed: the pause menu. TU3's FrontEndTrigger 82499468 handles PauseMenu as InGame (sounds-music-tu3.md 1.3): the music
  plays on under the pause menu in the retail game. The report asked for a pause; the user kept retail ("Keep retail", 2026-12-05).

### 2026-11-13 (late) - sound from the game's own files only (for the playtest)

- Every skating and menu sound now starts from the retail audio files alone (audiofiles.big, grains.big, wheels.big,
  MixMapSK8.mxb, db.big): no decoded sound folders needed. Checked from a copy shaped like the playtest on another drive.
- Still silent without the decoded / converted data: world ambience, music, the map's emitter sounds, the per-region reverb
  layer (one default reverb instead), the high-speed "rocket" wind, the press-start bed.

### 2026-11-13 (night) - merged into main

- Main was merged into the branch first (252 commits), then the branch into main. In older entries below, `--script-live 1`
  is now `--script-realtime` (main has its own `--script-live`: one scripted tick a frame), and a `--hidden` run needs
  `--audio-out <null | wav:path>` or `--hidden-audio` to keep its sound objects. The sound code opens files through
  `skate3::io` (main's long-path rule).

### 2026-11-13 (evening) — "still off": retail and port recordings of the same line compared

- Your save has the SFX volume at 10 %. The flip whooshes and the clothing sounds on tricks ignored that slider (their
  code kept its own copy of the game's mixer with the volume pinned at full), so at 10 % they played 20 dB too loud
  against everything else: the dense noise through every trick line in your recording. They now read the game's one
  mixer like every other sound. Replaying your TU3 inputs in the port with a copy of your save, pops, landings and the
  level of the line are within 1-2 dB of the retail clip (relative to the ambience).
- The score multiplier now reaches the mixer as in TU3 (x3 opens the extra pop / landing layers and lifts wheels and
  flips a little; the flip sounds' "fun meter" follows x1.5 / x2 / x3).
- The multiplier sounds are in: reaching x2 plays the game's `multiplyer_2` sound and x3 `multiplyer_3` (the low boom
  after the last landing in your retail clip), from the same HUD rule TU3 uses. On your replayed run it matches the
  retail boom in level and length.
- Not matched yet: the run-jump mount landing is quieter than retail's.
- Details: `research/AUDIO_CORE_PORT.md` ("Retail comparison").

### 2026-11-11 (later) — silent test runs (coordinator: the user hears test runs while gaming)

- `--hidden` now defaults to `--audio-out null` in the deck viewer and the startup viewer
  (`hidden_runs_discard_audio`, audio_device.hpp, first thing in main): the audio runs and is thrown away. An explicit
  `--audio-out device|null|wav:<path>`, `--hidden-audio` (the real device) or SKATE3_AUDIO_OUT overrides it. Every output
  (grain bed, AEMS mixers, Contacts, FE Splices, ambience, music stream, startup movie) goes through s3_waveOut*, so
  all of them follow it. Verified: a hidden push run with no --audio-out logged `AUDIO_OUT mode=null streams_opened=30`.
- MERGE NOTE: main's 89ae3a9 makes `--hidden` set mute_audio unless `--hidden-audio`. When `sounds` meets main, drop that
  post-loop mute in favour of this default (the coordinator's instruction), keeping `--hidden-audio` as "real device".
- `.TESTING BUILDS\sounds.bat` stays audible (the listening build).

### 2026-11-11 (later) — "tricks sound right but everything else, like walking, sounds off; check Drifty's audio work"

Drifty's audio (29d6cc5: footsteps, rolling bed, collision one-shots, ambience) was ported from the Rust skate-audio,
which the user ruled out as a reference on 2026-11-02 (HANDOFF). Checked the walking path against TU3 (sndbody IDB copy;
the `sounds` copy now dies with IDA internal error 1228 on open, left as is):
- FOUND, walking played two steps per footfall. Hidden walk capture: each foot's step fired twice, 8 ticks apart (the
  second on toe-off). TU3 SFXObj_OffBoard::UpdateParams 824E9530 takes foot A / B down from PlayerPhysics +0x2D4 / +0x2D5
  (824B16A0: skater record 98 bits 29 / 28 = OffBoard 307 / 306 or Air 450 / 449, plus the push-contact bytes; the
  port's mapping matches); CheckForFootSteps 824E9FD8 / CheckForCloth 824E9D10 start on the rising edge. The 306 / 307
  feet bytes are (supported && !mute) || force-down (82D785F8), and the walk / run clips carry IsMuteLFoot / IsMuteRFoot /
  IsForceDownLFoot / IsForceDownRFoot, which the Skeleton attribute dispatch 82BDA0D0 (82BDB1A8..22C) turns into
  Processed2484 bits 6 / 7 / 2 / 3. The port never handled those four, so the 9 cm support test alone decided, and the
  ankle dips back under it for a frame or two as the foot rolls off its toes. FIXED (graph_skater.cpp off-board
  attribute table): the walk now steps once per footfall, every 22 ticks; running was already clean.
- FOUND, the step cloth (sk8_foley 62 / 63 / 64 by speed > 2.5 / 7.5 m/s, aud_clothing E12AF885D3C3A168 — those
  values check out) and the jump / apex (65 / 66) were scaled by the MixMap Master output 0 (0.444, -7 dB). TU3's
  UpdateCloth 824EA9C8 / UpdateJumps 824E9AB8 set mfVol = OffBoard level(3 / 9 / 10) / 32767, nothing else. The Master
  object stores outputs 0..3 at +0x28..+0x34 (824D5868) and nothing reads them (its only pointer, AudioSystem +0x2C8, is
  read once, for outputs 7 / 8 by the speakers 82493300). Output 0 = SFX slider x a VU (0x400000A0) duck. FIXED for the
  off-board foley.
- FOUND, missing: while the board is held in hand (OffBoard 311 -> record A4 bit 1 -> PlayerPhysics +0x134, off-board
  +0x2CC), CheckForCloth also plays Skate_Collisions 1121 / 1122 / 1123 on each step (UpdateRattle 824EAC38: level(12)).
  ADDED (carry_A / carry_B in the log).
- OPEN (user decision, changes the trick sounds): the rolling grain bed, the Contacts pop / landing / touchdown voices
  and the other collision one-shots still multiply by the Master output 0 (0.444) as well; the rolling bed also has
  Drifty's PROVISIONAL -9 dB retail-clip calibration. By TU3's code neither belongs there.

### 2026-11-11 — "you're always playing the in-air sound as soon as I'm off the floor; it should fade in"

Measured an ollie (hidden capture, 50 ms windows): the Treatment stream already swells (-77 dB at take-off to -38 dB at
touchdown), the Flips whoosh is the ollie itself, and the one sound that jumps straight in is the wheel spin (-47 dB from
the take-off frame, 10 dB over the rolling bed). How TU3 plays it (IDB copy):
- No fade in TU3 either. ProcessWheels 824CDD28 starts the voice on the in-air edge (controller +0x14C = the player
  record +0x184 bit 31) at mSampleLength x (1 - kmh/50) into a 14.8 s spin-down recording (louder the faster you go);
  StartWheelVoice 824CEAF0 (SnP1 -> Rch0 -> Rsp0 -> Gai0 -> Sen0) posts gain 0, the next frame posts Wheels output 1
  (Gai0's 64-sample ramp). The only swells are in the MixMap: output 1's gated air envelope (+3 dB, 83 ms attack).
- What the port lacked:
  * the wheel occlusion (sub_824B2088): y = clamp01(base (0.7 + 0.3 up.y + 0.3 |fwd.mic|)), base = (1 - clamp(up.mic))/2,
    posted as PlayerPhysics MixMap input 3 (the port posted 0) and kept at controller +0x2A8;
  * the Wheels submix EQ (UpdateSubmix 824CE488): PI20 notch x (4500 - 3700 y) Hz, gain 0.1, Q 20 -> HS20 x 4000 Hz,
    gain 3 - 2.5 y (aud_general `wheels`; HighShelfIir2 = RBJ shelf, 82B43D78): bright when the wheels face the
    listener, dull when the deck hides them (normal riding y ~ 0.875);
  * the start point from the vault length word (14 s, not the decoded 14.81 s), the first start on the manual
    recording (mbPlayData1 +0x60 starts 0), output 5 only while balancing a manual (controller +0x154; the port used it
    whenever a trick was active), the Pn21 pan (raw(0); the port wrote full level to both sides, +3 dB hot).
- FIXED all of those in WheelsAudio / BoardRollingAudio. The take-off level stays where TU3 puts it (-47 dB here):
  TU3 starts the wheel spin abruptly too. SKATE3_MIXMAP_EXPLAIN=<key>:<outputs> prints MixMap node trees (with envelope
  timings) every 6 frames.

### 2026-11-10 (later still) — reverb send audit, class by class ("yes, audit sends")

Method: `tools/aems_wet_trace.py` walks each class program's copy pairs back from every Player node's property-5
(FXWET) record to the packet word that feeds it; the result matches TU3's named Csis structs field for field
(dumped from the IDB: `Class_FlipsStruct` +0x8 wet_Level, `Rolling_Rattle_ClassStruct` +0x1C wetLevel,
`Class_rollingStruct` +0x20 wetLevel, `C_body_slideStruct` +0x18 common_parms_WetFX, ...). Then what TU3's owner writes
there vs the port:

| class (bank) | wet word | TU3 writes | port |
|---|---|---|---|
| Class_Flips (Sk8_Air_Flip_Tricks) | w2 | 0 (`sub_824CC7D8`: `mData.wet_Level = 0`) | 0 |
| cloth_trick A/B (Foley_Cloth) | w6 | 0 (`sub_824CCE48`: `common_parms_WetFX = 0`) | 0 |
| c_cloth_falls, c_body_slide | w6 | not written (0) | 0 |
| Class_Squeaks, Class_Treatment | w2 | 0 / not written | 0 |
| SenseOfSpeed_wind / _rattle | w6 | 0 | 0 |
| Class_Seams | w2 | Cracks level(5) | same |
| Class_grind | w2 | Rail level(5) | same |
| Class_foot_drag | w2 | Contacts level(18) | same |
| Class_wheels_skid | w2 | SkateBoard level(13) | same |
| Rolling_Rattle_Class | w7 | SkateBoard level(16) | same |
| Class_rolling | w8 | level(13), 0 on selector 1; layers level(19) | same |
| c_board_slide | w6 | its level(5) | same |
| playercharacter_footstep | w6 | OffBoard level(6) | same |

So the AEMS sends were already TU3's; the classes that send nothing send nothing in TU3 too. FIXED the one real gap: the
foot-strike Splices (`PlayerFootstepSplice`, push plants included) now feed the env bus through the FootStep SubMix's
env Sen0 at OffBoard level(8) / 32767, latched at each start (`sub_82494188` / `sub_82494550`; HOST: tapped from the
filtered L + R since the Splice PCM arrives panned). Still missing as sounds (so also as sends): the grind on / off
contact Splices (Rail level(5) env, `sub_82498140`), `C_board_tumble` (wet_Reverb w10), the dynamic / moveable object
classes, the water splash Splices (env level(15)).

### 2026-11-10 (later) — "I think the reverb is just fucked completely, look exactly how the game does it"

Re-checked the env network against TU3 itself (IDB copy, partial symbols), not the Rust model:
- Preset struct `Sk8::Audio::tEnvRvrbPresetParms` (0xD4, 53 named fields) and `GlobalEffects` (0x43C) are in the IDB.
  `SFXObj_Reverb::VerbInit` 824DE140 fills it from the aud_reverb record by the same offsets the port uses;
  `GlobalEffects::SetReverbParms` 8248DD18 posts it; `VerbUpdate` 824DE400 / `UpdateReverb` 8248D770 re-post fxlevel,
  notch freq, the filt gains (record +44 / +8) and pans, the tap delays and tap pans 270 / 90. Same as the port.
- Graph (`CreateReverbVoice` 8248EEE8; FourCCs Sus0 Sen0 Gai0 PI20 Del0 RM10 HI20 LI20 Pn21): EnvSendSub (Sus0, 2 Sen0)
  -> EnvSub x2 (Gai0 fxgain, PI20 notch, Sen0 reverb / tap0 / tap1) -> RvrbSub x2 (Del0 max 0.16 s, RM10 1 channel,
  Gai0, 2 Sen0) -> rvrbfiltsub x4 (HI20, LI20, Gai0, Pn21 6 out, Sen0) and rvrbdelaysub x4 (Del0 max 0.46 s, HI20,
  LI20, Gai0, Pn21, Sen0). The reverb is mono; both filt outputs take the same signal (port: same).
- LFO task (`RWAudioLFOTask::RwAudioCoreTimer` 82490B60, `LFOParms` {cycletime, curtime, depth, base, maxrange, out,
  plugin, attribute}): out = base + maxrange x depth x sin(2 pi curtime / cycletime). Notch base = maxrange = f;
  delay base = maxrange = d; pan LFOs drive the *taps'* Pn21 with base 270 / 90, maxrange 90, the right one starting at
  half a period (`PLUGINLFOTYPES` enum). Same as the port.
- ReverbModel1: comb kernel 82B399D0 = w = x - a_M w[n-D] - a_1 w[n-1], y += scale (w[n-D] + b w[n-D-1]) with
  `ConfigureModel` 82B2F150 setting a_1 = -g1, a_M = -g2, b = -g1, scale = 1/6; g1 (`CalculateG1Values` 82B2F2C8:
  0.08 / 0.92 row blend at 48 kHz, brightness divide only on a brightness change), g2 = (1 - g1)(1 - 0.366/T)
  (82B2F590), delays = primes > 48000 d / 344.8 (82B2FEA8), distances (82B2FE00); all-pass 82B389A0 g 0.7, 288
  samples, x 2/channels = 2.0 (82B2FF88). Delay (82B3CF58): w = x + fb t, y = t, whole samples. PeakingIir2 (82B2C658):
  RBJ with A = sqrt(gain), bypass at gain 1. All identical to `aems_env_bus.hpp`.
- Region lookup at the University spawn (294.6, -432.6): tile [320, -448] quadtree path 1,2 -> reverb16
  (C1B2248F0522A937, T 0.37 s, pre-delay 0.125 s, taps 0.16 / 0.175 s x 1.5): a short slap-back pocket; most of
  University is reverb01. Hidden capture: the env return trails the dry seams by 172-180 ms (= the taps), no gaps or
  clicks; scale (Reverb out4) = 0.63.
- FOUND (inputs, not the network): TU3 also feeds the env bus from the board grain chain graph 2 (env Sen0 =
  SkateBoard GetVolumeFromMixer(13) / 32767, `sub_824C8878`), the Wheels submix (env Sen0 = Wheels
  GetVolumeFromMixer(3) / 32767, `UpdateSubmix` 824CE488) and the FlangeSub returns' first Sen0. The port sent none of
  them. FIXED: BoardRollingAudio, WheelsAudio and the AEMS mixers' flange return now send (level 13 measured 0.079).
- Measured with SKATE3_ENV_DEBUG=1 (new): the AEMS mixers that send sit 14-20 dB under their dry; seven mixers send
  nothing (sense_of_speed: WetFX = 0 in TU3 too). Retail Send A / gain ratio (env-bus spec) is 6-15 dB, so the other
  zero-send classes' FX words need a per-class TU3 check. FootStep SubMix env level: posted outside
  `UpdateFootSplices` 82494C08 (not found yet).

### 2026-11-10 (late night) — "the audio sounds off, double check how you're playing it"

- Checked the playback chain: the AEMS voice mixer resamples by each sample's own rate to 48 kHz, its per-voice HPF / LPF
  match the TU3-derived reference, pitch units (value / 4096) match, the evaluator walks every 6 blocks (32 ms = TU3's
  31.999998 ms tick); device mode forwards straight to WinMM. Those were fine.
- FOUND: the port had NO environment (reverb) bus. TU3 sends every standard voice (pre-gain Send A = filtered sample x
  master x FXWET, voice property 5) and the Collision SubMix / owner one-shot buses into a reverb network whose preset
  comes from the `audio_reverb` region layer at the skater (reverb01 by default) or a reverb zone: retail plays
  everything with room / outdoor reverb, the port played everything dry.
- FIXED (this commit): `viewer/src/aems_env_bus.hpp` = the env network (two crossfading sides; EnvSub gain + peaking EQ
  with LFO, pre-delay, ReverbModel1 (six Moorer combs + all-pass), two filtered outputs at 270 / 90 degrees, two LFO-swept
  echo taps), 24 presets from db.big class 204CAC1FD77088B8, the 1 s preset fades, Reverb in0..in6 and the out4 send
  scale; its own 6-channel stream. Every AemsFlipVoiceMixer attaches its Send A automatically; collision voices send at
  their SubMix env output (level output - 10), touchdowns at Contacts level 15. Region packs:
  `prepare_audio_regions.py <Map>.regions.json private/game-audio/regions-reverb/<Map>.s3argn audio_reverb`.
  Hidden runs: University preset c1b2248f0522a937, sends peak 0.046, reverb return peak 0.026, rear / LFE channels now
  carry the reverb.
- Still not like TU3 in the chain: the eEQChain buses 1..7 for AEMS voices (measured routing codes: 8 = SFX Master for
  most, 12 = bus 2 re-rolled for 74 voices in a push run, 0 = bus 0), the owned Contacts voices' (pop / ollie / land) env
  send at level 14, reverb zones (kind 5), Pan2D1 5.1 panning (the AEMS mixer pans stereo), one shared MixMap.
  SKATE3_ROUTE_DEBUG=1 logs voice routing codes.

### 2026-11-10 (night) — board rattle, clothing, bail body hits, Replay Editor cues (user: "why tf are you stopping")

Research notes added to the coordinator's side-session-notes folder: `sounds-body-tu3.md` (body slide, cloth falls,
bail / body collisions, hand grabs, foot drag; TU3 addresses), `sounds-music-modes-tu3.md` (chase / race / DJ zones /
Replay Editor music / overlays / Music MixMap inputs). The user's Rust re-implementation
(`skate 3 recomp/crates/skate-audio`, `skate-game/src/game_audio`) models most player SFX and the world sources; the
helpers checked it against TU3 (it matches on clothing, body impacts, rattle) and the port adapts from it with the GPL
attribution already in docs/licenses.

- WORKS, board rattle (cef6edc): `viewer/src/aems_board_rattle.hpp`. SFXObj_SkateBoard::UpdateRolling 824C6198 re-posts
  Rolling_Rattle_Class (Rolling_Rattles.abk, ctor 824B0248) on every push plant while the primary truck routes a grain
  surface; speed word = clamp01((v - 1) x 3.6 / surface MaxSpeed 0x12275AA8AC4A63FB) x 10000, rattle surface by surface
  key; UpdateRattle 824C80C0 drives it from the SkateBoard object (0x40010000). Also SkateBoard DMix input 4 = foot
  braking or pushing (UpdateRolling). The push "foot strike" CTL +0x14F is a one-frame event (HandleLegFoley plays its
  push-down Splice on it). Hidden push run: one post per plant, PCM active. aud_senseofspeed has no field 0x8CDED925, so
  w11 = 0 in TU3 too.
- WORKS, clothing (293a5d2): push foley (sk8_foley 73 on the push stroke, 74 per plant, eEQChain bus 0;
  CollisionAudioOutput::update_push_foley); `viewer/src/aems_clothing.hpp` c_cloth_falls on the bail's rising edge
  (output peak 0.0067 in a late-flip bail) and c_body_slide from the skeleton-collision regions (posts and runs; its Player
  node does not trigger yet, so not audible: next step is to trace its program with SKATE3_AEMS_DEBUG=1). The AEMS
  interpreter gained opcode 14 (envelope).
- WORKS, bail body hits (94636c4): CollisionAudioOutput::update_body = Contacts::CheckForBodyCollisions 824BC188. Six
  body regions' impacts (|dv . normal| x part weight x 10, 4-frame max, x the bridge speed graph) post head / torso /
  arms / legs against the touched surface through the collision-message pipeline, plus band-2 second message, cloth
  contact and bone-crack / bone-snap / face-hit sweeteners. Hidden late-flip bail: posts on all six regions with audible
  Skate_Collisions voices. Not modelled: the first-hit torso message, the Hall of Meat layer (HOM_Set_1..5), bail grunt.
- Replay Editor (7f351b5): the eight TU3 cues of ProcessEditTimeLineInput 82612C28 (editor_x / b / a_button,
  editor_edit_clip, core_error, editor_left / right / down_marker). Not run-checked: the hidden setup records no take.
- Music: SFXObj_Music in0 = 32767 (no music zone). The FE volume output reads only in5 (explain tree).
- WORKS, hand-on-deck (f886909): grabs play Skate_Collisions 1124 (air) / 1125 (ground) when an IK hand target enters
  the padded deck box and 1126 when it leaves (Contacts 824B85B0). Hidden ollie + double grab: 2 on, 2 off.
- WORKS, marker teleport static (eeae3c5) = item 6 of the original brief: `viewer/src/aems_treatment.hpp`
  Class_Treatment (Treatments.abk, owner 0x40010070), posted once and fed every frame with air time, time until landing
  and the teleport amount (cMsgTeleportEffectAmount = the Go To Marker hold progress, w12 / w13); its program plays the
  crackle. Hidden run: static from the first hold tick to the teleport, output peak 0.17. New prepare step `treatments`.
  The pre-landing treatment did not sound after a small ollie (jump height Air +200 not published, w9 = 0).
- WORKS, world sound emitters (this commit): `viewer/src/world_emitters.hpp` = TU3 EmitterSystem for eVolumeType 1
  (spec: side-session-notes `sounds-emitters-spec.md`). The map's .ems list from the world row, records -> aud_emitter
  (bank, patch, volume, falloff), camera-listener sphere / ellipsoid + core test, 5 MixMap Emitter states in discovery
  order, one c_emitter AemsFlipPatch per started record (shared globals + c_emitter_utility), redelivered every frame
  from the Emitter outputs 4 / 8 / 0 / 5 / 6. New prepare step `emitters` (tools/prepare_emitter_audio.py decodes the 291
  banks that export c_emitter; skate3_big_extract gained `--list` because audiofiles.big is an EB archive). University:
  86 emitters; beside the fountain (`fountain.txt`: spawn 341.5 70 -300) water_fountain + fountains_waterlaps play,
  window peaks 0.09-0.10. SKATE3_EMITTERS_DUMP=1 lists a map's records. Not ported: variant lists, the region random
  one-shot sets (aud_wp_emitters), music / reverb zones.
- WORKS, region random one-shots (d642719): the district's `audio_emitters` region layer at the skater picks an
  aud_wp_emitters set; two weighted loaded entries, interval timer, non-positional c_emitter posts through the shared
  five states. University spawn: Bird_calls_song / Jet_Passby_1 every 10-15 s (window peaks 0.02-0.045). Region packs
  (not a prepare step yet): `prepare_audio_regions.py private/livingworld/<Map>.regions.json
  private/game-audio/regions-emitters/<Map>.s3argn audio_emitters` for University / DownTown / Industrial.
- Music zones (6345a49): kind-4 records feed MusicSystem::set_zone; iPod-type zone playlists switch at once inside the
  core, Music in1 / in2 follow the zone. University's 15 zones are all `all_outdoor` (DJ interactive, world.mpf): TU3
  plays the DJ score there after 30 km/h held for 5 updates; NOT ported (needs PathFinder events + the DJ controller,
  sounds-music-modes-tu3.md 3 / 3.1), so the default playlist keeps playing.
- WORKS, sidewalk seams (dd3c0f7): `viewer/src/aems_seams.hpp` = Class_Seams (Seams_Bank.abk, Cracks 0x40010040). The
  earlier "surface pattern missing" finding was wrong: the wheel lines already publish it (surface tag bits 12..15,
  skeleton_feedback.hpp WheelLineState::seam_patterns). 30 Hz process (the console cadence: a hit's w7 holds one console
  frame), grid / distance pattern triggers, material-change transitions, 16 pattern records (class 7242F32831ED3332),
  Common.abk Start_up_Play_ctl for the rnd_call sample shuffles. Hidden University push: transition hits then grid hits
  on the sidewalk (class 10, 3 m) and square patterns, PCM active.
- WORKS, held rolling layers (cb0fe20): Class_rolling layers 0 / 3 (StartActiveSounds / UpdateActiveSounds) and the
  spidercrack layer 5 (seam pattern 1), posted to all four Class_rolling banks.
- WORKS, push-foot lift (52afabd, sk8_foley plant id + 1) and the manual landing (ec0b32c, touchdown kind 4 after a
  manual once 3-4 wheels are down; sample 1050 in a hidden tail-manual run).
- WORKS, DJ interactive zone music (45ce998): world.mpf loads beside ipod.mpf; DJ zones (all_outdoor) start after
  30 km/h for 5 updates; event 0x15EEFA7 = the dj-th section-1 start marker; controller 15 (21 after 3 s bailed);
  0xFFFE random-controller nodes; volume type DJ 3. Spec for PathFinder events: side-session-notes
  `sounds-pathfinder-events.md` (event table, BRANCHTO / WAITTIME semantics, decoded game.mpf chase / race events,
  the x3 stinger event 0x162EA22). Hidden University push: DJ song MB_NoseGrindPig_Main, volume type 3 level 9171.
  Not done: x3 / multiplier layers (no combo multipliers in the port), the DJ stop fade (dj_stopfadeout 3 s; the port
  cuts with the 0.6 s pitch ramp), end-marker repeat 31 loops.
- Body slide still silent: its three Player nodes take inputs but never get control 1 (SKATE3_AEMS_DEBUG=1 dump).
- Test recipes: `bail_flip.txt` (spawn 10 m above the University spawn, late kickflip at tick 78 -> WipeoutGround) is the
  reliable bail; `manual.txt` (push, right stick 0 -0.6 for 90 ticks); `push_fast.txt` also passes the DJ gate; a plain 10 m drop lands cleanly. `grab.txt` (ollie + both triggers), `treat.txt` (LB+DD sets the
  marker, LB+DU held = Go To Marker).
- Not started, findings in the notes: chase / race music need PathFinder events (path_mpf.hpp parses nodes and
  branches only) and game states the port lacks (no security chase, races not playable); DJ zones need the map emitter
  volumes (next: the `.ems` emitter port, which also gives music zones and reverb zones).

### 2026-11-10 (evening) — wind, wheel spin, more FE cues (user: "just keep going ... add as much as possible")

- WORKS, wind (commit d1d22fe): `viewer/src/aems_sense_of_speed.hpp` = SFXObj_SenseOfSpeed. SenseOfSpeed_rattle above
  30 km/h, SenseOfSpeed_wind (TU3 wrapper "tone") on the last speed above 15 km/h (1-10 while bailing); packet layouts
  from the Csis ctors 824B0520 / 824B0388 and the ProcessUpdate store offsets (0 Volume, 1 Azimuth, 2 Pitch, 3 Speed,
  4 25000, 6 WetFX, 7 DryFX, 8.. class data); MixMap object state 1 / 8 = 0x40010080 (az 0, dry 1, pitch 2 / 3, dry 4,
  rocket 5); tuning from db.big aud_senseofspeed `default` by TU3's 32-bit GetData hash = the field key's LOW half
  (method useful for every SFXObj: `skate3_attrib_field_probe db.big --class <cls>` + PROBE_HEX=1, then
  scratchpad-style resolve by low half). Hidden live run: wind post at 17 km/h, rattle at 30 km/h, PCM active.
  Rocket grains (commit dc17b3c): x_jet_rolling GrainPlayer above 35 km/h; NOT run-checked (flat pushing peaks at
  30.5 km/h; needs a downhill run).
- WORKS, wheel spin (d1d22fe): `viewer/src/wheels_audio.hpp` = SFXObj_Wheels: in-air / manual voices from wheels.big
  (new step `wheels`, tools/prepare_wheels_audio.py), start offset by speed (50 km/h scale), MixMap object 0x40010020.
  HoldingBoard / skitch need state the port does not publish (never start).
- Decoded and ready for the next classes: Seams_Bank (234 samples), Rolling_Rattles (18), Bodyslide (20),
  clothes_flap (1) under private/game-audio (step names seams / rolling-rattles / body-slide / clothes-flap).
- FE: Options left / right play core_sfx / speech / music volume left / right on the volume rows and core_nav_left /
  right elsewhere (TU3 8260C258 / 8260D290); Music Player B / X / tab / volume; phone opening cellphone_activate;
  challenge timer reaching zero plays timer_end (TimerHUD 82663940); the objective card's own PlaySound ticks are now
  captured (hudobjective2).
- Board rattle — NOT ported, findings: Csis wrapper ctor sub_824B0248 (class Rolling_Rattle_Class, descriptor
  8302D4F4) is called from SFXObj_SkateBoard::UpdateRolling 824C6198 (at 824C68B0); packet w0 0, w1 0, w2 4096, w3 =
  arg clamp 0..10000, w4 = arg clamp 0..8, w5 0, w6 1, w7 0, w8 25000, w9 0, w10 0x7FFF, w11 = arg clamp 0..32767.
  UpdateRattle 824C80C0 sets volume 0x7FFF, hiPass = level 6, azimuth = raw 0, pitch = output 3, manual = level 16,
  wetLevel = frequency 14, loPass = frequency 15 (SkateBoard object; read the store offsets in its disassembly).
  Next: the creation condition / args in UpdateRolling.
- Seams (SFXObj_Cracks) — NOT ported, findings: ProcessWheels 824C1698 needs the back-truck SURFACE PATTERN (pegasus
  tSurfacePatternType 1..15 -> SurfacePatternToKey(pattern-1, x / z direction) -> an `aud_cracks` collection with
  MinFramesBetweenLeftRight etc.) and InContactWithCrack (crack spacing geometry). GetCrackSurface 824C2428 picks the
  seam type from aud_rails_default by the wheel's audio material (< 94: sfx_map +32 / +36, else the rails table).
  PlaySeam 824C1DF8 alternates a flipper, clamps seam type 0..8 and wheel type hard / soft, then SetDMixInput. The
  port's collision publishes material ids only; the surface pattern must be found in the world collision data first.

### 2026-11-10 (later) — music, Music Player, now-playing popup, Contacts voices, FE cues

Research notes behind this (TU3 IDB copies, Sonnet helpers; side-session-notes folder of the coordinator):
`sounds-music-tu3.md` (MusicSystem / PathFinder / Music Player / chyron, with addresses), `sounds-player-gaps.md`
(every player SFX object vs the port), `sounds-fe-coverage.md` (all 236 fe records vs port screens).
CAUTION: the song table at the end of `sounds-music-tu3.md` has its NAMES in the wrong order; the exe's static
IPOD list (8302E108 ids / 8302E048 names) is the right order, checked against the MPF song durations (Debaser
168 s, Goodbye Horses 369 s, Cracklin' Rosie 172 s, Disorder 205 s).

- WORKS, music (commit dca0972): `viewer/src/path_mpf.hpp` (PathFinder 5.03 reader), `music_stream.hpp`
  (gapless segment queue, gain + pitch ramps, s3_waveOut), `music_system.hpp` (MusicSystem subset: World mode =
  shuffled ipod_playlist with TU3's per-playlist history skipping songs disabled in the Music Player; Music
  Player mode = the player's playlist; Off; FE Replay / Loading pause = 0.6 s pitch ramp "tape stop"; gain =
  SFXObj_Music volume output for the vol type / 32767 x the song's playlist volume). Music data:
  `tools/prepare_music_audio.py` (step "music" of prepare_audio.py; commit 45988d7). Hidden run: song chosen,
  vol type 5 level 10290 x 0.95, gapless, 0 underruns. One MusicSystem per process (static in main.cpp).
- WORKS, Music Player (commit 9c34978): real song list / artist / title / album (localized IPOD_<NAME>_*),
  Play / Next / Prev / Shuffle / enable-disable as TU3's playlist boundary, Interactive (World) / Playlist (Music
  Player) tabs switch the music mode, playlist saved in ProfileBackEnd::MusicPlayer through GameSettings.
  Screenshot checked: rows "Bloodstains / Agent Orange", ... The list starts at song 2 on screen (TU3 sends the
  same 46 ids; the movie's own scrolling, not checked against retail).
- WORKS, now-playing popup: main/chyron (EA TRAX card: artist, title, album), raised on each new song in Music
  Player mode (TU3 hook 8249A7E8 checks state 7 only; whether free-skate songs raise it is UNKNOWN), 5 s then the
  outro. HOST glue: the movie's chyron class gets no instance in the port's Apt player (mThis / mScreen
  undefined), so the host plays the movie's own intro / shown / outro labels and sets its three text fields.
  Long lines (2026-12-08, user: "make the text not extend out the edge instead do the ..."): the class's FixUpString /
  FixUpSmallString (RECOVERED from the movie's ActionScript: artist through mcChyron.testlength against artist._width, title
  and album through testlengthsmall against song._width; drop the last character and add "..." while the measuring field,
  autoSize left, is at least as wide) are done by the host too (`hud_central.cpp` fix_up_string), which empties and hides the
  measuring field once it has measured.
- Contacts (commit 63d0e11): take-off / landing Splices now follow their MixMap outputs per frame (pop 2, scrape
  7, ollie L4 12, land L4 13) with TU3's DMix triggers. Pop and take-off roll render. Ollie / land L4 stay at 0:
  RECOVERED their outputs are tied to SFXObj_Music (MixMap 0x40000010; in3 special audio state gives a -84 dB
  floor, in5 = music playing). With music playing they still read 0 in free skate: TU3 likely keeps these layers
  silent there too (INFERRED); not a port bug as far as known. The old "general landing impact" was this layer.
- FE: TU3 GlobalFEPlaySound keys resolved (marker, back, legend, tab, editor_select, park editor). Every
  RetailScreen (all pause submenus, Create-A-Skater) now routes Apt Audio.PlaySound to the host (they were all
  silent); pause crossbar left / right now play fe crossbar_left / crossbar_right (TU3 StartHub 8261B560, the
  port played nav up / down); opening the pause menu plays fe pause_menu (825EB998); level-1 Back plays
  core_b_button; the crossbar "leave" constant was mistyped (0x83ADA44B -> 0x83AD974B = crossbar_out).
- `.TESTING BUILDS\sounds.bat` exists (sound ON, save copy, living world on).

### 2026-11-10 — goal widened: ALL of Skate 3's sounds incl. everything music (user via coordinator)

User goal for today: "start the game sounds going with the goal to implement all of skate 3s sounds
including everything to do with music thats all the ui elements to do with it too". Load: `--parallel 8`,
below-normal priority, one hidden viewer, at most 3 builds machine-wide (scripts wait on the count).

- FIXED, the "exit hang": not a hang. `--script-input` pre-simulates the script while loading and the
  first `SHUTDOWN clean` is the loading window's; the game window then ran on with no script until the
  runner killed it. New `--script-live 1` plays `--script-input` in the frame loop at game speed (the
  script feeds each real-time tick's pad) and ends the run 2 s after the script (`SCRIPT_LIVE done`).
  Also `TRAVEL next ...` is printed when a run returns a map travel.
- WORKS, live hidden run `live1` (University, `--menu-open 0 --advance-ticks 60 --script-input
  ride_ollie_kickflip.txt --script-live 1 --audio-out wav:`): 2 pops (sample 1099, Contacts2 4496),
  3 touchdowns (1051 / 1052, Contacts3 3107 / 7913), Class_Flips posts ollie 28 / kickflip 0, cloth A/B,
  shoes, skid, ambience zone f50e796ac691f118, `SHUTDOWN clean`, exit 0, `AUDIO_OUT mode=wav
  streams_opened=44 seconds=15.5 peak=0.439 rms=0.0072`. WAV: rolling bed ~-48 dBFS RMS, the two pops
  + landings at 5.5-6.5 s and 9-10 s (peaks -9 / -7 dBFS FC), LFE silent.
- KNOWN (unchanged since 2026-11-01): the general landing impact 1095 reads Contacts MixMap output 13
  = 0 on every landing, so it is silent (`landing_impact ... gain=0`). Needs the TU3 writer of the
  Contacts inputs that drive output 13.
- FE native cues RESOLVED: TU3 `GlobalFEPlaySound` 825DFAF0 takes the 64-bit key of an `fe` record
  (Apt `Audio.PlaySound` 825A2BC8 lower-cases the name, `Attrib::StringToLowerCaseKey`). The 32-bit
  constants other sessions noted are one half of that key: low half for the marker / challenge map /
  park editor cues, high half for editor_select. Matched against `db.big` (`skate3_attrib_field_probe
  db.big --class fe` now prints each key): placed 0xB91C828F = `cellphone_place_marker`, refused
  0xB602918C = `cellphone_marker_error`, teleport 0xD28F7F21 = `cellphone_goto_marker`, Back-replay
  0x394015B6 = `editor_select`, challenge map back / legend / tab = `core_b_button` / `map_legend` /
  `core_tab`, all 25 park-editor hashes (`sp_*`, `core_*`). Not an fe record: crossbar leave 0x83ADA44B.
  No 32-bit half repeats across the 237 fe records. PauseMenuHost now plays "FE sound 0x..." cues
  (`fe_sound_by_hash`, `queue_fe_sound`); main.cpp's session marker queues the three marker cues and the
  park editor / world spawner `Sim::sound` hook is bound (it was never connected). Not yet run-checked.
- `.TESTING BUILDS\sounds.bat` written (repo root, `builds\sounds\test-data` save copy, sound ON, living
  world on, no --hidden). Not launched by me (it plays sound).
- Music data: the `.mus` streams are XMA2 in EA SNR/SNS (not EALayer3), 44.1 kHz stereo; `ipod.mpf`
  1380 segments of ~9.5 s (~218 min), `game.mpf` 1074 x ~1.6 s, `world.mpf` 5725 x ~2.5 s; MPF is
  PathFinder v5.3 (`PFDx` 05 03). `overlays.big` (BIG4) holds stinger .snr files (e.g. Chase_Scratch).
  Plan: an installer step decodes them with the pinned vgmstream (no native XMA2 decoder; M: has
  1.5 TB free), the runtime follows TU3's MusicSystem / PathFinder logic. TU3 music research is running
  in a Sonnet helper (notes: side-session-notes `sounds-music-tu3.md`).

### 2026-11-09 — setup, findings, data, test output

- Done: worktree / junctions / build dir reused; full Release build of the untouched branch: OK.
- Done: pinned vgmstream copied from `recomp build\data\tools\vgmstream-win64.zip` (hash matches the
  pin) to `private\tools\vgmstream`; `python -B tools\prepare_audio.py "..\skate 3 data\game"` with
  `SKATE3_BIG_EXTRACT=build-main\...\skate3_big_extract.exe`: 14/14 steps OK. Region packs for
  University / DownTown / Industrial written with `prepare_audio_regions.py` (151 / 123 / 267 tiles).
- Done (WIP commit, builds, NOT yet run-verified): `viewer/src/audio_device.hpp` adds
  `--audio-out device|null|wav:<path>` (also env `SKATE3_AUDIO_OUT`). All six WinMM outputs now call
  `s3_waveOut*` (same signatures): `device` forwards to WinMM unchanged; `null` / `wav:` emulate the
  WinMM buffers and one wall-clock mixer pulls every stream into a 48 kHz 5.1 PCM16 WAV (FL FR FC LFE
  BL BR) and prints `AUDIO_OUT mode=... streams_opened= frames= seconds= nonzero_frames= peak= rms=`
  at exit. FE default sample folder now tries `private/startup-audio/sk8_menu` first.
  `tools/audio_wav_report.py FILE.wav` prints length, per-channel peak / RMS and a timeline.
  Deck viewer rebuilt (Release, exit 0). ctest not run yet on this change.
- Hidden run `run1` (University, `--advance-ticks 60 --script-input
  tools\deck_viewer\scripts\ride_ollie_kickflip.txt --script-ticks 600 --audio-out wav:...`; runner
  `scratchpad\run_hidden.ps1`: idle priority, save copy, 400 s self-kill; scratchpad is per-session,
  so rewrite it). WORKS: every output started (FE_AUDIO from `private/startup-audio/sk8_menu`,
  FE_MIXMAP master 14568, BOARD_AUDIO (unresolved wood_ply_soft, as before), AEMS_ROLLING, EQ_BUS0,
  COLLISION_AUDIO, AEMS_TRICKS, AEMS_SHOES, AEMS_GRIND, AEMS_FOOT_DRAG, AEMS_SQUEAKS,
  AEMS_WHEEL_SKID, AEMS_BOARD_SLIDE, WORLD_AMBIENCE); `SCRIPT_DONE launches=2 landings=3`,
  `SHUTDOWN clean ... validation_messages=0`. WAV: 6 ch 48 kHz, sound from 2 s on, peaks FR / FC
  -18 dBFS, RMS about -48 dBFS, LFE silent (as designed).
- BUG (first thing tomorrow): with `--audio-out wav:` the process did NOT exit after `SHUTDOWN clean`
  (the mixer kept writing: WAV reached 353 s; the runner killed its own PID at 400 s, so no
  `AUDIO_OUT` summary line). Something in teardown waits on a virtual stream: look for a destructor
  that loops until `WHDR_DONE` / a `close` that returns `WAVERR_STILLPLAYING` in the emulation
  (FE one-shots `FrontendSound::close`, movie, AmbienceBed, BoardRollingAudio release). Attach a
  debugger or add a teardown trace; also try `--audio-out null` and the default device path for
  comparison (device path is unchanged code, so it should still exit).

- (2026-11-10: the "hang" was the game running on after a pre-simulated script; see that entry.)

### Next (pick up here)

(Updated 2026-11-10 night; done since: rattle, clothing, bail body hits, hands, manual landing, push lift, seams, rolling
layers, Treatment / teleport static, world emitters, random one-shots, music zones, Replay Editor cues; 2026-12-28 a contest's crowd,
CONTESTS.md 8.)
1. Music: a PathFinder event executor in path_mpf.hpp (spec: side-session-notes `sounds-pathfinder-events.md`; DJ songs
   use the start-marker shortcut today), the DJ x3 stinger / multiplier layers, chase (game.mpf, needs a security-chase state in the port) and race
   (needs playable races), challenge replay excerpts (ipod.mpf section 2, event 0x37F4CB), overlays.big stingers,
   Music in6 combo emphasis, the zone volume type (channel map 4).
2. Body slide: c_body_slide posts and runs but its Player nodes never get control 1 (SKATE3_AEMS_DEBUG=1 dumps the
   payload / players / inputs / global reads); cloth falls is quiet (peak 0.0067). Pre-landing treatment: Air +200
   (jump height) not published.
3. Bails: Hall of Meat layer (102..106, HOM_Set_1..5 random set, hom_slo_mo), first-hit torso message 824BCEB0, bail
   grunts (speech), end-of-bail flag (+677).
4. FE: screens the port lacks (hudcountdown 3-2-1-GO, unlock overlay, throw-me, HOM scoring, photo treatment, skate
   reel); the 129 unmapped fe records.
5. World: pedestrians (footsteps / speech / tazer; the living world has peds), traffic (vehicles exist only as
   --lw-test-cars), NPC skaters, speech / announcer, reverb zones (kind 5), skitch (state not published).
6. Mixer: Master inputs from the settings (in1 music / in2 SFX / in3 speech) instead of the per-subsystem SFX
   multiply; one shared MixMap instead of per-subsystem copies; Rocket wind run-check on a downhill.
