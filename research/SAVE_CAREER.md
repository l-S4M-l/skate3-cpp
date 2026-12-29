# Skate 3 save: career and progression (group `710a6b95` = ProgressionManager)

Date: 2026-11-01. Labels: **R** recovered (read in TU3 code or data, addresses given, and/or measured on real saves), **I** inferred,
**NF** not found. Image: `research/private/tu3/tu3-mapped.bin` (base 0x82000000), scratch IDA copy with partial symbols (names come
partly from another build; every offset below was read from the PowerPC code, not from the supplied struct types). The unresolved
base-XEX/TU3 identity/signature warning of this repository still applies: addresses describe the analysed image, not hardware parity.

Container, CRCs, chunk framing and the other component groups are in `research/SAVE_FORMAT.md` and `research/SAVE_PROFILE_AND_CONTAINER.md`
and are not repeated. Skater/CAC/statistics/dynamic objects/discovery: `research/SAVE_SKATER_TEAM_GRAPHICS.md`. This file is the spec for
the nine leaf chunks inside the group `710a6b95` plus the TU3 logic that reads and writes them.

Evidence base: 259 real `SKATER.P` files, all parsed (0 failures) and all with the same nine-leaf shape: 148 under
`...\logos\THE NEW WEBSITE\saves\*\SKATER.P` and 111 under `...\xbox modding\black box\**\SKATER.P`. They are NOT 259 independent careers:
most descend from a few shared base profiles (e.g. 207 saves carry identical board-sales buckets, 257 carry the identical team-brand bitset),
and two (`Vye Sharigan`, `vye scooby doo`) are fresh careers, which is the only evidence of the "new career" state (section 8). Every
"259/259" claim below was checked on all of them. Resolution of 64-bit ids used `private/mission-data/mission-data.sqlite` (14,319
collections) and `Attrib::hash64` (`attrib_hash64`, `assets/include/skate3/assets/attrib_vlt.hpp:39`).

## 0. The nine chunks at a glance

All are leaves of the group `710a6b95` (stored in this order; `Save` order = `Load` order = file order). Lengths are the stored `length`
field, which counts the 16-byte chunk header; the footprint is `16 + align4(length)`. Group `710a6b95` length in the sample save:
0xF8728 (its children sum; changes with the evaluator blob size).

| Tag | Chunk name (hashed) | Ver | Stored length | Save | Load | Content | Section |
|---|---|---|---|---|---|---|---|
| `3ebbfceb` | `Observatory::ActionData` | 0 | 3093 | `82C1BD10` | `82C1BDF8` | two lists of progression-action ids (pending / fired) | 3.1 |
| `cf5ea754` | `Observatory::ChallengeStatusData` | 3 | 69717 | `82C1CF98` | `82C1D260` | challenge activation, completion tiers, online-bonus flags, best scores, "new" flags | 3.2 |
| `cfa69f92` | `Observatory::RewardData` | 1 | 69 | `82C1DA68` | `82C1DB60` | board-sales buckets and cash | 3.3 |
| `51b2ebb6` | `cObservatoryStategraphEvaluator::Data` | 1 | 363 (155-byte blob: 188 in fresh careers) | `82C1BA88` | `82C1B910` | serialized Lua table of the progression stategraphs' shared variables | 3.6 |
| `a3bdd9cf` | `Progression::TeamData` | 8 | 942696 | `827CAFE0` | `827CB0E0` | team name, logo key, 5 members, 12 team-photo/poster textures | 4.1 |
| `8862c6f1` | `Progression::TeamBrandManagerData` | 0 | 89 | inline `827CE580` | `827C7770` | 512-bit unlocked team-brand asset bitset | 4.2 |
| `7d79549f` | `Progression::RewardTracker` | 0 | 805 | `827C5920` | `827C59F0` | pending reward-presentation state (all zero in every sample) | 5.1 |
| `039f1665` | `Progression::PlayerTimeManager` | 1 | 349 | inline `827CE580` | `827C5408` | play-time telemetry, 20 (seconds, sessions) pairs | 5.2 |
| `40dd4ce8` | `Progression::Data` | 2 | 293 | inline `827CE580` | inline `827CE7B0` | current world location (district key + locator name) | 5.3 |

Chunk tag = `h = 0xFFFFFFFF; for each byte c of the name: h = 33*h + c` (u32), over the string passed to the stream's StartChunk (section 1).
All nine tags and `ProgressionManager` = `710a6b95` were reproduced from the strings (R). Where the other agents' docs list these chunks as
"?", this file supplies the names (`save_components.cpp` rows for `0x710A6B95`).

What is NOT stored here (R, so nobody looks for it): skate.Parks (`SPARK_SKATER` files), replays/videos (`REPLY_SKATER`), photos (`CFOTO_SKATER`)
and their index files are separate save files (`research/SAVE_FORMAT.md`). The 40960- and 131072-byte blobs of `a3bdd9cf` are team-photo and
team-poster textures, not park or replay data. There is no separate "district unlocked", "sponsor progress", "magazine cover" or "video part"
storage: all of that is derived from the challenge status lists and the action lists (sections 3 and 6). Hall of Meat bail records, money
statistics and the stats tracker are in `StatsBackEnd` (`f20e404a`), not here.

## 1. Framework (R)

### 1.1 Registration, order, version gates

* `ProgressionManager` is created by ctor `827CC3B8` (called from `Sk8::Simulation::Workspace::InitWorkspace` `8285B780`, call at `8285BA98`).
  Its `IMemcardSavable` sub-object is `this+0x10` (vtable `82311840`) and is registered by `IMemcardSavable::RegisterForSave` `8251A150`
  with the name `"ProgressionManager"`, whose hash is the group tag `710a6b95`.
* `GenerateSaveData` `8251AC60` writes each registered savable as a group chunk (tag = its name hash, flag byte 1) and calls vtable slot +88
  = `SaveData` `827CE580`; slot +92 = `LoadData` `827CE7B0`. `SaveData` writes the nine children in the order of section 0 (inline for TeamBrand
  `Progression::TeamBrandManagerData`, PlayerTime, `Progression::Data`; otherwise through the per-class savers).
* Every loader asks for its chunk with `StartReadChunk(name, &version)` (`8251A6B8` hashes the name then calls slot +48 `8251A6F8`). That call
  **scans forward** from the current chunk (never backward), so a reader must consume the components in file order. It returns true when a
  chunk with that tag is found, and each loader additionally requires the exact version below; a missing chunk or other version leaves the
  object in its constructed/reset state (defaults in each section). `StartReadChunk` is bounded by the end of the whole save buffer, not by
  the group.

### 1.2 Tuple stream slots (the `IMemcardSavable` vtable, slot = byte offset)

| Write (Save) | Read (Load) | Meaning on disk |
|---|---|---|
| +8 StartChunk(name, ver) | +48 StartReadChunk(name, &ver) | chunk header (tag = hash33(name), version) |
| +12 EndChunk `8251A338` | - | width-0 tuple + one zero byte, pad to 4 |
| +16 WriteString(ptr, len) | +52 ReadString(buf, adv) | tuple of exactly `len` bytes copied raw (no NUL padding done) |
| +24 WriteInt | +60 ReadInt | 4-byte tuple, big-endian |
| +32 WriteBool | +72 ReadBool | 1-byte tuple |
| +36 WriteUInt64 | +64 ReadUInt64 | 8-byte tuple, big-endian |
| +40 WriteData(ptr, len) | +76 ReadDataPtr(&ptr, &len, adv) `8251A600` | tuple of exactly `len` raw bytes |

