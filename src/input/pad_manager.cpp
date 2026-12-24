// HOST input (Windows): the game's pads. See include/skate3/input/pad_manager.hpp.
#include "skate3/input/pad_manager.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/io/plain_name.hpp"

#include "skate3/input/hid.hpp"
#include "skate3/input/winmm_guard.hpp"

#include <windows.h>
#include <Xinput.h>
#include <mmsystem.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <iostream>
#include <thread>

namespace skate3::input::pad {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

struct HidPad {
    ps::Model model = ps::Model::ds4;
    int number = 0;              // RPCS3's slot number: "DS4 Pad #<number>"
    std::uint64_t sequence = 0;  // connection order (automatic slot assignment)
    hid::DeviceInfo info;
    std::unique_ptr<hid::Device> device;
    bool is_virtual = false;
    // worker thread only
    std::uint8_t ds3_report_id = 0;
    Clock::time_point full_mode_request{};
    std::uint8_t bt_sequence = 0;
    bool lightbar_setup_sent = false;
    ps::Output sent{};
    bool sent_once = false;
    Clock::time_point blink_at{};
    Clock::time_point write_retry{}; // after a failed output write: the next try (the write can block the worker for 50 ms)
    Clock::time_point last_report{}; // ==== controller reconnect ==== when its last input report came (opening counts as one)
    std::uint32_t reports = 0;       // input reports since it was opened (the silence watch starts once it streams)
    bool blink_dark = false;
    // shared (Impl::mutex)
    ps::State state{};
    bool has_state = false;
    bool dead = false;
    ps::Output wanted{};
    bool want_output = false;
    bool blink = false; // DualSense low-battery blink (the lightbar toggles every 500 ms)
};

Handler handler_of(ps::Model m) {
    switch (m) {
    case ps::Model::ds3: return Handler::ds3;
    case ps::Model::ds4: return Handler::ds4;
    case ps::Model::dualsense: return Handler::dualsense;
    }
    return Handler::null;
}

// The trailing number of a device name ("DS4 Pad #2" -> 2, "PS5 Controller 1" -> 1); 0 when there is none.
int device_number(std::string_view name) {
    std::size_t end = name.size();
    while (end > 0 && name[end - 1] == ' ') --end;
    std::size_t begin = end;
    while (begin > 0 && name[begin - 1] >= '0' && name[begin - 1] <= '9') --begin;
    if (begin == end) return 0;
    return std::atoi(std::string(name.substr(begin, end - begin)).c_str());
}

bool our_window_has_focus() {
    DWORD pid = 0;
    const HWND foreground = GetForegroundWindow();
    if (!foreground) return false;
    GetWindowThreadProcessId(foreground, &pid);
    return pid == GetCurrentProcessId();
}

std::string connection(const HidPad& pad) {
    if (pad.is_virtual) return pad.info.bluetooth ? "virtual, Bluetooth reports" : "virtual, USB reports";
    return pad.info.bluetooth ? "Bluetooth" : "USB";
}

// The scripted virtual pad (--virtual-pad), by poll() call: 0-59 neutral, 60-179 Cross (push), 180-239 Cross + left stick
// right, 240-269 neutral, 270-329 R2 200 + left stick up, 330-359 neutral, 360-389 d-pad up, 390-419 neutral, 420-434
// Circle, 435-479 neutral, then again from the start.
ps::Synthetic virtual_script(std::uint64_t frame) {
    ps::Synthetic s;
    frame %= 480; // repeats, so a long run shows a config change the config app saved mid-run
    if (frame >= 60 && frame < 240) s.cross = true;
    if (frame >= 180 && frame < 240) s.lx = 255;
    if (frame >= 270 && frame < 330) { s.r2 = 200; s.ly = 0; }
    if (frame >= 360 && frame < 390) s.hat = 0;
    if (frame >= 420 && frame < 435) s.circle = true;
    return s;
}

// --virtual-pad-input "FROM-TO:button+button,..." (ManagerOptions::virtual_input): only the listed buttons, held on poll() calls
// FROM..TO inclusive; everything else neutral. lsup / lsright / rsdown ...: a stick pushed all the way. Unknown names are ignored.
ps::Synthetic virtual_input_script(std::string_view spec, std::uint64_t frame) {
    ps::Synthetic s;
    while (!spec.empty()) {
        const auto comma = spec.find(',');
        const auto item = spec.substr(0, comma);
        spec = comma == std::string_view::npos ? std::string_view{} : spec.substr(comma + 1);
        const auto colon = item.find(':'), dash = item.find('-');
        if (colon == std::string_view::npos || dash == std::string_view::npos || dash > colon) continue;
        std::uint64_t from = 0, to = 0;
        if (std::from_chars(item.data(), item.data() + dash, from).ec != std::errc{} ||
            std::from_chars(item.data() + dash + 1, item.data() + colon, to).ec != std::errc{} || frame < from || frame > to)
            continue;
        auto names = item.substr(colon + 1);
        while (!names.empty()) {
            const auto plus = names.find('+');
            const auto n = names.substr(0, plus);
            names = plus == std::string_view::npos ? std::string_view{} : names.substr(plus + 1);
            if (n == "cross") s.cross = true; else if (n == "circle") s.circle = true; else if (n == "square") s.square = true;
            else if (n == "triangle") s.triangle = true; else if (n == "l1") s.l1 = true; else if (n == "r1") s.r1 = true;
            else if (n == "l2") s.l2 = 255; else if (n == "r2") s.r2 = 255; else if (n == "l3") s.l3 = true; else if (n == "r3") s.r3 = true;
            else if (n == "start") s.start = true; else if (n == "select") s.select = true; else if (n == "ps") s.ps = true;
            else if (n == "up") s.hat = 0; else if (n == "right") s.hat = 2; else if (n == "down") s.hat = 4; else if (n == "left") s.hat = 6;
            else if (n == "lsup") s.ly = 0; else if (n == "lsright") s.lx = 255; else if (n == "lsdown") s.ly = 255; else if (n == "lsleft") s.lx = 0;
            else if (n == "rsup") s.ry = 0; else if (n == "rsright") s.rx = 255; else if (n == "rsdown") s.ry = 255; else if (n == "rsleft") s.rx = 0;
        }
    }
    return s;
}

// INFERRED (RPCS3's 12-entry table was not readable): red -> green with the battery, scaled by the brightness percent.
void battery_colour(int percent, std::uint32_t brightness, ps::Output& out) {
    const float level = std::clamp(percent, 0, 100) / 100.f, scale = std::clamp<std::uint32_t>(brightness, 0, 100) / 100.f;
    out.r = static_cast<std::uint8_t>(255.f * (1.f - level) * scale);
    out.g = static_cast<std::uint8_t>(255.f * level * scale);
    out.b = 0;
}

} // namespace

