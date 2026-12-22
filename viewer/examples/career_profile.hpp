// SPDX-License-Identifier: GPL-3.0-only
// ==== saves ==== The whole career <-> SKATER.P, as TU3's Observatory and Progression savables keep it (research/SAVE_CAREER.md 3):
// the challenge status with its tiers (cf5ea754), the pending / fired actions in their order (3ebbfceb), the board-sales buckets
// and the cash (cfa69f92), the progression graphs' shared variables (51b2ebb6), the team (a3bdd9cf), its brand bits (8862c6f1)
// and the reward pages still to show (7d79549f). The progression holds the truth; the save is written from it, never the other
// way round while the game runs. Ids this installation does not know (another DLC pack) are carried through.
#pragma once
#include "retail_career.hpp"
#include "skate3/assets/profile_save.hpp"
#include "skate3/assets/save_components.hpp"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <tuple>

namespace skate3::viewer::host {

// The team part: read before the load step, an action that fires there may sign a teammate.
inline void load_career_team(challenge::Progression& p, const assets::ProfileSave& save) {
    using namespace assets;
    p.teammates = 1; // a career has its player; a save's own count replaces it
    if (const auto* leaf = save.leaf(save_tag::career_group, kSaveTeamBrandTag)) p.brand_bits = decode_save_team_brand(*leaf).bits;
    if (const auto* leaf = save.leaf(save_tag::career_group, kSaveTeamDataTag)) {
        const auto team = std::make_unique<SaveTeamData>(decode_save_team_data(*leaf));
        int active = 0;
        for (const auto& member : team->members) active += member.active != 0;
        p.teammates = std::max(1, active);
    }
    if (const auto* leaf = save.leaf(save_tag::career_group, kSaveRewardTrackerTag)) {
        const auto tracker = decode_save_reward_tracker(*leaf);
        p.tracker.milestones = tracker.consumed;
        p.tracker.teammates = tracker.pending;
        for (const auto key : tracker.speeches) if (key) p.tracker.shown.push_back(key);
    }
}

// The save's career into the progression, before RetailCareer::begin. False: the save has no career. Throws, with the
// progression untouched but for the team, when a component does not decode: the save must not be written over then.
inline bool load_career(RetailCareer& career, const assets::ProfileSave& save) {
    using namespace assets;
    auto& p = career.progression();
    load_career_team(p, save);
    const auto status = std::make_unique<std::optional<NativeChallengeStatusChunk>>(save.challenge_status()); // (about 45 KB: not on the stack)
    if (!*status) return false;
    SaveObservatoryActions actions;
    SaveSharedVars shared;
    SaveRewardData r;
    if (const auto* leaf = save.leaf(save_tag::career_group, kSaveObservatoryActionsTag)) actions = decode_save_observatory_actions(*leaf);
    if (const auto* leaf = save.leaf(save_tag::career_group, kSaveSharedVarsTag)) shared = decode_save_shared_vars(*leaf);
    if (const auto* leaf = save.leaf(save_tag::career_group, kSaveRewardDataTag); leaf && leaf->version == 1) r = decode_save_reward_data(*leaf);
    for (int tier = 0; tier < 2; ++tier)
        for (const auto id : (*status)->status_ids[static_cast<std::size_t>(tier)]) if (id) p.challenge_status[id] = tier;
    for (const auto id : (*status)->initial_ids) if (id) p.active_challenges.insert(id);
    for (const auto id : (*status)->trailing_ids) if (id) p.new_challenges.insert(id);
    for (const auto id : actions.pending) if (id) p.active_actions.push_back(id); // the only lists TU3 loads in file order
    for (const auto id : actions.fired) if (id) p.flagged_actions.push_back(id);
    for (const auto& [name, value] : shared.flags()) p.set_shared_var(name, value);
    p.rewards = {r.board_sales_first_completion, r.board_sales_tier1_upgrade, r.board_sales_bonus_and_royalty, r.board_sales_online_profile, r.cash, r.lifetime_cash};
    // HOST: saves the port wrote before 2026-12-22 miss what an Own the Lot's own completion and the DLC challenges pay. TU3's
    // totals are never below what its completed challenges pay (SAVE_CAREER.md 3.3: true in 259 of 259 saves), so they are
    // raised to that and a milestone the player has earned can fire.
    const auto earned = p.earned();
    const auto cash_missing = earned[4] > p.rewards[5] ? earned[4] - p.rewards[5] : 0;
    p.rewards[0] = std::max(p.rewards[0], earned[0]);
    p.rewards[1] = std::max(p.rewards[1], earned[1]);
    p.rewards[4] += cash_missing;
    p.rewards[5] += cash_missing;
    career.restored = true;
    return true;
}

// Everything store_career writes: the caller compares it with what it wrote last.
inline auto career_state(challenge::Progression& p) {
    return std::make_tuple(p.challenge_status, p.active_challenges, p.new_challenges, p.active_actions, p.flagged_actions, p.rewards, p.brand_bits, p.teammates,
                           p.tracker.milestones, p.tracker.teammates, p.tracker.shown, p.shared_vars());
}

// The career into the save. Not while a progression graph runs: TU3 saves only when its evaluator is idle (0x827CF570), so a
// completion is never on disk without what it unlocks. True when a stored value changed (the save is marked dirty).
inline bool store_career(RetailCareer& career, assets::ProfileSave& save) {
    using namespace assets;
    auto& p = career.progression();
    if (p.busy()) return false;
    bool changed = false;
    // a list made equal to `want` (kept ids stay in place, new ones go to the front as TU3's insertion does)
    const auto sync = [](auto& list, const std::set<std::uint64_t>& want) {
        std::vector<std::uint64_t> out;
        std::set<std::uint64_t> kept;
        for (const auto id : list) if (id && want.contains(id) && kept.insert(id).second) out.push_back(id);
        for (const auto id : want) if (!kept.contains(id)) out.insert(out.begin(), id);
        out.resize(list.size()); // a full list is cut, as TU3's writer does
        std::copy(out.begin(), out.end(), list.begin());
    };
    const auto before = std::make_unique<std::optional<NativeChallengeStatusChunk>>(save.challenge_status());
    auto status = std::make_unique<NativeChallengeStatusChunk>(before->value_or(NativeChallengeStatusChunk{}));
    for (const auto& [id, tier] : p.challenge_status) if (tier != p.kNotCompleted) status->record_result(id, static_cast<unsigned>(tier));
    sync(status->initial_ids, p.active_challenges);
    sync(status->trailing_ids, p.new_challenges);
    if (!*before || !(*status == **before)) { save.set_challenge_status(*status); changed = true; }

    const auto leaf_changed = [&](std::uint32_t tag, std::uint32_t version, const auto& edit) {
        auto& leaf = save.ensure_component(save_tag::career_group, tag, version);
        const auto old = leaf.tuples;
        edit(leaf);
        if (leaf.tuples != old) { save.mark_dirty(); changed = true; }
    };
    leaf_changed(kSaveObservatoryActionsTag, 0, [&](MemcardChunk& leaf) {
        auto actions = leaf.tuples.empty() ? SaveObservatoryActions{} : decode_save_observatory_actions(leaf);
        actions.pending.fill(0);
        actions.fired.fill(0);
        std::copy_n(p.active_actions.begin(), std::min(p.active_actions.size(), actions.pending.size()), actions.pending.begin());
        std::copy_n(p.flagged_actions.begin(), std::min(p.flagged_actions.size(), actions.fired.size()), actions.fired.begin());
        encode_save_observatory_actions(actions, leaf);
    });
    leaf_changed(kSaveRewardDataTag, 1, [&](MemcardChunk& leaf) {
        const auto word = [&](std::size_t i) { return static_cast<std::uint32_t>(std::min<std::uint64_t>(p.rewards[i], std::numeric_limits<std::uint32_t>::max())); };
        auto r = leaf.tuples.empty() ? SaveRewardData{} : decode_save_reward_data(leaf);
        if (word(5) != r.lifetime_cash) save.statistics().set(Statistic::money_earned, static_cast<float>(word(5))); // AwardCash 0x827CEDC0: statistic 62 = the lifetime total
        r.board_sales_first_completion = word(0);
        r.board_sales_tier1_upgrade = word(1);
        r.board_sales_bonus_and_royalty = word(2);
        r.board_sales_online_profile = word(3);
        r.cash = word(4);
        r.lifetime_cash = word(5);
        encode_save_reward_data(r, leaf);
    });
    if (const auto vars = p.shared_vars(); !vars.empty())
        leaf_changed(kSaveSharedVarsTag, 1, [&](MemcardChunk& leaf) {
            auto shared = leaf.tuples.empty() ? SaveSharedVars{} : decode_save_shared_vars(leaf);
            for (const auto& [name, value] : vars) if (shared.flag(name) != value) shared.set_flag(name, value);
            encode_save_shared_vars(shared, leaf);
        });
    leaf_changed(kSaveTeamBrandTag, 0, [&](MemcardChunk& leaf) {
        auto brand = leaf.tuples.empty() ? SaveTeamBrand{} : decode_save_team_brand(leaf);
        brand.bits = p.brand_bits;
        encode_save_team_brand(brand, leaf);
    });
    leaf_changed(kSaveRewardTrackerTag, 0, [&](MemcardChunk& leaf) {
        auto tracker = leaf.tuples.empty() ? SaveRewardTracker{} : decode_save_reward_tracker(leaf);
        tracker.consumed = p.tracker.milestones;
        tracker.pending = p.tracker.teammates;
        tracker.speeches.fill(0);
        std::copy_n(p.tracker.shown.begin(), std::min(p.tracker.shown.size(), tracker.speeches.size()), tracker.speeches.begin());
        encode_save_reward_tracker(tracker, leaf);
    });
    leaf_changed(kSaveTeamDataTag, 8, [&](MemcardChunk& leaf) {
        auto team = std::make_unique<SaveTeamData>(leaf.tuples.empty() ? SaveTeamData{} : decode_save_team_data(leaf));
        for (std::size_t i = 0; i < team->members.size() && static_cast<int>(i) < p.teammates; ++i) team->members[i].active = 1;
        encode_save_team_data(*team, leaf);
    });
    return changed;
}

} // namespace skate3::viewer::host
