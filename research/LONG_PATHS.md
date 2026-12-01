# Long folder paths (Windows MAX_PATH)

Branch `long-paths` (2026-11-11). Playtesters reported that the game breaks when the playtest folder sits deep, for example
under `Downloads\...\...`. Until now the README told them to unzip somewhere short like `C:\Games`.

## TU3

None. This is a HOST problem of the Windows port: the Xbox 360 game opens `game:\data\...` paths on its own file system,
and no TU3 code or data is involved. Nothing here changes game behaviour: every file opens exactly as before, only the
path string handed to Windows changes.

## Cause (RECOVERED: Microsoft's "Maximum Path Length Limitation" rules, measured on this PC)

- Win32 file calls reject a path over 260 characters (`MAX_PATH`). The exceptions are:
  - an extended-length path (`\\?\C:\...`, `\\?\UNC\server\share\...`), which works up to about 32,767 characters;
  - a process whose manifest declares `longPathAware`, on a PC where the registry value
    `HKLM\SYSTEM\CurrentControlSet\Control\FileSystem\LongPathsEnabled` is 1.
- The registry switch is off by default, and testers can't be asked to change it.
- MSVC's `std::ifstream`, `std::ofstream` and `std::filesystem` pass the path through unchanged. A relative path is joined
  to the working directory first (GetFullPathNameW), so `private\...` opened from `<deep>\_internal` fails as well.
- The deepest files below the playtest root are up to 173 characters deep:
  - the installation's state graphs, e.g. `game_data\installations\<id>\assets\private\stock\data\state\livingworldentities\pedestrian\aigraph\*.xml`;
  - the DLC packs, e.g. `_internal\private\game-data\dlc\<42-char hash>\*.big`, 97 characters deep;
  - `_internal\work\retail-ui\authored\...`.
- So a root folder longer than about 87 characters already loses files.
- The current 654014 `launch.bat` warns above 60 characters.
- Measured on main d2b340c (no longPathAware manifest), started through a root folder of 183 characters:
  - The run exits after 7 s with `ERROR: Mission entry presentation needs the original frontend resources under work/retail-ui`
    and `Pause menu disabled: work/retail-ui not found`.
  - `run.bat` shows "The game closed with an error".
- This PC has `LongPathsEnabled = 1`. That is why cmd.exe, which is long-path aware, finds the deep files here. On a default
  Windows install its plain `if exist` fails as well. See "Tests" for how the runs below act like a default install.

## Change (HOST)

