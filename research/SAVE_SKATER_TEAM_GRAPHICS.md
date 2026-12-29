# Skate 3 save: skaters, custom graphics, statistics, dynamic objects, challenge state

Date: 2026-11-01. Labels: **R** recovered (read in TU3 code or data, addresses given, and/or measured on real saves), **I** inferred,
**NF** not found. Image: `research/private/tu3/tu3-mapped.bin` (base 0x82000000), partial-symbol IDA copy (names are
partly from another build; offsets below come from the PowerPC code, not from the supplied struct types). Container, CRCs and the
chunk tree are in `research/SAVE_FORMAT.md` and `assets/include/skate3/assets/memcard_save.hpp` and are not repeated.
Career / team progression chunks (`710a6b95`) are in `research/SAVE_CAREER.md`; section 8 only records what touches this area.

Evidence base: 148 user saves (`...\logos\THE NEW WEBSITE\saves\*\SKATER.P`, 146 with five skaters, 2 with one) and 118 Xbox files
(`...\xbox modding\black box\**\SKATER.P`). Every component below was parsed from first principles (read order taken from the TU3
Save/Load functions), checked to consume its tuples exactly, and re-encoded byte-identically: 732 of 732 CAC records in the 148
saves, 560 of 560 in the 112 Xbox files that carry untouched recipes (the other 6 are community-edited, section 3.14).

## 0. What this changes in the brief

| Brief | Reality (R) |
|---|---|
| `f20e404a/128302a4` is "the skater record(s)" | It is the **STATISTICS** group, chunk `StatsBackEnd::Data` v21: career counters, personal bests, ten "Hall of Meat" bail records, 332 per-trick counters. No skater data. |
| `1cf68bae/42159ea4` is team / photos / feed | It is **DYNAMICOBJECTS**, chunk `DynamicObjectsBackEnd::Data` v4: persisted free-skate world objects (up to 512 locator records). |
| `00009946/631bf1bc` "custom graphics / team logos" | It is the **CAC** group, chunk `CACBackEnd::Data` v8: **all five skaters** (player + four more characters) as full Create-A-Skater records, their JPEG portraits, plus a four-slot cache of downloaded custom-graphic textures. This is the component the CAS port needs. |
| `34dd3dfd/ad4fab48`, `5f4cad58` | **Sk8ChallengeSystem** group: dynamic collision-hull states and the challenge discovery map. Not skater data. |
| Team members and team name, team graphics | Not here: `Progression::TeamData` (`710a6b95/a3bdd9cf` v8), see section 8. |

The chunk and group tags are not constants loaded as immediates. They are `hash33(name)` with seed -1 (`h = h*33 + c`, initial
0xFFFFFFFF, the loop at 0x8251A6B8 and inline in `CACBackEnd::SaveData`). The names were recovered by hashing every string in the
image (scratch `save/tag_strings.py`):

| Tag | Name | Kind | Registered / written by |
|---|---|---|---|
| `f20e404a` | `STATISTICS` | group | `StatsBackEnd` ctor 0x8250CFF8 (`RegisterForSave`, call at 0x8250D090) |
| `128302a4` | `StatsBackEnd::Data` | leaf v21 | Save sub_8250F130, Load 0x8250ED50 |
| `1cf68bae` | `DYNAMICOBJECTS` | group | ctor sub_824FBAB8 |
| `42159ea4` | `DynamicObjectsBackEnd::Data` | leaf v4 | Save 0x82510698, Load 0x82510520, default 0x825107B8 |
| `00009946` | `CAC` | group | `CACBackEnd` ctor sub_82519258 (call at 0x825192AC) |
| `631bf1bc` | `CACBackEnd::Data` | leaf v8 | Save 0x825199B8, Load 0x82519878 |
| `34dd3dfd` | `Sk8ChallengeSystem` | group | ctor 0x8254EDF0 (call at 0x8254EE40) |
| `ad4fab48` | `cChallengeDynamicHullManager::Data` | leaf v3 | Save 0x825528C8, Load 0x82D51F80 |
| `5f4cad58` | `cChallengeDiscoveryManager` | leaf v1 | Save sub_8255C6A0, Load sub_8255C580 |

## 1. Writer slots (the tuple types) R

Every Save function calls the `IMemcardSavable` vtable (0x822FE2B0 family, helpers 0x8251A310..0x8251A778): slot +8 begin chunk
(name, version), +12 end chunk, +20 `WriteInt` (4-byte tuple), +24 `WriteUInt` (4), +28 `WriteFloat` (4), +32 `WriteBool` (1),
+36 `WriteUInt64` (8), +40 `WriteData(ptr, len)` (a tuple of exactly `len` bytes). Reads mirror them: +56 ReadInt, +60 ReadUInt,
+64 ReadUInt64, +68 ReadFloat, +72 ReadBool, +76 ReadData. All values big-endian. A reader asks for a tuple by type, so a width
mismatch fails that field only. In the tables, "u32/f32/u64/u8" are single tuples; "bytes[n]" is a tuple of n bytes.

---

## 2. CAC / CACBackEnd::Data v8 (`00009946/631bf1bc`) R

### 2.1 Tuple order of the chunk

Saved by `CACBackEnd::SaveData` 0x825199B8, `sub_82519C60` (the user-graphics block, called from SaveData), loaded by
`CACBackEnd::LoadData` 0x82519878 and `LoadUserGenData` 0x82519D90. Chunk version must be 8 (LoadData ignores anything else).

| Tuple | Type | Field | Meaning | Consumer |
|---|---|---|---|---|
| 5 groups, slot s = 0..4: | | | | |
| `2s` | u8 | `valid[s]` | `IsCharacterValid(s)` 0x82519BD0: true when the slot's **Rostral** (head) installed part (record +23376, 16 bytes) differs from `kInvalidPartID` **and** `recipeDatasize` (record +8192) is non-zero | gate for the next tuple |
| `2s+1` (only when valid) | bytes[len] | `record[s]` | one serialized `CACRecord`, section 2.2. `len` is the exact stream length (measured 151,013 to 153,390 bytes in the 732 records) | Deserialize 0x82DE0408 into `0x8309A800 + 23904*s` |
| after the loop | u32 | `userGenVersion = 3` | `LoadUserGenData` requires 3, otherwise the four graphics are skipped | |
| 4 times, u = 0..3 (7 tuples each) | | | | |
| +0 | bytes[86016] | `ugt[u].data` | RW4 (`89 52 57 34 78 62 32 00`, platform `xb2`) texture archive, only the first `len` bytes are meaningful (the rest is zero or stale) | section 2.10 |
| +1 | u32 | `ugt[u].len` | byte length of the valid RW4 data: 0x14228 (82472) in every non-empty slot (579 of 592), 0 when the slot is empty | `ConstructMemoryUriForUserGenTexture` 0x8251A070 builds `ram:%08x-%08x` from the buffer and this length |
| +2 | bytes[256] | `ugt[u].url` | NUL-terminated web address, `http://skate3_web/skate3/content/XBL2/LOGO/<a>/<b>/<n>.rx2`; bytes after the NUL are stale in 258 of 592 slots | `GetUserGenTextureURL` 0x8251A008, matched against stamp paths |
| +3..+6 | f32 x4 | `ugt[u].colour` | four floats in 0..1 (examples (1,0,0,1), (0.512,0.488,0.494,0.502), (0.992,0.055,0.145,0.725)); **I**: an RGBA tint stored with the cached graphic. Read by no code found | NF |

