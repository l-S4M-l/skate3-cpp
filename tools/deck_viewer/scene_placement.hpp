// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== cutscenes ==== where a scene stands in the world: its frame from a location, a direction and the ground under it.
// RECOVERED from TU3 (NISManager's update 0x8281EF88, the ground request 0x8285FF20 / 0x828600C0, its answer 0x828230A8, ComputeTransform
// 0x825316E8). A scene whose directory row has bit 0 of byte +5 set (the race starts and ends, the win celebrations, the domination
// intros: types 3 and 27) is authored with its floor at y = 0 and is put on the ground: a line from 1 m above its location to 500 m
// below that, against the static world and the movable objects, gives the location and the up axis, and the direction is laid flat on
// that ground. Every other scene stands at its location as authored, up = (0,1,0).
#include "skate3/render/camera.hpp"
#include <array>
#include <cmath>
#include <cstdint>

namespace skate3::viewer::scenes {
using Point = std::array<float, 3>;

inline constexpr std::uint8_t kOnGround = 1; // SceneBinProperties_t +5, bit 0

struct Line { Point start{}, end{}; };
inline Line ground_line(const Point& location) { return {{location[0], location[1] + 1.f, location[2]}, {location[0], location[1] + 1.f - 500.f, location[2]}}; }

// The answer's direction 0x828230CC..0x828231A0: flattened, (0,0,-1) when nothing is left of it, then its part along the ground.
inline Point direction_on_ground(Point d, const Point& up) {
    d[1] = 0.f;
    if (d[0] == 0.f && d[2] == 0.f) d[2] = -1.f;
    const float along = d[0] * up[0] + d[1] * up[1] + d[2] * up[2];
    return {d[0] - up[0] * along, d[1] - up[1] * along, d[2] - up[2] * along};
}

// ComputeTransform 0x825316E8: Z = -normalize(direction), X = normalize(up x Z), Y = Z x X, translation = location. The directory's
// default direction (0,0,-1) with up = (0,1,0) gives the identity. HOST: a direction that is mostly along `up` (street_dwtn_03 authors
// y = -148, a typo) is flattened first.
inline render::Mat4 frame(const Point& location, Point d, const Point& up = {0.f, 1.f, 0.f}) {
    if (d[0] == 0.f && d[1] == 0.f && d[2] == 0.f) d = {0.f, 0.f, -1.f};
    float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (std::abs(d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) > 0.7f * len) {
        d = direction_on_ground(d, up);
        len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len < 1e-6f) { d = {0.f, 0.f, -1.f}; len = 1.f; }
    }
    const Point z{-d[0] / len, -d[1] / len, -d[2] / len};
    Point x{up[1] * z[2] - up[2] * z[1], up[2] * z[0] - up[0] * z[2], up[0] * z[1] - up[1] * z[0]}; // up x Z
    float xl = std::sqrt(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    if (xl < 1e-6f) { x = {1.f, 0.f, 0.f}; xl = 1.f; }
    for (auto& v : x) v /= xl;
    const Point y{z[1] * x[2] - z[2] * x[1], z[2] * x[0] - z[0] * x[2], z[0] * x[1] - z[1] * x[0]}; // Z x X
    render::Mat4 m{};
    for (std::size_t k = 0; k < 3; ++k) { m[k] = x[k]; m[4 + k] = y[k]; m[8 + k] = z[k]; m[12 + k] = location[k]; }
    m[15] = 1.f;
    return m;
}

// The frame of a scene with these directory flags. `ground(line)` answers the ground line: {position, normal} of the first hit or
// nothing. HOST: without a hit the scene stays as authored (TU3's answer is the world's origin).
template <class Ground>
render::Mat4 place(std::uint8_t flags, const Point& location, const Point& direction, Ground&& ground) {
    if (flags & kOnGround)
        if (const auto hit = ground(ground_line(location)))
            return frame(hit->position, direction_on_ground(direction, hit->normal), hit->normal);
    return frame(location, direction);
}
} // namespace skate3::viewer::scenes
