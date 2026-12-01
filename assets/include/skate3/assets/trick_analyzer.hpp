#pragma once
// ==== trick analyzer ==== Learn > On Screen Help > Trick Analyzer: the input side TU3 keeps inside Sk8::Input::GameInputManager
// (the object at GameInputManager + 112) and the stick-trail geometry of TrickAnalyzerHUDData. research/TRICK_ANALYZER.md has the
// addresses and the R / I / P labels. Nothing here draws; TrickAnalyzerHud (pause_submenus.hpp) is the HUD component.
//
// RECOVERED (TU3 code):
// - GameInputManager::Update 82696030 runs PlayerInput::UpdateInput 826962D8 once per game tick, right stick first, with
//   (x, -y) (Y negated) after a per-component dead zone; UpdateInput push_fronts the sample into mSticksInputHistory (an
//   eastl::ring_buffer of 0xC9 slots = 200 samples, index 0 = newest, PlayerInput ctor 82695650).
// - On every right-stick recogniser match (Matcher::FindMatch) of the UI player while the analyzer is on (826941B8: Game
//   Settings +0x9F), UpdateInput first resets the analyzer if a trail is pending (82694A30), then stores the match in the
//   first free of 16 slots: the pattern, the match tick (Simulation::mTick) and the matcher. A full table drops the match.
// - cMsgTrickBegun (0x714CAED3, PhysOutModule_MissionSystem::GenerateScoringMessages 82DF0878, one per begun scorable) is
//   handled by 82693EA0: the first slot whose pattern maps, in any of the 7 GestureTrickMapping groups, to the begun trick's
//   native identifier (normal or mirrored name, case-insensitive: hash of the lowercase names) gives the trail 82694260.
// - 82694260: from history index max(tick - 2, match tick) - match tick, older samples (increasing index) up to
//   min(history size, 200); each output is the 5-tap mean (indices clamped to [start, end - 1]) of x and of y; stops when
//   the raw sample has stayed within 0.01 of the previous raw sample (both axes; the first compares with (0, 0)) 5 times in
//   total, or after 200 outputs. Output order: newest first.
// - GameInputManager::Update: once a trail is pending, 180 more ticks, then the reset 82694A30 (slots, samples, the HUD data).
// - TrickAnalyzerHUDData::SetTrick 8266B560 turns the samples into a quad list (4 * n - 4 vertices, oldest sample first),
//   x * 50 -+ 2 and y * 50 in the trickanalyzer control's local units.
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::assets {

class TrickAnalyzerInput {
public:
    static constexpr std::size_t kHistory = 200;   // ring_buffer 0xC9 slots
    static constexpr std::size_t kSlots = 16;      // GameInputManager + 112 + 4592, 16-byte records
    static constexpr std::size_t kMaxSamples = 200; // the fixed_vector at + 32 (inline capacity 0xC8)
    static constexpr int kClearTicks = 180;         // GameInputManager::Update, + 5092 counter

    // Does gesture pattern `gesture` map to native trick identifier `trick` (normal or mirrored, any group)?
    using Maps = std::function<bool(std::string_view gesture, std::string_view trick)>;

    // One game tick of the UI player, in GameInputManager::Update order: the right stick `sample` as the recogniser saw it
    // (dead zone applied, Y negated), the pattern names the right-stick recognisers matched this tick and the analyzer setting.
    // Returns true when the analyzer was reset this tick (the HUD data must be cleared: 8266B4D8 then MakeDirty).
    bool tick(std::array<float, 2> sample, std::span<const std::string> right_stick_matches, bool enabled);
    // cMsgTrickBegun for the UI player (82693EA0), handled after this tick's input. `trick` is the native identifier
    // (0x820862A8 table = the scoring_trick name). The trail samples when a recorded gesture maps to it (newest first;
    // may hold fewer than 2), nullopt when the analyzer is off or no slot maps (nothing changes then).
    std::optional<std::vector<std::array<float, 2>>> trick_begun(std::string_view trick, const Maps& maps, bool enabled);
    void reset();                                  // 82694A30 (input side)

    bool pending() const { return pending_; }      // + 4976
    std::uint32_t now() const { return tick_; }
    const std::deque<std::array<float, 2>>& history() const { return history_; }

    // 82694260 on an explicit history (newest first): exposed for the unit tests.
    static std::vector<std::array<float, 2>> trail(const std::deque<std::array<float, 2>>& history, std::uint32_t now,
                                                   std::uint32_t match_tick);

private:
    struct Slot { std::string pattern; std::uint32_t tick = 0; bool used = false; };
    std::deque<std::array<float, 2>> history_;     // the UI player's right-stick history (index 0 = newest)
    std::array<Slot, kSlots> slots_{};
    std::vector<std::array<float, 2>> samples_;    // + 32: the trail handed to SetTrick (cleared only by the reset)
    bool pending_ = false;
    int pending_ticks_ = 0;
    std::uint32_t tick_ = 0;                       // Simulation::mTick (one per game tick)
};

// TrickAnalyzerHUDData::SetTrick 8266B560: the quad list of a trail (samples newest first). Each vertex is (x, y, 0, 1).
// Fewer than 2 samples give no list (SetTrick then keeps the previous one).
std::vector<std::array<float, 4>> trick_analyzer_quads(std::span<const std::array<float, 2>> samples);

} // namespace skate3::assets
