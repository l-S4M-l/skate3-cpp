# Hall of Meat: the bail's screen effect and the bones x-ray

Ported 2026-12-22 from the Community Edition (d3a858e5, 137a0ed0; 2026-12-21; user: "u need to add the hom screen effects and the blones
xray effect").

Read from TU3's code and data (R unless marked). Both run while the Hall of Meat visuals are on, the local skater is wiping out and no
front end state is active: every Hall of Meat challenge (ChallengeHOMManager 0x82568EE0), and free skate with Game Settings' Hall of
Meat mode. The port had them off in career challenges (`bit4` in main.cpp); now on there, which also turns on the broken-bone
slow-motion camera there, as TU3.

**Screen effect** (PostFX 0x827F4D28 picks post-effect set 0x193E = bloom, visualfx, effect, full uber; VisualFX_Animation 0x827F5450):
- effect = max(curve(score), curve(seconds)), db.big post_fx / functions_hall_of_meat (65D868CEE4BE7BA4): score 259ACD98CA3CFA0C
  (2,000 -> 0, 15,000 -> 1), seconds 137FD3AE19DDA9A5 (0 -> 0, 1.73 -> 0.62, 5.2 -> 1). Score = bones + bonus, seconds = the whole
  bail (overall wipeout frames / 60).
- The FxMatrix rows go from the default colour_matrix to colour_matrix_hall_of_meat (BBD0B8DAE3AF1522) by the effect: multiply
  (1, 1, 1.2) near and far, contrast 1, no add: a blue tint. bloom_hall_of_meat equals the default bloom.
- hom_slomo_effect (466BD782948828C8): f_Hom_Params = (saturation, 0.8, 0.5, flash), f_Hom_Vig_Params = (0.4, 0.2, 0.2, 0.2). The
  middle two pinch the picture's edges for the whole bail. flash = 1 while a broken bone's 30-tick hold runs, then -0.02 a frame: a red
  edge vignette. TU3 draws 30 frames a second, so the port takes 0.01 a tick.
- Saturation falls 0.1 a frame only while the game time itself is slowed (Simulation +0x7C over 20 ms). That is only ever
  Air.MegaParkAirBugFix's slow motion (PARTY_PLAY.md section 18), which ends as the camera goes to WipeOut: the port keeps it at 1
  (INFERRED: at most the bail's first frame differs).

**Bones x-ray** (0x82785C40 builds it, 0x82786E70 per frame, 0x827873B0 draws it from RenderMan 0x827FF7D0 after PostFX::End, before
the front end):
- The marquee model dem_bones_hom: 19 parts for the 25 damage bones (both upper-arm bones one part, spine two and two, face = skull,
  groin = hips), skinned with the skater's own joints.
- A bone under level 2 is hidden; sprain / dislocate (2, 3) (0.8, 0.8, 0.8); break (4, 5) (0.8, 0.05, 0) (rendering /
  hall_of_meat_skeleton F0F9216BB8A17D8C). Of two bones on one part the later one's colour stays.
- The depth buffer is cleared first: the bones show through the skater and the world and hide only each other. The grade is not on them.
- Shader defaulthom (material_character/default_hom), see hom_bones.frag. Not ported: its fog (nothing at a bail's distance).
- The first bone to show in a bail plays its own `fe` sound, once a bail (GlobalFEPlaySound 0x825DFAF0, 25 cues in hom_visuals.hpp). These
  records have no menu sound (id 0) but a HOMTrigger (845A10052522A2FB: 24, 25 or 26; the groin's 0 = none): PlayMenuSound 0x824955B8
  plays it from splice bank slot 2 at the record's level, not before the last one's wait (9DAD777AFEA4E73C, ms) has passed. Slot 2 is one
  of HOM_Set_1..5, picked at random at start up (0x82489118, 0x82489218); nothing ever asks for another.
- characters_marquee 10263E0D8F17DDA2 = false for steak and dr_pepper: no bones.
- Not ported: PauseMan 0x1C's 40-frame freeze (input word bit 3, never set in a Hall of Meat challenge).

Port: `tools/deck_viewer/hom_visuals.hpp` (what to show), `DebugViewer::set_hom_bail` / `set_hom_skeleton` (the picture, the skinning),
`FrameParams::bones` (the pass, hom_bones.vert / .frag). The bones' meshes carry normals and no tangent frame
(read_cas_part_geometry's normals_only makes one). Test: `hom_bail_bonus`. The local skater's bails only.

# Hall of Meat missions

2026-12-22. R = RECOVERED (TU3 address or data record), I = INFERRED, P = PROVISIONAL.

**What the objectives read (R).** ObjectiveHOM's natives answer from the bail's output (BailScoringOutData, PhysOut scoring +60 +12336), which
is set back to its defaults every tick and written only while the skater is wiping out, the ending tick included:

| native | address | value |
|---|---|---|
| GetScore | 82C680C0 | +13532: bone score + bonus sum (82DADA30) |
| GetWipeoutDuration | 82C68288 | +13588: seconds the bail kept moving (frames / 60) |
| GetBoneState / GetNumBonesAtDamageLevel / GetNumBonesGTOEDamageLevel | 82C68560 / 82C685F8 / 82C686F0 | the 25 bones' damage levels (4 = broken) |
| DidSpecificBodyTweakThisFrame | 82C68880 | the authored tweak held (cannonball, swan dive, judo kick, tweak 4) |
| GetNumPedestriansHit / Vehicles / DMOs | 82C68918 / 82C68A70 / 82C68BC8 | different ones hit in this bail |
| DidPushOffThisFrame / GetPushOffScore | 82C68F60 / 82C68FF0 | Skeleton +605 response_finished / +588 response_change |
| Gesture.IsGesturing | 82C69260 | PhysOut scoring +188 != 37 |
| Input.Is*TriggerHeld, Is*StickHeld, GetRaw*Stick*Value | 82C63310.. 82C63928 | the pad (hom_univ_04). Stick "held" = its length: I |
| Pedestrian.GetState | 828A9B18 | Idle 0, KnockDown 1: two flags of the pedestrian's controller |

**When (R).** A group of challenge type 31 (group +536) treats a bail as other missions treat a trick line. WipeoutBegin 82C71BD8 activates the mode-4
objectives. WipeoutOver 82C71D20 -> 82C6D890: each active objective whose points script (field 41CBF3F0889DE6B3, 82C75690 -> 82C75EC8)
says yes gets the bail's score (cMsgObjectivePointsAdded), objectives with evaluation trigger 0 are tested, mode-4 ones go back to Enabled.
Evaluation triggers are 14 bytes (D4965ED3BD43EC44): 0 bail over, 1 line complete, 2 volume entered, 4 another objective complete, 12 every
tick, 13 every tick of a bail. Local-data flag 59F6A63F5900A8C9 (hom_dwtn_03, hom_dwtn_06, hom_univ_03, hom_univ_07; 82C6D460): the points and
variables of the active objectives go after each bail, so there the target is for one bail. A PointRequirement adds the template
objective global_points_objective (82C6D4D8). I: on the last tick the per-tick test runs before the bail-over message.

**Entity hits (R).** 82DAF948 pedestrians, 82DAFBC0 vehicles, 82DAFFA0 objects, called from 82DAF1D8; each one once a bail, at most 8 of a kind.
scoring_wipeouts / default: a person 1000, a security guard 500 (9E620977A93D37BA); a car 1500, suv and truck 2000 (FF1CED9B60B28CDA);
an object 0 / 500 / 1000 / 1500 by its size class (D0E1C97AF413A1D3) or its own points (86C688789D40C9D5). Hits while tweak 2 is held feed
curve +2340. Type: <recipe>.E356ED00ABF1D7F0 -> scoring_entities.8B670C504A363A7C. The size class's field / offset join is I.
Port: hom_entities.hpp, hom_bail.hpp.

**Owned and Killed.** Two objective groups; the Killed group's own list is stricter (below). There is no loss: a bail under the target leaves the
mission running until the player quits (abandoned). hom_ind_01 (graph hall_of_meat_sp) has a single score, 5101; its group comes from the plain
Objectives list (Objectives.MakeObjectives, challenge_running/stateenter f3331d66). hom_dwtn_05 calls itself a placeholder in its own title and text.

**After a bail (R).** hom_challenge run_challenge/wipeoutover 311e3918 (and timerexpired 60b75188, out of bounds) calls AI.RepositionAI: the
player goes back to the start and no objective is reset, so points, bones and people add up over the bails. The host used to restart the
objectives there. contest_shared run_round/wipeoutover e8bc510a has the same call.

**Results (R).** results/stateenter a1f635de: menu type 6, one row with the points from calculate_scores and the time from the run's timer
(Results_SetPlayerData, Results_SetPlayerTime), columns rank / name / objectives / time, options 10 (continue) and 11 (retry). The graph's
HighestScore takes Trick.GetHOMScore = the bail that just ended (HOM manager +28). An Owned group ends the run 0.5 s later, unless the career
already has the mission Owned or Killed (Progression.GetChallengeCompletionType 828384A8): then only the Killed group ends it. The career is
written at `complete`, so after a direct Retry the graph still aims at Owned; the port's objective card then lists Kill It (older, all families).

| mission | Owned | Killed |
|---|---|---|
| dwtn_01, dwtn_05, univ_05, univ_06 | bail through volumes | more / other volumes |
| dwtn_02 | two volumes | 3 objects hit |
| dwtn_03 | bones and score steps | 300,000 |
| dwtn_04 | a bail over all four awnings | push-offs off three of them and an 80,000 bail |
| dwtn_06 | 200,000 through the hoop | 275,000 and the four tweaks |
| dwtn_07, dwtn_08 | volumes | dwtn_08: each bail 40,000 |
| dwtn_09 | the reporter knocked down | and 3 broken bones |
| indu_01 | a vehicle hit | torpedo, then a vehicle within 30 ticks |
| indu_02 | 1 commuter down | 2 commuters |
| indu_03 | 1,000,000 in all, a 90,000 bail, 50 bones, 3 push-offs, 13 s, all 4 tweaks, a hand gesture, seven spots | the same with a 110,000 bail, 75 bones, 6 push-offs, 20 s |
| indu_04, indu_05 | 12 s | 18 s |
| indu_06 | 5 objects | 8 objects |
| indu_07 | 50,000 | 90,000 |
| indu_08 | volumes | 5 broken bones |
| univ_01 | cannonball and push-off | 50,000 |
| univ_02 | five volumes from the tower | the same in the right tweak |
| univ_03 | 100,000 | 200,000 and 20 broken bones |
| univ_04 | tutorial: triggers and sticks | |
| univ_07 | 150,000 | 200,000 and the 6 pillars |
| univ_08 | ledges and archway | 80,000 |

## World scripts

hom_dwtn_05, hom_dwtn_09 and hom_indu_02 hold a world script in their arena (record 0x00EB0029: GUID +0xA8 = the volume id the objectives give to
WorldScripting.CreateGuid; its commands' graphs +0x30; its splines, tSplineData 0x00EB0004, +0x28) (R). challenge_local_data starts it:
IntroPresentationEvents BC456E5956E1EF68, Restart A003A718954DF5CD, Outro 584EC28687B314C2, events 58 WorldScriptCommand and 59 ..AndWait
(guid, "start" / "stop"). The handlers are db.big skatercollections worldscripting_stategraph/<graph>/oncommand_<command>/execute/stateenter.
- hom_dwtn_09: a reporter and three cameramen (all female_granny_2) at their locators. It also asks for a vehicle "suv01"; livingworld.big has only
  suv_01 and suv_02, so nothing comes (I).
- hom_indu_02: ten people of the loaded models, the first at the spline's start, the others at hom_indu_02_ws_pedgather_01..09.
- hom_dwtn_05: four cars every 2.5 s along splines at 60 .. 63. **Not ported** (no scripted vehicles); its objectives do not read them.
- hom_indu_01 and hom_indu_03 have handlers in db.big but no record and no event: unused.
- Pedestrian.ShowVI 828A97A8 -> 828A5BA0 -> 828A5A90: the ribbon_spline of that name at the person's transform, raised by the fourth argument.

Port: missions/world_script.hpp (the handlers), MissionHost::run_world_script, ChallengeBridge (events), lw::System::spawn_scripted.
P: each living-world recipe has one slot, so the ten people are ten different ones; KnockDown = the fall and the lying (I).

## Battles (type 33, graph hall_of_meat)

A battle counts each player's best bail, not the sum (R, ChallengeHOMManager::WipeoutOverMsg 825694D8 keeps score +28). The game runs battles through
party_play_host.hpp. Their `countdown` waits for the teleport (0.5 s), the fade (1 s), the Press A dialog's `hudcomplete` and 3-2-1; a
`skaterteleportcomplete` for every repeated AI.RepositionAI starts it over, which is what the career bridge does in the headless
sweep: the tool's gap, not the game's. HeadlessPartyGame's players never bailed (their test read a field the graph does not have), so each round
ran out at 0; they bail now.

## Tests

`party_play_hom_dwtn_01_won` / `_lost` (skate3_challenge_lab), `challenge_bridge_hom_*` (skate3_challenge_bridge_check --bail: indu_07 short /
owned / killed, indu_02, dwtn_03), `hom_bail_bonus`, skate3_mission_tests. With fed bails 24 of the 26 missions end Owned or Killed; hom_univ_06
and hom_univ_08 need their rounded trigger volumes (drop_volume_1, rock_3_volume_1), which this branch cannot read yet.
