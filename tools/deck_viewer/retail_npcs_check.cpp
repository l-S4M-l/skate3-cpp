// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== Console check of the run-time mission NPC tables (challenge/retail_npcs.hpp) over the user's own
// game data. No file is written (except with --build: nothing either, the builds stay in memory).
//
//   skate3_retail_npcs_check <game data folder (with big/ and content/)> [--no-dlc | --dlc-root <dir>]
//                            [--reference <folder with the Python exporters' TSVs>] [--build <repo root>] [--list]
//
// Builds the challenge database, the catalogue and the NPC tables from the retail archives, prints their counts and, for
// ftl_univ_02 (PCU Tour), the sign-up character, the leader, the indicator and the placed props. Every character a challenge
// names (sign-up characters, leaders, Competitors, the two Goofy vs Regular teams, the online lists) and the whole cutscene cast
// must be a recipe (data/content/recipe/<category>/<recipe>.xml: what tools/deck_viewer/marquee_skater.hpp builds from) of
// content/marquee.big, content/livingworld.big or a DLC pack, with each model and texture it lists in one of them; with --build
// each distinct recipe is also built in memory (parts, native banks, board; a private/character-native-programs.json under
// <repo root> is used when there is one). One line per recipe, then the totals. Exit 0 when every character of a
// challenge resolves (and builds), 1 otherwise; a cutscene name whose recipe never shipped is listed only.
//
// --reference <dir>: compares row by row with signup-characters.tsv, mission-leaders.tsv, signup-indicators.tsv,
// signup-characters-keep-others.txt and mission-dmos.tsv of that folder (whichever exist; written by
// tools/mission_data/export_*.py into a scratch folder). Floats are compared as the exporters print them. Deliberate
// differences, counted apart and never failing the run:
//   model_category   export_signup_characters.py walks parents by key across classes (INFERRED there); the retail value is
//                    the livingworld_models inheritance chain's (1 for every marquee model).
//   keep-others      an export without the local-data field 16E7E79B28332502 lists none.
// Rows of DLC challenges are not in a base-game export and are listed as such.
#include "marquee_skater.hpp"
#include "skate3/assets/apt_localization.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/assets/fe_format.hpp"
#include "skate3/assets/retail_frontend_files.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include "skate3/challenge/retail_npcs.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using namespace skate3;

namespace {

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string fixed(double v, int digits) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", digits, v);
    return buf;
}
std::string hex16(std::uint64_t v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%016llX", static_cast<unsigned long long>(v));
    return buf;
}
std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::vector<std::vector<std::string>> read_tsv(const std::filesystem::path& path) {
    std::vector<std::vector<std::string>> rows;
    skate3::io::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        std::vector<std::string> cells;
        std::istringstream ls(line);
        for (std::string c; std::getline(ls, c, '\t');) cells.push_back(c);
        rows.push_back(std::move(cells));
    }
    return rows;
}
// "-0.000000" and "0.000000" are the same printed value of a float and of the double it came from
std::string unsigned_zero(std::string s) {
    if (s.size() > 1 && s[0] == '-' && s.find_first_not_of("0.", 1) == std::string::npos) s.erase(0, 1);
    return s;
}

std::vector<std::string> signup_row(const challenge::SpawnCharacter& c) {
    std::vector<std::string> r{c.challenge, std::to_string(c.index), c.entity, std::to_string(c.on_start_type), c.anim_set, std::to_string(c.model_category),
                               c.district.empty() ? "-" : c.district, c.locator.empty() ? "-" : c.locator};
    for (const float v : c.matrix) r.push_back(fixed(v, 6));
    r.push_back(c.model.empty() ? "-" : c.model);
    return r;
}
std::vector<std::string> indicator_row(const challenge::SignupIndicator& i) {
    std::vector<std::string> r{i.challenge, i.indicator, i.spline, hex16(i.spline_guid)};
    for (const float v : i.offset) r.push_back(fixed(v, 4));
    r.push_back(i.billboard ? "1" : "0");
    r.push_back(i.style);
    for (const float v : i.graph) r.push_back(fixed(v, 4));
    r.push_back(i.district.empty() ? "-" : i.district);
    r.push_back(i.locator.empty() ? "-" : i.locator);
    for (const float v : i.matrix) r.push_back(fixed(v, 6));
    r.push_back(hex16(i.indicator_key));
    r.push_back(i.style_key ? hex16(i.style_key) : "-");
    return r;
}
std::vector<std::string> dmo_row(const challenge::MissionDmo& d) {
    char model[32];
    std::snprintf(model, sizeof model, "%016llx", static_cast<unsigned long long>(d.model_id));
    std::vector<std::string> r{d.group, d.instance, model};
    for (const float v : d.origin) r.push_back(fixed(v, 5));
    for (const auto& axis : d.axes)
        for (const float v : axis) r.push_back(fixed(v, 6));
    return r;
}

