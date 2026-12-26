#include "skate3/scoring.hpp"
#include "skate3/rotation_probe.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstring>
#include <limits>

// TU3 ScoreModule port. Function addresses are TU3 image addresses; research/SCORING_1TO1.md lists every rule with its
// evidence label. Float operations follow the PowerPC listing: fmadds / fnmsubs are fused (std::fma), fsel selects on
// `a >= 0` (NaN takes the second operand), fctiwz / fctidz truncate toward zero.
namespace skate3::scoring {

namespace {

constexpr float kZero = 0.f;                                  // 0x82165A10
constexpr float kOne = 1.f;                                   // 0x8231A844
constexpr float kHoldBelow = std::bit_cast<float>(0x3F8020C5u); // 1.001, 0x822F894C
constexpr float kHoldAbove = std::bit_cast<float>(0x3F800008u); // 1.000001, 0x822F8958
constexpr float kLineStokeMultiplier = std::bit_cast<float>(0x3F8147AEu); // 1.01
constexpr float kMinArcStep = std::bit_cast<float>(0x3BA3D70Au); // 0.005, flt_82099920
constexpr float kSketchyAnimScalar = 0.5f;                    // k5_OSideJumpScalar 0x8209975C
constexpr float kWallRideUpY = std::bit_cast<float>(0x3F266666u); // kDistComToBoard 0x820BB0EC (0.65)
constexpr float kPumping = std::bit_cast<float>(0x3DCCCCCDu);  // kPedBlendCullThresh 0x820641A8 (0.1)
constexpr float kHippyProbe = std::bit_cast<float>(0x3C23D70Au); // kSkaterLowBlendCullThresh 0x820D71E8 (0.01)
constexpr float kDegrees = std::bit_cast<float>(0x42652EE1u);  // 57.29578, radians -> degrees
constexpr float kInv180 = std::bit_cast<float>(0x3BB60B61u);   // 1/180
constexpr float kDt = std::bit_cast<float>(0x3C888889u);       // kfUpdateDelta
constexpr float kHippyStartScalar = std::bit_cast<float>(0x3E4CCCCDu); // 0.2 (OffboardCollector start 82DABE98)

float fma(float a, float b, float c) { return std::fmaf(a, b, c); }
float fsel(float a, float b, float c) { return a >= 0.f ? b : c; }
// -(a*c - b), one rounding (fnmsubs / vnmsubfp).
float nmsub(float a, float c, float b) { return -std::fmaf(a, c, -b); }
std::int32_t fctiwz(float v) {
    if (std::isnan(v)) return std::numeric_limits<std::int32_t>::min();
    if (v >= 2147483648.f) return std::numeric_limits<std::int32_t>::max();
    if (v <= -2147483648.f) return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(v);
}
std::uint32_t fctidz_low(float v) {
    if (std::isnan(v)) return 0u;
    const double d = v;
    if (d >= 9223372036854775807.0) return 0xFFFFFFFFu;
    if (d <= -9223372036854775808.0) return 0u;
    return static_cast<std::uint32_t>(static_cast<std::int64_t>(d));
}

Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

// VMX helpers: vmsum3fp128 and the vrsqrtefp128 + two Newton steps length used throughout the scoring module
// (e.g. TimedArcLengthScorable::Update 82DB0604..0658). The reduction / estimate policies are the repo's reference
// candidates (ReXGlue lookup table), NOT console-verified (research/ROTATION.md).
const research::RotationOps& vmx() { static const research::RotationOps ops = research::reference_rotation_candidate(); return ops; }
std::uint32_t word(float v) { return std::bit_cast<std::uint32_t>(v); }
float flt(std::uint32_t w) { return std::bit_cast<float>(w); }
float vdot3(Vec3 a, Vec3 b) {
    return flt(vmx().dot3({word(a.x), word(a.y), word(a.z), 0u}, {word(b.x), word(b.y), word(b.z), 0u}));
}
float vlength(Vec3 v) {
    const auto& o = vmx();
    const float sq = vdot3(v, v);
    float e = flt(o.reciprocal_sqrt_estimate(word(sq)));
    for (int i = 0; i < 2; ++i) e = fma(e * 0.5f, nmsub(sq, e * e, kOne), e);
    const float length = sq * e;
    return o.equal(kZero, sq) ? kZero : length;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t o) {
    return (std::uint32_t{b[o]} << 24) | (std::uint32_t{b[o + 1]} << 16) | (std::uint32_t{b[o + 2]} << 8) | b[o + 3];
}
float bef(std::span<const std::uint8_t> b, std::size_t o) { return std::bit_cast<float>(be32(b, o)); }
PointGraph graph_at(std::span<const std::uint8_t> b, std::size_t o) { // PointNegGraphData8: 16-byte header, x[8], y[8]
    PointGraph g;
    for (std::size_t i = 0; i < 8; ++i) { g.x[i] = bef(b, o + 16 + 4 * i); g.y[i] = bef(b, o + 48 + 4 * i); }
    return g;
}

} // namespace

// ---------------------------------------------------------------- data

float PointGraph::evaluate(float v) const {
    // Sk8::PointGraphEval::Evaluate 82481E10 (RECOVERED, numPoints 8).
    if (v < x[0]) return y[0];
    if (!(v < x[7])) return y[7];
    int i = 1;
    for (; i < 8; ++i) if (v < x[static_cast<std::size_t>(i)]) break;
    if (i >= 8) return y[0]; // 82481E68: unreachable for ordered keys
    const auto u = static_cast<std::size_t>(i), l = u - 1;
    const float width = x[u] - x[l];
    if (!(width > kZero)) return y[u];
    const float offset = v - x[l];
    const float slope = (y[u] - y[l]) / width;
    return fma(slope, offset, y[l]);
}
PointGraph PointGraph::constant(float value) { PointGraph g; for (std::size_t i = 0; i < 8; ++i) { g.x[i] = static_cast<float>(i); g.y[i] = value; } return g; }
PointGraph PointGraph::linear(float x0, float y0, float x1, float y1) {
    PointGraph g; g.x[0] = x0; g.y[0] = y0;
    for (std::size_t i = 1; i < 8; ++i) { g.x[i] = x1 + static_cast<float>(i - 1); g.y[i] = y1; }
    return g;
}

void ScorableCatalog::set(const ScorableInfo& info) {
    if (!scorable_in_range(info.id)) return;
    auto& slot = table_[static_cast<std::size_t>(info.id)];
    if (!slot.valid()) ++count_;
    slot = info;
    by_name_[lower(info.name)] = info.id;
}
const ScorableInfo* ScorableCatalog::info(int id) const {
    if (!scorable_in_range(id)) return nullptr;
    const auto& s = table_[static_cast<std::size_t>(id)];
    return s.valid() ? &s : nullptr;
}
// The animation name is a base-38 FastString (digits, letters, '_'), so TU3's comparison is case-insensitive.
ScorableId ScorableCatalog::find(std::string_view anim_name) const {
    if (anim_name.empty()) return kInvalidId;
    const auto it = by_name_.find(lower(anim_name));
    return it == by_name_.end() ? kInvalidId : it->second;
}

void TrickDatabase::add(TrickSettings t) { t.name = lower(t.name); auto key = t.name; tricks_[std::move(key)] = std::move(t); }
const TrickSettings* TrickDatabase::find(std::string_view collection_name) const {
    const auto it = tricks_.find(lower(collection_name));
    return it == tricks_.end() ? nullptr : &it->second;
}

bool ScoringTuning::from_layout(std::span<const std::uint8_t> g, std::span<const std::uint8_t> s, ScoringTuning& t) {
    if (g.size() < 484 || s.size() < 1692) return false;
    t.PointRateScalarVsBaseScore = graph_at(g, 180);
    t.DuplicateTrickPenalty = graph_at(g, 260);
    t.WipeoutSequencePenalty = bef(g, 340); t.TweakThreshold = bef(g, 344); t.TapTrickPointScalar = bef(g, 348);
    t.MomentumMeterThirdMultiplierPointThreshold = bef(g, 352); t.MomentumMeterThirdMultiplier = bef(g, 356);
    t.MomentumMeterSecondMultiplierPointThreshold = bef(g, 360); t.MomentumMeterSecondMultiplier = bef(g, 364);
    t.MomentumMeterPointsPerSecond = bef(g, 368); t.MomentumMeterMinSequenceScore = bef(g, 372); t.MomentumMeterMaxPoints = bef(g, 376);
    t.MomentumMeterFirstMultiplierPointThreshold = bef(g, 380); t.MomentumMeterFirstMultiplier = bef(g, 384);
    t.MinSideSpeedForSketchyLanding = bef(g, 416); t.GestureFrames = be32(g, 432); t.ManualMinSpeed = bef(g, 472);
    t.LineTimerPointsPerSecond = bef(g, 476); t.LineTimerMaxPoints = bef(g, 480);
    t.PoweslideDistScore = graph_at(s, 0); t.PowerslideTimeScore = graph_at(s, 80); t.ManualTimeScore = graph_at(s, 160);
    t.ManualDistScore = graph_at(s, 240); t.HandplantTimeScore = graph_at(s, 320); t.HandplantHeightScore = graph_at(s, 400);
    t.GroundGrabTimeScore = graph_at(s, 480); t.GroundGrabDistScore = graph_at(s, 560); t.GrindTimeScore = graph_at(s, 640);
    t.GrindLengthScore = graph_at(s, 720); t.AirTotalHeightGain = graph_at(s, 800); t.AirPlayerSpin = graph_at(s, 880);
    t.AirHorizontalTravel = graph_at(s, 960); t.AirHeightToPeak = graph_at(s, 1040); t.AirGrabTimeScore = graph_at(s, 1120);
    t.GapLargeDropScore = graph_at(s, 1200); t.GapStairsScore = graph_at(s, 1280); t.GapSmallDropScore = graph_at(s, 1360);
    t.GapGrassScore = graph_at(s, 1440);
    t.RevertPoints = bef(s, 1520); t.OffboardMomentumCountdown = bef(s, 1524); t.OffboardLineCountdown = bef(s, 1528);
    t.MaxSecondsGroundSequenceMaintainsLine = bef(s, 1532); t.HippyFlipBonusScale = bef(s, 1536);
    t.HandplantMomentumCountdown = bef(s, 1540); t.HandplantLineCountdown = bef(s, 1544);
    t.GroundTrickMomentumCountdown = bef(s, 1548); t.GroundTrickLineCountdown = bef(s, 1552);
    t.GrindMomentumCountdown = bef(s, 1556); t.GrindLineCountdown = bef(s, 1560);
    t.AirToSwitchedBonusScale = bef(s, 1564); t.AirToSketchyLandingPointScale = bef(s, 1568); t.AirToManualBonusScale = bef(s, 1572);
    t.AirToGrindBonusScale = bef(s, 1576); t.AirToFakieBonusScale = bef(s, 1580); t.AirToCleanLandingPointScale = bef(s, 1584);
    t.AirThresholdFor180Spins = bef(s, 1596); t.AirPointsPerFlip = bef(s, 1600);
    t.OverEntityBonusScale = {bef(s, 1620), bef(s, 1604), bef(s, 1612), bef(s, 1628)};
    t.OverEntityPoints = {bef(s, 1624), bef(s, 1608), bef(s, 1616), bef(s, 1632)};
    t.AirMomentumCountdown = bef(s, 1636); t.AirLineCountdown = bef(s, 1640); t.AirLaunchMinGroundSpeedForNonStationary = bef(s, 1644);
    t.GapLargeDropHeight = bef(s, 1660); t.GapSmallDropHeight = bef(s, 1664);
    t.AirFromSwitchBonusScale = bef(s, 1668); t.AirFromStationaryBonusScale = bef(s, 1672); t.AirFromManualBonusScale = bef(s, 1676);
    t.AirFromGrindBonusScale = bef(s, 1680); t.AirFromFakieBonusScale = bef(s, 1684);
    t.AdditionalMinTrickTimeForTappedGrabTransitions = bef(s, 1688);
    return true;
}

ScoringTuning ScoringTuning::provisional_for_tests() {
    ScoringTuning t;
    t.DuplicateTrickPenalty = PointGraph::linear(0.f, 1.f, 4.f, 0.2f);
    t.MomentumMeterFirstMultiplier = 1.5f; t.MomentumMeterSecondMultiplier = 2.f; t.MomentumMeterThirdMultiplier = 3.f;
    t.MomentumMeterFirstMultiplierPointThreshold = 100.f; t.MomentumMeterSecondMultiplierPointThreshold = 400.f;
    t.MomentumMeterThirdMultiplierPointThreshold = 1000.f;
    t.MomentumMeterMinSequenceScore = 50.f; t.MomentumMeterMaxPoints = 2000.f; t.MomentumMeterPointsPerSecond = 20.f;
    t.LineTimerPointsPerSecond = 10.f; t.LineTimerMaxPoints = 300.f;
    t.TapTrickPointScalar = 0.5f; t.WipeoutSequencePenalty = 0.f;
    t.ManualTimeScore = PointGraph::constant(20.f); t.ManualDistScore = PointGraph::linear(0.f, 0.f, 100.f, 100.f);
    t.PowerslideTimeScore = PointGraph::constant(10.f); t.PoweslideDistScore = PointGraph::constant(0.f);
    t.GrindTimeScore = PointGraph::constant(30.f); t.GrindLengthScore = PointGraph::linear(0.f, 0.f, 100.f, 100.f);
    t.AirHorizontalTravel = PointGraph::linear(0.f, 0.f, 20.f, 40.f);
    t.AirGrabTimeScore = PointGraph::constant(40.f);
    t.AirPlayerSpin = PointGraph::linear(0.f, 0.f, 720.f, 400.f);
    t.AirHeightToPeak = PointGraph::linear(0.f, 0.f, 5.f, 50.f);
    t.AirTotalHeightGain = PointGraph::linear(0.f, 0.f, 5.f, 50.f);
    t.AirPointsPerFlip = 100.f; t.AirThresholdFor180Spins = 40.f; t.AirLaunchMinGroundSpeedForNonStationary = 1.f;
    t.AirFromStationaryBonusScale = 0.5f; t.AirToSwitchedBonusScale = 1.25f; t.AirToFakieBonusScale = 1.1f;
    t.AirFromManualBonusScale = 1.5f; t.AirFromGrindBonusScale = 1.5f;
    t.AirLineCountdown = 0.5f; t.AirMomentumCountdown = 0.5f; t.GrindLineCountdown = 0.5f; t.GrindMomentumCountdown = 0.5f;
    t.GroundTrickLineCountdown = 0.5f; t.GroundTrickMomentumCountdown = 0.5f;
    t.MaxSecondsGroundSequenceMaintainsLine = 1.f;
    return t;
}

// ---------------------------------------------------------------- module

namespace {

// Scorable (0xC8 bytes; 82DA4568 ctor, 82DA45C8 Init).
struct Scorable {
    const TrickSettings* settings = nullptr; // +0x7C isValid: a scoring_trick collection was found
    float point_rate = 0, point_scalar = 0, score = 0; // +0xA8, +0xAC, +0xB0
    std::uint32_t start_tick = 0, min_ticks = 0;       // +0xB4, +0xB8
    bool begun = false, ended = false, tap = false, switched = false, fakie = false, had_object = false; // +0xBC..+0xC1
    ScorableId valid_id() const { return settings && scorable_in_range(settings->id) ? settings->id : kInvalidId; }
    int base() const { return settings ? settings->base_score : 0; }
    std::string name() const { return settings ? settings->name : std::string(); }
};

// TimedArcLengthScorable<PointNegGraphData8, PointNegGraphData8> (82DB0588).
struct TimedArc {
    const PointGraph* distance_graph = nullptr; // +0x24
    const PointGraph* time_graph = nullptr;     // +0x28
    bool measure_length = true;                 // flag 1: step length; flag 0: step along the board velocity direction
    Vec3 last{};
    float time = 0, distance = 0, score = 0;    // +0x10, +0x14, +0x18
    bool in_state = false, just_entered = false, just_exited = false;
    void reset() { last = {}; time = distance = score = 0; in_state = just_entered = just_exited = false; }
};

struct Meter { float points = 0; bool just_zero = false; };

// Context groups crossed (HOST: group presence bits instead of TU3's per-entity unique id sets).
struct Context { std::uint8_t groups = 0; };

struct AirGroundData { // AirGroundData::Set 82DA7A38
    Vec3 hips{}; float height = 0, relative_height = 0; bool above_ground = false, grass = false, stairs = false;
};
struct AirGap { // AirGapData::Update 82DA7B50
    bool gapping = false; float current = 0, accumulated = 0, maximum = 0; int count = 0; Vec3 start{};
};

// RotationTracker (yaw type 0): last-frame matrix and accumulated radians (+0x40).
struct Tracker {
    Basis last{}; float acc = 0;
    void reset(const Basis& b) { last = b; acc = 0; }
};

} // namespace

struct ModuleImpl {
    ScoreModule& m;
    const ScorableCatalog& cat;
    const TrickDatabase& db;
    const ScoringTuning& t;
    FrameInput in;

