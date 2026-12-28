# Playtest bug pass bugfix-nov20b (2026-11-20)

Branch `bugfix-nov20b` off main 17730cc, worktree `..\skate3-bugfix-nov20b`, test build `.TESTING BUILDS\builds\bugfix-nov20b`,
launcher `.TESTING BUILDS\bugfix-nov20b.bat`. The user's list (after playing the merged bugfix-nov20 build):

1. "grind sounds are always metal"
2. "ped attack with board animations missing"
3. "peds should get angry when hit"
4. "music menus dont exist (photo attached with restart Song and Next track), tbf the LB menu is off its using the prepatch one
   not the one that came out after" (retail LB quick menu: Go To Marker / Place Marker / Object Dropper / Restart Song /
   Next Track; the port shows the first three)
5. "the orange save icon shows up at the complete wrong time trace the times it should show up"
6. "the challenge complete thing is like partially complete" (retail clip M:\videos\Videos\2026-11-20 20-55-00.mp4: PCU Tour
   won; goal line ticks green, the cyan crest bursts in and shrinks to "OWNED" with stars, a two-rectangle frame zoom over a
   blurred scene, then the result card "Epic!" with A Continue / B Retry over the blurred game)

TU3 traces: Sonnet agents, notes in the side-session notes folder (bugfix-nov20b-*.md), IDA dumps in
research/private/tu3/symbols/bugfix-nov20b/.

## 1. Grind sounds always metal - FIXED (the tag conversion); the rest NOT confirmed by ear

TU3 (RECOVERED, bugfix-nov20b-grindsnd.md): the grind investigation stores the edge triangle's 7-bit audio TAG (material + 1) at
manager +0x5BC -> PhysOut_Grinds +0xD8 -> PhysOut_Audio +0x28; FillSkaterData turns it into the material id like the wheels'
(827A24B0..24D8: tag 0 or tag - 1 > 0x8F -> 143 none, else tag - 1, disassembly checked) before SFXObj_Rail (824C28B0) maps it to
the grind row (GetGrindMaterial 82494E18, sfx_map word 4) and the splice voices pick Skate_Metal or Skate_Collisions by the row's
metal byte. The port passed the raw tag (Grinds +216) to grind_material() and land_rail: one material off for every grind (53 of
128 tags land on another row, e.g. Metal -> concrete, Wood_Ramp / Concrete_Aggregate -> Coping, i.e. metal coping).
Fix: main.cpp converts the tag as FillSkaterData does for the Class_grind loop, the rail splice voices and land_rail; a
`GRIND_AUDIO tag= material= row= (raw-tag row ...)` line on each grind start.
Checks (hidden, University, grind sweep cases, SKATE2_TRACE_AUDIO): concrete ledge tag 3 -> row 1 SmoothConcrete, GRINDS samples
13..23 on the Skate_Collisions bank; planter curb tag 4 -> row 0; a rail tag 16 -> row 6 Rail3, samples 55..59 + Skate_Metal.
Sweep of the 40 University grind cases (notes folder bugfix-nov20b-grind_sweep.txt): 31 grinds; 17 on row 6 (Rail3) before and
after, 11 moved row 0 -> 1 (both concrete), 3 unchanged. So on these spots the old off-by-one did not turn concrete into metal:
the user's "always metal" is NOT explained by this fix alone. Next: hear a wood ledge / concrete curb in the test build; if they
still sound metal, trace the Class_grind program's sample choice and the land_rail truck (96) clank against TU3.

## 2 / 3. Peds: angry when hit, "attack with board" animations - NOT DONE (traced only)

TU3 (bugfix-nov20b-pedhit.md, RECOVERED): a Full contact posts a `collision` mood event; male peds: 1st hit only the knockdown /
stagger, 2nd from the same skater WARN (skatercollisionwarn: WarnChannel NPC_WARN_CHN_N1..N8 over locomotion, 3.5 s, head/torso
watch), 3rd ANGRY CHASE (skatercollisionchase: 1.25 s hold, 8 m/s run, takedown attempt 3.0 s with the ped's own
livingworld_entity_takedown row: NPC_ATCK_PUSH_*, CLTHSLN_*, BDYCHK_*), after a takedown TAUNT (NPC_ATCK_TAUNT_*) then 5.5 s
ignore; security01 chases at once; female peds / granny flee or watch. "Attack with board" = most likely those takedown clips
(the port has them only in zombie mode). Next: an anger counter per ped and the zombie chase generalised to each ped's row.

## 4. LB quick menu music rows - FIXED (not seen in a run yet)

TU3 (bugfix-nov20b-lbmenu.md): the retail hud2/hudphonelist movie already has the rows; TU3 answers
GetPhoneListCanShowMusicOption (826611A8 -> sub_8249C078) and the title update ships no changed movie. D-pad Left (AptDLeft,
.repeat) = Restart Song (FE sound 0xDB6349B1, MusicSystem +0x685), Right = Next Track (0xAEC71C38, +0x686), only while open.
Fix: MusicSystem::quick_menu_music_available / restart_song / next_song (Music Player: restart the same song, next = a random
unplayed one; World: a new world song); main.cpp answers the native each frame and handles the D-pad while LB holds the menu.
The Y "Reset All Props" row is now a park world's only (826691D0), so in the open world the music rows follow the B row like the
user's retail picture; AreWeInSkatePark names B "Edit Park" in a park.

## 5. Save icon at the wrong times - FIXED (built, not watched in a run)

TU3 (bugfix-nov20b-saveicon.md): the icon only comes with the saves TU3 asks for: a completed challenge (after the reward /
teammate screens), Edit Skater's Finish when the skater changed (centre), leaving Options / Music Player / the team screen
with a change, a cheat code (centre), Save Park / park delete. Never on map travel, world load, pause close, unlocks, stats,
discoveries or personal bests. The port showed it for every profile write, and wrote stats at every travel / exit.
Fix: ProfileSave::write() no longer shows the icon; notify_write() at the TU3 moments (main.cpp completion autosave 0.5 s
after the screens close, CasSession::save_record only when the look / gender changed, PauseMenuHost::watch_save_screens for
Options / Music Player / team, the cheat code, --autosave-at). The port's other writes stay (silent).

