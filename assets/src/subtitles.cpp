// SPDX-License-Identifier: GPL-3.0-only
#include "skate3/assets/subtitles.hpp"

#include <cstdlib>
#include <utility>

namespace skate3::assets {
SubtitleScreen::SubtitleScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "subtitle", {}) { waits_for_intro_ = false; }

void SubtitleScreen::follow(std::string_view scene, double seconds) {
    if (scene != scene_) {
        scene_ = scene;
        rows_.clear();
        next_ = 0;
        const auto file = scene.empty() || !list ? std::vector<std::uint8_t>{} : list(scene);
        for (std::size_t at = 0; at + 8 <= file.size(); at += 8) { // SubTitler::Load 8263E368: {tenths of a second, -, the text}, little endian, the last one 0xFFFF
            const auto number = [&](std::size_t from, std::size_t size) { std::uint32_t v = 0; while (size-- > 0) v = v << 8 | file[at + from + size]; return v; };
            if (number(0, 2) == 0xFFFFu) break;
            rows_.push_back({number(0, 2) / 10., number(4, 4)});
        }
        paged_ = scene.empty();
        show({});
    }
    constexpr std::uint32_t kNone = 0x001A20BAu; // the hash of "NULL": the words go
    for (; next_ < rows_.size() && rows_[next_].at <= seconds; ++next_) show(rows_[next_].text == kNone || !words ? std::string{} : words(rows_[next_].text));
}

void SubtitleScreen::say(std::string line) {
    paged_ = paged_ || !line.empty();
    show(std::move(line));
}

void SubtitleScreen::show(std::string line) { // 825E0F60
    rest_.clear();
    age_ = 0.;
    if (paged_) {
        limit_ = 1000. + 45. * static_cast<double>(line.size());
        if (const auto end = line.find(']'); line.starts_with('[') && end != std::string::npos) {
            limit_ = std::atof(line.c_str() + 1);
            line.erase(0, end + 1);
        }
        if (const auto next = line.find('['); next != std::string::npos) {
            rest_ = line.substr(next);
            line.resize(next);
        }
    }
    shown_ = std::move(line);
    if (is_open()) call("RefreshSubtitle");
}

void SubtitleScreen::update(double seconds) {
    if (paged_ && !shown_.empty() && (age_ += seconds * 1000.) >= limit_) show(std::exchange(rest_, {}));
    RetailScreen::update(seconds);
}

std::optional<AptValue> SubtitleScreen::native(std::string_view object, std::string_view method, std::span<const AptValue>) {
    if (object == "Game" && method == "GetMovieSubtitleString") return AptValue::of("#" + shown_); // 825A55D8 ("#" alone hides the box)
    return std::nullopt;
}
} // namespace skate3::assets
