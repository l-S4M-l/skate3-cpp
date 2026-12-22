// Graph-level parity replay: the C++ half of the skater animation parity check.
//
// Reads the reference recordings written by the private staged Rust driver
// (research/private/anim-graph-parity/recordings/*.rec.txt, format in
// research/private/anim-graph-parity/FORMAT.md; decoded game data, never
// committed), rebuilds every recorded SkaterAnimation::advance input (actor
// observations, MotionHost / ActionHost publications, action intents and
// external events) from the delta-encoded tables, runs the C++ actor and
// compares every recorded output word for word: both controllers (state path,
// last state, active behaviours, state times), the current tree, the MG /
// filtered / AG intent maps, MG / tree / packet attributes, pose commands,
// pose SQT words, packet and actor fields, reset fields, score packet, force
// mode, MG flags and the Play requests issued during the tick.
//
// Reference mode: KeySampling::Decoded (the reference's plain sample_key),
// graph::ControllerSemantics::Reference, CommandEncoding::Immediate (the
// reference evaluates float times and weights) and TransitionNodes::Unbounded
// (the reference's play() has no TU3 transition-node pool, so a fourth blend
// does not collapse the oldest one). Actor-level `ev mg_intent_inject`
// events go through MotionHost::after_action_graph_handover (the reference's
// injection point). One deviation is accepted, and only on the tick where the
// reference reports the stock-absent B_NOCOMPLY_L_G (see
// missing_clip_deviation); every earlier tick must be identical.
//
// Usage: skate3_anim_graph_parity_replay ASSET_ROOT GAME_DATA_DIR RECORDINGS_DIR [--only NAME[,NAME...]]
//        [--exact] [--keep-going]
//   --only        run only scenarios whose file name contains one of the names
//                 (exact file-stem match with --exact)
//   --keep-going  continue a scenario after its first mismatch (reports up to 20)
//   --tu3         robustness run of the game configuration instead of parity:
//                 KeySampling::VbrBlockBoundary + ControllerSemantics::Tu3Generated
//                 + CommandEncoding::Deferred + TransitionNodes::Tu3Pool
//                 (all deliberately differ from the
//                 reference). Every recorded
//                 tick must advance without a graph diagnostic (unless the
//                 reference also failed) and keep a finite pose; ticks whose
//                 outputs equal the reference are counted and every
//                 differing output group is tallied per tick (informational).
// Skips (exit 0) when the stock data, db.big or the recordings are absent.
#include "skate3/anim/skater_animation.hpp"
#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace skate3::anim;

namespace {

// ------------------------------------------------------------------ text helpers

std::vector<std::string> split(std::string_view text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto end = text.find(' ', start);
        if (end == std::string_view::npos) {
            if (start < text.size()) out.emplace_back(text.substr(start));
            break;
        }
        out.emplace_back(text.substr(start, end - start));
        start = end + 1;
    }
    return out;
}

std::string hex32(std::uint32_t v) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%08x", v);
    return buffer;
}
std::string hexf(float v) { return hex32(std::bit_cast<std::uint32_t>(v)); }
std::string dec(std::uint64_t v) { return std::to_string(v); }
std::string bit(bool v) { return v ? "1" : "0"; }

std::uint32_t parse_u32(const std::string& t, int base = 10) {
    std::uint32_t v{};
    const auto [p, ec] = std::from_chars(t.data(), t.data() + t.size(), v, base);
    if (ec != std::errc{} || p != t.data() + t.size()) throw std::runtime_error("bad integer '" + t + "'");
    return v;
}
std::int32_t parse_i32(const std::string& t) {
    std::int32_t v{};
    const auto [p, ec] = std::from_chars(t.data(), t.data() + t.size(), v, 10);
    if (ec != std::errc{} || p != t.data() + t.size()) throw std::runtime_error("bad integer '" + t + "'");
    return v;
}
float parse_f32(const std::string& t) {
    if (t.size() != 8) throw std::runtime_error("bad f32 word '" + t + "'");
    return std::bit_cast<float>(parse_u32(t, 16));
}
bool parse_bool(const std::string& t) {
    if (t == "0") return false;
    if (t == "1") return true;
    throw std::runtime_error("bad bool '" + t + "'");
}

// Native base-38 six-character chunks (skeleton_input::name::encode inverse).
std::string decode_words(std::span<const std::uint32_t> words) {
    std::string text;
    for (std::uint32_t word : words) {
        for (std::uint32_t weight : {79'235'168u, 2'085'136u, 54'872u, 1'444u, 38u, 1u}) {
            const std::uint32_t digit = word / weight;
            word %= weight;
            if (digit == 0) continue;
            if (digit <= 10) text.push_back(static_cast<char>('0' + digit - 1));
            else if (digit <= 36) text.push_back(static_cast<char>('A' + digit - 11));
            else if (digit == 37) text.push_back('_');
            else text.push_back('?');
        }
    }
    return text;
}
std::string decode_name(const AttributeName& name) {
    const std::string text = decode_words(name.words);
    return text.empty() ? "-" : text;
}

// ------------------------------------------------------------------ delta tables (FORMAT.md)

const std::set<std::string, std::less<>> kListGroups{"out.mattr", "out.tattr", "out.pattr", "out.cmd", "out.pose"};

struct Table {
    std::map<std::string, std::string, std::less<>> scalars;
    std::map<std::string, std::vector<std::string>, std::less<>> lists;
    std::map<std::string, std::map<std::string, std::string>, std::less<>> maps;
    std::set<std::string, std::less<>> consumed;

    void apply(const std::string& line) {
        const auto space = line.find(' ');
        const std::string key = line.substr(0, space);
        const std::string rest = space == std::string::npos ? std::string() : line.substr(space + 1);
        if (key.size() > 2 && key.ends_with(".e")) {
            const std::string group = key.substr(0, key.size() - 2);
            if (kListGroups.contains(group)) {
                lists[group].push_back(rest);
                return;
            }
        }
        if (kListGroups.contains(key)) {
            scalars[key] = rest;
            lists[key].clear();
            return;
        }
        if (const auto at = key.find(".k."); at != std::string::npos) {
            auto& map = maps[key.substr(0, at)];
            const std::string words = key.substr(at + 3);
            if (rest == "none") map.erase(words);
            else map[words] = rest;
            return;
        }
        scalars[key] = rest;
    }

