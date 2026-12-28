// TU3-derived scoring scenarios on the user's own game data: the db.big vault (tuning, scoring_trick collections) and
// the TU3 image's static scorable table (tools/prepare_tu3.py). Expected values are worked out by hand from the TU3
// listing (research/SCORING_1TO1.md cites each function) and the vault values, not from this port.
// Usage: skate3_scoring_retail_tests <data/big/db.big> <private/menu/tu3-mapped.bin>
#include "../tools/deck_viewer/scoring_retail.hpp"

#include <cmath>
#include <cstdio>

using namespace skate3;
using namespace skate3::scoring;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++failures; } } while (0)

struct Run {
    ScoreModule m; std::vector<ScoreEvent> log;
    explicit Run(const viewer::RetailScoring& rs) : m(rs.catalog, rs.tricks, rs.tuning) {}
    void ticks(int n, const FrameInput& f) { for (int i = 0; i < n; ++i) { m.step(f); log.insert(log.end(), m.events().begin(), m.events().end()); } }
    std::vector<float> values(EventType ty) const { std::vector<float> v; for (auto& e : log) if (e.type == ty) v.push_back(e.value); return v; }
    std::vector<float> values2(EventType ty) const { std::vector<float> v; for (auto& e : log) if (e.type == ty) v.push_back(e.value2); return v; }
};
static FrameInput ground(float speed = 6.f) { FrameInput f; f.filtered = FilteredState::ground; f.damped_com_velocity = {0, 0, speed}; f.board_velocity_direction = {0, 0, 1}; return f; }
static FrameInput air(const char* trick = nullptr, float speed = 6.f) {
    FrameInput f = ground(speed); f.filtered = FilteredState::air; f.physical_state = 200;
    if (trick) { f.anim_name = trick; f.anim_bits = 0x01000000u; }
    return f;
}
static FrameInput landing(std::uint32_t result, float speed = 6.f) {
    FrameInput f = ground(speed); f.landing_analyzed = true; f.landing_result = result; f.landing_side_speed = 1.f; f.landing_anim_scalar = 1.f; return f;
}
static void flip(Run& r, const char* trick, std::uint32_t land, float speed = 6.f) {
    r.ticks(5, ground(speed)); r.ticks(40, air(trick, speed)); r.ticks(1, landing(land, speed)); r.ticks(30, ground(speed));
}
// A no-trick air whose board yaws `degrees` over 40 ticks (the board counts while no trick is valid, 82DA8BE0).
static void spin(Run& r, float degrees, std::uint32_t land) {
    r.ticks(5, ground());
    for (int i = 1; i <= 40; ++i) {
        FrameInput f = air(); const float a = degrees * static_cast<float>(i) / 40.f * 0.017453292f;
        f.board.forward = {std::sin(a), 0.f, std::cos(a)}; f.board.right = {std::cos(a), 0.f, -std::sin(a)};
        r.ticks(1, f);
    }
    FrameInput l = landing(land); const float a = degrees * 0.017453292f;
    l.board.forward = {std::sin(a), 0.f, std::cos(a)}; l.board.right = {std::cos(a), 0.f, -std::sin(a)};
    r.ticks(1, l);
    for (int i = 0; i < 30; ++i) { FrameInput g = ground(); g.board = l.board; r.ticks(1, g); }
}

