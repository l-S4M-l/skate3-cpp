# Retail Low camera (Skate 3)

Status 2026-10-27: ported from the Skate 3 camera candidate in the Rust recomp (`skate 3 recomp/crates/skate-core/src/camera`,
`crates/skate-game/src/camera`; both written from TU3 listings 82DF..82E0, marked "native correctness unverified") and fed with the
retail data. `src/camera_rig.cpp`, `include/skate3/camera_rig.hpp`, test `tests/camera_rig_tests.cpp` (ctest
`camera_rig_retail_profile`). An earlier first pass was built from the Skate 2 rewrite; that is withdrawn (the engines differ), the
Skate 2 code is not used as a reference any more.

## Data (RECOVERED from the retail files)
- Selection graph: `data/script/camera/Default_cameragraph.stategraph` (+ `cameragraph_low.xml`/`cameragraph_high.xml`) in
  `miscload.big`, camera type 0 = Low. Extract with `skate3_big_extract miscload.big cameragraph_low.xml OUT`.
- Attribute classes in `db.big`: `camera_shots` (243 collections, tree of blend shots), `camera` (collections `dynamics`,
  `subject_tracker`, `rotation`, ...), `camera_tracker` (heading, elevation, pan, tilt, distance), `camera_lag_profile` (push, pump),
  `camera_compass/default`, `camera_positioner/default`. `skate3_camera_profile DB.big private/camera.s3cam names.txt` writes every
  field by retail name (names come from the Rust loader and `names.txt`); `skate3_camera_dump` prints one class readably.
- Skate 3 shot layout (offsets): 0x48 name, 0x4c WorldHeading, 0x50 TransitionTimeUnits, 0x54 TransitionTime, 0x58 SmoothingYaw,
  0x5c SmoothingPitch, 0x60 SmoothingElevation, 0x64 SmoothingDirection, 0x68 SmoothingBlendValue, 0x6c ShotType, reference weights
  0x70 Trajectory, 0x74 (10th, unnamed), 0x78 Hips, 0x7c Head, 0x80 Grind, 0x84 Feet, 0x88 DampedCOM, 0x8c COM, 0x90 Board,
  0x94 Anchor, 0x98 ReferenceBoardOffset, 0x9c PositionHeading, 0xa0 PositionElevation, 0xa4 PositionDistance, flags 0xa8..0xad,
  0xb0 CompassNorth, 0xb4 CollisionType, 0xb8 Anchor, 0xbc Opacity, 0xc0/0xc4 blur, 0xc8 FramingYaw, 0xcc FramingRoll,
  0xd0 FramingPitch, 0xd4 LensLength, 0xd8 BlendValue, 0xdc BlendType, 0xe0/0xe4/0xe8 BlendPoint3/2/1; children 0x30/0x18/0x00.
- Facts: `bl_chase` blends `bl_chase_down/flat/up` by slope (-40..0..70 deg, blend type 6), each blends `_slow`/`_fast` by speed
  (10..20 m/s, type 1) and those blend `_right`/centre/`_left` by lean (type 13). Flat slow centre leaf: aim at the BOARD
  (weight 1) + 0.9 m along up, heading -160 deg, elevation 7 deg, distance 1.8 m, framing yaw 15 deg, pitch -4 deg, lens 12 mm,
  smoothing direction 0.9 / elevation 0.8 / yaw 0.9 / pitch 0.9. Fast: 2.5 m, 5 deg. `low_ollie` keeps the previous framing
  (use-previous), aims at the board, anchor 5 (damped COM), follow-in-air off (the camera height holds), transition in 1.0 / out 0.3.
  `bl_air` blends `air_small`/`air_big` by remaining trajectory time (1..3.5 s).
- Tracker words (names resolved): SpeedClamp, DeltaUmbra (0x14), DeltaPenumbra (0x18), AccelerationClampMin (0x1c) /Max (0x20): the
  heading tracker has min 1000 deg/s^2 far from the target and max 300 near it. Smoothing for the anchor uses the push/pump curves at
  0.5 s (`latch_time`), scaled 0.8 / 0.88, fading out above 4..8 m/s.