All read slots +52..+72 are one thunk (`8251A578`) onto `ReadHelper` `8251A580`, which copies **the tuple's own width** in bytes to the
destination. Consequently a typed read trusts the file's tuple width; the port must validate widths itself. A tuple is `u32 BE width` + bytes.
Integers are big-endian words; floats are IEEE binary32 big-endian (copied as raw 32-bit words).

### 1.3 `ProgressionManager` members that matter (R, from ctor `827CC3B8` and `Init` `827CCE98`)

| Offset | Member | Object size | Saved as |
|---|---|---|---|
| +0x40 | `mActionManager` (class `Observatory` action holder, vtbl `82322054`) | 48 | `3ebbfceb` |
| +0x44 | `mChallengeStatusManager` (vtbl `8232204C`, ctor `82C1CD60`) | 116 | `cf5ea754` |
| +0x48 | `mRewardManager` (vtbl `82322050`) | 32 | `cfa69f92` |
| +0x4C | `mEventSysStateChanger` | 116 | not saved |
| +0x50 | `mStateGraphEvaluator` (vtbl `8232203C`, ctor `82C1AAE0`; created in `Init` `827CCE98`, not in the ctor) | 736 | `51b2ebb6` |
| +0x54 | `mTeamManager` (ctor `827CB248`) | 904 | `a3bdd9cf` |
| +0x58 | `mTeamBrandManager` (ctor `827C6558`) | 11092 | `8862c6f1` (first 64 bytes only) |
| +0x5C | `mSkateWithManager` | 112 | not saved |
| +0x60 | `mRewardTracker` (ctor path `827C5B00`) | 132 | `7d79549f` |
| +0x64 | `mPlayerTimeManager` (vtbl `82311790`) | 240 | `039f1665` |
| +0x78 / +0x80 | u64 world-location key / char[256] location name | - | `40dd4ce8` |

`SaveData`/`LoadData` receive the savable pointer (`this+0x10`), so their `a1+0x30` is `this+0x40`, etc. New-career reset: `825F2C98`
(state 2) and `ProgressionManager::Init` `827CCE98` re-initialise every member.

Interface slots used below: `IActivityProgressionInterface` = vtable `82311794` (this+0): `+4` `827CEEC0` IsActive, `+8` `827CCF88`
IsEnabled (byte `this+58`), `+12` `827CEF50` IsCompleted, `+16` `827CEFC0` aux-list test, `+20` `827CEE70` ActivateChallenge,
`+24` `827CFAB8` HasPendingRewards. `IActivitySubController` = vtable `823117B0` (this+4): `+12` `827CCFA0` SetFlags, `+16` `827CD028` ClearFlags,
`+24` `827CD038` RunMainActivity, `+60` `827CDB10` CompleteChallenge (verified against `cChallengeAssetManager::RunMainActivity/CompleteChallenge`
`82DD4600/82DD4868`).

## 2. Ids: 64-bit collection keys

Every id in these chunks (challenge ids, action ids, location key, team logo key, reward ids) is the **64-bit Attrib collection key**
= `Attrib::hash64(name)` of the collection's name string. Verified: `hash64(name) == key` for all 14,319 collections in
`private/mission-data/mission-data.sqlite`. The same 64-bit key is used across classes: `film_univ_05` is simultaneously a
`challenge_local_data`, `challenge_global_data`, `challenges`, `challenge_objective`... and `progression_stategraph` collection.
So a port that names its missions the way the game data does (`film_univ_05`) can map an id to a mission with `attrib_hash64(name)`
and never needs a table; write-back is `attrib_hash64(mission_name)`.

Resolution in the 259 saves:

* Challenge ids (`cf5ea754`): 68 distinct ids do not exist in the base data export. 17 of them resolve by guessing the Maloof Money Cup DLC
  names (R, hash match): `ots_mmcn_01`, `ots_mmcn_02`, `photo_mmcn_01`, `photo_mmcn_02`, `street_mmcn_01`, `otl_mmcn_01`, `otl_mmcn_02`
  and the sub-activities `otl_mmcn_01_{gap_01,gap_02,simul_01,tag_01,accu_01}` / `otl_mmcn_02_{gap_01,gap_02,simul_01,tag_01,accu_01}`.
  The rest are further DLC/TU challenge collections whose banks are not in the export (NF). A port must keep unresolved ids verbatim.
* Action ids (`3ebbfceb`): 14 distinct unresolved; `mmcn_starting_action` resolves; 3 more "fired" and 10 "pending" ids are DLC actions (NF).
* Locations (`40dd4ce8`): the key is a `skatercollections` district key, not a locator key (section 5.3).

## 3. The Observatory data (the progression engine's state)

"Observatory" is the TU3 progression engine: ordered `progression_action` records with triggers, a Lua stategraph per action, the
challenge status table and the reward counters. The three data chunks and the Lua variable table are what persists.

### 3.1 `Observatory::ActionData` (`3ebbfceb` v0)

Tuples (R, `82C1BD10` / `82C1BDF8`), no counts, no per-list header: **256 tuples of width 8, then the terminator** (257 tuples).

| Tuples | Type | In memory (`mActionManager`, +0x40) | Meaning |
|---|---|---|---|
| 0..127 | u64 x128 | list "pending" at +4 (EASTL list: head `{next,prev,count@+12}`, node u64 at +8), file order = list order | ids of `progression_action` collections that were activated but whose triggers are not satisfied yet |
| 128..255 | u64 x128 | list "fired" at +20 (count @+28) | ids of **persistent** actions that already fired |

Zero-padded; a list longer than 128 is truncated on save. Load (`82C1BDF8`): both lists start empty; version must be 0; 128 + 128 reads,
non-zero ids appended in file order (push-back, **order preserved**). No chunk: both lists empty.

Meaning (R, code + data):

* The id is a collection key of class `progression_action` (class key `0x380FF1BE`, 204 collections, e.g. `starting_action`, `skateschool_complete_01`,
  `ftl_univ_02_complete`, `own_all_achievement_complete`, `branding_level_10_complete`). Each has `Name`, a `Bool` field `0x5187B15D`
  ("persistent": its fired state is saved), a `StateGraph` ref (`progression_stategraph`, the Lua handler that runs when it fires, attribute low32
  `0x3A6F893C`) and a list of `Observatory::tObservatoryTrigger` records (field `0xEFEFD7DB`), 24 bytes each: `u32 kind, u32 pad, u64 target, u64 value`.
* `ActivateAction(id)` (`82C1BF50`, Lua `Actions.ActivateAction(name)` `827D05E8`, id = `hash64(name)`): if the id is not already pending and its
  triggers are not satisfied right now (`82C1CA48` = 0) it is added to the pending list (front insertion). If they are satisfied, `82C1CA48` has
  already fired it.
* Firing (`82C1CA48` returned 1): if the persistent flag is set the id is appended to the fired list; the action's stategraph key is queued on
  the evaluator (`ActionManager+44` -> `82C1AF88`), which runs the Lua handler (activating challenges, granting unlocks, teleports).
