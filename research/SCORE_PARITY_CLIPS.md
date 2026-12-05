# Score parity against retail comp clips (2026-12-01)

> Ported from the Community Edition in two steps. 2026-12-01 (Drifty): the clean-landing window, the clean bonus HUD and
> the config keys `clean_landings` / `score_multiplier`; "Installed" / rollback lines refer to the CE build. 2026-12-05 (CE
> main session, merged with Drifty's): the later rounds: one clean / sketchy grade on the first ground tick after touchdown
> (the second-tick regrade removed), the multiplied combo in the HUD's number, the vari fix, the switch / fakie label and the
> challenges' manuals rule. Not in skate 3 cpp: the online HUD record and Party Play's / online's multiplier-off rule.

Report from the user: fakie 360 hardflip -> dark catch -> dark late heelflip 360 gives 1075 in retail, 1012 in the CE build.
Clips the user sent (not in the repo): `20.4 - vari (1080p).mp4` (University ditch, one 36-trick flatground line) and
`Some 3 Trick Records - zermatox (1080p).mp4` (Library 1-Up). HUD read frame by frame (ffmpeg crops, 60 fps / 10 fps).

## Retail rule set confirmed by the clips

HUD number = `(int)(air + seq + pending) + (int)trick` (ScoreHolder::FillPhysOut 82DA6630). Before the landing reward it is the
plain sum of, per trick, `BaseScore x in-air scalar x DuplicateTrickPenalty(line count)` plus the spin metric
`AirPlayerSpin(n x 180) x in-air scalar x (penalty of the air's first trick)`. Flatground airs get 0 from the trajectory curves
(horizontal < 7 m, peak < 3 m). The landing reward multiplies (pending + air) by clean 1.1 / sketchy 0.9 / grind 1.1 / manual.

Retail values (db.big scoring_trick, read with `skate3_scoring_retail_tests <db.big> <tu3-mapped.bin> --dump`):
360hardflip 300, 360hardflip_darkcatch 150, darktolightheelflip 50 (HUD "Dark Late Heelflip"; lateflip_darkcatch 150 is
"Lateflip Darkcatch"), lateheelflip 150, laserflip 250, 360flip 250, inwardheelflip 225, hardflip 225. In-air scalars:
AirFromFakie 1.25, AirFromSwitch 1.0, AirFromManual 1.1, AirFromGrind 1.1, AirFromStationary 0.2 (COM speed < 4 m/s).
DuplicateTrickPenalty 1, 0.5, 0.25, 0.125, 0.06125 for 0..4+ earlier ends in the line. AirPlayerSpin = degrees (180 -> 180).

| clip | HUD sequence | formula |
|---|---|---|
| zermatox, fakie | 360 Hardflip Dark Catch **562** | (300 + 150) x 1.25 = 562.5 |
| zermatox | + Dark Late Heelflip + FS 180 **850** | (300 + 150 + 50 + 180) x 1.25 |
| zermatox | spin to FS 360 **1,075** (then Nose Manual / FS Revert 1,085, no CLEAN) | (300 + 150 + 50 + 360) x 1.25 |
| vari, fakie out of a manual | 360 Hardflip + Dark Catch **+619** | 450 x 1.25 x 1.1 = 618.75 |
| vari | Dark Late Heelflip **+8** (4th in the line) | 50 x 1.375 x 0.125 = 8.6 |
| vari | Dark Late Heelflip 180 **+248**, 360 **+247** | 180 x 1.375 = 247.5 per half turn |

So retail's 1075 is the full combo with a neutral landing. The only rule mix that gives the port's 1012 is the same air with the
Dark Late Heelflip scoring 0: (300 + 150 + 360) x 1.25 = 1012.5 (brute force over penalties, landing factors and stance).

## Port audit

- ScoreModule (src/scoring.cpp) reproduces every clip value: new pinned cases in tests/scoring_retail_tests.cpp
  ("score parity"): 625 / 850 / 1075 for the zermatox air, 300 -> 330 for the flick-out chain, 414 for spin + sketchy (the
  factor covers the spin metric, 82DA6468), and vari's x1.375 out of a manual.
- Live hidden replays (user-approved; folder G:\Skate 3 recomp\_clean-parity-run, scripts d*/f*/g*/k*/m*/n*.txt,
  `run_dark.sh NAME SCRIPT`, trace gains a `sw= fk= reg=` stance column). Script tick + ~62 = game tick.
  - Regular: 360 Hardflip 300 -> Dark Catch 450 -> DarkToLightHeelflip 500; banked 500 (landing kind 3) / 550 (clean). OK.
  - Fakie after a landed BS 180 (k1, m1): 375 -> 562 -> 625 (k1, banked 937 at x1.5) and with a 180 after the flick-out
    849/850 (m1, banked 1275 at x1.5): identical to retail's 562 / 850 including the separate "Air / Half-Cab" line.
  - Stance: a long backwards roll turns into switch (Riding.Turning.Switch; trace sw=1 fk=0) and scores x1.0; right after a
    landed 180 the trace shows fk=1 and x1.25. An over-rotated 180 lets the board swing back to forward (k3) -> regular.
  - Takeoff below 4 m/s COM speed -> x0.2 stationary (k2/k3); the port's COM speed is HOST (skeleton COM velocity).
  - A flick-out whose first stick point lands on the tick the DarkCatch state hands over to InAirDark is ignored (d7, game
    tick 350): the skater lands dark and runs out. One tick later (d8, tick 354) it is taken at once. Retail timing for that
    boundary is unknown (no retail capture with the controller overlay at that frame).
  - Spin with the stick held through touchdown lands sketchy (n1: result 1, side 3.36 m/s, scalar 0.97 -> x0.9).
- Not reproduced yet: the 1012 itself. A flatground replay does not reach a full 360 after the flick-out (air ~43 ticks;
  the `launch ... UP` script line did not add height in --script-live). Needed from the user: what the port's HUD listed for
  that air (was "Dark Late Heelflip" there, any SKETCHY), or a clip of the port doing it.

No scoring code change was needed for the clip values. Diagnostic only: score_feed.hpp trace stance column.

## Round 2 (2026-12-01): whole clips, then grabbed landings

- Clip 2 (zermatox) every air checked: 450/680/748 CLEAN (x1.0 first air), then fakie-out-of-manual airs at x1.375
  (360 Flip Dark Catch +550 + manual points), Dark Late flip + 180 = +316, each extra 180 = +247/248. CLEAN after
  nearly every spun Dark Late air (748, 2,490, 3,523, 6,128, 2,300, 2,445, 2,383).
- Comp score (top right) = plain sum of sequences (748 + 2,490 = 3,238; + 3,412 = 6,650): 1-Ups run with the
  multiplier off. Port: online 1-Up / Spot Battle / Party Play turn it off (checked headless: three kickflip sequences
  bank 110 each, no carried repeat penalty); OFFLINE career challenges keep it on (retail reads the challenge's own
  setting, key 0xCB837EEF50958FBB). Parity gap, not an undervaluation. Not fixed.
- Port, live replays: x1.1 out of a manual works (kickflip 110, n_kickflip_underflip 165); fakie x1.25 works after a
  landed 180; a long backwards roll becomes switch (x1.0).
- Flick-out landings: after a board-flipped dark catch the port's board settles ~4-7 deg off travel at touchdown
  (d8 5.7, g1 7.0, g2 3.9, g3 4.3, h2 3.7, k1 6.7) -> kind 3, no CLEAN; plain flips 0.8-1.9 deg. The scorer's player-yaw
  counter drifts 0 -> ~37 deg through those airs with no spin input (d8/d9).
- Grabs held into the landing (user: "harder to get a clean landing than rpcs3 when landing in a tail grab"; RPCS3 clip:
  BS Shifty Tail Grab BS Cab 360 Frontflip landed holding the grab, 1,767 -> 1,922 CLEAN):
  | port replay | board vs travel at the first ground tick | grade |
  |---|---|---|
  | ollie | 1.7 | clean |
  | BS Grab held (stick neutral) | 5.1 (pose +5..6 deg from grab start) | none |
  | BS Grab held, stick 0.5 | 2.8 (o 0.0492) | clean, just |
  | FS / Double Grab held | 1.3 / 0.6 | clean |
  | BS Grab released early | 0.4 | clean |
  Two ticks after touchdown physics has squared the board (-2.5, then ~0). The graph runs FORCE_ANIM_SKATEBOARD in InAir
  and FORCE_PHYSICS_SKATEBOARD in Land / OnGround (the ground grab state included); the port grades on the first
  filtered-ground tick (state 201 + contact + air_count > 5, 82DE5BA0), while the board still holds the grab pose.
  Hypothesis: TU3 grades a tick or two later / on the physical board, so a held grab lands clean. NOT confirmed: needs a
  retail recording of held grabs (ReXGlue recomp + TU3Trace, user playing; F8 replay does not work in that build).
- Scripted right stick + trigger never produced the named Tail Grab (TailGrab intent = BoardAdjustUp + grab); held
  board-adjust tweaks through touchdown bail.

## Round 3 (2026-12-01): the landing grade tick (fix shipped, user: "Fix it without" a retail recording)

- TU3 grades the physical deck part 6 (82C02AD8: parts +0x240 = part 6), like the port. The difference is the tick:
  on the port's first filtered-ground tick (201 + contact, the touchdown) the deck velocity has not yet turned toward the
  board; one tick later it has. o on the touchdown tick -> next tick: BS Grab held 0.088 -> 0.038, flick-outs d8 0.099 ->
  0.032, g1 0.121 -> 0.046, g3 0.076 -> 0.041, plain ollie 0.028 -> 0.013, kickflip from a manual 0.073 -> 0.049. The
  retail recording's touchdowns (CLEAN_LANDINGS.md 3.6) sit in the next-tick range (0.017-0.040 for 2.7-4.9 deg boards),
  and the user's RPCS3 clip lands a held BS Shifty Tail Grab CLEAN. INFERRED: TU3 grades a tick later than the port
  (not traced to the call order: the conditioner 82DE56B0 that calls FilteredState 82DE5BA0 and CalcLandingQuality
  82DE61D0 is reached only indirectly).
- Fix (graph_skater.cpp, "score parity"): out.landing_* (read only by score_feed.hpp) now comes from a scoring copy graded
  on the first ground tick after touchdown, with that tick's deck velocity / deck forward / contact normal and the
  touchdown tick's air spin (Ground Enter clears the spin); the touchdown tick reports no analysis; a bounce back into the
  air falls back to the touchdown grade. The animation keeps the touchdown-tick grade (landing animations unchanged).
  config.ini `clean_landings = retail | strict` (default retail; strict = the old tick), `--clean-landings`.
- config.ini `score_multiplier = on | off` (off: no multiplier and no line in any mode, like retail 1-Ups / Spot Battle /
  Own the Spot), `--score-multiplier`.
- Live replays, new build, retail vs strict: BS Grab held 28 CLEAN vs 26; 360 Hardflip Dark Catch -> Dark Late Heelflip
  550 CLEAN vs 500 (d8, g1, g3); kickflip out of a manual 159 vs 148; plain ollie, FS grab, straight flips, fakie f3 and
  the 6.7-deg k1 landing unchanged.

## Round 4-5 (2026-12-01): flips and high drops, from the user's own landings

- Round 4 (reverted): the skater's COM velocity instead of the deck velocity for the grade: worse on flick-outs and
  heelflips. The suspected deck-velocity gap does not hold: on straight airs the port's deck velocity is as steady as
  TU3's (vert ~1.0 m/s vs retail 1.1-1.2), and retail also jolts on the first KnownAir ticks; the ollie's swing is its pop.
- The retail recording's graded velocity (SkateboardMotion +0x50) equals the deck body velocity.
- User trace (`--score-trace`, _clean-parity-run/user-landings.tsv, 37 landings): ~20 clean on board; 5 "sketchy" ones are
  re-mounts after running (500 -> 200 -> 103, no points); ~7 near misses: 3.3-4 deg off on the first ground tick, 1.1-1.7
  on the second. Scripted: the deck velocity turns onto the board ~1.3 deg a tick on light flat landings and in one tick
  on hard drops (the retail recording is vert only, also one tick).
- Round 5 fix (graph_skater.cpp): grade on the first ground tick after touchdown and, if not clean, regrade on the second.
  Replays: 360 Flip 250 -> 275 CLEAN; kickflip / heelflip / varial / ollie / held BS grab / flick-outs (550) / ditch-drop
  kickflip (165) clean; the 6.7-deg k1 landing and the spin-through-touchdown n1 landing still not clean.
- Installed 05F585C9...C70D; rollbacks skate 3.exe.before-clean-second-tick (Round 3 + trace columns) and
  skate 3.exe.before-score-parity (the original). Score trace gains `dy= vy=` (deck heading / travel, trace only).

## Round 6 (2026-12-01, user: "just fix it"): three-tick clean window, installed

- graph_skater.cpp: the scoring grade is taken on the first ground tick after touchdown and regraded on the next ticks
  until clean, up to three ground ticks (score_landing_wait = 3), each with that tick's deck velocity / forward / contact
  normal and the touchdown tick's air spin. scoring.hpp FrameInput::reward_delay_extra (scoring.cpp reward_frames =
  2 + extra; score_feed.hpp default 1, main.cpp 1 with clean_landings = retail, 0 with strict) so the air reward waits for
  the third-tick grade. Retail evidence: on the user's retail recordings the board is lined up on the first ground tick;
  the port's deck velocity takes 2-3 ticks to turn onto the board (1.3 deg a tick on light landings).
