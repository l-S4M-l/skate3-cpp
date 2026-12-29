# Session marker (place / go to marker) and the LB quick menu

Sources:
- the TU3 partial-symbol database (a copy: `research/private/tu3/symbols/sk83_tu3-marker.i64`, decompiles in
  `research/private/tu3/symbols/marker`, `phonelist`, `phonelist2`, `phonelist3`);
- the retail `data/config/input.cfg` (in `miscboot.big`);
- the TU3 input-name table (image 0x821E6918 region);
- the retail `hud2/hudphonelist` movie (ActionScript dump `private/hud-data/actions/data_fe_source_screens_hud2_hudphonelist.txt`).

## Inputs (RECOVERED)

The cInputMap names are in index order in the image. Index 29 is `TopLeftShoulderHeld`, 42 is `SessionMarkerSet` and 43
is `SessionMarkerUse`. `input.cfg` defines them as:

```
TopLeftShoulderHeld = LBumper.held;
SessionMarkerSet = LBumper.held && DPadD.pressed;
SessionMarkerUse = LBumper.held && DPadU.held;
```

## Place and use: `Sk8::PlayerUI::UpdateSessionMarker` 82898FC8 (RECOVERED)

The function runs every frame for the local actor.

### Placing (input 42)

The game asks the marker whether setting is allowed (`SessionMarker::SetSessionMarker` 8289B6D8 with
`VerifyPosition` 8289B7E8).

`VerifyPosition` refuses a spot inside a no-skate world-painter key outside Free Skate and network games, unless a
visual-transition flag allows it. It then asks the UI input owner.

The marker stores four things:
- the actor transform (`sub_82591DA8`);
- `GetFootForwardWithFakie`;
- an on-board byte (`*(state + 28) + 75 == 0`);
- a set flag.

On success the game posts `cMsgSetMarker` (kind 0xF90E4922, the player index). The challenge / objective managers
listen for it; the Lua `JustSetSessionMarker` reads it.

The sound is 0xB91C828F when placed and 0xB602918C when refused (`GlobalFEPlaySound`).

### Using (input 43, held)

1. Nothing happens while the "used" byte is set. Releasing the button clears it, along with the timer and the "no
   marker" byte.
2. With a marker, the game adds 1/60 to the hold timer and measures `d = |marker - actor position|`.
3. If `d > 0.5` m, the hold time needed is:
   - 0.2 s while `d <= 100`;
   - `d * 0.0008888889 + 0.11111111` while `d < 1000`;
   - 1.0 s beyond that.
4. When `IsSafeToUseSessionMarker` 828977A8 allows it and the timer exceeds the hold time, the game:
   - sets the used byte;
   - sets a 3-tick counter;
   - sends `Flow::StateMessage_TeleportToPosition(transform, footForward, isOnBoard, isSessionMarkerTeleport = true,
     largeLoadRadius = false)`;
   - plays sound 0xD28F7F21.
5. Every tick in this branch it posts `cMsgTeleportEffectAmount` (kind 0xFAF37902; the Lua binding names it at 823C2EC0;
   `cMsgTeleport` is a different message, 0x8FCDC5E2, the 96-byte teleport command) with `clamp(timer / required, 0, 1)`.
   The visual director (`VDManager`) handles it: this is the TV static that grows while the button is held. On the
   teleport tick the counter (this+208) is set to 3 and the block at the end of the function posts 1.0 and decrements it
   in the same tick, so 1.0 goes out on the teleport tick and the 2 ticks after it. Nothing ever posts 0.

