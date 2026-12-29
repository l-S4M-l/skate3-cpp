#pragma once
// ==== replay sound ==== (from the Community Edition 62053f05; user 2026-12-20: "replays dont play audio") The Replay Editor plays the game's own sound
// at its playhead. TU3 records the audio presentation with the frames; here the sound is rendered from the live game state (the
// audio engine's voices, the AEMS / contact / grain streams), so what is rendered while the game records goes into a ring on the
// RECORDING's clock (48 kHz frames that pass only while replay frames are captured: a pause or the editor costs no ring), and each
// captured frame's place in the recording (ReplayRecorder's clock, in 1/60 s ticks) is marked on that clock. In the editor, while the playhead runs at 1x forward over this game's own
// recording, a stream of its own plays the ring from the playhead's place; the held game's world voices are gated off meanwhile
// (main.cpp set_world_open). Music and the world ambience are not recorded (the engine's host sources): they play on live.
// HOST: no sound at other speeds or in reverse. A challenge's reel plays it as well (main.cpp, ReplayTreatment).
#include "rwac/plugins/iir2.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <mutex>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::audio {

// The recording: stereo PCM16 on the recording clock and the recording's ticks marked on it. Times (seconds, any steady origin) are
// passed in, for the tests; not thread-safe (ReplaySound locks).
class ReplaySoundTrack {
public:
    static constexpr double kRate = 48000.0;
    static constexpr double kGap = 0.25; // no frame captured for longer: the game is held, the clock stops
    // 2 min of stereo PCM16 (~23 MB once the game records): the 90 s ReplayRecorder keeps, which play longer in slow motion.
    static constexpr std::size_t kSpan = 48000u * 120u;
    explicit ReplaySoundTrack(std::size_t span = kSpan) : span_(span) {}

    // A captured replay frame at `tick` (the recording's clock x 60) at `now`.
    void mark(double tick, double now) {
        if (!marks_.empty() && tick < marks_.back().tick) clear(); // the recording began again (a new scene, the editor left)
        if (last_mark_) clock_ += now - *last_mark_ < kGap ? (now - *last_mark_) * kRate : kRate / 60.0; // back from a hold: one frame on
        last_mark_ = now;
        if (marks_.empty() || tick > marks_.back().tick) marks_.push_back({tick, clock_});
        while (marks_.size() > 2 && marks_[1].at < clock_ - static_cast<double>(span_)) marks_.pop_front();
    }
    // A continuous stream's block as its producer writes it, rendered from the game state of `now`.
    void feed(const void* stream, const std::int16_t* pcm, std::size_t frames, int channels, double now) {
        if (!last_mark_ || now - *last_mark_ >= kGap || channels < 1) return; // not recording
        const double at = clock_ + (std::max)(0.0, now - *last_mark_) * kRate;
        auto& c = cursors_[stream];
        // A producer keeps its queue full: what it writes now is heard a queue's length later, so its cursor runs that far ahead of
        // the clock (`lead`, learnt as it goes); the block goes in at cursor - lead, the time of the state it was rendered from.
        if (!c.started || std::abs(c.cursor - c.lead - at) > 0.3 * kRate) { c.cursor = at + c.lead; c.started = true; }
        c.lead += (std::clamp(c.cursor - at, 0.0, kRate / 4) - c.lead) * 0.05;
        write(static_cast<std::int64_t>(std::llround(c.cursor - c.lead)), pcm, frames, channels);
        c.cursor += static_cast<double>(frames);
    }
    // The clock at a tick, between the marks; none outside them.
    std::optional<double> clock_at(double tick) const {
        if (marks_.empty() || tick < marks_.front().tick || tick > marks_.back().tick) return std::nullopt;
        const auto hi = std::lower_bound(marks_.begin(), marks_.end(), tick, [](const Mark& m, double t) { return m.tick < t; });
        if (hi == marks_.begin()) return hi->at;
        const auto lo = hi - 1;
        const double f = (tick - lo->tick) / (hi->tick - lo->tick);
        return lo->at + (hi->at - lo->at) * f;
    }
    // `frames` stereo frames from clock frame `from` into `lr`; silence where the ring holds nothing.
    void read(std::int64_t from, std::int16_t* lr, std::size_t frames) const {
        const std::int64_t low = hi_ - static_cast<std::int64_t>(span_);
        for (std::size_t i = 0; i < frames; ++i) {
            const std::int64_t p = from + static_cast<std::int64_t>(i);
            const bool held = !ring_.empty() && p >= 0 && p >= low && p < hi_;
            const std::size_t r = held ? static_cast<std::size_t>(p % static_cast<std::int64_t>(span_)) * 2 : 0;
            lr[i * 2] = held ? ring_[r] : 0;
            lr[i * 2 + 1] = held ? ring_[r + 1] : 0;
        }
    }
    void clear() { marks_.clear(); cursors_.clear(); last_mark_.reset(); clock_ = 0; hi_ = 0; std::fill(ring_.begin(), ring_.end(), std::int16_t{0}); }

private:
    struct Mark { double tick, at; };
    struct Cursor { double cursor{}, lead{}; bool started{}; };
    std::size_t span_;
    std::vector<std::int16_t> ring_; // stereo frames, clock frame p at p % span_
    std::int64_t hi_{};              // the clock frame after the last one written
    std::deque<Mark> marks_;
    std::unordered_map<const void*, Cursor> cursors_;
    std::optional<double> last_mark_;
    double clock_{};