- main.cpp: test-only `--map NAME` (e.g. --map DownTown.skate) so hidden replays can start in Downtown.
- Replays (installed exe): kickflip 110, heelflip 110, 360 flip 275, varial 220, held BS grab 28, flick-outs d8/g1/g3 550,
  kickflip from a manual 159, ditch-drop kickflips 110 / 165, the user's retail memorial line replayed at the memorial
  2262 — all CLEAN; the 6.7-deg k1 landing and the spin-through-touchdown n1 landing still not clean (625 x1.5 = 937).
  Scoring tests pass (skate3_scoring_retail_tests, skate3_scoring_tests).
- Retail check: the user's ReXGlue recording tu3-20261201-035835 (memorial drop, 18.5 m, spin + tail grab) grades
  o -0.044 on the contact tick (clean); the same inputs replayed in the port at the memorial (--map DownTown.skate,
  tools in the session scratchpad: tu3_to_script.py) land with o 0.011, clean.
- ReXGlue recomp trace mod (G:\Skate3Recomp-Windows\Mods\TU3Trace): rebound F9 start / F9 save, F8 discard; pad logged
  through pad_hook=8296D3D0 (the XInput proxy is not loaded in this build). Backups tu3_trace.dll.before-f9 and
  tu3_trace.ini.before-f9. Mod source with the rebinding: the 2026-12-01 session scratchpad copy (recomp_mod); the
  playtest checkout's tools/recomp_trace_mod was left unchanged.
