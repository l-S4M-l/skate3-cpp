// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== The mission NPC tables from the retail files at run time (retail_npcs.hpp). Each rule that is the
// Python exporters' policy rather than a retail fact is cited as `<exporter>.py`.
#include "skate3/challenge/retail_npcs.hpp"
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/park_world_data.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/challenge/graph_data.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <exception>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

namespace skate3::challenge {
namespace {

using assets::attrib_hash64;
using assets::AttribValue;
using Ref = assets::ChallengeDb::Ref;
using Bytes = std::span<const std::uint8_t>;

inline constexpr std::string_view kSkaterCollections = "data/db/skatercollections";
// RECOVERED field / class keys (db.big; names by attrib hash where no string is known)
inline constexpr std::uint64_t kSpawnCharacters = 0x555C505A36C3353Aull;   // challenge_global_data: tGlobalSpawnCharacterInfo[]
inline constexpr std::uint64_t kClassEntities = 0x60D703C77CAB1631ull;     // livingworld_entities
inline constexpr std::uint64_t kEntityModel = 0x7DFFA6187E2DE132ull;       // Model -> livingworld_models
inline constexpr std::uint64_t kEntityAnimation = 0x00367B8F33E79C43ull;   // AnimationInfo -> livingworld_entity_animation
inline constexpr std::uint64_t kModelRecipe = 0x62F7C585686F3371ull;       // livingworld_models: the character recipe name
inline constexpr std::uint64_t kModelCategory = 0xF6897CC7B637850Cull;     // Sk8::LivingWorld::eLivingWorldModelCategory
inline constexpr std::uint64_t kMarqueeRecipe = 0x6C9F05D8DBE7A492ull;     // characters_marquee `recipe`
inline constexpr std::uint64_t kMarqueeRegular = 0xA43E91B7F8380244ull;    // characters_marquee natural stance
inline constexpr std::uint64_t kAiCharacter = 0x4B60FF565334CCD6ull;       // ai_characters -> characters_marquee
inline constexpr std::uint64_t kAiName = 0xF515336391215B3Bull;            // ai_characters: the string id of the name on screen
inline constexpr std::uint64_t kClassIndicator = 0x3297556BECB605E2ull;    // ribbon_indicator
inline constexpr std::uint64_t kIndicatorSpline = 0x8D090C8B5931547Aull;   // -> ribbon_spline
inline constexpr std::uint64_t kIndicatorBillboard = 0x6C09761AE6E69545ull;
inline constexpr std::uint64_t kIndicatorStyle = 0x66FC5F54E2D8B317ull;    // -> visualindicators
inline constexpr std::uint64_t kSplineGuid = 0x1AFE1B981FB92727ull;        // ribbon_spline: UInt64 spline GUID
inline constexpr std::uint64_t kStyleGraph = 0x51573D0DA2F211E1ull;        // visualindicators: Sk8::PointNegGraphData4
inline constexpr std::uint64_t kLocalKeepOthers = 0x16E7E79B28332502ull;   // challenge_local_data Bool

std::string lower(std::string_view text) {
    std::string out(text);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}
std::uint32_t be32(Bytes b, std::size_t at) {
    return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) | std::uint32_t(b[at + 3]);
}
std::uint64_t be64(Bytes b, std::size_t at) { return (std::uint64_t(be32(b, at)) << 32) | be32(b, at + 4); }
float bef(Bytes b, std::size_t at) {
    const std::uint32_t u = be32(b, at);
    float f;
    std::memcpy(&f, &u, 4);
    return f;
}

// A collection another record names. The living-world, marquee and indicator classes live in data/db/skatercollections
// (RECOVERED); ChallengeDb::follow only searches the challenge banks, so: that vault, the referring record's vault, then every
// other vault that is not one challenge's own data (a DLC pack's bank).
Ref find_record(const assets::ChallengeDb& db, std::uint64_t class_key, std::uint64_t key, const std::string& from_vault) {
    if (key == 0) return {};
    if (auto ref = db.find(kSkaterCollections, class_key, key)) return ref;
    if (!from_vault.empty())
        if (auto ref = db.find(from_vault, class_key, key)) return ref;
    for (const auto& info : db.vaults()) {
        if (info.path.find("/challenge_local_data/") != std::string::npos || info.path.find("/challenge_stategraph/") != std::string::npos) continue;
        if (auto ref = db.find(info.path, class_key, key)) return ref;
    }
    return {};
}
// The field through the record's own class inheritance inside its vault (AttribDatabase::resolve_field), nullptr when no
// collection of the chain has it.
const AttribValue* chain_field(const Ref& ref, std::uint64_t key) {
    if (!ref) return nullptr;
    try {
        if (const auto found = ref.db->resolve_field(*ref.collection, key)) return found->value;
    } catch (const std::exception&) { // a parent the vault does not hold: the record's own value
    }
    return ref.collection->own(key);
}
// Every collection of a class outside the challenges' own vaults (db.big and the DLC packs).
template <class Use> void for_each_record(const assets::ChallengeDb& db, std::uint64_t class_key, const Use& use) {
    for (const auto& info : db.vaults()) {
        if (info.path.find("/challenge_local_data/") != std::string::npos || info.path.find("/challenge_stategraph/") != std::string::npos) continue;
        const auto* vault = db.vault(info.path);
        if (!vault) continue;
        for (const auto& c : vault->collections())
            if (c.class_key == class_key) use(Ref{vault, &c, info.path});
    }
}
// {class, key} of a reference value: Attrib::RefSpec (24 bytes: class, key, extra) or Attrib::Gen::ClassRefSpec_<class>
// (16 bytes: the key first; the class is fixed by the type).
struct Named {
    std::uint64_t class_key{}, key{};
};
std::optional<Named> reference(const AttribValue* value, std::uint64_t class_of_short_form) {
    if (!value || value->array) return std::nullopt;
    if (value->raw.size() >= 24) return Named{be64(value->raw, 0), be64(value->raw, 8)};
    if (value->raw.size() >= 8) return Named{class_of_short_form, be64(value->raw, 0)};
    return std::nullopt;
}
std::string text_field(const Ref& ref, std::uint64_t key) {
    const auto* value = chain_field(ref, key);
    return value && value->is_text() && !value->array ? value->text() : std::string();
}

// Collection names. A key is attrib_hash64(collection name); the names themselves are only in the summary reports beside the
// vaults, which ChallengeDb does not keep: a name the vault's own strings do not hold is taken from `candidates`.
struct Names {
    std::string of(const Ref& ref, std::span<const std::string_view> candidates = {}) const {
        if (!ref) return {};
        const auto key = ref.collection->key;
        if (const auto* s = ref.db->names().find(key)) return *s;
        for (const auto c : candidates)
            if (attrib_hash64(c) == key) return std::string(c);
        return assets::attrib_hex_name(key);
    }
};

bool is_arena(Bytes a) {
    static constexpr std::uint8_t magic[7] = {0x89, 'R', 'W', '4', 'x', 'b', '2'};
    return a.size() >= 0x34 && std::equal(std::begin(magic), std::end(magic), a.begin());
}
// export_mission_dmos.py `name_parts.instance`: the authored "<instance>_0x<guid>:0x<model>::[...]_HighLOD" up to its ids.
std::string instance_name(std::string_view name) {
    for (std::size_t at = name.find("_0x"); at != std::string_view::npos; at = name.find("_0x", at + 1))
        if (at + 3 < name.size() && std::isxdigit(static_cast<unsigned char>(name[at + 3]))) return std::string(name.substr(0, at));
    return std::string(name.substr(0, name.find(':')));
}

} // namespace

