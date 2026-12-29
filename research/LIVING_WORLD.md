# Living world (pedestrians, vehicles, A.I. skaters)

Sections by area: Data (placement/census/behaviour), Runtime (spawner/actors), Models (this section: converted viewer bundles).
Evidence labels: RECOVERED / INFERRED / PROVISIONAL / DERIVED.

## Data (placement, census, road network, waypoints, A.I. skater paths)

Status 2026-10-30, district University. Read-only extraction from the user's own game data plus the TU3 listing. Evidence labels:
RECOVERED (read from data or code, address/offset given), INFERRED (reason given), UNRESOLVED. Items marked (delegated) were read
from TU3 code by a delegated reader; their data-level claims were re-checked (see "Verification"), their code-level behaviour
claims were not read a second time except where a spot check is named.

### Where everything lives

| Data | Game file | Record / vault class | Output (git-ignored `private/livingworld/`) | Tool |
|---|---|---|---|---|
| Region layers (npc / vehicle census, guard areas, ...) | `content/worldDIST_<D>.big` `cSim_*.xsf` | Sim arena records 0x00EB000F / 0x00EB0010 / 0x00EB0011 (`tWorldPainterLayerData`, `...QuadTreeData`, key table) | `<D>.regions.json` (raw quadtrees), `<D>.json` (merged rectangles) | `extract_regions.py`, `extract_living_world.py` |
| Census, groups, categories, entities, models, AI characters | `big/db.big` `skaterschema` + `skatercollections` (+ `skatercollections_summaryreport.txt`, which carries every class and collection name) | `livingworld_census`, `livingworld_categorygroups`, `livingworld_entitycategories`, `livingworld_entities`, `livingworld_models`, `ai_characters`, `ai_character_groups`, `ai_skater_profiles` | `<D>.json` | `extract_living_world.py` |
| Road network (cars, and the pedestrian road nodes) | cSim streams | Sim arena record 0x00EB0013 `pegasus::tRAINData` | `<D>.rain.json` | `rain_data.py` |
| A.I. skater paths | cSim streams | Sim arena record 0x00EB0014 `pegasus::tAIPathData` | `<D>.aipaths.json` (26 MB), `<D>.s3aipath` (packed by another tool) | `aipath_data.py` |
| Pedestrian waypoints, DMO instances, locators | cSim streams | 0x00EB001A `tWayPointData`, 0x00EB001D `tDMOData`, 0x00EB0009 `tLocationData` | `<D>.waypoints.json` | `waypoint_data.py` |
| Pedestrian behaviour | `big/miscload.big` `data/state/livingworldentities/pedestrian/{aigraph,plugin,...}`, `data/livingworld/PluginDescriptor/*.xml` | state graphs / plugin XML | (read in place) | - |

Regenerate (Windows; `--game-root` is the folder that holds `content/` and `big/`, i.e. `...\skate 3 data\game\data`; every command is read-only on the game data):

```
set PYTHONDONTWRITEBYTECODE=1
set PY=M:\Skate 3 Modding and saves\Native build\skate 3 recomp\target\package-venv\Scripts\python.exe
set SRC=M:\Skate 3 Modding and saves\Native build\skate 3 recomp
set DATA=M:\Skate 3 Modding and saves\Native build\skate 3 data\game\data
"%PY%" -B tools\livingworld\extract_regions.py     --setup-source "%SRC%" --game-root "%DATA%" --district University --out private\livingworld\University.regions.json
"%PY%" -B tools\livingworld\rain_data.py           --setup-source "%SRC%" --game-root "%DATA%" --district University --out private\livingworld\University.rain.json
"%PY%" -B tools\livingworld\aipath_data.py         --setup-source "%SRC%" --game-root "%DATA%" --district University --out private\livingworld\University.aipaths.json
"%PY%" -B tools\livingworld\waypoint_data.py       --setup-source "%SRC%" --game-root "%DATA%" --district University --out private\livingworld\University.waypoints.json
"%PY%" -B tools\livingworld\extract_living_world.py --setup-source "%SRC%" --game-root "%DATA%" --district University --out private\livingworld\University.json
```
(each is a few seconds; `extract_living_world.py` embeds the summaries of the other three when their files exist, so run it last. The
other districts work with `--district DownTown|Industrial`.) `tools/livingworld/arena_streams.py` is the shared stream reader.

### Sim stream and arena records (RECOVERED)

`worldDIST_<D>.big` holds an ATOC index `DIST_<D>_Sim.xst` and one SFIL file per 100 m cell `cSim_<x>_<z>_high.xsf` (x,z = cell
centre in world metres) plus `cSim_Global.xsf`. All 1013 University Sim assets have ATOC processor 0xAB329A6A and are RW4 arenas
(big-endian: u32 record count at 0x20, u32 directory offset at 0x30, 24-byte directory entries `(offset, ?, size, ?, ?, type)`).
Type ids are registered by `pegasus::RegisterArenaTypes` (82961660: the id with its Unfix / Refix / Fixup function addresses) and the
asset handlers by `cProcessArenaAsset::cProcessArenaAsset` (82C990A8). University counts (records / bytes):

| Type | TU3 name (evidence) | n | bytes | Living-world role |
|---|---|---|---|---|
| 0x00EB000F / 10 / 11 | `tWorldPainterLayerData` (Unfix 82964AF8) / quadtree / key table; `ProcessWorldPainter` 82C9B1B0 | 739 each | 11.8 K / 1.06 M / 27.8 K | region layers |
| 0x00EB0013 | `tRAINData` (Unfix 829627B0), `ProcessRAINData` 82C9B3A0 | 12 | 184 K | road network |
| 0x00EB0014 | `tAIPathData` (Unfix 82964EE0), `ProcessAIPathData` 82C9B4F0 | 99 | 7.97 M | A.I. skater paths |
| 0x00EB001A | `tWayPointData` (Unfix 82964680), `ProcessWaypointData` 82C9B3F0 | 23 | 68.5 K | pedestrian waypoints |
| 0x00EB001D | `tDMOData` (Unfix 82961078), `ProcessDMOData` 82C9B540 | 162 | 206 K | dynamic map objects (locators + the DMO census: research/WORLD_DMOS.md) |
| 0x00EB0009 | `tLocationData` (Unfix 829625C8), `ProcessLocationData` 82C9B350 | 111 | 33 K | named locators |
| others | tInstanceData 0x0D (606), tCModelData 0x0A (301), tSpatialMap 0x20 (306), tTableOfContents 0x0B, `tSplineData` 0x04 (121, 4.0 MB, grind / rail splines), RW resources 0x80001/4/6 | | | not living-world data |
| navmesh | **NavPower navmesh tiles 0x00EB0027** (228 records: 105 tiles, 123 empty stubs; 3.0 MB) | Sim registry 0x26, `Simulation::RegArena` 8285AC70 case 0x26 -> add tile `sub_8292E0C0` -> load `sub_8293B620` | `<D>.navmesh.json` -> `<D>.s3navmesh` | `navmesh_data.py`, `pack_population.py` |

NOT present in University: `tNavMeshData` 0x00EB0012 and `tNavMesh2Data` 0x00EB0022, `tEmitterWayPointData` 0x00EB001C. The pedestrian navmesh is
the NavPower record 0x00EB0027 ("Pedestrian navmesh" below; the 2026-10-30 pass looked only for 0x12 / 0x22 and wrongly concluded there was none).

### Region layers (census)

Layer record (0x00EB000F): u32 quadtree record index, u32 key-table record index, u64 layer-name hash (Bob Jenkins lookup8 with the audio
seed; names in `audio_formats.REGION_LAYERS`). Quadtree record (0x00EB0010): vec2 centre (x, z), vec2 half size, u32 node count, u32
node offset, nodes of 5 x u16 (four child indices, then the key index; child 0 = 0xFFFF marks a leaf, key 0xFFFF = no key). Key table
(0x00EB0011): u64 keys stored low word first. Tiles are 128 m (half size 64), leaves go down to 2 m (depth 6). Child order: index 0 =
(-x,-z), 1 = (-x,+z), 2 = (+x,-z), 3 = (+x,+z), taken from the old reader and the inclusive-bounds search in `WorldPainter::DoQuadTreeLookup`
(82C0F0B0, reads `lhz` children at +0/+2/+4/+6 and the value at +8 of each 10-byte node). The layer index the game passes to
`LayerMan` is the position in `REGION_LAYERS`: 2 = livingworld_npc_census, 3 = livingworld_vehicle_census (`CensusMan::GetPointCensusInfo`
826B8A28 calls `LayerMan::GetKey` 82C0EAC0 with 2 or 3).

**Coordinates (RECOVERED by lookup)**: the layer boxes are in the same world space as the map and viewer: x/z metres, y up, no flip, no
offset. A point at the Observatory locator (-553, -831.1) resolves to npc census `observatory`; the viewer spawn (294.6, -432.6) to
`campus`; both lie in vehicle census `univ`. Layer keys are `hash64(collection name)` of a `livingworld_census` record, with the vault hash
`vlt.hash64` (Jenkins lookup8 variant; `hash64('univ') = CF4DF7676CDC60DE`, `'campus' = BDBD9B6F39FCBA81`, `'observatory' = 445CE02DD9797B7B`).

University layers (`private/livingworld/University.json` `layers`; merged rectangles are `[x0, z0, x1, z1]` metres):

| Layer | Tiles | Keys | Area | Rectangles |
|---|---|---|---|---|
| livingworld_npc_census | 131 (x -576..832, z -960..704 tile centres) | `campus` 177,888 m2 (bbox x -198..478, z -540..358); `observatory` 12,432 m2 (bbox x -566..-432, z -892..-772) | 190,320 m2 | 1345 + 37 |
| livingworld_vehicle_census | 74 | `univ` 967,676 m2 (bbox x -612..388, z -922..360) | | 12 |
| livingworld_security_guard_areas | 15 | none: every tile is an empty single leaf | 0 | 0 |
| livingworld_dmo_safety | not present in any University cSim stream (also absent from DownTown and Industrial) | | | |

Other layers present (catalogue only, in `other_layers`): audio_ambience 151 tiles, audio_emitters 122, audio_reverb 135,
district_locations 111 (the names of the places on screen: CAREER_STORY.md 74). Outside any painted rectangle the lookup returns no key; `GetPointCensusInfo` then keeps the default key
`hash64("default")` and count 0, i.e. no census (RECOVERED, 826B8A28-826B8A74).

### Census chain: key -> count, group, categories, entities, models

All of this is in `skatercollections`; **the entity records ARE in the shipped db.big** (the 2026-10-28 handoff note said they were not
because it only had `names.txt`; the vault's own `skatercollections_summaryreport.txt` lists every `/<class>.class/<collection>.xml`, and hashing
those names resolves all 6849 rows, 0 unresolved). Record layouts (RECOVERED from the stored bytes; types named by the vault schema):

* `livingworld_census/<key>` field `tLWCensusEntry` (32 B) = `RefSpec` (24 B: u64 class hash, u64 key hash, u64 collection hash = 0) of the
  `livingworld_categorygroups` group + `u32 count` + 4 pad. University: campus 15, observatory 6 (peds), univ 10 (vehicles; parent `sk83`).
* `livingworld_categorygroups/<group>` field `tLWGroupEntry[]` (32 B each) = RefSpec of a `livingworld_entitycategories` collection + `f32 probability` + 4 pad.
* `livingworld_entitycategories/<category>` field `Attrib::RefSpec[]` (24 B each) = `livingworld_entities` members.
* `livingworld_entities/<name>` (parent chain, e.g. `skater_male01` -> `skater_male` -> `regular` -> `pedestrians` -> `default`): `Model` = RefSpec into
  `livingworld_models`; text `Hash_BD8F02BA1986215A` = display label ("Skater Male"); the entity-factory key used by the spawner is `hash64(entity name)`.
* `livingworld_models/<model>`: text `Hash_62F7C585686F3371` = recipe name (INFERRED meaning; validated: every non-empty value exists as
  `data/content/recipe/livingworld/<n>.recipe` or `recipe/vehicle/<n>.recipe` in `content/livingworld.big`), `Sk8::Audio::eSk8Characters` voice id.
* Effective cap: `int(count * scale)` with `scale` = float at `CensusMan` +136 (pedestrian layer) or +140 (vehicle layer), both set by one
  constant in the constructor (826B6EC0/EC4) (RECOVERED, GetPointCensusInfo 826B8B58-826B8B78). The writer of the scalar (the Free Play
  pedestrian/traffic option? `FreeSkateOptionCmdTranslator::GetPedestrianSetting` 825AD6F8 / `GetTrafficSetting` 825AD680) was not traced (UNRESOLVED).
* `livingworld_census_ranges/{pedestrians,vehicles,props,dynamicobjects}` hold two `tLWCensusCircle` values (five floats each; raw in
  `census_ranges_raw`; field meaning UNRESOLVED, INFERRED to be spawn / cull radii in metres: pedestrians 50/80/90/20/80 and 50/60/70/0/45).

University result (`University.json` `census`; "recipe" files exist in livingworld.big unless noted):

| Census | Count | Group -> category (probability) | Entities |
|---|---|---|---|
| npc `campus` | 15 | `campus` -> `campus` (1.0) | 23: tourist_male01-03, tourist_female01, tourist_female_02 (sic), teenage_male01-03, teenage_female01-03, skater_male01-03, skater_female01-03, male_ambassador_big, jock01-03, bum03, female_granny_1. `skater_male03` / `skater_female03` have an empty recipe string (no model; UNRESOLVED how the spawner treats them) |
| npc `observatory` | 6 | `observatory` -> `observatory` (1.0) | 13: adult_male01-03, adult_female01-03, tourist_male01-03, tourist_female01, tourist_female_02, business_female01, business_male01 |
| vehicle `univ` | 10 | `univ` -> hatchbacks .125, minivans .1, muscles .075, pickups .125, sedans .2, sports .15, taxis .125 (sum 0.9, not 1.0) | 13: hatchback01 (hatchback_01), minivan01, muscle01 (muscle_car_01), pickup01-02 (pickup_truck_01/02), sedan01-04 (fourdoor_sedan_01, sedan_4door_02/03, older_sedan_01), sports01-03 (sports_car_01-03), taxi01 (taxi_sedan_01) |
| (not referenced by a University region) `university` | 20 | `university` (parent skate3): ped_class_adult .15, jock .2, tourist .1, skater .15, teenager .25, business .1, bum .05 | 14; fields 7.5 and 7.0 (raw); role UNRESOLVED, INFERRED to be the district-wide default census |

The six previously unnamed entity keys of the 2026-10-28 note are `teenage_male01-03` / `teenage_female01-03`. `skater_*` census entities
are **pedestrians dressed as skaters** (`male_skater_N` / `female_skater_N` models, Pedestrian state graph), not A.I. skaters.

### Road network (RAIN): where cars drive (and the pedestrian road nodes)

TU3 names: `Sk8::LivingWorld::RAINMan` (826B1010; `AddRAINData` 826B1B28 loads a `tRAINData` arena), `RAIN::SuperRoad / Road / Segment /
Intersection / Pin / Passage / PedRainNode / TrafficLight / LWRainPoint`, data types `pegasus::tRAINData / tRAINSuperRoad / tRAINRoad /
tRAINIntersection`. Cars: `Vehicle::AddToRoadNetwork` 82C3D230, `UpdateOnFollowLaneTargetTransform` 82C3EEE8,
`UpdateOnLaneChangeTargetTransform` 82C3F0C8, `UpdateOnIntersectionTargetTransform` 82C3F1D8, `SuperRoad::GetNearestMostEmptyLane` 82E14B38,
`FindBestParkingSpotDistance` 82E14CF8. Pedestrians use it too (see below). Big-endian record, offsets from the record start
(`rain_data.py` docstring is the canonical copy; layout verified: 0 issues on all 12 records):

```
tRAINData   +0x00 vec4 aabb_min (w=1)  +0x10 vec4 aabb_max   world metres
            +0x20 u32 n_intersections +0x24 u32 n_roads +0x28 u32 n_superroads
            +0x2C u32 intersections_at +0x30 u32 roads_at +0x34 u32 superroads_at (offsets from the record start)
            arrays: intersection 608 B, road 160 B, superroad 64 B; nested arrays follow, 16-byte aligned, padding 0xDE
tRAINSuperRoad 64 B (a street = chain of roads)  +0 u64 id  +8 u64 link_a (intersection id)  +0x10 u32  +0x18 u64 link_b  +0x20 u32
            +0x24 f32 length_m  +0x28 f32 lane_width_a +0x2C f32 lane_width_b  +0x30 f32 speed_limit_mps  +0x34 u32 lanes_a  +0x38 u32 lanes_b
tRAINRoad 160 B  +0 u64 id  +0x08 pin A (56 B)  +0x40 pin B (56 B)  +0x78 u32 segment_count +0x7C ptr (rel. to the road) to segments
            +0x80 f32 speed_limit_mps  +0x84 u32 lanes  +0x88 f32 lane_width_m  +0x8C f32 length_m  +0x90 f32 start_distance_m
            +0x94 u32 start_segment_index  +0x98 u64 superroad_id
  tRAINPin 56 B: +0 u64 neighbour id (0 = none; a road id or an intersection id)  +8 u32  +12 u32  +0x10 u32 count  +0x24 five u32 rel ptr slots
tRAINSegment 224 B  +0x00 p0 +0x10 p1 +0x20 t0 +0x30 t1 (vec4, w=0; cubic Hermite, tangent = unit direction * length)
            +0x40 f32 length_m  +0x44 u32 16  +0x48 ptr (rel. to the segment) to f32[16] cumulative arc length at uniform t
            +0x50 4 x vec4 road-edge points [left p0, right p0, left p1, right p1]  +0x90 4 x vec4 edge tangents  +0xD0 f32 end distance from road start
tRAINIntersection 608 B  +0x00 4+4 vec4 corner points  +0x80 4 pins (in)  +0x160 4 pins (out)  +0x240 f32 speed_limit_mps
            +0x248 u64 intersection id  +0x250 ptr (rel.) to passages  +0x254 u32 passage_count
tRAINPassage 112 B  Hermite curve (as a segment, +0..+0x4F) + f32 value, 3 x u32 (INFERRED width and pin indices 0..3)
```
Evidence for the layout: `tRAINData::Unfix/Fixup` 829627B0/82962890 with element fixups 82962958 (road), 82962B20 (intersection), 82962A40;
which array is which from `AddRAINData` (826B1B28: 160-byte elements go to `ConnectItem(Road)`, 608-byte ones are looked up with the u64 at +0x248
and hashed, the 64-byte ones are `SuperRoad(tRAINSuperRoad*)`, 82E14158), `Intersection::Intersection` 82E10FD0 (pins at +0x80 / +0x160, passages
at +0x250/+0x254), `Road::Road` 82E13560 (builds `Segment`s from the 224-byte array). Field meanings of the floats follow the values
(4.0 m lanes, 13.889 m/s = 50 km/h roads, 8.333 m/s = 30 km/h intersections); lane counts / `n_a` / `w8` / `w12` and the pin pointer slots are
INFERRED or raw. Hermite evaluation `p(s) = h00 p0 + h10 t0 + h01 p1 + h11 t1` is INFERRED from the tangent magnitude (= segment length) and from
`Road::EvaluatePosition` 82E13B78 / `Segment::EvaluateTransform` 82E13E80 taking a distance and a lane offset.

University (`University.rain.json`): 12 cells (x -150..350, z -150..350), 26 roads, 4 unique superroads (25 stored copies), 4 intersections
(4 passages), 605 Hermite segments, 2318 m of centre line; speed limits 13.889 and 8.333 m/s, lane widths 3.9 / 4.0 m. All 52 road pin neighbour
ids resolve (44 to roads, 8 to intersections). This is a SMALL network: the campus streets near the middle of the map, not the whole district
(the vehicle census rectangle is far larger than the RAIN coverage; roads outside the 12 cells do not exist in the data).

**(Superseded 2026-10-31: pedestrians walk the NavPower navmesh, see "Pedestrian navmesh"; the RAIN pedestrian code below is dead for census pedestrians.)** Pedestrians have no separate walk network. `Road::PopulatePedData` 82E13880 and `Intersection::PopulatePedData` 82E11520 build
`PedRainNode`s from the road / intersection pin ids at load; `RoadNetworkTargetIterator` (82E2F3A0..82E30E24: `Start`, `FindForwardValidRAINNode`,
`IsCrossingStreet`) walks them and `NavTargetList::GenerateTargets(Vector3, Vector3, Vector3)` 82E13328 generates navigation targets from road geometry (sidewalk offset: INFERRED, not read). The Wander graph
(`pedestrian/aigraph/pedestrian_wander.xml`) has a `Road` substate (`HasRoadWanderTarget`, `pedestrian_usecrosswalk.xml`: `IsEnteringCrossWalk`,
`WalkSignSaysGo`, `UseCrossWalk`) and a `NoRoad` substate (`CheckForRoadTarget`, `NoRoadWander`): away from a road a pedestrian wanders
with physics navigation inside the census region, with no stored path (the `NoRoadWander` target choice was not traced: INFERRED). No
NavMesh exists in the University streams (see above), and no pedestrian waypoint chain other than the gathering / prop waypoints below.

### Pedestrian waypoints, DMO instances and locators (delegated, data-level re-checked)

`tWayPointData` (0x00EB001A; Unfix 82964680, Fixup 82964790; `WaypointGroup::SetData` 82E1C880): header 0x20 B = u32 group_count, waypoint_count,
string_count, ptr groups (0x20), ptr waypoints, ptr strings, 2 zero; groups 96 B (vec4 position, vec4 aabb_min/max = waypoint extent +-1 m, u64
group_uid (UNRESOLVED), u64 dmo_guid, u64 class hash = `hash64("livingworld_props")`, u64 kind hash = `hash64("waypoint_vendingmachine"|"waypoint_usetrashbin")`,
u32 waypoint_count, 3 string/pointer slots); waypoints 48 B (vec4 position, vec4 unit orientation, u32 index, 3 pointer slots). Strings are
`0x<dmo_guid>::<instance>|<prefab>|<group node>|<locator>`. Lock state is runtime only (`Sk8::Waypoint` +52).
University: 23 records, 37 groups, 357 waypoints = 20 trash-can groups (17 waypoints each: 1 position + 16 `Grab_VectorLocator`, kind
`waypoint_usetrashbin`) and 17 vending-machine groups (1 waypoint each, `waypoint_vendingmachine`); every `DMO_UN_GarbageCanSquare` and every
vending-machine DMO instance has a group; the group dmo_guid always matches the `guid` of a `tDMOData` entry of the same cell. Benches,
newspaper boxes and the other kinds come from DMO model hotpoints at runtime (`LWDynamicObjectModel::InitializeHotpoints` 82C4E128), not from
stream data. Kind -> behaviour: `livingworld_props/<kind>` text names `livingworld\PluginDescriptor\<x>.xml` (`BehaviourPlugin UseWorldProp` +
`TransferExpression`), which runs `template/moveontowaypoint.xml` (WAYPOINT_TO_LOCK First, PRECISION_DIST 2.25, STOP_DIST 0.75, TARGET_OFFSET -1 for
vending machine; walk speed 2.0 then 1.0; `sit` +1.0) - full table in `University.waypoints.json` `waypoint_kind_plugins`.
`tDMOData` (0x00EB001D): header 0x20, 128-byte entries (4 vec4 matrix rows, aabb, u64 id_a, u64 guid, u64 model_id, u32 slot, ptr name); 162 records,
479 entries, 49 instance kinds (GarbageCanContemporary 63, SOHO_GarbageCan 38, NewsPaperBox 36, Bench_DMO 22, ...). `tLocationData` (0x00EB0009):
128-byte entries (matrix, aabb, name `HM_UN_locator<N>`, type "world"); 111 records, 202 locators.

### A.I. skaters

* **Census**: none. A.I. skaters are not census entities (the `skater_*` census entities are walking pedestrians).
* **CORRECTION 2026-11-12c**: these nine are challenge characters, not the ambient free-skate skaters; TU3 draws those from the
  usable `characters_marquee` records (the pros, Cuz, Seb): "Third request 2026-11-12c" at the end of this file.
