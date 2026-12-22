#pragma once
// ==== missions ==== a 1-Up pro's turn: which recorded line he takes and what TU3's own scorer gives it.
//
// RECOVERED (TU3, research/CAREER_STORY.md, "The 1-Up pro's turn"): AI.StartPath releases the pro's PathController, which rides
// recorded lines as a racer's does (race_routes.hpp, with the skill level the graph asks for); his tricks go through the
// same ScoreModule as the player's, and AI.SetScoreBiasMultiplier (0x8284A658) is that module's external multiplier: skater row
// +96 -> ExternalInput +0xAE0 (8275F6CC), which every started trick's points are multiplied by (82DAC678). The turn's score is
// the sum of his landed sequences, as for the player (graph `1up`).
//
// INFERRED: TU3 scores a physical skater following the line; here the recorded line itself is scored (position, board and body
// turns, airborne samples, trick ids), so landings are neither clean nor sketchy, there are no gap points (no ground probe) and
// he never bails.
#include "race_routes.hpp"
#include "scoring_retail.hpp"
#include "skate3/missions/runtime.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <map>
#include <utility>

namespace skate3::viewer::living_world {

class ProTurns {
public:
    ProTurns(std::filesystem::path big_dir, const RetailScoring& rules, std::uint32_t seed) : big_dir_(std::move(big_dir)), rules_(rules), seed_(seed) {}

    // The lines he rides from `slot`, his place; they live until another challenge's are asked for.
    const std::vector<const AiPath*>& place(const std::string& challenge, int id, const std::array<float, 16>& slot, int level) {
        if (challenge != challenge_) {
            challenge_ = challenge;
            turns_.clear();
            routes_.reset();
            lines_.reset();
            try { lines_ = load_challenge_lines(big_dir_, challenge); }
            catch (const std::exception& e) { std::cout << "CHALLENGE_PRO " << challenge << ": " << e.what() << std::endl; }
            if (lines_) routes_.emplace(*lines_, seed_);
        }
        auto& [from, route] = turns_[id];
        from = slot;
        route.clear();
        if (routes_) route = routes_->plan(id, {slot[12], slot[13], slot[14]}, {slot[8], slot[9], slot[10]}, level);
        return route;
    }

    // His turn from slot `position` of `locator`: the seconds his sequences end at and what each is worth. The line is the one he
    // was placed on; without a rider on screen it is picked here.
    std::vector<std::pair<float, float>> landings(const missions::Mission& mission, int id, const std::string& locator, int position, int level, float bias) {
        auto slots = mission.locator_slots.find(locator); // (a record writes `_1up_x` for the group's `1up_x`)
        if (slots == mission.locator_slots.end() && locator.starts_with('_')) slots = mission.locator_slots.find(locator.substr(1));
        if (slots == mission.locator_slots.end() || slots->second.empty()) return {};
        const auto& slot = slots->second[std::min(static_cast<std::size_t>(std::max(position, 0)), slots->second.size() - 1)];
        if (challenge_ != mission.id || turns_[id].second.empty() || turns_[id].first != slot) place(mission.id, id, slot, level);
        return score(std::exchange(turns_[id].second, {}), bias);
    }

private:
    std::vector<std::pair<float, float>> score(const std::vector<const AiPath*>& route, float bias) const {
        std::vector<std::pair<float, float>> out;
        if (route.empty()) return out;
        scoring::ScoreModule module(rules_.catalog, rules_.tricks, rules_.tuning);
        int tick = 0;
        const auto step = [&](const scoring::FrameInput& in) {
            module.step(in);
            ++tick;
            for (const auto& e : module.events())
                if (e.type == scoring::EventType::sequence_finished && e.value > 0.f) out.emplace_back(static_cast<float>(tick) / 60.f, std::trunc(e.value));
        };
        scoring::FrameInput in;
        in.reset = true;
        in.points_scale = bias;
        for (const auto* piece : route) {
            if (tick > 30 * 60) break; // longer than any turn (TimeLimit 20 s)
            const auto& path = *piece;
            const scoring::ScorableInfo* trick = nullptr; // from its event node (1) to the end event (2) or the next trick
            std::size_t node = 0;
            const int ticks = static_cast<int>(std::lround(path.seconds() * 60.f));
            for (int k = 0; k < ticks; ++k) {
                const float t = static_cast<float>(k) / 60.f;
                for (; node < path.nodes.size() && path.time[node] <= t + 1e-4f; ++node) {
                    if (path.nodes[node].event == 1) trick = rules_.catalog.info(path.nodes[node].trick);
                    else if (path.nodes[node].event == 2) trick = nullptr;
                }
                step(input(in, path, t, trick));
                in.reset = false;
            }
        }
        // the ride-out after the last line: its open sequence ends on the ground
        in.anim_name.clear(); in.anim_bits = 0; in.grind_id = scoring::kInvalidId;
        in.filtered = scoring::FilteredState::ground; in.physical_state = 100; in.on_ground_category = true; in.on_grind_category = false;
        in.wheels_in_contact = 4;
        for (int k = 0; k < 60; ++k) step(in);
        return out;
    }

