# skate.Park editor: what the earlier specs left open (variants, Feng Shui bars, picking, groups, volumes, render colours, screenshot camera, teleporters, spawner)

Research only, TU3 (Xbox 360). IDA copy `research/private/tu3/symbols/sk83_tu3-pe-rest.i64`; outputs `research/private/tu3/symbols/pe-rest/` (`scan.py` + `scan1/` = instruction scans, `dump.py` = parked_dump with `SKATE_MKFUNC`, `run1..run6/` = decompiles). Other dumps used: `pe-cursor`, `pe-ops`, `pe-fe`, `pe-entry`, `pe-save`.
Labels: RECOVERED (read in code or data), INFERRED, NOT FOUND. Hash fields are written `<64-bit hash>`; the code passes the LOW 32 bits (signed) as `a2` and the HIGH 32 bits as `attributeKey`.
Corrections to the task brief: the cursor preview-pose function is at **0x828877A0** (IDA `sub_828877A0`; the brief's "0x828777A0" is a typo, nothing is there; section 6.1). The world attribute of the screenshot cameras is `30439C2C1F87F32F` (low word 0x1F87F32F = 529003311, not 0x1F873043). The park-volume attribute is `95C47ACE54C98A6D` (low word 0x54C98A6D = 1422494317).

## 0. Function table (new in this file)

| Address | Role | Label |
|---|---|---|
| 0x8287E980 | style key of a model name: suffix after the LAST `_` matched (case-insensitively) against attr 0xE110094B of every class-200586512 collection; returns that collection's key or -1 | R |
| 0x82877828 / 0x82877998 | count / i-th collection of class 200586512 whose attr 0xE110094B is non-null (visual types) | R |
| 0x82877B30 | index of the visual type whose key low word == argument | R |
| 0x8287EBA8 | size class of a model name (1 sm/sml, 2 md/med, 3 lg/lrg, 0 other) | R |
| 0x82876BB8 / 0x82876CC0 / 0x82876E00 / 0x8287E6E8 / 0x82BF38B0 / 0x82BF37D8 / 0x82BF36E8 | find the sibling recipe of a piece in another style | R |
| 0x828772A8 / 0x82877490 / 0x82877098 / 0x82876EB8 / 0x82877CC0 | style-change command: build, queue and apply (state machine run from GodHand tick) | R (flow), I (semantics of the lists) |
| 0x825D0B20 / 0x825D0A98 / 0x825CCA18 / 0x825D1948 / 0x825D1480 / 0x825D15C8 | FE side: apply style to selection / to the catalogue; size cycle; select catalogue item; create the preview | R |
| 0x82880708 / 0x828803D8 / 0x82881C00 / 0x8287FE88 / 0x8287FB38 | catalogue build (filters by style + size), find-item, catalogue ctor | R |
| 0x8288F1B8 | Feng Shui bars: writes the 4 floats + warning byte (block +0x4C..+0x5C) | R |
| 0x825D3D00 / 0x825D4828 / 0x825119C8 | APT custom controls `FungShui` / `FungShuiDynamic`: registration, dispatch, the bar drawing | R |
| 0x82BF44F0 / 0x82BF3978 / 0x82BF3B68 | recipe-db load of `.toc`, TOC parse, TOC lookup (memory / vram per asset) | R |
| 0x8287C260 / 0x82882BC8 / 0x82887B78 | terrain pick / object pick / provider arbitration | R |
| 0x82889EA8 / 0x82887D50 / 0x8287A750 / 0x8287AA70 / 0x8287B0A8 / 0x828796E0 / 0x82879838 / 0x82879650 / 0x82879CC0 / 0x82879EB0 / 0x8287AF80 | group box item: create, add member, remove, bounds, commit, test, clone, snap lists | R |
| 0x82885B30 / 0x82885C90 / 0x825C79E0 | park volumes: load from world attr, point-in-volume, editor entry | R |
| 0x82887568 / 0x828877A0 / 0x82888FE8 / 0x8288DB00 | preview pose of a held catalogue item (spin + fit), creation at cursor, UI-mode flag | R / I |
| 0x82866AD8 / 0x82869008 / 0x82780830 / 0x827808C8 / 0x82780960 / 0x8277F838 | ribbon (outline + label) per piece state; model tint per item state; selection colours; axis gizmo | R |
| 0x82516598 | Save Park screenshot camera | R |
| 0x8287B918 (terrain provider vt+16) / 0x8286D6E8 / 0x8286D5E8 / 0x8286D4F0 / 0x8286D410 / 0x8286D338 | teleporters: collect marker pieces, rebuild locations + entry volumes, ctor, read, write | R |
| 0x825CB440 / 0x828661E8 / 0x8287E390 / 0x8287C0F8 / 0x8288DCC8 | spawner: exit conversion, removal, `IsNotSpawner` item virtual, delete guard, IsSpawnerPresent | R |

---

## 1. Item variants (R unless noted)

### 1.1 Data

* Visual types = collections of attribute class **200586512 = 0x0BF4B510** (64-bit class key `ECF32613_0BF4B510` in the ASM at 0x8287E9D4/E9DC) that have attribute **0xE110094B / 0x3121CE36** (`Hash_E110094B3121CE36`, a Text/char* attribute) non-null. In the retail vault (`data/db/skatercollections`, `private/mission-data/collections.jsonl`) there are exactly three, children of `default` D7EDBD362D7D2152:

| collection key | name field `551FA5F0841F22A9` | style string `E110094B3121CE36` | key low word | label |
|---|---|---|---|---|
| 520C455A5CCD6776 | university | `university` | 0x5CCD6776 = 1556965238 | `ID_SKATEPARK_VISUALTYPE_UNIVERSITY` |
| 4630E94E4119A5B6 | industrial | `industrial` | 0x4119A5B6 = 1092199862 | `..._INDUSTRIAL` |
| 647C0AA898F5BFDF | plaza | `downtown` | 0x98F5BFDF = -1728725025 | `..._PLAZA` |

  (The same keys 1092199862 / 1556965238 / -1728725025 are the ones `GetStyle` 0x825B6170 maps to "industrial" / "uni" / "downtown".) Order of `GetNumVisualTypes`/`GetVisualTypeName(i)` = the order `AttribSysUtils::GetCollections` returns: INFERRED the vault order above (university, industrial, plaza). The same attribute also exists in the 17 catalogue category collections (`plaza`, `ots`, `misc`, ... `dmo_*`) but those are another class, never matched.
* The model NAME carries the style as the suffix after the **last** `_` (0x82891D30 is `rfind_first_of`): `ba_bigstairs_lrg_Downtown`, `..._Industrial`, `..._University`. Size is the 3rd token when the first `_` is at index 2: `sm`/`sml`=1, `md`/`med`=2, `lg`/`lrg`=3 (0x8287EBA8; case-insensitive compare 0x82891E78 via `tolower`).

### 1.2 Sibling lookup (what a style change does to a piece's model id)

`sub_82876E00(cmd, ModelName(slot 11), ComponentName(slot 8))` (called per selected record by 0x82877098 / 0x82876EB8, record = 112 bytes, recipe id u64 at +64, state +100):
1. `base = ModelName.substr(0, rfind('_'))` (0x82876BB8; delimiter string at 0x821814D4 = "_").
2. `0x8287E6E8`: all rows of the STATIC recipe db whose ComponentName (row +0x20, `sub_82BF4498`) equals the piece's ComponentName case-insensitively (0x82BF38B0 loop over the db's component groups) **and** whose ModelName minus its last `_suffix` equals `base` (0x82BF36E8, `sub_82BF47D0` = index of last `_`); if the static db returns nothing the DYNAMIC db is searched.
3. `0x82876CC0`: the first such row whose own style key (0x8287E980 on its ModelName) equals the target (`cmd+20` = low word of the chosen visual-type key) -> its ModelID u64 (first 8 bytes of the row).
4. A record is changed only if its current style key != target and a sibling exists (`result != 0`); otherwise it is left alone. Selected pieces whose name has no known style suffix (key -1) are ignored. `IsStyleChangeAllowed` 0x825D0BA8 = any selected record (state +100... `*(v4+36)==1` i.e. state 1) with style key != -1. **The only "variant" is a different recipe row with the same ComponentName and base name**, i.e. a different ModelID; colour (tint) and transform are kept (the new record copies matrix/rows of the old one, only +64 replaced).
* Where the sibling is not found the piece is not changed (no error).

### 1.3 Applying (command object, state machine run from GodHand tick 0x82877CC0)

Command struct (`cmd`, at Simulation workspace +0x... = `mTeleportManager[11]`): +0 state (1 queued, 2 loading, 3 idle), +4 byte (1 = nothing held in cursor), +8 mode (1 group-select active `C+14`, 2 an item is held `C+0`, else 0), +12 byte (0 = preview/held, 1 = apply to placed selection), +16 u64 chosen visual-type key, +20 its low word, +24 previous key, +36/+52 id lists (sel / held), +80/+160 replacement record lists (112-byte records, new id at +64).
* `0x825D0B20` (FE, called from the style popup 0x825D0120 when sub-state `+112 == 4`, after `IsStyleChangeAllowed`): if `G+6048 != 0` (catalogue UI up) it only calls `0x825CCA18(catalog, index)`; else `0x825D0A98` -> `0x828772A8(cmd, 1, index)` which collects the selected records (`0x8288D840`), builds replacement lists, deletes the originals through the wrappers (`0x8288D178`) and sets state 1. The "apply to all / back" popups `ID_SKATEPARK_APPLY_ALL_STYLE` are FE-only.
* `0x82877CC0` state 1: for every new record `0x8287F258` registers the new model ids in the model set (`Cm+76`, flag byte `Cm+40 = 1`) so they stream in; state 2 (when the loading flag `Cm+8 byte` is clear): if `cmd+12` remove the old pieces by serial (`0x82866838`), then `0x82889548(cursor, newList, mode)` (case 1 = begin group select, case 2 = apply: re-creates the held item/group with provider `Create`, vt+20, or `provider.vt+84` clone) and `provider[1].vt+88(list)`; `cmd+24 = cmd+16` and state 3.
* `0x82877490` (from `0x825CFE88`, FE lists at `FEstate+124/+128`) is the same with the lists coming from the FE (apply path for the properties popup): it also copies `cmd+96..` from the argument and runs `0x82889438`/`0x82887E88` to place the cursor at the focus.
* Effect on the held object: while holding, the held record list is regenerated the same way (`0x8288D8C8(...,1)` held list -> `cmd+52/+160`) so the held piece becomes the sibling model (new asset, same transform and tint).

### 1.4 Catalogue size cycle and style filter

Catalogue manager `Cm` (= `Simulation.mWorkspace.mTeleportManager`; ctor `0x8287FB38`, called from `0x8285B780`): `Cm+248` u64 current visual-type key (ctor: `0x82877998(0)` = first type), `Cm+256` size filter (ctor: **1**), `Cm+208` u64 spawner id (ctor: invalid id), `+140` 0 = terrain mode, `Cm+144/+160` category tables.
* `0x825D1948 RefreshSize` (from `0x825CAC18` code 5, only when the selected item's size class != 0): `size = 1 -> 2 -> 3 -> 1`; 0 (= all) and 4 stay; key re-derived from `catalog[12]` (`0x82877998`); `0x8287FE88` (clear) + `0x82880708` (rebuild) + `0x825D1018/0x825D0EF8/0x825D1480` (refresh lists + re-select) + sound 0x19562DCD00000000; then `0x82877B30(Cm+248 low)` -> `0x825CCA18`; FE sends mode 24 (RefreshSize) to the movie.
* Filter (`0x828803D8`, per candidate row): kept iff `(Cm.style == -1 || rowStyleKey == -1 || equal)` **and** `(Cm.size == 0 || rowSize == 0 || equal)` and the row passes `0x8287FEE8` (DlcID mounted, the Dr Pepper rows only in region 0) and `0x8287EDB0` (all its assets have TOC costs). Items are sorted by model name (`82894A70` / `8287FAA0`); `0x8287FD60` sorts the categories (corrected 2026-11-06, 1.5). Counting for the UI (`0x82881B78(super, sub)`) = size of the filtered vector for that (super, sub) key; `GetItems` etc. read the same vectors.
* `0x82881C00` (`0x825CA178` X in manipulate with exactly one held record, before `8288D398`; corrected 2026-11-06: not a pick-up): sets `Cm+256` to the held model's size class (if != 0) and `Cm+248` to its style key (if != -1), rebuilds, then finds the held id in the lists to restore (super, sub, item) indexes.
* NextType / PreviousType (dropper modes 10 / 11) are **not** a variant switch: they are movie animation modes sent by `0x825CF360` when the properties sub-state changes to 2 (sends 10, then 23) or 4 (sends 11); the variant itself is changed by the popup (`0x825D0120`) and RefreshSize (mode 24) / RefreshStyle.
* Per-item preview while browsing: `0x825D1480` (RefreshItem; called after every list move): looks up the id at (super, sub, item) via `0x828822E8`; if it differs from `catalog+100` it discards the current held item (`0x8288D330`); stores the id at `catalog+96` (u64), `catalog+104 = isTerrain` (`0x82882378`), `catalog+108 = 0`; queues a stream request for the model in the load set (`Cm+32 = id`, list push at `+44`, max 2, flag `+40 = 1`). When streaming finishes (`0x8287F178` true), `0x825D15C8` (called from the FE tick `0x825C84A8`/`0x825C6058`/`0x825CE320` while `catalog+108 == 1`) builds the preview: unlock flag from `0x82882060`, places the cursor at `camera eye + forward * G+5860?` (`0x82887F38` with `v4[362] + v4[363]*dist`), then `0x82888FE8(cursor, isTerrain, id|unlock<<24, tint = catalog+80 vec4)` creates the held item at the cursor using the last placed rotation (`C+224..256`, identity if all lanes <= the epsilon at 0x821810F8) via `provider[type].vt+24`, `C+14 = 0`, `C+508 = 0`. If `C+272` (preview flag, = `G+5472`, set when `G+6048` UI mode is on) it calls `0x828877A0(cursor, 0)` (section 6). `RefreshInfo` (mode) only makes the movie re-read `GetCurrentItemSizeInfo` etc.

#### 1.4 Port (2026-11-06): the catalogue preview, the L-stick reset and the locked items

Read again in the IDA copy `research/private/tu3/symbols/sk83_tu3-pe-preview.i64` (probe script and outputs `pe-preview/`; VMX from the
binutils listing `research/private/tu3/feature_dis.py`, which numbers VMX128 registers correctly where the IDA listing is off by 32).
Labels: R RECOVERED, I INFERRED, P PROVISIONAL / HOST.

**Flow (R).** FE fields on the catalogue object (`E+80` / `S+64`): `cat+96` u64 item id, `+104` is-terrain, `+108` pending, `+16` kept.
* `825D1480` (after an item move `825D13A8` / `825D1410`, A on a sub-category, `825D1948` size, `825CCA18` style, SetMode 2 with
  `E+719` / `S+89 == 0`): only when `82881B78(super, sub) != 0`; an id other than `cat+100` drops the held item (`8288D330`); stores the id,
  terrain flag, `+108 = 0`, queues the model (`Cm+32`, list `+44` max 2, `Cm+40 = 1`), `+108 = 1`.
* `825D15C8`, run by OnUpdate `825C84A8` (state 53, `E+68 == 2` and `G+6014`), `825C6058` (55, `S+60 == 2` and `G+6014`) and the quick
  menu `825CE320` (while `G+6048`): when `+108` and `8287F178` (streamed): `u = 82882060(current super, sub, item)`; no leash (`G+5328`):
  `82887F38(cursor, G+5808 eye + G+5792 forward * G+5848 camera distance)`; `82888FE8(cursor, kind = +104, id = +96, tint = cat+80)`;
  `G+6049 = u`; `+108 = 0`. State 53 then sends RefreshInfo (27) once `E+700` is set and nothing is pending (`E+700 = 0`).
* `82888FE8`: `C+14 = 0`; `82889DA0` / `82889E38` (hover, group hover) and `82889A98` (held) released; matrix = the placed rotation
  `C+224..256`, or identity (then stored there) when no lane of the three rows has `|v| > 1.5e-5` (vandc sign mask, the same test in
  `828891B8`); position `C+96`; `provider[kind].vt+24(id, matrix, tint, 1, 0)` -> `C+0`; with `C+272` `828877A0(C, 0)`; `C+508 = 0`.
* **Provider `vt+24`'s fifth argument centres the new item on the requested position (R, 2026-11-13; dumps `pe-cursor/run2/8287BD28-r.txt`,
  `828827C0-r.txt`, `8287D708-r.txt`, `pe-cursor/run1/828891B8-r.txt`, accessors `pe-states8/run5/8287E1*-r.txt`).** Terrain `8287BD28(provider,
  id, matrix, tint, a5, a6)`: `piece = AddPiece(828662B8)(.., matrix, tint, ghost = (a6 == 0))`; `if (a5)` (`8287BD80..BDF0`):
  `W = piece.pos + piece.r0 * c.x + piece.r1 * c.y + piece.r2 * c.z` with `c = piece+0xB0` (the model's local bounds centre, the
  `vt+12` world centre of `8287E158`); rows = the requested rows; `piece.pos = requested - (W - requested)`. The piece was created at the
  requested matrix, so the result is `pos = requested - rows * c`: **the bounds centre lands on the requested position, the cursor**. DMO
  `828827C0`: the same branch through the object's `vt+56` (its centre) and `vt+20` (set transform). `82888FE8` passes `a5 = 1`; `828891B8`
  calls `vt+20` (terrain `8287D708`, which composes the record matrix and calls `vt+24` with `a5` = its fourth argument) with
  `(a3 == 0)`, i.e. "no list matrix": a new item at the cursor is centred on it, a list item keeps its matrix and the cursor goes to its
  centre (`vt+12` -> `82887F38`). Consequence: in the catalogue the base centre is the cursor, the camera looks at the cursor (`G+5864`), so
  `828877A0`'s eye -> centre ray is the view axis and the preview spins in the middle of the screen; the item A keeps is held by its middle.
  I: IDA prints the VMX128 registers of `8287BDC8` (`vor128 v59, v92, v60`) and `8287BDEC` (`vsubfp128 v55, v91, v56`) with bit +32 set;
  read as `v60` / `v59` (the only vectors the function has loaded; with any other reading the stored position is undefined).
  Before 2026-11-13 the port put the item's ORIGIN on the cursor: a piece whose origin is not its middle showed off-centre in the
  catalogue (hidden run, StartPark, `aa_quarterpipePreset_University`, size 12 x 3 x 18, local centre (0, 1.5, 3): the centre sat 13.4
  degrees off the camera axis) and was held by its origin after A. Port: `GodHand::hold_preview` / `hold_new` (`park_godhand.cpp`).
* `8288DB00(G, on)`: `G+6048 = on`; on: `C+272 = 1`, camera rows `G+5760..5808` -> `G+5488..5551` (`C+288..351`); `G+6049 = 1`. The GodHand
  tick `8288BAF0` re-publishes while holding: `G+6048` -> state `G+6049 ? 4 : 3`, `C+272 = 1`, snapshot again; else `C+272 = 0`, snapshot =
  identity / zero eye. Only the snapshot eye `C+336` is read (by `828877A0`).
* **`828877A0(C, spin)`** (decoded from the ASM): `M = item.vt+8` (base); `R` = rows `(cos t, 0, -sin t)`, `(0, 1, 0)`, `(sin t, 0, cos t)` with
  `t = C+352` (the vperm constant `0x822FB890` = `<0,5,0,0>`): a turn about the world up axis that REPLACES the base rotation (the snapshot rows
  `C+288..320` are not used); `centre = item.vt+12`; `L = (dot(M.r0, centre - M.p), dot(M.r1, ..), dot(M.r2, ..))`; `S = item.vt+20` (local full
  size), `|S| = vsel(S.S == 0 ? 0 : sqrt)`; `n = normalize(centre - C+336)` (rsqrte + 2 Newton steps, no zero guard);
  `P = eye + n * |S| / tan(pi / 8)`; `C+352 += spin`; `item.vt+36([R.r0, R.r1, R.r2, P - (L.x R.r0 + L.y R.r1 + L.z R.r2)])` (the displayed /
  snap matrix; the caller clears `C+509`). **The tan argument is the float at `0x822F8B48` = 0.39269909 = pi / 8** (`lis -32208; addi -31232`
  -> `0x822F8600`, `lvlx` +0x548): IDA labels `0x822F8600` `__real@424c0000` but that word is 57.2958 (a mismatched partial symbol), so the
  earlier "tan(51.0)" was wrong. `XMVectorTan` (`0x8252D980`) is radians (range reduction by 2/pi, `0x822FE3E0`); the result is cached once
  (`dword_830D8840` bit 0, `flt_830D883C`). Callers: `82887568` every tick with `spin = 0.01` while `C+272` (then `C+509 = 0`; else, unsnapped,
  `vt+40`), `82888FE8` / `828891B8` with 0. `C+352` is reset only by the cursor ctor and `82887DB8` (G.Leave, which also zeroes `C+224..256`).
  So the preview turns 0.6 rad/s about world up with its bounds centre on the eye -> centre ray at 2.414 x its diagonal.
* `8288EE08(G, cat+100)` is **not a spawn** (fe.md 2.2 / 8 said so): it is CanPlace for that one id (`8288E430` / `8288EA18` / `8288EBE8`, then
  `8288E998` / `8288EB40` / `8288ED40`). A in the items list (`E+188` / `cat+108 == 0`): unlocked -> CanPlace ok -> `cat+16 = 1` (`E+96`), sound
  0xAAC64840, SetMode 3 (leaving 2: `8288DBC8(1,0)`, `8288DB00(0)`, `G+5965 = G+5864 = 0`, `825D10A8` keeps the item, `E+712 = 300`), state 53
  then `8288D488`; CanPlace fails -> `825C8E20` / `825C6458`. So the previewed item IS the manipulated item.
* `825D10A8` (leaving the catalogue except to 5 / 6): `cat+56 = cat+52`; unless `cat+16`: `8288D330`, `+96..+108 = 0`. B in the items list,
  RT / LT from the items: `8288D330` and back to the sub-categories.
* State 53 SetMode 2 (`825CC4F8`): `E+700 = 1`, `G.SetMode(0)`, `8288DBC8(0,0)`, `8288DB00(1)`, `G+5965 = 1`, `G+5840 = G+5844 = 0` (camera
  deltas), **`G+5864 = 1`** (camera+136: the camera only looks at the cursor), `825D0EF8`, `cat+16 = 0`, sound, `E+719 ? 8288D330 : 825D1480`,
  SetState(1). `E+719` is set to 1 only by the ctor `825C7720`, OnEnter in a challenge, B / RT / LT in the catalogue: it is kept across
  SetMode 2 (the catalogue reopens on the items with the item's preview). State 55's `825C7480` writes only `G+5965`.
* **`82888DA8` (L-stick click, R)**: `M = vt+8`, `centre = vt+12`, `L` as above; matrix = rows `C+368`, `C+384`, `C+400` with position
  `C+96 - (L.x C368 + L.y C384 + L.z C400)` (the bounds centre on the cursor) set by `vt+32` (the base matrix; a snapped item keeps showing its
  snap pose, `vt+32` does not clear the snap flag: SelectableTerrain `0x8287E238` vs `vt+36` `0x8287E270` / `vt+40` `0x8287E2F8`);
  `C+224..256` = the same rows (the next catalogue item's rotation). `C+368..400` = `G.Enter`'s a31 (`8288B708`: `G+5568..5599`): identity in
  the park editor (825C79E0), the skater's flat heading frame `{(d.z, 0, -d.x), J, d}` in the open world (825C5B78); the ctor writes I / J / K.
  So the reset = "rotation back to the editor's start frame, height and position kept at the cursor". Callers check `C+0` first: 825CA178 key 11
  (`P1+661 = 1`, then 82888DA8, sound 0x773962FD), 825C66D8 key 11 (sound, then 82888DA8).
* **Locked items (R).** `82882060` = no tag (recipe `cap.Unlock`, `82BF4498(row+32)`) or `UnlockablesBackEndCore::IsUnlocked(dword_83067074, 7,
  FNV-1(tag), 1)` (`82503AE0`: `+36` all-unlocked byte (only the ctor `825039F0` writes it, 0), else `FindUnlockable` `82503D50` in the profile
  set `+40` (count `+6040`, 12-byte records) then the DLC-granted set `+6044` (count `+12044`)). `82881F40` = FNV-1(tag) == FNV-1 of the text
  `942AB8AEE4B414ED` of collection class `B61E4BF443B270A5` key `DC7C9081FBACB65D` (`82510B18`; the value is `skatepark_unlock_drpepper_3`).
  `82881D90` -> `825041F8(7, id)` = a `dlc_mapping` leaf (class `1A1DB8FD87E77DA7`, leaves of `default`) lists `{7, id}` in `C90D657030918FDB`.
  `82881E68` -> `82503E10(7, id, 0)` = the first leaf whose `unlocks` `2BDFE21A12094B1D` lists it -> its text `AD4E064704B8F1A9` (the offer;
  flag 1 reads `B080BE5F9F596243`). State 53 A order: F40 -> `OpenPopup(0xC2)`; D90 -> sound 0x2F2CAED4 only; E68 -> `0xC1`; else `0xC0`.
  State 55 order: E68 -> 0xC1; F40 -> 0xC2; else 0xC0 (no D90). `E+52` / `S+52 = 1`. Templates (`0x83028050 + id * 0x38`): 0xC0
  `ID_ERROR_SKATE_PARK` / `ID_SKATEPARK_ASSET_PROGRESSION_LOCKED` YES NO; 0xC1 `.. / ID_SKATEPARK_ASSET_DLC_LOCKED` YES NO; 0xC2 `.. /
  ID_SKATEPARK_DRPEPPERLOCKEDASSET` OK (default 0, not cancellable). Callbacks (`OpenPopup(this, template, userData = E, select, update)`):
  53: 0xC2 `825CAC08` (`E+52 = 0`), 0xC1 `825CAA30` -> `825CAA38`, 0xC0 `825CAB20` -> `825CAB28`; 55: 0xC1 `825C6278` -> `825C6280`, 0xC2
  `825CAC08`, 0xC0 `825C6370` -> `825C6378`. Option != 0: `+52 = 0`; option 0 of 0xC0 / 0xC1: `E+708 = 0` / `S+90 = 0` and the store flow
  message ("CCF0003", "ed_prg" / "od_prg"; the 82882228 offer, "ed_dlc" / "od_dlc"). Also Back (quick menu) in the items list needs the item
  unlocked; `GetItemsUnlocked` / `GetTotalItemsUnlockedForSubCategory` (`825CCAB0`) / `GetBottomLevelIconTabs` ("locked") read 82882060.
* The catalogue build's row filter `8287FEE8` (from `828803D8`) hides rows whose `DlcID` is not an owned pack and the Dr Pepper rows unless
  `LanguageManager.mRegion == 0` (R; ported 2026-11-06 with the rest of the row filter: 1.5).

**Port.** `assets/src/park_godhand.cpp` (`GodHand::preview_pose` 828877A0, `hold_preview` 825D15C8 tail + 82888FE8, `reset_held` 82888DA8,
`set_fixed_camera` G+5864, the snapshot eye in `set_preview` / `tick`, `GodHandEnterParams::frame` a31, G.Leave's `C+224..256` / `C+352` reset,
the `|v|` test in `hold_new` + its `828877A0(C, 0)`), tests `assets/tests/park_godhand_tests.cpp` (`test_catalogue_preview`,
`test_reset_held`); `assets/src/pause_submenus.cpp` (`ParkEditModel::refresh_item` 825D1480, `leave_catalogue` 825D10A8, `preview_tick`
825D15C8 + RefreshInfo, `find_in_catalogue` 82881C00, `unlock_state`, `popup_template`; SetMode 2 in / out of both states; the catalogue /
manipulate keys of `dropper_tu3_input` and `spawner_tu3_input`; the unlock natives; the state-53 popups are overlays over the editor's
movie since 2026-11-13, fe.md 11: `popup_resume` is gone); `viewer/examples/park_editor_host.hpp`
(Sim hooks `preview`, `preview_budget`, `auto_zoom`, `set_fixed_camera`, `held_name`, `reset_held`, `unlock_state`, `locked_popup`;
`load_unlock_data` over db.big + the DLC vaults; `unlock_query`), `viewer/examples/world_spawner_host.hpp` (the same hooks, a31 frame),
`viewer/examples/pause_menu_host.hpp` (`set_dropper_catalog(.., with_locked)`), `tools/deck_viewer/main.cpp` (`preview_tick` per frame,
`unlock_query` = the profile's SKATER.P unlock chunk + the DLC packs' grants, the state-53 popup helper).
* R: all of the above math / order. I: models stream at once (8287F178 is always true: the port's model library loads synchronously, so the
  preview appears on the next update); the 82881C00 match is by recipe name (TU3: model id low word); `std::sqrt` / `std::tan` for the rsqrte /
  XMVectorTan approximations. P / HOST: the preview is drawn as the port's held ghost (since 2026-11-06 with the item-state
  techniques 3 / 4 = `foreground` / 0x1202B885, section 6.2: drawn over the world, so big pieces no longer vanish behind / under the
  floor of the start-spot view); the popup replaces the objectdropper movie, which reopens after the choice and resumes `E+68` / `S+60`
  (`popup_resume` / `spawner_resume`); YES on 0xC0 / 0xC1 runs the offline store flow of 1.6 (popup 0x55, then the resume); `G+5965` is ported since round 8 (1.7; the
  catalogue-build filter `8287FEE8` is since 1.5); the spawner's fixed camera (G.Enter's `G+5864` = camera +136, the eye at startVec) is
  ported since round 8 (entry_exit.md 5.2 / 5.10).
