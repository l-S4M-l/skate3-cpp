# Bails (wipeouts) in Skate 3 TU3 and the native port

Status 2026-10-31, updated 2026-11-11 (the ragdoll layer, section 8; the section-7 leads closed) and 2026-12-22 (section 9:
stumbles and bails out of them, measured against TU3 recordings). Sources: the TU3 XEX
(partial-symbol IDA copies under
`research/private/tu3/symbols/bails/`, `research/private/tu3/feature_dis.py` listings), the owned stock graphs
(`private/stock/data/state/MotionGraphIncludes/wipeout.xml`, `ActionGraphIncludes/onboardgeneral.xml`,
`private/mission-data/raw/assets/big/miscload.big/data/script/camera/cameragraph_low.xml`) and db.big
(`skate3_physics_attrib_dump` / `skate3_camera_dump`). The Rust reference was not used as evidence. Labels: RECOVERED
(read in the TU3 code or data), INFERRED, OPEN. Sections 1-8 were not verified against the real game in play; section 9 was. The base-XEX / TU3 identity warning in PROJECT_MEMORY.md still applies.

Warning: `names.tsv` / IDA labels for the graph and camera condition classes (8231xxxx, 82329xxx) are shifted by one
class. Every class below was resolved through its registration string, then the factory, then the vtable.

## Summary

- A TU3 bail is a ragdoll in physics state **300 WipeoutGround**. Its only exit is **702 Teleporting**, which ends in
  the respawn (TeleportPlayerNow). There is no physical get-up and no blend from ragdoll back to animation. The only
  animated "bail" is the runout, where the skater steps off and the physics goes to the 500s.
