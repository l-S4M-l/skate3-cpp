# Replay Editor with Skate.Create (TU3 "CCF0007" path)

Bug from the playtest of build 654014: the port's Replay Editor showed the "Pro Edit Menu" (Cameras + Effects: Speed 100,
Shake Off; footer A Select / B Back / (>) Help). Retail TU3 (the user's screenshot) shows a smaller panel titled **Camera**
with the seven cameras and a Select / Back footer. Branch `replay-camera-menu`. Labels: **R** RECOVERED (TU3 code / data,
address given), **I** INFERRED, **H** HOST (port only), **M** MISSING. The base-XEX / TU3 identity warning of the project
applies. Evidence: IDA copy `research/private/tu3/symbols/sk83_tu3-replay-menu.i64` (script `replay_menu_dump.py`, dumps
`symbols/replay-menu/`), earlier dumps `symbols/replay-fe/`, `replay-backend*/`, and the movies themselves (disassembled with
a research-only Apt disassembler in the session scratchpad).

## 1. Why the port showed the pre-patch menu
- R TU3 has two Replay Editors and picks one at run time with `sub_82518AD0(dword_830670B0, "CCF0007")`: FNV-1 of the string
  (seed 0x811C9DC5), then `sub_82503AE0(unlockables, category 12, hash, 1)` = an unlocked **DLC_PRODUCT** unlockable; else
  `sub_82518A48` (an installed DLC content entry with that id) + `sub_82518B80`. The Skate.Create Upgrade Pack
  (`E33EB431...`, `creator_00000000.big`) grants it: `data/unlocks/creator0_product00000000.unlock` = `DLC_PRODUCT,CCF0007`
  (read by `UnlockablesBackEnd::LoadUnlocksFromFiles` 0x82505220).
- R FE state 12 OnEnter 0x826102A8: `vtbl[14](ST, CCF0007 ? 71 : 72, 0)`; screens table (data 0x8302F618): 71 Replay3 =
  `replay2/replay_editor3`, 72 Replay2 = `replay2/replay_editor2`. Help OnEnter 0x82616AD0: 74 (`replay_help2`) / 73
  (`replay_help`).
- R `replay_editor3` / `replay_help2` are NOT in the base front end: they ship in the Skate.Create pack
  (`creator_00000000.big`: `data/fe/source/screens/replay2/replay_editor3.{apt,const,geo,rx2}`, `replay_help2.*`).
- The port always loaded `replay_editor2` (the comment said "Replay3's movie is not in this game data"; research note line
  "the CCF0007 variant replay_editor3 / help2 is not in the data" was wrong: it is in the DLC). The user owns the pack, so retail
  showed editor3. Without the pack retail TU3 shows exactly the old port screen (that one is not "pre-patch": it is the
  no-DLC editor).

## 2. The two movies (R, ActionScript of the retail movies)
- `replay_editor3` constants differ from `replay_editor2`: kEditSpeed = kEditShake = 0 (editor2: 7 / 8); new kReplayMode_Camera 0,
  _Speed 1, _Shake 2, _General 4, _Tint 6, kUpdateMode **23** (mModeText.text = GetModeText()), kRefreshTint **24**; lists
  mCameraList (7 cameras), mSpeedList {kEditSpeed}, mShakeList {kEditShake}; sliders (`source/controls/highlight_slider`):
  mSpeed (`ID_REPLAY_EDTIOR_PLAYBACK_SPEED`), mSetting (the general slider), mShake (`ID_REPLAY_EDITOR_SHAKE_LEVEL`),
  mRedTint / mGreenTint / mBlueTint / mAlphaTint (`ID_REPLAY_EDITOR_{RED,GREEN,BLUE,ALPHA}_LEVEL`); panel header = GetModeText();
  texts `ID_REPLAY_EDITOR_OPTIONS`, `_APPLY`, `_CREATE_KEY`, `ID_REPLAYEDITOR_EXIT`, `ID_REPLAYEDITOR_CHANNEL_SETTING`; panel
  sizes panelWidth/Height_Menu / _Single / _Tint. editor2-only: `ID_REPLAYEDITOR_ADVANCED_EDIT_MENU` ("Pro Edit Menu"),
  `ID_REPLAYEDITOR_CAMERAS` / `_EFFECTS` sections, mBasicList / mAdvancedList, `ID_REPLAYEDITOR_TAKE_PHOTO`,
  `ID_REPLAY_EDITOR_FINISHED`.
- New natives editor3 calls (ReplayMenuCmdTranslator::Initialize 0x825AD800): GetMode 0x825AE470 (BE+620), GetModeText
  0x825AE3A0 (key by tab: `ID_REPLAYEDITOR_CHANNEL_{CAMERA,SPEED,SHAKE,BRIGHTNESS,CONTRAST,SATURATE}`, 6..9 `_TINT`, else
  `#N/A`), GetModeValue 0x825AE070, GetModeSliderValue 0x825AE0B8 (tab 3: BE+416/20+5; 4: (BE+424-10)/2; 5: BE+420/10;
  else 2), GetCurrentTint 0x825AE120 (BE+640), GetCurrentTintValue 0x825AE138, GetCurrentSliderTintValue 0x825AE190 ->
  0x8250B0B8 and Get{Red,Green,Blue,Alpha}TintValue 0x825AE1C0 / E238 / E2B0 / E328 (snap the stored value to
  `25 * (int)(v * 0.04 + 0.5)`, store it, return /25), IsOverMarker 0x825AE5F0, AnySoftMarkersInClip 0x825AE628.
- `replay_help2` = `replay_help` except the main-timeline page 1 text `ID_REPLAYEDITOR_HELP_TEXT_MAINTIMELINE1_DLC` (a DLC string).

## 3. What the CCF0007 path changes in the code (R)
- **Channels.** BE+620 = the tab 0..6; `sub_82507FC8` makes its ICE channel current: 0 -> 0 camera, 1 -> 5 time, 2 -> 4 shake,
  3 -> 18 brightness, 4 -> 19 contrast, 5 -> 21 saturate, else 22 tint. Every marker function reads the current channel
  (`sub_82C7F3D8` count, `sub_82C7F4B0` start, `sub_82C7F440` IsHardCut): IsOverMarker 0x82508D88, `sub_825084C8`,
  `0x82508828` AnySoftMarkersInClip, the marker limit 0x82613500, the key jumps, DrawHardCuts 0x82508E08 / DrawMarkers 0x82509298.
- **Insert** 0x825083E0: CCF0007 = `ICELITEAuthor::Insert(hard)` in the current channel only (stock: `InsertKeys` 0x82C7F610 =
  a hard cut on channels 0, 5, 4, 1 + MoveCursor +0.0001). So with the pack each channel has its own clips.
- **Delete** 0x825086F0: DeleteMarker on the current channel; on channel 0 with the reset flag: SetCameraZoom 24, speed 100
  (`sub_82C82490` on channel 5), shake Off (`sub_8250A6E8` on channel 4) at the cursor.
- **DrawHardCuts** 0x82508E08: camera colours only when BE+620 == 0; the other tabs draw white bands (alpha 0.65 / 0.85 lit).
- **Timeline keys** ProcessEditTimeLineInput 0x82612C28: Y (key 4) = next tab (wraps 6 -> 0), SetState 23; X (5) = the editor
  menu 0x82614F38 (stock: TakePhoto); B (3) = 0x82614E58 = the quit popup (stock: the editor menu); A on a key marker: the camera
  tab edits the key on release (as stock), another tab opens the effects panel at the key (mode 11, SetState 22 + 4). Instant
  replay 0x82613988: X = the editor menu (stock TakePhoto); hidden UI: Back = menu, B = 0x82614E58 (both variants).
- **Effects panel input** 0x82612328 (ReceiveInput 0x826127B8 case 11 picks it with CCF0007, else 0x82612038):
  Start help; A: nothing on a clip marker, row > 6 -> `sub_82507438(BE, AnySoftMarkersInClip)` + back to the timeline
  (mode 6, SetState 21 / 9), else the camera overwrite path 0x82614430; B back without applying; X ("Create Key") for rows > 6
  except Shake (8): `sub_82507438(BE, 1)` + back; Up / Down: on the Tint tab the tint row (BE+640, wraps 0..3, SetState 24),
  else the row (SetState 5); Left / Right: 0x8250ADF8 / 0x8250AB28 then SetState 6.
- **Rows** `sub_8250B218`: tab 0 table 0x8302CCBC = {0,1,3,2,4,5,6}, tab 1 0x8302CCD8 = {7}, tab 2 0x8302CCDC = {8}, tabs 3 / 4 /
  5 = 9 / 10 / 11, tab 6 = 12 (dwords read in the IDB, `replay-menu/dwords.txt`). Next 0x8250A9C8: tab 0 wraps at 7, tabs 1 / 2
  stay 0, tabs 3..6 reset to 0; previous 0x8250AA78: tab 0 -> 6, tabs 1 / 2 -> 0, tabs 3..6 not clamped.
- **Steps** 0x8250AB28 / 0x8250ADF8: speed +-10 (10..100), shake cycles 0..3, brightness +-20 (-100..100), contrast +-2
  (10..30), saturation +-10 (0..100), tint +-25 snapped (0..250). Tab 0: no change (returns 0) but SetState 6 still runs.
- **Read** 0x825079A0 (on entering mode 11): only the current tab: speed `sub_82C80F48`, shake `sub_8250A780`, brightness
  (int)(elem 56 x 100), contrast (int)(elem 59 x 10 + 0.5), saturation (int)(elem 64 x 100), tint (int)(65 / 66 / 69 / 68 x 255).
- **Apply** 0x82507438: tab 0 nothing; on a clip marker nothing; on a key (IsOverMarker 2) the value goes on the interval; off
  the markers, with the soft flag `sub_82C7FF50` (= `ICELITEAuthor::Insert(false)`, sets mbAdvanced) runs first and a failed
  insert writes nothing. Setters: speed `sub_82C82490` (25 TIME_SCALE), shake `sub_8250A6E8` -> 0x82C81E98, brightness
  0x82C81750 (value x 0.01 -> 55 + 56, interval 113 BRIGHTNESS_OVERRIDE = 1), contrast 0x82C810A8 (x 0.1 -> 57 + 59, 114),
  saturation 0x82C813B0 (x 0.01 -> 63 + 64, 116), tint 0x82C81AC8 (R, G, B, A / 255 -> 65, 66, 69, 68, 119).
- **Element defaults** (RegisterElements 0x82C8FAD8): 55 / 56 BRIGHTNESS_FAR / _NEAR ch 18 default 0 (-1..1); 57 / 59
  CONTRAST_FAR / _NEAR ch 19 default 1 (0..50), 58 / 60 midpoints 0.5; 63 / 64 SATURATE ch 21 default 0 (0..1); 65 / 66 / 68 /
  69 TINT_NEAR_COLOR_X / Y, TINT_FAR_COLOR_X / Y ch 22 default 0 (-1..1), 67 / 70 Z default 1; 113 / 114 / 116 / 119
  *_OVERRIDE (interval). All 8-bit data (dataBits 8).
- **Editor menu** 0x82614F38 (title `ID_REPLAYEDITOR_TITLE`, description "#", cancellable, callback 0x82616270; labels at
  0x8302732C..0x83027344): signed-in saved profile -> 1 Upload / 2 Save Replay (footage <= 60 s; else 2 only), 3 Take Photo
  (CCF0007); CCF0007 + not online -> 4 `ID_REPLAY_EDITOR_REPLAY_MODE`, 5 `ID_REPLAY_EDITOR_RESET_TIMELINE_CURRENT_CHANNEL`,
  6 `ID_REPLAY_EDITOR_RESET_TIMELINE` (no Exit row: B quits). Stock: 7 `ID_REPLAYEDITOR_EXIT` last, or the quit popup when the
  list is empty. 4 -> popup `ID_REPLAY_EDITOR_REPLAY_MODE` {GREENSCREEN, PLAYER_VISIBLE, SKATERS_VISIBLE} (callback 0x82615728:
  each pick posts its flag flipped, Hermes 1809435482 / -132388786 / 35749019); 5 / 6 -> confirm
  `ID_REPLAY_EDITOR_RESET_TIMELINE_CURRENT_CHANNEL_CONFIRM` / `_CONFRIM` (sic), callbacks 0x82615F40 / 0x82615FA0: No reopens
  the menu, Yes `sub_82C7F728(ctrl, all)`: every key of the channel (or of every channel) `ICELITETake::Delete`d, then at
  parameter 0 `ICELITETake::Insert(soft)` and the playhead restored.
- Quit popup 0x82614E58 (CCF0007): `ID_COMMON_WARNING_TITLE` / `ID_REPLAY_EDITOR_QUIT`, No / Yes, callback 0x82616798.
- Camera enables 0x82614658 / 0x82614A18 / 0x82614B70 / 0x82614C78: `ClearSoftMarkers(bBothClips false, bCleanOnly CCF0007)`.

## 4. Port (branch replay-camera-menu)
- `assets::dlc_unlock_granted` (cas_sources): reads the DLC packs' `data/unlocks/*.unlock` like LoadUnlocksFromFiles (the
  CAS sources share the line parser). `PauseMenuHost` asks it for `DLC_PRODUCT,CCF0007` (log `REPLAY_EDITOR Skate.Create
  (CCF0007) granted ...`), loads `replay_editor3` / `replay_help2`, and its movie loader reads a movie that the base front end
  lacks straight from the DLC packs' .big files at run time (`data/fe/<movie>.{apt,const,geo,rx2}`; log `FE movie ... from
  DLC`). No file is copied or converted.
- `ReplayEditorScreen(skate_create)`: the tab (`channel_tab()`), the four colour channels in `replay::Take` (brightness,
  contrast, saturation, tint with the *_OVERRIDE interval flag), the marker functions and the top bar on the current channel,
  `effects_key_create` (0x82612328), Y / X / B / A-on-key as above, `editor_menu` (0x82614F38), `quit_or_menu` (0x82614E58),
  `reset_channels` (0x82C7F728), `apply_channel` (0x82507438), the natives of section 2. The stock path is unchanged.
- I: "Create Key" (and A in a clip that already has soft keys): the new soft key takes the value, and the end key of the part
  after it too when that part ends at a hard cut; the part before ramps into it. The ICELITEAuthor state 15 / 16 copies of
  0x82C82490 / 0x82C81750 (CopyKeyElements, `sub_82C84A30`) were not decoded further.
- I: the colour elements are evaluated linearly between keys; their 8-bit storage is not modelled (ReadEffects could read a
  quantised value in TU3, e.g. a brightness of 40 back as 39).
- I: reset = one fresh interval with the element defaults (the game camera on channel 0).
- H: CanSaveMedia stays false (no signed-in saved profile), so the menu has rows 4..6 only, as an offline TU3 profile without
  a saved profile would.
- The colour channels and Replay Mode are drawn since the follow-up (section 7). FE sounds are not played (as before).

## 5. Checks (2026-11-11)
- Build `.TESTING BUILDS\builds\replay-camera-menu` (Release, --parallel 4, Idle) clean; ctest -j 1 167 / 168 (`asset_loading`
  failed once next to other sessions' test runs and passed twice alone; it does not cover this code).
- 14 hidden muted runs (University, `--no-controller`, `--menu-input` `replay` + `rpad=` presses, `--replay-trace`), every one
  `SHUTDOWN clean`, 0 validation messages; screenshots in `research/private/replay_camera_menu/` (sheet
  `replay_menus_2026-11-11.png`): log `REPLAY_EDITOR Skate.Create (CCF0007) granted`, editor3 / help2 `from DLC`; instant replay
  footer A Edit timeline / X Options / B Exit / Help; A -> **Camera** panel with the seven cameras and A Select / B Back (the
  user's retail screenshot); Y -> "Speed" under the bar, white band; Speed panel (Playback Speed slider, A Apply / X Create Key /
  B Back); Brightness (Setting slider at the middle for 0), Tint (Red / Green / Blue / Alpha sliders); X -> Replay Settings /
  Reset current channel / Reset Timeline; Replay Settings -> Toggle Green Screen / Toggle Visibility Of Your Skater / Of Other
  Skaters; B -> the quit popup; Start -> help with the `_DLC` channel paragraph; D-pad down on Speed -> a Speed clip marker
  while the Camera channel keeps one clip; Speed Left x2 + A -> TIME_SCALE 80 at the cursor. With `SKATE3_DLC_DIR` pointing at an
  empty folder the stock Pro Edit Menu (Cameras / Effects, Speed 100, Shake Off) still opens.
- Not compared with retail beyond the user's Camera screenshot (no capture of the other panels); the playtest folder ships the
  Skate.Create pack (`_internal\private\game-data\dlc\E33EB431...`), so its testers get this editor.

## 7. Drawing the colour channels and Replay Settings (follow-up, same branch)
Evidence: IDA copies `sk83_tu3-replay-colour.i64` (dumps `symbols/replay-colour/`, `replay-colour2/`, `replay-colour3/`, script
`replay_colour_dump.py`) and a research agent's copy `sk83_tu3-replay-colour-agent.i64` (dumps `symbols/replay-colour-agent/`, report in
the side-session notes `replay-colour-fx.md`).
- R `ICELITEUserChannelBrightness / Contrast / Saturate::UpdateFrameEnd` (0x82686DF0 / 0x82687FD8 / 0x826888B8; vtable slot 7):
  while the take's *_OVERRIDE (113 / 114 / 116) at the playhead is on, the channel's near / far elements are written into post-fx
  block B = Presentation+0x7C00 (near +0x00 brightness, +0x04 contrast, +0x08 midpoint, +0x10 saturate; far +0x40..+0x50); off, B
  takes block A's (Presentation+0x7A90) values. Gate: float Presentation+0x7CC8 < 0 (meaning not traced, I: normal).
- R PostFX::SetParameters 0x827F3D20: block B is used when byte Presentation+0x7E00 (set by ICELITE::EditorOn 0x82833E50 and
  SceneLite::Init 0x82836E6C) is set and Green Screen (RenderMan +0x347AC) is 0 (`sub_827E0E68`); its ICE branch calls ApplyFX_NEW
  0x827F13D8 near (0x827F4364) and far (0x827F43A8) with contrast, midpoint, **saturate = the near intensity + 1 for both**
  (0x827F4384 `lfs f0,0x10(r29)`), brightness (one value for r, g, b) and the block's colour (+0x20 / +0x60) as modulate; the result is
  the f_FxMatrix rows of `postfx_visualfxPS`. Green Screen ON: the default branch (game Attrib post-fx, no keyed colours).
  The skater takes the colours like the world, and the camera's motion blurs nothing (0x827F48A0, park_editor/remaining.md 6.2.4;
  until 2026-12-28 the port kept the values of play, so a black and white replay had a coloured skater).
- R Effect set 0x827F4D28: **4414** (0x113E) while ICELITEManager::IsEditorOn; Green Screen: `(set & ~0x17) | 2` (0x827F5038), i.e.
  no bloom. 0x827F50B0 has no branch for 0x20 / 0x1000, so the passes are set 286's (bloom 4, visualfx 0x100, effect 8, full uber 2).
- R Tint (0x82688E78, slot 7 of vtable 0x823075D8): override on -> RenderMan +0x347BC / C0 / C4 / C8 = elements 65, 66, 69, 68 and byte
  +0x347B9 = 1. Only reader 0x827FE770 (in RenderMan's frame 0x827FF7D0 after the gizmo 0x8277F838, before RenderTarget::End and
  the post effects 0x827F53B0, i.e. under the UI): with +0x347B9 set and Green Screen off, Draw_QuadList of a full-screen quad of colour
  (R, G, B, A), blend 0x83068094 (SRC_ALPHA / ONE_MINUS_SRC_ALPHA, as the park gizmo; I: the agent did not read the blend itself).
- R Replay Mode flags: RenderMan ctor 0x827FDAE8 sets Green Screen 0, Skaters Visible (+0x347B0) 1, Player Visible (+0x347B4) 1;
  handlers 0x8279EBD8 / 0x8279EC98 / 0x8279EC38 store (message byte +16 != 0); never reset by the editor. Draw predicate 0x827F9D40:
  skater-type entities ((flags & 0x122) == 0x122): the local player's skater skipped when Player Visible is 0, the others when Skaters
  Visible is 0; every other entity skipped while Green Screen is on. 0x827FE8D8 (after the scene target's begin, before the views):
  with Green Screen an opaque full-screen quad (0, 1, 0, 1) (I: one VMX register read as zero).
- Port: `FrameParams::ice_postfx` (the park post-effect path outside parks), `FrameParams::scene_overlay` (clip-space quads at the end
  of the scene pass, no depth test / write: the tint quad), `DebugViewer::set_replay_look` (one frame; recomputes the visualfx colour
  rows with `apply_fx` = ApplyFX_NEW from the stored post_fx/colour_matrix inputs and the keyed values; Green Screen: no bloom, no
  map, no actors, clear (0, 1, 0); Player Visible off: no skater / board), `PauseMenuHost::replay_frame` (reads the take at the
  playhead: each channel's value when its interval's override is on, and the screen's Replay Mode flags, now TU3's defaults 0 / 1 / 1
  kept across sessions).
- R: the un-keyed inputs are post_fx/colour_matrix's near / far fields: TU3's block A at Presentation+0x7A90 is filled by SetDefaults 0x827A73C8 with
  the same (brightness 0, contrast 1 about 0.5, saturate 0, white; near over into far from 40 m to 150 m, not play's 50 to 100). P: the other ICE-branch constants (bloom
  threshold / intensity, NIS distances, motion-blur intensity, the ICE camera's focus / CoC, fisheye) stay the set-286 defaults.
- I: Green Screen hides the static world and the sky with the other entities (not traced whether they pass 0x827F9D40); the port's
  living-world actors are pedestrians / AI skaters it does not replay, so Green Screen hides them all.
- I: Player Visible off also drops the skater's shadow: 0x827F9FE0 builds the frame's entity list with the predicate (entity byte
  +321), so a skipped entity has no draw at all (the cascades' caster lists were not traced). The port turns its dynamic shadow pass
  off for that frame (its casters are the skater, the board and the frozen living-world actors).
- Checks (2026-11-12): hidden muted runs (University, Brightness +60 / Contrast 2.0 / Saturate +50 / Tint R 250 A 100 applied with A
  on the whole clip, Green Screen, Player Visible off), all SHUTDOWN clean, 0 validation; screenshots and a sheet
  `research/private/replay_camera_menu/fx_*.png`, `fx_sheet.png`. Scene-box means against the baseline: brightness 95 -> 222,
  contrast std 71-87 -> 91-114, saturation 83 -> 114, tint red (R 193, G 67); the editor's menus stay untinted (the quad is under the
  UI, as 0x827FF7D0 orders it). The editor now draws with the set-286 passes (visualfx 1.414 scene multiplier, motion blur, full uber)
  instead of the fast uber, as TU3's set 4414 does; no retail capture of an edited colour clip to compare with. Release build clean,
  ctest -j 1 168 / 168.
- M: Skaters Visible (the port replays no other skater); the set-4414 bits 0x20 / 0x1000 (no consumer found).

## 6. Open questions
1. (Settled: the fill of TU3's post-fx block A, section 7; the set-4414 bits 0x20 / 0x1000 are the lens, PARTY_PLAY.md 13.)
2. The exact key writes of the advanced setters (states 15 / 16 / 18 / 19, `IsEndKeyState`, `ICELITETake::CopyElement`).
3. The element quantisation of `dataBits 8` floats (ICEElementDesc::SetValue / GetValueFloat).
4. Other `CCF0007` callers outside the editor were not followed: 0x8250CC10 (loading a saved replay's channels, from OnLoaded
   0x82610458; the port loads no saved replays), 0x82655478 (an FE list that filters the type-9 entries of the 8-entry table
   0x83025F0C), 0x8261F850, 0x826573C8, 0x82657588, 0x82717C38, 0x827CE400, the replay save 0x8251B290 ("RPLY2" with the pack).
