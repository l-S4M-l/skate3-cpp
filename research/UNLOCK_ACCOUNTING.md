<!-- Survey of 2026-11-14 (a read-only data survey; RECOVERED / INFERRED labels inside). What the port did about it: research/CAREER_STORY.md section 22. -->
# Unlock accounting: retail data vs what the port's career grants

Read-only survey, 2026-11-14, worktree `skate3-career-story`. Labels: **RECOVERED** = read from data / the tool output, **INFERRED** = reasoned, not proved. Machine-readable list: `unlock-accounting.tsv` beside this file (one row per unlock name, 293 rows).

## 1. Headline

- Universe found: **261 distinct named unlockables** in the 13 `Unlock.eUNLOCK_CATEGORY` categories (plus 3 reward-display placeholders, 26 team-logo tiers kept in a separate table, 2 mistyped Lua reward names). EGGS and MOVIE: no data names an item at all (0).
- The full story run (304 challenges, Killed It) grants **165 unlocks = 162 real items + 3 placeholders** (RECOVERED, `skate3_progression_run --list`, re-run for this survey; matches the 165 of `career_all13.txt`).
- Not granted by the career: **99 of the 261** names: 37 TU3 new-profile seed only (31 gestures + 6 characters), 5 seed + cheat gestures, 1 seed + DLC (`slappy`), 28 only by DLC pack files, 3 DLC + a graph the story never fires, 10 cheat/promo only, **15 granted by nothing found**.
- **"All unlocks covered" is true only with the 9 DLC packs mounted** (the port mounts all 9, 170 DLC unlocks at every start, including the whole Time is Money `unlckall_attrib.unlock`). Career alone leaves 11 base-game items un-granted that only the Time is Money / presell lists rescue (section 5), plus 15 names nothing grants (section 6), and one branding tier.

## 2. Where the universe comes from (RECOVERED unless marked)

| Source | What it gives | Count |
|---|---|---|
| `progression_rewards` records (db.big 222 + packs 79) | category + item name per reward record; 301 records, 173 real leaf items, rest are group/placeholder nodes | see TSV |
| Lua `Unlock.UnlockProgressionReward(<reward record name>)` literals in progression graphs (db.big 164 calls, packs 34) | which reward record a graph grants (a name, not the item; the engine resolves it) | 198 calls |
| `challenge_global_data` reward blocks (field 047E.. owned / 6769.. killed / 412E.. online), 495 base records + packs | direct challenge rewards; only the owned block is ever non-empty (70 distinct items, 162 non-empty blocks); non-story challenges with a real reward: `otl_mmcp_01` (cac_branded_maloof) only | 70 |
| `data/unlocks/*.unlock` in the 9 DLC packs (13 files, 183 lines, 170 distinct) | pre-granted at every start | 170 |
| Create-A-Skater part tables (`Unlock` / `SponsorUnlock`): base 4595 parts + 501 DLC-added parts | CLOTHING_UNLOCK 22 `cac_unlock_bs_groupN` + 14 pack/promo names; CLOTHING_SPONSOR 65+ names | 36 + 73 |
| skate.Park piece tags `cap.Unlock` (static/dynamic db of base + 5 packs, newest cumulative) | SKATEPARK_SET gates | 41 |
| `world` records' `Unlock` field [9, FNV-1(name)] (verified by hashing: megapark, startpark, downtownpark, industrialpark; DLC zenplazapark_dlc, downtownnight_dlc, backlotpark_dlc) | WORLDS gates. This resolves the old DLC_CONTENT.md note that the 3 DLC world names "match no record": they match the world records' Unlock hash | 7 |
| `fe_locations` with effective `Unlocked=False` (map filter calls `Unlock.IsLocationUnlocked(CollectionKey)` for non-park worlds) | LOCATIONS gates | 7 |
| `code_unlocks` (promo codes), cheat table (`research/CHEAT_CODES.md`), `cas_unlock_policy.hpp` | cheat / promo / online grants | 16 |
| TU3 new-profile reset routine 0x825046B0..0x82504FFC (call sites of `Unlock` 0x82503C30 decoded from `tu3-mapped.bin`) | 7 characters + 36 gestures seeded at profile creation (the 37th gesture site 0x82504FC4 has no recovered name, INFERRED `gesture_yardsale`) | 43 |
| Free Play roster (`freeplay-roster.txt`, 41 marquee recipes) | CHARACTERS consumers | 41 |

