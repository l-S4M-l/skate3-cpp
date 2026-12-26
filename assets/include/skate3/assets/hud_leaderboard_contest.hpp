// SPDX-License-Identifier: GPL-3.0-only
#pragma once

#include "skate3/assets/apt_renderer.hpp"

#include <array>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace skate3::assets {

// The original hud2/leaderboardhud movie (HUD2 component 10, screen 49: the standings box of contests, races, 1-Ups).
// RECOVERED (movie bytecode + TU3 natives, session notes tu3-contest-hud-results.md 2.2 / 3.3):
//  * SetState 1 Show(true), 2 Show(false), 3 SetupScreen (reads the setup and name blocks, sizes the panel), 4 / 5 RefreshAll
//    (ranks, names, scores, highlights), 6 VOIP icons. The game sends 3 + 4 when the data is "dirty" (ranks, players, variant,
//    highlights) and 5 when only a score changed.
//  * HUDComponents.Leaderboard_GetSetupDataBlock() -> [players, team-0 members, menu type, variant text, teams, online, show
//    players]; Leaderboard_GetLeaderboardNameBlock() -> the names in RANK order, then the two team names;
//    Leaderboard_GetLeaderboardDataBlock() -> per rank slot [rank, value, value text, highlight, turn, team + 1, index in its
//    team column, player slot], then 2 x [score text, rank, highlight] for the teams. Mission.GetTitle() -> the challenge's title.
//  * Menu types (HUD2.eLeaderboardHUDMenuType): 0 IntStringInt, 1 1up, 2 IntString, 3 RankNameScore, 4 RankNameTime,
//    5 RankNameRoundswon, 6 RankNameFloatscore, 7 Skate, 8 TeamChallenge, 9 RankNameDistance, 10 RankNameFloatDistance,
//    11 RankName, 12 TeamnumName, 14 undefined. For 1 / 7 the movie shows letters from the integer value.
//  * The value text (8265DFD8): the layouts 6, 9 and 10 a distance with its unit (8265DF38; the contest rounds counted by air or grind length),
//    4 a time (8265DDF8), the others a whole number.
// HOST: single player only (no VOIP). INFERRED: the "no variant" text ("#Unknown").
struct LeaderboardHudModel {
    struct Row {
        int rank = 0;       // 1 = first
        int value = 0;      // the integer score (letters for the 1-Up / S.K.A.T.E. layouts)
        float number = 0.f; // the float score / time / distance of the float layouts
        bool finished = false; // a race: `number` is the finish time, else the time behind the leader (row byte +59)
        std::string name;
        bool highlight = false; // the local player
        bool timed = false;     // RankNameTime: `number` is a time at the finish, else the seconds behind the first one
        bool turn = false;      // the arrow: whose turn it is (1-Up)
        int slot = 0;
        int team = -1;      // 0 / 1 in a team contest (Online.SetTeam(id, 1 | 2) minus one), else -1
        bool operator==(const Row&) const = default;
    };
    // The two team rows (LeaderboardHUDSetTeamScore / SetTeamRank / SetTeamHighlight; Lua team 1 | 2 = index 0 | 1; the reset
    // gives rank 1, scores 0, no highlight) and the team names (Teams.SetName, shown as '#' + name).
    struct Team {
        int value = 0;
        float number = 0.f;
        int rank = 1;
        bool highlight = false;
        std::string name;
        bool operator==(const Team&) const = default;
    };
    bool teams = false;           // LeaderboardHUDInit's 4th argument (the setup block's isTeams)
    std::array<Team, 2> team;     // [0] the top box (the player's team), [1] the bottom box
    int menu_type = 14;
    int units = 1; // of a distance: 0 metres, else feet
    bool show_players = true;
    std::string variant; // the round variant's text ("" = none)
    std::string title;   // the challenge's title text
    std::vector<Row> rows; // by player slot
};

// The value text of a row (Leaderboard_GetLeaderboardDataBlock [2]), and of a team or a table that has the numbers alone.
std::string leaderboard_hud_value(int menu_type, const LeaderboardHudModel::Row&, int units = 1);
std::string leaderboard_hud_value(int menu_type, int value, float number, int units = 1);

class LeaderboardHudScreen final : public AptHost {
public:
    explicit LeaderboardHudScreen(std::shared_ptr<const AptMovieContext>);
    ~LeaderboardHudScreen() override;
    void set(std::optional<LeaderboardHudModel>); // nullopt hides the box
    bool shown() const { return shown_; }
    // _global.LeaderboardHUD_Height as the movie set it at the end of SetupScreen (the DPO HUD stacks above it).
    float height() const { return shown_ ? static_cast<float>(player_->global_member("LeaderboardHUD_Height").to_number()) : 0.f; }
    void update(double seconds);
    void render(std::vector<render::UiVertex>&, std::vector<render::UiBatch>&) const;
    const std::set<std::string>& missing() const { return missing_; }
    AptPlayer* player() const { return player_.get(); }
    AptValue global(std::string_view) override;
    AptValue get(const AptValue&, std::string_view) override;
    AptValue invoke(const AptValue&, std::string_view, std::span<const AptValue>) override;

private:
    void state(int);
    const LeaderboardHudModel::Row* ranked(std::size_t k) const; // the row whose rank is k + 1 (TU3: else the last row scanned)
    std::shared_ptr<const AptMovieContext> movie_;
    std::unique_ptr<AptPlayer> player_;
    AptValue screen_;
    LeaderboardHudModel model_;
    bool shown_ = false;
    double clock_ = 0.;
    std::set<std::string> missing_;
};

} // namespace skate3::assets
