// Data-backed checks for the input port (owned stock data; never committed):
//   --stock ASSET_ROOT            stock PAT parse + the reference's ignored
//                                 gesture_input.rs stock test (360 flip).
//   --rust-parity ASSET_ROOT DIR  regenerate the per-tick trace for
//                                 DIR/scenarios.txt and compare it line by line
//                                 with DIR/rust-trace.txt (tools/input_reference).
//   --write-trace ASSET_ROOT SCENARIOS NEW_OUT
//   --evaluate-gesture-corpus IN NEW_OUT   SK3GST01 -> SK3GSO01 (format of
//                                 tests/gesture_tests.cpp) for the out-of-process
//                                 cross-check against skate3::research.
//   --compare-gesture-logs A B    word-exact comparison of two SK3GSO01 logs.
#include "skate3/anim/input/animation_packet.hpp"
#include "skate3/anim/input/gesture.hpp"
#include "skate3/anim/input/graph_intents.hpp"
#include "skate3/anim/input/listener.hpp"
#include "skate3/anim/input/native_math.hpp"
#include "skate3/anim/input/turning.hpp"
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace skate3::anim::input;
namespace fs = std::filesystem;

namespace {
std::string hex(float v) {
    char b[16];
    std::snprintf(b, sizeof b, "%08x", word(v));
    return b;
}
std::string hex32(std::uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%08x", v);
    return b;
}
std::string lowhex(std::uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%x", v);
    return b;
}
std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) throw std::runtime_error("Cannot read " + p.string());
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}
fs::path joystick_dir(const fs::path& root) { return root / "private" / "stock" / "data" / "joystick"; }

// ---- --stock ----
int stock(const fs::path& root) {
    unsigned checks = 0;
    const auto require = [&](bool ok, const char* why) {
        ++checks;
        if (!ok) throw std::runtime_error(why);
    };
    std::size_t total = 0;
    for (const auto& [stick, file] : stock_gesture_files) {
        const auto patterns = load_gesture_patterns(joystick_dir(root) / std::string(file));
        total += patterns.size();
        require(!patterns.empty(), "stock PAT file has patterns");
    }
    require(total == 78 * 3 + 21 + 14 + 10 + 6, "stock pattern count 285");
    // gesture_input.rs stock_360_gesture_reaches_native_square_mapping.
    GestureInput input = GestureInput::load(joystick_dir(root), {retail_recognizer_maximum_misses, retail_recognizer_maximum_misses});
    std::vector<std::array<float, 2>> points;
    for (const auto& p : input.recognizers()[0].second.patterns())
        if (p.name == "360Flip") {
            points = p.points;
            break;
        }
    require(!points.empty(), "skater.pat has 360Flip");
    IntentMap ag;
    std::vector<PublishedIntent> published;
    input.publish({}, 0, 0, 100, ag, published);
    for (int i = 0; i < 30; ++i) {
        ag.clear();
        input.publish({{{0.0f, 0.0f}, {points[0][0], -points[0][1]}}}, 0, 0, 100, ag, published);
        require(!ag.contains("Trick"), "holding the scoop start does not trick");
    }
    for (std::size_t i = 1; i < points.size(); ++i) {
        ag.clear();
        input.publish({{{0.0f, 0.0f}, {points[i][0], -points[i][1]}}}, 0, 0, 100, ag, published);
    }
    require(ag.contains("360Flip"), "authored scoop reaches 360Flip through all seven recognisers");
    require(select_trick(GestureGroup::Square, ag, false) == std::optional<std::string_view>("360Flip"), "Square maps 360Flip");
    require(ag.get("GestureSpeed") == std::optional<float>(1.0f), "full gesture speed");
    // Stock right-stick down-then-up flick is an Ollie (research/GESTURES.md).
    GestureInput ollie = GestureInput::load(joystick_dir(root), {10, 10});
    const auto& o = ollie.recognizers()[0].second.patterns()[0].points;
    IntentMap m;
    ollie.publish({}, 0, 0, 100, m, published);
    ollie.publish({{{0.0f, 0.0f}, {o[0][0], -o[0][1]}}}, 0, 0, 100, m, published);
    m.clear();
    ollie.publish({{{0.0f, 0.0f}, {o[1][0], -o[1][1]}}}, 0, 0, 100, m, published);
    require(m.contains("Ollie") && m.contains("Trick"), "stock down-up flick is Ollie");
    std::printf("PASS %u stock input checks (%zu stock patterns; owned data, not Xbox captures)\n", checks, total);
    return 0;
}