    // ---------------- ScoreHolder (82DA5B98)
    float session = 0, line = 0, seq = 0, banked = 0, air = 0, pending = 0, trick = 0; // +0x18..+0x30
    std::int32_t initial_sequence = 0;                                                    // +0x34
    std::array<std::int8_t, kScorableCount> line_hist{}, seq_hist{};                      // +0x1000, +0x114C
    std::array<std::int8_t, kTrickTypeCount> type_hist{};                                 // +0x1298
    float grind_hist = 0;                                                                 // +0x12A8: metres ground in this sequence
    bool just_landed = false, sketchy = false, clean = false, wiped_out = false, went_offboard = false, ran_out = false,
         landed_ok = false, reward_pending = false, held = false;                         // +0x1C4C.. +0x1C5D
    int reward_frames = 0;                                                                // +0x1C58
    // ==== clean bonus HUD (port only) ==== a landed air was rewarded this tick; the HUD numbers of a same-tick bank.
    bool air_rewarded_now = false, display_hold = false; int hold_sequence = 0, hold_line = 0;

    // ---------------- Sequence (82DA4728)
    bool seq_in = false, seq_completed = false, seq_begun = false; // flags bit 31 / 30 / 29
    int seq_count = 0, seq_tapped = 0;
    std::array<Scorable, 4> seq_ring{};
    std::vector<Scorable> seq_active;
    std::int32_t seq_start_tick = 0;

    // ---------------- meters
    Meter line_timer, momentum; float multiplier = 1.f;

    // ---------------- ScoreModule (82DA2930)
    CollectorState kind = CollectorState::teleport;  // +0x38
    ScorableId raw_id_prev = kInvalidId;              // +0x34
    std::uint32_t ground_maintains_line = 0;          // +0x70
    int runout_frames = 0;                            // +0x7C
    bool just_entered_wipeout = false, reset_sequence = false, multiplier_active = false, has_been_on_ground = false; // +0x80..+0x83
    bool running_out = false;                         // Scoring2 +0x3941

    // ---------------- Nursary analysis (per collector; one set is enough because only the current collector runs)
    ScorableId raw_id = kInvalidId, filtered_id = kInvalidId;
    std::uint32_t bits = 0;

    // ---------------- AirCollector (0x960 bytes)
    Scorable air_s{}, air_first{};
    int air_trick_count = 0, air_frames = 0, tweaked_grab_count = 0, spin180 = 0, num_flips = 0;
    float in_air_scalar = 1.f, recent_scalar = 1.f; bool recent_set = false;
    bool from_manual = false, from_grind = false, from_stationary = false, started_switched = false, started_fakie = false;
    bool grab_in_air = false, tweak_in_air = false, flip_reported = false, air_locked = false;
    Vec3 takeoff_deck{}, takeoff_normal{0, 1, 0}; float takeoff_altitude = 0, highest = 0;
    float horizontal = 0, height_to_peak = 0, total_height_gain = 0, grab_time = 0;
    float p_horizontal = 0, p_peak = 0, p_gain = 0, p_spin = 0, p_flip = 0;
    AirGroundData takeoff_ground{};
    std::array<AirGap, 4> gaps{};
    Tracker player_tracker{}, board_tracker{}; float banked_spin = 0; bool both = true; // +0x330, +0x380, +0x950, +0x95B
    Context accumulated{}, initial{};
    Vec3 global_takeoff_normal{0, 1, 0}; // GlobalMetrics vector (Update step 6)

    // ---------------- GrindCollector
    Scorable grind_s{}; TimedArc grind_arc{};

    // ---------------- GroundCollector
    Scorable power_s{}, manual_s{}, revert_s{}, grab_s{};
    TimedArc power_arc{}, manual_arc{}, grab_arc{};
    int power_state = 0, prev_anim_revert = 0, recent_anim_revert = 0, manual_revert_count = 0;
    bool reverting = false; std::uint32_t frames_on_ground = 0; float ground_total = 0;

    // ---------------- HandplantCollector
    Scorable plant_s{}; std::uint32_t plant_frames = 0, plant_collector_frames = 0; float plant_max_height = 0, plant_height_points = 0;

    // ---------------- OffboardCollector
    Scorable hippy_s{}; bool hippy_jumping = false; int hippy180 = 0; float hippy180_points = 0; std::uint32_t offboard_frames = 0;

