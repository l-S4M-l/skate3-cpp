# Audio core port: TU3's sound engine the way Wispp's Rust port has it (2026-11-13)

User (2026-11-13): "speaking with wispp, his rust rewrite is already doing the darkcatch sounds see how its
doing and then do that for all our sound cause you doing some shit wroooonnng".

Reference: `..\skate 2 rust rewrite` (skate6743/skate2-rust-port, 0.3.4, GPL-3.0), crate `crates/skate2-audio`
(+ `crates/skate2-xma`). Wispp reproduces the whole EA audio stack from the debug executable and TU3:
RenderWare Audio Core (voices = plug-in chains, SubMix / Send buses, one 5.1 48 kHz master mix in 256-sample
frames), SndPlayer1 + Rechannel + Resample sample playback decoding the retail EA-XMA banks itself, the Splicer,
AEMS / Csis, Nicotine, GlobalEffects (env reverb, flanges, TU3's eight effect sub mixes), and the game's SFX
objects driving them. Its Skate 3 darkcatch sounds (`player/skate3_mix.rs`, `player/contacts.rs`) play in TU3's
splice voice (0x82497f48: SubMix -> Send env -> Send target) into a TU3 effect sub mix (0x82490CA0: SubMix ->
DistortionClip -> 2x PeakingIir2 -> Send master), with the Contacts mixer outputs.

What the C++ port did instead (why "everything sounds off"): every subsystem opened its own WinMM stream and
mixed by hand (stereo folds, approximate pan law and filters, pre-rendered Splices with fixed gains), the
samples were pre-decoded to WAV by vgmstream (against "never convert game files"), there was no TU3 effect bus
(no DistortionClip, EQ only per voice), and no single master mix.

## Plan

1. RWAC core in C++ (`viewer/src/rwac/`, namespace `skate3::viewer::audio::rwac`), a line-by-line port:
   - backbone (done first): `rwac_math.hpp`, `rwac_base.hpp`, `mixer.hpp`, `kernels.hpp`, `plugin_descs.hpp`,
     then `core.hpp` (AudioCore: voices, command buffer, timers, render_frame).
   - plug-ins `plugins/*.hpp`: Gain, GainFader, Send, SubMix (+SubMixArena), Route, Rechannel, Resample, Dac,
     SampleCapture, DistortionClip, Pass/HighShelf/Peaking Iir2, Pan2D1, Delay (+delay_line), ReverbModel1,
     FrequencyShiftSsb, SndPlayer1, PacketPlayer.
   - sample data: XMA decoder (`skate2-xma`), `decoder.rs`, `seek.rs`, `stream_pool.rs`, reading the retail
     BIGs (audiofiles.big etc.) at run time.
2. Splicer + GrainPlayer on the core; AEMS SkateSamplePlayer chain (engine.md section 2) for AEMS PLAYERs.
3. GlobalEffects: env reverb (replace `aems_env_bus.hpp`), flanges, the eight TU3 effect sub mixes.
4. One output: the master voice's Dac frames -> one s3_waveOut stream (5.1, follows --audio-out).
5. Move every sound object onto it (AEMS classes, grain bed, Contacts / collision splices, footsteps,
   ambience, emitters, FE, music into "Music Master"), then drop the vgmstream WAV folders.

## Conventions for the port

- One Rust file -> one C++ header, same names (snake_case methods), same order, same doc addresses; keep every
  fmadd / fnmsub / rounding exactly where the Rust has it (TU3 float behaviour).
- `PlugIn` is a virtual class (`rwac_base.hpp`); downcasts use dynamic_cast. Rust `Option<T>` -> std::optional.
- File header: "C++ port of skate2-audio `<path>` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
  docs/licenses/skate-audio-reference-GPL-3.0.txt)".
- EALayer3 (speech only) is not ported yet.

## Progress log

- 2026-11-13: backbone headers written (`rwac_math`, `rwac_base`, `mixer`, `kernels`, `plugin_descs`, `core`).
  Parallel ports started (subagents, each its own files): plug-ins set 1 (Gain, GainFader, Send, SubMix, Route,
  Rechannel, Resample, Dac, SampleCapture, DistortionClip), set 2 (Iir2s, Pan2D1, delay_line, Delay,
  ReverbModel1, FrequencyShiftSsb), sample data (skate2-xma, decoder, seek, stream_pool, SndPlayer1,
  PacketPlayer; real-data check vs the vgmstream WAVs), Splicer + SPLC + random + GrainPlayer, AEMS + Csis +
  SkateSamplePlayer, Nicotine (compared against the old mixmap_runtime), GlobalEffects (+ vmx, vault over our
  attrib DB; compared against aems_env_bus.hpp).