- Installed DEBBDBF5...1932; rollbacks skate 3.exe.before-clean-three-ticks (Round 5), before-clean-second-tick (Round 3),
  before-score-parity (the original build).

## Round 7 (2026-12-01): vert drops "give no cleans" = the HUD never showed CLEAN (fixed, installed AA7AEE2F...E51F)

- User's vert session (diagnostic SCORE_LANDING lines in gamedata\last_run.log + --score-trace): every memorial drop was
  graded CLEAN (o -0.011..-0.038 on the 2nd/3rd ground tick) and the x1.1 was paid (banked 4062 / 3950 / 4074 / 3720 /
  3724 / 4216), but the label never showed: with the later grade the reward lands on the tick the combo banks, and the
  movie (UpdateTrickScoring) only draws CLEAN / SKETCHY while the sequence score is above 0.
- Fix: score_feed.hpp sets the HUD's clean / sketchy label on the rising edge of the scoring grade (out.landing_analyzed),
  while the combo score is still up (same sketchy rule as check_air_reward); the points still take the grade at the
  reward. Grade window back to two ground ticks (graph_skater score_landing_wait = 2) and TU3's two-tick air reward
  (score_feed reward_delay_extra = 0). Tried and dropped: holding the banked score on the HUD, reordering
  CloseTrickDisplay, dropping the timer refresh (assets/src/trick_display.cpp reverted).
