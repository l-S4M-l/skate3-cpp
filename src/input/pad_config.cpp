// HOST input: RPCS3 controller config files. See include/skate3/input/pad_config.hpp and research/RPCS3_INPUT_CONFIG.md.
#include "skate3/input/pad_config.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/io/plain_name.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <set>
#include <sstream>

namespace skate3::input::pad {
namespace {

using P = PadConfig;
constexpr std::uint32_t big = 1000000;

// RPCS3's cfg_pad members in declaration (= serialisation) order with their YAML keys and ranges.
const std::array<Field, 76> fields{{
    {"Left Stick Left", &P::ls_left, 0, 0, true}, {"Left Stick Down", &P::ls_down, 0, 0, true},
    {"Left Stick Right", &P::ls_right, 0, 0, true}, {"Left Stick Up", &P::ls_up, 0, 0, true},
    {"Right Stick Left", &P::rs_left, 0, 0, true}, {"Right Stick Down", &P::rs_down, 0, 0, true},
    {"Right Stick Right", &P::rs_right, 0, 0, true}, {"Right Stick Up", &P::rs_up, 0, 0, true},
    {"Start", &P::start, 0, 0, true}, {"Select", &P::select, 0, 0, true}, {"PS Button", &P::ps, 0, 0, true},
    {"Square", &P::square, 0, 0, true}, {"Cross", &P::cross, 0, 0, true}, {"Circle", &P::circle, 0, 0, true},
    {"Triangle", &P::triangle, 0, 0, true}, {"Left", &P::left, 0, 0, true}, {"Down", &P::down, 0, 0, true},
    {"Right", &P::right, 0, 0, true}, {"Up", &P::up, 0, 0, true}, {"R1", &P::r1, 0, 0, true}, {"R2", &P::r2, 0, 0, true},
    {"R3", &P::r3, 0, 0, true}, {"L1", &P::l1, 0, 0, true}, {"L2", &P::l2, 0, 0, true}, {"L3", &P::l3, 0, 0, true},
    {"IR Nose", &P::ir_nose, 0, 0, true}, {"IR Tail", &P::ir_tail, 0, 0, true}, {"IR Left", &P::ir_left, 0, 0, true},
    {"IR Right", &P::ir_right, 0, 0, true}, {"Tilt Left", &P::tilt_left, 0, 0, true}, {"Tilt Right", &P::tilt_right, 0, 0, true},
    {"Motion Sensor X", &P::motion_sensor_x}, {"Motion Sensor Y", &P::motion_sensor_y}, {"Motion Sensor Z", &P::motion_sensor_z},
    {"Motion Sensor G", &P::motion_sensor_g},
    {"Orientation Reset Button", &P::orientation_reset_button, 0, 0, true}, {"Orientation Enabled", &P::orientation_enabled},
    {"Pressure Intensity Button", &P::pressure_intensity_button, 0, 0, true}, {"Pressure Intensity Percent", &P::pressure_intensity, 0, 100},
    {"Pressure Intensity Toggle Mode", &P::pressure_intensity_toggle_mode},
    {"Pressure Intensity Deadzone", &P::pressure_intensity_deadzone, 0, 255},
    {"Analog Limiter Button", &P::analog_limiter_button, 0, 0, true}, {"Analog Limiter Toggle Mode", &P::analog_limiter_toggle_mode},
    {"Left Stick Multiplier", &P::lstickmultiplier, 0, 200}, {"Right Stick Multiplier", &P::rstickmultiplier, 0, 200},
    {"Left Stick Deadzone", &P::lstickdeadzone, 0, big}, {"Right Stick Deadzone", &P::rstickdeadzone, 0, big},
    {"Left Stick Anti-Deadzone", &P::lstick_anti_deadzone, 0, big}, {"Right Stick Anti-Deadzone", &P::rstick_anti_deadzone, 0, big},
    {"Left Trigger Threshold", &P::ltriggerthreshold, 0, big}, {"Right Trigger Threshold", &P::rtriggerthreshold, 0, big},
    {"Left Pad Squircling Factor", &P::lpadsquircling, 0, big}, {"Right Pad Squircling Factor", &P::rpadsquircling, 0, big},
    {"Color Value R", &P::color_r, 0, 255}, {"Color Value G", &P::color_g, 0, 255}, {"Color Value B", &P::color_b, 0, 255},
    {"Blink LED when battery is below 20%", &P::led_low_battery_blink}, {"Use LED as a battery indicator", &P::led_battery_indicator},
    {"LED battery indicator brightness", &P::led_battery_indicator_brightness, 0, 100}, {"Player LED enabled", &P::player_led_enabled},
    {"Large Vibration Motor Multiplier", &P::multiplier_vibration_motor_large, 0, 200},
    {"Small Vibration Motor Multiplier", &P::multiplier_vibration_motor_small, 0, 200},
    {"Switch Vibration Motors", &P::switch_vibration_motors}, {"Vibration Threshold", &P::vibration_threshold, 0, 255},
    {"Mouse Movement Mode", &P::mouse_move_mode}, {"Mouse Deadzone X Axis", &P::mouse_deadzone_x, 0, 255},
    {"Mouse Deadzone Y Axis", &P::mouse_deadzone_y, 0, 255}, {"Mouse Acceleration X Axis", &P::mouse_acceleration_x, 0, 999999},
    {"Mouse Acceleration Y Axis", &P::mouse_acceleration_y, 0, 999999}, {"Left Stick Lerp Factor", &P::l_stick_lerp_factor, 0, 100},
    {"Right Stick Lerp Factor", &P::r_stick_lerp_factor, 0, 100}, {"Analog Button Lerp Factor", &P::analog_lerp_factor, 0, 100},
    {"Trigger Lerp Factor", &P::trigger_lerp_factor, 0, 100}, {"Device Class Type", &P::device_class_type, 0, 0xFFFF},
    {"Vendor ID", &P::vendor_id, 0, 0xFFFF}, {"Product ID", &P::product_id, 0, 0xFFFF},
}};

std::optional<std::int64_t> parse_int(std::string_view s) {
    std::int64_t v = 0;
    const auto* end = s.data() + s.size();
    const auto [ptr, ec] = std::from_chars(s.data(), end, v);
    if (ec != std::errc{} || ptr != end) return std::nullopt;
    return v;
}

std::optional<bool> parse_bool(std::string_view s) {
    if (s == "true" || s == "True" || s == "TRUE") return true;
    if (s == "false" || s == "False" || s == "FALSE") return false;
    return std::nullopt;
}

// The default mapping of a pad with PlayStation-style names (DS3 / DS4 / DualSense / Skateboard / Move share face names).
void ps_mapping(PadConfig& c, std::string_view start, std::string_view select, std::string_view ps) {
    c.ls_left = "LS X-"; c.ls_down = "LS Y-"; c.ls_right = "LS X+"; c.ls_up = "LS Y+";
    c.rs_left = "RS X-"; c.rs_down = "RS Y-"; c.rs_right = "RS X+"; c.rs_up = "RS Y+";
    c.start = start; c.select = select;
    c.ps = join_buttons({{std::string(ps)}, {std::string(start), std::string(select)}});
    c.square = "Square"; c.cross = "Cross"; c.circle = "Circle"; c.triangle = "Triangle";
    c.left = "Left"; c.down = "Down"; c.right = "Right"; c.up = "Up";
    c.r1 = "R1"; c.r2 = "R2"; c.r3 = "R3"; c.l1 = "L1"; c.l2 = "L2"; c.l3 = "L3";
}

void xbox_mapping(PadConfig& c, std::string_view a, std::string_view b, std::string_view x, std::string_view y) {
    c.ls_left = "LS X-"; c.ls_down = "LS Y-"; c.ls_right = "LS X+"; c.ls_up = "LS Y+";
    c.rs_left = "RS X-"; c.rs_down = "RS Y-"; c.rs_right = "RS X+"; c.rs_up = "RS Y+";
    c.start = "Start"; c.select = "Back"; c.ps = join_buttons({{"Guide"}, {"Start", "Back"}});
    c.square = x; c.cross = a; c.circle = b; c.triangle = y;
    c.left = "Left"; c.down = "Down"; c.right = "Right"; c.up = "Up";
    c.r1 = "RB"; c.r2 = "RT"; c.r3 = "RS"; c.l1 = "LB"; c.l2 = "LT"; c.l3 = "LS";
}

std::string read_file(const std::filesystem::path& path, bool& ok) {
    skate3::io::ifstream in(path, std::ios::binary);
    ok = static_cast<bool>(in);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

} // namespace

std::string_view handler_name(Handler handler) {
    switch (handler) {
    case Handler::null: return "Null";
    case Handler::keyboard: return "Keyboard";
    case Handler::ds3: return "DualShock 3";
    case Handler::ds4: return "DualShock 4";
    case Handler::dualsense: return "DualSense";
    case Handler::skateboard: return "Skateboard";
    case Handler::move: return "PS Move";
    case Handler::xinput: return "XInput";
    case Handler::mm: return "MMJoystick";
    case Handler::sdl: return "SDL";
    case Handler::evdev: return "Evdev";
    }
    return "Null";
}

std::optional<Handler> handler_from_name(std::string_view name) {
    for (const Handler h : all_handlers)
        if (handler_name(h) == name) return h;
    return std::nullopt;
}

bool handler_supported(Handler handler) {
    switch (handler) {
    case Handler::null: case Handler::keyboard: case Handler::ds3: case Handler::ds4: case Handler::dualsense:
    case Handler::xinput: case Handler::mm: case Handler::sdl: return true;
    default: return false;
    }
}

std::string default_device(Handler handler) {
    switch (handler) {
    case Handler::null: return "Null";
    case Handler::keyboard: return "Keyboard";
    case Handler::ds3: return "DS3 Pad #1";
    case Handler::ds4: return "DS4 Pad #1";
    case Handler::dualsense: return "DualSense Pad #1";
    case Handler::skateboard: return "Skateboard #1";
    case Handler::move: return "PS Move #1";
    case Handler::xinput: return "XInput Pad #1";
    case Handler::mm: return "Joystick #1";
    case Handler::sdl: case Handler::evdev: return "";
    }
    return "Null";
}

std::span<const Field> pad_fields() { return fields; }

std::uint32_t thumb_max(Handler handler) { return handler == Handler::xinput || handler == Handler::sdl ? 32767u : 255u; }
std::uint32_t trigger_max(Handler handler) { return handler == Handler::sdl ? 32767u : 255u; }

PadConfig defaults_for(Handler handler) {
    PadConfig c;
    const auto anti = [&](std::uint32_t& l, std::uint32_t& r) { l = r = static_cast<std::uint32_t>(0.13 * thumb_max(handler)); };
    switch (handler) {
    case Handler::null: break;
    case Handler::keyboard:
        c.ls_left = "A"; c.ls_down = "S"; c.ls_right = "D"; c.ls_up = "W";
        c.rs_left = "Del"; c.rs_down = "End"; c.rs_right = "PgDown"; c.rs_up = "Home";
        c.start = "Return"; c.select = "Space"; c.ps = "Backspace";
        c.square = "Z"; c.cross = "X"; c.circle = "C"; c.triangle = "V";
        c.left = "Left"; c.down = "Down"; c.right = "Right"; c.up = "Up";
        c.r1 = "E"; c.r2 = "T"; c.r3 = "G"; c.l1 = "Q"; c.l2 = "R"; c.l3 = "F";
        break;
    case Handler::ds3:
        ps_mapping(c, "Start", "Select", "PS Button");
        c.lstickdeadzone = c.rstickdeadzone = 40;
        c.lpadsquircling = c.rpadsquircling = 0;
        c.vibration_threshold = 0;
        break;
    case Handler::ds4:
    case Handler::dualsense:
        ps_mapping(c, "Options", "Share", "PS Button");
        c.lstickdeadzone = c.rstickdeadzone = 40;
        anti(c.lstick_anti_deadzone, c.rstick_anti_deadzone);
        c.color_b = 20;
        c.led_battery_indicator_brightness = 10;
        break;
    case Handler::skateboard:
        ps_mapping(c, "Start", "Select", "PS");
        c.ls_left = c.ls_down = c.ls_right = c.ls_up = c.rs_left = c.rs_down = c.rs_right = c.rs_up = "";
        c.l1 = c.l2 = c.l3 = c.r1 = c.r2 = c.r3 = "";
        c.ir_nose = "IR Nose"; c.ir_tail = "IR Tail"; c.ir_left = "IR Left"; c.ir_right = "IR Right";
        c.tilt_left = "Tilt Left"; c.tilt_right = "Tilt Right";
        c.lstickdeadzone = c.rstickdeadzone = 40;
        break;
    case Handler::move:
        c.start = "Start"; c.select = "Select"; c.ps = join_buttons({{"PS"}, {"Start", "Select"}});
        c.square = "Square"; c.cross = "Cross"; c.circle = "Circle"; c.triangle = "Triangle";
        c.r1 = "Move"; c.r2 = "T";
        c.lstickdeadzone = c.rstickdeadzone = 40;
        c.orientation_enabled = true;
        break;
    case Handler::xinput:
        xbox_mapping(c, "A", "B", "X", "Y");
        c.lstickdeadzone = 7849; // XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE
        c.rstickdeadzone = 8689; // XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE
        anti(c.lstick_anti_deadzone, c.rstick_anti_deadzone);
        c.ltriggerthreshold = c.rtriggerthreshold = 30; // XINPUT_GAMEPAD_TRIGGER_THRESHOLD
        break;
    case Handler::mm:
        c.ls_left = "X-"; c.ls_down = "Y-"; c.ls_right = "X+"; c.ls_up = "Y+";
        c.rs_left = "Z-"; c.rs_down = "R-"; c.rs_right = "Z+"; c.rs_up = "R+";
        c.start = "Button 9"; c.select = "Button 10"; c.ps = "Button 17";
        c.square = "Button 4"; c.cross = "Button 3"; c.circle = "Button 2"; c.triangle = "Button 1";
        c.left = "POV Left"; c.down = "POV Down"; c.right = "POV Right"; c.up = "POV Up";
        c.r1 = "Button 8"; c.r2 = "Button 6"; c.r3 = "Button 12"; c.l1 = "Button 7"; c.l2 = "Button 5"; c.l3 = "Button 11";
        anti(c.lstick_anti_deadzone, c.rstick_anti_deadzone);
        break;
    case Handler::sdl:
        xbox_mapping(c, "South", "East", "West", "North");
        c.lstickdeadzone = c.rstickdeadzone = 8000;
        anti(c.lstick_anti_deadzone, c.rstick_anti_deadzone);
        c.color_b = 20;
        c.led_battery_indicator_brightness = 10;
        break;
    case Handler::evdev:
        c.lstickdeadzone = c.rstickdeadzone = 30;
        anti(c.lstick_anti_deadzone, c.rstick_anti_deadzone);
        break;
    }
    return c;
}

std::vector<std::vector<std::string>> split_buttons(std::string_view mapping) {
    // RPCS3 treats a separator at the start of a name (or doubled) as part of the name, so ',' and '&' can be keyboard keys.
    std::vector<std::vector<std::string>> combos;
    std::vector<std::string> combo;
    std::string name;
    for (std::size_t i = 0; i < mapping.size(); ++i) {
        const char c = mapping[i];
        if ((c == ',' || c == '&') && !name.empty()) {
            combo.push_back(name);
            name.clear();
            if (c == ',') {
                combos.push_back(std::move(combo));
                combo.clear();
            }
            continue;
        }
        name += c;
    }
    if (!name.empty()) combo.push_back(name);
    if (!combo.empty()) combos.push_back(std::move(combo));
    return combos;
}

std::string join_buttons(std::vector<std::vector<std::string>> combos) {
    std::set<std::set<std::string>> sorted;
    for (auto& combo : combos) {
        std::set<std::string> names(combo.begin(), combo.end());
        names.erase("");
        if (!names.empty()) sorted.insert(std::move(names));
    }
    std::string out;
    for (const auto& combo : sorted) {
        if (!out.empty()) out += ',';
        bool first = true;
        for (const auto& name : combo) {
            if (!first) out += '&';
            out += name;
            first = false;
        }
    }
    return out;
}

InputConfig empty_file_config() {
    InputConfig config;
    config.players[0].handler = Handler::keyboard;
    config.players[0].device = "Keyboard";
    config.players[0].config = defaults_for(Handler::keyboard);
    config.players[0].buddy_device = "";
    return config;
}

std::optional<InputConfig> parse_input_config(std::string_view text, std::string* error) {
    const auto root = yaml::parse(text, error);
    if (!root) return std::nullopt;
    InputConfig config;
    for (std::size_t p = 0; p < max_players; ++p) config.players[p].config = defaults_for(Handler::null);
    bool any_player = false;
    for (const auto& [key, node] : root->items) {
        std::size_t player = 0;
        if (key.starts_with("Player ") && key.ends_with(" Input")) {
            const auto number = parse_int(std::string_view(key).substr(7, key.size() - 13));
            if (number && *number >= 1 && *number <= static_cast<std::int64_t>(max_players)) player = static_cast<std::size_t>(*number);
        }
        if (!player) {
            config.warnings.push_back("line " + std::to_string(node.line) + ": unknown top-level key \"" + key + "\" ignored");
            continue;
        }
        any_player = true;
        auto& out = config.players[player - 1];
        const auto warn = [&](const yaml::Node& at, const std::string& what) {
            config.warnings.push_back("line " + std::to_string(at.line) + ": Player " + std::to_string(player) + ": " + what);
        };
        if (!node.is_map) { warn(node, "expected a map"); continue; }
        if (const auto* h = node.find("Handler")) {
            if (const auto handler = handler_from_name(h->scalar)) out.handler = *handler;
            else { out.unknown_handler = h->scalar; warn(*h, "unknown handler \"" + h->scalar + "\" (treated as Null)"); }
        }
        out.config = defaults_for(out.handler); // the handler's init_config defaults first, then the file's values
        out.device = default_device(Handler::null);
        if (const auto* d = node.find("Device")) out.device = d->scalar;
        if (const auto* b = node.find("Buddy Device")) out.buddy_device = b->scalar;
        if (const auto* s = node.find("Saved Configurations")) out.saved_configurations = *s;
        for (const auto& [k, v] : node.items)
            if (k != "Handler" && k != "Device" && k != "Config" && k != "Buddy Device" && k != "Saved Configurations")
                warn(v, "unknown key \"" + k + "\" ignored");
        const auto* cfg = node.find("Config");
        if (!cfg) continue;
        if (!cfg->is_map) { warn(*cfg, "Config is not a map"); continue; }
        std::vector<std::string> field_warnings;
        out.config = pad_config_from_yaml(out.handler, *cfg, &field_warnings);
        for (auto& w : field_warnings) config.warnings.push_back(w.insert(w.find(':') + 2, "Player " + std::to_string(player) + ": "));
    }
    if (!any_player) return empty_file_config(); // RPCS3: a missing or empty file gives player 1 the keyboard
    return config;
}

PadConfig pad_config_from_yaml(Handler handler, const yaml::Node& cfg, std::vector<std::string>* warnings) {
    PadConfig out = defaults_for(handler);
    const auto warn = [&](const yaml::Node& at, const std::string& what) {
        if (warnings) warnings->push_back("line " + std::to_string(at.line) + ": " + what);
    };
    for (const auto& [k, v] : cfg.items) {
        const auto field = std::find_if(fields.begin(), fields.end(), [&](const Field& f) { return f.key == k; });
        if (field == fields.end()) { warn(v, "unknown Config key \"" + k + "\" ignored"); continue; }
        std::visit([&](auto member) {
            using T = std::remove_cvref_t<decltype(out.*member)>;
            if constexpr (std::is_same_v<T, std::string>) {
                if (v.is_map) { warn(v, k + " is not a string"); return; }
                if (k == "Mouse Movement Mode" && v.scalar != "Relative" && v.scalar != "Absolute") {
                    warn(v, k + " must be Relative or Absolute, got \"" + v.scalar + "\" (default kept)");
                    return;
                }
                out.*member = v.scalar;
            } else if constexpr (std::is_same_v<T, std::uint32_t>) {
                const auto n = v.is_map ? std::nullopt : parse_int(v.scalar);
                if (!n || *n < field->min || *n > field->max) {
                    warn(v, k + " must be a whole number from " + std::to_string(field->min) + " to " + std::to_string(field->max) + ", got \"" +
                                v.scalar + "\" (default kept)");
                    return;
                }
                out.*member = static_cast<std::uint32_t>(*n);
            } else if constexpr (std::is_same_v<T, bool>) {
                const auto b = v.is_map ? std::nullopt : parse_bool(v.scalar);
                if (!b) { warn(v, k + " must be true or false, got \"" + v.scalar + "\" (default kept)"); return; }
                out.*member = *b;
            } else {
                if (!v.is_map) { warn(v, k + " must have Axis / Mirrored / Shift"); return; }
                MotionAxis& axis = out.*member;
                if (const auto* a = v.find("Axis")) axis.axis = a->scalar;
                if (const auto* m = v.find("Mirrored")) {
                    if (const auto b = parse_bool(m->scalar)) axis.mirrored = *b;
                    else warn(*m, k + " Mirrored must be true or false");
                }
                if (const auto* s = v.find("Shift")) {
                    const auto n = parse_int(s->scalar);
                    if (n && *n >= -1023 && *n <= 1023) axis.shift = static_cast<std::int32_t>(*n);
                    else warn(*s, k + " Shift must be from -1023 to 1023");
                }
            }
        }, field->member);
    }
    return out;
}

yaml::Node pad_config_to_yaml(const PadConfig& config) {
    yaml::Node cfg;
    cfg.is_map = true;
    for (const auto& field : fields) {
        std::visit([&](auto member) {
            using T = std::remove_cvref_t<decltype(config.*member)>;
            yaml::Node& item = cfg.set(field.key);
            if constexpr (std::is_same_v<T, std::string>) item = yaml::Node::value(config.*member);
            else if constexpr (std::is_same_v<T, std::uint32_t>) item = yaml::Node::value(std::to_string(config.*member));
            else if constexpr (std::is_same_v<T, bool>) item = yaml::Node::value(config.*member ? "true" : "false");
            else {
                const MotionAxis& axis = config.*member;
                item.set("Axis") = yaml::Node::value(axis.axis);
                item.set("Mirrored") = yaml::Node::value(axis.mirrored ? "true" : "false");
                item.set("Shift") = yaml::Node::value(std::to_string(axis.shift));
            }
        }, field.member);
    }
    return cfg;
}

std::string write_input_config(const InputConfig& config) {
    yaml::Node root;
    for (std::size_t p = 0; p < max_players; ++p) {
        const auto& player = config.players[p];
        yaml::Node& node = root.set("Player " + std::to_string(p + 1) + " Input");
        node.set("Handler") = yaml::Node::value(player.unknown_handler.empty() ? std::string(handler_name(player.handler)) : player.unknown_handler);
        node.set("Device") = yaml::Node::value(player.device);
        node.set("Config") = pad_config_to_yaml(player.config);
        node.set("Buddy Device") = yaml::Node::value(player.buddy_device);
        if (player.saved_configurations) node.set("Saved Configurations") = *player.saved_configurations;
    }
    return yaml::emit(root);
}

ResolvedProfile resolve_profile(const std::filesystem::path& dir, std::string_view override_profile) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto global = dir / "global";
    if (!override_profile.empty()) {
        const auto file = global / (std::string(override_profile) + ".yml");
        if (skate3::io::is_regular_file(file, ec)) return {file, std::string(override_profile), {}, "config.ini controller_profile"};
    }
    for (const auto title : skate3_title_ids) {
        const auto file = dir / std::string(title) / "Default.yml";
        if (skate3::io::is_regular_file(file, ec)) return {file, std::string(title), std::string(title), "per-game config " + std::string(title)};
    }
    std::string active;
    bool ok = false;
    const std::string text = read_file(dir / "active_input_configurations.yml", ok);
    if (ok)
        if (const auto root = yaml::parse(text))
            if (const auto* map = root->find("Active Configurations")) {
                for (const auto title : skate3_title_ids)
                    if (const auto* entry = map->find(title); entry && !entry->scalar.empty() && active.empty()) active = entry->scalar;
                if (active.empty())
                    if (const auto* entry = map->find("global")) active = entry->scalar;
            }
    if (!active.empty()) {
        const auto file = global / (active + ".yml");
        if (skate3::io::is_regular_file(file, ec)) return {file, active, {}, "active_input_configurations.yml"};
    }
    if (skate3::io::is_regular_file(global / "Default.yml", ec)) return {global / "Default.yml", "Default", {}, "global\\Default.yml"};
    std::vector<fs::path> loose;
    for (const auto& entry : skate3::io::directory_iterator(dir, ec))
        if (entry.is_regular_file() && entry.path().extension() == ".yml" && entry.path().filename() != "active_input_configurations.yml" &&
            skate3::io::plain_name(entry.path().filename()))
            loose.push_back(dir / entry.path().filename());
    if (loose.size() == 1) return {loose.front(), loose.front().stem().string(), {}, "the only .yml in input_configs"};
    return {};
}

std::vector<std::string> list_profiles(const std::filesystem::path& dir) {
    std::vector<std::string> names;
    std::error_code ec;
    for (const auto& entry : skate3::io::directory_iterator(dir / "global", ec))
        if (entry.is_regular_file() && entry.path().extension() == ".yml" && skate3::io::plain_name(entry.path().filename()))
            names.push_back(entry.path().stem().string());
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        if ((a == "Default") != (b == "Default")) return a == "Default";
        return a < b;
    });
    return names;
}

