#pragma once
// Flick-it gestures: PAT patterns, the TU3 recogniser, the gesture listener
// and the gesture -> trick mapping consumed by the ActionGraph.
// Port of skate-core input/gesture.rs, skate-data gesture_patterns.rs and
// skate-game input/{gesture_input,gesture_catalog,gesture_mapping,
// gesture_mapping_data}.rs. Provenance: RECOVERED per reference; addresses
// are the reference's citations. Independent of skate3::research (src/gesture.cpp).
#include "skate3/anim/input/intent_map.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace skate3::anim::input {

// ---- gesture.rs: recogniser 82697168 / 826972B8 / 826974A8 ----------------
// Points are in PAT authoring order; native 82696B18 pushes them to the front
// of a ring and the matcher walks it backwards (equivalent indexing here).
struct GesturePattern {
    std::string name;
    std::vector<std::array<float, 2>> points;
    float tolerance_squared{};
    bool operator==(const GesturePattern&) const = default;
};

struct RecognizerSettings {
    std::uint8_t maximum_misses{}; // recognizer config byte 33; owner-supplied
    std::uint32_t difficulty{};    // 2 selects 822249B4/82063B08, else 821E63E8/821E63EC
};

struct GestureRecognition {
    std::size_t pattern{};
    float strength{}, distance{}, elapsed{};
    bool operator==(const GestureRecognition&) const = default;
};

class GestureRecognizer {
public:
    // Throws std::invalid_argument for 2..15 points violated, a non-finite or
    // negative squared tolerance or a non-finite coordinate.
    explicit GestureRecognizer(std::vector<GesturePattern> patterns);
    const std::vector<GesturePattern>& patterns() const { return patterns_; }
    // 826962D8 held check, before recognition: native point zero is the final
    // authored coordinate (82699738 push-front).
    std::optional<std::size_t> held(std::array<float, 2> sample);
    std::optional<GestureRecognition> sample(std::array<float, 2> sample, RecognizerSettings settings);

private:
    struct Node {
        bool active{}, complete{};
        std::size_t next{};
        std::uint16_t elapsed{};
        std::uint8_t misses{};
        float distance{};
        void tick(const GesturePattern& pattern, std::array<float, 2> sample, std::uint8_t maximum_misses);
        float score(std::size_t count) const;
    };
    std::vector<GesturePattern> patterns_;
    std::vector<Node> nodes_;
    bool has_previous_sample_{};
    bool refractory_{};
    std::optional<std::size_t> held_;
};

// ---- gesture_patterns.rs: PAT data consumed by 82696B18 --------------------
// Directives: global_tolerance_dist (squared), pattern, tolerance_dist
// (squared), coord; global_tolerance_time/speed, global_anticipation_delay and
// tolerance_time are parsed but not stored. Anything else (polar/modified
// forms) is refused. Numbers follow Rust f32 parsing (correctly rounded,
// optional sign, inf/nan rejected as non-finite). Throws std::invalid_argument.
std::vector<GesturePattern> parse_gesture_patterns(std::string_view text);
// Reads the file (must be valid UTF-8, as read_to_string) and parses it.
std::vector<GesturePattern> load_gesture_patterns(const std::filesystem::path& path);

// ---- gesture_catalog.rs: membership 82BA10C0 -> 82BA07F0 -------------------
// Catalog built by 82B98DB8 -> 82B98F70 (270 map inserts). PAT paths do not
// define these groups. Enumerator order is the table order.
enum class GestureGroup : std::uint8_t { Square, Nose, Tail, Nose90, Tail90, NoseN90, TailN90 };
// 82BA0F78: case-sensitive constructor comparisons ("Square", "Nose", "Tail",
// "90Nose", "90Tail", "N90Nose", "N90Tail"); throws std::invalid_argument.
GestureGroup parse_gesture_group(std::string_view name);
// HasGestureIntent: key presence only, never the value. All seven maps hold
// the same 30 unrotated keys; each rotated map adds its own 15.
bool gesture_group_has_intent(GestureGroup group, const IntentMap& action_intents);

// ---- gesture_mapping.rs: GestureTrickMapping 82BA07F0 ----------------------
struct GestureMappingRow {
    std::string_view gesture, normal, mirrored;
    std::uint32_t dark_catch_category;
};
std::span<const GestureMappingRow> gesture_mapping_table(GestureGroup group);
// Selection over hash buckets (sum of the six intent-key words mod 43, the
// greatest prime <= 46 of 82BC0D90; rows prepended by 82BC1BE8, ascending
// buckets). DarkCatch and DontMirrorTrick are presence tests.
// VERIFIED in the 82BA07F0 listing: group ordinal -> map offset (0 +11352,
// 1 +0, 2 +1892, 3 +3784, 4 +5676, 5 +7568, 6 +9460), iteration over buckets
// in ascending order and chain order within a bucket, first present key wins.
// The bucket count/hash (82BC0D90/82BC1BE8) and the table contents are
// RECOVERED per reference.
std::optional<std::string_view> select_trick(GestureGroup group, const IntentMap& action_intents, bool mirrored);