**The static (RECOVERED, 2026-11-04; report `respawn-fx-camera.md` in the side-session notes, IDA copy
`sk83_tu3-respawnfx.i64`).** Handler 827A9C60 (registered in 827A96F8, shared with cMsgOutOfBoundaryAmount 0xA5BE2E3B)
stores the float at impl+48; `VDWriter::WriteData` 827AAF10 writes it as slot 1 and resets it to -1 every tick;
`VDReader::ReadData` 827AB790 rewrites a present flag (+0x94) every read and copies the value (+0x98) without smoothing.
The flag selects a full-screen noise pass (mode 0x11E | 0x80, sub_827F4D28 / sub_827EE180, pixel shader 0x404923F8,
probably `postfx_basictex_fisheye_noisePS.fpo`, INFERRED); `PostFX::SetNoiseParameters` 827EDE58 re-rolls the grain every
frame (two scroll phases +0.045 / +0.06 per call) and mixes scene and noise by (1 - t, t), t = min(amount, 1) (PostFX+0x460);
the amount is 0 while PauseMan bit 0 is set. So at 1.0 the scene is fully replaced by static, and the effect is off on the
first tick without a post (no fade). The wipeout respawn posts no static (UpdateSessionMarker is the only poster) and no
fade; the marker path posts no fade either (DoTeleport 82706F50 takes the loading-screen path only when the destination is
not within 30 m of streamed geometry, 50 m with largeLoadRadius, or in another world).

**The noise pass (RECOVERED 2026-11-09, branch marker-static).** sub_827EE180 (dump `respawnfx/d31`) binds effect 0x404923F8 when
PostFX+3420 has bit 0x80, after `SetNoiseParameters`; the string table holds `data/render/shaders/final/postfx_basictex_fisheye_noisePS.fpo`
(820AB67C) and `skate3_xenos_translate` reads that program from `shaders_final.big` (90 dwords; textures tf5 `f_noise_texture`,
tf2 `f_vignette_texture`, tf0 `f_video_screen_texture`; constants c0 `f_VignetteUVOffset`, c1 `f_Fisheye_Warp`, c2 `f_bTint`,
c3 `f_NoiseScroll`, c4 `f_NoiseFade`, c5 `f_NoiseDotP1`, c6 `f_NoiseDotP2`; literals c253 (1, -0.8888889, -1, 0), c254 (6.625, 11,
-0.5, 1.7777778), c255 (-2, 0.5, 5.625, 10)). Its math, uv = the screen texcoord:

```
a = tex(noise, uv * (10, 5.625) + scroll.xy)      b = tex(noise, uv * (11, 6.625) + scroll.zw)
grain = saturate(2 * (dot(a, P1) + dot(b, P2)) - 2)
d = uv - 0.5; rr = d.x^2 + d.y^2; r = length(((u - 0.5) * 16/9, v - 0.5))
scene = tex(screen, d * (warp.x * rr^2 + warp.y) + 0.5)
vig = tex(vignette, (c0.x + 1 - r * warp.z, c0.y)); vig = (saturate(vig + c0.w) - 1) * tint.y + 1
out = scene * fade.x * vig + grain * fade.y
```

`SetNoiseParameters` 827EDE58: two phases advance +0.045 and +0.06 per call (wrapping at 4) and become the channel weights P1
(PostFX+864) and P2 (+880): phase p in [k, k+1) puts (k+1 - p) on channel k and (p - k) on channel k+1 (channel 3 blends into
channel 0), so each layer cross-fades through the texture's four noise channels; scroll (+1104) = four fresh
rw::math::RandomImpl values / 65536 every frame (the grain jumps each frame); fade = (1 - t, t) with t = min(amount, 1)
(PostFX+0x460), 0 while PauseMan bit 0. Not recovered: which texture is `f_noise_texture` (the port draws per-texel hash noise
in its place, HOST), and the fisheye / vignette constants of this mode (the port uses warp (0, 1, 0) and tint 0 = no warp, no
vignette, INFERRED from the gameplay view not warping). No blur: the scene goes straight through the pass.

`IsSafeToUseSessionMarker` returns:

```
!state[69] && (!state[59] || !(actor+20)[604]) && physics state != 702 (Teleporting)
```

