# Speed wobble (Xbox 360 TU3, Easy)

User bug from playtest 654014: "speed wobble is off". This note is what TU3 does, read from the code and measured in
TU3's own recordings, and how the port compares. Labels: R = RECOVERED (read from code / data), I = INFERRED,
P = PROVISIONAL. Addresses are TU3 (`private/menu/tu3-mapped.bin`; partial-symbol IDB copy
`research/private/tu3/symbols/sk83_tu3-speedwobble.i64`, dumps in `research/private/tu3/symbols/speedwobble/`).

## Verdict

The port's speed wobble already runs TU3's code path with TU3's values, and its in-game behaviour matches TU3's
recordings (onset speed, frequency, amplitude build-up, board roll / yaw). Nothing in the wobble itself needed fixing. What
was added: a `--wobble-trace` diagnostic and the CTest `speed_wobble_tu3`, which drives the port's `ground::speed_wobble`
with two TU3 recordings and requires it to predict TU3's recorded deck roll.

The finding that explains earlier "it doesn't match" readings: the wobble's start speed depends on the skater's **truck
tightness** (Create-A-Skater's Trucks slider, CACRecord +8196 -> Processed2760). The TU3 recordings (and the user's playtest
save) use **0.30** (loose); a fresh record and the repo's `private/profile` use 0.70. That moves the Easy start speed by
2 m/s (see the table below). Compared with the same tightness, port and TU3 agree.

## The code (R)

| Address | What |
|---|---|
| 82C00ED0 (82C01190..121C) | `Skateboard` constructor allocates the 0x30-byte `SpeedWobble` (`Skateboard+300`), settings = `FindCollection(physics_speed_wobble 0x5BE46545DE485C98, "default" 0xD7EDBD362D7D2152)` at +4, zeroes +16..+40 and the +44 active byte. |
| 82D38800 | `PhysicsGround::UpdateSkateboard`: 82D38834 `SteeringTilt` 82D92440 -> 82D38838..88A8 COM height = length of `Skeleton+11008` (vmsum3fp + two rsqrt refinements, 0 for a zero vector) -> 82D388AC `UpdateSpeedWobble` -> 82D388B4 truck targets 82C040F0. |
| 82C03638 | `UpdateSpeedWobble(tilt f1, com height f2)`: reads the selected physics mode through `*(*(Processed+2548))`: `Hash_5B57F2CCCCEEF430` (amplitude multiplier) and `Hash_77AFCE78FE1206CA` (activation term), default 0.0 (830D0850) if missing; calls 82C0DBE8 with speed = Processed2612, truck tightness = Processed2760. Also called by `PhysState_Skitching::UpdateSkateboard` 82D4AC38. |
| 82C0DBE8 | `SpeedWobble::CalculateSpeedWobble` (below). |
| 82D376D0 | PhysicsGround Enter resets the wobble (+16, +24, +28, +32, +36, +40, active byte). |
| 82C02A80 (82C03230..3244) | `Skateboard::FillPhysOut`: `PhysOut_SkateboardMotion+176 mSpeedWobbleEffect` = wobble +36 (amplitude), `+180 mSpeedWobbleTilt` = +40 (displacement). |
| 82DEFF38 | Animation turn conditioner (`PhysOutConditioner_Animation::Update` 82DEFB30): evaluates `physics_animation SpeedWobbleTurnBlend` (4 points) at `mSpeedWobbleEffect`; the result is the per-tick blend of the conditioned turn (+140), 1.0 without a wobble, ~0.19 at amplitude >= ~0.35: the skater's turn animation is smoothed while the board wobbles. |

State (`SpeedWobble`): +4 settings, +16 time, +20 untouched, +24 / +28 reset only, +32 phase, +36 amplitude, +40
displacement, +44 active (byte).

82C0DBE8, every tick in PhysicsGround (inputs: tilt, speed = Processed2612 signed forward speed, COM height h, truck
tightness k, activation a, multiplier m):