    const std::string& raw(const std::string& key) {
        const auto found = scalars.find(key);
        if (found == scalars.end()) throw std::runtime_error("recording has no value for " + key);
        consumed.insert(key);
        return found->second;
    }
    std::vector<std::string> tokens(const std::string& key, std::size_t count) {
        auto t = split(raw(key));
        if (t.size() != count)
            throw std::runtime_error(key + ": expected " + std::to_string(count) + " values, got '" + raw(key) + "'");
        return t;
    }
    float f32(const std::string& key) { return parse_f32(tokens(key, 1)[0]); }
    std::uint32_t u32(const std::string& key) { return parse_u32(tokens(key, 1)[0]); }
    std::int32_t i32(const std::string& key) { return parse_i32(tokens(key, 1)[0]); }
    bool b(const std::string& key) { return parse_bool(tokens(key, 1)[0]); }
    std::string text(const std::string& key) {
        const std::string& r = raw(key);
        if (r.size() < 2 || r.front() != '"' || r.back() != '"') throw std::runtime_error(key + ": not a string: " + r);
        return r.substr(1, r.size() - 2);
    }
    template <std::size_t N> std::array<float, N> fa(const std::string& key) {
        const auto t = tokens(key, N);
        std::array<float, N> out{};
        for (std::size_t i = 0; i < N; ++i) out[i] = parse_f32(t[i]);
        return out;
    }
    bool is_none(const std::string& key) { return raw(key) == "none"; }
    // Option<struct>: `some` / `none`.
    bool some(const std::string& key) {
        const std::string& r = raw(key);
        if (r == "some") return true;
        if (r == "none") return false;
        throw std::runtime_error(key + ": expected some/none, got '" + r + "'");
    }
    std::optional<float> opt_f32(const std::string& key) { return is_none(key) ? std::nullopt : std::optional(f32(key)); }
    std::optional<std::uint32_t> opt_u32(const std::string& key) {
        return is_none(key) ? std::nullopt : std::optional(u32(key));
    }
    std::optional<bool> opt_b(const std::string& key) { return is_none(key) ? std::nullopt : std::optional(b(key)); }
    template <std::size_t N> std::optional<std::array<float, N>> opt_fa(const std::string& key) {
        return is_none(key) ? std::nullopt : std::optional(fa<N>(key));
    }
    AttributeName name_words(const std::string& key) {
        const auto t = tokens(key, 5);
        AttributeName name{};
        for (std::size_t i = 0; i < 5; ++i) name.words[i] = parse_u32(t[i]);
        return name;
    }
};

// Recorded fields the reference actor never reads. skater_animation.rs
// publish_physical consumes only feedback.turning, feedback.crouching and
// feedback.pumping_acceleration of PhysicalFeedback; the C++ AnimationPhysical
// carries exactly those (host/include/skate3/anim/skater_animation.hpp).
const std::set<std::string, std::less<>> kUnconsumedByReference{
    "in.obs.feedback.ground_acceleration", "in.obs.feedback.bumped", "in.obs.feedback.conditioned_turn"};

// ------------------------------------------------------------------ inputs -> C++ actor

std::optional<std::pair<AttributeName, std::array<float, 2>>> named_pair(Table& t, const std::string& key) {
    if (t.is_none(key)) return std::nullopt;
    const auto tok = t.tokens(key, 7);
    AttributeName name{};
    for (std::size_t i = 0; i < 5; ++i) name.words[i] = parse_u32(tok[i]);
    return std::pair{name, std::array<float, 2>{parse_f32(tok[5]), parse_f32(tok[6])}};
}
std::optional<AttributeName> opt_name(Table& t, const std::string& key) {
    if (t.is_none(key)) return std::nullopt;
    return t.name_words(key);
}

motion::native::ScorePacket score_packet(Table& t, const std::string& p) {
    motion::native::ScorePacket s;
    s.handplant = named_pair(t, p + ".handplant");
    s.grab = named_pair(t, p + ".grab");
    s.trick_names.first = opt_name(t, p + ".trick_names.first");
    s.trick_names.second = opt_name(t, p + ".trick_names.second");
    s.name = t.opt_u32(p + ".name");
    s.flags = t.u32(p + ".flags");
    return s;
}

motion::stock::GameplayConditions gameplay(Table& t, const std::string& p) {
    motion::stock::GameplayConditions g;
    g.state = t.u32(p + ".state");
    g.wants_runout = t.b(p + ".wants_runout");
    g.physics_wiping = t.b(p + ".physics_wiping");
    g.body_flipping = t.b(p + ".body_flipping");
    g.wants_wipeout = t.b(p + ".wants_wipeout");
    g.bumped = t.b(p + ".bumped");
    g.grabbing_object = t.b(p + ".grabbing_object");
    g.retrieving_board = t.b(p + ".retrieving_board");
    g.dropping_board = t.b(p + ".dropping_board");
    g.in_biped_air = t.b(p + ".in_biped_air");
    g.hippy_hurdling = t.b(p + ".hippy_hurdling");
    g.handplant_flags = t.u32(p + ".handplant_flags");
    g.handplant_time = t.f32(p + ".handplant_time");
    g.handplant_thresholds = t.fa<3>(p + ".handplant_thresholds");
    g.footplant_active = t.b(p + ".footplant_active");
    g.footplant_duration = t.f32(p + ".footplant_duration");
    g.footplant_contact_time = t.f32(p + ".footplant_contact_time");
    g.time_to_skitch = t.f32(p + ".time_to_skitch");
    g.skitch_transition_time = t.f32(p + ".skitch_transition_time");
    g.time_to_land = t.f32(p + ".time_to_land");
    g.time_to_land_valid = t.b(p + ".time_to_land_valid");
    g.offboard_time_to_land = t.f32(p + ".offboard_time_to_land");
    g.offboard_air_scalar_92 = t.f32(p + ".offboard_air_scalar_92");
    g.offboard_air_translation = t.fa<4>(p + ".offboard_air_translation");
    g.offboard_landing_normal = t.fa<4>(p + ".offboard_landing_normal");
    g.offboard_committed_to_motion = t.b(p + ".offboard_committed_to_motion");
    g.offboard_obstacle_distance = t.f32(p + ".offboard_obstacle_distance");
    g.offboard_edge_distance = t.f32(p + ".offboard_edge_distance");
    g.offboard_trajectory_time = t.f32(p + ".offboard_trajectory_time");
    g.offboard_trajectory_valid = t.b(p + ".offboard_trajectory_valid");
    g.reached_apex = t.b(p + ".reached_apex");
    g.can_land_on_board = t.b(p + ".can_land_on_board");
    g.landing_turning = t.b(p + ".landing_turning");
    g.grind_contact = t.b(p + ".grind_contact");
    g.wheel_contact = t.b(p + ".wheel_contact");
    g.trucks_or_deck_contact = t.b(p + ".trucks_or_deck_contact");
    g.moving_object = t.b(p + ".moving_object");
    g.tricks_blocked_on_stairs = t.b(p + ".tricks_blocked_on_stairs");
    return g;
}

motion::ConditionInputs conditions(Table& t, const std::string& p) {
    motion::ConditionInputs c;
    if (t.some(p + ".speeds")) {
        c.speeds = motion::SpeedInputs{t.f32(p + ".speeds.speed"), t.f32(p + ".speeds.forward_speed"),
                                       t.f32(p + ".speeds.speed_and_slope")};
    }
    if (t.some(p + ".physical_state")) {
        motion::PhysicalStateInputs s;
        s.category = t.u32(p + ".physical_state.category");
        s.grinding = t.b(p + ".physical_state.grinding");
        s.grind_name = t.text(p + ".physical_state.grind_name");
        c.physical_state = s;
    }
    c.time_since_last_input = t.opt_f32(p + ".time_since_last_input");
    c.mirrored = t.opt_b(p + ".mirrored");
    c.riding_fakie = t.opt_b(p + ".riding_fakie");
    if (t.some(p + ".push_brake")) {
        motion::PushBrakeInputs b;
        b.ground_axis_y = t.f32(p + ".push_brake.ground_axis_y");
        b.skeleton_disables_push_brake = t.b(p + ".push_brake.skeleton_disables_push_brake");
        b.maximum_ground_angle_degrees = t.f32(p + ".push_brake.maximum_ground_angle_degrees");
        c.push_brake = b;
    }
    return c;
}

