# Retail debug leftovers (TU3) and what the port can turn back on

Status 2026-11-13 (branch `debug-leftovers`, merged into main). The user asked, out of curiosity, for debug features that retail
Skate 3 (title update 3, "TU3") still contains but ships switched off, and which of them the native port can re-enable ("it
would be cool").

Sources: the partial-symbol IDA database (three copies of `sk83_tu3-copy.i64`, deleted after the work; make a fresh copy to
continue; dumps and scripts kept in `research/private/tu3/symbols/dbgleft/`, folders `menu1`, `mcam1..5`, `ver1`, `font1..8`, `a_*`, `b_*`), the TU3 mapped image `private/menu/tu3-mapped.bin`,
and the retail `.big` archives (scripts and extracts in the ignored `research/private/debug-leftovers/`). Labels: RECOVERED
(read in TU3 code or data), INFERRED, PROVISIONAL (HOST choice). Already covered elsewhere and not repeated here:
`RETAIL_CODE_CURIOSITIES.md` (font-test / calibration screens, test DMO free-skate records, DMO asset families),
`RETAIL_DEV_MESSAGES.md` (developer comments in the challenge banks), `CHEAT_CODES.md` (the six text cheats). The port's F2
debug camera and F1 console toggle are HOST tools, not TU3 features.

The short version: almost all of EA's debug UI was compiled into the shipping build and then stripped. The linker removed the
functions that built the menus and drew the overlays, but kept their string literals, and many draw calls now go to one shared
empty function. Two real features survive whole: a **free-flying Manual Cam that can teleport the skater**, and a **build-version
line**. The Manual Cam is now the port's F2 debug camera (`[dev] debug_camera`), replacing the HOST camera it had (user,
2026-11-13: "debug cam is actually better than our debug cam swap that instead of our current one with the button b to spawn").
The version line was tried on the branch and dropped at the user's request; section 2 keeps how to draw it.

## Ranking (coolness against cost)

