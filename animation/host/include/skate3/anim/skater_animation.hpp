#pragma once
// The skater's stock graph -> tree -> pose -> physics-packet owner: port of
// skate-game skater_animation.rs (+ state.rs) and the skate-core output
// kernels it calls (output/attributes.rs PacketAttributes, packet_reset.rs
// 82590028, physics_packet.rs GetPhysUpdateData 82B985E8). One advance() is
// actor Phase1/2/3 plus SetUpPhysics (82592FD8, 82593128, 82593230,
// 82593640). Physical observations are the preceding completed simulation
// output; nothing here reads or alters physics state.
// Provenance: RECOVERED per reference. Not ported: the reference's optional
// private/custom authored clip replacements (not stock data).
#include "skate3/anim/action/host.hpp"
#include "skate3/anim/motion_host.hpp"
#include "skate3/anim/pose_evaluator.hpp"
#include "skate3/anim/stock_animation.hpp"
#include "skate3/anim/stock_collections.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace skate3::anim {

// Four consecutive native vectors, including all packed fourth lanes.
using NativeMatrix = Matrix;
// Native packed reset basis (82139A10/20/30 plus a zero vector), NOT a
// homogeneous identity: every fourth lane, translation W included, is zero.
inline constexpr NativeMatrix kResetPose{{{1.f, 0.f, 0.f, 0.f}, {0.f, 1.f, 0.f, 0.f}, {0.f, 0.f, 1.f, 0.f}, {0.f, 0.f, 0.f, 0.f}}};

// ---- physics_packet.rs ----
// Optional object at SkaterAnim+15104 (class name unresolved).
struct AnimationSignal {
    std::uint32_t name_hash{};
    std::uint8_t active{};
};
struct SkaterPublicationState {
    // Native packed flags+15180 bits 31, 30, 29, 28.
    bool orientation_bit31{}, mirrored{}, riding_fakie{}, weight_on_nose{};
    // +15196 / +15188, distinct enums; only equality is tested.
    std::int32_t relative_stance{}, natural_stance{};
    // Native flag bits 16 and 15, consumed at publication (NOT push flags).
    bool request_bit16{}, request_bit15{};
    // Native flag bit 20 and the persistent count +15184.
    bool air_dismount_revert_requested{};
    std::int32_t air_dismount_revert_frames{};
    std::optional<AnimationSignal> signal;
};
// Physics-packet fields written by publication and reset; the surrounding
// packet owner preserves every unlisted field.
struct PhysicsPosePacket {
    std::uint32_t bone_count{};
    std::vector<NativeMatrix> hierarchy, local;
    float timestep{};
    std::array<std::uint32_t, 2> foot_surface_ids{};
    std::uint32_t flags{};
    bool board_flipped{}, mirrored{}, riding_switch{}, riding_fakie{}, weight_forwards{}, regular_stance{};
    std::int32_t air_dismount_revert_frames{};
};
// 8296EA10: NUL-terminated, signed-byte name hash.
std::uint32_t signal_hash(std::string_view name);
// publish_evaluated: GetPhysUpdateData with host-evaluated matrices. Throws
// std::out_of_range when a buffer is shorter than packet.bone_count.
std::int32_t publish_evaluated(SkaterPublicationState& state, std::span<const NativeMatrix> hierarchy,
                               std::span<const NativeMatrix> local, PhysicsPosePacket& packet, double timestep,
                               std::string_view signal_name);

// ---- packet_reset.rs: AnimOutPhysIn::Reset 82590028 ----
struct AdditionalResetFields {
    float compression{};                          // 10388
    std::array<float, 2> foot_ik_influence{};     // 10912/10916
    bool next_step_position_valid{};              // 10369
    bool actor_flag_1904_bit23{}, actor_flag_1908_bit2{}; // 10375/10376
    bool external_impulse_active{}, external_physics_input_active{}, externally_controlled{}; // 10496/10688/10689
    bool prevent_manual_respawn{};                // 10786
    std::uint8_t ignore_respawn_reset_button{};   // 10787
    bool force_braking{};                         // 10796
    float truck_tightness{}, wheel_hardness{};    // 10788/10792
    std::array<std::array<float, 4>, 6> auxiliary_vectors{}; // 10816..10896
    std::uint32_t requested_physics_mode{};       // 10928
};
void reset_packet(PhysicsPosePacket& packet, AdditionalResetFields& fields);

// ---- attributes.rs PacketAttributes ----
// Active entries plus retained slots model the native end=begin list reset;
// append copies through 8258EED0 so retained union lanes survive.
class PacketAttributes {
public:
    std::span<const AnimationAttribute> entries() const { return {slots_.data(), active_}; }
    void clear() { active_ = 0; }
    void append(const AnimationAttribute& source);
    // 82593750..825937E4: discard, append the MG records converted by
    // 8258F210, then the tree records in stored order (no dedup / sorting).
    void replace_from(std::span<const MotionGraphAttribute> motion_graph, std::span<const AnimationAttribute> tree);
private:
    std::vector<AnimationAttribute> slots_;
    std::size_t active_{};
};