* **Characters (RECOVERED, vault)**: `ai_character_groups/ambient_skaters` lists 9 `ai_characters` `ambient_skater_01..09`; each references an
  `ai_skater_profiles` collection (06 -> `ambient_skater_05`, 07 -> `ambient_skater_05`, 08 -> `ambient_skater_04`, 09 -> `ambient_skater_03`; every one
  resolves to `Sk8::AIPath::EAISkater` = 51 through its parent chain) and a
  `characters_marquee` record whose text `Hash_6C9F05D8DBE7A492` is the marquee recipe `ai_skater_NN` (`content/marquee.big` `recipe/marquee/ai_skater_01..09`;
  the 9 recipes of `private/menu/skater-roster.json`). Other groups: `ambient_street_group`, `ambient_vert_group`, `ambient_race_group`, `generic`, `pro`, ...
  (193 profiles, 179 characters in total). `ai_skater/default` holds ~40 numeric tuning floats (names UNRESOLVED).
* **Placement (RECOVERED, delegated)**: ambient A.I. skaters appear on recorded paths. `AISkaterManager::UpdateAmbientSkatersSpawning` 8245C548 allows
  `5 - active A.I. skaters` (checked: `subfic r11,r29,5` at 8245C5C8) under a second cap, asks `PathManager::GetPathsInDistanceRange` 82459480 around the
  players (outer range 30 m or 90 m), scores each (profile, path) with `CalculateAmbientPathScore` 8245C018 (reject node 0 within 5 m of a human skater, penalise
  closeness, add `rand % 400`; lowest score wins) and starts the skater at the path's first node.
* **Path data (`tAIPathData`, 0x00EB0014)** - canonical layout in the `aipath_data.py` docstring (delegated; re-verified: 1411 paths, AABBs equal the node min/max,
  155,427 nodes, unpacked quaternion raw norms 0.988..1.011): record = u32 path_count, u32 paths_at (0x10), paths of 96 B (`Sk8::AIPath::Path` itself: vec4 aabb,
  16-byte `AIPathID`, ptr nodes, s32 node_count, ptr ext, ptr branches, s32 branch_count, u32 flags, u64 skater_mask), nodes 44 B (vec3 position, vec3 direction =
  velocity in m/frame, 2 x 4 bytes compressed quaternion `q_i = byte/127.5 - 1`, normalised, ptr ext, u8 frames-since-previous, u8 width_a, u8 width_b (0.02 m units), u8 event,
  u8 flags), extended node data 40 B (trigger position, launch velocity m/s, vec3 unknown, s16 trick id, s8 spin, u8 flags), branches 12 B + 24-byte destinations.
  Sample rate 60 frames/s. University: 99 records / 1411 stored copies = 508 unique paths (a path is stored once per cell its polyline enters), 47,469 nodes, 135 min,
  84 km; 481 paths contain tricks (131 trick ids), 474 airborne nodes, 395 have branches; all are class 0 (ambient) ids with tag `univ`. The skater drives like a normal
  physics skater steered by intents toward the nodes (`PathController` 8246xxxx), not by time playback; `skater_mask` bit = `profile[+44]` gates which profile may use a path (delegated); INFERRED link: that runtime field is the vault `EAISkater` value, so the ambient
  profiles (51) may use the 249 of 508 unique University paths whose mask has bit 51 set (computed from the data; the other 259 belong to other profile slots).
* Unknown/open: ext vec3 at +24, path flag bits 5-6, node flag bits 1 and 4, which width side is left, the meaning of global 0x830670CC (the 30 m / 90 m choice), class-0 `AIPathID`
  tail (recorder id + timestamp, INFERRED).

### Verification done for this section

* Region lookups at three known points (above) and merged-rectangle area equals the leaf area (campus 177,888 m2, observatory 12,432 m2, univ 967,676 m2).
* RAIN: arc tables end at the segment length, segment lengths sum to the road length, end distances are cumulative, all points inside the record AABB, all pin ids resolve.
* AI paths: independent re-parse of all 1411 paths (AABB vs node min/max, quaternion norms). Waypoints: 0 parser warnings (delegated) and group / DMO / cell cross-checks.
* Not re-verified by a second reader: the AI controller consumption details (`PathController`), the waypoint plugin parameter table, the `usetrashbin` grab-locator consumer.

### Open questions

1. Writer of the `CensusMan` +136/+140 scalars; `tLWCensusCircle` field meanings; who uses `livingworld_census/university`.
2. Entities with an empty recipe (`skater_male03`, `skater_female03`).
3. RAIN: lane count fields, pin `w8` / `w12`, passage extra words, traffic-light placement (`RAIN::TrafficLight`, `livingworld/trafficlights` settings 7.0 / 0.5 / 0.4 / 1.0 are raw) - no light data was identified in the streams.
4. `NoRoadWander` target selection; how many pedestrians per region are spawned at once beyond the count cap (`EvaluativeSpawnPedestrians` 826B9940 not traced).
5. `livingworld_dmo_safety` has no data in University (nor DownTown / Industrial); the vault class `livingworld_dynamicobject_safety` (forbiddenarea = 0, extremecostarea = -1,
   lowcostarea = 2, mediumcostarea = 3, highcostarea = 4, roadnetwork = 5, default = 1) is INFERRED to be its key space (a per-region cost class for dynamic objects); it may exist in other streams
   (park / DMO bigs were not scanned).

## Models (pedestrians, vehicles, A.I. skaters): viewer bundles

Status 2026-10-30. Everything below is decoded from the game's own files with the old recomp project's read-only parsers; no
geometry, material, skin weight, bone or texture is invented. Output goes to the git-ignored `private/livingworld/` and is derived
data: a public build has to run these converters at setup against the user's own game data (it must not ship the bundles).

### Outputs

| Folder | Files | Source |
|---|---|---|
| `private/livingworld/peds/` | 51 `<recipe>.s3skater` (LOD0), 50 `<recipe>.lod2.s3skater`, 51 `<recipe>.s3matx`, `manifest.json` | `content/livingworld.big` recipes `recipe/livingworld/*.xml` (zprop_* props skipped), models `livingworld/model/<name>/<slot>/<arenaid>.rx2`, textures `livingworld/texture/<id>.rx2` |
| `private/livingworld/vehicles/` | 18 `<recipe>.s3skater`, 1 `.lod2.s3skater` (z_pipeline_lw_vih), 18 `.s3matx`, `manifest.json` | `content/livingworld.big` recipes `recipe/vehicle/*.xml`, models `vehicle/model/<name>/<slot>/<arenaid>.rx2`, textures `vehicle/texture/<id>.rx2` |
| `private/livingworld/aiskaters/` (no longer read by the population since 2026-11-12c: the ambient skaters are built from marquee.big at run time; only `--lw-test-ai`) | 9 `ai_skater_NN.s3skater`, `manifest.json` (+ `work/`, `library/` caches of the pro pipeline) | `content/marquee.big` recipes `recipe/marquee/ai_skater_01..09.xml` |
| `private/livingworld/` | `validation.txt/json`, `peds-contact.png`, `peds-lod2-contact.png`, `vehicles-contact.png`, `aiskaters-contact.png` | validators / eyeball sheets |

