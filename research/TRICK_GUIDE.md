# Learn > Trick Guide: the demonstration (TU3 FE state 14 + the "ViewScene")

Branch `trick-guide` (2026-11-11). Bug from the playtest of build 654014: "trick guide is completely wrong": the port showed
only the menu; retail plays each trick on a skater on its own stage. Labels: **R** recovered (read in TU3 code / data), **I**
inferred, **P** provisional, **H** HOST (port-only). IDB copy `research/private/tu3/symbols/sk83_tu3-trickguide.i64`; dumps in
`research/private/tu3/symbols/trickguide/` (r1..r7 decompiles, d1..d4 data, c1 call args, a1/a2 asm); scripts `tg_dump.py`,
`tg_imm.py`, `tg_data.py`, `tg_callargs.py`, `tg_asm.py` beside it.

## 1. FE state (R)

| Address | What |
|---|---|
| `82618A40` FrontEndState_TrickGuide OnEnter (vtable slot, no symbol) | the demo flag (+340) = `sub_82743FC0() == 0`; selected / last anim `trickguide_fs_noseblunt_01`, camera track **1**, send delay 60; loads the loose-world model `data\content/world/models/DIST_TrickGuide_Textures.rx2` + `DIST_TrickGuide.rx2` once (`cLooseWorldAssetLoader`, miscload.big); RenderMan `m_characterprobe` := collection of class 0xACA07C1F37518686 |
| `82619A20` OnUpdate_CC | state 0: `NISManager::EnableTrickGuide(true, inFE = FEState != IN_GAME)` -> 6; then once the scene instance exists `SetTrickGuideAnim(selected)` -> 5; 10 ticks -> loading tag off -> 2; state 2: `delay -= dT` (ms, 16 per FE tick); when <= 0 and the selected **name** differs from the last sent: `SetTrickGuideAnim(name, track)`, last := selected, delay := 60 |
| `82619D38` SetNewTrickName(level, index) | from `scoring_trick` (a trick) or `scoring_tricksubcategory` (a sub-category without tricks): the 4 input slots (`8420231` = TrickButtonInputs), the clip name **Hash_3B71EA27D53D7C4F** (Text, e.g. `trickguide_kickflip_01`), the camera **Hash_3D3A79F16DCB54BB** (`ClassRefSpec_trickbook_camera_tracks`, 16 bytes {key, 0}) -> `trickbook_camera_tracks` Int16 **Hash_FB37E863C5C1700D**; then SetScreenState 11 |
| `82618EF0` FadeComplete | `PopState`: back to the pause menu (the crossbar) |
| `8285F598` NISManager::EnableTrickGuide(bool, bool) | message 0xF00F5033 `cMsgSetSceneCharacterViewMode` |
| `8285F628` NISManager::SetTrickGuideAnim(const char*, int) | message 0x58B0BD5C `cMsgSetSceneCharacterViewAnim` |

