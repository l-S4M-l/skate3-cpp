# Playtest bug pass 2026-11-20 (branch bugfix-nov20)

Side session for the coordinator. Worktree `..\skate3-bugfix-nov20` off main 9651413; test build
`.TESTING BUILDS\builds\bugfix-nov20`. Hidden runs: scratch profile under `M:\S3T\bugfix` (deleted at the end).
The worktree's `private` is a folder of junctions to main's `private\*` except `private\cas`, which is a copy
(CAS runs write `private\cas\preview` / `custom.*`; they must not land in the main checkout).

## 1. "Option 2 of the jumper renders very broken (a vertex spike)" - FIXED

The user, after the first search: "it was a hoodie on option 2 that was broken". It is the hoodie's STYLE option 2: Edit Skater
> Merchandise > Hoodies > (any zip-up, e.g. option 2 adidas Trefoil, `hoodie_zipup_male` 9ca4468c26d40737) > Accept > Edit
Clothing "Option 2" = the hood-up wear style `hoodie_zipup_male_hood_up` (9ca58a8c26abbf5a). Reproduced on a copy of the
user's playtest save: a long hoodie-coloured spike from the head to the set's origin.

- Cause: the hood-up models (hoodie_zipup_male_hood_up, hoodie_zipup_logoable_male_hood_up, windbreaker_hoodie_hood_up_male:
  51 joints) skin the hood to the face rig's 15 `Offset_*` joints (Offset_LeftLowerLip .. Offset_UpperLip), which the
  canonical parent table (rx2_skeleton.CANONICAL_PARENT, kept as the old pipeline wrote it) does not know: parent -1. Edit
  Skater swaps parts in place (DebugViewer::replace_character); joints the set's pose does not cover ride on their nearest
  posed ancestor (set_character_joint_poses / ride_on_posed_ancestor), and a joint with no parent got the identity skin matrix:
  its vertices stayed at their model-space bind position while the skater stands at the cac_body spot.
- TU3 resolves bone names against the presentation skeleton (Sk8::RemapBones over SkaterPresentationDB.abin, 131 bones); the
  port already does that for the player, the picker, Party Play and the actors ("==== skin ancestry ====",
  helpers::presentation_skin_parents). The CAS swap now does it too (main.cpp, before replace_character): 19 palette roots
  re-parented for the hood-up hoodie (Offset_* -> Jaw / Face / Head as the presentation skeleton has them, the 4 helpers).
- Check: hidden run on a copy of the user's save, Hoodies > option 2 > Accept > Style option 2 / 3 / 4: hood up over the head,
  open, closed, no spike (before: the spike). Finish -> team photo with the hood up; gameplay load repairs the same 19.
  compose_cas_skater / the saved S3SKTR06 parents are unchanged (cas_geometry_tests compares them with the old pipeline).

### First search (Sweaters, before the user's correction)

- The Sweaters list (Edit Skater > Merchandise > Sweaters; filter TopType "sweater", PruneWearStyles, SortPartList)
  with the playtest's DLC (cas_db `_015`): male 5 entries, option 2 = DLC Analog "Nimrod" `v_neck_male`
  (model f21d52091f1773ba, material 2c7f381700460015, in player1p_00000000.big); female 11 entries, option 2 =
  `v_neck_female` (9e193069b33ef1f4). Without DLC: male option 2 = sweater_pullover_male (Fallen Vertigo material),
  female option 2 = longsleeve_mens_shirt_vneck_female (the only ROPA cloth sweater).
- Every sweater model's reader output checked (scratch tool `cas_scan`): bind-pose positions, edge lengths, palette
  (22 slots, all < bone count), joint table (36 canonical joints), morph streams (fat / thin, dense, remap words 0,
  factor 1.0, max delta 0.16 m like the base sweaters). Nothing out of place.
- In-game (hidden runs, CAS set, `--mission-shot-at` captures): every male entry on the default skater and on a copy of
  the user's playtest save (male, plaid ROPA shirt, cap), every female entry 1..9: all render cleanly at the chest camera.

## 2. Volume sliders only apply after leaving the menu - FIXED

- Cause: Options > Audio Settings writes GameSettings at once and main.cpp writes the sliders into the game's MixMap every
  frame (Master input 1 = music, input 2 = SFX), but the MixMap only TICKED inside the gameplay tick
  (BoardRollingAudio::update). The pause menu holds the game (no ticks), so the Music object's volume output and the
  Ambience object's outputs kept their old values until play resumed. (FE cues already took the SFX slider live.)
