#pragma once
// ==== career story ==== the follow leader as a PHYSICAL skater (user 2026-11-17: "Physical Reda now").
//
// Retail's AI skater is an ordinary skater actor: its own board physics, its own Action / Motion graphs, fed the intents a pad
// would write by AI::PathController (Actor::GenerateActionGraphIntents 82594310 -> PathController::Update 8246FA30), plus a small
// per-tick pull of the board toward the recorded line (Skate 2: AIPhysicsInput / Skateboard::UpdateAIPathFollowing; the Skate 2
// Rust port's ai/path_controller.rs and physics/board/control/skateboard_ai_path_following.rs). The porting spec is the session
// notes' rust-ai-controller-spec.md; TU3's own path assist: tu3-ai-path-physics.md.
//
// This owner (stage 1, HOST where marked) runs:
//   - a second DeckLab (the board only: no SkaterAssembly, no DMO pool) on the shared collision world,
//   - a second GraphSkater whose pad intents are replaced by the controller's (GraphSkater::set_intent_override),
//   - the viewer's HOST owner path for the graph's pops (main.cpp, --host-air-owner: PrepareJump opens the takeoff, `jump`
//     launches through Toolkit_CalcGroundJump 82D93618, landing on wheel contact), the launch velocity then set to the line's
//     recorded one (HOST stand-in for retail's trajectory selector taking the AI path's recorded trajectory, AIPathIsUseable /
//     LaunchAIPath),
//   - on the ground the game's ground riding owner (PhysicsGround Update 82D37C88: ground_riding.hpp update_after_steering, the
//     player's main.cpp ground_update) on the ProcessInput subset it reads, with the graph's truck targets,
//   - SkeletonRootFrames (82BE0318) for the body's placement on the simulated board.
//   - the game's grind owner (2026-11-18): the player's ViewerGrind (GrindManager PreUpdate / PostUpdate, grind states 400..405
//     and Nonspecific 701, Fill / chromosome / publication) on this board, with PostInput 82DB5588 and CalcSuggestedState
//     82D8ADE8 (state_selector.hpp) choosing the grind states from the manager's investigation. Grinds are not forced by the
//     line (Rust PC: "grind entry is physics"); the pop onto the rail is still the HOST recorded launch (no trajectory selector,
//     so no KnownAir grind lock).
// Not yet: wipeouts, off-board walking (stage 3).
#include "graph_skater.hpp"
#include "grind_owner.hpp"
#include "state_selector.hpp"
#include "physical_player.hpp"
#include "air_trajectory.hpp"
#include "skeleton_root.hpp"
#include "board_animation.hpp"
#include "ground_riding.hpp"
#include "steering.hpp"
#include "offboard_owner.hpp"
#include "living_world_system.hpp"
#include "wipeout_owner.hpp"
#include "foot_ik.hpp"
#include "known_air.hpp"
#include "grind_air_adjust.hpp"
#include "skate3/camera_sweep.hpp"
#include "skate3/animation_pose.hpp"
#include "skate3/deck_lab.hpp"
#include "skate3/ground_jump.hpp"
#include "skate3/joint_builder.hpp"
#if defined(SKATE3_HAS_SKATER_DRIVES)
#include "skate3/skater_assembly.hpp"
#include "skate3/skater_spawn.hpp"
#include "skate3/skater_joints.hpp"
#endif
#include <filesystem>