int xinput_number_for(int configured, const std::array<bool, 4>& connected, const std::array<bool, 4>& claimed) {
    if (configured >= 1 && configured <= 4 && connected[static_cast<std::size_t>(configured - 1)]) return configured;
    for (int n = 1; n <= 4; ++n)
        if (n != configured && connected[static_cast<std::size_t>(n - 1)] && !claimed[static_cast<std::size_t>(n - 1)]) return n;
    return 0;
}

struct Manager::Impl {
    ManagerOptions options;
    mutable std::mutex mutex;
    std::vector<std::shared_ptr<HidPad>> pads; // guarded by mutex
    std::uint64_t next_sequence = 1;
    std::thread worker;
    std::atomic<bool> stop{false};

    // game thread
    std::array<Clock::time_point, XUSER_MAX_COUNT> empty_slot_retry{};
    using GetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    HMODULE xinput_ex_module = nullptr;
    GetStateFn get_state_ex = nullptr;
    std::array<Mapper, game_slots> mappers{};
    std::array<Handler, game_slots> native{};
    std::map<std::uint64_t, Mapper> auto_mappers;
    std::array<std::string, game_slots> sources{};
    std::array<int, game_slots> batteries{-1, -1, -1, -1};
    std::array<std::optional<XboxPad>, game_slots> traced{};
    std::array<std::string, game_slots> logged_source{};
    std::array<Clock::time_point, 16> joystick_retry{};
    // ==== controller reconnect ==== a PlayStation pad lost at a device path (worker thread, under mutex): found there again it takes
    // its number and its place (connection order) back, so a reopened player 1 stays player 1. XInput numbers seen connected (game
    // thread: the PAD connected / disconnected lines), and the XInput number each configured player reads now (0 = its own).
    struct LostPad { ps::Model model; int number; std::uint64_t sequence; };
    std::map<std::wstring, LostPad> lost_paths;
    std::array<bool, XUSER_MAX_COUNT> xinput_connected{};
    std::array<int, game_slots> xinput_taken_over{};
    std::uint64_t frame = 0;
    std::shared_ptr<HidPad> virtual_pad;
    double reload_check = 0.0;     // seconds since the config files were last checked
    std::string config_signature;  // the *.yml files' paths, times and sizes at the last load

    // ==== bug-scan ==== the worker thread (enumerate: PAD found / lost) and the game / UI thread (config loads, slot
    // changes) both log; each line is formatted locally and written whole under `log_mutex`, so two threads never write
    // one stream at once (a data race on the controller_config app's shared std::ostringstream).
    mutable std::mutex log_mutex;
    struct LogLine {
        std::ostream& out;
        std::unique_lock<std::mutex> lock;
        std::ostringstream text{};
        template <class T> LogLine& operator<<(const T& value) { text << value; return *this; }
        ~LogLine() { out << text.str(); }
    };
    LogLine log() const { return LogLine{options.log ? *options.log : std::cout, std::unique_lock<std::mutex>(log_mutex)}; }
    void worker_loop();
    void enumerate();
    void service(HidPad& pad, std::vector<std::uint8_t>& report);
    std::vector<std::shared_ptr<HidPad>> snapshot() const {
        std::lock_guard lock(mutex);
        return pads;
    }
    std::shared_ptr<HidPad> find_pad(ps::Model model, int number) const {
        std::lock_guard lock(mutex);
        for (const auto& p : pads)
            if (p->model == model && p->number == number && !p->dead) return p;
        return {};
    }
    std::vector<std::uint16_t> ps_values(const HidPad& pad, const KeyTable& table) const {
        std::lock_guard lock(mutex);
        if (!pad.has_state) return {};
        std::vector<std::uint16_t> values(table.keys.size());
        for (std::size_t i = 1; i < table.keys.size(); ++i) values[i] = pad.state.values[table.keys[i].native];
        return values;
    }
    std::optional<XINPUT_STATE> xinput_state(DWORD user, bool with_guide, bool& subtype_7);
    std::vector<std::uint16_t> xinput_values(const XINPUT_STATE& state) const;
    std::vector<std::uint16_t> joystick_values(UINT id);
    std::vector<std::uint16_t> keyboard_values() const;
};

