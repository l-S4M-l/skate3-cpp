// SPDX-License-Identifier: GPL-3.0-only
// Original hud2/hudthrowmes, hud2/dpo and hud2/homscoring hosts (see hud_party.hpp). The movies draw and animate everything; these
// answer their natives and send the components' screen states.
#include "skate3/assets/hud_party.hpp"
#include "skate3/assets/crossbar_menu.hpp" // format_number (EA::Localizer FormatNumber, grouped)
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>

namespace skate3::assets {
namespace {
const std::vector<std::string> kNatives{"HUDComponents", "FELanguage", "Audio", "ScreenManager"};
std::u16string widen(std::string_view s) { return std::u16string(s.begin(), s.end()); }
// FormatNumberInternal with N decimals. INFERRED (as score_feed.hpp): English ',' every 3 digits and '.', round to nearest.
std::string number_text(double v, int decimals) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f", std::clamp(decimals, 0, 6), v);
    std::string s = buf;
    const auto end = s.find('.') == std::string::npos ? s.size() : s.find('.');
    const std::size_t first = !s.empty() && s[0] == '-' ? 1u : 0u;
    for (std::size_t i = end; i > first + 3;) { i -= 3; s.insert(i, 1, ','); }
    return s;
}
}

// ---------------------------------------------------------------- hud2/hudthrowmes
HudThrowMesScreen::HudThrowMesScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "ThrowDownMessageHUD", kNatives) {
    waits_for_intro_ = false; // a HUD component: no IntroComplete handshake
}
std::uint32_t HudThrowMesScreen::message(int letters, bool skate_mode, bool local_player) {
    if (!is_open()) return 0;
    // 0x826692F8: data+12 (ShowSkateMessage's 3rd argument, default true) -> SetState(n), else SetState(n + 5) (1-Up's letters)
    set_state(skate_mode ? letters : letters + 5);
    if (skate_mode) return letters >= 5 ? 0x5221C726u : 0x4490DB56u;
    static constexpr std::uint32_t mine[3]{0xCB9624A4u, 0x59708C04u, 0xBB725A63u}, theirs[3]{0x806E8F25u, 0xA64002B7u, 0x29E6ED21u};
    if (letters < 1 || letters > 3) return 0;
    return (local_player ? mine : theirs)[letters - 1];
}
void HudThrowMesScreen::reset() { if (is_open()) set_state(-2); }

// ---------------------------------------------------------------- hud2/dpo
HudDpoScreen::HudDpoScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "DPOHUD", kNatives) {
    waits_for_intro_ = false;
}
void HudDpoScreen::show(bool on) {
    if (on == shown_) return;
    shown_ = on;
    if (!is_open()) return;
    if (on) { set_state(1); set_state(3); } // OnShow 0x82667758
    else set_state(2);                      // OnHide 0x82666FF0
}
void HudDpoScreen::set(Data d) {
    if (d == data_) return;
    data_ = std::move(d);
    if (shown_ && is_open()) set_state(3); // Update 0x82667880 -> 0x826677C0 (only while shown)
}
AptValue HudDpoScreen::global(std::string_view name) {
    if (name == "LeaderboardHUD_Height") return AptValue::of(leaderboard_height ? leaderboard_height() : 0.0);
    return RetailScreen::global(name);
}
std::optional<AptValue> HudDpoScreen::native(std::string_view object, std::string_view method, std::span<const AptValue>) {
    if (object != "HUDComponents") return std::nullopt;
    if (method == "DPO_GetParams")
        return array({AptValue::of(data_.text_a), AptValue::of(data_.text_b), AptValue::of(data_.title), AptValue::of(data_.icon), AptValue::of(data_.highlight)});
    if (method == "DPO_IsUsingTwoDPOs") return AptValue::of(false); // d+840: DPOUseSecondDPO, not called offline
    return std::nullopt;
}

