// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// The standings of a running race (TU3 cChallengeRaceManager, tick 0x82560170; research/RACES.md). RECOVERED throughout.
// Every racer is measured along straight legs start -> centre of each split trigger; the gates are not part of it.
#include "skate3/missions/runtime.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <vector>

namespace skate3::viewer::host {

class RaceProgress {
public:
    struct Racer {
        missions::Point position{};
        int team{-1}, leg{}, split{}; // the team (0 | 1); the 0-based leg; the split triggers passed (Race.SetPlayerProgress)
        bool finished{}, disconnected{};
        float finish_time{-1.f}, timer{};    // Race.FinishPlayer's time; the racer's own count-up timer
        float estimated{}, gap{};            // written by tick: Race.GetEstimatedTimeToFinish; the board's time behind the leader
        int rank{-1};                        // Race.GetRank
    };
    std::map<int, Racer> racers;
    std::array<int, 2> team_points{};

    // 0x82560BC8: a leg begins where the one before it ended.
    void start(missions::Point from, const std::vector<std::vector<missions::Point>>& splits) {
        legs_.clear();
        for (const auto& leg : splits) {
            legs_.push_back({from});
            legs_.back().insert(legs_.back().end(), leg.begin(), leg.end());
            from = legs_.back().back();
        }
    }

    // 0x82560790: the distance to the next split along its segment, then the straight path through the rest.
    float remaining(const Racer& racer) const {
        const auto leg = static_cast<std::size_t>(std::max(0, racer.leg));
        if (leg >= legs_.size()) return 0.f;
        const auto& points = legs_[leg];
        auto split = static_cast<std::size_t>(std::max(0, racer.split));
        float ahead = 0.f;
        for (; split + 1 < points.size(); ++split) { // a racer already past a split's plane is measured to the next one
            ahead = along(points[split], points[split + 1], racer.position);
            if (ahead >= 0.f) break;
        }
        float rest = 0.f;
        for (auto k = split + 1; k + 1 < points.size(); ++k) rest += distance(points[k], points[k + 1]);
        for (auto later = leg + 1; later < legs_.size(); ++later)
            for (std::size_t k = 0; k + 1 < legs_[later].size(); ++k) rest += distance(legs_[later][k], legs_[later][k + 1]);
        return std::abs(ahead) + rest;
    }

    void tick() {
        std::vector<Racer*> order;
        for (auto& [id, racer] : racers) {
            if (!racer.disconnected) racer.estimated = racer.finished ? 0.f : remaining(racer) * kSecondsPerMetre;
            order.push_back(&racer);
        }
        std::stable_sort(order.begin(), order.end(), [](const Racer* a, const Racer* b) { // 0x8255FB38
            if (a->finished != b->finished) return a->finished;
            if (!a->finished && a->disconnected != b->disconnected) return b->disconnected;
            if (a->finished || a->disconnected) return a->rank < b->rank; // they keep the order they had
            return a->estimated < b->estimated;
        });
        team_points = {};
        const int count = static_cast<int>(order.size());
        for (int i = 0; i < count; ++i) {
            auto& racer = *order[static_cast<std::size_t>(i)];
            racer.rank = i + 1;
            const auto& leader = *order.front();
            racer.gap = racer.estimated - leader.estimated + (leader.finished && leader.finish_time > 0.f ? racer.timer - leader.finish_time : 0.f);
            // The last place scores nothing; up to four racers, every other place is worth one point more.
            if ((racer.finished || !racer.disconnected) && racer.rank < count && (racer.team == 0 || racer.team == 1))
                team_points[static_cast<std::size_t>(racer.team)] += count - racer.rank + (count <= 4 ? 1 : 0);
        }
        leader_team_ = count ? order.front()->team : -1;
    }
    // 0x82560468: the team in front (0 | 1); level on points, the leader's team.
    int leading_team() const { return team_points[0] == team_points[1] ? leader_team_ : team_points[0] < team_points[1] ? 1 : 0; }

private:
    static constexpr float kSecondsPerMetre = 1.f / 9.f; // 0x822F9118
    static float distance(const missions::Point& a, const missions::Point& b) { return std::hypot(b[0] - a[0], b[1] - a[1], b[2] - a[2]); }
    static float along(const missions::Point& from, const missions::Point& to, const missions::Point& at) { // 0x82560A88
        const float length = distance(from, to);
        if (length < 1e-4f) return 0.f; // shortcut: TU3's epsilon (0x830BD350) is filled at start-up, any tiny length does
        return ((to[0] - at[0]) * (to[0] - from[0]) + (to[1] - at[1]) * (to[1] - from[1]) + (to[2] - at[2]) * (to[2] - from[2])) / length;
    }
    std::vector<std::vector<missions::Point>> legs_;
    int leader_team_{-1};
};

} // namespace skate3::viewer::host
