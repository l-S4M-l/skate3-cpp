# The skater photo on the Edit Skaters cards (TU3) and the port

Updated 2026-11-11 (branch `cas-skater-photo`). Target: Skate 3 Xbox 360 TU3. Labels: **R** RECOVERED (read in TU3 code or
data), **I** INFERRED (follows from recovered facts, or fitted to TU3's own saved output), **P** PROVISIONAL (port choice, not
recovered). Addresses are TU3 (`sk83_tu3.xex`, partial-symbol IDB copy `research/private/tu3/symbols/cas-photo/sk83_tu3-casphoto.i64`;
scripts `p1_strings.py` .. `p8_sp.py` and dumps `dec*/`, `asm*/` beside it). The base-XEX / TU3 identity and post-loader signature
warning (`PROJECT_MEMORY.md`) still applies: matching TU3 code paths here is candidate evidence, not Xbox hardware verification.

User reference: `research/private/cas_skater_photo/user_reference_2026-11-11.png` (137 x 265 screen crop of one card).

## 1. What the photo is

| Claim | Evidence | |
|---|---|---|
| The card portrait on Edit Skaters (FE state 63, `team_management.swf`) is the texture `FrontEndState_TeamManagement_Profile_%d.Texture`, one per active teammate, built on the screen's OnEnter (`82651900` -> `82640EB0`) from the saved TeamData slot of that teammate (`827CBCF0` on `teamdata + 284 + 104 * member`). No slot data, no texture. | dec2/82640EB0, 82651900 caller | R |
| The stored image is a **finished photo**: 128 x 256 A8R8G8B8 (format `0x18280086`, 1 mip, 131,072 bytes, big-endian ARGB words) in `Progression::TeamData` slot `2 * member + 1`. It already contains the patterned background, the dark frame, the lit skater and the board. Decoded from user saves (`scratchpad/portraits/sheet.png`: 10 portraits from two PS3 profiles). | save bytes; `SAVE_CAREER.md` "TeamData" | R |
| It is a snapshot saved with the profile, not a live render: the menu only reads the slot. The game re-shoots it when Edit Skater ends (below) and on the team flow `82651020`. | 82640EB0, 827CB700 | R |
| Slot `2 * member` is a second photo of the same request (`team_banner`, DXT1 128 x 256, 8 mips): the team card with name and logo strip used by the team-photo upload and the challenge team pages; slots 10 / 11 are the `teambrand_poster_tall / _wide`. Not shown on Edit Skaters. | 827CB3B8, SAVE_CAREER.md | R |
| The CAC record's 160 x 320 JPEG `thumbnail` (+8320) is a third photo, `cas_profile` (`0x5C628A8FA0C3FAEE`), requested next to the team photos. | 825372F8, 82651020, 827E23B0 mode 0 = JPEG q80 | R |

## 2. When it is taken

| Step | Address | |
|---|---|---|
| Edit Skater (StateCAC) finishing calls `825372F8` (from `825441C8`): `827CB3B8(teammanager, character, member = CAS +24084)` and a `cas_profile` request. | dec2/825372F8 | R |
| `827CB3B8`: for a valid character posts two `0x577F11D8` render messages to RenderMan's port: tag `0xFEEDDEE1`, byte `member`, flag 1, photo key `0xFEFE76B65E8F6197` (`team_profile`), mode 2 (raw); and the same with flag 0, key `0xAB0A7B6A454D6B99` (`team_banner`), mode 1 (DXT). An invalid character clears the member's slots. | dec/827CB3B8 | R |
| The member's record is `sub_827CB8E8(key, member)`: the photo record's `Name` + `"%s_%02u"` (`team_profile_00` .. `_04`) when that collection exists, else the base key. | dec2/827CB8E8 | R |
| Render thread: `SkaterPresentationPhoto` (methods `8278DDC8 .. 82790498`): `8278EE78` queues the request; `8278EF88` loads the record's background (`Hash_486F0AA534688275`) as `data\<path>.rx2` (`82790320`) and, once loaded, `8278F208` -> `8278E960` generates the photo (`PhotoEffects::GeneratePhoto 827E23B0`) and posts the completion. | dec3 | R |
| `cMsgSimSkaterPhotoComplete` -> TeamManager `827CB700` -> copy `827CBC80` into slot `2 * member + (0 DXT1 / 1 ARGB)`, record dirty: it is saved with the profile. | SAVE_CAREER.md, dec | R |

