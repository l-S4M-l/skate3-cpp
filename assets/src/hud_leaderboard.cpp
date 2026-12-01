// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/leaderboardhud APT script API (see hud_leaderboard.hpp). The movie draws everything.
#include "skate3/assets/hud_leaderboard.hpp"
#include "skate3/assets/apt_script.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
namespace skate3::assets {
std::string HudLeaderboardScreen::format_number(long long v) {
    const bool negative = v < 0;
    std::string digits = std::to_string(negative ? -v : v), out;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out.push_back(',');
        out.push_back(digits[i]);
    }
    return negative ? "-" + out : out;
}
HudLeaderboardScreen::HudLeaderboardScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original leaderboardhud movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original leaderboardhud controller missing");
}
HudLeaderboardScreen::~HudLeaderboardScreen() = default;
void HudLeaderboardScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void HudLeaderboardScreen::set(const Data& data) {
    if (data == data_) return;
    data_ = data;
    if (!shown_) return;
    if (data_.count != setup_count_ || data_.layout != setup_layout_) { setup_count_ = data_.count; setup_layout_ = data_.layout; state(3); }
    state(5);
}
void HudLeaderboardScreen::show(bool on) {
    if (on == shown_) return;
    if (on) {
        player_->root().set_visible(true); // the ScreenManager shows a loaded screen's clip (as HudTimerScreen)
        shown_ = true;
        setup_count_ = data_.count; setup_layout_ = data_.layout;
        state(3);
        state(1);
        state(5);
        set_up_ = true;
    } else {
        state(2);
        shown_ = false;
        player_->root().set_visible(false);
    }
}
void HudLeaderboardScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
    if (shown_) player_->root().set_visible(true);
}
void HudLeaderboardScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { if (shown_) player_->render(v, b); }
const HudLeaderboardScreen::Row& HudLeaderboardScreen::by_rank(int rank) const {
    // 0x8265DFD8 / 0x8265E510: the row whose rank matches, else the last row looked at
    static const Row none;
    const int n = std::min(data_.count, static_cast<int>(data_.rows.size()));
    for (int i = 0; i < n; ++i) if (data_.rows[static_cast<std::size_t>(i)].rank == rank) return data_.rows[static_cast<std::size_t>(i)];
    return n > 0 ? data_.rows[static_cast<std::size_t>(n - 1)] : none;
}
std::string HudLeaderboardScreen::value_text(const Row& r) const {
    // 0x8265DFD8, switch on (unsigned)(layout - 4): 0 RankNameTime -> the time 0x8265DDF8 (row+20); 2 RankNameFloatscore,
    // 5 / 6 RankName(Float)Distance -> 0x8265DF38 "%.1f" + ID_COMMON_DISTANCE (row+16); every other layout (IntStringInt,
    // ThrowDown, IntString, RankNameScore, Skate ...) FormatNumber(row+4). 0x8265DCF0: an ignored row shows ID_SCORE_NOT_COUNTED.
    if (r.ignored) return localize ? "#" + localize("ID_SCORE_NOT_COUNTED") : std::string("#--");
    const unsigned k = static_cast<unsigned>(data_.layout - 4);
    char text[64];
    if (k == 0) {
        const double t = std::max(0.0, r.fvalue2);
        const int whole = static_cast<int>(t);
        std::snprintf(text, sizeof text, "#%d:%02d.%02d", whole / 60, whole % 60, static_cast<int>((t - whole) * 100.0)); // PROVISIONAL time layout
        return text;
    }
    if (k == 2 || k == 5 || k == 6) {
        std::snprintf(text, sizeof text, "%.1f", std::max(0.0, r.fvalue));
        return "#" + std::string(text) + (localize ? " " + localize("ID_COMMON_DISTANCE") : std::string()); // PROVISIONAL join
    }
    return "#" + format_number(r.value);
}
AptValue HudLeaderboardScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents", "Mission", "FELeaderboard", "FELanguage"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    return {};
}
AptValue HudLeaderboardScreen::get(const AptValue& object, std::string_view member) {
    if (object.text == "_global.ScreenManager") { // screenmanager.apt init, RECOVERED (see hud_central.cpp)
        if (member == "mColour_Red") return AptValue::of(0x97230B);
        if (member == "mColour_OffWhite") return AptValue::of(0xFFFEEC);
        if (member == "mColour_White") return AptValue::of(0xFFFFFF);
    }
    return AptHost::get(object, member);
}
AptValue HudLeaderboardScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    const auto array = [](std::vector<AptValue> items) { return AptValue::of(AptScript::make_array(std::move(items))); };
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.HUDComponents") {
        // 0x8265DBC8. +424 with no variant: LeaderboardHUDData Reset 0x8266A5D0 calls SetContestVariantNameString 0x8266A800 with
        // "ID_COMMON_UNKNOWN", which copies the literal "#Unknown" (0x821F5A90); the movie's SetupScreen hides the variant line only
        // for "#Unknown" / "ID_COMMON_UNKNOWN" (RECOVERED). A bare "#" showed an empty line (Spot Battle without CumulativeScoring, HOM).
        if (method == "Leaderboard_GetSetupDataBlock")
            return array({AptValue::of(data_.count), AptValue::of(0), AptValue::of(data_.layout),
                          AptValue::of(data_.variant.empty() ? std::string("#Unknown") : "#" + data_.variant),
                          AptValue::of(data_.teams), AptValue::of(false), AptValue::of(data_.show_players)});
        if (method == "Leaderboard_GetLeaderboardNameBlock") { // 0x8265E510: names in rank order, then the two team names
            std::vector<AptValue> items;
            for (int rank = 1; rank <= data_.count; ++rank) items.push_back(AptValue::of(by_rank(rank).name));
            items.push_back(AptValue::of(std::string("#")));
            items.push_back(AptValue::of(std::string("#")));
            return array(std::move(items));
        }
        if (method == "Leaderboard_GetLeaderboardDataBlock") { // 0x8265DFD8
            std::vector<AptValue> items;
            int top = 0, bottom = 0;
            for (int rank = 1; rank <= data_.count; ++rank) {
                const auto& r = by_rank(rank);
                items.push_back(AptValue::of(r.rank));
                items.push_back(AptValue::of(r.value));
                items.push_back(AptValue::of(value_text(r)));
                items.push_back(AptValue::of(data_.party_play ? r.turn : r.highlight)); // GM_PartyPlay: +58, else +56
                items.push_back(AptValue::of(r.turn));                                     // +58
                items.push_back(AptValue::of(r.team + 1));
                items.push_back(AptValue::of(data_.teams ? (r.team != 0 ? bottom++ : top++) : rank - 1));
                items.push_back(AptValue::of(r.index));
            }
            for (int t = 0; t < 2; ++t) { // the team blocks: score text (+376), +372, +388
                items.push_back(AptValue::of(std::string("#0")));
                items.push_back(AptValue::of(1));
                items.push_back(AptValue::of(false));
            }
            return array(std::move(items));
        }
    }
    if (object.text == "_global.Mission" && method == "GetTitle") return AptValue::of(data_.title.empty() ? std::string("#") : data_.title);
    if (object.text == "_global.FELeaderboard" && method == "GetVoipStatus") return array({}); // UpdatePlayerVOIP acts online only
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
