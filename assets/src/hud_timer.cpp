// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/hudtimer APT script API (see hud_timer.hpp). The movie draws everything.
#include "skate3/assets/hud_timer.hpp"
#include "skate3/assets/apt_script.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <stdexcept>
namespace skate3::assets {
// (5 s of 60 Hz ticks are 5.0000005 in single precision)
int timer_hud_seconds(float seconds) { return static_cast<int>(std::ceil(std::max(0.f, seconds - .001f))); }
std::string timer_hud_text(float seconds) {
    const int total = timer_hud_seconds(seconds);
    const int minutes = total / 60, secs = total % 60;
    char text[32];
    if (minutes > 0) std::snprintf(text, sizeof text, "%02d:%02d", minutes, secs);
    else std::snprintf(text, sizeof text, "%02d", secs);
    return text;
}
HudTimerScreen::HudTimerScreen(std::shared_ptr<const AptMovieContext> movie) : movie_(std::move(movie)) {
    if (!movie_) throw std::runtime_error("Original hudtimer movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    player_->flush_actions();
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original hudtimer controller missing");
}
HudTimerScreen::~HudTimerScreen() = default;
void HudTimerScreen::state(int n) {
    const AptValue args[] = {AptValue::of(n)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void HudTimerScreen::set_time(std::optional<float> seconds) {
    if (!seconds) {
        if (shown_) { state(2); shown_ = false; player_->root().set_visible(false); }
        time_.reset();
        last_ = -1.f;
        return;
    }
    time_ = seconds;
    // The movie's first frame hides its root; the ScreenManager shows a loaded screen's clip (screenmanager.apt 0x678,
    // as pause_submenus.cpp does for the FE screens), then Show(true) plays hudintro.
    if (!shown_) { player_->root().set_visible(true); state(1); shown_ = true; state(5); }
    // TimerHUD::UpdateTime 82663940: below 10.0 s (0x821963E4) state 4 (flash + big: the digits pop and fade over the
    // movie's 60-frame flash) whenever the whole-second value changes (82663A68 compares the rounded old / new times);
    // back above 10 s after being below sends state 5. Each of those last seconds ticks (82663AB0: the fe sound timer_end).
    // The text (state 3, Timer_GetData) is only refreshed when the whole-second value (ceil) changes.
    constexpr float warning = 10.f;
    const bool second_changed = last_ < 0.f || timer_hud_seconds(last_) != timer_hud_seconds(*seconds);
    if (*seconds < warning && second_changed) { state(4); sounds.emplace_back("FE_SOUND_TIMER_END"); }
    else if (*seconds > warning && last_ >= 0.f && last_ < warning) state(5);
    last_ = *seconds;
    if (second_changed) state(3);
}
void HudTimerScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) { clock_ -= step; player_->advance(); }
    // The root's frame action (_visible = false) runs again when its timeline loops; the ScreenManager owns the
    // shown screen's visibility, so keep it while the timer is up.
    if (shown_) player_->root().set_visible(true);
}
std::string HudTimerScreen::describe() const {
    auto& root = player_->root();
    std::size_t children = 0;
    root.for_each_child([&](const AptInstance&) { ++children; });
    std::string out = "root visible " + std::to_string(root.visible()) + " frame " + std::to_string(root.current_frame()) + "/" +
                      std::to_string(root.frame_count()) + " children " + std::to_string(children) + " screen " + (screen_.is_undefined() ? "undefined" : "set");
    for (const auto& m : missing_) out += " missing:" + m;
    std::function<void(const AptInstance&, int)> walk = [&](const AptInstance& i, int depth) {
        out += "\n   " + std::string(depth * 2, ' ') + (i.name().empty() ? "?" : i.name()) + " ch" + std::to_string(i.character_id()) + " f" +
               std::to_string(i.current_frame()) + " vis" + std::to_string(i.visible()) + " a" + std::to_string(static_cast<int>(i.alpha())) +
               " x" + std::to_string(static_cast<int>(i.x())) + " y" + std::to_string(static_cast<int>(i.y()));
        if (depth < 5) i.for_each_child([&](const AptInstance& c) { walk(c, depth + 1); });
    };
    walk(root, 0);
    return out;
}
void HudTimerScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { if (shown_) player_->render(v, b); }
AptValue HudTimerScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents"}) if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    return {};
}
AptValue HudTimerScreen::get(const AptValue& object, std::string_view member) {
    if (object.text == "_global.ScreenManager") { // screenmanager.apt init, RECOVERED (see hud_central.cpp)
        if (member == "mColour_Red") return AptValue::of(0x97230B);
        if (member == "mColour_OffWhite") return AptValue::of(0xFFFEEC);
        if (member == "mColour_White") return AptValue::of(0xFFFFFF);
    }
    return AptHost::get(object, member);
}
AptValue HudTimerScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager" && method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
    if (object.text == "_global.HUDComponents" && method == "Timer_GetData") {
        const float t = time_.value_or(0.f);
        return AptValue::of(AptScript::make_array({AptValue::of(timer_hud_text(t)), AptValue::of(t < 10.f ? 0 : 1)}));
    }
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