- `platform/include/skate3/io/long_path.hpp` (header-only, `skate3::io`):
  - `long_path(p)`: `std::filesystem::absolute` (GetFullPathNameW), then the `\\?\` or `\\?\UNC\` prefix. An empty path or a
    path that already starts with `\\?\` or `\\.\` is returned unchanged.
  - `plain_path(p)` removes the prefix again.
  - `ifstream`, `ofstream` and `fstream`: std streams whose constructor and `open` use `long_path`.
  - `directory_iterator` and `recursive_directory_iterator`.
  - The std::filesystem operations that touch the disk: `exists`, `is_regular_file`, `is_directory`, `status`, `file_size`,
    `last_write_time`, `create_directory`, `create_directories`, `remove`, `remove_all`, `rename`, `copy_file`,
    `equivalent`. The `file_status` overloads are forwarded unchanged.
  - Callers keep their ordinary paths, and log them as before.
  - It is visible to every target: the root `CMakeLists.txt` adds the include folder, and so do `viewer/`, `animation/` and
    `tools/feature_viewer/` for their standalone builds.
- The rewrite covers the 71 source files compiled into `skate3_deck_viewer` and `skate3_controller_config`:
  - every `std::ifstream` and `std::ofstream` object;
  - every `std::filesystem::` or `fs::` disk call and directory listing.
  - It was done by `tools/long_paths/long_paths_check.cpp --fix`, a mechanical rewrite with the same arguments.
- Win32 and CRT opens take `skate3::io::long_path(p).c_str()`:
  - `CreateFileW`: the `.skate` map mapping in `assets/src/skate_map.cpp` and the save flush in `assets/src/memcard_save.cpp`;
  - `MoveFileExW`: memcard saves, the career sidecar and the Vulkan pipeline cache;
  - `_fsopen` became `_wfsopen` for `SKATE3_FRAME_TIMES`.
- Directory listings return `\\?\` entries. Where a listing's path is kept or logged, it is rebuilt as `<listed folder> /
  entry.filename()`, which is exactly the path the old listing gave:
  - the DLC `.big` list (`cas_sources.cpp`);
  - content saves (`save_hooks.cpp`);
  - the proxy-world archive (`world_district.cpp`);
  - the loose controller config (`pad_config.cpp`);
  - the AI skater list (`main.cpp`);
  - `WorldDirectory::map` (`world_directory.hpp`).
- `tools/long_paths/long_path_aware.manifest` is merged into both shipped exes. It does nothing without the registry
  switch, and the code above doesn't rely on it.
- Tests:
  - `long_path_io` (`tests/long_path_tests.cpp`): every wrapper on a temp chain of files over 300 characters, by absolute
    path and relative to a working directory inside the chain, plus `MoveFileExW` and `CreateFileW`. The same plain
    `std::filesystem` call fails there.
  - `long_paths_runtime_opens` (`skate3_long_paths_check <repo>`) fails when shipped code opens a file without
    skate3::io. Its scope is the folders compiled into the two exes, minus tests, probes, the lab, the standalone collision
    and startup viewers and the physics demo.

### After merging a branch that adds plain opens

`long_paths_runtime_opens` fails and lists them. Fix them with:

    "<build>\Release\skate3_long_paths_check.exe" <repo> --fix

That rewrites the streams and filesystem calls and adds the include. A Win32 or CRT call (`CreateFileW`, `MoveFileExW`,
`fopen`, ...) is only reported: wrap its path argument by hand. In a merge conflict on a rewritten line, take the other
branch's line and run `--fix` again.

### launch.bat (playtest, not in the repo: apply when the playtest is next refreshed)

These are changes to `build-dist\Skate3Native-playtest\_internal\launch.bat` (654014). A copy of the changed file is
`long-paths-playtest-launch.bat` in the 2026-11-11 side-session notes folder. The two edits below are the whole change:

- After the installation check, add a second check through the `\\?\` form of the path:

      if not defined INST for /d %%I in ("%ROOT%\game_data\installations\*") do if exist "\\?\%%~fI\assets\private\stock\data\state\ActionGraph_OnBoard.stategraph" set "INST=%%~fI"

  The plain check fails past 260 characters on a PC without long paths; the prefixed one doesn't. INFERRED: `rmdir` and
  `dir` take `\\?\` paths in cmd, and the prefixed check finds the file here. The plain check stays for UNC roots.
- The length warning moves from 60 to 226 characters, with new text. The game reads its files at any depth. What keeps the
  260-character limit on a PC without long paths is starting the program itself: `_internal\skate3_deck_viewer.exe` adds
  33 characters to the root, so the root can be at most 226. The working directory, `_internal\`, can be at most 248.
  Past 226 the launcher warns and still tries, because a PC with long paths enabled starts it. The block after
  `:root_measured` becomes:

      if %_len% LEQ 226 goto root_ok
      echo WARNING: this build sits in a very long folder path (%_len% characters, Windows starts programs from up to 226):
      echo   %ROOT%
      echo If the game does not start, move the whole folder up a few folders and run it from there.
      echo.

### README / HOW_TO_ADD_GAME_DATA text for the next playtest

- README Setup step 1, now:

      1. Unzip this folder somewhere with a short path, e.g. C:\Games\Skate3Native-playtest
         (Windows can't open some game files if the folder is buried deep, like in Downloads\...\...).

  becomes:

      1. Unzip this folder anywhere (Downloads is fine: the game now loads its files from any folder depth).

- `game_data\HOW_TO_ADD_GAME_DATA.txt`: drop the "Keep the whole build in a folder with a SHORT path ..." paragraph (its
  last six lines).
- Add to the "NEW in" list: "the game runs from any folder (Downloads\...\... included); no more short-path rule".

## Tests (2026-11-11)

Test layout:

- `M:\S3LP\pt` is a copy of the playtest copy `M:\S3T\slim` (build 654014 layout). It was copied without
  `_internal\private\game-data`, which is a junction to slim's, read only.
- `M:\S3LP\deep\Users-tester-Downloads-skate-3-native\Skate3Native-playtest-654014-extracted-files\new-build-from-discord-november-2026\Skate3Native-playtest-654014\Skate3Native-playtest`
  is a junction to `pt`. That makes the root 183 characters, and the deepest file 356.
- Each run:
  - starts as `run.bat --hidden --no-controller --frames N [...]` through that root;
  - starts from a fresh copy of slim's save and `private\cas`;
  - writes its log to the session scratchpad `runs\`.
- This PC has long paths enabled, so a long-path-aware exe would work here anyway. The branch runs therefore use a copy of
  the branch exe with the manifest's longPathAware removed (`mt.exe`). It behaves like a default Windows install, the
  same as main's exe, which has no such entry. The as-built exe was run too.

| Run | Root | Result |
| --- | --- | --- |
| main d2b340c, 654014 launch.bat, University | 183 | exits after 7 s: `work/retail-ui not found`, "The game closed with an error" |
| main d2b340c, University | 10 | SHUTDOWN clean, 10 problem lines (baseline) |
| branch (no manifest), University | 183 | SHUTDOWN clean, validation 0; problem lines identical to the short-path run and to main's |
| branch (no manifest), Danny Way's Hawaiian Dream (`DLC_DW_MegaCompund.skate`, DLC pack E8CB22B7...) | 183 | world + start locator from `dway_park_00000000.big`; same problem lines as from the short path |
| branch (no manifest), Edit Skater: `--menu-open 1 --menu-screen MyCareerTeam --menu-input "150:select\|200:back,260:select\|"` | 183 | CAS thumbs + set from the bigs, `CAS_PHOTO saved to the profile's TeamData slot 1`, `PROFILE_SAVE written <deep>\game_data\profile\SKATER.P` (x2); same problem lines as from the short path |
| branch (no manifest), `--living-world` | 183 | 29 pedestrians, 13 vehicles, 3 AI skaters; same problem lines as from the short path |
| branch as built (with manifest), University | 183 | same as above |

