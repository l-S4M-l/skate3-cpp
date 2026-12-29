// HOST input tests: the RPCS3 controller config reader / writer, the mapping math, the PlayStation pad report parsers and
// the profile lookup (research/RPCS3_INPUT_CONFIG.md, RPCS3_PAD_HANDLERS.md). Argument: tests/data/input_configs.
#include "skate3/input/pad_config.hpp"
#include "skate3/input/pad_mapping.hpp"
#if defined(_WIN32)
#include "skate3/input/pad_manager.hpp"
#include "skate3/input/pad_editor.hpp"
#include "skate3/input/winmm_guard.hpp"
#endif
#include "skate3/input/ps_pads.hpp"
#include "skate3/input/yaml_lite.hpp"

#include <chrono>
#include <cstdlib>
#include <thread>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

using namespace skate3::input;
using namespace skate3::input::pad;

namespace {

int failures = 0;
#define CHECK(condition)                                                                                   \
    do {                                                                                                   \
        if (!(condition)) {                                                                                \
            ++failures;                                                                                    \
            std::cerr << __FILE__ << ':' << __LINE__ << ": CHECK failed: " #condition << '\n';             \
        }                                                                                                  \
    } while (false)

std::filesystem::path data;

std::string read(const std::string& name) {
    std::ifstream in(data / name, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    std::string text = s.str();
    std::erase(text, '\r'); // a checkout with core.autocrlf gives CRLF files; RPCS3 writes LF
    return text;
}

InputConfig load(const std::string& name) {
    std::string error;
    auto config = parse_input_config(read(name), &error);
    if (!config) {
        std::cerr << name << ": " << error << '\n';
        ++failures;
        return {};
    }
    return *config;
}

bool has_warning(const InputConfig& c, std::string_view part) {
    for (const auto& w : c.warnings)
        if (w.find(part) != std::string::npos) return true;
    return false;
}

// Raw values for a PS handler from a synthetic report.
std::vector<std::uint16_t> ps_values(ps::Model model, Handler handler, const ps::Synthetic& s, bool bluetooth = false) {
    ps::State state;
    const auto report = ps::synthetic_report(model, bluetooth, s);
    if (model == ps::Model::ds3) CHECK(ps::parse_ds3(report, state));
    else CHECK(ps::parse_input(model, bluetooth, report, state) == ps::Parse::state);
    const auto& table = key_table(handler);
    std::vector<std::uint16_t> values(table.keys.size());
    for (std::size_t i = 1; i < table.keys.size(); ++i) values[i] = state.values[table.keys[i].native];
    return values;
}

void yaml_tests() {
    std::string error;
    const auto root = yaml::parse("# c\nA:\n  B: \"x # not a comment\"\n  C: 'it''s'\n  D: plain value # comment\n  E: \"\\u00e9\\t\"\nF: {}\n", &error);
    CHECK(root);
    if (root) {
        CHECK(root->find("A")->find("B")->scalar == "x # not a comment");
        CHECK(root->find("A")->find("C")->scalar == "it's");
        CHECK(root->find("A")->find("D")->scalar == "plain value");
        CHECK(root->find("A")->find("E")->scalar == "\xC3\xA9\t");
        CHECK(root->find("F")->is_map && root->find("F")->items.empty());
        const auto again = yaml::parse(yaml::emit(*root));
        CHECK(again && yaml::emit(*again) == yaml::emit(*root));
    }
    CHECK(!yaml::parse("A:\n\tB: 1\n", &error));
    CHECK(!yaml::parse("A:\n  - item\n", &error));
    CHECK(!yaml::parse("A: \"open\n", &error));
    CHECK(!yaml::parse("A: 1\nA: 2\n", &error));
    CHECK(yaml::quote_if_needed("Null") == "\"Null\"");
    CHECK(yaml::quote_if_needed("") == "\"\"");
    CHECK(yaml::quote_if_needed("LS X-") == "LS X-");
    CHECK(yaml::quote_if_needed("Options&Share,PS Button") == "Options&Share,PS Button");
    CHECK(yaml::parse("\xEF\xBB\xBFKey: v\r\n"));
}

void config_tests() {
    // The full DS4 file (every key, RPCS3's order): values read, the writer reproduces the same Player 1 block.
    const auto ds4 = load("ds4_full.yml");
    CHECK(ds4.warnings.empty());
    CHECK(ds4.players[0].handler == Handler::ds4);
    CHECK(ds4.players[0].device == "DS4 Pad #1");
    CHECK(ds4.players[0].config.ps == "Options&Share,PS Button");
    CHECK(ds4.players[0].config.color_r == 255 && ds4.players[0].config.color_b == 128);
    CHECK(ds4.players[0].config.vendor_id == 1356 && ds4.players[0].config.product_id == 616);
    CHECK(ds4.players[0].buddy_device.empty());
    CHECK(ds4.players[1].handler == Handler::null && ds4.players[1].device == "Null");
    {
        const std::string written = write_input_config(ds4);
        const std::string original = read("ds4_full.yml");
        const auto block = [](const std::string& s) { return s.substr(0, s.find("Player 2 Input:")); };
        CHECK(block(written) == block(original));
        if (block(written) != block(original)) std::ofstream(std::filesystem::temp_directory_path() / "skate3_pad_written.yml", std::ios::binary) << written;
        const auto again = parse_input_config(written);
        CHECK(again && again->players[0].config == ds4.players[0].config);
    }
    // Default config of each handler matches RPCS3's init_config.
    const auto d4 = defaults_for(Handler::ds4);
    CHECK(d4.lstickdeadzone == 40 && d4.lstick_anti_deadzone == 33 && d4.lpadsquircling == 4000 && d4.color_b == 20);
    CHECK(d4.start == "Options" && d4.select == "Share" && d4.ps == "Options&Share,PS Button");
    CHECK(defaults_for(Handler::ds3).ps == "PS Button,Select&Start");
    CHECK(defaults_for(Handler::ds3).lpadsquircling == 0 && defaults_for(Handler::ds3).vibration_threshold == 0);
    CHECK(defaults_for(Handler::xinput).ps == "Back&Start,Guide");
    CHECK(defaults_for(Handler::xinput).lstick_anti_deadzone == 4259);
    CHECK(defaults_for(Handler::sdl).cross == "South");
    CHECK(defaults_for(Handler::mm).ps == "Button 17");
    CHECK(defaults_for(Handler::keyboard).cross == "X" && defaults_for(Handler::keyboard).ls_up == "W");
    CHECK(defaults_for(Handler::null).cross.empty() && defaults_for(Handler::null).led_battery_indicator_brightness == 50);
    // Omitted keys take the handler's defaults, not the generic ones.
    const auto xi = load("xinput_only_handler.yml");
    CHECK(xi.players[0].handler == Handler::xinput);
    CHECK(xi.players[0].config.lstickdeadzone == 7849 && xi.players[0].config.rstickdeadzone == 8689);
    CHECK(xi.players[0].config.ltriggerthreshold == 30 && xi.players[0].config.cross == "A");
    CHECK(xi.players[0].buddy_device == "Null");
    // Hand edits: inline comments, quoted alternatives, Saved Configurations kept and written back.
    const auto ds = load("dualsense_remap.yml");
    CHECK(ds.warnings.empty());
    CHECK(ds.players[0].handler == Handler::dualsense);
    CHECK(ds.players[0].config.lstickdeadzone == 100 && ds.players[0].config.r2 == "R1,R2");
    CHECK(ds.players[0].config.rstickdeadzone == 40); // default kept
    CHECK(ds.players[0].saved_configurations.has_value());
    CHECK(write_input_config(ds).find("Saved Configurations:\n    XInput:\n      Device: \"XInput Pad #1\"") != std::string::npos);
    // yaml-cpp quotes "DS4 Pad #1" because " #" starts a comment; an unquoted hand edit reads as "DS4 Pad" (YAML rules).
    CHECK(parse_input_config("Player 1 Input:\n  Handler: DualShock 4\n  Device: DS4 Pad #1\n")->players[0].device == "DS4 Pad");
    // DS3 players 1 and 3.
    const auto ds3 = load("ds3.yml");
    CHECK(ds3.players[0].handler == Handler::ds3 && ds3.players[2].device == "DS3 Pad #2" && ds3.players[1].handler == Handler::null);
    // Bad values: warned, defaults kept; unknown players / keys / handlers ignored.
    const auto bad = load("bad_values.yml");
    CHECK(bad.players[0].config.lstickmultiplier == 100 && has_warning(bad, "Left Stick Multiplier"));
    CHECK(bad.players[0].config.color_r == 0 && has_warning(bad, "Color Value R"));
    CHECK(!bad.players[0].config.orientation_enabled && has_warning(bad, "Orientation Enabled"));
    CHECK(bad.players[0].config.mouse_move_mode == "Relative" && has_warning(bad, "Mouse Movement Mode"));
    CHECK(has_warning(bad, "Not A Real Key") && has_warning(bad, "Extra Key") && has_warning(bad, "Player 9 Input"));
    CHECK(bad.players[1].handler == Handler::null && bad.players[1].unknown_handler == "Skateboard Deluxe");
    CHECK(write_input_config(bad).find("Handler: Skateboard Deluxe") != std::string::npos);
    {
        std::vector<std::string> warnings;
        Mapper m(Handler::ds4, bad.players[0].config, &warnings);
        CHECK(!warnings.empty() && warnings.front().find("Nonexistent") != std::string::npos);
    }
    // Malformed YAML and empty files.
    std::string error;
    CHECK(!parse_input_config(read("malformed.yml"), &error) && error.find("line 3") != std::string::npos);
    const auto empty = parse_input_config("");
    CHECK(empty && empty->players[0].handler == Handler::keyboard && empty->players[0].device == "Keyboard");
    // Button strings.
    CHECK(split_buttons("Options&Share,PS Button") == (std::vector<std::vector<std::string>>{{"Options", "Share"}, {"PS Button"}}));
    CHECK(split_buttons("").empty());
    CHECK(split_buttons(",") == (std::vector<std::vector<std::string>>{{","}}));
    CHECK(split_buttons("A,,") == (std::vector<std::vector<std::string>>{{"A"}, {","}}));
    CHECK(join_buttons({{"PS Button"}, {"Share", "Options"}, {"PS Button"}}) == "Options&Share,PS Button");
    CHECK(handler_from_name("DualShock 4") == Handler::ds4 && handler_from_name("PS Move") == Handler::move && !handler_from_name("ds4"));
}

void mapping_tests() {
    // DS4 defaults: Cross -> A, L2 analog -> left trigger, stick full left -> -32768, centre -> 0.
    {
        Mapper m(Handler::ds4, defaults_for(Handler::ds4));
        ps::Synthetic s;
        s.cross = true;
        s.l2 = 200;
        s.lx = 0;
        m.update(ps_values(ps::Model::ds4, Handler::ds4, s));
        const auto x = to_xbox(m.update(ps_values(ps::Model::ds4, Handler::ds4, s)));
        CHECK(x.buttons == xbox::a);
        CHECK(x.left_trigger == 200);
        CHECK(x.left_x == -32768);
        CHECK(std::abs(x.left_y) <= 256 && std::abs(x.right_x) <= 256);
        // Options + Share together = PS (the default combo), each alone = Start / Back.
        ps::Synthetic both;
        both.start = both.select = true;
        const auto c = to_xbox(m.update(ps_values(ps::Model::ds4, Handler::ds4, both)));
        CHECK((c.buttons & xbox::guide) && (c.buttons & xbox::start) && (c.buttons & xbox::back));
        ps::Synthetic one;
        one.start = true;
        const auto o = to_xbox(m.update(ps_values(ps::Model::ds4, Handler::ds4, one)));
        CHECK(o.buttons == xbox::start);
    }
    // DualSense remap file: Square input -> Cross (A); R1 presses R2 (right trigger 255); trigger threshold 64 rescales L2.
    {
        const auto cfg = load("dualsense_remap.yml").players[0].config;
        Mapper m(Handler::dualsense, cfg);
        ps::Synthetic s;
        s.square = true;
        s.r1 = true;
        s.l2 = 64;
        auto x = to_xbox(m.update(ps_values(ps::Model::dualsense, Handler::dualsense, s)));
        CHECK((x.buttons & xbox::a) && !(x.buttons & xbox::x));
        CHECK((x.buttons & xbox::right_shoulder) && x.right_trigger == 255);
        CHECK(x.left_trigger == 0); // at the threshold: released
        s.l2 = 255;
        x = to_xbox(m.update(ps_values(ps::Model::dualsense, Handler::dualsense, s)));
        CHECK(x.left_trigger == 255);
        s.l2 = 160; // 255 * (160 - 64) / (255 - 64) = 128
        x = to_xbox(m.update(ps_values(ps::Model::dualsense, Handler::dualsense, s)));
        CHECK(x.left_trigger == 128);
        // Left stick deadzone 100 / 255, no anti-deadzone, no squircle: a small push stays centred.
        ps::Synthetic small;
        small.lx = 128 + 40;
        x = to_xbox(m.update(ps_values(ps::Model::dualsense, Handler::dualsense, small)));
        CHECK(std::abs(x.left_x) <= 256);
    }
    // Deadzone / anti-deadzone math (RPCS3 NormalizeStickDeadzone): inside the deadzone the output ramps 0 -> anti-deadzone.
    {
        const auto [x0, y0] = normalize_stick_deadzone(0, 0, 40, 33, 255);
        CHECK(x0 == 127 && y0 == 127);
        const auto [xf, yf] = normalize_stick_deadzone(255, 0, 40, 33, 255);
        CHECK(xf == 255 && yf == 127);
        const auto [xh, yh] = normalize_stick_deadzone(20, 0, 40, 33, 255); // half the deadzone -> half the anti-deadzone
        CHECK(xh == static_cast<std::uint16_t>((1.0 + 33.0 / 255.0 / 2.0) * 127.5));
        (void)yh;
        const auto [sx, sy] = convert_to_squircle_point(255, 127, 4000);
        CHECK(sx == 255 && (sy == 127 || sy == 128));
        const auto [dx, dy] = convert_to_squircle_point(218, 218, 4000); // a diagonal pushes outwards
        CHECK(dx > 218 && dy > 218);
        CHECK(scaled_input(128, 0, 255) == 128);
        CHECK(scaled_input(10, 0, 255, 20) == 0);
    }
    // XInput handler config: RPCS3's own trigger threshold (30) and stick deadzone apply.
    {
        Mapper m(Handler::xinput, defaults_for(Handler::xinput));
        const auto& t = key_table(Handler::xinput);
        std::vector<std::uint16_t> v(t.keys.size());
        v[static_cast<std::size_t>(find_key(t, "RT"))] = 30;
        v[static_cast<std::size_t>(find_key(t, "A"))] = 255;
        v[static_cast<std::size_t>(find_key(t, "LS X+"))] = 32767;
        auto x = to_xbox(m.update(v));
        CHECK(x.buttons == xbox::a && x.right_trigger == 0 && x.left_x == 32767);
        v[static_cast<std::size_t>(find_key(t, "RT"))] = 255;
        x = to_xbox(m.update(v));
        CHECK(x.right_trigger == 255);
    }
    // SDL config for a PS5 pad -> DualSense names, deadzones rescaled to 0..255 units.
    {
        const auto sdl = load("sdl_ps5.yml").players[0];
        CHECK(sdl.handler == Handler::sdl);
        CHECK(sdl_native_handler(sdl.device) == Handler::dualsense);
        const auto native = translate_sdl_config(sdl.config, Handler::dualsense);
        CHECK(native.cross == "Cross" && native.square == "Square" && native.l2 == "L2" && native.ps == "Options&Share,PS Button");
        CHECK(native.lstickdeadzone == 62 && native.ltriggerthreshold == 26);
        CHECK(sdl_native_handler("Xbox Wireless Controller 1") == Handler::xinput);
        CHECK(translate_sdl_config(sdl.config, Handler::xinput).cross == "A");
    }
    // Keyboard: alternatives / combos and the stick lerp (factor 0.5 in 10 ms steps); mouse movement warned.
    {
        const auto cfg = load("keyboard.yml").players[0].config;
        std::vector<std::string> warnings;
        Mapper m(Handler::keyboard, cfg, &warnings);
        CHECK(!warnings.empty());
        const auto& t = key_table(Handler::keyboard);
        std::vector<std::uint16_t> v(t.keys.size());
        v[static_cast<std::size_t>(find_key(t, "Space"))] = 255;
        v[static_cast<std::size_t>(find_key(t, "A"))] = 255; // left stick left, and half of the Square combo
        auto pad = m.update(v, 0.010);
        CHECK((pad.pressed >> static_cast<int>(Ps3Button::cross)) & 1);
        CHECK(!((pad.pressed >> static_cast<int>(Ps3Button::square)) & 1));
        CHECK(pad.lx == 64); // 128 -> 0 halfway in one step
        pad = m.update(v, 0.020);
        CHECK(pad.lx == 16);
        v[static_cast<std::size_t>(find_key(t, "Shift Left"))] = 255;
        pad = m.update(v, 0.0);
        CHECK((pad.pressed >> static_cast<int>(Ps3Button::square)) & 1);
    }
    // MMJoystick: inputs bound to L2 / R2 become triggers (threshold applies), POV names exist.
    {
        const auto cfg = load("mmjoystick.yml").players[0].config;
        Mapper m(Handler::mm, cfg);
        const auto& t = key_table(Handler::mm);
        CHECK(find_key(t, "POV Up") > 0 && find_key(t, "Button 32") > 0 && find_key(t, "V-") > 0);
        std::vector<std::uint16_t> v(t.keys.size());
        v[static_cast<std::size_t>(find_key(t, "Z+"))] = 20;
        CHECK(!((m.update(v).pressed >> static_cast<int>(Ps3Button::l2)) & 1));
        v[static_cast<std::size_t>(find_key(t, "Z+"))] = 255;
        CHECK(m.update(v)[Ps3Button::l2] == 255);
    }
    // Analog limiter: an unbound limiter keeps the multipliers on; a bound one only while held.
    {
        PadConfig c = defaults_for(Handler::ds4);
        c.lstickmultiplier = 50;
        c.lstick_anti_deadzone = 0;
        c.lstickdeadzone = 0;
        c.lpadsquircling = 0;
        Mapper m(Handler::ds4, c);
        ps::Synthetic s;
        s.lx = 255;
        m.update(ps_values(ps::Model::ds4, Handler::ds4, s));
        auto p = m.update(ps_values(ps::Model::ds4, Handler::ds4, s));
        CHECK(p.lx >= 189 && p.lx <= 192); // half way: 127.5 * 1.5
        c.analog_limiter_button = "L1";
        Mapper limited(Handler::ds4, c);
        limited.update(ps_values(ps::Model::ds4, Handler::ds4, s));
        p = limited.update(ps_values(ps::Model::ds4, Handler::ds4, s));
        CHECK(p.lx >= 254); // RPCS3's integer DS4 averaging settles at 254 from below
        CHECK(!limited.analog_limiter_active());
    }
    // Vibration (threshold 63, multipliers, small motor on / off, switch).
    {
        PadConfig c = defaults_for(Handler::ds4);
        CHECK(vibration(c, 63, 0) == std::make_pair(std::uint8_t{0}, std::uint8_t{0}));
        CHECK(vibration(c, 255, 1) == std::make_pair(std::uint8_t{255}, std::uint8_t{255}));
        c.multiplier_vibration_motor_large = 50;
        c.switch_vibration_motors = true;
        CHECK(vibration(c, 255, 0).first == 0 && vibration(c, 0, 1).first == 127);
    }
    // PS3 pad -> Xbox word: every button and axis extreme.
    {
        Ps3Pad p;
        for (std::size_t b = 0; b < ps3_button_count; ++b) { p.pressed |= 1u << b; p.buttons[b] = 255; }
        p.lx = 255; p.ly = 0; p.rx = 0; p.ry = 255;
        const auto x = to_xbox(p);
        CHECK(x.buttons == 0xF7FF);
        CHECK(x.left_x == 32767 && x.left_y == 32767 && x.right_x == -32768 && x.right_y == -32767);
        CHECK(x.left_trigger == 255 && x.right_trigger == 255);
        p.lx = 127; p.ly = 128; p.rx = 126; p.ry = 129;
        const auto c = to_xbox(p);
        CHECK(c.left_x == 0 && c.left_y == 0 && c.right_x == -258 && c.right_y == -258);
    }
}

void report_tests() {
    const std::string digits = "23456789";
    CHECK(ps::bt_crc32('1', std::span(reinterpret_cast<const std::uint8_t*>(digits.data()), digits.size())) == 0xCBF43926u); // CRC-32 check value
    for (const ps::Model model : {ps::Model::ds4, ps::Model::dualsense, ps::Model::ds3})
        for (const bool bt : {false, true}) {
            if (model == ps::Model::ds3 && bt) continue;
            ps::Synthetic s;
            s.cross = s.triangle = s.l1 = s.r3 = s.start = s.ps = true;
            s.hat = 3; // down-right
            s.lx = 10; s.ly = 250; s.rx = 200; s.ry = 30; s.l2 = 77; s.r2 = 255;
            s.battery_level = 6;
            auto report = ps::synthetic_report(model, bt, s);
            ps::State st;
            const bool ok = model == ps::Model::ds3 ? ps::parse_ds3(report, st) : ps::parse_input(model, bt, report, st) == ps::Parse::state;
            CHECK(ok);
            CHECK(st.values[ps::cross] && st.values[ps::triangle] && st.values[ps::l1] && st.values[ps::r3] && st.values[ps::start] && st.values[ps::ps_button]);
            CHECK(!st.values[ps::circle] && !st.values[ps::square] && !st.values[ps::select]);
            CHECK(st.values[ps::down] && st.values[ps::right] && !st.values[ps::up] && !st.values[ps::left]);
            CHECK(st.values[ps::l2] == 77 && st.values[ps::r2] == 255);
            CHECK(st.values[ps::ls_x_neg] == 235 && st.values[ps::ls_x_pos] == 0); // (127.5 - 10) * 2
            CHECK(st.values[ps::ls_y_neg] == 245 && st.values[ps::ls_y_pos] == 0); // raw down
            CHECK(st.values[ps::rs_y_pos] == 195);
            CHECK(st.battery_percent >= 0);
            if (bt) {
                report[10] ^= 0xFF; // corrupt: CRC mismatch -> ignored
                ps::State ignored;
                CHECK(ps::parse_input(model, bt, report, ignored) == ps::Parse::ignored);
                const std::vector<std::uint8_t> reduced{0x01, 128, 128, 128, 128, 0x08, 0, 0, 0, 0};
                CHECK(ps::parse_input(model, bt, reduced, ignored) == ps::Parse::need_full_mode);
            }
        }
    // Report ids / sizes that are not pad state.
    ps::State st;
    CHECK(ps::parse_input(ps::Model::ds4, false, std::vector<std::uint8_t>(64, 0), st) == ps::Parse::ignored);
    CHECK(ps::parse_input(ps::Model::dualsense, false, std::vector<std::uint8_t>{0x01, 1, 2}, st) == ps::Parse::ignored);
    // Output reports: lengths, ids and CRCs.
    std::uint8_t seq = 0;
    ps::Output out;
    out.r = 1; out.g = 2; out.b = 3; out.player_leds = ps::dualsense_player_leds(0);
    const auto ds4_usb = ps::output_report(ps::Model::ds4, false, out, seq);
    CHECK(ds4_usb.size() == 32 && ds4_usb[0] == 0x05 && ds4_usb[1] == 0x07 && ds4_usb[6] == 1 && ds4_usb[8] == 3);
    const auto ds4_bt = ps::output_report(ps::Model::ds4, true, out, seq);
    CHECK(ds4_bt.size() == 78 && ds4_bt[0] == 0x11 && ds4_bt[8] == 1);
    const std::uint32_t crc = ds4_bt[74] | (ds4_bt[75] << 8) | (ds4_bt[76] << 16) | (static_cast<std::uint32_t>(ds4_bt[77]) << 24);
    CHECK(crc == ps::bt_crc32(0xA2, std::span(ds4_bt).first(74)));
    const auto ds5_usb = ps::output_report(ps::Model::dualsense, false, out, seq);
    CHECK(ds5_usb[0] == 0x02 && ds5_usb[1 + 44] == 1 && ds5_usb[1 + 46] == 3 && ds5_usb[1 + 43] == 0b00100);
    const auto ds5_bt = ps::output_report(ps::Model::dualsense, true, out, seq);
    CHECK(ds5_bt[0] == 0x31 && ds5_bt[2] == 0x10 && ds5_bt[3 + 44] == 1);
    CHECK(ps::output_report(ps::Model::dualsense, true, out, seq)[1] == 0x10); // the sequence advances
    CHECK(ps::model_for(0x054C, 0x0CE6) == ps::Model::dualsense && ps::model_for(0x054C, 0x09CC) == ps::Model::ds4 &&
          ps::model_for(0x054C, 0x0268) == ps::Model::ds3 && !ps::model_for(0x045E, 0x028E));
}

void profile_tests() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("skate3_pad_profiles_" + std::to_string(std::rand()));
    fs::remove_all(root);
    const auto write = [](const fs::path& p, const std::string& text) {
        fs::create_directories(p.parent_path());
        std::ofstream(p, std::ios::binary) << text;
    };
    const std::string ds4 = read("ds4_full.yml");
    // Nothing: automatic.
    fs::create_directories(root);
    CHECK(resolve_profile(root).file.empty());
    // A lone file dropped into input_configs.
    write(root / "MyPad.yml", ds4);
    CHECK(resolve_profile(root).profile == "MyPad");
    // global\Default.yml wins over the loose file; the active file's profile over Default; the per-game file over both;
    // config.ini's controller_profile over everything.
    write(root / "global" / "Default.yml", ds4);
    CHECK(resolve_profile(root).profile == "Default");
    write(root / "global" / "Skate.yml", ds4);
    write(root / "active_input_configurations.yml", "Active Configurations:\n  global: Skate\n");
    CHECK(resolve_profile(root).profile == "Skate");
    write(root / "BLES00760" / "Default.yml", ds4);
    const auto per_game = resolve_profile(root);
    CHECK(per_game.title_id == "BLES00760" && per_game.file.filename() == "Default.yml");
    CHECK(resolve_profile(root, "Skate").profile == "Skate");
    CHECK(resolve_profile(root, "Missing").title_id == "BLES00760");
    write(root / "global" / fs::path(u8"\u043b\u0438\u043d\u0438\u044f \u30ad\u30c3\u30af \u0e01.yml"), ds4); // a name no code page holds: left out
    CHECK((list_profiles(root) == std::vector<std::string>{"Default", "Skate"}));
    // Saving writes the file and the active entry, keeping other entries.
    InputConfig cfg = load("ds4_full.yml");
    cfg.players[0].config.cross = "Circle";
    std::string error;
    CHECK(save_profile(root, root / "global" / "Mine.yml", cfg, "global", "Mine", &error));
    const auto active = yaml::parse([&] { std::ifstream in(root / "active_input_configurations.yml"); std::ostringstream s; s << in.rdbuf(); return s.str(); }());
    CHECK(active && active->find("Active Configurations")->find("global")->scalar == "Mine");
    std::ostringstream text;
    {
        std::ifstream saved(root / "global" / "Mine.yml");
        text << saved.rdbuf();
    }
    const auto reread = parse_input_config(text.str());
    CHECK(reread && reread->players[0].config.cross == "Circle");
    std::error_code ec;
    fs::remove_all(root, ec);
}

#if defined(_WIN32)
// Binding by pressing, with inputs that rest "pressed" (XInput's LT- / RT- read fully pressed at rest) and the starting press.
void capture_tests() {
    using Step = BindingCapture::Step;
    const double f = 1.0 / 60.0;
    const std::vector<std::string> rest{"LT-", "RT-"};
    const auto with = [&](std::initializer_list<const char*> extra) { auto v = rest; for (const char* e : extra) v.emplace_back(e); return v; };
    {
        BindingCapture c("Cross", false);
        CHECK(c.update(rest, f) == Step::waiting);
        for (int i = 0; i < 20; ++i) CHECK(c.update(rest, f) == Step::waiting); // resting inputs never count
        CHECK(c.update(with({"A"}), f) == Step::waiting);
        CHECK(c.update(with({"A"}), f) == Step::waiting);
        CHECK(c.update(rest, f) == Step::done && c.held == std::vector<std::string>{"A"});
    }
    {
        BindingCapture c("Cross", false); // the button that started it is held: it counts once let go and pressed again
        CHECK(c.update({"A"}, f) == Step::waiting);
        CHECK(c.update({"A"}, f) == Step::waiting);
        CHECK(c.update({}, f) == Step::waiting && c.held.empty());
        CHECK(c.update({"A"}, f) == Step::waiting);
        CHECK(c.update({}, f) == Step::done && c.held == std::vector<std::string>{"A"});
    }
    {
        BindingCapture c("Cross", false); // a combo: held together, let go in any order
        c.update(rest, f);
        c.update(with({"LB"}), f);
        c.update(with({"LB", "A"}), f);
        CHECK(c.update(with({"A"}), f) == Step::waiting);
        CHECK(c.update(rest, f) == Step::done && c.held == (std::vector<std::string>{"LB", "A"}));
    }
    {
        BindingCapture c("Cross", false); // nothing within 5 s
        Step s = Step::waiting;
        for (int i = 0; i < 400 && s == Step::waiting; ++i) s = c.update(rest, f);
        CHECK(s == Step::timed_out && c.held.empty());
    }
}

// The pad manager and the controller config app's model, driven by the scripted virtual DualShock 4 (no real devices are
// read); a second manager stands in for the running game and reloads what the app saves.
void manager_and_editor_tests() {
    namespace fs = std::filesystem;
    const fs::path root = fs::temp_directory_path() / ("skate3_pad_page_" + std::to_string(std::rand()));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root);
    std::ostringstream log;
    ManagerOptions options;
    options.input_configs = root;
    options.real_devices = false;
    options.virtual_pad = ps::Model::ds4;
    options.trace = true;
    options.log = &log;
    Manager pads(options);
    CHECK(pads.automatic());
    std::array<std::optional<SlotState>, game_slots> slots;
    std::uint64_t frame = 0;
    const auto poll = [&] { pads.poll(slots, 1.0 / 60.0); ++frame; };
    poll();
    CHECK(slots[0] && !slots[1] && pads.slot_source(0).starts_with("DS4 Pad #1"));
    while (frame < 100) poll(); // Cross held from frame 60: A
    CHECK(slots[0] && slots[0]->pad.buttons == xbox::a);
    CHECK(log.str().find("PAD slot 0: DS4 Pad #1 (virtual, USB reports, automatic)") != std::string::npos);
    CHECK(log.str().find("PAD_STATE frame=") != std::string::npos);
    { // --virtual-pad-input: a scripted DualSense Select (polls 3..6) reaches the game as Back (RPCS3 layout), nothing before / after; the sticks too
        ManagerOptions scripted = options;
        scripted.virtual_pad = ps::Model::dualsense;
        scripted.virtual_input = "3-6:select+lsright+rsup";
        scripted.trace = false;
        std::ostringstream scripted_log;
        scripted.log = &scripted_log;
        Manager select_pad(scripted);
        std::array<std::optional<SlotState>, game_slots> s;
        std::array<std::uint16_t, 8> words{};
        std::array<int, 8> sticks{};
        for (std::size_t i = 0; i < words.size(); ++i) {
            select_pad.poll(s, 1.0 / 60.0);
            words[i] = s[0] ? s[0]->pad.buttons : 0xFFFF;
            sticks[i] = s[0] ? (s[0]->pad.left_x > 30000) + 2 * (s[0]->pad.right_y > 30000) : -1;
        }
        CHECK(words[0] == 0 && words[1] == 0 && words[2] == xbox::back && words[5] == xbox::back && words[6] == 0 && words[7] == 0);
        CHECK(sticks[1] == 0 && sticks[2] == 3 && sticks[5] == 3 && sticks[7] == 0);
    }