    static std::int16_t add(std::int16_t a, float b) { return static_cast<std::int16_t>(std::clamp(static_cast<float>(a) + b, -32768.f, 32767.f)); }
    void write(std::int64_t place, const std::int16_t* pcm, std::size_t frames, int channels) {
        if (ring_.empty()) ring_.assign(span_ * 2, 0);
        const std::int64_t span = static_cast<std::int64_t>(span_), end = place + static_cast<std::int64_t>(frames);
        for (std::int64_t q = (std::max)(hi_, end - span); q < end; ++q) { const auto r = static_cast<std::size_t>(q % span) * 2; ring_[r] = ring_[r + 1] = 0; }
        hi_ = (std::max)(hi_, end);
        for (std::int64_t p = (std::max)({place, hi_ - span, std::int64_t{0}}); p < end; ++p) {
            const std::int16_t* f = pcm + static_cast<std::size_t>(p - place) * static_cast<std::size_t>(channels);
            float l = f[0], r = channels > 1 ? f[1] : f[0];
            if (channels >= 6) { l += 0.707f * (f[2] + f[4]); r += 0.707f * (f[2] + f[5]); } // FL FR FC LFE BL BR, as AudioCapture folds
            const auto at = static_cast<std::size_t>(p % span) * 2;
            ring_[at] = add(ring_[at], l);
            ring_[at + 1] = add(ring_[at + 1], r);
        }
    }
};

// What is done to the recording on its way out, TU3's SFX Master chain (828DDF78, its values by 824D5868): hard clipping, a gain and a high-pass; off as they
// stand here. Its low-pass is left out: the game's mixer file keeps it at 25 kHz.
struct ReplayTreatment { float clip = 100.f, gain = 1.f, high_pass = 0.f; };
class ReplayFilter {
public:
    void apply(std::int16_t* lr, std::size_t frames, const ReplayTreatment& t) { // `frames`: a multiple of 8
        const float w = (std::min)(rwac::omega(t.high_pass, static_cast<float>(ReplaySoundTrack::kRate)), rwac::iir2::MAX_W);
        const bool cut = w > rwac::iir2::MIN_W;
        if (!cut) passes_ = {};
        if (!cut && t.gain == 1.f && !(t.clip < 1.f)) return;
        const auto high = rwac::Coefficients::high_pass(w);
        for (std::size_t at = 0; at + 8 <= frames; at += 8)
            for (std::size_t side = 0; side < 2; ++side) {
                std::array<float, 8> in{}, out{};
                for (std::size_t i = 0; i < 8; ++i) in[i] = std::clamp(static_cast<float>(lr[(at + i) * 2 + side]) / 32768.f, -t.clip, t.clip) * t.gain;
                if (cut) passes_[side].filter(out, in, high); else out = in;
                for (std::size_t i = 0; i < 8; ++i) lr[(at + i) * 2 + side] = static_cast<std::int16_t>(std::clamp(out[i] * 32768.f, -32768.f, 32767.f));
            }
    }

private:
    std::array<rwac::Iir2, 2> passes_{};
};

