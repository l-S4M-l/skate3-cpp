// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== a challenge's AI skater (a race or contest opponent) on the challenge's recorded lines: which line it takes,
// how it gets onto it and how fast it rides (research/CAREER_STORY.md section 55). Nothing here touches the viewer: the living world
// (living_world_system.hpp) draws it, skate3_challenge_bridge_check --ride rides it through a whole challenge.
//
// RECOVERED (TU3 Sk8::AI::PathController): the choice of a line (FindNewPath 8246C7F8, PickBestPath 8246C1C8, its cost 8246C230) and
// of a branch (CheckForBranch 8246BEE0); a line's lane (82454648); and that a skater whose next line begins out of its reach (82468DD8)
// gets off its board and runs there over the walkable mesh (8246FE38 -> NavMeshController 82467508, 82467B00; not in an online game).
// There the skater is physical: it steers and pushes itself along the line and round the others (ObstacleAvoider 82464E30).
// HOST: here its place is computed. It goes over on a curve of its own, takes up the recording's speed at a skater's acceleration, and
// what is left of a gap to the line fades as it rides on. It keeps the side of the lane it started on, passes who is in its way on the free
// side of the lane, and slows down where there is none.
// When it bails (contest_ai.hpp says when) it steps off and runs its speed out; the original's tumbles. Where the person who recorded a line
// fell, it does not: stand_up.
#pragma once
#include "living_world.hpp"
#include "living_world_nav.hpp"
#include "npc_feet.hpp"
#include "presentation_helpers.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace skate3::viewer::challenge_rider {

using living_world::AiPath;
using living_world::AiPathNode;
using living_world::AiPaths;
using npc_feet::V3;
using npc_feet::add;
using npc_feet::dot;
using npc_feet::length;
using npc_feet::mul;
using npc_feet::sub;
using npc_feet::unit;

enum : std::uint8_t { kAir = 4, kOffBoard = 8, kPutBack = 32 }; // AiPathNode::flags; the last is stand_up's own

// The height of the first surface under (x, y, z), at most `depth` metres down.
using HeightUnder = std::function<std::optional<float>(float x, float y, float z, float depth)>;

// A node of a recorded line.
struct Place { std::size_t line = 0, node = 0; };

// The jump a line is in at `node`: the nodes it takes off and lands at, and the second its highest point comes at. nullopt: it is on the ground there.
struct Jump { std::size_t from = 0, to = 0; float top = 0.f; };
inline std::optional<Jump> jump_at(const AiPath& line, std::size_t node) {
    const auto& n = line.nodes;
    if (!(n[node].flags & kAir)) return std::nullopt;
    Jump out{node, node};
    while (out.from > 0 && (n[out.from].flags & kAir)) --out.from;
    while (out.to + 1 < n.size() && (n[out.to].flags & kAir)) ++out.to;
    out.top = line.time[out.from];
    float highest = n[out.from].position[1];
    for (float t = out.top; t < line.time[out.to]; t += 1.f / 60.f)
        if (const float y = living_world::sample_path(line, t).position[1]; y > highest) { highest = y; out.top = t; }
    return out;
}

// What a challenge's riders share: the recorded lines, which of them they may take (AI.FilterPaths: one filter for all, 82458138),
// chance (0..1), and the corners of the way over the walkable mesh, its end last (empty: there is none).
struct Lines {
    const AiPaths* recorded = nullptr;
    std::vector<bool> allowed;
    std::function<float()> random = [] { return 0.f; };
    std::function<std::vector<V3>(const V3& from, const V3& to)> corners;
};
struct Other { int id = 0; V3 at{}, velocity{}; std::optional<Place> on; }; // another rider, or the player (0)

// Lines::corners on a district's mesh (a metre off its border: they get rounded).
inline std::vector<V3> corners_on(const living_world::NavMesh& mesh, const V3& from, const V3& to) {
    const auto a = mesh.locate(from[0], from[1], from[2], 4.f), b = mesh.locate(to[0], to[1], to[2], 4.f);
    return a && b ? mesh.path(*a, *b, 1.f) : std::vector<V3>{};
}