- Checked with HUD screenshots: quarter-pipe ollie "144 CLEAN" (restored), memorial drop "2,056 CLEAN" in cyan.
  Scoring tests pass. Rollback skate 3.exe.before-clean-hud (Round 6 + diagnostics).
- graph_skater.cpp keeps a SCORE_LANDING stdout line per graded landing (diagnostic).

## Round 8 (2026-12-01): the clean bonus went to the line, not the active number (fixed)

- User: "when landing clean in our build it scores the clean points in the bottom of the hud in the line score when it is
  meant to be in the numbers above where it stores active points". Retail evidence: the RPCS3 clip above (1,767 -> 1,922
  CLEAN in the active number), the zermatox airs (450 / 680 / 748 CLEAN); the movie draws CLEAN only while the active number
  is above 0 (TRICKDISPLAY2_HUD.md UpdateTrickScoring), so retail shows the rewarded combo for at least one tick.
- TU3 check (tu3-mapped.bin, capstone): Update 82DA33E0 order manage 82DA4010 -> anim 82DAC498 -> collector update ->
  CheckForAirSequenceReward 82DA3310 -> meters -> CheckSequence 82DA37B0 -> CheckLine 82DA3B38 -> FillPhysOut 82DA4238;
  air exit stores reward_frames 2 (82DA88D8); 82DA3310 fires at 0, else decrements; IsActivitySequenceWorthy 82DAB2A8
  (wheels < 3 / frames < 3, frames < 8 with tricks) — all as src/scoring.cpp. So with four wheels down by the third ground
  tick the reward and the bank fall in the same Update (port trace HUD11.tsv tick 309: 2056 -> 0, line 0 -> 2262). The
  module adds the bonus to `seq` correctly; the HUD never sees it there. Retail's later bank must come from its inputs
  (wheel contacts / filtered state after touchdown), not measured: no retail capture with Collision +0.
