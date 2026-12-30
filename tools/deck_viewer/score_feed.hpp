// SPDX-License-Identifier: GPL-3.0-only
// Retail scoring for the deck viewer: the physical state, the graph skater's published scoring packet and this tick's
// physics -> skate3::scoring::ScoreModule (the TU3 ScoreModule port, tuned from the owned db.big vault and the
// user's TU3 image) -> the original trickdisplay2 HUD. Evidence: research/SCORING_1TO1.md (per-input labels),
// research/TRICKDISPLAY2_HUD.md.
// Points are only ever decided by ScoreModule; this file is the PhysOut -> scoring adapter plus the HUD glue. Each input
// says where TU3 reads it and whether the viewer supplies the same value (REF), an approximation (HOST) or nothing.
#pragma once
#include "graph_skater.hpp"
#include "skate3/io/long_path.hpp"
#include "scoring_retail.hpp"
#include "state_selector.hpp"
#include "trick_display_manager.hpp"
#include "trick_feed.hpp"
#include "skate3/assets/trick_display.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace skate3::viewer::graph_skater {

// Host-side facts of one 60 Hz game tick that TickOutput does not carry.
struct ScoreFrame {
    std::uint32_t physical_state = 100;           // PhysicalStateId value (PhysOut_State +0x10)
    std::array<float, 3> deck_position{}, deck_velocity{};
    std::array<float, 3> deck_right{1.f, 0.f, 0.f}, deck_up{0.f, 1.f, 0.f}, deck_forward{0.f, 0.f, 1.f}; // deck body rows
    float deck_yaw_radians = 0.f;
    bool reset = false;                            // respawn / session reset
    int wheels_in_contact = 4;                     // physics wheel contacts (Collision +0)
    std::int32_t grind_scorable = -1;              // Grinds 152 (the filtered grind's scorable id)
    bool requests_runout = false;                  // State 78 (IsRunout 82DB9188)
    bool revert_exited_normally = false;           // State 70 (StateSelector +56): a revert ended by itself this tick
    bool retrieving_board = false;                 // OffBoard 323
    // Ground line tests (PhysOut_Ground below-hips +0xC0/+0xD0/+0x104/+0x140, below-deck +0x90/+0xA0/+0x13F). HOST:
    // the viewer's collision ray straight down from the hips / the deck; surface = the triangle's raw surface word.
    bool hips_valid = false, deck_valid = false;
    std::array<float, 3> hips_start{}, hips_hit{}, deck_start{}, deck_hit{};
    std::uint32_t hips_surface = 0;
    std::uint8_t entities_under = 0;               // living world: bit 0 pedestrians, 1 vehicles, 2 AI skaters
};

// ==== vari fix ==== The animation side of the scorer's input: the trick data and stance bytes of one AnimOut packet.
// TU3's ScoreModule runs inside the physics tick (PhysicalPlayerHiLOD::Update5_ProcessOutput 82DB6EC0), which copies them from
// the AnimOut packet the PREVIOUS animation update published (RECOVERED): the trick data at 82DB7974..7980 (AnimOutPhysIn +0x2898
// -> PhysOut_Trick mCurrentAnimData, read by ProcessAnimData 82DAC498) and the stance bytes at 82DB7A64..7AA4 (+0x2883 ->
// PhysOut_Animation +0x9D switch, +0x2884 -> +0x9B fakie, +0x2886 -> +0x9E regular; read by AirCollector::Enter 82DA8078,
// RewardAirSequence 82DA31F8 and the HUD's TricksBackEnd). A physics tick reads the packet of the animation tick before it
// (graph_skater.cpp: "AnimOut stance byte of this tick (Processed2468 bit20 next tick)"). The viewer's TickOutput carries THIS
// tick's packet, so the feed keeps it one tick and scores with the previous one. Without the delay a flip whose dark catch
// starts on the first air tick (B held through the pop) was never seen in the air and only the catch scored.
struct AnimOutScoring {
    std::optional<anim::AttributeName> trick, grab, handplant;
    std::string trick_name, grab_name, handplant_name;
    std::uint32_t flags = 0;
    bool riding_switch = false, riding_fakie = false, regular_stance = false;
    static AnimOutScoring of(const TickOutput& out) {
        return {out.score_trick, out.score_grab, out.score_handplant, out.score_trick_name, out.score_grab_name,
                out.score_handplant_name, out.score_flags, out.riding_switch, out.riding_fakie, out.regular_stance};
    }
};

// Per-tick facts the mission objectives read (ObjectiveLocomotion / Wipeout / Tricks natives; S2 objective_natives.rs
// semantics, INFERRED for Skate 3). Produced from the scoring module, never from controller input.
struct MissionTelemetry {
    bool in_sequence = false, sequence_completed = false, wiping_out = false, went_off_board = false;
    int points_awarded = 0;                                // how much the score grew this tick
    std::vector<std::string> tricks_begun;
    std::vector<std::string> tricks_completed; // scoring_trick collections of this tick's valid, non-tap ended tricks
    bool off_board = false, on_ground = false, in_air = false, grinding = false, manualing = false, nose_manual = false;
    bool riding_fakie = false, riding_switch = false, regular_stance = false, last_pump_by_player = false;
    std::optional<float> pump;                             // a pump by the player began (its acceleration) or ended (0) this tick
    float manual_length = 0, manual_time = 0, current_spin_degrees = 0;
    std::optional<float> grind_finished_length;           // a grind ended this tick (PhysOut mFinishedGrindLength)
    bool air_finished = false;                             // air reward banked this tick (mAirFinished)
    float air_spin_degrees = 0, air_height = 0; int air_body_flips = 0; // AirPeriodData of the finished air
    float air_distance = 0; bool air_wiped = false;        // ==== contests ==== the same air: horizontal metres (+9804), cMsgAirCompleted.Wipedout (+9862 == 0)
    std::optional<float> sequence_points;                  // banked points of a sequence that finished this tick
    // The sequence that ended this tick as the challenge scripts read it (cMsgSequenceComplete 82DF0F7C, Trick.GetNumTrickType,
    // Trick.GetCompletedSequenceGrindDistance), also when a bail / runout ended it (`sequence_wiped`); `sequence_completed` is only a
    // landed one. shortcut: `sequence_marker` (TU3: collector state 5) stays false while the teleport resets scoring before the
    // sequence ends (INFERRED, see input()); it needs the setter of TU3's reset bit (input +2788, 0x02000000).
    bool sequence_ended = false, sequence_wiped = false, sequence_marker = false;
    int sequence_tricks = 0;
    std::array<std::int8_t, scoring::kTrickTypeCount> sequence_types{};
    float sequence_grind = 0;
};

