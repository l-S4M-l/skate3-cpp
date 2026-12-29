// SPDX-License-Identifier: GPL-3.0-only
// Where a challenge's AI skater stands on his start slot (rider_stand.hpp), on made-up ground: flat, sloped, none.
#include "rider_stand.hpp"
#include <iostream>

namespace lw = skate3::viewer::living_world;
using Mat4 = lw::Mat4;
namespace {
int failures = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    ++failures;
    std::cout << "FAIL line " << line << ": " << what << '\n';
}
#define CHECK(c) check((c), #c, __LINE__)
bool near_to(float a, float b) { return std::fabs(a - b) < 1e-4f; }

constexpr float kDeck = 0.087f; // what the made-up lines record
// The plane y = level + rise * z, seen from above within `depth`.
struct Plane {
    float level = 0.f, rise = 0.f;
    std::array<float, 3> normal() const { const float l = std::sqrt(1.f + rise * rise); return {0.f, 1.f / l, -rise / l}; }
    float height(const std::array<float, 3>& p) const { const auto n = normal(); return (p[1] - level - rise * p[2]) * n[1]; } // along the normal
    lw::GroundLine line() const {
        return [*this](const std::array<float, 3>& from, float depth) -> std::optional<lw::GroundHit> {
            const float y = level + rise * from[2];
            if (from[1] < y || from[1] - y > depth) return std::nullopt;
            return lw::GroundHit{{from[0], y, from[2]}, normal()};
        };
    }
};
// A line up the plane from z = 4, its deck kDeck off the ground.
lw::AiPath recorded(const Plane& ground) {
    lw::AiPath path;
    const auto n = ground.normal();
    for (int i = 0; i < 40; ++i) {
        lw::AiPathNode node;
        const float z = 4.f + 0.2f * static_cast<float>(i);
        node.position = {n[0] * kDeck, ground.level + ground.rise * z + n[1] * kDeck, z + n[2] * kDeck};
        node.board = node.skater = {0.f, 0.f, 0.f, 1.f};
        path.nodes.push_back(node);
        path.time.push_back(0.1f * static_cast<float>(i));
    }
    return path;
}
Mat4 slot(float x, float y, float z, float heading = 0.f) {
    const float c = std::cos(heading), s = std::sin(heading);
    return {c, 0.f, -s, 0.f, 0.f, 1.f, 0.f, 0.f, s, 0.f, c, 0.f, x, y, z, 1.f};
}
bool square(const Mat4& m) { // an orthonormal, right-handed frame
    const auto dot = [&](int a, int b) { return m[a] * m[b] + m[a + 1] * m[b + 1] + m[a + 2] * m[b + 2]; };
    const float turn = m[8] * (m[1] * m[6] - m[2] * m[5]) + m[9] * (m[2] * m[4] - m[0] * m[6]) + m[10] * (m[0] * m[5] - m[1] * m[4]);
    return near_to(dot(0, 0), 1.f) && near_to(dot(4, 4), 1.f) && near_to(dot(8, 8), 1.f) && near_to(dot(0, 4), 0.f) && near_to(dot(0, 8), 0.f) && near_to(dot(4, 8), 0.f) && near_to(turn, 1.f);
}

void on_ground() {
    // flat, 20 degrees up, 20 degrees down; the slot on the ground, over it (0.2 m, 1.9 m) and under it (0.49 m, as street_univ_03's)
    for (const float rise : {0.f, 0.364f, -0.364f})
        for (const float over : {0.f, 0.2f, 1.9f, -0.49f})
            for (const float heading : {0.f, 1.2f, 3.1f}) {
                const Plane ground{64.f, rise};
                const auto line = recorded(ground);
                Mat4 at = slot(2.f, 64.f + over, 0.f, heading);
                lw::stand_on_ground(at, line, ground.line());
                CHECK(near_to(ground.height({at[12], at[13], at[14]}), kDeck));
                CHECK(square(at));
                const auto n = ground.normal();
                CHECK(near_to(at[4], n[0]) && near_to(at[5], n[1]) && near_to(at[6], n[2]));
                CHECK(at[8] * std::sin(heading) + at[10] * std::cos(heading) > 0.9f); // still facing his way
                // held there, then eased onto his line (living_world_system.hpp, the join): never into the ground nor off it
                for (int k = 0; k <= 20; ++k) {
                    const float w = static_cast<float>(k) / 20.f;
                    const auto to = lw::sample_path(line, w).position;
                    CHECK(near_to(ground.height({at[12] + (to[0] - at[12]) * w, at[13] + (to[1] - at[13]) * w, at[14] + (to[2] - at[14]) * w}), kDeck));
                }
                Mat4 again = at; // a second placement moves nothing
                lw::stand_on_ground(again, line, ground.line());
                CHECK(near_to(again[13], at[13]) || rise != 0.f);
                CHECK(near_to(ground.height({again[12], again[13], again[14]}), kDeck));
            }
    // flat ground leaves the place and the heading alone
    const Plane flat{64.f, 0.f};
    Mat4 at = slot(2.f, 64.f, 1.f, 0.7f);
    const Mat4 authored = at;
    lw::stand_on_ground(at, recorded(flat), flat.line());
    for (std::size_t k = 0; k < 16; ++k) CHECK(near_to(at[k], authored[k] + (k == 13 ? kDeck : 0.f)));
}

