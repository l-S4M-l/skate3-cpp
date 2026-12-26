# Pause menu (FE crossbar, `core_menu`)

The pause menu is the retail `main/core_menu.swf` screen (ScreenManager template `CrossBar`),
played by a retained APT runtime with native ports of its ActionScript. Nothing about the
rows, icons, layout or animation is hardcoded in C++: the movies and the executable's
crossbar tables drive it.

```powershell
build-viewer\Release\skate3_physics_debug_demo.exe private\University.skate --menu work\retail-ui\core_menu `
  --career-progress 6,7,0,0,-5220 --frames 300 --screenshot work\retail-ui\career-main.png
```

| Option | Meaning |
|---|---|
| `--exe-image PATH` | Unpacked executable mapped at 0x82000000 (default: `../skate 3 recomp/.local/tu3-reference/tu3-mapped.bin`). The crossbar tables are read from it. |
| `--crossbar-mode KEY` | `Career` (default), `CareerPark`, `FreePlay`, `FreePlayPark`, `FreeSkateRestricted`, ... |
| `--career-progress a,b,c,d,e` | `coremenu.GetProgressionData()`: milestone (<0 welcome, <6 progress, else finish), milestone count, start, goal, board sales. The game's come from the career (`Progression::milestone_progress`, research/CAREER_STORY.md 50). |
| `--menu-open 0/1` | Open the crossbar at start (default 1). |
| `--menu-input "f:btn,..."` | Scripted pad presses for captures (`up down left right start b`). |

In the demo, Start opens or closes the menu, B closes it, D-pad up/down moves the row and left/right the tab.

## Pipeline

1. **Assets.** `work/retail-ui/authored/source/...` holds the APT, CONST, GEO and RX2 files extracted from `fedata.big`/`fedynamic.big`.
   Fonts are `data/fe/fonts/*.bmpFont`, bound by their `Family:` field; `futuraglow` lives in `miscboot.big`.
2. **Tables** (`crossbar_menu.cpp`, `CrossbarTables::extract`). This is a C++ port of skate-data's `menu_tables.rs` locators: items found through "ReplayEditor", categories next to them, and per-mode vtables evaluated with a leaf-function interpreter.
3. **Runtime** (`apt_renderer.cpp`, `AptPlayer`/`AptInstance`). It provides:
   - SWF PlaceObject2 replay per instance, with its own playhead and play/stop state
   - backward-goto rebuilds that keep the surviving instances
   - concatenated ARGB colour transforms
   - `_x`/`_y`/`_xscale`/`_alpha`/`_visible`/`_width` overrides that detach from the timeline
   - dynamic text fields with `autoSize`, word wrap and alignment
   - a frame-script VM for the opcode subset the movies' frame actions use
   - registerClass-bound classes constructed as native ports
4. **Native ports** (`crossbar_menu.cpp`). Each cites its APT offset:
   - `screenmanager.apt`: OpenScreen, OnLoaded, IntroComplete, SetScreenState, CloseScreen, OutroComplete, DestroyScreen, ActivateDimmer
   - `core_menu.apt` `__Packages.core_menu`: the constructor and progression panel, SetState, InitializeMenu, UpdateColumn, SetCategory, SetIndex, PositionColumn, UpdateHelperText
   - `menu_part_text_hilite` `HighlightText`: SetTitle, SetState, SetCoop
   - `menu_part_glow` `glow`: setLength
5. **Composition.** `dimmer.apt` (ActivateDimmer) is drawn first, then the screen, through the Vulkan UI pass.

Lifecycle, as the ActionScript does it:
1. `OpenScreen` constructs `core_menu` in root frame 0 and `RegisterScreen` plays `intro`.
2. Frame 4 stops and calls `IntroComplete`, and native code calls `SetScreenState(InitialiseMenu)`.
3. `InitializeMenu` fills the tabs and rows, then plays `animatein` (frames 5 to 34, stop).
4. D-pad presses move the selection, followed by `SetScreenState(RefreshOption/RefreshMenu)`.
5. Close plays `outro` (frames 35 to 46). Frame 46 calls `OutroComplete`, which destroys the screen.
6. `ActivateDimmer` plays `dimmer.apt` `intro` and `outro`.

## Challenge Map (Career > Main > Challenge Map)

A on the Challenge Map row pushes the challenge map FE state over the crossbar, as the game does: the crossbar plays its outro, `map/challengemap.swf` opens and plays its intro, and B pops back (the crossbar reopens with its selection kept). The pause blur stays up throughout. Evidence and addresses: `../../../FE_MENU_REFERENCE.md` sections 3.6 to 3.8.

```powershell
build-viewer\Release\skate3_physics_debug_demo.exe private\University.skate --menu work\retail-ui\core_menu `
  --menu-input "100:a,300:y" --frames 360 --screenshot work\retail-ui\challenge-map-legend.png
```
Scripted buttons: `up down left right start a b x y lb rb`. In play: A select, B back, Y legend, X difficulty, LB/RB tabs.

- **Runtime.** `apt_script.cpp` runs the movie's ActionScript (`__Packages.challengemap`) and every control it imports (menu_picker, tabs, panel, button_menu/button_item2, scrollbar, image_renderer, challenge_info, pick_teammate) as authored. `challenge_map.cpp` is only the native side: `FrontEndState_ChallengeMap` (open, intro states, input), screenmanager.apt's OnLoaded/SetScreenState/UpdateInput/Destroy, `_global.FEChallengeMap`, `Game.ImageRenderer_*`, and `PauseFrontEnd` (the FE state stack).
- **Files.** `work/retail-ui/authored/source/screens/map/challengemap.*`, the controls under `source/controls/`, `source/images/map/map1024.rx2` (from fedynamic.big), and `work/retail-ui/buttons.rx2` for the button glyphs.
- **Verified:** row → FE state 17 push; the crossbar's OnLeave close; OpenScreen, intro, IntroComplete; the state sequence 10, 90, 21, 33, 41; the default map `map1024` drawn through image_renderer; the legend (Y → 120, B → 130) and back (B pops the state); FEChallengeMap return shapes. The flow test is `test_challenge_map_flow` in `tests/rendering/crossbar_tests.cpp`.
- **Inferred:** vt[27] is the intro-complete handler; OnEnter's refreshes sent before the movie loads are dropped; Start in the map leaves the whole pause stack; which pad buttons are the tab codes 7/10/18/19/26/27; button glyph size and anchor; clip event bits (0x40000 construct, 0x200 initialize, 0x1 load); constructor order (children before parent); the map screen draws above the crossbar.
- **Details panel (2026-11-11):** `CIC.RefreshData` / `GetImage` / `GetDescription` follow TU3 (82640380 -> the listing node -> the item handler): a location row's photo is its `fe_locations` image field, read from the retail `big/fedynamic.big` (or the DLC pack) at run time; challenge and location rows have no map helper text (HasHelper 826485A0). See `research/CHALLENGE_MAP_PANEL.md`.
- **Incomplete:** the listings. Tabs, challenge rows, map icons and the cursor come from the MapListing Lua script, the attribute database and the career save, none of which the renderer runs yet, so the panel is empty and no icons are drawn. challenge_info / teammate select are reachable only through listings. Native FE sound cues are recorded as hashes and not played.
- **Not tested:** online challenge map, skatepark maps (`IsUsingDefaultMap` false), PS3 button swaps.

## Status against the Career > Main reference (`G:\Skate 3 recomp\how the menu should look.png`)

The reference is a TU3 capture with a purple colour mod applied (the user confirmed this). The original colours are kept: the decoded icon and plate art is steel-blue/grey.

**Verified (asset or executable evidence plus a capture match):**
- Rows: Career > SinglePlayer in the TU3 tables is ChallengeMap, MyCareerTeam, SkateProfileOffline, SkateWith, SkateFeed, SoloFreeskate, PartyPlay. They localize to the seven reference labels ("##Party Play" is a literal). The disc build has no PartyPlay.
- Tabs and icons: five Career tabs (singleplayer, multiplayer, create, learn, options) with the star selected. Each row icon is a `char160` label state.
- Layout: column x comes from the `cat` tab, and y from COLUMN_Y 225, BASE_SPACING 44 and SELECT_MARGIN 9. Positions match the reference within about 2 px at 1280x720.
- Banner: the progression panel's `finish` state (ID_CROSSBAR_MSG_MILLION) with board sales -5,220. The leading "#" that core_menu prepends is a literal marker and is not drawn.
- Breadcrumb: `GetCurrentModeTitle` "Career", `mArrow`, and `GetMenuName` "Main", placed by `mMode.textLabel._width`.
- Row states: HighlightText colours (on 0x70BBFF, off 0x385570, disabled 0x555555) and help text only on the selected row. The row highlight and help fade in through the authored colour transforms.
- Icon art: untiled RX2 UI textures use the fetch-constant row pitch (dword 0 bits 22..30). The old decoder read half of each row, which produced the striped "bar stack" icons.
- Background: the pause darkening and blur are the FE blur (see `../../../FE_MENU_REFERENCE.md` (recomp root) section 3.3). The ramp runs radius 0 to 8 in steps of 0.8 and tint 255 to 90/85/81 in steps of 15. Both blur passes multiply by the tint. Drawn in Vulkan before the UI (`ScreenBlur`, `blur.frag`).
- Flow: `crossbar_tests.cpp` drives open, intro, InitialiseMenu, navigate, close and outro through the retail movies.
- Native navigation (StartHub 8261B560, 8261F0E8, 8261D9F8): up / down wrap and pass greyed rows by, the same way round; left / right change the section, which opens on its first row that can be chosen. The section and row are kept while the menu's mode stays the same.
- Sounds: `crossbar_in` whenever the menu comes up and `crossbar_out` whenever it leaves (a page over it too: 8261B1F0, 8261B000), `crossbar_up` / `_down` / `_left` / `_right`; a sub-option list has its picker's own `core_nav_*` and `core_a_button`.

**Inferred (reasoned, not proven):**
- Historical per-glyph +1 advance was removed. With owned db.big available, fe_fonts supplies native ScaleX/ScaleY (.028 bold / .022 overprint), offsets and APT aliases; stored advances are used unchanged. Bitmap-only fixtures retain an inferred em fallback.
- Text layout uses Flash conventions: a 2 px gutter, em = Size × 96/72, line advance from LineHeight.
- FuturaOuterGlow is an original fe_fonts alias of futurashadow. Futura Shadow separately pairs its black coverage pass with the sharp futuraheavy foreground, +1 text X (825D6B68 / 82CA1FD8), verified against the mapped executable. These font records are recovered; fallback behavior for absent banks remains limited.
- `FECrossBarScreenMode_*` values follow their order in the executable's string table (only equality is used).
- The dimmer movie is not used for the pause crossbar (`CrossbarScreen::use_dimmer`, off by default): the reference has no brown vignette, and the blur tint accounts for the darkness. The same tint is bound for both blur passes, and the FE manager updates at 30 Hz.
- Each movie ticks at its own `milliseconds_per_frame` (core_menu 16 ms, dimmer 83 ms; main.apt is 33 ms).

**Incomplete:**
- FE blur softness. The blur is the retail one: the ramp (`sub_825C08B0`), the 11-tap shader weights and offsets, and the tint applied in both passes. The background darkness now matches the reference (about 20,17,16 against 21,18,15). The reference still looks softer, though. The render target size the retail routine (`sub_827D3740`) blurs at is not recovered yet, nor whether its third draw block is an extra pass. A lower-resolution source would widen the blur.
- Not ported: `menu_picker` (sub-option lists), `image_renderer` (DLC banner; IsDLCEnabled defaults to false), `button_item2`, the `UpdateInput` sub-option path, and clip-depth masks (unused by these movies).
- Career progression and facts (Project 10, DLC, demo) come from command-line options, not a save.
- The UI renders at the renderer's internal resolution (1280x720 parity mode); the reference was captured at 2560x1440.

**Not tested:** PS3 paths, park-mode enable rules beyond SkateReel/SkateWith, online states.

## Preparing this checkout

From the C++ root, using Python with the existing Rust archive reader:

```powershell
python -B tools/prepare_pause_menu.py "../skate 3 recomp" "../skate 3 data/game/data" work/retail-ui
```

The output directory must be new. It contains original frontend movies, fonts,
textures and provenance, stays ignored, and enables the owned-data menu tests.
Deck/Skater uses Start (keyboard Tab) for the menu, arrows/Enter/Backspace for
navigation. Scene MSAA defaults4x; --no-aa or --msaa 1 disables it. UI and blur
remain single-sampled. Integration retained the native hair blend passes and
three-camera L cycle. See root HANDOFF.md for the current checkpoint.