// ---- skater_animation/state.rs ----
struct AnimationState {
    std::uint32_t flags{};
    SkaterPublicationState publication;
    // Base animator 14652: ctor 82D17CDC zeroes it, virtual 40 / 82531200 writes it.
    float phase{};
    explicit AnimationState(bool local_player);
    bool mirrored() const { return (flags & 0x4000'0000u) != 0; }
    bool fakie() const { return (flags & 0x2000'0000u) != 0; }
    bool switch_stance() const { return publication.relative_stance == 1; }
    // 82B98980 via 82D19010's first-match query: presence toggles once.
    void apply_stance_events(std::span<const AnimationAttribute> attributes);
    void prepare_publication();
    void finish_publication();
    // SkaterAnim virtual 172 / 82B98078, selected by local-player bit 27.
    float cull_threshold() const;
};

// graph_runtime.rs StockGraphs.
struct StockGraphs {
    graph::LoadedGraph action, motion;
    // <asset root>/private/stock/data/state/{ActionGraph,MotionGraph}_OnBoard.stategraph
    static StockGraphs load(const std::filesystem::path& asset_root);
};

// The part of physical_feedback.rs PhysicalFeedback the actor publishes.
struct PhysicalFeedback {
    motion::riding::turning::Physical turning;
    motion::riding::crouching::Physical crouching;
    float pumping_acceleration{};
};

// Completed native publications, never inferred from a render transform.
struct AnimationPhysical {
    motion::ConditionInputs conditions;
    PhysicalFeedback feedback;
    motion::riding::body_tilt::Physical body_tilt;
    motion::riding::riding_fakie::Physical fakie;
    std::pair<bool, bool> physical_stance{}; // PhysOutAnimation 158/157 (IsRidingGoofy)
    motion::push::PushFootFrame foot_frame;
    // PhysOut72 byte 311 (true = a board is present); PlayAnimation 82BB54D4
    // and Phase1 consume it without inversion.
    bool board_present{};
    bool physical_28_byte75{};
    float time_since_teleport{};
};

class SkaterAnimation {
public:
    // from_source: MotionHost / ActionHost from the stock graphs, hierarchy and
    // posture bank registration (82858810 order Stiff, Slouch, Buff), the
    // AnimOutPhysIn reset packet. `settings` are the MotionHost's stock
    // settings (load_motion_settings); `sampling` selects the key sampling of
    // the pose evaluator (TU3 VBR block boundary by default). `semantics`
    // selects both graph controllers: TU3 runs the generated TemplateHC
    // controllers for the skater (Create 82413C90), so Tu3Generated is the
    // default; the Rust parity tests request Reference. `encoding`: the in-game
    // skater ACS is deferred (82858A30), so its clip times and blend weights are
    // quantised by default; the Rust parity tests request Immediate.
    SkaterAnimation(std::shared_ptr<const StockAnimation> source, const StockGraphs& graphs, const StockCollections& data,
                    motion::MotionSettings settings, std::string_view pro_skater,
                    KeySampling sampling = KeySampling::VbrBlockBoundary,
                    graph::ControllerSemantics semantics = graph::ControllerSemantics::Tu3Generated,
                    CommandEncoding encoding = CommandEncoding::Deferred);

    // 82592B68: physical leading foot, including the fakie inversion.
    std::uint32_t checkpoint_stance() const;
    // ==== Party Play ==== the leading foot of the natural stance riding forwards (what checkpoint_stance gives riding neither
    // switch nor fakie): 1 regular, 0 goofy.
    std::uint32_t natural_checkpoint_stance() const;
    // 82592C08 / 82B97350: save 15200; ResetToGivenStance consumes it later.
    void request_checkpoint_stance(std::uint32_t foot);
    // Initialize 82B97E38: natural basis and the CAC style (GetCACSettings 82590D20).
    void set_natural_stance(std::uint32_t natural);
    void set_customisation(std::uint32_t natural, std::uint32_t style);
    // ==== skate3-phys ==== GetCACSettings 82590B50 profile posture (1 stiff, 2 slouch, 3 buff; 0 none): the posture pose
    // the Play Begin latch adds to eligible motion trees (82678990 / 82B984C8; the Skate 2 port's Skate 3
    // skater_animation.rs set_style_preferences -> posture.set_profile). The upstream reference never set it.
    void set_posture(std::uint32_t posture) { motion.animation.posture.profile = posture <= 3u ? posture : 0u; }
    std::pair<bool, bool> stance() const { return {state.fakie(), state.mirrored()}; }
    // Actor 8259147C: the stored rig_Tpose initialization pose.
    std::vector<NativeMatrix> evaluate_initial_pose();

    // Actor Phase1/2/3 plus SetUpPhysics. GenerateActionGraphIntents has
    // completed before this call. Throws std::runtime_error with the graph
    // diagnostics (joined by '\n') exactly where the reference returns Err.
    void advance(const StockGraphs& graphs, float dt, const input::IntentMap& action_intents, AnimationPhysical physical,
                 AdditionalResetFields& reset_fields);

    std::shared_ptr<const StockAnimation> source;
    PoseEvaluator evaluator;
    action::ActionHost action;
    motion::MotionHost motion;
    Pose pose;
    std::vector<NativeMatrix> hierarchy; // this tick's hierarchy-global matrices
    PhysicsPosePacket packet;
    PacketAttributes attributes;
    graph::Controller action_controller, motion_controller;
    AnimationState state;
    std::uint64_t ticks{};
    // This tick's evaluate_pose commands (observability for the graph-level
    // parity replay; the pose above is their evaluation).
    std::vector<PoseCommand> pose_commands;

private:
    void publish_physical(const AnimationPhysical& physical);
};

} // namespace skate3::anim