// The cost of riding on at `place` for a skater at `at` that faces `forward`; nullopt: it cannot take the line there.
inline std::optional<int> cost(const Lines& lines, Place place, const V3& at, const V3& forward, const std::vector<Other>& others) {
    const auto& nodes = lines.recorded->paths[place.line].nodes;
    if (place.node + 1 >= nodes.size()) return std::nullopt;
    if (place.node > 0) // (8246C4F8) no joining in the air or in a trick
        for (std::size_t k = place.node - 1; k <= place.node + 1; ++k)
            if ((nodes[k].flags & kAir) || nodes[k].event) return std::nullopt;
    const V3 way = sub(nodes[place.node + 1].position, at);
    if (length(way) < 0.01f) return std::nullopt; // (it is passing it)
    const float angle = std::acos(std::clamp(dot(way, forward) / length(way), -1.f, 1.f));
    if (angle >= 0.87266463f) return std::nullopt; // (8246C3C0) 50 degrees
    int users = 0; // (82456A38)
    for (const auto& other : others)
        if (other.on && other.on->line == place.line && (std::max)(other.on->node, place.node) - (std::min)(other.on->node, place.node) <= 5) ++users;
    return static_cast<int>(angle * 572.9578f) + static_cast<int>(lines.random() * 400.f) + 1024 * users;
}
// The cheapest, the first of equals; the first of all when none can be taken.
inline std::size_t pick(const Lines& lines, const std::vector<Place>& places, const V3& at, const V3& forward, const std::vector<Other>& others) {
    std::size_t best = 0;
    std::optional<int> least;
    for (std::size_t k = 0; k < places.size(); ++k)
        if (const auto c = cost(lines, places[k], at, forward, others); c && (!least || *c < *least)) { least = c; best = k; }
    return best;
}
// The next line for a skater at `at`: of those that begin within 4 m (ai_skater 4F87E7A70DA11691) of `end`, where its line ended, the
// cheapest, else the one that begins nearest, however far.
inline std::optional<Place> find_line(const Lines& lines, const V3& end, const V3& at, const V3& forward, const std::vector<Other>& others) {
    std::vector<Place> beside;
    std::optional<Place> nearest;
    float least = 0.f;
    for (std::size_t k = 0; k < lines.recorded->paths.size(); ++k) {
        const auto& path = lines.recorded->paths[k];
        const auto& nodes = path.nodes;
        if (!lines.allowed[k] || nodes.size() < 2) continue;
        if (path.seconds() < 1.f && length(sub(nodes.back().position, end)) < 0.1f) continue; // (it has just ridden the whole of it)
        const float d = length(sub(nodes.front().position, end));
        if (d < 4.f && beside.size() < 16) beside.push_back({k, 0});
        if (!nearest || d < least) { nearest = Place{k, 0}; least = d; }
    }
    return beside.size() < 2 ? nearest : beside[pick(lines, beside, at, forward, others)];
}
// At a node with a branch: the line a skater at `at` goes over to, nullopt when it stays.
inline std::optional<Place> find_branch(const Lines& lines, Place on, const V3& at, const V3& forward, const std::vector<Other>& others) {
    std::vector<Place> places{on};
    for (const auto& branch : lines.recorded->paths[on.line].branches)
        if (branch.node == on.node && lines.allowed[branch.path]) places.push_back({branch.path, branch.to});
    const auto best = places.size() > 1 ? pick(lines, places, at, forward, others) : 0;
    if (best == 0) return std::nullopt;
    auto out = places[best]; // it joins at the nearest of the node named and the three before it
    const auto& nodes = lines.recorded->paths[out.line].nodes;
    const auto named = out.node;
    for (std::size_t k = named > 3 ? named - 3 : 0; k < named; ++k)
        if (length(sub(nodes[k].position, at)) < length(sub(nodes[out.node].position, at))) out.node = k;
    return out;
}

// The way a skater at a node rides on (the effective deck's forward axis while it stands: 82453A58).
inline V3 heading(const AiPathNode& node) {
    if (length(node.velocity) * 60.f > 0.3f) return unit(node.velocity);
    const auto m = living_world::pose_matrix(node.board, {0.f, 0.f, 0.f});
    return mul({m[8], m[9], m[10]}, node.flags & 1 ? -1.f : 1.f);
}

// Across a line at a node, and how far to either side of it (that way, the other way) a skater may be there: its lane (82454648: along
// velocity x up, the two bytes in 1/50 m), at most 2.5 m, narrowed by what comes so that it can still steer into it, `slope` metres a metre.
// None in the air, on foot, on a rail, or where the skater turns back.
inline V3 across(const AiPathNode& node) {
    const auto m = living_world::pose_matrix(node.skater, {0.f, 0.f, 0.f});
    return unit(npc_feet::cross(heading(node), {m[4], m[5], m[6]}));
}
inline std::array<float, 2> lane(const AiPath& line, std::size_t node, bool grind = false, float slope = 0.05f) {
    std::array<float, 2> out{2.5f, 2.5f};
    float metres = 0.f;
    for (std::size_t k = node; k < line.nodes.size() && metres < 50.f; ++k) {
        const auto& n = line.nodes[k];
        if (k > node) metres += length(sub(n.position, line.nodes[k - 1].position));
        if (n.event == 1 || n.event == 2) grind = n.event == 1 && n.trick_class == 5;
        const bool open = !(n.flags & (kAir | kOffBoard)) && !grind && (k == 0 || dot(heading(n), heading(line.nodes[k - 1])) > 0.f);
        out[0] = (std::min)(out[0], (open ? 0.02f * static_cast<float>(n.width & 255) : 0.f) + slope * metres);
        out[1] = (std::min)(out[1], (open ? 0.02f * static_cast<float>(n.width >> 8) : 0.f) + slope * metres);
    }
    return out;
}

// Where a skater that has fallen may get back onto its line (Path::FindSafeNodeIndex 82455728), RECOVERED: from node `from` on the first of
// three gentle ground nodes in a row, 45 frames after a take-off and 15 after the air, outside an air, a flip and a grind.
// HOST: the take-off is a flight's first node (the original's is the one with a recorded trajectory).
inline std::size_t safe_node(const AiPath& line, std::size_t from) {
    const std::size_t last = line.nodes.size() - 1;
    from = (std::min)(from, last);
    int take_off = 7200, landing = 7200, run = 0; // frames since
    int doing = 0;
    bool air = false;
    for (std::size_t k = 0; k <= last; ++k) {
        const auto& n = line.nodes[k];
        const bool was = std::exchange(air, (n.flags & kAir) != 0);
        const int type = n.trick_class;
        const bool ground_trick = n.event == 1 && (type == 5 || type == 8 || type == 9 || n.trick == 60 || (n.trick >= 67 && n.trick <= 69)); // (82455348)
        take_off = air && !was ? 0 : ground_trick ? 7200 : take_off + n.frames;
        landing = air ? 0 : landing + n.frames;
        if (n.event == 1) doing = type;
        else if (n.event == 2) doing = 0;
        if (k < from) continue;
        const float flat = n.velocity[0] * n.velocity[0] + n.velocity[2] * n.velocity[2]; // (82063A48, 8231A844: steeper than 45 degrees)
        const bool steep = flat > 0.001f && n.velocity[1] * n.velocity[1] / flat >= 1.f;
        run = take_off > 45 && landing > 15 && !steep && (doing == 0 || doing == 4 || doing == 8) ? run + 1 : 0; // (none, a grab, a manual)
        if (run == 3) return k - 2;
    }
    return last;
}

// Upright, facing along the ground.
inline std::array<float, 4> facing(const V3& z, const V3& up = {0.f, 1.f, 0.f}) {
    const V3 x = unit(npc_feet::cross(up, z)), y = npc_feet::cross(z, x);
    return helpers::rotation_of({x[0], x[1], x[2], 0.f, y[0], y[1], y[2], 0.f, z[0], z[1], z[2], 0.f, 0.f, 0.f, 0.f, 1.f});
}

