// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/retail_screen.hpp"
#include <array>
#include <memory>
#include <string>
#include <vector>

namespace skate3::assets {
// Something on the round minimap: a picture of images/icons/minimap.rx2 at a place of the world, seen from `range` metres on.
struct MiniMapIcon {
    std::string picture;
    float x{}, z{}, range = 1000.f;
    std::array<float, 3> colour{1.f, 1.f, 1.f};
};
struct MiniMapSpot { float x{}, y{}, alpha{}; };
// Where something dx, dz metres from the middle is on the dial, whose top is `ahead` (x, z); past the rim it stays there and fades.
MiniMapSpot minimap_spot(const std::array<float, 2>& ahead, float dx, float dz, float range);

// The original hud2/hudminimap movie, the dial at the top right, with what the game itself draws into it: a needle to the north and
// the icons around the skater (research/CAREER_STORY.md section 62).
class HudMiniMapScreen final : public RetailScreen {
public:
    explicit HudMiniMapScreen(std::shared_ptr<const AptMovieContext>);
    void show(bool on);
    bool showing() const { return shown_; }
    // The skater in the middle. The dial turns with its way, while it stands with its look.
    void follow(const std::array<float, 3>& at, const std::array<float, 3>& velocity, const std::array<float, 3>& look, bool wiping, float seconds);
    std::vector<MiniMapIcon> icons; // in the order they are drawn
    bool custom_control(std::string_view type, const CustomControlDraw&) const override;
private:
    std::array<float, 2> at_{}, ahead_{}, needle_{}; // x, z
    bool shown_ = false;
};
}
