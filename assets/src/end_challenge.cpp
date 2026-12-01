// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/end_challenge.hpp"
#include "skate3/assets/apt_script.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <array>

namespace skate3::assets {
EndMissionOption resolve_end_mission_option(EndMissionOption o, bool won) {
    if (o == EndMissionOption::ContinueRetry) return won ? EndMissionOption::Continue : EndMissionOption::Retry;
    if (o == EndMissionOption::RetryQuit) return won ? EndMissionOption::Retry : EndMissionOption::Quit;
    return o;
}
const char* end_mission_option_text(EndMissionOption o) {
    static constexpr std::array<const char*, 20> table{
        "ID_COMMON_CONTINUE", "ID_COMMON_RETRY", "ID_PARTYPLAY_REMATCH", "ID_MEDIA_VIEW_PHOTO_CAPS", "ID_REPLAY_EDITREPLAY",
        "ID_COMMON_SAVE_REPLAY_CAPS", "ID_ONLINE_SCORES_CAPS", "ID_DEMO_PHOTOCHALLENGE_VIEWPHOTO", "ID_COMMON_QUIT",
        "ID_COMMON_HIGHLIGHTREEL_CAPS", "ID_COMMON_UNKNOWN", "ID_COMMON_UNKNOWN", "ID_COMMON_UNKNOWN", "ID_COMMON_NEXT",
        "ID_COMMON_PREVIOUS", "ID_LOGBOOK_NOT_COMPLETED", "ID_PARTYPLAY_EXIT_GAME", "ID_PARTYPLAY_CHANGE_SETTINGS",
        "ID_COMMON_MORE_ACTIVITIES", "ID_COMMON_CHANGE_DIFFICULTY"};
    const auto i = static_cast<std::size_t>(o);
    return i < table.size() ? table[i] : "ID_COMMON_UNKNOWN";
}
EndChallengeScreen::EndChallengeScreen(std::shared_ptr<const AptMovieContext> movie, std::string name)
    : RetailScreen(std::move(movie), std::move(name), {"Mission", "Audio", "HUDComponents", "FELeaderboard", "MagazinePromo"}) {}
void EndChallengeScreen::set_magazine(int state, std::string asset) {
    magazine_ = true;
    magazine_state_ = state;
    magazine_asset_ = std::move(asset);
    rebuild_each_open_ = true; // every page starts from the movie's first frame (the page clips are set by SetState once)
}
void EndChallengeScreen::set_photo_selection(int count, bool selectable, int layout) {
    photo_ = true;
    photo_count_ = std::max(0, count);
    photo_selectable_ = selectable;
    photo_layout_ = layout;
    photo_index_ = 0;
    photo_confirmed_ = false;
    photo_effects.clear();
    rebuild_each_open_ = true; // the constructor reads Mission.GetChallengePhotoLayout once: build the movie afresh each open
}
// The native FE state's first SetState: highlight photo 0 in the bar (PhotoSelect state, INFERRED: +84 = 0 on enter).
void EndChallengeScreen::on_open() {
    if (magazine_) { queue_state(magazine_state_); return; } // FrontEndState_MagazinePromo: SetState(coverage class)
    if (photo_ && photo_selectable_ && photo_count_ > 0) queue_state(photo_index_);
}
void EndChallengeScreen::setup(std::vector<EndMissionOption> slots, bool won, bool killed_it) {
    slots_ = std::move(slots);
    if (slots_.size() > 4) slots_.resize(4);
    won_ = won;
    killed_it_ = killed_it;
    choice_.reset();
}
std::optional<EndMissionOption> EndChallengeScreen::option_for(FeInput input) const {
    // FrontEndState_EndChallengeOptions::ReceiveInput 825F12E8: A / B / X pick option 0 / 1 / 2 (the glyphs AddItem
    // gave them). INFERRED: the FeInput select / back / option codes are the A / B / X buttons of the crossbar tables.
    int index = input == FeInput::select ? 0 : input == FeInput::back ? 1 : input == FeInput::option ? 2 : -1;
    if (index < 0) return std::nullopt;
    int count = 0;
    while (count < static_cast<int>(slots_.size()) && slots_[count] != EndMissionOption::Unknown) ++count;
    if (index >= count) return std::nullopt;
    return resolve_end_mission_option(slots_[index], won_);
}
bool EndChallengeScreen::on_input(FeInput input) {
    if (magazine_) { // the movie's UpdateInput is empty: the native state takes A (Continue) and B (Retry)
        const int slot = input == FeInput::select ? 0 : input == FeInput::back ? 1 : -1;
        if (slot < 0 || slot >= static_cast<int>(slots_.size()) || slots_[slot] == EndMissionOption::Unknown) return false;
        choice_ = resolve_end_mission_option(slots_[slot], won_);
        return true;
    }
    if (photo_) {
        // The picker movie has an empty UpdateInput: every key is the native state's (sub_82617458, INFERRED mapping from the
        // glyphs the movie shows). SetState(-1) / (-2) flash the next / previous arrow, SetState(k) moves the bar to photo k,
        // SetState(-3) glows the take-photo button.
        if (photo_selectable_ && (input == FeInput::tab_next || input == FeInput::tab_previous)) {
            const int step = input == FeInput::tab_next ? 1 : -1;
            // TU3's input handler (sub_82617458, codes 7 / 10) WRAPS: past the last shot comes the first, before the first the last
            const int to = photo_count_ > 0 ? ((photo_index_ + step) % photo_count_ + photo_count_) % photo_count_ : 0;
            set_state(step > 0 ? -1 : -2);
            if (to != photo_index_) { photo_index_ = to; set_state(to); }
            return false;
        }
        if (photo_selectable_ && (input == FeInput::left || input == FeInput::right || input == FeInput::up || input == FeInput::down ||
                                  input == FeInput::rb || input == FeInput::option)) {
            photo_effects.push_back(input);
            return false;
        }
        int slot = input == FeInput::select ? 0 : input == FeInput::back ? 1 : -1;
        if (slot < 0 || slot >= static_cast<int>(slots_.size()) || slots_[slot] == EndMissionOption::Unknown) return false;
        if (slot == 0) { photo_confirmed_ = true; set_state(-3); }
        choice_ = resolve_end_mission_option(slots_[slot], won_);
        return true;
    }
    const auto option = option_for(input);
    if (!option) return false;
    // Next / Previous page through the result tables (the round's results, then the final standings)
    if (*option == EndMissionOption::Next && table_ + 1 < tables_.size()) { ++table_; set_state(6); return false; }
    if (*option == EndMissionOption::Previous && table_ > 0) { --table_; set_state(6); return false; }
    choice_ = option;
    return true;
}
std::optional<AptValue> EndChallengeScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    if (object == "Mission") {
        if (method == "GetNumEndMissionOptions") {
            int count = 0;
            while (count < static_cast<int>(slots_.size()) && slots_[count] != EndMissionOption::Unknown) ++count;
            return AptValue::of(count);
        }
        if (method == "GetEndMissionOptionText") {
            const int i = args.empty() ? 0 : static_cast<int>(args[0].to_number());
            if (i < 0 || i >= static_cast<int>(slots_.size())) return AptValue::of("#");
            const auto o = resolve_end_mission_option(slots_[i], won_);
            if (o == EndMissionOption::Unknown) return AptValue::of("#");
            return AptValue::of(end_mission_option_text(o));
        }
        if (method == "Results_GetKilledIt") return AptValue::of(killed_it_);
        if (method == "GetChallengePhotoLayout") return AptValue::of(photo_layout_);
        if (method == "GetWinState") return AptValue::of(won_);
        if (method == "GetEndMissionThrowDownType") return AptValue::of(throwdown_);
        if (method == "GetTitle") return AptValue::of(table_ < tables_.size() ? tables_[table_].title : std::string("#"));
        // sMethod 825BD5A8 (mislabelled UnlockCmdTranslator::sMethod_Character_GetUnlockedList): 17 values, see EndChallengeTeams
        if (method == "GetTeamResultsDataBlock") {
            const auto& t = teams_;
            std::vector<AptValue> data{AptValue::of(false), AptValue::of(0), AptValue::of(std::string("#")), AptValue::of(t.final_results),
                                       AptValue::of(t.local_team), AptValue::of(t.local_row), AptValue::of(t.type)};
            for (const auto& team : t.teams) {
                data.push_back(AptValue::of(team.name));
                data.push_back(AptValue::of(team.place));
                data.push_back(AptValue::of(team.score));
                data.push_back(AptValue::of(team.second));
                std::vector<AptValue> rows;
                for (const auto& row : team.rows) {
                    std::vector<AptValue> cells;
                    for (const auto& cell : row) cells.push_back(AptValue::of(cell));
                    rows.push_back(AptValue::of(AptScript::make_array(std::move(cells))));
                }
                data.push_back(AptValue::of(AptScript::make_array(std::move(rows))));
            }
            return AptValue::of(AptScript::make_array(std::move(data)));
        }
        if (method == "GetResultsStatusText") return AptValue::of(std::string("#"));  // online only
        if (method == "GetResultsStatusTimer") return AptValue::of(0);
    }
    if (object == "FELeaderboard" && method == "EndChallengeTeams_GetLeaderboardNavData") { // numRowsLeft, numRowsRight, selectedColumn, selectedRow, playerColumn, playerRank
        return AptValue::of(AptScript::make_array({AptValue::of(static_cast<int>(teams_.teams[0].rows.size())), AptValue::of(static_cast<int>(teams_.teams[1].rows.size())),
                                                  AptValue::of(0), AptValue::of(0), AptValue::of(teams_.local_team), AptValue::of(teams_.local_row + 1)}));
    }
    if (object == "HUDComponents") { // the standings table (FrontEndState_LeaderBoard's active block)
        const EndChallengeTable* t = table_ < tables_.size() ? &tables_[table_] : nullptr;
        if (method == "Results_GetNumPlayers") return AptValue::of(t ? static_cast<int>(t->rows.size()) : 0);
        if (method == "Results_GetLayoutType") return AptValue::of(t ? t->type : 5);
        if (method == "Results_GetLeaderboardType") return AptValue::of(t ? t->group : 0);
        if (method == "Results_GetSelfRank") return AptValue::of(t ? t->self_rank : 0);
        if (method == "Results_GetThrowdownType") return AptValue::of(throwdown_);
        if (method == "Results_GetLeaderboardMainTitle") return AptValue::of(t ? t->title : std::string("#"));
        if (method == "Results_GetLeaderboardColTitle") {
            const auto column = args.empty() ? 0u : static_cast<std::size_t>(args[0].to_number());
            return AptValue::of(t && column < t->columns.size() ? t->columns[column] : std::string("#"));
        }
        if (method == "NumberToDistance") { // sMethod_NumberToDistance 826635F8 (HOST: one decimal, no unit conversion)
            char text[32];
            std::snprintf(text, sizeof text, "#%.1f", args.empty() ? 0. : static_cast<double>(args[0].to_number()));
            return AptValue::of(std::string(text));
        }
        if (method == "Results_GetLeaderboardDataBlock") { // 8 values per row, sorted by place
            std::vector<AptValue> block;
            if (t)
                for (std::size_t k = 0; k < t->rows.size(); ++k) {
                    const auto& row = t->rows[k];
                    block.push_back(AptValue::of(row.place));
                    block.push_back(AptValue::of(row.score));
                    block.push_back(AptValue::of(row.number));
                    block.push_back(AptValue::of(row.status.empty() ? std::string("#") : row.status));
                    block.push_back(AptValue::of(row.time.empty() ? std::string("#") : row.time));
                    block.push_back(AptValue::of(false));
                    block.push_back(AptValue::of(static_cast<int>(k)));
                    block.push_back(AptValue::of(row.name));
                }
            return AptValue::of(AptScript::make_array(std::move(block)));
        }
    }
    if (object == "Game" && method == "IsOnlineMode") return AptValue::of(false);
    if (object == "MagazinePromo" && method == "GetPhotoMemcardAsset") return AptValue::of(magazine_asset_);
    if (object == "Game" && method == "GetOnlineTimeRemainingString") return AptValue::of(std::string());
    if (magazine_ && object == "Game" && method == "ImageRenderer_LoadAsset") { // the page clip's LoadAsset(asset, 1)
        if (!args.empty() && args[0].to_string() == magazine_asset_ && !magazine_asset_.empty())
            return invoke(AptValue::of("Game"), "ImageRenderer_Load", std::array{AptValue::of(magazine_asset_), args.size() > 1 ? args[1] : AptValue{}});
        events.push_back("magazine image not available: " + (args.empty() ? std::string() : args[0].to_string()));
        return AptValue{};
    }
    if (object == "Game" && method == "ImageRenderer_LoadTeamLogo") { // image_renderer.LoadTeamLogoTexture(team, 1)
        std::string a; for (const auto& v : args) a += v.to_string() + ",";
        events.push_back("LOGO ImageRenderer_LoadTeamLogo(" + a + ")");
        // the team's logo into the loader's image slot, as the team screens load a logo asset (ImageRenderer_Load(name, slot))
        if (team_logo && !args.empty()) {
            const int team = static_cast<int>(args[0].number);
            const bool known = has_teams_ && team >= 0 && team < static_cast<int>(teams_.teams.size());
            const auto image = team_logo(team, known ? teams_.teams[static_cast<std::size_t>(team)].name : std::string());
            if (!image.empty()) return invoke(AptValue::of("Game"), "ImageRenderer_Load", std::array{AptValue::of(image), args.size() > 1 ? args[1] : AptValue{}});
        }
        return AptValue{};
    }
    if (object == "Mission" && method == "SetKilledItShakeActivation") return AptValue{}; // the win frame's effect hook (no-op)
    if (object == "HUDComponents") { // PhotoSelect_* (FrontEnd.OpenPhotoSelection state data +92 / +88)
        if (method == "PhotoSelect_GetNumPhotos") return AptValue::of(photo_count_);
        if (method == "PhotoSelect_IsSelectionAvail") return AptValue::of(photo_selectable_);
    }
    if (object == "Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return AptValue{}; }
    return RetailScreen::native(object, method, args);
}

// ==== Party Play ==== versus results (challenge/throwdownresults)
ThrowdownResultsScreen::ThrowdownResultsScreen(std::shared_ptr<const AptMovieContext> movie)
    : RetailScreen(std::move(movie), "ThrowdownResults", {"Mission", "HUDComponents", "Audio"}) {
    waits_for_intro_ = false; // RECOVERED: the movie never calls ScreenManager.IntroComplete (its input is live once it is up)
}
void ThrowdownResultsScreen::setup(std::vector<EndMissionOption> slots, int throwdown_type, std::string title, std::vector<ThrowdownRow> rows, bool won) {
    slots_ = std::move(slots);
    if (slots_.size() > 3) slots_.resize(3);
    throwdown_ = throwdown_type;
    title_ = std::move(title);
    rows_ = std::move(rows);
    std::stable_sort(rows_.begin(), rows_.end(), [](const auto& a, const auto& b) { return a.rank < b.rank; }); // sub_8266BA50
    won_ = won;
    choice_.reset();
}
std::optional<EndMissionOption> ThrowdownResultsScreen::option_for(FeInput input) const {
    const int index = input == FeInput::select ? 0 : input == FeInput::back ? 1 : input == FeInput::option ? 2 : -1;
    if (index < 0 || index >= static_cast<int>(slots_.size()) || slots_[static_cast<std::size_t>(index)] == EndMissionOption::Unknown) return std::nullopt;
    return resolve_end_mission_option(slots_[static_cast<std::size_t>(index)], won_);
}
bool ThrowdownResultsScreen::on_input(FeInput input) {
    choice_ = option_for(input);
    return choice_.has_value();
}
std::optional<AptValue> ThrowdownResultsScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    static const bool trace = [] { char* e = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&e, &n, "SKATE3_TRACE_THROWDOWN") == 0 && e; std::free(e); return on; }();
    if (trace) std::fprintf(stderr, "THROWDOWN native %.*s.%.*s\n", static_cast<int>(object.size()), object.data(), static_cast<int>(method.size()), method.data());
    if (object == "Mission") {
        if (method == "GetEndMissionThrowDownType") return AptValue::of(throwdown_);
        if (method == "GetWinState") return AptValue::of(won_);
        if (method == "GetTitle") return AptValue::of(title_.empty() ? std::string("#") : title_);
        if (method == "GetNumEndMissionOptions") return AptValue::of(static_cast<int>(slots_.size()));
        if (method == "GetEndMissionOptionText") {
            const int i = args.empty() ? 0 : static_cast<int>(args[0].to_number());
            if (i < 0 || i >= static_cast<int>(slots_.size())) return AptValue::of("#");
            return AptValue::of(end_mission_option_text(resolve_end_mission_option(slots_[static_cast<std::size_t>(i)], won_)));
        }
    }
    if (object == "HUDComponents") {
        if (method == "Results_GetNumPlayers") return AptValue::of(static_cast<int>(rows_.size()));
        if (method == "Results_GetSelfRank") {
            for (const auto& r : rows_) if (r.local) return AptValue::of(r.rank);
            return AptValue::of(1);
        }
        if (method == "Results_GetLeaderboardDataBlock") {
            std::vector<AptValue> items;
            for (std::size_t i = 0; i < rows_.size(); ++i) {
                const auto& r = rows_[i];
                items.push_back(AptValue::of(r.rank));
                items.push_back(AptValue::of("#" + std::to_string(r.value)));
                items.push_back(AptValue::of(r.fvalue));
                items.push_back(AptValue::of(std::string("#")));
                items.push_back(AptValue::of(std::string("#-:--")));
                items.push_back(AptValue::of(r.local));
                items.push_back(AptValue::of(static_cast<int>(i)));
                items.push_back(AptValue::of("#" + r.name));
            }
            return AptValue::of(AptScript::make_array(std::move(items)));
        }
    }
    if (object == "Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return AptValue{}; }
    return RetailScreen::native(object, method, args);
}
}