## Runtime (ported)
Per camera tick (1/60 s): SubjectPublisher (delayed physical transform, damped COM, anchors, reference points, compass) -> CameraMan
prepare (timing, trajectory/air state, incline) -> graph (`Begin` on state entry only: SetShot + transitionIn/Out) -> CameraMan update
(mirrors, shot update, anchor bind, BindShot, rig update, composer, orientation) -> frame. Rig update: mode, reference height (follows
the anchor immediately when follow-in-air is set), heading/elevation trackers (error gate 45 deg, smoothing = 1-(1-s)^2), anchor tracker,
framing (anchor change keeps the camera in place), positioning (distance tracker 7 m/s, accel 10, smoothing 0.8). Orientation: pan/tilt
angle trackers, roll about the view axis. FOV = atan(35/(2 lens))*114.59 deg, divided by sqrt(aspect+1).
Ported later: world collision (exact TU3 swept-sphere query, `camera_sweep.cpp`) and the drop predictor (see Verification).
Ported later: wall avoidance (path evaluators, trail breadcrumbs; `pillar` scenario).
Ported later: shake (`.shk` samples + landing impulse; the second recording for the "KILLED IT" stamp: CAREER_CHAIN.md 12.1).
Ported later: the look stick (2026-10-30, "Look stick" below). Ported later: the WipeOut states and the
wipeout subject (2026-10-31, research/BAILS.md "The bail camera"). Not ported: grind/manual states. (2026-10-28: the Low graph's OffBoard branch and its OnBoard HandPlant state are transcribed in
`choose()`, fed by the deck viewer's TU3 subject off the board / in the hand plant; compass headings 6 (orbit), 7
(follow) and 8 are computed exactly by `include/skate3/camera_compass.hpp`; headings 2 and 5 stay 0, as the reference
never writes them. See tools/deck_viewer/README.md "Camera off the board" / "Hand plant camera".)

## Look stick (off-board right stick), 2026-10-30

Ported from the TU3 listing (feature_dis over tu3-mapped.bin, IDA copy `research/private/tu3/symbols/sk83_tu3-camera.i64`,
retail data `private/camera.s3cam`, retail `data/config/input.cfg`); the Rust reference was not used for anything new.
Code: `include/skate3/camera_compass.hpp` (`update_orbit` checked, `update_free_cam` new), `src/camera_rig.cpp`
(subject look, FreeCamManager step, Rig+360, blend types 17..19), `tools/deck_viewer/main.cpp` (publication).

Chain, all RECOVERED:
1. Pad: 8296D5F8 radial dead zone 0.25 (820C6D98), x 1.42857 (822F8EF0), clamp 1; input.cfg `RStickU = Button22`,
   `RightAnalogStickUD = RStickU - RStickD` (up = +1). Off-board intents 8259C260: `OB_LookAtX / Y` = right X / Y.
2. The stock graph returns them as `OB_LookAtX / Y` attributes; ProcessAnimAttributes 82BDBB90 / 82BDBBB4 store
   Processed2704 / 2708 (cleared every tick by ProcessedPhysIn::Reset 82BF9EF0, 82BFA334 / 33C).
3. PhysicalPlayerHiLOD::Update5_ProcessOutput 82DB75CC..75EC copies them to PhysOut_Skeleton +552 / +556.
4. Subject publisher 82DF69C0, 82DF76DC..773C: look = (+552, +556, 0, 0), X negated when camera globals +24 is set and Y
   when +25 is set; Iris::Subject setter vtable +120 stores it at Subject+576 (getter +472 = 82DFD868). CameraManager
   8252FF6C..FFB0 fills +24 / +25 from ProfileBackEnd bytes 193 / 192, which FrontEndState_Options::GetStringValue
   8260D968 shows as ID_GAMESETTINGS_AXIS_INVERTED / NORMAL and 8260C5FC / C68C toggle. Fresh profile: both 0
   (ProfileBackEnd settings init 824FFAB0, 824FFB64 / 824FFB68). Viewer: `--camera-invert-x` / `--camera-invert-y`.