- Fix (display only; the module's scoring, events, online facts keep TU3's order): ScoreState::display_sequence_points /
  display_line_points. On a tick where a landed air is rewarded and the combo banks (not by a bail / runout) they are
  FillPhysOut's sum before the bank and the line before it; otherwise hud_points / line_points_int. score_feed.hpp feeds
  them to the trick HUD and the online HUD record, so the HUD shows "110 CLEAN" with the old line, then 0 / line 110.
  tests/scoring_retail_tests.cpp "clean bonus HUD" pins it (bank on ground tick 2, active 100 -> 110 -> 0, line 0 -> 110).
- Also seen (not changed): TU3's GetGeneralInfo [0] / GetCurrentSequenceScore read TricksBackEnd +0x90 = Scoring2 +0x24 =
  fctiwz(multiplier x (trick + pending + air + seq)) (82DA42D0..4324, PhysOutModule_Hud 82775750), i.e. the pre-multiplied
  HUD score; the port feeds the plain hud_points.

## Round 9 (2026-12-04, "vari fix"): the flip before a quick dark catch never scored (fixed)

- Tester report (goofy): Nollie 360 Hardflip Dark Catch 360 into a Nose Manual 809 in the port vs 1,182 on console; Nollie
  Laserflip Dark Catch 360 735 vs 1,148. Console values = (300 / 275 + Dark Catch 150 + Dark Late flip 50 + 360) x 1.375
  (AirFromFakie 1.25 x AirFromManual 1.1): 1182.5 / 1148.1. Port values = the same airs WITHOUT the flip:
  (150 + 50 + 360) x 1.375 = 770 (+ the nose manual = 809) and (150 + 25 + 360) x 1.375 = 735.6 (the Dark Late flip's second
  use in the line at 0.5).
- The user's clips (CONSOLE POINTS.mp4, recomp points.mp4, 2026-12-03, not in the repo; HUD read frame by frame): console shows
  "360 Flip" (+378) then "360 Flip Dark Catch" (+206) on every fakie-out-of-a-manual air; the port shows "Laser Flip Dark Catch"
  / "360 Hardflip Dark Catch" with no flip line and only +206 when the dark catch starts at once (B held through the pop). Airs
  whose flip carried a spin first ("360 Flip BS Half-Cab") scored the same on both.
- Cause: TU3's ScoreModule runs inside the physics tick, PhysicalPlayerHiLOD::Update5_ProcessOutput 82DB6EC0, which copies the
  trick data (82DB7974..7980: AnimOutPhysIn +0x2898 -> PhysOut_Trick mCurrentAnimData, read by ProcessAnimData 82DAC498) and the
  stance bytes (82DB7A64..7AA4: +0x2883 -> animation +0x9D switch, +0x2884 -> +0x9B fakie, +0x2886 -> +0x9E regular) from the
  AnimOut packet the previous animation update published (a physics tick reads the animation of the tick before it; the port
  already does this for physics, graph_skater.cpp "Processed2468 bit20 next tick"). score_feed.hpp fed the module THIS tick's
  graph output, one tick early: when the graph entered <Flip>.DarkCatch on the first air tick (the graph reads that tick's
  KnownAir), the Air collector's first tick already saw the dark catch and the flip was never started. In TU3 the first air tick
  still sees the flip (announced, MinTrickTime 0), the dark catch replaces it on the next tick.
