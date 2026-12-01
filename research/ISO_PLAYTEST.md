# The playtest as one exe next to the player's ISO

Status: branch `iso-playtest` (worktree `..\skate3-iso-playtest`, off main b64d7ae), 2026-11-17 / 18. Not merged.

The user, 2026-11-17: "can we start cleaning up the builds so that its using the iso shi the playtest should literally be just
the iso file and pack all the dlls and shi into the exe have the root folder just have skate 3.exe and the living world thing be
a toggle in the config shi", "i dont want a _internal file basically", "have a gamedata folder it be like /gamedata with the iso
in and then in that folder also have a /DLC folder".

## The layout

```
skate 3.exe              the game; the files it cannot read from the ISO yet are packed onto its end
config.ini               the testers' settings (written with the defaults when missing); living_world = on / off is new
gamedata\
  <anything>.iso         the player's Skate 3 Xbox 360 disc image (game-only or full-disc rip), read in place
  <TU3 package>          the Title Update 3 package as it comes off the console (TU_12K2276_000000C000000.00000000000O3) or a
                         bare default.xexp (a package may also sit in DLC\); the game maps default.xex + TU3 itself
  DLC\<package>          the DLC packages as they come off the console (optional; any number)
  profile\               made by the game: SKATER.P and career-progress.s3host
  input_configs\         RPCS3-style controller settings (F8 in the game opens the controller settings window)
  cache\                 made by the game: files\ (the unpacked files, the game's working folder), the retail cache, Vulkan caches
  last_run.log           the last run's output, for bug reports
```