    std::int32_t tick() const { return m.tick_; }

    ModuleImpl(ScoreModule& mod, const ScorableCatalog& c, const TrickDatabase& d, const ScoringTuning& tu) : m(mod), cat(c), db(d), t(tu) {
        grind_arc.distance_graph = &t.GrindLengthScore; grind_arc.time_graph = &t.GrindTimeScore; grind_arc.measure_length = true;
        power_arc.distance_graph = &t.PoweslideDistScore; power_arc.time_graph = &t.PowerslideTimeScore; power_arc.measure_length = true;
        manual_arc.distance_graph = &t.ManualDistScore; manual_arc.time_graph = &t.ManualTimeScore; manual_arc.measure_length = false;
        grab_arc.distance_graph = &t.GroundGrabDistScore; grab_arc.time_graph = &t.GroundGrabTimeScore; grab_arc.measure_length = true;
        reset();
    }

    void emit(EventType type, ScorableId id = kInvalidId, float v = 0, float v2 = 0, bool tap = false, std::string name = {}) {
        m.events_.push_back({type, id, tick(), v, v2, tap, std::move(name)});
    }
    const ScorableInfo* info(int id) const { return cat.info(id); }
    Category category(int id) const { const auto* i = info(id); return i ? i->category : Category::invalid; }
    TrickType type_of(int id) const { const auto* i = info(id); return i ? i->type : TrickType::none; }
    bool enabled(TrickType type) const { return in.trick_type_enabled[static_cast<std::size_t>(type) % kTrickTypeCount]; }

    // ================================================================ ScoreHolder
    void holder_reset() { // ScoreHolder::Reset 82DA5C78 (session survives)
        sequence_reset(); line_hist.fill(0); seq_hist.fill(0); type_hist.fill(0); grind_hist = 0.f; initial_sequence = 0;
        line = seq = banked = air = pending = trick = 0;
        just_landed = sketchy = clean = wiped_out = went_offboard = ran_out = landed_ok = false;
        reward_frames = 0; reward_pending = false; held = false;
    }
    // CalcPointPenalty 82DA5D18.
    float penalty(int id) const {
        if (scorable_in_range(id) && category(id) != Category::metric)
            return t.DuplicateTrickPenalty.evaluate(static_cast<float>(line_hist[static_cast<std::size_t>(id)]));
        return kOne;
    }
    static void sat_inc(std::int8_t& v) { v = static_cast<std::int8_t>(std::clamp(static_cast<int>(v) + 1, -127, 127)); }
    // EndTrickGeneric 82DA6198 (callers range-check the id).
    void end_trick_generic(int id) {
        if (held) return;
        sat_inc(line_hist[static_cast<std::size_t>(id)]);
        const auto ty = type_of(id);
        if (ty != TrickType::none) { sat_inc(seq_hist[static_cast<std::size_t>(id)]); sat_inc(type_hist[static_cast<std::size_t>(ty)]); }
    }
    // EndTrickGeneric + inline sequence add (TimedArcLength 82DB0780, revert, handplant, offboard): the add is not held.
    void end_trick(int id, float points) {
        if (!scorable_in_range(id)) return;
        end_trick_generic(id);
        seq = seq + points;
    }
    // EndAirTrick 82DA6260.
    void end_air_trick(int id, float points) {
        if (!scorable_in_range(id)) return;
        end_trick_generic(id);
        if (held) return;
        const auto c = category(id);
        if (c != Category::metric) { air = pending + air; pending = 0.f; }
        if (c == Category::flips) pending = pending + points; else air = points + air;
    }
    float base_points(const Scorable& s) const { // 82DA46D0 / AttemptToAnnounce: base * pointScalar, then * tap
        float v = static_cast<float>(s.base()) * s.point_scalar;
        if (s.tap) v = t.TapTrickPointScalar * v;
        return v;
    }
    // Scorable::Init 82DA45C8 via Nursary::StartScorable 82DAC698 / 82DAC620.
    void start_scorable(std::string_view name, int id, float scalar, Scorable& s, std::uint32_t start_tick, float extra_min_time) {
        const float point_scalar = (penalty(id) * kOne) * scalar; // ExternalInput+0xAE0 is only ever 1.0
        s = Scorable{};
        s.switched = in.switched; s.fakie = in.fakie;
        s.point_scalar = point_scalar; s.score = 0.f; s.start_tick = start_tick;
        s.settings = db.find(name);
        if (s.settings) {
            const float ev = t.PointRateScalarVsBaseScore.evaluate(static_cast<float>(s.settings->base_score));
            s.point_rate = ev * s.point_scalar;
            s.min_ticks = fctidz_low((s.settings->min_trick_time + extra_min_time) * kUpdateHz);
        } else { s.point_rate = 0.f; s.min_ticks = 0; }
    }
    // AttemptToAnnounceTrickBeginning 82DA5DE0.
    bool attempt_beginning(Scorable& s) {
        if (s.begun || !s.settings) return false;
        if (static_cast<std::uint32_t>(tick()) - s.start_tick < s.min_ticks) return false;
        s.begun = true;
        s.score = base_points(s) + s.score;
        emit(EventType::trick_begun, s.valid_id(), base_points(s), 0, false, s.name());
        m.events_.back().switched = s.switched; // ==== trick analyzer ==== GenerateScoringMessages 82DF0B7C reads it
        return true;
    }
    // UpdateActiveScorable 82DA5EF0.
    bool update_active(Scorable& s) {
        const bool began = attempt_beginning(s);
        if (s.settings && scorable_in_range(s.valid_id()) && !s.ended && !held && seq_active.size() < 4) seq_active.push_back(s);
        return began;
    }
    // AnnounceTrickEnding 82DA5F98.
    void announce_ending(Scorable& s) {
        if (!s.settings || !scorable_in_range(s.settings->id)) return;
        if (!s.begun) { s.tap = true; s.score = s.score + base_points(s); }
        s.ended = true;
        emit(EventType::trick_ended, s.valid_id(), s.score, 0, s.tap, s.name());
        if (!held) sequence_add(s);
    }
    // AnnounceTrickCancelled 82DA60F0.
    void announce_cancelled(Scorable& s) {
        if (!s.settings || !scorable_in_range(s.settings->id)) return;
        if (!s.begun) { s.tap = true; s.score = s.score + base_points(s); }
        s.ended = true;
        emit(EventType::trick_cancelled, s.valid_id(), s.score, 0, s.tap, s.name()); // pushed on TricksCancelled (holder +0xCD8)
    }
    // AnnounceTrickConverted 82DA6320.
    void convert(Scorable& from, Scorable& to) {
        from.ended = true; to.begun = true; to.score = to.score + base_points(to);
        emit(EventType::trick_converted, to.valid_id(), to.score, static_cast<float>(from.valid_id()), false, to.name());
    }
    // RewaredAirSequence 82DA6468.
    void reward_air(float scalar) {
        if (!reward_pending) return;
        const float sum = pending + air;
        const float before = seq;
        seq = fma(sum, scalar, seq);
        if (!just_landed && !wiped_out && !ran_out && !went_offboard) { just_landed = true; sketchy = false; clean = false; landed_ok = true; }
        // The HUD backend copies these only when the finished air has just_landed (sub_82773C00): a wipeout or runout
        // during the reward delay leaves the previous flags. tap carries just_landed for the HUD.
        if (just_landed) { m.state_.landing_clean = clean; m.state_.landing_sketchy = sketchy; }
        air_rewarded_now = just_landed && landed_ok; // ==== clean bonus HUD ====
        emit(EventType::air_rewarded, kInvalidId, seq - before, scalar, just_landed);
        m.events_.back().landed_ok = landed_ok; // the output's +0x2686 (cMsgAirCompleted Wipedout = !landed_ok)
        reward_pending = false; reward_frames = 0; air = 0.f; pending = 0.f;
    }
    // Wipeout (CheckSequence 82DA3840..38A0) / ScoreHolder::OffboardRunout 82DA6408: a pending air reward is lost.
    void lose_air_and_reward(bool& flag) {
        if (!reward_pending) return;
        air = 0.f; just_landed = false; pending = 0.f; flag = true; landed_ok = false;
        reward_air(kOne);
    }
    // EndSequence 82DA6538.
    void end_sequence(float adjusted, bool line_active) {
        if (line_active) {
            if (!(line > kZero) && adjusted > kZero) emit(EventType::line_started);
            line = line + adjusted;
        }
        banked = adjusted; seq = 0.f; air = 0.f; pending = 0.f;
        m.state_.finished_sequence_points = static_cast<std::int32_t>(fctidz_low(adjusted));
        m.state_.finished.sequence_types = type_hist;
        m.state_.finished.sequence_grind = grind_hist;
        seq_hist.fill(0); type_hist.fill(0); grind_hist = 0.f;
    }

    // ================================================================ Sequence
    void sequence_reset() { seq_count = seq_tapped = 0; seq_active.clear(); seq_in = seq_completed = seq_begun = false; }
    void sequence_add(const Scorable& s) { // Sequence::AddScorable
        seq_ring[static_cast<std::size_t>(seq_count & 3)] = s;
        ++seq_count;
        if (s.tap) ++seq_tapped;
    }
    const Scorable* most_recent() const {
        if (!seq_active.empty()) return &seq_active.back();
        if (seq_count > 0) return &seq_ring[static_cast<std::size_t>((seq_count - 1) & 3)];
        return nullptr;
    }
    void sequence_end() { // Sequence::End 82DA48B8
        m.state_.finished.sequence_size = seq_count - seq_tapped;
        m.state_.finished.sequence_total = seq_count;
        for (std::size_t i = 0; i < seq_ring.size(); ++i) m.state_.finished.sequence_stored[i] = static_cast<int>(i) < seq_count ? seq_ring[i].valid_id() : kInvalidId;
        sequence_reset();
        seq_completed = true;
    }

    // ================================================================ Nursary
    void reset_analysis() { raw_id = filtered_id = kInvalidId; bits = 0; }
    // ProcessAnimData 82DAC498.
    void process_anim_data() {
        reset_analysis();
        bits = in.anim_bits;
        if (bits & 0x03000000u) raw_id = cat.find(in.anim_name);
        filtered_id = raw_id;
        if (scorable_in_range(raw_id)) {
            const auto* i = info(raw_id);
            const auto* coll = i ? db.find(i->name) : nullptr;
            if (!coll || !enabled(coll->type)) filtered_id = kInvalidId;
        }
        if ((bits & 0x02000000u) && (raw_id == id::gnd_bsgrab || raw_id == id::gnd_dblgrab || raw_id == id::gnd_fsgrab)) {
            filtered_id = kInvalidId; bits &= ~0x02000000u;
        }
    }
    // CheckForHippyFlip 82DAC780: the deck and hips probes straddle an object.
    bool hippy_flip() const {
        if (!in.below_hips.valid) return false;
        const Vec3 deck = sub(in.below_deck.start, in.below_hips.hit), hips = sub(in.below_hips.start, in.below_hips.hit);
        return vdot3(deck, deck) > kHippyProbe && vdot3(hips, hips) > kHippyProbe && kZero > vdot3(deck, hips);
    }