int main(int argc, char** argv) {
    const char* db = argc > 1 ? argv[1] : "../skate 3 data/game/data/big/db.big";
    const char* image = argc > 2 ? argv[2] : "private/menu/tu3-mapped.bin";
    viewer::RetailScoring rs;
    try { viewer::load_retail_scoring(db, image, rs); }
    catch (const std::exception& e) { std::printf("cannot load %s: %s\n", db, e.what()); return 2; }
    std::printf("tricks %zu, scorables %d, tuning %s\n", rs.trick_count, rs.catalog.count(), rs.tuning_ok ? "ok" : "MISSING");
    CHECK(rs.ready());
    if (!rs.ready()) return 1;
    const auto& t = rs.tuning;

    // Vault values at TU3's layout offsets (scoring2_general / scoring2_states; research/SCORING_1TO1.md).
    CHECK(t.MomentumMeterFirstMultiplier == 1.5f && t.MomentumMeterSecondMultiplier == 2.f && t.MomentumMeterThirdMultiplier == 3.f);
    CHECK(t.MomentumMeterFirstMultiplierPointThreshold == 50.f && t.MomentumMeterSecondMultiplierPointThreshold == 450.f &&
          t.MomentumMeterThirdMultiplierPointThreshold == 800.f);
    CHECK(t.MomentumMeterMaxPoints == 801.f && t.MomentumMeterPointsPerSecond == 100.f && t.MomentumMeterMinSequenceScore == 799.f);
    CHECK(t.LineTimerPointsPerSecond == 50.f && t.LineTimerMaxPoints == 400.f && t.MaxSecondsGroundSequenceMaintainsLine == 5.f);
    CHECK(t.TapTrickPointScalar == 0.3f && t.WipeoutSequencePenalty == 0.f && t.AirThresholdFor180Spins == 80.f && t.AirPointsPerFlip == 300.f);
    CHECK(t.AirToCleanLandingPointScale == 1.1f && t.AirToSketchyLandingPointScale == 0.9f && t.AirToGrindBonusScale == 1.1f);
    CHECK(t.AirFromStationaryBonusScale == 0.2f && t.AirLaunchMinGroundSpeedForNonStationary == 4.f && t.HippyFlipBonusScale == 4.f);
    CHECK(t.DuplicateTrickPenalty.evaluate(1.f) == 0.5f && t.DuplicateTrickPenalty.evaluate(4.f) == 0.06125f && t.DuplicateTrickPenalty.evaluate(100.f) == 0.06125f);
    CHECK(t.AirPlayerSpin.evaluate(360.f) == 360.f && t.AirPlayerSpin.evaluate(720.f) == 720.f);
    CHECK(t.OverEntityPoints[1] == 500.f && t.OverEntityBonusScale[1] == 1.5f && t.OverEntityBonusScale[0] == 1.15f);
    // gScorableInfo from the TU3 image.
    const auto* kick = rs.catalog.info(96);
    CHECK(kick && kick->name == "kickflip" && kick->category == Category::flips && kick->type == TrickType::flip);
    CHECK(rs.catalog.info(97) && rs.catalog.info(97)->link0 == 96);
    CHECK(rs.catalog.info(132) && rs.catalog.info(132)->category == Category::metric);
    CHECK(rs.catalog.find("kickflip") == 96 && rs.catalog.find("tailmanual") == 3);
    CHECK(rs.catalog.find("KICKFLIP") == 96); // the graph skater publishes base-38 FastString names (upper case)
    const auto* kf = rs.tricks.find("kickflip");
    CHECK(kf && kf->id == 96 && kf->base_score == 100);
    if (!kf) return 1;
    std::printf("kickflip MinTrickTime %.3f, tailmanual base %d\n", kf->min_trick_time, rs.tricks.find("tailmanual") ? rs.tricks.find("tailmanual")->base_score : -1);
    CHECK(kf->min_trick_time < 0.6f); // held 40 ticks below: announced, not a tap

    { // clean kickflip: base 100 x AirToCleanLandingPointScale 1.1 (82DA31F8, fused in 82DA6468) at x1; the meter then
      // holds 110 >= 50 -> x1.5 and the line timer is stoked because 1.5 > 1.01 (CheckSequence 82DA37B0)
        Run r(rs); flip(r, "kickflip", 0);
        bool authored_group_reported = false;
        for (const auto& event : r.log) {
            if (event.type == EventType::trick_ended && !event.tap && event.name == "kickflip")
                authored_group_reported = rs.trick_groups.of(event.name).contains("multi_trick");
        }
        CHECK(authored_group_reported); // photo_univ_05 queries this ancestor group via 82C668F0
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 110.f);
        CHECK(r.m.state().multiplier == 1.5f && r.m.state().line_score == 110.f);
        // the same kickflip again in the line: DuplicateTrickPenalty(1) = 0.5 -> 50 x 1.1 = 55, banked at x1.5 = 82.5
        flip(r, "kickflip", 0);
        const auto b2 = r.values(EventType::sequence_finished);
        CHECK(b2.size() == 2 && b2[1] == 82.5f && r.values2(EventType::sequence_finished)[1] == 1.5f);
        CHECK(r.m.state().line_score == 192.5f);
        std::printf("kickflip x2: %.2f then %.2f at x%.2f, line %.2f\n", b[0], b2.size() > 1 ? b2[1] : 0.f, r.m.state().multiplier, r.m.state().line_score);
    }
    { // EndSequence 82DA6538 hands on how many tricks of each type the sequence had (Trick.GetNumTrickType: a contest's grab round)
        const ScorableInfo* grab = nullptr;
        for (int id = 0; id < rs.catalog.count() && !grab; ++id)
            if (const auto* info = rs.catalog.info(id); info && info->category == Category::grabs && info->type == TrickType::grab)
                if (const auto* tuned = rs.tricks.find(info->name); tuned && tuned->min_trick_time < 0.6f) grab = info;
        CHECK(grab != nullptr);
        const auto type = [](const Run& r, TrickType ty) { return static_cast<int>(r.m.state().finished.sequence_types[static_cast<std::size_t>(ty)]); };
        Run r(rs);
        if (grab) flip(r, grab->name.c_str(), 0);
        CHECK(type(r, TrickType::grab) == 1 && type(r, TrickType::flip) == 0);
        flip(r, "kickflip", 0);
        CHECK(type(r, TrickType::grab) == 0 && type(r, TrickType::flip) == 1 && type(r, TrickType::grind) == 0);
    }
    { // The ordinary Thrasher bank objective accepts a plain nollie through ground_tricks -> multi_trick.
        Run r(rs); flip(r, "nollie", 0);
        bool bank_trick = false;
        for (const auto& event : r.log) {
            if (event.type == EventType::trick_ended && !event.tap && event.name == "nollie") {
                const auto& groups = rs.trick_groups.of(event.name);
                bank_trick = groups.contains("nollies") && groups.contains("multi_trick");
            }
        }
        CHECK(bank_trick);
        const auto& finger_flip = rs.trick_groups.of("tailgrab_fingerflip"); // ("fingerflips" lists only the tricks' parent record)
        CHECK(finger_flip.contains("finger_flips") && finger_flip.contains("air_tricks") && !finger_flip.contains("fingerflips"));
    }
    { // stationary takeoff (COM speed across up below 4 m/s): x AirFromStationaryBonusScale 0.2 -> 20, clean -> 22
        Run r(rs); flip(r, "kickflip", 0, 1.f);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 22.f);
    }
    { // sketchy landing (result 1, side speed 1 > 0.5, |anim scalar| 1 > 0.5): x 0.9 -> 90
        Run r(rs); flip(r, "kickflip", 1);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 90.f);
    }
    { // neutral landing (result 2): no landing factor -> 100
        Run r(rs); flip(r, "kickflip", 2);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 100.f);
    }
    { // 360 board spin with no trick: trunc((|deg| + 80) / 180) = 2 -> AirPlayerSpin(360) = 360, clean -> 396
        Run r(rs); spin(r, 360.f, 0);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 396.f);
    }
    { // multiplier tiers: 720 spins (720 x 1.1 = 792 each). 792 -> meter 792 -> x2; 792 at x2 = 1584 -> meter 801 -> x3;
      // then 792 at x3 = 2376. The line timer caps at 400.
        Run r(rs); spin(r, 720.f, 0); spin(r, 720.f, 0); spin(r, 720.f, 0);
        const auto b = r.values(EventType::sequence_finished);
        const auto m = r.values2(EventType::sequence_finished);
        CHECK(b.size() == 3 && b[0] == 792.f && b[1] == 1584.f && b[2] == 2376.f);
        CHECK(m.size() == 3 && m[0] == 1.f && m[1] == 2.f && m[2] == 3.f);
        CHECK(r.m.state().multiplier == 3.f && r.m.state().line_score == 792.f + 1584.f + 2376.f);
        std::printf("tiers: %.0f %.0f %.0f, line %.0f, line meter %.2f\n", b.size() > 0 ? b[0] : 0.f, b.size() > 1 ? b[1] : 0.f, b.size() > 2 ? b[2] : 0.f,
                    r.m.state().line_score, r.m.state().line_points);
    }
    { // bail: WipeoutSequencePenalty 0 -> the combo banks 0; the line (110) goes to the session, multiplier back to x1
        Run r(rs); flip(r, "kickflip", 0); r.ticks(5, ground()); r.ticks(40, air("kickflip"));
        FrameInput w; w.filtered = FilteredState::wipeout; w.physical_state = 300; r.ticks(10, w);
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 2 && b[1] == 0.f);
        CHECK(r.m.state().multiplier == 1.f && r.m.state().session_score == 110.f && r.m.state().line_score == 0.f);
    }
    { // cMsgAirCompleted's Wipedout (GenerateScoringMessages 82DF0878: output +0x2686 == 0, RewaredAirSequence 82DA6468 copying
      // ScoreHolder +0x1C56): a clean landing rewards the air with landed_ok; a wipeout inside the 2-frame reward delay after the
      // landing takes the reward with landed_ok clear (S.K.A.T.E. then ignores the air: the user's landed-and-bailed set, 2026-11-16)
        Run a(rs); flip(a, "kickflip", 0);
        int clean_rewards = 0; bool clean_ok = false;
        for (const auto& e : a.log) if (e.type == EventType::air_rewarded) { ++clean_rewards; clean_ok = e.landed_ok; }
        CHECK(clean_rewards == 1 && clean_ok);
        Run b(rs); b.ticks(5, ground()); b.ticks(40, air("kickflip")); b.ticks(1, landing(0));
        FrameInput w; w.filtered = FilteredState::wipeout; w.physical_state = 300; b.ticks(10, w);
        int bailed_rewards = 0; bool bailed_ok = false;
        for (const auto& e : b.log) if (e.type == EventType::air_rewarded) { ++bailed_rewards; bailed_ok = bailed_ok || e.landed_ok; }
        CHECK(bailed_rewards == 1 && !bailed_ok);
        std::printf("air reward landed_ok: clean landing %d, wipeout in the reward delay %d\n", clean_ok ? 1 : 0, bailed_ok ? 1 : 0);
    }
    { // manual at 1 m/s (below ManualMinSpeed 2, which TU3 never reads): it scores, tracker only (82DAA8E0 / 82DB0588):
      // per eligible tick dist += step along the board velocity (> 0.005), time += 1/60,
      // score = fma(fma(ManualTimeScore(time), dt, max(dDist score, 0)), rate, score); rate = PointRate(base)
        Run r(rs); r.ticks(5, ground(1.f));
        const auto* tm = rs.tricks.find("tailmanual");
        CHECK(tm != nullptr);
        const float rate = t.PointRateScalarVsBaseScore.evaluate(static_cast<float>(tm ? tm->base_score : 0)) * (1.f * 1.f);
        FrameInput m = ground(1.f); m.anim_bits = 0x04000000u;
        // The tracker enters on tick 0 (no points), the tailmanual starts and announces once MinTrickTime has passed;
        // the tracker is eligible from the tick after the announcement.
        const int min_ticks = tm ? static_cast<int>(tm->min_trick_time * 60.f) : 0;
        float dist = 0, time = 0, score = 0, z = 0, last = 0;
        const float dt = 1.f / 60.f;
        bool live_ok = true; // GroundCollector::FillPhysOut 82DAB5E8: Scoring2 +0x3C = the manual arc distance every ground tick
        for (int i = 0; i < 90; ++i) {
            m.deck_position.z = z; r.ticks(1, m);
            if (i >= std::max(1, min_ticks + 1)) {
                const float prev = dist, step = z - last;
                if (step > 0.005f) dist = prev + step;
                time = dt + time;
                const float change = t.ManualDistScore.evaluate(dist) - t.ManualDistScore.evaluate(prev);
                score = std::fmaf(std::fmaf(t.ManualTimeScore.evaluate(time), dt, change >= 0.f ? change : 0.f), rate, score);
            }
            if (r.m.state().ground_manual_distance != dist) live_ok = false;
            last = z;
            z += 1.f / 60.f; // 1 m/s
        }
        CHECK(live_ok && dist > 1.f);
        r.ticks(1, ground(1.f)); // the manual ends: EndCurrentManual +0x4C = the length, the arc is zeroed (82DAABD4)
        CHECK(r.m.state().finished.manual_length == dist && r.m.state().ground_manual_distance == 0.f);
        std::printf("slow manual: live distance followed the arc every tick (%s), finished %.4f m\n", live_ok ? "yes" : "NO", dist);
        r.ticks(29, ground(1.f));
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] > 0.f);
        std::printf("slow manual: banked %.4f, expected %.4f\n", b.empty() ? -1.f : b[0], score);
        CHECK(b.size() == 1 && std::fabs(b[0] - score) <= 1e-3f * std::max(1.f, score));
    }
    { // air into a grind: the pending air reward pays x AirToGrindBonusScale 1.1 while the grind collector is current
        Run r(rs); r.ticks(5, ground()); r.ticks(40, air("kickflip"));
        FrameInput g = ground(); g.filtered = FilteredState::grind; g.physical_state = 400; g.grind_id = 7;
        for (int i = 0; i < 30; ++i) { g.deck_position.z = 0.1f * static_cast<float>(i); r.ticks(1, g); }
        const auto a = r.values(EventType::air_rewarded);
        CHECK(a.size() == 1 && a[0] == 110.f);
    }
    { // clean kickflip landed straight into a tailmanual (2 wheels down), then rolled out.
      // ExternalInput +0xAE4 bit 30 manuals_are_connectors (default true outside challenges): IsActivitySequenceWorthy
      // 82DAB2A8 keeps the combo on the manual, one sequence banks the air x AirToManualBonusScale x clean plus the manual.
      // With the bit clear (SetManualsAreConnectors(false) challenges) the combo ends 8 ground frames after landing and
      // UpdateManual 82DAA8E0 gives the manual no points while that combo is open.
        auto run = [&](Run& r, bool connectors) {
            r.ticks(5, ground()); r.ticks(40, air("kickflip"));
            FrameInput m = ground(); m.anim_bits = 0x04000000u; m.wheels_in_contact = 2; m.manuals_are_connectors = connectors;
            m.landing_analyzed = true; m.landing_result = 0; m.landing_side_speed = 1.f; m.landing_anim_scalar = 1.f;
            float z = 0.f;
            for (int i = 0; i < 90; ++i) { m.deck_position.z = z; z += 0.1f; r.ticks(1, m); m.landing_analyzed = false; }
            FrameInput g = ground(); g.manuals_are_connectors = connectors; r.ticks(30, g);
        };
        Run on(rs), off(rs);
        run(on, true); run(off, false);
        const auto b = on.values(EventType::sequence_finished), a = on.values(EventType::air_rewarded);
        const float air_pts = 100.f * (t.AirToManualBonusScale * 1.1f);
        CHECK(a.size() == 1 && a[0] == air_pts);
        CHECK(b.size() == 1 && b[0] > air_pts);
        CHECK(on.m.state().landing_clean && !on.m.state().landing_sketchy);
        const auto bo = off.values(EventType::sequence_finished);
        CHECK(!bo.empty() && bo[0] == air_pts);
        std::printf("kickflip to manual: connectors on banks %.2f in %zu combo(s); off banks %.2f first (air %.2f, manual scale %.2f)\n",
                    b.empty() ? -1.f : b[0], b.size(), bo.empty() ? -1.f : bo[0], air_pts, t.AirToManualBonusScale);
    }
    // ==== score parity (research/SCORE_PARITY_CLIPS.md) ==== retail comp clips, values read off the HUD frame by frame.
    // The HUD number is (int)(air + seq + pending) + (int)trick (ScoreHolder::FillPhysOut 82DA6630): before the landing reward
    // it is the plain sum of base x in-air scalar (fakie 1.25) plus AirPlayerSpin(n x 180) x in-air scalar.
    { // dark-catch flick-out as the graph publishes it (InAirDark publishes no name between the two tricks):
      // kickflip 100 + kickflip_darkcatch 150 + darktolightkickflip 50 = 300 before landing, x clean 1.1 = 330 banked.
        Run r(rs); r.ticks(5, ground());
        r.ticks(5, air("kickflip")); r.ticks(15, air("kickflip_darkcatch")); r.ticks(11, air());
        r.ticks(14, air("darktolightkickflip")); r.ticks(5, air());
        CHECK(r.m.state().hud_points == 300);
        r.ticks(1, landing(0)); r.ticks(30, ground());
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 330.f);
    }
    { // flips then a no-trick spin (board and body turning): the landing factor covers the spin metric too (82DA6468):
      // (kickflip 100 + AirPlayerSpin(360) 360) x sketchy 0.9 = 414
        Run r(rs); r.ticks(5, ground());
        r.ticks(10, air("kickflip"));
        for (int i = 1; i <= 40; ++i) {
            FrameInput f = air(); const float a = 360.f * static_cast<float>(i) / 40.f * 0.017453292f;
            f.board.forward = {std::sin(a), 0.f, std::cos(a)}; f.board.right = {std::cos(a), 0.f, -std::sin(a)};
            f.player = f.board;
            r.ticks(1, f);
        }
        CHECK(r.m.state().hud_points == 460);
        r.ticks(1, landing(1)); r.ticks(30, ground());
        const auto b = r.values(EventType::sequence_finished);
        CHECK(b.size() == 1 && b[0] == 414.f);
    }
    { // Retail clip "Some 3 Trick Records" (zermatox), fakie: 360 Hardflip Dark Catch 562 -> Dark Late Heelflip + FS 180 850
      // -> FS 360 1,075 = (300 + 150 + 50 + 360) x AirFromFakieBonusScale 1.25. The user's report: retail 1075, port 1012
      // (= the same air without the 62.5-point Dark Late Heelflip).
        const int expect[3] = {625, 850, 1075};
        const float spin_total[3] = {0.f, 180.f, 360.f};
        for (int variant = 0; variant < 3; ++variant) {
            Run r(rs); FrameInput g = ground(); g.fakie = true; r.ticks(5, g);
            float deg = 0.f;
            auto a = [&](const char* trick) {
                FrameInput f = air(trick); f.fakie = true; const float rad = deg * 0.017453292f;
                f.player.forward = {std::sin(rad), 0.f, std::cos(rad)}; f.player.right = {std::cos(rad), 0.f, -std::sin(rad)};
                f.board.forward = f.player.forward; f.board.right = f.player.right;
                r.ticks(1, f);
            };
            int hud_after_catch = 0;
            for (int i = 0; i < 6; ++i) a("360hardflip");
            for (int i = 0; i < 12; ++i) a("360hardflip_darkcatch");
            hud_after_catch = r.m.state().hud_points;
            for (int i = 0; i < 6; ++i) a(nullptr);
            for (int i = 0; i < 30; ++i) { deg += spin_total[variant] / 30.f; a(i < 9 ? "darktolightheelflip" : nullptr); }
            CHECK(hud_after_catch == 562); // (300 + 150) x 1.25 = 562.5, HUD truncates
            CHECK(r.m.state().hud_points == expect[variant]);
            r.ticks(1, landing(2)); r.ticks(30, ground()); // a neutral landing (retail clip: no CLEAN, rolls into a nose manual)
            const auto b = r.values(EventType::sequence_finished);
            CHECK(b.size() == 1 && b[0] == static_cast<float>(expect[variant]));
            std::printf("clip zermatox fakie 360 hardflip dark catch dark late heelflip + %.0f: hud %d banked %.1f (retail %d)\n",
                        spin_total[variant], r.m.state().hud_points, b.empty() ? -1.f : b[0], expect[variant]);
        }
    }
    { // Retail clip "20.4 - vari": every fakie air in that line runs at 1.375 = AirFromFakie 1.25 x AirFromManual 1.1 (the
      // rider tricks out of a manual): 360 Hardflip + Dark Catch announce +619 (450 x 1.375 = 618.75) and each 180 of spin
      // adds 247.5 (5,877 -> 6,125 -> 6,372).
        Run r(rs); FrameInput m = ground(); m.fakie = true; m.anim_bits = 0x04000000u; m.wheels_in_contact = 2;
        float z = 0.f;
        for (int i = 0; i < 40; ++i) { m.deck_position.z = z; z += 0.1f; r.ticks(1, m); }
        FrameInput f = air("360hardflip"); f.fakie = true; r.ticks(1, f);
        const int start = r.m.state().hud_points;
        f.anim_name = "360hardflip_darkcatch"; r.ticks(1, f);
        const int after = r.m.state().hud_points;
        std::printf("clip vari: fakie out of a manual, 360 hardflip + dark catch %d -> %d\n", start, after);
        CHECK(after - start == 206 || after - start == 207); // the dark catch alone: 150 x 1.375 = 206.25
    }
    { // ==== clean bonus HUD (research/SCORE_PARITY_CLIPS.md Round 8) ==== the clean x1.1 shows in the active number, not only
      // in the line. TU3: the reward waits two ticks (82DA88D8 stores 2 at +0x1C58, 82DA3310 counts it down) and a
      // four-wheel landing stops being sequence worthy on its third ground tick (82DAB2A8: frames < 3), so the reward and the
      // bank come in the same Update. The HUD must show 110 CLEAN with the old line on that tick, then 0 / line 110.
        Run r(rs); r.ticks(5, ground()); r.ticks(40, air("kickflip"));
        CHECK(r.m.state().display_sequence_points == 100 && r.m.state().display_line_points == 0);
        r.ticks(1, landing(0));
        int bank_tick = -1, before = -1, at_seq = -1, at_line = -1, after_seq = -1, after_line = -1, hud_at = -1;
        bool clean_at = false;
        for (int i = 0; i < 30; ++i) {
            const int shown = r.m.state().display_sequence_points;
            r.ticks(1, ground());
            const auto& s = r.m.state();
            bool banked = false;
            for (const auto& e : r.m.events()) if (e.type == EventType::sequence_finished) banked = true;
            if (banked && bank_tick < 0) {
                bank_tick = i; before = shown; at_seq = s.display_sequence_points; at_line = s.display_line_points;
                hud_at = s.hud_points; clean_at = s.landing_clean;
            } else if (bank_tick >= 0 && i == bank_tick + 1) { after_seq = s.display_sequence_points; after_line = s.display_line_points; }
        }
        std::printf("clean bonus HUD: bank on ground tick %d, active %d -> %d (line %d) -> %d (line %d)\n", bank_tick + 1, before, at_seq,
                    at_line, after_seq, after_line);
        CHECK(bank_tick == 1);              // landing tick + 2 = the reward's tick
        CHECK(before == 100);               // pre-bonus combo on the tick before
        CHECK(at_seq == 110 && at_line == 0 && clean_at); // the bonus in the active number, line untouched yet
        CHECK(hud_at == 0 && r.m.state().line_score == 110.f); // the module itself banked (TU3 order kept)
        CHECK(after_seq == 0 && after_line == 110); // the bank shows on the next tick
        // a bail during the reward delay loses the air: nothing is held
        Run w(rs); w.ticks(5, ground()); w.ticks(40, air("kickflip"));
        FrameInput wo = ground(); wo.filtered = FilteredState::wipeout; w.ticks(1, wo);
        CHECK(w.m.state().display_sequence_points == w.m.state().hud_points && w.m.state().display_line_points == w.m.state().line_points_int);
    }
    { // ==== HUD multiplier (research/SCORE_PARITY_CLIPS.md Round 10) ==== the active number is Scoring2 +0x24 = (int)(multiplier
      // x combo) (FillPhysOut 82DA42D0..4324; PhysOutModule_Hud::Update 82775750 copies it to TricksBackEnd +0x90, GetGeneralInfo
      // 825C2D90's [0]): with the multiplier up, a 100-point heelflip shows 100 x multiplier, the bank tick holds the clean
      // combo at the multiplier it banks at, and the line grows by that same number.
        Run r(rs); r.ticks(5, ground()); r.ticks(40, air("kickflip")); r.ticks(1, landing(0)); r.ticks(30, ground());
        const float mult = r.m.state().multiplier, line0 = r.m.state().line_score;
        r.ticks(5, ground()); r.ticks(40, air("heelflip"));
        const int hud = r.m.state().hud_points, shown = r.m.state().display_sequence_points;
        r.ticks(1, landing(0));
        int held = -1;
        for (int i = 0; i < 30; ++i) {
            r.ticks(1, ground());
            for (const auto& e : r.m.events()) if (e.type == EventType::sequence_finished && held < 0) held = r.m.state().display_sequence_points;
        }
        const float grown = r.m.state().line_score - line0;
        std::printf("HUD multiplier: x%.2f, heelflip %d shows %d, bank tick holds %d, line +%.2f\n", mult, hud, shown, held, grown);
        CHECK(mult > 1.f && hud == 100);
        CHECK(shown == static_cast<int>(mult * 100.f));
        CHECK(held == static_cast<int>(mult * 110.f));
        CHECK(std::fabs(grown - mult * 110.f) < 0.01f);
    }
    { // PROBE: challenge rounds with the multiplier off (1-Up / Spot Battle): repeats across separate sequences
        Run r(rs);
        auto off = [](FrameInput f) { f.multiplier_active = false; return f; };
        auto seq = [&](const char* trick) {
            r.ticks(5, off(ground())); r.ticks(40, off(air(trick))); r.ticks(1, off(landing(0))); r.ticks(60, off(ground()));
        };
        seq("kickflip"); seq("kickflip"); seq("kickflip");
        const auto b = r.values(EventType::sequence_finished);
        std::printf("probe multiplier off: kickflip sequences banked");
        for (float v : b) std::printf(" %.2f", v);
        std::printf(" | line %.2f session %.2f mult %.2f\n", r.m.state().line_score, r.m.state().session_score, r.m.state().multiplier);
    }
    std::printf(failures ? "retail scoring: %d failure(s)\n" : "retail scoring: all passed\n", failures);
    return failures ? 1 : 0;
}
