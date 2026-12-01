# Call Skater (pause menu > SinglePlayer > Call Skater)

Date: 2026-11-11. Target: Skate 3 Xbox 360 TU3 (the base-XEX / TU3 identity warning in AGENTS.md still applies). Branch `call-skater`,
merged into main as 3f32c55 (2026-11-12).
Labels: **R** recovered from TU3 code or retail data, **I** inferred, **HOST** a port stand-in. Addresses are the mapped image
(base 0x82000000) as seen in a partial-symbol IDB copy (sk83_tu3-callskater.i64, removed after the merge; make a fresh copy under
research/private/tu3/symbols to re-check); the decompiler dumps used below stay in `research/private/tu3/symbols/call-skater`
(`d1` .. `d14`, scripts `cs_dump.py`, `cs_scan.py`, `cs_pat.py`).

User bug (playtest 654014): Call Skater should open the Free Play / Edit Skater set like retail. Retail screenshot: the
"Call Skater" panel on the left with "Teammates:" (Skater 2 .. 5) then "Pro Skaters:" (Andrew Reynolds, Atiba Jefferson, Benny
Fairfax, Braydon Szafranski, Chris Cole, Chris Haslam, Colin McKay, Dan Drehobl, ...), the highlighted skater standing with his
board in the concrete-wall room, footer Select / Back.

What the port did (main d2b340c): the same spawnskater movie in mode 100, pushed over the crossbar in the open world (no set, no
preview), listing "Pro Skaters:" followed by the Free Play roster from its 4th row on (so the starter IP skaters Cuz / Seb / Shingo
under the pro heading); A / X reloaded the district with the new called list straight away. Capture: `research/private/call-skater/`.

## 1. Flow (R)

