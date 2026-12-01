// TU3 environment (reverb) network, RECOVERED (skate-audio bus/env.rs + dsp/{reverb,delay,gain,peaking,pan}.rs, GPL-3.0-only,
// license in docs/licenses/skate-audio-reference-GPL-3.0.txt; specs aems-env-bus-spec.md / aems-voice-graph-spec.md):
//  * every standard AEMS voice feeds the mono "EnvSendSub" bus with its pre-gain Send A = filtered sample x master x FXWET
//    (voice property 5); the network splits it into two sides A / B (preset crossfades), each = EnvSub (gain -> PeakingIir2
//    with an LFO on its frequency) -> RvrbSub (pre-delay -> ReverbModel1 -> gain -> two filtered outputs panned 270 / 90
//    degrees, LFE 0.5) + two echo taps (delay -> HPF -> LPF -> gain -> panner; delay and pan swept by LFOs), all into SFX
//    Master.
//  * presets: class 204CAC1FD77088B8 (aud_reverb/reverbNN), 44 values by record offset (sub_8248DD18 reads them by offset);
//    the region layer `audio_reverb` at the skater picks one (reverb01 A2782D75A971CC8C when none); a change crossfades the
//    two sides over 1 s of game time (sub_824DE548 / sub_824DE850); the first preset applies at once.
//  * the global env-send scale = the Reverb owner's (MixMap 0x40000050) out4 / 32767 (sub_824DF220), Reverb in0..in6 = the
//    input of the preset number (sub_824DF468).
//  HOST: the port renders each subsystem on its own WinMM stream, so the voices' sends reach this bus through per-mixer
//  block queues (one block per producer per env block) and the network plays on its own 6-channel stream. Reverb zones
//  (eVolumeType 5, SFXObj_Reverb's zone fades / rotation) and the owner one-shot buses' env sends (Splice voices) are not
//  ported yet.
#pragma once

