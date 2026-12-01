#pragma once
// Builds the scoring module's inputs from the user's own game files:
//  - tuning: scoring2_general / scoring2_states layout images from the gameplay vault (db.big), read at TU3's offsets;
//  - trick database: every scoring_trick collection, keyed by its lower-cased name (TrickScoringSettings 82DA2340);
//  - scorable catalog: TU3's static gScorableInfo table (0x820862A8, 332 x 24 bytes) from the user's TU3 image
//    (private/menu/tu3-mapped.bin, written by tools/prepare_tu3.py).
// Joins skate3_assets (vault reader) and skate3_core (scoring engine), which do not depend on each other.
#include "skate3/assets/scoring_vault.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/scoring.hpp"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace skate3::viewer {

// Tricks.DidSpecificTrickGroup membership (challenge_trick_group): a trick collection belongs to a group when it,
// or one of its scoring_trick ancestors, is a member of that group or of any descendant group. The descendant rule
// follows the data (e.g. "grinds" has no own members, its child "just_slides" lists the slides); INFERRED.
class TrickGroups {
public:
    void build(const assets::ScoringVault& v) {
        std::map<std::string, std::string> trick_parent;
        for (const auto& t : v.tricks) trick_parent[t.collection] = t.parent;
        std::map<std::string, std::set<std::string>> direct; // member collection -> groups listing it (with ancestors)
        for (const auto& [name, g] : v.trick_groups)
            for (const auto& member : g.members) {
                std::string group = name;
                for (int depth = 0; !group.empty() && depth < 32; ++depth) {
                    direct[member].insert(group);
                    const auto it = v.trick_groups.find(group);
                    group = it == v.trick_groups.end() ? std::string() : it->second.parent;
                }
            }
        groups_.clear();
        for (const auto& t : v.tricks) {
            auto& out = groups_[t.collection];
            std::string c = t.collection;
            for (int depth = 0; !c.empty() && depth < 32; ++depth) {
                if (const auto it = direct.find(c); it != direct.end()) out.insert(it->second.begin(), it->second.end());
                const auto p = trick_parent.find(c);
                c = p == trick_parent.end() ? std::string() : p->second;
            }
        }
        group_count_ = v.trick_groups.size();
    }
    const std::set<std::string>& of(const std::string& trick_collection) const {
        static const std::set<std::string> none;
        const auto it = groups_.find(trick_collection);
        return it == groups_.end() ? none : it->second;
    }
    std::size_t group_count() const { return group_count_; }
private:
    std::map<std::string, std::set<std::string>> groups_;
    std::size_t group_count_ = 0;
};

// gScorableInfo (RECOVERED layout: u32 id, i32 link0 (convert-from), i32 link1, u32 category, u32 trick type,
// char* name). Returns an empty catalog when the image is missing or does not hold the table at that address.
inline scoring::ScorableCatalog load_scorable_catalog(std::span<const std::uint8_t> d) {
    scoring::ScorableCatalog out;
    constexpr std::uint32_t base = 0x82000000u, table = 0x820862A8u;
    const auto u32 = [&](std::uint32_t a) -> std::optional<std::uint32_t> {
        if (a < base || a - base + 4 > d.size()) return std::nullopt;
        const auto i = a - base;
        return (std::uint32_t{d[i]} << 24) | (std::uint32_t{d[i + 1]} << 16) | (std::uint32_t{d[i + 2]} << 8) | d[i + 3];
    };
    scoring::ScorableCatalog built;
    for (std::uint32_t k = 0; k < static_cast<std::uint32_t>(scoring::kScorableCount); ++k) {
        const std::uint32_t e = table + 24 * k;
        const auto id = u32(e), l0 = u32(e + 4), l1 = u32(e + 8), category = u32(e + 12), type = u32(e + 16), name = u32(e + 20);
        if (!id || *id != k || !l0 || !l1 || !category || !type || !name || *category > 6u || *type > 13u) return out;
        scoring::ScorableInfo s;
        s.id = static_cast<scoring::ScorableId>(k);
        s.link0 = static_cast<scoring::ScorableId>(static_cast<std::int32_t>(*l0));
        s.link1 = static_cast<scoring::ScorableId>(static_cast<std::int32_t>(*l1));
        s.category = static_cast<scoring::Category>(*category);
        s.type = static_cast<scoring::TrickType>(*type);
        for (std::uint32_t a = *name; a >= base && a - base < d.size() && d[a - base]; ++a) s.name.push_back(static_cast<char>(d[a - base]));
        built.set(s);
    }
    return built;
}

