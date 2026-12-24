#include "skate3/anim/input/gesture.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/anim/input/native_math.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace skate3::anim::input {

// ---- gesture.rs -------------------------------------------------------------
namespace {
// VMX multiplies then adds; never contracted to FMA.
float distance_squared(std::array<float, 2> a, std::array<float, 2> b) {
    const float x = a[0] - b[0];
    const float y = a[1] - b[1];
    return x * x + y * y;
}
} // namespace

void GestureRecognizer::Node::tick(const GesturePattern& pattern, std::array<float, 2> sample, std::uint8_t maximum_misses) {
    if (!active) {
        const float d = distance_squared(pattern.points[0], sample);
        if (d <= pattern.tolerance_squared) *this = Node{true, false, 1, 1, 0, d};
    } else if (!complete) {
        const float d = distance_squared(pattern.points[next], sample);
        if (d <= pattern.tolerance_squared) {
            distance += d;
            elapsed = static_cast<std::uint16_t>((elapsed + 1) & 0x3ff);
            if (next + 1 == pattern.points.size()) {
                complete = true;
            } else {
                ++next;
                misses = 0;
            }
        } else {
            // Holding the first point does not age a pending gesture.
            if (next != 1 || distance_squared(pattern.points[0], sample) > pattern.tolerance_squared) {
                elapsed = static_cast<std::uint16_t>((elapsed + 1) & 0x3ff);
                misses = static_cast<std::uint8_t>((misses + 1) & 0x3f);
            }
            if (misses > maximum_misses) *this = Node{};
        }
    }
}

float GestureRecognizer::Node::score(std::size_t count) const {
    const float n = static_cast<float>(count);
    // The unusual two-sided 0.15 operation is present in 826972B8.
    const float clamp_mean = bits(0x3e19999a); // 0.15
    const float mean = std::fmin(std::fmax(distance, clamp_mean) / n, clamp_mean);
    return (n * n * n * n) / (mean * static_cast<float>(elapsed));
}

GestureRecognizer::GestureRecognizer(std::vector<GesturePattern> patterns) : patterns_(std::move(patterns)) {
    for (const auto& pattern : patterns_) {
        bool finite = true;
        for (const auto& point : pattern.points) finite = finite && std::isfinite(point[0]) && std::isfinite(point[1]);
        if (pattern.points.size() < 2 || pattern.points.size() > 15 || !std::isfinite(pattern.tolerance_squared) ||
            pattern.tolerance_squared < 0.0f || !finite)
            throw std::invalid_argument("invalid native gesture pattern " + pattern.name);
    }
    nodes_.assign(patterns_.size(), Node{});
}

std::optional<std::size_t> GestureRecognizer::held(std::array<float, 2> sample) {
    if (held_) {
        const auto& pattern = patterns_[*held_];
        if (distance_squared(pattern.points.back(), sample) > pattern.tolerance_squared) held_.reset();
    }
    return held_;
}

std::optional<GestureRecognition> GestureRecognizer::sample(std::array<float, 2> sample, RecognizerSettings settings) {
    if (refractory_) {
        std::fill(nodes_.begin(), nodes_.end(), Node{});
        refractory_ = false;
        return std::nullopt;
    }
    if (!has_previous_sample_) {
        has_previous_sample_ = true;
        return std::nullopt;
    }
    for (std::size_t i = 0; i < nodes_.size(); ++i) nodes_[i].tick(patterns_[i], sample, settings.maximum_misses);
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        if (nodes_[i].complete &&
            (!best || nodes_[i].score(patterns_[i].points.size()) > nodes_[*best].score(patterns_[*best].points.size())))
            best = i;
    }
    if (!best) return std::nullopt;
    const Node node = nodes_[*best];
    const float ratio = static_cast<float>(node.elapsed) / static_cast<float>(patterns_[*best].points.size());
    // 822249B4/82063B08 and 821E63E8/821E63EC.
    const float low = settings.difficulty == 2 ? bits(0x3fc00000) /* 1.5 */ : bits(0x3fe00000) /* 1.75 */;
    const float high = settings.difficulty == 2 ? bits(0x40400000) /* 3.0 */ : bits(0x408ccccd) /* 4.4 */;
    float strength;
    if (ratio <= low) {
        strength = 1.0f;
    } else if (ratio >= high) {
        strength = 0.0f;
    } else {
        const float slope = 1.0f / (low - high);
        strength = std::fma(slope, ratio, -(slope * high));
    }
    refractory_ = true;
    held_ = *best;
    return GestureRecognition{*best, strength, node.distance, static_cast<float>(node.elapsed)};
}