    // ================================================================ TimedArcLengthScorable::Update 82DB0588
    void arc_update(TimedArc& a, bool state, bool eligible, float rate, int id) {
        a.just_entered = a.just_exited = false;
        const Vec3 pos = in.deck_position;
        if (state) {
            const float prev = a.distance;
            if (!a.in_state) { a.just_entered = true; a.distance = 0.f; a.time = 0.f; }
            else if (eligible) {
                const Vec3 d = sub(pos, a.last);
                const float step = a.measure_length ? vlength(d) : vdot3(d, in.board_velocity_direction);
                if (step > kMinArcStep) a.distance = prev + step;
                a.time = kDt + a.time;
            }
            a.last = pos;
            if (eligible) {
                const float now = a.distance_graph->evaluate(a.distance);
                const float before = a.distance_graph->evaluate(prev);
                const float change = now - before;
                const float time_score = a.time_graph->evaluate(a.time);
                const float distance_score = fsel(-change, kZero, change);
                a.score = fma(fma(time_score, kDt, distance_score), rate, a.score);
            }
        } else {
            if (a.in_state) {
                a.just_exited = true;
                if (scorable_in_range(id)) { end_trick_generic(id); seq = seq + a.score; }
            }
            a.score = kZero;
        }
        a.in_state = state;
    }

    // ================================================================ Air collector
    AirGroundData air_ground(const AirGroundData* takeoff) const { // AirGroundData::Set 82DA7A38
        AirGroundData r; r.hips = in.below_hips.start;
        if (in.below_hips.valid) {
            r.above_ground = true;
            const float start_y = r.hips.y, hit_y = in.below_hips.hit.y;
            r.height = start_y - hit_y;
            if (takeoff) { const float ref = takeoff->hips.y > start_y ? start_y : takeoff->hips.y; r.relative_height = ref - hit_y; }
            else r.relative_height = r.height;
            r.grass = (in.below_hips.surface & 0x7Fu) == 10u;
            r.stairs = (in.below_hips.surface & 0xF80u) == 0x400u;
        }
        return r;
    }
    void gap_update(AirGap& g, const AirGroundData& ground, bool gapping, bool can_score) { // AirGapData::Update 82DA7B50
        if (gapping && !g.gapping) { g.current = 0.f; g.gapping = true; g.start = ground.hips; }
        if (g.gapping) {
            Vec3 d = sub(ground.hips, g.start); d.y = 0.f;
            const float distance = vlength(d);
            if (gapping) g.current = distance;
            else {
                if (can_score) { g.accumulated = distance + g.accumulated; ++g.count; if (distance - g.maximum >= 0.f) g.maximum = distance; }
                g.current = 0.f; g.gapping = false;
            }
        }
    }
    float gap_score() const { // CalculateGapScore 82DA88E8: curves +1440 grass, +1280 stairs, +1360 small, +1200 large
        const PointGraph* graphs[4] = {&t.GapGrassScore, &t.GapStairsScore, &t.GapSmallDropScore, &t.GapLargeDropScore};
        float total = 0.f;
        for (std::size_t i = 0; i < 4; ++i) total = graphs[i]->evaluate(gaps[i].accumulated + gaps[i].current) + total;
        return total;
    }
    void air_reset() { // AirCollector::Reset 82DA7DA0
        reset_analysis();
        air_s = Scorable{}; air_first = Scorable{};
        air_trick_count = air_frames = tweaked_grab_count = spin180 = num_flips = 0;
        in_air_scalar = 1.f; recent_scalar = 1.f; recent_set = false;
        from_manual = from_grind = from_stationary = started_switched = started_fakie = false;
        grab_in_air = tweak_in_air = flip_reported = air_locked = false;
        takeoff_deck = in.deck_position; takeoff_altitude = highest = in.deck_position.y; takeoff_normal = global_takeoff_normal;
        horizontal = height_to_peak = total_height_gain = grab_time = 0.f;
        p_horizontal = p_peak = p_gain = p_spin = p_flip = 0.f;
        takeoff_ground = air_ground(nullptr);
        gaps = {};
        player_tracker.reset(in.player); board_tracker.reset(in.board); banked_spin = 0.f; both = true;
        accumulated = {}; initial = {};
    }
    void air_enter() { // AirCollector::Enter 82DA8078
        reward_air(kOne);
        air_reset();
        const Scorable* recent = most_recent();
        const auto recent_type = recent ? type_of(recent->valid_id()) : TrickType::none;
        from_manual = recent && recent->valid_id() != kInvalidId && recent_type == TrickType::manual;
        from_grind = recent && recent->valid_id() != kInvalidId && recent_type == TrickType::grind;
        if (from_manual) in_air_scalar = t.AirFromManualBonusScale * in_air_scalar;
        if (from_grind) in_air_scalar = in_air_scalar * t.AirFromGrindBonusScale;
        const Vec3 up = in.system_up, v = in.damped_com_velocity;
        const float up2 = vdot3(up, up);
        const float projection = vdot3(v, up) / up2;
        const Vec3 tangent{v.x - up.x * projection, v.y - up.y * projection, v.z - up.z * projection};
        const float speed2 = vdot3(tangent, tangent);
        const float threshold = t.AirLaunchMinGroundSpeedForNonStationary;
        from_stationary = threshold * threshold > speed2;
        started_switched = in.switched; started_fakie = in.fakie;
        if (from_stationary) in_air_scalar = t.AirFromStationaryBonusScale * in_air_scalar;
        if (started_switched && started_fakie) started_switched = started_fakie = false;
        if (started_switched) in_air_scalar = in_air_scalar * t.AirFromSwitchBonusScale;
        if (started_fakie) in_air_scalar = t.AirFromFakieBonusScale * in_air_scalar;
        initial.groups = in.entities_under;
    }
    void remember_first() { if (air_s.valid_id() != kInvalidId && air_trick_count == 1) air_first = air_s; }
    void air_start_new_trick(int id, std::uint32_t start_tick, float extra) { // StartNewTrick 82DA92B8
        if (!info(id)) return;
        start_scorable(in.anim_name, id, in_air_scalar, air_s, start_tick, extra);
        if (attempt_beginning(air_s) && !recent_set) { recent_scalar = penalty(id); recent_set = true; }
        if (category(id) == Category::grabs) grab_in_air = true;
        ++air_trick_count;
        remember_first();
    }
    void air_convert(int id) {
        Scorable old = air_s;
        start_scorable(in.anim_name, id, in_air_scalar, air_s, static_cast<std::uint32_t>(tick()), 0.f);
        convert(old, air_s);
        remember_first();
    }
    void air_end_current() { // EndCurrentTrick 82DA9218
        const auto id = air_s.valid_id();
        if (id == kInvalidId) return;
        announce_ending(air_s);
        end_air_trick(id, air_s.score);
        remember_first();
    }
    float air_update_tricks() { // UpdateTricks 82DA93D8
        const auto* next = info(filtered_id);
        if (next && next->type == TrickType::grind) next = nullptr;
        const ScorableId next_id = next ? next->id : kInvalidId;
        if (next_id != air_s.valid_id()) {
            if (next) {
                if (info(next->link0)) air_convert(next->id);
                else {
                    const bool unannounced_grab = !air_s.begun && air_s.valid_id() != kInvalidId && category(air_s.valid_id()) == Category::grabs &&
                                                  next->category == Category::grabs;
                    if (unannounced_grab) {
                        const auto st = air_s.start_tick;
                        ++tweaked_grab_count;
                        air_start_new_trick(next->id, st, tweaked_grab_count > 1 ? t.AdditionalMinTrickTimeForTappedGrabTransitions : 0.f);
                    } else {
                        tweaked_grab_count = 0;
                        air_end_current();
                        air_start_new_trick(next->id, static_cast<std::uint32_t>(tick()), 0.f);
                    }
                }
            } else { air_end_current(); air_s = Scorable{}; }
        }
        if (update_active(air_s) && !recent_set) { recent_scalar = penalty(air_s.valid_id()); recent_set = true; }
        remember_first();
        const auto id = air_s.valid_id();
        if (id == kInvalidId || !air_s.begun) return 0.f;
        if (in.air_locked) return 0.f;
        const auto c = category(id);
        if (c == Category::grabs) {
            grab_time = grab_time + kDt;
            const float rate = t.AirGrabTimeScore.evaluate(grab_time);
            air_s.score = fma(air_s.point_rate, rate * kDt, air_s.score);
        } else if (c == Category::flips && !air_s.had_object) {
            if (hippy_flip()) {
                const float bonus = static_cast<float>(air_s.base()) * t.HippyFlipBonusScale;
                air_s.score = fma(air_s.point_scalar, bonus, air_s.score);
                air_s.had_object = true;
            }
        }
        if (!held) trick = air_s.score + trick;
        return air_s.score;
    }
    // RotationTracker (82DAC880 Update / 82DAC9D0 CalculateRotation, yaw): the new Z projected on the previous Y plane
    // (two unguarded VMX normalisations); a step whose cosine to the previous Z is negative (more than a quarter turn per
    // tick) adds nothing; the signed angle (AngleBetweenVectors) is wrapped into [-pi, pi] and accumulated.
    // Sign (RECOVERED, asm): CalculateRotation calls Math::AngleBetweenVectors(v0 = new projected Z, v1 = last Z,
    // axis = last Y) 8296EC98, which returns acos(v0.v1) when dot(cross(v0, v1), axis) >= 0 and 2pi (821647F0) - acos
    // otherwise; Update wraps that to -acos. So a positive (right-handed) yaw about Y gives a NEGATIVE angle. The
    // magnitude is host atan2 (INFERRED precision: TU3's normalise + XMVectorACos VMX path is not transcribed).
    static Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
    static Vec3 vnormalize(Vec3 v) {
        const auto& o = vmx();
        const float sq = vdot3(v, v);
        float e = flt(o.reciprocal_sqrt_estimate(word(sq)));
        for (int i = 0; i < 2; ++i) e = fma(e * 0.5f, nmsub(sq, e * e, kOne), e);
        return {v.x * e, v.y * e, v.z * e};
    }
    static float calculate_rotation(const Tracker& tr, const Basis& m) {
        const Vec3 axis = tr.last.up, old_ref = tr.last.forward;
        const Vec3 side = vnormalize(cross(axis, m.forward));
        const Vec3 proj = vnormalize(cross(side, axis));
        const float cosine = vdot3(proj, old_ref);
        if (kZero > cosine) return kZero;
        const float sine = vdot3(cross(proj, old_ref), axis); // dot(cross(v0, v1), axis): >= 0 -> +acos (8296EC98)
        const float angle = std::atan2(std::fabs(sine), cosine);
        return sine >= kZero ? angle : -angle;
    }
    static void tracker_update(Tracker& tr, const Basis& m) {
        constexpr float kPi = std::bit_cast<float>(0x40490FDBu), kTau = std::bit_cast<float>(0x40C90FDBu); // 0x82060C44, 0x820B411C
        float d = calculate_rotation(tr, m);
        if (d > kPi) d = d - kTau; else if (d < -kPi) d = d + kTau;
        tr.acc = d + tr.acc;
        tr.last = m;
    }
    // sub_82D2CDC0: orthonormal frame from the reckoning up and the board Z (INFERRED from the Skate 2 port).
    Basis board_on_up() const {
        const Vec3 up = in.system_up;
        const Vec3 right = vnormalize(cross(up, in.board.forward));
        return Basis{right, up, vnormalize(cross(right, up))};
    }
    float spin_angle_degrees() { // UpdateSpinMetric 82DA8BE0, angle part
        const bool valid = air_s.valid_id() != kInvalidId; // before this tick's UpdateTricks
        if (valid) {
            if (both) {
                tracker_update(player_tracker, in.player);
                banked_spin = fma(player_tracker.acc, kDegrees, banked_spin);
                player_tracker.reset(in.player); board_tracker.reset(in.board); both = false;
            } else { board_tracker.reset(in.board); tracker_update(player_tracker, in.player); }
        } else if (both) {
            tracker_update(player_tracker, in.player);
            tracker_update(board_tracker, board_on_up());
        } else {
            tracker_update(player_tracker, in.player);
            banked_spin = fma(player_tracker.acc, kDegrees, banked_spin);
            player_tracker.reset(in.player); board_tracker.reset(in.board); both = true;
        }
        const float board_degrees = board_tracker.acc * kDegrees;
        return both ? banked_spin + board_degrees : fma(player_tracker.acc, kDegrees, banked_spin) + board_degrees;
    }
    float air_update_spin() { // UpdateSpinMetric 82DA8BE0
        const float angle = spin_angle_degrees();
        const float turns = (std::fabs(angle) + t.AirThresholdFor180Spins) * kInv180;
        const int count = fctiwz(turns);
        spin180 = angle >= 0.f ? count : -count;
        const float points = t.AirPlayerSpin.evaluate(std::fabs(static_cast<float>(spin180 * 180)));
        p_spin = (points * in_air_scalar) * recent_scalar;
        if (!held) trick = trick + p_spin;
        m.state_.air_spin_degrees = std::fabs(angle);
        return p_spin;
    }
    float air_update_flip() { // UpdateFlipMetric 82DA8EB8
        if (in.flipping) {
            if (air_s.begun && category(air_s.valid_id()) == Category::grabs) num_flips = in.front_flipping ? 1 : -1;
            flip_reported = true;
        }
        p_flip = ((in_air_scalar * recent_scalar) * t.AirPointsPerFlip) * static_cast<float>(std::abs(num_flips));
        if (!held) trick = p_flip + trick;
        return p_flip;
    }
    float air_update_trajectory() { // UpdateTrajectoryMetrics 82DA8FF8
        const Vec3 d = sub(in.deck_position, takeoff_deck);
        total_height_gain = vdot3(d, takeoff_normal);
        horizontal = vlength(Vec3{d.x, 0.f, d.z});
        if (in.deck_position.y - highest >= 0.f) highest = in.deck_position.y;
        height_to_peak = highest - takeoff_altitude;
        p_horizontal = (t.AirHorizontalTravel.evaluate(horizontal) * recent_scalar) * in_air_scalar;
        p_peak = (t.AirHeightToPeak.evaluate(height_to_peak) * recent_scalar) * in_air_scalar;
        p_gain = (t.AirTotalHeightGain.evaluate(total_height_gain) * recent_scalar) * in_air_scalar;
        if (!held) { trick = trick + p_horizontal; trick = p_peak + trick; }
        return (p_gain + p_horizontal) + p_peak;
    }
    float air_update_gaps() { // UpdateGapDetection 82DA89A0
        const AirGroundData current = air_ground(&takeoff_ground);
        const bool active[4] = {current.grass && !takeoff_ground.grass, current.stairs,
                                current.relative_height > t.GapSmallDropHeight, current.relative_height > t.GapLargeDropHeight};
        for (std::size_t i = 0; i < 4; ++i) gap_update(gaps[i], current, active[i], true);
        return gap_score();
    }
    void air_update() { // Update2_TrickAnalysis 82DA8A70
        air_locked = in.air_locked;
        if (!air_locked) {
            accumulated.groups |= in.entities_under;
            const float trajectory = air_update_trajectory();
            const float spin = air_update_spin() + trajectory;
            const float flip = air_update_flip() + spin;
            const float gap = air_update_gaps();
            if (!held) trick = gap + trick;
            (void)flip;
        }
        air_update_tricks();
        if (air_locked) return;
        if (!tweak_in_air && (std::fabs(in.tweak_x) > t.TweakThreshold || std::fabs(in.tweak_y) > t.TweakThreshold)) tweak_in_air = true;
        ++air_frames;
    }
    void air_exit(bool score) { // AirCollector Exit (vtable slot 4, 82DA8550)
        const AirGroundData landing = air_ground(&takeoff_ground);
        if (score) {
            air_end_current();
            air_s = Scorable{};
            const std::uint8_t crossed = static_cast<std::uint8_t>(accumulated.groups & ~initial.groups & ~in.entities_under);
            float bonus = 1.f;
            static constexpr int order[4] = {1, 0, 2, 3};
            for (int g : order)
                if ((g != 2 || in.score_over_skaters) && (crossed & (1u << g))) {
                    const float scale = t.OverEntityBonusScale[static_cast<std::size_t>(g)];
                    bonus = g == 1 ? scale : scale * bonus;
                }
            p_horizontal *= bonus; p_peak *= bonus; p_gain *= bonus; p_spin *= bonus; p_flip *= bonus;
            end_air_trick(id::air_horizontal_distance, p_horizontal);
            end_air_trick(id::air_height_to_peak, p_peak);
            end_air_trick(id::air_total_height_gain, p_gain);
            end_air_trick(id::air_player_spin, p_spin);
            end_air_trick(id::air_player_flip, p_flip);
            for (int g : order)
                if ((g != 2 || in.score_over_skaters) && (crossed & (1u << g))) {
                    const float points = t.OverEntityPoints[static_cast<std::size_t>(g)];
                    const float reward = ((points * in_air_scalar) * recent_scalar) * bonus;
                    end_air_trick(id::air_metric, reward);
                    emit(EventType::entity_cleared, id::air_metric, reward, static_cast<float>(g));
                }
            for (std::size_t i = 0; i < 4; ++i) gap_update(gaps[i], landing, false, i != 0 || !landing.grass);
            const float g = gap_score();
            if (g > 0.f) emit(EventType::gap, id::air_metric, g);
            end_air_trick(id::air_metric, g);
        } else {
            for (auto& gap : gaps) gap_update(gap, landing, false, false);
            if (air_s.valid_id() != kInvalidId) announce_cancelled(air_s);
        }
        auto& f = m.state_.finished;
        f.air_horizontal = horizontal; f.air_height = height_to_peak; f.air_total_height_gain = total_height_gain;
        f.air_time = static_cast<float>(air_frames) * kDt; f.grab_time = grab_time; f.air_spin_180 = spin180; f.air_body_flips = num_flips;
        for (std::size_t i = 0; i < 4; ++i) f.gaps[i] = gaps[i].accumulated;
        emit(EventType::metrics_finished, kInvalidId, static_cast<float>(MetricKind::air));
        // The pending AirPeriodData (holder +0x12B0..+0x1C57) is replaced by a fresh one (FillAirPeriodData 82DA8360),
        // which also holds the landing flags; its wiped-out byte is the filtered state == wipeout.
        just_landed = sketchy = clean = went_offboard = ran_out = landed_ok = false;
        wiped_out = in.filtered == FilteredState::wipeout;
        reward_pending = true; reward_frames = 2 + std::max(0, in.reward_delay_extra);
    }

