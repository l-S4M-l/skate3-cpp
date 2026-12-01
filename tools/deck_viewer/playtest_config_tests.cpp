// ==== exposure ==== Units for playtest_config.hpp's exposure_ev key: reading it (clamp, bad values), format_exposure_ev and
// save_exposure_ev (the Up / Down write-back: only that line changes, comments / other keys / CRLF stay, a missing key is added
// before the first [section]), and a saved value read back by load as the next launch does.
#include "playtest_config.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace pc = playtest_config;
namespace {
unsigned checks{};
void require(bool b, const std::string& message) { ++checks; if (!b) throw std::runtime_error(message); }
std::string read_bytes(const std::filesystem::path& p) { std::ifstream in(p, std::ios::binary); std::ostringstream s; s << in.rdbuf(); return s.str(); }
void write_bytes(const std::filesystem::path& p, const std::string& text) { std::ofstream out(p, std::ios::binary | std::ios::trunc); out << text; }
// load() writes the default file in text mode (CRLF on Windows); compare that one without the '\r's.
std::string lf(std::string s) { s.erase(std::remove(s.begin(), s.end(), '\r'), s.end()); return s; }
}

int main() {
    const auto dir = std::filesystem::temp_directory_path() / ("skate3_playtest_config_tests_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        std::filesystem::create_directories(dir);
        // format: signed, at most two decimals, no trailing zeros, plain 0.
        require(pc::format_exposure_ev(0.f) == "0", "format 0");
        require(pc::format_exposure_ev(0.25f) == "+0.25", "format +0.25");
        require(pc::format_exposure_ev(-1.f) == "-1", "format -1");
        require(pc::format_exposure_ev(-1.5f) == "-1.5", "format -1.5");
        require(pc::format_exposure_ev(3.f) == "+3", "format +3");

        // A missing file is written with the defaults, which carry exposure_ev = 0.
        const auto fresh = dir / "fresh.ini";
        auto config = pc::load(fresh);
        require(config.exposure_ev && *config.exposure_ev == 0.f, "default file has exposure_ev = 0");
        require(lf(read_bytes(fresh)).find("\nexposure_ev = 0\n") != std::string::npos, "default text has the key");
        require(config.discord_status && *config.discord_status, "default file has discord_status = on"); // ==== discord ====
        require(config.living_world && !*config.living_world, "default file has living_world = off"); // ==== iso playtest ====
        {
            const auto on = dir / "living.ini";
            write_bytes(on, "living_world = on\n");
            const auto lw = pc::load(on);
            require(lw.living_world && *lw.living_world, "living_world = on reads");
        }

        // Saving into the default file changes that one line only (and keeps its line endings).
        const std::string before = read_bytes(fresh);
        require(pc::save_exposure_ev(fresh, 0.75f), "save into the default file");
        const std::string after = read_bytes(fresh);
        require(std::count(after.begin(), after.end(), '\r') == std::count(before.begin(), before.end(), '\r'), "line endings kept");
        std::string expected = lf(before);
        expected.replace(expected.find("exposure_ev = 0\n"), std::string("exposure_ev = 0\n").size(), "exposure_ev = +0.75\n");
        require(lf(after) == expected, "only the exposure_ev line changed");
        config = pc::load(fresh);
        require(config.exposure_ev && *config.exposure_ev == 0.75f, "the saved value reads back");
        require(config.max_fps && *config.max_fps == 300.f, "other keys still read");

        // An existing line with an inline comment and odd spacing keeps its comment; other lines stay byte for byte.
        const auto edited = dir / "edited.ini";
        write_bytes(edited, "# mine\nmax_fps = 144   # my cap\n  exposure_ev=1.3 ; brighter please\n[dev]\ndebug_camera = on\n");
        require(pc::save_exposure_ev(edited, -0.5f), "save over an edited line");
        require(read_bytes(edited) == "# mine\nmax_fps = 144   # my cap\nexposure_ev = -0.5  ; brighter please\n[dev]\ndebug_camera = on\n", "inline comment kept");
        config = pc::load(edited);
        require(config.exposure_ev && *config.exposure_ev == -0.5f && config.max_fps && *config.max_fps == 144.f && config.debug_camera && *config.debug_camera,
                "edited file reads back");

        // An older config.ini without the key: the key goes in before the first [section], with CRLF kept.
        const auto old = dir / "old.ini";
        write_bytes(old, "# old\r\nmax_fps = 300\r\n\r\n[controls]\r\npad_trace = off\r\n");
        require(pc::save_exposure_ev(old, 2.f), "save into a file without the key");
        const std::string old_after = read_bytes(old);
        require(old_after.starts_with("# old\r\nmax_fps = 300\r\n\r\n# Brightness"), "inserted before the section");
        require(old_after.find("\r\nexposure_ev = +2\r\n\r\n[controls]\r\npad_trace = off\r\n") != std::string::npos, "CRLF and the section kept");
        for (std::size_t i = 0; i < old_after.size(); ++i) if (old_after[i] == '\n') require(i > 0 && old_after[i - 1] == '\r', "every line ends CRLF");
        config = pc::load(old);
        require(config.exposure_ev && *config.exposure_ev == 2.f, "inserted key reads back");

        // The playtest's layout: a comment block introduces [controls]; the key goes above that block, not between it and the section.
        const auto playtest = dir / "playtest.ini";
        write_bytes(playtest, "max_fps = 300\r\n\r\n# Controllers. Xbox pads work.\r\n# More about pads.\r\n[controls]\r\npad_trace = off\r\n");
        require(pc::save_exposure_ev(playtest, -0.25f), "save into the playtest layout");
        require(lf(read_bytes(playtest)).starts_with("max_fps = 300\n\n# Brightness"), "inserted after the blank line");
        require(lf(read_bytes(playtest)).find("exposure_ev = -0.25\n\n# Controllers. Xbox pads work.\n# More about pads.\n[controls]\n") != std::string::npos,
                "the section keeps its comment block");

        // A file without any section gets the key at the end; saving twice keeps a single key line.
        const auto plain = dir / "plain.ini";
        write_bytes(plain, "max_fps = 60");
        require(pc::save_exposure_ev(plain, 1.f) && pc::save_exposure_ev(plain, 1.25f), "save twice");
        const std::string plain_after = read_bytes(plain);
        require(plain_after.starts_with("max_fps = 60\n# Brightness"), "appended after the last line");
        require(plain_after.find("exposure_ev = +1.25\n") != std::string::npos && plain_after.find("exposure_ev = +1\n") == std::string::npos, "one key line");
        require(!std::filesystem::exists(dir / "plain.ini.tmp"), "temp file renamed away");

        // Reading: out of range clamps to -3..3, a bad value is ignored (no value), a missing file cannot be saved into.
        const auto range = dir / "range.ini";
        write_bytes(range, "exposure_ev = 9\n");
        config = pc::load(range);
        require(config.exposure_ev && *config.exposure_ev == pc::exposure_ev_max, "clamped to +3");
        write_bytes(range, "exposure_ev = -12.5\n");
        config = pc::load(range);
        require(config.exposure_ev && *config.exposure_ev == pc::exposure_ev_min, "clamped to -3");
        write_bytes(range, "exposure_ev = bright\n");
        config = pc::load(range);
        require(!config.exposure_ev, "a bad value is ignored");
        require(!pc::save_exposure_ev(dir / "missing" / "config.ini", 1.f), "no file, no save");

        // ==== speed wobble ==== [dev] tuning: the default file carries the TU3 values (1 / 0 / 1); values read, clamp to their
        // ranges and a bad value is ignored; a file without the keys leaves them unset (TU3).
        config = pc::load(fresh);
        require(config.speed_wobble_strength && *config.speed_wobble_strength == 1.f && config.speed_wobble_start && *config.speed_wobble_start == 0.f &&
                    config.speed_camera_shake && *config.speed_camera_shake == 1.f, "default file has the TU3 speed wobble values");
        const auto wobble = dir / "wobble.ini";
        write_bytes(wobble, "[dev]\nspeed_wobble_strength = 0.5\nspeed_wobble_start = -3.5  # earlier\nspeed_camera_shake = 0\n");
        config = pc::load(wobble);
        require(config.speed_wobble_strength && *config.speed_wobble_strength == 0.5f && config.speed_wobble_start && *config.speed_wobble_start == -3.5f &&
                    config.speed_camera_shake && *config.speed_camera_shake == 0.f, "speed wobble values read");
        write_bytes(wobble, "speed_wobble_strength = 9\nspeed_wobble_start = -40\nspeed_camera_shake = -1\n");
        config = pc::load(wobble);
        require(config.speed_wobble_strength && *config.speed_wobble_strength == pc::speed_wobble_strength_max && config.speed_wobble_start &&
                    *config.speed_wobble_start == pc::speed_wobble_start_min && config.speed_camera_shake && *config.speed_camera_shake == 0.f,
                "speed wobble values clamp");
        write_bytes(wobble, "speed_wobble_strength = lots\nspeed_camera_shake = 1x\n");
        config = pc::load(wobble);
        require(!config.speed_wobble_strength && !config.speed_camera_shake && !config.speed_wobble_start, "bad / missing speed wobble values stay unset");

        // ==== input delay ==== [dev] input_delay_ms: the default file has 0; a value reads, clamps to 0..500, a bad one is ignored.
        config = pc::load(fresh);
        require(config.input_delay_ms && *config.input_delay_ms == 0.f, "default file has no input delay");
        const auto delay = dir / "delay.ini";
        write_bytes(delay, "[dev]\ninput_delay_ms = 33.5  # a TV\n");
        config = pc::load(delay);
        require(config.input_delay_ms && *config.input_delay_ms == 33.5f, "input delay read");
        write_bytes(delay, "input_delay_ms = 9000\n");
        config = pc::load(delay);
        require(config.input_delay_ms && *config.input_delay_ms == pc::input_delay_ms_max, "input delay clamps to 500");
        write_bytes(delay, "input_delay_ms = -5\n");
        config = pc::load(delay);
        require(config.input_delay_ms && *config.input_delay_ms == 0.f, "input delay clamps to 0");
        write_bytes(delay, "input_delay_ms = slow\n");
        config = pc::load(delay);
        require(!config.input_delay_ms, "a bad input delay is ignored");

        // ==== startup sequence ==== [dev] startup_sequence: on in the default file, off read, a bad value ignored (unset).
        config = pc::load(fresh);
        require(config.startup_sequence && *config.startup_sequence, "default file shows the startup sequence");
        const auto boot = dir / "boot.ini";
        write_bytes(boot, "[dev]\nstartup_sequence = off\n");
        config = pc::load(boot);
        require(config.startup_sequence && !*config.startup_sequence, "startup_sequence off read");
        write_bytes(boot, "startup_sequence = maybe\n");
        config = pc::load(boot);
        require(!config.startup_sequence, "a bad startup_sequence is ignored");

        // ==== pad poll rate ==== [dev] pad_poll_hz: the default file has 60 (one read per game tick); 0 = every frame reads;
        // a value reads, rounds to a whole number, clamps to 0..1000; a bad one is ignored (unset = 60 in main.cpp).
        config = pc::load(fresh);
        require(config.pad_poll_hz && *config.pad_poll_hz == 60 && pc::default_pad_poll_hz == 60, "default file reads the pad 60 times a second");
        const auto poll = dir / "poll.ini";
        write_bytes(poll, "[dev]\npad_poll_hz = 0  # every frame\n");
        config = pc::load(poll);
        require(config.pad_poll_hz && *config.pad_poll_hz == 0, "pad poll every frame read");
        write_bytes(poll, "pad_poll_hz = 120\n");
        config = pc::load(poll);
        require(config.pad_poll_hz && *config.pad_poll_hz == 120, "pad poll rate read");
        write_bytes(poll, "pad_poll_hz = 59.6\n");
        config = pc::load(poll);
        require(config.pad_poll_hz && *config.pad_poll_hz == 60, "pad poll rate rounds");
        write_bytes(poll, "pad_poll_hz = 5000\n");
        config = pc::load(poll);
        require(config.pad_poll_hz && *config.pad_poll_hz == pc::pad_poll_hz_max, "pad poll rate clamps to 1000");
        write_bytes(poll, "pad_poll_hz = -3\n");
        config = pc::load(poll);
        require(config.pad_poll_hz && *config.pad_poll_hz == 0, "pad poll rate clamps to 0");
        write_bytes(poll, "pad_poll_hz = fast\n");
        config = pc::load(poll);
        require(!config.pad_poll_hz, "a bad pad poll rate is ignored");

        std::filesystem::remove_all(dir);
        std::cout << "playtest_config_tests: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "playtest_config_tests FAILED: " << e.what() << " (files in " << dir.string() << ")\n";
        return 1;
    }
}
