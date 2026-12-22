# Online game speed (Xbox 360 TU3)

Why Skate 3 plays faster online, read from the TU3 code. R = RECOVERED (read from code), I = INFERRED.
Addresses are TU3 (`tu3-mapped.bin`, partial-symbol DB `sk83_tu3.i64`, worked on the copy `sk83_tu3-onlinespeed.i64`).

## Result

- **With at least one other player in the session, the game's tick timer runs at 62 Hz instead of 60 Hz.**
  Game logic still steps a fixed 1/60 s per tick, so the online game runs **62 / 60 = 1.0333x real time (3.33% faster)**.
  The rate controller can choose 58 to 62 Hz. For normal pings it pins at its top clamp, so the speed stays constant (R mechanism, I steady state, see below).
- A session with only the local player runs at 60 Hz (rate fixed at 1.0) (R).
- Equivalent frame periods: 62 Hz = 16129 us (Xbox `TimerPeriod` = 10000000 / 62 = 161290 x 100 ns).
  The comp community's PS3 values: the S3Native menu's 16154 us (`3F 1A`) = 61.90 Hz = 3.17%, the closest value
  a one-byte edit can reach. The RPCS3 trainer's 16410 us = 60.94 Hz = 1.56%, about half the real speed-up.
- **Port:** set `online_speed_scale = 62.0 / 60.0` (1.033333) instead of 16666 / 16410. As a percentage that's 3.333%.

## Mechanism

### 1. The game is paced by a timer whose rate can be changed (R)

- `XBox2ExecutionMan::Init(int hz)` 82966588: `TimerHz = hz`, `TimerPeriod = 10000000 / hz` (100 ns units), waitable timer.
- `XBox2ExecutionMan::SetTimerHz(int hz)` 82966910 (vtable 823170D8 slot 13, +0x34): `TimerHz(+0x20) = hz; TimerPeriod(+0x18) = 10000000 / hz`.
- `XBox2ExecutionMan::timerThread` 82966930: self-correcting. Each tick it measures the real interval, averages the error over 60
  samples (+0x80 / +0x448), re-arms at `TimerPeriod - avg error`, then bumps `AppMan+0x48` and wakes the main loop. So the tick
  rate tracks whatever `SetTimerHz` last set.
- `AppMan::MainLoop` 82965C90 runs one `GameModule::Update` 826D78B0 per timer tick. The sim steps a fixed 1/60 s
  (`Simulation::SimUpdate1/2` use 0.016666668), so a higher timer rate means faster game time.
- `main` / `systemInit` set 60 Hz at boot (`AppMan+64 = 60`, `Init(60)`).

### 2. Online, `OnlineNetwork::UpdateInputRate` re-sets the timer rate every update (R)

`Sk8::Net::OnlineNetwork::UpdateInputRate` 82746FC0, called from `OnlineNetwork::Update` 82744E08 (vtable 8230F394 slot 1),
which `SimController::Update1` 8285C928 calls every game update:

```
if (player command-queue count (vector +0x148..+0x14C) == 1)  rate = 1.0          // only the local player
else {
    maxPing = max(0, ping[0..5])                     // +0x884..+0x898, per-player ping EMA (ms), UpdatePing 82746CE8
    target  = clamp(maxPing * 60 * 0.001 + 0.5, 14.985, 44)    // ping in ticks, at least ~15 ticks
    x       = clamp(queueCount / target, 0.96, 1.04)            // queueCount = SyncChecker mFreeChecksums size (deque +0x1C)
    rate    = rate * 0.9 + x * 0.1                   // +0x8B4 (S2 name mUpdateRate), starts 1.0 (ctor 82744748)
    var     = var * 0.9 + (x - rate) * (x - rate_old) * 0.1      // +0x8B8
}
ExecutionMan->SetTimerHz((int)(rate * 60.0 + 0.5))   // vtable +0x34
```

Constants (R, read from the image): 60.0 @83034ED8, 0.5 @8209975C, 0.001 @82063A48, 14.985 @822F8F58, 44.0 @820DDEA8,
0.96 @8208EE20, 1.04 @822F8F5C, 0.9 @820997B8, 0.1 @820641A8, 1.0 @8231A844.
The possible timer rates are 58, 59, 60, 61 and 62 Hz. 62 Hz needs `rate >= 1.025`.

