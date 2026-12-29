# Retail statistics implementation (in progress)

Target: Skate 3 Xbox 360 TU3. RECOVERED below means static candidate-image
evidence, not a console comparison. The base media ID 1488D4E4 vs update
5C087C2C and post-loader signature warning remain unresolved.

## Current implementation

Work began 2026-11-11 on main d62973e with 50 modified tracked files and many
untracked mission/rendering files. Existing diff and status preserved in
work/retail-stats/preexisting.patch and preexisting-status.txt. Protected audit
snapshot: private/mission-audit-backups/20261111-160318-131.

assets/{include/skate3/assets,src}/stats_backend.{hpp,cpp} is an UNINTEGRATED
work-in-progress backend. No CMake/viewer wiring or build yet. Formatting,
fresh HoM defaults, short-save handling, and all gameplay adapters still need
verification before use. Do not claim completed retail stats from these files.

## Recovered evidence

- StatsBackEnd::Init 8250D268: stats table 83043AE8, 65 x 12 bytes;
  personal bests 830438B8, 35 x 16 bytes; DMO table 83043850, 13 entries.
  Personal best initial values are copied from each threshold at +4.
- Statistics rows have visibility byte +0, title pointer +4 and value +8.
  The first 47 are visible. Row 65 in the old exporter is already the award
  table; do not read 66 stats. All current visibility flags make the visible
  rows contiguous.
- The supplied TIL eStatistic and ePersonalBests are STALE: they describe
  chase/shopping entries not present at those indices in TU3. Use executable
  title table + original language strings + writers. Example: TU3 groin=5,
  wipeouts=6, travelled=7, played=8, walking=9, invert=10, grind=13,
  pushes=19, mongo=20, manual=21, powerslide=22, bail distance=29,
  spread eagle=43. TU3 personal-best count is 35, TIL says 22.
- GetStatsValue 8250D6D0 dispatches through 65 pointers at 8250D71C;
  time: 0,8,10,12,14,36,37,43,45; distance: 11,13,21,22,29,38,39;
  7/9 have a separate custom-format path. 17 computes integer-clamped
  stats[16]/stats[17]*100. 1 counts moved object types; 46 resolves a
  collision-category winner; 62/63 are currency; 64 asks CAC PartCount.
- GetPersonalBestsValue 8250E810: below-threshold placeholder, then a
  35-element stack format array (stores 8250E880..E91C): 0=number,
  1=time, 2=distance, 3=currency. Threshold and title come from retail table.
- UpdateStats 8250DFF0: recording gate unless forced; mostly addition;
  indices 61 and 64 assign. UpdatePersonalBests 8250EB78 requires recording
  permission and a value strictly above both current value and threshold.
- Recording gate 8250EB08: !mLoading and FEBackEnd+54 == 0. Personal-best
  gate 8250EB38 delegates to it. Local-player gate: 82775404..7543C.
- BankStatistic 82775018 truncates positive accumulated distance to whole
  units, adds that amount, retains the fraction. PhysOutModule_Hud reset
  8277547C..754B0 clears these transient accumulators on scoring reset.
- 82775158..75324 chooses bail distance (29), offboard distance (9),
  otherwise board distance (7); skitch state 104 also banks 11/12, best 6.
  It ignores per-tick displacement <= float at 82099920 (0.005), which
  still needs the source field unit/timestep interpretation traced: do not
  blindly use position deltas with this bound.
- Landing writer 82773C00 publishes personal bests 5/0/4/8/9/10 from
  scored air period (drop, time in frames * retail frame duration, launch,
  air distance, grass/stair gaps), adds air grab time 14 and body flips 16.
- SaveData 8250F130 / LoadData 8250ED50 use existing v21 StatsBackEnd
  codec, group F20E404A, leaf 128302A4. Existing save codec is lossless.
  Unknown arrays, HoM records and suffix tuples must survive updates.

## Frontend contract

- Stats.GetStatsChunk -> 825ABA28 (registration 825AB6DC); returns nested
  two-element [title ID, formatted value] arrays for visible rows.