// One motion-intent map write requested by CreateTrickIntentFromGesture,
// applied by the host in order (Set inserts, Remove erases).
struct MotionIntentWrite {
    enum class Kind : std::uint8_t { Set, Remove };
    Kind kind{};
    std::string name;
    float value{};
    bool operator==(const MotionIntentWrite&) const = default;
};

// CreateTrickIntentFromGesture 82BA1C30..2228 instance state.
class TrickFromGesture {
public:
    // Begin: selects through the mapping; `override_name` replaces the selected
    // name, AG "Underflip" prefixes "U_"; Kickflip/Heelflip/N_Kickflip/
    // N_Heelflip get their Hold successor. No selection writes nothing.
    std::vector<MotionIntentWrite> begin(GestureGroup group, std::optional<std::string_view> override_name,
                                         const IntentMap& action_intents, bool mirrored);
    // The first update retains the launch intent; later updates swap it for
    // the successor (when there is one).
    std::vector<MotionIntentWrite> update();
    // Removes DarkCatch, then the successor and the selected name.
    std::vector<MotionIntentWrite> end() const;
    const std::optional<std::string>& selected() const { return selected_; }

private:
    bool first_update_{true};
    std::optional<std::string> selected_;
    std::optional<std::string_view> successor_;
};

// ---- gesture_input.rs: GameInputManager 82696030/826962D8 -> listener
// 8259B878/8259B9D0 -> Fill 8259B1F0..B7D8 --------------------------------
struct GestureEvent {
    unsigned stick{};
    std::string name;
    float strength{};
    bool operator==(const GestureEvent&) const = default;
};
// Published AG intent (name, value) in insertion order.
struct PublishedIntent {
    std::string name;
    float value{};
    bool operator==(const PublishedIntent&) const = default;
};

// Stock PAT files in constructor 82695A68 insertion order with their stick.
inline constexpr std::array<std::pair<unsigned, std::string_view>, 7> stock_gesture_files{{
    {1u, "skater.pat"}, {1u, "skater90.pat"}, {1u, "skaterN90.pat"}, {1u, "skater_air.pat"},
    {1u, "skater_fingerflip.pat"}, {0u, "skaterls.pat"}, {0u, "skaterstep.pat"}}};
// DATA, not code: Attribulator recognizer left_stick/right_stick field
// NumTicksPatternNotInRangeBeforeCulling (layout byte +0x21) in the retail
// db.big = 10 (research/GESTURES.md; re-read by the Rust differential).
inline constexpr std::uint8_t retail_recognizer_maximum_misses = 10;

class GestureInput {
public:
    // `recognizers`: (stick, patterns) in 82695A68 order. `maximum_misses`
    // indexed by stick (0 left_stick, 1 right_stick record).
    GestureInput(std::vector<std::pair<unsigned, std::vector<GesturePattern>>> recognizers,
                 std::array<std::uint8_t, 2> maximum_misses);
    // Loads the seven stock files from `joystick_dir` (private/stock/data/joystick).
    static GestureInput load(const std::filesystem::path& joystick_dir, std::array<std::uint8_t, 2> maximum_misses);

    // One gameplay tick. `axes` are the mapped stick actions [[LX, LY], [RX, RY]]
    // (Derived words 7..10); Y is negated and |v| < 0.1 (820641A8 via 82F75F60)
    // zeroed per component. Held checks precede all matches on each stick,
    // stick 1 first. Publishes HoldPattern, then per permitted recognition
    // Trick, the pattern name and GestureSpeed into `ag` and `published`.
    // `flags` is actor+1908, `physical_state` the filtered state (state_16).
    // Returns every recognition (permitted or not) for diagnostics.
    std::vector<GestureEvent> publish(std::array<std::array<float, 2>, 2> axes, std::uint32_t difficulty,
                                      std::uint32_t flags, std::uint32_t physical_state, IntentMap& ag,
                                      std::vector<PublishedIntent>& published);

    const std::vector<std::pair<unsigned, GestureRecognizer>>& recognizers() const { return recognizers_; }
    const std::optional<std::string>& held_pattern() const { return held_pattern_; }
    // ==== trick analyzer ==== the last publish's samples per stick ([0] left, [1] right): Y negated, dead zone applied, as
    // PlayerInput::UpdateInput 826962D8 push_fronts them into mSticksInputHistory.
    const std::array<std::array<float, 2>, 2>& samples() const { return samples_; }

private:
    std::array<std::array<float, 2>, 2> samples_{};
    std::vector<std::pair<unsigned, GestureRecognizer>> recognizers_;
    std::array<std::uint8_t, 2> maximum_misses_;
    // Only Kickflip/Heelflip/N_Kickflip/N_Heelflip are retained; never cleared.
    std::optional<std::string> held_pattern_;
};

// gesture_input.rs `permitted`: actor/state gates on a recognised name.
bool gesture_permitted(std::string_view name, std::uint32_t flags, std::uint32_t physical_state, const IntentMap& ag);

} // namespace skate3::anim::input
