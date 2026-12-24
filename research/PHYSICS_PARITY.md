# Physics parity: Community Edition against the real game (TU3), one tick at a time

2026-12-21 / 22, branch `physics-parity`. Player skater, Easy, University and Skate School, ten recorded lines (pushes, carves, ollies, 180s,
nose / tail manuals, a late flip, a dark-catch bail, reverts, Driifty's N1, an off-board start). The fixes are in `tools/deck_viewer/graph_skater.*`,
`main.cpp` and `animation/host/src/motion/`.

## Method

- TU3 side: a blocks recording of the TU3 recomp (`tools/recomp_trace_mod`), with every physics object at each phase of the tick.
- CE side: `--tu3-words OUT` records the board's seven bodies, queued forces, truck targets and contacts around each engine step.
  `--tu3-force IN` (made by `tu3_words.py make`) puts TU3's bodies back after every step, so an error never builds up: every number is ONE
  tick's error. `tu3_words.py diff` prints it. Pose errors are the skater's 24 drive parts against Skeleton12624 (`--parts-trace` WTARGETS).
- Tick order in TU3: ProcessInput (Processed words filled) -> state selection (Exit / Enter) -> the selected state's Update -> skeleton -> step.
  Ground's Update runs pump, manual, forces and truck steering first and its reckoning after. Slide (82D3A890), GroundAnimation (82D33DB8),
  GrindTrick (82D336F8) and Revert (82D43518) reckon first (82D8C8F0), then move the skeleton, then the board.

## What differed

| # | What | TU3 | CE before | One-tick error before -> after |
| --- | --- | --- | --- | --- |
| 1 | Landing: velocity the Update reads | Processed400 / 416 / 720 / 2616 filled once before the state change | the live deck, already moved by Exit / Enter | deck 0.20 -> under 0.01 m/s; front foot force 125 -> 0.04 N |
| 2 | Take-off: ground reckoning | only the selected state's reckoning runs | one ground update too many on the pop tick | body turned 3 deg, hips 4 cm -> gone |
| 3 | Take-off: body spin history | this tick's attribute | a tick old | first air ticks spun 1.25 x TU3 -> 1 x |
| 4 | Pump / crouch | in the Update, with the deck angle against the animated board (82D37D34..7E54) | in the graph tick, deck angle 0 | see 5 |
| 5 | Manual balance, heading, drag, pump: ground frame | the previous tick's reckoning (Update runs before it) | this tick's | carve 0.101 -> 0.021 m/s, 0.63 -> 0.019 rad/s; 180 to nose manual 0.050 -> 0.002 m/s |
| 6 | Revert: ground frame and trucks | this tick's reckoning; trucks relax to straight (82D43768 passes 0) | trucks steered for the state the tick began in | N1 0.161 -> 0.027 m/s, 1.79 -> 0.124 rad/s |
| 7 | Tail grab out of a tweak: arm layer | held on its last frame through the 0.2 s fade (82BABDC0, r6 = 1; also 82BBCC98) | kept playing | hand 118 -> under 6 mm, board 0.62 -> 0.10 m/s |
| 8 | Step-off after a dark landing: run-out clip | picked by the way the skater FACES (82BBA60C: PhysOutSkeleton 0 = effective root Z) | by drive frame 0 X, sideways | arms 781 -> 68 mm, body 330 -> 67 mm |
| 9 | Slide with the balance held: manual's ground frame | this tick's reckoning (82D3A8DC, read by 82C047F0) | the previous tick's, from row 5 on (Slide was taken for Ground's order) | ps3carve_r46, slide ticks: mean 0.048 -> 0.003 m/s, 0.107 -> 0.017 rad/s; max 0.085 -> 0.011 m/s. The ground ticks after it: max 0.029 -> 0.004 m/s. A slide without balance (ps1, ps2carve) was exact and still is |

Row 8's rest is drift, about 1 mm a tick over a second of free running.

Not bugs:
- `BLEND_LAND` (ChooseRandomLanding, 3 clips): TU3 rolled clip 2 on both recorded landings, CE clip 1. Forcing CE to 2 brought the body from
  145 mm to under 5 mm and the arms from 285 mm to under 7 mm on both lines, so the clips and the blend are right and only the roll differs.
