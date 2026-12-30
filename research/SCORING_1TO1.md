# Skate 3 TU3 trick scoring, 1:1 port (branch `skate3-scoring`)

Goal: the C++ port's trick points equal Skate 3 Xbox 360 TU3's, bit for bit, for competition play.
Code: `include/skate3/scoring.hpp`, `src/scoring.cpp` (the ScoreModule), `tools/deck_viewer/scoring_retail.hpp`
(data from the user's own game), `tools/deck_viewer/score_feed.hpp` (PhysOut -> scoring adapter + HUD glue),
`assets/src/scoring_vault.cpp` (vault layout images). Tests: `tests/scoring_tests.cpp` (rules, synthetic data),
`tests/scoring_retail_tests.cpp` (TU3-derived values on the user's db.big + TU3 image).

Base: driifty's retail Score2 pass, commit 29d6cc5 (`src/scoring.cpp` 605 lines, `score_feed.hpp`, `scoring_retail.hpp`,
`scoring_vault.cpp`). Its structure (Score2 ScoreModule: collectors, holder, sequence, line timer, momentum meter,
vault-driven tuning, the trickdisplay2 HUD feed, mission telemetry, big-trick popups) is kept; the engine body was
rewritten in TU3's own structure because almost every collector differed from TU3 (tables below). His HUD feed, mission
telemetry, trick groups, popups and big-trick code are kept as they were, now fed by the TU3 engine.

## Evidence

Labels: **RECOVERED** = read from the TU3 binary (IDA on a copy of `sk83_tu3.i64`, asm checked where the decompile was
unclear, constants read from `tu3-mapped.bin`); **INFERRED** = structure from the Skate 2 Rust port's Skate 3 path or a
reasoned reading, not fully decoded in TU3; **HOST** = the port supplies an approximation of a TU3 input (the scoring
rule itself is TU3's).

Sources:
- TU3 function dumps of 0x82DA0000..0x82DB2000 (216 functions, Hex-Rays + disassembly), the collector / meter vtables
  (8232812C..82328264) and PointGraphEval 82481E10. Four sub-specs written from them (module core, holder/scorable,
  air, ground/grind/handplant/offboard); the key arithmetic (graph evaluator, TimedArcLength, meter decrement,
  CheckSequence, EndSequence, the air reward) was re-read from the asm for this report.
- Skate 2 Rust port, Skate 3 mode (`crates/skate2-core/src/physics/player/output/conditioning/scoring`, audit
  `docs/skate-3-physics/20-scoring-audit.md`): a faithful lead. Where it deviates from TU3 it is listed below.
- The vault: `scoring2_general` (484-byte layout), `scoring2_states` (1692), `scoring_trick` (192) from db.big; field
  names resolved by hash (`assets/tools/attrib_class_layout.cpp` + the known names).
- No TU3 trace recording has score columns (all 15 checked; `trick` / `trick_active` are empty), so the tests use values
  worked out by hand from the listing and the vault.

Arithmetic policy: binary32 everywhere; `fmadds` / `fnmsubs` / `vmaddfp` / `vnmsubfp` are fused (`std::fma`); `fsel(a,b,c)`
is `a >= 0 ? b : c` (NaN takes c); `fctiwz` / `fctidz` truncate toward zero (the 64-bit form keeps its low word);
`fcmpu` branches keep their ordered / unordered direction (e.g. `!(x < y)`). VMX lengths are `vmsum3fp` +
`vrsqrtefp` + two Newton steps + `x*e` with a zero guard (82DB0604..0658), using the repo's ReXGlue-derived
reciprocal-square-root and dot-product candidates (`research::reference_rotation_candidate`, not console-verified).
MSVC `/fp:precise` does not contract `a*b+c` on its own.

## Data from the user's game (no hard-coded tuning)

| data | TU3 reader | port |
|---|---|---|
| `scoring2_general` / `scoring2_states` values | `layoutPtr + offset` everywhere | `ScoringTuning::from_layout` reads the vault layout images at the same offsets (RECOVERED offsets) |
| scoring_trick collections | `TrickScoringSettings::Set` 82DA2340, `LookupTrick` 82DA25B8: keyed by the lower-cased collection name; +0x88 ScorableID, +0xA0 BaseScore, +0x70 TrickType, +0x8C MinTrickTime, +0x98 fakie variant, +0x74 difficulty, byte +0x94 grind grab | `TrickDatabase` keyed by lower-cased name, values from the collection layout (RECOVERED) |
| scorable table | `gScorableInfo` 0x820862A8, 332 x {id, link0 (convert-from), link1, category, trick type, name} (static data in the XEX) | read from `private/menu/tu3-mapped.bin` (the user's TU3 image, `tools/prepare_tu3.py`), like `challenge_ai_lines.hpp` does (RECOVERED) |
| anim name -> id | `AnimNameToScorableID` 82DA5AC8 (base-38 FastString of the table names) | case-insensitive name match on the table (RECOVERED) |

Stock values the tests pin (vault, scoring2_general): WipeoutSequencePenalty 0 (+340), TapTrickPointScalar 0.3 (+348),
tiers 800 / x3 (+352/+356), 450 / x2 (+360/+364), 50 / x1.5 (+380/+384), momentum 100 pts/s (+368), max 801 (+376),
"allow drop" 799 (+372), line timer 50 pts/s (+476), max 400 (+480), MinSideSpeedForSketchyLanding 0.5 (+416). scoring2_states:
MaxSecondsGroundSequenceMaintainsLine 5 (+1532), AirToCleanLandingPointScale 1.1 (+1584), AirToSketchyLandingPointScale 0.9
(+1568), AirToGrindBonusScale 1.1 (+1576), AirFromStationaryBonusScale 0.2 (+1672), AirLaunchMinGroundSpeedForNonStationary 4
(+1644), AirFromManual / Grind 1.1, AirFromFakie 1.25, AirThresholdFor180Spins 80 (+1596), AirPointsPerFlip 300 (+1600),
HippyFlipBonusScale 4 (+1536), countdown fractions air 0.5 / 0.8, grind 0.05 / 0.1, ground trick 0.2 / 0.2, handplant 0.2 / 0.2.
Field names newly resolved by hash: AirToCleanLandingPointScale, HippyFlipBonusScale, HandplantTimeScore,
Handplant / Offboard Line and Momentum Countdowns. Unnamed but placed by offset: gap graphs +1200/+1280/+1360/+1440, gap
heights +1660/+1664, over-entity scales/points +1604..+1632, handplant height graph +400.

Literal constants in the scoring code (RECOVERED from the image): 0.0 (0x82165A10), 1.0 (0x8231A844), 1.001 / 1.000001
(meter hold, 0x822F894C / 0x822F8958), 1.01 (line stoke), 0.005 (arc step, 0x82099920), 60 (0x8303745C), 1/60 (0x820849C8),
0.5 (sketchy anim scalar, 0x8209975C), 0.65 (wall ride, 0x820BB0EC), 0.1 (pumping, 0x820641A8), 0.01 (hippy flip probes,
0x820D71E8), 57.29578, 1/180, pi, 2pi, 0.2 / 16 (hippy start scalar), literal frame limits 3 / 8 / 5 / 6 / 30 / 2.

## Rules

Status vs 29d6cc5: MATCH (driifty had it), WRONG (had it differently), MISSING (did not have it). Every row is implemented now.

### Per tick: ScoreModule::Update 82DA33E0 (RECOVERED)
Order: reset bit -> runout memory (30 frames, `State+0x4E`; running-out = anim byte or memory) -> DigestExternalInput (reset
sequence needs in-sequence, multiplier active, manuals-are-connectors) -> takeoff normal (ground / grind normal by physics
category, else world up) -> holder clears (event lists, `+0x1C5D` = PhysOut_Air+452, trick score 0, banked 0, initial
sequence int) -> ManageCurrentCollector -> ProcessAnimData + collector Update2 -> (HoM WipeoutScorer, not ported) ->
air-reward check -> line decrement -> momentum decrement -> CheckSequence -> CheckLine -> gestures -> FillPhysOut.
29d6cc5: order MATCH; runout, the reset-sequence rule, the hold byte and the per-tick holder clears MISSING.

### Collector selection: CalculateScoreCollectorType 82DA3DD8, ManageCurrentCollector 82DA4010 (RECOVERED)
| rule | 29d6cc5 |
|---|---|
| requested teleport -> Wipeout collector | MISSING |
| nothing scores (Teleport collector) until the skater has been on the ground (filtered ground with a wheel down, grind or offboard); Reset re-arms this | MISSING |
| physics state 600 with filtered air/ground -> Handplant (if handplants are enabled) | partial (state 600 only) |
| hysteresis on the current animation's scorable category: filtered air while the Ground collector holds a ground-category trick stays Ground; filtered ground while Air holds a flip stays Air (flatground tricks) | MISSING |
| Air needs trick type 1 enabled, Grind type 5 and no tipslide block, Handplant type 6 | MISSING |
| filtered offboard / offboard air -> Offboard collector | MISSING (mapped to Other / Air) |
| exiting into Wipeout, Teleport or Offboard does not score the old collector (cancel); other changes score it | WRONG (only other/wipeout cancelled) |
| entering Offboard: running out -> OffboardRunout, else a pending air reward is lost unless already landed | MISSING |
| reset-sequence on an unchanged collector: Exit(score) + Enter | MISSING |

### Scorables and the holder (RECOVERED)
| rule | address | 29d6cc5 |
|---|---|---|
| point scalar = (CalcPointPenalty x ExternalInput+0xAE0 (=1.0)) x caller scalar | 82DAC620 | MATCH |
| point rate = PointRateScalarVsBaseScore(base) x point scalar; min ticks = fctidz((MinTrickTime + extra) x 60), unsigned compare | 82DA45C8 | MATCH (rounding of the conversion only) |
| settings come from the collection NAMED by the published trick (variants sharing a ScorableID keep their own BaseScore / MinTrickTime / type) | 82DA25B8 | WRONG (first collection per id won) |
| announce: base x scalar, x TapTrickPointScalar if a tap, added to the score | 82DA5DE0 / 82DA46D0 | MATCH |
| tap = ending announced before the beginning; cancel path (no sequence add) and convert path (old ends unbanked, new begins with its base) | 82DA5F98 / 82DA60F0 / 82DA6320 | MATCH tap; cancel MISSING; convert MATCH in effect |
| DuplicateTrickPenalty: line history s8[332] saturating, incremented when a trick ENDS (EndTrickGeneric), category 5 exempt, curve over (float)count; cleared by Reset and at line end | 82DA5D18 / 82DA6198 / 82DA3B38 | MATCH (category taken from the vault, not gScorableInfo) |
| category / trick type of an id from gScorableInfo, not the vault | 82DA5D18, 82DA6260 | WRONG |
| EndAirTrick: non-metric flushes pending into air; flips (category 3) go to pending; metrics straight to air; nothing while held | 82DA6260 | MATCH (no hold) |
| per-sequence trick and type histories (outputs; Tricks objectives) | 82DA6198 / 82DA6538 | MISSING (to the challenge scripts since 2026-12-22, see below) |
| RewaredAirSequence: seq = fmadds(pending + air, factor, seq) | 82DA6468 | WRONG (mul then add) |
| EndSequence: line += adjusted if the line is active (just-started flag when line <= 0 and adjusted > 0); banked; finished score = low word of fctidz | 82DA6538 | MATCH |
| HUD ints: (int)session, (int)line, (int)((air + seq) + pending), (int)trick, HUD = int seq + int trick; pre-multiplied = fctiwz(mult x (((trick + pending) + air) + seq)), mult 1 when the multiplier is inactive | 82DA6630 / 82DA4238 | WRONG (float sums, other order) |
| the hold byte +0x1C5D (PhysOut_Air+452) gates every live trick-score add, histories and the air banking | many | MISSING (now wired; the viewer never sets Air+452 while riding, see inputs) |

### ProcessAnimData 82DAC498 (RECOVERED)
Raw id = AnimNameToScorableID(name) only with anim bit 0x01000000 or 0x02000000; filtered = raw unless its collection is
missing or its TrickType is disabled; with bit 25 the ground grabs 67..69 are dropped and the bit cleared.
29d6cc5: MISSING (ids from published names, no enable mask, no 67..69 rule).

### Meters and the multiplier (RECOVERED)
| rule | address | 29d6cc5 |
|---|---|---|
| decrement: points = fnmsubs(rate x dt, fraction, points) (one rounding); hold: below 1.001 from above 1.000001 restores the old value (prevent-zero); otherwise <= 0 clamps to 0 and sets just-reached-zero | 82DA4C28 | WRONG (unfused) |
| fractions: Air 0.5 / 0.8 (+1640/+1636), Grind 0.05 / 0.1, Handplant 0.2 / 0.2, Ground 0.2 / 0.2 only while the ground frame score > 0 (else 1.0, INFERRED for the cut branch), Offboard ground-trick fractions while a hippy jump is announced, else +1528 / +1524 | vtables slot 7/8 | MATCH air/grind/handplant; ground uses the holder trick score; offboard MISSING |
| line prevent-zero while in sequence: always off the ground; on the ground only while the hold counter < trunc(5 x 60) = 300; the counter counts consecutive frames where the hold actually fired on the ground, else 0 | Update 82DA35F4.. | WRONG (counted every ground frame, off by one, never re-armed) |
| stoke: fsel(max - (points + score), sum, max) | CheckSequence | MATCH |
| the finishing sequence is multiplied by the multiplier read BEFORE its own stoke | CheckSequence | MATCH |
| tiers from the meter after the stoke: >= 800 x3, >= 450 x2, >= 50 x1.5 (unordered compares take the tier); the multiplier changes when the tier is higher, or the sequence scored more than 799 (so it can drop only then) | CheckSequence | MATCH |
| the line timer is stoked only when the new multiplier > 1.01; the sequence joins the line only while multiplier active and the line timer > 0 | CheckSequence | MATCH |
| line end (multiplier back to 1, line -> session, histories cleared): wipeout, running out, line timer just reached 0, retrieving the board; timer at 0 otherwise only banks the line (histories cleared when not in sequence) | 82DA3B38 | partial (runout and retrieving board MISSING) |

### CheckSequence 82DA37B0 (RECOVERED)
Not wiping out / running out: worthy = collector IsActivitySequenceWorthy(was in sequence). Wipeout: a pending air reward is
lost (air / pending zeroed, reward at 1.0), scale = WipeoutSequencePenalty (0). Runout: OffboardRunout, same scale.
Sequence flags (in / completed / begun), restart on reset-sequence, then on completion: air reward with factors ->
raw = ((pending + air) + seq) -> scale < 1 ? raw x scale : raw -> meters -> EndSequence(mult x points).
29d6cc5: MATCH except runout (MISSING).

### Air (RECOVERED unless noted)
| rule | address | 29d6cc5 |
|---|---|---|
| Enter: reward any pending air at 1.0, Reset; in-air scalar x AirFromManual / AirFromGrind from the MOST RECENT scorable (active list tail, else ring tail) trick type 8 / 5; stationary when AirLaunchMinGroundSpeed^2 > |v - up (v.up / up.up)|^2 (VMX dots, one fdivs) with v = system damped COM velocity -> x 0.2; switch xor fakie -> x AirFromSwitch / AirFromFakie | 82DA8078 | WRONG source (last ended trick; damped deck speed) |
| trajectory: gain = (deck - takeoff) . takeoff normal; horizontal = VMX length with y zeroed; height to peak = highest deck y - takeoff y; points = (curve x repeat) x in-air; live score gets horizontal + peak only | 82DA8FF8 | WRONG order / sqrt |
| spin: one source at a time. No valid trick: the board yaw (frame from reckoning up and board Z, sub_82D2CDC0, INFERRED) counts; a valid trick: the skeleton-root yaw counts plus the banked degrees; switching banks the player's accumulated angle with fmadds(acc, 57.29578, banked); "both" mode is the start state | 82DA8BE0 | WRONG (player + board added every tick, fed a heading delta) |
| RotationTracker: new Z projected on the previous Y plane (two unguarded VMX normalisations), a step with negative cosine (> quarter turn per tick) ignored, wrapped to [-pi, pi] with 2pi, accumulated | 82DAC880 / 82DAC9D0 | MATCH since body-tricks (sign: AngleBetweenVectors 8296EC98, a right-handed yaw counts negative; research/BODY_TRICKS.md) |
| spin count = fctiwz((|deg| + 80) x 1/180), negated unless angle >= 0; points = (AirPlayerSpin(|(float)(n x 180)|) x in-air) x repeat | 82DA8BE0 | count MATCH; order WRONG |
| body flips: only while flipping during an announced GRAB, n = +-1 (held, not accumulated); points = ((in-air x repeat) x 300) x |n| | 82DA8EB8 | fed (Air 441 / latched Air 445 since body-tricks, research/BODY_TRICKS.md) |
| repeat scalar = CalcPointPenalty of the first trick announced in this air, set once | 82DA92B8 / 82DA93D8 | WRONG (re-set at every trick start) |
| tricks: grind-type ids ignored in the air; a new id with a valid convert-from link converts; an unannounced grab replaced by a grab keeps its start tick (tapped-grab chain, +0.2 s min time from the second step); otherwise end the current (announce + EndAirTrick) and start the new one | 82DA93D8 | conversions MISSING (table never filled); chain MATCH |
| grab hold: grab time += dt, score = fmadds(AirGrabTimeScore(time) x dt, rate, score) | 82DA93D8 | WRONG order |
| hippy-flip bonus on a flip, once: fmadds(HippyFlipBonusScale x base, point scalar, score) when the deck and hips ground probes straddle an object | 82DA93D8 / 82DAC780 | MISSING |
| gaps (hips ground ray): grass = surface & 0x7F == 10 (not when taking off over grass), stairs = (surface & 0xF80) == 0x400, drops = min(takeoff, current hips y) - hit > 3 / 6 m; distance = XZ VMX length from the gap start; gap score = sum of 4 curves | 82DA7A38 / 82DA7B50 / 82DA89A0 / 82DA88E8 | WRONG (deck ray, path length, grass id 9) |
| exit: end the trick; crossed context groups (accumulated minus takeoff minus landing); bonus = vehicle scale (assigned) then x ped, x skater (only when scored), x DMO; the five metrics x bonus banked as ids 129..133; entity rewards ((pts x in-air) x repeat) x bonus as id 237 in order 1,0,2,3; gap score as id 237 always (grass gaps not scored when landing on grass) | 82DA8550 | WRONG bonus loop and order |
| exit without scoring: close gaps unscored, cancel the trick, still set the reward pending | 82DA8550 | WRONG (returned early) |
| reward: 2-frame delay; the landing analysis seen while pending: result 0 = clean; result 1 with side speed > 0.5 and |anim scalar| > 0.5 = sketchy; factor = switch(1.0) assigned, x fakie, x grind 1.1 (grind collector current), x manual (ground and manual tracker in state), x sketchy 0.9, x clean 1.1 | 82DA3310 / 82DA31F8 | clean factor MISSING; sketchy from a state-name match |

### Ground (RECOVERED)
| rule | address | 29d6cc5 |
|---|---|---|
| order: powerslide, revert, grabs, manual (each sees the frame score so far); frames on ground += 1 | 82DAA4C0 | WRONG order |
| powerslide from anim bits 0x80000000 (id 0, priority) / 0x40000000 (id 1); switching side announces the old one only, the tracker keeps running; at the end bank max(tracker, scorable score) once; live = tracker only | 82DAA5E8 | WRONG (sum, sign of a float) |
| manual: no speed condition (ManualMinSpeed is not read); id 2 with bit 0x08000000 else 3 (bit 0x04000000), fixed on entry; reverting during a manual input counts toward a limit of 6 (reset outside a sequence); connector drop when manuals are not connectors, already in state, announced, trickCount > 0, frame score < 0.0001, not reverting, bit 24 clear; banks the tracker only (the manual's base never) | 82DAA8E0 | WRONG on all |
| tracker (manual / powerslide / ground grab / grind): eligible steps count past 0.005 m, manual measured along the board's velocity direction (dot), others by VMX length; time += dt; score = fmadds(fmadds(T(time), dt, max(D(new) - D(old), 0)), rate, score); exit banks the score into the sequence | 82DB0588 | WRONG (3D sqrt, no gate, unfused) |
| revert from anim bits 0x20000000 (id 4) / 0x10000000 (id 5, also when no side was seen); banks the scorable score only; RevertPoints is never read; ground exit does not bank a revert | 82DAAC10 | WRONG (+RevertPoints, side from a float) |
| ground grabs: only coffin (id 60); banks the tracker (clamped >= 0) | 82DAAEC8 | MISSING |
| worthy: frame score > 0, reverting, revert bits (in sequence), bit 24, an announced grab, a powerslide scorable, in sequence with < 3 wheels down (with manuals as connectors: not after 6 manual reverts; without: not once trickCount > 0, where < 8 frames on the ground keeps it instead of < 3), < 3 frames on the ground, pumping > 0.1, deck up y < 0.65 (wall ride) | 82DAB2A8 | partial |

### Grind, handplant, offboard (RECOVERED)
| rule | address | 29d6cc5 |
|---|---|---|
| grind id = the filtered grind's scorable; the animation's id wins when it is a grind-type trick with the collection byte +0x94 (grind grab) | 82DA9D68 | MISSING swap |
| a grind change ends the scorable (EndTrickGeneric only, base never banked) and the tracker keeps running; the grind exit banks the tracker (clamped >= 0) | 82DA9C88 / 82DA9B08 | WRONG (base banked, live base) |
| handplant: time points (HandplantTimeScore(frames in handplant / 60) x rate) x dt per frame; an unannounced change inherits the start tick; height = running max of max(hips drop, deck drop) -> height curve, live; exit banks the plant and id 253 with the height points | 82DABA10 / 82DAB7D0 / 82DAB6A8 | WRONG (single plant, one ray) |
| hippy jump (id 234): start scalar 0.2 unless the damped velocity across up > 4 m/s; continuing: n = physics landing half turns, points = AirPlayerSpin(|n x 180|) x 0.5, rises added through fmadds(scalar, change, score); hippy-flip bonus once; exit banks, cancel does not | 82DABE98 / 82DABFB0 / 82DABD48 | MISSING |

### A revert in a manual (2026-12-30; user: "reverting drops your points if your in a manual it should not do that")
- UpdateManual (82DAA910) and UpdateRevert (82DAACB4) both read State byte 70 (+0x46): a revert has ENDED. Byte 66 is "a revert goes on"; the scoring
  does not read it. Recording tu3-20261217-132309, the one revert in it: state 102 on ticks 3563 to 3587, byte 66 on 3563 to 3586, byte 70 on 3588 alone.
- So the limit of 6 is six reverts in one combo, and a revert has its name and its 10 points when it is over. One that ends in a bail or in the air has none,
  nor one whose deck touches the ground on the way (2468 bit 16: 82D8B168..B178 leaves for PhysicsGround without the store); there the combo goes on.
- The feed gave every tick of state 102. The limit was used up after 7 ticks, and with fewer than 3 wheels down no longer holding the combo it was banked
  as the revert ended. The nose / tail manual states contain the manual revert's (ground.xml, t_manual_revert.xml), so their Score bits go on through it.

## Inputs the viewer feeds (score_feed.hpp)

| input | TU3 source | viewer | label |
|---|---|---|---|
| filtered state | PhysOut_Filtered | graph skater FilteredState (82DE5BA0 port) | REF |
| physics state / category | State +0x10 / +0x0C | the state selector | REF |
| anim name + bits | AnimOutTrickData (PhysOut_Trick mCurrentAnimData, copied by Update5_ProcessOutput 82DB7974..7980 from the AnimOut packet of the PREVIOUS animation tick) | the PREVIOUS tick's motion score packet (ScoringTrick name + Score bits; score_feed.hpp AnimOutScoring, vari fix 2026-12-04); grab name with bit 25 (Skate 2 port's adapter rule); handplant name with bit 24 | REF / INFERRED / HOST |
| switch / fakie | animation +0x9D / +0x9B (82DB7A64..7AA4 copy AnimOut +0x2883 / +0x2884 of the previous animation tick) | the previous tick's packet riding_switch / riding_fakie | REF |
| grind scorable | Filtered +0x30 | publication Grinds 152 | REF |
| reverting | State +0x46: the state changer's byte 56 (ProcessOutput 82DB7110..7114), set where RevertGround leaves because RevertDir is gone (82D8B19C) | the state selector's `revert_exited_normally`: on for one tick, the first one after a revert. Until 2026-12-30 physics state 102, every tick of it: see "A revert in a manual" | REF |
| runout request, retrieving board | State +0x4E, OffBoard +0x143 | publication State 78, OffBoard 323 | REF |
| landing analysis | animation +167 / +96 / +84 / +92 | CalcLandingQuality port of this tick (reset each tick: TU3 ProcessOutput 82DE53F0 memcpy-resets every PhysOut component before the conditioners run, so "just analysed" lives one tick) | REF |
| deck position, board velocity direction | SkateboardReckoning +0x90 / +0xA0 | deck body position, normalised deck velocity | HOST |
| damped COM velocity, system up | SystemReckoning +0x00 / +0x60 | CentreOfMassFilter 82DE56B0 port (graph_skater out.damped_com_velocity; before 2026-12-10 the raw skeleton COM velocity), reckoning up | REF / REF |
| skeleton-root matrix | Skeleton +0x170 | the system reckoning frame | HOST |
| board matrix | SkateboardReckoning +0 | deck body basis | HOST |
| ground / grind normal | Ground +0x50 / Grinds +0x20 | wheel normal / reckoning up | HOST |
| pumping acceleration | Ground +0x10C | Pumping output | REF |
| locked trajectory | Air +452 | false (the viewer never sets it while riding; README "Air 452") | REF |
| flipping / front flip | Air +0x1B9 / +0x1BD | Air 441 / Air 445 = the side BeginBodyFlip 82D8EAB0 latched (air_state.flip_side; this tick's FrontFlip attribute until body-tricks) | REF |
| below-hips / below-deck probes | Ground +0x90..+0x140 | collision ray straight down from the hips part 23 (or 0.9 m above the deck) and the deck; raw triangle surface word | HOST |
| landing half turns | Ground +0x138 | not published (hippy-jump spin points stay 0) | MISSING |
| context entities | GlobalMetrics context groups (unique ids, hips/deck over-under tests) | living-world group bits under the deck | HOST |
| external input | ExternalInput +0x74.. / +0xAE4 | no challenge: all trick types enabled, multiplier active (RECOVERED, below), manuals ARE connectors, skaters not scored | INFERRED defaults |

manuals_are_connectors (ExternalInput +0xAE4 bit 30) comes from the per-player row byte +116 (`dword_83067068 + 168 *
player + 116`), written by Lua `ChallengeManager.SetManualsAreConnectors` (828443F8) and the sequence-connector spot
volumes (AdjustManualConnector 8256CB60). The Skate 2 port's PlayersData.Reset (Skate 2 0x82561E68) sets it TRUE; the TU3
reset writer was not found by a byte scan for `li rS,1 / stb rS,0x74`, so the default is INFERRED from Skate 2. It decides
whether a manual keeps a combo alive: false ends the combo 8 ground frames after an air landing (IsActivitySequenceWorthy
82DAB2A8) and gives the manual no points while that combo is open (UpdateManual 82DAA8E0). Until 2026-11-05 the port
defaulted it to false, which is the "scoring drops when I manual" report.

RECOVERED 2026-12-04 (IDA on tu3-mapped.bin; user: "in maps like library exit its a 1 trick thing", "find what makes this
different from maloof edge as there you can hold a manual"). The writers of the row byte +0x74 (a byte-store scan near the
player table 0x83067060): the Lua native 828443F8 (stb of its bool argument); the player-row resets 82621DD0 / 82621F60 /
82622500 / 826226B0 and 82519538 (1); a save / restore at 825FAFF0; the challenge activity's start 8256C840 and end
8256CAB0; the street contests' connector volumes AdjustManualConnector 8256CB60 (a per-player count: the first volume entered
sets 1, the last one left sets 0). 8256C840 looks up the Bool Hash_0661A17AA0E5C774 (no name string in the data) in the
activity's data; when the record sets it, every player's row takes it, else nothing changes; 8256CAB0 sets every row back
to 1. The records (challenge_lab --all-fields / --manuals): set false in the global data of the base game's plain Spot
Battles (univ_01..05, dwtn_01..04 and 06, indu_01..05, Library Exit = ots_univ_04_ol) and of the career's Own the Spot
(ots_univ_04, ots_dwtn_02 ...); set true for every 1-Up and Aletown Alley (ots_dwtn_05_ol, ten sequences); not set for the
Session Spots, every DLC spot (Maloof Edge ots_mmcn_01_ol ...), S.K.A.T.E. and Hall of Meat. So at Library Exit a landed
trick banks 8 frames after its landing even into a nose manual and the turn ends with it; at Maloof Edge the manual keeps
the combo. Skate 3 Community Edition applies it (missions ChallengeDatabase::manuals_are_connectors, set by its Party Play
host, online round host and the career's ChallengeBridge at the challenge's start, back to true at its end; ctests
manuals_rule_*). skate 3 cpp applies it too (challenge_bridge.hpp, checked 2026-12-22).

RECOVERED 2026-12-25 (story audit): where that Bool (`SetManualAndWalkAsConnector`) is false, the manual connects inside the volumes of the challenge's
local data `ManualWalkConnectInSpotVolumes` all the same (cSequenceConnectorManager::RunMainActivity 8256C918, AddSpotVolumes 8256C738, then
AdjustManualConnector 8256CB60 as the skater enters and leaves). They are the Own the Spots and Spot Battles of Industrial (01 .. 05), ots_dwtn_01_ol,
film_dwtn_03 and otl_indu_02_tag_02; not a contest's (types 8 and 15), whose graph switches it with its own spot volumes. Port: the career's
`ChallengeBridge::manuals_connect`. Open: Party Play (party_play_host.hpp) has the Bool without the volumes.

Whether the multiplier counts (ExternalInput +0xAE4 bit 26; IsScoringMultiplierActive 82761548, one answer for every skater, written by 8275F1E8).
RECOVERED 2026-12-25 (story audit; Wispp's engine reads the same): yes with no challenge running. In a demo or a contest (types 2, 8, 15) the current
round's `CumulativeScoring` (DD21D0F4E716D82F; before the first `SequenceConnector.SetContestRound`: no). In every other challenge its local data's Bool
CB837EEF50958FBB, inherited: true from `main`; false for own_the_spots, own_the_spots_battles, photos, 1ups, dominations and s_k_a_t_e, and in every
pack's own families of these names (true again for photo_dwmc_02). Without it every sequence counts x1 and nothing goes into the line, so a target of an
Own the Spot, a photo or a 1-Up, or a best-trick round, is met by the tricks alone. Port: the career's `ChallengeBridge::multiplier_active`, for the
player (main.cpp) and a contest's riders (contest_ai.hpp); before that it always counted. Open: Party Play's Spot Battles, 1-Ups, S.K.A.T.E. games and
dominations still count with it.

### What the challenge scripts read of a sequence (RECOVERED, 2026-12-22)

| script value | TU3 | before |
|---|---|---|
| Trick.GetCompletedSequenceScore, `SequenceScore` | 8283DC98 = PhysOut +108: the low word of fctidz(multiplier x scaled points), EndSequence 82DA6538: an INTEGER, the sequence with its multiplier (not the line, not the session); 0 after a bail | a fraction |
| Trick.GetNumTrickType | 8283C938 = u8 PhysOut[5750 + type]: the ended sequence's tricks by type (82DA65E8) | guessed from group names, any air counted as a flip / grab |
| Trick.GetCompletedSequenceGrindDistance | 8283D440 = PhysOut +220: the metres of all its grinds (82DA9B7C) | the host's own sum |
| cMsgSequenceComplete (82DF0F7C) | sent for EVERY ended sequence (+14626): `Wipedout` = byte +14627 is 0, a bail / runout (82DA44F8); `UsedSessionMarker` = collector state 5; TotalTrickCount = all tricks that ended (not the one a bail cuts off), StoredTrickCount = the last four | only for a landed one, so a bailed attempt never counted in a spot battle |

OPEN: `UsedSessionMarker` is never true in the port. Its teleport resets scoring (INFERRED) before the sequence can end, so nothing is
sent. TU3 resets when bit 0x02000000 of the input word +2788 is set (82DA3418); what sets that bit was not found.

### HUD clean / sketchy (TricksBackEnd, RECOVERED)

GetGeneralInfo 825C2D90 returns [2] = TricksBackEnd +152 (sketchy) and [3] = +153 (clean). sub_82773C00 copies the finished
air's landing flags (Scoring2 +9853 / +9854) into them when the air finished (+14642) with just_landed (+9852);
PhysOutModule_Hud::Update 82775328 clears both only when a trick begins (TricksBegun count > 0). Banking or bailing the
combo does not clear them. The viewer HUD used to clear them on the same tick the combo banked, so CLEAN never stayed up;
it now follows the TU3 rule (score_feed.hpp; the module's air_rewarded event carries just_landed in `tap`).

## Skate 2 Rust port comparison (2026-11-05)

The user reported that the Skate 2 port's Skate 3 scoring is very close to retail. Compared rule by rule:
- Adopted: manuals-as-connectors defaults to TRUE (its PlayersData.Reset); see the external input note above.
- Already the same here: the requested-teleport flag (State +0x45), the runout request (State +0x4E), the trick name and
  grab bit 25 / handplant bit 24 adapter mapping, the collector hand-over, the multiplier tiers and the 2-tick air reward.
- Not adopted, TU3 differs: it latches the landing analysis until the next landing (TU3 ProcessOutput 82DE53F0 resets it
  every tick); its `manual_holds_line` option is a PC-side policy with no TU3 counterpart (TU3 holds the line on the
  ground only through MaxSecondsGroundSequenceMaintainsLine and the 300-frame counter).

## Changes outside the scoring files

- `tools/deck_viewer/graph_skater.{hpp,cpp}`: TickOutput carries the decoded grab / handplant names, this tick's
  CalcLandingQuality result and the skeleton COM velocity (additive fields only; no physics change).
- `tools/deck_viewer/main.cpp`: the scoring load (db.big + TU3 image) and the scoring frame (deck basis, Grinds 152,
  State 78, OffBoard 323, the two ground rays). Also a fix for a 29d6cc5 merge slip: the exit summary dereferenced a null
  `wheel_skid_audio` whenever that bank is unavailable (access violation at exit, found while running the scripts).
- Not fixed (outside this task): the shared `private/missions/University.s3mission` is S3MIS009 in the pre-29d6cc5 layout,
  which 29d6cc5's reader parses differently ("Mission count limit exceeded"); the runs and the launcher disable missions.
  Re-exporting it with this branch's `tools/mission_data/prepare_district.py` would fix it, but changes the shared private
  data the other builds read.

## Not ported / open

- Hall of Meat (WipeoutScorer 0x82DACEB0..0x82DAF890, bail points in HoM sessions): not ported; trick scores do not use it.
- Score thresholds (UpdateScoreThreshold 82DAC710) are per tick in TU3 (the PhysOut is reset from a default copy every
  tick, research/TRICKDISPLAY2_HUD.md section 8). The manual / powerslide ones are fed every ground tick (live distance);
  the air, grind, handplant and sequence ones are still fed on the tick the metric finishes (presentation only, no points).
- AngleBetweenVectors (the RotationTracker's signed angle) is host `atan2` with TU3's sign (8296EC98, research/BODY_TRICKS.md); sub_82D2CDC0's frame is the Skate 2 port's
  reading. Spin counts are quantised to 180 degrees, so this matters only at a count boundary.
- VMX estimate policy (vrsqrtefp / vmsum3fp): the repo's ReXGlue candidate, not console-verified.
- Ground / offboard decrement fractions when not scoring (the vtable slots' second branch was cut in the dump): 1.0 and
  +1528 / +1524, as the Skate 2 port; unverified in TU3 asm.
- Context entities use group presence, not TU3's per-entity unique-id sets; static objects and the DMO ring are absent.
- Inputs labelled HOST above come from the physics port (owned by the skate3-phys branch). Points equal TU3's when those
  inputs equal TU3's; a physics difference (e.g. a different air time or spin) changes the score through them.
- The challenge layer (enable masks, manuals-as-connectors spot volumes, pattern matchers, score-over-skaters) is not
  driven by missions yet; the defaults are the no-challenge values.

## Tests and runs

- `skate3_scoring_tests` (CTest `scoring_rules`): graph evaluator semantics and fused interpolation, Teleport-until-grounded,
  one flip banked once, clean / sketchy factors, tap scalar, repetition, conversion, multiplier read-before-stoke, bail,
  manual with no speed gate (tracker only), coffin-only ground grabs, grab hold points, spin quantisation with the board
  as the source, frame-rate independence.
- `skate3_scoring_retail_tests` (CTest `scoring_retail_vault`, needs db.big and `private/menu/tu3-mapped.bin`): vault values
  at their offsets, gScorableInfo, and hand-derived TU3 results: clean kickflip 110; the same kickflip again 50 x 1.1 = 55
  banked at x1.5 = 82.5 (line 192.5); stationary takeoff 22; sketchy 90; neutral 100; 360 board spin 396; three 720 spins
  792 at x1, 1584 at x2, 2376 at x3 (line 4752, line meter capped at 400); bail banks 0 and the line (110) goes to the
  session; a 1 m/s manual scores 26.1942 by the 82DB0588 formula; an air into a grind pays x1.1; a clean kickflip landed
  into a tailmanual stays one combo (142.17 = 110 air + 32.17 manual) with manuals as connectors, and banks 110 alone
  without them.
- Scripted viewer runs: see the "Viewer runs" section below.

## Viewer runs (2026-11-05)

`build-skate3-scoring` Release, `skate3_deck_viewer.exe private\board-v4.s3deck <University.skate> --physical-skater
--physics-mode easy --game-data <data\big> --anim-assets <assets> --profile-dir <scratch copy> --career-progress-save <scratch>
--mission-bundle private/none.s3mission --hidden --advance-ticks 60 --script-input tools\deck_viewer\scripts\<script>.txt
--score-trace <tsv> --frames 1`. All ten exit 0. Banked combos (`SCORE` lines; every run starts with a 0-point spawn drop):

| script | combos | reading |
|---|---|---|
| trick_tour (stationary) | 22, 22, 22, 44, 49, 55 (x1.5, line 55, expired into the session), 2, 22, 6 | stationary x0.2, clean x1.1: kickflip-class base 100 -> 22, hardflip 225 -> 49.5, 360 flip 250 -> 55 |
| ride_ollie_kickflip | 11, 110 (x1.5 starts a line of 110) | ollie 10 x 1.1; kickflip 100 x 1.1 |
| push_ollie_kickflip_tre180 | 11, 100 | the kickflip lands without the clean result |
| revert_after_180 | 190, then 15 at x1.5 (line 205) | ollie 10 + 180 spin 180; the revert's own 10 banked at x1.5 |
| spin180_22 | 171 | (10 + 180) x 0.9 sketchy |
| manual_roll | 29 | manual tracker only (0.1 s at 250/s + distance) |
| powerslide | 40 | max(tracker, scorable base 40) |
| hippy_jump | 60, 60 | hippy jump id 234 |
| grind_ledge | 11 | the ledge is not reached in this build (known, physics) |
| handplant | 0 | this build grinds instead: a 12-tick fs_50_50 is a tap (20 x 0.3), its tracker never became eligible and a grind's base is never banked |

The per-tick traces (`--score-trace`) show the collector hand-over TU3 does (a flip scores once the Air collector
owns it, ends when the animation's id clears in the air, pays after the 2-tick landing delay).

## Stationary take-off: the damped COM velocity (2026-12-10, ported from the Community Edition)

User (on the Community Edition): "theres a bug with points calculations ... the issue is with low speed where normally a person would
get full points, however in ours there not", then "Yes fix in cpp too". The CE fix (CE main 9c75fbba) with the same code here.

- The rule (AirCollector::Enter 82DA8078, listing): the in-air scalar x AirFromStationaryBonusScale (0.2) when
  AirLaunchMinGroundSpeedForNonStationary (4 m/s)^2 > |v - up (v.up / up.up)|^2, v = `[[this+4]+36]` +0 (SystemReckoning
  mDampedCentreOfMassVelocity), up = +96; the flag is stored at this+2390, the scalar at this+2380. The hippy-jump scalar 82DABE98 uses
  the same velocity and threshold.
- SystemReckoning +0 is written by CentreOfMassFilter 82DE56B0: damped = 0.75 damped + 0.25 (SystemReckoning +16, the raw COM
  velocity), every physics tick (Skate 1's PhysOutConditioner_Physics::Update is the same). score_feed now feeds that filter's output
  (graph_skater `out.damped_com_velocity`); before, it gave scoring the raw skeleton COM velocity, ~0.5 m/s lower at the pop, so
  take-offs at about 4-4.5 m/s scored a fifth.
- Checked on the CE (same scoring and graph code): a user's demo replayed bit-exact had 38 of 264 take-offs no longer cut (16 of its 37
  tre flip airs), 8 newly cut; the real game (recomp + trace mod, the AirCollector's +2390 watched) stored "not stationary" for 6
  kickflips at a raw 3.64-3.74 / damped ~4.0-4.1 m/s (the old port: x0.2) and "stationary" at a damped ~3.3-3.6 (the port too).
- `SKATE3_SCORE_RAW_COM=1` brings the old feed back (A/B); a `SCORE takeoff` log line gives both speeds at each take-off. Test:
  score_feed_tests "stationary take-off".