// Some of the people who recorded the lines fell: from there on a line has them lying beside a board that rolls over, until it ends or they were
// put back somewhere, metres away within a frame. The original's skater does not copy that. It is a physical one that is only pulled along the board's
// way (8246DE38), so it stays upright, and more than a metre off the line it steers over to where that goes on (8246DB50, 8246BAA8). HOST: a Rider
// is where the recording is, so the recording is mended: there the skater stands and the board is on its wheels, both facing as before, and
// kPutBack marks the node where they were put back. The nodes' trick classes have to be known (a handplant is upside down, too).
inline void stand_up(AiPath& line) {
    auto& n = line.nodes;
    const auto axis = [](const std::array<float, 4>& q, unsigned k) { const auto m = living_world::pose_matrix(q, {0.f, 0.f, 0.f}); return V3{m[4 * k], m[4 * k + 1], m[4 * k + 2]}; };
    const auto flat = [](const V3& v) { return V3{v[0], 0.f, v[2]}; };
    const auto speed = [&](std::size_t k) { return 60.f * length(n[k].velocity); };
    for (std::size_t k = 1; k + 1 < n.size(); ++k) { // farther away than it rides in that time; the velocity of the node before or of this one has the jump in it
        const float fast = (std::max)(speed(k - 1), speed(k)), around = (std::max)(k > 1 ? speed(k - 2) : 0.f, speed(k + 1));
        if (fast < 25.f || fast < 3.f * around || length(flat(sub(n[k].position, n[k - 1].position))) < 0.6f + around * static_cast<float>(n[k].frames) / 60.f) continue;
        n[k].flags |= kPutBack;
        n[k].velocity = n[k + 1].velocity;
        if (k > 1) n[k - 1].velocity = n[k - 2].velocity;
    }
    const auto on_board = [&](std::size_t k) { return !(n[k].flags & (kAir | kOffBoard)); };
    const auto level = [&](std::size_t k) { return dot(axis(n[k].skater, 1), axis(n[k].board, 1)); }; // 1: it stands straight on its board
    bool plant = false;
    float planted = 0.f;
    for (std::size_t k = 0; k < n.size(); ++k) {
        if (n[k].event == 1) plant = n[k].trick_class == 6;
        else if (n[k].event == 2) plant = false;
        if (plant) planted = line.time[k] + 0.6f;
        if (line.time[k] < planted || !on_board(k) || level(k) >= 0.5f || axis(n[k].skater, 1)[1] >= 0.5f) continue;
        std::size_t from = k, to = k, rode = k; // the whole of the fall, and the last node before it that it rode at
        while (from > 0 && !(n[from].flags & kPutBack) && on_board(from - 1) && level(from - 1) < 0.9f) --from;
        while (to + 1 < n.size() && !(n[to + 1].flags & kPutBack) && on_board(to + 1) && level(to + 1) < 0.9f) ++to;
        while (rode > 0 && (!on_board(rode) || level(rode) < 0.9f)) --rode;
        V3 way = flat(heading(n[rode]));
        way = length(way) > 0.05f ? unit(way) : V3{0.f, 0.f, 1.f};
        const float skater = dot(axis(n[rode].skater, 2), way) < 0.f ? -1.f : 1.f, board = dot(axis(n[rode].board, 2), way) < 0.f ? -1.f : 1.f;
        for (std::size_t i = from; i <= to; ++i) {
            if (const V3 v = flat(n[i].velocity); length(v) * 60.f > 1.f) way = unit(mul(v, dot(v, way) < 0.f ? -1.f : 1.f)); // (rolling back it does not turn round)
            const float t = i == 0 || (n[i].flags & kPutBack) ? 1.f : (std::min)(1.f, static_cast<float>(n[i].frames) / 8.f); // it leans no more within 8 frames
            const auto& last = n[i ? i - 1 : 0].skater;
            n[i].skater = facing(unit(add(mul(axis(last, 2), 1.f - t), mul(way, t * skater))), unit(add(mul(axis(last, 1), 1.f - t), V3{0.f, t, 0.f})));
            n[i].board = facing(mul(way, board));
        }
        k = to;
    }
}