5. Readers of Subject+576 (every vtable +472 call in the image): the compass input (82DF7B90 -> +208), CameraMan::Update
   82DFEC90 (FreeCamManager) and ShotManager2::GetBlendRawValue 82E07708 (blend types 17 = X, 18 = Y, 19 =
   GetLookStickHeading 82E00F78). No retail shot uses blend types 17..19.
6. Orbit compass 82DF4100 (heading 6, only while the shot's compass north is 6; any other compass resets the orbit
   point to the camera position and the delta to 0): stick = -look X, dead zone 0.3, step = (stick -+0.3) * dt *
   4.48799 (pi / 0.7: a full stick turns 180 deg/s), delta = delta * r + (1 - r) * step with r = 0.95 idle / 0.9 turning
   (so after release the orbit coasts about 60 deg more), wrap 82DF3500, the orbit point kept 2 m from the subject and
   within 30 deg of the camera's actual direction. The compass dt is 1/60 (0 on a reset), 82DF7B90. The port's
   `update_orbit` (written earlier from the Rust candidate) was rechecked instruction by instruction and matches; TU3
   rotates with XMVectorSinCos 82473A08 where the port uses XMVectorSin / Cos 824531C8 / 82473930: an exact binary32
   emulation of both orders gives identical bits for all 405 sampled angles in the orbit's range (|angle| <= 0.2).
7. FreeCamManager (CameraMan+588, tag "FreeCamManager", ctor zeroes pitch +4 / yaw +8): CameraMan::Update passes the look
   stick when the active shot's OptionUseFreeCamStick (Shot+153; the first leaf on a reset) is set, else zero, and clears /
   sets Rig+517 bit 4 the same way. Update 82E084A0, fixed 1/60 step: target = clamp(look * offset * deg, +-(pi/2 - 5 deg));
   value += (target - value) * speed / 60. Pitch from Y with FreeCamElevationOffset 30 / FreeCamElevationSpeed 2, yaw
   from X with FreeCamHeadingOffset 0 / FreeCamHeadingSpeed 1 (GameCameraParameters 936 / 944 / 948 / 956 =
   CameraAttribManager 952 / 960 / 964 / 972, parameters at +16 per 8252FBF0, ReadAttribs 8252F6E4..F728 from the camera
   `freecam` collection, Init 8252E884 key 42C5FF847BC2C700 = attrib_hash64("freecam")). Only the pitch is read: 82DFF30C,
   then 82DFF73C stores Rig+360 = drop-predictor elevation + pitch. Rig+360 is the port's `elevation_offset`
   (positioning 82E03880..38FC adds it to the elevation tracker and Rig+364; framing 82E036C0). The yaw is never read.
8. Shots: `offboard_ground` (OffBoard.Default) has OptionUseFreeCamStick 1 and compass 6, distance 3, elevation 25,
   smoothing 0.1; also free-cam: offboard, drop_in, runout, high_offboard_ground. Compass 6 without the free-cam option:
   offboard_low_air, offboard_air, high_offboard, high_runout, observer. On the board (bl_chase etc.) neither applies:
   the orbit resets and the pitch eases back to 0 at 2/s.

Result (scripted, `--hidden --camera-trace 1`, right 1 0 / 0 1 / -0.5 0 off the board): delta -0.005236 on the first
full-right tick, -0.05236 per tick held (3 deg per tick), about 207 deg turned by 1 s of stick plus the coast; full up
gives 1.000 deg then 1.967 deg of pitch, 26.08 deg after 1 s (the camera rises and looks down), easing back after the
release; a half stick (raw 0.5 -> 0.357 after the pad dead zone) turns 0.256 rad/s. CTest `camera_rig_retail_profile`
checks these values; `respawn_camera_vs_rust` is unchanged (word for word).

