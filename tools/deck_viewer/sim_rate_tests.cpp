// SPDX-License-Identifier: GPL-3.0-only
// TU3's game clock rate (sim_rate.hpp): OnRequestSetSimRate 82857EC8 and SimUpdate2 8285A3C0's countdown, with the slow-motion
// controller's messages (camera_rig.cpp: one tick of slow motion per Update, End = 1/60 and 0 ticks). research/PARTY_PLAY.md section 18.
#include "sim_rate.hpp"

#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAILED: %s\n", what); ++failures; }
}
}

int main() {
    using skate3::research::CameraSimRate;
    skate3::viewer::SimRate clock;
    check(clock.timer_hz() == 60, "starts at 60 Hz");
    // the controller at the curve's peak: fps_at_scale_one 35 -> 1 / 35 s, one tick
    clock.post(CameraSimRate{1.f / 35.f, 1});
    check(clock.timer_hz() == 60, "a posted rate waits for the dispatch");
    clock.dispatch(false);
    check(clock.timer_hz() == 35, "the dispatch sets the timer (1 / rate + 0.5, truncated)");
    // posted every tick: the countdown (ticks + 1 = 2) never reaches 0
    for (int i = 0; i < 10; ++i) { clock.count_down(); clock.post(CameraSimRate{1.f / 35.f, 1}); clock.dispatch(false); }
    check(clock.timer_hz() == 35, "held while the controller posts");
    // no more posts (a camera that stopped updating): back to 60 Hz after two ticks
    clock.count_down();
    check(clock.timer_hz() == 35, "one tick left");
    clock.count_down();
    check(clock.timer_hz() == 60 && clock.rate() == skate3::viewer::SimRate::kUpdateTime, "the hard reset after ticks + 1");
    // End posts 1/60 and 0 ticks: back at once, and the countdown stays clear
    clock.post(CameraSimRate{1.f / 41.f, 1}); clock.dispatch(false);
    check(clock.timer_hz() == 41, "41 Hz");
    clock.post(CameraSimRate{}); clock.dispatch(false);
    check(clock.timer_hz() == 60, "End's 1/60");
    for (int i = 0; i < 5; ++i) clock.count_down();
    check(clock.timer_hz() == 60, "a clear countdown never resets again");
    // a rate with 0 ticks holds 180 ticks (82857F34)
    clock.post(CameraSimRate{1.f / 50.f, 0}); clock.dispatch(false);
    for (int i = 0; i < 179; ++i) clock.count_down();
    check(clock.timer_hz() == 50, "0 ticks holds 180 updates");
    clock.count_down();
    check(clock.timer_hz() == 60, "then resets");
    // a network game keeps 1/60
    clock.post(CameraSimRate{1.f / 35.f, 1}); clock.dispatch(true);
    check(clock.timer_hz() == 60, "network game: 1/60");
    if (failures == 0) std::puts("sim rate: all passed");
    return failures == 0 ? 0 : 1;
}