- Plug-ins set 1 DONE (agent): gain, gain_fader, send, sub_mix (SubMixBuffer / SubMixArena / SubMix), route,
  rechannel, resample, dac, sample_capture, distortion_clip + `tests/plugins1_tests.cpp`: 51 checks + 17 golden
  scenarios bit-exact with the unchanged Rust (121,371 values diffed; harness in the session scratchpad
  `golden/`). Backbone fixes from it: kernels fold-down literals (C4244 under /W4 /WX), `as_i32` (Rust `as i32`:
  NaN -> 0, saturating) under `round_half_away`. Latent Rust edge cases kept (GainFader far-past start / NaN,
  Resample history > 6): unreachable in the game.
- Plug-ins set 2 DONE (agent): iir2 (Coefficients, Iir2, omega, PassIir2, HighShelfIir2, PeakingIir2), pan2d,
  delay_line, delay, reverb_model1, frequency_shift_ssb + `tests/plugins2_tests.cpp`: the Rust tests plus 22
  scenario runs (all filter kinds, Pan2D1 over nine in/out layouts, Delay states, ReverbModel1 1..6 outputs,
  FSS) bit-exact with the unchanged Rust (1340 frame hashes; Rust harness `rsx/`, `gen_scenarios.py` in the
  scratchpad). Clean under /W4 /WX with /fp:strict and /fp:precise. Module-private helpers live in namespaces named
  after the Rust module (`rwac::iir2`, `rwac::pan2d`, ...). iir2 / FSS keep their own `fnmsubs` (-fmaf(a, c, -b):
  opposite zero sign to the backbone fnmsub, as the Rust has it).
- Splicer DONE (agent): `formats/splc.hpp`, `random.hpp`, `splicer.hpp`, `grain_player.hpp` (+ GrainData) and
  `tests/splicer_tests.cpp` (the 4 Rust tests pass, /W4 /WX /fp:strict). Retail banks parse straight from
  audiofiles.big: sk8_foley 62 splices / 111 samples, Skate_Collisions 871 / 1101, sk8_menu 202 / 63. Scratch smoke
  run through the C++ AudioCore (master SubMix -> SampleCapture -> Dac): menu and collision splices and a
  wood_ramp_soft grain play from the retail data and stop by themselves. TODO: `trace_elapsed` still reads
  SKATE2_TRACE_AUDIO (rename to SKATE3_); Result types became std::variant / thrown SplcError inside parse.
- GlobalEffects DONE (agent): `global_effects.hpp`, `vmx.hpp`, `vault.hpp` (Wispp's small Vault API over our attrib
  DB, inheritance-resolving) + `tests/global_effects_tests.cpp` (306 checks; the 2 vmx Rust tests). db.big: the
  eight TU3 effect collections read (0-4 use their attributes; 5-7 take the jitter path Wispp doesn't port; clip
  100 except effect 3 = 0.1, effect 4 = 0.07). The 24 aud_reverb presets read identically through both layouts.
  vs the old `aems_env_bus.hpp`: real RWAC voices / stages (EnvSendSub 199, EnvSub 200, RvrbSub 201, rvrbfiltsub 202,
  rvrbdelaysub 201, FlangeSub 150, TU3 effects 253) in the one mix instead of its own stream; Pan2D1 with the
  RWAC default constructor (45 / 135 deg, 2 cos 45 centre) instead of +-30 / +-110 with a sqrt 3 centre (the
  biggest audible difference); Send / Gain ramps from their attributes; Delay lines grown by their timer from 256
  samples; LFO fused maths; UpdateReverb re-posted every frame. KEEP TU3's game layer for the reverb object: TU3's
  reverb01 default preset and sub_824DF468's 7 Reverb inputs (Wispp's reverb.rs is Skate 2's 4-input version).
  The host must call `lfo_timer` from render_frame_with when id == LFO_TIMER_ID.
