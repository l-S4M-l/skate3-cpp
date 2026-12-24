// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/leaderboardhud APT script API (see hud_leaderboard_contest.hpp). The movie draws everything.
#include "skate3/assets/hud_leaderboard_contest.hpp"

#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/hud_party.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace skate3::assets {

std::string leaderboard_hud_value(int menu_type, const LeaderboardHudModel::Row& row) {
    if (menu_type != 4) return leaderboard_hud_value(menu_type, row.value, row.number);
    if (!row.timed && row.rank == 1) return "#--"; // RankNameTime (8265DFD8, 8265DDF8): the first one, nobody has a gap yet, a time, a gap
    if (std::abs(row.number) <= 1.1920929e-7f) return "ID_RACE_LEADER";
    return (row.timed ? "#" : "#+") + HudHomScoringScreen::time_text(row.number);
}

std::string leaderboard_hud_value(int menu_type, int value, float number) {
    char text[48];
    if (menu_type == 6 || menu_type == 9 || menu_type == 10) {                       // float score / distance: "%.1f"
        std::snprintf(text, sizeof text, "#%.1f", static_cast<double>(number));
        return text;
    }
    // FormatNumber(int, true): a '#'-prefixed literal (INFERRED: thousands grouped with commas)
    std::string digits = std::to_string(value < 0 ? -static_cast<long long>(value) : static_cast<long long>(value));
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(static_cast<std::size_t>(at), ",");
    return std::string("#") + (value < 0 ? "-" : "") + digits;
}

LeaderboardHudScreen::LeaderboardHudScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original leaderboardhud movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original leaderboardhud controller missing");
}
LeaderboardHudScreen::~LeaderboardHudScreen() = default;

void LeaderboardHudScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}

void LeaderboardHudScreen::set(std::optional<LeaderboardHudModel> model) {
    if (!model || model->rows.empty()) {
        if (shown_) { state(2); shown_ = false; player_->root().set_visible(false); }
        return;
    }
    // "dirty" (ranks, players, names, highlights, variant, type): SetupScreen + RefreshAll; a score alone: RefreshAll (state 5)
    bool dirty = !shown_ || model->menu_type != model_.menu_type || model->show_players != model_.show_players || model->variant != model_.variant ||
                 model->title != model_.title || model->rows.size() != model_.rows.size() || model->teams != model_.teams ||
                 model->team[0].name != model_.team[0].name || model->team[1].name != model_.team[1].name ||
                 model->team[0].rank != model_.team[0].rank || model->team[1].rank != model_.team[1].rank ||
                 model->team[0].highlight != model_.team[0].highlight || model->team[1].highlight != model_.team[1].highlight;
    bool scores = false;
    for (std::size_t i = 0; !dirty && i < model->rows.size(); ++i) {
        const auto& a = model->rows[i];
        const auto& b = model_.rows[i];
        dirty = a.rank != b.rank || a.name != b.name || a.highlight != b.highlight || a.timed != b.timed || a.turn != b.turn || a.slot != b.slot || a.team != b.team;
        scores = scores || a.value != b.value || a.number != b.number;
    }
    for (int t = 0; t < 2; ++t) scores = scores || model->team[t].value != model_.team[t].value || model->team[t].number != model_.team[t].number;
    model_ = std::move(*model);
    if (!shown_) { player_->root().set_visible(true); state(1); shown_ = true; }
    if (dirty) { state(3); state(4); }
    else if (scores) state(5);
}

void LeaderboardHudScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
    if (shown_) player_->root().set_visible(true); // (as HudTimerScreen: the root's frame action hides it on a loop)
}

void LeaderboardHudScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (shown_) player_->render(v, b);
}

const LeaderboardHudModel::Row* LeaderboardHudScreen::ranked(std::size_t k) const {
    const LeaderboardHudModel::Row* last = nullptr;
    for (const auto& row : model_.rows) {
        last = &row;
        if (row.rank == static_cast<int>(k) + 1) return &row;
    }
    return last;
}