    // The config app's model on the same folder: nothing saved yet, so it shows the automatic layout (the virtual pad).
    Editor editor(pads, root);
    const auto step = [&] { poll(); editor.update(1.0 / 60.0); };
    editor.update(1.0 / 60.0);
    CHECK(editor.profile() == "Default" && !editor.file_exists() && editor.profiles() == std::vector<std::string>{"Default"});
    CHECK(editor.current().handler == Handler::ds4 && editor.current().device == "DS4 Pad #1" && editor.draft_player(1).handler == Handler::null);
    CHECK(editor.device_detail("DS4 Pad #1").starts_with("connected") && editor.device_detail("DS4 Pad #2") == "not connected");
    CHECK(editor.live().connected && editor.binding_active("Cross") && !editor.binding_active("Circle") && editor.live().game.buttons == xbox::a);
    CHECK(!editor.dirty() && editor.game_status().find("automatic") != std::string::npos);
    while (frame < 245) step(); // all released from frame 240
    // Bind Cross: R2 + left stick up are held together at frames 270-329.
    CHECK(editor.start_capture("Cross", false) && editor.capturing() && editor.capture_seconds() == 5);
    while (editor.capturing() && frame < 400) step();
    CHECK(!editor.capturing() && editor.current().config.cross == "LS Y+&R2" && display_binding(editor.current().config.cross) == "LS Y+ + R2");
    // Shift+click: an alternative (the d-pad up at frames 360-389).
    while (frame < 335) step();
    CHECK(editor.start_capture("Square", true));
    while (editor.capturing() && frame < 450) step();
    CHECK(editor.current().config.square == "Square,Up");
    editor.clear_binding("Circle");
    CHECK(editor.current().config.circle.empty() && display_binding(editor.current().config.circle) == "-");
    CHECK(!editor.start_capture("Battery", false)); // not a button key
    // Switching the handler keeps the old handler's settings in Saved Configurations and brings them back.
    editor.set_handler(Handler::dualsense);
    CHECK(editor.current().handler == Handler::dualsense && editor.current().saved_configurations.has_value() && editor.current().config.cross == "Cross");
    editor.set_handler(Handler::ds4);
    CHECK(editor.current().handler == Handler::ds4 && editor.current().config.cross == "LS Y+&R2" && editor.current().device == "DS4 Pad #1");
    // Restore Defaults / Revert.
    CHECK(editor.dirty());
    editor.restore_defaults();
    CHECK(editor.current().config.cross == "Cross");
    editor.revert();
    CHECK(!editor.dirty() && editor.current().config.cross == "Cross"); // nothing saved yet: back to the automatic layout
    editor.current().config.cross = "LS Y+&R2";
    editor.current().config.circle.clear();