// The process's recording; the main loop's ReplaySoundOutput (replay_sound_output.hpp) plays it.
class ReplaySound {
public:
    static ReplaySound& get() { static ReplaySound* s = new ReplaySound(); return *s; } // never destroyed (producers outlive statics)
    static constexpr std::size_t kOutAhead = 2048; // the output's queue (4 x 512 frames): what it pulls now is heard that much later

    // Producer threads (AudioCapture::stream): every continuous stream's block.
    void feed(const void* stream, const std::int16_t* pcm, std::size_t frames, int channels, std::string_view label) {
        if (label == "music" || label == "world_ambience" || label == "rwac_master") return; // (the engine feeds its voices alone: "rwac_voices")
        std::lock_guard lock(mutex_);
        track_.feed(stream, pcm, frames, channels, seconds());
    }
    // The main loop: a captured replay frame and its tick.
    void mark(double tick) { std::lock_guard lock(mutex_); track_.mark(tick, seconds()); }
    // The main loop, every frame: the editor's playhead (tick) while it is open, a reel's while it is on show, else none. True while the
    // output should be there.
    bool follow(std::optional<double> tick, const ReplayTreatment& treatment = {}) {
        const double now = seconds();
        std::lock_guard lock(mutex_);
        treatment_ = treatment;
        bool play = false;
        if (tick) {
            if (!rate_from_ || now - rate_from_->second > 0.5) { rate_from_ = {*tick, now}; rate_.reset(); }
            else if (now - rate_from_->second >= 0.05) { rate_ = (*tick - rate_from_->first) / ((now - rate_from_->second) * 60.0); rate_from_ = {*tick, now}; }
            const auto at = track_.clock_at(*tick);
            play = at && rate_ && *rate_ > 0.8 && *rate_ < 1.25; // 1x forward only
            if (play) {
                const double want = *at + static_cast<double>(kOutAhead);
                if (!playing_ || std::abs(read_ - want) > 0.08 * ReplaySoundTrack::kRate) read_ = want;
            }
        } else { rate_from_.reset(); rate_.reset(); }
        playing_ = play;
        return tick.has_value();
    }
    // The output thread: its next `frames` stereo frames (silence unless the playhead plays).
    void pull(std::int16_t* lr, std::size_t frames) {
        std::lock_guard lock(mutex_);
        if (!playing_) { std::fill(lr, lr + frames * 2, std::int16_t{0}); return; }
        track_.read(static_cast<std::int64_t>(std::llround(read_)), lr, frames);
        filter_.apply(lr, frames, treatment_);
        read_ += static_cast<double>(frames);
    }

private:
    std::mutex mutex_;
    ReplaySoundTrack track_;
    ReplayTreatment treatment_;
    ReplayFilter filter_;
    std::chrono::steady_clock::time_point t0_{std::chrono::steady_clock::now()};
    std::optional<std::pair<double, double>> rate_from_; // (tick, seconds) the playhead's speed is measured from
    std::optional<double> rate_;
    double read_{};
    bool playing_{};

    double seconds() const { return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count(); }
};

} // namespace skate3::viewer::audio