AptValue LeaderboardHudScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents", "Mission", "FELeaderboard"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    return {};
}

AptValue LeaderboardHudScreen::get(const AptValue& object, std::string_view member) {
    if (object.text == "_global.ScreenManager") { // screenmanager.apt init, RECOVERED (see hud_central.cpp)
        if (member == "mColour_Red") return AptValue::of(0x97230B);
        if (member == "mColour_OffWhite") return AptValue::of(0xFFFEEC);
        if (member == "mColour_White") return AptValue::of(0xFFFFFF);
    }
    return AptHost::get(object, member);
}

AptValue LeaderboardHudScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.ScreenManager") return {}; // IntroComplete / OutroComplete
    if (object.text == "_global.Mission" && method == "GetTitle") return AptValue::of("#" + model_.title);
    if (object.text == "_global.FELeaderboard" && method == "GetVoipStatus") return AptValue::of(std::string("invisible"));
    if (object.text == "_global.HUDComponents") {
        const auto players = static_cast<int>(model_.rows.size());
        const int top = static_cast<int>(std::count_if(model_.rows.begin(), model_.rows.end(), [](const auto& row) { return row.team == 0; })); // L+384
        if (method == "Leaderboard_GetSetupDataBlock")
            return AptValue::of(AptScript::make_array({AptValue::of(players), AptValue::of(model_.teams ? top : 0), AptValue::of(model_.menu_type),
                                                       AptValue::of(model_.variant.empty() ? std::string("#Unknown") : "#" + model_.variant),
                                                       AptValue::of(model_.teams), AptValue::of(false), AptValue::of(model_.show_players)}));
        if (method == "Leaderboard_GetLeaderboardNameBlock") {
            std::vector<AptValue> names;
            for (std::size_t k = 0; k < model_.rows.size(); ++k) names.push_back(AptValue::of("#" + ranked(k)->name));
            for (const auto& team : model_.team) names.push_back(AptValue::of("#" + (model_.teams ? team.name : std::string())));
            return AptValue::of(AptScript::make_array(std::move(names)));
        }
        if (method == "Leaderboard_GetLeaderboardDataBlock") {
            std::vector<AptValue> data;
            int next[2] = {0, top}; // sub_8265DFD8: the display index counts inside the team's column (team 1 starts after team 0's rows)
            for (std::size_t k = 0; k < model_.rows.size(); ++k) {
                const auto& row = *ranked(k);
                const int index = model_.teams && row.team >= 0 ? next[row.team & 1]++ : static_cast<int>(k);
                data.push_back(AptValue::of(row.rank));
                data.push_back(AptValue::of(row.value));
                data.push_back(AptValue::of(leaderboard_hud_value(model_.menu_type, row)));
                data.push_back(AptValue::of(row.highlight));
                data.push_back(AptValue::of(row.turn));
                data.push_back(AptValue::of(model_.teams && row.team >= 0 ? row.team + 1 : 0)); // team + 1 (0 none)
                data.push_back(AptValue::of(index));                 // display row clip: index in its column
                data.push_back(AptValue::of(row.slot));
            }
            for (const auto& team : model_.team) { // score string (layout 6: "%.1f"), rank, highlight
                data.push_back(AptValue::of(model_.menu_type == 6 ? [&] { char text[48]; std::snprintf(text, sizeof text, "#%.1f", static_cast<double>(team.number)); return std::string(text); }()
                                                                  : leaderboard_hud_value(0, team.value, 0.f))); // 0x8265E2E8: every other layout the integer
                data.push_back(AptValue::of(team.rank));
                data.push_back(AptValue::of(team.highlight));
            }
            return AptValue::of(AptScript::make_array(std::move(data)));
        }
    }
    missing_.insert(object.text + "." + std::string(method));
    return {};
}

} // namespace skate3::assets