### 3. What `queueCount` is (R)

- `SyncChecker` ctor 82747630 sets `mQueueSize = 45`. `SyncChecker::Reset` 82747D40 fills `mFreeChecksums` with 45 entries.
- `SyncChecker::GenerateChecksum` 82747BE8 (from `OnlineNetwork::OnSimulate` 82745120, once per simulated tick) pushes one entry {frame, CRC}.
- `OnlineNetwork::SendCommands` 82744E50 (from `SimController::GenerateSyncCommand` 8285CD18, at most once per update) pops one
  and attaches its CRC to the outgoing command message. If the count is <= 1 it sends nothing (heartbeat only).
- So `queueCount = 45 - (frames sent but not yet simulated)`, which is 45 minus the frames in flight, at most 44 (the same as the 44 cap on `target`).

### 4. Steady state: 62 Hz (I, from 1-3)

Each update sends at most one frame and simulates at most one (`GetCommands(tick + 1)` needs the host's aggregate for that frame).
Frames in flight are therefore about the round trip to the host in ticks, plus however far this peer is ahead of the slowest peer.
With `target >= 14.985`, the ratio `queueCount / target` stays at or above 1.025 while frames in flight are <= ~29 ticks (~480 ms)
and max ping is under ~240 ms. Above that, `target` grows with ping and the limit tightens to ~22 ticks (~360 ms).
Normal sessions sit far inside this, so `x` clamps to 1.04, `rate` converges to 1.04 and `SetTimerHz(62)` holds every update.
That fits the community's report that online is consistently faster.
Only a very laggy peer, or one far ahead of the others, drops below 62 Hz (temporarily 61, 60 or less) until it settles.

### 5. Related (R)

- `Simulation::OnRequestSetSimRate` 82857EC8 (slow motion, `cMsgSetSimRate`) forces 1/60, i.e. `SetTimerHz(60)`, in a network game.
  `UpdateInputRate` overrides it on the next update. Slow motion is off online.
- The timer change is the whole effect. Per-tick game logic (physics dt, FE dT = 16) is unchanged online.

## PS3 cross-check (BLUS30464)

- The same controller exists at `0x004AC8D8` (TOC 0x1842B50). It uses the same constants (0.06 = 60 * 0.001, 14.985, 44, 0.96, 1.04, 0.9, 0.1,
  60.0, 0.5, initial 1.0) and makes the same `SetTimerHz((int)(rate * 60 + 0.5))` call through the execution manager (vtable +0x38) (R).
- The 16666 us global at 0x0194FC94 is presumably the PS3 execution manager's timer period (1e6 / Hz). That also explains why the game keeps
  rewriting it online and why the comp menu re-applies it every frame (I; the PS3 writer was not traced).
- The "online no desync" EBOOT differs from the others in two places only. It restores 0x00D52B38 (`stw r9,0x2C(r31)`, the air-timer write
  that the "No Air Timer" EBOOT NOPs) and changes 0x004ADF88 `cmpw cr7,r9,r0` to `cmpw cr7,r9,r9`. That function is next to the PS3
  online code. Neither change affects the timer (R).

## No backlog after slow frames (2026-12-12, Community Edition; ported 2026-12-22)

A tester's clip (8-20 fps, then 165 fps): "the game sped up as his fps went up". The main loop runs at most 8 ticks a frame and a
frame counts at most 0.25 s, but it kept the time past those 8 ticks in its accumulator: a run of slow frames built a backlog that
the ticks paid back 8 a frame once the frame rate rose, so the game ran several times too fast until it was paid. main.cpp now
drops that time after the tick loops (live and real-time script), keeping at most one tick: under ~7.5 fps the game still runs
slower than real time, it never runs faster. A rate-limited log line `GAME_CLOCK behind real time: N s dropped` (at most every
10 s) shows it in last_run.log. Checked there: about 5 fps drops ~3.3 s every 10 s, which before stayed owed (13 s after 40 s, all
fast-forwarded on recovery).