- TU3: AudioSystem::Update 0x82485190 runs every frame whatever the game is doing (research/AUDIO_CORE_PORT.md), so its mixer
  follows the sliders at once.
- Fix: a held frame (`pad_sim_held`: the last frame ran no game tick by design) ticks the shared MixMap once after this
  frame's inputs (BoardRollingAudio::held_tick, dt = the frame, max 0.1 s) and hands the world ambience its outputs
  (WorldAmbienceAudio::refresh_shared_outputs); before the Music object's output is read. Gameplay frames are unchanged (the
  game tick still ticks it; frames between ticks at high frame rates do not tick).
- Not ported (as before): TU3's Pause object (MAIN object; in0 / in2 silence the world while paused).
- Check (hidden, `--audio-out wav:`, scratch profile, University, music playing): pause > Game Settings > Audio Settings,
  Music Volume 10 x left: before the fix the recording stayed at ~-29 dB for the whole menu; after it it falls to ~-49 dB
  (the ambience floor) within the presses. Then SFX Volume 10 x left: -46 dB -> silence, still in the menu.

## 3. Exiting Free Play moved the skater back - FIXED

User: "exiting freeplay puts you back where you were in freeplay it should just have you where you were at".
- Port before: opening the Free Play picker from Career saved `session.career_transform` (and the career map); Resume
  Career travelled back to that map and dropped the skater on that saved spot: the spot Free Play was ENTERED from.
- TU3 (RECOVERED, existing decompile research/private/tu3/symbols/freeplayback/r6/8261BC30-c.txt): the crossbar row kinds are
  the item table indices (ReplayEditor 0 .. SoloFreeskate 27, SoloFreeskateOptions 28, SkateFeed 29, Leaderboards 30,
  MusicPlayer 31, ResumeCareer 32, ... ExitPartyPlay 48; strings pe-save/strtab2.txt). Case 32 sends Flow message 30 and calls
  0x8261AFA0 (unpause, pop the crossbar). Message 30 (StateMainGameFlow 0x8270B3D0, research/PARTY_PLAY.md): loading screen,
  UnloadAll, game mode single player, ResetGame, ApplyPlayerAttributes(0): the career skater again, NO world reload and NO
  teleport. Free Play itself never unloads the gameplay world (research/FREEPLAY_BACK.md). So the career goes on where the
  Free Play skater is, as the user says.
- Fix (main.cpp, take_resume_career_request): the request takes the live board transform and the current map as the
  career's (HOST: the port still travels; the arrival restores that spot). Log line `FREEPLAY_RESUME_CAREER here: x,y,z on map`.
  Test hook: SKATE3_SCENE_INPUT action `resume_career` (as the ResumeCareer row).
- Check: hidden run Career -> picker -> Andrew Reynolds -> Free Play -> resume_career: `FREEPLAY_RESUME_CAREER here:
  294.62,74.09,-432.51` and the career arrival `FREEPLAY_RESTORE root=294.62,74.09,-432.51 mode=career`. NOT exercised: moving
  in Free Play first. In hidden scripted runs the Free Play arrival crossbar never closes (back / pause ignored, 0 game ticks,
  so a test teleport never completes), which looks like a hidden-run harness issue (the user leaves the crossbar in play).

## 2b. Volumes went back to the defaults in Edit Skater / the Free Play picker - FIXED

User (mid-session): "the volumes stop working ... and it goes back to default volumes when your in like edit skater or freeplay
select make sure it works in there too".
- Cause: each scene makes its own BoardRollingAudio, whose MixMap starts with the Master inputs at full scale
  (initialise_mixmap). The sets hold the game (scene_picker), so that mixer never ticked: the sliders main.cpp writes every
  frame never reached its outputs, and the music played at the default level for the whole visit.
- Fix: the held-frame tick of section 2 covers the sets (they are held); and a new scene's mixer is seeded with the
  profile's sliders (Master input 1 = music, 2 = SFX) and settled with 5 ticks when it is created (TU3 keeps one mixer for the
  session), so the first frames of a set or a district are not at the defaults either.