| # | Leftover | Cool | Cost to enable | Port has the pieces | State on this branch |
|---|---|---|---|---|---|
| 1 | Manual Cam (free camera + teleport to it) | high | low-medium | yes (camera, Vault, teleport route) | **merged**: the F2 debug camera (`[dev] debug_camera = on`) |
| 2 | Build-version line ("701313", 8/13/2010) | medium | low | yes (debug font in miscboot.big, UI quads) | built and checked on the branch, dropped (user) |
| 3 | Retail QA screens: font test, calibration shell, music-player test | low-medium | low-medium | mostly (APT player loads any movie) | not done (follow-up) |
| 4 | Bloom debug grid (`postfx.debug`) | medium | medium-high | partly (the port's bloom chain lacks TU3's targets) | not done |
| 5 | Pad-sequence unlocks (EasterEggsBackEnd) | medium | medium | partly (unlock saves; button ids and the enable gate not decoded) | not done |
| 6 | Contest score cheats in `contest_shared` | low-medium | high | no (challenge stategraphs are not run by the port) | not done |
| 7 | Heap memory overlay | low | n/a | no (TU3's heaps have no port equivalent; it would be invented) | not done |
| - | Debug menus, debug overlay, Lua debug text, debug animations, debug input events, old cheat list... | - | - | code gone | documented below |

## 1. Manual Cam: TU3's own free camera (RECOVERED, now the F2 debug camera)

What it does: a fly camera inside gameplay. The left stick flies (RT faster), the right stick looks, the D-pad raises / lowers
it and zooms, and in its "teleport" state B sends the skater to the camera. The world streams around the camera while it is on.

Evidence:
- `CameraPresentation::UpdateManualCam` 827A0490 is intact. `CameraPresentation::Input` 827A0340 calls it each presented
  frame when `mManualCamEnabled` (+0xF50) is set; `GameModule::Render` 826D7F34 passes `allowTeleport = (Presentation+0x74 == 2)`.
- Entry: Hermes `cMsgSetManualCamState` (0xBBE60F48, field `ManualCamState`, Lua-postable) ->
  `Presentation::ReceiveManualCamStateMsg` 8279E9D0: stores the state at +0x74, calls `SetManualCamMode(state != 0)` 827A0260
  (on: copies the current camera matrix `GetMatrix` 827A0C70 into `mManualCam`; its FOV is not copied) and swaps the world
  streamer to `CreateCameraStreamerController` (back to `CreateGameStreamerController` when off).
- The states' names survive just before "Debug Pause Menu" (821D61F8): "On (Game Unpaused)" (821D61B4) = 1 and
  "Teleport (Game Paused)" (821D61C8) = 2. The stripped Debug Pause Menu had a "Manual Cam" row (821D6224).
- While on, the render camera is `mManualCam` (sub_82672178 returns +0xE70 when +0xF50 is set) and its FOVY the frame's
  `mFOV` (+0xF30; `GetFOVY` 827A0DD8), which `CameraFrame::CameraFrame` 828E14B8 sets to 60.
- Tuning: `CameraPresentation::mDebugAttribs` (ctor 8279FB38..50) is Vault class `debugmanager` (FF1968A5C467BCF9), collection
  D7EDBD362D7D2152 in `data/db/skatercollections`. The function reads four floats of its layout: +76 = 2.0 (boost, field
  755C35B34DC2C398), +100 = 0.01 (dead zone, 9ABF1F7BAB43934B), +104 = 90 (turn, 5B12445634A6EEE3), +124 = 0.05 (base,
  88448BA278A8DC76). The field names are not in the retail data.
- Inputs (`miscboot.big` `data/config/input.cfg`, compiled by `InputManager::LoadInputMap` 82697740): `ManualCamSpeed` (46) =
  RTrigger, `ManualCamZoom` (45) = DPadR - DPadL, `ManualCamTelport` (47) = B.pressed. `ManualCamCommit` (44, X) and
  `ManualCamPosInfo` (48, Y) have no reader left.

The step, per presented frame (boost = 2.0 x RT; "c" = cubed stick):

| Input | Effect |
|---|---|
| left stick up / down (linear) | position += view direction x (0.05 x ly + ly x boost), if \|ly\| > 0.01 |
| left stick left / right (cubed) | position += (z cross y) x (0.05 x c + c x boost) = sideways, screen right for right |
| right stick up / down (cubed, negated) | pitch about the camera's x by 0.05 x c x 90 deg (4.5 deg a frame at full stick) |
| right stick left / right (cubed, negated) | yaw about world +Y by the same rate |
| D-pad up / down | height += (boost + 0.025) |
| D-pad right / left | FOV x 1.01 / 0.99 a frame (zoom out / in) |
| B, in state 2 only | `Flow::StateMessage_TeleportToPosition(camera matrix, footForward 0, on board, ...)` (827A0984..98) |

`0.01` (zoom), `0.0174533` (degrees to radians) and `0.025` are constants folded into other symbols
(kSkaterLowBlendCullThresh, kInclineAngle, kMapZoomSpeed); the pitch can go past vertical (over the top).

IDA gotcha found here: in this function the IDB's PPC module swaps the two high bits of VMX128 `vA` register numbers (v85 is
really v53, v80 -> v48, v77 -> v45, v73 -> v41, v92 -> v60, v67 -> v35, v65 -> v33, v94 -> v62, v90 -> v58). Read that way, with
Xenia's operand order (`vmaddfp128 vD = vA*vB + vD`, `vmaddcfp128 vD = vA*vD + vB`), the listing is exactly the step above. The
Hex-Rays output of this function is wrong because of it.

Gate in retail: nothing posts `cMsgSetManualCamState` on a button and no shipped Lua posts it (only `SpectatorUI::OnCamChange`
8289AD40 in online spectating with no player, practically never). A vtable slot whose whole body is `SetManualCamMode(true)`
(824A2180) has no caller.

