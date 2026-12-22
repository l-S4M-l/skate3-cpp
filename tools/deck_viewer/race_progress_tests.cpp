// SPDX-License-Identifier: GPL-3.0-only
// The race standings (viewer/examples/race_progress.hpp) on a made-up L-shaped race: 90 m along x, then 90 m along z.
#include "../../viewer/examples/race_progress.hpp"

#include <cmath>
#include <iostream>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { ++failures; std::cout << "FAILED: " << what << '\n'; }
}
bool near(float a, float b) { return std::abs(a - b) < 0.01f; }
} // namespace

int main() {
    skate3::viewer::host::RaceProgress race;
    race.start({0.f, 0.f, 0.f}, {{{90.f, 0.f, 0.f}, {90.f, 0.f, 90.f}}});
    race.racers[0].position = {45.f, 0.f, 5.f}; // half way down the first segment, off the line
    race.racers[1].position = {90.f, 0.f, 45.f}; // on the second segment, its first split not told yet
    race.racers[2].position = {0.f, 0.f, 0.f};
    for (int id = 0; id < 3; ++id) race.racers[id].team = id == 0 ? 0 : 1;
    race.tick();
    check(near(race.racers[0].estimated, 135.f / 9.f), "the distance left is measured along the segment, at 9 m/s");
    check(near(race.racers[1].estimated, 90.f / 9.f), "level with the split: only the way behind it is left");
    check(race.racers[1].rank == 1 && race.racers[0].rank == 2 && race.racers[2].rank == 3, "the places follow the time left");
    check(near(race.racers[0].gap, 5.f), "the gap is the time behind the leader");
    check(race.team_points[0] == 2 && race.team_points[1] == 3 && race.leading_team() == 1, "team points: 3 + 0 against 2, the last place scores nothing");

    race.racers[1].split = 2; // past the finish
    race.racers[1].finished = true;
    race.racers[1].finish_time = 20.f;
    race.racers[0].timer = race.racers[2].timer = 24.f;
    race.racers[2].disconnected = true;
    race.tick();
    check(race.racers[1].estimated == 0.f && race.racers[1].rank == 1, "a finished racer needs no time and stays in front");
    check(near(race.racers[0].gap, 15.f + 4.f), "behind a finished leader: the time left and the time since he finished");
    race.racers[0].finished = true;
    race.racers[0].finish_time = 39.f;
    race.tick();
    check(race.racers[1].rank == 1 && race.racers[0].rank == 2 && race.racers[2].rank == 3, "two finished racers keep their order, a disconnected one is last");

    race.racers[2] = {};
    race.racers[2].position = {95.f, 0.f, 30.f}; // beyond the first split's plane: measured to the finish
    race.tick();
    check(near(race.racers[2].estimated, 60.f / 9.f), "a racer past a split's plane is measured to the next one");
    if (!failures) std::cout << "race_progress_tests: all passed\n";
    return failures ? 1 : 0;
}