## 6. Challenge complete "partially complete" - PART FIXED

TU3 (bugfix-nov20b-chaldone.md): the port already plays the retail crest (ownthespot / killedit), the endchallenge_small card,
its rewardneon intro and the random Epic! comment. Missing: (a) the HUD stays under the card: now hud_off while an end screen
is open, and the central message is hidden on open (EndChallengeOptions::OnEnter 825F0CE8); (b) the background: the retail clip
blurs a FROZEN frame with NO darkening (region means equal to 1-2 levels from 8.95 s to 11 s), unlike the FE pause blur ramp
(tint to 90/85/81). Not done: a Sonnet trace of that blur (bugfix-nov20b-endblur.md) was still running at the end.

## State when stopped (2026-11-20 night, user: "stop where your at and just note down")

Commits: 8ad09ea grind tag, 4367eda challenge HUD, cca4065 LB menu, cc5eaa9 save icon, 6924bd3 fixes two blocks the per-fix
split misplaced (8ad09ea and cca4065 alone do not build; squash or merge the tip only). The tip = the tree built and tested:
Release, ctest 221 / 221 (the worktree baseline; build-main's 222nd, vbr_decode_tu3_vs_rust, needs a private stock bank the
worktree configure does not find). Test build `.TESTING BUILDS\builds\bugfix-nov20b` is that tree; launcher bugfix-nov20b.bat.
Not checked in a run: the LB menu rows (one hidden smoke run with --marker-test showed no menu at the shot frame: the hook counts
ticks, not frames; not followed up), the save icon moments, the challenge HUD. Nobody has played it.
Next, in order:
1. Peds (sections 2 / 3): warn on the 2nd hit, chase + takedown on the 3rd, taunt, female flee (bugfix-nov20b-pedhit.md).
2. Challenge complete background (section 6): find TU3's untinted, frozen blur behind the result card; the Sonnet trace was
   stopped before writing notes (no bugfix-nov20b-endblur.md); its IDA copies were deleted.
3. Grind sound: listen on wood / concrete in the test build; if still metal, the Class_grind sample choice and the truck clank.
4. Check the LB menu, save icon and challenge HUD in a run.

## Second session (2026-11-21, user: "get going again")