Port (`tools/deck_viewer/manual_cam.hpp`, wired into the F2 debug camera in `main.cpp`; units `manual_cam_tests`):
- `[dev] debug_camera = on` (or `--debug-camera`): F2 freezes the game (as TU3's state 2, "Teleport (Game Paused)") and flies
  the Manual Cam from the current view; the frame's FOV starts at 60 and is kept between uses, as TU3's one CameraFrame.
- B or Esc spawns the skater on board below the camera, facing its heading, through the spawn-at-position route
  (AdjustSpawnPosition, `Actor::Teleport`, Teleporting 702: the session marker's), and leaves the camera at once. HOST: in TU3
  the B message waits until the game resumes, and the camera stays on until it is switched off. F2 again leaves without moving.
  HOST since 2026-12-23: he comes out in his own stance. TU3's footForward 0 is goofy whoever he is (user: "spawning from debug
  cam puts you in goofy most times btw").
- State 1 ("On (Game Unpaused)", the game keeps running and still reads the pad) is not offered.
- The tuning is read from the user's db.big at run time (no Vault data, no fallback values in the source): without it the
  camera does not start.
- INFERRED: the 360 presents at 30 Hz (CLOTH_HAIR.md), so each frame's step is scaled by its seconds x 30.
- PROVISIONAL: the pad stage between XInput and cInputMap is not recovered: the sticks are the raw -1..1 values (as the
  gesture recogniser's), RT 0..1. The spawn passes the view's heading flattened, which is what TeleportPlayerNow makes of the
  camera matrix anyway (it flattens Z for the deck).
- `--debug-camera-test ON,SPAWN` (hidden runs): F2 / B at those presented frames, left stick up and half RT in between.
- Checked 2026-11-13 (hidden, University, Easy): the Vault values read (2 / 0.01 / 90 / 0.05), the camera flies
  0.05 + 2.0 x RT per 30 Hz frame, B places the deck under the camera (Teleporting 702).

## 2. Build-version line (RECOVERED; built on the branch, not merged)

What it shows: `Version (code/char/env): 701313  Build Date: 8/13/2010 12:22:58 PM`, white with a black drop shadow, centred
near the top of the screen, in the game's debug font. 701313 is `Sk8::kPartsVersionString` (INFERRED: a changelist number);
the date is presumably TU3's build.

Evidence: `Sk8::Render::DisplayGameVersion` 8280AF30 snprintfs the format at 821A2108 with `kPartsVersionString` (8302C7FC ->
8222B6E8) and the literal at 8222B6FC, then draws with the font manager's debug font (GraphicsMan+0x441C0's first member;
`cFontManager::GetFontByAptName` 82809208 falls back to "debug", loaded as `data\fe/fonts/debug.bmpFont` 821A0614 =
miscboot.big). cFont: shadow flag (slot 9 82806350, +0x68) on, colour kWhite (slot 7), `CenterText` (slot 36 82806AC0: x -
extent / 2) at x = width x 0.5 and y = min(height x 0.15, (height / lineHeight - 3) x lineHeight); the shadow pass
(sub_828064B8) draws first at `m_shadowOffset` (2, 2) in `m_shadowColor` (0, 0, 0, 1) (`cFont::cFont` 82805CF0); glyphs at
pen + xoffset, top = y + yoffset (sub_82808388).

Gate: its only caller is `DebugFE::Render` 826D3014, behind `byte_830CEC28`, which has exactly one reference in the image
(that read) and is 0. `DebugFE` itself is unreachable (section 4).

Port: built on the `debug-leftovers` branch (commit 989115f, `PauseMenuHost::load_version_overlay` / `render_version_overlay`
behind `[dev] version_overlay`) and checked in a hidden run (screenshot `debug-leftovers-manualcam-version.png` in the
side-session notes), then dropped at the user's request; it is not in main. To redo it: read the three strings from the
executable image the pause host already loads (0x821A2108, the pointer at 0x8302C7FC, 0x8222B6FC), load
`data/fe/fonts/debug.bmpFont` + `debug.rx2` through `RetailFrontendFiles` (it indexes miscboot.big's `data/fe/`), and emit the
glyph quads into the pause host's UI vertices on TU3's 1280 x 720 grid (the shadow pass first). The debug font has 95 glyphs,
line height 18.36.

## 3. Smaller leftovers that still have bodies (not enabled)

- **QA front-end screens** (fedata / fedynamic): `debug/fonttest` (special characters in Futura Medium / Shadow / Overprint /
  Glow), `main/calibration_internal` (an empty shell), and `musicplayer/musicplayertest`, an older music player with developer
  trace strings ("DAVE - Setup - ", "WE SHOULD BE SEEING SOMETHING HERE", placeholder rows "#00. Trackname"). The port's APT
  player loads any movie by key (`load_movie`), so showing fonttest / calibration_internal is a small job; musicplayertest needs
  its `_global` natives answered. Nothing in retail opens them.
- **Bloom debug grid**: `PostFX::Debug_DrawBloomProcess` 827EE758 draws a 3 x 3 grid of the post-effect targets at a third of the
  screen (bloom ghost, the 3D LUTs, the CoC target, ...), called from the end-of-frame post pass sub_827F50B0 (827F52A4) when the
  Vault `postfx` field `debug` (hash DE28DC51848E90D8) is set; retail has it 0. The port's bloom (Skate 2-derived, `bloom.frag`)
  does not have those intermediate targets, so a faithful grid needs TU3's post chain first.
- **Pad-sequence unlocks** (`EasterEggsBackEnd`, ctor 824FCBD8, table 830437A8): three 8-button codes ("freeskatecharacters",
  "freeskateworld", "freeskateall") that call `UnlockablesBackEndCore::Unlock(type 3, FNV-1a of the name)`; the text is
  ID_CHEAT_FREESKATECHAR / LOCATIONS / ALL_UNLOCK_TITLE / _DESC. `QueuePadInput` 824FCCE0 maps pad ids to symbols 0..9, but the
  pad-id to button mapping and the setter of `mButtonsEnabled` (+0xC, false from the constructor) are not decoded yet.
  Codes, as symbols: 0,1,2,3,7,7,4,5 / 1,3,0,2,6,6,5,4 / 0,0,0,0,4,4,4,4.
- **Contest cheats**: `challenge_stategraph/contest_shared.bin` (db.big) calls `GameMode.ContestPlayerScoreCheat()`,
  `ContestAISkaterScoreCheat()` (a 60000.0 constant sits next to them, INFERRED the awarded score) and
  `ContestDebugAIScoreAdjustmentEnabled() / Ratio()`. TU3 binds them to constant stubs (82839358 false, 82839388 1.0, table
  82313144..74). Needs the port to run challenge stategraphs first.
- **Heap memory overlay** (sub_8280AD00, next to the version line in `DebugFE::Render`, at width x 0.6, height x 0.9): one
  "%s = %dkB" line per XAllocator heap. Intact, but it reports TU3's heaps; a port version would be made up.
- **Vault `debugmanager`**: 8 collections (overlays, livingworld, timebars, path, camera, input, jumptrajectories, default;
  24 hashed fields). Apart from the Manual Cam, the only read left is `CensusMan`'s byte +0x79 (826B9940): retail's
  livingworld collection has it set, which selects the evaluative pedestrian spawn path; that is ordinary gameplay.

## 4. Gutted: the code is gone, only names remain (RECOVERED)

- **Debug Frontend Menu.** `StateDebugMenu` (CreateHelper 827208D8; accepts only flow message type 20, which nothing in the
  image constructs) and `DebugFE` (Update 826D2DC8, Render 826D2EB0, GainFocus 826D2C80) survive, but `LoadDebugFEState`
  82702E18 allocates `DebugFE` as 0x18 bytes with no menu: `cDebugFEMenu` and its items were stripped. Its labels remain with no
  reference (IDA xrefs, raw pointers and the lis/addi index all empty): "Debug Frontend Menu", "Select World:", "Select
  Character", "Select Camera Set", "Party Play!", "Record Game", "Play Recorded Game", "Test The Ghost System", "Start bootflow",
  `data\debugfe.ini` (keys World, LocationType, Location, Character, CameraSet, StartAsStandard, Startup, FlowMessage),
  `data\recordedgame.cmd`, `data\test\ghosttest.cmd`. None of those files is in the retail or DLC data.
- **Debug Pause Menu**: Manual Cam, Exit Game, "Maya Play Data", Movie Menu, Challenge, Progression, Teleport to Location,
  Teleport to Stream Hull, Online Debug Menu, Begin / Stop Recording; **Character Debug Menu** (Start Marquee Viewer, Start CAC
  Prototype Viewer, Reload Marquee Viewer Settings, Toggle onscreen reporting, Apply animation); **Online Debug Menu** (Reset
  Simulation, Take Screen Shot, Host Options, Start Challenge Now, Load Sim Stream Xml); **Movie Debug Menu** (Language,
  Subtitle, Select Movie); **Create a Character Test Menu**; **AI Paths | Options** (Show debug info, Draw paths, Draw spawn
  zones, Debug Player ID); front-end control tests ("Debug - Full List / DynamicSelectableList / Category Selector / Menu
  Picker / Slider / Scroller / FEScreen Test"); memory-card tests ("Find Entries MultiFile", "Delete MultiFile Test"). All
  unreferenced strings.
- **Hidden crossbar tab**: `main/core_menu.apt`'s frame labels list a sixth category, `debug`, after options; nothing in
  core_menu.const uses it (data agent, INFERRED a dev-only tab whose content was stripped).
- **Debug overlay**: `Sk8::Debug::TheDebugOverlay` is a 1-byte object created in `Sk8AppMan::InitApp` (826D5394). Every
  `FullFPSDebugDraw` / `DebugDraw` (pedestrians, living-world entities, DMOs, gathering areas, crowds) builds and discards its
  strings; the draw calls go to 82B61BB8, a single `blr` that every empty function in the image was folded into (4627 refs).
  `cChallengeDebugManager`'s slots are stubs too. `HandPlantManager::DebugDrawCompleteTrajectory` 82D63A38 (Vault
  `physics_handplantmanager.display_debug`, 0 in retail) recomputes the trajectory and draws nothing. `PhysOutConditioner_Animation`
  allocates two empty 1-byte "Debug Graph" objects (82DEF8E4).
- **Lua `Debug` module** (registration 8231342C..8C): `DebugText` / `DebugTextTimed` format into an empty printf (sub_82D57F20),
  `DebugTextPermanent` returns nil, `DebugEnableGraph` / `DebugEnableChannel` are `li r3,0; blr`, `IsDebugEnabled` 82839358
  always returns false. Eleven challenge stategraphs still call them (e.g. race_shared "Distance to leader = %i", 1up "Current
  AI Path skill level", skate "Invalid trick!!!", "Leader failed because of wipeout").
- **StateGraph debug behaviours** `PrintOverlay`, `DebugPush`, `DrawDebugUpdateMarker`, `PrintFacingDirection`,
  `PrintHeightOfCom`: every slot a no-op (they still register, so graph data naming them loads).
- **Debug animations mode** (MotionGraph_OnBoard state `DebugAnimations`): the condition `IsInDebugAnimationsMode` is
  `li r3,0; blr`, the generated graph folds it to 0, and the state has no behaviours. Nothing to re-enable (the port already
  returns false).
- **Debug buttons**: input.cfg still binds DebugPrev (D-pad left), DebugNext (right), DebugPause (Start), DebugReplaceSkateboard
  (up), DebugResetWorld (Back), DebugScreenShot (left stick click), ProfileStepIn / Out / NextChild / PrevChild / Toggle /
  RenderToggle (D-pad, with RB). `GameInputManager::GenerateGameInputEvents` 82696680 posts the first five as `cMsgInputEvent`
  (0x7381D2E7) every frame, but no shipped graph or script listens; the screenshot and profiler ids have no reader at all.
- **Write-only flags**: `cMsgAdjustFPS.Lock30FPS` (posted only as 0; RenderMan+0x152, never read) and `cMsgCheatState`
  (Presentation+0x7BF5, never read). `FrontEndState_Cheats` is a mis-transferred name (a marketing / end-of-demo state).
- **Skate 2 cheat list**: a 44-record table at 83043390 (19 pros, then BACKPAINPANDEMIC, ROADRAGE, PLANETOFSKATERS, MENTAL,
  SLOWMOTION, CELEBRATION, WIPEOUTBUTTON, FLOATINGFREEZEFRAME, ONYOUROWN, RAWSLIDE, CAMERA1..5, INVISIBLEBOARD, BLUEBOXMAN,
  BIGHEADMODE, SPECIALCHARACTER1..3, SCREAMINGRAILS, CLOWNED, FREESKATESCORING, NOHUD) is stored by one method (824FC638) into a
  global nobody reads. No effect code and no localized text for any of them.
- **Odds and ends**: `FrontEndState_CaC::ShowDebug` 82604A78 builds "Thumb: <path>" and drops it; `DebugCmdTranslator`'s
  RegisterScreenName / DeregisterScreenName are stubs; orphan strings "%.1f fps", "Free Cam" (gameplay), "profiler",
  "AttribSysProfiler", "Camera Position (%.3f, %.3f, %.3f)", "Skaters:%4d" ... "Terrain:%4d". `StateGameRootFlow::
  DebugMainGameState` is not a debug feature (the online play-now load path under a misleading transferred name).
- **Data**: a debug bitmap font (`fe/fonts/debug.bmpFont` + `debug.rx2`, the version line's font, item 2), test-only Living World entities
  (`state/livingworldentities/test_pro`, an anim-viewer `tester.xml`), test boundaries / streams (`test_gap`, `slap_test`,
  `spotrace_test`, `hall_of_meat_test`, ...), localization placeholders ("... Challenge Title TODO" for ten unfinished challenge
  types, "This is a test for downloadable content. Placeholder.", "subtitle test for skate.3. Peace to all of you."), and an
  `eUNLOCK_CHEATS` category still in the unlock HUD movie.

## Method notes

- `research/private/tu3/symbols/dbgleft/refindex.py` builds `refindex.tsv`: every address the code materialises through
  `lis` (+ `addi` base) + a D-form offset. TU3 often addresses strings as base + offset (`addi r4, r30, (aFoo - 0x821E741C)`),
  which IDA resolves only sometimes; "no reference" above means no IDA xref, no hit in that index and no raw pointer
  (`refscan.py`).
- Agent notes with every address: side-session notes `debug-leftovers.md`, `debug-leftovers-a.md` (UI / overlay),
  `-b.md` (input / cheats), `-c.md` (data).

## Follow-ups worth doing

1. Show the QA screens (fonttest, calibration_internal; musicplayertest with its natives) from a dev flag.
2. Decode `EasterEggsBackEnd`'s pad ids and its enable gate, then wire the three unlock codes into the port's unlock save.
3. Once TU3's post chain is ported, the bloom debug grid behind `postfx.debug`.