```
crouch    = clamp01(1 - (h - CrouchMin) / (CrouchMax - CrouchMin))
threshold = fma(crouch, CrouchStartSpeedMaxAdjust, TruckTightnessSpeedMaxAdjust * k) + a
if !active && speed > threshold: reset, active = 1
if !active: return tilt
tf = clamp01(time / TimeMax); sf = clamp01((speed - threshold) / SpeedRange)
frequency = FrequencyVsTime(tf) * FrequencyVsSpeed(sf) * MaxFrequency           (Hz)
amplitude = AmplitudeVsSpeed(sf) * AmplitudeVsTime(tf)                            -> +36
phase    += frequency * 0.10471976 (2 pi / 60)                                    -> +32
disp      = sin(phase) * MaxAmplitude * amplitude * m                             -> +40
time     += 1/60                                                                  -> +16
result    = (disp + tilt) * 0.5
if speed < threshold: reset (active 0)          (this tick still returns result)
return result                                   -> truck targets 82C040F0
```

The speed is signed and not abs()'d: rolling backwards along the effective Z (fakie without the stance flip, Processed2468
bit 20 clear) never starts a wobble. While active the steering tilt is halved.

## The data (R, db.big)

`physics_speed_wobble/default` (layout +0..+284, `tools/physics_attrib_dump`): FrequencyVsTime +0/+32, FrequencyVsSpeed
+64/+96, AmplitudeVsTime +128/+160, AmplitudeVsSpeed +192/+224, then TruckTightnessSpeedMaxAdjust 5, TimeMax 20,
SpeedRange 18, MaxFrequency 6, MaxAmplitude 0.3, CrouchStartSpeedMaxAdjust 3, CrouchMin 0.5, CrouchMax 0.9.

| Curve | x | y |
|---|---|---|
| FrequencyVsTime | 0, .213, .297, .376, .506, .757, .812, .860 | 1, 1, .645, .997, 1, 1, .409, 1 |
| FrequencyVsSpeed | 0, .090, .164, .267, .394, .517, .809, .918 | 1, 1, .591, .588, .889, .885, .689, .889 |
| AmplitudeVsTime | 0, .042, .381, .409, .603, .892, .906, .974 | 0, 1, 1, .591, 1, 1, .679, 1 |
| AmplitudeVsSpeed | .001, .182, .327, .487, .630, .757, .876, 1 | 0, .057, .176, .419, .625, .747, .922, 1 |

`physics_mode`: activation / multiplier Easy 22 / 0.25, Normal 15 / 0.5, Hardcore 12 / 1.0.

## What it does in Easy (R from code + data, checked against TU3 recordings)