class ScoreFeed {
public:
    // ==== score parity ==== config.ini score_multiplier = off: Physics::IsScoringMultiplierActive false everywhere (no
    // multiplier, no line; every sequence banks its own points). The display then shows x1.
    bool multiplier_active = true;
    int reward_delay_extra = 0; // ==== score parity ==== extra air-reward ticks (0: TU3's two; the grade window fits inside it)
    float shown_multiplier(float tier) const { return multiplier_active ? tier : 1.f; }
    using Localize = std::function<std::string(std::string_view)>;
    ScoreFeed() = default;
    ScoreFeed(const ScoreFeed&) = delete; // display_'s lookups capture `this`
    ScoreFeed& operator=(const ScoreFeed&) = delete;
    // Loads tuning and tricks from db.big and the scorable table from the user's TU3 image. `names` supplies the
    // localized trick names (tricks.csv). Returns false (scoring off) when either source is missing.
    bool load(const std::filesystem::path& db_big, const std::filesystem::path& tu3_image, const TrickFeed* names, std::span<const std::uint8_t> image = {}) {
        names_ = names;
        retail_ = std::make_unique<viewer::RetailScoring>();
        viewer::load_retail_scoring(db_big, tu3_image, *retail_, image);
        if (!retail_->ready()) { why_ = !retail_->catalog.loaded() ? (tu3_image.empty() && image.empty() ? std::string("no TU3 image (your default.xex + TU3)") : "TU3 scorable table not found in " + (image.empty() ? tu3_image.string() : std::string("the TU3 image")))
                                                                     : "scoring vault incomplete in " + db_big.string();
                                 module_.reset(); return false; }
        module_ = std::make_unique<scoring::ScoreModule>(retail_->catalog, retail_->tricks, retail_->tuning);
        display_ = std::make_unique<TrickNameDisplay>(TrickNameLookup{
            [this](std::string_view c) { return retail_->tricks.find(c); },
            [this](int id) { return retail_->catalog.info(id); },
            [this](std::string_view c) { return trick_label(c); },
            [this](std::string_view key) { return text(key); }});
        return true;
    }
    const std::string& why() const { return why_; }
    void set_localize(Localize l) { localize_ = std::move(l); }
    // Profile units (ProfileBackEnd +0xA8, GameSettings::units): 0 metric, otherwise imperial. FEBackEnd::ProcessDistance
    // 824FE848 reads it every time a "{0:distance.N}" string is formatted.
    void set_units(int units) { units_ = units; }
    // --score-trace: one TSV row per scoring tick (diagnostics).
    void set_trace(const std::filesystem::path& p) {
        trace_ = std::make_unique<skate3::io::ofstream>(p);
        *trace_ << "tick\tphys\tfiltered\tcollector\tanim\tbits\tgrind\tseq\ttrick\thud\tmult\tline\tline_pts\tmomentum\tsession\tlanding\tland_side\tland_spin\thud_land\tevents\tanim_state"
                   "\tspin_deg\tspin180\tflips\tflipping\tname\n";
    }
    bool loaded() const { return module_ != nullptr; }
    const scoring::ScoreModule& module() const { return *module_; }
    // ==== manuals connect ==== ChallengeManager.SetManualsAreConnectors / the running challenge's rule (TU3 8256C840): whether a
    // manual links two tricks into one line. True outside a challenge.
    bool manuals_are_connectors = true;
    bool show_grind_length = false; // a challenge's ForceGrindLengthDisplay (TricksBackEnd +541)
    bool trick_context = true; // the "trickdisplay" HUD instance's +140 byte (HUD2.ShowTrickDisplayContext): the big and the context tricks' lines
    std::array<bool, scoring::kTrickTypeCount> trick_types = scoring::FrameInput{}.trick_type_enabled; // ==== contests ==== the types that score (all outside a challenge)
    const scoring::ScorableCatalog& catalog() const { return retail_->catalog; }
    const viewer::RetailScoring& retail() const { return *retail_; } // (loaded() only)
    // ==== Party Play ==== a scorable's scoring_trick HAL name (TrickName_HAL, ABDHUDData's trick name: the movie localizes it), else
    // "##" + its localized label (a literal for the FE localizer); "" for an unknown id.
    std::string trick_hal(int scorable) const {
        const auto* info = retail_ ? retail_->catalog.info(scorable) : nullptr;
        return info ? trick_hal(info->name) : std::string();
    }
    std::string trick_hal(const std::string& collection) const {
        const auto* t = retail_ ? retail_->tricks.find(collection) : nullptr;
        return t && !t->label.empty() ? t->label : "##" + trick_label(collection);
    }
    std::string trick_collection(int scorable) const { const auto* info = retail_ ? retail_->catalog.info(scorable) : nullptr; return info ? info->name : std::string(); }
    const std::string& last_log() const { return log_; }
    const std::string& current_identifier() const { return current_identifier_; }
    const MissionTelemetry& telemetry() const { return telemetry_; }
    const scoring::FrameInput& last_input() const { return last_input_; } // the latest tick's ScoreModule input
    const viewer::TrickGroups& trick_groups() const { return retail_->trick_groups; }