Notes on the runs:

- Every run's log is the same as the matching short-path run, apart from the root, timings and the order of the SHUTDOWN
  lines.
- What was read: before three deep runs (living world, Edit Skater, Danny Way), the copy's own files got access times in 2020.
  - Afterwards 61 of the 1,037 files past 260 characters (through the deep root) had been read: 43 from
    `work\retail-ui\authored`, 15 from the installation and 2 team logos. The deepest was 303, the installation's
    `state\ActionGraph_OnBoard.stategraph`.
  - The Vulkan pipeline cache (`LOADING pipeline_cache saved` every run) was read too.
  - The DLC packs (280 characters) live in the junctioned game data, and the log shows them loading:
    `CAS_SOURCES 9 DLC packs`, the Danny Way world.
- Comparing each deep run's log with its short-path twin: with numbers normalised and the lines that print the root left
  out, no line differs.
- Build and tests: fresh Release build of `.TESTING BUILDS\builds\long-paths` clean (no warnings). ctest 170/170 at `-j 1`:
  main's 168 plus `long_path_io` and `long_paths_runtime_opens`.

## Limits left

- On a PC without long paths, the root folder can be at most 226 characters. That limit is Windows starting the exe, not
  the game. The launcher warns past it.
- Not covered, since they aren't in the playtest:
  - the research tools, tests, `skate3_lab`, the standalone `skate3_viewer`, `skate3_startup_viewer` (incl. the ffmpeg
    movie child process) and `skate3_physics_debug_demo`;
  - the rexglue shim's `OpenFile`, used only by shader debug dumps;
  - `std::filesystem::relative` in the controller editor (pad_editor.cpp), whose input_configs path is about 40 characters
    below the root.
- Error messages from a failed open can show the `\\?\` form (a `filesystem_error` built from the wrapped path). Log lines
  don't, because callers log their own paths.
