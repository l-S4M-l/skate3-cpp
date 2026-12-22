#pragma once
// Graph-driven pose for AI skaters (research/follow_mission_animation/13_IMPLEMENTATION_ROADMAP.md, phases R1/R2).
//
// Retail AI skaters are ordinary skater actors whose AI controller writes the same intents a pad would (Actor::
// GenerateActionGraphIntents 82594310 -> PathController::Update 8246FA30) into the shared Action/Motion graphs. This wrapper runs the
// repo's stock-graph skater (`anim::SkaterAnimation`, TU3-generated controller semantics, the player's playback trees and
// transitions) for one NPC, fed by synthetic intents and a minimal set of ground-riding observations. It owns no physics: position and
// orientation still come from the recorded line. Observation coverage follows animation/host/tests/skater_animation_smoke.cpp (a
// wiring check, not a parity oracle): ground riding, constant board speed; everything else reset-valued. Airborne, trick, grind and
// off-board states are NOT fed here (the caller keeps its clip bridges for those and hands back to this driver after landing).
//
// Intent names are the Action-graph names the pad path emits (animation/input/src/intentions.cpp): Pushing, NewPush, LeftPush,
// RightPush, Brake, Turn, KickTurn, BodySpin, PhysBodySpin.
#include "skate3/io/long_path.hpp"
#include "skate3/anim/input/intent_map.hpp"
#include "skate3/anim/hand_animation.hpp"
#include "skate3/anim/skater_animation.hpp"
#include "ai_trick_intents.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cctype>
#include <filesystem>
#include <memory>
#include <utility>
#include <optional>
#include <string>
#include <vector>

namespace skate3::viewer::npc_graph {

struct Signals {
    float speed = 0.f;           // horizontal board speed (m/s), the graphs' PhysicsSpeed / forward speed
    bool push = false;           // push intent held
    bool new_push = false;       // a new stroke starts this tick
    bool push_right = true;      // which foot (RightPush / LeftPush)
    float brake = 0.f;           // Brake intent strength (GenerateBrakeIntents is continuous, 0..1)
    bool crouch = false;         // Crouch intent (node flag 0x02, GeneratePerFrameTrickIntents)
    float turn = 0.f;            // npc_intents::turn_intent (-1..1): Turn, KickTurn, BodySpin
    bool fakie = false;          // the recorded deck's +Z points against the travel; the actor's board_flipped state decides what that means
    // Tricks (PathController::GenerateTrickIntents / CheckForImpendingTrick write these intents; names are the Action-graph intents).
    std::string anticipation;    // e.g. "OllieAnticipation" while the pop is imminent (<= 60 frames before the event node)
    std::string trick;           // gesture name, e.g. "Ollie", "Kickflip" (animation/input gesture table)
    bool trick_start = false;    // ONE tick: Trick + gesture + GestureSpeed + TrickHeight pulses (animation/host/tests/action_reference_tests.cpp `flick`)
    bool hold_pattern = false;   // HoldPattern held while the trick runs in the air
    std::vector<std::pair<std::string, float>> held; // other held Action-graph intents (grabs: RightAirGrab, GroundBSGrab, TweakX, TweakY ...)
    std::vector<std::pair<std::string, float>> pulses; // intents written for one tick only (slide starts)
    float trick_height = 0.f;    // TrickHeight intent (retail AI always sends 1.0 for pop types, doc 25)
    bool dont_mirror = true;     // DontMirrorTrick on trick pulses (retail always; the harness can switch it off)
    float antic_mag = 0.f;       // AnticMag (retail GeneratePerFrameTrickIntents 824696B8: 1.0 while a pop is impending); > 0 also writes AnticAngle
    float antic_angle = 0.f;     // AnticAngle: 0 = Ollie anticipation, pi = Nollie (the only two values the retail AI writes, doc 26 sec. 1)
    bool offboard = false;       // line flag 0x08 (walking / running beside the board): filtered category 6, physics state 501, biped locomotion
    std::string grind;           // active grind's scorable name upper-cased ("BS_50_50"): physical state grind (category 3, 400), IsGrinding grindName
    bool air = false;            // airborne: physics state 200, no wheel contact
    float time_to_land = 0.f;    // seconds to the landing node while airborne (PhysOutAir +184)
    ai_tricks::Plant plant;      // ==== missions ==== a hand or foot plant, from the recorded line
    float on_board_in = -1.f;    // off the board: seconds until the recording is on it again (below 0: unknown), for a hippy jump
    bool falling = false;        // ... and whether it is past its top
};


// Scorable name (TU3 scorable table, e.g. "kickflip", "fs_popshuvit", "n_fspopshuvit") -> the Action-graph gesture name from the stock
// gesture table (animation/host/src/motion/gesture.cpp common keys), "" when the trick is not one of the 30 flip / shuvit / ollie gestures.
inline std::string gesture_for_scorable(std::string name) {
    static const char* const gestures[] = {"Ollie", "PopShuvit", "FSPopShuvit", "VarialKickflip", "VarialHeelflip", "Hardflip", "InwardHeelflip",
        "360PopShuvit", "FS360PopShuvit", "360Flip", "Laserflip", "360Hardflip", "360InwardHeelflip", "Kickflip", "Heelflip", "Nollie",
        "N_PopShuvit", "N_FSPopShuvit", "N_VarialKickflip", "N_VarialHeelflip", "N_Hardflip", "N_InwardHeelflip", "N_360PopShuvit", "N_FS360PopShuvit",
        "N_360Flip", "N_Laserflip", "N_360Hardflip", "N_360InwardHeelflip", "N_Kickflip", "N_Heelflip"};
    auto norm = [](std::string v) { std::string o; for (const char c : v) if (c != '_') o.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c)))); return o; };
    bool nollie = false;
    if (name.rfind("n_", 0) == 0 && name != "n_ollie") { nollie = true; name = name.substr(2); }
    if (name == "n_ollie") return "Nollie";
    const std::string want = (nollie ? "n" : "") + norm(name);
    for (const char* g : gestures) if (norm(g) == want) return g;
    return "";
}
// The anticipation intent PathController::CheckForImpendingTrick raises before the pop (Action-graph names): the shuvit family has its
// own, everything else uses the ollie one (the nollie variants add the N_ prefix / "Nollie").
inline std::string anticipation_for_gesture(const std::string& gesture) {
    const bool nollie = gesture.rfind("N_", 0) == 0 || gesture == "Nollie";
    const std::string g = gesture.rfind("N_", 0) == 0 ? gesture.substr(2) : gesture;
    if (g == "PopShuvit" || g == "FSPopShuvit" || g == "360PopShuvit" || g == "FS360PopShuvit") return std::string(nollie ? "N_" : "") + g + "Anticipation";
    return nollie ? "NollieAnticipation" : "OllieAnticipation";
}

