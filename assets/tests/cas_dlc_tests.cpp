// SPDX-License-Identifier: GPL-3.0-only
// ==== Create-A-Skater / DLC ==== the part data with the DLC packs (cas_sources.hpp) and the PORT POLICY code-gated unlocks
// (cas_unlock_policy.hpp), checked against the owned game data:
// - the cas_db TU3 picks: base only -> _000, with the packs -> the newest (_015 with Skate.Create); DlcID ownership (sub_825806C8);
// - PartDb built from the base cas_db equals tools/cas/cas_export.py's private/menu/cas/parts.txt row for row (when present);
// - TU3's own part table (PartDb::load_recipe over the base and DLC .recipe): the game's order, the .xml rows minus the two
//   pedestrian_low variants, every value equal once the compiled spellings and the load-time part hacks are allowed for, and a
//   thumbnail for every part a Merchandise grid shows;
// - every DLC part of an installed pack reads: its model RX2 (read_cas_part_geometry) and every texture (decode_cas_texture), its
//   thumbnail is in fedynamic.big or a pack; the recipe of a record wearing DLC parts builds with the DLC database only;
// - the DLC .unlock grants, the policy's unlocks and the parts they gate (Dr Pepper Cans, Window Shades, Robot ...).
// Usage: skate3_cas_dlc_tests <game data dir (big/, content/)> <DLC root (Xenia packs)> <repo dir>. Missing data skips (0).
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/cas_unlock_policy.hpp"
#include "skate3/assets/create_skater.hpp"
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/assets/save_cac_recipe.hpp"
#include <cmath>
#include <cstdio>
#include <iostream>
#include <map>
#include <set>
#include <stdexcept>

using namespace skate3::assets;
namespace fs = std::filesystem;

