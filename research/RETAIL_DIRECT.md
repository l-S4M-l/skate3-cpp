# Reading straight from the retail game files: what is left to fix

Status 2026-11-11 (main 893adc7 + the AGENTS.md rule). The user's rule: "never convert files and always attempt to read
directly from the big files". The game must run off a player's own retail Skate 3 data (`game/data/{big,content,dlc,...}`,
plus `default.xex` / `default.xexp`), reading it at runtime. No offline extract / convert / bake step whose output the game
then loads. Caches the game builds itself at runtime from the retail files are fine.

Source: a read-only code audit (three agents: world / skater + animation / UI + audio). Nothing was run for it. Line numbers
are as of this commit. "Fallback" means a direct reader already exists and the converted file is only used when it fails.
Update this file when an item is fixed. Mark it done with the commit, or delete the row.

## Already direct (for reference)

- **Cities / worlds:** geometry, collision, starts, cull data, proxy world, sky, water models and streaming textures come
  from `content/worldDIST_<map>.big` and the DLC packs (`find_district_stream` / `load_native_district`,
  viewer/src/debug_viewer.cpp). The world list comes from db.big (`WorldDirectory::from_game_data`).
- **World DMOs** (from the world stream) and **park objects / templates** (parkassets.big, miscload.big `.park`, DLC).
- **Physics attributes:** db.big through `assets/src/attrib_vlt.cpp`. The same goes for scoring (`ScoreFeed::load`) and
  `fe_fonts`.
- **Create-A-Skater:** the part catalogue, part meshes and textures, and the built skater (createacharacter.big +
  DLC, `CasSession::ensure_loaded`, `tools/deck_viewer/cas_live_skater.hpp`).
- **Character textures** for peds / pros (marquee.big, livingworld.big `attach_archive_originals`).
- **Startup movie containers** (EA MVhd, EA-XA audio), **the SPLC sound banks and MixMap**, and **the save profile**
  (`SKATER.P`).

- **Pause and loading base frontend:** `PauseMenuHost` now reads movies, imports,
  fonts, base language and glyphs from original `fedata.big`, `fedynamic.big` and
  `miscboot.big`, including `core_menu` discovery. `startup_preview.cpp` and legacy thumbnails still use copies.
- **Career stats, crossbar and ScoreModule:** the deck viewer maps the owner's
  XEX and TU3 at runtime with the in-repo XEX2 reader (branch `xex-reader`,
  `research/XEX_READER.md`; no SDK). See `research/RETAIL_STATS.md`.

## Done on branch dev-setup (2026-11-17, research/DEV_SETUP.md)

