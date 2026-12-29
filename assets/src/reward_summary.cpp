// SPDX-License-Identifier: GPL-3.0-only
#include <iostream>
#include "skate3/assets/reward_summary.hpp"
#include "skate3/assets/crossbar_menu.hpp"
#include <algorithm>

namespace skate3::assets {
MilestoneUnlockScreen::MilestoneUnlockScreen(std::shared_ptr<const AptMovieContext> movie)
    : RetailScreen(std::move(movie), "UnlockMilestone", {"FERewardSummary", "Mission", "coremenu", "Audio", "FELanguage"}) { rebuild_each_open_ = true; } // (all three read what they show while the movie is built)
void MilestoneUnlockScreen::on_open() {
    play_sound("FE_SOUND_MILESTONE_POPUP"); // OnEnter 82650450
    set_state(1); // INFERRED entry, as the rewards overlay
}
bool MilestoneUnlockScreen::on_input(FeInput input) {
    if (input != FeInput::select) return true; // the screen only has Continue
    play_sound("FE_SOUND_CORE_A_BUTTON");
    if (++page_ >= model_.names.size()) { done_ = true; return true; } // 0x826504E0: the press after the last page leaves
    return RetailScreen::on_input(input);                              // AptNext: the movie shows its next page
}
std::optional<AptValue> MilestoneUnlockScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "FERewardSummary" && method == "GetMilestoneUnlockInfo") {
        std::vector<AptValue> names, icons, descriptions;
        for (std::size_t i = 0; i < model_.names.size(); ++i) {
            names.push_back(AptValue::of(model_.names[i]));
            icons.push_back(AptValue::of(i < model_.icons.size() ? model_.icons[i] : std::string()));
            descriptions.push_back(AptValue::of(i < model_.descriptions.size() ? model_.descriptions[i] : std::string()));
        }
        return array({array(std::move(names)), array(std::move(icons)), array(std::move(descriptions))});
    }
    if (object == "Mission" && (method == "GetIsOnlineMission" || method == "GetIsRankedMission" || method == "GetIsInTeamChallenge")) return AptValue::of(false);
    if (object == "Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return AptValue{}; }
    return RetailScreen::native(object, method, args);
}

TeammateUnlockScreen::TeammateUnlockScreen(std::shared_ptr<const AptMovieContext> movie)
    : RetailScreen(std::move(movie), "UnlockTeammate", {"TeamManagement", "FERewardSummary", "Mission", "coremenu", "Audio", "FELanguage", "Game"}) { rebuild_each_open_ = true; }
void TeammateUnlockScreen::on_open() {
    set_state(1); // State_SetUpScreenForNextTeammate: visible, the intro
    set_state(0); // State_SignTeamMember: FillInfoSignTeamMember
    set_state(10); // the picture (its loading wheel ends)
}
bool TeammateUnlockScreen::on_input(FeInput input) {
    if (input == FeInput::select) { // the movie's menu takes A and reports its row (Game.OnMenuSelect, below); the screen then leaves
        RetailScreen::on_input(input);
        done_ = true;
        std::cout << "REWARDS unlock_teammate row " << chosen_ << (chosen_text_.empty() ? "" : " (" + chosen_text_ + ")") << " chosen\n";
        return true;
    }
    if (input == FeInput::back) return true;
    return RetailScreen::on_input(input); // up / down move the menu
}
std::optional<AptValue> TeammateUnlockScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "TeamManagement") {
        if (method == "GetIsUnlockScreenInTransition") return AptValue::of(false);
        if (method == "Unlock_GetTeammateToEdit") return AptValue::of(model_.index);
        if (method == "GetTeamData") { // 0x825C36B0: [count, team name, logo asset id, one photo asset id per teammate]
            std::vector<AptValue> data{AptValue::of(model_.teammates), AptValue::of(model_.team_name), AptValue::of(model_.logo_asset.empty() ? std::string("0") : model_.logo_asset)};
            for (int i = 0; i < model_.teammates; ++i) data.push_back(AptValue::of("portrait:" + std::to_string(i)));
            return array(std::move(data));
        }
    }
    if (object == "Mission" && (method == "GetIsOnlineMission" || method == "GetIsRankedMission" || method == "GetIsInTeamChallenge")) return AptValue::of(false);
    if (object == "Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return AptValue{}; }
    if (object == "Game" && method == "OnMenuSelect") { // (menu, value, text): the chosen row (TU3 OnMenuSelect 0x8264FB90)
        if (args.size() > 1) chosen_ = static_cast<int>(args[1].to_number());
        if (args.size() > 2) chosen_text_ = args[2].to_string();
        return AptValue{};
    }
    return RetailScreen::native(object, method, args);
}

RewardSummaryScreen::RewardSummaryScreen(std::shared_ptr<const AptMovieContext> movie)
    : RetailScreen(std::move(movie), "UnlockOverlay", {"FERewardSummary", "Mission", "coremenu", "Audio", "FELanguage"}) { rebuild_each_open_ = true; }
