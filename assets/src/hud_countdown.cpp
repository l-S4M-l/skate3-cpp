// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/hudcountdown APT script API (see hud_countdown.hpp). The movie draws everything.
#include "skate3/assets/hud_countdown.hpp"
#include "skate3/assets/apt_script.hpp"
#include "skate3/assets/hud_timer.hpp"
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <utility>
namespace skate3::assets {
HudCountdownScreen::HudCountdownScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original hudcountdown movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original hudcountdown controller missing");
}
HudCountdownScreen::~HudCountdownScreen() = default;
void HudCountdownScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void HudCountdownScreen::show(int count) {
    count_ = std::max(0, count);
    // The ScreenManager shows a loaded screen's clip (as HudTimerScreen); then SetState 2 = ShowCountdown.
    if (!shown_) { player_->root().set_visible(true); shown_ = true; }
    state(2);
}
bool HudCountdownScreen::follow(std::optional<int> timer, std::optional<float> left) {
    const bool started = std::exchange(timer_, timer) != timer;
    const int seconds = timer ? timer_hud_seconds(left.value_or(0.f)) : 0;
    const int before = std::exchange(left_, seconds);
    if (!timer || (started ? seconds == 0 : before == 0 || seconds == before)) return false;
    show(seconds);
    return true;
}
void HudCountdownScreen::hide() {
    if (!shown_) return;
    state(1);
    shown_ = false;
    player_->root().set_visible(false);
}
void HudCountdownScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
    if (shown_) player_->root().set_visible(true);
}
void HudCountdownScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { if (shown_) player_->render(v, b); }
AptValue HudCountdownScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents", "FELanguage", "Audio"}) if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    if (name.starts_with("FE_SOUND_")) return AptValue::of(std::string(name)); // the cue name, as hud_central.cpp (INFERRED)
    return {};
}
AptValue HudCountdownScreen::get(const AptValue& object, std::string_view member) { return AptHost::get(object, member); }
AptValue HudCountdownScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.HUDComponents" && method == "Countdown_GetCountdownTime") return AptValue::of("#" + std::to_string(count_));
    if (object.text == "_global.HUDComponents" && method == "Countdown_IsInStadium") return AptValue::of(false); // TU3 registers no such native
    if (object.text == "_global.FELanguage" && method == "GetLanguage") { // "English" (825AA7F0): the GO pictures' labels
        std::string name = apt_language();
        if (!name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
        return AptValue::of(name);
    }
    if (object.text == "_global.Audio" && method == "PlaySound") { if (!args.empty()) sounds.push_back(args[0].to_string()); return {}; }
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
