# skate.Park editor, FRONT-END side (TU3), research 2026-11-06

Scope: ObjectDropper FE state (53, screen id 103, `objectdropper/objectdropper.swf`) and ObjectQuickMenu FE state (54, screen id 104,
`objectdropper/objectquickmenu.swf`), the `_global.SkatePark` natives, script commands, entry/exit. Open-world "WorldSpawner" state 55 is
only summarised. Labels: RECOVERED (read in code/data), INFERRED, NOT FOUND. Addresses are TU3 (base 0x82000000, big-endian).
IDA copy: `research/private/tu3/symbols/sk83_tu3-pe-fe.i64`; dumps and helper scripts: `research/private/tu3/symbols/pe-fe/`
(run1 = natives + 825C9818, run4 = whole range 825C5A80..825D3300, run22 = undo/quick-menu helpers, run25-27 = phone/flow,
run16/cmds.txt = script command tables). Decompiler names are often wrong; offsets below come from the code/ASM.

## 0. Conventions used below

* `E` = ObjectDropper FE state object (state 53). Reached as `*(statesVector + 212)` where `statesVector = *(StateManagerFrontEnd+8)`;
  state N is at `+4*N`: 53 -> +212, 54 (QuickMenu, `Q`) -> +216, 55 (WorldSpawner, `S`) -> +220, 58 (ParkSetup) -> +232.
* `Q` = ObjectQuickMenu state (state 54).
* `G` = the simulation GodHand object = `*(Simulation + 0x124)` (Simulation = `SingletonHolder<Sk8::Simulation>::sInstance`).
  Sim-side agent owns its internals; offsets used by the FE are listed in section 8.
* `P1` = global `dword_830670A8` (park-edit manager / undo history owner, +600 history, +592 / +661 misc).
  `P2` = global `dword_8306707C` (profile: GodHandSettings flags +652 (u32), cursor speed +656 (float), +3056 vec).
  `P3` = `dword_83067070` (profile flags; +541 byte = ForceGrindLengthDisplay).
* FE key codes passed to `ReceiveInput(this, screenId, keycode, controller)` are the `Apt*` actions in
  `data/config/input.cfg` in file order (INFERRED order match: 12..15 up/down/left/right and 2 = select, 3 = back agree with the
  port's FeInput enum; 46 / 48 = A / Y released agree with all uses here):
  0 Start, 1 Back/Select, 2 A, 3 B, 4 Y, 5 X, 6 RB, 7 RT, 8 R-stick click, 9 LB, 10 LT, 11 L-stick click, 12 Up, 13 Down, 14 Left,
  15 Right (stick-repeat or D-pad-repeat), 16-19 L-stick U/D/L/R, 20-23 R-stick U/D/L/R, 24-27 DPad U/D/L/R (repeat),
  28-43 releases of the above direction groups, 44 Start released, 45 Back released, 46 A released, 47 B released, 48 Y released,
  49 X released, 50 RB released, 51 RT released, 52 R-click released, 53 LB released, 54 LT released, 55 L-click released.
  (RB=6, RT=7, LB=9, LT=10 per the cfg: AptRShift1=RBumper, AptRShift2=RTrigger, AptLShift1=LBumper, AptLShift2=LTrigger.)
* Sounds: `Sk8::FE::GlobalFEPlaySound(key64, loop)`, key = hash << 32 (low word 0). Only the high word is listed.
* Movie SetState = vtable slot 5 (+0x14) of the screen object `state+56`: `SetState(screen, screenId = state+8, mode)`.
  `mode` = index into the mode-name tables (section 1).

## 1. State classes

| What | Address | Label |
|---|---|---|
| ObjectDropper state vtable pointer | 0x82301AE8 (written by dtor 825C78E8) | RECOVERED |
| slot 0 dtor | 825C78E8 | RECOVERED |
| slot 3 OnEnter | 825C79E0 (2136 B) | RECOVERED (called by UpdateOnEnter 82D09998 via vt+12) |
| slot 4 OnUpdate (dt in ms in r4) | 825C84A8 (2048 B) | RECOVERED |
| slot 6 OnLeave/OnExit | 825C8278 (408 B) | RECOVERED |
| slot 8 | 825C79D0 (stub inside neighbour) | |
| slot 9 RegisterModeNames | 825C79B0 (32 B; function was missing in IDB, created) | RECOVERED |
| slot 10 ReceiveInput(this, screenId, keycode, controller) | 825C8D38 (232 B) | RECOVERED |
| slot 11 | 825C8238 (64 B): SetMode(1) + sound 0x91F127BC | RECOVERED |
| slot 12 | 825C8410 (148 B), slot 13 825C8CA8 (144 B) | RECOVERED (see 1.3) |
| QuickMenu state vtable pointer | 0x82301C58 (dtor 825CDE08; IDA labels it "SlappysBlog", wrong) | RECOVERED |
| QM slot 3 OnEnter | 825CDF30; slot 4 OnUpdate 825CE320 (-> 825CE3E0); slot 6 OnLeave 825CE468; slot 9 RegisterModeNames 825CE540 (created); slot 10 ReceiveInput 825CFEE8; menu-select hooks 825D0120 (style select), 825D01C8 (brand enabled check) | RECOVERED |
| WorldSpawner state (55) vtable | 0x82301A58 (OnEnter 825C5AF8, OnUpdate 825C6058, OnLeave 825C5EA0, ReceiveInput 825C61F8 -> mode handlers 825C66D8 / 825C6C68 / 825C70E0, SetMode 825C7480) | RECOVERED addresses, behaviour INFERRED |
| Flow entry states | 8270A4B8 (flow msg 121 -> pushes FE state 53), 8270A5F0 (flow msg 122 -> pushes FE state 55), dispatched in `StateMainGameFlow::FilterImpl` 8270B3D0 | RECOVERED |

### 1.1 Mode-name registration (RECOVERED)
`825C79B0(state)`: `screen = *(state+56); (*(screen->vtbl+0x1C))(screen, table=0x8302C440, count=30)` ("FEObjectDropperScreenMode_*").
`825CE540`: same with table 0x8302C4B8 and count 0x1A = 26 ("FEObjectQuickMenuScreenMode_*").
The screen's slot-7 method then creates the `_global.<name>` constants. The value is the table index (INFERRED; consistent with every
SetState argument in code, e.g. SetState(0) with FreeCam, 2 with Manipulate, 15 with GroupSelect, 29 with GotoItems, and with the
existing CommonBrowser note "value = index").

Dropper table 0x8302C440 (index -> name): 0 FreeCam, 1 Catalog, 2 Manipulate, 3 Refresh, 4 NextCategory, 5 PreviousCategory,
6 NextSubCategory, 7 PreviousSubCategory, 8 NextItem, 9 PreviousItem, 10 NextType, 11 PreviousType, 12 SnapObject,
13 MoveOnLockedAxis, 14 RotateObject, 15 GroupSelect, 16 HideSelection, 17 ShowSelection, 18 Delete, 19 RefreshFengShui,
20 EnableUI, 21 DisableUI, 22 RefreshDuplicate, 23 RefreshFineTune, 24 RefreshSize, 25 ShowLockAxis, 26 ShowRotate, 27 RefreshInfo,
28 GotoSubCategories, 29 GotoItems.
(`RefreshStyle` is used by the movie (const list) but is not in this table: the movie never receives it from the engine.)

Quick menu table 0x8302C4B8: 0 EnableColor, 1 EnableBranding, 2 EnableStyle, 3 EnableOptions, 4 EnableCopy, 5 EnablePaste, 6 EnableUndo,
7 EnableRedo, 8 ActivateOptionsMenu, 9 ActivateQuickMenu, 10 ActivateColorMenu, 11 ActivateStyleMenu, 12 ActivateBrandingMenu,
13 RefreshSnap, 14 RefreshCollision, 15 RefreshInvertYAxis, 16 RefreshInvertXAxis, 17 RefreshCursorSpeed, 18 EnableSnap,
19 EnableCollision, 20 EnableInvertYAxis, 21 EnableInvertXAxis, 22 EnableCursor, 23 RefreshCursor, 24 RefreshColourMenuButtonCallouts,
25 RefreshPropertiesMenuButtonCallouts. (The words after index 25 at 0x8302C520.. are other data.)

### 1.2 Internal modes of E (`E+68`, dword) (RECOVERED from SetMode 825CC4F8 and the dispatcher)
| E+68 | meaning | movie mode sent on entry | input handler |
|---|---|---|---|
| 0 | none / editor suspended | - | - |
| 1 | free cam | SetState(0) | 825CBB18 |
| 2 | catalog | SetState(1) | 825CAC18 |
| 3 | manipulate (holding objects) | SetState(2) | 825CA178 |
| 4 | group select | SetState(15) | 825C9818 |
| 5, 6 | suspended by popup / quick menu (E+528 keeps the previous mode) | SetState(22) if E+716 | - |
| 7 | paste busy (loading tag 128) | - | - |
| 8 | undo / redo busy (loading tag 128) | - | - |
`ReceiveInput` 825C8D38: if `E+708 != 0` (input enabled) and `E+68-1 <= 3` dispatch by mode (1 -> 825CBB18, 2 -> 825CAC18, 3 -> 825CA178,
4 -> 825C9818); then if a challenge is active (`VisualTransitionMan[13].mUserCallback->vt+12() != 0`) and keycode == 0 call 825C91F8
(opens a popup "ID_START_HUB_RESTART_CHALLENGE / ID_START_HUB_QUIT_CHALLENGE", callback 825C9350). Returns 0.

`SetMode(E, newMode)` = 825CC4F8 (called as sub_825CC4F8(E, mode)); ignores newMode == E+68; sets `E+712 = 0`. Leaving old mode:
* old 2 (catalog) and new not 5/6: `G.SetFlagsA(1,0)` (825...8288DBC8(G,1,0)), `8288DB00(G,0)`, `G+0x17A?` bytes cleared, `825D10A8(E+80)`,
  `*(P?+15268)=1`, `E+712 = 300` (300 ms lock-out, see B key below).
* old 3 (manipulate): `E+712=0; E+532=0 (unless new is 5/6); E+516=2; G.SetTuning(0x2D7D2152)`.
* old 4 (group): `G.SetTuning(0x2D7D2152)`; unless new==6: `G+5200 sub-object` cancel (82889DA0, 82889E38), `E+732=0`.
* old 5/6: `E+712=300`. old 1: `G.SetTuning(0x2D7D2152)`; others: loading tag 128 off.
Then `E+68 = new` (if new 5/6: `E+528 = old`), and entering:
* 1 (free cam): `E+520=0; E+728=0; E+720=-1 (u64); SetState(0); G.SetMode(1); G.SetTuning(0x3F2B09C8)`.
* 2 (catalog): `E+700=1; G.SetMode(0); G.SetFlagsA(0,0); G.8288DB00(1); G+0x...=1; sound 0x06D5C284; catalog resync (825D0EF8(E+80); E+96=0; if E+719==1: 8288D330(G), E+176=u64(E+80), E+184=0, E+188=0 else 825D1480(E+80)); SetState(1)`.
* 3 (manipulate): `E+688=0; SetState(2); G.SetMode(1); G.SetTuning(0xB5A9916A)`.
* 4 (group select): `G.SetMode(1); G.SetTuning(0x3F2B09C8)`; unless old==6: `SetState(15)`, sound 0x946E6B4A, `82889EA8(G+5200, vec)` (start selection volume at the cursor), `E+732 = 1`.
* 5/6: if `E+716`: `E+716=0; SetState(22)`; `G.SetMode(0)`.
* 0: `G.SetMode(0)`. >8: only 825C9580.
Every path ends in `825C9580(E)`: applies the input filter mask to G: if `!(mask & 0x100000)` clears G tuning bit; copies mask bit 5 -> G+6000 bit 3, bit 34 (General_AdvancedModifier) -> bit 4; if `E+516 == 1` mask bits 7,6 -> G+6000 bits 1,0 else mask bit 19 (General_Pan) -> G+6000 bits 0-1.
(`G.SetTuning(h)` = `8288B6A0(G, h)`: loads Attribulator collection class 0x9C71C581 key h into `G+5976`; keys 0x2D7D2152 default, 0x3F2B09C8 free
cam, 0xB5A9916A manipulate; the objectdropper vault collections `free_cam`, `editor_camera` per the brief.)