- Check (hidden, `--audio-out wav:`): Career > Game Settings > Audio, SFX and Music to 0, then the Free Play picker / Edit
  Skater. main's build (build-main exe): ~-30 dB music for the whole picker visit. This branch: silence in the picker and in
  Edit Skater (before the seeding a ~0.2 s -33 dB blip at the set's first frame; gone after it).

## 4. Pedestrians did not play back in replays - FIXED

- Before: the recorder (viewer/examples/replay_host.hpp) kept the board, the skater's joints, the camera and the hips per sim
  tick; the living-world actors were not recorded (research/REPLAY_EDITOR.md "M living-world actors ... are not recorded (TU3
  records them: LivingWorldPresentation ...)"). The editor holds the game, so the crowd, the traffic and the AI skaters stood
  frozen in their pause-time poses for the whole replay.
- Fix: every kept sample also records the extra actors as the viewer draws them that frame (after every system has posed
  them: living world, sign-up characters, NIS cast): each shown instance's joint poses packed (unit quaternion, millimetres from
  the actor's origin and a scale per axis, all 16-bit: 20 bytes a joint; an unpackable actor keeps its matrices) and the actor
  look slots (colours, fade). Playback blends an actor shown in both samples (rotation as the skater's blend, translation and
  scales lerped) and draws the recorded set over the held world each editor frame (others hidden), then the living world takes
  over again when the editor closes. New DebugViewer getters extra_actor_poses / extra_actor_looks / set_extra_actor_looks.
  The crowd's skin matrices carry ~0.3 % shear and the feet ~1 % non-uniform scale (measured); the packing keeps the scale
  per axis and drops the shear (< 1 %).
- Memory: University with living world on, ~19 actors shown: ~24 KB a tick, ~130 MB for a full 5400-tick (90 s) recording
  (`REPLAY_RECORDING ... actors N KB` with --replay-trace; REPLAY_FRAME lines now print `actors N`).
- Checks: ctest replay_recorder_tests (pack / unpack within 1 mm, a 1 % non-uniform scale kept, shear refused, actors made only
  for kept frames, blending halfway, an actor new in the newer sample taken as it is). Hidden run (living world, 800 frames,
  Back replay, RB play, SKATE3_REPLAY_SHOTS): 18-20 actors per editor frame; frames at take time 4.7 s and 10.9 s show the
  pedestrians at different places, walking.
- Not done: Replay Mode's "skaters visible" flag (the recorded AI skaters are always drawn); particles and audio still not
  recorded.

## 5. Gender switch kept the skin colour and the board - still wrong on main, FIXED

- Main 9651413: SwitchGender only swapped the gendered parts to that gender's defaults; colours (skin), the board (a unisex
  part), morphs and stamps stayed. Checked on a copy of the user's save: the female kept his dark skin and his board.