- Tail / nose manual lines tm45, nm70, nmpop (0.06 .. 0.13 m/s): the balance noise clock of the recording started 1.217 s earlier than CE's.
  With the clock shifted the target gap falls from 0.0335 to 0.00084.
- Wheel contacts crossing triangles: `last_contacts()` is the unfiltered speculative list; the reports the game rules read are filtered by solver
  impulse like TU3's.

## Free runs (nothing forced): ticks whose physics state differs from TU3

| Line | main before | now | |
| --- | --- | --- | --- |
| N1, Skate School, 62 Hz, 8 ms | 137 of 496 | 4 | second Nate pop: TU3 68 ticks / 1.54 m, before 64 / 1.41, now 67 / 1.51; it lands and pops again as in TU3 |
| N1, Skate School, 62 Hz, 0 ms | 1 | 0 | |
| N4, Skate School | 2 | 0 | last air 47 ticks / 0.88 m like TU3 (was 45 / 0.84) |
| N3, Skate School | 1 | 0 | |
| N1, University, 8 ms | 1 | 0 | |
| loop2, University | 1 | 1 | first air 39 ticks, TU3 40 |
| steerL1p, ps2carve, olnm45, nmpop, University | 0 | 0 | |

"main before" is the truck-lag build of 2026-12-19, whose fixes are in CE main.

In skate 3 cpp (2026-12-22, ported from the Community Edition with its three `truck-drive-lag` fixes): the same ten lines went from 301 ticks in
another state (N1 62 Hz 8 ms 135, 0 ms 162, N4 2, N3 1, loop2 1) to 4 (N1 3, loop2 1), every air as in the CE column but one: N1 62 Hz 8 ms, last air lands 429 (CE 428, TU3 431). The tables in this file
are the Community Edition's runs; "main" in them is CE main.
Row 9 came over the same evening (CE 9c9720a9). In the CE it takes N1 62 Hz 8 ms from 4 to 0; those lines were not run again in cpp.

## Driifty's N1 at his own speed (60.94 Hz), pad read 0 .. 14 ms into the tick: the third pop

| Pad phase | TU3 | main before | now |
| --- | --- | --- | --- |
| 0 ms | ordinary, 294, 39 ticks | **Nate pop, 293, 71** | ordinary, 294, 40 |
| 2 ms | ordinary, 294, 40 | 294, 40 | 294, 40 |
| 4 ms | ordinary, 293, 39 | 293, 38 | 293, 39 |
| 6 ms | ordinary, 293, 38 | 293, 44 | 293, 38 |
| 8 ms | ordinary, 293, 44 | 293, 44 | 293, **38** |
| 10 ms | ordinary, 293, 44 | 293, 44 | 293, 44 |
| 12 ms | ordinary, 293, 39 | 293, 39 | 293, 39 |
| 14 ms | Nate pop, 292, 70, 1.65 m | 292, 69, 1.65 m | 292, 70, 1.65 m |

Every air of the line on TU3's ticks: now 6 of 8 phases, before 4 of 8. The Nate pop is a one-tick edge and the pad's phase in his video is unknown,
so main's Nate pop at 0 ms (which matched his video) was not evidence for main: TU3 does not do it there.

His second clip (d2sw_60.94_8, No Comply then a Nate pop): still plays through, but the pop is now 96 ticks / 3.23 m and lands on 421. CE main:
89 / 2.75 / 414; his video: about 400. TU3 bails the No Comply on this line, so it cannot say which is right.

## Still open

- Air: the board sits a constant 1 .. 2 mm from TU3's pose.
- ps2carve lines 312-328 (slide out): the body up to 49 mm low, cause not found.
- ssn1 lines 395-433 (air): the up direction off by up to 0.013.
- ssd2 (off-board start) lines 60-213 and 264-317: not looked at.
- NPC skaters (`physical_leader.hpp`) use the new ground frame but not the truck re-steer on a state change.

Diagnostics that bring the old behaviour back: `--host-live-motion`, `--host-manual-noise-time` (row 1), `--host-air-reckoning-order` (row 2).