    // ================================================================ Grind collector
    void grind_reset() { reset_analysis(); grind_s = Scorable{}; grind_arc.reset(); }
    void grind_end_current() { // EndCurrentTrick 82DA9C88
        const auto id = grind_s.valid_id();
        if (id == kInvalidId) return;
        announce_ending(grind_s);
        end_trick_generic(id); // EndTrickGeneric only: the grind's own base points are not banked
        grind_s = Scorable{};
    }
    void grind_update() { // Update2_TrickAnalysis 82DA9D68
        ScorableId id = in.grind_id;
        if (id != filtered_id && info(filtered_id) && info(filtered_id)->type == TrickType::grind) {
            const auto* coll = db.find(info(filtered_id)->name);
            if (coll && coll->grind_grab) id = filtered_id; // grind grab (scoring_trick byte +0x94)
        }
        if (id != grind_s.valid_id()) {
            grind_end_current(); // the tracker keeps running across grind changes
            if (const auto* i = info(id)) {
                start_scorable(i->name, id, 1.f, grind_s, static_cast<std::uint32_t>(tick()), 0.f);
                attempt_beginning(grind_s);
            }
        }
        update_active(grind_s);
        const bool eligible = grind_s.valid_id() != kInvalidId && grind_s.begun;
        arc_update(grind_arc, true, eligible, grind_s.point_rate, grind_s.valid_id());
        if (!held) trick = trick + grind_arc.score;
    }
    void grind_exit(bool score) { // Exit 82DA9B08
        if (score) {
            m.state_.finished.grind_length = grind_arc.distance;
            grind_hist = grind_arc.distance + grind_hist; // 82DA9B7C
            if (const auto id = grind_s.valid_id(); id != kInvalidId) {
                grind_arc.score = fsel(grind_arc.score, grind_arc.score, kZero);
                arc_update(grind_arc, false, false, 0.f, id);
                announce_ending(grind_s);
            }
            emit(EventType::metrics_finished, kInvalidId, static_cast<float>(MetricKind::grind));
        } else if (grind_s.valid_id() != kInvalidId) announce_cancelled(grind_s);
    }