- TU3 (RECOVERED on copies of the symbol IDB, research/private/tu3/symbols/bugfix-nov20/r1..r7; scan script
  research/private/tu3/symbols/bugfixnov20_scan.py): CASSimManager::SwitchGender 0x825373F8 queues CASSwitchGenderOperation;
  its record step sub_82546418: StoreCurrentOutfitInCloset(record.male ? 0 : 1) (0x82DDF3A0: the record into closet outfit 0
  male / 1 female, and "last worn" for that gender); if the other gender's outfit holds parts, SwitchToOutfit 0x82DDF428
  (recipe bytes, the 13 colourisations, gender, the installed parts, 19 morphs, the texture stamps, stance +0x2010, style
  +0x2014, the body name +0x2031); else CASPlayerInitializer::InitializePlayer 0x8253D470 for that gender (morphs at the
  defaults, truck / wheel 0.7, GetDefaultPartID for every slot - RemovePartID where there is none -, every colour slot at its
  zone's default cac_colour) and StoreCurrentOutfitInCloset for it. The pres side (ReceivePresCASSwitchGender 0x8253BD58) only
  flips the animation set's gender. So the first switch gives that gender's new default skater, and switching back gives the
  old outfit again (the popup: "not all clothing will be used, but will be stored if you want to switch back").
- Port: CasSession::closet (two outfits as whole records, process lifetime) and the switch above in CreateSkaterScreen's Gender
  row; CasSession::default_colour (zone default; slots 3..5 the skin zone). Arms have no IsDefault part (none of 70), so the
  new skater's arms come from Correct (GetArmPartForTorso), which needs the skin colour set: InitializePlayer's explicit zone
  colours give it (with "" the tone was empty and the arms vanished).
- HOST: the profile's own closet bytes (save_cac `closet`, two Outfit v4) are kept as read and not mapped into the session, so a
  gender not worn in this session starts as the new default skater (TU3 would bring back the save's stored outfit).
- Check (hidden, copy of the user's save): male -> female: light default skin, the default blue stampable board, default
  clothes, arms; female -> male again: his dark skin, his board and clothes back.

## 6. Feature: the startup sequence, on by default in the playtest exe

- What existed: the standalone `skate3_startup_viewer` (viewer/src/startup_preview.cpp, VIEW_STARTUP.cmd): the recovered boot
  (ESRB 4 s, fe_movie ea_intro, Press Start) and the new-career flow, but it reads the extracted work/retail-ui and decoded
  local/startup-audio and launches the game as a second process: not usable in the ISO playtest (one exe, retail files only).
  The game exe already had the pieces: the menu host loads FE movies straight from the game's front end archives, and the
  career story plays VP6 movies full screen (StartupMovie + the movie overlay; FFmpeg on PATH, as for the story movies).
- Now (main.cpp "==== startup sequence ====", pause_menu_host.hpp BootScreen): the first scene of the process, before play:
  bootflow/esrb for 4 s, the EA / Black Box movie (db.big fe_movie ea_intro: FileName EA_Blackbox, Folder, volume; A / Start
  skips it after its InterruptTime, 5000 ms), then bootflow/pressstart (intro, SetState(1), titlescreen_startfx; Start / A
  after 1.5 s plays titlescreen_start and SetState(2), the outro 1.4 s later), then play. The game is held and drawn black
  under it, the HUD and the pause menu get nothing (and the pad reaches the menus only once the accepting Start is released),
  and career events wait for it. HOST: the world is loaded first (TU3 loads after Press Start); the new-career welcome flow of
  the startup viewer is not part of it.
- Setting: config.ini [dev] `startup_sequence = on / off` (playtest_config.hpp; in default_text). Unset = on in the playtest
  exe (SKATE3_PLAYTEST_BUILD), off in dev builds. `--startup-sequence` / `--no-startup-sequence` override. Never in a travel's
  arrival, a set, Party Play, or a --hidden / --frames / --screenshot / --menu-input / --script-input / --record /
  --virtual-pad-input run (test hook: SKATE3_TEST_BOOT=1 lets a scripted run show it, pressed with --menu-input pad=).
- tools/make_playtest.py keeps a tester's config.ini and now appends missing new [dev] keys (NEW_DEV_KEYS: startup_sequence)
  with their default comment to its [dev] section; nothing else changes, CRLF kept, a second run adds nothing, a key already
  set (e.g. off) is left alone. Checked on a copy of the user's build-dist config.ini and on synthetic files.
- Checks: ctest playtest_config_tests (60 checks, + startup_sequence on / off / bad). Hidden run with SKATE3_TEST_BOOT=1
  --startup-sequence: ESRB screen (skate 3 logo, copyright, ESRB line) -> EA logo movie (8.94 s, ended) -> Press Start (title
  art, "Press Start to continue") -> accepted -> play; the pause menu stays shut after the accepting Start. Dev build without
  the flag: no boot. The playtest preset itself was not built here (only the default differs: #ifdef SKATE3_PLAYTEST_BUILD).

## 7. "High cam also doesn't work" (+ the no-comply / grind cams) - FIXED

User: "high cam also doesnt work, look exactly how the game does it so its correct, including if theres different cams for like
the nocomplys like there is in low cam".

Cause: Options > Game Settings > Camera Angle toggles GameSettings::camera_angle (+0xBC, saved as Settings +188), but nothing
read it: the camera rig's `choose()` was a transcription of the Low graph only. The grind states of both graphs were also
missing (the rig published `grinding = false`, so SkaterIsGrinding never held).

TU3 (all RECOVERED; graph from miscload.big `data/script/camera/Default_cameragraph.stategraph`, checked token by token against
`cameragraph_low.xml` / `cameragraph_high.xml`):
- CameraManager update 8252FEB0 copies ProfileBackEnd +188 into the camera globals `*(0x83085450)` +20 every update (unless a
  forced type, CameraManager +972 != 2: the races', RACES.md 1). Default_cameragraph: CameraLow when IsCameraTypeActive (82DF4F70) type 0 or observer,
  CameraHigh when type 1. Both share WipeOut and OffBoard; then Skitching (bl_skitching / bl_high_skitching), NPC_Security
  (never: SkaterIsUnderThreat 82DF5050 returns false), OnBoard.
- High OnBoard, in order: FixedInAir (fixed_in_air 1 / 1), HandPlant (handplant), HighBoneless (boneless and launch incline >
  40: highboneless, in 0), FootPlant_From_Low_ollie (footplant with previous shot low_ollie / footplant: footplant, in 0),
  FootPlant (highfootplant, in 0), Grinding (GrindingStop stop_grind out 0; LedgeLeft high_grind_left 1 / 0.3; LedgeRight
  high_grind_right; Default high_grind 0.5 / 0.3), Air (PredictedAirTime > 0.1: Reentry {ShortAir, LowAir, SpineTransfer ->
  bl_high_air; Frontside bl_reentry_fs; Backside bl_reentry_bs; Default bl_high_air}, LowOllie (launch incline > -3, air >
  0.2, max height < 1, landing > -0.5: low_ollie 0 / 0.5), DefaultAir bl_high_air 0 / 1), Ground (Manual high_manual,
  Forwards bl_high_chase). So in High the no-comply / boneless / foot plant and hand plant cams come BEFORE Air (they hold in
  the air), there is no plain Boneless, Road, Turning, OllieAnticipation or PotentialLand state.
- Low OnBoard (compiled): FixedInAir, GrindExitLowOllie (was grinding, ratio < .47, height < 1, air > .15, landing > -.5, off
  the ground: low_ollie 1 / 0.3), GrindExitGround (was grinding, air > .2: grind_exit 0.5), Air (Reentry first, then the
  existing PredictorBugFix .. DefaultAir), HandPlant fs / bs, HighBoneless, FootPlant x2, Boneless, DeathRace (never),
  Grinding (stop_grind 0 / 0.3, bl_grind_ledge_left / right 1 / 0.3, bl_grind 0.5 / 0.3), Road, Ground. The port lacked
  FixedInAir, both GrindExit states, the Reentry substates and Grinding.
- Grind inputs: PhysOut Grinds (bundle 4; publisher 82DF69C0): +316 grinding (Update5_ProcessOutput 82DB794C: substate 1 or 2)
  -> Subject+670 = SkaterIsGrinding (the rig's height mode 2) / SkaterWasGrinding; +0 the grind state's direction -> Subject
  +384 (GrindInclineAngle 82E002A8 = the rig's direction_incline, 90 deg - angle(direction, up), set in the incline tail while
  the bound anchor moves); +320 is-ledge (geometry kind 2) -> Subject+671; +112 the ledge's high side (only stored for a
  ledge) -> Subject+416. 82DF8E80 (the only runtime writer of camera globals +37 / +38 / +39): on the tick a grind starts, no
  side when not a ledge or the deck's horizontal velocity (SkateboardMotion +80 with Y = 0) is under 0.001; else left =
  (normalized velocity x (0,1,0)) . high side < 0, right = not left; held until the next grind start. (Sonnet trace:
  side-session notes bugfix-nov20-grindcam.md; IDA output research/private/tu3/symbols/bugfix-nov20/grindcam, r8..r10.)
- Every grind / High shot exists in the retail profile; the grind shots aim at anchor 0 (the board), so the grind anchor is
  not involved.

Fix: CameraSubject::camera_type (main.cpp: the menu's / preset GameSettings camera_angle every frame), the grind publication
(grind_owner output of this tick's Fill: +316 is taken from the substate word, 1 or 2, as 82DB794C does right after the Fill;
the port's condition() writes +316 a graph tick later, after the camera has read it), the ledge side bytes (publish(),
82DF8E80), the direction_incline tail, and `choose()` with the High graph and the missing Low states. `--camera-angle
low|high` presets the option for test runs (wins over the save like --on-screen-help). The camera trace (--camera-trace N)
now ends with `camtype T grind G [ledge] graph B sub S`.

Checks:
- ctest camera_rig_retail_profile: every shot both graphs name is in the retail profile; High riding = Ground.Forwards /
  bl_high_chase (3.0 m, 30 deg, vs bl_chase 1.8 m, 7 deg), High manual = high_manual, a foot plant in the air keeps
  highfootplant in High (Low: Air first), grinds: high_grind / bl_grind, ledge high side +x while moving +z = LedgeLeft
  (high_grind_left / bl_grind_ledge_left), -x = LedgeRight, 1 m/s on a flat rail = stop_grind, High hand plant = handplant.
- Hidden runs (Easy, scratch profile): research/grind_friction/caveman_planter.txt (the 50-50 on the round planter):
  High bl_high_chase -> Grinding.GrindingLedgeRight / high_grind_right (tick 257) -> GrindingStop / stop_grind (tick 327,
  the grind slows under 2 m/s) -> bl_high_chase after the roll-off; Low the same with bl_grind_ledge_right. Before the
  fix both stayed in the chase with height mode 1 through the grind. footplant.txt: low_ollie -> FootPlant_From_Low_ollie /
  footplant -> low_ollie in both (prev shot low_ollie). boneless.txt: Low shows `boneless` (the flat boneless state); High
  keeps bl_high_chase, as CameraHigh has only HighBoneless (launch incline > 40); its 5-0 / 50-50 afterwards picks
  high_grind_left (High) / bl_grind_ledge_left (Low). grind_ledge.txt misses the ledge in Easy (no grind either way).
- Not checked against a TU3 capture: which side a given ledge counts as (the sign comes from the 82DF8E80 decompile), and
  Low's new Reentry / GrindExit / FixedInAir states in play.
- Not ported: CameraManager +972 forced camera type (no caller found in this pass), Skitching (the port has none).

## 8. "Missing Coach Frank loading messages" - FIXED

The tiploader movie's SetState(Populate) asks the native TipsLoader for six modules (IsXEnabled / UpdateX): Coach Frank, Stats,
Hint, Leaderboard, Feed, Reel. The port answered only IsStatsEnabled / GetStats; every other Is*Enabled returned false, so the
loading screen only ever showed the stats panel.

TU3 (RECOVERED; Sonnet traces in the side-session notes bugfix-nov20-coachfrank.md and bugfix-nov20-tipsel.md, IDA output
research/private/tu3/symbols/bugfix-nov20/coachfrank and tipsel):
- The movie itself (traced in the port's interpreter): UpdateX(enabled) -> UpdateControl(panel, enabled, was_on) plays the
  panel's "on" / "off" animation, and every panel sits at the same place. So exactly one native may be true at a time; with
  Coach Frank, Stats and Hint all true they overlap (seen in a first attempt).
- The natives 825B9E40 .. 825B9F80 read `*(*(StateManagerFrontEnd + 8) + 0xD0)` (FE state table slot 52: the loading-tips FE
  state, ctor 82605860, built once at boot) bytes +196 .. +201, a one-hot "picked now" flag per module. (Not ProfileBackEnd:
  its +196 .. +200 are the skate.feed Options toggles, which the natives never read; the first trace assumed that wrongly.)
- The selector sub_82608598 (via Update 82605CC0 -> 82605F30, then 82605ED0(state, 1) = the movie's Populate): available =
  Coach Frank and Hint always, Stats with local stats rows (or online stats), Leaderboard / Feed / Reel only with the online
  GetTipsLoaderData reply (Feed at most twice a boot). Buckets for the available modules: D the current pick (+196), C picked
  since this OnEnter (+202 .. +207, cleared by OnEnter 82605AA0), A shown no more than the least-shown module (counters +208,
  never reset, min over all six), B the rest; the first non-empty of A, B, C, D gives list[rng % n] (Sk8::Random::RandValue of
  the state's +244). So offline: the first three loads show Coach Frank, Stats and Hint once each in random order, then a random
  one of the two that were not shown last; never the same module twice in a row.
- Timing (82605CC0): the module shows 9.0 s, is hidden (82605ED0(state, 2) = SetState 2) for 0.5 s, then the next pick. Player
  options play no part.
- Texts: GetCoachFrankText 825B9FC0 -> 82605FA8 and GetHint 825BA2F8 -> 82606C98 read db.big Attrib `tips_loader` / `default`:
  field 0x4D69B97002FE67B1 (Text array, ID_TIPS_COACHFRANK_1..20) and 0x3636A2D5841CBCA0 (Sk8::FE::TipsLoaderHint, 8 bytes =
  title / text Text pointers, ID_HINTS_TITLE_n / ID_HINTS_TEXT_n, 31). Pick: r = rng % (n - 1), r + 1 when r >= the previous
  pick (statics 830CEBDC / 830CEBE0, 0 at boot): never the same text twice in a row. The IDs go to the movie, which localizes.

Fix: assets::read_loading_tips (the two arrays, read from db.big at run time through the shared database), LoadingModulePicker
(the selector and its boot-long state; one process-wide instance), LoadingScreen picks on the first Populate and re-picks every
9.5 s of a long load (SetState 2, then Populate), the six Is*Enabled natives return the picked flag, GetCoachFrankText / GetHint
with TU3's no-repeat pick. `LOADING presentation ...` names the modules and text ids a load showed.

Checks:
- ctest loading_tips_tests (new): one flag per pick, never the previous module, the first three loads = each offline module
  once (50 seeds x 40 loads), Coach Frank / Hint alternate without stats, a long load cycles all three, and from the user's
  db.big 20 Coach Frank ids and 31 hint pairs.
- Hidden run with the new test hooks SKATE3_TEST_LOADING_SHOT=<png> SKATE3_TEST_LOADING_HOLD=22 (the first load held 22 s,
  a shot a second): the hint "Backside vs. Frontside" 0 .. 9 s, hidden, "Coach Frank Says" (portrait, line 12) 10 .. 18 s,
  hidden, the stats panel from 19.5 s; `modules=hint,coach_frank,stats`. Normal loads (~1.3 s here) show one module each.
- Open: the hint panel's "Did you know?" title is set on an undefined clip by the movie (`undefined.text = ID_TIPS_HINT` in the
  trace), so no header shows; not checked whether TU3 shows one. The online modules stay off (no TU3 web service).

## 9. Options invert X / Y did nothing - FIXED; audit of every Game Settings option

User (after round 2): "fix the invert honestly look for anything in settings that's not wired up and report that back too".

Invert: TU3's CameraManager (8252FF6C..FFB0, every update) copies ProfileBackEnd bytes 193 / 192 (GameSettings invert_x +0xC1,
invert_y +0xC0; Options "Offboard X / Y Axis") into camera globals +24 / +25, which negate the look stick's X / Y in the subject
publisher (82DF76DC..773C; research/CAMERA.md "look stick"). The port only had `--camera-invert-x / -y`. main.cpp now reads the
live settings every update (OR-ed with the flags). The look stick is the off-board one (OB_LookAtX / Y); on the board the right
stick is the flick stick, so the option only shows off the board, as in TU3. Control Settings lists Offboard Y Axis, Vibration
and Hall Of Meat Mode (TU3's screen-9 table); the X row is not on it, the saved X value is applied all the same.
Check (hidden, menu-input Game Settings > Control > Offboard Y Axis right = Inverted, pause; script: Y off the board, right
stick up 200 ticks, --camera-trace 20): look = (0, -1), free-cam pitch -14.8 .. -28 deg; without the toggle (0, 1), +14.8 ..
+28 deg.

Audit (Sonnet read of the code, spot-checked by grep; side-session notes bugfix-nov20-settings-audit.md):

| Setting | State in the port |
| --- | --- |
| SFX / dialogue / music volume | wired, live |
| Music mode / Music Player playlist | wired (shuffle is not saved) |
| Trick analyzer, manual meter (On Screen Help) | wired, live |
| HUD | wired: hides the trick display, On Screen Help and the round minimap in Free Play |
| Units | wired (score feed, Hall of Meat live; statistics / loading stats when shown) |
| Hall of Meat mode | wired (free skate) |
| Camera angle | wired (section 7) |
| Offboard Y / X axis | wired (this section) |
| Play Mode (difficulty) | wired: changing it reloads the district with that physics mode; since 2026-12-23 the game also starts in the saved one (--physics-mode wins; a profile without settings plays Easy) |
| Subtitles | wired since 2026-12-26: cutscenes, films and recorded lines (CAREER_STORY.md 72) |
| Mini-map | wired (2026-12-25): the round minimap in Free Play; the career always has it, Party Play never (CAREER_STORY.md 62) |
| Cam-man toggle | not wired (TU3 reader 82801990, a HUD rule for replay / filming; not traced) |
| Vibration | not wired: the port sends no rumble at all |
| Auto sign-in | not wired: no online sign-in |
| Grind transparency | not wired: no grind transparency in the renderer |
| skate.feed (boot flow, chyron, incoming, outgoing, status) | not wired: no skate.feed; the Feed Settings row is disabled offline |
| SFX pack | row hidden (one pack) and nothing reads it; the saved value is kept |
| Video calibration | the calibration screens play, but no value is changed or applied |