| Step | TU3 | Address |
|---|---|---|
| Crossbar row | StartHub OnMenuSelect, row kind 37: Flow message **82**, then the SpawnSkater state's mode (+64) = **100**, then push FE state **62** over the crossbar. The Free Play rows (kinds 27 / 28) do the same with mode 200. (Kind 32 sends message 30: not this screen.) | 8261BC30 (cases 27/28, 37), 8261AF30 |
| Message 82 | the game flow (826F9B20) runs StateCAC's picker sub-state (StateCAC table 823460A0): **82706138** `PauseMan::Push(1)`, fade, then **827061D8**: the loading tag on, `cLooseWorldAssetLoader::Add` `data\content/world/models/DIST_CreateSakter_Textures.rx2` + `DIST_CreateSakter.rx2`, `LoadAssets`; after 60 frames and the load: a render setting, loading tag off, FE transition 7, then **82706370** (the running state). Message 83 (Edit Skater) goes to 82705C78 instead. | 826F9B20 case 82, 82706138, 827061D8 |
| Preview | OnMenuHilight **8264DD68** (every mode, 100 included) sends message **0x8D (141)** with the row's group and index; StateCAC's handler **82705E88** case 141 asks the group (vt+44, arg 11) for a CharacterAssetManager load; 82706370 waits for it (8257D6E8), places it (82706BC0) and releases the previous one. | 8264DD68, 82705E88, 82706370 |
| A | OnMenuSelect **8264DB30**, mode 100: when the three LivingMan SkateWith slots are all in use, `OpenPopup` (title `ID_CROSSBAR_SKATE_WITH`, description `ID_CALL_SKATER_LIMIT_REACHED`, one option `ID_COMMON_CONTINUE`, no callback) and the screen stays; else a sound, the group's vt+16 (82559508 -> **827C5C50**: nothing for a skater already in a slot, else the first free slot gets the key and a spawn request), then **8264E3A8** = Flow message **140**. | 8264DB30, 827C5C50 |
| X | ReceiveInput **8264DF18** key 5, mode 100: when the row is called (vt+20, 825598C0), sound 0x55E36C95, vt+24 (82559928 -> 827C6270 clears the slot), message 140. | 8264DF18 |
| B | 8264DF18 key 3 (any mode but 300): sound 0x4CC8B818, message 140. | 8264DF18 |
| Message 140 | **827064D8**: pops FE state 62, loading tag, `UnloadLooseWorld`, the character probe back, the preview released, the saved camera restored, loading tag off, FE transition 7, `TransitionToExit`; StateCAC::OnLeaveState 827060E8 pulls the CAC pause. The crossbar under state 62 re-enters over the world (as Free Play's B, research/FREEPLAY_BACK.md). | 827064D8, 827060E8 |

So Call Skater is the Free Play picker's set and preview flow with a different list and a different A: A calls the skater and
goes back to the paused world with the pause menu open; it does not change the player.

## 2. The list (R)

`cSpawnableSkaterManager` (built 82558438) has six groups, each a listing object with a header string at +4 (GetSkatersData
825B8FE8 emits a heading only for a group with rows, then its rows; vt+40 says whether a name is a localisation id, else it is
passed as "#name" literal):

| Group | Header | Install | Mode 100 |
|---|---|---|---|
| 0 | ID_FREESKATE_YOU_HEADER | | cleared (OnEnter 8264D958 mask &= ~0x21) |
| 1 | ID_CIC_TEAMMATES | 82559EB8 | listed |
| 2 | ID_CIC_COMMUNITY_SKATERS | | cleared when 8245A2D0 (Xbox LIVE) is false |
| 3 | ID_CIC_PRO_SKATERS | 82559970 (children of characters_marquee `pro_skaters`) | predicate 8264D4C8 |
| 4 | ID_CIC_IP_SKATERS | 82559560 (children of `ip`) | predicate 8264D4C8 |
| 5 | ID_PRESET_LISTING_TITLE | | cleared |

**Teammates** (82559EB8, no predicate): team members 0 .. GetNumActiveMembers-2 (827CAEE8 counts the five members' active bytes).
Member i's key is `teammate_0<i+1>` (new-career reset 827CACF8 writes "Teammate" / "teammate_0%i" with i+1; the save holds only the
name and active byte, research/SAVE_CAREER.md 4.1). That key is a characters_marquee collection (`teammates` parent; `teammate_01`
.. `teammate_04` in db.big) whose UInt8 field 0x337CF781F31C8877 is the CAC record slot (1 .. 4). The row's label is the name of the
member whose key matches (82559D10: member i); the rows are ordered by the name of member [slot] (8255A160, StringNoCaseCompare),
a TU3 quirk that keeps member order for the usual names. The preview (8255A038) loads "Teammate%d" from CAC record
0x8309A800 + 23904 x slot (research/SAVE_SKATER_TEAM_GRAPHICS.md). Data check: in every full sample save
(`logos/THE NEW WEBSITE/saves`, 146 of 148) members 0..3 carry the four teammates' names and member 4 is the unused "Teammate";
the player's own name is ProfileData's. So `research/SAVE_CAREER.md`'s "member 0 = the player" does not hold for these names
(the port's `collect_team` writes the player's name into member 0: a follow-up for the team screen, not changed here).

**Pros / IP** (8264D4C8, mode 100): flag 0x1B05CA19 (field 0xCABC362B1B05CA19, true on `pro_skaters`, Cuz and Seb; false on Coach
Frank and the other IP skaters); under `pro_skaters` (parent key low word 0xDF61DE42) it also needs the character unlock (FNV-1 of
the name, category 1, 82503AE0) or the all-characters unlock; or flag 0x1EE6C5AC (field 0x31A41CDD1EE6C5AC, false everywhere).
Teammate collections (flag 0xA3CDBAEA) take a separate branch. Order: the localised names, case-insensitive (82558C90).
Consequences: Coach Frank is never in Call Skater (the retail screenshot has no Coach Frank between Chris Haslam and Colin McKay,
while the Free Play capture has him); of the IP skaters only Cuz and Seb.

## 3. Port (what changed)

- `viewer/examples/pause_menu_host.hpp` `build_call_skater_rows`: the list from db.big at run time (characters_marquee), the profile's
  TeamData and CAC records, the native seeds from the Free Play roster file; rebuilt each time the screen opens
  (`SkateWithScreen::refresh`). Headings through the retail localisation (`ID_CIC_*`). HOST: a row is enabled when its model can be
  had (a pro's marquee.big recipe, as the Free Play rows since `freeplay-characters`; a teammate's valid CAC record).
- 2026-11-12, on the new Free Play pipeline (main 39e8c01, `freeplay-characters`): pros are named as the Free Play picker names them
  (`freeplay_row_model`) and built from the retail marquee.big at load (`marquee_character`, cached in private/cas/marquee); in the set
  Call Skater's rows go through the picker's in-place swap (a worker reads the rested row's skater, `DebugViewer::replace_character`
  swaps him, the set reloads only when a swap fails); called pros in the living world are built from marquee.big too, and every skater
  actor's palette roots take their presentation-skeleton ancestor (`lw::System::skater_skin_parents` ->
  `helpers::presentation_skin_parents`: no stretched faces on called pros).
