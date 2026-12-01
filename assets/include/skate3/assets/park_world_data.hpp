// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== skate.Park editor ==== the world data the editor reads when it enters a park world, straight from the user's game files at
// run time: the park volumes (where pieces may be placed) and the Save Park screenshot viewports (+ the camera choice).
// Evidence: research/park_editor/remaining.md sections 5 and 7.1.
//
//   RECOVERED  world collection (class "world", the park world's own collection, e.g. dist_startpark_full) attribute
//              95C47ACE54C98A6D = array of 16-byte Sk8::Challenge::tTriggerVolumeInstanceID {u64 handle, u64 trigger volume id};
//              the editor entry 0x825C79E0 keeps the second u64 of each entry (assman::cAssetID list) for GodHand::Enter 0x8288B708
//              -> 0x82885B30, which turns each loaded trigger instance into one 80-byte box (3 axis rows + centre, half extents).
//   RECOVERED  attribute 30439C2C1F87F32F = array of location NAME strings (4 per park); 0x82516598 hashes each with
//              GetHashValue32 (0x8296EA10) and asks cLocationManager::GetLocationInfo (0x82910CE8) for its 4-row matrix.
//   RECOVERED  (layout, from the old pipeline's TU3-referenced decoder tools/asset_pipeline/map_volumes.py and checked on the data)
//              trigger volume sets = arena dictionary type 0x00EB0019 in the Sim stream arenas of
//              data/content/missions/<group>/cSim_Global.xsf (missions.big, DLC packs) or of a world stream; locations = arena type
//              0x00EB0009 (128-byte records), and for DLC worlds also the package's <dir>_Sim.loc XML location table.
//   INFERRED   which folder holds a world's volumes: attribute A9AD0071A6ADCC33 (Text) names the group folder (Strt_skpk_Park_Volumes,
//              BackLotParkDLC_ParkVolumes, Dntn_skpk_night_Park_Volumes); Zen's group ZenParkVolumes is no folder, its volumes and
//              viewports sit in its world stream (WorldStream Dist_Zen, play_00000000.big). TU3 itself only looks the ids up in the
//              loaded-trigger map / location manager, so the readers search the group folder first, then the world stream, by id /
//              GetHashValue32(name); the 0x00EB0009 records carry every park's viewports (the DLC .loc XML is only a fallback).
//   INFERRED   that the box composed here (box volume rows / centre times the item matrix, half extents without the volume's
//              fatness, 0 in every park volume) is what ComputeTriggerVolumeTransform / ComputerTriggerVolumeRadius give 0x82885B30.
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/park.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::assets {

// RECOVERED 0x8296EA10 GetHashValue32(char const*): h = (h << 4) + (signed char)c; g = h & 0xF0000000; if g: h ^= g ^ (g >> 23).
// Case-sensitive. "" -> 0.
std::uint32_t get_hash_value32(std::string_view text);

// World collection fields (class "world").
inline constexpr std::uint64_t kWorldParkVolumes = 0x95C47ACE54C98A6Dull;   // tTriggerVolumeInstanceID array (RECOVERED)
inline constexpr std::uint64_t kWorldParkViewports = 0x30439C2C1F87F32Full; // location name array (RECOVERED, 0x82516600..0x82516614)
inline constexpr std::uint64_t kWorldParkVolumeGroup = 0xA9AD0071A6ADCC33ull; // the volumes' mission group name (INFERRED role)
// RECOVERED (825C79E0 at 0x825C7E90..0x825C7ED0, research/park_editor/godhand.md 5): Float, the GodHand camera's height ceiling. E.OnEnter
// reads it from the world collection (GetData; absent -> the zero float 0x830D0850) and passes it to G.Enter 0x8288B708 as f1 with
// a6 = 1: G+5860 (camera +132) = f1, G+5866 (camera +138) = a6; 0x82886500 then clamps the eye's y down to it. Retail values:
// default_skateparks 12, dist_megapark 45, dist_startpark 35, dist_downtownpark 25, dist_industrialpark 29 (db.big).
inline constexpr std::uint64_t kWorldCameraCeiling = 0xDDCCAD53668817DDull;

// The park fields of one world collection, resolved through its inheritance chain (the _full / _empty variants inherit them).
struct ParkWorldFields {
    std::string world;                                   // collection name as asked
    std::vector<std::uint64_t> volume_handles;           // first u64 of each 95C47ACE54C98A6D entry (0x000227F1_00000000 ...)
    std::vector<std::uint64_t> volume_ids;               // second u64: the trigger volume instance ids (0x825C79E0 reads Data+8)
    std::vector<std::string> viewport_names;             // 30439C2C1F87F32F, in attribute order
    std::string volume_group;                            // A9AD0071A6ADCC33 ("" when absent)
    std::string world_stream;                            // WorldStream ("DIST_StartPark", "Dist_Zen"; "" when absent)
    float camera_ceiling = 0.f;                          // DDCCAD53668817DD (0.0 when absent, as GetData's fallback 0x830D0850)
    bool camera_ceiling_set = false;                     // the field resolved somewhere in the chain
};
// nullopt when the database has no world collection of that name.
std::optional<ParkWorldFields> read_park_world_fields(const AttribDatabase& db, std::string_view world);

// The archives the readers search, in TU3's mount order: the base game's content folder (missions.big; world<Stream>.big for a
// base world's own stream) and then every DLC pack .big (assets::find_dlc_bigs()).
struct ParkWorldArchives {
    std::filesystem::path content_dir;                   // <game data>/content
    std::vector<std::filesystem::path> dlc_bigs;
};

// One authored trigger volume of a 0x00EB0019 set (240-byte item), with its box composed into world space.
struct ArenaTriggerVolume {
    std::uint64_t instance_id = 0;                       // item +184 (the id the world attribute and challenge scripts use)
    std::uint64_t link_guid = 0;                         // item +176
    std::uint32_t group_word = 0;                        // item +216 (0 challenge, 1 stairs, 2 camera: trigger manager 0x82DD7C58)
    std::string name;                                    // item name (+224, from the set start), full authored string
    ParkRows item_rows{};                                // item matrix +0 (rows 0..2 axes, row 3 translation)
    std::array<float, 3> aabb_min{}, aabb_max{};         // item +64 / +80
    ParkRows rows{};                                     // the box in world space: local axes (rows 0..2) and centre (row 3)
    std::array<float, 3> half_extent{};                  // RW box volume (0x00080001, type 4) +68
    float fatness = 0.f;                                 // RW volume +80
};
// Every trigger volume of one decoded RX2 arena (empty when it has no 0x00EB0019 set). Throws std::runtime_error("park volumes: ...")
// on a malformed set (bad magic, links that do not name a box, non-finite values).
std::vector<ArenaTriggerVolume> parse_arena_trigger_volumes(std::span<const std::uint8_t> arena);

// One location (cLocationManager entry) from a 0x00EB0009 record or a .loc XML <Location>.
struct ParkLocation {
    std::string name;
    std::uint32_t key = 0;                               // GetHashValue32(name): the cLocationManager lookup key
    ParkRows rows{};                                     // x, y, z axis rows and the position (row 3)
    std::string source;                                  // "<archive>:<directory>" (+ " .loc" for the XML table)
    std::vector<ParkRows> spawn_slots;                   // the record's spawn slots (+0x60 count, +0x64 offset; 112-byte entries, matrix at +0)
};
// cLocationManager::GetSpawnLocation 0x82910EB0 (RECOVERED): slot `index` when the locator has spawn slots and it is in range; slot
// 0's axes at its position + (0, 0, -5 x index) (world axes) when out of range; without slots the locator's own axes at its position
// + (0, 0, -5 x index).
ParkRows spawn_location(const ParkLocation& location, int index);
// 0x00EB0009 table: {u32 count, u32, u32, u32 first (32), u32 end (first + 128 * count)}, then 128-byte records: +0 x/y/z axes and
// position (vec4 each), +0x40 / +0x50 bounds min / max (position -+ 1 in the parks), +0x60 spawn-slot count, +0x64 slot pointer,
// +0x68 name offset, +0x6C category name offset ("world"), +0x70 a u64 that is NOT GetHashValue32(name) (UNKNOWN; checked on the
// data). Throws std::runtime_error("park locations: ...") on a malformed table.
std::vector<ParkLocation> parse_arena_locations(std::span<const std::uint8_t> arena);
// <LocationTable><Location><Name>..</Name><Category/><Transform>16 floats, row major</Transform></Location>...</LocationTable>.
// Locations with a missing name or fewer than 16 numbers are skipped.
std::vector<ParkLocation> parse_location_table_xml(std::string_view xml);
// ==== career chain ==== every 0x00EB0009 location of a mission group's Sim stream (<content>/missions.big
// data/content/missions/<group>/cSim_Global.xsf ...: the park tutorials' spawn / rotate points). Empty when the group is absent.
std::vector<ParkLocation> load_group_locations(const std::filesystem::path& content_dir, std::string_view group);

// ==== Party Play ==== every 0x00EB0009 location and 0x00EB0019 trigger volume of every mission group Sim stream in
// <content>/missions.big and the DLC packs' data/content/missions/*: what TU3's cLocationManager / cTriggerVolumeManager answer by
// name / instance id while a challenge runs (a challenge may name a volume of another group: skate_dwtn_01's TurnBasedStartVolume
// is street_dtwn_01_challengeboundary_01). The first group read wins a duplicate name / id (base game before the packs).
struct MissionSpatialIndex {
    std::unordered_map<std::string, ParkLocation> locations;              // by name
    std::unordered_map<std::uint64_t, ArenaTriggerVolume> volumes;        // by instance id
    std::unordered_map<std::uint64_t, std::string> volume_group;          // instance id -> group directory name
    std::size_t groups = 0;
    std::vector<std::string> warnings;
};
MissionSpatialIndex load_mission_spatial_index(const std::filesystem::path& content_dir, const std::vector<std::filesystem::path>& dlc_bigs);

// What a loader looked at and could not find (for the log / tests).
struct ParkWorldReport {
    std::vector<std::string> searched;                   // "<archive file>:<directory>" in search order
    std::vector<std::string> missing;                    // ids (hex) / names not found anywhere
    std::vector<std::string> warnings;                   // arenas that failed to decode (skipped)
};

// The authored box of each of the world's park volumes (attribute order). Empty when the world lists none (TU3: every position is
// then accepted) or the world is unknown. Ids that no searched arena holds are left out and reported.
struct ParkVolume {
    ParkRows rows{};                                     // box axes (rows 0..2) and centre (row 3), world space
    std::array<float, 3> half_extent{};
    std::uint64_t id = 0;                                // trigger volume instance id
    std::uint64_t handle = 0;                            // the attribute entry's first u64
    std::string name;                                    // authored name, e.g. Object_Boundary_Volume_0x...
    std::string source;                                  // "<archive>:<directory>"
};
std::vector<ParkVolume> load_park_volumes(const AttribDatabase& db, std::string_view world, const ParkWorldArchives& archives,
                                          ParkWorldReport* report = nullptr);
std::vector<ParkVolume> load_park_volumes(const ParkWorldFields& fields, const ParkWorldArchives& archives,
                                          ParkWorldReport* report = nullptr);

// The world's screenshot viewports (attribute 30439C2C1F87F32F order), matched by GetHashValue32(name). A name that no source
// holds is left out and reported (TU3 would use the location manager's default entry, manager+0xD0E0: PROVISIONAL deviation).
std::vector<ParkLocation> load_park_viewports(const AttribDatabase& db, std::string_view world, const ParkWorldArchives& archives,
                                              ParkWorldReport* report = nullptr);
std::vector<ParkLocation> load_park_viewports(const ParkWorldFields& fields, const ParkWorldArchives& archives,
                                              ParkWorldReport* report = nullptr);

// ---- streamed dynamic map objects (the world's DMOs) ----
// pegasus tDMOData, Sim arena record 0x00EB001D (Unfix 82961078 / Fixup 829610E0; ProcessDMOData 82C9B540), research/LIVING_WORLD.md
// and research/WORLD_DMOS.md. Header 0x20: u32 0, u32 count, u32 count, u32 entries offset (0x20), u32 strings offset; 128-byte
// entries: 4 vec4 rows (0..2 the unit axes, 3 the position), vec4 aabb min / max (world space), u64 id_a +0x60, u64 guid +0x68
// (= tWayPointData's dmo_guid), u64 model +0x70 (the model's arena id = its Instance_DMO record +0x68, the LW ModelMan key; the
// same id names the model's own .rx2 in content/parkassets.big), u32 runtime slot +0x78 (Fixup clears it), u32 name offset +0x7C.
inline constexpr std::uint32_t kDmoData = 0x00EB001D;
struct WorldDmo {
    ParkRows rows{};
    std::array<float, 3> aabb_min{}, aabb_max{};
    std::uint64_t id_a = 0, guid = 0, model = 0;
    std::string name;                                    // "<instance>_<ids>::[<ids>]_HighLOD" as authored
};
std::vector<WorldDmo> parse_arena_dmos(std::span<const std::uint8_t> arena);
// Every DMO of the world's own stream (WorldStream: the base game's content/world<Stream>.big, else the first DLC pack holding
// data/content/world/stream/<Stream>), each unique Sim arena once, in the stream's asset order. Empty without a WorldStream.
std::vector<WorldDmo> load_world_dmos(const ParkWorldFields& fields, const ParkWorldArchives& archives, ParkWorldReport* report = nullptr);

// ---- the Save Park screenshot camera, 0x82516598 (RECOVERED) ----
inline constexpr float kScreenshotCastLength = 20.0f;  // 0x820996EC: end = position + 20 * z row (vmaddfp)
inline constexpr float kScreenshotCastRadius = 1.5f;   // 0x822249B4
// A sphere cast from `from` to `to` with `radius` (TU3: query vt+28 with filter -1, kind 3). Returns the hit fraction along the
// segment (result +96), or nullopt for no hit.
using ScreenshotSphereCast =
    std::function<std::optional<float>(const std::array<float, 3>& from, const std::array<float, 3>& to, float radius)>;
// One cast per location, all submitted before any result is read; then, in order: the first location whose cast hit nothing wins
// at once; otherwise the location with the largest hit fraction (strictly greater, best starts at -1.0 (0x8216DEE0), so ties keep
// the earlier one). nullopt for an empty list or when no fraction exceeds -1 (TU3 then returns four zero rows).
std::optional<ParkRows> choose_screenshot_camera(std::span<const ParkLocation> locations, const ScreenshotSphereCast& cast);

} // namespace skate3::assets
