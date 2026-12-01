# Shared agent instructions

These instructions apply to this Skate 3 C++ repository. Read `PROJECT_MEMORY.md`
and `HANDOFF.md` before substantive work. Claude reads the same files through
`CLAUDE.md`. The user's current instructions take precedence.

## Continuity

- `HANDOFF.md` is the single current cross-agent checkpoint. Preserve its v1
  headings and replace stale state with the actual current state. Do not copy an
  old chat prompt over newer work.
- Update it after a meaningful milestone, before stopping or handing off, and
  before context exhaustion. Include unfinished edits and failed checks. Start
  that checkpoint early enough that another agent can continue without the chat.
- Put stable preferences, reference locations and durable decisions in
  `PROJECT_MEMORY.md`; put detailed findings and proof in `research/`. Link them
  from the handoff instead of duplicating reports.
- At startup check Git status, branch, HEAD and relevant files. A handoff is a
  checkpoint, not permission to discard changes or proof that an old binary is
  current. Check the user's current task before resuming the next physics item.
- On another machine, resolve the repository and sibling reference paths locally.
  Do not reuse historical G:/F: paths or deleted feature branches.

## Project rules

- **BUILD FROM THE USER'S OWN GAME (user requirement, 2026-11-03; applies to all work).**
  The finished rewrite must be buildable from nothing but a user-supplied Skate 3
  ISO or `default.xex` (plus the TU3 title-update package). Design every feature,
  asset, tuning value and tool around that:
  - Read data from the retail files (directly at runtime, or through an installer
    step in `tools/prepare_game.py`); never depend on hand-made, copied or
    Rust-pipeline-converted files without a retail-based generator.
  - Prefer values read from retail data (`db.big`, archives, the TU3 image) over
    constants typed into code. Anything that cannot yet come from retail files must
    be labelled PROVISIONAL and listed in `tools/installer_manifest.json`.
  - Every new runtime input gets an entry in `tools/installer_manifest.json` with its
    producer and status, and a check that regenerating it from retail files works.
  - IDA, Rust references and captures are research aids only; nothing the build
    needs may require them. Never ship or commit retail assets.
  See `research/RETAIL_BUILD_PIPELINE_AUDIT.md` for the current state.
- Target: native C++ Skate 3 Xbox 360 TU3, Easy; prioritize physics and feel.
  Consult existing implementations before inventing replacements. Keep the C++
  runtime; references do not change the implementation language or target game.
- Skate 1 source, Skate 2 Rust, Skate 3 Rust and ReXGlue are references. Verify
  transferred behavior against Skate 3 evidence; never equate matching names,
  passing differentials or successful rendering with Xbox hardware parity.
- Preserve instruction/iteration/tie order and explicit numerical backends.
  Do not hide gaps with guessed physics constants, clamps or fallback mechanics.
  Existing provisional playtest guards must remain clearly identified as such.
- Record evidence as RECOVERED, INFERRED or PROVISIONAL, including game/build,
  addresses, data provenance, arithmetic policy, tests and remaining uncertainty.
  Keep the unresolved base-XEX/TU3 identity/signature warning visible.
- **A fresh clone plus the player's own game files is all a developer needs (user rule, 2026-11-17):** "i want person
  that picks up the codebase from github to have everything they need bar the game files to build it". The game files
  live only in the ignored `skate 3 files/` (ISO, Title Update, DLC; `SETUP.cmd` takes them out of their containers
  unchanged into `skate 3 files/prepared`). Game-derived code (TU3 transcriptions, native shaders) is made by the build
  into `build/<preset>/generated`; files the game derives from the retail data are built by the game itself at run
  time (`tools/retail_cache`, `local/cache`). Your own machine's files (saves, profile, keys, caches) go in the ignored
  `local/`. Never add an input that only one PC has: no new reads of `private/`, sibling folders or absolute paths
  (the ctest `no_new_private_reads`, `tools/setup/private_reads_allowlist.txt`). See `research/DEV_SETUP.md`.
- Proprietary images, disassembly and IDA databases (research aids) stay in ignored `research/private/`. Generated
  game code and game data are never committed.
- Do not modify either Rust reference without explicit user instruction. Preserve
  attribution/license notices for any applicable reused source.
- Do not touch RPCS3 files, settings, processes or assets; this restriction is
  retained from the merged developer handoff.
- Preserve other contributors' edits. Coordinate shared interfaces and CMake
  changes; do not overwrite another agent's active checkpoint or implementation.
- The user consolidated this checkout on `main`; do not recreate deleted branches
  automatically. Do not commit, push or publish unless the user requests it.
- Run checks appropriate to the change. Record the exact build directory,
  configuration, command and result; distinguish a fresh build from running
  existing binaries. Never silently omit optional generated-builder tests.
- Test runs must be silent: the user games and records on this PC and hears
  them. `--hidden` viewer runs mute all audio by default (pass `--hidden-audio`
  only for work on the audio itself; on the `sounds` branch prefer
  `--audio-out null` or `wav:<path>`, which run the audio but play nothing).
  That is for automated runs only. Builds the USER launches have sound (user
  rule, 2026-11-17: "make all test builds have sound please and put it in the
  rules"): a `.TESTING BUILDS\<name>.bat` launcher never passes `--mute-audio`.
- Every `.TESTING BUILDS\<name>.bat` launcher passes `--config "%~dp0config.ini"`:
  the one shared `.TESTING BUILDS\config.ini`, so all test builds play with the
  same settings (user, 2026-11-17: "a global config file in the root of the
  testing build cause i want the same settings for all"). No launcher makes or
  reads a config of its own build; a build that lacks a setting only warns.
- Test runs must not read the user's controllers either: `--hidden` turns real gamepads off (`--hidden-controller`
  only for input work), so a test skater never moves or accepts anything from the user's pad.
- Typed text goes through the one text-entry framework (user rule, 2026-11-12):
  any UI that needs typing opens `assets::TextEntryPopup` (the game's own
  `popup/sk8popup` movie) over its screen and edits through `assets::TextEdit`.
  No per-screen key handling, no typing on the menu screen itself. How it works
  and how to add an entry: `PROJECT_MEMORY.md` "Text entry".
- Never convert game files. Read every asset straight from the retail `.big`
  archives (and the retail audio / movie files) at runtime: no offline
  extract / convert / bake step whose output the game then loads. Caches the
  game builds itself at runtime from the retail files are fine. Where a
  converted input still exists, add a direct reader instead of a new
  converted file, and list any remaining one in `research/RETAIL_DIRECT.md`.
- Open files through `skate3::io` (`platform/include/skate3/io/long_path.hpp`):
  its ifstream / ofstream / filesystem calls use `\\?\` paths, so the game
  runs from any folder depth (Windows' 260-character limit). Wrap Win32 / CRT
  path arguments in `skate3::io::long_path(p).c_str()`. The ctest
  `long_paths_runtime_opens` lists plain opens in shipped code;
  `skate3_long_paths_check <repo> --fix` rewrites them
  (`research/LONG_PATHS.md`).