### 2 / 3. Peds get angry - DONE (b969cd1)
living_world_system.hpp: a Full contact by the player that starts a new Colliding (hit() returns true: one collision mood event
per PedestrianColliding::Begin; the bailed skater's ragdoll touching the ped again does not count) adds to the ped's entry about
the skater (30 s HOST life; GetMoodEventExpireTime not recovered). Men: 2nd hit -> WARN (a random WarnChannel clip as a channel
over its walk / stand, 3.5 s or the clip's end); 3rd -> ANGRY CHASE once the ped is up and the skater is not wiped out
(ChaseeIsWipedOut would end it at once; the entry picks it again), HoldBeforeChaseStart 1.25 s facing the skater, then the zombie
chase states with the ped's own takedown row (generic_male 7 records / bum 2; db.big livingworld_entity_takedown), the `pedestrians`
chase row (escape 65 m), HOST exhaustion 30 s; a successful takedown wipes the skater out and the ped TAUNTS (a random Taunt clip,
NPC_ATCK_TAUNT_*, facing the skater), then SuppressMoodAboutChasee 5.5 s and back to its wander. Women: no anger (TU3 flee / watch,
not ported). No voices (lw_501_warn etc. not wired). Test key SKATE3_LW_DIAG `ped_anger=N` (the ped_ahead test man starts with
N - 1 hits).
Checks (hidden, University, four pushes into `ped_ahead=8;no_avoid=1`): ped_anger=3: hit 3 -> the skater bails -> after his
teleport the chase starts (hold 1.25 s) -> PushFront NPC_ATCK_PUSH_N_0_N hits -> skater WipeoutGround (living-world takedown
push) -> taunt NPC_ATCK_TAUNT_N4_0_N -> chase ends. ped_anger=2: hit 2 -> NPC_WARN_CHN_N6_0_N for 2.3 s.
Not done: the hand-prop board throw (NPC_ATCK_THROWRH_*): no TU3 reaction table reaches it (pedhit notes 1.4).

### 6. Challenge result background - DONE (1bcd504)
TU3 (bugfix-nov20b-endblur.md, RECOVERED): the result graph's end_options calls Progression.LockForPresentation (82838708 ->
sub_827CFBA8) before OpenContinueRetryDialog: PauseMan::Push(6) (the game pauses, rendering goes on: the frozen frame) and FE blur
flag B (+462). The real blur update sub_825D8E68 has three branches: flag A = the dark ramp the port had, flag B = the radius ramp
with the tint held at 255 (the measured no-darkening blur), neither = release. Unlock (827CFC58, PauseMan::Pull) comes with a retry
or the challenge's exit after the reward / teammate screens.
Fix: FeBlur::lit (flag B branch), PauseFrontEnd::hold_lit_blur; PauseMenuHost holds it (and presentation_locked() holds main.cpp's
game ticks) while the result card (not the photo picker) or the reward / milestone / teammate screens are open.
Who asks for flag B (2026-12-28, all scripts and all writers of +462): `end_options` of the goal challenges, contests, Skate School and freeskate, the results
of a Hall of Meat, a 1-Up and a race, an Own the Spot's `complete`; the photo page when its photo is confirmed (82618488: a photo's own `end_options` locks
without the blur, but by then it is on; the real game's capture shows the rewards after a photo blurred); the New Teammate page itself (8264F718).
NOT a contest's round results (`contest_shared/results_screen` 1a392ce1b2), nor Party Play's Spot Battle and Hall of Meat (`leaderboard` 5fd335462c): there
only the page's own pause holds (FE state 4, first byte of its row in 83026088), and the world stands still behind it, sharp. The port blurred all of them.
Now `ChallengeBridge::lit_` follows the scripts' lock and goes with the page (`EndDialog::lit`, `open_end_challenge`).
Check (hidden, PCU Tour, force_complete, shots every 15 frames): the crest bursts, shrinks to OWNED with stars, a short gap, the
neon frame zoom over the frozen blurred undarkened world, the card (Congrats! / Aw Yeah! / Epic! are the movie's random comments).

### 4. LB menu - checked by log
Hidden run away from a sign-up (a sign-up prompt hides the quick menu): `QUICK_MENU music rows on` once the world song plays; the
LB hook opens the menu (cellphone_activate). The hidden screenshot hooks do not show the menu layer, so the rows were not SEEN.

## Round 3 (2026-11-21, after the merge into main 4679716; user: "push your current fixes first to main then start on ts")

User items: "the attack with board thing is me i can hit people with my board"; "the launch process is missing a acknowledgement after
the start, plus scanning for downloadable content and the language select at the start" (retail video M:\videos\Videos\2026-11-21
16-23-37.mp4); then "pausing doesnt mute the last sound that was playing ... a loading screen keeps playing the last sound".

### Board hits - DONE (0c6d52f)
TU3 (bugfix-nov20b-boardhit.md): no board swing exists; the player hits people through physics (a thrown board, RT, or a loose /
rolling one; the board's owner is the player, Pedestrian::OnEntityColliding flag 0x40). Port: a board-only contact now closes at the
board's own speed from the board's place (the thrower stands still: his speed was under the 0.3 m/s floor), and pedestrians round a
board more than 3 m from the skater get capsules. Check: offboard_throw_mount, a man 4 m ahead (SKATE3_LW_DIAG ped_at=X,Z):
hit at 2.1 m/s, his 3rd hit, chase, PushFront attempt. SKATE3_TRACE_BOARD_HITS traces the loose board.

### Startup sequence - DONE (bb1a076, 2b16686)
TU3 (bugfix-nov20b-boot.md): StateBootFlow: FE state 47 language select on every boot (languages/languageselect; up / down wrap,
A = ChangeLanguage, 10 s idle keeps the language; not saved), the legal screen (bootflow/esrb) in its PAL frame (PALMode true: the
retail xex region is not NTSC-U, no ESRB rating), EA / Black Box, Press Start, then the autosave warning (popup template 0x17,
popup/save_warning, MC_AUTOSAVE_WARNING2_PS3, FE sound 0x17CECF40), black with the loading tag, StateDLCFlow::EnumerateDLC's
sk8popup ID_DLC_REGISTERING, black with the tag. Port: main.cpp boot stages 10 (language), 0, 1, 2, 5 (warning), 6, 7 (scan, 0.4 s
HOST minimum; counts the DLC packs), 8; PauseMenuHost::set_language reloads the FE strings in place (assets::apt_language for the
GetLanguage natives); BootWheel = the autosave control's loading tag; ChoicePopup localizes a non-ID_ key (bugfix-nov20b-realmc.md:
the text is in LANGUAGE_<Name>_Global, not the realmc .loc files). Audio and movies stay English. Checked hidden: French -> the
legal line and the scan text in French; the warning's English sentence as the retail video.

### Pause silences the world sounds - DONE (4738bcc)
TU3 (bugfix-nov20b-pausesnd.md): SFXObj_Pause (MixMap MAIN object 7, UpdateParams 824E1D00) runs every audio update; PauseMan holding
the game drives gated envelopes (pause menu input 2: 33 ms in, 83 ms out on the player's sounds; a frozen presentation input 0, the
whole world); FE sounds never; loading screens unload the in-game sounds. Port: AudioEngine::set_world_open: a gate on every world
voice's signal in the mixer (all but the mastering voice and sk8_menu FE splices; music and ambience are host sources), opened when
the game ticks or the Replay Editor plays, closed while held and when a scene ends. Check: pushes + pause 300..600, music off: main
build -35 dB through the pause (rolling loop frozen), this build -48 dB (ambience) and back on resume.

### Angry pedestrian arrows - DONE (81beef72)
User: "the arrows above peds showing if they are angry if they slightly angry they have a yellow arrow if they are move its red".
TU3 (bugfix-nov20b-angerarrow.md): ChaseArrowMan (Update 825E2738, Render 825E2B80), a screen sprite per ped: arrow_warn (yellow,
the 6 s warning), arrow_chase (red, the chase after the 1.25 s hold), arrow_giveup (3 s), removed after a takedown; textures
arrow_*.rx2 in fedynamic.big (read at run time). Anchor 1.15 m above the point 0.72 m over the ped, 64 px at 720p, scale 1.0 under
1 m to 0.4 at 50 m; off screen at the edge (20 px in) turned toward the ped; at most 10. Port: lw::System::chase_arrows, main.cpp
builds the sprites from the camera, PauseMenuHost draws them under the HUD (not while the HUD is off or on a loading outro).

### RB shove: board hit / push - DONE (this commit)
User: "if im holding RB with my board in my hand i hit them with it and if i do it with nothing in my hand i push them".
TU3 (bugfix-nov20b-rbhit.md; same addresses as the Skate 2 Rust port's shove_probe.rs): RB = GrabWorld; state flag 86 = RB and no
grabbable prop; 82D7A440 / 670 / 770 probe from the system position: query point 0.8 m ahead, peds within 3.5 m, the reach box
(half size + 1.5 m); anticipated |x| < 1, 0 < z < 1 with 0.2 s of relative velocity, hit |x| < 0.8, 0 < z < 0.9. ProcessOutput
82DB7E38: trigger = found && GrabWorld -> the graph's Shove behaviour starts the TKDWN_* clip (SHOVE_OFFB_BRD_SEL_SPACE with the
board in hand: SMASH / SWIPE / ELBOW / PUNCH / BODYCHECK _BRD; SHOVE_OFFB_SEL_SPACE without: BODYCHECK / CLOTHESLINE / SWIPE /
PUNCH; picked by ShoveDirection); a hit inside the clip's Shoving window = the strike, 7 m/s along skater -> ped + (board - ped
velocity); 82E38CC0 always knocks the ped down, side by 55 deg. Port: GraphSkater::shove_query / take_shove_hit (graph_skater.cpp
probe; HOST: the system position is the previous tick's skeleton root), lw::System::shove_target / shoved (knock_down + note_anger,
event "shove knocks pedestrian ..."), main.cpp wires them around the graph tick. SKATE3_TRACE_SHOVE prints the zone test.
Checked hidden (ped_at on the walk path, stick 0.35 walk with RB): no board (LT drop first): clip at 1.42 m, Shoving 20 ticks later,
"shove knocks pedestrian male_adult_1 down from side B at 7.01 m/s". Board in hand: the clip starts the same way, the carried board
(collision group 4, TU3) and the swing touch him before the window: knocked down by contact (closing 8.8 m/s), and TU3's held-board
let-go rule (75F00: a board contact against the hand / player axes) drops the board. Running at full speed the body reaches him
before the window (TU3's zones are the same). Standing still nothing triggers past 1 m (TU3 zone).

### Women run away / taze - DONE (this commit)
User: "i hit a women mutliple times and she still didnt get angry". TU3 data (db.big livingworld_entities_moodreactions): the
women's tables (default_female, adult / teen / tourist / business / skater_female, granny) hold no warn / chase rows: fleeperp
(collision, occurrences >= 2, result flee, only while nobody chases the skater: chase-count range 0..0; priority 2) and tazeperp
(occurrences >= 3, results warn + taze, priority 1, entry reset like skatercollisionchase). TU3 code (bugfix-nov20b-fleetaze.md, a
Sonnet trace of IDA copies): Flee runs nav mode 4 to a point 15 m straight away from the skater (FleeTargetIterator, 0.1667 s), ends
past 15 m (HasEscaped); the taze stops and faces the skater, DrawTazer plays TazerInto (SG_TAZR_STND2TAZR_F_0_N, inherited from the
default set), loops TazerCyc from 0.2 s before its end, and within 10 s, after 1.5 s, with the skater within 10 m and a 20 degree
cone, TazeEntity's TazeWantTarget calls ForceWipeOut 0.3 s in: the same Actor function as a takedown (WipeoutGround bail from any
state, pushed away from her); EndTaze plays TazerOut. Port: lw::System note_anger (women counted), anger_update (flee / taze wants),
flee_target, taze_update, Locomotion::attack_clip; diag key ped_female=1 (the ped_at test pedestrian is a woman). HOST: no tazer
prop model (the peds carry no props), no line-of-sight test, flee speed = the chase speed (its attribute not resolved), no voices.
Checked hidden: ped_female=1 at the walk path + shove: 2nd hit -> she gets up and flees, escaped 4.6 s later; ped_anger=2 + shove
(3rd hit): warn 2.3 s, draws the tazer, aims 1.5 s, taze hits 0.3 s later -> the skater WipeoutGround from 500.