The menu (categories, sub-categories, tricks, gestures, buttons) was already ported (research/PAUSE_SUBMENUS.md); it now reads
db.big at run time (`TrickGuideScreen::load_db`, export_menu_data.py's queries; trickguide.txt is the H fallback). Item names: see 5.

Camera tracks in the data (db.big): 0 trickguide_default (136 collections, e.g. flip tricks, revert), 1 fe_front (grinds,
the OnEnter default), 3 trickguide_airs (grabs, flips in the air), 18 jump, 19 ambient (Terminology / concepts, clip
`trickguide_bindpose`), 20 high (drop-ins); 2, 4..17 are the loading screens' tracks (`loading_screen_*`), -1 no camera.

## 2. The scene (R)

| Address | What |
|---|---|
| `82821810` SceneManagerImpl::AddEventHandlers | 0xF00F5033 -> `82823078` (enable: `StartSceneCharacterViewMode(inFE)`, disable: +340 := 1, the view mode stops); 0x58B0BD5C -> `ReceiveSetSceneCharacterViewAnim 82823098` |
| `82820BF0` StartSceneCharacterViewMode | inits the scene character manager and the anim pool; loads the scene **"ViewScene"** (`ConvertStringToSceneHash`: h = 0xFFFFFFFF, h = h * 33 + c per byte -> **0x7F298808**, R by data match) |
| `82821740` RequestSceneCharacterViewAnim | stores the camera track, requests the clip from the AnimPoolLoader |
| `82826488` AnimPoolLoader::MakeAnimDBName | `"scene/trickguide/" + name + "1.abin"`: scene.big `data/scene/trickguide/trickguide_<x>_011.abin` (312 files: RD codec, 60 fps, hierarchy SK83_TPOSE 131 bones, one clip TRICKGUIDE_<X>_01, pose SK83_TPOSE) |
| `82820E98` UpdateSceneCharacterViewMode | plays the scene at **pos (0, 0, 0), dir (0, 0, -1), up (0, 1, 0)**; on a new viewing clip: stop, the instance's camera track := the stored one, `ICEManager::ChooseCameraPlaybackTrack`, the camera take's **Length := the clip's length** |
| `828F4B60` ICEManager::ChooseCameraPlaybackTrack, `828F49D0` SetPlaybackCamera | the scene's camera group (context, scene hash) -> take number = track (TakeList, else AssemblyList) |

## 3. The camera: ICE takes (R)

`828F51E8` ICEManager::LoadCameraSet, `828EDD80` ICETakeData::PlatEndianSwap, `828EECC8` ICETake::SetDataPointers,
`82903840` ICE::RegisterElements (148 elements), `82C8E860` ICEElementDesc::Init / `82C8EA70` GetValue / `82C8E950` GetRawInt:

- scene.big `data/scene/ice_000.bin`, little endian: `u32 0x80000000, u32 size`, context sets `{u32 key, u32 size, groups}`,
  group `{u32, u32 size, u32 scene hash, u32 takes, ICETakeData...}`. ViewScene = context 0x80000012, **21 takes** (tracks 0..20).
- ICETakeData: header 0xA8 (Next, Prev, Group, f32 Length, Allocated, **37** x {u16 nIntervals, u16 nKeys}), u16 key indices
  (max(nI - 2, 0) per channel), u16 interval ends (max(nI - 1, 0), 2-aligned), then each element's block 4-aligned in element
  order, `((bits * count + 31) >> 3) & ~3` bytes, count = nKeys (key element) or nIntervals (interval element). Data type 4: LE f32;
  3: quantised (default / min / max, slots per Init); 1 / 2: unsigned; 0: signed. Bits MSB first. A take with channel 35 intervals
  is an assembly take.
- Channel 0 camera: EYE_X/Y/Z, LOOK_X/Y/Z (f32), DUTCH (10 bits, +-0.25), TANGENT_EYE / LOOK (6 bits, 0..8), LENS_LENGTH (9 bits,
  10..500, default 24); per interval CUBIC_EYE / LOOK, SPACE_EYE / LOOK (3 bits), AVATAR_EYE / LOOK / ORBIT (5 bits), AVOID_*,
  PLAYER_SPACE_*. Every ViewScene key has tangent 1 and every interval cubic. Evaluation `828F0BB0` / `828F0990` GetSlope =
  ICELITE's (Hermite, non-uniform Catmull-Rom across shared keys): the port reuses `replay::Channel`. What the takes of the story's scenes have
  beyond this (a second lens, the near plane, a hand shake, edits, colours): CAREER_STORY.md 20.
- `828F36B0` ICECameraMover::TransformToWorld: space 0 the avatar's frame, **1 world**, **2 the avatar's position + offset**
  (no rotation), 3 the scene frame. Avatars (`82673560` GetAvatarPosition, `82672EF8` GetAvatarOrientation, names `83043F3C`):
  value v > 0 -> index v - 1: 0 CenterOfBoard, 1 ReplayCamera, 2 ReplayLookat, 3 PlayerHips, **4 TrickbookPlayerAtZeroY** (scene
  entity 0's position with skate y := 0), 5 PhotoChallengeOffset, >= 6 Entity(i - 6); v = 0 the camera anchor. ICE axes = skate
  (z, x, y). Lens -> FOV: I the ICELITE formula 2 atan(15.960001 / lens) (`82684C68`).
- Tracks used by the guide: 0 (space 2, avatar 5, 58.5 mm, TIME_SCALE 75 %), 1 (space 2, 24 mm, 75 %), 3 (eye world, look on
  Entity0, 109.4 mm, 75 %), 18 (space 2, 47 mm, 6 keys), 19 (world, static, 31.7 mm), 20 (space 2, 62.4 mm).
- **TIME_SCALE** (element 25, channel 5): `828F1B38` ICECameraMover::UpdateFrameBegin: mSimTime = clamp(v * 0.01, 0.01, 1),
  camera vtable +8 (`82674BA0`) -> the ScenePlayer's vfunc +0xB8(f1). I: the scene's time multiplier (clip and camera run at
  75 % on tracks 0, 1, 3).
- **Loop**: FREEZE_CMD (element 143, channel 34) token table `83025C20` = None, Timeout, Permanent, Owned, PhotoShot,
  PhotoShot_FixedFrame (4 and 5: CAREER_STORY.md 52), Killable, Jump, LoadScreenAnimChange, **TrickGuideLoop (9)**. `8267F168` ICEUserChannelFreeze::FireEvent
  case 9: the active scene's SetTime(0) (+ `8267F860`, a post-fx reset). Fired entering the interval: at param 65098 / 65535 of
  the take (tracks 0, 1, 3) or 65031 / 65535 (18, 20); track 19 has none.

## 4. The skater (R data, I composition)

The clips' TRAJECTORY (bone 0) carries the skater's root motion at hip height with the hips' turn; HIPS is a second root whose
samples cancel its bind (identity under TRAJECTORY); SKATEBOARD_ROOT (25) hangs off HIPS. **I**: the scene character's roots ride
on the trajectory (`update_cas_pose`: each root bone := TRAJECTORY x its local). Placed at the identity scene frame, every clip
lands on the stage's own pieces (the FS noseblunt's nose on the ledge, the BS grab on the quarter pipe, the board on the floor at
y 0.08): evidence that TU3's scene frame is the identity and DIST_TrickGuide sits at its authored place (**I** from data).
The skater is the player's character (I: TU3's SceneCharacterManager builds the player; not traced).

