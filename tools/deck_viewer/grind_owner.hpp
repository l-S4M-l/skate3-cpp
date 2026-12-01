#pragma once
// The deck viewer's grind owner: binds the ported TU3 grind modules
// (grind_world / grind_core / grind_game / grind_state) to the viewer's frame
// order (main.cpp game_owner_tick, skate-game physics/frame.rs):
//   ProcessInput  GrindManager PreUpdate 82D8A828 (static query, materials,
//                 investigator, submitted surface probes)
//   PostInput     GrindManager PostUpdate 82D8AB08 (first, before the trajectory
//                 selector Update 82D68800) -> Processed1104..1519, 2476 jumper
//                 bits, 2468 bit 18
//   selection     Processed1248 / 1488 / 1516 -> CalcSuggestedState 82D8ADE8
//   Enter / Exit  grind 82D3F318 / 82D3F430, Nonspecific 82D42D80
//   Update        common 82D3F4E8 (substate 82D40AF8) / Nonspecific 82D42DF0
//   publication   ProcessOutput reset 82DE3518, grind Fill 82D40EA0, then after
//                 the solve the chromosome 82DEE508 and contact conditioner
//                 82DF0640 (run by the next tick before its graphs).
// The lab adapters (forces, hook, velocity, drag, materials, feet collision)
// are supplied by main.cpp as a GrindBoard.
#include "grind_state.hpp"
#include "graph_skater.hpp"
#include <iostream>
#include <memory>

namespace skate3::viewer::grind_owner {
namespace gr = reference::grind;
namespace tr = reference::trajectory;
using V = gr::V;

class ViewerGrind {
public:
    ViewerGrind(const anim::StockCollections& collections, const std::vector<assets::SkateRail>& rails,
                const std::vector<assets::SkateExtension>& extensions, const tr::TrajectoryWorld& world)
        : provider_(gr::StaticProvider::from_map(rails, extensions)), world_(&world),
          manager_(gr::ManagerSettings::load(collections)), runtime_(gr::RuntimeSettings::load(collections)),
          evaluator_(std::make_shared<gr::TrajectoryGrindEvaluator>()) {
        evaluator_->settings = gr::TrajectoryGrindSettings::load(collections);
        evaluator_->provider = &provider_;
        evaluator_->world = world_;
    }
    const gr::StaticProvider& provider() const { return provider_; }
    // ==== object dropper ==== live props add / remove grind rails: the provider is rebuilt in place (the evaluator keeps
    // pointing at provider_). HOST: call only while no grind is active.
    void rebuild_provider(const std::vector<assets::SkateRail>& rails, const std::vector<assets::SkateExtension>& extensions) {
        provider_ = gr::StaticProvider::from_map(rails, extensions);
        provider_.set_placed(placed_objects_, placed_pieces_);
    }
    // ==== park grinds ==== the placed objects (LWDynamicObjectMan 82C4C4E0) and skate.Park terrain pieces (terrain manager
    // 82868860) that GrindData::BoxTest 82C1EAD8 queries after the static records. set_placed replaces them (HOST: only while no
    // grind is active, as rebuild_provider); move_object updates one object's matrix in place.
    void set_placed(std::vector<gr::PlacedSplines> objects, std::vector<gr::PlacedSplines> pieces) {
        placed_objects_ = std::move(objects);
        placed_pieces_ = std::move(pieces);
        provider_.set_placed(placed_objects_, placed_pieces_);
        // HOST: the retained 82D69D68 result holds provider indices (TU3 keeps copies): drop the ones past the new layer.
        std::erase_if(evaluator_->nearby, [n = provider_.primitives().size()](std::size_t i) { return i >= n; });
    }
    void move_object(std::size_t object, const std::array<std::array<float, 4>, 4>& rows) {
        if (object < placed_objects_.size()) placed_objects_[object].rows = rows;
        provider_.move_object(object, rows);
    }
    // Each tick before PreUpdate: the objects' current matrices (82C4C4E0 reads the entity matrix per query). The same set (models
    // in order) moves in place; a changed set is placed again with the current pieces.
    void sync_objects(std::vector<gr::PlacedSplines> objects) {
        bool same = objects.size() == placed_objects_.size();
        for (std::size_t i = 0; same && i < objects.size(); ++i)
            same = objects[i].model == placed_objects_[i].model && objects[i].rails == placed_objects_[i].rails;
        if (!same) { set_placed(std::move(objects), placed_pieces_); return; }
        for (std::size_t i = 0; i < objects.size(); ++i)
            if (objects[i].rows != placed_objects_[i].rows) move_object(i, objects[i].rows);
    }
    // The selector's GrindEvaluator: the static provider and world; update_context
    // before each selector update (GrindContext::from_processed).
    tr::GrindEvaluator evaluator() const {
        return [e = evaluator_](tr::Prediction& prediction, bool acquire) { return (*e)(prediction, acquire); };
    }
    void update_context(const V& board_position, const V& body_position_592, float lock_distance) {
        evaluator_->context = gr::GrindContext{board_position, body_position_592};
        evaluator_->lock_distance = lock_distance;
    }

