# Skate 3 DLC content catalogue (all nine packages)

Claude, 2026-11-03. Read-only work on owned data; every derived file is in ignored `private/`. Evidence labels: RECOVERED (read in
the data or in repository code that was run), INFERRED (reasoned, not proved), PROVISIONAL (a port policy). TU3 code was not opened for
this catalogue; where a behaviour needs TU3 (e.g. what the game does with an unlock category) it says so. The unresolved base-XEX / TU3
identity warning of PROJECT_MEMORY.md still applies.

Tools (new, read only on game data; run with the recomp package-venv python, `-B`):
- `tools/dlc/catalog_dlc.py`: STFS check, every BIG entry (path, size, SHA-256, magic, kind, format, decoder, status), decoders.
  Outputs `private/dlc/<package>/{catalog.json, stfs.json, decoded/..., png/...}`, `private/dlc/summary.json`,
  `private/dlc/cas-inventory.{json,tsv}`, `private/dlc/cas-inventory-summary.json`. `--png all` also writes PNGs of the non-front-end
  textures (CAS, marquee, skybox, lightmaps; about 0.04 s and 0.8 MB per 512x512 texture), default `fe` only.
- `tools/dlc/export_dlc_missions.py`: the DLC challenges in the base mission export's schema (section 6).
- Already present and used: `tools/mission_data/export_dlc.py` (DLC vaults -> `private/mission-data/dlc/<package>/collections.jsonl`,
  English strings, locators), the reference converter run of HANDOFF "All Skate 3 worlds + DLC" (`private/maps/<World>.skate`).

## 1. Coverage

4939 catalogued files = 4921 BIG entries + 15 entries of nested BIGs + 3 `spa.bin`. Status (RECOVERED, `private/dlc/<pkg>/catalog.json`):

| status | files | meaning |
|---|---|---|
| decoded | 3752 | fully read by a decoder run here or by a repo/reference tool already run (output named in the entry) |
| parsed | 716 | container / header validated here; the payload belongs to a named native or reference decoder not run here (RW4 models and non-front-end textures, APT movies, XMA audio, mission prop cells) |
| listed | 453 | another work stream owns the format: skate.Park templates (`*.park`) and the park-object databases / models / textures (`research/PARK_TEMPLATES.md`) |
| raw | 18 | magic recorded, no decoder: 5 ICE `ice_00N.bin`, 7 ROPA2 `.r2b`, 3 subtitle `.sub`, 3 compiled cas_db `.recipe` (their XML twins are decoded) |

STFS: every package file in `skate 3 data\dlc\<hash>` was read with a Python port of `assets/src/stfs_package.cpp` and its inner `.big`
(and `spa.bin`) compared with the Xenia extraction by SHA-256: 9 of 9 identical (RECOVERED, `private/dlc/<pkg>/stfs.json`). Finding: the
CON package `8B9253EB...` (Time is Money) has the descriptor's block-separation bit set (one block per hash table) but stores two copies
of each hash table (0xA000 and 0xB000 hold the same block hashes; the file table is at block 2 = 0xC000). With the descriptor rule
alone the port read garbage; the catalogue detects the second copy from the data. `StfsPackage` (C++) uses the descriptor rule only, so it
would misread this package (INFERRED from the identical arithmetic; the C++ was not run on it).

Release order and DLC ids (RECOVERED from the data): `.ver` build numbers presell / project10 667130, filmer 667523, unlockall 668406,
maloof 683929, dway_park 690115, player1p 692631, creator 695423, play 700368. Each content pack's `dlc_mapping` record holds a DLC id in
field `Hash_481D3FE849C4D988`: Maloof 5, Danny Way 10, After Dark 12, Skate.Create 15, San Van 17. The same number is the suffix of the
pack's replacement databases (`static_db_xbfdba595_005/010/012/015/017`, `cas_db_xfd1ca62f_010/012/015`, `dynamic_db_x946ad45d_015/017`)
and the `cas.DlcID` of its CAS parts. The scene tables use a release ordinal instead (`scene_002` Maloof, `_003` Danny Way, `_004` After
Dark, `_005` Skate.Create, `_006` San Van). The cas_db, scene and spa.bin files checked here are full replacements of the base file that
also contain every earlier pack's entries (4.2, 4.4, 4.6); the static / dynamic databases belong to the park scope (not checked).

