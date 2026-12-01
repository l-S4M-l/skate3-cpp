// HOST input: the controller config app's model. See include/skate3/input/pad_editor.hpp.
#include "skate3/input/pad_editor.hpp"
#include "skate3/io/long_path.hpp"

#include "skate3/input/ps_pads.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>

namespace skate3::input::pad {
namespace {

const Field* field(std::string_view key) {
    for (const auto& f : pad_fields())
        if (f.key == key) return &f;
    return nullptr;
}
const std::string* binding_of(const PadConfig& c, std::string_view key) {
    const Field* f = field(key);
    if (!f || !f->is_button) return nullptr;
    const auto* m = std::get_if<std::string PadConfig::*>(&f->member);
    return m ? &(c.*(*m)) : nullptr;
}

std::string device_prefix_of(Handler h) {
    switch (h) {
    case Handler::ds3: return "DS3 Pad #";
    case Handler::ds4: return "DS4 Pad #";
    case Handler::dualsense: return "DualSense Pad #";
    case Handler::xinput: return "XInput Pad #";
    case Handler::mm: return "Joystick #";
    default: return {};
    }
}

// RPCS3 keeps a handler's settings in Saved Configurations only when they differ from its defaults.
bool default_for_handler(const PlayerConfig& p) {
    PadConfig a = p.config, b = defaults_for(p.handler);
    a.vendor_id = b.vendor_id;
    a.product_id = b.product_id;
    return a == b && p.device == default_device(p.handler);
}

std::string read_text(const std::filesystem::path& path, bool& ok) {
    skate3::io::ifstream in(path, std::ios::binary);
    ok = static_cast<bool>(in);
    std::ostringstream text;
    if (ok) text << in.rdbuf();
    return text.str();
}

bool blank(std::string_view text) {
    return std::all_of(text.begin(), text.end(), [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; });
}

bool write_whole_file(const std::filesystem::path& file, const std::string& text) {
    auto temp = file;
    temp += ".tmp";
    {
        skate3::io::ofstream out(temp, std::ios::binary | std::ios::trunc);
        if (!out || !(out << text) || !out.flush()) return false;
    }
    std::error_code ec;
    skate3::io::rename(temp, file, ec);
    if (ec) skate3::io::remove(temp, ec);
    return !ec;
}

// active_input_configurations.yml: the global profile it names, and setting it (the rest of the file is kept).
std::optional<yaml::Node> read_active(const std::filesystem::path& dir) {
    bool ok = false;
    const std::string text = read_text(dir / "active_input_configurations.yml", ok);
    if (!ok) return std::nullopt;
    return yaml::parse(text);
}
std::string active_global(const std::filesystem::path& dir) {
    if (const auto root = read_active(dir))
        if (const auto* map = root->find("Active Configurations"))
            if (const auto* entry = map->find("global")) return entry->scalar;
    return {};
}
void set_active_global(const std::filesystem::path& dir, const std::string& profile) {
    yaml::Node root;
    if (auto parsed = read_active(dir)) root = std::move(*parsed);
    root.is_map = true;
    yaml::Node& map = root.set("Active Configurations");
    map.is_map = true;
    map.set("global") = yaml::Node::value(profile);
    write_whole_file(dir / "active_input_configurations.yml", yaml::emit(root));
}

std::string shown_path(const std::filesystem::path& file, const std::filesystem::path& dir) {
    std::error_code ec;
    const auto relative = std::filesystem::relative(file, dir, ec);
    return ec || relative.empty() ? file.string() : relative.string();
}

int device_number_of(const std::string& name) {
    const auto hash = name.rfind('#');
    return hash == std::string::npos ? 0 : std::atoi(name.c_str() + hash + 1);
}

bool same_name(std::string a, std::string b) {
    const auto lower = [](std::string& s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
    lower(a);
    lower(b);
    return a == b;
}

} // namespace

std::string* binding_member(PadConfig& config, std::string_view key) { return const_cast<std::string*>(binding_of(config, key)); }

BindingCapture::Step BindingCapture::update(const std::vector<std::string>& pressed, double seconds) {
    const auto has = [](const std::vector<std::string>& list, const std::string& name) { return std::find(list.begin(), list.end(), name) != list.end(); };
    remaining -= seconds;
    if (!started_) {
        started_ = true;
        resting_ = pressed; // held when the binding started: ignored until let go
    } else {
        std::erase_if(resting_, [&](const std::string& name) { return !has(pressed, name); }); // let go: a normal input again
        bool fresh = false;
        for (const auto& name : pressed)
            if (!has(resting_, name)) {
                fresh = true;
                if (!has(held, name)) held.push_back(name);
            }
        if (!fresh && !held.empty()) return Step::done; // everything pressed for the binding was let go
    }
    if (remaining <= 0.0) return held.empty() ? Step::timed_out : Step::done;
    return Step::waiting;
}

std::string display_binding(std::string_view mapping) {
    if (mapping.empty()) return "-";
    std::string out;
    for (const auto& combo : split_buttons(mapping)) {
        if (!out.empty()) out += ", ";
        for (std::size_t i = 0; i < combo.size(); ++i) out += (i ? " + " : "") + combo[i];
    }
    return out;
}

Editor::Editor(Manager& pads, std::filesystem::path input_configs) : pads_(pads), dir_(std::move(input_configs)) {
    refresh_profiles();
    const auto resolved = resolve_profile(dir_);
    std::string pick = "Default";
    if (!resolved.file.empty()) pick = resolved.title_id.empty() ? resolved.profile : resolved.title_id;
    select_profile(pick);
    status.clear();
}

void Editor::refresh_profiles() {
    profiles_ = list_profiles(dir_);
    if (std::find(profiles_.begin(), profiles_.end(), "Default") == profiles_.end()) profiles_.insert(profiles_.begin(), "Default");
    std::error_code ec;
    for (const auto title : skate3_title_ids)
        if (skate3::io::is_regular_file(dir_ / std::string(title) / "Default.yml", ec)) profiles_.emplace_back(title);
    lone_file_.clear();
    const auto resolved = resolve_profile(dir_);
    if (resolved.how == "the only .yml in input_configs") {
        lone_file_ = resolved.file;
        if (std::find(profiles_.begin(), profiles_.end(), resolved.profile) == profiles_.end()) profiles_.push_back(resolved.profile);
    }
}

void Editor::select_profile(const std::string& name) {
    capture_.reset();
    profile_ = name;
    title_id_.clear();
    active_key_ = "global";
    active_name_ = name;
    if (std::find(skate3_title_ids.begin(), skate3_title_ids.end(), name) != skate3_title_ids.end()) {
        title_id_ = name; // the per-game config: <title id>\Default.yml, the active file is left alone
        file_ = dir_ / name / "Default.yml";
        active_key_.clear();
    } else if (!lone_file_.empty() && lone_file_.stem().string() == name && !skate3::io::exists(dir_ / "global" / (name + ".yml"))) {
        file_ = lone_file_;
        active_key_.clear();
    } else {
        file_ = dir_ / "global" / (name + ".yml");
    }
    load();
    slow_timer_ = 1e9;
}

void Editor::load() {
    std::error_code ec;
    file_exists_ = skate3::io::is_regular_file(file_, ec);
    status.clear();
    if (file_exists_) {
        bool ok = false;
        const std::string text = read_text(file_, ok);
        std::string error;
        if (blank(text)) {
            draft_ = empty_file_config(); // RPCS3 reads an empty file as player 1 = Keyboard
        } else if (auto parsed = parse_input_config(text, &error)) {
            draft_ = std::move(*parsed);
            if (!draft_.warnings.empty())
                status = shown_path(file_, dir_) + ": " + std::to_string(draft_.warnings.size()) + " warning(s), the first: " + draft_.warnings.front();
        } else {
            draft_ = empty_file_config();
            status = "Could not read " + shown_path(file_, dir_) + " (" + error + "); Save replaces it.";
        }
    } else {
        draft_ = automatic_draft(); // nothing saved yet: what the game does now, written as a config
    }
    draft_.warnings.clear();
    applied_ = draft_;
    mapped_ = false;
}

InputConfig Editor::automatic_draft() const {
    // Automatic mode as a config: each XInput pad in its own slot, the PlayStation pads in the free slots, the handler's defaults.
    InputConfig c;
    for (auto& p : c.players) p.config = defaults_for(Handler::null);
    std::array<bool, game_slots> used{};
    const auto assign = [&](std::size_t slot, Handler h, const std::string& device) {
        auto& p = c.players[slot];
        p.handler = h;
        p.device = device;
        p.config = defaults_for(h);
        p.buddy_device = "";
        used[slot] = true;
    };
    const auto devices = pads_.devices();
    for (const auto& d : devices)
        if (d.handler == Handler::xinput)
            if (const int n = device_number_of(d.name); n >= 1 && n <= static_cast<int>(game_slots) && !used[static_cast<std::size_t>(n - 1)])
                assign(static_cast<std::size_t>(n - 1), d.handler, d.name);
    for (const auto& d : devices)
        if (d.handler == Handler::ds3 || d.handler == Handler::ds4 || d.handler == Handler::dualsense)
            for (std::size_t slot = 0; slot < game_slots; ++slot)
                if (!used[slot]) { assign(slot, d.handler, d.name); break; }
    return c;
}

bool Editor::add_profile(const std::string& raw_name, std::string* error) {
    std::string name = raw_name;
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.back()))) name.pop_back();
    while (!name.empty() && std::isspace(static_cast<unsigned char>(name.front()))) name.erase(name.begin());
    std::string problem;
    if (name.empty()) problem = "Enter a name.";
    else if (name.find_first_of(".\\/:*?\"<>|") != std::string::npos) problem = "A profile name can't contain . \\ / : * ? \" < > |";
    else if (std::any_of(profiles_.begin(), profiles_.end(), [&](const std::string& p) { return same_name(p, name); })) problem = "\"" + name + "\" already exists.";
    std::error_code ec;
    if (problem.empty()) {
        skate3::io::create_directories(dir_ / "global", ec);
        skate3::io::ofstream out(dir_ / "global" / (name + ".yml"), std::ios::binary | std::ios::trunc); // RPCS3 creates an empty file
        if (!out) problem = "Could not create " + shown_path(dir_ / "global" / (name + ".yml"), dir_) + ".";
    }
    if (!problem.empty()) {
        status = problem;
        if (error) *error = problem;
        return false;
    }
    refresh_profiles();
    select_profile(name);
    status = "Added the profile \"" + name + "\" (RPCS3 starts a new profile with player 1 on the keyboard). Save makes it the one the game uses.";
    return true;
}

