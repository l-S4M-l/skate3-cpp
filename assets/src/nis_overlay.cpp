// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/nis_overlay.hpp"

namespace skate3::assets {
std::optional<NisOverlay> nis_overlay(int id) {
    static constexpr std::string_view kPros = "nis/pros_titling";
    if (id >= 25 && id <= 29) return NisOverlay{kNisOverlayMovies[static_cast<std::size_t>(5 + id - 25)]};
    if (id >= 30 && id <= 46) return NisOverlay{kPros, id - 29};
    switch (id) {
    case 13: return NisOverlay{"nis/filmoverlay"};
    case 18: return NisOverlay{"nis/gvrreg"};
    case 19: return NisOverlay{"nis/gvrgoofy"};
    case 20: return NisOverlay{"nis/teamred"};
    case 21: return NisOverlay{"nis/teamblue"};
    case 48: return NisOverlay{kPros, 18}; // Deerman
    }
    return std::nullopt;
}

NisOverlayScreen::NisOverlayScreen(std::shared_ptr<const AptMovieContext> movie, std::string name)
    : RetailScreen(std::move(movie), std::move(name), {"Mission"}) {
    waits_for_intro_ = false;
    rebuild_each_open_ = true; // the constructors read the team names and the logo
}
void NisOverlayScreen::close() {
    if (!is_open()) return;
    set_state(-1);
    RetailScreen::close();
}
std::optional<AptValue> NisOverlayScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    const auto team = args.empty() ? 0 : static_cast<int>(args[0].number);
    const auto name = team == 0 || team == 1 ? teams[static_cast<std::size_t>(team)] : std::string();
    // 825BD218: {name, motto}, each behind the "not a text id" mark; nothing in the story sets a motto, which picks the card without one
    if (object == "Mission" && method == "GetTeamInfo") return array({AptValue::of("#" + name), AptValue::of(std::string("#"))});
    if (object == "Audio" && method == "HasSubtitles") return AptValue::of(subtitles); // 825A2D78
    if (object == "Game" && method == "ImageRenderer_LoadTeamLogo") {                  // 825A5B20 (team, image slot)
        const auto image = team_logo ? team_logo(team, name) : std::string();
        if (image.empty()) return AptValue{};
        return invoke(AptValue::of("Game"), "ImageRenderer_Load", std::array{AptValue::of(image), args.size() > 1 ? args[1] : AptValue{}});
    }
    return std::nullopt;
}
} // namespace skate3::assets