- `assets/spawn_skater.*` `SkateWithScreen`: A on a called skater still leaves (827C5C50 keeps the slots); the limit popup on
  `popup/sk8popup` (`ChoicePopup`), the screen stays; `left()`.
- `assets/challenge_map.*` `PauseFrontEnd::open_screen_over_set`: closing it closes the front end (no crossbar in the set).
- `assets/create_skater.*` `CasSession::slot_profile_text(slot)`: CAC slot 1..4 as the live builder's profile text.
- `tools/deck_viewer/main.cpp`: the crossbar's Call Skater carries the window to the set (`MapTravelRequest::call_skater`,
  `--call-skater`) with the highlighted row's skater; in the set each highlight that rests 30 frames shows that skater (as the
  Free Play picker); A / X / B leave for the saved spot with the crossbar open and the new `--lw-skate-with` list. A teammate's
  skater is built at run time from its CAC record (`call_skater_model`, cached under `private/cas/teammates/<name>_<fnv64 of the
  profile text>`); the living world takes a called teammate's built model. Without the set (`cas_set_ready` false) the old in-place
  reload stays.
- Also: the set no longer runs the living world (it is a loose world over the paused game) and no longer restores the profile's
  dropped props (`world_spawner::restore` took in props near the origin: an oil drum in front of the camera with some saves, and
  registered the set as an open-world map for the profile writes); `PauseMenuHost::prepare_mode` toggles only a front end that is up
  (`PauseFrontEnd::closed`): leaving the set while Call Skater played its outro opened the crossbar there, and the arrival's
  `--menu-open` toggle then shut it (the world ran unpaused).

## 3a. Checks (2026-11-11, build `.TESTING BUILDS\builds\call-skater`)

Hidden muted runs, each on a scratch copy of a save (`--menu-screen SkateWith --menu-input "|..."`; the first "|" part runs on the map,
the next in the set, one part per scene): captures in `research/private/call-skater/`.

| Run | Result |
|---|---|
| user save, `--all-skaters` | the set, "Pro Skaters:" Andrew Reynolds .. Terry Kennedy (no Coach Frank), "Other Skaters:" Cuz, Seb; Andrew on show holding his board (his stretched face is the freeplay-characters bug) |
| sample save "anything wicked" (four teammates "1".."4") | "Teammates:" 1 2 3 4 above the pros; teammate 1 built from CAC slot 1 (116 ms) on show; down -> teammate 2 built (84 ms) and swapped in |
| A on Andrew | back at the saved spot (FREEPLAY_RESTORE), crossbar open, `--lw-skate-with andrew_reynolds` |
| X on the called Andrew | dismissed, no called skaters |
| B | the list unchanged, crossbar open |
| A on teammate 1 | `--lw-skate-with teammate_01`: the built model loads as a living-world actor; with the pause menu closed the world runs and the log reports 1 AI skater active from tick 2103 |
| three called, A | the ID_CALL_SKATER_LIMIT_REACHED popup over the set ("There are already three skaters called. Please dismiss one before calling another.", A Continue); the called rows carry the movie's check |
| one called, the set | the called row's check and the X "Dismiss Skater" hint in the footer |

Every run SHUTDOWN clean with 0 validation messages; no heading fell back to a HOST string (ID_CIC_TEAMMATES "Teammates:",
ID_CIC_PRO_SKATERS "Pro Skaters:", ID_CIC_IP_SKATERS "Other Skaters:" are in the retail localisation). Release build clean, ctest -j 1
168/168. `freeskate_options_authored_ui` (ctest) gained the Call Skater route: the list
from db.big (no player, no Coach Frank, Cuz / Seb without Shingo, Chris Haslam then Colin McKay), the row pushes the screen, B in the
set leaves without a crossbar, the return opens the crossbar on the Call Skater row, three called + A keeps the screen (limit popup),
A on a called skater still leaves.

## 4. Not done / open

- (Done 2026-11-12: pros from marquee.big, faces through the presentation skeleton, in the set and as called skaters; see section 3.)
- The live SkateWith slot behaviour (where the called skater appears, 827C5C50's spawn request consumer) is the existing living-world
  port's; not re-checked here.
- Community skaters (Xbox LIVE) are not listed (offline, as TU3 offline).
- The X button's "Dismiss Skater" hint and the gamercard line are the movie's own; not compared with a retail capture of a called row.