// ---------------------------------------------------------------- hud2/homscoring
HudHomScoringScreen::HudHomScoringScreen(std::shared_ptr<const AptMovieContext> movie) : RetailScreen(std::move(movie), "HOMScoringHUD", kNatives) {
    waits_for_intro_ = false;
}
void HudHomScoringScreen::show(bool on) {
    if (on == shown_) return;
    shown_ = on;
    if (is_open()) set_state(on ? 1 : 2); // OnShow 0x82667450 / OnHide 0x82666FF0
}
void HudHomScoringScreen::set(Data d, News news) {
    if (d == data_ && news.empty()) return;
    data_ = std::move(d);
    news_ = std::move(news);
    if (shown_ && is_open()) set_state(3); // (the movie asks for the data before this returns)
    news_ = {};
}
// BuildTimeFormatString 0x8290EB38 as GetLocalizedTime 0x825AAC08 calls it (R): the seconds (clamped at 0) split into hours, minutes,
// seconds and hundredths (the fraction x 100, truncated); a field prints when it is non-zero or after a printed field, at max(its
// width, its digits) when it leads and at 2 after a printed field; the hundredths follow the seconds (without hours) after their
// separator. INFERRED (the TimeFormatInfo bytes were not read; hud_timer.hpp's choices): ':' between fields, the minutes' (and hours')
// width 1, the seconds' 2, '.' and 2 digits for the hundredths.
std::string HudHomScoringScreen::time_text(double seconds) {
    const double t = seconds < 0.0 ? 0.0 : seconds;
    const int hours = static_cast<int>(static_cast<float>(t) * 0.00027777778f);
    const int minutes = static_cast<int>(static_cast<float>(t) * 0.016666668f - static_cast<float>(60 * hours));
    const int secs = static_cast<int>(static_cast<float>(t) - static_cast<float>(3600 * hours) - static_cast<float>(60 * minutes));
    const int hundredths = static_cast<int>((static_cast<float>(t) - static_cast<float>(static_cast<int>(t))) * 100.f);
    std::string out;
    bool printed = false;
    const auto field = [&](int value, int lead_width) {
        char b[16];
        std::snprintf(b, sizeof b, "%0*d", printed ? 2 : lead_width, value);
        out += b;
        printed = true;
    };
    if (hours != 0) { field(hours, 1); out += ':'; }
    if (minutes != 0 || printed) { field(minutes, 1); out += ':'; }
    if (secs != 0 || hundredths != 0 || printed) field(secs, 2);
    if (hours == 0 && (hundredths != 0 || printed)) { char b[8]; std::snprintf(b, sizeof b, ".%02d", hundredths); out += b; }
    return out;
}

