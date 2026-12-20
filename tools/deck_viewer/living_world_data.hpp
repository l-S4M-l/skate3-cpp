// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== retail direct ==== The living world's district data, built by the game itself from the player's retail world streams
// (AGENTS.md: a cache the game builds from the retail files is fine), in the formats the deck viewer's loaders read
// (living_world.hpp Census / Roads / AiPaths, living_world_nav.hpp NavMesh, camera_road.hpp RoadSurface). It replaces the
// converted private/livingworld/<World>.* files of tools/livingworld (extract_living_world.py, rain_data.py, navmesh_data.py,
// aipath_data.py and their pack_*.py), with the same rules:
//   <World>.s3census   S3CENSUS3: the WorldPainter layers livingworld_npc_census / livingworld_vehicle_census of the Sim stream
//                      (tWorldPainterLayerData 0x00EB000F -> QuadTree 0x00EB0010 + KeyTable 0x00EB0011; leaves merged into
//                      rectangles on the 2 m grid) and each key's db.big chain livingworld_census -> livingworld_categorygroups ->
//                      livingworld_entitycategories -> livingworld_entities -> livingworld_models (recipe, colours, opacity,
//                      collision capsules);
//   <World>.s3rain     S3RAIN2: the RAIN roads and intersection passages (tRAINData 0x00EB0013), roads / intersections by id,
//                      first copy wins;
//   <World>.s3roads    S3ROADS1: each road segment's four edge points (the Low camera's road surface);
//   <World>.s3navmesh  S3NAVM01: the NavPower tiles (0x00EB0027, navmesh format 23) with their stored links and the DERIVED
//                      cross-tile links of navmesh_data.py stitch();
//   <World>.s3aipath   S3AIPTH2: every copy of every recorded AI skater path (tAIPathData 0x00EB0014), with the TU3 scorable
//                      table's trick class / variant when the TU3 image is given.
// A world without such records gets no file of that kind.
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <span>
#include <string>
#include <vector>

namespace skate3::viewer::living_world_data {

struct Files { std::filesystem::path census, rain, navmesh, roads, aipath; }; // empty: the world's data has none

struct Inputs {
    std::filesystem::path data_dir;              // the game data folder holding big/ and content/
    std::vector<std::filesystem::path> dlc_bigs; // the DLC packs (a pack's world: data/content/world/stream/<stream>/)
    std::span<const std::uint8_t> tu3_image;     // the mapped TU3 image (AI path trick classes); may be empty
};

// `world`: the loaders' name (University, DownTown, Industrial, AGPark, DLC_DW_MegaCompund, ...): content/worldDIST_<world>.big,
// else a DLC pack's DIST_<world> or <world> stream. Builds <cache_dir>/<world>.* on first use and again when the world's archive or
// db.big changes. Never throws: a failure is logged and leaves the paths empty.
Files ensure(const Inputs& in, const std::string& world, const std::filesystem::path& cache_dir, std::ostream& log);

} // namespace skate3::viewer::living_world_data