(RECOVERED, same report.) `actor+44` slot 20 returns the PhysOut; +28 is PhysOut_State, +20 PhysOut_Skeleton.
- State+59 = Processed2468 bit 18 (82DB7504): wiping out, the whole 300 family (the camera's IsWipingOut).
- State+69 = the committed reset: the Wipeout300 Fill 82D3F05C (the ManageRecovery 82D3EAE0 counter 2 -> 1 -> 0 after
  ShouldTeleport) or Update5 82DB7128 (Processed2468 bit 26, origin not traced).
- Skeleton+604 = the Wipeout300 Fill's copy (82D3EFBC) of wipeoutState+569, which ShouldTeleport 82D3E980 sets when the
  automatic reset is armed (with the TeleportAutoResetFadeOutTime timer). A bail that is still flailing or sliding may
  return to the marker; once it has settled into its automatic respawn, or a reset has been committed, it may not.

`cTeleportManager::TeleportLocalPlayerToLastSessionMarker` 82864510 sends the same Flow message from the active game
module's marker.

The front end asks `Game.CanUseSessionMarker` and `Game.CanPlaceSessionMarker` (`GameCmdTranslator` 825A5710 /
825A5798; game-module vtable slots 6 / 5).

## The LB quick menu: `Sk8::HUD::PhonelistHUD` (RECOVERED)

Vtable 82341FA0.

**Visibility.** `PhysOutModule_Hud::UpdateHUDsAndObjectGrabbing` 82773788 keeps the "phonelist" HUD instance visible,
except:
- in physics state 104;
- while a grabbable object's sign-up HUD is up.

**Update** (`sub_82667F90`), state field +52: 2 = closed, 3 = open.
- While open, the game checks that `TopLeftShoulderHeld` (29) is still held and the menu is still allowed
  (`sub_82668BD8`). If so, it re-reads CanUse, CanPlace and a third game-module flag into +56..58, and sends
  JuiceToFE 50 when any of them changed. Otherwise it closes the menu.
- `sub_82667DD0` opens the menu when input 29 is held and the menu is allowed.

**Open** (`sub_82668A40`):
- reads the three flags;
- sets the HUD's group filter (HUDManager2 +796) to "phonelist": the rest of the HUD goes while the menu is open;
- sends JuiceToFE 1;
- sets the state to 3.

**Close** (`sub_82668998`): sends JuiceToFE 0, clears the filter (the HUD is back), sets the state to 2.

**Buttons while open** (`sub_826682B0`):

| Button value | Action |
|---|---|
| 8 | close |
| 64 | object dropper / photographer (`anywhere_photo`) |
| 256 | reset all objects (`ResetAllLocators`) |
| 0x8000 / 0x4000 | music next / previous |
| 4 | opens the menu when it is closed |

**The movie** (`hudphonelist`), `SetState(n)`:
- 0: `UpdateMinimizedMenu` (`mcQuickMenu` "hidden");
- 1: "maximized" + `UpdateMainMenu`;
- 2: "hidden";
- 4 / 5: the skate-park row visibility;
- 50: `UpdateMainMenu`.

Rows:

| Row | Glyph | Label | Condition |
|---|---|---|---|
| 0 | `DPad_Up_hud` | ID_PHONELIST_GOTO_MARKER | alpha 40 unless `Game.CanUseSessionMarker` |
| 1 | `DPad_Down_hud` | ID_PHONELIST_PLACE_MARKER | alpha 40 unless `Game.CanPlaceSessionMarker` |
| 2 | `B_hud` | ID_PHONELIST_PLACE_PHOTOGRAPHER / ID_PHONELIST_EDIT_PARK / ID_PHONELIST_OBJECTDROPPER | — |
| 3 | `Y_hud` | ID_PHONELIST_RESET_ALL_OBJECTS | — |
| 4 / 5 | D-pad left / right | ID_SESSIONMARKER_PREVTRACK / NEXTTRACK | only with `HUDComponents.GetPhoneListCanShowMusicOption` |

## Port (deck viewer)

- `tools/deck_viewer/session_marker.hpp` runs the place / use rules above every 60 Hz tick.
- `tools/deck_viewer/main.cpp` provides the inputs: the pad's LB and D-pad. On the keyboard, Q is LB; with Q held,
  Down places and Up returns.
- Placing stores what `SetSessionMarker` 8289B6D8 stores: the 82591E30 transform of the completed tick (off board, State75 =
  category 500, or with State59: the effective skeleton root 82BE3650; on board: the effective deck + 0.2 m, re-headed along
  the deck velocity above 0.5 m/s; the respawn observation computes both), `GetFootForwardWithFakie` 82592B68 and
  isOnBoard = !State75.
- A return follows TU3 (2026-10-31; research by a subagent, scratchpad `speed/marker_teleport_findings.md`, key points
  re-checked in the listing): `SkaterManager::OnCommand` 82597A70 case 5 runs `AdjustSpawnPosition` 82598428 (a ray from
  w + 0.75 m, 500 m down; a hit puts w at the hit + 0.15 m; constants 821814A0 / 820BD5C4 / 820994B4),
  `SpawnFootForwardStance` 82592C08 and `Actor::Teleport` 825926F8. The port feeds that into the wipeout respawn's reply
  (`respawn->reply`, `teleport_reply_pending`): the next input raises Processed1536 / 1600 / 2468 bit 1, CalcSuggestedState
  picks Teleporting 702 (82D8AFF0), 702 publishes State8 = 100 or 500, `TeleportPlayerNow` 82DB8998 places the flat deck
  + 0.1 m with the skater on it, sets the wipeout cooldown 0.4 s (82DB8DB4) and enters 100; off board, Processed2496 = 500
  -> Player1332 = 3 -> State77 (`PhysicsRequestsDismount` 82BA1680) -> the graph's dismount -> 500. TU3 trace (recomp
  TU3Trace, tu3-20261031-131529 row 4452): 702 x1 -> 100 x2 -> 500. The cooldown only runs down in the on-board ground /
  air checks, so it stays at 0.3667 s off board: the "spawn immunity" a backwards speed-glitch mount needs. Without the
  respawn owner the old HOST return (the T reset at the marked transform) runs.
