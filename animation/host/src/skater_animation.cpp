#include "skate3/anim/skater_animation.hpp"
#include "skate3/anim/graph_compile.hpp"
#include "skate3/anim/pose_math.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace skate3::anim {
namespace {

void replace_flag(std::uint32_t& flags, unsigned bit, bool value) {
    flags = (flags & ~(1u << bit)) | (static_cast<std::uint32_t>(value) << bit);
}

// Represented pose fields after AnimOutPhysIn Reset 82590028.
PhysicsPosePacket initial_packet(std::size_t count) {
    PhysicsPosePacket packet;
    packet.bone_count = static_cast<std::uint32_t>(count);
    packet.hierarchy.assign(count, kResetPose);
    packet.local.assign(count, kResetPose);
    packet.timestep = std::bit_cast<float>(0x3c888889u);
    return packet;
}

} // namespace

// ---------------------------------------------------------------- physics_packet.rs

std::uint32_t signal_hash(std::string_view name) {
    std::uint32_t hash = 0;
    for (const char c : name) {
        if (c == '\0') break;
        hash = (hash << 4) + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(c)));
        const std::uint32_t high = hash & 0xf000'0000u;
        if (high != 0) hash ^= (high >> 23) ^ high;
    }
    return hash;
}

std::int32_t publish_evaluated(SkaterPublicationState& state, std::span<const NativeMatrix> hierarchy,
                               std::span<const NativeMatrix> local, PhysicsPosePacket& packet, double timestep,
                               std::string_view signal_name) {
    const std::size_t count = packet.bone_count;
    if (hierarchy.size() < count || local.size() < count || packet.hierarchy.size() < count || packet.local.size() < count)
        throw std::out_of_range("Skater pose publication: RangeOutsideAllocation");
    packet.timestep = static_cast<float>(timestep);
    packet.foot_surface_ids = {0, 0};
    replace_flag(packet.flags, 27, state.request_bit16);
    state.request_bit16 = false;
    replace_flag(packet.flags, 23, state.request_bit15);
    state.request_bit15 = false;
    packet.flags &= ~((1u << 25) | (1u << 26));
    if (state.signal) {
        state.signal->name_hash = signal_hash(signal_name);
        state.signal->active = 0;
    }
    std::copy_n(hierarchy.begin(), count, packet.hierarchy.begin());
    std::copy_n(local.begin(), count, packet.local.begin());
    packet.board_flipped = state.orientation_bit31 != state.mirrored;
    packet.mirrored = state.mirrored;
    packet.riding_switch = state.relative_stance == 1;
    packet.riding_fakie = state.riding_fakie;
    packet.weight_forwards = state.riding_fakie ? !state.weight_on_nose : state.weight_on_nose;
    packet.regular_stance = state.natural_stance == 0;
    replace_flag(packet.flags, 28, state.air_dismount_revert_requested);
    state.air_dismount_revert_requested = false;
    packet.air_dismount_revert_frames = state.air_dismount_revert_frames;
    return state.air_dismount_revert_frames;
}

// ---------------------------------------------------------------- packet_reset.rs

void reset_packet(PhysicsPosePacket& packet, AdditionalResetFields& fields) {
    // Both native loop comparisons are signed: a high-bit count skips the
    // matrix loop while the scalar and flag resets still run.
    const std::size_t count = static_cast<std::size_t>(std::max(static_cast<std::int32_t>(packet.bone_count), 0));
    if (packet.hierarchy.size() < count || packet.local.size() < count)
        throw std::out_of_range("Animation packet reset: RangeOutsideAllocation");
    packet.timestep = std::bit_cast<float>(0x3c888889u);
    fields.external_impulse_active = false;
    fields.compression = 0.5f;
    fields.foot_ik_influence[0] = 0.f;
    fields.external_physics_input_active = false;
    fields.foot_ik_influence[1] = 0.f;
    fields.externally_controlled = false;
    fields.truck_tightness = 0.f;
    packet.mirrored = false;
    packet.riding_switch = false;
    packet.riding_fakie = false;
    packet.weight_forwards = false;
    packet.regular_stance = false;
    fields.prevent_manual_respawn = false;
    fields.ignore_respawn_reset_button = 0;
    fields.force_braking = false;
    packet.air_dismount_revert_frames = 0;
    packet.board_flipped = false;
    fields.next_step_position_valid = false;
    fields.actor_flag_1904_bit23 = false;
    packet.flags &= 0x013f'ffffu;
    fields.actor_flag_1908_bit2 = false;
    packet.foot_surface_ids[0] = 0;
    fields.wheel_hardness = 0.f;
    packet.foot_surface_ids[1] = 0;
    fields.auxiliary_vectors[0] = {};
    fields.requested_physics_mode = 1;
    for (std::size_t i = 1; i < fields.auxiliary_vectors.size(); ++i) fields.auxiliary_vectors[i] = {};
    for (std::size_t bone = 0; bone < count; ++bone) {
        // Native completes local first, then hierarchy, for each bone.
        packet.local[bone] = kResetPose;
        packet.hierarchy[bone] = kResetPose;
    }
}

