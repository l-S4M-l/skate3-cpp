#pragma once
// ==== career story ==== The mission NPC tables the deck viewer consumes: who stands at each challenge's sign-up, the
// follow-the-leader riders, the sign-up indicators (emblems), the challenges whose run lets the other sign-up characters stay,
// and each mission group's placed props.
//
// By default they are built at run time from the user's retail files (challenge/retail_npcs.hpp: db.big, the DLC packs,
// content/global_locators, content/missions.big) and nothing under private/missions or private/npcs is read. The converted
// sidecars (private/missions/signup-characters.tsv, mission-leaders.tsv, signup-indicators.tsv, mission-dmos.tsv,
// signup-characters-keep-others.txt: tools/mission_data/export_*.py) are only read by `legacy_mission_npc_tables`, the
// --mission-bundle path (the old converted bundle), where they belong to the same converted data set.
#include "skate3/io/long_path.hpp"
#if defined(SKATE3_HAS_CHALLENGE)
#include "skate3/challenge/retail_npcs.hpp"
#endif
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::viewer::host {

struct MissionNpcTables {
    // One Sk8::Challenge::tGlobalSpawnCharacterInfo record (research/CHALLENGE_SIGNUP_CHARACTERS.md).
    struct Character {
        std::string challenge;
        int index = 0;
        std::string entity;                 // livingworld_entities name
        int on_start = 0;                   // 0 Remove, 1 Keep, 2 AlternateLocation
        std::string anim_set;               // marquee, marquee_board, marquee_horn, marquee_photographer
        int model_category = 0;             // eLivingWorldModelCategory
        std::string district, locator;
        std::array<float, 16> matrix{};     // row major, translation in row 3
        std::optional<std::array<float, 16>> alternate; // OnStart 2: his AlternateLocation locator (retail tables)
        std::string model;                  // livingworld_models name
        std::string recipe;                 // the marquee.big recipe (retail tables); "" in the legacy tables
        std::optional<bool> regular;        // natural stance (retail tables: characters_marquee)
    };
    struct Emblem {
        std::string id, district;
        std::uint64_t guid = 0, indicator = 0;
        std::array<float, 3> at{};          // locator translation + the indicator's Offset
    };
    struct Prop {
        std::string group, instance;
        std::uint64_t model = 0;
        std::uint64_t script_guid = 0; // the GUID the challenge scripts name the prop by (retail archives only)
        std::array<float, 3> origin{};
        std::array<std::array<float, 3>, 3> rows{}; // local x, y, z axes in world space
    };

    bool retail = false;                    // built from the retail archives at run time
    std::string source;                     // for the log
    std::vector<Character> signups;         // the records with a locator
    std::vector<Character> leaders;         // the follow challenges' records (index 0 = the rider the player follows)
    // ==== career story ==== the challenges' competitors (challenge::Competitor: contests, races, 1-Ups, pro films); retail tables only
    std::vector<challenge::Competitor> competitors;
    std::vector<Emblem> emblems;
    std::set<std::string> keep_others;
    // The placed props of a mission group (lower-case name); empty when it places none.
    std::function<std::vector<Prop>(const std::string& group)> group_props;

    static std::string lower(std::string_view text) {
        std::string out(text);
        for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return out;
    }
    const Character* leader(std::string_view challenge) const {
        const auto wanted = lower(challenge);
        for (const auto& l : leaders)
            if (l.index == 0 && lower(l.challenge) == wanted) return &l;
        return nullptr;
    }
    // The rider to load when no follow challenge is named (the leader model is loaded once per scene: HOST limit): the index-0
    // leader that most of `district`'s follow challenges share, the first by challenge id on a tie; nullptr when it has none.
    const Character* district_leader(std::string_view district) const {
        const auto wanted = lower(district);
        std::map<std::string, std::size_t> count;
        for (const auto& l : leaders)
            if (l.index == 0 && lower(l.district) == wanted) ++count[l.entity];
        const Character* best = nullptr;
        for (const auto& l : leaders)
            if (l.index == 0 && lower(l.district) == wanted && (!best || count[l.entity] > count[best->entity])) best = &l;
        return best;
    }
    // The props of a challenge: its own group and the group its Location names (S3MIS020 asset_group), each row once.
    std::vector<Prop> props(const std::string& challenge, const std::string& asset_group) const {
        std::vector<Prop> out;
        if (!group_props || challenge.empty()) return out;
        out = group_props(lower(challenge));
        if (!asset_group.empty() && lower(asset_group) != lower(challenge))
            for (auto& p : group_props(lower(asset_group))) out.push_back(std::move(p));
        return out;
    }
};

// The converted sidecars (the --mission-bundle path only). `resolve`: the viewer's resolve_demo_asset.
template <class Resolve> MissionNpcTables legacy_mission_npc_tables(const Resolve& resolve) {
    MissionNpcTables out;
    out.source = "private/missions/*.tsv (converted sidecars, --mission-bundle path)";
    const auto rows_of = [&](const char* file) {
        std::vector<std::vector<std::string>> rows;
        skate3::io::ifstream in(resolve(file));
        for (std::string line; std::getline(in, line);) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            std::vector<std::string> cells;
            std::istringstream ls(line);
            for (std::string c; std::getline(ls, c, '\t');) cells.push_back(c);
            rows.push_back(std::move(cells));
        }
        return rows;
    };
    for (const auto& c : rows_of("private/missions/signup-characters.tsv")) {
        if (c.size() < 24) continue;
        MissionNpcTables::Character r;
        r.challenge = c[0]; r.index = std::stoi(c[1]); r.entity = c[2]; r.on_start = std::stoi(c[3]); r.anim_set = c[4];
        r.model_category = std::stoi(c[5]); r.district = c[6]; r.locator = c[7];
        for (int k = 0; k < 16; ++k) r.matrix[static_cast<std::size_t>(k)] = std::stof(c[static_cast<std::size_t>(8 + k)]);
        r.model = c.size() > 24 ? c[24] : c[2];
        out.signups.push_back(std::move(r));
    }
    for (const auto& c : rows_of("private/missions/mission-leaders.tsv")) {
        if (c.size() < 3) continue;
        MissionNpcTables::Character r;
        r.challenge = c[0]; r.index = std::stoi(c[1]); r.entity = c[2]; r.model = c[2];
        if (c.size() > 3 && !c[3].empty()) r.on_start = std::stoi(c[3]);
        if (c.size() > 4) r.locator = c[4];
        out.leaders.push_back(std::move(r));
    }
    for (const auto& c : rows_of("private/missions/signup-indicators.tsv")) {
        if (c.size() < 33) continue;
        MissionNpcTables::Emblem e;
        e.id = c[0]; e.district = c[13]; e.guid = std::stoull(c[3], nullptr, 16); e.indicator = std::stoull(c[31], nullptr, 16);
        for (std::size_t k = 0; k < 3; ++k) e.at[k] = std::stof(c[15 + 12 + k]) + std::stof(c[4 + k]); // locator translation (row 3) + Offset (world)
        out.emblems.push_back(std::move(e));
    }
    for (const auto& c : rows_of("private/missions/signup-characters-keep-others.txt"))
        if (!c.empty()) out.keep_others.insert(c[0]);
    auto props = std::make_shared<std::vector<MissionNpcTables::Prop>>();
    for (const auto& f : rows_of("private/missions/mission-dmos.tsv")) {
        if (f.size() != 15) continue;
        MissionNpcTables::Prop p;
        p.group = MissionNpcTables::lower(f[0]); p.instance = f[1]; p.model = std::stoull(f[2], nullptr, 16);
        for (std::size_t k = 0; k < 3; ++k) p.origin[k] = std::stof(f[3 + k]);
        for (std::size_t r = 0; r < 3; ++r) for (std::size_t k = 0; k < 3; ++k) p.rows[r][k] = std::stof(f[6 + r * 3 + k]);
        props->push_back(std::move(p));
    }
    out.group_props = [props](const std::string& group) {
        std::vector<MissionNpcTables::Prop> found;
        for (const auto& p : *props) if (p.group == group) found.push_back(p);
        return found;
    };
    return out;
}