- The teleport tick (RECOVERED 2026-11-04, report `teleport-tick-reset.md` in the side-session notes, IDA copy
  `sk83_tu3-tpreset.i64`): the animation graph runs before the physics stages (SimUpdate1 82859E70: UpdateAnimation1..3, then
  the stage runner 8275EB10), and `Update1_ProcessInput` 82DB4048 calls `TeleportPlayerNow` through sub_82DB88C8 (82DB42DC).
  TeleportPlayerNow runs Skateboard::TeleportReset 82C05F50 (all board part rates zeroed, 82C0D680), ResetSystems 82DB92D0,
  then `Skeleton::ProcessData` 82BD8918 on this tick's AnimOut, sets Skeleton+16508 and calls UpdateGroundSkateboard 82BDF7C0,
  whose GeneralUpdate 82BDCA38 takes the ResetSkeleton 82BE2798 branch (UpdateHookPositions 82BE1618 returns false while
  +16508 is set): the 24 parts at this tick's graph pose (Motion.Teleport) on the new board, rates and torque zeroed, then
  SkeletonState::Reset 82BEBBB0. ProcessInput then carries on and the rest of the tick runs in state 100. The port resets
  the skater in the teleport tick the same way (`reset_skater_to_animation`); before 2026-11-04 it waited for the next tick's
  graph pose and drew one tick of SkaterAssembly::reset's default (T-like) pose at the new spot. Still HOST: the port's
  teleport input returns before the physics (TU3 runs that tick's physics in state 100).
- The camera cut: TeleportPlayerNow raises this+1296 bit 29 (82DB8C3C) -> Processed2472 bit 10 in the same ProcessInput ->
  State+62 (Update5) -> Subject+657 (82DFD538), a one-tick pulse; the port's `camera_force_reset`. HOST presentation: frames
  between ticks interpolate the camera, so a reset now also sets the previous camera to the reset one (no sweep from the old
  spot to the new one).
- The static keeps the last tick's value on frames that run no tick (it used to drop to 0 on those frames, which
  flickered it at uncapped frame rates). Since 2026-11-09 it is TU3's noise pass ("The noise pass" above): renderer/shaders/blur.frag
  runs it in the FE blur's last pass (radius 0, no blur: render::ScreenBlur::noise), `PauseMenuHost::marker_noise` advances
  SetNoiseParameters' phases and scroll once per drawn frame.
