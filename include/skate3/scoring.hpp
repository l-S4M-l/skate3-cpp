#pragma once
// Skate 3 TU3 trick scoring (Sk8::Score::ScoreModule, 0x82DA14A0..0x82DB0E00 in the TU3 image).
//
// Evidence and per-rule status: research/SCORING_1TO1.md (every rule with its TU3 address and a RECOVERED /
// INFERRED / HOST label). The structure follows TU3's ScoreModule (collectors, ScoreHolder, Sequence, LineTimer and
// MomentumMeter); the Skate 2 Rust port's Skate 3 scoring path and driifty's Score2 port (29d6cc5) were the leads.
// Arithmetic keeps TU3's float operation order: fused multiply-adds (fmadds / fnmsubs) are std::fma, single
// operations are IEEE binary32, int conversions truncate toward zero (fctiwz / fctidz).
//
// Every tunable comes from the retail vault (scoring2_general / scoring2_states layouts, read at the same layout
// offsets TU3 uses), the scoring_trick collections, and TU3's static scorable table (gScorableInfo 0x820862A8, read
// from the user's TU3 image). Nothing here is hard-coded tuning except recovered code literals.
//
// The module is deterministic and advances only in whole 60 Hz simulation ticks.
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::scoring {

inline constexpr float kUpdateHz = 60.f;               // flt_8303745C (RECOVERED 0x42700000)
inline constexpr float kUpdateDelta = 1.f / 60.f;      // kfUpdateDelta, bits 0x3C888889
inline constexpr int kScorableCount = 332;              // EScorableID range 0..0x14B (gScorableInfo entries)

using ScorableId = std::int16_t;
inline constexpr ScorableId kInvalidId = -1;
inline bool scorable_in_range(int id) { return id > -1 && id < kScorableCount; }

// EScorableIDCategory (gScorableInfo +0xC). Values RECOVERED from the table (5 = metric, 3 = flip...).
enum class Category : std::int8_t { invalid = -1, ground = 0, grinds = 1, grabs = 2, flips = 3, air = 4, metric = 5, handplant = 6 };
// ETrickType (gScorableInfo +0x10 / scoring_trick TrickType). Values RECOVERED from the table.
enum class TrickType : std::uint8_t {
    none = 0, air = 1, flip = 2, fingerflip = 3, grab = 4, grind = 5, handplant = 6, nocomply = 7, manual = 8, slide = 9,
    hippyjump = 10, revert = 11, boneless = 12, footplant = 13
};
inline constexpr int kTrickTypeCount = 14;

// Well-known scorable ids (gScorableInfo names, RECOVERED).
namespace id {
inline constexpr ScorableId powerslide_fs = 0, powerslide_bs = 1, manual_nose = 2, manual_tail = 3, revert_fs = 4, revert_bs = 5;
inline constexpr ScorableId gnd_bsgrab = 67, gnd_dblgrab = 68, gnd_fsgrab = 69;
inline constexpr ScorableId air_horizontal_distance = 129, air_height_to_peak = 130, air_total_height_gain = 131,
                            air_player_spin = 132, air_player_flip = 133;
inline constexpr ScorableId hippyjump = 234, air_metric = 237, generic_metric = 253;
inline constexpr ScorableId coffin = 60; // the only grab the ground collector scores (GroundCollector::UpdateGrabs)
} // namespace id

struct Vec3 { float x = 0, y = 0, z = 0; };
// A rotation basis as TU3's Matrix44Affine rows: right (X), up (Y), forward (Z).
struct Basis { Vec3 right{1, 0, 0}, up{0, 1, 0}, forward{0, 0, 1}; };

// One gScorableInfo entry (TU3 0x820862A8 + 24 * id): {id, link0, link1, category, trick type, name}.
struct ScorableInfo {
    ScorableId id = kInvalidId, link0 = kInvalidId, link1 = kInvalidId;
    Category category = Category::invalid;
    TrickType type = TrickType::none;
    std::string name;
    bool valid() const { return id != kInvalidId; }
};
class ScorableCatalog {
public:
    void set(const ScorableInfo& info);
    // Out-of-range or unset ids return nullptr (TU3 range check 0 <= id < 0x14C).
    const ScorableInfo* info(int id) const;
    // AnimNameToScorableID 82DA5AC8: the published animation name -> scorable id (exact name of the table entry).
    ScorableId find(std::string_view anim_name) const;
    bool loaded() const { return count_ == kScorableCount; }
    int count() const { return count_; }
private:
    std::array<ScorableInfo, kScorableCount> table_{};
    std::map<std::string, ScorableId, std::less<>> by_name_;
    int count_ = 0;
};

// TrickScoringSettings (TU3 82DA2340 Set / 82DA25B8 LookupTrick): one per scoring_trick collection, keyed by the
// lower-cased collection name. Variants that share a ScorableID keep their own values.
struct TrickSettings {
    std::string name;            // lower-cased collection name (the lookup key)
    ScorableId id = kInvalidId;  // layout +0x88 ScorableID
    int base_score = 0;          // layout +0xA0 BaseScore
    float min_trick_time = 0.f;  // layout +0x8C MinTrickTime (seconds)
    TrickType type = TrickType::none; // layout +0x70 TrickType
    ScorableId fakie_variant = kInvalidId; // layout +0x98
    int difficulty = 0;          // layout +0x74
    bool grind_grab = false;     // layout byte +0x94 (GrindCollector::Update2 82DA9D68 id swap)
    std::string label;           // TrickName_HAL localisation key (HUD only)
};
class TrickDatabase {
public:
    void add(TrickSettings t);
    // LookupTrick: case-insensitive collection name.
    const TrickSettings* find(std::string_view collection_name) const;
    std::size_t size() const { return tricks_.size(); }
private:
    std::map<std::string, TrickSettings, std::less<>> tricks_;
};

// PointNegGraphData8 evaluated by Sk8::PointGraphEval::Evaluate 82481E10 with numPoints 8 (all eight points are used).
struct PointGraph {
    std::array<float, 8> x{}, y{};
    float evaluate(float v) const;
    static PointGraph constant(float value);
    static PointGraph linear(float x0, float y0, float x1, float y1); // remaining points repeat the last one
};

// scoring2_general / scoring2_states values at their layout offsets (research/SCORING_1TO1.md "Vault layout").
struct ScoringTuning {
    // scoring2_general
    PointGraph PointRateScalarVsBaseScore = PointGraph::constant(1.f);   // +180
    PointGraph DuplicateTrickPenalty = PointGraph::constant(1.f);        // +260
    float WipeoutSequencePenalty = 0.f;                                  // +340
    float TweakThreshold = 0.f;                                          // +344
    float TapTrickPointScalar = 1.f;                                     // +348
    float MomentumMeterThirdMultiplierPointThreshold = 1e9f;             // +352
    float MomentumMeterThirdMultiplier = 1.f;                            // +356
    float MomentumMeterSecondMultiplierPointThreshold = 1e9f;            // +360
    float MomentumMeterSecondMultiplier = 1.f;                           // +364
    float MomentumMeterPointsPerSecond = 1.f;                            // +368
    float MomentumMeterMinSequenceScore = 0.f;                           // +372
    float MomentumMeterMaxPoints = 1.f;                                  // +376
    float MomentumMeterFirstMultiplierPointThreshold = 1e9f;             // +380
    float MomentumMeterFirstMultiplier = 1.f;                            // +384
    float MinSideSpeedForSketchyLanding = 0.f;                           // +416
    std::uint32_t GestureFrames = 0;                                     // +432 (Hash_D588009EC03AA21A)
    float ManualMinSpeed = 0.f;                                          // +472 (not read by TU3 scoring)
    float LineTimerPointsPerSecond = 1.f;                                // +476
    float LineTimerMaxPoints = 1.f;                                      // +480
    // scoring2_states
    PointGraph PoweslideDistScore{}, PowerslideTimeScore{}, ManualTimeScore{}, ManualDistScore{};   // +0 +80 +160 +240
    PointGraph HandplantTimeScore{}, HandplantHeightScore{};             // +320, +400 (Hash_004A238881254FB5)
    PointGraph GroundGrabTimeScore{}, GroundGrabDistScore{};             // +480, +560
    PointGraph GrindTimeScore{}, GrindLengthScore{};                     // +640, +720
    PointGraph AirTotalHeightGain{}, AirPlayerSpin{}, AirHorizontalTravel{}, AirHeightToPeak{}, AirGrabTimeScore{}; // +800..+1120
    PointGraph GapLargeDropScore{}, GapStairsScore{}, GapSmallDropScore{}, GapGrassScore{};          // +1200 +1280 +1360 +1440
    float RevertPoints = 0.f;                                            // +1520 (not read by TU3 scoring)
    float OffboardMomentumCountdown = 1.f, OffboardLineCountdown = 1.f;   // +1524, +1528
    float MaxSecondsGroundSequenceMaintainsLine = 0.f;                   // +1532
    float HippyFlipBonusScale = 1.f;                                     // +1536
    float HandplantMomentumCountdown = 1.f, HandplantLineCountdown = 1.f; // +1540, +1544
    float GroundTrickMomentumCountdown = 1.f, GroundTrickLineCountdown = 1.f; // +1548, +1552
    float GrindMomentumCountdown = 1.f, GrindLineCountdown = 1.f;         // +1556, +1560
    float AirToSwitchedBonusScale = 1.f, AirToSketchyLandingPointScale = 1.f, AirToManualBonusScale = 1.f,
          AirToGrindBonusScale = 1.f, AirToFakieBonusScale = 1.f, AirToCleanLandingPointScale = 1.f; // +1564..+1584
    float AirThresholdFor180Spins = 0.f;                                 // +1596
    float AirPointsPerFlip = 0.f;                                        // +1600
    // Over-entity (context) rewards, index 0 pedestrians, 1 vehicles, 2 skaters, 3 world objects.
    std::array<float, 4> OverEntityBonusScale{1.f, 1.f, 1.f, 1.f};      // +1620, +1604, +1612, +1628
    std::array<float, 4> OverEntityPoints{0.f, 0.f, 0.f, 0.f};          // +1624, +1608, +1616, +1632
    float AirMomentumCountdown = 1.f, AirLineCountdown = 1.f;             // +1636, +1640
    float AirLaunchMinGroundSpeedForNonStationary = 0.f;                 // +1644
    float GapLargeDropHeight = 1e9f, GapSmallDropHeight = 1e9f;           // +1660, +1664
    float AirFromSwitchBonusScale = 1.f, AirFromStationaryBonusScale = 1.f, AirFromManualBonusScale = 1.f,
          AirFromGrindBonusScale = 1.f, AirFromFakieBonusScale = 1.f;   // +1668..+1684
    float AdditionalMinTrickTimeForTappedGrabTransitions = 0.f;          // +1688

    // Reads both layout images (big-endian, as assets::ScoringVaultClass::layout). Returns false when a layout is
    // smaller than TU3's (484 / 1692 bytes).
    static bool from_layout(std::span<const std::uint8_t> general, std::span<const std::uint8_t> states, ScoringTuning& out);
    // Rule tests only: recognisable values, NOT retail data.
    static ScoringTuning provisional_for_tests();
};

// Collector kinds (ScoreModule::CalculateScoreCollectorType 82DA3DD8).
enum class CollectorState : std::int8_t { invalid = -1, ground = 0, air = 1, grind = 2, wipeout = 3, teleport = 4, offboard = 5, handplant = 6 };
// FILTERED_PHYSICS_STATE (PhysOut_Filtered, SmoothFilteredPhysicsState) as the scoring module sees it.
enum class FilteredState : std::uint8_t { ground, air, grind, wipeout, teleport, offboard, offboard_air, other };

// One ground probe (PhysOut_Ground below-hips / below-deck line tests): start position, hit position, surface id.
struct GroundProbe { bool valid = false; Vec3 start{}, hit{}; std::uint32_t surface = 0; };

// Everything the module reads from PhysOut / the conditioner's external input for ONE simulation tick.
struct FrameInput {
    // PhysOutConditionerExternalInput (challenge-controlled; defaults = no active challenge)
    bool reset = false;                    // reset bit 0x2000000 -> ScoreModule::Reset
    bool multiplier_active = true;
    bool reset_sequence = false;
    // ExternalInput +0xAE4 bit 30, from the per-player row byte +116 (Lua ChallengeManager.SetManualsAreConnectors,
    // cSequenceConnectorManager spot volumes). The players' reset sets it TRUE (Skate 2 PlayersData.Reset 0x82561E68 via
    // the Skate 2 port; the TU3 reset writer is not located: INFERRED), so outside a challenge manuals connect combos.
    bool manuals_are_connectors = true;
    // ==== score parity ==== HOST: extra ticks the air reward waits for the landing grade (the viewer grades up to three
    // ground ticks after touchdown, research/SCORE_PARITY_CLIPS.md); 0 = TU3's two-frame delay.
    int reward_delay_extra = 0;
    bool score_over_skaters = false;
    std::array<bool, kTrickTypeCount> trick_type_enabled{true, true, true, true, true, true, true, true, true, true, true, true, true, true};
    // physics state
    FilteredState filtered = FilteredState::ground;
    std::uint32_t physical_state = 100;    // PHYSICS_STATE_* (600 handplant, 503 landing on deck)
    bool requested_teleport = false, requested_runout = false, running_out = false, retrieving_board = false;
    bool grind_scoring_blocked = false;    // PhysOut_Grinds+0x146 (tipslide)
    int wheels_in_contact = 4;
    // PhysOut_Trick current animation (AnimOutTrickData): name, scoring bits, tweak
    std::string anim_name;
    std::uint32_t anim_bits = 0;
    float tweak_x = 0.f, tweak_y = 0.f;
    bool switched = false, fakie = false;  // animation +0x9D riding switch, +0x9B riding fakie
    // grind / state
    ScorableId grind_id = kInvalidId;      // filtered grind scorable
    bool reverting = false;                // PhysOut_State +0x46 (read by UpdateRevert and UpdateManual): a revert has just ended, for one tick
    // kinematics (world, metres)
    Vec3 deck_position{};
    Vec3 board_velocity_direction{0, 0, 1}; // SkateboardReckoning +160
    Vec3 damped_com{}, damped_com_velocity{}, system_up{0, 1, 0};
    Basis player{}, board{};               // skeleton root and deck transforms
    Vec3 ground_normal{0, 1, 0}, grind_normal{0, 1, 0};
    bool on_ground_category = true, on_grind_category = false; // PhysicsCategory ground / grind (takeoff normal)
    float pumping_acceleration = 0.f, deck_up_y = 1.f;
    bool air_locked = false;               // PhysOut_Air +452 (locked air trajectory)
    bool flipping = false, front_flipping = false;
    GroundProbe below_hips{}, below_deck{};
    int landing_half_turns = 0;            // PhysOut_Ground +0x138
    // CalcLandingQuality 82DE61D0 (PhysOut animation +167 / +96 / +84 / +92)
    bool landing_analyzed = false;
    std::uint32_t landing_result = 2;      // 0 clean, 1 sketchy candidate, 2/3 other
    float landing_side_speed = 0.f, landing_anim_scalar = 0.f;
    // Context entities under the skater this tick (HOST: bit g set = an entity of group g; 0 ped, 1 vehicle, 2 skater, 3 DMO)
    std::uint8_t entities_under = 0;
};

enum class EventType : std::uint8_t {
    trick_begun, trick_ended, trick_converted, sequence_began, sequence_finished, air_rewarded, bailed,
    multiplier_changed, line_finished, line_started, gap, entity_cleared,
    metrics_finished, // value = MetricKind; the numbers are in ScoreState::finished
    trick_cancelled   // AnnounceTrickCancelled 82DA60F0 (ScoreHolder +0xCD8 -> Scoring2 TricksCancelled +0xD80)
};
struct ScoreEvent {
    EventType type{};
    ScorableId id = kInvalidId;
    std::int32_t tick = 0;
    float value = 0.f;    // points / banked amount / multiplier depending on type
    float value2 = 0.f;
    bool tap = false;
    std::string name;     // collection name of the trick (trick events)
    bool switched = false; // trick_begun: the scorable's started-switched flag (Scorable +0xBF, cMsgTrickBegun source +0xB3)
    // air_rewarded: ScoreHolder +0x1C56 as RewaredAirSequence 82DA6468 copies it to the output (+0x2686), which
    // GenerateScoringMessages 82DF0878 sends as cMsgAirCompleted's Wipedout = (it == 0): false when a wipeout / runout / off-board
    // took the reward during its delay
    bool landed_ok = false;
};

enum class MetricKind : std::uint8_t { air, manual, grind, powerslide, sequence, handplant };
struct FinishedMetrics {
    float air_horizontal = 0, air_height = 0, air_total_height_gain = 0, air_time = 0, grab_time = 0;
    std::array<float, 4> gaps{}; // grass, stairs, small drop, large drop: accumulated distance
    float manual_length = 0, grind_length = 0, powerslide_length = 0, handplant_height = 0, handplant_time = 0;
    int sequence_size = 0;       // tricks minus taps in the finished sequence
    // What the challenge scripts read of the finished sequence: every trick, taps included (Scoring2 +0x54, Sequence::End
    // 82DA48B8), the tricks by type (+0x1676, EndSequence 82DA65E8: Trick.GetNumTrickType) and the metres ground in all its
    // grinds (+0xDC, 82DA6604: Trick.GetCompletedSequenceGrindDistance).
    int sequence_total = 0;
    std::array<ScorableId, 4> sequence_stored{kInvalidId, kInvalidId, kInvalidId, kInvalidId}; // the last four of them (82DA48B8)
    std::array<std::int8_t, kTrickTypeCount> sequence_types{};
    float sequence_grind = 0;
    int air_spin_180 = 0, air_body_flips = 0;
};

// Scoring2 outputs (ScoreHolder::FillPhysOut 82DA6630 / ScoreModule::FillPhysOut 82DA4238).
struct ScoreState {
    float session_score = 0, line_score = 0, sequence_score = 0, trick_score = 0;
    float hud_sequence_score = 0;         // (int)sequence + (int)trick, as TU3's integer HUD sum
    float pre_multiplied_hud_score = 0;
    int session_points = 0, line_points_int = 0, sequence_points = 0, trick_points = 0, hud_points = 0, finished_sequence_points = 0;
    int points_awarded = 0; // +136 (82DA6630): how much the sequence, or its bank, is above the tick's start (cMsgPointsAwarded)
    // ==== clean bonus HUD (port only, research/SCORE_PARITY_CLIPS.md Round 8) ==== the trick HUD's active number and line
    // score for this tick. Normally pre_multiplied_hud_score (TU3's Scoring2 +0x24: the combo times the multiplier in play,
    // what the HUD shows; Round 10) / line_points_int. On a tick where the landed air's reward (clean x1.1,
    // sketchy x0.9, manual, grind...) and the combo's bank both happen (the reward's two-tick delay ends on the third ground
    // tick, the same tick a four-wheel landing stops being sequence worthy), they are the rewarded combo and the line
    // before the bank, so the HUD shows the bonus in the active number first (retail: "1,767 -> 1,922 CLEAN") and the bank
    // on the next tick, instead of the pre-bonus number vanishing while the line takes the bonus.
    int display_sequence_points = 0, display_line_points = 0;
    float multiplier = 1.f;
    float momentum_points = 0, line_points = 0, line_seconds = 0, momentum_seconds = 0;
    bool in_sequence = false, running_out = false;
    int trick_count = 0, tapped_trick_count = 0;
    CollectorState collector = CollectorState::teleport;
    ScorableId current_trick = kInvalidId;
    bool current_trick_announced = false;
    ScorableId active_trick = kInvalidId; // the last of the sequence's active tricks (the audio's record of the player reads it, 827A1B78)
    bool active_trick_announced = false;  // ... which has lasted long enough to be announced (Scorable +0xBC)
    int spin_180_count = 0;
    bool manualing = false, nose_manual = false, grinding = false;
    float manual_length = 0, manual_time = 0, grind_length = 0, air_spin_degrees = 0;
    // GroundCollector::FillPhysOut 82DAB5E8: Scoring2 +0x3C / +0x44 = the manual / powerslide arc distance (collector
    // +0x404 / +0x3D4), written every tick the ground collector is current. The per-tick PhysOut copy (sub_82DE53F0)
    // leaves 0 on other ticks. Both arcs are zeroed right after their trick ends (UpdateManual 82DAABD4).
    float ground_manual_distance = 0, ground_powerslide_distance = 0;
    bool landing_clean = false, landing_sketchy = false; // ScoreHolder +0x1C4E / +0x1C4D of the last rewarded air
    FinishedMetrics finished;
    // The Scoring2 fields TU3's PhysOutModule_Hud::Update 82775328 reads for the trick-name display
    // (research/BODY_TRICKS.md). Scoring2 is copied from its default every tick (sub_82DE53F0), so each holds only what
    // this tick's fills wrote (RECOVERED, asm).
    struct HudFeed {
        bool air_filled = false;           // +0x392C: AirCollector::FillPhysOut 82DA9A18 ran (the air collector is current)
        int air_spin_180 = 0;              // +0x3018: AirPeriodData spins (AirCollector +0x928; FillAirPeriodData 82DA8360)
        int air_body_flips = 0;            // +0x301C: AirPeriodData body flips (AirCollector +0x92C)
        bool hippy_jumping = false;        // +0x393C: OffboardCollector::UpdateHippyJumps 82DAC170 (hippy jump active)
        int hippy_spin_180 = 0;            // +0xD4: the hippy jump's landing half turns (UpdateHippyJumps 82DAC088)
        bool sequence_begun = false;       // +0x3924: Sequence flags bit 29 (Sequence::FillPhysOut 82DA4AA8)
        bool sequence_completed = false;   // +0x3922: Sequence flags bit 30 (82DA4A94)
        bool just_entered_wipeout = false; // +0x3926: ScoreModule +0x80 (ScoreModule::FillPhysOut 82DA43C4)
        bool wipeout_in_sequence = false;  // +0x3930: entered wipeout while the old collector was sequence worthy (82DA4090)
    } hud;
};

class ScoreModule {
public:
    ScoreModule(const ScorableCatalog& catalog, const TrickDatabase& db, const ScoringTuning& tuning);
    void reset();
    // Advance exactly one 60 Hz simulation tick. Events are valid until the next step().
    void step(const FrameInput& in);
    const std::vector<ScoreEvent>& events() const { return events_; }
    const ScoreState& state() const { return state_; }
    std::int32_t tick() const { return tick_; }

    ~ScoreModule();
    ScoreModule(const ScoreModule&) = delete;
    ScoreModule& operator=(const ScoreModule&) = delete;

private:
    friend struct ModuleImpl;
    std::vector<ScoreEvent> events_;
    ScoreState state_;
    std::int32_t tick_ = 0;
    std::unique_ptr<struct ModuleImpl> impl_;
};

// Converts variable render time into whole 60 Hz simulation ticks, so scoring never depends on FPS.
class FixedStepper {
public:
    int advance(double render_seconds, int max_ticks = 8) {
        elapsed_ += render_seconds;
        const auto target = static_cast<std::int64_t>(elapsed_ * kUpdateHz + 1e-6);
        int n = static_cast<int>(target - done_);
        if (n > max_ticks) { done_ = target; n = max_ticks; } else done_ = target;
        return n < 0 ? 0 : n;
    }
    std::int64_t ticks() const { return done_; }
private:
    double elapsed_ = 0; std::int64_t done_ = 0;
};

} // namespace skate3::scoring
