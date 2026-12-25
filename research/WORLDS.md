# Worlds, DLC worlds and travel between them

Skate 3 Xbox 360 TU3. How the game names, loads and travels between its worlds, and how the port does it. Evidence labels:
RECOVERED (read in TU3 code or data), INFERRED, PROVISIONAL. Base-XEX/TU3 identity warning unchanged (PROJECT_MEMORY.md).
Detailed reports with tables and decompiles (2026-11-02/03, side-session notes folder of session local_381e03af):
`maps-world-inventory.md` (+ `maps-world-inventory-data/`), `maps-pipeline.md`, `maps-tu3-travel.md`.

## 1. The world registry (RECOVERED, data)

`world` attrib class (`BC69C54E6E102D88`, db.big `data/db/skatercollections`, plus each DLC package's own db). Fields used (by id; the base
export names some, the DLC export none):

| field | id | meaning |
| --- | --- | --- |
| WorldStream | 2A655E8A29C1F642 | folder under `data/content/world/stream/`; the map converter names the map after it (`DIST_` dropped) |
| archive name | 295C85D2B2997ED3 | `worldDIST_X.big` (virtual for DLC: the stream lives in the package `.big`) |
| render location | 7E23D10785C43717 | RefSpec to `render_locations` (sun, fog, colour cube, exposure, bloom, sky anchor) |
| start locator | 3735C5C12E8E7AE1 | park start (`Z_MegaPark_SkatePark`, `Z_SP_DT_Start`, `Fn_Start_Zen` ...) |
| IsSkatePark | 0C54AD24155E3220 | park worlds (hash-confirmed against the Lua that reads it) |
| AllowInSkateParksTab | 887AB7600B7FA9A0 | the skate.Park Locations tab shows the world |
| title | 095E1D9778F0C6F4 | localized world name |

Variants (`dist_megapark_full`, `_empty`, `_heatmap`, `dist_startpark_progression` ...) inherit WorldStream from their park through
`parent_key`, so every variant loads the same stream; the `.park` file (field 79B248E8469DC5DA) decides the placed objects.

