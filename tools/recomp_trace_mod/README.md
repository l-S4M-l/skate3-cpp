# TU3 trace / replay mod (ReXGlue recomp)

A mod DLL for the ReXGlue recompilation of Skate 3 TU3 (`Skate3Recomp-Windows`, `skate3.exe` + `rexruntime.dll`) that
records what the real game code does each skater tick, in the same TSV columns as the port's `--pad-record`, and can
replay a pad script into the game. Purpose: ground truth for physics questions (first one: the Nate pop) without guessing
from listings. Host tooling only; it reads guest memory and swaps function pointers, it ships no game data.

## How it hooks

- The recomp's `XInput1_4.dll` is a proxy modloader: at startup it `LoadLibrary`s every DLL under `Mods\` (recursively)
  and forwards the XInput exports to System32.
- Guest memory: `rex::Runtime::instance()` and `Runtime::virtual_membase()` are exported by `rexruntime.dll`; host
  address = membase + guest address; guest data is big-endian.
- Function table: `Memory::InitializeFunctionTable` (rexruntime `0x18036C840`) puts it at guest image base + image size
  = `0x831B0000`, size code size x 2 + 0x20000; one 8-byte host pointer per 4-byte guest instruction from the code base
  `0x82380000`. Every recompiled indirect call (vtable / `bctrl`) loads `[base + 0x831B0000 + (target - 0x82380000) * 2]`
  and calls it (checked in `skate3.exe` at `0x14013217D..0x14013218F`). Swapping an entry therefore hooks every
  indirect call of that guest function; direct `bl` calls are not affected.
- Host functions are `void(PPCContext& ctx, uint8_t* base)`; `PPCContext.r3` is at offset 0 (the recompiled
  `82D33160 li r3,202; blr` is `mov qword ptr [rcx],0CAh; ret`). On start the mod calls that function through the table
  with a zeroed context and requires 202 at offset 0 (self test); nothing is hooked if it fails. Other slots, read from
  the code of 82D33168 / 82D33178 (host `0x143767960..`): r1 +0x10, r4 +0x20, r5 +0x28, r11 +0x58, r12 +0x60, LR +0x100.
  Do not call guest functions with non-zero junk in the context: a probe that filled every slot (r1 and LR included)
  crashed the game at startup (2026-10-30).
- Guest addresses >= `0xE0000000` live at host base + address + 0x1000 (skate3.exe's loads / stores:
  `cmp edx,0E0000000h; setae r9b; shl r9d,0Ch`).
- The per-tick recording runs inside `__try` (built with `/EHa`); after 3 faults it stops instead of crashing the game.
- Pad: the proxy's `XInputGetState` keeps the System32 function in a function-local static and ends in `jmp rax`
  (`+0x33 mov rax,[rip+disp32]`); the mod checks those bytes and swaps the slot. Recording logs the state returned for
  user 0; replay substitutes the scripted state.

## Files (in the mod folder, e.g. `Skate3Recomp-Windows\Mods\TU3Trace\`)

- `tu3_trace.dll` - built from this folder (`cmake -S tools/recomp_trace_mod -B build-recomp-mod -A x64`,
  `cmake --build build-recomp-mod --config Release`).
- `tu3_trace.ini` - tick hook(s), the deck body and physics state chains, extra watches, the replay script (a commented
  default is written on first run).
- `tu3_trace.log` - startup checks, installed hooks, and every 10 s the hook-call / pad-read counts.
- `recordings\tu3-<time>.trace.tsv` / `.script.txt` - one row per tick hook call: the port's columns (`tick buttons lt rt
  lx ly rx ry phys phase trick_active state tree action trick x y z vx vy vz speed pitch_deg roll_deg yaw_deg`; columns
  the mod cannot fill are `-`), then `this` (r3), `pad_reads`, `replay_tick` and the watches. The script holds `TICK pad
  ...` lines the port's `--script-input` reads.

- `recordings\tu3-<time>.blocks.bin` - raw snapshots of whole guest objects (see below). About 14 KB a tick (50 MB a
  minute); capture stops at `blocks_max_mb` (4000). `blocks=0` in the ini turns it off.
- `recordings\tu3-<time>.calls.tsv` - one line per call of the `call=` probes.
- `recordings\tu3-<time>.SKATER.P` - a copy of the save's skater file at the start of the recording, and in the script a
  `# skater:` comment with the riding fields the game applied (style, posture, stance, truck, wheel, gestures). A recording
  is only comparable with a port run that uses the same skater (2026-11-22: a whole round of pop work compared against the
  wrong one).

## Keys (only while the game window has focus)

- F8: load the replay script and play it from the next tick (pad 0 is overridden until it ends).
- F7: marker comment in the script. F6: start a new set of recording files (from the next tick).

## Chains

`this` (r3 of the tick hook), `gm` (the GameModule, needs `context_hook`) or a guest hex address, then `+HEX` / `-HEX`
(add) and `*` (read a u32 guest pointer), separated by spaces. Example: `deck=this +1A4 * +18 * +4C *` (illustrative only).

## Blocks, phases, call probes (2026-11-22)

Purpose: one recording should answer questions nobody had when it was made. Instead of picking fields, the mod stores
whole objects, several times a tick.