void RewardSummaryScreen::on_open() {
    // INFERRED entry: the screen manager's SetState(1) (the intro) as for the other single-state overlays; the movie then runs its own
    // bar / bonus / unlock animation chain (NextAnimation).
    set_state(1);
}
bool RewardSummaryScreen::on_input(FeInput input) {
    if (input != FeInput::select) return RetailScreen::on_input(input); // 82650738: A alone closes it (B asks something in online games only)
    play_sound("FE_SOUND_CORE_A_BUTTON");
    return done_ = true;
}
std::optional<AptValue> RewardSummaryScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    const auto before = model_.total_before;
    if (object == "FERewardSummary") {
        if (method == "GetTotalBoardSales") return AptValue::of(static_cast<double>(model_.total()));
        if (method == "GetOwnedBoardSalesReward") return AptValue::of(static_cast<double>(model_.owned_reward));
        if (method == "GetKilledBoardSalesReward") return AptValue::of(static_cast<double>(model_.killed_reward));
        if (method == "GetOnlineBoardSalesReward") return AptValue::of(static_cast<double>(model_.online_reward));
        // INFERRED: the milestone the bar starts from (the highest one reached before this payout, 0 for none) and the next one.
        if (method == "GetPrevBoardSaleMilestone") {
            std::uint32_t prev = 0;
            for (auto m : model_.milestones) if (m <= before) prev = m;
            return AptValue::of(static_cast<double>(prev));
        }
        if (method == "GetNextBoardSaleMilestone") {
            for (auto m : model_.milestones) if (m > before) return AptValue::of(static_cast<double>(m));
            return AptValue::of(0.0); // (827CD9A0: the last one is behind; no star lights up again)
        }
        if (method == "GetTimerValue") return AptValue::of(0.0);
        // ==== career story ==== the unlock lists (TU3 825B1660 / 825B1DA0 / 825B24E8 / 825B2E90): the tabs that hold a reward of
        // this completion in tab-id order (names = HAL ids, ids = integers), and per tab [HAL ids[], icon paths[], online[]]; an
        // unknown tab gives three empty arrays and counts as a list. No tabs: the movie takes its "No Unlocks" path.
        if (method == "GetUnlockCategoryNames") {
            std::vector<AptValue> names;
            for (const auto& tab : model_.tabs) names.push_back(AptValue::of(tab.name));
            return array(std::move(names));
        }
        if (method == "GetUnlockCategoryIDs") {
            std::vector<AptValue> ids;
            for (const auto& tab : model_.tabs) ids.push_back(AptValue::of(tab.id));
            return array(std::move(ids));
        }
        const auto tab_of = [&]() -> const RewardSummaryModel::Tab* {
            if (args.empty()) return nullptr;
            const int id = static_cast<int>(args[0].to_number());
            for (const auto& tab : model_.tabs)
                if (tab.id == id) return &tab;
            return nullptr;
        };
        if (method == "GetUnlocksInCategory") {
            std::vector<AptValue> items, icons, online;
            if (const auto* tab = tab_of())
                for (std::size_t i = 0; i < tab->items.size(); ++i) {
                    items.push_back(AptValue::of(tab->items[i]));
                    icons.push_back(AptValue::of(i < tab->icons.size() ? tab->icons[i] : std::string()));
                    online.push_back(AptValue::of(i < tab->online.size() && tab->online[i]));
                }
            return array({array(std::move(items)), array(std::move(icons)), array(std::move(online))});
        }
        if (method == "IsCategoryShownAsList") {
            const auto* tab = tab_of();
            return AptValue::of(tab ? tab->list : true);
        }
        if (method == "GetMilestoneUnlockInfo") return array({array({}), array({}), array({})});
    }
    if (object == "Mission" && (method == "GetIsOnlineMission" || method == "GetIsRankedMission" || method == "GetIsInTeamChallenge"))
        return AptValue::of(false);
    if (object == "coremenu" && method == "GetProgressionData") { // [milestone, count, start, goal, board sales] (crossbar_menu.hpp)
        int index = 0;
        for (auto m : model_.milestones) if (m <= before) ++index; // the bar's milestone (prev / next are relative to the total before)
        const auto start = index == 0 ? 0u : model_.milestones[static_cast<std::size_t>(index - 1)];
        const auto goal = model_.milestones[static_cast<std::size_t>(std::min<int>(index, 5))];
        return array({AptValue::of(model_.sales_count ? index : -1), AptValue::of(6), AptValue::of(static_cast<double>(start)), AptValue::of(static_cast<double>(goal)),
                      AptValue::of(static_cast<double>(model_.total()))});
    }
    if (object == "FELanguage" && method == "GetLocalizedFormatNumberString" && !args.empty()) {
        auto n = static_cast<long long>(args[0].to_number());
        std::string digits = std::to_string(n < 0 ? -n : n), out;
        for (std::size_t i = 0; i < digits.size(); ++i) { if (i && (digits.size() - i) % 3 == 0) out += ','; out += digits[i]; }
        if (n < 0) out = "-" + out;
        return text(std::u16string(out.begin(), out.end()));
    }
    if (object == "FELanguage" && method == "GetLocalizedFormatStringCustom" && !args.empty()) { // (key, values...)
        std::vector<std::u16string> values;
        // The movie passes its values as one array (ID_CROSSBAR_BOARD_SALES_MILESTONE "{0:d}/{1:d}" got "2,6"): split it.
        for (std::size_t i = 1; i < args.size(); ++i) {
            const auto v = args[i].to_string();std::size_t at = 0;
            while (true) { const auto comma = v.find(',', at); const auto part = v.substr(at, comma - at); values.emplace_back(part.begin(), part.end()); if (comma == std::string::npos) break; at = comma + 1; }
        }
        const auto key = args[0].to_string();
        return text(u"#" + format_custom(localize ? localize(key) : std::u16string(key.begin(), key.end()), values));
    }
    if (object == "Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return AptValue{}; }
    return RetailScreen::native(object, method, args);
}
}