- Scripted replays (`--script-input`) drive the marker from the script's LB / D-pad; `--marker-preset X,Y,Z,YAW` places an
  off-board mark at startup (HOST test placement for replays of recorded marker returns).
- `assets/phone_list.{hpp,cpp}` runs the original `hudphonelist` movie, loaded by `viewer/examples/pause_menu_host.hpp`.
  It opens while LB is held and closes when LB is released or the pause menu opens.
  - "Go To Marker" is enabled once a marker exists.
  - Object dropper, photographer, reset-all and music answer false (not ported).
- Dev check: `--marker-test A,B` places at tick A, holds LB + D-pad up from tick B for 2 s, and logs `MARKER tick N placed` /
  `MARKER tick N teleport`.

### Return while rolling (fixed 2026-12-09, branch push-creep)

Found and checked against the real game in the Community Edition (its branch push-creep, ce34be61); the same code was here.

**Symptom.** After a marker return made while the board was rolling, the first push came out up to 0.3 m/s faster than TU3's.
Example: a user's demo (Industrial, CE build 619025) pushed 5.21 m/s on the port against 4.89 in the real game with the same input.

**What the board did before the fix.**
- At rest it jittered with a 4-tick cycle: deck vx +0.01, +0.12, -0.01, -0.12 m/s; the skater COM moved +-0.25 m/s.
- In the push wind-up (`Push.PushStart`) it rolled at `min(speed before the return, 0.3)` m/s, either way along the board.
- Across the demo's 27 returns: 0.124 -> 0.123, 0.201 -> 0.201, 0.30x -> 0.303 m/s. A return from rest crept 0 and pushed 4.90.

**TU3 (RECOVERED).** The real game was run unattended through the recomp TU3Trace auto line: `marker` pokes the
`Sk8::SessionMarker` at +5376..5452. It returned from rest and from 6.6 m/s in the empty Back Lot, with the same input after
both. The two returns are the same tick for tick: the deck settles to 0.000, stays at 0.000 through PushStart and pushes
4.87..4.89.

**Cause.** The cause is the order of the reset and the Ground entry.
- The speed model (`UpdateSpeedModel` 82C04F68, `ground_riding.hpp` `speed_model`) keeps `target_speed`. Each update
  clamps it to `[speed - b, speed + b]` (b = `Friction_MaxSpeedChange`, smooth 0.3) and pushes the board toward it, along
  its motion.
- Ground Enter 82D37538 seeds the target from the deck velocity (`entry_target_speed`).
- TU3 resets the board first. `Skateboard::TeleportReset` 82C05F50 zeroes the rates, then the reset continuation's
  `SetPhysicsState` 100 runs (Rust reference `input_teleport.rs` `reset_player`, then `frame.rs` `enter_after_teleport`).
  So the seed is 0.
- The port's `teleport_player_state` entered Ground before `drop` / `drop_at` reset the board, so the seed was the
  pre-teleport speed. When the state was already 100, Enter did not run at all and the old target stayed.

