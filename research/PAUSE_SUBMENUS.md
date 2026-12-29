# Pause crossbar submenus (offline rows)

Date: 2026-10-30. Scope (user goal): every pause-menu submenu that does not need networking, except Free Play and the
Challenge Map (already ported). Sources: the TU3 image (`private/menu/tu3-mapped.bin`, base 0x82000000) read with
`research/private/tu3/feature_dis.py`, the retail movies' ActionScript (disassembled from `work/retail-ui/authored`), and the
attribute DB (`private/mission-data/mission-data.sqlite`). Labels below: **V** verified in TU3 code / data / bytecode,
**I** inferred, **HOST** a port stand-in.

Code: `assets/include/skate3/assets/retail_screen.hpp` (shared screen host), `assets/include/skate3/assets/pause_submenus.hpp`
and `assets/src/pause_submenus.cpp` (the screens), `assets/src/crossbar_menu.cpp` (sub-options), `assets/src/challenge_map.cpp`
(`PauseFrontEnd` routing), `viewer/examples/pause_menu_host.hpp` (wiring), `tools/deck_viewer/main.cpp` (feeds, reloads, test
flags), data export `tools/menus/export_menu_data.py` -> `private/menu/*.txt` (git-ignored, game-derived).

## Shared host: RetailScreen

Each row runs its retail movie in `AptPlayer` the way screenmanager.apt does: frame 0 `screen = new X(this)`, `RegisterScreen`
-> `ScreenManager.OnLoaded`, the `intro` label, `IntroComplete`, `SetState(n)` from the native state, `UpdateInput(aptKey, 0)`,
the `outro` label, `OutroComplete` (V, screenmanager.apt). A subclass answers `_global.<Object>.<Method>` (`native()`); anything
unanswered is listed by `--menu-screen ROW` as "missing native calls". Hooks: `on_prepare` (load data before the movie is built),
`on_open` (the SetState sequence the FE state sends), `on_input`, `queue_state` (SetScreenState from inside a native call, run
after the ActionScript returns). Base natives: ScreenManager, `Game.ImageRenderer_*`, `FELanguage.GetLanguage` /
`GetLocalizedFormatString` (0x825AA8B8: localize the key, substitute `{n}`), `HUDComponents.PlayerStance_IsRegular`,
`ScreenManager.EnableDimmer` (not defined in TU3 either: no-op, V).

