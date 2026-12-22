// Rule tests of the TU3 ScoreModule port (research/SCORING_1TO1.md) on a small synthetic scorable table / trick database
// and ScoringTuning::provisional_for_tests(). They check TU3's rules and arithmetic order, not retail point values
// (tests/scoring_retail_tests.cpp does that on the user's own data).
#include "skate3/scoring.hpp"

#include <bit>
#include <cmath>
#include <cstdio>

using namespace skate3::scoring;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

static ScorableCatalog make_catalog() {
    ScorableCatalog c;
    // A subset of gScorableInfo with its real ids, categories and trick types.
    const ScorableInfo rows[] = {
        {0, -1, -1, Category::ground, TrickType::slide, "fspowerslide"}, {1, -1, -1, Category::ground, TrickType::slide, "bspowerslide"},
        {2, -1, -1, Category::ground, TrickType::manual, "nosemanual"}, {3, -1, -1, Category::ground, TrickType::manual, "tailmanual"},
        {4, -1, -1, Category::ground, TrickType::revert, "fsrevert"}, {5, -1, -1, Category::ground, TrickType::revert, "bsrevert"},
        {7, -1, -1, Category::grinds, TrickType::grind, "bs_50_50"},
        {95, -1, -1, Category::flips, TrickType::flip, "inwardheelflip"}, {96, -1, -1, Category::flips, TrickType::flip, "kickflip"},
        {97, 96, 96, Category::flips, TrickType::flip, "kickflip2"},
        {128, -1, -1, Category::air, TrickType::air, "ollie"},
        {129, -1, -1, Category::metric, TrickType::none, "air_horizontal_distance"}, {130, -1, -1, Category::metric, TrickType::none, "air_height_to_peak"},
        {131, -1, -1, Category::metric, TrickType::none, "air_total_height_gain"}, {132, -1, -1, Category::metric, TrickType::none, "air_player_spin"},
        {133, -1, -1, Category::metric, TrickType::none, "air_player_flip"}, {237, -1, -1, Category::metric, TrickType::none, "air_metric"},
        {252, -1, -1, Category::grabs, TrickType::grab, "superman"}, {253, -1, -1, Category::metric, TrickType::none, "generic_metric"},
        {254, -1, -1, Category::grabs, TrickType::grab, "nosegrab_airwalk"},
    };
    for (const auto& r : rows) c.set(r);
    return c;
}
static TrickDatabase make_db() {
    TrickDatabase db;
    auto add = [&](const char* n, ScorableId id, int base, float min, TrickType ty) { TrickSettings s; s.name = n; s.id = id; s.base_score = base; s.min_trick_time = min; s.type = ty; db.add(s); };
    add("kickflip", 96, 100, 0.2f, TrickType::flip); add("inwardheelflip", 95, 100, 0.2f, TrickType::flip);
    add("kickflip2", 97, 150, 0.0f, TrickType::flip);
    add("superman", 252, 50, 0.1f, TrickType::grab); add("nosegrab_airwalk", 254, 50, 0.1f, TrickType::grab);
    add("bs_50_50", 7, 80, 0.1f, TrickType::grind); add("tailmanual", 3, 20, 0.0f, TrickType::manual); add("nosemanual", 2, 20, 0.0f, TrickType::manual);
    return db;
}

struct Run {
    ScorableCatalog cat = make_catalog();
    TrickDatabase db = make_db();
    ScoringTuning t = [] { auto tu = ScoringTuning::provisional_for_tests(); tu.AirToCleanLandingPointScale = 1.1f; tu.AirToSketchyLandingPointScale = 0.9f; return tu; }();
    ScoreModule m{cat, db, t};
    std::vector<ScoreEvent> log;
    void ticks(int n, const FrameInput& f) { for (int i = 0; i < n; ++i) { m.step(f); log.insert(log.end(), m.events().begin(), m.events().end()); } }
    std::vector<float> values(EventType ty) const { std::vector<float> v; for (auto& e : log) if (e.type == ty) v.push_back(e.value); return v; }
    int count(EventType ty) const { int c = 0; for (auto& e : log) if (e.type == ty) ++c; return c; }
};

