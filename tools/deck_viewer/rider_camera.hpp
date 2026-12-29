// SPDX-License-Identifier: GPL-3.0-only
// ==== career story ==== The gameplay camera on another skater: a 1-Up's pro has its turn (Online / ChallengeManager.SwitchCamera 82844960).
// RECOVERED: TU3 gives the camera to that skater with new camera men (OnLocalSkaterChanged 82530250), always on the Low graph, whatever the
// player's Camera Angle says (IsInObserverMode, Default_cameragraph.xml). Here a second CameraRig is fed with what the living world knows of
// that skater (living_world_system.hpp rider_subject).
#pragma once
#include "riding_reference.hpp"
#include "skate3/camera_rig.hpp"

#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace skate3::viewer {

class RiderCamera {
public:
    RiderCamera(research::CameraRig rig, int skater) : who(skater), rig_(std::move(rig)) {}
    const int who; // the challenge's id of the skater

    // `ticks` of 1/60 s have passed, at their end the skater is `now` (it moves once a picture, the camera every tick).
    void update(const research::CameraSubject& now, int ticks) {
        using S = research::CameraSubject;
        if (started_ && ticks <= 0) return;
        const float away = std::hypot(now.board[0] - last_.board[0], now.board[1] - last_.board[1], now.board[2] - last_.board[2]);
        const bool cut = !started_ || away > 2.f * static_cast<float>(ticks); // it has been put somewhere else (as the player's camera)
        if (cut) { last_ = now; com_ = {}; ticks = 1; }
        for (int k = 1; k <= ticks; ++k) {
            S s = now;
            for (const auto place : {&S::deck_position, &S::deck_x, &S::deck_y, &S::deck_z, &S::board, &S::up, &S::com, &S::hips, &S::head, &S::left_foot, &S::right_foot})
                for (std::size_t c = 0; c < 3; ++c) (s.*place)[c] = std::lerp((last_.*place)[c], (now.*place)[c], static_cast<float>(k) / static_cast<float>(ticks));
            reference::V4 com{s.com[0], s.com[1], s.com[2], 0.f}, velocity{};
            for (std::size_t c = 0; c < 3; ++c) velocity[c] = (now.com[c] - last_.com[c]) * 60.f / static_cast<float>(ticks);
            com_.update(com, velocity);
            s.damped_com = {com_.position[0], com_.position[1], com_.position[2]};
            s.reset = cut;
            rig_.update(s);
            views_ = cut ? std::array{rig_.view(), rig_.view(), rig_.view()} : std::array{views_[1], views_[2], rig_.view()};
        }
        last_ = now;
        started_ = true;
    }
    // What it sees `alpha` of the way between its last two ticks, or `back` ticks before that.
    research::CameraView view(float alpha, std::size_t back = 0) const {
        const auto& from = views_[1 - back];
        auto out = views_[2 - back];
        for (std::size_t c = 0; c < 3; ++c) out.position[c] = std::lerp(from.position[c], out.position[c], alpha);
        out.yaw = from.yaw + std::remainder(out.yaw - from.yaw, 6.28318531f) * alpha;
        out.pitch = std::lerp(from.pitch, out.pitch, alpha);
        out.roll = std::lerp(from.roll, out.roll, alpha);
        out.fov_y = std::lerp(from.fov_y, out.fov_y, alpha);
        return out;
    }
    const std::string& state() const { return rig_.state(); }
    std::vector<research::CameraSimRate> take_sim_rates() { return rig_.take_sim_rates(); } // (a jump of over 2 s is seen in slow motion)

private:
    research::CameraRig rig_;
    reference::CentreOfMassFilter com_; // (82DE56B0)
    research::CameraSubject last_;
    std::array<research::CameraView, 3> views_{};
    bool started_ = false;
};

} // namespace skate3::viewer