17 loadable worlds: base University, DownTown, Industrial, SkateSchool, MaloofMoneyCup, BlackBoxPark, StartPark (PCU Training), MegaPark
(Stadium), DownTownSkatePark, IndustrialSkatePark (Team HQ); DLC MaloofMoneyCupDLC (Maloof Money Cup 2010 NYC), AGPark (The Art Gallery) and
Zen (Zen Plaza) [San Van Party Pack], SanitariumDLC (After Dark), BackLotParkDLC and DownTownSkateParkNightDLC [Skate.Create Upgrade Pack],
DLC_DW_MegaCompund (Danny Way's Hawaiian Dream). `dist_dannywaydlc`, `dist_test_dmo` and `dlc_rob_fantasy_plaza` have no stream anywhere.

Render locations: Maloof and Black Box inherit `default`; the parks have their own (`megapark`, `startpark`, `downtownpark`,
`industrialpark`); four DLC worlds use `default`. `sanitarium`, `backlotpark` and `downtownpark_night` are referenced by three DLC worlds
but defined in no database (base or any DLC pack): retail has the same hole and renders those worlds with `default` (sun, fog, colour
cube, exposure, bloom; 2026-11-04 recheck of base db.big, all 9 packs' vaults and the TU3 package). Night comes only from the baked world
data and the sky: the world record names its own sky model / textures (fields C7A0A84F018E87BA / 2A0BF629355AFB15, read by sub_828A1460):
After Dark `world/models/DIST_skyboxnightdlc` (player1p pack), Downtown Night `DIST_skyboxnightcreate` (creator pack, the same mesh and
texels), Back Lot the default day `DIST_skybox`. A `night` render-location flag exists in code (sub_82800F20 -> material_charattributes/night,
`_night` material names) but no data sets it.

## 2. Travel in TU3 (RECOVERED, code; maps-tu3-travel.md)

- Challenge Map > Locations row: a fade-out, no confirmation, then `cTeleportManager::TeleportLocalToWorldLocation(fe_locations.World key,
  fe_locations.location, onboard 0, large 1)` (82864628). Same world -> `TeleportLocalPlayer`; another world -> `StateMessage_TeleportToPosition`,
  loading state 7 (unload, BigFileMan unload / load), then `SendTeleportMsg`.
- Challenge "Go there": the same call with the challenge's MapStartLocation (else World / Location), plus session-marker messages.
- Arrival (`SkaterManager::OnCommand` case 5, 82597A70): ray from 0.75 m above the locator 500 m down, +0.15 m on a hit; stance from the
  profile; `Actor::Teleport` with the locator matrix as is -> Teleporting 702; `TeleportPlayerNow` 82DB8998 takes row 2 (Z) with Y zeroed
  as the deck forward (up = +Y). `onboard` 0 (map rows, "Go there"): FillPhysOut 82D43280 publishes State8 = 500, a 3-tick State77 dismount
  follows and the skater arrives standing off the board; `onboard` 1 (Lua teleports) arrives riding (100). Velocities are zeroed
  (SkateboardBody::TeleportReset 82C0D680). No teleport cancels the active challenge itself; a world change unloads the activities.
- A missing render_locations collection: `Class::FindCollection` 82B6DE10 returns null and sub_827950A8 falls back to `default`
  (or `freeskate` when `Character::MVManager` (+0x44) is active: the model-viewer / CAS mode, never gameplay).
- Walk-in travel exists only as `teleports` challenges (ChallengeType 45, Lua stategraph `teleport`: initial, setup_teleporter,
  wait_for_teleport_volume, wait_for_confirmation, teleporting). Entering the TeleporterTrigger volume shows the sign-up HUD; D-pad Up
  (SignUpHUD::UpdateDPadUp 826660F0) posts cMsgTeleporterSignUp; the Lua shows a yes/no popup; Yes calls
  `Teleport.ToWorldFileLocation(TeleportExitLocation)` (82D5C8F0). Links: University <-> Stadium, PCU Training, skate.School; Downtown <->
  Downtown park; Industrial <-> Team HQ; skate.School "Back to the top" (same world). University, Downtown and Industrial are joined only by the map.
- `TeleportExitLocation` item (32 bytes): world RefSpec (class, key, extra), then the exit locator name as a byte offset into the challenge's own
  `challenge_local_data/<id>.bin` string pool. `TeleporterTrigger` (16 bytes): pool offset of `"<stream>|<volume>|0x<id>"`, 0, volume instance id.
- The TeleporterTrigger box counts any part of the skater (TriggerEnterMsg 82C74290 comes from the physics trigger, not from a point): the Mega
  Compound's first box hangs 1.2 m above the ground. The port tests his body (`Volume::overlaps`); until 2026-12-25 it tested his feet.
- Where he arrives: the exit locator's spawn slot 0, not the locator (TeleportLocalToWorldLocation 82864628 calls the location manager's vt+4,
  GetSpawnLocation 82910DC0, with the local player's index). The locator is the way back's own spot. The slot lies 1.5 to 24 m from it, and for the
  Skate School's four at the top of the school: until 2026-12-25 the port used the locator, 10 to 20 m under the ground there, and he fell.
- DLC: `DLC::Manager::EnumerateContent` (825810B0) mounts each package (`dlc<hash32>:`) and adds every `*.big` at its root; db vaults come in
  through `dlcbig:data\db\*.vaultlist.xml`. A DLC world is a vault-added `world` record (child of `default_dlc`) plus its streams.

## 3. The port

Data (all ignored, private/):
- Base maps: the recomp install's `maps/<World>.skate`. DLC maps: `private/maps/<World>.skate`, converted with the reference converter
  `convert_map` (read only) from each DLC `.big` hard-linked as `world<Stream>.big` (session scratchpad script `dlcconv/convert_dlc_maps.py`;
  Zen staged as `worldDIST_Zen.big` so its label is Zen).
- `tools/mission_data/export_dlc.py` -> `private/mission-data/dlc/<package>/` (each pack's db collections, English strings, locators).
- `tools/mission_data/prepare_district.py --all-worlds` -> `private/missions/University.s3mission` (S3MIS009: every world's challenges,
  the 11 Locations groups in retail order incl. the DLC listings, the skate.Park group by the retail filter `IsSkatePark && AllowInSkateParksTab`
  at each park's start locator, each `teleports` challenge's exit) and `private/missions/worlds.tsv` (the resolved world table).
- Skies `private/retail-sky/<World>.s3skater` (tools/prepare_retail_sky.py; base from the install's native-skies, AGPark / Zen /
  DLC_DW_MegaCompund / MaloofMoneyCupDLC from `skate 3 map file/work/authored_skies`; SanitariumDLC / DownTownSkateParkNightDLC /
  BackLotParkDLC from tools/prepare_dlc_skies.py, which applies TU3's missing-render-location fallback); frames `private/<World>.s3frames`
  (skate3_world_frames); living world for DownTown and Industrial (research/LIVING_WORLD.md commands).

Code:
- `viewer/examples/world_directory.hpp`: worlds.tsv; find(world | stream | stem); map() searches the current map's folder, every map
  folder the run loaded from before (FreePlaySession::map_dirs), the installed maps beside `--anim-assets` (`<install>/maps`),
  `private/maps`, `private/missions/city-maps/maps`. Until 2026-11-04 only the first and the last two: from inside a DLC world (whose map
  is in private/maps) every base-world Locations / challenge row lost `can_travel`, so the details pane drew no "Teleport" option
  (TU3 sub_82648468 gives every `world` / `fe_locations` row ID_COMMON_TELEPORT).
- `tools/deck_viewer/main.cpp` ("==== worlds ===="): render location from the world (missing collection -> `default`, as sub_827950A8);
  park crossbar mode from IsSkatePark; the mission district = the map's WorldStream; Locations /
  skate.Park / Party Play / ParkSetup travel through the directory; walk-in teleports (cross-world reload at the exit locator, same world in
  place); a park loaded without a destination starts at its start locator; a location / exit locator's heading becomes the deck heading
  (`atan2(Z.x, Z.z)` of the locator, INFERRED axis).
- `viewer/examples/mission_host.hpp`: park rows (`park:<world>`), teleport volumes, the sign-up HUD prompt for a teleport (the TU3 yes/no
  popup is not ported: D-pad Up travels). `restore_career` re-applies the DLC part of the career start (challenges of DLC worlds, actions
  they complete) unless completed / fired: TU3 re-activates every unfired persistent action at career load (827CEA60), so a save made
  before a pack's starting action fired still gets its challenges (log `CAREER_DLC_START`; INFERRED mapping).
- `missions`: Mission::TeleportExit, S3MIS009 reader.

## 4. Gaps

- (Closed 2026-11-04) The three undefined DLC render locations are undefined in retail too (`default`, as the port does); their skies are
  generated (tools/prepare_dlc_skies.py). Still open: dynamic objects (the skater) are lit as by day in the night worlds; TU3 lights them
  from the world's baked light probes (`mUseWorldLightProbes`, INFERRED), and no port code reads `private/maps/*.irradiance`.
- DLC challenges: in the bundle (95), activated by the packs' starting graphs (INFERRED trigger); their completion chains beyond the single-step
  actions are not ported. DLC frames: done (WorldArchive(WorldStreamLocation)).
- DLC world map icons (their tMapInfo is not in world-mapinfo.tsv); the teleport yes/no popup; walk-in teleports keep the HOST drop
  (1 m above the exit locator, on board) instead of the Actor::Teleport route.
- Public build: DLC maps are derived from the player's DLC packages, which the playtest bundles (mates-only).