#include "aems_iir2.hpp"
#include "contacts_audio_stream.hpp"
#include "skate3/assets/game_data.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::audio {
// SKATE3_ENV_DEBUG=1: per-mixer dry vs env-send levels and the board's level-13 send in the log.
inline bool env_debug_enabled() {
    static const bool on = [] { char* v = nullptr; std::size_t n = 0; const bool set = _dupenv_s(&v, &n, "SKATE3_ENV_DEBUG") == 0 && v; std::free(v); return set; }();
    return on;
}
namespace env_detail {
inline constexpr std::size_t kBlock = 256;
using Mono = std::array<float, kBlock>;
inline constexpr float kDt = static_cast<float>(kBlock) / 48000.f;
inline constexpr float kTwoPi = 6.2831855f;
inline constexpr float kRampStep = 0.015384615f; // Sen0: 64 samples to 64/65 of the way

// ReverbModel1 (RM10, sub_82B2F8C0): six Moorer combs into one all-pass, wet only.
class Reverb {
    struct Comb { std::vector<float> line; std::size_t at{}, delay{}; float g1{}, g2{}, last{}; };
    std::array<Comb, 6> combs_{};
    std::vector<float> allpass_ = std::vector<float>(288, 0.f);
    std::size_t ap_at_{};
    std::optional<std::array<std::uint32_t, 3>> applied_;
    std::optional<std::uint32_t> applied_size_;
    float last_brightness_{1.f};
    static const std::vector<std::uint32_t>& primes() {
        static const std::vector<std::uint32_t> p = [] {
            std::vector<bool> sieve(14000, true); sieve[0] = sieve[1] = false;
            for (std::size_t i = 2; i * i < sieve.size(); ++i) if (sieve[i]) for (std::size_t j = i * i; j < sieve.size(); j += i) sieve[j] = false;
            std::vector<std::uint32_t> out;
            for (std::uint32_t k = 0; k < sieve.size(); ++k) if (sieve[k]) out.push_back(k);
            return out;
        }();
        return p;
    }
    static float damping(float distance) {
        static constexpr std::array<float, 9> r25{0.f, 0.12f, 0.23f, 0.30f, 0.35f, 0.40f, 0.43f, 0.46f, 0.50f};
        static constexpr std::array<float, 9> r50{0.f, 0.31f, 0.45f, 0.53f, 0.57f, 0.61f, 0.64f, 0.67f, 0.70f};
        const auto row = [](std::size_t i) { return 0.08f * r25[i] + 0.92f * r50[i]; };
        const float d = std::clamp(distance, 0.f, 100.f);
        const auto i = std::min<std::size_t>(static_cast<std::size_t>(d / 12.5f), 7);
        const float t = (d - static_cast<float>(i) * 12.5f) / 12.5f;
        return row(i) + t * (row(i + 1) - row(i));
    }
    void configure() {
        const auto size_bits = std::bit_cast<std::uint32_t>(size);
        if (applied_size_ != size_bits) {
            const float s = std::clamp(size, 2.f, 83.3f);
            float near_ = 0.8f * s, far_ = 1.5f * near_;
            if (far_ > 100.f) { far_ = 100.f; near_ = 66.666664f; }
            const auto& p = primes();
            std::size_t from = 0;
            for (std::size_t k = 0; k < 6; ++k) {
                const float d = k == 5 ? far_ : near_ + static_cast<float>(k) * 0.2f * (far_ - near_);
                const float x = 48000.f * d * 0.0029002321f;
                while (from < p.size() && static_cast<float>(p[from]) <= x) ++from;
                const auto at = std::min(from, p.size() - 1);
                auto& c = combs_[k];
                c.delay = p[at];
                c.line.assign(c.delay + 3, 0.f);
                c.at = 0; c.last = 0.f;
                c.g1 = damping(d);
                from = at + 1;
            }
            applied_size_ = size_bits;
        }
        if (std::bit_cast<std::uint32_t>(brightness) != std::bit_cast<std::uint32_t>(last_brightness_)) {
            const float b = std::max(brightness, combs_[5].g1 + 0.001f);
            for (auto& c : combs_) { c.g1 *= 1.f / b; std::fill(c.line.begin(), c.line.end(), 0.f); c.last = 0.f; }
            last_brightness_ = brightness;
        }
        const float t = std::max(time, 0.366f);
        for (auto& c : combs_) c.g2 = (1.f - c.g1) * (1.f - 0.366f / t);
    }
public:
    float time{}, size{}, brightness{1.f};
    void process(Mono& x) {
        if (std::isnan(time) || time <= 0.f) { x.fill(0.f); return; }
        const std::array<std::uint32_t, 3> key{std::bit_cast<std::uint32_t>(time), std::bit_cast<std::uint32_t>(size), std::bit_cast<std::uint32_t>(brightness)};
        if (applied_ != key) { configure(); applied_ = key; }
        for (auto& s : x) {
            const float input = s;
            float sum = 0.f;
            for (auto& c : combs_) {
                const auto len = c.line.size();
                const float delayed = c.line[(c.at + len - c.delay) % len];
                const float before = c.line[(c.at + len - c.delay - 1) % len];
                const float v = input + c.g2 * delayed + c.g1 * c.last;
                c.line[c.at] = v; c.last = v;
                c.at = (c.at + 1) % len;
                sum += (delayed - c.g1 * before) * (1.f / 6.f);
            }
            const float old = allpass_[ap_at_];
            const float a = sum - 0.7f * old;
            allpass_[ap_at_] = a;
            ap_at_ = (ap_at_ + 1) % allpass_.size();
            s = 2.f * (0.7f * a + old);
        }
    }
};

// Del0 (sub_82B222D8): whole-sample feedback delay, wet only; a delay change crossfades the taps over 128 samples.
class Delay {
    std::vector<float> line_;
    std::size_t write_{}, taps_{};
    float fb_{};
    bool running_{};
public:
    float delay{}, feedback{};
    explicit Delay(float max) : line_(static_cast<std::size_t>(std::max(1.f, std::round(max * 48000.f))) + 1, 0.f) {}
    void process(Mono& x) {
        const float dd = delay * 48000.f;
        const std::size_t d = std::isnan(dd) || dd <= 0.f ? 0 : static_cast<std::size_t>(std::round(dd));
        const float fb_new = std::isnan(feedback) ? feedback : std::clamp(feedback, -0.99f, 0.99f);
        if (d == 0) { running_ = false; return; }
        if (d + 1 > line_.size()) {
            std::rotate(line_.begin(), line_.begin() + static_cast<std::ptrdiff_t>(write_), line_.end());
            write_ = line_.size();
            line_.resize(d + 1, 0.f);
            write_ %= line_.size();
        }
        if (!running_) { std::fill(line_.begin(), line_.end(), 0.f); write_ = 0; taps_ = d; fb_ = fb_new; running_ = true; }
        const auto len = line_.size();
        const auto old_d = taps_; const float old_fb = fb_;
        const bool fade = old_d != d;
        auto w = write_;
        for (std::size_t k = 0; k < x.size(); ++k) {
            const float t_new = line_[(w + len - d) % len];
            float y, wv;
            if (fade && k < 128) {
                const float r = static_cast<float>(127 - k) * (1.f / 128.f);
                const float t_old = line_[(w + len - old_d) % len];
                y = (1.f - r) * t_new + r * t_old;
                wv = x[k] + (1.f - r) * fb_new * t_new + r * old_fb * t_old;
            } else { y = t_new; wv = x[k] + fb_new * t_new; }
            line_[w] = wv; x[k] = y;
            w = (w + 1) % len;
        }
        write_ = w; taps_ = d; fb_ = fb_new;
    }
};

// Gai0: a 64-sample linear de-click on every target change; the first block jumps to the target.
struct Gain {
    float target{1.f}, applied{1.f};
    bool started{};
    void process(Mono& x) {
        if (!started) { applied = target; started = true; }
        const float start = applied, step = (target - start) * (1.f / 64.f);
        if (step == 0.f) { if (start != 1.f) for (auto& s : x) s *= start; }
        else for (std::size_t k = 0; k < x.size(); ++k) x[k] *= k < 64 ? start + static_cast<float>(k) * step : target;
        applied = target;
    }
};

// Sen0 send level: dst += level(k) x src, 64 samples to 64/65 of the way.
struct Level {
    float target{}, current{};
    bool started{};
    explicit Level(float t = 0.f) : target(t), current(t) {}
    void add(const Mono& src, Mono& dst) {
        if (!started) { current = target; started = true; }
        const float from = current, to = target;
        if (from == to) { if (to != 0.f) for (std::size_t k = 0; k < src.size(); ++k) dst[k] += to * src[k]; }
        else {
            const float step = (to - from) * kRampStep, flat = from + 64.f * step;
            for (std::size_t k = 0; k < src.size(); ++k) dst[k] += (k < 64 ? from + static_cast<float>(k) * step : flat) * src[k];
        }
        current = to;
    }
};

// PI20 (sub_82B2C658): RBJ peaking EQ; bypass when the gain is exactly 1.
class Peaking {
    float b0_{}, b1_{}, b2_{}, a1_{}, a2_{}, x1_{}, x2_{}, y1_{}, y2_{};
    std::optional<std::array<std::uint32_t, 3>> cached_;
    bool filtering_{};
public:
    float freq{96000.f}, gain{1.f}, q{3.f};
    void process(Mono& x) {
        if (gain == 1.f) { if (filtering_) x1_ = x2_ = y1_ = y2_ = 0.f; filtering_ = false; return; }
        const std::array<std::uint32_t, 3> key{std::bit_cast<std::uint32_t>(freq), std::bit_cast<std::uint32_t>(gain), std::bit_cast<std::uint32_t>(q)};
        if (cached_ != key) {
            float w = (freq / 48000.f) * kTwoPi;
            w = std::isnan(w) ? 3.1384511f : std::clamp(w, 0.003141593f, 3.1384511f);
            const float qq = std::clamp(q, 0.2f, 20.f), a = std::sqrt(std::max(gain, 0.f));
            const float s = static_cast<float>(std::sin(static_cast<double>(w))), c = static_cast<float>(std::cos(static_cast<double>(w)));
            const float alpha = s / (2.f * qq), inv = 1.f / (1.f + alpha / a);
            b0_ = (1.f + alpha * a) * inv; b1_ = (-2.f * c) * inv; b2_ = (1.f - alpha * a) * inv;
            a1_ = (-2.f * c) * inv; a2_ = (1.f - alpha / a) * inv;
            cached_ = key;
        }
        filtering_ = true;
        for (auto& s : x) {
            const float y = b0_ * s + b1_ * x1_ + b2_ * x2_ + 1.e-18f - a1_ * y1_ - a2_ * y2_;
            x2_ = x1_; x1_ = s; y2_ = y1_; y1_ = y; s = y;
        }
    }
};

// Pn21 on the speaker circle (distance 1): constant-power pairwise panning with the front-sector centre extraction; the
// azimuth is in degrees, positive = right. Gains in WAVE 5.1 order FL FR FC LFE BL BR.
inline std::array<float, 6> pan_gains(float azimuth, float lfe) {
    double theta = -static_cast<double>(azimuth);
    theta = std::fmod(theta, 360.0); if (theta < -30.0) theta += 360.0; if (theta >= 330.0) theta -= 360.0;
    // Speakers (internal): L 30, C 0, R -30 (330), Ls 110, Rs 250 (-110). Indices: 0 L, 1 C, 2 R, 3 Ls, 4 Rs.
    int ia, ib; double alpha, beta;
    if (theta < 30.0) { ia = 2; alpha = -30.0; ib = 0; beta = 30.0; }
    else if (theta < 110.0) { ia = 0; alpha = 30.0; ib = 3; beta = 110.0; }
    else if (theta < 250.0) { ia = 3; alpha = 110.0; ib = 4; beta = 250.0; }
    else { ia = 4; alpha = 250.0; ib = 2; beta = 330.0; }
    const double rad = 3.14159265358979323846 / 180.0;
    const double span = std::sin((beta - alpha) * rad);
    double a = std::sin((beta - theta) * rad) / span, b = std::sin((theta - alpha) * rad) / span;
    std::array<double, 5> g{};
    if (ia == 2 && ib == 0) { const double share = std::min(a, b); a -= share; b -= share; g[1] = std::sqrt(3.0) * share; }
    g[static_cast<std::size_t>(ia)] += a; g[static_cast<std::size_t>(ib)] += b;
    double norm = 0.0; for (const double v : g) norm += v * v;
    norm = std::sqrt(norm);
    if (norm > 0.0) for (auto& v : g) v /= norm;
    return {static_cast<float>(g[0]), static_cast<float>(g[2]), static_cast<float>(g[1]), lfe, static_cast<float>(g[3]), static_cast<float>(g[4])};
}

struct Lfo {
    float period{1.f}, phase{}, amount{0.5f}, centre{}, depth{};
    float step() {
        const float p = phase + kDt;
        phase = period > 0.f ? p - std::trunc(p / period) * period : 0.f;
        const float x = period > 0.f ? kTwoPi * phase / period : 0.f;
        return centre + depth * amount * static_cast<float>(std::sin(static_cast<double>(x)));
    }
};

struct Out {
    AemsIir2 hpf{true}, lpf{false};
    float lpf_hz{96000.f}, hpf_hz{};
    Gain gain;
    float azimuth{}, lfe{0.5f};
    std::array<float, 6> applied{}; bool primed{};
    void render(Mono x, std::array<float, kBlock * 6>& master) {
        hpf.prepare(hpf_hz); lpf.prepare(lpf_hz);
        for (std::size_t i = 0; i < kBlock; ++i) x[i] = lpf.process(hpf.process(x[i], i), i);
        gain.process(x);
        const auto g = pan_gains(azimuth, lfe);
        const auto from = primed ? applied : g;
        for (std::size_t i = 0; i < kBlock; ++i) {
            const float t = i < 64 ? static_cast<float>(i) / 64.f : 1.f;
            for (std::size_t c = 0; c < 6; ++c) master[i * 6 + c] += (from[c] + (g[c] - from[c]) * t) * x[i];
        }
        applied = g; primed = true;
    }
};
} // namespace env_detail

