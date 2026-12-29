// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "skate3/assets/retail_screen.hpp"

namespace skate3::assets {
// ==== subtitles ==== the words at the bottom of the screen (Game Settings > Subtitles): main/subtitle, which the root movie keeps over every page, and the front end's rules
// for them (FrontEndManager +320: 825DDE70, 825E0E90, 825E0F60; research/CAREER_STORY.md 72).
class SubtitleScreen final : public RetailScreen {
public:
    explicit SubtitleScreen(std::shared_ptr<const AptMovieContext>);
    std::function<std::vector<std::uint8_t>(std::string_view)> list; // a cutscene's or film's file in fe/subtitles/subtitles.big; empty when it has none
    std::function<std::string(std::uint32_t)> words;                 // a text by its key's hash, UTF-8

    // Every frame: the cutscene or film on show and how far it is ("" none). Its own words come up at their times; what stood there goes when it begins and when it ends.
    void follow(std::string_view scene, double seconds);
    // The words of a recording that begins to speak, "" when it is over. They may come in pages: "[3000]for three seconds[5000]and for five"; else 45 ms a character and a second more.
    void say(std::string line);
    void update(double seconds) override;
    const std::string& shown() const { return shown_; }

protected:
    std::optional<AptValue> native(std::string_view object, std::string_view method, std::span<const AptValue> args) override;

private:
    void show(std::string line);
    struct Row { double at; std::uint32_t text; };
    std::string scene_, shown_, rest_;
    std::vector<Row> rows_;
    std::size_t next_ = 0;
    bool paged_ = true; // a cutscene's and a film's own words stay until the next ones
    double age_ = 0., limit_ = 0.; // ms
};
} // namespace skate3::assets
