# Photos, replays and skate.Parks: the content-save files (TU3 Xbox 360, PS3 samples)

Date: 2026-11-01. Scope: every Skate 3 save except the profile `SKATER.P` (`memcard_save.hpp` / `profile_save.hpp` own that).
Labels: **R** recovered (read in TU3 code or measured in a sample; addresses / file names given), **I** inferred, **NF** not found.
Evidence: TU3 image `research/private/tu3/tu3-mapped.bin` (base 0x82000000); Hex-Rays on a scratch copy of the partial-symbol DB (the
class names in that DB come from another build and are partly crossed, see "Naming caveat"); the PS3 sample folders
`BLUS30464-{CFOTO,REPLY,SPARK}_SKATER` and the Xbox CON package `xbox modding/black box/saves/SPARK_SKATER` (17 parks). Nothing in
the samples was modified; the extracted copies live in the session scratch folder only.

Checks that back the tables below (all run on the real files):
- Xbox `SPARK_SKATER`: the STFS header, volume descriptor and file table parse; all 34 content files (INDEX, DDATA, 16 x `.H`, 16 x `.B`)
  pass: MC02 wrapper sizes, payload CRC, wrapper CRC and the payload's own leading CRC word (34 / 34). `RMCDEL` is 32 zero bytes.
- The 16 park records in its DDATA each carry an FNV-1/64 hash that equals the hash of that park's body block (16 / 16).
- 305 terrain records of park 1 decode to unit quaternions and to catalogue names of `private/menu/park_catalog.txt`.
- PS3 `CFOTO` and `REPLY`: every INDEX / DDATA / `.H` / `.B` CRC matches (replay `.B` with +5000, see 3.3).

---------------------------------------------------------------------------------------------------------------------------------

## 0. Answers in one table

| Question | Answer | Label |
| --- | --- | --- |
| What is a "content save"? | One container per type holding `INDEX` + `DDATA` (shared) and, for every item id N (hex), `N.H` (header + JPEG thumbnail) and `N.B` (body). Xbox: one STFS CON package per type; PS3: one folder per type. | R |
| Container / entry names | `PHOTO_SKATER`, `CFOTO_SKATER`, `REPLY_SKATER`, `SPARK_SKATER` (profile: `ALIAS_SKATER`). PS3 folders `BLUS30464-<name>`. | R |
| Per-file layout | `[u32 CRC][data]`; CRC = EA CRC (`ea_memcard_crc`) of everything after the first word. Xbox wraps every file in the 0x1C-byte `MC02` wrapper (same wrapper as `SKATER.P`); PS3 files have no wrapper. | R |
| Item ids / file names | hex without leading zeros, upper case (`A.B`, `10.H`); the next id is `last id + 1` of the type's list (ids are never renumbered). | R |
| Limits | 100 photos, 100 career photos, 100 parks, 60 replays; INDEX holds at most 112 ids. Park body <= 0x40000 bytes, replay body 0xF00000, photo JPEG <= 153600, thumbnail JPEG <= 15360. | R |
| `RMCDEL` | EA RealMC bookkeeping file, 32 bytes, first big-endian u32 = number of deleted `.H`+`.B` pairs whose STFS space can be reused; rest zero. Hidden from the game's entry listing. Never read on load. | R |
| `LDATA` | A third reserved meta-file name (like INDEX and DDATA) that no Skate 3 class produces; buffer letter `'L'` exists in the manager but is in nobody's type list. | R (never produced) |
| Photo body | Xbox PHOTO: `[CRC][u32 n][JPEG n bytes]`. CFOTO-class (the PS3 sample): `[CRC][u32 n][JPEG][u32 m][16 B texture header][DXT1 mip chain]`. | R |
| Replay body | `[CRC+5000][packed header][ICE edit tracks][DataMan frame stream]`, 15 MiB payload; the stream is `DataSystem::Serialization::Serializer_Implementation`, i.e. TU3's DataMan replay buffer. | R (framing), NF (per-property content) |
| Park body | `[CRC]['ABCD0001'][u32 n1][park data block n1][u32 n2][full-size JPEG screenshot n2]`, <= 0x40004 bytes. Park data block = terrain pieces, dynamic objects, model lists, spawn matrix, unlock hashes, DLC codes, teleporter buffer. | R |
| Park DDATA record | 224 bytes (Xbox, sample-verified): ids, FNV-1/64 body hash, file id, template id, flags, name[16], author[16], tags. | R |
| Port's save today | `private/parks/<park>.name` + `.layout` ("asset x y z yaw"); no photos or replays. | R |

---------------------------------------------------------------------------------------------------------------------------------

## 1. The container layer

### 1.1 Xbox 360: STFS CON packages (R, sample `SPARK_SKATER` and `ALIAS_SKATER`)

One package per type, one file in the user's save folder, named exactly like the entry: `SPARK_SKATER`, `REPLY_SKATER`,
`PHOTO_SKATER`, `CFOTO_SKATER`, `ALIAS_SKATER`. The entry name is built by `IMemcardFile::InitMultiFile` (0x82BF80F0):
`"%s%s%s%s"` over (save prefix, type prefix, separator "_" at 0x824FBAA8, "SKATER") into `MemcardManager::mFileDataContainerName`
(41 bytes); the single-file profile uses `InitFilename("SKATER")` (0x82BF7C60), `SKATER.P`. Type prefixes: "ALIAS", "REPLY",
"PHOTO" (stored in the object, set in the ctor 0x82520BC0), "CFOTO" (0x8251EFE0), "SPARK" (0x82520038). Older photo packages may be
named `CRPHO_SKATER` (`GetSaveTypeFromEntryName` 0x82520FE8 falls back to the substring "CRPHO" = photo).

