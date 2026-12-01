#pragma once
// ==== playtest ==== config.ini next to the playtest's run.bat (launch.bat passes --config "%ROOT%\config.ini"): the testers'
// settings, read once per launch at the --config argument's place (later command-line flags still override it). A missing
// file is written with the defaults so there is always one to edit.
//
//   max_fps = 300        frame-rate cap, 0 = uncapped (F3 still turns the cap off and on in play)
//   online_speed = off   on: the game's online speed (research/ONLINE_SPEED.md, RECOVERED): with another player in the
//                        session OnlineNetwork::UpdateInputRate 82746FC0 sets the game timer to 62 Hz
//                        (XBox2ExecutionMan::SetTimerHz 82966910) while every tick still steps 1/60 s: 62 / 60 = 3.33% faster
//   v10_bounce_pop = off on: the 1.0 (unpatched default.xex) KnownAir dismount: getting off the board just before a
//                        landing leaves the board instead of wiping out (TU3 added that wipeout; research/V10_BOUNCE_POP.md).
//                        F5 toggles it in play.
//   clean_landings = retail  ==== score parity ==== retail: the CLEAN / SKETCHY grade the points read is taken on the first
//                        ground ticks after touchdown (the deck velocity has turned toward the board, like the retail recording;
//                        held grabs and flick-outs land clean as in the real game). strict: the touchdown tick itself (the
//                        build before 2026-12-01). research/SCORE_PARITY_CLIPS.md.
//   score_multiplier = on  ==== score parity ==== off: no x1.5 / x2 / x3 multiplier and no line in any mode (every sequence
//                        banks its own points, like the 1-Ups, Spot Battles and Own the Spot in the real game).
//   world_dmos = on      off: the open-world maps without their streamed DMOs (world_dmos::enabled, the same switch as
//                        --no-world-dmos; research/WORLD_DMOS.md). User, 2026-11-09: "in the config file should have a toggle for dmos"
//   exposure_ev = 0      HOST picture brightness in EV stops (2^EV on the game's frame exposure; render::FrameParams::user_exposure),
//                        -3..+3, 0 = the retail image. Up / Down arrow in play step it by 0.25 and write it back here
//                        (save_exposure_ev: only that line changes; a file without the key gets it above its first [section]).
//   living_world = off   ==== iso playtest ==== on: pedestrians, traffic and AI skaters in the open-world maps (the same
//                        switch as --living-world; a later --living-world still turns it on). User, 2026-11-17: "the living
//                        world thing be a toggle in the config" (it was run_with_living_world.bat).
//   discord_status = on  ==== discord ==== off: no Discord status (discord_presence.hpp: "Playing Skate 3", the icon, and in a
//                        playtest the build number and the playtest Discord button). Unset = on.
//   [dev] (do not touch: testing settings, they can change between builds)
//   online_speed_percent = 3.33   how much faster online_speed runs: 3.33 = TU3 online (62 Hz), 3.17 = the comp community's
//                        S3Native menu (PS3 period 0x0194FC94 16666 -> 16154 us), 1.56 = their RPCS3 trainer byte (16410 us)
//   debug_camera = off   on: F2 flies TU3's Manual Cam on the controller (manual_cam.hpp); B / Esc spawns the skater there (main.cpp)
//   speed_wobble_strength = 1   ==== speed wobble ==== HOST tuning (research/SPEED_WOBBLE.md): x on the board's speed wobble
//                        (SpeedWobble 82C0DBE8's displacement through the mode's amplitude multiplier, and SpeedWobble+36 the
//                        turn conditioner reads), 0 = none, 1 = TU3; 0..5. Above the start speed the steering tilt is still
//                        halved at 0, as SpeedWobble does while active.
//   speed_wobble_start = 0      m/s added to the speed the wobble starts at (the mode's activation term), 0 = TU3; -20..50
//   speed_camera_shake = 1      x on the camera's speed shake (Iris::ShakeEffect 82E05800 AmplitudeMin / Max; the landing
//                        impulse is not scaled), 0 = none, 1 = TU3; 0..5
//   input_delay_ms = 0   ==== input delay ==== HOST test setting: the game reads each controller poll this many ms late
//                        (main.cpp's delay line after the pad manager's poll; every slot, menus included), 0 = none; 0..500.
//                        User, 2026-11-18: "add a dev option it add ms of input delay"
//   pad_poll_hz = 60     ==== pad poll rate ==== how often the game reads the controllers (main.cpp, before the input delay
//                        line): 60 = once per game tick, as TU3 (60 a second; 62 with online_speed, fewer in slow motion) and
//                        60 a second while the game is held (menus, pause, the picker); 0 = every presented frame (before
//                        2026-11-18: up to max_fps); any other value = that many reads a second on a plain clock; 0..1000.
//                        User, 2026-11-18: "add 60hz polling to the controller instead of the unlimited were doing"
//   startup_sequence = on  ==== startup sequence ==== the game's boot before play (main.cpp: the ESRB screen, the EA / Black Box
//                        movie ea_intro, Press Start), as TU3's StateBootFlow shows it; off = straight into the game. Unset = on
//                        in the playtest exe (SKATE3_PLAYTEST_BUILD), off in dev builds; --hidden / scripted runs never show it.
//   [controls] (==== controllers ====, skate3/input/pad_config.hpp)
//   controller_profile =  a global profile name in _internal\input_configs\global (RPCS3's --input-config); empty = RPCS3's own
//                        pick (per-game config, the active configuration, Default.yml), or automatic when there is no file
//   pad_trace = off      on: a PAD_STATE line in the log whenever a pad's buttons / sticks change (testing a pad)
//
// Lines are `key = value`; `#` / `;` start a comment; `[section]` lines are headings only. Unknown keys and bad values are
// reported (CONFIG lines) and ignored.
#include <algorithm>
#include "skate3/io/long_path.hpp"
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace playtest_config {

// Online speed as a percentage: TU3's online timer rate over the offline one, 62 Hz / 60 Hz (OnlineNetwork::UpdateInputRate's
// rate clamps at 1.04 -> SetTimerHz((int)(1.04 * 60 + 0.5)) = 62 for normal pings; research/ONLINE_SPEED.md). The game-time
// scale is 1 + percent / 100.
inline constexpr double default_online_speed_percent = (62.0 / 60.0 - 1.0) * 100.0;

// ==== exposure ==== HOST picture brightness (not a TU3 setting): EV stops on the game's frame exposure, its range and key step.
inline constexpr float exposure_ev_min = -3.f, exposure_ev_max = 3.f, exposure_ev_step = 0.25f;

struct Config {
    std::optional<float> max_fps;
    std::optional<bool> online_speed;
    std::optional<bool> world_dmos;            // unset = on (world_dmos::enabled's default)
    std::optional<float> online_speed_percent; // [dev]
    std::optional<bool> debug_camera;          // [dev]
    std::optional<std::string> controller_profile; // [controls]
    std::optional<bool> pad_trace;                 // [controls]
    std::optional<bool> v10_bounce_pop;            // ==== v10 bounce pop ====
    std::optional<bool> clean_landings_retail;     // ==== score parity ==== clean_landings = retail (true) / strict (false)
    std::optional<bool> score_multiplier;          // ==== score parity ==== off: no multiplier / line anywhere
    std::optional<float> exposure_ev;              // ==== exposure ==== HOST, clamped to exposure_ev_min..max
    std::optional<float> speed_wobble_strength;    // [dev] ==== speed wobble ==== 0..5
    std::optional<float> speed_wobble_start;       // [dev] m/s, -20..50
    std::optional<float> speed_camera_shake;       // [dev] 0..5
    std::optional<bool> discord_status;            // ==== discord ==== unset = on
    std::optional<bool> living_world;              // ==== iso playtest ==== unset = off
    std::optional<float> input_delay_ms;           // [dev] ==== input delay ==== 0..input_delay_ms_max, unset = 0
    std::optional<int> pad_poll_hz;                // [dev] ==== pad poll rate ==== 0..pad_poll_hz_max, unset = default_pad_poll_hz
    std::optional<bool> startup_sequence;          // [dev] ==== startup sequence ==== unset = on in the playtest exe
};

// ==== speed wobble ==== the [dev] tuning ranges (HOST; 1 / 0 / 1 = TU3).
inline constexpr float speed_wobble_strength_max = 5.f, speed_wobble_start_min = -20.f, speed_wobble_start_max = 50.f, speed_camera_shake_max = 5.f;
// ==== input delay ==== the [dev] input_delay_ms range (HOST).
inline constexpr float input_delay_ms_max = 500.f;
// ==== pad poll rate ==== the [dev] pad_poll_hz range and default: 60 = one read per game tick (TU3), 0 = every frame (HOST).
inline constexpr int default_pad_poll_hz = 60, pad_poll_hz_max = 1000;

inline const char* default_text =
    "# Skate 3 Native playtest settings. Save this file and restart the game to apply them.\n"
    "\n"
    "# Frame-rate cap (frames per second). 0 = uncapped. F3 turns the cap off and on while playing.\n"
    "max_fps = 300\n"
    "\n"
    "# Online speed (on / off): the game runs 3.3% faster, like the real game online (and the comp community's mod).\n"
    "online_speed = off\n"
    "\n"
    "# 1.0 bounce pop (on / off): getting off your board just before you land works like the game's first release\n"
    "# (version 1.0): you leave the board instead of bailing. The title update (TU3) made that a bail. F5 switches it\n"
    "# on and off while you play.\n"
    "v10_bounce_pop = off\n"
    "\n"
    "# Clean landings (retail / strict): retail grades CLEAN the way the real game does, a moment after the wheels touch,\n"
    "# so held grabs and dark-catch flick-outs land clean like on the real game. strict = the older, harder timing.\n"
    "clean_landings = retail\n"
    "\n"
    "# Score multiplier (on / off): off = no x1.5 / x2 / x3 multiplier and no line score, every combo banks its own points\n"
    "# (how the real game scores 1-Ups, Spot Battles and Own the Spot).\n"
    "score_multiplier = on\n"
    "\n"
    "# World objects (on / off): the bins, benches, newspaper boxes and other movable objects placed around the open-world\n"
    "# maps. off = the maps without them (objects you place yourself still work).\n"
    "world_dmos = on\n"
    "\n"
    "# Living world (on / off): pedestrians, traffic and AI skaters in the open-world maps (work in progress). How many\n"
    "# of each follows Start > Free Play > X Settings (traffic / pedestrians / AI skaters).\n"
    "living_world = off\n"
    "\n"
    "# Brightness (exposure) in stops, -3 to 3: 0 = the game's own picture, 1 = twice as bright, -1 = half as bright.\n"
    "# The Up and Down arrow keys change it while you play (a quarter stop a press) and save it here.\n"
    "exposure_ev = 0\n"
    "\n"
    "# Discord status (on / off): while you play, your Discord profile shows Skate 3, this build's number and a button\n"
    "# to join the playtest Discord.\n"
    "discord_status = on\n"
    "\n"
    "# Controllers. Xbox pads work as always. PlayStation pads (DualShock 4, DualSense, DualShock 3 with the DsHidMini\n"
    "# driver) work too, with RPCS3's default layout. To use your RPCS3 controller settings, copy what is inside RPCS3's\n"
    "# config\\input_configs folder into gamedata\\input_configs, or press F8 in the game to set them up (the game picks\n"
    "# up a saved change within two seconds, even while it runs).\n"
    "[controls]\n"
    "# Which profile in gamedata\\input_configs\\global to use. Empty = the one RPCS3 marks active (or Default).\n"
    "controller_profile =\n"
    "# Pad test (on / off): writes every button and stick change to gamedata\\last_run.log.\n"
    "pad_trace = off\n"
    "\n"
    "# ------------------------------------------------------------------------------------------------\n"
    "# DEV - DO NOT TOUCH. Testing settings: they can change or go away between builds.\n"
    "# ------------------------------------------------------------------------------------------------\n"
    "[dev]\n"
    "# How much faster online_speed runs the game, in percent. 3.33 = the real game online (its timer runs at 62 Hz\n"
    "# instead of 60), 3.17 = the S3Native comp menu (16154 us frame period), 1.56 = the RPCS3 trainer byte (16410 us).\n"
    "online_speed_percent = 3.33\n"
    "# Debug camera (on / off): F2 flies the real game's hidden Manual Cam with the controller (left stick flies, hold RT\n"
    "# to go faster, right stick looks, D-pad up / down rises and sinks, D-pad left / right zooms). B or Esc puts you on\n"
    "# your board there; F2 again goes back without moving you.\n"
    "debug_camera = off\n"
    "# Speed wobble: how hard the board shakes side to side when you go very fast. 1 = the real game, 0 = no wobble,\n"
    "# 0.5 = half, 2 = double (0 to 5).\n"
    "speed_wobble_strength = 1\n"
    "# How much faster (or slower, with a minus) you have to go before the wobble starts, in m/s. 0 = the real game\n"
    "# (on Easy it starts between 22 and 30 m/s, depending on how tight your trucks are and how low you crouch). -20 to 50.\n"
    "speed_wobble_start = 0\n"
    "# Camera shake at speed: 1 = the real game, 0 = none, 0.5 = half (0 to 5). Landing shake stays as it is.\n"
    "speed_camera_shake = 1\n"
    "# Input delay: the game sees your controller this many milliseconds late (0 = none, up to 500), for trying\n"
    "# out how it plays with the lag of a console and TV.\n"
    "input_delay_ms = 0\n"
    "# Controller reads per second: 60 = once per game tick, like the real game (and 60 a second in the menus),\n"
    "# 0 = every frame the game draws (how it was before), other numbers = that many reads a second (0 to 1000).\n"
    "pad_poll_hz = 60\n"
    "# Startup sequence (on / off): the game's boot screens before you play, like the real game (the ESRB screen, the EA and\n"
    "# Black Box logos, Press Start). off = straight into the game.\n"
    "startup_sequence = on\n";

inline std::string trim(std::string s) {
    const auto not_space = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), not_space));
    s.erase(std::find_if(s.rbegin(), s.rend(), not_space).base(), s.end());
    return s;
}