void over_an_edge() { // level up to z = 1, then 20 degrees down; the line starts on the slope
    const Plane level{64.f, 0.f}, slope{64.364f, -0.364f};
    const lw::GroundLine ground = [&](const std::array<float, 3>& from, float depth) { return (from[2] < 1.f ? level : slope).line()(from, depth); };
    const auto clearance = [&](const std::array<float, 3>& p) { return (p[2] < 1.f ? level : slope).height(p); };
    const auto line = recorded(slope);
    Mat4 at = slot(0.f, 64.16f, 0.f);
    const auto height = lw::stand_on_ground(at, line, ground);
    CHECK(height && near_to(*height, kDeck));
    bool cut = false;
    float last = at[13];
    for (int k = 0; k <= 60; ++k) {
        const float w = static_cast<float>(k) / 60.f;
        const auto to = lw::sample_path(line, 0.f).position;
        std::array<float, 3> p{at[12], at[13] + (to[1] - at[13]) * w, at[14] + (to[2] - at[14]) * w};
        cut = cut || clearance(p) < 0.f;
        p[1] = lw::height_over_edge(p, kDeck, ground);
        CHECK(clearance(p) > kDeck - 1e-3f);
        CHECK(p[1] < last + 0.01f && last - p[1] < 0.05f); // down the slope without a jump
        last = p[1];
    }
    CHECK(cut); // the straight way does go through it
    CHECK(lw::ground_leads_to_line({at[12], at[13], at[14]}, line, 1.f, kDeck, ground));
    const lw::GroundLine ledge = [&](const std::array<float, 3>& from, float depth) { // a 0.4 m ledge across level ground
        return Plane{from[2] > 1.f && from[2] < 2.f ? 64.4f : 64.f, 0.f}.line()(from, depth);
    };
    CHECK(!lw::ground_leads_to_line({0.f, 64.f + kDeck, 0.f}, recorded(level), 0.6f, kDeck, ledge));
    CHECK(lw::height_over_edge({0.f, 65.f, 0.f}, kDeck, ground) == 65.f);  // over the ground: left alone
    CHECK(lw::height_over_edge({0.f, 63.f, 0.f}, kDeck, ground) == 63.f);  // under a floor a metre up: not lifted onto it
}

void rest_height() {
    const Plane flat{10.f, 0.f};
    auto line = recorded(flat);
    CHECK(near_to(lw::deck_rest_height(line, flat.line()).value_or(0.f), kDeck));
    for (std::size_t i = 0; i < 12; ++i) line.nodes[i].position[1] += 0.3f; // a drop at its start (race_indu_01), a rail
    CHECK(near_to(lw::deck_rest_height(line, flat.line()).value_or(0.f), kDeck));
    for (auto& node : line.nodes) node.flags = 4; // in the air throughout: no height
    CHECK(!lw::deck_rest_height(line, flat.line()));
}

void without_ground() { // the leader's rule: the line's start height when it is within half a metre
    const auto line = recorded(Plane{64.f, 0.f});
    const lw::GroundLine none = [](const std::array<float, 3>&, float) { return std::nullopt; };
    for (const auto& ground : {none, lw::GroundLine{}}) {
        Mat4 close = slot(0.f, 64.2f, 0.f), far_off = slot(0.f, 65.f, 0.f);
        lw::stand_on_ground(close, line, ground);
        lw::stand_on_ground(far_off, line, ground);
        CHECK(near_to(close[13], 64.f + kDeck));
        CHECK(far_off[13] == 65.f);
    }
}
} // namespace

int main() {
    on_ground();
    over_an_edge();
    rest_height();
    without_ground();
    if (failures) { std::cout << failures << " check(s) failed\n"; return 1; }
    std::cout << "PASS\n";
    return 0;
}