- Not goofy-specific: any stance, any flip whose dark catch (or other replacing trick) starts on the first air tick. The tester
  rides goofy.
- Fix (score_feed.hpp AnimOutScoring): the feed keeps the tick's AnimOut fields (ScoringTrick / grab / handplant names, Score
  bits, riding_switch, riding_fakie, regular_stance) and gives them to the module, the trick display and the online HUD record
  one tick later; physics inputs (filtered state, landing analysis, deck, COM) stay on their tick.
- Checks: new ctest score_feed_goofy_dark_catch (tools/deck_viewer/score_feed_tests.cpp, on db.big + the TU3 image): the goofy
  fakie-nose-manual airs score the flip (412.5 / 378.125) and add 1,183 / 1,148 HUD points (console 1,182 / 1,148; HUD ints);
  with the old timing the same test gives the flip -1 (never begun) and +770. Hidden replay (scratch pad fmb330_n360hard, goofy,
  B from the pop out of a fakie nose manual): before "360 Hardflip Dark Catch" only (41.25 at a stationary x0.2), after
  "360 Hardflip" 82.5 then the Dark Catch 41.25.

## Round 10 (2026-12-04): the HUD shows the multiplied combo; one clean grade

User: "fakie points are still too low ... skate 2 skate 3 points are correct, but it seems to only be broken in carreer", then
"your calculating sketch and cleans completly wrong i think you might be stacking clean and sketchy points?" and "cleans are
like too ez to get".

- HUD number (FIXED): TU3's trick HUD shows Scoring2 +0x24, not the plain combo. RECOVERED (IDA on tu3-mapped.bin, scratch
  copy): FillPhysOut 82DA42D0..4324 stores fctiwz(m x (((+0x30 + +0x2C) + +0x28) + +0x20)) at Scoring2 +0x24, m = the
  multiplier meter's value while the multiplier is active (module +0x82), else 1.0; PhysOutModule_Hud::Update 82775750..58
  copies +0x24 to TricksBackEnd +0x90; GetGeneralInfo 825C2D90 hands +0x90 to the movie as [0] and its formatted text as [1]
  ([2] / [3] are the sketchy / clean bytes +0x98 / +0x99, [5] / [6] the line +0xC0). Round 8 had noted the value and left the
  HUD on hud_points. So at x1.5 / x2 / x3 the port's active number was 1/1.5 .. 1/3 of retail's, and the bank then added the
  multiplied number to the line. Only free skate / career keep the multiplier on: Party Play, online and 1-Ups (multiplier
  off) showed the same number as retail, which is why "only career" looked broken; the user's fakie-out-of-a-manual lines
  run at x3. src/scoring.cpp fill_state: display_sequence_points = that value; the bank-tick hold (Round 8) is the clean
  combo at the multiplier it banks at. tests/scoring_retail_tests.cpp "HUD multiplier" pins it.
- Fakie itself: no stance bug found. Scripted career-mode runs (University, --score-trace) give fk=1 after a landed 180 for a
  regular and a goofy natural stance, and the regular fakie heelflip scores 100 x AirFromFakie 1.25 = 125 (x clean 1.1 =
  137.5). The user's career log names fakie airs as retail does ("Heelflip BS Half-Cab", "Laser Flip FS Cab 360").
- Clean grade (FIXED): the second-tick regrade of Rounds 5-7 is gone (graph_skater.cpp score_landing_wait = 1): one grade,
  on the first ground tick after touchdown (Round 3). With the regrade, a landing that missed CLEAN got a second try a tick
  later, with no TU3 evidence; in the user's career log (build 118173) 7 of 71 moving landings were CLEAN only through it
  (21 on the first tick, 42 on neither). And the HUD label took the first grade (score_feed's rising edge) while the points
  took the second: SKETCHY or no label on screen, the clean x1.1 paid. The scorer itself never stacks the two (clean and
  sketchy come from one landing result, check_air_reward). CalcLandingQuality (TU3 82DE61D0, landing_quality.cpp) stays:
  CLEAN = the board within ~3 deg of its travel (|orientation| < 0.05) and not still twisting.
- Replay research/demo/clip_ride.txt (hidden, University, the same inputs): every landing scores the same except the one
  near miss (kind 3, o 0.0546 = 3.1 deg): 220 CLEAN before, 200 now.