The game builds these itself at startup from the retail `db.big` / `miscload.big` into `local/cache/retail`
(`tools/retail_cache`, byte-identical to the old offline tools' output; a cache the game builds itself is allowed):
the stock animation tree (`private/stock/data/{anim,state,joystick,camera}`: miscload.big's members, byte for byte; the
in-memory BigArchive source the "Medium" row below asks for is still the cleaner end state), `skater-drives.s3skel` +
`phys_tpose.txt`, `skater-rig.s3rig`, `skater-parents.s3parents`, `board-v4.s3deck` (deck viewer PROFILE `retail`) and
`camera.s3cam`; `retail-water.s3water` comes from the TU3 image the game maps from your `default.xex` + TU3.
`deck.s3deck` (the S3DECK01 seed) is no longer unknown: it is the Rust constructor `DeckGeometry::new` over 14 db.big
values plus 7 TU3 constants (skate 3 recomp/.local/board-lab/profile-export); it is embedded as a PROVISIONAL table
(`tools/retail_cache/deck_seed.inc`) until that constructor is ported. `src/generated` (TU3 transcriptions, native world /
shadow shaders) is made by the build from your own files. The remaining reads are listed in
`tools/setup/private_reads_allowlist.txt` (ctest `no_new_private_reads`).

## In progress elsewhere

- **CAS leftovers** (session cas-retail-direct): `private/menu/cas/attrib.txt` + `collections.jsonl`,
  `private/cas/CreateSkater.skate`, `cas_*.clip` / `cas_stand.sqt` / CAS gestures, the `tools/cas/cas_build.py` fallback in
  `main.cpp` (~8314).
- **CAS item thumbnails** `private/menu/cas/thumbs` (from fedynamic.big): DONE (cas-skater-photo, 2026-11-11): read from
  big/fedynamic.big `data/fe/cas/*.rx2` at run time (pause_menu_host.hpp `cas_image_bytes`); the folder is no longer read.
  The Edit Skaters card photo is retail-direct too (research/CAS_SKATER_PHOTO.md).
- **Park Setup pictures** `work/retail-ui/authored/source/images/skatepark` (from fedynamic.big, base lots only): DONE
  (park-setup-pictures, 2026-11-11): read from big/fedynamic.big and the DLC packs' `data/fe/source/images/skatepark/*.rx2` at
  run time (pause_menu_host.hpp `load_park_setup_pictures`; research/PARK_SETUP_PICTURES.md); the folder is no longer read.
  The rest of `work/retail-ui` (the medium FE row below) is unchanged.

## Small: remove the fallback or read one more entry

Pass 2026-11-23 (Community Edition, user: "adopt the workflow where private is small actually just runs of the games iso
and dlc/update file"): DONE rows below are marked. The game folder's pack (tools/playtest_files.txt) lost 14 entries the
game no longer reads: the retail-cache profiles / banks / camera shake (only fallbacks; the cache is always built from the
game data), worlds.tsv, University.s3mission (it only switched the retail catalogue on), tricks.csv, cas_menu.txt,
skater-roster.txt.

| Converted input | Read at | Fix |
|---|---|---|
| `installations/<id>/maps/*.skate` (the map on the command line; the launcher finds the install by `University.skate`) | debug_viewer.cpp `load_skate_map` (~958-1090) | Only the file stem is used when the world stream exists. Pass a map name, not a `.skate` path. Drop the installation search from `launch.bat` and the `--skate-package` / no-stream fallback. |
| `private/maps/*.skate` (+ `.json`, `.irradiance`, `.triggers`) | world_directory.hpp ~100-115, mission_host.hpp ~198-204, main.cpp ~1367 | Delete the `.skate`. No runtime reader was found for the other three, so check them and drop them. |
| `private/missions/worlds.tsv` | main.cpp ~1377 | DONE 2026-11-23: the fallback is gone (no game data = no world list); not packed. |
| `private/*.s3frames` | retail_world.cpp ~110-131 | DONE 2026-11-23: the sidecar branch is gone. |
| `private/parks/objects/*.skate` (797), `parks/templates/*.layout` | main.cpp ~877, 1438, 1445, 1948 | Readers for parkassets.big / miscload.big exist. Remove the `exists(path)` fallbacks. |
| `private/retail-sky/<map>.s3skater` | retail_world.cpp ~153-169 | Fallback when `load_world_sky` is empty. Check the three DLC worlds with undefined render locations (Sanitarium, DownTownSkateParkNight, BackLotPark) first. |
| Camera shake `stock/data/camera/{1,2}.shk` | main.cpp ~7276 | DONE (dev-setup): read from the retail cache's stock tree (miscload.big); no longer packed (2026-11-23). |
| `skater-rig.s3rig`, `skater-parents.s3parents` | skater_spawn.cpp:69, skater_joints.cpp:47 | DONE (dev-setup): built into the retail cache at start-up and read from there; no longer packed (2026-11-23). |
| `private/hud-data/tricks.csv` (display names) | main.cpp ~2511, trick_feed.hpp:23 | DONE 2026-11-23 for the game: the ScoreModule names tricks from db.big (`scoring_trick` labels + the string table); the csv only feeds the old HOST trick display used when scoring is off. Not packed. |
| `credits.txt` | pause_submenus.cpp | Not read: the port rolls its own credits in the retail credits.swf (2026-11-23 check). |
| `english-dlc_play*.bin` | pause_menu_host.hpp ~807 | DONE: no reader left (2026-11-23 check). |
| `cas_menu.txt`, `skater-roster.txt` | no reader found | DONE 2026-11-23: dropped from the pack. |

## Medium: move an existing converter into the game

| Converted input | Read at | Made by / from | Fix |
|---|---|---|---|
| Animation / state / joystick assets: `--anim-assets <install>\assets\private\stock\data` (`*.abin`, `*.stategraph`, `*.pat`) | graph_skater.cpp ~335-365, animation_banks.cpp:11, state_graph.cpp:127, abin.cpp:227, gesture.cpp:306, hand_animation.cpp:74, main.cpp ~950/1523/1555/2811 | The recomp installer's extraction of miscload.big `data/anim`, `data/state`, `data/joystick` | Give the bank, state-graph, PAT, stock-animation and hand-animation loaders a `BigArchive` source (the parsers already take bytes; about 7 call sites) and drop `--anim-assets`. |
| `skater-drives.s3skel` | skater_profile.cpp:19, main.cpp ~2482 | `tools/physics_attrib_dump/skater_profile.cpp` (db.big + OnBoard.abin PHYS_TPOSE) | Runtime `SkaterProfile::from_retail(db, onboard)`. The builder is already C++ and verified. |
| `board-v4.s3deck` (argv[1]) | main.cpp:853, deck_lab.cpp:48 | `skate3_board_profile` on db.big **plus a legacy `deck.s3deck` seed (S3DECK01: deck mass / inertia) with no known generator** | Move the dump into runtime. Recover the seed's deck mass / inertia from retail data or code; this is the one real unknown. |
| `camera.s3cam` | main.cpp ~7260, camera_rig.cpp:254 | `skate3_camera_profile` (db.big, ~60 lines) | Read db.big at startup. |
| `skater-skinned.s3skater` (default player) | skater_model.cpp:48, main.cpp ~925/8280 | `tools/glb_to_skater.py` from an old recomp GLB | DONE 2026-11-23 (Community Edition): with no saved skater the game builds TU3's new-player skater from miscload.big `data/cacrecipes/SavedRecipeFallbackMale.bin` with the live Create-A-Skater builder (`build_default_skater`, main.cpp; cached as `private/cas/default.s3skater` + its own `.native.s3matx`, rebuilt when the recipe text changes); Edit Skater's empty body slots take the same recipe (create_skater.cpp). The board: the same recipe's SkateBoard / SkateTruck / SkateWheel parts from createacharacter.big as a marquee pro's board is built (`default_board`, `private/cas/default.board.s3skater`) with db.big physics_skeleton TruckTiltScalar / TruckTiltMaxAngle / TruckTiltWobbleScalar / TruckDisplacementMax (`stock_board_settings`; the words tools/retail_board_export.py wrote), so `retail-board/board*.s3skater` left the pack too. A checkout that still has the converted files keeps using them. |
| `skater-materials.s3matx`, `character-native.s3matx` (+ `native-inputs/*.s3matx`) | main.cpp ~1610-1613, skater_model.cpp:167, cas_part_material.cpp:275 | `tools/material_maps.py`, `export_character_inputs.py` (recipe colours from miscload.big `SavedRecipeFallbackMale.bin`) | DONE 2026-11-23 (Community Edition): native character shading no longer needs the shared converted banks: a skater built from the game data brings its own `<stem>.native.s3matx` (`g_native_character_maps`, main.cpp), and without `character-native-programs.json` the bank builder accepts the sixteen programs the build translates into character_native.glsl (cas_part_material.cpp; the same names). All three left the pack. |
| Frontend / HUD / menu UI: `work/retail-ui/authored/**` (apt, const, geo, rx2), `core_menu.*`, `buttons.rx2`, string tables, fonts | pause_menu_host.hpp ~799-988, startup_preview.cpp ~49-99 | `tools/prepare_pause_menu.py` copies from fedata.big / fedynamic.big / miscboot.big (`data/fe/...`; `provenance.json` lists each entry) | DONE for the game 2026-11-23: PauseMenuHost reads everything through RetailFrontendFiles (fedata / fedynamic / miscboot + DLC); the last disk read, the Create-A-Skater sponsor logos, reads fedynamic.big data/fe/source/images/sponsor_logos (then the DLC). work/retail-ui left the game folder's pack (about 1,290 files, 81 MB). Still read by the standalone skate3_startup_viewer and physics_debug_demo only |
| `private/menu/*.txt` (progression, party play, music, team logos, parks, analyzer; trick guide only as a fallback) | pause_submenus.cpp, pause_menu_host.hpp ~1065/1331 | `tools/menus/export_menu_data.py` from `mission-data.sqlite` (a db.big export) | DONE 2026-11-23: analyzer.txt (scoring_trick TrickButtonInputs, PauseMenuHost::trick_first_input), music.txt (aud_playlists ipod_playlist entries 1..N from db.big), teamlogos (db.big + fedynamic.big), partyplay / park_catalog / trickguide (fallbacks behind db.big readers), profile.txt / progression.txt (no reader); freeplay-roster.txt (`retail_cache::freeplay_roster_text`: characters_marquee children of pro_skaters / ip with a recipe and Hash_95E4332C22316FF9, the new-profile seeds `kNewProfileCharacters`; written into local/cache/retail at start, `freeplay_roster_path()` reads it first); parks.txt (lots / templates were already the host's db.big records; skate.Park > Tutorial now looks tut_park_01_challengelocator_01 up among the global locators the challenge catalogue reads). None is packed. |
| `mission-data/missions.csv`, `progression.json`, `character-unlocks.tsv`, `challenge-rewards.json`, `world-mapinfo.tsv` | career_save.hpp ~34-41, main.cpp ~84/1685, mission_host.hpp ~94/156 | `tools/mission_data/export*.py` (db.big) | DONE 2026-11-23: missions.csv / progression.json (career names from the retail career; read only with --legacy-challenge-flow), challenge-rewards.json (no reader), character-unlocks.tsv (`Progression::first_completion_unlocks`: each completed challenge's BlockOwned character rewards; the .tsv only without the retail career), world-mapinfo.tsv (`WorldRow::map_info`: tMapInfo 20BBC594CD2FAEF8 + Vector2 B88A4034D63E905E read with the world list from db.big and the DLC vaults, MissionHost::set_worlds). None is packed. |
| `retail-water.s3water` (30-frame water colour table) | retail_world.cpp ~135-148 | `tools/prepare_retail_water.py` from the TU3 image (0x830118D8 / 0x83011A40) | DONE (dev-setup + xex-reader): the game writes it into its retail cache from the TU3 image it maps itself. |
| Startup / FE sounds `private/startup-audio/sk8_menu/*.wav`, `ambience/23_Press_start_screen.wav` | pause_menu_host.hpp ~788, startup_preview.cpp ~370/402, startup_fe_sound.hpp | `tools/prepare_startup_audio.py` (vgmstream) | The bank and records are already parsed from audiofiles.big. Only the sample decode is missing (see audio below). Also: the default path is hardcoded to `%USERPROFILE%\Documents\Codex\private\startup-audio`, so the playtest copy may never be found. |

## Large: a new decoder or reader

| Converted input | Read at | Made by / from | What's needed |
|---|---|---|---|
| **Missions** `private/missions/*.s3mission` | main.cpp ~1047/1517/1637/1793, missions/src/catalog.cpp:18-30 | `prepare_district.py --all-worlds`, `export*.py` (Python reference tools: db.big challenge banks, missions.big, per-world volumes and locators, Lua tables, DLC) | Port the challenge / Lua / volume / EB-record decoders to C++. |
| **Living world** `private/livingworld/*.s3census`, `.s3rain`, `.s3navmesh`, `.s3aipath`, `.s3roads` | main.cpp ~1573/2422/2433/7283 | `tools/livingworld/*.py` from worldDIST Sim / Pres streams (records 0x00EB0013 / 0x00EB0014 / 0x00EB0027) + db.big | DONE 2026-11-23 (Community Edition): tools/deck_viewer/living_world_data.cpp builds <World>.s3census / .s3rain / .s3roads / .s3navmesh / .s3aipath from the world's Sim stream (base worldDIST_*.big or a DLC pack's stream) and db.big into local/cache/livingworld in the loaders' own formats (one pass, about 0.3 s a district; rebuilt when the archive or db.big changes); `skate3_living_world_data_check` compares them with the converted files through the loaders: University, DownTown, Industrial and the four DLC worlds' AI paths agree (the DLC worlds also get a navmesh the converters never made). The converted private/livingworld/<World>.* still win where a checkout has them. | |
| **Character models** (the Free Play / pro skaters in the picker and in gameplay: DONE 2026-11-12, built from marquee.big at run time by tools/deck_viewer/marquee_skater.hpp with their own materials and boards, research/FREEPLAY_CHARACTERS.md; the living world's ambient AI skaters and Call Skater's pros: DONE 2026-11-12 on branch `living-world`, the same run-time build, the ambient pool read from db.big `characters_marquee`, research/LIVING_WORLD.md "Third request 2026-11-12c"; `private/livingworld/aiskaters` is only read by the `--lw-test-ai` test flag now; still converted below): pedestrians, vehicles (`private/livingworld/{peds,vehicles}`), mission leaders / sign-up characters / converted boards (`private/npcs/*`, 202 MB), the retail board (`retail-board/*.s3skater`), and the cheat-code skater **Isaac Clarke** (`pros_f/z_legend.s3skater`, converted on branch `cheat-codes` 11b90c6) | main.cpp ~947/1471-1590, living_world_system.hpp ~191, debug_viewer.cpp:1347, pause_menu_host.hpp:1399 | `tools/convert_pros.py`, `cas/convert_fingers.py`, `livingworld/convert_*.py`, `retail_board_export.py` (marquee.big, livingworld.big, createacharacter.big, miscload.big, via the old recomp tree) | DONE for the game 2026-11-23 (Community Edition): pedestrians (46, recipe/livingworld) and vehicles (18, recipe/vehicle, float16 positions now read by cas_part_geometry.cpp) are built from livingworld.big at run time like the pros (main.cpp living_world_model -> marquee_skater_cached, category livingworld / vehicle); material names carry the recipe type ("Retail_<Slot>:<type>") for the colourised clothes / paint and vehicle glass blends; the ped rig's extra bones get their converter parents. --lw-test-ai builds ai_skater_NN from marquee.big. Still converted: private/npcs (only without the game data) and Isaac Clarke (z_legend). No LOD 2 for the run-time pedestrians (the converted <recipe>.lod2 only saved vertices). | |
| **Game audio** `private/game-audio/*` (5.9 GB: grains, collision banks, footsteps, ...) and, on the `sounds` branch, music (3.8 GB), emitters, ambience | main.cpp ~2260-2359; sounds: music_stream.hpp, music_system.hpp, world_emitters.hpp | `tools/prepare_*audio.py` with vgmstream-cli | Native decoders: EA SNR/SNS (codec 3, probably EA-XAS) for the sound banks and XMA2 for music. The only native codec today is EA-XA (movie audio). The banks, MixMap and MPF layout are already read at runtime. |
| **TU3 image tables** `tu3-mapped.bin` (18 MB: crossbar / scorable tables, `profile.txt`), `freeplay-roster.txt` | pause_menu_host.hpp ~903, main.cpp ~2515/6342, pause_submenus.cpp:286 | `tools/prepare_tu3.py` (`skate3_xex_dump`, ReXGlue SDK) from default.xex + default.xexp | DONE for `tu3-mapped.bin` (branch `xex-reader`, `research/XEX_READER.md`): the in-repo XEX2 reader maps default.xex + default.xexp at run time (byte-identical to ReXGlue 0.10.0) and every game reader (crossbar, stats, scoring, scorable names, music lists, water) takes that image; no SDK, no DLL. `freeplay-roster.txt`: DONE 2026-11-23 (see the menu row; the seed list is the recovered constant, as the new-profile unlocks already were). |
| **Movie video** `data/movies/*.vp6` | startup_movie.hpp:117 | Not converted, but decoded by spawning `ffmpeg.exe` from PATH | A native VP6 decoder, or ship ffmpeg. |

## Fine as is

- Runtime caches: `vulkan-map-*.cache`, `vulkan-pipeline.cache`, the `.s3wsi` world-stream index (built by the game from the big).
- Build-time code generation: `src/generated/*` (`tools/listing_transcriber`, `prepare_generated_code.py`) and
  `character-native-programs.json`. This is code, not game data loaded at runtime.

## Not confirmed by the audit

- Whether anything reads `private/maps/*.json`, `private/missions/city-maps`, or the stock folders other than anim / state /
  joystick / camera.
- The exact miscload.big entry paths for `.pat` and `.shk` (the names are present).
- How the `deck.s3deck` seed was made.
- `load_world_sky` for the three DLC worlds.
- Which entry wins when fedata / fedynamic / miscboot hold the same file.
- Whether the playtest finds `private/startup-audio` at all (hardcoded default path; `launch.bat` passes no `--fe-audio`).

## Status on the `career-story` branch (2026-11-14; not merged)

Rows of the tables above that the branch replaces with run-time reads (research/CAREER_STORY.md):

- **Missions `private/missions/*.s3mission`**: DONE. `challenge::build_retail_catalog` builds the catalogue from db.big,
  missions.big, the world streams and the DLC packs at start-up (~300 ms); `--mission-bundle <file>` still reads a converted
  bundle for comparison (`skate3_retail_catalog_check --reference`).
- **`private/missions/signup-characters.tsv`, `mission-leaders.tsv`, `signup-indicators.tsv`, `mission-dmos.tsv`,
  `private/npcs/leaders/*.s3skater`**: DONE. `challenge::build_retail_npcs` + `load_mission_dmos`
  (tools/deck_viewer/mission_npcs.hpp); the characters are built from content/marquee.big by their `livingworld_models` recipe.
- **`mission-data/missions.csv`, `progression.json`**: DONE with the retail career (viewer/examples/retail_career.hpp): the
  challenge and progression-action names come from the database. Still read only with `--legacy-challenge-flow`.
- **`mission-data/challenge-rewards.json`**: the career's payouts and unlocks come from the challenge records
  (challenge/src/progression_rewards.cpp); check whether anything else still opens the file before deleting it.
- STILL converted on the mission path: `private/livingworld/peds|vehicles` (the Large living-world row). World-mapinfo,
  character-unlocks, the retail board and the roster are read at run time since 2026-11-23 (rows above); tu3-mapped.bin is the
  run-time TU3 image since xex-reader.
