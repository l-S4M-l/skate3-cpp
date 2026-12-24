// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== Console check of the run-time mission NPC tables (challenge/retail_npcs.hpp) over the user's own
// game data. No file is written (except with --build: nothing either, the builds stay in memory).
//
//   skate3_retail_npcs_check <game data folder (with big/ and content/)> [--no-dlc | --dlc-root <dir>]
//                            [--reference <folder with the Python exporters' TSVs>] [--build <repo root>] [--list]
//
// Builds the challenge database, the catalogue and the NPC tables from the retail archives, prints their counts and, for
// ftl_univ_02 (PCU Tour), the sign-up character, the leader, the indicator and the placed props. Every character a challenge
// authors (sign-up characters and leaders) must name a recipe that content/marquee.big holds
// (data/content/recipe/marquee/<recipe>.xml: what tools/deck_viewer/marquee_skater.hpp builds from); with --build each distinct
// recipe is also built in memory (parts, native banks, board; <repo root>/private/character-native-programs.json is the
// build-time shader table the bank builder needs). Exit 0 when all of them resolve (and build), 1 otherwise.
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
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/challenge_db.hpp"
#include "skate3/challenge/retail_catalog.hpp"
#include "skate3/challenge/retail_npcs.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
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
            for (const auto& c : npcs.competitors) std::cout << "COMPETITOR\t" << c.challenge << '\t' << c.district << '\t' << c.index << '\t' << c.ai_record << '\t' << c.recipe << '\t' << c.name << '\n';
        }

        // ---- every authored character must be a recipe the run-time builder has
        std::size_t unbuildable = 0;
        {
            const assets::BigArchive marquee(content / "marquee.big");
            std::map<std::string, std::vector<std::string>> users; // recipe -> challenges
            for (const auto& c : npcs.characters) {
                if (c.recipe.empty()) {
                    ++unbuildable;
                    std::cout << "RETAIL_NPCS FAIL " << c.challenge << '/' << c.index << ' ' << c.entity << ": its livingworld_models record names no recipe\n";
                    continue;
                }
                users[c.recipe].push_back(c.challenge);
            }
            assets::CasBankContextPtr banks;
            if (!build_repo.empty()) banks = assets::load_cas_bank_context(data, build_repo / "private");
            std::size_t built = 0, boards = 0;
            for (const auto& [recipe, challenges] : users) {
                if (!marquee.find("data/content/recipe/marquee/" + recipe + ".xml")) {
                    unbuildable += challenges.size();
                    std::cout << "RETAIL_NPCS FAIL recipe " << recipe << " (" << challenges.size() << " records, first " << challenges.front()
                              << "): content/marquee.big has no data/content/recipe/marquee/" << recipe << ".xml\n";
                    continue;
                }
                if (!banks) continue;
                try {
                    const auto skater = viewer::host::build_marquee_skater(marquee, recipe, *banks);
                    if (!skater.parts || !skater.model.skin || skater.model.skin->joints.size() != skater.model.vertices.size())
                        throw std::runtime_error("no skinned parts");
                    std::string board = "no board in the recipe";
                    if (!skater.board.empty()) {
                        const auto b = viewer::host::marquee_board_model(skater.board, skater.board_albedo, {1.f, 1.f, 1.f, 1.f});
                        board = "board " + std::to_string(b.vertices.size()) + " vertices";
                        ++boards;
                    }
                    ++built;
                    std::cout << "RETAIL_NPCS built " << recipe << ": " << skater.parts << " parts, " << skater.model.vertices.size() << " vertices, "
                              << skater.model.skin->joint_names.size() << " joints, " << skater.banks << " native banks, " << board;
                    for (const auto& n : skater.notes) std::cout << " | " << n;
                    std::cout << '\n';
                } catch (const std::exception& error) {
                    unbuildable += challenges.size();
                    std::cout << "RETAIL_NPCS FAIL recipe " << recipe << " does not build: " << error.what() << '\n';
                }
            }
            std::cout << "RETAIL_NPCS characters: " << users.size() << " distinct recipes, all in content/marquee.big: " << (unbuildable ? "NO" : "yes");
            if (banks) std::cout << "; built in memory " << built << " (" << boards << " with their own board)";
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
        std::cout << "RETAIL_NPCS " << (unbuildable ? "FAIL" : "PASS") << ": " << unbuildable << " authored characters without a buildable recipe\n";
        return unbuildable ? 1 : 0;
    } catch (const std::exception& error) {
        std::cerr << "RETAIL_NPCS error: " << error.what() << '\n';
        return 2;
    }
}