    // ================================================================ Ground collector
    void ground_reset() { // GroundCollector::Reset 82DAA188
        reset_analysis();
        power_s = manual_s = revert_s = grab_s = Scorable{};
        power_arc.reset(); manual_arc.reset(); grab_arc.reset();
        power_state = 0; prev_anim_revert = 0; recent_anim_revert = 0; manual_revert_count = 0;
        reverting = false; frames_on_ground = 0; ground_total = 0.f;
    }
    void ground_start(int id, Scorable& s, bool use_anim_name) {
        const std::string name = use_anim_name ? in.anim_name : (info(id) ? info(id)->name : std::string());
        start_scorable(name, id, 1.f, s, static_cast<std::uint32_t>(tick()), 0.f);
        attempt_beginning(s);
    }
    void ground_end_powerslide() { // EndCurrentPowerslide 82DAA550
        if (power_state == 0) return;
        announce_ending(power_s);
        power_state = 0;
        m.state_.finished.powerslide_length = power_arc.distance;
        emit(EventType::metrics_finished, kInvalidId, static_cast<float>(MetricKind::powerslide));
    }
    float ground_update_powerslide() { // UpdatePowerslide 82DAA5E8
        const bool active = (bits & 0xC0000000u) != 0 && enabled(TrickType::slide);
        float finished = 0.f;
        if (active) {
            const int pid = (bits & 0x80000000u) == 0 ? 1 : 0;
            if (power_state != pid + 1) { ground_end_powerslide(); ground_start(pid, power_s, false); power_state = pid + 1; }
        } else {
            ground_end_powerslide();
            finished = fsel(power_arc.score - power_s.score, power_arc.score, power_s.score);
            power_arc.score = finished;
            arc_update(power_arc, false, false, 0.f, power_s.valid_id());
            power_s = Scorable{}; power_arc.reset();
        }
        update_active(power_s);
        const bool announced = power_s.valid_id() != kInvalidId && power_s.begun;
        arc_update(power_arc, active, announced, power_s.point_rate, power_s.valid_id());
        if (power_arc.score > 0.f && !held) trick = trick + power_arc.score;
        return fsel(finished - power_arc.score, finished, power_arc.score);
    }
    void ground_end_manual() { // EndCurrentManual 82DAA868
        announce_ending(manual_s);
        m.state_.finished.manual_length = manual_arc.distance;
        emit(EventType::metrics_finished, kInvalidId, static_cast<float>(MetricKind::manual));
    }
    float ground_update_manual() { // UpdateManual 82DAA8E0: no speed condition in TU3
        bool active = (bits & 0x0C000000u) != 0 && enabled(TrickType::manual);
        if (active && in.reverting) { active = false; ++manual_revert_count; }
        else {
            if (!seq_in) manual_revert_count = 0;
            if (active && manual_revert_count > 6) active = false;
        }
        const bool announced = manual_s.valid_id() != kInvalidId && manual_s.begun;
        const bool eligible = active && announced;
        if (!in.manuals_are_connectors && manual_arc.in_state && active && announced && seq_count > 0 && ground_total < 0.0001f &&
            !reverting && (bits & 0x01000000u) == 0)
            active = false;
        arc_update(manual_arc, active, eligible, manual_s.point_rate, manual_s.valid_id());
        const float score = manual_arc.score;
        if (score > 0.f && !held) trick = trick + score;
        if (manual_arc.just_entered) {
            const int mid = static_cast<int>(((~bits >> 27) & 1u) | 2u);
            ground_start(mid, manual_s, false);
        } else if (manual_arc.just_exited) {
            ground_end_manual(); manual_s = Scorable{}; manual_arc.reset();
        }
        update_active(manual_s);
        return score;
    }
    float ground_update_revert() { // UpdateRevert 82DAAC10
        const bool was_none = prev_anim_revert == 0;
        prev_anim_revert = (bits & 0x20000000u) ? 1 : (bits & 0x10000000u) ? 2 : 0;
        if (prev_anim_revert != 0) recent_anim_revert = prev_anim_revert;
        (void)was_none;
        const bool active = in.reverting && enabled(TrickType::revert);
        float score = 0.f;
        if (active && !reverting) {
            ground_start(id::revert_fs + (recent_anim_revert != 1 ? 1 : 0), revert_s, false);
        } else if (!active && reverting) {
            const auto rid = revert_s.valid_id();
            announce_ending(revert_s);
            score = revert_s.score;
            end_trick(rid, score);
            revert_s = Scorable{}; recent_anim_revert = 0;
        }
        reverting = active;
        update_active(revert_s);
        return score;
    }
    void ground_end_grab() { announce_ending(grab_s); }
    float ground_update_grabs() { // UpdateGrabs 82DAAEC8: only coffin
        bool active = (bits & 0x02000000u) != 0 && enabled(TrickType::grab);
        if (active && filtered_id != id::coffin) { active = false; filtered_id = kInvalidId; }
        const bool announced = grab_s.valid_id() != kInvalidId && grab_s.begun;
        if (!in.manuals_are_connectors && grab_arc.in_state && active && announced && seq_count > 0 && ground_total < 0.0001f && !reverting &&
            (bits & 0x01000000u) == 0)
            active = false;
        if (active) {
            const int gid = filtered_id;
            if (!grab_arc.in_state) { if (info(gid)) ground_start(gid, grab_s, true); }
            else if (gid != grab_s.valid_id() && info(gid)) {
                grab_arc.score = fsel(grab_arc.score, grab_arc.score, kZero);
                arc_update(grab_arc, false, false, 0.f, grab_s.valid_id());
                ground_end_grab();
                ground_start(gid, grab_s, true);
            }
        } else if (grab_arc.in_state) {
            ground_end_grab();
            grab_arc.score = fsel(grab_arc.score, grab_arc.score, kZero);
            arc_update(grab_arc, false, false, 0.f, grab_s.valid_id());
            grab_s = Scorable{}; grab_arc.reset();
        }
        update_active(grab_s);
        const bool eligible = active && grab_s.valid_id() != kInvalidId && grab_s.begun;
        arc_update(grab_arc, active, eligible, grab_s.point_rate, grab_s.valid_id());
        if (grab_arc.score > 0.f && !held) trick = trick + grab_arc.score;
        return grab_arc.score;
    }
    void ground_update() { // Update2_TrickAnalysis 82DAA4C0
        ground_total = 0.f;
        const float slide = ground_update_powerslide(); ground_total = slide + ground_total;
        const float revert = ground_update_revert(); ground_total = revert + ground_total;
        const float grab = ground_update_grabs(); ground_total = grab + ground_total;
        const float manual = ground_update_manual(); ground_total = manual + ground_total;
        ++frames_on_ground;
    }
    void ground_exit(bool score) { // Exit 82DAA2D8
        if (!score) {
            if (power_state != 0) announce_cancelled(power_s);
            if (manual_arc.in_state) announce_cancelled(manual_s);
            if (reverting) announce_cancelled(revert_s);
            if (grab_arc.in_state) announce_cancelled(grab_s);
            return;
        }
        if (power_state != 0) {
            ground_end_powerslide();
            power_arc.score = fsel(power_arc.score - power_s.score, power_arc.score, power_s.score);
            arc_update(power_arc, false, false, 0.f, power_s.valid_id());
        }
        if (manual_arc.in_state) {
            ground_end_manual();
            manual_arc.score = fsel(manual_arc.score, manual_arc.score, kZero);
            arc_update(manual_arc, false, false, 0.f, manual_s.valid_id());
        }
        if (reverting) announce_ending(revert_s);
        if (grab_arc.in_state) {
            announce_ending(grab_s);
            grab_arc.score = fsel(grab_arc.score, grab_arc.score, kZero);
            arc_update(grab_arc, false, false, 0.f, grab_s.valid_id());
        }
    }
    bool ground_worthy(bool was_in) const { // IsActivitySequenceWorthy 82DAB2A8
        bool wheels = was_in && in.wheels_in_contact < 3;
        bool frames = was_in && frames_on_ground < 3u;
        if (wheels) {
            if (in.manuals_are_connectors) { if (manual_revert_count > 6) wheels = false; }
            else if (seq_count > 0) { wheels = false; frames = was_in && frames_on_ground < 8u; }
        }
        return ground_total > 0.f || reverting || (was_in && (bits & 0x30000000u) != 0) || (bits & 0x01000000u) != 0 ||
               (grab_s.valid_id() != kInvalidId && grab_s.begun) || power_s.valid_id() != kInvalidId || wheels || frames ||
               (was_in && (in.pumping_acceleration > kPumping || kWallRideUpY > in.deck_up_y));
    }

    // ================================================================ Handplant collector
    void plant_reset() { reset_analysis(); plant_s = Scorable{}; plant_frames = plant_collector_frames = 0; plant_max_height = plant_height_points = 0.f; }
    void plant_end_current() {
        const auto id = plant_s.valid_id();
        if (id == kInvalidId) return;
        announce_ending(plant_s);
        end_trick(id, plant_s.score);
    }
    void plant_update() { // UpdateHandplants 82DABA10 + UpdateHeight 82DAB7D0
        const auto* next = info(filtered_id);
        if (next && next->type != TrickType::handplant) next = nullptr;
        if (next) {
            if (plant_s.valid_id() != next->id) {
                std::uint32_t start = static_cast<std::uint32_t>(tick());
                if (plant_s.valid_id() != kInvalidId) { if (plant_s.begun) plant_end_current(); else start = plant_s.start_tick; }
                start_scorable(in.anim_name, next->id, 1.f, plant_s, start, 0.f);
                attempt_beginning(plant_s);
            }
            ++plant_frames;
        } else if (plant_s.valid_id() != kInvalidId) { plant_end_current(); plant_s = Scorable{}; }
        update_active(plant_s);
        if (plant_s.valid_id() != kInvalidId && plant_s.begun) {
            const float rate = t.HandplantTimeScore.evaluate(static_cast<float>(plant_frames) * kDt);
            const float points = (plant_s.point_rate * rate) * kDt;
            plant_s.score = plant_s.score + points;
            if (!held) trick = plant_s.score + trick;
        }
        ++plant_collector_frames;
        const float hips = in.below_hips.valid ? in.below_hips.start.y - in.below_hips.hit.y : 0.f;
        const float deck = in.below_deck.valid ? in.below_deck.start.y - in.below_deck.hit.y : 0.f;
        const float height = fsel(hips - deck, hips, deck);
        plant_max_height = fsel(plant_max_height - height, plant_max_height, height);
        plant_height_points = t.HandplantHeightScore.evaluate(plant_max_height);
        if (!held) trick = plant_height_points + trick;
    }
    void plant_exit(bool score) { // Exit 82DAB6A8
        if (score) {
            if (plant_s.valid_id() != kInvalidId) plant_end_current();
            end_trick(id::generic_metric, plant_height_points);
            m.state_.finished.handplant_height = plant_max_height;
            m.state_.finished.handplant_time = static_cast<float>(plant_frames) * kDt;
            emit(EventType::metrics_finished, kInvalidId, static_cast<float>(MetricKind::handplant));
        } else if (plant_s.valid_id() != kInvalidId) announce_cancelled(plant_s);
    }