void Manager::Impl::enumerate() {
    std::vector<std::pair<std::uint16_t, std::uint16_t>> ids;
    for (const ps::Model m : {ps::Model::ds3, ps::Model::ds4, ps::Model::dualsense})
        for (const auto& id : ps::device_ids(m)) ids.push_back(id);
    const auto found = hid::enumerate(ids);
    std::vector<std::shared_ptr<HidPad>> added;
    {
        std::lock_guard lock(mutex);
        std::erase_if(pads, [&](const std::shared_ptr<HidPad>& p) {
            if (p->is_virtual) return false;
            const bool present = std::any_of(found.begin(), found.end(), [&](const hid::DeviceInfo& f) { return f.path == p->info.path; });
            if (present && !p->dead) return false;
            log() << "PAD lost " << ps::device_prefix(p->model) << p->number << (present ? " (its reads stopped; it is opened again)" : "") << '\n';
            lost_paths[p->info.path] = LostPad{p->model, p->number, p->sequence}; // ==== controller reconnect ====
            return true;
        });
    }
    for (const auto& info : found) {
        {
            std::lock_guard lock(mutex);
            if (std::any_of(pads.begin(), pads.end(), [&](const std::shared_ptr<HidPad>& p) { return p->info.path == info.path; })) continue;
        }
        const auto model = ps::model_for(info.vendor, info.product);
        if (!model) continue;
        auto device = hid::Device::open(info);
        if (!device) continue;
        auto pad = std::make_shared<HidPad>();
        pad->model = *model;
        pad->info = info;
        pad->device = std::move(device);
        pad->last_report = Clock::now();
        std::vector<std::uint8_t> feature;
        if (*model == ps::Model::ds3) {
            bool ok = false;
            for (const std::uint8_t id : ps::ds3_feature_ids)
                if (pad->device->get_feature(id, feature)) { pad->ds3_report_id = id; ok = true; break; }
            if (!ok) {
                log() << "PAD DualShock 3 found but its input could not be read (Windows needs the DsHidMini driver in SXS mode)\n";
                continue;
            }
        } else if (*model == ps::Model::dualsense) {
            pad->device->get_feature(0x09, feature); // pairing info: switches a Bluetooth DualSense to full reports (RPCS3)
            pad->state.edge = info.product == 0x0DF2;
        }
        std::lock_guard lock(mutex);
        const auto taken = [&](int n) { return std::any_of(pads.begin(), pads.end(), [&](const std::shared_ptr<HidPad>& p) { return p->model == *model && p->number == n; }); };
        // ==== controller reconnect ==== the pad lost at this path comes back as it was (its number, its place), when that is free
        const auto lost = lost_paths.find(info.path);
        const bool back = lost != lost_paths.end() && lost->second.model == *model && !taken(lost->second.number);
        int number = 1;
        if (back) number = lost->second.number;
        else while (taken(number)) ++number;
        pad->number = number;
        pad->sequence = back ? lost->second.sequence : next_sequence++;
        if (lost != lost_paths.end()) lost_paths.erase(lost);
        char ids_text[16];
        std::snprintf(ids_text, sizeof ids_text, "%04X:%04X", info.vendor, info.product);
        log() << "PAD found " << ps::device_prefix(*model) << number << " (" << ps::handler_name(*model) << ", " << connection(*pad) << ", "
              << ids_text << ")" << (back ? " again, in its place" : "") << "\n";
        pads.push_back(std::move(pad));
    }
}

void Manager::Impl::service(HidPad& pad, std::vector<std::uint8_t>& report) {
    const auto now = Clock::now();
    if (pad.model == ps::Model::ds3) {
        // Windows: the DS3's input is polled as a feature report (DsHidMini SXS mode); the block starts after the id.
        if (!pad.device->get_feature(pad.ds3_report_id, report)) { std::lock_guard lock(mutex); pad.dead = true; return; }
        ps::State state = pad.state;
        if (ps::parse_ds3(std::span<const std::uint8_t>(report).subspan(1), state)) {
            std::lock_guard lock(mutex);
            pad.state = state;
            pad.has_state = true;
        }
    } else {
        for (int drained = 0; drained < 64; ++drained) {
            const auto r = pad.device->read(report);
            if (r == hid::Device::Read::none) break;
            if (r == hid::Device::Read::error) { std::lock_guard lock(mutex); pad.dead = true; return; }
            pad.last_report = now;
            if (pad.reports < 1000) ++pad.reports;
            ps::State state;
            {
                std::lock_guard lock(mutex);
                state = pad.state;
            }
            const auto parsed = ps::parse_input(pad.model, pad.info.bluetooth, report, state);
            // The DS4 wireless adapter reports without a paired pad: byte 31 bit 0x04 = not connected (RPCS3 ds4 handler).
            const bool unpaired = pad.info.product == 0x0BA0 && !pad.info.bluetooth && report.size() > 31 && (report[31] & 0x04) != 0;
            if (parsed == ps::Parse::state) {
                std::lock_guard lock(mutex);
                pad.state = state;
                pad.has_state = !unpaired;
            } else if (parsed == ps::Parse::need_full_mode && now - pad.full_mode_request > 1s) {
                pad.full_mode_request = now;
                std::vector<std::uint8_t> feature;
                pad.device->get_feature(ps::full_mode_feature(pad.model), feature);
            }
        }
        // ==== controller reconnect ==== a DS4 / DualSense reports all the time (USB every 4 ms, Bluetooth faster): silence this long
        // is a read the half-dropped link left waiting, which never ends nor fails, so the pad kept its last state until it was
        // unplugged. It is closed (dead) and opened again at the next scan, in its place.
        // (Only a pad seen streaming: 200 reports since it opened, under a second of streaming. A Bluetooth pad not yet switched to
        // its full reports may send one only when something changes, and an idle player is not a lost pad.)
        if (pad.reports >= 200 && std::chrono::duration<double>(now - pad.last_report).count() > hid_silence_reopen_seconds) {
            log() << "PAD " << ps::device_prefix(pad.model) << pad.number << " sent nothing for " << hid_silence_reopen_seconds
                  << " s (a bad connection): closed, it is opened again\n";
            std::lock_guard lock(mutex);
            pad.dead = true;
            pad.has_state = false;
            return;
        }
    }
    // Lighting: sent when it changes (RPCS3 also refreshes rumble every 300 ms; nothing here rumbles).
    ps::Output wanted;
    bool want = false, blink = false;
    {
        std::lock_guard lock(mutex);
        wanted = pad.wanted;
        want = pad.want_output;
        blink = pad.blink;
    }
    if (!want) return;
    if (blink) {
        if (now - pad.blink_at >= 500ms) { pad.blink_at = now; pad.blink_dark = !pad.blink_dark; }
        if (pad.blink_dark) wanted.r = wanted.g = wanted.b = 0;
    }
    // One worker thread serves every pad: a write that fails (a pending write that does not complete in 50 ms, or a handle opened
    // read-only) is tried again after a second, not on every pass, so it does not hold up the other pads' input.
    if (now < pad.write_retry) return;
    if (pad.model == ps::Model::dualsense && !pad.lightbar_setup_sent) {
        if (!pad.device->write(ps::dualsense_lightbar_setup(pad.info.bluetooth, pad.bt_sequence))) { pad.write_retry = now + 1s; return; }
        pad.lightbar_setup_sent = true;
    }
    const bool same = pad.sent_once && wanted.r == pad.sent.r && wanted.g == pad.sent.g && wanted.b == pad.sent.b &&
                      wanted.flash_on == pad.sent.flash_on && wanted.flash_off == pad.sent.flash_off && wanted.player_leds == pad.sent.player_leds &&
                      wanted.small_motor == pad.sent.small_motor && wanted.large_motor == pad.sent.large_motor;
    if (same) return;
    if (pad.device->write(ps::output_report(pad.model, pad.info.bluetooth, wanted, pad.bt_sequence))) {
        pad.sent = wanted;
        pad.sent_once = true;
    } else pad.write_retry = now + 1s;
}