AnimationPhysical observations(Table& t) {
    const std::string p = "in.obs";
    AnimationPhysical o;
    o.conditions = conditions(t, p + ".conditions");
    auto& tu = o.feedback.turning;
    tu.field_32 = t.f32(p + ".feedback.turning.field_32");
    tu.field_36 = t.f32(p + ".feedback.turning.field_36");
    tu.field_52 = t.f32(p + ".feedback.turning.field_52");
    tu.field_56 = t.f32(p + ".feedback.turning.field_56");
    tu.field_60 = t.f32(p + ".feedback.turning.field_60");
    tu.body_168 = t.f32(p + ".feedback.turning.body_168");
    auto& cr = o.feedback.crouching;
    cr.body_84 = t.f32(p + ".feedback.crouching.body_84");
    cr.body_164 = t.f32(p + ".feedback.crouching.body_164");
    cr.body_188 = t.f32(p + ".feedback.crouching.body_188");
    cr.force_516 = t.f32(p + ".feedback.crouching.force_516");
    cr.ground_force_520 = t.f32(p + ".feedback.crouching.ground_force_520");
    cr.minimum_crouch_528 = t.f32(p + ".feedback.crouching.minimum_crouch_528");
    cr.deck_angle_532 = t.f32(p + ".feedback.crouching.deck_angle_532");
    cr.animation_height_72 = t.f32(p + ".feedback.crouching.animation_height_72");
    o.feedback.pumping_acceleration = t.f32(p + ".feedback.pumping_acceleration");
    o.body_tilt.lateral_tilt = t.f32(p + ".body_tilt.lateral_tilt");
    o.body_tilt.body_spin_speed = t.f32(p + ".body_tilt.body_spin_speed");
    o.body_tilt.filtered_category = t.u32(p + ".body_tilt.filtered_category");
    o.fakie.category = t.u32(p + ".fakie.category");
    o.fakie.grind_state = t.u32(p + ".fakie.grind_state");
    o.fakie.doing_trick = t.b(p + ".fakie.doing_trick");
    o.fakie.board_axis = t.fa<4>(p + ".fakie.board_axis");
    o.fakie.deck_velocity = t.fa<4>(p + ".fakie.deck_velocity");
    o.fakie.external_velocity = t.fa<4>(p + ".fakie.external_velocity");
    o.fakie.ground_projected_speed = t.f32(p + ".fakie.ground_projected_speed");
    const auto stance = t.tokens(p + ".physical_stance", 2);
    o.physical_stance = {parse_bool(stance[0]), parse_bool(stance[1])};
    o.foot_frame.left_foot = t.fa<4>(p + ".foot_frame.left_foot");
    o.foot_frame.right_foot = t.fa<4>(p + ".foot_frame.right_foot");
    o.foot_frame.deck_position = t.fa<4>(p + ".foot_frame.deck_position");
    o.foot_frame.deck_y = t.fa<4>(p + ".foot_frame.deck_y");
    o.foot_frame.deck_z = t.fa<4>(p + ".foot_frame.deck_z");
    o.foot_frame.skateboard_flipped = t.b(p + ".foot_frame.skateboard_flipped");
    o.board_present = t.b(p + ".board_present");
    o.physical_28_byte75 = t.b(p + ".physical_28_byte75");
    o.time_since_teleport = t.f32(p + ".time_since_teleport");
    return o;
}