## 2. Packages

| folder | STFS display name | BIG / `.ver` | product id (`DLC_PRODUCT` unlock, `dlc_mapping`) | adds |
|---|---|---|---|---|
| 0165E5B906309F63ACA64BC2DF01667B9930C47D45 (LIVE) | Maloof Money Cup 2010 NYC | maloof_money_cup_00000000.big, 683929 | CCF0009 in `dlc_mapping` only (no product unlock file) | world Maloof NYC, 41 challenge records, 5 achievements, speech, emitters |
| 20CA648716CBD7F24D85E9314A3532F9CC158D4F45 (LIVE) | San Van Party Pack | play_00000000.big, 700368 | CCF000C (`pack_play`) | worlds Art Gallery (+ proxy stream) and Zen Plaza, Party Play front end, 44 challenge records, 9 achievements, skate.Park sets |
| B6B9066330A7A2E23BA51669D0AF30842776D2AF45 (LIVE) | After Dark | player1p_00000000.big, 692631 | CCF000A (unlock file; `dlc_mapping` says `pack_player1`) | world The Sanatorium, 18 challenge records, 287 CAS parts (clothing pack), ambience + SFX banks |
| E33EB431DFAEDEFFB8CAA1543FB78EC6F9FC853E45 (LIVE) | Skate.Create Upgrade Pack | creator_00000000.big, 695423 | CCF0007 (`pack_dlc_create`) | parks Back Lot and Downtown Night (6 free-skate records), 69 CAS parts, Slappy and Fabio, replay editor movies, skate.Park object set |
| E8CB22B7FEA270B0D0188C31BDFE69A71F0B94D145 (LIVE) | Danny Way's Hawaiian Dream | dway_park_00000000.big, 690115 | CCF0008 (`pack_dannyway_megacompound`) | world Mega Compound, 81 challenge records (22 for an unshipped world), 73 CAS parts, Danny Way (vert), 7 achievements |
| D1472E11CFD502BC1AFD05CFC2BBEFF0C059E1DB45 (LIVE) | Black Box Distribution Skate Park | presell_00000000.big, 667130 | - | unlock list only (the world is in the base game) |
| 8B9253EB484205AF32CBDF9590152657CE6C99DF45 (CON) | Time is Money | unlockall_00000000.big, 668406 | - | unlock lists only (everything unlocked) |
| 9E0AE0179E642E066A06D867B1B2B918B629154A45 (LIVE) | Filmer Pack | filmer_00000000.big, 667523 | - | unlock list only (`REPLAY,filmpack`) |
| D0F772D88E2BE883A46AA1DD10918D95D5BC8DC145 (LIVE) | Skate Share Pack | project10_00000000.big, 667130 | - | unlock list only (`ENTITLEMENTS,SKATE_SHARE_PACK`) |

Every package also has 18 language chunks (9 languages: dutch, english, french, german, italian, japanese, labels, largest, spanish;
strings + histogram each) with the same key set per language: Maloof 107 strings, San Van 175, After Dark 125, Skate.Create 181, Danny Way
190, the unlock-only packs 2 or 3 (decoded, `private/dlc/<pkg>/decoded/languages/<language>.json`, `export.read_localization`).

## 3. File kinds per package (count; status)

