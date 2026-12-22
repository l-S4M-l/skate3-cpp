# No comply pop vs speed (branch `nocomply-speed`, 2026-11-08)

User report: "nocomplys dont account speed, they are always the lowest" (and: "we go above top speed with speed glitches,
test right on the edge of whats allowed, you should easily be able to get a flip around with that"). Labels: RECOVERED
(read in the TU3 listing / IDA copy `research/private/tu3/symbols/sk83_tu3-nocomply.i64`, dumps `nocomply3..5/`),
INFERRED, HOST. The base-XEX / TU3 identity warning is unchanged (see HANDOFF).

## What a no comply is in TU3

- RECOVERED (TU3 recording `Skate3Recomp-Windows/Mods/TU3Trace/recordings/tu3-20261031-182128`, 5 events, rows 5482,
  7975, 12603, 18778, 28881): push (A tapped for 5-7 ticks), then a right-stick ollie flick (down, then up ~20 ticks after
  the tap); no trigger until the air. MotionGraph data: `Push.PushStart.Right/Left` transition to
  `Trick.PushTrick.NoComply.FootPlant` on `HasGestureIntent group="Square"` (MotionGraph_OnBoard tree lines 15817 /
  15845), so PlantingFoot (B_NOCOMPLY_L_G, absent from the banks) is skipped. FootPlant / Lift / LeftGround play
  B_NOCOMPLY_L_F / L / A, PHASE trees of SLOW (0 m/s) / MED (6) / FAST (12) clips keyed by HSTR_VEL_B. The LT/RT + push
  tricks (FS/BS Boneless, FS/BS FastPlant, scoring class `boneless`) use the same physics.
- Our port already reaches it: the same input gives NoComply.FootPlant -> Lift -> LeftGround, GroundAnimation 103 ->
  Boneless 602 -> KnownAir 201, FootJump 6 ticks after the 602 entry (TU3: 6-7), and a deck pitch within 0.3 deg of
  TU3's at 14 m/s (ours 2.1 8.4 17.7 27.9 36.0 41.2 42.4, TU3 row 12594.. 2.0 8.1 17.4 27.7 35.9 41.1 42.3).

## The launch (RECOVERED)

- `PhysState_Boneless::Update` 82D4C9B8 -> `DoJump` 82D4CB18 when Processed2480 bit 13 (FootJump) -> `CalcBonelessJump`
  82D4CC18. Collection: ctor 82D4C810 binds class 0xCCB95A83C78B4FF9, collection 0xD7EDBD362D7D2152 (= "default").
  Curves (Evaluate 82481E10, x = data+16, y = data+48): 0xF01E707D at Processed544.y (sp+100), 0x0BCB1850 at
  |Processed704 - 544 (704 . 544)| (sp+112), 0xA38A36D6 at the same speed (x speed), 0x8C223F9C at 544.y (blend). Then
  velocity = blend(b, a), the |v| - |608| > 10 reset, the 1.92 m/s forward floor along Processed224. Our
  `plants.hpp` boneless_launch is the same function.
- Stock data: the speed curve 0x0BCB1850 is flat 1.0, curve 0 tops out at 3.0 m/s (up.y >= 0.85). So the vertical
  launch is 3.0 m/s along Processed544 at any speed; the speed only enters through the ground-plane part
  (curve 2 x speed, 0.78 x speed above 8 m/s), which tips upward when Processed544 is tilted back.
- Processed704 (82DB53D0..5508): Processed2468 bit 21 (PrepareJump) copies the ground velocity (+416), otherwise slope
  gravity is integrated. Ours matches (main.cpp prepared_jump).
- Processed544 <- Reckoning96 = the ground reckoning's up. Its target blends toward the deck's up by
  `physics_reckoning` DeckAngleUsageVsSpeed(|speed|) while >= 2 wheels touch (stock: 0 below 3 m/s, 0.18 at 6, 0.30
  at 7.8, 0.42 at 9.7, 0.55 at 12+). During a no comply the deck pivots nose-up on its tail, so at speed the up tilts
  back and the launch rises: this is TU3's speed scaling.

## Cause (INFERRED from the TU3 order + traces; the arithmetic is unchanged)

TU3 runs the ground reckoning inside the physics state's Update, before the physics step, on the previous tick's
PhysOut (Processed2556 / 464 / the deck frame). The viewer runs it in the graph tick after the step on this tick's
contacts, so its update on tick t is TU3's update on tick t+1 but gated by the state of tick t. At the 103 -> 602 (or
601) boundary that is one update TU3 never runs (its tick T is already Boneless, whose Update calls no reckoning). The
tail has just left the ground, so that update pulls the up back toward the ground normal: at 14 m/s the tilt fell from
9.2 to 6.7 deg right before 602 froze the frames. Evidence: the wheel-contact loss sits at the same PhysOut in both
(TU3 2472 bit 27 rows 12595..12598 = PhysOut +0..+3, ours count 2 on ticks 243..246); ours then ran 3 no-contact
updates before 602, TU3 2. Not the cause (checked): the recent merges (Wispp's deck force point: edge launch 4.0998 vs
4.1017 m/s with `--host-deck-force-offset`; pulldowns only touch 82D93618; the comp-trick fix only the landing heading),
the clip variant choice (the key comes from FootPlant's SetPushCoefs and ramps with the push time like TU3's), the
push clip phase (push-phase session: matches TU3), the animated board (matches TU3's skel_board_zy within ~0.5 tick).

## Fix

`tools/deck_viewer/graph_skater.cpp`: each ground-reckoning tick snapshots the reckoning (GroundOrientation, frames,
body spin) before its update; on the first FootPlant 601 / Boneless 602 tick (no plant reckoning) after a ground,
takeoff, slide or revert tick the snapshot is restored, so 601 / 602 hold TU3's frames. `--host-reckoning-order`
keeps the old behaviour (A/B). WipeoutGround 300 also holds frames and has the same one-update offset; not changed
here (no wipeout report; follow-up).

The same offset at ground / slide / revert -> GroundAnimation 103 (2026-12-19, branch `truck-drive-lag`): the viewer's last
ground update sets the heading to the deck it has just stepped, but in TU3 that update belongs to the first 103 tick, which keeps
the heading. Measured on Driifty's revert into a dark catch (Skate School, online speed): the animated board's local frame
(Skeleton +0x3170 vs drive frame 0) and the heading alignment were identical, but the world hook target (Processed +0x20) was
5.66 deg off on every 103 tick: TU3's frozen root is the deck heading a tick older. `GraphSkater::undo_takeoff_heading_step`
puts the heading back (frames re-derived) at the selection of 103 (main.cpp's take-off root redo) and again, idempotently, on the
graph's first take-off tick (NPC leaders), before the snapshot a following 601 / 602 restores. After it the targets agree within
0.33 deg. `--host-reckoning-order` keeps the old step too.

## Verification (hidden, University, Easy, `--advance-ticks 60`, scratch profile; before = `--host-reckoning-order`)

Push tap + ollie flick with TU3's timing (`research/nocomply/pnc_*21.txt`, `nc_fast.txt` = LT + A; the HOST `boost`
script command stands in for a speed glitch; `table.py <runs dir>` builds the table from `v_<script>_{before,after}.log`
runs with `--pos-trace 1 --plants-trace`, `tu3_com.py` the TU3 column from the recording):

| speed m/s | launch vy before | after | up tilt before / after | COM apex before / after | air ticks before / after | TU3 (same metric) |
|---|---|---|---|---|---|---|
| 2.6 | 3.010 | 3.011 | 0.2 / 0.2 deg | 0.393 / 0.393 m | 38 / 38 | - |
| 4.8 | 3.036 | 3.040 | 0.5 / 0.5 | 0.395 / 0.396 | 38 / 38 | - |
| 7.8 | 3.250 | 3.334 | 2.3 / 3.1 | 0.420 / 0.446 | 41 / 42 | 7.45 m/s downhill: 2.3 |
| 9.5 | 3.477 | 3.651 | 3.7 / 5.1 | 0.479 / 0.537 | 36 / 40 (grind) | 9.66: ~3.66, apex 0.72, 50 |
| 14.0 | 4.234 | 4.673 | 6.7 / 9.2 | 0.747 / 0.945 | 54 / 60 | 13.77: ~4.6-5.0, apex 1.11, 62 |
| LT+A boneless 7.8 | 3.148 | 3.194 | 1.4 / 1.8 | 0.434 / 0.449 | 40 / 41 | - |

TU3 launch speeds are from its physical COM (finite differences of `pcom`, rows after the 602 exit), which moves
against the trajectory, so they carry about +-0.4 m/s; the air time (trajectory) is the cleaner check: 60 vs 62 ticks
at 14 m/s. Open: TU3's physical COM keeps rising for a few ticks after launch (its apex 1.11 m vs our 0.95 m at the same
air time), i.e. the skater's body in the air, not the launch.

At the edge (`pnc_edge_flip.txt`: boost to 15.0 m/s, no comply at 14.43 m/s, late kickflip flicked once InAir starts):
launch vy 4.28 -> 4.73, air 55 -> 60 ticks; B_LATE_KICKFLIP runs ticks 280..303 in both, landing at 310 before vs 316
after (13 ticks to spare instead of 7), and the 10.3 m "Air Distance" big trick now scores (combo 431 -> 446).

Regression: 37 scripts (`tools/deck_viewer/scripts`, hidden, University, Easy, `--advance-ticks 60` where the script asks),
fix vs `--host-reckoning-order`: 74 / 74 exit 0, 36 / 37 identical (tick lines, STATE_SEQUENCE, SCRIPT_DONE). The one
change is `boneless.txt` (LT + A at 4.8 m/s): launch vy 3.022 -> 3.025, same states 100 -> 103 -> 602 -> 201 -> 403 ->
701 -> 100, 0 graph diagnostics, end speed 3.87 -> 3.81. `footplant.txt` enters 601 from the air, so nothing is
restored. CTest 160 / 160 in `build-nocomply` (Release; the 4 authored-UI tests need `work/` before configuring).