In the user's own copy (build-dist) make_playtest.py also writes `pak.bat`, which zips the folder; it is never in the zip.
`controller config.bat` (in the zip) runs `skate 3.exe -controller`: the controller settings window (F8 in the game) without
the game: the exe unpacks its packed files (the window's exe is one) and opens it on gamedata\input_configs, nothing else.

**Asking for the game files** (user 2026-11-18: "if the game is opened with no iso have it ask you for the skate 3 iso and then
after it gets the iso make it ask for the dlc files", "we also need it to ask for the TU3 update"). The playtest build alone in a
folder makes `gamedata\` (and `DLC\`) itself. Then:
1. No disc image in gamedata\ and none remembered -> a file window for the ISO. A wrong file says so and asks again; Cancel = a
   message and exit. The chosen path goes in `gamedata\iso.txt` (the image is read where it is, never copied); delete it to choose
   again. A remembered ISO that has moved is asked for again.
2. No title update in gamedata\ or DLC\ -> a file window for TU3 (the package or a default.xexp), asked on every start until
   there is one; hard-linked (same drive) or copied into gamedata\.
3. Right after an ISO was chosen -> a file window for the DLC (several at once; Cancel = none), hard-linked or copied into
   gamedata\DLC\ (the game's DLC finder lists that folder).
Hidden runs never show a window; tests answer them with SKATE3_TEST_PICK_ISO / _TU / _DLC (paths joined by `|`).

Replaces the old `game_data\`, `run.bat`, `run_with_living_world.bat`, `controller_config.bat`, `pak.bat` and the hidden
`_internal\` (skate3.exe, the C++ runtime DLLs, launch.bat, the controller config exe, private\, work\, recomp-mod\).

## How it works

**The ISO and DLC are read in place (nothing extracted or converted).** `assets::mount_container` (assets/src/game_volume.cpp)
reads an XDVDFS disc image (partition at 0, XGD2 0x0FD90000, XGD3 0x02080000 or XGD1 0x18300000; directory trees as in
tools/setup/xdvdfs.py) or an STFS package (CON / LIVE / PIRS; hash-table block walk with the "Time is Money" duplicate-table
quirk, as tools/setup/stfs.py). A mounted container's files appear to `skate3::io` (platform/include/skate3/io/long_path.hpp) as
`<container path>\<path inside>`: `ifstream`, `exists`, `is_regular_file`, `file_size`, `last_write_time`, `copy_file` (out of
the image) and the directory iterators all work on them, read only; the container file itself looks like a folder. The hook is
`skate3::io::virtual_files()` (virtual_files.hpp): one pointer test per call when nothing is mounted. Since every runtime file
access already goes through `skate3::io` (the long-path rule, ctest long_paths_runtime_opens), the game needed no other change:
`BigArchive("...\skate 3.iso\data\big\db.big")`, the DLC finder's `<dlc root>\<package>\*.big` listing and the loose
`content\global_locators\**\*.rx2` scans just work. The directory iterators are now skate3::io's own types (a listing is read whole
when the iterator is made) so a mounted package can list as a folder. A disc file is one run of sectors; a package file is read
block by block, physically adjacent blocks joined into one read.

Sites that touch the retail files (audit 2026-11-17, side-session notes iso-playtest-access-audit.md): ~85 BigArchive
constructions, ~60 exists / is_regular_file probes, 7 directory scans, 3 size + mtime cache keys (retail cache manifest, marquee
skater key, district identity): all through skate3::io. No memory mapping of retail files; movies (ffmpeg) only in the separate
startup viewer.

**The start.** `skate 3.exe` started with no map argument (a double-click, or only `--flags`) from a folder that has `gamedata\`
(tools/deck_viewer/playtest_layout.hpp, main.cpp `main`):
1. `gamedata\` -> the first disc image (an `.iso` first; identified by content, any name), mounted; it must have `data\big\db.big`.
2. every STFS package in `gamedata\DLC\` mounted (the game's DLC finder reads `<DLC>\<package>\*.big`, the same layout SETUP's
   `prepared\dlc` had).
3. the title update: a `default.xexp` or a Skate 3 title-update package (content type 0xB0000, mounted) in `gamedata\`, else a
   title-update package in `gamedata\DLC\`; none = a message for the player (the menus, scoring and music need it).
   `game_files::set_disc(iso, DLC, xexp)`: data_dir / default_xex / dlc_dir / default_xexp point at the mounted disc and that
   title update (SETUP's prepared copy is never used then).
4. the pack on the end of the exe unpacked into `gamedata\cache\files` where it changed (a manifest of content hashes; files a
   new build no longer packs are removed, files the game wrote itself are kept), and that folder becomes the working folder
   (the converted files' `private\...`, `work\...` and the game's own `local\cache\retail` resolve there).
5. stdout / stderr -> `gamedata\last_run.log` (unless the caller already redirected them, as test runs do).
6. the game's own arguments, as launch.bat passed them: `retail University.skate --physical-skater --game-data <iso>\data\big
   --dlc-dir gamedata\DLC --profile-dir gamedata\profile --career-progress-save gamedata\profile\career-progress.s3host
   --input-configs gamedata\input_configs --config config.ini --build-id <pack's build id>`, then the ones the exe was given.
7. a message box when it cannot start (no ISO, not Skate 3, no Vulkan driver, a damaged pack) or closes with an error.
Anything else (a dev build in build\..., a run with a map argument) runs exactly as before.

**The pack** (written by tools/make_playtest.py): `[exe][file bytes][index text][trailer "S3PLYPK1" + u64 index offset + u64
index size + u64 0]`; index `S3PACK 1 <build id> <pack id>` then `<offset> <size> <hash> <path>` per file (`S3PACK 2` since
2026-11-19: `<offset> <stored> <size> <hash> <path>`, deflated files, below). The PE loader ignores
data after the image. The files are tools/playtest_files.txt: the playtest 236133 set (every file 31 hidden runs read, HANDOFF
2026-11-11) without `private\game-data` (the ISO and DLC now) and without one PC's state; plus `skate3_controller_config.exe`.
About 490 MB at first (livingworld 130, npcs pros_f 200, work\retail-ui 80, menu 19, the default skater and shading 20): these are
the Tier 3 converted files of research/RETAIL_DIRECT.md. Each one that gets a direct reader leaves the list; the goal is an
empty list and a ~15 MB exe.

**Smaller exe (2026-11-19; user: "look into why my exe is so large, like its nearly half a GB ... try and get it smaller").**
The program itself was 20 MB (the icon is a few KB); the rest was the pack. Two changes:
- `S3PACK 2`: each line `<offset> <stored> <size> <hash> <path>`; a file is a zlib stream (level 9) when stored != size,
  make_playtest.py keeps it raw unless deflate is strictly smaller, and the hash is of the file itself. playtest_layout.hpp
  still reads `S3PACK 1` and inflates with the in-repo `assets::zlib_decompress` on up to 8 threads (the first start of a new
  build only). 468 MB of packed files deflate to ~131 MB.
- The 35 converted `private/npcs/pros_f` bundles (211 MB raw) left the list: the pros were already built from marquee.big at
  run time (marquee_skater.hpp); the two places that still needed the converted file now fall back to that build too (the
  Anywhere photographer and the challenge sign-up characters in main.cpp, the cheat-unlock roster row in pause_menu_host.hpp).

**The exe** (CMake preset `playtest`, build\playtest): `SKATE3_PLAYTEST_BUILD=ON`, `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`
(the C++ runtime linked in: no msvcp140 / vcruntime140 DLLs; the old playtest never shipped MSVCP140_2.dll), the TU3 image
mapped at start from the ISO's `default.xex` + the title update by the in-repo XEX2 reader (research/XEX_READER.md; before it,
rexruntime.dll needed the DLL runtime and the pack carried `private\menu\tu3-mapped.bin`), `/DELAYLOAD:vulkan-1.dll` (checked first: a message instead of Windows' missing-DLL box), `/SUBSYSTEM:WINDOWS`
(no console window; the log has the output), output name `skate 3`. The only DLLs it loads are Windows' own and the graphics
driver's vulkan-1.dll.

## Making a playtest

```
cmake --preset playtest
cmake --build --preset playtest
python tools/make_playtest.py OUT [--build-id N] [--no-game-files] [--copy] [--zip]
```
make_playtest.py writes `OUT\skate 3.exe` (exe + pack, ~7 s), `OUT\config.ini` (the defaults, kept when present) and
`OUT\gamedata\<iso>` + `gamedata\<title update>` (`--title-update PATH`) + `gamedata\DLC\*` from "skate 3 files" (hard links on the same drive, `--copy` to copy, `--no-game-files`
to leave them out). Files missing from the checkout are looked for in the main checkout (a worktree) and the old
build-dist playtest (the default skater's profile, `private\cas\profile.before-cas.txt`, lives only there). `--zip` writes
`OUT-<build id>.zip` next to OUT: the default config.ini (not OUT's), without this PC's saves, controller settings, log, caches and
pak.bat (the user makes the zip; never unasked).

`OUT\pak.bat` (written on every run; user 2026-11-18: "Yes, add pak.bat"): double-click to zip that folder, as the old playtest's
pak.bat did. It runs `make_playtest.py OUT --zip-only` (zip only, OUT untouched; the build id is read from the exe's pack), so it
works only inside the repo (`build-dist\<folder>`). The current playtest is `build-dist\Skate3-playtest` (build 872852).
Fixed the same day: make_playtest.py (and the old make_playtest_zip.py) cut playtest_config.hpp's default_text at the `;` inside
the debug camera comment, so the config.ini they wrote had no debug_camera, speed wobble or input_delay_ms lines.

## Tests

- ctest `game_volume`: synthetic disc images (game-only, XGD3 offset) and a LIVE package (contiguous + chained file); with the
  player's files, all 102 disc files and the 9 DLC packages byte-match SETUP's extraction, and BigArchive reads db.big
  (1530 entries) straight out of the image.
- ctest `playtest_layout`: the pack is read, unpacked, re-synced (only changes), stale files removed, the game's own files kept,
  a path leaving the folder refused. `skate3_playtest_layout_tests --where` copied next to a playtest exe prints what the start
  sees.
- ctest `playtest_config`: `living_world` default off, `on` reads.

## Open

- DONE (branch xex-reader): a native XEX2 + xexp reader maps the TU3 image from the ISO + title update; `tu3-mapped.bin` left
  the pack and make_playtest.py links the title update into `gamedata\`.
- Each Tier 3 item to a direct reader (RETAIL_DIRECT.md), shrinking tools/playtest_files.txt.
- The dev launchers / SETUP could mount `skate 3 files\ISO` directly too (prepared\ would then only feed the build-time tools).