## 5. The stage

DIST_TrickGuide (miscload.big): 7 materials (one `sky.default` dome, `environment.default`, `environmentsimple.default`), 1122
triangles, bounds +-1719 m, y -66..1029: an enclosed stage (concrete ditch with yellow stripes, ledges, rails, a quarter pipe,
walls, a sky dome). Render location `trick_guide` (6568F34643066684; sun (0, 0.8, 0.1), fog_trickguide, no world-onto-object
shadow) R.

The sky (fixed 2026-11-12, the user: "also no skybox??"): the dome is mesh `skybox1` with material `sky.default` (diffuse
`sky_gradient_university` 2048 x 256, specular `sun_gradient`, detail `default_gray`): University's own sky dome (230 vertices, the
same uvs as `world/models/DIST_skybox`) scaled to 0.29 (+-1719 m, y -66..1029 against +-5944 m, y -228..3568) R (data). TU3 draws
it as part of the loose-world model: a `LooseWorldPresEntity` (Update 82791CC0 only sets the technique) at its authored place, unlike
the world's `SkyPresEntity` (82792900) which sits at the camera with y = the location's sky field 0x2E9AAECD1C29F81F (165)
(research/SHADOWS.md 10.1) R. The port had drawn it as ordinary world geometry, clipped by the far plane (a white sky), and the
native world path rejected the material (an unused `detail` binding without detailNormalUVScale). Now: the dome's material is
family 40 (the sky path: far plane, never culled, no fog), its vertices keep position and uv only (as load_world_sky), it is no
collision, its anchor is 0 (the authored height), and the sky program takes it without the detail check (sky_defaultPS samples
i_diffuse / i_specular: I, the world sky's material binds just those). H: map.vert centres every sky on the camera's x / z, so the
dome follows the camera instead of staying centred on the origin (< 4 % parallax at 1.7 km inside the stage).

Names (fixed 2026-11-12, the user: "using code names instead of language files"): GetString 0x826191B0 / GetStringByIndex
0x82619100 return the collections' Text unchanged; grinds carry keys such as `GRIND_BS_50_50` (flip tricks `ID_TRICK_FLIP_KICKFLIP`).
Both are keys of the retail english table (`GRIND_BS_50_50` -> "BS 50-50", hash h * 33 + c) R, so TU3's FE localizes keys without
the ID_ prefix too (I). The port's FE text rule localizes only ID_ keys (apt_script.cpp / apt_renderer.cpp); TrickGuideScreen
resolves the others itself and hands the movie literal text ('#'). The global rule is unchanged (other screens untouched).

## 6. Port

| Piece | Where |
|---|---|
| stage, camera tracks, ICE decode / evaluation | `assets/trick_guide.{hpp,cpp}` (retail-direct; `skate3_trick_guide_tests`) |
| menu, clips, cameras from db.big; the demo request (60 ms send, names compared) | `assets/pause_submenus.{hpp,cpp}` TrickGuideScreen |
| travel to the stage and back, the pose, the camera, TIME_SCALE, TrickGuideLoop | `tools/deck_viewer/main.cpp` (TrickGuideState, `--trick-guide-scene`), `viewer/examples/pause_menu_host.hpp` |
| stage as a map (stem `TrickGuide`), trick_guide lighting | `viewer/src/debug_viewer.cpp`, `viewer/src/retail_world.cpp` (sky anchor fallback) |
| clips with their trajectory | `tools/deck_viewer/cas_bank.hpp` (`clip(..., trajectory)`) |

Checked (hidden, muted, scratch save; `research/private/trick_guide/`): stage entered from University with `--menu-screen
TrickGuide` and through the crossbar (Learn > Trick Guide); fs_noseblunt on track 1 at entry; Flip Tricks > Ollie / Kickflip /
Heelflip on track 0; Grab Tricks > BS Grab on track 3; back out of the top level returns to University at the saved spot with
the crossbar on Career > Learn, blurred (`FREEPLAY_RESTORE ... picker-return`). Validation 0 in every run.

## 7. Not done / differences

- **H travel**: TU3 keeps the world loaded and draws the stage over it (the loose world + the scene); the port travels to the
  stage (a load each way, like Edit Skater's set). The pause stack around it matches (the crossbar on return).
- I TIME_SCALE as the scene's multiplier; I lens -> FOV; I the trajectory composition; I identity scene frame.
- Not ported: the loading tag while the clip loads (TU3 shows it for the first 10 ticks), the character probe collection
  (0xACA07C1F37518686) for the skater's lighting (the port lights it with the trick_guide location), `sub_8267F860`'s post-fx reset,
  DUTCH (roll: <= 2 degrees on the guide's tracks), the camera mover's lag / no-roll (only space 0 uses them: no guide track does),
  shake, depth of field. `sub_82743FC0` (the demo flag) not traced: the demo always runs.
- Terminology / concept entries play `trickguide_bindpose` (only TRAJECTORY + HIPS animated: the skater standing at the
  origin) on the static ambient track 19 (a wide shot down the stage from (-37.9, 1.76, -4.5)), as the data says.
- Evidence screenshots: `research/private/trick_guide/*.png` (stage entry, Flip Tricks track 0, travel, Grab Tricks track 3,
  Terminology track 19, the crossbar on return).
- No retail footage of the trick guide was available to compare framing or timing.
