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
