# Developer setup from your own game files

Status: **IMPLEMENTED on branch `dev-setup`** (2026-11-17, worktree `..\skate3-dev-setup`; the user: "just do whatever you
think is best i just want the devs to be able to work without sharing files outside of github"). Sections 1-10 are the
plan as written before the go-ahead; section 0 is what was built and how it was proved. Not merged into main.

## 0. What was built (phase 2)

**Setup (`SETUP.cmd` -> `tools/setup/setup.py`, Python 3.10+, no packages).** Checks VS 2022 C++, CMake 3.25+ (VS's own
copy is found with vswhere), the Vulkan SDK tools and Python; finds your files in `skate 3 files\{ISO,Title Update,DLC}`;
identifies them by SHA-256 (`tools/setup/known_files.json`: both known disc editions, TU3, the 9 DLC packs, every disc
file; hashes only); extracts them unchanged into `skate 3 files\prepared\{game,tu3,dlc}` with the in-repo readers
`tools/setup/xdvdfs.py` (disc images, game-only or full-disc) and `tools/setup/stfs.py` (TU and DLC packages, hash-chain
walk, the CON duplicate-table quirk of "Time is Money"); downloads ReXGlue's `thirdparty/disasm` source from the v0.10.0
tag (content hash) into `.deps\` (the SDK zip it fetched before is gone since branch `xex-reader`: the TU3 image comes from
the in-repo XEX2 reader, `research/XEX_READER.md`); writes
`prepared\setup.json`; then `cmake --preset game`, build, `ctest --preset game`. A re-run only rehashes changed files.

**Findings on the way.**
- Both Skate 3 ISOs on this PC are game-only images with identical game data. `xbox modding\skate 3\skate 3.iso` is the
  known base (media ID 1488D4E4, default.xex `c4872d72...`). `skate 2 pc\Skate_3\Skate_3.iso` is media ID **5C087C2C**,
  the ID the public TU3 reference names (research/PARITY_STATUS.md warning): with TU3 it maps to the **same TU3 image
  body** (`2a7153dd...`). Both editions are accepted.
- All 9 DLC packages extract byte-identical to the Xenia-extracted `.big` files.
- The deck seed `deck.s3deck` is the Rust constructor `DeckGeometry::new` over 14 db.big values plus 7 TU3 constants
  (`skate 3 recomp\.local\board-lab\profile-export`). It is embedded as a PROVISIONAL table
  (`tools/retail_cache/deck_seed.inc`) until that constructor is ported.

**The build makes the game-derived code** (`cmake/Skate3GameFiles.cmake`, into `build\<preset>\generated`, rebuilt
when a generator changes): the TU3 image (`skate3_xex_dump`, the in-repo XEX2 reader), the 9 physics transcriptions (`skate3_ppc_listing` +
`prepare_generated_code.py`) and the native world / shadow shaders (`skate3_xenos_translate` + `shader_math.py` +
generators). All 13 files are **byte-identical** to the hand-made `src/generated` set. `src/generated` is only a warned
fallback for checkouts without game files. Since 2026-11-23 (Community Edition) `character_native.glsl` too: the same build
step translates the 16 character effects' `default` + 12 `skatepark` programs and `generate_character_shader.program_include`
writes the include, byte-identical to the hand-made one (a clean clone used to draw every character with the fallback
shading: glowing edges, flat hair).

**The game builds the rest itself at startup** (`tools/retail_cache`, into `local/cache/retail`, keyed by db.big and
miscload.big, about 5 s once): the stock animation tree (568 miscload.big members, byte for byte), `skater-drives.s3skel`,
`skater-rig.s3rig`, `skater-parents.s3parents`, `deck.s3deck`, `board-v4.s3deck` (deck viewer PROFILE `retail`),
`camera.s3cam` and, from the TU3 image it maps from your own default.xex + TU3, `retail-water.s3water`. All are
**byte-identical** to the old `private/` files. The build makes the same set (plus the test-only `ollie.s3clips` /
`ollie.s3pose`, also identical) into `build\<preset>\retail-cache` for the tests.

**Run-time lookups.** `platform/include/skate3/game_files.hpp` finds `skate 3 files` (`--skate3-files`, env
`SKATE3_FILES`, a walk up from the working folder or the exe); `--game-data`, the DLC root, CAS / world searches and the
TU3 reader use it. Your own files default to `local\` (`local/profile`, `local/career-progress.s3host`; an old `private/`
copy is used while it is the only one; `tools/setup/migrate_private.py` copies them). The Vulkan map cache is in
`local/cache`. Removed: every `../recomp build`, `../skate 3 recomp/.local`, `Documents\Codex`, Topaz-ffmpeg and
sibling-folder default in CMake and scripts; in the game only `default_game_big_dir()` keeps the old `../skate 3 data`
layout as a last fallback.

**Guards.** ctest `setup_readers` (the readers on synthetic images) and `no_new_private_reads` (fails on any new path into
`private/`, sibling folders or user folders in the game's code; `tools/setup/private_reads_allowlist.txt` lists the 180
remaining ones = Tier 3).

**Decisions taken.** D1 names as proposed. D2 deck seed: found its source, embedded as PROVISIONAL. D3 **no interim pack**
(the user does not want files shared outside GitHub). D4 the icon stays out of git (`local/branding`, old
`private/branding` still found). D5 Lua 5.1.5 committed under `third_party/`. D6 ReXGlue SDK + disasm source pinned
downloads. `MAKE_PACK.cmd` removed.

**Tests that need research data or converted files** (not in a clean clone; 28 of build-main's 195):
- research aids under `research/private` (Rust / IDA references): anim_action_rust_parity, anim_data_rust_parity,
  anim_graph_stock_rust_parity, anim_graph_tu3_expressions, anim_input_rust_parity, anim_playback_rust_parity_decoded,
  anim_playback_rust_parity_vbr, anim_stock_collections, state_selector_stock_settings, vbr_decode_tu3_vs_rust;
- hand-made profiles with no generator (`board-jump.s3deck`, `board.s3deck`, `skater.s3skel`, `skater-joints.s3skel`):
  animation_pose_stock, board_flick_ollie, board_ollie_smoke, seven_body_board_flat_smoke, skater_body_stock,
  skater_profile_stock, skater_spawn_stock, skater_joint_stock;
- Tier 3 converted data: career_save_tests, cas_animation_owned_edit_idle, challenge_map_panel,
  freeskate_options_authored_ui, marquee_skater_tests, mission_entry_authored_ui, mission_map_catalog, park_models_tests,
  trick_display_authored_ui, welcome_setup_authored_ui.
New in a clean clone: setup_readers, no_new_private_reads, cas_scene_lighting_owned, mixmap_sk8_graph_build,
mixmap_sk8_retail_format.

**Proof (2026-11-17).** `git clone -b dev-setup` into `Native build\skate3-clean-clone` (no `private/`, `work/`,
`src/generated`, `research/private`, no junctions, no `SKATE3_FILES`), with only the ISO (`xbox modding\skate 3\skate 3.iso`),
the TU3 package and the 9 DLC packages hard-linked into its `skate 3 files`. `SETUP.cmd`: tools found, files identified
(1488D4E4, TU3 verified, 9/9 DLC), 6.0 GB extracted and both downloads checked in 128 s, then configure + full build +
ctest in 27 min: **172 / 172 passed**. All 13 generated files and the 9 retail-cache files byte-identical to the
hand-made `src/generated` / `private` copies. Hidden smoke run (`skate3_deck_viewer retail University.skate
--physical-skater --hidden --mute-audio --frames 600`, scratch saves): retail cache built in 1.8 s, TU3 mapped from the
user's own default.xex + TU3, University from the retail world stream, water tables, the stock graphs drive the physical
skater (air and landing at tick 24), `SHUTDOWN clean ... validation_messages=0`. `git status --ignored` in the clone:
only `.deps/`, `build/`, `local/` and the `skate 3 files` inputs + `prepared/`. Sizes there: prepared 6.9 GB, build
0.55 GB, .deps 0.2 GB. (The same run in the worktree, which has no `private/` either: 172 / 172.)

**Migration for you (the user), when you merge this:**
1. In `skate 3 cpp\skate 3 files\`: put `skate 3.iso` (or its hard link) in `ISO\`, the TU package in `Title Update\`,
   the 9 files of `..\skate 3 data\dlc` in `DLC\`.
2. `python -B tools/setup/migrate_private.py` (copies profile, career progress, branding, online key into `local\`).
3. `SETUP.cmd`, then rebuild build-main from the `game` preset when convenient (its old cached paths: start from a fresh
   CMakeCache).
4. Set the user environment variable `SKATE3_FILES` to `...\skate 3 cpp\skate 3 files` so every worktree uses it (the
   `private`, `work`, `src\generated` junctions are no longer needed; `research\private` only for research tools).
5. `.TESTING BUILDS\*.bat` launchers: PROFILE `retail` and map `University.skate` work without `--anim-assets`,
   `--game-data` or the recomp installation.
6. The playtest packaging (`tools/make_playtest_zip.py`, `build-dist`) is unchanged: it still ships its own data.

**For Drifty:** pull, put his ISO / TU3 / DLC in `skate 3 files`, run `SETUP.cmd`. If his disc is a third edition, setup
stops and prints its default.xex hash: add it to `known_files.json` once its TU3 image body matches.

The user's request: "look for a better system for development where we dont have private files, i want person that
picks up the codebase from github to have everything they need bar the game files to build it, maybe have some kind
of folder just called skate 3 files ... folder for the base ISO and folder called DLC ... and then the build process
sets up everything you need ... atm driftys doing work i cant access and vise versa".

Goal: a fresh clone of the repo plus your own game files in one git-ignored folder builds, runs and passes ctest. No
other file from anyone's PC is needed.

Sources: a read-only audit by four agents on main `e8ed345`. Full tables are in the side-session notes
(`dev-setup-build.md`, `dev-setup-runtime.md`, `dev-setup-private.md`, `dev-setup-tools.md`). The audit also configured
a `git archive` copy with no ignored folders, to count tests. Nothing was built or run otherwise.

## 1. Why the two of you can't build each other's work today

- **The game and its tests read about 40 things that aren't in git.** They come from `private/` (15 GB), `src/generated/`,
  `work/retail-ui`, and folders beside the repo on the user's PC: `..\skate 3 data\game`, `..\recomp build\data\installations\<id>`,
  `..\..\xbox modding\Skate_3_DLC_(Xenia)`, `..\skate 3 recomp\.local\...` and `%USERPROFILE%\Documents\Codex\private`.
- **Many of these files were made once, by hand, on one PC.** Some were made from the old recomp / Rust project's
  Python tools. The only way to share them is the 4.5 GB zip from `MAKE_PACK.cmd`, which goes stale the moment one
  of you regenerates something.
- **A missing file usually doesn't fail anything; it quietly turns a feature off.** A clean clone configures and
  registers 119 tests, against 195 in build-main. The skater physics transcriptions, the native world shader, the
  stock animation tests and the retail-data tests drop out with only a STATUS line. So each of you ends up with a
  different game, and neither can tell.

## 2. The layout

```
skate 3 cpp\                         the git repo
  skate 3 files\                     ignored, except its README and the three empty folders below
    README.md                        in git: what goes where
    ISO\                             put your Skate 3 Xbox 360 .iso here
                                     (or an already extracted disc folder that has default.xex)
    Title Update\                    the TU3 package TU_12K2276_000000C000000.00000000000O3
                                     (or a bare default.xexp)
    DLC\                             the Xbox DLC packages, as copied off the console or USB stick
                                     (the files named by hash; Xenia-extracted folders also work)
    prepared\                        made by SETUP, safe to delete, never edit
      game\                          the disc's files, unchanged (default.xex, data\big, content, anim, audio, fe, movies)
      tu3\default.xexp               taken out of the TU package, unchanged
      dlc\<package>\<name>.big       taken out of each DLC package, unchanged
      setup.json                     receipt: what was found, the hashes, tool versions, what's missing
  local\                             ignored: your own machine's files (saves, profile, config.ini, online key, caches)
  .deps\                             ignored: pinned third-party downloads (ReXGlue's disassembler source)
  build\<preset>\                    ignored: build output, including all generated code and shaders
```

Rules this gives:

- **Everything that comes from the game lives in `skate 3 files`.** Nothing else in the repo is ignored except
  `local\`, `.deps\` and build folders.
- **`prepared\` only holds files taken out of their containers, unchanged.** Pulling the `.big` files out of the ISO
  and the DLC packages is fine under the project rule. Nothing in `prepared\` is converted
  (AGENTS.md "Never convert game files", `research/RETAIL_DIRECT.md`).
- **Derived code, such as the TU3 transcriptions and native shaders, is made by the build, inside the build folder.**
  It is regenerated whenever its generator changes. This also ends the "merge updated the generator but
  `src/generated` is old" bug (the magenta ticker in playtest 296086).
- **`local\` replaces the personal part of `private\`.** The build reads nothing from `local\` except the optional
  online release key on the online branch.
- **Where TU3 fits:** it's its own input folder. It isn't on the disc, and its hash is checked on its own. The game
  maps `default.xex` + TU3 at run time with the in-repo XEX2 reader (`retail_tu3.cpp`, `xex/`, research/XEX_READER.md),
  so `tu3-mapped.bin` is only a build input for code generation.
- **Worktrees and side sessions:** set the user environment variable `SKATE3_FILES` to the main checkout's
  `skate 3 files` once. Every worktree and build then finds the game files, so the `private` / `work` /
  `src\generated` junctions are no longer needed. Only `research\private` stays a junction, for research tools.

## 3. Setup flow

You run `SETUP.cmd` (or `python tools/setup/setup.py`) once, and again when you add DLC. It needs only Python 3.10+
with no packages. It does the following:

1. **Checks the tools** and stops with a clear list of what's missing: Visual Studio 2022 C++ (found with vswhere),
   CMake 3.24+, the Vulkan SDK (glslc, spirv-cross, spirv-dis, spirv-val) and Python. Each gets a download link.
2. **Finds the inputs** in `skate 3 files`:
   - `ISO\`: an `.iso`, or a folder with `default.xex`.
   - `Title Update\`: a TU package, or `default.xexp`.
   - `DLC\`: STFS packages, or folders of `.big` files, at any depth.
   - No ISO or TU stops setup and says where to put them. No DLC only warns: the DLC worlds and items are left out.
3. **Identifies the files by hash**, using `tools/setup/known_files.json` (committed; it holds hashes and names only,
   no data):
   - base `default.xex`: today `c4872d72...`, media ID `1488D4E4`;
   - the TU package (`a3fcff1e...`) or `default.xexp` (`eb9ef910...`);
   - every DLC package, using its STFS header (title `454108E6`, content type 2) and its hash.

   Each ISO is checked by the files inside it, not by its own hash, because different rips of the same disc hash
   differently. An unknown edition stops setup with its hashes printed, so we can add it after checking that its
   TU3 image matches. The generated physics code uses TU3 addresses, so a different build must not slip through.
   The known base/TU3 identity warning (research/PARITY_STATUS.md) is repeated in the receipt.
4. **Extracts the files, unchanged:**
   - ISO to `prepared\game`, with an in-repo XDVDFS reader (about 150 lines of Python). This replaces downloading
     `extract-xiso.exe`. An extracted disc folder is used where it is, with no copy.
   - `default.xexp` out of the TU package, with the STFS reader lifted out of `tools/prepare_tu3.py` into
     `tools/setup/stfs.py`. It gets the next-block walk from `assets::StfsPackage`, so non-contiguous files work too.
   - Each DLC `.big` to `prepared\dlc\<package>\<name>.big`, the layout `assets::find_dlc_bigs` already reads.
   - Every `.big` the game reads is checked by size and SHA-256. The receipt stores them, so a re-run only rehashes
     files that changed.
5. **Downloads the pinned tools** into `.deps\`, each checked by SHA-256:
   - the ReXGlue SDK `win-amd64`. Today's pin is 0.10.0 (`ad4485da...`); upstream now lists 0.10.1 and 0.11.0, so
     phase 2 confirms the URL, or re-pins and checks that the TU3 image body hash still matches;
   - ReXGlue's `thirdparty/disasm` source at a pinned commit, from `github.com/rexglue/rexglue-sdk`, where it is a
     plain folder. `tools/ppc_listing` needs it.

   Nothing else is downloaded. Lua comes from git, and vgmstream is no longer part of setup (section 5).
6. **Writes `prepared\setup.json` and prints a summary,** for example: base game OK (edition, TU3 verified); DLC 7 of 9
   found; features still waiting on a direct reader (the Tier 3 list in section 5).
7. **Configures, builds and runs ctest with the `game` preset** (`--no-build` skips this step).

After setup, day-to-day work is plain CMake:
`cmake --preset game`, `cmake --build --preset game`, `ctest --preset game`. The `game` preset turns the viewer, deck
viewer, missions and feature viewer ON (today they all default to OFF). A configure without a valid `setup.json`
stops with "run SETUP.cmd" and the list of what's missing, instead of silently dropping features. The `lab` preset
still builds the physics lab with no game files.

**What the build makes, in `build\<preset>\generated`** (CMake custom commands; each depends on its generator scripts,
so a merge that changes a generator rebuilds its output):

| Output | Made from | Tools |
|---|---|---|
| TU3 image `tu3-mapped.bin` | `prepared\game\default.xex` + `prepared\tu3\default.xexp` | `skate3_xex_dump` (the in-repo XEX2 reader, `xex/`; the ReXGlue SDK until branch `xex-reader`), hash-checked (`f4aa113e...` / body `2a7153dd...`; the `740f1780...` recorded before was an older ReXGlue dump, research/XEX_READER.md) |
| 9 physics transcriptions `*.inc` | TU3 image | `skate3_ppc_listing` (disasm source from `.deps`), `prepare_generated_code.py`, `listing_transcriber` |
| `world_native.glsl/.json`, `shadow_native.glsl/.json` | `prepared\game\data\big\shaders_final.big` | in-repo `skate3_xenos_translate`, `shader_math.py`, Vulkan SDK spirv tools. Pillow is no longer needed after a small import fix in the generators. |
| `online_release.inc` (online branch, already built this way) | `local\online\release-*.txt` | `skate3_online_release_gen` |

## 4. Inventory

Categories: **(a)** retail game data, unchanged; **(b)** derived from game data; **(c)** our own work or open-source code,
ignored only by habit; **(d)** secrets; **(e)** personal or machine-specific. "Phase 2" means this branch; "Tier 3" means a
follow-up session (section 5).

### Build and test inputs

| Item | Cat | Today | Plan |
|---|---|---|---|
| Disc files: `default.xex`, `data\{big,content,anim,audio,fe,movies}` | a | Sibling `..\skate 3 data\game` (about 12 CMake defaults and 4 runtime walk-ups) or `private\game-data` (bundle) | `skate 3 files\ISO` → `prepared\game`; one CMake variable `SKATE3_FILES` replaces `SKATE3_GAME_DATA_DIR`, `_SCORING_DB`, `_DLC_DIR`, `_STOCK_ASSET_ROOT` and `_JOYSTICK_DIR` |
| TU3 `default.xexp` / TU package | a | `skate 3 data\game\default.xexp`; package in `xbox modding\skate 3\` | `skate 3 files\Title Update` |
| 9 DLC packages | a | Xenia-extracted `.big` files in `xbox modding\...`, 7 STFS files in `skate 3 data\dlc` | `skate 3 files\DLC` → `prepared\dlc` |
| `src\generated\*.inc` (9) | b | Made by hand; needs the TU3 image + ReXGlue | Built in the build folder (section 3) |
| `src\generated\{world,shadow}_native.*` | b | Made by hand into ignored `src\generated`; goes stale | Built in the build folder |
| `src\generated\character_native.glsl` | b | now made by the build from shaders_final.big (2026-11-23) | **Done.** |
| `private\character-native.s3matx`, `character-native-programs.json` | b | `export_character_inputs.py` needs the Rust checkout + recomp installation | **Tier 3** (the default skater's retail material sidecar; the programs list only narrows which CAS effects count as translated). |
| `tu3-mapped.bin` (`private\menu`) | b | `prepare_tu3.py` + an SDK that is no longer on this PC | Built in the build folder; the game reads xex + TU3 itself |
| Lua 5.1.5 (`private\third-party`) | c | Missions configure FATALs without it | Commit to `third_party\lua-5.1.5` (MIT, 1 MB) |
| ReXGlue SDK (`private\tools\rexglue-sdk`, gone) | c, external | Missing, so build-main silently has no runtime TU3 reader | Pinned download to `.deps` |
| ReXGlue disasm source (`dis-asm.h`) | c, external, GPL-derived | Not on this PC | Pinned download to `.deps`; not committed |
| extract-xiso (pinned download) | c, external | `prepare_game.py --iso` | Replaced by the in-repo XDVDFS reader |
| vgmstream (`private\tools`, 14.5 MB) | c, external | Only for the decoded-audio folders | Not needed by setup (section 5) |
| Vulkan SDK, VS 2022, CMake, Python | e | Machine installs | Setup checks them and prints links |
| `SKATE3_RESEARCH_GESTURE_TESTS` (an exe in `build-vulkan-debug`) | e | 8 tests appear only on build-main | Built in-tree or the tests are dropped (phase 2 decides which) |
| `research\private` (48 GB: IDA databases, listings, Rust reference stages, captures) | b | About 28 Rust-differential tests register and skip | Unchanged: a research aid, never needed to build. The tests keep skipping. |
| `ffmpeg.exe` on PATH (VP6 movies) | external | Run time only | Setup checks it; a native decoder is Tier 3 |

### Run-time inputs

| Item | Cat | Today | Plan |
|---|---|---|---|
| `private\stock\data\{anim,state,joystick,camera}`, `private\joystick` | a (verbatim `miscload.big` entries) | Copied from `..\recomp build\data\installations\<id>`; **fatal** if missing | **Phase 2:** the loaders read them from `miscload.big` (RETAIL_DIRECT "Medium", about 7 call sites) |
| `private\board-v4.s3deck` (argv[1]) | b | `prepare_physics_profiles.py`, which needs `deck.s3deck` (S3DECK01, 3 KB of numbers, **no known generator**); **fatal** | **Phase 2:** built at startup from db.big; the seed is decision D2 |
| `skater-drives.s3skel`, `phys_tpose.txt`, `skater-rig.s3rig`, `skater-parents.s3parents` | b | C++ builders run by hand; **fatal** with `--physical-skater` | **Phase 2:** built at startup from db.big + `OnBoard.abin` (the builders are already C++ and byte-identical) |
| `camera.s3cam` | b | `skate3_camera_profile` (no script runs it) | **Phase 2:** at startup from db.big |
| `retail-water.s3water` | b | `prepare_retail_water.py` from the TU3 image | **Phase 2:** read from the mapped xex at run time |
| Test-only profiles: `ollie.s3clips`, `ollie.s3pose`, `skater.s3skel`, `skater-joints.s3skel`, `board.s3deck`, `board-jump.s3deck` | b | Gate about 15 tests | **Phase 2:** tests build them from retail where a builder exists; the rest stay unregistered and are listed |
| `work\retail-ui` (76 MB, copies from fedata / fedynamic / miscboot) | a copies | Startup preview, `physics_debug_demo`, 5 UI tests | **Phase 2 if small:** an archive-backed read like `PauseMenuHost`'s; otherwise Tier 3 |
| `skater-skinned.s3skater`, `retail-board\*.s3skater`, `skater-materials.s3matx`, `npcs\native-inputs` | b | Made from the recomp project's GLB / PNG output | **Tier 3.** Without them there is no visible default skater (the board shows as GP volumes); the physics run. |
| `missions\*.s3mission`, `worlds.tsv`, `mission-data\*` (290 MB), sign-up / leader TSVs | b | Recomp Python readers | **Tier 3.** Without them missions and career are off; `career_save_tests` gets a skip instead of failing. |
| `livingworld\*` (360 MB) | b | Recomp Python converters | **Tier 3** |
| `menu\*.txt`, `freeplay-roster.txt`, team logos, `hud-data\tricks.csv` | b | sqlite export and recomp readers | **Tier 3** (db.big readers) |
| `game-audio\{music,ambience,emitters,regions*}`, `startup-audio`, `grains\x_jet_rolling.wav` | b | vgmstream WAVs, 6 GB | **Tier 3** (in-repo XMA / SNR decoders). Every sound effect already plays from the retail audio files. |
| `npcs\*` (leaders, `pros_f`, boards, 227 MB) | b | Recomp converters | **Tier 3** (one skinned RX2 reader) |
| Old converted maps / parks / frames / sky / collision (`maps` 455 MB, `parks` 497 MB, `*.s3frames`, `retail-sky`, `University.skate` / `.s3collision`) | b | The game no longer needs them (fallbacks only) | **Phase 2:** drop the fallbacks (RETAIL_DIRECT "Small"); tests that use them keep skipping |
| `cas\` (1.1 GB): built-skater caches + your own skater | b + e | Written by the game | Caches → `local\cache`; your skater → `local\` |
| `vulkan-*.cache` (1.2 GB) | e | Written into `private\` | `local\cache` |
| Hard-coded paths: `--anim-assets ..\recomp build\...` (main.cpp:1497), `..\skate 3 recomp\.local\tu3-reference` (pause_menu_host.hpp:1161), `Documents\Codex\private\startup-audio` (pause_menu_host.hpp:1015, startup_preview.cpp:333), the Topaz ffmpeg path (`VIEW_STARTUP.cmd`), walk-ups to `skate 3 data` / `xbox modding` | e | Work only on the user's PC | **Phase 2:** removed. One `skate3::files` locator: `--skate3-files`, then env `SKATE3_FILES`, then config.ini, then the configured path compiled into dev builds, then a walk up from the exe. Explicit `--game-data` and similar flags still win, so other branches' launchers keep working. |

### Personal, secret and committable files

| Item | Cat | Plan |
|---|---|---|
| `private\online\release-secret.txt`, `release-server.txt` | d | `local\online\` (the online branch's `SKATE3_ONLINE_KEY_DIR` default). Never committed or printed. |
| `profile\SKATER.P`, `audio-test-save`, `fps-test`, `career-progress.s3host`, `menu\profile.txt`, `team.txt`, `parks\*.layout`, `cas\custom.*` | e | `local\` |
| Save samples that `memcard_save_tests` reads from sibling folders | e | `local\saves`, or the test skips |
| `private\sharing` (3.9 GB of old bundles) | b | Delete after migration (the user's call) |
| `private\branding\skate3.ico`, Discord art | c? | Commit to `assets\branding` **only if the art is the user's own**. It was made from game art (decision D4). |
| `private\missions\regression\*`, `private\world-dmos\*.py` | c? | Commit if they are ours, after a look in phase 2 |
| `.TESTING BUILDS\*.bat`, `build-dist` playtest | e | Untouched by this branch. The launcher template in PROJECT_MEMORY.md and `make_playtest_zip.py` get updated (playtest packaging is a follow-up). |

## 5. What a clean clone gets, in three tiers

**Tier 1 (phase 2): the setup itself.**
- The layout, `SETUP.cmd`, the readers, the hash table, the presets, build-time code and shader generation, Lua in
  git, ReXGlue from `.deps`, and the run-time locator.
- The tests are pointed at `SKATE3_FILES`.
- A new ctest `no_new_private_reads` lists `"private/..."` paths in shipped code against an allowlist. The allowlist
  is exactly the Tier 3 list, so nobody can add a new private input without it showing. It works like
  `long_paths_runtime_opens`.

**Tier 2 (phase 2): the files the game can't start without.**
- Stock banks from `miscload.big`.
- The board, skater-drives, rig, parents and camera, built at startup.
- Water and TU3 tables from the xex at run time.
- The old converted-map fallbacks removed.

With Tiers 1 and 2, a clean clone starts, loads University from the retail world `.big` and skates with the physical
skater. It has sound effects, the pause menu, scoring, Create-A-Skater, the Free Play pros, the park editor and replay.

**Tier 3 (follow-up sessions, one per row, in RETAIL_DIRECT order): features still fed by converted files.**
- the visible default skater, board and character shading;
- missions and career;
- the living world;
- menu lists, the Free Play roster and HUD trick names;
- music, ambience and emitters;
- the startup bed;
- `work\retail-ui` leftovers, if phase 2 doesn't finish them;
- VP6 movies.

A clean clone runs without each of these until its direct reader lands. The setup summary and the startup log name
which ones are off.

**Until Tier 3 is done (decision D3),** both of you need missions, career and the visible skater to test. I suggest
one **interim "legacy inputs" pack**:
- It is made once, on the user's PC, by a cut-down `MAKE_PACK` that holds only the Tier 3 rows.
- It is imported into `skate 3 files\legacy\` with hash checks.
- The game reads it only as a labelled fallback, which the startup log names.
- Each row is deleted from the pack as its direct reader lands.

Then Drifty and the user have the same files from day one, and the pack shrinks to nothing. The alternative is no pack:
those features stay off on a clean clone until they are ported.

## 6. Repo changes in phase 2

- `.gitignore`: `/skate 3 files/*` with `!README.md` and the three empty input folders (`.gitkeep`), so a fresh clone
  shows where to put the files. Also `/local/` and `/.deps/`. Keep `/private/` and `/src/generated/` ignored for old
  checkouts.
- `tools/setup/`:
  - `setup.py`, `xdvdfs.py`, `stfs.py`, `known_files.json`, `deps.json` (pins);
  - `migrate_private.py`, which **copies** the (d) and (e) files from `private\` to `local\` and lists the rest as
    deletable. It never deletes anything.
  - ctest-registered unit tests on synthetic ISO and STFS images.
- `SETUP.cmd`, `CMakePresets.json`, `third_party/lua-5.1.5`.
- CMake:
  - `SKATE3_FILES` replaces the sibling defaults in the root, `assets/`, `animation/`, `tools/deck_viewer/`,
    `tools/listing_interpreter/` and `tests/rendering`;
  - a configure-time check against `setup.json`;
  - the build-time generation in section 3;
  - `find_package(rexglue)` from `.deps`.
- Runtime:
  - the `skate3::files` locator in `platform`;
  - defaults for `--game-data`, the DLC root and the TU3 reader;
  - the Tier 2 readers;
  - personal files and caches moved to `local\`.
- Scripts:
  - `BUILD_VIEWER.cmd`, `VIEW_*.cmd`, `LAUNCH_FPS.cmd`, `VIEW_STARTUP.cmd` and `scripts\*.ps1` switch to the presets
    and the locator;
  - `MAKE_PACK.cmd`, `tools/private_build_bundle.py` and `SETUP_NATIVE_SHADERS.cmd` are retired, or cut down to the
    interim pack (D3).
- Docs:
  - a README "Developer setup" section;
  - `docs/TEAM_SETUP.md` rewritten;
  - the AGENTS.md data rule updated ("game files only in `skate 3 files`, personal files only in `local`, nothing
    else ignored");
  - `tools/installer_manifest.json` and `research/RETAIL_DIRECT.md` refreshed. The manifest has stale rows, for example
    `hud-data` marked "scripted" although it needs the Rust tree.

## 7. Migration

**The user:**
1. Copy, or junction, the inputs into `skate 3 files`:
   - `ISO\` ← `xbox modding\skate 3\skate 3.iso`, or the extracted `..\skate 3 data\game` folder;
   - `Title Update\` ← `xbox modding\skate 3\TU_12K2276_000000C000000.00000000000O3`;
   - `DLC\` ← the 7 STFS files in `..\skate 3 data\dlc`, plus the two packs that exist only Xenia-extracted
     (`E33EB431...` creator and `E8CB22B7...` dway_park).

   A second `Skate_3.iso` of a different size is in `skate 2 pc\Skate_3`; setup will show whether it's another
   edition.
2. Run `python tools/setup/migrate_private.py`. It copies saves, profile, the online key and config into `local\`.
3. Run `SETUP.cmd`.
4. Build `build-main` from the `game` preset when convenient. The playtest is unchanged until `make_playtest_zip.py`
   is updated.
5. Delete the old `private\` contents (about 6 GB of derived files) whenever you like. Nothing reads them after phase 2.

**Drifty:**
1. Pull.
2. Put his ISO, TU3 and DLC into `skate 3 files`.
3. Run `SETUP.cmd`.

If his disc is a different edition, setup stops and prints its hashes. He sends them, we check his TU3 image, and we
add the edition to `known_files.json`. That's the first thing to try, before any other migration, because an edition
difference would change the generated code. Any personal files of his go to `local\`.

**Other branches and sessions (online, career-story, party-play, ...):**
- Explicit flags keep working, so their launchers don't break.
- When they merge main, they pick up the locator and drop their junctions.
- New code that reads a new `private/` path fails `no_new_private_reads`.

## 8. How phase 2 is proved

1. `git clone` the branch into a scratch folder. Copy in, or junction, `skate 3 files` with the real ISO, TU3 package
   and DLC. No `private\`, no siblings, no `src\generated`.
2. Run `SETUP.cmd`. It must run through extraction, the downloads, configure, build and ctest.
3. Compare the ctest count and names with build-main's 195. Every missing test must be on the listed Tier 3 /
   research-only list.
4. Do one startup smoke run of the built game (`--hidden --mute-audio`, a scratch `--career-progress-save`): University
   loads from the retail `.big` and the physical skater moves. Check the log for which Tier 3 features are off.
5. Confirm that the generated `.inc` and world / shadow shaders match today's `src\generated` byte for byte.
6. Check that `git status --ignored` in the clone shows nothing ignored outside `skate 3 files`, `local`, `.deps` and
   `build`.

## 9. Decisions for the user (my default in bold)

- **D1 Names:** **`skate 3 files\{ISO, Title Update, DLC, prepared}` + `local\` + `.deps\`.**
- **D2 Deck seed** (`deck.s3deck`, 3 KB of numbers with no known source; it blocks `board-v4.s3deck`): **in phase 2,
  look for the retail record it comes from (db.big or the TU3 image) and build it from that.** If it isn't found,
  type its values into code as a clearly labelled PROVISIONAL constant (allowed by AGENTS.md), not as a committed file.
- **D3 Interim legacy pack for the Tier 3 features:** **yes, one hash-checked pack in `skate 3 files\legacy`, read only
  as a labelled fallback, shrinking row by row.** The alternative is no pack and those features off until ported.
- **D4 Branding icon / Discord art:** **keep it out of git (in `local\`) unless you say it's your own art.**
- **D5 Lua in git** (`third_party`, MIT): **yes.**
- **D6 ReXGlue SDK and disasm source:** **downloaded and pinned by setup, never committed.**

## 10. Risks and unknowns

- **Drifty's disc edition is unknown.** A different base or TU3 could mean different code addresses (see section 7).
- **Upstream ReXGlue may have dropped the 0.10.0 zip.** Re-pin to 0.10.1 / 0.11.0 and check the TU3 image hash. Also
  check that upstream `thirdparty/disasm` builds `ppc_listing.c`; the original listings used the `rexglue-skate3` fork
  at `7eb0faf`.
- **Generating the shaders at build time runs the translator over the needed programs.** It is a one-off cost per
  build folder (minutes, not measured yet); it reruns only when a generator changes.
- **This branch changes paths that 8 active worktrees also touch.** Expect HANDOFF / CMake conflicts when they merge
  main. Keeping the explicit flags working limits the damage.
- **Tier 3 is real porting work** (RETAIL_DIRECT "Medium" and "Large" rows). The plan makes the gap visible and shared;
  it doesn't make the gap disappear.
