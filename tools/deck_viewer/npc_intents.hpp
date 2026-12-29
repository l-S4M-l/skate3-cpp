#pragma once
// Retail AI-skater controller signals as pure functions (research/follow_mission_animation/03_RETAIL_ARCHITECTURE.md,
// roadmap phase R1). Nothing here touches the viewer: these are the scalar rules of TU3's AI::PathController that turn a
// recorded line plus the follower's position into the intents the Action/Motion graphs consume, so the leader's graph
// driver (R2) and tests can share one implementation. Every rule cites the TU3 function it was read from (listings in
// research/private/follow_mission_animation/, reproducible with research/follow_mission_animation/tools/).
//
// Labels: RECOVERED = read from the TU3 listing / the user's db.big; PROVISIONAL = host stand-in.
#include <algorithm>
#include <cmath>

namespace skate3::viewer::npc_intents {

// ai_skater / default (db.big), by field hash. Defaults are the retail values read from the user's data; the runtime must
// load them from db.big (the build rule) and only fall back to these for tests.
struct AiSkaterAttributes {
    float turn_normalisation_deg = 18.f; // FED24A60BD8606F7  (TurnOnGround 82471070)
    float rubber_scale = 0.125f;         // DCD5DE4BE3FC0942  (AdjustDesiredSpeed 82470830, k2)
    float speed_gain = 0.3f;             // 156A65932386B08A  (AdjustDesiredSpeed 82470830, k1)
    float rubber_min = 5.f;              // 0FCC7FAFFA888C9A  (CalculateRubberBandingForFollow 8246F300)
    float rubber_max = 15.f;             // 50442DAE22B63160
    float rubber_wipeout = -1.f;         // 3DA612F5835FD79C  (follower wiping out)
    float race_min = 2.f;                // BD0BCA0E610B41D4  (CalculateRubberBandingForRace 8246F0F0, seconds)
    float race_max = 5.f;                // A1A03879827FD781
    float race_wipeout = -1.f;           // 34737E412CF8F7CE
    float follow_bail_seconds = 3.f;     // D77CC010017FCCD0  (GetMaxWipeoutDurationInSeconds 8246E9B8, challenge type 23)
    float race_bail_seconds = 3.f;       // 0C7F6466F4191E92  (types 19 / 20)
    float ambient_bail_seconds = 2.f;    // ECEC585830D72610  (everything else)
    float push_steer_gate_deg = 40.f;    // 86923C104D12B528  (GeneratePushIntents 8246B4C8)
    float brake_steer_gate_deg = 40.f;   // 8AC7C8337D661E2E  (GenerateBrakeIntents 8246B810)
    float brake_strength_range = 0.1f;   // 7E7024BDA5C28868  (GenerateBrakeIntents 8246B810)
};

// CalculateRubberBandingForFollow 8246F300 (RECOVERED). `distance` = |follower - ai| (3-D); `follower_behind` = the follower is
// behind the AI along the AI's forward vector (dot(forward, follower - ai) < 0); `follower_wiping_out` = the follower's
// physical-state byte +59. Returns the scalar stored at PathController+872 (range -1..1 for the shipped values).
inline float follow_rubber_band(float distance, bool follower_behind, bool follower_wiping_out, const AiSkaterAttributes& a) {
    float s = 0.f;
    if (distance > a.rubber_min) s = distance >= a.rubber_max ? 1.f : (distance - a.rubber_min) / (a.rubber_max - a.rubber_min);
    if (follower_behind) s = -s;
    if (follower_wiping_out) s = std::min(s, a.rubber_wipeout); // fsel(s - w, w, s)
    return s;
}

// CalculateRubberBandingForRace 8246F0F0 (RECOVERED; challenge types 19 / 20). `gap` = the player's estimated time to the finish
// less the racer's: above 0 the player is behind and the racer holds back, below 0 it catches up.
inline float race_rubber_band(float gap, bool player_wiping_out, const AiSkaterAttributes& a) {
    const float off = std::fabs(gap);
    float s = off > a.race_min ? (off >= a.race_max ? 1.f : (off - a.race_min) / (a.race_max - a.race_min)) : 0.f;
    if (gap > 0.f) s = -s;
    return player_wiping_out ? std::min(s, a.race_wipeout) : s;
}

// AdjustDesiredSpeed 82470830 (RECOVERED): adjusted = desired + (k1*desired*X + k2*desired*s). `speed_bias` is X, the float at
// (PathController+4)->+52 whose producer is not recovered (UNKNOWN, research U-03); 0 until it is.
inline float adjusted_desired_speed(float desired, float rubber_s, const AiSkaterAttributes& a, float speed_bias = 0.f) {
    return desired + (a.speed_gain * desired * speed_bias + a.rubber_scale * desired * rubber_s);
}

// GenerateSpeedIntents 8246BAA8 (RECOVERED): brake when the measured speed is at or above the adjusted desired speed, else push.
struct SpeedIntents { bool push = false, brake = false; };
inline SpeedIntents speed_intents(float measured_speed, float adjusted_desired) {
    SpeedIntents out;
    if (measured_speed >= adjusted_desired) out.brake = true; else out.push = true;
    return out;
}

// OnBoardMotion::TurnOnGround 82471070 (RECOVERED): norm = clamp(|error| / (turn_normalisation * pi/180), 0, 1), negated when the
// heading error is positive; the same value feeds three intents (Turn, BodySpin, KickTurn per LIVING_WORLD.md R7, HIGH CONFIDENCE).
inline float turn_intent(float heading_error_rad, const AiSkaterAttributes& a) {
    const float full = a.turn_normalisation_deg * 0.017453292519943295f; // retail constant 0x8206D190 = 0.01745329
    float norm = full > 0.f ? std::min(1.f, std::fabs(heading_error_rad) / full) : 1.f;
    if (heading_error_rad > 0.f) norm = -norm;
    return norm;
}

// What GenerateSpeedIntents 8246BAA8 hands to GeneratePushIntents 8246B4C8 / GenerateBrakeIntents 8246B810 (RECOVERED; follow_mission_animation doc 22 sec. 10).
struct SpeedInputs {
    float speed = 0.f;              // PathController+808: |velocity|, negative while moving against the effective deck Z (UpdateVelocity 8246BCF8)
    float desired = 0.f;            // AdjustDesiredSpeed output
    float gradient = 0.f;           // CalculateGradient 8246B9C0 to the predicted node: rise / horizontal run
    float heading_error = 0.f;      // PathController+824 (radians)
    bool moving_with_push_dir = true; // dot(velocity, GetPushDirection 82468FC0) >= 0; the push direction is the effective deck Z, negated while IsRidingFakie
    bool event_within_40 = false;   // +796 and +776 < 40: a trick event within 40 frames
    bool offboard_within_60 = false; // +923 and +852 < 60: an off-board node within 60 frames
    bool follow_challenge = true;   // AI::GetChallengeType == 23
    bool first_node = false;        // GenerateBrakeIntents returns on node index < 1
};
// GeneratePushIntents: every literal is read from the TU3 image (0.99 820ED5E8, 0.97 8208F68C, 0.3 820D06C0, 2.0 82060C50, -0.22 822572AC, 11.0 82257278).
inline bool push_intent(const SpeedInputs& in, const AiSkaterAttributes& a) {
    if (in.speed >= in.desired || !in.moving_with_push_dir) return false; // GenerateSpeedIntents' branch; the direction test at 8246B5B0
    float factor = in.follow_challenge ? 0.99f : 0.97f;
    if (in.event_within_40 && in.speed > 2.f) factor = 0.3f;
    if (in.offboard_within_60) factor *= 0.3f;
    if (in.gradient < -0.22f) factor *= 0.3f;
    if (in.speed > 11.f) factor *= 0.3f;
    if (in.speed >= factor * in.desired) return false;
    return std::fabs(in.heading_error) < a.push_steer_gate_deg * 0.017453292519943295f;
}
// GenerateBrakeIntents: the Brake intent's strength, 0 for none (0.3 820D06C0, 0.12 822F9418, 0.4 82181B90, 0.22 820C2070).
inline float brake_intent(const SpeedInputs& in, const AiSkaterAttributes& a) {
    if (in.speed < in.desired || in.first_node) return 0.f;
    float scale = in.offboard_within_60 ? 0.12f : 0.3f;
    if (in.gradient > 0.22f) scale *= 0.4f;
    const float scaled = in.speed * scale;
    if (scaled <= in.desired || std::fabs(in.heading_error) >= a.brake_steer_gate_deg * 0.017453292519943295f) return 0.f;
    const float over = scaled - in.desired;
    return over > a.brake_strength_range ? 1.f : over / a.brake_strength_range;
}

} // namespace skate3::viewer::npc_intents
