// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/dpo APT script API (see hud_dpo.hpp). The movie draws everything.
#include "skate3/assets/hud_dpo.hpp"

#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/hud_party.hpp"

#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace skate3::assets {
namespace {
std::string grouped(int value) { // FormatNumber(int, false): INFERRED thousands commas
    std::string digits = std::to_string(value < 0 ? -static_cast<long long>(value) : static_cast<long long>(value));
    for (int at = static_cast<int>(digits.size()) - 3; at > 0; at -= 3) digits.insert(static_cast<std::size_t>(at), ",");
    return (value < 0 ? "-" : "") + digits;
}
std::string distance(float metres) { // ID_COMMON_DISTANCE "{0:distance.1}": the port's distance text (feet, one decimal)
    char text[32];
    std::snprintf(text, sizeof text, "%.1f ft", static_cast<double>(metres) * 3.0);
    return text;
}
} // namespace

std::pair<std::string, std::string> dpo_hud_texts(const DpoHudBox& box) {
    const float a = box.first, b = box.second;
    if (a < 0.f) return {};
    switch (box.format) {
    case 1: return {grouped(static_cast<int>(a)), "#" + grouped(static_cast<int>(b)) + " pts"};      // Points: ID_DPO_STR_POINTS
    case 2: return {HudHomScoringScreen::time_text(a), "#" + HudHomScoringScreen::time_text(b)};       // Time
    case 3: return {distance(a), "#" + distance(b)};                                                   // Distance
    case 4: return {grouped(static_cast<int>(a)), "#" + std::to_string(static_cast<int>(b)) + " Finished"}; // Players: ID_DPO_STR_FINISHED
    default: return {grouped(static_cast<int>(a)), "#" + grouped(static_cast<int>(b))};               // Ints: ID_COMMON_NUMBER
    }
}

DpoHudScreen::DpoHudScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original dpo movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original dpo controller missing");
}
DpoHudScreen::~DpoHudScreen() = default;

void DpoHudScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}

void DpoHudScreen::set(std::optional<DpoHudModel> model) {
    if (!model) {
        if (shown_) { state(2); shown_ = false; player_->root().set_visible(false); }
        return;
    }
    const float below = leaderboard_height ? leaderboard_height() : 0.f;
    const bool place = !shown_ || model->two != model_.two || below != stacked_on_; // SetupDPO (also when the standings box changed height)
    const bool status = place || model->status != model_.status, values = place || !(*model == model_);
    model_ = *model;
    stacked_on_ = below;
    if (place) { player_->root().set_visible(true); state(1); shown_ = true; }
    if (status) state(10 + std::clamp(model_.status, 0, 4)); // (Refresh 826677C0: the status first, its frame is the highlight's again after 3)
    if (values) state(3);
}

void DpoHudScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
    if (shown_) player_->root().set_visible(true);
}

void DpoHudScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (shown_) player_->render(v, b);
}

AptValue DpoHudScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    if (name == "LeaderboardHUD_Height") return AptValue::of(leaderboard_height ? leaderboard_height() : 0.f);
    return {};
}

AptValue DpoHudScreen::get(const AptValue& object, std::string_view member) {
    if (object.text == "_global.ScreenManager") { // screenmanager.apt init, RECOVERED (see hud_central.cpp)
        if (member == "mColour_Red") return AptValue::of(0x97230B);
        if (member == "mColour_OffWhite") return AptValue::of(0xFFFEEC);
        if (member == "mColour_White") return AptValue::of(0xFFFFFF);
    }
    return AptHost::get(object, member);
}

AptValue DpoHudScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.ScreenManager") return {};
    if (object.text == "_global.HUDComponents") {
        if (method == "DPO_IsUsingTwoDPOs") return AptValue::of(model_.two);
        if (method == "DPO_GetParams") {
            std::vector<AptValue> values;
            for (std::size_t i = 0; i < (model_.two ? 2u : 1u); ++i) {
                const auto& box = model_.boxes[i];
                const auto texts = dpo_hud_texts(box);
                values.insert(values.end(), {AptValue::of(texts.first), AptValue::of(texts.second), AptValue::of(box.title), AptValue::of(0), AptValue::of(box.highlight)});
            }
            return AptValue::of(AptScript::make_array(std::move(values)));
        }
    }
    missing_.insert(object.text + "." + std::string(method));
    return {};
}

} // namespace skate3::assets
