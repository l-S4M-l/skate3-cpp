// SPDX-License-Identifier: GPL-3.0-only
// ==== saves ==== memcard_save round trips over real SKATER.P files (args: folders searched recursively). Every file must decode,
// encode back to its exact bytes, and survive a field edit (encode, decode, compare). Folders that do not exist are skipped.
// Xbox STFS packages (ALIAS_SKATER) are unwrapped first; other Skate 3 Xbox packages (SPARK_SKATER, RMCDEL) list their files.
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/content_save.hpp"
#include "skate3/assets/create_skater.hpp"
#include "skate3/assets/memcard_save.hpp"
#include "skate3/assets/park.hpp"
#include "skate3/assets/native_challenge_status_save.hpp"
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/assets/profile_save.hpp"
#include "skate3/assets/save_cac.hpp"
#include "skate3/assets/save_cac_recipe.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/save_components.hpp"
#include "skate3/assets/save_hooks.hpp"
#include "skate3/assets/stfs_package.hpp"
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

using namespace skate3::assets;

namespace {
const MemcardChunk* find_leaf(const MemcardChunk& c, std::uint32_t tag) {
    if (!c.group()) return c.tag == tag ? &c : nullptr;
    for (const auto& child : c.children)
        if (const auto* f = find_leaf(child, tag)) return f;
    return nullptr;
}
// decode then encode gives the leaf's exact tuples. A leaf the codec rejects (another game build's layout, e.g. the modded PS3
// EBOOTs' Settings with one more field) is a variant: noted, kept raw by the port, not a failure.
std::size_t g_variants = 0;
std::string g_file;
template <class D, class E> void check_codec(const MemcardSave& save, std::uint32_t tag, const char* name, D decode, E encode) {
    const auto* leaf = find_leaf(save.root, tag);
    if (!leaf) return;
    auto copy = *leaf;
    try {
        encode(decode(*leaf), copy);
    } catch (const std::exception& e) {
        ++g_variants;
        std::printf("variant %s in %s: %s\n", name, g_file.c_str(), e.what());
        return;
    }
    if (copy.tuples == leaf->tuples) return;
    std::string where;
    for (std::size_t i = 0; i < std::max(copy.tuples.size(), leaf->tuples.size()); ++i) {
        if (i < copy.tuples.size() && i < leaf->tuples.size() && copy.tuples[i] == leaf->tuples[i]) continue;
        where = "tuple " + std::to_string(i);
        if (i < copy.tuples.size() && i < leaf->tuples.size()) {
            const auto& a = leaf->tuples[i];
            const auto& b = copy.tuples[i];
            std::size_t k = 0;
            while (k < a.size() && k < b.size() && a[k] == b[k]) ++k;
            where += " byte " + std::to_string(k) + " of " + std::to_string(a.size()) + " (re-encoded " + std::to_string(b.size()) + "):";
            for (const auto* v : {&a, &b}) {
                where += ' ';
                for (std::size_t j = k >= 8 ? k - 8 : 0; j < std::min(v->size(), k + 8); ++j) {
                    char hx[4];
                    std::snprintf(hx, sizeof hx, "%02x", (*v)[j]);
                    where += hx;
                }
            }
        } else where += " count " + std::to_string(leaf->tuples.size()) + " vs " + std::to_string(copy.tuples.size());
        break;
    }
    throw std::runtime_error(std::string(name) + " codec does not re-encode its leaf: " + where);
}
std::size_t g_skaters = 0, g_raw_skaters = 0, g_mapped = 0, g_parts = 0, g_parts_found = 0, g_shared_flags = 0, g_school = 0;
const cac::PartDb* g_parts_db = nullptr;
const cac::AttribDb* g_attrib = nullptr;
// The recipe rebuilt from the record's parts equals the game's own (hints from the record's recipe, as Finish does).
const CasDb* g_recipe_db = nullptr;
std::size_t g_recipes = 0, g_recipes_same = 0, g_recipes_unresolved = 0, g_recipes_clean = 0, g_recipes_clean_same = 0;
void check_recipe(const CacRecordData& d) {
    if (!g_recipe_db || !d.unparsed.empty() || d.recipe.empty()) return;
    ++g_recipes;
    const bool clean = g_file.find("THE NEW WEBSITE") != std::string::npos; // the PS3 profiles: game-written, never hand edited
    g_recipes_clean += clean ? 1 : 0;
    const auto built = build_cac_recipe(d, *g_recipe_db, cac_recipe_hints(d.recipe, *g_recipe_db));
    if (!built) { ++g_recipes_unresolved; if (clean) throw std::runtime_error("recipe: a part is missing from the cas_db"); return; }
    if (*built == d.recipe) { ++g_recipes_same; g_recipes_clean_same += clean ? 1 : 0; return; }
    if (clean) {
        std::size_t k = 0;
        while (k < built->size() && k < d.recipe.size() && (*built)[k] == d.recipe[k]) ++k;
        throw std::runtime_error("recipe: rebuilt recipe differs at byte " + std::to_string(k) + " of " + std::to_string(d.recipe.size()));
    }
}

// The editor's Record: an unedited round trip writes the record back byte for byte; an edit lands where it should.
// ==== DLC ==== also with the part database built from the --cas-db (the DLC cas_db: saved skaters wearing DLC items map too).
const cac::PartDb* g_dlc_parts_db = nullptr;
std::size_t g_dlc_mapped = 0, g_dlc_parts_found = 0;
void check_record_mapping_with(const CacRecordData& d, const cac::PartDb& db, std::size_t& mapped, std::size_t* parts, std::size_t& found) {
    const auto r = cac::record_from_save(d, db, *g_attrib);
    for (std::size_t s = 0; s < r.installed.size(); ++s)
        if (d.installed[s].valid()) { if (parts) ++*parts; found += r.installed[s] >= 0 ? 1 : 0; }
    auto copy = d;
    if (cac::record_to_save(r, copy, db, *g_attrib)) throw std::runtime_error("record mapping: an unedited record reports a new look");
    if (encode_cac_record(copy) != encode_cac_record(d)) throw std::runtime_error("record mapping: an unedited record does not write back unchanged");
    auto edited = r;
    edited.truck = 0.25f;
    edited.morphs[3] += 0.01f;
    edited.colours[11] = edited.colours[1]; // the board takes the hair colour (any palette entry)
    if (!cac::record_to_save(edited, copy, db, *g_attrib)) throw std::runtime_error("record mapping: a morph edit is not a new look");
    const auto back = cac::record_from_save(copy, db, *g_attrib);
    if (back.truck != 0.25f || back.morphs[3] != edited.morphs[3] || back.colours[11] != edited.colours[11])
        throw std::runtime_error("record mapping: an edit did not land");
    ++mapped;
}
void check_record_mapping(const CacRecordData& d) {
    if (!g_parts_db || !d.unparsed.empty()) return;
    check_record_mapping_with(d, *g_parts_db, g_mapped, &g_parts, g_parts_found);
    if (g_dlc_parts_db) check_record_mapping_with(d, *g_dlc_parts_db, g_dlc_mapped, nullptr, g_dlc_parts_found);
}
void check_typed_components(MemcardSave& save) {
    check_codec(save, kSaveSettingsTag, "settings", decode_save_settings, encode_save_settings);
    check_codec(save, kSaveProfileDataTag, "profile data", decode_save_profile_data, encode_save_profile_data);
    check_codec(save, kSaveMusicPlayerTag, "music player", decode_save_music_player, encode_save_music_player);
    check_codec(save, kSaveGodHandTag, "god hand", decode_save_god_hand, encode_save_god_hand);
    check_codec(save, kSaveOnlineTag, "online", decode_save_online, encode_save_online);
    check_codec(save, kSaveStatsTag, "stats", decode_save_stats, encode_save_stats);
    check_codec(save, kSaveDynamicObjectsTag, "dynamic objects", decode_save_dynamic_objects, encode_save_dynamic_objects);
    check_codec(save, kSaveChallengeHullsTag, "challenge hulls", decode_save_challenge_hulls, encode_save_challenge_hulls);
    check_codec(save, kSaveChallengeDiscoveryTag, "challenge discovery", decode_save_challenge_discovery, encode_save_challenge_discovery);
    check_codec(save, kCacTag, "CAC", decode_cac_backend, encode_cac_backend);
    check_codec(save, kSaveObservatoryActionsTag, "observatory actions", decode_save_observatory_actions, encode_save_observatory_actions);
    check_codec(save, kSaveRewardDataTag, "reward data", decode_save_reward_data, encode_save_reward_data);
    check_codec(save, kSaveSharedVarsTag, "shared vars", decode_save_shared_vars, encode_save_shared_vars);
    check_codec(save, kSaveTeamDataTag, "team data", decode_save_team_data, encode_save_team_data);
    check_codec(save, kSaveTeamBrandTag, "team brand", decode_save_team_brand, encode_save_team_brand);
    check_codec(save, kSaveRewardTrackerTag, "reward tracker", decode_save_reward_tracker, encode_save_reward_tracker);
    check_codec(save, kSavePlayerTimeTag, "player time", decode_save_player_time, encode_save_player_time);
    check_codec(save, kSaveProgressionLocationTag, "progression location", decode_save_progression_location, encode_save_progression_location);
    // the Lua SharedVars table parses, and a flag edit lands in place
    if (const auto* leaf = find_leaf(save.root, kSaveSharedVarsTag)) {
        auto vars = decode_save_shared_vars(*leaf);
        const auto flags = vars.flags();
        g_shared_flags += flags.size();
        for (const auto& [name, value] : flags) g_school += name == "CompletedBasicSchool" ? 1 : 0;
        if (!flags.empty()) {
            const auto size = vars.table.size();
            vars.set_flag(flags[0].first, !flags[0].second);
            if (vars.table.size() != size || vars.flag(flags[0].first) != !flags[0].second) throw std::runtime_error("shared vars: flag edit");
            vars.set_flag("PortTestFlag", true);
            if (vars.flag("PortTestFlag") != true || vars.flags().size() != flags.size() + 1) throw std::runtime_error("shared vars: flag append");
        }
    }
    // the file's groups are the registry, in order, after the version group
    const auto& top = save.root.children;
    if (top.size() != kSaveRegistry.size() + 1 || top[0].children.empty() || top[0].children[0].tag != kSaveVersionTag)
        throw std::runtime_error("top-level groups are not the version group + the registry");
    for (std::size_t i = 0; i < kSaveRegistry.size(); ++i)
        if (top[i + 1].tag != kSaveRegistry[i]) throw std::runtime_error("group " + std::to_string(i) + " out of registry order");
    // the skaters: every record parses, and an edit of slot 0 survives a full save round trip
    if (const auto* leaf = find_leaf(save.root, kCacTag)) {
        auto cac = decode_cac_backend(*leaf);
        for (const auto& r : cac.records)
            if (r) { ++g_skaters; g_raw_skaters += r->unparsed.empty() ? 0 : 1; check_record_mapping(*r); check_recipe(*r); }
        if (cac.records[0] && cac.records[0]->unparsed.empty()) {
            cac.records[0]->truck = 0.123f;
            cac.records[0]->custom.morphs.at(5) = 0.321f;
            auto* writable = const_cast<MemcardChunk*>(leaf);
            const auto original = *writable;
            encode_cac_backend(cac, *writable);
            const auto back = decode_memcard_save(encode_memcard_save(save));
            const auto again = decode_cac_backend(*find_leaf(back.root, kCacTag));
            *writable = original;
            if (!again.records[0] || again.records[0]->truck != 0.123f || again.records[0]->custom.morphs.at(5) != 0.321f)
                throw std::runtime_error("CAC slot 0 edit did not survive");
        }
    }
}
// A profile written from scratch has the layout the game's loader requires and its components land in loader order.
void check_skeleton() {
    auto save = make_profile_skeleton();
    const auto again = decode_memcard_save(encode_memcard_save(save));
    if (again.root.children.size() != kSaveRegistry.size() + 1) throw std::runtime_error("skeleton: wrong group count");
    ProfileSave profile;
    profile.ensure_component(0x710A6B95u, 0xCF5EA754u, 3);
    profile.ensure_component(0x710A6B95u, 0x3EBBFCEBu, 0); // goes before the challenge status (table order)
    profile.ensure_component(0xE9F3BBB9u, kSaveMusicPlayerTag, 3);
    profile.ensure_component(0xE9F3BBB9u, kSaveSettingsTag, 13);
    profile.ensure_component(0xA87DCAF2u, 0xDC90B828u, 1); // the unlocks group, not the version group
    const auto& top = profile.save().root.children;
    if (top[0].children.size() != 1 || top[1].children.size() != 1 || top[1].children[0].tag != 0xDC90B828u)
        throw std::runtime_error("skeleton: unlocks landed in the version group");
    const auto* career = profile.group(0x710A6B95u);
    if (!career || career->children.size() != 2 || career->children[0].tag != 0x3EBBFCEBu) throw std::runtime_error("skeleton: career leaf order");
    const auto* prof = profile.group(0xE9F3BBB9u);
    if (!prof || prof->children.size() != 2 || prof->children[0].tag != kSaveSettingsTag) throw std::runtime_error("skeleton: profile leaf order");
    SaveSettings fresh;
    encode_save_settings(fresh, *const_cast<MemcardChunk*>(&prof->children[0]));
    if (prof->children[0].tuples.size() != 30) throw std::runtime_error("skeleton: settings v13 is not 30 tuples");
    (void)decode_memcard_save(encode_memcard_save(profile.save()));
    // a save with only some groups (the layout an older port wrote) is put back in registry order on open
    {
        auto partial = make_memcard_save(0);
        auto& unlocks = partial.root.children.emplace_back();
        unlocks.tag = 0xA87DCAF2u;
        unlocks.flags = {1, 0, 0, 0};
        auto& u = unlocks.children.emplace_back();
        u.tag = 0xDC90B828u;
        u.version = 1;
        u.tuples = {{0, 0, 0, 0}};
        const auto dir = std::filesystem::temp_directory_path() / "skate3_profile_layout_test";
        std::filesystem::create_directories(dir);
        write_memcard_save(dir / "SKATER.P", partial);
        ProfileSave repaired;
        repaired.open(dir);
        const auto& groups = repaired.save().root.children;
        std::filesystem::remove_all(dir);
        if (groups.size() != kSaveRegistry.size() + 1 || groups[0].children.empty() || groups[0].children[0].tag != kSaveVersionTag ||
            groups[1].children.size() != 1 || groups[1].children[0].tag != 0xDC90B828u)
            throw std::runtime_error("skeleton: a partial save was not laid out in registry order");
    }
    // the startup flow's answers land in their TU3 fields and read back
    {
        ProfileSave startup;
        const auto none = save_hooks::read_startup_profile(startup);
        if (!none.new_profile || none.difficulty != 1 || none.camera_height != 0) throw std::runtime_error("startup: wrong defaults");
        save_hooks::StartupProfile p;
        p.new_profile = false;
        p.difficulty = 0;
        p.camera_height = 1;
        p.player_name = "Port Player";
        p.team_name = "Port Team";
        p.team_logo = attrib_hash64("logo_monkey");
        save_hooks::write_startup_profile(p, startup);
        const auto back = save_hooks::read_startup_profile(startup);
        if (back.new_profile || back.difficulty != 0 || back.camera_height != 1 || back.player_name != "Port Player" ||
            back.team_name != "Port Team" || back.team_logo != p.team_logo || !startup.dirty())
            throw std::runtime_error("startup: answers did not read back");
        const auto& profile_leaves = startup.group(0xE9F3BBB9u)->children;
        if (profile_leaves.size() != 2 || profile_leaves[0].tag != kSaveSettingsTag || profile_leaves[1].tag != kSaveProfileDataTag)
            throw std::runtime_error("startup: profile leaves not in loader order");
        (void)decode_memcard_save(encode_memcard_save(startup.save()));
    }
    // a list that has grown since it was read is written whole
    {
        MemcardChunk leaf;
        encode_save_challenge_discovery({}, leaf);
        auto spots = decode_save_challenge_discovery(leaf);
        spots.entries.emplace_back(0x1234u, 1u);
        encode_save_challenge_discovery(spots, leaf);
        if (decode_save_challenge_discovery(leaf).entries != spots.entries) throw std::runtime_error("a grown list lost its new entry");
    }
    // a skater made in the port (no recipe) keeps its slot
    CacBackEndData cac;
    cac.records[0] = CacRecordData::fresh(true);
    MemcardChunk leaf;
    encode_cac_backend(cac, leaf);
    const auto back = decode_cac_backend(leaf);
    if (!back.records[0] || back.records[1] || encode_cac_record(*back.records[0]) != encode_cac_record(*cac.records[0]))
        throw std::runtime_error("skeleton: fresh CAC record did not round trip");
}
// A content container (parks, replays, photos): every payload's CRC, the park bodies parse to their block hash, the replay
// preambles reach their version string, the photo bodies hold JPEGs.
std::size_t g_parks = 0, g_replays = 0, g_photos = 0;
std::size_t g_park_max_pieces = 0, g_park_reordered = 0, g_park_ghosts = 0; // the load -> save order (park_terrain_hash_order)
void check_content(const std::filesystem::path& path, ContentKind kind) {
    const auto c = ContentContainer::open(path, kind);
    if (c.ids.empty()) return;
    for (std::size_t i = 0; i < c.ids.size(); ++i) {
        const auto id = c.ids[i];
        const auto h = c.read(id, 'H');
        if (!content_crc_ok(h)) throw std::runtime_error("item " + std::to_string(id) + ": .H CRC");
        const auto thumb = content_thumbnail(h);
        if (thumb.size() < 2 || thumb[0] != 0xFF || thumb[1] != 0xD8) throw std::runtime_error("item " + std::to_string(id) + ": no JPEG thumbnail");
        const auto b = c.read(id, 'B');
        if (!content_crc_ok(b, kind == ContentKind::replay ? 5000 : 0)) throw std::runtime_error("item " + std::to_string(id) + ": .B CRC");
        if (kind == ContentKind::park) {
            const auto park = parse_saved_park(b);
            const auto info = read_saved_park_info(c.record(i));
            if (info.file_id != id || park_block_hash(park.block) != info.block_hash) throw std::runtime_error("park " + std::to_string(id) + ": DDATA does not match the body");
            // The writer (sub_825129D0 layout) gives back the saved block, apart from the unused tails of blocks A and B (heap
            // bytes in TU3, zero here); blocks C / D (rebuilt from the pieces) must come out in the saved order.
            const auto rebuilt = build_park_block(park);
            if (rebuilt.size() != park.block.size()) throw std::runtime_error("park " + std::to_string(id) + ": rebuilt block size differs");
            const auto be = [&](std::size_t at) { return std::uint32_t(park.block[at]) << 24 | std::uint32_t(park.block[at + 1]) << 16 | std::uint32_t(park.block[at + 2]) << 8 | park.block[at + 3]; };
            const std::size_t a_at = 28, a_used = 8 + 48 * park.terrain.size(), b_at = a_at + be(4), b_used = 8 + 40 * park.objects.size();
            for (std::size_t k = 0; k < rebuilt.size(); ++k) {
                const bool tail = (k >= a_at + a_used && k < b_at) || (k >= b_at + b_used && k < b_at + be(8));
                if (!tail && rebuilt[k] != park.block[k])
                    throw std::runtime_error("park " + std::to_string(id) + ": rebuilt block differs at byte " + std::to_string(k));
            }
            if (parse_saved_park(build_park_body(park)).block != rebuilt) throw std::runtime_error("park " + std::to_string(id) + ": body round trip");
            // The version-aware block reader agrees with the save reader, and the editor's park state gives the pieces back.
            const auto again = parse_park_block(park.block);
            if (again.terrain.size() != park.terrain.size() || again.objects.size() != park.objects.size() || again.teleporters != park.teleporters ||
                std::memcmp(again.start_matrix.data(), park.start_matrix.data(), sizeof park.start_matrix) != 0 || again.unlock_hashes != park.unlock_hashes || again.dlc_codes != park.dlc_codes)
                throw std::runtime_error("park " + std::to_string(id) + ": parse_park_block differs from parse_saved_park");
            // Loaded with keys 1..N in record order, saved in TU3's terrain hash order (82867F48): the stored order when N < 709.
            const auto state = ParkState::from_saved(park);
            const auto back = state.to_saved({});
            std::vector<std::size_t> live;
            for (std::size_t k = 0; k < park.terrain.size(); ++k) if (static_cast<std::uint32_t>(park.terrain[k].asset) != 0) live.push_back(k);
            const auto order = park_terrain_hash_order(state.pieces);
            if (back.terrain.size() != live.size()) throw std::runtime_error("park " + std::to_string(id) + ": park state piece count differs");
            g_park_max_pieces = std::max(g_park_max_pieces, live.size());
            g_park_ghosts += park.terrain.size() - live.size();
            for (std::size_t j = 0; j < order.size(); ++j) {
                if (order[j] != j) ++g_park_reordered;
                const auto& t = park.terrain[live[order[j]]];
                const auto& b2 = back.terrain[j];
                if (b2.asset != t.asset || b2.position != t.position || b2.tint != t.tint)
                    throw std::runtime_error("park " + std::to_string(id) + ": park state piece differs");
                float same = 0.f, flip = 0.f;
                for (std::size_t q = 0; q < 4; ++q) { same = std::max(same, std::fabs(b2.rotation[q] - t.rotation[q])); flip = std::max(flip, std::fabs(b2.rotation[q] + t.rotation[q])); }
                if (std::min(same, flip) > 2e-4f) throw std::runtime_error("park " + std::to_string(id) + ": quaternion round trip " + std::to_string(std::min(same, flip)));
            }
            ++g_parks;
        } else if (kind == ContentKind::replay) {
            const auto header = parse_replay_header(b);
            if (read_replay_info(c.record(i)).file_id != id) throw std::runtime_error("replay " + std::to_string(id) + ": DDATA id");
            if (b.size() > header.stream_at + 4 && (b[header.stream_at] | b[header.stream_at + 1] | b[header.stream_at + 2]) != 0)
                throw std::runtime_error("replay " + std::to_string(id) + ": the frame stream does not start with its version word");
            ++g_replays;
        } else {
            const auto photo = parse_photo_body(kind, b);
            if (photo.jpeg.size() < 2 || photo.jpeg[0] != 0xFF || photo.jpeg[1] != 0xD8) throw std::runtime_error("photo " + std::to_string(id) + ": no JPEG");
            ++g_photos;
        }
    }
    if (!c.ddata.empty() && !content_crc_ok(c.ddata)) throw std::runtime_error("DDATA CRC");
}

// Edit Skater's load / Finish through a profile folder (CasSession): from a real save, and from no save at all.
// The session's part database is the --cas-db as CasSession::sources (the viewer's path: the game's cas_db; the converted
// parts.txt is no longer read), its Attrib collections the game's db.big (--db-big, else assets::find_cas_game_file).
// dlc: also check that the part database is the --cas-db's own rows.
std::filesystem::path g_db_big;
void check_cas_session(const std::filesystem::path& cas_dir, const std::vector<std::uint8_t>* real_save, bool dlc = false) {
    if (!g_recipe_db) throw std::runtime_error("cas session: no --cas-db (the session reads the game's part database)");
    auto sources = std::make_shared<CasSources>();
    sources->db = std::shared_ptr<const CasDb>(g_recipe_db, [](const CasDb*) {});
    sources->recipes.push_back({"cas_db", 0, 0, 0});
    sources->chosen = 0;
    const auto dir = std::filesystem::temp_directory_path() / "skate3_cas_session_test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    if (real_save) std::ofstream(dir / "SKATER.P", std::ios::binary).write(reinterpret_cast<const char*>(real_save->data()), static_cast<std::streamsize>(real_save->size()));
    cac::Record edited, closet_other;
    {
        ProfileSave profile;
        profile.open(dir);
        CasSession s;
        s.data_dir = cas_dir;
        s.record_path = dir / "record.txt";
        s.db_big = g_db_big;
        s.profile = &profile;
        if (g_recipe_db) s.recipe_db = std::shared_ptr<const CasDb>(g_recipe_db, [](const CasDb*) {}); // Finish rebuilds the recipe
        s.sources = sources;
        if (!s.ensure_loaded()) throw std::runtime_error("cas session: no part database");
        if (dlc && s.parts.parts.size() != g_dlc_parts_db->parts.size()) throw std::runtime_error("cas session: the part database is not the --cas-db's");
        if (real_save && !s.from_save) throw std::runtime_error("cas session: the save's skater was not read");
        s.record.truck = 0.375f;
        s.record.morphs[2] = 0.125f;
        s.record.style = 1;
        edited = s.record;
        { // ==== closet ==== (user 2026-12-10: a gender switch "sometimes resets the skater completely") the other gender's outfit,
          // here the edited outfit marked the other gender with a recoloured top (the file round trip, not a dressed skater), is
          // written beside the record and read back by the next session
            auto other = edited;
            other.male = !edited.male;
            other.colours[9] = "#3A7F21";
            s.closet[other.male ? 0 : 1] = other;
            s.closet[edited.male ? 0 : 1] = edited; // (the worn gender's entry is the record: no file)
            closet_other = other;
        }
        s.save_record();
        if (!std::filesystem::exists(s.closet_file(!edited.male)) || std::filesystem::exists(s.closet_file(edited.male)))
            throw std::runtime_error("closet: Finish wrote the wrong closet files");
    }
    ProfileSave again;
    again.open(dir);
    if (!again.from_file()) throw std::runtime_error("cas session: Finish wrote no SKATER.P");
    const auto again_bytes = encode_memcard_save(again.save());
    (void)decode_memcard_save(again_bytes); // CRCs and tree valid
    CasSession s2;
    s2.data_dir = cas_dir;
    s2.db_big = g_db_big;
    s2.record_path = dir / "missing.txt"; // the record must come from SKATER.P
    s2.profile = &again;
    s2.sources = sources;
    if (!s2.ensure_loaded() || !s2.from_save) throw std::runtime_error("cas session: the written skater was not read back");
    const auto& r = s2.record;
    if (r.truck != edited.truck || r.morphs[2] != edited.morphs[2] || r.style != edited.style || r.installed != edited.installed ||
        r.colours != edited.colours || r.male != edited.male || r.stamps != edited.stamps || r.placements != edited.placements)
        throw std::runtime_error("cas session: the skater read back differs from the one saved");
    { // ==== closet ==== the other gender's outfit came back beside it (the record path's folder: s2's missing.txt is in it too)
        const auto& back = s2.closet[closet_other.male ? 0 : 1];
        if (!back || back->male != closet_other.male || back->installed != closet_other.installed || back->colours[9] != "#3A7F21")
            throw std::runtime_error("closet: the other gender's outfit was not read back");
        if (s2.closet[r.male ? 0 : 1]) throw std::runtime_error("closet: the worn gender has a closet entry after loading");
        std::printf("closet: the %s outfit kept beside the record and read back\n", closet_other.male ? "male" : "female");
    }
    if (again.save().root.children.size() != kSaveRegistry.size() + 1) throw std::runtime_error("cas session: the written save lost its group layout");
    if (g_recipe_db && real_save) { // the edited skater's recipe is the one its parts give (what the game will render)
        const auto skaters = again.skaters();
        const auto& slot = *skaters->records[0];
        const auto expected = build_cac_recipe(slot, *g_recipe_db, cac_recipe_hints(slot.recipe, *g_recipe_db));
        if (slot.recipe.empty()) throw std::runtime_error("cas session: Finish left no recipe");
        if (expected && *expected != slot.recipe) {
            std::size_t k = 0;
            while (k < expected->size() && k < slot.recipe.size() && (*expected)[k] == slot.recipe[k]) ++k;
            throw std::runtime_error("cas session: the saved recipe is not the one its parts give (byte " + std::to_string(k) + ", sizes " +
                                     std::to_string(slot.recipe.size()) + " / " + std::to_string(expected->size()) + ")");
        }
        if (!cac_record_valid(slot)) throw std::runtime_error("cas session: the saved skater is not valid for the game");
    }
    { // ==== closet ==== (user 2026-12-14: "it still fully resets your skater if you haven't been on the other gender for awhile")
      // an emptied in-memory closet (Customize Teammate's) and a save: the other gender's file stays and is read back
        const bool other = !s2.record.male;
        s2.closet = {};
        s2.save_record();
        if (!std::filesystem::exists(s2.closet_file(other))) throw std::runtime_error("closet: a save with an empty closet removed the other gender's outfit");
        if (!s2.load_closet() || !s2.closet[other ? 0 : 1] || s2.closet[other ? 0 : 1]->colours[9] != "#3A7F21")
            throw std::runtime_error("closet: the kept outfit was not read back into an empty entry");
        std::printf("closet: kept through an emptied closet and a save\n");
    }
    std::filesystem::remove_all(dir);
}
} // namespace

