// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/hud_minimap.hpp"
#include <algorithm>
#include <cmath>

namespace skate3::assets {
namespace {
// dx, dz metres in the world, on a dial with `ahead` at its top: right, down.
std::array<float, 2> on_dial(const std::array<float, 2>& ahead, float dx, float dz) {
    const float length = std::hypot(ahead[0], ahead[1]);
    if (!(length > 0.f)) return {dx, dz};
    return {(ahead[0] * dz - ahead[1] * dx) / length, -(ahead[0] * dx + ahead[1] * dz) / length};
}
}

MiniMapSpot minimap_spot(const std::array<float, 2>& ahead, float dx, float dz, float range) {
    constexpr float kRim = 71.2811f; // 8268CB40, as the fading's 60 and 290
    const auto [x, y] = on_dial(ahead, dx, dz);
    const float distance = std::hypot(dx, dz);
    if (distance <= kRim) return {x, y, 1.f};
    return {x * kRim / distance, y * kRim / distance, distance > range ? 0.f : (std::max)(0.f, 1.f - (distance - 60.f) / 290.f)};
}

HudMiniMapScreen::HudMiniMapScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "MiniMap", {}) { waits_for_intro_ = false; }

void HudMiniMapScreen::show(bool on) {
    if (on == shown_ || !is_open()) return;
    shown_ = on;
    set_state(on ? 1 : 2);
}

void HudMiniMapScreen::follow(const std::array<float, 3>& at, const std::array<float, 3>& velocity, const std::array<float, 3>& look, bool wiping, float seconds) {
    at_ = {at[0], at[2]};
    const float keep = std::pow(.85f, seconds * 30.f); // (per picture there, of which the game draws 30 a second)
    const auto turned = [&](const std::array<float, 2>& d, float x, float z) { return std::array<float, 2>{d[0] * keep + x * (1.f - keep), d[1] * keep + z * (1.f - keep)}; };
    if (std::hypot(velocity[0], velocity[1], velocity[2]) > 1.f) {
        if (const float way = std::hypot(velocity[0], velocity[2]); way > .001f) {
            const auto next = turned(ahead_, velocity[0] / way, velocity[2] / way);
            if (const float length = std::hypot(next[0], next[1]); length > .001f) ahead_ = {next[0] / length, next[1] / length};
        }
    } else if (!wiping) ahead_ = turned(ahead_, look[0], look[2]);
    needle_ = turned(needle_, ahead_[0], ahead_[1]);
}

bool HudMiniMapScreen::custom_control(std::string_view type, const CustomControlDraw& d) const {
    if (type != "MiniMapComponent") return false;
    if (d.alpha <= 0.f) return true;
    // a picture around x, y with its top towards `up`
    const auto draw = [&](const std::string& picture, float x, float y, float half_width, float half_height, const std::array<float, 2>& up, const std::array<float, 3>& colour, float alpha) {
        const auto* texture = image_texture("map_icon:" + picture);
        if (!texture || alpha <= 0.f) return;
        d.batches.push_back({static_cast<std::uint32_t>(d.vertices.size()), 6, false});
        for (const auto& [u, v] : std::array<std::array<float, 2>, 6>{{{0.f, 0.f}, {1.f, 0.f}, {1.f, 1.f}, {0.f, 0.f}, {1.f, 1.f}, {0.f, 1.f}}}) {
            const float right = (2.f * u - 1.f) * half_width, down = (2.f * v - 1.f) * half_height;
            render::UiVertex corner;
            d.place(x - up[1] * right - up[0] * down, y + up[0] * right - up[1] * down, corner);
            corner.uv[0] = u;
            corner.uv[1] = v;
            std::copy(colour.begin(), colour.end(), corner.colour);
            corner.colour[3] = alpha;
            corner.texture = texture->slot;
            d.vertices.push_back(corner);
        }
    };
    draw("north_pointer", 0.f, 0.f, 16.f, 100.f, on_dial(needle_, 0.f, -1.f), {1.f, 1.f, 1.f}, 1.f);
    for (const auto& icon : icons) {
        const auto spot = minimap_spot(ahead_, icon.x - at_[0], icon.z - at_[1], icon.range);
        draw(icon.picture, spot.x, spot.y, 16.f, 16.f, {0.f, -1.f}, icon.colour, spot.alpha);
    }
    return true;
}
}