// The flip / shuvit gestures (the stock gesture table without the plain ollie and nollie), regular or nollie: the pool an ambient
// skater's RandomSwap draws from (WeightGroup::GetRandomTrick 8245FE58).
inline const std::vector<std::string>& flip_gestures(bool nollie) {
    static const std::vector<std::string> regular{"PopShuvit", "FSPopShuvit", "VarialKickflip", "VarialHeelflip", "Hardflip", "InwardHeelflip", "360PopShuvit",
                                                  "FS360PopShuvit", "360Flip", "Laserflip", "360Hardflip", "360InwardHeelflip", "Kickflip", "Heelflip"};
    static const std::vector<std::string> nollies = [] { std::vector<std::string> v; for (const auto& g : regular) v.push_back("N_" + g); return v; }();
    return nollie ? nollies : regular;
}

// The stock inputs every graph-driven skater shares: db.big's collections, the Action / Motion graphs and the animation banks. Loaded
// once; each GraphDriver keeps its own SkaterAnimation (controllers, state, pose) on top of them (the living world runs one driver per
// AI skater, as every retail AI skater is an actor of its own on the shared graphs).
struct GraphAssets {
    std::optional<anim::StockCollections> collections;
    std::optional<anim::StockGraphs> graphs;
    std::shared_ptr<const anim::StockAnimation> source;
    std::filesystem::path asset_root;
    float push_slope_limit = 0.f;
    std::array<float, 3> handplant_thresholds{}; // anim_handplant / default: out, into, antic (as graph_skater.cpp)
    ai_tricks::Table tricks; // ==== missions ==== db.big scoring_trick: the intents the AI holds through each recorded trick
    bool hand_banks = false;
    // asset_root: the folder holding private/stock/data/{anim,state}; game_data: the folder holding big/db.big. nullptr + why on failure.
    static std::shared_ptr<const GraphAssets> load(const std::filesystem::path& asset_root, const std::filesystem::path& game_data, std::string& why) {
        try {
            auto a = std::make_shared<GraphAssets>();
            a->collections.emplace(anim::StockCollections::load(game_data / "big" / "db.big"));
            a->tricks = ai_tricks::Table::load(a->collections->database());
            a->handplant_thresholds = {a->collections->real("anim_handplant", "default", "Hash_B9012B86EB5258FE"), a->collections->real("anim_handplant", "default", "Hash_512342FB1D4A7D57"),
                                       a->collections->real("anim_handplant", "default", "Hash_673F3B1BD056C39E")};
            a->graphs.emplace(anim::StockGraphs::load(asset_root));
            // ==== performance ==== the player's banks when loaded (one set per process), every clip prepared on a worker
            a->source = anim::StockAnimation::shared(asset_root);
            a->source->start_warming();
            a->asset_root = asset_root;
            a->push_slope_limit = a->collections->real("anim_motion", "pushing", "disable_push_brake_at_slope");
            a->hand_banks = skate3::io::exists(asset_root / "private/stock/data/anim/SkaterLeftHand.abin") && skate3::io::exists(asset_root / "private/stock/data/anim/SkaterRightHand.abin");
            return a;
        } catch (const std::exception& e) {
            why = e.what();
            return nullptr;
        }
    }
};