static int run(int argc, char** argv) {
    std::size_t files = 0, failures = 0, packages = 0;
    try { check_skeleton(); } catch (const std::exception& e) { ++failures; std::printf("FAIL skeleton: %s\n", e.what()); }
    cac::PartDb parts;
    cac::AttribDb attrib;
    std::filesystem::path cas_dir;
    for (int a = 1; a + 1 < argc; ++a)
        if (std::string(argv[a]) == "--cas") { // private/menu/cas: also check the editor Record mapping on every record
            if (parts.load(std::filesystem::path(argv[a + 1]) / "parts.txt") && attrib.load(std::filesystem::path(argv[a + 1]) / "attrib.txt")) {
                g_parts_db = &parts;
                g_attrib = &attrib;
                cas_dir = argv[a + 1];
            } else std::printf("skip the Record mapping (no parts.txt / attrib.txt in %s)\n", argv[a + 1]);
            argv[a][0] = argv[a + 1][0] = '\0';
        }
    for (int a = 1; a + 1 < argc; ++a)
        if (argv[a][0] && std::string(argv[a]) == "--db-big") { // the game's db.big: the CasSession check's Attrib collections
            g_db_big = argv[a + 1];
            argv[a][0] = argv[a + 1][0] = '\0';
        }
    std::optional<CasDb> recipe_db;
    for (int a = 1; a + 1 < argc; ++a)
        if (argv[a][0] && std::string(argv[a]) == "--cas-db") { // a cas_db_*.xml: check the recipe rebuild on every record
            std::ifstream in(argv[a + 1], std::ios::binary);
            const std::string xml{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            if (!xml.empty()) { recipe_db = parse_cas_db(xml); g_recipe_db = &*recipe_db; }
            else std::printf("skip the recipe rebuild (no %s)\n", argv[a + 1]);
            argv[a][0] = argv[a + 1][0] = '\0';
        }
    cac::PartDb dlc_parts; // ==== DLC ==== the Record mapping again over the --cas-db's own part rows (cas_sources.hpp)
    if (g_parts_db && g_recipe_db && dlc_parts.load(*g_recipe_db)) g_dlc_parts_db = &dlc_parts;
    std::vector<std::uint8_t> first_save; // the first real save found, for the CasSession check
    for (int a = 1; a < argc; ++a) {
        if (!argv[a][0]) continue;
        std::error_code ec;
        if (!std::filesystem::is_directory(argv[a], ec)) { std::printf("skip %s (not a folder)\n", argv[a]); continue; }
        std::vector<std::filesystem::path> found, listed, pending{argv[a]};
        std::vector<std::pair<std::filesystem::path, ContentKind>> contents;
        while (!pending.empty()) { // a walk that steps over unreadable or over-long entries instead of stopping
            const auto dir = pending.back();
            pending.pop_back();
            std::error_code walk;
            for (std::filesystem::directory_iterator it(dir, walk), end; !walk && it != end; it.increment(walk)) {
                std::error_code type;
                const auto u8 = it->path().filename().u8string(); // string() throws on names outside the code page
                const auto content = content_kind_of(std::string_view(reinterpret_cast<const char*>(u8.data()), u8.size()));
                if (it->is_directory(type)) {
                    pending.push_back(it->path());
                    if (content) contents.emplace_back(it->path(), *content); // a PS3 BLUS30464-<NAME> folder
                } else if (content) contents.emplace_back(it->path(), *content); // an Xbox package
                else if (const auto n = it->path().filename(); n == "SKATER.P" || n == "ALIAS_SKATER") found.push_back(it->path());
                else if (n == "SPARK_SKATER" || n == "RMCDEL") listed.push_back(it->path());
            }
        }
        for (const auto& path : found) {
            const std::filesystem::directory_entry entry(path);
            ++files;
            std::ifstream in(entry.path(), std::ios::binary);
            std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            if (StfsPackage::looks_like(bytes)) try { bytes = unwrap_xbox_save(std::move(bytes)); ++packages; }
                catch (const std::exception& e) { ++failures; std::printf("FAIL %s: %s\n", entry.path().string().c_str(), e.what()); continue; }
            if (bytes.size() != kMemcardPayloadSize && bytes.size() != kMemcardPayloadSize + kMemcardWrapperSize) {
                std::printf("skip %s (%zu bytes: not a Skate 3 profile, e.g. Skate 2's)\n", entry.path().string().c_str(), bytes.size());
                --files;
                continue;
            }
            try {
                auto save = decode_memcard_save(bytes);
                if (encode_memcard_save(save) != bytes) throw std::runtime_error("re-encoded bytes differ");
                // the typed codecs written before the container agree with it, field for field
                if (const auto* u = save.find(0xDC90B828u)) {
                    const auto back = decode_memcard_chunk(encode_native_unlock_chunk(decode_native_unlock_chunk(encode_memcard_chunk(*u))));
                    if (back.tuples != u->tuples || back.tail != u->tail || back.version != u->version) throw std::runtime_error("unlock codec disagrees");
                }
                if (const auto* c = save.find(0xCF5EA754u)) {
                    const auto back = decode_memcard_chunk(encode_native_challenge_status_chunk(decode_native_challenge_status_chunk(encode_memcard_chunk(*c))));
                    if (back.tuples != c->tuples || back.tail != c->tail || back.version != c->version) throw std::runtime_error("challenge status codec disagrees");
                }
                g_file = entry.path().string();
                check_typed_components(save);
                if (first_save.empty() && find_leaf(save.root, kCacTag)) first_save = bytes;
                // an edit survives: the first 4-byte field of the first leaf with one
                for (auto* chunk : {save.find(0x2F201190u), save.find(0xBDF5EEA4u)}) {
                    if (!chunk || chunk->group() || chunk->tuples.empty() || chunk->tuples[0].size() != 4) continue;
                    chunk->tuples[0][3] ^= 0x5A;
                    const auto edited = encode_memcard_save(save);
                    const auto back = decode_memcard_save(edited);
                    const auto* again = back.find(chunk->tag);
                    if (!again || again->tuples != chunk->tuples) throw std::runtime_error("edited field did not survive");
                    break;
                }
            } catch (const std::exception& e) {
                ++failures;
                std::printf("FAIL %s: %s\n", entry.path().string().c_str(), e.what());
            }
        }
        for (const auto& [path, kind] : contents) {
            std::error_code type;
            if (!std::filesystem::is_directory(path, type)) { // an Xbox package: only an STFS file counts
                std::ifstream in(path, std::ios::binary);
                const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
                if (!StfsPackage::looks_like(bytes)) continue;
                ++packages;
            } else if (!std::filesystem::exists(path / "INDEX", type)) continue;
            try { check_content(path, kind); }
            catch (const std::exception& e) { ++failures; std::printf("FAIL %s: %s\n", path.string().c_str(), e.what()); }
        }
        for (const auto& path : listed) {
            std::ifstream in(path, std::ios::binary);
            std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
            if (!StfsPackage::looks_like(bytes)) continue;
            try {
                const StfsPackage package(std::move(bytes));
                std::printf("package %s:", path.filename().string().c_str());
                for (const auto& f : package.files()) {
                    if (f.folder) continue;
                    std::printf(" %s(%u)", f.name.c_str(), f.size);
                    (void)package.read(f); // every file must read within its blocks
                }
                std::printf("\n");
                ++packages;
            } catch (const std::exception& e) {
                ++failures;
                std::printf("FAIL %s: %s\n", path.string().c_str(), e.what());
            }
        }
    }
    if (!cas_dir.empty() && !g_recipe_db) std::printf("skip the cas session check (no --cas-db: the session reads the game's part database)\n");
    if (!cas_dir.empty() && g_recipe_db) {
        try { check_cas_session(cas_dir, nullptr); std::printf("cas session: Finish into a new SKATER.P and back: ok\n"); }
        catch (const std::exception& e) { ++failures; std::printf("FAIL cas session (no save): %s\n", e.what()); }
        if (!first_save.empty()) try { check_cas_session(cas_dir, &first_save); std::printf("cas session: a real save's skater edited, saved and read back: ok\n"); }
        catch (const std::exception& e) { ++failures; std::printf("FAIL cas session (real save): %s\n", e.what()); }
        if (g_dlc_parts_db && !first_save.empty()) try {
            check_cas_session(cas_dir, &first_save, true);
            std::printf("cas session with the --cas-db as its part database (the DLC path): a real save's skater edited, saved and read back: ok\n");
        } catch (const std::exception& e) { ++failures; std::printf("FAIL cas session (DLC part database): %s\n", e.what()); }
    }
    std::printf("memcard_save: %zu SKATER.P files (%zu Xbox packages), %zu skater records (%zu kept raw), %zu variant leaves, %zu failures\n",
                files, packages, g_skaters, g_raw_skaters, g_variants, failures);
    std::printf("shared vars: %zu progression flags read (CompletedBasicSchool in %zu saves)\n", g_shared_flags, g_school);
    std::printf("content saves: %zu parks, %zu replays, %zu photos checked\n", g_parks, g_replays, g_photos);
    if (g_parks)
        std::printf("park order: load (keys 1..N) -> save (terrain hash walk) checked; largest park %zu pieces, %zu pieces moved by the walk, %zu ghost records\n",
                    g_park_max_pieces, g_park_reordered, g_park_ghosts);
    if (g_recipe_db)
        std::printf("recipe rebuild: %zu of %zu recipes byte-identical (PS3 profiles %zu of %zu), %zu with parts missing from the cas_db\n",
                    g_recipes_same, g_recipes, g_recipes_clean_same, g_recipes_clean, g_recipes_unresolved);
    if (g_parts_db)
        std::printf("record mapping: %zu records mapped and written back unchanged; %zu of %zu installed parts in the part database\n",
                    g_mapped, g_parts_found, g_parts);
    if (g_dlc_parts_db)
        std::printf("record mapping with the --cas-db part rows (%zu parts): %zu records mapped and written back unchanged; %zu of %zu installed parts found\n",
                    g_dlc_parts_db->parts.size(), g_dlc_mapped, g_dlc_parts_found, g_parts);
    return failures ? 1 : 0;
}

// skate.Park "new" marks: a profile grant sets mIsNew (82503C30), 82511688 clears it for SKATEPARK_SET (7) records only, and the
// byte survives the chunk codec (SaveData 82505150 / LoadData 82505000).
static int unlock_new_marks() {
    NativeUnlockChunk u;
    const auto park = native_unlock_name_hash("skatepark_unlock_startpark"), other = native_unlock_name_hash("some_board");
    u.unlock(7, park);
    u.unlock(1, other);
    if (!u.is_new(7, park) || !u.is_new(1, other)) { std::printf("FAIL unlock new marks: a profile grant is not new\n"); return 1; }
    const auto back = decode_native_unlock_chunk(encode_native_unlock_chunk(u));
    if (!back.is_new(7, park)) { std::printf("FAIL unlock new marks: the byte did not survive the codec\n"); return 1; }
    if (u.clear_new(7) != 1 || u.is_new(7, park) || !u.is_new(1, other)) { std::printf("FAIL unlock new marks: clear_new(7)\n"); return 1; }
    std::printf("unlock new marks: ok\n");
    return 0;
}

// A career photo's folder as the port writes it: read back by the reader of the console's containers.
static int career_photo_folder() {
    const auto folder = std::filesystem::temp_directory_path() / "skate3_career_photo_test";
    std::filesystem::remove_all(folder);
    const std::vector<std::uint8_t> jpeg{0xFF, 0xD8, 1, 2, 3, 0xFF, 0xD9}, dxt(106496, 7);
    for (const std::uint32_t id : {34u, 30u, 34u}) // the second photo of 34 replaces its first
        ContentFolder::open_or_create(folder, ContentKind::career_photo).put(id, build_career_photo_info(id), build_content_header(jpeg), build_career_photo_body(jpeg, dxt));
    const auto back = ContentContainer::open(folder, ContentKind::career_photo);
    const auto body = back.read(34, 'B');
    const auto photo = parse_photo_body(ContentKind::career_photo, body);
    const std::vector<std::uint8_t> header{0, 0, 2, 0, 0, 0, 1, 0, 0x1A, 0x20, 1, 0x52, 0, 0, 0, 6}; // 512 x 256, DXT1 tiled, 6 levels
    const bool ok = back.ids == std::vector<std::uint32_t>{30, 34} && back.record(1).size() == 288 && back.record(1)[3] == 34 && std::filesystem::file_size(folder / "INDEX") == 0x1C + 456 &&
        content_crc_ok(body) && body.size() == 260124 && photo.jpeg == jpeg && photo.dxt == dxt && photo.dxt_header == header && content_thumbnail(back.read(34, 'H')) == jpeg;
    std::filesystem::remove_all(folder);
    std::printf(ok ? "career photo folder: ok\n" : "FAIL career photo folder: not read back as written\n");
    return ok ? 0 : 1;
}

// ==== skate.Park piece order ==== TU3's terrain hash (fixed_hash_map, 709 buckets, key = the serial, new nodes at the bucket head;
// research/park_editor/collision_bake.md 2.4): the walk that the collision rebuild 828671C0 and the block A writer 82867F48 use, and
// SkateParkView's list (the rebuilt hash order, then later Adds).
static int park_terrain_order() {
    const auto fail = [](const char* what) { std::printf("FAIL park terrain order: %s\n", what); return 1; };
    const auto park_of = [](std::size_t n) {
        SavedPark p;
        for (std::size_t i = 0; i < n; ++i) {
            SavedPark::Piece t;
            t.position = {static_cast<float>(i), 0.f, 0.f};
            t.rotation = {0.f, 0.f, 0.f, 1.f};
            t.asset = 0x2C70170300030000ull + i + 1; // any id with a non-zero low word
            p.terrain.push_back(t);
        }
        return p;
    };
    const auto ids = [](const ParkState& s, const std::vector<std::size_t>& order) {
        std::vector<std::uint64_t> out;
        for (const auto i : order) out.push_back(s.pieces[i].id);
        return out;
    };
    const auto saved_ids = [](const SavedPark& p) { std::vector<std::uint64_t> out; for (const auto& t : p.terrain) out.push_back(t.asset); return out; };
    { // up to 708 pieces: keys 1..N sit one per bucket, so the walk is the load order
        const auto p = park_of(708);
        const auto s = ParkState::from_saved(p);
        if (ids(s, s.view_order()) != saved_ids(p) || saved_ids(s.to_saved({})) != saved_ids(p)) return fail("708 pieces are not kept in their order");
    }
    { // 720 pieces: keys 709..720 fall into buckets 0..11 in front of keys 1..11
        const auto p = park_of(720);
        const auto s = ParkState::from_saved(p);
        std::vector<std::uint64_t> want;
        const auto id_of_key = [&](std::uint32_t key) { return p.terrain[key - 1].asset; };
        want.push_back(id_of_key(709));
        for (std::uint32_t b = 1; b <= 11; ++b) { want.push_back(id_of_key(709 + b)); want.push_back(id_of_key(b)); }
        for (std::uint32_t k = 12; k <= 708; ++k) want.push_back(id_of_key(k));
        if (ids(s, park_terrain_hash_order(s.pieces)) != want) return fail("720 pieces: hash walk");
        if (ids(s, s.view_order()) != want) return fail("720 pieces: the view after the load is not the hash walk");
        if (saved_ids(s.to_saved({})) != want) return fail("720 pieces: the saved order is not the hash walk");
    }
    { // edits: Adds go to the end of the view, a removal rebuilds it in hash order, a re-placed piece gets a new key
        auto s = ParkState::from_saved(park_of(5));                     // A..E keys 1..5
        const auto a = s.pieces[0].serial, c = s.pieces[2].serial;
        s.add_piece(0x2C70170300030100ull, {}, {1.f, 1.f, 1.f});       // F key 6
        for (int i = 0; i < 703; ++i) s.take_terrain_key();            // ghosts: keys 7..709
        s.add_piece(0x2C70170300030101ull, {}, {1.f, 1.f, 1.f});       // G key 710: bucket 1, ahead of A
        const auto at = [&](std::uint32_t serial) { for (std::size_t i = 0; i < s.pieces.size(); ++i) if (s.pieces[i].serial == serial) return i; return s.pieces.size(); };
        const std::vector<std::size_t> appended{0, 1, 2, 3, 4, 5, 6}, walk{6, 0, 1, 2, 3, 4, 5};
        if (s.view_order() != appended) return fail("Adds are not appended to the view");
        if (park_terrain_hash_order(s.pieces) != walk) return fail("key 710 does not lead bucket 1");
        if (saved_ids(s.to_saved({})) != ids(s, walk)) return fail("the save does not walk the hash");
        s.rebuild_view();
        if (s.view_order() != walk) return fail("the rebuilt view is not the hash walk");
        s.recommit(a);                                                  // A key 711: bucket 2 (ahead of B), appended to the view
        if (s.pieces[at(a)].key != 711) return fail("a re-placed piece keeps its key");
        if (s.view_order() != std::vector<std::size_t>{6, 1, 2, 3, 4, 5, 0}) return fail("a re-placed piece is not appended");
        if (park_terrain_hash_order(s.pieces) != std::vector<std::size_t>{6, 0, 1, 2, 3, 4, 5}) return fail("key 711 does not lead bucket 2");
        s.remove(c);                                                    // 0x82866838 -> 828671C0
        if (s.view_order() != park_terrain_hash_order(s.pieces)) return fail("a removal does not rebuild the view");
    }
    std::printf("park terrain order: ok\n");
    return 0;
}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0); // a crash keeps every line printed before it
    try {
        if (unlock_new_marks()) return 1;
        if (park_terrain_order()) return 1;
        if (career_photo_folder()) return 1;
        return run(argc, argv);
    } catch (const std::exception& e) {
        std::printf("FAIL uncaught: %s\n", e.what());
        return 1;
    }
}