* Verified (hidden, `build-parked` Release, scratch profile; logs in the session scratchpad `pv6.log`, `pv4.log`, `ws_pv1.log`): StartPark
  (`dist_startpark_full`): X, A on Premade -> `PARK_EDITOR preview aa_quarterpipePreset_University`, down -> `ab_funboxA_university` (the
  previous released), the pose turning (`angle 0.58, x axis 0.8419,0,-0.5396`, state 4), A -> `held from the preview` (no second item), RT +
  stick (90 degrees), L-click -> `x axis -2.5e-07,0,-1 -> 1,0,0, position -58.01,2,12 -> -64.01,2,0 (cursor -55.01,2.75,3)` (centre on the
  cursor), X -> `catalogue follows ab_funboxA_university: size 1, style 0, found at 0/0/1` and its preview again; 24 of 804 catalogue items
  locked with every DLC pack (2 Dr Pepper promo, 1 progression `cap_pack_dwgh_dlc_test`, 21 withheld); A on `da_DannyWayBrandedDLCBillBoard`
  -> popup 0xC0 `ID_SKATEPARK_ASSET_PROGRESSION_LOCKED`, YES -> `store flow (CCF0003 / ed_prg) not available (HOST): resumed`, the movie back
  in the catalogue with the preview; `ao_DRPepperCanBalloon` -> 0xC2, OK -> resumed; `ma_otsDark03Unlock` -> `withheld (sound 0x2F2CAED4, no
  popup)`. University (`dist_university`, state 55): the preview at the leashed cursor, A, L-click -> `x axis 0.887,0,-0.462 -> 1,0,-0` (the
  heading frame), `gb_DMO_GLBL_TMobileManualPad` unlocked, `gd_DMO_GLBL_DrPepperVendingMachine (locked)` -> 0xC2 -> resumed. Every run
  `SHUTDOWN clean ... validation_messages=0`, exit 0; ctest `park_godhand_tests` passed (with db.big). Not checked visually beyond one hidden
  screenshot (the catalogue list with `Width:54.0 ft Height:4.5 ft Depth:18.0 ft` from the held preview).

### 1.5 The catalogue build's row filter, the item order and the newly-unlocked marks (2026-11-06)

Read in the IDA copy `research/private/tu3/symbols/sk83_tu3-pe-last.i64` (dump script `pe-last/dump.py` with `SKATE_NAMEREFS` /
`SKATE_DWORDS`, scanner `pe-last/scan.py`; outputs `pe-last/run1..run6`, `scan1`, `scan2`; earlier decompiles `pe-ops/run2`, `pe-cursor/run1`).
Labels: R RECOVERED, I INFERRED, P PROVISIONAL / HOST.

**Build (`82880708`, R).** 1. Every leaf of `dlc_mapping` (class `1A1DB8FD87E77DA7`, leaves of `default`, `AttribSysUtils::GetLeafCollections`)
puts each u16 of its array `481D3FE849C4D988` into the set `Cm+464` (rbtree, header `+468`, root `+476`, key u16 at node `+16`). db.big has no
leaf; each mounted pack's vault adds one (maloof 5, megacompound 10, player1 12, create 15, play 17 in the user's data). 2. Categories: the
`fe_park_categories` collections (class `7CAD7CEE`) whose bool `24F106C93466A143` is set are the supers, sorted by `8287FD60` = signed
`EBF090FD5D04A1C6(a) < (b)` (the `subfc / eqv / addze` idiom), each super's children sorted the same way (`Cm+144` / `Cm+160`). 3. If `Cm+140 == 0`
the static db's component groups (`82BF3628` lists every row of a group, no IsHidden test): a group named `Spawner` (case-insensitive) only sets
`Cm+208` = its first row's id; every other group goes through `828803D8`. 4. The dynamic db's groups always go through `828803D8`. 5. Empty
sub-categories, then empty supers, are erased.

**`828803D8(Cm, ComponentName, n, rows, db)` per row (R).** `828800C8` finds the (super, sub) whose sub collection's text `E110094B3121CE36`
equals the ComponentName case-insensitively (`82891E78`); none -> the whole group is skipped. For a dynamic-db row: `Cm+140 == 1` requires
`ILWModelMan::GetModel(82BF3BD8(db, row)) != null` (`dword_830854B0` = `Sk8::LivingWorld::ModelMan`, a map of the models registered by
`AddRecipe` 82BFDB28 / `AddDMOModel` 82BFDD08, the latter from `8285AC70` for streamed assets of type 0xB); any `Cm+140` other than 0 / 1
skips DMO rows. If the u64 vector `Cm+192..196` is non-empty the row's id low word must be in it and no style / size test follows (cleared to
empty by both OnLeaves 825C5EA0 / 825C8278; its filler was not found: I, a challenge's item list). Else: **`8287FEE8`** and **`8287EDB0`**, then the
style test (`Cm+248` low word == -1, `8287E980(ModelName) == -1`, or equal) and the size test (`Cm+256 == 0`, `8287EBA8 == 0`, or equal). After
each group: `eastl::sort` (`82894A70`) of the sub's vector by **`8287FAA0` = `StringNoCaseCompare(ModelName a, ModelName b) < 0`**: a sub-category
lists its items by model name (case-insensitive), not in recipe order.

**`8287FEE8(Cm, row)` (R, ASM 8287FF00..828800C4).** `DlcID` (row slot 10, `+0x28`) text -> `ConvertAToI` -> u16; non-zero and not in `Cm+464` ->
false. Then the `Unlock` text (slot 12, `+0x30`): non-empty and FNV-1 equal to the FNV-1 of the Dr Pepper promo unlock's name (`82510B18`:
class `B61E4BF443B270A5` key `DC7C9081FBACB65D`, text `942AB8AEE4B414ED` = `skatepark_unlock_drpepper_3`) -> the result is
`cntlzw(LanguageManager::mRegion) & 0x20` = `mRegion == 0`; otherwise true.
**`mRegion` (R):** `LanguageManager+0`, written only by `LanguageManager::Initialize(eRegion)` 82D08010 from the boot code 826D35F8:
`r4 = XGetGameRegion() - 0xFF; addic r3, r4, -1; subfe r30, r3, r4` = `XGetGameRegion() != 0xFF`. So `mRegion == 0` iff the console's game region
is `XC_GAME_REGION_NA_ALL` (0xFF): the Dr Pepper rows exist only on North American consoles. It is the CONSOLE's region; the user's
`default.xex` is region-free (security info at 0x98, game regions +0x178 = 0xFFFFFFFF, read 2026-11-06), so the game data cannot answer.
**`8287EDB0(id)` (R):** the row's asset list (`8287E898` -> `82C76BA8`), each id once (rbtree), every one must have a TOC entry (`8287ED10`: the
static db's TOC, else the dynamic one); an empty list passes.
**`Cm+140` (R):** written by the ctor (0) and by the world-load handler `828A2D28`: world collection attribute `0C54AD24155E3220` (low word
358494752; true in `default_skateparks`, false in `default`: the IsSkatePark flag) set -> 0, else 1, then `8287FE88` + `82880708`. `828A2A08`
(the matching unload handler, same world test) and the OnLeaves rebuild with the current `Cm+140`. So a park world lists terrain + every DMO, the
open world only DMOs (whose LW model is registered).

**Newly unlocked (R).** Records of `UnlockablesBackEndCore` (ctor 825039F0): profile set `+40` (500 x 12 bytes `{u32 category, u32 id, u8
mIsNew}`, count `+6040`), DLC set `+6044` (count `+12044`), `+36` all-unlocked byte. `Unlock` 82503C30: a new profile record gets `mIsNew = 1`, a
DLC record `0`. `82503B60` (`IsNewlyUnlocked`, a vtable slot; static callers 82882140 and the CAS `sMethod_CAC_IsPartNew` 825F4160 with
categories 5 / 6) = `+36 == 0` and the record (`FindUnlockable` profile, else DLC) exists and its byte `+8` is set. `82882140(Cm, super, sub, i)`
= the row's Unlock tag non-empty and `82503B60(dword_83067074, 7, FNV-1(tag))`. Natives: `GetItemsNewlyUnlocked` 825B5320 (one bool per item of
the current sub), `GetBottomLevelIconTabs` 825B59C8 (`"new"` when any item of the sub is newly unlocked, else the icon 82881A98 when any is
unlocked, else `"locked"`). Saved: `UnlockablesBackEnd::SaveData` 82505150 writes the byte per record ("UnlockablesBackEnd::Data" v1, SKATER.P
`0xDC90B828`), `LoadData` 82505000 re-unlocks and restores it. **Cleared:** only `82511688` (the park backend reset, called by `828A2A08` when
the world being unloaded has `0C54AD24155E3220` set): every profile record of category 7 gets `mIsNew = 0` (then `P+661 = 0`, `P+564 = 0`, the
DMO / terrain resets). The CAS twin: `FrontEndState_CaC::Shutdown` 82603358 clears categories 5 and 6. Viewing an item does not clear it.

**Port (2026-11-06).** `viewer/examples/park_editor_host.hpp` `catalogue_row_hidden(item, world mode)` (the Cm+140 mode, 8287FEE8 with
`UnlockData::dlc_ids` read by `load_unlock_data`, the region rule, 8287EDB0 through `park_budget.hpp` `park_recipe_cost` on the newest recipes'
TOC / asset lists), `game_region()` / `language_region()`, `unlock_new_query`, `UnlockState::newly`; `viewer/examples/pause_menu_host.hpp`
`catalogue_row_hidden` hook + `sort_catalogue_items` in `set_park_catalog` / `set_dropper_catalog` (sub-category = the collection's
E110094B text, the Spawner group skipped, IsHidden no longer skipped); `assets/src/pause_submenus.cpp` `GetItemsNewlyUnlocked` /
`GetBottomLevelIconTabs` "new"; `assets/src/native_unlock_save.cpp` `NativeUnlockChunk::is_new` / `clear_new`; `tools/deck_viewer/main.cpp`
(`--game-region <XGetGameRegion value>`, the hooks, the clear when a skate-park world is left).
* R: every rule above; `Cm+192` stays empty (its filler 825CD8D0 has no caller, round 8 below). I: the IsSkatePark name of
  `0C54AD24155E3220`. P / HOST: the console region (default = the Windows nation: United States, Canada, Mexico -> 0xFF, else 0x01FE;
  `--game-region` overrides); the clear runs at the port's world unload since round 8 (below; earlier: at the next world load) and the
  cleared bytes are written with the next load's profile write.
* Verified (hidden, `build-parked` Release, scratch profile): StartPark `PARK_EDITOR unlock data: 5 dlc_mapping leaves, ... DLC ids 5 10 12 15
  17`, `console region (HOST: Windows nation 242): XGetGameRegion 0x01FE (not NA)`, `801 items ..., 3 rows hidden by 828803D8, DlcID 4 not mounted
  1, Dr Pepper row outside region 0 2` (no row lacks a TOC cost; no IsHidden row), `0 newly unlocked (82882140)` (the scratch profile's category-7
  bytes are all 0); University `118 items ..., 1 rows hidden by 828803D8, Dr Pepper row outside region 0 1`. The clear on leaving a park world
  was run in round 8 (below: ParkSetup's travel).
* Port note (store flow, 2026-11-06): with this row filter no 0xC0 / 0xC1 item is reachable in the user's data any more (the only one,
  `da_DannyWayBrandedDLCBillBoard`, has DlcID 4, not mounted; the rest are withheld, or Dr Pepper outside region 0), so the YES path of 1.6
  is tested through the HOST test hook `--park-test-unmounted-dlc-rows` (skips the DlcID test only).

**Round 8 (2026-11-06, IDA copy `sk83_tu3-pe-ui8.i64`, dumps `pe-ui8/scan1`, `q1`, `q3`, `run1..run4`).**
* **8287FD60 (R)** is `eastl::quick_sort`'s comparator in 82880708 only (call sites 0x82880A60 and 0x82880BA0; .pdata is its only other
  reference): `FindCollection(fe_park_categories, a)` / `(.., b)`, `GetData(EBF090FD5D04A1C6)` (Int32; absent -> the zero word 0x830D0850),
  result = `a < b` signed. It sorts (1) the supers = `AttribSysUtils::GetCollections(7CAD7CEE)` keys whose bool `24F106C93466A143` is set, in
  that order, then (2) per super the collections whose parent key's LOW word equals the super key's low word (`*(collection+16)+24`), in the
  same enumeration order. When: every catalogue build (82880708's callers: the OnLeaves 825C5EA0 / 825C8278, 825CCA18, 825D1948, 82881428,
  82881C00, the world load 828A2D28). The user's data has distinct keys in every list (supers 10 / 20 / 30; children 100 .. 700), so the
  unstable quick_sort has one result, which the port's stable sort (`pause_menu_host.hpp` `set_park_catalog` / `set_dropper_catalog`, rows
  sorted by the Int32, parents matched by key) reproduces; no code change was needed (comment updated).
* **`Cm+192`'s filler (R):** the only code writing the vector besides the ctor 8287FB38 (both `stw 0xC0 / 0xC4`) and the two OnLeaves
  (`end = begin`) is **825CD8D0**: it copies a u64 list into `Cm+192` (828918C0), resets `Cm+56`, `Cm+64..`, `Cm+184..`, rebuilds
  (82880708) and resets the FE catalogue indices (`a1[11] / [13] / [15] = 0`, 825D0F98, 825D0EF8). It has **no caller**: no static call,
  no data reference but its .pdata entry (0x8233E9D0), and no `lis / addi` builds its address (constant scan). So the restricted list is
  always empty in retail TU3 (dead code, I: the remains of a challenge feature), as the port has it.
* **The newly-unlocked clear at the unload (port):** main.cpp clears category 7 (`NativeUnlockChunk::clear_new`) at the end of the frame
  loop when a map travel leaves a skate-park world for another world (`next_map` with another map, or a walk-in teleport into another
  world; not Play Mode / Call Skater / the Create-A-Skater set, which reload the same world in the port only) and marks the unlock chunk
  dirty; the next world load's profile write stores it (TU3: the next profile save). Verified (hidden, `build-parkvalid`, scratch profile
  `ui8_profile`): StartPark `--grant-unlock 7 skatepark_unlock_play_otl_02 --menu-screen ParkSetup --menu-input 60:right,80:right,100:select`:
  `UNLOCK_SAVE granted ... (category 7, new 1)`, `3 newly unlocked (82882140), 18 of 801 items locked`, ParkSetup A -> `PARK_SETUP travelling
  to ...DownTownSkatePark.skate`, `UNLOCK_SAVE skate park world dist_startpark_full unloaded: 1 newly-unlocked marks cleared (828A2A08 ->
  82511688)`, Downtown: `PROFILE_SAVE written`, `0 newly unlocked`; a new process in StartPark with that profile: `0 newly unlocked`, `18 of 801
  items locked` (the unlock kept, its mIsNew byte 0 in SKATER.P). `private/parks` unchanged.

### 1.6 What YES on the locked-item popups does: the store flow and its offline path (2026-11-06)

Read in the IDA copy `research/private/tu3/symbols/sk83_tu3-pe-store.i64` (dump script `pe-store/dump.py`, popup-table dump `pe-store/popups.py`
-> `pe-store/pop1/popups.txt`, displacement scan `pe-store/scan.py` -> `pe-store/scan1`; decompiles `pe-store/run1..run15`), then the
offline timing, the error code and the input rule in the copy `sk83_tu3-pe-signin.i64` (`pe-signin/dump.py`; `pe-signin/probe.py` =
vtables, data refs and a whole-image store-displacement scan -> `pe-signin/probe1..6`; decompiles `pe-signin/run1..run15`; vtables and
the FE state info table read from the mapped image `private/menu/tu3-mapped.bin`). R RECOVERED, I INFERRED, P PROVISIONAL / HOST.