class GraphDriver {
public:
    // asset_root: the folder holding private/stock/data/{anim,state}; game_data: the folder holding big/db.big. nullptr + why on failure.
    // regular: the skater's natural stance (retail GetCACSettings 82590B50: the character record's regular byte; Reda is regular, doc 22 sec. 9).
    // AnimationState is constructed GOOFY; set_natural_stance(0) also toggles the stance flag bits, so the initial mirrored state is read AFTER it.
    static std::unique_ptr<GraphDriver> load(const std::filesystem::path& asset_root, const std::filesystem::path& game_data, std::string& why, bool regular = true) {
        auto assets = GraphAssets::load(asset_root, game_data, why);
        return assets ? create(std::move(assets), why, regular) : nullptr;
    }
    // One skater on shared assets. `hands`: evaluate the finger poses too (the follow leader's model has finger joints; the ambient
    // skaters' models do not).
    static std::unique_ptr<GraphDriver> create(std::shared_ptr<const GraphAssets> assets, std::string& why, bool regular = true, bool hands = true) {
        try {
            auto d = std::unique_ptr<GraphDriver>(new GraphDriver);
            d->assets_ = std::move(assets);
            const auto& s = *d->assets_;
            d->skater_ = std::make_unique<anim::SkaterAnimation>(s.source, *s.graphs, *s.collections,
                                                                  anim::motion::load_motion_settings(*s.collections, s.source->metadata()), "",
                                                                  anim::KeySampling::VbrBlockBoundary, anim::graph::ControllerSemantics::Tu3Generated);
            // Retail hands (research/HAND_ANIMATION.md): the clip's LEFTHAND / RIGHTHAND blend-pose streams pick finger poses (62 registered POSES) every frame.
            if (hands && s.hand_banks)
                try { d->hands_.emplace(anim::HandAnimation::load(s.asset_root)); } catch (const std::exception&) { d->hands_.reset(); }
            d->skater_->set_natural_stance(regular ? 0u : 1u);
            d->initial_mirrored_ = d->skater_->state.mirrored();
            d->skater_->evaluate_initial_pose();
            return d;
        } catch (const std::exception& e) {
            why = e.what();
            return nullptr;
        }
    }