## 3. How it is made (`8278E960` -> `PhotoEffects::GeneratePhoto 827E23B0` -> `827E2020`)

The data is `db.big` (`data/db/skatercollections`): class `skater_photo` (records `default`, `team_profile`, `team_profile_00..04`,
`team_banner[_00..04]`, `cas_profile`, `import_skater_preview`, `teambrand_poster_*`) and class `photo_effects`
(`default`, `team_profile`, `team_banner`). Values below are `team_profile_00` (the player) with inheritance.

| Field (skater_photo) | Value | Read by | |
|---|---|---|---|
| `Hash_C4C58FBAC3110A0A` (layout +0) = **eye** | (-0.06, 2.1, 0.16); `_02` 2.05; `_04` x 0.02 | 8278F788 / 827E3838 (a2), 8278FB90 (`eyePosition`) | R |
| `Hash_4E6809A1F98D140E` (layout +16) = **look-at** | (-0.062, 2.8, 0.2); `_01` 2.7, `_02` (2.9->3.0, z 0.25), `_04` 2.6 | same (a3, `lookAt`) | R |
| `Hash_5E92BA7F92DED45A` up | (0, 1, 0) (default) | 8278F7F0 | R |
| `Hash_7D4D6707B0A9DBE0` FOV | 45 degrees (default) | 8278FB1C -> `SetPerspectiveMatrixRadians(fov * pi / 180)` | R |
| `Hash_DC0918318BABCF5A` / `Hash_0D5D86EE00191ACC` near / far | 0.01 / 200 | 8278FAA4..FAE0 | R |
| `Hash_A9D0E661C487506C` clear colour (layout +32, read as words 9, 10, 11, 8 = r, g, b, a) | (0.18431, 0.18590, 0.18590, 1) | 82790158 -> `XBox2GraphicsMan::Clear` | R |
| `Hash_486F0AA534688275` background | `fe/source/images/photo/team_profile_background_<member>` (fedynamic.big `data/fe/source/images/photo/*.rx2`) | 8278EF88 (load), 82790158 (draw) | R |
| `Hash_EF42F81B54671521` / `Hash_2A7DB174EAAAF951` width / height | 128 / 256 | 8278E960 (final layer) | R |
| `Hash_EE1F29B12374EE72` mips | 1 (`team_banner` 8) | 8278E960 -> GeneratePhoto a6 | R |
| `Hash_7E23D10785C43717` render location | `render_locations.cas_photo` (parent `cas`; `sun_position` (-5, 1.1, 0), `use_world_onto_object_shadow` off) | 8278FB90 | R |
| `Hash_EE2537852C08E316` (CAS entity) / `Hash_934501958A868D9C` (game skater) pose | `cac_body.single_pose_5` (`_00`), `single_pose_2` (`_01`), `_3` (`_02`), `_7` (`_03`), `_8` (`_04`): animation `CAS_Single_Pose_<n>` | 8278F528 | R |

