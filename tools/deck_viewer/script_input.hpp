#pragma once
// HOST automation: a scripted controller for headless deck-viewer runs
// (--script-input FILE). It produces one XInput-style pad state per fixed tick
// for slot 0; nothing here is game data or native tuning. Format, one command
// per line ('#' starts a comment), TICK = fixed tick from the script start:
//   TICK hold BUTTON COUNT          A B X Y LB RB LS RS DU DD DL DR START BACK
//   TICK trigger LT|RT VALUE COUNT  0..255
//   TICK left X Y COUNT             stick deflection -1..1 (+Y up), linear raw scale
//   TICK right X Y COUNT
//   TICK flick NAME [FILE] [DWELL] [HOLD]
//                                   right-stick trace of a stock PAT pattern (default
//                                   skater.pat, dwell 1 tick per point, end held 8 ticks),
//                                   the same construction as the input module's
//                                   reference corpus (make_scenarios.py trace/stick)
//   TICK lflick NAME [FILE] [DWELL] [HOLD]
//                                   the same on the left stick (default skaterls.pat, e.g. the
//                                   SlideFs180 / SlideBs180 revert gestures)
//   TICK pad BUTTONS_HEX LT RT LX LY RX RY [COUNT]
//                                   the raw XInput state (as --pad-record writes it), replacing the tick's pad
//   TICK end                        script length (default: last command's end)
//   TICK boost SPEED                HOST speed-glitch stand-in: adds SPEED m/s to every body along the deck's
//                                   horizontal travel direction before that tick (no game input does this)
//   TICK launch SPEED [HEADING]     HOST test start: sets every board body and skater part's horizontal velocity to
//                                   SPEED m/s along HEADING degrees (atan2(vx, vz), a TU3 trace row's travel) or the
//                                   deck's horizontal forward (+Z) before that tick, keeping each body's vertical
//                                   velocity (scripted runs that must start at a TU3 recording's speed)
//   0 spawn X Y Z                   HOST test placement: the viewer's spawn / reset spot (the deck
//                                   drops 1 m above it, facing +Z) instead of the map spawn
// Buttons OR together; the last stick/trigger write for a tick wins.
#include <algorithm>
#include "skate3/io/long_path.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace skate3::viewer::host {

struct ScriptPad {
    std::uint16_t buttons{};
    std::uint8_t left_trigger{}, right_trigger{};
    std::int16_t left_x{}, left_y{}, right_x{}, right_y{};
};

class ScriptInput {
public:
    using PatternLookup = std::function<std::optional<std::vector<std::array<float, 2>>>(const std::string& file, const std::string& name)>;