- **Start**: forward speed above `22 + 5 x tightness + 3 x crouch` m/s. The skater crouches at speed (TU3 COM ~0.575 m
  above the deck, crouch ~0.81), so:

  | Trucks (k) | Standing (h >= 0.9) | Crouched at speed (h 0.575) |
  |---|---|---|
  | 0.30 (TU3 recordings, user's playtest save) | 23.5 m/s | 25.9 m/s |
  | 0.70 (fresh record, repo profile) | 25.5 m/s | 27.9 m/s |

- **Build-up**: AmplitudeVsTime ramps 0 -> 1 over the first 0.84 s (x .042 of TimeMax 20 s), then stays at 1 with short
  dips to ~0.6 around 8 s and 18 s; after 20 s it holds the last value. The amplitude also grows with the speed above the start speed (AmplitudeVsSpeed: ~0.05 at
  +3 m/s, 0.42 at +9 m/s, 1.0 at +18 m/s).
- **Frequency**: 6 Hz just above the start speed, ~3.5 Hz at +3..+5 m/s, 4.2-4.5 Hz at 40 m/s (FrequencyVsSpeed), scaled
  by FrequencyVsTime (dips to ~0.65 around 6 s and ~0.4 around 16 s).
- **Size**: the tilt the trucks get is disp / 2 (+ half the steering), disp at most 0.3 x 0.25 = 0.075 in Easy (0.15 Normal,
  0.3 Hardcore). Measured response: ~14-15 deg of deck roll per unit of tilt, so in Easy at 40 m/s the deck rolls
  ~1.6-1.8 deg peak to peak and yaws ~2.5-2.9 deg peak to peak at ~4.3 Hz.
- **Drives**: the truck targets (physics: the board steers / rolls; drawn trucks follow the solved axles, render_pose
  board worker 82DB993C) and the animation turn smoothing (SpeedWobbleTurnBlend). No camera, sound or wipeout code reads it
  (scan for `PhysOut motion +176 / +180` readers: only 82DEFF38 reads +176; no reader of +180 found, I).
- **End**: the frame the forward speed drops below the start speed (reset), or the next PhysicsGround entry (82D376D0)
  after a jump / state change; in the air it is not updated. It never causes a bail by itself.

## Evidence

TU3 recordings (ReXGlue recomp + TU3Trace, `Skate3Recomp-Windows/Mods/TU3Trace/recordings`, Easy, phys_mode 0; the
recording save `%APPDATA%\skate3\B13E07DFF9AB6772\454108E6\00000001\ALIAS_SKATER\SKATER.P`: player CACRecord truck 0.30,
wheel 0.30). The stretches the test uses: `research/private/speed-wobble/tu3-wobble-stretches.txt` (+ the scripts
`wobble_model.py`, `wobble_fit.py`, `amp_cmp.py`).

- `tu3-20261031-143423` rows 1405..1540: a speed-glitch hand-back, ~41 m/s on the flat University road, no stick after 1433.
  Rows 1405..1469 show **no** wobble although the speed is far above the start speed: the board rolls backwards along its
  deck Z with Processed2468 bit 20 clear (yaw 180 deg from the travel), so 2612 < 0. Bit 20 flips at 1470; the oscillation
  starts there and grows exactly with AmplitudeVsTime. The code model started at 1470 puts its displacement peaks at
  1474 / 1487 / 1501 / 1515 / 1528 / 1542; TU3's yaw peaks are at 1476 / 1488 / 1502 / 1517 / 1531 / 1544 and its roll
  troughs at 1476 / 1489 / 1503 / 1517 / 1532. Correlation of the port's `speed_wobble` displacement with TU3's roll:
  **0.982** (3-tick lag, 14.8 deg roll per unit tilt) with k 0.30 and the trace's COM height; 0.46 with k 0.70.
- `tu3-20261101-193629` rows 1300..1422: flat road, no input, 29.7 -> 27.2 m/s, just above the start speed. The roll period
  shortens from ~15 to ~10 ticks as the speed falls (FrequencyVsSpeed -> 6 Hz near the start speed). Correlation **0.886**
  (3-tick lag, 13.3 deg/unit) with k 0.30; 0.03 with k 0.70. A threshold scan on the speed alone puts TU3's start speed at
  25.8-26.0 m/s in both recordings = 22 + 5 x 0.30 + 3 x 0.81 (25.94).

Port, hidden runs (build `.TESTING BUILDS\builds\speed-wobble`, Easy, `--wobble-trace`, the recording save copied to a
scratch profile so k = 0.30, HOST `boost` script on the same road; scripts in the session scratchpad, reproducible from the
commands below):

| | Port | TU3 |
|---|---|---|
| 40 m/s, 0.4-0.8 s after the start: roll / yaw peak to peak | 1.45 / 2.49 deg | 1.28 / 2.47 deg |
| 40 m/s, 0.8-1.2 s: roll / yaw peak to peak | 1.76 / 2.72 deg | 1.65 / 2.86 deg |
| 40 m/s roll period | 14.0 ticks (4.29 Hz) | 14.5 ticks (4.14 Hz) |
| roll peak to peak at 27.5 / 28.0 / 29.0 m/s | 0.078 / 0.083 / 0.158 deg | 0.065 / 0.097 / 0.139 deg |
| own displacement -> roll: correlation, lag, deg per unit | 0.989, 2 ticks, 15.3 (40 m/s); 0.967, 2, 14.0 (29 m/s) | 0.982, 3, 14.8; 0.886, 3, 13.3 (model) |
| start speed (crouched) | 25.9 m/s (WOBBLE threshold) | 25.8-26.0 m/s (fit) |

The port's crouch at speed matches too: `WOBBLE com_h` = physical COM above the deck = 0.575-0.60 m at 29-40 m/s (TU3
trace `com_y - y` 0.575). With the repo profile's k 0.70 the port starts at 27.75 m/s and at 29 m/s its wobble is ~10x
smaller than the TU3 recording's: that is the tightness, not a port difference.

