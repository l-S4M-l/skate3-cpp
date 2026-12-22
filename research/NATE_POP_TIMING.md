# Nate pop / tomahawk pop: timing window and height (branch `nate-pop`)

Working notes, appended as the work goes (2026-11-22). Worktree `..\skate3-nate-pop`, test build
`skate 3 cpp\.TESTING BUILDS\builds\nate-pop` (game preset). Easy mode, University.

User report: "the timing is too tight and the height of them is off, like theres a version called a tomohawk pop (its a
version where you dont grab its normally the easiest version)".

## 1. The reference clip (`Downloads\tomohawk pop.mp4`, data only)

2560x1440, 30 fps, 136 frames (4.5 s): one video frame = 2 game ticks. Controller overlay top left (stick caps move
about 22 px at full deflection; RB / LT / RT / D-pad light up). The overlay itself repeats frames (it updates at
15..30 Hz), so a 2-tick flick can fall between two overlay frames. Decoded with scratch scripts (cap centroid per frame).

The line (frame numbers; tick = 2 x frame):
- f21-27 RB held, right stick up-right -> up (nose manual), left stick sweep = "BS Revert" (HUD f30).
- f28 right stick neutral, f29 flick down-right with RB = "360 Hardflip Dark Catch" (HUD f32). Leaves the ground ~f31.
- f33-36 LT with the left stick down-left -> down (the same LT + left stick the real-game Nate pop line has at 459-469).
- f39 right stick up = "Dark Late Heelflip" (HUD f41). Left stick right f38-51 = "FS Half Cab" f46, "FS Cab 360" f51.
- f43-45 the right stick rolls from up to right and stays right to f50, then eases to down-right
  (0.49, 0.45 down) by f54: the board adjust. NO trigger here: this is the only difference from the real-game Nate pop
  line (which holds LT = tail grab over these ticks).
- Lands between f54 and f55 (board on the ground at f55, deep squat f56-58, hand on the ground).
- Right stick neutral from f56 (overlay frames f54 / f55 are a repeat): the ollie flick is not visible, i.e. it was
  1-3 ticks long, like the real-game Nate pop line's (2 ticks: 0.64 up, 1.0 up, neutral).
- f59 the board swings up, f60 it is vertical and off the ground; HUD "Ollie" f61-62.
- In the air f60..f98, on the ground again at f99 ("Method 360 Frontflip" in between with RT + left stick).

Numbers from the clip:
- landing -> board off the ground: ~5 frames = 10 ticks (+-2). Real-game Nate pop trace: 8 ticks (lands 507, 103 at 511,
  200 PhysicsAir at 515).
- time in the air: ~38 frames = 76 ticks (+-2), 1.27 s. (Real-game Nate pop trace: 60 ticks; a normal ollie 43-52.)

## 2. Where the game stood before any change (main 94ff6ef8, profile skater = goofy, style 3 Aggressive)

Lines: `mate_control` = the real-game Nate pop line (TU3 tu3-20261030-203226 rows 1736.., pad per tick, from its spawn
299.189,73.249,-434.678 yaw -64.81); `mate_no_grab` = the same with LT removed at 483-506 (= the tomahawk shape).

| line | result |
| --- | --- |
| mate_control | 103 x3 -> 200 -> 201, 51 ticks in the air, deck rise 0.95 m (TU3: 103 x4 -> 200, 60 ticks, 1.72 m) |
| mate_no_grab | BAILS on the landing: 201 -> 300 at tick 504, wipeout request 2 (closing velocity, board contact, wheels 0), board pitch 35 deg |

Before-fix timing sweep (`mate_control`, real-game save copy, flick = 2 ticks 0.64 up / 1.0 up, nothing pressed after it;
the line lands on tick 507; "air" = ticks in 200 / 201):

| flick tick (after landing) | take-off | air ticks |
| --- | --- | --- |
| 505, 506 (before / at the landing) | no pop | - |
| 507 (+0) | ordinary manual pop 103 x5 -> 201 | 44 |
| 508 (+1) | ordinary 103 x5 -> 201 | 39 |
| 509 (+2) | board first, 103 x4 -> 200 | 45 |
| 510 (+3) | board first, 103 x3 -> 200 | 50 |
| 511 (+4) | board first, 103 x4 -> 200 | 50 |
| 512 (+5) | board first | 47 |
| 513 (+6) | board first | 44 |
| 514, 515 (+7, +8) | ordinary 103 x5 -> 201 | 38 |
| 516+ | no pop (the stick has been neutral too long for the Ollie pattern) | - |

## 3. What the real game does on the Nate pop line (from the notes kept in HANDOFF (44); the recording itself is gone)

TU3 tu3-20261030-203226 / the three replays of 2026-10-31: lands 507, flick 511, 103 from 511 for 4 ticks, 200 PhysicsAir
at 515, 201 at 516, 60 ticks in the air, deck rise 1.72 m. Animated board Z.y (skel_board_zy) 507..516 =
-0.252 -0.245 -0.208 -0.153 0.310565 0.376966 0.493 0.55336 0.57009 0.583557. Deck pitch 511..515 = 26.8 37.8 48.7 55.3 58.3;
tail manual 14-16.4 deg.

## 4. Finding 1: the riding style (RECOVERED rule, MEASURED outcome)

**WITHDRAWN (section 11.3).** The save taken here for the user's skater was a default skater (style 3). The user's skater
is style 0, posture 2, truck / wheel 0.3 (their playtest profile); TU3 gives a style 1 / 2 / 3 skater its name and the port
does again. Every port number in sections 4-10 was measured with that default skater, not with the user's; section 11.4
has the numbers with the right one. The reckoning order finding (section 5 on) stands.

The user's skater record (the port's profile and the real game's own save
`AppData\Roaming\skate3\B13E07DFF9AB6772\454108E6\00000001\ALIAS_SKATER\SKATER.P`) is goofy, style 3 (Aggressive).
The port gives an Aggressive skater the `Idle.AggressiveOrLoose` riding-idle state (ground.xml: BTREE_RIDING with a 0.4 s
blend; `Idle.Default` is 0.2 s). On the Nate pop line the stick is neutral for one tick (510) before the flick, so that
idle blend is in the take-off pose:

| port run | animated board Z.y 510 / 511 / 512 | take-off |
| --- | --- | --- |
| style 3 (the record) | -0.156145 / 0.324212 / 0.38666 | 103 x3, 200 at 514, 201 at 515 (one tick early) |
| style 0 (`SKATE3_TEST_STYLE=0`) | -0.153258 / 0.310565 / 0.376965 | 103 x4, 200 at 515, 201 at 516 = TU3 |
| TU3 | -0.153 / 0.310565 / 0.376966 | 103 x4, 200 at 515, 201 at 516 |

The real game matches the no-style run to the digit. A second real recording agrees: tu3-20261115-164145 tick 7855
(a tail manual let go on the ground): skel_board_zy 0.319 0.308 0.288 0.259 0.224 0.185 0.143 0.102 0.065 0.032 0.012
0.007 = 12 ticks to rest (the port: style 0 12 ticks to the same 0.00705, style 3 24 ticks).

TU3 code (IDA, notes `nate-pop-style-tu3.md` in the session notes folder): ApplyPlayerAttributes 827D8450 copies the
record's +8212 into the player table +124; GetCACSettings 82590B50 maps 0 -> null, 1 Loose, 2 Gonzo, 3 Aggressive for
a custom skater (identity -1) and returns "Aggressive" for every non-custom identity except four pros; the name is read
only by Conditions::IsProSkater 82BA6A48 and PlayAnimation::Begin's "ProSkater" selector value. By that code the
Aggressive name should be set at spawn, yet both recordings show the Default blend. OPEN: why (see section 4b).

## 5. Finding 2: the no-grab line bails on its landing

`mate_no_grab` at tick 504: KnownAir 201, `board 1 wheels 0` (the tail touches a tick before any wheel: board pitch 35
deg; wheels touch first below about 29 deg), closing velocity 7.31 m/s = xz 6.36 / y -3.60 in the animation frame,
Processed2476 = 0x4020000 (bit 26: the body flip from LT + left stick in the dark catch is still latched). Limits
(db.big): air xz 3.1 / y 60, wheels-on-ground xz 9 / y 60, trick xz 0.1 / y 0.6, body-flip deck scalar 0.5. So the limit
on that tick is 3.1 x 0.5 = 1.55 -> request 2, and with bit 26 set it cannot be a run-out -> WipeoutGround 300.
With the request ignored (`--host-wipeout`) the line lands at 505 and pops 103 x3 -> 200 -> 201, 57 ticks in the air,
COM leaves at 8.6 m/s: the tomahawk is there, the landing check is what stops it.
The body flip: BackFlip gesture at 461 with LT; KnownAir's predicted flight is 0.802 s against the 0.8 s flat-ground
threshold (CalculateBodyFlipSpeed 82D35F40), so it starts. The clip's skater is upside down over f46-52: the real line
has the same dark-catch body flip.

### 4b. Style: what was changed, and what is still open

FIX (tools/deck_viewer/main.cpp, the Create-A-Skater record at spawn): the record's riding style is no longer given to the
animation as the skater's name (`set_customisation(stance, 0)`), so a custom skater plays `Idle.Default`. `--cas-style-name`
restores the old behaviour (HOST switch); `SKATE3_TEST_STYLE=N` forces a style (HOST test switch). The log line says
`style 3 (animation style name not set, as TU3 plays it)`.

Checked in TU3 code (IDA copy, session notes `nate-pop-style-tu3.md`): RecipeData::Unpack 82DDE8E0 reads the style into
record +8212 (and the next field +8216 only for recipe version >= 11); ApplyPlayerAttributes 827D8450 copies +8212 to the
player table +124 and +8216 to +144; GetCACSettings 82590B50 returns the name from +124 for identity -1;
SkaterAnim::Initialize 82B97E38 stores a non-null name (vtable +52 -> the FastString<30> at +0x11C, five packed words);
IsProSkater 82BA6A48 compares all five words; the generated controller has StateUpdate_AggressiveOrLoose_1169 and tests
IsProSkater at 823F0770 / 07D0 / 0830. So by the code an Aggressive custom skater should take the 0.4 s state. The two
recordings say it does not. OPEN: the reason. Until a TU3 trace of the player table +124 / the stored name settles it, the
port follows the measured behaviour.

## 6. The landing check (request 2) against TU3 (IDA audit, session notes `nate-pop-landing-tu3.md`)

