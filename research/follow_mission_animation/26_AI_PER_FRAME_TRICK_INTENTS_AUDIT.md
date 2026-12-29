# 26 — `GeneratePerFrameTrickIntents 824696B8`: anticipation, crouch, manual, slides, per-state holds (retail audit, static)

2026-11-09, audit-first, no game run. Listing slice of `research/private/follow_mission_animation/ai_all.txt` (git-ignored); intent names from the `*Intent@Skater` globals (doc 25); constants decoded from the mapped image. Field names are by offset (`+796` impending trick, `+780` anticipation weight, `+784` anticipation angle marker, `+824` steering error, `+832` controller / trick state, `+926` pushed-this-frame, `+920` slide-start flag, `+648` node/path flag byte, `+900` counter, `+928` flag, `+844` scorable id in flight, `+904` hold parameter). RECOVERED unless marked.

## 1. Anticipation
Written EVERY update while all of: the trick is impending (`+796`, the 60-frame look-ahead of doc 24), the anticipation weight `+780 > 0` (pop types only), the controller did not push this frame (`+926 == 0`), `|+824| < 0.7853982` (45 degrees of steering error, constant at `821A9C28`) and the controller state is not 8 (manual). It writes `AnticMag = +780` (1.0) and `AnticAngle = +784`.
`+784` is only ever 0 or pi (doc 24 sec. 1: pi marks a nollie). With the action graph's windows (`onground.xml`: `Antic` needs `AnticMag > 0.9`; `OllieAnticipation` for `|AnticAngle| <= 0.52`, `NollieAnticipation` for `>= 2.62`; the pop-shuvit windows are other angle ranges) **the retail AI selects only the OLLIE or NOLLIE anticipation, for every pop type including flips and shuvits**. CE sends the family-specific anticipation (`PopShuvitAnticipation`...) 12 frames ahead, and only for `gesture_for_scorable` names. Differences: window length (retail whole impending window, up to 60 frames, gated by no-push and the 45-degree steering gate; CE 12 frames), the anticipation family (CE per trick), and the crouch (`AnticMag` becomes `Compression`).

## 2. Crouch
`Crouch = 1.0` when `(+648 & 2)` is set, the controller did not push (`+926 == 0`), no anticipation was written this call and the state is 0 (riding). INFERRED meaning of `+648` bit 1: a path/node flag "crouch" (ledge approach); CE never writes `Crouch`.

## 3. Manual
When the trick is impending and not in state 8, and the trick type is 8 (`+788 == 8`): `Manual = AI::CalculateManualIntentValue 82469338(+792)` (manual strength from the trick id). In state 8 (`+832 == 8`, the manual itself) `Manual = +836` every frame (a held value).

## 4. Per-state per-frame writes (jump table at `824698F8`, state `+832` = 1..13)
| state | what the function does |
|---|---|
| 1, 2 | `SetPerFrameAerialTrickIntents 824695A0` (`Trick` + `HoldPattern`) then the scorable hold helper |
| 3, 4, 5, 7, 10, 12, 13 | scorable hold helper `82470ED0(intents, scorableId = +844, +904)`, every frame: the trick's own list of intents, sec. 9 (CORRECTED 2026-12-29: it does not write the scorable's name) |
| 6 | `GrabWorld = 1.0` |
| 8 | `Manual = +836` |
| 9 | powerslide, see sec. 5 |
| 11 | nothing per frame (the revert is a one-shot start: `StartRevertTrick`: `Trick` + `SlideFs180/Bs180`) |
INFERRED: `+832` is the current trick class (the scorable "type": 1/2 pops, 4 grabs (push skipped), 5 grinds, 6 world grab, 8 manual, 9 powerslide, 11 revert), which matches CE's `trick_class` numbering. The push generator is skipped in states 4, 7, 10 and 12 (doc 22 sec. 10) and in the unstick state 4.

