// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/hudphonelist APT script API (the LB quick menu with the session marker rows).
#include "skate3/assets/phone_list.hpp"
#include <algorithm>
#include <stdexcept>
namespace skate3::assets {
namespace {
constexpr int kClosed = 0, kOpen = 1, kRefresh = 50; // movie SetState: 0 UpdateMinimizedMenu, 1 maximized, 50 UpdateMainMenu
}
PhoneListScreen::PhoneListScreen(std::shared_ptr<const AptMovieContext> movie, PhoneListModel& model)
    : movie_(std::move(movie)), model_(model) {
    if (!movie_) throw std::runtime_error("Original hudphonelist movie missing");
    player_ = std::make_unique<AptPlayer>(movie_, this);
    if (screen_.is_undefined()) screen_ = player_->variable(player_->root(), "screen");
    if (screen_.is_undefined()) throw std::runtime_error("Original hudphonelist controller missing");
    player_->flush_actions();
    set_state(kClosed);
}
PhoneListScreen::~PhoneListScreen() = default;
void PhoneListScreen::set_state(int state) {
    const AptValue args[] = {AptValue::of(state)};
    player_->call_method(screen_, "SetState", args);
    player_->flush_actions();
}
void PhoneListScreen::open() {
    if (open_) return;
    open_ = true;
    set_state(kOpen);
}
void PhoneListScreen::close() {
    if (!open_) return;
    open_ = false;
    set_state(kClosed);
}
void PhoneListScreen::refresh() {
    if (open_) set_state(kRefresh);
}
void PhoneListScreen::update(double seconds) {
    const auto step = std::max(1u, player_->milliseconds_per_frame()) / 1000.;
    clock_ += std::max(0., seconds);
    for (int n = 0; clock_ >= step && n < 16; ++n) {
        clock_ -= step;
        player_->advance();
    }
}
void PhoneListScreen::render(std::vector<render::UiVertex>& v, std::vector<render::UiBatch>& b) const { player_->render(v, b); }
AptValue PhoneListScreen::global(std::string_view name) {
    for (const char* object : {"ScreenManager", "HUDComponents", "Game", "SkatePark", "FELanguage"})
        if (name == object) return AptValue::path("_global." + std::string(name));
    if (name == "Screen_EdgeOffset") return AptValue::of(apt_hud_edge_offset());
    return {};
}
AptValue PhoneListScreen::invoke(const AptValue& object, std::string_view method, std::span<const AptValue> args) {
    if (object.text == "_global.ScreenManager") {
        if (method == "OnLoaded") { if (args.size() > 1) screen_ = args[1]; return {}; }
        if (method == "Destroy") return {};
    }
    if (object.text == "_global.Game") {
        if (method == "CanUseSessionMarker") return AptValue::of(model_.can_use_marker);
        if (method == "CanPlaceSessionMarker") return AptValue::of(model_.can_place_marker);
    }
    if (object.text == "_global.HUDComponents") {
        if (method == "GetPhoneListCanShowObjectDropperOption") return AptValue::of(model_.object_dropper);
        if (method == "GetPhoneListCanShowPhotographerOption") return AptValue::of(model_.photographer);
        if (method == "GetPhoneListCanResetAllObjectsOption") return AptValue::of(model_.reset_all_objects);
        if (method == "GetPhoneListCanShowMusicOption") return AptValue::of(model_.music);
    }
    if (object.text == "_global.SkatePark" && method == "AreWeInSkatePark") return AptValue::of(model_.in_skate_park);
    if (object.text == "_global.FELanguage" && method == "GetLanguage") return AptValue::of(apt_language());
    missing_.insert(object.text + "." + std::string(method));
    return {};
}
}