// ---- gesture_patterns.rs ----------------------------------------------------
namespace {
// Rust str::split_whitespace: Unicode White_Space code points.
bool is_white_space(std::uint32_t c) {
    return (c >= 0x09 && c <= 0x0D) || c == 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// Strict UTF-8 decoding of one scalar at `i` (std::str::from_utf8 rules);
// returns the scalar and advances `i`, or throws.
std::uint32_t decode_utf8(std::string_view text, std::size_t& i) {
    const auto byte = [&](std::size_t at) { return static_cast<std::uint8_t>(text[at]); };
    const std::uint8_t lead = byte(i);
    if (lead < 0x80) {
        ++i;
        return lead;
    }
    std::size_t length;
    std::uint32_t c;
    std::uint8_t low = 0x80, high = 0xBF;
    if (lead >= 0xC2 && lead <= 0xDF) { length = 2; c = lead & 0x1Fu; }
    else if (lead >= 0xE0 && lead <= 0xEF) {
        length = 3; c = lead & 0x0Fu;
        if (lead == 0xE0) low = 0xA0;
        if (lead == 0xED) high = 0x9F;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        length = 4; c = lead & 0x07u;
        if (lead == 0xF0) low = 0x90;
        if (lead == 0xF4) high = 0x8F;
    } else {
        throw std::invalid_argument("PAT text is not valid UTF-8");
    }
    if (i + length > text.size()) throw std::invalid_argument("PAT text is not valid UTF-8");
    for (std::size_t k = 1; k < length; ++k) {
        const std::uint8_t b = byte(i + k);
        if (b < (k == 1 ? low : 0x80) || b > (k == 1 ? high : 0xBF)) throw std::invalid_argument("PAT text is not valid UTF-8");
        c = (c << 6) | (b & 0x3Fu);
    }
    i += length;
    return c;
}

std::vector<std::string_view> split_whitespace(std::string_view line) {
    std::vector<std::string_view> words;
    std::size_t i = 0, start = 0;
    bool in_word = false;
    while (i < line.size()) {
        const std::size_t at = i;
        const std::uint32_t c = decode_utf8(line, i);
        if (is_white_space(c)) {
            if (in_word) words.push_back(line.substr(start, at - start));
            in_word = false;
        } else if (!in_word) {
            in_word = true;
            start = at;
        }
    }
    if (in_word) words.push_back(line.substr(start));
    return words;
}

bool ascii_iequal(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
        if (lower(a[i]) != lower(b[i])) return false;
    }
    return true;
}

bool is_digit(char c) { return c >= '0' && c <= '9'; }

// Rust `str::parse::<f32>`: [+-] then inf/infinity/nan (any case) or
// digits[.digits][(e|E)[+-]digits] with at least one mantissa digit;
// correctly rounded (overflow -> infinity, underflow -> signed zero).
std::optional<float> parse_rust_f32(std::string_view text) {
    if (text.empty()) return std::nullopt;
    bool negative = false;
    std::string_view rest = text;
    if (rest[0] == '+' || rest[0] == '-') {
        negative = rest[0] == '-';
        rest.remove_prefix(1);
    }
    if (ascii_iequal(rest, "inf") || ascii_iequal(rest, "infinity"))
        return negative ? -INFINITY : INFINITY;
    if (ascii_iequal(rest, "nan")) return NAN;
    std::size_t i = 0, digits = 0;
    while (i < rest.size() && is_digit(rest[i])) ++i, ++digits;
    if (i < rest.size() && rest[i] == '.') {
        ++i;
        while (i < rest.size() && is_digit(rest[i])) ++i, ++digits;
    }
    if (digits == 0) return std::nullopt;
    if (i < rest.size() && (rest[i] == 'e' || rest[i] == 'E')) {
        ++i;
        if (i < rest.size() && (rest[i] == '+' || rest[i] == '-')) ++i;
        std::size_t exponent_digits = 0;
        while (i < rest.size() && is_digit(rest[i])) ++i, ++exponent_digits;
        if (exponent_digits == 0) return std::nullopt;
    }
    if (i != rest.size()) return std::nullopt;
    const std::string canonical = (negative ? "-" : "") + std::string(rest);
    const char* first = canonical.data();
    const char* last = first + canonical.size();
    float value = 0.0f;
    const auto result = std::from_chars(first, last, value, std::chars_format::general);
    if (result.ptr != last) return std::nullopt;
    if (result.ec == std::errc::result_out_of_range) {
        // Out of binary32 range: overflow (Rust: infinity) when the leading
        // nonzero digit has decimal exponent >= 0, else underflow (signed zero).
        const std::size_t exponent_at = rest.find_first_of("eE");
        const std::string_view mantissa = rest.substr(0, exponent_at);
        long long exponent = 0;
        if (exponent_at != std::string_view::npos) {
            std::size_t k = exponent_at + 1;
            const bool exponent_negative = rest[k] == '-';
            if (rest[k] == '+' || rest[k] == '-') ++k;
            for (; k < rest.size(); ++k) exponent = std::min(exponent * 10 + (rest[k] - '0'), 1'000'000'000'000LL);
            if (exponent_negative) exponent = -exponent;
        }
        const std::size_t point = mantissa.find('.');
        const long long integer_digits = static_cast<long long>(point == std::string_view::npos ? mantissa.size() : point);
        long long position = 0, leading = 0;
        bool nonzero = false;
        for (const char c : mantissa) {
            if (c == '.') continue;
            if (c != '0') {
                leading = position;
                nonzero = true;
                break;
            }
            ++position;
        }
        if (nonzero && integer_digits - 1 - leading + exponent >= 0) return negative ? -INFINITY : INFINITY;
        return negative ? -0.0f : 0.0f;
    }
    if (result.ec != std::errc{}) return std::nullopt;
    return value;
}
} // namespace