struct Comparison {
    std::size_t differences = 0, allowed = 0, extra_dlc = 0, missing = 0, same = 0;
    void row(const std::string& table, const std::string& key, const std::vector<std::string>& mine, const std::vector<std::string>& theirs,
             const std::set<std::size_t>& allowed_columns = {}, bool case_insensitive_key_columns = false) {
        bool differs = false;
        for (std::size_t k = 0; k < std::max(mine.size(), theirs.size()); ++k) {
            const std::string a = k < mine.size() ? unsigned_zero(mine[k]) : "<none>", b = k < theirs.size() ? unsigned_zero(theirs[k]) : "<none>";
            if (a == b || (case_insensitive_key_columns && k < 2 && lower(a) == lower(b))) continue;
            if (allowed_columns.contains(k)) {
                ++allowed;
                continue;
            }
            differs = true;
            std::cout << "  DIFF " << table << ' ' << key << " column " << k << ": run time " << a << " | exporter " << b << '\n';
        }
        differs ? ++differences : ++same;
    }
};

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc < 2) {
            std::cerr << "usage: skate3_retail_npcs_check <game data> [--no-dlc | --dlc-root <dir>] [--reference <dir>] [--build <repo root>] [--list]\n";
            return 2;
        }
        const std::filesystem::path data = argv[1];
        bool dlc = true, list = false;
        std::filesystem::path reference, build_repo;
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--no-dlc") dlc = false;
            else if (arg == "--dlc-root" && i + 1 < argc) assets::set_dlc_root(argv[++i]);
            else if (arg == "--reference" && i + 1 < argc) reference = argv[++i];
            else if (arg == "--build" && i + 1 < argc) build_repo = argv[++i];
            else if (arg == "--list") list = true;
            else throw std::runtime_error("unknown argument " + arg);
        }
        const auto packs = dlc ? assets::find_dlc_bigs() : std::vector<std::filesystem::path>{};
        double t = now_ms();
        const assets::ChallengeDb db(data / "big" / "db.big", packs);
        challenge::RetailCatalogOptions options;
        options.game_data = data;
        options.dlc_bigs = packs;
        std::vector<std::string> catalog_warnings;
        challenge::RetailCatalogStats stats;
        const auto catalog = challenge::build_retail_catalog(db, options, &catalog_warnings, &stats);
        const double catalog_ms = now_ms() - t;
        t = now_ms();
        const auto npcs = challenge::build_retail_npcs(db, stats);
        const double npcs_ms = now_ms() - t;

        std::size_t located = 0;
        std::map<std::string, std::size_t> by_district, by_anim;
        std::set<std::string> entities, recipes;
        for (const auto& c : npcs.characters) {
            entities.insert(c.entity);
            if (!c.recipe.empty()) recipes.insert(c.recipe);
            if (!c.located) continue;
            ++located;
            ++by_district[c.district.empty() ? "-" : c.district];
            ++by_anim[c.anim_set];
        }
        std::set<std::string> leader_challenges;
        for (const auto& l : npcs.leaders) leader_challenges.insert(l.challenge);
        std::cout << "RETAIL_NPCS catalogue " << catalog.missions.size() << " missions, " << stats.locators.size() << " global locators, " << stats.spots.size()
                  << " challenge rows, " << packs.size() << " DLC packs (" << static_cast<int>(catalog_ms) << " ms); NPC tables " << fixed(npcs_ms, 1) << " ms\n";
        std::cout << "RETAIL_NPCS sign-up characters: " << npcs.characters.size() << " spawn records, " << entities.size() << " entities, " << located
                  << " with a locator (" << npcs.characters.size() - located << " without)";
        for (const auto& [d, n] : by_district) std::cout << ' ' << d << '=' << n;
        std::cout << '\n' << "RETAIL_NPCS idle sets:";
        for (const auto& [a, n] : by_anim) std::cout << ' ' << a << '=' << n;
        std::cout << '\n';
        {
            std::map<std::string, std::vector<std::string>> idles; // RECOVERED at run time; living_world_system.hpp signup_idles lists the same
            for (const auto& c : npcs.characters) idles.try_emplace(c.anim_set, c.idle_clips);
            for (const auto& [set, clips] : idles) {
                std::cout << "RETAIL_NPCS idle set " << set << " IdleBasicCyc:";
                for (const auto& clip : clips) std::cout << ' ' << clip;
                std::cout << '\n';
            }
        }
        std::cout << "RETAIL_NPCS leaders: " << npcs.leaders.size() << " records for " << leader_challenges.size() << " follow challenges\n";
        std::cout << "RETAIL_NPCS sign-up indicators: " << npcs.indicators.size() << " rows, " << npcs.skipped_indicators.size() << " skipped (no locator / spline)\n";
        std::cout << "RETAIL_NPCS keep-others challenges: " << npcs.keep_others.size();
        for (const auto& id : npcs.keep_others) std::cout << ' ' << id;
        std::cout << '\n';
        for (const auto& w : npcs.warnings) std::cout << "RETAIL_NPCS warning: " << w << '\n';

        // ---- the placed props
        t = now_ms();
        const auto content = data / "content";
        const auto groups = challenge::mission_dmo_groups(content, packs);
        std::vector<challenge::MissionDmo> dmos;
        std::size_t groups_with_props = 0;
        for (const auto& g : groups) {
            auto found = challenge::load_mission_dmos(content, packs, g);
            groups_with_props += found.empty() ? 0 : 1;
            std::move(found.begin(), found.end(), std::back_inserter(dmos));
        }
        std::cout << "RETAIL_NPCS mission props: " << dmos.size() << " instances in " << groups_with_props << " of " << groups.size() << " mission groups ("
                  << static_cast<int>(now_ms() - t) << " ms for every group)\n";

        // ---- PCU Tour
        const std::string first = "ftl_univ_02";
        for (const auto& c : npcs.characters)
            if (c.challenge == first)
                std::cout << "RETAIL_NPCS " << first << " sign-up character " << c.index << ": " << c.entity << " (model " << c.model << ", recipe " << c.recipe
                          << ", idle set " << c.anim_set << ", OnStart " << c.on_start_type << ", category " << c.model_category << ") at " << c.locator << " = "
                          << c.matrix[12] << ", " << c.matrix[13] << ", " << c.matrix[14] << " in " << c.district << (c.located ? "" : " (NO LOCATOR)") << '\n';
        if (const auto* l = npcs.leader(first))
            std::cout << "RETAIL_NPCS " << first << " leader: " << l->entity << " (recipe " << l->recipe << ", "
                      << (l->regular ? (*l->regular ? "regular" : "goofy") : "stance unknown") << ") from " << l->locator << " = " << l->matrix[12] << ", "
                      << l->matrix[13] << ", " << l->matrix[14] << '\n';
        else
            std::cout << "RETAIL_NPCS " << first << " leader: NONE\n";
        if (const auto* m = catalog.find(first)) {
            if (m->leader_start)
                std::cout << "RETAIL_NPCS " << first << " leader start (mission group slot 1): " << (*m->leader_start)[12] << ", " << (*m->leader_start)[13] << ", "
                          << (*m->leader_start)[14] << '\n';
            if (m->challenge_start)
                std::cout << "RETAIL_NPCS " << first << " player start: " << (*m->challenge_start)[12] << ", " << (*m->challenge_start)[13] << ", "
                          << (*m->challenge_start)[14] << '\n';
        }
        for (const auto& i : npcs.indicators)
            if (i.challenge == first)
                std::cout << "RETAIL_NPCS " << first << " indicator: " << i.indicator << " (spline " << i.spline << " " << hex16(i.spline_guid) << ", style " << i.style
                          << ", graph " << i.graph[0] << ' ' << i.graph[1] << ' ' << i.graph[2] << ' ' << i.graph[3] << ", offset " << i.offset[0] << ' '
                          << i.offset[1] << ' ' << i.offset[2] << ") at " << i.locator << '\n';
        for (const auto& d : dmos)
            if (d.group == first)
                std::cout << "RETAIL_NPCS " << first << " prop: " << d.instance << " model " << hex16(d.model_id) << " guid " << hex16(d.guid) << " at " << d.origin[0]
                          << ", " << d.origin[1] << ", " << d.origin[2] << " x axis " << d.axes[0][0] << ", " << d.axes[0][1] << ", " << d.axes[0][2] << '\n';
        if (list) {
            for (const auto& c : npcs.characters) {
                std::cout << "SIGNUP";
                for (const auto& cell : signup_row(c)) std::cout << '\t' << cell;
                std::cout << '\t' << c.recipe << (c.located ? "" : "\t(no locator)") << '\n';
            }
            for (const auto& l : npcs.leaders)
                std::cout << "LEADER\t" << l.challenge << '\t' << l.index << '\t' << l.entity << '\t' << l.on_start_type << '\t' << l.locator << '\t' << l.recipe << '\n';
            for (const auto& c : npcs.competitors) std::cout << "COMPETITOR\t" << c.challenge << '\t' << c.district << '\t' << c.list << '\t' << c.index << '\t' << c.ai_record << '\t' << c.recipe << '\t' << c.name << '\n';
        }

        // ---- every character a challenge or a cutscene names must be a recipe the run-time builder has
        std::size_t unbuildable = 0;
        {
            struct Named {
                std::map<std::string, std::set<std::string>> users; // role -> challenge ids (cutscene cast: scene numbers)
                std::optional<bool> regular;
                std::string shown; // the name the HUD shows
                bool required = false; // named by a challenge (a scene nothing plays may name a recipe that never shipped)
            };
            std::map<std::pair<std::string, std::string>, Named> named; // {category, recipe}
            const auto spawned = [&](const char* role, const challenge::SpawnCharacter& c) {
                if (c.recipe.empty()) {
                    ++unbuildable;
                    std::cout << "RETAIL_NPCS FAIL " << c.challenge << '/' << c.index << ' ' << c.entity << ": its livingworld_models record names no recipe\n";
                    return;
                }
                auto& n = named[{"marquee", c.recipe}];
                n.users[role].insert(c.challenge);
                n.required = true;
                if (c.regular) n.regular = c.regular;
            };
            for (const auto& c : npcs.characters) spawned("sign-up", c);
            for (const auto& c : npcs.leaders) spawned("leader", c);
            const auto ai_records = challenge::ai_characters(db);
            const auto [strings, histogram] = assets::RetailFrontendFiles(data / "big").language("english");
            const auto english = assets::AptLocalization::parse(strings, histogram); // the names the HUD shows
            std::map<std::string, std::size_t> absent; // names without an ai_characters record: retail loads nobody for them
            for (const auto* those : {&npcs.competitors, &npcs.online_competitors})
                for (const auto& c : *those) {
                    if (!c.in_retail) {
                        ++absent[c.list + " " + c.ai_record];
                        continue;
                    }
                    if (c.recipe.empty()) {
                        ++unbuildable;
                        std::cout << "RETAIL_NPCS FAIL " << c.challenge << " " << c.list << ' ' << c.index << ' ' << c.ai_record << ": no character recipe\n";
                        continue;
                    }
                    auto& n = named[{"marquee", c.recipe}];
                    n.users[c.list].insert(c.challenge);
                    n.required = true;
                    if (c.regular) n.regular = c.regular;
                    const auto id = challenge::ai_character_name_id(ai_records.at(c.ai_record));
                    if (const auto name = english.find(id)) n.shown = '"' + assets::fe_utf8(*name) + '"';
                    else {
                        ++unbuildable;
                        std::cout << "RETAIL_NPCS FAIL " << c.challenge << ' ' << c.ai_record << ": no text for its name \"" << id << "\"\n";
                    }
                }
            for (const auto& [name, count] : absent)
                std::cout << "RETAIL_NPCS no character in retail either: " << name << " (" << count << " lists; no ai_characters record has that name)\n";
            // how many different opponents one district's challenges want (the game loads them with the scene, main.cpp kOpponentModels)
            std::map<std::string, std::set<std::string>> opponents;
            for (const auto& c : npcs.competitors)
                if (!c.recipe.empty()) opponents[c.district].insert(c.recipe);
            for (const auto& [district, who] : opponents) std::cout << "RETAIL_NPCS opponents of " << (district.empty() ? "-" : district) << ": " << who.size() << '\n';
            // the cutscene cast (miscboot.big data/scene/scene_000.bin: the layout main.cpp's career_story_scene_info reads); a
            // `dynamic` entry and current_player stand for a skater of the running challenge
            std::size_t scenes = 0, entries = 0, dynamic = 0;
            {
                const assets::BigArchive boot(data / "big" / "miscboot.big");
                const auto* entry = boot.find("data/scene/scene_000.bin");
                const auto bytes = entry ? boot.read(*entry) : std::vector<std::uint8_t>{};
                const auto word = [&](std::size_t at) {
                    return std::uint32_t(bytes[at]) << 24 | std::uint32_t(bytes[at + 1]) << 16 | std::uint32_t(bytes[at + 2]) << 8 | bytes[at + 3];
                };
                const auto text = [&](std::size_t at, std::size_t size) {
                    std::string out;
                    for (std::size_t k = 0; k < size && bytes[at + k]; ++k) out.push_back(static_cast<char>(bytes[at + k]));
                    return out;
                };
                scenes = bytes.size() >= 16 ? word(8) : 0;
                for (std::size_t i = 0; i < scenes; ++i) {
                    const auto counts = word(16 + i * 104 + 0x24); // {cast count, first cast entry}
                    for (std::size_t k = 0; k < counts >> 16; ++k) {
                        const std::size_t at = 16 + scenes * 104 + ((counts & 0xFFFF) + k) * 180;
                        if (at + 180 > bytes.size()) break;
                        ++entries;
                        const auto who = text(at, 32), category = text(at + 32, 16);
                        if (category == "dynamic" || who == "current_player") ++dynamic;
                        else named[{category, category == "marquee" ? lower(who) : who}].users["cutscene"].insert(std::to_string(i));
                    }
                }
            }
            std::cout << "RETAIL_NPCS cutscene cast: " << entries << " entries in " << scenes << " scenes, " << dynamic << " of them a skater of the running challenge\n";

            assets::CasBankContextPtr banks;
            if (!build_repo.empty()) banks = assets::load_cas_bank_context(data, build_repo / "private");
            const assets::BigArchive marquee(content / "marquee.big"), street(content / "livingworld.big");
            std::map<std::string, assets::BigArchive> pack_archives;
            std::map<std::string, std::array<float, 16>> skeleton; // bone -> the first character's inverse bind
            std::size_t resolved = 0, built = 0, boards = 0, from_packs = 0, never_shipped = 0, without_lod2 = 0;
            double build_ms = 0, slowest_ms = 0;
            for (const auto& [key, n] : named) {
                const auto& [category, recipe] = key;
                std::string roles;
                for (const auto& [role, who] : n.users) roles += (roles.empty() ? "" : ", ") + role + " " + std::to_string(who.size());
                const auto fail = [&](const std::string& why, bool absent = false) { // absent: a scene's name without a recipe anywhere
                    absent && !n.required ? ++never_shipped : ++unbuildable;
                    std::cout << "RETAIL_NPCS " << (absent && !n.required ? "not in the game: " : "FAIL ") << category << ' ' << recipe << " (" << roles << ", first "
                              << *n.users.begin()->second.begin() << "): " << why << '\n';
                };
                const assets::BigArchive* archive = category == "marquee" ? &marquee : &street;
                if (const auto pack = viewer::host::character_archive(recipe, marquee.path()); category == "marquee" && dlc && pack != marquee.path()) {
                    archive = &pack_archives.try_emplace(recipe, pack).first->second;
                    ++from_packs;
                }
                const auto* entry = archive->find("data/content/recipe/" + category + "/" + recipe + ".xml");
                if (!entry) {
                    fail("no archive has data/content/recipe/" + category + "/" + recipe + ".xml", true);
                    continue;
                }
                try {
                    // where every part comes from: each model (LOD 0 and LOD 2) and texture the recipe lists, read and decoded
                    const auto xml = archive->read(*entry);
                    const auto parts = assets::parse_cas_db(std::string_view(reinterpret_cast<const char*>(xml.data()), xml.size()));
                    const std::string root = "data/content/" + category + "/";
                    std::set<std::string> slots;
                    std::size_t models = 0, lod2 = 0, own = 0, common = 0;
                    std::string lost;
                    for (const auto& [id, m] : parts.models) {
                        slots.insert(m.slot);
                        for (const auto& lod : m.lods) {
                            const auto path = viewer::host::marquee_id_path(root + "model/" + recipe + "/" + m.slot + "/", lod.arena);
                            const auto* model = archive->find(path);
                            if (!model) lost += " model " + m.slot + " LOD " + std::to_string(lod.index);
                            else if (banks) (void)assets::read_cas_part_geometry(archive->read(*model), m.slot, false, true);
                            ++models;
                            lod2 += lod.index == 2 ? 1 : 0;
                        }
                    }
                    for (const auto& [id, material] : parts.materials)
                        for (const auto& [channel, texture] : material.textures) {
                            const auto path = viewer::host::marquee_id_path(root + "texture/", texture);
                            if (archive->find(path)) ++own;
                            else if (category == "marquee" && marquee.find(path)) ++common;
                            else lost += " " + channel + " " + hex16(texture);
                        }
                    if (!lost.empty()) throw std::runtime_error("not in the archives:" + lost);
                    ++resolved;
                    without_lod2 += lod2 ? 0 : 1;
                    std::string result = "all parts found";
                    if (banks) {
                        const double began = now_ms();
                        const auto skater = viewer::host::build_marquee_skater(*archive, recipe, *banks, category, &marquee);
                        if (!skater.parts || !skater.model.skin || skater.model.skin->joints.size() != skater.model.vertices.size())
                            throw std::runtime_error("no skinned parts");
                        std::string board = "no board";
                        if (!skater.board.empty()) {
                            const auto b = viewer::host::marquee_board_model(skater.board, skater.board_albedo, {1.f, 1.f, 1.f, 1.f});
                            board = "board " + std::to_string(b.vertices.size()) + " vertices";
                            ++boards;
                        }
                        const double took = now_ms() - began;
                        // his height and build are his own meshes'; the bones are compared with the first character's (printed only:
                        // a face or a few centimetres of a limb are his own)
                        float low = 1e9f, high = -1e9f, bones_off = 0.f;
                        for (const auto& v : skater.model.vertices) low = std::min(low, v.position[1]), high = std::max(high, v.position[1]);
                        std::string bone;
                        if (category == "marquee")
                            for (std::size_t j = 0; j < skater.model.skin->joint_names.size(); ++j) {
                                const auto& bind = skater.model.skin->inverse_bind[j];
                                const auto& common_bind = skeleton.try_emplace(lower(skater.model.skin->joint_names[j]), bind).first->second;
                                const float off = std::hypot(bind[12] - common_bind[12], bind[13] - common_bind[13], bind[14] - common_bind[14]);
                                if (off > bones_off) bones_off = off, bone = skater.model.skin->joint_names[j];
                            }
                        build_ms += took;
                        slowest_ms = std::max(slowest_ms, took);
                        result = "built: " + std::to_string(skater.parts) + " parts, " + std::to_string(skater.model.vertices.size()) + " vertices, " +
                                 std::to_string(skater.model.skin->joint_names.size()) + " joints, " + std::to_string(skater.banks) + " native banks, " + board + ", " +
                                 fixed(high - low, 2) + " m tall" + (bones_off > .001f ? ", bone " + bone + " off by " + fixed(bones_off, 3) + " m" : "") + ", " +
                                 fixed(took, 0) + " ms";
                        for (const auto& note : skater.notes) result += " | " + note;
                        if (n.required && !skater.notes.empty()) throw std::runtime_error("a part fell back: " + result);
                        ++built;
                    }
                    std::cout << "RETAIL_NPCS " << category << ' ' << recipe << " [" << roles << "] " << archive->path().filename().string() << ": " << models << " models ("
                              << lod2 << " LOD 2), " << own << " textures";
                    if (common) std::cout << " + " << common << " from marquee.big";
                    if (n.regular) std::cout << ", " << (*n.regular ? "regular" : "goofy");
                    if (!n.shown.empty()) std::cout << ", " << n.shown;
                    std::cout << "; " << result << "; slots";
                    for (const auto& slot : slots) std::cout << ' ' << slot;
                    std::cout << '\n';
                } catch (const std::exception& error) {
                    fail(error.what());
                }
            }
            std::cout << "RETAIL_NPCS characters: " << named.size() << " distinct recipes named, " << resolved << " with every part in the user's archives (" << from_packs
                      << " from a DLC pack, " << without_lod2 << " without a LOD 2), " << never_shipped << " cutscene names that never shipped";
            if (banks) std::cout << "; built in memory " << built << " (" << boards << " with their own board) in " << fixed(build_ms, 0) << " ms, slowest " << fixed(slowest_ms, 0) << " ms";
            std::cout << '\n';
        }

        // ---- against the exporters' output
        if (!reference.empty()) {
            std::set<std::string> base_ids;
            for (const auto& s : stats.spots)
                if (s.package < 0) base_ids.insert(s.id);
            Comparison cmp;
            if (const auto rows = read_tsv(reference / "signup-characters.tsv"); !rows.empty()) {
                std::map<std::string, std::vector<std::string>> theirs;
                for (const auto& r : rows)
                    if (r.size() >= 2) theirs[r[0] + "/" + r[1]] = r;
                std::size_t mine_rows = 0;
                for (const auto& c : npcs.characters) {
                    if (!c.located) continue;
                    ++mine_rows;
                    const auto key = c.challenge + "/" + std::to_string(c.index);
                    const auto it = theirs.find(key);
                    if (it == theirs.end()) {
                        if (base_ids.contains(c.challenge)) {
                            ++cmp.differences;
                            std::cout << "  DIFF signup-characters " << key << ": not in the exporter's table\n";
                        } else ++cmp.extra_dlc;
                        continue;
                    }
                    cmp.row("signup-characters", key, signup_row(c), it->second, {5});
                    theirs.erase(it);
                }
                for (const auto& [key, r] : theirs) {
                    ++cmp.missing;
                    std::cout << "  DIFF signup-characters " << key << ": only in the exporter's table\n";
                }
                std::cout << "RETAIL_NPCS compared signup-characters.tsv: " << rows.size() << " exporter rows, " << mine_rows << " run-time rows\n";
            }
            if (const auto rows = read_tsv(reference / "mission-leaders.tsv"); !rows.empty()) {
                std::map<std::string, std::vector<std::string>> theirs;
                for (const auto& r : rows)
                    if (r.size() >= 2) theirs[r[0] + "/" + r[1]] = r;
                for (const auto& l : npcs.leaders) {
                    const auto key = l.challenge + "/" + std::to_string(l.index);
                    const auto it = theirs.find(key);
                    if (it == theirs.end()) {
                        if (base_ids.contains(l.challenge)) {
                            ++cmp.differences;
                            std::cout << "  DIFF mission-leaders " << key << ": not in the exporter's table\n";
                        } else ++cmp.extra_dlc;
                        continue;
                    }
                    cmp.row("mission-leaders", key, {l.challenge, std::to_string(l.index), l.entity, std::to_string(l.on_start_type), l.locator}, it->second);
                    theirs.erase(it);
                }
                for (const auto& [key, r] : theirs) {
                    ++cmp.missing;
                    std::cout << "  DIFF mission-leaders " << key << ": only in the exporter's table\n";
                }
                std::cout << "RETAIL_NPCS compared mission-leaders.tsv: " << rows.size() << " exporter rows, " << npcs.leaders.size() << " run-time rows\n";
            }
            if (const auto rows = read_tsv(reference / "signup-indicators.tsv"); !rows.empty()) {
                std::map<std::string, std::vector<std::string>> theirs;
                for (const auto& r : rows)
                    if (!r.empty()) theirs[r[0]] = r;
                for (const auto& i : npcs.indicators) {
                    const auto it = theirs.find(i.challenge);
                    if (it == theirs.end()) {
                        if (base_ids.contains(i.challenge)) {
                            ++cmp.differences;
                            std::cout << "  DIFF signup-indicators " << i.challenge << ": not in the exporter's table\n";
                        } else ++cmp.extra_dlc;
                        continue;
                    }
                    cmp.row("signup-indicators", i.challenge, indicator_row(i), it->second);
                    theirs.erase(it);
                }
                for (const auto& [key, r] : theirs) {
                    ++cmp.missing;
                    std::cout << "  DIFF signup-indicators " << key << ": only in the exporter's table\n";
                }
                std::cout << "RETAIL_NPCS compared signup-indicators.tsv: " << rows.size() << " exporter rows, " << npcs.indicators.size() << " run-time rows\n";
            }
            if (skate3::io::exists(reference / "signup-characters-keep-others.txt")) {
                std::set<std::string> theirs;
                for (const auto& r : read_tsv(reference / "signup-characters-keep-others.txt"))
                    if (!r.empty()) theirs.insert(r[0]);
                std::size_t only_mine = 0, only_theirs = 0;
                for (const auto& id : npcs.keep_others) only_mine += theirs.contains(id) ? 0 : 1;
                for (const auto& id : theirs) only_theirs += npcs.keep_others.contains(id) ? 0 : 1;
                if (theirs.empty()) cmp.allowed += only_mine; // an export without the local-data field lists none
                else cmp.differences += only_mine;
                cmp.differences += only_theirs;
                std::cout << "RETAIL_NPCS compared keep-others: exporter " << theirs.size() << ", run time " << npcs.keep_others.size() << " (" << only_mine
                          << " only at run time, " << only_theirs << " only in the export)\n";
            }
            if (const auto rows = read_tsv(reference / "mission-dmos.tsv"); !rows.empty()) {
                std::multimap<std::string, std::vector<std::string>> theirs;
                for (const auto& r : rows)
                    if (r.size() >= 2) theirs.emplace(lower(r[0]) + "/" + r[1], r);
                for (const auto& d : dmos) {
                    const auto key = d.group + "/" + d.instance;
                    const auto it = theirs.find(key);
                    if (it == theirs.end()) {
                        ++cmp.extra_dlc;
                        continue;
                    }
                    cmp.row("mission-dmos", key, dmo_row(d), it->second, {}, true);
                    theirs.erase(it);
                }
                for (const auto& [key, r] : theirs) {
                    ++cmp.missing;
                    std::cout << "  DIFF mission-dmos " << key << ": only in the exporter's table\n";
                }
                std::cout << "RETAIL_NPCS compared mission-dmos.tsv: " << rows.size() << " exporter rows, " << dmos.size() << " run-time rows\n";
            }
            std::cout << "RETAIL_NPCS reference: rows equal=" << cmp.same << " rows different=" << cmp.differences << " only in the export=" << cmp.missing
                      << " allowed cell differences=" << cmp.allowed << " (model_category / keep-others) run-time rows outside the export (DLC)=" << cmp.extra_dlc
                      << '\n';
            if (cmp.differences || cmp.missing) return 1;
        }
        std::cout << "RETAIL_NPCS " << (unbuildable ? "FAIL" : "PASS") << ": " << unbuildable << " characters of a challenge without a buildable recipe\n";
        return unbuildable ? 1 : 0;
    } catch (const std::exception& error) {
        std::cerr << "RETAIL_NPCS error: " << error.what() << '\n';
        return 2;
    }
}
