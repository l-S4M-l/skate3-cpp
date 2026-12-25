// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== worlds ==== the game's world list read from the retail data at run time: what tools/mission_data/prepare_district.py wrote to
// private/missions/worlds.tsv (viewer/examples/world_directory.hpp reads either), from the same sources:
//  - every `world` collection of db.big and of each DLC pack's vaults (the first copy of a key wins; a DLC row's package is the
//    content id folder of the pack whose vault added it first);
//  - its fields through the inheritance chain: WorldStream 2A655E8A29C1F642, render_locations reference 7E23D10785C43717 (the
//    collection's name), park start locator 3735C5C12E8E7AE1, IsSkatePark 0C54AD24155E3220, AllowInSkateParksTab 887AB7600B7FA9A0,
//    title 095E1D9778F0C6F4 (localized through the game's English string tables: data/fe/languages/english/*_global_* in
//    fedata.big / fedynamic.big / miscboot.big, then the DLC packs' tables; an unknown id stays as written), park file
//    79B248E8469DC5DA;
//  - the start: the start locator's matrix in content/global_locators/**/<stream>/*.rx2 (and the DLC packs'); a DLC world that is
//    not a skate park takes its own fe_locations row instead (World 7565CD2A80E93A5E, location 61422BD0D7AC4BF6), the Challenge
//    Map's entry to it.
//  - the Challenge Map's world -> map transform (sub_8268DB68): tMapInfo 20BBC594CD2FAEF8 (a texture reference, then A..F as
//    big-endian int32) and the Vector2 offset B88A4034D63E905E, what tools/mission_data exported to private/mission-data/
//    world-mapinfo.tsv.
#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace skate3::assets {

struct WorldRow {
    std::string world, package, stream, render_location, start_locator, title, park;
    bool skate_park = false, parks_tab = false;
    std::optional<std::array<float, 16>> start; // row major: x, y, z axes and the position, each with w (0, 0, 0, 1)
    std::optional<std::array<float, 8>> map_info; // tMapInfo A, B, C, D, E, F and the Vector2 offset x, y (MissionHost::map_offset)
    std::string map_texture;                      // and its picture, a file of data/fe/source/images/map ("map_portcarverton": the city's, map1024)
};

// `data_dir`: the folder holding big/ and content/. Rows sorted by (package, world). Throws std::runtime_error when db.big is
// unreadable; unreadable DLC packs or string tables are skipped.
std::vector<WorldRow> load_world_rows(const std::filesystem::path& data_dir, const std::vector<std::filesystem::path>& dlc_bigs);

} // namespace skate3::assets
