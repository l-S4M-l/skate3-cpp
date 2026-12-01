// SPDX-License-Identifier: GPL-3.0-only
// Original freeskate_options APT script API (traffic / pedestrian / AI skater rows).
#include "skate3/assets/freeskate_options.hpp"
#include <algorithm>
#include <stdexcept>
namespace skate3::assets {
namespace {
constexpr int kTraffic = 0, kPedestrian = 1, kAiSkaters = 2, kUpdateSelection = 999; // movie kState_* and SetState(999)
}
FreeSkateOptionsScreen::FreeSkateOptionsScreen(std::shared_ptr<const AptMovieContext> movie, FreeSkateOptionsModel& model)
    : movie_(std::move(movie)), model_(model) {
    if (!movie_) throw std::runtime_error("Original freeskate_options movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original freeskate_options controller missing");
    player_->flush_actions();
}
FreeSkateOptionsScreen::~FreeSkateOptionsScreen() = default;
int FreeSkateOptionsScreen::displayed_bars(float density) {
    const float scaled = density * 10.f;
    const float rounded = static_cast<float>(static_cast<double>(scaled) + 0.1);
    return rounded < 1.f ? 0 : static_cast<int>(rounded);
}
void FreeSkateOptionsScreen::open() {
    draft_ = model_;
    draft_.selection = model_.selection = kTraffic; // Native OnEnter 8260A470.
    open_ = true; closing_ = false; intro_complete_ = false; outro_done_ = false;
    player_->call_method(screen_, "OnLoaded", {});
    player_->root().goto_label("intro", true);
    player_->flush_actions();
}
void FreeSkateOptionsScreen::close() {
    if (!open_ || closing_) return;
    closing_ = true;
    player_->root().goto_label("outro", true);
    player_->flush_actions();
}
void FreeSkateOptionsScreen::set_state(int state) {
    const AptValue args[] = {AptValue::of(state)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
bool FreeSkateOptionsScreen::input(FeInput in) {
    if (!ready()) return false;
    switch (in) {
    case FeInput::back:
        if (draft_.traffic < 0.09f) draft_.traffic = 0.f;
        if (draft_.pedestrians < 0.09f) draft_.pedestrians = 0.f;
        model_ = draft_; // ReceiveInput back commits globals only here.
        close(); return true;
    case FeInput::up: case FeInput::down: {
        draft_.selection = model_.selection = (draft_.selection + (in == FeInput::down ? 1 : 2)) % 3;
        set_state(kUpdateSelection);
        return false;
    }
    case FeInput::left: case FeInput::right: {
        const auto change = [&](float value) {
            // Single-precision add/sub first, then native asymmetric bounds.
            value = in == FeInput::right ? value + 0.1f : value - 0.1f;
            return in == FeInput::right ? std::min(value, 1.f) : value < 0.09f ? 0.f : value;
        };
        if (draft_.selection == kTraffic) { draft_.traffic = change(draft_.traffic); set_state(kTraffic); }
        else if (draft_.selection == kPedestrian) { draft_.pedestrians = change(draft_.pedestrians); set_state(kPedestrian); }
        else { draft_.ai_skaters = !draft_.ai_skaters; set_state(kAiSkaters); } // Both native horizontal cases share 8260A5CC.
        return false;
    }
    default: return false;
    }
}
void FreeSkateOptionsScreen::update(double seconds) {
    if (!open_) return;
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) {
        clock_ -= step;
        player_->advance();
    }
    if (closing_ && outro_done_) { open_ = false; closing_ = false; }
}
void FreeSkateOptionsScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const {
    if (open_) player_->render(v, b);
}
AptValue FreeSkateOptionsScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "FreeSkateOption", "Audio", "LetterBox", "FELanguage"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_screen_edge_offset());
    return {};
}
AptValue FreeSkateOptionsScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager") {
        if (method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
        if (method == "IntroComplete") { intro_complete_ = true; return {}; }
        if (method == "OutroComplete") { outro_done_ = true; return {}; }
    }
    if (object.text == "_global.FreeSkateOption") {
        if (method == "GetTrafficSetting") return AptValue::of(displayed_bars(draft_.traffic));
        if (method == "GetPedestrianSetting") return AptValue::of(displayed_bars(draft_.pedestrians));
        if (method == "GetAISkatersSetting") return AptValue::of(draft_.ai_skaters);
        if (method == "GetSelection") return AptValue::of(draft_.selection);
    }
    if (object.text == "_global.Audio") return {}; // FE sound playback is not routed here
    if (object.text == "_global.LetterBox") return {};
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