## 5. Powerslide (state 9)
When the slide-start flag `+920` is set the Start pulse is chosen by the SIGN of the steering error: `+824 >= 0` -> `LeftSlideStart = 1.0`, `+824 < 0` -> `RightSlideStart = 1.0`. Then in the same call it writes both `LeftSlide = -0.42` and `RightSlide = +0.42` (constants `822F8FE4` = `BED70A3D`, `8209184C` = `3ED70A3D`). Retail has no `Sliding` intent here. **The slide direction in retail follows the steering error, not the stance or the FS/BS name.** CE (L-19): `Sliding` + one of `RightSlide` / `LeftSlide` with magnitude 0.6, chosen by the recorded name with a switch-flag mirror, plus the one-tick Start. Candidate fix when implementing: write both slide values at +/-0.42 and pick the Start side from the heading error sign (the heading error is already computed for the turn intent).

## 6. Gaps
| id | gap |
|---|---|
| A-01 | anticipation family: retail Ollie / Nollie only; CE per-trick families |
| A-02 | anticipation window and gates (60 frames, no push, 45 deg steering gate, state != 8) vs CE 12 frames |
| A-03 | `Crouch` never written |
| A-04 | `Manual` intent / state 8 (manuals) not generated; CE has no manual |
| A-05 | slide intents: ported 2026-12-29 (both sides at 0.42 and a Start on every tick to the EndTrick); replayed lines take the side from the recorded name (HOST) |
| A-06 | per-frame scorable hold for classes 3, 4, 5, 7, 10, 12, 13: ported 2026-12-29 (sec. 9; `npc_graph::RunningTrick`) |
| A-07 | state 6 hand plants: ported 2026-12-29 for replayed lines (`recorded_plant`: the graph gets physics state 600 and the seconds to the top; `GrabWorld` itself only wakes TU3's physical plant) |

## 7. Addendum — turn / steering gates and the `ai_skater` default record (data: `data/db/skatercollections`, class `ai_skater`, collection `default`, key `D7EDBD362D7D2152`)
`Collection::GetData` keys in the AI code are 64-bit field-name hashes (`lis/ori` pairs in the listing). Resolved against the exported record (`private/mission-data/collections.jsonl`):
| code site | key | value | meaning |
|---|---|---|---|
| `TurnOnGround 82471070` | `FED24A60BD8606F7` | 18.0 | turn normalisation in degrees: `turn = -sign(err) * min(1, |err| / (18 deg))` -> CE `npc_intents::turn_intent` matches (unit-tested) |
| `GeneratePushIntents` steering gate | `86923C104D12B528` | 40.0 | push only while `|steering error| < 40 deg` -> CE's `push_heading_ok(40)` (marked PROVISIONAL in `npc_intents.hpp`) is now VERIFIED against data |
| `GenerateBrakeIntents` steering gate | `8AC7C8337D661E2E` | 40.0 | brake only while `|steering error| < 40 deg` (CE has no brake steering gate) |
| `GenerateBrakeIntents` strength range | `7E7024BDA5C28868` | 0.1 | brake intent = `min(1, (brakeValue - f1) / 0.1)` |
| `GenerateSpeedIntents` | `A8027415AE48D280` | 2.0 | gate compared with `this+828` |
| `GenerateSpeedIntents` | `8213474C3B4D18A2` | 4.0 | second gate (same function) |
The full record (38 numeric fields; names are hashes, meanings below only where a code site was resolved): `281F55D7BB965ADC` 10.0, `DD8843F793462295` 2.0, `ABEE258AE6670A9A` 1.1, `846E0247ADD96B81` 0.5, `C373BAC23C5881FA` 1.0, `7E7024BDA5C28868` 0.1 (brake range), `FED24A60BD8606F7` 18.0 (turn), `8EF4FB9D11A9358A` 0.5, `D77533A1AAD7F117` 45, `498B8403467F9168` 2, `955A47E0EAF32484` 30, `742E1EE3337D654E` 0.5, `E4E754ADB7498E75` 1.0, `A8027415AE48D280` 2.0, `8AC7C8337D661E2E` 40.0 (brake gate), `86923C104D12B528` 40.0 (push gate), `3DA612F5835FD79C` -1.0, `34737E412CF8F7CE` -1.0, `ECEC585830D72610` 2.0, `D77CC010017FCCD0` 3.0, `0C7F6466F4191E92` 3.0, `8213474C3B4D18A2` 4.0, `84FD5F39B69B48D8` 0.5, `996C5D6672352742` 1.0, `4F87E7A70DA11691` 4.0, `DCD5DE4BE3FC0942` 0.125 (rubber-band gain, read by CE), `50442DAE22B63160` 15.0 (rubber max), `0FCC7FAFFA888C9A` 5.0 (rubber min), `E6C9F6237EBCDBD0` 0.3, `AE707D708A6A0182` 0.4, `942F70EB56364EDE` 0.7, `50E1B4F5800F19D2` 0.4, `95CFE77AA43C1152` 0.4, `156A65932386B08A` 0.3, `D3012C3F0850EE99` -0.25, `A6799E9FA8E29979` 0.25, `A1A03879827FD781` 5.0, `BD0BCA0E610B41D4` 2.0. The `ai_skater_profiles` class holds the per-skater overrides (trick weights, failure data: doc 25 sec. 5). The follow-challenge override (`ai_skater` records referenced by the challenge, e.g. the Pickwick / PCU Tour leaders) is a separate audit item: which fields differ from this default.

## 8. Addendum — every `ai_skater` field the AI code reads, and `AdjustDesiredSpeed 82470830` in full
Scan of all `rldimi ...,32,0` 64-bit key constructions in the AI code (listing 82468000-82472000), resolved against the `ai_skater` `default` record (data above). 21 of the 38 fields have a code site:
| key | function | value | role |
|---|---|---|---|
| `FED24A60BD8606F7` | TurnOnGround | 18.0 | turn normalisation (deg) |
| `DD8843F793462295` / `281F55D7BB965ADC` | TurnInAir | 2.0 / 10.0 | air-turn constants |
| `86923C104D12B528` | GeneratePushIntents | 40.0 | push steering gate (deg) |
| `8AC7C8337D661E2E` / `7E7024BDA5C28868` | GenerateBrakeIntents | 40.0 / 0.1 | brake steering gate (deg) / strength range |
| `A8027415AE48D280` / `8213474C3B4D18A2` | GenerateSpeedIntents | 2.0 / 4.0 | speed-intent gates (compared with `this+828`) |
| `742E1EE3337D654E` | CalculateManualIntentValue | 0.5 | manual strength constant |
| `4F87E7A70DA11691` | FindNewPath | 4.0 | path search constant |
| `996C5D6672352742` | BlendToPath | 1.0 | blend-to-path constant |
| `84FD5F39B69B48D8` | AttemptToJoinPath | 0.5 | join constant |
| `ECEC585830D72610` | GetMaxWipeoutDurationInSeconds | 2.0 | (ambient) max wipeout seconds; the 3.0 values `D77CC010017FCCD0` / `0C7F6466F4191E92` are the follow / race counterparts (read through another key build) |
| `BD0BCA0E610B41D4` / `A1A03879827FD781` / `34737E412CF8F7CE` | CalculateRubberBandingForRace | 2.0 / 5.0 / -1.0 | race rubber-band constants |
| `0FCC7FAFFA888C9A` / `50442DAE22B63160` / `3DA612F5835FD79C` | CalculateRubberBandingForFollow | 5.0 / 15.0 / -1.0 | follow min / max distance, wipeout floor (CE reads these) |
| `156A65932386B08A` / `DCD5DE4BE3FC0942` | AdjustDesiredSpeed | 0.3 / 0.125 | the two gains |
Unmapped (17): `ABEE258AE6670A9A` 1.1, `846E0247ADD96B81` 0.5, `C373BAC23C5881FA` 1.0, `8EF4FB9D11A9358A` 0.5, `D77533A1AAD7F117` 45, `498B8403467F9168` 2, `955A47E0EAF32484` 30, `E4E754ADB7498E75` 1.0, `E6C9F6237EBCDBD0` 0.3, `AE707D708A6A0182` 0.4, `942F70EB56364EDE` 0.7, `50E1B4F5800F19D2` 0.4, `95CFE77AA43C1152` 0.4, `D3012C3F0850EE99` -0.25, `A6799E9FA8E29979` 0.25, plus the 3.0 pair above. Likely read outside 82468000-82472000 (AI manager / obstacle / skitch code).

### `AdjustDesiredSpeed(this, desired, out)` (retail 82470830)
`out = desired + 0.3 * desired * X + 0.125 * desired * s = desired * (1 + 0.3 X + 0.125 s)`, with `s = this+872` (the rubber-band scalar, doc 03) and **`X = *(AIController(this+4) + 52)`**: a float stored into the AIController by the routine at `82471458` (copied from another object's `+76` through `(obj+4)+76 -> +52`), i.e. an externally supplied speed modifier, not derived inside the PathController. The result is flagged "changed" when `|0.3*d*X + 0.125*d*s|` exceeds the constant at `820D71E8` region (`29160(r10)`). Then it is CLAMPED by the skater profile: the profile mode byte word at `(this+8)+6000`: mode 1 -> `out = max(out, profile+5988)` (minimum speed), mode 2 -> `out = min(out, profile+5992)` unless the flag byte `profile+6007` is set (maximum speed); other modes unclamped (and state `+568 == 4` returns the unmodified request).
Consequences: (a) the follow-the-leader speed shaping is exactly the rubber band (`s`) plus an external modifier X (UNKNOWN source; 0 if nothing writes it), (b) profile min / max speed clamps exist (CE has none), (c) U-03 is reduced to "who writes `AIController+52`" (grep the writers of `82471458`'s caller).

## 9. Addendum (2026-12-29) - the buttons of a recorded trick, RECOVERED
- `82470ED0(intents, scorable, ticks)` finds the scorable's `scoring_trick` record by name and reads field `Hash_F216FED54DCBEB50`, an array of `Sk8::Score::SkaterIntentTuple` (16 bytes, big-endian:
  int intent, float value, int first tick, int last tick). An entry is written while `ticks >= first` and (`last < 0` or `ticks <= last`); a later entry overwrites an earlier one. 392 records have the
  field, 132 of them empty (ollie, nollie, the plain flips, most grinds, hand plants, reverts, power slides).
- The intent numbers' names: the pointer table at 82FCB260. In use: 16 RightPush, 17 LeftPush, 18 NewPush, 21 LeftGroundGrab, 22 RightGroundGrab, 25 LeftAirGrab, 26 RightAirGrab, 30 Dismount, 31 TweakX,
  32 TweakY, 33 BoardAdjustAngle, 34 BoardAdjustMag, 60 Trick, 71 PhysGrindUpDown, 78 L_F_Kickflip, 79 L_B_Kickflip, 80 L_F_Heelflip, 81 L_B_Heelflip, 82 L_FS_Shuvit, 83 L_BS_Shuvit, 84 FingerFlip,
  87 FingerFlipShuv, 88 FingerFlipVar, 89 Ollie, 91 U_L_F_Kickflip, 100 DarkCatch, 101 NewDarkCatch.
- Examples: bsgrab and gnd_bsgrab = RightAirGrab + RightGroundGrab, fsgrab and gnd_fsgrab = the left two, gnd_dblgrab all four, `_up` / `_down` / `_left` / `_right` with TweakY 1 / -1, TweakX -1 / 1;
  mutegrab = BoardAdjustMag 1, BoardAdjustAngle 1.57 for six ticks, the grab from tick 2. The physical hand is written without a look at the stance: the action graph swaps it for a mirrored skater.
- The head start: field `Hash_2702723D1A7F0ABF` (UInt32, layout +144): 15 for the 89 grabs, one-feet, foot plants and grinds with a hand, 40 for the hippy jump, else 0. `GeneratePerFrameTrickIntents`
  82469828..824698C8: the next StartTrick (+796) is fewer frames away (+776) than that and no trick was begun early (+798) -> +799, and the next `GenerateTrickIntents` starts it (+798 = 1, +840 = its
  node: events up to there are not looked at again). An EndTrick or a trick begun at its own node clears +798.
- Pops (`StartAerialTrick` 8246A080): the scorable table's row (0x820862A8, 24 bytes) holds at +4 the trick it is an upgrade of (heelflip2 -> heelflip) and at +8 the base trick (-1: itself; the late
  flips: 128 = ollie). An upgrade's own event does nothing; the flick is the base trick's NAME for one tick (82470DD8), and the final trick is found with `GetRecordedAerialScorable` 82469FA8: while the
  next StartTrick within 120 frames is an upgrade of the one at hand. +935 then holds `HoldPattern` (824695A0) until the skater's scorer lists the final trick.
- Classes 3, 4 and 12 only with the profile's switch: `ai_skater_profiles` `6DBAF7AD6CDE6A16` (Bool, layout +400 -> the AI's settings +51).