Remaining approximations (shared with the rest of the port, not new): reciprocals use an exact 1/x before the Newton
steps where TU3 starts from the hardware vrefp estimate (HeadingFromDirection 82DF3888, Normalize 82DF3500); for the
orbit's angles this cannot change `trunc` in Normalize, and the 1-ulp question for the heading's atan input is open.
Not verified against the real game in play.

## Road camera (the speed camera), 2026-11-08

User: "speed camera is wrong (think its skate 2 speedcam not sure)". IDA copy `research/private/tu3/symbols/sk83_tu3-speedcam.i64`
(scripts `speedcam_dump.py`, `speedcam_vt.py`, `speedcam_type.py`, `speedcam_str.py` there), retail `db.big` camera classes,
`miscload.big` `data/script/camera/cameragraph_low.xml`.

Origin of ours (git): `571bc6f` ported the rig from the Rust recomp's Skate 3 candidate (itself from TU3 82DF..82E0 listings);
the Skate 2-based first pass was withdrawn then. Term-by-term against TU3, the speed-dependent rig matches (all RECOVERED):
blend type 1 = |Rig+224 . subject forward| (GetBlendRawValue 82E07708 -> 82E03060; Rig+224 = the bound anchor's finite-difference
velocity, AnchorPoint::Update 82DF2950); the filter b += (1 - SmoothingBlendValue)^2 (raw - b) clamped to the first / last blend
point (UpdateBlendValue 82E07378); the first point above b picks the pair (GetBlendShots 82E07240); the fraction is sine-eased
once and InterpolateFloat 82E074A8 style 0 eases it again (UpdateBlendedShot 82E06E38, as ours); the anchor lag
max(push, pump) x clamp((8 - |Rig+224|) / 4, 0, 1) (82E041B8..42C8: 8.0, -0.25, 0, 1); the distance tracker SpeedClamp 7 /
Smoothing 0.8 / AccelMax 10, 100 below 1.05 m (82E01948). FOV is constant (every chase / road leaf has lens 12 mm). The one
"fast" variant TU3 has there, camera_tracker/distance FastSpeedClamp 100 / Hash_E2D9D0FA 0 / FastAccelerationClampMax 10000
(ReadAttribs 8252F2F4..F320 -> params +548 / +552 / +556 seen from the rig), is chosen by Subject+688 (82E037F0, getter
82DFD9F0), which 82DF74F8..7554 sets from PhysOut+60 +204 bit 2 and +200 > 0: the Hall of Meat broken-bone slow motion
(82DAF1D8, research/BAILS.md), not speed. Not ported (bail-only).

What was missing is the graph. cameragraph_low.xml OnBoard checks, after Boneless, `DeathRace`, `Grinding`, then `Road`
(before `Ground`): `RoadTurning` (TurningCentredTime < 0.3 and CameraSubjectSpeed > 1) = `bl_road_turning`, else
`RoadStraight` = `bl_road`. `bl_road` (type 1, points 8 / 15, smoothing 0.8) blends `bl_chase` into `bl_road_fast` (type 13 by
lean -0.7 / 0 / 0.7: `road_fast_right` / `road_fast` / `road_fast_left`); `road_fast` = board + 0.5 m, distance 1.46 m,
elevation -1 deg, heading -155.5, framing yaw 17.85 / pitch -5, lens 12, FXBlurShot 4, subject opacity 0.8. Off a road the
chase's fast end is `chase_flat_fast` 2.5 m, 5 deg, heading 180 (10 -> 20 m/s). Our `choose()` had no Road branch, so on
every road the camera stayed on the generic high chase at speed.