    // The scoring module input of one tick (public for tests and the replay tools).
    scoring::FrameInput input(const TickOutput& out, const ScoreFrame& f) {
        scoring::FrameInput in;
        in.trick_type_enabled = trick_types;
        in.manuals_are_connectors = manuals_are_connectors; // ==== manuals connect ==== the running challenge's rule
        in.reward_delay_extra = reward_delay_extra; // ==== score parity ==== the viewer's later landing grade
        in.multiplier_active = multiplier_active;   // ==== score parity ==== score_multiplier = off
        // Respawn / marker teleport: entering Teleporting 702 resets scoring like the S2 PhysOut reset
        // (Scoring2.SetResetValues -> ScoreModule::Reset; INFERRED for Skate 3: the external reset bit 0x2000000).
        const bool teleport = f.physical_state == 702u;
        in.reset = f.reset || (teleport && !was_teleporting_);
        was_teleporting_ = teleport;
        // FilteredState 82DE5BA0 (REF, graph_skater FilteredState: 1 ground .. 7 offboard air).
        using FS = scoring::FilteredState;
        switch (out.filtered_category) {
        case 1: in.filtered = FS::ground; break;
        case 2: in.filtered = FS::air; break;
        case 3: in.filtered = FS::grind; break;
        case 4: in.filtered = FS::wipeout; break;
        case 5: in.filtered = FS::teleport; break;
        case 6: in.filtered = FS::offboard; break;
        case 7: in.filtered = FS::offboard_air; break;
        default: in.filtered = FS::other; break;
        }
        in.physical_state = f.physical_state;
        const std::uint32_t category = f.physical_state / 100u * 100u;
        in.on_ground_category = category == 100u;
        in.on_grind_category = category == 400u;
        in.requested_runout = f.requests_runout;   // REF State 78
        in.retrieving_board = f.retrieving_board;  // REF OffBoard 323
        in.wheels_in_contact = f.wheels_in_contact;
        // PhysOut_Trick current animation (AnimOutTrickData): the ScoringTrick name and the Score bits (REF motion.score_packet);
        // a ScoringGrabs descriptor enters through bit 25 (Skate 2 port's adapter, INFERRED); a ScoringHandplant name
        // through bit 24 (HOST). ==== vari fix ==== the previous animation tick's packet, as TU3's physics tick copies it
        // (AnimOutScoring above); this tick's goes to the next tick.
        const AnimOutScoring& a = anim_out_;
        in.anim_bits = a.flags;
        if (a.trick) in.anim_name = a.trick_name;
        else if (a.grab) { in.anim_name = a.grab_name; in.anim_bits |= 0x02000000u; }
        else if (a.handplant) { in.anim_name = a.handplant_name; in.anim_bits |= 0x01000000u; }
        in.switched = a.riding_switch; // animation +0x9D <- AnimOut +0x2883 (REF packet riding_switch)
        in.fakie = a.riding_fakie;     // animation +0x9B <- AnimOut +0x2884 (REF packet byte 10372)
        in.grind_id = static_cast<scoring::ScorableId>(f.grind_scorable);
        // ==== revert in a manual ==== (user, 2026-12-30: "reverting drops your points if your in a manual it should not do that") State
        // +0x46 is the state changer's byte 56 (ProcessOutput 82DB7110..7114, set at 82D8B19C): on for the first tick after a revert, not
        // while one goes on. Fed on every tick of 102 it used up UpdateManual's 6 reverts a combo in a tenth of a second.
        in.reverting = f.revert_exited_normally;
        const auto v3 = [](const std::array<float, 3>& a) { return scoring::Vec3{a[0], a[1], a[2]}; };
        in.deck_position = v3(f.deck_position);
        const float speed = std::sqrt(f.deck_velocity[0] * f.deck_velocity[0] + f.deck_velocity[1] * f.deck_velocity[1] +
                                      f.deck_velocity[2] * f.deck_velocity[2]);
        if (speed > 0.f) in.board_velocity_direction = {f.deck_velocity[0] / speed, f.deck_velocity[1] / speed, f.deck_velocity[2] / speed};
        // ==== stationary take-off ==== (user, 2026-12-10, on the Community Edition: "theres a bug with points calculations ... the
        // issue is with low speed where normally a person would get full points, however in ours there not"; "Yes fix in cpp too")
        // SystemReckoning's damped COM velocity (the port's CentreOfMassFilter 82DE56B0, graph_skater out.damped_com_velocity), as
        // TU3 reads it: AirCollector::Enter 82DA8078 and the hippy-jump scalar 82DABE98 cut the points to a fifth below 4 m/s across
        // the up vector. The raw skeleton COM velocity fed here before is ~0.5 m/s lower than the damped one at the pop (measured in
        // both games), so take-offs at about 4-4.5 m/s scored a fifth where the real game gives full points (trace-mod check: TU3
        // stored "not stationary" at a raw 3.64-3.74 m/s; research/SCORING_1TO1.md "Stationary take-off").
        // SKATE3_SCORE_RAW_COM=1: the raw one, as before (A/B).
        static const bool raw_com = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_SCORE_RAW_COM") == 0 && v && *v == '1'; std::free(v); return on; }();
        in.damped_com_velocity = v3(raw_com ? out.com_velocity : out.damped_com_velocity);
        in.system_up = v3(out.reckoning_up);           // REF Reckoning96
        const auto& rs = out.reckoning_system;         // HOST: the system reckoning frame for the skeleton root matrix
        in.player = {{rs[0][0], rs[0][1], rs[0][2]}, {rs[1][0], rs[1][1], rs[1][2]}, {rs[2][0], rs[2][1], rs[2][2]}};
        in.board = {v3(f.deck_right), v3(f.deck_up), v3(f.deck_forward)};
        in.ground_normal = {out.wheel_normal[0], out.wheel_normal[1], out.wheel_normal[2]}; // HOST: wheel normal for Ground+0x50
        in.grind_normal = in.system_up;                                                    // HOST
        in.pumping_acceleration = out.ground.pump_acceleration; // Pumping (Ground +0x10C)
        in.deck_up_y = f.deck_up[1];
        in.air_locked = false; // REF: Air 452 is never set while riding in the viewer (README "Air 452")
        in.flipping = out.body_flipping;    // Air 441
        // Air 445 (UpdateFlipMetric 82DA8ECC reads +0x1BD every flipping tick): the side BeginBodyFlip latched at the
        // flip start (82DB70CC copies reckoning +0x63D), not this tick's FrontFlip attribute, which is gone by the time
        // the grab is announced (a front flip used to count as a back flip).
        in.front_flipping = out.body_flip_side;
        in.below_hips = {f.hips_valid, v3(f.hips_start), v3(f.hips_hit), f.hips_surface};
        in.below_deck = {f.deck_valid, v3(f.deck_start), v3(f.deck_hit), 0u};
        in.landing_half_turns = 0; // MISSING: PhysOut_Ground +0x138 is not published (hippy-jump spin points stay 0)
        in.landing_analyzed = out.landing_analyzed; in.landing_result = out.landing_type;   // REF CalcLandingQuality
        in.landing_side_speed = out.landing_side_speed; in.landing_anim_scalar = out.landing_spin;
        in.entities_under = f.entities_under; // HOST living-world group bits
        return in;
    }

