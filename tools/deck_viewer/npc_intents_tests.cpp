// npc_intents.hpp checks: the retail AI controller rules pinned to values read from the TU3 listings and db.big.
#include "npc_intents.hpp"
#include <cmath>
#include <cstdio>
#include <string>

using namespace skate3::viewer::npc_intents;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
}
bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }
} // namespace

int main() {
    const AiSkaterAttributes a;
    // Rubber band: 0 inside the minimum, linear to 1 at the maximum, negated behind, floored by the wipeout value.
    check(near(follow_rubber_band(4.f, false, false, a), 0.f), "inside min");
    check(near(follow_rubber_band(5.f, false, false, a), 0.f), "at min");
    check(near(follow_rubber_band(10.f, false, false, a), 0.5f), "midway");
    check(near(follow_rubber_band(15.f, false, false, a), 1.f), "at max");
    check(near(follow_rubber_band(60.f, false, false, a), 1.f), "beyond max");
    check(near(follow_rubber_band(10.f, true, false, a), -0.5f), "behind negates");
    check(near(follow_rubber_band(0.f, false, true, a), -1.f), "follower wiping out floors at -1");
    check(near(follow_rubber_band(60.f, true, true, a), -1.f), "wipeout with far-behind");
    // A race: nothing within 2 s, all of it from 5 s on; the racer ahead of the player holds back.
    check(near(race_rubber_band(2.f, false, a), 0.f), "race: inside the window");
    check(near(race_rubber_band(3.5f, false, a), -0.5f), "race: the player is behind");
    check(near(race_rubber_band(-3.5f, false, a), 0.5f), "race: the racer is behind");
    check(near(race_rubber_band(-60.f, false, a), 1.f), "race: far behind");
    check(near(race_rubber_band(-60.f, true, a), -1.f), "race: the player has fallen");
    // Adjusted desired speed: 87.5 % at s = -1, 112.5 % at s = +1 (k2 = 0.125), bias term k1 = 0.3.
    check(near(adjusted_desired_speed(8.f, -1.f, a), 7.f), "87.5 % when waiting");
    check(near(adjusted_desired_speed(8.f, 1.f, a), 9.f), "112.5 % when catching up");
    check(near(adjusted_desired_speed(8.f, 0.f, a, 1.f), 8.f * 1.3f), "bias term");
    // Speed intents: brake at or above, push below.
    check(speed_intents(8.f, 8.f).brake && !speed_intents(8.f, 8.f).push, "brake at equality");
    check(speed_intents(7.9f, 8.f).push && !speed_intents(7.9f, 8.f).brake, "push below");
    // Turn: full at 18 degrees, sign flipped for positive error, clamped.
    const float deg = 0.017453292519943295f;
    check(near(turn_intent(0.f, a), 0.f), "no error");
    check(near(turn_intent(9.f * deg, a), -0.5f, 1e-4f), "half error, positive");
    check(near(turn_intent(-9.f * deg, a), 0.5f, 1e-4f), "half error, negative");
    check(near(turn_intent(90.f * deg, a), -1.f), "clamped positive");
    check(near(turn_intent(-90.f * deg, a), 1.f), "clamped negative");
    {
        SpeedInputs in; in.speed = 5.f; in.desired = 6.f;
        check(push_intent(in, a), "push below 0.99 of desired");
        in.speed = 5.95f; check(!push_intent(in, a), "no push inside 0.99");
        in.follow_challenge = false; in.speed = 5.85f; check(!push_intent(in, a), "other challenges 0.97");
        in.follow_challenge = true; in.speed = 3.f; in.event_within_40 = true; check(!push_intent(in, a), "event within 40: factor 0.3 above 2 m/s");
        in.speed = 1.5f; check(push_intent(in, a), "event within 40 does not apply at or below 2 m/s");
        in.event_within_40 = false; in.speed = 3.f; in.gradient = -0.3f; check(!push_intent(in, a), "steep downhill x0.3");
        in.gradient = 0.f; in.offboard_within_60 = true; check(!push_intent(in, a), "off-board within 60 x0.3");
        in.offboard_within_60 = false; in.heading_error = 41.f * deg; check(!push_intent(in, a), "steering gate");
        in.heading_error = 0.f; in.moving_with_push_dir = false; check(!push_intent(in, a), "moving against the push direction");
        in.moving_with_push_dir = true; in.speed = -4.f; check(push_intent(in, a), "signed speed: rolling backwards along the effective deck still pushes when the push direction agrees");
        in.speed = 12.f; in.desired = 20.f; check(!push_intent(in, a), "above 11 m/s x0.3");
    }
    {
        SpeedInputs in; in.speed = 6.f; in.desired = 5.9f;
        check(near(brake_intent(in, a), 0.f), "ordinary overspeed does not brake (6 x 0.3 < 5.9)");
        in.speed = 10.f; in.desired = 2.95f; check(near(brake_intent(in, a), 0.5f, 1e-4f), "strength (3.0 - 2.95) / 0.1");
        in.desired = 1.f; check(near(brake_intent(in, a), 1.f), "strength clamps at 1");
        in.gradient = 0.3f; check(near(brake_intent(in, a), 1.f), "uphill scale 0.12 x 10 = 1.2 > 1");
        in.desired = 2.f; check(near(brake_intent(in, a), 0.f), "uphill x0.4 keeps it under desired");
        in.gradient = 0.f; in.first_node = true; check(near(brake_intent(in, a), 0.f), "never on the first node");
        in.first_node = false; in.offboard_within_60 = true; in.desired = 1.f; check(near(brake_intent(in, a), 1.f), "off-board scale 0.12: 1.2 - 1 > 0.1");
        in.desired = 1.15f; check(near(brake_intent(in, a), 0.5f, 1e-3f), "off-board strength");
        in.offboard_within_60 = false; in.desired = 1.f; in.heading_error = 41.f * deg; check(near(brake_intent(in, a), 0.f), "brake steering gate");
    }
    // Shipped attribute defaults (db.big ai_skater/default as read by this audit).
    check(near(a.follow_bail_seconds, 3.f) && near(a.ambient_bail_seconds, 2.f), "bail durations");
    if (failures) return 1;
    std::printf("npc_intents: all checks passed\n");
    return 0;
}