- Nicotine DONE (agent): `nicotine/{nicotine,map,shape,tables}.hpp` + `tests/nicotine_tests.cpp` (3 Rust tests + a
  retail-map smoke test). OLD vs NEW on the retail Skate 3 MixMapSK8.mxb: ~3.5 million output values over four
  scripted scenarios (idle, skating, all 159 inputs, camera states), 0 differ; every conversion table equal. So
  the old `mixmap_runtime.hpp` (with explain(), keyed access) was already right and stays in use; the mixer was
  not the problem. The new evaluator lacks the old one's 16-iteration envelope guard (an AR retrigger event could
  hang; the Skate 3 map has none). TU3 state counts {1,2,1,10,4,15,5,5,5,3,3,0,5,7} come from the host.
- AEMS / Csis DONE (agent): `formats/snr.hpp`, `csis.hpp` (rwac::csis), `aems/{aems,interpret,player}.hpp` (rwac::aems)
  + `tests/aems_tests.cpp`. Retail comparison against a Rust harness linking skate2-audio (scratchpad
  `aems_ref/`): all 9 .csi, then Common + Sk8_Air_Flip_Tricks (910 lines) and EVERY .abk in audiofiles.big (376
  banks, 385 modules, 1527 PLAYERs, 42 classes, 900 frames of inputs with a release / re-create): per-frame
  instance hashes 0 mismatches. Retail uses opcodes 0-39 except MIN (19); Tazer.abk has one ControlClass (38).
  The OLD interpreter (`aems_flip_audio.hpp`) differs from it in: per-patch RNG (TU3 shares one SNDIrandseed),
  RANDOM range 0, RANDOMSHUFFLE span <= 0, RANDOMWEIGHTED signedness, DELAYTRIG idle output, DEMUX clears its
  previous slot only for 1..n (TU3 always), MIN / MAX unimplemented (throws; retail has 42 MAX nodes), TABLE
  max < min, INT_MIN / -1, ControlClass unimplemented, CallFunction / SetGlobalVariable patch-local instead of
  Csis-wide, DESTROY not freeing the instance, PLAYER priority / empty group / prevvalue / user outputs. All of
  these go away when the AEMS classes move onto the new runtime. Wispp's player lacks the flange sends and the
  patch-1024 notch pair (the old mixer has them): port those from TU3 when moving the classes.
- Sample data DONE (agent): `xma/{bits,vlc,tables,mdct,decoder,xma}.hpp` (skate2-xma, LGPL-2.1, FFmpeg lines kept;
  `docs/licenses/skate2-xma-LGPL-2.1.txt`), `decoder.hpp`, `seek.hpp`, `stream_pool.hpp` (+ `GameStreamFiles` over our
  BigArchive), `plugins/{snd_player,packet_player}.hpp`, `tests/sampledata_tests.cpp`. Byte-identical to the Rust on
  all 1212 bank samples (full decodes and mid-sample seeks) and the 5-channel press-start bed streamed through
  StreamPool -> SndPlayer1. Against the old vgmstream WAVs: same counts and rates, max 2 LSB, RMS < 1.2 LSB — the
  decoding was never the problem; the playing and mixing were. EALayer3 (speech) is a clean failure for now.
- `audio_engine.hpp` (me): the process-wide engine (core, mastering voice, GlobalEffects, SpliceManager, Aems,
  RwRandom, timer clients) with one stereo s3_waveOut output thread (RWAC 6-to-2 fold, capture label rwac_master).
- 20e6ed7: the engine committed (7 rwac_* ctest programs).
- 1bfaf7e: FE / pause-menu sounds on the engine (rwac/fe_hud.hpp = TU3 UpdateFEHudSplices 824958F0, sk8_menu in
  SpliceManager slot 5). TU3 splice bank slots (SyncLoad): 0 Skate_Collisions, 1 Skate_Metal, 2 Hall of Meat set,
  3 Sk82_Whsh_Bys, 5 sk8_menu, 6 CellPhone_Rings, 7 sk8_foley. TU3 DOES read the Master object's outputs, but only
  in UpdateFEHudSplices (AudioSystem+0x18 -> +0x28 / +0x2C); a scan of all code finds no other audio reader.