| Step | What TU3 does | |
|---|---|---|
| Target | RenderMan +664 render target; every layer rect is authored in a 1280 x 720 frame and scaled by target / (1280, 720) (`0.00078125`, `0.0013888889` in 827E2020 and 827E35B8). | R |
| 1. Clear + background (source object `off_82310B90`, apply `82790158`) | clear to the record's colour, then draw the background texture (white tint) into the **crop rect** of the type-1 layer (827E35B8 computes it from the same `photo_effects` layers). | R |
| 2. Pose (`8278F528`) | CAS entity: `CASCharacterEntity::SetBodyState(pose)` then `Update(dt = 100000)`, i.e. the pose clip run to its end; a game skater: `82547030(pose)` + `82546C20(100000)`. | R (end frame I) |
| 3. Lighting (`8278FB90`) | swaps RenderMan's location attributes to `cas_photo`, gives `828012D0` the affine `Matrix44AffineFromLookAtUpEyePos(lookAt, up, eye)` (the light rig follows the photo camera), restores the previous location after. | R (what 828012D0 does with it: not traced) |
| 4. Camera (`8278F788`) | view = `inverse(W) x RotY(pi / 2) x LookAtRH(eye, lookAt, up)` (row vectors; `W` = the entity's vt+40 = `PresentationEntity +0x160`, the matrix `SetLocalToWorldMatrix 827A68B0` stores). Projection `SetPerspectiveMatrixRadians(45 deg)`: vertical half extent `radians * 2 / pi` = 0.5 (not tan), horizontal x 16/9 (as the CAS camera, `CREATE_A_CHARACTER_POSES_AND_FINGER_ANIMATION.md` 4). | R (matrix order and RotY decoded from the VMX128 listing; IDA prints VA operands of vperm128 / vsldoi128 / vmulfp128 32 too high, e.g. v92 = v60) |
| 5. Draw (`82790000`) | LOD 0, the entity's draw list only (no world), straight into the photo target: **no post effects** (no bloom, scene multiplier or colour cube). | R |
| 6. Layers (`827E2020`) | `photo_effects.team_profile`: layer type 1 rect (460, 0, 360, 720) = the crop (`827E2E30`); a type-0 layer (460, 20, 100, 100) is skipped (types 1..8 only); the appended type-8 layer sets the output size 128 x 256. | R |
| 7. Extract (`827E2C48`) | the crop's rows read from the 32-bit target (`TextureHelper::Extract`), then `ApplyResizeFilter_Bilinear` (`cImageOperateMan::ResizeJPEG 8280EB18`) to 128 x 256. Mode 2 keeps A8R8G8B8. | R |

### The camera frame W (I)

`CASCharacterEntity::UpdateTransform 825325D8` builds a Rodrigues turn about the `cac_body` axis (0, 1, 0) at the body position
(-1, 0, -7.05) and passes it to the presentation's SetLocalToWorldMatrix: a Y-up frame at the feet. With that W the authored eye
would sit 2.1 m above the feet looking straight up, which TU3's saved photos rule out. The frame that reproduces TU3's photos is
the rig's root **HIPS** bone (a parentless bone of the `cac_edit` hierarchy, 0.92 m up, local X up, local Y forward): eye 2.1 m in
front, 0.16 m below the hips, the view along (eye - lookAt) towards the skater with a 3.3 degree upward tilt, centre line at hip
height, visible height 2 x 0.5 x 2.1 = 2.1 m (a 1.8 m skater fills ~86 % of the 256 rows; the saved photos measure ~88 %).
The direction of view (towards the skater, away from the look-at point) and the screen-up sign come from the saved photos, not
from a traced projection convention. **I**.

## 4. Port

| Piece | Port | |
|---|---|---|
| Data | `assets/skater_photo.{hpp,cpp}` reads the `skater_photo` / `photo_effects` / `cac_body` records from the retail `db.big` at run time (inheritance through the parents, the `%s_%02u` member child). | R data |
| Background | read at run time from the retail `fedynamic.big` (`data/fe/source/images/photo/team_profile_background_<n>.rx2`), drawn into the crop rect behind the skater (renderer: FrameParams::backdrop, drawn first in the scene pass). | R |
| Pose | `CAS_SINGLE_POSE_<n>` decoded at run time from the retail `data/anim/cac_edit_male.abin` / `cac_edit_female.abin` (the port's C++ ABIN reader), last frame. | R clip, I end frame |
| Camera | section 3 with W = the posed HIPS bone; FOV through the CAS lens conversion `2 atan(fov / 90)`. | R + I |
| Lighting | the CAS set's character lighting (`render_locations.cas`, which `cas_photo` inherits). `cas_photo`'s own sun (-5, 1.1, 0) and the camera-relative light rig of `828012D0` are **not** applied. | P |
| Post | none, as TU3 (portrait frame with bloom / native output off: the raw scene target). Shadows off in the portrait frame. | R / P (shadows) |
| Crop / resize | crop rect scaled from 1280 x 720 to the capture size, bilinear resize to 128 x 256. | R (filter details of ApplyResizeFilter_Bilinear not traced: P) |
| When | when Edit Skater finishes (still in the set, with the finished skater), as 825372F8, for the player and for a teammate (2026-12-24: member = the CAC slot). A preset taken in Edit Skaters > Import Skater goes through the set for its picture as well, without a frame of it on screen (HOST: TU3 82653460 asks its photo service from the list); so does the default skater of a new career before "Start your team!" (82650BA0). | R / P |
| Target | **off screen** (since branch `cas-photo-offscreen`, 2026-11-11): `VulkanRenderer::draw_offscreen` draws the photo frame into the renderer's own colour + depth (+ the scene's MSAA) images at the internal image's size (the size the photo was captured at before), reads it back and releases them; the swapchain is not acquired, drawn or presented. The frames whose camera / pose are the photo's (the 4-frame pose hold, the photo frame, the frame that saves it) present nothing (`DebugViewer::set_presentation_held`), so the window keeps the last Edit Skater frame until the set is left. Before, the photo frame and those frames were presented (the flash the playtest of 654014 reported). | R (TU3 draws into RenderMan +664 and reads it back, 827E2738 / 827E2C48; that it never reaches the screen: I) |
| Storage | written to the profile's `TeamData` slot 2 x member + 1 (128 x 256 A8R8G8B8, 1 mip) and saved; every scene load puts the five members' saved slots on their cards, as 82640EB0. A preset put over a skater empties both slots; the set takes its photos right after (CAREER_STORY.md 48). | R |
| Team card | since 2026-12-28 the second photo of 827CB3B8, `team_banner_0<member>`: the same steps once more with its own pose, camera and background (`team_banner_background_0`), then the `photo_effects.team_banner` layers over the 1280 x 720 frame (frame, logo, the member's name), crop (520, 0, 240, 720), 128 x 256, DXT1 with 8 mips (`pack_saved_dxt1`) into slot 2 x member. The layers were compared with the cards of real saves: name and frame stand at the same pixels. Shown on the city's walls (CAREER_STORY.md 75). `SKATE3_PHOTO_DUMP` writes it as `<stem>.card.png`. | R / P (the encoder) |

### Checks (2026-11-11)

- `skater_photo_tests` (ctest): the five `team_profile_0N` records from the retail db.big (child names, size, lens, look-at, clear
  colour, background, pose, render location `cas_photo`, crop) and each background read from fedynamic.big (all 128 x 256 DXT5);
  crop rounding, the bilinear extract, the TeamData slot round trip and the camera math.
- The pose: `CAS_SINGLE_POSE_5` has 10 identical frames (looping flag set), so the end-of-clip choice does not matter (R). The run-time
  C++ decode (`PartCoverage::leading`, added to the ABIN reader for these banks) matches `tools/cas/bake_cas_clip.py`'s bake of the
  same clip within 4e-7 (translation and rotation, 66 bones).
- Hidden run (`--menu-open 1 --menu-screen MyCareerTeam --menu-input "150:select|200:back,260:select|"`, scratch run folder and
  profile copy): Finish logs `CAS_PHOTO team_profile_00 ...`, captures 1600 x 900, crops (460, 0, 360, 720) of the 1280 x 720 frame,
  saves TeamData slot 1; the next scene logs `CAS_PHOTO shown from the profile's TeamData slot 1`; 0 validation messages.
  Comparison sheet: `research/private/cas_skater_photo/compare_2026-11-11.png` (user reference, two TU3 saves' member-0 photos,
  the port's photo, the port's card).
- The user's reference card (blue background, board lying at the feet) is TU3's **teammate 1** photo (`team_profile_01`:
  `team_profile_background_1`, `CAS_Single_Pose_2`); the port's player card is teammate 0 (`team_profile_00`: background_0, teal,
  `CAS_Single_Pose_5`, board held upright), the same as member 0 in both user saves decoded. (I: the reference's slot.)

### Off-screen photo checks (branch `cas-photo-offscreen`, 2026-11-11)

- TU3: `827E2738` (`PhotoEffects::AllocateTargetImageData`) takes the texture at RenderMan (`dword_83083C5C`) + 664 and its width / height;
  `827E2C48` extracts the crop from it (`TextureHelper::Extract`). The photo is a render-target texture read back on the render thread
  (`8278E960`), not a frame of the screen (R); that retail never shows it is INFERRED from that and the user's retail observation.
- Hidden, muted runs from a scratch run folder (private\cas and the profile copied), same arguments as the checks above plus `--game-data`
  (the retail big folder), `--frames 400 --screenshot`: baseline = playtest 654014's exe (build-main 9715d3b), fix = this branch.
  The baseline presents 265 frames in the Edit Skater set, the fix 260: the 5 frames from Finish to leaving the set (pose hold x3, the
  photo frame, the save frame) are no longer presented (log `PRESENT_DUMP held` x4 + `photo drawn off screen after presented frame 260`).
- `SKATE3_PRESENT_DUMP=<folder>,150` (HOST diagnostic, debug_viewer.cpp) kept every presented frame of every scene's viewer (806 frames:
  the CAS set's last 150, the loading screen's 97 from its first, the arrival's last 150). Against the off-screen photo frame: the closest
  presented frame differs by a mean of 25.9 / 255 per channel with 0.0 % of pixels within 2; the photo's clear colour covers 71.9 % of
  the photo frame and at most 1.7 % of any presented frame. The last presented CAS frame is the "Are you finished" dialog (frames
  255..260 differ by <= 0.04 mean), the next presented frame is the loading screen.
- The off-screen photo frame equals the baseline's presented photo frame exactly (1600 x 900, max difference 0); the saved photo
  (`SKATE3_PHOTO_DUMP` .png) and the profile's TeamData slot 1 (131,072 A8R8G8B8 bytes at byte 570139 of SKATER.P in both runs) are
  byte-identical to the baseline's. The arrival scene logs `CAS_PHOTO shown from the profile's TeamData slot 1` and the card shows it.
  Validation 0 in every scene, also with `--validation` (VK_LAYER_KHRONOS_validation) and the test launcher's arguments (no
  `--game-data`), whose photo is byte-identical. ctest 168/168. Sheet: `research/private/cas_skater_photo/offscreen_2026-11-11.png`.

## 5. Not done / open

- `828012D0`'s light rig and `cas_photo`'s sun; the `cas_profile` JPEG thumbnail; the game-skater path of `8278F528` (a photo taken outside Edit Skater:
  HOST, the set takes them all). A preset skater of a save written before 2026-12-28 has no photo until it is edited or imported in Edit Skaters.
## 6. CAS item thumbnails from fedynamic.big (done 2026-11-11, same branch)

`PauseMenuHost` streams the `fe\cas\...` part thumbnails (GetThumbnailFileName) into its pooled UI slots straight from the retail
`big/fedynamic.big` (`data/fe/cas/<name>.rx2`; the archive is `--game-data`'s big folder, else next to the createacharacter.big the
CAS reads), then from the DLC packs' `data/fe/cas` for parts the base game lacks, as before. The size probe
(`general/remove.rx2`) goes through the same reader; the decode and the slot pooling are unchanged. The pre-extracted
`private/menu/cas/thumbs/**.rx2` (`tools/cas/cas_export.py`) is no longer read. (The sponsor logos still come from the prepared
`work/retail-ui/source/images/sponsor_logos`.)