static FrameInput ground(float speed = 6.f) { FrameInput f; f.filtered = FilteredState::ground; f.damped_com_velocity = {0, 0, speed}; f.board_velocity_direction = {0, 0, 1}; return f; }
static FrameInput air(const char* trick = nullptr, float speed = 6.f) {
    FrameInput f = ground(speed); f.filtered = FilteredState::air; f.physical_state = 200;
    if (trick) { f.anim_name = trick; f.anim_bits = 0x01000000u; }
    return f;
}
static FrameInput landing(std::uint32_t result) { FrameInput f = ground(); f.landing_analyzed = true; f.landing_result = result; f.landing_side_speed = 1.f; f.landing_anim_scalar = 1.f; return f; }
// takeoff -> 40 air ticks -> landing analysed this tick -> 30 rolling ticks
static void flip(Run& r, const char* trick = "kickflip", std::uint32_t land = 2) { r.ticks(5, ground()); r.ticks(40, air(trick)); r.ticks(1, landing(land)); r.ticks(30, ground()); }

int main() {
    { // PointGraphEval::Evaluate 82481E10: ordered clamps, knots start the next segment, fused interpolation
        PointGraph g; for (int i = 0; i < 8; ++i) { g.x[i] = static_cast<float>(i); g.y[i] = 10.f * static_cast<float>(i) + 0.1f; }
        CHECK(g.evaluate(-1.f) == g.y[0]); CHECK(g.evaluate(7.f) == g.y[7]); CHECK(g.evaluate(1e9f) == g.y[7]);
        CHECK(g.evaluate(2.f) == g.y[2]);
        const float v = 2.3333333f, slope = (g.y[3] - g.y[2]) / (g.x[3] - g.x[2]);
        CHECK(std::bit_cast<std::uint32_t>(g.evaluate(v)) == std::bit_cast<std::uint32_t>(std::fmaf(slope, v - g.x[2], g.y[2])));
        CHECK(g.evaluate(std::nanf("")) == g.y[7]); // unordered compare falls through to the upper clamp
    }
    { // nothing scores until the skater has been on the ground (CalculateScoreCollectorType: Teleport collector)
        Run r; r.ticks(40, air("kickflip"));
        CHECK(r.count(EventType::trick_begun) == 0); CHECK(r.m.state().collector == CollectorState::teleport);
    }
    { // a flip is begun once, ended once, banked once (neutral landing: no clean / sketchy factor)
        Run r; flip(r);
        CHECK(r.count(EventType::trick_begun) == 1); CHECK(r.count(EventType::trick_ended) == 1);
        CHECK(r.count(EventType::sequence_began) == 1); CHECK(r.count(EventType::sequence_finished) == 1);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 100.f);
    }
    { // clean landing (CalcLandingQuality result 0): x AirToCleanLandingPointScale, fused into the sequence (82DA6468)
        Run r; flip(r, "kickflip", 0);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == std::fmaf(100.f, 1.1f, 0.f));
        CHECK(r.m.state().landing_clean);
    }
    { // sketchy landing needs result 1, side speed > MinSideSpeedForSketchyLanding and |anim scalar| > 0.5
        Run r; flip(r, "kickflip", 1);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == std::fmaf(100.f, 0.9f, 0.f));
    }
    { // tap trick: ended before MinTrickTime (0.2 s = 12 ticks) -> base * TapTrickPointScalar
        Run r; r.ticks(5, ground()); r.ticks(3, air("kickflip")); r.ticks(40, air()); r.ticks(1, landing(2)); r.ticks(30, ground());
        bool tap = false; for (auto& e : r.log) if (e.type == EventType::trick_ended) { tap = e.tap; CHECK(e.value == 50.f); }
        CHECK(tap);
    }
    { // repetition: the line history halves the second kickflip (test curve 1 -> 0.8); a different flip is not penalised
        Run r; flip(r); flip(r); flip(r, "inwardheelflip");
        std::vector<float> ends; for (auto& e : r.log) if (e.type == EventType::trick_ended) ends.push_back(e.value);
        CHECK(ends.size() == 3 && ends[0] == 100.f && ends[1] == 80.f && ends[2] == 100.f);
    }
    { // a trick with a convert-from link (gScorableInfo +4) converts the current scorable: its points are replaced
        Run r; r.ticks(5, ground()); r.ticks(20, air("kickflip")); r.ticks(20, air("kickflip2")); r.ticks(1, landing(2)); r.ticks(30, ground());
        CHECK(r.count(EventType::trick_converted) == 1);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 150.f);
    }
    { // multiplier: the finishing sequence gets the multiplier from before its own stoke; tiers rise afterwards
        Run r; flip(r);
        CHECK(r.m.state().multiplier == 1.5f); // 100 momentum >= first threshold 100 (test tuning)
        auto mults = [&] { std::vector<float> v; for (auto& e : r.log) if (e.type == EventType::sequence_finished) v.push_back(e.value2); return v; };
        CHECK(mults().front() == 1.f);
        for (int i = 0; i < 6; ++i) flip(r, i % 2 ? "kickflip" : "inwardheelflip");
        CHECK(r.m.state().multiplier >= 2.f && r.m.state().multiplier <= 3.f);
        CHECK(mults()[1] == 1.5f);
    }
    { // bail: the sequence is scaled by WipeoutSequencePenalty (0), the line ends into the session, multiplier back to 1
        Run r; flip(r); r.ticks(5, ground()); r.ticks(40, air("inwardheelflip"));
        FrameInput w; w.filtered = FilteredState::wipeout; w.physical_state = 300; r.ticks(10, w);
        CHECK(r.count(EventType::bailed) == 1);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 2 && b[1] == 0.f);
        CHECK(r.m.state().multiplier == 1.f && r.m.state().line_score == 0.f && r.m.state().session_score == 100.f);
    }
    { // what the challenge scripts read of an ended sequence: its tricks and their types (82DA6538), landed or bailed
        Run r; r.ticks(5, ground()); r.ticks(20, air("kickflip")); r.ticks(20, air("inwardheelflip")); r.ticks(1, landing(2)); r.ticks(30, ground());
        const auto& done = r.m.state().finished;
        CHECK(done.sequence_total == 2 && done.sequence_types[static_cast<int>(TrickType::flip)] == 2 && done.sequence_types[static_cast<int>(TrickType::grab)] == 0);
        flip(r);
        CHECK(done.sequence_total == 1 && done.sequence_types[static_cast<int>(TrickType::flip)] == 1); // the next one starts at zero
    }
    { // manual: no speed gate in TU3 (UpdateManual 82DAA8E0), only the tracker banks (the manual's base never does)
        Run slow, fast;
        for (Run* r : {&slow, &fast}) {
            r->ticks(5, ground());
            FrameInput m = ground(r == &slow ? 0.5f : 5.f); m.anim_bits = 0x04000000u; // tail manual
            for (int i = 0; i < 60; ++i) { m.deck_position.z = static_cast<float>(i) * (r == &slow ? 0.01f : 0.1f); r->ticks(1, m); }
            r->ticks(30, ground());
        }
        const auto bs = slow.values(EventType::sequence_finished), bf = fast.values(EventType::sequence_finished);
        CHECK(bs.size() == 1 && bs[0] > 0.f);           // slow manual scores (time curve)
        CHECK(bf.size() == 1 && bf[0] > bs[0]);         // distance adds points
        for (auto& e : slow.log) if (e.type == EventType::trick_ended) CHECK(e.name == "tailmanual");
    }
    { // ground grabs: only coffin (id 60) scores; other grab bits on the ground are ignored
        Run r; r.ticks(5, ground()); FrameInput g = ground(); g.anim_name = "superman"; g.anim_bits = 0x02000000u; r.ticks(30, g); r.ticks(30, ground());
        CHECK(r.count(EventType::trick_begun) == 0);
    }
    { // air: a grind-type id is ignored by the air collector; grab hold points accrue on AirGrabTimeScore
        Run r; r.ticks(5, ground()); FrameInput a = air(); a.anim_name = "superman"; a.anim_bits = 0x02000000u;
        r.ticks(40, a); r.ticks(1, landing(2)); r.ticks(30, ground());
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] > 50.f); // base 50 plus hold points
    }
    { // spin: with no trick the board yaw counts (82DA8BE0); 150 deg with a 40 deg allowance counts as a 180, 130 does not.
      // Sign: TU3's AngleBetweenVectors 8296EC98 makes a positive (right-handed) yaw about Y a NEGATIVE count.
        auto spin = [](float total_deg) {
            Run r; r.ticks(5, ground());
            for (int i = 1; i <= 30; ++i) {
                FrameInput f = air(); const float a = total_deg * static_cast<float>(i) / 30.f * 0.017453292f;
                f.board.forward = {std::sin(a), 0.f, std::cos(a)}; f.board.right = {std::cos(a), 0.f, -std::sin(a)};
                r.ticks(1, f);
            }
            return r.m.state().spin_180_count;
        };
        CHECK(spin(150.f) == -1); CHECK(spin(130.f) == 0); CHECK(spin(-150.f) == 1);
    }
    { // HUD feed (PhysOutModule_Hud::Update 82775328 reads): +0x392C / +0x3018 / +0x301C only on air-collector ticks.
      // A body flip during an announced grab is -1 (back) / +1 (front) (UpdateFlipMetric 82DA8EB8).
        Run r; r.ticks(5, ground());
        CHECK(!r.m.state().hud.air_filled);
        FrameInput a = air("superman"); a.anim_bits = 0x02000000u; a.flipping = true; a.front_flipping = false;
        r.ticks(20, a);
        CHECK(r.m.state().hud.air_filled && r.m.state().hud.air_body_flips == -1 && r.m.state().hud.air_spin_180 == 0);
        a.front_flipping = true; r.ticks(1, a);
        CHECK(r.m.state().hud.air_body_flips == 1);
        r.ticks(1, landing(2));
        CHECK(!r.m.state().hud.air_filled && r.m.state().hud.air_body_flips == 0); // Scoring2 starts from its default copy
        CHECK(r.m.state().finished.air_body_flips == 1);
    }
    { // a cancelled scorable reaches TricksCancelled (AnnounceTrickCancelled 82DA60F0): the air collector exits unscored
      // into the wipeout collector (82DA8550), and Scoring2 +0x3930 marks a wipeout entered from a sequence-worthy air.
        Run r; r.ticks(5, ground());
        r.ticks(20, air("kickflip"));
        FrameInput w = air(); w.filtered = FilteredState::wipeout; r.ticks(1, w);
        CHECK(r.count(EventType::trick_cancelled) == 1);
        CHECK(r.m.state().hud.wipeout_in_sequence && r.m.state().hud.just_entered_wipeout);
    }
    { // frame-rate independence: same gameplay timeline at different render rates -> identical result
        float results[6]; int idx = 0;
        for (double fps : {30.0, 60.0, 120.0, 144.0, 240.0, 333.0}) {
            Run r; FixedStepper clock;
            const double total = 8.0, dt = 1.0 / fps;
            for (double tt = 0; tt < total; tt += dt) {
                for (int n = clock.advance(dt); n > 0; --n) {
                    const auto tick = clock.ticks() - n;
                    const int phase = static_cast<int>(tick % 120);
                    r.ticks(1, phase < 10 ? ground() : phase < 60 ? air(phase < 40 ? "kickflip" : nullptr) : phase == 60 ? landing(0) : ground());
                }
            }
            results[idx++] = r.m.state().session_score + r.m.state().line_score;
        }
        for (int i = 1; i < 6; ++i) CHECK(results[i] == results[0]);
    }
    std::printf(failures ? "scoring tests: %d failure(s)\n" : "scoring tests: all passed\n", failures);
    return failures ? 1 : 0;
}
