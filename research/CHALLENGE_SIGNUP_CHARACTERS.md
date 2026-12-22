# Challenge sign-up characters: the NPCs standing at mission entrances (2026-11-10)

Status labels: RECOVERED (read from the user's retail data / TU3), INFERRED, PROVISIONAL. Built from the user's own db.big, miscload.big
and TU3 image; no retail bytes committed. No game run for the audit.

## 1. Data (RECOVERED)

* `challenge_global_data` field `555C505A36C3353A` = `Sk8::Challenge::tGlobalSpawnCharacterInfo` (40-byte records: LivingWorldEntity,
  Location, OnStartType, AlternateLocation), exported by `tools/mission_data/export_character_spawns.py` into
  `private/mission-data/character-spawns.json`: **90 records, 23 entities**; 76 have a unique locator matrix; 14 do not (hub records such as
  `contests`, `photos`, `vert`, `street` and a few photo / FTL second characters).
* OnStartType: 0 Remove (61), 1 Keep (2), 2 AlternateLocation (27). The AlternateLocation locator is empty in every record.
* Each entity's `livingworld_entity_animation` (skatercollections): `marquee_board` 51 (stands holding the board), `marquee_photographer` 23
  (attiba_jefferson, michael_burnette), `marquee_horn` 14 (seb, the street contest host), `marquee` 2 (giovanni_reda).
* Idles (`IdleBasicCyc` remap, `private/living-world/animation/remaps.json`): marquee `IP_WNDR_STND_IDLE1..6_0_CYC`; marquee_board
  `IP_WNDR_STNDWBOARD_IDLE1..3_0_CYC`; marquee_horn `IP_WNDR_STNDWHORN_IDLE1..2_0_CYC`; marquee_photographer `PHOT_STAND_IDLE_N_0_CYC`. All are
  in `PedestrianSkeletonPres.abin` (`skate3_clip_bank_list private/stock/data/anim/PedestrianSkeletonPres.abin IP_ PHOT_`: 55 clips, incl.
  the `IP_HRL_*` / `PHOT_HRL_*` turn clips and `PHOT_SHOOT_*`).
* Behaviour graphs (`private/stock/data/state/livingworldentities/marquee/`): `marquee.xml` AI.Marquee = DisableNavigation +
  LockToCurrentPosition; Colliding (bumped); `TrackingSkater` when `IsFacingSkater FOVAngle 1.4 Distance 6.0` -> `ProTrackSkater RecTimer 16`;
  else `HoldAtSpawn` -> `ProWaitingForSkater`. `motiongraph_marquee.xml`: Motion.Default.Idle plays `IdleBasicCyc` (blend 0.1), plus the
  standing collision states (`CollisionBack/Fwd/Left/RightStanding`, speech `PedestrianCollisionStanding`). `Photographer.xml` adds
  PictureTaking (`IsPhotographerTakingPictures`, `PhotographSkater`, speech `PictureTaking`) and CheckOutPictures; its motion graph plays
  `PHOT_SHOOT_FROMSTAND_*` / `PHOTO_SHOOT_BLEND` / review.

## 2. When they appear (RECOVERED, TU3 cChallengeCharacterManager)

* `ReevaluateActivityPrereqs 82553DD0`: `ActivityUtils::EvaluateActivitiesForPrereqs`; activities whose prerequisites are met get their
  entries (`AddActivityEntries 825543E0`), the others' entries are released. So a character stands there while its challenge is available.
* `GenerateLivingWorldSpawnActivityBBox 82554698`: the spawn box is the locator +- r on every axis, r = max of the pedestrian census cull
  distances (`livingworld_census_ranges` "pedestrians": 70 walking, 90 fast) = **90 m**, + 10 m (constant 821963E4) when the model's
  `eLivingWorldModelCategory` is 1.
* `IsAllowedToSpawnWithCurrentChallengeState 82556A68`: while the character's own challenge is the running one, an OnStart 0 character is
  not allowed (it is removed; the challenge spawns its own AI, e.g. the FTL leader); OnStart 1 / 2 are.
* `RunMainActivity 82556B38`: at the challenge start, OnStart 1 (Keep) characters get a flag (bit 0x40 set, 0x20 cleared at actor+3276) and stay.
* Also present, not traced: `ResetAlternateLocationCharacters 82556848`, `ForceCullChallengeSpawnedLivingWorld 825563A0`,
  `SpotTestCharactersAgainstLocalPlayer 82554AA8`.

## 3. Port (implemented 2026-11-10, unverified in the game)

* `python -B tools/mission_data/export_signup_characters.py` -> `private/missions/signup-characters.tsv` (challenge, index, entity,
  on_start_type, anim_set, model_category, district, locator, 16 matrix values, livingworld_models name). 76 rows (University 22,
  Industrial 26, DownTown 22, MMCP 3, BlackBox 2, SkateSchool 1).
* `tools/deck_viewer/main.cpp`: after the living world is built, the current district's rows are added
  (`lw::System::add_signup_character`); the model is `private/npcs/{leaders,pros_f,pros}/<entity or model name>.s3skater` (`drehobl` ->
  `dan_drehobl`). Missing: `lizard_king`, `skate_ambassador_marquee` (logged `SIGNUP_CHARACTERS ... without a converted model`).
* `living_world_system.hpp` `update_signups`: shown while `MissionHost::challenge_available(id)` (career prerequisites; never in Free Play)
  and the player is inside the +-90 m box; hidden while their own challenge runs unless OnStart 1; plays a random variant of the set's
  idle cycle from the pedestrian bank, locked to the locator; fades in over 1 s. Posed through the pedestrian bank on the pro's skinned
  model (`Binding` by joint name: the 25 shared body bones; the pedestrian rig's finger / twist / face / prop bones are not in the pro model).
* The living world runs when `--living-world` is given or a mission leader model is present (career sessions with a mission bundle).

## 4. Not done (PROVISIONAL / gaps)

* `ProTrackSkater` (turn toward the skater within 6 m and 1.4 rad, `IP_HRL_*` / `PHOT_HRL_*` clips) and `ProWaitingForSkater`.
* Held camera DONE 2026-11-20: a `_prop` recipe's Accessory is skinned to the skater rig's root joints Left_Prop / Right_Prop; the sign-up
  binding maps them to LEFTHANDPROP / RIGHTHANDPROP (INFERRED pairing) and poses them by the bone's LOCAL transform as a model-space
  placement (PHOT_STAND_IDLE RIGHTHANDPROP local t (-0.04, 1.06, 0.24) = in the hands; through the bank's hand parent it sat 1 m out).
* Photographer shooting DONE 2026-12-22 (section 9; reviewing is never reached in TU3); held props (board for marquee_board, horn: hand-prop bones `LEFTHANDPROP` / `RIGHTHANDPROP`,
  `ip_with_skateboard` post-adjust).
* Collision reactions DONE 2026-12-22 (section 9); speech; the +10 m box for model category 1 (the category lookup through the model's inherited fields is not
  resolved: every row exports 0).
* OnStart 2 characters simply leave while their challenge runs (the alternate locator is empty); OnStart 1 keep standing.
* The 14 records without a unique locator.

## 5. Playtest 1 (2026-11-10): "animation looks good" but the body is distorted; face features float

Reda at the PCU Tour entrance: idle animation right; shoulders / upper arms pinched, wrists pinched, hands off, face features staying in
place while the head moves. Cause: `Binding::make` bound every model joint whose name exists in the pedestrian bank, so the pro bundle's
twist, finger and face joints (skinned against the skater rig) followed the pedestrian rig's twist / finger / face bones. The 25 shared body
bones themselves match (`skate3_clip_bank_list <bank> --pose`: same bone lengths, rest rotations within 0-4 deg except RightShoulder 11 deg,
LeftHand 10 deg). Fix: `Binding::make(..., attach_unbound_face_to_head = true, only = 25 shared body bones)`: only the shared body bones follow
the pedestrian clips, the other joints ride their bound ancestor, the face joints ride the head (the follow leader's validated rule).
Not yet re-tested. Remaining small mismatch: the 10-11 deg rest differences of RightShoulder / LeftHand (a rest-delta retarget would remove it).

## 6. Playtest 2 (2026-11-10): jitter, floating, the emblem above the entrance

**Jitter / floating (fixed, unverified).** The character applied the idle clip's root motion and reset to the locator every tick; now the
clip time advances without root motion (`Pedestrian::advance_in_place`, marquee.xml LockToCurrentPosition). The locator can sit above the
ground: the stand position's height comes from the ground probe like the ambient pedestrians (from 0.5 m above, 1.5 m deep).

**Sign-up indicator (RECOVERED data, implemented).** Every challenge's global `SignUpIndicator` is a ribbon_indicator: `signup` (229, the
generic emblem; its spline resolves to the default `missing` spline GUID 00018E2B03E38707, the same as `skull`), `hallofmeat` (25),
`spotphoto` -> cameraarrow (21), `pro` -> 5pointstar (19), `tutorial` -> lightbulb (17), `spotfilm` -> filmstriparrow (17), `teleport` (16, offset
1 m), `arrow` (16, own lesswiggle style, not a billboard), `race` -> skull (12), `ownthelot` (12), `jam` -> 8pointstar (12), `1up` (11),
`besttrick` -> crownontrucks (10, offset 2.5 m), `follow` -> followarrow (PCU Tour, ftl_univ_03), `gvr` (1). Inherited from the `signup` parent
(302B1E5ED44C90B2): Offset (0, 2, 0), field 6C09761AE6E69545 = 1 (INFERRED: billboard), visualindicators `smallarrow`
(PointNegGraphData4 words 4..7 = 4.23, 13.36, 100, 100: fades in from 4.2 to 13.4 m, drawn up to 100 m). All 14 spline GUIDs load from
visual_indicators_sk82.rx2 (`skate3_indicator_spline_check ../data/big <guid>...`).
`tools/mission_data/export_signup_indicators.py` -> `private/missions/signup-indicators.tsv` (420 challenges with a sign-up locator; 73 hub
/ anywhere records without one skipped). `main.cpp` mission ribbon pass: each available challenge's emblem in the current district at
locator + Offset, facing the camera (billboard), drawn while the camera is between g0 and g3; hidden while a challenge runs.
PROVISIONAL: no alpha fade (on / off at 4.2 m and 100 m; the SplineIndicator clip-value fade is not ported), the follow trail's blue strip
style instead of SplineIndicator's three crossed strips and the indicator's ribbon_spline_colour, hiding while any challenge runs.

## 7. Full review pass (2026-11-10, unverified in the game)

* Emblems now use the retail SplineIndicator path (as the skate.Park markers): visualindicators settings from db.big
  (`park_editor::ribbon_settings_of`), i_clipvalues fade (4.2 -> 13.4 m fade-in, hard cut at 100 m: Xenos rcp(0)), crossed strips,
  blue ribbon_spline_colour (colour key -1). Selection RECOVERED: GetVisibleIndicators 82D5D478 / AddIndicatorsFromGroup 82D4F8A8 =
  active indicators within 400 m (constants 400.0 / 0.0), nearest first, max 22; while a challenge runs only groups with byte +8777.
  The billboard flag is the spline header bit 0 (all 14 emblem splines). RECOVERED (2026-11-20, career-story billboard-report.md):
  only SplineIndicator::Cull 0x827B1A00 reads it (Spline +0x96A, set by InitFromSplineHeader 0x827B0728) and rebuilds the rows
  before SetLocalToWorldMatrix from the camera view direction (CameraPresentation::GetMatrix row 2) with its y set to 0.0 (lfs 0x82165A10): N = normalize(-forward.x, 0, -forward.z),
  X = (N.z, 0, -N.x), Y kept (with its scale), Z = N, translation kept: a yaw only, upright at any pitch; every billboard turns in parallel, the X / Z scale is
  dropped. CPU only (i_matWorld), nothing in spline_defaultVS. Per spline asset: gates (flag 2) never turn; the PCU Tour follow
  arrow 1ae2203e38707 does. Port: viewer::billboard_axes for emblems, location ribbons, Party Play ribbons, objective / endpoint arrows.
* Retail RemapAnim 82E39FA8 picks a variant with Random % count per play: matches the random idle per spawn.
* ProTrackSkater 826A2C80: within 6 m / FOV 1.4 it plays the entity's `GreetChannel` channel anim every RecTimer (16 s); the marquee motion
  graph has no turn states, so these characters never turn. GreetChannel has no remap / clip in the pedestrian bank: not playable.
* Spawn box +10 m for model category 1 (Reda, joey_brezinski, skate_ambassador; INFERRED category via shared-key parent chain).
* While another challenge runs, characters are hidden unless the running challenge's local Bool 16E7E79B28332502 is false (only the 18
  Own the Spot challenges): `private/missions/signup-characters-keep-others.txt`.
* Rig: the 25 shared bones have equal lengths; the 10-11 deg RightShoulder / LeftHand rest differences are rest-pose differences, so the
  pedestrian rotations are used directly (no retarget).

## 8. Who the characters of a challenge are (2026-12-22, headless; not verified in the game)

Records: `challenge_global_data`, `ai_characters`, `characters_marquee` (db.big and the DLC packs' own vaults).
Port: `challenge/src/retail_npcs.cpp`, `ChallengeBridge::ai_character`, `tools/deck_viewer/marquee_skater.hpp`.

RECOVERED (TU3)
* Set-up 82566740: the challenge has six AI slots. 82566DF0 compares each `Competitors` entry with the `name` field of every
  `ai_characters` record (strcmp); the last match wins and no match is key 0. The record's Hash_4B60FF565334CCD6 names the
  `characters_marquee` record, whose `recipe` is the character. All 329 retail entries are plain names (type 0).
* A name without a record: 82567B28 loads characters for the non-zero slots only, and the spawn 8284A248 -> 8245DA78 -> 8245D6D0
  gets recipe -1 from 82461308, so nothing is bound. `alex_chalmers` (template `dominations`, all its children, and
  `vert_ind_01`) is the only such name: his recipe ships in marquee.big (five cutscene casts use it), but no `ai_characters` and no
  `characters_marquee` record in db.big or a pack names it. The domination
  graph never spawns an AI skater in single player, so it shows nowhere there. `vert_ind_01` (no sign-up poster) spawns it: the port
  lets nobody ride. INFERRED: that such an actor is not drawn (no binding was found; not seen in the retail game).
* Order: the slots are shuffled unless the challenge has `Teams` (68341E15DD55A179) or its Bool Hash_DE4FA13F38FB5D7D is false (the
  follow challenges).
* Team mates (8256D4F0): only with `Teams`; Competitors - 1 of them, in the first AI slots, the opponents after them. Entry
  `teammate_0N` (83043F24) while the career has that member, else `ambient_skater_0N` (83043F2C) = `ai_skater_01` / `_02`.
  8284BC50 `AI.GetNumCompetitors` adds them to the count; only the 1-Up and S.K.A.T.E. graphs call it and none of those
  challenges has `Teams`, so the port's plain count is right.
* Goofy vs Regular (Bool 16FD5744C575EB3F, only `street_indu_03`): regular list 28A62C38AF3D1420 = cole, reynolds, lizard king;
  goofy list 59256683F52EC31E = busenitz, kalis, koston. The player's own stance picks his side: his two mates come from that list in
  random order, the three opponents are the other list. The graph asks `AI.GetIfSkaterIsRegularStance(0)` (8284B910).
* Name on screen (824FF158): the text of the `ai_characters` string id F515336391215B3B (the short one, B95F05E301B01FFB, is the
  same in every record); a team mate shows the TeamData name; "DefaultName" (824FF47C) otherwise.
* Stance: `characters_marquee` A43E91B7F8380244, true = regular.

Data
* Recipes in a pack: `danny_way_vert` (dway_park_00000000.big), `slappy` and `z_kook_1` (creator_00000000.big). They use textures of
  marquee.big as well, so both archives are searched.
* The pros' `.recipe` files end after their part lists: no colour rows, so white modulate colours are right.
* No height or scale record was found for a character: height and build are in his own meshes (1.74 to 1.82 m with hair or hat), on one
  common skeleton. Bind positions over 1376 parts: most body bones agree within 1 mm; some parts of ray_barbee (left forearm 1.6 cm),
  andrew_reynolds (head 2.2 cm, right forearm 1.1 cm), deerman_of_darkwoods (left leg 1.1 cm) and mike_carroll (left arm 6 mm) do not,
  and RightUpLegHlp / LeftUpLegHlp are 5 cm off for brezinski and cardiel. Face bones are each character's own. The skin
  is bound with each character's own matrices.
* The mesh of a `pedestrian_low` part has no normals (`ai_skater_06` InnerTorso, LOD 2 of `skate_ambassador`'s coat): the port makes
  them from the triangles. INFERRED: TU3's own shading of that material was not traced.
* Different opponents one district's challenges name: University 19, Industrial 19, Downtown 18, Danny Way park 11, Maloof 10, the
  others 8 or fewer. The port loads them with the scene (limit 20, about 17 MB each); TU3 loads the running challenge's six at most.
* Characters have LOD 0 and LOD 2 (15 / 15 / 25 m, RENDER_CULL_LOD.md 1.4). The port draws a skater's LOD 0 at every distance and does
  not load his LOD 2: finer than retail far away, never coarser.
* Names the scene directory casts but no archive holds (cut content): z_architect, _logo, _prop, z_artist, _logo, z_chair_table,
  z_fresh_2, z_fresh_3, z_kook_2, z_kook_3, z_legend_logo, z_masochist, z_rookie, _logo, zzz_haslam_2.
* `skate3_retail_npcs_check <data> --build <repo>` prints the whole table (recipe, archive, models, textures, stance, name, build).
* `characters_marquee` Hash_34418CAD1C23BC94 is 4 for pat_duffy, pj_ladd, john_rattray, rob_dyrdek, ryan_smith, colin_mckay and 0
  for the others. Its reader was not found: not used.
* Judges and cameramen have no character record of their own. Contest crowds are sound (`aud_crowds`) and LargeCrowdData.
* Win celebrations (`Sk3_Win_*`, `Online_*`) cast 3 or 4 `dynamic` skaters (the standings) and 19 or 20 `livingworld` people. The
  port plays the player's part only: NOT DONE.

## 9. How they move (2026-12-22; signup_motion.hpp, checked headless by skate3_living_world_actors_check)

RECOVERED. A sign-up character is an ordinary living-world pedestrian whose entity names one of four animation sets (`marquee`,
`marquee_board`, `marquee_horn`, `marquee_photographer`: db.big `livingworld_entity_animation`) and one of two motion graphs (`marquee.xml`,
`Photographer.xml`). The clip names now come from the set's own collection; the list that was written out in the code is gone.

* Idle: a random variant of the set's IdleBasicCyc, blend 0.1 s, locked to the locator.
* Ridden into: from the front CollisionBackStanding, the back CollisionFwdStanding, the left CollisionRightStanding, the right
  CollisionLeftStanding; blend 0.3 s; then the idle. The capsules are the entity's `livingworld_models` record (fields
  B470A93464F84774 main, E8DEC58645CB5EAF arm), the ones a pedestrian has, so the skater no longer rides through them.
* Photographer. `IsPhotographerTakingPictures` (registered 82F76F78, evaluated 8269EDA8) is bit 0x40 of byte +3276 of the
  pedestrian's data at +5896. Set at the start of a challenge for its own OnStart 1 (Keep) characters (82556B38) and when he spawns
  while his challenge runs (82555724); cleared at its end (82556848). `IsPhotographerReviewingPictures` (82F76FB8, 8269EDF8) is bit
  0x20: every store to +3276 in the image was read and all of them clear it, so PHOT_SHOOT_REVIEW is never reached in TU3 and is not
  ported.
  States: PHOT_SHOOT_FROMSTAND_N_0_INTO (blend 1.0, only from the idle), PHOTO_SHOOT_BLEND (0.1; the 3 x 3 PHOT_SHOOT_IDLE_{L,N,R}_{0,HIGH,LOW}
  grid), PHOT_SHOOT_FROMSTAND_N_0_OUT (1.0). The blend's inputs are PhotographSkater's (8269E878): BearingToTarget 82E17220 (degrees,
  right positive) and PitchToTarget 8269EA60 (degrees, from 0.9 m above his feet).

NOT DONE: the speech events 7 and 29 of these graphs; the photographer of the Anywhere photo challenges (its manager is not traced: he
stands); ProTrackSkater's GreetChannel (its channel has no clip in the pedestrian bank, section 7).