// The way over to a line that begins (`onto`: its nodes) ahead or out of reach, as a line of its own: from `from` on, through `corners`, to `start`
// beside the first node, into its direction; no nodes when the ground does not lead there. On the board as fast as the bends allow (5 m/s2 sideways), 4 m/s2 of pushing and braking, at most
// 6 m/s or the line's own speed. On foot 6 m/s (physics_biped at full stick), 12 and 8 m/s2 as in the runs the lines have in them.
inline AiPath way_over(const V3& from, const V3& forward, float speed, std::vector<V3> corners, std::span<const AiPathNode> onto, const V3& start, bool on_foot, const HeightUnder* ground) {
    const auto moving = std::find_if(onto.begin(), onto.end(), [](const AiPathNode& n) { return length(n.velocity) * 60.f > 0.5f; });
    const V3 into = heading(moving == onto.end() ? onto.front() : *moving);
    const float line_speed = (std::max)(1.5f, 60.f * length(onto.front().velocity)), way = length(sub(start, from));
    const float top = on_foot ? 6.f : (std::max)(6.f, line_speed), end = (std::min)(top, line_speed), sideways = on_foot ? 12.f : 5.f, push = on_foot ? 8.f : 4.f;
    const float ease = on_foot ? 1.5f : 4.f; // how far the first and the last bend reach
    std::vector<V3> points{from};
    const float roll = on_foot ? (std::max)(0.25f * speed, (speed * speed - top * top) / (2.f * push)) : (std::min)(0.6f * speed, 5.f); // (a runner loses the board's speed first)
    if (const float out = (std::min)(way / 3.f, roll); out > 0.3f) points.push_back(add(from, mul(forward, out)));
    if (!corners.empty()) corners.pop_back(); // (the start itself)
    points.insert(points.end(), corners.begin(), corners.end());
    if (const float in = (std::min)(way / 3.f, ease); in > 0.3f) points.push_back(sub(start, mul(into, in)));
    points.push_back(start);
    // every other corner is rounded over 2 m each way (the mesh's keep off its border)
    std::vector<V3> curve{from};
    for (std::size_t k = 1; k + 1 < points.size(); ++k) {
        const V3 in = sub(points[k], points[k - 1]), out = sub(points[k + 1], points[k]);
        const float reach = k == 1 || k + 2 == points.size() ? ease : 2.f;
        const V3 a = sub(points[k], mul(unit(in), (std::min)(reach, length(in) * 0.5f))), b = add(points[k], mul(unit(out), (std::min)(reach, length(out) * 0.5f)));
        for (int step = 0; step <= 8; ++step) {
            const float t = static_cast<float>(step) / 8.f;
            curve.push_back(add(add(mul(a, (1.f - t) * (1.f - t)), mul(points[k], 2.f * t * (1.f - t))), mul(b, t * t)));
        }
    }
    curve.push_back(start);
    std::vector<float> along{0.f};
    for (std::size_t k = 1; k < curve.size(); ++k) along.push_back(along.back() + length(sub(curve[k], curve[k - 1])));
    const auto count = static_cast<std::size_t>(std::ceil(along.back() * 2.f)) + 1; // a point every half metre
    std::vector<V3> at;
    for (std::size_t k = 0, on = 0; k < count; ++k) {
        const float metres = along.back() * static_cast<float>(k) / static_cast<float>(count - 1);
        while (on + 2 < curve.size() && along[on + 1] < metres) ++on;
        const float span = along[on + 1] - along[on];
        at.push_back(add(curve[on], mul(sub(curve[on + 1], curve[on]), span > 0.f ? (std::min)(1.f, (metres - along[on]) / span) : 0.f)));
    }
    // on the ground: its height over it goes evenly from the one it has to the line's (without a ground to find, the height itself does)
    if (ground) {
        std::vector<float> floor;
        for (const auto& p : at) {
            const float last = floor.empty() ? from[1] : floor.back();
            floor.push_back((*ground)(p[0], last + 0.6f, p[2], 6.f).value_or(last)); // (not up onto what it rides or runs under)
        }
        const float over = from[1] - floor.front(), over_end = start[1] - floor.back();
        if (way > 4.5f && std::abs(over_end - over) > 1.f) return {};
        for (std::size_t k = 1; k + 1 < count; ++k)
            at[k][1] = (floor[k - 1] + 2.f * floor[k] + floor[k + 1]) * 0.25f + over + (over_end - over) * static_cast<float>(k) / static_cast<float>(count - 1);
    }
    std::vector<float> run(count, 0.f), fast(count, top);
    for (std::size_t k = 1; k < count; ++k) run[k] = length(sub(at[k], at[k - 1]));
    for (std::size_t k = 1; k + 1 < count; ++k) {
        const float bend = std::acos(std::clamp(dot(unit(sub(at[k], at[k - 1])), unit(sub(at[k + 1], at[k]))), -1.f, 1.f)) * 2.f / (run[k] + run[k + 1]);
        if (bend > 1e-3f) fast[k] = (std::min)(fast[k], std::sqrt(sideways / bend));
    }
    fast.back() = end;
    for (std::size_t k = count - 1; k-- > 0;) fast[k] = (std::min)(fast[k], std::sqrt(fast[k + 1] * fast[k + 1] + 2.f * push * run[k + 1]));
    fast.front() = speed;
    for (std::size_t k = 1; k < count; ++k) {
        const float before = fast[k - 1] * fast[k - 1], most = std::sqrt(before + 2.f * push * run[k]), least = std::sqrt((std::max)(0.f, before - 4.f * push * run[k]));
        fast[k] = std::clamp(fast[k], (std::min)((std::max)(least, 0.5f), most), most);
    }
    AiPath out;
    for (std::size_t k = 0; k < count; ++k) {
        const bool runs = on_foot && k > 0 && k + 1 < count && fast[k] < 8.f; // (it brakes on its board first)
        const V3 ahead = unit(sub(at[(std::min)(k + 1, count - 1)], at[k ? k - 1 : 0]));
        const V3 z = runs ? unit(V3{ahead[0], 0.f, ahead[2]}) : ahead; // (upright)
        const float seconds = k ? 2.f * run[k] / (fast[k - 1] + fast[k]) : 0.f;
        AiPathNode node;
        node.flags = runs ? kOffBoard : 0;
        node.position = at[k];
        if (runs) node.position[1] -= 0.09f; // off the board
        node.velocity = mul(ahead, fast[k] / 60.f);
        node.board = node.skater = facing(z);
        node.frames = static_cast<std::uint16_t>(std::lround(seconds * 60.f));
        out.nodes.push_back(node);
        out.time.push_back(k ? out.time.back() + seconds : 0.f);
    }
    return out;
}

class Rider {
public:
    struct Tick {
        float dt = 0.f;
        int id = 0;
        bool started = false, pinned = false; // AI.StartPath, AI.PinAI
        float rate = 1.f;                     // how much faster than recorded it means to ride (a race's rubber band)
        std::vector<Other> others;
        const HeightUnder* ground = nullptr;
    };

