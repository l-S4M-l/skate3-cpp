// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== saves ==== The port's career (missions::CareerProgression: available / completed challenges, pending / fired progression
// actions) in the profile's SKATER.P, as TU3 keeps it: Observatory::ChallengeStatusData (0xCF5EA754) and Observatory::ActionData
// (0x3EBBFCEB), research/SAVE_CAREER.md 3.1, 3.2 and 6.2. Every id is attrib_hash64(collection name); the names come from the
// port's mission data (missions.csv: every challenge, teleports and tutorials included; progression.json: every
// progression_action), so a save from the game loads its career into the port and the port's progress is written back.
//
// Writing merges, it never rebuilds: ids the port has no name for (DLC challenges) stay where they are, a completion is recorded
// the way TU3's 0x82C1D878 does (into tier 0 unless already completed, off the active list) and is never undone, the scores,
// online-bonus and "NEW" lists stay as the game wrote them.
#include "skate3/assets/attrib_vlt.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/profile_save.hpp"
#include "skate3/assets/save_components.hpp"
#include "skate3/missions/runtime.hpp"
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace skate3::viewer::host {

struct CareerNames {
    std::unordered_map<std::uint64_t, std::string> challenge, action; // id -> name
    bool empty() const { return challenge.empty(); }
};
// missions.csv (the challenge ids, first column) and progression.json (the "name" of every progression_action) under `dir`.
inline CareerNames load_career_names(const std::filesystem::path& dir) {
    CareerNames n;
    skate3::io::ifstream csv(dir / "missions.csv");
    std::string line;
    for (bool header = true; std::getline(csv, line); header = false) {
        if (header) continue;
        const auto name = line.substr(0, line.find(','));
        if (!name.empty() && name != "default") n.challenge.emplace(skate3::assets::attrib_hash64(name), name);
    }
    skate3::io::ifstream json(dir / "progression.json");
    const std::string text{std::istreambuf_iterator<char>(json), std::istreambuf_iterator<char>()};
    for (auto at = text.find("\"class\": \"progression_action\""); at != std::string::npos; at = text.find("\"class\": \"progression_action\"", at + 1)) {
        const auto key = text.find("\"name\": \"", at);
        if (key == std::string::npos) break;
        const auto begin = key + 9, end = text.find('"', begin);
        const auto name = text.substr(begin, end - begin);
        if (!name.empty() && name != "default") n.action.emplace(skate3::assets::attrib_hash64(name), name);
    }
    return n;
}

// The career the save holds (nullopt: it has no challenge status, i.e. a profile without a career yet).
inline std::optional<skate3::missions::CareerProgression::Snapshot> career_from_save(const skate3::assets::ProfileSave& save, const CareerNames& names) {
    using namespace skate3::assets;
    const auto status = save.challenge_status();
    if (!status) return std::nullopt;
    skate3::missions::CareerProgression::Snapshot s;
    const auto add = [](const auto& ids, const auto& by_id, std::set<std::string>& out) {
        for (const auto id : ids) if (const auto n = by_id.find(id); id && n != by_id.end()) out.insert(n->second);
    };
    add(status->initial_ids, names.challenge, s.available);
    add(status->status_ids[0], names.challenge, s.completed);
    add(status->status_ids[1], names.challenge, s.completed);
    if (const auto* leaf = save.leaf(save_tag::career_group, kSaveObservatoryActionsTag)) {
        const auto actions = decode_save_observatory_actions(*leaf);
        add(actions.pending, names.action, s.actions);
        add(actions.fired, names.action, s.fired);
    }
    return s;
}

// The port's career into the save (merge, see the header). Returns true when a stored value changed (the save is marked dirty).
inline bool career_to_save(const skate3::missions::CareerProgression::Snapshot& s, skate3::assets::ProfileSave& save, const CareerNames& names) {
    using namespace skate3::assets;
    // a known-name list made equal to the port's set: known ids it lacks are removed, ids it adds go into free (zero) slots
    const auto sync = [](auto& list, const auto& by_id, const std::set<std::string>& want) {
        std::unordered_set<std::uint64_t> wanted;
        for (const auto& name : want) wanted.insert(attrib_hash64(name));
        for (auto& id : list)
            if (id && by_id.contains(id) && !wanted.contains(id)) id = 0;
        for (auto& id : list) if (id) wanted.erase(id);
        auto out = std::remove(list.begin(), list.end(), std::uint64_t{0}); // the game reads up to the first zero
        for (const auto id : wanted) {
            if (out == list.end()) break; // the list is full (512 / 128): TU3 truncates too
            *out++ = id;
        }
        std::fill(out, list.end(), std::uint64_t{0});
    };
    bool changed = false;
    auto status = save.challenge_status().value_or(NativeChallengeStatusChunk{});
    const auto before = status;
    for (const auto& name : s.completed) // Legacy sidecar completions without a saved tier are imported as tier 0.
        if (const auto id = attrib_hash64(name); status.prior_status(id) == 2) status.record_result(id, 0);
    sync(status.initial_ids, names.challenge, s.available);
    if (!(status == before) || !save.challenge_status()) { save.set_challenge_status(status); changed = true; }
    auto& leaf = save.ensure_component(save_tag::career_group, kSaveObservatoryActionsTag, 0);
    const auto old_tuples = leaf.tuples;
    SaveObservatoryActions actions = old_tuples.empty() ? SaveObservatoryActions{} : decode_save_observatory_actions(leaf);
    sync(actions.pending, names.action, s.actions);
    sync(actions.fired, names.action, s.fired);
    encode_save_observatory_actions(actions, leaf);
    if (leaf.tuples != old_tuples) { save.mark_dirty(); changed = true; }
    return changed;
}

// Progression::RewardData in the order of challenge::Progression::rewards: the board sales of first completions, of Killed It
// upgrades, of bonuses, of the online profile, then the cash balance and all cash ever paid.
inline std::optional<std::array<std::uint64_t, 6>> rewards_from_save(const skate3::assets::ProfileSave& save) {
    using namespace skate3::assets;
    const auto* leaf = save.leaf(save_tag::career_group, kSaveRewardDataTag);
    if (!leaf || leaf->version != 1) return std::nullopt;
    const auto r = decode_save_reward_data(*leaf);
    return std::array<std::uint64_t, 6>{r.board_sales_first_completion, r.board_sales_tier1_upgrade, r.board_sales_bonus_and_royalty, r.board_sales_online_profile, r.cash, r.lifetime_cash};
}
// ... and back, with the balance published to the statistics as AwardCash 827CED48 does. A component of another version stays as it is.
inline void rewards_to_save(const std::array<std::uint64_t, 6>& paid, skate3::assets::ProfileSave& save) {
    using namespace skate3::assets;
    auto& leaf = save.ensure_component(save_tag::career_group, kSaveRewardDataTag, 1);
    if (leaf.version != 1) return;
    auto r = leaf.tuples.empty() ? SaveRewardData{} : decode_save_reward_data(leaf);
    if (r.cash != paid[4]) save.statistics().set(Statistic::money_earned, static_cast<float>(paid[4]));
    r.board_sales_first_completion = static_cast<std::uint32_t>(paid[0]);
    r.board_sales_tier1_upgrade = static_cast<std::uint32_t>(paid[1]);
    r.cash = static_cast<std::uint32_t>(paid[4]);
    r.lifetime_cash = static_cast<std::uint32_t>(paid[5]);
    encode_save_reward_data(r, leaf);
    save.mark_dirty();
}

} // namespace skate3::viewer::host