## Port mapping

- `tools/deck_viewer/ground_riding.hpp`: `speed_wobble` (82C0DBE8, unchanged), `speed_wobble_threshold` (82C0DC14..DC60,
  diagnostic), `steer` (82D38800 prefix; optional `traced` input copy), `Settings::load` (physics_speed_wobble default +
  `physics_mode` hashes per mode).
- `tools/deck_viewer/graph_skater.cpp`: the call with Processed2612 (deck velocity . effective Z), the COM height
  (|com_to_deck|, the animation record 82BEBF88 vector) and Processed2760 (the CAS record's truck tightness); reset on
  PhysicsGround entry; `SpeedWobble+36` into the turn conditioner.
- `--wobble-trace`: one `WOBBLE tick ...` line per PhysicsGround tick: active, speed2612, com_h, threshold, time, amp, disp,
  tilt_in / tilt_out, yaw, speed2652, pcom_dy (physical COM above the deck).
- CTest `speed_wobble_tu3` (`skate3_ground_riding_tests --tu3-wobble DB.BIG STRETCHES`): the per-mode values, the settings
  layout, and the two TU3 fits above (>= 0.95 / >= 0.8, and the k 0.70 control must not fit). Skips without the private
  stretches.

## The camera at speed (follow-up: user, "like the camera seems to shake too much")

Two things move the Low camera at speed. Both are in TU3's code and the port runs both the same way (R unless marked):

1. **The board wobble itself.** The chase / road shots aim at the board (+0.9 m along the reckoning up) and head along
   compass 0, the damped travel direction (82DF3770; its deadzone shrinks to 0 at speed). With the wobble the trucks really
   steer, so the travel direction and the board's lateral position oscillate at the wobble frequency. Port, 40 m/s, 0.30
   trucks, `--no-camera-shake`: camera yaw 1.17 deg / pitch 0.45 deg peak to peak (15-tick high-pass; deck heading 2.9 deg).
   **2026-11-12 correction (measured): the board wobble does not reach the port's camera.** The same deterministic ride with
   the wobble at full / half / off (config.ini [dev], below) gives the same camera: yaw 1.51 / 1.52 / 1.53 deg p-p with the
   speed shake, 1.17 / 1.17 deg without it (deck heading 2.91 / 1.43 / 0.03 deg). The 1.17 deg left with neither has another
   source (not identified; not chased, the user called the wobble fine).
2. **The speed shake** (`Iris::ShakeEffect`, a handheld-camera loop): `camera/1.shk` from miscload.big (136 keyframes of
   rotation xyz + position xyz; the port's private/stock copy is byte-identical to the retail entry), played at
   `DataFPS 90 x frequency` samples per second.
   - ShakeEffect::Apply 82E05800 (raw VMX checked): amplitude = (impulse + lerp(AmplitudeMin 0.3, AmplitudeMax 6,
     Bezier AmplitudeCurve(speed / AmplitudeTopSkaterSpeed 26))) x weight (5 / s ramp); frequency = lerp(FrequencyMin 0.02,
     FrequencyMax 0.5, Bezier FrequencyCurve(speed / FrequencyTopSkaterSpeed 20)) (OneShotFrequency while an impulse runs);
     distance weight clamp((3.4 - |anchor - camera|) x 1.6667, 0, 1); rotation = sample x amplitude x weight x
     RotationMultiplier 4, roll x DutchMultiplier 0.1; translation = sample x TranslationMultiplier 0.05 x amplitude x weight.
   - Settings (camera ReadAttribs 8252EDD0, shake block at CameraSettings+16): +16 AmplitudeCurve, +80 FrequencyCurve,
     +772 OneShotFrequency, +776 OneShotDecay, +780 / +784 / +788 AmplitudeMin / Max / TopSkaterSpeed, +792 / +796 / +800
     FrequencyMin / Max / TopSkaterSpeed, +804 DataFPS, +808 TranslationMultiplier, +812 RotationMultiplier, +816
     DutchMultiplier (hash F09EBF4C6E2FF83A). Apply reads them as +0 / +64 / +756.. relative to the block.
   - Caller 82DFEE80 (82DFFC2C..FF30): speed = horizontal |Rig+224| (the bound anchor's velocity) x 0.88 only in Motorized
     (Subject+684 = PhysOut State byte 79 = Processed2528 == 3, 82DB7424..7438); shake 0 runs when Subject+658 (State+59, wiping
     out) is clear, or the positioner mode is non-zero (its +324 bit 0x80, 82E01D08..1D20), or Subject+688 (Hall of Meat slow
     motion); shake 1 (2.shk, speed x 50) replaces it when Subject+689 is set. The shaken frame is CameraMan+16 (the view);
     +80 keeps the previous tick's frame (motion blur) and takes the shaken one only on a cut (+921 bit 0x80 or positioner
     bit 0x40). The translation goes to Rig+320 and moves the camera on the next tick.
   - Size by speed (from the curves): amplitude 0.3 up to ~10 m/s, 0.93 at 15, 2.45 at 20, 6 from 26 m/s; the loop's rotation
     samples span 0.012 / 0.013 / 0.022 rad, so at full amplitude the camera sways up to ~16 deg peak to peak over the 3 s loop.
     Port, 40 m/s: shake on minus shake off on the same deterministic ride = yaw -6.0..+2.1 deg, pitch -5.7..+2.4 deg,
     position up to 40 cm within ~1 s.
   - Not ported: the Motorized 0.88 (outside Easy free skate). The Subject+689 / 2.shk variant came with the "KILLED IT" stamp (2026-12-28, CAREER_CHAIN.md 12.1).

2026-11-12: the user means the **fast buzz** (1.). Checked further, still no port difference (R):
- The camera subject on the board is the raw deck in TU3 too: the publisher 82DF69C0 sets the physical transform from
  `PhysOut_SkateboardReckoning+64` (82DF70B4..70CC), which FillPhysOut 82C02A80 fills with the deck part's effective transform
  (GetEffectiveTransform 82C01BF8 of part 6); velocity from SkateboardMotion+80 (82DF70F0..7104).
- `camera_compass/default` MaxDeadzoneSize is 0 (no dead zone at any speed); the movement compass 82DF3AC0 blends the heading
  toward the travel direction with weight clamp(HeadingChangeResponseSpeed 0.9) through 82DF3410, which is
  `from + wrap(to - from) x weight` (82DF3428..349C): 90 % per tick, as in the port.

Recording TU3's camera (no rebuild: the installed TU3Trace has `context_hook=826D78B0`, chain start `gm` = GameModule):
GameModule+4 SimController, +8 the Simulation (as the gesture watch: `gm +4 * +8 *`), Simulation+164 CameraManager (SimUpdate2 8285A5F0), CameraManager+272 GameCameraManager (8252FFCC),
GameCameraManager+0 the CameraMan (82DF6934 -> PreUpdate 82DFEAA8), CameraMan+16 the drawn frame (rows X +16, Y +32, Z +48,
position +64; 82DFFEB0..FEBC). Lines for `Mods\TU3Trace\tu3_trace.ini`:

```
watch=cam_xy f32 gm +4 * +8 * +A4 * +110 * +0 * +14
watch=cam_yx f32 gm +4 * +8 * +A4 * +110 * +0 * +20
watch=cam_yy f32 gm +4 * +8 * +A4 * +110 * +0 * +24
watch=cam_zx f32 gm +4 * +8 * +A4 * +110 * +0 * +30
watch=cam_zy f32 gm +4 * +8 * +A4 * +110 * +0 * +34
watch=cam_zz f32 gm +4 * +8 * +A4 * +110 * +0 * +38
watch=cam_px f32 gm +4 * +8 * +A4 * +110 * +0 * +40
watch=cam_py f32 gm +4 * +8 * +A4 * +110 * +0 * +44
watch=cam_pz f32 gm +4 * +8 * +A4 * +110 * +0 * +48
```

Comparison planned: the camera's yaw / pitch at the wobble frequency divided by the deck's yaw at that frequency (robust to
different rides); port at 40 m/s, 0.30 trucks, no speed shake: camera yaw 1.17 / deck yaw 2.9 deg p-p = 0.40.

**First TU3 camera recording** (`tu3-20261112-094126`, user ride 2026-11-12, Easy, 0.30 trucks; installed ini lines above;
scripts `research/private/speed-wobble/cam_buzz.py`, `cam_fast.py`): the fast ground stretches are 1581..1773 (23..27 m/s)
and 1853..1969 (22..24 m/s), with landings and steering in them; the board barely wobbles there (TU3's start speed ~25.9 m/s;
deck roll ~0.001 deg on the calm part). Calm part 1620..1686 (26.3 -> 25.0 m/s, no input, deck yaw steady at ~20 deg):
- TU3's camera **sways hard with the board steady**: yaw 10 -> 31 -> 10 -> 18 deg within ~1.3 s, roll +-1.5 deg: the speed
  shake (amplitude 6 from 26 m/s), as the code says (R, measured).
- Fast band (9-tick high-pass) and tick-to-tick, same speed (port: boost run, 0.30 trucks, same road):

  | | yaw fast rms | yaw step-change rms | pitch fast rms | roll |
  |---|---|---|---|---|
  | TU3 25-26 m/s (1620..1686) | 0.58 deg | 0.26 deg | 0.28 deg | +-1.5 deg |
  | TU3 22-23 m/s (1900..1968) | 0.36 | 0.26 | 0.28 | +-1.5 |
  | port 25-26 m/s | 0.11 | 0.04 | 0.09 | 0 |
  | port 39-40 m/s (wobble on) | 0.17 (0.14 without shake) | 0.05 | 0.10 | 0 |

- **Port difference found (R):** the port draws its camera from the orientation trackers (`CameraRig::update` sets
  `view_.yaw / pitch / roll` from `orientation`), not from `frame.basis`, where finish_frame applied the shake rotation; TU3
  draws CameraMan+16, the shaken frame (82DFFEB0..FEBC). So the port's view has the shake only through the translation (Rig+320
  -> the positioner moves -> the trackers re-aim) and no roll at all. Not yet changed: it would make the port's camera rougher
  (towards TU3), and the user's complaint is the opposite, so the high-speed TU3 ride comes first.
- Not covered yet: TU3 at 35-45 m/s (the band the user's "buzz" was in; the port's camera there does not follow the board's
  wobble, see the 1. correction).

No difference between the port and TU3's code was found in either path. Retail evidence for the camera is thin: the TU3
traces have no camera fields, the DRK clips are Replay Editor footage, and `M:\videos\Videos\2026-10-29 18-04-46.mp4`
(retail cannonball speed glitch, live camera) has only ~1.5 s rides after each landing at unknown speed; there the camera
drifts ~2 deg in the last second with ~0.6 deg of high-pass jitter (registration of the background, 60 fps).
`--no-camera-shake` turns the speed shake off in the port (HOST test switch).

## Tuning: config.ini [dev] (HOST, 2026-11-12)

User, 2026-11-12: "i think the speed wobble is fine, but case were at higher res can we add a speed wobble config in the dev
section of the config file". Three keys (playtest_config.hpp; flags of the same names; unset = TU3, and the TU3 values leave
the run bit for bit unchanged: the default-config ride's 135 WOBBLE lines and every camera / deck line match the run before
the change):