**Fix.** `teleport_player_state` sets the target to 0, which is TU3's seed from the reset board.

HOST (not ported yet):
- **Checks:** a challenge's rules (8289BA10, 8289BAE0) count since 2026-12-25 (`CAREER_STORY.md` section 64). Open, from `SessionMarker::Update`
  8289B358 (RECOVERED): in the career no marker is set in a no-skate zone, nor unless the skater rides (category 100, not skitching) with two
  wheels down on ground flatter than 45 degrees, or stands or walks off the board (state 500); none is used while skitching or pushing off
  the board (502). The safe check is the full 828977A8 rule (not 702, no State69, not State59 with Skeleton+604) since 2026-11-04.
- **The marker a world starts with:** `PlayerUI::ResetPlayer` 8289A5E8 puts it where the player spawns; here only after a teleport.
- **Return:** the on-board mark uses the deck body as the stand-in for `GetEffectiveDeckTransform` 82592A00 (a PhysOut
  matrix; only its heading survives the ground snap and the flat placement); the use distance compares mark positions
  (TU3 reads PhysOutSkeleton+416, producer not found); no `cMsgUseMarker`, living-world `ClearPoint` or Flow streaming.
- **Static effect:** the noise texture (`f_noise_texture`) is not identified: per-texel hash noise (64 x 64, four channels,
  bilinear) stands in; rw::math::RandomImpl is an LCG; the fisheye / vignette constants of the mode are taken as identity; the
  phases advance per drawn frame (TU3: per rendered frame, so at uncapped frame rates the grain cross-fades faster).
- **Quick menu buttons:** the menu's own B / Y / D-pad left / right actions do nothing.
- **When the menu may open:** `sub_82668BD8`: `CAREER_STORY.md` section 64.

## Return latency (2026-12-13, pop parity)

MEASURED in a real-game recording (TU3Trace, a player's 13 returns to an off-board marker, University, Easy): every return
selects Teleporting 702 on the 14th tick after LB + D-pad up are both held (hold start T0 -> 702 on T0 + 14; then 100 x2 ->
500). The port selected it on T0 + 13, so everything after a return ran one tick early: the pick-up (Motion.Dismount
SpawnDismount) ended a tick early and an LT drop on the 10th tick after the return was taken, which TU3 ignores (4 of 4 in the
recording; 9 of 9 presses on the 11th..13th tick dropped in both). The motion graph's attribute list read from the recording
(the MotionGraph interface, Actor+1800: +0xA64 begin, +0xA68 end, 24-byte entries: five name words + the value) shows the
graph's states one tick after the port's: Teleport (empty) at the 702 tick + 1, riding + 2, the dismount + 3 .. + 10.
TU3's route (RECOVERED, research/TELEPORT_RESPAWN.md): UpdateSessionMarker posts Flow::StateMessage_TeleportToPosition ->
StateLoading::DoTeleport -> SendTeleportMsg (sim message 0x8FCDC5E2) -> SkaterManager::OnCommand 82597A70 case 5 ->
Actor::Teleport. INFERRED: the message hop is the extra tick (the hold's static and sound stay on the hold tick).
Port: `marker_step` stores the hold's tick and sets the reply on the marker step after the next physics tick (`send_marker_teleport`);
`--host-marker-teleport-now` keeps the old timing.

## Kept through Edit Skater (2026-12-19, Community Edition; ported 2026-12-22)

User: "going in and out of edit skater gets rid of your marker". HOST: Edit Skater's set is another map's run and the way back reloads
the map, so the marker (run state) was lost. `FreePlaySession::kept_marker` (main.cpp) holds the marker as a map's run ends (the map,
the mark, the return's stance and on-board); the next run of the same map sets it again the --marker-preset way (SessionMarker::tick
set, MarkerReturn). Play Mode and Call Skater reload the map too and keep it now. A scene's run (the set, the picker) leaves it;
another map's run replaces it.