Total tuples = 5 + (number valid) + 1 + 28, then the width-0 terminator. Measured 40 tuples (5 valid slots). In-memory layout of
one graphic (stride **86292** = 0x15294 from `CACBackEnd` +40, 4 entries, `sub_82519C60`/0x82519D90): +0 u32 length, +4 char[256]
url, +260 data[86016], +86276 float[4]. The tuple order differs from the memory order (data first, then length).
`LoadUserGenData` finally sets the byte at `CACBackEnd` +345208 (the "graphics changed" flag), which
`Character::SimCharacterManager::Update` 0x827D5DC0 consumes to register each non-empty slot's URL and `ram:` URI with the renderer.

### 2.2 `CACRecord` stream (`sub_82DE0738` Serialize, 0x82DE0408 Deserialize, sub_82DDFF20 size estimate)

Offsets are from the start of the record tuple. `S` = recipe size, `R = 16 + S` (the offsets after the recipe move with `S`).
In-memory layout: record `k` at `0x8309A800 + 23904*k` (R, also in `research/CREATE_A_SKATER.md`).

| Stream offset | Width / type | Field | Mem offset | Meaning | Consumer | Label |
|---|---|---|---|---|---|---|
| 0 | u32 | `recordVersion = 8` | | Deserialize returns false (and the slot is reset by `sub_82519538`) otherwise | LoadData | R |
| 4 | u32 | `S` | (+8192) | copy of the recipe size; Deserialize reads and **discards** it | | R |
| 8 | u32 | `recipeStreamVersion = 12` | | `RecipeData::Pack` 0x82DDE760 writes 12; Unpack 0x82DDE8E0 also accepts 8 to 11 | | R |
| 12 | u32 | `S` again | +8192 | `recipeDatasize` (max 0x2000) | | R |
| 16 | bytes[S] | `recipe` | +0 | the character recipe (section 2.4); S measured 2,944 to 4,928 | `CharacterEntity::Unpack` 0x82C277B0 (gameplay and team screens) | R |
| R+0 | f32 | `truck` | +8196 | truck tightness 0..1 | `ApplyPlayerAttributes` 0x827D8450 to `PlayersBackEnd` +144 | R |
| R+4 | f32 | `wheel` | +8200 | wheel hardness 0..1 | same, +148 | R |
| R+8 | u32 | `hatType` | +8204 | 0 in all 732 records; no CAS code writes it | ApplyPlayerAttributes (hat to entry +152) | R (value I) |
| R+12 | u32 | `stance` | +8208 | 1 regular, 0 goofy (547 / 185); `research/CREATE_A_SKATER.md` | ApplyPlayerAttributes (+104 as flag), `SkaterAnim::Initialize` | R |
| R+16 | u32 | `style` | +8212 | 3 (575), 0 (151), 1 (6); fresh record 3 | ApplyPlayerAttributes (+108), SkaterAnim | R |
| R+20 | u32 | `posture` | +8216 | 0 normal (458), 1 stiff (257), 2 slouch (17), 3 buff (0 seen) | CAS only (message 32) | R |
| R+24 | u32 x4 | `gesture[0..3]` | +8220..+8232 | indices 0..36 into the 37-entry gesture table (`FrontEndState_CaC` +6192); observed 0..35; up/down/left/right D-pad | CharacterGesture | R |
| R+40 | u8 | `male` | +8240 | 1 male (489) / 0 female (243) | ApplyPlayerAttributes (+105) | R |
| R+41 | u32 | `unk8236` | +8236 | 1 in all 732; written only by the reset sub_82DDE700, Pack and Unpack | none | R (meaning NF) |
| R+45 | bytes[64] | `skinNormal` | +8241 | NUL-terminated body name, always `average`; bytes after the NUL are stale in 604 of 732 | CASSimManager::SetSkinNormal 0x82539510 | R |
| R+109 | bytes[15000] | `thumbnail` | +8320 | JPEG, 160 x 320, FF D8 .. FF D9, valid prefix `thumbSize` (stale bytes after it in 710 of 732) | team / CAS UI | R |
| R+15109 | u32 | `thumbSize` | +23320 | <= 15000 (measured 3,320 to 10,725) | | R |
| R+15113 | 26 x (u64 model, u64 material) | `installed[slot]` | +23328 | one `_CACPartID` per PARTSLOT 0..25, order section 2.7; `kInvalidPartID` = `0x01678C4862139059` for both halves = empty | CASPlayerExtractor 0x8253DA60, InitializePlayer 0x8253D470 | R |
| R+15529 | 26 x [u32 n + n x (u64,u64)] | `owned[slot]` | hash map +23752 | parts the player owns per slot (section 2.8) | CAS merchandise | R |
| (after the lists) | (6000 - sum n) x 16 bytes | `ownedPad` | | filled with `kInvalidPartID`; total entries always exactly 6000 (0x1770); sum n measured 25 to 455, never 6000 | | R |
| R+111633 | 13 x u64 | `colourId[slot]` | +23784 | `cac_colour` collection key (64-bit) per COLOURIZED_SLOT 0..12, or 0xFFFFFFFFFFFFFFFF none (reset value) | CASColourHelper, SetColourForZone 0x82538060 | R |
| R+111737 | Closet | `closet` | `*(+23776)` | 2 outfits (section 2.9) | `SwitchToOutfit` 0x82DDF428 | R |
| R+111737+16+2x17763 | Customizations | `custom` | `*(+23780)` | section 2.5 | CASPlayerExtractor 8253DAC8/8253DBB0/8253DC38 | R |

`R+111737` is verified on every record (`closet` always at that offset, two outfits of 17,763 bytes, then a `Customizations v6`).
Record sizes: 4 + 4 + 4 + 4 + S + 109 + 15000 + 4 + 416 + 96104 + 104 + 35542 + customizations, e.g. S = 4148 and a 899-byte
customizations block give the 152,342-byte record of the first sample.

### 2.3 Which record is which R/I

- `IsCharacterValid` and `ApplyPlayerAttributes(int)` take a record index 0..4: the loader's request carries the CAC slot
  (`mPendingUnloads...mUnloadReq`, record `0x8309A800 + 23904*index`), so **any of the five records can be loaded as a playable
  skater** (R). `PlayerLoaderImpl` also has a remote-peer path that reads the same fields from a network packet (R, peer type 2).
