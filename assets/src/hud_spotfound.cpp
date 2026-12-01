// SPDX-License-Identifier: GPL-3.0-only
// Original challenge/spotfound APT script API (see hud_spotfound.hpp). The movie draws everything.
#include "skate3/assets/hud_spotfound.hpp"
#include "skate3/assets/apt_script.hpp"
#include <algorithm>
#include <stdexcept>
namespace skate3::assets {
HudSpotFoundScreen::HudSpotFoundScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original spotfound movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original spotfound controller missing");
    player_->root().set_visible(false);
}
HudSpotFoundScreen::~HudSpotFoundScreen() = default;
void HudSpotFoundScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void HudSpotFoundScreen::show(std::string title, bool party_play) {
    title_ = std::move(title);
    party_play_ = party_play;
    // The ScreenManager shows a loaded screen's clip (as HudCountdownScreen), then the NIS state's SetState 4.
    player_->root().set_visible(true);
    shown_ = visible_ = true;
    outro_seconds_ = 0.0;
    state(4);
}
void HudSpotFoundScreen::hide() {
    if (!shown_) return;
    shown_ = false;
    state(5);
    outro_seconds_ = 1.0; // INFERRED: the outro plays out, then the screen is gone (the FE state's pop)
}
void HudSpotFoundScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
    if (!shown_ && visible_ && (outro_seconds_ -= seconds) <= 0.0) { visible_ = false; player_->root().set_visible(false); }
    if (visible_) player_->root().set_visible(true);
}
void HudSpotFoundScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { if (visible_) player_->render(v, b); }
AptValue HudSpotFoundScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "Mission", "Audio", "FELanguage", "HUDComponents"}) if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    if (name.starts_with("FE_SOUND_")) return AptValue::of(std::string(name)); // the cue name, as hud_central.cpp (INFERRED)
    return {};
}
AptValue HudSpotFoundScreen::get(const AptValue& object, std::string_view member) { return AptHost::get(object, member); }
AptValue HudSpotFoundScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.ScreenManager" && (method == "RegisterScreen" || method == "IntroComplete" || method == "OutroComplete")) return {};
    if (object.text == "_global.Mission" && method == "GetIsPartyPlayMission") return AptValue::of(party_play_);
    if (object.text == "_global.Mission" && method == "GetIsOnlineMission") return AptValue::of(false);
    if (object.text == "_global.Mission" && method == "GetTitle") return AptValue::of("#" + title_);
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    if (object.text == "_global.Audio" && (method == "PlaySound" || method == "PlayHUDOwnSpotAnimSound")) {
        sounds.push_back(method == "PlaySound" && !args.empty() ? args[0].to_string() : std::string(method));
        return {};
    }
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