    // Save; the game (another manager, started before the file existed) reloads it within 2 s.
    std::ostringstream game_log;
    ManagerOptions game_options = options;
    game_options.trace = false;
    game_options.log = &game_log;
    Manager game(game_options);
    std::array<std::optional<SlotState>, game_slots> game_slots_now;
    const auto run_game = [&](int frames) { for (int i = 0; i < frames; ++i) game.poll(game_slots_now, 1.0 / 60.0); };
    run_game(10);
    CHECK(game.automatic());
    CHECK(editor.save());
    CHECK(!editor.dirty() && editor.file_exists() && fs::exists(root / "global" / "Default.yml") && !fs::exists(root / "global" / "Default.yml.tmp"));
    {
        std::ifstream in(root / "global" / "Default.yml");
        std::ostringstream text;
        text << in.rdbuf();
        const auto saved = parse_input_config(text.str());
        CHECK(saved && saved->players[0].handler == Handler::ds4 && saved->players[0].config.cross == "LS Y+&R2" &&
              saved->players[0].config.circle.empty() && saved->players[0].config.vendor_id == 1356);
    }
    CHECK(resolve_profile(root).profile == "Default");
    run_game(125);
    CHECK(!game.automatic() && game.config().players[0].config.cross == "LS Y+&R2");
    CHECK(game_log.str().find("PAD config reloaded") != std::string::npos);
    editor.update(1.1);
    CHECK(editor.game_status().find("global") != std::string::npos && editor.game_status().find("not the file") == std::string::npos);