void Manager::Impl::worker_loop() {
    std::vector<std::uint8_t> report;
    Clock::time_point next_enumeration{};
    while (!stop) {
        const auto now = Clock::now();
        if (now >= next_enumeration) { // RPCS3 re-enumerates HID pads every 2 s
            next_enumeration = now + 2s;
            enumerate();
        }
        std::vector<HANDLE> events;
        for (const auto& pad : snapshot()) {
            if (pad->is_virtual || pad->dead || !pad->device) continue;
            service(*pad, report);
            if (pad->model != ps::Model::ds3 && events.size() < MAXIMUM_WAIT_OBJECTS) events.push_back(pad->device->read_event());
        }
        if (events.empty()) std::this_thread::sleep_for(4ms);
        else WaitForMultipleObjects(static_cast<DWORD>(events.size()), events.data(), FALSE, 4);
    }
}

std::optional<XINPUT_STATE> Manager::Impl::xinput_state(DWORD user, bool with_guide, bool& subtype_7) {
    const auto now = Clock::now();
    if (user >= XUSER_MAX_COUNT || now < empty_slot_retry[user]) return std::nullopt;
    XINPUT_STATE state{};
    const DWORD result = with_guide && get_state_ex ? get_state_ex(user, &state) : XInputGetState(user, &state);
    if (result != ERROR_SUCCESS) {
        empty_slot_retry[user] = now + std::chrono::seconds(1);
        if (std::exchange(xinput_connected[user], false)) log() << "PAD XInput Pad #" << user + 1 << " disconnected\n"; // ==== controller reconnect ====
        return std::nullopt;
    }
    if (!std::exchange(xinput_connected[user], true)) log() << "PAD XInput Pad #" << user + 1 << " connected\n";
    XINPUT_CAPABILITIES caps{};
    subtype_7 = XInputGetCapabilities(user, 0, &caps) == ERROR_SUCCESS && caps.SubType == 7;
    return state;
}

std::vector<std::uint16_t> Manager::Impl::xinput_values(const XINPUT_STATE& state) const {
    using namespace xinput_key;
    const auto& table = key_table(Handler::xinput);
    const auto& g = state.Gamepad;
    std::vector<std::uint16_t> values(table.keys.size());
    const auto pos = [](SHORT v) -> std::uint16_t { return v > 0 ? static_cast<std::uint16_t>(v) : 0; };
    const auto neg = [](SHORT v) -> std::uint16_t { return v < 0 ? static_cast<std::uint16_t>(-(v + 1)) : 0; };
    for (std::size_t i = 1; i < table.keys.size(); ++i) {
        const auto button = [&](WORD bit) -> std::uint16_t { return (g.wButtons & bit) ? 255 : 0; };
        std::uint16_t v = 0;
        switch (table.keys[i].native) {
        case a: v = button(XINPUT_GAMEPAD_A); break;
        case b: v = button(XINPUT_GAMEPAD_B); break;
        case x: v = button(XINPUT_GAMEPAD_X); break;
        case y: v = button(XINPUT_GAMEPAD_Y); break;
        case left: v = button(XINPUT_GAMEPAD_DPAD_LEFT); break;
        case right: v = button(XINPUT_GAMEPAD_DPAD_RIGHT); break;
        case up: v = button(XINPUT_GAMEPAD_DPAD_UP); break;
        case down: v = button(XINPUT_GAMEPAD_DPAD_DOWN); break;
        case lb: v = button(XINPUT_GAMEPAD_LEFT_SHOULDER); break;
        case rb: v = button(XINPUT_GAMEPAD_RIGHT_SHOULDER); break;
        case ls: v = button(XINPUT_GAMEPAD_LEFT_THUMB); break;
        case rs: v = button(XINPUT_GAMEPAD_RIGHT_THUMB); break;
        case start: v = button(XINPUT_GAMEPAD_START); break;
        case back: v = button(XINPUT_GAMEPAD_BACK); break;
        case guide: v = button(0x0400); break;
        case lt: v = g.bLeftTrigger; break;
        case rt: v = g.bRightTrigger; break;
        case lt_pos: v = g.bLeftTrigger > 127 ? static_cast<std::uint16_t>((g.bLeftTrigger - 127) * 2) : 0; break;
        case lt_neg: v = g.bLeftTrigger < 128 ? static_cast<std::uint16_t>((127 - g.bLeftTrigger) * 2) : 0; break;
        case rt_pos: v = g.bRightTrigger > 127 ? static_cast<std::uint16_t>((g.bRightTrigger - 127) * 2) : 0; break;
        case rt_neg: v = g.bRightTrigger < 128 ? static_cast<std::uint16_t>((127 - g.bRightTrigger) * 2) : 0; break;
        case lsx_neg: v = neg(g.sThumbLX); break;
        case lsx_pos: v = pos(g.sThumbLX); break;
        case lsy_neg: v = neg(g.sThumbLY); break;
        case lsy_pos: v = pos(g.sThumbLY); break;
        case rsx_neg: v = neg(g.sThumbRX); break;
        case rsx_pos: v = pos(g.sThumbRX); break;
        case rsy_neg: v = neg(g.sThumbRY); break;
        case rsy_pos: v = pos(g.sThumbRY); break;
        default: break;
        }
        values[i] = v;
    }
    return values;
}