inline std::optional<bool> parse_bool(std::string v) {
    std::transform(v.begin(), v.end(), v.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (v == "on" || v == "true" || v == "yes" || v == "1") return true;
    if (v == "off" || v == "false" || v == "no" || v == "0") return false;
    return std::nullopt;
}

inline Config load(const std::filesystem::path& path) {
    Config config;
    skate3::io::ifstream in(path);
    if (!in) {
        skate3::io::ofstream out(path);
        if (out) out << default_text;
        std::cout << "CONFIG " << path.string() << (out ? " not found: written with the defaults\n" : " not found (and not writable): defaults\n");
        in.open(path);
        if (!in) return config;
    }
    std::string line;
    for (int number = 1; std::getline(in, line); ++number) {
        if (const auto comment = line.find_first_of("#;"); comment != std::string::npos) line.erase(comment);
        line = trim(line);
        if (line.empty() || line.front() == '[') continue; // [dev]: a heading only
        const auto equals = line.find('=');
        const std::string key = trim(line.substr(0, equals)), value = equals == std::string::npos ? "" : trim(line.substr(equals + 1));
        if (key == "max_fps") {
            try {
                std::size_t used = 0;
                const float fps = std::stof(value, &used);
                if (used != value.size() || fps < 0.f) throw std::invalid_argument(value);
                config.max_fps = fps;
            } catch (const std::exception&) {
                std::cout << "CONFIG line " << number << ": max_fps needs a number (0 = uncapped), got \"" << value << "\"\n";
            }
        } else if (key == "online_speed") {
            config.online_speed = parse_bool(value);
            if (!config.online_speed) std::cout << "CONFIG line " << number << ": online_speed needs on or off, got \"" << value << "\"\n";
        } else if (key == "world_dmos") {
            config.world_dmos = parse_bool(value);
            if (!config.world_dmos) std::cout << "CONFIG line " << number << ": world_dmos needs on or off, got \"" << value << "\"\n";
        } else if (key == "online_speed_percent") {
            try {
                std::size_t used = 0;
                const float percent = std::stof(value, &used);
                if (used != value.size() || percent < 0.f || percent > 100.f) throw std::invalid_argument(value);
                config.online_speed_percent = percent;
            } catch (const std::exception&) {
                std::cout << "CONFIG line " << number << ": online_speed_percent needs a number from 0 to 100, got \"" << value << "\"\n";
            }
        } else if (key == "startup_sequence") { // ==== startup sequence ==== [dev]
            config.startup_sequence = parse_bool(value);
            if (!config.startup_sequence) std::cout << "CONFIG line " << number << ": startup_sequence needs on or off, got \"" << value << "\"\n";
        } else if (key == "debug_camera") {
            config.debug_camera = parse_bool(value);
            if (!config.debug_camera) std::cout << "CONFIG line " << number << ": debug_camera needs on or off, got \"" << value << "\"\n";
        } else if (key == "controller_profile") {
            config.controller_profile = value;
        } else if (key == "pad_trace") {
            config.pad_trace = parse_bool(value);
            if (!config.pad_trace) std::cout << "CONFIG line " << number << ": pad_trace needs on or off, got \"" << value << "\"\n";
        } else if (key == "clean_landings") { // ==== score parity ====
            std::string lower = value;
            std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lower == "retail") config.clean_landings_retail = true;
            else if (lower == "strict") config.clean_landings_retail = false;
            else std::cout << "CONFIG line " << number << ": clean_landings needs retail or strict, got \"" << value << "\"\n";
        } else if (key == "score_multiplier") { // ==== score parity ====
            config.score_multiplier = parse_bool(value);
            if (!config.score_multiplier) std::cout << "CONFIG line " << number << ": score_multiplier needs on or off, got \"" << value << "\"\n";
        } else if (key == "v10_bounce_pop") {
            config.v10_bounce_pop = parse_bool(value);
            if (!config.v10_bounce_pop) std::cout << "CONFIG line " << number << ": v10_bounce_pop needs on or off, got \"" << value << "\"\n";
        } else if (key == "living_world") { // ==== iso playtest ====
            config.living_world = parse_bool(value);
            if (!config.living_world) std::cout << "CONFIG line " << number << ": living_world needs on or off, got \"" << value << "\"\n";
        } else if (key == "discord_status") { // ==== discord ====
            config.discord_status = parse_bool(value);
            if (!config.discord_status) std::cout << "CONFIG line " << number << ": discord_status needs on or off, got \"" << value << "\"\n";
        } else if (key == "exposure_ev") { // ==== exposure ====
            try {
                std::size_t used = 0;
                const float ev = std::stof(value, &used);
                if (used != value.size() || !std::isfinite(ev)) throw std::invalid_argument(value);
                config.exposure_ev = std::clamp(ev, exposure_ev_min, exposure_ev_max);
                if (*config.exposure_ev != ev) std::cout << "CONFIG line " << number << ": exposure_ev " << ev << " is outside -3..3, using " << *config.exposure_ev << '\n';
            } catch (const std::exception&) {
                std::cout << "CONFIG line " << number << ": exposure_ev needs a number of stops from -3 to 3 (0 = the game's picture), got \"" << value << "\"\n";
            }
        } else if (key == "speed_wobble_strength" || key == "speed_wobble_start" || key == "speed_camera_shake") { // ==== speed wobble ==== [dev]
            const bool start = key == "speed_wobble_start";
            const float low = start ? speed_wobble_start_min : 0.f;
            const float high = start ? speed_wobble_start_max : key == "speed_wobble_strength" ? speed_wobble_strength_max : speed_camera_shake_max;
            try {
                std::size_t used = 0;
                const float number_value = std::stof(value, &used);
                if (used != value.size() || !std::isfinite(number_value)) throw std::invalid_argument(value);
                const float clamped = std::clamp(number_value, low, high);
                if (clamped != number_value) std::cout << "CONFIG line " << number << ": " << key << ' ' << number_value << " is outside " << low << ".." << high << ", using " << clamped << '\n';
                (start ? config.speed_wobble_start : key == "speed_wobble_strength" ? config.speed_wobble_strength : config.speed_camera_shake) = clamped;
            } catch (const std::exception&) {
                std::cout << "CONFIG line " << number << ": " << key << " needs a number from " << low << " to " << high << ", got \"" << value << "\"\n";
            }
        } else if (key == "input_delay_ms") { // ==== input delay ==== [dev]
            try {
                std::size_t used = 0;
                const float ms = std::stof(value, &used);
                if (used != value.size() || !std::isfinite(ms)) throw std::invalid_argument(value);
                config.input_delay_ms = std::clamp(ms, 0.f, input_delay_ms_max);
                if (*config.input_delay_ms != ms) std::cout << "CONFIG line " << number << ": input_delay_ms " << ms << " is outside 0..500, using " << *config.input_delay_ms << '\n';
            } catch (const std::exception&) {
                std::cout << "CONFIG line " << number << ": input_delay_ms needs a number of milliseconds from 0 to 500, got \"" << value << "\"\n";
            }
        } else if (key == "pad_poll_hz") { // ==== pad poll rate ==== [dev]
            try {
                std::size_t used = 0;
                const float hz = std::stof(value, &used);
                if (used != value.size() || !std::isfinite(hz)) throw std::invalid_argument(value);
                config.pad_poll_hz = static_cast<int>(std::lround(std::clamp(hz, 0.f, static_cast<float>(pad_poll_hz_max))));
                if (static_cast<float>(*config.pad_poll_hz) != hz) std::cout << "CONFIG line " << number << ": pad_poll_hz " << hz << " is not a whole number from 0 to 1000, using " << *config.pad_poll_hz << '\n';
            } catch (const std::exception&) {
                std::cout << "CONFIG line " << number << ": pad_poll_hz needs a number of reads a second from 0 to 1000 (60 = once per game tick, 0 = every frame), got \"" << value << "\"\n";
            }
        } else {
            std::cout << "CONFIG line " << number << ": unknown setting \"" << key << "\"\n";
        }
    }
    std::cout << "CONFIG " << path.string() << ": max_fps " << (config.max_fps ? std::to_string(static_cast<int>(*config.max_fps)) : "(unset)")
              << ", online_speed " << (config.online_speed ? (*config.online_speed ? "on" : "off") : "(unset)")
              << ", world_dmos " << (config.world_dmos ? (*config.world_dmos ? "on" : "off") : "(unset: on)")
              << ", online_speed_percent " << (config.online_speed_percent ? std::to_string(*config.online_speed_percent) : "(unset)")
              << ", debug_camera " << (config.debug_camera ? (*config.debug_camera ? "on" : "off") : "(unset)")
              << ", controller_profile " << (config.controller_profile && !config.controller_profile->empty() ? *config.controller_profile : "(unset)")
              << ", pad_trace " << (config.pad_trace ? (*config.pad_trace ? "on" : "off") : "(unset)")
              << ", v10_bounce_pop " << (config.v10_bounce_pop ? (*config.v10_bounce_pop ? "on" : "off") : "(unset)")
              << ", clean_landings " << (config.clean_landings_retail ? (*config.clean_landings_retail ? "retail" : "strict") : "(unset: retail)")
              << ", score_multiplier " << (config.score_multiplier ? (*config.score_multiplier ? "on" : "off") : "(unset: on)")
              << ", exposure_ev " << (config.exposure_ev ? std::to_string(*config.exposure_ev) : "(unset)")
              << ", speed_wobble_strength " << (config.speed_wobble_strength ? std::to_string(*config.speed_wobble_strength) : "(unset)")
              << ", speed_wobble_start " << (config.speed_wobble_start ? std::to_string(*config.speed_wobble_start) : "(unset)")
              << ", speed_camera_shake " << (config.speed_camera_shake ? std::to_string(*config.speed_camera_shake) : "(unset)")
              << ", living_world " << (config.living_world ? (*config.living_world ? "on" : "off") : "(unset: off)")
              << ", discord_status " << (config.discord_status ? (*config.discord_status ? "on" : "off") : "(unset: on)")
              << ", input_delay_ms " << (config.input_delay_ms ? std::to_string(*config.input_delay_ms) : "(unset: 0)")
              << ", pad_poll_hz " << (config.pad_poll_hz ? std::to_string(*config.pad_poll_hz) : "(unset: 60)")
              << ", startup_sequence " << (config.startup_sequence ? (*config.startup_sequence ? "on" : "off") : "(unset)") << '\n';
    return config;
}