- `phase_hook=GUEST N`: a Player function reached through an indirect call. The defaults are the ten per-tick calls of
  `PhysicalPlayerHiLOD` (vtable 82328688 slots 7..16) that `RunPhysicsJobs 8275F1E8` makes for every physical:

  | phase | function | what has happened when it is captured (measured in a real run) |
  | --- | --- | --- |
  | 1 | 82DB4048 Update1_ProcessInput | Processed inputs filled (deck velocity +400, COM +592 ...), animation pose in the Skeleton |
  | 2 | 82DB5588 | jump counter / jump reference copied into Processed |
  | 3 | 82DB5FA8 Update2_SystemLogic | state changes (SetPhysicsState calls Exit / Enter here) |
  | 4 | 82DB6050 | |
  | 5 | 82DB6120 Update3_State | the state's Update: state object, forces and targets on the deck, skeleton placement |
  | 6 | 82DB62F8 | |
  | 7 | 82DB6CF0 Update4_PostEngineAdjust | the engine step and post-physics (deck body, contacts in SkateboardBody) |
  | 8 | 82DB6698 | |
  | 9 | 82DB6EC0 Update5_ProcessOutput | PhysOut filled |
  | 0 | 82DB6CB0 (the tick hook) | end of the tick: the `.trace.tsv` row |

- `block=NAME SIZE_HEX PHASES CHAIN`: a raw memory block captured after those phases (`all`, `end` = phase 0 only, or a
  list). Defaults: player, processed, state, wipeout, skeleton, reckoning, selector, skelctl, skateboard, boardbody,
  boardparts, body0..5, deck, physout and its children, skelcollision, skelbody, p734, actor, animiface, mgiface,
  playertable, cacrecord, gesturedrv,
  gesturedev, stickring (chains and the fields known so far are in the ini's comments). A block is written as a full copy
  when its address changes and every `keyframe_ticks`, otherwise as the bytes that changed; unchanged blocks cost nothing.
- `call=NAME GUEST`: logs every indirect call of a guest function: tick, the last phase captured before it, r3..r6, the
  caller (LR) and the result (r3 on return), and `mine` = 1 when r3 is the local Player or a PhysState of it. Direct `bl`
  calls cannot be seen (the function table only serves indirect calls). Defaults: Enter / Exit of the air and ground states.
- An ini from before the block section gets it appended on the next start.

Reading: `tu3_blocks.py` (same folder).

```
python tu3_blocks.py info FILE.blocks.bin
python tu3_blocks.py get FILE.blocks.bin processed 250 f32 3 --phase all --ticks 320..323    # COM, every phase
python tu3_blocks.py changes FILE.blocks.bin state --ticks 400..400                            # which words changed, per phase
python tu3_blocks.py find FILE.blocks.bin processed 1.71 --tick 400                            # where is this float
```

As a module: `BlocksFile(path).snapshots()` yields one `Snapshot` per captured phase (`.tick`, `.phase`,
`.value(block, offset, type)`, `.get(block)`).

## Checks

- `tu3_trace_selftest.exe OUT_DIR` (built with the DLL) runs the recorder against a fake guest address space: state object
  swaps, a missing object, a 128 KB block rewritten at once, quiet ticks, an F6 split; `python tu3_blocks.py verify
  OUT_DIR` rebuilds every block and compares hashes (63000 captures, 0 bad on 2026-11-22). A second argument sets
  `blocks_max_mb` to check the cap.
- Real game, unattended: `run_hidden.ps1 -Folder <stand-in> -UserData <copy>` starts a STAND-IN copy of the recomp folder
  (skate3.exe, rexruntime.dll, XInput1_4.dll, .sce-community-edition.json, Mods\ with the new DLL; `game` and `dlc` as
  junctions to the real ones, removed with `rmdir` before the copy is deleted) on a hidden desktop, muted, with every pad
  reported unplugged (`TU3_TRACE_NO_PAD=1`) and its own `--user_data_root`. The front end's background world ticks a
  Player about 20 s after start with no input. Runtime options the recomp has (rexruntime cvars, `--name=value`):
  `headless`, `audio_mute`, `user_data_root`, `input_backend`, `window_width` / `window_height`, `log_level`.
  2026-11-22: 10 hooks x 60 calls a second, 32 blocks, no fault, 33677 values read from the blocks equal to the old watch
  columns of the same rows, mod cost 0.5 ms a tick.

## Unattended runs (HOST test switch)

`TU3_TRACE_AUTO=FILE` together with `TU3_TRACE_NO_PAD=1` plays a pad script in the real game with nobody at the
controller (user 0 reads as a connected pad that only the file drives). FILE lines: `press TICK BUTTONS_HEX TICKS` (a
button at a session tick: the menus), `line PATH` (the pad script, started once the skater has stood still on the board),
`still TICKS`, `ymin Y` / `ymax Y` (the deck height range that tells the world from the front end), `after TICKS` (the
process ends this long after the script), `poke ADDR VALUE` / `pokeptr PTR OFFSET VALUE` (guest words kept at a value,
hex). Run it through `run_hidden.ps1` on a stand-in copy of the recomp, never on the user's folder. Example files and
the two recordings of 2026-11-22: `research/private/tu3/natepop-realrun/` (see research/NATE_POP_TIMING.md section 18).

Check the recording's `.script.txt` before trusting a run: it holds the pad the game last read before each tick. With no
controller switched on (2026-11-23) the runtime probes XInput about once a second; under `TU3_TRACE_NO_PAD` the mod now also
answers XInputGetCapabilities / GetKeystroke / GetBatteryInformation for user 0, which brings the front end back to a read on
every poll (the 6-tick menu presses work), but in game the pad was still taken only every ~67 ticks (the sim runs ~170 ticks a
second there), too coarse for tricks. The 2026-11-22 runs did not show this; a switched-on controller is the untested guess
(research/BUGFIX_NOV20B.md round 5).
