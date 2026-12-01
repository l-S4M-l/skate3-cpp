# Cheat codes (Options > Extras > Enter Cheat Code)

Skate 3 Xbox 360 TU3. Labels: **R** = RECOVERED (read in the TU3 code or data), **I** = INFERRED, **P** = PROVISIONAL / HOST.
IDA copy `research/private/tu3/symbols/sk83_tu3-cheats.i64`; dumps `symbols/cheats*/` (scripts `cheats_dump.py`, `cheats_xref.py`,
`cheats_vtscan.py`, `cheats_immscan.py`, `cheats_patscan.py`); the zombie-mode reading `side-session-notes/.../cheat-codes-zombie.md`.
Port code: `assets/include/skate3/assets/cheat_codes.hpp` (+ `.cpp`, test `assets/tests/cheat_codes_tests.cpp`), `assets/src/pause_submenus.cpp`
(ExtrasScreen), `tools/deck_viewer/main.cpp` (handler, pose pass, gates), `tools/deck_viewer/living_world_system.hpp` (zombie mode),
`viewer/src/debug_viewer.cpp` (hoverboard draw), `viewer/examples/world_spawner_host.hpp` (streetsweeper), `viewer/examples/pause_menu_host.hpp`
(Spawn Skater row).

## 1. Entry and matching (R)

| Step | TU3 | What it does |
|---|---|---|
| Option 0 "Enter Cheat Code" | FrontEndState_Extras OnMenuSelect 0x826557D0 / 0x826558E8 | `FrontEndState_Keyboard::SetData` 0x826397D8, then `PushState(46)`: the console's keyboard over Extras (section 1a) |
| Accept | `KeyboardAcceptCallback` 0x82655F98 | copies at most 32 bytes of the typed text into the Extras state (+92, +124 = 0) and posts FE event 0x416E18F6 |
| Message | 0x82655288 (registered in StateManagerFrontEnd::Initialize 0x825E8C40) | calls the compare |
| Compare | 0x82656080 | scans the 8-record table at 0x83025F00 with `rw::core::stdc::StringCompare` 0x82AE89B0 |
| Effect | 0x82656198 | switch on the record's id (section 3), then the popup and the save |

StringCompare 0x82AE89B0 is a plain byte loop (`*a == *b` until NUL): **case-sensitive, exact, no trimming**. "MCFLY", "McFly", "mcfly "
are invalid. The port used to lowercase the typed code; it now keeps it as typed (Shift gives capitals on the PC keyboard).