bool Editor::remove_profile(std::string* error) {
    if (profile_ == "Default" || is_title_config() || file_ == lone_file_) {
        status = "Default and the per-game configs can't be removed.";
        if (error) *error = status;
        return false;
    }
    std::error_code ec;
    skate3::io::remove(file_, ec);
    if (ec) {
        status = "Could not remove " + shown_path(file_, dir_) + ".";
        if (error) *error = status;
        return false;
    }
    const std::string removed = profile_;
    if (active_global(dir_) == removed) set_active_global(dir_, "Default");
    refresh_profiles();
    select_profile("Default");
    status = "Removed the profile \"" + removed + "\".";
    return true;
}

void Editor::set_player(int player) {
    capture_.reset();
    player_ = std::clamp(player, 0, static_cast<int>(max_players) - 1);
    mapped_ = false;
}

Handler Editor::native_handler() const {
    const auto& p = current();
    return p.handler == Handler::sdl ? sdl_native_handler(p.device) : p.handler;
}

void Editor::set_handler(Handler handler) {
    // RPCS3 (PR #19289): the old handler's settings go into Saved Configurations, the new handler's come back from there or
    // start from its defaults.
    auto& p = current();
    if (handler == p.handler) return;
    capture_.reset();
    if (p.handler != Handler::null) {
        yaml::Node& saved = p.saved_configurations ? *p.saved_configurations : p.saved_configurations.emplace();
        saved.is_map = true;
        if (!default_for_handler(p)) {
            yaml::Node& entry = saved.set(handler_name(p.handler));
            entry.items.clear();
            entry.set("Device") = yaml::Node::value(p.device);
            entry.set("Buddy Device") = yaml::Node::value(p.buddy_device);
            entry.set("Config") = pad_config_to_yaml(p.config);
        }
        if (saved.items.empty()) p.saved_configurations.reset();
    }
    p.handler = handler;
    p.unknown_handler.clear();
    p.config = defaults_for(handler);
    p.device = default_device(handler);
    if (p.saved_configurations)
        if (const auto* entry = p.saved_configurations->find(handler_name(handler))) {
            if (const auto* d = entry->find("Device")) p.device = d->scalar;
            if (const auto* c = entry->find("Config")) p.config = pad_config_from_yaml(handler, *c);
        }
    // A connected pad of the new type is the likelier pick than "#1" when #1 is not there.
    if (device_detail(p.device) == "not connected")
        for (const auto& d : devices_)
            if (d.handler == handler) { p.device = d.name; break; }
    mapped_ = false;
}