// The host fields physics/animation_phase.rs writes before the actor runs.
void apply_hosts(Table& t, SkaterAnimation& s) {
    auto& m = s.motion;
    m.score_packet = score_packet(t, "in.motion.score_packet");
    m.manual_exit = t.opt_b("in.motion.manual_exit");
    m.deck_yaw_pitch = t.opt_fa<2>("in.motion.deck_yaw_pitch");
    m.offboard_cadence_phase = t.opt_f32("in.motion.offboard_cadence_phase");
    m.offboard_locomotion_state = t.opt_u32("in.motion.offboard_locomotion_state");
    m.ground_slope_type = t.opt_u32("in.motion.ground_slope_type");
    m.biped_ground_thin = t.opt_b("in.motion.biped_ground_thin");
    s.action.dropping_in = t.opt_b("in.action.dropping_in");

    std::string p = "in.motion.toggle_board_physical";
    m.toggle_board_physical.reset();
    if (t.some(p)) {
        motion::offboard::ToggleBoardPhysical v;
        v.grabbing_object = t.b(p + ".grabbing_object");
        v.holding_board = t.b(p + ".holding_board");
        v.free_board = t.b(p + ".free_board");
        v.retrieval_blocked = t.b(p + ".retrieval_blocked");
        v.retrieval_active = t.b(p + ".retrieval_active");
        v.yaw_radians = t.f32(p + ".yaw_radians");
        v.pitch_radians = t.f32(p + ".pitch_radians");
        m.toggle_board_physical = v;
    }
    p = "in.motion.runout_physical";
    m.runout_physical.reset();
    if (t.some(p)) {
        motion::offboard::RunoutObservation v;
        v.offboard_flag_331 = t.b(p + ".offboard_flag_331");
        v.offboard_velocity_128 = t.fa<4>(p + ".offboard_velocity_128");
        v.reckoning_velocity_16 = t.fa<4>(p + ".reckoning_velocity_16");
        v.reckoning_up_96 = t.fa<4>(p + ".reckoning_up_96");
        v.effective_root_forward = t.fa<4>(p + ".skeleton_vector_0");
        v.animation_mirrored = t.b(p + ".animation_mirrored");
        m.runout_physical = v;
    }
    p = "in.motion.wipeout_physical";
    m.wipeout_physical.reset();
    if (t.some(p)) {
        motion::wipeout::Physical v;
        v.over_599 = t.b(p + ".over_599");
        v.collision_time_144 = t.f32(p + ".collision_time_144");
        v.no_support_time_548 = t.f32(p + ".no_support_time_548");
        v.profile_148 = t.u32(p + ".profile_148");
        v.below_surface_82 = t.b(p + ".below_surface_82");
        v.orientation_y = t.opt_f32(p + ".orientation_y");
        v.hips_right_angle_496 = t.f32(p + ".hips_right_angle_496");
        v.hips_up_angle_500 = t.f32(p + ".hips_up_angle_500");
        m.wipeout_physical = v;
    }
    p = "in.motion.landing_physical";
    m.landing_physical.reset();
    if (t.some(p)) {
        motion::landing::Physical v;
        v.height = t.f32(p + ".height");
        v.spin = t.f32(p + ".spin");
        v.kind = t.u32(p + ".kind");
        v.last_good_landing_velocity = t.f32(p + ".last_good_landing_velocity");
        m.landing_physical = v;
    }
    p = "in.motion.prelanding_physical";
    m.prelanding_physical.reset();
    if (t.some(p)) {
        motion::air::PrelandingPhysical v;
        v.air_444 = t.b(p + ".air_444");
        v.air_normal_144_y = t.f32(p + ".air_normal_144_y");
        v.animation_16_x = t.f32(p + ".animation_16_x");
        v.com_velocity_y = t.f32(p + ".com_velocity_y");
        v.offboard_316 = t.b(p + ".offboard_316");
        v.offboard_319 = t.b(p + ".offboard_319");
        v.offboard_time_32 = t.f32(p + ".offboard_time_32");
        v.air_437 = t.b(p + ".air_437");
        v.air_normal_36 = t.f32(p + ".air_normal_36");
        v.air_remaining_184 = t.f32(p + ".air_remaining_184");
        v.animation_height_72 = t.f32(p + ".animation_height_72");
        m.prelanding_physical = v;
    }
    p = "in.motion.air_leg_physical";
    m.air_leg_physical.reset();
    if (t.some(p)) {
        motion::air::AirLegPhysical v;
        v.com_velocity = t.fa<4>(p + ".com_velocity");
        v.com_position = t.fa<4>(p + ".com_position");
        v.system_up = t.fa<4>(p + ".system_up");
        v.right_toe = t.fa<4>(p + ".right_toe");
        v.left_toe = t.fa<4>(p + ".left_toe");
        v.animation_height = t.f32(p + ".animation_height");
        v.offboard_316 = t.b(p + ".offboard_316");
        v.remaining_air_time = t.f32(p + ".remaining_air_time");
        m.air_leg_physical = v;
    }
    p = "in.action.physical_conditions";
    s.action.physical_conditions.reset();
    if (t.some(p)) {
        action::PhysicalConditions v;
        v.requests_dismount = t.b(p + ".requests_dismount");
        v.state = t.u32(p + ".state");
        s.action.physical_conditions = v;
    }
    m.gameplay_conditions.reset();
    if (t.some("in.motion.gameplay_conditions")) m.gameplay_conditions = gameplay(t, "in.motion.gameplay_conditions");
    s.action.gameplay_conditions.reset();
    if (t.some("in.action.gameplay_conditions"))
        s.action.gameplay_conditions = gameplay(t, "in.action.gameplay_conditions");
    p = "in.motion.native_physical";
    m.native_physical.reset();
    if (t.some(p)) {
        motion::native::Physical v;
        v.centre_of_mass_velocity = t.fa<4>(p + ".centre_of_mass_velocity");
        v.system_up = t.fa<4>(p + ".system_up");
        v.board_reckoning_z = t.fa<4>(p + ".board_reckoning_z");
        const auto r = t.fa<16>(p + ".board_reckoning");
        for (std::size_t c = 0; c < 4; ++c)
            for (std::size_t i = 0; i < 4; ++i) v.board_reckoning[c][i] = r[c * 4 + i];
        m.native_physical = v;
    }
    m.bump_acceleration = t.opt_fa<4>("in.motion.bump_acceleration");
    p = "in.motion.gesture_physical";
    m.gesture_physical.reset();
    if (t.some(p)) {
        motion::native::GesturePhysical v;
        v.ground321 = t.b(p + ".ground321");
        v.state_offboard75 = t.b(p + ".state_offboard75");
        if (!t.is_none(p + ".selections")) {
            const auto sel = t.tokens(p + ".selections", 4);
            v.selections = std::array<std::uint32_t, 4>{parse_u32(sel[0]), parse_u32(sel[1]), parse_u32(sel[2]),
                                                        parse_u32(sel[3])};
        }
        v.suppress_up = t.b(p + ".suppress_up");
        v.force_brake_bypass = t.b(p + ".force_brake_bypass");
        m.gesture_physical = v;
    }
    p = "in.motion.shove_physical";
    m.shove_physical.reset();
    if (t.some(p)) {
        motion::hand::ShovePhysical v;
        v.interaction_trigger = t.b(p + ".interaction_trigger");
        v.direction = t.fa<4>(p + ".direction");
        v.in_biped_category = t.b(p + ".in_biped_category");
        v.board_on_ground = t.b(p + ".board_on_ground");
        v.animation_height = t.f32(p + ".animation_height");
        m.shove_physical = v;
    }
    p = "in.motion.grind_physical";
    m.grind_physical.reset();
    if (t.some(p)) {
        motion::grind::Physical v;
        v.grinding = t.b(p + ".grinding");
        v.grind_name = t.name_words(p + ".grind_name");
        v.ground_axis = t.fa<3>(p + ".ground_axis");
        v.board_axis = t.fa<3>(p + ".board_axis");
        v.ground_flag_273 = t.b(p + ".ground_flag_273");
        v.animation_mirrored = t.b(p + ".animation_mirrored");
        v.height = t.f32(p + ".height");
        v.crouch = t.f32(p + ".crouch");
        v.twist = t.f32(p + ".twist");
        m.grind_physical = v;
    }
    p = "in.motion.grind_conditions";
    m.grind_conditions.reset();
    if (t.some(p)) {
        motion::grind::conditions::Physical v;
        v.filtered_grinding_80 = t.b(p + ".filtered_grinding_80");
        v.blunting_136 = t.u32(p + ".blunting_136");
        v.approach_268 = t.u32(p + ".approach_268");
        v.trick_out_240 = t.u32(p + ".trick_out_240");
        v.air_grind_443 = t.b(p + ".air_grind_443");
        v.air_time_184 = t.f32(p + ".air_time_184");
        v.dropping_in_324 = t.b(p + ".dropping_in_324");
        m.grind_conditions = v;
    }
    p = "in.motion.riding_conditions";
    m.riding_conditions.reset();
    if (t.some(p)) {
        motion::riding::RidingConditionInputs v;
        v.com_velocity = t.fa<4>(p + ".com_velocity");
        v.skeleton_x = t.fa<4>(p + ".skeleton_x");
        v.skeleton_z = t.fa<4>(p + ".skeleton_z");
        v.skate_up_y = t.f32(p + ".skate_up_y");
        v.surface_up_y = t.f32(p + ".surface_up_y");
        m.riding_conditions = v;
    }
}

// Six recorded key words -> a name the C++ map re-encodes to the same key: the
// informational name column first (stock graph text), else the base-38
// decoding of all six words. Fails loudly when neither reproduces the key.
std::string key_name(const std::string& words_text, const std::string& hint, std::array<std::uint32_t, 6>& key) {
    const auto parts = [&] {
        std::vector<std::string> out;
        std::stringstream in(words_text);
        for (std::string w; std::getline(in, w, '.');) out.push_back(w);
        return out;
    }();
    if (parts.size() != 6) throw std::runtime_error("bad intent key " + words_text);
    for (std::size_t i = 0; i < 6; ++i) key[i] = parse_u32(parts[i], 16);
    if (!hint.empty() && input::intent_key(hint) == key) return hint;
    std::string text = decode_words(std::span(key).first(5));
    if (key[5] != 0) text += decode_words(std::span(key).subspan(5, 1));
    if (input::intent_key(text) == key) return text;
    throw std::runtime_error("cannot reconstruct intent name for key " + words_text);
}

input::IntentMap action_intents(Table& t) {
    input::IntentMap map;
    const auto count = t.u32("in.ai");
    const auto& entries = t.maps["in.ai"];
    if (entries.size() != count) throw std::runtime_error("in.ai count " + std::to_string(count) + " vs entries");
    for (const auto& [words, rest] : entries) {
        const auto tok = split(rest);
        if (tok.empty()) throw std::runtime_error("in.ai entry without value");
        std::array<std::uint32_t, 6> key{};
        const std::string name = key_name(words, tok.size() > 1 ? tok[1] : std::string(), key);
        map.insert(name, parse_f32(tok[0]));
    }
    return map;
}

// ------------------------------------------------------------------ C++ actor -> output records

struct Outputs {
    std::map<std::string, std::string, std::less<>> scalars;
    std::map<std::string, std::vector<std::string>, std::less<>> lists;
    std::map<std::string, std::map<std::string, std::string>, std::less<>> maps;
};

std::string state_path(const graph::LoadedGraph& graph, std::optional<std::size_t> current) {
    std::vector<std::size_t> path;
    for (auto s = current; s; s = graph.binding.states[*s].parent) path.push_back(*s);
    if (path.empty()) return "-";
    std::string out;
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        if (!out.empty()) out += '/';
        out += graph.binding.states[*it].name;
    }
    return out;
}