    // Configuration Files: RPCS3's Add New / Remove rules.
    CHECK(!editor.add_profile("  ") && !editor.add_profile("a.b") && !editor.add_profile("default"));
    CHECK(editor.add_profile("Skate"));
    CHECK(editor.profile() == "Skate" && editor.file_exists() && editor.current().handler == Handler::keyboard); // an empty file: player 1 on the keyboard
    CHECK(editor.profiles() == (std::vector<std::string>{"Default", "Skate"}));
    CHECK(editor.save() && resolve_profile(root).profile == "Skate");
    CHECK(editor.remove_profile());
    CHECK(editor.profile() == "Default" && !fs::exists(root / "global" / "Skate.yml") && resolve_profile(root).profile == "Default");
    CHECK(editor.current().config.cross == "LS Y+&R2");
    CHECK(!editor.remove_profile()); // not Default
    // Players 2-4 are Null: nothing to bind.
    editor.set_player(1);
    CHECK(editor.player() == 1 && editor.current().handler == Handler::null && !editor.start_capture("Cross", false));

    // A broken file keeps the game's config; no file at all is automatic mode again.
    run_game(125);
    {
        std::ofstream broken(root / "global" / "Default.yml", std::ios::binary | std::ios::trunc);
        broken << "Player 1 Input: [broken\n";
    }
    run_game(125);
    CHECK(!game.automatic() && game_log.str().find("kept the previous config") != std::string::npos);
    fs::remove(root / "global" / "Default.yml", ec);
    run_game(125);
    CHECK(game.automatic() && game_log.str().find("PAD config reloaded: none in") != std::string::npos);
    fs::remove_all(root, ec);
}
#endif

} // namespace