Header fields the reader needs (all big-endian unless noted; the sample's values in brackets):

| Offset | Field | Sample |
| --- | --- | --- |
| 0x000 | magic `CON ` (console signed; `LIVE` / `PIRS` use the same layout) | `CON ` |
| 0x004 | certificate, 0x228 bytes (console id, signature; not needed to read) | |
| 0x32C | header SHA-1 (not needed) | |
| 0x340 | header size | 0x971A (metadata version 2) |
| 0x344 | content type | 1 (saved game) |
| 0x360 | title id | 0x454108E6 (Skate 3) |
| 0x379 | volume descriptor: size 0x24, reserved, `block_separation` (u8), file-table block count (u16 LE), file-table first block (u24 LE), top hash (20 B), allocated blocks (u32), unallocated (u32) | sep 0, 1 block, block 0, 1116 / 1 |
| 0x411 | display name, UTF-16BE x 0x80 | "skatepark" (profile: "skater") |
| 0x1691 | title name | "Skate 3" |
| 0x1712 | thumbnail sizes (u32, u32), thumbnails at 0x171A / 0x571A | 5360 / 5360 |

Block addressing (verified on both packages; blocks are 0x1000 bytes):
- `first = (header_size + 0xFFF) & 0xF000` = 0xA000. Level-0 hash tables (170 data blocks each) and a level-1 table are interleaved
  with the data. Each table takes 2 blocks (primary + secondary copy) when bit 0 of `block_separation` is clear (both samples), 1 block
  when it is set. With `sh = (block_separation & 1) ? 0 : 1`:
  `backing(n) = (((n + 170) / 170) << sh) + n; if (n >= 170) backing += ((n + 28900) / 28900) << sh; if (n >= 28900) backing += 1 << sh;`
  `offset(n) = first + backing(n) * 0x1000`. Data block 0 of `SPARK_SKATER` is at 0xC000.
- Level-0 hash entry for data block n: table at `first + (backing(170 * (n / 170)) - (1 << sh)) * 0x1000`, entry `(n % 170) * 24`:
  20-byte SHA-1, 1 status byte, 3-byte BE "next block" (0xFFFFFF = end). A non-consecutive file follows this chain
  (the sample's `DDATA` uses 8 chained blocks starting at block 3).
- File table: 0x40-byte entries from block `ft_start`: `char name[0x28]`, flags (bit 7 directory, bit 6 consecutive, low 6 bits = name
  length), allocated blocks u24 LE, used blocks u24 LE, first block u24 LE, path index u16 (0xFFFF = root), size u32, update time u32,
  access time u32. Times are FAT style (`date << 16 | time`): `0x533C96E5` = 2021-09-28 18:55:10.
- No signature is checked by the reader we need. A port that WRITES a CON would need the console key; recommended: never write STFS, read
  it only (import), and keep saves as plain files (see 6).

Files inside the packages (R):

| Package | Files (sample) |
| --- | --- |
| `SPARK_SKATER` | `INDEX` 480, `DDATA` 30752, `RMCDEL` 32, and per park `N.H` 15412 + `N.B` 262176 (N = 1..6, 8, 9, A..F, 10, 11: 16 parks, id 7 missing) |
| `ALIAS_SKATER` | `SKATER.P` 2621472 (0x1C wrapper + 0x280004), `RMCDEL` 32 |
| `REPLY_SKATER` / `PHOTO_SKATER` / `CFOTO_SKATER` | same scheme: `INDEX`, `DDATA`, `RMCDEL`, `N.H`, `N.B` (not in the samples; sizes in 3.1) |

Sizes on disk = payload size + 0x1C (MC02 wrapper): INDEX 452 + 28, DDATA 30724 + 28, `.H` 15384 + 28, park `.B` 262148 + 28.

### 1.2 The MC02 wrapper (R, Xbox only; `SaveMultiFileTask::SaveFile` 0x82EBE348 writes it, `LoadTask::VerifyDataIntegrity` 0x82EB45B0 checks)

| Offset | Field | INDEX example |
| --- | --- | --- |
| 0x00 | `'MC02'` (0x4D433032) | |
| 0x04 | total file size = payload + 0x1C | 0x1E0 |
| 0x08 | 0 | |
| 0x0C | payload size | 0x1C4 |
| 0x10 | 0 (= `Crc32(null, 0)`) | |
| 0x14 | `ea_memcard_crc(payload)` over the whole payload (first word is the seed word) | 0xF97BA4F2 |
| 0x18 | `ea_memcard_crc(wrapper[0 .. 0x18))` | 0x30667450 |

This is exactly the wrapper `memcard_save.cpp` already reads for `SKATER.P`; `decode_memcard_save` can strip it for these files.
`SaveFile` writes the 0x1C header and the payload with two `WriteFile` calls.

### 1.3 PS3 folders (R, samples)

`BLUS30464-<TYPE>_SKATER/` with `PARAM.SFO` (2900-2956 bytes), `ICON0.PNG` (51259 bytes, the same in every folder) and the payload files
with no wrapper: the PS3 `INDEX` is the Xbox payload (452 / 456 bytes). The PS3 build uses larger buffers (`.H` 30744, CFOTO `.B` 292188,
CFOTO DDATA records 320 bytes); the Xbox sizes below are the TU3 targets.

### 1.4 `RMCDEL` and `LDATA` (R; the coordinator's extra item)

Library: EA RealMC ("rmcsave" is the XContent root name passed to `XContentClose` / `XContentFlush`; the open is in `XenonUtil::OpenContainer`); strings at 0x8205FC54..0x8205FFE4:
`RMCDEL` 0x8205FC54 / FCF4 / FD10 / FD2C / FD34 / FEB0 / FECC / FEE8 / FFC4, `rmcsave` FC5C / FDC0 / FEF0, `INDEX` FCA0 / FD80 / FFD4,
`LDATA` FCA8 / FD88 / FFDC, `DDATA` FCB0 / FD90 / FFE4, `.H` `.B` `.P` FD64 / FD68 / FD6C and FE18 / FE1C, `ALIAS_SKATER` FD70.
The strings are referenced from only three functions (IDA xrefs; the compiler loads them with `lis/addi`, my plain scan missed them):
- `RealmcIface::SaveMultiFileTask::Execute` 0x82EBCE28 (refs 0x82EBCF40, CFE0, D284..D468),
- `RealmcIface::SaveMultiFileTask::VerifyFreeSpace` 0x82EBDDA0 (refs 0x82EBDDC8..DEE0),
- `RealmcIface::DeleteTask::Execute` 0x82EBB2D0 (refs 0x82EBBDA8, BE34, BE88, BF34),
- and `RealmcIface::EnumTask::Execute` 0x82EB6AB0 compares file names with `"RMCDEL"` (`strncmp`, 6) to hide the file.
The two addresses given in the brief (0x829D24A8 / 0x829D24D4) are not RMCDEL: they load the Blaze notification name table
(`unk_82061D47 + offset`, jump table 0x829D20F8). 0x82E5ED18 is the Apt (ActionScript) value-type name switch ("String", "Property",
"Register", ...), not a memcard operation name.

**RMCDEL = deleted-sets counter** (32 bytes; u32 BE at +0, bytes 4..31 zero; the sample files are all zero):
- Why (I): STFS keeps the blocks of a deleted file allocated inside the package, so RealMC counts how many `.H`/`.B` pairs were deleted and lets the
  next saves reuse that space.
- Written by `DeleteTask::Execute`: it enumerates the container, deletes each file whose name is in the request's list (`DeleteFileA`),
  counts deleted `.H` (v5) and `.B` (v6) files, then `RMCDEL.count += min(v5, v6)` (reads the old file with `OpenSubFile(..., flag 1)`,
  deletes it, writes a new 32-byte file with `OpenSubFile(..., 0x202)`). If the container becomes empty it deletes the whole package.
- Read and rewritten by `SaveMultiFileTask::Execute`: opens the existing package, reads RMCDEL (32 bytes, u32 at +0 -> `savedSize`),
  calls `VerifyFreeSpace`, which treats the first `savedSize` new `.H` and `.B` files as reusing deleted space
  (`mNumDeletedSetsUsed = min(#H, #B)`, `savedSize -= mNumDeletedSetsUsed`) and otherwise adds `size + 28` per file to the space estimate
  (x1.1, `XContentCalculateSize`). After writing the files it deletes RMCDEL and writes it again (`OpenSubFile(..., 0x603)`) with the reduced
  count. INDEX / DDATA / LDATA that already exist are deleted and rewritten (they cost no new space).
- A missing RMCDEL is not an error: the open fails, `savedSize` stays 0. The game's load path (`LoadMultiFileTask`, `XenonMemcardManager::Load`)
  never opens it; the listing hides it. A port that does not use STFS can ignore it and write nothing.
- The ALIAS_SKATER package carries one too (`VerifyFreeSpace` special-cases `strstr(entry, "ALIAS_SKATER")` with 3 files, and a single `.P`).

**LDATA** has no producer in Skate 3: `MemcardManager::CreateSaveReqsForFileType` 0x82BF62B8 maps buffer letters to file names
(`'D'` -> "DDATA", `'I'` -> "INDEX", `'L'` -> "LDATA", anything else -> "NEW.%c" placeholder names used only to size a request), but no
class lists `'L'` in its type string (Profile "P", Replay and Park "IDHB", Photo and CFOTO "IHB"; save overrides below). It appears in the
Xbox library only as a third "meta" name (deleted and rewritten, not space-counted) in `SaveMultiFileTask::Execute` / `VerifyFreeSpace`
(`strstr` over DDATA / INDEX / LDATA) and in `XenonMemcardManager::Load` 0x82BF8C18. It is absent from every sample. NF: any content.

---------------------------------------------------------------------------------------------------------------------------------

## 2. The shared model

### 2.1 Buffer letters, file names, sizes (R)

`IMemcardFile` (vtable 0x82321948) owns a vector of `DataBufferItem {char type; u32 size; char* aligned; char* raw}` created by
`CreateDataBuffers` 0x82BF78F0 / `CreateDataBuffer` 0x82BF79A0 (16-byte aligned, allocation "Memcard SaveBuffer"). Letters:
`I` INDEX, `D` DDATA, `H` header (`N.H`), `B` body (`N.B`), `P` the profile file. File names: `INDEX`, `DDATA`, `"%s.H"`, `"%s.B"` with
the item id as `%X` (`GenerateSaveData` etc. format `mpFilename + 6`, i.e. the text after "REPLY_"). A type's default letters
(`GetDataBufferTypes`) are overridden per request by `SetDataBufferTypeOverrides` 0x82BF8190 (`SaveCommands` 0x825244D0 / `LoadCommands`
0x82524A70); defaults: Replay "IDHB", Park "IDHB", Photo "IHB", CFOTO "IHB".

Payload sizes per type (`GetDataBufferSize`, Xbox; Replay 0x8251DA08, Photo 0x8251EBA8, CFOTO 0x8251FC08, Park 0x82520B08):

| Type | `B` | `H` | `D` | `I` |
| --- | --- | --- | --- | --- |
| REPLY | 0xF00004 (15728644) | 15384 | 30724 | 452 |
| PHOTO | 153608 | 15384 | 30724 | 452 |
| CFOTO | 260124 | 15384 | 30724 | 456 (4 + magic 4 + 448) |
| SPARK | 0x40004 (262148) | 15384 | 30724 | 452 |
| profile | `P` 0x280004 | | | |

(Every size includes the leading 4-byte CRC word. Add 28 for the Xbox file size.) PS3 samples: REPLY `.B` 15728644, `.H` 30744, INDEX 452;
CFOTO `.B` 292188, `.H` 30744, INDEX 456, DDATA 30724.

### 2.2 The CRC rules (R)

`IMemcardFile::GetBufferCRC` 0x82BF8418 = `Sk8::GetCRC(buf + 4, size - 4)`; `IsCrcPass(type, extra)` 0x82BF8330 passes when the stored word equals
`CRC` or `CRC + extra`, else it sets `MemcardManager::mLoadDataCrcFailed` (-> `ID_MEMCARD_*_LOAD_FAILED`). `Sk8::GetCRC` 0x8296E898
(table 0x82164B50): CRC-32 poly 0x04C11DB7 MSB first, seeded with the complement of the span's first big-endian word, run over the rest,
complemented, 0 stored as 0xFFFFFFFF. That is `ea_memcard_crc` of `assets/src/memcard_save.cpp` (checked on every sample file). So for any
payload `p`: `be32(p[0]) == ea_memcard_crc(p[4:])`. Only the replay body adds a constant: `be32(p[0]) == ea_memcard_crc(p[4:]) + 5000`
(0x8251B290 `*mpBuffer = GetBufferCRC(66) + 5000`; the loader tries both).

### 2.3 Item ids, the INDEX file and the limits (R)

`SaveLoadManager` (singleton 0x830670A0, ctor in 0x824FBAB8) keeps one `eastl::list<u32>` of ids per type at +352 (PHOTO, type 1),
+368 (CFOTO, 2), +384 (REPLY, 3), +400 (SPARK, 4) (`GetSavedNameList` 0x82525890) and a 0x1C0-byte scratch index buffer at +416.
`eBeMemcardSave`: 1 PHOTO, 2 CFOTO, 3 REPLAY, 4 PARK (request codes: `SaveCommands` cases 1..4 save, 5..8 delete-from-index, 9..11 rewrite
DDATA; `LoadCommands` kinds 0/3/6/9 = INDEX, +1 = `.H`, +2 = `.B` for PHOTO / CFOTO / REPLY / PARK).

- `INDEX` payload = `[CRC][u32 id x 112]` (448 bytes): `SetIndexBuffer` 0x82525660 sorts the list ascending and copies up to 112 ids, zero
  padded; `UpdateIndexArrayFromBuffer` 0x825256F8 reads the non-zero ids back (stops at the first 0). CFOTO inserts `0xABCD0002`
  (`mpBuffer[1] = -1412628478`) between the CRC and the ids (`[CRC][ABCD0002][ids...]`, 456 bytes) and 0x8251F5B8 rejects a file whose
  magic differs. Examples: Xbox SPARK payload ids `1 2 3 4 5 6 8 9 A B C D E F 10 11`; PS3 REPLY ids `1 2`; PS3 CFOTO `[ABCD0002][2C]`.
- New id: `AssignNextSaveIndexName` 0x82523FD0 = `list.back() + 1` (1 for an empty list); it returns 0 when the list already holds the limit:
  **60 for REPLAY, 100 for PHOTO / CFOTO / PARK** (`v4 == 3 ? 60 : 100`). `RequestSave` 0x825232B0 then shows
  `ID_MEMCARD_MAX_SLOTS_REACHED_{PHOTO, CAREER_PHOTO, REPLAY, SKATEPARK}` ("100 - count" / "60 - count"). Ids are never compacted: the
  Xbox sample has a hole at 7 and the next save would be 0x12.
- Delete (`DeleteCommands` 0x82525250): removes the id from the list, rewrites INDEX ("I") for photo / replay, "ID" for parks, then
  `DeleteTask` removes `N.H`, `N.B` and bumps RMCDEL (1.4).

### 2.4 The header file `N.H` (R)

Payload (Xbox 15384 bytes, PS3 30744): `+0 CRC`, `+4 0`, `+8 u32 16`, `+12 u32 2` (written by the body builders: `*((u32*)H + 2) = 16; *((u32*)H + 3) = 2;`
0x8251B290 / 0x82520058 / 0x8251F000), `+16 0`, `+20` JPEG thumbnail, then zero padding, and the JPEG byte length as the **last u32**
(Xbox `+15380`, PS3 `+30740`; code `mpBuffer[3845] = size; MemCopy(mpBuffer + 5, jpeg, size)` in PopulateHeaderGameData 0x8251BEE0 /
0x8251E108 / 0x8251F298 / 0x825202D8). Thumbnails are baseline JPEG 160 x 90 (PS3 CFOTO photo 160 x 89), <= 15360 bytes: the encoder
retries at quality 75, 65, 55 ... until the size fits (`SetThumbData` 0x82710FF0, `SetScreenShotAndThumbData` 0x827117A8). Examples: park 1
thumb 5119 bytes (`size @15380 = 5119`), park 2: 3918, park 11: 867; PS3 replay 1: 5294 at `@30740`.
Load: `CreateThumbnailOnLoadHelper` (0x8251C2A0 / 0x8251E4C8) decodes it with `JPEG::ReadJPEG` after `IsCrcPass('H')`.

### 2.5 DDATA = array of fixed-size metadata records (R, Xbox sizes; samples for Park and Replay)

DDATA payload = `[CRC]` + a raw copy of the manager's metadata array (`MemCopy(buffer+1, array, size-4)`), so slots after the live count hold
whatever the heap held (the PS3 samples show stack and heap pointers and UTF-16 text there). Only the first `count` records (= number of
ids in the INDEX list: `SaveLoadManager +360 / +376 / +392 / +408`) are meaningful. Record size and builders:

| Type | record | in-memory type | populate (save) | load |
| --- | --- | --- | --- | --- |
| REPLY | 24 | `sMemcardReplayData` | 0x8251D748 (`GetReplayDataWithChanges` 0x82526B98) | 0x8251D628 (named `LoadPhotoInfo` in the DB, see naming caveat) |
| PHOTO | 32 | `sMemcardPhotoData` | 0x8251E8E0 (`GetPhotoDataWithChanges` 0x82527080) | 0x8251E7B0 (named `LoadReplayInfo` in the DB) |
| CFOTO | 288 (Xbox), 320 (PS3 sample) | "career photo data" | 0x8251FA48 (`0x82527708`) | 0x8251F950 |
| SPARK | 224 (0xE0) | park info | 0x825208D0 (`0x82527C28`, `0x82527AA8`) | 0x825207D0 |

"WithChanges" arrays merge the loaded list with pending adds / deletes (`Commit*Changes` 0x82526D80 / 0x82527288 after `OnSaveDone`,
`Abandon*Changes` on failure).

---------------------------------------------------------------------------------------------------------------------------------

## 3. Per type

### 3.1 REPLY (replays / "save video"), R unless marked

Writers / readers (class vtable 0x822FDEC0): `SaveData` 0x8251AF50 (iterates the letters: `B` -> `GenerateSaveData` 0x8251BB70 which calls
`SerializeReplayDataToDataBuffer` 0x8251B290 first, `D` -> `PopulateReplayInfo`, `I` -> `PopulateIndexData` 0x8251C058
(`SetIndexBuffer(3)`)), `PopulateHeaderGameData` 0x8251BEE0, `OnSaveDone` 0x8251B018 (`CommitReplayChanges`), `LoadData` 0x8251B090,
body loader 0x8251C3C8, index loader 0x8251C1F0, thumbnail 0x8251C2A0. Request: replay editor "save video" (sub_82616000 ->
`RequestSave(3)`, 0x826160C8). Default letters "IDHB".

**INDEX** `[CRC][ids x 112]`; **H** as 2.4 (thumbnail = a screenshot of the replay).

**DDATA record, 24 bytes** (`PopulateReplayInfo`): `u32 fileId` (the hex id), `u32 lengthSeconds` (`CalculateFootageLengthInSeconds`), `u64 locationKey`
(`FELocationManager::GetLocationKey(position)` 0x825E0CE0; `0xFFFFFFFFFFFFFFFF` when the position is in no district), `u32` (not initialised
by the writer), `u32` extra (profile back-end field +180). PS3 sample payload `+4`: `{id 1, 25 s, key FC94BB6AD3378A9C, 0, 0x0065006E}`,
`{id 2, 38 s, key FFFFFFFFFFFFFFFF, 0, 0}`, then heap bytes. The browser's row text and thumbnail come from this plus `.H`. (field names I)

**BODY `.B`** (payload 0xF00004). `SerializeReplayDataToDataBuffer` zero-fills the buffer then streams, with `Sk8::ByteStream` (packed, big-endian,
**no alignment**), starting at payload `+4`:

| Field | Type | PS3 sample `2.B` |
| --- | --- | --- |
| park flag (`sub_82511168(world+32)`: current world is a skate.Park) | u8 | 0 |
| if flag: u32 n + n bytes = a complete park data block (`sub_825132D8` "temp park"; same layout as 3.4 block 1) | | (absent) |
| replay position (`ReplayEditorBackEnd +464`) | f32 x 3 | 354.15, 69.70, -707.80 |
| `sGameInfo.worldFile[4..12)` | u64 | 0xFFFFFFFFFFFFFFFF |
| world id + offset | u64 | 0x268F13BC13B4029C |
| trim start, trim end (ICE author head frames) | f32, f32 | 0.0, 1.0 |
| dynamic-hull restore buffer (`cChallengeDynamicHullManager::GenerateDynamicHullRestoreBuffer`) | u32 n + n | 3096 bytes, mostly 0xFF |
| `GetMaxPhotos != 0` | u32 | 1 |
| photo-marker counts (read by sub_8251CF88) | u32, u32 | 0, 0 |
| skater / character recipes (`CharacterAssetManager`, `Character::RecipeFactory::LoadSerializedRecipes` on load) | u32 n + n | 3724 bytes (`1.B`: 9460) |
| version string ("RPLY2" with Skate Create DLC `CCF0007` unlocked, else "RPLY1") | `ByteStream::WriteString`: u32 len (5) + 5 chars | `RPLY2` at payload 6885 |
| ICE edit tracks (`TheICELITEManager.mICELITEController->mICEAuthor->mTake.Channels[...]`) | see below | one default key each |
| DataMan frame stream | `Serializer::Serialize` chunks until it returns 0 | starts at 7021 (`1.B`: 12757) |

World id: `worldFile id + 1000000` when the string is "RPLY2", `+ 99999` for "RPLY1" (writer `SerializeReplayDataToDataBuffer` 0x8251B290; reader 0x8251C3C8 subtracts it and sets a
"legacy" flag for RPLY1). The sample `1.B` has 0xFC94BB6AD346CCDC, the DDATA location key of replay 1 is 0xFC94BB6AD3378A9C: difference
0xF4240 = 1,000,000. A RPLY2 replay on a profile without `CCF0007` fails with `ID_DLC_REQUIRED` ("In order to view or edit replays created
with the Skate Create DLC, the Title Update and Skate Create DLC are required.", 0x82244780).
ICE tracks, in order, each `u32 count` then `count` keys: channel 0 (`sub_8251BC98`: `u8, u32, f32 x 3, f32 x 3, f32, u32` = 37 bytes),
channels 5, 4, 18, 19, 21 (`u8, u32, u32` = 9 bytes) and channel 22 (`sub_8251BDE8`: `u8, u32, f32 x 4` = 21 bytes). In both samples every
track holds one default key (count 1). Meaning: I (camera edit, speed, shake, effects of the replay editor).
Stream start rule: `v46 = payload + mPos + 4` after the last track. DataMan stream (R framing): `Serializer_Implementation` is created with
`(DataMan* of the local player, startFrame, endFrame)`, phase `SerializationPhase_VersionNumber`, `startFrame = recorded-buffer first frame
(+30 in online free skate)`, `endFrame = last`; `Serialize(out, size)` is called in a loop (1 ms sleeps) and returns the byte count of each
chunk, 0 at the end. The first words are `00000001` (version) then table sizes; the used extent in the samples is 3.95 MB and 8.27 MB of 15 MB.
NF: the per-property tracker records inside the stream (that is the DataMan tracker format; the host recorder in `pause_menu_host.hpp` records
the presentation instead, see 5).

### 3.2 PHOTO (replay-editor photos), R unless marked

Class vtable 0x822FDF48, prefix "PHOTO". `SaveData` 0x8251DAC0, `OnSaveDone` 0x8251DBC0, `LoadData` 0x8251DC90, `GenerateSaveData` 0x8251DED0,
`PopulateHeaderGameData` 0x8251E108, `PopulateIndexData` 0x8251E280 (`SetIndexBuffer(1)`), `PopulatePhotoInfo` 0x8251E8E0, thumbnail 0x8251E4C8,
full image 0x8251E600. Request: replay editor "Take Photo" (`FrontEndState_Replay2::TakePhoto` 0x826147C8, popup `ID_REPLAY_EDITOR_POPUP_PHOTOSAVE`, yes ->
callback 0x82614940 stamps `logo_watermark` and calls `RequestSave(1)`). Save letters override "IDHB" (`SaveCommands` case 1).

- **Body** (payload 153608): `[CRC][u32 jpegBytes][JPEG]`, JPEG <= 153600, baseline, quality 75 and down by 10 until `size < 0x25800`
  (`SetScreenShotAndThumbData`). Load decodes it with `ReadJPEG`.
- **INDEX**, **H**: as 2.3 / 2.4 (no magic in INDEX).
- **DDATA** 32-byte record `sMemcardPhotoData` (`{file id, location key, ...-1}`; `sub_82526FA0(MediaData, id, locationKey, a4)`): layout NF in detail.

### 3.3 CFOTO (career photos / the PS3 photo sample), R

Class vtable 0x822FDFD0, prefix "CFOTO". `SaveData` 0x8251ECA8, `OnSaveDone` 0x8251EDA8, `LoadData` 0x8251EE28, `GenerateSaveData` 0x8251F000,
`PopulateHeaderGameData` 0x8251F298, index populate 0x8251F410 (`SetIndexBuffer(2)`, writes `ABCD0002`), index load 0x8251F5B8, body load 0x8251F688
(allocs "FullCompressedPhoto" 153600 and "FullDxtPhoto" 106496), DDATA load 0x8251F950 (288-byte records), populate 0x8251FA48. No `RequestSave(2)`
call exists in TU3 (the four `RequestSave` sites use types 1, 3, 4, 4): the photo picker queues the save itself (0x82618290) when the player goes on from a
photo challenge's picture, file id = the challenge's photo number (`challenge_global_data` A4473FA9B19FAEC9, 1 to 47; 0: none). Reading goes through
`MemcardAssetManager::RequestCareerPhotoByName` / `...ThumbByName` 0x82526250 / 0x825266B0 (`FEMemcardTextureData::Load` 0x825E3B78) and, for the billboards of
the city, 0x827CA698 (CAREER_STORY.md 75). The PS3 sample is a photo of exactly this class (I: the PS3 build routes its photo saves here).
The port writes the five billboard photos (`build_career_photo_body`, `ContentFolder`).

**Body** `[CRC][u32 jpegBytes][JPEG][u32 dxtBytes][16-byte texture header][DXT data]`, payload up to 4+4+153600+4+16+106496 = 260124 (Xbox) / 292188
(PS3 sample). PS3 `2C.B`: CRC 0x8D598C22, jpegBytes 34446 (JPEG 1152 x 640), dxtBytes 87360, header `00000200 00000100 55720086 00000006`
(width 512, height 256, format word, 6 mips) and 87360 = 65536 + 16384 + 4096 + 1024 + 256 + 64 = DXT1 512 x 256 with a full mip chain down
to 8 x 4 (the poster texture the game draws). Xbox: format word 0x1A200152 = DXT1, tiled, bytes swapped in pairs, small levels packed (`pack_saved_dxt1`; I for
this body, checked on the team photos of real saves, which have the same word; 512 x 256 gives exactly the 106496 bytes above).
**INDEX** `[CRC][ABCD0002][ids x 112]` (456). **H** as 2.4 (PS3 thumb 160 x 89, 2107 bytes).
**DDATA** PS3 record 0 (320-byte stride; Xbox is 288): `+0 u32 id = 0x2C`, `+0x10 u32 1`, `+0x14 title "The fag"` (NUL terminated), rest heap bytes.
The title buffer length and the other fields are NF (the Xbox keyboard title flow was not traced).

### 3.4 SPARK (skate.Parks), R (Xbox sample)

Class vtable 0x822FE058, prefix "SPARK". `SaveData` 0x8251FD08, `OnSaveDone` 0x8251FDD0, `LoadData` 0x8251FE48, body builder 0x82520058, body file entry
0x825201B0, header 0x825202D8, index populate 0x82520450 (`SetIndexBuffer(4)`), index load 0x825205E8, body load 0x82520698, DDATA load 0x825207D0,
DDATA populate 0x825208D0, types "IDHB" (0x82520AF8), `GetDataBufferSize` 0x82520B08.

**BODY** payload (262148 bytes, zero padded):

| Offset | Field | Park 1 |
| --- | --- | --- |
| 0 | CRC word | 0xD01580DB |
| 4 | magic `0xABCD0001` (`byte_82244C40`) | |
| 8 | u32 n1 = size of the park data block | 20759 |
| 12 | park data block (below), n1 bytes | |
| 12 + n1 | u32 n2 | 81412 |
| 16 + n1 | JPEG screenshot, n2 bytes (1152 x 640 baseline in all 16 samples, 12147..98115 bytes; the encoder loop and limit for parks were not traced, I: as for photos) | |

Constraint: `12 + n1 + n2 <= 0x40000` after the CRC word (the `ByteStream` size is `n1 + n2 + 12`; overflow sets the stream error; park 1 uses 102183). A body without the magic is a legacy
park: the whole payload is the park data block and there is no screenshot (loader 0x82520698).

**Park data block** (writer `sub_825129D0`, reader `sub_82514318` / `sub_82514DC8`; verified: the parse below consumes exactly n1 in all 16 samples):

| Field | Type | Park 1 / note |
| --- | --- | --- |
| version | u32 | 0x0000000C |
| sizeA, sizeB, sizeC, sizeD | u32 x 4 | 19528, 8, 284, 4 (allocated sizes: 64 n + 8, 48 n + 8, 8 n + 4, 8 n + 4) |
| template id | u64 | 0x0E2442C8A8142C17 (equals the DDATA record `+0x30`; 0xFFFFFFFFFFFFFFFF in a new / unnamed park) |
| block A "Skate.Park Terrain Save Data" | `u32 2 (dword_82FFED20)`, `u32 count`, `count x 48` bytes, rest of sizeA unused (heap garbage) | count 305 |
| block B "Object buffer" (dynamic DMO objects) | `u32 1 (dword_82FDFE84)`, `u32 count`, `count x 40` bytes | count 0 (park 10: 47) |
| block C "Skate.Park Model List" | `u32 count`, `count x u64` asset ids used by A | 35 |
| block D | same, ids used by B | 0 (park 10: 1) |
| spawn / camera matrix (`Simulation workspace [24..27]`) | 16 x f32 | rows `(0, -0.0017, 1, 0)`, `(0.0003, 1, 0.0017, 0)`, `(-1, 0.0003, 0, 0)`, `(245.82, 42.27, -91.74, 0)` (I: where the editor / skater starts) |
| unlock set | `u32 n`, `n x u32` | 5: FNV-1/32 of tags `skatepark_unlock_stadium` (798063952), `..._startpark` (2995706057), `..._plaza` (3283653351), `..._industrial` (4263188694) + one unknown (346365000) (R for the 4, I for meaning: unlock groups of the pieces used) |
| u32 | | 1704549671 (values seen: 0, 231145329, 1704549671, 3354348531: NF) |
| DLC codes | `u32 n`, `n x {u32 len, chars}` | 1: "CCF0007" (the Skate Create DLC; present => DDATA flag +0x39 = 1) |
| u32 | | 0 / 1 / 2 / 6 (NF) |
| 256 bytes | `u8[256]` | park 1: bytes 1..16+ are 0x0B (the rest 0); other samples all zero (NF: per-category value) |
| u64 | | 0xFFFFFFFFFFFFFFFF |
| u32 | | 2 (values 2, 4, 5, 6) |
| sizeE, block E "Teleporter buffer" | `u32 524`, 524 bytes | `u32 4` then 4 x 130-byte records (`sub_8286D338` per teleporter); mostly zero, 4..380 non-zero bytes (record fields NF) |

Block A terrain record, 48 bytes (writer `sub_82867F48` via `sub_828676F0`): `f32 x,y,z` (translation), `f32 x,y,z,w` (unit quaternion from the piece's
rotation), `u64 modelAssetId`, `f32 r,g,b` (paint tint). Park 1 record 0: position (163.527, 7.514, -70.364), quaternion (-0.0001, -0.7070, 0.0001, 0.7072)
(yaw -90 degrees), model `0x2C701703000303B5` (= `ab_ledge_med_Downtown`), tint (1.0, 0.875, 0.0). Tints seen: (1,1,1) 1935x, (1,0.875,0) 899x,
(0.698,0.094,0.106) 493x, (0.192,0.204,0.227) 427x, (0.106,0.216,0.525) 307x. A piece with the "invalid asset" flag is written as
`assman::kInvalidAssetID`. Model ids: 3979 of 3984 terrain records in the 16 parks have high word `0x2C701703`; the repo's park catalogue ids
(`private/menu/park_catalog.txt`, `private/parks/objects/<id>.skate`) have `0x2C701707`: **saved id = arena id with bit 0x4_0000_0000 cleared**
(all 35 distinct ids of park 1 map by their low 32 bits; the exception `0x2C701703004200E7` is not in the catalogue). Plain DMO ids
`0x0001DC35_03E38707` (74 + 53 + 35 + 25 + 23 records in the 16 parks) are the same as the repo's `0x000177f703e38707` style and need no mask.
Block B record, 40 bytes (writer `sub_82884F18`): `f32 x,y,z`, `f32 x,y,z,w` quaternion, `u64 assetId`, `u32 1` (enabled); park 10: 47 objects, all
`0x2C7017030003040E` (`bc_DMO_Ind_container2`), e.g. (160.73, 0, -51.88), quaternion (0, 0.247, 0, 0.969).

Corrections (2026-11-03, `research/PARK_TEMPLATES.md`, R): the piece id -> model is the park recipe's `<mod id>` -> LOD 0 `arenaid`; the
bit-0x4_0000_0000 rule above holds for the base 0x2C701703 pieces only (e.g. 0x0001DC3403E38703 -> 0x00021C6A03E38707, DLC
0x2C701703004208BB -> 0x2C701707004208CF). Block E holds 4 teleporters of 98 bytes (2 x (4 rows of 12 bytes, u8 flag); `Read` 828E1AF0),
not 130; the 524-byte buffer has 128 unused trailing bytes. The world `.park` templates use this same block in versions 2..12.

**DDATA record, 224 bytes** (R offsets; fields verified on the 16 records; semantics of the ids I):

| Offset | Type | Meaning | Examples |
| --- | --- | --- | --- |
| 0x00 | u64 | online park id; 0xFFFFFFFFFFFFFFFF = never uploaded (reset value `-1`) | -1; 0x30E420 |
| 0x08 | u64 | creator / owner user id (set by `sub_82742E30` when the field is 0; reset 0) | 0x97D7C3; 0x467E59C |
| 0x10 | u64 | online id of the park this was copied from (reset -1) | -1; 0x306977 |
| 0x18 | u64 | last editor user id (reset 0) | 0x97D7C3 |
| 0x20 | u64 | **FNV-1/64 of the park data block** (offset basis 0xCBF29CE484222325, prime 0x100000001B3, multiply then xor; `sub_82514D58`) | park 1: 0x38A6D98FB5E98653 |
| 0x28 | u32 | file id (= INDEX id, hex name of the files); reset -1 | 1 ... 0x11 |
| 0x2C | u32 | 0 | |
| 0x30 | u64 | template id (copy of the block's u64; reset -1) | 0x0E2442C8A8142C17; 0x830E6DE0597149E5; 0x8ADF3C3CCEF80924 |
| 0x38 | u8 | downloaded from the community (0 = local; Save Park forces 0) | 0 / 1 |
| 0x39 | u8 | needs DLC: the block's DLC-code list is non-empty (`(end - begin) >> 4 != 0`) | parks 1, 5, 6 = 1 (they list "CCF0007") |
| 0x3A | char[16] | park name, NUL terminated (long downloaded names run on into the next field) | "ballsi", "ashby skate park", "BLACKSKY GLITCH" |
| 0x4A | char[16] | author gamertag (downloaded parks) | "IDrinkOnGta", "IIl 7up lII" |
| 0x5A | char[...] | tags text: `#` then a comma list | "#Funny, Other", "#Hard, Other", "#Realistic, Street Park" |
| 0xDA | u8 | cleared on save (flag, NF) | 0 |
| rest | | zero | |

Default for a new record (`sub_825125A0`): `+0 = -1, +8 = 0, +16 = -1, +24 = 0, +32 = 0, +40 = -1, +48 = -1`, flags 0, strings empty. Save Park copies
the name into `+0x3A` (16 bytes max, `sub_82511FC0`); an empty name becomes `"Skate Park %u"` (`sub_82527AA8`, id = file id); names are unique among
local parks: `sub_82512500` scans the records with `+0x38 == 0` for a case-sensitive equal name and a hit opens `ID_SKATEPARK_ALREADY_EXISTS`
(overwrite? yes -> `OverwriteConfirmation` 0x825237B8, same id). The browser fields (`CommonBrowser` GetMediaThumbData in `PAUSE_SUBMENUS.md`):
[18] park name = `+0x3A`, [19] author = `+0x4A`, [10] tags = `+0x5A`, [16] online flag = `+0x38`, [20] DLC = `+0x39`, [13] date = the STFS update time
of `N.B`, [2] thumbnail = `N.H` JPEG. Rating / downloads / owner strings come from the online service (NF offline).

---------------------------------------------------------------------------------------------------------------------------------

## 4. When the game writes / reads (TU3 call flow, R)

Storage start-up (profile load): `XenonMemcardManager::FindAllEntries` 0x82BF9668 -> `MemcardManager::FoundEntry` 0x82BF6AF8 (type from the entry
name, `GetSaveTypeFromEntryName`) -> `StateMemcardFindEntryFlow::MemcardCallback` 0x827149C0 -> `SaveLoadManager::RequestLoadIndexFiles` 0x82522DD0
(for every container whose name has "SKATER" at +6 and starts with PHOTO / CFOTO / REPLY / SPARK it queues a load request) ->
`StateMemcardLoadAllIndexFilesFlow` 0x827150A0 / `LoadNextEntry` 0x82715478 loads **"ID"** (INDEX + DDATA) of each package ->
`CreateIndexOnLoadHelper` fills the id lists, `LoadPhotoInfo` / `LoadReplayInfo` / 0x8251F950 / 0x825207D0 fill the metadata vectors. Browsers (My Photos /
My Replays / My Parks, `CommonBrowser` state 59) then request `.H` thumbnails (`MemcardAssetManager::Request*ThumbByIndex` 0x825260D0, 0x825263D0)
and, on A, the `.B`.

Writes (all through `SaveLoadManager::RequestSave(type, callback)` 0x825232B0 -> `TrySaveLoad` -> `SaveCommands` 0x825244D0 -> flow message ->
`IMemcardFile::SaveData` -> `MemcardManager::Save` 0x82BF8910 -> `RealmcIface::SaveMultiFileTask::Execute` 0x82EBCE28):

| Feature | Trigger | Request |
| --- | --- | --- |
| Photo | replay editor Take Photo, `StateMemcardPhotoSaveFlow` 0x82711188 / 0x827112F0 grabs the screenshot, makes the 2 JPEGs, `StartSaving` 0x82711FC0 | `RequestSave(1)` (0x82614A04) |
| Save video | replay editor save, `StateMemcardReplaySaveFlow` 0x827109E0 / 0x82710D10, `SetThumbData` 0x82710FF0 | `RequestSave(3)` (0x826160C8) |
| Save Park | crossbar row 18 -> flow 0x8270A278 (keyboard `ID_SKATEPARK_NAME_PARK`, state 46) -> 0x8270A398 -> 0x82511FC0: `sub_825121E8` captures the sim into the park data, `sub_825132D8` serialises it ("temp park"), FNV hash `sub_82514D58`, record copy | `RequestSave(4)` (0x825121D8) |
| Community park saved locally | state 0x82629000 | `RequestSave(4)` (0x826295C8) |
| Delete | skate.Reel / My Parks delete (0x82626C18, 0x826281D0, 0x8262ABA0) | `RequestDelete` 0x825239F0 |

`SaveMultiFileTask::Execute` (the Xbox container write, R): select the device (`SelectDevice` 0x82EBF2F0), open the package (`XenonUtil::OpenContainer`, root "rmcsave"), read
RMCDEL, `VerifyFreeSpace` (loops while the user is asked to free space), then for every file: `CheckFileExists`; if it exists and is INDEX / DDATA /
LDATA delete it; `OpenSubFile(0x603)` (create), `SaveFile` (MC02 header + payload), close; rewrite RMCDEL; `CloseContainer` (flush, STFS
re-hash / re-sign is done by the OS). Save overrides: new photo / CFOTO / park / replay "IDHB"; delete re-writes "I" (photo, replay) or "ID" (park); "rewrite DDATA only" "D".

Loads of one item: `LoadCommands` kinds (+0 "I", +1 "H", +2 "B" per type) -> `LoadMultiFileTask::Execute` 0x82EBE4C0 -> `IsCrcPass` -> the type's
body loader: replay 0x8251C3C8 (restores the park, position, world, hull state, character recipes, ICE tracks, then
`Deserializer_Implementation::Deserialize` into the local player's DataMan), park 0x82520698 (stores the pointers: `BE+548/552` = park block,
`BE+556/560` = screenshot), photo / CFOTO 0x8251E600 / 0x8251F688 (decode to textures). Park apply: `sub_82514318(BE, block, len, flag)` re-hashes the block
(`+0x20` of the loaded record), restores the unlock set / matrices and calls the world builder (`sub_82515708` for state 3 or `sub_82514258`); the
FE then travels to the template world (message 118, `ParkSetup` path in `PAUSE_SUBMENUS.md`), the terrain / objects are instantiated through the
Simulation's park terrain and DMO managers (`sub_828676F0` / `sub_82884F18` are the inverse writers).

Errors: `OnFailed` / `NotifyFailed` 0x825241F0 -> `ID_MEMCARD_{REPLAY,PHOTO,CAREERPHOTO,SKATEPARK}_LOAD_FAILED`; low storage
`ID_MEMCARD_LOWSTORAGE_FUTURESAVES`; `ID_SAVE_FAILED_OPTIONS_DESC`.

---------------------------------------------------------------------------------------------------------------------------------

## 5. How the port handles them today (R)

- Parks: `viewer/examples/pause_menu_host.hpp` Save Park (`TextEntryPopup`, ~line 660): writes `private/parks/<map stem>.name` and an empty `.layout` if
  none; `ParkEditModel` (`assets/include/skate3/assets/pause_submenus.hpp:359`) places / deletes objects in `private/parks/<map>.layout` ("asset x y z yaw");
  `CommonBrowserScreen::Park {lot, title, world_stream, date, name}` (My Parks) lists those files; `DebugViewerOptions::map_objects` +
  `assets::merge_skate_object` (`skate_map.hpp:171`) merge them into the map. One park per world, no thumbnails, yaw only, no author / tags / ids.
- Photos / replays: none saved (the browser shows "There is no content."); the host recorder keeps 5400 presentation frames in memory for the editor.

---------------------------------------------------------------------------------------------------------------------------------

## 6. Proposed C++ interfaces

Keep the representation the game uses: the **payload buffers** (CRC word + data). Store them as individual files in a folder that mirrors the
container (`<profile dir>/SPARK_SKATER/INDEX`, `DDATA`, `1.H`, `1.B`, ... either with or without the MC02 wrapper; reading accepts both, writing
uses the wrapper so that a folder can be repacked into an STFS package). STFS is read-only (import of user CON files); never write CON.

```cpp
// assets/include/skate3/assets/content_save.hpp  (proposed)
namespace skate3::assets {

enum class ContentKind : std::uint8_t { photo = 1, career_photo = 2, replay = 3, park = 4 };   // eBeMemcardSave
constexpr std::string_view container_name(ContentKind);      // "PHOTO_SKATER" "CFOTO_SKATER" "REPLY_SKATER" "SPARK_SKATER"
constexpr std::size_t max_items(ContentKind k) { return k == ContentKind::replay ? 60 : 100; }
constexpr std::size_t kIndexIds = 112;

// L0/L1: wrapper and CRC word (memcard_save.hpp's ea_memcard_crc)
std::vector<std::uint8_t> mc02_wrap(std::span<const std::uint8_t> payload);
std::optional<std::span<const std::uint8_t>> mc02_unwrap(std::span<const std::uint8_t> file, bool check = true);
bool payload_crc_ok(std::span<const std::uint8_t> payload, std::uint32_t extra = 0);   // be32(p[0]) == crc(p[4:]) [+ extra]
void payload_seal(std::span<std::uint8_t> payload, std::uint32_t extra = 0);

// L2: STFS import (read only, no signature or hash check)
struct StfsEntry { std::string name; std::vector<std::uint8_t> bytes; std::uint32_t fat_time; };
std::vector<StfsEntry> read_stfs_package(const std::filesystem::path&);   // "CON " / "LIVE" / "PIRS"; algorithm in 1.1

// L3: a whole container
struct ContentRecord { std::uint32_t id; std::vector<std::uint8_t> ddata_record, header_payload, body_payload; };
struct ContentContainer {
    ContentKind kind; std::vector<std::uint32_t> ids;          // INDEX, ascending
    std::vector<ContentRecord> items;                          // DDATA records (kind-specific size) + .H + .B
    std::uint32_t rmcdel_count = 0;                            // import only
};
ContentContainer load_container(ContentKind, const std::filesystem::path& folder_or_stfs);
void save_container(const ContentContainer&, const std::filesystem::path& folder);   // rebuilds INDEX / DDATA, MC02 wrapper, CRCs
std::uint32_t next_id(const ContentContainer&);              // back() + 1; 0 when full (max_items)

// Thumbnails (H): 160 x 90 JPEG, <= 15360 B, size word at +15380 (Xbox) / +30740 (PS3 import)
std::vector<std::uint8_t> header_thumbnail(std::span<const std::uint8_t> h_payload);
std::vector<std::uint8_t> make_header(std::span<const std::uint8_t> jpeg);

// ---- park ----
struct SavedParkInfo {                                   // DDATA record, 224 bytes
    std::uint64_t online_id = ~0ull, owner_id = 0, source_online_id = ~0ull, editor_id = 0, body_hash = 0, template_id = ~0ull;
    std::uint32_t file_id = ~0u; bool downloaded = false, needs_dlc = false;
    std::string name /*<=16*/, author /*<=16*/, tags;    // "#Funny, Other"
};
struct ParkPiece  { std::array<float,3> pos; std::array<float,4> quat; std::uint64_t asset; std::array<float,3> tint; }; // 48 B, block A
struct ParkObject { std::array<float,3> pos; std::array<float,4> quat; std::uint64_t asset; std::uint32_t enabled = 1; }; // 40 B, block B
struct SavedPark {
    SavedParkInfo info;
    std::uint64_t template_id = ~0ull;                   // block u64
    std::vector<ParkPiece> terrain;  std::vector<ParkObject> objects;
    std::vector<std::uint64_t> terrain_models, object_models;      // blocks C, D
    std::array<float,16> start_matrix{};
    std::vector<std::uint32_t> unlock_hashes;  std::vector<std::string> dlc_codes;      // FNV-1/32 of skatepark_unlock_*; "CCF0007"
    // opaque words of the park data block, kept verbatim (NF semantics): u32 f140, u32 f160, u8 category_table[256], u64 q424, u32 f432
    std::uint32_t f140 = 0, f160 = 0, f432 = 2;  std::array<std::uint8_t, 256> category_table{};  std::uint64_t q424 = ~0ull;
    std::vector<std::uint8_t> teleporters;               // block E, 524 B verbatim
    std::vector<std::uint8_t> screenshot_jpeg, thumbnail_jpeg;
};
std::optional<SavedPark> parse_park(std::span<const std::uint8_t> info224, std::span<const std::uint8_t> h, std::span<const std::uint8_t> b);
struct ParkFiles { std::vector<std::uint8_t> ddata_record, h, b; };
ParkFiles build_park(const SavedPark&);                  // block layout 3.4, FNV-1/64 hash into +0x20, 0xABCD0001, size checks (<= 0x40000)
std::uint64_t park_block_hash(std::span<const std::uint8_t> block);   // FNV-1/64
std::uint64_t arena_from_saved(std::uint64_t saved);     // |= 0x4'0000'0000 when (saved >> 32) == 0x2C701703; DMO ids unchanged
std::uint64_t saved_from_arena(std::uint64_t arena);     // &= ~0x4'0000'0000

// ---- replay / photo ----
struct ReplayHeader { bool park_flag; std::vector<std::uint8_t> park_block; std::array<float,3> position; std::uint64_t world_hint, world_id;
                      float trim_start, trim_end; std::vector<std::uint8_t> hull, recipes; std::string version /*RPLY1|RPLY2*/; };
std::optional<ReplayHeader> parse_replay_header(std::span<const std::uint8_t> body_payload, std::size_t* stream_start);
std::span<const std::uint8_t> replay_stream(std::span<const std::uint8_t> body_payload, std::size_t stream_start);   // DataMan chunks (opaque)
struct PhotoBody { std::vector<std::uint8_t> jpeg; std::vector<std::uint8_t> dxt_header16, dxt; };   // dxt empty for PHOTO
std::optional<PhotoBody> parse_photo_body(ContentKind, std::span<const std::uint8_t> payload);
std::vector<std::uint8_t> build_photo_body(ContentKind, const PhotoBody&);                              // <= 153600 JPEG
}
```

Hooks into the game / host (names for the port; the TU3 function each one replaces and what the game does with the data):

| Hook | Replaces | The game then... |
| --- | --- | --- |
| `std::vector<SavedParkInfo> list_saved_parks()` | `RequestLoadIndexFiles` + `LoadAllIndexFilesFlow` (INDEX + DDATA of SPARK) | fills the My Parks window (8 rows, `GetMediaThumbData`): name, author, tags, date, DLC / online badges. |
| `std::optional<std::vector<std::uint8_t>> park_thumbnail(std::uint32_t id)` | `Request*ThumbByIndex`, `CreateThumbnailOnLoadHelper` | decodes the 160 x 90 JPEG into the `LoadMemcardTexture(10, id)` slot. |
| `void load_saved_park(const SavedPark&)` | body loader 0x82520698 + `sub_82514318` | (1) rejects it when `needs_dlc` and the profile lacks `CCF0007` (`ID_DLC_REQUIRED`), (2) FNV-1/64 of the rebuilt block is recomputed into the live record, (3) travels to the template world selected by `template_id`, (4) instantiates `terrain` through `arena_from_saved(asset)` (+ position, quaternion, tint) and `objects` as DMOs, (5) restores the spawn matrix. Port: map each piece to `private/parks/objects/<arena id>.skate` and feed `assets::merge_skate_object`; extend `private/parks/<map>.layout` from yaw to a full quaternion + tint, or keep the new SPARK folder as the source of truth and generate the layout from it. |
| `std::uint32_t save_park(const std::string& name)` | Save Park flow 0x8270A398 / `sub_82511FC0` | captures the placed pieces into a `SavedPark`, refuses a duplicate local name (popup `ID_SKATEPARK_ALREADY_EXISTS` -> same id on yes), takes `next_id`, FNV-hashes the block, renders the 160 x 90 thumbnail and the 1152 x 640 screenshot, writes INDEX / DDATA / `N.H` / `N.B`. Returns 0 when 100 parks exist (`ID_MEMCARD_MAX_SLOTS_REACHED_SKATEPARK`). |
| `void delete_saved_park(std::uint32_t id)` | `RequestDelete` / `DeleteTask` | removes the id, rewrites INDEX and DDATA, deletes `N.H` / `N.B`. |
| `std::uint32_t save_photo(std::span<const std::uint8_t> screenshot_rgba, int w, int h)` | `TakePhoto` 0x826147C8 -> `RequestSave(1)` | JPEG at quality 75, 65, ... under 153600 B, 160 x 90 thumbnail under 15360 B, `next_id`, files `N.H` / `N.B`; shows the photo in My Photos. |
| `std::uint32_t save_replay(const ReplayCapture&)` | replay editor save -> `RequestSave(3)` | limit 60; header (position, world id + 1,000,000 for RPLY2), recipes, ICE tracks, stream; port: store the host recorder's frames in the stream area (not DataMan compatible, see below). |
| `bool load_replay(std::uint32_t id, ReplayCapture&)` | body loader 0x8251C3C8 | restores park (if `park_flag`), world, camera trim, character recipes and the frame stream; RPLY2 needs `CCF0007`. |

Replay compatibility: the TU3 body's stream is a DataMan tracker dump; the port's host recorder holds bodies, joints and cameras instead. Plan: parse
and keep the preamble (position, world id, trim, recipes, ICE keys) for TU3-saved replays so My Replays can list them (title, length, thumbnail
from DDATA + `.H`), and keep native replays in the same container with a distinct version string (e.g. "RPLYH") so TU3 never sees an incompatible stream.

---------------------------------------------------------------------------------------------------------------------------------

## 7. Naming caveat, open items

- Naming caveat (R): the partial-symbol DB maps `MemcardReplay`, `MemcardPhoto`, `MemcardOnlinePhoto`, `MemcardOnlineFootage`, `MemcardCreateASpot` onto
  these classes with some names crossed (e.g. `MemcardCreateASpot::GenerateSaveData` 0x8251F000 is the CFOTO body writer; the "Photo" accessor of the FE
  interface returns the SPARK object; the replay DDATA loader is called `LoadPhotoInfo`). This document identifies each class by its strings (`"REPLY"`,
  `"PHOTO"`, `"CFOTO"`, `"SPARK"`, `"%s.B"`, `"IHB"` / `"IDHB"`) and by the `SetIndexBuffer(type)` argument, never by the symbol name.
- NF / not done: replay DataMan stream records; CFOTO / PHOTO DDATA field names (only the CFOTO id `+0` and title `+0x14`, the REPLY record, and the
  PHOTO size are recovered); the park block's `u32` flags (`f140`, `f160`, `f432`), the 256-byte table, the 64-byte matrix's exact role and the teleporter
  records; who writes CFOTO on Xbox; where the retail template `.park` files (`skatepark\Startpark_Empty.park`, names in `miscload.big`) live (I: they
  use the same park data block); Xbox DXT texel layout of the CFOTO poster; online (skate.Reel) metadata; PARAM.SFO content of the PS3 folders.
- Safe port rules: treat all unknown park-block words and the teleporter buffer as opaque and write them back unchanged; preserve DDATA slots that are
  not live records only as zeros; never write `LDATA`; write `RMCDEL` (32 zero bytes) only when producing an STFS-bound folder.
