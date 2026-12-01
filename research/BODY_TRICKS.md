# Body spins and body flips on the trick display (branch body-tricks, 2026-11-13)

User reports (2026-11-13): "body rotations dont count" and "body flips dont show up". Easy physics mode, University.

## What was missing

Baseline runs of main 6f246a0 (hidden, scored, `--score-trace`):

| run | points | trick display |
|---|---|---|
| `air_body_spin` (ollie, left stick held through the air) | the spin scores: combo 370 = ollie 10 + AirPlayerSpin(360) | only "Ollie"; no spin count, no spin entry |
| `dropbf_1` (9 m drop, BS grab + BackFlip flick) | the flip scores: +60 = AirPointsPerFlip 300 x stationary 0.2, banked 159 | only "BS Grab"; no "Backflip" |

So the scoring module counted both (its UpdateSpinMetric / UpdateFlipMetric port was already there), but the name on
the HUD never showed them: the viewer named a trick with its bare collection name when it began, and nothing told the
display about spins or flips. One shared cause: TU3's trick-name display was never ported (research/skate3_phys/
D_anim_scoring.md S12 had listed it as "not ported"). Two smaller defects sat in its inputs: the spin tracker's sign, and
the front-flip side (a front flip counted as a back flip).

## TU3 code (RECOVERED from the IDA copy sk83_tu3-bodytricks.i64, asm checked)

### The feed: PhysOutModule_Hud::Update 82775328

Runs every tick after the scoring module filled PhysOut_Scoring2 (Scoring2 is copied from its default every tick,
sub_82DE53F0, so these fields hold only what this tick's fills wrote). TricksBackEnd = dword_83067070.

- TricksBackEnd +40 = animation +0x9D (switch) ? 1 : 0, +44 = animation +0x9B (82775818..44).
- Sequence begun (Scoring2 +0x3924, Sequence::FillPhysOut 82DA4AA8 = sequence flags bit 29) -> module +0xD5 = 0.
- Trick index: TricksBegun (Scoring2 +0xE0 = ScoreHolder +0x38, pushed by AttemptToAnnounceTrickBeginning 82DA5DE0)
  element 0 -> TricksBackEnd +20 = its id (valid byte +0x84), +241 = 0; else TricksCancelled (+0xD80 = holder +0xCD8,
  AnnounceTrickCancelled 82DA60F0) -> +20 = its id, +241 = 1. Then TricksBackEnd vtable +0x34 = 825012E8:
  TrickDisplayManager status = 1 (Start).
- Wipeout from a sequence (Scoring2 +0x3930, written by ManageCurrentCollector 82DA4090 = entering the wipeout
  collector while the old collector is sequence worthy): vtable +0x3C(2) = 825013A0 -> status 3 when +20 is a valid
  trick; the trick / spin / flip feed below is skipped that tick.
- Air collector filled (+0x392C, AirCollector::FillPhysOut 82DA9A18) or hippy jump active (+0x393C, UpdateHippyJumps
  82DAC170): spins = hippy ? Scoring2 +0xD4 (landing half turns, 82DAC088) : +0x3018; flips = hippy ? 0 : +0x301C.
  +0x3018 / +0x301C are AirPeriodData's copies (FillAirPeriodData 82DA8360) of AirCollector +0x928 (the 180 count,
  UpdateSpinMetric 82DA8E48) and +0x92C (body flips, UpdateFlipMetric 82DA8F74).
  The sequence's first nonzero spin count (module +0xD5 clear) opens an entry of its own: +0xD5 = 1, +20 = -1, Start.
  TricksBackEnd +52 = spins, +56 = flips (vtable +0x4C on a flip change is an empty stub).
- sub_827743A0: a completed sequence (+0x3922) not ended by a bail (+0x3930, +0x3926) -> vtable +0x5C = 825019B8:
  TrickDisplayManager status 0, spins = flips = 0.
- Taps (ended list +0x408) and conversions (+0x730 / +0xA58) are not read by this feed (sub_82774080 reads the ended list
  for statistics only).

### TrickDisplayManager::Update 825E4F40 (FrontEndManager, every game tick)

