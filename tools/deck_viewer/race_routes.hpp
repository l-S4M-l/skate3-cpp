#pragma once
// The line each opponent of a race takes, chosen the way TU3's PathController chooses it (research/RACES.md):
//  * a racer starts on the path whose FIRST node is within 4 m of him, else on the nearest one (FindNewPath 8246C7F8,
//    82458968 mode 1), and does so again at a path's last node. RECOVERED (TU3 then puts a racer who is outside the new path's
//    corridor onto it, 82468DD8 -> +941 -> 8246FE38; the port's riders ease over: HOST)
//  * at a node with a branch table he stays or changes to one of its destinations, joining at the nearest of the four
//    nodes that end at the destination's (8246BEE0). RECOVERED
//  * the lowest cost wins (PickBestPath 8246C1C8 / 8246C230): 10 per degree off his heading (over 50 degrees or beside a trick
//    or air node: not at all) - rand * 400 + 1024 for each other racer within 5 nodes on that path. RECOVERED
// shortcut: the whole line is chosen at the start of the heat, because the port's riders replay recorded lines; TU3 chooses at
// each node and also adds 30 per metre between the path and the player (8246C5D8, at most 1500). Choose live when riders steer.
#include "challenge_ai_lines.hpp"

#include <deque>
#include <map>
#include <random>

namespace skate3::viewer::living_world {

class RaceRoutes {
public:
    using Vec = std::array<float, 3>;
    // `lines` must outlive this; the pieces a plan returns live as long as this object.
    RaceRoutes(const ChallengeLines& lines, std::uint32_t seed) : lines_(lines), random_(seed) {}

    // Plan the racers of a heat in the order of their ids: a racer sees the plans of the ids below his. `level`: the skill level
    // asked for (AI.SetPreferredAIPathSkillLevel 8284A5C0, controller +164), a 1-Up pro's.
    std::vector<const AiPath*> plan(int racer, const Vec& at, const Vec& facing, int level = -1) {
        level_ = level;
        plans_.erase(plans_.lower_bound(racer), plans_.end());
        std::vector<Step> steps;
        std::vector<const AiPath*> route;
        float seconds = 0.f;
        auto next = new_path(at, facing, seconds);
        while (next && steps.size() < 512 && seconds < 240.f) { // (every race's time limit is 210 s or less; the graph pins a racer at the finish)
            Step step{next->path, next->node, seconds};
            const auto& path = lines_.lines.paths[step.path];
            next.reset();
            std::size_t node = step.node;
            while (!next && node + 1 < path.nodes.size()) {
                ++node;
                seconds = step.from + path.time[node] - path.time[step.node];
                next = branch(step.path, node, seconds);
            }
            std::uint16_t roll = 0;
            if (!next) {
                next = new_path(path.nodes[node].position, path.nodes[node].velocity, seconds);
                // HOST: TU3's skater is a physics body and rolls on past his line's last node; a replayed one would stop there
                // (a line of race_univ_01 ends 5.3 m before the finish at 14.8 m/s).
                if (next && distance2(path.nodes[node].position, lines_.lines.paths[next->path].nodes.front().position) > 16.f) roll = 30;
                seconds += static_cast<float>(roll) / 60.f;
            }
            if (node > step.node) route.push_back(piece(path, step.node, node, roll));
            steps.push_back(step);
        }
        plans_[racer] = std::move(steps);
        return route;
    }

private:
    struct Place { std::size_t path = 0, node = 0; };
    struct Step { std::size_t path = 0, node = 0; float from = 0.f; }; // on `path` from `node`, `from` seconds into the heat

    static float distance2(const Vec& a, const Vec& b) {
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return x * x + y * y + z * z;
    }
    bool usable(std::size_t path) const { return lines_.lines.paths[path].nodes.size() >= 2; }

    std::optional<Place> new_path(const Vec& at, const Vec& heading, float seconds) {
        std::vector<Place> found;
        std::optional<Place> nearest;
        float best = 0.f;
        for (std::size_t i = 0; i < lines_.lines.paths.size(); ++i) {
            if (!usable(i)) continue;
            const float d = distance2(at, lines_.lines.paths[i].nodes.front().position);
            if (d <= 16.f && found.size() < 16) found.push_back({i, 0});
            if (!nearest || d < best) { nearest = Place{i, 0}; best = d; }
        }
        if (found.empty()) return nearest;
        return found[pick(found, at, heading, seconds)];
    }