// ---------------------------------------------------------------- attributes.rs

void PacketAttributes::append(const AnimationAttribute& source) {
    if (active_ < slots_.size()) {
        slots_[active_].copy_from(source);
    } else {
        // Copy-construction 8258EE68: name storage, then the assignment; the
        // inactive union lanes are unspecified (never fabricated).
        AnimationAttribute copy = source;
        copy.payload = {};
        copy.copy_from(source);
        slots_.push_back(copy);
    }
    ++active_;
}

void PacketAttributes::replace_from(std::span<const MotionGraphAttribute> motion_graph,
                                    std::span<const AnimationAttribute> tree) {
    clear();
    for (const auto& attribute : motion_graph) append(attribute.to_animation());
    for (const auto& attribute : tree) append(attribute);
}

// ---------------------------------------------------------------- state.rs

AnimationState::AnimationState(bool local_player)
    // 82B975F4 selects bit 27; 82B97674 selects bit 17 and clears the
    // orientation, mirror, fakie, weight and request bits of this owner.
    : flags((static_cast<std::uint32_t>(local_player) << 27) | 0x0002'0000u) {
    // 82B975B8..82B97674: GOOFY natural stance, NATURAL relative.
    publication.natural_stance = 1;
    publication.relative_stance = 0;
}

void AnimationState::apply_stance_events(std::span<const AnimationAttribute> attributes) {
    const auto present = [&](std::string_view name) {
        const AttributeName encoded = encode_name(name);
        return std::any_of(attributes.begin(), attributes.end(), [&](const auto& a) { return a.name == encoded; });
    };
    if (present("animboardbackward")) flags ^= 0x8000'0000u;
    if (present("mirrored")) flags ^= 0x4000'0000u;
    if (present("switch")) publication.relative_stance = publication.relative_stance == 0 ? 1 : 0;
}

