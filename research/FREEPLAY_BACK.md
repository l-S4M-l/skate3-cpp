# Free Play picker: Back (B) returns to the pause menu

Updated 2026-11-11 (branch `freeplay-back`). Target: Skate 3 Xbox 360 TU3. Addresses are the mapped TU3 image (base 0x82000000),
read in a copy of the partial-symbol IDB (`research/private/tu3/symbols/sk83_tu3-freeplayback.i64`; decompiles and listings in
`research/private/tu3/symbols/freeplayback/r1..r12`). Symbol names from that IDB are matches from another build and are only used
where the code agrees with them. The base-XEX/TU3 identity/signature warning still applies.

User report (playtest 654014): "exiting freeplay menu should take you to the pause screen".

## What TU3 does (RECOVERED unless marked)

1. **Entering.** The crossbar (StartHub, FE state 7, vtable 0x82303F90) row dispatch 0x8261BC30 handles the Free Play rows
   (the two row kinds, 27 and 28, that select mode 200): it sends Flow message 82, writes mode 200 (`eScreenMode_Freeskate`) to the picker state
   (StateManager +0xF8, field +64) and calls 0x8261AF30(state 62, 0). 0x8261AF30 sets the crossbar's +394 flag and
   `PushState(62)` unless 62 is already in the stack. Call Skater (row kinds 32 / 37) is the same with mode 100.
   - The FE stack is then `[... crossbar 7, picker 62]`: the crossbar stays in the stack under the picker.
     ExecutePushState 0x82D09C58 calls the crossbar's OnLeave 0x8261B000, which skips its unpause (0x8261F270) because +394 is set,
     so the game stays paused.
   - Flow message 82 (handler 0x826F9B20) runs 0x82706138 on the CAC flow state (`Sk8::Flow::StateCAC`, handlers in the table at
     0x82346080, HandleMessage 0x82705E88) and enters it as a SUB-STATE of the game flow: PauseMan::Push, fade to black, then
     0x827061D8 loads the set (`data\content/world/models/DIST_CreateSakter.rx2` + `_Textures.rx2`) as a loose world. The gameplay
     world is not unloaded.
2. **B in the picker.** The picker's ReceiveInput 0x8264DF18 (FE key 3 = B) in any mode but 300 plays FE sound 0x4CC8B818 and
   calls 0x8264E3A8, which sends Flow message 140. (Key 5 = X sends 138: PushState(34), the Free Play options; key 2 = A is
   OnMenuSelect 0x8264DB30, which sends 137 in modes 200 / 300.)
3. **Flow message 140** (StateCAC HandleMessage 0x82705E88): sets StateCAC +38 and TransitionToInternal(0x827064D8).
4. **0x827064D8** (the Back transition):
   - enter: `PopState(62)` if 62 is in the stack; loading tag on; the FE fader (FrontEndManager +8 object) gets hold bit 7
     (`+20 |= 0x80`) and, when not already black, speed 0.04 per frame (fade to black); a 60-frame counter.
   - update, once the fader is fully black (0x825D5E90): phase 1 unloads the set (`LooseWorldPresentation::UnloadLooseWorld`) and
     resets the character probe collection; phases 2..6 release the previewed skater's assets (CharacterAssetManager); phase 7,
     when the counter has run out: restores four saved 16-byte rows of the presentation object (INFERRED: the gameplay camera
     saved on entry), loading tag off, clears fader hold bit 7 (0x825E6BF8: fade back in), `TransitionToExit` (back to the game
     flow). StateCAC OnLeave 0x827060E8 pulls `kPAUSE_STATE_CAC_FLOW`.