- Stats.GetPersonalBestChunk -> 825AC180 (registration 825AB88C).
- TipsLoader.IsStatsEnabled -> 825B9E80 (registration 825B9CBC), selecting
  the native load module when manager+0xC5 == 1.
- TipsLoader.GetStats -> 825BA018 (registration 825B9D94): param 0 is
  requested row count, minimum 1. Calls 826060F0, then returns arrays of
  title/value strings. 826060F0 shuffles index lists for cached 32-byte
  string-pair records at manager+0x5C and +0x4C. Cache producer, priority,
  fallback and exact random selection still need tracing.
- Existing pause route is SinglePlayer > Profile: Career > stats / bests
  tabs, movie profile/offline_skateProfile, state 61. Existing host already
  registers SkateProfileOffline but supplies placeholder values. Verify
  exact crossbar admission/order from executable before adding any new row.
- Loading uses original main/tiploader with SetState(1) on intro complete,
  but host hardcodes five zero-valued rows. Replace with a common backend.
- FE movie/font/localization reads currently use work/retail-ui copies.
  Move the needed paths to existing BigArchive runtime reads, not a new
  extraction tool. Runtime XEX loader still needs implementation/reuse of
  the project's optional ReXGlue loader; no new offline data dependency.

## Remaining work / validation

Finish original loading cache/selection and movie script argument trace;
recover actual gameplay producers and feed existing scoring/physics results;
DMO, injury, HoM, trick counters and career ownership; save write hooks and
shutdown/travel behavior; runtime FE/XEX reads; frontend wiring; focused
backend/save/frontend tests; Release viewer build. Do not launch viewer.
Research scripts and disassemblies are private work/retail-stats only.
No commits, pushes, RPCS3 actions, or viewer runs. No build performed yet.

## 2026-11-11 integration checkpoint

- The earlier unintegrated status is superseded. `ProfileSave` owns a live
  `StatsBackend`; the common write path collects dirty stats into the original
  v21 leaf before writing `SKATER.P`. Valid shorter counted arrays grow when a
  supported stat changes, preserving HoM records, raw bail data and suffix
  tuples. Unsupported versions and incomplete tuple streams remain untouched.
  Travel and normal loop exit flush pending stats through the profile writer.
  That extra flush is a host lifecycle choice pending the retail save-trigger trace.
- Local PhysOut-inspired movement/push/score bridge at `tools/deck_viewer/stats_feed.hpp`
  takes one sample per local graph tick, skips teleport and uses real deck/hips
  positions, push contact and ScoreModule events. Real play time, wipeout count
  and distance, ride/walk distance, push counts, trick tallies and several air,
  sequence, line, manual, slide and grind statistics now change. Producer
  admission, movement source/displacement across categories, exact push type,
  trick settlement, combo/line clock, and landing gates still need parity review.
- `82607840` rebuilds loading manager+0x4C from visible raw nonzero local stats,
  shuffles the candidate indices and caps the cache at 16. `82607DC0` fills
  +0x5C with online string pairs. `826060F0` shuffles both lists and takes
  online entries first, then local, then empty pairs as needed. The native
  loading callback enforces a minimum request of one. The local port follows
  this cache/filter order with host RNG and no online producer. Module choice
  and exact random seed remain open. Retail `main/tiploader` draws the rows.
- Original `Career` > `SinglePlayer` slot 2 (zero-based) `SkateProfileOffline`
  is present in the candidate executable and pushes `profile/offline_skateProfile`.
  The existing route now gives live stats/bests via `GetStatsChunk` and
  `GetPersonalBestChunk`; no extra synthetic crossbar item. Existing Career
  Progression tab uses live board sales on menu creation; completion counts and
  `progression.txt` still need replacement with the native vault/status join.
- PauseMenuHost reads base movie/geometry/texture, language pair, fonts,
  controller glyphs and movie imports directly from the player's `fedata.big`,
  `fedynamic.big` and `miscboot.big` through `RetailFrontendFiles` and existing
  parsers. Unrelated legacy thumbnail reads remain. The stats title export
  `private/menu/profile.txt` is no longer used by ProfileScreen.