No match: record 0 (id -1) -> popup title `ID_VALIDATE_CODE_TITLE` ("Validating code"), text `ID_UNLOCK_CODE_FAILED` ("Verification
failed. Key is invalid. Please check that the code was entered correctly."), one option `ID_COMMON_CONTINUE`. Nothing else happens.

### 1a. The entry: TU3's keyboard state and the port's popup (2026-11-12, branch `cheat-entry-popup`)

IDA copy `sk83_tu3-cheatentry.i64`, dumps `symbols/cheatentry/run1..2`; earlier dumps `symbols/cheats2/826558E8-*`,
`symbols/pe-save/run4/826397D8-r.txt` / `82639CD8-r.txt` / `82639E30-r.txt`, `symbols/pe-fe/run13/82639B00-r.txt`,
`symbols/casdlc/82639590-r.txt`. Strings and tables read from `private/menu/tu3-mapped.bin`.

**TU3 (R).** OnMenuSelect 0x826558E8, option 0, register by register (0x82655B18..0x82655BB0):

| SetData argument | value | meaning |
|---|---|---|
| r3 | `StateManagerFrontEnd` states[46] (+0xB8) | the keyboard state |
| r4 title | `Localizer(hash33(GetOptionTitle(0)))`; GetOptionTitle 0x82655708 = `off_83025EE0[index]` (the videos list aside), entry 0 = **`ID_EXTRA_CHEAT_CODE`** ("Enter Cheat Code") | the keyboard's title is the row's own text |
| r5 text | 0x820627D7 = `""` | no default text |
| r6 -> +0x64C | 1 | results go to the callbacks (0: flow messages 124 accept / 125 cancel, as Save Park) |
| r7 -> +0x650 | `KeyboardAcceptCallback` 0x82655F98 | accept |
| r8 -> +0x654 | 0 | no cancel callback |
| r9 -> +0x640 | 0 | keyboard mask 0 (`XboxKeyboard::Open` 0x82639CD8: `XShowKeyboardUI` flags 1) |
| r10 -> +0x644 | 0x200 | result length (`cchResultText` 0x201) |
| stack byte -> +0x64D | 1 | an empty text is accepted (0: an empty text shows the keyboard again, +0x64E = 1) |

`XboxKeyboard::Open` passes the title, the default text and an **empty description** (`mDescriptionText[0] = 0`) to
`XShowKeyboardUI`. So the cheat row shows the console keyboard titled "Enter Cheat Code", empty, with no description.

On accept (`XboxKeyboard::OnUpdate` 0x82639E30 -> 0x82639C40 -> 0x82639890): the text is checked by 0x82639590, which for masks 0
and 1 requires every character to be in the localized string **`ALL_VALID_ALPHANUMERIC_CHARACTERS`** (English:
`a-z A-Z 0-9 ' , . ? ! @ # $ * ( ) " / _ - space`). A miss (or a failed UCS-2 conversion) opens popup template 0x107
(`0x83028050 + 0x107 * 0x38`: title `ID_COMMON_WARNING_TITLE`, text `ID_VIRTUALKEYBOARD_ALPHA_NUMERIC_STRING_ERROR` "You have
entered invalid characters, please enter only alpha numeric characters.", option `ID_COMMON_OK`), whose callback 0x82639CB0 sets
+0x64E = 1: the keyboard opens again (state update 0x82639710). A valid text goes to the accept callback, then the keyboard state
pops itself (+0x658 / +0x65C both 73: `PopState(46)`), Extras is the top state again and handles the event (the compare, the
effect, the result popup). Cancel (B / the keyboard's own cancel, 0x82639C80 -> 0x82639B00): `PopState(46)`, and with +0x64C = 1
and no cancel callback nothing else: back on Extras, nothing changed.

**Port.** The console keyboard is not reproduced (HOST); its stand-in is `assets::TextEntryPopup` on the retail
`popup/sk8popup` movie (the class of Save Park's name entry), owned by `PauseMenuHost` (`cheat_entry_`, `code_entry()`) and
opened, updated and drawn over the Extras screen by `ExtrasScreen` itself (`code_popup`, as `CreateSkaterScreen::popup_screen`
does for Edit Skater's confirmation).

| Part | Port | Label |
|---|---|---|
| Title | `ID_EXTRA_CHEAT_CODE`, localized by the retail table | R |
| Default text | empty | R |
| Description | none | R |
| One line "`<title>: <text>`" with the caret as `|` (a selection between `[` and `]`), button row A `ID_COMMON_CONTINUE` / B cancel (the movie's own `IsPopupCancelable`) | `TextEntryPopup` as Save Park uses it; the editing is `assets::TextEdit` | HOST (stands in for the system keyboard, which does its own editing) |
| Characters | only those in `ALL_VALID_ALPHANUMERIC_CHARACTERS` (read from the localization at run time) are typed; others are dropped per key | set R; per-key check HOST (TU3 checks after accept and shows popup 0x107, which the port therefore never needs) |
| Length | 32 characters (`cheats::kMaxCodeLength`) | HOST: TU3's keyboard takes 0x200 and the callback keeps the first 32; a longer text equals no code either way |
| Empty text | accepted, runs the compare (the failed popup) | R |
| A | closes the popup; once its outro has finished the text goes to `on_code` (the compare 0x82656080, the effect handler, the result popup) | order R (the event is handled after the keyboard state popped); the outro wait HOST |
| B / Esc | closes the popup, Extras as it was | R |
| Start (pause stack popped) while the popup is up | the popup closes with the screen, nothing entered | HOST |

PC keyboard while the popup is up (HOST; user, 2026-11-12, after playing the first popup build: "holding keys doesnt do anything
it just types it once / copy and paste doesnt work / selecting all doesnt work / home/end button"). The popup edits through
`assets::TextEdit` (text_edit.hpp: caret, selection, clipboard) and takes the window's key queue (`Win32Window::consume_text_keys`:
WM_CHAR characters and WM_KEYDOWN editing keys in the order typed, repeats included), fed by one block in
`tools/deck_viewer/main.cpp` for every text entry (`PauseMenuHost::typing()`):

- characters as the keyboard layout types them, so every character of the valid set can be typed; a held key repeats at the
  Windows rate;
- Backspace / Delete; Left / Right / Home / End move the caret, with Shift they select; Ctrl+A selects all;
- Ctrl+C (Ctrl+Insert) copies and Ctrl+X (Shift+Delete) cuts the selection to the system clipboard; Ctrl+V (Shift+Insert) pastes
  the clipboard's accepted characters, as many as fit, over the selection;
- Enter = A, Esc = B. The pad only has A and B.

`--menu-input`: `type=TEXT` types into the open popup (characters as given), `key=NAME` sends an editing key (`backspace delete
left right home end`, `shift+` before the last four, `selectall copy cut paste`), `paste=TEXT` pastes TEXT (the script's own
clipboard, never the system one), `enter_code` presses A (ignored, with a log line, while the popup's intro plays). The Extras
screen itself takes no characters. The same popup and keys serve the team / teammate names and Save Park's name: the rule that
every typed entry uses them is in AGENTS.md and PROJECT_MEMORY.md "Text entry".

Not ported: popup 0x107 (unreachable with the per-key check); characters outside ASCII.

## 2. The table 0x83025F00 (R)

Records of 5 words {code, id, title, text when enabled, text when disabled}; 0x82656080 stops at 0xA0 bytes (8 records).

| # | code | id | title | enabled text | disabled text |
|---|---|---|---|---|---|
| 0 | (null) | -1 | ID_INVALID_CODE_TITLE | ID_INVALID_CODE_DESC | same |
| 1 | (null) | 0 | ID_VALID_CODE_TITLE | ID_VALID_CODE_DESC ("Unlocked extra gestures and clothing in Create a Skater") | same |
| 2 | `streetsweeper` | 4 | ID_VALID_CODE_TITLE | ID_VALID_CODE_CHEAT_STREETSWEEPER ("All object locations have been reset") | same |
| 3 | `zombie` | 5 | ID_VALID_CODE_TITLE | ID_VALID_CODE_CHEAT_ZOMBIEMODE ("Zombie Mode Enabled") | ..._ZOMBIEMODE_DISABLED ("Zombie Mode Disabled") |
| 4 | `miniskaters` | 6 | ID_VALID_CODE_TITLE | ID_VALID_CODE_CHEAT_MINISKATERS ("Mini Skater Mode Enabled") | ..._DISABLED ("Mini Skater Mode Disabled") |
| 5 | `mcfly` | 7 | ID_VALID_CODE_TITLE | ID_VALID_CODE_CHEAT_HOVERBOARDS ("Hoverboard Mode Enabled") | ..._DISABLED ("Hoverboard Mode Disabled") |
| 6 | `deadspacetoo` | 8 | ID_VALID_CODE_TITLE | ID_VALID_CODE_CHEAT_DEADSPACETOO ("Isaac Clarke Unlocked") | same |
| 7 | `dontbesomayo` | 9 | ID_VALID_CODE_TITLE | the literal `#Shouldn't see this!` (0x821F9600) | same |

English texts: the retail localization (`private/hud-data/localization.json`, the menus' english-global.bin). Record 7 really carries
the literal: TU3 shows **"Shouldn't see this!"** under "Valid Code" for dontbesomayo (there is no Miracle Whip text id; the old port
table's "Miracle Whip items unlocked" was invented). Ids 1..3 are not in the table: they belong to the promo-code options (Emerica /
etnies / pre-sell, validated online, Flow 134..136), which reach 0x82656198 another way (not traced). `ID_VALID_CODE_CHEAT_STEREOSCOPY`
("3D Mode"), `ID_VALID_CODE_CHEAT_SKATEPARK_COLLISION` and `ID_PAUSEMENU_DISABLECHEAT` exist in the localization but nothing in the TU3
image references them (no code accepts them in TU3).

## 3. Effects (0x82656198, R unless marked)

| id | effect in TU3 | gate |
|---|---|---|
| 0 | `UnlockablesBackEndCore::Unlock(6, FNV-1("cac_throwback_pack_inventory"))` + Unlock(4, ...) of gesture_spock, gesture_peace, gesture_shaka, gesture_airguitar, gesture_raisetheroof | none (no text code) |
| 1 / 2 | Unlock(1, dword_8309A7B8) / Unlock(0, dword_8309A7F4) (promo payloads) | promo path |
| 3 | `byte_83083C37 = 1` (read by the render loop 0x827FF1D0: flips byte_83083C35) | promo path |
| 4 streetsweeper | `dword_8306709C` (the "DYNAMICOBJECTS" back-end module, ctor in 0x824FBAB8) vt+0x14 = `DynamicObjectsBackEnd::ResetAllDynamicObjects` 0x82510850 | none |
| 5 zombie | LW manager (`Simulation+0xD4`, vtable 0x8230C520) vt+0xA4 = toggle 0x8269B548 = `SetZombieMode(!flag)` (vt+0xA0, 0x826C1490) on the flag at +0x21640; popup text = the new state | free skate |
| 6 miniskaters | `byte_830B98A0 = !byte_830B98A0` (cntlzw) ; popup text = the new state | free skate |
| 7 mcfly | `byte_830B98A1 = !byte_830B98A1` | free skate |
| 8 deadspacetoo | Unlock(1 = characters, FNV-1("z_legend")) | none |
| 9 dontbesomayo | Unlock(7 = skatepark set, FNV-1("skatepark_unlock_miraclewhip_dlc")) + Unlock(5 = clothing, FNV-1("cac_dlc_unlock_clothing_miraclewhip")) | none |

Free skate = `sGameInfo.gameMode` 0 (GM_NoProfileFreeSkate), 3 (GM_ProfileFreeSkate) or 4 (GM_OnlineFreeSkate). Otherwise ids 5..7 show
title `ID_INVALID_CODE_TITLE`, text `ID_INVALID_CODE_CHEAT_ZOMBIEMODE` (id 5) or `ID_INVALID_CODE_CHEAT_MUST_BE_IN_FREESKATE` (6, 7)
(both "This cheat can only be entered when in Freeplay Mode."), option `ID_COMMON_OK`, and return (no change, no save).

After the effect (every valid id): Plasma telemetry `sub_82742630('CHET', 'ENBL' or 'DSBL', code)` (online stats only), `FrontEndManager
+0x1A0 = 1` (a generic FE flag: CaC, Keyboard, Options OnLeave and others store it too; not a cheat marker), the popup (title, text by the
state, option `ID_COMMON_OK`), then `Extras+52 = 1`, `+84 = 1` and a SaveLoadManager save request when a saved profile is in use
(0x82656658..0x826566DC). So the unlocks persist in the profile; the toggles are session globals (byte_830B98A0 / A1 have no other
writer; the zombie flag lives on the LW manager) and are **not saved**.

**What cheats disable:** nothing found. byte_830B98A0 / A1 are read only by the pose pass below; the zombie flag only through
IsZombieMode (section 6). No achievement, career or save code reads any of them, and FE+0x1A0 is not cheat-specific. (`ID_PAUSEMENU_
DISABLECHEAT` is unreferenced.) **Leaving free skate switches the toggles off:** the pose pass 0x8278E270 clears both bytes whenever
the game mode is not free skate, and the LW manager update 0x826BDB50 clears the zombie flag when IsZombieMode is false.

## 4. Mini skaters and hoverboards: the SkaterPresentation pose pass 0x8278E270 (R)

Called from 0x8278ABE0 (SkaterPresentation pose job, per skater: the player, AI skaters, other players) on the local pose buffer, each
bone 48 bytes = {scale, rotation quaternion, translation} (0x8278D100 resets a bone to scale (1,1,1,1), rotation (0,0,0,1),
translation (0,0,0,1)). Bone indices: 0x8278DEA0 (`Andale::HierarchyData::GetBone` by name, once); the pass runs only when all 24
names resolved (byte_83034FB4): hips, Spine, Neck1, Right/LeftArm, Right/LeftForeArm, Right/LeftHand, Right/LeftUpLeg, Right/LeftFoot,
Right/LeftToeBase, LeftNose, RightNose, the four wheels and Truck_Front / Truck_Back.

- Free-skate gate first (clears both bytes outside free skate).
- **mcfly**: scale of Truck_Front and Truck_Back := (0, 0, 0, 1) (the two-pass loop over dword_83034FAC / dword_83034FB0 in 0x8278E270). With hierarchical scale the
  wheels below them vanish too (I: the wheel bones are their children); the deck stays; nothing else reads byte_830B98A1 (no physics
  change).
- **miniskaters**: scale x factor: hips 0.75 (0x8232F850), Neck1 3.0 (F840), Spine 0.6667 (F830), Right/LeftUpLeg 0.6667, Right/LeftToeBase
  2.0 (F820), Right/LeftFoot 2.0, Right/LeftArm and ForeArm 1.2 (F810), Right/LeftHand 2.0, LeftNose / RightNose 1.5 (F800); the hips'
  translation x (s, s, s, 1) with s = 0.55 (0x82181614) + 0.45 (0x8208E95C) x min(t x 1/15 (0x822F926C), 1 (0x8231A844)), t = the u16 at
  presentation record +0xC0 = `GetTimeInState` while `IsWipingOut` (SkaterPresentation::WriteData 0x827897B0), else 0. A standing mini
  skater has its pelvis at 0.55 of the height; during a wipeout the hips go back to full height over 15 ticks.
- Result: a small skater (0.75 x 0.67 body) with a 1.5x head (0.75 x 0.67 x 3), big hands and feet.

## 5. Streetsweeper (R)

`ResetAllDynamicObjects` 0x82510850 on the LW manager's `LWDynamicObjectLocatorMan`: empties the persistence queue and the persistent
locator map (82C58858 clear), `RemoveAllLocators` 0x82C4F520 (DestroyLocator per locator), `RecreateStreamedLocators` 0x82C4F978
(82C4F1A0(chunk, 0, 1, 1, 0) for every loaded locator chunk). Every moved, knocked or deleted world object (benches, bins, ... with a
locator) is back where the map placed it and has no persistence record; the cheat's profile save writes the emptied DYNAMICOBJECTS table
(DynamicObjectsBackEnd::SaveData 0x82510698). The spawner's catalogue / cloned DMOs carry the null locator id (DmoSimManager's set, never
locators): I, untouched.

## 6. Zombie mode (R unless marked; full list in the notes file)

IsZombieMode = LW vt+0x9C 0x826C1438 = free skate && flag. SetZombieMode(false) 0x826C1490: every pedestrian's behaviour reset (vt+92,
vt+80); counting down from the pedestrian count, those iterated while more than 15 remain get the 0.5 s removal (+5984 = 1, +5988 = 0.5,
+3112 = 1, +3116 = 0.5, +3277 |= 8). The IsZombieMode readers (28 sites; 18 real):

- Pedestrian graph: the `IsZombieMode` StateGraph condition (0x826AD7B0 = an input-manager predicate && IsZombieMode; 13 uses in
  `HCDelegate_Pedestrian::EvaluateExpression`) selects the **ZombieFollow** behaviour (vtable 0x8230A0F0). OnEnter 0x826A91A8: flag
  +5936 |= 0x80, target = the local skater. Update 0x826A9250: farther than 8 m -> target = the skater; within 8 m, when the navigator
  reports the target done -> a random point 1..8 m around the skater (`Sk8::LW::GetRandomPos`); `SetTarget(target, 1)`; within 15 m:
  navigator speed 3.0 and the `ZombieChannel` layer (blend 0.2 / 0.2, weight 1; livingworld_entity_animation/zombie ZombieChannel =
  `ZOMBIE_WNDR_CHN_N_0_CYC`); beyond 15 m: speed 8.0 and the channel state 5 with 0.2 s, which `Pedestrian::AnimUpdate` 0x82E3A5A0
  turns into `EndAllChannelsPrematurely(0.2)`: the arm layer plays within 15 m only (a running zombie swings its arms). No attack
  code in it; the attack is the next bullet.
- **The attack** (2026-11-12b, notes `lw2-zombie-behaviour.md` / `lw2-zombie-takedown.md`): `LWPedestrianMan::UpdateMoodables`
  0x82E24B60 posts the mood event `zombiemode` (type 19) for the skater; every pedestrian's reaction table answers with
  `skaterzombiechase` = angrychase; the chase graph's IsZombieMode hooks: no 1.25 s hold, chaser state InterceptChasee, no
  exhaustion, no taunt. Heard within 5 m (`CanDetect` 0x82E26F38). The chase ends in `AttemptTakeDownTargetable` (0x826A49D8 /
  0x826A4BE8 / 0x826A4E50): a record of `livingworld_entity_takedown / zombie` (push / check / clothesline), success on a contact
  during the attack animation, then Actor `sub_82592390`: the skater gets the Wipeout attribute and a 0.01 push away from the
  pedestrian (`physics_wipeout LivingWorldPushForce`, part SPINE2, `PhysState_WipeoutGround::Enter` 0x82D3B7CC). 5.5 s mood
  suppression afterwards. A pedestrian constructed in zombie mode uses the `zombie` chase / takedown rows (escape 8 m).
- Census: SpawnPedestrian 0x826B8038 ceiling 30; GetCensusTargetInfo 0x826B8B88 keeps topping up (no count early-out);
  GetPointCensusInfo 0x826B8A28 does not scale by the slider; 0x826B7010 purges on a 0 slider only when off. Two other census classes
  (0x826B7760, 0x826B7980) do not spawn, and the flagged entities are culled every pass (0x826BAAB8, 0x826BAD98): I, ambient
  vehicles / props / dynamic objects go.
- `AISkaterManager::ShouldPreventAmbientSkatersCurrently` 0x8245C4A8 returns 1 (no ambient AI skaters).
- A pedestrian knocked down by the skater, on reaching the recovery state, gets the 0.5 s removal instead of getting up
  (PedestrianColliding::UpdateRecoveringCollisionState 0x8269E170).
- No chase messages (SendChaseStateMessage::Begin 0x826A77A8 returns at once); chase music not selected (0x8249DC60); ambient sounds
  blocked unless flagged (0x824A75F0); a sound selector 2 instead of 1 (0x824ABA18); the `PedestrianCollisionPipeline` (island
  +0x55C0: pedestrian against pedestrian) is skipped (0x82763EE0 / 0x82764480) and a pedestrian-pedestrian contact gets no
  reaction (the vt+0x9C test in `OnEntityCollision` 0x82E38FB8 is IsZombieMode): zombies pass through each other; a
  teleport-style check fails (0x825D18A0).
- Post-FX 0x827F4D28: zombie mode sets the reason bit 0x2000 in +3420 and calls PostFX::SetParameters; the post-FX manager loads 20
  colour matrices at +2688..+2992 (0x827EB510), the zombie one (`post_fx/colour_matrix_zombiemode`, key 0xB77E3259E5AEA4C3) at +2832.
  **Zombie filter** (2026-11-12b, notes `lw2-zombie-filter.md`): the mask is 0x113E | 0x2000 (the Replay Editor's pass list, not the
  open world's fast uber); `VisualFX_Animation` 0x827F5450, called from SetParameters every frame, tests bit 0x2000 at 0x827F6680 and
  replaces the default grade's FxMatrix rows with ApplyFX_NEW 0x827F13D8 of that collection, near and far (multiply 2 / 1.4 / 1,
  saturation 0.5, contrast 1.3 near / 1.5 far, far add -0.4): no blend, no fade; Hall of Meat, Kill It, success and failure are
  tested before it.

## 7. Port status

| code | TU3 effect | port | status |
|---|---|---|---|
| (any other text) | "Validating code / Verification failed..." popup, Continue | same popup (sk8popup), back to Extras | done |
| `streetsweeper` | world objects back to their streamed place, records cleared, profile saved | SKATER.P DYNAMICOBJECTS records cleared + saved; restored world objects (locator != 0) moved to their record's initial stream transform, deleted ones re-added | partial: the port has no streamed world DMOs (no knockable map props), so outside restored records there is nothing to reset |
| `zombie` | ZombieFollow peds (8 / 15 m, speeds 3 / 8, ZombieChannel within 15 m), the angry chase and takedown within 5 m, census 30 unscaled, no vehicles / ambient AI, knocked-down zombies removed, no pedestrian-pedestrian collision, off: reset + keep 15, zombie colour matrix, audio changes | LW (research/LIVING_WORLD.md "Bug pass 2026-11-12" and "Second pass 2026-11-12b"): ZombieFollow with the zombie animation set and the arm layer within 15 m, the chase / takedown (the skater wipes out), the yellow grade from db.big, census ceiling 30 unscaled, vehicles culled / not spawned, ambient AI off, knock-down removal 0.5 s, no separation between zombies, off: reset + 0.5 s removal beyond 15 | partial: no audio changes, the teleport branch not ported, HOST chase speed / perception cadence; needs `--living-world` |
| `miniskaters` | pose pass on every skater (the SkaterPresentation job 0x8278ABE0 runs per skater: player, AI, other players) | the player's gameplay render pose (after the physics part override, before compose): the 17 scales + the hips ramp (wipeout ticks); the living world's AI skaters (ambient, called, the follow-the-leader host: living_world_system.hpp `pose()`, the same scales on their bank's local SQT pose, hips translation x 0.55: they never wipe out) | done except the two bones the port's rigs lack (LeftNose / RightNose, logged); the CAS / picker scenes are not free skate |
| `mcfly` | trucks (and wheels) at zero scale | the player's board: wheels and trucks (bodies 0..5) drawn at zero scale, deck and physics untouched; the AI skaters' boards: joints under Truck_Front / Truck_Back by name, else (private/retail-board/board.s3skater names none) its rigid-body joints 0..5, the player board's layout | done |
| `deadspacetoo` | Unlock(1, z_legend), saved | unlock chunk + SKATER.P write; the Spawn Skater list gets the "Isaac Clarke" row at once; his model converted 2026-11-09 (`tools/cas/convert_fingers.py --only z_legend` -> `private/npcs/pros_f/z_legend.s3skater`, 19115 vertices, 81 joints), so the row is enabled | done (the model loads and renders as the player with `--character`; not yet picked from the list in a scripted run). A playtest refresh needs the new file in its private copy |
| `dontbesomayo` | Unlock(7, skatepark_unlock_miraclewhip_dlc) + Unlock(5, cac_dlc_unlock_clothing_miraclewhip), "Shouldn't see this!" | both unlocks + SKATER.P write (the park catalogue's unlock_query and the CAS `CasSession::unlocked` read them) | done (TU3's literal popup text kept) |

Not ported (TU3 has them, the port does not): the Plasma telemetry, the promo-code ids 0..3 (no text code reaches them).
