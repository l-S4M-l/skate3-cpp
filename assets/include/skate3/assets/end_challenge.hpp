// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/retail_screen.hpp"
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace skate3::assets {
// The single-player end-of-challenge screen: hudComponents/endchallenge_small (FrontEndState_EndChallengeOptions,
// OnEnter 825F0CE8). research/FTL_MISSIONS_GUIDE.md section 4.
// RECOVERED: the challenge stategraph sets the option slots (FrontEnd.SetEndChallengeOption); the movie reads them
// through Mission.GetNumEndMissionOptions (825BC6A0: up to 4, until Unknown = 12) and GetEndMissionOptionText
// (825BC700: resolver 825ECF80, then the 128-byte ID table at 0x8221EB28); option 0 is the A button, 1 B, 2 X
// (AddItem order in SetupOptions). Mission.Results_GetKilledIt picks the "killed" / "owned" panel.
enum class EndMissionOption : int {
    Continue = 0, Retry = 1, Rematch = 2, ViewPhotos = 3, ViewReplay = 4, SaveReplay = 5, OnlineScores = 6,
    ViewDemoPhotos = 7, Quit = 8, HighlightReel = 9, ContinueRetry = 10, RetryQuit = 11, Unknown = 12, Next = 13,
    Previous = 14, ShowGamerCard = 15, ExitPartyPlay = 16, AdjustSettings = 17, MoreActivities = 18, ChangeDifficulty = 19
};
// 825ECF80: Continue_Retry -> Continue when won, else Retry; Retry_Quit -> Retry when won, else Quit.
EndMissionOption resolve_end_mission_option(EndMissionOption, bool won);
// The text table at 0x8221EB28 (indices 0..19).
const char* end_mission_option_text(EndMissionOption);

// ==== Party Play ==== the versus results screen: challenge/throwdownresults (S.K.A.T.E. / 1-Up letters, Spot Battle / Hall of Meat
// ranks). RECOVERED from the movie (private/hud-data actions, aptdis): OnLoaded takes Mission.GetEndMissionThrowDownType (1 -> the
// "1up" frames, 2 -> "skate"), Mission.GetWinState and Mission.GetTitle; SetEndOptions adds option 0 / 1 / 2 on A / B / X through
// Mission.GetNumEndMissionOptions / GetEndMissionOptionText; FillData reads HUDComponents.Results_GetLeaderboardDataBlock (8 items a
// row), Results_GetNumPlayers and Results_GetSelfRank. RECOVERED (Results_GetLeaderboardDataBlock 0x8265E950 over the 76-byte rows
// FrontEnd.Results_SetPlayerData 0x82854CD8 / 0x825ECA28 write): [0] rank (+0), [1] the int value as text (+4, FormatNumber), [2] the
// float (+12), [3] string +38, [4] the time (+60), [5] row == local player, [6] row index, [7] the player name (+16), rows in rank
// order. INFERRED: GetEndMissionThrowDownType from the challenge type, the +38 string empty, the time "-:--".
struct ThrowdownRow { int rank = 0, value = 0; double fvalue = 0; std::string name; bool local = false; };
class ThrowdownResultsScreen final : public RetailScreen {
public:
    explicit ThrowdownResultsScreen(std::shared_ptr<const AptMovieContext>);
    void setup(std::vector<EndMissionOption> slots, int throwdown_type, std::string title, std::vector<ThrowdownRow> rows, bool won);
    std::optional<EndMissionOption> take_choice() { auto c = choice_; choice_.reset(); return c; }
    // The option the button would pick (A / B / X = slots 0 / 1 / 2, resolved), without picking it: the host asks TU3's popups
    // (OptionSelect 0x825F13F8: 0xD5 Exit Party Play, 0xD9 Retry / Rematch) over the screen first.
    std::optional<EndMissionOption> option_for(FeInput) const;
    std::vector<std::string> sounds;
protected:
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    std::vector<EndMissionOption> slots_;
    int throwdown_ = 0;
    std::string title_;
    std::vector<ThrowdownRow> rows_;
    bool won_ = true;
    std::optional<EndMissionOption> choice_;
};

// A results table of the standings screen hudComponents/endchallengeoptions (screen 33; session notes
// tu3-contest-hud-results.md 2.3 / 3.4): what FrontEnd.Results_* wrote into one block of TU3's leaderboard state.
// Texts are string ids (the movie localizes them) or '#'-prefixed literals.
struct EndChallengeTable {
    struct Row { int place = 0; std::string name, score, status, time; float number = 0.f; };
    int type = 5;        // FrontEnd eResultsLBType (5 BestTrickNonElimInt: rank, name, score)
    int group = 0;       // 0 the final standings, 1 a round's results
    int self_rank = 0;   // the local player's place
    std::string title;   // Mission.GetTitle
    std::vector<std::string> columns;
    std::vector<Row> rows; // sorted by place
    std::vector<EndMissionOption> options; // its own buttons (SetEndChallengeOption writes into the active block); none: the screen's
};

// The team result movie hudComponents/endchallenge_teams (screen 35; FrontEndState_EndChallengeOptions for a contest whose
// activity has the team flag, intermediate rounds and the final result alike). RECOVERED (session notes team-contests-report.md):
// Mission.GetTeamResultsDataBlock() = 17 values: online, throwdown, title, isFinal, local team, local row, results type, then per
// team (name, place, score string, second string, member rows).
struct EndChallengeTeams {
    struct Team {
        std::string name;                          // '#'-literal team name (Teams.SetName; TU3 formats "#%s")
        int place = 1;                             // 1 the winner, 2 the loser, equal = draw (final: the Results_SetPlayerData place)
        std::string score, second;                 // '#'-literals; round results: round score, rounds won
        std::vector<std::vector<std::string>> rows; // member rows: rank among both teams, name, score, time (the movie shows as many as the type has columns, only the name for 13)
    };
    bool final_results = true; // Results_SetIsFinalResults
    int type = 10;              // eResultsLBType of the active block: 10 TeamChallengeInt, 11 TeamChallengeFloat, 13 Name (final)
    int local_team = 0, local_row = 0;
    std::array<Team, 2> teams;  // 0 = red (the player's team), 1 = blue
};
// The fe record a result page opens with (825F1F88, the end of OnEnter 825F0CE8): a round's standings, the winning team, won or lost;
// nothing for one player alone.
std::string_view end_page_sound(bool won, const std::vector<EndChallengeTable>& tables, const std::optional<EndChallengeTeams>& teams);

class EndChallengeScreen final : public RetailScreen {
public:
    // `name`: "EndChallengeSmall" (endchallenge_small / challengefailed_small) or "EndChallengeOptions" (the table movie).
    explicit EndChallengeScreen(std::shared_ptr<const AptMovieContext>, std::string name = "EndChallengeSmall");
    // The tables of the standings screen: the first is shown; the options Next (13) / Previous (14) switch (TU3: the round's
    // results first, Next = the final standings) and the movie refills (SetState 6).
    void set_tables(std::vector<EndChallengeTable> tables) { tables_ = std::move(tables); table_ = 0; final_seen_ = final_shown_ = false; }
    // Next has turned to the final standings for the first time (once: the announcers have a word about them, 8248C988).
    bool take_final_shown() { return std::exchange(final_shown_, false); }
    // The 1-Up / S.K.A.T.E. result movie challenge/throwdownresults (screen 24): Mission.GetEndMissionThrowDownType 1 / 2;
    // its rows are the tables' rows, the score column being the number of letters.
    void set_throwdown(int type) { throwdown_ = type; }
    // The team result movie hudComponents/endchallenge_teams (screen 35), name "EndChallengeTeams".
    void set_team_results(EndChallengeTeams teams) { teams_ = std::move(teams); has_teams_ = true; }
    int units = 1; // of a table's distances: 0 metres, else feet
    // The image a team's logo loads (Game.ImageRenderer_LoadTeamLogo(team, slot) -> ImageRenderer_Load(image, slot)): the
    // host's image name for that team ("teamlogo:<asset>"), "" for none.
    // `name`: that team's name as the screen shows it ('#'-literal).
    std::function<std::string(int team, const std::string& name)> team_logo;
    // The photo picker challenge/photoselect (screen 89 "PhotoSelect", opened by FrontEnd.OpenPhotoSelection(n)): n photos,
    // `selectable` = n >= 2 (HUDComponents.PhotoSelect_IsSelectionAvail; false = the movie shows only "Continue"), `layout`
    // = Mission.GetChallengePhotoLayout (0 Widescreen, 1 WidescreenSinglePage, 2 WidescreenTwoPage, 3 Standard,
    // 4 StandardSinglePage, 5 StandardTwoPage). Call before open(); the screen is then in picker mode: tab_next / tab_previous
    // (the RT / LT glyphs of the prev / next arrows) step the photo, select (A) confirms it.
    void set_photo_selection(int count, bool selectable, int layout = 0);
    // The photo the picker shows (0-based; stepping wraps).
    int photo_index() const { return photo_index_; }
    // The magazine page screens/mags_promo/mags_promo (screen 115, name "MagazinePromo"; TU3 FrontEndState_MagazinePromo,
    // FE state 69, pushed by the photo picker's confirm 82617FE8 for a cover challenge). `state` = the movie's SetState:
    // 0 FullPage, 1 Thrasher, 2 SBM, 3 / 4 two page standard / widescreen, 5 / 6 billboard standard / widescreen. `asset` =
    // what MagazinePromo.GetPhotoMemcardAsset answers: the host's FE image name of the photo taken (the page clip loads it
    // with LoadAsset(asset, 1) -> Game.ImageRenderer_LoadAsset). A takes option slot 0, B slot 1 (the movie's button help:
    // A Continue, B Retry, Y Edit: the host goes back to the picker). Call before open().
    void set_magazine(int state, std::string asset);
    bool magazine() const { return magazine_; }
    // The key just handled was one of the effect adjustments (the movie draws no feedback for them: the host moves the
    // photo effects): LEFT/RIGHT contrast, UP/DOWN brightness, RB saturation, X depth of field; drained by the host.
    std::vector<FeInput> photo_effects;
    // The stategraph's option slots (unresolved, as SetEndChallengeOption stored them), the win flag and Killed It.
    void setup(std::vector<EndMissionOption> slots, bool won, bool killed_it);
    // The option the player chose (resolved), once; the screen asks to close after a choice.
    std::optional<EndMissionOption> take_choice() { auto c = choice_; choice_.reset(); return c; }
    std::optional<EndMissionOption> option_for(FeInput) const; // as ThrowdownResultsScreen::option_for
    std::vector<std::string> sounds; // Audio.PlaySound cue names (FE_SOUND_RESULTS_SCREEN), drained by the host
protected:
    bool on_input(FeInput) override;
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;
private:
    const std::vector<EndMissionOption>& buttons() const { return table_ < tables_.size() && !tables_[table_].options.empty() ? tables_[table_].options : slots_; }
    std::vector<EndMissionOption> slots_;
    bool won_ = true, killed_it_ = false;
    std::optional<EndMissionOption> choice_;
    std::vector<EndChallengeTable> tables_;
    std::size_t table_ = 0;
    bool final_seen_ = false, final_shown_ = false;
    int throwdown_ = 0;
    EndChallengeTeams teams_;
    bool has_teams_ = false;
    bool magazine_ = false;
    int magazine_state_ = 0;
    std::string magazine_asset_;
    bool photo_ = false, photo_selectable_ = false;
    int photo_count_ = 0, photo_layout_ = 0, photo_index_ = 0;
    void on_open() override;
};
}