std::vector<std::string> Editor::device_choices() const {
    const Handler h = current().handler;
    if (h == Handler::null) return {"Null"};
    if (h == Handler::keyboard) return {"Keyboard"};
    std::vector<std::string> out;
    if (const std::string prefix = device_prefix_of(h); !prefix.empty())
        for (int n = 1; n <= 4; ++n) out.push_back(prefix + std::to_string(n));
    for (const auto& d : devices_)
        if (d.handler == h && std::find(out.begin(), out.end(), d.name) == out.end()) out.push_back(d.name);
    if (std::find(out.begin(), out.end(), current().device) == out.end()) out.insert(out.begin(), current().device);
    return out;
}

std::string Editor::device_detail(const std::string& device) const {
    const Handler h = native_handler();
    if (current().handler == Handler::null) return {};
    for (const auto& d : devices_)
        if (d.handler == h && (d.name == device || (current().handler == Handler::sdl && device_number_of(d.name) == std::max(1, device_number_of(device)))))
            return d.detail.empty() ? std::string("connected") : "connected, " + d.detail;
    return "not connected";
}

void Editor::restore_defaults() {
    auto& p = current();
    p.config = defaults_for(p.handler);
    status = "Player " + std::to_string(player_ + 1) + ": the " + std::string(handler_name(p.handler)) + " defaults.";
    mapped_ = false;
}

