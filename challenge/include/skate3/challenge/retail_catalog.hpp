// SPDX-License-Identifier: GPL-3.0-only
// The challenge catalogue (missions::Catalog) built at run time straight from the user's retail files: db.big and the DLC
// packs' vaults (assets::ChallengeDb), content/missions.big, the world streams, content/global_locators and the English string
// tables. It replaces the converted bundle private/missions/University.s3mission (format S3MIS022) that
// tools/mission_data/prepare_district.py --all-worlds packed offline from a Python export of db.big; nothing is converted,
// cached or written.
//
// The Python tools are the specification of what goes in the Catalog (tools/mission_data/export.py derive(), tools/dlc/
// export_dlc_missions.py, tools/mission_data/export_dlc.py and prepare_district.py): the rules that are tool policy rather than
// retail fact are cited in the source as `prepare_district.py:NNN` / `export.py:NNN`. tools/deck_viewer/retail_catalog_check.cpp
// compares the result with a Python-built bundle field by field; the deliberate differences (where the Python export is lossy
// and the retail value is kept) are listed there and in the function comment below.
#pragma once
#include "skate3/assets/challenge_db.hpp"
#include "skate3/missions/runtime.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace skate3::challenge {

struct RetailCatalogOptions {
    std::filesystem::path game_data;             // the folder with big/ and content/
    std::vector<std::filesystem::path> dlc_bigs; // the DLC packs (assets::find_dlc_bigs()), the same list the ChallengeDb was given
    unsigned workers = 0;                        // decode threads (0 = hardware concurrency, at most 8)
};

// What the build read and how long each step took (optional; for the log and the check tool).
struct RetailCatalogStats {
    double vaults_ms{}, spatial_ms{}, strings_ms{}, missions_ms{}, map_ms{}, progression_ms{}, total_ms{};
    std::size_t vaults{}, rows{}, trigger_volumes{}, mission_locators{}, mission_splines{}, global_locators{};
    // challenge id -> the DLC package it comes from (the pack's folder name, as prepare_district.py names packages); base game
    // challenges are not listed.
    std::map<std::string, std::string> mission_package;
    // Lua chunks of the progression handlers whose decode failed (none in the retail data).
    std::size_t lua_chunk_errors{};
    // ==== career story ==== what the build already resolved, exposed for challenge/retail_npcs.cpp (the sign-up characters,
    // leaders and indicators need the same locators; nothing is read twice):
    //  * every global locator: content/global_locators/**/*.rx2 (package -1), then each DLC pack's deduped list
    //    (export_dlc_missions.py dedupe_locators), in the build's own order; matrix row major as stored (translation in row 3);
    //  * every `challenges` row (templates and hub records included) with its template (the parent's name), world collection,
    //    world stream, Location locator name and the locators of that name scoped to the stream (indexes into `locators`), as
    //    export.py derive() / prepare_district.py select them.
    struct GlobalLocator {
        std::string district, name;
        std::array<double, 16> matrix{};
        int package = -1;
        std::array<float, 16> arrival{}; // where a player sent there stands: position slot 0, else the locator itself
    };
    std::vector<GlobalLocator> locators;
    // ==== career story ==== the mission groups' own locators (missions.big <group>/cSim_Global.xsf: start locators, the
    // sign-up characters' alternate spots such as photo_univ_05_photographer); group lower case.
    struct MissionLocatorRow { std::string group, name; std::array<float, 16> matrix{}; };
    std::vector<MissionLocatorRow> mission_locator_rows;
    struct ChallengeSpot {
        std::string id, template_name, world, world_stream, locator;
        int package = -1; // index into the build's DLC packages (find_dlc_bigs order); -1 = the base game
        bool shipped = true; // false: a DLC challenge whose world stream no archive holds (left out of the catalogue)
        std::vector<std::uint32_t> location_matches;
    };
    std::vector<ChallengeSpot> spots;
};

// Every world's challenges (base game and DLC) and the Challenge Map data, as prepare_district.py --all-worlds packs them
// (Catalog::format_version 22), plus the career operations followed from the progression state graphs' Lua bytecode.
//
// Deliberate differences from a bundle packed from the Python export (the retail value is kept; evidence in the source):
//  * Objective::display_in_hud: the packer looks the field up as `Hash_014F34B886D669A4`, but an export made with the name image
//    calls it `DisplayInHUD` (attrib_hash64("DisplayInHUD") = 0x014F34B886D669A4), so that bundle never carries it.
//  * Mission-local data of DLC challenges (challenge_start, leader_start, endpoint and spline indicators): the export reads
//    mission arenas from content/missions.big only; the packs' own data/content/missions/<group> arenas are read here too.
//  * The same mission-local data of base-game challenges is always present here; a bundle packed from an export without
//    mission-locators.json / mission-splines.json / the indicators' `locator` (an old export) lacks it.
// HOST limit: trigger volumes of the base world streams are read from their cSim_Global.xsf only (the export indexed every
// cell; the retail data has two more volumes, in DownTown cells, that no challenge record or script names).
// `warnings` receives what the packer would have listed in its report (unsupported volumes, unresolved references ...).
// Throws std::runtime_error when the database lacks what every catalogue needs (no challenges bank, no main progression graph).
missions::Catalog build_retail_catalog(const assets::ChallengeDb& db, const RetailCatalogOptions& options,
                                       std::vector<std::string>* warnings = nullptr, RetailCatalogStats* stats = nullptr);

} // namespace skate3::challenge
