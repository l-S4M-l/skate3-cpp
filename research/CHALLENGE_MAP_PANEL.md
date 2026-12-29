# Challenge Map details panel and FE text layout (TU3)

Branch `challenge-map-panel` (2026-11-11). User report on playtest 654014 (Challenge Map > Locations > Campus Entrance): retail
shows the title, a location photo (PCU sign, palms, plaza), the description over four lines, then Teleport; the port showed the
title and one line of description ("Banks with ledges, huge Hubbas, a couple") and nothing else. Also: "descriptions in general
don't word-wrap".

Labels: R = RECOVERED (read in TU3 code or retail data), I = INFERRED, P = PROVISIONAL. Game: Skate 3 Xbox 360 TU3 (the
unresolved base-XEX / TU3 identity and signature warning still applies). IDA: the copy
`research/private/tu3/symbols/sk83_tu3-cmpanel.i64` (from `sk83_tu3-copy.i64`), scripts `cmpanel_dump.py`, `cmpanel_bytes.py`
(byte / immediate-pair scans), dumps under `research/private/tu3/symbols/cmpanel/`. Movie scripts read with the recomp's read-only
`tools/vendor/skate3_ui` APT parser (disassembler in the session scratchpad).

## 1. The panel (movie)

- R (`controls/challenge_info.apt`, map mode, 0x6410..0x6491): `CIC.RefreshData(true)`; `mHeader.labelText.text =
  FEChallengeMap.GetChallengeTitle()`; if `CIC.IsImageEnabled()` then `EnableImage(true)` and
  `mRenderImage0.LoadRX2Texture(CIC.GetImage())`; if `CIC.IsDescriptionEnabled()` then `mDescription.labelText.text =
  CIC.GetDescription()`.
- R (`UpdatePositions` 0x5E8F..0x5F68): header, then the image at mYOffset (mYOffset += image._height + 10), then the description
  (mYOffset += floor(26 * labelText.maxscroll) + 10), then the following sections.
- R: the description field (character 68) is multiline + wordWrap, 372 x 24.8 (one line high), Futura 18.
- R (`controls/image_renderer.apt` 0x4CF): `LoadRX2Texture(name)` -> `Game.ImageRenderer_Load(name, ImageIndex)`.

## 2. CIC natives (ChallengeInfo component)

- R 82640290 registers RefreshData 82640380, IsImageEnabled 826404D8, GetImage 826404E8, IsDescriptionEnabled 826404F8,
  GetDescription 82640508. The getters only return globals: byte_830B88B0 (image flag), byte_830B88B1 (name, 256 bytes),
  byte_830B89B1 (description flag), byte_830B89B2 (description, 400 bytes).
- R 82640380 (only when param 0 is true): the challenge map manager (StateManagerFrontEnd -> +0x44 -> +0xE4) current node = the
  top of the listing stack (+0xE5B0 / +0xE5B4) or the root node (+0xE378); image = node vt+0xC (non-null -> flag 1, copy);
  description flag = node vt+8(buffer, 400).
- R listing nodes (cMapListingManager 82D0B800; vtables 82326240 filter node, 823261F8 item node): +4 the type handler,
  +8 the row's Attrib::RefSpec. vt+8 82D0D4A0 -> handler vt+8; vt+0xC 82D0D4D8 -> handler vt+0xC; vt+0x34 82D0D5A8 -> handler
  vt+0x20; vt+0x38 82D0D5D8 -> handler vt+0x24 ("#bad" without a handler).
- R handler interface vtable 82305AA4 (ChallengeMap listing manager):
  - +0xC 82648108 GetImage(RefSpec): only class fe_locations (key DDCD6BC2 3255E508); returns field 786A2D24 F475342B (a string,
    through Attrib::Instance, i.e. inherited). Challenges and world (skate.Park) rows: none.
  - +8 826480A0 -> 826448D8 GetDescription(RefSpec, buf, size): challenges -> the localized Description (or GlobalData text);
    fe_locations -> copies the Description field (6B0BD2BA E508B742, a string id the text layer localizes); other classes false.
  - +0x1C 82648468 GetAction: fe_locations (low key 3255E508) and the class with low key 6E102D88 -> "ID_COMMON_TELEPORT".
  - +0x20 826485A0 HasHelper: true only for map_filter (971D2A3B ED31B4D0) and map_listing (D629DA96 E6DE101E).
  - +0x24 82648608 GetHelper: helper field 5FBB2C3F 59FC6F1A of those two classes, else "#bad".
- R 8264BB10 GetMapHelperInfoString: current node vt+0x2C(selected) -> row; HasHelper ? GetHelper : "#". So challenge rows and
  location rows have no helper text (the port used the category helper / the location description: HOST, removed).