#if defined(_WIN32)
// --probe [input_configs] [seconds]: the real pads (XInput, DualShock 3 / 4, DualSense over HID, an RPCS3 config if the folder
// has one) for a few seconds, every mapped pad word change printed: checks a pad without starting the game (no GPU).
int probe(int argc, char** argv) {
    ManagerOptions options;
    options.input_configs = argc > 2 ? argv[2] : "input_configs";
    options.trace = true;
    const double seconds = argc > 3 ? std::atof(argv[3]) : 15.0;
    Manager pads(options);
    std::cout << "PROBE " << seconds << " s: press buttons and move the sticks (buttons = XInput bits: A 0x1000 B 0x2000 X 0x4000 "
                 "Y 0x8000, LB 0x0100 RB 0x0200, Start 0x0010 Back 0x0020, d-pad 0x0001-0x0008, Guide 0x0400)\n";
    std::array<std::optional<SlotState>, game_slots> slots;
    const auto start = std::chrono::steady_clock::now();
    bool listed = false;
    while (std::chrono::steady_clock::now() - start < std::chrono::duration<double>(seconds)) {
        pads.poll(slots, 1.0 / 60.0);
        if (!listed && std::chrono::steady_clock::now() - start > std::chrono::milliseconds(500)) {
            listed = true;
            for (const auto& d : pads.devices()) std::cout << "DEVICE " << handler_name(d.handler) << ": " << d.name << (d.detail.empty() ? "" : " (" + d.detail + ")") << '\n';
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    return 0;
}
#endif

#if defined(_WIN32)
// ==== controller reconnect ==== (pad_manager.hpp xinput_number_for) A configured player reads its own XInput number while that pad
// is there; a pad that dropped out and came back under another number is taken, never one another player is set to or took.
void reconnect_tests() {
    using A = std::array<bool, 4>;
    CHECK(xinput_number_for(1, A{true, false, false, false}, A{true, false, false, false}) == 1); // its own
    CHECK(xinput_number_for(1, A{false, true, false, false}, A{true, false, false, false}) == 2); // came back as #2
    CHECK(xinput_number_for(1, A{false, true, false, false}, A{true, true, false, false}) == 0);  // #2 is player 2's
    CHECK(xinput_number_for(2, A{true, false, true, false}, A{true, true, false, false}) == 3);   // the lowest free one
    CHECK(xinput_number_for(1, A{false, false, false, false}, A{true, false, false, false}) == 0); // none connected
    CHECK(xinput_number_for(3, A{true, true, true, true}, A{false, false, true, false}) == 3);     // its own wins over lower ones
    CHECK(hid_silence_reopen_seconds > 1.0 && hid_silence_reopen_seconds < 5.0);
}
#endif

#if defined(_WIN32)
// ==== winmm joysticks ==== (winmm_guard.hpp) A tester's joystick driver wrote through a null pointer inside joyGetPosEx. With
// SKATE3_TEST_WINMM_FAULT=1 the guard makes that fault itself inside the call: it is caught, the call answers JOYERR_UNPLUGGED,
// and winmm joysticks stay off for the run (no further calls, 0 devices). Run last: the switch stays set in this process.
void winmm_guard_tests() {
    namespace wg = skate3::input::pad::winmm_guard;
    _putenv_s("SKATE3_TEST_WINMM_FAULT", "1");
    CHECK(wg::test_fault() && !wg::faulted());
    JOYINFOEX info{};
    info.dwSize = sizeof(info);
    info.dwFlags = JOY_RETURNALL;
    CHECK(wg::joy_get_pos_ex(0, &info) == JOYERR_UNPLUGGED); // the null write, caught
    CHECK(wg::faulted());
    JOYCAPSW caps{};
    CHECK(wg::joy_get_num_devs() == 0 && wg::joy_get_dev_caps(0, &caps) == JOYERR_UNPLUGGED && wg::joy_get_pos_ex(1, &info) == JOYERR_UNPLUGGED);
}
#endif

int main(int argc, char** argv) {
#if defined(_WIN32)
    if (argc >= 2 && std::string_view(argv[1]) == "--probe") return probe(argc, argv);
#endif
    if (argc < 2) {
        std::cerr << "usage: skate3_pad_input_tests <tests/data/input_configs> | --probe [input_configs] [seconds]\n";
        return 2;
    }
    data = argv[1];
    yaml_tests();
    config_tests();
    mapping_tests();
    report_tests();
    profile_tests();
#if defined(_WIN32)
    capture_tests();
    manager_and_editor_tests();
    reconnect_tests();
    winmm_guard_tests(); // last: it leaves the test fault switched on
#endif
    if (failures) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "pad input tests passed\n";
    return 0;
}