- Runtime XEX mapping uses the same ReXGlue 0.10.0 tool-mode reader as
  `skate3_xex_dump`, plus the native STFS reader for `default.xexp` inside
  the original update. It gives the loader a temporary private mount, maps
  the XEX in memory, and passes a shared span to crossbar, stats and scoring.
  A normal checkout with the SDK and owned inputs needs no mapped export for
  those readers. `--retail-xex` and `--title-update` override discovery.
  Legacy `--exe-image` remains; the separate FTL AI path still uses a mapped
  image. Known TU3 media ID/signature caveat still applies.
- `82603128` (Edit Skater UpdateStatsAndAchievements) compares the old gender
  byte with CAC data at +0x2030 and forces stat 2 on change. Its stat 64 writer
  counts matching boards. `8250E708` adds DMO[0], assigns DMO[1..2], and
  raises DMO[3..12]; `8250E7A8` counts object-type times meeting a native
  threshold (literal VA 8209BE90). `825100B0` is the HoM/bail aggregate writer.
  Full disassembly aids are in ignored `work/retail-stats/`.

### Build and checks

- `cmake --build build-vulkan-debug --config Release --target skate3_assets --parallel 4` passed.
- Initial Release viewer build failed because the direct archive migration left
  two glyph reads referring to the removed `retail_root` and the new executable
  variable shadowed a map image loop variable. Both were corrected.
- Reconfigured `cmake -S . -B build-vulkan-debug`, then built
  `cmake --build build-vulkan-debug --config Release --target skate3_retail_stats_tests --parallel 4`.
  Passed. Ran `build-vulkan-debug/tools/deck_viewer/Release/skate3_retail_stats_tests.exe`
  first with `../data/big ../default.xex ../TU_12K2276_000000C000000.00000000000O3`
  and independently with `../data/big research/private/tu3/tu3-mapped.bin`.
  Both passed native archive/loc/movie parsing, actual Career route slot 2,
  short-v21 save update, unsupported leaf preservation, shared format and banking.
- Viewer command `cmake --build build-vulkan-debug --config Release --target skate3_deck_viewer --parallel 4`.
  Result: Passed (exit 0). Output `build-vulkan-debug/tools/deck_viewer/Release/skate3_deck_viewer_grind_audio.exe`, 14,354,432 bytes, SHA-256 AA3CF2701DCB8CB58998E6A6216860C93E3A7A7B3AF0686E9CAFB3251F4C1918.
- CMake at `C:/Program Files/Microsoft Visual Studio/18/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe`.
  Existing cache sets `SKATE3_DECK_VIEWER_OUTPUT_NAME=skate3_deck_viewer_grind_audio`.
  No viewer was launched. No CTest suite sweep or retail console comparison was
  performed. CMake reported data-gated animation tests unavailable with its
  existing `SKATE3_STOCK_ASSET_ROOT` and related generated parity paths.

### Work remaining for the full goal

The implementation is still in progress. Wire CAC and career status, DMO type
movement, invert, actual bail/HoM and injury/collision producers, remaining
air/line/sequence bests and exact trick lifecycle. Trace unsupported or absent
viewer systems explicitly. Implement native formatted time/threshold/units and
derived stats rules with locale data. Fresh HoM reset bytes require the actual
defaults (82DACBF8 and 825108F0), including sentinel words and timestamps; the
current zero-filled unused records are provisional. Test the original movie
script contract and save reload through headless standalone checks. Preserve the
retail pause/input and loading module route, and rebuild after final changes.


## 2026-11-11 Career, object movement, invert and fresh-save checkpoint

- `ProfileProgression::load` reads the original `skatercollections`,
  `progressionbanks` and `challengebanks` vault pairs inside `db.big`. It
  resolves the summary order, `Title`, icon asset names from `fe_map_icons`,
  DLC admission and the six milestone thresholds from the action's first
  kind-0 trigger (attribute `40417FF1EFEFD7DB`, target at +16). The overall
  board sales target is 1,000,000. The summary uses the open profile's four
  board-sales buckets. The lock rule follows sales in this port. TU3
  `827CD728` also consults Observatory actions and `photo_univ_05`, and
  `827CD9A0` resolves the selected action's trigger. Their full state and
  milestone-dot layout still need parity verification.