std::vector<std::string> competitor_names(const assets::ChallengeDb& db, const Ref& global_data, std::uint64_t list) {
    std::vector<std::string> out;
    if (!global_data) return out;
    if (const auto* value = db.field(global_data, list); value && value->array)
        for (const auto& item : value->array->items) // {string pointer, type 0 = a name (the only type the retail lists hold)}
            out.push_back(item.size() == 8 && be32(item, 0) < value->heap.size() ? value->heap_string(be32(item, 0)) : std::string());
    return out;
}

bool goofy_vs_regular(const assets::ChallengeDb& db, const Ref& global_data) {
    const auto* value = global_data ? db.field(global_data, kIsGoofyVsRegular) : nullptr;
    return value && !value->array && !value->raw.empty() && value->raw[0] != 0;
}

std::unordered_map<std::string, Ref> ai_characters(const assets::ChallengeDb& db) {
    std::unordered_map<std::string, Ref> out;
    for_each_record(db, attrib_hash64("ai_characters"), [&](const Ref& ref) {
        if (auto name = text_field(ref, attrib_hash64("name")); !name.empty()) out.insert_or_assign(std::move(name), ref);
    });
    return out;
}

std::string ai_character_name_id(const Ref& ai_character) { return text_field(ai_character, kAiName); }