std::optional<AptValue> HudHomScoringScreen::native(std::string_view object, std::string_view method, std::span<const AptValue> args) {
    // UpdateScoring: mScore.mActual.label = "#" + FELanguage.GetLocalizedFormatNumberString(score, 1) (the movie adds the '#')
    if (object == "FELanguage" && method == "GetLocalizedFormatNumberString")
        return text(format_number(static_cast<std::int64_t>(args.empty() ? 0.0 : args[0].to_number())));
    // The metric rows (SetupBailSpeedMetric .. SetupBodyRotationMetric): statText = GetLocalizedFormatStringCustom("ID_HOM_SPEED_VALUE" /
    // "ID_COMMON_METRIC_METERS", String(value)) or GetLocalizedTime(value) + GetLocaleText("ID_COMMON_METRIC_TIME"); the rotation's is "#".
    const auto loc = [&](std::string_view key) { return localize ? localize(key) : widen(key); };
    if (object == "FELanguage" && method == "GetLocaleText") // 0x825AA818: the localized string as it is
        return text(loc(args.empty() ? std::string{} : args[0].to_string()));
    if (object == "FELanguage" && method == "GetLocalizedTime") return text(widen(time_text(args.empty() ? 0.0 : args[0].to_number())));
    if (object == "FELanguage" && method == "GetLocalizedFormatStringCustom" && !args.empty()) {
        // 0x825AAAA8: the key's pattern with the one string argument through LocalizerManager's field types. FEBackEnd::ProcessSpeed
        // 0x824FE968 (R): imperial x 2.25 and ID_COMMON_MPH, metric x 3.6 and ID_COMMON_KMPH; ProcessDistance 0x824FE848 (R, score_feed.hpp):
        // imperial x 3.0 and ID_COMMON_METRIC_NEW_FEET, metric and ID_COMMON_METRIC_DISTANCE; ProcessTime 0x824FE900 (R): the number and
        // ID_COMMON_METRIC_TIME; all "%s %s". INFERRED: the field's ".N" is the number's decimals (0 without).
        const std::u16string pattern = loc(args[0].to_string());
        const std::string value_text = args.size() > 1 ? args[1].to_string() : std::string{};
        double value = 0.0;
        try { value = std::stod(value_text); } catch (...) {}
        const bool imperial = units != 0;
        std::u16string out;
        for (std::size_t i = 0; i < pattern.size(); ++i) {
            const auto close = pattern[i] == u'{' ? pattern.find(u'}', i) : std::u16string::npos;
            if (close == std::u16string::npos || i + 1 >= close || pattern[i + 1] != u'0') { out.push_back(pattern[i]); continue; }
            std::string spec;
            for (std::size_t k = i + 1; k < close; ++k) spec.push_back(static_cast<char>(pattern[k]));
            const auto colon = spec.find(':');
            const std::string type = colon == std::string::npos ? std::string{} : spec.substr(colon + 1);
            const auto dot = type.find('.');
            const std::string kind = type.substr(0, dot);
            const int decimals = dot == std::string::npos ? 0 : std::atoi(type.c_str() + dot + 1);
            if (kind == "speed")
                out += widen(number_text(imperial ? static_cast<float>(value) * 2.25f : static_cast<float>(value) * 3.6f, decimals)) + u" " +
                       loc(imperial ? "ID_COMMON_MPH" : "ID_COMMON_KMPH");
            else if (kind == "distance")
                out += widen(number_text(imperial ? static_cast<float>(value) * 3.0f : static_cast<float>(value), decimals)) + u" " +
                       loc(imperial ? "ID_COMMON_METRIC_NEW_FEET" : "ID_COMMON_METRIC_DISTANCE");
            else if (kind == "time") out += widen(number_text(value, decimals)) + u" " + loc("ID_COMMON_METRIC_TIME");
            else if (kind == "f") out += widen(number_text(value, decimals));
            else if (kind == "d") out += widen(std::to_string(static_cast<long long>(value)));
            else out += widen(value_text);
            i = close;
        }
        return text(out);
    }
    if (object != "HUDComponents") return std::nullopt;
    if (method == "HOM_GetScore") return AptValue::of(data_.score);   // 0x8265FE70: d+12
    if (method == "HOM_GetMultiplier") return AptValue::of(0);         // 0x8265FED0: d+16, only zeroed
    if (method == "HOM_GetBonusScores") {                              // 0x8265FF30: 5 integers
        std::vector<AptValue> out;
        for (const int v : data_.bonus_scores) out.push_back(AptValue::of(v));
        return array(std::move(out));
    }
    if (method == "HOM_GetBonusData") {                                // 0x82660028: 5 floats, then 5 booleans (d+60..: whether the row shows anyway)
        std::vector<AptValue> out;
        for (const double v : data_.bonus_data) out.push_back(AptValue::of(v));
        for (int i = 0; i < 5; ++i) out.push_back(AptValue::of(i == 3 && data_.bail_time));
        return array(std::move(out));
    }
    if (method == "HOM_GetBonusCollisionData") {                       // 0x82660130: [cars d+68, DMOs d+76, d+84, pedestrians d+72, d+80 (always 0)]
        const auto count = [](const std::vector<int>& hit) { return AptValue::of(static_cast<int>(hit.size())); };
        return array({count(news_.cars), count(news_.props), AptValue::of(news_.tweak.has_value()), count(news_.people), AptValue::of(0)});
    }
    if (method == "HOM_GetBonusCollisionScore") {                      // 0x826601E8: cars, DMOs, the tweak's number, pedestrians, skaters; [" "] for an empty list
        const auto points = [&](const std::vector<int>& hit) {
            std::vector<AptValue> out;
            for (const int v : hit) out.push_back(AptValue::of(v));
            if (out.empty()) out.push_back(AptValue::of(" "));
            return array(std::move(out));
        };
        return array({points(news_.cars), points(news_.props), AptValue::of(news_.tweak.value_or(0)), points(news_.people), points({})});
    }
    return std::nullopt;
}
}