* Re-evaluation is event driven: `82C1C2A0` after board sales change (actions that have a kind 0 trigger), `82C1C498` after cash changes (kinds 4/5),
  `82C1C698(challenge)` after a challenge completion (kinds 1 and 2 that mention it), and `82C1C178` re-evaluates every pending action. Satisfied
  ones are removed from the pending list (`82C1DCE0`).
* Career start / load: `SetFlags(flags & 4)` (`827CCFA0`) runs `827CEA60`, which re-activates every persistent action that is not in the fired list,
  then `82C1C178` and sets the byte `this+0x35` (pending-reward flag) from the RewardTracker. That is why the pending list of a fresh career already holds
  25 actions and `starting_action` is the only entry of the fired list. Who calls `SetFlags(4)` after a load is NF (I: the career-load flow).

Trigger kinds (R, `82C1CA48`; all triggers of an action must hold, evaluation stops at the first failure; an unknown kind > 5 is vacuously true):

| kind | Condition | Data it reads |
|---|---|---|
| 0 | RewardData tuples 0+1+2+3 `>= value` (total board sales) | section 3.3 |
| 1 | number of challenges with status != absent in `progression_group` `target` is `>= value` | section 3.2 |
| 2 | challenge `target` has status != absent (completed at any tier) | section 3.2 |
| 3 | never satisfied by evaluation (fired explicitly by script) | - |
| 4 | RewardData tuple 5 `>= value` (lifetime cash) | 3.3 |
| 5 | RewardData tuple 4 `>= value` (cash balance), e.g. `branding_level_10_complete` needs 250000 | 3.3 |

Consumers: the progression stategraph runtime (not ported); the port's `missions::CareerProgression` already models one-shot completion actions
(`Snapshot::actions` ~ pending, `Snapshot::fired` ~ fired).

Data (259/259): pending count 1..25 (mean 16.4), fired count 1..5 (mean 5.0), no id in both. `starting_action` is in the fired list of all 259;
`branding_level_10_complete` is pending in 257. Achievement-style actions (`*_achievement_complete`, 18 names) are pending in every save that did
not complete them. Fresh careers: 25 pending (all 18 `*_achievement_complete`, `1up_bbpk_01_complete`, `otl_bbx_01_complete`, `ftl_univ_02_complete`,
`skateschool_unlock_intermediate`, `skateschool_complete_{basic,all,01}`), fired = `[starting_action]`.

### 3.2 `Observatory::ChallengeStatusData` (`cf5ea754` v3)

Layout confirmed against `assets/src/native_challenge_status_save.cpp` (byte-exact on all 259 saves; stored length 69717, footprint 69736).

| Tuple(s) | Type | Content | In memory (`mChallengeStatusManager`, +0x44) |
|---|---|---|---|
| 0 | u32 = 512 | count | |
| 1..512 | u64 | **active** ids | list at +4 |
| 513 | u32 = 2 | number of tier lists | |
| 514 | u32 = 1024 | count | |
| 515..1538 | u64 | **tier 0** completed ids | list at +20 |
| 1539 | u32 = 1024 | count | |
| 1540..2563 | u64 | **tier 1** completed ids | list at +36 |
| 2564 | u32 = 1024 | count | |
| 2565..3588 | u64 | **aux** ids | list at +52 |
| 3589 | u32 = 4 | value width marker (the loader requires 4) | |
| 3590 | u32 = 1024 | score count | |
| 3591..5638 | 1024 x (u64 key, 4-byte raw) | **best scores**: id and IEEE binary32 BE | `eastl::map<u64,float>` header at +72 (begin +76, root +80, count +88), node key u64 at +16, value f32 at +24 |
| 5639 | u32 = 512 | count | |
| 5640..6151 | u64 | **unseen** ("new") ids | list at +96 |
| 6152 | width 0 + 1 byte | terminator | back pointer to the ActionManager at +112 (not saved) |

Writers always emit the full counts (512/1024) with zero padding at the end; lists longer than the cap are truncated; the score map is written in
ascending key order (in-order traversal; true in 259/259), zero entries trailing with zero value bytes (259/259).

Load (`82C1D260`, R): resets the object (`82C1CF20`), requires the version to be exactly 3, and for each list reads the count, then
`min(count, cap)` ids, **skipping zero ids**. **Every list is loaded with front insertion (`push_front`), so a load reverses its order and the next
save writes it reversed again** (R in the code: the node is linked before `head.next`; consistent with the two fresh careers, whose `active`
and `unseen` lists are mirror images of each other). Only the ActionData lists keep file order. The score map is read as key (ReadUInt64) then a
4-byte `ReadDataPtr`; entries with key 0 are dropped; the marker tuple must equal 4 or the whole score section is skipped. Because the loader
stops reading at the cap, a file whose count exceeds the cap would desynchronise the following tuples: a writer must emit exactly 512/1024.
No chunk or wrong version: all lists empty (nothing active, nothing completed).

Semantics of the lists (R for the code, I where noted):

* **active** (+4): the challenge was activated and can be taken. Added by `ActivateChallenge` `82C1D7D0` (Lua `ChallengeStatus.ActivateChallenge`,
  interface slot `827CEE70`) only when absent from the list and, additionally, the challenge has no status yet (`82C1D988` returns 2) or `force`
  is set; the same call adds it to **unseen**. `CompleteChallenge`'s recorder `82C1D878` always removes it. Scripts re-activate repeatable
  challenges with `force` (all `ots_*` stay active after being owned; 4329 id occurrences are in both active and tier 1). Query `827CEEC0` returns
  true for everything when progression is disabled. Includes `tele_*` (teleport/district-transition "challenges", e.g. `tele_school_to_world`,
  `tele_dwtn_to_dwtnskpk`, `tele_world_to_stadium`) and `tut_*`. District access is therefore expressed here.
* **tier 0** (+20) / **tier 1** (+36): completion level. `82C1D878(status, id, tier, aux)`: absent -> prepended to list `tier`, then the
  ActionManager is notified (`82C1C698`); present at a lower tier -> moved up; same or higher -> unchanged; in all cases the id is removed from
  **active**. `82C1D988` returns 0 / 1 / 2 (= absent). The tier is `result == 2` from `CompleteChallenge` `827CDB10` (`result == 0` records
  nothing; progression disabled or flag `0x10` set -> nothing). Tier 0 and tier 1 never share an id (0 overlaps in 259 saves). In the data, tier 1
  holds the "won/owned" kinds - all `ots_*` (Own the Spot), `race_*`, `hom_*` (Hall of Meat), and the higher completions of `film_*`/`photo_*`
  (mixed lists: `film_dwtn_01` is tier 0 in 232 saves and tier 1 in 25) - while `otl_*` (Own the Lot and its `gap/simul/tag/list/accu`
  sub-activities), `tut_*`, `street_*`, `vert_*`, `ftl_*`, `1up_*`, `demo_*` are tier 0. The reward arithmetic differs per tier (3.4). The names
  "Amateur/Pro" are not recovered for this value (I).