    // One simulation tick (dt seconds). Throws std::runtime_error with the graph diagnostics.
    void tick(float dt, const Signals& s) {
        auto& skater = *skater_;
        auto& m = skater.motion;
        intents_.clear();
        const bool grinding = !s.grind.empty();
        const bool off = s.offboard && !grinding && !s.air;
        // The stock graphs bail a rider whose air grab is still out when he is down (T_FSBSGrab.xml: WipeOut on "not in the air" with
        // HasTweak >= 0.4, and always out of the no-hands grabs), and a physical AI skater then falls. A recorded line rides on. HOST: for
        // the graphs he is down once the grab is let go (the recordings end 34 grabs within 2 frames of the landing).
        air_hold_ = s.air || off || grinding || s.plant.state ? 0.f : air_hold_ + dt;
        const auto axis = [&](const char* name) { return m.animation.filtered_intent(name).value_or(0.f); };
        const auto plays = [&](const char* tree) { return tree_name().find(tree) != std::string::npos; };
        const bool air = s.air || (was_air_ && !off && !grinding && !s.plant.state && air_hold_ < 0.5f
                                   && (plays("GR_DSMNT") || (std::hypot(axis("TweakX"), axis("TweakY")) >= 0.4f && (plays("TWEAK") || plays("GR_GRAB") || plays("GR_MUTEGRAB") || plays("GR_STALEGRAB")))));
        was_air_ = air;
        if (s.brake > 0.f) intents_.insert("Brake", s.brake);
        if (s.crouch) intents_.insert("Crouch", 1.f);
        if (s.new_push) intents_.insert("NewPush", 1.f);
        if (s.push) {
            // The push foot follows the stance (retail AI::GetPushDirection 82468FC0): the graph's normal (non-mongo) push is LeftPush for the
            // natural stance and RightPush while riding switch (the line's flag 0x01); alternating feet would play the mongo clips (front-foot push).
            const bool right = s.push_right; // chosen by the caller (the line's switch flag, flipped once if the graph answers with a mongo push)
            intents_.insert(right ? "RightPush" : "LeftPush", 1.f);
            intents_.insert("Pushing", 1.f);
        }
        if (!s.anticipation.empty()) intents_.insert(s.anticipation, 1.f);
        if (s.trick_start && !s.trick.empty()) {
            intents_.insert("Trick", 1.f);
            intents_.insert(s.trick, 1.f);
            intents_.insert("GestureSpeed", 1.f);          // retail trick intent set (doc 25 sec. 1): GestureSpeed = TrickHeight = 1.0
            intents_.insert("TrickHeight", s.trick_height);
            if (s.dont_mirror) intents_.insert("DontMirrorTrick", 1.f);       // the recorded trick is performed as recorded in any stance (ActionGraph T_Trick Regular / Switch)
        }
        if (s.antic_mag > 0.f) { intents_.insert("AnticMag", s.antic_mag); intents_.insert("AnticAngle", s.antic_angle); }
        if (s.hold_pattern) intents_.insert("HoldPattern", 1.f);
        for (const auto& [name, value] : s.held) intents_.insert(name, value);
        for (const auto& [name, value] : s.pulses) intents_.insert(name, value);
        if (s.turn != 0.f) {
            intents_.insert("Turn", s.turn);
            intents_.insert("KickTurn", s.turn);
            intents_.insert("BodySpin", s.turn);
        }
        // The producers animation_phase.rs publishes every tick, reset-valued (as the smoke test does).
        m.score_packet = {};
        m.manual_exit = false;
        m.deck_yaw_pitch = std::array<float, 2>{};
        // Biped locomotion (OffBoard84): Stand 0 / Walk 1 / Run 2 / Sprint 3 from the ground speed (PROVISIONAL thresholds); the gait phase advances with the speed.
        cadence_phase_ = off ? std::fmod(cadence_phase_ + dt * s.speed * 0.25f, 1.f) : 0.f;
        m.offboard_cadence_phase = cadence_phase_;
        m.offboard_locomotion_state = !off || s.speed < 0.3f ? 0u : s.speed < 2.5f ? 1u : s.speed < 5.5f ? 2u : 3u;
        if (off) {
            const float mag = s.speed < 0.3f ? 0.f : std::min(1.f, s.speed / 5.5f);
            // Retail AI writes only OB_Mag / OB_MagHeld / OB_Steer (+ OB_Sprint): OffBoardMotion::GenerateMoveIntents / GenerateTurnIntents (doc 25);
            // the action graph copies OB_Mag to the motion intent OB_SteerMagnitude itself (offboard.xml:10), so nothing else is written.
            intents_.insert("OB_Mag", mag);
            intents_.insert("OB_MagHeld", mag);
            intents_.insert("OB_Steer", s.turn);
            if (s.speed > 5.5f) intents_.insert("OB_Sprint", 1.f);
        }
        m.ground_slope_type = 0u;
        m.biped_ground_thin = false;
        skater.action.dropping_in = false;
        m.toggle_board_physical.emplace();
        m.runout_physical.emplace();
        m.wipeout_physical.emplace();
        m.landing_physical.emplace();
        m.prelanding_physical.emplace();
        m.air_leg_physical.emplace();
        skater.action.physical_conditions.emplace();
        const std::uint32_t phys_state = off ? 501u : s.plant.state ? s.plant.state : grinding ? 400u : air ? 200u : 100u; // PhysicsGrind / PhysicsAir / PhysicsGround
        skater.action.physical_conditions->state = phys_state;
        m.gameplay_conditions.emplace();
        m.gameplay_conditions->state = phys_state;
        m.gameplay_conditions->wheel_contact = !air && !grinding && !s.plant.state;
        if (s.plant.state == 600) {
            m.gameplay_conditions->handplant_flags = 0x80000000u | (s.plant.frontside ? 0x20000000u : 0u);
            m.gameplay_conditions->handplant_time = s.plant.phase;
        }
        m.gameplay_conditions->handplant_thresholds = assets_->handplant_thresholds;
        m.gameplay_conditions->footplant_active = s.plant.state == 601;
        m.gameplay_conditions->footplant_duration = s.plant.duration;
        m.gameplay_conditions->footplant_contact_time = s.plant.contact;
        m.gameplay_conditions->grind_contact = grinding;
        m.gameplay_conditions->offboard_committed_to_motion = off && s.speed > 0.3f;
        const bool hop = off && s.on_board_in >= 0.f && plays("HIPPYJUMP"); // T_HippyJump.xml LandingOnBoard
        m.gameplay_conditions->can_land_on_board = hop;
        m.gameplay_conditions->reached_apex = hop && s.falling;
        m.gameplay_conditions->offboard_time_to_land = hop ? s.on_board_in : 0.f;
        m.gameplay_conditions->time_to_land = s.time_to_land;
        m.gameplay_conditions->time_to_land_valid = air;
        m.gameplay_conditions->time_to_skitch = 1000.f; // no car nearby
        skater.action.gameplay_conditions = m.gameplay_conditions;
        m.native_physical.emplace();
        m.bump_acceleration = std::array<float, 4>{};
        m.gesture_physical.emplace();
        m.shove_physical.emplace();
        m.grind_physical.emplace();
        m.grind_conditions.emplace();
        if (grinding) {
            // Filtered grind block (graph_skater.cpp publication): grinding, the name, the deck axis; family / approach / trick-out stay reset.
            anim::motion::grind::Physical gp{};
            gp.grinding = true;
            gp.grind_name = anim::encode_name(s.grind);
            gp.ground_axis = {0.f, 0.f, s.fakie ? -s.speed : s.speed};
            gp.board_axis = {0.f, 0.f, 1.f};
            gp.animation_mirrored = skater.state.mirrored();
            gp.height = 1.f;
            m.grind_physical = gp;
            anim::motion::grind::conditions::Physical gc{};
            gc.filtered_grinding_80 = true;
            gc.blunting_136 = 0xFFFFFFFFu;
            m.grind_conditions = gc;
        }
        // Flat ground, moving along the root's +Z (the graphs' slope and centre-of-mass-velocity conditions).
        // Travel along the EFFECTIVE deck Z (GetEffectiveTransform 82C01BF8: deck X / Z negated while board_flipped = bit31 != mirrored; forward_speed =
        // dot(deck velocity, effective Z), graph_skater.cpp): the recorded deck's sign against the velocity, corrected by the actor's own flipped state.
        const bool flipped = board_flipped();
        const float travel = (s.fakie ? -s.speed : s.speed) * (flipped ? -1.f : 1.f);
        m.riding_conditions = anim::motion::riding::RidingConditionInputs{{0.f, 0.f, travel, 0.f}, {1.f, 0.f, 0.f, 0.f}, {0.f, 0.f, 1.f, 0.f}, 1.f, 1.f};

        anim::AnimationPhysical physical{};
        physical.conditions.speeds.emplace();
        physical.conditions.speeds->speed = s.speed;
        physical.conditions.speeds->forward_speed = travel;
        physical.conditions.speeds->speed_and_slope = s.speed;
        physical.conditions.physical_state.emplace();
        const std::uint32_t category = off ? 6u : grinding ? 3u : air || s.plant.state ? 2u : 1u; // filtered category: Ground 1 / Air 2 / Grind 3
        physical.conditions.physical_state->category = category;
        physical.conditions.physical_state->grinding = grinding;
        physical.conditions.physical_state->grind_name = s.grind;
        physical.body_tilt.filtered_category = category;
        physical.fakie.category = category;
        physical.fakie.grind_state = phys_state;
        physical.fakie.doing_trick = m.flags.doing_trick; // the graph's own flag, as graph_skater.cpp
        // The fakie tracker (core/riding_fakie.hpp, UpdateRidingFakie) reads the signed travel along the board axis.
        physical.fakie.board_axis = {0.f, 0.f, 1.f, 0.f};
        physical.fakie.deck_velocity = {0.f, 0.f, travel, 0.f};
        physical.fakie.external_velocity = {0.f, 0.f, travel, 0.f};
        physical.fakie.ground_projected_speed = s.speed; // UpdateRidingFakie 82BB2330 compares this MAGNITUDE with high_speed / low_speed
        physical.time_since_teleport = 10.f; // past the after-teleport window
        physical.conditions.time_since_last_input = s.push || s.brake || s.turn != 0.f ? 0.f : 1.f;
        physical.conditions.mirrored = skater.state.mirrored();
        // The actor's fakie flag is owned by the graph's UpdateRidingFakie from the signed velocities above (as in the repo's smoke test).
        physical.conditions.riding_fakie = skater.state.fakie();
        // DisablePushBrake 82BA5150: ground normal Y (flat = 1), skeleton support (no failure), db.big anim_motion/pushing slope limit.
        physical.conditions.push_brake = anim::motion::PushBrakeInputs{1.f, false, assets_->push_slope_limit};
        physical.board_present = !off;
        anim::AdditionalResetFields reset{};
        skater.advance(*assets_->graphs, dt, intents_, physical, reset);
        if (hands_) try { hands_->dispatch(skater.motion.animation, *assets_->source); } catch (const std::exception&) { hands_.reset(); }
        ++ticks_;
    }