SkaterIsOnRoad, RECOVERED: condition vtable 8232A208, ActivationFunc 82DF5EF0 = GlobalConditionData (`*(0x83085450)`) +36;
GameCameraManager::UpdateCameraManInstances 82DF68A0..68FC writes it every tick from IRainMan (`*(0x830854C0)`, InitLWMan
826BBC40: the LivingWorld RAIN manager) slot +44 = 826B3880: GetRoadData (slot +60, 826B3B18) of the position's (x, z) != 0.
GetRoadData: KD FindNear (RAINMan+13260) radius 10 m (821963E4), then geotest::PointInTris_XZ 82E16410; built by 826B3280: per
road segment two triangles from the tRAINSegment +0x50 edge points E0..E3 (left p0, right p0, left p1, right p1): (E0, E1, E2)
and (E1, E2, E3), keyed at their centroids (x 1/3, 822F87B8). Intersections are not roads (GetIntersectionData is separate).
INFERRED: the position (GlobalConditionData+0 vfunc +444, the subject actor) is taken as the deck position; PointInTris_XZ's
exact edge rule (ours: inclusive).

Port: `tools/livingworld/pack_road_edges.py` (`<District>.rain.json` -> `private/livingworld/<District>.s3roads`; DownTown 2072,
Industrial 1154, University 605 segments; the other maps have no RAIN data, so no Road states there, as in TU3),
`tools/deck_viewer/camera_road.hpp` (load + the 10 m / point-in-triangle test), `CameraSubject::on_road`, `choose()` Road branch,
`describe()` prints `blend=` (the top shot's filtered value). Not ported: FXBlurShot / FXSubjectOpacity (computed in the rig
state, no renderer hook), the DeathRace and Grinding graph states.

## Observer mode (another skater is watched), 2026-12-28

RECOVERED: `CameraManager::Update` 8252FEB0 writes the camera type into the camera globals (`*(0x83085450)` +20, GameSettings +188) and beside it +28, "observer mode": the
watched skater is not driven by the player's pad (set in OnLocalSkaterChanged 82530250). `Default_cameragraph.xml` takes `CameraLow` for `IsCameraTypeActive` 0 OR
`IsInObserverMode`, else `CameraHigh`. So a 1-Up's pro is always seen from the Low graph. Port: `tools/deck_viewer/rider_camera.hpp`, CAREER_STORY.md 78.

## Inferred / host-provided
Host values (deck viewer): board-under-skater = deck, head/feet from the hips, damped COM = COM, flat-floor ballistic trajectory
(launch/landing/apex) for the air conditions, steering = host steer, stance via `--camera-goofy`, camera at 60 Hz interpolated with the body phase.

## Verification against the Rust recomp (2026-10-27)
- `tools/compare_camera/`: `export_scenario.py` writes `private/camera-scenario.txt` (retail settings + all 243 shots from the profile and five
  scripted rides: straight, steering circle, low ollie, high ollie, stop/go); `stage.py` + `camera_reference.rs` build an external Cargo
  harness that runs the unchanged Rust `skate-core` `CameraMan` (read-only path dependency; subject publication and the stock graph choice
  are replicated in the harness, collisions replaced by a flat floor at y = -0.1 so the drop predictor sees ground). `tests/camera_rig_tests.cpp
  PROFILE SCENARIO RUST_OUT` replays the same ticks through the C++ port and compares frames (ctest `camera_rig_vs_rust`).
- Result: every scenario within 0.4 mm of camera position and 0.08 deg of look/up direction, FOV identical, 0 shot-choice mismatches.
  The first frame matches to 6 decimals, which also confirms the retail data mapping (shot tree, distances, trackers).
- Also checked: all 243 `camera_shots` read (74 blend, 169 leaf); the 50 shots reachable from the Low graph form complete trees.
- Finding: without ground the Rust drop predictor raises the camera elevation continuously (the camera tilts to keep a drop in view).
- Drop predictor port: five probes along the horizontal travel direction, each a horizontal and a downward fat line (radius 0.01 and 0.1),
  depth/angle selection, elevation step 0.1 deg + 0.04545 deg per degree of error (cap 1.6 deg per tick), clamps 70 deg (40 offboard),
  threshold 15 deg; results are consumed one update later. A `ledge` scenario (4 m drop at z = 40, floor shared by Rust harness and C++ test)
  matches within 0.4 mm / 0.07 deg. Harness fix: `MaxDropDistance` (6.0) is read from the profile instead of a hard-coded 7.0.