std::vector<GesturePattern> parse_gesture_patterns(std::string_view source) {
    std::vector<GesturePattern> patterns;
    std::optional<float> tolerance;
    std::size_t line_number = 0;
    std::size_t position = 0;
    while (position <= source.size()) {
        const std::size_t newline = source.find('\n', position);
        const std::size_t end = newline == std::string_view::npos ? source.size() : newline;
        std::string_view line = source.substr(position, end - position);
        position = end + 1;
        ++line_number;
        if (newline == std::string_view::npos && line.empty()) break;
        if (const std::size_t comment = line.find("//"); comment != std::string_view::npos) line = line.substr(0, comment);
        const auto words = split_whitespace(line);
        if (words.empty()) continue;
        const auto fail = [&] {
            return std::invalid_argument("invalid PAT directive at line " + std::to_string(line_number));
        };
        const auto number = [&](std::size_t index) {
            if (index >= words.size()) throw fail();
            const auto value = parse_rust_f32(words[index]);
            if (!value || !std::isfinite(*value)) throw fail();
            return *value;
        };
        const std::string_view directive = words[0];
        if (directive == "global_tolerance_dist" && words.size() == 2) {
            const float v = number(1);
            tolerance = v * v;
        } else if ((directive == "global_tolerance_time" || directive == "global_tolerance_speed" ||
                    directive == "global_anticipation_delay" || directive == "tolerance_time") &&
                   words.size() == 2) {
            (void)number(1); // read but not stored natively
        } else if (directive == "pattern" && words.size() == 2) {
            if (!tolerance) throw std::invalid_argument("PAT lacks global_tolerance_dist");
            patterns.push_back({std::string(words[1]), {}, *tolerance});
        } else if (directive == "tolerance_dist" && words.size() == 2) {
            const float v = number(1);
            if (patterns.empty()) throw fail();
            patterns.back().tolerance_squared = v * v;
        } else if (directive == "coord" && words.size() == 3) {
            const std::array<float, 2> point{number(1), number(2)};
            if (patterns.empty()) throw fail();
            patterns.back().points.push_back(point);
        } else {
            // Polar or modified directives are refused, not approximated.
            throw fail();
        }
    }
    (void)GestureRecognizer(patterns); // native recogniser validation
    return patterns;
}

std::vector<GesturePattern> load_gesture_patterns(const std::filesystem::path& path) {
    skate3::io::ifstream in(path, std::ios::binary);
    if (!in) throw std::invalid_argument("Cannot read " + path.string());
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    try {
        // read_to_string: the whole file must be valid UTF-8.
        for (std::size_t i = 0; i < text.size();) (void)decode_utf8(text, i);
        return parse_gesture_patterns(text);
    } catch (const std::invalid_argument& error) {
        throw std::invalid_argument(path.string() + ": " + error.what());
    }
}

// ---- gesture_input.rs -------------------------------------------------------
GestureInput::GestureInput(std::vector<std::pair<unsigned, std::vector<GesturePattern>>> recognizers,
                           std::array<std::uint8_t, 2> maximum_misses)
    : maximum_misses_(maximum_misses) {
    for (auto& [stick, patterns] : recognizers) {
        if (stick > 1) throw std::invalid_argument("Gesture recogniser stick must be 0 or 1");
        recognizers_.emplace_back(stick, GestureRecognizer(std::move(patterns)));
    }
}

GestureInput GestureInput::load(const std::filesystem::path& joystick_dir, std::array<std::uint8_t, 2> maximum_misses) {
    std::vector<std::pair<unsigned, std::vector<GesturePattern>>> recognizers;
    for (const auto& [stick, file] : stock_gesture_files)
        recognizers.emplace_back(stick, load_gesture_patterns(joystick_dir / std::string(file)));
    return GestureInput(std::move(recognizers), maximum_misses);
}