    static ScriptInput read(const std::filesystem::path& path, const PatternLookup& lookup) {
        skate3::io::ifstream in(path);
        if (!in) throw std::runtime_error("Cannot read script " + path.string());
        ScriptInput script;
        std::string line;
        std::size_t number = 0;
        std::optional<std::uint64_t> end;
        while (std::getline(in, line)) {
            ++number;
            if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
            std::istringstream row(line);
            std::uint64_t tick{};
            std::string command;
            if (!(row >> tick)) continue;
            if (!(row >> command)) fail(path, number, "missing command");
            if (command == "hold") {
                std::string name;
                std::uint64_t count{};
                if (!(row >> name >> count)) fail(path, number, "hold BUTTON COUNT");
                const auto mask = button(name);
                if (!mask) fail(path, number, "unknown button " + name);
                for (std::uint64_t t = 0; t < count; ++t) script.at(tick + t).buttons |= *mask;
            } else if (command == "trigger") {
                std::string side;
                int value{};
                std::uint64_t count{};
                if (!(row >> side >> value >> count) || (side != "LT" && side != "RT") || value < 0 || value > 255)
                    fail(path, number, "trigger LT|RT 0..255 COUNT");
                for (std::uint64_t t = 0; t < count; ++t)
                    (side == "LT" ? script.at(tick + t).left_trigger : script.at(tick + t).right_trigger) = static_cast<std::uint8_t>(value);
            } else if (command == "left" || command == "right") {
                float x{}, y{};
                std::uint64_t count{};
                if (!(row >> x >> y >> count) || !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1.f || std::abs(y) > 1.f)
                    fail(path, number, command + " X Y COUNT with |X|,|Y| <= 1");
                for (std::uint64_t t = 0; t < count; ++t) {
                    auto& pad = script.at(tick + t);
                    (command == "left" ? pad.left_x : pad.right_x) = linear(x);
                    (command == "left" ? pad.left_y : pad.right_y) = linear(y);
                }
            } else if (command == "flick" || command == "lflick") { // ==== slide/revert: lflick = the left stick (default skaterls.pat) ====
                const bool left = command == "lflick";
                std::string name, file = left ? "skaterls.pat" : "skater.pat";
                unsigned dwell = 1, hold = 8;
                if (!(row >> name)) fail(path, number, command + " NAME [FILE] [DWELL] [HOLD]");
                row >> file >> dwell >> hold;
                const auto points = lookup(file, name);
                if (!points || points->empty()) fail(path, number, "no pattern " + name + " in " + file);
                std::uint64_t t = tick;
                for (std::size_t i = 0; i < points->size(); ++i) {
                    const auto raw = stick((*points)[i][0], (*points)[i][1]);
                    for (unsigned k = 0; k < dwell + (i + 1 == points->size() ? hold : 0u); ++k, ++t) {
                        (left ? script.at(t).left_x : script.at(t).right_x) = raw[0];
                        (left ? script.at(t).left_y : script.at(t).right_y) = raw[1];
                    }
                }
                script.flicks_.emplace_back(tick, name);
            } else if (command == "pad") { // a recorded tick (--pad-record): the raw XInput state, replacing the tick's pad
                std::string buttons;
                long lt{}, rt{}, lx{}, ly{}, rx{}, ry{};
                std::uint64_t count = 1;
                if (!(row >> buttons >> lt >> rt >> lx >> ly >> rx >> ry)) fail(path, number, "pad BUTTONS_HEX LT RT LX LY RX RY [COUNT]");
                row >> count;
                const auto raw16 = [](long v) { return static_cast<std::int16_t>(std::clamp(v, -32768L, 32767L)); };
                const ScriptPad state{static_cast<std::uint16_t>(std::stoul(buttons, nullptr, 16)), static_cast<std::uint8_t>(std::clamp(lt, 0L, 255L)),
                                      static_cast<std::uint8_t>(std::clamp(rt, 0L, 255L)), raw16(lx), raw16(ly), raw16(rx), raw16(ry)};
                for (std::uint64_t t = 0; t < count; ++t) script.at(tick + t) = state;
            } else if (command == "end") {
                end = tick;
            } else if (command == "spawn") {
                std::array<float, 3> v{};
                if (tick != 0 || !(row >> v[0] >> v[1] >> v[2])) fail(path, number, "0 spawn X Y Z");
                script.spawn_ = v;
            } else if (command == "boost") {
                float v{};
                if (!(row >> v) || !std::isfinite(v)) fail(path, number, "boost SPEED");
                script.boosts_.emplace_back(tick, v);
            } else if (command == "launch") {
                Launch l{};
                if (!(row >> l.speed) || !std::isfinite(l.speed)) fail(path, number, "launch SPEED [HEADING_DEG]");
                float heading{};
                if (row >> heading) {
                    if (!std::isfinite(heading)) fail(path, number, "launch SPEED [HEADING_DEG [UP_SPEED]]");
                    l.heading_degrees = heading;
                    float up{};
                    if (row >> up) {
                        if (!std::isfinite(up)) fail(path, number, "launch SPEED [HEADING_DEG [UP_SPEED]]");
                        l.up_speed = up;
                    }
                }
                script.launches_.emplace_back(tick, l);
            } else fail(path, number, "unknown command " + command);
        }
        if (end) script.ticks_.resize(static_cast<std::size_t>(*end));
        return script;
    }
    std::uint64_t length() const { return ticks_.size(); }
    ScriptPad pad(std::uint64_t tick) const { return tick < ticks_.size() ? ticks_[tick] : ScriptPad{}; }
    const std::vector<std::pair<std::uint64_t, std::string>>& flicks() const { return flicks_; }
    const std::optional<std::array<float, 3>>& spawn() const { return spawn_; }
    const std::vector<std::pair<std::uint64_t, float>>& boosts() const { return boosts_; }
    struct Launch {
        float speed{};
        std::optional<float> heading_degrees; // atan2(vx, vz); none: the deck's horizontal forward
        std::optional<float> up_speed;        // HOST test: the vertical speed (m/s) as well; none: the bodies keep theirs
    };
    const std::vector<std::pair<std::uint64_t, Launch>>& launches() const { return launches_; }
    // The spawn line alone, before the patterns are available (the viewer places the deck first).
    static std::optional<std::array<float, 3>> read_spawn(const std::filesystem::path& path) {
        skate3::io::ifstream in(path);
        std::string line;
        while (std::getline(in, line)) {
            if (const auto hash = line.find('#'); hash != std::string::npos) line.resize(hash);
            std::istringstream row(line);
            std::uint64_t tick{};
            std::string command;
            std::array<float, 3> v{};
            if (row >> tick >> command && command == "spawn" && row >> v[0] >> v[1] >> v[2]) return v;
        }
        return std::nullopt;
    }

private:
    static constexpr std::uint16_t DU = 0x1, DD = 0x2, DL = 0x4, DR = 0x8, START = 0x10, BACK = 0x20, LS = 0x40,
                                   RS = 0x80, LB = 0x100, RB = 0x200, A = 0x1000, B = 0x2000, X = 0x4000, Y = 0x8000;
    static std::optional<std::uint16_t> button(const std::string& name) {
        static const std::map<std::string, std::uint16_t> names{{"A", A}, {"B", B}, {"X", X}, {"Y", Y}, {"LB", LB},
            {"RB", RB}, {"LS", LS}, {"RS", RS}, {"DU", DU}, {"DD", DD}, {"DL", DL}, {"DR", DR}, {"START", START}, {"BACK", BACK}};
        const auto it = names.find(name);
        return it == names.end() ? std::nullopt : std::optional<std::uint16_t>(it->second);
    }
    static std::int16_t clamp16(float v) { return static_cast<std::int16_t>(std::clamp(std::lround(v), -32768L, 32767L)); }
    static std::int16_t linear(float v) { return clamp16(v * (v < 0.f ? 32768.f : 32767.f)); }
    // make_scenarios.py stick(): raw pair whose 8296D5F8 radial conditioning
    // lands near (x, y); a test-input construction, not a recovered constant.
    static std::array<std::int16_t, 2> stick(float x, float y) {
        const float m = std::hypot(x, y);
        if (m < 1e-9f) return {0, 0};
        const float l = .25f + .75f * std::min(m, 1.f);
        return {clamp16(x / m * l * 32768.f), clamp16(y / m * l * 32768.f)};
    }
    [[noreturn]] static void fail(const std::filesystem::path& path, std::size_t line, const std::string& what) {
        throw std::runtime_error(path.string() + ":" + std::to_string(line) + ": " + what);
    }
    ScriptPad& at(std::uint64_t tick) {
        if (tick > 1'000'000) throw std::runtime_error("Script tick out of range");
        if (tick >= ticks_.size()) ticks_.resize(static_cast<std::size_t>(tick + 1));
        return ticks_[static_cast<std::size_t>(tick)];
    }
    std::vector<ScriptPad> ticks_;
    std::vector<std::pair<std::uint64_t, std::string>> flicks_;
    std::optional<std::array<float, 3>> spawn_;
    std::vector<std::pair<std::uint64_t, float>> boosts_;
    std::vector<std::pair<std::uint64_t, Launch>> launches_;
};

} // namespace skate3::viewer::host
