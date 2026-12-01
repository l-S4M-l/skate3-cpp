// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== Create-A-Skater / DLC ==== the Create-A-Skater data the game mounts: the base data/content/createacharacter.big plus every
// installed DLC pack's .big (TU3 mounts each pack's *.big under dlcbig:, Sk8::DLC::Manager::EnumerateContent 0x825810B0 ->
// BigHandler::AddArchiveFromFile), and the part database TU3 picks from them. Evidence: side-session notes cas-dlc.md.
//
// RECOVERED (TU3): sub_8257F9B8 globs data/content/recipe/createacharacter/cas_db*.recipe over every device (base + dlcbig:),
// reads each name as cas_db_x<hash, hex>_<version> (sub_82580410 / sub_82580578), sorts by version (sub_8257F878) and loads the
// newest one (when the newer files agree on one hash; else the first) - the packs ship cumulative databases: base _000 (4595
// parts) < Danny Way _010 < After Dark _012 < Skate.Create _015 (5096 parts, a strict superset). CASSimManager::GetParts
// 0x825368A8 then skips a part whose DlcID names a version no mounted cas_db file has, or one above the loaded one (sub_825806C8).
// UnlockablesBackEnd::LoadUnlocksFromFiles 0x82505220 reads data\unlocks\*.unlock ("CATEGORY,name" lines, category from the
// 13-name table at 0x8302CC7C, id = FNV-1 of the name) and grants each from the DLC.
// The port reads the part table from the chosen binary .recipe as TU3 does (CACPartDB::Initialize 0x82DDC668, PartDb::load_recipe)
// and the models / LODs / material textures from its authored .xml twin (the format parse_cas_db reads).
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_parts.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace skate3::assets {

// The DLC root: --dlc-dir (deck viewer), else the environment variable SKATE3_DLC_DIR, else the first of these found from the
// working folder up: game_data/dlc (the playtest folder), "Skate_3_DLC_(Xenia)", "xbox modding/Skate_3_DLC_(Xenia)". A root is
// a folder of packs as Xenia installs them (<content id>/<pack>.big), a folder of .big files, or a Xenia content folder above
// them (0000000000000000/454108E6/00000002). The raw STFS packages (skate 3 data/dlc/<id>) are not read (see cas-dlc.md).
void set_dlc_root(std::filesystem::path root);
std::filesystem::path dlc_root();                                        // the root used ("" when none was found)
std::vector<std::filesystem::path> dlc_bigs_in(const std::filesystem::path& root); // its packs' .big files, path order
std::vector<std::filesystem::path> find_dlc_bigs();                      // dlc_bigs_in(dlc_root())

// UnlockablesBackEndCore categories (the .unlock file / save tuple category; table 0x8302CC7C).
enum UnlockCategory : std::uint32_t {
    unlock_locations, unlock_characters, unlock_replay, unlock_eggs, unlock_gestures, unlock_clothing, unlock_clothing_sponsor,
    unlock_skatepark_set, unlock_entitlements, unlock_worlds, unlock_challenges, unlock_movie, unlock_dlc_product, unlock_category_count
};
const char* unlock_category_name(std::uint32_t category);
// ==== replay-camera-menu ==== whether a DLC pack's data/unlocks/*.unlock grants {category, name} (LoadUnlocksFromFiles
// 0x82505220), without opening the Create-A-Skater sources. E.g. sub_82518AD0(.., "CCF0007") = the Skate.Create product
// (unlock_dlc_product, "creator0_product00000000.unlock": DLC_PRODUCT,CCF0007).
bool dlc_unlock_granted(std::span<const std::filesystem::path> dlc_bigs, std::uint32_t category, std::string_view name);

struct CasSources {
    // [0] the base createacharacter.big, then one per DLC .big (path order). A path is looked up in that order: the DLC packs
    // only add new files (part RX2s / textures under new arena ids), so the order does not pick between two copies.
    std::vector<std::shared_ptr<const BigArchive>> archives;
    struct Recipe {
        std::string name;          // e.g. cas_db_xfd1ca62f_015
        std::uint32_t hash = 0;    // fd1ca62f
        int version = 0;           // 15
        std::size_t archive = 0;   // archives[] index holding it
    };
    std::vector<Recipe> recipes;   // every cas_db*.recipe found, sorted by version (stable)
    int chosen = -1;               // recipes[] index loaded (-1 none)
    std::shared_ptr<const CasDb> db; // the chosen recipe's authored .xml (models, LODs, material textures)
    // The chosen .recipe itself, the file TU3 loads: CACPartDB::Initialize reads the part table from it (cac::PartDb::load_recipe).
    std::shared_ptr<const std::vector<std::uint8_t>> part_recipe;
    // The DLC's unlock grants (LoadUnlocksFromFiles): {category, FNV-1 name hash}, and the lines they came from.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> dlc_unlocks;
    std::vector<std::string> dlc_unlock_lines; // "<pack big>: CATEGORY,name"
    // lower-case '/' path -> {archives[] index, entry}: the first archive holding it
    std::unordered_map<std::string, std::pair<std::size_t, const BigEntry*>> index;

    int version() const { return chosen >= 0 ? recipes[static_cast<std::size_t>(chosen)].version : -1; }
    // sub_825806C8: a DlcID is owned when it is not above the loaded version and a cas_db file of that version is mounted.
    bool dlc_owned(int dlc_id) const;
    bool dlc_granted(std::uint32_t category, std::uint32_t name_hash) const;
    const BigEntry* find(std::string_view path, const BigArchive** in = nullptr) const;
    std::optional<std::vector<std::uint8_t>> read(std::string_view path) const;     // first archive holding it
    std::optional<std::vector<std::uint8_t>> read_dlc(std::string_view path) const; // DLC packs only (dlcbig:)
    std::vector<std::filesystem::path> dlc_paths() const;
};

// Opens the archives and loads the database TU3 would pick. Unreadable DLC files are skipped (logged); throws when the base
// createacharacter.big cannot be read or holds no cas_db recipe.
std::shared_ptr<const CasSources> open_cas_sources(const std::filesystem::path& createacharacter,
                                                    std::span<const std::filesystem::path> dlc_bigs);

// Process-wide sources for the viewer: the createacharacter.big the host found (set_cas_createacharacter, else found from the
// working folder: --game-data's content/, ../game_data[/content], private/game-data/content, "skate 3 data/game/data/content"
// up the tree) with find_dlc_bigs(); opened once on first use, nullptr when no createacharacter.big is found.
void set_cas_createacharacter(std::filesystem::path createacharacter);
std::filesystem::path find_createacharacter_big(const std::filesystem::path& game_data = {});
std::shared_ptr<const CasSources> cas_sources();

// ==== Create-A-Skater ==== a file of the game's data folder (the one holding big/, content/, anim/) by its path there, e.g.
// "big/db.big" (the screen's Attrib collections) or "anim/cac_edit_male.abin": under `big_dir`'s parent, the --game-data folder's
// parent (set_cas_game_data: the big/ folder; the first one set wins), the folder of the createacharacter.big in use, the playtest's
// private/game-data, ../game_data[/data], ../data, then "skate 3 data/game/data" up from the working folder. "" when none has it.
void set_cas_game_data(std::filesystem::path big_dir);
std::filesystem::path find_cas_game_file(std::string_view relative, const std::filesystem::path& big_dir = {});

} // namespace skate3::assets
