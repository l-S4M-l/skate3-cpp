# Learn > On Screen Help > Trick Analyzer (TU3)

Bug from the playtest of build 654014: "trick analyzer is really wrong": the overlay did not flip for stance and drew no
stick line. This note is what TU3 does (read in the partial-symbol IDB copy
`research/private/tu3/symbols/sk83_tu3-trickanalyzer2.i64`, a fresh copy after the first one broke; dumps in
`research/private/tu3/symbols/trickanalyzer1..23/`, scripts `trickanalyzer_dump.py` / `trickanalyzer_bytes.py` /
`trickanalyzer_callers.py`) and how the port follows it. Labels: R = RECOVERED (read in TU3
code or data), I = INFERRED, P = PROVISIONAL. Names in quotes are the IDB's (some are wrong "S2 match" names).

## 1. The pieces

| Piece | TU3 | What it does |
|---|---|---|
| Input side | `GameInputManager + 112` (the analyzer state; reset `82694A30`) | stick history, 16 match slots, the built trail, pending flag `+4976`, clear counter `+4980` |
| Stick history | `PlayerInput::UpdateInput 826962D8`, ctor `82695650` | per game tick, per stick, `push_front(x, -y)` after a per-component dead zone (Y negated by `GameInputManager::Update 82696030`); ring of `0xC9` slots = 200 samples, index 0 = newest (R) |
| Match slots | `826962D8` (after `Matcher::FindMatch`) | on a right-stick match of the UI player with the analyzer on (`826941B8`: Game Settings `+0x9F`, and a `+75` byte of another object that must be 0, meaning not traced, I), first `82694A30` if a trail is pending, then the first free of 16 slots gets {pattern, `Simulation::mTick`, matcher}; a full table drops the match (R) |
| Trick message | `cMsgTrickBegun` kind `0x714CAED3` (MessageDef `822F1F00`, name at `822F1EF0`), sent by `PhysOutModule_MissionSystem::GenerateScoringMessages 82DF0878` for each begun scorable | `+16` native trick index, `+20` player, `+24` loop index, `+28` stance byte (R) |
| Handler | `82693EA0` (registered by `8268EA98` on the analyzer object, which also pushes the 332 trick-name hashes; the list equals the native trick table `0x820862A8` identifiers exactly, 0 differences) | finds the slot, builds the trail, calls SetTrick, sets pending (R) |
| Trail | `82694260` | smoothed samples from the history (section 3) (R) |
| Clear | `GameInputManager::Update 82696030` | while pending: 180 ticks, then `82694A30` (R) |
| HUD data | `TrickAnalyzerHUDData` (`HUDDataFactory::CreateHUDData 8265A7E8`, 0x1C bytes, vtable `823060F4`): `+4` dirty, `+12` vertex count, `+16` vertices, `+20` gesture name, `+24` isRegular; Reset `8266B4D8`, IsDirty `8281DE48` (`lbz r3,4(r3)`), MakeDirty `82510C00` | R |
| SetTrick | `8266B560` | isRegular, gesture art, quad list, MakeDirty (section 4) (R) |
| HUD component | `TrickAnalyzerHUD` ctor `82669700`, vtable `82305E7C`: Tick `82669950`, Render `82669A08`, OnShow `82669878` (state 1), OnHide `826698D8` (state 2), IsEnabled `82669938`; screen 42 = `hud2/trickanalyser.swf` | reveal and drawing (section 5) (R) |
| Movie native | `HUDComponents.TrickAnalyzer_GetTrickData 82663350` | `[data+20 gesture, data+24 isRegular]` (R) |
| Custom control | `AptRenderingIntegration::CustomControlRender 825D4828`, `_type = 'trickanalyzer'` (movie stream 3728) | calls component vtable `+20` (Render) with the Apt `VertexMatrix`; skips every custom control while `ColourScale.a <= 0` (the compare is `vcmpgefp128` of splat(0) >= splat(alpha); IDA prints the register as v91) (R) |

## 2. Which tricks get a trail (flicks, grabs, manuals)

`82693EA0` takes the slots in order and, for each, the 7 `GestureTrickMapping` groups (map offsets `+11352, +0, +1892 ..
+9460`); `82699810` is an `equal_range` by the slot pattern's `FastString<36>` (exact name), and a row matches when the hash of
the lowercase normal or mirrored trick name equals the begun trick's (R). The mapping only holds flick-it gestures (ollie,
nollie, the flips and shuvits of skater / skater90 / skaterN90 / skater_air / skater_fingerflip PATs; 270 rows). So:

- Flicks: the trail of the right-stick motion that matched, then the gesture art of the trick (R).
- Grabs, manuals, grinds, powerslides, reverts, handplants: never match a slot, so nothing changes (the last trail and art stay
  until the 180-tick clear) (R; seen in the hidden runs: `fs_50_50`, `fs_nosegrind`, `fs_willy` "no recorded gesture maps").
- Left-stick gestures are never recorded (only `kRecognizerInputType_RightStickGesture`) (R).
- A trick whose gesture maps through another group (e.g. a Kickflip gesture that a rotated group maps to `Nollie`) gets the
  trail of that gesture and the art of the begun trick (`nollie`) (R; seen in a run).
- The same flick is a different trick in another stance (the mapping's normal / mirrored names): the skater.pat Kickflip
  trace begins `heelflip` for a regular skater riding normal and `kickflip` riding switch, the reverse for goofy (seen in the
  runs, section 7); either name matches the slot.

## 3. The trail (82694260)

- `end = min(history size, 200)`; `a3 = max(mTick - 2, match tick)`; `start = a3 - match tick`, i.e. the trail starts at the
  sample 2 ticks after the match and walks back in time (increasing index) (R; the handler's dispatch point inside the frame
  is not traced, the port handles it after the tick's scoring, I).
- Each output = `((((v[i-1] + v[i-2]) + v[i]) + v[i+1]) + v[i+2]) * 0.2f` for x and y, indices clamped to `[start, end - 1]` (R).
- Stop: when the raw sample is within 0.01 of the previous raw sample on both axes (the first compares with (0, 0)) for the
  5th time in total (the counter never resets), or after 200 outputs (R).
- The output vector (`+32`, inline capacity 200) is cleared only by `82694A30`: a second begun trick without a reset between
  appends to it (R).

## 4. SetTrick (8266B560)

- `+24 = a4`; the gesture `+20 = gFETrickGuideGestures[scoring_trick TrickButtonInputs[0]]` (58 / 59 -> 0, `""`) when the
  trick's scoring_trick exists, else unchanged (R).
- With more than 1 sample: `4n - 4` vertices `(x * 50 -+ 2, y * 50, 0, 1)` from the oldest sample: `(x-2), (x+2)`, then for
  each newer one `(x-2), (x+2)` and, unless it is the newest, `(x+2), (x-2)` to open the next quad; with 0 or 1 samples the old
  list stays (R). The width is only along x, so horizontal strokes are thin (R).
- Then `MakeDirty` (R).

### The stance flip (R)

`GenerateScoringMessages` (`82DF0B78..0B9C`): `+28 = is_regular_stance ? b : !b` with `b` = the begun record's byte `+0xB3`
and `is_regular_stance` = byte `+0x9E` of the animation PhysOut (`*(r14 + 0x38)`). `82693EA0` passes `isRegular = (+28 == 0)`.

- `+0x9E` is `is_regular_stance` (I, strong): the animation PhysOut order of the Skate 2 Rust port (is_riding_fakie,
  is_mirrored, is_riding_switch, is_regular_stance) puts it right after the port's own `+0x9B` fakie and `+0x9D` switch.
- `+0xB3` is the scorable's started-switched flag (I, strong): the port's Scorable layout (`src/scoring.cpp`: begun `+0xBC`,
  ended, tap, switched `+0xBF`) minus the 12-byte head the records use here (the same loop reads valid at `+0x70` = the port's
  `+0x7C`, and the completed-trick loop skips `+0xB2` = tap).

| Skater | Riding | +28 | isRegular (art) |
|---|---|---|---|
| regular | normal / fakie | 0 | true |
| regular | switch | 1 | false |
| goofy | normal / fakie | 1 | false |
| goofy | switch | 0 | true |

So the art follows the effective stance (regular XOR switch). Fakie does not flip it; nollie tricks have their own gesture
art (`nollie_kickflip` ...). The movie mirrors the art with `SkateChallenegeSetGest(isRegular)` (`gesture_item` `_xscale -100`
when true, research/PAUSE_SUBMENUS.md); the trail itself is never mirrored: it is the stick as moved (R).

## 5. The HUD component

- Colour: db.big `player_tool_colours` (class `0x0058105591BB96CB`) `trick_analyzer_user_gesture` (`0x9C94534A5628B11F`)
  `Hash_5CCF6D6EB3511F3D`, Vector3 = (248, 148, 28), times `1/255` (`0x82140F5C`); without the record `flt_830D0850` = (0, 0, 0);
  alpha 1.0, not scaled by the movie's alpha (R).
- Render `82669A08`, per rendered frame of the control: nothing without vertices; `+56` toggles, every second frame `+52 += 1`;
  draws `min(4 * (+52), count)` vertices; when `4 * (+52) == count`: `+60 = 1` and `SetScreenState(42, 3)` (R; the compare is
  `cmpwi r11, 1` at `82669A38`). How often it runs (2026-11-12, after the user's "so delayed" report on the first port, which
  advanced it every second tick on a 30 fps guess):
  - TU3 presents every vblank: `XBox2GraphicsMan::Init 8280A200` fills `renderengine::Device::Parameters` with refresh 60
    (`+0x30`) and presentation interval 1 (`+0x34`), copied by `Device::InitPresentParameters 82A7A6B0` into
    `D3DPRESENT_PARAMETERS.FullScreen_RefreshRateInHz` / `PresentationInterval` for `Direct3D_CreateDevice 82B762D0` (R).
  - The simulation runs one fixed 1/60 tick per presented frame, without catch-up: in the 18 TU3Trace recordings
    (`Skate3Recomp-Windows/Mods/TU3Trace/recordings`, 116,721 ticks, `dt` always 0.0166667) ticks are 15 / 16 ms apart, and
    after a 31 / 32 ms tick the next one still comes 15 / 16 ms later (7,458 of 7,623) (R from TU3 code run in the recomp;
    the recomp's pacing, not 360 hardware).
  - The control is drawn once per frame: `GameModule::Render 826D7E20` -> `827FF1D0` -> `827FF7D0` -> `825D9168` ->
    `825D4E50` renders the Apt list once per pass with level masks 8 (movie), 2, 1, 4 (`82E66CB0` -> `AptRenderListSet::Render
    82E85D00`, the latest completed of 3 lists), and `AptRenderElement::Render 82E852D0` draws an element only in the pass whose
    mask has its level bit (`(1 << level) & mask`) (R).
  So the trail gets one more quad every second game tick (30 quads a second against 60 stick samples a second). The port runs
  0x82669A08's counters once per game tick while shown. A real 360 dropping frames would slow the sim and the trail alike.
- `Draw_QuadList 824FA4A0`: `PRIMTYPE_QUAD_LIST`, non-indexed, the colour and the `VertexMatrix`, so the vertices are the
  control's local units: `mTrickAnalyzer` at stage (640, 571.5), scale 0.95, over `mBacker` at (592, 523.6) (R). Each quad is
  drawn as the triangles (v0, v1, v2), (v0, v2, v3) (I: Xenos quad lists as Xenia expands them; the first quad's vertices are in
  strip order, so it covers 3/4 of its rectangle).
- Tick `82669950`, while shown and the data is dirty: if `+60` (the previous trail was drawn completely) `SetScreenState 3` at
  once; then `+56 = 0, +52 = 1, +60 = 0` and clear the dirty flag (R). OnShow / OnHide reset the same three (R).
- Movie (`hud2/trickanalyser.apt`, R): `SetState(1)` Show(true) / `(2)` Show(false) (mBacker and mTrickAnalyzer visible, the
  gesture hidden); `(3)` UpdateGesture: `GetTrickData`; `""` -> `gestureOff`, else `SkateChallenegeSetGest(d[1])`,
  `SetGestureType(d[0])`, visible, `gestureOn`.

Timeline of one flick: the gesture matches (slot), the trick begins (trail + art + dirty), the next Tick restarts the reveal, the
trail grows one quad every 2 ticks, the art animates in when the last quad is drawn, and 181 ticks after the trick began
(or at the next right-stick match) everything clears; the clear makes the data dirty, so a completed trail is followed by
`gestureOff` (R).

## 6. The port

- `assets/include/skate3/assets/trick_analyzer.hpp` / `assets/src/trick_analyzer.cpp`: `TrickAnalyzerInput` (history, 16 slots,
  `82694260`, the resets, the 180 ticks) and `trick_analyzer_quads` (`8266B560`'s list).
- `TrickAnalyzerHud` (`pause_submenus.{hpp,cpp}`): the data and the component (`set_trick`, `reset_data`, `game_tick`, the
  `trickanalyzer` custom control drawn through `AptHost::custom_control`, so the placeholder shape is no longer drawn).
- `animation/input` `GestureInput::samples()`: the dead-zoned samples the recognisers used; `graph_skater` TickOutput
  `right_stick_sample`, `right_stick_matches` (the right-stick recognitions) and `regular_stance` (packet `regular_stance`).
- `scoring::ScoreEvent::switched` on `trick_begun` (the Scorable's switched flag).
- `pause_menu_host.hpp`: `trick_analyzer_input` / `trick_analyzer_begun` / `trick_analyzer_tick`; the colour from db.big at
  load. `main.cpp`: per game tick input -> scoring (each `trick_begun`) -> HUD tick; `trick_analyzer_maps_fn` = the 7 mapping
  tables; the old `trick_analyzed` (art at once from any published trick, `!--camera-goofy` as isRegular) is gone.
- Test aids (HOST): `--trick-analyzer-trace` (TRICK_ANALYZER lines), `--natural-stance regular|goofy`, `--record-only T1,T2,...`
  (with `--record`), and `--on-screen-help` now wins over the profile's saved settings (the save's block used to overwrite it).
  Scripts `tools/deck_viewer/scripts/trick_analyzer.txt` (normal) and `trick_analyzer_switch.txt` (180, fakie, switch).

## 7. Checks

- `trick_analyzer_tests` (ctest): quad list, trail start / clamps / add order / still stop / 200 cap, slots, append, the
  180-tick clear, the reset on a new match, the 16-slot drop; the colour from the retail db.big.
- Hidden muted runs (University, scratch save copy, `--record` with `--record-only`, `--on-screen-help analyzer
  --trick-analyzer-trace`), every one SHUTDOWN clean with 0 validation messages. The same scripted flick (crouch down, then the
  stock skater.pat Kickflip trace) in the four stance cases:

  | Run | Trick begun (tick) | switched | isRegular | Gesture | Trail |
  |---|---|---|---|---|---|
  | regular, normal | heelflip (166) | 0 | 1 (mirrored) | ollie_heelflip | 7 samples, 24 vertices, drawn by 184 |
  | goofy, normal | kickflip (166) | 0 | 0 | ollie_kickflip | same |
  | regular, switch (after the 180 + board flip, B_SWITCH at 286) | kickflip (376) | 1 | 0 | ollie_kickflip | drawn by 394 |
  | goofy, switch | heelflip (376) | 1 | 1 (mirrored) | ollie_heelflip | drawn by 394 |

  In all four the white gesture arrow and the orange trail point the same way (down, then up-right: the physical flick), so the
  art now follows the stance; the switch runs also show the clear 181 ticks after the ollie (reset at 347, empty circle at 368).
  Sheet: `research/private/trick_analyzer/analyzer_stances_2026-11-11.png` (crops at ticks 170 / 178 / 186 / 215 and
  368 / 384 / 396 / 425); full frames and logs beside it. Before this change the art took `!--camera-goofy` and ignored switch,
  so the regular-switch kickflip art pointed up-left against an up-right flick. (Those runs used the first port's reveal, one
  quad every 4 ticks: "drawn by" 184 / 394.)
- Reveal rate fixed to one quad every 2 ticks (2026-11-12): the same regular / normal run now logs the trick at 166 and
  "drawn 24 vertices" at 175 (was 184); strip `research/private/trick_analyzer/analyzer_rate_2026-11-12.png` (ticks 156, 166,
  168 .. 178, 190: one more segment every second tick, the art at 190).
- Other runs: a grind after an ollie (`fs_50_50`, `fs_nosegrind`, `fs_willy`) logged "no recorded gesture maps to it"; in
  the same run a later Kickflip flick began `nollie` (a rotated group maps the Kickflip gesture to Nollie) and showed the
  `nollie` art with the Kickflip trail.

## 8. Not done / uncertain

- `826941B8`'s second condition (`*(*(obj + 28) + 75) == 0`, obj = a vfunc of the UI input) is not identified (I: not ported).
- The handler's position in the frame (when `cMsgTrickBegun` is dispatched) is not traced; the port runs it after the tick's
  scoring with the same tick number.
- The quad-list triangulation is INFERRED. The frame rate is TU3's code (interval 1, one tick per frame) as the recomp runs it;
  the render thread's lists are triple-buffered, so a render pass that lags the main thread could draw a list twice or skip one
  (not observed; one pass per tick assumed).
- The trail only starts when the scorable begins (cMsgTrickBegun), 15 ticks after the Kickflip gesture in the runs (when the
  scoring port begins it; not checked against a TU3 trace): TU3's order, not changed.
- The gesture art still comes from `private/menu/analyzer.txt` (export of scoring_trick TrickButtonInputs[0]; listed in
  research/RETAIL_DIRECT.md); not moved to a db.big read here.
- Not verified against a TU3 capture of the overlay (none in the repo).