struct EnvPreset { std::array<float, 44> v{}; float at(std::size_t offset) const { return v[offset / 4]; } };

class EnvSide {
    using Mono = env_detail::Mono;
public:
    env_detail::Level weight;
    env_detail::Gain g_in;
    env_detail::Peaking eq;
    env_detail::Level s_rev{1.f};
    std::array<env_detail::Level, 2> s_tap{env_detail::Level{1.f}, env_detail::Level{1.f}};
    env_detail::Delay predelay{0.16f};
    env_detail::Reverb reverb;
    env_detail::Gain g_rev;
    std::array<env_detail::Out, 2> outs{};
    std::array<env_detail::Delay, 2> tap_delay{env_detail::Delay{0.46f}, env_detail::Delay{0.46f}};
    std::array<env_detail::Out, 2> tap_out{};
    std::array<env_detail::Lfo, 5> lfo{};
    std::optional<std::uint64_t> preset;
    explicit EnvSide(float w) : weight(w) {
        outs[0].azimuth = 270.f; outs[1].azimuth = 90.f; tap_out[0].azimuth = 270.f; tap_out[1].azimuth = 90.f;
        lfo = {env_detail::Lfo{1.f, 0.f, 0.5f, 1.f, 1.f}, {1.f, 0.f, 0.5f, 0.3f, 0.3f}, {1.f, 0.f, 0.5f, 0.3f, 0.3f}, {1.f, 0.f, 0.5f, 0.3f, 0.3f}, {1.f, 0.f, 0.5f, 0.3f, 0.3f}};
    }
    static std::array<float, 3> sends(const EnvPreset& p) { return {p.at(52), p.at(60), p.at(56)}; }
    void set_sends(const std::array<float, 3>& s, float scale) { s_rev.target = s[0] * scale; s_tap[0].target = s[1] * scale; s_tap[1].target = s[2] * scale; }
    static float period(float rate, float min) { return rate >= min ? 1.f / rate : 10.f; }
    // sub_8248DD18
    void apply(std::uint64_t key, const EnvPreset& p, float scale) {
        preset = key;
        g_in.target = p.at(84);
        const float f_eq = p.at(80);
        eq.freq = f_eq;
        const float g = p.at(76); eq.gain = g >= 0.1f && g <= 20.f ? g : 0.1f;
        const float q = p.at(64); eq.q = q >= 0.2f && q <= 20.f ? q : 0.2f;
        lfo[0] = {period(p.at(68), 0.1f), 0.f, p.at(72), f_eq, f_eq};
        set_sends(sends(p), scale);
        predelay.delay = p.at(12); predelay.feedback = p.at(16);
        reverb.time = p.at(20); reverb.size = p.at(24); reverb.brightness = p.at(32);
        g_rev.target = p.at(28);
        outs[0].lpf_hz = p.at(36); outs[0].hpf_hz = p.at(40); outs[0].gain.target = p.at(44);
        outs[1].lpf_hz = p.at(0); outs[1].hpf_hz = p.at(4); outs[1].gain.target = p.at(8);
        outs[0].azimuth = 270.f; outs[1].azimuth = 90.f;
        const float d1 = p.at(168), d2 = p.at(128);
        tap_delay[0].delay = d1; tap_delay[0].feedback = p.at(172);
        tap_out[0].lpf_hz = p.at(148); tap_out[0].hpf_hz = p.at(160); tap_out[0].gain.target = p.at(164);
        lfo[1] = {period(p.at(152), 0.01f), 0.f, p.at(156), d1, d1};
        tap_delay[1].delay = d2; tap_delay[1].feedback = p.at(132);
        tap_out[1].lpf_hz = p.at(108); tap_out[1].hpf_hz = p.at(120); tap_out[1].gain.target = p.at(124);
        lfo[2] = {period(p.at(112), 0.01f), 0.f, p.at(116), d2, d2};
        const float pan_period = period(p.at(88), 0.01f);
        lfo[3] = {pan_period, 0.f, p.at(92), 270.f, 90.f};
        lfo[4] = {pan_period, pan_period / 2.f, p.at(92), 90.f, 90.f};
    }
    void render(const Mono& input, std::array<float, env_detail::kBlock * 6>& master) {
        eq.freq = lfo[0].step();
        tap_delay[0].delay = lfo[1].step();
        tap_delay[1].delay = lfo[2].step();
        tap_out[0].azimuth = lfo[3].step();
        tap_out[1].azimuth = lfo[4].step();
        Mono x{};
        weight.add(input, x);
        g_in.process(x);
        eq.process(x);
        Mono rev{};
        s_rev.add(x, rev);
        predelay.process(rev);
        reverb.process(rev);
        g_rev.process(rev);
        for (auto& o : outs) o.render(rev, master);
        for (std::size_t k = 0; k < 2; ++k) {
            Mono tap{};
            s_tap[k].add(x, tap);
            tap_delay[k].process(tap);
            tap_out[k].render(tap, master);
        }
    }
};