- Sweep port: `camera_sweep.cpp` vs skate-core `triangle_segment` on 40,000 seeded cases (ctest `camera_sweep_vs_rust`).
- The Rust camera itself is a candidate ("native correctness unverified"), so this verifies the port, not the game.

## Camera-only publication boundary (2026-10-27)

The standalone camera commit leaves the physics/root/IK/animation work local. The camera owns its PointGraph evaluator and has no dependency on the unpublished ground-orientation module. Its viewer publishes physical deck up as the HOST fallback until the separate native reckoning publisher is integrated. This input is provisional; camera differential tests verify the rig with supplied subject snapshots, not that fallback or game parity. Gameplay presentation and camera interpolation remain at the same body accumulator phase.

Publication validation (2026-10-27): isolated camera-only changes on main
34e6a6d compile in build-vulkan-debug Release with single-node MSBuild.
CTest passes 46/46, including camera_rig_retail_profile, camera_rig_vs_rust,
and camera_sweep_vs_rust. These are candidate/reference comparisons; native
hardware behavior and the HOST subject publisher remain unverified.

## Manual sharp turns (camera parity audit), 2026-11-30

User report: "when turning sharply in a manual the camera lags behind wrong" (suspected Skate 2 camera code). Video frames
(scratchpad, from `D:\vid clip\Skate 3 CE GPU Limit 2026.11.30 - 20.21.35.04.DVR - Trim.mp4`): the skater lands a BS 180 in a
manual (~1.8 s), turns hard from ~2.4 s, the camera's heading trails by roughly 90-100 deg, the skater passes close beside the
camera at the left of the frame (2.7-3.4 s), and the camera swings back behind by ~3.8 s. Method: TU3 image
`research/private/tu3/tu3-mapped.bin` disassembled with capstone (VMX128 words left undecoded), retail `private/camera.s3cam`,
retail `private/stock/data/camera/cameragraph_low.xml`, and a standalone rig harness (scratchpad) driving `CameraRig` with a
synthetic 4 m/s, 150-180 deg/s turn.

### No Skate 2 camera in the path
The rig is the TU3 port (`571bc6f`, from 82DF..82E0 listings; the early Skate 2-based pass was withdrawn then), the profile is
Skate 3's `db.big` camera classes, the graph is Skate 3's `cameragraph_low.xml`. Nothing camera-side changes on the Skate 2 maps.

### The rig matches TU3 (RECOVERED, checked instruction by instruction)
- Angle tracker 82E08B18 = `ScalarTracker::update_angle`: struct +0 target, +4 position, +8 velocity, +0xC acceleration, +0x10
  clamp, +0x14 smoothing, +0x1C/+0x20 umbra/penumbra, +0x24 speed, +0x28/+0x2C acceleration min/max, +0x30/+0x34 smoothing
  min/max, +0x38 overshoot flag. The velocity is integrated unsmoothed; only the position step is scaled by (1 - smoothing).
- Heading update 82E03C18: smoothing s = 1 - Rig+0x1D0, capped at 0.8, blended to the cap below 45 deg of error
  (pi/4 at 821A9C28, 4/pi at 822F92AC); the error is measured against tracker position + Rig+0x170 (82E030C0).
  Limits: camera params +0x204/+0x208/+0x20C x deg (8206D110) = SpeedClamp 800 / AccelerationClampMin 1000 / Max 300
  (ReadAttribs 8252F2C8..F2F0), penumbra 30 deg; x2 (82060C50) while the avoidance weight is up.
- BindShot 82DFF7F0..F804: Rig+0x1D0 = (1 - shot+0x44)^2; the shot loader 82CA478C..47A8 fills +0x44 from SmoothingDirection
  (0x64), +0x48 Elevation, +0x4C Yaw, +0x50 Pitch; reference weights in the port's order. Rig update order 82E03300: mode,
  avoidance 82E04C20, height 82E03F20, heading, elevation 82E03E28 (as the port).