std::vector<std::uint16_t> Manager::Impl::joystick_values(UINT id) {
    const auto now = Clock::now();
    if (id >= joystick_retry.size() || now < joystick_retry[id]) return {};
    JOYCAPSW caps{};
    JOYINFOEX info{};
    info.dwSize = sizeof(info);
    info.dwFlags = JOY_RETURNALL;
    // ==== winmm joysticks ==== guarded: a faulting joystick driver switches them off for the run (winmm_guard.hpp)
    if (winmm_guard::joy_get_dev_caps(id, &caps) != JOYERR_NOERROR || winmm_guard::joy_get_pos_ex(id, &info) != JOYERR_NOERROR) {
        joystick_retry[id] = now + 1s;
        return {};
    }
    const auto& table = key_table(Handler::mm);
    std::vector<std::uint16_t> values(table.keys.size());
    const DWORD axis_value[6] = {info.dwXpos, info.dwYpos, info.dwZpos, info.dwRpos, info.dwUpos, info.dwVpos};
    const UINT axis_min[6] = {caps.wXmin, caps.wYmin, caps.wZmin, caps.wRmin, caps.wUmin, caps.wVmin};
    const UINT axis_max[6] = {caps.wXmax, caps.wYmax, caps.wZmax, caps.wRmax, caps.wUmax, caps.wVmax};
    const bool axis_present[6] = {true, true, (caps.wCaps & JOYCAPS_HASZ) != 0, (caps.wCaps & JOYCAPS_HASR) != 0, (caps.wCaps & JOYCAPS_HASU) != 0,
                                  (caps.wCaps & JOYCAPS_HASV) != 0};
    for (std::size_t i = 1; i < table.keys.size(); ++i) {
        const std::uint32_t code = table.keys[i].native;
        if (code < mm_key::axis) {
            values[i] = (info.dwButtons >> code) & 1 ? 255 : 0;
        } else if (code < mm_key::pov) {
            const std::uint32_t axis = (code - mm_key::axis) / 2;
            const bool negative = (code - mm_key::axis) % 2 != 0;
            if (!axis_present[axis] || axis_max[axis] <= axis_min[axis]) continue;
            const float centre = (static_cast<float>(axis_min[axis]) + static_cast<float>(axis_max[axis])) / 2.f;
            const float half = (static_cast<float>(axis_max[axis]) - static_cast<float>(axis_min[axis])) / 2.f;
            const float n = (static_cast<float>(axis_value[axis]) - centre) / half;
            values[i] = static_cast<std::uint16_t>(std::clamp((negative ? -n : n) * 255.f, 0.f, 255.f));
        } else if ((caps.wCaps & JOYCAPS_HASPOV) && info.dwPOV != JOY_POVCENTERED) {
            const int direction = static_cast<int>(code - mm_key::pov) * 9000; // up 0, right 9000, down 18000, left 27000
            int difference = std::abs(static_cast<int>(info.dwPOV) - direction) % 36000;
            difference = std::min(difference, 36000 - difference);
            values[i] = difference <= 4500 ? 255 : 0;
        }
    }
    return values;
}

std::vector<std::uint16_t> Manager::Impl::keyboard_values() const {
    const auto& table = key_table(Handler::keyboard);
    std::vector<std::uint16_t> values(table.keys.size());
    if (!options.real_devices || !our_window_has_focus()) return values;
    for (std::size_t i = 1; i < table.keys.size(); ++i) {
        const std::uint32_t vk = table.keys[i].native;
        if (vk == 0 || vk >= keyboard_unsupported) continue;
        values[i] = (GetAsyncKeyState(static_cast<int>(vk)) & 0x8000) ? 255 : 0;
    }
    return values;
}

Manager::Manager(ManagerOptions options) : impl_(std::make_unique<Impl>()), options_(std::move(options)) {
    impl_->options = options_;
    // XInputGetStateEx (ordinal 100: the Guide button), as RPCS3's XInput handler loads it; config mode only.
    impl_->xinput_ex_module = LoadLibraryW(L"xinput1_4.dll");
    if (impl_->xinput_ex_module)
        impl_->get_state_ex = reinterpret_cast<Impl::GetStateFn>(reinterpret_cast<void*>(GetProcAddress(impl_->xinput_ex_module, reinterpret_cast<LPCSTR>(100))));
    if (options_.virtual_pad) {
        auto pad = std::make_shared<HidPad>();
        pad->model = *options_.virtual_pad;
        pad->is_virtual = true;
        pad->info.bluetooth = options_.virtual_bluetooth;
        pad->info.path = L"virtual";
        pad->number = 1;
        pad->sequence = impl_->next_sequence++;
        impl_->virtual_pad = pad;
        impl_->pads.push_back(pad);
        impl_->log() << "PAD virtual " << ps::device_prefix(pad->model) << "1 (" << ps::handler_name(pad->model) << ", " << connection(*pad)
                     << ", scripted)\n";
    }
    load_config(false);
    if (options_.real_devices) impl_->worker = std::thread([this] { impl_->worker_loop(); });
}