5. **The crossbar comes back.** `PopState(62)` is executed by ExecutePopState 0x82D09F90: it leaves 62 and calls UpdateOnEnter
   0x82D09998 on the new top (the crossbar), which calls its OnEnter (vtable +12) 0x8261ACA8. That OnEnter resets only transient
   flags (+389 / +392 / +393 / +394 ...) and reopens the core_menu screen (screen 69); it does not touch the highlighted tab / row
   (+368 / +372). The game stays paused under it (INFERRED: UpdateOnEnter re-runs the state manager's pause / dimmer update for
   the new top, and the crossbar is the pause menu).

Result in TU3: after the fade, the same gameplay world and skater as before (never unloaded; nothing was picked), paused, with the
pause menu (crossbar) open on the tab and row it was left on: the Free Play row (Career: SinglePlayer > SoloFreeskate; Free Play
mode: its SoloFreeskateOptions-row equivalent). The skater's own physics state is untouched by the flow (INFERRED from the flow:
the world is paused, not reset).

## What the port did (before this branch)

Picker in the gameplay world -> `SKATER_PICKER entering the character-creator set` (the set is a separate scene, `scene_picker`)
-> B: PauseFrontEnd reopened the crossbar over the set ("FE pop spawn skater") -> the deck viewer left the set with
`--menu-open 1` -> on arrival the reused menu host's `prepare_mode` closed that crossbar ("FE pop crossbar", outro still playing)
and the `--menu-open 1` toggle was ignored while it played (`PauseFrontEnd::toggle`: `if (crossbar_.is_open()) return;`).
The player landed in live gameplay with no pause menu (baseline hidden run: physics ticking, "PCU Tour Sign up" HUD on screen).
B also played no sound.

## What changed

- `assets/src/challenge_map.cpp` `PauseFrontEnd`: a picker opened for the set (`open_spawn_picker`) remembers it
  (`picker_in_set_`). B there plays 0x4CC8B818 and closes the picker without reopening the crossbar over the set (state closed);
  B on a picker opened from the crossbar outside the set (no set data) still re-enters the crossbar in place. Both queue the sound
  as the crossbar's other native hash cues are queued (`FE sound 0x4CC8B818`, like StartHub's level-2 B); PauseMenuHost plays only
  named `FE_SOUND_*` cues, so these hash cues stay silent until the FE sound work maps them.
- The deck viewer already leaves the set with `open_crossbar` (`--menu-open 1`): with no crossbar left open in the set, the
  arrival's toggle now opens it over the restored world. The menu host is reused for the return (`FREEPLAY_LOAD reused ...`), so
  the crossbar model keeps the tab and row: SinglePlayer > Free Play, as TU3's OnEnter does.
- `PauseFrontEnd::in_crossbar()` / `PauseMenuHost::in_crossbar()`; test `freeskate_options_authored_ui` walks
  crossbar -> Free Play -> set picker -> B -> arrival and checks the crossbar is open on SoloFreeskate.

## Labels and gaps

- RECOVERED: the row dispatch, FE push / pop and re-entry, the Flow messages 82 / 137 / 138 / 140 / 141, the Back transition's
  steps and sound, the crossbar OnEnter keeping its selection.
- HOST: the set is a separate scene (the port reloads the gameplay map on return; TU3 never unloads it). The return restores the
  skater's root (`FREEPLAY_RESTORE ... mode=picker-return`, existing host snapshot), not its velocity or full physics state, and
  the camera is the respawn camera rather than TU3's saved one. The port's own black + wheel loading presentation replaces TU3's
  0.04 / frame fade and 60-frame hold. A menu host that cannot be reused (a roster change between leaving and returning, not
  reachable by Back) would come back on the first row.
- Not changed: A (Go Skate!, Flow message 137 -> 0x82706938) and X (138), Call Skater's B (mode 100, being reworked on the
  `call-skater` branch), the Free Play character heads (`freeplay-characters`).
- Seen in passing, not changed: `sound_crossbar_leave` in challenge_map.cpp is 0x83ADA44B while its comment (-2085775541) and the
  crossbar OnLeave 0x8261B000 both give 0x83AD974B.
