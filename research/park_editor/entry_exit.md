# skate.Park editor: entry, exit, phone entry and the open-world spawner (TU3), research 2026-11-06

Scope: how the editor / spawner is entered (flow messages 121 / 122, the "start spot" ray ring), how it is left (825CB440, flow message 119),
the phone-list conditions and popups, and FE state 55 (open-world spawner). Labels: **R** RECOVERED (read in code / data), **I** INFERRED,
**NF** NOT FOUND. Addresses are TU3 (base 0x82000000, big-endian). IDA copy `research/private/tu3/symbols/sk83_tu3-pe-entry.i64`
(copied from pe-fe); dumps in `research/private/tu3/symbols/pe-entry/run1..run16` (+ helper scripts `dump2.py` `q.py` `fc.py`).
Notation as in fe.md / godhand.md: `E` = state 53 object (statesVector+212), `S` = state 55 object (statesVector+220), `G` = GodHand
(`*(Simulation+0x124)`), `TM` = terrain manager (`*(Simulation+0x120)`), `P1` = `dword_830670A8`, `P2` = `dword_8306707C`,
`C` = cursor sub-object `G+5200`, `J` = (0,1,0), `ws` = `Simulation->mWorkspace.mWorkspace` (16-byte rows).
Attribute keys are 64-bit (hi32:lo32); the hashes in the Hex-Rays text are low words only, the ASM `insrdi` builds the full key.

## 0. Corrections to earlier notes (found while reading)
* The brief / fe.md wrote "attribute class 0x9C71C581 keys 0xDCB447FD / 0xC2D3F551 / 0x80F987BE". Correct (R, ASM 82515A38 + db.big):
  **class** `godhand_camera_start` = `0xDCB447FD9C71C581` (hi:lo); the fallback collection `default` = `0xD7EDBD362D7D2152`;
  the keys passed by the callers are COLLECTION keys: `object_dropper` = `0xF1A085A8C2D3F551` (flow 121, editor), `object_spawner` =
  `0x0E4B664580F987BE` (flow 122, spawner). (The three "keys" were class-hi, collection-lo, collection-lo.)
* `82661128` is `GetPhoneListCanShowPhotographerOption` (R: registration 8265B870 lines 193-199). `GetPhoneListCanResetAllObjectsOption` is
  **82661180** = `826691D0()`. `GetPhoneListCanShowObjectDropperOption` = 82661100 = `82668EB8()` (as before).
