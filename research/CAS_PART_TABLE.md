# Edit Skater part table: TU3 reads the binary .recipe, not the .xml (2026-11-11, branch `cas-stripes`)

Bug from the playtest of build 654014. In Edit Skater > Slappy's > Jackets, one item had a blank thumbnail, the name
"Stripes", and put the skater in a plain white long-sleeve open-collar shirt. Labels: **R** RECOVERED (read in TU3 code or
data, address given), **I** INFERRED, **P** PROVISIONAL.

## 1. The item

- R: it is the part `windbreaker_closed_male` (model `0x9ca4448c26d404ce`) with the material `defaultShadingGroup1`
  (`0x2c7f3817000204f7`). That material's type is `pedestrian_low`, with one `diffuse` texture (`0x000000ad03e38818`) and no
  cas attributes. It is the third `matvar` of the model's LOD 0 in `data/content/recipe/createacharacter/cas_db_xfd1ca62f_*.xml`,
  after `high_eagle` and `high_wind`.
- R: the port listed it because `PartDb::load(CasDb)` makes one part per LOD 0 `matvar` of the `.xml`. In the user's skater's
  Jackets grid (male, 16 entries, DLC Prison Top and Biker Jacket last) it was entry 13: the middle slot of the second visible
  row once the grid is scrolled to the end.
- R: "Stripes" is not a pattern. No `ID_CAC_PART_WINDBREAKER_CLOSED_MALE_DEFAULTSHADINGGROUP1` string exists, so the
  description falls back to `ID_CAC_COMPONENT_TYPE_OUTERTORSO` (GetCASPartDescriptionHALID 0x82605528). The retail English
  text for that id (hash `0xBB1C4E8A`) is "Stripes".
- R: the thumbnail `fe/cas/male/outertorso/windbreaker_closed_male_defaultshadinggroup1` is not in `big/fedynamic.big` or
  any DLC pack.
- R: the shirt is white because `pedestrian_low` is not a CAS shading effect. The CAS part banks have no program for it.
- The same `.xml` has one more such row: `female_thin_head` / `lambert1` (Rostral, `pedestrian_low`, the same texture). No
  list shows it (it has no SkinTone, so no head filter matches it).

## 2. What TU3 loads (R)

`CASSimManager` 0x82543AE8 calls `CACPartDB::Initialize` 0x82DDC668 on the chosen `cas_db_*.recipe` (`applyPartHacks` true).
The `.xml` is never read.

| Step | TU3 | Layout |
| --- | --- | --- |
| Schema | `LoadSchemaFromByteStream` 0x82C2A1D8 -> `CharacterEntity::Unpack` 0x82C277B0 | the lists `CharacterEntity::Pack` writes (`assets/src/save_cac_recipe.cpp`): u32 version 7, name `cas_db`, u32 type 3, two u32, u32 list count; per list: slot name, models (u64 id, LODs: u8 index, u64 id, u64 arena, material groups: u64 material, textures: channel name + u64 id); then u8 hasCustomizations (0), padding to 4, u32 byte count of everything before it |
| Strings | `CACDBStringContainer::Init` 0x82DDD6E8, at the next 16-byte boundary | u32 count; count u32 file offsets (an offset below the container start gets +0x10000); NUL-terminated strings. `GetIndex` 0x82DDD7D8 (FNV-1 hash table; 0xFFFF when absent), `GetString` 0x82DDC4B0 (table, then extras), `AddExtaSring` 0x82DDD990 (the existing id, else a new one after the table) |
| Parts | `Initialize`, at the next 16-byte boundary after the last string | u32 count, u32 version (9 -> `CACDBPartContainer::Init_V6` 0x82DDD178; 8 -> `Init_V5`), `InternalPartsFileHeader` (26 u32 counts per PARTSLOT, 26 u32 first indices), then at the next 16-byte boundary count x 208-byte `RawPartDataV6` records |
| Record | `CACPart::SetUp` 0x82DDE1B8 | u64 model +0, u64 material +8, u32 cost +16, 5 float4 +20 (StampBorderConstraint, StampUVConstraintQ1..Q4), u8 ComponentType +100, 9 u8 flags +101 (1 set, 0xFF missing), 44 u16 string ids +110 (alphabetical field order), zero padding to 208 |
| Lookups | `GetParts` 0x82DDB830 walks `[first, first + count)` of a slot (checking the slot byte); `GetPart` 0x82DDB710 binary-searches that range by model / material | the records are sorted by slot ascending, then model id descending, then material id descending (0 exceptions in `_000` and `_015`) |
| Part hacks | `sub_82DDD2F8` (called by `Init_V6` when `applyHacks`) | Hair: RequiresHairlineShadowStyle (+170) missing -> "0". Rostral: HairlineShadowStyle (+140) missing -> "0". SkateBoard: model low word 0x8B8359DA and material low word 0x00080127 (the After Dark "Bloodshed" deck) -> Unlock (+194) = `cac_dlc_unlock_dark_clothing_pack` (was `..._dwmc_...`). OuterTorso: material low word 1521031 (0x173587) or 132646 (0x20626) (the four Holborn long-sleeve tees) -> ManufacturerID (+160) = "analog" (was "es") |