### Pedestrian voices + the tazer model - DONE (this commit)
User: "Yes, do both" (the peds' voice lines and the tazer in the woman's hand).
Voices (bugfix-nov20b-pedspeech.md, a Sonnet trace of IDA copies; RECOVERED unless marked): a ped speaks when its audio state CHANGES
(ped +0x9A4, SendSpeechEvent / code paths vt+0xCC; SFXObj_PedestrianSpeech 824D9908 latches it); sub_824AB6C8 maps the state to an
event of data/audio/english/livingworldspeech.big (knockdown 6 -> 202_impact_react, stagger 7 -> 201_grunt, warn 54 -> 501_warn,
chase 14 -> 603 / 607, takedown 17 / 18 / 19 -> 609 / 604 / 606, flee 20 -> 108 / 109, taze 66 / 67 -> 330 / 331, idle 2 -> 1901_shout,
avoid 4 -> 204_gasp ...); gates sub_824A8C78 / sub_824A75F0 (repeat per speaker + event, speaker gap, probability, speed window,
zombie byte 60), two living-world streams with the interrupt by priority (sub_824A73F0); parameters [1] CharType, [2] CharID from
aud_characteristics of the model's Character (livingworld_models: recipe text + eSk8Characters), [3] near / far or the zombie flag.
Port: lw::System audio_state / take_speech / load_voices (state set at the hits, the locomotion packets / idle / walk, warn, chase,
takedowns, flee, taze); ped_speech.hpp (Speaker: event_of, the gates, two streams, a pan by the listener's right axis and the MixMap
"1 - sin" roll-off 4..70 m); spch_speech.hpp Project::pick_event, Tuning priority / interrupt / zombie, Line source id + pan;
nis_speech::Voice set_pan. HOST: no MixMap slot levels, no echo pre-delay / notch, no race-mode mute, no NotFollow lists.
SKATE3_PED_SPEECH=0 turns them off (diagnostics). Data: the taser lines (330 / 331) exist only for some voices (tourist / business /
teen / skater women, some men): female_adult_1 has none, as in TU3.
Tazer (bugfix-nov20b-tazrprop.md): livingworld_handprops tazr -> dmo_models tasergun_lw 0x0001991A03E38707, one of the 41 models of
content/worlddmo.big DMO_Global (one Pres arena: Instance_DMO +0x68 the id, +0x80 the record indices; the tRModelData's descriptor
index is at +0x80 of the object, 507), its texture a type-0x1000 asset "0x<GUID|1<<63>.Texture"; on the RightHandProp bone x
Translate(0.02, 0, 0) x RotZ(-30) x grip^-1 (the 0xEB001E record), shown 0.133 s into TazerInto until TazerOut has 0.2 s left.
Port: assets decode_arena_meshes (ParkModelLibrary::load's mesh decode split into material_groups / decode_mesh), hand_props.hpp
build_hand_prop (a one-joint S3SKTR06 bundle cached as private/cas/marquee/tasergun_lw.handprop.s3skater), lw::System
set_tazer_prop (a pool of 2, posed in pose() from the bone).
Checked hidden: woman 3rd hit -> grunt, impact react, warn line, tazer in her right hand (screenshot), taze bail; a 20 s roam: 3 idle
shouts + the bumps' lines; a tourist woman bumped three times tazed the skater and said 330_85_TzerStart; wav RMS with / without voices
0.0295 / 0.0058 (the lines at 17.5-19.5 s).

### Taze follow-up - the HUD text; no screen effect in TU3 (this commit)
User: "she still doesnt have the tazer in her hand also, when you get tazered the world like inverts".
- The tazer: hidden runs with the new keys SKATE3_LW_DIAG ped_taze=1 (the ped_at woman draws at once; ped_taze=S > 1 after S s) and
  ped_recipe=NAME (the ped_at pedestrian of that recipe) show it in the right hand for female_adult_1 and female_teenager_1 (the girl
  of the user's run, voice 72, who tazed him from 7 m at tick 4196: 330_72_TzerStart, the bail at 4214); seen from the skater it
  points at him end-on (a small dark shape in the fist).
- TU3 (bugfix-nov20b-tazefx.md, a Sonnet trace of IDA copies): NO taze screen / camera / colour effect exists: ForceWipeOut 825948A8
  -> 82592390 only stores the direction and the force bit (the ordinary bail); no post_fx colour matrix inverts; no arcs / particles /
  rumble. Taze-only: the central HUD text (ShowHUDChaseEndMessage 826B4FC0: ID_CHASE_TAZER_1 when RandomImpl % 101 * 0.01 < 0.5, else
  _2), SetGroupEndChaseReason(1) on the player while chasers exist (not ported), speech 330 / 331. Port: lw::System take_hud_message
  -> the central HUD (white, no audio hook, 180 frames): "Tazed!" checked in a still. The user's run log shows an ordinary bail.
- The negative picture (user: "Colours went negative ... In the real game"): a second trace (bugfix-nov20b-tazenegative.md) found
  no TU3 source either: the post-FX NisFX_t.negative (PostfxPresentation +0x160 / +0x1A0) is written only by ICE cutscene tint
  channels and read by nothing; the hudcentral movie has no blend / filter; only physics reads the force bit. Left unread: the
  Xenos shader microcode, the ped clips' event tracks, ICE takes. HOST stand-in per the user: lw::System::player_tazed (from the
  hit until the tazing pedestrian's TazeEntity ends, ~1.7 s) -> the FxMatrix rows of 1 - c through the Killed It blend (in
  0.05 s, out 0.25 s; never over a Killed It). Checked in stills: negative while tazed, normal after.

## Merged into main b512c310 (2026-11-22; user: "tazer fix is good push to main dont remove workspace tho")

- The user played the taze and called it good. The branch took main 94ff6ef8 first (career-story photo result / Kill It card /
  stamp timer). That change moved the central HUD timers to seconds (hud_clock), so the taze HUD text now hides at
  hud_clock + 3 s (d9f8cb40; a hidden taze run logs it shown at the hit and "HUD_CENTRAL hidden" after). Merged --no-ff as
  b512c310, locally only (not pushed). Branch, worktree, test build and launcher are kept for more items.

## Round 4 (2026-11-23; user: "going into freeplay does not get rid of ai skaters", "also peds should dissapear in cutscenes")

- Branch fast-forwarded to main d46853d8. TU3 trace: side-session notes bugfix-nov20b-freeplayai.md.
- TU3 (RECOVERED): Career -> Free Play ("Go Skate!", sub_82706938 -> 82706B40 gameMode 3) unloads the challenge assets / challenge AI
  and career sign-ups are filtered out by the game-mode signature (Free Play 2, Career 4). Ambient AI skaters STAY at the default
  Free Play option (AI Skaters On, sGameInfo+340 = 1); with it Off every non-reserved ambient skater goes at once; Call Skater
  (reserved) skaters stay. Port: sign-up characters and indicators already off in Free Play (MissionHost freeplay_), the leaders
  are loaded but only placed by a challenge start; ambient skaters ride as in TU3 at defaults. So the port matches TU3 by these
  rules: which skaters the user saw is asked (not reproducible headless: the Free Play arrival holds the sim in hidden runs).
- CORRECTION: ShouldPreventAmbientSkatersCurrently 8245C4A8 has NO cutscene condition (the 4th is IsZombieMode 826C1438;
  LIVING_WORLD.md R7 fixed). TU3's NIS start freezes the sim (PauseMan 0xC) and calls nothing in the census / pedestrians /
  vehicles; no per-entity hide rule found. The port's HOST rule hides the ambient pedestrians during a story / challenge NIS
  (since main 1214b0f1; the user's run of 2026-11-22 was on a test build from before that merge).
- Hidden run nis1 (--play-movie nis:02_Reda_Passes_Baton): ambient peds hidden; still visible: the scene's own 4 cast
  passers-by (livingworld cast entries, drawn with the default red / blue tint) and the ambient AI skaters. Asked the user which.
- The user (2026-11-23, asked which): in Free Play the PROS RIDING AROUND should go; the cutscenes are "already fine" (their run
  was on the old test build; street peds hidden is enough). Second trace (bugfix-nov20b-freeplayamb.md): NOT FOUND in TU3 - the
  recipe preload (sub_8245B400, budget +600 = 2 from GameLoad 826D9AC0), recipe filters (IsRecipeUsable / IsRecipeUsedByPlayer),
  the +610 allow flag (an FE backdrop state's enter / exit, 1 in gameplay) and the path query have no Free Play test; by the
  code the pros ride in Free Play when its AI byte is 1. Port: HOST rule per the user: lw::Settings::free_play (main.cpp:
  session.active) turns the ambient pros off in Free Play; called skaters stay (reserved slots, as TU3 keeps them with the option
  Off). Also the Free Play AI byte now counts only in Free Play (aiOption 8245C708: 1 outside gameMode 3). Test key
  SKATE3_LW_DIAG free_play=1 (a headless Free Play arrival holds the sim). Checks: hidden runs fpa (0 AI skaters over 900 ticks;
  Career runs have 3 by tick 300), fpb (--lw-skate-with danny_way: he rides); ctest 223 / 223.

## Round 5 (2026-11-23; user: a retail clip, "this doesnt work on ours, its called a hurt bounce")

- The clip (University skate school, input overlay): RT held, A at 1.1 s = Bean Plant (BS Boneless 602), LT joins at 1.6 s
  (both triggers: the Superman grab), B held 2.2-4.1 s (the Superman's Dismount intent: "Superdude"). At 2.8 s the skater is
  down by the board on flat ground, at 3.0 s he is thrown up: Air Height 7.2 m, Air Distance 21.1 m, lands on the board CLEAN.
- TU3 (RECOVERED, checked with feature_dis.py on tu3-mapped.bin): Skeleton::FillPhysOut 82BE226C..2278 copies SkeletonCollision
  +4070 (a compliant skater part, all but the arms / hands, touching the world this tick) to PhysOut Collision +3478;
  ProcessInput 82DB4C0C..4C18 makes it Processed2468 bit 15 (rlwimi 15,16,16) for the next tick. CalcSuggestedState: KnownAir
  with no board contact -> PhysicsAir (82D8B70C; WipeoutGround while body flipping); PhysicsAir Enter 82D34388 from 201 follows
  the board, which the Superman grab still lifts to the hands, so the board carries the skater up. The Skate 2 Rust port found
  this first ("A Superdude started just before a ledge always bailed", docs/skate-3-physics/05-what-we-fixed.md).
- Port: state_selector.hpp and air_trajectory.cpp already read 2468 bit 15, but main.cpp never set it (same gap the Rust port
  had). Fix: main.cpp sets it from wipeout->feedback.flags.compliant (the completed tick's +4070, the byte 2472 bit 17 already
  uses). HOST --host-body-contact = the old behaviour.
- Before (hb1, scratch script hurt_bounce.txt, --spawn 294.6,74.6,-432.5 --spawn-yaw 180, flat): 602 -> 201 at 308, touch at
  352 -> 103 -> 100 -> 200 -> 201 -> WipeoutGround 300 at 387 (bail).
- After the fix (hb2, same input): the bit takes KnownAir to PhysicsAir at 351 in the Superman dismount
  (GR_DSMNT_SUPER_DBL_0_INTO), as TU3's code does; --host-body-contact reproduces the old run exactly. NOT YET THE BOUNCE:
  the deck rises to 1.75 m (vy up to 3.7 m/s), the physical COM stays at standing height, WipeoutGround at 404. On the next
  tick the deck touches the ground (Collision 3477), the filtered category goes to 1 (FilteredState 200 with old 2:
  air_count > 3 and anything_in_contact) and the graph plays Land.Normal.Sketchy, then DBLGrab.Into again. The B timing
  (lab 310..338) does not matter: the Superman dismount starts by itself near the landing (342 with B held, a plain
  double-grab landing without B). At the real game's default spawn (356.46, 68.28, -262.30, yaw 135.7) the port bails at 351.
- The clip, frame by frame (2.3-3.2 s): Superman stretch at ~2.7 s, then crouched on the board at the ground for ~0.25 s
  without landing, then from ~2.97 s the board goes up toward the hands and the skater rises with it (7.2 m).
- TU3 ground truth NOT obtained. Unattended real-game runs (stand-in M:\S3T\recomp, trace mod built from main, line
  hb_line.txt = the same per-tick pad for both games) reach free skate and play the line, but in game the pad is taken only
  every ~67 ticks (xinput reads ~13 / s while the sim runs ~170 ticks / s; the user's own sessions read on every poll), so
  RT and A arrive together and no Bean Plant happens. With no controller switched on, the runtime probes XInput about once a
  second; tools/recomp_trace_mod now answers XInputGetCapabilities / Keystroke / BatteryInformation for user 0 under
  TU3_TRACE_NO_PAD (the front end then reads on every poll and the 6-tick menu presses work again), but the in-game rate did
  not change; a power-throttling opt-out and a 60 fps frame limiter did not either. Untested guess: the 2026-11-22 Nate runs
  had a controller switched on.
- Checks: 42 stock scripts (tools/deck_viewer/scripts/*.txt, hidden, University, Easy) with the fix vs --host-body-contact:
  84 / 84 exit 0, STATE / STATE_SEQUENCE / WIPEOUT / SCRIPT_DONE lines identical in all 42. ctest 223 / 223.
- Next: TU3 numbers for this exact input (hb_line.txt in the session scratchpad, also in the notes folder): per tick
  Processed2468 bit 15, the state, the graph's filtered category and the deck / COM heights through the dismount
  touchdown. Asked the user for a switched-on controller (for the unattended run) or a recording of the trick.
- TU3 ground truth (user: "Controller is on"; with a controller switched on the stand-in reads the pad on every poll, the
  line arrives one tick late as usual). TU3 runs (default spawn 356.46, 68.28, -262.30, yaw 135.7; trick ticks):
  | input | 103 / 602 / 201 | touchdown | port (user's skater, same spot) |
  | hb_line (push 90 ticks, ~5 m/s), default skater | 235 / 241 / 249 | 300 at 292 (deck contact, bit 16) | 234 / 240 / 248, 300 at 291 |
  | same, user's skater (pokes) | 235 / 241 / 249 | 300 at 292 | - |
  | push 200 ticks (8.6 m/s), user's skater | 231 / 238 / 249 | 300 at 293 (bit 15 + body flipping, deck rising 5.2 m/s) | 230 / 237 / 248, 300 at 292 |
  The port matches TU3 tick for tick (its STATE lines are one tick early). In TU3 too the B time (246..278) and the A release
  (242..272) change nothing: the Superman dismount starts by itself before the landing. So TU3 does NOT hurt-bounce on these
  inputs; the clip's input differs in a way the overlay does not show (its Bean Plant air is ~51-57 ticks against 43-44 here;
  its pre-trick speed looks normal). Port runs at 10-14 m/s (HOST `launch`) never started the Bean Plant (not checked in TU3).
- Next: a recording of the user's own hurt bounce (the installed TU3Trace mod writes the pad and the states), replayed in the
  port at its spawn.
- FIXED (2026-11-23, the user's recording research/private/tu3/hurtbounce-realrun/user/tu3-20261123-181321, SkateSchool, the
  save's default skater; replay file replay_from_8556.txt there): the bounce is at tick 8710. Its input differs from the clip
  reconstruction in three ways: a marker reset (8555) that hands back 3.93 m/s (TU3 ramps 0 -> 3.93 over 8596..8605, no push),
  D-pad right (0x8) tapped through the A hold of the Bean Plant (the overlay's "D-pad left"), and B + LT pressed together at
  the KnownAir launch (8667). TU3: 201 -> 200 at 8710 (2468 bit 15), the board hits the ground 8713..8714, the COM velocity
  jumps to 10.8 m/s up at 8715, 201 again at 8720, deck peak 6.04 m. The port (fix, --spawn -32.96,0.09,-12.61
  --spawn-yaw 49.8, the recording's SKATER.P, `launch` lines for the marker ramp): 200 at 214 (= 8710), 201 at 224 (= 8720),
  deck vy 9.88 / 10.87 m/s on 8716 / 8717 (TU3 9.85 / 10.80), deck peak 6.12 m (TU3 6.04), lands. --host-body-contact: no
  bounce (103 at 215, lands at 248). Clip: research/private/tu3/hurtbounce-realrun/port_hurt_bounce.mp4 (Air Height 5.8 m,
  Air Distance 20.7 m on the HUD).
- So bit 15 was the whole fix; the earlier "not the bounce yet" came from the wrong input.
- TESTER EXE (user: "build me a exe to send to a playtester that can do these, just need the exe no other files"):
  `.TESTING BUILDS\hurt_bounce_test.exe`, build id 694939, branch 26b1c15d (playtest preset in
  `.TESTING BUILDS\builds\bugfix-nov20b-playtest`, packed by tools/make_playtest.py, renamed; md5 f74d8c25c0cf...). Loose, like
  pop_skate_3_test.exe: players drop it next to `skate 3.exe` in their playtest folder. Checked in a scratch playtest folder on M:
  (deleted): starts as 694939 with the packed files unpacked, 600 frames, clean shutdown; screenshot renders right (no magenta);
  the user's hurt bounce input at a flat University spot gives byte-identical STATE / POS lines (509) in the packed exe and the
  dev test build. The packed exe always loads University, so the Skate School bounce itself was checked on the dev build only.

## Round 6 (2026-11-25; user: "loading screens drop fps weirdly with short blackscreen loads like the ones that happen when you go into edit skater")

- Measured with a new HOST diagnostic `SKATE3_LOADING_GAPS=1` (main.cpp loading_gap_probe: every stretch over two 60 Hz frames
  between loading-screen frames or load-phase markers, with the site that ended it) on a hidden Team > Edit Skater > Back > Yes run
  (`--menu-open 1 --menu-screen MyCareerTeam --menu-input "150:select|200:back,260:select|"`). Hidden runs cap every frame at
  ~30 fps (debug_viewer.cpp frame(): sleep to 33 ms) unless `SKATE3_HIDDEN_UNCAPPED=1`: the steady 34 ms gaps are that cap.
- Cause 1 (the big one): `menu->upload(viewer)` -> VulkanRenderer::upload_ui_textures re-uploaded the whole APT table on every
  scene change with new UI (each district / Create-A-Skater travel): vkDeviceWaitIdle ~0, freeing ~1250 images ~185 ms, uploading
  ~1240 images (only 46 MB: per-image allocation cost) ~170 ms, rebuilding ~20 UI / ribbon / particle / label pipelines 2-150 ms
  (150 on entering Create-A-Skater), all on the main thread with no loading frame between: 0.36-0.43 s frozen.
  Fix (renderer/src/vk_renderer.cpp): each UI image keeps an identity (name, size, 64-bit word hash of its texels,
  ui_texture_identity; 0 after update_ui_texture rewrites it); a new table keeps every image it repeats and uploads / frees only
  the rest (entering Create-A-Skater: 1236 of 1237 kept). The descriptor array is sized in steps of 256 (tail = the white image;
  the shaders index an unsized array) and, while that size is the current set's, the set layout, pipeline layouts, samplers and
  pipelines are kept and only the image descriptors are rewritten (destroy_ui split into destroy_ui_pipelines). Blur layout,
  sample count and formats are fixed for the renderer's life, so nothing else needs those pipelines rebuilt. Log line
  `UI_TEXTURES N images: K kept, U uploaded, F freed, pipelines kept|rebuilt (ms)`; HOST A/B `SKATE3_UI_FULL_UPLOAD=1` = old path.
  UI step 430 ms -> 13-18 ms.
- Cause 2 (the back-out to University, the first launch): main-thread setup with no loading frame: physical Reda's Leader::create
  + attach_body ~140 ms, his attach_grinds (own TrajectoryWorld + grind provider) ~115 ms, the living world's bind ~95 ms. All three
  only read loaded data (no renderer / viewer writes): now in `loading_work` (worker + loading frames). The prebuilt trajectory
  world's `get()` now waits with loading frames.
- A/B (same exe, hidden, normal 30 fps pacing): entering Edit Skater worst freeze ~400 ms -> 77 ms, load 2.65 -> 2.3 s; back out
  455-583 -> 188-197 ms, 4.0-4.1 -> 3.65 s. Uncapped: entering 357-359 -> 49 ms.
- Checks: ctest 223 / 223; Edit Skater menus and the Team screen after two incremental table swaps render right (captured
  frames, not kept); Reda and his grinds still load (PHYSICAL_LEADER ready / grinds lines).
- Left (back out / district loads): the story NIS cast (17 actors) at the start of the viewer build ~190 ms, the end of the viewer
  build ~150 ms, and 65-130 ms pieces of setup (park hooks / world spawner ~55-78 ms, extra UI textures ~55 ms, the physical
  skater attach ~45 ms).

## Round 7 (2026-11-26; user: "walking up stairs, is extremely broken bro", retail clip Downloads\stairs.mp4 + ours M:\videos\Videos\2026-11-26 17-59-22.mp4)

- The stairs: University, the long flight at x 444..454, z -206.5 -> -194, y 68.03 -> 73.0 (28 steps of 0.167 m, 0.42 m run,
  stairs surface 8), centre handrail at x ~449 (its bottom post at z ~-207, 0.88 m tall). Both clips climb right of the rail.
- Ours (user clip): at the first step the skater is knocked flat (ragdoll) while an ambient pro with a green board walks beside
  him; on the next try he climbs with Walk/Run_StairUpShallow. Frame pacing is fine (60 distinct frames a second).
- Hidden repro (scratchpad stairs_run.ps1 + climb_*.txt): `0 spawn X 69 -224`, `0 launch 3` (rolls the board up the slope so the
  follow camera turns +Z: stick-forward follows the camera, which otherwise keeps the district start heading ~114 deg),
  `90 hold Y 6`, `100 left 0 1 400`. --spawn-yaw / --fixed-camera do not change the stick heading.
- Lane x 448.85 ran into the handrail's bottom post (velocity 6 -> -2 m/s at tick 312, then WalkToStand): a fair collision, not
  the bug. HOST diagnostic added: `SKATE3_OB_CONTACT_DUMP=1` prints the contact toolkit's ground samples, profile segments,
  candidates and publication per refresh (OBC lines); the 500 trace line now carries the contact-correction obstacle flag,
  intent speed and Skeleton 16288 / 16304 extra errors.
- Correction: the clips are the Hartley Stadium flights (two, z ~-85 and z ~-31; x 328 -> 354.7, y 64.2 -> 74.9: 64 steps
  of 0.167 / 0.417 m, blue rail at z ~-84.5; both clips climb on the +z side of it). Found from a map-wide stairs-surface
  tread cluster (scratchpad stair_clusters.py) and stills from each candidate's bottom.
- Port on the stadium flight (lane z -87.5): Run_Flat all the way (classification 0, contact flags 0x37, never 0x40), and
  three mid-flight LAUNCHes (ground_branch alternate, the output velocity's component off the target line > 4 m/s) ->
  501 InAir.FromStand -> BR_LAND_SML_UP_0_INTO_STAND -> stand -> StandToRun. That is the "extremely broken" climb.
- Why: the toolkit's ground samples hold every riser (infill corners, flags 0x4, at the riser bottom and top) plus the edge
  point of each step nosing (insert_obstacles, flags 0x1) 2 mm past the top corner. profile::simplify (82D830A8, checked in
  IDA on a copy: incoming / outgoing use the ORIGINAL neighbours r11 -/+ 0x40, as ported) drops the top corner (its outgoing
  vector to the nosing point is < 0.02 m) and the nosing point (incoming < 0.02), so the flight becomes a 21.8 deg ramp of
  riser-bottom points: no rise segments, no step candidates (0x40), classification flat. The test flight at x 444..454 has
  no nosing edges and steps right (Walk / Run_StairUpShallow).
- The nosing edges reach the toolkit through the grind BoxTest drop-in (main.cpp attach_grind_edges, d7cf213f): TU3's
  82D81610 queries GrindData::BoxTest 82C1EAD8 (research/DROP_INS.md, PARK_GRINDS.md).
- Confirmed with edges in the dump: the stadium's grind data has a spline along every step nosing (full width z -89.78 ..
  -79.79, 2 mm in front of / 5 mm above the nosing); TU3's 82D81610 calls the same BoxTest (eIgnoreVerticalGrindPrimitives
  and the debug-draw flag only), so TU3 sees these edges too.
- The divergence is in 82D830A8 (IDA, fresh copy per batch): `incoming < 0.02` drops (82D83248 blt -> 82D833B4, the drop
  store); `outgoing < 0.02` KEEPS the sample (82D8325C blt -> 82D833BC, past the collinearity test and the drop). The Rust
  reference (and the port) dropped both. Fix: profile::simplify keeps a short-outgoing sample; `rust_reference` /
  Owner::rust_reference_simplify keep the reference rule for offboard_contacts_vs_rust only. With TU3's rule each riser's top
  corner survives (only the nosing point after it goes), so the stadium flight is steps again.
- Results (hidden, same scripts; scratchpad stairs_run.ps1 / stadium*.txt): stadium up, the user's lane (z -82): BipedGround
  throughout, Run_StairUpShallow from the 2nd step to the top, ~5.5 m/s forward + ~2.4 m/s up, no 501 / launch / landing
  (before: 3 launches, Run_Flat); the other lane (z -87.5): the same; stadium DOWN: Run_StairDnShallow, no 501; a diagonal
  full-speed approach into the first step: steps up, slides along the blue rail when it drifts into it (fair contact);
  the x 444..454 flight: unchanged (Run_StairUpShallow). Frames of the fixed stadium climb match the retail clip's view.
- ctest 223 / 223; offboard_contacts_vs_rust 38496 records, 0 mismatched words (replays with the reference rule).
- Not changed (no evidence of a difference): the slope speed scale (physics_biped 31309236050A8F09: 1.0 to 6 deg, 0.58 at
  35 deg) never sees a stair's slope in either game because the tread normal wins in surface_frame::update_surface.
- Not reproduced: the user's first fall at the bottom step happened beside an ambient pro walking with his board; with
  living-world skaters off in the hidden runs no fall reproduces, before or after the fix. If it comes back, check the AI
  skater contact / knockdown path, not the stairs.