Fixes to the shared Apt runtime found by these movies:
- Opcode 114 `PushZeroSetVar` (pops a name, sets it to 0) was missing: musicplayertest's playlist loop aborted (V, bytecode).
- Script-created clips (`attachMovie`, `createEmptyMovieClip`, `createTextField`) now sort above every timeline clip, as Flash
  keeps timeline depths at -16384 + d (the trick guide's gesture arrow was hidden under the stick backer). Crossbar, challenge
  map, Free Play options and Game Settings captures are byte-identical before/after; the Call Skater panel differs by 296 edge
  pixels of its tiled fill.
- A text field with `autoSize` keeps its anchor when `setTextFormat` resizes it (the credits re-use fields with new sizes).
- `PushByte` is signed: gesture_item's `_xscale = 156` is -100 (a mirror).

## Rows

| Crossbar row | Movie | FE state | Port class | Real behaviour | HOST / not ported |
|---|---|---|---|---|---|
| Learn > Trick Guide | tricks/trickguide | 14 | TrickGuideScreen | 8 categories / sub-categories / 217 tricks with titles, descriptions, gesture + button rows (scoring_trickcategory / tricksubcategory / scoring_trick, gFETrickGuideGestures 0x830273C8, buttons 0x83027350); the menu is read from db.big at run time | the demonstration on the DIST_TrickGuide stage: research/TRICK_GUIDE.md (HOST: a travel to the stage, TU3 keeps the world loaded) |
| Options > Extras | main/extras | 18 | ExtrasScreen | 7 options; cheat code entry in a TextEntryPopup over the screen (popup/sk8popup titled ID_EXTRA_CHEAT_CODE, the stand-in for TU3's keyboard state 46: CHEAT_CODES.md 1a; PC keyboard, case-sensitive; table 0x83025F00, handler 0x82656198, TU3's popups; the effects: research/CHEAT_CODES.md); Videos list | promo codes are online (Flow 134..136); videos need a VP6 player; licences text screen; cheat effects partly ported (CHEAT_CODES.md section 7) |
| Extras > Credits | extras/credits | 25 | CreditsScreen | rolls the retail data/credits/credits.txt (FECredits natives) | - |
| SinglePlayer > Profile: Career | profile/offline_skateProfile | 61 | ProfileScreen | progression (6 milestone rows + 15 challenge groups with real totals, 159 overall), 47 stats, 35 personal bests, tabs | no career save: values 0; milestone lock rule INFERRED; group icons (LoadAssetByName names) not resolved; gamer card / achievements are Xbox LIVE |
| Options > Music Player | musicplayer/musicplayertest | 26 | MusicPlayerScreen | 45 songs (aud_playlists ipod_playlist), volume, Interactive / Playlist, edit mode, on/off (never empty), play marker | song names live in audio\music\ipod.mpf (not decoded): "Track N / Unknown Artist"; no audio playback |
| Options > Game Settings | options/options | 45 | OptionsScreen | TU3 tables (36 rows 0x83026EC8, 13 screens 0x83026FE8, titles 0x83026E90), every value row, Play Mode, Video Calibration | settings persist for the session (carried across reloads), not to disk; popups (auto sign-in warning) not shown |
| Game Settings > Video Calibration | options/videocal | 51 | VideoCalibrationScreen | three pages stepped by A / B | the final Yes/No popup: A finishes as Yes |
| Learn > On Screen Help | (crossbar sub-options) + hud2/trickanalyser, hud2/manualmeter | 56 / HUD 42, 43 | crossbar sub-options, TrickAnalyzerHud, ManualMeterHud | toggles (+0x9F / +0xA1, mutually exclusive), the whole pause stack closes (0x8261EC50), HUD overlays driven per tick | trick analyzer ported (research/TRICK_ANALYZER.md); manual-meter skater flags INFERRED |
| SinglePlayer > Call Skater | cas/spawnskater (mode 100) | 62 | SkateWithScreen | the character-creator set with the highlighted skater (Flow 82, as Free Play); Teammates / Pro / IP groups from db.big; A calls, X dismisses, B back, all to the crossbar over the world (research/CALL_SKATER.md) | pros from converted models |
| Create > skate.Park | (crossbar sub-options) + skatepark/parksetup | 58 | sub-options; parksetup movie | New Park / My Parks / Community / Tutorial (Tutorial only in Career, 0x8261DB48) | see "Not ported" |
| Create > Replay Editor | replay2/replay_editor2, or replay2/replay_editor3 from the Skate.Create pack when CCF0007 is granted (REPLAY_EDITOR_SKATE_CREATE.md) | 12 | ReplayEditorScreen + host recorder | records the presentation at 30 fps (5400 frames, DataSysMan 82726170), timeline, play / pause (RB), scrub (LT / RT), start / end (D-pad), Pro Edit Menu (cameras, Speed, Shake) or with Skate.Create the channel panels (Y: Camera / Speed / Shake / Brightness / Contrast / Saturate / Tint, X menu, B quit), Follow / Tripod / Game cameras | living-world actors not recorded; markers / clips, free and advanced cameras, shake jitter, photos and export not ported; speed steps HOST |
| SinglePlayer > Party Play | partyplay/partyplay (DLC data) | 31 | PartyPlayScreen | player count, each player's pro, event (Spot Battle / S.K.A.T.E. / Hall of Meat / 1-Up), location; see "Party Play" | the rounds (GM_PartyPlay challenges, partyplay_start) |
| SinglePlayer > Edit Skaters | TeamSkater_Selection/team_management (+ import_skater) | 63 (+ 46 keyboard, 68 import) | TeamManagementScreen, ImportSkaterScreen | a card for the player and for each signed teammate (left / right), team name (X), logo grid (Y); Edit Skater (Create-A-Skater) / Change Name / Import Skater for the lit card; see "Edit Skaters" | the names are typed in a TextEntryPopup over the screen (the stand-in for the Xbox keyboard, "Text entry" below); a teammate who was never edited or imported has no picture |

### Game Settings (V unless marked)

- Entry screen 0 (in game, B from a sub-screen returns to screen 1, identical rows). The end options' Change Difficulty opens it on
  screen 2 and B leaves at once (825F13F8 sets +68 = 2, +79 = 1; `play_mode_only`). Selecting: Difficulty -> 2, Audio -> 3,
  Video -> 4 (career) or 6 (free skate; crossbar mode FreePlay*), Control -> 9, Online -> 10, «Feed -> 11 (row enabled only
  online), Video Calibration pushes state 51 (Options 0x8260D290).
- `GameSettings_GetNumOptions` stops before the SFX pack row (one `aud_sound_sets` collection -> SfxPackCount 1).
- Left / right (ReceiveInput 0x8260C258): sliders +-0.1 clamped, < 0.05 -> 0; toggles; Play Mode cycles 0 Easy, 1 Normal,
  2 Hardcore both ways; then SetScreenState(50). The Play Mode row swallows A / up / down.
- Values: GameSettings (pause_submenus.hpp), offsets of the ProfileBackEnd settings block (+0x80..+0xC8, defaults 0x824FFAB0).
- Applied in the port: **Play Mode** (TU3 re-applies the player's attributes at once, 0x8260DE60): once the pause menu closes the
  settings keyed by physics_mode are read again for the new mode and the world stays (`GraphSkater::set_physics_mode` and main.cpp
  `PLAY_MODE ... in place`; ported 2026-12-22 from the Community Edition, before that the district reloaded). Party Play still
  reloads. A mission's AI leader keeps the mode of the load; **HUD** hides
  the trick display and the On Screen Help overlays in free skate (StartInGame 0x825D99C8 applies it only there); **music
  volume / mode** are shared with the Music Player. Stored only (their consumers are not ported or not traced): SFX / dialog
  volume, camera angle, offboard axes, subtitles, minimap, cameraman, vibration, auto sign-in, Hall of Meat mode, «Feed flags.
- The Play Mode shown at start is the physics in use: `--physics-mode`, else the profile's saved one (since 2026-12-23), else Easy
  (HOST: TU3's factory value is Normal).

### On Screen Help and the crossbar sub-options (V)

- Tables found by content: labels 0x83027958 and helper texts 0x83027A00 (6 pointers per kind, kinds 0..6), through the pointers
  to `ID_CROSSBAR_NEW_PARK` / `ID_CROSSBAR_MY_PARKS_HELPER_TEXT`.
- A on a row with `sub_option_kind >= 0` -> level 2, sub 0, `InitialiseSubOption` (0x8261DA58). Up / down wrap (StartHub
  ReceiveInput 0x8261B560), B returns to level 1, A -> OnMenuSelect 0x8261E4A0 by kind.
- core_menu's `mSubColumn` is a menu_picker: the port attaches its `ITEMLABEL` / `HEADER` / `CHECKITEM` clips as `Item` /
  `Header` / `Check` + i (depths 3i..3i+2, y = 30 i, SetItemOffset 30, 5 = GetMaxSubOptions 6 - NULL_ITEM) and drives each
  item's `mText` (the native HighlightText), as menu_picker's CreateItemMovieClips / UpdateText / SetTextState do.
- Kind 4: sub 0 toggles +0x9F (Trick Analyzer) and clears +0xA1, sub 1 the reverse; labels swap to `_OFF` when set
  (GetSubOptionName 0x8261DE88); then PopToState(0).
- Kind 0 (skate.Park): sub 0 New Park pushes state 58 (ParkSetup), sub 1 My Parks a browser (state 59, mode 15), sub 2
  Community (online), sub 3 Tutorial starts the `tut_park_01` challenge at `dist_startpark_tutorialsignup`; Tutorial is counted
  only when the game-mode word 0x830B7AE8 is 1 (INFERRED: Career).
- HUD overlays (HUDManager2::Update 0x82C0F870): shown when the flag is set (and the HUD setting allows), OnShow / OnHide states
  1/2 (analyzer) and 7/6 (meter). Manual Meter: producer 0x8255E080 once per game tick, balance = -right stick Y of the tick's
  pad, states 0..3 with the 0.2 s rule, Tick 0x8266A310 -> SetState 1..5 and `_global.MeterForManualing.Update(int(b*100))`.
  "In a manual" = the ground tick's Balance attribute; "on the ground" = a ground tick ran (INFERRED flags). Trick Analyzer:
  now ported from TU3 in full (2026-11-11, research/TRICK_ANALYZER.md): the right-stick history and match slots of
  GameInputManager, cMsgTrickBegun -> 82693EA0 (only flick tricks a recorded gesture maps to), the stick trail 82694260 /
  8266B560 drawn in the `trickanalyzer` custom control one quad every second frame (0x82669A08, db.big colour 248, 148, 28),
  then SetState(3) shows the art of the trick's first input (`private/menu/analyzer.txt`, TrickButtonInputs[0], 58/59 -> none).
- Stance: gesture_item mirrors the art (`_xscale` -100) when `PlayerStance_IsRegular()` / the data's isRegular is true; the
  kickflip art points to the goofy heelside ("flick on an angle towards your heelside"), so a regular player (the port's
  default; `--camera-goofy` = goofy) answers true. The trick guide and the analyzer now agree (kickflip: down, then up-left).
  The analyzer's isRegular is the skater's is_regular_stance XOR the trick's started-switched flag (GenerateScoringMessages
  82DF0B78; fakie does not flip it), not the guide's profile stance.

### Replay Editor (V for the movie and natives, HOST for the recorder)

- The movie starts itself: `kScrubMode` -> the `instant` label -> `InstantDone` -> (not instant mode) `UpdateReplayEditorReady`,
  `SetState(kMainEditMode)`, `RefreshCursor`. Natives (FEReplayMenu, 825AD800): playhead / cursor / heads / frame count on the
  30 fps time base, encoded length (`ID_REPLAY_EDITOR_LENGTH`, valid when <= 60 s), edit / camera indices, speed, shake.
- Input (edit timeline 0x82612C28 on the port's FE codes): RB play / pause (SetState 18 / 19), A the effects menu (4), B
  finished; effects: up / down rows (5), left / right Speed or Shake (6), A a camera edit mode (1 Follow, 2 Tripod, 10 Game),
  then A commits it for the take and returns to the timeline (9). The playhead moves with SetState(999).
- Host (pause_menu_host.hpp): while the game runs it records the published body snapshot, the skater's joint matrices and the
  gameplay camera every 1/30 s (deque of 5400); with the editor open it publishes the frame at the playhead instead, the
  camera being the recorded one (Game), an orbit around the deck (Follow, right stick) or a fixed point looking at it (Tripod);
  the pause blur is off. LT / RT scrub at 2x.

### skate.Park: New Park / ParkSetup (V unless marked)

- New Park (sub-option 0, 0x8261E738) pushes FE state 58 (vtable 0x82301BD0). OnEnter 0x825D1BF8 opens screen 105, takes every
  `world` collection (class key 0xBC69C54E6E102D88) whose parent is `default_skateparks` (0x299283C42DCF99EA) and whose
  Hash_0C54AD24155E3220 is set as a lot, and each lot's `world` children with Hash_FC96AC5110FA08F6 set as its templates; both
  sorted by Hash_E69A80EE0520102D (comparator 0x825D1AD0). Lots: Start Park, Team HQ (industrial), Downtown, Mega Park; templates
  `_empty` / `_full`. Export: `private/menu/parks.txt`.
- Natives: ParkSetup_GetSelectedName(0 / 1) = the lot / template title (Hash_095E1D9778F0C6F4, 0x825C5808),
  ParkSetup_GetSelectedThumbnail = `fe\source\images\skatepark\` + Hash_6327D79EE89200D8 of the template, GetSelectedBar = +92,
  IsSelectedParkUnlocked = the world's `Unlock` (type 9) through the unlock manager (0x825D2B18); what opens them, and HOST: only in the career:
  CAREER_STORY.md section 67.
- Picture: `data\fe\source\images\skatepark\<name>.rx2` through the asset manager (FETextureData::Load 825E37F0), from
  big/fedynamic.big or, for a DLC lot (Zen Plaza, Downtown Night Park, Back Lot Park), its DLC pack; the port reads both at run
  time (research/PARK_SETUP_PICTURES.md).
- Input 0x825D28C0: up / down the row, left / right the lot or template (a lot change resets the template; clamping INFERRED),
  A (unlocked) 0x825D2588: discard-changes popup when a park is dirty, then 0x825D26C8 travels to the template's world (message
  118, or 0x82512878 when Hash_517A53DE751324B9 is set); B pops. Port: the host travels to `<WorldStream minus DIST_>.skate`
  (StartPark, IndustrialSkatePark, DownTownSkatePark, MegaPark) with an empty mission bundle; on a park map the crossbar uses
  the CareerPark / FreePlayPark mode (Save Park, skate.Park, Replay Editor, Rate / Flag Park).
- Not ported: the full templates' `.park` object lists; My Parks needs saved parks (CommonBrowser state 59); Tutorial is a
  challenge.

### skate.Park: My Parks and Tutorial (V unless marked)

- My Parks (sub 1) pushes FE state 59 (CommonBrowser, vtable 0x82304260, ctor 0x82620BE0) on screen 1 `browser/browser`. Natives
  (`_global.CommonBrowser`, 30, registered at 0x825B75C0: GetTitle 825B7A30, GetNumItems 825B7A70, GetMediaThumbData 825B7AF0,
  OnMediaThumbSelected 825B8268 ...) answer from the state's content provider (+5352). Mode names = table 0x8302792C (value =
  index): 0 WaitForData, 4 LocalSkateParkDataReady, 9 UpdateSelectedMediaThumb. GetCurrentContentType 2 = the movie's 'park'
  layout (Current Owner / Original Author / Park Name / Downloads labels). GetMediaThumbData fields the movie reads: [2] memcard
  thumbnail id (LoadMemcardTexture(10, id)), [5] owner, [6] rating, [8] downloads, [9] location, [10] tags, [12] team, [13] date
  (gmtime, month / day / year outside Europe), [16] online flag, [17] stars, [18] park name, [19] author, [20] DLC.
- ReceiveInput 0x82621778: B pops; down / up move 4, right / left 1 (0x82621B50 stops at the last item, 0x82621D10 does not go
  below 0), a new window of 8 refills (mode 4) else mode 9; A is the movie's UpdateInput (AptNext) -> OnMediaThumbSelected.
- Port (MyParksScreen): items = the parks (parks.txt lots) whose `private/parks/<park>.layout` has objects, named by the lot's
  title, dated by the file; A travels there like New Park (the layout merges at load). HOST: no saved screenshots (blank
  thumbnails), no delete / upload / bookmark, owner / author / team empty; the title is ID_CROSSBAR_MY_PARKS (INFERRED: the
  provider's vt+24 is not traced).
- Tutorial (sub 3, 0x8261E68C, Career only): hashes `dist_startpark_tutorialsignup`, asks the locator
  `tut_park_01_challengelocator_01` (the tut_skpk_01 "Fun-in-a-box" sign-up in DIST_StartPark), teleports there (Simulation +264
  vt+68) and closes the menu (0x8261AFA0). Port: the trip of the story's other teleports (main.cpp `locator_travel`), into that world.

### skate.Park editor (object dropper, FE state 53)

- Objects: game `content/parkassets.big` holds 661 park models (static rails / street / vert / plaza / hubbas / premade / mega /
  misc / ots / downtown / foliage / branded, dynamic dmo_*) plus their textures. `tools/park/convert_park_objects.py` (old
  recomp pipeline: mdl_parser, the material / texture binding of prepare_hawaiian_dream, map_writer) writes one render-only
  `private/parks/objects/<asset>.skate` per model (652; the 9 teleport / spawner entries are not models) and `index.txt`
  (asset, category folder, bounds). HOST: their collision is the visible triangles (render-only maps).
- Grind rails (V): 591 of the models carry tSplineData (RX2 section 0x00EB0004, the native cubic segments GrindData::Add
  82C1EEF0 reads), 3146 rails in all, in the object's local space; the converter keeps them (the old project's
  retail_grind_splines.py). `assets::merge_skate_object` places each segment with the object (A / B / C rotated, D rotated and
  moved, the bounds at words 20 / 24 rebuilt around the rotated box) and names the rail `object:<n>:<asset>/...`; the grind
  provider (`grind_world.cpp` from_map) takes those after the map's WMET-recorded rails, one search group per placed object.
  Verified: grind_ledge.txt's inputs in IndustrialSkatePark with a placed rail along the skater's line -> KnownAir 201 ->
  GrindFiftyFifty 401 on the rail.
- Catalogue: super categories = `fe_park_categories` with Hash_24F106C93466A143 (terrain1 Terrain, terrain2 Other, dmo1 Props),
  sub categories their children, both by Hash_EBF090FD5D04A1C6; items = the parkassets recipes (`<comp n=Category><mod n=name>`,
  LOD 0 arena id = the model, IsHidden skipped) -> `private/menu/park_catalog.txt`. Names: `ID_SKATEPARK_CATEGORY_<label>`,
  objects `ID_SKATEPARK_OBJECT_<name>` when the table has it, else the recipe name (HOST).
- Movie: objectdropper/objectdropper with the 30 `FEObjectDropperScreenMode_*` globals (table 0x8302C440; INFERRED value =
  index) and the SkatePark natives (ObjectDropperScreen). Opened with LB + B in a park (the quick menu's "Edit Park") or
  `--menu-screen ObjectDropper`.
- Editor camera: TU3 0x8288C310 flies the camera with the sticks (input programs via cInputExec; modes +5992: 1 free, 2 object
  rotate with the D-pad in 1 degree steps, 3 accelerating), speeds from the `objectdropper` collections (free_cam: move 0.3,
  turn 0.3, vertical 0.1 per update, scaled by an 8-point height curve; editor_camera objectdropper 40). 825C9818 is the
  button dispatch. HOST (the camera rig is not ported): the cursor starts `distance` ahead of the skater; the left stick moves
  it over the ground relative to the camera (8 m/s), the right stick turns the camera (2 rad/s), the camera stays 7 m behind
  and 5 m above it (the movie's reticle sits on it); the ground height is a ray down the collision. Free cam: A / X the
  catalogue, Y deletes the placed object nearest the cursor, B leaves; catalogue: LB / RB tabs, up / down, A into a category /
  take the object, B back; holding: left / right turn 45 degrees, up / down nudge 0.5 m along the view, A places, X / B another
  object, Y drop. Test hook: `--menu-input` `lstick=x/y`, `rstick=x/y` (held until changed). The held object shows as its yellow bounds (debug lines). Placing / deleting edits
  `private/parks/<map>.layout` ("asset x y z yaw"); leaving the editor with changes reloads the park in place and the viewer
  merges every layout object into the map (`assets::merge_skate_object`, `DebugViewerOptions::map_objects`: drawn with the
  map and solid in its collision).

### Create-A-Skater (Edit Skaters > Edit Skater, FE state 15)

- Data: game `content/createacharacter.big` (19 slots, 481 models, the `cas_db` recipe) read by the old recomp project's
  customiser: `tools/cas/cas_setup.py` runs customisation_catalog.prepare (catalogue + native CAC settings from db.big) and
  customisation_worker.menu_index (the menu tree: Body mods / Merchandise / Edit style / truck and wheel sliders, 2438 pages),
  flattened to `private/menu/cas_menu.txt`, and writes the default skater's profile `private/cas/profile.txt`.
- Screen: CreateSkaterScreen on cas/createskater in layout 0 (the list): `Game.CAC_*` natives answered from the tree
  (title, items, the worn part's `owned` icon, descriptions for unavailable pages), A enters a page / picks a part, left /
  right steps a slider, B backs up; leaving with changes saves the profile.
- Applying: once the pause menu closes, main.cpp runs `tools/cas/cas_build.py` (old project's venv: customisation_worker.build
  assembles character.glb from the picks, this repo's glb_to_skater.py makes `private/cas/custom.s3skater`, ~3 s) and reloads
  with `--character` it (the tools are found by walking up from the working folder, so the playtest folder inside the
  development checkout rebuilds too). Verified, also from build-dist/Skate3Native-playtest: a cap picked under Merchandise >
  Hats appears on the rebuilt skater. HOST: no live preview,
  no thumbnails (`no_image`), no wallet / receipt (everything owned), the worker's unavailable pages (gender, tattoos, presets,
  gestures, stance, style) stay notes; the build needs the old project's venv on this machine.

### Party Play (SinglePlayer > Party Play, FE state 31) (V unless marked)

- The movies and strings are DLC content (user, 2026-10-30): TU3 registers the screens (registry 0x8302F1A8: PartyPlay = 67,
  partyplay/partyplay.swf; PartyPlayPress_Start = 68, partyplay/partyplay_start.swf) and the natives, the DLC
  (`data/fe/source/screens/partyplay/`, `data/fe/languages/english/LANGUAGE_English_play_skate3ng-dlc_play.BIN` with its own
  histogram) has the art and text. `tools/menus/prepare_party_play.py` copies them into work/retail-ui; the deck viewer looks keys
  up in the base strings, then the DLC's (`AptLocalization::set_fallback`).
- Row: the crossbar's PartyPlay row (action 47 in the jump table at 0x8261BD24) pushes state 31 at 0x8261C57C when backend
  +124 -> +16 is 0. State 31 = vtable 0x82303710 (StateManagerFrontEnd::Initialize 0x825E8C40 stores it at +124).
- OnEnter 0x8260EAB8: saves the game mode (+128), 2 players (+100), editing player 0 (+120), every player's skater index 0
  (+64..+76), page 0 (+96), PartyPlayBackEnd event (+12) and location (+20) 0, the location list (0x82518E50), opens screen 67.
  Page setups 0x8260EB78: 0 -> SetState 1, 1 -> 3, 2 -> 6, 3 -> 8 (after 0x82518E50), 4 = start.
- ReceiveInput 0x8260F0B8: page 0 left / right the count 2..4 (SetState 2), A page 1 (3), B restores the mode and pops; page 1 up /
  down the player (wraps, 5), left / right that player's skater (0x8260FBC8 / 0x8260FAB0 wrap and skip unusable ones, 4), A page 2
  (6), B page 0 (1); page 2 left / right the event 0..3 (wraps, 7), A page 3 (list rebuilt, 8), B page 1 (3, 3); page 3 left /
  right the location (wraps, 9), A start, B page 2 (6). The movie's own UpdateInput is empty.
- Natives (PartyPlayCmdTranslator 0x825BA9A8): GetPlayerCount +100, GetPlayerIndex +120, GetPlayerName(i) / GetActivePlayerName
  (0x8260FCE0: the marquee's name id, "#" without a list), GetPartyPlayChallenge = event, GetPartyPlayLocation =
  PartyPlayBackEnd::GetPartyPlayName (the challenge's Title, "#Invalid Title"); GetRoundText / GetPlayerReadyText read state 32
  (+64 round, +60 player) for partyplay_start. GetPartyPlayLargeImage (SetState 10) is not registered and never sent.
- Skaters: the marquee list 0x830C1220 = every leaf `characters_marquee` (0x82C2BCB8); usable = Hash_95E4332C22316FF9 (layout +8,
  0x8260FA08) and Hash_9A19F602E62EC9E0 (+9, 0x82461550), plus a profile unlock when Hash_46437782A3CDBAEA is set (none of the 33
  usable ones). INFERRED: list order = the database order.
- Locations: ChallengeAIManager's per-type lists (0x82565B28): event 0 Spot Battle = challenge type 53, 1 S.K.A.T.E. = 4, 2 Hall
  of Meat = 33, 3 1-Up = 32; 0x82565CF8 adds every challenge of those types except ots_ind_01_ol, key C9AC65847AD93360 and
  1up_bbpk_01 (the Black Box 1-Up joins the list once the Black Box is unlocked). INFERRED: placed challenges only (the templates
  s_k_a_t_e / 1ups / ... have no world), database order. 32 Spot Battles, 10 S.K.A.T.E., 16 Hall of Meat, 14 1-Up.
- Start (0x8260EB78 page 4 -> 0x8260F838): input stops, the screen fades, the game mode becomes GM_PartyPlay, the challenge key /
  world file come from the chosen challenge, the AI skaters go and the players' marquee characters load (vt[4] 0x8260ED48).
  HOST: the port has no party-play round runtime; the district (the converted map next to the current one) reloads at the
  challenge's start locator (the one the Challenge Map's mission bundle uses), as `--mission-inspect fe:party_play` so the
  career's locks do not apply. The chosen pros are not applied to the players.

### Edit Skaters: team name, logo, Change Name, Import Skater (V unless marked)

- The team screen is FE state 63 (vtable 0x82305898; OnEnter 0x82651900 opens screen 108; ReceiveInput 0x82651EE0; OnMenuSelect
  0x82651C70). B in the logo grid returns to the cards (SetState 10, 11); Y (cards) shows the logos (mode 1, SetState 20); X
  (cards) 0x82652118 pushes the keyboard state 46 titled ID_TEAM_MANAGEMENT_ENTER_NEW_TEAM_NAME with the current name.
- The cards (V, 2026-12-24): one lit card per member of the team, 827CAEE8 = the TeamData member records with the active byte (the player's
  among them: a fresh career has 1); the others stay "locked" and cannot be lit. Left / right call OnMenuHilight 0x82651E50, which
  wraps among the signed ones and keeps the choice (dword_83083A04) from visit to visit. GetTeamData 825C36B0 = [count, team name,
  logo id, a photo id per member]; GetSelectedTeammateData 825C38F0 = [index, name] (0 the profile's name, t the name of member
  record t - 1). A team without a name gets popup 302 (`ID_TEAM_MANAGEMENT_EMPTY_TEAM_NAME`, OK) as the page opens, then the
  keyboard for it (0x82651A48, 0x82652278).
- Edit Skater menu, for the lit card: 0 Create-A-Skater (state 15) on its CAC slot (0x826520B8); 1 Change Name = the keyboard titled
  ID_TEAM_MANAGEMENT_ENTER_NEW_TEAMMATE_NAME (index 0 = the profile name +40); 2 Import Skater pushes state 68 for that slot.
- Both keyboards (R, 2026-11-12, dumps symbols/cheatentry/run3): Keyboard::SetData with callbacks (accept 0x826521E0 team /
  0x826522A0 teammate, cancel = the empty stub 0x82B61BB8), mask 0, length 0x10, "an empty text is accepted". Port: the names are
  typed in `TextEntryPopup` over the team screen (`TeamManagementScreen::name_popup`; until 2026-11-12 they were typed in place on
  the screen): those titles, the current name to start from, 16 characters, the mask-0 character set; A sets the name and saves,
  B cancels. HOST: an empty accepted name keeps the old one (what 0x826521E0 / 0x826522A0 do with it is not read).
- Logos: GetNumTeamLogos 825C3BA0, GetLogoAssetID 825C3BC0 (out of range: the current logo), SelectLogo 825C3C48 -> 0x826524B8
  (the team takes it, SetState 21, the grid stays until B). The list (0x82640BB8) = every leaf `challenge_team_logos` whose
  Hash_261A8CE4321B29A6 (user-generated) is off; asset id Hash_C25F26D48CEABD7C. Art: createacharacter.big
  `data/content/createacharacter/texture/<asset id>.rx2` (RECOVERED: LoadAsset 825A5948; CAREER_STORY.md 32). NOT fedynamic.big's
  `data/fe/cas/logos/logo_object_team_[brand_]logo_<name>_mat.rx2`: Edit Skater's thumbnails, on a dark tile (the old export,
  `private/menu/teamlogos.txt` + `teamlogos/`, holds those). The host binds them as `teamlogo:<asset>` and answers the movie's
  ImageRenderer_LoadAsset.
- Import Skater: state 68 (vtable 0x82305678, OnEnter 0x82653460 opens screen 114, ReceiveInput 0x82654270 pops on B). Offline
  ImportSkaters.GetSkaters (825C3E20) lists the ten preset skaters, as on the New Teammate page: the header ID_PRESET_LISTING_TITLE and
  ID_TEAMMATE_PRESET_01..10 (until 2026-12-24 the port took them for other profiles' skaters and listed none). A asks popup 291
  (`ID_IMPORT_SKATER_CONFIRM_IMPORT`; on the New Teammate page 293, `ID_CONFIRM_USE_PRESET`): No is marked, B does nothing. Yes puts
  the preset's record (data/cacrecipes/SavedRecipe<n>.bin) into that CAC slot, the player's own too, takes its pictures and pops.
  Port: the list is an overlay over the team page. HOST: the picture is taken in the character-creator set, so a Yes loads that set,
  shows nothing of it and comes back; the lit preset's preview, which TU3's photo service renders, is left out.
- HOST: the Xbox keyboard is the PC keyboard: the name is typed in place (letters, Shift for capitals, digits, space, Backspace,
  Enter accepts, Esc / pad B cancels, 16 characters as the game's name buffers); team name / logo / player name are saved in
  the profile (ProfileData, TeamData; `private/cas/team.txt` mirrors the player's). The cards' pictures: research/CAS_SKATER_PHOTO.md.

### Data files (`tools/menus/export_menu_data.py`)

trickguide.txt, analyzer.txt, progression.txt (career / challenges / milestone / group rows with totals), music.txt,
profile.txt (stat and best title ids from the TU3 image), credits.txt (from miscload.big), partyplay.txt (skaters and
locations with their start locators). The settings and sub-option tables are
read from the TU3 image at run time (CrossbarTables).

## Sweep: every row of every TU3 crossbar mode (2026-10-30)

Rows from the TU3 tables (`--menu-trace` prints `CROSSBAR_MODE <mode> | <tab> | <rows>` for all 11 modes: Career, CareerPark,
FreePlay, FreePlayPark, FreeSkateRestricted, #Party Play, SKATE_CHALLENGE, TEAM_VS_TEAM_LOBBY, RANKED_LOBBY ...); row types =
the 49-entry table at 0x83027558 (row action jump table 0x8261BD24). Each row once:

| Row (tab) | Offline? | Port |
|---|---|---|
| ChallengeMap (SinglePlayer) | yes | excluded by the task (already implemented) |
| MyCareerTeam (SinglePlayer) | yes | done: team name, logos; Edit Skater (Create-A-Skater), Change Name, Import Skater for the player and each signed teammate |
| SkateProfileOffline (SinglePlayer) | yes | done |
| SkateWith / Call Skater (SinglePlayer) | yes | done (research/CALL_SKATER.md) |
| SoloFreeskate, SoloFreeskateOptions, ResumeCareer (SinglePlayer) | yes | Free Play: excluded by the task (already implemented) |
| PartyPlay (SinglePlayer, Career) | yes | done: the four setup pages; A takes you to the challenge's spot |
| RestartChallenge, ExitPartyPlay (#Party Play mode) | yes | done; both ask first |
| ChallengeObjectives, RestartChallenge, QuitChallenge (first tab while a career challenge runs) | yes | done (CAREER_STORY.md section 54, "The pause menu of a running challenge") |
| SkateFeed (SinglePlayer) | no | 0x8261C644 gates on the online check 0x825DF898 (popup 82) and opens the `skatefeed` web content |
| OnlineChallengeMap, OnlineTeam (kind 5), SkateProfileOnline, Contacts (kind 1), XBLPartyInvite (kind 6), Leaderboards (Multiplayer) | no | online |
| ReplayEditor (Create) | yes | done |
| SkateReel (Create, kind 3) | My Replays / My Photos yes, Community no | done: the local browsers (empty: the port saves no replays or photos) |
| EnterSkatePark (Create, kind 0) | New Park / My Parks / Tutorial yes, Community no | done |
| SavePark (Create, park modes) | yes | done: name the park, saved for My Parks |
| RatePark, FlagSkatePark, Project10 (Create) | no | rate / flag community parks; EA Project Ten online pass |
| TrickGuide, OnScreenHelp (Learn) | yes | done |
| GameSettings (+ Video Calibration), MusicPlayer, Extras (+ Credits, cheat codes) (Options; also SKATE_CHALLENGE mode) | yes | done |
| SignIn (Options) | no | online |
| PlayerList, QuitSession (lobby modes) | no | online lobbies |

Rows in the type table but in no retail mode list: LoadParkFromFile, SaveParkToFile, ImportParkFromMaya, ExportParkToMaya and
MapTutorial (untranslated `##` debug rows), ExitDemo / ReferDemoToFriend (demo build), UploadPark, ViewInvites,
OnlineStartChallenge, SwitchTeam, HostOptions, TeamRanked_Cancel_Matchmaking, ReturnToLobby, SelectActivity (online).

Still missing inside the done rows (not menus): saved park / replay / photo screenshots, the party rounds and the park
tutorial's challenge.

Team card portrait: TU3 shows each teammate's profile photo (`FrontEndState_TeamManagement_Profile_%d.Texture`, registered by
0x82640EB0 from the saved TeamData slot 2N + 1). Since branch `cas-skater-photo` (2026-11-11) the port does it the TU3 way: the
photo is taken when Edit Skater ends, rendered from the `skater_photo` / `photo_effects` records, the background and the
`cac_edit` pose read from the retail files at run time, stored in the profile's TeamData slot 1 and shown from there:
research/CAS_SKATER_PHOTO.md. (The earlier HOST stand-in, a gameplay frame captured 1.5 s after each load, is gone.)

### Save Park and skate.Reel (V unless marked)

- Save Park (row 18, 0x8261C238) posts flow message 120; its flow 0x8270A278 pushes the keyboard state 46 titled
  ID_SKATEPARK_NAME_PARK (alphanumeric, the park's current name), then saves (0x8270A398). Port: TextEntryPopup on
  popup/sk8popup (Popup.GetDescription / GetNumOptions / GetOption / IsPopupCancelable) shows "Name your park: <name>" with the
  caret for the PC keyboard (HOST: TU3 shows the console's keyboard; "Text entry" below); A writes `private/parks/<park>.name` (and an empty layout if none), My
  Parks lists it under that name. The movie hides its clip until the popup manager's ScreenManager.ShowScreen (screenmanager.apt
  0x678); the port shows it on open.
- skate.Reel kind 3: 0 My Replays (CommonBrowser content 1, LocalVideoDataReady), 1 My Photos (content 0, LocalPhotoDataReady),
  2 / 3 community (online). The retail browser shows its own "There is no content." for the empty lists.

### Text entry: TU3's keyboard state 46 and the port's one stand-in (2026-11-12)

TU3 never types on a screen. A screen calls `FrontEndState_Keyboard::SetData` 0x826397D8 (r4 title, r5 text, r6 -> +0x64C
"callbacks instead of flow messages 124 / 125", r7 accept callback, r8 cancel callback, r9 mask, r10 length, a stack byte ->
+0x64D "an empty text is accepted") and pushes FE state 46, which shows the console's keyboard (XboxKeyboard::Open 0x82639CD8,
XShowKeyboardUI). On accept 0x82639590 checks the text of a mask 0 / 1 keyboard against the localized
`ALL_VALID_ALPHANUMERIC_CHARACTERS`; a miss shows popup 0x107 and the keyboard again. The callers read so far (R):

| Caller | Title | Text to start from | Mask | Length | Empty accepted | Result |
|---|---|---|---|---|---|---|
| Extras option 0, 0x826558E8 | `ID_EXTRA_CHEAT_CODE` | "" | 0 | 0x200 | yes | callback 0x82655F98 (keeps 32 bytes) |
| Team name, X, 0x82652118 | `ID_TEAM_MANAGEMENT_ENTER_NEW_TEAM_NAME` | the team's name | 0 | 0x10 | yes | callback 0x826521E0 |
| Teammate name, Change Name, 0x82651C70 | `ID_TEAM_MANAGEMENT_ENTER_NEW_TEAMMATE_NAME` | the selected teammate's name | 0 | 0x10 | yes | callback 0x826522A0 |
| Save Park flow, 0x8270A278 | `ID_SKATEPARK_NAME_PARK` | the park's name | 0 | 0x10 | no (the keyboard again) | flow messages 124 / 125 |

Port (HOST, the console keyboard is not reproduced): every one of them is `assets::TextEntryPopup` on popup/sk8popup over the
screen that asked, editing through `assets::TextEdit` (assets/include/skate3/assets/text_edit.hpp: caret, selection, clipboard,
length limit, valid characters; ctest `text_edit_tests`) and fed by the window's key queue (`Win32Window::consume_text_keys`:
characters and editing keys in the order typed, with the system's key repeat). `PauseMenuHost::typing()` is the entry taking
keys; the deck viewer has one keyboard block for all of them. The caret shows as `|`, a selection between `[` and `]`. The new
career's team / profile names (`skate3_startup_viewer`) keep their own sk8popup rows but use the same `TextEdit` and key queue.
A new typed entry is added to this table and to `typing()`; it gets no key handling of its own (rule: AGENTS.md,
PROJECT_MEMORY.md "Text entry"). Not ported: popup 0x107 (the valid set is checked per key), Save Park's "the keyboard again" on
an empty name (the port keeps the old name), characters outside ASCII.

## Not ported (each is its own subsystem)

- **skate.Park**: Community is online; park thumbnails; the full templates' object lists, undo,
  object budget and the editor's camera rig are not ported.
- **Replay Editor extras**: clip markers, free / advanced cameras, camera shake, photos, export (render to web).
- **Party Play rounds**: the hot-seat rounds are GM_PartyPlay challenges (turns, scoring, partyplay_start's round / ready
  prompts); they need the challenge runtime.
- Online rows (Multiplayer tab, «Feed, Sign In, skate.Reel community, Online Team, Contacts) are out of scope.

## Test flags (deck viewer)

`--menu-screen ROW` opens a row's screen at start and prints its missing natives / events at exit; `--menu-input
"frame:action,..."` (up down left right select back option legend tab_next tab_previous pause type=TEXT key=NAME paste=TEXT
enter_code screen=ROW spawn_picker; `career/` / `picker/` / `freeplay/` prefixes limit a token to that mode); `--menu-trace`
adds the movies' trace() output and the live instance tree (with shape texture ids); `--on-screen-help analyzer|meter` presets the
On Screen Help flags. Always run hidden (`--hidden`).
