// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/hudabd host (see hud_abd.hpp). The movie draws and animates everything; this answers its natives and sends the
// ABD component's screen states.
#include "skate3/assets/hud_abd.hpp"
#include <utility>

namespace skate3::assets {
HudAbdScreen::HudAbdScreen(std::shared_ptr<const AptMovieContext> movie)
    : RetailScreen(std::move(movie), "ABDHUD", {"HUDComponents", "FELanguage", "Audio", "ScreenManager"}) {
    waits_for_intro_ = false; // a HUD component: no IntroComplete handshake
}
void HudAbdScreen::send(int state) { if (shown_ && is_open()) set_state(state); }
void HudAbdScreen::show(bool on) {
    if (on == shown_) return;
    shown_ = on;
    if (!is_open()) return;
    set_state(on ? 1 : 2); // OnShow: Show(true) + UpdateAll (list, set, copy); OnHide: Show(false)
    if (on) set_state(list_visible_ ? 7 : 8); // the list holder's visibility as the data has it (INFERRED: UpdateAll leaves it)
}
void HudAbdScreen::set_list(std::vector<Trick> rows) { if (rows != list_) { list_ = std::move(rows); send(4); } }
void HudAbdScreen::set_set_trick(Trick t) { set_ = std::move(t); send(5); }
void HudAbdScreen::set_copy_trick(Trick t) { copy_ = std::move(t); send(6); }
void HudAbdScreen::set_list_visible(bool on) { list_visible_ = on; send(on ? 7 : 8); }
void HudAbdScreen::set_gestures_visible(bool on) {
    if (on == gestures_) return;
    gestures_ = on;
    if (!is_open()) return;
    set_state(on ? 100 : 101);
    if (on) if (auto* list = player()->root().find("mcABD")) list->goto_label("low", true); // (the original makes a new movie for every HUD group)
}
std::optional<AptValue> HudAbdScreen::native(std::string_view object, std::string_view method, std::span<const AptValue>) {
    if (object != "HUDComponents") return std::nullopt;
    const auto trick = [](const Trick& t) { return array({AptValue::of(t.hal), AptValue::of(t.gesture), AptValue::of(t.spin)}); };
    if (method == "ABD_GetNumTricksInList") return AptValue::of(static_cast<int>(list_.size()));
    if (method == "ABD_GetTrickHalNames") { // the names, then the spins (2 x count items)
        std::vector<AptValue> out;
        for (const auto& t : list_) out.push_back(AptValue::of(t.hal));
        for (const auto& t : list_) out.push_back(AptValue::of(t.spin));
        return array(std::move(out));
    }
    if (method == "ABD_GetTrickSetData") return trick(set_);
    if (method == "ABD_GetTricCopyData") return trick(copy_); // (sic) the movie's spelling
    if (method == "ABD_GetMoveToUpperPosition") return AptValue::of(!gestures_);
    return std::nullopt;
}
}