#if defined(SKATE3_HAS_CHALLENGE)
// The run-time tables (challenge::build_retail_npcs over the retail archives). The props of a group are read from
// content/missions.big (else the DLC pack holding it) the first time a challenge asks for them and kept for the process.
inline MissionNpcTables retail_mission_npc_tables(const challenge::RetailNpcs& npcs, std::filesystem::path content_dir,
                                                  std::vector<std::filesystem::path> dlc_bigs) {
    MissionNpcTables out;
    out.retail = true;
    out.source = "retail archives (db.big, DLC packs, content/global_locators, content/missions.big)";
    const auto character = [](const challenge::SpawnCharacter& c) {
        MissionNpcTables::Character r;
        r.challenge = c.challenge; r.index = static_cast<int>(c.index); r.entity = c.entity; r.on_start = static_cast<int>(c.on_start_type);
        r.anim_set = c.anim_set; r.model_category = static_cast<int>(c.model_category); r.district = c.district; r.locator = c.locator;
        r.matrix = c.matrix; r.model = c.model; r.recipe = c.recipe; r.regular = c.regular;
        if (c.alternate_located) r.alternate = c.alternate_matrix;
        return r;
    };
    for (const auto& c : npcs.characters) if (c.located) out.signups.push_back(character(c));
    for (const auto& c : npcs.leaders) out.leaders.push_back(character(c));
    out.competitors = npcs.competitors;
    for (const auto& i : npcs.indicators) {
        MissionNpcTables::Emblem e;
        e.id = i.challenge; e.district = i.district; e.guid = i.spline_guid; e.indicator = i.indicator_key;
        for (std::size_t k = 0; k < 3; ++k) e.at[k] = i.matrix[12 + k] + i.offset[k]; // locator translation (row 3) + Offset (world)
        out.emblems.push_back(std::move(e));
    }
    out.keep_others = npcs.keep_others;
    auto cache = std::make_shared<std::map<std::string, std::vector<MissionNpcTables::Prop>>>();
    out.group_props = [cache, content_dir = std::move(content_dir), dlc_bigs = std::move(dlc_bigs)](const std::string& group) {
        const auto found = cache->find(group);
        if (found != cache->end()) return found->second;
        std::vector<MissionNpcTables::Prop> props;
        for (const auto& d : challenge::load_mission_dmos(content_dir, dlc_bigs, group)) {
            MissionNpcTables::Prop p;
            p.group = d.group; p.instance = d.instance; p.model = d.model_id; p.script_guid = d.script_guid; p.origin = d.origin; p.rows = d.axes;
            props.push_back(std::move(p));
        }
        return cache->emplace(group, std::move(props)).first->second;
    };
    return out;
}
#endif

} // namespace skate3::viewer::host