// ==== exposure ==== "+0.25", "0", "-1.5": the shortest of %.2f without trailing zeros, signed when not 0.
inline std::string format_exposure_ev(float ev) {
    if (std::fabs(ev) < 0.005f) return "0";
    char text[32];
    std::snprintf(text, sizeof text, "%+.2f", static_cast<double>(ev));
    std::string s = text;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

// ==== exposure ==== Writes `exposure_ev = <ev>` into the config file, keeping every other line, comment and the line endings: each
// active exposure_ev line gets the new value (its inline comment stays); a file without one gets the key and a comment before its
// first [section] line and the comment lines right above it (or at the end). Written to <file>.tmp, then renamed over the file.
// False (and a CONFIG line) on failure.
inline bool save_exposure_ev(const std::filesystem::path& path, float ev) {
    std::vector<std::string> lines;
    {
        skate3::io::ifstream in(path, std::ios::binary);
        if (!in) {
            std::cout << "CONFIG " << path.string() << ": not readable, exposure_ev not saved\n";
            return false;
        }
        std::string line;
        while (std::getline(in, line)) lines.push_back(line); // a CRLF file keeps its '\r' on each line
        if (!in.eof()) {
            std::cout << "CONFIG " << path.string() << ": read error, exposure_ev not saved\n";
            return false;
        }
    }
    const bool crlf = !lines.empty() && !lines.front().empty() && lines.front().back() == '\r';
    const std::string eol = crlf ? "\r" : "";
    const std::string value = format_exposure_ev(ev);
    bool found = false;
    std::size_t first_section = lines.size();
    for (std::size_t i = 0; i < lines.size(); ++i) {
        std::string& line = lines[i];
        const auto comment = line.find_first_of("#;");
        const std::string active = trim(line.substr(0, comment));
        if (active.empty()) continue;
        if (active.front() == '[') {
            first_section = std::min(first_section, i);
            continue;
        }
        const auto equals = active.find('=');
        if (trim(active.substr(0, equals)) != "exposure_ev") continue;
        std::string rebuilt = "exposure_ev = " + value;
        if (comment != std::string::npos) {
            std::string tail = line.substr(comment);
            if (!tail.empty() && tail.back() == '\r') tail.pop_back();
            rebuilt += "  " + tail;
        }
        line = rebuilt + eol;
        found = true;
    }
    if (!found) {
        // Above the comment block that introduces the first section (the playtest's "# Controllers..." over [controls]).
        while (first_section > 0 && first_section < lines.size()) {
            const std::string above = trim(lines[first_section - 1]);
            if (above.empty() || (above.front() != '#' && above.front() != ';')) break;
            --first_section;
        }
        const std::vector<std::string> added{
            "# Brightness (exposure) in stops, -3 to 3: 0 = the game's own picture. The Up and Down arrow keys change it in play." + eol,
            "exposure_ev = " + value + eol, eol};
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(first_section), added.begin(), added.end());
    }
    std::filesystem::path temp = path;
    temp += ".tmp";
    {
        skate3::io::ofstream out(temp, std::ios::binary | std::ios::trunc);
        for (const auto& line : lines) out << line << '\n';
        if (!out) {
            std::cout << "CONFIG " << temp.string() << ": not writable, exposure_ev not saved\n";
            return false;
        }
    }
    std::error_code error;
    skate3::io::rename(temp, path, error);
    if (error) {
        skate3::io::remove(temp, error);
        std::cout << "CONFIG " << path.string() << ": could not replace the file, exposure_ev not saved\n";
        return false;
    }
    std::cout << "CONFIG " << path.string() << ": exposure_ev = " << value << " saved\n";
    return true;
}

} // namespace playtest_config