- The port's bail code (wipeout requests, 300, recovery, 702, runouts) matches the TU3 listing in every function that
  was compared (list below). Two real deviations were found and fixed:
  1. **Camera** (the user's "camera wrong when bailing"): the port had no WipeOut camera states and kept the board-chase
     shot rooted on the flying deck. TU3 switches to the `wipeout` follow shot on the skater's COM (3.4 m, 35 deg up).
  2. **Left stick during a bail**: TU3 makes WipeoutControlX / Y camera-relative while State+83 is set; the port used
     the raw stick axes as world X / Z.
- The body's "Skate 2 look" while falling and lying (2026-11-11, section 8): the layer under the 300 logic was checked
  against TU3 code and db.big. Three real differences were found and fixed: (1) the ragdoll's inverse masses never
  reached the solver (body word 31), so the bail ran on the ANIMATED masses (hips 99.9 kg instead of 3.1 kg); (2) TU3's
  ragdoll lets 68 part pairs collide with each other (CreateRagdollCullingTable 82BE8728), the port culled every
  self-pair (the riding table 82BE82C0, 6 forearm pairs, is installed too); (3) the material-11 ragdoll mode's material is {0, 0, 0}, not {0.5, 0.3, 0.4}. Everything else in the
  layer (ragdoll limits, drives, drags, materials, solver passes, iteration count, integrator, gravity, sleeping)
  matches TU3.

## 1. How a bail starts

- **Requests** (Wipeout object, request bytes from +20, values +56, count +200, cooldown +192, mode +208), RECOVERED and
  compared line by line with `tools/deck_viewer/wipeout.hpp`: ground 82D8F9E0 (squash 18 / displacement 1 / regional
  contact force 0 via Skeleton::CheckForCollisionForceWipeout 82BD88A0, vehicle 82D90C98, deck flipped 82D909B0 = 3,
  deck acceleration 82D90AB8 = 2 (+0 when a part force > 1 / arms 20), balance 82D907B0 = 11, conflicting = 16,
  leaning 82D90FE8 = 19); GroundAnimation 82D8F918 (+ air contact 0, opposing contact 20); air 82D90358 (trick
  thresholds for FramesAtStartOfAirToIgnoreDangerZone = layout [85] = 4); air collision 82D8FEE8; bad landing
  82D90D08 (landing-angle PointNegGraph [4..19] x mode scale, speed into ground: layout [63] 11.2 m/s, or [62]
  5 m/s when the board's +872 word is negative (stairs), x the Easy scale 1.5, grind [64] 8 m/s). The layout indices
  were checked against the db.big `physics_wipeout` schema offsets (0xF8 = 5.0 stairs, 0xFC = 11.2 ground,
  0x100 = 8.0 near grind).
- **IsRunoutRequested 82DB9188**: count == 1 with reason 2, 10 or 24, Processed2468 bit 5 clear, 2476 bit 26 clear and
  |Processed544.y| > 0.81; or 2484 bit 12 in category 400. **IsWipeoutRequested 82DB9100** = !runout && (any reason
  || Processed2480 bit 3). RECOVERED, same as `wipeout.hpp:165-175`.
- **Manual bail**: AG intent `WipeOutRequest` (8259BDCC..BEF0: both triggers full, both stick buttons, a fresh edge;
  actor bit 6 clear) -> 2480 bit 3 -> IsWipeout. The port has it (`intentions.cpp produce_wipeout`); a hidden run
  with LT+RT+LS+RS in the air enters 300 with no request reason.
- **Into 300**: PhysicsWantsWipeOut 82BA4400 = State63 || State65 (IsWipeout) -> the motion graph's WipeOut ->
  its Wipeout output byte -> Processed2468 bit 2 (ProcessAnimOut 82DB5C54) -> Processed2468 bit 18 (82DB4624..464C)
  -> State+59 and CalcSuggestedState 300. Wipeout requests are blocked for 0.4 s after a teleport (82DB8DB4).

## 2. The physics states

Only two exist: **PhysState_WipeoutGround 300** (vtable 82327280: Enter 82D3B5E8, Exit 82D3B990, Update 82D3B9C8,
post-physics 82D3ED30, Fill 82D3EEE8) and **PhysState_Teleporting 702** (82D431D8 Enter / 82D431F0 Update / 82D43280
Fill). There is no separate wipeout-air state: 300 handles the fall itself. RECOVERED.

Update 82D3B9C8 per tick, in order (RECOVERED; the port's `wipeout_owner.hpp advance` has the same order):
- contact = SkeletonCollision+4082 || below a special surface; airborne frames (+556) reset on contact;
- material responses and the collision-mode switch 82D3EC08: `air = !contact && predicted time > 0.3`;
  request 9 on material 11, else 11 in the air (normal joint limits), else 8 (ragdoll limits); gate 82D911A8 maps
  requests 8..11 onto modes 7..10;
- drag (SetWipeoutDrag 82BE32D0): 0.05 while slow with contact, `clamp(0.05 + 0.15 x settled time, 0, 0.5)` once over;
- the control branch: control_air 82D3DD40 when below the surface / imminent surface 12; the push-off response
  82D3E678 when 2484 bit 8 and 0.1 s since the last; the profile air control 82D3CB50 + drift 82D3C928 after 15
  airborne frames; plain control_air with no contact after 15 frames or once over; else the ground control 82D3D660;
- weights (below), UpdateWipeout 82BDFA88 -> UpdateRootTransformsWipeout 82BDFBE8 (root on the physical hips,
  translation blended to COM - 0.8 m over 1 s) -> UpdateRagdoll 82BEB0C8;
- ManageRecovery 82D3EAE0 last (82D3C028).

**Profiles** (82D3C3F8, from the right stick Processed2916 / 2920 = WipeoutGestureX / Y): both |g| < 0.2 -> 0
free_fall; |x| <= |y|: y > 0 -> 1 cannon_ball, else 3 swan_dive; |x| > |y|: x > 0 -> 2 judo_kick, else 4 torpedo
(`physics_wipeout_control` collections, verified by hash). The left stick (Processed2824 / 2828 = WipeoutControlX / Y)
is read by 82D3C3F8 (forward / sideways input), 82D3CB50 (tilt), 82D3DD40 and 82D3E678 as a world X / Z vector; the
ground control does not read it, and control_air returns at once with contact. RECOVERED.

**How strongly the ragdoll follows the animation** (RECOVERED, layout offsets checked against db.big):
- hook removed at once (TimeToRemoveHook [68] = 0);
- collision weight: +-0.1 per tick ([88] DynamicDriveWeightVelCollision) toward 1 on contact, 0 off it; forced to 0
  while the right stick is held;
- start weight = (1 - collision) x fade^2 over TimeToRemoveDrives [69] = 1.5 s;
- controlled weight: +-0.0075 per tick ([87] DynamicDriveWeightVelControlled), rising whenever a control branch ran or
  ControlledWipeout (Processed2472 bit 19) is set;
- per part `start x c0 + residual x c1 + controlled x c2 + end x c3` (`physics_skeleton_drives` PART_* words 0..3),
  soft angular drives; StrongWipeoutArms / Legs (2484 0x20 / 0x10) switch arms / legs to a mode-5 drive with
  extra x 0.03.
- Stock rows (start / normal / controlled / end): hips .2/.3/.1/.4, spine .06/.4/.2/.4, neck .2/.18/.18/.18,
  shoulders .1/.1/.5/.1, arms .1/.1/.5/.02, forearms .1/.1/.35/.02, hands .06/.1/.35/.02, upper legs .002/.05/.35/.02,
  lower legs .002/.05/.2/.02, feet .2/.01/.05/.2, toes .2/.02/.02/.05.
- Result: airborne the limbs stiffen gradually (arms 0.1 -> 0.37 at 1.5 s); about 10 ticks after ground contact only
  the end row applies: torso 0.4, neck 0.18, feet 0.2, arms and legs 0.02 (limp). Holding the right stick keeps the
  airborne schedule (the tuck / torpedo pose holds).
- Port runtime check (`--wipeout-trace`, a 9 m drop): contact from the first tick, collision weight 1 after 9 ticks,
  controlled weight cancelled by it, `over` at 1.2 s: the TU3 schedule.

## 3. Ragdoll vs animated; the animation targets

- **No animated trick bail in TU3**: EnableAnimTrickWipeOuts (82BC3F68) returns 0 and no graph references it.
  IsPushOffEnabled (8281DD70) returns 1. RECOVERED.
- Motion graph WipeOut (wipeout.xml): Water (OnBack / OnFront, Splash_*), Air (EnableWipeoutGestures 82BC07A8 / 07F8:
  BraceForImpact `B_WIPEOUT_BRACE_GESTURES` when WipeoutTimeToLand (82BC0B28 = the predicted contact time) < 0.75,
  else Flailing `B_WIPEOUT_FLAIL_GESTURES`), PushOff (SS_WIPEOUT_PUSHOFF(_TUCK)), RestAndRecover (IsDoneWipingOut
  82BC0AB8 = Skeleton+599 = the state's `over`: `SS_WIPEOUT_RECOVER`, blend 0.4, MatchTwistAndLean).
- The gesture clips are a Lean x Twist grid plus G_GSTR_WIPEOUT_{CANNONBALL, JUMPKICK, SWAN_DIVE, TORPEDO} by the
  right stick; SS_WIPEOUT_RECOVER selects one of nine W_RECOVERY_* clips (on back face / left gut / sprawls, on
  front, left, right) by the captured Twist / Lean. The Wipeout behaviour (Begin 82BBFF88, Update 82BC01C0) smooths
  Lean / Twist from Fill's hips angles (Skeleton496 = angle(hips X, response normal 82D3C2B0), Skeleton500 = the
  projected angle + pi wrapped, 82D3F0D8..F170) and emits ControlledWipeout above gesture^2 0.49. These clips reach
  the body only as drive targets through the weights above. RECOVERED.
- Runout: the graph plays Dismount.Ground.Runout (SS_RUNOUT_GROUND) or Dismount.Air.Jumpout and the physics goes to
  the 500s by the graph attributes; a runout while landing, grabbing or push-tricking is a normal graph wipeout. The
  port runs this (a current-build case runs out into BipedGround and stays on foot). The clip's start angle: section 9.1.

## 4. How a bail ends

- `over` (post-physics 82D3ED30): hips speed < WipeoutOverSpeed 0.5 m/s (head too unless the extra weight has been 0
  for 0.5 s, then the speed doubles), time > WipeoutOverMinTime 0.5 s, response strength 0. Earliest about 1 s.
- ManageRecovery 82D3EAE0 / ShouldTeleport 82D3E980: manual reset on a rising edge of **A or X** (AG `WipeOutRecover`,
  8259BC28 -> Processed2472 bit 20) once settled or after 1.6 s; automatic when time > 3.5 s, settled > 2.5 s and the
  response time > 2.5 s, then a 0.5 s delay (TeleportAutoResetFadeOutTime); hard cap 20 s; AI skaters 8 s;
  DisableWipeoutReset (Lua 8283DD80 -> 2468 bit 0) blocks both. Then State68, State69 two ticks later -> 702.
- 702: Update calls Actor::TeleportSomewhereAppropriate 82592518 until the reply (2468 bit 1); Fill sets State61 and
  State8 = 100 (on board) or 500; two ticks later TeleportPlayerNow 82DB8998 (state 100, board reset, wipeout cooldown
  0.4 s, SetUpNormal). Respawn spot: BreadCrumbManager Pop 82BFC9B0 (the wipeout spot 82BFC038 = the physics COM with
  the last riding heading if the ground checks pass, else breadcrumbs). No engine fade (cMsgWipeoutAlmostOver is sent
  for a Lua / HUD consumer, OPEN).
- The port matches all of this (`wipeout.hpp:918-1014`, `wipeout_owner.hpp`, `respawn.hpp`).

## 5. The bail camera

RECOVERED unless marked. Graph (`Default_cameragraph` root policy Priority; the Low file's order is WipeOut,
OffBoard, Skitching, NPC_Security, OnBoard; the High file has the same WipeOut block):
- WipeOut: IsWipingOut (82DF5518, Subject+658 = State+59 = Processed2468 bit 18);
  - SlowMo: IsBrokenBoneSlowMo (82DF5550, Subject+688: the Hall of Meat bone scorer 82DAF1D8 with a 30-tick hold AND
    bit 2 of the gate word built at 8275F558; its free-skate default is OPEN) -> `wipeout_slowmo`, in 0 / out 1;
  - CannonBall / JudoKick / SwanDive / Torpedo: IsWipeoutBodyTweak (82DF5748, Subject+652 = Animation+148, written
    only by the Wipeout300 Fill 82D3EF98 and not reset per tick) -> `wipeout_cannonball` etc.;
  - Freefall -> `wipeout`, transitionIn 0.1.
- Shots (`camera_shots`): all leaves, anchor 1 (the COM), aim 0.9 COM + 0.38 damped COM, compass north 7 (follow),
  heading 180, elevation 35, distance 3.4 m, smoothing 0.6, follow in air, no stance mirror, lens 12. SwanDive:
  elevation 50, distance 4.5. SlowMo: distance 2.0, elevation smoothing 0.2. Cannonball / judokick / torpedo equal
  `wipeout`.
- Subject while State59 (82DF80D8): the effective skeleton root (PhysOut Skeleton+432, 82BE3650), which 82BDFBE8
  keeps on the ragdoll, instead of the delayed physical deck. Compass 7 (82DF4608) keeps the camera's bearing and slews
  it toward the root's horizontal velocity above 0.7 m/s; with Air+452 (the Wipeout Fill sets it during its
  retained-velocity phase, 82D3F008) it aims at Collision+64 (the predicted impact). Other wipeout readers, already in
  the port: compass stopped timer held, shake off, MinDistanceDuringWipeout 1.5, anchor smoothing 0, avoidance ease-out.
- After the bail: 702 has category 700, so the graph is back in OnBoard; TeleportPlayerNow raises the camera reset
  (this+1296 bit 29 -> Processed2472 bit 10 -> State+62 -> Subject+657): instant frames, compass reset. No camera
  fade.

## 6. Port changes (2026-10-31)

- `src/camera_rig.cpp` `choose()`: the WipeOut branch first (states and transitions above), gated by
  `CameraSubject::wipeout_branch`; `publish()` takes `fixed_in_air` (Air+452) and `compass_look_target` (Subject+560)
  for the follow compass. `include/skate3/camera_rig.hpp`: the new subject fields.
- `tools/deck_viewer/main.cpp` camera_tick: in every REF category it publishes the WipeOut inputs; while State59 the
  subject root is the effective skeleton root (the wipeout root); the body-tweak index latched from the Wipeout300
  Fill; Air+452 / the predicted impact during 300; the HOST "jump > 2 m" camera reset no longer fires on the tick the
  followed point switches between the deck and the wipeout root. `--host-wipeout-camera` restores the old camera.
- State+83 (`graph_skater.hpp` publication, `main.cpp`, `plants.hpp`): the Wipeout300 Fill (82D3EF84) and the
  FootPlant Fill when its 626 || 627 (82D7112C) set it; `graph_skater.cpp` runs the PlayerUI remap (82898B80..8BE0:
  State75 ? !OffBoard304 && state != 503 : State83), so the left stick is camera-relative in a bail and in a foot plant.
  `--host-state83` restores the raw stick.

## 7. The leads of 2026-10-31 (closed 2026-11-11 unless marked OPEN)

Evidence: the agent report `research/private/bail-physics-2026-11-11/agent-reports/agent_leads.md` (dumps
`research/private/tu3/symbols/bail-physics/lead_*`, scripts `lead_*.py`; the attribute list `lead_g4/attrs4.txt`).

1. The body's look while falling / lying: see section 8 (three fixes).
2. **Broken-bone slow motion** (RECOVERED). IsBrokenBoneSlowMo 82DF5550 returns Subject+688, set by the subject update
   82DF69C0 to `(PhysOut+60)[+204] bit 2 && (PhysOut+60)[+200] > 0`. [+200] is 1.0 for 30 ticks after a bone newly
   reaches damage level >= 4 (BreakPart / BreakAll; the HoM WipeoutScorer 82DAF1D8, bone scores against the
   `scoring_wipeouts` per-bone graphs; which graph word each offset reads is INFERRED). [+204] is the external-input word
   built at 8275F430..F558 (copied by GlobalMetrics::DigestExternalInput 82DA7888): bit 2 only when a main challenge is
   active with ChallengeHOMManager+0x2C set (Lua `HOM.EnableHOMVisuals`, HoM challenges) or, with no challenge, when the
   profile option +184 = Game Settings "Hall of Meat mode" (`ID_GAMESETTINGS_HOM_MODE_OPTIONS`, option enum 29) is ON;
   its default is OFF (824FFAB0). So a free-skate bail with the default options never takes `wipeout_slowmo`: the port's
   `false` is equivalent. Not ported (only matters with HoM mode on or in HoM challenges): the option, the bone scorer, the
   x20 one-shot shake kick on the first slow-mo tick and the `|| Subject+688` term of ShakeEffect[0]'s enable.
3. **Subject+689** (RECOVERED) is not an option: it is byte +0xE of the Sk8ChallengeSystem sub-object at +0x1C0 (copied
   at 8252FF7C), written non-zero only by the front-end command `SetKilledItShakeActivation` (825C0178, registered by
   MissionCmdTranslator::Initialize 825BAD80): the "Killed It" challenge celebration. When set, ShakeEffect[1]
   (`camera/2.shk`, speed input x 50) replaces ShakeEffect[0] (`camera/1.shk`) as the camera shake (CameraMan::Update
   82DFEE80). It is 0 in free skate and in every bail, where the port's shake[0]-only output is equivalent.
4. **The wipeout root** (RECOVERED): PhysOut Skeleton+432 is written only by Skeleton::FillPhysOut (82BE2100..2124) from
   GetEffectiveAnimToWorldTransform 82BE3650 = Skeleton+0x2E90 (X / Z negated under Processed2476 bit 2), and in state
   300 +0x2E90 is written once per tick by UpdateRootTransformsWipeout 82BDFBE8 before the ragdoll drive step. The
   port's camera subject in a bail (`camera_native::effective_skeleton_root(roots.animation_to_world, flags_2476)`) is that
   matrix from the same stage (`wipeout_owner.hpp update_skeleton`, `wipeout.hpp update_roots`): equal on every tick.
   INFERRED: the first tick of 300 (Update after Enter in the same tick).
5. The runout-time off-board launch (Update5 82DB7298..72E8 -> 82D2DB98, 82D7BA78 with current = 1, 82D6CA58) and its
   publication 82DB6E18 run since 2026-12-22 (`offboard_owner.hpp` `launch_runout` / `publish_selector`).
6. **The air-frames > 300 teleport** (RECOVERED, FIXED). CalcSuggestedState 82D8ADE8 counts frames in category 200
   while Processed2468 bit 3 is clear (selector+44, 82D8AFA0..AFC4); above 300 (82D8B034) it sets selector+57 and returns
   the current state. ProcessOutput (82DB7104..7128) publishes State69, the next ProcessInput turns it into Processed2472
   bit 18 and CalcSuggestedState returns Teleporting 702 (82D8AFF0..B024): TeleportSomewhereAppropriate, then
   TeleportPlayerNow, the same route as the end of a bail. It never fires in a bail (category 300 resets the counter).
   The port reset "like T" on the same tick; now (`main.cpp`, `air_teleport_69`) the request is published as State69
   and runs through the port's 702 owner and checkpoint history (a hidden 140 m fall: request at 301 air frames, 702 the
   next tick, the teleport two ticks later). With `--host-wipeout` (no 702 owner) the HOST reset remains. State61
   (-> Processed2472 bit 30): no reader found (OPEN).
7. **ProcessAnimAttributes 82BDA0D0** (RECOVERED, 130 FastString compares extracted): Wipeout 2468 0x40000,
   ControlledWipeout 2472 0x80000, WipeOutRecover 2472 0x100000, StrongWipeoutLegs 2484 0x10, StrongWipeoutArms 0x20,
   IsWipeoutPushOffImpulse 0x100, IsWipeoutPushOff 0x200, IsStumbling 0x400, WipeoutControlX / Y -> 2824 / 2828,
   WipeoutGestureStickX / Y -> 2916 / 2920. The port's table (`graph_skater.cpp`) is identical. 0x100 is read by the
   300 push-off response (82D3BD58); 0x200 has no reader in the executable; 0x400 is copied every tick to PhysOut
   State+87 (82DB7460) and tested by two non-wipeout updates (82D300B8, 82D32AC4); nothing in state 300 reads it.

## 8. The ragdoll layer vs TU3 (2026-11-11)

Checked against the TU3 listings (four copies of `sk83_tu3.i64`, deleted after the merge; the dumps `core1`, `wake1`,
`wake2`, `sel_*`, `solv_*`, `lead_*` and the scripts `bp_dump.py`, `bp_xref.py`, `cull_emu.py` stay in
`research/private/tu3/symbols/bail-physics/`, the three agent reports in
`research/private/bail-physics-2026-11-11/agent-reports/`; `feature_dis.py` listings) and the stock db.big
(`skate3_physics_attrib_dump`, field names checked by their lookup8 hashes). The Rust reference was not used. Labels as
above. Code: `tools/deck_viewer/wipeout_owner.hpp` (the ragdoll set-ups), `src/skater_assembly.cpp` (the culling tables),
`tools/deck_viewer/wipeout_tests.cpp`.

### 8.1 Checked and matching (RECOVERED)

- **Ragdoll set-up** SetUpRagdoll 82BE6D60 (callers: EnterState 82D913C0 modes 8 / 9, 82BE3350 for modes 7 / 10):
  joint limits by its byte argument (normal 82BE58A8 / ragdoll 82BE59A8); assembly and part group 6; Body::SetAngularDrag
  82D9CE58 (physics_wipeout +0x17C AngularDrag 0.5) and SetLinearDrag 82D9CD60 (+0x150 LinearDrag 0), each x 59.999996
  (822F860C) into Inertia +0x24 / +0x20; parts 1..23: collision volume enabled, material SkeletonBody+3052
  {FrictionRagdoll 0.9 (physics_skeleton 0xC0), the same, RestitutionRagdoll 0 (0xA8)}, parts 1 / 3 / 7 (head, hands)
  +3064 {FrictionRagdollHead 0.9 (0xBC), the same, RestitutionRagdollHead 0 (0xA4)}; with DoInverseMass (physics_wipeout
  0x164 = 1) the Inertia inverse mass = SkeletonBody+2148+4p (RagdollInvMassFactor / ragdoll mass), with DoInverseInertia
  (0x165 = 1) the inverse tensor = +2640+16p and the spherical term 1 / min. The 0.99 restitution branch (SkeletonBody
  +8226) is dead for actor skaters: the only constructor call (Actor::Actor 82590DC0) passes 0.
- **Ragdoll joint limits** 82BE59A8: swing = bone word 21 (+84) x SkeletonJointData SwingRagdoll x SwingRagdollScalar
  (key A57CF13FD8F95CF1 = 0.5), twist = bone word 20 (+80) x TwistRagdoll x TwistRagdollScalar (4EEE4C25B561406C = 0.6),
  each floored at 0.01, stored with their cosines in joint parameter words 10..13: the port's `ragdoll_limits`.
- **Drives**: UpdateRagdoll 82BEB0C8 (called by UpdateWipeout 82BDFA88): residual = 1 - start - end - controlled;
  parts 3..10 / 15..22 with the extra weight -> mode 5, local / root = extra x row word 4 x DriveStrengthLocal (animation
  +0x1A8 = 1) / DriveStrengthRootLocal (+0x1A4 = 1); else mode 4 with the same FMA order as `ragdoll_strengths`, root
  scalars root_drive_start / (normal) / controlled / end_scalar (keys ...5338ADC0, ...BA601791, ...02887B77, ...2CF1B5DC).
- **Drag per tick** SetWipeoutDrag 82BE32D0: linear clamp(d, 0, 1), angular clamp((d + 1) x 0.5, 0, 1) (constants
  8231A844 1.0, 82165A10 0.0, 8209975C 0.5), x 59.999996. The integrator scales the velocity by max(60 - drag, 0) / 60,
  so a bail always runs with at least half the angular velocity removed per tick.
- **Solver** (agent report, dumps `solv_*`): every tick the board + skater island is rebuilt with zero accumulators
  (contacts 82AE10F8 / 82AE148C, joints 82AE462C / 4634, drives 82AE27B8 / 27BC: no warm start), then m_MaxIteration
  passes of contacts -> joints -> drives (HorusPipelineIslandUsingIndirectJacobians 82AE30F0, back-edge 82AE39C4), no
  post-iteration or position pass, then RigidBody::DynamicUpdate 82AE6590 per active body. m_MaxIteration = 50 in the
  single-player island mode 3 (Step_UpdatePrePhysics1 82763E00, every frame): the lab's 50. Nothing changes for the
  ragdoll (no per-assembly count or flag).
- **Integration and gravity**: DynamicUpdate 82AE6590 equals `dynamic_update_candidate` (fused v + a dt, position,
  quaternion, basis / world inverse inertia, the drag rate, caps, the sleep counter, force := Simulation+144 gravity
  (physics/default (0, -9.8, 0)), torque := 0); no per-body gravity scale. GeneralUpdate's extra +0.5 g dt^2 displacement
  (82BDCB44..CC18 -> ApplyDisplacementToPart 82BE7788, parts 0..23) is not run in a bail: UpdateWipeout 82BDFA88 does
  not call GeneralUpdate.
- **Sleeping**: a body whose cool counter reaches 2 would be frozen by FreezeIfNecessary 82DC3130, but
  Skeleton::ProcessData 82BD8918 (every frame, from Update1_ProcessInput 82DB5318) and Step_Solver2 82763B08
  (82763CB0) run Part::Activate 82ADF7B8 on every skater part each tick, which zeroes the counter (82ADF840..848). A TU3
  ragdoll never freezes; the port's lab never sleeps either. Equivalent.
- **Self pairs are directed**: RunIntersectionTests 8277A508 tests every ordered (i, j != i) entry pair of one assembly
  (8277A51C / 8277A5A4 loops, 8277A5E0 skips i == j), like the port's 26 x 26 loop (`src/deck_lab.cpp`).

### 8.2 Differences found and fixed

1. **The ragdoll masses never reached the solver** (RECOVERED). Both set-ups end by splatting the Inertia's inverse
   mass (+16) into the W lane of body+112 = body word 31 (SetUpRagdoll 82BE6FA4..6FB8, SetUpNormal 82BE7438..744C).
   Word 31 is the inverse mass the contact, joint and drive builders read (drive builder 82AE23F4 `lvlx body+124`;
   contact rows words 35 / 39); DynamicUpdate never rewrites it. The port changed only the Inertia record and the
   world inertia rows, so every bail solved with the ANIMATED masses and the ragdoll inertia. Stock values (animated ->
   ragdoll kg): hips 99.87 -> 3.12, SPINE3 9.92 -> 2.48, upper legs 8.59 -> 2.15, legs 6.54 -> 1.64, head 6.72 -> 1.68,
   arms 4.0 -> 2.0, forearms 2.13 -> 1.07; hands and feet unchanged; total 192 -> 33 kg. With the port's 32x-heavy hips
   the pelvis acted as an anchor the limbs flopped around. Fix: `refresh_world_inverse_inertia` writes word 31.
2. **Ragdoll self-collision** (RECOVERED). SetUpRagdoll installs the assembly's culling table = SkeletonBody+3036
   (82BE6DBC..6DCC), built by CreateRagdollCullingTable 82BE8728; SetUpNormal installs +3032 (CreateNormalCullingTable
   82BE82C0). Both are 26 x 26 rw::BitTables, first all set (culled), then, when SkeletonBody+8227 == 0, the listed pairs
   are cleared. +8227 comes from Actor::Actor 82590DC0 = sGameInfo+0x143 || byte 0x83082929, written only by the
   GameInfo default (0) and the online game state (826E5E78 sets 1, 826DA6C8 clears): 0 in single player (the flags'
   meaning "online game" is INFERRED). A set bit culls (8277A62C..A674 tests the pair only when the bit is clear; the
   index is the entry's rigid-body index, lhz +0). The cleared bits were decoded by emulating both builders' stores
   (`symbols/bail-physics/cull_emu.py`) and agree with the agent's reading:
   - ragdoll, 68 pairs: head 1 with 3 4 5 7 8 9 11; NECK 2 with 3 4 5 7 8 9; LEFTHAND 3 with 7 8 9 11 12 13 14 18 21 22;
     LEFTFOREARM 4 with 7 8 9 11 12 13 14 18 22; LEFTARM 5 with 7 8 9 11 12 13 14 21 22; RIGHTHAND 7 with 11 12 13 14 17
     18 22; RIGHTFOREARM 8 with 11 12 13 14 18 22; RIGHTARM 9 with 11 12 13 14 17 18; LEFTFOOT 16 with 20 21 22; LEFTLEG
     17 with 20 21 22; LEFTUPLEG 18 with 20 21. Root 0, the shoulders 6 / 10, the toes 15 / 19, HIPS 23 and the COM
     capsules never collide with the skater's own parts.
   - normal (riding), 6 pairs: each forearm with SPINE 14, its own upper leg and HIPS 23.
   The port culled every self-pair, so limbs passed through the torso and each other in a bail. Fix: the ragdoll
   set-up installs `skater_ragdoll_culling()`; SetUpNormal (`restore_normal`) puts back the table the assembly was built
   with. Riding (added the same day, user request): only SetUpNormal (82BE7294) and SetUpRagdoll (82BE6DBC) install an
   assembly table, and body init puts the normal one in the assembly definition (82BE4FD4..4FE4): a scan of the image
   for +3032 / +3036 accesses finds no other SkeletonBody writer, so no off-board or other collision mode changes it. The
   viewer now builds the skater with `skater_normal_culling()` (`main.cpp`); the wipeout owner's SetUpNormal restores
   it. Riding regression (39 scripts, hidden, Easy; before = the bail fixes alone): 0 graph diagnostics everywhere; 14
   scripts identical; the rest end with speeds within ~2 % (e.g. ride_ollie_kickflip 3.86 -> 3.78 m/s), handplant's
   later states 3 ticks later, surface_grass's wall bump rebounds slower (0.45 -> 0.18 m/s). The forearm rows exist on
   most riding ticks but are speculative: zero impulse except 4 ground ticks in ride_ollie_kickflip (left forearm vs left
   thigh, at most 1.69); the other differences are the Gauss-Seidel path through the extra rows. Pop heights are equal
   to 0.1 mm (pop_strength 0.7949 / 1.1588 m, ride_ollie_kickflip 1.1572 / 1.1525 m).
3. **The material-11 mode's material** (RECOVERED). EnterState mode 8 (request 9, the material-11 contact response)
   points parts 1..23 at SkeletonBody+3076. Its constructor fill {0.5, 0.3, 0.4} (82BE457C..8C) is overwritten in body
   init 82BE4900 by f29 = 0.0 (82BE4A48 from 82165A10; stores 82BE5130 / 5138 / 5140): {0, 0, 0}. The port used
   {0.5, 0.3, 0.4}. Fixed.

Also confirmed (agent dumps `sel_*`): EnterState modes 7..10 = 82BE3350(0) / SetUpRagdoll + material 3076 /
SetUpRagdoll + group 7 on the assembly and every part / 82BE3350(1) (normal limits), as the port has them; 82BE3350 also
disables the part-0 and 24 / 25 volumes. The request gate 82D911A8 maps 8..11 to modes 7..10 only while controller byte
+0x11 is 0 (set by PhysicalPlayerHiLOD::CollideWithWorldOnly 82DB8F40, cleared by CollideNormally 82DB8FDC); with it
set, 8 -> 2, 9 -> 8, 10 -> 9, 11 -> 10. The port has no CollideWithWorldOnly owner, so it always uses the free-skate
mapping (INFERRED: correct for free skate).

### 8.3 Runs (hidden, Easy, University, scratch profile; build `.TESTING BUILDS\builds\bail-physics` Release)

Scripts and tools in `research/private/bail-physics-2026-11-11/scripts/` (ignored): `drop9.txt` (spawn so the deck drops
9 m, the bail chord LT+RT+LS+RS right after the drop starts; on Easy a clean 9 m landing does not bail: 13.3 m/s <
MaxSpeedIntoGround 11.2 x 1.5), `chord.txt` (an ollie, then the chord in the air), `trickbail.txt` (a kickflip off the
spawn stairs with a body spin: runout, then a bail). Every run: 0 graph diagnostics, WipeoutGround -> Teleporting ->
respawn. `analyze.py` reads `--wipeout-trace --parts-trace`; before = main c4848b8, after = fixes 1-3:

| run | ground contact after the bail | contact -> `over` | hips travel after contact | arm / leg swing in the first 0.5 s on the ground (deg / tick) | arm / leg swing once settled |
|---|---|---|---|---|---|
| 9 m drop, before | 11 ticks | 1.77 s | 0.98 m | 0.09 / 0.06 | 0.51 / 0.20 |
| 9 m drop, after | 11 ticks | 1.57 s | 0.88 m | 0.10 / 0.07 | 0.22 / 0.13 |
| chord, before | 36 ticks | 1.30 s | 2.46 m | 2.32 / 3.77 | 0.10 / 0.13 |
| chord, after | 53 ticks | 1.45 s | 2.12 m | 1.29 / 1.09 | 0.07 / 0.05 |
| trick bail, before | 13 ticks | 1.48 s | 3.15 m | 1.44 / 2.05 | 0.10 / 0.06 |
| trick bail, after | 12 ticks | 1.55 s | 3.11 m | 2.25 / 1.97 | 0.17 / 0.09 |

With the light ragdoll the rising deck at the chord tick lifts the body higher (53 instead of 36 ticks to the ground).
During the bail, head vs SPINE3 is the only self-pair that pushes steadily; the others are speculative rows with zero
impulse. The full recordings (`--record`, 960 x 540, one PNG per tick; frame = lab tick - 60) were deleted after the merge;
before / after sheets (fall, impact, settle; the camera's middle half) are in
`research/private/bail-physics-2026-11-11/sheets/`. What they show:
- 9 m drop: before, the body rebounds onto its back with the knees and feet held up in the air (the 100 kg hips as an
  anchor). After, it pitches forward onto hands and knees and lies down on its side and front, legs out.
- chord: before, the skater lands folded at the hips, legs hooked up behind. After, the body lands face down, spread
  out, arms out to the sides, legs straight, and stays there.
- trick bail: both tumble down the steps; after, the arms reach out ahead and the legs trail.

### 8.4 Retail footage (2022 captures, `M:\videos\channel shit\DRK\clips`)

Searched by a sub-agent (contact sheets of every clip; strips and its report in
`research/private/bail-physics-2026-11-11/retail/`; its frame folders were deleted). No clip shows a full ragdoll
fall. The Replay Editor clips (`tls\roof campus\clip.mp4` 3.0-4.8 s and 7.6-9.4 s, `tls\bowl random speed glitch\
lSAMl_Skate3_20220903_16-55-15_Trim.mp4` 2.8-4.0 s) are stumbles the skater rides away from. Two live clips start on a
settled ragdoll: `lSAMl_Skate3_20220524_19-25-09_Trim.mp4` 0-1.2 s (on the back, one arm straight up, a leg raised, no
movement until the fade) and `lSAMl_Skate3_20220523_17-09-40_Trim.mp4` 0-0.4 s (face up, arms and legs spread wide,
still). So the footage can only confirm the resting look: still, limbs spread or held where they stopped. The fixed
port's settled bodies (spread, limbs flat, swing 0.05..0.2 deg / tick) are closer to the spread pose than before (folded,
knees up). Nothing was tuned to the footage: every value comes from the code and db.big above.

### 8.5 Still open

- The ragdoll's motion was compared with TU3 bail recordings only for its start and its energy (section 9), not pose by
  pose. The board / skater island split by a DMO contact (solver report: rows of two islands could run on different
  job threads) is not modelled.
- The Subject+688 term of the shake enable and the HoM-mode slow motion (section 7.2) are not ported; both are off by
  default.

## 9. Stumbles, and bails out of a stumble (2026-12-22)

The user: dark catch landings trip "wrong", and "sometimes in bails your far more likely to shoot off instead of just bailing
normally". Compared with the owner's own TU3 copy running hidden with the trace mod (`tools/recomp_trace_mod`): the same pad
line played in both games. Everything below is RECOVERED (TU3 code) and MEASURED (TU3 recordings) unless it says otherwise.

### 9.1 A stumble's direction was measured against the wrong axis (FIXED)

- AddRunoutAttribs 82BBA4A8 picks the run-out clip by `BipedStartAngle`, the angle from the skater's own forward to the travel
  direction. Its forward is PhysOut Skeleton+0 = the Z row of the effective root (FillPhysOut 82BE20E0..20F8; 0.000 deg off over
  6041 recorded ticks). The port passed the board's sideways axis in ANIMATION space, so the angle followed the compass
  direction the player happened to ride in.
- Dark catches landed in eight directions (clip start angle; the clip then turns the skater by that much):

  | | before | now | TU3 |
  |---|---|---|---|
  | straight landings at 5-8 m/s, any compass direction | -90, -84, -5, 5, 85, 177, 179 deg | 3-5 deg | 3-5 deg |
  | landings riding backwards at 0.4-1.9 m/s | not run | 177 deg | 177 deg (the travel was 178 deg from the forward) |

- A clip far from the travel direction turns the body sideways; past pi/2 the 82D32AA0 check makes it a full bail (request 31).
  That was the "bails even at low speed" of 2026-12-12, which Community Edition had a HOST exception for (never in this repo).

### 9.2 A bail out of a stumble kept the step-up speed (FIXED)

- On foot, TU3 steps up a ledge by turning the whole running speed up at the ledge's top (82D84D38 / 82D85360: 35 deg for a tall
  rise at 6 m/s and more, 50 deg at 2 m/s and less, steeper as the ledge gets close). The mass centre then rises at up to 9 m/s for a few ticks. Both
  games do this, tick for tick the same analyzer outline, candidates and flags at a 0.57 m wall, so it stays.
- BipedGround Fill 82D32F10..F30 publishes PhysOut +36's vector 144 = the walking velocity without its part along the body's up,
  and byte 164 = 1. ProcessInput 82DB4A00..4A28 turns them into Processed944 / 2488 bit 21. WipeoutGround Enter 82D3B748..B768
  is the only reader: 82BE75B0 moves every body part's velocity halfway to it and to within 2 m/s of it. So TU3 throws the
  step-up speed away when a stumble turns into a bail. The port computed both fields and never used them.
- TU3, three bails out of a stumble at that wall (mass centre's upward speed in / one tick later): 8.73 / 1.97, 4.88 / 2.00,
  7.64 / 1.85 m/s. The same wall in the port, flight = how far the body travels before it is picked up:

  | bail out of a stumble at a 0.57 m wall | up, one tick in | rise | flight |
  |---|---|---|---|
  | port before both fixes | 6.1 m/s | 1.89 m | 8.5 m |
  | port with 9.1 alone (two bails) | 6.9 m/s | 2.3-2.5 m | 7.1-9.4 m |
  | port now (two bails) | 1.9-2.2 m/s | 0.18-0.36 m | 3.1-3.6 m |
  | TU3 (three bails) | 1.9-2.0 m/s | 0.19-0.23 m | 3.3-3.9 m |

- Eight random pad scripts, one of plain bails and the trick matrix's dark slide / grind / bank cases (65 bails before, 64 now): old and
  new are the same tick for tick until the first on-foot tick, so bails while riding, landings, grinds and dark slides (21 before,
  20 now) did not change. No bail in them launches.

### 9.3 What TU3 itself does (kept)

- Real bails do not launch: in 21 recorded TU3 bails the body never rose more than 0.26 m, and its energy grew by at most
  0.33 J/kg after the start.
- A stumble that runs into a ledge hops up it (0.8-1.8 m, up to 6.4 m/s) and can bail there. This is the game's own step-up.
- A jump-out (100 -> 501) leaves at 3 m/s upward or more (launch mode 0: max(v, 3), at most v + 3).

### 9.4 Still open

- Not measured in TU3: bails out of grinds, plants and movable objects, a stumble straight into a ledge above 9 m/s, and a
  stumble out of the rolled-off-a-slope air state (200), where the port sets a body tilted 25 deg upright in one tick (seen once;
  Enter 82D30808 matches the listing).
- The Rust port has 9.1's wrong axis too.