    // ================================================================ Offboard collector (hippy jumps)
    void offboard_reset() { reset_analysis(); hippy_s = Scorable{}; hippy_jumping = false; hippy180 = 0; hippy180_points = 0.f; offboard_frames = 0; }
    bool offboard_worthy() const { return hippy_s.valid_id() != kInvalidId && hippy_s.begun; } // 82DAC1F8
    float hippy_point_scalar() const { // 82DABE98: a fifth unless the system moves faster than 4 m/s across its up
        const Vec3 v = in.damped_com_velocity, u = in.system_up;
        const float along = vdot3(v, u) / vdot3(u, u);
        const Vec3 across{v.x - u.x * along, v.y - u.y * along, v.z - u.z * along};
        return 16.f > vdot3(across, across) ? kHippyStartScalar : kOne;
    }
    void offboard_update() { // UpdateHippyJumps 82DABFB0
        bool active = filtered_id == id::hippyjump && enabled(TrickType::hippyjump);
        if (!active && hippy_jumping && in.physical_state == 503u) active = true;
        if (active) {
            if (hippy_jumping) {
                hippy180 = in.landing_half_turns;
                const float points = t.AirPlayerSpin.evaluate(std::fabs(static_cast<float>(hippy180) * 180.f)) * 0.5f;
                const float change = points - hippy180_points;
                hippy180_points = points;
                if (change > 0.f) hippy_s.score = fma(hippy_s.point_scalar, change, hippy_s.score);
                if (!held) trick = trick + hippy_s.score;
            } else {
                start_scorable(in.anim_name, filtered_id, hippy_point_scalar(), hippy_s, static_cast<std::uint32_t>(tick()), 0.f);
                attempt_beginning(hippy_s);
                hippy180_points = 0.f; hippy180 = 0;
            }
        } else if (hippy_jumping) { announce_cancelled(hippy_s); hippy_s = Scorable{}; }
        hippy_jumping = active;
        if (active && !hippy_s.had_object && hippy_flip()) {
            const float bonus = t.HippyFlipBonusScale * static_cast<float>(hippy_s.base());
            hippy_s.score = fma(hippy_s.point_scalar, bonus, hippy_s.score);
            hippy_s.had_object = true;
        }
        update_active(hippy_s);
        ++offboard_frames;
    }
    void offboard_exit(bool score) { // Exit 82DABD48
        if (!hippy_jumping) return;
        if (score) { const auto hid = hippy_s.valid_id(); announce_ending(hippy_s); end_trick(hid, hippy_s.score); }
        else announce_cancelled(hippy_s);
    }

    // ================================================================ collector dispatch
    bool worthy(bool was_in) const {
        switch (kind) {
        case CollectorState::ground: return ground_worthy(was_in);
        case CollectorState::air: return was_in || air_frames > 5 || (bits & 0x01000000u) != 0; // 82DA98C8
        case CollectorState::grind: case CollectorState::handplant: return true;
        case CollectorState::offboard: return offboard_worthy();
        default: return false;
        }
    }
    void exit_collector(bool score) {
        switch (kind) {
        case CollectorState::ground: ground_exit(score); break;
        case CollectorState::air: air_exit(score); break;
        case CollectorState::grind: grind_exit(score); break;
        case CollectorState::handplant: plant_exit(score); break;
        case CollectorState::offboard: offboard_exit(score); break;
        default: break;
        }
    }
    void enter_collector(CollectorState k) {
        switch (k) {
        case CollectorState::ground: ground_reset(); break;
        case CollectorState::air: air_enter(); break;
        case CollectorState::grind: grind_reset(); break;
        case CollectorState::handplant: plant_reset(); break;
        case CollectorState::offboard: offboard_reset(); break;
        default: reset_analysis(); break;
        }
    }
    CollectorState select_collector() { // CalculateScoreCollectorType 82DA3DD8
        if (in.requested_teleport) return CollectorState::wipeout;
        using F = FilteredState;
        F f = in.filtered;
        if (((f == F::ground && in.wheels_in_contact > 0) || f == F::grind || f == F::offboard) && !has_been_on_ground) has_been_on_ground = true;
        if (!has_been_on_ground && f != F::wipeout) return CollectorState::teleport;
        if (in.physical_state == 600u && (f == F::air || f == F::ground))
            return enabled(TrickType::handplant) ? CollectorState::handplant : CollectorState::invalid;
        const auto anim_category = category(cat.find(in.anim_name)); // GetCurrentScorableCategory 82DA3D58
        if (f == F::air && kind == CollectorState::ground && anim_category == Category::ground) f = F::ground;
        else if (f == F::ground && kind == CollectorState::air && anim_category == Category::flips) f = F::air;
        switch (f) {
        case F::ground: return CollectorState::ground;
        case F::air: return enabled(TrickType::air) ? CollectorState::air : CollectorState::invalid;
        case F::grind: return enabled(TrickType::grind) && !in.grind_scoring_blocked ? CollectorState::grind : CollectorState::invalid;
        case F::wipeout: return CollectorState::wipeout;
        case F::teleport: return CollectorState::teleport;
        case F::offboard: case F::offboard_air: return CollectorState::offboard;
        default: return CollectorState::invalid;
        }
    }
    void manage_collector() { // ManageCurrentCollector 82DA4010
        const auto next = select_collector();
        if (next == kind) {
            if (reset_sequence) { exit_collector(true); enter_collector(next); }
            just_entered_wipeout = false;
            return;
        }
        just_entered_wipeout = next == CollectorState::wipeout;
        // Scoring2 +0x3930 (82DA4090): entering the wipeout collector while the old one was sequence worthy.
        m.state_.hud.wipeout_in_sequence = just_entered_wipeout && worthy(seq_in);
        const bool score = !(next == CollectorState::wipeout || next == CollectorState::teleport || next == CollectorState::offboard);
        exit_collector(score);
        kind = next;
        enter_collector(next);
        if (next == CollectorState::offboard) {
            if (running_out) lose_air_and_reward(ran_out); // ScoreHolder::OffboardRunout 82DA6408
            else if (reward_pending) {
                if (!just_landed) { air = 0.f; pending = 0.f; went_offboard = true; landed_ok = false; }
                reward_air(kOne);
            }
        }
    }
    void update_collector() {
        process_anim_data();
        switch (kind) {
        case CollectorState::ground: ground_update(); break;
        case CollectorState::air: air_update(); break;
        case CollectorState::grind: grind_update(); break;
        case CollectorState::handplant: plant_update(); break;
        case CollectorState::offboard: offboard_update(); break;
        default: break;
        }
    }
    float line_fraction() const { // collector vtable slot 7
        switch (kind) {
        case CollectorState::ground: return ground_total > 0.f ? t.GroundTrickLineCountdown : kOne;
        case CollectorState::air: return t.AirLineCountdown;
        case CollectorState::grind: return t.GrindLineCountdown;
        case CollectorState::handplant: return t.HandplantLineCountdown;
        case CollectorState::offboard: return offboard_worthy() ? t.GroundTrickLineCountdown : t.OffboardLineCountdown;
        default: return kOne;
        }
    }
    float momentum_fraction() const { // collector vtable slot 8
        switch (kind) {
        case CollectorState::ground: return ground_total > 0.f ? t.GroundTrickMomentumCountdown : kOne;
        case CollectorState::air: return t.AirMomentumCountdown;
        case CollectorState::grind: return t.GrindMomentumCountdown;
        case CollectorState::handplant: return t.HandplantMomentumCountdown;
        case CollectorState::offboard: return offboard_worthy() ? t.GroundTrickMomentumCountdown : t.OffboardMomentumCountdown;
        default: return kOne;
        }
    }

    // ================================================================ meters
    // ScoringMeter::Decrement 82DA4C28.
    static bool decrement(Meter& mt, float rate, float fraction, bool prevent_zero) {
        mt.just_zero = false;
        if (mt.points <= kZero) return false;
        const float previous = mt.points;
        mt.points = nmsub(rate * kDt, fraction, previous);
        if (prevent_zero && !(mt.points >= kHoldBelow) && !(previous <= kHoldAbove)) { mt.points = previous; return true; }
        if (!(mt.points > kZero)) { mt.points = kZero; mt.just_zero = true; }
        return false;
    }
    static void stoke(Meter& mt, float points, float maximum) { // inline in CheckSequence
        const float sum = mt.points + points;
        mt.points = fsel(maximum - sum, sum, maximum);
    }

    // ================================================================ CheckForAirSequenceReward 82DA3310 / RewardAirSequence 82DA31F8
    void reward_air_sequence() {
        if (!reward_pending) return;
        bool sw = in.switched, fk = in.fakie;
        if (sw && fk) sw = fk = false;
        const bool grind_now = kind == CollectorState::grind;
        const bool manual_now = kind == CollectorState::ground && manual_arc.in_state;
        float f = kOne;
        if (sw) f = t.AirToSwitchedBonusScale;
        if (fk) f = t.AirToFakieBonusScale * f;
        if (grind_now) f = t.AirToGrindBonusScale * f;
        if (manual_now) f = t.AirToManualBonusScale * f;
        if (sketchy) f = t.AirToSketchyLandingPointScale * f;
        if (clean) f = t.AirToCleanLandingPointScale * f;
        reward_air(f);
    }
    void check_air_reward() {
        if (!reward_pending) return;
        if (in.landing_analyzed) {
            bool c = false, s = false;
            if (in.landing_result == 0) c = true;
            else if (in.landing_result == 1)
                s = !(in.landing_side_speed <= t.MinSideSpeedForSketchyLanding || std::fabs(in.landing_anim_scalar) <= kSketchyAnimScalar);
            clean = c; just_landed = true; landed_ok = true; sketchy = s;
        }
        if (reward_frames == 0) { reward_air_sequence(); return; }
        --reward_frames;
    }