// ---- deterministic kernel corpus (identical generator in main.rs) ----
struct Rng {
    std::uint32_t s;
    std::uint32_t next() {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        return s;
    }
    float unit() { return static_cast<float>(next() >> 8) / 16777216.0f; }
    float range(float lo, float hi) {
        const float u = unit();
        return lo + u * (hi - lo);
    }
    std::uint32_t below(std::uint32_t n) { return next() % n; }
    bool flip(std::uint32_t n = 2) { return below(n) == 0; }
    template <std::size_t N>
    PointGraph<N> graph(float lo, float hi, float ylo, float yhi) {
        PointGraph<N> g;
        float acc = lo;
        for (auto& slot : g.x) {
            if (below(6) != 0) acc += range(0.0f, (hi - lo) / static_cast<float>(N));
            slot = acc;
        }
        for (auto& v : g.y) v = range(ylo, yhi);
        return g;
    }
    TurnRemap remap() {
        TurnRemap m;
        m.magnitude = graph<16>(0.0f, 3.2f, 0.0f, 1.5f);
        m.angle = graph<16>(0.0f, 3.2f, -1.0f, 4.0f);
        m.angle_offset = range(-1.0f, 1.0f);
        return m;
    }
    std::optional<float> optional_value() {
        const bool present = flip();
        const float v = range(-1.0f, 1.0f);
        return present ? std::optional<float>(v) : std::nullopt;
    }
};

