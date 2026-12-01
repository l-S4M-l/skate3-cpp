# Pad poll rate (how often the game reads the controllers)

User, 2026-11-18: "add 60hz polling to the controller instead of the unlimited were doing". Branch `pad-60hz`.

## TU3 (Xbox 360 Title Update 3): one read per timer tick

RECOVERED from the partial-symbol TU3 database (a working copy, 2026-11-18; scripts `research/private/tu3/symbols/pad60_*`):

- The only pad read is `XamInputGetState` (thunk 82F9CB14), through `XInputGetState` 82EE22C0, called only by
  `cXenonPadDevice::SampleButtons` 8296D3D0 (which also sets rumble). Its chain: `cInputDeviceMgr::PollHardwareForInput`
  8296D288 (every pad) <- `Sk8::Input::InputManager::PollHardwareForInput` 82698FA8 <- `Sk8::Sk8AppMan::TimerCallback`
  826D6098 <- `XBox2ExecutionMan::timerThread` 82966930 (its own thread, raised priority, processor 5). No other path reads
  the hardware.
- The timer thread ticks at `TimerHz`: 60, or 62 online (`OnlineNetwork::UpdateInputRate` 82746FC0 -> `SetTimerHz`
  82966910, research/ONLINE_SPEED.md), or slow motion's rate (`Simulation::OnRequestSetSimRate` 82857EC8, sim_rate.hpp).
  Each tick it calls TimerCallback (the read), then ExecutionMan's update, then wakes the main loop.
- TimerCallback's `cPadCache::CacheInput` 8296D0D0 copies the sample into two 30-entry rings, SIM and PRES.
  `AppMan::MainLoop` 82965C90's `Sk8AppMan::PreUpdate` 826D34B8 calls `InputManager::LastInput` 82699230 for SIM: it keeps
  the newest sample (older ones are dropped), runs `cInputPad::Update` 82966F30 for the four pads (button edges, a 3-update
  settle count, auto-repeat 24 / 12 updates), and the loop runs `GameModule::Update` 826D78B0 only when a new sample came.
  So each game tick reads the pad once, just before it simulates.
- `GameModule::Render` 826D7E20 drains the PRES ring once per drawn frame (its own cInputPad set): the render side sees the
  newest timer sample, never a separate read. Which ring the menus read (cMenuInputSk8 82699370...) was not checked (INFERRED:
  either way, the values change only at timer ticks).

## The port

Before 2026-11-18 the deck viewer read the pad manager once per presented frame (`g_pads->poll`, up to `max_fps`, 300 by
default, unlimited with 0), and the 60 Hz ticks took the frame's pads.

Now (`tools/deck_viewer/main.cpp`, "==== pad poll rate ====", config.ini [dev] `pad_poll_hz`, `--pad-poll-hz N`):

- `pad_poll_hz = 60` (default): a frame that is going to run a game tick reads the pads first (the accumulator already holds
  the frame's time, so `accumulator >= step` with the sim not held means a tick runs), so every tick gets a read taken just
  before it, as on the 360, at the game timer's rate (60 a second; 62 with `online_speed`; slow motion's rate). While the game
  is held (menus, pause, the Free Play picker, the debug camera: no ticks) a clock at the same timer rate reads instead.
  HOST safety: with no hold and no tick for 0.25 s it reads anyway.
- `pad_poll_hz = 0`: every presented frame (the old behaviour).
- Any other value N (1..1000): a plain N Hz clock (a phase accumulator; a late frame drops the backlog).
- Frames between reads keep the last read, so every per-frame reader (the menus' `menu->frame` buttons, `decode`'s
  previous-pad edges, the marker / dropper / RB edge detectors, the debug camera) sees each read once: no press is doubled.
  A press shorter than a read period (16.7 ms) can be missed, as on the 360.
- The pad manager's `poll(slots, seconds)` gets the time since the previous read (RPCS3's keyboard lerp in 10 ms steps, the
  DS4 stick smoothing passes, the 2 s config-file check).
- PlayStation pads: the HID worker thread still reads every report (wakes on each report, 4 ms timeout; DS3 every 4 ms); a
  read takes the newest one, so PS pads are sampled at the same rate as XInput pads.
- `input_delay_ms`: the delay line now holds the reads (one entry per read, not per frame); every frame still takes the
  newest read that is at least that old.
- `--virtual-pad` scripts and `PAD_STATE frame=N` count reads (`frame` = poll() calls), so at the default a script's
  `60-120:cross` is one to two seconds of reads.
- With `--pad-trace` a `PAD_POLL` line a second gives reads / presented frames / game ticks per second; the scene start logs
  which mode is on (`PAD_POLL once per game tick ...`).

Not changed: scripted input (`--record`, `--script-realtime`, `--menu-input`) never went through the pad manager; F8 and the
keyboard keys read the window, not the pads; the controller config app (`skate3_controller_config`) polls on its own.