- Start: index = TricksBackEnd +20; a new entry unless it equals the last index or +241 is set; refresh; status Active;
  last = index; when the index is valid, allow-cab (+0xBA) = TricksBackEnd +44 && !+0x14. A last index of 999 (after
  status None) first zeroes TricksBackEnd +48 / +52 / +56. The Start tick does NOT copy the spin / flip counts.
- Active: copy +52 / +56 into +0xC / +0x10, refresh when either changed. Landed -> None. None -> last = 999.
- sub_825E4D68: +0xBB = the actor's vtable +128 == 0, the same test as Lua `GetIfSkaterIsRegularStance` 8284B910 (regular
  stance); +0x14 = TricksBackEnd +40; +0x9E = +44.
- Refresh -> RefreshTrickDisplay; eASCall 1 (`_global.TrickDisplay.RefreshTrickName`, a new slot) when new, else 2
  (`RefreshTrickNameOnly` = the movie's CurrentTrickModified, the newest slot renamed); eASCall table 8302C608.

### RefreshTrickDisplay 825E51A0 (gate +0xB9 = in game, FrontEndManager::StartInGame 825D9C9C)

- No trick (index -1): no spins -> ID_TRICK_AIR ("Air"). Spins: allow-cab -> |n| 1 Half-Cab / >= 2 Cab, FS when n > 0;
  otherwise by switch (+0x14), regular (+0xBB) and sign: not switch: n < 0 -> regular ? FS : BS, n >= 0 -> regular ? BS : FS;
  switch: the reverse.
- A trick: the TrickName_HAL label; types that take a spin number: grab (not coffin 60), air 1, flip 2, fingerflip 3,
  nocomply 7, hippyjump 10, boneless 12, footplant 13. Superman (252) with a body flip -> "Miracle Whip" (no flip label).
- A nollie trick (gScorableInfo type 1 / 2, name starting 'n', IsNollieTrick 82DA4EE8) with a fakie variant, riding switch
  xor fakie: the variant's name, the stance bytes swapped (+0xA9 special). A spin-taking trick started fakie: " " +
  Half-Cab / Cab label.
- "#%s %d " with |n| x 180 when spinning and the trick takes a spin (a Half-Cab shows no number), else "#%s "; then
  ID_TRICK_AIR_METRICS_BACKFLIP (flips < 0) or _FRONTFLIP (> 0). English: "FS 180 ", "BS Grab 360 Backflip",
  "FS Half-Cab ", "BS Cab 360 ", "Miracle Whip ".

### Spin sign (the second defect)

RotationTracker::CalculateRotation 82DAC9D0 (yaw) calls Math::AngleBetweenVectors 8296EC98 with (new Z projected on the
last Y plane, last Z, last Y). That returns acos(v0.v1) when dot(cross(v0, v1), axis) >= 0, else 2pi (821647F0) - acos,
which Update 82DAC880 wraps to -acos. A positive right-handed yaw about Y is therefore a NEGATIVE count. The port
computed atan2(dot(cross(lastZ, new), lastY), cos): the opposite sign. Points use |n| and were unaffected; the FS / BS
choice above depends on it.

### Front flip side (the third defect)

UpdateFlipMetric 82DA8EB8 sets the flip count every flipping tick (Air +0x1B9) while an announced grab is current:
+1 when Air +0x1BD is set, else -1. Update5_ProcessOutput 82DB70C0..D0 publishes Air +0x1B9 / +0x1BD from reckoning
+0x63C / +0x63D, which BeginBodyFlip 82D8EAB0 latches when the flip starts (+0x63D = its side argument), and
PhysState_KnownAir::CalculateBodyFlipSpeed 82D36038 passes Processed2468 bit 7 (the FrontFlip attribute) as that side.
The viewer fed +0x1BD from this tick's FrontFlip attribute instead; the attribute is only up around the flick, long
before the grab is announced, so every front flip counted -1 ("Backflip"). It now reads the side the port's KnownAir
already latches (`air_state.flip_side` -> `TickOutput::body_flip_side`).

## The port (this branch)

- `src/scoring.cpp`: the tracker sign (8296EC98); `ScoreState::hud` carries the Scoring2 fields above every tick;
  `EventType::trick_cancelled` from AnnounceTrickCancelled.
- `tools/deck_viewer/graph_skater.{hpp,cpp}`: `TickOutput::body_flip_side` (Air 445); `score_feed.hpp` feeds
  `front_flipping` from it.
- `tools/deck_viewer/trick_display_manager.hpp` (new): the PhysOutModule_Hud feed and TrickDisplayManager Update /
  RefreshTrickDisplay. `score_feed.hpp` uses it for the HUD name (and logs `SCORE trick name new|renamed "..."`);
  `--score-trace` gained spin_deg / spin180 / flips / flipping / name columns.
- HOST, kept from the earlier glue (not TU3): a tap's end opens an entry and a conversion renames the current one.
- Not ported: the stance display path (UpdateStance, its 140-tick counter; the viewer keeps its own stance flags), the bail
  path (TricksBackEnd +184 -> RestartFromBail, CloseTrickDisplay), the trick statistics.
- INFERRED (TU3 quirk, ported as read): the TricksBackEnd keeps the last air's spin / flip counts on the ground until the
  next air writes them or the sequence completes (825019B8), so a body flip landed into a manual within the same combo
  names the manual "Manual Backflip" (a manual takes no spin number). No other +52 / +56 writer was found in
  PhysOutModule_Hud's helpers (82773548, 82773788, 82773C00, 82774080, 827743A0); the whole image was not searched.
- INFERRED: +0xBB fed from the animation packet's regular_stance (animation +0x9E), TU3 reads the actor; the base label
  comes from tricks.csv (the same localized TrickName_HAL) or the db label; TU3 constructs TrickScoringSettings from the
  begun element's index, the port from its collection name.

## Runs (2026-11-13)

Hidden, muted, `--no-controller`, University, Easy, scratch profile, `--score-trace`; the same scripts on a 6f246a0 build
(baseline) and on 96ea6e0. Scripts: tools/deck_viewer/scripts/*.txt and trick_matrix/bf_cases.txt (`dropbf_1`, `dropff_1`,
`bank_backflip_pop`; the drops with `--advance-ticks 0`). The player profile skater is goofy (log `CAS_RECORD ... stance
goofy`).

| case | combos (both builds) | names on 96ea6e0 (`SCORE trick name` log lines) |
|---|---|---|
| air_body_spin (stick right through the air) | 370 | Ollie, Air -> FS 180 -> FS 360 |
| air_spin_left (stick left) | 370 | Ollie, Air -> BS 180 -> BS 360 |
| spin180_22 | 171 | Ollie, Air -> FS 180 |
| revert_after_180 | 190, 15 | Ollie, Air -> FS 180; FS Revert |
| dropbf_1 (BS grab + BackFlip flick, 9 m drop) | 159 | BS Grab -> BS Grab Backflip |
| dropff_1 (BS grab + FrontFlip flick) | 159 | BS Grab -> BS Grab Frontflip (before: counted -1, so a Backflip) |
| bank_backflip_pop | 103 | BS Grab (the ~35-tick air never starts a body flip: Air 441 stays 0, physics) |
| ride_ollie_kickflip | 11, 110 | Ollie; Kickflip |
| push_ollie_kickflip_tre180 | 11, 100, 645 | Ollie; Kickflip; 360 Flip, Air -> FS 180 |

On the baseline every case showed only the begun trick's bare name. Every `--score-trace` column the baseline has
(physical state, collector, animation, scores, multiplier, line, landing analysis, motion state) is identical tick for
tick between the two builds in all nine cases; only the events column (the new trick_cancelled event) and the new
spin / flip / name columns differ. The "Air" entry lasts one tick: TU3's Start tick names the entry with the previous
count, the next Active tick renames it.

Tests: ctest `trick_display_name` (the composer on synthetic ticks: spin entry, FS / BS by stance and sign, flips,
Miracle Whip, Half-Cab / Cab, nollie variant, sequence end, bail); `scoring_rules` (sign, the HUD feed fields, the cancel
event and the wipeout flag).