- R data (db.big `fe_locations`, private/mission-data/collections.jsonl): `dist_university_campusentrance` image
  `fe\source\images\locations\campus_entrance`, description `ID_MAP_LOCATION_DESC_UNIV_CAMPUSENTRANCE`; the `default` record gives
  `fe\source\images\locations\locked`. DLC packs' records name their own images (`DLC_location_maloof`, `_gallery`, `_after_dark`,
  `DLC_Location_Danny`; the Zen park rows `skatepark\screen_zen_park[_empty]`).

## 3. Loading the image

- R 825A5D08 `GameCmdTranslator::sMethod_ImageRenderer_Load(name, index)` -> 825E1B50 `FEImageRenderer::AddTexture(name, index)`
  -> FETextureAsset -> 825E37F0 `FETextureData::Load`: `Snprintf("%s%s%s", "data\\", name, ".rx2")`, '/' -> '\\', then
  `assman::FilenameToAssetID` + `cAssetLoader::LoadAsset` (any mounted archive).
- R (retail files): `big/fedynamic.big` holds `data/fe/source/images/locations/*.rx2` (44 files: 512 x 256 DXT5, `locked`
  512 x 128, `any_location` 256 x 128); the DLC packs hold their `DLC_location_*` (512 x 256) and the Zen park shots (256 x 128).
- Port: `assets::challenge_map_location_image(db, record)` reads the field from db.big at run time (with the DLC vaults:
  park_session::database); `PauseMenuHost::map_photo` reads `data/<name>.rx2` from big/fedynamic.big, then the DLC packs
  (assets::find_dlc_bigs), decodes it and uploads it into a UI slot. HOST: UI slots have a fixed size, so
  `prepare_map_images` (before the UI upload) reads every row's image once for its size and reserves two slots per size; the
  least recently used slot of the right size takes a new photo. Nothing is converted or cached on disk.

## 4. FE text layout (all APT text fields)

- R `AptCIH::EnsureStringAllocated` 82E59760 fills `AptAllocateStringParameters` (rect x0, y0, x1, y1 = the field's bounds;
  bMultiline = flag bit 0, bWordWrap = bit 1; box alignment = autoSize) for `pfnAllocateString` 825D6B68 -> the FE text builder
  82CA14D0.
- R 82CA14D0, multiline branch (taken on bMultiline only; bWordWrap is never read): characters are scanned in order; a space
  records the break point; the text from the line start through the current character is measured (font vt+216, the advance sum);
  when it is wider than x1 - x0 (the whole authored box, no gutter) and the line has a space, the line ends at that space (the
  space is dropped). '^' is a forced break. The line count goes to output +112. Single-line fields: one line (box alignment 3 =
  "none" truncates characters past the box; any other alignment sizes the box to the text).
- R 82E59760: `mnMaxScroll` = builder +112 (the number of lines); the `maxscroll` property returns it (82E56878 case 9, after
  EnsureStringAllocated); `scroll` is clamped to it. textHeight = the one-line ascent (+104), unchanged here.
- R 82CA1FD8 / 82CA2118 draw every line at top + line x LineHeight (+ the alignment offset); nothing is clipped to the field's
  height. (A one-line-high description shows all of its lines; the movie moves the next section down by maxscroll.)
- R (movies): in all 178 retail movies the authored multiline and wordWrap flags are equal (406 fields have both, none only one);
  scripts that change them set both (sk8popup, credits, dlc, nucleus_tos); no script sets `scroll`.
- Port (assets/src/apt_renderer.cpp): lines break on `multiline()` at the full box width (was wordWrap and width - 4 px); no
  vertical glyph clip (was: wordWrap fields without autoSize clipped glyphs to the box, so only the first line showed);
  `text_max_scroll()` = the line count for a multiline field (was lines - visible + 1, from the box height).