namespace {
int g_failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) { ++g_failures; std::printf("FAIL %s\n", what.c_str()); }
}
std::string row_text(const cac::PartDb& db, const cac::Part& p) {
    std::string s = std::string(cac::slot_name(p.slot)) + ' ' + p.model + ' ' + p.material + ' ' + std::to_string(p.cost) + ' ' + p.thumbnail;
    for (const auto f : p.flags) s += ' ' + std::to_string(f);
    for (int k = 0; k < cac::field_count; ++k) s += '|' + db.string(p.fields[static_cast<std::size_t>(k)]);
    for (const auto& st : p.stamp) for (const float v : st) s += ' ' + std::to_string(v);
    return s;
}
} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 4) { std::printf("usage: skate3_cas_dlc_tests <game data> <dlc root> <repo>\n"); return 2; }
    const fs::path game = argv[1], dlc = argv[2], repo = argv[3];
    const auto cac_big = game / "content" / "createacharacter.big";
    const auto packs = dlc_bigs_in(dlc);
    std::error_code ec;
    if (!fs::exists(cac_big, ec) || packs.empty()) { std::printf("SKIP: no createacharacter.big or no DLC packs\n"); return 0; }
    try {
        // ---- the database TU3 picks
        const auto base = open_cas_sources(cac_big, {});
        check(base->recipes.size() == 1 && base->version() == 0, "base only: one cas_db, version 0");
        const auto all = open_cas_sources(cac_big, packs);
        std::printf("packs: %zu, cas_db files:", all->archives.size() - 1);
        for (const auto& r : all->recipes) std::printf(" %s", r.name.c_str());
        std::printf("; loaded %s\n", all->recipes[static_cast<std::size_t>(all->chosen)].name.c_str());
        check(all->version() == all->recipes.back().version, "the newest cas_db is loaded");
        for (const int id : {1, 4}) check(!all->dlc_owned(id), "DlcID " + std::to_string(id) + " is never owned (no pack ships that cas_db)");
        for (const auto& r : all->recipes) check(all->dlc_owned(r.version), "DlcID " + std::to_string(r.version) + " owned");
        check(!base->dlc_owned(10) && base->dlc_owned(0), "base only owns no DLC version");

        // ---- PartDb from the base cas_db == parts.txt
        cac::PartDb from_base, from_txt, from_dlc;
        check(from_base.load(*base->db), "PartDb from the base cas_db");
        if (from_txt.load(repo / "private/menu/cas/parts.txt")) {
            check(from_txt.parts.size() == from_base.parts.size(), "parts.txt row count " + std::to_string(from_txt.parts.size()) + " vs " +
                                                                    std::to_string(from_base.parts.size()));
            std::size_t same = 0;
            for (std::size_t i = 0; i < std::min(from_txt.parts.size(), from_base.parts.size()); ++i) {
                const auto a = row_text(from_txt, from_txt.parts[i]), b = row_text(from_base, from_base.parts[i]);
                if (a == b) ++same;
                else if (same + 10 > i) std::printf("  row %zu differs:\n    txt %s\n    db  %s\n", i, a.c_str(), b.c_str());
            }
            check(same == from_txt.parts.size(), "PartDb from the base cas_db equals parts.txt (" + std::to_string(same) + " rows equal)");
            std::printf("parts.txt: %zu of %zu rows equal to the cas_db build\n", same, from_txt.parts.size());
        } else std::printf("skip the parts.txt comparison (no private/menu/cas/parts.txt)\n");
        std::vector<int> mounted;
        for (const auto& r : all->recipes) mounted.push_back(r.version);
        check(from_dlc.load(*all->db, mounted, all->version()), "PartDb from the DLC cas_db");
        std::printf("DLC part database: %zu parts (base %zu)\n", from_dlc.parts.size(), from_base.parts.size());

        // ---- TU3's own part table (the .recipe, CACPartDB::Initialize) against the .xml rows
        const BigArchive fe(game / "big" / "fedynamic.big");
        for (const auto* src : {base.get(), all.get()}) {
            const auto& name = src->recipes[static_cast<std::size_t>(src->chosen)].name;
            check(src->part_recipe != nullptr, name + ".recipe read");
            if (!src->part_recipe) continue;
            std::vector<int> m;
            for (const auto& r : src->recipes) m.push_back(r.version);
            cac::PartDb xml_rows, table;
            xml_rows.load(*src->db, m, src->version());
            try { check(table.load_recipe(*src->part_recipe, m, src->version()), name + ".recipe part table"); }
            catch (const std::exception& e) { check(false, name + ".recipe part table: " + e.what()); continue; }
            std::printf("%s.recipe: %zu parts (.xml rows %zu)\n", name.c_str(), table.parts.size(), xml_rows.parts.size());
            // the game's order: PARTSLOT ascending, then model and material descending (GetPart's binary search)
            bool ordered = true;
            for (std::size_t i = 1; i < table.parts.size(); ++i) {
                const auto& a = table.parts[i - 1];
                const auto& b = table.parts[i];
                ordered = ordered && (a.slot < b.slot || (a.slot == b.slot && (a.model > b.model || (a.model == b.model && a.material > b.material))));
            }
            check(ordered, name + ": table order is slot, then model / material descending");
            // the .xml-only rows: the two pedestrian_low variants (the white "Stripes" jacket in Jackets, a female head)
            std::vector<std::string> xml_only;
            for (const auto& p : xml_rows.parts)
                if (!table.find(p.model, p.material)) {
                    const auto mat = src->db->materials.find(std::stoull(p.material, nullptr, 16));
                    xml_only.push_back(xml_rows.text(p, cac::model_name) + "/" + xml_rows.text(p, cac::material_variant_name) + " (" +
                                       (mat == src->db->materials.end() ? std::string("?") : mat->second.shader) + ")");
                }
            std::size_t table_only = 0;
            for (const auto& p : table.parts) table_only += xml_rows.find(p.model, p.material) ? 0 : 1;
            std::printf("  .xml rows TU3 has no part for:");
            for (const auto& x : xml_only) std::printf(" %s", x.c_str());
            std::printf("\n");
            check(table_only == 0, name + ": every table part is in the .xml");
            check(xml_only == std::vector<std::string>{"female_thin_head/lambert1 (pedestrian_low)", "windbreaker_closed_male/defaultShadingGroup1 (pedestrian_low)"} ||
                      xml_only == std::vector<std::string>{"windbreaker_closed_male/defaultShadingGroup1 (pedestrian_low)", "female_thin_head/lambert1 (pedestrian_low)"},
                  name + ": the .xml's extra rows are the two pedestrian_low variants");
            // every value equal, given the .xml's spellings ("on" / "off" / "no" are compiled to "1" / "0", "&amp;" unescaped) and the
            // load-time part hacks (heads / hairs without a hairline style get "0", the Holborn tees "analog", the Bloodshed deck's unlock)
            std::map<std::string, std::size_t> differ;
            std::size_t hacked = 0;
            for (const auto& t : table.parts) {
                const auto* x = xml_rows.find(t.model, t.material);
                if (!x) continue;
                if (x->slot != t.slot) ++differ["slot"];
                if (x->cost != t.cost) ++differ["cost"];
                for (std::size_t s = 0; s < t.stamp.size(); ++s)
                    for (std::size_t c = 0; c < 4; ++c)
                        if (std::abs(x->stamp[s][c] - t.stamp[s][c]) > 1e-5f) { ++differ["stamp"]; s = t.stamp.size() - 1; break; }
                if (x->thumbnail != t.thumbnail) ++differ["thumbnail"];
                for (int f = 0; f < cac::flag_count; ++f) if (x->flag(static_cast<cac::Flag>(f)) != t.flag(static_cast<cac::Flag>(f))) ++differ["flag " + std::to_string(f)];
                for (int f = 0; f < cac::field_count; ++f) {
                    std::string v = xml_rows.string(x->fields[static_cast<std::size_t>(f)]);
                    for (std::size_t at; (at = v.find("&amp;")) != std::string::npos;) v.replace(at, 5, "&");
                    if (v == "on") v = "1";
                    if (v == "off" || v == "no") v = "0";
                    const bool hairline = (t.slot == cac::hair && f == cac::requires_hairline_shadow_style) || (t.slot == cac::rostral && f == cac::hairline_shadow_style);
                    if (hairline && v.empty()) v = "0";
                    const auto material_low = std::stoull(t.material.substr(8), nullptr, 16);
                    if (t.slot == cac::outer_torso && f == cac::manufacturer_id && (material_low == 1521031 || material_low == 132646)) { v = "analog"; ++hacked; }
                    if (t.slot == cac::skate_board && f == cac::unlock && t.model.ends_with("8b8359da") && material_low == 0x80127) { v = "cac_dlc_unlock_dark_clothing_pack"; ++hacked; }
                    if (v != table.string(t.fields[static_cast<std::size_t>(f)])) ++differ["field " + std::to_string(f)];
                }
            }
            for (const auto& [what, n] : differ) std::printf("  %zu rows differ in %s\n", n, what.c_str());
            check(differ.empty(), name + ": the table's values equal the .xml rows' (spellings and part hacks aside)");
            check(hacked == (src == all.get() ? 5u : 4u), name + ": part hacks applied (4 Holborn tees, + the Bloodshed deck with the DLC)");
            // every part a Merchandise grid shows has its thumbnail (GetThumbnailPath, fedynamic.big or a pack): one per wear-style group
            // (its IsDefaultWearStyle member, else the first), not IsUsedInGame, owned, in a grid's slot and filter
            const auto shown_in_grid = [&](const cac::PartDb& db, const cac::Part& p) {
                if (p.flag(cac::is_used_in_game) || !db.dlc_owned(p)) return false;
                switch (p.slot) {
                case cac::outer_torso: return !db.text(p, cac::top_type).empty();
                case cac::sock: return db.text(p, cac::sock_style) != "tiny";
                case cac::hat: case cac::pants: case cac::feet: case cac::glasses: case cac::wrist_item: case cac::skate_board:
                case cac::skate_truck: case cac::skate_wheel: return true;
                default: return false;
                }
            };
            const auto missing_thumbs = [&](const cac::PartDb& db) {
                std::vector<std::string> out;
                std::set<std::pair<int, std::uint16_t>> groups;
                for (const auto& p : db.parts) {
                    if (!shown_in_grid(db, p)) continue;
                    if (const auto g = db.wear_style_group(p); g != cac::missing16) {
                        int shown = -1; // PruneWearStyles: the group's IsDefaultWearStyle member, else its first
                        for (const int i : db.wear_style_parts(p)) {
                            const auto& q = db.parts[static_cast<std::size_t>(i)];
                            if (!shown_in_grid(db, q)) continue;
                            if (q.flag(cac::is_default_wear_style)) { shown = i; break; }
                            if (shown < 0) shown = i;
                        }
                        if (shown != p.index) continue;
                    }
                    for (const char* g : {"male/", "female/"}) {
                        auto t = p.thumbnail;
                        if (t.starts_with("*/")) {
                            if (db.gender(p) != cac::PartDb::unisex && (db.gender(p) == cac::PartDb::male) != (std::string_view(g) == "male/")) continue;
                            t = g + t.substr(2);
                        } else if (std::string_view(g) == "female/") continue;
                        const auto path = "data/fe/cas/" + t + ".rx2";
                        if (!fe.find(path) && !src->read_dlc(path)) out.push_back(t);
                    }
                }
                return out;
            };
            const auto table_missing = missing_thumbs(table), xml_missing = missing_thumbs(xml_rows);
            std::printf("  grid parts without a thumbnail: table %zu, .xml rows %zu", table_missing.size(), xml_missing.size());
            for (const auto& t : xml_missing) std::printf(" [%s]", t.c_str());
            std::printf("\n");
            check(table_missing.empty(), name + ": every part a grid shows from TU3's table has its thumbnail");
        }

        // ---- every DLC part of an installed pack reads
        std::map<std::string, std::array<std::size_t, 4>> per_dlc; // id -> {parts, owned, listable, listable with thumbnail}
        std::set<std::uint64_t> models_read, textures_read;
        std::size_t geometry_fail = 0, texture_fail = 0;
        const auto has_thumb = [&](const cac::Part& p) {
            auto t = p.thumbnail;
            if (t.starts_with("*/")) t = (from_dlc.gender(p) == cac::PartDb::female ? "female/" : "male/") + t.substr(2);
            const auto path = "data/fe/cas/" + t + ".rx2";
            return fe.find(path) != nullptr || all->read_dlc(path).has_value();
        };
        for (const auto& p : from_dlc.parts) {
            const auto& id = from_dlc.text(p, cac::dlc_id);
            if (id.empty()) continue;
            auto& c = per_dlc[id];
            ++c[0];
            if (!from_dlc.dlc_owned(p)) continue;
            ++c[1];
            if (!p.flag(cac::is_used_in_game)) { ++c[2]; c[3] += has_thumb(p) ? 1 : 0; }
            const auto model_id = std::stoull(p.model, nullptr, 16), material_id = std::stoull(p.material, nullptr, 16);
            const auto& model = all->db->models.at(model_id);
            if (models_read.insert(model_id).second) {
                const auto bytes = all->read(cas_model_path(model));
                if (!bytes) { ++geometry_fail; std::printf("  missing model %s (%s)\n", cas_model_path(model).c_str(), model.name.c_str()); }
                else try { (void)read_cas_part_geometry(*bytes, model.slot); }
                catch (const std::exception& e) { ++geometry_fail; std::printf("  model %s: %s\n", model.name.c_str(), e.what()); }
            }
            const auto mat = all->db->materials.find(material_id);
            if (mat == all->db->materials.end()) { ++texture_fail; continue; }
            for (const auto& [channel, texture] : mat->second.textures) {
                if (!textures_read.insert(texture).second) continue;
                const auto bytes = all->read(cas_texture_path(texture));
                if (!bytes) { ++texture_fail; std::printf("  missing texture %s (%s)\n", cas_texture_path(texture).c_str(), channel.c_str()); continue; }
                try { (void)decode_cas_texture(*bytes, channel); }
                catch (const std::exception& e) { ++texture_fail; std::printf("  texture %s: %s\n", cas_texture_path(texture).c_str(), e.what()); }
            }
        }
        for (const auto& [id, c] : per_dlc)
            std::printf("DlcID %s: %zu parts, %zu of installed packs, %zu listable, %zu of those with a thumbnail\n", id.c_str(), c[0], c[1], c[2], c[3]);
        std::printf("DLC files: %zu models and %zu textures read, %zu / %zu failures\n", models_read.size(), textures_read.size(), geometry_fail, texture_fail);
        check(geometry_fail == 0 && texture_fail == 0, "every installed DLC part's model and textures read");

        // ---- a record wearing DLC parts: its recipe needs the DLC database
        auto record = CacRecordData::fresh(true);
        for (const auto& p : from_dlc.parts) { // the base default parts, then one listable DLC part per slot it has
            if (!p.flag(cac::is_default) || !from_dlc.text(p, cac::dlc_id).empty() || from_dlc.gender(p) == cac::PartDb::female) continue;
            auto& slot = record.installed[static_cast<std::size_t>(p.slot)];
            if (!slot.valid()) slot = {std::stoull(p.model, nullptr, 16), std::stoull(p.material, nullptr, 16)};
        }
        std::vector<std::string> worn;
        for (const int s : {cac::outer_torso, cac::hat, cac::glasses})
            for (const auto& p : from_dlc.parts)
                if (p.slot == s && !from_dlc.text(p, cac::dlc_id).empty() && from_dlc.dlc_owned(p) && !p.flag(cac::is_used_in_game) &&
                    from_dlc.gender(p) != cac::PartDb::female) {
                    record.installed[static_cast<std::size_t>(s)] = {std::stoull(p.model, nullptr, 16), std::stoull(p.material, nullptr, 16)};
                    worn.push_back(from_dlc.text(p, cac::model_name) + "/" + from_dlc.text(p, cac::material_variant_name) + " (DlcID " +
                                   from_dlc.text(p, cac::dlc_id) + ")");
                    break;
                }
        const auto with_dlc = build_cac_recipe(record, *all->db);
        const auto with_base = build_cac_recipe(record, *base->db);
        std::printf("recipe of a record wearing");
        for (const auto& w : worn) std::printf(" %s", w.c_str());
        std::printf(": DLC cas_db %s (%zu bytes), base cas_db %s\n", with_dlc ? "built" : "FAILED", with_dlc ? with_dlc->size() : 0, with_base ? "built" : "unresolved");
        check(with_dlc.has_value() && !with_base.has_value(), "a DLC part's recipe builds with the DLC database only");

        // ---- unlocks: the DLC grants and the PORT POLICY
        std::printf("DLC unlock grants (%zu):\n", all->dlc_unlocks.size());
        for (const auto& line : all->dlc_unlock_lines) std::printf("  %s\n", line.c_str());
        CasSession session;
        session.sources = all;
        for (const auto& u : cac::kCodeGatedCasUnlocks) {
            check(session.unlocked(unlock_clothing_sponsor, u.unlock), std::string("policy unlock ") + std::string(u.unlock));
            std::printf("PORT POLICY %.*s (%.*s, %.*s):\n", static_cast<int>(u.unlock.size()), u.unlock.data(), static_cast<int>(u.entitlement.size()),
                        u.entitlement.data(), static_cast<int>(u.flow.size()), u.flow.data());
            std::size_t n = 0;
            for (const auto& p : from_dlc.parts)
                if (from_dlc.text(p, cac::sponsor_unlock) == u.unlock) {
                    ++n;
                    std::printf("  %-10s %s %s / %s (%s)%s\n", cac::slot_name(p.slot), p.model.c_str(), from_dlc.text(p, cac::model_name).c_str(),
                                from_dlc.text(p, cac::material_variant_name).c_str(), from_dlc.text(p, cac::gender).c_str(), p.flag(cac::is_used_in_game) ? " [in-game twin]" : "");
                }
            check(n > 0, std::string("parts carry ") + std::string(u.unlock));
        }
        check(!session.unlocked(unlock_clothing_sponsor, "cac_dlc_first_gear_pack_inventory"), "first gear pack stays locked (no code gates it)");
        check(!session.unlocked(unlock_clothing_sponsor, "cac_throwback_pack_inventory"), "throwback pack stays locked (cheat code, no parts)");
        // ---- the career's clothes: locked until given (LockedFilter 825F46C8), then "new" (NewFilter 825F4160)
        session.sources = base;
        session.parts = from_base;
        const auto locked = [&] { return std::count_if(session.parts.parts.begin(), session.parts.parts.end(), [&](const cac::Part& p) { return session.locked(p); }); };
        check(locked() == 0, "nothing is locked outside the career");
        session.career_unlocks.emplace();
        const auto at_first = locked();
        const auto* shirt = session.parts.find("b803b68ce3267a72", "000010b703e38817");
        const auto group9 = native_unlock_name_hash("cac_unlock_bs_group9");
        check(shirt && session.locked(*shirt) && !session.is_new(*shirt), "a shirt of the ninth group is locked in a new career");
        session.career_unlocks->unlock(unlock_clothing, group9);
        check(shirt && !session.locked(*shirt) && session.is_new(*shirt) && locked() < at_first, "its board sales open it, and it is new");
        session.career_unlocks->clear_new(unlock_clothing);
        check(shirt && !session.locked(*shirt) && !session.is_new(*shirt), "it stays open and is not new any more");
        session.career_unlocks.emplace();
        session.career_unlocks->unlock(unlock_clothing_sponsor, native_unlock_name_hash("cac_dlc_first_gear_pack_inventory"));
        check(shirt && !session.locked(*shirt), "either of a part's two names opens it");
    } catch (const std::exception& e) {
        ++g_failures;
        std::printf("FAIL %s\n", e.what());
    }
    std::printf("cas_dlc: %d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