namespace {
// The config files as they are now (input_configs\*.yml, global\*.yml, <title id>\*.yml): any save changes it.
std::string config_signature(const std::filesystem::path& dir) {
    std::string out;
    if (dir.empty()) return out;
    std::error_code ec;
    for (skate3::io::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it.depth() >= 1) it.disable_recursion_pending();
        if (it->path().extension() != ".yml") continue;
        std::error_code e;
        const auto time = skate3::io::last_write_time(it->path(), e).time_since_epoch().count();
        const auto size = skate3::io::file_size(it->path(), e);
        out += skate3::io::name_text(it->path()) + '|' + std::to_string(time) + '|' + std::to_string(e ? 0 : size) + '\n';
    }
    return out;
}
} // namespace

void Manager::load_config(bool reload) {
    auto& im = *impl_;
    im.config_signature = config_signature(options_.input_configs);
    ResolvedProfile profile;
    if (!options_.input_configs.empty()) {
        profile = resolve_profile(options_.input_configs, options_.profile);
        if (!reload && !options_.profile.empty() && profile.how != "config.ini controller_profile")
            im.log() << "PAD controller_profile \"" << options_.profile << "\": no " << (options_.input_configs / "global" / (options_.profile + ".yml")).string() << '\n';
    }
    const char* verb = reload ? "PAD config reloaded" : "PAD config";
    if (!profile.file.empty()) {
        skate3::io::ifstream in(profile.file, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        std::string error;
        if (auto parsed = parse_input_config(text.str(), &error)) {
            config_ = std::move(*parsed);
            profile_ = profile;
            automatic_ = false;
            im.log() << verb << ' ' << profile.file.string() << " (" << profile.how << ")\n";
            for (const auto& w : config_.warnings) im.log() << "PAD config warning: " << w << '\n';
            rebuild_mappers();
            return;
        }
        if (reload) { // keep playing with the config already loaded; the next save is picked up again
            im.log() << "PAD config " << profile.file.string() << " unreadable (" << error << "): kept the previous config\n";
            return;
        }
        im.log() << "PAD config " << profile.file.string() << " unreadable (" << error << "): automatic mode\n";
    }
    if (reload && automatic_) return; // still no file
    automatic_ = true;
    config_ = {};
    profile_ = {};
    im.log() << verb << ": none in " << options_.input_configs.string()
             << " (automatic: XInput pads as before, PlayStation pads with RPCS3's default mapping)\n";
    rebuild_mappers();
}

Manager::~Manager() {
    impl_->stop = true;
    if (impl_->worker.joinable()) impl_->worker.join();
    {
        // Leave the pads' lights as the system had them: the DS4 / DualSense go back to their default on reconnect.
        std::lock_guard lock(impl_->mutex);
        impl_->pads.clear();
    }
    if (impl_->xinput_ex_module) FreeLibrary(impl_->xinput_ex_module);
}

void Manager::rebuild_mappers() {
    impl_->auto_mappers.clear();
    for (std::size_t slot = 0; slot < game_slots; ++slot) {
        impl_->mappers[slot] = Mapper{};
        impl_->native[slot] = Handler::null;
        if (automatic_) continue;
        const auto& player = config_.players[slot];
        std::vector<std::string> warnings;
        if (player.handler == Handler::sdl) {
            const Handler native = sdl_native_handler(player.device);
            impl_->native[slot] = native;
            impl_->mappers[slot] = Mapper(native, translate_sdl_config(player.config, native), &warnings);
            impl_->log() << "PAD player " << slot + 1 << ": SDL device \"" << player.device << "\" -> " << handler_name(native) << " (native)\n";
        } else if (handler_supported(player.handler)) {
            impl_->native[slot] = player.handler;
            impl_->mappers[slot] = Mapper(player.handler, player.config, &warnings);
        } else {
            impl_->log() << "PAD player " << slot + 1 << ": handler " << handler_name(player.handler) << " is not supported here (no pad)\n";
        }
        for (const auto& w : warnings) impl_->log() << "PAD player " << slot + 1 << " warning: " << w << '\n';
    }
    if (!automatic_)
        for (std::size_t p = game_slots; p < max_players; ++p)
            if (config_.players[p].handler != Handler::null)
                impl_->log() << "PAD player " << p + 1 << " (" << handler_name(config_.players[p].handler) << ") ignored: the game has 4 pad slots\n";
}

void Manager::poll(std::array<std::optional<SlotState>, game_slots>& slots, double seconds) {
    auto& im = *impl_;
    ++im.frame;
    slots = {};
    // The controller config app saves while the game runs: look at the files every 2 s and load them again when they change.
    if (!options_.input_configs.empty() && (im.reload_check += seconds) >= 2.0) {
        im.reload_check = 0.0;
        if (config_signature(options_.input_configs) != im.config_signature) load_config(true);
    }
    std::array<std::string, game_slots> sources{};
    std::array<int, game_slots> batteries{-1, -1, -1, -1};
    std::array<std::shared_ptr<HidPad>, game_slots> lit{};
    std::array<const PadConfig*, game_slots> lit_config{};
    if (im.virtual_pad) {
        ps::State state;
        const auto report = ps::synthetic_report(im.virtual_pad->model, im.virtual_pad->info.bluetooth,
                                                 options_.virtual_input.empty() ? virtual_script(im.frame)
                                                                                : virtual_input_script(options_.virtual_input, im.frame));
        if (im.virtual_pad->model == ps::Model::ds3 ? ps::parse_ds3(report, state) : ps::parse_input(im.virtual_pad->model, im.virtual_pad->info.bluetooth, report, state) == ps::Parse::state) {
            std::lock_guard lock(im.mutex);
            im.virtual_pad->state = state;
            im.virtual_pad->has_state = true;
        }
    }
    if (automatic_) {
        if (options_.real_devices)
            for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
                bool subtype_7 = false;
                const auto state = im.xinput_state(slot, false, subtype_7);
                if (!state) continue;
                const auto& g = state->Gamepad;
                slots[slot] = SlotState{XboxPad{g.wButtons, g.bLeftTrigger, g.bRightTrigger, g.sThumbLX, g.sThumbLY, g.sThumbRX, g.sThumbRY}, subtype_7};
                sources[slot] = "XInput slot " + std::to_string(slot);
            }
        auto pads = im.snapshot();
        std::sort(pads.begin(), pads.end(), [](const auto& a, const auto& b) { return a->sequence < b->sequence; });
        std::size_t next = 0;
        for (const auto& pad : pads) {
            {
                std::lock_guard lock(im.mutex);
                if (!pad->has_state || pad->dead) continue;
            }
            while (next < game_slots && slots[next]) ++next;
            if (next >= game_slots) break;
            const Handler handler = handler_of(pad->model);
            auto [it, inserted] = im.auto_mappers.try_emplace(pad->sequence);
            if (inserted) it->second = Mapper(handler, defaults_for(handler));
            const auto values = im.ps_values(*pad, key_table(handler));
            slots[next] = SlotState{to_xbox(it->second.update(values, seconds)), false};
            sources[next] = std::string(ps::device_prefix(pad->model)) + std::to_string(pad->number) + " (" + connection(*pad) + ", automatic)";
            {
                std::lock_guard lock(im.mutex);
                batteries[next] = pad->state.battery_percent;
            }
            lit[next] = pad;
            lit_config[next] = &it->second.config();
        }
    } else {
        // ==== controller reconnect ==== every XInput number this poll (only when a player reads XInput), and the numbers the players
        // are set to: a player whose pad came back under another number takes it (xinput_number_for)
        std::array<std::optional<XINPUT_STATE>, XUSER_MAX_COUNT> xinput{};
        std::array<bool, XUSER_MAX_COUNT> xinput_subtype_7{}, xinput_seen{}, xinput_claimed{};
        if (options_.real_devices && std::find(im.native.begin(), im.native.end(), Handler::xinput) != im.native.end()) {
            for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user) {
                bool st7 = false;
                xinput[user] = im.xinput_state(user, true, st7);
                xinput_subtype_7[user] = st7;
                xinput_seen[user] = xinput[user].has_value();
            }
            for (std::size_t slot = 0; slot < game_slots; ++slot)
                if (im.native[slot] == Handler::xinput) {
                    const int n = std::max(1, device_number(config_.players[slot].device));
                    if (n <= static_cast<int>(XUSER_MAX_COUNT)) xinput_claimed[static_cast<std::size_t>(n - 1)] = true;
                }
        }
        for (std::size_t slot = 0; slot < game_slots; ++slot) {
            const auto& player = config_.players[slot];
            const Handler native = im.native[slot];
            Mapper& mapper = im.mappers[slot];
            std::vector<std::uint16_t> values;
            std::string source;
            bool subtype_7 = false;
            const int number = std::max(1, device_number(player.device));
            switch (native) {
            case Handler::xinput:
                if (options_.real_devices) {
                    const int used = xinput_number_for(number, xinput_seen, xinput_claimed);
                    const int stand_in = used && used != number ? used : 0; // the other number read in its place (0: its own, or none)
                    if (stand_in && stand_in != im.xinput_taken_over[slot])
                        im.log() << "PAD player " << slot + 1 << ": XInput Pad #" << number << " is gone, XInput Pad #" << used
                                 << " (no player is set to it) takes its place\n";
                    else if (used == number && im.xinput_taken_over[slot])
                        im.log() << "PAD player " << slot + 1 << ": XInput Pad #" << number << " is back\n";
                    if (used) im.xinput_taken_over[slot] = stand_in;
                    if (used) {
                        xinput_claimed[static_cast<std::size_t>(used - 1)] = true; // (no other player takes it this poll)
                        values = im.xinput_values(*xinput[static_cast<std::size_t>(used - 1)]);
                        subtype_7 = xinput_subtype_7[static_cast<std::size_t>(used - 1)];
                        source = "XInput Pad #" + std::to_string(used) + (used != number ? " (in place of #" + std::to_string(number) + ")" : std::string());
                    }
                }
                break;
            case Handler::ds3: case Handler::ds4: case Handler::dualsense: {
                const ps::Model model = native == Handler::ds3 ? ps::Model::ds3 : native == Handler::ds4 ? ps::Model::ds4 : ps::Model::dualsense;
                if (const auto pad = im.find_pad(model, number)) {
                    values = im.ps_values(*pad, key_table(native));
                    if (!values.empty()) {
                        source = std::string(ps::device_prefix(model)) + std::to_string(number) + " (" + connection(*pad) + ")";
                        std::lock_guard lock(im.mutex);
                        batteries[slot] = pad->state.battery_percent;
                    }
                    lit[slot] = pad;
                    lit_config[slot] = &mapper.config();
                }
                break;
            }
            case Handler::mm:
                if (options_.real_devices) {
                    values = im.joystick_values(static_cast<UINT>(number - 1));
                    if (!values.empty()) source = "Joystick #" + std::to_string(number);
                }
                break;
            case Handler::keyboard:
                if (options_.real_devices) {
                    values = im.keyboard_values();
                    source = "Keyboard";
                }
                break;
            default: break;
            }
            if (values.empty()) continue;
            slots[slot] = SlotState{to_xbox(mapper.update(values, seconds)), subtype_7};
            sources[slot] = source + (player.handler == Handler::sdl ? " via SDL config" : "") + ", " + profile_.profile;
        }
    }
    // Lighting from each pad's config (RPCS3: colour, battery indicator, low-battery blink, player LEDs).
    {
        std::lock_guard lock(im.mutex);
        for (std::size_t slot = 0; slot < game_slots; ++slot) {
            if (!lit[slot] || !lit_config[slot]) continue;
            HidPad& pad = *lit[slot];
            const PadConfig& c = *lit_config[slot];
            ps::Output out;
            out.r = static_cast<std::uint8_t>(c.color_r);
            out.g = static_cast<std::uint8_t>(c.color_g);
            out.b = static_cast<std::uint8_t>(c.color_b);
            const bool wireless = !pad.state.cable, low = pad.state.battery_percent >= 0 && pad.state.battery_percent < 20;
            if (c.led_battery_indicator && pad.state.battery_percent >= 0) battery_colour(pad.state.battery_percent, c.led_battery_indicator_brightness, out);
            if (c.led_low_battery_blink && wireless && low && pad.model == ps::Model::ds4) out.flash_on = out.flash_off = 100;
            pad.blink = c.led_low_battery_blink && wireless && low && pad.model == ps::Model::dualsense;
            if (c.player_led_enabled)
                out.player_leds = pad.model == ps::Model::ds3 ? ps::ds3_player_leds(static_cast<int>(slot)) : ps::dualsense_player_leds(static_cast<int>(slot));
            pad.wanted = out;
            pad.want_output = true;
        }
    }
    for (std::size_t slot = 0; slot < game_slots; ++slot) {
        if (sources[slot] != im.logged_source[slot]) {
            im.logged_source[slot] = sources[slot];
            im.log() << "PAD slot " << slot << ": " << (sources[slot].empty() ? std::string("none") : sources[slot]) << '\n';
        }
        if (options_.trace) {
            const std::optional<XboxPad> now = slots[slot] ? std::optional<XboxPad>(slots[slot]->pad) : std::nullopt;
            if (now != im.traced[slot]) {
                im.traced[slot] = now;
                if (now) {
                    char line[160];
                    std::snprintf(line, sizeof line, "PAD_STATE frame=%llu slot=%zu buttons=0x%04X lt=%u rt=%u lx=%d ly=%d rx=%d ry=%d",
                                  static_cast<unsigned long long>(im.frame), slot, now->buttons, now->left_trigger, now->right_trigger,
                                  now->left_x, now->left_y, now->right_x, now->right_y);
                    im.log() << line << '\n';
                }
            }
        }
    }
    im.sources = sources;
    im.batteries = batteries;
}