- Slot 0 is the player's own skater (R: `research/CREATE_A_SKATER.md`, I: human player index 0). Slots 1..4 are the other
  team characters (I): the five portraits in one save are five different skaters; in the six community-edited Xbox saves only
  slot 0 was edited and slots 1..4 have identical sizes (151,988 x3 and 151,876), i.e. untouched new-career defaults.
- Thumbnails are produced by a render capture (`SkateSkaterThumbnailUploadable`, `sub_825364B8`, `sub_8264FE18` copy at most
  15000 bytes into record +8320 and the size into +23320, mark the record dirty at +23888) and uploaded to the web service. R.

### 2.4 The recipe inside the record = S3RecipeHandler's "recipe" R

`recipeData[0..S)` is the output of `Character::CharacterEntity::Pack` (sub_82C27388; its mate is `CharacterEntity::Unpack`
0x82C277B0). `CASPresManager::Shutdown` 0x8253B1A8 regenerates it from the live character (buffer 0x2000) and stores the size at
record +8192, so the recipe is **what the game renders**, while the other record fields are the **editor state**; they can be out of
sync in hand-edited saves (section 2.14). The format is exactly the one `S3RecipeHandler` (S4M, original C# reversing by Wispp)
parses; its fields map as follows. Grammar (all counts u32, strings u32 length + bytes without NUL, ids u64):

```
u32  7                       version                        (byte_820BFAAC)          S3: bytes 0..3 = 00 00 00 07
str  name                    "cas_db"                       (CharacterEntity name)   S3: recipe_name
u32  type = 3                a1[18]   S3: RecipeTypes.CREATEACHARACTER (0 marquee, 1 livingworld, 2 vehicle, 3 createacharacter, 4 undefined, 5 test)
u32  f19 = 25 (0x19)         a1[19]   constant in 732 recipes; S3 writes 0x0F   (NF meaning)
u32  f21 = 2                 a1[21]   S3: "only_load_model_textures" test       (NF meaning)
u32  nLists                  a1[11]
nLists x {                   map<slot name, ...>, iterated in ascending (case-sensitive) name order:
    str  slotName            "Arm","Feet","Glasses","Hair","Hat","Leg","Organ","OuterTorso","Pants","Rostral","SkateBoard",
                             "SkateTruck","SkateWheel","Sock",...   (== PARTSLOT names; sorted in 732 of 732)
    u32  nAssets             always 1 (8457 of 8457)
    nAssets x {
        u64 assetId          == the installed part's MODEL id in 8313 of 8453 comparable lists
        u32 nModels          always 2: LOD 0 and LOD 2 (8457 each)
        nModels x {
            u8  lod          0 then 2
            u64 arenaId      S3 Model.ArenaID
            u64 modelFile    S3 Model.ModelName (the .psg file id, `0x........ .psg`)
            u32 nGroups      1 (16671) or 2 (243, female rostrals)
            nGroups x {
                u32 nMats    1 in every sample
                nMats x { u64 materialId   (== installed part's material id in 7194 of 8453)
                          u32 nTex
                          nTex x { str channel; u64 textureFile } }   channels: blurmask alpha specular normal environment decal diffuse decal2
            }
        }
    }
}
u8   hasCustomizations       1
Customizations v6 body       section 2.5   (S3 reads it as: "01 00 00 00 06", gender byte, RGB blocks, graphic blocks, body mods, 20 zero bytes, graphic vectors)
pad  zeros to a multiple of 4
u32  total                   = recipe length - 4 (the bytes before this word)
```

The recipe block's embedded Customizations is **identical** to the record's own in 144 of 732 records and differs in the
rest (the record copy is the live editor state and is newer); both parse with the same grammar.
Texture-channel order inside a material is not alphabetical and not a hash order: the observed constraints are
`blurmask < {alpha, specular} < normal < {environment, decal} < diffuse < decal2` (no conflicts in 732 recipes; I: pooled-string
creation order). All 732 recipes parse and re-encode with this grammar to the byte.

S3RecipeHandler field map (R for names that appear in code, I for the community names):

| S3RecipeHandler | TU3 |
|---|---|
| `Recipe.recipe_name`, `recipe_type`, header words `0F`, `02` | `CharacterEntity::Pack` header: name, a1[18], a1[19], a1[21] |
| `AssetList.asset_folder_name` | slot-name key (PARTSLOT name) |
| `Asset.AssetID` | `_CACPartID._model` of the installed part (`parts.txt` model) |
| `Model.ArenaID / ModelName / MaterialID`, `[0,0,0,1,0,0,0,1]` | arenaId, modelFile, nGroups = 1, nMats = 1, materialId |
| `Texture.texture_channel / texture_file` | channel string + textureFile |
| `RGBBlock` (0x2C bytes) | one 44-byte Customizations colour entry (slot, base, highlight, part model, part material); S3 keeps only the base RGB and writes it twice |
| `GraphicBlock` (URL, AssetID, MaterialID, 8 zero bytes, "http" flag) | one stamp entry (path, partModel, partMaterial, stampMaterial, isUserGen, key); the S3 writer fixes the key byte to the list index and `stampMaterial` to 0 |
| `body_mod_blocks` (19 floats) | `Customizations.morphs[19]`, **same order** as the zones below |
| `graphic_vector_list` shirt/upper/lower/board/hat | `params.placement[0..4]` (rotation radians, scale, x, y); S3 shows `rotation = raw / 6.3 * 360` (6.3 stands in for 2 pi, 0.3 % off) |
| `[0]*20` before the vectors | the five `params.location` words (S3 writes 0 = "location 0", the game default is -1 = none) |
| trailing `00 00 00 00 00 0F 58` | `isTopless` byte, 3 pad zeros, trailer word (S3 hardcodes 0x0F58; the game's value is the real length) |
| `skinniness`, `fatness` (indices 0, 1) | zones 0 (`global_fat`, target `fat`) and 1 (`global_thin`, target `thin`) in the game's `cac_morph_params`: **the two community names are the reverse of the game data**; which is right on screen is NF. All other 17 names agree with the game zones |
| `UKNOWN_BLOCK` (index 12) | zone 12 `mouth_height` |

### 2.5 `Customizations` v6 (`sub_82C2CF38` Serialize, `0x82C2D278` Deserialize) R

Used twice: inside the recipe (after `hasCustomizations`) and at the end of the record. In memory the object is
`Customizations*` (record +23780): +0 colour params, +4 stamp params, +8 morph vector, +12 placement block, +116 `isMale`.

| Field | Type | Meaning | Notes |
|---|---|---|---|
| `version` | u32 | 6 | Deserialize returns false otherwise |
| `isMale` | u8 | +116 | equals `male` (489 of 732 are 1); it is not "topless", `isTopless` is the last byte of the placement block |
| `colourMax` | u32 | 13 | `Customizations(maxColours=13, ...)` ctor 0x82C2C380 |
| `nColours` | u32 | 13 in all 732 | one entry per colour slot, slot order 0..12 in every record |
| colour entry (44 bytes) x n | u32 `slot`; f32 `base[3]`; f32 `highlight[3]`; u64 `partModel`; u64 `partMaterial` | the render colours (linear RGB; may exceed 1, e.g. (2.5,2.5,2.5)) and the part they tint | `SetColourization` 0x82C2C688 (colour, colour, model id, material id, key) |
| `stampMax` | u32 | 5 | |
| `nStamps` | u32 | 0..5 (distribution 1/36/55/190/340/110 over 0..5 in the 732) | one per key |
| stamp entry | u32 `pathLen`; char path[pathLen]; u64 `partModel`; u64 `partMaterial`; u64 `stampMaterial`; u8 `isUserGen`; u8 `key` | see section 2.6 | `SetTextureStampInfo` 0x82C2C9A0 (isUserGen, path, stampMaterial, partModel, partMaterial, key); 288-byte memory entries: path[256] +0, partModel +256, partMaterial +264, stampMaterial +272, isUserGen +280, key +281 |
| `nMorphs` | u32 | **19** in all 732 | |
| `morph[19]` | f32 | raw morph value per zone, range 0 to 0.5 (zone defaults 0 or 0.25) | `DeserializeMorphs` 0x82C2DAE8 |
| `location[5]` | u32 | -1 (0xFFFFFFFF) none, else 0..3 | per zone slot 0 shirt, 1 upper tattoo, 2 lower tattoo, 3 board, 4 hat; shirt/upper: 0 front, 1 back, 2 left arm, 3 right arm; lower: 0 left leg, 1 right leg; board/hat: 0 (counts in 732: zone 3 is 0 in 731) |
| `placement[5][4]` | f32 | {rotation rad, scale, translateX, translateY}; defaults {0, 1, -1, -1}; example board {1.571, 0.790, 0.358, 0.134} | matches `Record::placements`; the port notes "placement not reset by Initialize" |
| `isTopless` | u8 | 1 while no outer torso is worn (25 of 732, inside this block at +100) | |

Colour **slots** (R, same as the port): 0 hat, 1 hair, 2 skin (head), 3 skin2 (arms), 4 skin3 (legs), 5 skin4 (torso), 6 eye,
7 eyebrow, 8 facial hair, 9 top, 10 sock, 11 skateboard, 12 bottom. `colourId[slot]` (record) names the palette entry;
the Customizations entry holds the rendered values. Cross-check against `private/menu/cas/attrib.txt`: every one of the 732 x 13
colour ids resolves to a `cac_colour` key (0 misses). The Customizations base/highlight equals that entry's swatch
(`Hash_97462E6ABC78A423` base, `Hash_BC3B0D9B2DB64358` highlight) per slot in: hat 677 of 732, hair 710, head 722, arms 716, legs 642,
torso skin 633, eye 732, sock 701, skateboard 732; but only **121** for eyebrow and facial hair (slots 7 and 8 copy the **hair**
colour's values instead: 612 of 732 equal slot 1), **286** for the top (slot 9) and **149** for the bottom (slot 12), where the
rendered values are user-chosen or "colourizable" values outside the palette (for example top (0.4, 0.1, 0.4), bottom (2.5, 2.5, 2.5)
with highlight 0). Skin slots 2..5 are equal to each other in 721..722 of 732. The tinted part ids per slot follow `CASAssembler::CorrectColours` 0x8253FFA8 (see CREATE_A_SKATER.md); slots 7, 8
and 11 never carry one (732 of 732 invalid), slot 2 always carries the installed head, slot 12's part is often a stale older pair
(only 31 of 732 equal the installed pants).

### 2.6 Stamps, tattoos, custom graphics R

The record keeps one stamp per **key**: 0 hat, 1 shirt, 2 board, 3 upper tattoo, 4 lower tattoo (stamp key byte counts in the
732: 462 / 278 / 717 / 542 / 627). For each stamp (measured):

- `partModel/partMaterial` = the target part: key 0 the installed **Hat** (462 of 462), key 1 the **OuterTorso** (278 of 278), key 2
  the **SkateBoard** (only 141 of 717 equal the currently installed deck; the rest keep the id of an earlier deck), key 3 the **Arm**
  (520) or OuterTorso (22), key 4 the **Leg** or an invalid id.
- `isUserGen = 0`: `path` = the Misc part's `MaterialVariantName`, `stampMaterial` = its material id (a built-in tattoo, brand or team
  logo; `parts.txt` Misc slot). `isUserGen = 1`: `path` is the web address of an online graphic, `stampMaterial` = `kInvalid`
  (all 1,295 user-gen stamps; 50 % of the 2,626 stamps in the 148 saves are online graphics).
- Zone `location[z]` and `placement[z]` hold position and transform (section 2.5). A stamp with `location -1` can exist
  (lower tattoo 328 times, upper 93): the stamp is kept but not shown.

### 2.7 Part ids and slot order R

`_CACPartID` = `{u64 model; u64 material}`, the same 64-bit asset ids as the part database (`private/menu/cas/parts.txt`
columns `model`, `material`, hex). `installed[26]` is indexed by the TU3 PARTSLOT order, identical to the port's `cac::Slot`
enum: Arm 0, Leg 1, Hair 2, Rostral 3, Torso 4, Feet 5, Accessory 6, Equipment 7, Skeleton 8, Organ 9, Misc 10, SkateBoard 11,
SkateTruck 12, SkateWheel 13, Beard 14, Pants 15, Underwear 16, Sock 17, Hat 18, Belt 19, Glasses 20, WristItem 21, InnerTorso 22,
OuterTorso 23, Piercings 24, Jewellery 25. Check over all 732 records: 8,914 installed ids; 8,896 (99.8 %) are found in `parts.txt`
and **every one is in the slot its position says** (0 slot mismatches); 18 are parts missing from the shipped database (5 hair,
12 glasses, 1 hat: DLC / promo parts). Which slots are installed: Rostral, Feet, Organ, SkateBoard, SkateTruck, SkateWheel, Pants,
OuterTorso always; Hair 730; Arm 721; Hat 649; Sock 514; Glasses 151; Leg 107; InnerTorso 96; Accessory 43; Jewellery 37;
WristItem 10.

### 2.8 Owned parts R

`owned[slot]` is the set of parts the profile owns in that slot (79,109 ids in 732 records, 267 not in `parts.txt`); duplicates
occur (the same id listed twice). Written by `GetOwnedPartIDs` 0x82DDECC8 per slot, total capped at 6000, padding entries
`kInvalidPartID` up to exactly 6000. The port treats every unlock as owned (HOST policy), so it should write a plausible owned set
(for example every `IsUsedInGame`, not-locked part) or copy the loaded one.

### 2.9 Closet and outfits R

Closet (`sub_82DDB250`, `Closet::Deserialize` 0x82DDB2F8):

| Field | Type | Meaning |
|---|---|---|
| version | u32 | 1 (Deserialize requires it) |
| `lastWornMale` | u32 | outfit index, 0 in 731 records (0xFFFFFFFF in one) |
| `lastWornFemale` | u32 | 1 in 731 |
| `nOutfits` | u32 | 2 in all 732 (the memory vector is a fixed vector of two) |
| outfit x n | Outfit v4, 17,763 bytes each | saved male and female looks (flag byte 1 = male: 733 male, 731 female) |

Outfit v4 (`sub_82DDAB00` Serialize, 0x82DDAD50 Deserialize; memory stride 18048):

| Field | Type | Meaning |
|---|---|---|
| version | u32 | 4 |
| `thumbnail` | bytes[15000] + u32 size | portrait of the outfit (JPEG in 1,340 of 1,464) |
| 13 x colour (48 bytes) | f32 base[3], f32 highlight[3], u64 partModel, u64 partMaterial, u64 colourId | same slots as above, colourId = `cac_colour` key |
| `isMale` | u8 | gender of the outfit; `SwitchToOutfit` copies it to record `male` and `Customizations.isMale` |
| `installed[26]` | 26 x 16 bytes | parts of the outfit |
| `morph[19]` | f32 | zones as above |
| 5 x stamp | u8 `isUserGen`, u32 `key` (-1 free), u64 stampId model, u64 stampId material, u64 partModel, u64 partMaterial, bytes[256] path | 293 bytes each; note the pair order on disk: (+280,+288) then (+264,+272) |
| `stance` | u32 | restored by `SwitchToOutfit` |
| `style` | u32 | **written but skipped on load** (Deserialize advances 4 bytes without storing it); 3 in 1,462 of 1,464 |
| `skinNormal` | bytes[64] | NUL-terminated, the bytes after it are stale (garbage in every outfit) |
| placement block | 5 u32, 5 x 4 f32, u8 | same 101-byte block as section 2.5 |

### 2.10 Custom (user-generated) graphics R / I

A custom graphic is **not** embedded in the skater. A stamp with `isUserGen = 1` stores only its web address. The file keeps a cache
of **four** downloaded graphics (section 2.1): the client registers each non-empty slot as a memory texture
(`SimCharacterManager::Update` 0x827D5DC0 posts URL and `ram:<buffer>-<length>` pairs to the render manager), so a stamp renders
when its URL equals one of the four cached URLs. Any other online graphic needs the web service (`skate3_web`), which is gone: it is
not recoverable from the save. Measured: all 592 slots in 148 saves hold the 0x14228-byte RW4 (579) or are empty (13); of the
1,295 user-generated stamps in the 732 records only 375 (29 %) have a URL that is one of that save's four cached URLs, so most
online graphics on a loaded skater cannot be displayed offline (R measured).

The RW4 payload is the same container as a game `.rx2` (Xbox 360 platform tag `xb2`, version string `454`, 0x228-byte header,
then pixel data). **I**: 0x14228 = 0x228 + 0x14000, and 0x14000 = 256 x 256 DXT5 (65,536) + 128 x 128 (16,384): a 256 x 256
DXT5 texture with two mips; the buffer capacity 86,016 = 65,536 + 16,384 + 4,096 (a third mip) agrees. The community "importing
graphics" template (`Skate_3_RPCS3_Save_Editor\logo template\edit this.dds`) is "dxt5, generate mip maps", consistent with
that. The port's `decode_rx2_ui_textures` (Xenos DXT5) should read the valid prefix directly (not run).

### 2.11 Encodings R

| Item | Encoding |
|---|---|
| part id | u64 model, u64 material, big-endian, 16 hex digits in `parts.txt` (`c1bfb2aab883833c 2c7f3817001721df`); invalid = `01678C4862139059` twice |
| colour (palette) | u64 `cac_colour` collection key, found with `AttribDb::by_key("cac_colour", key)`; -1 = none |
| colour (render) | f32 RGB triples, linear, base and highlight (`i_modulateColor1/2`), may exceed 1 |
| morph | f32 raw value in the zone's `cac_morph_params` range (0..0.5), index = zone number (`Hash_3D15CA957C745188`); normalized = (v - min)/(max - min); 19 stored zones (the memory array `CASMorphParams` has 21; zones 19 and 20 are not saved) |
| zones 0..18 | 0 global_fat, 1 global_thin, 2 brows_rotation, 3 brows_height, 4 brows_depth, 5 nose_curve, 6 nose_width, 7 nose_length, 8 nose_height, 9 mouth_width, 10 mouth_corner, 11 mouth_lipsize, 12 mouth_height, 13 chin_length, 14 jaw_chiseled, 15 jaw_depth, 16 eye_width, 17 eye_height, 18 eye_rotation (from `attrib.txt`; measured morph ranges per zone 0..0.5, none beyond) |
| placement | rotation in radians (f32), scale, translate x, translate y; default (0, 1, -1, -1) |
| truck / wheel | f32 0..1 (samples: 0.0/1.0, 0.3/0.3, 0.7/0.7, 0.4/0.4, 0.5/0.5; a fresh slot gets 0.7/0.7) |
| gesture | u32 index into the 37-entry table (0 = first entry) |
| stance / style / posture | u32, section 2.2 |
| hat | u32, always 0 |
| web address | `http://skate3_web/skate3/content/XBL2/LOGO/<n>/<n>/<id>.rx2`, up to 255 characters |

### 2.12 Defaults and failure behaviour R

- Fresh slot (`sub_82519538`): `CACRecord::Init` 0x82DDEBF8 (recipe reset, all installed = invalid, owned cleared, thumbnail
  zeroed, size 0, colour ids -1, closet emptied, last worn -1), `isMale = 1`, morph vector from `CASMorphParams::Init(male)`
  (19 values), `truck = wheel = 0.7`. The reset `sub_82DDE700` sets size 0, hat 0, stance 0, style 3, posture 0, +8236 = 1,
  gestures = `GestureSet::Reset` 0x824FA730 (I: the first four entries of the allowed set), male 1, body name empty.
- LoadData: version 8 required; slot 0 is reset first; for each slot the bool decides whether a record follows; a record that
  fails to deserialize resets that slot. Then `LoadUserGenData`.
- SaveData writes `IsCharacterValid` for each slot, then for a valid slot allocates `sub_82DDFF20(record)` bytes (an upper bound),
  serializes, writes exactly the produced length.

### 2.13 Consumers summary

| Data | Consumer (address) |
|---|---|
| whole record (editor state) | `CASSimManager::Startup` 0x82535D10 edits the slot in place; `CASPlayerExtractor::ExtractPlayerParts/Colours/Morphs/TextureStamps` 0x8253DA60 / 0x8253DAC8 / 0x8253DBB0 / 0x8253DC38; `CASPlayerInitializer::InitializePlayer` 0x8253D470; `CASAssembler::Correct` 0x8253F648 |
| recipe | `CharacterEntity::Unpack` 0x82C277B0 (gameplay and team character load); regenerated by `CASPresManager::Shutdown` 0x8253B1A8 |
| truck, wheel, stance, style, male, hat | `Character::PlayerLoaderImpl::ApplyPlayerAttributes` 0x827D8450 (record index from the request; `PlayersBackEnd` entries 0x83067068 + 168*player) |
| thumbnail | team / CAS screens (copy sites `sub_825364B8`, `sub_8264FE18`; reader sub_82651138, sub_82654360 around 0x8265xxxx) I |
| user graphics | `SimCharacterManager::Update` 0x827D5DC0, CASStampOperation::OnSimCharacterLoaded 0x82545850 |
| outfits | `StoreCurrentOutfitInCloset` 0x82DDF3A0, `SwitchToOutfit` 0x82DDF428 (gender switch in CAS) |

### 2.14 Cross-check results and the community saves

- 148 user saves: 732 records, all parse to the last byte and re-encode identically (`rt.py`); recipes 732 of 732 identical re-encode
  of their grammar (`chk_recipe.py`); 8,457 asset lists all with 1 asset and 2 LODs.
- 118 Xbox files: 112 fully consistent (560 records); 6 hand-edited saves (`no body to love`, `sam_new but no body`, `invisible(braclet)`,
  `mike no crowbar`, `rainbow no body`, `xmas skater`) have **valid record envelopes** (all 30 records round-trip) but slot 0's recipe
  does not follow Pack's grammar to the letter (asset lists deleted or re-sized by the editor; for `invisible(braclet)` the list count
  is 1 followed by leftover bytes, for `xmas skater` the trailer is 4416 while 4064 bytes parse). The game still loads them, so
  `Unpack` is tolerant of trailing/short data (I; not traced). A port reader must treat the recipe as opaque unless the grammar
  fits, and parse the record envelope with the recipe skipped by `S`.
- Community-vs-game differences: morph index 0/1 names (section 2.4), rotation scale 6.3, hardcoded trailer and location words in
  the Python tool's writer.

---

## 3. Mapping to the port's `cac::Record` R/I

`Record` (assets/include/skate3/assets/create_skater.hpp) <-> a CAC record slot:

| `Record` field | Save source / target | Notes |
|---|---|---|
| `male` | `record.male` (R+40); also `Customizations.isMale`, recipe copy, outfit flag | write all of them |
| `body` | `skinNormal` (R+45) | "average" in all samples; keep the 64 raw bytes if unchanged |
| `installed[26]` (part indices) | `installed[26]` ids: look up `(model, material)` in `PartDb` (`PartDb::find` takes the hex strings); `kInvalidPartID` -> -1 | slot index == `cac::Slot` value (verified). An id missing from `PartDb` (DLC, 18 of 8,914) must be kept in a side map and written back as is |
| `truck`, `wheel` | f32 at R, R+4 | direct |
| `stance`, `style`, `posture` | u32 at R+12, +16, +20 | direct (`stance` 1 = regular as in the port's doc) |
| `gestures[4]` | u32 at R+24.. | direct; indices of the 37-entry table |
| `morphs[21]` | `Customizations.morphs[19]` (record copy), zone = index | zones 19, 20 keep their defaults and are not stored; raw values, no normalization |
| `colours[13]` (names) | `colourId[13]` | key -> name with `AttribDb::by_key("cac_colour", key)`; "" or -1 = zone default |
| `stamps` (`key`, `path`, `material`) | `Customizations.stamps` | `key` = last byte; `path` = path; `material` = hex(`stampMaterial`). **Missing in `Record`:** `isUserGen` (needed so URL stamps are not looked up as a part path) and the target part ids (derive them from `installed` by key: 0 Hat, 1 OuterTorso, 2 SkateBoard, 3 Arm, 4 Leg; keep the loaded ones when the part is unchanged) |
| `locations[5]`, `placements[5][4]`, `topless` | placement block of Customizations | direct (u32 location, -1 = none) |
| (none) | `hatType` R+8, `unk8236` R+41 | keep raw (hat 0, 1) |
| (none) | `thumbnail` + size | keep, or capture a JPEG 160 x 320 and zero-pad; stale bytes after `thumbSize` need not be reproduced (I) |
| (none) | `owned[26]` | keep the loaded lists; for a new skater generate from the unlock model |
| (none) | closet (2 outfits) | keep; a new skater gets one male and one female outfit built from the defaults (`lastWornMale = 0`, `lastWornFemale = 1`) |
| (none) | recipe | see below |

Suggested port data (new, to avoid losing bytes):

```cpp
struct CacSlotExtras {            // everything a Record cannot express, preserved verbatim
  std::vector<std::uint8_t> recipe;                // S bytes, may be empty
  std::array<std::uint8_t,15000> thumbnail; std::uint32_t thumb_size;
  std::uint32_t hat_type, unk8236;                 // R+8, R+41
  std::array<std::uint8_t,64> skin_raw;            // R+45
  std::array<std::vector<PartId>,26> owned;        // 6000-padded on write
  std::vector<std::uint8_t> closet;                // 16 + 2*17763 bytes
  std::vector<ColourRaw> colours;                  // 13 x {slot, base[3], hi[3], model, material}
  std::vector<StampRaw> stamps;                    // incl. isUserGen, part ids
};
struct CacUserGen { std::uint32_t len; std::array<std::uint8_t,256> url; std::vector<std::uint8_t> data; float colour[4]; }; // x4
```

Read: `TupleReader` over the leaf: loop `for s in 0..4 { if (r.flag()) record[s] = r.any(); }`, then `r.u32() == 3`, then
4 x (`bytes(86016)`, `u32`, `bytes(256)`, 4 x `f32`). Parse each record with the grammar in sections 2.2 to 2.9 (all offsets are
determined by `S` and fixed counts: the closet and customizations start at `R + 111737` and the closet is always two
17,763-byte outfits in retail data; parse by the counts anyway).
Write: emit the same order; a slot is "valid" only when the head part is installed and `S != 0` (otherwise write the bool 0 and no
record). Recompute `S` and every length. Keep `recipe` bytes when nothing that feeds it changed (installed parts, colours, morphs,
stamps, locations, placements, gender). When something did change, regenerate it with the Pack grammar (section 2.4): one asset
list per non-empty slot **in ascending slot-name order**, one asset (id = part model), two models (LOD 0 and LOD 2; arena id, model
file id from the cas_db LOD entry; one group, one material = the part's material id; texture list from the material's shader
parameters, channels in the order given above), then `hasCustomizations = 1` and the Customizations block, zero padding to a
multiple of 4 and the `length - 4` trailer. The LOD 0 / LOD 2 pairing, the arena ids, the model-file ids and the per-material
texture ids come from the `cas_db` XML the port already reads (`assets/src/cas_db.cpp`); mapping each cas_db field to a recipe
field is **I** (the shapes and the part-id identity are R, the field-level source of arena/model/texture ids was not traced).
Recipe regeneration also needs the exact texture-channel order for channel pairs that never co-occur (alpha vs specular,
environment vs decal): NF.

To produce a **valid** `Customizations` from a `Record` when no raw extras exist: for each colour slot s, `base`/`highlight` from
the `cac_colour` swatch, `partModel/partMaterial` from `CorrectColours` (1 hair part; 2/3/4 head, arms, legs; 5 and 9 the outer
torso as in CREATE_A_SKATER.md; 10 socks; 12 pants; 0 hat), slots 7/8 copy the hair colour with an invalid part, slot 11 invalid;
morphs from `Record::morphs[0..18]`; stamps and params from `Record`. This reproduces the palette-driven entries (hat 92 %, hair 97 %,
skin 86 to 99 %, eye and skateboard 100 %, sock 96 % of the measured colour entries) but not eyebrow/facial-hair (17 %, until the
copy-the-hair rule is applied), top (39 %) or bottom (20 %); those are user-chosen values that only a preserved raw `colours`
array can keep.

---

## 4. STATISTICS / StatsBackEnd::Data v21 (`f20e404a/128302a4`) R

Save: sub_8250F130 (called by the save manager through the `IMemcardSavable` of `StatsBackEnd`; the table at 0x8302CD0C refers
to it); Load 0x8250ED50 (requires version 21, then reads with `sub_8250EC10`, which tolerates older/shorter lists by count).
Class `Sk8::BE::StatsBackEnd` (size 404, `StatsBackEndCore` fields: +16 `mDmoStatInfo`, +24 `mStatsInfo`, +32 `mPersonalBestsInfo`).
1,181 tuples: 1,169 four-byte, ten 1,408-byte, one 44-byte (checked on 148 saves and 112 Xbox files, consumed to the last tuple).

| Tuples | Type | Field | Meaning |
|---|---|---|---|
| 0 | u32 | `nStats = 65` | |
| 1..65 | f32 x65 | `statistics[i]` | `tStatsInfo` (12-byte elements, value at +8, set by sink 0x8250ECE0); career counters (I): e.g. sample 29, 1905, 345, 59, 867, 1,311,691, 486,552.78 ... ; names NF |
| 66 | u32 | `nDmo = 13` | |
| 67..79 | f32 x13 | `dmoStat[i]` | 8-byte elements, value at +4 (sink 0x8250ED00); sample [77.99, 0 x12] (I: accumulators, names NF) |
| 80 | u32 | `nPersonalBests = 35` | |
| 81..115 | f32 x35 | `personalBest[i]` | `tPersonalBestInfo` 16 bytes, value at +0 (sink 0x8250ED18, which zeroes the +13..+15 flag bytes on load); `UpdatePersonalBests` 0x8250EB78 only raises it; some entries hold 4,118,282,240 / 2,147,483,648 sentinels |
| 116 | u32 | `nMoved = 52` | |
| 117..168 | f32 x52 | `timeMoving[i]` | `MovableObjectStatGroup`, seconds each object type has been moved (`GetNumObjectTypesMoved` 0x8250E7A8) |
| 169 | u32 | `44` | |
| 170 | bytes[44] | `bailStats` | `sBailStatsData` (11 words): breaks, dislocated, total bails, sprained, bruised, scraped, tweaks, carsHit, pedsHit, then two more words with `timeBailing` as a float (field list from the ctor 0x8250CFF8, I for the order) |
| 171 | u32 | `nHom` | number of live "Hall of Meat" bail records (0 in the sample) |
| 172 | u32 | `1408` | element size |
| 173..182 | bytes[1408] x10 | `hom[0..9]` | `HOMResultsData` (1,408 bytes in TU3): a `BailScoringOutData`, then `time` year/month/day/hour/minute/second, break/dislocated/sprained/bruised/scraped counts, location id (u64), 25 broken-bone flags; unused entries are `HOMResultsData::Reset` defaults, always all ten written |
| 183 | u32 | `332` | |
| 184..1179 | u32 x3, 332 times | `trick[i] = {a,b,c}` | one counter triple per trick name in the table at 0x820862BC (24-byte rows, name pointer first: `fspowerslide`, `bspowerslide`, `nosemanual`, `tailmanual`, `fsrevert`, `bsrevert`, `bs_5_o`, `bs_50_50`, ... `lateflip_darkcatch`; looked up by string hash in the global trick-stat map `0x83067070 + 104`); sample (176, 175, 1), (13203, 13096, 107): I: attempts, landed, bailed |
| 1180 | width 0 | terminator | |

Counts and the 1,169 = 170 + 999 four-byte tuple arithmetic hold in every file. Port: read into `std::array<float,65>` ... and keep
the ten 1,408-byte records and 996 trick words opaque; the stats feed the pause-menu "Statistics" pages, personal bests and bail HUD.

## 5. DYNAMICOBJECTS / DynamicObjectsBackEnd::Data v4 (`1cf68bae/42159ea4`) R

Save 0x82510698 (first `ResetAllDynamicObjects`, then iterates `LWDynamicObjectLocatorMan`'s persistence hash table at `+37008`
of the Living World manager), Load 0x82510520 (requires version 4; each record must be a 112-byte tuple, at most 512; calls
`AddLocatorToPersistence(locatorID, data)`, then `RecreateStreamedLocators`).

| Tuple | Type | Field | Meaning |
|---|---|---|---|
| 0 | u32 | `count` | 0x200 (512) in 145 saves, 199, 73 and 303 in three others |
| 1..count | bytes[112] | `locator[i]` | `tPersistentLocatorData`: +0 `mTransform` (quaternion x,y,z,w + position x,y,z,1, 32 bytes), +32 `mInitialStreamTransform` (32), +64 `mLocatorID` (u64), +72 `mModelID` (u64), +80 `mAttachmentTime` (i32), +96 `mPriority` (i32), +100 `mSafety` (i32); the other bytes (84..95, 104..111) are padding / unknown. Layout from the type database of the symbol file plus a sample record (quat (-0.028, 0.061, 0.0017, 0.998), position (71.3, 157.1, -732.4), priority 2, safety 1) |
| count+1 | u32 | `tick` | `LWDynamicObjectLocatorMan.mTick` (persistence age counter), 0x8577 to 0x1A309FF over the 148 saves |
| count+2 | width 0 | terminator | |

Order is the hash-table iteration order, not sorted. Consumer: the free-skate world restores moved/knocked objects.

## 6. Sk8ChallengeSystem (`34dd3dfd`) R

`Sk8ChallengeSystem::SaveData` 0x825528C8 writes the hull chunk and then the discovery chunk (`sub_8255C6A0`); load is
`sub_825529A8` calling 0x82D51F80 (`cChallengeDynamicHullManager::LoadData`) and `sub_8255C580`.

### `ad4fab48` `cChallengeDynamicHullManager::Data` v3

| Tuple | Type | Field | Meaning |
|---|---|---|---|
| 0 | u32 | `size = 3096` (0xC18) | |
| 1 | bytes[3096] | `hullStates` | `GenerateDynamicHullRestoreBuffer` 0x82D52060 -> `PackHullStates` 0x82D52138: u32 3 (format), u32 `GameTypeFlags` (0 when `includeOverrideFlags` is false: 0 in all 148), u32 `n`, then 256 entries of {u64 hull-name hash key, u32 state}, real ones first in key order, the rest `FFFF..FFFF` / `FFFFFFFF`; the last 12 bytes (3084..3095) are uninitialized heap contents (not written by Pack) |
| 2 | width 0 | terminator | |

All 148 saves hold n = 1, state 87,400,884. Load: ReadUInt size (non-zero), ReadData, `UnpackHullStates` 0x82D52238 (version 3 required, then `LookupValues[key] = state`).

### `5f4cad58` `cChallengeDiscoveryManager` v1

| Tuple | Type | Field | Meaning |
|---|---|---|---|
| 0 | u8 | `flag` | `a1+32`: 1 in 146 saves, 0 in the two one-skater saves |
| 1 | u32 | `512` | capacity |
| 2..1025 | (u64 key, u32 state) x512 | `discovered[i]` | challenge/hull id -> state, sorted ascending by key, padded with (0,0) (value 2 = 4,736 entries, 1 = 30 over all saves; 1 Discovered, 2 SeenIntro: eDiscoveryStatus 82838788) |
| 1026 | width 0 | terminator | |

Load keeps only entries with key != 0 (`map[key] = state`, stops at 512).

Port (`career_story_load_discovery` / `career_story_save_discovery` in `tools/deck_viewer/main.cpp`): the same 512 entries. Builds up to v0.1.3 wrote the
count of a list that had grown but not its new entries (`save_components.cpp`, `Wr::list`): with the first spot found the section held "1" and no spot, could
not be read again and was never written again; a save from the original, whose 512 entries are always there, took no new spot at all. Such a section
starts again with the next spot that is found; the ones lost before have to be found again.

---

## 7. Team, and what else touches these slots

- The **team names, the team name and the team graphics** are in `Progression::TeamData` (`710a6b95/a3bdd9cf` v8; the name
  string is referenced by `sub_827CE580` and `sub_827CE7B0`, the `Progression::TeamBrandManagerData` chunk `8862c6f1` by
  `sub_827C7770` and `sub_827CE580`; which of them saves and which loads was not traced, I). A measured save has
  17-byte name fields (name text then stale bytes) with a 1-byte flag, a u64 id, five repeated graphic blocks
  (`u32 128, u32 256, u32 format, u32 mips, bytes 40,960` then `u32 128, u32 256, u32 0x18280086, u32 1, bytes 131,072` = a
  128 x 256 DXT5 mip chain and a 128 x 256 RGBA8), and two further blocks (`256 x 128`). **I**: these are the team's graphics, one
  set per member. Fields and ordering are for SAVE_CAREER.md.
- The five CAC records are the playable skaters of the team (R: loader takes a record index; I: 0 = you, 1..4 the other characters).
  `TeamManagement` (translator 0x825C3498: `GetTeamData` 0x825C36B0 builds the Apt array from the progression team
  object, `GetSelectedTeammateData` 0x825C38F0) shows their JPEG portraits (I) and names (from TeamData). The link
  between a name tuple and a CAC slot index is by position (I); not traced.
- `ProfileBackEnd::SetProfileName` 0x82500BC8 owns the leader's name (profile chunk `e9f3bbb9/b769659d`); not part of CAC.

## 8. Verification log

Scripts (scratch only, `...\scratchpad\save\`): `savelib.py` (container), `cacrec.py` (record, recipe, customizations parsers and
encoders), `check_all.py`, `rt.py`, `chk_recipe.py`, `colours.py`, `partmatch.py`, `rec_vs_recipe.py`, `stats.py`, `dyn.py`,
`disc.py`, `xbox_check.py`, `fin_checks.py`; IDA scripts in `...\save\s\` over the DB copy `save\db\work.i64`.

| Check | Result |
|---|---|
| 148 user saves: CAC chunk tuple order (5 flags, records, 3, 4 x 7) | 148 / 148 |
| CACRecord parse + byte-identical re-encode | 732 / 732 |
| closet and customizations at `R + 111737` | 732 / 732 |
| recipe parse (Pack grammar), trailer = length - 4 | 732 / 732 |
| installed part ids found in `parts.txt` with matching slot | 8,896 / 8,914 (0 slot mismatches) |
| colour ids resolve to `cac_colour` | 9,516 / 9,516 |
| STATISTICS consumed to the last tuple | 148 / 148 (+112 / 112 Xbox) |
| 118 Xbox files: record envelope | 118 / 118 files; recipes 112 grammar-clean, 6 hand-edited |

## 9. NF / open items

1. Meaning of `RecipeData` +8236 (always 1), recipe header words `f19 = 25`, `f21 = 2`, the 4 floats per cached graphic.
2. Names of the 65 / 13 / 35 / 52 statistics and the exact order inside `sBailStatsData`; trick triple semantics (I only).
3. Exact texture-channel order for non-co-occurring channels (alpha vs specular, environment vs decal) when regenerating recipes;
   field-level source of arena / model-file / texture ids in `cas_db` (I).
4. Whether `fat` or `thin` is zone 0 on screen (game data says fat; the community says skinniness).
5. Decoding of a cached RW4 to pixels was not run; the DXT5 256 x 256 + mip layout is inferred from sizes and the community template.
6. Which fields `CharacterEntity::Unpack` accepts when the grammar does not fit (hand-edited recipes still load).
7. The slot-to-name mapping of TeamData names to CAC records 1..4.

Suggested hooks (names only, nothing created): `decode_cac_chunk(span) -> {5 x optional<Record + CacSlotExtras>, 4 x CacUserGen}`,
`encode_cac_chunk(...)`, `cac_record_to_record(const CacSlot&, const PartDb&, const AttribDb&) -> cac::Record`,
`record_to_cac_slot(const cac::Record&, CacSlotExtras&, ...)`, `build_recipe(const cac::Record&, const CasDb&)`,
`decode_stats(span) -> StatsChunk`, `decode_dynamic_objects(span)`, `decode_challenge_hulls(span)`, `decode_challenge_discovery(span)`.