Consumers in the port (grep of `is_unlocked` / `unlocked(` / `unlock_query`): CLOTHING_* in `CasSession::unlocked` (profile + DLC + port policy); SKATEPARK_SET in the park editor `unlock_state`; CHARACTERS via the roster `add_unlocked_skater` (career grants only, `main.cpp` CAREER_UNLOCK); GESTURES: Edit Skater lists all 37 unconditionally (HOST policy); WORLDS / LOCATIONS: since 2026-12-25 the career's Locations tab and New Park (CAREER_STORY.md section 67); REPLAY `filmpack`: `IsFilmDLCInstalled` hard-coded false; ENTITLEMENT `SKATE_SHARE_PACK`: `project10_unlocked` never set. The last two mean those unlocks are granted but not consulted (INFERRED from code reading, no run).

## 3. Counts per category and class

Classes: **a** granted by the story, **b** granted only by a challenge/graph the story never fires, **c** DLC pack .unlock file, **d** cheat / promo / online, **e** referenced, granted by nothing found, **f** granted by career but not referenced anywhere found, **g** TU3 new-profile seed. A name can carry several. Columns: total names; career (a); a and no DLC file; DLC file; DLC file and nothing else; b; seed; cheat/promo; e (nothing grants).

| Category | total | career a | career, not in any pack file | in a DLC file (c) | DLC only | b | seed g | cheat/promo d | e |
|---|---|---|---|---|---|---|---|---|---|
| LOCATIONS | 7 | 1 | 0 | 3 | 2 | 0 | 0 | 0 | 4 |
| CHARACTERS | 47 | 36 | 1 | 38 | 1 | 1 | 7 | 1 | 1 |
| REPLAY | 1 | 0 | 0 | 1 | 1 | 0 | 0 | 0 | 0 |
| EGGS | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| GESTURES | 36 | 0 | 0 | 0 | 0 | 0 | 36 | 5 | 0 |
| CLOTHING_UNLOCK | 36 | 31 | 8 | 26 | 3 | 0 | 0 | 1 | 1 |
| CLOTHING_SPONSOR | 73 | 57 | 0 | 64 | 5 | 4 | 0 | 5 | 5 |
| SKATEPARK_SET | 41 | 33 | 15 | 21 | 3 | 0 | 0 | 1 | 4 |
| ENTITLEMENTS | 4 | 0 | 0 | 4 | 4 | 0 | 0 | 0 | 0 |
| WORLDS | 7 | 4 | 0 | 7 | 3 | 0 | 0 | 0 | 0 |
| CHALLENGES | 5 | 0 | 0 | 2 | 2 | 0 | 0 | 3 | 0 |
| MOVIE | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| DLC_PRODUCT | 4 | 0 | 0 | 4 | 4 | 0 | 0 | 0 | 0 |
| **all** | 261 | 162 | 24 | 170 | 28 | 5 | 43 | 16 | 15 |

(f) granted by career but referenced nowhere: **0**. Every one of the 162 real career grants is referenced by a part table, park piece tag, world/location record, roster, or reward record. The three placeholders (`DLC_PRODUCT none`, `DLC_PRODUCT milestone_placeholder`, `LOCATIONS none`) are reward-summary tab fillers, not items.

Primary class (first of a, b, c, g, d, e): a 162, b 3, c 29, d 10, e 15, g 42.

## 4. (b) Granted only by something the story never completes / fires

Strict reading (the item is granted by data only through a non-story source): **3 names**, all also in the Time is Money list. Two more (`cac_branded_maloof`, `cac_shoe_adidas_inventory`) have a never-fired second source but the career grants them by another route.