void controller(Outputs& o, const std::string& key, const graph::LoadedGraph& graph, const graph::Controller& c) {
    o.scalars[key + ".state"] = state_path(graph, c.frame.current);
    o.scalars[key + ".last"] = state_path(graph, c.frame.last);
    std::string active = dec(c.active.size());
    for (const auto& a : c.active) active += " " + dec(a.behavior) + ":" + dec(a.instance);
    o.scalars[key + ".active"] = active;
    std::vector<std::size_t> path;
    for (auto s = c.frame.current; s; s = graph.binding.states[*s].parent) path.push_back(*s);
    std::string times = dec(path.size());
    for (auto it = path.rbegin(); it != path.rend(); ++it) {
        const auto& v = c.frame.state_times[*it];
        times += " " + (v ? hexf(*v) : std::string("none"));
    }
    o.scalars[key + ".times"] = times;
}

template <class Map> void intents(Outputs& o, const std::string& key, const Map& map) {
    o.scalars[key] = dec(map.size());
    auto& entries = o.maps[key];
    for (const auto& [k, v] : map.values()) {
        std::string words;
        for (std::size_t i = 0; i < k.size(); ++i) words += (i ? "." : "") + hex32(k[i]);
        entries[words] = hexf(v);
    }
}

std::string words_hex(const AttributeName& name) {
    std::string out;
    for (std::size_t i = 0; i < name.words.size(); ++i) out += (i ? " " : "") + hex32(name.words[i]);
    return out;
}
std::string words_dec(const AttributeName& name) {
    std::string out;
    for (std::size_t i = 0; i < name.words.size(); ++i) out += (i ? " " : "") + dec(name.words[i]);
    return out;
}

std::string attribute_row(std::size_t index, const AnimationAttribute& a) {
    std::string row = dec(index) + " " + words_hex(a.name) + " " + dec(a.status) + " " + dec(a.kind) + " " +
                      std::to_string(a.sequence_id) + " " + hexf(a.begin_time) + " " + hexf(a.end_time);
    for (const auto& lane : a.payload) row += " " + (lane ? hex32(*lane) : std::string("none"));
    return row + " " + decode_name(a.name);
}

std::string command_row(const PoseCommand& c) {
    switch (c.kind) {
    case PoseCommand::Kind::Clip:
        return "clip " + c.name + " " + hexf(c.previous_time) + " " + hexf(c.time) + " " + dec(c.loops);
    case PoseCommand::Kind::Blend: return "blend " + hexf(c.weight);
    case PoseCommand::Kind::WeightedBlend: {
        std::string row = "wblend " + dec(c.weights.size());
        for (const float w : c.weights) row += " " + hexf(w);
        return row;
    }
    case PoseCommand::Kind::ChannelBlend: return "cblend " + hexf(c.weight) + " " + bit(c.flag);
    case PoseCommand::Kind::Pose: return "pose " + c.name;
    case PoseCommand::Kind::Add: return "add " + bit(c.flag);
    case PoseCommand::Kind::Mirror: return "mirror " + dec(c.trajectory_mode);
    }
    return "?";
}

std::string named_pair_text(const std::optional<std::pair<AttributeName, std::array<float, 2>>>& v) {
    if (!v) return "none";
    return words_dec(v->first) + " " + hexf(v->second[0]) + " " + hexf(v->second[1]);
}

Outputs outputs(const SkaterAnimation& s, const StockGraphs& graphs, const AdditionalResetFields& reset) {
    Outputs o;
    controller(o, "out.ag", graphs.action, s.action_controller);
    controller(o, "out.mg", graphs.motion, s.motion_controller);
    const auto& anim = s.motion.animation;
    o.scalars["out.mg.current_name"] = anim.current_name().value_or("none");
    intents(o, "out.mg.intents", anim.motion_intents);
    intents(o, "out.mg.filtered_intents", anim.filtered_intents);
    intents(o, "out.ag.intents", s.action.action_intents);
    o.scalars["out.mattr"] = dec(anim.motion_attributes.size());
    auto& mattr = o.lists["out.mattr"];
    for (std::size_t i = 0; i < anim.motion_attributes.size(); ++i) {
        const auto& a = anim.motion_attributes[i];
        mattr.push_back(dec(i) + " " + words_hex(a.name) + " " + hexf(a.value) + " " + decode_name(a.name));
    }
    o.scalars["out.tattr"] = dec(anim.tree_attributes().size());
    for (std::size_t i = 0; i < anim.tree_attributes().size(); ++i)
        o.lists["out.tattr"].push_back(attribute_row(i, anim.tree_attributes()[i]));
    const auto packet_attributes = s.attributes.entries();
    o.scalars["out.pattr"] = dec(packet_attributes.size());
    o.lists["out.pattr"];
    for (std::size_t i = 0; i < packet_attributes.size(); ++i)
        o.lists["out.pattr"].push_back(attribute_row(i, packet_attributes[i]));
    o.scalars["out.cmd"] = dec(s.pose_commands.size());
    o.lists["out.cmd"];
    for (const auto& c : s.pose_commands) o.lists["out.cmd"].push_back(command_row(c));
    o.scalars["out.pose"] = dec(s.pose.size());
    auto& pose = o.lists["out.pose"];
    for (std::size_t i = 0; i < s.pose.size(); ++i) {
        std::string row = dec(i);
        for (const auto& lane : {s.pose[i].scale, s.pose[i].rotation, s.pose[i].translation})
            for (const float v : lane) row += " " + hexf(v);
        pose.push_back(row);
    }
    const auto& p = s.packet;
    o.scalars["out.packet.flags"] = hex32(p.flags);
    o.scalars["out.packet.board_flipped"] = bit(p.board_flipped);
    o.scalars["out.packet.mirrored"] = bit(p.mirrored);
    o.scalars["out.packet.riding_switch"] = bit(p.riding_switch);
    o.scalars["out.packet.riding_fakie"] = bit(p.riding_fakie);
    o.scalars["out.packet.weight_forwards"] = bit(p.weight_forwards);
    o.scalars["out.packet.regular_stance"] = bit(p.regular_stance);
    o.scalars["out.packet.air_dismount_revert_frames"] = std::to_string(p.air_dismount_revert_frames);
    o.scalars["out.packet.timestep"] = hexf(p.timestep);
    o.scalars["out.packet.foot_surface_ids"] = dec(p.foot_surface_ids[0]) + " " + dec(p.foot_surface_ids[1]);
    o.scalars["out.anim.flags"] = hex32(s.state.flags);
    o.scalars["out.anim.phase"] = hexf(s.state.phase);
    o.scalars["out.anim.natural_stance"] = std::to_string(s.state.publication.natural_stance);
    o.scalars["out.anim.relative_stance"] = std::to_string(s.state.publication.relative_stance);
    o.scalars["out.anim.air_dismount_revert_frames"] = std::to_string(s.state.publication.air_dismount_revert_frames);
    o.scalars["out.anim.signal"] = s.state.publication.signal
                                       ? hex32(s.state.publication.signal->name_hash) + " " +
                                             dec(s.state.publication.signal->active)
                                       : "none";
    o.scalars["out.anim.requested_stance"] = dec(anim.requested_stance);
    o.scalars["out.reset"] = hexf(reset.compression) + " " + hexf(reset.foot_ik_influence[0]) + " " +
                             hexf(reset.foot_ik_influence[1]) + " " + bit(reset.next_step_position_valid) + " " +
                             bit(reset.actor_flag_1904_bit23) + " " + bit(reset.actor_flag_1908_bit2) + " " +
                             bit(reset.external_impulse_active) + " " + bit(reset.external_physics_input_active) + " " +
                             bit(reset.externally_controlled) + " " + bit(reset.prevent_manual_respawn) + " " +
                             dec(reset.ignore_respawn_reset_button) + " " + bit(reset.force_braking) + " " +
                             hexf(reset.truck_tightness) + " " + hexf(reset.wheel_hardness);
    std::string aux;
    for (const auto& v : reset.auxiliary_vectors)
        for (const float x : v) aux += (aux.empty() ? "" : " ") + hexf(x);
    o.scalars["out.reset.aux"] = aux;
    o.scalars["out.reset.requested_physics_mode"] = dec(reset.requested_physics_mode);
    const auto& sp = s.motion.score_packet;
    o.scalars["out.motion.score_packet.handplant"] = named_pair_text(sp.handplant);
    o.scalars["out.motion.score_packet.grab"] = named_pair_text(sp.grab);
    o.scalars["out.motion.score_packet.trick_names.first"] =
        sp.trick_names.first ? words_dec(*sp.trick_names.first) : "none";
    o.scalars["out.motion.score_packet.trick_names.second"] =
        sp.trick_names.second ? words_dec(*sp.trick_names.second) : "none";
    o.scalars["out.motion.score_packet.name"] = sp.name ? dec(*sp.name) : "none";
    o.scalars["out.motion.score_packet.flags"] = dec(sp.flags);
    const auto& force = s.motion.riding.force_mode;
    using motion::riding::ForceMode;
    o.scalars["out.motion.force_mode"] = !force ? "none"
                                         : *force == ForceMode::AnimationData ? "AnimationData"
                                         : *force == ForceMode::PhysicsBoard  ? "PhysicsBoard"
                                                                              : "AnimationBoard";
    const auto& f = s.motion.flags;
    o.scalars["out.motion.flags.anticipating"] = bit(f.anticipating);
    o.scalars["out.motion.flags.landing"] = bit(f.landing);
    o.scalars["out.motion.flags.manualing"] = bit(f.manualing);
    o.scalars["out.motion.flags.doing_trick"] = bit(f.doing_trick);
    o.scalars["out.motion.flags.tricks_allowed"] = bit(f.tricks_allowed);
    return o;
}