    // ---- ProcessInput: PreUpdate 82D8A828 ----
    gr::ManagerProcessed processed{};
    gr::ManagerContext context{};
    gr::ManagerHost host(const std::function<void(gr::MaterialMode)>& materials) const {
        gr::ManagerHost h;
        h.apply_material_mode = materials;
        h.surface_probe = [w = world_](std::size_t i, const gr::Probe& p) { return gr::surface_probe(*w, i, p); };
        h.force_exit_line = [w = world_](const V& a, const V& b) { return gr::force_exit_line(*w, a, b); };
        return h;
    }
    void pre_update(const std::function<void(gr::MaterialMode)>& materials) {
        pending_ = manager_.pre_update(processed, provider_, context, host(materials));
    }
    // ---- PostInput: PostUpdate 82D8AB08 (returns the wipeout reasons) ----
    std::vector<std::size_t> post_update(const std::function<void(gr::MaterialMode)>& materials) {
        if (!pending_) throw std::runtime_error("Grind post-input requires this tick's pre-input queries");
        auto result = manager_.post_update(processed, std::move(*pending_), context, host(materials));
        pending_.reset();
        observation_ = result.observation;
        return result.wipeout_reasons;
    }
    const gr::GrindInvestigationFields& investigation() const { return processed.grind; }
    gr::Jumper& jumper() { return manager_.jumper; }

    // ---- states ----
    static bool is_grind_state(std::uint32_t s) { return (s >= 400 && s <= 405) || s == 701; }
    void enter(std::uint32_t state, const gr::Frame4& deck, const gr::GrindBoard& board) {
        runtime_.enter(state, deck, board);
        reset_spin_ = state == 701; // 82D42D80 resets the shared spin pair
        entry_tick_ = true;
    }
    void exit(const gr::GrindBoard& board) { runtime_.exit(board); }
    gr::GrindTickResult update(const gr::GrindTickInput& in, std::uint32_t& flags_2476, const gr::GrindBoard& board) {
        if (!observation_) throw std::runtime_error("Grind Update requires the manager observation");
        auto result = runtime_.advance(in, *observation_, manager_.jumper, flags_2476, board);
        if (result.reckoning) {
            call_ = graph_skater::GrindReckoningCall{result.reckoning->normal, result.reckoning->heading, result.reckoning->smoothing,
                                                     result.reckoning->reverse_stance, reset_spin_, result.reckoning_applied};
            reset_spin_ = false;
        }
        return result;
    }
    // The reckoning call made by the next graph tick (consumed once).
    std::optional<graph_skater::GrindReckoningCall> take_call() {
        auto c = call_;
        call_.reset();
        return c;
    }
    std::optional<gr::Family> active() const { return runtime_.active(); }
    const gr::GrindRuntime::FrictionTrace& last_friction() const { return runtime_.last_friction(); }