- Not ported (noted): the single-line "none" box truncation; textWidth of a multiline field is the box width in TU3 (the port
  keeps the widest line; nothing in the retail movies reads it for a multiline field except nucleus_tos' trace).

## 5. The lists

- R data: a tab's lists are the `map_listing` rows under `progression_active` / `progression_completed`, by their order 982BD1EAE2334504
  (82D0E2B0): 100 `sp_team` "Team Challenges" (records with `Teams`, anywhere photos and films; they stand in their own lists too), 1000
  an empty line (a `map_category`; only while the team list is not empty), 1200 1up, deathrace, film, followtheleader, gettingstarted,
  hallofmeat, otl, ots, photo, pro, promotional, skateschool (its script always says no), street, training, 2600 vert. No S.K.A.T.E. list.
  `progression_all` is for a debug switch. The packs' rows under Active / Completed ask for places: always empty. An empty list is left out:
  followtheleader always is (every one of them is a pro's or a Getting Started one). otl asks for `GlobalData.DebugOnly == false`.
- R a row's group = field 50D9293B818507EC (`map_category`) of the challenge's global data, the world or the place (82644228): order
  1349BB6EC1D1E751, heading 465698DD3CC73CA2. 82647EA0 puts a heading above every group when the list has more than one, or always when
  the listing's EAFE7F250C154184 is false (photo, pro, promotional, training; on the Active tab gettingstarted too).
- R 82647B80 sorts by the group's order, then challenges never started, then the localized title. SortAsciiStringCompare 8290F0A8 compares
  byte by byte the places in a text: `ID_COMMON_SORTING_FORMAT` ("AaBb...Zz0123456789^" with the accented letters after their own; set at
  82D081D4), or a table in the code when there is none; what is not in it (a space too) comes last; a name that begins another is equal
  to it (HOST: the shorter first).
- R a heading cannot be chosen (826486F8); "(n)" behind a list's name does not count it (82D0D678); a list opens on its first row that
  can (82D0D100); the movie's menu_picker passes over 'HEADER' rows by itself.
- Port: `Builder::map_category`, `build_map` (retail_catalog.cpp), `MissionHost::populate_map`, `ChallengeMapScreen`. Before, the port had
  15 lists in an order of its own (S.K.A.T.E. among them), no team list, no headings, and the rows in the catalogue's order. Checks:
  `skate3_challenge_bridge_check <data> --props` ("CHALLENGE MAP's lists"), ctest `mission_entry_authored_ui`.

## 6. Icons and pictures

- R 82649FF8, at every change of the highlighted row: the map shows the picture of the row's `World` (tMapInfo 20BBC594CD2FAEF8 +0, a file of
  `data/fe/source/images/map/`). "map_portcarverton" = the map's own `map1024` (the three city districts, Black Box Park, the Maloof Money Cup).
  Skate School has `map_skateschool`, the skate parks `map_skatepark_*`, the packs' worlds their own (in the packs). A list of lists has none.
  Movie state 34 only when it changed; a park's (Bool 0C54AD24155E3220) goes into the frame `mSkatepark` over the city's.
- R 82649CD8 / 8264A2A0: the icons are those of the rows with the highlighted one's `map_category`, its own last; on a details page only its own;
  none while the row's world is a skate park; none of another world when one of the two is a DLC world.
- R the icon = `challenge_global_data.ChallengeIcon` (E616ACDF5A36BFAC: a `fe_map_icons` key at +8), a place's is "teleport"; a record's picture
  FCFE787CCF2F775E is a texture of `data/fe/source/images/icons/minimap.rx2`. It stands at the row's `Location` (8268DB68 with the row's own world).
- Port: `MissionHost::put_on_map`, `ChallengeMapScreen::refresh_map_picture / map_icons`, `PauseMenuHost::map_photo` (one slot is never taken from
  the picture on show). Before, challenges had only the cursor, and Skate School's, the parks' and the packs' stood on the city's picture (the
  packs' two worlds with a differently spelled stream had no cursor either). Checks: `--props` ("CHALLENGE MAP's icons and pictures"), ctest
  `challenge_map_panel`.

## 7. Evidence

- `skate3_challenge_map_panel_tests` (ctest `challenge_map_panel`, retail db.big + fedynamic.big): image names for Campus Entrance /
  Tanker / Kube read from db.big; the University helper wraps exactly like the user's retail Locations capture of 2026-10-28
  ("...Institution of / Higher learning! Plazas, rails, / backyard pools, and Megapark / gnarliness."); maxscroll = 4 there; location
  rows send state 52 (no helper box); the details panel loads each photo, places the description 10 below it, maxscroll = its line
  count, and draws a glyph quad for every glyph of every line. Campus Entrance lays out over four lines as the user describes
  retail: "Banks with ledges, huge Hubbas, a couple / curved monster set of stairs and a whole lot / more going on at the entrance
  to the sickest / skate university in the world."
- Hidden muted runs (`research/private/challenge-map-panel-2026-11-11/shots`, sheet `compare_2026-11-11.png`): Campus Entrance,
  Aletown (Downtown), 2nd & Navy (Industrial), Maloof Money Cup 2010 NYC (DLC pack photo), the University district row (helper box,
  pixel-identical to main) and a challenge's details (full description and its objective, was one line). Game Settings and the
  Trick Guide pages are pixel-identical to main's build-main exe. (The playtest exe in build-dist differs from build-main on the
  trick guide because of its folder's config; build-main is the fair "before".)
- I: no retail capture of this panel exists here; the photo placement and the 4-line wrap follow the movie data and TU3 code and
  the user's description.