    std::optional<Place> branch(std::size_t path, std::size_t node, float seconds) {
        for (const auto& b : lines_.branches[path]) {
            if (b.node != node) continue;
            const auto& here = lines_.lines.paths[path].nodes[node];
            std::vector<Place> options{{path, node}};
            for (const auto& [to, to_node] : b.to)
                if (usable(to) && to_node < lines_.lines.paths[to].nodes.size()) options.push_back({to, to_node});
            const auto chosen = pick(options, here.position, here.velocity, seconds);
            if (chosen == 0) return std::nullopt; // he stays on this path
            auto to = options[chosen];
            const auto& nodes = lines_.lines.paths[to.path].nodes;
            for (std::size_t n = to.node, k = 0; k < 3 && n-- > 0; ++k)
                if (distance2(nodes[n].position, here.position) < distance2(nodes[to.node].position, here.position)) to.node = n;
            return to;
        }
        return std::nullopt;
    }

    // The first of the lowest cost; the first of all when none is allowed.
    std::size_t pick(const std::vector<Place>& options, const Vec& at, const Vec& heading, float seconds) {
        if (options.size() == 1) return 0;
        std::size_t best = 0;
        std::optional<float> lowest;
        for (std::size_t i = 0; i < options.size(); ++i)
            if (const auto c = cost(options[i], at, heading, seconds); c && (!lowest || *c < *lowest)) { lowest = c; best = i; }
        return best;
    }
    std::optional<float> cost(const Place& p, const Vec& at, const Vec& heading, float seconds) {
        const auto& nodes = lines_.lines.paths[p.path].nodes;
        if (p.node + 1 >= nodes.size()) return std::nullopt;
        if (p.node > 0)
            for (std::size_t n = p.node - 1; n <= p.node + 1; ++n)
                if ((nodes[n].flags & 4) || nodes[n].event) return std::nullopt;
        const auto& to = nodes[p.node + 1].position;
        const float x = to[0] - at[0], z = to[2] - at[2];
        const float angle = std::abs(std::atan2(heading[2] * x - heading[0] * z, heading[0] * x + heading[2] * z));
        if (angle >= 0.872665f) return std::nullopt;
        float others = 0.f;
        for (const auto& [id, steps] : plans_)
            if (const auto on = place_at(steps, seconds); on && on->path == p.path && (on->node > p.node ? on->node - p.node : p.node - on->node) <= 5) others += 1024.f;
        const int own = lines_.levels[p.path]; // 8246C350..8246C3B4
        const float level = level_ < 0 || own < 0 || own == level_ ? 0.f : 100.f + 250.f * static_cast<float>(std::abs(own - level_));
        return angle * 572.958f - std::uniform_real_distribution<float>(0.f, 400.f)(random_) + others + level;
    }
    std::optional<Place> place_at(const std::vector<Step>& steps, float seconds) const {
        for (auto s = steps.rbegin(); s != steps.rend(); ++s)
            if (s->from <= seconds) {
                const auto& path = lines_.lines.paths[s->path];
                return Place{s->path, node_at(path, path.time[s->node] + seconds - s->from)};
            }
        return std::nullopt;
    }

    // Nodes from..to of a path, then `roll` frames straight on at the last node's speed.
    const AiPath* piece(const AiPath& path, std::size_t from, std::size_t to, std::uint16_t roll) {
        if (from == 0 && to + 1 == path.nodes.size() && !roll) return &path;
        auto& cut = pieces_.emplace_back();
        cut.aabb_min = path.aabb_min;
        cut.aabb_max = path.aabb_max;
        cut.nodes.assign(path.nodes.begin() + static_cast<std::ptrdiff_t>(from), path.nodes.begin() + static_cast<std::ptrdiff_t>(to) + 1);
        for (std::size_t n = from; n <= to; ++n) cut.time.push_back(path.time[n] - path.time[from]);
        if (roll) {
            auto last = cut.nodes.back();
            for (std::size_t k = 0; k < 3; ++k) last.position[k] += last.velocity[k] * static_cast<float>(roll);
            last.frames = roll;
            last.event = 0;
            last.trick = -1;
            cut.nodes.push_back(last);
            cut.time.push_back(cut.time.back() + static_cast<float>(roll) / 60.f);
        }
        return &cut;
    }

    const ChallengeLines& lines_;
    std::minstd_rand random_; // (TU3's own random is not the port's: the choice differs from run to run in both)
    std::map<int, std::vector<Step>> plans_;
    std::deque<AiPath> pieces_;
    int level_ = -1;
};

} // namespace skate3::viewer::living_world
