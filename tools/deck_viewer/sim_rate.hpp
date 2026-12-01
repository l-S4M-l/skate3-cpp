// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// TU3's game clock rate: the slow motion of the Low camera graph's Air.MegaParkAirBugFix (camera_rig.cpp, SlowMotionController).
// RECOVERED (TU3 database copies, research/private/tu3/symbols/pp-slowmo/s1, s3, s4; research/PARTY_PLAY.md section 18):
//  * Simulation::OnRequestSetSimRate 82857EC8 (cMsgSetSimRate +0x10 fSimTime, +0x14 TicksOfSlowMotion): in a network game the rate is
//    1/60, else the message's; Simulation +0x7C = the rate; +0x80 = 0 when the rate is exactly 1/60, else ticks + 1 (180 when
//    ticks <= 0); then ExecutionMan::SetTimerHz((int)(1 / rate + 0.5)).
//  * SimUpdate2 8285A3C0 (simulation flags bit 0): +0x80 -= 1; reaching 0 puts the rate back to 1/60 and SetTimerHz(60).
//  * The camera posts during its tick; the queue (sub_82B938D8) reaches the handler at the next tick's dispatch, before the
//    simulation update (INFERRED for TU3 from the Skate 2 port, simulation_sim_rate.rs: SimController::Update1 828A739C).
// The timer wakes the game loop: every tick still steps 1/60 s, so at 35 Hz the game runs at 35 / 60 of real time.
// HOST: the port's online speed (config.ini online_speed) stands for TU3's network game, which keeps 1/60 (as the Skate 2 port does).

#include "skate3/camera_rig.hpp"

#include <cstdint>
#include <vector>

namespace skate3::viewer {

class SimRate {
public:
    static constexpr float kUpdateTime = 1.f / 60.f; // 0x3C888889, the handler's 1/60 constant
    void post(const research::CameraSimRate& m) { queue_.push_back(m); }
    // Update1's dispatch: every queued message in order.
    void dispatch(bool network_game) {
        for (const auto& m : queue_) on_request(m, network_game);
        queue_.clear();
    }
    // SimUpdate2's countdown (the 32-bit handle field: a 0 count keeps falling below zero without a reset, as TU3's does).
    void count_down() {
        countdown_ = countdown_ - 1u;
        if (countdown_ == 0u) { rate_ = kUpdateTime; timer_hz_ = 60; }
    }
    void reset() { queue_.clear(); rate_ = kUpdateTime; countdown_ = 0u; timer_hz_ = 60; }
    int timer_hz() const { return timer_hz_; }
    float rate() const { return rate_; }
    // Game seconds per real second (the ticks still step 1/60 s each).
    double speed() const { return static_cast<double>(timer_hz_) / 60.0; }

private:
    void on_request(const research::CameraSimRate& m, bool network_game) {
        const float rate = network_game ? kUpdateTime : m.sim_time;
        rate_ = rate;
        if (rate == kUpdateTime) countdown_ = 0u;
        else countdown_ = m.ticks <= 0 ? 180u : static_cast<std::uint32_t>(m.ticks) + 1u;
        const float hz = 1.f / rate + 0.5f; // fdivs, fadds 0.5, fctiwz
        timer_hz_ = hz > 0.f && hz < 2147483648.f ? static_cast<int>(hz) : 60;
    }
    std::vector<research::CameraSimRate> queue_;
    float rate_ = kUpdateTime;
    std::uint32_t countdown_ = 0u;
    int timer_hz_ = 60;
};

} // namespace skate3::viewer