- `825B06C8` counts each challenge group entry against saved tiers. The
  retail overall view has 160 entries, including one repeated ID. Tier 1
  adds to both completion and killed counts. `827CDA70` uses ChallengeType
  19 or nonempty ObjectivesKilledIt to admit the killed-it count. The six
  challenge fields are title, icon, total, complete, killable and killed.
  MissionHost records the port's completion tier 0. New challenge payouts,
  killed-it upgrades and online bonuses are still absent. For the payout
  path, trace `827CDB10` and `827CDDD8` from an accepted result and use the
  original `challenge_global_data` reward attributes `047ED7FFBB024AB8` and
  `67699C4B88712759`. First and upgrade sales have separate buckets. See
  `SAVE_CAREER.md` 3.3–3.4 for cash, repeat admission and the online gate.
- Edit Skater's real save path updates stat 2 after a saved gender change
  and sets stat 64 from owned board parts plus the installed board when
  valid. TU3 references are `82603128` and slot 0xB in `82DDF2E0`. The fresh
  port has no previous gender selection to compare. The CAC UI was not run.
- Repeated grabbed object samples use squared displacement greater than the
  float at `8209BE90` and one tick from `820849C8` (approximately 1/60 s).
  TU3 `827739C0` through `82773AD0` reads the object type at characteristics
  +0x120. The host resolves the existing characteristics vault field
  `7C228713E283E89B` and uses the prop's sampled world position. `8250E7A8`
  counts the first 52 type timers at or above the same cutoff. The sampled
  host position and the update gate have not been compared frame by frame.
- `82774230` uses Scoring2 finished-invert flag +0x393A and time +0x94.
  The native C++ scorer now carries the finished handplant's time from its
  actual frame count to the shared stat. Existing manual, grind and slide
  completion paths remain in use.
- Fresh unused HoM results use the `82DACBF8` constructor and `82DACCC0`
  reset sentinels plus the local time fields from `825108F0`. Each 0x580-byte
  record has 25 bone entries with two -1 words each, three eight-entry
  entity sets with their -1 words, and -1 at +0x510. The six big-endian time
  words start at +0x520. Uninitialized padding is zeroed. Loaded records
  keep their original bytes. Live scoring still needs real contact/gesture
  inputs and output at `82DADC48` / `825100B0`; leads include damage
  `82DAE230`, per-bone `82DAE6F0`, central `82DAF1D8`, result init `82510990`,
  HUD `82774828` and wipeout `82774DA0`. No synthetic injuries are awarded.
- `8250DC9C` compares collision counts in order 48 through 59, then 47 and
  60, with strict greater-than. Its string base is `82243A58`; labels are
  `ID_LIVINGWORLD_*` in the original language archive. The displayed most
  collided value and the corresponding gameplay collision writers remain
  open. Times, distances, money and large numbers read as in the English
  original since 2026-12-26 ("05.75 s", "378.0 ft", "$1,234.00", "12,345");
  other languages' separators remain open. The matching disassembly is in ignored `work/retail-stats/`.

### Current build and validation

- Release `skate3_retail_stats_tests` built and passed with `../data/big`,
  `../default.xex` and `../TU_12K2276_000000C000000.00000000000O3`. It exercised
  the original profile and loading APT movies and callbacks in the standalone
  host, Career row 2, saved board sales and challenge tiers, actual `SKATER.P`
  write/reload, short and unsupported stats versions, DMO threshold behavior
  and fresh HoM sentinels. The standalone profile uses a scratch directory.
- Release `skate3_scoring_tests` and `skate3_scoring_retail_tests` built and
  passed. The retail scoring comparison used `../data/big/db.big` and
  `research/private/tu3/tu3-mapped.bin`. No full CTest sweep or viewer launch.