    // It stands at `spot` until it is started.
    void place(const living_world::Mat4& spot) {
        *this = Rider{};
        spot_ = spot;
        AiPathNode node;
        node.position = {spot[12], spot[13], spot[14]};
        node.board = node.skater = helpers::rotation_of(spot);
        own_ = std::make_unique<AiPath>();
        own_->nodes = {node};
        own_->time = {0.f};
        line_ = own_.get();
    }
    // It has bailed on its line: it is off its board for `seconds`, then back on it (8246EE30, 8246EA90) at the node `back` of that line,
    // at the recorded speed (8246E558), or (nullopt) where place() put it.
    void fall(float seconds, std::optional<std::size_t> back) {
        if (!goal_) return;
        if (back && line_ == own_.get()) back = goal_->node; // (on its way over to a line: where it would have joined it)
        const auto& n = line_->nodes;
        const V3 off = sub(position(), living_world::sample_path(*line_, seconds_).position);
        std::vector<V3> at;
        std::vector<float> fast{speed_};
        for (float t = seconds_;;) { // where it is every fifteenth of a second: along the line, 10 m/s2 slower where that does not go down a ramp
            at.push_back(add(living_world::sample_path(*line_, t).position, off));
            const auto k = living_world::node_at(*line_, t);
            if (fast.back() <= 0.f || t >= line_->seconds() || (n[k + 1].flags & (kAir | kPutBack))) break;
            for (float metres = fast.back() / 15.f; metres > 1e-3f && t < line_->seconds();) {
                const float recorded = recorded_speed(t), step = (std::min)(1.f / 60.f, metres / (std::max)(recorded, 0.1f));
                t += step;
                metres -= step * recorded;
            }
            fast.push_back(heading(n[k])[1] < -0.35f ? fast.back() : (std::max)(0.f, fast.back() - 10.f / 15.f));
        }
        AiPath out;
        V3 z{0.f, 0.f, 1.f};
        for (std::size_t k = 0; k < at.size(); ++k) {
            const V3 way = at.size() > 1 ? sub(at[(std::min)(k + 1, at.size() - 1)], at[k ? k - 1 : 0]) : heading(n[node_]), level{way[0], 0.f, way[2]};
            if (length(level) > 1e-3f) z = unit(level);
            AiPathNode node;
            node.flags = kOffBoard;
            node.position = sub(at[k], {0.f, 0.09f, 0.f});
            node.velocity = length(way) > 1e-3f ? mul(unit(way), fast[k] / 60.f) : V3{};
            node.board = node.skater = facing(z);
            node.frames = k ? 4 : 0;
            out.nodes.push_back(node);
            out.time.push_back(static_cast<float>(k) / 15.f);
        }
        back_ = back ? std::optional(Place{goal_->line, *back}) : std::nullopt;
        down_ = seconds;
        goal_.reset();
        take(std::move(out));
    }
    bool down() const { return down_ > 0.f; }
    float down_for() const { return down_; } // seconds until it is back
    // What it is on (nullptr before place()): a recorded line, or one of its own.
    const AiPath* line() const { return line_; }
    std::size_t node() const { return node_; }
    float seconds() const { return seconds_; }
    bool standing() const { return !goal_; }
    std::optional<Place> on() const { return goal_ ? std::optional(Place{goal_->line, line_ == own_.get() ? goal_->node : node_}) : std::nullopt; }
    float speed() const { return speed_; } // m/s
    Other as_other(int id) const { return {id, position(), mul(heading(line_->nodes[node_]), speed_), on()}; }
    float clock() const { return clock_; } // how much faster than recorded it rides
    float rate() const { return rate_; }   // ... and how much faster it means to
    float swerve() const { return std::atan2(drift_, speed_); } // how far it turns towards across() while it goes round somebody
    V3 position() const { return add(add(living_world::sample_path(*line_, seconds_).position, beside()), {0.f, rise_, 0.f}); }

    // One update. `passed(node)`: it has come to that node of line() (a trick begins or ends there). True when it changed lines.
    template <class Passed>
    bool advance(const Lines& lines, const Tick& tick, Passed&& passed) {
        if (!settled_ && tick.ground && lines.recorded) settle(lines, *tick.ground);
        if (down_ > 0.f && !tick.pinned && (down_ -= tick.dt) <= 0.f) {
            get_up(lines);
            passed(node_);
            return true;
        }
        round_ = way_round(tick);
        rate_ += std::clamp(tick.rate * (std::max)(room(lines, tick), jump_within(1.2f) ? 0.85f : 0.4f) - rate_, -0.5f * tick.dt, 0.5f * tick.dt); // (a jump at least nearly as fast as recorded)
        find_pace(tick);
        bool changed = false;
        float left = tick.dt, metres = 0.f;
        for (int guard = 0; left > 0.f && guard < 1000; ++guard) {
            if (node_ + 1 >= line_->nodes.size() || (line_->nodes[node_ + 1].flags & kPutBack)) {
                if (!next(lines, tick)) break;
                changed = true;
                passed(node_);
                continue;
            }
            const float recorded = recorded_speed(seconds_);
            speed_ = pace_ ? *pace_ : recorded * rate_;
            clock_ = !pace_ ? rate_ : *pace_ < recorded * 20.f ? *pace_ / recorded : *pace_ > 0.f ? 20.f : 0.f;
            if (clock_ <= 0.f) break;
            const float to_node = (line_->time[node_ + 1] - seconds_) / clock_, step = (std::min)({left, to_node, pace_ ? 1.f / (60.f * clock_) : left}); // (its own speed: the recording's changes on the way)
            left -= step;
            metres += step * speed_;
            fade_ = (std::max)(0.f, fade_ - step * speed_);
            if (to_node > step) { seconds_ += step * clock_; continue; }
            seconds_ = line_->time[++node_];
            const auto& node = line_->nodes[node_];
            if (node.event == 1) trick_ = node.trick_class;
            else if (node.event == 2 || (trick_ != 5 && (line_->nodes[node_ - 1].flags & kAir) && !(node.flags & kAir))) trick_ = -1;
            passed(node_);
            if (branch(lines, tick)) { changed = true; passed(node_); }
        }
        keep_side(tick, metres);
        return changed;
    }

private:
    std::unique_ptr<AiPath> own_;   // the spot it stands on, its way over to a recorded line, or its way out of a bail
    const AiPath* line_ = nullptr;
    std::optional<Place> goal_;     // the recorded line it is on or rides over to
    std::size_t node_ = 0;          // the last node passed
    float seconds_ = 0.f, speed_ = 0.f, clock_ = 1.f, rate_ = 1.f;
    std::optional<float> pace_;     // its own speed while that is not the recording's
    V3 gap_{};                      // from the line to where it joined it
    float fade_ = 0.f, fade_from_ = 0.f; // the metres over which that gap fades
    float side_ = 0.f, rise_ = 0.f; // how far across the line it is, and how much higher the ground is there than the lane
    V3 axis_{};                     // ... across() it, turning with the line
    float own_side_ = 0.f;          // where it started: it goes back there when the lane lets it
    std::optional<float> round_;    // where it goes instead: round who is in its way
    float drift_ = 0.f;             // how fast it goes across, m/s
    int trick_ = -1;                // the class of the trick it is in (0: not looked up in the scorable table), -1: none
    bool settled_ = false;
    living_world::Mat4 spot_{};     // where place() put it
    float down_ = 0.f;              // seconds until it is back on its board
    std::optional<Place> back_;     // ... and where (nullopt: spot_)