std::vector<DeviceListing> Manager::devices() const {
    std::vector<DeviceListing> out;
    out.push_back({Handler::keyboard, "Keyboard", ""});
    if (options_.real_devices)
        for (DWORD user = 0; user < XUSER_MAX_COUNT; ++user) {
            XINPUT_STATE state{};
            if (XInputGetState(user, &state) == ERROR_SUCCESS) out.push_back({Handler::xinput, "XInput Pad #" + std::to_string(user + 1), ""});
        }
    {
        std::lock_guard lock(impl_->mutex);
        for (const auto& pad : impl_->pads) {
            if (pad->dead) continue;
            std::string detail = connection(*pad);
            if (pad->state.battery_percent >= 0) detail += ", battery " + std::to_string(pad->state.battery_percent) + "%";
            out.push_back({handler_of(pad->model), std::string(ps::device_prefix(pad->model)) + std::to_string(pad->number), detail});
        }
    }
    if (options_.real_devices)
        for (UINT id = 0; id < std::min<UINT>(winmm_guard::joy_get_num_devs(), 16); ++id) { // ==== winmm joysticks ==== guarded
            JOYINFOEX info{};
            info.dwSize = sizeof(info);
            info.dwFlags = JOY_RETURNALL;
            if (winmm_guard::joy_get_pos_ex(id, &info) == JOYERR_NOERROR) out.push_back({Handler::mm, "Joystick #" + std::to_string(id + 1), ""});
        }
    return out;
}

std::vector<std::uint16_t> Manager::raw_values(Handler handler, const std::string& device) {
    const int number = std::max(1, device_number(device));
    switch (handler) {
    case Handler::xinput: {
        bool subtype_7 = false;
        if (const auto state = impl_->xinput_state(static_cast<DWORD>(number - 1), true, subtype_7)) return impl_->xinput_values(*state);
        return {};
    }
    case Handler::ds3: case Handler::ds4: case Handler::dualsense: {
        const ps::Model model = handler == Handler::ds3 ? ps::Model::ds3 : handler == Handler::ds4 ? ps::Model::ds4 : ps::Model::dualsense;
        if (const auto pad = impl_->find_pad(model, number)) return impl_->ps_values(*pad, key_table(handler));
        return {};
    }
    case Handler::mm: return impl_->joystick_values(static_cast<UINT>(number - 1));
    case Handler::keyboard: return impl_->keyboard_values();
    default: return {};
    }
}

std::string Manager::slot_source(std::size_t slot) const { return slot < game_slots ? impl_->sources[slot] : std::string(); }
int Manager::slot_battery(std::size_t slot) const { return slot < game_slots ? impl_->batteries[slot] : -1; }

} // namespace skate3::input::pad