RECOVERED, all as the port has them: KnownAir::UpdatePostPhysics 82D3662C calls the air check 82D90358 in state 201 on the
contact tick; board contact = body +868 (parts with a spy record: row word 11 bit 8 and accumulated normal impulse word
20 > 0), wheel contact = body +869 (wheels 0..3), both written by 82C07D20; closing velocity = normal x dot(normal, the
part's previous-tick velocity) of the record with the largest closing speed (body +656, reset every tick); it is rotated
by WorldToAnim = the inverse of the skater ROOT frame (Skeleton +0x2ED0), xz and y are compared with: trick limits
(0.1 / 0.6) when Processed2472 bit 15 and jump-fix frames > 4, ground limits (Easy 9.0 / 60) with a wheel in contact, air
limits (3.1 / 60) otherwise; Processed2476 bit 26 (body flip) halves xz (DeckAccBodyFlipScalar 0.5). No cooldown, no
manual / dark-catch exemption. A lone request 2 is a run-out only with bit 26 clear.
Port check: on the tail-first tick the closing record is a ground record (`closing_own 0`), so the audit's lead about the
rider's own records does not apply here.

So the landing passes or fails on the ROOT TILT at touchdown, i.e. on how far the dark-catch body flip has turned
(Easy: PerfectBodyFlips, the flip is paced to finish with the predicted flight). Moving the line's LT + left stick block
(459-469) in the no-grab line:

| LT block | touchdown | closing xz / y (limit) | result |
| --- | --- | --- | --- |
| +2 | 505, tail first | 6.72 / -2.98 (1.55) | bail |
| 0 | 504, tail first | 6.36 / -3.60 (1.55) | bail |
| -2 | 504, wheels | 5.30 / -4.68 (4.5) | bail |
| -4 | 503, wheels | 3.58 / -3.93 (4.5) | lands, board-first pop 103 x4 -> 200, 50 ticks |
| -6 | 503, wheels | 2.87 / -3.95 (4.5) | lands (the fixed-tick flick then comes 8 ticks after it: ordinary pop) |

The clip's LT is 8-16 ticks after its flick, the Nate pop line's 10.5-18.5: the clip is about 2 ticks earlier, within the
clip's +-2 tick resolution of the -4 row.

## 7. Finding 3: KnownAir's reckoning writes ran one tick late (RECOVERED order)

TU3 PhysState_KnownAir::Update 82D35C58, in call order (own IDA copy, disassembly):
82D35C74 footplant 82D36728; 82D35C8C InitTrajectoryInfo 82D35508; 82D35C94 UpdateAirCollision;
82D35C9C CalculateBodyFlipSpeed 82D35F40 (BeginBodyFlip 82D8EAB0 inside it when a flip starts);
82D35CA8 CalculateBodySpinSpeed; **82D35E20 Reckoning::UpdateAirStates 82D8DBD8**; 82D35E28 the trajectory follow 82D36460;
**82D35E38 Skeleton::UpdateKnownAir 82BDE600**; then the board (82C040F0).
So the body flip, body spin and landing alignment of a tick turn the reckoning BEFORE that tick's skeleton root, board
target and post-physics checks are made. The port computed the call in its KnownAir update and applied it at the NEXT
graph tick: every KnownAir tick's root was one air update behind (about 9 deg of body flip per tick on Easy). The earlier
body-flip audit had measured exactly that against TU3 recordings ("5 - 25 deg apart = 1 - 2 ticks behind").

UpdateBodyFlip 82D8EC70 and CalculateBodyFlipSpeed 82D35F40 themselves were re-read and match the port (smoothing on both
branches, Easy "perfect" branch: speed limited to (2 pi - |angle|) x 12, angle clamped to +-2 pi).

How the lag shows on the two lines (clip-timed tomahawk, flip from tick 460, requested -9.40 rad/s): the reckoning's up.y
is 1.00 at 460, -0.15 at 488 (the flip axis is diagonal: the up vector moves on a cone), 0.74 at touchdown 503 = about
304 deg of 360 done, root tilt 42 deg; closing velocity 7.3 m/s -> xz 5.2 in the root frame against 1.55 (tail first) /
4.5 (wheels): bail. Nate pop line (grab): tilt 42 deg at touchdown, deck pitch 21-24 deg (TU3 14-16.4), take-off from
33.6 deg (TU3 26.8): a smaller swing, so a slower launch (the launch velocity is the deck's, Processed400: IDA audit
`nate-pop-launch-tu3.md`, rule identical to the port's) and 55 ticks in the air (TU3 60).

FIX: `GraphSkater::apply_known_air_reckoning` (graph_skater.cpp), called by the viewer's KnownAir update right after
`known_air::update`; the graph tick skips a call marked `applied`. `--host-air-reckoning-order` keeps the old order (since 2026-12-21 also
PhysicsAir's reckoning and the ground update undone on a take-off tick: research/PHYSICS_PARITY.md).

## 8. Results (test build `.TESTING BUILDS\builds\nate-pop`, Easy, University, the real game's save copy, hidden runs)

### 8.1 The real-game Nate pop line (TU3 tu3-20261030-203226 rows 1736.., pad per tick)

| | TU3 | before (main 94ff6ef8) | style fix only | style fix + same-tick KnownAir reckoning |
| --- | --- | --- | --- | --- |
| tail manual deck pitch after the landing | 14 - 16.4 deg | 22.1 - 23.6 | 22.1 - 23.6 | 14.8 - 16.7 |
| GroundAnimation 103 from the flick tick | 4 ticks | 3 | 4 | 4 |
| PhysicsAir 200 / KnownAir 201 | 515 / 516 | 514 / 515 | 515 / 516 | 515 / 516 |
| deck pitch 511..515 | 26.8 37.8 48.7 55.3 58.3 | 33.8 42.4 51.3 56.6 58.7 | 33.6 42.0 51.1 56.3 57.8 | 27.7 39.2 50.6 57.1 58.6 |
| deck velocity up at the launch | (not recorded) | 3.8 m/s | 3.7 | 4.3 |
| ticks in the air | 60 | 55 (51 with the port's own profile copy) | 55 | 61 |
| deck rise | 1.72 m | 1.33 | 1.34 | 1.56 |

`--host-air-reckoning-order` on the new exe gives the "style fix only" column again, tick for tick.

### 8.2 Timing window of the pop flick on that line (flick = 2 ticks, nothing pressed after it; landing = tick 507)

| flick, ticks after the landing | before: take-off, air ticks | after: take-off, air ticks |
| --- | --- | --- |
| 0 | ordinary manual pop, 44 | ordinary, 44 |
| +1 | ordinary, 39 | board first (103 x4 -> 200), 56 |
| +2 | board first, 45 | board first, 58 |
| +3 | board first, 50 | board first, 57 |
| +4 (the real line's tick) | board first, 50 | board first, 55 (61 with the line's grab + front flip; TU3 60) |
| +5 | board first, 47 | board first, 48 |
| +6 | board first, 44 | ordinary, 38 |
| +7, +8 | ordinary, 38 | ordinary, 38 |
| +9 and later | no pop | no pop |

The window is 5 ticks wide before and after (it sits one tick earlier now); the pop is 5 - 11 ticks longer everywhere in it.
TU3 has one data point (+4: 60 ticks with the grab), which the new build meets (61) and the old one missed (55).

### 8.3 The no-grab line (= tomahawk): where the body-flip input may come

Nate pop line without the tail grab; its LT + left stick block (the dark-catch body flip) moved by N ticks:

| N | before | after |
| --- | --- | --- |
| +2 | bail on the landing | bail |
| 0 | bail | bail (closing xz 5.88 against 4.5) |
| -2 | bail (5.30 against 4.5) | lands (4.29), board-first pop 54 ticks |
| -4 | lands (3.58), board-first pop 50 ticks | lands (2.86); the line's fixed-tick flick is then 8 ticks late: ordinary pop |

### 8.4 The clip's own inputs (overlay decode, section 1), pop flick k ticks after the touchdown

The clip's sticks and buttons from its nollie 360 hardflip flick on (frame f -> tick 450 + 2 (f - 29)); S = the body-flip
input (LT + the left stick track) moved S ticks against that reading (the overlay resolves about +-2 ticks):

| S | before | after |
| --- | --- | --- |
| 0 (literal) | bail on the landing | bail on the landing, by 1 % (closing xz 4.546 against 4.5) |
| -1 | bail on the landing | lands; board-first pops for k = 0..5: 47 48 48 46 46 44 ticks |
| -2 | lands; board-first for k = 1..5: 48 48 47 45 42 (k = 0 ordinary 39) | lands; board-first for k = 0..5: 56 55 55 53 48 44 (61 59 59 57 52 48 with the clip's air inputs) |
| -3 | lands with the flip finished: ordinary pops (37 - 45) | the same: ordinary (42 - 49) |

Landing -> board off the ground: 6 - 11 ticks after (clip about 10, TU3 Nate pop 8).
So before, the tomahawk popped big on exactly one tick of body-flip timing and reached 48 ticks; now it has two ticks and
reaches 56 (61 with a grab held in the pop's air). The clip's pop is about 76 ticks with a Method grab and a front flip:
still higher than the port's. OPEN, with no TU3 trace of a tomahawk to measure against (the recordings folder has none;
the scan tool finds board-first take-offs soon after a landing).

### 8.5 Regression

`ctest -C Release -j 4` in the test build: 221 / 221. Eighteen stock scripts (spins, flips, pop strength, carve pops, trick
tour, wallride, grind ledge ...) with the new and the old order: no bail in either, the same take-off ticks and air
lengths, end speeds differ in the second decimal on the spin scripts (the spin turns one tick sooner).

## 9. Open

- The style name: why TU3 plays `Idle.Default` with a style 3 record (section 4b).
- PhysicsAir 200 (82D346C0) probably makes its UpdateAirStates call inside its Update too; the port still applies that one
  at the next graph tick (one tick of landing alignment / spin on drops and bumps). Not checked, not changed.
- The tomahawk's height against the clip (section 8.4) and the last 1 % of its landing at the literal clip timing.
- KnownAir's air length against its own prediction differs from TU3's by a few ticks on some jumps (the body-flip audit,
  session notes `body-flips-audit.md` section 5): not touched here.
- An NPC rider (physical_leader.hpp) still uses the deferred call.

## 10. The tester build

`.TESTING BUILDS\pop_skate_3_test\` (not in git): `pop_skate_3_test.exe` (playtest preset, built in
`.TESTING BUILDS\builds\nate-pop-playtest`, packed by tools/make_playtest.py and renamed: the exe finds its pack by its own
path), `config.ini` (the defaults), `controller config.bat`, `README.txt`. Build id 916883.

Standalone check (a copy outside the dev tree, hidden, the game files answered through SKATE3_TEST_PICK_ISO / _TU,
SKATE3_FILES cleared): see the HANDOFF entry for the result lines.

Side find, fixed here because it stopped that check: `playtest_layout.hpp` `bring_in` could not copy a title update
chosen from ANOTHER DRIVE than the game folder. The pick is validated by mounting the package
(`assets::mount_container`), after which `skate3::io::copy_file` sees the package as a folder of the mounted volume and
fails with "no such file or directory" -> "Could not copy ... Is the disk full?". Same drive = hard link, which worked.
Now a plain `CopyFileW` of the file runs before that fallback. Main and the 903107 playtest still have the old code.

Standalone results (2026-11-22, copies deleted afterwards):
- `C:\...\scratchpad\standalone\pop_skate_3_test` (another drive than the game files): `Skate 3 Native playtest build 916883`,
  the ISO read in place, `title update chosen ... (copied into gamedata)` (the fix above; before it: "Could not copy"), 1421
  packed files unpacked, 600 frames, `SHUTDOWN clean`, no path of the dev tree in the log apart from the picked ISO / TU.
- `M:\S3T\pop-test\pop_skate_3_test`: the same with `(linked into gamedata)`.
- The Nate pop line in that packed exe with the real game's save as its profile: 103 at 511, 200 at 515, 201 at 516,
  61 ticks in the air, deck rise 1.56 m = the dev build.

### 8.6 A regular-stance skater (the playtest's default skater: regular, no record)

The line is a goofy skater's. With the default skater the same inputs gave (packed exe, hidden):

| LT + left stick block moved by | old order | new order |
| --- | --- | --- |
| -4 | | ordinary pop |
| -2 | ordinary pop | ordinary pop |
| 0 | board-first pop (103 511 -> 200 515) | ordinary pop (the board lands on the other wheel pair: Processed2472 bit 26, not 27) |
| +2 | bail on the landing | board-first pop (103 511 -> 200 515) |
| +4 | | bail on the landing |

So for a regular skater the pop is still one step wide on this line and sits about 2 ticks later than before (the flip
is one tick further along at any moment). There is no TU3 recording of a regular-stance skater to say which is right;
the order itself is TU3's for both stances.

### 10.1 Where the tester exe goes (changed the same day)

User: "put only the exe there the users already have all there files for the normal playtest build so they can put it the
same folder and run thats why its a different exe name too". So the deliverable is the loose file
`.TESTING BUILDS/pop_skate_3_test.exe` (build id 916883): no folder, no config.ini, no README. Players put it next to
`skate 3.exe` in their playtest folder.

Checked that way (hidden, a stand-in playtest folder on C:, deleted afterwards): the folder was made with the main
checkout's playtest program packed as build 903107 and run once (ISO read in place, title update linked, gamedata made),
then `max_fps = 123` written into its config.ini. With `pop_skate_3_test.exe` dropped in and no file answers given:
- it starts as build 916883 on that folder's gamedata/iso.txt, title update and gamedata/profile/SKATER.P, with no prompt;
- its CONFIG line is that folder's config.ini with max_fps 123;
- 600 frames, then a scripted push / ollie / kickflip run (600 ticks, one 44-tick ollie, no bail), clean shutdowns;
- `skate 3.exe` (903107) started afterwards runs and shuts down clean, and so does the pop exe after it;
- each exe unpacks one file on its start ("1421 packed files (1 unpacked now)"): the one packed file that differs between
  the two packs. gamedata/cache/files.manifest carries the pack id, so the exes take turns on that one file; the saves,
  the config and the rest of the cache are shared untouched.

## 11. "something still off keep digging its better tho" (user, 2026-11-22, after build 916883)

No new recordings or clips. Method: replay cuts of real-game recordings that hold quick pops after a landing
(scratch `scan_tu3c.py` lists them, `tu3cmp.py STEM FIRST LAST NAME` replays one from its standstill and prints
TU3 | port airs side by side).

### 11.1 First divergence: tu3-20261112-134349 rows 255.. (spawn 308.682,73.088,-438.965 yaw -63.29)

360 flip dark catch -> dark late kickflip -> board adjust up (right stick up) -> landing -> flick 3 ticks later.

| | TU3 | port (916883 sources) |
| --- | --- | --- |
| first air (k 138) | 45 ticks, rise 0.65 | 44 ticks, rise 0.63 |
| landing | k 183, Processed2484 InManualZone (0x2000): in the nose manual | k 182, `Land.Normal.Spin` (B_LAND_NICE), board flat in 4 ticks |
| flick (N_Heelflip gesture, tick 186) | 103 at k 186, 201 at k 191, air 46 (2484 TrickFromManual 0x800) | ignored (Land's DisableTricks 0.3 s); next take-off k 217, bail |

Why the port took `Land`: it lands one tick early, and on that tick the right stick is (-6081, 28944), length 0.903 >
0.9 = ManualBrake, which excludes `NoseManual.Holding.Cycle` (NoseManual.xml precond). TU3 lands on the next tick with
the stick at 0.759. MEASURED: with only that one stick sample eased to 27500 the port lands in the manual and then follows
TU3 to the tick (103 at 186, 201 at 191, air 46, rise 0.42 vs 0.41).

Why one tick early: the port's skater sits higher over the board. Physical COM (Processed592) while riding: port 1.2-1.4 cm
above TU3's with identical deck heights (COM columns: port row k = TU3 row k; deck columns: port row k+1 = TU3 row k). The
jump velocity (82D93618) is the speed that still lifts the COM to the mode's target height, so a higher COM gives a
slower launch: TU3 COM fit v0 3.066 m/s, apex 75.759; port 3.017 m/s, apex 75.752; flight about 1 % shorter.

### 11.2 The cause: TU3 plays the user's skater with the SLOUCH posture pose

Per body part (TU3Trace part00..23 against the port's PARTS line, port tick k+1 = TU3 row k), standing still:
legs and pelvis equal within 6 mm, head 4.4 cm higher and 10 cm closer to the deck centre in the port, neck 3.2 cm, shoulders
2-3 cm. Riding (k 110..125): head +8.2 cm, neck +6.2 cm.

MEASURED with the test switch `SKATE3_TEST_POSTURE=N` (forces the record posture): posture 2 (POSTURE_SLOUCH_POSE)
reproduces TU3; 1 (stiff) and 3 (buff) do not.

| | posture 0 (the record's) | posture 2 (slouch) |
| --- | --- | --- |
| standing: head height / horizontal offset against TU3 | +4.4 cm / -10.0 cm | +0.8 cm / -0.2 cm |
| standing: feet against TU3 | -6 mm | 0.3 mm |
| riding k 110..125: rms over 24 parts | 28.9 mm | 1.0 mm |
| air k 140..180: rms | 28.4 mm | 6.8 mm |
| first air | 44 ticks, rise 0.63 | 45 ticks, rise 0.65 (TU3 45 / 0.65) |
| landing + flick | Land, flick ignored | nose manual at k 183, 103 at 186, 201 at 191 (= TU3), no stick change |

Every TU3 recording with part columns (2026-11-01 .. 11-21) shows the same stance at a standstill (head 0.16-0.18 m out,
1.555-1.566 m up), so it is the skater's normal pose in the real game.

The save (pristine copy of the real game's SKATER.P, CAC slot 0): style 3, posture 0, and these are also the record's reset
values (sub_82DDE700: +8212 = 3, +8216 = 0).

TU3 code read so far (fresh copies of sk83_tu3.i64, dumps under research/private/tu3/symbols/natepop-dig):
- `RecipeData::Unpack 82DDE8E0` stream order: recipe version, size, recipe, truck/wheel (+0x2004), hat (+0x200C), stance
  (+0x2010), style (+0x2014), posture (+0x2018, only when the recipe version >= 11), 4 gestures (+0x201C..), male byte
  (+0x2030), then (version > 9) +0x202C and (version > 11) 64 bytes at +0x2031. The port's decode has the same order.
- `ApplyPlayerAttributes 827D8450`: record dword 2053 (+0x2014) -> player table +124, 2054 (+0x2018) -> +144.
- `GetCACSettings 82590B50`: table +144: 1 -> 0, 2 -> 1, 3 -> 2, else -1 (written through r6); +124 -> the style name.
- Actor ctor 82590DC0 / Reload 825922C0 pass that r6 value as r8 to `SkaterAnim::Initialize 82B97E38`, which stores it at
  SkaterAnim +0x3A98 (15000); +0x3A90 / +0x3A94 = the playback data's first / last posture pose id.
- `InitAnimation 82858810` registers POSTURE_STIFF_POSE, _SLOUCH_, _BUFF_ in that order (first = stiff id, last = buff id).
- Posture latch `82B984C8`: needs +15000 >= 0 and the pending byte +15004; pose id = min(first + index, last).
- No Selector node is built for the riding trees (SKATE3_SELECTOR_TRACE=1), so the style name picks no pose variant.

OPEN at this point: by this reading posture 0 gives index -1 = no pose, yet TU3 plays slouch. The rule that gives slouch is
being looked for (the SkaterAnim virtual that 825947C0 calls with stance, gestures, style name and posture).

### 11.3 Resolution: the test profile was not the user's skater (2026-11-22)

The "OPEN" above is closed, and with it finding 1 (section 4) falls:

- The real game's save in `AppData/Roaming/skate3/.../ALIAS_SKATER/SKATER.P` was replaced on 2026-11-21 about 17:24. MEASURED:
  every TU3 recording up to tu3-20261121-172135 plays gestures 18 / 7 / 12 / 10 on the D-pad and stands slouched; the last
  one (tu3-20261121-172402) plays gestures 0 1 2 3 and stands differently. The save now on disk (written 17:34) holds a
  default skater: stance 0, style 3, posture 0, gestures 0 1 2 3, truck 0.7, wheel 0.7 (`skate3_cac_dump`, which now prints
  these fields). That file was copied as "the user's save" for sections 4-10 of this note. It is not the skater of the
  recordings.
- The user's skater is in their playtest profile (`build-dist/Skate3-playtest/gamedata/profile/SKATER.P`, read only, copied
  to the scratch `profile_user`): **stance 0 (goofy), style 0 (Normal), posture 2 (slouch), gestures 18 7 12 10, truck 0.3,
  wheel 0.3**. Every other SKATER.P on disk (private/profile, private/audio-test-save, private/fps-test, pop-hunt) is a
  default skater as well.
- So TU3's rule is exactly the code's: posture 2 -> POSTURE_SLOUCH_POSE (index 1), style 0 -> no style name ->
  `Idle.Default` (0.2 s). The port already applies the record's posture, and with the record's style 0 it never set a name.
  **Finding 1 was wrong**: TU3 does give a style 1 / 2 / 3 skater its name; the recordings showed the 0.2 s blend because
  that skater is style 0. The switch-off is reverted (`--cas-style-name` removed; the record's style names the skater as
  before, `SKATE3_TEST_STYLE` stays as a test switch).
- Testers play their own skaters, so the posture / style / truck values of their saves were already in force in their
  builds. What the 916883 build changed for them is the KnownAir reckoning order (finding 2), nothing else.

Replays with the user's skater (`profile_user`), new order:

| recording | result |
| --- | --- |
| tu3-20261112-134349 rows 255.. (University) | 8 pops in a row with TU3's take-off tick, path and 103 count; air ticks 45/45 46/46 40/40 46/46 46/46 47/47 46 -> 47; rise within 1 cm; the manual-pop chain at k 521 (nose manual landing, flick, 103 at 523, PhysicsAir 528, KnownAir 529) tick for tick |
| tu3-20261101-174824 rows 1465.. (off the board after a teleport; the port gets off with Y at tick 0: scratch `tu3cmp_off.py`) | mount at k 161 (air 27 -> 28), body-flip airs k 297 / 429 / 562: 51/51 52/52 51/51 ticks, deck rise 1.32 -> 1.42, 1.43 -> 1.50, 1.41 -> 1.42; the pops after them 46 -> 45, 47 -> 48 ticks, rise 0.49 -> 0.51, 0.47 -> 0.47 |

Where the two still part (each traced):
- 134349 k 574: TU3 lands the board-first pop after 46 ticks, the port after 47. On TU3's landing tick the right stick is
  still at 0.59 (Manual intent), one tick later it is 0: TU3 lands in the nose manual and loses 0.8 m/s more in its exit;
  the port takes `Land`. Later airs then start from other places on the ramp.
- 174824 k 188 / 189: TU3 lands the mount jump after 27 ticks, the port after 28. The left-stick SlideBs180 gesture comes on
  tick 189: TU3 is already in the manual and reverts (RevertGround 102 from k 194); the port is landing on that tick and
  does not revert, so its first trick (k 216) is a plain pop instead of TU3's body flip (deck rise 2.13 m).
- Both are airs that start in PhysicsAir (200): the port's run one tick long. Speed also drifts slowly: after six
  landings the port rolls 0.15 m/s faster (7.0 against 6.8).

The Nate pop line with the user's skater (TU3: 103 x4, PhysicsAir 515, 60 ticks, deck rise 1.72 m):

| | old order (main, 903107) | new order (916883) |
| --- | --- | --- |
| GroundAnimation / take-off | 103 x3, 515 | 103 x4, 516 |
| ticks in the air | 57 | 61 |
| deck rise | 1.42 m | 1.57 m |

### 11.4 The pops with the user's skater (profile_user), old order against new (hidden runs, Easy, University)

Flick window on the real-game Nate pop line (landing tick 507; TU3 at the recorded flick 511: 60 ticks, 1.72 m):

| flick tick | old order (main / 903107) | new order (916883 and later) |
| --- | --- | --- |
| 508 (+1) | ordinary pop, 50 ticks, 0.91 m | the same |
| 509 (+2) | board first, 56 ticks, 1.34 m | board first, 60 ticks, 1.54 m |
| 510 (+3) | 57, 1.38 | 63, 1.63 |
| 511 (+4) | 57, 1.42 (103 x3) | 61, 1.57 (103 x4) |
| 512 (+5) | 57, 1.39 | 59, 1.51 |
| 513 (+6) | 52, 1.22 | 54, 1.30 |
| 514..516 | ordinary pops, 43-45 ticks | the same |

The window is 5 ticks wide in both; the new order adds 3-6 ticks of air and 8-25 cm of board height inside it.

Clip-timed tomahawk (the clip's overlay decoded, body-flip input S ticks off the literal reading, flick k ticks after the
landing):

| S | old order | new order |
| --- | --- | --- |
| -4, -3 | lands flat (pitch -2 .. 2 deg), ordinary pops 37-45 ticks | the same |
| -2 | lands at 23 deg; flick +1..+5 board first, 43-49 ticks, rise 0.51-0.68 m | lands at 16 deg; flick +0..+5 board first, 44-57 ticks, rise 0.56-0.97 m |
| -1 | bail at the landing (35 deg) | bail (28 deg) |
| 0 (the clip as read) | bail (44 deg) | bail (36 deg) |
| +1, +2 | bail | bail |

So with the user's skater the tomahawk exists on one setting of the body-flip input in both orders (a tick earlier the
flip is finished and the board lands flat, a tick later the landing check bails it), and the clip's own timing still
bails. The clip is read off a 30 fps overlay (2 ticks a frame), so S = -2 is one frame. There is no TU3 recording of a
tomahawk to say how wide the real window is: OPEN. What speaks against a body-flip error: in the tu3-20261101-174824
replay the flip angle follows TU3 within 4 deg through the whole air and the landing pitch is -31.0 against -30.8 deg.

One more replay with TU3's numbers for a pop out of a manual WITH a body flip (174824 k 216: nose manual revert, N
laserflip from the manual, BackFlip gesture): once the port's left-stick gesture is moved one tick (`tu3cmp_off.py
--delay-left 186..202`, making up for its mount jump landing one tick late) it reverts as TU3 does and the pop is
103 x4, 52 ticks (TU3 51), deck rise 2.14 m (TU3 2.13), and the next five airs are 51/51 46/46 52/52 48/47 51/51 ticks with
the rise within 2 cm.

Still different, each seen in a replay, none fixed here:
1. Two airs that start in PhysicsAir land one tick later than TU3's (134349 k 528, 174824 k 161), and when a stick is
   released or a gesture fires on exactly that tick the landing state differs (manual / revert against plain landing).
2. Rolling speed drifts up by about 0.03 m/s a trick against TU3.
3. Nate pop line: 61 ticks / 1.57 m against TU3's 60 / 1.72.
4. After the mount + revert of the 174824 replay the port's board is turned 180 deg against TU3's from the mount on (yaw
   142 against -52 while carried) and it travels the other way after the revert (x 315 against 299 at k 604); the
   landing at k 613 is then on other ground and bails. Mount orientation: not looked at.
5. The default / fresh skater of the port (no record) rides without a style name; TU3's reset record is style 3
   (Aggressive). Not touched.

Diagnostics added on the branch: `SKATE3_TEST_POSTURE=N`, `SKATE3_TEST_STYLE=N`, `SKATE3_SELECTOR_TRACE=1` (every Selector
a tree is built through; none for the riding trees), the posture in the CAS_RECORD line, the riding fields in
`skate3_cac_dump`.

### 11.5 The style rule checked against the one recording of a style 3 skater

tu3-20261121-172402 is the default skater of the replaced save (style 3, posture 0, truck / wheel 0.7). Rows 2505..3420
replayed with that save (scratch `profile_default`), the style name on (the record's, as restored) and off
(`SKATE3_TEST_STYLE=0`): the first three airs are the same in both (k 140, 215, 285); the first trick where the two differ
is k 368: TU3 40 ticks, rise 0.70 m; name on 40 ticks, 0.68 m; name off 40 ticks, 0.64 m. After that the line goes off
the board and both replays leave TU3's line (the recording is a get-off / jump-on run), so this is one data point for the
rule the code states, not a proof.

### 11.6 Build of round 2

Branch sources after this section's commit: the KnownAir reckoning order (unchanged), the record's style name restored, the
title update copy fix, the diagnostics. Test build `ctest -C Release -j 4`: 221 / 221. Nate pop line on the rebuilt
viewer: user's skater 103 x4, 61 ticks, 1.57 m; the default skater on the same (style 0 timed) line: 103 x5, ordinary pop,
bail. Tester exe: `.TESTING BUILDS/pop_skate_3_test.exe`, build id 845709 (replaces 916883).

Drop-in check of 845709 (hidden; a stand-in playtest folder in the session scratchpad on C:, made with the main checkout's
playtest program as build 903107, its config.ini set to max_fps 123, deleted afterwards): `pop_skate_3_test.exe` starts
with no file prompt as build 845709 on that folder's gamedata/iso.txt, title update, profile and config.ini (max_fps 123);
600 frames, then the scripted push / ollie / kickflip run (600 ticks, a 45-tick ollie, no bail); `skate 3.exe` (903107)
starts clean after it and the pop exe again after that; each exe unpacks the one packed file that differs.

## 12. The recomp trace mod reads whole objects now (user, 2026-11-22: "can you make a rexglue version mod to read all the values you wanna read")

Why: every open item of section 11.4 needs values the old recordings do not hold (the KnownAir trajectory and its
contact time, the launch inputs, the contact bookkeeping on the landing tick, who is skating), and each new watch used to
cost the user another recording session. The mod (`tools/recomp_trace_mod`, installed as
`Skate3Recomp-Windows\Mods\TU3Trace\tu3_trace.dll`; the old DLL and ini are in `Skate3Recomp-Windows\TU3Trace-backup-20261122`)
now stores whole guest objects several times a tick, so a recording can be mined afterwards.

What a recording holds from now on (all next to the old `.trace.tsv` / `.script.txt`, which are unchanged):
- `.blocks.bin`: 32 raw blocks (Player, Processed, the state object, wipeout requests, Skeleton, Reckoning, trajectory
  selector, SkeletonController, Skateboard, SkateboardBody, its parts and the seven part bodies, PhysOut and its children,
  Actor, the animation and MotionGraph interfaces, the player table entry, the Create-A-Skater record tail, the stick
  gesture recogniser) after each of the Player's ten per-tick calls. MEASURED in a real run which phase does what:
  1 inputs, 3 state changes, 5 the state's Update, 7 the engine step and post-physics, 9 outputs, 0 end of tick (table in
  the mod's README). Reader: `tools/recomp_trace_mod/tu3_blocks.py` (info / get / changes / find / dump).
- `.calls.tsv`: Enter / Exit of the air and ground states with the phase they fall in.
- `.SKATER.P` and a `# skater:` comment: the save and the riding fields the game applied. The user's real-game save is a
  default skater since 2026-11-21 (section 11.3); a recording now says so itself.

Fields already known for the open items (offsets from the IDA audits in sections 6, 7 and the session notes):
- one-tick-late landings: state +196 contact time, +216 trajectory index, +144 entry offset, mTimeInState; selector +0xA90 /
  +0xAA0 / +0xAB0 COM trajectory, +0x25B7 / +0x25B9 latches; SkateboardBody +868 / +869 contact counts, +656 closing
  velocity; all per phase, so the tick and the phase of the contact are visible.
- Nate line height: Processed +400 deck velocity on the PhysicsAir tick, +592 / +608 COM, +2576 jump counter, +848 jump
  reference, GroundAnimation state +68 jump flag; PhysOut Air +442.
- speed drift: the deck body's velocity before and after the engine step of every tick (phase 5 against 7).
- who is skating: player table +124 style, +144 posture, +128.. gestures; record tail truck / wheel.

Checks (2026-11-22):
- offline self test (`tu3_trace_selftest.exe` + `tu3_blocks.py verify`): 63000 block captures rebuilt bit-exact.
- real game, stand-in copy, hidden desktop, muted, pads unplugged, own user data (`run_hidden.ps1`): all ten hooks 60
  times a second, 32 blocks, no fault; 33677 values read back from the blocks equal the old watch columns of the same
  rows; the skater line read `style 3 posture 0 gestures 0 1 2 3 truck 0.7 wheel 0.7`, which is what `skate3_cac_dump`
  prints for that save. Cost 0.5 ms a tick. The user's recomp folder, save and settings were not touched by the runs
  (0 files changed).
- size: 14 KB a tick, about 50 MB a minute; capture stops at 4000 MB per recording (`blocks_max_mb`), `blocks=0` turns it off.

Not covered: functions reached by a direct `bl` cannot be hooked (only what goes through a vtable or pointer), so
values that live only in registers inside such a function are not seen; the skater's 24 physical bodies' velocities
(positions are in the Skeleton block); which MotionGraph state is playing (the interfaces are stored raw, not decoded).

What a recording needs for the open items: a few Nate pops and a few tomahawk pops (also failed ones) in Easy; any spot.

## 13. Round 3 measurements (2026-11-22, user lead: "the animation of landing for a pop was too snappy compared to retail where its kinda like smooth")

Tools (session scratchpad `tools\`): `landcmp.py STEM FIRST RUN_DIR` (head / pelvis height over the deck and the pose change
rate of the 24 parts, TU3 part00..23 against a port replay with `--parts-trace`), `scan_flips.py` (every recording with part
columns: airs with the body-flip flag and what follows), `tick3.py` (TU3 | run | run, tick by tick), `tickcmp.py`,
`tu3cols.py` (any TU3 columns of a row range), `tu3cam.py`, `rowinfo.py`.

### 13.1 A replay must not start on tick 0 (open item 4 of section 11.4 was a harness artifact)

A cut whose first pad line is Y on tick 0 made the port run the opposite way after the get-off (164145 from row 518; the
"board turned 180 deg" of the 174824 replay was the same thing). The off-board stick is camera-relative (PlayerUI 82898D20)
and the port's camera rig has not settled behind the skater in the first ticks after a spawn. With a one-second lead-in
(cut from row 458, the standstill before row 518) the port follows TU3 through the get-off, sprint, air mount and the whole
line. RULE for tu3cmp.py: start the cut at least 60 rows before the first input.

### 13.2 Real Nate-style pops ARE on disk, with body parts (the "lost" Nate line is not the only source)

`scan_flips.py` lists 66 body-flip airs in the recordings of 2026-11-07..21 (the user's skater up to 11-21 17:21). The
replayable one: tu3-20261115-164145 from row 458 (University spawn standstill 308.682,74.088,-438.965 yaw -63.29; speed
glitch mount, then a body-flip air, pops out of body-flip / dark-catch landings up to 1.78 m). Others with a standstill:
tu3-20261115-145454 row 698, tu3-20261115-101755 row 223. Rows are in `runs\scan_flips.txt`.

MEASURED, tu3-20261115-164145 rows 458..1300, user's skater (k = row - 458; air ticks / deck rise):

| take-off k | TU3 | old order (`--host-air-reckoning-order`, = playtest 903107) | new order (845709) |
| --- | --- | --- | --- |
| 257 body-flip air | 66 / 1.49 | 66 / 1.46 | 66 / 1.49 |
| 333 pop out of that landing | 46 / 0.47 | 45 / 0.46 | 45 / 0.46 |
| 387 dark catch pop | 67 / 1.70 (103>200>201) | 66 / 1.66 (103>201) | 66 / 1.67 (103>201) |
| 517 laser flip dark catch + back flip | 71 / 1.78 | 70 / 1.73 | **BAIL 3 ticks after take-off** |
| 604, 659, 710, 763 | 46 / 0.51, 41 / 0.49, 42 / 0.44, 42 / 0.47 | 46 / 0.51, 41 / 0.50, 42 / 0.45, 42 / 0.47 | not reached |

(First reading: "845709 bails on a real pop that 903107 lands, so the round 1 change is not right". WRONG, see 13.4: the
port's line had drifted onto a kerb the real run never touched.)

What each order gets right (same recording):
- mid-air and landing of the body-flip air k 257: the new order is on TU3 (pitch within 0.6 deg from k 260 on; on the last
  air tick pitch 3.1 / roll -7.6 against TU3 3.4 / -8.1), the old order lags (yaw up to 10 deg, last air tick pitch 6.7 /
  roll -10.9).
- take-off k 517 (flip request Processed2468 0x50 on k 518, the second KnownAir tick; 2476 bit 26 on k 519, both on the same
  ticks in TU3 and in the port): TU3 pitch / roll k 518..521 -46.2 / -2.0, -45.9 / -1.5, -41.5 / 3.4, -35.0 / 13.1; old
  -48.1 / -3.9, -47.2 / -3.7, -41.9 / 0.8, -34.7 / 10.4 (follows); new -47.9 / -3.7, -48.8 / -5.0, then on port tick 520 a
  board contact (`WIPEOUT_CHECK ... board 1 wheels 0 closing xz 4.6`, limit 3.1 x 0.5 with the flip flag) -> request 2 ->
  WipeoutGround. TU3's own wipeout fields (wo_cframes 3 3 2 1 0 from row 975) say its board touched on k 517 and k 518 and not
  after; the port (both orders) reports no board contact on ticks 517..519.
- Both orders pitch 2 deg more than TU3 on k 517 / 518 already (-43.5 / -48 against -41.6 / -46.2), before any flip.
(Resolved in 13.4: no wrong-way turn; the two orders differ by 1-2 deg of board pose on that tick and one of them meets a kerb.)

### 13.3 The landing blend itself

- User's skater, tu3-20261112-134349 (8 pop landings, among them landings into the nose manual and one `Land.Normal.Straight`):
  pose change rate after touchdown TU3 82.1 mm / tick, port 81.9 (mean of the first 6 ticks over the 8 landings); head and
  pelvis heights over the deck within 2 cm (the port's head 1-2 cm lower on the plain landing). No snap there.
- Default skater, tu3-20261121-172402 rows 2505.., the landing after the air mount (BS grab mount, PhysicsAir 200, k 140..145):
  the board is on TU3 tick for tick, but from the first PhysicsAir tick TU3's upper body bends lower and stays down: head
  over the deck TU3 0.72 -> 0.69 (k 143..153) against the port's 0.80 -> 0.86; hand +30 cm, pelvis +4 cm in the port 8 ticks
  after touchdown; legs equal. Same in the port with the style name on or off.
  Cause (IDA, Sonnet agent, dumps natepop-dig\bit26a..i; RECOVERED unless marked): TU3 Processed2484 bit 26 is on for exactly
  those ticks (k 140..149). It is PhysOut_Collision byte 0xD7 (Update1 82DB4290) = SkeletonCollision +0xFE7 = "mUnrideableContact
  < 1": a timer (+0xFB8, decremented each SkeletonCollision::Update 82BD4A30) that is reloaded to a tuning time T
  (GlobalAttributeCollection +0x10C -> +4 -> +0xD8, value not read yet) when Skeleton::UpdatePostPhysics is called with its
  bool set, which Update4_PostEngineAdjust 82DB6D5C..6D90 computes as `[Player+0x734]+0x1C0 == 1` AND SkateboardBody+0x364 (the
  any-part-in-contact count) != 0, and by some contact-spy entries. While it runs, SkeletonDrives::Update 82BEB488 scales the
  bone drives of masked bones by `(1 - w) * mUnrideableContact + w` (per-bone w in SkeletonBody) and sets their drive flags 3:
  the body goes soft and sinks. INFERRED: `[Player+0x734]+0x1C0 == 1` is the PhysicsAir case (the bit starts on the first 200
  tick). The port has none of this (it never produces the bit). NOT IMPLEMENTED YET: needs T, the bone weights, the
  identity of Player+0x734, the contact-loop condition.
  This softening does not run on ordinary KnownAir pop landings (2484 is 0 around the landings of 134349), so it explains
  landings out of PhysicsAir (air mounts, drops, 103>200 pops), not every pop landing.

### 13.4 The new order's bail at k 517 is a real kerb, not a defect (MEASURED; corrects what this section said before)

WITHDRAWN: "the tail sinks 3 cm into the ground" and "a garbage contact normal". Both were misreadings of the
`--contact-trace` rows. What the rows say, with the fix-up diagnostic `SKATE3_WORLD_FIXUP_TRACE=1` (src/world_contacts.cpp:
prints accepted world contacts whose normal is off their triangle's or whose triangle is steep):
- By this pop the port's line is about 6 m beside TU3's (k 500: TU3 223.86, -394.88; port 220.96, -400.11; headings -90.6
  and -92.6 deg after the off-board run and three airs). Both ride towards the same drop (TU3 lands 2.0 m lower), but TU3
  takes off about 1.2 m before the edge and the port exactly on it.
- At the port's spot the flat top (y 69.996) ends in a 17 cm vertical face: triangle (215.992, 69.996, -400.493),
  (215.992, 69.83, -400.493), (216.958, 69.996, -400.752), normal (0.259, 0, 0.966). On port tick 520 the deck's tail meets
  that face: fix-up path `face` / `edge`, normal along the face normal, impulse 0.62; closing velocity 4.6 m/s against
  the limit 3.1 x 0.5 -> request 2 -> wipeout. On ticks 518 / 519 the tail is 3-4 cm ABOVE the sloped face next to it (the
  "below 69.996" readings were heights over a face that falls away, not penetration).
- With the old order the board is 1.6 deg less pitched on that tick and clears the kerb.
So this is a legitimate bail for that spot, reached because the replay drifted, and it says nothing about which order is
right. What does: the skater's body (pelvis -> head lean, `leancmp.py`) is on TU3 only with the NEW order, in the air
(k 262..268: 52.0 / 46.5 / 42.8 deg against TU3 51.9 / 46.5 / 42.8; old 52.7 / 48.6 / 45.3) and at this take-off (k 518 / 519:
TU3 48.5 / 49.1, new 49.0 / 49.5, old 49.5 / 50.2), and so are the board's air and landing angles (13.2). The order stays.
TU3's board contact on k 517 / 518 (wo_cframes) is at TU3's own spot (flat ground under the tail) and is not comparable.
Lesson for replays: after an off-board stretch (camera-relative stick) positions drift by metres; compare a pop's
contacts with TU3's only where the positions still agree.

### 13.5 The mod records the softening objects too

Blocks added to the mod's defaults (commit after this section): `skelcollision` (Skeleton +0x1930 -> +0xA0, 0x1000 bytes:
timer +0xFB8, mUnrideableContact +0xFBC, +0xFE7), `skelbody` (Skeleton +0x1930), `p734` (Player +0x734, whose +0x1C0 == 1 is
half of the request). Checked in the real game (stand-in, hidden): the timer counts down 1 / 60 a tick and restarts at a
teleport, mUnrideableContact 1.0 while nothing softens. A recording with a landing out of PhysicsAir will show the reload
value T and the drive scaling inputs.

## 14. Fix: the body softens when the held board touches down (RECOVERED rule, MEASURED outcome)

User lead: "the animation of landing for a pop was too snappy compared to retail where its kinda like smooth".

TU3 (Update4_PostEngineAdjust 82DB6CF0, read in the listing, dumps natepop-dig\bit26i / bit26j):
```
82DB6D1C  Skateboard::UpdatePostPhysics            ; this tick's board contacts (SkateboardBody +0x364)
82DB6D5C  request = [Player+0x734]+0x1C0 == 1       ; SkateboardController (ctor 82D74DD8) state: 1 = held (HoldSkateboard 82D75370)
82DB6D84         && SkateboardBody+0x364 != 0       ; any board part in contact
82DB6DB8  Skeleton::UpdatePostPhysics(dt, request)  ; -> SkeletonCollision info +0x5A -> timer +0xFB8 = CollisionEffectTime
```
While the timer runs, mUnrideableContact (+0xFBC) = 1 - timer / CollisionEffectTime (physics_skeleton default, 0.16 s) is below
1 and SkeletonDrives::Update 82BEB488 runs the bone drives in the soft collision mode 3 with strength
(1 - c) * mUnrideableContact + c per bone, in EVERY physical state. Processed2484 bit 26 is that timer running (PhysOut_Collision
+0xD7, Update1 82DB4290).

The port had the timer, the weight and the soft drive mode (skeleton_feedback.hpp, src/skater_drives.cpp), but
- `ci.request_partial_ragdoll = false; // HOST: no skateboard controller partial request` (wipeout_owner.hpp), and
- the on-board drive update passed full strength always (`target_clip_skater`: `update_animation(drives, false, 1.0)`).
Fixed: the request is `SkateboardController +448 == 1 && board part contact count != 0` (the port's `offboard->fields.state_448`
and `board_ground.part_contact_count`, both of this tick, after the board's post-physics as in TU3), and the on-board drive
update passes `feedback.drive_weight`. `--host-no-partial-request` = the old behaviour (no request, full strength on board).
`--wipeout-trace` prints `SOFTEN tick ...` (controller state, board contacts, request, timer, weight).

MEASURED against TU3 (hidden replays, new air order):
- When it fires. tu3-20261112-134349: TU3's flag runs rows 276 (22 ticks) and 990 (29 ticks), both get-offs; the port's
  softening runs start on the same ticks with the same lengths (22 and 29). tu3-20261121-172402: get-off k 21 and air mount
  k 140 (10 ticks), same ticks in the port. tu3-20261115-164145: air mount k 191 (10 ticks) the same; the get-off 4 ticks
  earlier in the port (its 103 -> 500 is 3 ticks early in that replay).
- What it does (head / pelvis height over the deck, `landcmp.py`, default skater, air mount landing of 172402, ticks
  relative to touchdown; two runs of the fixed build, see the note under the table):

  | tick | TU3 | port before | port after, run 1 | port after, run 2 |
  | --- | --- | --- | --- | --- |
  | -2 | 0.719 / 0.458 | 0.804 / 0.458 | 0.718 / 0.458 | 0.719 / 0.458 |
  | +0 | 0.712 / 0.394 | 0.788 / 0.422 | 0.718 / 0.400 | 0.719 / 0.401 |
  | +3 | 0.756 / 0.370 | 0.838 / 0.441 | 0.766 / 0.375 | 0.797 / 0.400 |
  | +7 | 0.686 / 0.392 | 0.847 / 0.440 | 0.691 / 0.395 | 0.783 / 0.400 |
  | +12 | 0.712 / 0.441 | 0.878 / 0.497 | 0.715 / 0.444 | 0.822 / 0.461 |
  | +20 | 0.874 / 0.503 | 0.973 / 0.586 | 0.877 / 0.506 | 0.925 / 0.561 |

  Pose change in the first six ticks after touchdown: TU3 66.4 mm / tick, before 40.3, after 65.9 (run 1) / 64.3 (run 2).
  Up to touchdown both runs are on TU3 to the millimetre. After it the landing clip is one of five drawn at random
  (`ChooseRandomLanding numlandings="5"` on `Land.Normal.Sketchy`): run 1 drew one that stays on TU3 within 1 cm, run 2
  another (4-11 cm higher). Run 1 was a build whose weight started at 0 for the first tick of the run (fixed: `drive_weight`
  now starts at 1 as SkeletonCollision's does), which is the only difference between the two builds and moved the draw.
  Same landing with the user's skater (164145): on TU3 from 3 ticks before to 2 after touchdown (0.572 / 0.572,
  0.567 / 0.569, 0.634 / 0.655), then another variant of `Land.Normal.Straight` (one of three).
- Replays follow TU3 further. 134349 (user's skater): 11 airs in a row on TU3's take-off ticks (14 in run 1; before the
  fix 8), the second get-off / mount now included. 164145 (new order): all eight airs, 66 / 1.49, 45 / 0.46, 67 / 1.69,
  70 / 1.76, 46 / 0.51, 41 / 0.49, 42 / 0.45, 42 / 0.48 against TU3 66 / 1.49, 46 / 0.47, 67 / 1.70, 71 / 1.78, 46 / 0.51,
  41 / 0.49, 42 / 0.44, 42 / 0.47 (run 1; run 2: 66 / 1.49, 45 / 0.46, 67 / 1.68, 70 / 1.88, 45 / 0.47, 41 / 0.50, 42 / 0.45,
  42 / 0.48, the last one 103>200>201 as in TU3). The kerb of 13.4 is not met on either line; the fourth air leaves from
  the edge of the drop, so its deck rise moves by 10 cm with centimetres of take-off position.
- A third recording, tu3-20261115-145454 from row 698 (user's skater, only 22 rows of standstill before the first input):
  seven airs in a row on TU3's take-off ticks, 5 / -0.06 (mount), 63 / 1.22, 70 / 1.40, 66 / 1.35, 46 / 0.52, 65 / 1.54 (out of
  a Bean Plant, 602 > 201), 46 / 0.41 against TU3 5 / -0.06, 64 / 1.24, 70 / 1.39, 65 / 1.38, 46 / 0.52, 65 / 1.55, 46 / 0.41; the
  mount's softening on TU3's ticks (11 ticks from k 156). OPEN, seen in this one and in 164145: the port's get-off reaches
  BipedGround 3-5 ticks before TU3's (103 -> 500), so its get-off softening starts that much earlier and ends on TU3's tick;
  in 134349 and 172402 the get-off is on TU3's tick.
- The Nate pop test line (no get-off, no mount) is unchanged: 103 x4, 61 ticks, 1.57 m with the fix on and with
  `--host-no-partial-request`.
- On-board side effect to know: a body contact while riding (a bump) also softens the drives now, as in TU3. One such
  event in the replays (164145 tick 837, `RidingIdle.Bumped`); TU3 has one in 15767 rows of that recording (row 4322).
- `ctest -C Release -j 4`: 221 / 221.

- The get-off itself (134349, softening k 21..42; pelvis -> head lean in degrees, TU3 / before / after): k 24 46.6 / 48.3 /
  46.6, k 27 57.5 / 55.7 / 57.6, k 30 60.4 / 58.2 / 60.5, k 33 57.6 / 53.6 / 57.7, k 36 46.1 / 43.3 / 46.0, k 39 33.3 / 34.5 /
  33.1: within 0.2 deg of TU3 through the whole get-off, before up to 4 deg off.

Where a player sees it: every time the skater steps off the board, jumps onto it (run-jump mount, the speed-glitch
start), and on bumps. A plain pop landing (KnownAir, board under the feet) does not use it and already matched (13.3).

### 14.1 Tester build 482184 (replaces 845709)

`.TESTING BUILDS/pop_skate_3_test.exe`, build id 482184: the branch at commit a46c0a69 (KnownAir reckoning order, the
softening above, the title update copy fix). Playtest preset built in `.TESTING BUILDS\builds\nate-pop-playtest`, packed by
tools/make_playtest.py (random id). Drop-in check (hidden; a stand-in playtest folder in the session scratchpad made with the
main checkout's 903107 program, `max_fps = 123` written into its config.ini; deleted afterwards): the exe starts as build
482184 on that folder's gamedata/iso.txt, title update, profile and config.ini (max_fps 123), no prompt, empty stderr; 600
frames, then the scripted push / ollie / kickflip run (600 ticks, a 44-tick ollie, no bail), clean shutdowns; `skate 3.exe`
(903107) starts clean after it and the pop exe again after that.

## 15. The snap when a body-flip air lands into the manual (MEASURED here; FIXED in section 16, which also corrects the INFERRED cause below)

This is the landing before a Nate pop, and it is where the port really is "snappy". tu3-20261115-145454 from row 698 (user's
skater), the air that leaves at k 225 (body flip, dark catch) and lands into the nose manual; published centre of mass
(Processed592) over the deck, per tick (`comland.py`; the port registers the landing one tick earlier, k 288 against k 289):

| k | TU3 state | TU3 COM over deck | TU3 COM vy | port state | port COM over deck | port COM vy |
| --- | --- | --- | --- | --- | --- | --- |
| 287 | 201 | 1.036 | -6.85 | 201 | 1.027 | -6.91 |
| 288 | 201 (board down) | 0.979 | -7.04 | 100 | 0.915 | -7.09 |
| 289 | 100 | 0.863 | -7.22 | 100 | 0.728 | -11.68 |
| 290 | 100 | 0.803 | -3.92 | 100 | 0.780 | +2.75 |
| 291 | 100 | 0.742 | -4.09 | 100 | 0.738 | -2.81 |
| 292 | 100 | 0.700 | -3.02 | 100 | 0.710 | -1.99 |
| 294 | 100 | 0.617 | -2.52 | 100 | 0.671 | -1.68 |

TU3's COM keeps its fall speed through touchdown and then slows over several ticks (the root sinks below the board:
root_y - deck_y 0.00, -0.07, -0.17, -0.24, -0.29, -0.32, -0.34 from k 287); the port's COM drops 19 cm in its second ground
tick and comes back up 5 cm. Body parts (`landcmp.py`): pose change peak 178 mm / tick against TU3's 102; head over the
deck -21 cm in one tick. Same total compression, done in one tick instead of six.
INFERRED place to look: the root / COM hand-over from the KnownAir root (COM on the trajectory, Skeleton::UpdateKnownAir
82BDE600 / 82BDE7B8) to the ground root (UpdateRootTransforms 82BE0318, the COM lift, the landing adjust Skeleton16516:
`roots`, `com_lift`, `landing_adjust` in main.cpp / skeleton_root.hpp). TU3 carries the sink over the landing; the port
seems to start the ground root from the board again. The same recording's other landings: plain and spin landings on TU3
(111 / 113 and 120 / 122 mm / tick peaks), manual landings one tick early or late (63 for 64, 66 for 65 ticks of air).
Also open from this round: the port's get-off reaches BipedGround 3-5 ticks early in two of four recordings.

## 16. Fix: the landing tick's root uses the board prediction taken AFTER the landing's Enter (RECOVERED rule, MEASURED outcome)

User, 2026-11-22: "Yes, fix it" (the snap of section 15). The cause is not the hand-over section 15 guessed at; the landing
adjust spring (UpdateLandingAdjust 82BD9028, `landing_adjust`) was already right. It is the ORDER of one read.

**TU3** (dumps `research/private/tu3/symbols/natepop-dig/land1/raw.txt`):
- The Player's per-tick calls: slot 9 Update2_SystemLogic 82DB5FA8 selects the state (SetPhysicsState: old Exit, new
  Enter); slot 10 PreState 82DB6050 calls the state's virtual +24, `PhysicsState::PredictFutureOfDeck` 82D2D860 = the deck
  part's transform (SkateboardBody part 6) with its translation + that part's body LIVE linear velocity (body +32) x
  Processed2604, stores the translation at Skeleton16112 and sets Skeleton16416; slots 11 / 12 run the state's Update +8 / +12.
  PhysicsGround's +12 (82D37F38) calls the ground skeleton update 82BDF530 -> UpdateRootTransforms 82BE0318, which places
  the root on Skeleton16112 (or, with 16416 clear, on the same live velocity x dt).
- A landing's Enter changes that velocity first: PhysicsGround::Enter 82D37538 calls RemoveVelIntoGroundForManual 82D37960
  when the previous category is not 100 (Balance != 0: the part 6 body, and the wheel bodies in contact, lose their velocity
  along Processed464), and KnownAir::Exit 82D35920 calls RestoreVelocity 82D35998 when the new state is 100.

**The port** took the prediction in `update_roots` BEFORE the selection, so on a landing tick the root sat on
deck + (the fall speed the board still carried) x dt: through the ground by up to 11.6 cm at 7 m/s. One tick later the
board's speed is gone and the root comes back up. A plain landing has both trucks down and no fall speed left in the deck
body, so it never showed; a landing into a MANUAL has (the deck still pitches about the wheels that touched), which is
why every manual landing dipped: the "snappy" landing. The body-flip one of section 15 is just the fastest fall.

**Change** (main.cpp, the landing branch after `set_state`): on a tick that selects a ground state from a non-ground
skeleton state, `roots = roots_before_update; update_roots(out, false)` again, now on the velocity the Enter left; the
heading handling is unchanged (the stored heading is still re-derived afterwards, the OPEN item about the landing tick's
re-derivation stands). `--host-landing-root` = the old order.

**Outcome** (hidden replays, user's skater, `rootsum.py`: change of the root height on the landing tick / the tick after,
in cm, and the head's height over the deck on the landing tick; `--host-landing-root` against the fix):

tu3-20261115-145454 from row 698:

| landing | TU3 | before | after | kind |
| --- | --- | --- | --- | --- |
| 2 (body flip) | -9.9 / -8.1, 1.260 | -21.5 / +3.1, 1.185 | -9.9 / -8.4, 1.301 | nose manual |
| 3 | +3.9 / +0.5, 0.727 | -3.1 / +7.9, 0.650 | +4.3 / +0.5, 0.724 | nose manual |
| 4 | -3.5 / +3.5, 0.729 | +1.7 / +4.9, 0.709 | +4.5 / +2.1, 0.738 | tail manual (port lands a tick late) |
| 6 | -1.1 / -1.6, 0.728 | -8.9 / +7.5, 0.643 | 0.0 / -1.3, 0.731 | nose manual |
| 7 | -1.2 / -0.8, 0.777 | -6.7 / +4.7, 0.727 | -1.1 / -0.9, 0.784 | nose manual |
| 1, 5 | -3.9 / +0.5, -3.5 / +2.0 | -3.2 / +0.7, -2.7 / +1.7 | the same | plain (BLEND_LAND, B_LAND_NICE) |

tu3-20261115-164145 from row 458 (the Nate-style pops):

| landing | TU3 | before | after | kind |
| --- | --- | --- | --- | --- |
| 2 | -9.7 / -9.5, 1.094 | -22.3 / +3.5, 0.968 | -9.6 / -9.2, 1.095 | nose manual |
| 3 | -5.0 / -4.2, 1.105 | -11.0 / +0.8, 1.090 | -4.8 / -5.4, 1.152 | nose manual |
| 5 | +8.7 / +0.6, 0.723 | -0.6 / +6.7, 0.657 | +5.5 / +0.6, 0.718 | nose manual |
| 6 | -0.5 / -0.4, 0.817 | -8.1 / +5.8, 0.760 | -1.8 / -0.5, 0.823 | nose manual |
| 7 | -4.6 / -2.8, 1.097 | -7.8 / +0.3, 1.082 | -4.6 / -3.0, 1.114 | nose manual |
| 8 | -4.4 / -3.4, 1.178 | -8.2 / +0.4, 1.145 | -4.4 / -3.4, 1.183 | nose manual |
| 1, 4, 9 | plain | unchanged | unchanged | BLEND_LAND, B_LAND_NICE |

tu3-20261112-134349 from row 255: manual landings 2, 3, 5, 7: TU3 -5.1 / -4.3, -1.6 / -0.9, -5.0 / -3.9, -5.1 / -4.2; before
-6.7 / -2.5, -8.4 / +5.6, -9.1 / +0.3, -10.1 / +0.9; after -5.1 / -4.1, -1.7 / -1.1, -5.0 / -3.8, -5.1 / -4.1 (heads within
1 cm of TU3, before 2 to 6 cm low).

- Body parts (`landcmp.py`, 145454): peak pose change per landing TU3 111 102 51 121 120 267 133 mm / tick, before
  113 178 80 57 122 264 132, after 113 84 46 47 120 265 133. The centre of mass over the deck on the body-flip landing
  (end of step, from the landing tick): TU3 0.797 0.735 0.692 0.655 0.614, before 0.721 0.774 0.733 0.704 0.684, after
  0.836 0.774 0.733 0.704 0.684 (steps -7.9 -7.0 -4.7 -3.3 against TU3's -6.5 -6.8 -5.0 -4.5; before -19.5 +4.6).
  What is left there is the start height: TU3's board is stopped half way through its first-contact step (the root is
  7 cm below the deck when the landing starts), the port's reached the ground at the end of a step (1.5 cm), so the
  spring starts 5 cm higher; that is where in the step the board met the ground, not a rule.
- Airs are unchanged by it: 145454 5 / 63 / 70 / 66 / 46 / 65 / 46 as before; 164145 66 / 1.49, 45 / 0.46, 67 / 1.68,
  70 / 1.88, 45 / 0.47, 41 / 0.50, 42 / 0.45, 42 / 0.48 as before; the Nate pop test line 103 x4, 61 ticks, 1.57 m with the
  fix and with `--host-landing-root`. 134349: ten airs on TU3's ticks, then one two ticks short (k 862) and one pop
  missed, then seven more on TU3's ticks (run-to-run spread as in section 14).

Correction to 13.3 / the round 3 report: "plain pop landings already match" was true of the plain ones only. Every
landing into a manual had this dip (2 to 13 cm for one tick), and a Nate pop is always preceded by one.

### 16.1 Tester build 654786 (replaces 482184)

`.TESTING BUILDS/pop_skate_3_test.exe`, build id 654786 (101,424,586 bytes, SHA256 25931621292D70C420C8DF867850C0D4C43B1214BF0FB974250C9F12FEA3B504): the branch at
commit 43622d76 (KnownAir reckoning order, the softening of section 14, the landing root of section 16, the title update
copy fix). Playtest preset built in `.TESTING BUILDS\builds\nate-pop-playtest`, packed by tools/make_playtest.py (random
id). `ctest -C Release -j 4` on the game-preset build: 221 / 221. Drop-in check (hidden; a stand-in playtest folder in the
session scratchpad made with the main checkout's 903107 program, `max_fps = 123` written into its config.ini; deleted
afterwards): the exe starts as build 654786 on that folder's gamedata/iso.txt, title update, profile and config.ini
(max_fps 123), no prompt, empty stderr; 600 frames, then the scripted push / ollie / kickflip run (600 ticks, a 44-tick
ollie, no bail), clean shutdowns; `skate 3.exe` (903107) starts clean after it and the pop exe again after that.

Still open after this round: the Nate test line 61 ticks / 1.57 m against TU3's 60 / 1.72 (lost recording); some airs land
a tick early or late (63 for 64, 66 for 65: the board reaches the ground a tick apart), which moves the landing spring's
start height by up to 5 cm; the landing tick's heading re-derivation (the OPEN note at the landing branch in main.cpp);
the port's get-off reaches BipedGround 3-5 ticks early in two of four recordings; no real-game recording made with the
block-recording mod exists yet.

## 17. Airs that land a tick early or late (user, 2026-11-22: "Yes, dig in")

Checkpoint while working (numbers below are MEASURED; the fix is in the tree, its outcome follows in 17.3).

### 17.1 What the tick-off airs are

`airerr.py` (scratchpad): per air, the port's deck / centre of mass against TU3's at the same tick. In 134349 the first
seven pops (positions within 3-90 cm of TU3's) are within 1 cm all the way and their launch speeds within 0.02 m/s. Of 22
airs in three recordings 15 have TU3's length, 7 are one tick off (4 early, 3 late). Parabola fits of the centre of mass
(`fitair.py`) on 145454: the apex heights agree within 2 mm in four of six airs; the two exceptions are 1.0-1.3 cm low.
The air that lands a tick LATE (take-off k 466, a nollie laser flip out of a nose manual, 66 ticks for 65) has the same
apex 0.4 tick later: the whole parabola is delayed, because the pop itself is.

### 17.2 Cause of the late one: the ground reckoning read the previous tick's Balance (RECOVERED order, MEASURED)

- Tick by tick (TU3 | port, deck y and pitch): k 462 70.140 / -13.2 | 70.139 / -12.0; k 463 70.141 / -14.7 | 70.124 / -13.5;
  k 464 70.162 / -21.4 | 70.140 / -18.9. The port's deck centre sinks 1.5 cm more on k 463 and comes back.
- Port contact trace + `SKATE3_WORLD_GATE_TRACE=1` (new HOST diagnostic in src/world_contacts.cpp: every world pair query
  with a gap under 3 cm, and swept-box misses): the front wheels leave the ground by 5 mm in step 462 (rising 0.26 m/s),
  the swept query box (82777E70: no padding, only the linear step) then misses the ground triangle by 0.8 / 2.2 mm in
  step 463, no contact row exists, the hook drive takes the wheels 1.2 / 1.7 cm THROUGH the ground, and step 464 pushes
  them out. (The pair gate itself has 5 cm of padding, MaximumSeparatingDistance 0.5 m; it is never reached.)
- Why the wheels lift: the animated board target. TU3's recording holds it (`target_z*` = Processed +0x20, the board
  target's Z axis) and the animation-space board part (`skel_board_zy` = Skeleton12660). The animation is identical in
  both (Z.y equal to six digits every tick). The world targets are not: TU3 Z.y k 460 -0.5099 (animation -0.4811), k 461
  -0.3833 (-0.3109), k 462 -0.2414 (-0.1565), k 463 -0.3523 (-0.2869); port k 460 = the animation (root level), k 461
  -0.3422, k 462 -0.1886, k 463 -0.3150. So TU3's reckoning frame leans 1.9 deg nose-down on k 460 and 4.4 deg from
  k 461; the port's 0 on k 460 and 1.9 deg from k 461 (its `reckoning Z` -0.0332).
- The lean is GroundOrientation::update's deck term: with two or more wheels down and Processed2720 Balance == 0 the up
  target blends towards the deck's up by DeckAngleUsageVsSpeed. In a manual Balance != 0, so the frame is level; the
  take-off clip's first tick (k 460, still PhysicsGround) clears Balance. TU3's tick is graphs -> ProcessInput
  (ProcessAnimAttributes 82BDA0D0: THIS tick's attributes) -> selection -> the state's Update (the reckoning). The port's
  GraphSkater::tick ran the reckoning before the graph, on `pa` = the previous tick's attributes: the first lean step
  came a tick late, and the second never (the wheels had left the ground by then).

### 17.3 Fix A (in the tree): the ground reckoning redone on this tick's attributes; outcome on 145454

graph_skater.cpp: after the graph tick's attributes are known, the ground update is redone from the state before it when
Balance changed to / from zero or the coffin flag changed (`--host-reckoning-attributes` = old). MEASURED, 145454:
- The pop out of the nose manual (k 461..466), TU3 | port, deck y / pitch: 70.150 / -16.3 | 70.150 / -16.3; 70.140 / -13.2 |
  70.140 / -13.1; 70.141 / -14.7 | 70.140 / -14.6; 70.162 / -21.4 | 70.162 / -21.3; 70.211 / -32.1 | 70.211 / -32.1;
  70.257 / -38.7 | 70.258 / -38.8 (roll equal to 0.1 deg too). Port reckoning Z.y k 460..464: -0.0332 -0.0771 -0.0878 -0.0735
  -0.0912 against TU3's implied -0.033 -0.076 -0.087 -0.073 -0.092.
- That air: 65 ticks / 1.38 m (TU3 65 / 1.38; before 66 / 1.35), deck within 0.5 cm of TU3 all the way (before 2.2-4.4 cm).
- `tiltcmp.py` (scratchpad; the root's lean = world board target Z.y - animation board Z.y, TU3 from `target_zy` /
  `skel_board_zy`, the port from BOARD_FRAME lines): mean |difference| over 282 on-board ticks 0.0037 -> 0.0026; the three
  pop starts (k 460, 550, 775) no longer differ.
- SIDE EFFECT, not understood as a defect: the Nate test line (`mate_control`, the lost recording's pad) no longer reaches its
  Nate pop. The two runs part at row 337: one push adds 0.58 m/s instead of 0.21 (4.565 -> 5.144 against 4.615 -> 4.820; the
  speeds before it differ by 0.05 m/s), the dark-catch spin then lands the board the other way round. Before the change the
  run was still on TU3's line at tick 507 (animation Z.y equal to TU3's to six digits), so the old order kept that line
  for the wrong reason or the push has a threshold near 4.6 m/s. The line cannot be used as a regression any more; the
  recordings with TU3 data are the reference (164145 has real board-first pops: take-off k 387 and k 763).

### 17.4 Second difference, MEASURED: the first ground reckoning update comes one tick late after every landing

`tiltcmp.py` after Fix A, the ticks after each landing (TU3 | port): k 417..420 +0.0749 +0.0531 +0.0367 +0.0217 | +0.1075
+0.0742 +0.0521 +0.0359; k 531..535 +0.1042 +0.0716 +0.0487 +0.0284 +0.0135 | +0.1301 +0.0998 +0.0692 +0.0473 +0.0281;
k 715..718 the same pattern. The port's value on tick k is TU3's on tick k - 1. Cause (RECOVERED order): TU3 selects
PhysicsGround in the tick the air ends, KnownAir::Exit 82D35920 runs ResetFlipping and PhysicsGround's Update runs the
ground reckoning in that tick; the port's graph tick runs the reckoning of the state the tick STARTED in, so the Exit
resets and the first ground update happen one tick later. A pop three or four ticks after a landing (the Nate pop)
starts from a lean 1-2 deg larger than TU3's.
Fix B (being tested): `GraphSkater::apply_ground_entry_reckoning`, called by main.cpp after a selection that leaves 200 /
201 for a ground state. First try (the reckoning alone) bailed the body-flip landing at k 288: the root's heading
alignment is still the air one for that tick. TU3's landing tick also re-derives the heading (82BDF530 sets Skeleton16417,
82BE0318 re-derives); the OPEN note in main.cpp records the mirror image (re-derivation without the ground reckoning also
bails). Second try: both together (`update_roots(out, true)`), `--host-landing-reckoning` = old.

### 17.5 Fix B (in the tree): the landing tick runs the ground reckoning and the heading re-derivation together

`GraphSkater::apply_ground_entry_reckoning` (KnownAir Exit's resets, the ground Enter's spin reset, one ground update on
this graph tick's input and this tick's attributes) + main.cpp's landing branch: after a selection that leaves 200 / 201
for a ground state the root is `update_roots(out, true)` on that reckoning (TU3's 82BDF530: Skeleton16417 set, 82BE0318
re-derives the heading from the board heading alone). Either half alone bails the body-flip landing (the root turns
against the body for one tick); together they land. This closes the OPEN note that stood at the landing branch.
`--host-landing-reckoning` = old. MEASURED (`tiltcmp.py`, mean |lean difference| to TU3 over the on-board ticks):

| recording | before | fix A | fix A + B |
| --- | --- | --- | --- |
| 145454 (282 ticks) | 0.0037, 37 ticks over 0.01 | 0.0026, 27 | 0.0010, 8 |
| 164145 (first 201 ticks) | 0.0052, 45 | 0.0039, 36 | 0.0018, 14 |

- 145454 airs with A + B: 5 / 63 / 70 / 65 / 46 / 65 / 46 against TU3 5 / 64 / 70 / 65 / 46 / 65 / 46 (before 66 for the
  fourth); the deck within 0.5 cm of TU3 through the 70, 65 (k 466) and both 46-tick airs.
- 164145: 66 / 45 / 66 against TU3 66 / 46 / 67, then the replay (6 m beside TU3's line by now) lands its fourth air on a
  ledge and leaves the line.
- What is left in the lean (164145 k 381..386, the board-first pop three ticks after a landing): the port's deck term
  starts two ticks before TU3's (port lean 0.057 0.073 0.073 0.071, TU3 0.032 0.028 0.042 0.047). `SKATE3_RECKONING_TRACE=1`
  (new HOST diagnostic, one RECKON line per ground update) shows the port with 2 wheels down and Balance 0 from k 380;
  TU3's Processed2472 bit 24 is clear on k 381 / 382 and set again from 383, the tick its lean starts to rise. INFERRED:
  TU3 counts one wheel there. Not fixed.

### 17.6 The Nate test line under A + B

The whole line no longer reaches the pop (17.3: a push 180 ticks earlier lands differently), so the pop itself was
tested with the new order switched on at tick 500 only (`--nate-new-from 500`, HOST diagnostic; the landing is tick 507):

| | TU3 | old order | A + B from tick 500 |
| --- | --- | --- | --- |
| 103 ticks, path | 4, 103 > 200 > 201 | 4, 103 > 200 > 201 | 4, 103 > 200 > 201 |
| ticks in the air | 60 | 61 | 60 |
| deck rise | 1.72 m | 1.57 | 1.53 |

Fix A alone changes nothing there; Fix B gives the 60. The height against TU3 stays open.

Board pitch through that pop (TU3 ticks 511..515): TU3 26.8 37.8 48.7 55.3 58.3; old order 27.6 39.3 50.7 57.1 58.6; A + B
27.5 38.8 49.9 56.2 57.6 (largest error 2.0 -> 1.2 deg).

Flick timing sweep on the line (`sweep.py --clean`, the user's skater; flick tick: air ticks / deck rise), old order | A + B
from tick 500: 509 56 / 0.98 | 55 / 0.94; 510 59 / 1.06 | 57 / 1.01; 511 57 / 0.98 | 56 / 0.93; 512 55 / 0.91 | 50 / 0.73;
513 48 / 0.71 | 48 / 0.69; 508 and 514..516 ordinary pops, the same in both. The window is the same five ticks; the pops are
1-5 ticks shorter and 2-18 cm lower. So with B the port's Nate pop is closer to TU3 in air time and board angle and
4 cm further from its height at the one known point (1.53 against 1.57, TU3 1.72). The height is the open item it was
before (INFERRED place: the PhysicsAir -> KnownAir launch, whose start velocity is the deck's).

### 17.7 What is still off after this round

- 145454 take-off k 225 (the first pop after a run-jump mount, 103 x9): launch 0.04 m/s low, apex 1.3 cm low, lands a tick
  early (63 for 64). 134349 k 862 is the same kind. Cause not found; needs the trajectory selector's values from TU3
  (the block-recording mod has them, no recording made with it exists).
- The pop three ticks after a landing (164145 k 381..386): the deck term two ticks early (17.5).
- Swept query box 82777E70 has no padding, so a wheel that hovers under 5 mm above the ground and is then driven down
  by the hook can pass through for a tick (17.2). It no longer happens in that pop; the box itself was not changed.
- New HOST diagnostics: `SKATE3_WORLD_GATE_TRACE=1`, `SKATE3_RECKONING_TRACE=1`, `--nate-new-from N`,
  `--host-reckoning-attributes`, `--host-landing-reckoning`; scratch tools airerr.py, tiltcmp.py, gateview.py, rundiff*.py.

### 17.8 Tester build 746978 (replaces 654786)

`.TESTING BUILDS/pop_skate_3_test.exe`, build id 746978 (101,430,730 bytes, SHA256 046C0C86DD3457FCEFD5A4D83511B256BB45BD7B1E877E02E9BEBE74D64B277C): the branch at
commit 82e31b3d (everything up to round 4 + fix A + fix B). `ctest -C Release -j 4` on the game-preset build: 221 / 221.
Drop-in check as before (hidden, a stand-in playtest folder in the scratchpad made with the main checkout's 903107
program, deleted afterwards): starts as build 746978 on that folder's iso.txt / title update / profile / config.ini
(max_fps 123), empty stderr, 600 frames, the scripted push / ollie / kickflip run (600 ticks, a 44-tick ollie, no bail),
clean shutdowns; `skate 3.exe` (903107) starts after it and the pop exe again after that.

## 18. The real Nate pop re-recorded, unattended (user, 2026-11-22: "Yes, dig in" to the height)

Checkpoint. The trace mod has an unattended mode now (`TU3_TRACE_AUTO=FILE` with `TU3_TRACE_NO_PAD=1`; tu3_trace.cpp):
button presses at session ticks (the menus), a pad script that starts once the skater stands still on the board, guest
words kept at given values (`poke` / `pokeptr`), and the process ends itself after the script. `run_hidden.ps1` on a
STAND-IN copy of the recomp (game / dlc as junctions, a copy of %APPDATA%\skate3) runs it with no window, no sound and no
controller. Two presses (Start at tick 198, A at tick 211, from the user's session tu3-20261121-172135) take the front end
to free skate; the stand-in's default save spawns at 356.46, 68.28, -262.30 (yaw 135.7), the skater stands on the board
from tick 301, the line starts on tick 467. The game runs about 166 ticks a second there; dt stays 1/60.

Recordings (with .blocks.bin), kept in `research/private/tu3/natepop-realrun/`:
- `default/tu3-20261122-200619`: the Nate line (`mate_control.txt`) with the save's default skater (style 3, posture 0,
  gestures 0 1 2 3, truck / wheel 0.7). TU3 does NOT nate-pop: 103 x5 -> 201, 42 ticks, wipeout.
- `poked/tu3-20261122-201415`: the same with the user's skater settings forced into the CAC record 8309A800 + 0x2000 and
  the player table [83067068] (style 0, posture 2, gestures 18 7 12 10, truck / wheel 0.3; the mod's skater line confirms
  them). TU3 DOES the Nate pop: lands row 975, 103 x4 from 979 (pitch 26.8), 200 at 983 (58.2), 201 at 984, 60 ticks:
  the lost recording's numbers. (Putting the port-made SKATER.P of the user's playtest profile into the stand-in save
  stalls the real game after the menu: not used.)

### 18.1 What the real Nate pop is, and the port against it (MEASURED, like for like)

The port replays `poked/tu3-20261122-201415` from row 400 (the skater has stood still since row 301) at the recording's
spawn with the user's skater (`profile_user`); `default/...200619` with the save the real run used. Airs (ticks / deck rise):

| | 1 | 2 | 3 | 4 | the Nate pop |
| --- | --- | --- | --- | --- | --- |
| TU3, user's skater settings | 45 / 0.46 | 52 / 1.36 | 47 / 0.45 | 52 / 1.43 | 103 x4 > 200 > 201, 60 / 1.48 |
| port, order of build 654786 | 46 / 0.46 | 52 / 1.39 | 47 / 0.46 | 52 / 1.42 | 103 x4 > 200 > 201, 66 / 1.72 |
| port, build 746978 (section 17) | 46 / 0.46 | 52 / 1.39 | 42 / 0.35 | 52 / 1.45 | 103 x4 > 200 > 201, 58 / 1.46 |
| port, tree after this section | 46 / 0.46 | 52 / 1.39 | 47 / 0.46 | 52 / 1.43 | 103 x4 > 200 > 201, 64 / 1.68 |

With the default skater TU3 ends the line 103 x5 > 201, 42 ticks, wipeout; the port does the same in every variant
(46 / 52 / 47 (TU3 45) / 52 / 42, bail).
- The "1.72 m" of the lost recording was another spot (the mate's marker, 10 m from the user's spawn). At this spot the
  real Nate pop is 1.48 m. THE PORT'S NATE POP WAS NEVER TOO LOW AGAINST A LIKE-FOR-LIKE RUN: build 654786 is 24 cm too
  high here and 6 ticks too long, 746978 is 2 cm / 2 ticks short.
- 746978 has a defect of its own (third air 42 / 0.35 for 47 / 0.45): section 17's fix B handed the landing tick's new
  reckoning to the whole tick. TU3 (blocks): Processed +544, the up vector the board physics reads, is constant through
  all ten phases of a tick and equals Reckoning +1152 at the END OF THE PREVIOUS TICK, on the ground and in the air
  (ticks 970..978 and 1000..1003 checked value for value). On the landing tick 975 it is still the air's (0, 1, 0), while
  Reckoning +1152 changes at phase 3 (the Exit's ResetFlipping: -0.393 0.809 0.437) and at phase 6 (the ground update:
  -0.382 0.826 0.415); tick 976 then reads that. With the new frame in the physics the board's roll on the landing tick
  of the second air was 10.7 deg for TU3's 14.1 (13.6 without).

### 18.2 Changes in the tree after 746978 (commit dbe5eef5; in tester build 498562)

- The landing tick's new reckoning goes to the root only (`update_roots(out, true)` on it); the heading and the flip /
  spin state, which live in the Reckoning object, are this tick's; the up vector for the physics is not.
- Processed544 is one update old everywhere: `published_up_544` / `live_up_544` in main.cpp game_owner_tick; the graph
  tick says whether it ran a ground update (`TickOutput::ground_reckoning_this_tick`), the KnownAir update and the landing
  tick publish theirs. `--host-processed-up` = no delay. `--nate-new-from N` gates it with the others.
- MEASURED with it: the real Nate line as in the table (all four ordinary airs on TU3, the Nate pop 64 / 1.68);
  tu3-20261115-145454: 5 / 64 / 70 / 66 / 46 / 66 / 46 against TU3 5 / 64 / 70 / 65 / 46 / 65 / 46 (the first pop after the
  run-jump mount is on TU3 now, launch error -0.042 -> -0.008 m/s; the pop out of the nose manual dips 0.8 cm on k 463
  again and lands a tick late; mean lean difference 0.0016, 746978's order 0.0010, before 0.0037).
- Neither build is right on every pop of the real line; the next cause is known (18.3). 746978's Nate pop number on
  that line (58 / 1.46) followed a third air that was five ticks short, so it started from another timing: not a
  reason to keep its landing order.

### 18.3 Next cause, MEASURED: the board's heading going into the dark-catch air before the Nate pop

Real Nate line, the fourth air (take-off k 523 after a nose-manual revert): TU3's deck yaw 6.2 deg on k 523, the port's
-8.5 (both orders); 69 / 49 on k 527, 147 / 119 on k 535, and at the landing k 575 TU3 99.0 deg, pitch 14.6, roll 19.2
against the port's 66.8 / 10.8 / 24.5 (746978 by chance 111.6 / 15.1 / 22.8). The tail manual and the Nate pop start
from that pose, which is where 64 / 1.68 against 60 / 1.48 comes from. Look at the revert before k 519 (102, the yaw the
board takes there) with the block recording (Reckoning, Processed, SkateboardBody blocks per phase).

### 18.4 Tester build 498562 (replaces 746978; user, mid-round: "after this run through let me send the exe to playtesters again")

`.TESTING BUILDS/pop_skate_3_test.exe`, build id 498562 (101,431,754 bytes, SHA256 50BA66EBC336A80FFE8DC5484B23199A7E9D427558F759974C92AF40BF178EFB): the branch at
commit dbe5eef5. `ctest -C Release -j 4` on the game-preset build: 221 / 221. Drop-in check as before (hidden, a stand-in
playtest folder in the scratchpad, deleted afterwards): starts as build 498562 on that folder's iso.txt / title update /
profile / config.ini (max_fps 123), empty stderr, the scripted push / ollie / kickflip run (600 ticks, a 44-tick ollie, no
bail), clean shutdowns; `skate 3.exe` (903107) starts after it and the pop exe again after that.
What testers get against 746978, on the real line: the pop after a sketchy landing is right again (47 / 0.46 for the
real 47 / 0.45; 746978 42 / 0.35); the Nate pop is 64 ticks / 1.68 m for the real 60 / 1.48 (746978 58 / 1.46, 654786
66 / 1.72).
The stand-in copy of the recomp and its user data are deleted (junctions removed first); the user's recomp folder, its
installed mod DLL (still the round 3 one) and the real save were only read.
