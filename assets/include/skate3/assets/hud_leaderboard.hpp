// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/apt_renderer.hpp"
// ==== merge career-story ==== the contest / 1-Up standings box of the story (LeaderboardHudScreen + LeaderboardHudModel) lives in
// hud_leaderboard_contest.hpp; this file keeps Party Play's HudLeaderboardScreen (both drive hud2/leaderboardhud; to be unified).
#include "skate3/assets/hud_leaderboard_contest.hpp"
#include <functional>
#include <set>
#include <string>
#include <vector>

namespace skate3::assets {
// The original hud2/leaderboardhud movie: the challenge leaderboard in the corner (scores / ranks, the S.K.A.T.E. and 1-Up
// letters), Sk8::HUD::LeaderboardHUD over LeaderboardHUDData (research/PARTY_PLAY.md section 5).
// RECOVERED (movie bytecode, private/hud-data/actions/*_leaderboardhud.txt): SetState 1 Show(true), 2 Show(false), 3 SetupScreen
// (Leaderboard_GetSetupDataBlock: [0] players, [2] layout, [4] teams, [5] online, [6] show players; Leaderboard_GetLeaderboard-
// NameBlock), 4 / 5 RefreshAll (Leaderboard_GetLeaderboardDataBlock, 8 items a row in rank order + 2 team blocks of 3), 6
// UpdateVOIPIcons (online only). RECOVERED (HUDComponentsCmdTranslator 0x8265DBC8 / 0x8265DFD8 / 0x8265E510): the blocks' items.
// INFERRED (the LeaderboardHUD component's own update was not found): SetupScreen + Show when the component is shown, SetupScreen
// again when the player count or layout changes, RefreshAll whenever the data changes.
class HudLeaderboardScreen final : public AptHost {
public:
    struct Row {
        std::string name = "#";   // "#Name" (row+24)
        int rank = 0, value = 0, team = -1, index = 0;
        double fvalue = 0, fvalue2 = 0;
        bool highlight = false, ignored = false, turn = false, flag = false;
        bool operator==(const Row&) const = default;
    };
    struct Data {
        int layout = 0, count = 0;            // eLeaderboardHUDMenuType (+556), players (+412)
        bool teams = false, show_players = true, party_play = true;
        std::string variant, title;           // +424 (localized text; empty = TU3's "#Unknown", no variant line), Mission.GetTitle (a HAL id or "#literal")
        std::vector<Row> rows;                // by player id
        bool operator==(const Data&) const = default;
    };
    explicit HudLeaderboardScreen(std::shared_ptr<const AptMovieContext>);
    ~HudLeaderboardScreen() override;
    void set(const Data&);                    // the data; refreshes the movie when it changed
    void show(bool on);
    bool showing() const { return shown_; }
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    std::function<std::string(std::string_view id)> localize; // HAL text for ID_SCORE_NOT_COUNTED / ID_COMMON_DISTANCE (UTF-8)
    const std::set<std::string>& missing() const { return missing_; }
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;
    static std::string format_number(long long); // EA::Localizer FormatNumber with grouping (INFERRED "8,950")
    AptPlayer* player() const { return player_.get(); } // the movie's _global.LeaderboardHUD_Height for the DPO bar (TU3 shares _global)
private:
    void state(int);
    const Row& by_rank(int rank) const;
    std::string value_text(const Row&) const;
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    Data data_;
    bool shown_{}, set_up_{};
    int setup_count_ = -1, setup_layout_ = -1;
    double clock_{};
    std::set<std::string> missing_;
};
}