#include <algorithm>
#include <cstdlib>
#include <bit>
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace skate3::viewer::physical_leader {
namespace gs = skate3::viewer::graph_skater;
namespace rf = skate3::viewer::reference;
namespace lw = skate3::viewer::living_world;
namespace bp = skate3::viewer::offboard_owner::board_pose;
namespace gr = skate3::viewer::reference::ground;
namespace gro = skate3::viewer::grind_owner;
namespace grd = skate3::viewer::reference::grind;
namespace tr = skate3::viewer::reference::trajectory;
namespace wpo = skate3::viewer::wipeout_owner;
namespace fik = skate3::viewer::reference::foot_ik;
namespace ka = skate3::viewer::reference::known_air;
namespace gaa = skate3::viewer::reference::grind_air;
using PS = skate3::viewer::reference::PhysicalStateId;

// ai_skater / physics_ai default values of the retail db.big (session notes tu3-ai-path-physics.md section 4: RECOVERED; HOST: written
// here, not read from db.big at run time yet).
struct Tuning {
    float full_turn_deg = 18.f;        // RECOVERED FED24A60BD8606F7 (TurnOnGround)
    float air_dead_deg = 2.f, air_full_deg = 10.f; // RECOVERED DD8843F793462295 / 281F55D7BB965ADC (TurnInAir 82471188)
    float push_gate_deg = 40.f;        // RECOVERED 86923C104D12B528
    float brake_gate_deg = 40.f;       // RECOVERED 8AC7C8337D661E2E
    float full_brake = 0.1f;           // RECOVERED 7E7024BDA5C28868
    float manual = 0.5f;               // RECOVERED 742E1EE3337D654E (CalculateManualIntentValue)
    float deviation_blend_distance = 1.f;  // RECOVERED: hard-coded 1.0 in CalculatePathDeviation (not an attribute in TU3)
    float off_path_distance = 2.f, off_path_min_speed = 4.f; // RECOVERED OffPathDistanceForMinimumSpeed / OffPathMinimumSpeed
    float join_distance = 0.5f, leave_distance = 1.f;        // RECOVERED JoinPathDistance / LeavePathDistance
    float off_path_flag = 0.4f;        // RECOVERED BlendToPath 8246DB50: +945 set past 0.4 m when not comfortable (only the position pull then)
    float velocity_blend = 0.5f, max_velocity_adjust = 0.2f; // RECOVERED physics_ai default +4 / +0 (UpdateAIPathFollowing 82C05EC0)
    float position_blend = 1.f, max_position_adjust = 0.02f; // RECOVERED physics_ai +12 / +8
    float heading_blend = 0.5f, max_heading_deg = 2.f;       // RECOVERED physics_ai +20 / +16
    int settle_ticks = 30;             // the Rust port's full_reset (num_frames_left_until_settled)
};

class Leader final : public lw::PhysicalLeaderIo {
public:
    static std::shared_ptr<Leader> create(const research::DeckProfile& deck, const gs::Paths& paths, const research::SkaterProfile& parts,
                                          const CollisionWorld& world, std::string& why) {
        auto graph = gs::GraphSkater::load(paths, parts, deck, why);
        if (!graph) return nullptr;
        auto leader = std::shared_ptr<Leader>(new Leader(deck, std::move(graph), world, paths.physics_mode));
        leader->deck_profile_ = deck;
        leader->parts_ = parts;
        return leader;
    }

    // The map's grind rails (main.cpp builds the player's ViewerGrind from the same lists): this leader's own grind owner on his own
    // TrajectoryWorld over the shared collision world. HOST: the static rails only (no placed park objects / props).
    void attach_grinds(const std::vector<assets::SkateRail>& rails, const std::vector<assets::SkateExtension>& extensions) {
        try {
            const auto& c = graph_->collections();
            trajectory_world_ = std::make_unique<tr::TrajectoryWorld>(world_);
            grind_ = std::make_unique<gro::ViewerGrind>(c, rails, extensions, *trajectory_world_);
            lock_distance_ = tr::grind_lock_distance(c, gs::physics_mode_key(physics_mode_));
            selector_settings_ = rf::StateSelectorSettings::load(c);
            bind_grind_board();
            std::cout << "PHYSICAL_LEADER grinds: the game's grind owner on " << grind_->provider().primitives().size()
                      << " rail primitives, lock distance " << lock_distance_ << " m" << std::endl;
        } catch (const std::exception& e) {
            std::cout << "PHYSICAL_LEADER grinds unavailable (" << e.what() << "): the recorded rail instead" << std::endl;
            grind_.reset();
        }
    }

    // The physical skater body (main.cpp --physical-skater: the player's SkaterAssembly from the same drives / rig / parents files)
    // on this leader's own board lab: his 24 parts driven toward his graph's pose every riding tick (place_skater). Without it he is
    // a board with an animated body (the HOST before 2026-11-18).
    bool attach_body(const std::filesystem::path& rig, const std::filesystem::path& parents) {
#if defined(SKATE3_HAS_SKATER_DRIVES)
        try {
            if (!parts_) return false;
            auto data = *parts_;
            auto rig_pose = research::SkaterRigPose::read(rig);
            auto top = research::SkaterJointTopology::read(parents, data);
            const auto& b = lab_.body();
            research::PoseWords root{0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0, b[4], b[5], b[6], 0};
            lab_.attach_skater(research::SkaterAssembly(std::move(data), std::move(rig_pose), std::move(top), root, deck_profile_->simulation,
                                                        research::skater_normal_culling()));
            std::cout << "PHYSICAL_LEADER body: the physical skater (24 parts, normal self-collision table) on his board lab" << std::endl;
            // The player's wipeout owner (main.cpp 5000..5019): the stock bail settings, ragdoll limits / drives / materials.
            wpo::BoneInputs bones;
            const auto& prof = lab_.skater()->profile();
            for (unsigned i = 0; i < 24; ++i) { bones.names[i] = prof.bones[i].name; bones.limit_words[i] = {prof.bones[i].words[21], prof.bones[i].words[20]}; }
            wipeout_.emplace(wpo::StockSettings::load(graph_->collections(), bones));
            wpo::verify_normal_limits(*wipeout_, *lab_.skater());
            if (!trajectory_world_) trajectory_world_ = std::make_unique<tr::TrajectoryWorld>(world_);
            std::cout << "PHYSICAL_LEADER bails: the game's wipeout owner (ragdoll, bail rules, recovery)" << std::endl;
            try { // main.cpp 4733: the skeleton IK 82BDCA38 + PostWipeoutCheck's passes on his skeleton
                const auto frames = graph_->part_physics_frames();
                std::array<fik::Frame, 24> part_frames{};
                for (unsigned i = 0; i < 24; ++i) part_frames[i] = wpo::frame_of(frames[i]);
                foot_ik_.emplace(fik::FootIk::load(graph_->collections(), graph_->bone_names(), graph_->bone_parents(), graph_->part_bones(), part_frames));
                std::cout << "PHYSICAL_LEADER foot IK: the player's skeleton IK on his body" << std::endl;
            } catch (const std::exception& e) {
                foot_ik_.reset();
                std::cout << "PHYSICAL_LEADER foot IK unavailable (" << e.what() << "): mapped parts drive" << std::endl;
            }
            return true;
        } catch (const std::exception& e) {
            std::cout << "PHYSICAL_LEADER body unavailable (" << e.what() << "): board only" << std::endl;
            return false;
        }
#else
        (void)rig; (void)parents;
        return false;
#endif
    }

    void start(const std::vector<const lw::AiPath*>& route, const std::optional<std::array<float, 16>>& spawn,
               const std::unordered_map<int, std::string>& names, bool regular) override {
        route_ = route;
        names_ = names;
        link_ = 0;
        t_ = 0.f;
        predicted_ = 0.f;
        joined_ = false;
        done_ = false;
        settle_ = tuning_.settle_ticks;
        air_ = takeoff_ = false;
        current_class_ = 0;
        manual_ = 0.f;
        held_.clear();
        fired_.clear();
        if (grinding_ && grind_) grind_->exit(board_);
        grinding_ = false;
        grind_state_ = last_state_ = PS::PhysicsGround;
        selector_ = rf::StateSelector{};
        selector_.reset_systems();
        post_ = rf::PostInputPlayer{};
        state_timer_ = time_without_wheels_ = 0.f;
        grind_shown_.clear();
        deferred_pop_ = static_cast<std::size_t>(-1);
        probe_lines_ = 40;
        recorded_launch_.reset();
        accumulator_ = 0.f;
        out_ = {};
        if (route_.empty() || route_.front()->nodes.empty()) return;
        const auto& line = *route_.front();
        if (air_trace_) { // diagnostic: the first link's airborne nodes (board / skater Z yaw and Y.y, raw)
            for (std::size_t i = 0; i < line.nodes.size(); ++i) {
                const auto& n = line.nodes[i];
                if (!(n.flags & 4) && !(i + 1 < line.nodes.size() && (line.nodes[i + 1].flags & 4))) continue;
                const auto mb = lw::pose_matrix(n.board, {0.f, 0.f, 0.f}), ms = lw::pose_matrix(n.skater, {0.f, 0.f, 0.f});
                std::cout << "AIR_NODE " << i << " t " << line.time[i] << " frames " << n.frames << " flags " << int(n.flags) << " event " << int(n.event)
                          << " | board Zyaw " << std::atan2(mb[8], mb[10]) * 57.29578f << " Z.y " << mb[9] << " Y.y " << mb[5]
                          << " | skater Zyaw " << std::atan2(ms[8], ms[10]) * 57.29578f << " Z.y " << ms[9] << " Y.y " << ms[5]
                          << " q " << n.skater[0] << ',' << n.skater[1] << ',' << n.skater[2] << ',' << n.skater[3] << std::endl;
            }
        }
        // The deck on the start slot (SpawnAIAtLocation / RepositionAI), at the line's deck height; without a slot on node 0.
        bp::M deck = rf::kIdentity;
        if (spawn) {
            const auto& m = *spawn;
            for (int c = 0; c < 4; ++c) deck[c] = {m[c * 4], m[c * 4 + 1], m[c * 4 + 2], 0.f};
        } else {
            const auto s = lw::sample_path(line, 0.f);
            const auto m = lw::pose_matrix(s.board, s.position);
            for (int c = 0; c < 4; ++c) deck[c] = {m[c * 4], m[c * 4 + 1], m[c * 4 + 2], 0.f};
            if (s.flags & 1) for (int c : {0, 2}) for (int k = 0; k < 3; ++k) deck[c][k] = -deck[c][k];
        }
        deck[3][1] = lw::sample_path(line, 0.f).position[1] + 0.02f;
        deck[3][3] = 0.f;
        wiping_ = false;
        wipe_request_.reset();
        stuck_ = not_stuck_ = stuck_before_start_ = 0;
        best_start_distance_ = 1e30f;
        place_board(deck);
        reset_body_pending_ = lab_.skater() != nullptr; // the body onto the first tick's animation (the start slot's teleport)
        if (wipeout_) { wipeout_->requests.reset_systems(); wipeout_->requests.teleport(); }
        wants_wipeout_ = wants_runout_ = teleport_pending_ = false;
        graph_->set_natural_stance(regular);
        started_ = true;
        std::cout << "PHYSICAL_LEADER start on " << route_.size() << " link(s) at " << deck[3][0] << ',' << deck[3][1] << ',' << deck[3][2]
                  << " (board physics + own graphs, AI intents; settles " << settle_ << " ticks)" << std::endl;
    }
    // The deck placed and every owner reset (Actor teleport: start slot, TeleportToNode 8246E558).
    void place_board(const bp::M& deck) {
        const auto old_deck = bp::body_matrix(lab_.board_body(6));
        lab_.reset({deck[3][0], deck[3][1], deck[3][2]});
        bp::set_board_transform(lab_, deck);
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (auto* actor = lab_.skater()) { // main.cpp drop_at: the skater root turned with the deck onto it
            const auto delta = bp::compose(bp::orthonormalize_rotation(deck), bp::inverse_rigid(old_deck));
            bp::M r0 = rf::kIdentity;
            r0[3] = {deck[3][0], deck[3][1], deck[3][2], 0.f};
            const auto r = bp::compose(delta, r0);
            research::PoseWords w{};
            for (unsigned c = 0; c < 4; ++c) for (unsigned k = 0; k < 4; ++k) w[4 * c + k] = std::bit_cast<std::uint32_t>(k == 3 ? 0.f : r[c][k]);
            actor->reset(w, deck_profile_->simulation);
        }
#endif
        lab_.enter_ground();
        lab_.restore_linear_drag();
        ground_state_ = gr::PhysicsGroundState{};
        ground_state_.human_player_2724 = false;
        manual_state_ = gr::manual::State{};
        speed_state_ = gr::SpeedModelState{};
        heading_previous_ = 0.f;
        flags_2468_ = flags_2472_ = flags_2476_ = flags_2488_ = 0u;
        time_on_ground_1352_ = signed_ground_time_1356_ = previous_spin_1360_ = time_since_input_1348_ = 0.f;
        spin_frames_1324_ = 0u;
        ground_enter(100u);
        graph_->reset_host_trackers();
        graph_->reset_reckoning({deck[2][0], deck[2][1], deck[2][2], 0.f});
        roots_ = rf::SkeletonRootFrames{};
        // the root at the placed deck until the first skeleton update (an identity root put him at the world origin for the teleport
        // tick: the follow distance read ~390 m and the retail graph's distance failure fired, run fix22)
        roots_.animation_to_world = rf::kIdentity;
        roots_.animation_to_world[3] = {deck[3][0], deck[3][1], deck[3][2], 0.f};
        roots_.world_to_animation = rf::inverse_rigid(roots_.animation_to_world);
        roots_.initialize_heading = true;
        board_animation_ = rf::BoardAnimation{};
        prepared_jump_ = {};
        last_ = gs::TickOutput{};
    }

    void update(float dt, bool pinned, const std::optional<std::array<float, 3>>& follower, bool follower_wiping, const Band& band) override {
        if (!started_) return;
        accumulator_ += dt;
        int ticks = 0;
        while (accumulator_ >= kTick && ticks < 4) { accumulator_ -= kTick; ++ticks; tick(pinned, follower, follower_wiping, band); }
        if (ticks == 4) accumulator_ = 0.f;
        publish();
    }
    const Output& output() const override { return out_; }
    const Tuning& tuning() const { return tuning_; }
    Tuning& tuning() { return tuning_; }

private:
    static constexpr float kTick = 1.f / 60.f;
    static constexpr float kPopLatency = 13.f / 60.f; // Trick pulse -> `jump` attribute on the stock graph (run phys1: 12 ticks) + the launch tick
    using V3 = std::array<float, 3>;
    static float f(std::uint32_t w) { return std::bit_cast<float>(w); }
    static float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    static V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
    static float length(const V3& a) { return std::sqrt(dot(a, a)); }
    static float wrap(float a) { return std::remainder(a, 6.2831853f); }
    static float yaw(const V3& v) { return std::atan2(v[0], v[2]); }

    Leader(const research::DeckProfile& deck, std::unique_ptr<gs::GraphSkater> graph, const CollisionWorld& world, std::size_t mode)
        : lab_(deck), graph_(std::move(graph)), world_(world), physics_mode_(mode) {
        board_animation_settings_ = rf::BoardAnimationSettings::load(graph_->collections());
        try { // KnownAir 201 (the AI path's trajectory): its spin / alignment settings (main.cpp 5252)
            known_air_settings_ = ka::Settings::load(graph_->collections());
            known_air_mode_ = ka::ModeSettings::load(graph_->collections(), gs::physics_mode_key(physics_mode_));
            grind_air_settings_ = gaa::Settings::load(graph_->collections()); // GrindAirAdjust Settings 82D72B40
        } catch (const std::exception& e) { std::cout << "PHYSICAL_LEADER KnownAir settings unavailable (" << e.what() << ")" << std::endl; }
        { // diagnostic: SKATE3_LEADER_BAIL_AT=<tick> forces a wipeout request on that board tick (tests the respawn)
            char* v = nullptr; std::size_t n = 0;
            if (_dupenv_s(&v, &n, "SKATE3_LEADER_BAIL_AT") == 0 && v) { bail_at_ = std::strtoull(v, nullptr, 10); }
            std::free(v);
            v = nullptr;
            if (_dupenv_s(&v, &n, "SKATE3_LEADER_AIR_TRACE") == 0 && v) air_trace_ = std::string(v) == "1";
            std::free(v);
        }
        // The game's ground owner (the player's settings: physics_ground of the mode, the smooth surface; DeckForceYOffset).
        try {
            ground_settings_ = gr::Settings::load(graph_->collections(), gs::physics_mode_key(physics_mode_), "smooth");
            lab_.set_force_point_y_offset(ground_settings_->force_point_y_offset);
            wheel_material_ = {ground_settings_->wheel_material[0], ground_settings_->wheel_material[1], ground_settings_->wheel_material[2]};
            ground_state_.human_player_2724 = false; // ctor 82D37358: an AI actor
        } catch (const std::exception& e) {
            std::cout << "PHYSICAL_LEADER ground owner unavailable (" << e.what() << "): the graph's push velocity instead" << std::endl;
            ground_settings_.reset();
        }
    }

    // ---- the line: route links, positions and velocities by recorded seconds
    const lw::AiPath& line() const { return *route_[link_]; }
    // The line point `ahead` seconds after `t` on the current link, running on into the next links.
    lw::AiPathSample sample_ahead(float t, float ahead, V3* velocity = nullptr) const {
        std::size_t k = link_;
        float s = t + ahead;
        while (s > route_[k]->seconds() && k + 1 < route_.size()) { s -= route_[k]->seconds(); ++k; }
        const auto& path = *route_[k];
        s = std::clamp(s, 0.f, path.seconds());
        if (velocity) {
            const auto& n = path.nodes[lw::node_at(path, s)];
            *velocity = {n.velocity[0] * 60.f, n.velocity[1] * 60.f, n.velocity[2] * 60.f};
        }
        return lw::sample_path(path, s);
    }
    // The spatial projection of `p` onto the line near `t` (the approximated node, path.rs approximated_node_index): the nearest point of
    // the segments around t's node, as recorded seconds; `distance` the metres from it.
    float project(const V3& p, float t, float& distance) const {
        const auto& path = line();
        const auto n = path.nodes.size();
        if (n < 2) { distance = length(sub(p, path.nodes.front().position)); return 0.f; }
        const std::size_t i = lw::node_at(path, t);
        const std::size_t lo = i > 0 ? i - 1 : 0, hi = std::min(n - 2, i + 4);
        float best = 1e30f, best_t = t;
        for (std::size_t j = lo; j <= hi; ++j) {
            const auto& a = path.nodes[j].position;
            const auto& b = path.nodes[j + 1].position;
            const V3 ab = sub(b, a), ap = sub(p, a);
            const float l2 = dot(ab, ab);
            const float r = l2 > 1e-6f ? std::clamp(dot(ap, ab) / l2, 0.f, 1.f) : 1.f;
            const V3 q{a[0] + ab[0] * r, a[1] + ab[1] * r, a[2] + ab[2] * r};
            const float d = length(sub(p, q));
            if (d < best) { best = d; best_t = path.time[j] + r * (path.time[j + 1] - path.time[j]); }
        }
        distance = best;
        return best_t;
    }
    std::string name_of(int trick) const { const auto i = names_.find(trick); return i == names_.end() ? std::string() : i->second; }
    float manual_value(const lw::AiPathNode& n) const {
        const auto name = name_of(n.trick);
        return name.find("nose") != std::string::npos ? tuning_.manual : -tuning_.manual;
    }

    // ---- one 60 Hz tick
    void tick(bool pinned, const std::optional<std::array<float, 3>>& follower, bool follower_wiping, const Band& band) {
        lab_.clear_forces(); // GeneralUpdate 82C02360: the board force queue is cleared once per frame
        if (foot_ik_ && lab_.skater()) { foot_lines_processed_ = foot_lines_player_; foot_lines_pending_ = fik::foot_queries(physical_parts()); }
        const auto& d = lab_.body();
        const V3 position{f(d[4]), f(d[5]), f(d[6])}, velocity{f(d[8]), f(d[9]), f(d[10])};
        const float flip = last_.board_flipped ? -1.f : 1.f;
        V3 forward{f(d[24]) * flip, 0.f, f(d[26]) * flip};          // the effective deck Z, flattened
        { const float l = length(forward); if (l > 1e-4f) for (auto& v : forward) v /= l; }
        V3 push = forward;
        if (last_.riding_fakie) for (auto& v : push) v = -v;         // ACT:119 push_direction: negated riding fakie
        const float speed = dot(velocity, push);

        // The approximated / predicted points (update_nodes, PC:1331).
        float off = 0.f;
        float approx = project(position, std::max(t_, predicted_ - 2.f * kTick), off);
        if (wiping_) approx = t_; // while wiping out the route position is held (the body / free board are off the line): the respawn
        else if (approx >= line().seconds() - 2.f * kTick && link_ + 1 < route_.size()) { // the link's end: the next link (FindNewPath on the route)
            ++link_;
            approx = project(position, 0.f, off);
            predicted_ = -1.f; // the crossing window starts at the new link's beginning
            if (grinding_ && !grind_) end_grind("link end");
        }
        if (!wiping_ && link_ + 1 >= route_.size() && approx >= line().seconds() - 2.f * kTick) done_ = true;
        t_ = approx;
        off_ = off;
        const auto& node = line().nodes[lw::node_at(line(), t_)];
        // calculate_path_width_ratio (PC:1704): the width on the side the deck is on (left / right of the line's direction), and the
        // narrowest over the next four nodes for the comfortable test. Units 1/50 m (width_left byte 37, width_right byte 38).
        float width = 0.5f, narrowest = 0.5f;
        {
            V3 dir{node.velocity[0], 0.f, node.velocity[2]};
            const auto at = lw::sample_path(line(), t_).position;
            const V3 offset = sub(position, at);
            const bool left = dir[2] * offset[0] - dir[0] * offset[2] > 0.f; // cross(dir, up) . offset < 0 with +X the line's left
            const auto side = [&](const lw::AiPathNode& n) { const float w = static_cast<float>(left ? (n.width & 0xFF) : (n.width >> 8)) * 0.02f; return w > 1e-4f ? w : 0.5f; };
            width = side(node);
            narrowest = width;
            const std::size_t i = lw::node_at(line(), t_);
            for (std::size_t j = i + 1; j < line().nodes.size() && j <= i + 4; ++j) narrowest = std::min(narrowest, side(line().nodes[j]));
        }
        narrowest_ = narrowest;
        if (joined_ && off > width && off > tuning_.leave_distance) { joined_ = false; std::cout << "PHYSICAL_LEADER left the line (" << off << " m off, width " << width << ")" << std::endl; }
        if (!joined_ && (t_ > 1e-3f) && (off < width || off < tuning_.join_distance)) {
            joined_ = true;
            std::cout << "PHYSICAL_LEADER joined the line at link " << link_ << " t " << t_ << " (" << off << " m off)" << std::endl;
        }

        // Rubber band (CalculateRubberBandingForFollow 8246F300, PC:1286).
        float band_scalar = 0.f;
        if (follower && band.max > band.min) {
            const V3 o = sub(*follower, position);
            const float dist = length(o);
            if (dist > band.min) band_scalar = dist >= band.max ? 1.f : (dist - band.min) / (band.max - band.min);
            if (dot(push, o) < 0.f) band_scalar = -band_scalar;
            if (follower_wiping && band_scalar - band.wipeout >= 0.f) band_scalar = band.wipeout;
        }
        const auto adjusted = [&](float desired) { return desired * (1.f + band.scale * band_scalar); };

        // The predicted point: one frame ahead at the adjusted speed (update_predicted_node, PC:1773).
        V3 node_velocity{};
        sample_ahead(t_, 0.f, &node_velocity);
        const float line_speed = length(node_velocity);
        const float frames = line_speed > 1e-3f ? adjusted(line_speed) / line_speed : 1.f;
        const float last_predicted = predicted_;
        predicted_ = t_ + frames * kTick;
        last_frames_ = frames;

        // Look-aheads: 2 frames (heading), 30 (speed), 45 (steering target).
        const auto soon = sample_ahead(t_, 2.f * kTick);
        V3 speed_velocity{};
        sample_ahead(t_, 30.f * kTick, &speed_velocity);
        const auto far_point = sample_ahead(t_, 45.f * kTick);

        // Deviation (calculate_path_deviation, PC:1860): the signed angle from the push direction to the line's heading two frames
        // ahead and to the 45-frame point; their mean near the line.
        const lw::Mat4 hm = lw::pose_matrix(soon.board, {0.f, 0.f, 0.f});
        V3 heading{hm[8], 0.f, hm[10]};
        if (soon.flags & 1) for (auto& v : heading) v = -v;
        if (joined_ && dot(heading, push) < 0.f) for (auto& v : heading) v = -v;
        const float along = wrap(yaw(heading) - yaw(push));
        V3 to_far = sub(far_point.position, position);
        to_far[1] = 0.f;
        const float toward = dot(to_far, to_far) > 1e-5f ? wrap(yaw(to_far) - yaw(push)) : along;
        const float deviation = off >= tuning_.deviation_blend_distance ? toward : (along + toward) * 0.5f;

        // HandleWipeouts / UpdateWipingOut 8246EA90 / UpdateSettling, the stuck counters (update_approximated_node) and the wipeout
        // requests (stuck, the grind owner's requests); while wiping or settling Update() is not run (no intents).
        if (!wiping_ && settle_ <= 0 && !pinned) count_stuck(last_t_, last_frames_, off);
        last_t_ = t_;
        if (bail_at_ && lab_.ticks() == *bail_at_ && !wiping_) { wipe_request_ = "SKATE3_LEADER_BAIL_AT (test)"; bail_at_.reset(); }
        if (!wiping_ && wipe_request_) begin_wipeout(*wipe_request_);
        wipe_request_.reset();
        if (wiping_ && update_wiping_out()) return; // teleported: this tick ends at the respawn node
        anim::input::IntentMap intents;
        std::string sig;
        const bool active = !pinned && settle_ <= 0 && !wiping_;
        if (settle_ > 0 && !air_ && !wiping_) {
            --settle_;
            // the counter reaching 1: the respawn node's recorded velocity x 0.5 (RESPAWN_ON_PATH_VELOCITY_SCALAR) when the deck is on
            // the node (within 5 cm, 1 cm at node 0)
            if (settle_ == 1) {
                const std::size_t i = lw::node_at(line(), t_);
                const auto& n = line().nodes[i];
                const float r = i == 0 ? 0.01f : 0.05f;
                const V3 e = sub(position, n.position);
                if (!(n.flags & 8) && dot(e, e) < r * r) {
                    lab_.set_linear_velocity({n.velocity[0] * 30.f, n.velocity[1] * 30.f, n.velocity[2] * 30.f});
                    std::cout << "PHYSICAL_LEADER settled: node velocity x 0.5 at tick " << lab_.ticks() << std::endl;
                }
            }
        }
        if (active && (!air_ || takeoff_) && !grinding_) { // the board on the ground (skateboard_airborne false), the pop's wind-up included
            // Turn (TurnOnGround 82471070): Turn = BodySpin = KickTurn = -sign(dev) min(1, |dev| / full).
            const float full = tuning_.full_turn_deg * 0.017453293f;
            float turn = std::min(1.f, std::fabs(deviation) / full);
            if (deviation > 0.f) turn = -turn;
            if (turn != 0.f) { intents.insert("Turn", turn); intents.insert("BodySpin", turn); intents.insert("KickTurn", turn); }
        }
        // Air turning (TurnInAir 82471188, generate_turn_intents_air): the skeleton root's Z against the RECORDED skater orientation two
        // frames ahead about the root's up; nothing inside AirTurnDeadZone (2 deg), full at AirFullTurn (10 deg). HOST: the recorded
        // orientation is taken relative to the take-off (the root yaw then + the recording's turn since), which also covers the
        // player_is_flipped negation and the actor binding's constant offset.
        if (!air_ || takeoff_ || grinding_) { // skateboard_airborne: from the launch on (not the pop's wind-up on the ground)
            if (air_ref_ && !takeoff_) { // diagnostic: the recording's turn over this air against the root's
                const auto& rz = roots_.animation_to_world[2];
                const auto m = lw::pose_matrix(sample_ahead(t_, 0.f).skater, {0.f, 0.f, 0.f});
                std::cout << "PHYSICAL_LEADER air turn: recorded " << wrap(std::atan2(m[8], m[10]) - (*air_ref_)[1]) * 57.29578f << " deg, root "
                          << wrap(std::atan2(rz[0], rz[2]) - (*air_ref_)[0]) * 57.29578f << " deg at tick " << lab_.ticks() << (grinding_ ? " (onto a rail)" : "") << std::endl;
            }
            air_ref_.reset();
            board_adjust_.reset();
        } else {
            const auto& rz = roots_.animation_to_world[2];
            const float root_yaw = std::atan2(rz[0], rz[2]);
            const auto skater_yaw = [&](const lw::AiPathSample& smp) { const auto m = lw::pose_matrix(smp.skater, {0.f, 0.f, 0.f}); return std::atan2(m[8], m[10]); };
            if (!air_ref_) {
                air_ref_ = std::array<float, 2>{root_yaw, skater_yaw(sample_ahead(t_, 0.f))};
                board_adjust_ = required_board_adjust_for_landing(); // update_airborne_status: took off
            }
            if (active) {
                const float desired = (*air_ref_)[0] + wrap(skater_yaw(soon) - (*air_ref_)[1]);
                const float angle = wrap(desired - root_yaw);
                const float dead = tuning_.air_dead_deg * 0.017453293f, excess = std::fabs(angle) - dead;
                if (excess > 0.f) {
                    const float range = tuning_.air_full_deg * 0.017453293f - dead;
                    float turn = excess >= range ? 1.f : excess / range;
                    if (angle > 0.f) turn = -turn;
                    intents.insert("Turn", turn); intents.insert("BodySpin", turn); intents.insert("KickTurn", turn);
                    sig += 's';
                }
            }
        }

        if (air_trace_) { // diagnostic SKATE3_LEADER_AIR_TRACE=1: the headings through each air and 12 ticks after it
            if (air_ || grinding_) air_trace_tail_ = 12;
            if (air_trace_tail_ > 0) {
                if (!air_ && !grinding_) --air_trace_tail_;
                const auto& rz = roots_.animation_to_world[2];
                const auto now = sample_ahead(t_, 0.f);
                const auto ms = lw::pose_matrix(now.skater, {0.f, 0.f, 0.f}), mb = lw::pose_matrix(now.board, {0.f, 0.f, 0.f});
                const auto deg = [](float r) { return r * 57.29578f; };
                std::cout << "AIR_TRACE tick " << lab_.ticks() << ' ' << (grinding_ ? "grind" : air_ ? (takeoff_ ? "takeoff" : "air") : "ground")
                          << " root " << deg(std::atan2(rz[0], rz[2])) << " deck " << deg(std::atan2(f(d[24]), f(d[26]))) << " flipped " << last_.board_flipped
                          << " fakie " << last_.riding_fakie << " | rec skater " << deg(std::atan2(ms[8], ms[10])) << " rec board " << deg(std::atan2(mb[8], mb[10]))
                          << " rec flags " << int(now.flags) << " | Turn " << intents.get("Turn").value_or(0.f) << " BodySpin " << intents.get("BodySpin").value_or(0.f)
                          << " | spin " << last_.ground.spin_2672 << " bodyspin2640 " << last_.body_spin_2640 << " airspin " << last_.air_spin_speed
                          << " tree " << last_.tree << std::endl;
            }
        }

        // Tricks (CheckForImpendingTrick 824691A0, GenerateTrickIntents 8246A2E0, GeneratePerFrameTrickIntents 824696B8).
        const auto& nodes = line().nodes;
        std::size_t impending = nodes.size();
        for (std::size_t j = lw::node_at(line(), t_) + 1; j < nodes.size() && line().time[j] - t_ < 1.f; ++j)
            if (nodes[j].event == 1) { impending = j; break; }
        if (off > 3.f) impending = nodes.size();
        if (impending < nodes.size() && fired_.count(link_ * 100000 + impending)) impending = nodes.size(); // started early (kPopLatency)
        bool pushed = false;
        if (active) { // the trick nodes the predicted point crossed this tick (trick_node_crossed: the latest; a pop only on the ground)
            std::optional<std::size_t> crossed;
            for (std::size_t j = 0; j < nodes.size(); ++j) {
                if (nodes[j].event != 1 && nodes[j].event != 2) continue;
                // A pop is started so that the graph's launch (its `jump` attribute, kPopLatency after the Trick pulse: the anticipation
                // tree's FromAntic pop) falls on the recording's first airborne node; HOST timing for retail's trajectory launch.
                float when = line().time[j];
                if (nodes[j].event == 1 && (nodes[j].trick_class == 1 || nodes[j].trick_class == 2))
                    for (std::size_t k = j; k < nodes.size() && line().time[k] - line().time[j] < 1.f; ++k)
                        if (nodes[k].flags & 4) { when = std::max(line().time[j] - 0.5f, line().time[k] - kPopLatency); break; }
                if (air_ && nodes[j].event == 1 && (nodes[j].trick_class == 1 || nodes[j].trick_class == 2)) {
                    // HOST: a pop crossed in the air (this leader reached the rail later than the recording: no KnownAir lock) waits for
                    // the board to be on something (ground or rail) instead of being lost; retail's AI is on the rail by then.
                    if (when > last_predicted && when <= predicted_ && !fired_.count(link_ * 100000 + j)) deferred_pop_ = link_ * 100000 + j;
                    continue;
                }
                if (when > last_predicted && when <= predicted_ && fired_.insert(link_ * 100000 + j).second) crossed = j;
            }
            const bool settled = grinding_ ? grind_ticks_ >= 8 : since_air_ >= 3;
            if (!crossed && !air_ && settled && deferred_pop_ / 100000 == link_ && deferred_pop_ % 100000 < nodes.size()) {
                const std::size_t j = deferred_pop_ % 100000;
                if (t_ - line().time[j] > 0.6f) std::cout << "PHYSICAL_LEADER deferred pop dropped (" << (t_ - line().time[j]) << " s late)" << std::endl;
                else if (fired_.insert(deferred_pop_).second) {
                    crossed = j;
                    std::cout << "PHYSICAL_LEADER deferred pop (crossed in the air) fired " << (t_ - line().time[j]) << " s after its node" << std::endl;
                }
                deferred_pop_ = static_cast<std::size_t>(-1);
            }
            if (crossed) start_trick(*crossed, intents, deviation, sig);
        }
        if (active && current_class_ == 4 /* grab or slide: held until EndTrick */) for (const auto& [k, v] : held_) intents.insert(k, v);
        if (active && !air_ && !grinding_) {
            // Speed (GenerateSpeedIntents 8246BAA8): the recorded speed 30 frames ahead, rubber-banded.
            float desired = length(speed_velocity);
            if (off > tuning_.off_path_distance) desired = std::max(desired, tuning_.off_path_min_speed);
            const float target = adjusted(desired);
            const float gradient = [&] { const V3 dlt = sub(sample_ahead(t_, 30.f * kTick).position, position); const float run = std::hypot(dlt[0], dlt[2]); return run > 1e-3f ? dlt[1] / run : 0.f; }();
            const bool approaching_trick = impending < nodes.size() && (line().time[impending] - t_) * 60.f < 40.f;
            if (speed < target) { // GeneratePushIntents 82469790
                const bool blocked = current_class_ == 4 || current_class_ == 8 || dot(node_velocity, push) < 0.f;
                float fraction = approaching_trick && speed > 2.f ? 0.3f : 0.95f;
                if (gradient < -0.22f) fraction *= 0.3f;
                if (!blocked && speed < fraction * target && std::fabs(deviation) < tuning_.push_gate_deg * 0.017453293f) {
                    const bool right = last_.ground.mirrored_2476_bit2 != last_.riding_fakie;
                    intents.insert(right ? "RightPush" : "LeftPush", 1.f);
                    intents.insert("NewPush", 1.f);
                    intents.insert("Pushing", 1.f);
                    pushed = true;
                    sig += 'P';
                }
            } else { // GenerateBrakeIntents 8246B810
                float fraction = 0.3f;
                if (gradient > 0.22f) fraction *= 0.4f;
                const float braking = speed * fraction;
                if (braking > target && std::fabs(deviation) < tuning_.brake_gate_deg * 0.017453293f) {
                    const float amount = std::min(1.f, (braking - target) / tuning_.full_brake);
                    intents.insert(current_class_ == 8 ? "ManualBrake" : "Brake", amount);
                    sig += 'B';
                }
            }
            // Anticipation for the whole impending window of a pop (AnticMag 1, AnticAngle 0 / pi for a nollie), not while pushing.
            if (impending < nodes.size() && (nodes[impending].trick_class == 1 || nodes[impending].trick_class == 2) && !pushed
                && std::fabs(deviation) < 0.7853982f && current_class_ != 8) {
                const auto name = name_of(nodes[impending].trick);
                intents.insert("AnticMag", 1.f);
                intents.insert("AnticAngle", !name.empty() && (name[0] == 'n' || name[0] == 'N') ? 3.14159265f : 0.f);
                sig += 'A';
            } else if ((node.flags & 2) && !pushed && current_class_ == 0) intents.insert("Crouch", 1.f);
        }
        // Manual: held in the manual; impending while airborne (or just landed) with the board adjust for it.
        if (active) {
            if (current_class_ == 8 && manual_ != 0.f) { intents.insert("Manual", manual_); sig += 'M'; }
            // HOST: once begun in the air it is held to the manual node (the recording reaches it some ticks after this leader's landing;
            // dropping it in between took the graph out of the manual it landed in).
            else if (impending < nodes.size() && nodes[impending].trick_class == 8 && (air_ || since_air_ < 5 || manual_pending_ == link_ * 100000 + impending)) {
                manual_pending_ = link_ * 100000 + impending;
                const float v = manual_value(nodes[impending]);
                intents.insert("Manual", v);
                if (air_) { intents.insert("BoardAdjustAngle", v > 0.f ? -2.677f : 0.257f); intents.insert("BoardAdjustMag", std::fabs(v)); }
                sig += 'm';
            }
        }
        // generate_turn_intents_air's else branch: has_landing_node_been_found && is_board_adjust_required -> SetBoardAdjust
        if (active && air_ && !takeoff_ && !grinding_ && board_adjust_ && !intents.contains("BoardAdjustAngle")) {
            intents.insert("BoardAdjustAngle", (*board_adjust_)[0]);
            intents.insert("BoardAdjustMag", (*board_adjust_)[1]);
            sig += 'b';
        }
        for (const auto& [k, v] : pulses_) intents.insert(k, v);
        pulses_.clear();
        if (air_) sig += '^';

        // ---- the graphs
        graph_->set_intent_override(intents);
        const bool teleport_tick = teleported_;
        teleported_ = false;
        auto phase = wiping_ || teleport_tick ? gs::PhysicalPhase::wipeout : air_ ? (takeoff_ ? gs::PhysicalPhase::takeoff : gs::PhysicalPhase::air) : gs::PhysicalPhase::ground;
        // A grind: the grind state's PhysOut (state 400, the grind's animation name: MotionGraph OnBoard.Grinding.<NAME>) and its
        // reckoning call (the rail's heading, world up). HOST: retail's grind owner selects the family / approach / balance.
        std::optional<gs::PhysicalPublication> publication;
        std::optional<gs::GrindReckoningCall> grind_call;
        if (grind_) {
            // The completed solve's grind publication (main.cpp graph_tick): chromosome 82DEE508 + contact conditioner 82DF0640 with
            // the deck part and effective forward, then the Grinds PhysOut fields and the state's reckoning call for this graph tick.
            gro::ViewerGrind::CompletedPose pose;
            pose.deck_right = deck_v4(16);
            pose.deck_forward = deck_v4(24);
            pose.deck_position = pose.deck_com = deck_v4(4);
            const float sign = last_.board_flipped ? -1.f : 1.f;
            pose.effective_forward = {f(d[24]) * sign, f(d[25]) * sign, f(d[26]) * sign, 0.f};
            pose.riding_fakie = last_.riding_fakie; // HOST: no physical feet (parts 19 / 15) on a board-only leader
            pose.prepare_jump_439 = (flags_2468_ & 0x0020'0000u) != 0u;
            grind_->condition(rf::state_value(mapped()), pose);
            auto call = grind_->take_call();
            if (grinding_) {
                phase = gs::PhysicalPhase::grind;
                publication.emplace();
                publication->state_16 = rf::state_value(grind_state_);
                grind_->publish(*publication, false, false);
                grind_call = call;
                const auto name = grind_->name();
                if (name != grind_shown_) {
                    grind_shown_ = name;
                    std::cout << "PHYSICAL_LEADER grinding " << (name.empty() ? std::string("(none)") : name) << " state " << rf::state_value(grind_state_)
                              << " family " << grind_->output().words_136_140[0] << " at tick " << lab_.ticks() << std::endl;
                }
            }
        }
        if (wiping_ || teleport_tick || wants_wipeout_ || wants_runout_) { // WipeoutGround 300, Teleporting 702 on the tick after the
            if (!publication) { publication.emplace(); publication->state_16 = rf::state_value(mapped()); } // teleport, the IsWipeout /
            if (wiping_ || teleport_tick) publication->state_16 = teleport_tick ? 702u : 300u;                // IsRunout of the completed tick
            publication->state_59 = (flags_2468_ & 0x0004'0000u) != 0u;
            publication->state_65 = wants_wipeout_;
            publication->state_78 = wants_runout_;
            if (wiping_ && wipe_fill_) {
                const auto& w = *wipe_fill_;
                publication->wipeout_over_599 = w.over_599; publication->wipeout_collision_time_144 = w.collision_time_144;
                publication->wipeout_no_support_time_548 = w.no_support_time_548; publication->wipeout_profile_148 = w.profile_148;
                publication->wipeout_below_surface_82 = w.below_surface_82; publication->wipeout_hips_right_angle_496 = w.hips_right_angle_496;
                publication->wipeout_hips_up_angle_500 = w.hips_up_angle_500; publication->state_83 = true;
                publication->collision_3483 = w.imminent_surface_twelve_3483; publication->collision_predicted_64_y = w.predicted_position_64[1];
            }
        } else if (grinding_ && !grind_) {
            phase = gs::PhysicalPhase::grind;
            publication.emplace();
            publication->state_16 = 400u;
            publication->grind_name_156 = anim::encode_name(grind_name_).words;
            publication->grind_scorable_152 = grind_scorable_;
            publication->grind_family_136 = 0u;
            publication->grind_contact_318_322 = true;
            V3 rail{};
            sample_ahead(predicted_, 0.f, &rail);
            rail[1] = 0.f;
            const float l = length(rail);
            V3 rail_heading = l > 1e-3f ? V3{rail[0] / l, 0.f, rail[2] / l} : V3{f(d[24]), 0.f, f(d[26])};
            if (rail_heading[0] * f(d[24]) + rail_heading[2] * f(d[26]) < 0.f) for (auto& v : rail_heading) v = -v;
            grind_call = gs::GrindReckoningCall{{0.f, 1.f, 0.f, 0.f}, {rail_heading[0], 0.f, rail_heading[2], 0.f}, 1.f, false, false, false};
        }
        gs::TickOutput out;
        try {
            const auto known_air_call = known_air_reckoning(phase);
            out = graph_->tick(lab_, phase, gs::Pads{}, 0, std::nullopt, publication ? &*publication : nullptr, known_air_call ? &*known_air_call : nullptr,
                               grind_call ? &*grind_call : nullptr);
        } catch (const std::exception& e) {
            std::cout << "PHYSICAL_LEADER graph stopped: " << e.what() << std::endl;
            started_ = false;
            return;
        }
        // Ground: the graph's own truck targets (the ported steering) and its push (82D948B8 speed change, HOST velocity).
        // The engine step drives the trucks with the previous tick's targets (TU3, as the player: main.cpp truck_targets_applied).
        if (!air_) lab_.set_truck_targets({std::bit_cast<std::uint32_t>(truck_applied_[0]), std::bit_cast<std::uint32_t>(truck_applied_[1])});
        truck_applied_ = out.truck_targets;
        if (wiping_) { wiping_tick(out); return; }
        if (wipeout_) {
            effective_192_ = roots_.animation_to_world; // Processed192: the previous root, X/Z negated under 2476 bit 2 (main.cpp 6770)
            if (out.ground.mirrored_2476_bit2) for (const unsigned c : {0u, 2u}) for (auto& lane : effective_192_[c]) lane = -lane;
            deck_forward_96_ = deck_v4(24);
        }
        if (teleport_tick) std::cout << "PHYSICAL_LEADER teleport tick: graph " << out.tree << std::endl;
        if (reset_body_pending_) { update_roots(out, true); reset_skater_to_animation(out); reset_body_pending_ = false; }
        process_input(out);
        if (wipeout_) {
            flags_2468_ |= out.wipeout_flags_2468; flags_2472_ |= out.wipeout_flags_2472; flags_2484_ = out.wipeout_flags_2484;
            if (teleport_pending_) flags_2472_ |= 0x0004'0000u;
        }
        if (grind_) select_state(out);
        // CalcSuggestedState's wipeout (Processed2468 bit 18: the graph's Wipeout attribute from the published IsWipeout, or the grind
        // engagement) -> WipeoutGround 300 this tick.
        if (wipeout_ && (flags_2468_ & 0x0004'0000u) != 0u && !wiping_) {
            std::string reasons;
            for (std::size_t r = 0; r < wipeout_->requests.reasons.size(); ++r) if (wipeout_->requests.reasons[r]) reasons += (reasons.empty() ? "" : ",") + std::to_string(r);
            begin_wipeout("physics: requests " + (reasons.empty() ? std::string("none") : reasons));
            wiping_tick(out);
            return;
        }
        if (wipeout_) wipeout_->requests.clear_after_selection();
        if (!ground_settings_ && out.push_velocity) { const auto& v = *out.push_velocity; lab_.add_velocity({v[0], v[1], v[2]}); }
        if (ground_settings_ && !air_ && !grinding_) ground_update(out);
        prepare_jump(out);
        // The HOST owner's pop (main.cpp --host-air-owner): PrepareJump opens the takeoff, `jump` launches.
        if (!air_ && !grinding_ && (out.jump.prepare_jump || out.jump.jump)) {
            ground_exit();
            lab_.enter_air();
            air_ = takeoff_ = true;
            takeoff_tick_ = lab_.ticks();
        }
        apply_grind_air(out);
        if (grind_ && grinding_) grind_update(out);
        else {
            update_roots(out, !air_);
            if (!air_) capture_board_error();
            else {
                hook_from_animation(out, takeoff_);
                if (takeoff_ && out.jump.jump) launch(out);
                if (takeoff_ && !out.doing_trick && lab_.ticks() > takeoff_tick_) land("no pop");
            }
        }
        if (grind_) (void)grind_->fill(rf::state_value(mapped())); // Grinds PhysOut: reset 82DE3518 + grind Fill 82D40EA0
        end_line_tests();
        place_skater(out);
        // The line pull (AIPhysicsInput, Skateboard::UpdateAIPathFollowing): on the ground once joined, the deck velocity toward the
        // predicted point's recorded velocity (rubber-banded) every tick; outside 0.6 of the width also toward the line itself.
        if (active && joined_ && !air_ && !grinding_) assist(position, velocity, off, width, frames);
        if ((current_class_ == 8 || intents.contains("Manual")) && out.tree != last_.tree) // a manual's states (diagnostic)
            std::cout << "PHYSICAL_LEADER manual tick " << lab_.ticks() << " tree " << out.tree << " state " << out.state << " Manual "
                      << intents.get("Manual").value_or(0.f) << " air " << air_ << " speed " << speed << " off " << off << " joined " << joined_
                      << " line speed " << line_speed << " pitch " << std::asin(std::clamp(f(lab_.body()[25]), -1.f, 1.f)) * 57.29578f
                      << " balance " << out.ground.balance_2720 << " wheels " << wheel_count_ << " target " << manual_state_.target_angle * 57.29578f
                      << " measured " << manual_state_.measured_angle * 57.29578f << " correction " << manual_state_.angular_correction << std::endl;
        last_ = out;
        sig_ = sig;
        // HOST stand-in for KnownAir (201) on the AI path's trajectory: the deck kept on the launched ballistic path to the recorded
        // flight's end (the animated board's hook otherwise lifts it ~0.6 m over a ledge), until then or the first contact / grind.
        if (flight_ && air_ && !takeoff_ && !grinding_) {
            const float t = static_cast<float>(lab_.ticks() - flight_->tick + 1) * kTick;
            if (t > flight_->seconds + 0.1f) flight_.reset();
            else {
                const auto& b = lab_.body();
                const V3 p{flight_->p0[0] + flight_->v0[0] * t, flight_->p0[1] + flight_->v0[1] * t - 4.9f * t * t, flight_->p0[2] + flight_->v0[2] * t};
                lab_.set_linear_velocity({(p[0] - f(b[4])) / kTick, (p[1] - f(b[5])) / kTick, (p[2] - f(b[6])) / kTick});
            }
        } else if (!air_ || grinding_) flight_.reset();
        capture_com_before();
        lab_.tick(world_);
        wipeout_post_physics(out);
        foot_ik_post_physics();
        state_timer_ += lab_.timestep();
        if (grinding_ && !grind_) run_grind(frames);
        if (air_) { since_air_ = 0; }
        else ++since_air_;
        grind_ticks_ = grinding_ ? grind_ticks_ + 1 : 0;
        if (air_ && !takeoff_ && lab_.ticks() > launch_tick_ + 10) {
            bool wheels = false;
            for (const auto& c : lab_.last_contacts()) wheels = wheels || (c.body_a < 4 && c.normal.y > 0.5f);
            if (wheels) land("landed");
        }
    }

    void start_trick(std::size_t k, anim::input::IntentMap& intents, float deviation, std::string& sig) {
        const auto& n = line().nodes[k];
        if (n.event == 2) { current_class_ = 0; manual_ = 0.f; held_.clear(); if (grinding_ && !grind_) end_grind("EndTrick"); return; }
        if (grinding_ && !grind_) end_grind("next trick");
        current_class_ = n.trick_class;
        manual_ = 0.f;
        held_.clear();
        const auto name = name_of(n.trick);
        switch (n.trick_class) {
        case 1: case 2: { // the pop: one tick of Trick + the gesture + GestureSpeed + TrickHeight + DontMirrorTrick (SetTrickIntent)
            std::string gesture = npc_graph::gesture_for_scorable(name);
            if (gesture.empty()) gesture = !name.empty() && (name[0] == 'n' || name[0] == 'N') ? "Nollie" : "Ollie";
            pulses_ = {{"Trick", 1.f}, {gesture, 1.f}, {"GestureSpeed", 1.f}, {"TrickHeight", 1.f}, {"DontMirrorTrick", 1.f}};
            // The recorded launch: the velocity of the line's first airborne node within a second (HOST stand-in for the
            // trajectory selector's AI path launch).
            recorded_launch_.reset();
            for (std::size_t j = k; j < line().nodes.size() && line().time[j] - line().time[k] < 1.f; ++j)
                if (line().nodes[j].flags & 4) {
                    const auto& v = line().nodes[j].velocity;
                    recorded_launch_ = V3{v[0] * 60.f, v[1] * 60.f, v[2] * 60.f};
                    // HOST stand-in for LaunchAIPath 82D67A00 (the selector takes the node's recorded trajectory, AIPathIsUseable
                    // 82D67B50): the recorded flight's end, the first node back on something (not airborne) or a grind start, and its
                    // flight time from this first airborne node; launch() aims the board there.
                    aim_.reset();
                    const auto& path = line();
                    for (std::size_t e = j + 1; e < path.nodes.size() && path.time[e] - path.time[j] < 3.f; ++e) {
                        const auto& m = path.nodes[e];
                        if ((m.event == 1 && m.trick_class == 5) || !(m.flags & 4)) {
                            aim_ = Aim{path.nodes[j].position, m.position, path.time[e] - path.time[j], m.event == 1 && m.trick_class == 5};
                            if (!aim_->grind && leads_to_grind(path, j)) aim_->grind = true; // TRAJECTORY_ENTERS_GRIND
                            break;
                        }
                    }
                    break;
                }
            sig += 'T';
            std::cout << "PHYSICAL_LEADER trick " << gesture << " (" << name << ") at tick " << lab_.ticks() << std::endl;
            break;
        }
        case 4: // grabs: the held intents until EndTrick
            if (name == "bsgrab" || name == "bsgrab_right" || name == "bsgrab_down") {
                held_.push_back({"RightAirGrab", 1.f});
                if (name == "bsgrab_right") held_.push_back({"TweakX", 1.f});
                if (name == "bsgrab_down") held_.push_back({"TweakY", -1.f});
            } else if (name == "gnd_bsgrab") held_.push_back({"GroundBSGrab", 1.f});
            break;
        case 8: manual_ = manual_value(n); std::cout << "PHYSICAL_LEADER manual " << name << " at tick " << lab_.ticks() << std::endl; break;
        case 9: // powerslide (doc 26 sec. 5): both slide values, the Start side by the steering error's sign
            intents.insert(deviation >= 0.f ? "LeftSlideStart" : "RightSlideStart", 1.f);
            held_ = {{"LeftSlide", -0.42f}, {"RightSlide", 0.42f}};
            current_class_ = 4; // held like a grab until EndTrick
            break;
        case 11: // revert: one tick of Trick + SlideFs180 / SlideBs180 (StartRevertTrick 8246A1E8)
            pulses_ = {{"Trick", 1.f}, {name == "bsrevert" ? "SlideBs180" : "SlideFs180", 1.f}};
            current_class_ = 0;
            break;
        case 5: { // a grind
            if (grind_) { // the grind owner: entry is physics (the manager's investigation, CalcSuggestedState); the node only records it
                grind_scorable_ = n.trick;
                probe_lines_ = 0;
                grind_node_position_ = n.position;
                std::cout << "PHYSICAL_LEADER grind node " << name << " at tick " << lab_.ticks() << (grinding_ ? " (grinding)" : " (not on a rail)") << std::endl;
                break;
            }
            // HOST stand-in without the grind owner: the board carried along the recorded rail (run_grind)
            std::string up;
            for (char c : name) up.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            grind_name_ = up;
            grind_scorable_ = n.trick;
            grinding_ = !up.empty();
            air_ = takeoff_ = false;
            lab_.enter_ground();
            lab_.restore_linear_drag();
            if (grinding_) std::cout << "PHYSICAL_LEADER grind " << up << " at tick " << lab_.ticks() << std::endl;
            break;
        }
        default: break;
        }
    }

    // ---- the game's ground owner (main.cpp: ProcessInput subset, ground_enter / ground_exit / ground_update)
    rf::V4 deck_v4(std::size_t word) const { const auto& d = lab_.body(); return {f(d[word]), f(d[word + 1]), f(d[word + 2]), 0.f}; }
    struct Toolkit { rf::V4 deck_x{}, deck_y{}, deck_z{}, position{}, forward{}, horizontal_forward{}, transverse_up{}, forward_velocity{}; float control_sign{}, speed_2612{}, absolute_2616{}, mass{}; };
    Toolkit toolkit(bool flipped) const { // Skateboard::PrepareBoardToolkit 82C013F0
        Toolkit t;
        t.deck_x = deck_v4(16); t.deck_y = deck_v4(20); t.deck_z = deck_v4(24); t.position = deck_v4(4);
        t.control_sign = flipped ? -1.f : 1.f;
        for (unsigned i = 0; i < 4; ++i) t.forward[i] = t.deck_z[i] * t.control_sign;
        t.speed_2612 = rf::dot3(deck_v4(8), t.forward);
        rf::V4 h = t.forward; h[1] = 0.f;
        const float hs = rf::dot3(h, h);
        if (hs > rf::bits(0x3727C5ACu)) { const float inverse = rf::inverse_length_squared(hs, 2); for (float& lane : h) lane *= inverse; }
        t.horizontal_forward = h;
        const float parallel = rf::dot3(t.deck_y, h);
        rf::V4 rejected{};
        for (unsigned i = 0; i < 4; ++i) rejected[i] = t.deck_y[i] - h[i] * parallel;
        const float inverse = rf::inverse_length_squared(rf::dot3(rejected, rejected), 2);
        for (unsigned i = 0; i < 4; ++i) t.transverse_up[i] = rejected[i] * inverse;
        const float travel = t.speed_2612 > 0.f ? 1.f : -1.f;
        for (unsigned i = 0; i < 4; ++i) t.forward_velocity[i] = t.forward[i] * t.speed_2612;
        t.absolute_2616 = t.speed_2612 * travel;
        t.mass = lab_.total_mass();
        return t;
    }
    // ProcessInput 82DB4048's subset the ground owner reads (main.cpp 6478..6610): the board contacts of the completed solve, this
    // tick's attribute flags, the wheel-contact bits, the ground timers and the effective animation Z.
    void process_input(const gs::TickOutput& out) {
        std::array<bool, 4> wheel{};
        bool deck_contact = false, truck_contact = false;
        for (const auto& c : lab_.last_contacts()) { if (c.body_a < 4) wheel[c.body_a] = true; else if (c.body_a < 6) truck_contact = true; else if (c.body_a == 6) deck_contact = true; }
        wheel_count_ = 0;
        for (const bool w : wheel) wheel_count_ += w ? 1 : 0;
        time_without_wheels_ = wheel_count_ > 0 ? 0.f : time_without_wheels_ + lab_.timestep();
        wheels_ = wheel;
        flags_2468_ = 0x2000u | (out.jump.jump ? 0x0040'0000u : 0u) | (out.jump.prepare_jump ? 0x0020'0000u : 0u) | out.attribute_flags_2468
                    | (out.board_flipped ? 0x0010'0000u : 0u) | (deck_contact ? 0x0001'0000u : 0u) | (truck_contact ? 0x0002'0000u : 0u)
                    | (wheel_count_ > 0 || truck_contact || deck_contact ? 0x4000u : 0u) | out.ground.flags_2468
                    // the completed tick's Grinds PhysOut 318 -> bit 9, 322 -> bit 8 (main.cpp; select_grind's air variant)
                    | (grind_ && grind_->output().flag_318 ? 0x200u : 0u) | (grind_ && grind_->output().flag_322 ? 0x100u : 0u);
        flags_2472_ = out.attribute_flags_2472 | out.ground.flags_2472 | rf::wheel_contact_bits_2472(wheel, out.board_flipped);
        flags_2476_ = (out.body_flipping ? 0x0400'0000u : 0u) | (out.ground.mirrored_2476_bit2 ? 4u : 0u) | out.ground.flags_2476;
        flags_2488_ = (flags_2488_ & 0x001F'FFFFu) | out.attribute_flags_2488 | (1u << 22);
        const float dt = lab_.timestep(), step = rf::bits(0x3C888889u), previous = signed_ground_time_1356_;
        signed_ground_time_1356_ = ground_state_.flag_2731 ? rf::fsel(previous, previous, 0.f) + step : rf::fsel(previous, 0.f, previous) - step;
        if (!air_) { flags_2472_ |= 1u << 13; time_on_ground_1352_ += dt; } else time_on_ground_1352_ = 0.f;
        time_since_input_1348_ = (flags_2472_ & 0x0080'0000u) != 0u ? time_since_input_1348_ + dt : 0.f;
        spin_frames_1324_ = out.ground.spin_2672 * previous_spin_1360_ <= 0.f ? 0u : spin_frames_1324_ + 1u;
        previous_spin_1360_ = out.ground.spin_2672;
        const auto& z = roots_.animation_to_world[2];
        const float sign = out.ground.mirrored_2476_bit2 ? -1.f : 1.f;
        effective_anim_z_224_ = {z[0] * sign, z[1] * sign, z[2] * sign, z[3] * sign};
        processed_2664_ += dt;
    }
    // Ground Enter 82D37538 (main.cpp ground_enter, without the off-board / landing-on-deck parts).
    void ground_enter(std::uint32_t previous_category) {
        if (wipeout_) wipeout_->requests.enter_ground();
        if (!ground_settings_) return;
        lab_.set_deck_angular_drag(ground_settings_->deck_angular_drag);
        ground_state_.begin_entry();
        lab_.enter_ground();
        const auto angular = gr::entry_angular_velocity(rf::kUp, deck_v4(12));
        lab_.set_deck_angular_velocity({angular[0], angular[1], angular[2]});
        speed_state_.target_speed = gr::entry_target_speed(deck_v4(8), rf::kUp, toolkit((flags_2468_ & 0x0010'0000u) != 0u).forward);
        if (manual_state_.enter_ground(previous_category, ground_settings_->powerslide_exit)) {
            struct Bodies { research::DeckLab& lab;
                rf::V4 linear_velocity(std::size_t part) const { const auto v = lab.part_linear_velocity(part); return {v.x, v.y, v.z, 0.f}; }
                void set_linear_velocity(std::size_t part, const rf::V4& v) { lab.set_part_linear_velocity(part, {v[0], v[1], v[2]}); } } bodies{lab_};
            gr::manual::remove_velocity_into_ground(last_.ground.balance_2720, rf::kUp, flags_2468_, flags_2472_, bodies);
        }
        ground_state_.finish_entry(previous_category == 200u ? 200u : 100u);
        processed_2664_ = 0.f;
    }
    void ground_exit() { // Ground Exit 82D37B20
        if (!ground_settings_) return;
        lab_.set_linear_drag_coefficient(0.f);
        lab_.set_wheel_material(lab_.standard_wheel_material());
    }
    // UpdateSkateboard services on the lab (main.cpp GroundServices; no wall-ride record, collision response, hang-ups or wipeouts: HOST).
    struct Services {
        research::DeckLab& lab; const research::ContactMaterialWords& wheel; float dt; rf::V4 position, deck_y, deck_z;
        void set_contact_wheel_materials() { lab.set_wheel_material(wheel); }
        gr::GroundContactResponse contact_response(const gr::GroundContactFrame&, const rf::V4& previous) { gr::GroundContactResponse r{}; r.vector_2688 = previous; return r; }
        void update_body_accumulator() { lab.apply_ground_body_torque(); }
        void animated(const rf::V4&) {}
        std::optional<gr::CollisionForceResponse> collision_force(const rf::V4&) { return std::nullopt; }
        void apply_vector_82c07000(const rf::V4& v) { lab.apply_angular_target({v[0], v[1], v[2]}); }
        void apply_angular_displacement_82c075b8(const rf::V4& v) { lab.apply_angular_displacement({v[0], v[1], v[2]}); }
        float angle_between(const rf::V4& a, const rf::V4& b, const rf::V4& axis) { return rf::signed_angle(a, b, axis); }
        void set_linear_drag(float drag) { lab.set_linear_drag(drag); }
        rf::V4 build_hang_force() { return {}; }
        void apply_hang_force(const rf::V4&) {}
        bool detect_hung_up_geometry() { return false; }
        void request_wipeout() {}
        rf::V4 wheel_catch_displacement() { return gr::wheel_catch_displacement(deck_y, deck_z); }
        void apply_wheel_catch_displacement(const rf::V4& v) { lab.apply_angular_displacement({v[0], v[1], v[2]}); }
        void pin_to_captured_position(float x, float z) { const auto v = gr::pinning_velocity(position, x, z, dt); lab.set_linear_velocity({v[0], v[1], v[2]}); }
    };
    // PhysicsGround Update 82D37C88 after the graph's steering prefix (main.cpp ground_update).
    void ground_update(const gs::TickOutput& out) {
        const auto& s = *ground_settings_;
        const float dt = lab_.timestep();
        const auto t = toolkit((flags_2468_ & 0x0010'0000u) != 0u);
        const auto& g = out.ground;
        ground_state_.push_suppressed_2730 = false;
        (void)ground_state_.begin_update_at(wheel_count_, t.position);
        const rf::V4 normal = out.wheel_normal, velocity = deck_v4(8), angular = deck_v4(12);
        const rf::V4 ground_normal{out.reckoning_ground_normal[0], out.reckoning_ground_normal[1], out.reckoning_ground_normal[2], 0.f};
        const rf::V4 up{out.reckoning_up[0], out.reckoning_up[1], out.reckoning_up[2], 0.f};
        const float along = rf::dot3(velocity, ground_normal);
        rf::V4 velocity_416{};
        for (unsigned i = 0; i < 3; ++i) velocity_416[i] = velocity[i] - ground_normal[i] * along;
        const float speed_2652 = rf::length(velocity), speed_2656 = rf::length(velocity_416);
        gr::BoardInput in{};
        in.contact = gr::GroundContactFrame{{}, {}, {}, 0u, false, time_on_ground_1352_, signed_ground_time_1356_};
        in.ground_vector_1216 = ground_normal;
        in.propulsion = {flags_2468_, flags_2472_, g.push_target_2608, t.speed_2612, t.absolute_2616, t.mass, dt, g.brake_2728,
                         {t.forward[0], t.forward[1], t.forward[2]}, {t.horizontal_forward[0], t.horizontal_forward[1], t.horizontal_forward[2]},
                         s.surface_braking_factor};
        in.ground_force_ = {time_on_ground_1352_, 0.f, 0.f, g.pumping_absorption_56, s.foot_force_offset, s.absorption_front, s.absorption_rear,
                            s.foot_force_offset, g.balance_2720, speed_2656, t.transverse_up, velocity, up};
        in.speed_model_ = {flags_2468_, flags_2476_, wheel_count_, static_cast<std::int32_t>(spin_frames_1324_), dt, t.speed_2612, speed_2652, speed_2656,
                           g.spin_2672, g.balance_2720, time_since_input_1348_, 0.f, t.forward, t.forward, velocity_416, normal, t.forward, t.mass};
        in.slide_friction_ = {0.f, normal, velocity, t.deck_x, speed_2656, kWheelHardness};
        in.pump_force_ = {flags_2476_, s.unintentional_pump_scalar, g.pump_acceleration, t.mass, dt, t.forward_velocity, gr::normal_threshold()};
        in.straighten_ = {0.f, kWheelHardness, g.turn_2676, t.forward, velocity, normal};
        in.heading = {g.balance_2720, g.spin_2672, flags_2472_, dt, t.speed_2612, speed_2652, g.raw_turn_2712, g.heading_adjust_2740,
                      t.forward_velocity, normal, angular, out.reckoning_ground};
        in.anti_flip_ = {flags_2468_, g.balance_2720, t.deck_z, t.deck_x, up};
        auto& mi = in.manual_;
        mi.balance = g.balance_2720; mi.flipped_controls = t.control_sign;
        mi.procedural_noise_time = processed_2664_;
        mi.absolute_speed = t.absolute_2616; mi.animation_noise = g.board_at_y_delta_2768; mi.timestep = dt;
        mi.braking = (flags_2468_ & 0x2000'0000u) != 0u; mi.positive_balance_contact = (flags_2472_ & 0x0800'0000u) != 0u;
        mi.negative_balance_contact = (flags_2472_ & 0x0400'0000u) != 0u; mi.reversed_point_selection = (flags_2468_ & 0x0010'0000u) != 0u;
        mi.reference_x = out.reckoning_ground[0]; mi.reference_z = out.reckoning_ground[2]; mi.deck_z = t.deck_z;
        mi.velocity_frame_z = effective_anim_z_224_; mi.angular_velocity_world = velocity_416;
        if (lab_.full_board()) {
            const auto trucks = lab_.truck_base_translations();
            mi.correction_point_7888 = {trucks[0].x, trucks[0].y, trucks[0].z, 0.f};
            mi.correction_point_7952 = {trucks[1].x, trucks[1].y, trucks[1].z, 0.f};
        }
        in.ground_drag = {flags_2468_, t.absolute_2616, g.balance_2720, 0.f, ground_normal[1]};
        in.contact_time_2756 = signed_ground_time_1356_;
        in.trajectory_state_1776_bits = 0u;
        in.anti_flip_nudge = {speed_2652, t.deck_z};
        in.hang_up = {0u, speed_2652, t.deck_y[1], false};
        in.halfpipe_wheel_catch = {0u, speed_2652, t.deck_x[1], t.deck_y[1], rf::dot3(t.deck_y, t.position)};
        in.pinning = {flags_2488_, 100, flags_2472_};
        Services services{lab_, wheel_material_, dt, t.position, t.deck_y, t.deck_z};
        gr::ForceQueue queue;
        for (const auto& e : lab_.forces()) queue.append({e.tag, {e.force_world.x, e.force_world.y, e.force_world.z}, {e.point_body.x, e.point_body.y, e.point_body.z}});
        lab_.clear_forces();
        gr::update_after_steering(ground_state_, gr::Components{speed_state_, manual_state_, heading_previous_, queue}, s, in, services);
        for (std::size_t n = 0; n < queue.count; ++n) {
            const auto& e = queue.entries[n];
            lab_.queue_force({e.tag, {e.force_world.x, e.force_world.y, e.force_world.z}, {e.point_body.x, e.point_body.y, e.point_body.z}});
        }
        ground_state_.finish_update(dt);
    }

    // ---- the HOST owner's physics around the graph (main.cpp graph_tick, --host-air-owner)
    void prepare_jump(const gs::TickOutput& out) { // Processed704: the PrepareJump tick's ground velocity, then the slope's gravity
        const auto& d = lab_.body();
        const rf::V4 v{f(d[8]), f(d[9]), f(d[10]), 0.f};
        const rf::V4 n{out.reckoning_ground_normal[0], out.reckoning_ground_normal[1], out.reckoning_ground_normal[2], 0.f};
        const rf::V4 ground = rf::sub(v, rf::scale(n, rf::dot3(v, n)));
        if (out.jump.prepare_jump) { prepared_jump_ = ground; return; }
        const float squared = rf::dot3(ground, ground), inverse = rf::inverse_length_squared(squared, 2);
        const float len = squared == 0.f ? 0.f : squared * inverse;
        const rf::V4 direction = len > rf::bits(0x358637BDu) ? rf::V4{ground[0] * inverse, ground[1] * inverse, ground[2] * inverse, 0.f} : rf::V4{};
        const float acceleration = -direction[1] * rf::bits(0x411CCCCDu);
        for (unsigned i = 0; i < 4; ++i) prepared_jump_[i] = std::fma(direction[i] * acceleration, rf::bits(0x3C888889u), prepared_jump_[i]);
    }
    static rf::Frame frame_of(const research::PoseWords& w) { rf::Frame m{}; for (unsigned c = 0; c < 4; ++c) for (unsigned k = 0; k < 3; ++k) m[c][k] = f(w[4 * c + k]); return m; }
    rf::Frame deck_frame() const {
        const auto& d = lab_.body();
        rf::Frame deck{};
        for (unsigned c = 0; c < 3; ++c) deck[c] = {f(d[16 + 4 * c]), f(d[17 + 4 * c]), f(d[18 + 4 * c]), 0.f};
        deck[3] = {f(d[4]), f(d[5]), f(d[6]), 0.f};
        return deck;
    }
    void update_roots(const gs::TickOutput& out, bool ground) {
        const auto& d = lab_.body();
        if (ground) roots_.initialize_heading = true;
        roots_.update(deck_frame(), {f(d[8]), f(d[9]), f(d[10]), 0.f}, lab_.timestep(), frame_of(out.parts[0]), out.reckoning_system);
        ik_physical_board_ = deck_frame(); // prepare_ground 82BDF55C: Skeleton12496 = the actual board
        graph_->set_skeleton_root(roots_.animation_to_world);
        part0_ = out.parts[0];
    }
    void capture_board_error() { board_animation_.capture_physics_error(roots_.animated_board_target(frame_of(part0_)), deck_frame()); }
    research::AnimationPoseFrame hook_from_animation(const gs::TickOutput& out, bool fast) {
        const auto raw = roots_.animated_board_target(frame_of(out.parts[0]));
        const auto target = board_animation_.apply(raw, fast, board_animation_settings_);
        ik_physical_board_ = target; // skeleton_air.rs update_animated: Skeleton12496
        research::AnimationPoseFrame pose;
        for (unsigned c = 0; c < 4; ++c) for (unsigned k = 0; k < 4; ++k) pose.board[c][k] = std::bit_cast<std::uint32_t>(target[c][k]);
        const auto com = rf::transform_point(roots_.animation_to_world, {f(out.com[0]), f(out.com[1]), f(out.com[2]), 0.f});
        for (unsigned k = 0; k < 4; ++k) pose.com[k] = std::bit_cast<std::uint32_t>(k < 3 ? com[k] : 0.f);
        lab_.set_hook_target(research::animation_board_quaternion(pose.board, research::reference_joint_build_candidate()), pose.board);
        com_ = {com[0], com[1], com[2]};
        return pose;
    }
    void launch(const gs::TickOutput& out) {
        auto in = lab_.jump_inputs(physics_mode_);
        const auto& deck = lab_.body();
        const auto put = [&](unsigned byte, float x, float y, float z) {
            in.processed[byte / 4] = std::bit_cast<std::uint32_t>(x); in.processed[byte / 4 + 1] = std::bit_cast<std::uint32_t>(y); in.processed[byte / 4 + 2] = std::bit_cast<std::uint32_t>(z); };
        const float control = out.board_flipped ? -1.f : 1.f;
        put(160, f(deck[24]) * control, f(deck[25]) * control, f(deck[26]) * control);
        put(352, f(deck[24]) * control, f(deck[25]) * control, f(deck[26]) * control);
        put(400, f(deck[8]), f(deck[9]), f(deck[10]));
        put(480, f(deck[4]), f(deck[5]), f(deck[6]));
        put(544, 0, 1, 0);
        put(576, 0, 1, 0);
        put(592, com_[0], com_[1], com_[2]);
        put(704, prepared_jump_[0], prepared_jump_[1], prepared_jump_[2]);
        in.processed[2468 / 4] = 0x00400000u | (out.jump.prepare_jump ? 0x00200000u : 0u);
        in.processed[2624 / 4] = std::bit_cast<std::uint32_t>(out.jump.jump_strength);
        in.processed[2648 / 4] = deck[37];
        { const auto& d = lab_.body(); in.processed[2656 / 4] = std::bit_cast<std::uint32_t>(std::hypot(f(d[8]), f(d[10]))); }
        const auto jump = lab_.launch_jump(in);
        if (!research::ground_jump_active(jump)) { std::cout << "PHYSICAL_LEADER jump attribute did not launch" << std::endl; return; }
        takeoff_ = false;
        launch_tick_ = lab_.ticks();
        // HOST: the line's recorded launch (retail's trajectory selector follows the AI path's recorded trajectory).
        if (recorded_launch_ && aim_ && aim_->seconds > 0.1f) {
            // The ballistic launch from this deck to the recorded flight's end in the recorded flight time (g 9.8, 0xC11CCCCD), while the
            // launch is within AIPathIsUseable's 2.245 m (|err|^2 < 5.04) of the recorded take-off.
            const V3 p0{f(deck[4]), f(deck[5]), f(deck[6])};
            const V3 e = sub(p0, aim_->from);
            if (dot(e, e) < 5.04f) {
                const float t = aim_->seconds;
                const V3 v{(aim_->to[0] - p0[0]) / t, (aim_->to[1] - p0[1]) / t + 0.5f * 9.8f * t, (aim_->to[2] - p0[2]) / t};
                lab_.set_linear_velocity({v[0], v[1], v[2]});
                flight_ = Flight{p0, v, lab_.ticks(), t};
                enter_known_air(p0, v, t);
                std::cout << "PHYSICAL_LEADER pop at tick " << lab_.ticks() << ": aimed at the recorded " << (aim_->grind ? "grind start " : "landing ")
                          << aim_->to[0] << ',' << aim_->to[1] << ',' << aim_->to[2] << " in " << t << " s: " << v[0] << ',' << v[1] << ',' << v[2]
                          << " (recorded launch " << (*recorded_launch_)[0] << ',' << (*recorded_launch_)[1] << ',' << (*recorded_launch_)[2]
                          << ", take-off " << std::sqrt(dot(e, e)) << " m off)" << std::endl;
                recorded_launch_.reset();
                aim_.reset();
                return;
            }
        }
        aim_.reset();
        if (recorded_launch_) {
            lab_.set_linear_velocity({(*recorded_launch_)[0], (*recorded_launch_)[1], (*recorded_launch_)[2]});
            std::cout << "PHYSICAL_LEADER pop at tick " << lab_.ticks() << ": graph velocity y " << f(jump[1]) << " m/s, recorded launch "
                      << (*recorded_launch_)[0] << ',' << (*recorded_launch_)[1] << ',' << (*recorded_launch_)[2] << std::endl;
        } else std::cout << "PHYSICAL_LEADER pop at tick " << lab_.ticks() << ": velocity y " << f(jump[1]) << " m/s (no recorded launch)" << std::endl;
        recorded_launch_.reset();
    }
    void land(const char* why, std::uint32_t previous_category = 200u) {
        lab_.enter_ground();
        lab_.restore_linear_drag();
        ground_enter(previous_category);
        if (air_ && !takeoff_) std::cout << "PHYSICAL_LEADER " << why << " at tick " << lab_.ticks() << " (" << (lab_.ticks() - launch_tick_) << " ticks of air)" << std::endl;
        air_ = takeoff_ = false;
        if (current_class_ == 1 || current_class_ == 2 || current_class_ == 4) { current_class_ = 0; held_.clear(); }
    }
    // Skateboard::UpdateAIPathFollowing 82C05EC0 (TU3, after the ground solve in retail; here before this tick's solve), driven by
    // BlendToPath 8246DB50's flags: velocity every grounded joined tick unless off the path (+945: not comfortable and over 0.4 m);
    // position and heading only outside the comfortable zone (0.6 of the width). Each is blend x error, capped per tick.
    void assist(const V3& position, const V3& velocity, float off, float width, float frames) {
        V3 target_velocity{};
        const auto target = sample_ahead(predicted_, 0.f, &target_velocity);
        for (auto& v : target_velocity) v *= frames; // GeneratePhysicsInput: the rubber-banded speed
        const bool comfortable = off < width && off < 0.6f * narrowest_; // is_within_path_width && conservative ratio < 0.6
        const bool off_path = !comfortable && off > tuning_.off_path_flag;
        if (!off_path) { // DO_DECK_VELOCITY (82C05868): horizontal (the ground owns the vertical)
            V3 dv{(target_velocity[0] - velocity[0]) * tuning_.velocity_blend, 0.f, (target_velocity[2] - velocity[2]) * tuning_.velocity_blend};
            const float l = length(dv);
            if (l > tuning_.max_velocity_adjust) for (auto& v : dv) v *= tuning_.max_velocity_adjust / l;
            lab_.add_velocity({dv[0], dv[1], dv[2]});
        }
        if (comfortable) return;
        // DO_DECK_POSITION (82C056B0) and DO_DECK_ORIENTATION (82C05988): the deck moved toward the predicted point and turned toward
        // its heading about the up axis (the deck's facing kept: the target is flipped to it).
        auto deck = bp::body_matrix(lab_.board_body(6));
        V3 dp{(target.position[0] - position[0]) * tuning_.position_blend, 0.f, (target.position[2] - position[2]) * tuning_.position_blend};
        const float l = length(dp);
        if (l > tuning_.max_position_adjust) for (auto& v : dp) v *= tuning_.max_position_adjust / l;
        for (int k : {0, 2}) deck[3][k] += dp[k];
        if (!off_path) {
            const lw::Mat4 tm = lw::pose_matrix(target.board, {0.f, 0.f, 0.f});
            V3 tz{tm[8], 0.f, tm[10]};
            if (tz[0] * deck[2][0] + tz[2] * deck[2][2] < 0.f) { tz[0] = -tz[0]; tz[2] = -tz[2]; }
            const float error = wrap(yaw(tz) - std::atan2(deck[2][0], deck[2][2]));
            const float cap = tuning_.max_heading_deg * 0.017453293f;
            const float a = std::clamp(error * tuning_.heading_blend, -cap, cap);
            const float c = std::cos(a), s = std::sin(a);
            for (int axis = 0; axis < 3; ++axis) { // about world +Y (HOST: retail turns about the ground frame's up)
                const float x = deck[axis][0], z = deck[axis][2];
                deck[axis][0] = c * x + s * z;
                deck[axis][2] = -s * x + c * z;
            }
        }
        bp::set_board_transform(lab_, deck);
    }

    // main.cpp place_skater / target_clip_skater: the carrier (the animation root's part 0 in the world), the 24 parts' animation
    // world pose, the COM from the fractional weights, the drives' targets. HOST: no foot IK (the mapped parts drive directly, as
    // --host-foot-ik) and no board offset owner (drive part 0 = the graph's part 0).
    void place_skater(const gs::TickOutput& out) {
#if defined(SKATE3_HAS_SKATER_DRIVES)
        auto* actor = lab_.skater();
        if (!actor) return;
        const auto carrier = wpo::words_of(rf::compose_affine(roots_.animation_to_world, wpo::frame_of(out.parts[0])));
        const auto pose = actor->animation_world_pose(out.parts, carrier);
        auto com = pose[23];
        for (unsigned k = 0; k < 3; ++k) {
            float sum = 0.f;
            for (unsigned i = 0; i < 24; ++i) sum += f(actor->weights.fractional[i]) * f(pose[i][12 + k]);
            com[12 + k] = std::bit_cast<std::uint32_t>(sum);
        }
        const auto drives = foot_ik_drive_words(out);
        actor->update_animation(drives ? *drives : out.parts, false, 0x3f800000u);
        actor->set_targets({pose[23], carrier, com, com});
        for (unsigned i = 0; i < 24; ++i) drive_frames_[i] = wpo::frame_of(drives ? (*drives)[i] : out.parts[i]);
#else
        (void)out;
#endif
    }

    // Path::DoesNextTrajectoryLeadToGrind 0x824c1090 (the Skate 2 port's path.rs, the same in TU3's AddTrajectory: flag 0x08000000):
    // from the trajectory node, a GRIND start before another trajectory more than 60 frames on, a MANUAL / SLIDE start, an END_TRICK
    // on the ground, incidental air or 600 frames; after an airborne END_TRICK the first ground node decides (the next node a GRIND
    // start). HOST: the trajectory node is the flight's first airborne node (no extended node data).
    static bool leads_to_grind(const lw::AiPath& path, std::size_t index) {
        const auto& nodes = path.nodes;
        int frames = 0;
        bool ended = false;
        bool was_air = (nodes[index].flags & 4) != 0;
        for (std::size_t at = index + 1; at < nodes.size(); ++at) {
            const auto& n = nodes[at];
            const bool air = (n.flags & 4) != 0;
            const bool valid = air && !was_air; // a new trajectory
            was_air = air;
            frames += n.frames;
            if (valid) {
                if (frames > 60) return false;
                frames = 0;
            }
            if (n.event == 1) {
                if (n.trick_class == 5) return true;
                if (n.trick_class > 7 && n.trick_class <= 9) return false;
            } else if (n.event == 2) {
                if (!air) return false;
                ended = true;
            } else if (n.event == 4) return false;
            if (!ended || air) {
                if (frames > 600) return false;
                continue;
            }
            return at + 1 < nodes.size() && nodes[at + 1].event == 1 && nodes[at + 1].trick_class == 5;
        }
        return false;
    }

    // CalculateRequiredBoardAdjustForLanding 0x824be6f8 at take-off: the landing node (Path::NextNodeOnGroundIndex: the first ground
    // node after an airborne one, outside a FOOTPLANT), its board heading against its skater heading folded into a half turn either way;
    // over 0x3EA0D97C (18 deg): BoardAdjustAngle = +-pi/2, BoardAdjustMag = |difference| x 2/pi (0x3F22F983). The Skate 2 port's
    // path_controller.rs (the same AI core in TU3).
    std::optional<std::array<float, 2>> required_board_adjust_for_landing() const {
        const auto& path = line();
        const auto& nodes = path.nodes;
        bool airborne = false;
        std::uint8_t current = 0;
        for (std::size_t at = lw::node_at(path, t_); at < nodes.size(); ++at) {
            const auto& n = nodes[at];
            if (n.event == 1) current = n.trick_class;
            else if (n.event == 2) current = 0;
            if (n.flags & 4) { airborne = true; continue; }
            if (!airborne || current == 13) continue;
            const auto mb = lw::pose_matrix(n.board, {0.f, 0.f, 0.f}), ms = lw::pose_matrix(n.skater, {0.f, 0.f, 0.f});
            const float board_angle = -std::atan2(mb[8], mb[10]), skater_angle = -std::atan2(ms[8], ms[10]);
            constexpr float kPi = 3.14159265f, kHalfPi = 1.57079633f;
            float difference = board_angle - skater_angle;
            if (difference > kPi) difference -= 2.f * kPi;
            else if (difference < -kPi) difference += 2.f * kPi;
            if (difference > kHalfPi) difference -= kPi;
            else if (difference < -kHalfPi) difference += kPi;
            const float magnitude = std::fabs(difference);
            if (magnitude <= rf::bits(0x3EA0D97Cu)) return std::nullopt;
            std::cout << "PHYSICAL_LEADER board adjust for the landing at node " << at << ": " << difference * 57.29578f << " deg" << std::endl;
            return std::array<float, 2>{difference >= 0.f ? kHalfPi : -kHalfPi, magnitude * rf::bits(0x3F22F983u)};
        }
        return std::nullopt;
    }

    // ---- KnownAir 201 on the AI path's trajectory (TrajectorySelector::LaunchAIPath 82D67A00 -> KnownAir; known_air.hpp)
    // HOST: the selector is not run; the selection is the aimed flight (launch() / the grind pop): its contact time is the flight
    // time, its landing normal world up (HOST: no surface query), the landing heading the flight's horizontal velocity at contact
    // (init_trajectory_info 82D35B40). Each air tick the graph gets KnownAir's Reckoning call (Update 82D35C58): the landing normal,
    // the alignment weight and calculate_body_spin_speed (with the AI's BodySpin input present the native auto spin does not run:
    // Processed2472 bit 28 is never set, as for the player).
    void enter_known_air(const V3& p0, const V3& v0, float seconds) {
        known_air_.reset();
        grind_air_.started_288 = grind_air_.active_289 = false; // KnownAir Exit 82D35978 / Enter
        // The selector's grind lock (9653) for a flight that ends on a rail (the AI path's TRAJECTORY_ENTERS_GRIND): the predicted
        // trajectory's world query (82E099A0: radius 0.2, error radius 1.0 as LaunchAIPath submits it) and the grind evaluator's
        // acquisition 82D6AA50 give the grind primitive and its landing orientation; KnownAir Enter 82D353A0..3450 then starts
        // GrindAirAdjust 82D34FE8 with them (main.cpp 6296..6306). HOST: run once at the launch, not by the selector's updates.
        if (aim_ && aim_->grind && grind_ && trajectory_world_ && grind_air_settings_) {
            tr::QueryRequest request;
            request.trajectory.position = {p0[0], p0[1], p0[2], 0.f};
            request.trajectory.velocity = {v0[0], v0[1], v0[2], 0.f};
            request.trajectory.acceleration = {0.f, -9.8f, 0.f, 0.f};
            request.trajectory.duration = seconds + 0.5f;
            request.radius = 0.2f;
            request.start_error = request.end_error = 1.f;
            tr::Prediction prediction{trajectory_world_->query(request), request};
            const auto com = rf::transform_point(roots_.animation_to_world, {f(last_.com[0]), f(last_.com[1]), f(last_.com[2]), 0.f});
            grind_->update_context(deck_v4(4), {com[0], com[1], com[2], 0.f}, lock_distance_);
            const auto evaluation = grind_->evaluator()(prediction, true);
            if (evaluation.target) {
                const auto& g = *evaluation.target;
                gaa::start(grind_air_, {g.edge.start, g.edge.end, g.orientation.boardslide_dir, g.orientation.tipslide_dir, g.orientation.backslash_dir});
                std::cout << "PHYSICAL_LEADER grind lock at tick " << lab_.ticks() << ": rail " << g.edge.start[0] << ',' << g.edge.start[1] << ',' << g.edge.start[2]
                          << " -> " << g.edge.end[0] << ',' << g.edge.end[1] << ',' << g.edge.end[2] << " (prediction "
                          << (prediction.result.valid() ? "hits" : "misses") << ", score " << evaluation.score << "): GrindAirAdjust started" << std::endl;
            } else std::cout << "PHYSICAL_LEADER grind lock at tick " << lab_.ticks() << ": no grind target on the predicted flight" << std::endl;
        }
        if (!known_air_settings_ || !known_air_mode_) return;
        ka::State s{};
        s.landing_normal_64 = {0.f, 1.f, 0.f, 0.f};
        s.collision_time_196 = seconds;
        s.time_in_state_180 = 0.f;
        const V3 vt{v0[0], v0[1] - 9.8f * seconds, v0[2]};
        const float speed = std::hypot(vt[0], vt[2]);
        s.landing_heading_valid_209 = !(known_air_settings_->min_target_heading_velocity_420 > speed) && speed > 0.f;
        s.landing_heading_80 = s.landing_heading_valid_209 ? rf::V4{vt[0] / speed, 0.f, vt[2] / speed, 0.f} : rf::V4{};
        const auto deck_z = deck_v4(24);
        s.start_flipped_210 = 0.f > (v0[0] * deck_z[0] + v0[1] * deck_z[1] + v0[2] * deck_z[2]);
        known_air_ = s;
        known_air_clear_ = false;
    }
    std::optional<gs::KnownAirReckoning> known_air_reckoning(gs::PhysicalPhase phase) {
        if (!known_air_ || phase != gs::PhysicalPhase::air || !flight_) {
            if (known_air_ && phase != gs::PhysicalPhase::air) { // KnownAir Exit 82D35920: the spin pair cleared
                known_air_.reset();
                gs::KnownAirReckoning exit{};
                exit.clear_spin = true;
                return exit;
            }
            return std::nullopt;
        }
        auto& s = *known_air_;
        ka::Frame f{};
        f.flags_2468 = flags_2468_; f.flags_2472 = flags_2472_; f.flags_2484 = flags_2484_; f.flags_2488 = flags_2488_;
        f.delta_time_2604 = lab_.timestep();
        f.skater_up_544 = {last_.reckoning_up[0], last_.reckoning_up[1], last_.reckoning_up[2], 0.f};
        f.body_spin_input_2640 = last_.body_spin_2640;
        f.velocity_400 = deck_v4(8);
        ka::ReckoningFields r{};
        r.landing_normal_1152 = f.skater_up_544;
        r.heading_axis_1200 = last_.reckoning_system[2];
        r.body_spin_speed_1572 = last_.air_spin_speed;
        r.body_spin_angle_1568 = last_.air_spin_angle;
        gs::KnownAirReckoning call{};
        call.update = true;
        call.landing_normal = s.landing_normal_64;
        call.body_spin_speed = ka::calculate_body_spin_speed(s, f, *known_air_settings_, *known_air_mode_, r);
        call.body_flip_speed = 0.f;
        const float remaining_frames = (s.collision_time_196 - s.time_in_state_180) / f.delta_time_2604;
        const float after_lead = remaining_frames - 3.f;
        const float alignment_frames = after_lead - 2.f >= 0.f ? after_lead : 2.f;
        call.alignment_weight = 1.f / alignment_frames;
        if (f.velocity_400[1] < 0.f) s.reached_apex_208 = true; // 82D36590 apex latch (the deck falling)
        // 82D35D28: GrindAirAdjust+289 = +288 once at the apex or within FramesForGrindAirAssist of the contact
        if (!s.grind_air_adjust_activated_212 && (s.reached_apex_208 || alignment_frames < known_air_settings_->frames_for_grind_air_assist_436)) {
            s.grind_air_adjust_activated_212 = true;
            grind_air_.active_289 = grind_air_.started_288;
        }
        if ((f.flags_2468 & 0x8u) == 0u) s.time_in_state_180 += f.delta_time_2604;
        return call;
    }

    // UpdateGrindAirAdjust 82BDCFB0 (ProcessInput) arming the skeleton's board offset, then UpdateSkateboardOffsetTransform 82BDD630
    // (ProcessData) applying it to drive frame 0 (the animated board the air hook follows) and the IK targets (main.cpp 7086..7133).
    void apply_grind_air(gs::TickOutput& out) {
        if (grind_air_settings_ && grind_air_.active_289 && air_ && !takeoff_ && !grinding_) {
            gaa::Processed gp;
            gp.board_64 = deck_frame();
            gp.velocity_400 = deck_v4(8);
            gp.angular_velocity_720 = deck_v4(12);
            gp.up_544 = {out.reckoning_up[0], out.reckoning_up[1], out.reckoning_up[2], 0.f};
            gp.flags_2468 = flags_2468_; gp.flags_2472 = flags_2472_; gp.flags_2480 = 0u; gp.flags_2484 = flags_2484_;
            gp.timestep_2604 = lab_.timestep();
            const auto o = gaa::update(grind_air_, *grind_air_settings_, gp);
            if (air_trace_)
                std::cout << "GRIND_AIR tick " << lab_.ticks() << ' ' << (o.valid_48 ? "adjust" : "none") << " type " << grind_air_.type_2680 << " contact "
                          << grind_air_.contact_2676 << " heading " << grind_air_.heading_2688 << " roll " << grind_air_.roll_degrees_2692 << " angles "
                          << grind_air_.angles_2640[0] << ',' << grind_air_.angles_2640[1] << ',' << grind_air_.angles_2640[2] << std::endl;
            if (o.valid_48) {
                const rf::V4 board_position{f(out.parts[0][12]), f(out.parts[0][13]), f(out.parts[0][14]), f(out.parts[0][15])};
                board_offset_.arm(gaa::skeleton_offset(o, roots_.animation_to_world, roots_.world_to_animation, ik_physical_board_[2], board_position));
                ++grind_air_ticks_;
            }
        }
        if (!air_ || grinding_) grind_air_.started_288 = grind_air_.active_289 = false; // KnownAir Exit 82D35978
        if (const auto applied = board_offset_.update())
            out.parts[0] = wpo::words_of(rf::compose_affine(*applied, wpo::frame_of(out.parts[0])));
    }

    // ---- the foot IK (main.cpp foot_ik_drive_words / foot_ik_post_physics / the line tests)
    std::array<fik::Frame, 24> physical_parts() const {
        std::array<fik::Frame, 24> r{};
#if defined(SKATE3_HAS_SKATER_DRIVES)
        const auto& actor = *lab_.skater();
        const auto ops = research::reference_skater_spawn_candidate();
        for (unsigned i = 0; i < 24; ++i) r[i] = wpo::frame_of(research::skater_part_transform(actor.state.parts[i].local_mass_frame, actor.state.parts[i].body, ops));
#endif
        return r;
    }
    std::array<fik::Frame, 24> physical_record() const {
        std::array<fik::Frame, 24> r{};
#if defined(SKATE3_HAS_SKATER_DRIVES)
        for (unsigned i = 0; i < 24; ++i) r[i] = wpo::frame_of(lab_.skater()->record.pose[i]);
#endif
        return r;
    }
    void end_line_tests() { // EndSkeletonLineTests 82DB6580 before the solve
        if (!foot_ik_ || !lab_.skater()) return;
        for (unsigned i = 0; i < 2; ++i) {
            const auto& q = foot_lines_pending_[i];
            const auto hit = research::fat_line_query(world_, skate3::Vec3{q.start[0], q.start[1], q.start[2]}, skate3::Vec3{q.end[0], q.end[1], q.end[2]}, q.radius);
            foot_lines_player_[i] = hit ? std::optional<fik::V4>(fik::V4{hit->position.x, hit->position.y, hit->position.z, 0.f}) : std::nullopt;
        }
    }
    std::optional<std::array<research::PoseWords, 24>> foot_ik_drive_words(const gs::TickOutput& out) {
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (!foot_ik_ || !lab_.skater() || out.pose_globals.empty()) return std::nullopt;
        std::array<fik::Frame, 24> parts{};
        for (unsigned i = 0; i < 24; ++i) parts[i] = wpo::frame_of(out.parts[i]); // Skeleton12624 (HOST: drive part 0 without a board offset)
        const auto ops = research::reference_skater_spawn_candidate();
        fik::FootIk::PhysicalInput in;
        in.state_id = rf::state_value(mapped());
        in.flags_2468 = flags_2468_; in.flags_2472 = flags_2472_; in.flags_2480 = 0u;
        in.contact_bone = out.contact_bone_2560;
        in.physical_board = ik_physical_board_;
        const auto hips = research::skater_part_transform(lab_.skater()->state.parts[23].local_mass_frame, lab_.skater()->state.parts[23].body, ops);
        in.hips_world_position = {f(hips[12]), f(hips[13]), f(hips[14]), f(hips[15])};
        if (wipeout_) toe_contact_normal_ = wipeout_->feedback.foot_normal;
        in.toe_contact_normal = toe_contact_normal_;
        in.current_contacts = foot_lines_processed_;
        const auto targets = foot_ik_->animation_targets(out.pose_globals);
        const auto drives = foot_ik_->update(parts, out.pose_globals, targets, roots_, in);
        std::array<research::PoseWords, 24> w{};
        for (unsigned i = 0; i < 24; ++i) w[i] = wpo::words_of(drives[i]);
        return w;
#else
        (void)out;
        return std::nullopt;
#endif
    }
    void foot_ik_post_physics() { // PostWipeoutCheck's IK passes after the solve; then the next graph tick's observations
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (!foot_ik_ || !lab_.skater()) return;
        auto& actor = *lab_.skater();
        const auto ops = research::reference_skater_spawn_candidate();
        fik::PhysicalPose body;
        body.pose = physical_record();
        fik::PostPhysicsInput in;
        in.state_id = rf::state_value(mapped());
        in.category_id = in.state_id / 100u * 100u;
        for (const auto& c : lab_.last_contacts()) in.board_body_flag_868 = in.board_body_flag_868 || c.body_a < (lab_.full_board() ? 7u : 1u);
        in.flags_2468 = flags_2468_; in.flags_2484 = flags_2484_; in.value_2664 = processed_2664_; in.state_2520 = 0u;
        in.wipeout = wants_wipeout_;
        in.world_to_animation = roots_.world_to_animation;
        in.board = wpo::frame_of(research::skater_part_transform(research::PoseWords{0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0, 0, 0, 0, 0}, lab_.body(), ops));
        (void)foot_ik_->post_physics(body, in);
        for (unsigned i = 0; i < 24; ++i) {
            if (!body.written[i]) continue;
            const auto w = wpo::words_of(body.pose[i]);
            research::set_part_transform(actor.state.parts[i], w, ops);
            actor.record.pose[i] = w;
        }
        gs::FootIkObservation o;
        o.support_failed_this_update = foot_ik_->state.contacts.support_failed_this_update;
        const auto toes = foot_ik_->physical_toe_positions(physical_record());
        o.toes = {toes[0], toes[1]};
        graph_->set_foot_ik(o);
#endif
    }

    // ---- wipeouts and respawn (PathController: WipeoutBegin 8246EE30, UpdateWipingOut 8246EA90, FindRespawnNode 8246ED68,
    // TeleportToNode 8246E558; Path::FindSafeNodeIndex as the Skate 2 port's path.rs find_safe_node_index)
    // The stuck counters (update_approximated_node, PC:1607): stuck when the approximated point advanced under 2.5 % of the frames the
    // last predicted point expected while rolling; 25 unstuck ticks clear it; > 300 requests a wipeout, > 360 respawns; before the
    // path start (node 0) 150 ticks without getting closer request one.
    void count_stuck(float last_t, float expected_frames, float off) {
        if (air_ || route_.empty()) return;
        // the route's end: he has arrived and stops (the follow challenge's finish), not stuck
        if (done_ || (link_ + 1 >= route_.size() && t_ >= line().seconds() - 1.f)) { stuck_ = stuck_before_start_ = 0; return; }
        const bool before_start = lw::node_at(line(), t_) == 0 && link_ == 0;
        if (before_start) {
            if (off < best_start_distance_ - 0.01f) { best_start_distance_ = off; stuck_before_start_ = 0; }
            else ++stuck_before_start_;
        } else stuck_before_start_ = 0;
        const float advanced = (t_ - last_t) * 60.f;
        const bool stuck_now = expected_frames > 0.f && advanced < 0.025f * expected_frames;
        if (stuck_now) { ++stuck_; not_stuck_ = 0; }
        else if (++not_stuck_ > 25) stuck_ = 0;
        if (stuck_ > 360 || stuck_before_start_ > 360) { std::cout << "PHYSICAL_LEADER stuck " << stuck_ << " ticks: respawn" << std::endl; teleport_to_node(find_respawn_node()); return; }
        if (stuck_ > 300 || stuck_before_start_ > 150) wipe_request_ = stuck_ > 300 ? "stuck" : "stuck before the start";
    }
    // Path::FindSafeNodeIndex: from `index`, the first of three consecutive gentle ground nodes (slope^2 < 1) more than 45 frames
    // after a trajectory and 15 after the air, outside air / flip / grind tricks. HOST: a trajectory is the first airborne node of a
    // flight (the line has no extended node data).
    std::size_t find_safe_node_index(std::size_t index) const {
        const auto& nodes = line().nodes;
        const std::size_t count = nodes.size();
        int since_trajectory = 7200, since_air = 7200;
        std::uint8_t current = 0;
        bool was_air = false;
        const auto step = [&](const lw::AiPathNode& n) {
            const int frames = n.frames;
            const bool air = (n.flags & 4) != 0;
            const bool on_ground_trick = n.event == 1 && (n.trick_class == 5 || n.trick_class == 8 || n.trick_class == 9);
            if (air && !was_air) since_trajectory = 0;
            else if (on_ground_trick) since_trajectory = 7200;
            else since_trajectory += frames;
            since_air = air ? 0 : since_air + frames;
            was_air = air;
            if (n.event == 1) current = n.trick_class;
            else if (n.event == 2) current = 0;
        };
        for (std::size_t at = 0; at < index && at < count; ++at) step(nodes[at]);
        int run = 0;
        std::size_t first = index;
        for (std::size_t at = index; at < count; ++at) {
            const auto& n = nodes[at];
            step(n);
            const float h = n.velocity[0] * n.velocity[0] + n.velocity[2] * n.velocity[2];
            const float slope = h <= 0.001f * 1.f / 3600.f ? 0.f : n.velocity[1] * n.velocity[1] / h;
            const bool ground_trick = current == 0 || current == 4 || current == 8 || current == 9;
            if (since_trajectory > 45 && since_air > 15 && slope < 1.f && ground_trick) {
                if (run == 0) first = at;
                if (++run > 2) return first;
            } else run = 0;
        }
        return count - 1;
    }
    std::size_t find_respawn_node() const { // current node + 2, clamped
        const std::size_t count = line().nodes.size();
        return find_safe_node_index(std::min(lw::node_at(line(), t_) + 2, count - 1));
    }
    void begin_wipeout(const std::string& why) {
        if (grinding_ && grind_) grind_->exit(board_);
        grinding_ = false;
        grind_shown_.clear();
        air_ = takeoff_ = false;
        flight_.reset();
        wiping_ = true;
        wipe_ticks_ = 0;
        respawn_node_ = find_respawn_node();
        respawn_link_ = link_;
        // GetMaxWipeoutDurationInSeconds: the follow challenge's 3.0 s, plus the frames to the respawn node, in [1.5, 7.9]
        const float frames_ahead = std::max(0.f, line().time[respawn_node_] - t_) * 60.f;
        max_wipeout_ = std::clamp(3.f + frames_ahead / 60.f, 1.5f, 7.9f);
        lab_.enter_ground(); // the hook off: the board goes free
        lab_.restore_linear_drag();
        wipe_root_ = roots_.animation_to_world;
        wipe_state_timer_ = 0.f;
        teleport_pending_ = false;
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (wipeout_ && lab_.skater()) { // WipeoutGround Enter 82D3B5E8 (main.cpp 6217)
            fill_processed(last_);
            wpo::EnterContext ec{&lab_, lab_.skater(), nullptr, wp_};
            wpo::enter(*wipeout_, ec);
            graph_->zero_truck_steering();
        }
#endif
        std::cout << "PHYSICAL_LEADER wipeout (" << why << ") at tick " << lab_.ticks() << ": respawn at node " << respawn_node_ << " of link " << link_
                  << " in " << max_wipeout_ << " s" << std::endl;
    }
    // Returns true when this tick teleported him.
    bool update_wiping_out() {
        ++wipe_ticks_;
        // UpdateWipingOut 8246EA90: past max_wipeout_duration, or the physics teleport pending (the recovery's State69)
        if (static_cast<float>(wipe_ticks_) / 60.f <= max_wipeout_ && !teleport_pending_) return false;
        std::cout << "PHYSICAL_LEADER wipeout over after " << wipe_ticks_ / 60.f << " s (" << (teleport_pending_ ? "recovery teleport" : "max duration") << ")" << std::endl;
        teleport_to_node(respawn_node_);
        settle_ = 8;
        return true;
    }
    void teleport_to_node(std::size_t index) {
        if (wiping_ && respawn_link_ < route_.size()) link_ = respawn_link_; // FindRespawnNode's path: the one he bailed on
        const auto& line_ref = line();
        index = std::min(index, line_ref.nodes.size() - 1);
        const auto& n = line_ref.nodes[index];
        const auto m = lw::pose_matrix(n.board, n.position);
        bp::M deck = rf::kIdentity;
        for (int c = 0; c < 4; ++c) deck[c] = {m[c * 4], m[c * 4 + 1], m[c * 4 + 2], 0.f};
        if (n.flags & 1) for (int c : {0, 2}) for (int k = 0; k < 3; ++k) deck[c][k] = -deck[c][k];
        deck[3][1] += 0.02f;
        deck[3][3] = 0.f;
        if (grinding_ && grind_) grind_->exit(board_);
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (wipeout_ && lab_.skater()) { // Exit 82D3B990 and the teleport's restore (main.cpp teleport_player_state 6402)
            if (wiping_) wpo::exit(*wipeout_, lab_);
            wpo::restore_normal(*wipeout_, *lab_.skater());
            wipeout_->requests.reset_systems();
            wipeout_->requests.teleport();
            teleport_pending_ = wants_wipeout_ = false;
            reset_body_pending_ = true;
            if (foot_ik_) foot_ik_->state = fik::FootIkState{}; // SkeletonIK::Reset 82BED780
        }
#endif
        grinding_ = air_ = takeoff_ = false;
        wiping_ = false;
        flight_.reset();
        aim_.reset();
        recorded_launch_.reset();
        deferred_pop_ = static_cast<std::size_t>(-1);
        current_class_ = 0;
        manual_ = 0.f;
        held_.clear();
        pulses_.clear();
        joined_ = false; // FullReset 82468C10
        settle_ = tuning_.settle_ticks;
        stuck_ = not_stuck_ = stuck_before_start_ = 0;
        t_ = predicted_ = last_t_ = line_ref.time[index];
        for (std::size_t j = 0; j <= index; ++j) fired_.insert(link_ * 100000 + j); // the tricks behind the respawn stay done
        selector_ = rf::StateSelector{};
        selector_.reset_systems();
        post_ = rf::PostInputPlayer{};
        place_board(deck);
        teleported_ = true;
        std::cout << "PHYSICAL_LEADER respawn at node " << index << " of link " << link_ << " (t " << t_ << ") at tick " << lab_.ticks() << std::endl;
    }
    // A WipeoutGround tick (HOST until the ragdoll: the body stays where he fell, the graph in its wipeout phase, the board free).
    void wiping_tick(gs::TickOutput& out) {
        last_ = out;
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (wipeout_ && lab_.skater()) { // Wipeout300 Update 82D3B9C8 (main.cpp 7697): the ragdoll and Skeleton::UpdateWipeout
            fill_processed(out);
            wpo::AdvanceContext ac;
            ac.lab = &lab_; ac.actor = lab_.skater(); ac.world = trajectory_world_.get(); ac.roots = &roots_; ac.p = wp_;
            ac.physical_com = wpo::vec_of(lab_.skater()->com.centre_of_mass);
            const auto& sim = deck_profile_->simulation;
            ac.gravity = {f(sim[36]), f(sim[37]), f(sim[38]), 0.f};
            for (unsigned i = 0; i < 24; ++i) ac.animation_parts[i] = wpo::frame_of(out.parts[i]);
            ac.animation_to_world_input = roots_.animation_to_world;
            wpo::advance(*wipeout_, ac);
            drive_frames_ = ac.drive_frames;
            graph_->set_skeleton_root(roots_.animation_to_world);
            end_line_tests();
            capture_com_before();
            lab_.tick(world_);
            wipeout_post_physics(out);
            foot_ik_post_physics();
            wipe_state_timer_ += lab_.timestep();
            return;
        }
#endif
        roots_.animation_to_world = wipe_root_;
        graph_->set_skeleton_root(wipe_root_);
        lab_.tick(world_);
    }
    // The wipeout Processed of this tick (main.cpp 6980..6996).
    void fill_processed(const gs::TickOutput& out) {
        auto& p = wp_;
        p.flags_2468 = flags_2468_; p.flags_2472 = flags_2472_; p.flags_2476 = flags_2476_; p.flags_2480 = 0u; p.flags_2484 = flags_2484_; p.flags_2488 = flags_2488_;
        p.category_2512 = rf::state_category(mapped());
        p.timestep_2604 = lab_.timestep();
        p.state_timer_2664 = wiping_ ? wipe_state_timer_ : state_timer_;
        p.time_on_ground_2752 = time_on_ground_1352_;
        p.collision_scalar_2924 = 0.f;
        p.deck_velocity_400 = deck_v4(8);
        p.speed_2652 = rf::length(p.deck_velocity_400);
        p.ground_normal_464 = {out.wheel_normal[0], out.wheel_normal[1], out.wheel_normal[2], 0.f};
        p.up_544 = {out.reckoning_up[0], out.reckoning_up[1], out.reckoning_up[2], 0.f};
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (const auto* a = lab_.skater()) { p.com_position_592 = wpo::vec_of(a->com.centre_of_mass); p.com_velocity_608 = wpo::vec_of(a->com.velocity); }
#endif
        p.effective_192 = effective_192_;
        p.wipeout_control_2824 = out.wipeout_control_2824;
        p.wipeout_gesture_2916 = out.wipeout_gesture_2916;
        p.jump_fix_frames = static_cast<std::int32_t>(post_.jump_fix_frames_1308);
    }
    void capture_com_before() {
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (const auto* a = lab_.skater()) com_velocity_before_ = wpo::vec_of(a->com.velocity);
#endif
    }
    // main.cpp 8916..9030: BoardGround / SkeletonCollision feedback, the state's post-physics and wipeout checks, the IsWipeout /
    // IsRunout publication for the next graph tick and the Wipeout300 Fill.
    void wipeout_post_physics(const gs::TickOutput& out) {
#if defined(SKATE3_HAS_SKATER_DRIVES)
        if (!wipeout_ || !lab_.skater()) return;
        auto& o = *wipeout_;
        auto& actor = *lab_.skater();
        fill_processed(out);
        wpo::ContactInputs ci;
        ci.lab = &lab_;
        ci.reckoning_up = {out.reckoning_up[0], out.reckoning_up[1], out.reckoning_up[2], 0.f};
        ci.ground_normal_1216 = {out.reckoning_ground_normal[0], out.reckoning_ground_normal[1], out.reckoning_ground_normal[2], 0.f};
        ci.plane_point = deck_v4(4); // HOST: Processed496 (the ground history contact position) as the deck position
        ci.reference_velocity = deck_v4(8);
        ci.com_velocity = com_velocity_before_;
        ci.animation_to_world = roots_.animation_to_world;
        ci.drive_frames = drive_frames_;
        wpo::observe_contacts(o, actor, wp_, ci);
        if (wiping_) wpo::post_physics(o, actor);
        const auto ops = research::reference_skater_spawn_candidate();
        wpo::ObservationInputs oi;
        oi.deck = wpo::frame_of(research::skater_part_transform(research::PoseWords{0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0, 0, 0, 0, 0x3f800000u, 0, 0, 0, 0, 0},
                                                                 lab_.body(), ops));
        oi.input_board = roots_.animated_board_target(wpo::frame_of(out.parts[0]));
        oi.world_to_animation = roots_.world_to_animation;
        oi.flip_active = out.body_flipping;
        oi.flip_requested_speed = out.flip_requested_speed;
        oi.system_up_y = out.reckoning_system[1][1];
        const auto frame = wpo::observations(o, wp_, oi);
        const auto& mode = o.mode(physics_mode_);
        const auto before = o.requests.reasons;
        const PS state = mapped();
        if (state == PS::PhysicsGround) wpo::wo::check_ground(o.requests, o.s.requests, mode, frame);
        else if (state == PS::GroundAnimation) wpo::wo::check_ground_animation(o.requests, o.s.requests, mode, frame, 1.f);
        else if (state == PS::PhysicsAir) wpo::wo::check_air(o.requests, o.s.requests, mode, frame, false);
        else if (gro::ViewerGrind::is_grind_state(rf::state_value(state))) wpo::wo::grind_post_check(o.requests, o.s.grind_post, frame);
        { // BoardMotionOutput 82C02A80: Skateboard172 -> the next Processed2736
            const rf::V4 dv = deck_v4(8), n = ci.ground_normal_1216;
            const float along = rf::dot3(dv, n);
            const rf::V4 ground{dv[0] - n[0] * along, dv[1] - n[1] * along, dv[2] - n[2] * along, 0.f};
            o.landing_angle_2736 = wpo::wo::travel_angle(deck_forward_96_, ground, n, out.reckoning_ground[1]);
        }
        const auto ri = wp_.request_input();
        wants_wipeout_ = wpo::wo::requests_wipeout(o.requests, ri);
        wants_runout_ = wpo::wo::requests_runout(o.requests, ri);
        if (o.requests.reasons != before) {
            std::cout << "PHYSICAL_LEADER bail rules at tick " << lab_.ticks() << ": state " << rf::state_value(state) << " requests";
            for (std::size_t r = 0; r < o.requests.reasons.size(); ++r) if (o.requests.reasons[r] && !before[r]) std::cout << ' ' << r;
            std::cout << " | IsWipeout " << wants_wipeout_ << " landing angle " << frame.landing_angle << " pose error " << frame.maximum_pose_error << std::endl;
        }
        if (wiping_) { // Fill 82D3EEE8
            wipe_fill_ = wpo::fill(o, actor);
            if (wipe_fill_->request_teleport_69 && !teleport_pending_)
                std::cout << "PHYSICAL_LEADER recovery requests the teleport after " << o.state.time << " s" << std::endl;
            teleport_pending_ = wipe_fill_->request_teleport_69;
        }
#else
        (void)out;
#endif
    }
    // main.cpp reset_skater_to_animation (6452): the parts on this tick's animation pose, at rest; the record / COM re-seeded.
    void reset_skater_to_animation(const gs::TickOutput& out) {
#if defined(SKATE3_HAS_SKATER_DRIVES)
        auto* a = lab_.skater();
        if (!a) return;
        auto& actor = *a;
        const auto ops = research::reference_skater_spawn_candidate();
        const auto carrier = wpo::words_of(rf::compose_affine(roots_.animation_to_world, wpo::frame_of(out.parts[0])));
        const auto pose = actor.animation_world_pose(out.parts, carrier);
        auto com_frame = pose[23];
        for (unsigned k = 0; k < 3; ++k) {
            float sum = 0.f;
            for (unsigned i = 0; i < 24; ++i) sum += f(actor.weights.fractional[i]) * f(pose[i][12 + k]);
            com_frame[12 + k] = std::bit_cast<std::uint32_t>(sum);
        }
        const auto& sim = deck_profile_->simulation;
        for (unsigned i = 0; i < 26; ++i) {
            research::set_part_transform(actor.state.parts[i], i < 24 ? pose[i] : com_frame, ops);
            auto& b = actor.state.parts[i].body;
            for (unsigned k = 0; k < 3; ++k) { b[8 + k] = 0u; b[12 + k] = 0u; b[36 + k] = sim[36 + k]; b[40 + k] = 0u; }
        }
        actor.record = {};
        actor.com = {};
        research::seed_com_publication(actor.com, actor.state);
        for (unsigned k = 0; k < 2; ++k)
            research::update_physical_record(actor.record, research::skater_part_transform(actor.state.parts[0].local_mass_frame, actor.state.parts[0].body, ops),
                                             actor.state, actor.weights, ops);
        actor.com.centre_of_mass = actor.com.previous = actor.record.centre_of_mass;
        actor.com.velocity = {};
        std::cout << "PHYSICAL_LEADER body reset to the animation at tick " << lab_.ticks() << std::endl;
#else
        (void)out;
#endif
    }

    // ---- the game's grind owner (main.cpp game_owner_tick)
    // The leader's PhysicalStateId: a grind state, else his own ground / takeoff (GroundAnimation) / air.
    PS mapped() const { return wiping_ ? PS::WipeoutGround : grinding_ ? grind_state_ : air_ ? (takeoff_ ? PS::GroundAnimation : PS::PhysicsAir) : PS::PhysicsGround; }
    void bind_grind_board() { // main.cpp grind_board: the lab adapters of the native board calls
        board_.apply_world_force = [this](const rf::V4& force, const rf::V4& point) { lab_.add_deck_world_force({force[0], force[1], force[2]}, {point[0], point[1], point[2]}); };
        board_.set_hook_transform = [this](const grd::Frame4& frame) {
            research::AnimationPoseFrame pose;
            for (unsigned c = 0; c < 4; ++c) for (unsigned k = 0; k < 4; ++k) pose.board[c][k] = std::bit_cast<std::uint32_t>(frame[c][k]);
            lab_.set_hook_target(research::animation_board_quaternion(pose.board, research::reference_joint_build_candidate()), pose.board);
        };
        board_.enable_angular_only = [this] { lab_.enter_air(); };
        board_.disable_animation = [this] { lab_.enter_ground(); };
        board_.set_velocity_all = [this](const rf::V4& v) { lab_.set_linear_velocity({v[0], v[1], v[2]}); };
        board_.set_deck_angular_drag = [this](float drag) { lab_.set_angular_drag(6, drag); };
        board_.set_wheel_angular_drag = [this](std::size_t w, float drag) { lab_.set_angular_drag(w, drag); };
        board_.set_feet_collision_disabled = [](bool) {}; // HOST: a board-only leader has no foot volumes
        board_.request_wipeout = [this](std::size_t reason) {
            std::cout << "PHYSICAL_LEADER grind wipeout request " << reason << " at tick " << lab_.ticks() << std::endl;
            if (!wipe_request_) wipe_request_ = "grind request " + std::to_string(reason);
        };
    }
    void grind_materials(grd::MaterialMode mode) { // 82D89DC0 / 82C090C0 (main.cpp grind_materials)
        if (mode == grd::MaterialMode::Unchanged) return;
        lab_.set_board_material_override(std::nullopt);
        if (mode == grd::MaterialMode::Standard) lab_.set_wheel_material(lab_.standard_wheel_material());
        lab_.set_grind_materials(mode == grd::MaterialMode::Grind);
        lab_.set_collision_group(4);
    }
    // ProcessInput's grind part (GrindManager PreUpdate 82D8A828), PostInput 82DB5588 (GrindManager PostUpdate 82D8AB08 first, the
    // jump edge filter and latches; no trajectory selector: bit 10 clear), CalcSuggestedState 82D8ADE8, then the leader's state change.
    void select_state(const gs::TickOutput& out) {
        const PS current = mapped();
        if (current != last_state_) { state_timer_ = 0.f; last_state_ = current; }
        const float dt = lab_.timestep();
        const auto materials = [this](grd::MaterialMode mode) { grind_materials(mode); };
        auto& gp = grind_->processed;
        gp.state_2504 = gp.state_2508 = rf::state_value(current);
        gp.category_2512 = rf::state_category(current);
        gp.flags_2468 = flags_2468_; gp.flags_2472 = flags_2472_; gp.flags_2476 = flags_2476_; gp.flags_2484 = 0u; gp.flags_2488 = flags_2488_;
        gp.velocity_400 = deck_v4(8);
        gp.speed_2652 = rf::length(gp.velocity_400);
        gp.wheel_count_2556 = wheel_count_;
        gp.grind_words_2532_2536 = grind_->output().words_136_140;
        gp.timestep_2604 = dt;
        gp.state_timer_2664 = state_timer_;
        gp.ground_normal_464 = {out.wheel_normal[0], out.wheel_normal[1], out.wheel_normal[2], out.wheel_normal[3]};
        gp.up_544 = {out.reckoning_up[0], out.reckoning_up[1], out.reckoning_up[2], 0.f};
        gp.com_velocity_608 = deck_v4(8); // board only: the deck velocity (main.cpp skater_com without a skater)
        auto& gc = grind_->context;
        gc.board = deck_frame();
        gc.air_counter = selector_.post_grind_jump_counter;
        gc.tip_state = gp.state_2504;
        gc.air_targeting_grind_9653 = false; // HOST: no trajectory selector grind lock
        gc.balance_2720 = out.balance_2720;
        gc.translation_2796 = out.grind_translation_2796;
        gc.stability_nudge_2800 = out.grind_stability_nudge_2800;
        gc.up_down_2804 = out.grind_up_down_2804;
        gc.grab_min_height_2808 = out.grind_grab_min_height_2808;
        grind_->pre_update(materials);
        for (const std::size_t reason : grind_->post_update(materials))
        {
            std::cout << "PHYSICAL_LEADER grind engagement wipeout request " << reason << " at tick " << lab_.ticks() << std::endl;
            if (!wipe_request_) wipe_request_ = "grind engagement " + std::to_string(reason);
        }
        flags_2476_ = gp.flags_2476;
        const auto com = rf::transform_point(roots_.animation_to_world, {f(out.com[0]), f(out.com[1]), f(out.com[2]), 0.f});
        grind_->update_context(gc.board[3], {com[0], com[1], com[2], 0.f}, lock_distance_);
        rf::PostInputFrame pin;
        pin.flags_2468 = flags_2468_; pin.flags_2472 = flags_2472_;
        pin.current_state_2508 = rf::state_value(current);
        rf::run_post_input(post_, pin, [] { return false; });
        flags_2468_ = pin.flags_2468; flags_2472_ = pin.flags_2472;
        flags_2468_ |= gp.flags_2468 & 0x0004'0000u; // engagement wipeout bit 18 (post_input.rs)
        rf::StateSelectionInput si;
        auto& p = si.processed;
        p.flags_2468 = flags_2468_; p.flags_2472 = flags_2472_; p.flags_2476 = flags_2476_; p.flags_2488 = flags_2488_;
        p.category_2512 = rf::state_category(current);
        p.wheel_contact_count_2556 = wheel_count_;
        p.field_2572 = pin.state_frames_2572;
        p.state_timer_2664 = state_timer_;
        p.grind_type_1248 = grind_->investigation().family_1248;
        p.grind_candidate_1488 = grind_->investigation().valid_1488;
        p.grind_investigation_flags_1516 = grind_->investigation().flags_1516;
        si.skateboard_contact_count_869 = static_cast<std::uint8_t>(wheel_count_);
        si.board_body = {wheel_count_ > 0 ? 0.f : rf::bits(0x3E4CCCCDu), time_without_wheels_}; // HOST: no wheel lines
        si.skeleton = {0u, 1.f, selector_settings_.animated_board_threshold};                  // HOST: never an animated board
        si.normal_off_ground = selector_settings_.normal_off_ground;
        si.skitching_off_ground = selector_settings_.skitching_off_ground;
        const PS next = selector_.calculate(current, si);
        if (current_class_ == 5 && !grinding_ && probe_lines_ < 40) { // diagnostic: a grind node without a grind state
            ++probe_lines_;
            const auto& g = grind_->investigation();
            const auto& d = lab_.body();
            std::cout << "PHYSICAL_LEADER grind probe tick " << lab_.ticks() << " state " << rf::state_value(current) << " -> " << rf::state_value(next)
                      << " valid " << g.valid_1488 << " family " << g.family_1248 << " entry " << g.entry_kind_1252 << " flags1516 " << std::hex << g.flags_1516 << std::dec
                      << " point " << g.point_1120[0] << ',' << g.point_1120[1] << ',' << g.point_1120[2] << " dir " << g.direction_1136[0] << ',' << g.direction_1136[2]
                      << " deck " << f(d[4]) << ',' << f(d[5]) << ',' << f(d[6]) << " v " << f(d[8]) << ',' << f(d[9]) << ',' << f(d[10])
                      << " Z " << f(d[24]) << ',' << f(d[26]) << " wheels " << wheel_count_ << " recorded " << grind_node_position_[0] << ','
                      << grind_node_position_[1] << ',' << grind_node_position_[2] << std::endl;
        }
        const auto grindish = [](PS s) { return gro::ViewerGrind::is_grind_state(rf::state_value(s)); };
        if (grindish(next)) {
            if (grinding_ && next == grind_state_) return;
            if (grinding_) grind_->exit(board_);
            else { if (!air_) ground_exit(); air_ = takeoff_ = false; }
            grind_->enter(rf::state_value(next), deck_frame(), board_);
            grinding_ = true;
            grind_state_ = next;
            const auto& g = grind_->investigation();
            std::cout << "PHYSICAL_LEADER grind enter " << rf::state_value(next) << " from " << rf::state_value(current) << " at tick " << lab_.ticks()
                      << " | rail point " << g.point_1120[0] << ',' << g.point_1120[1] << ',' << g.point_1120[2] << " deck " << f(lab_.body()[4]) << ','
                      << f(lab_.body()[5]) << ',' << f(lab_.body()[6]) << " speed " << rf::length(deck_v4(8)) << std::endl;
            return;
        }
        if (!grinding_) return; // the ground / air changes stay the leader's own (HOST)
        grind_->exit(board_);
        grinding_ = false;
        grind_shown_.clear();
        recorded_launch_.reset();
        if (rf::state_category(next) == 200u) {
            lab_.enter_air();
            air_ = true;
            takeoff_ = false;
            launch_tick_ = lab_.ticks();
            if (aim_ && aim_->seconds > 0.1f) { // a pop off the rail: the same HOST AI-path launch as a ground pop (launch())
                const V3 p0{f(lab_.body()[4]), f(lab_.body()[5]), f(lab_.body()[6])};
                const V3 e = sub(p0, aim_->from);
                if (dot(e, e) < 5.04f) {
                    const float t = aim_->seconds;
                    const V3 v{(aim_->to[0] - p0[0]) / t, (aim_->to[1] - p0[1]) / t + 0.5f * 9.8f * t, (aim_->to[2] - p0[2]) / t};
                    lab_.set_linear_velocity({v[0], v[1], v[2]});
                    flight_ = Flight{p0, v, lab_.ticks(), t};
                    enter_known_air(p0, v, t);
                    std::cout << "PHYSICAL_LEADER grind pop aimed at the recorded " << (aim_->grind ? "grind start " : "landing ") << aim_->to[0] << ','
                              << aim_->to[1] << ',' << aim_->to[2] << " in " << t << " s (take-off " << std::sqrt(dot(e, e)) << " m off)" << std::endl;
                }
            }
            aim_.reset();
            std::cout << "PHYSICAL_LEADER grind exit " << rf::state_value(current) << " -> air " << rf::state_value(next) << " at tick " << lab_.ticks()
                      << " velocity " << f(lab_.body()[8]) << ',' << f(lab_.body()[9]) << ',' << f(lab_.body()[10]) << std::endl;
        } else {
            std::cout << "PHYSICAL_LEADER grind exit " << rf::state_value(current) << " -> " << rf::state_value(next) << " (ground) at tick " << lab_.ticks() << std::endl;
            air_ = takeoff_ = false;
            land("off the rail", 400u);
        }
    }
    // The grind state's Update (common 82D3F4E8 / Nonspecific 82D42DF0) and the skeleton update it asks for (main.cpp 7236..7300).
    void grind_update(gs::TickOutput& out) {
        const auto& d = lab_.body();
        grd::GrindTickInput gi;
        gi.deck = deck_frame();
        const bool flipped = (flags_2468_ & 0x0010'0000u) != 0u;
        gi.effective_forward = flipped ? rf::V4{-f(d[24]), -f(d[25]), -f(d[26]), 0.f} : rf::V4{f(d[24]), f(d[25]), f(d[26]), 0.f};
        gi.total_mass_2660 = lab_.total_body_mass();
        gi.update_frequency = lab_.update_frequency();
        auto& gp = grind_->processed;
        gp.flags_2468 = flags_2468_; gp.flags_2472 = flags_2472_; gp.flags_2476 = flags_2476_; gp.flags_2484 = 0u; gp.flags_2488 = flags_2488_;
        gi.processed = &gp;
        gi.state_variant_2528 = static_cast<std::uint32_t>(physics_mode_);
        gi.jump_strength = out.jump.jump_strength;
        gi.stability_nudge_2800 = out.grind_stability_nudge_2800;
        gi.wheel_contacts = wheels_;
        board_.apply_anti_flip = [&] {
            if (!ground_settings_) return;
            const auto t = toolkit(flipped);
            const rf::V4 up{out.reckoning_up[0], out.reckoning_up[1], out.reckoning_up[2], 0.f};
            const auto v = gr::anti_flip(ground_settings_->anti_flip_, {flags_2468_, out.ground.balance_2720, t.deck_z, t.deck_x, up});
            lab_.apply_angular_displacement({v[0], v[1], v[2]});
        };
        board_.apply_reckoning = [&](const grd::GrindReckoning& r) { // G6: UpdateGrindStates inside the Update
            const auto fr = graph_->apply_grind_reckoning({r.normal, r.heading, r.smoothing, r.reverse_stance, false, true});
            out.reckoning_system = fr.system; out.reckoning_ground = fr.ground; out.reckoning_up = fr.up; out.reckoning_ground_normal = fr.ground_normal;
        };
        const auto result = grind_->update(gi, flags_2476_, board_);
        board_.apply_anti_flip = nullptr;
        board_.apply_reckoning = nullptr;
        const float dt = lab_.timestep();
        if (result.prediction_velocity) { // 82D40CFC: predicted board position = position + v dt
            const auto& v = *result.prediction_velocity;
            roots_.supplied_prediction = rf::V4{std::fma(v[0], dt, f(d[4])), std::fma(v[1], dt, f(d[5])), std::fma(v[2], dt, f(d[6])), 0.f};
        }
        if (result.jumped_now) {
            std::cout << "PHYSICAL_LEADER grind pop from " << rf::state_value(grind_state_) << " at tick " << lab_.ticks() << " velocity "
                      << f(d[8]) << ',' << f(d[9]) << ',' << f(d[10]) << std::endl;
            hook_from_animation(out, false);
        } else if (result.ground_skeleton) { // HOST: the ground skeleton update also for Nonspecific's animated target (never animated here)
            update_roots(out, true);
            capture_board_error();
        }
        if (result.launched_velocity) lab_.set_linear_velocity({(*result.launched_velocity)[0], (*result.launched_velocity)[1], (*result.launched_velocity)[2]});
    }

    // HOST grind: the board carried along the recorded rail (the line's board pose and velocity at the predicted point) instead of
    // retail's grind physics (Grind 400..405 owner: ViewerGrind in the player's port). Ends at the EndTrick node, the next trick, a
    // recorded airborne node (the pop off the rail: the line's velocity there) or the link's end.
    void run_grind(float frames) {
        V3 v{};
        const auto at = sample_ahead(predicted_, 0.f, &v);
        if (at.flags & 4) { end_grind("off the rail"); return; }
        bp::M deck = rf::kIdentity;
        const auto m = lw::pose_matrix(at.board, at.position);
        for (int c = 0; c < 4; ++c) deck[c] = {m[c * 4], m[c * 4 + 1], m[c * 4 + 2], 0.f};
        if (at.flags & 1) for (int c : {0, 2}) for (int k = 0; k < 3; ++k) deck[c][k] = -deck[c][k];
        const auto& d = lab_.body();
        if (deck[2][0] * f(d[24]) + deck[2][2] * f(d[26]) < 0.f) for (int c : {0, 2}) for (int k = 0; k < 3; ++k) deck[c][k] = -deck[c][k]; // keep the deck's facing
        bp::set_board_transform(lab_, deck);
        lab_.set_linear_velocity({v[0] * frames, v[1] * frames, v[2] * frames});
    }
    void end_grind(const char* why) {
        if (!grinding_) return;
        grinding_ = false;
        std::cout << "PHYSICAL_LEADER grind " << grind_name_ << " ended (" << why << ") at tick " << lab_.ticks() << std::endl;
        V3 v{};
        const auto at = sample_ahead(predicted_, 0.f, &v);
        if (at.flags & 4) { // off the rail into the air: the recorded velocity, the air until the wheels touch
            lab_.enter_air();
            lab_.set_linear_velocity({v[0], v[1], v[2]});
            air_ = true;
            takeoff_ = false;
            launch_tick_ = lab_.ticks();
        }
        if (current_class_ == 5) current_class_ = 0;
    }

    void publish() {
        out_.valid = started_;
        if (!started_) return;
        const auto& d = lab_.body();
        lw::Mat4 deck{};
        for (int c = 0; c < 3; ++c) for (int k = 0; k < 3; ++k) deck[c * 4 + k] = f(d[16 + 4 * c + k]);
        deck[12] = f(d[4]); deck[13] = f(d[5]); deck[14] = f(d[6]); deck[15] = 1.f;
        out_.deck = deck;
        lw::Mat4 root{};
        for (int c = 0; c < 4; ++c) for (int k = 0; k < 3; ++k) root[c * 4 + k] = roots_.animation_to_world[c][k];
        root[15] = 1.f;
        out_.root = root;
        out_.pose = graph_->pose_sqt();
        out_.ragdoll = false;
        if (wipeout_ && !wiping_) out_.ragdoll = ragdoll_pose(out_.pose); // riding: the same render pose (feet from the IK'd parts)
        if (wiping_ && wipeout_) {
            out_.ragdoll = ragdoll_pose(out_.pose);
            if (lab_.ticks() >= ragdoll_log_tick_) { // diagnostic: the ragdoll pose and where the body is
                ragdoll_log_tick_ = lab_.ticks() + 20;
#if defined(SKATE3_HAS_SKATER_DRIVES)
                const auto hips = bp::body_matrix(lab_.skater()->state.parts[23].body);
                const auto head = bp::body_matrix(lab_.skater()->state.parts[1].body);
                std::cout << "PHYSICAL_LEADER ragdoll tick " << lab_.ticks() << " pose " << out_.ragdoll << " (" << out_.pose.size() << " bones, parents "
                          << render_parents_.size() << ") hips " << hips[3][0] << ',' << hips[3][1] << ',' << hips[3][2] << " head y " << head[3][1]
                          << " root " << roots_.animation_to_world[3][0] << ',' << roots_.animation_to_world[3][1] << ',' << roots_.animation_to_world[3][2]
                          << " group " << lab_.skater()->assembly_group << " graph " << last_.tree << std::endl;
#endif
            }
        }
        out_.velocity = {f(d[8]), f(d[9]), f(d[10])};
        out_.airborne = air_;
        out_.link = link_;
        out_.line_seconds = t_;
        out_.tree = last_.tree;
        out_.off_path = off_;
        out_.sig = sig_;
    }

    // The game's render pose (main.cpp 13311, render_pose.rs / 82DB95E8) for a ragdoll: the animation globals with the 24 mapped bones
    // taken from the physical parts in animation space (part x inverse physics frame), the mapped locals against the nearest physical
    // ancestor, the rest of the animation locals unchanged. Returns false when the tables are missing.
    bool ragdoll_pose(std::vector<anim::Sqt>& locals) {
#if defined(SKATE3_HAS_SKATER_DRIVES)
        const auto* actor = lab_.skater();
        if (!actor || locals.empty()) return false;
        if (render_parents_.empty()) {
            render_parents_ = graph_->bone_parents();
            render_part_bone_ = graph_->part_bones();
            const auto frames = graph_->part_physics_frames();
            for (unsigned i = 0; i < 24; ++i) render_inverse_physics_[i] = inverse_affine(wpo::frame_of(frames[i]));
            for (unsigned i = 0; i < 24; ++i) {
                render_parent_part_[i] = -1;
                for (std::int32_t b = render_parents_[render_part_bone_[i]]; b >= 0 && render_parent_part_[i] < 0; b = render_parents_[static_cast<std::size_t>(b)])
                    for (unsigned k = 0; k < 24; ++k) if (render_part_bone_[k] == static_cast<std::size_t>(b)) { render_parent_part_[i] = static_cast<int>(k); break; }
            }
        }
        if (render_parents_.size() != locals.size()) return false;
        std::vector<rf::Frame> m(locals.size());
        for (std::size_t b = 0; b < locals.size(); ++b) {
            const auto x = anim::sqt_to_matrix(locals[b]);
            for (unsigned c = 0; c < 4; ++c) m[b][c] = {x[c][0], x[c][1], x[c][2], c == 3 ? 0.f : 0.f};
        }
        auto globals = m;
        for (std::size_t b = 0; b < globals.size(); ++b) { const auto p = render_parents_[b]; if (p > 0) globals[b] = rf::compose_affine(globals[static_cast<std::size_t>(p)], globals[b]); }
        const auto& w2a = roots_.world_to_animation;
        for (unsigned i = 0; i < 24; ++i)
            globals[render_part_bone_[i]] = rf::compose_affine(w2a, rf::compose_affine(bp::body_matrix(actor->state.parts[i].body), render_inverse_physics_[i]));
        for (int i = 23; i >= 0; --i) {
            const auto bone = render_part_bone_[static_cast<std::size_t>(i)];
            const int parent = render_parent_part_[static_cast<std::size_t>(i)];
            m[bone] = parent < 0 ? globals[bone] : rf::compose_affine(rf::inverse_rigid(globals[render_part_bone_[static_cast<std::size_t>(parent)]]), globals[bone]);
        }
        for (unsigned i = 0; i < 24; ++i) locals[render_part_bone_[i]] = sqt_of(m[render_part_bone_[i]]);
        return true;
#else
        (void)locals;
        return false;
#endif
    }
    static rf::Frame inverse_affine(const rf::Frame& a) {
        const auto& x = a[0]; const auto& y = a[1]; const auto& z = a[2];
        const float det = x[0] * (y[1] * z[2] - y[2] * z[1]) - y[0] * (x[1] * z[2] - x[2] * z[1]) + z[0] * (x[1] * y[2] - x[2] * y[1]);
        const float s = det != 0.f ? 1.f / det : 0.f;
        rf::Frame r{};
        // rows of the inverse 3x3 (columns [c][k] = axis c component k)
        r[0] = {(y[1] * z[2] - z[1] * y[2]) * s, (z[1] * x[2] - x[1] * z[2]) * s, (x[1] * y[2] - y[1] * x[2]) * s, 0.f};
        r[1] = {(z[0] * y[2] - y[0] * z[2]) * s, (x[0] * z[2] - z[0] * x[2]) * s, (y[0] * x[2] - x[0] * y[2]) * s, 0.f};
        r[2] = {(y[0] * z[1] - z[0] * y[1]) * s, (z[0] * x[1] - x[0] * z[1]) * s, (x[0] * y[1] - y[0] * x[1]) * s, 0.f};
        const auto& t = a[3];
        r[3] = {-(r[0][0] * t[0] + r[1][0] * t[1] + r[2][0] * t[2]), -(r[0][1] * t[0] + r[1][1] * t[1] + r[2][1] * t[2]),
                -(r[0][2] * t[0] + r[1][2] * t[1] + r[2][2] * t[2]), 0.f};
        return r;
    }
    // sqt_to_matrix's inverse (unit scale): the rotation quaternion (x, y, z, w) of the orthonormalized basis and the translation.
    static anim::Sqt sqt_of(const rf::Frame& source) {
        const auto m = rf::orthonormalize(source);
        const auto R = [&](int r, int c) { return m[c][r]; };
        float x, y, z, w;
        const float trace = R(0, 0) + R(1, 1) + R(2, 2);
        if (trace > 0.f) {
            const float s = std::sqrt(trace + 1.f) * 2.f;
            w = 0.25f * s; x = (R(2, 1) - R(1, 2)) / s; y = (R(0, 2) - R(2, 0)) / s; z = (R(1, 0) - R(0, 1)) / s;
        } else if (R(0, 0) > R(1, 1) && R(0, 0) > R(2, 2)) {
            const float s = std::sqrt(1.f + R(0, 0) - R(1, 1) - R(2, 2)) * 2.f;
            w = (R(2, 1) - R(1, 2)) / s; x = 0.25f * s; y = (R(0, 1) + R(1, 0)) / s; z = (R(0, 2) + R(2, 0)) / s;
        } else if (R(1, 1) > R(2, 2)) {
            const float s = std::sqrt(1.f + R(1, 1) - R(0, 0) - R(2, 2)) * 2.f;
            w = (R(0, 2) - R(2, 0)) / s; x = (R(0, 1) + R(1, 0)) / s; y = 0.25f * s; z = (R(1, 2) + R(2, 1)) / s;
        } else {
            const float s = std::sqrt(1.f + R(2, 2) - R(0, 0) - R(1, 1)) * 2.f;
            w = (R(1, 0) - R(0, 1)) / s; x = (R(0, 2) + R(2, 0)) / s; y = (R(1, 2) + R(2, 1)) / s; z = 0.25f * s;
        }
        anim::Sqt q;
        q.rotation = {x, y, z, w};
        q.translation = {source[3][0], source[3][1], source[3][2], 1.f};
        return q;
    }

    research::DeckLab lab_;
    std::unique_ptr<gs::GraphSkater> graph_;
    const CollisionWorld& world_;
    std::size_t physics_mode_ = 0;
    Tuning tuning_;
    rf::SkeletonRootFrames roots_;
    rf::BoardAnimation board_animation_;
    rf::BoardAnimationSettings board_animation_settings_{};
    std::vector<const lw::AiPath*> route_;
    std::unordered_map<int, std::string> names_;
    std::size_t link_ = 0;
    float t_ = 0.f, predicted_ = 0.f, accumulator_ = 0.f, manual_ = 0.f, off_ = 0.f, narrowest_ = 0.5f;
    bool started_ = false, joined_ = false, done_ = false, air_ = false, takeoff_ = false;
    std::array<float, 2> truck_applied_{}; // the graph's truck targets of the previous tick
    int settle_ = 0, since_air_ = 100;
    std::uint8_t current_class_ = 0;
    std::vector<std::pair<std::string, float>> held_, pulses_;
    std::set<std::size_t> fired_;
    // the ground owner (main.cpp ground_state / manual_state / speed_state and the ProcessInput words it reads)
    static constexpr float kWheelHardness = 0.7f; // Processed2764 without a CAS record (0x3F333333)
    std::optional<gr::Settings> ground_settings_;
    research::ContactMaterialWords wheel_material_{};
    gr::PhysicsGroundState ground_state_;
    gr::manual::State manual_state_;
    gr::SpeedModelState speed_state_;
    float heading_previous_ = 0.f;
    std::uint32_t flags_2468_ = 0, flags_2472_ = 0, flags_2476_ = 0, flags_2488_ = 0;
    float time_on_ground_1352_ = 0.f, signed_ground_time_1356_ = 0.f, previous_spin_1360_ = 0.f, time_since_input_1348_ = 0.f, processed_2664_ = 0.f;
    std::uint32_t spin_frames_1324_ = 0;
    std::int32_t wheel_count_ = 0;
    rf::V4 effective_anim_z_224_{};
    bool grinding_ = false;
    // the grind owner (attach_grinds)
    std::unique_ptr<tr::TrajectoryWorld> trajectory_world_;
    std::unique_ptr<gro::ViewerGrind> grind_;
    grd::GrindBoard board_;
    float lock_distance_ = 0.f, state_timer_ = 0.f, time_without_wheels_ = 0.f;
    rf::StateSelectorSettings selector_settings_{};
    rf::StateSelector selector_;
    rf::PostInputPlayer post_;
    PS grind_state_ = PS::PhysicsGround, last_state_ = PS::PhysicsGround;
    std::array<bool, 4> wheels_{};
    std::string grind_shown_;
    int probe_lines_ = 40;
    std::array<float, 3> grind_node_position_{};
    std::size_t deferred_pop_ = static_cast<std::size_t>(-1);
    std::size_t manual_pending_ = static_cast<std::size_t>(-1); // the manual node whose Manual began early (link x 100000 + node)
    std::string grind_name_;
    std::int32_t grind_scorable_ = -1; // the event nodes already started this run (link x 100000 + node)
    std::optional<V3> recorded_launch_;
    struct Aim { V3 from{}, to{}; float seconds = 0.f; bool grind = false; };
    std::optional<Aim> aim_;
    struct Flight { V3 p0{}, v0{}; std::uint64_t tick = 0; float seconds = 0.f; };
    std::optional<Flight> flight_;
    std::optional<std::array<float, 2>> air_ref_;
    std::optional<std::array<float, 2>> board_adjust_; // BoardAdjustAngle / Mag for this air (CalculateRequiredBoardAdjustForLanding)
    std::optional<ka::Settings> known_air_settings_;
    std::optional<ka::ModeSettings> known_air_mode_;
    std::optional<ka::State> known_air_;
    std::optional<gaa::Settings> grind_air_settings_;
    gaa::State grind_air_{};
    gaa::SkateboardOffset board_offset_{};
    std::uint64_t grind_air_ticks_ = 0;
    bool known_air_clear_ = false; // root yaw / recorded skater yaw at the take-off (TurnInAir)
    // wipeouts / respawn
    bool wiping_ = false;
    std::optional<std::string> wipe_request_;
    int wipe_ticks_ = 0, stuck_ = 0, not_stuck_ = 0, stuck_before_start_ = 0;
    float max_wipeout_ = 3.f, last_t_ = 0.f, last_frames_ = 1.f, best_start_distance_ = 1e30f;
    std::size_t respawn_node_ = 0, respawn_link_ = 0;
    rf::Frame wipe_root_{};
    std::optional<std::uint64_t> bail_at_;
    std::optional<research::DeckProfile> deck_profile_;
    std::optional<research::SkaterProfile> parts_;
    // the wipeout owner (attach_body)
    std::optional<wpo::Owner> wipeout_;
    wpo::Processed wp_{};
    std::array<rf::Frame, 24> drive_frames_{};
    rf::Frame effective_192_ = rf::kIdentity;
    rf::V4 deck_forward_96_{}, com_velocity_before_{};
    std::uint32_t flags_2484_ = 0;
    bool wants_wipeout_ = false, wants_runout_ = false, teleport_pending_ = false, reset_body_pending_ = false;
    float wipe_state_timer_ = 0.f;
    std::optional<reference::wipeout::Output> wipe_fill_;
    std::vector<std::int32_t> render_parents_;
    std::array<std::size_t, 24> render_part_bone_{};
    std::array<rf::Frame, 24> render_inverse_physics_{};
    std::array<int, 24> render_parent_part_{};
    std::uint64_t ragdoll_log_tick_ = 0;
    // foot IK
    std::optional<fik::FootIk> foot_ik_;
    std::array<std::optional<fik::V4>, 2> foot_lines_player_{}, foot_lines_processed_{};
    std::array<fik::FootQuery, 2> foot_lines_pending_{};
    fik::Frame ik_physical_board_ = fik::kIdentity;
    std::array<float, 4> toe_contact_normal_{0.f, 1.f, 0.f, 0.f};
    bool teleported_ = false;
    bool air_trace_ = false;
    int air_trace_tail_ = 0;
    int grind_ticks_ = 0;
    std::uint64_t takeoff_tick_ = 0, launch_tick_ = 0;
    rf::V4 prepared_jump_{};
    research::PoseWords part0_{};
    V3 com_{};
    gs::TickOutput last_;
    std::string sig_;
    Output out_;
};

} // namespace skate3::viewer::physical_leader