- ShotManager 82E06370: on SetShot (82E064B0) the bound shot (+0x140) is copied to the previous shot (+0x3E0, plain copy
  82E066A0) and the transition blends previous -> current (82E06980); the leaf arm is world-space (82E06CB8 -> 82E00D70 adds the
  compass north). So during a transition the heading blends from the heading the camera had when the state changed.
Consequence: with retail data (close_manual direction smoothing 0.8 -> s = 0.96 near / 0.8 beyond 45 deg) the camera can only
turn about 20% of its tracker step per tick, and the tracker velocity has to build up at 1000 deg/s^2. A 180 deg/s turn held for
0.8 s trails by ~110 deg at its end and recovers within ~1.5 s. That lag is TU3's own camera, not a port error
(test `camera_rig_retail_profile`, "TU3 heading dynamics").

### What the port did differently (fixed)
1. **IsInManual was never published.** `CameraSubject::manual` existed and `choose()` had the Low graph's `Ground.Manual`
   (IsInManual and LaunchInclineAngle < 45 -> `bl_manual`, transitionIn 2.0), but the viewer never set it. A manual therefore ran
   the plain riding states, and a full stick switched Forwards -> Turning (`bl_turning`, 1.0 s transition) at the start of every
   sharp turn. Each switch restarts the transition from the heading the camera had at that moment, so the camera was held back
   at the start of the turn, and on release Turning -> Forwards restarted it again. TU3 (RECOVERED): Subject+580 is published at
   82DF6E0C..6E30 as PhysOut State+60 (written at 82DB7518..7528 = Processed2720 != 0, the manual balance) and not PhysOut+52
   byte 51 (animation-output intents bit 28, 82DB7D4C..7D58). Fix: `s.manual = balance_2720 != 0`. The intents bit is a one-tick
   animation event the port does not produce (PROVISIONAL 0, as the Rust candidate). Now a manual uses `bl_manual`:
   `bl_manual_close` (< 5 m/s) / `bl_manual_far` (> 12 m/s) blended by turn (type 13, +-0.5) into `close_manual_left/right`
   (straight behind, direction smoothing 0.6) and stays in Ground.Manual however hard the stick is held (Manual is checked
   before Turning).
2. **Steering words were the raw stick in all four slots** (`{steer, steer, steer, 0}`). TU3's subject steering is PhysOutAnimation
   +48 / +44 (conditioned turn [4] / [3], turn conditioner 82DEFF38), +64 (Processed2676, 82DB7A0C) and +68 (Processed2672, the
   kickturn spin, 82DB7A20) (producers RECOVERED; the publisher's read of these four slots INFERRED from the Rust candidate's
   publication.rs, its record layout agrees: +0xA0 = running out). They feed TurningCentredTime (dead zone 0.9) and blend types
   12 / 13. Fix: the graph owner publishes `{conditioned_turn[4], conditioned_turn[3], turn_2676, spin_2672}`; the HOST
   (no-graph) path keeps the stick.

Code: `tools/deck_viewer/main.cpp` (`camera_graph_steering`, `s.manual`, `s.steering` in the TU3 subject block). Tests:
`tests/camera_rig_tests.cpp` "manual sharp turns" block (shot data / loader mapping, tracker step from 82E08B18, Manual held
under full steering, Turning without IsInManual, the TU3 lag band 85..120 deg and the recovery).

### Other differences found (listed, not changed)
- The subject is still the HOST stand-in for the on-board categories (COM = deck + 0.95 m up, head/feet from it, flat-floor
  ballistic trajectory). TU3 publishes the reckoned COM, the CentreOfMassFilter damped COM and the KnownAir trajectory.
- DeathRace / Volume / Skitching / NPC_Security graph states are not reachable (no world-painter regions, no skitching).
- FXBlurShot / FXSubjectOpacity are computed but have no renderer hook.
- The Hall of Meat FastSpeedClamp distance branch (Subject+688) is not ported (bail-only).
- If manual turns still feel too lazy after this, compare the manual turn rate itself (physics: spin / heading in a manual)
  with retail; at TU3's camera dynamics the lag grows with the turn rate.
Not checked in game (no viewer runs, per the standing rule).