| address | role | label |
|---|---|---|
| 825CAB28 / 825CAA38 (53), 825C6378 / 825C6280 (55) | 0xC0 / 0xC1 callbacks: option != 0 -> `E+52` / `S+52 = 0`; option 0 -> `E+708` / `S+90 = 0` (input off), `+52` kept, flow message 95 | R |
| 825C5980 | flow message 95 ctor (0x44 bytes, vtable 0x82301AE0 = dtor only): `+8 = 95`, `+12` offer string, `+48` 16-char tag | R |
| 8270B3D0 | `StateMainGameFlow::FilterImpl` case 95: `82700940(manager state +0x80, msg+12, msg+48)`, `TransitionToSubState(8270C850)` | R |
| 82700940 | offer -> `state+0x28`, tag -> `state+0x50`; PlasmaSystem `vt+0x18` state 11 (EA Nation logged in) -> 82700B48; else `826DF340(manager, 2)` (StateOnlineSignIn running) -> exit; else `StateOnlineSignIn::DoSignIn(1)` 826EE458, sub-state 82700AD8 | R |
| 82700B48 | purchase (online only): offer lookup (`dword_830CEBD8` vt+44, 82580DF0) -> `DLC::Manager::Push(3)` (`ContentManager::Purchase` 82582760 = `XShowMarketplaceUI(user, 1, offer)`, false at once when `XUserGetSigninState == 0`), then StateDLCFlow (manager +124) 827023B0; unknown offer -> popup `ID_COMMERCE_INVALID_OFFER_TITLE` / `_DESCRIPTION` / OK | R |
| 82700AD8 | after the sign-in: event 2 and Plasma state 11 (8245A2D0) -> 82700B48, else `FailStateUpdate` (exit on the next update) | R |
| 8270C850 | main-flow wrapper: 2 -> 8270C890 (the in-game state), 3 -> exit, 4 -> `+53 = 1` | R |
| 826EEF80 / 826EFA00 / 825DEDD8 | StateOnlineSignIn's state: Enter = popup 0x26 (0x27 without cancel; update `SetSignInStatus` 826EF6F8, timeout 30000 ms -> 826EF690) + net event 11 Connect (user index, "en_US"); Update = error handling below | R |
| 826EF690 | the 30 s timeout: not logged in -> `IsCurrentUserSignedIn(toLive) && XNetGetEthernetLinkStatus() & 1 ? ThrowError(3, 52) : ThrowError(6, 100, -1)` | R |
| 8272D378 | `EventSystemPlatform::HandleConnect`: signed in and guest -> (3, 53); age gate 8272F420 -> (5, 209, 0x100001); else the Plasma connect | R |
| 82A1B310 | `NetConnUpdate` (DirtySock): no Xbox LIVE user -> `XShowSigninUI(1, 2)` (the Guide's sign-in, a system UI); closed without one -> status `-svc` | R |
| 826D6100 | `Sk8AppMan::ThrowError(type, reason, code)` = flow message 113 `{+12 type, +16 reason, +20 code}` | R |
| 826EDE08 | the sign-in's message filter: 113 with type 1 / 3 / 4 / 5 / 6 (not 6 / 102) -> `+36 = msg`, `+40 = 1` | R |
| 82505868 | the online error popup per (type, reason, code); callback 826E5E60 (`userData->vt+32`, the error accepted) | R |
| 82A0B140 | Blaze `ConnectionManager` connect (vtable 0x82319F98 slot 5; BlazeSDK 2.11.2.2): `SetState(6)`; NetConn not `+onl` -> options `"0x45410004 silent=<true/false> peerport=N ..."`, `NetConnConnect` 82A1BCF0 when NetConn state `+336 == 1`; `conn+488` = silent | R |
| 82A1BCF0 | `NetConnConnect`: `+344 = 0`; silent (default; `"silent=false"` clears it) and no ISP (`+421 == 0`) -> return -1; else NetConn state `+336 = silent ? 4 : 2` | R |
| 82A1AAE8 | `NetConnUpdateIspStatus` (NetConn state 1, every idle): `XNetGetTitleXnAddr` flags 0 -> `~ini`, NONE -> `-ini`, TROUBLESHOOT -> `-trb`, GATEWAY / DNS -> `+isp` and `+421 = 1`, ETHERNET -> `~eth`, ... | R |
| 82A1B310 | `_NetConnUpdate` state 2 (non-silent): `+421` ? (no LIVE user (`NetConnNumXblUsers` 82A1B028 = `XUserGetSigninState == 2` count) -> `XShowSigninUI(1, 2)`; state 3 waits for a LIVE user or XN_SYS_UI(0) -> `-svc`) : after 2000 ms (`+348`) or a `-` status -> `+344 = -svc`, state 0 | R |
| 82A0B7B8 | the connection's idle (secondary vtable 0x82319FFC): state 6 and NetConn `+onl` -> states 7, 8 (server lookup); silent and not `+onl`: `+356 += dt`, `>= 0x7D0` (2000 ms) -> `SetState(3, 0x40060000)`; any `-` status in states < 7 -> `SetState(3, 0x40060000)` at once | R |
| 82A0BA68 / 829967B8 / 8299A9A8 | `SetState(new, err)`: per user index `vt+16` = 829967B8: `old = conn+4`, changed -> `conn+4 = new`, listeners' slot 1 `(conn, idx, old, new, err)` | R |
| 82739288 | Sk8 listener slot 1 (secondary vtable 0x8230EE40): error or `new < old` -> by `old`: 6 -> `ThrowError(6, 156, err)`; 7.. -> (6, 100, err) for 0x800E0000 / 0x40060000, else (3, -1, err) | R |
| 82D0A8D0 / 82D0A628 / 825EC530 | `OpenPopup` / `ClosePopup` / `UpdatePopupList`: the popups are a separate list (`mgr+112..116`) shown by FE state 29 (`FrontEndState_Popup`, `mgr+144 = 29`); the state stack is not touched | R |
| 825EC0E8 | `StateManagerFrontEnd` slot 2, the FE input dispatcher: no pending action -> popup list non-empty ? state 29 gets the key : the top state, only if `status (+16) == 3`, `+49` (active) and **`+52 == 0`**: `ReceiveInput` (slot 10), and when it returns 0 and the state info byte `0x83026094 + 24 * id` is 1 (53, 55: 1), `SetScreenInput` (its movie) | R |
| 82D09998 / 82D09480 | `UpdateOnEnter` (`state+52 = 0`, OnEnter slot 3); `SetActive` (slot 7; run by ExecutePushState (0) / ExecutePopState (1, 1) for the state under the pushed / popped one): 1 -> `+49 = 1`, `+16 = 3`, `+52 = 0`, slot 8 | R |
| 8263E930 / 8263EDE8 | XNotify listener: XN_SYS_UI 1 in game -> popup 0xF0 `ID_PAUSEMENU_GAME_PAUSED` + PauseMan push 0x15 (unless IsPaused / states 46 / 52); 0 -> that popup closed, pull. No FE state push | R |

**Sequence (R unless noted).**
1. YES on 0xC0: `E+708 = 0` (ReceiveInput 825C8D38 drops every key, Start included), `E+52` stays 1, `FlowMessage(95, "CCF0003", "ed_prg")`
   (state 55: `S+90 = 0`, "od_prg"; the phone's 0xBC 826681E0: "ph_prg"). 0xC1: offer `82882228(TM, E+104, E+112, E+120)` (the item's
   pack offer, dlc_mapping text AD4E064704B8F1A9), tag "ed_dlc" / "od_dlc". No FE state is pushed (the phone's 0xBD 826681B0 pushes FE
   state 19; the editor's popups do not).
2. 8270B3D0 case 95 runs 82700940 on the store state; StateMainGameFlow waits in 8270C850.
3. EA Nation logged in -> the marketplace purchase (82700B48). Otherwise, always on an offline console: `DoSignIn(1)`.
4. Sign-in Enter (826EEF80 event 0): stopwatch, `+700 = 1`, 826EFA00 -> `ClosePopupAndScreen` (pops a state only when FE state 44
   `NucleusAccountCreation` or 3 `TOS` is stacked: not here) and popup **0x26** (`+715` = DoSignIn's allowCancel 1; 0x27 without):
   title `ID_EANATION` "EA Nation", text `ID_ONLINE_SIGNING_IN` "Connecting to EA Nation...", no option, cancellable (the movie shows
   "B Cancel"), update callback `SetSignInStatus` 826EF6F8 (Plasma state 6..8 / 10 rewrite the text to `ID_ONLINE_LOGGING_IN`; offline it
   stays), 30000 ms timeout 826EF690. Then net event 11 (Connect, user index, "en_US") -> HandleConnect 8272D378 (a local non-guest profile
   passes; the age gate 8272F420 returns 0 when `NetConnStatus('xnfo')` fails) -> the Plasma connect -> Blaze 82A0B140 (state 6).
5. **No network** (no gateway / DNS, so NetConn never reports `+isp`): silent connect -> NetConnConnect returns -1 and 82A0B7B8 gives up
   after 2000 ms (at once if XNet reports NONE / TROUBLESHOOT); non-silent -> NetConn state 2 gives `-svc` after 2000 ms and 82A0B7B8 fails at
   once. Either way, ~2 s after the connect: `SetState(3, 0x40060000)` from state 6 -> 82739288 -> **`ThrowError(6, 156, 0x40060000)`** ->
   flow message 113 -> 826EDE08 (`+36`, `+40 = 1`, loading tag off). The 30 s timeout is not reached. **No Xbox Guide sign-in:**
   `XShowSigninUI(1, XSSUI_FLAGS_SHOWONLYONLINEENABLED)` exists only in NetConn state 2 with `+isp`, i.e. a console WITH a network and no
   LIVE profile, and only for a non-silent connect (I: the Plasma connect's silent flag, InputEvent_Connect `+4 = 0`, was not traced to
   82A0B140's third argument).
6. Sign-in Update (826EEF80 event 1): `+40` -> `+701` (Reset 826EE320: the active AppModule's type == 3; I: not in a single-player park;
   set -> exit without a popup) clear -> `ClosePopupAndScreen` (0x26 closed),
   `+42 = 1` (later 113 messages ignored); not cancelled, `+714 = 0` -> `82505868(BE, 6, 156, 0x40060000, state, 826E5E60)`: 82505E54
   `IsCurrentUserSignedIn(toLive)` ? (link ? 0x7E `ID_ONLINE_SIGNIN_FAILED_EA_SERVER` : 0x50) : **0x83** `ID_EANATION` /
   `ID_ONLINE_INVALID_GAMERTAG` "You need to be signed into Xbox LIVE to access Xbox LIVE game play features." / `ID_COMMON_OK`.
   (CORRECTED 2026-11-06: the earlier 0x55 came from the 30 s timeout's (6, 100), 82505868 'd' -> 0x55 without LIVE; that timeout only
   fires while 0x26 is still up, i.e. never on this path.) The other 113 throwers, 82738E08 (6, 100) / 82738EA0 (3, 51), are Plasma's
   Blaze state handlers (login failure / disconnect); I: neither runs for a connect that never reached Blaze state 9.
7. OK -> 826E5E60 -> the sign-in exits (type != 5); OnLeaveState 826EE590 (loading tag off, its popups closed, PauseMan pull 0xE; Enter
   826EE518 pushed it).
8. 82700AD8 event 2, not logged in -> `FailStateUpdate` -> the store state exits -> 8270C850 event 2 -> StateMainGameFlow in 8270C890
   (events 0 / 1: presence, game invites; no FE call). The FE stack is untouched: the editor (53 / 55) is still on top, in the same mode
   (the catalogue items list, the locked item highlighted; its OnUpdate keeps running, `status == 3`).
9. **Input rule (R).** Two gates stay closed: `E+52 = 1` (set by 825CAC18 when it opened 0xC0, kept by YES) and `E+708 = 0`. 825EC0E8 skips
   a top state whose `+52 != 0`: neither ReceiveInput nor SetScreenInput, so no key reaches the editor or its movie (Start, Back and B
   included; the HUD path 825EBFF8 needs the in-game state 0 on top). Writers, from a whole-image scan of byte stores at `0x2C4` / `0x5A` and
   the FE base: `E+708 = 1` only in OnEnter 825C79E0 (825C7A24), slot 8 825C79D0 (via SetActive(1)), screen loaded 825C8CA8 (slot 33) and
   825CE510 (quick menu leave, through the state table `+212`); `= 0` in 825C9F88 (quick menu push) and the YES callbacks. `S+90 = 1` only in
   OnEnter 825C5AF8 and 825C6168 (state 55 has no slot 8). `+52 = 0`: UpdateOnEnter 82D09998, SetActive(1) 82D09480, 825C8CA8 / 825C6168,
   the popups' other options (825CABEC / 825CAB14 / 825CAC0C / 825C6280 / 825C6378), OnLeave 825C8410. Every one needs an FE push / pop over
   53 / 55, re-entering it or reloading its screen; on this path the popups (list), StateOnlineSignIn (a flow state), 8270C890, the Guide
   (popup 0xF0) and a pulled controller (popup) do none of these. So the retail editor stays on screen without input after the offline store
   flow until something outside it rebuilds the FE stack (I: a profile sign-out's main-menu return); the player cannot leave it.
* Cancel (B on 0x26): the popup calls `CancelPopupCallback` 826EF678 with -1 -> `CancelSignIn` 826EE4B0 (`+702 == 0`, `+700`, `+712 == 0`):
  `+712 = 1`, `+40 = 1`, PostEvent 12; the next update closes 0x26 and opens **0x2A** `ID_ONLINE_SIGNIN_CANCELLED` "You have canceled the
  sign in to EA Nation, please sign in to access online features." / OK (0x9B when `+713`, `+824` -> vt+32), callback 826E5E60. 826EDE08
  drops every later type-6 error (`+712`) and all 113s once `+42` is set. Then steps 7-9 (same input rule). R.

**Port (2026-11-06, updated the same day).** `assets/include/skate3/assets/pause_submenus.hpp` / `assets/src/pause_submenus.cpp`:
`PopupWait` (cancellable B -> `cancelled`, `elapsed` after `after_ms`), `ChoicePopup` (A does nothing without options), the EA Nation rows
0x26 / 0x2A / 0x4A / 0x50 / 0x55 / 0x7E / 0x83 of `ParkEditModel::popup_template`, `store_flow_offline_popup(live, link)` = the (6, 156)
answer (0x83 without LIVE), `store_flow_timeout_popup` = the (6, 100) answer (0x55; not reached), `locked_popup_choice(id, option)` (the
callbacks' field writes), `ParkEditModel::fe_paused` (`E+52` / `S+52`, set where the locked popups open, cleared by a fresh OnEnter and the
other options) and `input_on` (`E+708` / `S+90`, cleared by YES, set by a fresh OnEnter); `ObjectDropperScreen::on_input` drops every key
while either gate is closed (log `PARK_EDITOR key N dropped: E+52 = 1 (825EC0E8 ...)`). `viewer/examples/park_editor_host.hpp`:
`PopupHook` carries a `PopupWait`; `show_locked_popup(id, hook, spawner, model)`: YES -> 0x26 (B cancels, `kBlazeNoAddressMs` = 2000 ms) ->
the error popup 0x83, or B -> 0x2A; OK -> the exit log, no input. `viewer/examples/pause_menu_host.hpp` `show_park_popup(..., PopupWait)`
(cancellable popups, the per-frame `elapsed` timer); `viewer/examples/world_spawner_host.hpp` `popup` forwards it (state 55 shares
`show_locked_popup`); `tools/deck_viewer/main.cpp` (the editor's popup hook and `make_sim(..., &menu->park_edit())`). HOST test hook
`--park-test-unmounted-dlc-rows` (`park_editor::test_unmounted_dlc_rows`).
* Which error comes first, from the timers and states (2026-11-07, entry_exit.md 5.17, IDA copy `sk83_tu3-pe-phys10.i64`, R): the
  connect's silent flag (82A0B140's a3) does not matter. NetConn's state (+336) is 1 at every Blaze connect: NetConnStartup 82A1B8E0
  (PlasmaSystemPlatform::InitDirtySock 8272C8B8, at boot) and NetConnDisconnect 82A1BE18 (82A0B140 runs it before every later connect,
  +529) both write 1, so 82A0B140 always reaches NetConnConnect 82A1BCF0. Silent: no ISP -> -1, NetConn stays in state 1, and 82A0B7B8's
  own +356 timer gives SetState(3, 0x40060000) at 2000 ms; non-silent: NetConn state 2, _NetConnUpdate 82A1B310 posts '-svc' after 2000 ms
  (+348) and 82A0B7B8 fails on the '-' status at once; a '-' XNet status (NONE / TROUBLESHOOT) fails at once. So (6, 156, 0x40060000)
  reaches the sign-in at most ~2 s after the connect, 0x26 closes on its next update, and 82505868 opens 0x83; 826EF690 (30 s on 0x26,
  (6, 100) -> 0x55) is never reached. The chain into Blaze: HandleConnect 8272D378 -> 8273B748 = IPlasmaSystem vt+0xC(event +4, event +8)
  (virtual; I: it reaches 82A0B140 without a wait); the age gate 8272F420 returns 0 when NetConnStatus('xnfo') fails. The input rule
  stands: the E+708 (0x2C4) writers found by a whole-image byte-store scan are the ones of step 9 (825C79D4, 825C7A24, 825C8CCC, 825CE510 set;
  825C9F88, 825CAA38, 825CAB28 clear), none on this path.
* R: steps 1-9, the templates, the 2000 ms, the cancel path and the input rule, the first error (above). I: the AppModule test of step 6,
  the Plasma connect reaching the Blaze connect at once, no other 113 thrower before the sign-in's update. HOST: the port stands for a console
  without a network and without LIVE (no Guide sign-in, `store_flow_offline_popup(false, false)`); the popups replace the editor's movie
  (the port's FE stack shows one screen), which reopens after OK and resumes `E+68` / `S+60` (TU3 never hid it) but keeps both gates
  closed, as TU3 does: the editor has no input until the port re-enters FE state 53 / 55 (no PROVISIONAL resume any more).
* Verified 2026-11-06 (hidden, `build-parked` Release `skate3_deck_viewer.exe` 16:42:41, newer than every edited file; a concurrent
  MSBuild of the same project was running, and this session's `MSBuild skate3_deck_viewer.vcxproj /p:Configuration=Release /m` then ended
  with exit 0, warnings as errors; the new log lines are in the binary), scratch profile, StartPark
  `dist_startpark_full`, `--menu-screen ObjectDropper --park-test-unmounted-dlc-rows --menu-input
  "60:option,75:tab_next,90:select,100:down,...,125:down,140:select,180:select,..."`; logs / shots in the session scratchpad
  `signin1..5.log`, `signin1..4.png`): YES at frame 180 -> `E+708 = 0, flow message 95 (CCF0003 / ed_prg) ... popup 0x26`, `PARK_POPUP
  ID_ONLINE_SIGNING_IN (B cancels)` at ~182, on screen "Connecting to EA Nation..." with "B Cancel" (signin1.png; Y and down on it do
  nothing); after frame 290 (~302 = 182 + 120 frames of 1/60 s) `no network address after 2000 ms (82A0B7B8) ... ThrowError(6, 156,
  0x40060000); 826EEF80 closes 0x26 -> 82505868 popup 0x83`, on screen "You need to be signed into Xbox LIVE to access Xbox LIVE game play
  features." / A Continue (signin2.png); A at 330 -> `OK -> 826E5E60, sign-in exited ... no FE state popped: E+52 = 1, E+708 = 0`, the
  movie back on the Branding items list with the locked billboard highlighted and its preview spinning (signin3.png), then down / A / B / X
  -> `PARK_EDITOR key 13 / 2 / 3 / 5 dropped: E+52 = 1 (825EC0E8 skips the state and its movie)`. B at 220 on 0x26 -> `CancelPopupCallback
  ... popup 0x2A`, "You have canceled the sign in to EA Nation, please sign in to access online features." (signin4.png), no 2 s failure
  after it. NO on 0xC0 (down, A) -> the editor back with input: down -> `preview db_BrandedPadStreet_sm_University` (signin5.log). Every run
  `SHUTDOWN clean ... validation_messages=0`, exit 0. Not run: state 55 (no locked DMO reachable in the user's data), 0xC1, the 0x2A path's
  OK (same exit code as 0x83's).
* Earlier run (superseded): the 2026-11-06 morning port (0x55, editor resumed PROVISIONAL), hidden `build-parked`, `--menu-screen ObjectDropper
  --park-test-unmounted-dlc-rows`; logs / shots in the session scratchpad `store6.log` / `store6.png`, `store7.log` / `store7.png`): X, RT,
  A, 6 x down -> `preview da_DannyWayBrandedDLCBillBoard (locked)`, A -> popup 0xC0, YES -> `flow message 95 (CCF0003 / ed_prg) ...
  StateOnlineSignIn::DoSignIn`, `sign-in error (6, 100) -> 82505868 popup 0x55 ID_ONLINE_DISCONNECT_FROM_XBL_SP`, `FE ObjectDropper held: a
  queued popup opens first`, the retail popup on screen ("You have lost your connection to Xbox LIVE ... in order to use online features.",
  A Continue); OK -> `editor resumed (PROVISIONAL)`, the movie back on the Branding items list with the locked item's preview, down ->
  `preview db_BrandedPadStreet_sm_University` (input live). Both runs `SHUTDOWN clean ... validation_messages=0`, exit 0. Not run: state 55
  (no locked DMO in the user's data outside region 0; the spawner shares `show_locked_popup` and the held-dropper rule), the popup title
  (the sk8popup movie shows no title line in either shot), 0xC1 (every pack is mounted, so nothing is offered).

### 1.7 G+5965: the Feng Shui bars' catalogue item (round 8, R)
* G+5965 = the Feng Shui block (`G+0x16F0`, 0x8288F1B8's `a1`) `+0x5D`, next to the warning byte `+0x5C` (G+5964). Writers (displacement
  scan, `pe-ui8/scan1`): only `stb` from the FE: 825CC4F8 (SetMode 2: 1 at 0x825CC80C with G+5864 = 1; leaving 2: 0 at 0x825CC5C0 with
  G+5864 = 0) and its inlined copies of the leave-catalogue block (825C84A8, 825C9818 x2, 825CAC18, 825CB440, 825CBB18 x2, 825CF360 x3:
  0 together with G+5864), state 55's 825C7480 (1 entering 2 at 0x825C76AC, 0 leaving at 0x825C7530; no G+5864), the ctor 0x8288B2E8 (0).
  Its only reader (displacement 0x5D on the block, `pe-ui8/q1`): **0x8288F048**, the candidate list of the bar refresh 0x8288F1B8:
  * set: the list = { `Cm+32` } when `Cm+32 != 0` and `8287F178()` (its model set streamed); `Cm+32` (u64) is written only by 825D1480
    RefreshItem (the item queued for streaming) and never cleared, so it is the last item browsed, also while the sub-category list is open;
  * clear: when G is active (`G+6013`) and holds (`C+0`): `8288D840(G, list, 0, 0)` (the held records) and each record's u64 at `+64` whose
    byte `+104` is set (the "new" records; I).
  So in the catalogue the bars' translucent "new" part is the browsed catalogue item's cost; outside it, the held new items'.
* Port: `GodHand::set_catalogue_budget` / `catalogue_budget` (G+5965), the Sim hook `set_catalogue_budget` called by
  `ParkEditModel::set_fe_mode` / `set_spawner_mode` exactly where TU3 writes it, `ParkEditModel::stream_asset` (Cm+32, set by `refresh_item`),
  `park_editor::tick_budget(stream_asset)` (main.cpp's state-53 bar block; a log line per recompute). I: 8287F178 is true at once (the port's
  models load synchronously); "new" = the host's `fresh` items. State 55 (round 9): `world_spawner::make_sim` sets the same Sim hook (825C7480
  writes G+5965 at 0x825C76AC / 0x825C7530, already called by `set_spawner_mode`), and `world_spawner::tick`'s bar block takes 0x8288F048's
  list: G+5965 set -> `{ stream_asset }` (the catalogue's `dmo:` item); clear -> while the GodHand is active and holds, the held items that are
  new (`fresh` without a picked-up record: a catalogue spawn or a clone, I); one `WORLD_SPAWNER Feng Shui bars` log line per recompute.
* Verified (hidden, StartPark, `60:option,80:select,100:select`): entering the catalogue `candidates G+5965: the catalogue item (0)` (no
  RefreshItem yet: empty), the items list `terrain 0.46916 + 0.00966 ... the catalogue item 0x2c70170700030295 (1)`, A (manipulate, G+5965 = 0)
  `terrain 0.46916 + 0.00966 ... the held new items (1)`. Round 9 (hidden, `build-parkvalid`, University `dist_university`, `--menu-screen
  ObjectDropper --menu-input 400:option,430:select`): free cam `props 0.0425532 + 0, candidates the held new items (0)` (the profile's 2
  restored world objects), X (catalogue) `props 0.0425532 + 0.0212766, candidates G+5965: the catalogue item dmo:ab_DMO_GLBL_ConstructionBarrier
  (1)`, A (manipulate) `props 0.0425532 + 0.0212766, candidates the held new items (1)`; the 53 lines above unchanged.

---

## 2. Feng Shui bars

### 2.1 Where the four floats reach the screen: RECOVERED (native custom control, not ActionScript)

* The movie has **no variable/native for the bar values**. `objectdropper.apt` contains two APT *custom controls* (the strings `FungShui` and `FungShuiDynamic`, one each in the .apt file; `mcTerrainBar` / `mcSmackableBar` are their placeholder clips). The engine registers them in `0x825D3D00` (hashes of the strings, `h = 33*h + c` from -1, stored in `dword_83067210` = "FungShui", `dword_83067218` = "FungShuiDynamic"), and `Sk8::FE::AptRenderingIntegration::CustomControlRender` (0x825D4828) dispatches on `szType` hash: either -> `sub_825119C8(width = rect(+64), height = rect(+68), flag)` with flag 0 for `FungShui` (terrain bar), 1 for `FungShuiDynamic` (smackable bar), using the clip's own rendering-unit rectangle and `AptRenderingIntegration::VertexMatrix` (so the bar fills the placeholder clip).
* `0x825119C8(w, h, flag)` draws two quads with `Draw_QuadList` (render states: rasterizer `dword_83067B4C`, blend `dword_83068094`, depth `dword_83068280`; drawn only when `flag != 0 || (a global render byte != 0)`):

| flag | value A (fill) | value B (extension) | fill colour | extension colour |
|---|---|---|---|---|
| 0 terrain | `G+0x173C` | `G+0x1740` | (0, 1, 1, 1) (`0x8232FA60`) | (0, 1, 1, 0.4) (`0x8232FA50`) |
| 1 smackable | `G+0x1744` | `G+0x1748` | (0, 1, 0, 1) (`0x8232F980`) | (0, 1, 0, 0.4) (`0x8232FA40`) |

  Quad 1: x 0 .. `A*w`, y 0 .. `h`. If **A >= 0.75** (float 0x821814A0) the fill colour's first three lanes become (1, 1, 0) (yellow); if **A >= 0.9** (float `0x820997B8` = 0.899999976) they become (1, 0, 0) (red); alpha is unchanged (lane order assumed RGBA; the lanes are the first three of the 4-float constants). Quad 2 (only if B > 0): x `A*w` .. `(A+B)*w`, same y, translucent colour. No clamping (a value > 1 draws past the clip).
* `G+0x174C` (warning byte) writer: **`0x8288F1B8` itself** (`stb` through the block pointer: block base = `G+0x16F0`, `block+0x5C`), run every GodHand tick under the critical section when `G+6014 != 0`; it is NOT a plain store to 0x174C which is why earlier greps found only the ctor (0x8288B2E8 zeroes 0x173C..0x174C).
* Readers of the four floats: only `0x825119C8` (bars) and `0x825C84A8` (FE tick, R 0x825C8C58..0x825C8C9C: `if (G+0x173C > 0.9 (float 0x820997B8) && 0x82516C18(P1))` -> `0x8274A590(0x58A8DCE7FF78CDFF)`, every update while it holds). **0x8274A590 is not a sound (corrected 2026-11-06, round 8):** it finds the Attrib collection of class `achievements` (`9CB9012080F727B9`) with that key (`park_beautification`, db.big); when its bool `CE07C47E53576879` (`8272B558`) is 1 (db.big: true) it reads the UInt32 `id` (`4042D2F96C4E4B8C`, `8274A3F0`; db.big: 3) and calls `SystemHub->GetAchievementSystem()` (vt+0x24) `->GrantAchievement(id, 0)` (vt+4): the Xbox LIVE achievement (18 other call sites grant the others). `0x82516C18` = the current park record `P1+592` (64-bit loads): `+0` (online id) `== -1` -> true; `+24` (last editor id) `== 0` -> true; else `+24 == 82742E30()` (the first signed-in user's `+20`, a u32 compared with `cmpd`); every editor action writes `-1` to `+0`, so an edited park always qualifies. The state-55 OnUpdate 825C6058 has no such call. Port (round 8): `park_editor::achievement_tick` (main.cpp's state-53 bar block), `load_park_achievement` (db.big), `own_park` (`park.record`); HOST: the port has no LIVE achievement system, the grant is logged once per process; no local user id (0). `IsFengShuiShowingWarning` reads `G+0x174C` for the movie (blink / `ID_SKATEPARK_OBJECTLIMIT_WARNING`).

### 2.2 Bar values (re-derived from the decompile + ASM of 0x8288F1B8; matches operations.md section 6)

Block fields (relative to `G+0x16F0`): S1 words `+0x00..0x1C`, S2 words `+0x20..0x30`, S3 words `+0x34..0x48`, bars `+0x4C,+0x50,+0x54,+0x58`, warn `+0x5C`.
* S1 (0x8288E430): `S1[0] = attr 957B82DDC172BA97 << 20`, `S1[1] = attr D66A899E3366601D << 20` (world collection, via `sGameInfo.worldFile[32]`, 0x8288E328; defaults 31457280 / 104857600 when 0). Per-world MB values (RECOVERED, vault): default_skateparks 22 / 75, MegaPark 21 / 68, StartPark 25 / 80, Downtown 21 / 68, Industrial 25 / 85 (Backlot DLC 75 for the second; the others inherit). `S1[2],S1[3]` = sum of TOC (main-memory, vram) of **all models currently in the park** (the model set `Cm[5]` tree, `0x8287F360`, each id expanded to its arena asset ids by `0x8287E898` -> `0x82C76BA8` and looked up with `0x8287ED10`); `S1[4],[5]` = TOC sum of the **selection's terrain models not already loaded**; `S1[6],[7]` = same for DMO models (`0x8287F438`, skips ids already in the set).
* `E8C8 = max(S1[2]/S1[0], S1[3]/S1[1])` (existing memory), `E860 = max(S1[4]/S1[0], S1[5]/S1[1])` (new terrain), `E930 = max(S1[6]/S1[0], S1[7]/S1[1])` (new DMO). Floats converted from signed ints.
* S2 (0x8288EA18): `[0] = 47`, `[1]` existing DMOs (`DmoSim+0x1908`), `[2]` DMOs in the selection, `[3] = 48`, `[4]` movable DMOs + `[1]`. S3 (0x8288EBE8): `[0] = 200000` triangles, `[1]` existing total (`T+0x3B50`), `[2]` selection triangle cost (`0x82867638`/`0x82865828`), `[3] = 748` pieces, `[4]` existing piece count (`T+0x3B54`), `[5]` terrain items in the selection.
* Bars (fsel chains verified in the ASM): `bar4C = max(E8C8, S3[1]/S3[0], S3[4]/S3[3])`; `bar50 = max(E860, S3[2]/S3[0], S3[5]/S3[3])`; `bar54 = max(E8C8, S2[1]/S2[0], S2[4]/S2[3])`; `bar58 = max(E930, S2[2]/S2[0], S2[2]/S2[3])`. Warning byte `= (bar4C + bar50 > 0.75) || (bar54 + bar58 > 0.75)` (0.75 = 0x821814A0). The terrain bar is 4C + 50, the smackable bar 54 + 58 (so "existing" fill + "new" translucent extension).
* CanPlace (0x8288EF58) is unchanged from operations.md (the three `<= 1.0` tests E998/EB40/ED40 using the same ratios).

### 2.3 Memory-cost table (S1): RECOVERED

* Source = the **`.toc` next to each recipe database**, loaded by `0x82BF44F0` (`"%scontent/recipe/%s/%s"` with prefix `data\`, extension replaced by `.toc`; folder `data/content/recipe/static` + `static_db`, `.../dynamic` + `dynamic_db`, called from `0x82881428` states 2..4). Retail files in `content/parkassets.big`: `data/content/recipe/static/static_db_xbfdba595_000.toc` (14192 bytes) and `.../dynamic/dynamic_db_x946ad45d_000.toc` (6320 bytes); DLC packages carry their own cumulative `_005.._017.toc`. The sibling `.txt` is the human-readable build report ("XBOX2 Asset ID 0x...", `MainMem n GFXMem n`) the TOC was generated from.
* Format (big-endian): `char[4] "STOC"`, `u32 version = 1`, `u32 count` (static 886, dynamic 394), `u32 0`, then `count` x 16-byte entries `{u64 assetId, u32 mainMemoryBytes, u32 gfxMemoryBytes}` from file offset 16 (`0x82BF3978`: `db+48 = count`, `db+52 = toc+16`). Entries are **not sorted**; `0x82BF3B68` does a linear scan comparing only the LOW 32 bits of the id. Example: `0x2C701707000304EB` -> 8860 main / 2812 gfx; static totals 10603904 / 36587664, dynamic 1876092 / 18982196. IDs are arena ids of models (`0x2C701707_xxxxxxxx`) and of their textures (e.g. `0x2F839DFB5F82C2F1` -> 568 / 196608); a recipe expands to its list through `0x82C76BA8(recipe key, ModelName, ComponentName)` (INFERRED that the list is the model arena plus its dependent texture arenas; the function body was not walked to the schema table).

---

## 3. Providers' picking: RECOVERED

* Each tick with nothing held (`0x82887B78`): `best = FLT_MAX` (lfs 0x8206D108 = 0x7F7FFFFF; the IDA name `__real_4e6e6b28` = 1e9 is a stale symbol from another build). For provider i = 0 (DMO), 1 (terrain), 2 (group) in that order, skipping bits set in `C+512`: `hit = provider.vt+28(origin = camera eye, dir = camera forward, len = editor_cursor E1CD8EB7B8E57904 = 200.0, radius = 1E93420AA852ED21 = 0.35, &dist)`; provider writes `dist = hitFraction * len` only on a hit. A hit replaces the current best **iff `dist < best`** (strict `fcmpu; bge`): the previous best item is released through its own provider `vt+32`. So the nearest hit wins and a tie goes to the earlier provider (object, then terrain). The winner becomes `C+8` when group-select (`C+14`) else `C+4`, then `item.vt+76(C+12 != 0)` highlights it. The group provider's `vt+28` is a no-op (dummy), it never picks.
* Geometry: **a swept sphere of radius 0.35 m (cast of 200 m) against the collision world**, not bounds, not a grid.
  * DMO provider `0x82882BC8`: world collision manager `vt+60(1, 3, 1)` (query object kind 3), `vt+28(origin, origin+dir*len, ..., -1, 3, 0, 0, radius)`; the hit's `+104` (user data) -> `LWEntityMan<Prop>::GetEntity` -> `GetDynamicObject_2`; must be a prop with `vt+124 == 0` (editable) and a valid asset id. Returns `Editor::SelectableObject`.
  * Terrain provider `0x8287C260`: same call with query kind **9** and extra arg **4**; the hit's `+104` is the **Terrain Piece (288-byte) object** itself, wrapped as `SelectableTerrain` (0x48 bytes, `+8` = piece, `+4 = 1`). The pieces are in the collision world because `AddPiece` (0x828662B8, for committed pieces) calls the collision-object manager `(FaceAnimDatabaseManager-slot vt+32)->vt+4(modelAsset, matrix, userdata = piece, flags)`: the piece's **own model collision mesh** (the RX2 ClusteredMesh, not the fused one) is the pick target. Flags = `1` if recipe AllowCollision (slot 3) is neither 0 nor 0xFF, else `8` if the recipe has no dynamic locator (`0x828667C8 == -1`); `|2` if IgnoreFuser (slot 4) set or it has a locator. Held / uncommitted pieces are not in the world and cannot be picked.
  * Query kind meaning (3 / 9 / 4) INFERRED (layer ids of the collision query).
* Camera used: `GodHand+5808` eye / `+5792` forward, i.e. through the screen centre (the cursor).

---

## 4. Group selection: RECOVERED (no octree, no growing box)

* Group select is **explicit membership**: the FE group-select state (`0x825C84A8`, sub-state `+68 == 3`; `FEstate+732`: 1 = add mode, 2 = remove mode) uses the normal pick. While `C+14 = 1` picks go to `C+8` (hover). Button event with mask 0x10000 (add): `0x82887D50(cursor, C+8)` = `0x8287A750(group = C+4, item)`: returns **0 added** (item vt+76 highlight set), **1 already a member** (same kind `vt+48` and same id `vt+84`), **2 rejected, too far**, **3 group full** (`count == capacity`); on code 3 the popup `ID_SKATEPARK_GROUPSELECTFULL` (`0x825C8F10`) and the state resets; `C+8` is cleared (`0x82889E38`) unless 0. Mask 0x20000 (remove): `0x8287AA70` finds the member -> `vt+76(0)` and removes it (provider `vt+32`), erasing the 80-byte entry.
* Distance rule (`0x8287A750` ASM at 0x8287A86C..A8C4): group reference point = group `vt+12` (its position); box = point +- **70.0 m** on each axis (`0x8287B0A8`, constant 70.0); the item's bounds (`vt+24`: min, max vec4) must **overlap** that cube (no separating axis on x, y, z), otherwise 2. Empty group: always accepted and the item's matrix becomes the group frame.
* Group item: object from a pool (`provider+18992` free list; `0x82879298` Create pops one, `0x8287B6E0` resets it). Entry = 80 bytes `{item*, relative matrix (4 vec4)}` at group `+16..+20`; frame matrix `group+4032..4095` (copy at `+4096..`), `group+4160` pivot, flags `+6224..6232`, snap point caches `+4176.. (256 entries)` and `+5200..` from `0x8287AF80` (per-member `vt+52/+56` points and `vt+60/+64` snap lists, max 0x100 each). Capacity: entries live between `+32` and the frame at `+4032` = 4000 bytes = **50 entries (INFERRED from the layout; the inline-vector size constant was not read)**.
* Begin (`0x82889548` case 1 / `0x82889EA8`): `C+14 = 1`; the held item (if any) is dropped (`0x82889D08`), the matrix = held item matrix or identity with position `C+96`; creates a white (`xcore::tRGBA::kWhite`) group item via `provider[2].vt+24(assetId = -1, matrix, white, 1, 0)` as the new `C+4`; the previous hover item (if any) is added to it with `0x82887D50`. With a pre-selected list the list is turned into a group via provider vt+84 and highlighted `vt+76(1)`.
* End/apply (case 2): `C+14 = 0`; clears hover items; the member list becomes the held item: kind = the single member's kind when one record, else **2 (group)**; `provider[kind].vt+20(list, count, matrix)` and cursor placed with `0x82887F38`.
* Group frame when held/moved: members keep their matrix relative to the group frame; every move/rotate edits the group's world matrix; commit (`0x828796E0`, provider vt+52) composes for each member `world = relative * groupMatrix` (rows `v14[-2],[-1],[0],[1]` times the 4 vec4 of the group matrix), `OrthoNormalizeRotation`, and calls the member's own provider `vt+52(item, matrix)`; the test (`0x82879838`, vt+56) runs every member's provider `vt+60` with its composed matrix and **ANDs** the results (all must pass), using the overlap-query context `0x82878BF8/C80/D58`. `0x82879CC0` (vt+68) clones a group (pool item, copies frame + entries) for the snap-from list; `0x82879EB0` (vt+76) builds the snap-to list by asking each member's provider `vt+76`, then writes the group matrix into the result at `+16..+79`.
* The "octree" (`tOctreeInfo`) seen in 0x82879EB0 is the **snap** structure, not selection.

---

## 5. Park volumes: RECOVERED

* World collection (`sGameInfo.worldFile[28]`) attribute **`95C47ACE54C98A6D`** (type `Sk8::Challenge::tTriggerVolumeInstanceID`, count via `0x825C5910`): 16-byte entries `{u64 handle (0x000227F1_00000000: 141297 in the high word, an index/pointer), u64 triggerVolumeId}`. The editor entry `0x825C79E0` reads the **second u64** (`Data+8`) of each entry into a vector of `assman::cAssetID` (capacity 32) and passes it to `GodHand::Enter` (`0x8288B708`) -> `0x82885B30`.
* `0x82885B30`: for each id: find in the loaded-trigger map (`TransitionMan+...` tree), `cAssetRegistry::GetRegAsset`, `tTriggerInstance* = asset+12`; `ComputerTriggerVolumeRadius` (half extents) and `ComputeTriggerVolumeTransform` (Matrix44Affine: axes + centre); one **80-byte box** per volume = 4 x vec4 (matrix) + vec4 half-extent (vector `VolumeLineBatch` `GodHand+32`, list `+48..+52`, `fixed_vector<VD_BoxInfo,80>`). If the list is empty all positions are accepted.
* Inside test `0x82885C90(vol list, p, margin)`: local = transpose(rotation) * (p - centre) (the matrix rows are the axes); inside iff `|local.xyz| <= halfExtent` per axis (`vcmpgefp` on `abs` via `vandc` of the sign mask; margin vec added to p: 0.0001 from `0x82887F38`). Nearest valid point `0x82885E80`.
* Data: the trigger volumes are authored boxes named `Object_Boundary_Volume*` in `content/missions.big`, folder `data/content/missions/<Xxxx>_skpk_Park_Volumes/cSim_Global.xsf` (arena type 0x00EB0019, group name = world attr `A9AD0071A6ADCC33`), already decoded in `private/mission-data/triggers.json` (`shape.center`, `shape.axes`, `shape.half_extents`; e.g. id `2c70170600250715`). Volume ids per world (RECOVERED from the vault + triggers.json):
  * MegaPark (`Mega_skpk_Park_Volumes`, 6): 2c70170600250715 centre (142.96, 21.96, -88.59) half (108.08, 21.81, 31.52); ...0bad (143.43, 21.96, -88.68) half (92.72, 21.81, 47.91); ...0bae (50.27, 21.96, -121.34) (11.71, 21.81, 10.07); ...0baf (49.82, 21.96, -56.08) (11.71, 21.81, 10.05); ...0bb0 (236.20, 21.96, -55.68) (11.06, 21.81, 10.01); ...0bb1 (235.69, 21.96, -121.22) (11.60, 21.81, 10.13).
  * StartPark (`Strt_skpk_Park_Volumes`, 1): 2c7017060025070f centre (-64.01, 9.32, -11.00) half (60.00, 9.33, 39.00).
  * Downtown (`Dntn_skpk_Park_Volumes`, 13): ...0883 (64.04, 10.00, -68.61) half (68.01, 10.00, 56.89), ...0dc5 .. ...0dd0 (12 smaller boxes along the edges; full list from triggers.json).
  * Industrial (`Indu_skpk_Park_Volumes`, 6): 2c70170600250711 (-66.99, 19.50, -8.21) half (63.00, 4.18, 42.00), 2c70170600400070..0074 (five boxes y centre ~11.84, half y 11.84, x 8.9..54).
  * DLC worlds carry the same attribute in their DLC db (Zen 40 volumes `ZenParkVolumes`, Back Lot 5 `BackLotParkDLC_ParkVolumes`, Night Downtown 13 `Dntn_skpk_night_Park_Volumes`); their trigger data are in the DLC package streams (`private/mission-data/dlc/<pkg>/triggers.json`), not re-listed here. The `default_skateparks` collection has an empty list (any position valid).
  * All base boxes have identity rotation (axis aligned); half extents = (AABB size)/2 and the y centre already includes the ground offset (the box spans y 0.16 .. 43.8 for MegaPark).

---

## 6. Cursor visuals and selection colours

### 6.1 Cursor: RECOVERED
* **There is no 3D cursor model/reticle.** The reticle is the movie clip `mCursor` of `objectdropper.apt`, shown when native `IsCursorVisible` (0x825B5870, FE `E+718`) is true. `editor_cursor` field `BACEB4FDD0001A9B` (0.8, 0.2, 0.8) has **no reader** anywhere in the executable (constant scan of the low word 0xD0001A9B / high 0xBACEB4FD: no hit) -> NOT USED. The mailbox byte `+112` (cursor-visible, 1 only when nothing is held, set by 0x8288BAF0) is consumed by the render thread only through the gizmo below; `C+80/C+84/C+88` (0.25 / 0.4 / 0.7, replaced by 0.02 and 1.0 while holding, 0x82887568) are only stored for the render side and no consumer was found (NOT FOUND).
* Held-item preview pose (`0x828877A0(cursor, dt)`, only when `C+272 = G+5472 = 1`, i.e. the catalogue/UI mode `G+6048 != 0`; `0x82887568` calls it with **dt = 0.01 rad per tick** and `C+509 = 0`): the held item is re-posed every tick relative to the camera snapshot taken when the UI mode started (matrix `G+5488..5551`, rows right / up / forward, eye `G+5536`): a yaw spin `theta = C+352 += 0.01` (about the vertical axis of that frame), the item's centre pulled to the view axis, and a distance chosen from its bounding extent (`item.vt+20` extent vec, `1/sqrt(dot)` normalisation) over `tan(const 0x424C0000 = 51.0)` (the tan argument is a Hex-Rays `__lvlx` of `_real_424c0000`; whether it is radians or degrees was not resolved): INFERRED "item auto-fits the screen and slowly turns while browsing". It then `item.vt+36(matrix)`. **Superseded by 1.4 Port (R):** the turn is about WORLD up and replaces the base rotation (the snapshot rows are unused, only its eye `C+336`), the centre is put on the eye -> centre ray at `|vt+20| / tan(pi / 8)` (the load is `0x822F8B48` = 0.39269909; IDA's `_real_424c0000` label is wrong). State colour while in UI mode: 4 when `+6049` (UI shown), 3 otherwise (0x8288BAF0). Mailbox values published for it: `+288` float extent measure, `+304` = `item.vt+92`, `+320` = `item.vt+20` vec.

### 6.2 Selection colours per item state (R)
`skatepark_presentation` collections (class `B9EF6CB598754D68`): `selection` key 8716CAC581434D8D (5 vec4) and `axis` 1049CF248DC205EF (2 vec4); handles in `dword_830CEC48`. Getters read `*(collection+72)`: `0x827808C8` = `selection[0]` (`D6FCB5BC06496E85`, low 0x06496E85 = 105475717), `0x82780830` = `selection[1]` (`89ED956F70FD3D33`, 1895644467), `0x82780960` = `selection[3]` (`911768CAC046237A`). `selection[2]` (68D93199C308D602) and `selection[4]` (B615F65272C68A0C) have **no reader** (NOT USED).
Model tint/technique per item state, `0x82869008(item)` (item `+548` = state set by `item.vt+76(state)`, `+544` byte forces key -271772482, `+528` colour):

| state | meaning (godhand.md) | colour | shader key (`0x827A5A78`) |
|---|---|---|---|
| 1 | held, no check | `selection[1]` (0.031, 0.063, 0.063, 1) written to `+528` | -1120301713 |
| 2 | valid / snapped | `selection[0]` (0.216, 0.647, 1.0, 1) into the global colour register | 349562100 |
| 3 | held, UI hidden | none | -561082318 |
| 4 | held, UI shown | none | 302168197 |
| 5 (default for any other value except 0/>=6) | invalid | `selection[3]` red (1, 0, 0, 1) into the global colour register | 349562100 |
| 0 or >= 6 | normal | none | 782826392 |

#### 6.2.1 What the keys select (2026-11-06, IDA copy `sk83_tu3-pe-shade.i64`, dumps + `shade.py` in `research/private/tu3/symbols/pe-shade/`)
Labels R / I as above. The entity is the `TerrianPresEntity` (0x240 bytes, ctor `0x82868C10`, a `Sk8::Dmo::DmoPresentationEntity`);
`0x82869008` is its virtual (table `0x8234DD90` + 8). `+548` = render-list record `+100` = **piece `+228`** (`0x82869560` copies it every
update from `0x82866980`), the same byte the ribbons read (6.3); `SelectableTerrain` vt+76 = `0x8287E4B0` writes it. `+544` (forces
`ghost`) = `i_params[0].x < 1.0` (opacity from piece `+196`, `0x82869158`); `+512` / `+528` = `i_params[0]` / `i_params[1]` (hash
D5DF94E7). DMOs: `cLivingWorldPresEntity::Update` `0x827C1188` runs the same switch on its `+608` (state 1 writes `i_vtx_params`); its state 5
falls back to `highlight` + selection[3] when the skatepark flag (RenderMan `[9290]`) is off (the open-world spawner).
* **Keys = FNV-1 of the technique name**, passed to `0x827A5A78` (set technique on every mesh pass; research/CULLING.md): 0x2EA8FB98
  `default` (782826392), 0xBD398D6F `highlight` (-1120301713), 0xDE8E9032 `foreground` (-561082318), 0xEFCD14BE `ghost` (-271772482);
  0x14D5E4F4 (349562100) and 0x1202B885 (302168197) have no name string in the image or the shader BIG (NOT FOUND: no FNV-1 match among
  every printable string of `tu3-mapped.bin` / `shaders_final.big` and their suffixes, nor ~20k word pairs). Per effect (`environmentparkdecal / diffuse / alphatest / water / wateralpha`, `dynamicobject`,
  `alphatestdynamicobject`; generated SetTechnique tables, `cull/techs.json`) the passes are:

| technique (state) | pass: depth-stencil / blend / rasterizer | pixel program (loader 82CF89C0) | what it does |
|---|---|---|---|
| `default` (0) | 8307DDA0 (LESSEQUAL, write, no stencil) / 8307DE80 (opaque, RGBA) / 830782E0 (cull, BACK here) | `*_defaultPS` | normal |
| `highlight` (1) | 8307DDA0 / 8307DE80 / **830782DC (no culling)** | `*_highlightPS` = the default program + `add oC0, r0, c20` (c20 = `i_params[1]`) after the final sqrt, all 4 lanes (listing diff) | **R**: default shading + selection[1] (0.031, 0.063, 0.063) added to the output colour, two-sided |
| 0x14D5E4F4 (2, 5) | p0 **8307DDC0** (depth ALWAYS, no write, stencil ALWAYS REPLACE **128**) / **8307DEAC** (opaque, colour write = alpha only) / 830782DC; p1 **8307DDC4** (LESSEQUAL, write, stencil REPLACE 128) / 8307DE80 / 830782DC | `*_defaultPS` (both) | **R**: normal shading, two-sided; the whole silhouette (hidden parts too) marked stencil 128 for the edge pass below |
| `foreground` (3) | p0 **8307DDB0** (depth ALWAYS, write) / 8307DE80 / 830782E0; p1 8307DDB4 (LESSEQUAL, write) / 8307DE80 / 830782E0 | `*_foregroundPS`: sun only (g_vLightDir, no CSM, no projected lightmap), tint, fog | **R**: drawn over everything drawn before it, own depth order kept by pass 1 |
| 0x1202B885 (4) | p0 **8307DDB8** (ALWAYS, write, stencil REPLACE 128) / 8307DE80 / 830782E0; p1 8307DDBC (LESSEQUAL, write, stencil 128) | `*_foregroundPS` | as `foreground` + stencil 128 (no outline: the edge pass is off in the catalogue; the ribbons' `maskstencil` techniques test stencil != 128, 8307DDF0) |
| `ghost` (`+544`) | p0 8307DDA0 / 8307DE88 (no colour write) ; p1 8307DDE0 (ALWAYS, write, stencil 255) / 8307DE9C (SrcAlpha / InvSrcAlpha, RGB, alpha test >= 1) | `*_ghostPS` (alpha out = `i_params[0].x`) | fade (not an editor state) |

  State words read from the factory `0x82CF5A10` ASM (r22 = 0x80 stencil ref, r27 = 7 ALWAYS, r24 = 3 LESSEQUAL, r26 = 2 REPLACE; 360 enum
  values); `renderengine::BlendState::Parameters` = blend[4] (Xenos BLENDCONTROL), alphafunc +0x10, colorWriteEnable +0x14, alpharef +0x28,
  alphaBlendEnable +0x30, alphatestenable +0x36; defaults `0x827E01F0` + `0x82CF58E0` = ONE / ZERO, RGBA; `0x827E0260(rt, r, g, b, a)` = write mask.
* **The "global colour register" = RenderMan+0xE00 = PostFX(RenderMan+0x100)+0xD00 = `f_HighlightColour`** (hash 959932C8) of
  **`postfx_edgedetectstencilPS`** (postfx technique 0x9F45916F, pass state 8307DDA0 / 8307DE80). `PostFX 0x827F7928` draws it on the
  main target when active effect 0x200 is set, which `0x827F4D28` sets from PostFX `+0xCDF` = **RenderMan+0xDDF**: written by
  `0x8288DBC8` (`= cursor+12`, together with `item.vt+76(a2 != 0)` on the hovered else held item) and by `0x8288DF10` (1 on editor entry,
  0 on exit). 825CC4F8 / 825C7480: `8288DBC8(0, x)` when the catalogue (mode 2) / state 55's menus open, `(1, 0)` when they close: the edge
  pass is on in free cam / manipulate / group select, off in the catalogue. It runs after effects 4 / 0x100 / 8 and before the uber pass
  (`0x827F50B0`). `f_EdgeOffset` (98CC507A) = (w / width, w / height, 0, 0), w = `post_fx` collection **`edgedetect`**
  (1F0B7FFA03E83033, `data/db/skatercollections`, PostFX `+0xBA0` from `827EB510`) field **E5E6683FC59F2177 = 2.0** (pixels).
  Program (R, translated listing): 9 taps on a 3 x 3 grid at f_EdgeOffset; a tap counts when its stencil (D24S8 read as `f_depth_texture`
  .z) is within 0.05 of 0.50196 (128 / 255) and gives `saturate(100 (|L + R - 2C| + |U + D - 2C|) - 1)` from its 4 neighbours at
  f_EdgeOffset; `out.rgb = source.rgb + (sum / 9) f_HighlightColour.rgb`, `out.a = source.a`. So a held item in state 2 / 5 gets a
  ~2-offset-wide band straddling its silhouette edge, blue (selection[0]) or red (selection[3]), visible through anything in front.
* Hover / groups / held (R): `0x82887B78` sets the hovered item (cursor+4) to `cursor+12 != 0` = **1 `highlight`** in normal mode (0 in the
  catalogue); the group-select hover (cursor+8) gets no state; `0x82887D50` gives each added group member `cursor+12 != 0` (highlight);
  the held item: `cursor+12` ? (ok ? 2 : 5) : (ok or !cursor+13 ? 1 : 5); 3 / 4 in UI mode (6.1).
* **Port (2026-11-06)**: `viewer/examples/park_session.hpp` `ItemTechnique` / `append_geometry` (each item's indices grouped by
  technique into `render::DynamicPropRanges`, the technique in the vertex: `lightmap_uv.y += 256 t`); `tools/deck_viewer/main.cpp` editor
  block (held items by `held_state`, the hovered piece by `hover_state`, group members by cursor+12; `FrameParams::ParkItems`: highlight =
  selection[1], outline colour register (selection[0] / [3], kept otherwise), edge pass = `GodHand::validity_colouring()` with the
  db.big edge width, `park_editor_host.hpp edge_width`); `renderer/src/vk_renderer.cpp` (highlight + 0x14D5E4F4 pass 1 unculled in the
  prop draw; `foreground` passes 0 (`park_foreground_pipeline`, depth ALWAYS + write, BACK) and 1 (`map_opaque_pipeline`, BACK) after the
  world blend draw; the stencil-128 mark rendered single-sampled into `blur_images[1]` by `park_mask.frag`, then `park_edge.frag` added
  over the resolved scene); `renderer/shaders/map.frag` (`park_technique`, `+ park_highlight` after the program, the `foreground`
  programs via `s3_world_foreground_program`); `tools/generate_world_shader.py` (+ `environmentpark{decal,diffuse,alphatest}_foregroundPS`,
  `s3_native_world_program`; `src/generated/world_native.glsl` regenerated: the old 20 programs byte-identical). The PROVISIONAL tint
  stand-in and the green hover / group outlines are gone. HOST: the stencil is a colour mark (same values); the edge offset is scaled by
  internal height / 720 (TU3's target is 1280 x 720); the edge pass runs before the port's bloom (TU3: before uber, after its bloom
  stages, I). Superseded in part by 6.2.2 (0x1202B885's stencil and the masked FE blur, the DMO programs, `ghost`, the alpha write).
  Inputs stay retail: colours from db.big `skatepark_presentation/selection`, the edge offset from db.big `post_fx/edgedetect`, the
  foreground programs from the user's `shaders_final.big` through the existing `generate_world_shader.py` step (no new manifest entry).
* Verified (hidden, `build-parked` Release, `WORLD=dist_startpark_full`, `--menu-screen ObjectDropper`; 0 validation messages; PNGs in the
  session scratchpad `shade/runs/`): `60:option,80:select,100:select` (held quarterpipe preset, state 2): a blue band along the held
  item's whole silhouette (`r1.png`); `60:option,80:select` at frame 110 (catalogue preview 50 m from the eye at y -8.5): the preview is
  drawn over the floor and the placed pieces (`r2.png`; before it was hidden under the floor); `...,130:select` at frame 170 (placed,
  hovered): the piece +(12, 23, 23) brighter than the same pixels held (`r6.png` vs `r1.png`: selection[1] x 255 = (8, 16, 16) through
  the post chain). Not seen: state 5 (red; same path with selection[3]), state 3, group members.

#### 6.2.2 `ghost`, the stencil / alpha consumers, draw order, DMOs, names (2026-11-06, IDA copy `sk83_tu3-pe-states8.i64`, dumps + `states.py` in `research/private/tu3/symbols/pe-states8/`)
Labels R / I / NOT FOUND as above.

| address | role | label |
|---|---|---|
| `0x82865108` | terrain piece ctor (from AddPiece `0x828662B8`): opacity `+196` = 1.0 | R |
| `0x8287E480` | SelectableTerrain vt+72 `SetGhost(bool)`: `+196` = on ? 0.55 (`0x82181614`) : 1.0 | R |
| `0x8287B4E8` | selection-group vt+72 (vtable `0x82315738`): forwards `SetGhost` to each member | R |
| `0x828897E8` | place: item vt+76(0) (state 0), vt+72(0) (ghost off) | R |
| `0x82869158` | presentation entity opacity: `+512.x` = opacity, `+544` = opacity < 1; on a change `0x827A6B58(entity, +11 / -11)` | R |
| `0x827A6B58` | adds the delta to the sort layer (`+56` of every mesh record's effect instance) | R |
| `0x827A5A78` | SetTechnique(key) on every mesh pass; per record sort key = `+56` layer << 24, `+68` << 16, `+60` (the technique's program-pair id, SetTechnique `result[15]`) << 8, `+64` | R |
| `0x827C0FD0` / `0x827C1188` | cLivingWorldPresEntity ctor (`+0x240` spawn opacity 1.0, `+0x268` 1.0, `+0x264` 0) / Update (the DMO technique switch) | R |
| `0x8288DB00` | GodHand UI mode (FE `825CC4F8` / `825C7480` mode 2 on, off when leaving it): G+6048, mailbox `+300`, FE manager `+461` (the FE blur request; a rising edge resets tint 255 / radius 0) | R |
| `0x8288DF10` | render-side mailbox copy: `+300` -> RenderMan+0xDDE (PostFX `+0xCDE`, the masked blur) and +0xE45 | R |
| `0x825D8E68` | FE blur ramp (FE `+461` / `+462`; radius `+468` / `+472` += 0.8 to 8, tint `+476..484` -= 15 to 90 / 85 / 81, 30 with the dark flag) -> RenderMan+0xDE0 / 0xDE4, +0xDF0, enable +0xDDC (PostFX effect 0x40) | R |
| `0x827F7270` | PostFX blur (effects 0x400 / 0x40), effect `blur` 0x4F06857E: masked (`+0xCDE`) `hBlurMasked` 0xC3E1BF7B + `i_depthSampler` (depth target `+0x678`) then `vBlurMasked` 0x7EE85F4D, else `hBlur` 0x10C0CB58 / `vBlur` 0x1AA61462 | R |
| `0x827F4D28` / `0x827F50B0` | PostFX active effects (21; 286 = 0x2 0x4 0x8 0x10 0x100 when RenderMan+0x34786, the editor) / their order: 4 `827EFD98`, 0x100 `827F2688`, 8 `827EE4D8`, 0x200 edge `827F7928`, 1 fast uber `827F2A50` else 2 ApplyUber, then 0x400 / 0x40 `827F7270` | R |
| `0x827EE4D8` | effect 8: `motionblur_dof_dowsample` 0xDF34EC84 from the scene, `tap9dofMotionBlur` 0x60357371 (0 and pi / 2), `tap9dof` 0x699192F3 | R |

* **`ghost` (R)**: an item uses `ghost` iff its entity's `+544` is set, i.e. the piece opacity `+196` < 1. The opacity is 1.0 from the
  ctor and becomes 0.55 only through SelectableTerrain vt+72(true); its callers pass false (`0x828897E8`, place) or forward (the group's
  `0x8287B4E8`, no caller found). A scan of every `lwz rX, 0x48(rY)` -> `mtctr` call in 0x82500000..0x82A00000 (and the editor / LW
  ranges with a 16-instruction window) and of direct calls to `0x8287E480` finds no `SetGhost(true)` (NOT FOUND): in the editor's flows
  TU3 never draws a terrain piece with `ghost`. DMOs (0x827C1188, R): `+0x244` = opacity < 1 selects `ghost_skatepark` 0x2C098A79 (editor)
  else `ghost`, ahead of the item state; opacity = min(the LW distance fade or the forced fade `+0x268` while `+0x264`, the spawn opacity
  `+0x240` += 1 / 30 per update up to 1); the ctor starts `+0x240` at 1.0 (no spawn fade-in) and `+0x264` at 0; the distance fade only
  runs while Presentation+0x2E658 is set (writer NOT FOUND; round 10: 0x8279EBA0 = !IsSkatePark, 6.2.3). Program (R): `*_ghostPS` = the default program with `max oC0.w, c19.x`
  (alpha = `i_params[0].x`); `dynamicobject_ghostSkateparkPS` the same over `skateparkPS`; passes p0 8307DDA0 / 8307DE88 (depth only),
  p1 8307DDE0 (park) / 8307DDD0 (DMO) with 8307DE9C (SrcAlpha / InvSrcAlpha), sort layer + 11 (0x827A6B58). The alphatest effects have no
  `ghost` (their SetTechnique leaves the previous one). Port: none for terrain pieces (no reachable editor state). **Round 12 (6.2.5)
  corrects the DMO half**: the forced fade applies only inside the opaque distance (it is not a min with the distance fade), only
  pedestrians write `+0x264` / `+0x268` / a spawn opacity below 1, `ghost_skatepark` is unreachable for a DMO (the fade's gate is
  !IsSkatePark), `dynamicobject_ghostPS` is a separate compile (alpha = `i_params.x`, c16 there), 8307DDD0 = LESSEQUAL + z write +
  stencil REPLACE 255, the DMO path does not touch the sort layer (827C1188 has no 0x827A6B58 call); ported in 6.2.5.
* **Stencil 128 / alpha consumers (R)**: 0x1202B885's stencil is read by the **masked FE blur**. 0x8288DB00(1) (catalogue / state 55
  menu) requests the FE blur (`+461`) and sets mailbox `+300`; 0x8288DF10 copies it to RenderMan+0xDDE; PostFX 0x827F7270 then runs
  `hBlurMasked` (`blur_hBlurMaskedPS`: the 11-tap tinted horizontal blur, but a pixel whose stencil is within c252.w = 0.05 of c252.y
  = 128 / 255 keeps its source texel, untinted) and `vBlurMasked` (`blur_vBlurMaskedPS`, 348 bytes: a copy). So with the catalogue open
  the world is blurred horizontally and tinted once (not tint squared) while the state-4 preview stays sharp. The full uber pass
  (`postfx_uberPS`, effect 2, on in the editor) also reads the stencil (`f_depth_texture` .z times `f_OverlayAdd` weighs the scene back
  over the tint / overlay result); the port runs the fast uber everywhere (not ported). 0x14D5E4F4 pass 0's alpha-only write goes to
  effect 8 (on in the editor): `motionblur_dof_dowsample` weighs its taps by the scene alpha (the world programs write tone(fog w) there,
  e.g. `environmentparkdiffuse_defaultPS` ucode 86..95), then `tap9dofMotionBlur` / `tap9dof` and the uber's `f_dof_texture.w` lerp; the
  port has no DOF / motion blur, so it stays unreproduced. **Corrected in round 11 (6.2.4)**: effect 8's downsample reads the offscreen
  target PostFX+0xEC (effect 0x100 `postfx_visualfxPS`'s output, whose alpha is its motion / CoC weight), not the scene target, and
  visualfx reads only the scene's rgb: the scene alpha (and 0x14D5E4F4 pass 0's alpha-only write) reaches no set-286 pass (I: inert).
  The full uber, effect 8 and effect 0x100 are ported (6.2.4).
* **Draw order**: R: the item technique leaves the entity's sort layer (`+56`) alone (only `ghost` adds 11); within a layer the key's
  third byte is the technique's program-pair id (environmentparkdiffuse `default` 0x830850A4, `foreground` / 0x1202B885 0x830850B4,
  0x14D5E4F4 0x830850A4). NOT FOUND: which scene view (the frame `0x827FF7D0` runs `+51664` / `+104768` / `0x827F82F8` before
  `PostFX::End`, the LW / VI / gizmo passes after) draws the static world and which the park entities, so the world-to-item order stays I
  (the port keeps the `foreground` item after the world).
* **DMOs (R)**: `0x827C1188`: `nis` 0x1E7BA14D first (RenderMan+0x34788, `+620`); then `+0x244` (ghost); state 0 / >= 6 `skatepark`
  0x935F85F9 when RenderMan+0x34786 (the editor) else `default`; 1 `highlight` + `i_vtx_params` = selection[1]; 2 0x14D5E4F4 +
  RenderMan+0xE00 = selection[0]; 3 `foreground`; 4 0x1202B885; 5 (+0x34786) 0x14D5E4F4 + selection[3], else `highlight` with selection[3].
  Programs (generated SetTechnique tables `82CD1BC0` and the alphatest one, loader `82CF89C0`): dynamicobject `skatepark` /
  0x14D5E4F4 `dynamicobject_skateparkPS` (CSM, projected lightmap, exponential shadow: the park programs' inputs), `highlight`
  `dynamicobject_highlightPS` (the same + `i_params[1]`), `foreground` / 0x1202B885 `dynamicobject_foregroundPS` (sun only),
  `ghost_skatepark` `dynamicobject_ghostSkateparkPS`; alphatestdynamicobject the same except 0x14D5E4F4 -> `alphatestdynamicobject_defaultPS`
  (shadowWorld) and no ghost. Depth / blend / raster per pass as the park effects (alphatest two-sided). `dynamicobject_defaultVS` is
  `environmentparkalphatest_defaultVS` without `o7` (`i_tint_colour`).
* **Names**: 0x14D5E4F4 = FNV-1 of `selectededges` (a token search over the image's strings; the string itself is not in the image: I);
  0x1202B885 NOT FOUND (token pairs with `foreground`, `selected`, `stencil`, `noblur`, ... and the known technique names). Also recovered
  by hash: 0x935F85F9 `skatepark`, 0x2C098A79 `ghost_skatepark`, 0x1E7BA14D `nis`, 0xB3962B84 `highlight_game`, 0x15285ABB `heatmap`.
* **Port (2026-11-06, round 8)**: `park_session::ItemTechnique::foreground_stencil` (state 4) with its own range
  (`render::DynamicPropRanges::foreground_stencil_first`, drawn with `foreground`); `renderer/shaders/park_mask.frag` marks the 0x14D5E4F4
  range (unculled) and the 0x1202B885 range (the culled materials' back faces dropped) into `blur_images[1]` whenever the edge pass or the
  masked blur runs; `renderer/shaders/blur_masked.frag` (`blur_hBlurMaskedPS`, the stencil test on the mark) written straight into the
  scene target (its `vBlurMasked` copy); `ScreenBlur::masked`, `FrameParams::ParkItems::blur` (the editor's FE blur: `assets::FeBlur`
  requested by GodHand `preview()` = +6048 with the reset, masked by the same flag; since 2026-11-13 `fe_blur_tick` also sets
  `FeBlur::dark` from it: 825D8E68's tint floor is 30 / 30 / 30 while Presentation+0x7FFC = mailbox +300 = +6048 is set, R, dump
  `pe-states8/run3/825D8E68-r.txt`; before, the port stopped at 90 / 85 / 81 and the world behind the catalogue was three times too
  bright) and `ParkItems::skatepark` (RenderMan+0x34786, the
  frame's `park_flags.x`); `tools/generate_world_shader.py` (+ `dynamicobject_{skatepark,highlight,foreground}PS`,
  `alphatestdynamicobject_{skatepark,highlight,foreground}PS`, `i_params[1]` = the frame's selection[1], `s3_world_technique_program`;
  the 23 earlier bodies byte-identical, 29 roundtrips); `viewer/src/retail_world.cpp` (DMO materials in park worlds: the park
  programs' bank words, layout 4, program `*_skateparkPS`, word 26 = 1: native only while `park_flags.x`); `renderer/shaders/map.frag`
  (the technique program per material, the DMO gate, no `+ park_highlight` when the program adds it); the `foreground` passes and the
  default prop range unculled with map.frag dropping the culled materials' back faces (the alphatest effects are two-sided).
  HOST: alphatestdynamicobject's 0x14D5E4F4 runs `skateparkPS` (its `defaultPS` needs shadowWorld); outside the editor DMOs stay on the
  diagnostic path (`dynamicobject_defaultPS` not ported); the editor's FE blur is drawn from its own `FeBlur` (TU3 has one FE manager
  ramp; the port's pause FE blur is hidden in the dropper) and stops at once when the editor closes; `ghost`, the uber's stencil read and
  effect 8 are not ported.
* **State 55 (round 9, 2026-11-06, IDA copy `sk83_tu3-pe-ui9.i64`, dumps `pe-ui9/run1`, `disp1`, `scan1`)**: 825C7480 SetMode 2 calls
  0x8288DB00(1) (leaving: (0)) exactly as the park's 825CC4F8 (R, entry_exit.md 5.5; re-read in `pe-cursor/run5/825C7480-r.txt`), so the open
  world's catalogue gets the same masked FE blur over the same render path (8288DF10 is the render side of both states). The mask needs the
  preview's state 4: the DMO's `cLivingWorldPresEntity::Update` 0x827C1188 switch (above) applies in the open world too. Its RenderMan+0x34786
  input (`skatepark`): the only stores the image scans find are 827FDAE8's clear (the RenderMan render init, `stbx r30 (0)` at 0x827FDEA8);
  no `lis 3 / ori 0x4786` store, no displacement-0x34786 / `addis 3` + 0x4786 access writes it (`pe-ui9/disp.py`); readers 825119C8, 8258B370,
  827823D8, 82792900, 827C1188, 827F4D28, 827FFFB0, 82801990 (NOT FOUND: the writer; I: clear in the open world, as 6.2.1 already assumed; round 10: R, the world's IsSkatePark, 6.2.3).
  With it clear: state 1 `highlight` + i_vtx_params = selection[1], 5 `highlight` + selection[3], 3 `foreground`, 4 0x1202B885. In state 55 the
  validity colouring is never on (8288DBC8 (0, 0) in free cam and the catalogue, (0, 1) in manipulate: R), so the hovered prop is state 0 (no
  mark) and the held one 1 / 5 (valid / refused) or 3 / 4 (the preview). Port: `world_spawner::tick` sets `ParkItems` every frame
  (`highlight` = selection[1] or [3] by the held state: one held group, so one constant; `outline` = colouring && edge offset (never in 55);
  `skatepark` = false; `blur` = `park_editor::fe_blur_tick(preview())`, the ramp shared with state 53) and hands the held prop's technique to
  the host (`Hooks::preview(prop, technique)` -> main.cpp `dropper_live::preview_technique`: the preview's indices in its technique's
  `DynamicPropRanges` range, the technique in the vertex as `append_geometry`); `leave` clears the items. The PROVISIONAL hover / held debug
  outlines are gone (TU3 marks neither: state 0 / the technique); the PROVISIONAL cursor point is drawn only while IsCursorVisible (mailbox
  +112: nothing held). HOST: the open world's DMO materials stay on the diagnostic path (`foreground` = the foreground passes' depth
  ALWAYS / LESSEQUAL with the diagnostic shading, not `dynamicobject_foregroundPS`); the technique in the vertex moves lightmap_uv.y (no
  lightmap read for these materials).
  Verified (hidden, University, `--menu-input 400:option` at frame 450, `ui9/p55_cat.png` in the session scratchpad): the world behind the
  catalogue blurred horizontally and tinted, the ConstructionBarrier preview sharp and untinted; `400:option,430:select,450:pad=down/17` at
  500 (`p55_bad4.png`): `held ...: item state 4 -> technique 4`, `item state 1 -> technique 1`, `placement refused: object overlap`: the held
  barrier sunk into the restored one drawn red (`highlight` + selection[3]); with `--validation`: 0 messages.
* Verified (hidden, `build-parkworld` Release, `WORLD=dist_startpark_full`, `--menu-screen ObjectDropper`, 0 validation messages; PNGs
  in the session scratchpad `pe8/`): `60:option,80:select` at frame 110 (`B.png`): the world behind the catalogue blurred horizontally
  and darkened, the quarterpipe preview (state 4) sharp and untinted; `...,100:select` at 110 (`A.png`): the blur still ramping down
  (unmasked) around the held item's blue outline, at 140 (`A2.png`) the outline alone; Props tab (`60:option,80:tab_next,95:tab_next,
  110:select`, `C2.png`): the BenchFlat DMO preview through `dynamicobject_foregroundPS`, sharp over the blurred world; held (`,140:select`
  at 200, `D.png`): the DMO outlined (0x14D5E4F4 marks DMOs now); placed (`,200:select` at 240, `E.png` vs the previous build's
  `Eold.png`): shaded by `dynamicobject_skateparkPS` (lit top, darker sides, the park's projected light) where it was flat before.
  NATIVE_PARK materials 1238 -> 1379 (the 131 + 10 DMO materials). Not run: a hovered DMO (`highlight`), state 3.

#### 6.2.3 Round 10: the frame order, RenderMan+0x34786, the DMO `default` program, the post-effect set, the spline techniques (2026-11-07, IDA copy `sk83_tu3-pe-render10.i64`, dumps + `render.py` / `scan.py` in `research/private/tu3/symbols/pe-render10/`)
Labels R / I / NOT FOUND as above.

| address | role | label |
|---|---|---|
| `0x827FF7D0` | RenderMan frame: 82801990, 82800FF8; CSM view (+0xC9D0) and WorldShadowView (+0x19940) vt+12, shadow pass 827F82F8; **"`PostFX::End`" 0x827EDDB8**; 827FE8D8; SceneRenderView +0xF30 vt+12 (Sort), +0x6C80 vt+12 when RenderMan+0x347A6, then vt+16 (Render) of +0x6C80 when +0x347A6 else of +0xF30; CreateASpotPresentation::Update; the 827B5E60 loop (camera index 5); 0x82799418; 827AFC80; the gizmo 0x8277F838; ads occlusion; 827FE770; 827873B0; `RenderTarget::End(resolve 3)` 0x827E8D68; **the post effects 0x827F53B0**; FE 825D9168 | R |
| `0x827EDDB8` | "`PostFX::End`" (a 0.378 S2 name match: wrong): picks the scene render target (+0x10 mode 2 / 4 / other) and calls 0x827E8C48(rt, 1) = the render target's Begin (SetRenderTarget, BeginTiling or Clear with Z 1.0 / stencil 0, viewport, scissor), then XBox2GraphicsMan::Clear: it STARTS the scene target | R |
| `0x827F53B0` | the post effects: 827F4D28 (active set, below), 827F50B0 (4 827EFD98, 0x100 827F2688, 8 827EE4D8, 0x200 827F7928, 1 fast uber 827F2A50 / 2 ApplyUber 827F2DC8, 0x400 / 0x40 blur 827F7270), 827F52E8 | R |
| `0x82799418` | not the VI ribbons: smoke particles (82D9BEA0: the eParticleEffect_Smoke descriptors' quads) while the active module's state is 18 / 19 and its +8468 flag is set | R |
| SceneRenderView vtable `0x823120F8` | +12 Sort `0x827FAAA0` (every visible entity's FillMtlSrtKeyListWithCulledKeys, radix sort), +16 Render `0x827FB158` (`0x827FAF50` over the keys, DrawName, UpdateLODs) | R |
| `0x827FAF50` | the key loop: a key whose technique has <= 1 pass is drawn at once, in key order; a multi-pass one is set aside (pass count at entry +62); after the list, pass 0 of every set-aside key (key order), then pass 1, ... | R |
| `0x8279EBA0` | the ONLY writer of RenderMan+0x34786 (`stbx` at 0x8279EBBC: the message's byte +0x10) and of Presentation+0x2E658 (0x8279EBCC: byte == 0); a Hermes handler that Presentation::Presentation 0x8279C9A8 registers (0x8279D554..0x8279D598) for message 0x4B6965CE | R |
| `0x828A2D28` | the world-load callback (data ref 0x8234F1A0): reads the world collection (class 0x6E102D88) field 0x155E3220 = **IsSkatePark** (0C54AD24155E3220) and broadcasts 0x4B6965CE with +0x10 = it; also TeleportManager[7] (Cm+28) = 0 park / 1 open world and the catalogue rebuild (8287FE88, 82880708) | R |
| `0x8279EB80` | RenderMan+0x34785 (PostFX effect 0x400) from message 0x3EB10569 = cMsgFEBackEndState (FEBackEnd::SetFEState 824FE190) | R |

* **RenderMan+0x34786 = the world's IsSkatePark (R)**, set on the world load for the whole stay: riding a park world and its editor set it, an
  open world (state 55 included) clears it. The writer builds the offset with `lis 3 / ori 0x4786` + `stbx` as the readers do; the round-9
  scans missed it (`pe-render10/scan.py` lists every access of 0x34780..0x34790 after `lis` / `addis 3`). Consequences: (1) DMOs (0x827C1188)
  use `skatepark` in a park world while riding too, `default` in an open world (6.2.2's state-55 "I" is R); (2) Presentation+0x2E658 =
  !IsSkatePark: the LW distance fade (the only `ghost_skatepark` / `ghost` source of DMOs) runs in open worlds only; (3) the post-effect set
  286 (below) in every park world; (4) SplineIndicator::Update 0x827B1B70 multiplies the VI visible distance (visualindicators +28) by 10 in a
  park world (not ported: the port draws its ribbons at any distance); (5) the other readers (825119C8, 8258B370, 827823D8, 82792900,
  827FFFB0, 82801990) were not traced (round 13, 6.2.7: 8258B370 = the dropper DMOs' Update, 827823D8 = the skater / CAC entities',
  82792900 = SkyPresEntity's, and 82791CC0 = the static world's: all pick `skatepark` / `default` by this byte; 827FFFB0: round 11).
* **Frame order (R)**: everything from "PostFX::End" to RenderTarget::End goes into the scene target: the one rendering SceneRenderView
  (the static world and every presentation entity in ONE sorted key list), CreateASpot, the 827B5E60 loop, smoke particles, 827AFC80,
  the axis gizmo, 827FE770 (a full-screen SimpleDraw quad, blend 0x83068094, depth 0x83068280, colour RenderMan+0x347BC.. while +0x347B9:
  a fade overlay, I); then the resolve and the post effects (bloom, edge pass, uber, FE blur); the UI after. **Corrections**: rounds 8 / 9
  read "after PostFX::End" as "after the post effects": the gizmo and the VI ribbons are drawn BEFORE the post effects; 0x82799418 is not
  the VI ribbons.
* **Static world vs park entities (R)**: one view renders (+0xF30, or +0x6C80 while RenderMan+0x347A6), so the static world and the park
  entities share one key list, and 0x827FAF50 defers every multi-pass technique: `foreground` / 0x1202B885 / 0x14D5E4F4 / `ghost` /
  `ghost_skatepark` and the two-pass spline techniques draw their pass 0 after every single-pass key (the whole world), then pass 1. The
  port's `foreground` after the world is TU3's order (was I).
* **VI splines (R states, I place)**: `Sk8::VisualIndicator::SplineIndicator` entities (Cull(Frustum) 0x827B1A00, Update 0x827B1B70); the
  frame has no other spline draw, so they are drawn by the scene view in key order (I: the entity registration was not traced; **corrected
  in round 13, 6.3.1: the VI render 0x827AFC80 is its own call in the frame, after the scene view, pass 0 only**). Spline
  effect techniques (cull/techs.json; state words decoded from the factory 82CF5A10 with its defaults 827E02F8 / 82CF5888 / 827E01F0 /
  82CF58E0; Xenos compare 3 LESSEQUAL, 5 NOTEQUAL, 7 ALWAYS; the blend word is Xenos BLENDCONTROL):

  | technique (FNV-1) | passes: depth-stencil / blend / rasterizer | PS |
  |---|---|---|
  | `default` 0x2EA8FB98 | 8307DDE4 (LESSEQUAL, no write, no stencil) / 8307DEE4 (ONE + ONE, colour and alpha) / 830782DC (none) | spline_defaultPS (83084C3C) |
  | `darken` 0x8DB32DC8 | 8307DDE4 / 8307DEE0 (SRC_ALPHA / INV_SRC_ALPHA, colour and alpha) / 830782DC | spline_darkenPS (83084C38) |
  | `default_maskstencil` 0x4D79F205 | 8307DDF0 (LESSEQUAL, no write, stencil NOTEQUAL 0x80, KEEP) / 8307DEE4 / 830782DC | 83084C3C |
  | `darken_maskstencil` 0x544EE035 | 8307DDF0 / 8307DEE0 / 830782DC | 83084C38 |
  | 0xA885326F (2 passes) | p0 8307DDB8 (ALWAYS, write, stencil REPLACE 0x80), p1 8307DDBC (LESSEQUAL, write, REPLACE 0x80) / 8307DEE4 / 830782E8 (none) | 83084C3C |
  | 0x9802B3D5 (2 passes) | the same / 8307DEE0 / 830782E8 | 83084C38 |

  `default_maskstencil` / `darken_maskstencil` are recovered by hash (FNV-1, this round). The colour band (additive `default*`) over the
  background (alpha `darken*`) is the pair the port draws (ribbon_add / ribbon_blend: the same depth test without write, no culling, the
  same colour factors; the alpha-channel factors differ, HOST: the port's scene alpha is not read). The `ribbon_spline_technique` collections
  (skatercollections, class 92DFCA04E8F18702: `maskstencil` 52823420F064B586, `foreground_noblur` C1B52E42FF31116F, `foreground_blur`
  0EA3168B6D06FB4A; read into Attrib instances by 827AC180 / 827AC460; keys passed by 82866AD8 (park markers) and 827AEF08 (VIPresentation))
  export no fields, so which pair each selects is I: `maskstencil` -> the `*_maskstencil` pair, `foreground_noblur` -> 0xA885326F /
  0x9802B3D5 (the same depth / stencil states as the items' 0x1202B885: over everything, stencil 128 so the masked FE blur keeps it sharp),
  `foreground_blur` NOT FOUND (no other spline technique exists). **Round 13 (6.3.1): R, 0x827AEF08 compares the keys themselves;
  `foreground_blur` (any other key) -> the maskstencil pair while the catalogue's UI mode (Presentation+0x7FFC) is set, else `default` /
  `darken`.**
* **SimpleDraw (R)**: every `simpledraw` technique (default, 0x34A9355C / D, 0xAC4053C4 / 5) binds rasterizer 830782DC (cullmode 4, no
  culling). DrawParameters::Draw 0x82804168 sets the effect's scope (vt+4), pass (vt+8(0)) and commits it (82CA5F08); whether the gizmo's
  preset depth 0x83067B48 / blend 0x83068094 (`DispatchNoSave`) survive that commit is I (the round-8 reading kept: z test + write, blend).
* **The DMO `default` program (R)**: `dynamicobject_defaultPS` / `alphatestdynamicobject_defaultPS` (342 dwords; the same VS as `skatepark`):
  the CSM term from **shadowAtlasDepth** 0x62D9D2F5 (the shadow manager's +28 1536 x 512 D24S8 atlas, three cascades side by side, 4-tap
  PCF at 1536 x 512) with `g_CSMSelfBias` (S+144), times a 4-tap PCF of **shadowWorld** 0x8AB5C317 at (WorldShadow_MatRow[0..1] . p) * (0.5,
  -0.5) + 0.5 on a 512 x 512 map compared with WorldShadow_MatRow[2] . p; the sun (g_vLightDir), m_params[0..1], g_envattributes[2], i_diffuse
  / i_normal / i_specular / i_detail. shadowWorld = the shadow manager's +36 512 x 512 D24S8 static world-shadow map, drawn each frame by
  WorldShadowView (RenderMan+0x19940, vtable 0x82312140: +8 827FCC60, +12 Sort 827FD0E0) in the pass 827F82F8 from the world's casters
  (half extent S+192 = 28.8 m, research/SHADOWS.md 2): a render-time product of the world geometry, not a retail data input. Ported in round
  11 (2026-11-07, research/SHADOWS.md 8, below): the DMO `default` programs and the characters read the renderer's world-shadow map and rows.
* **World-shadow map (round 11, 2026-11-07, IDA copy `sk83_tu3-pe-wshadow11.i64`, dumps in `pe-wshadow11/`; full table research/SHADOWS.md 8,
  R unless marked)**: WorldShadowView (RenderMan+0x19940, ctor 827FCA10; WorldPresentation 82790FA0 adds it as a render view, so its
  entities are the static world's WorldPresEntity / WorldPresEntityOptimesh instances) is fitted every game tick by 827FCC60 (the cascade light
  camera 827FB200 with S+192 = 28.8 m and centre mask S+176 = 0: centred on the camera; ComputeFrustum 82809600; cull 827FCD28: visible
  entities' AABB Y range +- 15 %; 827FB608), sorted by 827FD0E0 (Optimesh island lists 827921C0) and drawn by 827FD170 inside 827F82F8 after
  the cascades: the WorldShadow effect (device +0x4421C, 0x0386FA83; `default` pass 82CF4720: depth 8307DDAC LESSEQUAL + write + stencil REPLACE
  0xFF, raster 830782E0 cullmode 5, WorldShadow_defaultVS = four dp4 with g_matVP) with a NULL pixel shader into the 512 x 512 D24S8 +36,
  cleared to 1.0 / 0, rows = WorldShadow_MatRow[0..2] (shadow manager +24). The block runs only while 827FFFB0 left **S+0 = 0**: outside CAS
  (RenderMan+0x20 null, written only by the CAS camera / trick guide and cleared on leaving them by 827064D8 / 82618CA8) S+0 = RenderMan+0x34786,
  so **every park world (riding and editor state 53) skips it** and selects `rendering/csm_park_edit`; the open world (state 55 included) draws
  it while render_locations `use_world_onto_object_shadow` (RenderMan+0xA0 layout +1: I) is set and RenderMan+0x34784 (I: NIS) is clear.
  Readers: characters, DMO `default` / `ghost`, living world, vehicles; no environment program. Port: `fit_world_shadow` (renderer/shadows.cpp,
  HOST caster blocks of <= 256 consecutive map triangles instead of entity / island AABBs), `record_world_shadow_pass` (vk_renderer.cpp, the CSM
  caster path with cull BACK), map.frag binding 11 + `s3_frame.world_row`, the two generators (shadowWorld -> `shadow_world_depth`, rows ->
  `s3_frame.world_row[k]`; character_native.glsl / world_native.glsl regenerated), retail_shadows.cpp (S+176 / S+192, the location bool),
  debug_viewer.cpp (pass = !IsSkatePark). Verified: University, a picnic table and the skater in a tree's baked ground shadow darken, a table
  across the edge splits where the ground's shadow ends; park worlds unchanged (no pass); validation 0 (MSAA, --no-aa); GPU frame 1.09 -> 1.14 ms.
* **Post-effect set (0x827F4D28, R)**: default 21 (fast uber 1, bloom 4, 0x10); **286** = full uber 2 + bloom 4 + DOF / motion blur 8 + 0x10 +
  0x100 when RenderMan+0x34786 (IsSkatePark), or PostFX+0xC44 > the constant at the `MIN_WET_DRY_MIX` label, or byte +0x94 of the block B = *(Presentation+0x2FCB4)+16, or the post-fx data (Presentation+0x7A90
  +800, or +768 while +880 and RenderMan+0x347B0 is 0) +24 > 0.001; **4414** (+0x20 +0x1000) when PostFX+0xD46, 827E0E68, Presentation+0x7A90
  +0x374 >= 0, the ICE editor, PostFX+0xCD4 / +0x52, dword_8306707C+0xA5, an NIS (also | 0x2000) or B+0x9D; 6462 when B+0x14 bit 0 with no FE state, B+1 and B+0x14 &
  0x30 outside the ICE editor; then | 0x400 (RenderMan+0x34785, the FE back-end state), | 0x80, | 0x200 (the edge pass,
  PostFX+0xCDF), &= ~0x10, | 0x40 (PostFX+0xCDC, the FE blur), the debug mask, and while RenderMan+0x347B0: (set & ~0x17) | 2. So **every
  park world (riding, editor state 53) uses the full uber (`postfx_uberPS`) and effect 8** (827EE4D8: `motionblur_dof_dowsample` 0xDF34EC84,
  `tap9dofMotionBlur` 0x60357371, `tap9dof` 0x699192F3); an open world (University riding, state 55) the fast uber unless one of the other
  conditions holds (the writers of B and of the post-fx data were not traced: I).
* **Names**: 0x1202B885 NOT FOUND. Tested this round (FNV-1, the hash that gives `default_maskstencil` / `darken_maskstencil`): 12,188 tokens
  (every program name of the shader bundle and its parts, every float / texture constant name and its parts, every vault collection and class
  name and its parts, lower-cased copies), each alone and with 13 prefixes (`darken_`, `default_`, `foreground_`, `selected_`, ...) x 14
  suffixes (`_foreground`, `_stencil`, `_noblur`, `_maskstencil`, ...), against 0x1202B885 and the spline pair 0xA885326F / 0x9802B3D5; and
  every one / two / three-word combination of 128 rendering words (about 4.2 M strings). 0x14D5E4F4 stays `selectededges`.
* **Port (round 10)**: `tools/generate_world_shader.py` + `dynamicobject_defaultPS`, `alphatestdynamicobject_defaultPS` (shadowAtlasDepth ->
  the port's CSM depth atlas `shadow_atlas_depth`, point sampler, no row flip; shadowWorld -> the white slot and WorldShadow_MatRow[0..2] =
  0: HOST, replaced in round 11 by the world-shadow map and its rows; `g_CSMSelfBias` -> the frame's self bias; alphatestdynamicobject's 0x14D5E4F4 now binds its `defaultPS`, R, was the HOST
  `skateparkPS`; the 29 earlier bodies byte-identical, 31 roundtrips; `src/generated/world_native.glsl` regenerated from the user's
  bundle, no new installer input); `viewer/src/retail_world.cpp` (every DMO material: bank word 24 = `*_defaultPS`, 27 = `*_skateparkPS`
  when the world has the park inputs, 26 = 1; words 72..83 (g_CSMExpBias, the two shadow colours: frame values; since round 12, 6.2.6,
  the generated programs read them and the exponential rows / atlas from the frame block instead, the words stay unread) for every DMO, so the
  skatepark-based `highlight` / 0x14D5E4F4 programs have them in an open world too, where their projected lightmap is the white slot
  (HOST: what TheProjectedLightMapManager binds without a park lightmap is NOT FOUND; round 12, 6.2.5: R, the manager's default
  `missingtexture.Texture` with the bounds (10000, 100000, 10000, 100000), ported); `NATIVE_DMO` log); `renderer/shaders/map.frag` (a DMO's state-0 program by the frame's
  `park_flags.x`: word 27 set, 24 clear; a missing one keeps the diagnostic path); `DebugViewer::set_world_skatepark` + main.cpp
  (`park_flags.x` = the current world's IsSkatePark every frame, the hosts' value overridden: riding a park world draws its DMOs with
  `skatepark`, the open world's with `default`); main.cpp: an open world registers the dropper catalogue's DMO models (the park model
  library, parkassets.big + DLC) in the park palette before the native world step (`DROPPER palette: N DMO models`), and
  `dropper_live::rebuild` draws a live prop from its palette model and retail materials in any world (before: the dropper's render-only
  copy, one diffuse material, flat normals: the diagnostic path; `dropper_live::arenas` maps catalogue names to arenas);
  `renderer/src/vk_renderer.cpp`: the gizmo back in the scene pass (end of the pass, after the ribbons; `gizmo_pipeline` a scene pipeline
  with z write, alpha blend, no culling; the post-effect gizmo pass, the depth resolve image and `make_pipeline`'s `post_depth` removed).
  Not changed: the ribbons (already in the scene pass, TU3's place; their colour factors / depth test / no culling match `default` /
  `darken`).
* **Not ported (reasons)**: the full uber + effect 8 + effect 0x100 (every park world): ported in round 11 (6.2.4); the static world-shadow map (ported in round 11, above); the spline techniques' stencil variants (`maskstencil` needs the HOST stencil-128 mark before the ribbons, it is made after the
  scene pass; ported in round 13, 6.3.1: a mark pass before the scene pass); the LW distance fade (`ghost`) of open-world DMOs (ported in round 12, 6.2.5).
* **Verified** (hidden, `build-parkworld` Release, fresh MSBuild of the deck viewer and ALL_BUILD; PNGs in the session scratchpad `pe10/`;
  `--validation` on every after-run: 0 messages, MSAA and `--no-aa`): University state 55, a ConstructionBarrier placed then the spawner
  left (`u3_before.png` / `u3_after3.png`, crop `u3_barrier_compare.png`): flat diagnostic stripes -> normal-mapped, specular, sun-shaded
  barrier at the same spot (`NATIVE_DMO materials: 122 with default`); University gameplay `--dropper-live-test PicnicTable,5,30`
  (`u_dmo_r9.png` / `u_dmo_after3.png`, `u_dmo_crop.png`): the rusted, normal-mapped table; Starter Full gameplay
  `--dropper-live-test KickerRampMedium,5,30` (`sf_dmo_r9.png` / `sf_dmo_after3.png`): the ramp's grip texture and the park's light
  (`skatepark` while riding; before: the flat diagnostic copy); Starter Full gameplay without props: unchanged (352 pixels > 8 of noise);
  editor state 53 free cam: pixel-identical; state 53 catalogue: the 3D identical (only other agents' catalogue strings differ); state 53
  rotate (`60:option,80:select,100:select,140:pad=rt/100`, `sf_rot_r9.png` = round 9's post-effect pass vs `sf_rot_after3.png`, crop
  `sf_rot_pair.png`): the tori now go through bloom and the uber (the light-blue torus glows as the scene does), the held box's edge band
  is added over them; University state 55 catalogue (`u_cat_r9.png` / `u_cat_after3.png`, crop `u_cat_pair.png`): the ConstructionBarrier
  preview through `dynamicobject_foregroundPS` (sun-lit, specular) where round 9 drew it with the diagnostic shading; ctest 160 / 160;
  regression (a) the 332 trace lines identical to `pads_fused.log`, (b) the first 120 identical to `full_final2.log` (the standard runner
  `seam3_run.sh` with the shared scratch profile / career file: a fresh profile changes the career state and the push onset, so (a) / (b)
  must run with it); `private/parks/*.layout` restored after the `--dropper-live-test` runs (StartPark's HOST layout keeps such props).
  Final build (the shadow-colour words for every DMO): University placed barrier, state 55 held barrier (`u55_held_final.png`: `item state
  1 -> technique 1`, `dynamicobject_highlightPS` with the white projected lightmap), Starter Full live kicker: 0 validation messages.

#### 6.2.4 Round 11: post-effect set 286 in park worlds (2026-11-07, IDA copies `sk83_tu3-pe-postfx11{,a,b}.i64`, dumps + scripts in `research/private/tu3/symbols/pe-postfx11/` (`run1..3`, `a*`, `b*`), decode scripts in the session scratchpad `postfx11/`)
Labels R / I / NOT FOUND. PostFX = RenderMan+0x100; offsets below are PostFX's.

| address | role | label |
|---|---|---|
| `0x827F4D28` | the set: 21; 286 (0x11E) while RenderMan+0x34786 (IsSkatePark, 8279EBA0) or PostFX+0xC44 > 0 or the VD block +0x94 or the post-fx data +24 > 0.001; then **`&= ~0x10` unconditionally** (0x827F4FFC `rlwinm r11,r11,0,28,26`; the 0x347AC path also clears it): a park world runs **0x10E** = full uber 2 + bloom 4 + effect 8 + effect 0x100 (+ 0x200 / 0x40 / 0x400 as before) | R |
| `0x827F50B0` | order: 4 `827EFD98`, 0x100 `827F2688`, 8 `827EE4D8`, 0x200 `827F7928`, 1 fast uber / 2 ApplyUber `827F2DC8`, 0x400 / 0x40 blur | R |
| `0x827EC1C8` | PostFX init: binds every program constant by FNV-1 32 of its CTAB name (`f_Hom_Params` 0x2DD10945, ...) to a PostFX field, on the `bloom_dof` effect (+0x2B0) and the `postfx` effect (+0x2B4): f_screen_texture = target +0xE8's texture (+0x298), f_depth_texture = +0xE8's depth (+0x678), f_bloom_texture = +0xF4, f_offscreen_texture = +0xEC, f_dof_texture = +0x1F0, f_overlay_texture +0xBF4, f_tint_texture +0xCB0, f_bTint +0x2D0, f_OverlayAdd +0x310, f_FinalMult +0x430, f_ScanlineOffset +0x520, f_Hom_Params +0xD10, f_Hom_Vig_Params +0xD20, f_maxCoC +0x200, f_NISLerp_Mult / Add +0x3A0 / +0x3B0, f_FxMatrixR/G/B_A +0x3C0..0x3E0, R/G/B_B +0x400..0x420, f_StencilLerpMod +0x3F0, f_focalConstantsNear / Far +0x480 / +0x490, f_DOFCameraInfoX / Y +0x4A0 / +0x4B0, f_MotionBlur_Intensity +0x4E0, f_PsConstant_BlurMatrixZZZ +0x560, f_bloomColor +0x910, f_sampleOffsets4x4_1 x 9 +0x220 | R |
| `0x827EBEF0` | InitBuffers_Xbox360 (W x H = +0x7C / +0x80 = **1152 x 640**, set by 827EC1C8): +0xE8 (scene) and +0xEC (offscreen) W x H with a D24S8 depth-stencil usable as a texture; +0xF0 = +0xF4 one W/4 x H/4 target; +0x1C0 = +0x1C4 W/16 x H/16; four 32 x 16; **+0x1F0 = +0x1F4 one W/2 x H/2 target** (Xenos resolves into the texture it reads); +0xE4 the device target; colour formats left PIXELFORMAT_NA (the creator's default, NOT FOUND) | R |
| `0x827F2688` | effect 0x100: +0x200 = (+0x1F8, 0, 0, 0); Begin +0xEC; `postfx` technique **0x4210CAA7** (FNV-1 of `visualFX`, I name) = `postfx_visualfxPS`; samplers scene +0xE8 (0), its depth (1), bloom +0xF4 (3); the quad with VS constants f_BlurMatrixXXX / YYY / WWW = +0x530 / +0x540 / +0x550 (827EAE88), f_uvOffset = +0xEC's half pixel; then 827F2460 (0xA43733FD: the saved-skater overdraw, CharacterAnimSaver poses; I: not in a normal ride) and 827F2368 (0x4CFB7CE1, only with the VD block's flag 0x400); End(+0xEC) | R |
| `0x827EE4D8` | effect 8: Begin +0x1F0; `bloom_dof` 0xDF34EC84 (`motion_blur_dof_downsample`, I name) = `bloom_dof_motionblur_dof_dowsamplePS` from **+0xEC** (f_uvOffset = +0xEC's half pixel); End; 827F7168(dst +0x1F4, src +0x1F0, 0.0) with 0x60357371 `tap9dofMotionBlur` = `bloom_dof_tap9dofMotionBlurPS`; 827F7168(dst +0x1F0, src +0x1F4, 1.5707964 (0x822538BC)) with **0x699192F3** = `bloom_dof_tap9dofPS` (its name is not `tap9dof`: NOT FOUND) | R |
| `0x827F7168` / `0x827EB278` | Begin dst; InitWeights_DirBlur9Quadratic(+0x220, src +4 width, +8 height, angle) (f2 / f3 never read); f_screen_texture = src; End(dst, resolve). Tap k = (t c / w, t s / h, q_k / sum q, t / w), t = (k - 4) 0.2222222 (0x822F8CE4), q = 1 - t^2 + 0.05 (0x82165A00), c / s = cos / sin, \|c\| < 0.001 -> 0, \|s\| > 0.999 -> 1 | R |
| `0x827F7928` | the edge pass (0x200): Begin, f_source_texture and End are all the **offscreen** +0xEC (after effect 8) | R |
| `0x827F2DC8` / `0x827F2828` | ApplyUber renders into +0xE8 (f_uvOffset = the device target +0xE4's half pixel); SetUberParams: f_bTint = (0x10 ? 1 : 0, +0xD66 ? 1 : 0, ..) with x = 0 also without a cube (+0xC88 table); +0x2C0 = ones when effect 8 and postfx/main 6280B5C86D1BB1CF; +0x440 = (0, 1, 0, 0) without 0x20 (neither is a program constant) | R |
| `0x827F3D20` | SetParameters: the default branch unless byte +0x370 of Presentation+0x7A90 is set and RenderMan+0x347AC is 0 (set only by ICELITE::EditorOn 82833CF0, NIS Scene::Init 8282A8F8 and SceneLite::Init 82836AB8; clear in riding and in the editor) | R |
| `0x827F5450` / `0x827F3418` | VisualFX_Animation (default store at 0x827F6850: the default colour matrices, the NIS lerp distances, then SetParameters_MotionBlur and 827EF1F0); SetParameters_MotionBlur: the blur matrices (below), every frame | R |
| `0x82CF5A10` | depth-stencil **8307DDAC** = LESSEQUAL, z write, stencil ALWAYS / REPLACE ref 0xFF: the `default` technique of every character effect (cac_*, cacstamp_*, character_skin, defaultcharacter*, defaulthair pass 2, defaultlivingworld, livingworld_stamp, defaulthom; cull/techs.json): characters carry **stencil 255** | R |

* **The default-gameplay constants (R; vault values from the user's db.big)**: postfx_visualfxPS: f_bloomColor = (1 + bloom collection
  B967801EE8EFFEB8, 0) = (1, 1.5, 2, 0) (827EF1F0; w = 0 because the ICE default block's +0x338 is 0); f_focalConstantsNear = (1 / (F2 -
  F1), F2, 0, w) = (0.002, -500), Far = (-1 / (F4 - F3), F3) = (-0.0133, 25) from 827F1158(-1000, -500, DOF_planes[2], DOF_planes[3])
  (827F493C; DOF_planes = postfx/main F53954F62983A1C0 = (10, 0.1, 25, 100); the w lanes are not written, NOT FOUND, unread);
  f_DOFCameraInfoX / Y = splat(-(f n) / (f - n)) / splat(f / (f - n)) (827F3F30; n = 0.1 without a manual / ICE camera, f = camera
  layout +0x74: NOT FOUND); f_MotionBlur_Intensity = (postfx/main BF9461E3A8A4C420 = 100, 0, 0, 0); f_FxMatrix* = ApplyFX_NEW 827F13D8 of
  post_fx/colour_matrix's near / far fields (contrast 1, midpoint 0.5, saturation 1, add 0, modulate 1: identity rows); f_NISLerp_Mult /
  Add = (-0.02, 0.02) / (2, -1) (distance near 50 / far 100); f_maxCoC = (postfx/main `maxCoC` = 0, 0, 0, 0); f_StencilLerpMod.x = 1.
  In a cutscene and in the Replay Editor (the ICE branch, 827F48A0-827F48C0) two of them are the take's: f_MotionBlur_Intensity =
  MOTION_BLUR_VALUE (un-keyed 1: no blur by the camera's motion) and f_StencilLerpMod.x = CHARACTER_EFFECT_MASK_VALUE (un-keyed 0: the
  characters take the colour matrix too). No take of the game keys the mask; only otl_univ_01_intro keys the blur, to 0.
  postfx_uberPS: f_Hom_Params (1, 0, 0, 0), f_Hom_Vig_Params (1, 1, 1, 1), f_ScanlineOffset 0, f_bTint (0, 1, ..), f_OverlayAdd 0,
  f_FinalMult (1, 1, 1, 0); f_tint_texture null, f_overlay_texture `xray.Texture` (inert with f_OverlayAdd 0). The blur matrices
  (SetParameters_MotionBlur, R): Z = E2 Pj^-1 C P^-1 Pj E1 (row vectors; C / P the current / previous camera-to-world matrices rebased
  on the previous position, Pj ViewCamera.mP with jitter 0, E1 / E2 NDC <-> uv), M = Z - Z33 I, XXX = (M00, M01, -M03), YYY = (M10, M11,
  -M13), ZZZ = (M20, M21, -M23), WWW = (M30, M31, 0); the previous matrix is the current one on effect 0x400 or a ghost camera.
* **What it does (R, from the programs with those constants)**: visualfx writes rgb = scene x 1.41412354 + bloom (the colour matrix and
  the bloom tint are identity / weight 0), lerped back to the unmatrixed colour by f_StencilLerpMod x sat(2 stencil), and alpha =
  max(sat(\|100 mv\|^2 (1 - sat((2 - 0.2 z) sat(2 stencil - 1))) sat(1 - 2 stencil)), 1 / 255, f_maxCoC x DOF) where mv is the pixel's
  camera-motion uv displacement over one frame (static-world reprojection) and z its view depth: **camera motion blur weight; the CoC DOF
  is off (f_maxCoC = 0; only a cutscene's camera sets it, CAREER_STORY.md 20)**; stencil >= 128 (park items, characters) gets no motion weight. Effect 8 downsamples it (alpha-weighted 2 x 2),
  blurs along the motion (9 taps, step ((100 mv.x - 1.5) L + 1.5, 100 mv.y L) x t / w, L = sat(\|100 mv\|)) and vertically with radius
  max(f_maxCoC x a, 0.1); the uber shows lerp(offscreen, DOF, DOF.a) (HOM, vignette, overlay, tint, scanline inactive) x (1, 1, 1, 0).
  So a park world gets: the visualfx scene multiplier 1.41412354 (fast uber: 1.41), motion blur of the world (not of the characters /
  marked items), the edge outline added after bloom (not bloomed), no colour cube. The colour cube (f_bTint.x) is off in every set
  (0x10 cleared): the port's fast uber keeps its HOST `--colour-grade` option.
* **Port (round 11)**: `renderer/shaders/park_postfx.frag` (the five programs re-expressed instruction by instruction from the translated
  listings, labelled with their listing lines and literals: stage 0 `postfx_visualfxPS`, 1 the downsample, 2 `tap9dofMotionBlur`, 3
  0x699192F3, 4 `postfx_uberPS`; o1 of `postfx_blurVS` evaluated per pixel), `renderer/shaders/park_char_mark.frag` (stencil 255);
  `renderer/src/vk_renderer.cpp`: `park_post_on` (park_items.skatepark && constants loaded && bloom runs && lit view), the offscreen
  (full size) and DOF (half size, ping-pong) targets, `record_bloom(.., composite = false)` then `record_park_postfx` (visualfx -> effect 8
  -> the edge pass on the offscreen -> the uber into the frame), the per-frame uniform (`write_park_post_uniform`: DOFCameraInfo, the blur
  matrices from this and the previous frame's view_projection, the InitWeights taps over the DOF target), the characters' mark (the
  skater / board / actor ranges, depth-tested against the scene depth, before the items' mark), the scene depth kept (single-sampled) or
  resolved into `park_depth_image` (MSAA; MIN where supported); `renderer/include/skate3/render/vk_renderer.hpp` `ParkPostFxParams`;
  `viewer/src/debug_viewer.cpp` `load_park_postfx` (db.big postfx/main, post_fx/colour_matrix, the location's bloom collection; TU3's
  code constants); `SKATE3_FAST_UBER=1` (HOST A / B: set 21 everywhere). Elsewhere (University, state 55) set 21 runs unchanged.
  HOST: f_depth_texture = the port's reverse-Z depth turned into TU3's D3D depth (near 0.1, far 10 km: TU3's far NOT FOUND, only the
  encoding uses it) and its stencil byte = the colour mark (items 128, characters 255, drawn after the scene against its depth, not in
  TU3's key order: a character drawn before a nearer world mesh keeps its stencil in TU3); the blur matrices from the port's own camera
  (its projection and pixel centres; TU3's Pj uses s = fov x 2 / pi); the downsample's texel literals (1 / 1152, 1 / 640) = the port's
  target texel; the D3D half-pixel offsets = texel centres (the uber's device-target offset 0.5 / 1280 on a 1152 target is not
  reproduced); output alpha 1 (TU3 0); the frame-to-frame motion is per drawn frame (TU3 renders 30 Hz; I: GetMatrixPrevious = the camera
  sim's previous tick); the port's bloom chain (6.2 / SKY_POSTFX.md, not TU3's 827EFD98 chain) feeds f_bloom_texture; no camera-cut
  reset (TU3: effect 0x400 or the ghost camera). **Round 12 (6.2.6)**: the previous camera is now TU3's (R: the interpolated
  CameraFrame's mMatrixPrevious, one camera tick earlier at the frame's phase) for the riding camera, reset while held and on the HOST
  cut; other host cameras keep the previous drawn frame.
* **Verified** (hidden, `build-parkworld` Release, PNGs in the session scratchpad `pf11/`; before = the same exe with `SKATE3_FAST_UBER=1`):
  Starter Full riding with a carve (`carve.txt`, `--record`, tick 200: `ride_carve_before.png` / `ride_carve_after.png`, crop
  `ride_carve_crop.png`): the turning camera blurs the hall's trusses and windows horizontally, the skater stays sharp (stencil 255);
  `--no-aa` the same (`carve_msaa_noaa_crop.png`); editor state 53 rotate (`60:option,80:select,100:select,140:pad=rt/100` at 200,
  `rot_before.png` / `rot_after.png`, crop `rot_crop.png`): the held item's blue band is now crisp, without the bloom halo it had when the
  port drew it before bloom (TU3 draws it on the offscreen target after visualfx); catalogue (`60:option,80:select` at 110): identical
  within 1 (static camera: motion weight 1 / 255; 1.41412354 vs 1.41); University (`uni.txt`, `--record`, ticks 30 / 60 / 89):
  pixel-identical with and without `SKATE3_FAST_UBER` (set 21 there); `--validation` 0 messages (MSAA and `--no-aa`, riding, editor,
  University); regression (a) the 332 reference trace lines identical (2 more at-rest lines at the end, as the shadow agent's run), (b) the
  first 120 identical; ctest 160 / 160; `private/parks/*.layout` unchanged.
* **Open**: TU3's far plane (camera layout +0x74) and the target colour formats (NA = the creator's default); the stencil 255 of
  characters in TU3's draw order (here: visible pixels only); the board's effect (material_character `default_skateboard`: I, character
  effects); the names of 0x699192F3 and of the technique 0x4210CAA7 (`visualFX`, I); 827F2460 / 827F2368 (saved-skater overdraw, VD flag
  0x400) not ported (not reached while riding: I); the success / failure / Hall of Meat / zombie / NIS / replay-editor branches of
  VisualFX_Animation and SetParameters (other constants: not reached in park riding or the editor); TU3's own bloom chain (827EFD98:
  `bloom_alpha` 0x0E98FBFF, 0x7D9E5AF9 blur, 0xBA286818 combine, `bloom_ghost` 0xD234CE62) stays the port's reference graph.

#### 6.2.5 Round 12: the open-world DMO distance fade (`ghost`) and the default projected lightmap (2026-11-07, IDA copy `sk83_tu3-pe-ghost12.i64`, dumps + scripts in `research/private/tu3/symbols/pe-ghost12/`: `run1..16`, `scan1..5`, `vt1`, `wref1`; `ghost_dump.py` = parked_dump.py + a demangled-name regex, `ldstd.py`, `stscan.py`, `wrefs.py`, `vt.py`)
Labels R / I / NOT FOUND. "Entity" = the DMO's `cPresDynamicObject` (a `cLivingWorldPresEntity`).

| address | role | label |
|---|---|---|
| `0x827C1188` | `cLivingWorldPresEntity::Update` (via `cLivingWorldSimplePresEntity::Update` 827C1B18, vtable 0x82311350 +0x10): `+0x240` = min(1, `+0x240` + 1/30 (0x8232BA4C)) every update; while Presentation+0x2E658 the distance fade below, else `+0x244` = 0 and `+0x210.x` = 1; then the technique (`nis`, `ghost` / `ghost_skatepark`, the item states) | R |
| `0x827C1870` | `EvaluateOpacityDistance(speed, low, high, out)`: t = clamp(max(0, speed - low.Speed) / (high.Speed - low.Speed), 0, 1), out = low + (high - low) t (all three fields) | R |
| `0x827C0FD0` | ctor: `+0x1F0` = `livingworld_models`(modelAttribKey), `+0x200` = `rendering` 0x51416546B54F421D, `+0x230` asset id, `+0x238` entity id, `+0x23C` asset type, `+0x240` = 1, `+0x260` (item state) = 0, `+0x264` = 0, `+0x268` = 1, `+0x26C` = 1, `+0x210` = (1, 0, 0, 0) (8232F660), `+0x244` = 0 | R |
| `0x827BC4C8` / `0x827C3C48` | `CreatePresDynamicObject`: GetModel(replay `+0x38`, the recipe), `cPresDynamicObject`(entity id, recipe, modelAttribKey = replay `+0x30`) -> `cLivingWorldSimplePresEntity` 827C1950 -> 827C0FD0 (entity type 0x42); then the local box is made the cube +-(largest extent) (culling) | R |
| `0x827BF090` | `LivingWorldPresentation::DoSimSubmit`: the replay record's `+0x30` / `+0x38` = the core data's `+0x100` (mModelKey) / `+0x108` (827C005C) | R |
| `0x826B8830` / `0x82C51E28` | `CensusMan::SpawnDynamicObject`: `livingworld_entities`(entity key), creation info `+0x10` = its `Model` RefSpec key; `DynamicObject` ctor: core data `+0xE0` = mEntityKey, `+0x100` = mModelKey | R |
| `0x82883828` | the editor's DMO spawn (catalogue, clone, commit): record `+0` = `Attrib::hash64("dynamicobjects")` | R |
| `0x82DFD7D8` / `0x827A68B0` / `0x827A6360` | GetBoundsCenter (vt+0x38) = `+0x110`; SetLocalToWorldMatrix: `+0x110` = local-to-world x m_localBC (`+0x100`); CalculateBoundsInfo: m_localBC = (min + max) / 2 of the LOD-0 parts' model boxes, w = 1 | R |
| `0x8280FD18` | TheProjectedLightMapManager's default: the registered asset at XBox2GraphicsMan `+0x12160` into the manager `+8..+16`, then 828101C0(10000, 100000, 10000, 100000); called by the render init 827FDAE8, the asset callbacks 82810080 / 82810158 and a skate.Park world's unload 828A2A08 | R |
| `0x82811B88` (from `0x826D35F8` at 826D4A20) | XBox2GraphicsMan ctor: `+0x12160` = RwHash64String of the boot's string 0x821D94B0 = **`missingtexture.Texture`** | R |
| `0x828023B0` | boot: loads `data\content/textures/globaltextures.rx2` (miscboot.big), which holds `missingtexture.Texture` (256 x 256 DXT1, the grey "MISSING TEXTURE" card with a red frame) | R |
| `0x82CF5A10` | the state factory: 8307DE88 = defaults + colorWriteEnable (+0x14) 0 (82CF6B04); 8307DE9C = BLENDCONTROL SRC_ALPHA / INV_SRC_ALPHA (colour and alpha), write mask RGB (827E0260(0, 1, 1, 1, 0)), alpha test on (+0x36), GREATEREQUAL, ref 1 (+0x28); 8307DDD0 = LESSEQUAL, z write, stencil ALWAYS / REPLACE ref 255 | R |

* **The fade (R)**: only while Presentation+0x2E658 (8279EBA0: = !IsSkatePark), i.e. in an open world (state 55 included); a park world
  never fades a DMO. d = |camera presentation position (CameraPresentation::GetMatrix of Presentation+0x2FD20, row 3) - GetBoundsCenter|.
  The distances: the low-speed record `73B6874C7B46C7C6` of the entity's `livingworld_models`, unless its Speed is below the high-speed
  record `9FCFDBEA56BA4733`'s, then EvaluateOpacityDistance by the speed (a missing field reads Attrib's null (0, 0, 0) at 830D0850).
  Opacity = d <= FullyOpaqueDistance ? (`+0x264` ? clamp(`+0x268`) : 1) : (far > near ? 1 - clamp((d - near) / (far - near)) : 1), then
  min with the spawn opacity `+0x240`; `+0x244` = opacity < 1; `+0x210.x` = opacity. `+0x264` / `+0x268` and a spawn opacity below 1
  are written only for pedestrians (`cPresPedestrian::UpdateFromReplayData` 827C2448, CreatePresPedestrian 827BBCE4, cNoSimPresPedestrian
  827C2C2C; stscan `scan3`): a DMO's opacity is the distance fade alone. Corrects 6.2.2 ("min with the forced fade").
* **Which collection (R, data from the user's db.big)**: every catalogue DMO is entity `dynamicobjects`, whose `Model` is
  `livingworld_models/dynamicobjects` (20F04D295272EE46): low = high = {75, 90, 0}: **opaque to 75 m, linear to transparent at 90 m**
  (pedestrians 45 / 55, vehicles 65 / 75, `default` 55 / 64). The near records AB48F75F / 7FD28112 are read and unused.
* **The speed (NOT FOUND, unreachable)**: |Presentation+0x2E5F0 + 16 k| x 3.6 (822F8628) with k from the entity id's top byte (`+0x238`:
  1 -> 0x2E5F0, 2..5 -> 0x2E5E0 + 16 s); no `lis` / `addis 3` + 0xE5E0..0xE62F access writes it (`scan4`). With every record's Speed 0 the
  low record is used as is, so EvaluateOpacityDistance never runs on the retail data.
* **`ghost` (R)**: technique 0xEFCD14BE ahead of the item states (after `nis`); `ghost_skatepark` 0x2C098A79 needs RenderMan+0x34786, the
  fade's opposite gate: unreachable for a DMO. dynamicobject (cull/techs.json): p0 8307DDA0 / 8307DE88 / 830782E0, p1 8307DDD0 /
  8307DE9C / 830782E0, both with PS 83084A30 = `dynamicobject_ghostPS`, a separate compile of the `default` program whose oC0.w =
  `i_params.x` (c16); alphatestdynamicobject has no `ghost` (I: SetTechnique keeps the previous technique, the state-0 one). Both passes
  are deferred after every single-pass key by 827FAF50 (6.2.3). 827C1188 does not call 0x827A6B58 (no sort-layer change for a DMO).
* **The open world's projected lightmap (R)**: TheProjectedLightMapManager holds its default there: `missingtexture.Texture` with
  828101C0's rows for the bounds (10000, 100000, 10000, 100000), so every open-world position projects to u, v ~ -0.11 (x, z = -2000..2000:
  -0.13..-0.09): the card's edge texel (134, 134, 134) with a clamped sampler, and the same grey with a wrapping one (u, v ~ 0.89 is the
  card's plain interior). `dynamicobject_highlightPS` (skatepark-based) takes min(light, projected.rgb) (listing 93): the held prop in
  state 55 (state 1 / 5 `highlight`) is lit at most 0.525 per channel. Which load stage list skips 828A21A0 stage 1 in an open world is not
  traced (I: a failed load would reach 8280FD18 too, through 82810080 / 82810158).
* **Port (round 12)**: `tools/generate_world_shader.py` + `dynamicobject_ghostPS` (technique 5 of `dynamicobject_defaultPS`; `i_params`
  -> `s3_dmo_params`, map.frag's global set from the vertex; `src/generated/world_native.glsl` regenerated from the user's bundle: three
  hunks, the new program body, its dispatch case and the technique switch line of `dynamicobject_defaultPS`; 32 roundtrips);
  `renderer/shaders/map.frag` (technique 5 = `ghost`, the opacity byte in the vertex, the ghost program's alpha, the pass-1 alpha test
  as a discard while `pc.mode.w` = 1; a material without `ghost` stays opaque, the diagnostic path takes the opacity: HOST);
  `renderer/include/skate3/render/vk_renderer.hpp` `DynamicPropRanges::ghost_first` (the default range ends there);
  `renderer/src/vk_renderer.cpp` (`make_pipeline` colour write mask; `dmo_ghost_depth_pipeline` = p0 (LESSEQUAL + write, no colour),
  `dmo_ghost_blend_pipeline` = p1 (LESSEQUAL + write, SRC_ALPHA / ONE_MINUS_SRC_ALPHA, RGB), unculled with map.frag's back-face drop;
  drawn after the world's blend draw, before the `foreground` items' passes (I: TU3 interleaves the multi-pass keys' pass 0s and 1s)
  and before the skater / board draws (TU3: after every single-pass key, characters included; the same image while the skater is nearer
  the camera than the 75 m where a prop starts to fade);
  the stencil 255 of p1 not reproduced: no reader in the open world's set 21); `tools/deck_viewer/main.cpp` (`dropper_live::load_fade`:
  db.big `livingworld_entities/dynamicobjects.Model` -> the two records; `fade_opacity` / `fade_distance` / `fade_byte`; `rebuild` draws
  the opaque props first, then the fading ones (technique 5 and the opacity byte in lightmap_uv.y), collision in prop order whatever the
  fade; `fade_tick` every presented frame redraws when a byte changes; the gate = !IsSkatePark with `set_world_skatepark`; `DMO_FADE` log;
  HOST A / B switch `SKATE3_DMO_FADE=0`); `viewer/src/retail_world.cpp` (a world without a park lightmap: `missingtexture.Texture` from
  miscboot.big globaltextures.rx2 (rows flipped like the park lightmap) as texture bank_id + 1 and the default rows at words 64..71 for
  every DMO material); `assets` `decode_named_rx2_texture` (the park texture reader for a named texture of a multi-texture RX2).
  No new installer input (db.big, miscboot.big, shaders_final.big). HOST: the camera = the last presented frame's render camera; the box
  centre = the render-vertex AABB's (I: the model's stored box); the opacity in 1/255 steps; the EvaluateOpacityDistance speed 0 km/h.
* **Verified** (hidden, `build-parkvalid` Release, fresh MSBuild of the deck viewer and ALL_BUILD; ctest 160 / 160; PNGs + logs in the
  session scratchpad `ghost12/runs/`): University, a picnic table 20 m ahead of the spawn (`--spawn-yaw 114.54 --dropper-live-test
  PicnicTable,20,0`) seen by `--fixed-camera` 45 degrees above the same line (looking 15 m beside it: the sign-up prompt sits at the
  screen centre) at 60 / 80 / 84 / 88 / 95 m (`ud60..ud95.png`, crops `ud_strip.png`): `DMO_FADE ... camera distance 80.0089 m: ghost
  opacity 0.666667`, 84.0087 -> 0.400000, 88.0089 -> 0.133333, 95.0087 -> 0; the table opaque at 60 m, see-through at 80 / 84, barely
  there at 88, gone at 95; A / B at 84 m (`SKATE3_DMO_FADE=0`, `ud84_off.png`): the opaque table, 490 pixels differ (the table and the
  two restored barriers ~95 m out); the 84 m pixel = 0.4 table (off run) + 0.6 ground. `--no-aa` the same (`ud84_msaa_noaa.png`).
  State 55 (`--menu-screen ObjectDropper`): held barrier (`400:option,430:select` at 470, `item state 1 -> technique 1`, `u55_held.png`)
  vs the white slot (`u55_held_off.png`, pair `u55_held_pair.png`): 2668 pixels differ (max 50), all on the held barrier's sun-lit faces
  ((252, 191, 147) -> (242, 167, 130) mean: the min with 0.525); placed + hovered (`...,470:pad=a/1` at 540, `u55_hover.png`: state 0,
  `default`); refused (`...,450:pad=down/17` at 500, `u55_bad.png`: red `highlight`). Park world (Starter Full): editor state 53
  catalogue (`60:option,80:select` at 110) pixel-identical with and without `SKATE3_DMO_FADE=0`; riding with a live kicker within the
  run-to-run noise (A / A 279 pixels > 8, A / B 359 / 98). `--validation`: 0 messages (University MSAA and `--no-aa`, state 55, Starter
  Full). Regression (a) the 332 reference lines identical (2 more at-rest lines at the end, as in round 11), (b) the first 120 identical.
  `private/parks/*.layout` restored / unchanged. Seen in passing (not this item): an opaque DMO at ~84 m (`ud84_off`) is much darker
  than at 60 m (`ud60`): the `default` program's CSM / world-shadow lookups beyond their maps (research/SHADOWS.md 8's samplers, I).

#### 6.2.6 Round 12: the park-world shadow set and the motion blur's previous camera (2026-11-07, IDA copy `sk83_tu3-pe-csm12.i64`, dumps + `csm.py` in `research/private/tu3/symbols/pe-csm12/` run1..run9)
Labels R / I / NOT FOUND.

* **Shadows (full table: research/SHADOWS.md 9)**: every park world (riding and editor state 53) runs 827FFFB0 with S+0 = 1 and
  `rendering/csm_park_edit`: the near set's values are cascade_shadowmap's (inherited); g_CSMExpBias = (0.008, 0.008, 88) and the world
  collection's S+240 / S+244 / g_DynamicShadowColour / g_ExponentialShadowColour / g_SelfShadowColour reach the receivers; the near
  cascades 0 / 1 hold only character-type entities (827FC4D0 mask 0x2F80; cascade 2 none) and a far exponential set of two cascades
  (18 / 50 m, the shadow view's DynObj 0x42 entities: DMOs and every TerrianPresEntity) is drawn first and blurred in log space into the
  1024 x 512 +128 = shadowAtlasExponential, which the park programs read (environmentpark*, dynamicobject_skateparkPS / highlight, the
  `*_skateparkPS` environment / character programs). This replaces 6.2.3's "exponential atlas inert / white slot" for park worlds: in
  an open world g_CSMExpBias is 0 (the term is exactly 1) and the atlas is cleared.
* **The previous camera (R unless marked)**:

  | address | role | label |
  |---|---|---|
  | `0x827F3418` | SetParameters_MotionBlur: GetMatrix and GetMatrixPrevious of the CameraPresentation (Presentation+0x2FD20); previous := current when PostFX +0xD5C & 0x400 (effect 0x400 = RenderMan+0x34785, the FE back-end state, 8279EB80) or CameraPresentation +0x1220 (the ghost camera) | R |
  | `0x827E1E30` | GetMatrixPrevious: +0xF52 (shot cam) -> +0xFA0; +0x10D0 (ICE) -> +0x1090 and +0x1080 -> +0x1040 (the matrices GetMatrix 827A0C70 returns too: no blur); else `82672178` + 0x40 | R |
  | `0x82672178` | the current interpolated frame: +0xE70 (mManualCam) while +0xF50 or the count +0xE40 is 0, else +0x40 + 0xE0 x mCurrent (+0xE64) | R |
  | CameraFrame (0xE0 bytes; 828E1588, partial type) | +0x00 mMatrix, **+0x40 mMatrixPrevious**, +0x80..+0xB0 velocity / angular velocity / anchor / reference point, +0xC0 FOV, +0xC4 / +0xC8 framing, +0xCC near plane, +0xD0 mMotionBlurMultiplier, +0xD4 byte taken from frame B (the hard-cut flag: I, by DoSimRestore's use) | R / I |
  | `0x8279FEE8` | DoSimSubmit (sim side, PresentationObj::SubmitNow 827A7D28): the camera manager's frame (`82530120`: CameraManager +0x140 while +0x29C, else +0x20), one per submit; a ghost replay in sync state 6 replaces it with Ghost::GetSimulationCamera(the sim tick) | R |
  | `0x827A0080` | DoSimRestore (render side, with `percent`): mInterpolatedData[k] = CameraFrame(previous submit's frame, this submit's frame, t), t = percent, or 1.0 / 0.0 (the DEFAULT_DECAY_TIME / MIN_WET_DRY_MIX labels, 1.0 / 0.0) when the newer frame's +0xD4 is set (by the restore data's sign bit +0x30); mCurrent kept modulo the count | R |
  | `0x828E1588` | the interpolating ctor: **mMatrix = Lerp(A.mMatrix, B.mMatrix, t) and mMatrixPrevious = Lerp(A.mMatrixPrevious, B.mMatrixPrevious, t)** (828E0FD8), the scalars / vectors linear, +0xD4 from B | R |
  | `0x8252FEB0` / `0x82DF68A0` | the camera manager update (caller 8285A3C0): +960 += 0.016666668 per call; GameCameraManager::UpdateCameraManInstances runs the Iris cameras with dT 0.016666668: a 60 Hz camera sim (I: one update per sim tick) | R / I |
  | `0x827FF1D0` | RenderMan+337 set: presentation interval 2 and +214904 = 30 (30 Hz), else 1 / 60 | R |
  | writer of mMatrixPrevious | inside the camera instances (BasicCamera vtable 0x82316408 +32 = 828E0490 and the Iris cameras): NOT FOUND. I: the camera's mMatrix of the previous camera tick | NOT FOUND / I |

  So the blur's camera motion is one camera-sim tick at the frame's interpolation phase, independent of the render rate; a hard cut snaps
  the interpolation (whether the camera sim also resets mMatrixPrevious on a cut is NOT FOUND); effect 0x400 and the ghost camera reset it.
* **Port**: `tools/deck_viewer/main.cpp` keeps `camera_previous2` (the tick before `camera_previous`); each frame's previous camera =
  (camera_previous2 -> camera_previous) at the frame's alpha, the current camera while held (pause / menus: I that the pause menu is
  TU3's FE back-end state, effect 0x400), both reset with the HOST cut (`s.reset`: I); `DebugViewer::set_gameplay_camera_previous`
  (cleared by set_gameplay_camera); `debug_viewer.cpp` builds `FrameParams::motion_previous_view_projection` with this frame's
  projection (827F3418's single Pj) when the frame draws the host's gameplay camera; `vk_renderer.cpp` `write_park_post_uniform` uses it
  (HOST fallback without one: the previous drawn frame, e.g. the editor's GodHand camera, CAS, scripted diagnostic cameras). HOST A / B
  switch `SKATE3_MOTION_FRAME_PREVIOUS=1`; diagnostic `SKATE3_MOTION_TRACE=<n>`.
* **Shadow receivers outside the maps (R, research/SHADOWS.md 9.3)**: the DMO / character effects sample shadowAtlasDepth and
  shadowWorld through sampler state 8307E02C (82CF5A10: point, D3DTADDRESS_BORDER, white border; dynamicobject 82CD1098 ids 0 / 1),
  dynamicobject_defaultPS has no range test on shadowWorld and its CSM part compares against 0 outside every cascade: a DMO beyond the
  world-shadow map is lit. The port sampled with clamp-to-edge, which repeated the map's edge casters onto far receivers (the open-world
  DMOs dark at 80 m); now the border-white sampler (and 8307E028 for the exponential atlas).
* **Verified (round 12)**: `SKATE3_MOTION_TRACE=25`, Starter Full after a 200-tick push, hidden run at ~29 fps: the blur's previous
  camera is one 60 Hz tick (e.g. 0.0050 m / 9.0e-5 rad at frame 50) where the previous drawn frame was two (0.0104 m / 1.9e-4 rad): the
  delta no longer follows the frame rate (at 144 fps the drawn frame would be 0.4 tick). `--record` runs (one tick per frame) are
  unchanged by it (`csm12/rec_on` vs `rec_off`: the ground, skater and his shadow identical). Validation 0, regressions (a) / (b)
  identical, ctest 160 / 160.

#### 6.2.7 Round 13: the park world's `skatepark` receivers, the alpha-tested casters, the editor's previous camera (2026-11-07, IDA copy `sk83_tu3-pe-recv13.i64`, dumps + `recv.py` in `research/private/tu3/symbols/pe-recv13/` run1..run12; full table research/SHADOWS.md 10)
Labels R / I / NOT FOUND.

* **82792900 is `Sk8::SkyPresEntity::Update` (R)**: its only IDA data reference (82349618) is a .pdata entry; the image's dword scan finds the
  pointer once, in SkyPresEntity's vtable 82310C60 (+0x10; ctor 82792420). The static world's own Update is **`82791CC0`** (not an IDA
  function before this round), +0x10 of WorldPresEntity (82310BB0), WorldPresEntityOptimesh (82310C08) and LooseWorldPresEntity (82310CB8):
  SetTechnique 827A5A78 with `skatepark` 0x935F85F9 while RenderMan+0x34786 (the world's IsSkatePark), else `default`. SceneRenderView
  vt+8 (`827FA7F0`, every render tick) calls vt+16 for every visible entity. Characters: SkaterPresEntity / ColorizedSkaterPresEntity
  `827823D8` (CACPresEntity 82793B70 calls it): `nis` / `ghost(_skatepark)` / `skatepark` / `default` by the same byte (R).
* **So in every park world (riding and state 53) the static ground and walls and the characters draw with `skatepark` (R)**: the environment
  `*_skateparkPS` = `default` + the far set (shadowAtlasExponential, CSM_Mat_Row*_Exp, g_CSMExpBias, g_ExponentialShadowColour) +
  g_DynamicShadowColour; the characters' read the park's projected lightmap and the far set. Effects without a `skatepark` technique
  (sky, trees, water, the pieces' environmentpark*, hair) keep their `default` pass (the generated SetPass returns on an unknown key: R).
* **Ported**: `tools/generate_world_shader.py` (`SKATEPARK_ENVIRONMENT`: the ten environment `*_skateparkPS` the port's world uses;
  exponential atlas through 8307E028 = binding 13, 82CCC910 R), `tools/generate_character_shader.py` (`SKATEPARK_EFFECTS`: the ten
  character `*_skateparkPS`, each read from its material's `default` bank by name (HOST adapter: the bank keeps the `default` register
  layout), the projected lightmap = the frame's texture id with a V-flip bridge and the clamp sampler (8307E034 R), the far set and
  g_SelfShadowColour from the frame; `s3_native_character_program` / `s3_native_character_skatepark`), `viewer/src/retail_world.cpp` (bank
  word 26 = 2 + word 27 = the `skatepark` program for every static world material; the park's projected lightmap pushed for the
  characters too, `RetailWorldLighting::projected_*`), `renderer/shaders/map.frag` (word 27 for word-26-2 materials while park_flags.x;
  the characters' `skatepark` program while park_flags.x; ShadowFrame `park_projected[2]`, park_flags.y = the texture), `vk_renderer`
  (`ParkShadowParams::projected_*` -> the frame block), `debug_viewer.cpp` (from the world lighting). Both generated files regenerated
  from the user's bundle (world: 42 roundtrips, the 32 earlier bodies byte-identical; characters: 22 programs, the 12 earlier
  byte-identical; banks / sidecar / programs-meta unchanged). No new installer input.
* **Alpha-tested casters (R, ported)**: the `shadow` technique of environmentparkalphatest / alphatestdynamicobject binds `*_simpleVS` and
  `*_shadowPS` (kill where diffuse alpha < 0.12, 0x3DF5C28F; colour writes off), no culling, sampler 8307E020 (wrap, anisotropic x4, linear
  mip): `renderer/shaders/shadow_caster_alpha.vert / .frag`, `vk_renderer` `shadow_alpha_caster_pipeline` (map layout, per layout) and
  `draw_caster_run` for the far set's runs and the open world's near-set props (each run with its `shadow` cull; HOST sampler = the map's
  base sampler, aniso 8); HOST A / B `SKATE3_SHADOW_ALPHA_SOLID=1`.
* **Held item in state 53 (R)**: 827FC4D0's near test (type & 0x2F80) excludes the held piece's TerrianPresEntity / the held DMO's
  cPresDynamicObject (0x42): its shadow is the far set's soft one, which the ground now receives.
* **The editor's previous camera (R)**: the GodHand camera reaches CameraPresentation through SetICEMatrix 82530C68 from the render hand-off
  8288DF10 (once per render tick); SetICEMatrix moves the last call's matrix (+0xF60) to +0xFA0, which GetMatrixPrevious returns while
  +0xF52 (set on the editor's entry, with the reset +0xF53: the first call's previous is itself). The port's previous-drawn-frame fallback
  is that rule; `write_park_post_uniform` now also resets on the frame the host's tick camera stops (the entry). The gameplay cameras'
  CameraFrame +0x40 writer stays NOT FOUND (BasicCamera vt+32 828E0490 copies only +0x20..+0x5F).
* **Verified** (hidden, `build-parkworld` Release; research/SHADOWS.md 10.3, PNGs in the session scratchpad `recv13/`): editor state 53
  free cam / catalogue: the pieces' soft shadows on the hall's ground (24k px); Starter Full with a live picnic table: its ground shadow
  appears (`table_ab_pair.png`); the skater through `*_skateparkPS` slightly darker in shade; DownTownSkatePark full's planter trees cast
  through the alpha pass (2288 triangles, 1408 atlas texels vs solid); University unchanged within noise; regressions (a) / (b) identical;
  ctest 160 / 160; validation: 2 messages per run from the parallel ribbon work's pipeline interface (Location 2), none from this change.

### 6.3 Ribbons (outlines + labels) for placed pieces: R
`0x82866AD8` (render list update, from `0x82865E68`) rebuilds a `cVisualIndicatorGroup` every frame: for each terrain piece with a dynamic-locator-free record whose `+240` id != -1 (first 32 only): `AddLocationIndicator(locationId = piece+148, ribbonIndicatorKey, ribbonTechniqueKey)` with the piece matrix + extents (`piece+176`). Keys by `piece+0xE4` (selection state, 1..5):

| piece state | `ribbon_spline_colour` (texture) | `ribbon_spline_technique` |
|---|---|---|
| 0 / >= 6 | blue 54603FFC31D8DBF3 (`visual_indicator_blue.Texture`) | maskstencil 52823420F064B586 |
| 1 | green 58778BCA1505DE75 (`visual_indicator_green`) | maskstencil |
| 2 | blue | foreground_noblur C1B52E42FF31116F |
| 3 | blue | foreground_blur 0EA3168B6D06FB4A |
| 4 | blue | foreground_noblur |
| 5 | red 5D7D090ED988F3D3 (`visual_indicator_red`) | foreground_noblur |

(Round 10, 6.2.3: the spline effect's techniques and states for these keys, the I mapping of `foreground_noblur` / `foreground_blur`, and their place: the scene view's key list before the post effects. **Round 13 below: the mapping is R, the place is the VI render 0x827AFC80, not the scene view.**)

If `T+15268 == 1` (ribbon labels on) it also formats a localised label from the piece's recipe description (`0x8287E930` -> `0x82881750` -> `FormatString`), up to 64 chars, anchored at `matrix.pos + (0, halfHeight * 0.5, 0)`, 32 labels max.

#### 6.3.1 Round 13: the location ribbons' techniques, programs, geometry and labels (2026-11-07, IDA copy `sk83_tu3-pe-ribbon13.i64`, dumps + `ribbon.py` (parked_dump.py + vtable decompile, `SHADE_CTX` disassembly windows) in `research/private/tu3/symbols/pe-ribbon13/` run1..7; shader listings with `skate3_xenos_translate` in the session scratchpad `ribbon13/shaders/`)
Labels R / I / NOT FOUND as above.

| address | role | label |
|---|---|---|
| `0x82866AD8` | per terrain piece whose `+0xF0` key is a terrain_vi collection (class D01B99210BA7323C; field 4D9046773E165576 -> the ribbon_indicator): the switch on `+0xE4` (0x82866C90..0x82866D48, table above), then `AddLocationIndicator(&piece+0x94, &indicator, colour, matrix, technique)`; matrix = matrix A (or B while `+0x80`) with row 3 = row 3 + rows . **piece+0xB0** (the model AABB centre); the loop stops after 32 *labels* (r17 counts labels only: "first 32 only" above was wrong) | R |
| `0x82865108` | piece ctor: `+0xA0` = model+0x50 - model+0x40 (extent), `+0xB0` = (model+0x40 + model+0x50) * 0.5 (IDA prints the vaddfp128 / vsubfp128 VA operands with bits 5 / 6 swapped: v83 / v80 / v79 are v51 / v48 / v47) | R (code), I (model+0x40 / +0x50 = the RX2 0x00EB000D object's +0x60 / +0x70, park_validity.hpp) |
| `0x82D4F0B0` | cVisualIndicatorGroup::AddLocationIndicator: record +0 matrix, +64 ribbon_indicator key, +72 colour key, +80 technique key (-1 -> hash64 `default`), +88 = 1; an rbtree keyed by the location id | R |
| `0x827A9E18` | VDWriter::AddLocationRibbon: indices of the ribbon_indicator / colour / technique (rbtree finds) packed into `eastl::fixed_vector<VDWriter_LocationRibbon, 22>`: **at most 22 location ribbons** | R |
| `0x827AC180` / `0x827AC460` | the ribbon_spline_technique collections (class 92DFCA04E8F18702): a key -> index map / one Attrib::Instance each (VIPresentation init 0x827AD1C0 at +13332); no field is read anywhere (the collections have none) | R |
| `0x827AEF08` | VIPresentation (from Update 0x827AFA28): for each VD location record (+0x1DE0 + 96 i, count +0x1DD4, at most 22; +64 spline, +72 colour, +80 technique, +88 visualindicators key): GetSpline, SetLocalToWorldMatrix, front texture -> SplineIndicator+0x14 (GetFrontTextureAsset 0x827ACFE8: the colour collection's layout text 8E38A3CD0186F8DA), back -> +0x18 (0x827ACF38: field FF4DCA217E05B9BC), fallbacks VIPresentation+28 `visual_indicator_orange` / +32 `visual_indicator_background` (0x827AD1C0); **technique pair +0x1C78 (front) / +0x1C7C (back) by comparing the key: maskstencil -> `default_maskstencil` 0x4D79F205 / `darken_maskstencil` 0x544EE035; foreground_noblur -> 0xA885326F / 0x9802B3D5 and RenderMan+0xE00 = selection[3] (0x82780960) when the colour key is red 5D7D090ED988F3D3, else selection[0] (0x827808C8); any other key -> the maskstencil pair while Presentation+0x7FFC, else `default` 0x2EA8FB98 / `darken` 0x8DB32DC8**; then Cull / Update | R |
| Presentation+0x7FFC | = render mailbox +300 (mailbox = Presentation+0x7ED0: 0x8279E350 calls 0x8288DF10(this + 32464); the gizmo's +40 gate is the decompiler's `mBuffer[324]`, this byte `mBuffer[584]`) = GodHand+6048 (0x8288DB00: the catalogue's UI mode). Also read by the FE blur ramp 0x825D8E68 (its "dark flag": tint floor 30) and 0x827C1188 | R |
| `0x827B1378` | SplineIndicator init: techniques `default` / `darken`, +0x1C74 = 1 chunk | R |
| `0x827B1B70` | SplineIndicator::Update(settings = record +88): i_intensity (+32) = (vi+68, vi+92) (a random flicker when 73C438B920B596A9); i_clipvalues (+48) = (w4, w5 - w4, w6, vis - w6) with w = the PointNegGraphData4 51573D0DA2F211E1 words, vis = w7 (x 10 while RenderMan+0x34786); camera distance > vis: not drawn (+7281 = 0); +7283 = 5D92E494915216BD; with it i_spline_pos_offset +64 / +80 = (0, 0, -/+w), +96 / +112 = (0, -/+w, 0), +128 / +144 = (-/+w, 0, 0), w = ((vi+64) * 0.5 + (vi+60) * 0.5) * 0.5 | R |
| `0x827AFC80` | the VI render, called by the RenderMan frame 0x827FF7D0 between 0x82799418 and the gizmo (**not** the scene view's key list: corrects 6.2.3's "drawn by the scene view in key order (I)"); skipped in NIS / replay; over the four lists (+0x6C hash, +0x90 location ribbons, +0xFC, +0x190) `0x827AFBE8(indicator, 0)` for every indicator, then `(indicator, 1)` for every indicator | R |
| `0x827AFBE8` | if +0x1C72 && +0x1C71: SetTechnique(a3 ? +0x1C78 : +0x1C7C) (scope vt+4 = 0x82CE8FC0), **SetPass(0)** (vt+8 = 0x82CE9080), indicator vt+8 Render(a3, scope): only pass 0 of the two-pass techniques is ever drawn | R |
| `0x82CE89D0` / vtable `0x82325B38` | splineEffectInstance (effect 0x269D9CAA, factory 0x82CA6150): SetTechnique 0x82CE8FC0 stores the key (+48) and the pass count (+68: 2 for 0xA885326F / 0x9802B3D5, else 1; an unknown key -> `default`); SetPass 0x82CE9080 = the generated pass table (states: 6.2.3's table) | R |
| `0x827B2200` | SplineIndicator::Render: stream 0 = the Spline's vertex buffer (spline+24), triangle strip (D3DPT 6) of spline+0x968 vertices; constants by FNV-1 name: i_matWorld 0x7DDF552B (+0x1C30, 4), i_intensity 0xF8CB054C (+32), i_clipvalues 0x12519A1D (+48), i_diffuse 0x9C1D9BBD = front (+0x14) for a3 = 1 else back (+0x18); per chunk of 142 vec4 (+0x1C74 chunks): i_cp 0x4AA1607C (+0xB0 + 0x8E0 k), i_spline_pos_offset 0x2ECF906D (+64, 2), commit 0x82CA5D10(scope, 3), draw; with +0x1C73 again with +96 and +128 | R |
| `0x82865898` / `0x825CC4F8` | the labels flag T+0x3BA4: 1 in the terrain manager ctor; SetMode: entering mode 2 (catalogue) 0, leaving it for a mode other than 5 / 6 1 (also the inlined copies 825C84A8, 825C9818, 825CAC18, 825CB440, 825CBB18, 825CF360) | R |
| `0x82881750` / `0x8287E930` | label text: "ID_SKATEPARK_OBJECT_" + upper(the model name's token after its 3-character prefix, up to the next "_"), else "#" + name; hashed h = 33 h + c from -1, LocalizerManager::FormatString, 64 chars; at origin + (0, piece+0xA4 * 0.5, 0) (world up), 80-byte records at render list +0x18F00, count +0x19904 | R |
| `0x82869488` / `0x82805B68` | the labels' draw: from the gizmo function 0x8277F838 after the gizmo, inside its mailbox +40 gate; per record 82805B68(text, position, "futuraheavy", white, ...): drawn only between 2.0 m and a distance argument, scale lerped over the distance, alpha ramps near and far; 0x82805938 draws. **Round 14 (6.3.2): traced; the near ramp ends at 4.0 m (0x82257308: the IDA name `__real_40a14518` is stale), not 5.04** | R (gate, font, colour, round 14: everything) |

* **Programs (R, `shaders_final.big` listings)**: spline_defaultVS evaluates a uniform cubic B-spline (basis / 6, c254.x = 1/6) of i_cp[a0 .. a0 + 3], a0 = floor(stream.x), t = frac(stream.x), transformed by i_matWorld, + i_matWorld . i_spline_pos_offset[trunc(stream.z)]; o0 = i_intensity, o1 = (stream.y, stream.z, fade) with fade = min(1 - sat((z_clip - clip.z) / clip.w), sat((z_clip - clip.x) / clip.y)). spline_defaultPS: rgb = sqrt(|tex.rgb^2 * i_intensity.x / tex.a * fade|), a = 1; spline_darkenPS: rgb = sqrt(|tex.rgb^2 * i_intensity.y|), a = sqrt(|tex.a * i_intensity.y * fade|).
* **Data (R)**: the park ribbon_indicators (teleporter_start1 / end1 / spawner, parent `skatepark` 96268873146B7250) use visualindicators `smallarrow` 8B41719B1F829FEC: w4..w7 = 4.2345, 13.355, 100, 100 (park: clip (4.23, 9.12, 100, 900)), +60 0.2, +64 0.15 (w = 0.0875 m), +68 1.0, +92 0.7, cross True, flicker False. The ribbon_spline_colour fronts / backs: `visual_indicator_{blue,green,red}.Texture` / `visual_indicator_bg_{blue,green,red}.Texture`. The marker models' 0x00EB000D AABB: (0, 0, -6) .. (6, 3, 0) for the spawner and the teleporters, so the ribbon origin is 3 / 1.5 / -3 m from the piece's pivot. Consequence: a marker in the catalogue preview sits |extent| / tan(pi / 8) = 21.7 m from the eye; the near fade (z 4.23 .. 13.36) hides ribbons closer than ~4 m.
* **Port (round 13)**: `renderer/include/skate3/render/ui.hpp` (`RibbonProgram`, `RibbonDepthStencil` per `RibbonBatch`); `renderer/shaders/ribbon_spline.frag` (the two programs + the `*_maskstencil` test on the mark), `ribbon_mark.frag` (stencil 128 of the foreground ones), CMake shader list; `renderer/src/vk_renderer.cpp` (`ribbon_spline_layout` = APT set + the mark set, four scene pipelines: 8307DDE4 / 8307DDF0 GREATER_OR_EQUAL no write, 8307DDB8 ALWAYS + write, with the exact 8307DEE4 / 8307DEE0 colour and alpha factors through a new optional `make_pipeline` blend argument; the ribbon vertices uploaded before the scene pass; a mark pass before the scene pass (the items' 0x14D5E4F4 / 0x1202B885 ranges + the foreground ribbons) whenever spline ribbons are drawn; the foreground ribbons added to the post-scene mark (edge pass, masked FE blur, the uber's stencil read); the edge pass also runs for foreground ribbons alone); `viewer/examples/park_editor_host.hpp` (`RibbonSettings` from the indicator's visualindicators, `ribbon_colour` / `ribbon_depth_stencil`; a terrain GodHand item's bounds from the model AABB, as vt+16 / vt+20, instead of the render vertices: the markers have none); `tools/deck_viewer/main.cpp` (the colour textures by the collections' front / back names; the marker list with TU3's states (hover / group 1, held 1..5, else 0) in location-id order, held last; the 22 cap; the visible distance; the origin at the rows applied to the AABB centre; i_intensity and the per-vertex clip fade in the vertex colour; three strips along the local z, y, x when the cross flag is set; every ribbon's back batch with the darken program, then every front batch with the default program, each with its depth-stencil state; RenderMan+0xE00 from the foreground_noblur ribbons; the HOST blue debug box around the markers removed; `SKATE3_RIBBON_FADE=0` HOST A / B).
* **HOST / I left**: the strips are built on the CPU from the port's sampled cubic segments (TU3: the B-spline of the Spline's control points per vertex of its own stream; the curve parameterisation, the stream's u and the triangle-strip topology are not ported); z_clip is taken as the view depth (TU3: (d - near) f / (f - near)); the stencil is a colour mark, made before the scene pass with every foreground ribbon (TU3 marks a foreground ribbon in its own pass, so a maskstencil ribbon earlier in the list draws its darken pass unmasked by it: I); the ribbon order after the location-id sort (GetVisibleIndicators / the VD reader not traced: I); the labels are not drawn (a 3D text path 0x82805938 the port lacks). **Round 14 (6.3.2): the B-spline vertex program, its stream (u, the strip topology) and the labels are ported; the ribbons sat mBC (the spline's own bounds centre) too high / off-centre before.**
* **Verified** (hidden, `build-parkvalid` Release, Starter Full, `--menu-screen ObjectDropper`, two `--park-test-piece` teleporters (start at -58, 2, 2, end at -62, 2, 6); PNGs in the session scratchpad `ribbon13/`; `--validation` 0 messages, MSAA and `--no-aa`): `free3.png` placed (state 0: blue `*_maskstencil`); `move3.png` / `hover5.png` hovered (1: green, after a catalogue round trip `60:option,90:back` then `lstick=0.5/1` 30 frames); `held2.png` / `held5.png` picked up and refused (5: red, 0xA885326F / 0x9802B3D5 over the ramp, the edge pass's red band = selection[3] through RenderMan+0xE00); `valid2.png` moved to a free spot (2: blue foreground + blue band); `catm5.png` the catalogue on Other / Teleports / Teleport Start 1 (4: the preview's ribbon sharp over the masked FE blur, the placed ribbons blurred); `catp1.png` the catalogue at the category level (the placed ribbons blurred); crop `cmp_right_door.png` (states 0 / 1 / 5). The premade quarterpipe preview pose is unchanged by the AABB bounds (`qp_after3` / `qp_after6`: the same pose 50.29 m from the eye). ctest 160 / 160 (fresh ALL_BUILD); regressions (a) (the 332 trace lines identical to
  `pads_fused.log`) and (b) (the first 120 identical to `full_final2.log`) with the shared scratch profile; `private/parks/*.layout` unchanged.
* **Seen while testing (not changed, other areas)**: after `--menu-screen ObjectDropper` the GodHand stays in mode 0 (no cursor / camera input) until the FE mode changes once (a catalogue round trip sets mode 1); in hidden runs the rendered view stops following the GodHand camera once the skater body is gone (DebugViewer::update_camera follows `gameplay_camera` only while `body(skater)` exists: `RENDERCAM ... low 1 target 0`), so these screenshots keep the entry view while the GodHand eye moves.

#### 6.3.2 Round 14: the ribbon labels' text path and TU3's spline vertex program (2026-11-07, IDA copy `sk83_tu3-pe-label14.i64`, dumps + `label.py` (ribbon.py + `SHADE_FLOATS` / `SHADE_DWORDS`) in `research/private/tu3/symbols/pe-label14/` run1..14; font shader listings with `skate3_xenos_translate` in the session scratchpad `label14/shaders/`)
Labels R / I / NOT FOUND. Float constants were read from the image (`private/menu/tu3-mapped.bin`, base 0x82000000) at the address each
`lis` / `lfs` pair builds, and cross-checked in the IDA copy: **several IDA names are stale symbols from another build** (`__real_41300000`
holds 12.0, `__real_40a14518` holds 4.0): names are not values.

| address | role | label |
|---|---|---|
| `0x82869488` | per label record (80 bytes at render list +0x18F00: +0 position, +16 text; count +0x19904) `0x82805B68(text, pos, "futuraheavy", &white, f1 0.123 (0x82184000), f2 24.0 (0x8208EBF0), f3 12.0 (0x820B4124), f4 60.0 (0x821FF080), f5 70.0 (0x8218155C))` under the list's critical section | R |
| `0x82805B68` | d = \|pos - CameraPresentation::GetMatrix row 3\| (rsqrte + 2 Newton steps, 0 for d^2 = 0); nothing unless 2.0 (0x82060C50) <= d <= f5; alpha k = (d - 2.0) * 0.5 (0x8209975C) below 4.0 (0x82257308), 1.0 - (d - f4) / (f5 - f4) above f4, else 1.0 (0x8231A844); colour = (r, g, b, a * k); size = (d - 2) / (f5 - 2) * (f3 - f2) + f2 (24 at 2 m, 12 at 70 m); `0x82805938(text, pos, font, size, f1, colour)` | R |
| `0x82805938` | clip = (pos, 1) x the matrix at GraphicsMan +0x78E0 (the scene camera's view-projection: ChaseArrowMan::Update 825E2738 projects with it too, I); skip if w = 0 or z / w < 0; screen = ((x / w + 1) * 0.5 * W, (1 - (y / w + 0.123 + 1) * 0.5) * H) with W / H = GraphicsMan +0x11FE8 / +0x11FEC (XBox2GraphicsMan::Init 0x8280A200: 1280 x 720 in HD); font = cFontManager (+0x441C0) `0x82809168("futuraheavy")`; saved = font->GetScale (vt+0x18); camera index 2; SetColor (vt+0x1C); SetScale_2(size, size) (vt+0x10); SetTestDepth(1) (vt+0x3C); m_writeDepth (+0x6A) = 1; **CenterText_3(x, y, z / w, text)** (vt+0x8C); SetTestDepth(0); +0x6A = 0; the camera index back; SetScale(saved) (vt+0xC) | R |
| `0x82803940` ViewMan::Init | camera 2 = ortho, SetOrthoMatrixScreenSpace(1.0) = `D3DXMatrixOrthoOffCenterLH(0, W, H, 0, 0, 1)`: pixels (y down) to clip, z passed through; camera 1 the same with far 10000; camera 4 the 60-degree perspective | R |
| `0x82809168` / `0x82809308` / `0x82808AE8` | cFontManager: the font table at 0x830680D0 (36-byte rows: FileName, AptName, base scale x / y, offsets, a float, the cFont*), picked by FileName (StringNoCaseCompare), loaded on first use: `ReadHeader` 0x82807870 (`data\fe\fonts\<name>.bmpFont`: Ascent, LineHeight, GlyphMetricsMap of 9 ints = tGlyph {width v4, height v5, u v2 + v6, v v3 - v7, advance v8, xoffset v6, yoffset -v7}, CharMapSet), `LoadTexture` 0x82807EA0 (`data\fe\fonts\<name>.rx2`, `<name>.Texture`; m_UVScale = 1 / width, 1 / 2^ceil(log2 height); m_fontType = 2), SetBaseScale(ScaleX, ScaleY); InitializeFontDetails reads the fe_fonts_group's Fonts (up to 12; db.big fe_fonts rows: layout +4 FileName, +8 AptName, +12 ScaleY, +16 ScaleX, +20 OffsetY, +24 OffsetX, +28 a float), the group's first font gets 0.8 / 0.8; futuraheavy (second in every group) = **0.028 / 0.028** | R |
| cFont (type `Sk8::Render::cFont`, vtable 0x82311EE0) | +0x50 m_offset (0), +0x60 / +0x64 m_UVScale, +0x68 m_drawShadow (0 since the ctor 0x82805CF0), +0x69 m_testDepth, +0x6A m_writeDepth, +0x80 m_baseScale, +0x90 / +0x94 m_scale (SetScale_2 0x828060D0: base x the argument), +0xA0 m_color, +0xB0 m_shadowColor, +0xC0 m_colorToUse, +0x120 m_matTranspose (identity), +0x160 m_fontType, +0x164 mAscent, +0x170 the texture | R |
| `0x82806B48` / `0x828064B8` / `0x82808388` | CenterText_3: x -= TextExtent_7 (0x828075F8: sum of advance * m_scaleX over FindChar of every byte) * 0.5; Text_5: + m_offset * m_scale, the shadow copy first if m_drawShadow (m_shadowColor at + m_shadowOffset); 0x82808388: colour (m_color, or m_shadowColor) -> m_colorToUse; effect 0x828093F0(writeDepth, testDepth, fontType); i_diffuse 0xA02D9166 = the texture, i_matWorld 0x7DDF552B = m_matTranspose, i_colour 0x4DF031DD = m_colorToUse; a D3DPT_QUADLIST batch of 5-float vertices (x, y, z, u, v): per byte (FindChar 0x82807400: extsb + 16 bits, so a byte >= 0x80 and a missing code give the zero glyph `tMissingCharGlyph`) left = pen + xoffset * sx, top = y + (yoffset + mAscent) * sy, right = left + width * sx, bottom = top + height * sy, u0 = u * UVx, u1 = (u + width) * UVx, v0 = v * UVy, v1 = (v + height) * UVy, all at the label's z; pen += advance * sx ('\|' icon codes: not in the labels) | R |
| `0x828093F0` / `0x82CDB7E0` | the font effect's technique by (writeDepth, testDepth, type): labels (1, 1, 2) -> **0x77D60133**: depth-stencil 8307DDA8 (82CF5A10: LESSEQUAL, z write, no stencil), blend 8307DEBC (SRC_ALPHA / INV_SRC_ALPHA colour and alpha, ADD, RGBA), rasterizer 830782E4 (none), VS 83084B04 `font_FontVS` (oPos = g_matVP . (i_matWorld . p), o0 = uv, o1 = i_colour), PS 83084B08 `font_FontPS` (oC0 = tfetch2D(uv) * colour); type 1 uses `font_Font8PS` (luminance-alpha) | R |
| `0x8287E930` / `0x82881750` / `0x8290C8A8` | text: the recipe's model name -> "ID_SKATEPARK_OBJECT_" + upper(token) (first '_' at 2) else "#" + name -> FormatString(hash): a missing label gives `mDefaultStringFormat` = " " (LanguageManager::Initialize 0x82D08010 copies byte_8209CB50). Teleporters: "Teleport Start N" / "Teleport End N"; the spawner (`SkatePark_Spawner` -> `#SkatePark_Spawner`) a single space | R |
| `0x827B0490` Spline::InitFromSplineHeader | from the EB0021 header: n = min(+0x34, 64); mBB = +0x10 / +0x20, mBC = (min + max) * 0.5 (0x8209975C); mCPCount n + 7, mSegmentCount n + 4, mVtxCount 20 (n + 4); control points [P0 x 4, E_0 .. E_n-1, E_n-1 x 3] - mBC (P0 = segment 0's t^0 vec4 at +0x30; E_k = (s0 + s1) + (s2 + s3), the segment's t = 1 point) and the same 71 entries up; the stream: pairs (s, s, 0) and (s + 71.0 (0x822F94FC), s, 1.0), s from 0.0 in float steps of 0.1 (0x820641A8) | R |
| `0x827B0BA8` Spline::Update | k = min(visualindicators +96, 10); a stream of 2 (n + 4) k vertices in steps of 1 / k when that count differs (smallarrow: 10, the same stream) | R |
| `0x827B1B70` (i_cp) | per chunk (+0x1C74 = vi +98 = 1) and control point: i_cp = cp + a cParticleRandomManager offset whose variance lerps vi +48 -> +52 over the camera distance vi +84 .. +88 (smallarrow 0 / 0: none), both halves (the second + unk_8232F770 x width without the cross); every frame (vi +56 = 0) | R |
| `0x827AEF08` | SetLocalToWorldMatrix(the VD record's matrix): no mBC compensation, so TU3 draws M . (cp - mBC): the spline re-centred on the piece's model AABB centre | R |

* **Labels, TU3's frame (R)**: per marker (terrain_vi) piece while T+0x3BA4, white futuraheavy text centred on the projection of the
  ribbon origin + (0, model extent.y * 0.5, 0), raised 0.123 NDC (44 px at 720), glyphs 0.028 x size of the bmpFont pixels (0.672 at 2 m,
  0.336 at 70 m: the 37 px ascent of the 28 pt font -> 25 .. 12 px), alpha 0 -> 1 over 2 .. 4 m and 1 -> 0 over 60 .. 70 m, all glyphs at
  the anchor's depth, depth tested and written, alpha blended, drawn after the gizmo in the scene target (before the post effects).
  The spawner's label is " " (nothing visible).
* **Port (round 14)**: `viewer/examples/park_editor_host.hpp` (`ribbon_labels` = T+0x3BA4 from the SetMode hook, `ribbon_label_key`,
  `label_font_scale` from db.big fe_fonts `futuraheavy`, `append_label` = 0x82805B68 + the cFont layout as glyph quads; the gizmo bar
  length 4.0); `viewer/examples/pause_menu_host.hpp` (`fe_font`, `localize`: the FE's own futuraheavy bmpFont / atlas and strings);
  `tools/deck_viewer/main.cpp` (labels in the terrain hash order, held markers last, 32 max; on / off log; the location ribbons now
  as the Spline's stream + one `SplineBlock` per ribbon, three strip batches per pass and chunk); `tools/deck_viewer/indicator_spline.hpp`
  (`find_indicator_spline_tu3` = InitFromSplineHeader, `indicator_spline_tu3_stream` = Spline::Update);
  `renderer/include/skate3/render/ui.hpp` (`SplineBlock`, `LabelVertex`, RibbonBatch::spline_block / strip),
  `vk_renderer.hpp` (FrameParams::ribbon_splines / park_labels), `viewer/.../debug_viewer` (set_ribbon_splines / set_park_labels);
  `renderer/shaders/ribbon_spline.vert` (spline_defaultVS transcribed), `font_label.vert` / `.frag` (0x82805938's projection +
  font_FontVS / font_FontPS); `renderer/src/vk_renderer.cpp` (set 2 = the frame's SplineBlock storage buffer, the strip pipelines for
  the four spline techniques and the stencil-128 mark, `label_pipeline` after the gizmo: GREATER_OR_EQUAL + z write, SRC_ALPHA /
  ONE_MINUS_SRC_ALPHA colour and alpha, no culling, the APT table's clamp sampler).
* **HOST / I left**: TU3's 1280 x 720 pixels become the 720-line scale of the port's frame (W = 720 x aspect); the port's projection
  (reverse-Z, Vulkan y) for TU3's view-projection, its depth clipping for TU3's two skips; the ribbons' clip-space z for the fade is
  d - near with the port's near plane and an infinite far (TU3's far plane NOT FOUND); the font atlas sampler (the effect's sampler
  state not read: the APT clamp sampler, I); no shadow pass (m_drawShadow 0 since the ctor; that nothing sets it on the shared
  futuraheavy cFont is I); the held markers' labels after the committed ones (their ghost serials' buckets: I); non-ASCII label
  characters become the zero glyph (TU3 writes UTF-8 bytes >= 0x80: the same result); the single-strip (no cross) variant and the
  i_cp random offset are not ported (no park indicator uses them, logged if seen).
* **Verified** (hidden, `build-parkvalid` Release, fresh MSBuild of the deck viewer and ALL_BUILD, Starter Full, two `--park-test-piece`
  teleporters as round 13; PNGs in the session scratchpad `label14/`; `--validation` 0 messages): `free2.png` (labels "Teleport Start 1"
  / "Teleport End 1" above the markers, crop `free2_crop.png`; the spawner's " "); `cat1.png` (catalogue open: no labels, `PARK ribbon
  labels off (T+0x3BA4)`), `cat3.png` (back: on again); `hover1.png` / `held1.png` / `valid1.png` (states 1 / 5 / 2 with labels;
  `states_r14_vs_r13.png` against round 13's `states_final.png`, `valid_pair.png`: the foreground ribbon's edge band through the strip
  mark); `catm1.png` (the catalogue's state-4 preview ribbon sharp over the masked blur). The ribbons keep their shape (TU3's B-spline
  through the segment end points) and now sit where TU3 puts them: re-centred by mBC, e.g. a teleporter arch 1.48 m lower than in
  round 13. ctest 160 / 160; regressions (a) (332 lines) and (b) (120) identical; `private/parks/*.layout` unchanged.

### 6.4 Axis gizmo (render thread, `0x8277F838`, caller `0x827FF7D0`): RECOVERED (round 8, IDA copy `sk83_tu3-pe-ui8.i64`, dumps `pe-ui8/run3`, `run5`, `run6`)
Retail code (no debug guard): RenderMan's frame `0x827FF7D0` calls it after `PostFX::End` and the VI ribbons (`0x82799418`), with
`dword_830CEC48` = **`Sk8::TheSkateParkPresentationManager`** (0x68 bytes, `Sk8AppMan::InitApp` 0x826D5340; ctor `0x8277F340`: `+72` / `+88`
Attrib instances, `+88` = class `skatepark_presentation` (216767BBB9EF6CB5) collection **`axis`** (1049CF248DC205EF); `+52` "ArrowVerts" 0x100
bytes; `0x82780210`: `+64 = 80`, `+68 = 8`, `+56` "TorusVertsSrc" 0x2800 bytes, `+60` "TorusVertsDest" 0xA000 bytes).
* **Torus table (`0x82780210`)**: vertex `(i, j)` (i < 80, j < 8) = `(cos u * r, sin u * r, sin v * 0.01, 0)` with `u = i * 2pi * 0.0125`, `v = j * 2pi *
  0.125` (`kMOVOBJ_HandsZOffset` 0x820998F0 = 0.125), `r = cos v * 0.01 + 1.0` (`kSkaterLowBlendCullThresh` 0x820D71E8 = 0.01, fmadds); 2pi =
  `flt_830BD440`, which the static initializer 0x82F82670 copies from 0x821647F0 (6.2831855); CRT `cos` / `sin` on doubles, rounded.
* **Gate**: the render mailbox `*(G+4)` (`dword_83083C38 + 0x7ED0`) byte `+40`, which the render side `0x8288DF10` sets from `+41` (G.Enter 1,
  G.Leave 0) and which also hands the mailbox camera `+48..+96` to `CameraPresentation::SetICEMatrix` every frame (the GodHand camera is the
  view in states 53 and 55). Camera index 5, depth state `0x83067B48` (`0x827E4898`: z enable, LESSEQUAL, z write, no stencil), blend
  `0x83068094` (the FE's alpha blend), `Sk8::Render::SimpleDraw::Draw_QuadList(count, verts, tRGBA, identity)`.
* **Scale** `s = max(mailbox +288, 1.0)` (`0x8288E0B0`); `+288` = the largest lane of the held item's `vt+20` size (0x8288BAF0's fsel chain;
  0 when nothing is held).
* **Mode 2 (mailbox `+144`, 0x8288B4E0 entering / leaving 2)**: three tori at the cursor (`+128` = cursor+96, 0x8288C088): about
  `normalize(+160)` (= cursor+176, the pitch axis, 0x8288BF28) in `axis[0]` (598BAB26F7E37624, light blue 0.2157 / 0.6471 / 1 / 1), about
  `normalize(+176)` (= cursor+192) in `axis[1]` (3C8F20DA377C1264, dark blue 0.0570 / 0.2604 / 0.4167 / 1) and about world up `(0, 1, 0)` in
  `axis[1]`. `0x827803A8(this, f1 = s, axis, position, colour)`: `M = Matrix44FromLookAtUpEyePos(axis, up (0.03, 0.999, 0.03), eye 0)` (0x8296F0A8:
  z = normalize(lookAt - eye), x from cross(up, z), y; normalised by rsqrte + 2 Newton steps, no zero guard) scaled by `diag(s, s, s, 1)`;
  quad `(i, k)` = table `(i, k)`, `(i+1 mod 80, k)`, `(i+1, k+1 mod 8)`, `(i, k+1)`, each `M p + position`, w = 1: 640 quads.
* **Mode 3 (mailbox `+192` / `+193`, set together on entering 3)**: `L = s * 4.0` (round 14 correction: `lfs` from 0x82257308 = 0x40800000, read in the image and the IDA copy; the name `__real_40a14518` is a stale symbol from another build, so the earlier 5.039684 was the name's value, not the data); `0x8277FE60(this, lookAt = axis * L,
  up, -, position = cursor - axis * L / 2.0 (ROPA::cv_Gravity 0x82060C50 = 2.0, vrefp), colour axis[1], f1 = L)`: `M = Matrix44FromLookAtUpEyePos(axis
  * L, up, 0)`, 4 quads for `i < 4`: corners `(cos a * 0.1, sin a * 0.1, 0 / L)` at `a = i * 2pi * 0.25` and `(i + 1) & 3` (kFreeSkateboardAngularDamping
  0x820C6D98 = 0.25, kPedBlendCullThresh 0x820641A8 = 0.1), order `(a_i, 0), (a_i+1, 0), (a_i+1, L), (a_i, L)`: a square tube without caps. `+193`:
  along `normalize(+224)` (= cursor+160, the side step axis) with up `(0, 1, 0)`; `+192`: along `normalize(+208)` (= cursor+144, the forward
  step axis) with up `(0, 0, 1)` (+208 / +224 written by 0x8288B4E0 entering 3 and by 0x8288BAF0 each tick in mode 3). A step axis parallel
  to its up vector (e.g. an unrotated item's z axis for `+192`) gives Matrix44FromLookAtUpEyePos NaN rows: that bar is not drawn.
* (Corrections: the earlier "three axis lines", "length 4.0 * extent", "width 2.0" read garbled VMX128 operands: IDA prints some VMX128
  registers with the two high bits swapped, e.g. v94 for v62, v83 for v51.)
* **Port (round 8; its HOST pass and the state-55 gap are superseded by round 9 below)**: `viewer/examples/park_editor_host.hpp` `append_gizmo` (the table, both shapes, the colours from the GodHand tuning's
  `axis` = db.big), appended to the editor's world ribbon list in `tools/deck_viewer/main.cpp` with texture `0xFFFFFFFF` (the white UI texture:
  the ribbon shader samples `images[texture + 1]`; `renderer/src/vk_renderer.cpp`'s batch test lets that id through). GodHand accessors
  `rotate_forward_axis` (cursor+192), `held_size` (vt+20). R: geometry, constants, colours, gate (GodHand mode 2 / 3). HOST: the ribbon
  pipeline tests depth but does not write it, and runs before the port's post effects (TU3: after PostFX::End); the colour is not
  tonemapped (I: SimpleDraw's shader). I: the degenerate bar is skipped. Not drawn in state 55 (the open world's ribbon list belongs to the
  mission host). Verified (hidden, `build-parkvalid`, StartPark `dist_startpark_full`, scratchpad `ui8_gizmo_rot.png` / `ui8_gizmo_move.png`):
  `60:option,80:select,100:select` then RT (mode 2): three tori round the held quarterpipe (radius = its largest size lane), the up torus
  dark blue, the pitch torus light blue; RB (mode 3): one dark-blue bar along the item's x axis (the forward step axis is the item's z,
  parallel to its up (0, 0, 1): not drawn, as TU3's NaN rows). 0 validation messages.
* **Port (round 9, 2026-11-06): the pass as TU3 draws it, states 53 and 55.** The gate is the render mailbox's `+40` (8288DF10 from G.Enter's
  `+41`), which the spawner's G.Enter sets as the park's (R), and the gizmo reads only the mailbox (cursor, mode, size, axes) and
  TheSkateParkPresentationManager: nothing in 0x8277F838 tests state 53 (its gates are the mailbox's `+40`, the decompile's
  `PresEntityMap.mBuffer[324]` with the mailbox at `mBuffer[284]`, then `+144` / `+192` / `+193`; `pe-ui8/run3/8277F838-r.txt`), so state 55's
  RT (G mode 2) draws the tori there too; the spawner has no lock-axis mode (no bars). Port: `park_editor::gizmo(GodHand)` (the `append_gizmo` list) -> `DebugViewer::set_park_gizmo` ->
  `FrameParams::park_gizmo`, drawn by `renderer/src/vk_renderer.cpp` in its own pass after the edge pass, bloom and the FE blur and before
  the UI (TU3: after PostFX::End), single-sampled on the post-processed image with the scene depth (kept with storeOp STORE without MSAA,
  else resolved, sample 0, into `depth_resolve_image`: only on frames that draw the gizmo), pipeline `gizmo_pipeline` = the ribbon shaders
  with the white texture, z test GREATER_OR_EQUAL (reverse-Z for 0x83067B48's LESSEQUAL) + z write, SRC_ALPHA / ONE_MINUS_SRC_ALPHA
  (0x83068094); main.cpp's state-53 block and `world_spawner::tick` (state 55) set it every frame, their leave paths clear it; the
  world / mission ribbon lists are untouched. I: no culling (SimpleDraw's rasterizer state not read; the tori are closed tubes). Not
  changed: the VI ribbons (0x82799418, also after PostFX::End in TU3) stay in the scene pass.
* **Correction (round 10, 6.2.3)**: "PostFX::End" 0x827EDDB8 BEGINS the scene render target; RenderMan's frame draws the gizmo after
  SceneRenderView::Render and before RenderTarget::End and the post effects 0x827F53B0 (bloom, edge pass, uber, FE blur): the round-9 pass
  after the post effects was wrong (0x82799418 is the smoke particles, not the VI ribbons). Port: `gizmo_pipeline` is a scene pipeline
  again (MSAA, the scene depth, z test GREATER_OR_EQUAL + z write, alpha blend), drawn at the end of the scene pass after the ribbons; the
  depth resolve image and the separate pass are gone. No culling is R now (every `simpledraw` technique binds 830782DC).
  Verified (hidden, `build-parkvalid`, PNGs in the session scratchpad `ui9/`): StartPark Starter Full `60:option,80:select,100:select,
  140:pad=rt/100` at 200 (`p53_rot.png`, crop `p53_rot_crop.png`): the dark-blue up torus and the light-blue pitch torus sharp over the
  bloomed scene, cut off where they pass behind the held box and the quarterpipes; `pad=rb/100` (`p53_move.png`): the move bar; University
  state 55 `400:option,430:select,460:pad=rt/120` at 540 (`p55_rot.png`, crop `p55_rot_crop.png`): `controls: mode 2`, three tori round the
  held barrier (radius its largest size lane), the parts under the plaza floor and behind the barrier hidden, the near arcs over it;
  `--no-aa` (the depth-store path) and `--validation` with MSAA 4x / 1x: 0 validation messages.

---

## 7. Save Park screenshot camera (0x82516598) and teleporters / spawner

### 7.1 Screenshot camera: RECOVERED
* World collection attribute **`30439C2C1F87F32F`** (low word 529003311) = array of location NAME strings, 4 per park: `mega_skpk_viewport_01..04`, `strt_`, `dntn_`, `indu_`, and DLC `ZenParkDLC_viewport_01..04`, `BackLotParkDLC_viewport_01..04`, `night_dntn_skpk_viewport_01..04`.
* Algorithm: for each name build `GetHashValue32(name)` -> `cLocationManager::GetLocationInfo` -> matrix (4 vec4: x, y, z axes, position). Submit one **sphere cast per location**: from `position` (row 3) along the Z axis (row 2) of length **20.0**, radius **1.5**, filter -1, kind 3 (`vt+60(count, 11, 1)`, `vt+28`). Run all (`vt+8`, `vt+12`), then walk results `k = 0..`: `result(k)` null (no hit) -> that location is chosen immediately and the loop stops; otherwise keep the location with the **largest hit fraction (`result+96`, starting at -1.0)**. Output = that location's 4 rows (zeros if the list is empty). Caller `0x827165C8`.
* Locations (base parks, from `content/missions.big` `<Xxx>_skpk_Park_Volumes/cSim_Global.xsf`, arena entry type 0x00EB0009; record = 128 bytes from offset 0x20 of the entry: x, y, z axes (w 0), position (w 1), bounds min/max = position -+ (1, 1, 1), name offset at +0x68, key at +0x70). Rotation: the same in all parks, x axis (+-0.7071, 0, +-0.7071), y (+-0.1462, 0.9784, +-0.1462), z = forward (+-0.6918, -0.2068, +-0.6918): a corner camera looking inward and ~11.9 degrees down.

| park | 01 | 02 | 03 | 04 |
|---|---|---|---|---|
| Mega | (197.056, 24.248, -142.753) | (197.056, 24.248, -34.842) | (89.145, 24.248, -34.842) | (89.145, 24.248, -142.753) |
| Start | (-96.892, 14.467, -43.663) | (-96.892, 14.467, 21.444) | (-31.785, 14.467, 21.444) | (-31.785, 14.467, -43.663) |
| Downtown | (22.913, 17.261, -112.176) | (22.913, 17.261, -28.369) | (106.720, 17.261, -28.369) | (106.720, 17.261, -112.176) |
| Industrial | (-99.384, 25.504, -42.574) | (-99.384, 25.504, 22.105) | (-34.704, 25.504, 22.105) | (-34.704, 25.504, -42.574) |

  (Forward z axis rows: Mega 01 (-0.6918, -0.2068, 0.6918), 02 (-0.6918, -0.2068, -0.6918), 03 (0.6918, -0.2068, -0.6918), 04 (0.6918, -0.2068, 0.6918); Start 01 (0.6918, -0.2068, 0.6918), 02 (0.6918, -0.2068, -0.6918), 03 (-0.6918, -0.2068, -0.6918), 04 (-0.6918, -0.2068, 0.6918); Downtown 01 (0.6918, -0.2068, 0.6918), 02 (0.6918, -0.2068, -0.6918), 03 (-0.6918, -0.2068, -0.6918), 04 (-0.6918, -0.2068, 0.6918); Industrial 01 (0.6918, -0.2068, 0.6918), 02 (0.6918, -0.2068, -0.6918), 03 (-0.6918, -0.2068, -0.6918), 04 (-0.6918, -0.2068, 0.6918). Full rows with x/y axes are in the stream; the decoder is `setup-source/tools/world-stream-inspect/arenas.py` + the entry layout above.) DLC viewports are in the packages' `*_Sim.loc` XML (`private/mission-data/dlc/.../locators.json`).
* Not a "score": the earlier "scoring" wording is wrong; it is "first unobstructed 20 m / 1.5 m sphere, else the least obstructed".

### 7.2 Spawner: RECOVERED
* The spawner is an ordinary static recipe piece: component `Spawner` (recipe id **0x2C70170300030210**, `terrain_vi` collection `spawner` with ribbon indicator `spawner` 3F09E4D455C16D86). `0x82880708` stores in `Cm+208` the id of the first recipe whose ComponentName equals `"Spawner"` (static db only, when building the terrain catalogue).
* On editor entry (`0x825C79E0` at 0x825C7FE0..0x825C810C) the game itself calls `AddPiece(spawnerId, workspace start matrix (workspace +384..+447), tint 0)` and stores the piece pointer in `T+0x3B58`. `AddPiece` re-stores `T+0x3B58` whenever a piece with the spawner id is added (so at most the latest is tracked).
* The spawner cannot be deleted: item virtual `+88` (`0x8287E390`) = "item id != spawner id" (`cntlzw` trick), used by the terrain provider delete `0x8287C0F8` (returns 0 unless forced) and read by `0x825C84A8` into `FEstate+728` (delete / duplicate buttons). `IsSpawnerPresent` (`0x8288DCC8`) = the current selection contains a record whose id == `Cm+208` (it is a "selected item is the spawner" test, despite the name; false when nothing held / hovered).
* Exit (`0x825CB440`, the common leave path): when not inside a challenge/mission context (`mVisualTransitionMan[13].mUserCallback->vt+12() == 0`) `OrthoNormalizeRotation(spawner piece matrix at T+0x3B58)` -> `0x8286DC78(workspace, matrix)` = the **park start matrix** (the six start locations of PARK_TEMPLATES 3.5, saved in the park block), then `0x828661E8` removes the spawner piece from the manager and clears `T+0x3B58`. The skater then respawns at the (validated by volume test `0x8286E308`) start matrix. So the spawner is an editor-only marker that defines the park's skater start.

### 7.3 Teleporters: RECOVERED (mechanism), I (HUD wording)
* Marker pieces: static recipes `qa_SkateParkTeleportStart1..4` (ids **0x2C701703000305EC, ...05ED, ...05EE, ...05EF**) and `qb_SkateParkTeleportEnd1..4` (**...05E8, ...05E9, ...05EA, ...05EB**) (the DLC templates show the `0x2C70170700...` forms), component "Teleports" (category `teleports`, 600 in the category order). Vault class `terrain_vi` (class key 195506748 = 0x0BA7323C) has the 8 collections `teleporter_start_1..4` (type 0, index 0..3, recipe id attr `BCFAA75D7A7A5918` = the ids above, ribbon `teleporter_start1` ABEEBFDFD47DD394 -> spline `skatepark_teleportstart1`) and `teleporter_end_1..4` (type 1, ribbon `teleporter_end1` 61A67C8BC38F4319 -> `skatepark_teleportend1`); the `spawner` collection has type 2. Attribute fields: type `77B8CA7AC65C8504` (enum `eTerrainVIType`), index `DF00F2772AF2D474`, recipe `BCFAA75D7A7A5918`, ribbon `4D9046773E165576`.
* `0x8287B918` (terrain provider vt+16, called on every commit/pick): iterates the `terrain_vi` leaf collections; for type 0/1 it finds the **placed, committed piece** whose recipe id low word equals the collection's (`0x828687C0`, `piece+140`, `piece+192 == 0`) and stores it in `starts[index]` / `ends[index]`. For each index 0..3: if both a start and an end piece exist, slot `i` (workspace struct, stride **336**, 4 slots) gets `start matrix` / `end matrix` (axes = piece rows 0..2, position = `piece.pos + piece.matrix * piece+176` local locator offset) and flags (`+128`, `+272`) = 1; otherwise both flags 0. Then `0x8286D6E8` rebuilds: for each slot with both flags: clone of the `teleports` collection (hash64 "teleports", world key `worldFile[32] | 0xFFFFFF3000000000`) with label `ID_COMMON_TELEPORT`, int values 2 / 1 / 1; `AddNonStreamedLocation` for the start (`skpk_teleporter%u`) and end (`%s_entry`) matrices (names built by ctor `0x8286D5E8`); an entry trigger volume `skpk_teleporter_entry_vol_%u` (`0x8286CFF8`) at the start matrix, **half extents 2 x 2 x 2**; links the two locations to the teleport interaction. In game: standing in the start volume offers "Teleport" (the open-world teleporter prompt), taking the skater to the end location (INFERRED from the shared `teleports` machinery; HUD flow of WORLDS.md).
* Persistence = block E (`0x8286D410` read / `0x8286D338` write): per slot start matrix (3 axes + pos as 12 bytes each) + u8 flag + end matrix + u8 flag = 98 bytes, `u32 count = 4` first; at load these slots repopulate the same locations even if the marker pieces were never placed (the pieces are a convenient editor for the slot matrices; the saved data keep only the matrices). `0x8287F5A0` is NOT a teleporter rebuild: it re-registers the models of the park's blocks C/D (`dword_830670A8+48/52`, `+56/60`) through `0x8287F9A8` (callers `0x82517260`, `0x82517528`, `0x828A21A0`, `0x828A2EC8`).

---

## 8. Open / not found

* Order of visual types = collection enumeration order (INFERRED vault order); the full sibling check was derived from code, not from a per-name test against the 542 static mods.
* Group capacity constant (50) INFERRED from the object layout; exact meaning of query kinds 3 / 9 / 4; exact `0x82C76BA8` arena expansion; consumers of `C+80/84/88` and `editor_cursor BACEB4FD...`. (The preview fit factor is resolved: `tan(pi / 8)`, 1.4 Port; the item-state techniques are resolved, 6.2.1; the axis gizmo, 6.4; `G+5965`, 1.7.) Item states (6.2.2): the name of 0x1202B885; the writer of Presentation+0x2E658
  (the DMOs' LW distance fade, the only `ghost_skatepark` source found) and a `SetGhost(true)` caller (none found); which scene view draws
  the static world vs the park entities (the `foreground` item's exact order); not ported: the full uber pass's stencil read and effect 8
  (DOF / motion blur, the consumer of 0x14D5E4F4 pass 0's alpha). The writer of RenderMan+0x34786 (the `skatepark` flag; 6.2.2 round 9:
  only 827FDAE8's clear found, I: clear in the open world); the open world's DMO programs (`dynamicobject_defaultPS` / `_foregroundPS`
  outside a park world: the diagnostic path, HOST). The gizmo's SimpleDraw rasterizer state (I: no culling, 6.4) and the VI ribbons' place
  after PostFX::End (0x82799418; the port keeps them in the scene pass). **Round 10 (6.2.3)**: resolved the writer of RenderMan+0x34786 and
  Presentation+0x2E658 (0x8279EBA0, the world's IsSkatePark), the frame order (the gizmo and the VI ribbons go into the scene target before
  the post effects; 0x82799418 = smoke), the static world / park entity order (one view, multi-pass keys deferred), SimpleDraw's rasterizer
  (no culling), the open world's DMO `default` program (ported), when the full uber and effect 8 run (every park world). Still open: the name
  of 0x1202B885 (and of the spline pair 0xA885326F / 0x9802B3D5), the `ribbon_spline_technique` fields (which spline techniques
  `foreground_noblur` / `foreground_blur` select), the VI splines' entity registration (I: in the scene view), a `SetGhost(true)` caller
  (not re-scanned), the DMO distance fade's `ghost` in open worlds (the static world-shadow map: ported in round 11, 6.2.3), and the ports of
  the full uber pass and effect 8 (inputs below in 6.2.3).
* The bar colour lane order (RGBA) is an assumption from the constants (cyan / green base, yellow at 0.75, red at 0.9).
* (Resolved round 8: 0x58A8DCE7FF78CDFF is the `achievements` collection `park_beautification`, 2.1; `0x82516C18` = own / edited park.)
* Catalogue (1.5): the console region has no retail-data source (HOST). (`Cm+192`'s filler 825CD8D0 has no caller: 1.5.)
  The open world's LW ModelMan is RECOVERED and ported since (entry_exit.md 5.12: the world's dmo_banks packs; University lists 86 DMOs).
* DLC park volume geometry not listed per volume; DLC viewport matrices only available via `.loc` XML.

### 7.4 Teleporters: no ground collision, and their outline while skating (2026-11-13)

User (test build): "teleports have collision boxes ... i think its using the area that you get the popup to add collision" and,
with a retail capture of a glowing blue door outline standing in a park, "they should render like this".

* **The locator hash is the marker table (R).** `0x82865CF0` (caller `0x82858290`) fills the terrain manager's hash `T+0x3B2C`:
  `AttribSysUtils::GetLeafCollections(class 195506748 = 0x0BA7323C terrain_vi)`, and for each leaf collection `hash[its attribute
  BCFAA75D7A7A5918 (the recipe id)] = the collection key`. `0x828667C8` looks an id up in it. So "the id has a locator"
  (operations.md 2.1, read as a DMO locator before) means: the recipe is a terrain_vi marker, i.e. one of the eight teleporter
  pieces or the start marker. Other users of the hash: `0x82865898`, `0x82865B90`, `0x8287BE50`, `0x8287D3A0` (not read).
  Dumps: `research/private/tu3/symbols/pe-ui-apt/run2`.
* **So a marker piece is never fused (R).** AddPiece `0x828662B8` sets piece flag 2 for an IgnoreFuser recipe or an id with a
  locator, and SkateParkView `0x827765C0` leaves flag-2 pieces out of the fused GroundPool mesh. The marker models do carry a
  small collision volume (RX2 objects 0x80001 / 0x80006: what the editor picks them by); it stays in the TerrainPool only.
* **The port before (HOST bug).** `park_session::terrain_input` left out only IgnoreFuser recipes, so each committed teleporter
  (and the start marker while editing) put its volume into the skater's ground: 32 triangles per teleporter, an invisible box.
* **Port now.** `park_session::no_fuse(recipe, id)`: IgnoreFuser, or `has_locator(id)` (park_editor's terrain_vi table through
  `marker_of`, set in `park_editor::ensure`), or the recipe's category "Teleports" / "Spawner" before that table is loaded. Used by
  the fuse input, `terrain_only_raycast` (the TerrainPool-only pieces) and the two other IgnoreFuser tests in `main.cpp`.
* **The door while skating (R + data; the user from retail: "the end ... dont render in park just the starts").** What shows
  in play is NOT the marker pieces' ribbons. `0x8286D6E8` (R) turns every complete slot (a start and an end) into a challenge
  entry cloned from `teleports` (`challengeMgr->vt+36(hash64("teleports"), name)`; label `ID_COMMON_TELEPORT`, int 2, bytes
  1 / 1) and registers its location with `AddNonStreamedLocation(name, START matrix)`. The data (db.big): `challenges/teleports`
  -> `challenge_global_data/teleports` (class A4F35B159D7432B5, key E16794A9142BEEB5; ChallengeType 45, Global 2) has
  `SignUpIndicator` = ribbon_indicator `teleport` (class 3297556BECB605E2, key 3A6EF9FB9B0381CF): billboard field
  6C09761AE6E69545 true, Offset (0, 1, 0), ribbon_spline `teleport` (GUID 0x1DA7E03E38707 in visual_indicators_sk82.rx2, 46
  segments). So a teleporter in play is that entry's sign-up emblem: ONE camera-facing door at the start of each complete
  pair, drawn like any challenge's emblem; an end, or a start without its end, shows nothing.
  The marker pieces' own ribbons (`0x82866AD8`, ribbon_indicators `teleporter_start1` / `teleporter_end1`, not billboards) are
  what the editor shows. `0x82866AD8` is called from the terrain manager's update `0x82865E68` whenever `T+0x3B08 == 0`; that
  byte is set by `0x82865FA0` (the challenge dynamic-hull loader `0x828A2580`) and cleared by `0x82866008` (the editor's OnEnter
  `0x825C79E0`, the park load `0x82867790`, `0x8255D3B0`), so it is not an "editor open" flag and `0x82866AD8` has no type
  filter: what keeps the terrain manager's indicator group off the screen in play is not read (I, from the retail behaviour).
* **Port now.** `park_editor::load_teleport_door` (park_editor_host.hpp) reads the door's ribbon (the `teleports` global data's
  SignUpIndicator; when that class is not in the database it loaded, the ribbon_indicator `teleport` by its key), its spline
  GUID, Offset and visualindicators settings. The frame block's ribbon part is one routine (`draw_marker_ribbons`,
  `tools/deck_viewer/main.cpp`): the editor calls it with the marker pieces and their states as before; while skating in a
  live park it gets one `door` entry per complete slot of `park_session::teleport_slots()` at the start + Offset, turned to
  the camera about world up (as the challenges' emblems in the missions block: PROVISIONAL billboard), within 400 m, blue,
  no label. It is the same ribbon-spline layer the challenge sign-up emblems use (`viewer.set_ribbon_splines` +
  `set_world_ribbons`, `renderer/shaders/ribbon_spline.*`). Not drawn while a challenge runs (as sign-up emblems).
* **Checked** (hidden muted runs, StartPark, `--park-test-piece` teleporters; scripts in the session notes:
  `park-editor-ui-tele.ps1`, `-teleplace.ps1`): eight markers = four pairs: "8 pieces fused into 0 triangles" (two
  teleporters gave 64 triangles before) and 4 doors while skating, the screenshot shows a blue door with a knob facing the
  camera at a start and nothing at the ends; a start without its end shows no door; in the editor 9 marker ribbons + 9
  labels as before and the teleporter under the cursor turns green (picking uses each piece's own collision); after B the
  doors are back. A teleporter from the catalogue is still placed.
* **Open.** The placement test's flags for marker pieces: TU3 gives them fl = 2 (has a locator), the port's validity hosts
  still pass "no locator" (fl = 8). With TU3's value a held marker is also tested against the GroundPool and a placed marker
  no longer blocks other pieces; not adopted because it could not be tested on a build (see park_validity.hpp).