* (round 8) 825C5B78 passes **startVec = `P1+0xBF0`** (flow 122's strict ring result), not `(facing.x, 0, facing.z)`: the stack slot `var_E0`
  holds the facing first (0x825C5DAC, read for the heading frame at 0x825C5DB8) and is then overwritten with `lvx P1+0xBF0` (0x825C5DDC /
  0x825C5DE0) before `r7 = &var_E0` reaches G.Enter as a5. With fixedCam that point is the camera's FIXED EYE (section 5.2 / 5.10).
* `G+5860` (set from the world collection by G.Enter) is a camera CEILING (eye.y is clamped DOWN to it when `G+5866 != 0`), not a floor:
  82886500 does `if (eye.y > cam+132) eye.y = cam+132` (R). Values 12 / 25 / 29 / 35 / 45 (section 5.3).
* Flow message **119** = case `'w'` of `StateMainGameFlow::FilterImpl` 8270B3D0 -> state function **82709A90** (sub-state wrapper 8270C800).
  (117 `'u'` = load park 82709C18, 118 `'v'` = 827099F0, 120 `'x'` = save park 8270A278, 121 -> 8270A4B8, 122 -> 8270A5F0.)
* Sim message `0x9A96B5F7` = **cMsgSetSessionMarker**, `0x9A249E13` = **cMsgUnspawnPlayer**, `0x7949DAC1` = **cMsgPinPlayer**,
  `0x4D9828B9` = cMsgSpawnPlayer (hash names read from the `Deliver` / Lua-binding functions, R).

## 1. Function table
| Address | Role | Label |
|---|---|---|
| 826682B0 | phone-list input handler (state 3 = maximised): edit / reset keys | R |
| 82668EB8 | CanShowObjectDropperOption | R |
| 82515278 | park unlock / DLC check for entering the park editor (fills 3 out flags) | R |
| 826691D0 / 82661180 | CanResetAllObjects (skate.Park only) / its native | R |
| 8270B3D0 | StateMainGameFlow::FilterImpl (message -> state) | R |
| 8270A4B8 | flow state for message 121 (enter park editor) | R |
| 8270A5F0 | flow state for message 122 (enter open-world spawner) | R |
| 82515A38 | start-spot search: builds the ray ring, casts, stores `P1+0xBF0` | R |
| 82516250 | direction of ray `idx` of the ring | R (rotation maths verified by reading the quaternion sequence) |
| 825C79E0 | E.OnEnter (vtable 0x82301AE8 slot 3) | R |
| 8288B708 | G.Enter (cursor / camera / volumes / providers) | R |
| 825C5AF8 -> 825C5B20 -> 825C5B78 | S.OnEnter (slot 3): requests screen 6 load, then the real entry | R |
| 825CB440 | E leave (toPause, flow, pop) | R |
| 82511ED8 | posts flow message 119 | R |
| 82709A90 | flow state of message 119 (wait terrain rebuild, pop FE state 53) | R |
| 825C8410 | E.OnLeave (slot 12): pushes FE state 56 when `E+709` | R |
| 82899E08 | PlayerUI::ReceiveSetSessionMarkerMsg (handler of 0x9A96B5F7) | R |
| 8289B6D8 | SessionMarker::SetSessionMarker(matrix, footForward, force, isOnBoard) | R |
| 8286DC78 | writes the park spawn matrix `ws[24..27]` + re-registers location "skatepark_spawnpoint" | R |
| 828661E8 | removes the start-marker piece `TM+0x3B58` | R |
| 8286E308 | validates / snaps the session-marker matrix at editor exit | R (maths), I (purpose) |
| 825C6058 / 825C5EA0 / 825C61F8 | S.OnUpdate / S.OnLeave / S.ReceiveInput (slots 4 / 6 / 10) | R |
| 825C70E0 / 825C6C68 / 825C66D8 | S input, mode 1 (free) / 2 (catalogue) / 3 (manipulate) | R |
| 825C7480 | S.SetMode(mode) | R |
| 825C6548 / 825C6638 | reset-all confirmation popup / its callback | R |
| 825C6458 | object-limit popup | R |
| 82884100 | DMO sim manager: remove all placed DMOs (used by Reset All Objects popup) | R |
| 82883D48 / 82883828 / 828839A0 | DMO sim manager rebuild / spawn one DMO via `ILWCensusMan::SpawnDynamicObject` / remove one | R |
| 82882918 / 82882988 | object provider commit (+0x34) / pick-up copy (+0x30) | R |
| 82510698 / 82510520 | DynamicObjectsBackEnd::SaveData / LoadData | R |
| 82C50BC0 / 82C51140 | LWDynamicObjectLocatorMan::AddLocatorToPersistence / ResetAllLocators | R |

## 2. The start spot (flow state 8270A4B8 -> 82515A38 -> 82516250 -> `P1+0xBF0`)

### 2.1 Flow state 8270A4B8 (message 121, `a2` = phase)
Phase numbers are the `EventType` of `Flow::State` (0 enter, 1 update, 2 no-op, 3 request-exit, 4 leave). R.
```
phase 0 (enter):   this+219 = 0;  GameModule(QueryModule<GameModule>(app->mActiveModule)) byte +0x1E = 1
phase 1 (update):  if (this+219 == 0) { this+219 = 1; return; }          // one frame delay
                   D = Simulation->mWorkspace.mInputMan->vt[+0x10]()      // the UI input device (the local skater)
                   if (D == 0) return;                                    // wait
                   pos    = D->vt[+0x10]()                                // world position (vec4)
                   facing = D->vt[+0x14]()                                // facing vector (vec4), INFERRED "forward"
                   82515A38(P1, pos, facing, /*strict*/0, key = 0xF1A085A8C2D3F551 /*object_dropper*/)   // result ignored
                   FESTATEMGR.PushState(53);  TransitionToExit()
phase 3:           TransitionToExit()
phase 4 (leave):   StateManagerFrontEnd byte +0x82 = 0                   // "editor flow active" flag cleared
```
The phone code sets that byte (`mbSessionMarkerUp + 2`) to 1 before sending the message (826682B0). The start spot is therefore computed
once, immediately before state 53 is pushed; E.OnEnter (825C79E0) consumes it.

### 2.2 Flow state 8270A5F0 (message 122, open world)
```
phase 0:  PinPlayer(1)  // msg 0x7949DAC1, size 0x14, arg byte = 1   (Actor+0x770 bit 0x04000000: no pad intents, ForceBrake = 1; OBJECT_DROPPER.md 2026-11-17 evening)
          FrontEndManager.EnableLoadingTag(true, FE);  FE(+200 obj).flags |= 0x10;  this+216 = 1;  this+212 = 0.0
phase 1:  this+212 += 1/60;  if (this+212 > 4.0) TransitionToExit()          // 4 s timeout
          D = UI input device; if (D != 0 && D.subobj(D+60)->vt[+0x18]() == 0)  {   // device is "ready"
              v = D->vt[+0x18]()   // vec4 (speed squared, INFERRED); if (v.x - 0.0025 > 0) return;   // wait until it is nearly stopped
              ok = 82515A38(P1, D->vt[+0x10](), D->vt[+0x14](), /*strict*/1, key = 0x0E4B664580F987BE /*object_spawner*/)
              if (ok) { this+216 = 0; FE(+200).flags |= 1; PushState(55) }
          }
          TransitionToExit()                                                   // (also when !ok: nothing opens)
phase 3:  TransitionToExit()
phase 4:  if (this+216) { this+216 = 0; PinPlayer(0) }   // msg 0x7949DAC1, arg byte 0
          StateManagerFrontEnd byte +0x82 = 0;  EnableLoadingTag(false, FE);  FE(+200).flags &= ~0x10
```
So the spawner opens only if the skater has stopped (speed^2 <= 0.0025, i.e. speed <= 0.05) within 4 s AND the ring search is "valid" (2.5).

### 2.3 Attribute collection `godhand_camera_start` (R, db.big `data/db/skatercollections`, from `private/mission-data/collections.jsonl`)
Class key `0xDCB447FD9C71C581`. Children inherit every field they do not list from `default`. Field keys (hi:lo), the code reads them with the
full 64-bit key. The names are mine (the db has only hashes): INFERRED from use.
| field key | type | my name | default `D7EDBD362D7D2152` | `object_spawner` `0E4B664580F987BE` | `object_dropper` `F1A085A8C2D3F551` |
|---|---|---|---|---|---|
| F48A43E1CEBC4ABB | u32 | N rings | 3 | **4** | 3 |
| 5CDE819768D17775 | u32 | B rays per ring | 8 | 8 (inh.) | 8 (inh.) |
| 829B7BB1E84CAE44 | bool | extra downward ground cast | false | **true** | false (inh.) |
| 2B8110394F4E2522 | f32 | R, elevation of ring 0 (degrees) | 40.0 | 40.0 | **30.0** |
| 613D0D173D04E69E | f32 | F, elevation limit (degrees; ring N would be F) | 25.0 | **5.0** | **20.0** |
| D0A38AD9A9AD7B07 | f32 | L, ray length (m) | 7.5 | **14.0** | **12.0** |
| B21501222981E319 | f32 | Tm, "clear enough" distance (m); threshold fraction T = Tm / L | 6.7 (6.699999809) | **13.0** | **8.0** |
| 1C32872DD8259F2B | f32 | cast radius and start offset along the ray (m) | 0.5 | 0.5 (inh.) | 0.5 (inh.) |
| FCD096A2DD002B0D | f32 | h, origin height above the skater (m) | 1.0 | 1.0 (inh.) | **2.0** |
| 5D1D23CB5FF56BBF | f32 | length of the downward ground cast (m) | 0.0 | **3.0** | 0.0 (inh.) |
Effective values: editor (object_dropper): N=3, B=8, elevations 30.0 / 26.667 / 23.333 deg, L=12, T=8/12=0.6667, h=2, radius 0.5, no ground cast.
Spawner: N=4, B=8, elevations 40 / 31.25 / 22.5 / 13.75 deg, L=14, T=13/14=0.9286, h=1, ground cast 3.0. Default (fallback if the
requested collection is missing: `FindCollection(class, key) == null -> default`): N=3 (40/35/30 deg), L=7.5, T=6.7/7.5=0.8933, h=1.

### 2.4 82515A38(P1, pos, facing, strict, key) — R (VMX read from ASM; the Hex-Rays text is partly garbled)
```
cfg = FindCollection(class 0xDCB447FD9C71C581, key); if (!cfg) cfg = FindCollection(class, 0xD7EDBD362D7D2152 /*default*/)
base = normalize( (facing.x, 0, facing.z) )     // VectorPermuteConstant<0,5,0,0> + lane-2 insert; if all |lanes| <= 1.1920929e-7 (FLT_EPSILON) base = (1,0,0)
N = cfg.rings; B = cfg.raysPerRing;  extra = cfg.extraCast ? 1 : 0;   count = N*B + extra
batch = Simulation.mWorkspace[+0xBC] (collision-query manager) ->vt[+0x3C](count, 1, 1);  batch->vt[+4]()       // acquire + reset
O = pos + J * cfg.h
for idx in 0 .. N*B-1:
    d     = ringDir(idx, base, cfg)                                   // 82516250, section 2.5
    start = O + d * cfg.radius                                        // 0.5
    end   = O + d * cfg.L
    batch->vt[+0x1C](start, end, <unused>, ignoreId = -1, mask = 3, 0, 0, radius = cfg.radius)   // sphere sweep
if (extra) batch->vt[+0x1C](O, O + (-J)*cfg.downLen, ..., -1, 3, 0, 0, cfg.radius)   // index N*B, straight down from O
batch->vt[+8]();  batch->vt[+0xC]();                                  // execute / wait
T = cfg.Tm / cfg.L;   result = (0,0,0,0)
for i in 0 .. N*B-1:
    r = batch->vt[+0x20](i)                                           // null = no hit at all
    if (r == null):  result = pos + ringDir(i) * cfg.L;  break        // clear ray: end point measured from the SKATER position (not O)
    t = r.fraction  (float at r+0x60);                                // hit fraction along [start,end], 0..1
    if (t > T):      result = r.point (vec4 at r+0);  break           // hit only near the far end = clear enough (point is the hit position, I)
    if (strict == 0 && t > 0.0f)  result = r.point                    // lenient mode: remember the LAST ray with any hit fraction > 0 (no break)
if (extra && batch->vt[+0x20](N*B) == null)  result = (0,0,0,0)       // no ground within 3 m below the origin -> invalid
batch->vt[+0x10]()                                                    // release
P1[0xBF0] = result            // = a1[191] as __vector4  ==  "P1+191*16"
return strict ? (any(|result.xyz| > FLT_EPSILON)) : true
```
Notes: (1) `r+0x60` is a hit FRACTION: the same field is used in 82886500 as `hit = start + (end - start) * t` (R); a null result means no hit.
(2) `r+0` is used as the position (hit point) only here; INFERRED (no other reader found). (3) Mask argument 3 and the ignore id -1 are as called; the
camera code calls the same cast with categories 1 / 3 and with the skater id ignored (`inputMan->vt[+0x20]()`), the ring ignores nobody (-1).
(4) The lenient path (editor, strict=0) can return a point from a ray that mostly hit something; the strict path (spawner) needs a ray that is
(almost) clear AND ground below the skater.
Port: give the port a `cast(start,end,radius)->optional{fraction,point}` callback (world collision, categories terrain|objects); it runs once at entry.

### 2.5 82516250: direction of ray `idx` (R)
```
ring = idx / B;  k = idx % B                                          // divwu; B==0 traps
step = (R - F) / N                                                    // floats, N as float
e    = (R - ring*step) * 0.01745329f                                  // Skater::kInclineAngle 0x8206D110 = 0.0174532924 (deg->rad), e = elevation ABOVE horizontal
yaw  = (6.2831855f / B) * k                                           // 0x820B411C = 2*pi
a    = -base                                                          // direction BEHIND the skater (vxor sign mask)
n    = cross(a, J) = (-a.z, 0, a.x)                                   // horizontal axis (|n| = 1)
d    = rotate(a,  axis n, +e)    // quaternion q = (n*sin(e/2), cos(e/2)), v' = v + 2*cross(q.xyz, cross(q.xyz, v) + q.w*v)  (checked symbolically)
d    = rotate(d,  axis J, +yaw)  // same formula with q = (J*sin(yaw/2), cos(yaw/2))
```
Closed form: `d = Ry(yaw) * ( a * cos(e) + J * sin(e) )` with `Ry(t)(x,y,z) = (x cos t + z sin t, y, -x sin t + z cos t)`. ring 0 = the highest elevation and
the first rays tested; k = 0 points straight behind the skater, k increases counter-clockwise seen from above (right-handed about +Y). The first
ray that passes the clear test wins, so the start spot is normally the spot ~L m behind-and-above the skater (about 5.6 m back and 4.8 m up
for the default 7.5 m, 40 deg).

### 2.6 How E.OnEnter (825C79E0, vtable slot 3) uses it (R)
Order of the relevant steps (non-trivial fields only; E+... = state offsets):
1. Reset E: `+728=0 +716=0 +717=0 +709=0 +708=1 +700=0 +692=0 +696=60 +555=0 +688=0 +732=0 +555=0`; `P1+0xC01 = 0`; `+512=1 +516=2 +520=0 +524=0 +532=0 +718=1`;
   catalogue: if `E+544 != P1+16` (template id changed) and the old / new world collections are not both skate.Park (attribute read by 824FB718) ->
   `E+104/112/120 = 0` + `825D0F98(E+80)`; else `825D1018(E+80)` (clamp indices). `E+544 = P1+16`.
2. `E+480 = Simulation[+0x120]`, `E+484 = E+488 = SIM.ws.mTeleportManager`, `E+492 = Simulation+0x120 field` (cached pointers); AISkaterManager::EnterAiBasedChallenge; NISManager vt calls (stop NIS).
3. Save the skater: `player = inputMan->vt[+0x18](inputMan->vt[+0x20]())`; if non-null: `E+560..623 = 82592A78(player)` (the skater's world matrix, 4 rows from
   `(player+44).vt[+0x14]()->obj+368`) and `E+704 = *(player+1876)` (the skater's FootForward enum, 0/1).
4. Post **cMsgUnspawnPlayer** (0x9A249E13, size 0x10) on the Simulation broadcaster; `82866008(TM)`; `DmoSimManager byte +0x1920 = 1` (spawner sets 0; meaning I).
5. `G.Enter` input values: `pos = D->vt[+0x10]() + (0, 1.0, 0)` where `1.0` is `DEFAULT_DECAY_TIME` (0x8231A844); `volumes` = for each element i of the world
   collection array `0x95C47ACE54C98A6D` (world class `0xBC69C54E6E102D88`, collection key `sGameInfo.worldFile[28]`, 64-bit): the u64 at element+8 (asset ids of trigger volumes);
   `startVec = P1+0xBF0` (the value from 2.4); `matrix = identity rows I,J,K`; `cursorHeight f1 = world field 0xDDCCAD53668817DD`.
   Call: `8288B708(G, &pos, streamFocus=1, &volumes, &startVec(copy of P1+0xBF0), a6 = 1, fixedCam = 0, f1 = cursorHeight, a29 = 1, a31 = &identity3, a33 = 0, a35 = &zero)`.
6. `E+624..687 = ws[0x1F0/4]->vt[+8](out, locationMgr, &ws+0x1C0 /*"skatepark_spawnpoint" name*/, 0)` = the current spawn-location matrix (used on leave).
7. Challenge branch (`VisualTransitionMan[13].userCallback->vt[+0xC]() != 0`): `E+719 = 1; E+536 = -1 (all input filters blocked); G+6000 = -1`; if the challenge attribute
   `0x17D8F0E3E507C280` (bool; true only for tut_skpk_02) is false `G+5712.. |= 1` (`C+512`, the item providers the cursor skips while nothing is held, read at 82887BC4: bit 0 = loose props); options from `P2+0x28C/0x290` OR 0xC0. Non-challenge branch: FE flags `+24 |= 1`; creates the START MARKER piece:
   `TM+0x3B58 = AddPiece(828662B8)(TM, assetId = *(u64)(Simulation+0x110+0xD0) /*static "Spawner" piece*/, matrix = ws[24..27] (4 rows, the park start matrix), pos = unk_830BD5C0, 0)`,
   clears bit 2 of `piece+0xE8` on every piece of the manager, `828671C0(TM)`; options `G+6060 = P2+0x28C (u32) | 0xC0 (snap + collision on)`, `G+6064 = P2+0x290`.
8. `(*(E vtable + 0x38))(E, 103, 0)` = show screen 103 (objectdropper movie).

### 2.7 G.Enter 8288B708 (R) — what the start spot becomes
```
G.Enter(G, pos, streamFocus, volumes, startVec, a6, cursorHeight(f1), a9 fixedCam, a29, a31 matrix*, a33 leash, a35 anchor)
 if (volumes) 82885B30(G+0x20, volumes)                 // load park volume boxes
 82887F38(C, pos)                                       // first cursor position: set; if outside the volumes -> nearest valid point (margin 0.0001)
 G+5568..5599 = a31 rows (3 vec4)                       // initial camera heading frame
 if (a33) { C+112 = *a35 (leash anchor); G+5328 = 1 } else G+5328 = 0
 82886 3A0(camera init at G+5728)                       // dist = target = 20, pitch delta -20 deg, ... (godhand.md 5)
 v = *startVec
 if (all |v.xyz| <= FLT_EPSILON)  v = pos + (8, 8, 0)    // note: kDMOAvoidanceNavModifier_influenceradius 0x82099250 = 8.0, z = 0  (no start spot found)
 if (volumes non-empty && !82885C90(vol, startVec, extents(-0.6,-0.6,-0.6)))  v = 82885E80(vol, startVec, margin 0.6)   // nearest point inside; NOTE: tests the ORIGINAL startVec, so with an all-zero startVec this yields the point nearest to the world origin (I, quirk)
 G+5808 (camera "eye/focus" wAxis) = v;  82886B78(camera) (fixed look-at);  G+5840 = G+5844 = 0 (camera deltas)
 G+5864 = a9 (fixed camera);  G+5860 = f1;  G+5866 = a6
 if (a9 == 0) 82887E88(C, &v, 0)                        // CURSOR POSITION := v (the start spot)
 providers[0..2]->vt[+8](a29)                           // activate item providers (object provider -> 82883D48(DmoMgr, 1, a29, 1); terrain: 8286DB40; group: nop)
 G+6000 = 0; 8288C088(G); sim mailbox mutex dance (mailbox +32 --, +41 = 1);  G+6013 = 1 (active), G+6012 = 0
 8288F498(G+5968, a35)  // telemetry object ("TelemetryInfo", copies world name + "%d,%d")
 G+6076 = streamFocus; if (streamFocus) cGameAssetManager::MoveStreamFocus-style call 824786F0(1, 255)
```
So: in the park editor the CURSOR starts at the ring result (or `pos + (8,8,0)` when none) and the camera orbits it at distance 20.
`G+5860` (world field `DDCCAD53668817DD`) caps the camera eye height (section 0).

## 3. Leaving the editor (825CB440, message 119, 82709A90)

### 3.1 Callers and arguments
`825CB440(E, toPause, flow, pop)`: callers 825C8278 (quick menu / challenge exits), 825C9118 (speech-ended path: `(E,0,0,1)`), 825C9498 (retry popup yes: `(E,0,0,1)` then
`cActivityManager::RestartMainChallenge`), 825CBB18 (free cam): B = `(E,0,1,1)`, Start (when no challenge) = `(E,1,1,1)`. Sound 0x90D2BCB8 first.
Wait: the register order is (a1=E, a2=toPause byte -> `E+709`, a3=flow, a4=pop).

### 3.2 Sequence (R)
```
GlobalFEPlaySound(0x90D2BCB8);  E+709 = toPause;  E+52 = 1;   FEM(+0x134 obj): if (*obj != 1) obj[1] = 1
if (E+68 != 0 /*a mode is active*/) {                // leave the active mode exactly like 825CC4F8 does
    E+712 = 0;
    switch (E+68 - 1) {
      case 0 (free cam): G.8288DBC8(1,0); G.8288DB00(0); G+0x174D = 0; G+0x16E8-ish byte = 0; 825D10A8(E+80);  TM+0x3BA4 = 1; E+712 = 300
      case 1 (catalog):  E+712 = 0; E+532 = 0; E+516 = 2; G.8288B6A0(tuning 0x2D7D2152 default)
      case 2 (manipulate): tuning default; G.82889DA0 / 82889E38 (cancel selection box); E+732 = 0
      case 3,4: E+712 = 300;  case 5,6: EnableLoadingTag(false,128);  case 7: tuning default;  default: tuning default
    }
    E+68 = 0;  G.SetMode(0);  825C9580(E)             // re-apply input lock flags
}
EnableLoadingTag(true, FE);  if (E+500 == 0) { E+496 = 0; E+404 = E+400 }        // clear the clipboard count
challenge = VisualTransitionMan[13].userCallback->vt[+0xC]()
mtx: (see 3.3)
G.Leave 8288B9E8(G)               // G+6013 = 0 (inactive), 6072 = 0, providers' vt[+0x10], 82887DB8(C), 8288DB00(0), stream focus off (824786F0(0,255)), G+52 = G+48 (volumes cleared)
E+536 (u64) = 0;  G+0x1770 = 0
post cMsgSetSessionMarker (0x9A96B5F7, size 0x60): matrix E+624 (4 rows at msg+16), word at msg+80 = E+704 (FootForward), byte msg+84 = 1
GameModule(app->mActiveModule, GetType()==6) byte +0x1E = 0;   E+736 = 1
if (flow)  82511ED8()          // flow message 119
else if (pop) PopState()
```

### 3.3 Where the matrix `E+624` comes from (R) — this is the "camera restore / skater placement"
* **Non-challenge (skate.Park free editing)** — the park's start and the session marker are rewritten:
  1. `M0 = OrthoNormalizeRotation( *(Matrix44Affine*)(*(u32*)(TM+0x3B58)) )` — the current matrix of the START MARKER PIECE (the static "Spawner" piece the
     user may have moved; created at OnEnter, 2.6 step 7).
  2. `8286DC78(ws, M0)`: `ws[24..27] = M0` (the park spawn matrix, `workspace +384..447`; saved in the park block as P+80..143);
     `cLocationManager::RemoveNonStreamedLocation("skatepark_spawnpoint")` (name at `ws+448`, string 0x821813D4);
     for the six local offset matrices `ws[0..23]` (six 64-byte matrices at `ws+0 .. +0x17F`, spawn slots around the point): `L_i' = OrthoNormalize(L_i * M0)`;
     `AddNonStreamedLocation("skatepark_spawnpoint", &six)`. So the editor start matrix IS written on every leave in a non-challenge park (whether or not the piece moved).
  3. `828661E8(TM)`: removes the marker piece from the manager's hash (`piece+148` key), frees it unless flag `piece+192`, `TM+0x3B58 = 0`, `828671C0`.
  4. `V = ws[0x1F0/4]->vt[+8](out, locMgr, ws+0x1C0, 0)` = the spawn location matrix just written.
  5. Candidate matrix `M` (rows): `X = cross(J, Fflat) = (F.z, 0, -F.x)`, `Y = J`, `Z = Fflat = G+5824` (the camera's flat forward, unit), `W = G+5296` (the cursor position `C+96`).
  6. `ok = 8286E308(M, camFwd = G+5792, volumes = G+0x20)`:
     * one sphere sweep (radius 0.4, mask 3, acquire args (1, 11, 1)) from `M.W` along `camFwd * 200`; no hit -> `ok = 0`; hit surface type `((res+100)>>7)&0x1F` in {6, 9} -> `ok = 0`;
       otherwise `M.W = start + (end-start) * t` (the hit point) and, if the point is inside the volumes (82885C90, or the volume list is empty),
     * two downward sweeps (20 m, radius 0.05, masks 1 and 2, acquire args (2, 8, 1)) from the hit point: `r1`, `r2`;
       `ok = (r1 != null && r2 != null) ? (r1.t < r2.t && r1.t > 0.1) : (r1 == null && r2 == null)`; (`r1 != null, r2 == null` -> 0; `r1 == null, r2 != null` -> 0).
       (So ok = open air above ground, or the standard ground / underside layering.) I (purpose): "drop the player where the editor looked".
  7. `if (!ok) M = V` (the spawn location).  `P2+0x28C = G+0x17AC (flags u32); P2+0x290 = G+0x17B0 (cursor speed float)` (the editor options persist to the profile).
  `E+624 = M` is what the SetSessionMarker message carries.
* **Challenge active (tutorial / scripted)**: `E+624 = V` (the location matrix of `ws+0x1C0`); then if the challenge collection attribute
  `0x2995EDD8B9A656CC` (tLocationID in the local data; reached through `challenge->+0x18 -> **`; the park lessons' and DIY Skate Park's spawn points, `research/CAREER_STORY.md` 66) is non-zero, `E+624 = dataSys->GetLocationMatrix(id)` (`dword_83083BCC->mDataSysMan` vt call, the
  same call 82511828 uses with `ws[122]`); the park start matrix is NOT rewritten and `P2` is not updated. (The G cursor matrix is not used.)

### 3.4 What happens to the skater (R / NF)
* Enter: skater unspawned (cMsgUnspawnPlayer 0x9A249E13 posted in 825C79E0, both branches; `PlayerUI::ReceiveUnspawnMsg` 828997D0 -> `ICommandProxy::DoCommand(Command(PlayerUnSpawnData))`).
  In the spawner (S) the skater is NOT unspawned: it is paused (`app+0x98 object`, vt+0x4C in 825C5B78) and pinned (flow 122, cMsgPinPlayer).
* Leave: `cMsgSetSessionMarker` -> `PlayerUI::ReceiveSetSessionMarkerMsg` (82899E08): `if (mSessionMarker) mSessionMarker->SetSessionMarker(msg.matrix, msg.fFootForward, force = 1, isOnBoard = 1)`
  (vtable slot mis-named `AddDynamicObjectLocatorToSessionMarker`; the real body is 8289B6D8: copies the matrix to `SessionMarker+0x540`, footForward to `+0x544 (1361*4)`, `+5452 = isOnBoard`, `+5448 = 1`).
  With `force = 1` `VerifyPosition` (82BFAFF0 checks / no-skate zones, 8289B7E8) is skipped.
* NOT FOUND: the call that re-creates / places the skater afterwards. The exit flow (message 119, 3.5) only waits for the loading screen and the terrain rebuild and pops FE state 53;
  E.OnLeave calls `app+0x98 -> vt[+0x60](2)` (INFERRED "return control to gameplay"). Respawn is done by `PlayerUI::Update` (82898920) when `this+197 != 0 && mSpawner->IsSpawnerReady()` ->
  `PlayerUI::ResetPlayer` (8289A5E8: spawn at location key `this+200` (-1 = last location / bread-crumb), then session marker cleared and re-set to the spawn matrix, then message 0xF90E4922 is posted): `this+197` is set by the virtual
  `PlayerUI::OnReset(&locationKey, lastPlayerIndex)` (8289A468; data ref 0x8234EEE0, i.e. a vtable slot). I could not find which event calls `OnReset` after the editor. The practical effect for the port:
  after the editor the skater is (re)spawned at the session marker `E+624` (= new park spawn matrix when the editor view-ray test fails, else the spot under the editor view).

### 3.5 Flow message 119 (82511ED8 -> 8270B3D0 `'w'` -> 82709A90)
`82511ED8`: allocates a 12-byte StateMessage (vtable of `StateMessage_FE_GetGameInviteDetails`, generic), `msg+8 = 119`, `Flow::Manager::SendMessage`.
`82709A90(a1, phase)` (R):
```
phase 0: this+217 = this+218 = 0;  TM+0x3B08 = 1 ("terrain busy");  828671C0(TM);  (Simulation.ws[+0xBC])->vt[+0x20]()->vt[+0x14]();  TM+0x3B5C = 1 (pending rebuild flag; HIBYTE of TM[1899].TestFor...)
phase 1: if (!this+217) { if (StateLoading::IsLoadingScreenReady(FEM[+..]) && TM+0x3B5C == 0) this+217 = 1; }
         else if (this+218) { if (825D5E90(loadingScreenObj)) { PopState();  TransitionToExit(); } }       // FE state 53 popped here (E.OnLeave runs)
         else { loadingObj.flags |= 0x40; if (loadingObj.f12 < 1.0 && (loadingObj.b2 == 0 || loadingObj.d4 == 6)) loadingObj.f16 = 0.04; this+218 = 1; }   // start the fade
phase 3: if (TM+0x3B5C == 0) TransitionToExit()
```
`TM+0x3B5C` is the terrain-rebuild-pending byte (set in phase 0; cleared by the SkateParkView / collision rebuild, see collision_bake.md). The sub-state wrapper 8270C800 maps phases (2 -> 8270C890, 3 -> exit, 0/4 -> `this+47 = (phase == 0)`).
E.OnLeave 825C8410 (run by that PopState): `FEM(+0x134)->+8 = 1; E+52 = 0; if (E+709) { E+709 = 0; PushState(56) /*pause menu, Start*/ }; app+0x98->vt[+0x60](2); unload screen 6 (825E6BF8(FEM+8obj, 6, 0))`.
Start therefore = `825CB440(E, 1, 1, 1)` -> message 119 -> state 53 popped -> OnLeave pushes **FE state 56**.

### 3.6 The respawn after the editor (resolved)
Research 2026-11-06, IDA copy `research/private/tu3/symbols/sk83_tu3-pe-respawn.i64`, dumps `research/private/tu3/symbols/pe-respawn/q1..q26`
(scripts `pe-respawn/r.py`, `pe-respawn/c2.py`). This resolves the NF in 3.4 and open item 6.1. In short: the skater is **deleted** on enter and a
**new on-board skater is created** by the editor's own leave handler through **cMsgSpawnPlayerAtPosition** at the matrix `E+624`. The path does not use
`PlayerUI::OnReset` / `ResetPlayer`, a location key, or the bread-crumb.

**Corrections to 3.4 / 3.5 (R)**
* `0x8234EEE0` is a `.pdata` (exception-table) record, not a vtable slot (the records at 0x8234EE18.. pair each PlayerUI function with a `0x4000xxxx` length word).
  The PlayerUI vtable is **0x82315980** (stored by the ctor 82897828 at 82897844): +0x0C Update 82898920, +0x10 ReloadAttributeData 8289A770,
  **+0x14 OnReset 8289A468**, +0x18 8289A5A0, +0x1C GetSubmitFlags 8289A7A0. ResetPlayer 8289A5E8 is not virtual (its only call is 82898CE0 in Update).
* The only call through slot +0x14 is in **`GameModule::ResetGame(newGame, useLocationSpawner, seed)` 826D7070** at 826D74C0, right after ResetGame
  creates a new PlayerUI (GameModule+0x10; GameModule+0x14 = session marker, created again when `newGame`):
  `ui->OnReset(&key, lastIdx)` with `key = useLocationSpawner ? GetHashValue32(sGameInfo.worldFile+44) : -1` and
  `lastIdx = (oldUI != 0 && !useLocationSpawner) ? oldUI->vt[+8]() : -1`. ResetGame's callers are 826D8A28 and 826D9AC0 (game-module load paths),
  `GameModule::GameUnload` 826DA0D8, 826DA6C8, 826E7120 (x2) and 826EC690 (network-game flows), 827057A8 and 82708390 (Flow loading / back to single player).
  None of them is on the editor path, so `PlayerUI+197` is never set by the editor.
* The FE slot that PopState runs is **+0x18**. `ExecutePopState` 82D09DE0 calls `82D09848(mgr, poppedId)`, which calls `state->vt[+0x18]()` and then
  the state's screen `(state+56)->vt[+0xC]` if `state+48 != 0`, else `vt[+8]`. In E's vtable 0x82301AE8 slot +0x18 is **825C8278** (the spawner S has
  S.OnLeave 825C5EA0 in the same slot). So **825C8278 is the real E.OnLeave**. 825C8410, which 3.5 calls "E.OnLeave", is entry 0x82301B58 = slot
  +0x70 of the same primary vtable (the secondary vtable starts at 0x82301B70). No `vt[+0x70]` call was found in 825D0000..82610000 or
  82D00000..82D20000, so what runs 825C8410 (the FE state 56 push, `app+0x98 vt[+0x60](2)`) is still NF.
* E's input slot +0x28 is 825C8D38 (S has S.ReceiveInput 825C61F8 there).

**What happens to the skater on enter (R).** 825C79E0 first saves the skater: `E+560..623` = its world matrix (82592A78) and `E+704` = `*(actor+0x754)`
(FootForward). It then posts cMsgUnspawnPlayer. `PlayerUI::ReceiveUnspawnMsg` 828997D0 builds a Command of **type 4**
(`Command(PlayerUnSpawnData)` 8266FA58: data `{u32 playerIndex, u8 0}`), and `SkaterManager::OnCommand` 82597A70 case 4 runs `DestroyPlayer(idx)`
825989C0. That removes the Actor from `mSkaterList` and from the command manager, calls `UpdateLocalPlayer`, notifies the ISkaterObserver list, then
calls `actor->vt[+8]()` and `actor->vt[0](1)` (the deleting destructor). The flag byte is 0, so case 4's extra step (message 0xAE2B908E and the census
delay) is skipped. **Nothing is kept or hidden:** while the editor is open there is no skater actor at all. Only `E+560`, `E+704` and the session marker
survive. (The spawner S instead pauses and pins the skater, 3.4.)

**The message (R).** `0x04AE9407` = **cMsgSpawnPlayerAtPosition**: Hermes static record at 0x822F18C4 (name pointer 0x822F18A8 = "cMsgSpawnPlayerAtPosition"),
`Deliver` 8238E0C0. Size 0x50; `+0x10..+0x4F` = a Matrix44Affine (rows X, Y, Z, W). It is posted only by 825C8278 (E.OnLeave), 825C91F8 (the challenge
popup) and the Lua binding 823ACED8. The PlayerUI ctor registers handler **82899730** for it (82897AA8..82897ACC).

**Chain from the button to the new skater (R)**, for B (825CBB18 -> `825CB440(E,0,1,1)`) and Start (`825CB440(E,1,1,1)`):
1. **825CB440**, at the button press (3.2):
   * computes `E+624 = M` (3.3);
   * posts cMsgSetSessionMarker (`M`, FootForward `E+704`, byte msg+84 = 1) -> 82899E08 -> `SessionMarker::SetSessionMarker(M, E+704, force 1, onBoard 1)`;
   * `EnableLoadingTag(true, FE)`, then `E+736 = 1`;
   * 82511ED8 posts flow message 119.
2. **82709A90** (flow 119). Phase 0 starts the terrain rebuild (`TM+0x3B08 = 1`, `TM+0x3B5C = 1`). Phase 1 then runs once per frame:
   * (a) It waits for `StateLoading::IsLoadingScreenReady(FEM+0x134 object)` and `TM+0x3B5C == 0`, then sets `+217 = 1`.
     `TM+0x3B5C` is cleared in 82865E68 (called from SimUpdate1 82859E70): it runs `82865F40(TM)` once `ws+0xBC` (the physics world of 2.4; Hex-Rays
     names it mFaceAnimDatabaseManager) `->vt[+0x20]()->vt[+0x18]()` returns true.
   * (b) On the next frame it arms the overlay `O = FEM+0x130`: `O+0x14 |= 0x40`. If `O+0xC < 1.0` and (`byte O+2 == 0` or `dword O+4 == 6`), it sets
     `O+0x10 = 0.04` (`kLandingLandPoseBlendDelta`). It sets `+218 = 1`.
   * (c) Each frame after that it checks `825D5E90(O)`, which returns true only when the float `O+0xC >= 1.0`. When it does: `PopState()` and `TransitionToExit()`.
3. **PopState -> 82D09848 -> E.OnLeave 825C8278** (R, ASM 825C8278..825C840C):
   ```
   if (E+736 == 0) 825CB440(E, 0, 0, 0)    // leave sequence not run yet (a pop from elsewhere): marker message + G.Leave, no flow, no pop
   X = Simulation+0x110 (Hex-Rays "mTeleportManager"): lock X; X+0x20 (u64) = 0; 82893288(X+0x2C); X+0x2C = X+0x30 = X+0x2C; X+0x34 = 0; X+0x28 = 1; unlock;
       X+0xC4 = X+0xC0; 8287FE88(X); 82880708(X)          // the same two resets S.OnLeave 825C5EA0 does
   AISkaterManager byte +0x262 = 1
   N = Simulation+0xD4 (Hex-Rays "mNISMan"): N->vt[+0x30](1);  byte (N + 0xC091) |= 0x40
   E+552 = 1;  E+718 = 1
   post cMsgSpawnPlayerAtPosition (0x04AE9407, size 0x50, matrix = E+624..E+687) on the Simulation broadcaster
   FrontEndManager::EnableLoadingTag(false, 1 /*FE*/)
   E->vt[+0x3C](E, 0)                        // 82D09470: E+48 = 0 (screen closes through vt[+8]), E+16 = 4
   ```
4. **PlayerUI handler 82899730** builds `Command(PlayerSpawnData{u32 index = PlayerUI+4, matrix = msg+0x10})` (8266F9D0: type 3; the matrix is written
   at data+16) and passes it to `PlayerUI+0xC (mProxy)->vt[+8]` (DoCommand).
5. **`SkaterManager::OnCommand` case 3**:
   * `m = AdjustSpawnPosition(matrix)` (82598428): a sweep from `W + (0, 0.75, 0)` to `W - (0, 500, 0)`; on a hit, `W = hit + (0, 0.15, 0)`. Rows X/Y/Z are
     kept. Constants are in SESSION_MARKER.md.
   * `DestroyPlayer(idx)`: a no-op here, because the skater is already gone.
   * `SpawnPlayer(idx, m)` 82598748: allocates a new 0x780-byte "Actor" and runs `Actor::Actor(m, idx, FLAG_Simulation, ...)` 82590DC0, then `Reload`, adds
     it to `mSkaterList` and the command manager, and calls `InitPlayer` 82598B30. InitPlayer loads `state/ActionGraph_OnBoard.xml` and
     `state/MotionGraph_OnBoard.xml` and notifies the observers.
   * `UpdateLocalPlayer`.

**Location / matrix used (R).** The skater is placed at **`E+624`**, the same matrix the session marker gets, snapped to the ground by AdjustSpawnPosition.
`E+624` is built in 3.3:
* Non-challenge (free skate.Park editing): the frame in front of the editor camera when 8286E308 accepts it. The rows are `X = (F.z, 0, -F.x)`, `Y = J`,
  `Z = F` = the camera's flat forward `G+5824`, and `W` = the hit point of the 200 m camera-forward sweep from the cursor `C+96`. If 8286E308 rejects it,
  `E+624 = V`, the freshly re-registered **`skatepark_spawnpoint`** location (`ws+0x1C0`, i.e. the moved start-marker piece).
* Challenge: `V`, or the challenge attribute location id's matrix.

It is never a location key, the bread-crumb (`PlayerUI::mLastLocation` / `-1`) or the skater's pre-editor matrix `E+560`. The session marker keeps the
unsnapped `M`.

**On board / stance.**
* **On board (R).** This is the same command type 3 path as the initial world spawn: a fresh Actor with the on-board graphs. Per HANDOFF.md (initial-spawn
  note) and SESSION_MARKER.md this path puts the board root at the ground hit + 0.15 m in state 100 (Skeleton::Reload -> ResetSkeleton), with no 702
  teleport state, no +0.1 m and no drop.
* **FootForward = 0 (R).** `Actor::Actor` stores 0 at `Actor+0x754` (82590F68), the field that E+704 copied on enter. Case 3 never calls
  `Actor::SpawnFootForwardStance` 82592C08: only teleport case 5, `TeleportSomewhereAppropriate` 82592518 and Lua `SpawnSkaterRegular` do. So the
  respawned skater does **not** get the pre-editor E+704 back; only the session marker keeps E+704.
* `PlayerUI+0xC0`, set by cMsgSetSpawnStance 0x8BAC4885 (handler 82899EC8: `PlayerUI+0xC0 = msg+0x10`), is used only by ResetPlayer, not on this path.
* Heading: the rows of `m` (I: the skater faces `Z` = the editor camera's flat forward). Speed: zero, since it is a new actor (I).

**Delay / fade.**
* R: the spawn message is posted in the frame of the pop. That frame comes after the terrain rebuild has finished **and** the overlay value `O+0xC` has
  reached 1.0. Its rate is 0.04 per update, so about 25 FE updates (~0.42 s at 60 Hz) from 0 (I: the units).
* I: the PlayerSpawnData command runs on the simulation side (the next sim tick).
* R: E.OnLeave clears the FE loading tag in the same call, so the overlay is released right after the skater is requested. NF: the fade-out rate.
* R: there is no TV static (cMsgTeleportEffectAmount) and no 702 teleport state.

**Other exits (R)**
* Pop-only exits `825CB440(E,0,0,1)` (825C9118, the speech-ended popup "yes"; 825C9498, retry "yes") pop at once (825CBB08). E.OnLeave then posts the same
  spawn at `E+624` with no flow 119 and no terrain wait. 825C9498 then calls `cActivityManager::RestartMainChallenge` (the challenge restart decides the
  final spot). 825C9118 also sends message 0x85DA01E5 to `VisualTransitionMan[2]` first.
* Challenge Start popup 825C91F8, opened from E.ReceiveInput 825C8D38 with the texts `ID_START_HUB_RESTART_CHALLENGE` / `ID_START_HUB_QUIT_CHALLENGE`.
  It posts cMsgSpawnPlayerAtPosition with **`E+560`**, so the skater reappears at its pre-editor spot behind the popup.
  * Its callback 825C9350: option 0 opens a confirm popup (callback 825C9498), option 1 runs 825C9000 (a popup with callback 825C9118), and any other value
    posts cMsgUnspawnPlayer (back to editing).
  * The "no" branches of 825C9498 and 825C9118 also post cMsgUnspawnPlayer.

**Port.**
* On enter, delete the skater; keep only `E+560` and `E+704`.
* On leave, after the terrain rebuild and the fade-in reach 1.0, create a **new** on-board skater:
  * matrix `AdjustSpawnPosition(E+624)`: the 0.75 m-up / 500 m-down sweep, then +0.15 m;
  * his natural stance: case 3 asks for none. The port goes through the respawn reply, which needs a leading foot, so it passes
    `natural_checkpoint_stance()` (1 regular, 0 goofy). It passed the ctor's 0 until 2026-12-23, and a regular skater came out goofy;
  * state 100;
  * zero velocity.
* The session marker = `E+624` (unsnapped), `E+704`, onBoard. The port has no `Actor+0x754` to keep: his natural stance there too.

## 4. Phone list entry conditions (R)

### 4.1 82668EB8 `CanShowObjectDropperOption` (returns bool; native `GetPhoneListCanShowObjectDropperOption` 82661100)
```
if (VisualTransitionMan[21].transitionType->byte+16 != 0) return false;      // photo / camera transition active
if (dword_830854B8->ChaseIsOn()) return false;                                // chase running
gm = QueryModule<GameModule>(app->mActiveModule); if (gm && gm->subobj(+..)->vt[+8]() != 0) return false;   // game-module sub-object busy flag
if (!825D18A0()) return false;     // catalogue non-empty: CM super categories (>=1), sub categories(0) != 0, items(0,0) != 0, and NISManager vt[3] ... (NIS not busy)
inChallengeMode = (sGameInfo.gameMode == 1)     // (cntlzw(gameMode - 1) test)
challenge = VisualTransitionMan[13].userCallback->vt[+0x10]()
if (gameMode == GM_OnlineChallenge || gameMode == GM_OnlineFreeSkate) return false;
if (!inChallengeMode) return true;
if (challenge != 0) { c = VisualTransitionMan[18].userCallback ->..->vt[+0x10]() ; if (c) { attr = c.collection(+0x14)[0]; if (attr 0E2592003EC8C297 EnableObjectDropper != 0) return !(presentation object byte +13 /*Disable/EnableObjectDropper*/); } return false; }
if (the career is on) return 827CE400();   else return true;   // the dump misnames both (it is the progression manager): 827CE400 = CCF0003 owned, or film_skpk_univ_01 completed
```
(R for the structure; the meaning of `gameMode == 1` is I: the career / free-skate mode.) `DisableObjectDropper` / `EnableObjectDropper` flow-script commands set the `+13` byte.

### 4.2 Phone input 826682B0 (a2 = key mask; only `this+16 != 0`; state `this+52 == 3` = maximised)
* mask `64` (the edit entry): `if (82668EB8() == 0) { if (82669090()) cycle camera ("Swap Camera", multi-local-player only) ; return 1 }`; else sound 0xF338B735, `82668998(this)` (close phone: `this+52 = 2`, resets FE), then
  * world is NOT a skate.Park (`82511168(sGameInfo.worldFile[32]) == 0`, i.e. world attribute false): `FEStateMgr byte +0x82 = 1` and flow message **122** (spawner);
  * skate.Park: `c = VisualTransitionMan[13].userCallback->vt[+0xC]()` (challenge active); `ok = 82515278(P1, &needDlcDl, &needProg, &canBuy)`; if `ok || c != 0`: byte +0x82 = 1 and flow message **121** (editor).
    Else popups (OpenPopup(template, userData, selectCb, updateCb, priority)):
    `needProg(a3) != 0` -> **0xBE** (no callback); else `a2 != 0` -> **0xBD** (select callback 826681B0: YES -> `PushState(19)`, the store state); else `canBuy(a4) != 0` -> **0xBC** (select 826681E0: YES -> flow message "CCF0003"/"ph_prg", store);
    else -> **0xBF**.
* mask `256` (Y): `if (826691D0())` sound 0xF338B735, close phone, `dword_830854A8->GetLocatorMan_2()->ResetAllLocators()` (82C51140: every dynamic-object locator is reset to its initial stream transform, passive KD-tree rebuilt). No confirmation.
* mask `8` (A?) closes the phone (82668998); `0x8000` / `0x4000` = music next / previous (8249C078).
* In a photo transition (`VTM[21]+16`) mask 64 sends the camera to `"anywhere_photo"` instead (82D4F2A8).
* `826691D0` = `82511168(sGameInfo.worldFile[32])` (world is a skate.Park) AND `sGameInfo.locationName[27] == 0` AND gameMode not OnlineChallenge / OnlineFreeSkate. It is also the native `GetPhoneListCanResetAllObjectsOption` (82661180).
  So `ID_PHONELIST_RESET_ALL_OBJECTS` (Y) exists only inside a skate.Park; in the open world Reset All Objects is the Back button popup of the spawner (section 5).

### 4.3 82515278 (P1, &r0, &r1, &r2) — can the player edit this park? (R structure, I names)
```
*r0 = 0; *r1 = 0; *r2 = 1; result = 1; unlocks = dword_83067074
if (P1[41] /*count at P1+164*/ != 0)  for each code in the rbtree P1+148 (the park's DLC / unlock code set, built by 82514DC8):
    if (!82503AE0(unlocks, category 7, code, 1)) {                       // UnlockablesBackEndCore::FindUnlockable(7, code, fromDLC)  -> not owned
        result = 0
        dlcAvail = 82503E10(7, code, 1) != 0                              // an entry exists in the unlock collection class 0x87E77DA7 (-2014872153), field 0x9F596243 -> pack info
        locked   = 825041F8(7, code) != 0                                 // locked by progression / promo
        if (locked) *r2 = 0
        *r0 |= (dlcAvail && !locked);                                     // downloadable pack missing
        *r1 |= (FNV1(code string) == FNV1(name of collection class 0x43B270A5FBACB65D key 0xB61E4BF4 /*82510B18*/))   // the missing code is the required promo pack ("DRPEPPER")
    }
code2 = P1[43] (P1+172);  if (code2 && !82503AE0(unlocks, 9, code2, 1)) { *r0 |= (82503E10(9,..) && !825041F8(9,..)); if (825041F8(9, code2)) *r2 = 0; result = 0 }
return result
```
(`FNV1` = basis 0x811C9DC5, `h = h*0x01000193 ^ c`.) The phone rule: edit allowed when `result != 0 || challenge`.

### 4.4 Popup templates (R; `FrontEndManager::OpenPopup` 825DECD8 reads the 14-dword record at `0x83028050 + template*0x38`: +0 style, +4 title, +8 text, +0xC cancellable byte, +0x10 numOptions, +0x14 default, +0x18.. options; all `snprintf("%s")`)
| id | title | text | options | default / cancel |
|---|---|---|---|---|
| 0xB8 | ID_ERROR_SKATE_PARK | ID_SKATEPARK_DLC_LOCKED | ID_COMMON_YES, ID_COMMON_NO | 0 / no |
| 0xB9 | ID_ERROR_SKATE_PARK | ID_SKATEPARK_DLC_LOCKEDONLOAD | ID_COMMON_OK | 0 / no |
| 0xBA | ID_ERROR_SKATE_PARK | ID_SKATEPARK_NEWPARK_PROGRESSION_LOCKED | YES, NO | 0 / no |
| 0xBB | ID_ERROR_SKATE_PARK | ID_SKATEPARK_NEWPARK_BUYTHEDLC | YES, NO | 0 / no |
| **0xBC** | ID_ERROR_SKATE_PARK | ID_SKATEPARK_PROGRESSION_LOCKED | YES, NO | 0 / no |
| **0xBD** | ID_ERROR_SKATE_PARK | ID_SKATEPARK_BUYTHEDLC | YES, NO | 0 / no |
| **0xBE** | ID_ERROR_SKATE_PARK | ID_SKATEPARK_DRPEPPERLOCK | ID_COMMON_OK | 0 / no |
| **0xBF** | ID_ERROR_SKATE_PARK | ID_SKATEPARK_DLCPROGRESSIONLOCK | ID_COMMON_OK | 0 / no |
| 0xC0 | ID_ERROR_SKATE_PARK | ID_SKATEPARK_ASSET_PROGRESSION_LOCKED | YES, NO | 0 / no |
| 0xC1 | ID_ERROR_SKATE_PARK | ID_SKATEPARK_ASSET_DLC_LOCKED | YES, NO | 0 / no |
| 0xC2 | ID_ERROR_SKATE_PARK | ID_SKATEPARK_DRPEPPERLOCKEDASSET | ID_COMMON_OK | 0 / no |
Table addresses: 0xBC @ 0x8302A970, 0xBD @ 0x8302A9A8, 0xBE @ 0x8302A9E0, 0xBF @ 0x8302AA18 (stride 0x38). The English strings were not found in
`localization-english.json` by the FNV hashes I tried (NF; the keys of that file are other hashes).

## 5. FE state 55: the open-world spawner

### 5.1 Object, vtable 0x82301A58, entry
| slot | address | role |
|---|---|---|
| +0x0C OnEnter | 825C5AF8 (no IDA function; 12 bytes) | `S+90 = 1`; `FrontEndManager(+0x130 obj) LoadScreen(825E6B30)(6, callback 825C5B20, 0)`; the callback `825C5B20` calls `825C5B78(S = statesVector[+220])` |
| +0x10 OnUpdate | 825C6058 | `S+72 = cInput::GetState(UI device, 29, ...)` (LB held: action 29 = `TopLeftShoulderHeld`, corrected 2026-11-14; same role as E+554, I); mode 1: `screen->SetState(S+8, G.C+4 /*hover*/ ? 17 /*ShowSelection*/ : 16 /*HideSelection*/)`; mode 2 and `G+6014 != 0`: `825D15C8(S+64)` (spawn the catalogue preview once the movie reported `ItemSelectionReady`: `cat+108` flag) |
| +0x18 OnLeave | 825C5EA0 | see 5.4 |
| +0x28 ReceiveInput | 825C61F8 | `if (S+90) switch (S+60) { 1: 825C70E0; 2: 825C6C68; 3: 825C66D8 }` (key code in r4), returns 0 |
| slot 14 (+0x38) | base `ShowScreen` | used as `(S->vt[+0x38])(S, 103, 0)` |
Other helpers: 825C5FA8 (screen-unload hook: `app+0x98->vt[+8](); ->vt[+0x50](); unload screen 6`), 825C6018 (`SetMode(1); unload screen 6`), 825C6168 (screen loaded callback: `S+52 = 0; S+90 = 1;` FE flags colour reset, `screen->SetState(S+8, 29 /*GotoItems*/)`), 825C5B50 (PopState callback),
825C6280 / 825C6378 (store flow messages, below), 825C5A80 is an unrelated destructor.
Fields: `+8` screen id (103), `+52` popup / pause flag, `+56` screen object, `+60` mode (0 off, 1 free cam, 2 catalogue, 3 manipulate), `+64` pointer to the catalogue object (= `E+80`, I: the natives read E+100.. while S writes only through this pointer),
`+68` control sub-state (2 move, 0 rotate), `+72` LB held (UI action 29), `+76` rotate-hint (0 / 2), `+80` u64 template id, `+88` duplicate (LB) hint, `+89` selecting a sub-category, `+90` ready.

### 5.2 S.OnEnter real entry 825C5B78 (R)
```
app+0x98 object ->vt[+0x4C]()                       // pause the local skater (counterpart of 825C5FA8 in OnLeave)
S+88 = 0; S+76 = 0;  if (S+80 == P1+16) 825D1018(S+64 obj) else { cat.+24/+32/+40 = 0; 825D0F98(cat); S+80 = P1+16 }
DmoSim byte +0x1920 = 0 (park editor sets 1);  *(DmoSimManager+0xBF8C... "mStateLoadingDelayNIS +60") = 2;  S+68 = 2
D = inputMan->vt[+0x10]();   pos = D->vt[+0x10]();   facing = D->vt[+0x14]();
anchor = pos + (0,1,0)                               // var_C0
cursor0 = anchor + facing * 1.5                      // cv_NormDistanceScale 0x820..: 1.5   (reads: v = facing*1.5 + anchor)
flags = P2+0x28C; flags = (flags & 0x37) | 0x48       // snap OFF, collision ON, bit3 on; invert X/Y bits kept; speed = P2+0x290  -> 8288DC58(G, &flags, speed)
dir = normalize( (facing.x, 0.0, facing.z) );  frame = { cross(J,dir) = (dir.z,0,-dir.x), J, dir }       // a31 matrix rows
8288B708(G, pos = cursor0, streamFocus = 0, volumes = null, startVec = P1+0xBF0 /*the ring's start spot (corrected round 8): the fixed eye*/, a6 = 0, fixedCam a9 = 1, f1 = 0.0,
         a29 = 0 /*providers: park-editor features off*/, a31 = &frame, a33 = 1 (LEASH ON), a35 = &anchor)
if (G+5864 == 0 && cursor-held-pointer != 0) G+5856 += (-3.0 - G+5852) ...        // not executed (fixedCam = 1)
(*(S->vt+0x38))(S, 103, 0)                           // show screen 103 (objectdropper movie, kIsSpawner / "dropper" label)
```
Differences from the editor entry (R): no cMsgUnspawnPlayer (skater stays, paused + pinned by flow 122), no volumes (cursor unbounded except the leash), camera FIXED (`G+5864 = 1`: no orbit / zoom, cursor speed uses `t = 0.2` in the zoom graph), providers activated with `a29 = 0`
(object provider -> `82883D48(DmoMgr, 1, 0, 1)`; the terrain provider / group provider are still created but terrain items never reach the catalogue UI here, see 5.6), initial heading frame = the skater's flat facing, start position = skater + (0,1,0) + facing*1.5, snap off.

### 5.3 Leash (R, godhand.md 3.4 + values)
`G.Enter` with `a33 = 1`: `C+112 = anchor (skater + (0,1,0))`, `G+5328 (C+128) = 1`. 828883D8 (cursor move) clamps the horizontal (xz) offset of the new cursor position from the anchor to radius
`editor_cursor.893DA1B966231D76` = **9.0** (re-normalised) and `|dy|` to `editor_cursor.0B2454C666410860` = **7.0**, only if `editor_cursor.26835378D7B948AF` (bool) = true.
Cursor speed in the spawner: `objectdropper` key `object_spawner` (0E4B664580F987BE): horizontal 0.35, elevate 0.10, graph = const 1.0 (godhand.md 9). A held item is dragged with the cursor (so a prop can be at most ~9 m / 7 m from the skater).

### 5.4 S.OnLeave 825C5EA0 and the other exits (R)
```
8288B9E8(G)                         // G leave (G+6013 = 0 ...)
CatalogManager(CM = ws.mTeleportManager): lock; CM+? lists reset; 82893288; 8287F1F8; CM.* = 0; 8287FE88; 82880708(CM)    // rebuild the catalogue (collections of class 0x7CAD7CEE "fe_park_categories" + unlockable leaves 0x87E77DA7, string "Spawner")
NIS flag: NISMan[54]+60 = 0
post cMsgPinPlayer(arg 0)  (0x7949DAC1, size 0x14, byte 0)               // unpin
(S->vt[+0x3C])(S, 0)                // unload screen
```
Exits: B in mode 1 = `sound 0x90D2BCB8; S.SetMode(0); LoadScreen(6, callback 825C5B50 = PopState)`; Start in mode 1 = `82D0AFA0(StateMgr, 56, -1)` (push pause menu, state 55 stays under it).
There is no flow message 119 / session-marker / spawn-matrix write in the spawner exit (R): the skater was never unspawned.

### 5.5 SetMode 825C7480 (R) — `E+68`-like table for S+60
| new mode | movie SetState | sim calls on entering | on leaving it |
|---|---|---|---|
| 0 off | - | `G.SetMode(0)` | - |
| 1 free cam | 0 FreeCam | `G.SetMode(1); G.8288DBC8(0,0); G.8288B6A0(default tuning 0x2D7D2152)` | `8288DBC8(1,0); tuning default` |
| 2 catalogue | 1 Catalog | `825D0EF8(cat)` (recount supers / subs / items), `cat+16 = 0`; if `S+89 == 1` drop preview (`8288D330`, `cat+96..108 = 0`) else `825D1480(cat)` (enter items); sound 0x06D5C284; `G.SetMode(0); 8288DBC8(0,0); 8288DB00(1); G+0x1740-ish UI-visible byte = 1` | `8288DBC8(1,0); 8288DB00(0); byte = 0; 825D10A8(cat)` |
| 3 manipulate | 2 Manipulate | `8288DBC8(0,1); G.SetMode(1); tuning (manipulate 0xB5A9916A)` | `S+76 = 0; 8288DBC8(1,0); tuning default; S+68 = 2` |
`S+60 = new` is written before the entry actions; `SetMode(x)` with `x == S+60` does nothing.

### 5.6 Inputs (key codes as fe.md section 1: 0 Start, 1 Back, 2 A, 3 B, 4 Y, 5 X, 6 RB, 7 RT, 9 LB, 10 LT, 11 L-click, 12/13 up/down, 46/48/50/51/53/54 releases of A / Y / RB / RT / LB / LT) — all R
**Mode 1, free cam (825C70E0)**
* 9 (LB press) if G has a hover item (`C+4`): sound 0x1DAA5144, `S+88 = 1`, SetState(22 RefreshDuplicate); 53: `S+88 = 0`, SetState(22).
* 0 Start: `82D0AFA0(StateMgr, 56, -1)`.  3 B: leave the spawner (5.4).  5 X: `SetMode(2)`.
* 2 A: `S+72` (LB held): needs a hover item; list L = `825C9780(.., 1, 0)` (hover/selection copies); non-empty: if `8288EF58(L,0,0)` (CanPlace) -> `8288D1F0(G, L, 1)` then `SetMode(3)` (clone), else the limit popup 825C6458. LT not held: `8288D418(G)` (pick up the hovered object; false if nothing / already holding) -> sound 0xBF67C43D, `SetMode(3)`.
* 4 Y: if `C+4` (hover): `8288D798(G)` (delete highlighted) -> SetState(19 RefreshFengShui) + sound 0xB388FC9B; then SetState(18 Delete).
* 1 Back (and not LB / Start / A / B / X pressed this tick, `S+76 == 0`, `S+88 == 0`): `825C6548` = Reset All Objects confirmation popup.
**Mode 2, catalogue (825C6C68)** — same rules as E mode 2 (fe.md 2.2) with these differences: B (3) = `if (S+89) SetMode(1) else { 8288D330(G); cat+96=(1,0); cat+104=0; cat+108=0; S+89 = 1; screen SetState(28 GotoSubCategories) }`, sound 0x9886E6FF;
A (2): `S+89 == 1` -> sound 0xEA167A71, `S+89 = 0`, `825D1480`, SetState(29 GotoItems); else when `cat+108 == 0`: item unlocked (`82882060(CM, super, sub, item)`) -> `8288EE08(G, cat+100)` (spawn it as held object; false = limit -> popup 825C6458) -> `cat+16 = 1`, sound 0xAAC64840, `SetMode(3)`;
locked -> `S+52 = 1` and OpenPopup **0xC1** (82881E68 true; userData 825C6278 -> store "od_dlc" with `82882228(CM,...)` pack), **0xC2** (82881F40 true; callback 825CAC08), else **0xC0** (callback 825C6370 -> 825C6378: store flow message `("CCF0003", "od_prg")`);
7 RT / 10 LT = next / previous super category (needs mode 2 and `cat+20 > 1`): `825D11C0` / `825D1108`, sound 0xA7189991, enter sub-category list (drop preview); 12 up / 13 down = previous / next sub-category (`S+89`) or item (sound 0x19562DCD, needs `cat+36 > 1` for down), SetState(...). No X (size) cycling, no Back (quick menu).
**Mode 3, manipulate (825C66D8)**
* 9 / 53 duplicate hint as mode 1; 7 RT pressed with `S+68 == 2`: sound 0xD170DA55, SetState(14 RotateObject), `G.SetMode(2)`, `S+68 = 0`; 51 RT released with `S+68 == 0`: SetState(2), `G.SetMode(1)`, `S+68 = 2`;
  `S+76`: 7 with `S+76 == 0` -> `S+76 = 2`, SetState(26 ShowRotate); 51 with `S+76 == 2` -> `S+76 = 0`, SetState(2). (No RB lock-axis mode, no snap, no fine tune.)
* 3 B: sound 0xB388FC9B, `8288D330(G)` (cancel held), `SetMode(1)`, SetState(19).  4 Y: `8288D398(G)` (delete held) true -> sound 0xB388FC9B, `SetMode(1)`, SetState(18).
* 5 X (not RT): `8288D398(G)` true -> `SetMode(2)` (put it away, open the catalogue).
* 2 A (place): `H = 825C9780(.,.,0,0)` (held list), `C = 825C9780(.,.,1,0)` (clone list); if `8288EF58(H,0,0)`: `ok = 8288D280(G, 0)`; `!ok` -> sound 0x9A81F2E6; `ok` -> sound 0x409E5DDA, then `S+72` (LT) and `8288EF58(C)` -> `8288D1F0(G, C, 1)` (stay in manipulate with the clones) else `SetMode(1)`; SetState(19). `8288EF58(H)` false -> sound 0x9A81F2E6 + popup 825C6458. (`8288D280` -> 828897E8 -> provider commit.)
* 11 L-click: sound 0x773962FD; `82888DA8(held)` (reset rotation / height).  1 Back with `S+76 == 0`: `825C6548` reset-all popup.
**Natives that answer differently when state 55 is on the stack** (R, fe.md section 3, `IsStateInStack(55)`): `IsWorldSpawner` = true, `IsFineTuneModeEnabled` = false, `IsDuplicateModeEnabled` = `S+88`, `IsDuplicateModeAllowed` = true, `IsSelectingSubCategory` = `S+89`. Everything else (catalogue lists, size, colour...) reads E / G as in the park.

### 5.7 Catalogue and placement
* One catalogue for the park and the open world: `CM = Simulation.ws.mTeleportManager`, super categories vector `CM[7]` (8-byte entries), sub categories via `82881968`, items via `82881B78` / `828822E8`; built by 82880708 from the unlockable leaves of class
  `0x87E77DA7` (collection `default`'s leaves, strings "Spawner") and the `fe_park_categories`-style class `0x7CAD7CEE`, keeping collections whose attribute `0x24F106C9` (879141187 = 0x34.. field `0x24F106C9`) is non-zero. I found NO state-55-specific filter in 825D0EF8 / 825D1018 / 825D1480; the spawner is "DMO only" because
  (a) its providers are activated with `a29 = 0` and (b) the object provider is the only one that can commit in the open world (the world has no terrain manager content to edit). NF: the exact per-world category list (needs the `fe_park_categories` db read).
* Placement (R): `8288EE08(G, itemKey)` creates the held preview, `8288D280` places: object provider commit `82882918`: `828839A0(DmoMgr, item->+8 obj)` (remove the preview's locator) then `82883828(DmoMgr, matrix(+16..), asset ids(+0x20), flags(+0x18), pending=0, ...)`:
  builds a `dynamicobjects` collection record (`Attrib::hash64("dynamicobjects")`, 4 matrix rows, ids) and calls **`ILWCensusMan::SpawnDynamicObject`** (`dword_83085498` vtable) = the new object is spawned as an ordinary LW dynamic object (persistence through its locator, 5.9).
  Pick-up of an existing prop (`82882988`): `828839A0` + re-spawn as a held copy, wrapped in `Editor::SelectableObject` (0x38 bytes).
* CanPlace for the spawner uses the same `8288EF58`: 47 / 48 DMO counts, 200000 triangles / 748 pieces (terrain part irrelevant), memory 30 MiB / 100 MiB (world attributes `-1049445737` / `862347293`, defaults 31457280 / 104857600): see operations.md section 5. Failing -> sound 0x9A81F2E6 and popup 825C6458 (`ID_SKATEPARK_OBJECTLIMIT_WARNING` / `ID_SKATEPARK_TOO_MANY_OBJECTS` / `ID_COMMON_OK`, callback 825C9568).
* The "50 / 30" caps are NOT editor limits: `Dmo::SimManager::SpawnStatic` (825876D0) caps its DmoBody list at 50 (30 when its first argument is 0) and the pending spawn list holds 50 records (0x82883B78); the per-placement limit is the 47 / 48 test above (operations.md 5, R).

### 5.8 Reset All Objects (R)
* In the spawner: Back (1) in mode 1 / 3 -> `825C6548`: G+0x1760-ish flag word (`G->vtbl[374].GetRandomRange`, set non-zero while the popup is open and restored by the callback), `G.SetMode(0)`, popup {title `ID_COMMON_WARNING`, text `ID_DMO_RESET_CONFIRMATION`, options `ID_COMMON_YES`, `ID_COMMON_NO` (2 options, style default)}, callback 825C6638:
  option 0 (YES): `8288D330(G)` (drop held), `NISManager/handle(+0x..) vt[+8]()->vt[+0x14]()` (a world-collision "reset" call), `82884100(DmoSimManager)` (remove every DMO that is not "static": for each entry of the DMO set `vt[+0xB0]() == 0`: despawn through `vt[+0x24]`, erase from the rbtree, then re-register the static ones: `82892640` / `82BF3C90` + `8287F2C0`), `SetMode(1)`; then (always) restore the input flag.
* From the phone (Y, skate.Park only): `ResetAllLocators` (4.2) without a popup.

### 5.9 What is saved (R)
* `Sk8::BE::DynamicObjectsBackEnd::SaveData` 82510698 (profile / world save module "DynamicObjectsBackEnd::Data", version **4**): `module->Purge(name, 4)`; `lw = *(NISMan[25].handle)->vt[+8]()` (LWDynamicObjectLocatorMan);
  table `lw+37008` = `hash_map<cAssetID, tPersistentLocatorData>` (fixed allocator 514 nodes, node 144 bytes, key `{u32 id,u32 id2}`; value 112 bytes); writes `u32 count = table.count` (`ResetAllDynamicObjects`-slot, mis-named = WriteU32),
  then each value (112 bytes) via the module's `WriteRecord(ptr, 112)`, then `u32 lw+115056` (`mTick`), then `SimUpdate`. Only open-world props that were moved / added end up in the table (`UpdateObjectPersistentData` 82C50950 -> `AddLocatorToPersistence`).
* `LoadData` 82510520: reads version (must be 4), count (cap **512** records), each record must be 112 bytes: `tPersistentLocatorData` -> `AddLocatorToPersistence(locatorID = first 8 bytes of the record is overwritten by the cAssetID... , record)`; then `lw.mTick = u32`, `RecreateStreamedLocators` (82C4F978) and `82C4F9D8`.
* Record layout (82C50BC0 copies these): `+0 quat(16) +16 pos(16)` current transform, `+32 quat(16) +48 pos(16)` initial stream transform, `+64 u64 locatorId`, `+72 u64 modelId`, `+80 u32 attachmentTime`, `+84..95` (not copied: padding / flags), `+96 u32 priority`, `+100 u32 safety`, `+104 u64`. (Total 112.)
* Props placed in the SKATE.PARK are NOT in this module: they are saved in the park block B (Save Park, SPARK; save_load.md). The open-world props live only in the profile's `DynamicObjectsBackEnd::Data` blob.
* Reset All (phone Y or the popup) clears them from the live world; the save module is rewritten on the next profile save.

### 5.10 Port (2026-11-06)
Code: `viewer/examples/world_spawner_host.hpp` (flow 122, S.OnEnter / OnLeave sim side, the GodHand world, CanPlace, Reset All, SKATER.P),
`assets/src/pause_submenus.cpp` `ParkEditModel::set_spawner_mode` (825C7480) and `spawner_tu3_input` (825C61F8 -> 825C70E0 / 825C6C68 / 825C66D8),
the state-55 branches of `ObjectDropperScreen::on_open` / natives, `ParkEditModel::Sim` hooks `set_validity` (8288DBC8), `set_preview` (8288DB00),
`held_within_budget` (8288EF58 over the held list), `reset_all_popup` (825C6548); `tools/deck_viewer/main.cpp` (the old HOST open-world spawner
block is gone: `world_spawner::tick` every frame; LB + B and `--dropper-open-at` post flow 122; the sim set for every non-park world);
`viewer/examples/pause_menu_host.hpp` (states 53 and 55 get TU3's key codes; the sk8popup `ChoicePopup` exists in every world).

| TU3 | Port | Label |
|---|---|---|
| flow 122 (8270A5F0) | `request_entry` / `gate`: the player's pad neutral while it runs (PinPlayer(1)); a 4 s clock; speed^2 of the deck body's velocity <= 0.0025; then ONE strict ring (`park_editor::start_spot`, `godhand_camera_start` `object_spawner` read from db.big) -> the objectdropper screen opens, else nothing | R; I: the UI input device = the deck body, PinPlayer = no input |
| `--menu-screen ObjectDropper` (test hook) | the screen opened outside the flow is closed and flow 122 runs (the game is held while the FE is up, so the speed test needs the running game) | HOST |
| S.OnEnter 825C5B78 + 825C6168 | S+88 / +76 = 0, S+68 = 2, SetState(29), SetMode(1); options `(P2 & 0x37) \| 0x48` (the model's options word while 55 runs, restored on leave); G.Enter: start = skater + (0,1,0) + facing * 1.5, fixed camera, leash anchor skater + (0,1,0), no volumes, providers 1/2 masked | R; I: S+89 = 0 at entry (GotoItems) |
| fixed camera | RECOVERED (round 8): G.Enter's eye = startVec = `P1+0xBF0` (the strict ring's spot that flow 122 found, `world_spawner::start_spot`; no volumes, so no clamp; all ~0 -> start + (8, 8, 0)); `G+5864 = 1` is camera +136, so each tick 0x82886CC8 only re-runs 0x82886B78: the fixed eye looks at the (leashed) cursor; the pick runs from that eye along its Z (0x82887B78, 200 m) and the stick moves the cursor along / across the flattened view direction. The render side 0x8288DF10 hands the GodHand camera (mailbox +48..+96, while mailbox +41 from G.Enter) to `CameraPresentation::SetICEMatrix` every frame: the view is this camera (port: `world_spawner::tick` sets the gameplay camera from it). The a31 heading frame stays the L-click reset frame | R |
| leash (828883D8) | the GodHand port: 9 m / 7 m from `editor_cursor`; TestPlacement's anchor -> item line of sight | R |
| SetMode 825C7480 | the 5.5 table (FreeCam / Catalog / Manipulate states, 8288DBC8, 8288DB00, tunings default / manipulate) | R; note: no setter of the `objectdropper` `object_spawner` key was found, the port uses SetMode's default tuning (5.3's speeds are not applied) |
| inputs 5.6 | every key of the three handlers, SetState codes as listed | R; P: Start closes the spawner and opens the pause menu (the port's FE stack holds one screen; 55 cannot stay under 56); L-click 82888DA8 ported 2026-11-06 (remaining.md 1.4 Port: the a31 heading frame); place-and-clone copies the prop just placed (825C9780(.., 1, 0), I); no FE sounds (as the 53 port) |
| natives 5.6 | IsWorldSpawner, IsFineTuneModeEnabled false, IsDuplicateModeEnabled S+88, IsDuplicateModeAllowed true, IsSelectingSubCategory S+89; the others from G (IsItemSelected, IsCursorVisible, snap / collision state of G+6060, the props bar) | R |
| object provider (82882BC8 pick, 82882988 pick-up, 82882918 commit, vt+32 / +36) | the host's live props (`dropper_live`: retail render mesh + ClusteredMesh): pick = each prop's own ClusteredMesh in model space; pick-up removes the prop (not solid while held), release puts it back, delete removes it | R (pick rule); HOST (store) |
| TestPlacement (0x82883180) | `park_test_object` with no TerrainPool / volumes; the ILWDynamicObjectMan query = the other props' meshes (mask 2 / 4) and the paused skater (0x10: a 0.8 x 2.1 x 0.8 m box) | R (rule); P (the query's sources) |
| CanPlace 8288EF58 | `compute_park_budget`: S1 TOC costs (parkassets), limits of the world collection, S2 47 / 48 with the placed props as DmoSim+0x1908; refusals -> 825C6458 popup (`ID_SKATEPARK_OBJECTLIMIT_WARNING` / `ID_SKATEPARK_TOO_MANY_OBJECTS`) | R; I: the DmoSim count = placed props; P: movable count 0 |
| commit (82883828 -> SpawnDynamicObject) | 5.11 / 5.12: spawned at the held matrix unchanged as a rigid body (`viewer/examples/dmo_physics.hpp`): it falls, bounces, topples, freezes, and is saved where it froze; the straight fall of 5.11 is only the fallback for a model without hull boxes | R (no ground ray in the commit; the body data and sleep rules, 5.12); P (5.12 list) |
| item rotation | 5.11: yaw about world up and pitch about the camera-right axis (analog, the larger stick axis), full rows kept by the live props, SKATER.P and the layout | R |
| Reset All (825C6548 / 825C6638 / 82884100) | Back in mode 1 / 3 -> sk8popup (`ID_COMMON_WARNING`, `ID_DMO_RESET_CONFIRMATION`, YES / NO, default 0) -> YES: the held copy dropped, every placed prop removed, SetMode(1) | R; I: default option 0; HOST: the popup replaces the screen and the objectdropper movie is shown again after the choice, resuming S+60 (`spawner_resume`) |
| S.OnLeave 825C5EA0 | G.Leave (a picked-up prop goes back), options restored, unpin; no session marker / spawn write | R |
| DynamicObjectsBackEnd::Data v4 (82510698 / 82510520) | SKATER.P (`--profile-dir`): the records whose model is a catalogue DMO and that lie inside the map's static collision bounds are this map's props (read once per map per process at load, they win over `private/parks/<map>.layout`, which is still written as the HOST copy); the other records (living-world objects, other maps) are written back as read; rewritten on every change (`dropper_live::save`: place / delete / reset / push; superseded by 5.14: written in every profile save, R); <= 512 records | R (layout); I: model id = the recipe's LOD 0 arenaid; P: locator id = FNV-1a 64 of model + position (TU3's ids for spawned objects NOT FOUND), initial transform = current, priority 2 / safety 1 (a sampled record's values); unmoved records read from the save are written back byte for byte; superseded by 5.16: a spawned DMO gets the null asset id (no locator), so it is not saved; only restored records (world objects) are rewritten |

Ported since (2026-11-06, research/park_editor/remaining.md 1.4 Port): the catalogue preview (825D15C8), 82888DA8 and the locked-item popups
0xC0..0xC2 (the open-world catalogue now lists the unlock-tagged props too). Was not ported: the catalogue preview (825D15C8, also missing in the 53 port), 82888DA8, the locked-item popups 0xC0..0xC2 (the open-world catalogue lists
unlocked items only), the ribbons (the port draws outlines in the selection colours and a cursor point: PROVISIONAL), living-world objects moved by the
skater (their records are kept, not applied). Found on the way: `park_session::archives` can be set before `--game-data` is parsed (DLC packs only,
no parkassets.big), which left every DMO without its own collision / bounds; `world_spawner::ensure` sets them again when parkassets.big is missing.

Verification (2026-11-06, `build-parked`, Release, `skate3_deck_viewer.vcxproj` through MSBuild; the last builds ran with `_CL_=/WX-` because another
session's code in main.cpp (C4456 `now`) stopped `/WX`; no warning in this code). Hidden runs, University / `dist_university`, `--no-controller`, a scratch
copy of the profile (`--profile-dir`), logs in the session scratchpad (`ws_final1..3.log`, `ws_run10.log`):
* entry: `WORLD_SPAWNER flow 122: speed^2 0, ring 4 x 8 L 14 ground cast 3 -> start spot 294.641022,84.116081,-443.325928: PushState(55)`, then
  `enter (state 55): skater 294.641,75.1171,-432.601, cursor 294.641,76.1171,-431.101, leash anchor 294.641,76.1171,-432.601 (9 m / 7 m), options 0x48`
  (`--menu-screen ObjectDropper` and the LB + B stand-in `--dropper-open-at` both go through it);
* catalogue X, B, down (dmo_bins), A, A: `spawned bg_DMO_GLBL_DumpsterMedium at the cursor`; stick forward: the cursor stops on the leash, `placed
  bg_DMO_GLBL_DumpsterMedium at 296.045,74.268,-422.641 yaw 0 (held at 294.641,76.1171,-423.601, 1 props)` (9.0 m from the anchor, dropped 1.85 m to
  the ground), `saved 1 props of University to SKATER.P DynamicObjectsBackEnd::Data v4 (1 records)`;
* reload with the HOST layout file moved away: `SKATER.P DynamicObjectsBackEnd::Data: 1 records, 1 placed props in University`, `DROPPER live props
  restored: 1`; Back: `popup ID_COMMON_WARNING / ID_DMO_RESET_CONFIRMATION`, A (YES): `saved 0 props ... (0 records)`, `reset all objects: 1 props
  removed`, the objectdropper screen back, B: `leave: PinPlayer(0), 0 props`; next reload: `0 records, 0 placed props`;
* hover / pick-up / move / delete (`ws_run10.log`): `hover bg_DMO_GLBL_DumpsterMedium`, A: `picked up`, stick right: `placement refused: object
  overlap` then `valid`, A: `placed ... at 288.225,74.2683,-426.176`, Y on the hover: `deleted bg_DMO_GLBL_DumpsterMedium`, `saved 2 props`.
Every run: `SHUTDOWN clean ... validation_messages=0`, exit 0. Not checked visually (hidden), not with a real pad (LT clone, RT rotate, D-pad elevate).

Round 8 (2026-11-06, `build-parkvalid`, hidden, University `dist_university`, scratch profile `ui8_profile`, `--menu-screen ObjectDropper
--menu-input 400:option,430:select,...`): `flow 122: ... start spot 294.641022,84.116081,-443.325928: PushState(55)`, `enter (state 55): skater
294.641,75.1171,-432.601, cursor 294.641,76.1171,-431.101, ... camera eye (startVec P1+0xBF0) 294.641,84.1161,-443.326 Z 0,-0.547538,0.836781`
(the eye 9 m above and 10.7 m behind the skater, looking down at the cursor); the eye stays there while the preview / held prop moves;
the hover pick from that eye still finds a placed prop (`hover ab_DMO_GLBL_ConstructionBarrier`); the frame `ui8_spawner.png` shows the
skater and the props from the start spot. `private/parks/University.layout` unchanged; `SHUTDOWN clean ... validation_messages=0`.

Round 9 (2026-11-06, `build-parkvalid`): the Feng Shui bars on 0x8288F048's list (G+5965 written by 825C7480; remaining.md 1.7), the
catalogue's masked FE blur (825C7480 -> 0x8288DB00(1); the held DMO's 0x827C1188 item state: the preview sharp in state 4, a refused
prop red in state 5; remaining.md 6.2.2) and the axis gizmo (RT: the tori after the post effects, remaining.md 6.4) run in state 55 too.
The PROVISIONAL hover / held outlines are removed (TU3: hover state 0 in 55, the held prop shown by its technique); the PROVISIONAL cursor
point remains, drawn while IsCursorVisible (nothing held).

### 5.11 DMO rotation and how a placed DMO reaches the ground (2026-11-06, IDA copy `sk83_tu3-pe-last.i64`, outputs `pe-last/`)
**Rotation (R).** `0x8288C310` mode 2 has no item-kind test: when `G+6000 & 8` (rotation locked) is clear it rotates the held item about world
up (`gJVector`) by `(Rotate_Right 203 - Rotate_Left 202) * k` or about the camera-right axis snapped to the item (`C+176`, `C+208 = 1`) by
`(Rotate_Up 204 - Rotate_Down 205) * k`, whichever magnitude is larger (`fabs(pitch) <= fabs(yaw)` -> yaw), `k = objectdropper 32D332B6A37CB956`
(0.04 rad per tick at full deflection), continuous (`82888990(axis, angle, a4 = 0)`: Rodrigues about the item's position, `vt+32`) when LT is
held (and `G+6000 & 0x10` clear) **or the options word has 0x08**; otherwise the 90-degree steps of the `.repeat` actions. In state 55:
`G.Enter` (8288B708) zeroes `G+6000` and `825C9580` (the only writer of the lock bits, from `E+536..540`) runs only in state 53, and S.OnEnter
stores the options `(P2 & 0x37) | 0x48`, so the spawner always rotates analog, yaw AND pitch (a DMO can be tilted). `82888990` has no item vt
test either.
**Placement test (R).** DMO provider `vt+60` `82882E68`: with park volumes the origin must be inside one; then two 0.05 m sphere casts from the
item's point `item.vt+16` along 20 m down, query categories 1 (`item+44`) and 2 (`item+48`). `vt+64` `82883068`: refused when the category-2 cast
hits and (the category-1 cast misses or its hit fraction - 1e-6 is larger), i.e. a category-2 surface lies above the first category-1 surface;
else `ILWDynamicObjectMan` overlap (mask 127, or 116 with `item+24`). No cast hit at all passes (a DMO may be placed with nothing below).
**Commit (R).** `82882918`: `828839A0` (the held preview's locator removed), `item.vt+0(1)`, `82883828(DmoMgr, item+32 ids, matrix item+16..)`: a
`dynamicobjects` record (hash at +0, the 4 matrix rows at +16..+79, bytes +80..+84 = 0, 0, 1, 1, 0, u64 +96 / +104 the ids, +112 = item flag
`+24` or a4, +113 = a5 byte 3, +114 = 0) to `ILWCensusMan::SpawnDynamicObject` = `CensusMan::SpawnDynamicObject` 826B8830 (declared bools
`bInitialSpawn, bAllowCull, bForceSpawn, bAllowWorldCollisions` read from +80..+83 in that order: I) -> an LW `Sk8::DynamicObject`
(82C51E28) and `CheckSpawnedDynamicObjectAgainstSkaters` 826C09E0. The matrix is the held one: **no AdjustSpawn ray, no ground snap**. The new
object is a physics DMO with world collisions on (I: from the record bytes), so it falls onto what lies under it (I; the 20 m look-down of
the test exists for that); its rw::physics solver is not recovered in either reference (`tools/deck_viewer/offboard_pushing.hpp`).
**Port.** `viewer/examples/world_spawner_host.hpp`: the rotate stick is no longer zeroed (yaw and pitch, the GodHand port's analog path with
options 0x48); `Prop::rot` keeps a tilted frame (rows), `rows_of` / `prop_of` / `quaternion_of` (park_piece_rotation's inverse); `settle` =
PROVISIONAL straight fall: every vertex of the prop's own ClusteredMesh (else its render bounds' corners) cast down from above the body,
the smallest gap wins (negative = pushed up), rotation kept, other props are solid (props stack). `tools/deck_viewer/main.cpp`
`dropper_live::Drop::rot` + `rows()`: render / collision / grind rails with the full rows (merge_skate_object's rotation overload), the HOST
layout line gets the quaternion after the yaw, SKATER.P's record stores the full quaternion. (Superseded by 5.12: the commit now spawns a
rigid body; `settle` remains the fallback for a model without hull boxes.) Not ported: the off-board push of a tilted prop (yaw only,
PROVISIONAL host body in `tools/deck_viewer/offboard_pushing.hpp`).
**Controls test hook (HOST).** `--menu-input` action `pad=<a|b|x|y|lb|rb|lt|rt|up|down|left|right|back|start|lclick|rclick>[+..][/N]` holds
buttons / triggers for N frames in the pad the FE (TU3 key codes, presses and releases) and the GodHand (`park_editor::read_input`) read; with
`--menu-input` the editors log `... key <code>: mode, control, hint, duplicate, fine tune, LT, states` and `... controls: mode, held at / x /
y, cursor, camera distance -> target, elevate accel` (`park_editor::trace_controls`). Hidden runs (`build-parked` Release, scratch profile,
logs in the session scratchpad):
* skate.Park (`dist_startpark_full`, `pe_ctl2.log`, `pe_ctl3.log`): RT `key 7: control 0, hint 2, states 26 14`, G mode 2, stick right -> x axis
  `1,0,0 -> 0.62,0,-0.78 -> 0,0,-1` (90-degree step), stick up -> y axis `0.149,0.989,0 -> 1,0,0` (pitch step), `key 51 ... states 2`; RB
  `key 6: control 1, hint 1, states 25 13`, G mode 3, stick -> z `13.86 -> 14.31 -> 14.61` (0.75 m step); D-pad up cursor y `10.94 -> 15.16`
  (accel 0.45 -> 3), down `15.16 -> 13.44`; D-pad right camera target `15.15 -> 5` (the 5 m minimum), left `5 -> 22.5`; LT + A in manipulate
  `placed 1 item(s); park 258 pieces` + `place and clone: 1 copies of the placed item(s) held` (mode stays 3); LB `key 9: duplicate 1, states 22`,
  `key 53: duplicate 0, states 22`; free cam LT + A on the highlight `cloned the highlighted item (recipe 0x2c7017030003029b)` -> mode 3, placed
  (`park 260 pieces`).
* Open world (`dist_university`, `ws_ctl1.log`, `ws_ctl3.log`): RT `key 7: control 0, hint 2, states 26 14`, stick right yaw (x axis `1,0,0 ->
  0.887,0,-0.462 -> 0.362,0,-0.932`, analog), stick up pitch (y axis `0,1,0 -> -0.18,0.868,0.463 -> -0.343,0.325,0.882`), `key 51 ... states 2 2`;
  RB `key 6` changes nothing (no RB handler in 825C66D8, R); D-pad up cursor y `80.99 -> 83.12`, down back to `80.54`; D-pad left / right: no
  change (fixed camera, R); LT + A `drop (PROVISIONAL straight fall): 16 body points, 6.76 m`, `placed aa_DMO_DT_BenchFlat at 294.622,74.0026,..`
  + `cloned aa_DMO_DT_BenchFlat`; the tilted clone `placed ... yaw 1.2 up -0.343,0.325,0.882` (dropped 3.97 m), restored tilted from SKATER.P
  in the next run (picked up with the same rows); LB on a hovered prop `key 9: duplicate 1, states 22`; free cam LT + A `cloned
  aa_DMO_DT_BenchFlat` -> mode 3, the copy placed on top of the first (`drop ... 5.16 m`, stacking on the other prop). Every run `SHUTDOWN clean
  ... validation_messages=0`, exit 0; the scratch profile's props were reset afterwards (`reset all objects: 4 props removed`).
* CORRECTED 2026-11-14 (PARK_EDITOR.md "Duplicate"): the clone modifier S+72 / E+554 is UI action 29 `TopLeftShoulderHeld` = LB held,
  not LT. The "LT + A" clones above were the port's wrong wiring; the port now clones with LB + A, as retail does.

### 5.12 Placed DMOs as physics bodies, and the open world's LW ModelMan (2026-11-06, IDA copy `sk83_tu3-pe-dmo.i64`, dumps `pe-dmo/run1..run4`, `pe-dmo-mm/run1..run12`)
**Spawn path (R).** 82883828 -> `CensusMan::SpawnDynamicObject` 826B8830 -> `Sk8::DynamicObject` ctor 82C51E28 (characteristics pointer
at +0x111C) -> `DynamicObject::CreateLivingWorldCollision` 82C52A10 (a `cLWDynamicObjectCollision`, vtable 0x82323040) ->
`cLWDynamicObjectCollision::InitCollisionBodies` 82C4E7B8. `LWCollideableObject::AddModelsToWorld(island, bAllowCollisionsWithWorld,
worldState, skaterState)` 82E0D420 adds the world body only when `bAllowCollisionsWithWorld` (record byte +83 = 1 for an editor
commit, 5.11) and the skater body when `DoSkaterCollisions`; the world body goes to `Island::AddDMOBody` 827687D8 -> the DMO pool's
`AssemblyPool::Insert(assembly, state, 0.999)` (pool "DMOPool" 0x17D0 bytes, `Island::InitWorld` 82764FE8; own ground pipeline
"DmoGroundCollisionPipeline", plus SkaterDmo / DmoDmo / DmoPedestrian / DmoVehicle pipelines). NF: the BodyState argument of the
caller (I: active, the object falls in game).
**The body (R).**
* Shape: `LWDynamicObjectModel::CreateFromMesh` 82C4DA40, one part per collision mesh of the model's tCModelData; the part volume is
  the mesh volume itself when its aggregate is a SimpleMappedArray of exactly 2 volumes (every parkassets DMO: RX2 0x00080001 Volume
  type 6 -> 0x00080002 {[0] aggregate -> ClusteredMesh 0x00080006, [1] aggregate -> 0x00080002 of N boxes}); otherwise it is wrapped
  in a new 2-volume SimpleMappedArray {the volume with flags & ~1, a BoxVolume of its bounds (half = size * 0.5)}. RX2 layouts: Volume
  96 bytes (rows +0x00..+0x3F, type +0x40, box half extents / aggregate dictionary index +0x44.., radius +0x50, group +0x58, flags
  +0x5C bit 0 = enabled); SimpleMappedArray +0x28 count, +0x30 offset of the 0x60-byte volumes; dictionary references are 0-based
  indices into the arena dictionary. E.g. BenchFlat: boxes (0.088, 0.202, 0.373) at x 2.538, (2.635, 0.070, 0.376) at y 0.389,
  (0.066, 0.189, 0.376) at x -2.562.
* Mass properties: `cLivingWorldCollisionBody::Create` 82E0E3E8 = vt+32 SetMaterial 82E0E4B0 (every PartDefinition +0x80 / +0x84 /
  +0x88 = static friction, dynamic friction, restitution) then vt+36 SetMasses 82E0E580 -> `rw::physics::ComputeMassProperties`
  82AE7770 (only the mass argument is used): `ComputeSimpleInertia` 82AE7228 fails for an aggregate -> `ComputeVolumeIntegral`
  82AE7058: simple volumes `ConstructIntegral` 82AE6CB8 (second moments ((dy + dz) - dx) * V / 2 ..., w = V) + `TransformIntegral`
  82AE6D88; SimpleMappedArray / KDTree children summed by `ComputeMappedArrayIntegral` 82AE6F88 (no flag test, so disabled children
  count); any other aggregate (the ClusteredMesh child) = a solid box of its bounds (`ComputeFatBoxInertia` 82AE6B78, half = size *
  0.5 (k5_OSideJumpScalar 0x8209975C = 0.5)); `DiagonaliseVolumeIntegral` 82AE7508 (centre of mass, central tensor, `JacobiRowCyclic`
  82AE8388) gives the principal frame (PartDefinition inverse body LTM) and the moments per unit volume; inverse inertia =
  1 / (moment * mass) with two Newton steps, mInvMass = 1 / mass, mSpherical = 1 / min(inverse inertia).
* Data: the model's own Instance_DMO record (tag 0x06D051D1: u32 tag, count, ?, 0x20; 160-byte records; +0x60 instance id, +0x68
  model arena id, +0x70 / +0x78 characteristics class / collection keys; every parkassets DMO RX2 holds one for itself);
  `LWDynamicObjectModel::Create` 82C4D980 -> `FindCharacteristic` 82C4DFA0 (class -1 or "default" -> 0xCCB7C06868EB1C87
  livingworld_dynamicobject_characteristics; a missing collection -> "default"). InitCollisionBodies reads the characteristics layout:
  +0x130 mass (FillWorldCollisionMasses 82C4E978; collision group 12 when >= 5.5 (0x822F8C68) else 14), +0x140 / +0x148 static /
  dynamic friction, +0x110 restitution. Field keys at those offsets in the exported vault (I: offsets from the export): E5778CDD4576D890,
  6E0BB4F5881A4841, 086956BCA2187458, 5CCD5998E03C299B. Values: default 100 kg 0.8 / 0.6 / 0.5; kickerramp_medium 100 kg 0.9 / 0.85 /
  0.2; construction_barrier 50 kg 0.75 / 0.74 / 0.4; quarterpipe_medium 250 kg 0.9 / 0.7 / 0.2; 230 collections (the session
  scratchpad's `mm/dmo_characteristics.tsv`: all 119 parkassets keys resolve).
* Defaults (AssemblyDefinition::Initialize 82AE03D0): max velocity / omega FLT_MAX (lfs 0x8206D108 = 0x7F7FFFFF; the IDA name `__real_4e6e6b28` = 1e9 is a stale symbol), drags 0, the
  default material 0.5 / 0.3 / 0.4 (replaced by SetMaterial). Material pairs: `CombineMaterials` 82763078 = max, max, min.
* Run-time state switches (82C53EF8, a DynamicObject vtable slot): below y = -50 -> `ResetDynamicObject` 82C4B5F0; on state flag
  changes `82C550A8` re-points the parts' material to {0.03, 0.02} (flag 2), {+0x13C, +0x144} (flags 0x10 and 8) or {+0x140, +0x148}
  with restitution +0x110. 82C54108 is a float / buoyancy effect behind flag 0x40 (not ported).
**The simulation (R).** One rw::physics simulation for the skater, the board and the DMOs. `Physics::World::Initialize` 8275DCC8 builds
`SimulationManager` 82DC2840 with Params {timeStep 1/60, freezingThreshold 1e-5, maxIterations 25, numFramesBeforeFreezing 2, ...}:
simulation +0xB0 m_MaxIteration = 25, +0xAC m_MinEnergy = 1e-5, +0xA8 m_CoolDown = 2 (the `Simulation::Initialize` 82AE4A30
defaults 50 / 1.0 / 30 and gravity (0, -600, 0) are overwritten); gravity = `physics/default` layout +0 (0, -9.8, 0) (Island ctor
827632A8, AttribWatcherTask 8276BD78). `RigidBody::DynamicUpdate` 82AE6590's sleep tail counts frames with energy < m_MinEnergy
(capped at m_CoolDown) and `SimulationManager::FreezeIfNecessary` 82DC3130 (after `Island::Step_Solver3` 82763D18) freezes up to 100
active bodies whose counter >= numFramesBeforeFreezing: moved to the frozen list, state = (state & 8) | 2, counter = m_CoolDown.
Note: the deck profile seed (`private/board-v4.s3deck`) stores +0xA8 = 0x358637BD and +0xAC = 0.0, which never sleeps; the DMO
simulation uses the TU3 values.
**The open world's LW ModelMan (R, the 828803D8 test of remaining.md 1.5).** `828A0AC8` reads the world collection's array
D076621A896E5BFA (RefSpecs to `dmo_banks`, class 9F0D024CD713A9DC); `82DD34D0` loads each bank's `filename` with LoadHull(assetFlags
8); `8285AC70` registers every Instance_DMO record of those packs as asset type 0xB -> `ModelMan::AddDMOModel` 82BFDD08 keyed on
+0x68 (`LWDynamicObjectUtil::GetSimModelIDFromInstanecID` 82C57310). 82BF3BD8(db, row) returns the row's LOD arena id (I, strongly
supported: the parkassets RX2s' own records carry it). dist_university = DMO_Global (83 records) + DMO_University (21); Industrial /
Downtown = DMO_Global + their own pack. University lists 86 DMOs: every `_DT_` / `_Ind_` prop and ca_dmo_lnd_Dumpster are hidden (32).
Pack files: content/worlddmo.big data/content/world/dmo/DMO_<pack>/ (ATOC DMO_<pack>_Pres.xst, cell cPres_Global.xsf; I: the hull
base path string was not read).
**Port.** `assets/object_dropper` `DropperObject::hull` (the part's volume tree, the 82C4DA40 wrap rule) and `characteristics_key`
(the model's Instance_DMO record); `viewer/examples/dmo_physics.hpp` (Shape = the RECOVERED mass properties with a host Jacobi;
the body words, the DeckLab world pipeline: 82777E70 query box, 8277BC58 dispatch of the hull boxes against the collision world's
triangles (static + settled props + the fused park), 82AE11BC contact rows, 25 Horus contact passes, 82AE6590, FreezeIfNecessary;
DMO-DMO box pairs 82AD43A8); `tools/deck_viewer/main.cpp` `dropper_live::physics_tick` (60 Hz steps, at most 4 a frame; falling
props drawn every step, not solid; on freezing: solid, rails / grabs rebuilt, saved), `world_spawner_host.hpp` commit (`hooks.fall`)
and `load_world_dmo_models`, `park_editor_host.hpp` `dmo_committed` / `world_dmo_models`, `park_session.hpp` `is_falling`.
| TU3 | Port | Label |
|---|---|---|
| part volume, mass, inertia, material, group | read from the model RX2 + db.big at run time | R (I: the characteristics field offsets -> keys) |
| gravity, dt, 25 iterations, MinEnergy 1e-5, CoolDown 2, freeze after 2 frames | dmo_physics settings | R (dt and the world-contact settings come from the deck profile seed); 5.14: the iterations are 50 (82763E00) |
| contacts / solver / integration | the port's TU3 kernels as DeckLab uses them | R as far as those kernels are (CONTACTS.md, SKATER_SOLVE.md); world material = the deck profile's (0, 0, 1.0: the DMO's friction and restitution decide). Superseded by 5.13: the DMO meets the world with its boxes only (R), the skater with its mesh only (R) |
| frozen bodies | 5.13: stay in the pool frozen, woken by a contact (skater, board, another DMO) | R (5.13) |
| sleep | the TU3 counter; plus the rest guard (5.13: in contact and within 5 mm / 0.5 degrees of one pose for 60 ticks -> frozen) | R; P (guard). 5.14: the TU3 counter only, the guard removed, and the later host rest notice removed too (the line queries see each prop where it is) |
| y < -50 reset | back to the spawn matrix, frozen | P (TU3 resets to the locator) |
| skater / board coupling | 5.13: one simulation (the DeckLab's BodyPool) | R (5.13) |
| > 30 s awake | removed (the 5.13 rest guard covers the bodies it caught) | - |
| SKATER.P / park block B | the settled transform (the commit also writes the spawn transform, then the settled one) | R (record layout); I (when TU3 writes). Superseded by 5.14: SKATER.P in every profile save with the current transforms, block B by Save Park from the ParkState rows that follow the body (R) |
| restored props | 5.13: join the pool frozen at the saved transform | I (the restored BodyState) |
| LW ModelMan | the world's dmo_banks packs read from worlddmo.big; nullopt (packs unreadable) lists every DMO | R; HOST fallback |
Verification (2026-11-06, `build-parked` Release `skate3_deck_viewer.vcxproj`, MSBuild, no warnings; hidden runs, scratch profile,
logs `dmo_run1..3.log`, `dmo_park1..2.log` in the session scratchpad):
* University (`--menu-screen ObjectDropper`, X, A, D-pad up, A): `WORLD_SPAWNER LW ModelMan (dist_university): DMO_Global (83
  Instance_DMO), DMO_University (21 Instance_DMO) -> 104 DMO models`, `DROPPER menu catalogue: ... 86 items ... LW ModelMan: ... 32`;
  `DMO_PHYSICS spawn ab_DMO_GLBL_ConstructionBarrier: mass 50 kg (characteristics construction_barrier), group 12, material
  0.75/0.74/0.4, 3 hull boxes + 1 mesh bounds`; held at y 77.69 -> falls (|v| 4.9 at 0.5 s), bounces, `asleep (rest guard) ... t 188:
  origin 294.642,74.0664,-431.102 ... fell 3.6239 m`, SKATER.P record written at that origin.
* Tilted (RT + stick up: up 0,0.362,0.932, 69 degrees from upright) held at y 79.19: lands on its edge (w 5 rad/s), topples,
  `asleep ... t 246: origin 294.691,74.0989,-428.833 up -0.035,-0.338,0.940 ... fell 5.09 m, 110 degrees from upright` (2.8 m
  sideways). The next run restores both: `WORLD_SPAWNER restored ... origin 294.642,74.0664,-431.102 up 0.0002,1,0.0002` and `...
  294.691,74.0989,-428.833 up -0.0354,-0.338,0.940` (equal to the asleep transforms).
* skate.Park (`dist_startpark_full`, catalogue RT RT A A, D-pad up, A): `DMO_PHYSICS spawn aa_DMO_DT_BenchFlat: mass 50 kg
  (characteristics benchnoback)`, falls 6.2 m (10.9 m/s at the floor), rebounds at 5.47 m/s (restitution 0.5), `asleep ... t 240:
  origin -64.0135,0.0083,-0.0010 ... energy 3.1e-06, cool 2` (TU3's own freeze rule), `PARK_EDITOR placed 1 item(s); park 257
  pieces, 4 objects`. Not run: Save Park with a settled DMO (the rows are the park block B record's), a DMO stacked on another,
  RB-pushing a settled prop. Not checked visually. Diagnostic: `SKATE3_DMO_TRACE=1` logs every tick.

### 5.13 DMOs and the skater in one simulation: pools, pipelines, wake and sleep (2026-11-06, IDA copy `sk83_tu3-pe-dmo2.i64`, dumps `pe-dmo2/run1..run7`)
**Pools and pipelines (R, `Island::InitWorld` 82764FE8; Island offsets as Hex-Rays prints them, buffer[X] = Island + X + 160).**
SkaterPool (buffer[21724]; the skater and the board: `Island::AddSkaterBody` 82768728, edge-cos bend 0.999 or -1), DMOPool (buffer[21728],
`Sk8::Physics::DynamicPool` 82777620 = AssemblyPool + extras; `Island::AddDMOBody` 827687D8: edge-cos bend 0.999), HookPool, PedestrianPool,
VehiclePool, all in the one `SimulationManager`. Pipelines: SkaterGround (SkaterPool vs GroundPool), DmoGround x 2 (DMOPool vs the
GroundPool and vs a second ground collection; Params assembliesPerJob 5, **applyObjectFixes 1**; the skater's 0), SkaterSkater,
**SkaterDmo** (`AssemblyAssemblyCollisionPipeline` 82DC1730 over SkaterPool x DMOPool; job entry Island buffer[21928] =
`Sk8::Physics::SkaterDMOCollisionJob` 8277DBD0, shared with SkaterVehicle), SkaterPedestrian, **DmoDmo** (intra-pool; job
`EA::Physics::AssemblyAssemblyCollisionJob` 8277AB70; Params additionalPadding **0.15**, the others 0), DmoPedestrian, DmoVehicle,
Pedestrian, PedestrianVehicle. Every pipeline gets the island's 21 x 21 culling table (`InitCullingTable` 82765EF0 writes it into each;
the port's `native_collision_groups_allow`). Per frame: 82763EE0 runs DmoGround x 2, DmoDmo, PedestrianGround, DmoPedestrian, DmoVehicle,
PedestrianVehicle, Pedestrian (mode 3); 827641A0 runs SkaterGround, SkaterDmo, SkaterSkater; then 82763B08 (thaw, islands, solver job)
and `Step_Solver3` 82763D18 (`FreezeIfNecessary` when mFlags == FLAG_Both).
**The serialised assembly (R, `SerialisedAssembly::Create` 82DC3A68 / `Update` 82DC4158 / `VolumeData::Initialize` 82DC4588).** Header:
+0x04 numRigidBodies, +0x08 numStatic (parts with state & 1), +0x0C group (assembly m_groupID), +0x18 **allPartsFrozen** (every part's
state & 2), +0x1C the assembly, +0x20 / +0x30 the AABB (union of `EA::Physics::CalculatePartBBox` 82DC1530 over the box entries; a
ClusteredMesh entry adds none). 224-byte entries from +0x60: +0 rigid-body index, +4 type, +16 the Volume, +112 padding **0.05**, +116
material, +128 surface id, +144 the part transform, +208 enabled (flags & 1), +212 group (part userData), +216 frozen (state & 2). A
type-6 part volume is flattened: a 0x80006 ClusteredMesh child stays one type-6 entry, a 0x80002 child adds its boxes. A DMO's assembly
group and every part's userData = 12 / 14 (`cLivingWorldCollisionBody::Create` 82E0E338 / 82E0E3E8).
**DMO vs world (R).** The ground worker 8277C5D8 skips an assembly with allPartsFrozen (8277C748) or numStatic == numRigidBodies, and every
type-6 entry (8277C7EC): a DMO meets the world with its hull boxes only. isObject = the job's applyObjectFixes (Run 827771E8 job +0x59
-> tester +0x3D -> `Sk8ComputeContactPoints` 8277B720 -> `FixUpTriangleResult`): 1 for the DMOs (flat edges accepted, disabled vertices
kept), 0 for the skater.
**DMO vs DMO (R, 8277AB70 + 8277A508).** Per assembly pair (A < B within the pool): AABBs overlap; skipped when both allPartsFrozen
(8277AEF8), both all-static, or frozen vs all-static; culling table on the assembly groups. Entries: type 6 skipped on both sides, enabled
(or a single entry), culling table on the entry groups, entry boxes (82777E70) overlap; padding = (0.05 + 0.05) + 0.15; material =
`CombineMaterials` 82763078 (max, max, min); `rw::collision::ComputeContactPoints` 82AD43A8 with the job ConstantData {k5_OSideJumpScalar
0.5, 0x3F7FBE77 0.999, kSkaterLowBlendCullThresh 0.01} (8209975C / 820D71E8 hold 0.5 / 0.01); each row `rw::physics::Contact::IsValid`
827794B0 (0 <= restitution <= 1, dynamic friction >= 0, static >= dynamic, two bodies, the frame orthonormal within 2^-16) else dropped.
The pair's frozen bodies keep their state copy (2): they do not move in this solve.
**Skater vs DMO (R, 8277DBD0 -> 8277DA38 -> 8277D4A8).** Per (SkaterPool assembly, DMO assembly): AABBs overlap, culling table on the
assembly groups; the pair is recorded for the islands. 8277DA38 walks the DMO's entries and takes ONLY type-6 ones (the ClusteredMesh;
the boxes take no part): culling table on (skater entry 0's group, mesh group); `GetClusteredMesh` 8277D318 (the mesh at the entry's part
transform), `BoxTest<TriangleCache,1>` 8277E288 / `RipTriangles` 8277E430 over the skater assembly's AABB, then 8277D4A8 per triangle and
skater entry (non-type-6, enabled or single, culling table on the entry group, the entry's 82777E70 box against the triangle's): material =
the entry's {max(mus, 0), max(mud, 0), fsel(res, 0, res) = min(res, 0)} (the constant at 82165A10 is 0.0: CombineMaterials with a zero
material, the DMO's material plays no part); padding = 0.05 + min(max(approach, 0), 0.5) (the ground's separation term, 1/60 at
820849C8); `rw::collision::SkaterDmoComputeContactPoints` 8277CF90 = 8277B720 with isObject 0 that publishes nothing when the fixup
rejects; ConstantData {0.5, 0.999, 0.01}; rows straight into the job's ContactCache (no TempContactBuffer), at most min(job +28, 80) per
job; body A = the skater part, B = the DMO part; **when the DMO entry is frozen the row's copy of B's state (+188) is 4**, so the frozen
DMO is dynamic in this solve; IsValid.
**Wake (R).** A pair test that wrote a row (before IsValid) appends each allPartsFrozen assembly to `SimulationManager::mThawList` (+0x70
buffer, +0x74 counter, +0x78 maximum 1000; 8277AB70 both sides, 8277DBD0 the DMO; reset in `StartFrame` 82DC2FB8). 82763B08 (mode 3),
before `PartitionAssembliesInIslands` 82DC3820 and `CreateSimulationIslandTables`, runs `rw::physics::Part::Activate` 82ADF7B8 on every
part of every thawed assembly: state (s & 7) == 2 -> moved from the frozen to the active list, state (s & 8) | 4; then the cool counter
(+0xAC) = 0. No velocity or impulse threshold: any row wakes. `SkateboardBody::UpdatePostPhysics` 82C07D20 activates the board's parts
every frame (the board never sleeps) and counts a contact with any other assembly as a board ground contact (groups 12 -> collision flag
0x10000000, 13 / 14 -> 0x20000000 and contactNormalValid = 0, 11 -> 0x8000000).
**Sleep (R).** `RigidBody::DynamicUpdate` 82AE6590 (active list only, `DynamicUpdateJob` 82DC30D0) counts frames with energy < MinEnergy
1e-5 (capped at CoolDown 2); `FreezeIfNecessary` 82DC3130 freezes up to 100 active bodies with counter >= 2: state (s & 8) | 2, counter =
m_CoolDown, the words kept. Islands (82DC3820) only partition the solve; nothing sleeps per island.
**What the skater feels (R / I).** The rows are solved with the skater's in the same Horus passes: the DMO's mass (50 kg barrier, 100 kg
kicker, 250 kg quarter pipe) and inertia against the part's, the part's own friction, no restitution; the DMO's characteristics friction /
restitution only act against the world and other DMOs.
**Port (`viewer/examples/dmo_physics.hpp`, `include/skate3/deck_lab.hpp` / `src/deck_lab.cpp` BodyPool, `tools/deck_viewer/main.cpp`
`dropper_live`, `park_session::object_ranges`, `wallride.hpp` / `wipeout_owner.hpp`).** Every prop with a body is in one pool: committed
props fall in it, restored / released / skate.Park objects join it frozen, a frozen prop stays in it. The DeckLab calls the pool inside
`tick()`: `owns_triangle` keeps the pool's triangles out of the board's / skater's world queries (a settled prop's triangles stay in the
collision world for the line queries, re-uploaded only when it settles > 5 mm away: HOST; 5.14: every prop where it is now, moved in
place each step), `contacts` after the lab's own rows (reaction
ids after the external capsules) = DmoGround (boxes, isObject 1, frozen skipped), DmoDmo (as above), SkaterDmo (board then skater volumes
against each DMO's mesh, 80 rows), then the thaw; the rows are compiled with the lab's and solved in its passes; `integrate` = DynamicUpdate
of the active bodies, FreezeIfNecessary, the rest guard and the reset. Board reports (82C07D20) and the skeleton feedback count a pool body
as the world (other group 12 / 14). Without a lab tick (the editors) `step()` runs the pool alone (25 iterations). Labels:
| item | label |
|---|---|
| pools, pipelines, entry filters, padding 0.05 / 0.15, ConstantData, isObject, materials, the 80-row cap, IsValid's material / body test, frozen-state copy, thaw list, Part::Activate, FreezeIfNecessary | R |
| the skater / board assembly box = union of its volumes' 82777E70 boxes (TU3: the header box of 82DC1530); entry 0's group = the first live volume's | I |
| restored props join frozen (the BodyState TU3 passes for a restored DMO) | I |
| the rows' order in the solve, the coupled solve's iterations, IsValid's frame test | superseded by 5.14: iterations 50 and the islands R, IsValid complete R, the order across pipelines I (kick order) |
| the box surface ids (tag 0) | P (TU3: VolumeData +128 = Volume +0x58, 82DC4588; only the contact tag, no physics) |
| rest guard (in contact and within 5 mm / 0.5 degrees of one pose for 60 ticks -> frozen) | removed by 5.14: the jitter is TU3's own 50-row reduction on the static ground; the host's later rest notice is removed as well (5.14: line queries and saves) |
| the 30 s guard | removed |
| collision flags 0x10000000 / 0x20000000 and contactNormalValid = 0 of 82C07D20 for DMO contacts | not ported |
Verification (2026-11-06, `build-parked` Release `skate3_deck_viewer.vcxproj` (MSBuild, no warnings) and ALL_BUILD; ctest `-R
"physics|contact|board|skater|deck|seam|park"` 44 / 44 passed; hidden runs, logs `dmo2_*.log` in the session scratchpad, University with a
fresh profile copy and the HOST layout restored afterwards):
* Seam ride (dist_startpark, `pads_noisy.layout`, `pads_ride.txt`, 1000 frames): the POS trace is identical to the build before the change
  and to `pads_fused.log` (332 common lines).
* Ride into a frozen ConstructionBarrier (`--dropper-live-test ConstructionBarrier,8`, push script): the skater reaches it at 4.36 m/s and
  bounces back (vz -0.87); `woke ... SkaterPool in the step`, the barrier tips 15 degrees and slides 0.27 m, settles (rest guard), wakes on
  the next push and slides again (total 0.7 m along +z).
* KickerRampMedium dropped from 3 m: lands at 73.998 (ground 74.0002, the hull boxes' bottom = the mesh's), asleep by the rest guard 1 s
  after landing. Ridden at 4.36 m/s lip first (`--dropper-live-test KickerRampMedium,8,0`): the board rolls up the DMO's mesh (deck y 74.09
  -> 75.46, state 100 -> 200 -> 201 air, lands at tick 250), the ramp wakes and moves 1 mm; back first (`,180`): the skater bounces off
  (vz -0.91), the ramp is pushed 0.12 m (|v| 0.80 m/s) and freezes by TU3's own counter (cool 2, energy 3.2e-6).
* World spawner (FE state 55, `400:option,430:select,450:pad=up/30,490:pad=a/1`): a barrier released 9 m above a restored one lands on it,
  `woke ... (wake 1, 8 rows this step)` (the pool stepping alone while the spawner is open), the lower one is pushed 3 cm, the upper one
  rests on it at 110 degrees; the pair wakes each other a few times (TU3's rule: an active body's row thaws a frozen one) before both sleep.

### 5.14 The solve, the islands and resting props (2026-11-06, IDA copy `sk83_tu3-pe-dmo3.i64`, dumps `pe-dmo3/run1..run8`)
**Iterations (R).** `Island::Step_UpdatePrePhysics1` 82763E00 (called by 82859E70 every frame, before the pipelines) writes the simulation's
m_MaxIteration (+0xB0) = 50 when the Island's mFlags (+8) == 3, else 25 (82763E14..82763E44). Mode 3 is the offline game: 82763B08 runs
the thaw list and PartitionAssembliesInIslands only in mode 3 (else SetupSimulationIslandsForOnline), Step_Solver3 82763D18 freezes only
then. So the 25 of the Params (8275DCC8 -> SimulationManager 82DC2840) and Simulation::Initialize's 50 (82AE4A30) are overwritten every
frame: the skater, the board and the DMOs are all solved with 50 passes (the port's deck profile value). A field-store scan of the whole
image (`pe-dmo3/field_writers.py`, run5) finds no other writer of m_MinEnergy (+0xAC) or m_CoolDown (+0xA8) than 82AE4A30 / 82DC2840:
1e-5 / 2 stand.
**Islands (R).** 82764480 sets SimulationManager mMaxIslands (+0x54) = 10 in mode 3 (7 / 2 otherwise); PopulateJobTree 82DC35E0 builds the
contact / joint / drive compilers, one job per island (82DC3098 -> `Simulation::HorusPipelineIslandUsingIndirectJacobians` 82AE30F0:
m_MaxIteration passes, each over the island's contacts, joints, drives) and DynamicUpdate. `PartitionAssembliesInIslands` 82DC3820 unions
the SimulationManager's mAssemblyPairs (recorded by the assembly-assembly jobs), numbering new islands round-robin modulo mMaxIslands,
and writes the id of every rigid body of a paired assembly into the RigidBodySimulationIslandMap (82763B08 first sets -1 for the parts of
the pool at Island+0x558C). `CreateSimulationIslandTables` 82AE5358 puts each active body in its island, each contact row (256-byte
uncompiled rows) in the island of its body at +12 or, when that is -1, of the body at +28, joints and drives with an active body likewise,
all appended in the global row order. Islands share no dynamic body, so the result equals one Gauss-Seidel loop over all rows in the
global order (the static body's reaction block is shared and zeroed after the solve, Step_Solver3); a prop the SkaterPool does not touch
is in another island than the skater.
**The rows' order (R / I).** In mode 3, AssemblyGroundCollisionPipeline::Run 827771E8 (and the assembly pipelines) give each job the
SimulationManager's mContactCache = {the simulation's m_CJ_Stack, &m_CT_Count, m_CT_Max} (82DC2840) when no cache array is passed (82763EE0
and 827641A0 pass none in mode 3); a job's TempContactBuffer flush 8277B428 reserves rows with an atomic add on m_CT_Count and copies them.
The 23 ContactCacheWrappers of 82765AA0 (capacities 827631C8: 0..5 and 10..15 200 rows, 20 / 21 80 or 480, 22 40 or 240) are only used
outside mode 3, where 82764480 appends them cache by cache (82764420). So the offline game's global order is the order in which the jobs
flush: no fixed code order. The kick order (I): 82859E70 runs 82763EE0 (DmoGround #1 Island+0x5598, DmoGround #2 +0x55A0, DmoDmo +0x55B4,
then the pedestrian / vehicle pipelines) before the skater physics stages, and 8275EB10 later runs 827641A0 (SkaterGround +0x559C, SkaterDmo
+0x55A8, SkaterSkater +0x55A4, SkaterPedestrian, SkaterVehicle).
**Contact::IsValid (R).** 827794B0: every word of the points (+0x00, +0x10), the relative velocity (+0x50), the normal and tangents (+0x20,
+0x30, +0x40), restitution (+0x2C), dynamic (+0x4C) and static friction (+0x3C) ordered (fcmpu x, x); 0 <= restitution <= 1 (82165A10 0.0,
8231A844 1.0), dynamic >= 0, static >= dynamic; `rw::math::fpu::GetOrthogonalError<float>` 8277B4D0 of {normal, t0, t1}: P = `Mult` 8277B5B0
(M, M^T) (per element a two-fmadds chain in the listing's order), per row e = (P_ii - 1)^2 + the off-diagonal squares, result e0^2 + (e2^2 +
e1^2), valid within [-2^-16, 2^-16] (822F8F40 / 82098D0C; NaN fails); two bodies. Callers: 8277A508 (DmoDmo), 8277D4A8 (SkaterDmo); the
ground rows are not tested.
**The ground rows of a resting DMO (R).** Worker 8277C5D8 (one TempContactBuffer per job of 5 assemblies; the job words from Run 827771E8):
buffer capacity = min(job +0x24 = Run r6 (-1 for every ground pipeline in mode 3), m_CT_Max); duplicate threshold job +0x28 = f1 = -1.0
(8216DEE0: no 82779C18 test); allow-flush job +0x2C = Params allowMultipleContactWrites (Params +4 -> pipeline +0x390: 1 for both DmoGround
pipelines, 0 for SkaterGround, InitWorld stores 82765410..82765420 / 82765538..82765544); deferred reduction job +0x2D = Run r8: DmoGround #1 1,
DmoGround #2 0 (82763F30 / 82763F50), SkaterGround 1. Triangles: BoxTest 8277CAA0 over the assembly box -> RipTriangles 8277CC48 ->
UnitGetOverlappingGPInstances 82778238 (quads as two triangles) -> the tester's cache of 20 (8277BAC0 runs RunIntersectionTests 8277BC58
when it is full): triangle-major, entries in order. Buffer 82779D60: 50 rows; at 50 it flushes (82779E40) when allowed, reducing first
when the deferred byte is set: 82779EB0 groups rows of one body pair whose normals agree within 0.999 and whose A or B points lie within
0.01 m of the first row's plane (8277A208, min(|n.dA|, |n.dB|)), and a group of more than 4 keeps 827798F8's deepest, farthest, largest-area
and fourth rows; the rest is published in the original order. VolumeData::Initialize 82DC4588: padding = kHighFreqOffset 0.05, surface
id = Volume +0x58, enabled = flags +0x5C bit 0. No warm start (the compiled rows' accumulated impulses start at 0), no persistent
manifold, and ContactBatchBuild 82AE10C8 compiles every row. All of this is what the port already does (world_contacts.cpp, dmo_physics).
**The second ground (R).** World 8275D4B0 creates the "TerrainPool" (World+0x30, a 750-mesh collection 82775B80) besides the GroundPool
(World+0x2C). WorldStreamerView::AddVolume 82776B58 adds streamed world instances to the GroundPool; 82776238 (the terrain view's add,
through 82866F30) adds each committed park terrain piece's own volume to the TerrainPool; SkateParkView 827765C0 fuses the TerrainPool's
pieces (entry flag & 2 skipped) with 828728B8 and appends the fused mesh to the GroundPool (ClusteredMeshData::Reset). DmoGround #1 queries
the GroundPool (collection list Island+0x5D60), DmoGround #2 the TerrainPool (Island+0x5D80): a DMO on park terrain gets the fused mesh's
rows reduced and the pieces' own rows unreduced. The skater's ground pipeline queries only the GroundPool. Island::AcquireLineBatch 82764AB0
(line queries): flag 1 the GroundPool, 2 the DMOPool (awake or frozen), 4 the VehiclePool (CORRECTED 5.17; was "the PedestrianPool"),
8 the TerrainPool.
**Why the KickerRampMedium kept moving (port investigation, University).** The kicker's hull is 15 boxes (a 1 cm base plate and 14 thin
slices tilted 1-36 degrees, `SKATE3_DMO_RAW` prints them as DMO_BOX); University's ground under it is long sliver triangles (cluster 88,
units 51..59, about 1.5 x 26 m). At rest the base plate and the low slices give 98 raw rows (all above the ground) or 126..135 (some 1.8 mm
below) per step, so the 50-row buffer flushes 2 or 3 times and each batch is cut to 4 rows: 8 / 12 rows, among them face corners of slices
tilted 2-6 degrees 7-14 cm above the ground (box_feature 82AD7A98 treats a box within 11.5 degrees of the normal as a face), while support
points elsewhere are lost; the body rocks between 2 mm below and 0.3 mm above (|v| 0.07 / 0.03 m/s, energy 1e-3..8e-3). Experiments
(diagnostic switches, removed): restitution 0, the triangles reversed or rotated, 50 iterations: still rocking; without the reduction
(every raw row) the kicker sleeps by the counter 20 steps after landing. Every element of that path is TU3's (the addresses above, the
SAT 82ACF950, the face clip 82ACCEF0, the select 827798F8), so TU3's DmoGround #1 produces the same batches for this hull on this ground:
TU3 keeps such a body awake too (I: identical rows; the outcome depends on the landing pose, 5.13's pushed kicker slept by the counter).
On park terrain pieces DmoGround #2's unreduced rows support it.
**Line queries see every DMO where it is (2026-11-06, IDA copy `sk83_tu3-pe-dmo4.i64`, dumps `pe-dmo4/run1..run12`, scripts
`pe-dmo4/dump.py` (+ caller walk SKATE_UP) and `pe-dmo4/scan.py` (virtual-call scan); R unless marked).** `Island::AcquireLineBatch`
82764AB0 (slot 0x4C of the Island vtable at 0x82310680, I: it follows the 30-slot IIsland vtable 0x82310608; its `batchID` argument is
unused) builds one `ClusteredMeshLineBatch` (82775D38 ->
8276D7F0) per flag: 1 the World's GroundPool collection, 2 the DMOPool's collection (Island buffer[21728] + 1056: the pool's assemblies,
so every DMO body in the pool at its current part transform, active or frozen; a frozen body stays in the pool, 5.13), 4 the
VehiclePool (mode 3 only; CORRECTED 5.17: Island buffer[21732] = Island+0x5584 is the VehiclePool), 8 the TerrainPool; several flags -> an `AggregateLineBatch` (827697F0). Callers reach it through the
world wrapper 8275E3A8 (vt+0x3C of the workspace object: `(island via vt+36 / +44)->AcquireLineBatch(r4, flags = r5)`, flags forced
to 3 when the wrapper's byte +16 is set, NF what sets it). Flags of the callers read: `SkaterManager::AdjustSpawnPosition` 82598428
(the respawn / spawn placement: a line 0.75 m up to 500 m down, +0.15) **7**, `NISManager::GetGroundPositionAndOrientationAtLocation`
828600C0 **7**, `PlayerGrabSpline::SpawnLineBatch` 82D744F8 **7**, `GrabSplineQueryManager::AddDeferredInteractableObjectQuery`
8275FD00 **2**, the object provider's pick 82882BC8 **3**, the session-marker test 8286E308 **11** then **8**, the GodHand camera sweep
82886500 **1** (GroundPool only: the editor camera does not see DMOs; NF the gameplay camera's flags). So the respawn, the
placement / pick and the grab tests see a DMO where its body is this frame, falling, rocking or asleep; the 5.14 rest notice (a body
resting 60 steps within 5 mm / 0.5 degrees reported to the host) has no TU3 counterpart and is removed.
**When open-world props are saved (R).** `DynamicObjectsBackEnd::SaveData` 82510698 is only reached through the profile savable's
vtable (0x822FDC28, entry 0x822FDC80; savable 5 of the profile registry, SAVE_PROFILE_AND_CONTAINER.md), i.e. in every profile save
(`SaveLoadManager::SaveCommands` 825244D0, the profile case). Profile saves come from the InitAutosave message (cMsgInitAutosave
0x478AA499 -> `FrontEndManager::ReceiveInitAutosaveMsg` 825DE0B8 -> TrySaveLoad 82524420), posted by the challenge native
`TriggerAutoSave` 82855B18 (Lua native table entry 0x82314F8C), the message's Lua binding 823A5178, the profile / skater edit screens
82651B40 / 82653960 and the career screens 827CD298 / 827CF570, and from the Options screen's leave 8260D158 (RequestSave). Not a save
event: leaving the spawner (S.OnLeave 825C5EA0: G.Leave 8288B9E8, the TeleportManager reset, sim message 0x7949DAC1, vt+60; no
SaveLoadManager call). The other RequestSave 825232B0 callers are Save Park (82511FC0, from flow 8270A398 / 82709F60: block B of the
park), a photo (82614940) and two replay / video states (82616000, 82629000). World unload: no save request found on that path (I: the
persistence table stays in LWDynamicObjectLocatorMan and is written by the next profile save; NF what 828A2A08 does with it). What is
written: SaveData copies the persistence table as it is (5.9), and `LWDynamicObjectMan::UpdateTransforms(float dT)` 82C49958 (entry
0x823232AC of the vtable 0x82323288; I: run every frame, from its name and dT argument, its virtual caller not traced; it increments the
table's mTick +115056 per call) calls
`UpdateObjectPersistentData` 82C50950 for every live dynamic object each frame: for a locator with persistence (+0x98 bit 0x40) it
sets the record's current transform from the object's `GetTransform` (vt+0x1C, `tLocatorData::SetTransform`) and safety (vt+0x88),
adding the record (AddLocatorToPersistence, 512 cap with the priority queue) or updating it (SetLocatorPersistenceData), or removing it
when the safety is 0 / -1 or the priority 0. So an awake prop is saved at its transform of the last update before the save (I: the
frame before), a frozen one where it froze. Park props: Save Park's block B (825121E8 -> 82884F18 / 82884890) reads the DmoSimManager's objects at the save (I: their
current matrices).
**Port (`dmo_physics.hpp`, `deck_lab.hpp` / `deck_lab.cpp` BodyPool, `main.cpp` `dmo_physics::terrain_pool` and the host follow loop).**
| item | port | label |
|---|---|---|
| m_MaxIteration | 50 (`Settings::iterations`; the lab's profile 50) for the lab's loop, the pool's other islands and `step()` | R |
| islands | `DeckLab::tick`: a pool body reached from the lab through a SkaterDmo row (or DMO-DMO rows to one, union-find) is solved in the lab's loop; the other pool rows in a loop of their own after it, with their own reactions; with no SkaterDmo row the lab's loop is unchanged | R |
| order in the lab's island | the pool's DmoGround / DmoDmo rows, the lab's ground rows (board, skater), the SkaterDmo rows, the lab's other rows (`BodyPool::contacts` returns `PoolContacts{pool, skater}`) | I (kick order) |
| Contact::IsValid | complete: NaN tests, material, GetOrthogonalError (`orthogonal_error`, the listing's fmadds order) | R |
| ground padding | VolumeData 0.05 (`Settings::volume_padding`) | R |
| DmoGround #1 | the collision world (static + fused park + settled props, pool triangles left out), deferred reduction 1 | R |
| DmoGround #2 | `terrain_pool` (host: the live park's pieces in `view_order`, their own meshes at their rows, held pieces left out; a `--park-layout` stand-in layout is static geometry, not a live park, so it has none), own buffer, deferred reduction 0, after #1 | R; I (the pool's piece order); IgnoreFuser pieces are in the TerrainPool only (5.15; before: also in the port's collision world) |
| rest guard | removed: no physics freeze but FreezeIfNecessary | R |
| rest notice | removed (2026-11-06, the line queries and saves above): no TU3 counterpart | R |
| line queries (82764AB0 flag 2) | every placed prop (falling, awake, frozen; not the carried one) is in the host's collision world where its body is now: `CollisionWorld::set_dynamic(triangles, bodies)` keeps each prop's (and each live park object's) triangles as a body range out of the dynamic tree with its own box, `move_dynamic` replaces a range in place (cost: the moved prop's triangles); `dropper_live::place_triangles` runs after every step that moved a body (`Body::moves`), a park object's also into `park_session::collision`; debug_raycast / sphere_cast / query_bounds test the ranges; the lab's and the pool's contact queries still leave them out (`owned`, now from the commit on) | R (rule); HOST (the host's queries: camera, GodHand, ground probes, the dropper's) |
| world copies | the off-board / respawn BoardWorld, grind rails and grab splines (`dropper_live::dirty`, ~0.4 s on University) are synced when a body freezes or resets > 5 mm from where they had it, from `resting_asset` (the collision without the props whose bodies are awake or not yet in the pool) | HOST (TU3's respawn line, 82598428 flags 7, would see an awake prop where it is) |
| open-world save | `world_spawner::persist` into every profile save (`ProfileSave::set_before_write`, main.cpp): the live props of every open-world map loaded this process at their current transforms; the port's profile saves: settings (Options leave), Edit Skater, team, career, unlock writes, `--autosave-at FRAME` (HOST stand-in for InitAutosave); no longer on each place / delete (the HOST layout file still is, and on a freeze > 5 mm away) | R (events, transform); I (the port's events map to TU3's); 5.16: spawned props are not saved (the null locator id, R) |
| park save | Save Park reads `park_session::park.objects`, whose rows follow the body every step and on freeze | R / I (5.14 above) |
Diagnostics: `SKATE3_DMO_ROWS=N` / `SKATE3_DMO_ROWS_FROM=step` (published rows), `SKATE3_DMO_RAW=N` (every box / triangle pair's rows before the
reduction, from a separate buffer, and the hull boxes), `SKATE3_DMO_TRACE=1` (every tick).
Verification (2026-11-06, `build-parked` Release `skate3_deck_viewer.vcxproj` and ALL_BUILD (MSBuild, no warnings); `ctest -C Release -j 4`
158 / 158 (a 158th test, anim_pose_tu3_interpreter, came from another session); hidden runs, logs `dmo3_*.log` / `fin_*.log` in the session
scratchpad, `private/parks/StartPark.layout` and University.layout restored after each run):
* 5-pad seam ride (dist_startpark, `pads_noisy.layout`, `pads_ride.txt`, 1000 frames): the POS trace's 332 lines common with `pads_fused.log`
  are identical; Starter Full ride (dist_startpark_full, `seam_ride.txt`, 1300 frames): the first 120 trace lines identical to
  `full_final2.log`.
* KickerRampMedium dropped 3 m in the live Starter Full park (`--dropper-live-test KickerRampMedium,8,0,3`, on a terrain piece): the
  TerrainPool gives 12 piece triangles and 195 unreduced rows; `asleep ... t 87 ... energy 5.1e-08, rows 173 ..., cool 2` (TU3's counter,
  27 steps after landing). A ConstructionBarrier dropped there: `asleep ... t 133 ... energy 1.3e-06, rows 90 ..., cool 2`.
* The same drop on University (static ground only): rows 8 / 12, |v| 0.07 / 0.03, energy 8e-3 after 750 steps, never frozen (as TU3's
  identical batches); the host notice at t 139 makes it solid (collision 200 -> 328 triangles). A ConstructionBarrier dropped 3 m there:
  rows 4, |v| 0.015, awake, notice at t 181. The two restored barriers next to the University spawn: woken by the skater 4 .. 7 times and
  `asleep ... cool 2` 12 .. 23 steps after each wake; pushed on by the riding skater (`pads_ride.txt`) they creep 0.4 m along +z and the
  host notices them each time they stop.
* The skater riding into props in the live park (Starter Full spawn and `seam_ride.txt`, the prop 8 m ahead on the floor pieces; the
  SkaterDmo rows put the prop in the lab's loop): KickerRampMedium lip first (`,8,0`) - the board rolls up its mesh (state 201 at tick 170,
  deck y 3.85), lands at tick 230 and rides on; the kicker wakes on each contact (1 .. 11 rows) and is `asleep ... cool 2` 8 steps later.
  Back first (`,180`): the skater stops against it at 5.1 m/s and stays pressed to it; the kicker wakes, moves 2.5 cm and sleeps by the
  counter 8 .. 13 steps after each wake. ConstructionBarrier (`,8`): the skater bounces off (-0.9 m/s at tick 170), the barrier wakes on
  each contact, stays within 1 mm and sleeps by the counter 12 .. 18 steps after each wake.

Verification of the line-query / save port (2026-11-06, `build-parked` Release: `skate3_deck_viewer.vcxproj` and ALL_BUILD through
MSBuild, no warnings; `ctest -C Release -j 4` 158 / 158, `collision_contracts` with the new body-range checks (136 checks); hidden runs
of a copy of the exe, logs `dmo4_*.log` in the session scratchpad, `private/parks/University.layout` restored after each run, scratch
profile copies):
* 5-pad seam ride (dist_startpark, `pads_noisy.layout`, `pads_ride.txt`, 1000 frames): the trace's 332 lines identical to `pads_fused.log`;
  Starter Full ride (dist_startpark_full, `seam_ride.txt`, 1300 frames): the first 120 trace lines identical to `full_final2.log`.
* University, `--dropper-live-test KickerRampMedium,8,0,3 --autosave-at 700`, `SKATE3_DMO_LINE=60` (a host line query down onto each
  moved body): the kicker lands and stays awake (rows 8, |v| 0.07, energy 8e-3 through t 1290, no notice); `DMO_LINE
  bq_DMO_glbl_KickerRampMedium move 120 (awake): a line down from 294.64,77.269,-424.474 hits triangle 1133908 (a pool prop's) at y
  74.281090` and the same at every logged move to 1260 (the restored barriers, frozen after each skater wake: `hits triangle 1133747 (a
  pool prop's) at y 74.788`). At frame 700 the profile save writes `WORLD_SPAWNER record bq_DMO_glbl_KickerRampMedium origin
  294.018,74.0005,-423.761 up 0.000997,0.999998,0.001537 (a DMO pool body)`, `saved 3 props of University ... (3 records; the profile
  save 82510698)` while the body is awake. With `SKATE3_DMO_TRACE=1` the record equals the last tick before the save (`tick ... t 1310:
  origin 294.018,73.998,-423.761 up -0.0014403,0.999998,0.00139544` -> `record ... origin 294.018,73.998,-423.761 up
  -0.0014403,0.999998,0.00139544`). The next run from that SKATER.P: `WORLD_SPAWNER restored bq_DMO_glbl_KickerRampMedium origin
  294.018,73.998,-423.761 up -0.0014403,0.999998,0.00139544`, `3 records, 3 placed props in University`, the kicker joins the pool asleep.
  The committed kicker is left out of the world copies while awake (`DROPPER worlds synced ... 1133977 triangles` once at the commit).
* Starter Full park object (template `bc_DMO_UN_DumpsterClosed`, the skater pushed into it from -13.3,0.07,3.2): `woke ... SkaterPool in
  the step`, `DMO_LINE bc_DMO_UN_DumpsterClosed move 1 .. 160 (awake / frozen): ... hits triangle 70347 / 70357 (a pool prop's)` at the
  body's pose each step (the ParkState rows and `park_session::collision` follow it), asleep by the counter after each wake. Note: woken,
  it drops 0.189 m from its template matrix (y 0.0008) onto the floor and rests at y -0.1885 (physics as before; not investigated).
Every run `SHUTDOWN clean ... validation_messages=0`, exit 0. Not checked: the GodHand camera with a prop in view (TU3 sweeps the
GroundPool only, flag 1; the port's camera sees the props, unchanged), Save Park with an awake object, a visual check.

### 5.16 The skater's contact buffer, the camera's line flags, spawned DMOs' locators, world unload, the ground material, the board's DMO flags (2026-11-06, IDA copy `sk83_tu3-pe-phys8.i64`, outputs `pe-phys8/scan1..3`, `run1..7`; scripts `pe-phys8/scan.py` (virtual calls, + r6 and an object-offset filter), `disasm.py` (raw ranges))
**SkaterGround flushes, it does not drop (R; corrects 5.14 and 6.7).** `AssemblyGroundCollisionPipeline` ctor 827770B0 copies the five
Params words to pipeline +0x38C..+0x39C (Params +0 assembliesPerJob, +4 allowMultipleContactWrites, +0x10 applyObjectFixes); Run
827771E8 copies +0x390 to job +0x2C (82777390) and the worker 8277C5D8 to TempContactBuffer +0x328C (8277C68C). InitWorld 82764FE8 fills
the SkaterGround Params at 827654A8..827654B4 with r20 / r30 / r29 = 2 / 1 / 0 (82765028 / 82765014 / 8276501C): {assembliesPerJob 2,
allowMultipleContactWrites **1**, 0, 0, applyObjectFixes 0}; DmoGround #1 / #2 {5, 1, 0, 0, 1}. The 0.0 stored at 82765540 / 82765544
belongs to the next pipeline, SkaterSkater (`AssemblyAssemblyCollisionPipeline`, 0x3A0 bytes, Params +4 = additionalPadding). So the
skater's buffer flushes like every ground pipeline's. For the record, 82779D60 (count +0, flushed +4, capacity +8 = min(job +0x24, job
+0x20), dropped +0xC, allow +0x328C, deferred +0x328D, full +0x328E): count + flushed >= capacity -> reduce once, then full: every later
row is counted and dropped; count >= 50 -> allow ? flush (82779E40: 82779EB0 when deferred, 8277B428, flushed += count, count = 0) :
full = 1 and the row is dropped; RunIntersectionTests 8277BC58 returns at the first refused row (8277BFA8 -> 8277C284), so a buffer
without flushing would keep the job's first 50 rows. **One buffer per job (R):** 8277C5D8 sets the buffer up once per job
(8277C654..8277C6A0) and flushes after an assembly only when job +0x28 > 0 (the ground pipelines pass -1.0), else once at the end of the
job: SkaterGround's two assemblies per job share the 50-row batches (I: the board and the skater are one job, SkaterPool slots 2k / 2k+1,
in the board-then-skater order the port publishes).
**The gameplay camera sees DMOs (R).** `GameCameraManager::CreateCameraManInstances` 82DF6590 builds the `CameraCollisionQueryServer`
(0x30 bytes, vtable 0x823295E8, island = manager +0xA8) and stores `island->AcquireLineBatch(6, flags 7)` (82DF663C li r5, 7; bctrl
82DF6670) at +0x20; every server method uses that batch (82DF30C0: one fat line Begin / AddTest / End / Sync / GetResult(0), the hit's
fraction +96 and +100; 82DF31C0: a list of `Iris::LineQueryParams` (48 bytes, radius +32); 82DF3290: their results). The
`DropPredictor` ctor 82DF81B0 acquires its own batch (10 lines, flags 7: 82DF8370 / 82DF8390, stored at +0x44; GatherDrops 82DF89B0
adds the 5 x 2 lines, radius 0.01 / 0.1). Flags 7 = 1 the GroundPool (the streamed world and the fused park) + 2 the DMOPool (every DMO
at its body, awake or frozen) + 4 the VehiclePool (CORRECTED 5.17); not 8 (the TerrainPool). The world wrapper 8275E3A8's callers (scan2: every
`Simulation+0xBC` vt+0x3C call) have no camera call; the camera goes to the island directly (vt+0x4C).
**The locator a spawned DMO gets (R).** A catalogue item (DMO provider 828827C0) is spawned by `82883828(DmoMgr, model, matrix, 0,
locator = qword_830BBB70)`, and its `Editor::SelectableObject` +0x20 is the same word; the commit 82882918 passes item +0x20 again,
the clone 82883258 passes qword_830BBB70, a pick-up of a world object (82882BC8: any non-static LW dynamic object under a flag-3 line
whose model is a catalogue item; item +0x20 = its vt+40 locator id) -> 82882988 passes the object's own id. qword_830BBB70 is
`RwHash64String("Null Asset ID")` (static initializer 82F80580; the same as the LW unit's qword_830C1318, 82F8CDB8): the null asset id.
82883828 writes the id to the `dynamicobjects` record +0x60, `CensusMan::SpawnDynamicObject` 826B8830 copies it to the spawn message
+0x70 (826B88D8 / 826B8958), the `DynamicObject` ctor 82C51E28 keeps `creationInfo->mLocatorID`; `OnSpawnComplete` 82C52718 attaches
to a locator only when the id is not the null id, and `UpdateObjectPersistentData` 82C50950 returns for the null id. So a DMO spawned
from the catalogue (or cloned) has no locator and is never in the persistence table: it is not saved (SKATER.P only holds that table,
5.9). 82883828 instead inserts such an object (null id only, 82883918..82883988) into the DmoSimManager's rbtree (+8, keyed by the
object id vt+8) and registers its model (8287F2C0); Reset All 82884100 walks exactly that rbtree (so a moved world object stays).
**World unload (R).** 828A2A08 (the world collection's unload handler) never touches the persistence table: for a skate.Park world it
calls the park backend reset 82511688 (-> 82883D48(DmoSimManager, 0, 1, 1), park pieces, newly-unlocked flags), then (in every world,
CORRECTED 5.17: not "else"), when `*(dword_83067080 + 708) == 0` (OnlineBackEnd +708, 5.17), 82883D48(DmoSimManager, 0, 1, 1) and
qword_82FFECB0 = 100: every object of the rbtree is
despawned (vt+36) and its model released, the rbtree cleared, the park's static locator chunk removed (RemoveLocatorsForStreamedLocatorChunk
82C4F408, +1076) and not respawned (a2 = 0). The table is cleared only by `DynamicObjectsBackEnd::DefaultData` 825107B8 /
`ResetAllDynamicObjects` 82510850; `RemoveAllLocators` 82C4F520 (826C15D8) destroys locators, not records. Each record carries its world
(+104 = `sGameInfo.worldFile` +28, set by 82C50950); `826C1618` (RecreateStreamedLocators + 82C4F9D8) recreates the locators of the
records whose +104 is the loaded world: a moved world object comes back where it was at that world's next load, a spawned DMO does not.
**The ground material (R).** The ground worker 8277C5D8 gives RunIntersectionTests a GroundData whose material is the .data words
0x83034F34 / 38 / 3C (read at 8277C724, 8277C868, 8277C880, 8277C860; no other reference, no writer) = {0.0, 0.0, 1.0} in the image;
8277BC58 combines max(part mus, ground), max(part mud, ground), min(part res, ground): a DMO (and the skater) meets the world with its
own material. The port's world material (the deck profile's) is the same three words.
**82C07D20's DMO flags (R).** For a report whose other body (record +76) is another entity's (+32 differs), the other part's group
(`*(*(other +24) +24)`) selects (82C0802C..82C080D0, flags = board +0x368): 12 -> 0x10000000 (plus 0x4000000 when board +0x20C0 bit 0x40
and +0x414 are set and 82D9C818's value . the normal > 1.0), 13 / 14 -> 0x20000000 and contactNormalValid[part] (board +0x2F0 + part) =
0, 11 -> 0x8000000, 4 -> 0x40000000 when the deck's y . normal > 0.92; then the record is handled as a ground contact (82C080D4).
**Port.**
| TU3 | port | label |
|---|---|---|
| SkaterGround allowMultipleContactWrites 1, one buffer per 2-assembly job | `DeckLab::tick` (deck_lab.cpp): the board's and the skater's ground rows go into ONE TempContactBuffer (was one each), flushed in 50-row reduced batches and once at the end; `SKATE3_GROUND_ROWS=1` prints the job's raw row count when it passes 50, at a new maximum and every 600 ticks | R (board first: 5.17) |
| camera flags 7 | the camera's `fat_line_query` over the whole collision world (static, the fused park, every prop / park object where its body is) = flags 1 + 2, unchanged; comment in main.cpp | R; 4 is the VehiclePool (5.17), no port geometry (the port's vehicles have no collision body); pedestrians are in the PedestrianPool, which no line batch reads (5.17) |
| spawned DMO locator = the null id | `world_spawner::Prop::locator` / `dropper_live::Drop::locator`: 0 (the null id) for a catalogue spawn or clone, a SKATER.P record's id for a restored prop, kept through pick-up / commit; `persist()` only rewrites the records of live props with a locator (their transform; the rest as read, byte for byte while unmoved) and never adds one (the FNV-1a id is gone); Reset All removes the null-id props only | R; HOST: the port has no streamed world DMOs, a record is restored as a prop (catalogue model inside the map's collision bounds) |
| world unload | at a map load the other open-world maps' null-id props are dropped (`WORLD_SPAWNER world X unloaded`), their locator props kept; the HOST layout file's `dmo:` lines are no longer read or written for an open-world map | R; I: a port map travel = a world unload; 5.17: the OnlineBackEnd +708 gate (0 offline), a deleted world object's record keeps its last transform and the object comes back at the next load |
| ground material | dmo_physics: the deck profile's world material, checked against TU3's {0, 0, 1} (a warning when they differ) | R |
| 82C07D20 group flags | `BoardContactReport::other_group` (wallride.hpp / wipeout_owner.hpp: the pool body's group), `BoardGround::update` (skeleton_feedback.hpp): 12 -> 0x10000000, 13 / 14 -> 0x20000000 and the wheel's normal invalid; main.cpp logs `BOARD_GROUND tick N: DMO collision flags` when they change | R; 5.17: 12's 0x4000000 sub-case and 11 (the pedestrian capsules routed to the board reports) ported; 4 not (no second board) |
Verification (2026-11-06, `build-parkbudget` reconfigured with `SKATE3_BUILD_DECK_VIEWER=ON`, Release, `skate3_deck_viewer.vcxproj` and
ALL_BUILD through MSBuild, no warnings; `ctest -C Release -j 4` 160 / 160; hidden runs of a scratch copy of the exe, a scratch profile
copy, logs `phys8/*.log` in the session scratchpad, `private/parks/*.layout` restored):
* Regression (a) (dist_startpark, `pads_noisy.layout`, `pads_ride.txt`, 1000 frames): the 332 trace lines identical to `pads_fused.log`;
  (b) (dist_startpark_full, `seam_ride.txt`, 1300 frames): the first 120 identical to `full_final2.log`. `SKATE3_GROUND_ROWS=1`: the job
  passes 50 rows once in each, at a landing: (a) tick 1020 `board 48 + skater 6 = 54 rows ... flushed mid-job`, (b) tick 887 `board 93
  + skater 2 = 95`; the shared buffer changes no tick (the skater's 2 / 6 rows form no coplanar group of more than 4, so the batch split
  reduces nothing different).
* University (`ledge1504_cases.txt` x_n_70_0, Easy: pushes, ollies onto the ledge, `GRIND tick 215: enter GrindFiveO` -> 50-50): max
  `board 33 + skater 1 = 34 rows` (tick 25, the spawn drop); the kerb (`nose_cases_hardcore.txt` k_265.6_90_m-0.7_10, 50-50 at tick 21):
  max `board 42 + skater 0 = 42` (tick 22). The skater's rows stay far below 50 when riding into a ledge / rail.
* University, the scratch profile with 2 restored barriers (records from earlier runs), `--dropper-live-test ConstructionBarrier,8
  --autosave-at 400`: the skater wakes the near barrier 7 times (6 mm); at the save `WORLD_SPAWNER record ab_DMO_GLBL_ConstructionBarrier
  locator 67414ffa1306e4fe origin 294.643,74.0664,-431.096 ...`, `WORLD_SPAWNER 1 spawned props of University not saved (the null locator
  id ...)`, `saved 1 moved world objects of University ... (2 records ...)`; `private/parks/University.layout` untouched. Restarted:
  `WORLD_SPAWNER restored ... 294.643,74.0664,-431.096`, `... 294.691,74.0989,-428.833`, `2 records, 2 placed props`, `DROPPER live props
  restored: 2` (the spawned barrier is gone).
* Starter Full, `seam_ride.txt` + `--dropper-live-test KickerRampMedium,8,0` (the board rolls up the kicker, state 201 at tick 200):
  `BOARD_GROUND tick 154: DMO collision flags 0x10000000`, off / on at 155 / 156, off at 183, on 189 .. 192 (the kicker, group 12).
Every run `SHUTDOWN clean ... validation_messages=0`, exit 0. Not run: a map travel (the unload drop), the spawner's Reset All with a
restored prop, a group-14 DMO under a wheel; not checked visually.

### 5.17 OnlineBackEnd +708, locator flag 4, the camera's flag 4, 82C07D20's other groups, the SkaterPool order (2026-11-07, IDA copy `sk83_tu3-pe-phys10.i64`, outputs `pe-phys10/probe1..3`, `run1..10`, `lbz1..2`, `scan1..3`, `types1`, `dis1..2`; scripts `pe-phys10/probe.py` (vtables, refs, byte stores, bit tests), `lbzlist.py` (every byte access at one displacement), `typedump.py` (struct layouts), `dump.py` / `scan.py` / `disasm.py` (from pe-phys8))
**OnlineBackEnd +708 (R).** `dword_83067080` is the "online" back-end module (824FBAB8 registers it: module 8, 712 bytes;
SAVE_PROFILE_AND_CONTAINER.md 4.3); +708 = +0x2C4 is its last byte. Every `stb ..., 0x2C4` in the image (probe1) on that object:
8258A4A8 (the online game's DMO sync: from a ByteStream it reads a count and per object two ids and a compressed transform, despawns the
DmoSimManager's set once (82883D48(.., 0, 1, 0)), spawns each with 82883B78, then +708 = 1 and 82883C98; callers 826E8878 / 826EB0F0, online
game states), 826F5048 (`StateOnlineFreeskateHere::DoFindFreeskate`'s start: +708 = its 4th argument, when Plasma state is 11),
826F4A18 (the online state's leave: 0 unless state +128 == 4), 826D9AC0 (the world load: after the stream, 82883C98 (re-add the
DmoSimManager's park locator chunk, treatAsStatic) when the world is a skate.Park world or +708 is set, 826D97B0(.., +708 == 0, 1), then
+708 = 0) and the back end's init (82505700: 0). So the byte means "keep the DmoSimManager's spawns through this world change" and
only online paths set it: offline, 828A2A08 always despawns them. Also corrected: 828A2A08 runs the +708 test in every world, after the
skate.Park branch (82511688), not instead of it.
**Locator flag 4 (R).** `DynamicObjectLocator` +0x98 (the type in the IDB, LSB-first: 0x80 mbEnabled, 0x40 mbPersistenceEnabled (82C50950,
82C4F408, 82C50748, the trigger-volume setter 82C51AE8 `insrwi 1,25`), 0x20 mbPriorityTrackingEnabled (82C55288, 82C52718), 0x10
mbInSessionMarker (82C4A210), 0x08 mbStatic (82C51810 `insrwi 1,28`); 0x04 / 0x02 / 0x01 unnamed; Hex-Rays names ResetLocator's `& ~4`
"mbPriorityTrackingEnabled = 0", which the masks contradict). Every byte access at +0x98 in the image (lbz2, 156 sites) tests 0x04 only
in 82883D48 (82883EDC), 82642838 (826428C8) and 8255F5C0 (8255F660); it is set only by 828839A0 (82883A90) and cleared by ResetLocator
82C510D8 (82C51130) and CreateLocator 82C4F5B8 (`rlwimi` 0xE0 into bits 0..29: a new locator starts 0xE0 | old & 3). 828839A0
(DmoSimManager, object) is the provider's remove: commit 82882918, pick-up 82882988 (the object leaves, a held copy with the same id is
spawned), delete 82882A68 (when the item's vt+80 is 0), `cParentCollectionUnloadedCallback::OnComplete` 82882AE0. For a non-null id it
finds the locator (DmoSim+0x1D54 vt+0xC(id)) and sets +0x98 |= 4, then culls the object (vt+0x24(DmoSim+0x1D68)) -> `DynamicObject::
OnCullRequested` 82C528B0 -> `DetachObjectFromLocator` 82C50748: mUserObjectID = 0, the locator stays (passive KD tree) unless it has
persistence, no record and no streamed data (then DestroyLocator). `AttachObjectToLocator` 82C50650 (the held / committed copy) does not
clear flag 4. Readers: 82883D48 rebuilds the DmoSimManager's park locator chunk (+7504 entries, the skate.Park's static chunk): a flagged
entry's model is released and it is not respawned (zero matrix), an unflagged one is respawned at its locator's current transform;
82642838 (before flow message 10) copies the locators' transforms into that chunk except flagged ones; 8255F5C0 (a trigger-volume test)
counts a flagged locator's object as outside. Nothing on the delete path writes the persistence table (the only remover, 82C50D00, is
called only by 82C50950 for a live object): a deleted world object's record keeps what 82C50950 wrote in its (or its held copy's) last
live frame, the profile save writes it, and 82C4F9D8 recreates its locator at that world's next load. NF: whether the passive locator
respawns its object in the same session (the census of passive locators, `KDTree<cAssetID>::FindNear` 82C57AF8, is reached only virtually).
**The camera's flag 4 is the VehiclePool (R; corrects 5.14 / 5.16).** InitWorld 82764FE8 stores the pools at Island+0x557C SkaterPool
(8276513C: AssemblyPool, 0x420 bytes), +0x5580 DMOPool (82765200: DynamicPool 82777620, 0x17D0 bytes), +0x5584 VehiclePool (82765298,
a DynamicPool), +0x5588 PedestrianPool (827650D8, AssemblyPool), +0x558C HookPool (82765198). AcquireLineBatch 82764AB0 reads +0x5580 + 0x420 for
flag 2 and +0x5584 + 0x420 for flag 4 (82764B30, mode 3 only): the DynamicPools' collections. AddDMOBody 827687D8 / AddVehicleBody 82768878 /
AddPedestrianBody 82768918 insert into +0x5580 / +0x5584 / +0x5588; `cLivingWorldCollisionBody::AddToWorld` 82E0E5D8 picks by the
assembly's group: 8 -> AddVehicleBody (IIsland +0x14), 9 / 10 / 11 -> AddPedestrianBody (+0x1C), 15 none, 12..14 and 16 -> AddDMOBody
(+0xC). So the gameplay camera (flags 7, 82DF6670) and the DropPredictor (82DF8390) see the world, the DMOs and the vehicles, never a
pedestrian (no line batch reads the PedestrianPool).
**82C07D20's other groups (R).** 82C07F50: group 4 (another board: the skateboard's standard group) -> 0x40000000 when the deck's y axis
(GetBodyTransform of part +0x240) . normal > 0.92 (f27 = 0x820C6CF8). 82C0802C..82C080D0: 13 / 14 -> 0x20000000 and contactNormalValid
= 0; 12 -> 0x10000000, then when board +0x20C0 bit 0x40 (the same bit 82C08370 tests before the possession alignment release: the alignment
is on) and +0x414 (the Alignment's word after factor +0x410, the port's `flag_1044`) are set: 82D9C818(other) = `*(*(*(other +24) +8)
+76) +32` (zero without one; I: the rigid body's linear velocity) . -normal > 1.0 (f29 = 0x8231A844; feature_dis.py decodes 82C08088 as
`vmsum3fp128 v37, v38, v39`, IDA's v70 is a misdecode) -> 0x4000000; 11 -> 0x8000000; every case then falls to the ground-contact handling
82C080D4. Consumers in the port: 0x40000000 scales the wipeout acceleration limits (ai / player scalar, wipeout.hpp), 0x4000000 lets the
held board go (offboard_possession.hpp states 1 / 5); 0x8000000 has no port reader.
**The SkaterPool order (R).** `AssemblyPool::Insert` 82DC2078 appends (assemblies[n++]), `Remove` 82DC2160 moves the last one into the gap.
`Island::AddSkaterBody` 82768728 = the SkaterPool's vt+0xC (Insert) with the edge bend 0.999 / -1. `PhysicalPlayerHiLOD` ctor 82DB18A0
constructs the Skateboard (82DB1F3C: 82C00ED0 -> SkateboardBody ctor 82C06298 -> AddSkaterBody(board, 4, 1) at 82C06850) before
Skeleton::Init (82DB2080: 82BD7D98 -> SkeletonBody 82BE4290 -> 82BE4900 -> AddSkaterBody(skeleton, 4, 0) at 82BE50A8), unconditionally;
the ground worker 8277C5D8 walks a job's SerialisedAssemblies (6032 bytes, `v84 += 1508` words) upwards: the SkaterGround job of a player
is board, then skater. A rebuilt board body (Skateboard::Reload 82C01C80 -> 82C01E68: delete + new) would come after the skeleton (I:
from PhysicalPlayerHiLOD::ReloadSkateboard, IPhysical +0x88; its caller NF).
**The store flow's first error (R; remaining.md 1.6).** The connect's silent flag does not decide it: NetConn's state +336 is 1 at every
Blaze connect (NetConnStartup 82A1B8E0, from PlasmaSystemPlatform::InitDirtySock 8272C8B8, writes 1; 82A0B140 runs NetConnDisconnect
82A1BE18 (+336 = 1) before every later connect, +529), so 82A0B140 always calls NetConnConnect: silent -> its own 2000 ms timer in 82A0B7B8,
non-silent -> NetConn state 2 gives '-svc' after 2000 ms (82A1B310) and 82A0B7B8 fails at once; a '-' XNet status fails at once. (6, 156)
reaches 82505868 at most ~2 s after the connect; the 30 s timeout 826EF690 never fires. HandleConnect 8272D378 -> 8273B748 = IPlasmaSystem
vt+0xC(event +4, event +8) (its implementation is reached only virtually: I that it reaches 82A0B140 at once). The age gate 8272F420
returns 0 when NetConnStatus('xnfo') fails (offline). Nothing gives the editor its input back (writers of E+708 = 0x2C4 in probe1: 825C79D4,
825C7A24, 825C8CCC, 825CE52C set it, 825C9FF0 / 825CAA60 / 825CAB58 clear it; all need an FE push / pop or the screen reload, R as 1.6).
**Port.**
| TU3 | port | label |
|---|---|---|
| OnlineBackEnd +708 | `world_spawner::online_keep_dmo_spawns` (false: no online session) gates main.cpp's unload drop and is cleared at the next load (826D9AC0); log `WORLD_SPAWNER world X unloaded (828A2A08: OnlineBackEnd+708 = 0 -> 82883D48(DmoSimManager, 0, 1, 1))` | R; HOST: no online |
| locator flag 4 / the record | `world_spawner::removed_world_objects`: the spawner's delete of a world object (a hovered prop or the held copy of a picked-up one) keeps its last transform; `persist()` writes it into its record (`(deleted: its last transform alive ...)`); at that map's unload (main.cpp) it is put back into the map's live list (`comes back at its record ... at the next load (826C1618 -> 82C4F9D8)`); flag 4 itself has no port reader (no skate.Park locator chunk, no DMO trigger tests) | R; I: the census respawns a recreated locator; NF: an in-session respawn |
| camera flag 4 | none: the port's vehicles have no collision body; pedestrians stay out of the camera sweep (TU3: PedestrianPool, no line batch); main.cpp comment | R |
| 82C07D20 group 11 | the DeckLab's external capsules (group 11) count as other entities in both board-report builders (wallride.hpp `board_contact_reports`, wipeout_owner.hpp) -> 0x8000000 and a ground contact; main.cpp's riding `body_of` resolves them | R |
| 82C07D20 group 12 0x4000000 | `BoardContactReport::other_linear_velocity`, `BoardGround::update(.., alignment_active, alignment_flag_1044)` from the off-board owner's LiveState (`ContactInputs::board_alignment_*`, riding `finish_post_physics`); logs `BOARD_GROUND tick N: ... flags` (0x3C000000) for both BoardGrounds | R; I: the report velocity is the solve's input words (TU3 reads after the step) |
| 82C07D20 group 4 | not ported (no second board) | R |
| SkaterPool order | unchanged (board first); deck_lab.cpp comment R | R |
| store flow | unchanged (0x26 -> 2000 ms -> 0x83, input stays off); park_editor_host.hpp comment | R; I: the Plasma connect reaches 82A0B140 at once |
Verification (2026-11-07, `build-parkbudget` Release `skate3_deck_viewer.vcxproj` and ALL_BUILD through MSBuild, no warnings; `ctest -C
Release -j 4` 160 / 160 (`wallride_rust_tests` now also checks the group flags: 11, 12 with / without the alignment and flag_1044, at
v . -n = 1.0, 14, 4); hidden runs of a scratch copy of the exe, scratch profiles, logs in the session scratchpad `phys10/`,
`private/parks/*.layout` unchanged):
* Regression (a): the 332 trace lines common with `pads_fused.log` identical; (b): the first 120 identical to `full_final2.log`.
* University, a profile with 2 barrier records, `--menu-screen ObjectDropper --menu-input "400:pad=a/1,430:lstick=1/0,445:lstick=0/0,
  470:pad=y/1,520:back" --autosave-at 700` (ws1.log): `picked up ab_DMO_GLBL_ConstructionBarrier`, `deleted world object ... locator
  9c72d0061b760e8: locator flag 4 (828839A0), culled ..., its persistence record keeps the last transform 289.098,74.3894,-429.643`, at the save
  `record ... origin 287.919,74.0989,-429.792 ... (deleted: its last transform alive, 828839A0 leaves the record)`; the restart (ws2.log):
  `WORLD_SPAWNER restored ab_DMO_GLBL_ConstructionBarrier origin 287.919,74.0989,-429.792`, `2 records, 2 placed props` (it comes back).
* University with `--dropper-live-test ConstructionBarrier,8 --menu-screen ParkSetup --menu-input 300:select` (u1.log): `PARK_SETUP
  travelling to ... StartPark.skate`, then `WORLD_SPAWNER world University unloaded (828A2A08: OnlineBackEnd+708 = 0 -> 82883D48(DmoSimManager,
  0, 1, 1)): 1 spawned props despawned, 2 world objects kept (0 deleted ones restored from their records)`.
* University `--living-world` + `pads_ride.txt` (ped1.log, the barrier profile): `BOARD_GROUND tick 72: DMO collision flags 0x10000000` on
  and off as the board meets the restored barriers (both BoardGrounds log). A pedestrian contact was not reproduced: with
  `SKATE3_LW_DIAG=ped_ahead=4;no_avoid=1` no test pedestrian was placed in two runs (ped1 / ped2, 0 knockdowns), so 0x8000000 is shown
  by the unit check only; the 0x4000000 case (a moving DMO against the held board) was not staged.
Every run `SHUTDOWN clean ... validation_messages=0`, exit 0.

## 6. Open / not found
1. NF: the call that respawns the skater after the editor (3.4): `PlayerUI::OnReset` (8289A468, vtable slot at 0x8234EEE0) sets `this+197`; its caller after flow 119 is unknown. `app+0x98` object identity (vt +0x4C pause, +0x50 resume, +0x60(2)).
2. NF: English text of the popup strings (4.4); the world attribute behind `82511168` (assumed "IsSkatePark"), `sGameInfo.locationName[27]`.
3. I: meaning of `r+0` of a cast result (position), `S+72` (LT), `DmoSim+0x1920`, the camera-start fallback quirks (2.7).
4. I: `S+64` aliasing `E+80`; no state-55 category filter was found in the code read (5.7).
5. NF: constructor of S (not in the 825C5A80..825D3300 range dump), the exact object behind `NISMan[25].handle->vt[+8]` besides "LWDynamicObjectLocatorMan".
6. 8286E308 purpose (session marker snapping) is deduced from its casts only.
7. DMO physics (5.12 / 5.13): NF the BodyState the DynamicObject spawn passes to AddModelsToWorld (and a restored DMO's), the third word of the Instance_DMO header (3 in parkassets models,
   0xB in the University pack), whether the dmo_banks hulls finish loading before the first catalogue build, and whether TU3 writes
   SKATER.P's initial transform (+32 / +48) as the spawn or the settled matrix. 5.13 resolved: the mesh child (DMO vs world and DMO vs
   DMO use the boxes, the skater uses the mesh), the "contact cache" (it is the job's output buffer, no warm start), the wake-up.
   5.14 resolved: the iterations (50, 82763E00), the islands, GetOrthogonalError, the second DmoGround collection (the TerrainPool), the
   ContactCacheWrappers (unused in mode 3), why resting multi-box hulls keep moving (TU3's own 50-row reduction on the GroundPool). Open
   there: the rows' order across pipelines (job completion order in mode 3; the port uses the kick order), IgnoreFuser pieces in the
   GroundPool (TU3 skips them in the fuse; the port's collision world holds their own mesh, so a DMO meets them reduced too).
   5.14 (line queries / saves) resolved: the DMOPool line batches see every DMO where
   it is (flag 2; respawn 82598428 / NIS 828600C0 / grab splines flags 7, the dropper pick 3), SaveData runs in every profile save with
   the transforms of that frame (82C49958 -> 82C50950), not on leaving the spawner. Open there: what
   sets the world wrapper's byte +16 (flags forced to 3, 8275E3A8),
   the caller of UpdateTransforms (I: every frame), whether SKATER.P's initial transform (+32 / +48) is the spawn matrix (82C50950
   writes the locator's +64 matrix: I, the locator's stream transform). 5.15 resolved: IgnoreFuser pieces in the GroundPool (they are
   not: TerrainPool only, ported) and the GodHand camera (GroundPool only, ported). 5.16 resolved (ported): SkaterGround's
   allowMultipleContactWrites is 1, not 0 (the 0.0 at 82765540 is SkaterSkater's padding; one 50-row buffer per 2-assembly job), the
   gameplay camera's flags (7: GroundPool + DMOPool + PedestrianPool, 82DF6670 / 82DF8390), the spawned DMOs' locator id (the null
   asset id: no locator, never persisted), the world unload (828A2A08 keeps the table, despawns the DmoSimManager's spawns), the ground
   material ({0, 0, 1.0} at 0x83034F34), 82C07D20's group flags. 5.17 resolved (ported): `dword_83067080 + 708` (OnlineBackEnd: set
   only by the online DMO sync / online freeskate, so offline every unload despawns), locator flag 4 (read only by the skate.Park locator
   chunk and a trigger test; the deleted object's record keeps its last live transform and brings it back at the next load), camera flag 4
   (the VehiclePool; pedestrians are in no line batch), 82C07D20's group-12 0x4000000 and group 11, the SkaterPool order (board first).
   Open from 5.17: whether a deleted world object's passive locator respawns it within the session (census, reached virtually), the
   caller of ReloadSkateboard (a rebuilt board body would follow the skeleton), group 4 (no second board in the port).

### 5.15 Which pool a park piece is in, and who sees it (2026-11-06, lead; dumps `pe-dmo/run1/82764FE8-r.txt`, `pe-cursor/run1/82886500-r.txt`)
**R.** `Island::InitWorld` 82764FE8 builds PedestrianGround, DmoGround #1 and SkaterGround (`SkaterGroundCollisionPipeline`) with
`groundPool = Island buffer[21744]` and `collections = buffer[23744]`, count `buffer[23760] = 1` (= GroundPool + 16); only DmoGround #2
gets the World+0x30 collection (`buffer[23776]`, the TerrainPool; Hex-Rays names the field `mPhysOutModule_Camera`, a wrong symbol). The
TerrainPool holds every committed terrain piece's own volume (82776238 via 82866F30); SkateParkView 827765C0 fuses the TerrainPool's
pieces except piece flag 2 (AddPiece 828662B8: IgnoreFuser set, or a DMO locator) and appends the fused mesh to the GroundPool. So an
IgnoreFuser piece (the static recipe XML sets IgnoreFuser "True" on he_Bush, hc_Hedge, hd_Shrub only, operations.md) is in the
TerrainPool alone: the skater (SkaterGround), pedestrians and the off-board skater (SkaterPool) never collide with it, the line batches
without flag 8 (respawn / NIS / grab splines 7, the dropper pick 3, the GodHand camera 1) miss it; DMOs meet it unreduced through
DmoGround #2, and flag-8 lines (the session-marker test 8286E308: 11 then 8) see it. The GodHand camera 82886500 acquires one batch of
3 lines with flags 1 (`li r4, 3; li r5, 1; li r6, 1` before vt+0x3C at 828866C0..828866E0) and adds the lines with r8 = 1, 1, 3 (the
lines' own argument, I: not a pool filter): it sees the static world and the fused park, not props, not IgnoreFuser pieces.
**Port.** `park_session::rebuild_collision` leaves IgnoreFuser pieces out of `collision` (log: "N IgnoreFuser pieces in the TerrainPool
only"); `dmo_physics::terrain_pool` (all committed pieces' own meshes) is unchanged; `park_session::terrain_only_raycast` adds them to the
leave test's first cast (`leave_editor`, flags 11) and to the snap rays (mask -1); `CollisionWorld::sphere_cast(..., include_bodies)`
with `false` for the GodHand camera in the park (`park_editor_host.hpp`) and in the open-world spawner (`world_spawner_host.hpp`).
HOST: the `--park-layout` stand-in (static layout, no TerrainPool) still collides with its non-fused pieces.
**Verified (hidden, build-parked):** `--park-test-piece he_Bush -92 3.0 24.5` on the Starter Full seam ride: before, the skater stops at
the bush at tick 220 (x -93.10, vx 8.48 -> -0.51); after, they ride through, every trace line identical to the ride without the bush
(the template has no IgnoreFuser piece: 1118 -> 843 own-mesh triangles = the bush's 275). Regressions (a) / (b) identical; ctest 158 / 158
(`collision_contracts`: a GroundPool-only sphere cast skips a body range).