void AnimationState::prepare_publication() {
    auto& p = publication;
    p.orientation_bit31 = (flags & 0x8000'0000u) != 0;
    p.mirrored = (flags & 0x4000'0000u) != 0;
    p.riding_fakie = (flags & 0x2000'0000u) != 0;
    p.weight_on_nose = (flags & 0x1000'0000u) != 0;
    p.request_bit16 = (flags & 0x0001'0000u) != 0;
    p.request_bit15 = (flags & 0x0000'8000u) != 0;
    p.air_dismount_revert_requested = (flags & 0x0010'0000u) != 0;
}

void AnimationState::finish_publication() { flags &= ~(0x0001'0000u | 0x0000'8000u | 0x0010'0000u); }

float AnimationState::cull_threshold() const {
    return std::bit_cast<float>((flags & 0x0800'0000u) != 0 ? 0x3c23'd70au : 0x3dcc'cccdu);
}

// ---------------------------------------------------------------- graph_runtime.rs

StockGraphs StockGraphs::load(const std::filesystem::path& asset_root) {
    const auto state = asset_root / "private" / "stock" / "data" / "state";
    return StockGraphs{graph::load_graph(state / "ActionGraph_OnBoard.stategraph"),
                       graph::load_graph(state / "MotionGraph_OnBoard.stategraph")};
}

// ---------------------------------------------------------------- skater_animation.rs

SkaterAnimation::SkaterAnimation(std::shared_ptr<const StockAnimation> source_, const StockGraphs& graphs,
                                 const StockCollections& data, motion::MotionSettings settings,
                                 std::string_view pro_skater, KeySampling sampling, graph::ControllerSemantics semantics,
                                 CommandEncoding encoding)
    : source(std::move(source_)),
      evaluator(*source, sampling, encoding),
      action([&] {
          try {
              return action::ActionHost::from_graph(graphs.action, data);
          } catch (const std::exception& error) {
              throw std::runtime_error(std::string("Stock ActionGraph initialization: ") + error.what());
          }
      }()),
      motion([&] {
          const AnimationState initial(true);
          try {
              return motion::MotionHost::from_graph(
                  graphs.motion, std::move(settings), std::make_shared<const AnimationMetadata>(source->metadata()),
                  PlaybackContext{initial.switch_stance(), initial.mirrored(), std::nullopt, encode_name(pro_skater), std::nullopt});
          } catch (const std::exception& error) {
              throw std::runtime_error(std::string("Stock MotionGraph initialization: ") + error.what());
          }
      }()),
      packet(initial_packet(source->frames().bone_names.size())),
      action_controller(graphs.action.runtime.program.topology.states.size(), semantics),
      motion_controller(graphs.motion.runtime.program.topology.states.size(), semantics),
      state(true) {
    const std::size_t count = source->frames().bone_names.size();
    motion.animation.set_hierarchy(source->frames().bone_names, source->frames().mirror_indices);
    // 82858810 registers these three static poses in this exact order.
    for (const char* posture : {"POSTURE_STIFF_POSE", "POSTURE_SLOUCH_POSE", "POSTURE_BUFF_POSE"}) {
        const auto& pose_words = source->named_pose(posture);
        if (pose_words.size() != count)
            throw std::runtime_error("Stock posture " + std::string(posture) + " has " + std::to_string(pose_words.size()) +
                                     " bones; skater hierarchy has " + std::to_string(count));
    }
    motion.animation.posture_bank_valid = true;
    motion.animation.skater_animation_flags = state.flags;
}

std::uint32_t SkaterAnimation::checkpoint_stance() const {
    const auto& p = state.publication;
    const bool same = (p.natural_stance == 0 && p.relative_stance == 0) || (p.natural_stance == 1 && p.relative_stance == 1);
    return static_cast<std::uint32_t>(same != state.fakie());
}

std::uint32_t SkaterAnimation::natural_checkpoint_stance() const {
    return state.publication.natural_stance == 0 ? 1u : 0u; // checkpoint_stance with relative_stance 0 and no fakie
}

void SkaterAnimation::request_checkpoint_stance(std::uint32_t foot) {
    const std::int32_t natural = state.publication.natural_stance;
    motion.animation.requested_stance = static_cast<std::uint32_t>(foot == 0 ? natural != 1 : natural == 1);
}

void SkaterAnimation::set_natural_stance(std::uint32_t natural) {
    if (natural <= 1 && state.publication.natural_stance != static_cast<std::int32_t>(natural)) {
        state.publication.natural_stance = static_cast<std::int32_t>(natural);
        state.flags ^= 0xC000'0000u;
    }
}
void SkaterAnimation::set_customisation(std::uint32_t natural, std::uint32_t style) {
    set_natural_stance(natural);
    // GetCACSettings 82590D20..D84: 0 = null, 1 = Loose, 2 = Gonzo, 3 = Aggressive.
    const std::string_view name = style == 1 ? "Loose" : style == 2 ? "Gonzo" : style == 3 ? "Aggressive" : "";
    motion.playback_context.pro_skater = encode_name(name);
}

std::vector<NativeMatrix> SkaterAnimation::evaluate_initial_pose() {
    PoseCommand command;
    command.kind = PoseCommand::Kind::Pose;
    command.name = "RIG_TPOSE";
    pose = evaluator.evaluate(std::span<const PoseCommand>(&command, 1));
    return evaluator.hierarchy(pose);
}

namespace {
// HOST diagnostic (research/PERFORMANCE.md): SKATE3_ANIM_SPIKE_MS=<ms> prints the steps of every advance that takes longer.
double anim_spike_ms() {
    static const double ms = [] { char* v = nullptr; std::size_t n = 0; double t = 0.0; if (_dupenv_s(&v, &n, "SKATE3_ANIM_SPIKE_MS") == 0 && v) t = std::atof(v); std::free(v); return t; }();
    return ms;
}
} // namespace

void SkaterAnimation::advance(const StockGraphs& graphs, float dt, const input::IntentMap& action_intents,
                              AnimationPhysical physical, AdditionalResetFields& reset_fields) {
    using spike_clock = std::chrono::steady_clock;
    const bool spike_trace = anim_spike_ms() > 0.0;
    spike_clock::time_point spike_at[8]{};
    if (spike_trace) spike_at[0] = spike_clock::now();
    const std::uint64_t tick = ticks;
    publish_physical(physical);
    action.prepare_input(action::ActionHostInput{tick, action_intents, motion.animation.motion_intents,
                                                 motion.animation.tree_attributes()});
    // HasAnimAttribute 82BA3A78 reads the preceding cached animation
    // attributes; specific flag 27 is observed before this frame's MG update.
    action.is_tricking = motion.flags.doing_trick;
    action_controller.update(graphs.action.runtime.program, dt, action);
    if (spike_trace) spike_at[1] = spike_clock::now();
    if (!action.errors.is_empty()) throw std::runtime_error(action.errors.join("\n"));
    motion::ActionGraphOutput action_output = action.output();
    const std::uint64_t action_tick = action_output.tick;
    const auto publication = motion.update_graph(motion_controller, graphs.motion.runtime.program, dt,
                                                 motion::MotionGraphInput{action_tick, std::move(action_output)}, state.phase);
    if (spike_trace) spike_at[2] = spike_clock::now();
    state.phase = publication.animation_phase;
    state.flags = publication.skater_animation_flags;
    if (publication.air_dismount_revert_frames) state.publication.air_dismount_revert_frames = *publication.air_dismount_revert_frames;
    state.publication.relative_stance = static_cast<std::int32_t>(publication.relative_stance);
    if (publication.reset_action_intents) action.action_intents.clear();

    // apply_parameters, advance, refresh_tree_attributes (collected before pose
    // evaluation consumes clip history; 82B98980 uses those exact records).
    motion.advance_animation(dt, state.phase);
    if (spike_trace) spike_at[3] = spike_clock::now();
    state.apply_stance_events(motion.animation.tree_attributes());
    pose_commands = motion.animation.evaluate_pose(Evaluation{state.cull_threshold(), true});
    if (spike_trace) spike_at[4] = spike_clock::now();
    const auto& commands = pose_commands;
    pose = evaluator.evaluate(commands);
    if (spike_trace) spike_at[5] = spike_clock::now();
    hierarchy = evaluator.hierarchy(pose);
    std::vector<NativeMatrix> local;
    local.reserve(pose.size());
    for (const auto& bone : pose) local.push_back(sqt_to_matrix(bone));
    attributes.replace_from(motion.animation.motion_attributes, motion.animation.tree_attributes());
    state.prepare_publication();
    // Actor SetUpPhysics 82593640 resets the output after animation has
    // evaluated, before publishing this pose and the actor-owned fields.
    reset_packet(packet, reset_fields);
    // Actor 825936AC..D4 passes this fixed physical step even when the
    // graph/clip clock differs or camera slow motion is active.
    publish_evaluated(state.publication, hierarchy, local, packet,
                      static_cast<double>(std::bit_cast<float>(0x3c888889u)), "signup");
    state.finish_publication();
    motion.animation.skater_animation_flags = state.flags;
    if (spike_trace) {
        spike_at[6] = spike_clock::now();
        const auto ms = [&](int a, int b) { return std::chrono::duration<double, std::milli>(spike_at[b] - spike_at[a]).count(); };
        if (ms(0, 6) >= anim_spike_ms())
            std::printf("ANIM_SPIKE tick %llu total %.2f ms: action %.2f motion_graph %.2f advance %.2f pose_commands %.2f evaluate %.2f rest %.2f\n",
                        static_cast<unsigned long long>(tick), ms(0, 6), ms(0, 1), ms(1, 2), ms(2, 3), ms(3, 4), ms(4, 5), ms(5, 6));
    }
    ++ticks;
}

void SkaterAnimation::publish_physical(const AnimationPhysical& p) {
    motion.animation.natural_stance = static_cast<std::uint32_t>(state.publication.natural_stance);
    motion.animation.relative_stance = static_cast<std::uint32_t>(state.publication.relative_stance);
    if (!p.conditions.speeds) throw std::runtime_error("Animation requires completed board speed output");
    const auto speed = *p.conditions.speeds;
    const std::pair<bool, bool> stance{state.fakie(), state.mirrored()};
    action.stance = stance;
    action.condition_inputs = p.conditions;
    motion.condition_inputs = p.conditions;
    motion.playback_context.is_mirrored = state.mirrored();
    motion.playback_context.is_switch = state.switch_stance();
    motion.playback_context.board_available = p.board_present;
    motion.physical = motion::MotionPhysical{p.feedback.turning, stance, speed.forward_speed, p.time_since_teleport,
                                             state.switch_stance(), p.foot_frame};
    motion.physical_stance = p.physical_stance;
    motion.crouching_physical = p.feedback.crouching;
    motion.body_tilt_physical = p.body_tilt;
    motion.fakie_physical = p.fakie;
    motion.pumping_acceleration = p.feedback.pumping_acceleration;
    // 8259303C..78: the on-board category keeps this true even when the
    // off-board owner's board-present byte is false; 82B971A8 copies it
    // straight into flag 17. It is not a no-board bit.
    const bool board_attached_or_onboard = p.board_present || !p.physical_28_byte75;
    state.flags = (state.flags & ~(1u << 17)) | (static_cast<std::uint32_t>(board_attached_or_onboard) << 17);
    motion.animation.skater_animation_flags = state.flags;
}

} // namespace skate3::anim