| Key | Range | What it scales |
|---|---|---|
| `speed_wobble_strength = 1` | 0..5 | the mode's amplitude multiplier (so the trucks' wobble) and the SpeedWobble+36 the turn conditioner reads (GraphSkater::set_speed_wobble_tuning). At 0 the steering tilt above the start speed is still halved, as SpeedWobble does while active. |
| `speed_wobble_start = 0` | -20..50 m/s | added to the mode's activation term: moves the start (and end) speed |
| `speed_camera_shake = 1` | 0..5 | camera_shake/default AmplitudeMin / Max (the speed shake); the landing impulse keeps its size |

Hidden muted rides, 40 m/s flat (wobble_flat.txt, 0.30 trucks, scratch copies), ticks 75..140, 15-tick high-pass:

| config | max \|wobble disp\| | wobble active ticks | deck heading p-p | camera yaw p-p | camera pitch p-p | camera - deck y p-p |
|---|---|---|---|---|---|---|
| defaults (1 / 0 / 1) | 0.0541 | 89 | 2.91 deg | 1.51 deg | 0.79 deg | 4.3 cm |
| strength 0.5 | 0.0271 | 89 | 1.43 | 1.52 | 0.79 | 4.3 |
| start +20 (starts at 45.9 m/s) | 0 | 0 | 0.03 | 1.53 | 0.79 | 4.3 |
| camera shake 0 | 0.0541 | 89 | 2.91 | 1.17 | 0.46 | 0.8 |
| start +20 and camera shake 0 | 0 | 0 | 0.03 | 1.17 | 0.46 | 0.8 |
| (`--no-camera-shake`, 2026-11-11) | | | 2.91 | 1.17 | 0.45 | 0.9 |

