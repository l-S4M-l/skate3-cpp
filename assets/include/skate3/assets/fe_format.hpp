// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// EA::Localizer::LocalizerManager::FormatString 8290C8A8 / 8290C9A0 for the game's texts with numbers in them ("Score {0:points} HoM
// Points", "Stay within {0:distance.1}", "{0:s}, your turn!"): "{N}" or "{N:type.P}" is replaced by argument N, P = digits after the point.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::assets {

// A number as the game prints it in English: ',' every three digits, '.', a half rounds up (FormatNumber 8290E178, FormatNumberInternal
// 8290E370; SetupNumberFormat 8290E680 reads the separators from ID_COMMON_NUMBER_FORMAT "XXX,XXX.XX").
inline std::string fe_number(double value, int decimals = 0) {
    double scale = 1.0;
    for (int i = 0; i < decimals; ++i) scale *= 10.0;
    std::string digits = std::to_string(static_cast<long long>(std::floor(std::abs(value) * scale + 0.5)));
    const auto places = static_cast<std::size_t>(decimals);
    if (digits.size() <= places) digits.insert(0, places + 1 - digits.size(), '0');
    auto point = digits.size() - places;
    if (decimals > 0) digits.insert(point, 1, '.');
    while (point > 3) digits.insert(point -= 3, 1, ',');
    return (value < 0 ? "-" : "") + digits;
}

// RECOVERED types (Initialize 8290BEB8, FEBackEnd 824FE054): d and points = a whole number, f = a number, distance = metres (units 0) or
// feet = metres x 3 with the unit (824FE848), time = seconds with the unit (824FE900); every other type, and an argument that is no
// number, as it is. A missing argument prints nothing. INFERRED: a type without its P prints one digit (TU3 then uses the P of an
// earlier text). shortcut: the unit words are the English ones, hand in a localizer when another language needs its own.
inline std::string fe_format(std::string_view text, const std::vector<std::string>& args, int units = 1) {
    std::string out;
    out.reserve(text.size() + 16);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '{') {
            const auto close = text.find('}', i);
            if (close != std::string_view::npos) {
                const auto inner = text.substr(i + 1, close - i - 1);
                const auto colon = inner.find(':');
                const auto index_text = inner.substr(0, colon);
                bool digits = !index_text.empty();
                for (const char c : index_text) digits = digits && c >= '0' && c <= '9';
                if (digits) {
                    const auto index = static_cast<std::size_t>(std::stoul(std::string(index_text)));
                    const auto type = colon == std::string_view::npos ? std::string_view{} : inner.substr(colon + 1);
                    const auto dot = type.find('.');
                    const auto kind = type.substr(0, dot);
                    const int places = dot != std::string_view::npos && dot + 1 < type.size() && type[dot + 1] >= '0' && type[dot + 1] <= '9' ? type[dot + 1] - '0' : 1;
                    if (index < args.size()) {
                        const auto& argument = args[index];
                        char* rest = nullptr;
                        const double value = std::strtod(argument.c_str(), &rest);
                        if (argument.empty() || *rest != '\0') out += argument;
                        else if (kind == "d" || kind == "points") out += fe_number(std::trunc(value));
                        else if (kind == "f") out += fe_number(value, places);
                        else if (kind == "distance") out += units ? fe_number(value * 3.0, places) + " ft" : fe_number(value, places) + " m";
                        else if (kind == "time") out += fe_number(value, places) + " s";
                        else out += argument;
                    }
                    i = close;
                    continue;
                }
            }
        }
        out += text[i];
    }
    return out;
}

// A distance on the score boxes, in the standings, the results and the statistics (8266AF68, 8265DF38, 826635F8, 825BCC10, 8296E218):
// "%.1f" metres first, then ID_COMMON_DISTANCE "{0:distance.1}", so in feet it goes up in steps of 0.3.
inline std::string fe_distance(double metres, int units) {
    char text[32];
    std::snprintf(text, sizeof text, "%.1f", (std::max)(0.0, metres));
    return fe_format("{0:distance.1}", {text}, units);
}

// UTF-16 (the localization tables) to UTF-8.
inline std::string fe_utf8(std::u16string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        std::uint32_t c = text[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < text.size()) c = 0x10000 + ((c - 0xD800) << 10) + (text[++i] - 0xDC00);
        if (c < 0x80) out += static_cast<char>(c);
        else if (c < 0x800) { out += static_cast<char>(0xC0 | (c >> 6)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { out += static_cast<char>(0xE0 | (c >> 12)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
        else { out += static_cast<char>(0xF0 | (c >> 18)); out += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); out += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); out += static_cast<char>(0x80 | (c & 0x3F)); }
    }
    return out;
}

} // namespace skate3::assets