| kind | Maloof | San Van | After Dark | Skate.Create | Danny Way | format / decoder |
|---|---|---|---|---|---|---|
| world stream (`data/content/world/stream/<S>/`) | 133 decoded | 430 decoded, 219 parsed (`DIST_AGParkProxy`, no map) | 208 decoded | 606 decoded | 108 decoded | ATOC `.xst` / SFIL `.xsf` / CMAP `.xsm` / CSPA `.xss` / MMAP `.xmm` / `_Sim.loc`; cells -> `private/maps/<World>.skate` (reference convert_map); ATOC, SFIL record walk, CMAP / CSPA / MMAP decoded here |
| mission stream (`data/content/missions/`) | 307 decoded, 5 parsed | 195 decoded | 90 decoded | 43 decoded | 392 decoded, 3 parsed | same containers; `cSim_*.xsf` -> trigger volumes (`export.mission_volumes`, `private/mission-data/dlc/<pkg>/triggers.json`); `cPres_` / `cTex_` prop cells parsed only; `.loc` locator XML |
| global locators | 4 | 4 | 4 | 6 | 4 | RW4 EB0009 (`export.location_records`) + `.loc` XML (`export_dlc.loc_records`) |
| database vault (`data/db/`) | 135 | 156 | 78 | 5 | 297 | VLT + StrE BIN (export_dlc.py), EndC `.opt` (16 bytes: tag, size 16, two zero words), summary reports, vault list XML |
| CAS part database | - | - | 4 decoded, 1 raw | 4 + 1 | 4 + 1 | `cas_db_xfd1ca62f_NNN`: XML (cas_export.py walk), STOC `.toc`, `.txt` log, `.unlocks` (decoded here), compiled `.recipe` v7 (raw) |
| CAS part asset | - | - | 115 parsed | 146 parsed | 54 parsed | RW4 models / textures (`tools/cas/cas_build.py`, `assets/src/cas_part_geometry.cpp`; textures rx2_parser) |
| CAS thumbnail (`data/fe/cas/`) | - | - | 93 decoded | 45 decoded | 41 decoded | RW4 texture -> PNG |
| marquee character | - | - | - | 4 recipes (2 decoded XML, 2 parsed binary), 73 assets parsed | 2 recipes, 44 assets | S3RecipeHandler (binary asset lists), recipe XML, RW4 |
| animation (`data/anim/faces`, `facebinds`) | - | - | - | 4 parsed | 2 parsed | EA ANT `.abin` (reference abin_importer) |
| audio | 10 | 2 | 10 | 4 | 18 | `.ems` emitters (decoded), SNR headers (decoded), SNS bodies and ABKC banks (block chains / slots parsed; XMA PCM needs vgmstream, not run), nested speech-header BIGs |
| front-end images / movies | 2 | 6 + 7 | 2 | 8 + 8 | 2 | RW4 -> PNG; APT `.apt` / `.const` / `.geo` (`assets/src/apt.cpp`) |
| scene / ICE | 1 + 1 raw | 1 + 1 | 1 + 1 | 1 + 1 | 1 + 1 | `scene_00N.bin` decoded here (4.6), `ice_00N.bin` raw |
| challenge boundary / stream tiles (`data/boundary`, `data/stream`) | 12 / 14 | 17 / 19 | 9 / 11 | - | 14 / 16 | XML polygons / tile lists -> JSON |
| skybox / world model / lightmap | 2 | 1 | 2 | 4 | 2 | RW4 (parsed; the converted maps carry the world itself) |
| AI paths | 1 | - | - | - | 3 | RW4 with section 0x00EB0014 (parsed; `tools/livingworld/aipath_data.py` reads base worlds, DLC needs stream scoping, maps-pipeline note) |
| skate.Park template / park objects (listed) | 30 | 2 + 75 | 41 | 4 + 268 | 33 | `research/PARK_TEMPLATES.md` |
| ROPA2 / subtitles | - | - | - | 6 raw | 1 raw / 1 BIG + 3 raw | `ROPA2FILE_0.5`; `.sub` 32 bytes |
| unlock lists, `.ver`, spa.bin | `.ver`, spa | 2 lists, spa | 2 lists | 2 lists | 2 lists, spa | decoded here |

## 4. Formats (decoded here unless a repo decoder is named)

### 4.1 Unlock lists `data/unlocks/*.unlock` (RECOVERED)
Text, one `CATEGORY,name` per line. Every line of the 13 files is in `private/dlc/<pkg>/decoded/unlocks.json`. Categories seen:
ENTITLEMENTS, LOCATIONS, CHALLENGES, WORLDS, SKATEPARK_SET, CHARACTERS, CLOTHING_UNLOCK, CLOTHING_SPONSOR, REPLAY, DLC_PRODUCT.
What each name matches in the decoded databases (base + all DLC exports):
- DLC_PRODUCT `CCF000C` / `CCF0007` / `CCF0008` = field `Hash_AD4E064704B8F1A9` of the package's `dlc_mapping` record (`pack_play`,
  `pack_dlc_create`, `pack_dannyway_megacompound`; Maloof's record `pack_maloof_money_cup` holds `CCF0009` but the pack has no product
  unlock file). After Dark's record `pack_dlc_player1_paid` holds the text `pack_player1` there, not `CCF000A`, so its product unlock
  matches no record value. The records' other fields (`Hash_B080BE5F9F596243`, `Hash_C90D657030918FDB`, `unlocks`: arrays of u64) are
  kept raw.