void kernels(std::vector<std::string>& out) {
    Rng r{0x1234'5678u};
    const float specials[] = {0.0f, -0.0f, 1.0f, -1.0f, 1e-5f, -1e-5f, 1e30f, -1e30f, INFINITY, -INFINITY, 3e38f, 0.268f};
    for (const float v : specials) out.push_back("KA " + hex(v) + " " + hex(native_atan(v)));
    for (int i = 0; i < 4000; ++i) {
        const float v = r.range(-20.0f, 20.0f);
        out.push_back("KA " + hex(v) + " " + hex(native_atan(v)));
        const float a = r.range(-60.0f, 60.0f);
        out.push_back("KS " + hex(a) + " " + hex(native_sin(a)));
    }
    for (int i = 0; i < 500; ++i) {
        const auto g = r.graph<8>(-1.0f, 3.0f, -2.0f, 2.0f);
        std::string line = "KP";
        for (int k = 0; k < 8; ++k) line += " " + hex(g.evaluate(r.range(-1.5f, 3.5f)));
        out.push_back(line);
    }
    const auto pick = [](Rng& rng) -> std::int16_t {
        if (rng.below(5) == 0) {
            constexpr std::int16_t table[] = {INT16_MIN, INT16_MAX, 0, -1, 1};
            return table[rng.below(5)];
        }
        return static_cast<std::int16_t>(static_cast<std::uint16_t>(rng.next() >> 16));
    };
    for (int k = 0; k < 4000; ++k) {
        XboxState state;
        state.buttons = static_cast<std::uint16_t>(r.next() >> 16);
        state.triggers[0] = static_cast<std::uint8_t>(r.next() >> 24);
        state.triggers[1] = static_cast<std::uint8_t>(r.next() >> 24);
        state.left[0] = pick(r);
        state.left[1] = pick(r);
        state.right[0] = pick(r);
        state.right[1] = pick(r);
        std::string line = "KX";
        for (const float v : convert_xbox(state, k % 7 == 0 ? 1 : 0)) line += " " + hex(v);
        out.push_back(line);
    }
    Pad pad;
    for (int k = 0; k < 2000; ++k) {
        const std::uint32_t n = r.below(30);
        std::vector<float> values;
        for (std::uint32_t i = 0; i < n; ++i) values.push_back(r.below(3) == 0 ? r.range(0.0f, 1.0f) : static_cast<float>(r.below(2)));
        pad.update(values);
        std::string line = "KD " + std::to_string(pad.count());
        for (const auto& rec : pad.records())
            line += " " + lowhex(rec[0]) + "." + lowhex(rec[1]) + "." + lowhex(rec[2]) + "." + lowhex(rec[3]);
        out.push_back(line);
    }
    for (int k = 0; k < 4000; ++k) {
        std::array<std::uint32_t, 26> words{};
        words[7] = word(r.range(-1.0f, 1.0f));
        words[8] = word(r.range(-1.0f, 1.0f));
        std::array<float, 4> forward{};
        forward[0] = r.range(-2.0f, 2.0f);
        forward[1] = r.range(-2.0f, 2.0f);
        forward[2] = r.range(-2.0f, 2.0f);
        forward[3] = r.range(-1.0f, 1.0f);
        std::array<float, 4> correction{};
        correction[0] = r.range(-1.0f, 1.0f);
        correction[1] = r.range(-1.0f, 1.0f);
        correction[2] = r.range(-1.0f, 1.0f);
        const bool has = r.flip();
        OffboardAnalogObservation observation{forward, has ? std::optional(correction) : std::nullopt};
        const auto o = produce_offboard_analog(DerivedControllerInput(words), observation);
        out.push_back("KO " + hex(o[0].value) + " " + hex(o[1].value) + " " + hex(o[2].value) + " " + hex(o[3].value));
    }
    for (int k = 0; k < 4000; ++k) {
        const float value = r.range(-4.0f, 4.0f);
        std::array<std::uint32_t, 4> filters{};
        for (auto& f : filters) f = r.below(10);
        std::optional<std::pair<bool, bool>> stance;
        if (r.below(3) != 0) {
            const bool fakie = r.flip();
            const bool mirror = r.flip();
            stance = std::pair{fakie, mirror};
        }
        CreateMgIntent handler;
        handler.on_update = r.flip();
        const bool has_default = r.flip();
        const float default_value = r.range(-1.0f, 1.0f);
        handler.default_value = has_default ? std::optional(default_value) : std::nullopt;
        handler.scale = r.range(-2.0f, 2.0f);
        handler.filters = filters;
        bool created = r.flip();
        const std::optional<float> action = r.flip() ? std::optional(value) : std::nullopt;
        const auto m = [](IntentMutation x) {
            return x.kind == IntentMutation::Kind::None ? std::string("n")
                   : x.kind == IntentMutation::Kind::Remove ? std::string("r") : hex(x.value);
        };
        const auto a = m(handler.enter(created, action, stance));
        const auto b = m(handler.update(created, action, stance));
        const auto c = m(handler.update(created, action, stance));
        out.push_back("KF " + hex(filter_chain(value, filters, stance)) + " " + a + " " + b + " " + c);
    }
    for (int k = 0; k < 200; ++k) {
        BodyFlipSettings settings;
        settings.gesture_window = r.range(0.0f, 0.5f);
        settings.takeoff_window = r.range(0.0f, 0.5f);
        BodyFlipSignal state;
        state.begin(settings);
        std::string line = "KB";
        for (int i = 0; i < 24; ++i) {
            std::array<bool, 2> present{};
            present[0] = r.below(4) == 0;
            present[1] = r.below(4) == 0;
            const std::uint32_t category = r.below(4);
            const float dt = r.range(0.0f, 0.1f);
            const auto s = state.update(present, category, dt, settings);
            line += s ? " " + std::to_string(*s) : std::string(" -");
        }
        out.push_back(line);
    }
    for (int k = 0; k < 500; ++k) {
        const TurnRemap m = r.remap();
        std::string line = "KR";
        for (int i = 0; i < 8; ++i) {
            std::array<float, 2> input{};
            input[0] = r.range(-1.5f, 1.5f);
            input[1] = r.range(-1.5f, 1.5f);
            for (const float v : m.apply(input)) line += " " + hex(v);
        }
        out.push_back(line);
    }
    for (int k = 0; k < 50; ++k) {
        turn_conditioner::Settings settings;
        for (auto& row : settings.filter_coefficients)
            for (auto& v : row) v = r.range(0.0f, 1.0f);
        settings.input_curve = r.graph<8>(0.0f, 1.0f, -1.0f, 1.0f);
        settings.quickness_curve = r.graph<8>(0.0f, 1.0f, -0.5f, 1.5f);
        settings.speed_curve = r.graph<8>(0.0f, 20.0f, 0.0f, 1.0f);
        settings.smoothing_curve = r.graph<4>(0.0f, 1.0f, 0.0f, 1.0f);
        for (auto& v : settings.parameters) v = r.range(0.05f, 2.0f);
        turn_conditioner::State state;
        for (int step = 0; step < 64; ++step) {
            if (step == 40) state.reset_history();
            turn_conditioner::Input input;
            input.body_160 = r.range(0.0f, 20.0f);
            input.body_176 = r.range(0.0f, 1.0f);
            input.bundle_36_field_160 = r.range(-3.0f, 3.0f);
            input.bundle_32_field_264 = r.range(-1.0f, 1.0f);
            input.animation_152 = static_cast<std::uint8_t>(r.below(2));
            input.animation_156 = static_cast<std::uint8_t>(r.below(2));
            const auto o = turn_conditioner::update(state, input, settings);
            std::string line = "KT";
            for (const float v : o) line += " " + hex(v);
            for (const float v : state.history) line += " " + hex(v);
            for (const auto& f : state.filters)
                for (const float v : f) line += " " + hex(v);
            out.push_back(line);
        }
    }
    for (int k = 0; k < 50; ++k) {
        set_turning::Settings settings;
        settings.remaps[0] = r.remap();
        settings.remaps[1] = r.remap();
        settings.speed_tuck = r.graph<8>(0.0f, 10.0f, 0.0f, 1.0f);
        settings.blend = r.graph<8>(0.0f, 1.0f, 0.0f, 1.0f);
        settings.speed_threshold = r.range(0.0f, 5.0f);
        settings.maximum_delta = r.range(0.0f, 0.5f);
        settings.override_turn = r.range(-1.0f, 1.0f);
        set_turning::State state;
        state.enter();
        set_turning::SlideLatch latch;
        for (int i = 0; i < 32; ++i) {
            switch (r.below(8)) {
            case 0: latch.set_candidate_enabled(r.flip()); break;
            case 1: { const bool right = r.flip(); const bool v = r.flip(); latch.set_start(right, v); break; }
            case 2: { const bool right = r.flip(); const bool v = r.flip(); latch.set_end(right, v); break; }
            case 3: latch.begin_slide(r.flip()); break;
            case 4: latch.grab(r.flip()); break;
            case 5: latch.reset(); break;
            default: { const bool right = r.flip(); const float dt = r.range(0.0f, 0.1f); latch.advance_elapsed(right, dt); break; }
            }
            set_turning::Physical physical;
            physical.field_32 = r.range(-1.0f, 1.0f);
            physical.field_36 = r.range(-1.0f, 1.0f);
            physical.field_52 = r.range(0.0f, 1.0f);
            physical.field_56 = r.range(-1.0f, 1.0f);
            physical.field_60 = r.range(0.0f, 1.0f);
            physical.body_168 = r.range(-10.0f, 10.0f);
            const bool s0 = r.flip();
            const bool s1 = r.flip();
            const float dt = r.range(0.0f, 0.05f);
            set_turning::Intents intents;
            intents.fakie_turn = r.optional_value();
            intents.mode_0_slide = r.optional_value();
            intents.mode_1_slide = r.optional_value();
            std::string line = "KU";
            set_turning::update(state, latch, physical, {s0, s1}, dt, settings, intents, [&](set_turning::Attribute a, float v) {
                line += " " + std::to_string(static_cast<unsigned>(a)) + "=" + hex(v);
            });
            line += " | " + hex(state.elapsed) + " " + hex(state.smoothed) + " " + std::to_string(state.mode) + " " +
                    (latch.captured_fakie() ? "1" : "0") + " " + (latch.should_leave(true) ? "1" : "0");
            for (const bool right : {false, true})
                line += " " + hex(latch.elapsed(right)) + "." + (latch.start(right) ? "1" : "0") + "." + (latch.end(right) ? "1" : "0");
            out.push_back(line);
        }
    }
    for (int k = 0; k < 500; ++k) {
        const auto b = [&] { return static_cast<std::uint8_t>(r.next() >> 24); };
        AnimationPacketFields source;
        source.stance_byte = b();
        source.timestep = r.range(0.0f, 1.0f);
        source.scalar_10388 = r.range(-1.0f, 1.0f);
        for (auto& f : source.flags_10375_10496_10784) f = b();
        for (auto& v : source.vector_10480) v = r.next();
        for (auto& row : source.matrix_10704)
            for (auto& v : row) v = r.next();
        source.byte_10768 = b();
        source.truck_tightness = r.range(0.0f, 1.0f);
        source.scalar_10792 = r.range(-1.0f, 1.0f);
        source.flag_10371 = b();
        ProcessedPacketFields o;
        o.flags_2468 = r.next();
        o.flags_2476 = r.next();
        publish_animation_packet(source, o);
        out.push_back("KK " + hex32(o.flags_2468) + " " + hex32(o.flags_2476) + " " + hex(o.timestep) + " " +
                      hex(o.scalar_2668) + " " + hex32(o.vector_1520[3]) + " " + hex32(o.matrix_1536[3][2]) + " " +
                      std::to_string(o.byte_1600) + " " + hex(o.truck_tightness) + " " + hex(o.scalar_2764));
    }
}

// ---- scenario trace ----
struct Scenario {
    ListenerContext context;
    bool mirrored{};
    std::vector<XboxState> ticks;
};

std::vector<Scenario> parse_scenarios(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    std::getline(in, line);
    if (line.rfind("SK3INPUTSCEN 1", 0) != 0) throw std::runtime_error("Bad scenario header");
    std::vector<Scenario> out;
    while (std::getline(in, line)) {
        if (line.empty() || line == "\r") continue;
        std::istringstream w(line);
        std::string tag, name;
        w >> tag >> name;
        if (tag != "S") throw std::runtime_error("Expected scenario line");
        std::vector<std::uint32_t> f;
        for (std::string token; w >> token;) f.push_back(static_cast<std::uint32_t>(std::stoul(token, nullptr, 16)));
        if (f.size() != 23) throw std::runtime_error("Bad scenario field count");
        Scenario s;
        auto& c = s.context;
        c.gesture_difficulty = f[0];
        c.actor_flags = f[1];
        c.physical_state = f[2];
        c.physical_capabilities_204 = f[3];
        c.air_reckoning_active = f[4] != 0;
        c.state_502 = f[5] != 0;
        c.state_104 = f[6] != 0;
        c.preferences = {f[7] != 0, f[8] != 0};
        c.timestep = bits(f[9]);
        c.magnitude_held = {bits(f[10]), 0.0f}; // reference PlayerControls::update
        c.reverse_wipeout_control_x = f[11] != 0;
        s.mirrored = f[12] != 0;
        if (f[13] != 0) {
            OffboardAnalogObservation o;
            o.effective_skeleton_z = {bits(f[14]), bits(f[15]), bits(f[16]), bits(f[17])};
            if (f[13] == 2) o.biped_correction = std::array<float, 4>{bits(f[18]), bits(f[19]), bits(f[20]), bits(f[21])};
            c.offboard_observation = o;
        }
        for (std::uint32_t t = 0; t < f[22]; ++t) {
            if (!std::getline(in, line)) throw std::runtime_error("Truncated scenario");
            std::istringstream tw(line);
            std::string ttag, buttons;
            int lt, rt, lx, ly, rx, ry;
            tw >> ttag >> buttons >> lt >> rt >> lx >> ly >> rx >> ry;
            if (ttag != "t" || !tw) throw std::runtime_error("Bad tick line");
            XboxState x;
            x.buttons = static_cast<std::uint16_t>(std::stoul(buttons, nullptr, 16));
            x.triggers = {static_cast<std::uint8_t>(lt), static_cast<std::uint8_t>(rt)};
            x.left = {static_cast<std::int16_t>(lx), static_cast<std::int16_t>(ly)};
            x.right = {static_cast<std::int16_t>(rx), static_cast<std::int16_t>(ry)};
            s.ticks.push_back(x);
        }
        out.push_back(std::move(s));
    }
    return out;
}

std::string map_line(std::string prefix, const IntentMap& map) {
    for (const auto& [key, value] : map.values()) {
        prefix += " ";
        for (std::size_t i = 0; i < 6; ++i) prefix += (i ? "." : "") + lowhex(key[i]);
        prefix += "=" + hex(value);
    }
    return prefix;
}

struct TraceStats {
    std::size_t ticks{}, trick_ticks{}, published{}, hold_ticks{};
};

std::vector<std::string> trace(const fs::path& root, const std::string& scenarios_text, TraceStats& stats) {
    const auto scenarios = parse_scenarios(scenarios_text);
    // Parse the seven stock files once; each scenario gets a fresh recogniser set.
    std::vector<std::pair<unsigned, std::vector<GesturePattern>>> files;
    for (const auto& [stick, file] : stock_gesture_files)
        files.emplace_back(stick, load_gesture_patterns(joystick_dir(root) / std::string(file)));
    constexpr std::array<std::string_view, 7> group_names{"Square", "Nose", "Tail", "90Nose", "90Tail", "N90Nose", "N90Tail"};
    std::vector<std::string> out;
    for (std::size_t index = 0; index < scenarios.size(); ++index) {
        const auto& scenario = scenarios[index];
        InputListener listener(GestureInput(files, {retail_recognizer_maximum_misses, retail_recognizer_maximum_misses}));
        PadInput pad;
        // ==== skate3-phys ==== the Rust reference has neither the PlayerInputData round trip nor the TU3 Fill's
        // NoInput / ExitGrind / AutoPumpAngle / AutoPumpMag intents (825999F0); compare everything else word for word.
        pad.set_player_input_round_trip(false);
        listener.set_rust_reference_trick_intents(true); // ==== bug-scan ==== the recording predates the TU3 trick rules
        struct Lifecycle {
            bool active{};
            unsigned age{};
            TrickFromGesture state;
            IntentMap mg;
        };
        std::array<Lifecycle, 7> lifecycles{};
        const auto apply = [](IntentMap& mg, const std::vector<MotionIntentWrite>& writes) {
            for (const auto& w : writes) {
                if (w.kind == MotionIntentWrite::Kind::Set) mg.insert(w.name, w.value);
                else mg.remove(w.name);
            }
        };
        for (std::size_t t = 0; t < scenario.ticks.size(); ++t) {
            auto actions = pad.tick({scenario.ticks[t], std::nullopt, std::nullopt, std::nullopt}, {}, 0);
            if (!actions) throw std::runtime_error("Pad history drained nothing");
            const TickIntents tick = listener.tick(*actions, scenario.context);
            ++stats.ticks;
            stats.published += tick.published.size();
            out.push_back("T " + std::to_string(index) + " " + std::to_string(t));
            std::string line = "C";
            for (const auto w : listener.controller().words()) line += " " + hex32(w);
            out.push_back(line);
            line = "P";
            bool trick = false, hold = false;
            const auto tu3_only = [](std::string_view n) {
                return n == "NoInput" || n == "ExitGrind" || n == "AutoPumpAngle" || n == "AutoPumpMag";
            };
            for (const auto& p : tick.published) {
                if (tu3_only(p.name)) continue;
                line += " " + p.name + "=" + hex(p.value);
                trick = trick || p.name == "Trick";
                hold = hold || p.name == "HoldPattern";
            }
            stats.trick_ticks += trick;
            stats.hold_ticks += hold;
            out.push_back(line);
            {
                IntentMap filtered = tick.action_intents;
                for (const auto n : {"NoInput", "ExitGrind", "AutoPumpAngle", "AutoPumpMag"}) filtered.remove(n);
                out.push_back(map_line("M", filtered));
            }
            line = "S";
            for (std::size_t g = 0; g < 7; ++g) {
                const auto group = parse_gesture_group(group_names[g]);
                const bool has = gesture_group_has_intent(group, tick.action_intents);
                const auto normal = select_trick(group, tick.action_intents, false);
                const auto mirrored = select_trick(group, tick.action_intents, true);
                line += " " + std::to_string(g) + ":" + (has ? "1" : "0") + ":" + std::string(normal.value_or("-")) + ":" +
                        std::string(mirrored.value_or("-"));
            }
            out.push_back(line);
            for (std::size_t g = 0; g < 7; ++g) {
                auto& l = lifecycles[g];
                const auto group = static_cast<GestureGroup>(g);
                if (!l.active && gesture_group_has_intent(group, tick.action_intents)) {
                    l.state = TrickFromGesture{};
                    apply(l.mg, l.state.begin(group, std::nullopt, tick.action_intents, scenario.mirrored));
                    apply(l.mg, l.state.update());
                    l.active = true;
                    l.age = 0;
                } else if (l.active) {
                    ++l.age;
                    if (l.age < 8) {
                        apply(l.mg, l.state.update());
                    } else {
                        apply(l.mg, l.state.end());
                        l.active = false;
                    }
                }
                out.push_back(map_line("X " + std::to_string(g), l.mg));
            }
        }
    }
    kernels(out);
    return out;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

// Two flicks in one tick: the Rust port overwrites GestureSpeed, TU3's hash_map::insert keeps the first one's (82472CD0; gesture.cpp).
// Puts TU3's rule into the reference: the published line keeps its first GestureSpeed, the map line after it reads that value.
void keep_first_gesture_speed(std::vector<std::string>& lines) {
    IntentMap one;
    one.insert("GestureSpeed", 0.f);
    const std::string published = " GestureSpeed=", stored = map_line("", one).substr(0, map_line("", one).size() - 8); // the map's encoded name
    std::string first;
    for (auto& line : lines) {
        if (line.rfind("P ", 0) == 0) {
            const auto at = line.find(published);
            first = at == std::string::npos ? "" : line.substr(at + published.size(), 8);
            if (at == std::string::npos) continue;
            for (auto next = line.find(published, at + 1); next != std::string::npos; next = line.find(published, at + 1))
                line.erase(next, published.size() + 8);
        } else if (const auto at = line.find(stored); line.rfind("M ", 0) == 0 && at != std::string::npos)
            line.replace(at + stored.size(), 8, first);
    }
}

int rust_parity(const fs::path& root, const fs::path& dir) {
    TraceStats stats;
    const auto cpp = trace(root, read_text(dir / "scenarios.txt"), stats);
    auto rust = split_lines(read_text(dir / "rust-trace.txt"));
    keep_first_gesture_speed(rust);
    // The Rust harness read the recogniser culling bytes from the stock db.
    if (fs::exists(dir / "probe.txt")) {
        const auto probe = read_text(dir / "probe.txt");
        if (probe.find("recognizer left_stick EA::Reflection::UInt8 0A") == std::string::npos ||
            probe.find("recognizer right_stick EA::Reflection::UInt8 0A") == std::string::npos)
            throw std::runtime_error("Stock recogniser misses differ from retail_recognizer_maximum_misses (10)");
        std::printf("stock recognizer misses: left 10, right 10 (probe.txt)\n");
    }
    std::map<std::string, std::pair<std::size_t, std::size_t>> by_kind; // prefix -> (lines, mismatches)
    std::size_t mismatches = 0;
    std::string first;
    const std::size_t n = std::max(cpp.size(), rust.size());
    for (std::size_t i = 0; i < n; ++i) {
        const std::string& a = i < cpp.size() ? cpp[i] : std::string("<missing>");
        const std::string& b = i < rust.size() ? rust[i] : std::string("<missing>");
        const std::string kind = (i < rust.size() ? b : a).substr(0, (i < rust.size() ? b : a).find(' '));
        auto& k = by_kind[kind];
        ++k.first;
        if (a != b) {
            ++k.second;
            ++mismatches;
            if (first.empty()) first = "line " + std::to_string(i + 1) + "\n  cpp:  " + a.substr(0, 400) + "\n  rust: " + b.substr(0, 400);
        }
    }
    for (const auto& [kind, counts] : by_kind)
        std::printf("  %-3s %8zu lines, %zu mismatched\n", kind.c_str(), counts.first, counts.second);
    std::printf("scenario ticks %zu, ticks with Trick %zu, with HoldPattern %zu, published intents %zu\n", stats.ticks,
                stats.trick_ticks, stats.hold_ticks, stats.published);
    if (mismatches != 0 || cpp.size() != rust.size()) {
        std::printf("FAIL %zu of %zu trace lines differ (cpp %zu, rust %zu lines)\n%s\n", mismatches, n, cpp.size(), rust.size(),
                    first.c_str());
        return 1;
    }
    std::printf("PASS %zu/%zu trace lines identical to the Rust reference\n", n, n);
    return 0;
}

// ---- SK3GST01 / SK3GSO01 (format of tests/gesture_tests.cpp) ----
void put(std::vector<std::uint8_t>& b, std::uint32_t w) {
    for (int i = 3; i >= 0; --i) b.push_back(static_cast<std::uint8_t>(w >> (8 * i)));
}
std::uint32_t get(const std::vector<std::uint8_t>& b, std::size_t& at) {
    const std::uint32_t w = (std::uint32_t(b.at(at)) << 24) | (std::uint32_t(b.at(at + 1)) << 16) |
                            (std::uint32_t(b.at(at + 2)) << 8) | b.at(at + 3);
    at += 4;
    return w;
}
std::vector<std::uint8_t> read_file(const fs::path& p) {
    std::ifstream file(p, std::ios::binary);
    if (!file) throw std::runtime_error("Cannot read " + p.string());
    return {std::istreambuf_iterator<char>(file), {}};
}
int evaluate_corpus(const fs::path& input, const fs::path& output) {
    if (fs::exists(output)) throw std::runtime_error("Refusing existing output file");
    const auto in = read_file(input);
    if (in.size() < 12 || std::memcmp(in.data(), "SK3GST01", 8) != 0) throw std::runtime_error("Bad gesture corpus");
    std::size_t at = 8;
    const auto n = get(in, at);
    const std::string pat(in.begin() + static_cast<std::ptrdiff_t>(at), in.begin() + static_cast<std::ptrdiff_t>(at + n));
    at += n;
    const auto patterns = parse_gesture_patterns(pat);
    const auto sequences = get(in, at), ticks = get(in, at);
    std::vector<std::uint8_t> out = {'S', 'K', '3', 'G', 'S', 'O', '0', '1'};
    put(out, sequences);
    put(out, ticks);
    std::size_t hits = 0, holds = 0;
    for (std::uint32_t s = 0; s < sequences; ++s) {
        const auto difficulty = get(in, at);
        GestureRecognizer r(patterns);
        for (std::uint32_t t = 0; t < ticks; ++t) {
            const float x = bits(get(in, at)), y = bits(get(in, at));
            const auto h = r.held({x, y});
            put(out, h ? static_cast<std::uint32_t>(*h) : 0xFFFF'FFFFu);
            const auto hit = r.sample({x, y}, {retail_recognizer_maximum_misses, difficulty});
            put(out, hit ? static_cast<std::uint32_t>(hit->pattern) : 0xFFFF'FFFFu);
            put(out, hit ? word(hit->strength) : 0u);
            put(out, hit ? word(hit->distance) : 0u);
            put(out, hit ? word(hit->elapsed) : 0u);
            hits += hit.has_value();
            holds += h.has_value();
        }
    }
    std::ofstream file(output, std::ios::binary);
    file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    std::printf("evaluated %u sequences x %u ticks: %zu recognitions, %zu held ticks\n", sequences, ticks, hits, holds);
    return 0;
}
int compare_logs(const fs::path& a, const fs::path& b) {
    const auto x = read_file(a), y = read_file(b);
    if (x.size() != y.size() || x.size() < 16 || std::memcmp(x.data(), "SK3GSO01", 8) != 0 ||
        std::memcmp(y.data(), "SK3GSO01", 8) != 0)
        throw std::runtime_error("Logs differ in size or format");
    std::size_t words = 0, differing = 0, recognitions = 0;
    for (std::size_t at = 16; at + 4 <= x.size(); at += 4) {
        std::size_t i = at, j = at;
        const auto u = get(x, i), v = get(y, j);
        ++words;
        differing += u != v;
        if (((at - 16) / 4) % 5 == 1 && u != 0xFFFF'FFFFu) ++recognitions;
    }
    std::printf("%zu words compared, %zu recognitions, %zu differing words\n", words, recognitions, differing);
    return differing == 0 ? 0 : 1;
}
} // namespace

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "--stock" && argc == 3) return stock(argv[2]);
        if (mode == "--rust-parity" && argc == 4) return rust_parity(argv[2], argv[3]);
        if (mode == "--write-trace" && argc == 5) {
            if (fs::exists(argv[4])) throw std::runtime_error("Refusing existing output file");
            TraceStats stats;
            const auto lines = trace(argv[2], read_text(argv[3]), stats);
            std::ofstream out(argv[4], std::ios::binary);
            for (const auto& l : lines) out << l << '\n';
            return 0;
        }
        if (mode == "--evaluate-gesture-corpus" && argc == 4) return evaluate_corpus(argv[2], argv[3]);
        if (mode == "--compare-gesture-logs" && argc == 4) return compare_logs(argv[2], argv[3]);
        std::cerr << "Usage: skate3_anim_input_reference_tests --stock ROOT | --rust-parity ROOT DIR | --write-trace ROOT "
                     "SCENARIOS NEW | --evaluate-gesture-corpus IN NEW | --compare-gesture-logs A B\n";
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