namespace {
// Writes <file>.tmp and renames it over `file`, so a running game never reads half a file (it reloads on a change).
bool write_whole_file(const std::filesystem::path& file, const std::string& text, std::string* error) {
    auto temp = file;
    temp += ".tmp";
    {
        skate3::io::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out || !(out << text) || !out.flush()) { if (error) *error = "cannot write " + file.string(); return false; }
    }
    std::error_code ec;
    skate3::io::rename(temp, file, ec);
    if (ec) {
        skate3::io::remove(temp, ec);
        if (error) *error = "cannot write " + file.string();
        return false;
    }
    return true;
}
} // namespace

bool save_profile(const std::filesystem::path& dir, const std::filesystem::path& file, const InputConfig& config, std::string_view active_key,
                  std::string_view profile, std::string* error) {
    std::error_code ec;
    skate3::io::create_directories(file.parent_path(), ec);
    if (!write_whole_file(file, write_input_config(config), error)) return false;
    if (active_key.empty()) return true;
    yaml::Node root;
    bool ok = false;
    const auto active_file = dir / "active_input_configurations.yml";
    const std::string text = read_file(active_file, ok);
    if (ok)
        if (auto parsed = yaml::parse(text)) root = std::move(*parsed);
    root.is_map = true;
    yaml::Node& map = root.set("Active Configurations");
    map.is_map = true;
    map.set(active_key) = yaml::Node::value(std::string(profile));
    return write_whole_file(active_file, yaml::emit(root), error);
}

} // namespace skate3::input::pad