    // One fixed 60 Hz tick. Returns true when the display input changed.
    bool tick(const TickOutput& out, const ScoreFrame& f, assets::TrickDisplayInput& input, assets::TrickDisplayEvents& events) {
        events = {};
        log_.clear();
        const auto in = this->input(out, f);
        last_input_ = in; // ==== Party Play ==== the Hall of Meat bail bonus reads the same tick's filtered state / centre of mass
        const bool teleport = f.physical_state == 702u;
        module_->step(in);
        const auto& s = module_->state();
        using namespace skate3::viewer::reference;
        using PS = PhysicalStateId;
        const auto ps = physical_state(f.physical_state);
        telemetry_ = {};
        telemetry_.in_sequence = s.in_sequence;
        telemetry_.wiping_out = s.collector == scoring::CollectorState::wipeout;
        const bool off_board = ps == PS::BipedGround || ps == PS::OffBoardPushing;
        telemetry_.went_off_board = off_board && !was_off_board_; // WentOffBoard: on board / hippy jumping -> off board
        telemetry_.off_board = off_board;
        telemetry_.on_ground = s.collector == scoring::CollectorState::ground;
        telemetry_.in_air = s.collector == scoring::CollectorState::air;
        telemetry_.grinding = s.grinding; telemetry_.manualing = s.manualing; telemetry_.nose_manual = s.nose_manual;
        telemetry_.manual_length = s.manual_length; telemetry_.manual_time = s.manual_time;
        telemetry_.current_spin_degrees = s.air_spin_degrees;
        telemetry_.points_awarded = s.points_awarded;
        telemetry_.riding_fakie = anim_out_.riding_fakie; telemetry_.riding_switch = anim_out_.riding_switch; telemetry_.regular_stance = anim_out_.regular_stance;
        telemetry_.last_pump_by_player = out.ground.intentional_pumping;
        // cMsgSkaterManualPumped / cMsgSkaterManualPumpEnded (82DF18B0): the edges of a pump over 0.05 the player makes
        if (const bool pumping = out.ground.pump_acceleration > 0.05f && (out.ground.flags_2476 & 2u); pumping != std::exchange(was_pumping_, pumping))
            telemetry_.pump = pumping ? out.ground.pump_acceleration : 0.f;
        was_off_board_ = off_board;
        { // ==== stationary take-off ==== each take-off's speed across the up vector (AirCollector::Enter: below 4 m/s the air scores x0.2),
          // damped (what scoring reads) and raw (what it read before 2026-12-10)
            const bool in_air = s.collector == scoring::CollectorState::air;
            if (in_air && !was_in_air_) {
                const auto across = [&](const std::array<float, 3>& v) {
                    const auto& u = in.system_up;
                    const float uu = u.x * u.x + u.y * u.y + u.z * u.z, along = uu > 0.f ? (v[0] * u.x + v[1] * u.y + v[2] * u.z) / uu : 0.f;
                    const float x = v[0] - u.x * along, y = v[1] - u.y * along, z = v[2] - u.z * along;
                    return std::sqrt(x * x + y * y + z * z);
                };
                char text[128];
                std::snprintf(text, sizeof text, "SCORE takeoff @tick %d: across-up speed damped %.2f raw %.2f m/s%s", static_cast<int>(module_->tick()),
                              across(out.damped_com_velocity), across(out.com_velocity), across(out.damped_com_velocity) < 4.f ? " (stationary: x0.2)" : "");
                append_log(text);
            }
            was_in_air_ = in_air;
        }
        for (const auto& e : module_->events()) {
            if (e.type == scoring::EventType::sequence_finished) {
                telemetry_.sequence_ended = true;
                telemetry_.sequence_wiped = e.tap;
                telemetry_.sequence_marker = teleport;
                telemetry_.sequence_completed = !e.tap && !teleport;
                if (telemetry_.sequence_completed) telemetry_.sequence_points = static_cast<float>(s.finished_sequence_points); // the whole number EndSequence stored (82DA6538: fctidz, ScoringOut +108)
                telemetry_.sequence_tricks = s.finished.sequence_total;
                telemetry_.sequence_types = s.finished.sequence_types;
                telemetry_.sequence_grind = s.finished.sequence_grind;
            }
            if (e.type == scoring::EventType::air_rewarded) {
                telemetry_.air_finished = true;
                telemetry_.air_spin_degrees = std::fabs(180.f * static_cast<float>(s.finished.air_spin_180));
                telemetry_.air_height = s.finished.air_height; telemetry_.air_body_flips = s.finished.air_body_flips;
                telemetry_.air_distance = s.finished.air_horizontal; telemetry_.air_wiped = !e.landed_ok;
            }
            if (e.type == scoring::EventType::metrics_finished && static_cast<scoring::MetricKind>(static_cast<int>(e.value)) == scoring::MetricKind::grind)
                telemetry_.grind_finished_length = s.finished.grind_length;
            if (e.type == scoring::EventType::trick_begun && !e.name.empty()) telemetry_.tricks_begun.push_back(e.name);
            if (e.type == scoring::EventType::trick_ended && !e.tap && !e.name.empty()) telemetry_.tricks_completed.push_back(e.name);
        }
        bool bailed = false;
        for (const auto& e : module_->events()) if (e.type == scoring::EventType::bailed) bailed = true;
        // Scoring2 score thresholds (PhysOut +0x3808: 15 x {f32 value, u8 big, u8 huge}). sub_82DE53F0, called every tick
        // from PhysicalPlayerHiLOD::Update5_ProcessOutput, copies the default PhysOut over the live one (Scoring2 is 0x3950
        // bytes), so every tick starts with all 15 at zero (RECOVERED).
        thresholds_ = {};
        float finished_manual = 0.f, finished_powerslide = 0.f;
        for (const auto& e : module_->events())
            if (e.type == scoring::EventType::metrics_finished) {
                const auto kind = static_cast<scoring::MetricKind>(static_cast<int>(e.value));
                if (kind == scoring::MetricKind::manual) finished_manual = s.finished.manual_length;       // EndCurrentManual +0x4C
                if (kind == scoring::MetricKind::powerslide) finished_powerslide = s.finished.powerslide_length; // +0x50
            }
        // GroundCollector::UpdateScoreThresholds 82DAB588, from GroundCollector::FillPhysOut 82DAB5E8 (every tick the ground
        // collector is current) and GroundCollector::Exit 82DAA434: manual = fsel(+0x3C - +0x4C) (the live manual distance,
        // or the finished one on the tick it ends), powerslide likewise from +0x44 / +0x50. So the manual's value climbs every
        // tick while it is held (RECOVERED).
        if (s.collector == scoring::CollectorState::ground || finished_manual > 0.f || finished_powerslide > 0.f) {
            update_threshold(0, fsel(s.ground_manual_distance - finished_manual, s.ground_manual_distance, finished_manual));
            update_threshold(2, fsel(s.ground_powerslide_distance - finished_powerslide, s.ground_powerslide_distance, finished_powerslide));
        }
        if (!bailed)
            for (const auto& e : module_->events())
                if (e.type == scoring::EventType::metrics_finished) other_thresholds(static_cast<scoring::MetricKind>(static_cast<int>(e.value)), s.finished);
        big_trick_update();
        for (const auto& e : module_->events()) {
            using scoring::EventType;
            // TU3 TricksBackEnd +152 sketchy / +153 clean (GetGeneralInfo 825C2D90 [2]/[3]): sub_82773C00 copies
            // AirFinished landing flags when the air finished with just_landed; PhysOutModule_Hud::Update 82775328
            // clears both only when a trick begins. Banking or bailing the combo leaves them up (RECOVERED).
            // The trick name itself comes from the TrickDisplayManager port below (display_).
            if (e.type == EventType::trick_begun) { clean_ = false; sketchy_ = false; }
            else if (e.type == EventType::air_rewarded && e.tap) { sketchy_ = s.landing_sketchy; clean_ = s.landing_clean; }
            else if (e.type == EventType::sequence_finished || e.type == EventType::bailed) {
                if (e.type == EventType::sequence_finished)
                    append_log("SCORE combo banked " + std::to_string(static_cast<int>(e.value)) + " at x" + std::to_string(e.value2).substr(0, 4) +
                               (e.tap ? " (bailed)" : "") + " | line " + std::to_string(s.line_points_int));
            } else if (e.type == EventType::multiplier_changed) append_log("SCORE multiplier x" + std::to_string(e.value).substr(0, 4));
            // CheckLine 82DA3B38 ends the line on every tick of a wipeout / runout / board retrieval; log only real lines.
            else if (e.type == EventType::line_finished && e.value > 0.f) append_log("SCORE line finished " + std::to_string(static_cast<int>(e.value)) +
                                                                   " | session " + std::to_string(s.session_points));
            else if (e.type == EventType::entity_cleared && !bailed) {
                static constexpr const char* groups[4] = {"ID_CONTEXTENTITYGROUP_PEDESTRIAN", "ID_CONTEXTENTITYGROUP_VEHICLE",
                                                          "ID_CONTEXTENTITYGROUP_SKATER", "ID_CONTEXTENTITYGROUP_DYNAMICOBJECT"};
                const std::string label = text(groups[static_cast<int>(e.value2) & 3]);
                context_trick_landed(static_cast<int>(e.value2) & 3, label);
                append_log("SCORE cleared " + label + " +" + std::to_string(static_cast<int>(e.value)));
            } else if (e.type == EventType::gap && !bailed) append_log("SCORE gap +" + std::to_string(static_cast<int>(e.value)));
        }
        // The trick name: PhysOutModule_Hud::Update 82775328 feeds the trick index, spins and body flips into the
        // TricksBackEnd, TrickDisplayManager::Update 825E4F40 composes the name and calls RefreshTrickName (a new entry)
        // or RefreshTrickNameOnly (= CurrentTrickModified, the newest entry renamed) (research/BODY_TRICKS.md).
        // ==== vari fix ==== the stance bytes the HUD's TricksBackEnd reads are PhysOut's: the previous animation tick's packet.
        const auto named = display_->tick({&s, &module_->events(), anim_out_.riding_switch, anim_out_.riding_fakie, anim_out_.regular_stance});
        if (named.new_trick || named.modified_trick) {
            events.new_trick = named.new_trick; events.modified_trick = named.modified_trick;
            name_ = display_->name();
            current_identifier_.clear();
            if (names_ && !display_->current_trick().empty())
                if (const auto* r = names_->find(anim::encode_name(display_->current_trick()))) current_identifier_ = r->identifier;
            append_log(std::string("SCORE trick name ") + (named.new_trick ? "new" : "renamed") + " \"" + name_ + "\"");
        }
        if (show_grind_length) { // (82500EB0) the grind under way shows its length, however short, and nothing of it stays
            if (s.grinding) add_big_trick(1, 0, s.grind_length);
            else for (auto& d : list_) if (d.full && d.type == 0 && d.index == 1) { d.full = false; dirty_ = true; --num_big_; }
        }
        // TricksBackEnd update sub_82500EB0 (vtable +0x14), from FrontEndManager::Update(0x682) once per game tick: 16 ms.
        if (back_end_update(16)) {
            events.context_changed = true;
            for (std::size_t i = 0; i < list_.size(); ++i) { // log what the movie shows now (text formatted at GetAllTrickData time)
                const auto& d = list_[i];
                const std::string shown = d.full && d.type == 0 ? format_big(d.index, d.measurement) : std::string();
                if (!shown.empty() && shown != logged_[i]) append_log("SCORE big trick " + shown + " @tick " + std::to_string(module_->tick()));
                logged_[i] = shown;
            }
        }

        assets::TrickDisplayInput next = input;
        next.available = true; // the movie hides its root until RefreshTrickName and fades its own score
        // ==== score parity ==== the landing grade reaches the HUD label as soon as it is taken (the first ground tick after
        // the touchdown, research/SCORE_PARITY_CLIPS.md Round 7 / Round 10), while the combo's score is still up: the movie draws CLEAN /
        // SKETCHY only for a score above 0 and the scorer's reward can come on the tick the combo banks. The points still
        // take the grade at the reward (same rule as check_air_reward).
        if (out.landing_analyzed && !landing_seen_ && s.hud_points > 0) {
            const bool sk = out.landing_type == 1u && out.landing_side_speed > retail_->tuning.MinSideSpeedForSketchyLanding &&
                            std::fabs(out.landing_spin) > 0.5f;
            clean_ = out.landing_type == 0u; sketchy_ = sk;
        }
        landing_seen_ = out.landing_analyzed;
        // ScoreHolder::FillPhysOut: (int)sequence + (int)trick, and the line. ==== clean bonus HUD ==== on a tick where the
        // landing reward and the bank coincide these are the rewarded combo and the old line (the bank shows next tick), so
        // the clean / sketchy factor appears in the active number, as in retail, not only in the line.
        next.sequence_score = s.display_sequence_points;
        next.line_score = s.display_line_points;
        const float rate = retail_->tuning.MomentumMeterPointsPerSecond;
        next.sequence_timer = rate > 0.f ? static_cast<int>(s.momentum_points / rate) : 0;
        next.line_time = s.line_seconds;
        next.line_capacity = retail_->tuning.LineTimerMaxPoints;
        next.multiplier = shown_multiplier(s.multiplier); // ==== score parity ==== x1 when score_multiplier = off
        next.clean = clean_; next.sketchy = sketchy_;
        // GetCurrentTrickStance [0],[1],[3]: run in the port the movie's own UpdateStance shows 'switch' for (1,0,_,0) and 'fakie'
        // for (0,1,_,0), and nothing for (1,1) or (0,0) (research/TRICKDISPLAY2_HUD.md; Community Edition's tests/rendering/hud_colour_dump
        // walks all eight). The flag meanings are UNKNOWN; these inputs produce the matching label (PROVISIONAL). (Until 2026-11-30 this was
        // {sw, sw || fk}: fakie showed, switch never did, because (1,1) is the empty state.)
        bool sw = anim_out_.riding_switch, fk = anim_out_.riding_fakie; // ==== vari fix ==== PhysOut's (previous animation tick)
        if (sw && fk) sw = fk = false;
        next.stance = {sw, fk, false, false};
        next.localized_trick_name = name_;
        // TrickDisplayCmdTranslator::sMethod_TrickDisplay_GetAllTrickData 825C2B80: [7, slotFull_i, text_i ...]; a big trick's
        // text is sub_82501FD0(index, measurement), formatted when the movie asks (ContextTrickDone), so it shows the value
        // reached by then. The movie reads this array only from ContextTrickDone.
        next.context_tricks.clear();
        next.context_tricks.push_back(assets::AptValue::of(static_cast<double>(list_.size())));
        for (const auto& d : list_) {
            next.context_tricks.push_back(assets::AptValue::of(d.full));
            next.context_tricks.push_back(assets::AptValue::of(!d.full ? std::string("#") : "#" + (d.type == 0 ? format_big(d.index, d.measurement) : d.text)));
        }
        const bool changed = events.new_trick || events.modified_trick || events.context_changed || next.available != input.available ||
                             next.sequence_score != input.sequence_score || next.line_score != input.line_score ||
                             next.sequence_timer != input.sequence_timer || next.multiplier != input.multiplier ||
                             next.clean != input.clean || next.sketchy != input.sketchy || next.stance != input.stance || std::trunc(next.line_time) != std::trunc(input.line_time);
        if (trace_) {
            std::string ev;
            for (const auto& e : module_->events())
                ev += std::to_string(static_cast<int>(e.type)) + ":" + std::to_string(e.id) + (e.name.empty() ? "" : "(" + e.name + ")") + "=" + std::to_string(e.value) + " ";
            char bits[16]; std::snprintf(bits, sizeof bits, "%08X", in.anim_bits);
            *trace_ << module_->tick() << '\t' << f.physical_state << '\t' << static_cast<int>(in.filtered) << '\t' << static_cast<int>(s.collector) << '\t'
                    << (in.anim_name.empty() ? "-" : in.anim_name) << '\t' << bits << '\t' << in.grind_id << '\t'
                    << s.sequence_score << '\t' << s.trick_score << '\t' << s.hud_points << '\t' << s.multiplier << '\t' << s.line_score << '\t'
                    << s.line_points << '\t' << s.momentum_points << '\t' << s.session_score << '\t'
                    << (in.landing_analyzed ? std::to_string(in.landing_result) : std::string("-")) << '\t' << in.landing_side_speed << '\t'
                    << in.landing_anim_scalar << '\t' << (clean_ ? "clean" : sketchy_ ? "sketchy" : "-") << '\t' << ev << '\t' << out.state
                    << '\t' << s.air_spin_degrees << '\t' << s.hud.air_spin_180 << '\t' << s.hud.air_body_flips << '\t' << (in.flipping ? 1 : 0)
                    << '\t' << display_->name() << '\n';
        }
        input = std::move(next);
        anim_out_ = AnimOutScoring::of(out); // ==== vari fix ==== this tick's packet: what the next physics tick reads
        return changed;
    }

private:
    // Sk8::BE::TricksBackEnd trick display list: 7 x sTrickDisplayItem (40 bytes from +0x104), shared by big tricks
    // (type 0, AddBigTrick 82501A70) and context entities (type 1, UpdateContextTrickLanded 82501B90). Offsets RECOVERED
    // from those two writers, sub_82500EB0 and sMethod_TrickDisplay_GetAllTrickData 825C2B80. The movie has bigTrick_mc0..6.
    struct DisplayItem {
        bool full = false;       // +0x20 slotFull
        int type = 0;            // +0x00 eTrickDisplayListType: 0 big trick, 1 context trick
        int index = 0;           // big: +0x14 EScoreThresholdType; context: +0x04 entity group
        int achievement = 0;     // +0x18 0 big, 1 huge
        float measurement = 0.f; // +0x1C the largest value reached while the entry is up
        int timer_ms = 0;        // +0x24 2000 at every add / refresh
        std::string text;        // context entries: the host label (the TU3 text formatter sub_82502458 is not ported)
    };
    struct Threshold { float value = 0.f; bool reached[2] = {false, false}; };