All 129 bundles are **S3SKTR06** (the retail RX2 skin the pros use; `tools/glb_to_skater.py --native-frames`,
`assets/src/skater_model.cpp`, `load_skater_model` accepts them without change): 56-byte vertices (position, authored tangent in the
loader's `normal` slot, UV0, UV1, 1-based material, authored binormal; the shader forms N = cross(T, B)), `u32` indices, materials
(name, albedo texture, alpha mode, cutoff), RGBA8 textures (top-down rows, PNG order), a joint table (RX2 bone name, parent, inverse
bind = the RX2 `ibp` rows, which are the column-vector Mat4 the C++ expects) and four joints + four normalized weights per vertex.
S3SKTR04/05 were not needed. **EVIDENCE: RECOVERED** (data), the container is the existing one.

### Regeneration (Windows; all read-only on the game data and on the recomp install)

```
set PYTHONDONTWRITEBYTECODE=1
set PY=M:\Skate 3 Modding and saves\Native build\skate 3 recomp\target\package-venv\Scripts\python.exe
set SRC=M:\Skate 3 Modding and saves\Native build\skate 3 recomp
set GAME=M:\Skate 3 Modding and saves\Native build\skate 3 data\game
"%PY%" -B tools\livingworld\convert_peds.py      --setup-source "%SRC%" --game-root "%GAME%"   (a few seconds)
"%PY%" -B tools\livingworld\convert_vehicles.py  --setup-source "%SRC%" --game-root "%GAME%"   (a few seconds)
"%PY%" -B tools\livingworld\convert_aiskaters.py --setup-source "%SRC%" --game-root "%GAME%"   (about 1 min; runs tools\cas\convert_fingers.py)
"%PY%" -B tools\livingworld\validate_bundles.py private\livingworld\peds private\livingworld\vehicles private\livingworld\aiskaters --json private\livingworld\validation.json
"%PY%" -B -W ignore tools\livingworld\contact_sheet.py private\livingworld\peds-contact.png private\livingworld\peds --skip-lod2 --cols 10 --tile 150x240 --yaw 20
"%PY%" -B -W ignore tools\livingworld\contact_sheet.py private\livingworld\vehicles-contact.png private\livingworld\vehicles --skip-lod2 --cols 6 --tile 300x170 --view side
```

`--game-root` is the folder that contains `data/` (`...\skate 3 data\game`); the converters also accept the `data` folder itself.
`--only a,b` limits recipes, `--out` moves the output, `convert_peds.py --no-lod2 --no-matx` skip the LOD2 bundles / normal sidecars.
Tools: `tools/livingworld/lw_common.py` (BIG/RX2/texture helpers, S3SKTR06 writer, S3MATX01 writer), `convert_peds.py`,
`convert_vehicles.py`, `convert_aiskaters.py`, `validate_bundles.py`, `contact_sheet.py`. `tools/cas/convert_fingers.py` gained `--out`
and `--derive-missing-frames` (defaults unchanged; it no longer stops at the first failing skater) and now resizes a mismatched
alpha texture; `tools/glb_to_skater.py` gained the opt-in `--derive-missing-frames` (unit tests in `tools/test_glb_to_skater.py`).

### Pedestrians (51 recipes, 102 bundles)

* Recipe format (`Skate Character Recipe v6.0`): `<mat id type>` with `<sp id chn>` textures (`diffuse`, `normal`, `alpha`),
  `<comp n=slot>` -> `<mod>` -> `<lod idx=0|2 arenaid>` -> `matinst/matvar`. Slots seen: `Rostral` (body, 51), `Hair` (19),
  `Accessory` (female_granny_2 glasses). Material types: `pedestrian_high_stamp` (52 components) and `marquee_hair` (19; the
  `pedestrian_low` of the pipeline-test LOD2 is the only other). A `<mod>` without `<lod>` children (big_black_lw) is an empty variant.
  Every texture id resolves inside `livingworld.big` (none missing). RECOVERED.
* Geometry: LOD0 2039..2943 vertices / 3039..4289 triangles (mean 2299 v); LOD2 381..2307 v / 476..3600 t (50 files).
  Standing height 1.75..1.84 m, T-pose arms out (about 1.3 m wide), Y up, +Z forward, feet at y = 0, metres. male_bum_1 LOD0 =
  2192 v / 3400 t, 35 skinned bones (matches the earlier parse check). Quirks: female_business_2's LOD2 files are byte-identical in size
  to LOD0 (authored duplicate, so its LOD2 bundle equals LOD0); z_pipeline_lw_ped has no LOD2 bundle because that mesh (`pedestrian_low`)
  is position + UV + skin only, without a tangent frame the bundle cannot hold (the pro/A.I. exporters refuse it the same way).
* Skeleton: 39 joints for every pedestrian (RX2 bone names: Hips, Spine, Spine1-3, Neck, Neck1, Head, Eyelids, HeadEnd, Jaw, Eyebrow,
  Mouth, Left/RightShoulder-Arm-ForeArm-Hand, Left/RightHandIndex1-2, HandRing1-2, HandThumb, Left/RightUpLeg-Leg-Foot-ToeBase), parent
  before child, 32..37 of them skinned per model (4 influences per vertex). Each joint is matched by bind position (unique nearest, worst distance 5.6 mm over all 142 pedestrian
  model files, none unmatched) to a bone of `data/anim/PedestrianSkeletonPres.abin` (miscload.big, 50 bones, pose `PEDESTRIAN_RIG_TPOSE`, same model space; bind positions
  agree with the RX2 inverse binds), which supplies the **animation bone index** and the hierarchy parent. RECOVERED. The abin index
  of each joint is in `manifest.json` (`pedestrian_rig.joint_name_to_abin_index`, and `joint_table[].abin_index`): Hips 1, Spine 2,
  Spine1 3, Spine2 4, Spine3 5, Neck 6, Neck1 7, Head 8, RightShoulder/Arm/ForeArm/Hand 9..12, LeftShoulder/Arm/ForeArm/Hand 13..16,
  Right UpLeg/Leg/Foot/ToeBase 17..20, Left 21..24 (the player rig's first 25 indices, names INFERRED from identical topology),
  LeftHandIndex1/2 27/28, LeftHandRing1/2 29/30, LeftHandThumb 31, RightHandIndex1/2 32/33, RightHandRing1/2 34/35, RightHandThumb 36,
  HeadEnd 37, Jaw 38, Eyebrow 39, Eyelids 40, Mouth 41. abin bones 0 (trajectory), 25/26 and 42..49 (twist helpers, a spare finger)
  are not skinned by any pedestrian mesh. Pose these joints with `PedestrianSkeletonPres.abin` clips (462 clips) via the abin index.
* Materials (name `<slot>:<recipe material type>`): `Rostral:pedestrian_high_stamp` (albedo = recipe `diffuse`, alpha mode 0),
  `Hair:marquee_hair` and `Accessory:marquee_hair` (albedo = `diffuse` with the recipe `alpha` texture's R channel merged into A, alpha
  mode 1 MASK, cutoff 0.5; the 64x64 / 256x256 alpha is resized to the diffuse size, recorded as `alpha_resized_from`). Bundle texture
  sizes: body diffuse 512x512 (DXT1, one DXT5), hair diffuse 128x128 / 64x64 DXT5. Normal maps (kind 1 in `<recipe>.s3matx`, S3MATX01,
  RGB = x, y, z): 256x256 DXT1 (body, 48), 64x64 / 128x128 (hair); DXT1 normals are plain RGB, DXT5 normals are DXT5nm (x in alpha, y in
  green), INFERRED from channel statistics (same rule as the pro pipeline).
* **Renderer note: civilian bodies are colourise-mask atlases (RECOVERED 2026-10-31, see Runtime "Port" > "Colours and
  fade").** In the `pedestrian_high_stamp` diffuse of the civilian types (adult/business/teenager/tourist/skater/jock/worker/
  bum/granny/ambassadors) the clothing regions are red (upper garments) and blue (trousers) intensity masks, while skin,
  hair, shoes and the uniformed `securityguard_*`, `big_black_lw` and some workers are fully coloured; drawn as-is (see
  `peds-contact.png`) civilians look red/blue. `livingworld_stamp_defaultPS` replaces a texel with almost no green by
  R² · i_colorize_red + B² · i_colorize_blue, the two colours drawn per spawn from the model's `livingworld_models` colour
  lists (the earlier note here said the source was not in the shipped vault: it is, on the models, not the entities).
* Counts: `manifest.json` has per model/LOD vertices, triangles, joints, joints used by skin, bounds, `joint_table` (name, parent, bind
  position, abin index), each component's RX2 path/arena id, material type and texture ids with decoded sizes/formats.

### Vehicles (18 recipes, 19 bundles)

* Rig (RECOVERED): 8 bones in every vehicle RX2 and in `data/anim/VehiclesDB.abin` (hierarchy root + 7 children, 31 poses named after the
  recipes): `Vehicle_Root` 0, `LeftFront_wheel` 1, `RightFront_wheel` 2, `LeftRear_wheel_1` 3, `RightRear_wheel_1` 4, `LeftRear_wheel_2`
  5, `RightRear_wheel_2` 6, `Chassis` 7; all inverse binds are pure translations (identity rotation); vehicle space is metres, +Z front,
  +X left, +Y up, tyres touching y = 0. The bundle joints are exactly these 8 (parent of 1..7 = 0; abin names are not stored, the
  order match RX2 <-> abin is INFERRED). Every vertex is skinned to `Chassis` and/or one wheel joint, so a rigid vehicle is one joint
  (Chassis) and wheels spin/steer through their own joint (rotate about X through the joint's bind position = the wheel centre, in
  `joint_table[].bind_pos`). `LeftRear_wheel_2` / `RightRear_wheel_2` (a second rear axle) carry no geometry in any vehicle and sit at
  an almost constant (+-0.73, 0.37..0.39, -2.22). No door, hood or trunk bones exist: doors are baked into the body mesh.
* Geometry (positions are four big-endian float16, decoded by `lw_common.parse_model` and checked against the authored bounding box):
  body + wheels mesh (`Accessory`) 2.7k..4.4k vertices, windows mesh (`Equipment`) 48..130 vertices; `reda_car` is a 15.4k-vertex
  hero car whose wheels are a separate `Misc` mesh. Wheel radius 0.30..0.44 m (measured from the vertices weighted >= 0.5 to a wheel
  joint), wheelbase 2.4..3.4 m. Quirks: `muscle_car_01` skins both rear tyres to `LeftRear_wheel_1` (authored; spinning about X
  through that joint turns both), `sedan_4door_02`'s window mesh carries its own 2-bone rig (`lod_high`, `sedan_4door_02_windows_h`)
  whose binds equal Chassis, so it is folded onto Chassis.
* Materials: `vehicle_chassis` (alpha mode 0; diffuse 512x512 DXT5 (mongo_patrol_01/z_pipeline 512x256) with the paint region in blue
  and the DXT5 alpha kept in the pixels, normal 512x512 DXT5nm, environment cube) and `vehicle_glass` (alpha mode 2 BLEND, INFERRED
  from the type: the diffuse is a flat 95/255 grey 32x32 with opaque alpha, so the renderer supplies the opacity; normal 32x32). The
  environment map (`0x2c7f38180017266e` etc., a cube, format 0x36) is refused by the old texture parser and is only listed in the
  manifest; paint colours are runtime tints of the blue body regions (INFERRED, like the pedestrian clothes).

| vehicle | verts | tris | size X x Y x Z (m) | wheel radius | wheelbase | track f / r | body tex | notes |
|---|---|---|---|---|---|---|---|---|
| fourdoor_sedan_01 | 2904 | 3542 | 1.89 x 1.44 x 4.52 | 0.314 | 2.89 | 1.55 / 1.55 | 512x512 DXT5 | |
| hatchback_01 | 3257 | 3558 | 1.93 x 1.38 x 3.94 | 0.316 | 2.46 | 1.31 / 1.31 | 512x512 DXT5 | |
| minivan_01 | 3423 | 3592 | 2.09 x 1.59 x 4.65 | 0.333 | 2.82 | 1.50 / 1.50 | 512x512 DXT5 | |
| mongo_patrol_01 | 2990 | 3596 | 2.02 x 1.51 x 5.44 | 0.313 | 3.19 | 1.69 / 1.69 | 512x256 DXT5 | |
| muscle_car_01 | 3094 | 3593 | 2.01 x 1.50 x 5.16 | 0.388 | 2.75 | 1.70 / - | 512x512 DXT5 | rear tyres both on LeftRear_wheel_1 |
| older_sedan_01 | 2916 | 3570 | 2.16 x 1.45 x 5.18 | 0.374 | 2.98 | 1.51 / 1.51 | 512x512 DXT5 | |
| pickup_truck_01 | 3115 | 3546 | 2.32 x 1.74 x 5.64 | 0.425 | 3.33 | 1.74 / 1.74 | 512x512 DXT5 | |
| pickup_truck_02 | 2808 | 3168 | 2.33 x 1.84 x 5.05 | 0.431 | 2.94 | 1.63 / 1.63 | 512x512 DXT5 | |
| reda_car | 15440 | 14172 | 2.00 x 1.33 x 5.37 | 0.344 | 3.11 | 1.32 / 1.32 | 512x512 DXT5 | wheels in a separate Misc mesh, body on Chassis only |
| sedan_4door_02 | 2823 | 3606 | 1.84 x 1.43 x 4.47 | 0.301 | 2.76 | 1.42 / 1.42 | 512x512 DXT5 | window mesh folded onto Chassis |
| sedan_4door_03 | 3097 | 3620 | 2.46 x 1.49 x 5.23 | 0.326 | 2.95 | 1.82 / 1.82 | 512x512 DXT5 | |
| sports_car_01 | 3103 | 3342 | 1.88 x 1.19 x 4.30 | 0.331 | 2.44 | 1.52 / 1.57 | 512x512 DXT5 | |
| sports_car_02 | 3043 | 3580 | 1.89 x 1.19 x 4.10 | 0.322 | 2.45 | 1.59 / 1.59 | 512x512 DXT5 | |
| sports_car_03 | 4412 | 3438 | 2.06 x 1.35 x 4.54 | 0.366 | 2.82 | 1.60 / 1.60 | 512x512 DXT5 | |
| suv_01 | 4324 | 3920 | 2.54 x 1.95 x 5.37 | 0.435 | 3.39 | 1.46 / 1.46 | 512x512 DXT5 | |
| suv_02 | 2925 | 3518 | 2.30 x 1.89 x 5.12 | 0.436 | 3.07 | 1.67 / 1.67 | 512x512 DXT5 | |
| taxi_sedan_01 | 2857 | 3504 | 2.02 x 1.65 x 5.38 | 0.313 | 3.19 | 1.69 / 1.69 | 512x512 DXT5 | |
| z_pipeline_lw_vih | 2991 | 3342 | 1.88 x 1.19 x 4.30 | 0.331 | 2.44 | 1.52 / 1.57 | 512x256 DXT5 | pipeline test (sports_car_01 body); LOD2 702 v |

Not in the bundles: the other paint-variant diffuse textures (`vehicle/texture/0x2c7f3818001727b8` ... `...727c3`, unreferenced by the
recipes), the `zprop_*` props (32 prop recipes, static meshes), and vehicle physics/handling (not in these files).

### A.I. skaters (9 recipes)

Ordinary marquee character recipes (`marquee.big`, same slots and skeleton as the pros), converted by the pro pipeline
(`native_roster.prepare` -> `character.glb` -> `glb_to_skater.py --skinned-character --native-frames`) through
`tools/cas/convert_fingers.py` (the variant `main.cpp` prefers for pros; joints are the union of the slots' RX2 bones, named
`LEFTHANDINDEX1` ..., matched by name to CAC bones, 97..103 per skater, **not** parent-first like the pedestrian and vehicle bundles).
Materials are `Retail_<Slot>` exactly like the pros (so the existing character material sidecar keys apply); `SkateBoard` is not in the
bundle. Two exporter limits had to be lifted (both only reached by these skaters): `ai_skater_02`'s hair has a 64x64 alpha texture next
to a 128x128 diffuse (`native_roster` raised 'images do not match'; the alpha is now resized), and `ai_skater_06`'s `InnerTorso`
(85 vertices) ships no tangent frame (position + UV + skin only), for which `--derive-missing-frames` derives T/B from the authored
triangles and UVs (**DERIVED**, reported as `DERIVED_FRAMES`; the only non-authored shading data in any bundle).

| recipe | verts | tris | joints (skinned) | materials | slots |
|---|---|---|---|---|---|
| ai_skater_01 | 6366 | 10830 | 103 (95) | 7 | Arm, Feet, Hat, Organ, Pants, Rostral, Torso |
| ai_skater_02 | 8262 | 13195 | 99 (96) | 9 | Arm, Feet, Glasses, Hair, Organ, Pants, Rostral, Torso, WristItem |
| ai_skater_03 | 8637 | 14834 | 103 (97) | 8 | Arm, Feet, Hat, InnerTorso, Organ, Pants, Rostral, Torso |
| ai_skater_04 | 7720 | 12249 | 103 (93) | 8 | Arm, Feet, Hair, InnerTorso, Organ, Pants, Rostral, Torso |
| ai_skater_05 | 6348 | 10854 | 99 (97) | 6 | Arm, Feet, Organ, Pants, Rostral, Torso |
| ai_skater_06 | 9698 | 15772 | 99 (97) | 8 | Arm, Feet, Hair, InnerTorso (derived T/B), Organ, Pants, Rostral, Torso |
| ai_skater_07 | 8570 | 14516 | 97 (96) | 9 | Arm, Feet, Hair, Leg, Misc, Organ, Pants, Rostral, Torso |
| ai_skater_08 | 10076 | 16105 | 97 (96) | 8 | Arm, Feet, Hair, Misc, Organ, Pants, Rostral, Torso |
| ai_skater_09 | 8642 | 14548 | 97 (96) | 7 | Arm, Feet, Hat, Organ, Pants, Rostral, Torso |

### Validation (no viewer)

`tools/livingworld/validate_bundles.py` re-reads bundles exactly like `load_skater_model` (magic S3SKTR01..07; counts against file size;
56-byte vertices; material/texture records with `w*h*4` pixel bytes; joint count 1..256, parents in range, finite inverse binds;
joint indices < count, weights finite, >= 0, sum 1 +- 1e-3; no trailing bytes; indices < vertices; materials in range; finite authored
T/B) and adds parent-cycle / non-finite-position checks. Result 2026-10-30: **129 bundles parsed OK, 0 failed, 0 warnings**
(101 pedestrian, 19 vehicle, 9 A.I.; also cross-checked on the existing pro bundles `private/npcs/pros*/eric_koston.s3skater`, 103
joints, S3SKTR06). Pedestrian and vehicle bundles list every parent before its child. Orthographic contact sheets (nearest-neighbour
albedo, bind pose) are `private/livingworld/*-contact.png`: all 51 pedestrians, 18 vehicles and 9 A.I. skaters are recognisable,
correctly textured and correctly proportioned. Not verified: loading in the viewer / C++ loader (no build run), the skinned pose
path, vehicle wheel animation, hair draw order.

### Notes for the renderer / runtime

* Joint counts: pedestrians 39 (parent-first, abin indices in the manifest), vehicles 8, A.I. 97..103. Bundle size: pedestrian LOD0
  about 1.2 MB (textures dominate), vehicle about 1.3 MB, A.I. skater 4..7 MB.
* Per-vertex layout and material kinds as above; pedestrians have one or two materials (body, hair), vehicles two (chassis, glass),
  A.I. skaters 6..9. Texture sizes: peds 512 body, 128/64 hair; vehicles 512x512 (512x256) body, 32x32 glass.
* Hair/glasses are alpha-masked (`alpha_mode` 1, cutoff 0.5): draw them after the body; vehicle glass is blend (2).
* Optional `<name>.s3matx` sidecars hold only kind-1 normal maps; `attach_material_maps` would also mark the materials dynamically lit,
  which pedestrians/vehicles have no native-input profile for. Ignore them until a shader path for `pedestrian_high_stamp` /
  `vehicle_chassis` exists.
* Not done: vehicle environment cube map decode, the rest of the pedestrian / vehicle pixel programs (only their colourise
  mask is ported), prop models. (The clothing / paint colour source is found: Runtime "Port" > "Colours and fade".)

## Runtime (spawner, update loop, pedestrians, vehicles, A.I. skaters)

Status 2026-10-30 (Claude, read-only reverse engineering of the TU3 code; no C++ written, nothing launched).

**Labels.** RECOVERED means it was read from TU3 code or data at the cited address. INFERRED means reasoning, with the reason given.

**Method.**
- Hex-Rays PPC on a private copy of `research/private/tu3/symbols/sk83_tu3-copy.i64`. The copy and the batch script are in the session scratch folder; the originals were not opened.
- Raw asm with `research/private/tu3/feature_dis.py` and `C:\Users\manni\AppData\Local\Temp\text.asm`.
- Constants from `tu3-mapped.bin`.
- Attribute values from `private/mission-data/mission-data.sqlite` (decoded `data/db/skatercollections`; table `collections`, column `json`).

**Caveat on names.** The IDB carries Skate 2 type imports (comments "S2 match"). Function names in `names.tsv` are TU3-authoritative. Struct and field names in the pseudocode are hints only. For example, `mWorkspace.mNISMan` in the pseudocode is really the living-world manager pointer at `Simulation+212`. Every offset quoted below was checked in asm.

**Who read what.**
- Sections R6 (vehicles) and R7 (A.I. skaters) come from two helper passes over the same IDB copy.
- I spot-checked these values against the image and asm:
  - `Vehicle::GetCurvePosUpdate` 82C3C3C0 = `pos + speed * (+1|-1) * 1/60` (constant 820849C8 = 0.016666668).
  - A.I. constants 120 / 45 / 1000 / 90 / 30 / 25 / 7.9 / 5.0 / 4.0 / 0.333 at the cited addresses.
  - Ambient A.I. max of 3 in `UpdateAmbientSkaters` 8245BA28.
  - The 60-tick schedule (`mulli r9,r3,60`).
- The rest of R6 and R7 is their reading, with addresses for checking.

### R0. Short answers

1. **Spawner** (`Sk8::LivingWorld::CensusMan`, inside `LivingWorld::Manager`).
   - Census centre = the local skater's position, shifted forward along its velocity. The ranges depend on speed.
   - Each frame it evaluates one of four entity types, round robin.
   - It picks a random point in an annulus around the centre. The world-painter census layer under that point gives a target population, which is scaled by the Free Play slider.
   - Below target, it picks an entity by the census category weights. Pedestrians are placed with a ground probe (R3.5); vehicles are put on a RAIN road lane.
   - Anything census-managed beyond the cull radius is culled.
   - There is no visibility or frustum test.
   - Hard caps: 40 pedestrians, 24 vehicles, 50 dynamic objects, 256 props.
   - Free Play traffic and pedestrian sliders multiply the census counts; 0 culls everything of that type. "A.I. Skaters Off" stops ambient skaters spawning in `GM_ProfileFreeSkate` only.
2. **Pedestrians.**
   - They steer with a `Pathogen::NavRig` towards targets from a target iterator. University ships a NavPower navmesh (0x00EB0027, "Pedestrian navmesh"); the rig path-finds on it (A*).
     - the RAIN road network: sidewalk edges along roads, and crosswalks across intersections, entered only on the pedestrian light with more than 3 s left;
     - waypoints;
     - patrol zones (security).
   - Motion is animation root motion from the generated pedestrian motion graph. Desired speed maps to locomotion intents through an attribute table.
   - Nav modifiers avoid skaters, vehicles and other pedestrians.
   - Ground height comes from batched line tests whose results are applied one frame later.
3. **Vehicles.**
   - Kinematic (no rigid-body physics), driven along RAIN lanes: a Hermite centreline plus a lane fraction.
   - The longitudinal model has a speed limit, an acceleration ramp, and stopping-distance braking for the vehicle ahead, intersections and entities.
   - Four global traffic lights run a 17 s cycle.
   - Pose comes from a 3-ray ground fit.
   - A vehicle is culled when it leaves the road network or the census radius.
4. **A.I. skaters.**
   - They are full `Sk8::Actor` skaters with the same physics and state graph as the player.
   - An `AIController`/`PathController` writes named intents (`TurnIntent`, `PushingIntent`, `TrickIntent` and so on) instead of pad input, plus a soft physics guidance block.
   - They follow baked recorded lines (`AIPathData` arena objects). Tricks come from the path's recorded trick events, randomly swapped from the skater profile's trick weights.
   - Limits: at most 3 ambient and 5 A.I. in total.
   - They spawn on a 60–90 m ring from the camera, once per second, and unspawn beyond 120 m.
5. **Update and cost.**
   - Everything runs inside `Simulation::SimUpdate1` / `SimUpdate2` at a fixed 1/60 step.
   - Pedestrian, vehicle, DMO and prop logic is time-sliced in three execution groups chosen by **distance from the simulation centre** (the local skater, not the camera): 30 Hz, 10 Hz and 3 Hz. The radii are 5 m and 10 m for pedestrians, 20 m and 40 m for vehicles.
   - A.I. skaters get no LOD (at most 3).
   - None of this depends on view direction. A frame drop at the University MegaPark that depends on facing direction is **not** explained by living-world counts, which are capped and distance-based. INFERRED: look at world rendering or streaming first.

### R1. Class map

| Class | Where and how big | Notes |
|---|---|---|
| `Sk8::LivingWorld::Manager` | ctor 826BB0A8, called from `Simulation::Workspace::InitWorkspace` 8285B780; pointer at `Simulation+212` (`Simulation` singleton ptr 830CFD94); vtable 8230C520 | Init 826BB8E0, `InitLWMan` 826BBC40, `Reset` 826BC060 (called from `Simulation::Reset` 82857FB0). Sub-objects at byte offsets (RECOVERED from ctor, init and update asm): PedestrianMan +16 (ComponentMan vptr +20, MemoryMan ptr +24, ExecutionMan ptr +28, EntityMan ptr +32, CensusMan ptr +40); VehicleMan +2704 (ComponentMan +2708, exec +2716, entity +2720, census +2728); DynamicObjectMan +22388 (component vptr +22388, exec +22396, census +22408); PropMan +22420 (exec +22428, census +22440); CensusMan +49128; RAINMan +49312; AnimMan +97136; ChaseMan +97280. |
| `Manager` vtable slots used | | +124 `GetSimulationCenterPosition` 826BE7D0 (local skater position; fallback is a Simulation-held position if there is no local actor); +128 `GetSimulationCenterVelocity` 826BE870 (local skater velocity, zeroed below 0.0001); +156 a bool used to suppress cull and spawn (not named) |
| `Sk8::LW::LWComponentMan<T,uint,N,3>` | N = **40** Pedestrian, **24** Vehicle, **50** DynamicObject, **256** Prop (template arguments, RECOVERED from symbol names) | vtable (pedestrian, 8232D2D0): +32 `UpdateTargetTransforms`, +36 `UpdateTransforms`, +40 `UpdateRenderStates`, +44 `UpdateLOSStates` 82E43AC0, +48 `RequestAllCull` 82E43BD0, +52 `RequestCullWithinTriggerVolume`, +60 `AddAllRAINTestPoints`. Identical-COMDAT folding makes some `names.tsv` labels name the wrong template instance. |
| `LWExecutionMan<T,3>` / `LWExecutionGroup<T>` | group record 1064 B, bucket 3112 B | See R4. Pedestrian exec man vtable 8232D29C: +16 = 82E238C0, +20 = 82E239A8. Vehicle exec man vtable 82322630: +20 = `LWVehicleExecutionMan::UpdatePreFrame` 82C36AC0. |
| `Sk8::LivingWorld::CensusMan` | vtable 8230C638 (`ILWCensusMan`): +4 `SpawnPedestrian` 826B8038, +8 `SpawnVehicle` 826B83C8, +12 `SpawnProp`, +16 `SpawnDynamicObject`. Fields: +76 debug-attrib layout ptr (byte +121 = census enable), +104 pedestrian census-ranges key, +136 pedestrian slider scale, +140 vehicle slider scale, +156/+160 counters, +168/+169 flag bytes | `Init` 826B7F40: registers the world-painter key-change handler, sets the spawn-allowed byte (S2 name `mFirstActorCreated`) = `!(sGameInfo+323) && !byte_83082929` (INFERRED: debug / stream-focus overrides), and writes 15 to a field (S2 name `mMinVehicleSpawnTarget`, use not traced). |
| `Sk8::LW::LWPedestrianCensusMan` | vtable 8232D1C0; +20 = spawn 82E22F30 | |
| `Sk8::LW::LWVehicleCensusMan` | `Spawn` 82C36300 | |
| `Sk8::Pedestrian` | ctor 82E33198 | `SecurityGuard` ctor 82E3FD88. Uses `Sk8::LivingWorld::Navigation`, `IntentGen`, `RoadNetworkTargetIterator`, `WaypointTargetIterator`, `PedestrianPerception`, `tPedestrianStateStorage`, `cLWPedestrianCollision`. |
| `Sk8::Vehicle` | ctor 82C3B7C8, about 4416 B | `IVehicle` sub-object at +144. Field map in R6. |
| `Sk8::LivingWorld::RAINMan` | 13392 B; global `IRainMan*` 830854C0 | Road and intersection network plus traffic lights (R6). |
| A.I. classes | | `Sk8::AI::AISkaterManager` (616 B, singleton 830CFE5C), `AIController` (0xB0), `PathController` (0x3C0, vtable 822FBA1C), `Sk8::AIPath::PathManager` (singleton 830CFE3C). See R7. |
| Globals used by the census | | 83085484 = LW `Sk8::Random`; 830854CC = `CensusTargetCache`; 830854A8 = `ILWDynamicObjectMan`; 83085480 = `ISkaterManager` (`GetLocal`); 83085494 = `ILWManager`; 8308548C = `WorldPainter::LayerMan` (region query 82C0EAC0, unnamed: INFERRED `GetKey(layer, xz)`). |

### R2. Per-frame order (RECOVERED from `Simulation::SimUpdate1` 82859E70 and `SimUpdate2` 8285A3C0)

The fixed step is 1/60 s. The living-world calls pass the literal 0.016666668 (82080000+18888) whatever the frame time.

`SimUpdate1`, sim-tick part (`updateMask & 1`):
1. `AISkaterManager::Update` 8245A7E8, then the LW `RecipeMan` streaming update `sub_826B04C8`.
2. Teleport / other managers, then **LW pre-update `sub_826BDB50`**. It is gated by the sim-tick bit and a Simulation flag (`IDB mPresIsInReplay`, really an "LW enabled" bit; INFERRED). It does the following:
   1. Debug toggles.
   2. Waypoint spectator activation.
   3. `RAINMan::Update` 826B2C18: traffic lights, populates RAIN zones.
   4. `sub_826B7010`: refresh the slider scales and cull on 0 (R3.7).
   5. LW random update.
   6. `LWPedestrianMan::EvaluateHandProps`.
   7. **`CensusMan::EvaluateCensus(centrePos, centreVel)`** 826B71F0, only when a local actor with input exists.
   8. Census-man `Update` (vtable +16) for pedestrians, vehicles, DMOs and props.
   9. `ClearSpatialLookups` / `UpdateSpatialLookups` (KD trees of entity positions).
3. Physics `StartFrame`, `Island::Step_UpdatePrePhysics1`, `SkaterManager::UpdateAnimation1`.
4. **LW update `sub_826BE020`**, in this order:
   1. component `UpdateLOSStates` for each of the 4 types;
   2. `ChaseMan::Update`;
   3. `Manager::UpdateExecutionGroups` 826C01B8 (advance one bucket per group);
   4. `LWPedestrianMan::UpdateAudibles`, `UpdateMoodables`;
   5. `EvaluateTransferableBehaviours`;
   6. exec-man vtable +16 (1/60) for pedestrians, vehicles, props and DMOs.
5. `UpdateAnimation2`, physics, `UpdateAnimation3`, per-actor pass `sub_82597338` (A.I. controllers run here, R7).
6. **LW update `sub_826BE140`**, in this order:
   1. exec-man vtable +20 (1/60) for pedestrians, vehicles, DMOs and props (pedestrian state graphs, navigation and new ground batch; vehicle `UpdatePreFrame`);
   2. `Vehicle::UpdateTargetRAINInfo` for every vehicle;
   3. vehicle component +32 (`UpdateTargetTransforms`);
   4. `LWVehicleMan::CreateLineTestBatch`, `ResetSkitchingFlags`;
   5. a 30 m query around the Manager vtable +132 position (826BEA10, not read);
   6. `sub_826B6AB8`, the `LivingWorld::AnimMan` animation-tree update for pedestrians;
   7. component +40 (`UpdateRenderStates`) for all 4 types.

`SimUpdate2`:
1. After `Physics::World::Update3`, it calls **`Manager::UpdatePostTransforms`** 826BE330. That does, in order:
   1. DMO update;
   2. vehicle `ProcessLineTestBatch`;
   3. DMO, vehicle and pedestrian `UpdateCollisions`;
   4. `LWPedestrianMan::UpdateHeadTracking`, `UpdateAnimPostAdjust`;
   5. `LWVehicleMan::UpdateSkitchingFlags`;
   6. pedestrian memory-man update;
   7. vehicle `UpdateTransforms`;
   8. DMO transforms;
   9. `Vehicle::UpdateWheelAdjustments` for each vehicle.

### R3. Spawner (census)

#### R3.1 Census centre, ranges and the round robin (RECOVERED)

**Centre and velocity.** These come from `Manager` vtable +124 / +128 (R1): the local skater, not the camera.

**`EvaluateCensus` 826B71F0.**
- Gates:
  - census enable flag `CensusMan+168 & 0x80`;
  - spawning additionally needs `+168 & 0x40`;
  - FE state `eFE_STATE_IN_GAME` (or the "evaluate all" bit);
  - debug-attrib byte `+121 != 0`;
  - `byte_83082929 == 0`;
  - not a network game.
- If `+169 & 0x40` ("evaluate all", initial fill): it culls all 4 types, refreshes the slider scales, then spawns all 4 with `bInitialSpawn`.
- Otherwise it handles **one component per call**: `mCensusEvaluationComponentIndex` cycles `(i + 1) % 4` over pedestrians, vehicles, DMOs and props. So each type is culled and then spawned once every 4 frames (15 Hz).

**`EvaluatePedestrianCensus` 826B7530** (vehicle 826B7760, DMO 826B7980 and prop 826B7BA8 are the same shape).
1. It loads `livingworld_census_ranges` (key at `CensusMan+104` for pedestrians) as two `tLWCensusCircle` structs of 5 floats: `{innerSpawn, outerSpawn, cull, shift, speed}`. The low-speed circle is at layout +0 and the high-speed circle at +20.
2. `speedKmh = |vel| * 3.6` (constant 822F8628).
3. If `low.speed < high.speed`, every field is lerped by `t = clamp((speedKmh - low.speed) / (high.speed - low.speed), 0, 1)` (`sub_826B7D60`, asm verified). Otherwise the low circle is used as is.
4. `centre = pos + normalize(vel) * shift`. The normalised velocity is zeroed below the constant at 830BD350.
5. Cull (if `bDoCull`): `EvaluativeCullPedestrians(centre, cull, outside=true)`.
6. Spawn (if `bDoSpawn` and `+168 & 0x20`):
   - first `EvaluativePropDrivenSpawnPedestrians` 826B90F8 when `+168 & 0x10`;
   - then `EvaluativeSpawnPedestrians(centre, innerSpawn, outerSpawn, initial)`.

#### R3.2 Data (RECOVERED from `skatercollections`; `tLWCensusCircle` low / high)

| `census_ranges` | low circle (inner, outer, cull, shift, km/h) | high circle | effect |
|---|---|---|---|
| pedestrians | 50, 60, 70, 0, 45 | 50, 80, 90, 20, 80 | Walking: spawn 50–60 m, cull > 70 m. At 80 km/h or more: spawn 50–80 m, cull > 90 m, centre 20 m ahead. |
| vehicles | 80, 100, 110, 0, 0 | same | Speeds equal, so the low circle is used: spawn 80–100 m, cull > 110 m. |
| props | 65, 80, 90, 0, 10 | 65, 80, 90, 0, 30 | |
| dynamicobjects | 0, 90, 100, 0, 0 | same | Children: `skatepark_dynamicobjects` 0/150/200, `extended_challenge_dynamicobjects` 0/100/130. |

**`livingworld_census` entries.**
- Layout: `tLWCensusEntry` = RefSpec of a `livingworld_categorygroups` (class key `D4DD1D82B9981BC5`, collection key, ptr), then a **u32 target count at +24**.
- **University as painted** (Data section): pedestrians `campus` 15 and `observatory` 6; vehicles `univ` 10. Outside painted rectangles the key stays `default` with count 0, so nothing spawns there.
- Other records, not referenced by University regions: pedestrians `default` 40, `university` 20; vehicles `default` 25, `dwntwn` 30.
- This section resolves two items the Data section lists as UNRESOLVED: the circle field meanings (R3.1) and the writer of the `CensusMan` +136 / +140 scale (R3.7, rewritten every frame from `sGameInfo`).
- Region keys come from the world-painter layers (see the Data section). Layer index **2** = pedestrian census and **3** = vehicle census (RECOVERED from `GetPointCensusInfo`). Index 6 is used to confine `security_nsz01/02` (R3.5).
- Extra fields are present but their consumer was not traced: vehicles `FFE5E258…` Int32 15/20, pedestrians `4936C5A5…` / `4432C5AC…` floats 4.5..7.5.

#### R3.3 Spawn attempt loop (RECOVERED, `EvaluativeSpawnPedestrians` 826B9940, `EvaluativeSpawnVehicles` 826B9B90)

- Per call: at most **2 random tries** and at most **1 successful spawn**.
- Initial fill (`bInitialSpawn`): up to **6000 tries / 600 spawns**, radii forced to **8..80 m**.
- Each try:
  1. `Sk8::LW::GetRandomPos(LWRandom, centre, inner, outer)` picks a point in the annulus.
  2. Pedestrians get a random yaw `rand * 2π/2^32` (constant 1.4629181e-9). Vehicles get an identity orientation; the road decides heading.
  3. `GetCensusTargetInfo(pos, type, liveCount, &entityKey)`.
  4. If it returns true, call `CensusMan` vtable `SpawnPedestrian` / `SpawnVehicle` with a spawn-info block: entity key, 4x4 transform, flags.
- `liveCount` is the current number of live entities of that type, read from the type's entity-map size (`*(*(Simulation+212)+32)+16` for pedestrians). INFERRED from the offset chain: hash-map element count.

#### R3.4 Target choice (RECOVERED, `GetPointCensusInfo` 826B8A28, `GetCensusTargetInfo` 826B8B88)

1. `GetPointCensusInfo(type, pos)`:
   1. Query `LayerMan` region key at (x, z), layer 2 for pedestrians or 3 for vehicles.
   2. Load `livingworld_census[key]` and read the group RefSpec and count.
   3. `count = (int)(count * sliderScale)`, truncating. The scale is `CensusMan+136` for pedestrians, `+140` for vehicles. The multiply is skipped when Manager vtable [3]-slot `IgnoreTeleport…` (S2 name; INFERRED to be a mission/challenge override) returns true.
2. `GetCensusTargetInfo`:
   1. Return false if `count == 0`, or if `liveCount >= count` (unless that override is true).
   2. Otherwise build a weighted choice over the group's `Members[]` (`tLWGroupEntry {Category RefSpec, SpawnProbability}`): `r = rand % 100 + 1`, take the first member with `r <= 100 * cumulativeProbability`.
   3. Then pick uniformly inside the chosen `livingworld_entitycategories` (class key prefix `D3B4F85E…`): `(int)(rand01 * 100) % numMembers`.
   4. Return that member's `livingworld_entity` key.
- So **population is per region and global.** The count of the region under the random point is compared with the number of live pedestrians or vehicles anywhere. The hard caps (40 / 24) are the entity-pool sizes.

#### R3.5 Creating the entity (RECOVERED)

**`CensusMan::SpawnPedestrian` 826B8038.**
- Entity keys `security_nsz01` / `security_nsz02` (`Attrib::hash64`) spawn only if `LayerMan` layer 6 has a key at the point.
- It requires the spawn-allowed byte.
- It resolves `livingworld_entities[key]` → model → `livingworld_models.Load_Model` → `RecipeMan::GenerateModelAssetID`.
- It then checks model residency (it does not stream on demand here). INFERRED from the asset-ID check before creation.

**`LWPedestrianCensusMan` spawn 82E22F30.** Unless forced:
1. Run the ground/placement probe `sub_82C46460` (via `sub_82C46348` → `sub_82C460E0` → unnamed 82926xxx helpers; argument 0.5). The call must return 1, and the probe's output position is used. Whether it is a navmesh or a collision probe is not established: University carries no navmesh records.
2. Reject if the point is inside any trigger volume from `ILWManager::BuildSkaterTestAABBox`.
3. Gather pedestrians within 8 m (KD tree) and DMOs within 12.5 m.
4. Create through the factory, set the target transform, and set up the collision bodies in the physics island.

**`LWVehicleCensusMan::Spawn` 82C36300.**
1. `RAINMan::GetRoadData(xz)` must hit a Road.
2. The point's distance along its SuperRoad must lie in [15, length − 15].
3. Keep lanes where `SuperRoad::IsGoodToPutVehicleOnPos(pos, lane, 15.0, 0, …)` passes, and pick a random lane.
4. Create the vehicle and put it on the lane.
5. Push DMOs within 20 m. The vehicle is destroyed again if a DMO overlaps it.

#### R3.6 Cull (RECOVERED, `EvaluativeCullPedestrians` 826BA8B0, `EvaluativeCullVehicles` 826BAAB8)

For each live entity:
- If it is census-managed (core-data byte +240 bit 0x80, "allow culling") and `|p - centre|² > cull²`, call `RequestCull`.
- Entities that are not census-managed (security guards and similar) only get an "outside cull radius" notification through an interface call.

**Other culls.**
- `Manager::RequestAllCull` 826BEAD0 and `RequestCensusManagedCull` 826BEB68 / 826BEBC8 (trigger volume), for missions.
- Vehicles also cull themselves when they leave the road network (R6).
- `Pedestrian::OnCullRequested` 82E34CF8 / `RequestExplicitCull` 82E34BB8.

#### R3.7 Free Play sliders (RECOVERED)

**FE side.**
- The options model lives at `StateManagerFrontEnd->(+0)->+136`: **+60 traffic float, +64 pedestrians float, +68 A.I.-skaters byte**.
- `GetTrafficSetting` 825AD680 / `GetPedestrianSetting` 825AD6F8 return `(int)(f * 10 + 0.1)`.
- The native registered as **`GetAISkatersSetting` is `sMethod_GetSecuritySetting` 825AD780**, which returns the +68 byte (`Initialize` 825AD570). In other words, the symbol is named "Security" but the movie calls it "AISkaters".

**On confirm.**
- `sub_8260A4E8` case 3 (options screen) and `sub_82706938` (going in game) copy:
  - traffic (values < 0.09 become 0) → **`sGameInfo+332`**
  - pedestrians → **`sGameInfo+336`**
  - A.I. byte → **`sGameInfo+340`**
- `sGameInfo` = `Sk8::BE::CommonBackEnd::sGameInfo` at **830B7AE8**; `gameMode` at +0.
- Defaults (`sub_824FAB90`): 1.0, 1.0, 1.

**Game side, every frame (`sub_826B7010`).**
- If `gameMode == 3` (`GM_ProfileFreeSkate`):
  - `CensusMan+136 = clamp01(sGameInfo+336)` (pedestrians)
  - `+140 = clamp01(sGameInfo+332)` (vehicles)
- Otherwise both are 1.0.
- If a scale is below 1.1920929e-7 and the component has entities (and Manager vtable +156 is false), call component `RequestAllCull` (vtable +48) for pedestrians (`Manager+20`) or vehicles (`Manager+2708`).
- The scale multiplies the census count (R3.4): slider 5 halves every region's target, slider 0 empties the world of census pedestrians or vehicles.

**A.I. byte.** It is read only by `AISkaterManager` (8245C71C, 8245AADC) and only in `GM_ProfileFreeSkate` (R7).

### R4. Execution groups and LOD (RECOVERED)

**Rates.**
- `LWExecutionMan<T,3>::CreateExecutionGroups` is passed `{30, 10, 3}` Hz for vehicles (Manager init 826BB8E0 at 826BB9E8..826BBA14) and pedestrians (82E24148 at 82E24170..82E2419C).
- `LWExecutionGroup<T>::Init(rate)` 82E44D28 creates `60/rate` buckets (2, 6 and 20) with `dt = 1/rate`.
- `Manager::UpdateExecutionGroups` 826C01B8 advances every group's current bucket by one each frame. Bucket states: 2 = previous, 1 = current, 0 = next.
- So an entity in group g is fully updated (AI, state graph, navigation) once every `60/rate` frames with `dt = 1/rate`.
- Entities flagged for explicit update are pulled forward (helper reading of `GetPreFrameBucketContents`, R6).

**Group selection.**
- `LWBasicEntity::TestLOSim` 82E0C310 measures squared distance from `ILWManager` vtable +124 on the global 83085494 against the entity's `LWAttribCache` (`LWAttribCache::Refresh` 82E0B8F8 fills it from `livingworld_models`):
  - group 2 if `d > cache+64`;
  - group 1 if `d > cache+48`;
  - else group 0.
- The four cache vectors are:

| Cache offset | `livingworld_models` key | Pedestrian `default` | `vehicles` |
|---|---|---|---|
| +16 | `99DD8F0F82269171` | 5.0 | 20.0 |
| +32 | `F918C4555E23B93A` | 10.0 | 40.0 |
| +48 | `1023CAADFC90B0A1` | 5.0 | 20.0 |
| +64 | `1B9D7CDEC5BAD784` | 10.0 | 40.0 |

- The global 83085494 is the `LivingWorld::Manager` itself (`InitLWMan` 826BBD5C stores `this` there), and its vtable +124 is `GetSimulationCenterPosition` 826BE7D0. So the LOD distance is measured from the **local skater**, not the camera (RECOVERED; the helper's vehicle notes and the S2 import call it "camera").
- Result: **pedestrians simulate at 30 Hz within 5 m of the skater, 10 Hz within 10 m and 3 Hz beyond.** Vehicles use 20 m and 40 m.
- `UpdateLOSStates` 82E43AC0 moves entities between groups when the result changes (core data +236 = current group).
- Presentation animation still advances every frame through `AnimMan`. INFERRED from `sub_826B6AB8` being called every tick and the sim-LOD playback names (`kSimLODPedestrianPlaybackName`, `Pedestrian::SetUpSimLODAnimation` 82E3B240).

**Other cost limits.** Vehicle ground rays only at LOSim 0 (R6). Pedestrian ground rays are batched per bucket. Spatial KD trees are rebuilt every frame.

### R5. Pedestrians

**Per-frame work** (pedestrian exec man, R2).

Stage +20 = 82E239A8, called from `sub_826BE140`:
1. Gather this frame's bucket from the 3 groups and sort it.
2. Per pedestrian:
   - a vtable +212 call with the local skater position;
   - then +112 / +116 / +120 = pre-state-graph update, state graph and post update with the group dt. `Pedestrian::PreStateGraphUpdate` 82E37F68 updates timers, the mood list, entity knowledge, needs and wants, the hand prop and the takedown target.
3. **`Task_UpdateNavigation`** 82E23EB0: navigation object calls (seek, nav modifiers, nav rig).
4. **`CreateGroundLineTestBatch`** 82E23B28.

Stage +16 = 82E238C0, called from `sub_826BE020` the next frame:
1. Swap the double-buffered ground batch.
2. `ProcessGroundLineTestBatch` 82E23C50, which calls `Pedestrian::ForcePositionToGroundPlane` 82E38158 with ground position, normal, surface id and on-ground flag. `ReceiveGroundDMOLineTestBatch` does the same for standing on DMOs.
3. The current targets' animation update (component +176 → +4) and vtable +140.

So the ground height a pedestrian uses is one batch old (RECOVERED structure).

**Movement model** (RECOVERED structure; numbers mostly in data).

*Targets.* `ITargetIterator` implementations:
- **`RoadNetworkTargetIterator`** (ctor 82E2F3A0, `Start` 82E2F558, `IncrementTarget` 82E30CE0, `GetTargetSelection` 82E308E0, `CanProceedToTarget` 82E30B40). It walks `PedRainNode`s.
  - `Road::PopulatePedData` 82E13880 makes each RAIN road a `PedRainNode` of type Road. Its ends link to the next road, or to two crosswalks at an intersection: pin p and (p ± 1) & 3.
  - `PedRainNode::GetStart` / `GetEnd` (82E128C0 / 82E12AC8) place road nodes from the first and last segment edge vertices, and crosswalk nodes on the intersection's **inner vertices**.
  - **Crossing rule** (`CanProceedToTarget`):
    - a crosswalk needs start and end nav targets reserved;
    - on a light-controlled intersection, the pedestrian light for that pin must be state 2 (walk) with **more than 3.0 s** left;
    - unlit intersections are always allowed.
- **`WaypointTargetIterator`** (82E31538.., waypoint data via `Manager::RegisterWaypointData` 826BCF78; arena type `WAYPOINTDATA`).
- Patrol zones (`LWPatrolZoneOwner`, `LWWorldPainterPatrolZone`, security guards).
- Mode switches: `Pedestrian::SwitchTargetingMode` 82E35E80 / `SwitchNavigationMode` 82E360F0.

*Steering.*
- `Sk8::LivingWorld::Navigation`: `SetSeekDestination` 82E2BE58, `UpdateSeekDirection` 82E2BEE0, `HasArrived` / `HasArrivedXZ`, `TargetExplicit`.
- It drives a **`Pathogen::NavRig`**. The navmesh arena types are `NAVMESHDATA` / `NAVMESH` (0x00EB0012 / 0x00EB0022), (none in University) - the mesh it uses is the NavPower record 0x00EB0027 ("Pedestrian navmesh", 2026-10-31; the rest of this sentence is superseded). Old INFERRED: the rig steers straight at the current target with the nav modifiers and no mesh path-finding there. Not verified in code.
- Nav modifiers each recommend a target and speed:
  - `GeneralNavModifier`: rules of the road, avoid/oncoming 82E2D3F8..82E2E12C.
  - `SkaterAvoidanceNavModifier` 82E2E538. `Condition_ShouldAvoidSkater` 82E2E738 predicts the closest point on the skater's velocity ray. It avoids when `0 < t < predictionTime` and the closest-point distance is less than `outerAvoidRadius`.
  - `VehicleAvoidanceNavModifier` 82E2C0C8.

*Locomotion.*
- `IntentGen::UpdateBaseLocomotion` 82E29D98 takes the desired speed (navigation object, or the first active nav modifier's `GetSuggestedSpeed`).
- It maps that speed to motion-graph intents through **`livingworld_entity_animation` field `9C9A4F2CB1CC45DE`** (`tLocomotionSpeedIntentMapping[]`, entries `{speed threshold, intent strings…}`, thresholds 0.0 and 1.0 in the default data), with **+0.25 hysteresis** above 1.0. A "Strafe" mode is used when the nav object asks for it.
- Turning uses `SetCharacterRotateToTarget` / `SetCharacterStrafeRotateToTarget` / `DetermineOverrideTurningIntents` and `Pedestrian::GetMaxTurnRadius` 82E3BED8.
- The graph is `state/livingworldentities/pedestrian/MotionGraph_Pedestrian.xml`, named in `livingworld_entity_animation` `default` and running as the generated `TemplateHC<HCDelegate_MotionGraph_Pedestrian>`. Above it sits the AI graph `HCDelegate_Pedestrian`, with states such as `Wander_5`, `WanderMode_15`, `FollowRoad_41`, `NoRoad_23`, `RunFromHonker_7`, `Colliding_3`, `ObserveCollision_42`, `Fleeing_56`, chase/taze/takedown states, and `Plugin_8` for plugin behaviours.

*Transform.* `Pedestrian::UpdateTargetTransform` 82E36D70:
1. Apply the animation's **root-motion** delta to the transform.
2. Run `cLivingWorldSpatialAdjust::Update` (ground offset, collision sliding, nav rig), then a look-at rebuild.
3. Optionally apply `RotateToTarget` from the active intent packet (min angle `kMinRotateToTargetAngle`).
- So **walk speed is the animation's speed**. There is no velocity integrator.

**Reactions.**
- `Pedestrian::OnEntityCollision` 82E38FB8 → `DetermineOverallCollisionType` 82E38400 → the `Behaviours::PedestrianColliding` state behaviour (`Begin` 8269DA00): knockdown/falling → recovering → `DetermineGetupCollisionType`.
- Jump or step aside: `Pedestrian::CreateJumpAvoidIntentPacket` / `CreateStepAvoidIntentPacket`, and the "Avoid…/JumpBack" motion-graph states.
- Mood events (`cMsgMoodEvent`, `tPedestrianStateStorage::ProcessNewMoodEntry` 82E41060, `livingworld_entities_moodreactions`) drive cheer, flee and so on.
- Head tracking (`LWPedestrianMan::UpdateHeadTracking` 82E244B8) and post-adjust (`cLivingWorldPostAdjust::Update` 82E27F90).
- Wipeout scoring: `Score::HoM::PedestrianWipeoutScorer`; message `cMsgLivingWorldWipeout`.

**Skater avoidance and knockdown, read for the port (2026-10-30; IDB copy, decompiles in the session scratch
`livingworld_re/out5`).**
- `SkaterAvoidanceNavModifier::RecommendTarget` 82E2E538 only looks at a skater within **10 m** (distance² ≤ 100) moving
  at **1 m/s or more** (speed² ≥ 1), and skips while the local skater is in a state flagged at +304 or the pedestrian is
  busy (+1416). RECOVERED.
- `Condition_ShouldAvoidSkater` 82E2E738: `ClosestPointToRay(skater position, skater velocity, my position)`. The ray
  parameter is the time until the skater is closest; avoid when `0 < t < mSkaterAvoidPredictionTime` and the squared
  distance from that point to me is below `mOuterAvoidRadius²`. RECOVERED.
- `HandleBurdened_SkaterAvoid` 82E2E890: **jump** when the skater's speed² > `mSkaterBigAvoidSpeed²` and the miss is inside
  `mInnerAvoidRadius` (and the skater is not in two excluded states), else **step**. The direction is the angle from the
  nav rig's facing to `mVectorFromClosePointToMe`, wound about +Y: inside ±`mForwardAvoidanceAngle` of ahead "Forward",
  within it of behind "Back", from π + angle on "Right", else "Left". It builds the "Avoid" intent packet with
  `CreateJumpAvoidIntentPacket` 82E36B58 / `CreateStepAvoidIntentPacket` 82E36C18 (anim intent "Jump" / "Step" + the
  direction; `RotateToTarget` off). RECOVERED.
- The values of the five `m*` fields come from attributes whose hashes are not mapped yet (the constructor was not found;
  `livingworld_entities_navigation` default floats 2.0 / 7.5 / 30.0 and `livingworld_entities_locomotion` 0.5 / 1.0 / 8.0
  / 2.0 / 2.0 / 45.0 are candidates). OPEN.
- The clips are `livingworld_entity_animation` lists: default `AvoidJumpForward` NPC_AVOID_BIG_F / F2, `AvoidJumpBack`
  NPC_AVOID_BIG_B, `AvoidJumpLeft` BIG_L / L2 / L3, `AvoidStep*` (tAnimAttributes rows; the bank has NPC_AVOID_SML_F / B /
  L..L4); no right lists (`CollisionRightStanding` is empty for default), so right is the left clip mirrored. Female and
  granny override some lists (FEM_AVOID_*, GRAN_*).
- `Pedestrian::OnEntityCollision` 82E38FB8 / `DetermineOverallCollisionType` 82E38400 classify the contact (vehicle,
  DMO, world slide, Light for tags 1..2 on a light-hit capable state, else Full). `PedestrianColliding::Begin` 8269DA00 sets
  the collision packet (type + direction intent strings from tables 830218C0 / 830218B0); a Full hit runs
  knockdown/falling, then `UpdateKnockdownFallingCollisionState` 8269E058 counts `RecoveryTimer` down from
  `WipeoutAttemptRecoveryTime` (livingworld_entity_animation) and moves to Recovering; `DetermineGetupCollisionType`
  8269E460 picks the get-up from two thresholds (0.5 / 1.0 defaults). The bank's chain is NPC_HRH_STND_<F|B|L1>_0_N ->
  NPC_HRH_GRND_<d>_0_CYC -> NPC_HRH_GETUP_<d>_0_N (FEM / BUM have their own get-ups). The recovery time value is OPEN.

**Animation assets** (strings in the image): `data\anim/PedestrianSkeletonPres.abin`, `PedestrianSkeletonSim.abin` (`PedestrianSimLODDB`), `PedestrianLeftHandRegular.abin`, `PedestrianFaceRegular.abin` / `PedestrianFaceFull.abin`. `LivingWorld::AnimMan::Init` 826B6028.

### R6. Vehicles (helper pass; spot-checked as listed at the top)

**Data: RAIN** ("road AI network")
- Arena object `RWOBJECTTYPE_RAINDATA`, registered by `cProcessArenaAsset::ProcessRAINData` 82C9B3A0 (sim registry type 25). `Simulation::RegArena` 8285AC70 calls `RAINMan::AddRAINData` 826B1B28; `PopulateRAINZones` 826B3280 builds KD trees on the next `RAINMan::Update`.
- On-disk layouts. All pointers are self-relative offsets; fixups are at 82962890 / 82962A40 / 82962C18.

| Record | Size | Fields |
|---|---|---|
| `tRAINData` | 64 | AABB, counts at +32 / +36 / +40, then `pIntersections` (stride 608), `pRoads` (stride 160), `pSuperRoads` (stride 64) |
| `tRAINSuperRoad` | 64 | +0 id, +8 dest intersection id, +16 dest pin, +24 origin intersection id, +32 origin pin, +36 length, +40 width, +44 parking-lane width, **+48 speedLimit (m/s)**, +52 numLanes, +56 flags (bit0 parking lane, bit1 lane change allowed) |
| `tRAINRoad` | 160 | +0 id, +8 / +64 origin and dest pin (56 B each), +120 numSegments, +124 pSegments (stride 224), +128 speedLimit, +132 numLanes, +136 width, +140 length, +144 aggregate length, +148 startSegment, +152 superRoadID |
| Road segment | 224 | Hermite `tRAINCurve` (CurveMat 4x4, length, arc-length table); `Vertices[4]` at +80 (left and right edge at start and end); `Tangents[4]`; aggregate length at +208 |
| `tRAINIntersection` | 608 | `InnerVertices[4]`, `OuterVertices[4]`, incoming and outgoing pins, speedLimit, **lightControlled** +580, id +584, passages +592 / +596 |
| `tRAINPassage` | 112 | curve, **maxPassageSpeed** +80, origin and dest pin and lane |

- Geometry:
  - `Curve::CalculateParamFromArcLength` 82E108E0 maps arc length to t through the arc-length table. Evaluation uses the global basis 830BD3C0 (runtime-filled; INFERRED Hermite).
  - `Segment::EvaluateTransform` 82E13E80: position = curve(t) − widthVec(u) · (w − 0.5), with u = s/L along the segment's edge quad.
  - Lane fraction `Road::EvaluateWidthDistance` 82E139C8: `w = (2*lane + 1 + offsetFromLane*roadWidth) / (2*numLanes)`.
  - `RAINMan::GetRoadData` 826B3B18 = KD `FindNear` radius 10 m plus point-in-quad. `GetIntersectionData` uses 40 m.

**Driving** (per vehicle, from `LWVehicleExecutionMan::UpdatePreFrame` 82C36AC0)
- Sequence: `PreStateGraphUpdate` 82C3D918 → vehicle state graph (`Continue*::Update`: FollowingLane 82C376E8, Impatience, ChangingLane, PullingOver, StayingParked, PullingOut, PassingIntersection) → `UpdateTargetTransform` 82C3F758 / `UpdateVisionArea` 82C400A8.
- **Advance:** `pos += speed/60 * (backingUp ? -1 : 1)` (82C3C3C0; dt ignored).
- **`UpdateSpeed`** 82C3FF38:
  - `limit = (1 + speedLimitDelta + skitchDelta) * SuperRoad.speedLimit`;
  - `speed += accel*dt`;
  - when accelerating past the limit, accel = 0;
  - when `accel <= 0.001` and `speed <= 0.01`, the vehicle stops.
- **`UpdateAcceleration`** 82C3FA08. With no obstacle, accel ramps by the characteristics value (+0.2 per frame by default) up to `mDefaultAcceleration`, which is uniform in [2, 5] by default. With an obstacle at distance d and stop margin m:
  - `d > speed + m`: no change;
  - `m < d <= speed + m`: `accel = -speed² / (2(d - m) + 0.001)`;
  - `d <= m`: hard stop (or `-speed` with a skid flag, for entities).
- **Following.** Per-lane sorted vehicle lists on each SuperRoad. `UpdateFrontVehicleParams` 82C41120 uses gap = front pos − my pos − half lengths, margin = 0.5 × length.
- **Intersections.**
  - Passage choice is uniform random among those available for the lane (or the emptiest destination lane when the "travel intent" bit is set).
  - `Intersection::PassageApproved` 82E11E90 returns:
    - 0 go;
    - 1 red or yellow (**a turn to `(originPin - 1) & 3` is always allowed**; unlit intersections act as stop signs with max passage speed 0.1);
    - 2 too fast;
    - 3 conflicting passage occupied;
    - 4 exit lane full.
- **Traffic lights** (`RAINMan::Init` 826B1540, `TrafficLight::Update` 82E158D8, fixed 1/60 per tick).
  - 4 global lights, one per pin index, shared by all intersections.
  - Even pins: R0.5, R8, R0.5, G7, Y1. Odd pins: R0.5, G7, Y1, R0.5, R8. Both are 17 s cycles.
  - Pedestrian walk = the first 60 % of green, then "brisk" for 40 %.
- **Decisions** (`MakeNewActionDecision` 82C41CD0, every 10 m driven by default):
  - impatience lane change after a 6 s wait;
  - density lane change;
  - park (probability 0.02, taxi 0.04).
  - `MakeNewBehaviourDecision` 82C42348 rolls AvoidSkaters / AvoidNPCs / AvoidPileup / WillRunRedLight / WillHonk from `livingworld_vehicle_drivers`.

**Player and pedestrians**
- **Vision.** A vision quad ahead of the vehicle is sized from its box, widened with speed, and lengthened by `speed + minDistToFrontEntities`.
- `CheckEntitiesAgainstVision` 82C40B70 tests pedestrian, DMO and skater points registered on the road network (in the quad or the cylinder). The nearest one becomes an ENTITY stop.
- The check only runs when the entity type is avoided (driver flags), or above 20 km/h.
- **Horn** (`UpdateHornState` 82C40660): 4 s waiting for a vehicle (taxi 1 s), or 2 s for an entity.
- **Collision.** The vehicle is **kinematic**. The skater collides with a `GR_PHANTOM` skater-contact body (`cLWVehicleCollision`). `Vehicle::OnEntityCollision` 82C3C150 records `mSkaterCollisionFlags |= 1 << playerID`; the skater's response is in the skater collision code (not traced).

**Ground and wheels**
- 3 rays per vehicle (`AddGroundTestsToBatch` 82C3DA68): ±2 m around the corners, only at LOSim 0 or for the static flag.
- `ReceiveGroundTestsFromBatch` 82C3DCA8 builds the pose:
  - forward = P1 − P2;
  - up = cross(forward, P1 − P0);
  - position = midpoint of P0 and P2.
- `UpdateWheelAdjustments` 82C3DE68: `spin += |v|/60 / wheelRadius`, wrapped at 2π; steer angle = acos between body forward and the target wheel heading.

**Despawn**
- `UpdateTargetRAINInfo` 82C3E048 / `UpdateTargetTransform` requests a cull when:
  - the current road or intersection is missing;
  - no passage was chosen at an intersection;
  - the next pin is a dead end (type 2).
- Census cull beyond 110 m.
- `Vehicle::OnCullRequested` 82C3BF28 calls `RemoveFromRoadNetwork` 82C3D6B0.
- There is no stuck or timeout despawn.

**Attributes**
- `livingworld_vehicle_characteristics`: specs `default`, family, minivan, sports, taxi, truck.
- `livingworld_vehicle_drivers`: `default`, `normal`, `fast`, `reckless`, `taxi`.
- The `vehicles` entity uses characteristics `default` and driver `driver_normal`.
- Full key/value table: the helper report in the session scratch (`livingworld_re\veh\`). Main values:
  - accel 2..5 m/s², ramp 0.2;
  - front gap 0.5 × length, intersection gap 0.5 × length, parking gap 3 × length;
  - decision every 10 m;
  - driver speed choice weights normal 0.8 / slower 0.2 / faster 0;
  - `livingworld_roadnetwork` lane-change tangent factor 1.3 with 10 curve points;
  - traffic lights green 7, yellow 1, all-red 0.5, ped brisk 0.4.

### R7. A.I. skaters (helper pass; spot-checked as listed at the top)

**What they are.**
- Spawn chain:
  1. `AISkaterManager::SpawnAISkater` 8245DA78 creates a `PlayersBackEnd` player of type `AI_Ambient` (2).
  2. It binds a recipe in the 5-slot `SkaterAssetManager` and posts **`cMsgSpawnAi`** (0x3405243E, 112-byte payload: matrix, recipe, slot, client type, profile name).
  3. `SkaterManager::OnCommand` case 0xA → `SkaterManager::SpawnAi` 82598600 allocates a full `Sk8::Actor` (0x780), calls `Reload()` (model and physics from the recipe), then `Actor::CreateAiController` 82592098.
- `AIClientType`: AMBIENT 0, CHALLENGE 1, TEST 2, TEST_SCENARIO 3, PLAYER 4.
- **Input.** `Actor::GenerateActionGraphIntents` 82594310 clears the intents map. With an `AIController` at `Actor+1828`, it calls the top Move → `PathController` vtable +28 (824701F8) instead of `ActionGraphInputListener::Fill`.
  - `PathController::Update` 8246FA30 writes intents. Locomotion: `TurnIntent`, `PushingIntent`, `BrakeIntent`, … Tricks: `TrickIntent`, `TrickHeightIntent`, `ManualIntent`, slide intents. Off-board: `OB_*` intents.
  - `BlendToPath` 8246DB50 fills `AIPhysicsInput` (`Actor+1840`): desired deck transform, desired velocity and an optional recorded trajectory. `PhysicalPlayerHiLOD::Update1_ProcessInput` 82DB4048 copies it into the processed physics input.
  - **Same physics pipeline as the player.**

**Manager schedule** (`AISkaterManager::Update` 8245A7E8, called in `SimUpdate1` at 82859F20; `UpdateAmbientSkaters` 8245BA28, `t = tick % 60`):

| `t` | Pass |
|---|---|
| 0 | unspawn (8245D520) |
| 15 | model preload/swap (`sub_8245B400`; 1800-tick cooldown) |
| 30 | **spawn** (8245C548) |
| most other ticks | maintenance (`sub_8245A9B8`) |
| every tick | `UpdateAmbientSkatersBehaviors` (`WanderBehavior` → `FollowPathMove`) |

- **Prevent conditions** (`ShouldPreventAmbientSkatersCurrently` 8245C4A8). Any of these unspawns all ambient skaters every tick:
  - the "allow" flag (`+610`) is clear;
  - party play;
  - an A.I. challenge is active, or a challenge A.I. exists;
  - the zombie cheat is on (`Simulation+0xD4` LivingWorld::Manager vtable +0x9C = IsZombieMode 826C1438). CORRECTED 2026-11-23
    (bugfix-nov20b, asm read): this was listed as "a cutscene is playing" from a mis-typed Skate 2 slot name (`mNISMan`); there is
    no cutscene condition. Only type-2 (ambient) slots are unspawned; challenge (type 3) and reserved slots are not touched.
- **Caps.** Ambient max = 3 (0 when `+608` is set; INFERRED to be online). Total A.I. actors = 5.

**Spawn pass, once per second**
1. Origin = camera position (or stream focus).
2. Candidate paths: `PathManager::GetPathsInDistanceRange(origin, 60, 90 m)`, measured by the **first node** (4..30 m in the front end), filtered to ambient `am_*` paths.
3. Candidate recipes: currently loaded, unused skater recipes (`characters_marquee`).
4. **Free Play option:** `aiOption = (gameMode == 3) ? sGameInfo+340 : true`. With it off, only recipes reserved by living-world slots may spawn.
5. Score: reject paths whose start is within 5 m of any skater. Otherwise `rand % 400` plus a proximity penalty (other skaters within 10 m). Lowest score wins.
6. Spawn at path node 0 (`Node::GetMatrix` 82453C58).
- There is no general visibility test in game.

**Unspawn pass**
- An ambient skater is removed when it is more than **120 m** (3D) from the origin, more than 1000 m in height difference, or over quota.
- Excess skaters, or skaters whose recipe is no longer usable, are told to bail (`WipeOutRequestIntent`) and removed once their speed is below 0.2.

**Paths** (`RWOBJECTTYPE_AIPATHDATA`; `PathManager::AddPathToDatabase` 824586E0 from `RegArena`; challenge paths `data\content\aipaths\AIPATH_Challenge_<branch>.rx2`).
- Node, 44 B: position, velocity (length = recorded speed), packed board and body quaternions, extended data, frames since the previous node, corridor width left and right, event type (StartTrick / EndTrick / Wipeout / IncidentalAir), flags (0x08 = off-board).
- Extended node data, 40 B: recorded trajectory and trick scorable index.
- Path: id, nodes, flags, allowed-skater u64 mask, skill level, branch groups.

**Steering** (`PathController::Update` 8246FA30)
- Node tracking with look-ahead nodes at +2, +15, +30 and +45 recorded frames.
- **Turn:** `clamp(|headingError| / 18°, 0, 1)` written into Turn, BodySpin and KickTurn intents (`OnBoardMotion::TurnOnGround` 82471070).
- **Speed:** desired = recorded speed at the +30 node.
  - Push when `speed < 0.97 * desired` (with modifiers) and heading error < 40°.
  - Brake when `speed >= desired`.
- **Leaving the path:** the path is left beyond 1 m of deviation and rejoined within 0.5 m. `ObstacleAvoider` (15 obstacles: skaters, pedestrians, vehicles, DMOs) adjusts speed and width.
- **Bail:** ambient wipeout lasts 5 s (clamped 1.5..7.9), then a respawn on a safe node behind with an 8-frame puppet hold.
- `Actor::TeleportSomewhereAppropriate` 82592518 simply unspawns ambient A.I.

**Tricks**
- `CheckForImpendingTrick` 824691A0 looks up to 60 frames ahead; `GenerateTrickIntents` 8246A2E0 fires them.
- Ambient `TrickSwapMode` = RandomSwap. Air and flip tricks are redrawn from the `ai_skater_profiles` `ProfileTrickEntry` weight lists (ollie or nollie) by `WeightGroup::GetRandomTrick` 8245FE58. Other categories pick a same-category trick by `playerID % count`.

**Attributes**
- `ai_skater` `default`: 38 fields. The code reads a field by the low 32 bits of the 64-bit field hash. The idx→use map is in the helper report; main values: turn normalisation 18°, push heading 40°, path search radius 4 m, join 0.5 m, leave 1 m, max wipeout 2 or 3 s (non-ambient), obstacle radius 0.5.
- `ai_skater_profiles`: 193 profiles; trick weights plus an `EAISkater` id.

### R8. Minimal faithful implementation plan (in order)

Legend: **REQ** = needed for a faithful first version; **HOST** = may be stubbed or host-implemented at first, with the original behaviour noted.

1. **REQ: frame scaffold.** A `LivingWorld` module ticked from the fixed 60 Hz sim step at the R2 positions:
   - pre-update (census) before skater physics;
   - entity logic after `UpdateAnimation1`;
   - transforms and collisions after physics.
   - Use dt = 1/60 everywhere the game hard-codes it.
2. **REQ: data loaders.**
   - World-painter region layers 2 and 3 (pedestrian and vehicle census; the Data section's extractor).
   - `skatercollections` classes: `livingworld_census`, `livingworld_census_ranges`, `livingworld_categorygroups`, `livingworld_entitycategories`, `livingworld_entities`, `livingworld_models`, `livingworld_vehicle_characteristics` / `_drivers`, `livingworld_roadnetwork`, `livingworld_trafficlights`, `ai_skater`, `ai_skater_profiles`.
   - Arena objects `RAINDATA`, `NAVMESH`/`NAVMESHDATA`, `AIPATHDATA`, `WAYPOINTDATA`.
   - All of it read from the raw game folder (public-build rule).
3. **REQ: census spawner** exactly as R3:
   - the round robin over 4 types (DMOs and props may be skipped initially: **HOST**);
   - speed-lerped circles and velocity shift;
   - the 2-try / 1-spawn loop and initial fill of 6000 / 600 at 8..80 m;
   - region count × slider, truncated, against the live count;
   - weighted category pick, then uniform member;
   - cull beyond radius;
   - pool caps 40 / 24.
   - Use the game's LW random stream semantics (`Sk8::Random` 83085484); seeding order and exact sequence are **HOST** until traced.
4. **REQ: Free Play wiring.**
   - Options model floats → `sGameInfo` equivalents (snap < 0.09 to 0).
   - In free-skate mode: scale = clamp01; 0 culls all of that type.
   - The A.I. byte only gates ambient A.I. spawns in free skate.
5. **REQ: execution groups.**
   - 30 / 10 / 3 Hz buckets (2 / 6 / 20) with dt = 1/rate.
   - Group by distance from the local skater against the model LOD radii (5 / 10 m pedestrians, 20 / 40 m vehicles).
   - This is also the main CPU guard.
6. **REQ: vehicles** (R6):
   - RAIN geometry and lane evaluation;
   - spawn on lane (15 m end margins, 15 m length test);
   - lane following with `GetCurvePosUpdate`, `UpdateAcceleration` / `UpdateSpeed`;
   - per-lane ordering and the front-vehicle stop;
   - the 4-light 17 s cycle and `PassageApproved` with random passage choice;
   - kinematic pose with the 3-ray ground fit;
   - cull on network loss.
   - **HOST at first:** parking, lane changes, impatience, skitch assist, horn, lights, alarm, vision skew. Use a simple forward-quad entity stop (pedestrians and skater) first.
7. **REQ: pedestrians, phase 1.**
   - Spawn with the ground probe, then road-network targets: sidewalk along road edges, crosswalks gated by the pedestrian light with more than 3 s left.
   - Root-motion locomotion from the pedestrian motion graph and its speed → intent table.
   - Ground from line tests applied one batch later.
   - Skater avoidance by closest-approach prediction.
   - Knockdown on skater collision through `PedestrianColliding`.
   - **HOST at first:**
     - `Pathogen` mesh path-finding: absent from University data anyway. Use a straight-line seek to the RAIN or waypoint target with ground rays, labelled as such;
     - moods, conversations, hand props, chase/security, waypoint spectators, head tracking, face and hands;
     - prop-driven pedestrian spawns.
8. **REQ: A.I. skaters** (R7), once the player actor can be instanced more than once:
   - second and later `Actor` instances driven by an intents map;
   - `AIPathData` loader;
   - `PathController` turn / push / brake / trick-start core;
   - manager schedule and caps (3 / 5), 60–90 m ring spawn, 120 m unspawn;
   - Free Play toggle.
   - **HOST at first:** obstacle avoider beyond skaters and pedestrians, rubber banding, NavMesh fallback controller, audio and gestures, model preloading (treat recipes as resident).
9. **HOST: presentation.** Fade distances (`tLWOpacityDistance` in `livingworld_models`), hands, faces, LOD meshes and sim-LOD animation can follow once the above runs. Animation still advances every frame even when sim runs at 3 Hz (INFERRED).

### R9. Open questions

1. `GetPointCensusInfo`'s override bool (Manager vtable slot named `IgnoreTeleportToBreadcrumbOnNextNIS` in the S2 import) and Manager vtable +156: which mission or challenge states bypass the slider and the population check.
2. The consumers of the extra census fields: vehicle Int32 `FFE5E258…` (15/20) with `CensusMan` "min vehicle spawn target" = 15, and pedestrian floats `4936C5A5…` / `4432C5AC…`.
3. (Answered 2026-10-31: the spawn probe snaps to the navmesh within 0.5 x 1.3 m, and University has a navmesh.) Sidewalk lateral offset in `PedRainNode::GetStart` / `GetEnd`.
4. The `LivingWorld` random stream (seed, call order). Needed for exact replays only.
5. Skater-side response to vehicle contact (who sends `cMsgPlayerHasCollidedWithLWVehicle`; knockback). Pedestrians: answered 2026-10-31, see "The skater hitting pedestrians" (group 11 capsules in the solve, the ordinary skeleton feedback). Vehicles are group 8 (`maximum_group_8_force` -> wipeout reason 7, `Wipeout_GroundVehicleContact` 9.0) and are not in the port's solve yet.
6. Exact decoded intent strings of `tLocomotionSpeedIntentMapping` (string-table indices) and the pedestrian motion graph's walk-speed clips. These belong to the Data section and the motion-graph decoder.
7. A.I.: the living-world slot table at `(Simulation+224)->+92` (3 slots reserved for living-world skaters), `PickBestPath` cost, `ObstacleAvoider` strategy maths.

## Port (deck viewer): what runs today

(2026-11-12: the pedestrian animation and navigation, the give-way values, zombie mode, the AI skaters' root frame and the
collisions changed in "Bug pass 2026-11-12" at the end of this file; where the text of this section differs, that section
is the current one.)

`--living-world` turns the population on (tools/deck_viewer/living_world.hpp, living_world_system.hpp). Inputs:
`private/livingworld/peds|vehicles|aiskaters/*.s3skater` (Models), `<District>.s3census` and `<District>.s3rain`
(`tools/livingworld/pack_population.py` over the Data JSON), `<District>.s3aipath` (`tools/livingworld/pack_aipaths.py`),
the stock banks `PedestrianSkeletonPres.abin` and `OnBoard.abin`, and the retail board.

**Switched off** (`living_world = off`, the default): the system is still built when the district needs a part of it: the challenges' sign-up
characters, follow leaders and opponents, called skaters, the people of a challenge's world script (`research/PRESENTATION_DIRECTOR.md` section 5) and,
since 2026-12-22, the cars, when the career has a challenge open there whose goal asks how many were hit (`ObjectiveHOM.GetNumVehiclesHit`:
only "Free Ride" hom_indu_01 in the story). HOST: new cars then come only while such a challenge runs (`Settings::new_traffic`); those that
are out when it ends drive on until they are culled.

**Viewer.** `ViewerOptions::extra_actor_models` (one bundle per instance; skinned or rigid) are merged into the actor
upload at load; each frame the host sets every instance's joint palette (`set_extra_actor_poses`, empty = hidden) and
the viewer skins them in parallel into the actor stream. Pools are therefore fixed at load.

**Animation.** `ClipBank`: the pedestrian bank's clips carry 6 of the hierarchy's 10 parts (no fingers / face / twist),
decoded with the new opt-in `anim::PartCoverage::prefix`; clips are deltas added to the bind Pose record
(`PEDESTRIAN_RIG_TPOSE`, OnBoard `RIG_TPOSE`) as AddBindPose 82B98118; select_frames 82D20788 + VBR keys; the trajectory is
detached and moves the actor by the FetchSys trajectory delta 82D178D8 (the clip loop transform on wrap). Bundles bind by
joint name; unbound joints ride their nearest bound ancestor; the bank-to-bundle alignment is fitted on Hips (pedestrians
39/39 joints, 0.013; AI skaters 24/103 on bank bones, 0.020, hands / face / twist rigid).

**Population (RECOVERED rules, Runtime R1..R7).** Census centre = the player ahead along the velocity; rings from
livingworld_census_ranges blended by speed; one type per frame in rotation, 2 tries / 1 spawn; initial fill 6000 / 600 at
8..80 m; cap = int(region count x slider scale) (Free Skate slider / 10, < 0.09 -> 0); weighted category then uniform
entity; 8 m pedestrian neighbour test; caps 40 / 24; vehicles on RAIN at the road speed limit with v^2 <= 2a(d - m) braking
and random exits, culled off the network or beyond 110 m; ambient AI skaters <= 3, one spawn a second on the 60..90 m line
ring, unspawned beyond 120 m. The constructor scale 1.0 (0x8231A844) applies outside Free Skate; the viewer always uses the
Free Play sliders, which now start at TU3's defaults (1.0 = 10 bars, sub_824FAB90: campus 15 pedestrians, univ 10
vehicles; before 2026-10-31 they started at a HOST 5, half the population).

**Reactions and motion (RECOVERED rules, R5..R7; added 2026-10-30).**
- Pedestrians and the skater (R5 "Skater avoidance and knockdown"): only a skater within 10 m at 1 m/s or more; the closest
  point on its velocity ray inside the prediction time and the outer radius makes the pedestrian step aside, or jump
  aside when the skater is fast and the miss is inside the inner radius; the escape direction against the pedestrian's
  facing picks the Forward / Back / Left clip list from `livingworld_entity_animation` (one at random), Right plays a
  Left clip mirrored (ACS Mirror 828CDAF8 with the bank's pairing; the pedestrian trajectory's sideways axis is X, so
  trajectory mode 1). Contact knocks the pedestrian down in the direction pushed: NPC_HRH_STND_<F|B|L1> -> the
  NPC_HRH_GRND_<d> cycle for the recovery time -> NPC_HRH_GETUP_<d> (archetype clips first, e.g. FEM get-ups), then it
  stands and walks on.
- Vehicles: `UpdateAcceleration` 82C3FA08 / `UpdateSpeed` 82C3FF38: acceleration ramps 0.2 per frame to a per-car default
  drawn from 2..5 m/s²; the nearest obstacle at gap d with margin m = 0.5 x length: clear beyond speed + m, brake
  -speed² / (2 (d - m) + 0.001) inside it, stop inside m; capped at the road limit. Obstacles: the vehicle ahead in the
  lane (gap minus half lengths, 82C41120) and the skater inside the vision quad ahead (82C40B70: length speed + the
  minimum entity distance). Vehicle length = wheelbase + 1.8 m (from the bundle's wheel joints). Roads are one-way: every
  University road has one lane and runs origin pin -> destination pin, paired with an opposite road (checked over all 26:
  each one's nearest road is antiparallel); a vehicle follows its road from pin a to pin b and continues onto a road
  whose origin pin is there (a dead end culls it), on the lane centre `Road::EvaluateWidthDistance` 82E139C8 gives
  (one lane: the centre line).
- AI skaters: the line's trick events (event 1) fire tricks; flips are redrawn at random (ambient RandomSwap,
  8245FE58) among the bank's pops (KICKFLIP_IN, HEELFLIP_IN, POPSHUVIT, FSPOPSHUVIT_D, VARIAL*, INWARDHEELFLIP, HARDFLIP,
  360POPSHUVIT, FS360POPSHUVIT, 360FLIP_D, 360INWARDHEELFLIP; N_ variants for nollies), ollies keep OLLIE / NOLLIE;
  LOW or HIGH by the line's air time after the event (> 0.6 s); the pop plays `<T>_G` then `<T>_A`, held to the landing.
  Grab events in the air play the grab cycle (GR_GRAB_N_BS / FS, MUTE, NOSE, TAIL, STALE, SEATBELT; since 2026-12-29 only
  without the graphs: with them every recorded trick is held by its own buttons, CAREER_STORY.md section 55). On the ground the
  push rule of `PathController::Update` 8246FA30: push when the speed is below 0.97 x the recorded speed 30 frames
  ahead and the heading error is under 40° (R_PUSH{L,H}SP_LSTR_N_0_INTO -> CYC2 strokes -> R_PUSH_{L,H}_N_OUT_BACK),
  else ride (R_IDLE_RIDE_N_0_CYC); 0.15 s crossfades between clips. The body rides the board frame on the ground and the
  recorded skater frame in the air (level, along the travel), so the clip flips the board without turning the body.
  `pack_aipaths.py` now writes S3AIPTH2: each node also carries the scorable's trick class and a variant byte (nollie,
  grab kind).
- AI skaters at the end of a line (2026-10-31): `PathController::AdvanceAndBranch` 8246D3C0 calls `FindNewPath`
  8246C7F8 at the last node, which queries the paths that START within the `ai_skater` radius (field ...0DA11691 =
  4.0 m; none: the nearest start, however far) and joins the best (`PickBestPath`; its cost: CAREER_STORY.md section 55) there; ambient skaters are only removed beyond
  120 m, over quota or when prevented (R7). The port joins the nearest node of a free line heading the same way with at
  least 2 s left that does not end where the current line ends (HOST, standing in for PickBestPath; the 1411 University
  lines are 508 recordings with duplicates), easing the pose from the old line over 0.5 s (HOST: TU3 steers the
  physical skater onto it). From the data: 1376 of 1411 line ends have such a line, median gap 0.58 m (90th percentile
  2.0 m), median heading change 4°. Without one the skater holds the last node riding and searches again every update
  (TU3's skater rolls on). Before this the skater vanished at the end of its line.
- AI skater fade-in (2026-10-31): the `Sk8::Actor` constructor 82590DC0 sets the opacity timer +0x74C to 0 (and the
  fade-out timer +0x750 to FLT_MAX: 0x8206D108; the IDA name `__real_4e6e6b28` = 1e9 is a stale symbol); `Actor::UpdateSkaterOpacity` 82594488 (from UpdatePhase1) passes clamp(+0x74C) and adds
  dT each frame, so a spawned A.I. skater (a new Actor, SkaterManager::SpawnAi) fades in over one second;
  `PathController::UpdateWipingOut` 8246EA90 zeroes +0x750 for the wipeout fade-out (not ported, the port has no AI
  bails). The port fades the body in over 1 s from spawn; the board stays opaque (HOST: one board bundle, so one look,
  for every AI slot).

**Pops and jumps traced (2026-10-31, after the user: "people pop in and out ... skaters disappear").** Capture diagnostics
`SKATE3_LW_DIAG` `drive=1` (the population follows a stand-in skating a line, `follow=drive` puts the camera behind it) and
`events=1` (every actor that appears above 25% opacity or vanishes from above it, with camera distance, angle off the view
axis and reason). Results: (1) vehicles jumped 100-127 m at road-to-road joins: `Roads::exits` also offered the roads
pinned at the far end of the next road (its intersection branch matched road ids too); fixed, every University road's
end-pin neighbour starts exactly at its end (0 m, all 26 checked). (2) Vehicles also skipped the 12.7-17.4 m intersection
crossings: the 4 University intersections each have one passage whose curve starts exactly at the in road's end and ends at
the out road's start (0 m); `words[0]` indexes the in pins and `words[2]` the out pins (RECOVERED from the data, the pins
and the geometry agree for all 4); `pack_population.py` now writes them (S3RAIN2 `passage` lines) and vehicles drive them.
Passage fields (RECOVERED by the pathing research: `PassageApproved` 82E11E90, `UpdateTargetRAINInfo` 82C3E048): +0x50 is
`m_fMaxPassageSpeed` (`value`, 2.54..3.45 m/s in University, used as the passage's speed limit), +0x54 origin pin, +0x58 origin
lane, +0x5C destination pin, +0x60 destination lane; the next road comes from the out pin; a passage is chosen uniformly among
those of the lane (one each in University). Unlit intersections (all 4 in University) force the approval speed to 0.1 m/s: a
stop sign. The port slows the car on a constant-deceleration profile to 0.1 m/s at the line, then rolls into the passage (HOST
profile). `rain_data.py` still names `value` a width and +0x60 padding (its docstring is stale). (3) AI skaters only leave by the 120 m unspawn; TU3 has no draw-distance cull for
skaters either (`SceneRenderView::UpdateEntityLOD` 827E1D60 only switches LOD 0/1/2), and its unspawn and spawn ring measure
from the camera, which the port now does (the last posed camera). Line node positions ride 0.67..1.36 m above our collision
ground (median 0.95: the node is not the deck contact), never under it or without ground. (4) A drive at 8 m/s and a 130 s
stationary run show pedestrian appearances only off-screen (behind or beside the camera, 134..160 deg off axis when
stationary) apart from the load; the HOST wander (no wall checks, a 1.5 m step-up search, instant 180 deg turns) walks
pedestrians through walls and onto objects, which reads as popping in play.

**Pedestrian navmesh (RECOVERED 2026-10-31; full evidence in the session notes `lw-pathing-research.md`, `lw-pathing-ped-rules.md`,
`lw-pathing-passages.md`).**
- Data: University Sim arena record **0x00EB0027** = NavPower navmesh tiles, one per 100 m cell (228 records, 105 tiles, 123
  empty stubs); `Simulation::RegArena` 8285AC70 case 0x26 adds each tile (`sub_8292E0C0`), `sub_8293B620` loads it (header
  version 2, payload checksum = sum of dwords, chunk 0x00010000 = navmesh format 23). Polygons 52 + 24n bytes (centroid, flags
  with the vertex count, class word, then `{link, x, y, z, edge flags, 0}` per vertex; link = the neighbour polygon's offset).
  18,147 convex polygons, 69,481 edges, 360,941 m², world space as stored. All 45,922 stored links resolve and are reciprocal;
  the tiles are not stitched in the file (NavPower links them at runtime, `sub_82932258`, not decoded), so the extractor derives
  1,325 cross-tile links / 1,419 portals from border edges within 0.5 m (DERIVED). Polygon class = max(bits 8-11, bits 12-15) of
  the class word = the A* cost per metre (`sub_829327C8`: class x distance): 1 walkable (304,212 m²), 10 road bed (the RAIN
  centre line lies on it), 15 steep. The campus census area is 80% covered (the rest is buildings), the observatory 72%.
- Rules: the RAIN road / sidewalk / crosswalk targeting is dead for census pedestrians (`HasRoadWanderTarget` compiles to 0,
  `CheckForRoadTarget` is an empty stub, nothing selects targeting mode 2). Every wanderer runs `NoRoadWander` 826A2FB8:
  `IncrementTarget` 82E30F58 picks (`sub_82E311A8`, verified) a point 40 m ahead in a 90° fan of 5 steps (0, -22.5, +22.5,
  -45, +45, -67.5°), else 10 m in a 270° fan of 9 steps, else a 3 m step ahead; a candidate needs a mesh snap within 0.65 m,
  a clear mesh raycast from the pedestrian, end class <= 1; the NavRig A*s there; the walk is requested at 2.0 m/s and stays
  root-motion driven; re-target at 2.0 m from the target or on a path failure (codes 1-3: skip the 40 m search next time,
  code 4: U-turn away from the last target). No random numbers. The spawn probe (`sub_82C46460`) is the same 0.65 m mesh snap.
- Port: `tools/livingworld/navmesh_data.py` (decoder, promoted from the research script; `--setup-source` / `--game-root`),
  `pack_population.py` writes `<District>.s3navmesh` (S3NAVM01 binary: polygons + class, vertices, links with portal
  segments); `tools/deck_viewer/living_world_nav.hpp` `NavMesh`: point location (HOST grid), the mesh raycast (Cyrus-Beck
  through the polygons, crossing only linked edges), A* (portal-midpoint nodes, class x distance), funnel corners with portals
  narrowed 0.3 m (HOST). `living_world_system.hpp`: spawns snap to the mesh; walkers follow `IncrementTarget` exactly, steer
  toward the next corner at 150°/s (HOST), stay on the mesh (a step must be connected on the mesh; an overshoot of up to 0.65 m
  is put back 5 cm inside the polygon, HOST), stand 2-6 s on 25% of arrivals (HOST: TU3's wander idles are not traced) and
  stand 1 s after a failed pick; two failures in a row turn them round (HOST stand-in for code 4). Districts without a
  `.s3navmesh` keep the old HOST wander.
- Verified (hidden, University spawn, `SKATE3_LW_DIAG=events=1`, tracks plotted over the mesh): 15 pedestrians over 4800
  ticks made 52 paths with 0 failures and 0 steps off the mesh; every track stays on class-1 mesh, rounds the obstacles and
  crosses tile borders (before the fixes: a raycast that took the wrong portal at polygon corners and clamping onto corners
  gave 600..3700 stuck steps). Near the south-west roundabout (spawn -160, 60, -130) 0 steps off the mesh after one more fix:
  the polygon winding / Newell sums are taken relative to the first vertex (in absolute float32 sums 44 of the 18,147 polygons,
  tiny ones far from the origin, came out inside-out). Not played by a person; frame rate not measured cleanly (other sessions
  were building at the time).

**Pedestrians giving way to each other (2026-10-31).** `Pedestrian::EvaluateNavModifiers` 82E37518 asks the pedestrian nav
modifier (`GeneralNavModifier` 82E2D3F8 `RecommendTarget` -> `ResolveSituation` 82E2D4E0) about the pedestrians within 4 m
(`GetPedestriansWithinRange(pos, 4.0)`; vehicles 4 m, dynamic objects 8 m go to their own modifiers). Within 5 m
`ResolveRulesOfTheRoad` 82E2D7B8 decides: nothing for a target slower than 0.5 m/s (speed² <= 0.25) or behind; predicted
segments (position + velocity x mPredictTime, `LineSegmentTestXZ`) that cross make one walker `Burdened_Stop` (speed 0) unless
nearly head-on (within 3°, 0.0524 rad) which is `Burdened_Oncoming`; segments that miss by under 1 m are oncoming too.
`HandleBurdened_Oncoming` 82E2DFB8 re-targets 3 m along the heading turned 51 (0x424C0000; INFERRED degrees);
`HandleBurdened_Avoid` 82E2DDB8 (the closest point on the other's velocity ray within 3 m, beyond 5 m) plays the step / jump
aside clips by sector (Forward under 30° or over 330°, Left to 150°, Back to 210°, Right; jump within 1 m). The vector
decompile loses some operands, so these are INFERRED: which of two crossing walkers yields (port: the one with the other on its
right), the turn side (port: right first, left when the right is off the mesh) and mPredictTime (port: 2 s, HOST). HOST in the
port: a 0.5 m stand (re-checked after), a 1.5 s cool-down after a turn-aside, a 1.4 m/s walk speed estimate, a walker
standing while it is within 1.2 m behind another going the same way (TU3 forms master / slave following chains,
`Pedestrian::ClearPathingMasterSlaveChain`, not ported), a turn-aside round someone standing 2.5 m ahead within 0.7 m of the
line (TU3 leaves that to the collision capsules), and touching pedestrians (under 0.5 m) pushed apart on the mesh. Diagnostic
`no_give_way=1` turns it off for comparison. Hidden, University spawn, `events=1`: pedestrian pairs closer than 0.35 m went from
6,981 pair-updates (off) to 0 (on); pushes apart 478 in 7,800 updates (5,006 before the standing-obstacle rule), 622 give-way
stands, 18 turn-asides, 0 path failures; the two pedestrians seen walking through each other in the playtest capture now pass
2 m apart.

**The skater hitting pedestrians (2026-10-31; TU3 symbol IDB copy).** In TU3 a pedestrian has two physics assemblies
(`cLWPedestrianCollision::InitCollisionBodies` 82E268C8): a world body (group 9, `GR_PHANTOM_COLLIDE`, one capsule from
`mpWorldCollisionParams`, built at 82E26550) and a skater collision body (group 11, `GR_LW_PED_WORLD`, three parts built at
82E26640). The capsules come from `livingworld_models` `tLWCollisionCapsuleParams {radius, length, mass}`, read by
`LWPedestrianModel::Create` 82E26430: `mpMainBodyCollisonParams` ...64F84774 (0.2, 1.15, 10), `mpArmCollisionParams`
...45CB5EAF (0.08, 0.4, 20 for each arm), `mpWorldCollisionParams` ...3F3EAAF3 (0.3125, 1.075, 10; the marquee overrides it).
Only the `pedestrians` parent defines them, and each capsule's half-length is length / 2 (`CreateCollisionCapsule` 82E0AF30).
The masses go to `Create` through `FillSkaterCollisionMasses` 82E26CB8 (main, arm, arm). `LWCollideableObject::AddModelsToWorld`
82E0D420 adds the skater body when `DoSkaterCollisions` 82E22CE8 allows it (an attribute bool).
- Placement: each frame `cLivingWorldCollision::UpdateCollisionBodyPartsFromTransform` 82E0DE60 sets every part's velocity to
  reach its target transform this frame (linear delta / dT clamped to 60, angular from the rotation vector), cancels its
  gravity (IgnoreGravity) and activates it, so the parts are dynamic and follow the animation.
- Targets: `Pedestrian::FillSkaterCollisionPartTargetTransforms` 82E35838 puts the main body on one skeleton matrix (pose
  +0x4D30), aimed by `Matrix44AffineFromLookAtUpEyePos` with the eye at that matrix's translation. Each arm sits at the
  midpoint (x 0.5) of a matrix and the next one's translation (+0x4BB0 / +0x4BF0 and +0x4C70 / +0x4CB0), and its capsule
  volume is turned in the definition. INFERRED: the port reads these as Hips aimed at Neck, and RightArm -> RightForeArm /
  LeftArm -> LeftForeArm, because the sim skeleton's joint order is not decoded.
- The native table (`native_collision_groups_allow`) pairs group 11 with board groups 4 / 7, skater groups 5 / 6 / 7,
  itself and 20, so the board and the skater's skeleton really hit these capsules in the solve.
- The skater side is TU3's ordinary skeleton contact feedback: a group 11 contact records its force like any other
  (|relative velocity · normal|, halved only under `SmallObjectMassThreshold` 5.5 kg). It feeds the wipeout requests:
  `Wipeout_GroundSkeletonMaxContact` 8.5 (arms 30), `Wipeout_AirSkeletonMaxContact` 3.5, displacement over
  `Wipeout_GroundSkeletonMaxDisp` 0.4 m. Below those, the graph's `IsBumped` plays `Motion...RidingIdle.Bumped` (B_BUMP).
- Pedestrian side: `Pedestrian::OnEntityCollision` 82E38FB8 -> PedestrianColliding.
- Port (DeckLab external capsules, `set_external_capsules`):
  - each frame the capsules of the pedestrians within 5 m of the skater (HOST range) are dynamic bodies of their own mass
    in the board / skater pair solve, after the world's id;
  - the skeleton feedback reports their contacts with group 11 and their velocity and mass;
  - a pedestrian whose capsules the board or skater touched while the skater moved at 1 m/s or more is knocked down. This
    replaces the planar 0.6 m contact test, which still applies without a skater assembly.
  - HOST: the parts are placed once per frame and moved on at the pedestrian's root velocity between ticks, not integrated
    with the solve's push; the contact material is the world's; pairs are culled by boxes; every contact is TU3's Full
    knockdown (`DetermineOverallCollisionType` 82E38400 not ported).
  - HOST: a walker steers round a skater stopped (under 1 m/s) in its way, using the same rule as for a standing
    pedestrian, because the capsules now shove a skater that a pedestrian walks into. TU3's SkaterAvoidance only acts on a
    moving skater, and its NavRig obstacle steering is not ported. Diagnostic `ped_toward=6`: five walkers sent straight at
    the stopped skater passed 1.8 m, 1.8 m, 1.9 m, 1.8 m and 1.5 m away. The last brushed the skater at walking pace, with
    no bail or knockdown.
  - The capsules stay on a falling or lying pedestrian. TU3 does the same unless a state turns `DoSkaterCollisions` off,
    which is not traced. A test that dropped them on the fall let the board's nose touch first and the legs pass through.
- Hidden test: University spawn, `push_straight` script (four pushes) recorded live, `ped_ahead=4;no_avoid=1;events=1`:
  - 4.7 m/s: the board touched the pedestrian, she fell, and the skater was slowed to 2.9 m/s and pushed 0.3 m sideways;
  - 8.1 m/s: the skater's body hit her, she fell, the skater played `RidingIdle.Bumped` and dropped to 3.5 m/s (under the
    8.5 m/s limit, so no bail);
  - a slow roll into the same pedestrian lying on the ground tipped the board (wipeout reason 16, WipeoutGround).
- The `collision` lines (S3CENSUS3) carry the two capsules from `extract_living_world.py` / `pack_population.py`.

**Audit fixes (2026-10-31).** Checked against R3 / R7 above: the pedestrian rings were blended by clamp(km/h / 80) and are
now blended by clamp((km/h - 45) / (80 - 45)) between the two circles' own speeds (826B7D60); vehicles used the pedestrian
centre (shifted up to 20 m ahead) and now use their own (shift 0: the skater); the ambient AI unspawn is now the 3D
distance (8245D520) and a line whose node 0 is within 5 m of the player is not a spawn candidate (CalculateAmbientPathScore
8245C018; on the 60..90 m ring it cannot happen, kept for parity).

**HOST (not recovered yet).** Pedestrian behaviour (2026-10-31: they now walk the navmesh with TU3's NoRoadWander targets,
see "Pedestrian navmesh"; still HOST there: the steering, the idles, the U-turn rule; without a navmesh: wander
walk `<A>_WNDR_WLK_N_0_CYC`, idle `<A>_WNDR_STND_IDLE1_0_CYC`, random turns, turn back at drops), the ground probe
(debug_raycast instead of batched line tests), one slot per recipe (no duplicates of one entity at a time); ~~the avoid
attribute values~~ (RECOVERED 2026-11-17, see "Skater avoidance values"), the contact test without a skater assembly (planar, 0.6 m; with one, the capsule contacts
above), the time on the ground (2 s; TU3
WipeoutAttemptRecoveryTime), no light hits / observers / mood reactions; the lane offset sign for multi-lane roads (none in
University), the vehicle ahead is only looked for on the same road, the vision quad width (1.3 m half width) and minimum
entity distance (2 m), every driver avoids the skater (TU3
rolls AvoidSkaters per driver), no traffic lights, no horn, no 3-ray ground fit; AI skaters play their line back in time
(TU3: intents into full physics actors) with clips chosen from the line's events instead of the skater action graph (no
grinds / manuals / reverts / bails), uniform flip choice (the ai_skater_profiles weights are not read), random line choice
on the ring and the line joined at a line's end (TU3's PickBestPath: CAREER_STORY.md section 55, not used for ambient skaters); the skater is not knocked back by
vehicles or AI skaters (pedestrians: see "The skater hitting pedestrians"); the colour draw and the opacity use the host random stream and camera, the opacity is measured to
the root raised 1 m (TU3 GetBoundsCenter), and a fading instance is dithered in the opaque pass (TU3 switches it to a
transparent technique; at opacity 0 the port hides it, so it casts no shadow, while a partly faded one casts a full
shadow). Only the colourise mask of the pedestrian and vehicle programs is ported (see "Colours and fade"); their lighting
is still the dynamic-lit stand-in.

**Colours and fade (RECOVERED 2026-10-31, TU3 symbol IDB copy + the translated retail shaders).**
- Shader: `livingworld_stamp_defaultPS` (pedestrian_high_stamp) and `vehicle_defaultPS` (vehicle_chassis) take the
  diffuse squared (r = R², g = G², b = B²); a texel with G² < 0.001225 (literal c255.w / c254.w) is mask and its colour
  becomes R² · `i_colorize_red` + B² · `i_colorize_blue`, other texels keep the squared diffuse (stamp ucode 10-21,
  vehicle 33-39); the output is the square root, alpha `i_params.x`. The red and blue regions of the textures are
  therefore intensity masks: the swirl of a shirt stays and takes the chosen colour (the RPCS3 photographer screenshot,
  2026-10-31: black shirt with the swirl, charcoal jeans, untouched orange shoes and camera gear).
- Colours: `livingworld_models` arrays `Num_Colors1` 827B32C0 (field ...DF76D7D773857EDB, red mask) and `Num_Colors2`
  827B3330 (...12026E2EED18CC8D, blue mask), Vector4 rgb + 1, first definition up the parent chain (default model:
  (1, 0, 0) and (0, 0, 1), the identity). In a cutscene always the first of each list (82784DD0). `Pedestrian::InitModels` 82E34EB8 / `Vehicle::InitModels` 82C3CB30 draw
  `RandomImpl() % count` for each (colour index bytes), the replay data carries the two indices and
  `CreatePresPedestrian` 827BB978 / `CreatePresVehicle` 827BC080 read the entries with `GetData(key, index)` into the
  presentation entity unchanged (+1168 red, +1184 blue; the bind to the shader constants is not traced). University:
  pedestrians 1..16 colours per list, vehicles 1 red (tail-light region) and 2..10 paint colours.
- Fade: `cLivingWorldPresEntity::Update` 827C1188 per presentation frame. Spawn fade (+576): 1.0 from the constructor
  827C0FD0, set to 0 at creation only for pedestrians whose `Model_Type` (8254ED98, eLivingWorldModelCategory
  ...B637850C) is not 0, then +1/30 an update (INFERRED one second at 30 Hz); census pedestrians (category 0) and
  vehicles start opaque. Distance fade: `tLWOpacityDistance` {FullyOpaqueDistance, FullyTransparentDistance, Speed},
  low-speed record ...73B6874C7B46C7C6 and high-speed ...9FCFDBEA56BA4733; when the low record's speed is not below the
  high one's the low record is used as is, else `EvaluateOpacityDistance` 827C1870 lerps them by the speed (km/h, from a
  vector the code selects per view; every University model has speed 0 in both, so the low record applies). The distance
  is from the camera position to `GetBoundsCenter()`; opacity 1 inside the opaque distance, linear to 0 at the
  transparent one (1 when the transparent distance is not beyond the opaque one); final = min(distance fade, spawn fade)
  into `mSpawnTransparency` (i_params), with a transparent-technique flag below 1. Values: pedestrians 45 / 55 m, vehicles
  65 / 75 m (census spawns at 50..60 and 80..100 m, culls at 70 and 110 m, so vehicles appear and vanish fully faded and
  pedestrians mostly). The two near records ...AB48F75F / ...7FD28112 (0.8 / 0.7 m) are read and not used in TU3.
- Data path: `extract_living_world.py` writes each entity's `colours_red`, `colours_blue`, `opacity_low`,
  `opacity_high`, `model_category`; `pack_population.py` writes them as S3CENSUS2 `model` lines (the loader reads S3CENSUS1
  too, without them; an exe before 2026-10-31 rejects S3CENSUS2). The viewer gives each living-world bundle a look slot
  (material flags bits 16..23, colourise bit 9 on `*:pedestrian_high_stamp` / `vehicle_chassis`), the colours and opacity
  per slot go to map.frag in the frame uniform (`FrameParams::actor_looks`, 154 slots; a contest's crowd takes 24 of them).

**Verified (hidden, University).** Retail pedestrians walk their archetype cycles with root motion; vehicles drive the
Daly Estates road in lane with turning wheels; AI skaters ride recorded lines on a retail board; at the default spawn 7
pedestrians + 1 AI skater (no roads within 100 m, so no traffic), near Daly Estates 7 pedestrians + 5 vehicles.

Cost: 48 instances (155k vertices) in the pools. At the University spawn, hidden, vsync off, RTX 4070 Ti SUPER, it is
about 386 fps with the living world against about 574 without, roughly 0.9 ms a frame.

Before 2026-10-30 it was about 159 fps (6.3 ms). Three things fixed that:
- The host now poses the population only after a physics tick, not every presented frame.
- The viewer keeps each extra actor's slice of the vertex stream between frames. It re-skins an instance only when its
  poses changed, and a hidden instance stays collapsed without being rewritten.
- The retail shadow caster bounds cover the player only. They had walked the whole stream, including the hidden
  instances at y = -1e4, which also stretched the cascade fit so dynamic shadows vanished with the living world on.

The full stream is still uploaded every frame.

**Verified 2026-10-30 (hidden, University; capture diagnostics `SKATE3_LW_DIAG`, see the deck viewer README).** AI skaters
push (front foot on, back foot stroking), ollie and flip with the board turning under the feet and the body level (a nollie
inward heelflip mid-flip; pops logged: OLLIE_LOW / OLLIE_HIGH, N_FS360POPSHUVIT_LOW, N_HEELFLIP_IN_HIGH, N_INWARDHEELFLIP_HIGH).
Pedestrians against a stand-in skater at 6 m/s: placed 12 m ahead they step aside 1..2 m and the skater passes (5 dodges, 0
contacts in one run); placed on the skater's right the mirrored left step moves them right, on the left the left step moves
them left; at 10 m/s with a 0.5 m miss they jump (inside the 10 m gate); placed 2 m ahead they are hit, dive forward (hit
from behind), lie on the ground and get up. A car on the one-way lane stops about half a length behind the parked player
(1..2 stops counted per run). Shots: the session notes folder `living-world-screens/`. The 37 deck viewer scripts with
`--living-world` off: 37 compared, 0 differing.

The graph skater ignores `--test-push` and a plain `--script-input` runs before the population starts, so most pedestrian
captures use the stand-in skater (the same reaction code, fed a moving point). With the real player: `--record DIR` plays the
script one tick per frame with the population live; three pushes from the University spawn (to 8.5 m/s) past a pedestrian
placed 10 m ahead gave 4 dodges, and one placed 2.5 m ahead at 8.5 m/s was knocked over (session notes
`living-world-screens/live_player_*.png`). Not yet played by a person.

Flags: `--living-world`, `--lw-peds N` (pedestrian cap, 40), `--lw-ai N` (ambient AI skaters, 3), capture framing
`--lw-camera-ai` / `--lw-camera-car` (the `--lw-test-*` actors only; the population uses `SKATE3_LW_DIAG` follow=...), test
placements `--lw-test-walk N`, `--lw-test-peds a,b`, `--lw-test-cars a,b`, `--lw-test-ai a,b`, `--actor-test N`,
`--lw-list-clips` (both banks' clip names), and `--print-fps` (half-second fps + actor skin time).

## Bug pass 2026-11-12 (stuck pedestrians, snapping animation, zombie pathing, collisions)
(Continued in "Second pass 2026-11-12b" at the end of this file: pedestrian height, the AI skaters' graph pose, zombie arms / filter / attack.)

User report: "all of living world is extremely buggy: peds get stuck, collision sometimes doesnt work, the zombie cheat is
really buggy with its pathing, the animation of the peds / skaters is really broken, they snap animations". Branch
`living-world` (worktree `..\skate3-living-world`, test build `.TESTING BUILDS\builds\living-world`, launcher
`.TESTING BUILDS\living-world.bat`); it contains the `cheat-codes` branch (the zombie cheat lives there). Method: every
complaint was first measured in hidden runs (`SKATE3_LW_DIAG` `events=1` tracks, the new `snaps=1` detector), then the TU3
code and data were read (headless IDA on private IDB copies `sk83_tu3-lw*.i64`, dumps under
`research/private/tu3/symbols/lw-fix/`; the pedestrian graph XML and `livingworld_entity_animation` from the retail
archives), then fixed and measured again. Research reports (session notes folder): `lw-fix-ped-locomotion.md`,
`lw-fix-nav-zombie.md`, `lw-fix-collision.md`. Where a report and this section differ, this section is the checked one
(the nav report's summary swapped Stop and Oncoming: see "Give way").

### What was wrong (measured before any change; University spawn, the player standing, 7200 ticks)

| Symptom | Measurement | Cause |
|---|---|---|
| Pedestrians stuck | 43% of all walking time was walking in place; 6 pedestrians stood 20..90 s | The navmesh tiles (one per 100 m cell) end 0.2..0.35 m apart. A walker stepping into the gap was "off the mesh" and was put back on the polygon it came from every update; others then stood behind it for ever (the HOST follow-gap rule). Also a step between two linked polygons could fail the mesh raycast and be undone for ever (176 times). |
| Pedestrian feet popping | a 10 m/s toe jump on every walk-cycle wrap (1127 in 107,835 poses) | `NPC_WNDR_WLK_N_0_CYC` stores 34 frames of a 34-frame cycle (its last frame is one step before its first: left toe 10.8 cm short, exactly the frame 0 -> 1 step; branch windows run to 1.134 s = 34 / 30) and was wrapped at 33 / 30 s. |
| Pedestrian walk <-> stand snapping | (from the code: the port had no transition clips) | One walk clip and one idle clip per archetype, switched by a 0.25 s blend from a frozen pose, turning by sliding the root at 150 deg/s. TU3 plays start / stop / turn clips from a motion graph. |
| AI skaters snapping at every trick | the body turned 43 deg in one tick at an ollie's take-off and 21 deg at its landing (137 such snaps in 20,923 poses; up to 180 deg) | The body was rooted in the recorded board frame on the ground and switched to the recorded skater frame at the first airborne node, where the board is already pitched for the pop. |
| AI skaters snapping at every push | the hips moved 21 cm in one tick at each stroke | The push clips were chained INTO -> CYC2 -> CYC2; the bank's chain is INTO -> CYC1 -> CYC2 -> CYC1. |
| Three AI skaters doing the same thing a second apart | the three slots rode one recording, 61 ticks apart | The Sim streams store a path once per cell it enters (University: 1411 copies of 508 recordings); the port treated each copy as a path. |
| Zombies sliding / speeding | (from the code) | The `ZOMBIE_WNDR_CHN` arm overlay was played as the whole-body clip and the root carried at 3 or 8 m/s; the walk clip was played 5.7 times too fast beyond 15 m; the path was thrown away every 0.5 s. |
| Collision "sometimes" missing | no body at all for vehicles and AI skaters; pedestrian capsules placed round the board, hits gated by the board's speed | See "Collisions". |

### Navmesh tile borders (DERIVED fix; `living_world_nav.hpp`)
The loader closes every cross-tile gap with a bridge quad between the two facing edge parts (a cross-tile link's portal,
which the extractor puts on the gap's midline, projected onto both polygons' edges), links it to both polygons and to
the bridges beside it (University: 1419 bridges, the 1419 derived portals). `NavMesh::connected` (the per-step test) accepts
the same polygon, a linked polygon, or a clear mesh raycast. TU3 has no such gap at run time: NavPower stitches the tiles'
border edges when it adds a tile (`sub_82932258`, not decoded). ctest `living_world_navmesh` builds a two-tile mesh and
walks across it.

### Pedestrian locomotion (RECOVERED; `living_world_locomotion.hpp`, wired in `living_world_system.hpp`)
The port now runs TU3's two layers:
- **IntentGen** (`UpdateBaseLocomotion` 82E29D98, `DetermineOverrideTurningIntents` 82E2A500, `SetCharacterRotateToTarget`
  82E2ABF8): the navigation's desired speed (+0.25 when above 1.0) picks the last row of the animation set's
  `tLocomotionSpeedIntentMapping` (field `9C9A4F2CB1CC45DE`: default rows 0 Idle, 1 Shuffle, 2 Walk, 4 Walk + Brisk, 6
  ChaseRun + Slow, 8 ChaseRun, 10 ChaseRun + Fast; zombie / bum / female have 5 rows); a bearing to the target direction of
  25 / 70 / 115 / 160 degrees or more adds a turn intent when the previous row's intent is in the new row's AllowableTurn
  list; it only runs while no turn and no transition is in progress (`LocomotionTurnComplete` / `LocomotionTransition`
  826AE138 / 826AE158 / 826AE1A0). Rotate-to-target (`Pedestrian::UpdateTargetTransform` 82E36D70 ->
  `LivingWorldOrientationOps::RotateToTarget` 82E16EF8): at most `kDefaultMaxRotation` 4.25 degrees a call (820640F0), nothing
  for a step of `kMinRotateToTargetAngle` 1.0 degree or less (82063AC8), after the root motion, off during a turn clip.
- **The motion graph's locomotion states** (`miscload.big` `data/state/livingworldentities/pedestrian/
  MotionGraph_Pedestrian.xml`, `motiongraph/*.xml`, `motiongraph/template/*.xml`: readable XML): Walk is the default state;
  Idle, Shuffle and ChaseRun are entered on their intents; entering a state plays its Into clip (`Stand2Walk` 0.25 s blend,
  left 0.03 s before its end; `Walk2Stand` / `Shuffle2Stand` / `ChaseRun2Stand` 0.15 s, left at 0.1 s; `Stand2Shuffle` /
  `Stand2ChaseRun` 0.25 s; with a turn intent the turn variant `WalkTurnR*` / `StandTurnR*` / `ShuffleTurnR*` /
  `Stand2ChaseRunR*`, 0.15 s); a turn inside a state plays its turn clip (0.15 s) and returns to the cycle 0.1 s before it
  ends; both wait for a branch window of the clip playing (`tAnimAttributes`: the walk's 0.0-0.051, 0.4166-0.584, 1.0-1.134 s);
  cycles blend in over 0.1 s; left turns are the right clips mirrored. Avoid packets (step / jump, 0.1 s) return through
  `Stand2Walk`; a Full collision staggers (`Collision*Standing`, 0.3 s) or knocks down (`Wipeout*Fall` 0.4 s ->
  `Wipeout*GroundCyc` -> `Wipeout*GetUp`).
- **Data, read at run time from the retail db.big** (`System::load_animation_sets`, no converted file):
  `livingworld_entity_animation` `default` (men), `female`, `bum`, `zombie`: the speed rows, 51..52 clip keys each with
  their branch windows, and the recovery time (field `A062915263CE2BEC` = 0.03 s; INFERRED to be WipeoutAttemptRecoveryTime
  from its key's low word, the attribute `UpdateKnockdownFallingCollisionState` 8269E058 reads; the port's HOST 2 s is gone).
  Clips the bank lacks are dropped (the 62 `GRAN_*` clips of `granny` are in no shipped bank). Without db.big a built-in copy
  of the default rows and core keys is used (`AnimSet::builtin`).
- INFERRED: `UpdateTargetTransform` runs once a 60 Hz tick (so 255 deg/s); the handedness of a turn clip is read from its own
  root rotation; the Into turn variants complete the turn at their start (`blendedtransition.xml` runs both behaviours on
  `PlayTransition`), so the rotate-to-target is on again during them.
- HOST (labelled in the code): which animation set an entity uses is still told from the recipe name (`archetype_of`); the
  cycle a transition leads into starts at its stored frame whose legs are nearest the pose it blends from (TU3:
  `frameOffsetTag RegisteredFrameOffset`, writer not traced); a stop / start clip is played mirrored when that side continues
  the legs better; the idle clip is re-drawn from `IdleBasicCyc` as it comes round (`cycleSwappingPercentage` not decoded);
  a branch-window wait gives up after 2 s; the feet reach a new ground height at 1.5 m/s.
- Animation core (`living_world.hpp`): an **open cycle** (last stored frame more than half a step from the first) plays over
  frames / fps, its last interval blending into the first frame while the trajectory goes on by its last step (HOST: TU3's
  handling of that interval is not traced; measured before: a pose step with no root motion on every wrap). A clip change
  **crossfades with the clip being left still playing** (pose and root motion blended), as an animation-tree blend does; a
  channel layer (`Pedestrian::play_channel`, TU3 `PlayChannelAnim` 82E3A418) blends each bone by the layer weight x the clip's
  channel weight.

### Navigation (RECOVERED rules; `System::wander_target`, `follow`, `give_way`)
- A new wander target only when the navigation is done (`sub_82E2CB08`: the rig arrived within 2.0 m or has no path), never
  on a timer. TU3 has **no stuck timer, progress check or stuck cull** for wanderers (its recovery is the physics contacts
  and the rig teleport, neither of which the port has), so the port keeps one labelled HOST safety net: a walker that has not
  got 0.5 m away in 6 s drops its path and picks again as after a path failure.
- The path follower (NavPower, class vtable 8232E428; fragments): it turns in place toward the path when its heading is over
  15 degrees off from a standstill or over 90 degrees off while moving, until under 5 degrees (rig parameters +124 / +120);
  the navigation reports `|steer| + 0.4` as the desired speed (0.4 while turning in place or done: the Idle row; a wander at
  2.0 gives 2.4 + 0.25: the Walk row). INFERRED: the steering direction turns toward the next path corner at the rig's turn
  rate (parameter +128 = min(720, max(90, 255 x max(1, speed))) deg/s). HOST: the 0.6 m corner radius.
- **Give way** (`GeneralNavModifier`: `RecommendTarget` 82E2D3F8, `ResolveSituation` 82E2D4E0, `ResolveRulesOfTheRoad`
  82E2D7B8, `HandleBurdened_Oncoming` 82E2DFB8; decompile and asm read 2026-11-12). The pedestrians within **5.04 m** (at most
  9, the first with a recommendation wins); the other must move faster than 0.5 m/s and lie ahead of my velocity; both paths
  are predicted **6.0 s** ahead (`mPredictTime`, 82063B8C). Paths that cross with both walkers within 1.5 m of the same
  distance from the crossing: the other coming toward me and nearly head-on (the signed angle from my velocity to its
  reversed velocity under 3 degrees) -> **Oncoming (3)**; that angle negative -> **Stop (2)**; positive -> nothing (the other
  one stops); the other not coming toward me -> Stop when I close in faster than it moves away. Paths that do not cross ->
  Oncoming when in a second the other is abreast of me (within 1 m along my facing). Stop recommends speed 0 for as long as
  the test holds (no timer). Oncoming sets the target to position + 3 x the velocity turned **-10 degrees** about +Y
  (0x822F9160 = -0.1745 rad): the walker bears right and keeps its path. Corrections to the 2026-10-31 text above: range 4 m,
  prediction 2 s and a 51 degree turn were wrong (51 was a stray IDA name on the constant). The 2026-11-12 nav report lists
  Stop and Oncoming the other way round; `RecommendTarget`'s asm (case 2 -> speed 0, case 3 -> `HandleBurdened_Oncoming`) and
  the return values of 82E2D7B8 settle it as written here. The master / slave following chain is dead code in TU3 (no writer
  of the ids in the image): the port's HOST "stand behind a walker" rule is removed. HOST kept: walking round someone
  standing in the way or a stopped skater, and pushing touching pedestrians apart (TU3: their collision capsules).

### Zombie mode (RECOVERED; `System::set_zombie`, `enter_zombie`, `zombie_target`)
`pedestrian_zombiefollow.xml`: `OverrideAnimData overrideEntityName="zombie"`, `DropHandProp`, `ZombieFollow`.
- The pedestrian's **animation set becomes `zombie`** (bum body clips: `BUM_WNDR_WLK`, `BUM_CHASE_RUN`, ... with 5 speed
  rows) and the **`ZombieChannel` clip `ZOMBIE_WNDR_CHN_N_0_CYC` is a channel layer** (17 of the bank's 50 bones) over the
  locomotion (`ZombieFollow::Update` 826A9250 calls `PlayChannelAnim("ZombieChannel", 0.2, 0.2, 1.0)` every update).
- Target: farther than 8 m from the skater it is the skater; nearer, a random point 1..8 m around the skater, re-drawn only
  when `Navigation::HasArrived` (82E2BC70: within the 2.0 m arrival radius). `SetDestination` every update; the Goto
  (`sub_82E957F8`) only re-plans when the destination moved 0.13 m or more and its mesh point 0.325 m or more; **a
  destination that does not snap to the mesh is ignored without a failure**: the zombie keeps its path to the last reachable
  point and stands at its end (a skater on a ledge or a park element is not walked at in a straight line).
- Speed: `SetSpeed` (`sub_82E2D260`) floors the request to an even number: 3.0 -> 2.0 within 15 m (the zombie set's Walk
  row), 8.0 beyond (its ChaseRun row): zombies run at the skater from afar and walk the last 15 m, by root motion.
- No attack, grab or distance keeping in the behaviour; a knocked-down zombie is removed after 0.5 s (unchanged).
- HOST: one path request per zombie every 0.25 s (TU3 queues each request to its NavPower worker); the goal snap radius
  0.325 m (rig parameter +64 = 0.25 x the NavPower world scale 1.3, INFERRED).
- `SKATE3_LW_DIAG=zombie=1` switches the mode on in a hidden run (the code cannot be typed there).

### AI skaters (`living_world_system.hpp`)
- **Between two recorded points (2026-12-29)** a skater is on TU3's curve through both (`sample_path`; CAREER_STORY.md 55), no longer on the straight piece.
- **Falls in the recordings (2026-12-29):** 18 of these lines (University 7, DownTown 6, Industrial 5) hold a fall of their recorder; `challenge_rider::stand_up` stands them up at loading
  (CAREER_STORY.md 55). At the eight places where a recorder was put back metres away an ambient skater still jumps.
- **Rooted in the line's recorded skater frame, on the ground too.** University lines (508 recordings, 47,469 nodes): the
  skater frame tilts with slopes and transitions (ground nodes up to 90 degrees from vertical), stays level through pops, and
  faces against the travel on 15% of the ground nodes (rolling fakie); the old board-frame / skater-frame switch jumped over
  10 degrees at 45% of the take-offs and landings and 180 degrees at 12% (`aipath_stats.py` in the session scratch).
  `Node::GetMatrix` 82453AD0 / 82453C58 (the effective board frame) is TU3's spawn / teleport / desired-deck transform for a
  physical skater, not a body root.
- **One recording is one path**: `PathManager::AddPathToDatabase` 824586E0 keys paths by `AIPathID` in a hash map of
  `AIPathAlias` (up to 9 stored copies each). `AiPath::alias` (copies told by node count and first / last node, DERIVED: the
  packed file carries no id); spawn candidates and line joins use first copies, "taken" compares aliases.
- **Push clips**: INTO -> CYC1 (the stroke) -> CYC2 (the swing) -> CYC1 ...; leaving from the swing frame that an OUT clip
  starts on (low speed: frame 12 of 27 -> `R_PUSH_L_N_OUT_MIDBACK`, within 3 cm; high speed: frame 17 of 60 ->
  `R_PUSH_H_N_OUT_BACK`, within 14 cm; measured with `SKATE3_LW_CLIP_LINKS`; DERIVED exit points, TU3 picks in its push tree).
- Still HOST: the lines are played back in time with clips chosen from the line's events (TU3: full physical actors);
  the remaining fast bones are inside the pop clips themselves (0.2 s clips at 60 fps).

### Collisions (`src/deck_lab.cpp`, `living_world_system.hpp`, `main.cpp`)
TU3 (asm): vehicle skater body = collision group 8, pedestrian world body 9, pedestrian skater body 11
(`cLWVehicleCollision::InitCollisionBodies` 82C37458, `cLWPedestrianCollision::InitCollisionBodies` 82E268C8). The native
group table pairs 8 with the riding board (4), the riding skeleton (5), the ragdoll (6 / 7) and the walker (17 / 18 / 20);
11 with 4, 5, 6, 7, 11, 20 (a walking player's legs 17 and torso 18 pass through pedestrians in TU3 too; its arms, head and
the two extra capsules do not); 9 never with the player.
- **Vehicles are solid** (were not in the solve at all): `DeckLab::ExternalBox` / `set_external_shapes`: a box body per
  vehicle within 12 m (HOST range), group 8, half extents = half the model's bounds (new `DebugViewer::
  extra_actor_bind_bounds`; TU3 `LWVehicleModel::CreateFromMesh` 82C37018: the model's collision mesh plus a box of half its
  dimensions, the port has the box), mass 500 kg/m3 x the volume (`FillWorldCollisionMasses` 82C37630), velocity = the
  car's. The skater side needed nothing new: group 8 already feeds `maximum_group_8_force`, and a contact force over
  `Wipeout_GroundVehicleContact` 9.0 bails (wipeout reason 7). `Vehicle::OnEntityCollision` 82C3C150 never pushes the skater;
  it flags the vehicle (INFERRED hit / stop): the port's car stops and drives on. The vehicle's length for the
  following gaps is now the model's (was wheelbase + 1.8 m).
- **AI skaters are solid** (HOST shape: TU3's are full actors, board group 4 against boards, skeleton group 5 against
  skeletons): a body capsule hips -> head (0.2 m) in group 5 and a board capsule in group 4 for each one within 5 m. The AI
  skater itself rides on (the port's AI skaters have no bail).
- **The population reacts to the skater's own body once it is away from the board** (a ragdoll thrown clear, a dropped
  board): the capsules are placed round it and a contact uses its velocity (was: always the board's position and speed, so a
  ragdoll or walker away from the board touched nobody). HOST: "away" is 1.5 m; the feet are taken 0.9 m under the centre of
  mass.
- **Pedestrian contacts**: TU3 has no speed gate (`DetermineOverallCollisionType` 82E38400 gates by distance and the part
  touched; `OnEntityCollision` 82E38FB8 then looks at the speed the solve gave the pedestrian's collision part: over 3.0 m/s,
  `livingworld_entity_animation` `default` ...541FFA2E9D81C947 / ...7C5E39ECE5A5572E). Port: every contact closing at
  0.3 m/s or more is a Full hit: over 3.0 m/s the knockdown, under it the standing stagger (INFERRED mapping; HOST: the
  closing speed stands in for the part speed, the port does not integrate the push on the capsule; the old 1 m/s gate on the
  board's speed is gone). Not ported: the Light flinch of an arm touch (`LightHit*Channel`), the pedestrian's world body.

### Verified (hidden, University spawn; the test build's exe; logs in the session scratch `runs/`)
All with `--hidden --no-controller --mute-audio --living-world --script-input <script> --script-live` (one tick a frame, the
population live) and `SKATE3_LW_DIAG="events=1;snaps=1"` plus the keys named. "Stuck" = in walk mode with under 1 m of net travel
over 4 s (`ped_tracks.py` in the session scratch, from the `LIVING_WORLD_PED` tracks).

| Run | Before | After |
|---|---|---|
| Standing, 7200 ticks: walking time stuck | 43.4% (596 of 1374 s) | 0.6% (10 of 1720 s: two 5 s spans, a stand-turn / give-way each) |
| Stands over 8 s | 6 (up to 87 s) | 0 |
| Pedestrian snaps (`snaps=1`) | 1131 in 107,835 poses | 19 in 107,552, all the block-boundary key in a stand-turn clip (0 bone, 0 root) |
| AI skater snaps | 483 in 20,923 poses, 137 of them the root turning (up to 180 degrees) | 26 in 20,939, all an arm inside a pop clip (0 root) |
| HOST stuck safety net | (none) | fired 0 times |
| Update cost (15 pedestrians, 3 AI skaters) | not measured | 0.15 ms an update |

- Zombie, the skater standing (2400 ticks, `zombie=1;zombie_trace=300`): 21 zombies; mean distance 27.5 m at tick 300 with 12
  running -> 5.2 m at tick 2400, 20 within 8 m walking about the skater; safety net 0; 0.19 ms an update. Screenshot (session
  scratch `shots/zombie-mob.png`): the mob round the skater, arms out over walking legs, feet on the ground.
- Zombie, the skater pushing away (six pushes): at tick 600 all 21 run after it (mean 41.7 m, none without a path); 8.0 m at
  tick 2400; 0.22 ms an update.
- Vehicle (`car_ahead=14`, four pushes): the hatchback's box (1.93 x 1.38 x 3.94 m) is in the solve; at tick 226, at 4.4 m/s, the
  skater plays `Motion.OnBoard.OnGround.RidingIdle.Bumped` and the board comes back off the car's side.
- Pedestrian (`ped_ahead=8;no_avoid=1`, four pushes): contacts closing at 2.1 m/s (the stagger) and at 8.6 and 3.5 m/s (the
  knockdown); 3 knockdowns, 6 capsule contacts.
- DownTown (2400 ticks standing): 40,348 polygons + 3905 bridges, 0.9% stuck, 4..12 vehicles, clean shutdown. Its vehicles
  stepped 6.0 m sideways at the join of road 215 onto road 86 (5 times in the run; the port drives lane 0 of every road and
  the two roads' lane 0 are 6 m apart): a car now keeps its sideways place at a join and merges onto the new lane at 2 m/s
  (HOST; TU3 changes lanes along a curve, `UpdateOnLaneChangeTargetTransform` 82C3F0C8): 0 jumps over 38 road changes.
- ctest `living_world_navmesh` (a two-tile mesh built by the test: 1 bridge, 187 steps across on the mesh) and
  `living_world_locomotion_stock` (the four animation sets from db.big; the open walk cycle; a standing pedestrian told to walk
  100 degrees aside plays the start-with-turn clip, ends within 5 degrees, walks, and stops through `NPC_WNDR_WLK2STND_N_0_N`,
  no bone over 9 m/s).
- Not verified by a person playing; the AI skater capsules were not exercised by a scripted run (no way to script the skater into
  one), only built and run.

### Diagnostics added
`SKATE3_LW_DIAG` keys `snaps=1` (`LIVING_WORLD_SNAP` lines: a skinned bone faster than `snap_bone` m/s in the actor's own
frame, the root turning faster than `snap_turn` deg/s or moving faster than `snap_root` m/s, and a `LIVING_WORLD_SNAPS`
summary with the bone-speed histogram), `zombie=1`, `car_ahead=D` (a census car parked D m ahead, side on); `events=1` now
also prints a `stuck pedestrian` line with its locomotion state when the safety net fires and the update's cost.
`SKATE3_LW_CLIP_PROBE=<clip>[,<bone>...]` prints a clip's stored frames (trajectory and bones); `SKATE3_LW_CLIP_LINKS=<clip>,
<clip>,...` prints for every ordered pair how far the last frame of one is from the first frame of the other and the
nearest frame (which clips chain). The remaining `LIVING_WORLD_SNAP` lines in a clean run are the stock evaluator's
block-boundary key (one double step every 8 frames in a fast turn / run clip, the same rule the player's clips have) and
the pop clips' own arm swing.

### Open
- The path follower's corner / look-ahead rule (`sub_82E9F228`, `sub_82E9CAD8`) and the NavRig's obstacle steering.
- Light hits, the pedestrian world body (cars pushing pedestrians), vehicle collision meshes, board-on-board flag 0x40000000.
- AI skaters as physical actors (PathController intents); until then no AI bails and no reaction to being hit.
- The entity -> animation set link from `livingworld_entities` (the port uses the recipe name).
- `RegisteredFrameOffset`, `cycleSwappingPercentage`, the undecoded `tAnimAttributes` words.

## Second pass 2026-11-12b (floating pedestrians, AI skater animation, zombie arms / filter / attack)

User playtest of the first pass: "peds look good but ... theres a bug where peds will float it happens in retail but yours seems to do
it more; ai skaters when doing flips or a lot of the animations bug out, apparently drifty found a fix for this with the challenge peds
... it was in PCU tour; zombie mode: peds dont move their arms when running, no filter (usually theres a yellow filter), peds dont hit
the player". Research reports (headless IDA, quoted asm / decompile / data) in the session notes folder: `lw2-ped-ground.md`,
`lw2-zombie-behaviour.md`, `lw2-zombie-takedown.md`, `lw2-zombie-filter.md`; dumps `research/private/tu3/symbols/lw2-{a,b,c}`.

### Drifty's GitHub commits are merged into this branch
The follow-leader graph pose ("PCU Tour") only existed on GitHub (`origin/main` c2f0208, 9f04e19, 6e74bda; local main never merged
them). `living-world` merges `origin/main` (commit c70d274, 14 conflicted files, see its message): `npc_graph_skater.hpp`,
`npc_intents.hpp`, the leader's graph controller in `living_world_system.hpp`, sign-up characters, the Kill It grade, the retail-direct
front end. Merge fixes: Drifty's plain `std::` file opens converted to `skate3::io`; `PauseMenuHost::load` with default options finds
the game data through `assets::find_cas_game_file`.

### Pedestrian height (RECOVERED rule; `System::update_pedestrian`, `try_pedestrian`)
TU3: `Pedestrian::UpdateTargetTransform` 82E36D70 -> `cLivingWorldSpatialAdjust::Update` 82E28B78 keeps the animated X / Z and inserts
only the Y of the ground line test's hit (82E290B8..82E290D8); the test (`sub_82E363F0`, ped vtable +136) runs from the pedestrian's
own position + 1.6 m down to - 2.0 m; `ForcePositionToGroundPlane` 82E38158 stores the hit; no easing, no tolerance, no navmesh height;
a test without a hit keeps the height (INFERRED from 82E38158's guards). TU3 batches the tests (80 a call), applies them a frame late
and runs each pedestrian at 30, 10 or 3 Hz by execution group (`sub_82E24148`): retail's own floating is a stale height on a slope.
The port tested around the NAVMESH height (+0.5 .. -1.0 m), fell back to the mesh height on a miss and eased the feet at 1.5 m/s:
a pedestrian floated behind every drop it came down faster than that (running zombies on slopes and stairs) and wherever the mesh sits
off the ground. Now: the TU3 window around the pedestrian, the height set to the hit; HOST: every pedestrian is tested every tick.
A kerb or a stair riser is therefore taken in one tick, as in TU3 (counted apart as "ground steps" by `snaps=1`).
Measured (`float=1`; `ground=old` keeps the previous rule), 2400 ticks standing: University feet over 5 cm off the test 0.44% -> 0%
(worst 0.24 m), DownTown 0.35% -> 0% (worst 0.20 m), no test without a hit.

### AI skaters: the stock-graph pose for every skater (`npc_graph_skater.hpp`, `living_world_system.hpp`)
Drifty's fix for the follow leader replaces the hand-picked clips by the game's own Action / Motion graphs (`anim::SkaterAnimation`,
the player's playback trees) fed with the intents retail's PathController writes (push / brake / turn, AnticMag, the trick gesture
pulse with DontMirrorTrick, grabs, slides / reverts, grinds, crouch). It ran for the leader only. Now:
- `npc_graph::GraphAssets` (db.big collections, the graphs, the animation banks) is loaded once; every AI skater owns a
  `GraphDriver` (`AiSlot::graph`, created at its spawn: retail AI skaters are actors of their own on the shared graphs). Finger poses
  only for the leader. Natural stance: the roster row of the model (`private/menu/freeplay-roster.txt` column 5), PROVISIONAL regular
  for the ambient `ai_skater_NN` recipes.
- The leader-only gates (`a.leader &&`) on riding, pops, grabs, slides, grinds, the switch tracking and the background tick are gone.
  main.cpp hands the system the graph assets, the scorable names of the lines' trick ids (TU3 image) and `ai_skater / default` at
  start-up instead of at a challenge start.
- Ambient TrickSwapMode RandomSwap (WeightGroup::GetRandomTrick 8245FE58): a recorded flip becomes a random flip gesture (HOST:
  uniform), an ollie stays the ollie / nollie.
- Held tricks without an EndTrick: a node holds one event, so in University's ambient lines 921 of the 1835 held tricks (grabs,
  grinds, slides) have no EndTrick before the next StartTrick or the line's end. A new StartTrick, the landing (air grabs) and a
  join end them (HOST rule for the replayed line; retail's physical skater ends them itself).
- Root of an ambient graph skater (HOST model of a replayed line; retail's AI is a physical skater whose root follows its own deck).
  Attitude: the recorded SKATER frame's, on the ground and in the air (the leader's switch between the board frame on the ground and
  the skater frame in the air turned the body 30..40 degrees in one tick at take-offs and landings of the ambient lines: the
  recorded board is pitched for the pop there). Which way round it stands is its own: it starts along the travel, keeps its facing,
  and turns round only when the graph turns the pose round under the root (a stance switch: the pose is mirrored and the skeleton
  root is the deck turned 180 degrees while bit 31 is set). The test is the body itself: when the pose on the root as it stands puts
  hips, head, hands and feet far from where they were a tick ago and on the root turned round puts them back (under a quarter of
  the squared distance), the root turns with the pose. The recorded deck's direction and flag bit 0 are not used for it: they are
  the recorded player's stance and trick, and an ambient skater redraws its flips, so a recorded kickflip can be its shove-it.
  "Keeps its facing" is the whole attitude against the last tick's (`going_on`, 2026-12-29). By the horizontal part of the forward axis,
  as before, a body that passed the upright at the top of a vert air was turned half round, and back a moment later.
  Taking the facing from the recorded deck or from the graph's bits alone flipped the body 180 degrees in one tick about every 30 s
  of riding (10..11 times in two minutes of three skaters). The skater's own deck, for the controller rules (push direction, riding
  fakie), is the root turned back while bit 31 is set.
- `ai_graph=off` keeps the clip state machine for the ambient skaters (the pre-pass behaviour, for comparison).
Measured (`snaps=1`, University, 7200 ticks standing, three ambient skaters, 20866 poses, the same metric for both): pose snaps 31
(clip state machine, `ai_graph=off`) -> 1 (one hand at 18 m/s); no 180-degree root turn left (max 251 deg/s); update cost 0.15 ->
0.69 ms an update. DownTown (2400 ticks): 11 snaps, all in the grab clip bridge's blend (`GR_GRAB_N_BS_0_INTO`, hands at 18..19 m/s).
Stills with the follow camera (a nollie varial heelflip in the air, a landing in BLEND_LAND, a push, a grind):
`living-world-pass2-stills.jpg` in the session notes folder.

### Zombie mode
- **Arms** (`zombie_target`): 826A9250 calls PlayChannelAnim("ZombieChannel", 0.2, 0.2, 1.0) at the top of every update, but beyond
  15 m the same update writes the channel state 5 with 0.2 s, which `Pedestrian::AnimUpdate` 82E3A5A0 turns into
  `EndAllChannelsPrematurely(0.2)` 82D1D858. So the arm layer plays within 15 m only and fades out over 0.2 s beyond: a zombie running
  at the skater swings its arms with `BUM_CHASE_RUN_N_0_CYC`. The port kept the layer on at every distance (arms held still).
- **Pedestrians pass through each other**: Island::Step 82763EE0 / Sync 82764480 skip the `PedestrianCollisionPipeline` (island
  +0x55C0, named by Island::InitWorld 82764FE8) and `OnEntityCollision` 82E38FB8 gives a pedestrian-pedestrian contact no reaction in
  zombie mode: the port's separation step is off in zombie mode.
- **Filter** (`DebugViewer::set_zombie_look`, `load_park_postfx`): PostFX 0x827F4D28 picks the post-effect set 0x113E | 0x2000 and
  `VisualFX_Animation` 0x827F5450 (0x827F6680) replaces the default grade's FxMatrix rows with ApplyFX_NEW of db.big
  `post_fx / colour_matrix_zombiemode` (key B77E3259E5AEA4C3: multiply 2 / 1.4 / 1, saturation 0.5, contrast 1.3 near and 1.5 far,
  far add -0.4), near and far, no blend or fade, behind the Hall of Meat / Kill It / success / failure grades. The port runs the
  Replay Editor's pass list (`ice_postfx`) with those rows. Known limit: the scene target is 8-bit, so the grade's contrast shows
  banding in the sky.
- **Attack** (`zombie_chase`, `takedown_for`, `begin_attempt`, `chase_target`; main.cpp `lw_takedown`; `wipeout_owner.hpp` enter).
  TU3 has no zombie attack code: `LWPedestrianMan::UpdateMoodables` 82E24B60 posts the mood event `zombiemode` (type 19) for the
  skater; every pedestrian's reaction table answers with `skaterzombiechase` = angrychase; the ordinary chase graph runs with its
  IsZombieMode hooks (no 1.25 s hold, chaser state InterceptChasee, no exhaustion, no taunt) and ends in
  `AttemptTakeDownTargetable` (826A49D8 / 826A4BE8 / 826A4E50). Ported:
  - Perception (`CanDetect` 82E26F38): the skater within 1 m on the ground plane, or within the category's 5 m of the eye point (no
    line of sight). HOST: eye 1.6 m above the feet; evaluated every tick (the category's 0.5 s update rate is not traced).
  - Chase (`InterceptChasee::Update` 826A3BF0): the navigator gets the intercept point every update (lead-time attribute 6 s,
    maxleaddist 20 m); the nav modifiers Pedestrian and SkaterAvoidance are off. HOST: the chase speed 8.0 (its source, IChaser
    vt+32, is not recovered; the behaviour's window is 4..10), the lead as distance / speed, straight steering inside 3 m.
    Ends: the skater farther than the chase row's escape distance (livingworld_entities_chase 240EB11A0CB469C3: zombie 8 m for a
    pedestrian constructed in zombie mode, pedestrians 65 m for one alive when the cheat was entered: Pedestrian ctor 82E33198),
    the skater wiped out, or a takedown done.
  - Record choice (`DetermineTakeDownType` 82E3C000, `ChaseeTargetAvailable` 82E3B548), read from db.big
    `livingworld_entity_takedown / zombie` (7 `Anim::tAnimTakedown` records: PushCatch, CheckFront, CheckRight / CheckLeft,
    ClothesLineR / L, PushR135 / L135, PushFront, PushR90 / L90; lagTime 0.06, pedWidth 0.2): the first record whose type fits the
    skater's closing speed and whose window holds his position predicted Time + lagTime ahead. The record's name is the intent of an
    attack state of `motiongraph_takedown.xml` (animation key, mirror; `kAttackStates`), template `attack.xml`: the attack animation
    with blendTime 0.1 until it will expire in 0.03 s, then the Success or Fail animation.
  - Success (Update 826A4BE8): a contact between the pedestrian and the skater while the attack animation plays. Arm contacts
    (tags 1 / 2) are Light outside an attempt (`DetermineOverallCollisionType` 82E38400: no stagger, no fall; the flinch channels are
    not ported) and count during one (INFERRED: the attack states' `SetAttemptingTakedown`). HOST: the skater within 0.6 m of the
    pedestrian's root counts too. A miss: the Fail animation, the chase goes on.
  - The skater (`TakeDownTargetableSuccess` -> Actor `sub_82592390`): Actor+0x770 bit 30 and the unit vector pedestrian -> skater in
    ExternalPlayerImpulse reach the physics as Processed 2468 bit 2 + the vector at +0x5F0 (ProcessAnimOut 82DB5C50) and the Wipeout
    attribute's bit 18 (`Skeleton::ProcessAnimAttributes` 82BDC628): the skater wipes out, and `PhysState_WipeoutGround::Enter`
    (82D3B7CC..82D3B830) displaces part 12 (PART_SPINE2) by the direction x `physics_wipeout LivingWorldPushForce` (0.01). The
    zombie then ignores the skater for 5.5 s (SuppressMoodAboutChasee) and returns to ZombieFollow.
Measured (`zombie=1;events=1`): a standing skater, 1800 ticks: 19 chases and 4 takedowns, each one a `WIPEOUT ... living-world
takedown` and `enter WipeoutGround` line (the other chasers end their chase: the skater is down), the next after his recovery; a skater
pushing away, 2400 ticks: 3 takedowns, feet off the ground test 0.15..0.40% -> 0%. Before the arm-contact rule the chasers fell over
on the skater (their outstretched arms counted as a full contact at running speed). Stills (the push; the grade):
`living-world-pass2-stills.jpg`. Final tree: full Release build clean (/W4 /WX), ctest 183 / 183.

### Diagnostics added
`SKATE3_LW_DIAG`: `float=1` (`LIVING_WORLD_FLOAT`), `ground=old`, `ai_graph=off`, `freeze=ai_grind|ai_land|ped_attack`,
`freeze_after=N`; `snaps=1` now measures an AI skater's bones in world axes about its root (a stance switch, where the pose mirrors
and the root turns 180 degrees together, is no snap), leaves out its first invisible ticks, counts height steps apart and allows a
running / attacking pedestrian's hands 16 m/s (the chase run's own arm swing reaches 11 m/s); the zombie trace prints chases, takedown
attempts, hits and misses; `events=1` prints each chase and takedown.

### HOST / PROVISIONAL in this pass (each labelled in the code)
Pedestrians tested for ground every tick; the ambient skaters' regular stance, uniform RandomSwap, held-trick endings and skater-frame
root; the zombie chase speed, lead, eye height, last-metres steering and the 0.6 m contact; perception every tick; a takedown record
whose attack state or animation is missing is passed over.

### Open after this pass
- AI skaters are still replayed lines: no physics, no bails, no reaction to being hit; hand plants are not shown.
- The Light arm-hit flinch channels; pedestrians alive when the cheat is entered use the zombie takedown table (TU3: their own
  entity's); the chase rows' other fields (alert, formation) and the non-zombie angry chase (security guards) are not ported.
- The zombie filter's banding (8-bit scene target); zombie audio.


## Third request 2026-11-12c (the ambient AI skaters' characters, from the game's files)

User: "ped skaters should be using correct models atm its using the debug one, make sure you use the game files properly like
stated in the rules". Evidence report with the quoted decompiles: `lw3-ambient-characters.md` (session notes folder); headless IDA
dumps `research/private/tu3/symbols/lw2-a/run30..run34`.

### What was wrong
- The port's ambient skaters were the generic `ai_skater_01..03`: converted bundles (`private/livingworld/aiskaters`,
  tools/livingworld/convert_aiskaters.py), always the first three of nine, each on the stock board, and (no `<name>.s3matx` beside
  them) drawn with the PLAYER character's material maps: the default skater's skin and cloth shading on another body.
- RECOVERED: TU3 never spawns those characters as ambient free-skate skaters (below). They are the `ai_characters` of the challenge
  groups (`ai_character_groups` `generic`, `ambient_skaters`, `ambient_street_group`, `ambient_vert_group`, `ambient_race_group`).
  The "A.I. skaters / Characters" paragraph near the top of this file described them as the ambient set: that was an inference
  from the group's name, not from code.

### The pool (RECOVERED; `ambient_skater_pool`, main.cpp)
- The marquee list 830C1220 is every leaf `characters_marquee` collection (sub_82C2BCB8: `AttribSysUtils::GetLeafCollections`,
  class 91BCA6693EFC9AA7), built by the SkaterAssetManager's constructor 824611B8.
- `SkaterAssetManager::GetAnUnlockedUsableSkater` 82461B68 draws `list[rand % count]` from the candidates of sub_82461948: a list
  entry that `IsRecipeUsable` 82461878 accepts, that is not loaded and has no registered asset.
- `IsRecipeUsable`: the record's layout byte +9 (`Hash_9A19F602E62EC9E0`) is set (sub_82461550); a teammate
  (`Hash_46437782A3CDBAEA`, sub_82458228) only when the profile has that team member (index `Hash_337CF781F31C8877`); not the
  character a player rides as (`IsRecipeUsedByPlayer` 82461790); not a model the living world tracks, nor a pro whose `_prop`
  record (`Hash_4FAFF7D80EAF9779`) it tracks (82461690). A community skater (`Hash_31A41CDD1EE6C5AC`, sub_82C2C168) only with
  the network up (sub_8245B348).
- db.big: +9 is set on 31 of the 32 `pro_skaters` (not coach_frank), on cuz and seb (`ip`), on the 4 `teammates` and the 5
  `community_skaters`; clear on the 9 `ambient_skaters` (ai_skater_NN), every `_prop`, reda, shingo, dem_bones, isaak,
  skate_ambassador, dr_pepper, steak, tutorial_skater. So offline, without team members: **31 pros, Cuz and Seb**.
- Loading (sub_8245B400, every AISkaterManager update): 2 recipes loaded with the A.I. option at 1, 3 at 2; an unused loaded recipe
  is replaced by another draw at most every 1800 ticks; the SkaterAssetManager holds at most 5 assets (`LoadSkaterRecipe` 82461450)
  for ambient, called and challenge skaters together. The draw (sub_8245B068) scores a candidate
  `(n == 0 ? 0 : 500) + 5 n + rand % 160`, n = the paths in range that fit its `aiprofile`; the highest wins.
- The spawn (`UpdateAmbientSkatersSpawning` 8245C548) takes one of the currently unused loaded recipes
  (`GetCurrentlyUnusedRecipeIds` 82461D28) under the ambient cap; every (recipe, path) pair is scored
  (`CalculateAmbientPathScore` 8245C018), the lowest wins.

### The port now
- `ambient_skater_pool(db)` reads the pool from `big/db.big` at start-up (leaf `characters_marquee`, +9 set, not a teammate, not a
  community skater; the recipe text 6C9F05D8DBE7A492 and the stance bool A43E91B7F8380244): 33 characters.
- A cast of 5 is drawn uniformly (`--lw-ai-cast a,b,c` fixes it for a test), leaving out the player's start-up character and the
  called pros, and each one is **built from `content/marquee.big` at run time** by the Free Play pros' builder
  (`marquee_recipe_model` -> marquee_skater.hpp: the recipe XML, each part's RX2 model and textures, each part's native bank from
  its own RX2 `character.<variant>`, the recipe's own board), cached in `private/cas/marquee/<recipe>.*` (rebuilt when marquee.big
  changes; about 140 ms a character). No converted bundle is read; without db.big or marquee.big no ambient skater spawns (logged).
- Call Skater's pros (`--lw-skate-with`) come from the same build (`marquee_character`), no longer from `private/npcs/pros_f`.
- `lw::System`: one slot per cast member, each with its own board (`board_for`); at most `policy.ambient_ai` (3) ride; a spawn
  takes a uniformly random unused cast member; `Settings::player_character` (the Free Play picker's recipe) is never spawned, and
  an ambient skater whose character the player becomes leaves at once (HOST: what TU3 does with one already riding is not
  recovered).
- viewer/src/debug_viewer.cpp, the actor loader: a built skater (`<name>.native.s3matx` beside it) gets its own
  `<name>.materials.s3matx` + `<name>.native.s3matx`, its board `<name>.board.s3skater` the same pair, both matched to the game's
  stored textures with the model (`attach_archive_originals`); the player character's maps no longer land on such a bundle.
- Face / hair / hat joints: the marquee skins root those joints apart from the body and the OnBoard bank has no bone for them
  (first Cuz still: a strip of his hair stayed at the actor's root). On the branch they rode the head (`Binding::make`'s
  follow-leader rule for every AI skater); since main was merged in (2026-11-12 night) main's Call Skater rule does it instead,
  for every skater actor: `System::skater_skin_parents` puts the palette roots under their presentation-skeleton ancestor, as
  the player's skin (`SKIN_ANCESTRY skater actor: 31 palette roots under their presentation-skeleton ancestor`), and the
  head rule is the leader's only again. The Cuz still was taken again on the merged tree: clean.

### HOST in this change
The cast is fixed for the session (TU3: 2 or 3 loaded, one swapped at most every 1800 ticks); uniform draws (TU3 prefers a
character whose AI profile fits the paths in range, and the lowest (recipe, path) score at the spawn); no teammates in the draw
(TU3 takes a created team member; main's Call Skater builds one from its CAC record, `call_skater_model`, which the draw does not
use yet) and no community skaters (no network); a pro whose `_prop` stands in the world (a challenge sign-up) can also ride;
the face / hair joints ride their skeleton ancestor rigidly (no FACE stream). Still converted: the mission leaders
and sign-up characters (`private/npcs/leaders`, Drifty's missions), the stock board (`private/retail-board`), pedestrians and
vehicles (research/RETAIL_DIRECT.md); `private/livingworld/aiskaters` is only read by the `--lw-test-ai` test flag.

### Verified (hidden, muted; the living-world test build)
- Start-up log, every run: `LIVING_WORLD AI skaters: 33 usable ambient characters in db.big (characters_marquee), cast of 5 built
  from marquee.big: ...`; two launches without `--lw-ai-cast` drew chris_haslam / pj_ladd / josh_kalis / michael_burnette /
  benny_fairfax (University) and lizard_king / jerry_hsu / john_rattray / ryan_smith / darren_navarette (DownTown).
- Own materials: the actor loader's report (matched to the game's stored textures / looked at) andrew_reynolds 29 / 29, chris_cole
  35 / 36, danny_way 29 / 30, cuz 33 / 34, seb 30 / 30, each one's board all of its own.
- Pose snaps (`snaps=1`, the second pass's metric; University, 7200 ticks standing, cast andrew_reynolds, chris_cole, danny_way,
  cuz, seb, up to three riding): 2 in 20789 poses (two bone snaps, no root turn; the second pass's generic skaters 1 in 20866),
  max root turn 251 deg/s, 0.64 ms an update. DownTown, 2400 ticks, a random cast: 5 in 6906 poses (second pass 11).
- Call Skater (`--lw-skate-with chris_cole --lw-ai-cast chris_cole,jason_dill`): chris_cole is the marquee build (35 / 36, own
  board) and is left out of the ambient draw (`... is not in the ambient draw`), jason_dill rides as the ambient skater.
- The player as danny_way (`--character private/npcs/pros_f/danny_way.s3skater --lw-ai-cast danny_way,jason_dill,seb`): the
  draw leaves him out (cast jason_dill, seb), 0 snaps in 3521 poses over 1800 ticks.
- Stills (follow camera, `freeze=ai_push` / `ai_land`, one character per run): Danny Way, Terry Kennedy, Seb, Cuz, Chris Cole
  with their own faces, clothes and boards, beside the generic skater of the second pass: `living-world-pass3-stills.jpg` in the
  session notes folder. The first Cuz still showed a strip of hair pulled from his head to the actor's root (the face / hair
  joints); gone with the head rule.
- Final tree: full Release build clean (/W4 /WX), ctest 183 / 183. Nothing was played by a person.
- After merging main 2ac5194 into the branch (Call Skater in the character-creator set, loading times, ticker / tree animation;
  7 conflicted files): full Release build clean, ctest 183 / 183; a random cast (lucas_puig, dan_drehobl, brayden_szafranski,
  darren_navarette, attiba_jefferson) 0 AI skater snaps in 5123 poses over 1800 ticks; `--lw-skate-with chris_cole` beside the
  ambient jason_dill / seb: 2 snaps in 5153 poses.

## Skater avoidance values and "can't hit peds" (2026-11-17, branch bug-stuff)

User report: "cant hit peds". The skater <-> pedestrian collision itself worked (group 11 capsules in the solve, see "The skater
hitting pedestrians"): with `ped_ahead=4;no_avoid=1` the pedestrian falls. With avoidance on, the pedestrians stepped or jumped
aside long before the skater reached them, because the SkaterAvoidanceNavModifier's five values were HOST guesses
(prediction 2 s, outer radius 2 m, inner radius 1 m, big-avoid speed 8 m/s, forward angle 45 deg). At 6 m/s a 2 s look-ahead
starts the dodge ~12 m out (capped by the 10 m consider range), so the skater almost never met one.

RECOVERED (IDA copy `research/private/tu3/symbols/sk83_tu3-bugstuff.i64`, dumps `bugstuff/ped1..ped8`; floats read from
`private/menu/tu3-mapped.bin`, base 0x82000000):
- `Pedestrian::EvaluateNavModifiers` 82E37518 writes the modifier's fields before each evaluation (82E37948..82E37958), from
  literal-pool floats (COMDAT-folded, so the IDA names are meaningless):

  | field | meaning | value | float at |
  |---|---|---|---|
  | +0x44 | mSkaterAvoidPredictionTime | 0.75 s | 821814A0 |
  | +0x38 | mOuterAvoidRadius | 3.0 m | 82063B08 |
  | +0x3C | mInnerAvoidRadius | 1.0 m | 8231A844 |
  | +0x4C | mSkaterBigAvoidSpeed | 5.0 m/s | 821F1790 |
  | +0x40 | mForwardAvoidanceAngle | 0.5236 rad (30 deg) | 82063B38 |

- `SkaterAvoidanceNavModifier::RecommendTarget` 82E2E538: enabled bit (+92 & 0x80), a local-actor byte ([72]+304) and a nav-rig
  byte must be clear; skater within 10 m (dist^2 - 100 <= 0) and at >= 1 m/s (speed^2 - 1 >= 0) -> Condition_ShouldAvoidSkater.
- `Condition_ShouldAvoidSkater` 82E2E738: `geotest::ClosestPointToRay` of the skater's velocity ray; avoid when 0 < t <
  prediction time and the squared miss < outer radius^2 (the port's rule; only the values were wrong).
- `HandleBurdened_SkaterAvoid` 82E2E890: jump when the skater's speed^2 > big-avoid speed^2 and the squared miss < inner radius^2
  (and the skater's state is not 6, and a byte at +14647 is clear), else step unless a nav-rig byte (+5888 -> +1880) is set; the
  escape point (my position + the miss vector) must pass a navmesh test (sub_82C46460, tolerance 0.1) or nothing is played;
  the sector: Forward within the forward angle of ahead, Back within it of behind, else Left / Right.
- `Pedestrian::OnEntityCollision` 82E38FB8: a Full collision's sector is +-35 deg about ahead / behind (FromFront / Back / Left /
  Right); an arm capsule (tag 1 / 2) is Light (a LightHit*Channel flinch, cosmetic) only when the animation set has the light
  hit channels and a state byte is clear, else Full (`DetermineOverallCollisionType` 82E38400). A Full hit is gated on attribute
  part-speed thresholds (hashes 1418106832 / -131563109; knockdown -1652438713 / -442149074, ped vs ped -2029594757 / -37356079;
  not mapped).

Port (tools/deck_viewer/living_world_system.hpp `Policy`): the five values above; `collision_forward_deg` 35 for System::hit's
sector (it used the avoid angle). Still HOST: the navmesh test of the escape point and the two nav-rig gates (not ported: a
pedestrian dodges even where the navmesh would stop it), the arm touch (ignored, no LightHit flinch), the Full hit's
part-speed gate (closing speed > 0.3 m/s, knockdown > 3 m/s).

Hidden check (University, `push4` script = four pushes, `--script-live`, `SKATE3_LW_DIAG="ped_ahead=4;events=1"`, avoidance ON):
before, the pedestrian was knocked down only after ~17 ignored arm touches while it dodged; after, at the first body contact
(5.5 m/s, `RidingIdle.Bumped`). 3000 frames of pushing at a pedestrian re-placed 6 m ahead: 20 avoids, 6 knockdowns (9 capsule
contacts). Not played by a person.
