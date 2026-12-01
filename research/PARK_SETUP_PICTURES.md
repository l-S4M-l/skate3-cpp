# skate.Park > New Park: the Park Setup picture

Branch `park-setup-pictures` (2026-11-11), merged into main 69a775b. Bug from the playtest of build 654014: Create > skate.Park > New Park opens Park Setup
on Lot "Zen Plaza", Template "Zen Plaza - Empty", and the picture box above them is empty.

Labels: R = RECOVERED (read in TU3 code or retail data), I = INFERRED, P = PROVISIONAL. Addresses are TU3 (read in a partial-symbol IDB copy,
deleted after the merge; the decompiled dumps are kept in `research/private/tu3/symbols/parksetup/`).

## Cause

- Not a playtest data gap. The same screen is empty from the dev tree (main d2b340c, `..\skate 3 data` and the Xenia DLC folder
  found up the tree) and from a playtest-layout copy outside the repo (`M:\S3T\park-setup`, the 654014 exe).
- The port loaded the pictures from `work/retail-ui/authored/source/images/skatepark/*.rx2`, a folder `tools/prepare_pause_menu.py`
  copies out of `fedynamic.big`. It holds the 16 base-game pictures only. The DLC lots' pictures live in their DLC packs, so
  Zen Plaza (play pack), Downtown Night Park and Back Lot Park (creator pack) had no picture.
- The DLC lots join the list once `park_db` (db.big + the DLC vaults, `park_session::database`) is set at the world load. Their
  sort keys put Zen Plaza first, so the screen opens on a DLC lot. (`--menu-screen ParkSetup` opens the screen before that, on the
  4 base lots only; use the crossbar path to see the DLC lots.)

## What TU3 does (R)

- `ParkSetup_GetSelectedThumbnail` 825B4638 (no argument): `Snprintf("fe\\source\\images\\skatepark\\%s", 825D2CC0(state 58))`
  (format string 822200B4). There is one picture for the screen: the selected template's. The lot row shows it too.
- 825D2CC0: the template collection `state+80[lot (+84)]` table, entry `+88` (template index) -> `FindCollection`, then field
  0xE89200D8 (`Hash_6327D79EE89200D8`); `"#"` when there is no collection.
- `GetSelectedName` 825B45E8 -> 825D2D90: 0 the lot's title, 1 the template's (`Hash_095E1D9778F0C6F4`, 825C5808).
- The movie's image_renderer calls `Game.ImageRenderer_Load(name, index)`: `GameCmdTranslator::sMethod_ImageRenderer_Load` 825A5D08
  (registered in `GameCmdTranslator::Initialize` 825A3070 at 825A3740) -> `FEImageRenderer::AddTexture` 825E1B50 (new
  `FETextureAsset` in the slot) -> `FETextureData::Load` 825E37F0 (vtable 82301E08 slot 1):
  - file = `Snprintf("%s%s%s", "data\\", name, ".rx2")`, '/' turned into '\\';
  - `assman::FilenameToAssetID(file)` and `cAssetLoader::LoadAsset` on the `cGameAssetManager` singleton: the game's asset
    manager, not a fixed archive;
  - texture id = `RwHash64String(<last path component> + ".Texture")` (kind 0), i.e. the RX2's own texture (each picture RX2
    holds one, e.g. play_00000000.big `screen_zen_park_empty.rx2` -> `screen_zen_park_empty.Texture`; the port takes the first).
- The asset manager reads the archives the game mounted: the base bigs and each installed DLC pack's .big under `dlcbig:`
  (`Sk8::DLC::Manager::EnumerateContent` 0x825810B0 -> `BigHandler::AddArchiveFromFile`, see `assets/include/skate3/assets/
  cas_sources.hpp`). I: the loader finds a name in whichever mounted archive holds it (the DLC pictures exist nowhere else).

## The retail data (R)

Template pictures (`data/fe/source/images/skatepark/<name>.rx2`) and the templates that name them (db.big + DLC vaults, in the
screen's order):

| Lot (title) | Template | Picture | Archive |
| --- | --- | --- | --- |
| Zen Plaza | dist_zenplazapark_empty / _full | screen_zen_park_empty / screen_zen_park | DLC play_00000000.big |
| Downtown Night Park | dist_downtownparknight_full / _empty | screen_dtnight_park / screen_dtnight_park_empty | DLC creator_00000000.big |
| PCU Training | dist_startpark_empty / _full | starter_empty / starter_full | big/fedynamic.big |
| Team HQ | dist_industrialpark_empty / _full | industrial_empty / industrial_full | big/fedynamic.big |
| Downtown | dist_downtownpark_empty / _full | downtown_empty / downtown_full | big/fedynamic.big |
| Stadium | dist_megapark_empty / _full | stadium_emtpy (sic) / stadium_full | big/fedynamic.big |
| Back Lot Park | dist_backlotpark_empty / _full | screen_backlot_park_empty / screen_backlot_park | DLC creator_00000000.big |

fedynamic.big also holds `dlc_generic`, `*_other` and `spacepark_*` pictures that no template names. The play and creator packs
also carry same-named pictures under `data/fe/source/images/map/` (the challenge map's), which this screen does not read.

## Port

- `viewer/examples/pause_menu_host.hpp load_park_setup_pictures`: when the screen is built, reads every
  `data/fe/source/images/skatepark/*.rx2` from the retail `big/fedynamic.big` (`assets::find_cas_game_file`, as the CAS thumbnails)
  and then from each DLC pack (`assets::find_dlc_bigs`, path order); the first archive holding a name wins. Key
  `fe\source\images\skatepark\<name>` (lower case); `fe_image` lower-cases a name it does not find as given. HOST: all of them are
  decoded at build time, because the UI texture table is uploaded once per scene; TU3 loads only the selected one, on demand.
- The converted `work/retail-ui/authored/source/images/skatepark/` is no longer read.
- Log: `PARK_SETUP pictures: N from <archive>` and, once per record set, `PARK_SETUP template <name> picture <key> loaded|MISSING`.

## Evidence

- Before (654014 exe, playtest copy, Create > skate.Park > New Park): Zen Plaza with an empty box; the dev tree the same.
- After (this branch's exe in the playtest copy `M:\S3T\park-setup`, the copy's converted skatepark folder moved out): 16 pictures
  from `private\game-data\big/fedynamic.big`, 2 from the play pack, 4 from the creator pack; all 14 templates `loaded`. Hidden
  muted run stepping through every lot and template: research/private/park_setup_pictures/sheet_2026-11-11.png (7 lots x 2
  templates, each picture its template's). Dev tree run: the same 16 + 2 + 4. Problem lines unchanged (10 before and after),
  SHUTDOWN clean, 0 validation messages.
- Fresh Release build of `.TESTING BUILDS\builds\park-setup-pictures` clean; ctest -j 1 168/168.
- Not done: no TU3 capture of this screen (retail footage has only Replay Editor clips); the match is by file name and archive.

## Playtest files

Nothing new: the playtest already ships `_internal\private\game-data\big\fedynamic.big` (since 654014) and the 9 DLC packs in
`_internal\private\game-data\dlc`. It can drop `_internal\work\retail-ui\authored\source\images\skatepark` (16 files, 0.8 MB).