bool Editor::dirty() const { return write_input_config(draft_) != write_input_config(applied_); }

bool Editor::save(std::string* error) {
    // RPCS3's dialog writes the Device Class product's ids on save: Standard (Pad) = PS3 Controller, 054C:0268.
    for (auto& p : draft_.players)
        if (p.handler != Handler::null && p.config.device_class_type == 0) {
            p.config.vendor_id = 1356;
            p.config.product_id = 616;
        }
    std::string problem;
    if (!save_profile(dir_, file_, draft_, active_key_, active_name_, &problem)) {
        status = "Could not save: " + problem;
        if (error) *error = problem;
        return false;
    }
    applied_ = draft_;
    file_exists_ = true;
    refresh_profiles();
    slow_timer_ = 1e9;
    status = "Saved " + shown_path(file_, dir_) + ". A running game picks it up within 2 seconds.";
    return true;
}

void Editor::revert() {
    capture_.reset();
    load();
    if (status.empty()) status = file_exists_ ? "Back to what " + shown_path(file_, dir_) + " holds." : std::string("Back to the automatic layout.");
}

bool Editor::start_capture(std::string key, bool alternative) {
    if (!binding_member(current().config, key)) return false;
    if (current().handler == Handler::sdl) {
        status = "This player uses RPCS3's SDL handler: switch the handler to the pad's own type to bind here.";
        return false;
    }
    const Handler h = native_handler();
    if (h == Handler::null || !handler_supported(h) || key_table(h).keys.size() <= 1) {
        status = "Choose a handler and a device first.";
        return false;
    }
    capture_.emplace(std::move(key), alternative);
    status = "Press the input(s) for " + capture_->key + " on " + current().device + (alternative ? " (adds an alternative)" : "") +
             ". Hold several for a combo; Esc cancels." + (live_.connected ? "" : " (" + current().device + " is not connected.)");
    return true;
}

void Editor::cancel_capture() {
    if (!capture_) return;
    status = capture_->key + " unchanged.";
    capture_.reset();
}

void Editor::clear_binding(std::string_view key) {
    if (auto* s = binding_member(current().config, key)) {
        s->clear();
        status = std::string(key) + " cleared.";
    }
}

std::vector<std::string> Editor::pressed_names(const std::vector<std::uint16_t>& values) const {
    const Handler h = native_handler();
    const auto& table = key_table(h);
    std::vector<std::string> pressed;
    std::vector<std::uint32_t> keys_seen; // the keyboard table names some keys twice ("Ins" / "Insert"): the first name wins
    for (std::size_t i = 1; i < table.keys.size() && i < values.size(); ++i) {
        const auto& key = table.keys[i];
        if (h == Handler::keyboard) {
            if (key.native >= keyboard_unsupported || key.native == 0x1B) continue; // Esc cancels a binding
            if (std::find(keys_seen.begin(), keys_seen.end(), key.native) != keys_seen.end()) continue;
            keys_seen.push_back(key.native);
        }
        // XInput's "LT+" / "LT-" / "RT+" / "RT-" are halves of the same trigger as "LT" / "RT" ("LT-" reads fully pressed at
        // rest): a trigger press binds as "LT" / "RT", as it does in RPCS3.
        if (h == Handler::xinput && (key.native == xinput_key::lt_pos || key.native == xinput_key::lt_neg || key.native == xinput_key::rt_pos ||
                                     key.native == xinput_key::rt_neg))
            continue;
        std::uint32_t threshold = 0;
        if (key.kind == KeyKind::left_stick || key.kind == KeyKind::right_stick) threshold = table.thumb_max / 2;
        else if (key.kind == KeyKind::left_trigger || key.kind == KeyKind::right_trigger) threshold = table.trigger_max / 2;
        else if (h == Handler::mm && key.native >= mm_key::axis && key.native < mm_key::pov) threshold = 127;
        if (values[i] > threshold) pressed.emplace_back(key.name);
    }
    return pressed;
}

