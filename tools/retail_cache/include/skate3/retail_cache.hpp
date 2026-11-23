// SPDX-License-Identifier: GPL-3.0-only
// ==== dev setup ==== The files the game builds ITSELF, at run time, from the player's retail game files
// (research/DEV_SETUP.md, AGENTS.md "Never convert game files": a cache the game builds from the retail files is fine).
//
// Into a cache folder (the deck viewer's default: local/cache/retail), keyed by db.big and miscload.big:
//   stock/private/stock/data/{anim,state,joystick,camera}/...  the stock animation tree: miscload.big's data/anim, data/state,
//                                                                data/joystick, data/camera members, byte for byte
//   phys_tpose.txt          the 24 PHYS_TPOSE bone records of miscload.big data/anim/OnBoard.abin
//   skater-drives.s3skel    the physical skater profile (db.big + PHYS_TPOSE; was tools/physics_attrib_dump/skater_profile)
//   skater-rig.s3rig        RIG_TPOSE globals of the 24 parts (OnBoard/OffBoard; was tools/anim_export/skater_rig_export)
//   skater-parents.s3parents
//   deck.s3deck             the deck seed (PROVISIONAL embedded constructor output, deck_seed.inc)
//   board-v4.s3deck         the board profile (db.big + the seed; was tools/physics_attrib_dump/board_profile)
//   camera.s3cam            the camera profile (db.big; was tools/physics_attrib_dump/camera_profile)
//   freeplay-roster.txt     the Free Play / Party Play character roster (db.big characters_marquee; was
//                           tools/cas/export_freeplay_roster.py -> private/menu/freeplay-roster.txt)
// Each builder writes exactly what its old offline tool wrote (byte-identical), so the existing readers are unchanged.
#pragma once
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace skate3::assets { class AttribDatabase; }

namespace skate3::retail_cache {

struct Paths {
    std::filesystem::path root;
    std::filesystem::path stock_root;       // holds private/stock/data/... (the deck viewer's --anim-assets)
    std::filesystem::path phys_tpose, skater_profile, skater_rig, skater_parents, deck_seed, board_profile, camera_profile;
    std::filesystem::path freeplay_roster;
};

// The characters a new profile starts with: the names of TU3's Unlock 0x82503C30 calls in category 1 of the unlock reset routine
// 0x825046B0..0x82504FFC (RECOVERED; tools/cas/export_freeplay_roster.py read them from the image, session notes unlock-accounting.md).
inline constexpr const char* kNewProfileCharacters[]{"cuz", "freeway", "mike", "sammy", "seb", "shingo", "slappy"};
Paths paths(const std::filesystem::path& root);

// Builds the cache from <game_big_dir>/{db.big,miscload.big} unless it is already current (a manifest of both archives'
// sizes and times and the builder version). Safe against another process building the same cache at the same time.
Paths ensure(const std::filesystem::path& game_big_dir, const std::filesystem::path& root, std::ostream& log);

// The individual builders (the old offline tools call these too).
void extract_stock_tree(const std::filesystem::path& miscload_big, const std::filesystem::path& stock_root);
std::string phys_tpose_text(std::span<const std::uint8_t> onboard_abin);
void write_skater_profile(const assets::AttribDatabase& db, const std::string& phys_tpose, const std::filesystem::path& out,
                          std::ostream* log = nullptr);
void write_skater_rig(const std::filesystem::path& stock_root, const std::string& phys_tpose, const std::filesystem::path& rig_out,
                      const std::filesystem::path& parents_out);
std::vector<std::uint8_t> deck_seed();  // S3DECK01 bytes
void write_board_profile(const assets::AttribDatabase& db, std::vector<std::uint8_t> deck_seed, const std::filesystem::path& out,
                         std::ostream* log = nullptr);
void write_camera_profile(assets::AttribDatabase& db, const std::filesystem::path& out, std::ostream* log = nullptr);
// group|recipe|label|initial|regular|collection per characters_marquee record whose parent is pro_skaters ("pro") or ip ("other"),
// with a recipe and Hash_95E4332C22316FF9 set (inherited fields resolved), sorted by recipe: what export_freeplay_roster.py wrote.
std::string freeplay_roster_text(const assets::AttribDatabase& db);

// retail-water.s3water (S3WATER1, 3248 bytes) from a mapped TU3 image at 0x82000000: the 30-frame water colour tables at
// 0x830118D8 (360 bytes) and 0x83011A40 (2880 bytes), checked by SHA-256 (was tools/prepare_retail_water.py). False when the
// image is not the recorded TU3 one.
bool write_water(std::span<const std::uint8_t> tu3_image, const std::filesystem::path& out);

} // namespace skate3::retail_cache
