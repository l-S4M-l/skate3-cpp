// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/retail_screen.hpp"
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace skate3::assets {
// The post-challenge rewards screen: screens/unlock/unlockoverlay (fedata.big), driven by the native FERewardSummary object
// (TU3 FE binding table names, RECOVERED: GetTimerValue, GetPrevBoardSaleMilestone, GetNextBoardSaleMilestone,
// GetOnlineBoardSalesReward, GetOwnedBoardSalesReward, GetKilledBoardSalesReward, GetTotalBoardSales, GetUnlockCategoryNames,
// GetUnlockCategoryIDs, GetUnlocksInCategory, IsCategoryShownAsList). The movie animates the board-sales bar from the previous
// total to the new one, the Owned / Killed bonus rows and the next board-sales milestone.
struct RewardSummaryModel {
    std::uint32_t total_before = 0;   // RewardData board sales before this challenge's payout
    std::uint32_t owned_reward = 0;   // first-completion block (0xBB024AB8 scalar 1)
    std::uint32_t killed_reward = 0;  // tier-1 upgrade block (0x88712759 scalar 1)
    std::uint32_t online_reward = 0;  // online bonus (not ported: 0)
    // The board-sales milestones (RECOVERED: milestone_01..05 / final kind-0 trigger values).
    std::array<std::uint32_t, 6> milestones{15000, 50000, 100000, 300000, 600000, 1000000};
    bool sales_count = true; // false before the first Thrasher photo (GetProgressionData below 0): the page has no board sales bar
    // ==== career story ==== what the completion unlocked, grouped as TU3's FERewardSummary groups it (data class
    // progression_reward_tabs: Characters 0, Challenges 1, Gear 2, Locations 3, skate.Park 4; tabs in id order, items in the order
    // paid): the tab's HAL id, whether it is drawn as a list (the characters tab is not), and per item the reward's HAL id, its
    // icon (an RX2 path in fedata.big) and its online flag.
    struct Tab {
        int id = 0;
        std::string name;
        bool list = true;
        std::vector<std::string> items, icons;
        std::vector<bool> online;
    };
    std::vector<Tab> tabs;
    std::uint32_t total() const { return total_before + owned_reward + killed_reward + online_reward; }
};

// ==== career story ==== the milestone unlock screen: screens/unlock/unlock_milestone (FE state 65, screen 111
// `MilestoneUnlock`), one page per reward the progression saved with Unlock.UnlockProgressionReward(name, true) (the
// RewardTracker's list: the board-sales milestones). FERewardSummary.GetMilestoneUnlockInfo() -> [names[], icons[],
// descriptions[]] (0x825B2F60: the reward's HAL id, its Icon path, its description id). The movie pages itself on AptNext; the
// state only counts the presses (0x826504E0) and leaves after the last page.
struct MilestoneUnlockModel {
    std::vector<std::string> names, icons, descriptions;
};
class MilestoneUnlockScreen final : public RetailScreen {
public:
    explicit MilestoneUnlockScreen(std::shared_ptr<const AptMovieContext>);
    void setup(MilestoneUnlockModel model) { model_ = std::move(model); }
    bool done() const { return done_; }
    std::vector<std::string> sounds; // Audio.PlaySound cue names, drained by the host
protected:
    void on_prepare() override { done_ = false; page_ = 0; }
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    MilestoneUnlockModel model_;
    std::size_t page_ = 0;
    bool done_ = false;
};

// ==== career story ==== the teammate unlock screen: screens/unlock/unlock_teammate (FE state 66, screen 112
// `TeammateUnlock`), shown after the milestone pages when the story signed a teammate (RewardTracker's teammate counter).
// Natives (object TeamManagement, 0x825C3498): GetTeamData() -> [count, team name, logo asset id, photo ids...],
// Unlock_GetTeammateToEdit() -> the new teammate's index (active members - counter), GetIsUnlockScreenInTransition().
// Movie states: 1 = set up for the next teammate (intro), 0 = sign team member (fill the texts), 10 = update the photo.
// Its menu: Customize Teammate / Preset Skaters / Continue (the host runs the row). HOST: the picture is there only once
// Create-A-Skater has taken one (TU3 renders the preset's while the wheel turns).
struct TeammateUnlockModel {
    int teammates = 1;       // active team members (the player included)
    int index = 1;           // the new teammate's slot
    std::string team_name, logo_asset;
};
class TeammateUnlockScreen final : public RetailScreen {
public:
    explicit TeammateUnlockScreen(std::shared_ptr<const AptMovieContext>);
    void setup(TeammateUnlockModel model) { model_ = std::move(model); }
    bool done() const { return done_; }
    // ==== career story ==== the row A chose, as the movie reports it (Game.OnMenuSelect(menu, value, text) -> TU3 OnMenuSelect
    // 0x8264FB90: Customize Teammate pushes FE 15 on CAC slot t, Preset Skaters FE 68 ImportSkater, Continue leaves;
    // teammate-rows-report.md). -1 before a row is chosen; `chosen_text` the row's label id.
    int chosen() const { return chosen_; }
    const std::string& chosen_text() const { return chosen_text_; }
    std::vector<std::string> sounds;
protected:
    void on_prepare() override { done_ = false; chosen_ = -1; chosen_text_.clear(); }
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    TeammateUnlockModel model_;
    bool done_ = false;
    int chosen_ = -1;
    std::string chosen_text_;
};

class RewardSummaryScreen final : public RetailScreen {
public:
    explicit RewardSummaryScreen(std::shared_ptr<const AptMovieContext>);
    void setup(RewardSummaryModel model) { model_ = model; }
    bool done() const { return done_; }
    std::vector<std::string> sounds; // Audio.PlaySound cue names, drained by the host
protected:
    void on_prepare() override { done_ = false; }
    void on_open() override;
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    RewardSummaryModel model_;
    bool done_ = false;
};
}