    // ================================================================ CheckSequence 82DA37B0
    void check_sequence() {
        float scale = kOne;
        bool worthy_now;
        if (!just_entered_wipeout && !running_out) worthy_now = worthy(seq_in);
        else {
            if (just_entered_wipeout) { lose_air_and_reward(wiped_out); emit(EventType::bailed, kInvalidId, trick); }
            else lose_air_and_reward(ran_out);
            worthy_now = false;
            scale = t.WipeoutSequencePenalty;
        }
        const bool was_in = seq_in;
        seq_completed = seq_begun = false;
        if (was_in) {
            if (!worthy_now) sequence_end();
            else if (reset_sequence) { sequence_end(); seq_begun = true; seq_start_tick = tick(); }
        } else if (worthy_now) { seq_begun = true; seq_start_tick = tick(); }
        else sequence_reset();
        seq_in = worthy_now;
        if (seq_begun) emit(EventType::sequence_began);
        if (seq_completed) {
            reward_air_sequence();
            const float raw = ((pending + air) + seq);
            if (air_rewarded_now && !just_entered_wipeout && !running_out) { // ==== clean bonus HUD ==== FillPhysOut's sum, pre-bank
                display_hold = true;
                // ==== HUD multiplier ==== the number the HUD shows: Scoring2 +0x24 (82DA42D0..4324), at the multiplier this
                // combo banks at (the bank below may raise it)
                hold_sequence = fctiwz((multiplier_active ? multiplier : kOne) * (((trick + pending) + air) + seq));
                hold_line = fctiwz(line);
            }
            const float points = scale >= kOne ? raw : raw * scale;
            float mult = kOne;
            const float old_multiplier = multiplier;
            if (multiplier_active) {
                mult = multiplier;
                stoke(momentum, points, t.MomentumMeterMaxPoints);
                float tier = kOne;
                if (!(momentum.points < t.MomentumMeterThirdMultiplierPointThreshold)) tier = t.MomentumMeterThirdMultiplier;
                else if (!(momentum.points < t.MomentumMeterSecondMultiplierPointThreshold)) tier = t.MomentumMeterSecondMultiplier;
                else if (!(momentum.points < t.MomentumMeterFirstMultiplierPointThreshold)) tier = t.MomentumMeterFirstMultiplier;
                if (tier > multiplier || points > t.MomentumMeterMinSequenceScore) multiplier = tier;
                if (multiplier > kLineStokeMultiplier) stoke(line_timer, points, t.LineTimerMaxPoints);
            }
            const float adjusted = mult * points;
            const bool line_active = multiplier_active && line_timer.points > kZero;
            end_sequence(adjusted, line_active);
            emit(EventType::sequence_finished, kInvalidId, adjusted, mult, just_entered_wipeout || running_out);
            if (!just_entered_wipeout && !running_out) emit(EventType::metrics_finished, kInvalidId, static_cast<float>(MetricKind::sequence));
            if (multiplier != old_multiplier) emit(EventType::multiplier_changed, kInvalidId, multiplier, old_multiplier);
        } else if (!seq_in) { seq_hist.fill(0); type_hist.fill(0); grind_hist = 0.f; }
    }

    // ================================================================ CheckLine 82DA3B38
    void check_line() {
        if (just_entered_wipeout || running_out || line_timer.just_zero || in.retrieving_board) {
            emit(EventType::line_finished, kInvalidId, line);
            const float old = multiplier;
            line_timer = {}; multiplier = kOne;
            session = line + session; line = 0.f;
            line_hist.fill(0);
            if (old != multiplier) emit(EventType::multiplier_changed, kInvalidId, multiplier, old);
        } else if (line_timer.points / t.LineTimerPointsPerSecond <= kZero) {
            session = session + line; line = 0.f;
            if (!seq_in) line_hist.fill(0);
        }
    }

    // ================================================================ ScoreModule::Reset 82DA3070 / Update 82DA33E0
    void reset() {
        holder_reset();
        air_reset(); grind_reset(); ground_reset(); plant_reset(); offboard_reset();
        line_timer = {}; momentum = {}; multiplier = 1.f;
        reset_analysis();
        raw_id_prev = kInvalidId; kind = CollectorState::teleport; ground_maintains_line = 0;
        just_entered_wipeout = reset_sequence = multiplier_active = has_been_on_ground = false;
        runout_frames = 0; running_out = false;
    }

    void step(const FrameInput& frame) {
        m.events_.clear();
        in = frame;
        if (in.reset) reset(); // ScoreModule::Reset keeps the session score (ScoreHolder::Reset 82DA5C78)
        // runout memory
        if (in.requested_runout) runout_frames = 30; else if (runout_frames != 0) --runout_frames;
        running_out = in.running_out || runout_frames != 0;
        // DigestExternalInput 82DA3C68
        reset_sequence = in.reset_sequence && seq_in;
        multiplier_active = in.multiplier_active;
        // GlobalMetrics takeoff normal (Update step 6)
        global_takeoff_normal = in.on_ground_category ? in.ground_normal : in.on_grind_category ? in.grind_normal : Vec3{0, 1, 0};
        // per-tick holder clears
        held = in.air_locked;
        m.state_.hud = {}; // PhysOut is copied from its default every tick (sub_82DE53F0)
        seq_active.clear();
        trick = 0.f; banked = 0.f; initial_sequence = fctiwz(seq);
        air_rewarded_now = display_hold = false; // ==== clean bonus HUD ====
        manage_collector();
        update_collector();
        check_air_reward();
        // meters
        const bool ground_now = kind == CollectorState::ground;
        bool prevent = false;
        if (seq_in) {
            if (ground_now) prevent = ground_maintains_line < fctidz_low(t.MaxSecondsGroundSequenceMaintainsLine * kUpdateHz);
            else prevent = true;
        }
        const bool line_held = decrement(line_timer, t.LineTimerPointsPerSecond, line_fraction(), prevent);
        ground_maintains_line = line_held && ground_now ? ground_maintains_line + 1u : 0u;
        decrement(momentum, t.MomentumMeterPointsPerSecond, momentum_fraction(), false);
        check_sequence();
        check_line();
        fill_state();
        ++m.tick_;
    }

    void fill_state() { // ScoreHolder::FillPhysOut 82DA6630 / ScoreModule::FillPhysOut 82DA4238
        auto& s = m.state_;
        s.session_score = session; s.line_score = line; s.trick_score = trick;
        s.sequence_score = (air + seq) + pending;
        s.session_points = fctiwz(session); s.line_points_int = fctiwz(line);
        s.points_awarded = fctiwz(banked - seq >= 0.f ? banked : seq) - initial_sequence;
        s.sequence_points = fctiwz(s.sequence_score); s.trick_points = fctiwz(trick);
        // 82DA6630 adds the two 32-bit words (wrapping); a signed int add would be UB past INT32_MAX
        s.hud_points = static_cast<int>(static_cast<std::uint32_t>(s.sequence_points) + static_cast<std::uint32_t>(s.trick_points));
        s.hud_sequence_score = static_cast<float>(s.hud_points);
        s.display_sequence_points = display_hold ? hold_sequence : s.hud_points;  // ==== clean bonus HUD ====
        s.display_line_points = display_hold ? hold_line : s.line_points_int;
        const float mult = multiplier_active ? multiplier : kOne;
        const int multiplied = fctiwz(mult * (((trick + pending) + air) + seq));
        s.pre_multiplied_hud_score = static_cast<float>(multiplied);
        // ==== HUD multiplier (2026-12-04) ==== the trick HUD's active number is Scoring2 +0x24, the combo times the multiplier
        // in play (RECOVERED: PhysOutModule_Hud::Update 82775750 copies +0x24 to TricksBackEnd +0x90, which GetGeneralInfo
        // 825C2D90 hands the movie as [0] / [1]), not the plain hud_points: at x2 / x3 the number on screen is two / three
        // times the points and the bank adds that same number to the line. Equal to hud_points when the multiplier is off.
        s.display_sequence_points = display_hold ? hold_sequence : multiplied;  // ==== clean bonus HUD ====
        s.display_line_points = display_hold ? hold_line : s.line_points_int;
        s.multiplier = multiplier;
        s.line_points = line_timer.points; s.line_seconds = line_timer.points / t.LineTimerPointsPerSecond;
        s.momentum_points = momentum.points; s.momentum_seconds = momentum.points / t.MomentumMeterPointsPerSecond;
        s.in_sequence = seq_in; s.running_out = running_out;
        s.trick_count = seq_count; s.tapped_trick_count = seq_tapped;
        s.collector = kind;
        const Scorable* cur = kind == CollectorState::air ? &air_s : kind == CollectorState::grind ? &grind_s
                            : kind == CollectorState::handplant ? &plant_s : kind == CollectorState::offboard ? &hippy_s : nullptr;
        s.current_trick = cur ? cur->valid_id() : kInvalidId;
        s.current_trick_announced = cur && cur->begun;
        s.active_trick = seq_active.empty() ? kInvalidId : seq_active.back().valid_id();
        s.active_trick_announced = !seq_active.empty() && seq_active.back().begun;
        s.spin_180_count = kind == CollectorState::air ? spin180 : 0;
        s.manualing = kind == CollectorState::ground && manual_arc.in_state;
        s.nose_manual = s.manualing && manual_s.valid_id() == id::manual_nose;
        s.manual_length = s.manualing ? manual_arc.distance : 0.f; s.manual_time = s.manualing ? manual_arc.time : 0.f;
        const bool ground_fill = kind == CollectorState::ground; // GroundCollector::FillPhysOut 82DAB5E8 (+0x3C / +0x44)
        s.ground_manual_distance = ground_fill ? manual_arc.distance : 0.f;
        s.ground_powerslide_distance = ground_fill ? power_arc.distance : 0.f;
        s.grinding = kind == CollectorState::grind; s.grind_length = s.grinding ? grind_arc.distance : 0.f;
        if (kind != CollectorState::air) s.air_spin_degrees = 0.f;
        // The Scoring2 fields the HUD's trick-name feed reads (PhysOutModule_Hud::Update 82775328).
        auto& h = s.hud;
        h.air_filled = kind == CollectorState::air;   // AirCollector::FillPhysOut 82DA9A18: +0x392C = 1
        if (h.air_filled) { h.air_spin_180 = spin180; h.air_body_flips = num_flips; } // FillAirPeriodData: +0x3018 / +0x301C
        h.hippy_jumping = kind == CollectorState::offboard && hippy_jumping;    // UpdateHippyJumps 82DAC170: +0x393C = 1
        h.hippy_spin_180 = h.hippy_jumping ? hippy180 : 0;                       // 82DAC088: +0xD4 (0 on the starting tick)
        h.sequence_begun = seq_begun; h.sequence_completed = seq_completed;      // Sequence::FillPhysOut 82DA4AA8 / 82DA4A94
        h.just_entered_wipeout = just_entered_wipeout;                           // ScoreModule::FillPhysOut 82DA43C4
    }
};

ScoreModule::ScoreModule(const ScorableCatalog& catalog, const TrickDatabase& db, const ScoringTuning& tuning)
    : impl_(std::make_unique<ModuleImpl>(*this, catalog, db, tuning)) {}
ScoreModule::~ScoreModule() = default;
void ScoreModule::reset() { impl_->reset(); impl_->session = 0.f; tick_ = 0; events_.clear(); state_ = {}; }
void ScoreModule::step(const FrameInput& in) { impl_->step(in); }

} // namespace skate3::scoring