- LOCATIONS `dist_blackboxpark`, `dist_maloof_street`, `dist_maloof_vert` = base `fe_locations` records (and the progression rewards
  `maloof_street` / `maloof_vert` unlock them in career). CHALLENGES `otl_bbx_01`, `1up_bbpk_01` = base challenges.
- WORLDS `downtownpark`, `industrialpark`, `megapark`, `startpark` = base `fe_locations` / `progression_rewards` / `render_locations`
  names. `zenplazapark_dlc`, `downtownnight_dlc`, `backlotpark_dlc` match no record in any decoded database (not the world names
  `dist_zenplazapark...`): their consumer is not in the data (needs TU3).
- SKATEPARK_SET `skatepark_unlock_*` = base `progression_rewards` names / reward values (e.g. `skatepark_unlock_stadium` is the reward of
  `university_mega`); `skatepark_unlock_playpack`, `skatepark_unlock_downtown_vert`, `cap_assets_create_pack` match nothing in the
  databases (the park-object databases are out of scope here). Park saves store FNV-1/32 of these tags (SAVE_PHOTOS_REPLAYS_PARKS.md 3.4).
- CHARACTERS: Time is Money lists 36 names, all base `content/marquee.big` recipes; Skate.Create `slappy`, `z_kook_1` (its own recipes).
- CLOTHING_UNLOCK / CLOTHING_SPONSOR: the cas_db part gates (`cas.Unlock` / `cas.SponsorUnlock`), section 5.
- ENTITLEMENTS `BLACKBOX_SKATE_PARK`, `SKATE_SHARE_PACK`, `EMERICA_SHOE_UNLOCK`, `ETNIES_SHOE_UNLOCK` and REPLAY `filmpack` match no
  database record (code-side names; not traced).
Full lists: San Van `play.unlock` = SKATEPARK_SET skatepark_unlock_{playpack, industrial, downtown_vert, stadium, plaza, startpark,
ots_dwtn_05, ots_univ_01, ots_univ_02, ots_univ_04}, WORLDS zenplazapark_dlc. Skate.Create `creator.unlock` = CLOTHING_UNLOCK
cac_clothing_create_pack, SKATEPARK_SET cap_assets_create_pack + skatepark_unlock_{plaza, startpark, downtown_vert, industrial, stadium},
CHARACTERS slappy, z_kook_1, WORLDS downtownnight_dlc, backlotpark_dlc. After Dark `player1.unlock` = CLOTHING_UNLOCK
cac_dlc_unlock_dark_clothing_pack. Danny Way `dwaypark.unlock` = CLOTHING_UNLOCK cac_dlc_unlock_dwmc_clothing_pack. Black Box
`presell.unlock` = ENTITLEMENTS BLACKBOX_SKATE_PARK, LOCATIONS dist_blackboxpark, CHALLENGES otl_bbx_01, 1up_bbpk_01. Time is Money
`unlckall_attrib.unlock` (147 lines: CLOTHING_SPONSOR 64, CHARACTERS 36, CLOTHING_UNLOCK 23, SKATEPARK_SET 18, WORLDS 4, LOCATIONS 2)
and `additional.unlock` (2 ENTITLEMENTS). Filmer `filmpack.unlock`, Skate Share `project10.unlock`: one line each.