## 3. The .recipe against the .xml (R, retail files)

| | `_000` (base) | `_015` (all 9 DLC packs) |
| --- | --- | --- |
| `.xml` LOD 0 matvars | 4595 | 5096 |
| `.recipe` records | 4593 | 5094 |
| `.xml` rows with no record | `windbreaker_closed_male/defaultShadingGroup1`, `female_thin_head/lambert1` (both `pedestrian_low`) | the same two |
| Records not in the `.xml` | 0 | 0 |
| String container | 3959 strings at 0xa2d40 | 4302 at 0xb1140 |

Every other value is equal once these are allowed for:
- The compiled spellings. `on` -> `1` and `off` -> `0` (HairlineShadowStyle, RequiresHairlineShadowStyle). `no` -> `0`
  (SupportsWristItem, 16 records). `&amp;` is unescaped (9 StyleSubcategory paths; the port's `.xml` scan does not unescape).
- The part hacks above.

The port's code already asks for these spellings: `CorrectRostral` 0x825406E0 looks up `GetIndex("0")` for a skater with no
hair (`create_skater.cpp` `correct`). With the `.xml` rows that id did not exist.

The order differs too: the `.xml` is in authoring order, TU3's table in id order. Order decides ties: `GetRostralID`
0x82DDCA28 takes the last matching head and `GetArmPartForTorso` 0x82DDCBA0 the first arm. `PruneWearStyles` keeps a group's
first member when none is the default wear style. `SortPartList` 0x826035F0 sorts by brand.

## 4. The port (this branch)

- `cac::PartDb::load_recipe` (`assets/src/create_skater.cpp`) is `CACPartDB::Initialize` over the `.recipe`: the schema walk,
  the string container, the part header and records, the part hacks, and the thumbnail path (`GetThumbnailPath` 0x82604958).
  It throws on a malformed file.
- `CasSources::part_recipe` (`assets/src/cas_sources.cpp`) holds the chosen `.recipe`'s bytes, read from the same archive as
  the `.xml`.
- `CasSession::ensure_loaded` builds the part database from it. Log: `CAS_PARTS part database cas_db_xfd1ca62f_015.recipe:
  5094 parts ...`. If the `.recipe` cannot be read it logs that and uses the `.xml` rows (`PartDb::load(CasDb)`, unchanged).
  The `.xml` still supplies the models, LODs and material textures (`CasDb`) for building the skater.
- `CreateSkaterScreen::description` ("#Bryant", 0x825FF160) now tests the material id's low word, as TU3 does (CACPart +4 is
  `pMaterialID`). It tested the model id, so it never fired. These are the same four Holborn tees as the "analog" hack.
- Test `skate3_cas_dlc_tests` (new section). For both `.recipe` files it checks:
  - the game's order;
  - the `.xml`'s two extra rows are exactly the two `pedestrian_low` variants, and there are no extra records;
  - every value is equal, allowing for the spellings and the hacks (4 hacks for `_000`, 5 for `_015`);
  - every part a Merchandise grid shows has its thumbnail.