### 1.3 OnEnter / OnLeave / OnUpdate
OnEnter 825C79E0(state, ?, key): resets `E+728,716,717,709=0; E+708=1; E+700=0; E+692=0; E+696=60; E+555=0; E+688=0; E+732=0`.
Loads the camera-shot style settings (`Attrib camera_shots` class key `P1+16 | 0x6E102D88...`, collection from arg3) into `E+80..` (825D1018/825D0F98)
if the collection key (`E+544`, u64) changed. `P1+3073=0; E+532=0; E+555=0; E+524=0; E+512=1; E+516=2; E+520=0; E+718=1 (cursor visible)`;
caches `E+480 = G, E+484/488 = catalog manager, E+492 = sim+..`; `AISkaterManager::EnterAiBasedChallenge()`-like flag; NIS manager calls;
stores the UI input device matrix into `E+560..623` and `E+704`; posts sim message 0x9A249E13 (broadcaster); cursor start: reads the
current input device position (`mUIInputIndex+16`), `G.Enter(8288B708)(pos+up, 1, list of cAssetID from attrib 0x54... (1422494317), settings, 1, attrib 0x6670...)`;
`E+624..687` = camera matrix of sim workspace camera; if a challenge/mission is active (`VisualTransitionMan[13].mUserCallback->vt+12() != 0`):
`E+719=1; E+536 (u64 filter mask) = -1 (all inputs blocked until the script clears them)`, `G+5964? ... |=1` and the settings flags from P2+652 are applied;
else loading tag on, `E+536..` unchanged, and the sign/flags from `P2+652` bits (0x20 -> G invert X -1.0, 0x10 -> invert Y -1.0,
0x40 -> G collision byte, bit31 -> G snap byte) are applied to G (G+6004 / G+6008 floats, bytes). Ends with `(*(vt+56))(this,103,0)` =
OpenScreen(screen id 103). `E+736 = 0`.
OnLeave 825C8278: if `E+736 == 0` 825CB440(...) first; clears teleport queue; `AISkaterManager` flag; NIS preload; `E+552=1; E+718=1`;
posts message 0x04AE9407 (size 80, carries camera matrix E+624); `EnableLoadingTag(false, FE)`; `(*(vt+60))(this,0)` = CloseScreen.
825C8410 (slot 12): `FEMGR+..[+8]=1; E+52=0; if E+709 { E+709=0; PushState(56) }` (state 56 = pause menu entered when the editor was left with Start);
`input device vt+96(2)`; 825E6BF8(...,6,0).
OnUpdate 825C84A8 (dt ms): 
* mode 1: if `E+555` (LT-held group arming): `++E+692`; when `>= E+696` (starts 60) and `G.held`: `E+692=0; E+696 /= 2`; `8288D798(G)` (delete/add via scan?) -> on true sound 0xB388FC9B + SetState(19). Else (not 555): if A armed (`E+524`, filter bit 13 clear): `E+520 += dt; > 200 ms -> E+520=0; E+524=0; SetMode(4)` (holding A for 200 ms in free cam starts group select).
* every frame: `E+554 = cInput::GetState(UIinput, action 29)` = General_AdvancedModifier (LB held(CORRECTED 2026-11-14: action 29 = cInputMap `TopLeftShoulderHeld` = `LBumper.held`, LB held, not LT; PARK_EDITOR.md "Duplicate").
* mode 1 extra: `if G.byte(375.. 'cursor on object' ) { 825D15C8(E+80) (spawn catalog preview / refresh) ; if (E+700 && !E+188) { E+700=0; SetState(27 RefreshInfo) } }`.
* mode 2 (catalog) per-frame sounds: if `G+0x..` events: 0xD0066B02, 0x916434CF, 0x0BD61831 (collision / snap / lock feedback bytes of G).
* mode 4 (group select; "mode 3" here until 2026-12-27): while `E+732` is 1 (A held) or 2 (Y held) and the matching filter bit (0x10000 / 0x20000) clear, calls G+5200 sub-object hold logic (82887D50, 82889E38); result 3 -> 825C8F10 (selection-limit popup) and `E+732=0`.
* mode 4 (group select): per frame A held / Y held add / remove highlighted objects.
* mode 6 (quick menu): `if E+500 && cond: 8288D1F0(E+480, E+400, 0); E+500 = 0`; then SetMode(E+528).
* above 7: check `catalog.state[+40]==0 -> SetMode(1)`. Mode 1 only: update `E+720 (u64 highlighted id)`, `E+728 (highlight kind)` -> SetState(16 or 17) (Hide/ShowSelection), else SetState(22) refresh duplicate when `E+554` / `825CDAD8`.
* `E+712 -= dt` (floor 0).
* If `G.cursorspeed(…) > 0.9f && 82516C18(P1)`: posts `sub_8274A590(-8860161)`.
(details of the sub-branches marked INFERRED: only the structure above was read, not every register.)

## 2. Input handling per mode (RECOVERED unless marked)
Input filter mask: `E+536` is a u64 (high word at +536, low word at +540). Bit n = filter name n (section 6.2); a set bit disables that
action. Bits tested below are given as "mask bit n". Initial value 0 (park, no script); -1 when a script/challenge is active; tutorial scripts
clear / add bits through the script commands. `a1+554` = LB held ("advanced modifier", UI action 29 `TopLeftShoulderHeld`; corrected 2026-11-14, was "LT").

### 2.1 Free cam (mode 1) 825CBB18 — keycode ->
* 9 (LB): if 825CDAD8() (any selected/highlighted object may be duplicated): sound 0x1DAA5144, `E+716=1`, SetState(22 RefreshDuplicate). 53 (LB released): if `E+716`: `E+716=0`, SetState(22).
* 0 (Start): if no active challenge: sound 0x1A5383D3 and `825CB440(E, toPause=1, flow=true, pop=1)` (leave editor to the pause menu).
* 3 (B, mask bit 0 "General_Back" clear, `E+712==0`): `825CB440(E, 0, true, 1)` (leave editor).
* 1 (Back button, mask bit 1 "General_QuickMenu" clear): `825C9F88(E)` = open the quick menu: only if `*(*(*(statesMgr+...)+216)+16)==0` (QM not busy) and state 54 not already on the stack: sound 0x31D866E5, `E+708=0` (editor input off), push state 54 (`82D0AEF0(mgr,-1,0x01000000,0)` with transition flags).
* 5 (X, mask bit 3 "General_NewObject" clear): if G has no held object (`G.heldA == 0`) or `E+554 == 0` (LB not held): `SetMode(2)` (catalog).
* 4 (Y, mask bit 2 "General_Delete" clear): if G has a highlighted object (`G.highlight != 0`): if `E+555 != 1` { `82516F10(P1+600)` (push undo snapshot); `E+555 = 1; E+696 = 60; E+692 = 0` } ; then `8288D798(G)` (delete highlighted, repeating while Y held at 60-tick halving rate) -> on success `P1 flag +661 = 1; (P1+592)->u64 = (-1, &dword_83067060)`, SetState(19), sound 0xB388FC9B, SetState(18 Delete).
* 2 (A, press): arms pick-up: if any of mask bits 12, 13, 14 is clear (FreeCam_PickUp / GroupSelect / Clone) and there is any piece at all: a prop (DMO manager +36), a park locator (+7504) or a terrain piece (vt+12()): `E+524 = 1` (corrected
  2026-12-27: not "something under the cursor", so A held over nothing starts a group). Any mode but 1 clears `E+524`, `E+520` and `E+555` every frame (825C84A8).
* 48 (Y released): `E+555 = 0; SetState(0)`.
* 46 (A released): only if armed (`E+524`): `E+524 = 0; E+520 = 0`. Then
  - if LB held (`E+554`) and mask bit 14 (FreeCam_Clone) clear: collect highlighted list L (825C9780(.., 1, 1)); if non-empty and `8288EF58(L,0,0)` (can place) -> `8288D1F0(G, L, 1)` (select them), `8288D488(G)` (hold them), sound 0x608EAD63, `E+688=0`, SetState(2), G mode 1 + tuning 0xB5A9916A, mode := 3, `E+68 = 3`, `825C9580`. If `8288EF58` fails: 825C8E20 (object limit popup, below).
  - else if mask bit 12 (FreeCam_PickUp) clear: if the sim has a highlight: `82516F10(P1+600)` (undo snapshot); then `8288D418(G)` = pick up highlighted (returns 0 if already holding): `E+532 = 1`, sound 0xBF67C43D, then the same mode-3 entry sequence as above.
* 11, 6, 7, 8, 10 etc.: not handled in free cam (cursor/camera/elevation come from the GodHand analog actions, section 2.6).
Hold on A in free cam for 200 ms (OnUpdate) = group select (mode 4).

### 2.2 Catalog (mode 2) 825CAC18
Key mask bits: 3 (B) bit 0, 1 bit 1, 2 (A) bit 11 "Catalog_Select", every other key (5, 7, 10, 12, 13: X, the tabs, up / down) bit 10 "Catalog_Browse". `E+719` = 1 while the sub-category list is shown, 0 for items.
* 3 (B): sound 0x9886E6FF; if `E+719`: `SetMode(1)` (back to free cam) else: `G.8288D330` (drop preview), `E+176 = (1,0)` (u64), `E+184=0; E+188=0; E+719 = 1`, SetState(28 GotoSubCategories).
* 1 (Back): if `E+719 == 0` and the current item unlocked (82882060(catalog, super, sub, item)): `825C9F88` (open quick menu).
* 2 (A): if `E+719 == 1` (in sub-categories): sound 0xEA167A71, `E+719 = 0`, `825D1480(E+80)` (enter items), SetState(29 GotoItems). Else if `E+188 == 0`: 
  - item unlocked (82882060) and `8288EE08(G, E+180)` ok (CORRECTED 2026-11-06, remaining.md 1.4 Port: CanPlace of the item, not a spawn; the held item is the catalogue preview 825D15C8 already created): `P1+661 = 1`, `(P1+592)->u64 = (-1, 83067060)`, `E+96 = 1`, sound 0xAAC64840, then switch to manipulate: mode := 3 sequence (SetState(2), `G.SetMode(1)`, tuning 0xB5A9916A, `E+688=0`, `825C9580`) and `8288D488(G)`;
  - spawn failed (limit): 825C8E20 popup;
  - item locked: if 82881F40 -> `OpenPopup(0xC2, E)`, else if 82881D90 -> sound 0x2F2CAED4, else `OpenPopup(0xC1)` when 82881E68 returns non-zero else `OpenPopup(0xC0)` (these popups explain the unlock requirement; `E+52 = 1` pauses).
* 7 (RT, "next category") / 10 (LT, "previous"): need `E+100 > 1` (more than one super category) and mode 2 and mask bit 10 clear: `E+700 = 1; 825D11C0 (next) / 825D1108 (previous)`; if `E+719 == 0` { `E+719 = 1; 8288D330(G); E+176 = (1,0); E+184 = 0; E+188 = 0` }; SetState(4 NextCategory) / SetState(5 PreviousCategory).
* 12 (Up): mode 2 only: `E+700 = 1`; if `E+719` (sub-category list): 825D1280 (previous sub category), SetState(7 PreviousSubCategory); else 825D13A8 (previous item), sound 0x19562DCD, SetState(9 PreviousItem).
* 13 (Down): `E+700 = 1`; if `E+719`: 825D1310 (next sub), SetState(6 NextSubCategory); else if `E+116 > 1` (more than one item): 825D1410 (next item), sound 0x19562DCD, SetState(8 NextItem).
* 5 (X, "next size/type"): items view only, item's size class from 8287EBA8 != 0: `E+700 = 1; 825D1948(E+80)` (cycles the variant, `E+128` via 82877B30), `825CCA18(E, variant)`, sound 0xA7189991, SetState(24 RefreshSize).
* 14, 15, 4, 6, 8, 9, 11: no action (keys 6, 8, 9, 11 explicitly ignored).
Selecting an item goes to manipulate at once (no separate confirm); the held item is the preview 825D15C8 created while browsing (corrected 2026-11-06, remaining.md 1.4 Port).

### 2.3 Manipulate (mode 3) 825CA178 (plus 825CA030 for LB / LT hints)
Common: `825CA030(E, key)`: key 9 (LB press) -> if 825CDAD8: sound 0x1DAA5144, `E+716=1`, SetState(22) else `E+716 = 0`; key 53: `E+716 = 0` + SetState(22); key 10 (LT press): sound 0x9AFAF6AB, `E+717 = 1`, SetState(23 RefreshFineTune); key 54: `E+717 = 0`, SetState(23).
Lock-axis / rotate hint layer (`E+688`): key 6 (RB) / 7 (RT) / 9 / 10 with `E+688 == 0`: RB: sound 0x9AFAF6AB, `E+688 = 1`, SetState(25 ShowLockAxis); RT: `E+688 = 2`, SetState(26 ShowRotate). Key 50 (RB released) with `E+688 == 1` or 51 (RT released) with `E+688 == 2`: `E+688 = 0`, SetState(2 Manipulate).
Control sub-state `E+516`: 2 = move (default; `G mode 1`), 1 = axis-lock (`G mode 3`), 0 = rotate (`G mode 2`):
* In state 2: key 6 (RB press) (needs mask bit 7 or 6 clear): sound 0x37220C22, SetState(13 MoveOnLockedAxis), `G.SetMode(3)`, `E+516 = 1`. Key 7 (RT) (mask bit 5 "Manipulate_Rotate" clear): sound 0xD170DA55, SetState(14 RotateObject), `G.SetMode(2)`, `E+516 = 0`.
* In state 1: key 50 (RB released) -> SetState(2), `G.SetMode(1)`, `E+516 = 2`; in state 0: key 51 (RT released) -> same. (`825C9580` re-applies the mask.)
Buttons:
* 3 (B, mask bit 0 clear, `E+712==0`): sound 0x9886E6FF; `8288D330(G)` (cancel / put back the held object); if `E+532` (was picked up from the park) { `E+532 = 0; 82517260(P1+600, 1)` (restore undo snapshot) }; `SetMode(1)`; SetState(19).
* 4 (Y, mask bit 2): `8288D398(G)` (delete held; true if deleted) -> sound 0xB388FC9B, `SetMode(1)`, SetState(18 Delete).
* 5 (X, mask bit 3; needs no RB/RT/hint active and `G.held`): if exactly one object is held (list size 1) look it up in the catalog (82881C00(catalogMgr, modelRecord+68, &super,&sub,&item)): `E+104,112,120 = super,sub,item; E+128 = 82877B30(...); 825D0EF8(E+80)`. Then if `8288D398(G)` (put it away) -> `SetMode(2)` (catalog opened on that item = "new object / swap").
* 2 (A, place): if mask bit 4 "Manipulate_Place" set and not (LB held && !mask bit 9) -> ignore. Else collects the held list H (825C9780(.., 0,0)) and the clone list C (825C9780(.., 1, 1)); if `8288EF58(H,0,0)` (valid to place): `ok = 8288D280(G, E+64)` (place; E+64 = placement context); if !ok: sound 0x9A81F2E6 and SetState(19); if ok: sound 0x409E5DDA, `P1 flag+661 = 1`, `(P1+592)->u64=(-1, &83067060)`, and if "place and clone" (`E+554` LB held and mask bit 9 clear and clone list non-empty) -> `8288EF58(C)` then `8288D1F0(G, C, 1)` (re-pick the clones, stay in manipulate) else `SetMode(1)`. SetState(19). Cannot place: 825C8E20 (object-limit popup) / sound 0x9A81F2E6.
* 11 (L-stick click, mask bit 8 "Manipulate_Reset" clear): `P1 flag`, `82888DA8(held)` (reset the held object's rotation/height; INFERRED) + sound 0x773962FD.
* 1 (Back button, mask bit 1): `825C9F88` (quick menu). 
* 0 (Start) handled by `825C8D38` challenge popup only.

### 2.4 Group select (mode 4) 825C9818
* 3 (B, mask bit 0, `E+712 == 0`): sound 0x9886E6FF; `SetMode(1)`. 
* 4 (Y press, mask bit 17 clear): sound 0xC23E714F, `E+732 = 2` (remove mode). 2 (A press, mask bit 16 clear): sound 0xEA167A71, `E+732 = 1` (add mode). 46 / 48 (A / Y released): `E+732 = 0`.
* 5 (X): if LB held (`E+554`) and mask bit 18 (GroupSelect_Clone) clear: clone: list L (825C9780(.,.,1,1)), if non-empty and `8288EF58(L)`: `P1+661 = 1`, `8288D1F0(G, L, 1)`, `8288D488(G)`, then mode := 3 sequence (SetState(2), G mode 1, tuning 0xB5A9916A, `E+688 = 0`); else 825C8E20 popup. If LT not held and mask bit 15 (GroupSelect_Confirm) clear: `82516F10(P1+600)` (undo snapshot if there is a highlight list), `8288D418(G)` (pick up the group): sound 0xBF67C43D, `E+532 = 1`, mode := 3 sequence.
* 1 (Back button): `825C9F88` (quick menu).
* While `E+732` is 1 or 2 OnUpdate extends / shrinks the selection with the cursor (82887D50 and friends).

### 2.5 Quick menu input (state 54) — see section 4.

### 2.6 Analog / held GodHand actions (not FE codes; handled in the sim by cInput programs)
`input.cfg` lines 330-366 (RECOVERED): Cursor move = L-stick cubed (L/R/Fwd/Back), elevate = D-pad Up/Down held, camera rotate = R-stick cubed,
camera zoom = D-pad Right (in) / Left (out), object rotate = L-stick cubed, `Simple_*` variants = `.repeat` stepping (used by the 1-degree
rotate and tutorial), `GodHand_AdvancedModifier` = `LTrigger.held`. Registered by InputManager::LoadInputMap 82697740.

### 2.7 Sounds summary (hash high words)
0x9886E6FF cancel/back; 0xEA167A71 accept; 0x1DAA5144 LB duplicate on; 0x1A5383D3 Start; 0x31D866E5 open quick menu; 0x90D2BCB8 leave editor;
0x608EAD63 group picked; 0xBF67C43D picked up; 0xB388FC9B delete; 0x946E6B4A group-select start; 0x06D5C284 catalog enter; 0xAAC64840 spawn from catalog;
0x2F2CAED4 locked/limit; 0x19562DCD list tick; 0xA7189991 size cycle; 0x9AFAF6AB RB hint / LT fine tune; 0x37220C22 enter lock axis; 0xD170DA55 enter rotate;
0x773962FD reset; 0x9A81F2E6 cannot place; 0x409E5DDA placed; 0x91F127BC (825C8238); 0xD0066B02, 0x916434CF, 0x0BD61831 (G feedback in manipulate tick);
quick menu: 0x4CC8B818 back, 0xFE21DBE9 up, 0x64259AC2 down, 0xB4997B49 left/toggle, 0x1C45EA28 right, 0x55E36C95 colour apply-all, 0xEA167A71 accept.

## 3. `_global.SkatePark` natives (registration 825B3CE0, RECOVERED)
`E` etc. as in section 0. ParkSetup_* (825B45E8..825B46B8) belong to state 58 and are not editor natives.
Strings are produced as localisation keys `ID_SKATEPARK_...` upper-cased; the movie localises them. "Param n" = AS argument n.

| Native | Handler | Returns (exact) |
|---|---|---|
| AreWeInSkatePark | 825B4568 | Boolean: `82511168(worldFileInfo = sGameInfo+...[32]) != 0` (true when the loaded world is a skate.Park) |
| ItemSelectionReady | 825B45B0 | no value (AptNone): sets `E+512 = 1` (movie tells the engine the item tab finished building; OnUpdate then runs 825D15C8 to spawn the preview) |
| GetSuperCategories | 825B4780 | Array of E+100 strings: for i: `name = 825D16B8(i)` (attr 0x84 ... -2078334295 of the collection `CM+144[i]`); string = upper("ID_SKATEPARK_CATEGORY_" + name), or "ID_STRING_MISSING" |
| GetSubCategories | 825B4988 | Array of E+108 strings: for sub j: `n = 825CCAB0(E, j)` (count of unlocked items), key = upper("ID_SKATEPARK_CATEGORY_" + 828819B8(CM, E+104, j)); text = Snprintf("%s (%d)", Localizer FormatString(key), n) (R: the native returns localised text, e.g. "Premade Terrain (14)"; port since 2026-11-07, before it returned the bare key) |
| GetNumSubCategories | 825B4C00 | Integer `E+108` |
| GetSubCategoryName | 825B4C30 | Param0 j: String from 828816D8(828819B8(CM, E+104, j)) (the category's name resolved to a key) |
| GetSubCategoryDescription | 825B4D10 | Param0 j: upper("ID_SKATEPARK_CATEGORY_" + 828819B8(...) + "_DESCRIPTION") |
| GetTotalItemsUnlockedForSubCategory | 825B4E20 | Param0 j: Integer 825CCAB0(E, j) |
| GetItems | 825B4E70 | Array of E+116 strings: for item i: record = 828822E8(CM, E+104, E+112, i); if 825CCB38(E) (terrain item) name via 82881750(model) else 82881860(model). Both (R, 2026-11-07): null -> "ID_STRING_MISSING"; first '_' not at index 2 -> "#" + name; else "ID_SKATEPARK_OBJECT_" + upper(token): 82881750 token = name[3 .. next '_' from 3) (82891C88 find), 82881860 token = after the LAST '_' (82891D30 = find_last_of). E.g. ab_DMO_GLBL_ConstructionBarrier -> ID_SKATEPARK_OBJECT_CONSTRUCTIONBARRIER. Port: pause_submenus.cpp `item_name` (before: the whole name, so every row fell back to "#" + the model name) |
| GetItemsUnlocked | 825B5180 | Array of E+116 values: `82882060(CM, super, sub, i) ? dword_830855C0 : dword_830855BC` (AptBoolean true / false singletons) |
| GetItemsNewlyUnlocked | 825B5320 | same with 82882140 (newly unlocked flag = the unlock record's mIsNew, category 7; cleared only by 82511688 when a skate-park world unloads: remaining.md 1.5; the port clears at its world unload since round 8) |
| GetCurrentSuperCategoryIndex / SubCategoryIndex / ItemIndex | 825B46F0 / 825B4720 / 825B4750 | Integer E+104 / E+112 / E+120 |
| GetCurrentItemName | 825B5520 | String: `format(localise("ID_SKATEPARK_OBJECT"), name, itemIndex+1)`; name from 825D1838(super, sub, item) via 82881750 (terrain) / 82881860 (dynamic). (i.e. "<name> <n>"; the label ID_SKATEPARK_OBJECT takes the name and the 1-based index) |
| GetCurrentItemSizeInfo | 825B64E0 | String `format(localise("ID_SKATEPARK_ITEM_SIZE"), x, y, z)` where (x,y,z) = held object's extents from `G+5200 sub-object->vt+20(&v)` (floats, 0,0,0 if nothing held). No leading '#': the text field draws it as an unknown localizer id = " ", so the size line never shows in retail (section 12) |
| GetCurrentSnapState | 825B5650 | Boolean `G+0x17AC bit7` (6060) |
| GetCurrentCollisionState | 825B5688 | Boolean `G+0x17AC & 0x40` |
| GetCurrentInvertXAxisState / YAxisState | 825B56C0 / 825B56F8 | Boolean `G+0x17AC & 0x20` / `& 0x10` |
| GetCurrentCursorSpeed | 825B5730 | Integer `clamp(0..10, (int)((G+0x17B0 float - 0.4999) * 10.0))` (constants 822F94C0 = 0.4999, 821963E4 = 10.0); the stored speed is 0.5..1.5 |
| IsFengShuiShowingWarning | 825B57B8 | Boolean `G+0x174C` (byte; 5964, cleared in the G ctor 8288B2E8) |
| QuickMenu_IsOptionItemEnabled | 825C16C8 | always Boolean true |
| QuickMenu_IsQuickMenuItemEnabled | 825B57D0 | Param0 index i (0 Color,1 Branding,2 Style,3 Options,4 Copy,5 Paste,6 Undo,7 Redo): Boolean 825D02C0(i) (section 4.3) |
| IsObjectDropperEnabled | 825B5818 | Boolean 825D18A0 (catalog has >= 1 super category, super 0 has sub categories and items, and the NIS manager is not busy `cntlzw(vt...)>>5`) |
| IsUIEnabled | 825B5840 | Boolean `E+552` |
| IsCursorVisible | 825B5870 | Boolean `E+718` |
| GetTopLevelIconTabs | 825B58A0 | Array of E+100 strings: attr -611908540 (0xDB... icon name) of super category i via 825D1778(i); returns AptNone (nil) if E+100 == 0 |
| GetBottomLevelIconTabs | 825B59C8 | Array of E+108 strings for the current super category: "new" if any item of sub j is newly unlocked (82882140); else if any item unlocked (82882060) the icon name 82881A98(CM, super, j) else the string "locked"; AptNone if E+108 == 0 |
| GetBrandName | 825B5BE8 | Param0 0..6: "ID_SKATEPARK_BRAND_OFF", "_LOCAL", "_ONLINE", "_USERCREATED1" .. "_USERCREATED4"; anything else "#N/A" |
| GetNumBrands | 825B5D40 | Integer 7 |
| GetCurrentBrand | 825B5D28 | Integer `*(P1+2780)` |
| IsSpawnerPresent | 825B5D48 | Boolean 8288DCC8(G) (the park has a spawner object / skater start) |
| GetNumVisualTypes | 825B5D78 | Integer 82877828(): count of collections of Attribulator class 0x0BF4B510 (200586512) whose attr 824299062 (0x3117 ...) is non-zero |
| GetCurrentVisualTypeIndex | 825B5DA8 | Integer `Q+136` (quick menu state) |
| GetVisualTypeName | 825B5DD8 | Param0 k: collection = k-th enabled collection (82877998) of class 0x0BF4B510; String upper("ID_SKATEPARK_VISUALTYPE_" + attr -2078334295 string) or ID_STRING_MISSING |
| IsCurrentItemTerrain | 825B54C0 | Boolean 825CCB38(E) (catalog item is a static terrain piece rather than a DMO: `828667C8(...) == -1` and 82882378 non-zero) |
| IsWorldSpawner | 825B54F0 | Boolean `IsStateInStack(55)` |
| GetUnlockString | 825B5FA8 | String upper("ID_" + 82BF4498(item unlock id)) of the item key at `E+176` (u64 from E+176/E+180); "ID_STRING_MISSING" if none |
| GetSize | 825B60C8 | Integer 0..3 from 8287EBA8(held/selected model) (1 small, 2 medium, 3 large; 0 none) |
| GetStyle | 825B6170 | String "industrial" / "uni" / "downtown" / "invalid" from 8287E980(model) hash 1092199862 (0x41157836?) / 1556965238 / -1728725025 |
| GetColour | 825B62B8 | Array [r,g,b] ints = `(int)(float * 255)` of the palette entry `Q+116` of Attribulator class 0xB9EF6CB5 (collection 0x98754D68 7628C35B...), attr 1084392567 (0x40AE...) (three floats) |
| IsAnyItemHighlightedSelected | 825B5F50 | Boolean `G.highlightObj != 0 || G.heldObj != 0` (G+5204 / G+5200 `dtr` fields) |
| IsItemSelected | 825B5F80 | Boolean `G+5200 != 0` (an item is held) |
| IsColorChangeApplyAllowed | 825B65C0 | Boolean 825D0D18(): true if any selected / highlighted object record (112 B, field +36 == 1) is colourable (`828667C8 == -1` and `82866178(...)+224 != 0`) |
| IsColorChangeApplyAllAllowed | 825B65E8 | Boolean: filter bit 33 clear (the 64-bit word at E+536; corrected 2026-12-22) |
| IsColorChangeBackAllowed | 825B6638 | Boolean: filter bit 32 clear |
| IsStyleChangeAllowed | 825B6688 | Boolean 825D0BA8(): any selected record (field +36 == 1) whose model has style hash 8287E980 != -1 |
| IsPropertiesMenuAcceptButtonAllowed | 825B66B0 | Boolean `(E+540 & 0x200000) == 0` |
| IsPropertiesMenuBackButtonAllowed | 825B66F8 | Boolean `(E+540 & 0x8000000) == 0` |
| IsCollisionUnlocked | 825B6290 | Boolean true (always) |
| IsFineTuneModeEnabled | 825B6740 | Boolean `IsStateInStack(55) ? false : E+717` |
| IsDuplicateModeEnabled | 825B67A8 | Boolean `IsStateInStack(55) ? S+88 : E+716` |
| IsDuplicateModeAllowed | 825B6818 | Boolean `IsStateInStack(55) ? true : 825CDAD8()` |
| IsSelectingSubCategory | 825B6870 | Boolean `IsStateInStack(55) ? S+89 : E+719` |
ParkSetup_* : GetSelectedName 825B45E8 (`825D2D90(state58, idx)`), GetSelectedThumbnail 825B4638 (`"fe\source\images\skatepark\%s"` with 825D2CC0), GetSelectedBar 825B4688 (`state58+92`), IsSelectedParkUnlocked 825B46B8 (825D2B18).

Notes: (a) "model record" for GetSize/GetStyle/GetUnlockString = 8287E588(`*(u64*)(E+176)`) result (pair {pool, entry}); `E+176/E+180` is the catalog item key last selected.
(b) `G+0x17A0` byte (6048, `HIBYTE(SIMB[378].dtr)`) is a mode flag consulted by the quick menu enabling (4.3); INFERRED "visual customization only mode" (Lua IsInVisualCustomization).
(c) `G+0x17AC` flags default `(old & 7) | 0xC0` (snap and collision ON) at construction (8288B2E8), cursor speed `G+0x17B0 = 1.0`; settings come from `P2+652/+656` at editor entry.

## 4. Quick menu (state 54, screen 104)

### 4.1 Opening / closing
* Open: any editor mode (free cam, catalog, manipulate, group select) with **keycode 1 (Back button)** and mask bit 1 ("General_QuickMenu") clear:
  `825C9F88`: needs `QM busy flag (*(statesMgr[+216]+16)) == 0` and `!IsStateInStack(54)`; sound 0x31D866E5; `E+708 = 0`; `82D0AEF0(mgr, -1, 0x0100xxxx, 0)` pushes state 54.
  (HOST note: the previous port notes said "LB+B"; that is NOT what the editor code does. LB + B is not tested anywhere in 825CBB18.)
* QM OnEnter 825CDF30: first `E` goes to mode 6 (`SetMode`-like inline: leaves old mode as in 1.2, `E+528 = old mode`, `E+68 = 6`, `E+716` hint cleared with SetState(22), `G.SetMode(0)`, `825C9580`). Then `Q+136 = 82877B30(...)` (visual type index of the selected object), `Q+132 = 0`, `Q+112 = 0` (main menu), `Q+60 = 0` (selected row), `Q+64 = 0` (options row), `(*(vt+56))(Q, 104, 0)` = OpenScreen(104), `Q+68 = 0; Q+69 = 0; Q+144 = 0`. If `G+0x17A0 != 0`: `G.8288DBC8(0,0)`. If something is selected, the colour index `Q+116` = index of the palette entry (class 0xB9EF6CB5, `825CF010` entries) whose RGB equals `E+80` (selected object colour); G cursor `G+5836..` reset (floats 0, byte 6048=1).
* Close: `PopState` after the action (`FESTATEMGR.PopState`), after which E's `SetMode(E+528)` restores the previous mode (E mode 6 -> old). Back (3) in the main menu: if mask bit 27 ("QuickMenu_Back", `E+540 & 0x8000000`) clear: sound 0x4CC8B818, `SetMode(E+528)`, `PopState`. The quick menu OnLeave 825CE468: `825CE3E0`; restores G (`G.8288DBC8(1,0)`, `G+6xxx = 0`), clears the two lists `Q+124/128`, `(*(vt+60))(Q, 0)` = CloseScreen.

### 4.2 Menu rows and what A does (ReceiveInput 825CFEE8 -> by `Q+112` submenu: 0 main 825CF360, 1 options 825CE7E0, 2 colour 825CEAF8, 3 branding (inline), 4 style (inline))
Main menu rows `Q+60` (EnableX SetState value = row index 0..7, 825CE5E0 sends it on every move): 0 Color, 1 Branding, 2 Style, 3 Options, 4 Copy, 5 Paste, 6 Undo, 7 Redo.
Up (12): `do { Q+60 = (Q+60 - 1) mod 8 } while !825D02C0(Q+60)` (skips disabled rows), sound 0xFE21DBE9 on the first enabled one, then 825CE5E0; Down (13): 825CE560 (same going forward, sound 0x64259AC2). B (3): close (above). A (2) per row (each also needs its filter bit clear: Color 21, Options 22, Copy 23, Paste 24, Undo 25, Redo 26, Style 28, Branding 29):
* Color (0): sound 0xEA167A71; if no held object -> `82516F10(P1+600)` (undo snapshot); `Q+112 = 2; 825CEFA8(Q)`; `Q+96 = Q+80` (save colour), `Q+120 = Q+116`; SetState(10 ActivateColorMenu); SetState(23).
* Branding (1): same snapshot; `Q+112 = 3; 825CEFA8`; SetState(12 ActivateBrandingMenu); `Q+49 = 0`.
* Style (2): snapshot; `Q+112 = 4; 825CEFA8; Q+140 = Q+136`; SetState(11 ActivateStyleMenu); `Q+49 = 0`.
* Options (3): `Q+112 = 1`; SetState(8 ActivateOptionsMenu); 825CE718 (EnableX for the current option row).
* Copy (4): `82886168(E+400)` (copy selection into the clipboard list at E+400, 112-byte records), `SetMode(E+528)`, `PopState`.
* Paste (5): if `Q+69 == 0` and clipboard non-empty: `82886238(E+400)` (paste; true if it fits). On success `E.mode = 7` (with the leave-old-mode logic), `Q+68 = 1`, `PopState`. On failure popup titled `ID_SKATEPARK_OBJECTLIMIT_WARNING`, text `ID_SKATEPARK_TOO_MANY_OBJECTS`, one option `ID_COMMON_OK` (callback 825D0A88).
* Undo (6): sound 0xEA167A71; stops G (cancel held: `G+5200` stuff, `8288D330`), `E.mode = 8`, loading tag 128 on, `PopState`, `82517260(P1+600, heldFlag)` (restore previous snapshot).
* Redo (7): same with `82517528(P1+600)` (next snapshot).
Colour submenu (Q+112 == 2), keys: 2 (A, "Apply", mask bit 31 clear and `825D0D18` and not 8288DCC8): sound 0xEA167A71, `E+160 = Q+80` (store chosen colour 16 B), `825CEFA8`, `Q+112 = 0`, SetState(9 ActivateQuickMenu), 825CE5E0. 3 (B, bit 32 `ColorMenu_Back` clear): history trim (82517190 if nothing held), sound 0x4CC8B818, restore `Q+80 = Q+96`, `Q+116 = Q+120`, apply, `Q+112 = 0`, SetState(9). 5 (X, "apply to all", bit 33 `ColorMenu_ApplyAll` clear): sound 0x55E36C95, `825CEFA8`, `825CF1A0(Q,1)`, `825D07C0(Q)`: the whole park, after a yes / no popup (`ID_SKATEPARK_APPLY_ALL_COLOUR`, 825D0960; NOT ported, X does what A does). 12 / 13 (up/down, bit 30 `ColorMenu_Select` clear): grid of 8 columns: `Q+116 -= 8` / `+= 8` with wrap (only if palette > 8 entries, sounds 0xFE21DBE9 / 0x64259AC2); 14 / 15 (left/right): `Q+116 -= 1` / `+= 1` with wrap (sounds 0xB4997B49 / 0x1C45EA28); each then `825CF1A0(Q,0)` (apply live colour preview to the selection) and SetState(23). Palette = `GetColour` source (class 0xB9EF6CB5); the movie also reads `Game.ColourPicker_GetColours` / `ColourPicker_GetColourIndex` (const list).
Options submenu (Q+112 == 1), row `Q+64` 0..4 = 0 Snap (G+0x17AC bit 7, state 13/18), 1 Invert Y (bit 0x10, state 15/20), 2 Invert X (bit 0x20, state 16/21), 3 Cursor speed (state 17/22), 4 Collision (bit 0x40, state 14/19). Up (12): `Q+64 = (Q+64-1) mod 5`, sound 0xFE21DBE9; Down (13): `(Q+64+1) mod 5`, sound 0x64259AC2; both 825CE718 (sends EnableX: row0 18, row1 20, row2 21, row3 22, row4 19). B (3): sound 0x4CC8B818, `Q+112 = 0`, SetState(9), 825CE5E0. Left/Right (14/15): sound 0xB4997B49; toggle bit: snap -> `G+0x17AC ^= 0x80` and `G.snapByte = bit7`, SetState(13); invert Y -> `^= 0x10`, `G+6008?` sign float = -1.0 / 1.0 (the float at the `[375].GetRandomValue` slot), SetState(15); invert X -> `^= 0x20`, sign float (slot `[375].GetRandom`) = -1.0 / 1.0, SetState(16); collision -> `^= 0x40`, `G+collision byte = bit6`, SetState(14); cursor speed: `v = clamp(0.5 .. 1.5, v -/+ 0.1)` stored at `G+0x17B0` (left -0.1, right +0.1), SetState(17). (Persisted to `P2+652/656` when the profile is saved: the values are applied from P2 at editor entry; the toggles change G only, 825CE7E0 does not write P2 directly. INFERRED that settings sync back on leave.)
Branding submenu (Q+112 == 3): selected brand `Q+148` (starts as `*(P1+2780)`), original `Q+152`. A (2): sound 0xEA167A71, `*(P1+2780) = Q+148`, `82515708(P1)` (apply brand to the park: rebuilds the brand strings at P1+2784..), `Q+112 = 0`, SetState(9). B (3): history trim, `Q+148 = Q+152`, `*(P1+2780) = Q+148; 82515708`, sound 0x4CC8B818, SetState(9), 825CE5E0. Brand rows are in the movie's menu_picker, which highlights through the state's menu hooks: `OnMenuHighlight` sets `Q+148`; `825D01C8(Q, row)` is the "item enabled" hook: rows 2..6 (online / user-created brands) need `8245A2D0()` (signed in / online?) and for row 2 `82518150(dword_830670AC, 82742E30())`; rows 0, 1 always enabled.
Style submenu (Q+112 == 4): the movie's menu_picker highlight / select call the state: `OnMenuSelect(row)` = 825D0120(Q, ?, row): if `825D0BA8()` (style change allowed) -> sound 0xEA167A71, `Q+136 = row`, `825D0B20(Q)` (apply: if `G+0x17A0` then `825CCA18(E, Q+136)` else `825D0A98(Q, 1, Q+136)` = sets busy `Q+132 = 1`, loading tag 128 on, `828772A8(&catalog+11, 1, typeIndex)` applies the visual type to the selection), `Q+112 = 0`, SetState(9). Highlight (cursor over a style) applies it as a preview with `825D0A98(Q,0,..)`/`825CFE88` (`82877490(&catalog+11, Q+124, Q+128)` clears the preview). B (3): `Q+136 = Q+140` (restore), re-apply with `825D0B20`, sound 0x4CC8B818, `825CFE88` if not busy, SetState(9). X (5) (apply to all): `Q+144 = 1`, `825D0A98(Q, 0, Q+136)`, returns 1 (consumed).
`Q+132` (busy) set ->`ReceiveInput` returns 1 immediately (ignores input) until the sim reports done.

### 4.3 Row enabling 825D02C0(i) (QuickMenu_IsQuickMenuItemEnabled)
i > 7 -> true. 0 Color: `G+0x17A0 ? 825D0D18() : !(E+540 & 0x200000)`. 1 Branding: `!(E+540 & 0x20000000)`. 2 Style: `G+0x17A0 ? 825D0BA8() : !(E+540 & 0x10000000)`.
3 Options: `!(E+540 & 0x400000)`. 4 Copy: false if `G+0x17A0` or `E+540 & 0x800000`; else `G.8288D840(list, 1, 0)` non-empty (selection non-empty). 5 Paste: false if `G+0x17A0` or `E+540 & 0x1000000`; else `E+500 == 0 && clipboard (E+400..E+404)/112 != 0 && (G+5200 == 0 || G+5200->vt+88(...) != 0)`. 6 Undo: false if `G+0x17A0` or `E+540 & 0x2000000`; else history count (deque at P1+612..640, 12-byte entries) != 0 and `P1+652 != 0` and `P1+652 <= count`. 7 Redo: false if `G+0x17A0` or `E+540 & 0x4000000`; else `P1+652 + 1 < count`.
* **Filter bits (2026-12-22, from the assembly).** The filter is one 64-bit word at E+536, so the decompiler's `E+540 & ...` is its low half: rows Color 21,
  Branding 29, Style 28, Options 22, Copy 23, Paste 24, Undo 25, Redo 26, Back 27; the colour page Select 30, Apply 31, Back 32, all 33. Port: `ParkEditModel::filtered`.
* **Groups (2026-12-22).** Clone (LB + X, 825C9780), copy (82886168), colour and style (828772A8) take every highlighted item (`8288D840`); the group is still there when the
  quick menu closes (SetMode(E+528) from mode 6 does not start a new one). After a clone of highlighted items the camera zooms (8288D488).
* HOST: a pasted group keeps its items' own rotation; TU3 turns it to the last placed one (`8288D1F0(E+480, E+400, 0)`).
Undo history (825...): `P1+600` object; `82516F10` pushes a snapshot (max 6 entries: when count == 6 drops the oldest; truncates redo tail), `82517260(h, keepFlag)` restores the snapshot at `h+52 - 1` (calls `824FB7C8(P1+32)`, DMO sim manager rebuild `82883D48(DmoSimManager, 0,1,1)`, loads the saved park block through `82514318(P1, ptr, size, 0)`, `8287F5A0`), `82517528` steps forward. Snapshot records are 12 bytes {data ptr, size, token}.

## 5. Object limit / Feng Shui
RECOVERED:
* FE-side warnings (all "ID_SKATEPARK_OBJECTLIMIT_WARNING" title): 825C6458 (World spawner / generic: sound 0x2F2CAED4, `G.SetMode(0)`, popup text `ID_SKATEPARK_TOO_MANY_OBJECTS`, one button `ID_COMMON_OK`, callback 825C9568 re-enables), 825C8E20 and 825C8F10 (same popup for the dropper state, 240 B each; 8E20 = cannot place / spawn, 8F10 = selection too large (called when the selection routine returns 3)), 825CF360 inline (paste failure). 825C6548 is the "reset all objects" confirmation popup (title ID_COMMON_WARNING, text ID_DMO_RESET_CONFIRMATION, options ID_COMMON_YES / ID_COMMON_NO, callback 825C6638: Yes -> `8288D330(G)`, NIS manager reset call, `82884100(DmoSimManager)` (remove all placed DMOs), 825C7480(S, 1)).
* `IsFengShuiShowingWarning` = `G+0x174C` (5964).
* Movie side (objectdropper.const): clips `mFengShui`, `mcTerrainBar`, `terrainText`, `mLightBlueBar`, `mcBlueBacker`, `mcSmackableBar`, `smackableText`, labels `ID_SKATEPARK_FENGSHUI_TERRAIN` / `ID_SKATEPARK_FENGSHUI_SMACKABLE` / `ID_SKATEPARK_OBJECTLIMIT_WARNING`, natives used: `IsCurrentItemTerrain`, `IsFengShuiShowingWarning`; engine mode `RefreshFengShui` (19) is sent after every add / remove / place / delete / undo.
NOT FOUND: the numeric bar values. No SkatePark native returns a Feng Shui total; the only candidates are variables the engine writes into the movie (not located) or the per-item `FPSCost` capability (attribute name string at 0x820CF96C; DMO recipe has 6 items with FPSCost 11000, see research/OBJECT_DROPPER.md). The writer of `G+0x174C` is not a plain `stb` (only the ctor writes that offset), so the over-budget computation is still unknown. Needs the sim agent (G+5200 sub-object, DMO sim manager) or a bytecode disassembly of RefreshFengShui in objectdropper.apt.

## 6. Script / Lua commands
### 6.1 Two hash tables (RECOVERED)
Command ids are FNV-1 hashes (seed 0x811C9DC5, mult 0x01000193, `h = h*prime ^ c`) computed in static initialisers (not recognised as functions):
* FE service provider commands, array `dword_830B7EF0` (init code 82F7305C..; 21 entries, field idx -> name): 0 ShowHUD, 1 HideHUD, 2 ShowTutorialCalloutHUD, 3 HideTutorialCalloutHUD, 4 ModifiedCentralMessage, 5 CentralMessage, 6 ModifiedCustomCentralMessage, 7 CustomCentralMessage, 8 ActivateMinimalScoringHUD, 9 DeactivateMinimalScoringHUD, 10 ShowObjectDropperUI, 11 HideObjectDropperUI, 12 ClearObjectDropperInputFilters, 13 AddAllObjectDropperInputFilters, 14 RemoveObjectDropperInputFilter, 15 DisableObjectDropper, 16 EnableObjectDropper, 17 ShowMapTutorial, 18 HideObjectDropperCursor, 19 ForceGrindLengthDisplay, 20 ForceBailTimeDisplay.
  FNV-1 values: ShowObjectDropperUI 0xCE23AFBF, HideObjectDropperUI 0xCA601D3E, ClearObjectDropperInputFilters 0xDDDC583E, AddAllObjectDropperInputFilters 0xDD85FB53, RemoveObjectDropperInputFilter 0x277348CE, DisableObjectDropper 0x8075B626, EnableObjectDropper 0x4EEF35F7, HideObjectDropperCursor 0xB276F2EE.
* Presentation-director command enum (array `dword_830CA8A0`, 73 entries, init 82F905D0..): the same names appear at indices 53 ShowObjectDropperUI, 54 HideObjectDropperUI, 55 ClearObjectDropperInputFilters, 56 AddAllObjectDropperInputFilters, 57 RemoveObjectDropperInputFilter, 58 WorldScriptCommand, 59 WorldScriptCommandAndWait, 60 DisableObjectDropper, 61 EnableObjectDropper, 62 ExecuteProgressionStategraph, ... (the dispatcher 82DBA8F8 maps an enum `<73` to the hash, looks the hash up in the registered handler map and calls the handler vt+4 / +20 / +28).
### 6.2 Handlers (RECOVERED: FE service provider vtable 0x822FFD0C, command handler 82578A80, ctor 82578010)
`a1+2304` = E (ctor argument 3 = state 53), `a1+2308` = presentation object (ctor arg 4 = `director+0x1C0`). Arg string = command argument 1 (`cmd[1]`).
* ShowObjectDropperUI (10): `E+552 = 1`; SetState(20 EnableUI).
* HideObjectDropperUI (11): `E+552 = 0`; SetState(21 DisableUI).
* ClearObjectDropperInputFilters (12): `E+536 (u64) = 0x0000000100000000` (high word 1, mask low word 0 = everything enabled); `G[375].dtr = 0` (the mirrored G filter word at G+6000 -> 0).
* AddAllObjectDropperInputFilters (13): `E+536 = -1`; `G+6000 word = -1`; `825C96E0(E, 19)` and `825C96E0(E, 20)` (re-enable General_Pan / General_Elevate camera filters: i.e. "all buttons blocked but pan/elevate keep working" hmm: see 825C96E0; INFERRED it clears those two filter bits).
* RemoveObjectDropperInputFilter (14): `bit = map[GetHashValue32(arg)]` (rbtree at service provider +708; names below) -> `825C96E0(E, bit)` clears that filter bit.
* DisableObjectDropper (15): `*(presentationObject + 13) = 1`; EnableObjectDropper (16): `= 0` (consulted by the phone-list option; INFERRED).
* HideObjectDropperCursor (18): `E+718 = 0` (IsCursorVisible false).
* ShowMapTutorial (17): `PushState(71)`; ForceGrindLengthDisplay (19) / ForceBailTimeDisplay (20): `P3+541 = (arg == "True")` / HOM scoring flag.
Filter name -> bit (rbtree built in 82578010, all RECOVERED): 0 General_Back, 1 General_QuickMenu, 2 General_Delete, 3 General_NewObject, 4 Manipulate_Place, 5 Manipulate_Rotate, 6 Manipulate_LockAxesLR, 7 Manipulate_LockAxesUD, 8 Manipulate_Reset, 9 Manipulate_PlaceAndClone, 10 Catalog_Browse, 11 Catalog_Select, 12 FreeCam_PickUp, 13 FreeCam_GroupSelect, 14 FreeCam_Clone, 15 GroupSelect_Confirm, 16 GroupSelect_Add, 17 GroupSelect_Remove, 18 GroupSelect_Clone, 19 General_Pan, 20 General_Elevate, 21 QuickMenu_Color, 22 QuickMenu_Options, 23 QuickMenu_Copy, 24 QuickMenu_Paste, 25 QuickMenu_Undo, 26 QuickMenu_Redo, 27 QuickMenu_Back, 28 QuickMenu_Style, 29 QuickMenu_Branding, 30 ColorMenu_Select, 31 ColorMenu_Apply, 32 ColorMenu_Back, 33 ColorMenu_ApplyAll, 34 General_AdvancedModifier.
The same registration table also maps 26 HUD component names (TimerHUD 0 ... KilledItHUD 25; PhonelistHUD = 18).
### 6.3 Lua module `ObjectDropper` (82C716C8 `BindModule("ObjectDropper", table 0x823237E0)`, RECOVERED list; implementations forward to `cChallengeDMOManager` virtual calls, internals not read)
IsInDropper 82C61C58, IsInCatalogMode (828385C0 name wrong), IsInFreeCamMode 82C624C0, IsInManipulateMode 82C62528, IsInGroupSelectMode 82C62590, IsInQuickMenu 82C625F8, IsInVisualCustomization 82C62660, GetNumberOfItemsSelected 82C626C8, GetNumberOfItemsHighlighted 82C62738, IsHoldingItemOfModelID 82C627A8 (arg parsed with ConvertAToI64), IsHighlightingItemOfModelID 82C62838, IsTransformSimilarToSelectedItem 82C628C8, IsOrientationSimilarToSelectedItem 82C629A8, IsLocatorHeightSimilarToSelectedItem 82C62A30, GetNumberOfItemsCopied 82C62AB8, GetSelectedItemTerrainID 82C62B28, GetSelectedItemObjectID 82C62BC0, GetHighlightedItemTerrainID 82C62C30, SetCatalogFilter 82C62CC8, SetCachedOrientation 82C62E08. (Tutorial conditions for the skate.Park tutorial; not needed for free editing.)

## 7. Entry and exit
* Phone list (hud2/hudphonelist): natives `HUDComponents.GetPhoneListCanShowObjectDropperOption` (8265B870 registration, handler 82661100 -> 82668EB8), `GetPhoneListCanResetAllObjectsOption` (82661128: `82669090() || VisualTransitionMan[21]+16`), `GetPhoneListCanShowPhotographerOption`, `GetPhoneListCanShowMusicOption`; movie labels `ID_PHONELIST_EDIT_PARK` (in a park; `SkatePark.AreWeInSkatePark`), `ID_PHONELIST_OBJECTDROPPER`, `ID_PHONELIST_RESET_ALL_OBJECTS` (on Y_hud, mButton3). Phone input handler 826682B0 (state 3 = maximised): key mask 64 (B button slot of the phone) -> the edit entry: `GlobalFEPlaySound 0xF338B735`, close the phone (82668998); **if the loaded world is not a skate.Park** (`82511168(...)==0`) send Flow message **122** (WorldSpawner, FE state 55); **else** (skate.Park) if `82515278(P1, &r0,&r1,&r2)` ok or a challenge is active send Flow message **121** (ObjectDropper, FE state 53); otherwise popups 0xBE / 0xBD / 0xBC / 0xBF (cannot edit: no space, no signed-in, etc.). Mask 256 (Y): `826691D0()` -> sound 0xF338B735, close phone, `locatorMan->ResetAllLocators()` (the "reset all objects").
* `82668EB8` (CanShowObjectDropperOption) is false when: `VisualTransitionMan[21]+16` set, `ChaseIsOn()`, a game-module sub-object flag, `825D18A0()` false (catalog empty / NIS), online modes (gameMode == OnlineChallenge or OnlineFreeSkate), in challenge: only when the active challenge's attribute 1053344407 is non-zero and presentation object `+13` (Disable/EnableObjectDropper) is 0; otherwise true (and when pedestrians involved in challenges 827CE400).
* Flow state 8270A4B8 (msg 121): phase 1 (update): first call sets `+219`; then reads the UI input device (position, orientation), runs the camera/cursor probe `82515A38(P1, pos, orient, 0, 0xC2D3F551)` (rays from the skater through attribute collection class 0x9C71C581 key 0xDCB447FD / 0xC2D3F551 to find the start spot; result stored `P1+191*16`), then `FESTATEMGR.PushState(53)`; phase 0 sets `FESTATEMGR+...=false`, clears the "mbSessionMarkerUp" flag, `QueryModule<GameModule>...+6 = 1`. Flow state 8270A5F0 (msg 122): 4 s timeout (`+212 += 1/60`), `82515A38(P1, pos, orient, 1, 0x80F987BE)`, sets FE flags `+24 |= 1`, `PushState(55)`; broadcasts message 0x7949DAC1 (arg 1/0) around it, loading tag on/off.
* Leave: `825CB440(E, toPause, flow, pop)`: sound 0x90D2BCB8; `E+709 = toPause; E+52 = 1`; current mode -> 0 with the leave logic (1.2), `SetMode`-equivalent `E+68 = 0`, `G.SetMode(0)`; loading tag on; camera restore (`E+624..687` or from the active challenge's attribute 0xB9 ... camera); posts sim message 0x9A96B5F7 (camera matrix `E+624`, size 0x60, flag 1); if `flow`: `82511ED8()` = Flow message **119** (leave editor / re-enter gameplay); else `PopState`. B in free cam passes `toPause=0`; Start passes `toPause=1` (then OnLeave's slot 12 825C8410 pushes state 56 = pause menu).
* Flow message 120 = "Save Park" flow (8270A278, from the pause menu "Save Park", see research/SAVE_PHOTOS_REPLAYS_PARKS.md).
* `IsWorldSpawner` = state 55 on the stack. The open world uses the same two movies (screen 103 with `kIsSpawner`, `dropper` label; `editor` label in a skate.Park per OBJECT_DROPPER.md) but S has its own state class (section 1).

## 8. FE -> simulation interface (what E / Q call on G and managers)
G offsets used by the FE: +4 (owner/mutex), +5200 held-object sub-object (+5204 highlighted object ptr, +5212/+5213 two flags set by `8288DBC8`, +5214 byte, +5328 byte, +5340 byte), +5792..5848 camera/cursor frame (vec4s, float at +5848), +5960..5968 bytes, +5968 "picked from park", +5976 active tuning Attribute::Instance, +5992 sim mode (0 off, 1 free cam, 2 object rotate, 3 axis-locked move), +6000 FE-mirrored filter/flag word, +6004 / +6008 invert X / Y signs (+/-1.0), +6048 byte (spawner mode flag), +6049 byte, +6052 dword, +6056 float 0.3, +6060 flags (0x80 snap, 0x40 collision, 0x20 invert X, 0x10 invert Y), +6064 float cursor speed 0.5..1.5, +5964 Feng Shui warning byte.
Calls (arg meaning from the FE call sites; sim agent to confirm):
| Function | Args | Used for |
|---|---|---|
| 8288B4E0(G, mode) | mode 0..3 | change GodHand sim mode (see +5992); mode 2 / 3 enter rotate / axis-lock behaviours; leaving mode 2 restores the cached orientation |
| 8288B6A0(G, hash) | tuning key | load tuning collection (0x2D7D2152 default, 0x3F2B09C8 free cam, 0xB5A9916A manipulate) |
| 8288B708(G, pos, 1, assetList, settings, 1, cursorHeight) | | enter editor (cursor start) — OnEnter |
| 8288B9E8(G) | | leave editor — 825CB440 |
| 8288DBC8(G, a, b) / 8288DB00(G, on) | | set highlight / collision-feedback flags (+5212/+5213, FE side flags); DB00 toggles the spawner-visibility feedback (+6048, FE flag +300 of owner) |
| 8288D1F0(G, list, 1) | list of u64 object ids | select these objects (re-pick after paste / clone) |
| 8288D488(G) | | start holding the selection (moves it with the cursor) |
| 8288D418(G) | | pick up the highlighted object (returns false if already holding); sets `+5968=1` |
| 8288D330(G) | | drop / cancel the held preview (catalog back, B in manipulate, QM undo) |
| 8288D398(G) | | delete the held object(s): true if deleted (Y in manipulate; X "swap" first removes the held one) |
| 8288D798(G) | | delete the highlighted object (Y in free cam; repeated while held) |
| 8288D280(G, ctx = E+64) | | place the held object(s): true if placed (A in manipulate) |
| 8288EE08(G, E+180) | catalog item key | CanPlace (Feng Shui) of that item (A in catalog); false = limit reached (corrected: the held item is the preview, remaining.md 1.4 Port) |
| 8288EF58(list, 0, 0) | list of object ids | "can all be placed / fit under the object limit" validity check |
| 8288D840(G, outVec, onlyHighlighted?, b) | | fill vector of 112-byte object records (+64 u64 id, +68 catalog id, +36 type 1 = dynamic, +100 flags) — `825C9780` wraps it and copies ids |
| 8288DCC8(G) | | IsSpawnerPresent |
| 8288DC58(G, vec) | | cursor ground height query (returns double) used when entering |
| 82889DA0 / 82889E38 / 82889EA8 / 82888DA8 / 82888FE8 / 82887F38 / 82887D50 (G+5200 ...) | | held/selection sub-object ops: cancel selection box, finalise, begin selection box at cursor, reset held object, spawn preview model (item index, flags, transform) from the catalog, set preview position, extend / shrink selection (returns 3 = limit) |
| 82516F10(P1+600), 82517190, 82517260(h, flag), 82517528(h) | | undo snapshot push / trim / undo / redo (4.3) |
| 82514318(P1, ptr, size, 0), 82515708(P1) | | load a park snapshot / apply branding |
| 82883D48(DmoSimManager, 0,1,1), 82884100(DmoSimManager), 8287F5A0(mgr) | | rebuild / clear dynamic objects |
| catalog (`SIM.ws.mTeleportManager` = catalog manager CM; names are wrong) | | 828819B8(CM, super, sub) -> sub category id; 82881B78(CM, super, sub) -> item count; 828822E8(CM, super, sub, item) -> item record {pool entry, model}; 82882060 unlocked; 82882140 newly unlocked; 82881F40 / 82881D90 / 82881E68 lock reasons; 82881C00(CM, modelId, &super,&sub,&item) reverse lookup; 82881968(CM, super) sub count; 82881A98 icon name; 82881750 / 82881860 / 828816D8 name strings; 8287E588 / 8287E980 / 8287EBA8 model record / style hash / size class |
| 82877828 / 82877998 / 828772A8 / 82877490 / 82877B30 | | visual types: count, k-th collection key, apply to selection `(mgr, mode, typeIndex)`, clear preview, current index |

## 9. Movies' ActionScript (constant lists, RECOVERED from `.const`; bytecode not disassembled)
objectdropper.const natives: `SkatePark.{IsWorldSpawner, ItemSelectionReady, GetCurrentSuperCategoryIndex, GetSubCategories, GetCurrentSubCategoryIndex, GetSubCategoryDescription, GetItems, GetItemsUnlocked, GetItemsNewlyUnlocked, GetSubCategoryName, GetCurrentItemIndex, GetUnlockString, IsSelectingSubCategory, IsCurrentItemTerrain, IsFengShuiShowingWarning, GetSuperCategories, GetSize, IsUIEnabled, GetStyle, GetColour, GetCurrentItemSizeInfo, IsSpawnerPresent, IsItemSelected, IsDuplicateModeEnabled, IsDuplicateModeAllowed, IsFineTuneModeEnabled, IsCursorVisible}`; labels: `ID_PHONELIST_RESET_ALL_OBJECTS`, `ID_SKATEPARK_RESET_OBJECT`, `ID_SKATEPARK_DUPLICATE`, `_FINETUNE`, `_LOCKAXIS`, `_ROTATE`, `_SELECT`, `_NEW_OBJECT`, `_ACTIVATE_GROUP_SELECTION`, `_PICK_OBJECT`, `_ADD_TO_SELECTION`, `_REMOVE_FROM_SELECTION`, `_MANIPULATE_LINE1/2`, `_LOCKAXIS_LINE1/2`, `ID_OBJECTCATEGORY_HELP_MOVE_LOCKED_AXIS`, `ID_OBJECTCATEGORY_HELP_SNAP_OBJECT`, `ID_SKATE_PARK_PICK_DELETE`, `ID_SKATEPARK_SELECT_WITH_DUPLICATE`, `ID_SKATEPARK_SEELCT_OBJECT`, `ID_SKATEPARK_TITLE`, `ID_SKATEPARK_PROPERTIES_NB`, `ID_SKATEPARK_BACK`; frames `FreeCam, Catalog, GotoItems, GotoSubCategories, Delete ("delete"), Manipulate ("place"), GroupSelect ("groupadd"), SnapObject, MoveOnLockedAxis, RefreshInfo, RefreshFengShui, HideSelection, ShowSelection, RefreshDuplicate, RefreshFineTune, ShowLockAxis, ShowRotate, RefreshSize, RefreshStyle, NextValue/PrevValue`; the movie root also uses `ScreenManager.OnLoaded`, controls menu_picker, scrollbar, tabs, swatch_renderer, button_item2. These agree with section 3 (all 27 natives it calls exist) and with the SetState values used in code.
objectquickmenu.const natives: `SkatePark.{IsCollisionUnlocked, QuickMenu_IsQuickMenuItemEnabled, QuickMenu_IsOptionItemEnabled, GetCurrentSnapState, GetCurrentCollisionState, GetCurrentInvertXAxisState, GetCurrentInvertYAxisState, GetCurrentCursorSpeed, IsPropertiesMenuBackButtonAllowed, IsPropertiesMenuAcceptButtonAllowed, IsColorChangeApplyAllAllowed, IsColorChangeBackAllowed, IsColorChangeApplyAllowed, IsStyleChangeAllowed, GetNumVisualTypes, GetVisualTypeName, GetCurrentVisualTypeIndex, GetNumBrands, GetBrandName, GetCurrentBrand}` and `Game.{ColourPicker_GetColours, ColourPicker_GetColourIndex}` (not in the SkatePark object; GetColour is the dropper movie's); labels `ID_SKATEPARK_QUICKMENU_{OPTIONS, COPY, PASTE, UNDO, REDO, STYLE, BRANDING, COLOUR, SNAPPING, COLLISION, INVERT_XAXIS, INVERT_YAXIS, CURSOR_SPEED}`, `ID_SKATEPARK_OBJECT_APPLY_PROPERTY(_TO_ALL)`, `ID_COMMON_ON/OFF/BACK/ACCEPT`; submenu frames `main, options, color, style, branding`.
Not natives found in either const: bar values for Feng Shui (section 5), `GetColour` source of the swatch grid (QuickMenu uses Game.ColourPicker_*).

## 10. Open / not found
1. Feng Shui bar numbers, the budget limits (terrain vs smackable), the `G+0x174C` writer: NOT FOUND (needs the sim side or the RefreshFengShui bytecode).
2. Exact meaning of every field in the 112-byte object record, the clipboard list `E+400`, `E+480..500`: INFERRED from use only.
3. `825C96E0`: read (2026-12-27): `E+536 &= ~(1<<bit)`, then 825C9580.
4. The screen object's slot-7 implementation (value of each mode constant) was not read; value = table index is INFERRED from usage.
5. WorldSpawner state S (55) internals (825C5AF8 OnEnter, 825C6058 update, mode handlers 825C66D8 / 825C6C68 / 825C70E0 / 825C7480 / 825C7720) only summarised: input differs (RT = rotate hint, X = reset-all popup via 825C6548, A place via same sim calls), no catalog.
6. The Attribulator collections `objectdropper` (class 0x9C71C581; keys 0x2D7D2152, 0x3F2B09C8, 0xB5A9916A, 0xC2D3F551, 0x80F987BE, 0xDCB447FD), `fe_park_categories`, the visual-type class 0x0BF4B510 and the colour palette class 0xB9EF6CB5 are not in `private/mission-data/collections.jsonl` (challenge vaults only): values (speeds, limits, palette) must be read from db.big.
7. Semantics of several sim helpers are named from call-site behaviour only (marked INFERRED); the sim agent's spec for 8288C310 / 828883D8..8288EF58 should replace them.
8. Exact AS bytecode behaviour of `RefreshItemInfo`, `UpdateShiftButton` etc. is not disassembled.
9. The challenge Start popup: read and ported (section 11.3).

## 11. Who owns Start, and what closing a sub-screen returns to (2026-11-13)

### 11.1 TU3 (R, sections 1.2, 2, 4.1, 7 above)
* The editor (state 53) is pushed over the game by Flow message 121: there is no Start hub (state 56) under it.
* Start (key 0) reaches only the state on top. `825C8D38`: free cam (`825CBB18`) leaves to the pause menu when no challenge is active
  (`825CB440(E, toPause = 1)`: `E+709 = 1`, slot 12 `825C8410` then pushes state 56); catalogue, manipulate and group select have no
  Start case. The quick menu's ReceiveInput `825CFEE8` handles no Start. A popup takes the input alone (`E+52 = 1`: `825EC0E8` calls
  neither the state's ReceiveInput nor its movie).
* B in free cam: `825CB440(E, toPause = 0)`: state 53 pops back to the game (Flow message 119). No pause menu.
* The quick menu (state 54) is pushed over state 53 (`825C9F88` -> `82D0AEF0`) and pops back to it (`PopState`, then the editor's
  `SetMode(E+528)`); the popups are StateManagerFrontEnd's popup list over the state. Neither goes through the Start hub.

### 11.2 The port
Before 2026-11-13 the quick menu and the editor's popups went through `PauseFrontEnd::open_screen`, the "crossbar row" route: it kept
one current screen, closing it reopened the crossbar, and `PauseMenuHost::frame` handed TU3's key codes to the editor only while the
editor's movie was the current screen. Seen in hidden scripted runs (StartPark, `--dropper-open-at 40`, `--menu-input F:pad=...`):
* quick menu (any submenu) or a popup up, Start: "FE pop all" (it closed with no callback, the editor's movie stayed open but was
  no longer current: no key reached it again), the next Start opened the crossbar over the live editor;
* quick menu closed with B (and Copy / Paste / Undo / Redo / Style X): "FE pop screen" = the crossbar opened, the editor orphaned;
* a popup answered: the crossbar opened, then the host reopened the editor's movie (state 55 still does);
* B in free cam: the editor left into the crossbar.
Now (`assets/src/challenge_map.cpp`, `viewer/examples/pause_menu_host.hpp`, `tools/deck_viewer/main.cpp`):
* `PauseFrontEnd::push_overlay(row)` pushes a screen OVER the current one (a pile, `under_`); when the overlay closes the screen
  under it is current again and no crossbar opens ("FE pop overlay"). `toggle()` (pop all) closes the pile too.
* `PauseMenuHost::open_quick_menu` and `show_park_popup` (when the TU3 editor is the current screen or under an overlay) use it;
  the other popup users (Save Park, My Parks) keep `open_screen`.
* `PauseMenuHost::frame`: Start toggles the pause menu only when the editor is not on the stack. Editor on top: its ReceiveInput
  (as before). Editor under its quick menu / a popup: Start does nothing.
* `PauseFrontEnd::pop_to_world()`: the editor's B (`Sim::leave(false)`) asks for it, so its screen closes into `State::closed`
  ("FE pop screen (to the world)"); Start (`leave(true)`) pops to the crossbar as before = state 56.
* The state-53 popups no longer reopen the movie (`ParkEditModel::popup_resume` removed); the GodHand gets no pad input while the
  editor's movie is not the current screen (TU3: `825C8E20` / `825C8F10` / `825C6458` call `G.SetMode(0)`, the callback restores it;
  the quick menu is mode 6). HOST: the mode is kept and the input zeroed.
* State 55 (the open-world spawner) shares the popup overlay and the Start rule; it still reopens its movie after a popup
  (`world_spawner::popup`, `spawner_resume`), which restores its GodHand mode. Its B already left without the crossbar.
* KEPT TU3 quirk: YES on a locked item (0xC0 / 0xC1) without a network ends with `E+52 = 1` / `E+708 = 0` and nothing gives the
  editor its input back (remaining.md 1.6). Start used to leak out of that state in the port; it no longer does (as TU3).
* Verified (2026-11-13, Release build `.TESTING BUILDS\builds\park-editor-ui`, hidden + muted, StartPark, `--dropper-open-at 40`,
  `--menu-trace`, pad presses through `--menu-input F:pad=NAME/2`; every run SHUTDOWN clean, validation 0; the same scripts on
  build-main gave the old traces above): free cam B -> "PARK_EDITOR leave to the game (Flow message 119)", "FE pop screen (to the
  world)", a later Start opens the crossbar from the game; free cam Start -> "leave to the pause menu (state 56)", "FE pop screen";
  Back -> "FE push ObjectQuickMenu (overlay)", B -> "FE pop overlay", then X / B reach the editor (key 5 -> mode 2, key 3 -> mode
  1); quick menu options submenu: Start nothing, B, B -> "FE pop overlay"; catalogue and manipulate: Start reaches the editor and
  does nothing; holding an item, Back then Start twice: nothing; the progression-locked item (`--park-test-unmounted-dlc-rows`,
  da_DannyWayBrandedDLCBillBoard at 1/0/6): "FE push ParkPopup (overlay)", Start twice and B nothing (0xC0 is not cancellable);
  NO -> "FE pop overlay", B -> SetState 28: the editor is alive, no crossbar, no movie reopen. State 55 (University): Back = the
  Reset All popup as an overlay, Start nothing, NO -> "FE pop overlay" then its movie reopen, X / Start (ignored) / B / B reach
  the spawner, Start in free cam -> "leave to the pause menu (state 56)" (build-main: Start on the popup = "FE pop all", the
  spawner dead, the next Start opened the crossbar). ctest 185 / 185. Not run: the group-full and object-limit popups (the same
  `show_park_popup` route) and the store flow's chained popups.

### 11.3 Start in a challenge (R; ported 2026-12-27)
`825C8D38`, after the mode handler and still inside `if (E+708)`: `if (challenge active && key == 0) 825C91F8(E)`.
`825C91F8`: `G.SetMode(0)`; `OpenPopup`: description "#" (none), options `ID_START_HUB_RESTART_CHALLENGE`,
`ID_START_HUB_QUIT_CHALLENGE`, cancellable, callback `825C9350`; then message `0x04AE9407` (cMsgSpawnPlayerAtPosition) with the
matrix `E+560..623`. `825C9350(option)`: 0 -> popup `ID_COMMON_WARNING_TITLE` / `ID_OPTIONS_MENU_RETRY_CHALLENGE`, NO / YES, callback
`825C9498`; 1 -> `825C9000`: popup `ID_COMMON_WARNING_TITLE` / (`ChallengeType == 0` ? `ID_SKATEPARK_QUIT_TUTORIAL` :
`ID_CHALLENGE_FILM_SKPK_UNIV_01_QUIT`), NO / YES, callback `825C9118`; else (cancelled): message `0x9A249E13` and the GodHand's
mode back. NO on either second question: the same message and the mode back. `825C9498` YES: `825CB440(E, 0, 0, 1)` (the editor closes),
then `RestartMainChallenge(0)`. `825C9118` YES: cMsgAbandonChallenge `0x85DA01E5`, then `825CB440(E, 0, 0, 1)`. The box's movie shows no title.
It is the only way out of the editor in most steps of a park lesson, where the filter blocks B.
Port: `ParkEditModel::challenge_question` (every mode, before the filter), the boxes and the answers in main.cpp's editor block; the row runs once
the editor's movie has closed. Not ported: the skater standing at `E+560` behind the box. Until 2026-12-27 the key did nothing in a challenge.

## 12. The catalogue's look against a retail screenshot (2026-11-13)
Reference: the user's screenshot of the retail game (the recomp, New Object > Terrain > Vert Terrain > Pad, the first item) beside
the port's (New Object > Terrain > Street Terrain > Ramp). Four differences were seen; the port was then put on the SAME screen as
the retail shot (hidden run, StartPark: X, down x 2, A = Vert Terrain > Pad; `--menu-screen ObjectDropper --menu-trace` prints the
movie's live instance tree at exit).
* **Background (R, fixed).** Retail: the world behind the menu is nearly black. `825D8E68` (the FE blur ramp, dump
  `pe-states8/run3/825D8E68-r.txt`): tint -= 15 per update down to 30 / 30 / 30 while Presentation+0x7FFC (render mailbox +300 =
  GodHand+6048, the catalogue's UI mode) is set, else to 90 / 85 / 81. `assets::FeBlur` had the `dark` floor but
  `park_editor::fe_blur_tick` never set it: the port tinted to 0.35 instead of 0.118. Now `ramp.dark = request` (states 53 / 55).
* **Color swatch (R, fixed).** Retail: a swatch of the piece's colour left of the Style swatch (`mAppearance.mSwatch`, a
  swatch_renderer.apt SwatchRenderComponent named by its image index). `RetailScreen::invoke` swallowed
  `Game.SwatchRenderer_SetColour`; only Create-A-Skater bound a texture. TU3 `825A6038` (dump `pe-ops/run14/825A6038-r.txt`):
  index = toInteger(param 0); `GetParamType(1)` 0 (integer) -> each lane toInteger x 0.003921569; 1 (float) -> toFloat; else 0.
  The park movie passes `SkatePark.GetColour`'s 0..255 integers, Create-A-Skater 0..1 floats. Port: `RetailScreen::solid_texture`
  (the host's swatch pool, shared with Create-A-Skater; `RetailScreen::invoke` binds the texture) and typed numbers for the type
  rule: `AptValue::integer`, set by `AptValue::of(int)` and, in `apt_script.cpp`, by push byte / short / long (181..183), ToInteger
  and `int()`, kept by ToNumber / Increment / Decrement and by + - * % of two integers (the movie's script converts the values on
  the way to the swatch: with plain copies alone they arrived untyped and a grey 166 / 172 / 176 showed white). I: that model
  of Apt's AptInteger / AptFloat arithmetic (not read in TU3); nothing else in the port reads the flag. Checked: the default
  item's swatch is white ("swatch 0 integers 255 255 255"), a piece recoloured from the quick menu shows its grey ("... 166 172
  176"). Create-A-Skater's own handler (floats 0..1) is unchanged; its swatches were not re-checked on screen.
* **Scroll bar (no bug).** The movie hides `mFraming.mScrollbar` when the list fits (Street Terrain: 12 rows) and shows it when
  it does not (Vert Terrain, Premade Terrain): the port draws it there, as the retail shot does.
* **Size line "Width / Height / Depth" (R, fixed: retail never draws it; the user confirmed "No, never").** The movie
  (objectdropper.apt, disassembled: `SetState` at 0x00a5d6): `if (state == _global.FEObjectDropperScreenMode_RefreshInfo) {
  mObjectDropper.mScaleText.scaleText.text = SkatePark.GetCurrentItemSizeInfo(); mObjectDropper.mScaleText._visible = true; }`;
  `RefreshItemInfo` hides the clip again. TU3 sends RefreshInfo once the preview exists (825C84A8 mode 2: `if (G+6014) {
  825D15C8(E+80); if (E+700 && !E+188) { SetState(27); E+700 = 0; } }`), so the clip does become visible. But `825B64E0` returns
  `CreateString(FormatString(out, hash("ID_SKATEPARK_ITEM_SIZE"), x, y, z))` with NO leading '#', and the text field renderer
  `82CA14D0` (dump `pe-save/run16/82CA14D0-r.txt`) draws a string that starts with '#' as the literal after it and ANY other
  string as the localizer id it hashes to (33 h + c from -1 -> `GetPackedString` `8290C1C0`, dump `pe-label14/run9`): an unknown id
  gives `LocalizerManager::mDefaultStringFormat.mString` = " ". "Width:18.0 ft ..." is no id, so retail shows a blank. The port
  returned "#" + the text, so the line appeared after every list move. Port now: the native returns TU3's unmarked text and
  the editor's two screens draw their text fields by TU3's rule (`AptHost::strict_field_text`, `AptInstance::set_field_text`),
  which blanks it. The rule, where else it applies (authored text in every movie) and why the other screens' script-set
  text still follows the earlier rule: `research/FE_TEXT_FIELD_RULE.md`.
* **"Smeared" sub-category header (no UI bug).** The header text and its underline are drawn crisp; the smear was the start
  marker's blue ribbon in the blurred world behind the list, three times too bright before the tint fix.

## 13. Frame rate: the editor runs on a 60 Hz clock (2026-11-13)

User: "im pretty sure this a bug on rpcs3 too cause unlocked framerate effects the spinning and moving camera in parks can we
decouple that in ours".

* **TU3 (R).** The GodHand's Update `0x8288BAF0` runs once per game frame with a fixed dt of 1/60 and every speed in it is per
  tick: the catalogue preview's spin (`0x828877A0`: +0.01 rad per tick), the cursor / camera / rotation rates of the
  `objectdropper` tuning, the camera's easing. State 53's OnUpdate `825C84A8` counts ticks too (the hold-Y delete repeat `E+692`
  / `E+696`: 60 ticks, halving). On the console a frame is 1/60 s, so the speeds are right; with the frame rate unlocked on an
  emulator the same code runs more often and the editor speeds up (the user's observation on RPCS3; I: the PS3 build has the
  same per-frame update).
* **The port before (HOST bug).** `tools/deck_viewer/main.cpp`'s state-53 block called `park_editor::hand->tick` once per DRAWN
  frame, and the playtest runs uncapped by default, so the editor ran at (frame rate / 60) speed. State 55 (the open-world
  dropper, `world_spawner_host.hpp` `tick`) already used a 60 Hz clock.
* **The port now (HOST).** The state-53 block keeps a 60 Hz clock (`editor_clock`, at most 4 ticks per frame, a longer frame's
  backlog is dropped): the GodHand tick, the hold-Y repeat and the challenge objective step run once per tick; the `.repeat`
  pulses of the frames between two ticks are kept for the next tick (`editor_pulses`). Already by the clock before: the stick
  repeats (`park_editor::read_input`), `a_held_ms`, `lockout_ms`, the FE blur ramp.
  What a frame draws is the state between the last two ticks by the clock's fraction (`EditorShown`: the camera's eye and
  view axis, the held / previewed items' rows by handle; the gizmo moves with the drawn item), the way the skater's poses and
  the follow camera are drawn between two physics ticks. Cuts instead of a blend: whatever the FE changed outside a tick (a
  pick, a new preview, a mode change), a jump of more than 3 m, an axis turned by more than about 25 degrees in one tick.
  A scripted run (`--menu-input`) and a `--screenshot` run still tick once per frame and draw the tick itself, so their
  evidence stays frame-exact. `--park-edit-realtime` (HOST test switch) makes a scripted run use the clock and prints
  `PARK_EDIT_RATE` once a second; `--park-edit-timing`'s `PARK_EDIT_FRAME` line now ends with the drawn eye and the frame's
  tick count.
* **Measured** (hidden muted runs in StartPark, `SKATE3_HIDDEN_UNCAPPED=1` because hidden runs are otherwise held to 30 fps,
  `--max-frame-rate`; scripts in the session notes: `park-editor-ui-ratetest.ps1`, `-smoothtest.ps1`):

  | frame rate | build-main (one tick per frame) | new build |
  | --- | --- | --- |
  | 30 fps | spin 0.300 rad/s, eye 9.0 m/s | 60.0 ticks/s, spin 0.600 rad/s, turn 2.54 rad/s, eye 18.0 m/s |
  | 60 fps | (the retail rate) | 60.0 ticks/s, spin 0.600 rad/s, turn 2.55 rad/s, eye 18.1 m/s |
  | 144 fps | spin 1.440 rad/s, eye 43.2 m/s | 60.0 ticks/s, spin 0.600 rad/s, turn 2.56 rad/s, eye 18.0 m/s |
  | 240 fps | | 60.0 ticks/s, spin 0.600 rad/s, turn 2.56 rad/s, eye 18.0 m/s |

  spin = the previewed item (X, A in the catalogue; TU3 0.01 rad x 60 = 0.6 rad/s); turn = free cam, right stick over (the
  camera turns in place); eye = free cam, left stick forward. Between ticks: at 240 fps the hand's own eye stands still on
  75 % of the drawn frames and the drawn eye on none (even speed 18.2 m/s, 9 % spread); at 144 fps 58 % and none (5 %).
* **Checked on the same build.** The 8 scripted menu runs of 11.2 give the same events as before, and the same again with
  `--park-edit-realtime` (the editor on the clock, two ticks per 30 fps frame: pick, place, the quick menu, the popups, state
  55); the four state-53 screenshots of the text audit (catalogue, quick menu, popup, manipulate) are pixel-identical to the
  build before the change; ctest 185 / 185.

## 14. Quick menu: Color grid, Cursor Speed subtitle, Style / Branding lists (2026-11-13)

Three things the user found on the test build (screenshots): the Color grid drew empty slots ("there is no actual colors
being rendered"), the Options list showed "TBD SUBTITLE" under Cursor Speed, and in the Style list "it shows the different
style but doesnt change the selection visually".

### 14.1 Color grid (HOST wiring)
The grid is `mColorGrid` of objectquickmenu.apt: one `swatch_renderer` per palette colour, each asking
`Game.SwatchRenderer_SetColour(index, r, g, b)` with `Game.ColourPicker_GetColours`' 0..255 integers (the integer path of
`825A6038`, section 12). `PauseMenuHost` gave `RetailScreen::solid_texture` only to Create-A-Skater and the editor's movie,
not to the quick menu's, so nothing was bound. Now the quick menu has it too, and the shared swatch pool is 96 slots instead
of 24 (the grid shows up to 64 colours at once; a slot must not be refilled while its colour is still on screen).

### 14.2 "TBD SUBTITLE": names are compared without case (R)
`controls/highlight_slider`'s constructor writes the literals `#TBD TITLE` / `#TBD SUBTITLE` into its two fields and defines
`SetSubtitle`; objectquickmenu's init clears the Cursor Speed slider's subtitle with `mCursorSpeed.SetSubTitle("#")`
(capital T). That call only reaches the method if names are compared without case, and in TU3's Apt they are:

* `AptNativeHash::Lookup` `82E81968` hashes the key with `EAStringC::CalculateHashValue` `82E63868`, which folds 'A'..'Z' to
  lower case first (`i = 403 * (c ^ i)`, start -25147, a zero result becomes 17767), and finds the slot with
  `AptNativeHash::HashFindKey` `82E82070`, which compares with `EAStringC::EqualNoCaseHash`;
* `AptNativeHash::Set` `82E81710` compares with `EAStringC::EqualNoCase`;
* `AptValue::findChild` `82E61D88` and `AptActionInterpreter::getVariable` `82E69E18` go through the same `Lookup`.

So every member, method, variable and child-clip name is case-insensitive (dumps:
`research/private/tu3/symbols/pe-ui-apt/run1`). The port's interpreter compared exactly (only `AptInstance::child` already
matched clip names without case, from an earlier retail observation). Port now: `AptObject::props` is ordered by
`AptNameLess` (`assets/include/skate3/assets/apt_script.hpp`), so every lookup, assignment and call resolves without case;
the first spelling stored is the one an enumeration returns. Not changed: the built-in property names (`_x`, `text`, ...) and
the host natives' names are still matched exactly (TU3's built-in table `ObjectIndex::in_word_set` is not read).

### 14.3 Style and Branding lists: the movie's menu_picker moves the highlight (R)
`ActivateStyleMenu` / `ActivateBrandingMenu` set `mbAllowMenuPickerInput = true`, fill `mcContainer.mMenu` (a
`controls/menu_picker`) and call `SetValue(SkatePark.GetCurrentVisualTypeIndex())` / `SetValue(GetCurrentBrand())`; the
movie's `UpdateInput(keycode, controller)` hands the key to `mMenu.UpdateInput` while that flag is set. The picker moves its
own highlight and reports through `Game.OnMenuGetItemEnabled / OnMenuHilight / OnMenuSelect(menuID, row[, text])`.

State 54's vtable `82301C58`: slot 10 ReceiveInput `825CFEE8`, slot 16 OnMenuSelect `825D0120`, slot 17 OnMenuHilight
`825D0288`, slot 18 OnMenuGetItemEnabled `825D01C8`.

* `825CFEE8`: Branding (`Q+112 == 3`) handles only A (2) and B (3), Style (`Q+112 == 4`) only B (3) and X (5); it returns 0
  for every other key, so the key goes on to the movie.
* `825D0288` (raw disassembly, IDA has no function there): `Q+112 == 3`: `Q+148 = row; *(P1+2780) = row; 82515708()`;
  `Q+112 == 4`: `Q+136 = row; 825D0B20(Q)`. A highlighted row is applied at once.
* `825D0120`: `Q+112 == 4` and `825D0BA8()` (style change allowed): sound `EA167A71`, `Q+136 = row`, `825D0B20`, `Q+112 = 0`,
  SetState(9), `825CE5E0`.
* `825D01C8`: 1 unless `Q+112 == 3` and `2 <= row < 7` (the online brands, which then need `8245A2D0()`).

The port handled Up / Down / A natively (it stepped `Q+136` itself and applied) and never passed a key to the movie, so the
picker's highlight stayed on the first row while the style changed. Port now (`ObjectQuickMenuScreen`, `pause_submenus.cpp`):
in those two lists only the state's own keys are handled and every other key goes to the movie (`update_input`); the natives
`Game.OnMenuHilight` (`menu_hilight`), `Game.OnMenuSelect` (`menu_select`) and `Game.OnMenuGetItemEnabled` do what the three
TU3 handlers do (`apply_style` = `825D0B20`). The highlight also previews in the catalogue's case now, as `825D0B20` does
(`825CCA18`), and B restores it there too.
HOST guard (`picker_armed_`): `menu_picker.Update()` reports its current row every time it runs, also while the list is
being filled, before the movie's `SetValue(current)`; the reports count only after the player's first key in the list, so
opening the list never restyles the piece. Whether TU3's handler sees that first report is not read (P).

## 15. Cut-out items against the darkened background (2026-11-13)

User (the catalogue, Other > Foliage > "DLC Tropical Palm Bush"): "transparent items dont take the darkened background so
look weird": light grey shapes of the leaf cards behind the leaves.

* The previewed item is drawn with technique `0x1202B885` (`foreground` + stencil 128) and the masked FE blur
  (`blur_hBlurMaskedPS`, section 12) leaves stencil-128 pixels sharp and untinted. The port keeps that stencil as a colour mark
  (`renderer/shaders/park_mask.frag`, two mark passes in `vk_renderer.cpp`, read by `blur_masked.frag` and the edge pass).
* HOST bug: `park_mask.frag` marked every fragment of the item's triangles. `map.frag` discards the texels the material's
  alpha test rejects (`materials[].z == 1`, alpha below the cutoff in `.w`), so through a leaf card's cut-out the world was
  visible but still marked: not blurred and not darkened.
* TU3 (I): the stencil is written by the item's own passes, so a texel the alpha test kills writes no stencil; the blur and
  the dark tint apply behind the cut-outs, and the edge pass (states 2 / 5) follows the leaves.
* Port now: `park_mask.frag` samples the material's albedo alpha and discards with the same test before writing the mark
  (the albedo's alpha stands for the native program's output alpha).
* Checked (hidden muted runs, screenshots before / after): the palm bush's grey cards are gone and its leaves sit on the dark
  background; a solid hedge and a palm tree look right; the four state-53 screenshots of the text audit are pixel-identical to
  the build before the change; ctest 185 / 185.
