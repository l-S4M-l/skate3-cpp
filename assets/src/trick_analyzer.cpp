// ==== trick analyzer ==== TU3's trick analyzer input side and trail geometry (trick_analyzer.hpp, research/TRICK_ANALYZER.md).
#include "skate3/assets/trick_analyzer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace skate3::assets {
namespace {

// 82694260 appending to `out` (the + 32 fixed_vector is only cleared by the reset 82694A30, so a second begun trick without
// a reset in between appends to the first trail).
void append_trail(const std::deque<std::array<float, 2>>& h, std::uint32_t now, std::uint32_t match_tick,
                  std::vector<std::array<float, 2>>& out) {
    const int end = static_cast<int>(std::min<std::size_t>(h.size(), TrickAnalyzerInput::kMaxSamples)); // v14
    // a3 = Simulation::mTick - 2, raised to the match tick: the trail starts 2 ticks after the match, or at it.
    const std::int64_t from = std::max<std::int64_t>(static_cast<std::int64_t>(now) - 2, match_tick);
    const int start = static_cast<int>(from - match_tick); // v17
    const auto at = [&](int i) -> const std::array<float, 2>& {
        if (i < start) i = start;          // indices below the start clamp to it, above the end to the last one
        else if (i >= end) i = end - 1;
        return h[static_cast<std::size_t>(i)];
    };
    float prev_x = 0.f, prev_y = 0.f; // v8 / v9 start at (0, 0)
    int still = 0;                    // HIDWORD(v7): counted, never reset
    for (int i = start; i < end; ++i) {
        if (out.size() >= TrickAnalyzerInput::kMaxSamples) break; // size >= 0xC8 (or spilled from the inline buffer)
        const auto& raw = h[static_cast<std::size_t>(i)];
        if (std::fabs(raw[0] - prev_x) < 0.01f && std::fabs(raw[1] - prev_y) < 0.01f && ++still >= 5) break;
        prev_x = raw[0];
        prev_y = raw[1];
        // ((((v[-1] + v[-2]) + v[0]) + v[+1]) + v[+2]) * 0.2f, in that order (fadds), x then y.
        std::array<float, 2> mean{};
        for (std::size_t c = 0; c < 2; ++c) {
            float sum = at(i - 1)[c] + at(i - 2)[c];
            sum = sum + at(i)[c];
            sum = sum + at(i + 1)[c];
            sum = sum + at(i + 2)[c];
            mean[c] = sum * 0.2f;
        }
        out.push_back(mean);
    }
}

} // namespace

bool TrickAnalyzerInput::tick(std::array<float, 2> sample, std::span<const std::string> right_stick_matches, bool enabled) {
    ++tick_;
    bool was_reset = false;
    // UpdateInput 826962D8: push_front, then each matcher's FindMatch.
    history_.push_front(sample);
    if (history_.size() > kHistory) history_.pop_back();
    for (const auto& pattern : right_stick_matches) {
        if (!enabled) break; // 826941B8
        if (pending_) { reset(); was_reset = true; }
        for (auto& slot : slots_)
            if (!slot.used) { slot = {pattern, tick_, true}; break; } // the first free slot; none free: dropped
    }
    // GameInputManager::Update after every player: 180 ticks after a trail, the reset.
    if (pending_) {
        if (pending_ticks_ < kClearTicks) ++pending_ticks_;
        else { reset(); was_reset = true; }
    }
    return was_reset;
}

std::optional<std::vector<std::array<float, 2>>> TrickAnalyzerInput::trick_begun(std::string_view trick, const Maps& maps,
                                                                                bool enabled) {
    if (!enabled || !maps) return std::nullopt;
    for (const auto& slot : slots_) { // 16 slots in order; empty ones are skipped
        if (!slot.used || !maps(slot.pattern, trick)) continue;
        append_trail(history_, tick_, slot.tick, samples_);
        pending_ = true; // + 4976
        return samples_;
    }
    return std::nullopt;
}

void TrickAnalyzerInput::reset() {
    pending_ = false;
    pending_ticks_ = 0;
    samples_.clear();
    slots_.fill({});
}

std::vector<std::array<float, 2>> TrickAnalyzerInput::trail(const std::deque<std::array<float, 2>>& history, std::uint32_t now,
                                                            std::uint32_t match_tick) {
    std::vector<std::array<float, 2>> out;
    append_trail(history, now, match_tick, out);
    return out;
}

std::vector<std::array<float, 4>> trick_analyzer_quads(std::span<const std::array<float, 2>> s) {
    std::vector<std::array<float, 4>> v;
    if (s.size() <= 1) return v;
    v.reserve(4 * s.size() - 4);
    const auto put = [&](const std::array<float, 2>& p, float dx) {
        const float x = p[0] * 50.f;
        v.push_back({dx < 0.f ? x - 2.f : x + 2.f, p[1] * 50.f, 0.f, 1.f});
    };
    // The oldest sample first: (x - 2, y), (x + 2, y); then for each newer one (x - 2), (x + 2) and, unless it is the newest,
    // (x + 2), (x - 2) again to open the next quad.
    std::size_t p = s.size() - 1;
    put(s[p], -1.f);
    put(s[p], 1.f);
    while (p-- > 0) {
        put(s[p], -1.f);
        put(s[p], 1.f);
        if (p == 0) break;
        put(s[p], 1.f);
        put(s[p], -1.f);
    }
    return v;
}

} // namespace skate3::assets