| Item | Source never fired | Why |
|---|---|---|
| CHARACTERS:skate_ambassador | reward 'skate_ambassador' in graph otl_stategraph (base) | reward in graph otl_stategraph, action otl_complete: needs every own-the-lot pool group complete (thresholds 7..12 vs pools of 9..10 members) and no script/persistent activation found; the story never fires it. INFERRED: unreachable as ported (maybe also in retail). |
| CLOTHING_SPONSOR:cac_branded_maloof | career story: otl_mmcp_01_trick_01 | also granted by the career via the otl_mmcp_01 reward block path; b-source is the same reward in a graph that never fires |
| CLOTHING_SPONSOR:cac_path_adfilm | reward 'path_adfilm' in graph team_film_unlcok_stategraph (base) | action team_film_unlock_complete needs 10 of the 10 film_anyw_* (anywhere/team films) completed; the 304-challenge story completes none of them. |
| CLOTHING_SPONSOR:cac_path_tutorial | reward 'path_tutorial' in graph tutorial_unlock_stategraph (base) | action tutorial_unlock_complete (skate_school_all >= 11): the story completes all 12 skate school challenges but the action is never active (no ActivateAction literal, not persistent). INFERRED: activation source not ported / not found. |
| CLOTHING_SPONSOR:cac_shoe_adidas_inventory | reward 'adidas_sponsorship' in graph race_dwtn_01_stategraph (base) | career grants it; a second reward record sits in race_dwtn_01_stategraph which no action drives |

