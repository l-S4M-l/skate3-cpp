#pragma once
// ==== career story ==== test hook for hidden runs: `--story-pilot COUNT[:id,id,...] DIR` plays COUNT challenges by itself, with what a player's buttons do.
// It takes the story's own next sign-up, else the listed challenges (--career-activate opens locked ones), else an active one, as the Challenge Map's
// "Sign up"; lets a challenge run for a moment and has it won; answers every page, skips every scene; and leaves one picture of each step in DIR
// (the log's STORY_PILOT lines name them). It goes on through world loads and ends the run when it is through. main.cpp says what is up.
// An id may end in +retry (won, then Retry), +lose (nothing done until it is lost, then Retry), +restart or +quit (the pause menu's rows; signed up
// for again): what a player may do, once; then the challenge is won.
#include <array>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::viewer {

class StoryPilot {
public:
    int left{};                              // challenges it may still start
    std::vector<std::string> wanted;
    std::set<std::string> played;
    std::map<std::string, std::string> detour; // by challenge; "again": its Retry is chosen
    std::vector<std::array<float, 3>> route; // a race's gates, a timed run's volumes: where the player is put, one after the other
    std::size_t place{};

    StoryPilot(std::string_view spec, std::filesystem::path folder) : folder_(std::move(folder)) {
        const auto colon = spec.find(':');
        left = std::stoi(std::string(spec.substr(0, colon)));
        for (auto rest = colon == std::string_view::npos ? std::string_view{} : spec.substr(colon + 1); !rest.empty();) {
            const auto comma = rest.find(',');
            const auto id = rest.substr(0, comma);
            const auto plus = id.find('+');
            wanted.emplace_back(id.substr(0, plus));
            if (plus != std::string_view::npos) detour[wanted.back()] = id.substr(plus + 1);
            rest = comma == std::string_view::npos ? std::string_view{} : rest.substr(comma + 1);
        }
    }
    // Once a frame, with what is up now: the step's picture on the frame it is due.
    std::optional<std::filesystem::path> follow(std::string now, double dt, double picture_at) {
        if (now != step_) {
            step_ = std::move(now);
            seconds_ = 0.;
            turns_ = 0;
            pictured_ = false;
            route.clear();
            place = 0;
        }
        seconds_ += dt;
        if (pictured_ || seconds_ < picture_at) return std::nullopt;
        pictured_ = true;
        char name[16];
        std::snprintf(name, sizeof name, "%04d.png", pictures_++);
        std::cout << "STORY_PILOT picture " << name << ": " << step_ << std::endl;
        return folder_ / name;
    }
    // Once when the step has lasted `after` seconds, then every `again` seconds.
    bool due(double after, double again) {
        if (seconds_ < after + turns_ * again) return false;
        ++turns_;
        return true;
    }
    int turns() const { return turns_; }
    double seconds() const { return seconds_; }
    const std::string& step() const { return step_; }

private:
    std::filesystem::path folder_;
    std::string step_;
    double seconds_{};
    int turns_{}, pictures_{};
    bool pictured_{};
};

} // namespace skate3::viewer