    // The graph's stance toggle (B_SWITCH flips the actor's mirrored state): the effective root (GetEffectiveRoot 82BE3650) is the board frame
    // rotated 180 degrees about Y exactly while the actor is mirrored, so the world orientation follows THIS, not the line's flag.
    bool stance_toggled() const { return skater_->state.mirrored() != initial_mirrored_; }
    // The stance toggle B_SWITCH applies (the 'mirrored' and 'switch' animation attributes, AnimationState::apply_stance_events 82B98980).
    void toggle_stance() {
        anim::AnimationAttribute mirrored, sw;
        mirrored.name = anim::encode_name("mirrored");
        sw.name = anim::encode_name("switch");
        const anim::AnimationAttribute both[] = {mirrored, sw};
        skater_->state.apply_stance_events(both);
    }
    bool mirrored() const { return skater_->state.mirrored(); } // absolute: a REGULAR rider is mirrored in its base state (set_natural_stance(0) toggles it)
    // bit 31 != mirrored: the skateboard is flipped relative to the skater (packet.board_flipped).
    bool board_flipped() const { return board_backward() != skater_->state.mirrored(); }
    bool riding_fakie() const { return skater_->state.fakie(); }
    bool relative_switch() const { return skater_->state.switch_stance(); }
    bool board_backward() const { return (skater_->state.flags & 0x8000'0000u) != 0; }
    bool fakie_state() const { return skater_->state.fakie(); }
    // Finger poses (SQTtoLocal of each hand bank bone, composed under the body's hand bone by the caller); empty before the first tick / without the hand banks.
    bool has_hands() const { return hands_.has_value(); }
    const anim::HandAnimation::Hand& hand(int side) const { return side == 0 ? hands_->left() : hands_->right(); }
    const std::vector<anim::Sqt>& locals() const { return skater_->pose; }
    std::string state_name() const {
        const auto& frame = skater_->motion_controller.frame;
        return frame.current ? assets_->graphs->motion.binding.states[*frame.current].name : "(none)";
    }
    bool fell() const { return tree_name().find("WIPEOUT") != std::string::npos; }
    std::string tree_name() const { return skater_->motion.animation.current_name().value_or("(none)"); }
    std::uint64_t ticks() const { return ticks_; }
    const ai_tricks::Table& tricks() const { return assets_->tricks; }

private:
    GraphDriver() = default;
    std::shared_ptr<const GraphAssets> assets_;
    std::optional<anim::HandAnimation> hands_;
    std::unique_ptr<anim::SkaterAnimation> skater_;
    anim::input::IntentMap intents_;
    bool initial_mirrored_ = false;
    bool was_air_ = false;
    float air_hold_ = 0.f; // seconds the recording has been down
    std::uint64_t ticks_ = 0;
    float cadence_phase_ = 0.f;
};

} // namespace skate3::viewer::npc_graph