    float recorded_speed(float seconds) const { return seconds < line_->seconds() ? length(living_world::sample_path(*line_, seconds).velocity) : 0.f; }
    void get_up(const Lines& lines) {
        down_ = 0.f;
        if (!back_ || !lines.recorded) return place(living_world::Mat4(spot_));
        goal_ = back_;
        line_ = &lines.recorded->paths[back_->line];
        own_.reset();
        node_ = back_->node;
        seconds_ = line_->time[node_];
        pace_.reset();
        axis_ = across();
        trick_ = -1;
    }
    bool jump_within(float seconds) const {
        for (std::size_t k = node_ + 1; k < line_->nodes.size() && line_->time[k] - seconds_ < seconds; ++k)
            if (line_->nodes[k].flags & kAir) return true;
        return false;
    }
    V3 across() const { // between the last node passed and the next
        const auto& n = line_->nodes;
        const auto to = (std::min)(node_ + 1, n.size() - 1);
        const float span = line_->time[to] - line_->time[node_], t = span > 0.f ? (seconds_ - line_->time[node_]) / span : 0.f;
        return unit(add(mul(challenge_rider::across(n[node_]), 1.f - t), mul(challenge_rider::across(n[to]), t)));
    }
    V3 beside() const { // from the line to where it is: its side of the lane, and what is left of the gap it joined with
        const float w = fade_from_ > 0.f ? fade_ / fade_from_ : 0.f;
        return add(mul(gap_, w * w * (3.f - 2.f * w)), mul(axis_, side_));
    }
    static constexpr float kSwerve = 0.25f; // HOST: the slope at which it goes round somebody, and back before the lane closes
    std::array<float, 2> open(float slope = 0.05f) const { return lane(*line_, (std::min)(node_ + 1, line_->nodes.size() - 1), trick_ == 5, slope); }
    // The way round who is ahead of it, across its lane: the middle of the free stretch nearest to it (PickOptimumAvoidanceWidth 82465280); nullopt:
    // nobody is in its way, or there is no room. Ahead is within 8 m and 40 degrees, or 88 degrees up to 2.5 m (82464968, 82463A40), and each
    // closes a metre to either side of where the lane passes it (CalculatePathObstruction 824629A8).
    std::optional<float> way_round(const Tick& tick) const {
        const auto& n = line_->nodes;
        const auto open = this->open(kSwerve);
        const V3 here = position(), forward = heading(n[node_]);
        std::vector<std::array<float, 2>> free{{-open[1], open[0]}};
        bool blocked = false;
        for (const auto& other : tick.others) {
            const V3 way = sub(other.at, here);
            const float gap = length(way);
            if (gap > 8.f || dot(way, forward) < gap * (gap < 2.5f ? 0.035f : 0.766f)) continue;
            std::size_t passes = node_;
            for (std::size_t k = node_; k < n.size() && line_->time[k] - seconds_ < 3.f; ++k)
                if (length(sub(n[k].position, other.at)) < length(sub(n[passes].position, other.at))) passes = k;
            const float at = dot(sub(other.at, n[passes].position), challenge_rider::across(n[passes]));
            std::vector<std::array<float, 2>> left;
            for (const auto& [from, to] : free) {
                if (at - 1.f > from) left.push_back({from, (std::min)(to, at - 1.f)});
                if (at + 1.f < to) left.push_back({(std::max)(from, at + 1.f), to});
            }
            blocked |= left != free;
            free = std::move(left);
        }
        if (!blocked || free.empty()) return std::nullopt;
        const auto off = [&](const std::array<float, 2>& stretch) { return std::abs(std::clamp(side_, stretch[0], stretch[1]) - side_); };
        const auto best = *std::min_element(free.begin(), free.end(), [&](const auto& a, const auto& b) { return off(a) < off(b); });
        return (best[0] + best[1]) / 2.f;
    }
    // After `metres` of riding: round who is in its way, else towards its own side of the lane, on the ground there.
    void keep_side(const Tick& tick, float metres) {
        const auto own = open();
        const float slope = round_ || side_ > own[0] + 0.01f || side_ < -own[1] - 0.01f ? kSwerve : 0.05f, fast = slope * speed_;
        const float left = round_.value_or(std::clamp(own_side_, -own[1], own[0])) - side_;
        drift_ += std::clamp(std::clamp(3.f * left, -fast, fast) - drift_, -6.f * tick.dt, 6.f * tick.dt);
        side_ += std::clamp(drift_ * tick.dt, (std::min)(left, 0.f), (std::max)(left, 0.f));
        const auto wide = open(slope);
        side_ += std::clamp(std::clamp(side_, -wide[1], wide[0]) - side_, -slope * metres, slope * metres); // (the lane closes)
        const V3 to = across(); // (a recording may turn within a frame: it swings round there at 3 m/s)
        const float angle = std::acos(std::clamp(dot(to, axis_), -1.f, 1.f)), most = 3.f * tick.dt / (std::max)(std::abs(side_), 0.01f);
        const V3 part = add(mul(axis_, std::sin(angle - most)), mul(to, std::sin(most)));
        axis_ = angle <= most || length(part) < 1e-3f ? to : unit(part);
        float rise = 0.f;
        if (const V3 off = beside(); tick.ground && length(off) > 0.02f) {
            const V3 middle = living_world::sample_path(*line_, seconds_).position, here = add(middle, off);
            const auto under = (*tick.ground)(middle[0], middle[1] + 1.f, middle[2], 2.5f), there = (*tick.ground)(here[0], here[1] + 1.f, here[2], 2.5f);
            if (under && there) rise = (*there - here[1]) - (*under - middle[1]);
        }
        rise_ += std::clamp(rise - rise_, -3.f * tick.dt, 3.f * tick.dt);
    }
    // A start slot floats over the ground: it stands as high over it as the nearest line's recorded skater does.
    void settle(const Lines& lines, const HeightUnder& ground) {
        settled_ = true;
        const AiPathNode* nearest = nullptr;
        auto& at = own_->nodes.front().position;
        for (const auto& path : lines.recorded->paths)
            if (!path.nodes.empty() && !(path.nodes.front().flags & (kAir | kOffBoard)) &&
                (!nearest || length(sub(path.nodes.front().position, at)) < length(sub(nearest->position, at)))) nearest = &path.nodes.front();
        if (!nearest) return;
        const auto& p = nearest->position;
        const auto there = ground(p[0], p[1] + 0.5f, p[2], 1.f), here = ground(at[0], at[1] + 1.f, at[2], 6.f); // (street_mmcp_01's: 2.8 m)
        if (there && here) at[1] = *here + p[1] - *there;
    }
    // Whether the lane of the line it is on, or goes to, has no room for two side by side where it will be in two and a half seconds.
    bool closes(const Lines& lines) const {
        const auto& line = lines.recorded->paths[goal_->line];
        const float at = line_ == &line ? seconds_ + 2.5f : line.time[goal_->node] + (std::max)(0.f, 2.5f - (line_->seconds() - seconds_));
        const auto open = lane(line, living_world::node_at(line, (std::min)(at, line.seconds())));
        return open[0] + open[1] < 1.f;
    }
    // HOST stand-in for the obstacle avoider where nobody can be passed: it slows down for whoever within 8 m it would touch within a second and a half,
    // or cannot stay beside on their line. Of the two only one does: the one that has the other ahead of it, or, when both or neither do, the later one.
    float room(const Lines& lines, const Tick& tick) const {
        const auto me = as_other(tick.id);
        const V3 forward = heading(line_->nodes[node_]);
        const bool narrow = goal_ && closes(lines);
        if (round_ && !narrow) return 1.f;
        float rate = 1.f;
        for (const auto& other : tick.others) {
            V3 way = sub(other.at, me.at), closing = sub(other.velocity, me.velocity);
            if (length(way) > 8.f) continue;
            if (narrow && other.on && other.on->line == goal_->line) { way = mul(forward, dot(way, forward)); closing = mul(forward, dot(closing, forward)); }
            const float fast = dot(closing, closing), soon = fast > 0.f ? std::clamp(-dot(way, closing) / fast, 0.f, 1.5f) : 0.f;
            if (length(add(way, mul(closing, soon))) > 0.9f) continue;
            const bool sees = dot(way, me.velocity) > 0.3f * speed_, seen = -dot(way, other.velocity) > 0.3f * length(other.velocity);
            if (sees == seen ? other.id < tick.id : sees) rate *= 0.75f;
        }
        return rate;
    }
    // Its own speed: towards the recording's, or to a stop while it is pinned. In the air it flies as recorded.
    void find_pace(const Tick& tick) {
        const auto& n = line_->nodes;
        if (n[node_].flags & kAir) { pace_.reset(); return; }
        if (tick.pinned) { // 6 m/s2, or what it takes to stop behind who stands ahead
            const float pace = pace_.value_or(speed_);
            float brake = 6.f;
            const V3 here = position(), forward = heading(n[node_]);
            for (const auto& other : tick.others) {
                const V3 way = sub(other.at, here);
                const float ahead = dot(way, forward);
                if (ahead > 0.f && length(sub(way, mul(forward, ahead))) < 0.9f) brake = (std::max)(brake, pace * pace / (2.f * (std::max)(ahead - 1.3f, 0.3f)));
            }
            pace_ = (std::max)(0.f, pace - brake * tick.dt);
            return;
        }
        if (!pace_) return;
        const float wanted = recorded_speed(seconds_) * rate_;
        const float soon = 60.f * length(n[living_world::node_at(*line_, seconds_ + 0.5f)].velocity) * rate_;
        float push = 4.f, brake = *pace_ * 0.3f > soon ? 6.f : 1.f; // (GenerateBrakeIntents 8246B810: only when much too fast)
        float metres = -length(sub(living_world::sample_path(*line_, seconds_).position, n[node_].position));
        for (std::size_t k = node_; k + 1 < n.size() && line_->time[k] - seconds_ < 4.f; ++k) { // the recording's speed by its next jump
            metres += length(sub(n[k + 1].position, n[k].position));
            if (!(n[k + 1].flags & kAir)) continue;
            const float off = 60.f * length(n[k].velocity) * rate_, need = (off * off - *pace_ * *pace_) / (2.f * (std::max)(metres, 0.5f));
            push = (std::max)(push, need);
            brake = (std::max)(brake, -need);
            break;
        }
        pace_ = *pace_ < wanted ? (std::min)(wanted, *pace_ + push * tick.dt) : (std::max)(wanted, *pace_ - brake * tick.dt);
        if (*pace_ == wanted) pace_.reset();
    }
    // At the end of line(): the next one (AdvanceAndBranch 8246D3C0). Where its recorder was put back: the rest of it, if they got going again there.
    // False while it has none.
    bool next(const Lines& lines, const Tick& tick) {
        if (down_ > 0.f) { speed_ = 0.f; return false; }
        if (goal_ && line_ == own_.get()) { join(lines, *goal_); return true; } // it has come over
        const bool starts = !goal_ && line_ == own_.get();
        const auto& end = line_->nodes[node_];
        const bool rest = goal_ && std::any_of(line_->nodes.begin() + static_cast<std::ptrdiff_t>(node_) + 1, line_->nodes.end(), [](const AiPathNode& n) { return std::hypot(n.velocity[0], n.velocity[2]) * 60.f > 3.f; });
        const V3 forward = heading(end), from = position();
        if (tick.pinned) { // held: straight on while it still rolls
            goal_.reset();
            AiPath stand;
            stand.nodes = {end};
            auto& to = stand.nodes.front().position = from;
            for (float metres = 0.f; metres < speed_ * speed_ / 10.f; metres += 0.5f) {
                V3 ahead = add(to, mul(forward, 0.5f));
                if (tick.ground) {
                    const auto under = (*tick.ground)(ahead[0], to[1] + 0.5f, ahead[2], 1.f);
                    if (!under) break;
                    ahead[1] = *under + 0.09f;
                }
                to = ahead;
            }
            auto on = to == from ? AiPath{} : way_over(from, forward, speed_, {}, stand.nodes, to, false, tick.ground);
            if (on.nodes.empty()) { speed_ = 0.f; return false; }
            take(std::move(on));
            return true;
        }
        goal_ = !tick.started || !lines.recorded ? std::nullopt : rest ? std::optional(Place{goal_->line, node_ + 1}) : find_line(lines, end.position, from, forward, tick.others);
        if (goal_ && starts && closes(lines)) // one after the other where there is no room for two
            for (const auto& other : tick.others)
                if (other.on && other.on->line == goal_->line && length(sub(other.at, from)) < 2.5f) { goal_.reset(); break; }
        if (!goal_) { speed_ = 0.f; return false; }
        const auto& line = lines.recorded->paths[goal_->line];
        const auto& first = line.nodes[goal_->node];
        const V3 axis = challenge_rider::across(first);
        const float off = dot(sub(from, first.position), axis), left = 0.02f * static_cast<float>(first.width & 255), right = 0.02f * static_cast<float>(first.width >> 8);
        // (82468DD8) out of reach: 4.5 m from the first node and from both sides of its lane. On foot only when it is slower than 14 m/s.
        const bool away = (std::min)({length(sub(from, first.position)), length(sub(from, add(first.position, mul(axis, left)))), length(sub(from, sub(first.position, mul(axis, right))))}) > 4.5f;
        if (starts) own_side_ = off;
        const auto open = lane(line, goal_->node);
        const V3 start = add(first.position, mul(axis, std::clamp(off, -open[1], open[0]))), gap = sub(start, from);
        const float way = length(gap), ahead = dot(gap, forward);
        if (away || (ahead > 0.5f && (speed_ < 1.f || way > 4.5f || way < 1.12f * ahead))) {
            const auto corners = away && lines.corners ? lines.corners(from, start) : std::vector<V3>{};
            auto over = way_over(from, forward, speed_ / rate_, corners, std::span(line.nodes).subspan(goal_->node), start, !corners.empty() && speed_ < 14.f, tick.ground);
            if (over.nodes.empty()) { // (TU3's skater rides against what is in between until it is put onto the line: 8246F818)
                over.nodes = {first};
                over.time = {0.f};
            }
            take(std::move(over));
        } else join(lines, *goal_);
        return true;
    }
    void take(AiPath own) { // onto a line of its own
        auto line = std::make_unique<AiPath>(std::move(own));
        line_ = line.get();
        own_ = std::move(line);
        node_ = 0;
        seconds_ = fade_ = fade_from_ = side_ = rise_ = drift_ = 0.f;
        pace_.reset();
    }
    bool branch(const Lines& lines, const Tick& tick) {
        const auto& n = line_->nodes;
        const bool busy = trick_ == 5 || (trick_ >= 0 && trick_ <= 2); // (a grind; an air, a flip)
        if (line_ == own_.get() || fade_ > 0.f || busy || (n[node_].flags & kAir)) return false;
        for (std::size_t k = node_ + 1; k < n.size() && line_->time[k] - seconds_ < 1.f; ++k)
            if (n[k].event == 1 && n[k].trick_class <= 2) return false; // it is getting ready for a pop
        const auto other = find_branch(lines, {goal_->line, node_}, position(), heading(n[node_]), tick.others);
        if (!other) return false;
        goal_ = other;
        join(lines, *other);
        return true;
    }
    // Onto a recorded line, at the point nearest to where it is from node `at` on.
    void join(const Lines& lines, Place at) {
        const V3 from = position();
        const auto& line = lines.recorded->paths[at.line];
        const auto& n = line.nodes;
        float least = 0.f;
        for (std::size_t k = at.node; k + 1 < n.size() && line.time[k] - line.time[at.node] < 1.f; ++k) {
            const V3 way = sub(n[k + 1].position, n[k].position), to = sub(from, n[k].position);
            const float t = dot(way, way) > 0.f ? std::clamp(dot(to, way) / dot(way, way), 0.f, 1.f) : 0.f, off = length(sub(to, mul(way, t)));
            if (k == at.node || off < least) { least = off; node_ = k; seconds_ = line.time[k] + t * (line.time[k + 1] - line.time[k]); }
            if (n[k + 1].event || (n[k + 1].flags & (kAir | kPutBack))) break; // (what happens there is not skipped)
        }
        line_ = &line;
        own_.reset();
        const V3 off = sub(from, living_world::sample_path(line, seconds_).position), axis = across();
        const auto open = lane(line, node_);
        axis_ = axis;
        side_ = std::clamp(dot(off, axis), -open[1], open[0]);
        rise_ = 0.f;
        gap_ = sub(off, mul(axis, side_));
        fade_ = fade_from_ = length(gap_) > 0.01f ? (std::max)(2.f, 5.f * length(gap_)) : 0.f;
        pace_ = speed_;
        trick_ = -1;
    }
};

} // namespace skate3::viewer::challenge_rider