- PORT POLICY (not TU3), in `CasSession::ensure_loaded`. TU3 can never save one of the two `.xml`-only parts, but older port
  builds listed the white shirt, so a save or `record.txt` can name it. That part is not in the table, so the slot would stay
  empty and the skater would show no torso and no arms. Such a part is replaced by the slot's default part (`GetDefaultPartID`
  0x82DDBBB8, as for a new player). Log: `CAS_RECORD OuterTorso windbreaker_closed_male / 2c7f3817000204f7 is not in TU3's
  part table ...`. Finish then writes the default part into the save (`record_to_save` sees the slot changed). The dev tree's
  `private/cas/record.txt` names this part (from an earlier session).

## 5. Results

Test `skate3_cas_dlc_tests` (retail base data + the 9 DLC packs):

| | `_000.recipe` | `_015.recipe` |
| --- | --- | --- |
| Parts read | 4593 | 5094 |
| `.xml` rows with no part | `female_thin_head/lambert1`, `windbreaker_closed_male/defaultShadingGroup1` (both `pedestrian_low`) | the same |
| Values (spellings and hacks allowed for) | equal | equal |
| Grid parts without a thumbnail, TU3 table | 0 | 0 |
| Grid parts without a thumbnail, `.xml` rows | 1: the white shirt | 3: the white shirt, and `tee_ss_mucho_mat_ropa` / `tee_ss_ogbc_mat_ropa` on `shortsleeve_tshirt_medium_hem_male` |

The last two are a second effect of the order. In each of those After Dark tee groups ("Mucho", "OGBC"), two members are
marked IsDefaultWearStyle: the `DLC_` material and the plain one. `PruneWearStyles` keeps the first in database order. In the
`.xml` order that is the plain material, which has no thumbnail. In TU3's order it is the `DLC_` material, which has one.

Hidden runs, scratch run folder `..\skate3-cas-stripes-run`, a copy of the playtest's save, `--hidden --mute-audio
--no-controller --menu-open 1 --menu-screen MyCareerTeam`, Edit Skater > Merchandise > Jackets
(`--menu-input "150:select|100:down,130:select,160:down,175:down,190:down,205:down,220:select,280:down,300:down,320:down,340:down,360:right"`):
- Before (main d2b340c code, the `.xml` rows): `CAS_LIST ID_CAC_JACKETS_TITLE: 16 entries; 2 DLC (at 14 15)`. Entry 13:
  "Stripes", blank icon, white shirt (the bug as reported).
- After: `CAS_PARTS part database cas_db_xfd1ca62f_015.recipe: 5094 parts`, `15 entries; 2 DLC (at 11 12)`. Entry 13 is
  "Wind" (`windbreaker_open_male / ROPA_wind`), with its icon and textured jacket. No blank icon in the grid.
- Order: the grid's first entry is now the Track Jacket (was the Customizable Windbreaker), because both are colourizable
  and `SortPartList` puts colourizable parts first in reverse input order. The save's skater wears a short-sleeve plaid
  button shirt (Button Shirts, `after_main_menu.png`), so no Jackets entry is worn. The cursor starts on entry 0 in both
  builds, and the grid previews whatever is there.
- `record.txt` with the white shirt and no saved skater: before the policy, no torso and no arms; after, the male default top
  (white tank top) with arms.
- Every run: `SHUTDOWN clean ... validation_messages=0`.
- Sheet: `research/private/cas_stripes/compare_2026-11-11.png` (before / after, grid end and grid top). The single
  screenshots and logs are in the same folder: `before_*` / `after_*`, `after_record_whiteshirt{,2}.png` (record.txt case
  without / with the policy), `after_main_menu.png`.

## 6. Open

- I: `SortPartList` 0x826035F0 uses `eastl::quick_sort` (not stable), and the port uses `std::stable_sort`. Ties keep the
  input order in both only while EASTL sorts by insertion (small lists). The input order is now TU3's. Long lists (T-Shirts,
  Hats) may still order equal brands differently from TU3. Not checked against retail footage.
- The `.xml` twin is still read for `CasDb` (models, LODs, material textures and shader types). The `.recipe` schema holds the
  same ids and textures, but not the material shader types the native banks use. It is a retail file, not a converted one.
- `Init_V5` (version 8 records) is not ported. No retail or DLC `.recipe` uses it.