bool gesture_permitted(std::string_view name, std::uint32_t flags, std::uint32_t state, const IntentMap& ag) {
    const auto bit = [&](unsigned n) { return (flags & (1u << n)) != 0; };
    const auto member = [&](std::initializer_list<std::string_view> names) {
        return std::any_of(names.begin(), names.end(), [&](std::string_view n) { return ascii_iequal(n, name); });
    };
    if (bit(5) && member({"FingerFlip", "FS_Varial", "BS_Varial"})) return false;
    if (bit(4) && (state == 200 || state == 201 ||
                   member({"L_F_Kickflip", "L_B_Kickflip", "L_F_Heelflip", "L_B_Heelflip", "L_FS_Shuvit", "L_BS_Shuvit"})))
        return false;
    if (member({"FrontFlip", "BackFlip"}) &&
        (!(ag.contains("RightAirGrab") || ag.contains("LeftAirGrab")) || ag.contains("LeftPush") ||
         ag.contains("RightPush") || bit(3)))
        return false;
    if (bit(8) && member({"SlideFs180", "SlideBs180"})) return false;
    if (bit(12) && !member({"Ollie", "Kickflip", "Heelflip", "Hardflip", "InwardHeelflip", "VarialKickflip",
                            "VarialHeelflip", "PopShuvit", "FSPopShuvit", "360PopShuvit", "FS360PopShuvit"}))
        return false;
    return true;
}

std::vector<GestureEvent> GestureInput::publish(std::array<std::array<float, 2>, 2> axes, std::uint32_t difficulty,
                                                std::uint32_t flags, std::uint32_t physical_state, IntentMap& ag,
                                                std::vector<PublishedIntent>& published) {
    // Native manager negates mapped Y; component deadzone 0.1 from 820641A8
    // (82F75F60), separate from cInputMap's own deadzones.
    // ==== skate3-phys ==== the 1/127 steps measured here (recomp trace watch gesture_rx / ry, recordings
    // tu3-20261031-101555 / 101712: 0.3187 -> 40/127, -0.3433 -> -43/127, 0.99997 -> 126/127) are the whole pad line's
    // PlayerInputData Pack 828E1F98 / Unpack 828E2260 round trip, now applied once in PadInput::tick
    // (player_input_round_trip). The axes arrive already stepped; stepping them again here could drop a step.
    std::array<std::array<float, 2>, 2> samples{};
    for (std::size_t s = 0; s < 2; ++s) {
        const std::array<float, 2> raw{axes[s][0], -axes[s][1]};
        for (std::size_t c = 0; c < 2; ++c) samples[s][c] = std::fabs(raw[c]) < bits(0x3dcccccd) ? 0.0f : raw[c];
    }
    samples_ = samples; // ==== trick analyzer ====
    std::vector<GestureEvent> events;
    bool held = false;
    for (const unsigned stick : {1u, 0u}) {
        // Held checks precede *all* matches on this stick.
        for (auto& [owner, recognizer] : recognizers_) {
            if (owner != stick) continue;
            if (const auto index = recognizer.held(samples[stick])) {
                if (held_pattern_ && ascii_iequal(*held_pattern_, recognizer.patterns()[*index].name)) held = true;
            }
        }
        for (auto& [owner, recognizer] : recognizers_) {
            if (owner != stick) continue;
            if (const auto result = recognizer.sample(samples[stick], {maximum_misses_[stick], difficulty})) {
                const std::string& name = recognizer.patterns()[result->pattern].name;
                // The listener retains only these four hold-capable events.
                if (name == "Kickflip" || name == "Heelflip" || name == "N_Kickflip" || name == "N_Heelflip")
                    held_pattern_ = name;
                events.push_back({stick, name, result->strength});
            }
        }
    }
    if (held) {
        ag.insert("HoldPattern", 1.0f);
        published.push_back({"HoldPattern", 1.0f});
    }
    for (const auto& event : events) {
        if (!gesture_permitted(event.name, flags, physical_state, ag)) continue;
        ag.insert("Trick", 1.0f);
        ag.insert(event.name, 1.0f);
        published.push_back({"Trick", 1.0f});
        published.push_back({event.name, 1.0f});
        // The Fill's 82455030 is hash_map::insert (82472CD0 leaves a present key alone): with two flicks in one tick (a nollie
        // 360 inward heel and a Fingerflip) the graph reads the first one's speed.
        if (!ag.contains("GestureSpeed")) {
            ag.insert("GestureSpeed", event.strength);
            published.push_back({"GestureSpeed", event.strength});
        }
    }
    return events;
}

} // namespace skate3::anim::input