Other progression actions that never fire in the full run (32 with a state graph, RECOVERED by diffing `actions fired:` against `progression_action`): `branding_level_10_complete` (kind-5 trigger = 250000 cash; the story's total cash is 23750; its bs_group_10 comes through a second reward and its team-logo tier `0213_logo_level_10` is the only one of 26 tiers never unlocked), `otl_complete`, `tutorial_unlock_complete`, `tut_univ_01_complete`, `film_univ_6_complete`, `photo_univ_9_complete`, `otl_mmcp_01_unlock` (needs otl_univ_01 + 100000 board sales; story completes neither parent record), the `public_*`, `press_*` and `gpmm_*` legacy graphs, `team_film_unlock_complete`, `team_promo_films_complete`, plus achievement-only actions. Their reward names are DLC_PRODUCT placeholders except the three above. INFERRED: the `public_*`/`gpmm_*` graphs are legacy and never run in retail either.

Challenges the story never activates and what hangs on them: `film_anyw_01..42` (10 team promo films, path_adfilm), `photo_dwtn_07` / `film_dwtn_08` / `hom_dwtn_07_sp` (promo-code challenges), `otl_mmcp_01` (own-the-lot parent; sole non-story reward block), online `_ol` variants, the lot sub-pool parents. 375 of the 679 challenge names in db.big + packs are outside the 304-id story list (many are group templates, not challenges: the port's own count is 545, not reproduced here).

## 5. Career alone vs the port as shipped

The port mounts all 9 packs and `Progression::unlock` only checks its own list, so the career still adds its 165 on top of the 170 DLC entries. With packs absent, the data's own universe that the career fails to grant (class c-only, 28 names) is:

- LOCATIONS:dist_blackboxpark (Black Box Distribution: presell.unlock)
- LOCATIONS:dist_maloof_vert (Time is Money: unlckall_attrib.unlock)
- CHARACTERS:skate_ambassador (Time is Money: unlckall_attrib.unlock)
- CHARACTERS:z_kook_1 (Skate.Create Upgrade: creator.unlock)
- REPLAY:filmpack (Filmer Pack: filmpack.unlock)
- CLOTHING_UNLOCK:cac_clothing_create_pack (Skate.Create Upgrade: creator.unlock)
- CLOTHING_UNLOCK:cac_dlc_unlock_dark_clothing_pack (After Dark: player1.unlock)
- CLOTHING_UNLOCK:cac_dlc_unlock_dwmc_clothing_pack (Danny Way's Hawaiian Dream: dwaypark.unlock)
- CLOTHING_SPONSOR:cac_board_smith (Time is Money: unlckall_attrib.unlock)
- CLOTHING_SPONSOR:cac_branded_monster (Time is Money: unlckall_attrib.unlock)
- CLOTHING_SPONSOR:cac_path_adfilm (Time is Money: unlckall_attrib.unlock)
- CLOTHING_SPONSOR:cac_path_adphoto (Time is Money: unlckall_attrib.unlock)
- CLOTHING_SPONSOR:cac_path_hom4 (Time is Money: unlckall_attrib.unlock)
- CLOTHING_SPONSOR:cac_path_tutorial (Time is Money: unlckall_attrib.unlock)
- CLOTHING_SPONSOR:cac_shoe_reynolds (Time is Money: unlckall_attrib.unlock)
- SKATEPARK_SET:cap_assets_create_pack (Skate.Create Upgrade: creator.unlock)
- SKATEPARK_SET:skatepark_unlock_downtown_vert (San Van Party Pack: play.unlock; Skate.Create Upgrade: creator.unlock)
- SKATEPARK_SET:skatepark_unlock_playpack (San Van Party Pack: play.unlock)
- ENTITLEMENTS:BLACKBOX_SKATE_PARK (Black Box Distribution: presell.unlock)
- ENTITLEMENTS:EMERICA_SHOE_UNLOCK (Time is Money: additional.unlock)
- ENTITLEMENTS:ETNIES_SHOE_UNLOCK (Time is Money: additional.unlock)
- ENTITLEMENTS:SKATE_SHARE_PACK (Skate Share Pack: project10.unlock)
- WORLDS:backlotpark_dlc (Skate.Create Upgrade: creator.unlock)
- WORLDS:downtownnight_dlc (Skate.Create Upgrade: creator.unlock)
- WORLDS:zenplazapark_dlc (San Van Party Pack: play.unlock)
- CHALLENGES:1up_bbpk_01 (Black Box Distribution: presell.unlock)
- CHALLENGES:otl_bbx_01 (Black Box Distribution: presell.unlock)
- DLC_PRODUCT:CCF0007 (Skate.Create Upgrade: creator0_product00000000.unlock)
- DLC_PRODUCT:CCF0008 (Danny Way's Hawaiian Dream: dwayprk0_product00000000.unlock)
- DLC_PRODUCT:CCF000A (After Dark: player1p_product00000000.unlock)
- DLC_PRODUCT:CCF000C (San Van Party Pack: play0000_product00000000.unlock)

Base-game reward records that exist in `progression_rewards` but that nothing in db.big grants (only the Time is Money list does): `dist_maloof_vert`, `cac_board_smith`, `cac_branded_monster`, `cac_path_adphoto`, `cac_path_hom4`, `cac_shoe_reynolds` (RECOVERED: no Lua literal in 2895 + DLC bytecode files, no reward block). INFERRED: retail granted them through a path not in these tables (TU3 native code or DLC purchase), or they were never reachable.

Gotcha (RECOVERED): `cac_shoe_emerica_promo` is granted by the career as **CLOTHING_UNLOCK (5)** (reward `bs_group_21_emerica`) but the Reynolds Cruiser part gates on **SponsorUnlock = CLOTHING_SPONSOR (6)**; the career's grant never satisfies it. `cas_unlock_policy.hpp` papers over it by treating the sponsor name as granted.

## 6. (e) Referenced by data, granted by NOTHING found: 15 names

| Item | Referenced by | Note |
|---|---|---|
| LOCATIONS:dist_skateschool | fe_locations record with Unlocked=False | fe_locations Unlocked=False; map filter asks Unlock.IsLocationUnlocked(CollectionKey); nothing grants it. TU3 lists its child `schoolstart` (Unlocked=True, the same place) instead |
| LOCATIONS:dist_stadium_monster | fe_locations record with Unlocked=False | fe_locations Unlocked=False; nothing grants it (Monster Mega Park location). INFERRED as above |
| LOCATIONS:gamestart | fe_locations record with Unlocked=False | fe_locations Unlocked=False (start-game location, parent dist_university_library); nothing grants it |
| LOCATIONS:startpark_progression | fe_locations record with Unlocked=False | fe_locations Unlocked=False but World IsSkatePark: the map filter uses the world Unlock (startpark) for it, so likely not an own gate |
| CHARACTERS:z_fresh_1 | Free Play roster (marquee recipe, freeplay-roster.txt) | Dr Pepper character in the Free Play roster; nothing grants it (retail promo flow?). INFERRED |
| CLOTHING_UNLOCK:cac_dlc_unlock_test | 1 DLC-added cas_db parts (Unlock) | Danny Way pack test item (1 part); only test graphs (dwgh_test_*, for the unshipped world) reference its pack |
| CLOTHING_SPONSOR:cac_board_dwgh_dlc_test | progression_rewards record 'dwgh_test_clothing' (pack E8CB22B7); 1 DLC-added cas_db parts (SponsorUnlock) | Danny Way pack test reward dwgh_test_clothing; only the dwgh_test_* test graphs |
| CLOTHING_SPONSOR:cac_dlc_first_gear_pack_inventory | 3 base cas_db parts (SponsorUnlock) | 3 parts; hidden by Special Filter 0x825F33A0 unless granted; cas_unlock_policy.hpp: no code gates it |
| CLOTHING_SPONSOR:cac_hom_points | 1 base cas_db parts (SponsorUnlock) | 1 part; no reward record / pack names it |
| CLOTHING_SPONSOR:cac_pack_dwgh_dlc_test | 2 DLC-added cas_db parts (SponsorUnlock) | Danny Way pack test item (2 parts); test only |
| CLOTHING_SPONSOR:cac_shoe_etnies_inventory | 2 base cas_db parts (SponsorUnlock); cac_unlock_sponsors collection | 2 parts (cac_unlock_sponsors record, HALID ID_UNLOCK_MSG_SHOE_GENERIC); no reward 'etnies_sponsorship' exists and nothing grants it |
| SKATEPARK_SET:cap_board_dwgh_dlc_test | progression_rewards record 'dwgh_test_skatepark_unlock_01' (pack E8CB22B7); skate.Park piece tag (cap.Unlock)  | test tag on a park piece; test only |
| SKATEPARK_SET:cap_pack_dwgh_dlc_test | skate.Park piece tag (cap.Unlock) in DLC park db(s) 0165E5B9,20CA6487,B6B90663,E33EB431,E8CB22B7 | test tag on park pieces; test only |
| SKATEPARK_SET:skatepark_unlock_dlc_1 | skate.Park piece tag (cap.Unlock) in DLC park db(s) 0165E5B9,20CA6487,B6B90663,E33EB431,E8CB22B7 | park pieces (12 static + 2 dynamic); no reward record, no unlock file names it. INFERRED: dev/test tag |
| SKATEPARK_SET:skatepark_unlock_drpepper_3 | skate.Park piece tag (cap.Unlock) in base static/dynamic db | Dr Pepper promo park pieces; the port's park editor treats the tag specially (region rule 82510B18); no data grant. INFERRED: online promo |

Plus: 2 Lua reward names that resolve to no record (`street_multiple` in street_first_stategraph, `sbm_multiple_photo` in photo_univ_01_stategraph; the table spells them `street_multilpe` / `sbm_mulitple_photo`), both DLC_PRODUCT placeholders, so nothing real is lost.

## 7. (d) Cheat / promo / online (never granted by the career, legitimately)

| Item | Mechanism |
|---|---|
| CHARACTERS:z_legend | cheat code 'deadspacetoo' (0x82656198 id 8) |
| CLOTHING_UNLOCK:cac_dlc_unlock_clothing_miraclewhip | cheat code 'dontbesomayo' (id 9) |
| CLOTHING_SPONSOR:cac_promo_drpepper1 | online Dr Pepper promo (code_unlocks drpepper_5); PORT POLICY treats as granted |
| CLOTHING_SPONSOR:cac_promo_ps3_invite | online PS3 demo invite (code_unlocks demo_invite); PORT POLICY treats as granted |
| CLOTHING_SPONSOR:cac_shoe_emerica_promo | Extras Emerica shoe code (code_unlocks emerica_shoe); PORT POLICY treats as granted |
| CLOTHING_SPONSOR:cac_throwback_pack_inventory | cheat id 0 (no text code reaches it; promo path) |
| SKATEPARK_SET:skatepark_unlock_miraclewhip_dlc | cheat code 'dontbesomayo' (id 9) |
| CHALLENGES:film_dwtn_08 | code_unlocks drpepper_2 (Dr Pepper promo) |
| CHALLENGES:hom_dwtn_07_sp | code_unlocks drpepper_1 (Dr Pepper promo) |
| CHALLENGES:photo_dwtn_07 | code_unlocks tmobile_photo_challenge (T-Mobile promo code) |

Five cheat gestures (`gesture_spock/peace/shaka/airguitar/raisetheroof`) and `cac_shoe_etnies_promo` (career also grants it) are also covered elsewhere. In the port: the cheat codes `deadspacetoo` and `dontbesomayo` are implemented; cheat id 0 (`cac_throwback_pack_inventory` + gestures) is unreachable from text in TU3 too; the 4 code-gated CAS names are port policy; the 3 promo challenges and the Dr Pepper / T-Mobile / PS3-invite flows have no equivalent (online-only).

## 8. Other "unlock" calls (not in the 13-category table)

- `TeamBrand.UnlockTier`: 26 distinct team-logo tiers in Lua; the story unlocks 25. Missing: `0213_logo_level_10`.
- `Unlock.MilestoneEarned`: 13 call sites (8 base, 5 DLC); the story earns 10 milestones. `Unlock.UnlockTeammate`: 6 sites, story gets 4 teammates.
- `Progression.UnlockFromPresentation` (7 shared challenge graphs), `DMO.UnlockDMOs` (1), `Service.Has*ServiceBeenUnlockedViaProgression` (2, online service tiers): not unlockables-table items; none fire in the story (they are challenge-graph / online mechanics).

## 9. What I could NOT determine

- INFERRED, not proved: why `otl_complete`, `tutorial_unlock_complete` and `branding_level_10_complete` stay unfired in the port (no ActivateAction literal found for the first two; a 250000-cash kind-5 trigger for the third). I did not trace TU3 to see whether native code activates them, so the three rewards (skate_ambassador, cac_path_tutorial, tier 10) may be a port gap or a retail dead end.
- The new-profile seed list is a call-site scan (43 `Unlock` calls in 0x825046B0..0x82504FFC). Other TU3 callers of `Unlock` (0x82656258.., 0x827003C4..0x8270206C, 0x825050F8, 0x8250549C, and the wrapper callers 0x827CDF2C, 0x827CE030, 0x82839A34, 0x82839C14) pass pre-hashed values, so their names are not recoverable from literals. Cheat / promo / entitlement sites match the notes in `CHEAT_CODES.md` and `cas_unlock_policy.hpp`; the others (`0x8270206C` LOCATIONS, `0x82701A0C` CHARACTERS, `0x827003C4` ENTITLEMENTS, `0x82839C14` REPLAY) were not traced. If they grant a name no table references, it is missing from this accounting.
- Gesture names: the 37-gesture list lives in TU3 code, not db.big; I only know the 36 literals the reset seeds.
- Which `fe_locations` Unlocked=False entries really gate anything (`dist_skateschool`, `dist_stadium_monster`, `gamestart`) follows from the map filter Lua: none of the three is ever listed.
- Park-piece tags for DLC packs come from the newest cumulative static/dynamic db XML in each pack; `cap_*_dwgh_dlc_test` and `skatepark_unlock_dlc_1` look like test tags (INFERRED).
- DLC challenge reward blocks: resolved by actually running the tool over all 375 non-story ids (only `otl_mmcp_01` pays an item); but non-story challenges whose graphs would grant via Lua were not run because their graphs are inactive (a challenge's graph only runs when the challenge is active).
- 545 vs 679 challenge count: not reconciled.

## 10. Method / files (all in the scratchpad `unlocks\`)

`parse2.py` / `career_list.txt` (full story run with `--list`), `nonstory_list.txt` (all 375 other ids completed on a fresh career), `lua_unlock*.py` (symbolic walk of every retail Lua prototype in `private/mission-data/logic/bytecode`, base + 5 packs), `build.py` (classification), `parkdb.py` (park db tags from the pack BIGs via `tools.owned_game.big`), `tu3_callers.py` (call sites in `tu3-mapped.bin`). Nothing in the repo was edited, built or committed.