* **aux** (+52): added by `82C1D878` when its fourth argument is non-zero, which `827CDB10` computes with `82743FC0` (I: "online account
  eligible": a Plasma system value is non-zero and its state equals 11). `827CDDD8` uses the same flag to pay the one-time **online bonus board sales**
  (challenge attribute `0x1FDAE87C`) only for ids not yet in the list. Every aux id is also in tier 0 or tier 1 (259/259). Meaning: "online
  bonus already paid" (I).
* **unseen** (+96): the "NEW" marker: added by `ActivateChallenge`, removed by `RunMainActivity` `827CD038` (also removes the online free-skate
  counterpart id) when the player actually starts the challenge. Fresh careers: the same 9 ids as active.
* **scores** (+72): best result per challenge, **key = full `hash64(name)`** (confirmed by the `cmpld` against a 64-bit register in Lua
  `GetHighScore` `827D0F98`; `SetHighScore` `827D1108`), value binary32. Content in the data: `otl_*` sub-activities: best time in seconds (18,822
  entries, 5.1..299.4, never integral); `race_*`: best time in seconds (2,590, 28..96); `ots_*`: best score in points (2,741, integral, 861 up to
  24.8 million); 7,017 further entries belong to the DLC ids. No NaN, negative or zero value in 31,170 entries.

Consumers: the signup/map (`IsActive`, `IsCompleted` are `cChallengeSignUpManager` prerequisites via `ActivityUtils::EvaluateActivitiesForPrereqs`
`82BD2668`), the Observatory evaluator (kinds 1 and 2), the Lua `ChallengeStatus` module (`ActivateChallenge`, `IsChallengeActive`,
`IsChallengePassed`, `GetChallengeCompletionLevel` `827D0DE0`, `GetHighScore`, `SetHighScore`), the front-end challenge lists and the stat/achievement
code. After a completion `827CDB10` also grants the achievement `0xBBCD8FC1` once the tier-1 list holds 80 or more ids.

Data (259/259): active 9..71, tier 0 0..281, tier 1 0..93, aux 0..138, scores 0..168, unseen 9..74 (all far below the caps). No duplicate id inside
any list. Tele/tutorial ids: `tele_school_to_world`, `tele_sksc_01..04` in all 259; `tut_sksc_*` and `tut_skpk_*` completed in 257.

### 3.3 `Observatory::RewardData` (`cfa69f92` v1)

Six u32 (R, `82C1DA68` / `82C1DB60`). Load: only if the chunk exists with version 1 (otherwise the constructed zeros stay).

| Tuple | In memory (`mRewardManager`, +0x48) | Meaning (R from the mutators) |
|---|---|---|
| 0 | `+4` | board sales earned from **first completions** (reward block `0xBB024AB8`, scalar 1). Added in `827CDDD8`. |
| 1 | `+8` | board sales from the **tier-1 upgrade** reward block (`0x88712759`, scalar 1) |
| 2 | `+12` | board sales: the online bonus attribute `0x1FDAE87C` (once per aux id) **and** online royalty board sales (`AwardBoardSales(0, n)` from the "PlayersContentViewedCookie"/`NewRoyaltyDownloads` response handler `826FD028`) |
| 3 | `+16` | board sales as reported by the online profile (set, not added, by the profile-fetch handlers `825F23B0` / `826EFD70`, value from the server response) |
| 4 | `+20` | **cash balance** (`AwardCash` `827CED48` adds to +20 and +24; `RemoveCash` `827CEE00` subtracts from +20 only, floor 0; called by the shop `FrontEndState_Receipt::OnMenuSelect` `82604EA8`) |
| 5 | `+24` | **lifetime cash earned** |

Each mutator then calls the matching Observatory re-evaluation (`82C1C2A0` for board sales, `82C1C498` for cash), and `AwardCash` publishes the
balance to stat 62 through `dword_83067094`. Lua `Rewards.AwardBoardSales(n)` `827D1328` (adds to tuple 0), `AwardCash` `827D1210`, `RemoveCash` `827D12C0`.
Total board sales = tuples 0+1+2+3: it is the quantity compared by trigger kind 0 and, at load, by six achievements (`827CE7B0` tail): totals
>= 15000, 50000, 100000, 300000, 600000, 1000000 call `GrantAchievement` with the u32 keys `0xD774CD29, 0xFFB0179B, 0x25008F04, 0x4422F4DC,
0xE85B6FF9, 0x65ED925D` (class key `0x80F727B9`; the achievement names are NF).

Validation on the data (259/259): tuple 4 equals tuple 5 in all saves, and **tuple 4 equals the sum of reward-block scalar 0 over the completed
challenges** (tier 0 + tier 1 first-completion block, plus the tier-1 block for tier-1 ids) in 259/259 saves, using
`private/mission-data/challenge-rewards.json` (so scalar 0 is cash and no purchase was ever made). Tuple 0 is 1.22..1.25 x the base-data sum of
scalar 1 over the same ids: the missing ~22% corresponds to the 46..62 DLC ids whose reward blocks are not in the export (I).
Values: tuple 0 med 1,888,500 (6 distinct), tuple 1 med 117,191, tuple 2 med 39,063, tuple 3 up to 98,784,790 (139 distinct; 138,130 and 14,980 in the two
fresh careers, i.e. it is the online profile value), tuples 4/5 = 26,875 (3 distinct). Sum of 0..3 never exceeds u32.

### 3.4 What one challenge completion changes (R, `CompleteChallenge` `827CDB10`, `827CDDD8`)

Input: activity, `result` (0 none, 1, 2). Steps: (1) disabled / flag `0x10` (word `this+0x30`) / `result == 0` -> only sets byte `this+0x37`, calls `827CFC58` and clears the TeamBrand scoped bits;
(2) `827CDDD8(activity, result, online)`: status = `82C1D988(id)`; if absent, take reward block A (`0xBB024AB8`): `scalar0` cash, `scalar1` board
sales, a list of unlock refspecs (each added to the ActionManager list 2 and passed to the unlock manager `82503BD8`); if `result == 2` and
status != 1, take reward block B (`0x88712759`) the same way; online bonus (3.2 aux). Then RewardTracker transient accumulators, `AwardCash(cashA+cashB)`,
`RewardData[0] += A.scalar1`, `[1] += B.scalar1`, `[2] += bonus`, re-evaluate cash/board-sales actions, post the net event and the
`OnSkaterCompletedChallenge` HTTP request; (3) `82C1D878` records the tier, moves the lists and notifies the ActionManager; (4) the saved location
(`Progression::Data`) is replaced by the challenge's `WorldLocation` + `Location` name when allowed (5.3), sets dirty byte `this+0x34`; (5) achievement
checks (tier-1 count >= 80); (6) `827C7550` clears the challenge-scoped team-brand bits (4.2).

### 3.5 Where the brief's categories live (R)

| Brief item | Where |
|---|---|
| completed challenges | `cf5ea754` tier 0 / tier 1 |
| Own the Spot | `ots_*` ids in tier 1 and `ots_*` in scores (points); ownership is not a separate record |
| Own the Lot | `otl_*` (parent and `gap/simul/tag/list/accu` sub-activities) in tier 0, scores = best times |
| Hall of Meat | `hom_*` ids in tier 1 (the bail records are in `StatsBackEnd`) |
| races | `race_*` tier 1 + best times |
| sponsor progress / board sales | `cfa69f92` buckets; sponsor/group progress is computed (trigger kind 1 counts completed ids of a `progression_group`) |
| money | `cfa69f92` tuples 4/5 |
| magazine covers, video parts | no storage: derived from film/photo challenge ids and the `coverage_achievement_complete` etc. actions |
| district / map progress | `tele_*` ids in the active list, `Progression::Data` (current location), `Sk8ChallengeSystem` discovery (sibling doc) |
| unlock-triggering progression | fired/pending action lists + unlock refspecs in the reward blocks; the unlocks themselves are in `UnlockablesBackEnd` `dc90b828` |

### 3.6 `cObservatoryStategraphEvaluator::Data` (`51b2ebb6` v1)

R (fork-verified on code and 259/259 re-encoded byte-exactly). Save `82C1BA88`, load `82C1B910`.

| Tuple | Type | Content |
|---|---|---|
| 0 | u32 | byte length N of the table blob |
| 1 | N bytes | serialized Lua table (`LuaBindUtil::SerializeTable` `82D9FAF0`, read by `DeserializeTable` `82DA0138`) |
| 2 | terminator | |

Save flow: `GlobalVarsBuilder` (evaluator[6], ctor `82D045C0`) serializes the Lua registry table `SharedVarsTable_0x%016I64x` (id = global
`830C6078`) when its dirty flag (builder+0xC) is 1 (otherwise the bytes loaded earlier are re-emitted; I). Load: version must be 1; `size != 0` -> deserialize into the registry; chunk missing or size 0 ->
empty table; Lua `_G.InitVars(table, name, value)` (`827CF370`) then sets defaults. This table is the **5th argument ("SharedVars")** of every
Observatory stategraph handler (`data/db/progressionbanks/main`).

Table grammar: `table := entry* 0x00`, `entry := key value`; header byte = `(lua_type << 4) | 1 | (isKey ? 2 : 0) | (compact ? 4 : 0) |
(boolTrue ? 8 : 0)`; types 1 bool (no payload), 2 lightuserdata (u32), 3 number (compact -> int8 if integral in -128..127, else f32 BE), 4 string
(raw, NUL-terminated), 5 table (nested, ends with 0x00), 6 function (u32 len + `lua_dump`), 7 userdata (u8 len, bytes, u32 FNV-1-32 of the metatable
`metatablename` field). A key made only of `[A-Za-z_]` and shorter when packed is "compact": `PackIdentifier` `82D9F980` = 5-bit codes LSB first,
`1..26` = a..z, `27` = `_`, an upper-case letter = code `28` then the raw letter, `0` ends; bytes emitted low-first, last partial byte flushed. Keys
containing digits and all string values are raw. Key order is Lua's iteration order (25 distinct orders in the samples); the loader is
order-insensitive. The game never emits userdata/function/lightuserdata here (`allowUserData = 0`).

Content in all 259 saves (only boolean values): nine base flags `CompletedFirstPhoto`, `CompletedDIYTutorial`, `CompletedFirstFilm`,
`CompletedAdvSchool`, `CompletedFirstFTL`, `CompletedSecondFTL`, `CompletedIntSchool`, `CompletedBasicSchool`, `CompletedMovingTutorial` (257 saves: all true,
330-byte blob; the two fresh careers: all false, 155 bytes) and seven DLC keys in 257 saves: `Completed_photo_mmcn_01` true, `Completed_ots_mmcn_01/02`,
`Completed_otl_mmcn_01/02`, `Completed_street_mmcn_01`, `Completed_photo_mmcn_02` false. Owners (R from `progression.json` and its bytecode):
`starting_stategraph/initial` sets all nine false and activates the skate-school chain; `photo_univ_08/initial` sets `CompletedFirstPhoto`;
`tut_sksc_basic_stategraph/prompt_skateschool_exit/hudyes` reads the flags in the order FirstFTL -> `ftl_univ_02`, FirstPhoto -> `photo_univ_08`,
FirstFilm -> `film_univ_05`, SecondFTL -> `ftl_univ_03`, MovingTutorial -> `film_univ_09`, DIYTutorial -> `film_skpk_univ_01` to choose the next
challenge. The other flags are set the same way by the graphs of their own actions (`skateschool_complete_basic / _intermediate / _advanced`, `ftl_univ_03`, `film_univ_09`, `film_skpk_univ_01`, the packs' `*_mmcn_*`).

## 4. Team data

### 4.1 `Progression::TeamData` (`a3bdd9cf` v8, stored length 942696)

R; fork-verified on code and re-encoded byte-exactly in 259/259. Save `827CAFE0(TeamManager+8, stream)`, load `827CB0E0` (runs only when the chunk
version is 8), per-slot save/load `827CBE18` / `827CBEC8`. `T = TeamManager+8`.

| Tuple | Width | Field | In memory (relative to T) | Meaning |
|---|---|---|---|---|
| 0 | 17 | team name | `char[17]` at +856 | NUL-terminated; bytes after the NUL are uninitialised and are written raw |
| 1 | 8 | logo key | u64 at +880 | collection key of class `challenge_team_logos` (class key `hash64("challenge_team_logos") = 0x6CBE732C8A2F0FF8`) |
| 2..11 | 17, 1 (x5) | member i name, member i active | member i at +8+44i: `u8 active` at +4, `char name[17]` at +5 | 5 members: 0 = the player, 1..4 = teammates |
| 12..71 | 4,4,4,4,N (x12) | slot k: width, height, format, mip levels, texture bytes | slot k at +232+52k | see below |
| 72 | 0 | terminator | | |

Load: the name goes through `Snprintf("%s", 17)` (tail garbage discarded) then `827C7330` posts `cMsgPresTeamBrandName` (0xF58709E1); the logo key
goes through `827CAF48`: a key that does not exist in class `challenge_team_logos` is replaced by the default `0xD7EDBD362D7D2152` ("default") and
`827C6F18` posts `cMsgPresTeamBrandLogo` (0xEE45ABF1). Each slot reads its four ints, then `ReadDataPtr`; the bytes are copied only if the saved size
equals the runtime allocation (+24); otherwise width, height and +8 are zeroed and the slot counts as unused. A slot is "in use" when width and
height are both non-zero.

Slot geometry (R, ctor `827CBA20`): slots 0,2,4,6,8 = 128x256 DXT1 (format 0x1A200152, Xbox tiled addressing, 8 mips, 40960 bytes) = per-member
"team photo card"; slots 1,3,5,7,9 = 128x256 linear A8R8G8B8 (format 0x18280086, big-endian ARGB words, 1 mip, 131072 bytes) = the raw portrait for
the front-end Team Management pages (`FrontEndState_TeamManagement_Profile_%d.Texture`); slot 10 = 128x256 DXT1 tall poster (6 mips in every save),
slot 11 = 256x128 DXT1 wide poster. The format names are the XDK D3DFORMAT values (I); decoding real data confirmed the layouts (cards show
portrait + member name + logo strip; posters show the team logo). The fill path is R: message `cMsgSimSkaterPhotoComplete` -> TeamManager handler
`827CB700`; asset tag `0xFEEDDEE1` selects slot `2*member + (0 DXT1 | 1 ARGB)`, `0xFEEDDEE2` selects slot `10 + (0 tall | 1 wide)`, copy `827CBC80`;
request senders `827CB3B8` (photos) and `827CB598` (posters). The render-thread capture itself is NF.

Defaults (ctor `827CB248`): empty name, logo `0xD7EDBD362D7D2152`, members named "Teammate" inactive, slots with width = height = 0. New-career reset
`827CACF8` picks a random predefined logo leaf, a placeholder name and activates member 0 only (the front end then writes the localised
"New Team").

Consumers (R): `GetNumActiveMembers` `827CAEE8` (about 30 callers: challenge team selection, `TeamManagement` Apt bindings `825C3xxx`, front-end
team pages `82640EB0` / `82641118`), Lua `UnlockTeammate` `82839A80` (activates member n and sets brand bit `0x401..0x404`; the calling script is NF),
team name/logo editing flows (`826521E0`, `826524B8`, `826407E0`), team-photo upload (`8264FE18`).

Data: 257 saves have all 12 slots populated; 2 early-career saves have slots 2..9 empty and members 1..4 inactive (name "New Team", logo
`logo_mongo`). Logo keys seen (resolved): `logo_team_red_8` 55, `logo_monkey` 42, `default` 33, `logo_mongo` 33, `logo_ug_0..3` 67 (user-generated textures
from the CAC cache, not from this chunk), `logo_team_blue_N`, `logo_crown`, a few others. Only 989 of 3108 slot blobs are unique. Name tails contain stale bytes
(all 259), so a byte-exact writer keeps the raw 17 bytes.

### 4.2 `Progression::TeamBrandManagerData` (`8862c6f1` v0)

Exactly one tuple of **width 64**, then the terminator (stored length 89). TeamBrandManager `+0..+63` (R).

* Meaning: a 512-bit "team brand asset unlocked" bitset; bit n = `byte[n >> 3] & (1 << (n & 7))`. `n` is the `BitIndex` attribute
  (`0xD476D3AB`) of a collection of class `challenge_team_brand` (82 collections, 38 distinct bits). An asset is drawn if its Bool `0x547BECD6`
  ("always visible") is set or its bit is set (`827C9BE8`).
* Writers: Lua `TeamBrand.UnlockTier("<asset name>")` `827D0140` (35 compiled handlers), `UnlockTeammate`, and `827C7550(TBM, activity, flag)` for
  challenge-scoped assets (set by RunMainActivity `827CD038` with flag 0, cleared by `CompleteChallenge` `827CDB10` with flag 1; I: shown while a
  challenge runs).
* Load `827C7770`: zero the 64 bytes; copy only if the chunk version is 0 and `ReadDataPtr` returns a non-null pointer of size exactly 64; always set
  the dirty byte `+11080`. Next frame `825523E0` posts `cMsgPresTeamBrandUnlock` (0xEAE34655) with the bitset to the render port. Missing chunk: all zero.
* Bits: 0 default; 100..104 `challenge_photo_anyw_01/11/21/31/41`; 200 `0200_logos`, 202 `logo_unlock_always`, 203 `logo_skate_park`; 204..223 logo,
  poster_tall, poster_wide of level_01..20 (bit = 203 + level); 300..303 challenge images; 400 player team photo, 401..404 teammate photos 1..4.
* Data: 257 saves identical: bits {100..104, 204..212, 214..223, 400..404}; bit 213 (level_10) clear (matches the pending
  `branding_level_10_complete`); the two fresh careers are all zero.

## 5. Small progression components

### 5.1 `Progression::RewardTracker` (`7d79549f` v0, stored length 805)

| Tuple | Type | In memory (+0x60) | Meaning |
|---|---|---|---|
| 0 | u32 | `+4` | counter used as "items already consumed" by the reward-speech picker `827CD728` (I) |
| 1 | u32 | `+24` | non-zero -> front-end `PushState(66)` (I) |
| 2..65 | u64 x64 | list at `+8` (count `+16`), zero-padded | ids of VLT class `0x8551C7C1` (reward speeches: speaker attribute `0x02F83230`, speech id `0xBED89D19`) |
| 66 | terminator | | |

Load `827C59F0`: zero both ints, re-init the other lists/accumulators (`827C5B00`), then if version 0: two ReadInt, 64 ReadUInt64 appended when non-zero.
Consumers (R): `827CD150` / `82650738`: a non-empty list raises event `7949DAC1` + front-end `PushState(65)`; else non-zero +24 -> `PushState(66)`; else it resets;
`827CD3C8` plays each id through `AudioSystem::PlayMissionSpeech`; `827CCFA0` copies "any of the three non-zero" into `this+0x35`. Not saved (transient): the
+28/+44 lists and the five accumulators at +60..+76 that `827CDDD8` fills for the results screen. I: the saved part is the pending-popup state; the producers
of +4/+24 and of the saved list are NF (every writer found is a reset). **All 259 saves: both ints 0 and all 64 ids 0.** Safe to write zeros or keep the bytes.

### 5.2 `Progression::PlayerTimeManager` (`039f1665` v1, stored length 349)

41 tuples of width 4, then the terminator: tuple 0 = count (always 20; the reader clamps to 20); then for i = 0..19: tuple `1+2i` = `seconds`,
tuple `2+2i` = `entered` (object `+8+8i` / `+12+8i`). Load `827C5408`: zero all pairs (even if the chunk is absent), read `min(count, 20)` pairs, then
`pair[0].entered++` and `pair[1].entered++` (one session per load), start a stopwatch. Update `827C51E0` (per frame, `82861D00`): `pair[0].seconds` = total
real seconds, `pair[1].seconds` = total simulation-tick seconds, `pair[A]`, `pair[B]`, `pair[C]` get the elapsed time; a category change increments
`entered` and is undone if it lasted under 5 s (`827C5390`). Category A (slots 2..11, selected by `827C5578`) partitions the total time
(sum/total = 1.000 in 259/259): 2/3 career, 4 free skate, 5..8 online, 9..11 a flagged challenge type (I names); B (slots 12..15, `827C56F0`) is the
front-end/pause state; C (slots 16..19) is the music mode 0..3 (weak I: the IDA layout puts the field at +176, the code reads +180). Consumer: telemetry only
("PlayerTimeInfo" `8225A334`, session report `82861FE8`); no gameplay reader found. Data: `pair[0].entered == pair[1].entered` in 259/259; real total median
134,298 s (37 h), range 885..3,195,814 s; sessions 4..1207.

### 5.3 `Progression::Data` (`40dd4ce8` v2, stored length 293)

| Tuple | Width | Content |
|---|---|---|
| 0 | 8 | u64 world-location key (this+0x78) |
| 1 | 256 | location name buffer (this+0x80), copied raw |
| 2 | 0 | terminator |

Load (inside `827CE7B0`): only if the chunk is present and version 2: key -> +0x78, buffer -> +0x80, then the key is copied to `sGameInfo` (`830B7AE8`) `+0x30` and
the C string (up to the first NUL) to `+0x40` = the "current world location", consumed by the world-load state `8271BF50`,
`TeleportLocalToWorldLocation` `828646E0`, `82708D00`. Written after a challenge pass by `827CDB10` (key = challenge `WorldLocation`, name = `Location`'s
`LocationName`) when the unlockable-location manager is idle, `82511168(key) == 0`, the name exists and the challenge is not a plasma one. Default: VLT `fe_locations`
(exact value NF); fresh careers store `ftl_univ_02_challengelocator_01`.

Key = a `skatercollections` district: `CB473E68A2EAFABA` University (222 saves), `A8B1F47090679026` Industrial (25), `4773016A41B2E05E` Downtown (12).
Names seen: `Z_UniversityMegaPark` 156, `freeskate_university_megapark` 21, `ots_univ_10_challengelocator_01` 17, `Z_UN_CampusStart` 13, `Z_Ind_Spillway_Bottom` 18,
`photo_dwtn_07_challengeLocator_01` 12, ... **The 256-byte buffer is not zero-padded**: 229 of 259 carry stale bytes after the first NUL (e.g. `Z_UN_CampusStart\0ity_megapark\0`).
Keep the 256 bytes verbatim; the semantic string is up to the first NUL.

## 6. Port design

The existing infrastructure (`memcard_save.hpp` lossless container, `save_components.hpp` codec table, `save_hooks.hpp` hooks that receive a parsed struct, the
`native_challenge_status_save` codec) is the right place. Suggested rows for `save_component_table()` (names for the `0x710A6B95` rows that are "?" today):

| Tag | Name | Suggested status |
|---|---|---|
| `3ebbfceb` | `Observatory::ActionData (pending/fired progression actions)` | hooked |
| `cf5ea754` | `Observatory::ChallengeStatusData (challenges)` | hooked (exists) |
| `cfa69f92` | `Observatory::RewardData (board sales buckets, cash)` | hooked |
| `51b2ebb6` | `cObservatoryStategraphEvaluator::Data (Lua SharedVars table)` | typed |
| `a3bdd9cf` | `Progression::TeamData (team name, logo, members, photo/poster textures)` | typed + hooked |
| `8862c6f1` | `Progression::TeamBrandManagerData (512-bit unlocked brand assets)` | typed |
| `7d79549f` | `Progression::RewardTracker (pending reward presentation)` | typed |
| `039f1665` | `Progression::PlayerTimeManager (play-time telemetry)` | typed |
| `40dd4ce8` | `Progression::Data (current world location)` | typed + hooked |

### 6.1 Structs (codec = tuple order of sections 3-5; decode then encode must reproduce the leaf)

```cpp
namespace skate3::assets {
struct ObservatoryActionData {                       // 3ebbfceb v0: 256 u64 tuples, no counts
    std::array<std::uint64_t, 128> pending{};        // ActionManager+4 list, file order
    std::array<std::uint64_t, 128> fired{};          // ActionManager+20 list
};
// cf5ea754 v3: keep NativeChallengeStatusChunk. Native names for its members:
//   initial_ids = ACTIVE, status_ids[0] = TIER 0, status_ids[1] = TIER 1, auxiliary_ids = ONLINE-BONUS-PAID,
//   trailing_ids = UNSEEN ("new"), scores[i].value_bits = binary32 BE (best time seconds / best score points).
struct RewardData {                                  // cfa69f92 v1: six u32 tuples
    std::uint32_t board_sales_first_completion = 0;  // +4
    std::uint32_t board_sales_tier1_upgrade = 0;     // +8
    std::uint32_t board_sales_bonus_and_royalty = 0; // +12
    std::uint32_t board_sales_online_profile = 0;    // +16 (set by the server response)
    std::uint32_t cash = 0;                          // +20 balance
    std::uint32_t lifetime_cash = 0;                 // +24
    std::uint64_t total_board_sales() const { return std::uint64_t(board_sales_first_completion) + board_sales_tier1_upgrade + board_sales_bonus_and_royalty + board_sales_online_profile; }
};
struct StategraphSharedVars {                        // 51b2ebb6 v1: u32 N + N-byte Lua table blob
    std::vector<std::uint8_t> raw;                   // re-emitted verbatim unless edited
    std::optional<bool> flag(std::string_view name) const;   // e.g. "CompletedFirstFTL"
    void set_flag(std::string_view name, bool value);        // re-encodes (grammar in 3.6)
};
struct TeamTextureSlot { std::uint32_t width = 0, height = 0, format = 0, mip_levels = 0; std::vector<std::uint8_t> bytes; }; // 40960 or 131072
struct TeamMember { std::array<std::uint8_t, 17> name{}; std::uint8_t active = 0; };  // raw 17 bytes incl. tail
struct TeamData {                                    // a3bdd9cf v8
    std::array<std::uint8_t, 17> name{}; std::uint64_t logo_key = 0xD7EDBD362D7D2152ull;
    std::array<TeamMember, 5> members{}; std::array<TeamTextureSlot, 12> slots{};
};
struct TeamBrandUnlocks { std::array<std::uint8_t, 64> bits{}; bool test(unsigned n) const; void set(unsigned n); void clear(unsigned n); }; // 8862c6f1
struct RewardTrackerData { std::uint32_t consumed = 0, pending_b = 0; std::array<std::uint64_t, 64> reward_speech_ids{}; };       // 7d79549f
struct PlayerTimePair { std::uint32_t seconds = 0, entered = 0; };
struct PlayerTimeData { std::array<PlayerTimePair, 20> pair{}; };                                                                // 039f1665
struct ProgressionLocationData { std::uint64_t world_location_key = 0; std::array<std::uint8_t, 256> name{}; std::string_view c_name() const; }; // 40dd4ce8
}
```

Codec rules for byte-exact round trips: counts are fixed (never shrink a list; pad with zeros), keep raw `name` tails (TeamData names, location buffer), keep the
Lua blob and the texture bytes verbatim unless the owning system edits them, never reorder chunks, write the versions of section 0.

### 6.2 Hooks (follow `save_hooks.hpp`: called once per profile load on the main thread, the hook body for a system the port lacks stays empty)

```cpp
namespace skate3::assets::save_hooks {
void on_observatory_actions(const ObservatoryActionData&);      // 3ebbfceb
void on_challenge_status(const NativeChallengeStatusChunk&);    // cf5ea754 (exists)
void on_career_rewards(const RewardData&);                      // cfa69f92
void on_stategraph_shared_vars(const StategraphSharedVars&);    // 51b2ebb6
void on_team_data(const TeamData&);                             // a3bdd9cf
void on_team_brand_unlocks(const TeamBrandUnlocks&);            // 8862c6f1
void on_reward_tracker(const RewardTrackerData&);               // 7d79549f
void on_player_time(const PlayerTimeData&);                     // 039f1665
void on_progression_location(const ProgressionLocationData&);   // 40dd4ce8
}
```

Domain-level functions the hooks call (each has a matching `collect_*` that rebuilds the struct from live state for the write-back):

| Function | Called with | What TU3 does with it (and what the port must do) |
|---|---|---|
| `apply_career_challenge_state(const ChallengeStateView&)` | active (reverse of file order), tier 0, tier 1, aux, unseen, scores, as names + raw ids | `82C1D260` rebuilds the five lists (front insertion) and the score map; the port maps each id to a mission with `attrib_hash64(name)` over its catalog and feeds `missions::CareerProgression::restore` (`available` <- active, `completed` <- tier 0 + tier 1); ids it cannot resolve are carried through unchanged |
| `apply_career_actions(const ObservatoryActionData&)` | pending, fired | TU3 restores both lists in file order and, on `SetFlags(4)`, re-activates every persistent `progression_action` not in `fired` (`827CEA60`) and re-evaluates pending (`82C1C178`); port: `Snapshot::actions` <- pending, `Snapshot::fired` <- fired; run the kind 0..5 evaluator of 3.1 before relying on them |
| `apply_career_board_sales(const RewardData&)` | the four buckets | TU3 stores the buckets, sums them and grants the six board-sales achievements (thresholds in 3.3); port: keep `total_board_sales()` for the HUD/unlock checks |
| `apply_career_cash(std::uint32_t balance, std::uint32_t lifetime)` | tuples 4/5 | shop balance; kinds 4/5 triggers |
| `apply_career_shared_vars(const StategraphSharedVars&)` | the nine `Completed*` flags (+ DLC) | TU3 puts the table in the Observatory Lua registry before the first stategraph runs; port without Lua: `flag("CompletedFirstFTL")` -> `ftl_univ_02` done, `CompletedFirstPhoto` -> `photo_univ_08`, `CompletedFirstFilm` -> `film_univ_05`, `CompletedSecondFTL` -> `ftl_univ_03`, `CompletedMovingTutorial` -> `film_univ_09`, `CompletedDIYTutorial` -> `film_skpk_univ_01`, `Completed{Basic,Int,Adv}School` -> skate-school tiers |
| `apply_career_team_data(const TeamData&)` | name, logo key, members, slots | `827CB0E0`: name + logo messages (`TeamBrandName`/`TeamBrandLogo`), member names/active flags, slot width/height/format/mips and a memcpy of the texture bytes into the render textures; an unknown logo key falls back to `0xD7EDBD362D7D2152` |
| `apply_career_team_brand_unlocks(const TeamBrandUnlocks&)` | 64 bytes | sets the dirty flag so the presentation receives the bitset; an asset is visible if its `challenge_team_brand.Bool 0x547BECD6` or its bit is set |
| `apply_career_progression_location(const ProgressionLocationData&)` | key + name | becomes `sGameInfo` current world location: choose the district by key (University/Industrial/Downtown above) and the locator by name |
| `apply_career_play_time(const PlayerTimeData&)` | 20 pairs | load increments `pair[0].entered` and `pair[1].entered`; port: keep and bump on save |
| `apply_career_reward_tracker(const RewardTrackerData&)` | 2 ints + 64 ids | popup state; port: ignore, write zeros back |

Required write-back behaviour: emit chunks in the order of section 0; `RewardData` totals must stay consistent with the challenge lists (the port should
re-award from `challenge-rewards.json` blocks only for new completions, in the order of 3.4, and never recompute historical buckets); when the port
completes a challenge it must follow 3.4 (list move + removal from active + reward blocks + ActionManager notification).

### 6.3 New-career template (R, from the two fresh careers)

ActionData pending = the 25 names of 3.1, fired = `[starting_action]`; ChallengeStatus active = unseen = {`tut_sksc_01`, `tele_sksc_01..04`,
`tele_school_to_world`, `ftl_univ_02`, `otl_bbx_01`, `1up_bbpk_01`}, tiers/aux/scores empty; RewardData cash 0 and board sales 0 (tuple 3 comes from the
online profile); SharedVars: nine `Completed*` flags false (155-byte blob); TeamData: name "New Team", logo `logo_mongo`, member 0 active, slots 2..9 empty;
TeamBrand zero; RewardTracker zero; PlayerTime 4 or 7 sessions; Progression::Data `ftl_univ_02_challengelocator_01` (University).

### 6.4 Port state (2026-12-22, `viewer/examples/career_profile.hpp`; ctests `career_walk_*_reloaded`)

One reader (`load_career`, before the career's load step) and one writer (`store_career`) for the whole career; the live progression is
the truth. Before this the save lost: the shared variables (3.6: the Skate School flags all read "not done" after a load), the ORDER of
the pending actions (3.1), the Killed tiers during the load step, the unseen list (3.2 list 4), an Own the Lot's own payment and every
DLC payment (3.3). Rules: nothing is written while a progression graph runs or waits on a popup (`827CF570`: TU3 saves when its
evaluator is idle), so a quit there repeats the challenge instead of losing what it unlocks; a component that does not decode stops all
writing for the session; ids without a record are carried through. HOST: totals below what the completed challenges pay (saves the port
wrote before this date) are raised to that on load (3.3 holds in 259/259 retail saves). NOT DONE: `Progression::Data` (5.3, the last
location) is still not written.

## 7. Measured data summary (259 saves)

| Component | Observation |
|---|---|
| ActionData | pending 1..25, fired 1..5; 39 distinct pending ids, 5 distinct fired ids (`starting_action` + `mmcn_starting_action` + 3 DLC) |
| ChallengeStatus | tier 0 mean 223 ids, tier 1 mean 55, active mean 67, aux mean 15, unseen mean 69, scores mean 120; 295 distinct tier-0 ids, 106 tier-1 ids |
| RewardData | 144 distinct tuples of 259; cash == lifetime cash == Sum(scalar 0) in 259/259 |
| Evaluator blob | 257 x 330 bytes (all flags true), 2 x 155 bytes; 25 key orderings |
| TeamData | 12 slots populated in 257; 989 unique blobs of 3108 |
| TeamBrand | 257 identical bitsets, 2 zero |
| RewardTracker | all zero |
| PlayerTime | median 37 h, 4..1207 sessions |
| Progression::Data | University 222, Industrial 25, Downtown 12; stale buffer tail in 229 |

## 8. NF and I (open items)

* NF: which code calls `SetFlags(4)` after a load; the producers of RewardTracker `+4`/`+24`/list; the render-thread capture of team photos/posters;
  the script that calls `UnlockTeammate`; setters of the school-tier, `SecondFTL`, `MovingTutorial`, `DIYTutorial`, `mmcn` shared variables; names of the six
  achievements; DLC/TU challenge and action ids not in the base export; the exact `fe_locations` default location; the `Amateur/Pro` naming of the two tiers.
* I: "online eligible" meaning of `82743FC0`; the D3DFORMAT names of the two texture format codes; set/clear timing of challenge-scoped brand bits; music-mode
  meaning of PlayerTime category C; that the base-data reward blocks account for 80-82% of RewardData tuple 0 and the remainder is the 46..62 DLC ids.
* Do not assume: that the 259 saves are independent careers; that tier 1 is "Pro"; that lists keep their order across a game load/save cycle (ChallengeStatus reverses
  them); that `ActionData` ids belong to `challenges` (they are `progression_action`).

## 9. Reproduction

Tools were kept in the session scratch folder (not in the repo): a parser for the nine chunks over all saves, a `hash33` tag/name verifier (`h = 0xFFFFFFFF; h = 33*h + c`),
an `Attrib::hash64` port (same algorithm as `attrib_hash64`) with the sqlite id lookup, per-component statistics, byte-exact re-encoders for TeamData, the Lua blob and
TeamBrand, and the IDA scripts (decompile, disassemble, xrefs) used on a copy of the partial-symbol database. IDA addresses above are from the supplied TU3 image; the
original `sk83_tu3.i64` was never opened.