// One producer's send blocks (an AemsFlipVoiceMixer), consumed one per env block.
struct EnvSendQueue {
    std::mutex mutex;
    std::deque<env_detail::Mono> blocks;
    void push(const env_detail::Mono& block) {
        std::lock_guard lock(mutex);
        blocks.push_back(block);
        while (blocks.size() > 8) blocks.pop_front();
    }
};

class SharedEnvBus {
    using Mono = env_detail::Mono;
    std::unordered_map<std::uint64_t, EnvPreset> presets_;
    std::array<EnvSide, 2> sides_{EnvSide{1.f}, EnvSide{0.f}};
    std::size_t current_{};
    std::optional<std::pair<std::size_t, float>> fade_;
    float scale_{1.f};
    std::optional<std::array<float, 3>> last_sends_;
    std::vector<std::weak_ptr<EnvSendQueue>> producers_;
    struct OneShot { std::vector<float> pcm; std::size_t cursor{}; };
    std::vector<OneShot> one_shots_;
    std::unique_ptr<WinMmContactsBlockOutput> output_;
    std::mutex mutex_;
    std::uint64_t blocks_{};
    float input_peak_{}, output_peak_{};
    inline static std::weak_ptr<SharedEnvBus> current_bus_;

    void render(std::array<float, env_detail::kBlock * 6>& master) {
        std::vector<std::shared_ptr<EnvSendQueue>> live;
        {
            std::lock_guard lock(mutex_);
            std::erase_if(producers_, [](const auto& p) { return p.expired(); });
            for (auto& w : producers_) if (auto p = w.lock()) live.push_back(std::move(p));
        }
        Mono input{};
        {
            std::lock_guard lock(mutex_);
            for (auto& shot : one_shots_) {
                const auto n = std::min(input.size(), shot.pcm.size() - shot.cursor);
                for (std::size_t i = 0; i < n; ++i) input[i] += shot.pcm[shot.cursor + i];
                shot.cursor += n;
            }
            std::erase_if(one_shots_, [](const OneShot& s) { return s.cursor >= s.pcm.size(); });
        }
        for (auto& p : live) {
            std::lock_guard lock(p->mutex);
            if (p->blocks.empty()) continue;
            const auto& b = p->blocks.front();
            for (std::size_t i = 0; i < input.size(); ++i) input[i] += b[i];
            p->blocks.pop_front();
        }
        std::lock_guard lock(mutex_);
        for (const float s : input) input_peak_ = std::max(input_peak_, std::abs(s));
        if (!presets_.empty())
            for (auto& side : sides_) if (side.preset) side.render(input, master);
        for (const float s : master) output_peak_ = std::max(output_peak_, std::abs(s));
        if (++blocks_ % 1875u == 0u) { // ~10 s
            std::cout << "ENV_BUS send peak=" << input_peak_ << " reverb peak=" << output_peak_ << " preset=" << std::hex
                      << sides_[current_].preset.value_or(0) << std::dec << " scale=" << scale_ << " producers=" << live.size() << '\n';
            input_peak_ = output_peak_ = 0.f;
        }
    }

public:
    static constexpr std::uint64_t kDefaultPreset = 0xA2782D75A971CC8Cull; // reverb01
    explicit SharedEnvBus(const std::filesystem::path& db_big) {
        constexpr std::array<std::uint64_t, 44> fields{
            0x48376C6D695CDDBBull, 0x4E7CDD2F6C41296Full, 0x22FB428A30D3602Cull, 0x66588E403F254F64ull, 0x8968075E7CBACC4Eull,
            0xFA81EA055905EB17ull, 0x2490987C531FB4E9ull, 0x5075CFC3C70ACB30ull, 0x1812369BC788F71Full, 0xD548E99383500988ull,
            0x4C50D4334042E446ull, 0x4ABF29854AA8167Aull, 0x3F9A78465CFFC183ull, 0x578AB8D6BF494236ull, 0xC8A4239F7CBBF072ull,
            0xB3BB9F5129BBCFB5ull, 0x2EBE3CBF5E339625ull, 0x533ED00D3783EF02ull, 0x8249454FFE32EA2Bull, 0xDECBDDB58AC61519ull,
            0x2DA3FDBA90F64924ull, 0xC76E3B36EC05F9E0ull, 0x27D28928F58346B1ull, 0x30DCBFB636929C6Aull, 0x103E1FD179ADA674ull,
            0xF38B7E9560E0AA84ull, 0xC7F29E4229F528B6ull, 0x3E80A0539763F3DFull, 0xEDA35434B3617A0Aull, 0x024737095437438Aull,
            0xE9E26ECCA2D28D11ull, 0x81504B05719020A0ull, 0x433B43350289C6CEull, 0xFC50736430148B30ull, 0x35B87D3598BAD8E5ull,
            0x58C65800CA17ACD9ull, 0x9BAA927DA7AA8970ull, 0x7492F9438252B839ull, 0x843273C75A0984F5ull, 0x7B2416B80E3BA149ull,
            0xD6812FA712AACD13ull, 0x796D8327E0995ECCull, 0xB388DAFB738410FCull, 0xEECADFA12642D9F3ull};
        const auto db_shared = assets::shared_attrib_database(db_big); const auto& db = *db_shared;
        constexpr std::uint64_t kClass = 0x204CAC1FD77088B8ull;
        for (const auto& c : db.collections()) {
            if (c.class_key != kClass) continue;
            EnvPreset p;
            bool any = false;
            for (std::size_t i = 0; i < fields.size(); ++i) {
                const auto f = db.resolve_field(c, fields[i]);
                if (!f || !f->value) continue;
                p.v[i] = i == 12 ? static_cast<float>(f->value->as_int32()) : f->value->as_float();
                any = true;
            }
            if (any) presets_.emplace(c.key, p);
        }
        output_ = std::make_unique<WinMmContactsBlockOutput>([this](auto& block) { render(block); }, "env_bus");
        std::cout << "ENV_BUS ready: " << presets_.size() << " aud_reverb presets, 6-channel reverb return\n";
    }
    ~SharedEnvBus() { output_.reset(); }
    // The process-wide bus the AEMS voice mixers send into (null until the host creates it).
    static std::shared_ptr<SharedEnvBus> current() { return current_bus_.lock(); }
    static void make_current(const std::shared_ptr<SharedEnvBus>& bus) { current_bus_ = bus; }
    // A Splice one-shot's env send (the Collision SubMix / owner one-shot buses): its rendered 6-channel PCM (FL FR FC LFE
    // BL BR) summed to mono without the LFE, times the owner's env level as of the post.
    void queue_one_shot(const std::vector<float>& six_channel, float level) {
        if (!(level > 0.f) || six_channel.size() < 6) return;
        OneShot shot;
        shot.pcm.resize(six_channel.size() / 6);
        for (std::size_t i = 0; i < shot.pcm.size(); ++i) {
            const float* f = six_channel.data() + i * 6;
            shot.pcm[i] = (f[0] + f[1] + f[2] + f[4] + f[5]) * level;
        }
        std::lock_guard lock(mutex_);
        if (one_shots_.size() < 32) one_shots_.push_back(std::move(shot));
    }
    std::shared_ptr<EnvSendQueue> register_producer() {
        auto q = std::make_shared<EnvSendQueue>();
        std::lock_guard lock(mutex_);
        producers_.push_back(q);
        return q;
    }
    // Per game frame: the region preset (sub_824DE548 / sub_824DE468), the fade step (sub_824DE850).
    void request(std::uint64_t key) {
        std::lock_guard lock(mutex_);
        if (!presets_.contains(key)) key = kDefaultPreset;
        const auto it = presets_.find(key);
        if (it == presets_.end() || fade_ || sides_[current_].preset == key) return;
        last_sends_ = EnvSide::sends(it->second);
        if (!sides_[current_].preset) { sides_[current_].apply(key, it->second, scale_); std::cout << "ENV_BUS preset " << std::hex << key << std::dec << '\n'; return; }
        const auto target = 1 - current_;
        sides_[target].apply(key, it->second, scale_);
        sides_[target].weight.target = 0.f;
        fade_ = std::pair{target, 0.f};
        std::cout << "ENV_BUS preset " << std::hex << key << std::dec << " (1 s crossfade)\n";
    }
    void frame(float dt) {
        std::lock_guard lock(mutex_);
        if (!fade_) return;
        const auto [target, elapsed0] = *fade_;
        const float elapsed = elapsed0 + dt, x = std::min(elapsed / 1.f, 1.f);
        sides_[target].weight.target = x;
        sides_[1 - target].weight.target = 1.f - x;
        if (x >= 1.f) { current_ = target; fade_.reset(); } else fade_ = std::pair{target, elapsed};
    }
    // sub_824DF468: Reverb in0..in6 for the target side's preset number (+48).
    std::array<std::int32_t, 7> reverb_inputs() {
        std::lock_guard lock(mutex_);
        std::array<std::int32_t, 7> v{};
        const auto side = fade_ ? fade_->first : current_;
        if (!sides_[side].preset) return v;
        const auto it = presets_.find(*sides_[side].preset);
        if (it == presets_.end()) return v;
        const int n = static_cast<int>(it->second.at(48));
        int input = -1;
        if (n >= 1 && n <= 5) input = 4; else if (n >= 6 && n <= 8) input = 0;
        else if (n == 9 || n == 13 || n == 14 || n == 17 || n == 18) input = 1; else if (n == 10) input = 2; else if (n == 21) input = 3;
        else if (n == 11 || n == 12 || n == 15 || n == 16 || n == 22) input = 5; else if (n == 19 || n == 20 || n == 23 || n == 24) input = 6;
        if (input >= 0) v[static_cast<std::size_t>(input)] = 32767;
        return v;
    }
    // sub_824DF220: the global env-send scale = Reverb out4 / 32767, re-posted into the sends.
    void scale_frame(std::int32_t out4) {
        std::lock_guard lock(mutex_);
        scale_ = static_cast<float>(out4) * (1.f / 32767.f);
        if (!last_sends_) return;
        const auto target = fade_ ? fade_->first : current_;
        sides_[target].set_sends(*last_sends_, scale_);
        if (target != current_) sides_[current_].set_sends(*last_sends_, scale_);
    }
};

} // namespace skate3::viewer::audio
