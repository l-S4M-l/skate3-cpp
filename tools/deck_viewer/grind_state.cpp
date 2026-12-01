// TU3 grind physical states (skate-game); provenance and policy in grind_state.hpp.
#include "grind_state.hpp"
#include <bit>
#include <cmath>
#include <stdexcept>
#include <string>

namespace skate3::viewer::reference::grind {
namespace {
using namespace math;
constexpr float fb(std::uint32_t w) { return std::bit_cast<float>(w); }
[[noreturn]] void fail(const std::string& m) { throw std::runtime_error(m); }
V neg(const V& v) { return {-v[0], -v[1], -v[2], -v[3]}; }
bool slide_family(Family f) { return f == Family::Boardslide || f == Family::Darkslide; }
constexpr std::array<std::size_t, 4> kFeet{19, 15, 20, 16};
} // namespace

std::optional<Family> family_from_physical_state(std::uint32_t state) {
    switch (state) {
    case 400: return Family::Boardslide;
    case 401: return Family::FiftyFifty;
    case 402: return Family::Tipslide;
    case 403: return Family::FiveO;
    case 404: return Family::Backslash;
    case 405: return Family::Darkslide;
    default: return std::nullopt;
    }
}
const char* family_name(Family family) {
    switch (family) {
    case Family::FiftyFifty: return "50-50";
    case Family::Boardslide: return "boardslide";
    case Family::Tipslide: return "tipslide";
    case Family::FiveO: return "5-0";
    case Family::Backslash: return "backslash";
    case Family::Darkslide: return "darkslide";
    }
    return "?";
}

// ================================================================ output.rs
SideEffects fill_fields(Family family, const OutputState& state, const ManagerObservation& manager, GrindOutputFields& out) {
    const auto& geometry = manager.geometry;
    // fill(): the retained publication, then the family overrides.
    const bool is_ledge = geometry.kind_1464 == 2;
    out.direction_0 = state.direction;
    out.point_16 = geometry.point_1120;
    out.normal_32 = state.normal;
    out.across_48 = state.across;
    out.primitive_start_64 = geometry.primitive_start_1264;
    out.primitive_end_80 = geometry.primitive_end_1280;
    if (is_ledge) out.high_side_112 = geometry.high_side_1440;
    if (geometry.spline_guids_1296) out.spline_guids_224_232 = *geometry.spline_guids_1296;
    out.impact_speed_128 = geometry.impact_speed_1492;
    out.crouch_132 = state.crouch;
    out.words_136_140 = {static_cast<std::uint32_t>(family), state.substate};
    out.audio_surface_216 = manager.surface.audio_surface_1468;
    out.trick_out_240 = state.classification_104;
    out.leaving_317 = state.leaving ? 1 : 0;
    out.is_ledge_320 = is_ledge ? 1 : 0;
    out.curb_321 = (geometry.flags_1476 & 0x40000000u) != 0 ? 1 : 0;
    if (family == Family::Tipslide || family == Family::FiveO || family == Family::Backslash)
        out.flag_318 = (manager.control.flags_1516 & 0x20000000u) != 0 ? 1 : 0;
    if (family == Family::Tipslide) {
        out.dropping_in_324 = state.tipslide_97_98_99[0] ? 1 : 0;
        out.tipslide_325 = state.tipslide_97_98_99[1] ? 1 : 0;
        out.tipslide_326 = state.tipslide_97_98_99[2] ? 1 : 0;
    }
    SideEffects fx;
    if (state.just_jumped) fx.air_jump_velocity_128 = state.jump_velocity;
    if (state.slide_wipeout && slide_family(family)) fx.wipeout_impulse_16 = state.slide_impulse;
    return fx;
}

// ================================================================ state.rs
void PhysicalState::enter(Family family, const Frame4& board) {
    // Enter deliberately does not overwrite vectors 48/64/80 or word 104.
    output.substate = 1;
    output.leaving = false;
    already_jumped = false;
    output.just_jumped = false;
    output.tipslide_97_98_99 = {false, false, false};
    frame = board;
    updates = 0;
    output.crouch = 0.f;
    leaving_updates = 0;
    output.jump_velocity = V{};
    if (slide_family(family)) {
        // Derived Enter 82D41100 clears bytes 240/241, not impulse 224.
        output.slide_wipeout = false;
        preparing_jump = false;
    }
}

// ================================================================ rng.rs
std::uint32_t OrientationRandom::next_u32() {
    auto& words = words_;
    const std::uint32_t last = words[7];
    const std::uint32_t previous = words[6];
    std::uint32_t sum = previous + last;
    std::uint32_t carry = (sum < last || sum < previous) ? 1u : 0u;
    words[6] = sum;
    for (int index = 5; index >= 2; --index) {
        const std::uint32_t p = words[static_cast<std::size_t>(index)];
        sum = p + sum + carry;
        carry = sum < p ? 1u : 0u;
        words[static_cast<std::size_t>(index)] = sum;
    }
    words[7] = last + 1u;
    if (words[7] == 0)
        for (int index = 6; index >= 2; --index) {
            words[static_cast<std::size_t>(index)] += 1u;
            if (words[static_cast<std::size_t>(index)] != 0) break;
        }
    words[1] += 1u;
    return words[2];
}
std::array<std::uint32_t, 3> OrientationRandom::take_three() {
    const std::uint32_t a = next_u32();
    const std::uint32_t b = next_u32();
    const std::uint32_t c = next_u32();
    return {a, b, c};
}

// ================================================================ settings.rs
RuntimeSettings RuntimeSettings::load(const anim::StockCollections& data) {
    RuntimeSettings s;
    s.standard_angular_drag = data.real("physicsdeck", "default", "DeckAngularDrag") * fb(0x426fffffu);
    const auto pin = data.words<8>("physics_grinds", "default", "PinVsSlope");
    for (std::size_t i = 0; i < 4; ++i) {
        s.pin_vs_slope.x[i] = fb(pin[i]);
        s.pin_vs_slope.y[i] = fb(pin[4 + i]);
    }
    s.look_ahead = data.real("physics_grinds", "default", "GrindLookAheadScalar");
    const auto exit = data.words<12>("physics_grinds", "default", "ExitAssistVsLeanAngle");
    for (std::size_t i = 0; i < 4; ++i) {
        s.exit_assist.x[i] = fb(exit[4 + i]);
        s.exit_assist.y[i] = fb(exit[8 + i]);
    }
    const auto wipeout = [&](const char* name) { return data.real("physics_wipeout", "default", name); };
    // Original 82D90898 loads 164/168 (Ground contact thresholds).
    s.max_arm_contact_164 = wipeout("Wipeout_GroundSkeletonMaxContactArms");
    s.max_body_contact_168 = wipeout("Wipeout_GroundSkeletonMaxContact");
    s.xz_acceleration_204 = wipeout("Wipeout_GrindXZDeck");
    s.max_displacement_208 = wipeout("Wipeout_GrindSkeletonMaxDisp");
    s.max_angular_deck_error_212 = wipeout("Wipeout_GrindMaxAngularDeckError");
    const auto smoothing = data.words<4>("physics_reckoning", "default", "GroundNormalSmoothing");
    for (std::size_t i = 0; i < 4; ++i) s.ground_normal_smoothing[i] = fb(smoothing[i]);
    const auto graph = [&](const char* name) {
        const auto w = data.words<16>("physics_reckoning", "default", name);
        PointGraph<8> g;
        for (std::size_t i = 0; i < 8; ++i) {
            g.x[i] = fb(w[i]);
            g.y[i] = fb(w[8 + i]);
        }
        return g;
    };
    s.tilt_vs_rotation = graph("TiltVsRotGround");
    s.tilt_vs_slope = graph("TiltVsSlopeGround");
    s.animated_board_threshold = data.real("physics_animation", "default", "MaxDeckZAxisYForAnimatedDeck");
    const char* modes[5] = {"easy", "normal", "hardcore", "motorized", "test"};
    const char* fields[3][2] = {{"Hash_3097A69281990652", "Hash_FA4CDBAE0DFD1FAD"},
                                {"Hash_B2B1170AFFC8AC69", "Hash_1B3E9F9C836D287D"},
                                {"Hash_703829BD711E54DE", "Hash_F2473E9125079F0"}};
    for (std::size_t m = 0; m < 5; ++m)
        for (std::size_t f = 0; f < 3; ++f)
            s.vertical[m][f] = {data.real("physics_mode", modes[m], fields[f][0]), data.real("physics_mode", modes[m], fields[f][1])};
    return s;
}
float RuntimeSettings::vertical_jump(Family family, std::uint32_t mode, float strength) const {
    if (mode >= vertical.size()) fail("Invalid grind jump physics mode " + std::to_string(mode));
    const std::size_t group = family == Family::Boardslide ? 1 : family == Family::Tipslide ? 2 : 0;
    const auto [low, high] = vertical[mode][group];
    return std::fma(1.f - strength, low, high * strength);
}
std::vector<std::uint32_t> RuntimeSettings::words() const {
    std::vector<std::uint32_t> w;
    const auto f = [&](float v) { w.push_back(std::bit_cast<std::uint32_t>(v)); };
    f(standard_angular_drag);
    for (float v : pin_vs_slope.x) f(v);
    for (float v : pin_vs_slope.y) f(v);
    f(look_ahead);
    for (float v : exit_assist.x) f(v);
    for (float v : exit_assist.y) f(v);
    f(max_arm_contact_164); f(max_body_contact_168); f(xz_acceleration_204); f(max_displacement_208); f(max_angular_deck_error_212);
    for (float v : ground_normal_smoothing) f(v);
    for (const auto* g : {&tilt_vs_rotation, &tilt_vs_slope}) {
        for (float v : g->x) f(v);
        for (float v : g->y) f(v);
    }
    f(animated_board_threshold);
    for (std::uint32_t mode = 0; mode < 5; ++mode)
        for (const Family family : {Family::FiftyFifty, Family::Boardslide, Family::Tipslide})
            for (const float strength : {0.f, 1.f}) f(vertical_jump(family, mode, strength));
    return w;
}
float side_jump(Family family, std::uint32_t geometry_kind) {
    switch (family) {
    case Family::Boardslide:
    case Family::Darkslide: return geometry_kind == 2 ? fb(0x3f666666u) : 0.f; // 82D41320
    case Family::Backslash: return fb(0x3f666666u);                             // 82D42AE8
    default: return fb(0x3f000000u);                                            // 82D41FB0
    }
}

// ================================================================ grind_names.rs
std::optional<GrindName> lookup_grind_name(const std::array<std::uint32_t, 6>& c) {
    static const GrindName table[384] = {
#include "grind_names_table.inc"
    };
    const std::array<std::uint32_t, 6> bounds{2, 2, 2, 2, 4, 6};
    for (std::size_t i = 0; i < 6; ++i)
        if (c[i] >= bounds[i]) return std::nullopt;
    const std::size_t i = (((((c[0] * 2 + c[1]) * 2 + c[2]) * 2 + c[3]) * 4 + c[4]) * 6 + c[5]);
    return table[i];
}

// ================================================================ grind_chromosome.rs
namespace {
V signed_v(const V& v, bool positive) { return positive ? v : V{-v[0], -v[1], -v[2], -v[3]}; }
bool pose_straight(const ChromosomeInput& input) {
    const V projected = sub(input.basic_twist_axis_128, scale(input.normal, dot3(input.basic_twist_axis_128, input.normal)));
    const float squared = dot3(projected, projected);
    const float value = squared * reference::inverse_length_squared(squared, 2);
    const float length = squared == 0.f ? 0.f : value;
    if (length <= 0.01f) return true;
    float inverse = 1.f / length;
    for (int i = 0; i < 2; ++i) {
        const float correction = std::fma(-inverse, length, 1.f);
        inverse = std::fma(inverse, correction, inverse);
    }
    const float along = dot3(scale(projected, inverse), input.direction);
    return std::fabs(along) > 0.9397f;
}
bool pose_low(const ChromosomeInput& input) {
    const V axis = signed_v(input.basic_forward_32, dot3(sub(input.basic_position_48, input.point), input.basic_forward_32) > 0.f);
    return dot3(input.normal, axis) <= -0.1f;
}
} // namespace
Chromosome::Chromosome() {
    saved_ = ApproachPose{V{1.f, 0.f, 0.f, 0.f}, V{}, {V{1.f, 0.f, 0.f, 0.f}, V{1.f, 0.f, 0.f, 0.f}}, false};
    saved_fakie_initialized_ = false;
}
void Chromosome::initialize_host_fakie(bool observed_fakie) {
    if (!saved_fakie_initialized_) {
        saved_.fakie = observed_fakie;
        saved_fakie_initialized_ = true;
    }
}
ApproachPose Chromosome::reference() const { return history_.size() == 30 ? history_.front() : saved_; }
std::optional<ChromosomePublication> Chromosome::update(const ChromosomeInput& input) {
    const ApproachPose snapshot{input.basic_right_0, input.basic_position_48, input.feet_256_272, input.fakie_155};
    if (input.air_event_439) {
        saved_ = snapshot;
        saved_fakie_initialized_ = true;
        history_.clear();
    }
    if (input.category == 100) {
        if (history_.size() == 30) history_.pop_front();
        history_.push_back(snapshot);
    }
    const bool new_approach = input.category == 400 && previous_category_ != 400 && away_frames_ > 30;
    if (new_approach || (input.category == 400 && previous_kind_ != input.family)) {
        saved_ = reference();
        saved_fakie_initialized_ = saved_fakie_initialized_ || history_.size() == 30;
    }
    if (new_approach) {
        const V across = signed_v(input.across, dot3(input.across, sub(saved_.position, input.point)) > 0.f);
        const V right = signed_v(saved_.right, dot3(add(saved_.feet[0], saved_.feet[1]), saved_.right) > 0.f);
        approach_ = dot3(right, across) > 0.f ? 1u : 0u;
    }
    previous_kind_ = input.family;
    away_frames_ = input.category == 400 ? 0 : static_cast<std::int32_t>(static_cast<std::uint32_t>(away_frames_) + 1u);
    std::optional<ChromosomePublication> output;
    if (input.family && input.grinding_316) {
        const Family family = *input.family;
        const std::uint32_t orientation = travel(input, family);
        const bool low = pose_low(input);
        const bool straight = pose_straight(input);
        const bool location = (family == Family::Tipslide || family == Family::FiveO || family == Family::Backslash) &&
                              dot3(sub(input.point, input.basic_location_position_144), input.basic_location_axis_96) <= 0.f;
        const std::array<std::uint32_t, 6> components{approach_, location ? 1u : 0u, straight ? 1u : 0u, low ? 1u : 0u, orientation,
                                                      static_cast<std::uint32_t>(family)};
        if (previous_category_ != 400) {
            pending_ = components;
            pending_frames_ = 13;
        } else if (pending_ == components) {
            pending_frames_ = static_cast<std::int32_t>(static_cast<std::uint32_t>(pending_frames_) + 1u);
        } else {
            pending_ = components;
            pending_frames_ = 0;
        }
        if (pending_frames_ > 0) animation_ = pending_;
        if (pending_frames_ > 12) scoring_ = pending_;
        output = ChromosomePublication{components, animation_, scoring_};
    } else {
        orientation_.reset();
        reversed_ = false;
    }
    previous_category_ = input.category;
    return output;
}
std::uint32_t Chromosome::travel(const ChromosomeInput& input, Family family) {
    const V feet = add(input.feet_256_272[0], input.feet_256_272[1]);
    const V right = signed_v(input.basic_right_0, dot3(feet, input.basic_right_0) > 0.f);
    const bool forward = dot3(right, input.direction) > 0.f;
    std::uint32_t orientation;
    if (family == Family::FiftyFifty || family == Family::FiveO) {
        if (!orientation_) {
            if (!(history_.size() == 30 || saved_fakie_initialized_)) fail("saved fakie144 consumed before an actual history write");
            const ApproachPose r = reference();
            reversed_ = dot3(feet, add(r.feet[0], r.feet[1])) < 0.f;
            if (r.fakie) reversed_ = !reversed_;
        }
        orientation = forward ? (reversed_ ? 2u : 0u) : (reversed_ ? 3u : 1u);
    } else {
        orientation = forward ? 0u : 1u;
    }
    orientation_ = orientation;
    return orientation;
}
void publish_chromosome(const ChromosomePublication& p, GrindOutputFields& out) {
    out.volatile_chromosome_244 = p.volatile_components;
    if (p.animation) {
        const auto name = lookup_grind_name(*p.animation);
        if (!name) fail("validated grind chromosome dimensions");
        out.animation_chromosome_268 = *p.animation;
        out.animation_id_144 = static_cast<std::uint32_t>(name->skating_id);
        out.animation_name_156 = anim::encode_name(name->attribute);
    }
    if (p.scoring) {
        const auto name = lookup_grind_name(*p.scoring);
        if (!name) fail("validated grind chromosome dimensions");
        out.scoring_chromosome_292 = *p.scoring;
        out.scoring_id_148 = static_cast<std::uint32_t>(name->skating_id);
        out.scorable_id_152 = static_cast<std::uint32_t>(name->scorable_id);
        out.scoring_name_176 = anim::encode_name(name->attribute);
    }
}

// ================================================================ grind_camera.rs
void GrindCamera::update(const std::optional<CameraContact>& contact, V& direction_0, V& camera_target_96) {
    if (!contact) {
        active_ = false;
        return;
    }
    V midpoint{};
    for (int i = 0; i < 4; ++i) midpoint[i] = (contact->endpoints[0][i] + contact->endpoints[1][i]) * 0.5f;
    if (!active_) {
        error_ = V{};
        current_ = contact->point;
        previous_ = contact->point;
    } else if (contact->family != family_ || midpoint[0] != midpoint_[0] || midpoint[1] != midpoint_[1] || midpoint[2] != midpoint_[2]) {
        for (int i = 0; i < 4; ++i) error_[i] = current_[i] + (current_[i] - previous_[i]) - contact->point[i];
    }
    // S3 constructor 82DF2514: 0.95 per physical update.
    error_ = scale(error_, 0.95f);
    previous_ = current_;
    for (int i = 0; i < 4; ++i) current_[i] = contact->point[i] + error_[i];
    family_ = contact->family;
    midpoint_ = midpoint;
    active_ = true;
    direction_0 = contact->direction;
    camera_target_96 = current_;
}
void GrindCamera::condition_fields(GrindOutputFields& out) {
    std::optional<CameraContact> contact;
    if (out.grinding_316 != 0)
        contact = CameraContact{out.point_16, out.direction_0, {out.primitive_start_64, out.primitive_end_80}, out.words_136_140[0]};
    update(contact, out.direction_0, out.camera_target_96);
}

FilteredGrind filtered_grind(const GrindOutputFields& out) {
    FilteredGrind g;
    g.kind = static_cast<std::int32_t>(out.words_136_140[0]);
    g.scorable_id = static_cast<std::int32_t>(out.scorable_id_152);
    g.name = out.animation_name_156;
    g.scoring_name = out.scoring_name_176;
    g.on_front = out.flag_318 != 0;
    g.crouch = out.crouch_132;
    g.pathed_guid = out.spline_guids_224_232[0];
    g.local_guid = out.spline_guids_224_232[1];
    return g;
}

// ================================================================ the physical states
void GrindRuntime::enter(std::uint32_t state, const Frame4& deck, const GrindBoard& board) {
    if (state == 701) {
        // Original 82D42D80: no feet/drag changes; the shared spin reset happens in the reckoning owner.
        nonspecific_active_ = true;
        nonspecific_jumped_ = false;
        nonspecific_jump_velocity_ = V{};
        board.disable_animation();
        return;
    }
    const auto family = family_from_physical_state(state);
    if (!family) fail("Grind Enter requires selected state400..405");
    if (active_) fail("Grind Enter requires prior Exit");
    // lifecycle.rs enter (82D3F318 body operations).
    board.disable_animation();
    board.set_feet_collision_disabled(true); // 82D91330: parts 19/15/20/16 group 4, disabled
    board.set_deck_angular_drag(fb(0x40666665u));
    states_[static_cast<std::size_t>(*family)].enter(*family, deck);
    active_ = family;
}
void GrindRuntime::exit_lifecycle(const GrindBoard& board) {
    board.set_feet_collision_disabled(false); // normal_bone(part, BoneHasCollision)
    board.set_deck_angular_drag(settings_.standard_angular_drag);
    board.disable_animation();
    for (std::size_t wheel = 0; wheel < 4; ++wheel) board.set_wheel_angular_drag(wheel, 0.f); // 82D3F7D0
}
void GrindRuntime::exit(const GrindBoard& board) {
    if (nonspecific_active_) {
        // Vtable 8232861C+20 is 82B61BB8 (empty).
        nonspecific_active_ = false;
        return;
    }
    if (!active_) fail("Grind Exit requires active physical state");
    exit_lifecycle(board);
    states_[static_cast<std::size_t>(*active_)].output.leaving = false;
    active_.reset();
}

GrindTickResult GrindRuntime::advance(const GrindTickInput& in, const ManagerObservation& manager, Jumper& jumper,
                                      std::uint32_t& flags_2476, const GrindBoard& board) {
    GrindTickResult result;
    last_friction_ = {};
    const ManagerProcessed& p = *in.processed;
    const Frame4& frame = in.deck;
    if (nonspecific_active_) {
        // substate/nonspecific.rs execute (82D42DF0 through 82D42F50).
        nonspecific_jumped_ = false;
        if (p.flags_2468 & 0x00400000u) {
            forces::LaunchInput li{p.velocity_400, frame[3], p.grind.point_1120, in.stability_nudge_2800, fb(0x3f333333u),
                                   settings_.vertical_jump(Family::FiftyFifty, in.state_variant_2528, in.jump_strength)};
            const auto output = forces::launch(jumper, li);
            board.set_velocity_all(output.velocity);
            jumper = output.jumper;
            flags_2476 |= output.flags_2476_to_or;
            nonspecific_jump_velocity_ = output.velocity;
            nonspecific_jumped_ = true;
            result.jumped_now = true;                 // skeleton::animated
            result.launched_velocity = output.velocity; // 82D42E8C reapplies after the skeleton update
        } else {
            result.animated_skeleton_target = (p.flags_2472 & 0x00400000u) != 0; // && is_skateboard_animated (caller)
            result.ground_skeleton = true;                                        // target, steering 0, 82C04368
            // ==== skate3-phys ==== 82D42F50 order (the Skate 2 port's Skate 3 nonspecific.rs): anti-flip torque
            // (82C075B8), the -40 up force, then the 82D944E8 collision response with its outputs discarded.
            if (board.apply_anti_flip) board.apply_anti_flip();
            board.apply_world_force(scale(p.up_544, -40.f), frame[3]);
            if (board.collision_response) (void)board.collision_response();
        }
        // 82F825D0/F0: sign from Processed2484 bit 21.
        const float sign = (p.flags_2484 & 0x00200000u) ? -1.f : 1.f;
        result.reckoning = GrindReckoning{scale(frame[1], sign), frame[2], 0.98f, (p.flags_2468 & 0x00100000u) != 0};
        if (board.apply_reckoning) { board.apply_reckoning(*result.reckoning); result.reckoning_applied = true; } // ==== skate3-phys ==== G6: 701 reckons last
        return result;
    }
    if (!active_) fail("Grind Update requires active family");
    const Family family = *active_;
    const float speed = p.speed_2652;
    PhysicalState& state = states_[static_cast<std::size_t>(family)];
    state.output.just_jumped = false;
    const bool tipped = state.output.tipslide_97_98_99[0];
    if (!tipped) {
        state.output.direction = manager.geometry.direction_1136;
        state.output.normal = manager.geometry.normal_1152;
        state.output.across = cross(state.output.direction, state.output.normal);
    }
    const V normal = tipped ? frame[1] : manager.geometry.target_up_1168;
    const float smoothing = !tipped && manager.surface.reckon_blend_selector_1500 > 0.f ? 0.9f : 0.7f;
    result.reckoning = GrindReckoning{normal, frame[2], smoothing, (p.flags_2468 & 0x00100000u) != 0};
    // ==== skate3-phys ==== G6: 82D3F4E8 reckons first, before the substate (the Skate 2 port's grind/advance.rs).
    if (board.apply_reckoning) { board.apply_reckoning(*result.reckoning); result.reckoning_applied = true; }
    // Common UserTriggeredExit 82D40D90 is Processed2476 bit 29; slides apply it only to ledges.
    const bool user_exit = (p.flags_2476 & 0x20000000u) != 0 && (!slide_family(family) || manager.geometry.kind_1464 == 2);
    const bool should_exit =
        (manager.engagement.kind_1248 == 2 &&
         ((manager.geometry.flags_1476 & 0x08000000u) != 0 || (manager.control.flags_2488 & 0x10000000u) != 0) && speed < 1.f) ||
        static_cast<std::int32_t>(manager.control.flags_1516) < 0 || user_exit || (state.updates > 60 && speed < 0.15f);
    if (state.output.substate == 1 && should_exit) state.output.substate = 2;
    substate_execute(in, manager, jumper, flags_2476, board, result);
    PhysicalState& after = states_[static_cast<std::size_t>(family)];
    after.leaving_updates = after.output.substate == 2 ? static_cast<std::int32_t>(static_cast<std::uint32_t>(after.leaving_updates) + 1u) : 0;
    if (after.leaving_updates > 35) board.request_wipeout(17);
    after.output.crouch = std::fabs(dot3(frame[2], after.output.normal)) * 0.4f;
    // Steering target 0 with the air steering blend and the head tracking are the caller's.
    after.updates = static_cast<std::int32_t>(static_cast<std::uint32_t>(after.updates) + 1u);
    return result;
}

void GrindRuntime::substate_execute(const GrindTickInput& in, const ManagerObservation& manager, Jumper& jumper,
                                    std::uint32_t& flags_2476, const GrindBoard& board, GrindTickResult& result) {
    const Family family = *active_;
    const std::size_t index = static_cast<std::size_t>(family);
    const ManagerProcessed& p = *in.processed;
    const PhysicalState state = states_[index];
    bool jumped_now = false;
    std::optional<V> prediction_velocity;
    // ==== skate3-phys ==== 82D40BC8: collision_force first (force 15 queued by the caller); when it applies, its
    // target velocity is the prediction and the pop / entry velocity / contact chain does not run this tick.
    if (const auto collision = board.collision_response ? board.collision_response() : std::optional<V>{}) {
        prediction_velocity = *collision;
    } else if (p.flags_2468 & 0x00400000u) {
        const float vertical = settings_.vertical_jump(family, in.state_variant_2528, in.jump_strength);
        const float side = side_jump(family, p.grind.geometry_kind_1464);
        const forces::LaunchInput li{p.velocity_400, in.deck[3], p.grind.point_1120, in.stability_nudge_2800, side, vertical};
        const auto output = forces::launch(jumper, li);
        board.set_velocity_all(output.velocity); // SetVelocity: every board part
        jumper = output.jumper;
        flags_2476 |= output.flags_2476_to_or;
        PhysicalState& s = states_[index];
        s.already_jumped = true;
        s.output.just_jumped = true;
        s.output.jump_velocity = output.velocity;
        jumped_now = true;
        prediction_velocity = output.velocity;
    } else if (!state.already_jumped) {
        if (p.grind.flags_1516 & 0x40000000u) {
            board.set_velocity_all(p.grind.entry_velocity_1184); // 82D40C84 SetVelocity, all seven parts
            prediction_velocity = p.grind.entry_velocity_1184;
        } else {
            switch (state.output.substate) {
            case 1: contact_advance(in, manager, board); break;
            case 2: involuntary_advance(in, manager, board); break;
            default: break;
            }
        }
    }
    if (prediction_velocity) result.prediction_velocity = prediction_velocity;
    if (jumped_now) result.jumped_now = true;
    else result.ground_skeleton = true;
}

void GrindRuntime::contact_advance(const GrindTickInput& in, const ManagerObservation& manager, const GrindBoard& board) {
    const Family family = *active_;
    const ManagerProcessed& p = *in.processed;
    const Frame4& board_frame = in.deck;
    const V velocity = p.velocity_400;
    PhysicalState state = states_[static_cast<std::size_t>(family)];
    const V position = board_frame[3];
    const V normal = state.output.normal;
    const V across = state.output.across;
    const V direction = state.output.direction;
    enum class Op { Orient, Translate, Pin, Friction, Coping, ExitLean, Wheels, Align, TipStability };
    struct Step {
        Op op;
        std::array<float, 3> args{};
    };
    std::vector<Step> operations;
    switch (family) {
    case Family::Darkslide:
    case Family::Boardslide:
        operations = {{Op::Orient}, {Op::Translate}, {Op::Pin}, {Op::Friction, {55.f, 55.f, 60.f}}, {Op::Coping}, {Op::ExitLean}, {Op::Wheels}};
        break;
    case Family::FiftyFifty:
        operations = {{Op::Friction, {50.f, 40.f, 40.f}}, {Op::Align, {800.f, 0.f, 0.07f}}, {Op::Coping}, {Op::Pin}, {Op::ExitLean}, {Op::Orient}};
        break;
    case Family::Tipslide:
        operations = {{Op::Orient}, {Op::TipStability}, {Op::Friction, {60.f, 60.f, 60.f}}, {Op::Coping}, {Op::Pin}, {Op::ExitLean}, {Op::Wheels}};
        break;
    case Family::FiveO:
        operations = {{Op::Orient}, {Op::Align, {3000.f, 0.234f, 0.07f}}, {Op::Pin}, {Op::Friction, {50.f, 40.f, 40.f}}, {Op::Coping}, {Op::ExitLean}};
        break;
    case Family::Backslash:
        operations = {{Op::Orient}, {Op::Align, {3000.f, 0.39f, 0.025f}}, {Op::Friction, {70.f, 80.f, 80.f}}, {Op::Coping}, {Op::Pin}, {Op::ExitLean}, {Op::Wheels}};
        break;
    }
    const auto& g = manager.geometry;
    const auto& surface = manager.surface;
    for (const Step& step : operations) {
        switch (step.op) {
        case Op::Orient: {
            const auto target = forces::orientation_target(
                static_cast<std::uint32_t>(family),
                forces::OrientationInput{board_frame, direction, normal, g.point_1120, p.grind.yaw_1504, p.grind.pitch_1508,
                                         (p.flags_2468 & 0x00100000u) != 0});
            // 82D40890 blends from the current physical board; 82D40A98 adds noise after it.
            Frame4 target_frame = forces::orientation_blend(board_frame, target.frame);
            if (target.noise_amount > 0.f) target_frame = forces::noise_apply(target_frame, p.speed_2652, target.noise_amount, random_.take_three());
            state.frame = target_frame;
            board.set_hook_transform(state.frame);
            board.enable_angular_only();
            if (family == Family::FiveO || family == Family::FiftyFifty)
                board.apply_world_force(forces::truck_compensation(normal, p.grind.pitch_1508), position);
            break;
        }
        case Op::Friction: {
            const V force = forces::friction(velocity, normal, g.upmost_normal_1408, surface.friction_vs_time_1496,
                                             (g.flags_1476 & 0x40000000u) != 0, forces::material_multiplier(surface.material_1472),
                                             g.kind_1464, step.args);
            // Native skips AddForce for planar speed <= .001.
            const bool applies = forces::friction_applies(velocity, normal);
            if (applies) board.apply_world_force(force, position);
            {
                auto& t = last_friction_;
                t.applied = applies;
                t.family = static_cast<std::uint32_t>(family);
                t.kind = g.kind_1464;
                t.material = surface.material_1472;
                t.flags_1476 = g.flags_1476;
                t.strength = step.args[g.kind_1464 == 0 ? 0 : g.kind_1464 == 1 ? 1 : 2];
                t.load = std::fmax(g.upmost_normal_1408[1], 0.f);
                t.friction_vs_time = surface.friction_vs_time_1496;
                t.material_multiplier = forces::material_multiplier(surface.material_1472);
                t.flag_multiplier = (g.flags_1476 & 0x40000000u) != 0 ? 1.9f : 1.f;
                const V tangent = sub(velocity, scale(normal, dot3(velocity, normal)));
                t.speed = std::sqrt(dot3(tangent, tangent));
                t.force = force;
                t.velocity = velocity;
            }
            break;
        }
        case Op::Align: {
            const float slope = forces::pin_slope(normal, g.upmost_normal_1408, surface.gravity_relief_1512, settings_.pin_vs_slope);
            if (const auto force = forces::lateral_pin(board_frame, g.point_1120, across, velocity, step.args[0], step.args[1],
                                                       step.args[2], (manager.control.flags_1516 & 0x20000000u) != 0, slope))
                board.apply_world_force(*force, board_frame[3]);
            break;
        }
        case Op::Pin:
            if (const auto force = forces::pin(normal, surface.gravity_relief_1512)) board.apply_world_force(*force, position);
            break;
        case Op::Coping:
            if (const auto force = forces::coping(g.upmost_normal_1408, velocity, surface.gravity_relief_1512))
                board.apply_world_force(*force, position);
            break;
        case Op::ExitLean:
            if (const auto force = forces::exit_lean(g.high_side_1440, surface.reckon_blend_selector_1500, settings_.exit_assist))
                board.apply_world_force(*force, position);
            break;
        case Op::Wheels:
            for (std::size_t wheel = 0; wheel < 4; ++wheel)
                board.set_wheel_angular_drag(wheel, (in.wheel_contacts[wheel] ? 0.5f : 0.f) * fb(0x426fffffu)); // 82D3F710
            break;
        case Op::Translate: {
            state.preparing_jump = state.preparing_jump || (p.flags_2468 & 0x00200000u) != 0;
            forces::SlideInput si{position, g.point_1120, direction, across, velocity, manager.control.translation_2796,
                                  in.total_mass_2660, in.update_frequency, state.preparing_jump, g.kind_1464};
            for (const V& force : forces::slide_control(family == Family::Darkslide ? forces::Slide::Darkslide : forces::Slide::Boardslide, si))
                board.apply_world_force(force, position);
            break;
        }
        case Op::TipStability: {
            const V offset = sub(position, g.point_1120);
            const V inward = scale(across, dot3(across, offset) > 0.f ? -1.f : 1.f);
            const float amount = (manager.control.flags_1516 & 0x02000000u)
                                     ? 39.f
                                     : (dot3(normal, cross(direction, offset)) > 0.f ? manager.control.balance_2800
                                                                                      : -manager.control.balance_2800) * 37.f;
            board.apply_world_force(scale(inward, amount), position);
            break;
        }
        }
    }
    if (family == Family::Darkslide) {
        // Darkslide contact 82D41194..1234 alone writes classification 104 here.
        if (g.kind_1464 == 2) {
            state.output.classification_104 = dot3(g.high_side_1440, in.effective_forward) > 0.f ? 2u : 1u;
        } else {
            const V perpendicular = scale(across, dot3(sub(position, g.point_1120), across));
            state.output.classification_104 = dot3(perpendicular, in.effective_forward) > 0.f ? 1u : 2u;
        }
    }
    states_[static_cast<std::size_t>(family)] = state;
}

void GrindRuntime::involuntary_advance(const GrindTickInput& in, const ManagerObservation& manager, const GrindBoard& board) {
    const Family family = *active_;
    const ManagerProcessed& p = *in.processed;
    const Frame4& frame = in.deck;
    PhysicalState& state = states_[static_cast<std::size_t>(family)];
    const std::uint32_t kind = manager.geometry.kind_1464;
    forces::ReleaseInput input;
    input.position = frame[3];
    input.point = manager.geometry.point_1120;
    input.across = state.output.across;
    input.normal = state.output.normal;
    input.velocity = p.velocity_400;
    input.geometry_kind = kind;
    input.high_side = manager.geometry.high_side_1440;
    input.force_across = false;
    input.enable_lift = true;
    input.strength = 100.f;
    input.speed_limit = 1.f;
    input.lift = 125.f;
    const auto release = [&](const forces::ReleaseInput& r) {
        if (const auto force = forces::release_force(r)) board.apply_world_force(*force, r.position);
    };
    const auto clear_wheel_spin = [&] { for (std::size_t wheel = 0; wheel < 4; ++wheel) board.set_wheel_angular_drag(wheel, 0.f); };
    switch (family) {
    case Family::Boardslide:
    case Family::Darkslide:
        // 82D41250: rail branches request 10 and publish direction*136 to Wipeout16.
        if (kind == 2) {
            input.strength = 90.f;
            input.speed_limit = 0.75f;
            input.enable_lift = false;
            release(input);
        } else {
            state.output.slide_wipeout = true;
            state.output.slide_impulse = scale(manager.geometry.direction_1136, 136.f);
            board.request_wipeout(10);
        }
        clear_wheel_spin();
        break;
    case Family::FiftyFifty:
        if (kind >= 2) {
            input.strength = 10.f;
            input.lift = 0.f;
        }
        release(input);
        break;
    case Family::FiveO:
        input.strength = kind < 2 ? 120.f : 10.f;
        input.lift = kind < 2 ? 125.f : 0.f;
        input.speed_limit = 0.9f;
        input.force_across = kind == 1 && std::fabs(dot3(frame[2], input.across)) > 0.23f;
        release(input);
        break;
    case Family::Backslash:
        input.speed_limit = 0.75f;
        input.force_across = kind == 1;
        input.enable_lift = kind == 1;
        release(input);
        clear_wheel_spin();
        break;
    case Family::Tipslide:
        clear_wheel_spin();
        if ((manager.geometry.flags_1476 & 0x08000000u) != 0 || state.output.tipslide_97_98_99[0]) {
            if (!state.output.tipslide_97_98_99[0]) {
                board.disable_animation();
                state.output.tipslide_97_98_99[0] = true;
                state.output.tipslide_97_98_99[2] = true;
            }
            // tip_nudge.rs 82D421B0.
            const V offset = sub(input.position, input.point);
            const bool outside = dot3(input.across, offset) > 0.f;
            V inward{};
            for (int i = 0; i < 4; ++i) inward[i] = outside ? -input.across[i] : input.across[i];
            const float angle = 45.f * fb(0x3c8efa35u);
            const auto [sine, cosine] = native_sin_cos(angle);
            V force{};
            for (int i = 0; i < 4; ++i) force[i] = (inward[i] * 100.f) * cosine;
            force[1] -= sine;
            board.apply_world_force(force, input.position);
        } else {
            board.enable_angular_only();
            input.speed_limit = 1.5f;
            input.force_across = true;
            input.enable_lift = false;
            release(input);
            state.output.tipslide_97_98_99[1] = true;
            if (manager.control.flags_2488 & 0x10000000u) state.output.tipslide_97_98_99[2] = true;
        }
        break;
    }
}

SideEffects GrindRuntime::fill(const ManagerObservation& manager, GrindOutputFields& out) const {
    if (nonspecific_active_) {
        // Original 82D430A0 only writes Air 442 / 128 on this retained latch.
        SideEffects fx;
        if (nonspecific_jumped_) fx.air_jump_velocity_128 = nonspecific_jump_velocity_;
        return fx;
    }
    if (!active_) fail("Grind Fill requires active state");
    return fill_fields(*active_, states_[static_cast<std::size_t>(*active_)].output, manager, out);
}

} // namespace skate3::viewer::reference::grind