### 4.2 CAS part databases (RECOVERED)
`data/content/recipe/createacharacter/cas_db_xfd1ca62f_NNN.*`: complete replacements of the base `_000` (content/createacharacter.big).
`.xml` = the authored database (decoded with the cas_export.py walk); `.toc` STOC = `'STOC'`, u32 1, u32 count, u32 0, count x {u64 asset id,
u32 main-memory size, u32 graphics size}, equal line for line to the `.txt` build log; `.unlocks` = u32 1, u32 size, u32 name offset, u32
count, u32 20, count x {u64 vlt.hash64(unlock name), u32 value}, u32 1, the recipe name; all hashes resolve to the XML's Unlock /
SponsorUnlock names; the value's high u16 (1, 5, 8, 16, 17, 23, 24, 31, 63 ...) is not the part count and its role is not verified.
`.recipe` (version 7, 1.8-1.95 MB) is the compiled form; it is not parsed (S3RecipeHandler's one-byte counts do not cover it).

### 4.3 Stream containers (RECOVERED)
ATOC (`.xst`): reference `skate3_streams.read_atoc` layout. SFIL (`.xsf`): asset records walked as `arenas.big_arenas` does. CMAP
(`.xsm`): `'CMAP'`, u32 3, u32 0, u32 stream hash (same in the stream's .xst/.xsm/.xss/.xmm), u32 count, u32, 0xDEADC0DE, 0, then count x
104-byte cell records {u64 cell id, u64, 3 x u32, char name[64] (e.g. `cSim_-150_-150_high`, `cSim_Global`), 3 x u32}. CSPA (`.xss`): same
header, count x 80-byte records {u64 cell id, u64, 4 x float4}. MMAP (`.xmm`): header only (count 0) in every DLC file. Field roles other
than ids and names are not verified. 233 + 23 of each are in the packs; outputs `private/dlc/<pkg>/decoded/streams/`.

### 4.4 Scene tables `data/scene/scene_00N.bin` (RECOVERED layout)
`'scen'`, u32 1, u32 scenes n1, u32 resources n2, n1 x 104 bytes {u32, u32, 7 x f32, 2 x u16, char name[64]}, n2 x 180 bytes {char actor[32],
char kind[16], char path[132]} (e.g. `current_player`, `marquee`, `scene/anim/00_JumpTheShark1.abin`); size = 16 + 104 n1 + 180 n2 exactly.
The base `big/miscboot.big` `scene_000.bin` has the same form (503 scenes); each pack's file keeps all base scenes and every earlier
pack's scenes and adds its own (Maloof 519 = +16, Danny Way 540, After Dark / Skate.Create 546, San Van 560; e.g. `DLC_Maloof_1up_mmcn_01`,
`DLC_DWay_demo_dwmc_01`, `1up_artg_01`; the Maloof file already names `DLC_DWay_Test_ChalIntro_1`). Resource records: base 1282, every pack
1285 (the base set plus three `DLC_TEST_*` actor / anim entries: `DLC_TEST_Player1`, `DLC_TEST_Danny1`, `DLC_TEST_Reda1`). Number fields are kept as words / floats without roles. `ice_00N.bin` (base twin `big/scene.big` `ice_000.bin`) holds
the camera takes. The game reads one file of each kind, the one with the highest number on any mounted device (CAREER_STORY.md section 18).

### 4.5 Audio (RECOVERED containers; PCM not decoded)
`.ems` = reference `audio_formats.ems_emitters` (count + 72-byte records): DLC_Maloof 45, dlc_party 197, dlc_zenplaza 67, DLC_sanitarium
59, DLC_backlotpark 13, DLC_downtownnightpark 24, DLC_dw_megacompound 91 emitters. SNR headers (reference layout): speech
`35_900N_NIS-CUZ-CHAL` (Maloof, 4) and `04_90NN_NIS-DWAY-CHAL` (Danny Way, 8) are mono XMA 48 kHz with their 8-byte headers in nested
BIGs (`data/audio/english/dlc_mmc_resident.big`, `dlc_dw_mc_resident.big`); `24_dlc_ambience` (After Dark) and `25_dlc_ambience`
(Skate.Create) are 5-channel 48 kHz looped XMA beds (5,313,600 / 5,267,456 samples). Every SNS block chain sums to its header's sample
count. ABKC banks (After Dark: cage_rattle 5, electric_shock 2, human_moaning 10, misc_metal_clang 7, small_distant_bangs 6, small_squeaks 5,
small_wood_bangs 3 streams): S10A slots equal the `scan_snr` streams. PCM: vgmstream (as `tools/prepare_startup_audio.py` uses) is not in
the tree and was not downloaded.

### 4.6 spa.bin (XDBF, decoded; layout = the public dashboard-file description, checked against the data)
Header 'XDBF', version 0x10000, entry table / count, free table / count; entries {u16 namespace, u64 id, u32 offset, u32 length}. Sections:
XACH, XCXT, XGAA, XITB, XMAT, XPBM, XPRP, XRPT, XSRC, XSTC, XTHD (title 454108E6), XVC2, PNG images (namespace 2), XSTR string tables
(namespace 3: tables 1, 3, 4, 5, 6). Each spa.bin is the whole title's achievement set, cumulative: Maloof 52 (base 1-47 + 48-52), Danny
Way 59 (+53-59), San Van 68 (+60-68); every achievement's image is present. DLC achievements (English): 48 Money Cup Master (40 G), 49 Maloof
Street Slayer, 50 Maloof Tranny Monster, 51 Picture Worth a Thousand Curbs, 52 Where's My Money?; 53 Danny's Demo Machine, 54 Lei it on the
Line, 55 Street Locals Only, 56 Argh! Flying Monkies!, 57 King of the Jungle, 58 Master of Mega Gnar (50 G), 59 The Ownly Way; 60 I Own all
the Classics, 61 Bump and Grind, 62 2 Wheel Rainbow, 63 Flippin' Loopy, 64 Modern Major-Manual, 65 OG ABD, 66 Slow and Steady, 67 Stair
Maestro, 68 Marraffanator (100 G). The packs' db `achievements` records match (5 / 7 / 9). Outputs `decoded/spa.json`, `png/spa/*.png`.

### 4.7 Other
`.ver` = `<build>:sk8build`. `dummy.txt` empty (San Van, After Dark). Boundary XML = `<Boundary><Point>x, z</Point>...` play-area polygons;
stream XML = `<StreamTiles><StreamTile><Center/><Tile/>...` (per challenge and per world `_Sim` / `_Pres`). Marquee `.recipe` (v7) parse
with S3RecipeHandler (credit S4M; C# reversing by Wispp) as asset lists; these files set the only-model-textures flag, so the handler stops
there (status parsed). `.abin` faces: clip `<NAME>` 30 frames at 60 fps on 31 bones + IDENTITYPOSE; facebinds: pose on 49 bones. ROPA2
`.r2b` (`ROPA2FILE_0.5`, little-endian words, `RopaEffectNode1`, 64-bit id names) and `.sub` (32 bytes) are raw.

## 5. CAS, clothing, boards and characters per pack

Full per-part list: `private/dlc/cas-inventory.tsv` / `.json` (501 parts; every XML field, the archive that ships the model, each
texture and the thumbnail, the gate and what grants it). RECOVERED:
- The three DLC part databases are cumulative: new(010) within new(012) within new(015); 0 base parts changed; `cas.DlcID` = the suffix
  = the pack's `dlc_mapping` DLC id (10 Danny Way, 12 After Dark, 15 Skate.Create). INFERRED: the game uses the newest mounted database and
  hides DLC parts whose DlcID no mounted pack's dlc_mapping lists (CREATE_A_SKATER.md "skip DLC parts not owned"; not traced in TU3 here).
- Danny Way (DlcID 10, 73 parts): hoodies (3 models) and tees (4 models) in 7 prints (`DW_*_20`, `destroyer_street`, `destroyer_vert`,
  `evel_blk`, `evel_mega_wht`, `planb_fader`, `planb_technicolor`), 10 boards (`DW_skateboard_{20, authentic, destroyer_street,
  destroyer_vert, evel_mega_wht, planb_fader, planb_kingston, planb_linotype, planb_technicolor, planb_type_a}` + `_d` twins), 2 wheels
  (`DW_skatewheel_DW_planb_dw_mega`, `DW_skatewheel_tiger_ltd` + `_d`). Gates: `cac_dlc_unlock_dwmc_clothing_pack` (32; `dwaypark.unlock`)
  and six reward groups `cac_dlc_unlock_dwmc_{demo_group1, demo_group2, photo_group1, film_group2, otl_group1, otl_group2}` granted by the
  pack's progression rewards `dwmc_gear_*`. Models are base models; textures in the pack (87) and base (108).
- After Dark (DlcID 12, 287 parts): New Era fitted caps (7 prints), trucker caps (9), a beanie, each on 6 hat-orientation models x 2
  genders (194 hats); hoodies (`3d_standard`, `chomp`, `cold`), zip-ups (`no_logo_orange`), 12 + 3 tees, `nomad` button-ups, `nimrod`
  v-necks, `macba` denim, `pazzo_neonblue` sunglasses, watches `the_cougar` / `the_player`, 6 boards (`bloodshed`, `del_the_funky_homosapien`,
  `mighty_camo`, `slash_dot`, `shut_86_metallic_silver`, `cole_mermaid` `_d`), 2 wheels (`all_star_crystal_chrome`, `deathspokes`). Gate
  `cac_dlc_unlock_dark_clothing_pack` (286; `player1.unlock`). 5 parts use the pack's own models (4 OuterTorso, WristItem); 507 texture
  references in the pack.
- Skate.Create (DlcID 15, 69 parts): `colour_frames` / `colour_frames_clear` glasses x 7 lens colours (m/f, 28); hair `dreadlock_hair`,
  `female_afro`, `female_braidpigtail`, `hair_emo_long`, `hair_emo_short`, `slickback_hair` (m/f, each with a `_hat` model; 20); beanies
  `beanie_fluffball`, `beanie_hat_colourizable`; biker jacket + chaps; prison top + bottom; board `DLC_skateboard_mobbdeep`; Miracle Whip
  hoodie / tee (7). Gates: `cac_clothing_create_pack` (62; `creator.unlock`) and `cac_dlc_unlock_clothing_miraclewhip` (7), which no
  unlock list or database record grants (a promo-style gate). 60 models and 150 texture references in the pack.
- DlcID 1 (68 parts, ManufacturerID `mystery`: New Era / trucker caps, tees, long sleeves, hoodies, 4 boards, 2 wheels; gates
  `cac_unlock_bs_group1..6` or none): listed in all three DLC databases but their textures are in no archive (base or DLC); 9 thumbnails in
  base `fedynamic.big`. DlcID 4: 4 test parts (`dlc_test_shoes`, `tee_ss_z_dlc_female_test_shirt`), no assets.
- Thumbnails (`fe/cas/<gender>/<slot>/<model>_<material>`): 178 of 501 found; most misses are hat-orientation / wear-style alternate models.
- `.unlocks` tables hold the hidden / promo gates of the base too: `cac_promo_drpepper1`, `cac_promo_ps3_invite`,
  `cac_dlc_first_gear_pack_inventory`, `cac_shoe_etnies_promo`, `cac_shoe_emerica_promo`; `_015` adds the 13 DLC gates.
- Characters: Slappy (`characters_marquee` `dlc_slappy_marquee`, recipe `slappy`) and Fabio (`dlc_fabio_marquee`, recipe `z_kook_1`) in
  Skate.Create (`creator.unlock` CHARACTERS), with models under `data/content/marquee/model/<recipe>/<slot>/`, 37 textures, face clips and
  face binds; Danny Way vert outfit (`characters_marquee` `danny_way_vert`, `ai_characters` `dlc_dway_contests`) in the Danny Way pack.

## 6. DLC challenges in the base export format

`tools/dlc/export_dlc_missions.py` writes, per package with a database (`private/mission-data/dlc/<pkg>/`): `missions.json` + `missions.csv`
(the base index schema: id, record_id, key, title_id, title, description_id, description, template, world, world_stream, locator,
location_matches [district, matrix, position, ...], time_limit, objective_records, objective_count, local_data, stategraphs,
trigger_count, is_playable, classification_note, detail), `missions/<id>-<key>.json` (mission, definition, global_data, local_data,
objectives, triggers with shapes), `logic/{source,bytecode}/` + `logic-index.json`, `triggers.json`, `simulation-arenas.json`,
`objectives.json`, `progression.json`, `stategraphs.json`, `map-listings.json`, `references.jsonl`, `inheritance.json` (package records
only), `validation.json`, `missions-summary.json`. It calls `export.derive`, `export_logic`, `mission_volumes` of
`tools/mission_data/export.py` unchanged (method in the tool's docstring). RECOVERED results:

| package | challenge records | with a world stream | trigger volumes (point-query boxes) | Lua files (own + inherited from base) | validation |
|---|---|---|---|---|---|
| Maloof NYC | 41 | 24 (DIST_MaloofMoneyCupDLC) | 173 | 96 + 1 | 0 errors; 24/24 single start locator; 75 objective sources verified |
| San Van | 44 | 27 (DIST_AGPark 25, Dist_Zen 2) | 188 | 102 + 1 | 0 errors; 27/27 start locators; 78 sources |
| After Dark | 18 | 9 (DIST_SanitariumDLC) | 35 | 33 | 0 errors; 9/9; 23 sources |
| Skate.Create | 6 | 4 (free skate of the two parks) | 20 | 0 | 0 errors; 4/4 |
| Danny Way | 81 | 53 (DLC_DW_MegaCompund 31, DIST_DannyWayDLC 22) | 215 | 170 + 2 | 24 errors = the 22 `*_dwgh_*` records (world `dist_dannywaydlc`, stream `DIST_DannyWayDLC` shipped in no archive, no English titles) incl. teleport_dwgh_01/02 whose exits lie in that world; 4 of 4 Mega Compound teleports resolve; 31/31 start locators |

Template / default records without a world stream (73) are exported like the base does but not packed by prepare_district.
DLC template hierarchy (RECOVERED): a DLC challenge inherits from its own bank's templates, not from the base ones:
`ots_mmcn_01` -> `dlc_mmcn_own_the_spots` -> `dlc_mmcn` -> the bank's own `default` (key D7EDBD362D7D2152, the same key as the base
`default`; every DLC bank has one). So `template` is `dlc_<code>_<type>` (e.g. `dlc_play_own_the_spots`, `dlc_dwgh_teleports` - the
Mega Compound records use the `dlc_dwgh_*` templates). The global `ChallengeType` value matches the base types: own the spots 9 (base
17/17, DLC 8 shipped), own the spots battles 53, own the lots 52, teleports 45.
Merge test (scratch, RECOVERED): a catalog = base export + the 168 reachable DLC records (detail paths prefixed `dlc/<pkg>/`, DLC `logic/`
merged into `logic/`, DLC `challenge_local_data/*.bin` heaps and `triggers.json` appended) run through the unmodified
`tools/mission_data/prepare_district.py --all-worlds` gives S3MIS009 with 535 missions (440 base + 95 DLC), 20 teleports (16 + 4), 1464
verified objective sources, 0 errors (`private/dlc/_merge_test/University.s3mission`); its 17 offline spots are the base ones only,
because the spot test is `template == 'own_the_spots'`. A scratch copy with `spot = ... or ChallengeType == 9` gives 25 (17 + 8 DLC)
(`private/dlc/_merge_test_spots/`). How the lead merges it is in the hand-over.

## 7. Gaps

- Not decoded (raw): ICE `ice_00N.bin`, ROPA2 `.r2b`, Danny Way `.sub`, compiled cas_db `.recipe`; meaning of the `.unlocks` value word,
  CMAP / CSPA numeric fields, scene record numbers.
- Parsed only: RW4 models (CAS, marquee, skybox), non-front-end textures (PNG on `--png all`), APT movies (native parser), XMA audio (no
  vgmstream), mission prop cells (`cPres_` / `cTex_`), AI paths, the `DIST_AGParkProxy` stream (no map built).
- Not in the data: the stream of `dist_dannywaydlc` (22 challenges), textures of the DlcID 1 parts, the consumers of the WORLDS / ENTITLEMENTS /
  REPLAY names and of `cac_dlc_unlock_clothing_miraclewhip`; the three DLC render locations noted in maps-world-inventory.
- Needs TU3: which cas_db / spa the game mounts when several packs are owned (INFERRED: the highest sequence), what each unlock
  category does, the DLC ownership gate in CAS.
- Out of scope here: `.park` templates and park objects (`research/PARK_TEMPLATES.md`).