std::string play_text(const PlaybackRequest& r) {
    const auto& t = r.transition;
    return "play " + r.animation + " " + hexf(r.speed) + " " + hexf(r.start_time) + " " + dec(t.kind) + " " +
           hexf(t.seconds) + " " + dec(t.under) + " " + dec(t.matching) + " " + bit(t.use_channels_from_weights);
}

// ------------------------------------------------------------------ comparison

struct Mismatch {
    std::string key, expected, actual, context;
};

std::vector<Mismatch> compare(Table& expected, const Outputs& actual, const std::vector<std::string>& expected_events,
                              const std::vector<std::string>& actual_events) {
    std::vector<Mismatch> out;
    std::set<std::string, std::less<>> keys;
    for (const auto& [k, v] : expected.scalars) keys.insert(k);
    for (const auto& [k, v] : actual.scalars) keys.insert(k);
    for (const auto& k : keys) {
        const auto e = expected.scalars.find(k);
        const auto a = actual.scalars.find(k);
        const std::string ev = e == expected.scalars.end() ? "<absent>" : e->second;
        const std::string av = a == actual.scalars.end() ? "<absent>" : a->second;
        if (ev != av) out.push_back({k, ev, av, {}});
    }
    for (const auto& group : kListGroups) {
        const auto& e = expected.lists[group];
        const auto found = actual.lists.find(group);
        const std::vector<std::string> empty;
        const auto& a = found == actual.lists.end() ? empty : found->second;
        const std::size_t n = std::max(e.size(), a.size());
        for (std::size_t i = 0; i < n; ++i) {
            const std::string ev = i < e.size() ? e[i] : "<absent>";
            const std::string av = i < a.size() ? a[i] : "<absent>";
            if (ev != av) {
                std::string context;
                for (std::size_t j = i >= 2 ? i - 2 : 0; j < std::min(n, i + 3); ++j)
                    context += "      [" + std::to_string(j) + "] expected " + (j < e.size() ? e[j] : "<absent>") +
                               "\n      [" + std::to_string(j) + "] actual   " + (j < a.size() ? a[j] : "<absent>") + "\n";
                out.push_back({group + ".e[" + std::to_string(i) + "]", ev, av, context});
                break;
            }
        }
    }
    for (const std::string map : {"out.mg.intents", "out.mg.filtered_intents", "out.ag.intents"}) {
        const auto& e = expected.maps[map];
        const auto found = actual.maps.find(map);
        const std::map<std::string, std::string> empty;
        const auto& a = found == actual.maps.end() ? empty : found->second;
        std::set<std::string> words;
        for (const auto& [k, v] : e) words.insert(k);
        for (const auto& [k, v] : a) words.insert(k);
        for (const auto& w : words) {
            const auto ei = e.find(w);
            const auto ai = a.find(w);
            const std::string ev = ei == e.end() ? "<absent>" : ei->second;
            const std::string evalue = ei == e.end() ? "<absent>" : split(ei->second)[0];
            const std::string av = ai == a.end() ? "<absent>" : ai->second;
            if (evalue != av) out.push_back({map + ".k." + w, ev, av, {}});
        }
    }
    if (expected_events != actual_events) {
        std::string ev, av;
        for (const auto& e : expected_events) ev += "\n      " + e;
        for (const auto& a : actual_events) av += "\n      " + a;
        out.push_back({"oev (play requests)", ev, av, {}});
    }
    return out;
}

// ------------------------------------------------------------------ one scenario file

struct Shared {
    const StockGraphs& graphs;
    const StockCollections& collections;
    std::shared_ptr<const StockAnimation> source;
    const motion::MotionSettings& settings;
};

struct Result {
    std::string name;
    std::uint64_t ticks{};
    std::uint64_t identical_ticks{};
    bool identical{};
    std::string failure;
    // Set when the scenario ended at the one accepted, documented TU3 deviation.
    std::string deviation;
};

// The only accepted reference/C++ difference: the reference fails when
// PlayAnimation requests the stock-absent clip B_NOCOMPLY_L_G, while the C++
// follows TU3's VERIFIED missing-animation rule (GetAnimTree 82B980A0 returns
// null, Play 82D18488 returns false, PlayAnimation Begin 82BB560C..5660 plays
// KeepDefaultAnim at speed 1.0; research/ANIMATION_GRAPH.md). On that tick the
// C++ must not fail, both controllers must equal the reference (state, last,
// active behaviours, state times), the Play requests must be the reference's
// followed by exactly one KeepDefaultAnim request at speed 1.0, and the current
// tree must be KeepDefaultAnim. Comparison of the scenario stops after it.
constexpr std::string_view kMissingNoComplyClip = "Missing animation B_NOCOMPLY_L_G in OnBoard.abin";

std::optional<std::string> missing_clip_deviation(const std::string& expected_error, const Outputs& actual,
                                                  Table& expected, const std::vector<std::string>& expected_events,
                                                  const std::vector<std::string>& actual_events,
                                                  const SkaterAnimation& s) {
    if (expected_error.find(kMissingNoComplyClip) == std::string::npos) return "not the documented missing-clip error";
    for (const std::string key : {"out.ag.state", "out.ag.last", "out.ag.active", "out.ag.times", "out.mg.state",
                                  "out.mg.last", "out.mg.active", "out.mg.times"}) {
        const auto a = actual.scalars.find(key);
        const std::string av = a == actual.scalars.end() ? "<absent>" : a->second;
        if (expected.scalars[key] != av) return key + " expected " + expected.scalars[key] + " actual " + av;
    }
    if (actual_events.size() != expected_events.size() + 1 ||
        !std::equal(expected_events.begin(), expected_events.end(), actual_events.begin()) ||
        !actual_events.back().starts_with("play KeepDefaultAnim 3f800000 00000000 1 "))
        return "Play requests are not the reference's plus one KeepDefaultAnim at speed 1.0";
    if (s.motion.animation.current_name() != std::optional<std::string>("KeepDefaultAnim"))
        return "current tree is " + s.motion.animation.current_name().value_or("none") + ", not KeepDefaultAnim";
    return std::nullopt;
}