bool Editor::binding_active(std::string_view key) const {
    if (live_.pressed.empty()) return false;
    const std::string* mapping = binding_of(current().config, key);
    if (!mapping || mapping->empty()) return false;
    for (const auto& combo : split_buttons(*mapping))
        if (!combo.empty() && std::all_of(combo.begin(), combo.end(), [&](const std::string& name) {
                return std::find(live_.pressed.begin(), live_.pressed.end(), name) != live_.pressed.end();
            }))
            return true;
    return false;
}

void Editor::update(double seconds) {
    if ((slow_timer_ += seconds) >= 1.0) {
        slow_timer_ = 0.0;
        devices_ = pads_.devices();
        if (!file_exists_ && !capture_ && !dirty()) { // follow the pads as they connect until the layout is edited
            auto layout = automatic_draft();
            if (write_input_config(layout) != write_input_config(applied_)) {
                draft_ = applied_ = std::move(layout);
                mapped_ = false;
            }
        }
        const auto resolved = resolve_profile(dir_);
        std::error_code ec;
        if (resolved.file.empty())
            game_status_ = "The game has no config file yet: automatic mode (Xbox pads as always, PlayStation pads with RPCS3's defaults).";
        else
            game_status_ = "The game reads " + shown_path(resolved.file, dir_) +
                           (skate3::io::equivalent(resolved.file, file_, ec) ? std::string(".") : std::string(", not the file shown here."));
    }

    const Handler h = native_handler();
    live_.values = h != Handler::null && handler_supported(h) ? pads_.raw_values(h, current().device) : std::vector<std::uint16_t>{};
    live_.connected = !live_.values.empty();
    live_.pressed = pressed_names(live_.values);

    if (capture_) {
        switch (capture_->update(live_.pressed, seconds)) {
        case BindingCapture::Step::done:
            if (auto* s = binding_member(current().config, capture_->key)) {
                auto combos = capture_->alternative ? split_buttons(*s) : std::vector<std::vector<std::string>>{};
                combos.push_back(capture_->held);
                *s = join_buttons(std::move(combos));
                status = capture_->key + ": " + display_binding(*s);
            }
            capture_.reset();
            break;
        case BindingCapture::Step::timed_out:
            status = live_.connected ? "No input: " + capture_->key + " unchanged."
                                     : current().device + " is not connected: pick your pad under Devices (" + capture_->key + " unchanged).";
            capture_.reset();
            break;
        case BindingCapture::Step::waiting: break;
        }
    }

    const auto& p = current();
    if (!mapped_ || mapped_handler_ != p.handler || mapped_device_ != p.device || !(mapped_config_ == p.config)) {
        raw_mapper_ = emulated_mapper_ = Mapper{};
        if (h != Handler::null && handler_supported(h)) {
            const PadConfig config = p.handler == Handler::sdl ? translate_sdl_config(p.config, h) : p.config;
            PadConfig raw = config; // the stick preview's grey dot: the input before RPCS3's processing
            raw.lstickdeadzone = raw.rstickdeadzone = raw.lstick_anti_deadzone = raw.rstick_anti_deadzone = 0;
            raw.lstickmultiplier = raw.rstickmultiplier = 100;
            raw.lpadsquircling = raw.rpadsquircling = 0;
            raw.ltriggerthreshold = raw.rtriggerthreshold = 0;
            raw_mapper_ = Mapper(h, raw);
            emulated_mapper_ = Mapper(h, config);
        }
        mapped_ = true;
        mapped_handler_ = p.handler;
        mapped_device_ = p.device;
        mapped_config_ = p.config;
    }
    if (live_.connected) {
        live_.raw = raw_mapper_.update(live_.values, seconds);
        live_.emulated = emulated_mapper_.update(live_.values, seconds);
        live_.game = to_xbox(live_.emulated);
    } else {
        live_.raw = live_.emulated = Ps3Pad{};
        live_.game = XboxPad{};
    }
}

} // namespace skate3::input::pad