const SpawnCharacter* RetailNpcs::leader(std::string_view challenge) const {
    const auto wanted = lower(challenge);
    for (const auto& l : leaders)
        if (l.index == 0 && lower(l.challenge) == wanted) return &l;
    return nullptr;
}

RetailNpcs build_retail_npcs(const assets::ChallengeDb& db, const RetailCatalogStats& spatial) {
    RetailNpcs out;
    Names names;
    static constexpr std::array<std::string_view, 5> kAnimSets{"marquee", "marquee_board", "marquee_horn", "marquee_photographer", "default"};
    static constexpr std::array<std::string_view, 28> kIndicators{
        "signup", "hallofmeat", "spotphoto", "pro", "tutorial", "spotfilm", "teleport", "arrow", "race", "ownthelot", "jam", "1up",
        "besttrick", "follow", "gvr", "demo", "default", "missing", "skull", "cameraarrow", "5pointstar", "lightbulb", "filmstriparrow",
        "8pointstar", "crownontrucks", "followarrow", "smallarrow", "lesswiggle"};

    std::unordered_map<std::string, std::uint32_t> mission_locator_by_name; // lower-case name -> the first mission group locator of that name
    for (std::uint32_t i = 0; i < spatial.mission_locator_rows.size(); ++i) mission_locator_by_name.emplace(lower(spatial.mission_locator_rows[i].name), i);
    std::unordered_map<std::string, std::vector<std::uint32_t>> locators_by_name;
    for (std::uint32_t i = 0; i < spatial.locators.size(); ++i) locators_by_name[spatial.locators[i].name].push_back(i);

    // characters_marquee: recipe -> natural stance (the leader's GetCACSettings 82590B50 input); a DLC character's record is in
    // his pack's own vault (danny_way_vert: data/db/dlc_danny_way_park)
    std::unordered_map<std::string, bool> regular_of;
    for_each_record(db, attrib_hash64("characters_marquee"), [&](const Ref& ref) {
        const auto recipe = text_field(ref, kMarqueeRecipe);
        const auto* stance = chain_field(ref, kMarqueeRegular);
        if (!recipe.empty() && stance && !stance->raw.empty()) regular_of.try_emplace(recipe, stance->raw[0] != 0);
    });
    if (!db.vault(kSkaterCollections)) out.warnings.push_back("db.big has no data/db/skatercollections vault: no entity resolves");
    const auto ai_records = ai_characters(db);
    const auto describe = [&](SpawnCharacter& c, const Ref& entity) { // from its livingworld_entities record
        c.entity = text_field(entity, attrib_hash64("Name"));
        if (c.entity.empty()) c.entity = names.of(entity);
        if (const auto anim = reference(chain_field(entity, kEntityAnimation), attrib_hash64("livingworld_entity_animation"))) {
            const Ref animation = find_record(db, anim->class_key, anim->key, entity.vault);
            c.anim_set = names.of(animation, kAnimSets);
            if (const auto* idles = chain_field(animation, attrib_hash64("IdleBasicCyc"))) {
                const auto add = [&](Bytes attributes) {
                    if (attributes.size() >= 4)
                        if (const auto pointer = be32(attributes, 0)) c.idle_clips.push_back(idles->heap_string(pointer));
                };
                if (idles->array)
                    for (const auto& element : idles->array->items) add(element);
                else
                    add(idles->raw);
            }
        }
        if (c.anim_set.empty()) c.anim_set = "-";
        if (const auto model_ref = reference(chain_field(entity, kEntityModel), attrib_hash64("livingworld_models"))) {
            if (const Ref model = find_record(db, model_ref->class_key, model_ref->key, entity.vault)) {
                c.recipe = text_field(model, kModelRecipe);
                const std::string marquee_name = c.entity + "_marquee";
                const std::array<std::string_view, 3> model_names{c.entity, c.recipe, marquee_name};
                c.model = names.of(model, model_names);
                // RECOVERED: the category is the model's own or its parents' (class inheritance; every marquee model
                // inherits 1 from livingworld_models `marquee`). export_signup_characters.py walks parents by key across
                // classes (INFERRED there) and so lands on `default`'s 5 for most of them.
                if (const auto* category = chain_field(model, kModelCategory); category && category->raw.size() >= 4)
                    c.model_category = be32(category->raw, 0);
            } else {
                out.warnings.push_back(c.challenge + "/" + std::to_string(c.index) + ": " + c.entity + "'s livingworld_models record does not resolve");
            }
        }
        if (const auto stance = regular_of.find(c.recipe); stance != regular_of.end()) c.regular = stance->second;
    };

    std::unordered_set<std::string> seen;
    for (const auto& spot : spatial.spots) {
        if (!spot.shipped || !seen.insert(lower(spot.id)).second) continue; // a pack's copies of the main bank's templates
        const auto records = find_challenge(db, spot.id);
        if (!records || !records->global_data) continue;
        const Ref& global = records->global_data;

        // ---- the competitors (and the lists that stand in for them)
        const auto add_list = [&](std::vector<Competitor>& to, const char* label, std::uint64_t list) {
            std::uint32_t index = 0;
            for (auto& name : competitor_names(db, global, list)) {
                Competitor c;
                c.challenge = spot.id;
                c.list = label;
                c.index = index++;
                c.district = spot.world_stream;
                c.ai_record = std::move(name);
                if (const auto found = ai_records.find(c.ai_record); found != ai_records.end()) {
                    c.in_retail = true;
                    const Ref& ai = found->second;
                    c.name = ai_character_name_id(ai);
                    if (const auto marquee = reference(chain_field(ai, kAiCharacter), attrib_hash64("characters_marquee")))
                        if (const Ref character = find_record(db, marquee->class_key, marquee->key, ai.vault)) {
                            c.recipe = text_field(character, kMarqueeRecipe);
                            if (const auto stance = regular_of.find(c.recipe); stance != regular_of.end()) c.regular = stance->second;
                        }
                    if (c.recipe.empty()) out.warnings.push_back(spot.id + ": competitor " + c.ai_record + " names no character recipe");
                }
                to.push_back(std::move(c));
            }
        };
        if (goofy_vs_regular(db, global)) {
            add_list(out.competitors, "regular team", kRegularTeam);
            add_list(out.competitors, "goofy team", kGoofyTeam);
        } else add_list(out.competitors, "Competitors", attrib_hash64("Competitors"));
        add_list(out.online_competitors, "online", kOnlineCompetitors);

        // ---- the spawn records (export_character_spawns.py + export_signup_characters.py)
        if (const auto* value = db.field(global, kSpawnCharacters); value && value->array) {
            std::uint32_t index = 0;
            for (const auto& item : value->array->items) {
                SpawnCharacter c;
                c.challenge = spot.id;
                c.index = index++;
                c.district = spot.world_stream;
                c.package = spot.package;
                c.matrix[0] = c.matrix[5] = c.matrix[10] = c.matrix[15] = 1.f;
                if (item.size() < 40) {
                    out.warnings.push_back(spot.id + ": a spawn record of " + std::to_string(item.size()) + " bytes (40 expected)");
                    continue;
                }
                const std::uint64_t class_key = be64(item, 0), key = be64(item, 8);
                const std::uint32_t location = be32(item, 24), alternate = be32(item, 32);
                c.on_start_type = be32(item, 28);
                if (location) c.locator = value->heap_string(location);
                if (alternate) c.alternate_locator = value->heap_string(alternate);
                // OnStart 2: the character stands at this locator while his challenge runs (the photographers' shooting spot)
                if (const auto found = mission_locator_by_name.find(lower(c.alternate_locator)); !c.alternate_locator.empty() && found != mission_locator_by_name.end()) {
                    c.alternate_matrix = spatial.mission_locator_rows[found->second].matrix;
                    c.alternate_located = true;
                }
                // export_character_spawns.py: the locators of that name, in the challenge's world stream when it has one
                if (const auto found = locators_by_name.find(c.locator); !c.locator.empty() && found != locators_by_name.end()) {
                    std::vector<std::uint32_t> candidates;
                    const std::string district = lower(c.district);
                    for (const auto i : found->second) {
                        const auto& l = spatial.locators[i];
                        if (l.package != -1 && l.package != spot.package) continue;
                        if (district.empty() || lower(l.district) == district) candidates.push_back(i);
                    }
                    if (!candidates.empty()) {
                        c.located = true;
                        c.unique = candidates.size() == 1;
                        const auto& m = spatial.locators[candidates.front()].matrix;
                        for (std::size_t k = 0; k < 16; ++k) c.matrix[k] = static_cast<float>(m[k]);
                    }
                }
                const Ref entity = class_key == kClassEntities ? find_record(db, class_key, key, global.vault) : Ref{};
                if (!entity) {
                    out.warnings.push_back(spot.id + "/" + std::to_string(c.index) + ": the spawn record's entity " + assets::attrib_hex_name(key) +
                                           " is not a livingworld_entities record of any vault");
                    out.characters.push_back(std::move(c));
                    continue;
                }
                describe(c, entity);
                out.characters.push_back(std::move(c));
            }
        }

        // ---- the leaders (export_mission_leaders.py: the records of the follow_the_leaders challenges)
        if (spot.template_name == "follow_the_leaders")
            for (const auto& c : out.characters)
                if (c.challenge == spot.id) out.leaders.push_back(c);

        // ---- IsAllowedToSpawnWithCurrentChallengeState 82556A68 (export_signup_characters.py keep-others)
        if (records->local_data)
            if (const auto* keep = db.field(records->local_data, kLocalKeepOthers); keep && !keep->array && !keep->raw.empty() && keep->raw[0] == 0)
                out.keep_others.insert(spot.id);

        // ---- the sign-up indicator (export_signup_indicators.py)
        const auto indicator_ref = reference(db.field(global, attrib_hash64("SignUpIndicator")), kClassIndicator);
        if (!indicator_ref || indicator_ref->key == 0) continue;
        const Ref indicator = find_record(db, kClassIndicator, indicator_ref->key, global.vault);
        if (!indicator) {
            out.warnings.push_back(spot.id + ": SignUpIndicator " + assets::attrib_hex_name(indicator_ref->key) + " is not a ribbon_indicator of any vault");
            continue;
        }
        SignupIndicator row;
        row.challenge = spot.id;
        row.indicator = names.of(indicator, kIndicators);
        row.indicator_key = indicator.collection->key;
        std::optional<std::uint64_t> guid;
        if (const auto spline_ref = reference(chain_field(indicator, kIndicatorSpline), attrib_hash64("ribbon_spline")))
            if (const Ref spline = find_record(db, spline_ref->class_key, spline_ref->key, indicator.vault)) {
                row.spline = names.of(spline, kIndicators);
                if (const auto* g = chain_field(spline, kSplineGuid); g && !g->array && g->raw.size() >= 8) guid = be64(g->raw, 0);
            }
        if (const auto* offset = chain_field(indicator, attrib_hash64("Offset")); offset && !offset->array && offset->raw.size() >= 12)
            for (std::size_t k = 0; k < 3; ++k) row.offset[k] = bef(offset->raw, 4 * k);
        if (const auto* billboard = chain_field(indicator, kIndicatorBillboard); billboard && !billboard->raw.empty()) row.billboard = billboard->raw[0] != 0;
        row.style = "-";
        if (const auto style_ref = reference(chain_field(indicator, kIndicatorStyle), attrib_hash64("visualindicators")))
            if (const Ref style = find_record(db, style_ref->class_key, style_ref->key, indicator.vault)) {
                row.style = names.of(style, kIndicators);
                row.style_key = style.collection->key;
                if (const auto* graph = chain_field(style, kStyleGraph); graph && !graph->array && graph->raw.size() >= 32)
                    for (std::size_t k = 0; k < 4; ++k) row.graph[k] = bef(graph->raw, 4 * (4 + k));
            }
        if (!guid || spot.location_matches.empty()) {
            out.skipped_indicators.push_back(spot.id + ": " + row.indicator + " (guid " + (guid ? std::to_string(*guid) : std::string("None")) + ", locator " +
                                             (spot.location_matches.empty() ? "False" : "True") + ")");
            continue;
        }
        row.spline_guid = *guid;
        const auto& locator = spatial.locators[spot.location_matches.front()];
        row.district = spot.world_stream;
        row.locator = locator.name;
        for (std::size_t k = 0; k < 16; ++k) row.matrix[k] = static_cast<float>(locator.matrix[k]);
        out.indicators.push_back(std::move(row));
    }
    // ---- the only world script in a district's own stream (DIST_SkateSchool): Coach Frank stands at this locator while no challenge
    // runs (skate_school/onload, /oncommand_shutdownmainactivity: 828A8610; gone with /oncommand_startmainactivity: 828A85D8)
    if (const auto found = locators_by_name.find("tut_sksc_coach_frank"); found != locators_by_name.end())
        if (const Ref entity = find_record(db, kClassEntities, attrib_hash64("skate_coach"), {})) {
            const auto& l = spatial.locators[found->second.front()];
            SpawnCharacter c;
            c.district = l.district;
            c.locator = l.name;
            c.located = c.unique = true;
            for (std::size_t k = 0; k < 16; ++k) c.matrix[k] = static_cast<float>(l.matrix[k]);
            describe(c, entity);
            out.characters.push_back(std::move(c));
        }
    std::stable_sort(out.leaders.begin(), out.leaders.end(),
                     [](const SpawnCharacter& a, const SpawnCharacter& b) { return std::tie(a.challenge, a.index) < std::tie(b.challenge, b.index); });
    return out;
}