So `speed_camera_shake` is the key that calms the camera; `speed_wobble_strength` / `_start` change only the board.

## Open / not done

- `PhysState_Skitching::UpdateSkateboard` 82D4AC38 also runs the wobble; the port has no skitching physics state.
- `PhysOut_SkateboardMotion+180 mSpeedWobbleTilt`: no reader found (I). The debug string `speedWobble=%f,
  speedWobbleBlend=%f` (820727B4) has no code reference.
- The COM height input: the port uses |animation COM - animation board| (82BEBF88's vector); the test feeds TU3's physical
  COM height as a stand-in for |Skeleton11008| (not traced) (I). The port's two are equal at speed.
- The user's exact symptom was not given. If "speed wobble" meant the board's roll / squish after landings, that is
  `SkateboardWobble` 82BF2E48 (`deck_wobble.hpp`, physics_deck_wobble), a separate system not examined here.

## Reproduce

```
:: TU3 fit (needs research/private/speed-wobble)
skate3_ground_riding_tests --tu3-wobble "..\skate 3 data\game\data\big\db.big" research\private\speed-wobble\tu3-wobble-stretches.txt
:: port, hidden, from the repo root (a COPY of a save with the wanted truck tightness in SCRATCH\profile)
skate3_deck_viewer.exe private\board-v4.s3deck "<inst>\maps\University.skate" --physical-skater --anim-assets "<inst>\assets" ^
  --profile-dir SCRATCH\profile --career-progress-save SCRATCH\cp.s3host --hidden --mute-audio --no-controller --no-menu ^
  --script-input wobble.txt --spawn-yaw -167 --wobble-trace --pad-record SCRATCH\port --frames 2
:: wobble.txt:  0 spawn 316.79 74.11 -418.64 / 0 hold A 40 / 70 boost 38 / 330 end   (29.6 m/s: spawn 310.425 74.09 -425.205,
::              --spawn-yaw -160.3, boost 27.6)
```