    // One recorded sample as the scorer's input.
    static const scoring::FrameInput& input(scoring::FrameInput& in, const AiPath& path, float t, const scoring::ScorableInfo* trick) {
        using scoring::TrickType;
        const auto s = sample_path(path, t);
        const auto ahead = sample_path(path, t + 1.f / 60.f);
        const bool airborne = s.flags & 4, off_board = s.flags & 8;
        const auto type = trick ? trick->type : TrickType::none;
        const bool grind = type == TrickType::grind && !airborne, plant = type == TrickType::handplant;
        in.filtered = off_board ? scoring::FilteredState::offboard : grind ? scoring::FilteredState::grind : airborne ? scoring::FilteredState::air : scoring::FilteredState::ground;
        in.physical_state = plant ? 600u : grind ? 400u : airborne ? 200u : 100u;
        in.on_ground_category = !airborne && !grind;
        in.on_grind_category = grind;
        in.wheels_in_contact = airborne || grind ? 0 : type == TrickType::manual ? 2 : 4;
        in.grind_id = grind ? trick->id : scoring::kInvalidId;
        // the animation packet's bits as ScoreModule reads them: 0x2 a named trick, 0x1 a handplant, 0x8 / 0x4 nose / tail manual,
        // 0x8.. / 0x4.. (top) frontside / backside powerslide
        in.anim_name = trick && !grind ? trick->name : std::string();
        in.anim_bits = !trick || grind ? 0u : type == TrickType::manual ? (trick->id == scoring::id::manual_nose ? 0x08000000u : 0x04000000u)
                     : type == TrickType::slide ? (trick->id == 0 ? 0x80000000u : 0x40000000u) : plant ? 0x01000000u : 0x02000000u;
        in.switched = s.flags & 1;
        const auto v3 = [](const std::array<float, 3>& a) { return scoring::Vec3{a[0], a[1], a[2]}; };
        const auto basis = [](const std::array<float, 4>& q) {
            const auto m = pose_matrix(q, {});
            return scoring::Basis{{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}};
        };
        in.deck_position = v3(s.position);
        const scoring::Vec3 step{ahead.position[0] - s.position[0], ahead.position[1] - s.position[1], ahead.position[2] - s.position[2]};
        if (const float length = std::sqrt(step.x * step.x + step.y * step.y + step.z * step.z); length > 1e-5f) {
            in.board_velocity_direction = {step.x / length, step.y / length, step.z / length};
            in.damped_com_velocity = {step.x * 60.f, step.y * 60.f, step.z * 60.f};
        }
        in.player = basis(s.skater);
        in.board = basis(s.board);
        in.deck_up_y = in.board.up.y;
        return in;
    }

    std::filesystem::path big_dir_;
    std::string challenge_;
    std::optional<ChallengeLines> lines_;
    std::optional<RaceRoutes> routes_; // on lines_
    const RetailScoring& rules_;
    std::map<int, std::pair<std::array<float, 16>, std::vector<const AiPath*>>> turns_; // the slot he was placed at and his lines
    std::uint32_t seed_;
};

} // namespace skate3::viewer::living_world
