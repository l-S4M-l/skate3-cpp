// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== career story ==== how high a challenge's AI skater stands on his start slot. An actor's root is his deck (SKATEBOARD_ROOT), whose
// recorded height over the ground is in the challenge's AI lines. The slots of the locators are placed by hand: on the ground itself
// (race_univ_01, which put the wheels under it) up to 1.9 m over it (race_dwtn_02). Retail's AI is a physical skater and stands on the
// ground through the countdown.
#include "living_world.hpp"
#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <vector>

namespace skate3::viewer::living_world {
struct GroundHit { std::array<float, 3> position{}, normal{0.f, 1.f, 0.f}; };
// The first surface below `from`, searching `depth` metres down.
using GroundLine = std::function<std::optional<GroundHit>(const std::array<float, 3>& from, float depth)>;

// The follow leader's rule: a slot within half a metre of the height his line starts at takes that height.
inline void stand_at_line_height(Mat4& at, const AiPath& line) {
    const float deck_height = sample_path(line, 0.f).position[1];
    if (std::fabs(deck_height - at[13]) < 0.5f) at[13] = deck_height;
}

// The recorded deck's height over the ground of its own line, measured along the ground's normal: the median of the line's ground
// nodes (a node at a kerb or on a rail does not count for more than one). Nothing without a node over ground.
inline std::optional<float> deck_rest_height(const AiPath& line, const GroundLine& ground) {
    std::vector<float> heights;
    const std::size_t step = line.nodes.size() / 32 + 1;
    for (std::size_t i = 0; i < line.nodes.size(); i += step) {
        const auto& n = line.nodes[i];
        if (n.flags & (4 | 8)) continue; // in the air, off the board
        if (const auto hit = ground({n.position[0], n.position[1] + 0.5f, n.position[2]}, 1.5f))
            heights.push_back((n.position[1] - hit->position[1]) * hit->normal[1]);
    }
    if (heights.empty()) return std::nullopt;
    const auto middle = heights.begin() + static_cast<std::ptrdiff_t>(heights.size() / 2);
    std::nth_element(heights.begin(), middle, heights.end());
    return *middle;
}

// A challenge rider's slot: on the ground under it, square to it, at the height his line records. The ground line is the one TU3 puts a
// scene on the ground with (0x828600C0: from 1 m above, 500 m down). Without ground, or a line that shows the height: the leader's rule.
// Returns the height he took over the ground.
inline std::optional<float> stand_on_ground(Mat4& at, const AiPath& line, const GroundLine& ground) {
    const auto hit = ground ? ground({at[12], at[13] + 1.f, at[14]}, 500.f) : std::nullopt;
    const auto height = hit ? deck_rest_height(line, ground) : std::nullopt;
    if (!height) {
        stand_at_line_height(at, line);
        return std::nullopt;
    }
    const auto& up = hit->normal;
    std::array<float, 3> z{at[8], at[9], at[10]}; // his heading, laid along the ground
    const float along = z[0] * up[0] + z[1] * up[1] + z[2] * up[2];
    for (std::size_t k = 0; k < 3; ++k) z[k] -= up[k] * along;
    const float length = std::sqrt(z[0] * z[0] + z[1] * z[1] + z[2] * z[2]);
    if (length > 1e-3f) {
        for (auto& v : z) v /= length;
        const std::array<float, 3> x{up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]};
        for (std::size_t k = 0; k < 3; ++k) { at[k] = x[k]; at[4 + k] = up[k]; at[8 + k] = z[k]; }
    }
    for (std::size_t k = 0; k < 3; ++k) at[12 + k] = hit->position[k] + up[k] * *height;
    return height;
}

// On his way from the slot to the line he is eased along a straight line, which cuts through the edge of a slope that begins between the
// two (race_indu_01, race_indu_03): the deck's height there, `height` over ground that comes up to half a metre over the way.
inline float height_over_edge(const std::array<float, 3>& at, float height, const GroundLine& ground) {
    const auto hit = ground({at[0], at[1] + 0.5f, at[2]}, 0.5f + height);
    return hit && hit->normal[1] > 0.f ? (std::max)(at[1], hit->position[1] + height / hit->normal[1]) : at[1];
}

// Whether the ground leads from the slot to the line, `seconds` later, without a step (3 cm in a tick): only then is it followed. A way
// through a ledge or a floor above (contest and photo slots, up to 130 m from their lines) stays the straight one, without a jump.
inline bool ground_leads_to_line(const std::array<float, 3>& from, const AiPath& line, float seconds, float height, const GroundLine& ground) {
    float last = 0.f;
    const int ticks = static_cast<int>(seconds * 60.f);
    for (int i = 0; i < ticks; ++i) {
        const auto to = sample_path(line, static_cast<float>(i) / 60.f);
        if (to.flags & (4 | 8)) return last < 0.03f;
        const float w = static_cast<float>(i) / 60.f / seconds;
        std::array<float, 3> p{};
        for (std::size_t k = 0; k < 3; ++k) p[k] = from[k] + (to.position[k] - from[k]) * w;
        const float lift = height_over_edge(p, height, ground) - p[1];
        if (std::fabs(lift - last) > 0.03f) return false;
        last = lift;
    }
    return last < 0.03f;
}
} // namespace skate3::viewer::living_world