- a3e757e: every AEMS class except world emitters on the engine (AemsFlipPatch::use_engine -> Csis objects;
  SKATE3_OLD_AUDIO=1 = old path). TU3's sample player differs from Skate 2's and is what the engine builds
  (CreateInstance 0x824A3140 / SetInput 0x824A29A8 / SetAzimuth 0x824A2C58): Pan2D1 {30, 110, 0}, user-input
  routing into TU3's eight effect sub mixes (sub_82491108) or dry, the flange Send (0x1000 / 0x2000 / 0x4000, level
  input 11). rwac/engine_reverb.hpp = SFXObj_Reverb on GlobalEffects (Wispp's VerbInit / ProcTimeTrans /
  ProcessUpdate with TU3's default preset and Reverb inputs). Push run: engine mix within 2 dB of the old streams.
- Contacts on the engine (this commit): rwac/skate3_splice.hpp = TU3's splice voice (0x82497F48, env send set per
  update), the "Splicer Wet SubMix" voice (CreateSplicerReverbVoice 0x82488DD0, env send fixed at creation), plain
  splices and the per-frame `follow`. CollisionAudioOutput plays SFXObj_Contacts' foot catches (darkcatch soft set
  while the latch holds), darkcatch landing, foot scrapes (incl. the flick-out inverted scrape), ollie pop / take-off
  scrape / ollie L4, land L4, wheel hits + level-three sweetener, out-of-manual and hand grabs on the engine: cues
  read from TU3's collections at run time (all match the old hand-mapped ids: 1099, 1111, 1096, 1095, 1051, 1112 /
  1115, soft 1160 / 1162, 861, 94 / 95 / 97), targets = TU3's effect sub mixes by the effects collection
  (42AFE160E647167C / D7EDBD362D7D2152), outputs per TU3 UpdateJumpsAndLands 0x824BE1B8 (ollie L4 = output 12, land
  L4 = 13; spread 1 for the local player's ollie, wheel hits, L4s), GetVolForWheelHit 0x824BEA80 (same keys as
  Skate 2). The darkcatch landing's cue is by sub_82494D78 = SurfaceMapping word 2 of the deck's material while the
  deck touches (else material 0), not wheel occlusion. Levels: the old path scaled these by the Master object
  (x0.444); TU3 does not (only UpdateFEHudSplices reads Master), so they are ~7 dB louder now (861 peaks -2 dBFS).
  Still old path: body / deck / rail-land collision messages (Collision SubMix, effect from SurfaceMapping via
  0x82497BF8), grind contacts, push plant (824BB8D8 / 824BBA00 = bank 7 into effect 748CBC9727A5347F), off-board
  foley, push foley. HOST: ollie level from the port's launch-speed split (TU3: deck local angular speed y), the
  take-off scrape's trick flag from the audio trick table, no hippy-jump catch levels.
  Exit fixes found on the way: the engine is a process-lifetime singleton stopped by an exit handler registered after
  its output device's; the XMA tables and the reverb primes are immortal (a decode on the worker after their
  destruction crashed every engine run at exit, losing the capture and truncating --audio-out WAVs); AudioOut never
  reopens its WAV after finish().
- Rest of the player's sounds on the engine (this commit):
  - Rolling bed: rwac/skate3_skateboard.hpp = SFXObj_SkateBoard (port of Wispp skateboard.rs, checked against TU3
    asm; dumps symbols\sounds\rolling1..7, IDA copy sk83_tu3-rolling.i64): voice 1 stage 2 `Sub0, HI20, LI20, FSS0,
    Sen0, Gai0, Sen0`, voice 2 stage 5 `Sub0, Sen0 (flange 0), Sen0 (env), Pn21, Sen0 (effect A5D3ADA63608617F = 8 =
    master in the retail db)`, the local distortion voice; grains straight from audio/grains.big; TU3's alternating
    update groups (AudioSystem::Update 0x82485190). No Master x0.444 and no -9 dB `kRollingCalibration`.
    INFERRED: the last grounded surface is held per truck in the air (the port's tags drop to 0 off the ground).
  - Wheels / rail grind contacts: rwac/skate3_wheels.hpp (SFXObj_Wheels from wheels.big .snr + .sek, sub mix into
    effect 55E6488906A2E330 local 0; TU3's first spin is the Jump recording), rwac/skate3_rail.hpp (voices A / B,
    0x824C3FC8 / 0x824C4138 / 0x824C42A8; note: gain-A key is AA81C2EC8304ADF0, not the routing note's). Dumps
    symbols\sounds\wheelsrail1, IDA copy sk83_tu3-wheelsrail.i64. Hand-over notes: rolling-engine.md,
    wheels-rail-engine.md (side-session notes).
  - SFXObj_Collision: 10 states, CreateCollisionVoice 824D25E0 into sub_82497BF8's effect (SurfaceMapping words
    12..16 by level and the other material's GetAdjustedHardness 82497910 = the port's collision_class); push
    plant / lift into 748CBC9727A5347F (output 6); leg foley into AEA5BA7E64515945; off-board cloth / rattle / jump
    into the master (spread 1); footstep splices in TU3's FootStep SubMix voices (sub_82494188).
  - SFX slider: SFXObj_Master 824D5160 writes it to Master DMix input 2; an offline MixMap probe shows every SFX
    object's outputs scale linearly with it, so engine sounds take it from the MixMap only (no second multiply;
    world ambience, not a MixMap object, keeps the direct gain).
  - Levels (hidden ride, 11.5 s of gameplay): the engine rolling bed is -34.5 dB RMS (A/B with
    SKATE3_ENGINE_MUTE=SkateBoard), world ambience -46.6. The 2026-11-02 retail-clip comparison had rolling at or
    just below the ambience, so either TU3's levels put rolling 12 dB over the bed or the port's ambience is ~10 dB
    quiet (the landing-vs-ambience gap points the same way). Not resolved; TU3's code has no further gain on these
    (82493300 = the in-world speaker voices, Master outputs 7 / 8).
  - Diagnostics: SKATE3_ENGINE_MUTE=<voice name> silences that voice's Sends (rwac/plugins/send.hpp).