Result replay(const std::filesystem::path& file, const Shared& shared, bool keep_going, bool tu3,
              std::map<std::string, std::uint64_t>& divergence) {
    Result result;
    result.name = file.stem().stem().string();
    std::ifstream in(file, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + file.string());
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
    }
    std::size_t at = 0;
    if (lines.empty() || lines[0] != "SK3GRAPHPARITY 1") throw std::runtime_error("not a graph parity recording");
    std::map<std::string, std::string> init;
    for (; at < lines.size() && !lines[at].starts_with("TICK "); ++at) {
        const auto t = split(lines[at]);
        if (!t.empty() && t[0] == "INIT")
            for (std::size_t i = 1; i + 1 < t.size(); i += 2) init[t[i]] = t[i + 1];
    }
    if (init["pro_skater"] != "\"\"" || init["authored_replacements"] != "none" || init["initial_pose"] != "RIG_TPOSE")
        throw std::runtime_error("unsupported INIT (pro_skater/authored_replacements/initial_pose)");

    SkaterAnimation s(shared.source, shared.graphs, shared.collections, shared.settings, "",
                      tu3 ? KeySampling::VbrBlockBoundary : KeySampling::Decoded,
                      tu3 ? graph::ControllerSemantics::Tu3Generated : graph::ControllerSemantics::Reference,
                      tu3 ? CommandEncoding::Deferred : CommandEncoding::Immediate);
    // The reference play() has no transition-node pool (TransitionNodes, playback.hpp).
    s.motion.animation.transition_nodes = tu3 ? TransitionNodes::Tu3Pool : TransitionNodes::Unbounded;
    s.evaluate_initial_pose();
    if (hex32(s.state.flags) != init["flags"] || std::to_string(s.state.publication.natural_stance) != init["natural_stance"] ||
        std::to_string(s.state.publication.relative_stance) != init["relative_stance"] || hexf(s.state.phase) != init["phase"] ||
        dec(s.pose.size()) != init["bones"])
        throw std::runtime_error("initial actor state differs from the recording INIT lines");
    std::vector<std::string> played;
    s.motion.animation.play_observer = [&](const PlaybackRequest& r) { played.push_back(play_text(r)); };

    Table in_table, out_table;
    std::vector<std::string> mismatches;
    while (at < lines.size()) {
        const auto header = split(lines[at]);
        if (header.size() != 2 || header[0] != "TICK") throw std::runtime_error("expected TICK at line " + std::to_string(at + 1));
        const std::uint64_t tick = parse_u32(header[1]);
        ++at;
        std::vector<std::string> events, expected_events;
        std::optional<std::string> expected_error;
        bool expected_ok = false;
        for (; at < lines.size() && !lines[at].starts_with("OUT "); ++at) {
            if (lines[at].starts_with("ev ")) events.push_back(lines[at].substr(3));
            else in_table.apply(lines[at]);
        }
        if (at == lines.size()) throw std::runtime_error("tick " + std::to_string(tick) + " has no OUT section");
        ++at;
        for (; at < lines.size() && !lines[at].starts_with("TICK "); ++at) {
            const std::string& line = lines[at];
            if (line.starts_with("oev ")) expected_events.push_back(line.substr(4));
            else if (line == "out.ok 1") expected_ok = true;
            else if (line.starts_with("out.err ")) expected_error = line.substr(8);
            else out_table.apply(line);
        }
        if (in_table.u32("in.anim_tick") != s.ticks)
            throw std::runtime_error("in.anim_tick differs from the actor tick count at tick " + std::to_string(tick));

        // External events, in order (FORMAT.md "Per-tick replay procedure").
        std::vector<std::pair<std::string, float>> injected;
        for (const auto& event : events) {
            const auto t = split(event);
            if (t.size() == 3 && t[0] == "mg_intent_inject") {
                // Actor-level scripted: MG intent inserted after the AG->MG
                // handover, before the MotionGraph update (no TU3 producer).
                injected.emplace_back(t[1], parse_f32(t[2]));
            } else if (t.size() == 3 && t[0] == "set_customisation") {
                s.set_customisation(parse_u32(t[1]), parse_u32(t[2]));
            } else if (t.size() == 2 && t[0] == "pro_skater") {
                s.motion.playback_context.pro_skater = encode_name(t[1]);
            } else if (t.size() == 2 && t[0] == "force_mode_take") {
                // frame.rs consumes the previous tick's ForcePhysics request.
                s.motion.riding.force_mode.reset();
            } else if (t.size() == 2 && t[0] == "request_checkpoint_stance") {
                s.request_checkpoint_stance(parse_u32(t[1]));
            } else if (t.size() == 2 && t[0] == "restore_foot_forward") {
                s.request_checkpoint_stance(parse_u32(t[1]));
            } else {
                throw std::runtime_error("unhandled recorded event '" + event + "'");
            }
        }
        apply_hosts(in_table, s);
        const AnimationPhysical physical = observations(in_table);
        const input::IntentMap intents = action_intents(in_table);
        const float dt = in_table.f32("in.dt");

        AdditionalResetFields reset{}; // AnimationPhaseOutput::new storage; reset writes every field
        reset.requested_physics_mode = 1;
        played.clear();
        if (!injected.empty())
            s.motion.after_action_graph_handover = [injected](motion::MotionHost& host) {
                for (const auto& [name, value] : injected) host.animation.motion_intents.insert(name, value);
            };
        std::optional<std::string> actual_error;
        try {
            s.advance(shared.graphs, dt, intents, physical, reset);
        } catch (const std::exception& error) {
            actual_error = error.what();
        }
        s.motion.after_action_graph_handover = nullptr;
        ++result.ticks;
        const bool documented_missing_clip =
            expected_error && expected_error->find(kMissingNoComplyClip) != std::string::npos;
        if (tu3) {
            // Robustness of the game configuration on the recorded inputs; the
            // missing NoComply clip is not an error under the TU3 rule.
            if (actual_error && (!expected_error || documented_missing_clip)) {
                mismatches.push_back("  tick " + std::to_string(tick) + " TU3 configuration failed: " + *actual_error + "\n");
                break;
            }
            bool finite = true;
            for (const auto& bone : s.pose)
                for (const auto& lane : {bone.scale, bone.rotation, bone.translation})
                    for (const float v : lane) finite = finite && std::isfinite(v);
            if (!finite) {
                mismatches.push_back("  tick " + std::to_string(tick) + " TU3 configuration produced a non-finite pose\n");
                break;
            }
            if (actual_error || expected_error || !expected_ok) continue;
            const auto differing = compare(out_table, outputs(s, shared.graphs, reset), expected_events, played);
            if (differing.empty()) {
                ++result.identical_ticks;
            } else {
                // Every differing output group, once per tick.
                std::set<std::string> groups;
                for (const auto& m : differing) {
                    std::string key = m.key;
                    key = key.substr(0, key.find_first_of("[ "));
                    if (key.ends_with(".e")) key.resize(key.size() - 2);
                    groups.insert(key);
                }
                for (const auto& g : groups) ++divergence[g];
            }
            continue;
        }
        std::vector<Mismatch> found;
        if (documented_missing_clip && !actual_error) {
            const auto refused = missing_clip_deviation(*expected_error, outputs(s, shared.graphs, reset), out_table,
                                                        expected_events, played, s);
            if (!refused) {
                result.deviation = "tick " + std::to_string(tick) + " " + state_path(shared.graphs.motion,
                                   s.motion_controller.frame.current) + ": reference error '" + *expected_error +
                                   "', C++ (TU3 rule) played KeepDefaultAnim; comparison stopped";
                break;
            }
            found.push_back({"documented missing-clip deviation", *expected_error, *refused, {}});
        } else if (expected_error || actual_error || !expected_ok) {
            found.push_back({"out.ok/out.err", expected_error.value_or(expected_ok ? "ok" : "<no result>"),
                             actual_error.value_or("ok"), {}});
        } else {
            found = compare(out_table, outputs(s, shared.graphs, reset), expected_events, played);
        }
        if (found.empty()) {
            ++result.identical_ticks;
        } else {
            for (const auto& m : found) {
                if (mismatches.size() >= (keep_going ? 20u : 1u)) break;
                std::string text = "  tick " + std::to_string(tick) + " key " + m.key + "\n    expected " + m.expected +
                                   "\n    actual   " + m.actual + "\n";
                if (!m.context.empty()) text += m.context;
                if (mismatches.empty()) {
                    text += "    context: mg.state expected " + out_table.scalars["out.mg.state"] + "\n" +
                            "             mg.state actual   " + state_path(shared.graphs.motion, s.motion_controller.frame.current) +
                            "\n             current_name expected " + out_table.scalars["out.mg.current_name"] +
                            " actual " + s.motion.animation.current_name().value_or("none") +
                            "\n             ag.state expected " + out_table.scalars["out.ag.state"] +
                            "\n             ag.state actual   " + state_path(shared.graphs.action, s.action_controller.frame.current) +
                            "\n             mismatching keys this tick: " + std::to_string(found.size()) + "\n";
                }
                mismatches.push_back(text);
            }
            if (!keep_going || actual_error) break;
        }
    }
    // Every recorded input must have been consumed by the C++ side at least once.
    std::vector<std::string> unconsumed;
    for (const auto& [key, value] : in_table.scalars)
        if (!in_table.consumed.contains(key) && !kUnconsumedByReference.contains(key)) unconsumed.push_back(key);
    if (!unconsumed.empty()) {
        std::string text = "  recorded inputs without a C++ counterpart:";
        for (const auto& k : unconsumed) text += " " + k;
        mismatches.push_back(text + "\n");
    }
    result.identical = mismatches.empty();
    for (const auto& m : mismatches) result.failure += m;
    return result;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) {
        std::printf("usage: %s ASSET_ROOT GAME_DATA_DIR RECORDINGS_DIR [--only NAME[,NAME...]] [--exact] [--keep-going] [--tu3]\n",
                    argv[0]);
        return 2;
    }
    const std::filesystem::path root = argv[1], game_data = argv[2], recordings = argv[3];
    std::vector<std::string> only;
    bool exact = false, keep_going = false, tu3 = false;
    for (int i = 4; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--only" && i + 1 < argc) {
            std::stringstream list(argv[++i]);
            for (std::string name; std::getline(list, name, ',');) only.push_back(name);
        } else if (arg == "--exact") {
            exact = true;
        } else if (arg == "--keep-going") {
            keep_going = true;
        } else if (arg == "--tu3") {
            tu3 = true;
        } else {
            std::printf("unknown argument %s\n", arg.c_str());
            return 2;
        }
    }
    if (!std::filesystem::exists(root / "private/stock/data/anim/OnBoard.abin") ||
        !std::filesystem::exists(game_data / "big/db.big") || !std::filesystem::is_directory(recordings)) {
        std::printf("graph parity replay skipped: stock banks, db.big or %s absent\n", recordings.string().c_str());
        return 0;
    }
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(recordings)) {
        const auto name = entry.path().filename().string();
        if (!name.ends_with(".rec.txt")) continue;
        const std::string stem = name.substr(0, name.size() - 8);
        if (!only.empty() && std::none_of(only.begin(), only.end(), [&](const std::string& o) {
                return exact ? stem == o : stem.find(o) != std::string::npos;
            }))
            continue;
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        std::printf("graph parity replay skipped: no matching recordings in %s\n", recordings.string().c_str());
        return 0;
    }
    try {
        const auto start = std::chrono::steady_clock::now();
        const auto collections = StockCollections::load(game_data / "big" / "db.big");
        const auto graphs = StockGraphs::load(root);
        const auto source = std::make_shared<const StockAnimation>(root);
        const auto settings = motion::load_motion_settings(collections, source->metadata());
        const Shared shared{graphs, collections, source, settings};
        std::size_t identical = 0, documented = 0;
        std::uint64_t ticks = 0, identical_ticks = 0;
        std::vector<std::string> failed;
        std::map<std::string, std::uint64_t> divergence;
        for (const auto& file : files) {
            Result r;
            try {
                r = replay(file, shared, keep_going, tu3, divergence);
            } catch (const std::exception& error) {
                r.name = file.filename().string();
                r.failure = std::string("  replay error: ") + error.what() + "\n";
            }
            ticks += r.ticks;
            identical_ticks += r.identical_ticks;
            if (r.identical && !r.deviation.empty()) {
                ++identical;
                ++documented;
                std::printf("IDENTICAL %s (%llu ticks; the last ends in the DOCUMENTED TU3 DEVIATION: %s)\n",
                            r.name.c_str(), static_cast<unsigned long long>(r.ticks), r.deviation.c_str());
            } else if (r.identical) {
                ++identical;
                std::printf("IDENTICAL %s (%llu ticks)\n", r.name.c_str(), static_cast<unsigned long long>(r.ticks));
            } else {
                failed.push_back(r.name);
                std::printf("MISMATCH  %s (%llu of %llu ticks identical before the first mismatch)\n%s", r.name.c_str(),
                            static_cast<unsigned long long>(r.identical_ticks), static_cast<unsigned long long>(r.ticks),
                            r.failure.c_str());
            }
            std::fflush(stdout);
        }
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (tu3) {
            std::printf("TU3 configuration (VBR sampling, Tu3Generated semantics, deferred command encoding, transition-node pool):%zu of %zu scenarios ran every tick without "
                        "diagnostics; %llu of %llu ticks equal the reference outputs (%.1f s)\n",
                        identical, files.size(), static_cast<unsigned long long>(identical_ticks),
                        static_cast<unsigned long long>(ticks), seconds);
            for (const auto& [key, count] : divergence)
                std::printf("  differing output %s: %llu ticks\n", key.c_str(), static_cast<unsigned long long>(count));
        } else {
            std::printf("graph parity replay: %zu of %zu scenarios identical (%zu ending in the documented missing-clip "
                        "deviation); %llu of %llu replayed ticks identical (%.1f s)\n",
                        identical, files.size(), documented, static_cast<unsigned long long>(identical_ticks),
                        static_cast<unsigned long long>(ticks), seconds);
        }
        return failed.empty() ? 0 : 1;
    } catch (const std::exception& error) {
        std::printf("FAIL %s\n", error.what());
        return 1;
    }
}