- `cmake --build build-vulkan-debug --config Release --target skate3_deck_viewer --parallel 4`
  passed (exit 0). Exact binary `build-vulkan-debug/tools/deck_viewer/Release/skate3_deck_viewer_grind_audio.exe`,
  14,375,424 bytes, SHA-256 `56F50D431F2368F2E2736EB488D8092276551E74611FA9C694024FBB317E1DD7`.
- Audit snapshot `private/mission-audit-backups/20261111-160318-131` verified.
  No commits, pushes or RPCS3 changes. The retail stats goal remains active.

## 2026-11-11 Accepted challenge payouts and frontend discovery checkpoint

- MissionHost queues accepted career results only when `CareerProgression`
  advances. `ProfileProgression` resolves the original challenge reward
  blocks from `db.big` and uses the saved tier to admit each payout once
  (`827CDB10` and `827CDDD8`). The first and upgrade blocks contribute to
  their respective board-sales buckets. Cash goes to balance, lifetime
  cash and stats slot 62 (`827CED48`). Status, actions, reward buckets and
  stats are collected by the same profile write. A failed write keeps the
  accepted event and dirty state available to retry. Only accepted results
  can award new sales. Unsupported reward leaves are preserved. MissionHost
  supplies tier 0, and the result handler implements and tests tier-1
  payout admission. A killed-it result signal, retail unlock refs, online
  bonuses and Observatory threshold-triggered actions remain open.
- `PauseMenuHost::load` discovers `core_menu` in the original frontend BIGs.
  The extracted `work/retail-ui/core_menu.apt` previously still acted as a
  startup gate after the archive reader migration. Loading and profile now
  enter through the archive-backed route. The host resolves `db.big` from
  the same data directory for Career summary and rewards. Remaining legacy
  thumbnail reads and independent startup-preview inputs are unchanged.
- Standalone Release `skate3_retail_stats_tests` passed with the original
  BIGs, XEX and TU3. It checked `hom_indu_05`'s 7,500 sales and 3,750 cash,
  then its 3,750 sale/938 cash upgrade and repeat-result idempotence. The
  test's first scratch write under the managed sandbox was denied at
  `MoveFileExW`. The same test passed with authorized temp-file access.
- Existing Release `skate3_trick_display_ui_tests` passed through the
  archive-backed `PauseMenuHost` using the test's legacy image discovery.
  Release `skate3_career_save_tests` passed scratch profile roundtrips and
  preservation of unknown IDs. Its optional existing real-save fixture
  was unavailable at the configured path.
- Release viewer `cmake --build build-vulkan-debug --config Release --target skate3_deck_viewer --parallel 4`
  passed (exit 0). `build-vulkan-debug/tools/deck_viewer/Release/skate3_deck_viewer_grind_audio.exe`, 14,385,664 bytes, SHA-256 `4F4042340EB2DB870988A5D955866548F230FA5AEEABD8E430840465E59A3A07`.
  No viewer launch, commits, pushes or RPCS3 changes. Goal still active.

## 2026-11-11 Hall of Meat injury counters and career scoring checkpoint

- RECOVERED: `WipeoutScorer` ctor `82DACEB0` uses the default
  `scoring_wipeouts` collection via `82DA28B8`. `db.big` field
  `1F9B5EA147CBEEE9` holds the 25 records of 0x54 bytes. Each supplies
  the bone index, connections and the six injury thresholds and scores.
  `82DAE9A8` uses main contacts for physical parts 1..23, then specific
  head and hips contacts for FACE/GROIN. It applies TU3 float `82060C50`
  (2) and the vault scalar +0xBFC (`B7514DE7EBDE9D01`, 0.75). Damage and
  propagation admit values strictly above `820641A8` (0.1). `82DAE6F0`
  accumulates in authored connection order, skipping the previous bone.
  `82DAF2D4..82DAF328` chooses the highest positive threshold exceeded by
  peak damage and decays the running value by `8208824C` (0.8).