    // ---- publication: ProcessOutput reset + grind Fill (before the solve) ----
    // Returns the Air 442 / 128 launch publication of a grind pop.
    std::optional<V> fill(std::uint32_t state) {
        output_ = gr::GrindOutputFields{};
        if (!is_grind_state(state)) return std::nullopt;
        if (!observation_) throw std::runtime_error("Grind Fill requires completed manager observation");
        const auto fx = runtime_.fill(*observation_, output_);
        // HOST: the Wipeout16 impulse (boardslide rail exit) has no wipeout owner here.
        return fx.air_jump_velocity_128;
    }
    // ---- after the solve (82DB7948 grinding 316, chromosome 82DEE508, camera 82DF0640) ----
    struct CompletedPose {
        V deck_right{}, deck_forward{}, deck_position{}, effective_forward{}, deck_com{};
        std::array<V, 2> feet{}; // physical record parts 19 / 15, column 0
        bool riding_fakie{};
        bool prepare_jump_439{}; // Processed2468 bit 21 -> Air 439
    };
    void condition(std::uint32_t state, const CompletedPose& pose) {
        auto& out = output_;
        out.grinding_316 = (out.words_136_140[1] == 1 || out.words_136_140[1] == 2) ? 1 : 0;
        std::optional<gr::Family> family;
        if (out.words_136_140[0] <= 5) family = static_cast<gr::Family>(out.words_136_140[0]);
        if (out.grinding_316 != 0 && !family) throw std::runtime_error("Active grind has an invalid native family");
        gr::ChromosomeInput in;
        in.category = state / 100 * 100;
        in.grinding_316 = out.grinding_316 != 0;
        in.air_event_439 = pose.prepare_jump_439;
        in.family = family;
        in.basic_right_0 = pose.deck_right;
        in.basic_forward_32 = pose.deck_forward;
        in.basic_position_48 = pose.deck_position;
        in.basic_location_axis_96 = pose.effective_forward;
        in.basic_twist_axis_128 = pose.effective_forward;
        in.basic_location_position_144 = pose.deck_com;
        in.feet_256_272 = pose.feet;
        in.fakie_155 = pose.riding_fakie;
        in.point = out.point_16;
        in.direction = out.direction_0;
        in.normal = out.normal_32;
        in.across = out.across_48;
        chromosome_.initialize_host_fakie(in.fakie_155);
        if (const auto p = chromosome_.update(in)) gr::publish_chromosome(*p, out);
        camera_.condition_fields(out);
    }
    const gr::GrindOutputFields& output() const { return output_; }
    void publish(graph_skater::PhysicalPublication& p, bool air_443, bool targeting_grind_213) const {
        p.grind_family_136 = output_.words_136_140[0];
        p.grind_approach_268 = output_.animation_chromosome_268[0];
        p.grind_trick_out_240 = output_.trick_out_240;
        p.grind_dropping_in_324 = output_.dropping_in_324 != 0;
        p.grind_tipslide_325 = output_.tipslide_325 != 0;
        p.grind_contact_318_322 = output_.flag_318 != 0 || output_.flag_322 != 0;
        p.grind_name_156 = output_.animation_name_156.words;
        p.grind_crouch_132 = output_.crouch_132;
        p.grind_scorable_152 = static_cast<std::int32_t>(output_.scorable_id_152);
        p.air_443 = air_443;
        p.targeting_grind_213 = targeting_grind_213;
    }
    std::string name() const { return text(output_.animation_name_156); }
    static std::string text(const anim::AttributeName& name) {
        std::string s;
        for (std::uint32_t word : name.words)
            for (const std::uint32_t weight : {79235168u, 2085136u, 54872u, 1444u, 38u, 1u}) {
                const std::uint32_t digit = word / weight;
                word %= weight;
                if (digit == 0) continue;
                s.push_back(digit <= 10 ? static_cast<char>('0' + digit - 1) : digit <= 36 ? static_cast<char>('A' + digit - 11) : '_');
            }
        return s;
    }
private:
    gr::StaticProvider provider_;
    std::vector<gr::PlacedSplines> placed_objects_, placed_pieces_;
    const tr::TrajectoryWorld* world_;
    gr::GrindInputState manager_;
    gr::GrindRuntime runtime_;
    gr::Chromosome chromosome_;
    gr::GrindCamera camera_;
    std::shared_ptr<gr::TrajectoryGrindEvaluator> evaluator_;
    std::optional<gr::ManagerPending> pending_;
    std::optional<gr::ManagerObservation> observation_;
    gr::GrindOutputFields output_{};
    std::optional<graph_skater::GrindReckoningCall> call_;
    bool reset_spin_{}, entry_tick_{};
};

} // namespace skate3::viewer::grind_owner
