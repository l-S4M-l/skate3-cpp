// Unit checks for the input port. Each block names the Rust reference test it
// ports (skate-core input/*, skate-core tests/{tailwalk_input,
// manual_input_animation}.rs, skate-data gesture_patterns.rs, skate-game
// input/gesture_mapping.rs). No game data.
#include "skate3/anim/input/animation_packet.hpp"
#include "skate3/anim/input/controller.hpp"
#include "skate3/anim/input/gesture.hpp"
#include "skate3/anim/input/graph_intents.hpp"
#include "skate3/anim/input/intentions.hpp"
#include "skate3/anim/input/listener.hpp"
#include "skate3/anim/input/native_math.hpp"
#include "skate3/anim/input/turning.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>
#include <set>
#include <string>

using namespace skate3::anim::input;

namespace {
int failures = 0;
int checks = 0;
void check(bool ok, const char* what) {
    ++checks;
    if (!ok) {
        std::printf("FAIL %s\n", what);
        ++failures;
    }
}
template <class F>
bool throws(F&& f) {
    try {
        f();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}
using Words = std::array<std::uint32_t, 26>;
DerivedControllerInput derived(const Words& w) { return DerivedControllerInput(w); }
bool has(const std::vector<Intent>& v, std::string_view name) {
    return std::any_of(v.begin(), v.end(), [&](const Intent& i) { return i.name == name; });
}
const Intent* find(const std::vector<Intent>& v, std::string_view name) {
    for (const auto& i : v)
        if (i.name == name) return &i;
    return nullptr;
}
std::vector<std::string_view> names(const std::vector<Intent>& v) {
    std::vector<std::string_view> out;
    for (const auto& i : v) out.push_back(i.name);
    return out;
}

// ---- controller_startup.rs ----
void controller_startup() {
    Words w{};
    w[6] = 0xfff0'1234u;
    w[13] = 0xabcd'5678u;
    w[0] = 1;
    w[24] = 2;
    auto input = derived(w);
    input.initialize();
    check(input.words()[6] == 0x0000'1234u, "initialize keeps low 20 bits of word 6");
    check(input.words()[13] == 0x000d'5678u, "initialize keeps low 20 bits of word 13");
    bool zero = true;
    for (std::size_t i = 0; i < 26; ++i)
        if (!(i == 6 || i == 13 || (i >= 16 && i < 20))) zero = zero && input.words()[i] == 0;
    check(zero, "initialize clears other words");
    bool seeds = true;
    for (std::size_t i = 16; i < 20; ++i) seeds = seeds && input.words()[i] == 0x7eff'ffffu;
    check(seeds, "initialize seeds edge timers with 0x7effffff");
}

// ---- history_tests.rs ----
std::array<HistoryRecord, 4> batch(float seed) {
    const float a[] = {seed}, b[] = {seed + 1.0f}, c[] = {seed + 2.0f}, d[] = {seed + 3.0f};
    return {HistoryRecord(a), HistoryRecord(b), HistoryRecord(c), HistoryRecord(d)};
}
void history() {
    {   // drains_newest_batch_once_for_all_devices
        PadHistory h;
        h.publish(batch(10.0f));
        h.publish(batch(20.0f));
        std::array<Pad, 4> pads{};
        check(h.drain_to_latest(pads), "drain returns true");
        const float expected[] = {20.0f, 21.0f, 22.0f, 23.0f};
        for (std::size_t i = 0; i < 4; ++i) {
            check(pads[i].count() == 1, "drained pad count");
            check(pads[i].records()[0][0] == word(expected[i]), "drained newest batch");
            check(pads[i].records()[0][3] == 1, "only the final batch advances Pad");
        }
        check(!h.drain_to_latest(pads), "second drain is empty");
    }
    {   // producer_wraps_at_full_lap_without_overflow_policy
        PadHistory h;
        for (std::size_t i = 0; i < history_capacity - 1; ++i) h.publish(batch(static_cast<float>(i)));
        check(h.write_index() == 0, "producer wraps to 0");
        std::array<Pad, 4> pads{};
        check(h.drain_to_latest(pads), "drain after 29 publishes");
        h.publish(batch(99.0f));
        check(h.write_index() == 1, "write index 1 after wrap");
        check(h.drain_to_latest(pads), "drain after wrap");
        PadHistory full;
        for (std::size_t i = 0; i < history_capacity; ++i) full.publish(batch(static_cast<float>(i)));
        check(full.write_index() == 1, "full lap write index");
        check(!full.drain_to_latest(pads), "full lap looks empty (no overflow policy)");
    }
    {   // empty_publish_advances_once
        PadHistory h;
        h.publish(batch(1.0f));
        h.publish({});
        check(h.write_index() == 3, "empty publish advances");
    }
    {   // reused_batch_retains_unregistered_slots
        PadHistory h;
        h.batch(1) = batch(40.0f);
        std::array<Pad, 4> pads{};
        const float v[] = {99.0f};
        const HistoryRecord one[] = {HistoryRecord(v)};
        h.publish(one);
        check(h.drain_to_latest(pads), "drain reused batch");
        check(pads[0].records()[0][0] == word(99.0f), "slot 0 republished");
        check(pads[1].records()[0][0] == word(41.0f), "slot 1 retained");
        check(pads[2].records()[0][0] == word(42.0f), "slot 2 retained");
        check(pads[3].records()[0][0] == word(43.0f), "slot 3 retained");
    }
    {   // clear_count_preserves_visibility_contract
        const float v[] = {3.5f, 4.5f};
        HistoryRecord r(v);
        r.clear_count();
        check(r.count() == 0 && r.values().empty(), "clear_count hides values");
        check(r.storage()[0] == 3.5f && r.storage()[1] == 4.5f, "clear_count retains words");
    }
    const float many[25]{};
    check(throws([&] { HistoryRecord r(many); }), "more than 24 values rejected");
    check(throws([] { (void)Pad::from_storage({}, 1); }), "pad count above storage rejected");
}

// ---- gesture.rs tests ----
GestureRecognizer scoop() {
    return GestureRecognizer({{"360Flip",
                               {{-0.965714f, 0.268571f}, {-0.497143f, 0.84f}, {0.211429f, 0.988571f}, {0.908571f, -0.405714f}},
                               0.4f * 0.4f}});
}
void gesture_recognizer() {
    const RecognizerSettings settings{3, 0};
    {   // anticipation_hold_does_not_weaken_authored_scoop
        auto r = scoop();
        const auto points = r.patterns()[0].points;
        r.sample({0.0f, 0.0f}, settings);
        bool none = true;
        for (int i = 0; i < 120; ++i) none = none && !r.sample(points[0], settings);
        check(none, "holding the first point never completes");
        check(!r.sample(points[1], settings) && !r.sample(points[2], settings), "middle points silent");
        const auto result = r.sample(points[3], settings);
        check(result && result->pattern == 0 && result->strength == 1.0f && result->elapsed == 4.0f, "scoop hit");
        check(r.held(points[3]) == std::optional<std::size_t>(0), "held at last point");
        check(!r.sample(points[3], settings), "refractory tick");
        check(!r.held({0.0f, 0.0f}), "leaving the last point releases");
    }
    {   // disconnected_scoop_and_reverse_path_do_not_trigger
        auto r = scoop();
        const auto points = r.patterns()[0].points;
        r.sample({0.0f, 0.0f}, settings);
        r.sample(points[0], settings);
        bool none = true;
        for (int i = 0; i < 4; ++i) none = none && !r.sample({0.0f, 0.0f}, settings);
        for (std::size_t i = 1; i < points.size(); ++i) none = none && !r.sample(points[i], settings);
        check(none, "disconnected scoop does not trigger");
        auto reverse = scoop();
        reverse.sample({0.0f, 0.0f}, settings);
        none = true;
        for (auto it = points.rbegin(); it != points.rend(); ++it) none = none && !reverse.sample(*it, settings);
        check(none, "reverse path does not trigger");
    }
    check(throws([] { GestureRecognizer({{"Bad", {{0.0f, 1.0f}}, 0.1f}}); }), "one point rejected");
    check(throws([] { GestureRecognizer({{"Bad", {{0.0f, 1.0f}, {NAN, 0.0f}}, 0.1f}}); }), "NaN coord rejected");
    check(throws([] { GestureRecognizer({{"Bad", {{0.0f, 1.0f}, {1.0f, 0.0f}}, -0.1f}}); }), "negative tolerance rejected");
}

// ---- gesture_patterns.rs test + parser edge cases ----
void gesture_patterns() {
    const auto p = parse_gesture_patterns(
        "global_tolerance_dist 0.4\nglobal_anticipation_delay 15\npattern Ollie\ntolerance_dist 0.55\ncoord 0 1\ncoord 0 "
        "-1\npattern Test\ncoord 1 0\ncoord -1 0");
    check(p.size() == 2 && p[0].points == std::vector<std::array<float, 2>>{{0.0f, 1.0f}, {0.0f, -1.0f}}, "authored order");
    check(p[0].tolerance_squared == 0.55f * 0.55f, "per-pattern tolerance squared");
    check(p[1].tolerance_squared == 0.4f * 0.4f, "global tolerance squared");
    check(throws([] { parse_gesture_patterns("global_tolerance_dist 0.4\npattern Broken\ncoord 0 1"); }),
          "single-point pattern rejected");
    check(throws([] { parse_gesture_patterns("global_tolerance_dist 0.4\npattern P\npolar 1 2\n"); }), "polar refused");
    check(throws([] { parse_gesture_patterns("pattern P\ncoord 0 1\ncoord 1 0\n"); }), "missing global tolerance");
    check(throws([] { parse_gesture_patterns("global_tolerance_dist inf\n"); }), "infinite value refused");
    check(throws([] { parse_gesture_patterns("global_tolerance_dist 1e39\n"); }), "overflowing value refused");
    check(throws([] { parse_gesture_patterns("global_tolerance_dist 0x1\n"); }), "hex refused");
    check(throws([] { parse_gesture_patterns("global_tolerance_dist 1e\n"); }), "bare exponent refused");
    check(throws([] { parse_gesture_patterns("global_tolerance_dist .\n"); }), "lone point refused");
    check(throws([] { parse_gesture_patterns("coord 0 1\n"); }), "coord before pattern refused");
    const auto q = parse_gesture_patterns(
        "global_tolerance_dist +.5 // comment\r\n\tpattern\xc2\xa0" "A\ncoord 0 1\ncoord 1 0\npattern B\ncoord 1. -0\n"
        "coord 1e-40 1e-50\n// x\n");
    check(q.size() == 2 && q[0].name == "A" && q[0].tolerance_squared == 0.25f, "sign, comment, CRLF, NBSP split");
    check(q.size() == 2 && q[1].points.size() == 2 && word(q[1].points[0][1]) == 0x8000'0000u, "-0 kept");
    check(q.size() == 2 && q[1].points.size() == 2 && word(q[1].points[1][0]) == 0x000116C2u, "subnormal correctly rounded");
    check(q.size() == 2 && q[1].points.size() == 2 && word(q[1].points[1][1]) == 0u, "underflow to zero");
    check(throws([] { parse_gesture_patterns("global_tolerance_dist 0.4\xff\n"); }), "invalid UTF-8 refused");
}

// ---- gameplay_gestures.rs ----
std::vector<std::string_view> gesture_names(std::uint32_t previous, std::uint32_t current) {
    Words w{};
    w[6] = previous;
    w[13] = current;
    return names(produce_gameplay_gestures(derived(w)));
}
void gameplay_gestures() {
    const std::pair<unsigned, std::string> dirs[] = {{27, "Up"}, {26, "Down"}, {25, "Left"}, {24, "Right"}};
    for (const auto& [bit, name] : dirs) {
        const auto pressed = gesture_names(0, 1u << bit);
        check(pressed.size() == 2 && pressed[0] == "Gesture" + name + "Start" && pressed[1] == "Gesture" + name + "Held",
              "press publishes start then held");
        const auto held = gesture_names(1u << bit, 1u << bit);
        check(held.size() == 1 && held[0] == "Gesture" + name + "Held", "hold publishes held");
        check(gesture_names(1u << bit, 0).empty(), "release publishes nothing");
    }
    for (const std::uint32_t bumper : {1u << 28, 1u << 29}) {
        check(gesture_names(0, bumper | (1u << 27)).empty(), "bumper suppresses gestures");
        const auto after = gesture_names(bumper | (1u << 27), 1u << 27);
        check(after.size() == 1 && after[0] == "GestureUpHeld", "no synthesized edge after bumper release");
    }
    const auto all = gesture_names(0, 0x0f00'0000u);
    const std::vector<std::string_view> expected{"GestureDownStart", "GestureLeftStart", "GestureRightStart",
                                                 "GestureUpStart",   "GestureDownHeld",  "GestureLeftHeld",
                                                 "GestureRightHeld", "GestureUpHeld"};
    check(all == expected, "all starts precede helds");
}

// ---- trick_intentions.rs ----
void trick() {
    {   // publishes_holds_edges_and_tweaks
        Words w{};
        w[4] = word(0.0f);
        w[5] = word(0.25f);
        w[11] = word(1.0f);
        w[12] = word(0.25f);
        w[9] = word(0.25f);
        w[10] = word(-0.5f);
        const auto out = produce_trick(derived(w));
        check(has(out, "LeftAirGrab") && !has(out, "NewLeftAirGrab") && !has(out, "NewRightAirGrab"), "air grabs");
        check(find(out, "TweakX") && find(out, "TweakX")->value == 0.25f, "TweakX");
        check(find(out, "TweakY") && find(out, "TweakY")->value == -0.5f, "TweakY");
        check(find(out, "BoardAdjustAngle") && std::fabs(find(out, "BoardAdjustAngle")->value - 0.4636476f) < 0.00001f,
              "BoardAdjustAngle");
        check(find(out, "BoardAdjustMag") && std::fabs(find(out, "BoardAdjustMag")->value - 0.559017f) < 0.00001f,
              "BoardAdjustMag");
    }
    {   // board_adjust_cardinals_follow_fill_register_order
        const float half_pi = std::numbers::pi_v<float> / 2.0f, pi = std::numbers::pi_v<float>;
        const std::array<std::array<float, 3>, 4> cases{{{0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, half_pi}, {0.0f, 1.0f, pi},
                                                         {-1.0f, 0.0f, -half_pi}}};
        for (const auto& c : cases) {
            Words w{};
            w[9] = word(c[0]);
            w[10] = word(c[1]);
            const auto out = produce_trick(derived(w));
            const auto* angle = find(out, "BoardAdjustAngle");
            check(angle && std::fabs(angle->value - c[2]) < 0.00001f, "board adjust cardinal");
        }
    }
    {   // ==== bug-scan ==== TU3 Fill 825999F0 trick rules
        Words w{};
        w[9] = word(0.25f); // right X only
        auto out = produce_trick(derived(w));
        check(find(out, "TweakX") && find(out, "TweakY") && find(out, "TweakY")->value == 0.0f,
              "8259AC5C: TweakX / TweakY published as a pair");
        w[10] = word(-0.5f);
        out = produce_trick(derived(w));
        const auto antic = produce_anticipation(derived(w));
        check(find(out, "BoardAdjustAngle") && find(antic, "AnticAngle") &&
                  word(find(out, "BoardAdjustAngle")->value) == word(find(antic, "AnticAngle")->value) &&
                  word(find(out, "BoardAdjustMag")->value) == word(find(antic, "AnticMag")->value),
              "825999F0: BoardAdjustAngle / Mag are the AnticAngle / Mag values");
        Words d{};
        d[6] = 1u << 20;                // B held on the previous tick
        d[13] = (1u << 20) | (1u << 28); // B and RB now
        out = produce_trick(derived(d));
        check(has(out, "DarkCatch") && has(out, "NewDarkCatch"), "8259A57C: RB rising while B is held is a new catch");
        out = produce_trick(derived(d), 0x10u);
        check(!has(out, "DarkCatch") && !has(out, "NewDarkCatch"), "8259AE50: actor+1908 bit 4 suppresses the dark catch");
    }
}

// ---- anticipation_intentions.rs ----
void anticipation() {
    check(produce_anticipation(derived(Words{})).empty(), "neutral removes anticipation");
    Words w{};
    w[10] = word(-1.0f);
    auto intents = produce_anticipation(derived(w));
    check(intents.size() == 2 && std::fabs(intents[0].value - 1.0f) < 0.000001f, "AnticMag 1");
    check(intents.size() == 2 && std::fabs(intents[1].value) <= 0.52f, "tail hold selects ollie range");
    w[10] = word(1.0f);
    intents = produce_anticipation(derived(w));
    check(intents.size() == 2 && std::fabs(intents[1].value) >= 2.62f, "nose hold angle");
}

// ---- steering_intentions.rs ----
void steering() {
    const auto left = produce_steering({-0.75f, 0.0f}, 0);
    const auto right = produce_steering({0.75f, 0.0f}, 0);
    check(left.turn == std::optional<float>(-0.75f) && right.turn == std::optional<float>(0.75f), "signed turn");
    // Rust: left.hard_turn == right.hard_turn.map(|v| -v) (both absent at 0.75).
    check(left.hard_turn == (right.hard_turn ? std::optional<float>(-*right.hard_turn) : std::nullopt), "hard turn symmetry");
    const auto hard_left = produce_steering({-0.95f, -0.2f}, 0), hard_right = produce_steering({0.95f, -0.2f}, 0);
    check(hard_left.hard_turn && hard_right.hard_turn && *hard_left.hard_turn == -*hard_right.hard_turn &&
              hard_left.hard_turn_crouch == hard_right.hard_turn_crouch,
          "active hard turn symmetry");
    check(left.hard_turn_crouch == right.hard_turn_crouch, "hard turn crouch symmetry");
    check(produce_steering({-0.75f, 0.0f}, 1) == SteeringIntentions{}, "steering gate suppresses all three");
}

// ---- riding_intentions_tests.rs ----
DerivedControllerInput snapshot(std::uint32_t previous, std::uint32_t current, float held) {
    Words w{};
    w[6] = previous;
    w[13] = current;
    w[20] = word(held);
    w[22] = word(held);
    return derived(w);
}
void riding() {
    {   // right_bumper_publishes_held_grab_world_without_actor_gate
        const std::array<std::tuple<std::uint32_t, std::uint32_t, bool>, 4> cases{
            {{0u, 1u << 28, true}, {1u << 28, 1u << 28, true}, {1u << 28, 0u, false}, {0u, 1u << 29, false}}};
        for (const auto& [previous, current, expected] : cases)
            for (const std::uint32_t flags : {0u, 0xffff'ffffu}) {
                const auto out = produce_riding(snapshot(previous, current, 0.5f), flags, {});
                const auto count = std::count_if(out.begin(), out.end(), [](const Intent& i) { return i.name == "GrabWorld"; });
                check(count == (expected ? 1 : 0), "GrabWorld presence");
                if (expected) check(find(out, "GrabWorld")->value == 1.0f, "GrabWorld value");
            }
    }
    {   // crouch_preserves_zero_presence_and_uses_maximum_trigger
        Words w{};
        w[8] = word(1.0f);
        auto values = produce_riding(derived(w), 1, {});
        check(find(values, "Crouch") && find(values, "Crouch")->value == 0.0f, "Crouch zero presence");
        w[11] = word(0.4f);
        w[12] = word(0.7f);
        w[7] = word(0.5f);
        values = produce_riding(derived(w), 0, {});
        check(find(values, "Crouch") && find(values, "Crouch")->value == 0.7f, "Crouch maximum trigger");
        check(find(values, "KickTurn") && find(values, "KickTurn")->value == 0.5f, "KickTurn raw X");
        check(find(values, "Turn") && find(values, "Turn")->value != 0.5f, "Turn shaped");
    }
    {   // held_push_continues_after_new_push_allowance_expires
        const std::uint32_t button = 1u << 21;
        check(has(produce_riding(snapshot(0, button, 0.5f), 0, {}), "NewPush"), "NewPush on rise");
        const auto held = names(produce_riding(snapshot(button, button, 0.5f), 0, {}));
        check(held == std::vector<std::string_view>{"RightPush", "Pushing"}, "held push");
        // ==== skate3-phys ==== the raw rising edge still publishes ExitGrind (8259A214..A2C8: no actor gate).
        const std::vector<std::string_view> exit_only{"ExitGrind"};
        check(names(produce_riding(snapshot(0, button, 0.0f), 1u << 11, {})) == exit_only, "push inhibited");
    }
    {   // dual_push_gate_requires_both_feet_and_brake_uses_actor_mode
        const std::vector<std::string_view> exit_only{"ExitGrind"};
        check(has(produce_riding(snapshot(0, 1u << 21, 0.0f), 1u << 6, {}), "RightPush"), "single foot passes dual gate");
        check(names(produce_riding(snapshot(0, (1u << 21) | (1u << 23), 0.0f), 1u << 6, {})) == exit_only, "dual push gated");
        const auto brake = snapshot(0, 1u << 20, 0.0f);
        const auto out = produce_riding(brake, 0, {});
        check(!out.empty() && out[0].name == "Brake", "Brake");
        check(names(produce_riding(brake, 1u << 7, {})) == exit_only, "Brake actor gate");
        check(!has(produce_riding(snapshot(1u << 20, 1u << 20, 0.0f), 0, {}), "ExitGrind"), "ExitGrind only on the rise");
    }
    {   // powerslide_queries_are_separate_from_signed_continuous_values
        const auto intents = [](float x, float y, std::uint32_t flags) {
            Words w{};
            w[7] = word(x);
            w[8] = word(y);
            return produce_riding(derived(w), flags, {});
        };
        const auto ends_with = [](std::string_view s, std::string_view suffix) {
            return s.size() >= suffix.size() && s.substr(s.size() - suffix.size()) == suffix;
        };
        const auto contains = [](std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; };
        for (const float x : {-1.0f, 1.0f}) {
            const auto values = intents(x, 0.0f, 0);
            check(std::none_of(values.begin(), values.end(), [&](const Intent& i) { return ends_with(i.name, "SlideStart"); }),
                  "lateral steering outside start windows");
            check(has(values, "Turn"), "lateral Turn");
        }
        for (const auto& [x, start] : {std::pair<float, std::string_view>{0.6f, "RightSlideStart"}, {-0.6f, "LeftSlideStart"}}) {
            const auto values = intents(x, -0.8f, 0);
            check(std::any_of(values.begin(), values.end(), [&](const Intent& i) { return i.name == start && i.value == 1.0f; }),
                  "slide start query");
            check(find(values, "LeftSlide") && find(values, "LeftSlide")->value < 0.0f, "LeftSlide negative");
            check(find(values, "RightSlide") && find(values, "RightSlide")->value > 0.0f, "RightSlide positive");
            const auto inhibited = intents(x, -0.8f, 1u << 11);
            for (const auto& v : values)
                if (contains(v.name, "Slide")) check(std::find(inhibited.begin(), inhibited.end(), v) != inhibited.end(),
                                                     "push inhibition keeps slides");
            const auto gated = intents(x, -0.8f, 1u << 8);
            check(std::none_of(gated.begin(), gated.end(), [&](const Intent& i) { return contains(i.name, "Slide"); }),
                  "actor bit 8 gates slides");
        }
        for (const auto& [x, y] : {std::pair<float, float>{0.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}, {0.3f, -0.4f}}) {
            const auto values = intents(x, y, 0);
            check(std::none_of(values.begin(), values.end(), [&](const Intent& i) { return ends_with(i.name, "SlideStart"); }),
                  "no slide start");
        }
        const auto small = intents(0.3f, -0.4f, 0);
        check(std::none_of(small.begin(), small.end(), [&](const Intent& i) { return contains(i.name, "Slide"); }),
              "short stick has no slide");
    }
}

// ---- grind_intentions/tests.rs ----
std::vector<Intent> grind_values(float x, float rx, float ry) {
    Words w{};
    w[7] = word(x);
    w[9] = word(rx);
    w[10] = word(ry);
    return produce_grind(derived(w));
}
void grind() {
    check(grind_values(0.25f, 0.5f, -0.75f) == std::vector<Intent>{{"GrindBalanceX", -0.25f}, {"PhysGrindTranslation", 0.75f},
                                                                   {"PhysGrindStabilityNudge", 0.25f}, {"PhysGrindUpDown", -0.75f}},
          "four S3 emissions in order");
    check(grind_values(0.75f, 0.75f, 0.0f)[1] == Intent{"PhysGrindTranslation", 1.0f}, "translation saturates high");
    check(grind_values(-0.75f, -0.75f, 0.0f)[1] == Intent{"PhysGrindTranslation", -1.0f}, "translation saturates low");
    check(grind_values(0.5f, -0.5f, 0.0f) == std::vector<Intent>{{"GrindBalanceX", -0.5f}, {"PhysGrindStabilityNudge", 0.5f}},
          "cancellation omits only translation");
    check(grind_values(0.0f, -0.0f, 0.0f).empty(), "neutral grind empty");
    check(grind_values(0.5f, 0.0f, 0.0f)[1] == Intent{"PhysGrindTranslation", 0.5f}, "left-only translation (S3, not S2)");
}

// ---- offboard_intentions/tests.rs ----
std::vector<Intent> ob(const Words& w, std::uint32_t flags, bool blocked) {
    return produce_offboard_discrete(derived(w), flags, blocked);
}
Words toggle_words(bool previous, float timer) {
    Words w{};
    w[6] = previous ? 1u << 22 : 0u;
    w[13] = 1u << 22;
    w[23] = word(timer);
    return w;
}
std::array<Intent, 4> analog(float x, float z, std::array<float, 4> forward, std::optional<std::array<float, 4>> correction) {
    Words w{};
    w[7] = word(x);
    w[8] = word(z);
    return produce_offboard_analog(derived(w), {forward, correction});
}
void offboard() {
    const std::string_view fresh = "NewToggleOffBoardState", held = "ToggleOffBoardState";
    check(has(ob(toggle_words(false, 9.0f), 0, false), fresh), "toggle rise");
    check(has(ob(toggle_words(true, 0.02f), 0, false), fresh), "toggle short hold");
    const auto boundary = ob(toggle_words(true, bits(0x3cf5c28f)), 0, false);
    check(!has(boundary, fresh) && has(boundary, held), "toggle boundary");
    check(has(ob(toggle_words(true, NAN), 0, false), fresh), "NaN timer is new");
    auto released = toggle_words(true, 0.0f);
    released[13] = 0;
    check(!has(ob(released, 0, false), fresh) && !has(ob(released, 0, false), held), "toggle released");
    // physical_and_modifier_gates_block_both_but_actor_gate_only_blocks_new
    const auto words = toggle_words(false, 0.0f);
    const auto disabled = ob(words, 1u << 10, false);
    check(!has(disabled, fresh) && has(disabled, held), "actor gate blocks only new");
    auto modifier = words;
    modifier[13] |= 1u << 29;
    for (const auto& out : {ob(words, 0, true), ob(modifier, 0, false)})
        check(!has(out, fresh) && !has(out, held), "physical/modifier gates block both");
    // y_remains_toggle_for_stock_offboard_mount_not_board_recall
    const auto y = ob(toggle_words(false, 0.0f), 0, false);
    check(has(y, fresh) && has(y, held) && !has(y, "OB_RetrieveBoard"), "Y toggles");
    {   // jump_requires_new_button_and_does_not_inherit_toggle_gates
        Words w{};
        w[13] = (1u << 23) | (1u << 29);
        w[22] = word(0.01f);
        check(has(ob(w, 0xffff'ffffu, true), "OB_Jump"), "jump on rise");
        w[6] = 1u << 23;
        check(!has(ob(w, 0, false), "OB_Jump"), "no jump while held");
    }
    {   // full_trigger_edges_publish_board_actions_together_and_do_not_repeat
        Words w{};
        w[11] = word(0.99f);
        check(!has(ob(w, 0, false), "OB_RetrieveBoard"), "partial trigger");
        w[11] = word(1.0f);
        w[12] = word(1.0f);
        std::vector<std::string_view> board;
        for (const auto& i : ob(w, 0xffff'ffffu, true))
            if (i.name.size() >= 5 && i.name.substr(i.name.size() - 5) == "Board") board.push_back(i.name);
        check(board == std::vector<std::string_view>{"OB_DropBoard", "OB_ThrowBoard", "OB_RetrieveBoard"}, "board order");
        w[4] = w[11];
        w[5] = w[12];
        check(!has(ob(w, 0, false), "OB_RetrieveBoard"), "no repeat");
        w[5] = 0;
        const auto right_only = ob(w, 0, false);
        check(!has(right_only, "OB_DropBoard") && has(right_only, "OB_ThrowBoard") && has(right_only, "OB_RetrieveBoard"),
              "right trigger only");
    }
    {   // sprint_uses_competing_held_timers_and_axes_preserve_zero_presence
        Words w{};
        w[20] = word(0.01f);
        auto out = ob(w, 0xffff'ffffu, true);
        check(has(out, "OB_Sprint") && !has(out, "OB_LookAtX") && !has(out, "OB_LookAtY"), "sprint, no look");
        check(has(out, "OB_AirBodyTweakX") && has(out, "OB_AirBodyTweakY"), "tweak axes always present");
        w[21] = word(0.01f);
        check(!has(ob(w, 0, false), "OB_Sprint"), "B blocks sprint");
        w[9] = word(-0.5f);
        w[13] = 1u << 30;
        out = ob(w, 0, false);
        check(has(out, "OB_DoAirBodyTweak"), "air body tweak");
        check(find(out, "OB_LookAtX") && find(out, "OB_LookAtX")->value == -0.5f, "look X");
        check(find(out, "OB_AirBodyTweakX") && find(out, "OB_AirBodyTweakX")->value == -0.5f, "tweak X");
    }
    {   // movement_preserves_signed_projection_and_raw_axes
        const auto out = analog(0.75f, -0.5f, {0.0f, 8.0f, 3.0f, 0.0f}, std::nullopt);
        check(std::fabs(out[0].value + 0.5f) < 1e-6f, "OB_Mag projection");
        check(out[1].value == -0.5f && out[2].value == 0.75f, "raw axes");
        check(std::fabs(out[3].value - std::sqrt(0.75f * 0.75f + 0.25f)) < 1e-6f, "stick magnitude");
        check(std::fabs(analog(0.75f, -0.5f, {0.0f, 0.0f, -3.0f, 0.0f}, std::nullopt)[0].value - 0.5f) < 1e-6f, "mirrored");
    }
    {   // obstacle_correction_stops_direct_approach_but_preserves_tangent_motion
        const std::array<float, 4> forward{0.0f, 0.0f, 1.0f, 0.0f};
        const std::optional<std::array<float, 4>> wall = std::array<float, 4>{0.0f, 0.0f, -1.0f, 0.0f};
        check(analog(0.0f, 1.0f, forward, wall)[0].value == 0.0f, "direct approach stopped");
        check(std::fabs(analog(0.6f, 0.8f, {1.0f, 0.0f, 0.0f, 0.0f}, wall)[0].value - 0.6f) < 1e-6f, "tangent kept");
        check(std::fabs(analog(0.0f, -0.5f, forward, wall)[0].value + 0.5f) < 1e-6f, "retreat kept");
        check(std::fabs(analog(0.0f, 1.0f, forward, std::array<float, 4>{0.0f, 0.0f, -0.5f, 0.0f})[0].value - 0.75f) < 1e-6f,
              "correction not normalised");
    }
    {   // zero_and_tiny_headings_use_original_length_threshold
        check(analog(0.0f, 1.0f, {}, std::nullopt)[0].value == 0.0f, "zero heading");
        check(analog(0.0f, 1.0f, {0.0f, 0.0f, 0.5e-6f, 0.0f}, std::nullopt)[0].value == 0.0f, "tiny heading");
        check(std::fabs(analog(0.0f, 1.0f, {0.0f, 0.0f, 2.0e-6f, 0.0f}, std::nullopt)[0].value - 1.0f) < 1e-6f, "small heading");
        const auto zero = analog(0.0f, 0.0f, {0.0f, 0.0f, 1.0f, 0.0f}, std::nullopt);
        check(std::all_of(zero.begin(), zero.end(), [](const Intent& i) { return i.value == 0.0f; }), "zero stick");
    }
}

// ---- gameplay_map_tests.rs ----
std::set<std::string_view> listener_names(const std::vector<std::pair<std::uint32_t, float>>& overrides) {
    const MagnitudeHeldSettings settings{0.5f, 0.5f};
    DerivedControllerInput controller;
    controller.initialize();
    std::array<float, 18> values{};
    for (const auto& [id, value] : overrides) values[id - 64] = value;
    for (const auto& v : {std::array<float, 18>{}, values}) {
        GameplayActions map(v);
        controller.update(map, 1.0f / 30.0f, false, false, settings);
    }
    std::set<std::string_view> out;
    for (const auto& list : {produce_riding(controller, 0, {}), produce_trick(controller),
                             produce_offboard_discrete(controller, 0, false), produce_gameplay_gestures(controller),
                             produce_manual(controller, 0), produce_grind(controller), produce_wipeout(controller, 0, 0x40 | 0x80 | 0x100)})
        for (const auto& i : list) out.insert(i.name);
    return out;
}
std::set<std::string_view> added(const std::vector<std::pair<std::uint32_t, float>>& overrides) {
    const auto neutral = listener_names({});
    std::set<std::string_view> out;
    for (const auto n : listener_names(overrides))
        if (!neutral.contains(n)) out.insert(n);
    return out;
}
void reaches(const std::vector<std::pair<std::uint32_t, float>>& overrides, std::initializer_list<std::string_view> expected,
             const char* what) {
    const auto got = added(overrides);
    for (const auto n : expected) check(got.contains(n), what);
}
// ---- TU3 8259C4B0 object-move intents (no Rust reference producer; values follow the listing) ----
void object_move() {
    ObjectMoveCurves curves;
    for (std::size_t i = 0; i < 16; ++i) curves.rotate.x[i] = curves.rotate.y[i] = static_cast<float>(i) / 15.0f; // identity
    for (std::size_t i = 0; i < 8; ++i) {
        curves.x.x[i] = curves.z.x[i] = static_cast<float>(i) / 7.0f;
        curves.x.y[i] = 0.5f;
        curves.z.y[i] = 0.8f;
    }
    const auto run = [&](float lx, float ly, float rx) {
        Words w{};
        w[7] = word(lx);
        w[8] = word(ly);
        w[9] = word(rx);
        return produce_object_move(derived(w), curves);
    };
    const auto near = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    {
        const auto o = run(0.0f, 0.0f, 0.5f);
        check(o[0] == Intent{"OB_ObjectMvZ", 0.0f} && o[1] == Intent{"OB_ObjectMvX", 0.0f} && o[2] == Intent{"OB_ObjectMvRot", 0.5f},
              "object move: centred left stick gives Z = X = 0, Rot = right X");
        check(run(0.0f, 0.0f, -3.0f)[2].value == -1.0f && run(0.0f, 0.0f, 3.0f)[2].value == 1.0f, "object move: Rot clamps to [-1, 1]");
    }
    {   // forward (ly > 0): angle pi, curve input 1, rotation sign +
        const auto o = run(0.0f, 1.0f, 0.0f);
        check(near(o[0].value, 0.8f) && o[1].value == 0.0f && near(o[2].value, 1.0f), "object move: forward");
    }
    {   // right: angle pi/2, input 0.5
        const auto o = run(1.0f, 0.0f, 0.0f);
        check(o[0].value == 0.0f && near(o[1].value, 0.5f) && near(o[2].value, 0.5f), "object move: right");
    }
    {   // left: angle -pi/2 wraps to -pi/2, negative rotation
        const auto o = run(-1.0f, 0.0f, 0.0f);
        check(o[0].value == 0.0f && near(o[1].value, -0.5f) && near(o[2].value, -0.5f), "object move: left");
    }
    {   // back: angle 0, input 0
        const auto o = run(0.0f, -1.0f, 0.25f);
        check(near(o[0].value, -0.8f) && o[1].value == 0.0f && near(o[2].value, 0.25f), "object move: back adds right X");
    }
    {   // half stick: rotation scales by the magnitude
        const auto o = run(0.5f, 0.0f, 0.0f);
        check(near(o[1].value, 0.25f) && near(o[2].value, 0.25f), "object move: magnitude scales rotation");
    }
    {   // Fill order: after 8259C260's publications, before the toggle / sprint ones; absent without curves
        Words w{};
        w[13] = 1u << 22;
        const auto with = produce_offboard_discrete(derived(w), 0, false, &curves);
        const auto at = [&](std::string_view n) {
            return static_cast<std::size_t>(std::find_if(with.begin(), with.end(), [&](const Intent& i) { return i.name == n; }) - with.begin());
        };
        check(at("OB_AirBodyTweakY") < at("OB_ObjectMvZ") && at("OB_ObjectMvZ") + 1 == at("OB_ObjectMvX") &&
                  at("OB_ObjectMvX") + 1 == at("OB_ObjectMvRot") && at("OB_ObjectMvRot") < at("ToggleOffBoardState") &&
                  at("ToggleOffBoardState") < with.size(),
              "object move: Fill order");
        check(!has(produce_offboard_discrete(derived(w), 0, false), "OB_ObjectMvZ"), "object move: absent without curves");
    }
}

void gameplay_map() {
    // table_is_the_retail_registration_order
    const std::array<std::string_view, 24> slots{"DPadU", "DPadD", "DPadL", "DPadR", "Start", "Back", "LStick", "RStick",
                                                 "LBumper", "RBumper", "LTrigger", "RTrigger", "A", "B", "X", "Y",
                                                 "LStickR", "LStickL", "LStickU", "LStickD", "RStickR", "RStickL", "RStickU", "RStickD"};
    const std::array<std::vector<std::size_t>, 18> pad_slots{{{16, 17}, {18, 19}, {6}, {20, 21}, {22, 23}, {7}, {10}, {11},
                                                              {8}, {9}, {0}, {1}, {2}, {3}, {14}, {15}, {12}, {13}}};
    for (std::size_t i = 0; i < gameplay_actions.size(); ++i) {
        const auto& action = gameplay_actions[i];
        check(action.id == 64 + i && action_by_key(action.key) == &action, "registration order and keys");
        std::vector<std::size_t> used;
        std::string_view e = action.expression;
        while (true) {
            const auto dash = e.find('-');
            const auto part = e.substr(0, dash);
            used.push_back(static_cast<std::size_t>(std::find(slots.begin(), slots.end(), part) - slots.begin()));
            if (dash == std::string_view::npos) break;
            e.remove_prefix(dash + 1);
        }
        check(used == pad_slots[i], "expression reads the from_pad slot");
    }
    // Each expression's slot matches GameplayActions::from_pad.
    for (std::size_t slot = 0; slot < 24; ++slot) {
        std::vector<std::array<std::uint32_t, 4>> records(24, std::array<std::uint32_t, 4>{});
        records[slot][0] = word(1.0f);
        const auto actions = GameplayActions::from_pad(Pad::from_records(records));
        for (std::size_t i = 0; i < 18; ++i) {
            const auto& u = pad_slots[i];
            const float expected = u[0] == slot ? 1.0f : (u.size() == 2 && u[1] == slot ? -1.0f : 0.0f);
            check(actions.values()[i] == expected, "from_pad slot mapping");
        }
    }
    // neutral_input_publishes_no_button_intents
    const auto neutral = listener_names({});
    for (const auto n : {"Brake", "Pushing", "Dismount", "GrabWorld", "ToggleOffBoardState", "OB_Jump"})
        check(!neutral.contains(n), "neutral has no button intents");
    // sticks_reach_steering_tricks_manuals_and_grinds
    reaches({{64, 0.8f}}, {"BodySpin", "KickTurn", "GrindBalanceX", "PhysGrindTranslation", "WipeoutControlX"}, "left X reach");
    reaches({{65, 0.8f}}, {"WipeoutControlY"}, "left Y reach");
    reaches({{67, 0.8f}}, {"TweakX", "BoardAdjustAngle", "HandPlantTweakX", "OB_LookAtX"}, "right X reach");
    reaches({{68, 0.8f}}, {"Manual", "TweakY", "HandPlantTweakY", "OB_LookAtY", "PhysGrindUpDown"}, "right Y reach");
    reaches({{68, -0.95f}}, {"Manual", "ManualBrake"}, "manual brake reach");
    // stick_clicks_and_full_triggers_together_request_a_bail
    const std::vector<std::pair<std::uint32_t, float>> all{{66, 1.0f}, {69, 1.0f}, {70, 1.0f}, {71, 1.0f}};
    reaches(all, {"WipeOutRequest"}, "bail request");
    for (std::size_t skip = 0; skip < 4; ++skip) {
        std::vector<std::pair<std::uint32_t, float>> partial;
        for (std::size_t i = 0; i < 4; ++i)
            if (i != skip) partial.push_back(all[i]);
        check(!added(partial).contains("WipeOutRequest"), "partial bail chord");
    }
    reaches({{69, 1.0f}}, {"OB_DoAirBodyTweak"}, "RS click air body tweak");
    // triggers_are_grabs_crouch_and_board_drop_or_throw
    reaches({{70, 1.0f}}, {"LeftGroundGrab", "LeftAirGrab", "Crouch", "OB_DropBoard", "OB_RetrieveBoard"}, "LT reach");
    reaches({{71, 1.0f}}, {"RightGroundGrab", "RightAirGrab", "Crouch", "OB_ThrowBoard", "WipeOutPushOff"}, "RT reach");
    const auto half = added({{70, 0.5f}});
    check(half.contains("LeftAirGrab") && !half.contains("LeftGroundGrab") && !half.contains("OB_DropBoard"), "partial LT");
    // bumpers_grab_the_world_and_gate_dpad_and_board_toggle
    reaches({{73, 1.0f}}, {"GrabWorld", "DarkCatch", "NewDarkCatch", "OB_DoAirBodyTweak"}, "RB reach");
    check(!added({{72, 1.0f}}).contains("GrabWorld"), "LB no GrabWorld");
    for (const std::uint32_t bumper : {72u, 73u}) check(!added({{bumper, 1.0f}, {74, 1.0f}}).contains("GestureUpStart"), "bumper gates dpad");
    check(!added({{72, 1.0f}, {79, 1.0f}}).contains("ToggleOffBoardState"), "LB gates toggle");
    check(!added({{72, 1.0f}, {73, 1.0f}}).contains("GrabWorld"), "both bumpers keep LB");
    // dpad_publishes_gesture_starts_and_holds
    for (const auto& [id, direction] : {std::pair<std::uint32_t, std::string>{74, "Up"}, {75, "Down"}, {76, "Left"}, {77, "Right"}}) {
        const auto got = added({{id, 1.0f}});
        const std::string start = "Gesture" + direction + "Start", held = "Gesture" + direction + "Held";
        check(got.contains(start) && got.contains(held), "dpad start and held");
    }
    // face_buttons_push_brake_dismount_and_leave_the_board
    reaches({{78, 1.0f}}, {"LeftPush", "Pushing", "NewPush", "HandPlantOneFootLeft", "OB_Jump", "WipeOutRecover"}, "X reach");
    reaches({{79, 1.0f}}, {"ToggleOffBoardState", "NewToggleOffBoardState"}, "Y reach");
    reaches({{80, 1.0f}}, {"RightPush", "Pushing", "NewPush", "HandPlantOneFootRight", "OB_Sprint", "WipeOutRecover"}, "A reach");
    reaches({{81, 1.0f}}, {"Brake", "Dismount", "NewDismount", "DarkCatch", "HandPlantDismount"}, "B reach");
    check(!added({{80, 1.0f}, {81, 1.0f}}).contains("OB_Sprint"), "B blocks sprint");
}

// ---- tests/manual_input_animation.rs (intent half) ----
std::vector<Intent> manual_intents(float x, float y, std::uint32_t flags) {
    Words w{};
    w[9] = word(x);
    w[10] = word(y);
    return produce_manual(derived(w), flags);
}
void manual() {
    for (const float sign : {-1.0f, 1.0f}) {
        const auto result = manual_intents(0.3f, sign * 0.4f, 0);
        check(result.size() == 1 && result[0].name == "Manual" && std::fabs(result[0].value - sign * 0.5f) < 1e-6f,
              "radial magnitude with Y sign");
        check(manual_intents(0.3f, sign * 0.4f, 1u << 9).empty(), "bit 9 suppresses manual");
        check(manual_intents(0.3f, sign * 0.4f, 1u << 8) == result, "bit 8 does not");
    }
    check(manual_intents(0.0f, -0.0f, 0).empty() && manual_intents(0.5f, 0.0f, 0).empty(), "no manual without Y");
    check(manual_intents(0.0f, 0.9f, 0).size() == 1, "strict brake threshold");
    for (const auto& c : {std::array<float, 3>{0.0f, 1.0f, 1.0f}, {0.0f, -1.0f, -1.0f}, {1.0f, 0.0f, -1.0f}}) {
        const auto result = manual_intents(c[0], c[1], 0);
        const auto* brake = find(result, "ManualBrake");
        check(brake && std::fabs(brake->value - c[2]) < 1e-6f, "brake sign rule");
        check(has(result, "Manual") == (c[1] != 0.0f), "manual presence");
    }
}

// ---- tests/tailwalk_input.rs ----
void tailwalk() {
    const MagnitudeHeldSettings settings{0.5f, 0.5f};
    {   // alternate_double_push_route_publishes_required_action_graph_inputs
        Pad pad;
        DerivedControllerInput controller;
        controller.initialize();
        for (const std::uint16_t buttons : {std::uint16_t{0}, std::uint16_t{0x5000}}) {
            pad.update(convert_xbox({buttons, {255, 0}, {0, 0}, {0, 32767}}, 0));
            auto map = GameplayActions::from_pad(pad);
            controller.update(map, 1.0f / 60.0f, false, false, settings);
            const auto t = produce_trick(controller);
            check(has(t, "LeftAirGrab"), "tailwalk LeftAirGrab");
            check(find(t, "BoardAdjustMag") && find(t, "BoardAdjustMag")->value > 0.0f, "tailwalk BoardAdjustMag");
            check(find(t, "BoardAdjustAngle") && std::fabs(find(t, "BoardAdjustAngle")->value) >= 2.355f, "tailwalk angle");
            const auto push = produce_riding(controller, 0, {});
            check(has(push, "LeftPush") == (buttons == 0x5000) && has(push, "RightPush") == (buttons == 0x5000),
                  "double push on second tick");
        }
        const auto blocked = produce_riding(controller, 1u << 6, {});
        check(!has(blocked, "LeftPush") && !has(blocked, "RightPush"), "double push suppression");
    }
    {   // tailwalk_b_button_publishes_dismount_hold_and_press_edge
        Pad pad;
        pad.update(convert_xbox({0x2000, {255, 0}, {0, 0}, {0, 32767}}, 0));
        DerivedControllerInput controller;
        controller.initialize();
        auto map = GameplayActions::from_pad(pad);
        controller.update(map, 1.0f / 60.0f, false, false, settings);
        check((controller.words()[13] & (1u << 20)) != 0, "B bit 20");
        const auto t = produce_trick(controller);
        const auto r = produce_riding(controller, 0, {});
        check(find(t, "Dismount") && find(t, "Dismount")->value == 1.0f, "Dismount");
        check(find(t, "NewDismount") && find(t, "NewDismount")->value == 1.0f, "NewDismount");
        check(!has(r, "Dismount") && !has(r, "LeftPush") && !has(r, "RightPush"), "riding has no dismount");
        using Step = std::tuple<std::uint16_t, bool, bool>;
        const std::array<Step, 4> steps{Step{std::uint16_t{0x2000}, true, false}, Step{std::uint16_t{0}, false, false},
                                        Step{std::uint16_t{0x2000}, true, true}, Step{std::uint16_t{0x0200}, false, false}};
        for (const auto& [buttons, held, edge] : steps) {
            pad.update(convert_xbox({buttons, {255, 0}, {0, 0}, {0, 32767}}, 0));
            auto m = GameplayActions::from_pad(pad);
            controller.update(m, 1.0f / 60.0f, false, false, settings);
            const auto intents = produce_trick(controller);
            check(has(intents, "Dismount") == held && has(intents, "NewDismount") == edge, "pad debounce dismount");
        }
    }
}

// ---- gesture_mapping.rs ----
void gesture_mapping() {
    {   // tre_flip_uses_original_mirror_mapping_and_presence_not_strength
        IntentMap ag;
        ag.insert("360Flip", 0.0f);
        check(select_trick(GestureGroup::Square, ag, false) == std::optional<std::string_view>("360Flip"), "tre flip");
        check(select_trick(GestureGroup::Square, ag, true) == std::optional<std::string_view>("Laserflip"), "mirrored tre");
        ag.insert("DontMirrorTrick", 0.0f);
        check(select_trick(GestureGroup::Square, ag, true) == std::optional<std::string_view>("360Flip"), "DontMirrorTrick");
    }
    {   // first_update_retains_launch_intent_then_successor_is_cleaned_on_exit
        IntentMap ag, mg;
        ag.insert("Kickflip", 1.0f);
        const auto apply = [&](const std::vector<MotionIntentWrite>& writes) {
            for (const auto& w : writes) {
                if (w.kind == MotionIntentWrite::Kind::Set) mg.insert(w.name, w.value);
                else mg.remove(w.name);
            }
        };
        TrickFromGesture state;
        apply(state.begin(GestureGroup::Square, std::nullopt, ag, false));
        apply(state.update());
        check(mg.contains("Kickflip"), "first update keeps launch intent");
        apply(state.update());
        check(!mg.contains("Kickflip") && mg.contains("KickflipHold"), "successor swap");
        apply(state.end());
        check(mg.empty(), "end cleans up");
    }
    std::size_t rows = 0;
    for (std::size_t g = 0; g < 7; ++g) rows += gesture_mapping_table(static_cast<GestureGroup>(g)).size();
    check(rows == 270, "all 270 map inserts");
    check(parse_gesture_group("90Tail") == GestureGroup::Tail90 && throws([] { (void)parse_gesture_group("square"); }),
          "case-sensitive group parse");
    IntentMap ag;
    ag.insert("90_Kickflip", 1.0f);
    check(gesture_group_has_intent(GestureGroup::Tail90, ag) && !gesture_group_has_intent(GestureGroup::Square, ag),
          "rotated keys only in their group");
    check(intent_key("kickflip") == intent_key("KICKFLIP"), "intent keys fold case");
    // Two flicks completing in one tick: TU3's Fill inserts with hash_map::insert, so the first one's GestureSpeed stays.
    {
        const auto slow = parse_gesture_patterns("global_tolerance_dist 0.4\npattern Slow\ntolerance_dist 0.4\ncoord 0 -1\ncoord 0 1\n");
        const auto fast = parse_gesture_patterns("global_tolerance_dist 0.4\npattern Fast\ntolerance_dist 0.4\ncoord 1 0\ncoord 0 1\n");
        GestureInput input({{1u, slow}, {1u, fast}}, {10, 10});
        IntentMap map2;
        std::vector<PublishedIntent> out;
        std::vector<GestureEvent> events;
        // PAT +y = pulled down (input Y negated): up 4 ticks (Slow starts), right (Fast starts), centre, down: both complete
        const std::array<std::array<float, 2>, 7> line{{{0.f, 1.f}, {0.f, 1.f}, {0.f, 1.f}, {0.f, 1.f}, {1.f, 0.f}, {0.f, 0.f}, {0.f, -1.f}}};
        for (const auto& s : line) {
            map2.clear();
            out.clear();
            events = input.publish({{{0.f, 0.f}, s}}, 0, 0, 0, map2, out);
        }
        check(events.size() == 2 && events[0].name == "Slow" && events[0].strength < 1.f && events[1].strength == 1.f &&
                  map2.contains("Fast") && map2.get("GestureSpeed") == std::optional<float>(events[0].strength),
              "two flicks in one tick: the first one's GestureSpeed");
    }
}

// ---- graph_intents.rs / body_flip_signal.rs / animation_packet.rs / misc ----
void graph_intents() {
    check(apply_filter(0.25f, 3) == 0.75f && apply_filter(-0.25f, 3) == -0.75f, "one-minus filter");
    check(apply_filter(-0.5f, 4) == 0.0f && apply_filter(2.0f, 4) == 1.0f, "clamp01 filter");
    check(filter_chain(0.5f, {1, 0, 1, 1}, std::nullopt) == 0.5f, "missing stance bypasses filters");
    check(filter_chain(0.5f, {1, 0, 1, 99}, std::pair{true, true}) == 0.5f, "fakie negate twice, kind > 7 skipped");
    const CreateMgIntent once{false, std::nullopt, 2.0f, {0, 0, 0, 0}};
    bool created = false;
    check(once.enter(created, 1.5f, std::pair{false, false}) == IntentMutation::set(3.0f) && created, "enter scales");
    check(once.update(created, 1.5f, std::pair{false, false}) == IntentMutation::none(), "first update keeps");
    check(once.update(created, 1.5f, std::pair{false, false}) == IntentMutation::remove(), "later update removes");
    const CreateMgIntent live{true, 7.0f, 1.0f, {0, 0, 0, 0}};
    check(live.update(created, std::nullopt, std::nullopt) == IntentMutation::set(7.0f), "default value");
    std::vector<float> sinks;
    attach_intent(2.0f, true, [&](float v) { sinks.push_back(v); }, [&](float v) { sinks.push_back(-v); });
    check(sinks == std::vector<float>{2.0f, -2.0f}, "attach intent sink order");
    BodyFlipSignal flip;
    const BodyFlipSettings settings{0.5f, 0.25f};
    flip.begin(settings);
    check(!flip.update({true, false}, 0, 0.1f, settings), "no takeoff outside category 2");
    check(flip.update({false, false}, 2, 0.1f, settings) == std::optional<std::size_t>(0), "gesture + takeoff window");
    ProcessedPacketFields out{};
    out.flags_2468 = 0xffff'ffffu;
    AnimationPacketFields source{};
    source.stance_byte = 2; // low bit 0
    source.flags_10375_10496_10784 = {1, 0, 3};
    source.flag_10371 = 1;
    publish_animation_packet(source, out);
    check(out.flags_2468 == (0xffff'ffffu & ~(1u << 20) & ~(1u << 2)) && out.flags_2476 == (1u << 20), "packet bits");
    // Point graph endpoints and slope-first interpolation.
    const PointGraph<3> g{{0.0f, 1.0f, 1.0f}, {0.0f, 2.0f, 5.0f}};
    check(g.evaluate(-1.0f) == 0.0f && g.evaluate(0.5f) == 1.0f && g.evaluate(1.0f) == 5.0f && g.evaluate(NAN) == 5.0f,
          "point graph");
    check(std::fabs(native_atan(1.0f) - std::numbers::pi_v<float> / 4.0f) < 1e-6f, "native atan");
    check(std::fabs(native_sin(1.0f) - std::sin(1.0f)) < 1e-6f, "native sin");
    check(std::fabs(turn_remap_cosine(1.0f) - std::cos(1.0f)) < 1e-6f, "remap cosine");
    // Xbox conditioning: radial 0.25 deadzone rescaled to full deflection.
    const auto pad = convert_xbox({0, {255, 0}, {0, 0}, {0, 32767}}, 0);
    check(std::fabs(pad[10] - 1.0f) < 1e-6f && std::fabs(pad[22] - 1.0f) < 1e-6f && pad[23] == 0.0f, "xbox conversion");
    check(convert_xbox({0, {0, 0}, {8000, 0}, {0, 0}}, 0)[16] == 0.0f, "inside radial deadzone");
    check(convert_xbox({0, {255, 255}, {0, 0}, {0, 32767}}, 1)[10] == 0.0f, "device byte 13 clears triggers");
}

void bumper_arbitration() {
    // 82598FE0: both bumpers on a fresh press keep LB (bit 29), drop RB (bit 28);
    // with a prior single bumper and state 502/104 the prior one is kept.
    struct Map final : ActionMap {
        std::array<float, 18> v{};
        float value(std::uint32_t a) override { return v[a - 64]; }
        std::uint8_t state(std::uint32_t a) override { return v[a - 64] != 0.0f ? 1 : 0; }
    } map;
    map.v[72 - 64] = 1.0f;
    map.v[73 - 64] = 1.0f;
    RawControllerInput previous, current;
    current.update(previous, map, false, false);
    check((current.words()[6] & (3u << 28)) == (1u << 29), "fresh double bumper keeps LB");
    RawControllerInput prior(std::array<std::uint32_t, 7>{0, 0, 0, 0, 0, 0, 1u << 28});
    RawControllerInput kept;
    kept.update(prior, map, true, false);
    check((kept.words()[6] & (3u << 28)) == (1u << 28), "prior RB kept with state 502");
}
} // namespace

int main() {
    controller_startup();
    history();
    gesture_recognizer();
    gesture_patterns();
    gameplay_gestures();
    trick();
    anticipation();
    steering();
    riding();
    grind();
    offboard();
    object_move();
    gameplay_map();
    manual();
    tailwalk();
    gesture_mapping();
    graph_intents();
    bumper_arbitration();
    if (failures != 0) {
        std::printf("FAILED %d of %d input checks\n", failures, checks);
        return 1;
    }
    std::printf("PASS %d input checks (Rust reference unit-test ports; synthetic, no game data)\n", checks);
    return 0;
}