inline scoring::ScorableCatalog load_scorable_catalog(const std::filesystem::path& tu3_image) {
    skate3::io::ifstream in(tu3_image, std::ios::binary);
    if (!in) return {};
    const std::vector<std::uint8_t> bytes = skate3::io::read_rest(in);
    return load_scorable_catalog(bytes);
}

struct RetailScoring {
    scoring::ScoringTuning tuning;
    scoring::TrickDatabase tricks;
    scoring::ScorableCatalog catalog;
    bool tuning_ok = false;
    std::size_t trick_count = 0;
    TrickGroups trick_groups;
    std::vector<assets::ScoringVaultClass::Threshold> thresholds; // big-trick thresholds by EScoreThresholdType
    bool ready() const { return tuning_ok && catalog.loaded() && trick_count > 0; }
};

inline std::uint32_t layout_u32(const std::vector<std::uint8_t>& l, std::size_t o) {
    return o + 4 <= l.size() ? (std::uint32_t{l[o]} << 24) | (std::uint32_t{l[o + 1]} << 16) | (std::uint32_t{l[o + 2]} << 8) | l[o + 3] : 0u;
}

inline void fill_retail_scoring(const assets::ScoringVault& v, RetailScoring& out) {
    out.thresholds = v.general.thresholds;
    out.trick_groups.build(v);
    out.tuning_ok = scoring::ScoringTuning::from_layout(v.general.layout, v.states.layout, out.tuning);
    for (const auto& t : v.tricks) {
        // TrickScoringSettings::Set 82DA2340 layout reads.
        scoring::TrickSettings s;
        s.name = t.collection;
        if (t.layout.size() >= 192) {
            const auto& l = t.layout;
            s.id = static_cast<scoring::ScorableId>(static_cast<std::int32_t>(layout_u32(l, 0x88)));
            s.base_score = static_cast<std::int32_t>(layout_u32(l, 0xA0));
            s.type = static_cast<scoring::TrickType>(layout_u32(l, 0x70) % static_cast<std::uint32_t>(scoring::kTrickTypeCount));
            s.fakie_variant = static_cast<scoring::ScorableId>(static_cast<std::int32_t>(layout_u32(l, 0x98)));
            s.difficulty = static_cast<std::int32_t>(layout_u32(l, 0x74));
            s.min_trick_time = std::bit_cast<float>(layout_u32(l, 0x8C));
            s.grind_grab = l[0x94] != 0;
        } else {
            s.id = static_cast<scoring::ScorableId>(t.scorable_id);
            s.base_score = t.base_score;
            s.type = static_cast<scoring::TrickType>(t.trick_type);
            s.min_trick_time = t.min_trick_time;
            s.difficulty = t.difficulty;
        }
        s.label = t.name_key;
        out.tricks.add(std::move(s));
        ++out.trick_count;
    }
}

inline void load_retail_scoring(const std::filesystem::path& db_big, const std::filesystem::path& tu3_image, RetailScoring& out, std::span<const std::uint8_t> image = {}) {
    fill_retail_scoring(assets::load_scoring_vault(db_big), out);
    out.catalog = image.empty() ? load_scorable_catalog(tu3_image) : load_scorable_catalog(image);
}

} // namespace skate3::viewer