- RECOVERED: `82510990` consumes the damage levels in the completed bail
  output and counts breaks (4 and 5), dislocations, sprains, bruises and
  scrapes. `8250F820` adds one head hit for neck index 0 or face index 23
  and one groin hit for index 24, updates the injury stats and raises Most
  Broken Bones. `825100B0` updates the raw 44-byte aggregate in save v21.
  Its words are break, dislocated, sprain, bruise, scrape, tweaks, push-offs,
  cars hit, peds hit, overall bail seconds (f32) and total bails. Current
  write touches the injury, time and count words. Other words and loaded
  HoM result bytes are preserved. `82774DA0` increments wipeouts on the
  first Skeleton+599 over tick, instead of the wipeout entry tick.
- INFERRED: the local adapter runs on `WipeoutGround` and takes the
  original-style contact force fields from the port's post-physics
  `CollisionFeedback`. It submits the last active frame's damage once at
  the first `over` edge. That is the recovered edge for stat 6. Native
  injury aggregate delivery uses `ChallengeHOMManager::WipeoutOverMsg`
  (`825694D8`), whose full message admission is still open. Moving and
  overall time currently share the pre-over frame count in the port.
- Open HoM work: the heavy-landing pre-bail latches (`82DAEDC8`, `82DADB48`),
  physics/air state conditions for motion and distance metrics, rotation,
  body tweaks, and the DMO, pedestrian and vehicle trackers. `825102B4`
  reads score at result +0x4AC and admits top-ten scores of at least 20,000,
  inserting before lower scores. The ranking awaits the complete native
  score. Existing top-ten records are preserved.
- RECOVERED collision lead: `82DAF948` (peds) and `82DAFBC0` (vehicles) use
  `mCollidingWithSkater`, dedupe a unique ID per bail, and cap each entity
  set at eight (`82DAF820`). The retail lookup follows
  `livingworld_entities.ScoringEntityType` to `scoring_entities.EntityType`.
  At `8250FF44` the original dispatch for raw types 0..13 updates stats
  50, 49, 52, 51, 53, 54, 56, 55, 58, 57, 60, 59, 47, 48. The current
  host's external capsule list has pedestrian contacts. Vehicle and DMO
  feeds and the result entity counters still need to be wired.
- RECOVERED career-chain check from the user's `CODEX_CAREER_CHAIN_PROMPT.md`.
  `multi_trick` has no direct members and the original `82D58320` searches
  descendant groups before comparing exact scoring-trick reference IDs.
  `82C668F0` uses it from the objective's completed-trick list. The stock
  `kickflips` descendant supplies `kickflip`. The standalone Release scoring
  regression now verifies a completed, non-tap kickflip resolves to
  `multi_trick` through the same lookup used by the mission feed. The C++
  trick-parent fallback remains inferred. The existing Thrasher objective
  tests pass. Both photo missions' in-game behavior remains unverified.

### Build and verification

- `cmake --build build-vulkan-debug --config Release --target skate3_retail_stats_tests skate3_scoring_retail_tests skate3_mission_tests skate3_deck_viewer --parallel 4`
  passed. The final wipeout-edge rebuild passed with `--target skate3_retail_stats_tests skate3_deck_viewer`.
  Exact Release viewer `build-vulkan-debug/tools/deck_viewer/Release/skate3_deck_viewer.exe`, 16,454,144 bytes, SHA-256 `B2AA8CA92F36A4954F5CF4E87522DEAB2AA126FD7B07379C71813DF94113D294`.
- `skate3_retail_stats_tests` passed with `../data/big`, `../default.xex`,
  and `../TU_12K2276_000000C000000.00000000000O3`. It verified the direct
  injury data, propagation, aggregate offsets, first-over publication,
  no repeat count, and existing movie, career and scratch profile checks.
  `skate3_scoring_retail_tests` passed with `../data/big/db.big` and the
  private mapped comparison image. `skate3_mission_tests` passed with the
  current retail bundle. Existing data-gated animation parity tests stayed
  skipped at configure for missing local reference inputs. The optional
  older external real-save fixtures are absent at their configured paths.
- New audit snapshot `private/mission-audit-backups/20261111-222744-559`. Disassembly retained in ignored
  `research/private/retail-stats/`. No viewer launch, Playtest deployment,
  commits, pushes or RPCS3 changes. Goal remains active.