    static float fsel(float a, float b, float c) { return a >= 0.f ? b : c; }
    std::string text(std::string_view key) const { return localize_ ? localize_(key) : std::string(key); }
    void append_log(const std::string& line) { log_ += (log_.empty() ? "" : " | ") + line; }
    // Nursary::UpdateScoreThreshold 82DAC710: value = fsel(value - v, value, v) (the larger of this tick's values);
    // big / huge = v > ScoreThresholdDataSet[type] +4 / +8, indexed by position (12-byte records, scoring2_general).
    void update_threshold(int type, float v) {
        if (type < 0 || type >= 15) return;
        auto& t = thresholds_[static_cast<std::size_t>(type)];
        t.value = fsel(t.value - v, t.value, v);
        const bool known = static_cast<std::size_t>(type) < retail_->thresholds.size();
        t.reached[0] = known && v > retail_->thresholds[static_cast<std::size_t>(type)].big;
        t.reached[1] = known && v > retail_->thresholds[static_cast<std::size_t>(type)].huge;
    }
    // The thresholds TU3 sets from collector exits (GrindCollector::Exit 82DA9C24, HandplantCollector::Exit 82DAB734,
    // AirCollector::UpdateScoreThresholds 82DA9920 with isAirComplete) and the sequence size. The port feeds them on the
    // tick the metric finishes (not on a bail), as before. TU3 also updates the air ones every airborne tick and the
    // sequence size every tick (ScoreModule::FillPhysOut 82DA4428): NOT ported, so those popups still appear at landing.
    // GrabTime (4) and AirTime (5) are never fed.
    void other_thresholds(scoring::MetricKind kind, const scoring::FinishedMetrics& m) {
        using K = scoring::MetricKind;
        switch (kind) {
        case K::grind: update_threshold(1, m.grind_length); break;
        case K::handplant: update_threshold(3, m.handplant_height); break;
        case K::sequence: update_threshold(10, static_cast<float>(m.sequence_size)); break;
        case K::air:
            update_threshold(6, m.air_horizontal); update_threshold(7, m.air_height);
            update_threshold(8, m.air_total_height_gain); update_threshold(9, -m.air_total_height_gain);
            update_threshold(11, m.gaps[0]); update_threshold(12, m.gaps[1]); update_threshold(13, m.gaps[2]); update_threshold(14, m.gaps[3]);
            break;
        case K::manual: case K::powerslide: break; // GroundCollector, above
        }
    }
    // Sk8::Physics::BigTrickUpdate 82773418 (PhysOutModule_Hud::Update, every tick): for each type, the highest reached
    // level (huge 1, big 0) adds or refreshes its entry with this tick's value. (UpdateAirContextData 82773548 asks `trick_context` too.)
    void big_trick_update() {
        if (!trick_context) return;
        for (int i = 0; i < 15; ++i) {
            const auto& t = thresholds_[static_cast<std::size_t>(i)];
            const int level = t.reached[1] ? 1 : t.reached[0] ? 0 : -1;
            if (level > -1) add_big_trick(i, level, t.value);
        }
    }
    // TricksBackEnd::AddBigTrick 82501A70. Nothing happens while 3 big tricks are up (+0x100), not even a refresh.
    void add_big_trick(int index, int achievement, float measurement) {
        if (num_big_ >= 3) return;
        bool found = false;
        for (auto& d : list_)
            if (d.full && d.type == 0 && d.index == index) {
                found = true;
                d.timer_ms = 2000;
                if (achievement > d.achievement) { d.achievement = achievement; dirty_ = true; }
                if (measurement > d.measurement) { d.measurement = measurement; dirty_ = true; }
            }
        if (found) return;
        for (auto& d : list_)
            if (!d.full) { d = DisplayItem{true, 0, index, achievement, measurement, 2000, {}}; dirty_ = true; ++num_big_; return; }
    }
    // TricksBackEnd::UpdateContextTrickLanded 82501B90 (isEntity, eTrickContextTrickType_Over): one entry per entity group,
    // at most 3 up (+0xFC); landing over the same group again restarts its 2000 ms.
    void context_trick_landed(int group, std::string label) {
        if (num_context_ >= 3 || !trick_context) return;
        bool found = false;
        for (auto& d : list_)
            if (d.full && d.type == 1 && d.index == group) { found = true; d.timer_ms = 2000; }
        if (found) return;
        for (auto& d : list_)
            if (!d.full) { d = DisplayItem{true, 1, group, 0, 0.f, 2000, std::move(label)}; dirty_ = true; ++num_context_; return; }
    }
    // sub_82500EB0 (TricksBackEnd vtable +0x14): every entry loses msec and leaves at <= 0; once the list changed
    // (+0x21C), ContextTrickDone is called on the 16th update (dword_830CEBD0 > 15, then 0). So the movie's popup text
    // refreshes every 16 ticks (256 ms) while a manual keeps growing. Returns true when ContextTrickDone fires.
    bool back_end_update(int msec) {
        for (auto& d : list_)
            if (d.full && (d.timer_ms -= msec) <= 0) {
                d.full = false; dirty_ = true;
                if (d.type == 1) --num_context_; else --num_big_;
            }
        if (dirty_ && ++context_counter_ > 15) { context_counter_ = 0; dirty_ = false; return true; }
        return false;
    }
    // sub_82501FD0: LocalizerManager::FormatString(ID_SCORETHRESHOLDTYPE_<type>, measurement). Types 4 / 5 use
    // ID_COMMON_METRIC_TIME_FLOAT; type 10 passes (int) measurement (fctiwz).
    std::string format_big(int type, float v) const {
        static constexpr const char* keys[15] = {
            "ID_SCORETHRESHOLDTYPE_MANUAL", "ID_SCORETHRESHOLDTYPE_GRIND", "ID_SCORETHRESHOLDTYPE_POWERSLIDE",
            "ID_SCORETHRESHOLDTYPE_HANDPLANT", "ID_COMMON_METRIC_TIME_FLOAT", "ID_COMMON_METRIC_TIME_FLOAT",
            "ID_SCORETHRESHOLDTYPE_AIRHORDISTANCE", "ID_SCORETHRESHOLDTYPE_AIRHEIGHT", "ID_SCORETHRESHOLDTYPE_AIRSTEPUP",
            "ID_SCORETHRESHOLDTYPE_AIRSTEPDOWN", "ID_SCORETHRESHOLDTYPE_SEQUENCESIZE", "ID_SCORETHRESHOLDTYPE_GRASSGAP",
            "ID_SCORETHRESHOLDTYPE_STAIRGAP", "ID_SCORETHRESHOLDTYPE_HIGHGAP", "ID_SCORETHRESHOLDTYPE_VERYHIGHGAP"};
        if (type < 0 || type >= 15) return {};
        return format(text(keys[type]), v, type == 10);
    }
    // LocalizerManager::FormatString fields: "{0:distance.N}" -> FEBackEnd::ProcessDistance 824FE848; "{0:f.N}" -> N
    // decimals; "{0:d}" -> integer.
    std::string format(const std::string& templ, float v, bool integer) const {
        const auto open = templ.find('{'), close = templ.find('}', open == std::string::npos ? 0 : open);
        if (open == std::string::npos || close == std::string::npos) return templ;
        const std::string field = templ.substr(open + 1, close - open - 1);
        const auto colon = field.find(':');
        const std::string spec = colon == std::string::npos ? std::string() : field.substr(colon + 1);
        const auto dot = spec.find('.');
        const std::string kind = spec.substr(0, dot);
        const int precision = dot == std::string::npos ? 0 : std::atoi(spec.c_str() + dot + 1);
        std::string value;
        if (integer || kind == "d") value = std::to_string(static_cast<int>(v));
        else if (kind == "distance") value = distance(v, precision);
        else value = number(v, precision);
        return templ.substr(0, open) + value + templ.substr(close + 1);
    }
    // FEBackEnd::ProcessDistance 824FE848: imperial (ProfileBackEnd +0xA8 != 0) = metres x 3.0 (single fmuls by the
    // folded constant at cv_MaxDTRatio) and ID_COMMON_METRIC_NEW_FEET, metric = metres and ID_COMMON_METRIC_DISTANCE,
    // joined by "%s %s"; the number goes through FormatNumberInternal with the format's decimals (RECOVERED).
    std::string distance(float metres, int precision) const {
        const bool imperial = units_ != 0;
        const float v = imperial ? metres * 3.0f : metres;
        return number(v, precision) + " " + text(imperial ? "ID_COMMON_METRIC_NEW_FEET" : "ID_COMMON_METRIC_DISTANCE");
    }
    // FormatNumberInternal(out, value, false, mGroupChar, mGroupLength, decimal char, decimals). INFERRED: English ','
    // every 3 digits and '.', round to nearest (the language table and the rounding were not read).
    static std::string number(float v, int precision) {
        char buf[64];
        std::snprintf(buf, sizeof buf, "%.*f", std::clamp(precision, 0, 6), static_cast<double>(v));
        std::string s = buf;
        const auto end = s.find('.') == std::string::npos ? s.size() : s.find('.');
        const std::size_t first = !s.empty() && s[0] == '-' ? 1u : 0u;
        for (std::size_t i = end; i > first + 3;) { i -= 3; s.insert(i, 1, ','); }
        return s;
    }
    // A scoring_trick collection's localized name (TrickName_HAL; tricks.csv carries the same localized label).
    std::string trick_label(std::string_view collection) const {
        if (collection.empty()) return {};
        if (names_) if (const auto* r = names_->find(anim::encode_name(collection))) return r->display_name;
        if (const auto* t = retail_->tricks.find(collection); t && !t->label.empty()) return text(t->label);
        return std::string(collection);
    }
    const TrickFeed* names_ = nullptr;
    Localize localize_;
    std::unique_ptr<viewer::RetailScoring> retail_;
    std::unique_ptr<scoring::ScoreModule> module_;
    std::unique_ptr<TrickNameDisplay> display_;
    MissionTelemetry telemetry_;
    bool was_off_board_ = false, was_pumping_ = false;
    bool was_in_air_ = false; // ==== stationary take-off ==== (the take-off log)
    std::string name_, current_identifier_, log_, why_;
    std::array<DisplayItem, 7> list_{};
    std::array<std::string, 7> logged_{};
    std::array<Threshold, 15> thresholds_{};
    int num_big_ = 0, num_context_ = 0, context_counter_ = 0, units_ = 0;
    bool dirty_ = false;
    bool clean_ = false, sketchy_ = false, was_teleporting_ = false;
    bool landing_seen_ = false; // ==== score parity ==== the landing grade's rising edge (out.landing_analyzed)
    scoring::FrameInput last_input_{};
    AnimOutScoring anim_out_{}; // ==== vari fix ==== the last tick's AnimOut (empty = AnimOutPhysIn reset 82590028: no trick, stance 0)
    std::unique_ptr<skate3::io::ofstream> trace_;
};

} // namespace skate3::viewer::graph_skater