- Mix pass (2026-11-13, user: "mixing is wrong, stuff too loud or too quiet, reverb seems wrong"). What TU3 does that
  the port did not, found by probing the retail MixMapSK8.mxb offline (flip every MAIN-object input, see which
  gameplay outputs move) and db.big:
  - SFXObj_Jitter (MAIN object 14; InitSFX sub_824EF0B8, UpdateParams 824EF378, Jitterer::Update 824EF4C8, lookup
    sub_824EF458): TU3's is not Skate 2's. Class `aud_jitter`, leaves under "default": nicotine1..6 (mid 16384,
    range 16383; they write DMix inputs 0..5: in0 flutters board.1 / clothing.5, in3 drifts the rolling level by up to
    -2.7 dB and its pitch) and chain1/2/3 x frequency / gain / q x eq1 / eq2. Each audio update sub_82491180 gives
    every effect sub mix that does not use its own attributes (effects 5, 6, 7: grind class, wheels sub mix) the
    chain1 values on its two PeakingIir2s (freq 0..96000, gain 0.1..20, Q 0.2..20) and its clip level. Ported:
    rwac/skate3_main_objects.hpp, GlobalEffects::update_skate3_effects, viewer main_mix_objects.hpp.
  - SFXObj_VU (MAIN object 10; UpdateParams 824EDBE8): the Music Master VuMeter's RMS (30 ms window) averaged over
    channels 0..4 x aud_general "vu" scale 50 (speech 85), limited to 100 an update (speech 2000), into inputs 0 / 1.
    With music playing the MixMap ducks the ambience up to 7 dB (ambience.0 7707 -> 3438) and lifts Master outputs 0 /
    1. Ported from MusicStream's level (HOST: its 23 ms block; speech VU 0).
  - The world ambience had a private MixMap copy and its own 5.1 WinMM stream (Windows' downmix). On the engine it
    now reads the game's MixMap (VU duck, reverb-type level / low-pass, pause, NIS, the SFX slider) and renders into
    the engine's mastering mix before the fold (AudioEngine::set_host_source).
  - Reverb volumes: the University map has 133 (reverb_university.ems, eVolumeType 5, aud_emitter::reverbType
    99FD793BC30CF0FA). EngineReverb::update now runs reverb.rs's UpdateParams with ProcDistTrans / ResetDistTrans /
    ProcSprhSphrTrans / PanTransition; WorldEmitters supplies the volumes the camera is in, oldest first.
  - Checked and found right: the 3D position inputs (write_objpos = SFXCTL_3DObjPos), PlayerPhysics inputs, Master
    inputs; Music inputs 3 / 6 (x3 multiplier / "rockstar level", which lift the board +10 dB and open the L4
    layers) are 0 without a score multiplier, as the port has them. 82493300 = CSTATEMGR_Speaker (in-world
    speakers), not a master gain. The engine reverb's tail for a wheel hit at TU3's send (0.079 x 0.63) is ~25 dB
    under the hit.
  - Retail reference: `M:\videos\Videos\skate 3 pbs\ditch 40k.mp4` (own-the-spot, concrete): rolling ~-48 dB, air
    (ambience floor) ~-59, landings -27..-30 (250 ms RMS). Port ride: rolling +13 over the ambience (retail +11),
    landings +25 (retail +30). The DRK clips are all one speed-glitch run next to the campus fountain (no clean
    rolling). The earlier "rolling at ambience level" clip is gone; no rolling trim was applied.
  - Not done: speech VU, the MAIN objects Challenge / NIS / Pause / Menu / HOM / Bloom (all 0 in free skate; Pause
    in0 / in2 silence the world when paused), Music object inputs 3 / 6 (score multipliers), chain2 / chain3 users.
- Retail comparison (2026-11-13 evening; the user's `SOUND TEST retail.mp4` = a TU3 run with trace
  `tu3-20261113-205106`, and `recomp version.mp4` = the port, same actions). Method: replay the trace's pad in the
  port (`--script-realtime --script-input`, called `--script-live 1` on the branch before the merge; spawn at the trace position; the port follows TU3's pops / landings tick for
  tick), capture with `SKATE3_AUDIO_CAPTURE` + the new `SKATE3_ENGINE_STEMS=1` (every engine voice's Send as its own
  track, named `eng:<voice>><sub mix slot>`), and compare levels against the ambience floor of each recording.
  - With a fresh save (SFX slider 100 %) the port was already within a few dB of retail. With a COPY of the user's test
    save it reproduced their recording: a dense noise through every trick line. Their save has the SFX slider at 10 %
    (so has their TU3: the retail clip is 14 dB under the port's capture).
  - Cause: `AemsFlipAudio` (Class_Flips and Foley_Cloth A / B, MixMap player object 5 = SFXObj_Tricks) ran a PRIVATE
    MixMap copy with the Master inputs pinned at 32767. Since 1ccfb82 the engine takes the SFX slider from the MixMap
    only (Master input 2), so these two classes ignored it: at 10 % they played 20 dB over everything else. In the
    retail MixMap object (1,5) outputs 1 / 4 / 7 / 8 follow Master input 2 linearly (offline probe). Fix: on the engine
    the class reads the game's MixMap (`AemsFlipAudio::use_shared_mixer`); the jitterers and the Music inputs reach
    it too, as in TU3 (one DMix).
  - Combo multiplier (TU3 game + 0x2F0D0: 0x8000 x1.5, 0x4000 x2, 0x2000 x3; the port's score feed multiplier):
    `SFXObj_Music::UpdateParams` 824D1208 writes Music input 3 = the x3 flag (sub_824898C8) and input 6 = a level
    slewed to the aud_general "rockstar" targets 5000 / 12000 / 32767 (up 3000 a second, down 9000: keys
    6EE4718F1A7EB772, 50F6520E2DD3D54C, A6AA0C534DEA29E7, 1666A4A45EC309AE, 7C44AE016D99A9EE) ->
    `rwac::Skate3ComboEmphasis`, written by MainMixObjects. In the MixMap x3 opens the Contacts L4 layers (outputs 12 /
    13, closed otherwise), lifts the wheels 6.4 dB and the flip sounds 2.5 dB; input 6 drives the wheels' / grinds'
    flange send. `SFXObj_Tricks::UpdateFunMeter` 824CD170 (targets 250 / 700 / 1000, up 10000 a second, down 1000) was
    already in AemsFlipAudio (`update_slew`) but its flags were never set: now fed (`frame.flags_96`).
  - After the fix (replay with the user's save, dB over the ambience floor; retail | port): pops +23.7 +22.1 +23.6
    +20.9 | +23.4 +23.8 +22.6 +21.7; landings 2..5 +25.1 +25.1 +22.5 +30.5 | +24.9 +25.3 +27.5 +30.5; the line's median
    level +11.5 | +11.9; rolling +9..11 both. The user's recording before the fix: line median +18.4.
  - The low boom after retail's last landing (the one that reaches x3; 1.3 s, 30..250 Hz) is an FE sound: the HUD
    trick display's update sub_82666BC0 compares the sequence multiplier (float at dword_83067070 + 140) with the last
    one; on a change it posts UpdateMultiplier to the movie and, at exactly 2.0 / 3.0, calls
    AudioSystem::PlayMenuSound with fe `multiplyer_2` (1A67C3E0'088AC43D, sk8_menu 249, level 0.8) / `multiplyer_3`
    (E7F82666'1375333F, sk8_menu 248, level 1.1). Nothing for x1.5 or on the way back to x1. (The game spells it
    "multiplyer": a search for "multiplier" finds nothing.) Ported in the viewer where the score feed publishes the
    HUD (`queue_fe_sound`). Replay with the user's save, dB over the ambience in 100 ms steps from the landing
    (retail | port): +29 +24 +22 +22 +23 +23 +22 +21 +19 +17 +16 +14 +12 | +28 +23 +25 +22 +24 +24 +24 +22 +22 +21 +17
    +17 +13. Not it (checked first): the land L4 splice (cue 1095, a 0.12 s thump), the DJ x3 music event 0x162EA22
    (25 pieces of 11..22 s), SFXObj_Bloom (the teleport fade-to-white class), the fun meter.
  - Open: (1) the landing of the run-jump mount is 9 dB quieter than retail's (+19 against +28). (2) The music
    system's DJ controller still ignores the multiplier (aud_interactive times15 / times2 / times3; only audible with
    music on).
  - Diagnostics added: `SKATE3_ENGINE_STEMS=1`, `SKATE3_TEST_MUSIC_OFF=1`, `SKATE3_TEST_COMBO=<hex flags>`.
- Retail files only (2026-11-13 late, for the playtest): on the engine no class needs the decoded `private/game-audio`
  folders any more. The engine opens `audio/audiofiles.big`, `audio/grains.big`, `audio/wheels.big`, `audio/MixMapSK8.mxb`
  and `big/db.big`, nothing else under data/audio. `load_aems_flip_samples` skips the WAVs on the engine, AemsRollingAudio
  takes its banks from audiofiles.big, PlayerFootstepSplice skips the decoded Splice banks, and the viewer's folder gates are
  old-renderer only. Still decoded / converted (silent in a playtest): world ambience (beds + region pack), music, the
  emitters' sounds, the reverb region layer (reverb01 everywhere without it), the sense-of-speed rocket grains, the startup
  bed. Verified from a playtest-shaped copy outside the dev tree (HANDOFF.md "SOUND FROM THE RETAIL FILES ALONE").
- Ambience, music, emitters and the region layers from the retail files (2026-11-28, Community Edition; ported 2026-12-22; the user: "game
  audio is like too quiet like i can hear there loud stuff like landing but its like its too quiet"; their playtest log said
  `WORLD_AMBIENCE unavailable`, `MUSIC unavailable`, emitters without samples, so only one-shots played). On the engine, with no
  converted folders:
  - Region layers: `tools/deck_viewer/audio_region_data.hpp` builds `local/cache/audio-regions/{ambience,emitters,reverb}/<World>.s3argn`
    from `content/worldDIST_<World>.big`'s Sim stream (tWorldPainterLayerData 0x00EB000F with the layer names `audio_ambience`,
    `audio_emitters`, `audio_reverb`; the census layers' QuadTree / KeyTable format; since 2026-12-26 also `places`, CAREER_STORY.md 74), once per world and archive (0.14 s for
    University). CHECKED: the same 151 / 122 / 135 tiles as the converted University packs; the order is the stream's, the
    converted packs had extract_regions.py's archive-listing order, which changes only points exactly on a 128 m tile edge
    (69 / 8 / 1 of the packs' own grid test points, which sit on edges by design).
  - Beds: `viewer/src/eaac_decode.hpp` decodes a whole EAAC sample with the engine's own codec (the NIS speech feed);
    `WorldAmbienceEngine` reads `<stem>.snr` from ambienceresident.big and `<stem>.sns` from ambience.big and decodes the
    zone's bed on a worker when it starts (09_univ_campus: 4.93 M frames, 5 ch, looped, 0.73-0.81 s), silent until done; the
    last two beds stay decoded.
  - Music: `MusicSegmentLibrary::add_retail_set` reads `<Set>_Stream.mus` directly. RECOVERED layout: 28-byte index entries at
    0x28, one per MPF sample in order (hash, index << 16, header slot, sns offset / 128, header size 8, ?, 0); the 8-byte SNR
    header at slot x 16 (EA-XMA, stereo, 44.1 kHz), the SNS chunks at offset x 128; subsong k = MPF sample k - 1. CHECKED: the
    first IPOD segments' headers give the converted manifest's frame counts (419151, 419152, 419151). Each segment is decoded
    when asked for and the next one ahead on a worker; `MUSIC segment N of <mus> decoded in X ms` logs each.
  - Emitters: `WorldEmitters` now posts its c_emitter / c_emitter_utility patches on the engine (`AemsFlipPatch::use_engine`,
    the emitter's own bank from audiofiles.big): one Sk8_Emitters_Project interface, the object starts the class's module in
    every loaded bank and the patch word picks the sound.
  Hidden run at University, `--audio-out wav:` (beds + music, standing still): before, digital silence between one-shots;
  after, ~-40 dBFS with the bed alone and ~-25 dBFS with the bed and the IPOD song. Still not ported: the sense-of-speed
  rocket grains, the startup bed, the overlays (stingers).
  CHECKED from a playtest-shaped copy outside the dev tree (`make_test_folder.py --no-game-files`, playtest exe build 157580,
  `gamedata\iso.txt` -> the Skate 3 ISO read in place, TU3; hidden, `--audio-out wav:`): `AUDIO_REGIONS University built
  from worldDIST_University.big ... (0.13 s)`, `WORLD_AMBIENCE ready ... from the retail ambience.big`, `WORLD_EMITTERS ready
  ... (on the audio engine from audiofiles.big)`, `MUSIC ipod from the retail Ipod_Stream.mus (1380 segments ...)`, bed
  09_univ_campus decoded in 0.71 s, segments ~13 ms; the WAV sits at -22 to -27 dBFS all through play (silence only before
  the scene and after shutdown).
- Falling wind (2026-11-14, user: "when im skating i can hear what seems to be the falling noise even tho im not
  falling"). SFXCTL_PlayerPhysics has two speeds (UpdateParams 824B0DA8 @824B0F2C / F34 copies them from the player record):
  mPlayerSpeed +0xD0 = SkaterData +0x68 = PhysOut_SkateboardMotion +0xA4 = |deck velocity minus its ground-normal part|
  (Skateboard::FillPhysOut 82C02A80 @82C030E4..8222C), and mLastPlayerSpeed +0xD4 = SkaterData +0x6C = |SystemReckoning
  mCentreOfMassVelocity| (FillSkaterData 827A1B78 @827A1D88..DE0), the body's 3D speed. The port read "mLastPlayerSpeed"
  as the previous frame's deck speed. SFXObj_SenseOfSpeed::UpdateParams 824E7980 runs the rattle and the rocket on
  mPlayerSpeed but the WIND TONE on mLastPlayerSpeed, and UpdateNicotine 824B19C8 writes PlayerPhysics input 14 =
  mLastPlayerSpeed x 1685.16 (inputs 0 / 1 / 7 / 8 = mPlayerSpeed); input 14 drives the SenseOfSpeed object's outputs 4
  (wind dry) and 5 (rocket level). So in the port the falling wind followed the board: in a 10 m drop the deck's
  along-the-ground speed stays ~0 and the wind never came (TU3: it swells with the fall), while on the ground (deck ~ body)
  it played as usual. Fixed: the tone and input 14 take |COM velocity| (also the music zone gate's speed, P+0x6C).
  Checked: drop test (wind word up to 793 / 1000, dry 350, rocket level 494 by the landing; before: ~0); replay of the
  user's TU3 line (on-board deck and body speeds agree, 3 of 830 frames differ by > 10 km/h). TU3's own deck speed spikes
  to 407-431 km/h during mounts, as the port's does (same ticks), so rattle / rocket starts there are retail.
  Diagnostic: SKATE3_SOS_TRACE=1 (speeds, wind / rocket levels every frame).
- NEXT: Collision CreateCollisionVoice (body / deck / rail-land messages), the other Contacts helpers (824BB8D8,
  824BBA00, 824C01E8, 824C07D8, 824C0DA8), Rail voices (824C3FC8, 824C4138), SkateBoard CreateSkateBoardVoice
  (grain bed, GrainPlayer AudBoard), Wheels CreateWheelsSubmix, footstep splices (classes A/B/C), ambience, emitters,
  music; then engine.frame() into the main loop and the user's SFX volume on engine sounds.
- Found while reading Wispp's output: RWAC's 6-to-2 fold is L = FL + SL + 0.707 C (sFoldDownMaps 28..33,
  `AudioSystem::render_stereo`); the old FrontendSound / AEMS folds used 0.707 on the surrounds (reverb and rear
  sounds 3 dB low).
- Next (me): `audio_system.hpp` (mastering voice stage 255 SubMix "Master" -> SampleCapture -> Dac, music
  master, GlobalEffects, SpliceManager, Aems, one output thread over s3_waveOut), then move the sound objects.