std::vector<std::string> mission_dmo_groups(const std::filesystem::path& content_dir, const std::vector<std::filesystem::path>& dlc_bigs) {
    std::vector<std::string> out;
    std::unordered_set<std::string> seen;
    const auto scan = [&](const std::filesystem::path& big) {
        try {
            const assets::BigArchive archive(big);
            for (const auto& e : archive.entries()) {
                const std::string path = lower(e.path);
                static constexpr std::string_view prefix = "data/content/missions/";
                if (!path.starts_with(prefix) || !path.ends_with("_sim.xst")) continue;
                const auto slash = path.find('/', prefix.size());
                if (slash == std::string::npos || path.find('/', slash + 1) != std::string::npos) continue;
                auto group = path.substr(prefix.size(), slash - prefix.size());
                if (seen.insert(group).second) out.push_back(std::move(group));
            }
        } catch (const std::exception&) {
        }
    };
    scan(content_dir / "missions.big");
    for (const auto& pack : dlc_bigs) scan(pack);
    return out;
}

std::vector<MissionDmo> load_mission_dmos(const std::filesystem::path& content_dir, const std::vector<std::filesystem::path>& dlc_bigs,
                                          std::string_view group) {
    std::vector<MissionDmo> out;
    const std::string group_name = lower(group);
    const auto read = [&](const std::filesystem::path& big) {
        try {
            assets::WorldArchive world(assets::WorldStreamLocation{big, "data/content/missions/" + group_name});
            world.for_each_asset("Sim", 0, [&](const assets::StreamAsset& asset) {
                if (!is_arena(asset.data)) return;
                try {
                    for (const auto& d : assets::parse_arena_dmos(asset.data)) {
                        MissionDmo m;
                        m.group = group_name;
                        m.name = d.name;
                        m.instance = instance_name(d.name);
                        m.model_id = d.model;
                        m.guid = d.guid;
                        m.script_guid = d.id_a;
                        m.origin = d.rows[3];
                        for (std::size_t r = 0; r < 3; ++r) m.axes[r] = d.rows[r];
                        m.aabb_min = d.aabb_min;
                        m.aabb_max = d.aabb_max;
                        out.push_back(std::move(m));
                    }
                } catch (const std::exception&) { // an arena whose DMO record does not parse places nothing
                }
            });
            return true;
        } catch (const std::exception&) { // the archive has no such group
            return false;
        }
    };
    if (read(content_dir / "missions.big")) return out;
    for (const auto& pack : dlc_bigs)
        if (read(pack)) break;
    return out;
}

} // namespace skate3::challenge
