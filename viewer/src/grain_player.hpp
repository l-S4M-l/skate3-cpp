// TU3 GrainPlayer core, ported from the behavior in research/SOUND_SYSTEM_CONTINUATION.md
// and the accompanying grain-player spec. It renders mono blocks; MixMap routing and the
// shared device mixer are separate layers and are not implied by this class.
#pragma once

#include <algorithm>
#include "skate3/io/long_path.hpp"
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace skate3::viewer::audio {

inline constexpr std::size_t kGrainBlockFrames = 256;
inline constexpr std::uint32_t kMixRate = 48000;
using GrainBus = std::array<std::array<float, kGrainBlockFrames>, 6>;

struct PcmMono {
    std::uint32_t rate{};
    std::vector<float> samples;
    float duration{};

    static std::shared_ptr<PcmMono> load_pcm16_wav(const std::filesystem::path& path, float source_duration = 0.f) {
        skate3::io::ifstream file(path, std::ios::binary);
        if (!file) throw std::runtime_error("Cannot open game audio WAV: " + path.string());
        const std::vector<std::uint8_t> bytes = skate3::io::read_rest(file);
        if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
            throw std::runtime_error("Invalid PCM WAV: " + path.string());
        auto le16 = [&](std::size_t at) -> std::uint16_t {
            if (at + 2 > bytes.size()) throw std::runtime_error("Truncated WAV: " + path.string());
            return static_cast<std::uint16_t>(bytes[at] | (std::uint16_t(bytes[at + 1]) << 8));
        };
        auto le32 = [&](std::size_t at) -> std::uint32_t {
            if (at + 4 > bytes.size()) throw std::runtime_error("Truncated WAV: " + path.string());
            return std::uint32_t(bytes[at]) | (std::uint32_t(bytes[at + 1]) << 8) |
                   (std::uint32_t(bytes[at + 2]) << 16) | (std::uint32_t(bytes[at + 3]) << 24);
        };
        std::uint16_t format = 0, channels = 0, bits = 0;
        std::uint32_t rate = 0;
        std::size_t data_at = 0, data_size = 0;
        for (std::size_t at = 12; at + 8 <= bytes.size();) {
            const auto size = static_cast<std::size_t>(le32(at + 4));
            const auto body = at + 8;
            if (size > bytes.size() - body) throw std::runtime_error("WAV chunk exceeds file: " + path.string());
            if (std::memcmp(bytes.data() + at, "fmt ", 4) == 0) {
                if (size < 16) throw std::runtime_error("Short WAV fmt chunk: " + path.string());
                format = le16(body); channels = le16(body + 2); rate = le32(body + 4); bits = le16(body + 14);
            } else if (std::memcmp(bytes.data() + at, "data", 4) == 0) {
                data_at = body; data_size = size;
            }
            at = body + size + (size & 1u);
        }
        if (format != 1 || channels != 1 || bits != 16 || rate < 8000 || rate > 48000 || data_size < 2 || (data_size & 1u))
            throw std::runtime_error("Expected mono PCM16 game-audio WAV: " + path.string());
        auto pcm = std::make_shared<PcmMono>();
        pcm->rate = rate;
        pcm->samples.reserve(data_size / 2);
        for (std::size_t at = data_at; at < data_at + data_size; at += 2) {
            const auto raw = static_cast<std::int16_t>(le16(at));
            pcm->samples.push_back(static_cast<float>(raw) * (1.f / 32768.f));
        }
        pcm->duration = source_duration > 0.f ? source_duration : static_cast<float>(pcm->samples.size()) / static_cast<float>(rate);
        return pcm;
    }
};

struct GrainParams { float attack{}, sustain{}, release{}, window{}, drift{}; };
struct GrainRecord { float gain{1.f}, pitch{1.f}, position{}; };

// Shared six-word AEMS generator. State is supplied by the title-wide owner.
struct GrainRng {
    std::array<std::uint32_t, 6> words{};
    std::uint32_t draw() {
        std::uint32_t carry = 0;
        for (std::size_t k = 5; k-- > 0;) {
            const auto original = words[k];
            words[k] = original + words[k + 1] + carry;
            carry = words[k] < original ? 1u : 0u;
        }
        if (++words[5] == 0) for (std::size_t k = 5; k-- > 0;) { if (++words[k] != 0) break; }
        return words[0];
    }
};

enum class GrainStage { attack, sustain, release };
struct GrainEvent {
    enum class Kind { start, release, stop } kind{};
    unsigned slot{};
    float source_start{}, position{};
};

class GrainPlayer {
    struct Fader {
        float gain{1.f}, from{1.f}, to{1.f};
        std::uint32_t n{}, total{};
        void fade(float target, float seconds) {
            from = gain; to = target; n = 0;
            total = static_cast<std::uint32_t>(std::max(1.0, std::floor(double(seconds) * kMixRate)));
        }
        float next() {
            if (total) {
                const float f = static_cast<float>(n) / static_cast<float>(total);
                gain = to >= from ? from + (to - from) * std::sqrt(f)
                                  : to + (from - to) * std::sqrt(1.f - f);
                if (++n >= total) { total = 0; gain = to; }
            }
            return gain;
        }
    };
    struct Voice {
        std::shared_ptr<PcmMono> pcm;
        std::uint64_t frame{};
        std::uint32_t frac{}, step{65536};
        float cached_pitch{NAN}, send_current{}, send_target{1.f};
        bool started{}, send_started{};
        Fader fader{0.f, 0.f, 0.f, 0, 0};
        float last_output{};
    };
    struct Slot {
        std::unique_ptr<Voice> voice;
        float timer{}, start{}, picked_at{};
        GrainStage stage{GrainStage::attack};
    };
    struct Recent {
        std::vector<std::array<float, 2>> windows{{-2.f, -1.f}};
        std::array<float, 2> first{-2.f, -1.f}, last{-2.f, -1.f};
        unsigned inserted{};
        void collapse() { const auto keep = inserted ? last : first; windows.assign(1, keep); first = keep; inserted = 0; }
        void insert(std::array<float, 2> w) {
            auto it = std::find_if(windows.begin(), windows.end(), [&](const auto& e) { return !(e[0] < w[0]); });
            windows.insert(it, w); last = w; ++inserted;
        }
    };
    std::shared_ptr<PcmMono> source_;
    GrainParams params_{};
    GrainRecord record_{};
    std::array<Slot, 2> slots_{};
    unsigned active_{};
    Recent recent_{};
    std::vector<std::array<float, 2>> candidates_;
    float fold_{};
    bool hold_{};
    std::uint64_t starts_{};
    std::vector<GrainEvent> events_;
    bool trace_{};

    void log(GrainEvent::Kind kind, unsigned i, float start = 0.f) {
        if (trace_) events_.push_back({kind, i, start, record_.position});
    }
    void stop_voice(unsigned i) {
        if (!slots_[i].voice) return;
        fold_ += slots_[i].voice->last_output;
        slots_[i].voice.reset();
        log(GrainEvent::Kind::stop, i);
    }
    void release(unsigned i) {
        auto& s = slots_[i];
        s.timer = params_.release; s.stage = GrainStage::release;
        if (s.voice) s.voice->fader.fade(0.f, params_.release);
        log(GrainEvent::Kind::release, i);
    }
    void start_voice(unsigned i, float start) {
        if (!source_) return;
        if (!(start >= 0.f)) start = 0.f;
        else if (start > source_->duration) start = source_->duration;
        stop_voice(i);
        auto v = std::make_unique<Voice>(); v->pcm = source_;
        v->frame = static_cast<std::uint64_t>(std::floor(double(source_->rate) * double(start)));
        v->send_target = record_.gain; v->fader.gain = 0.f;
        v->fader.fade(1.f, params_.attack);
        slots_[i] = Slot{std::move(v), params_.attack, start, record_.position, GrainStage::attack};
        ++starts_; log(GrainEvent::Kind::start, i, start);
    }
    static void tile(std::vector<std::array<float, 2>>& out, float lo, float hi, float len, float low, float high) {
        if (hi < low || lo > high) return;
        lo = lo >= low ? lo : low; hi = hi <= high ? hi : high;
        if (hi - lo < len) return;
        for (;;) {
            out.push_back({lo, lo + len}); lo += len;
            if (hi - lo < len || lo + len > high || out.size() >= 64) return;
        }
    }
    float pick(GrainRng& rng) {
        if (!source_) return 0.f;
        const float len = (params_.sustain + params_.release) + params_.attack;
        const float target = (source_->duration - params_.window) * record_.position;
        const float fits = std::trunc(params_.window / len);
        const float end = params_.window + target;
        for (unsigned attempt = 0; attempt < 4; ++attempt) {
            candidates_.clear();
            const auto head = recent_.windows.front();
            if (!(target >= head[0])) tile(candidates_, target, head[0], len, target, end);
            for (std::size_t k = 0; k < recent_.windows.size() && candidates_.size() < 64; ++k) {
                const float lo = recent_.windows[k][1];
                const float hi = k + 1 < recent_.windows.size() ? recent_.windows[k + 1][0] : source_->duration;
                tile(candidates_, lo, hi, len, target, end);
            }
            if (candidates_.empty() || recent_.inserted == 15) {
                recent_.collapse();
                if (fits > 1.f) continue;
                return target;
            }
            const float unit = static_cast<float>(rng.draw()) * 0x1p-31f * 0.5f;
            const auto index = static_cast<std::size_t>(std::trunc(unit * static_cast<float>(candidates_.size())));
            const auto w = index < candidates_.size() ? candidates_[index] : std::array<float, 2>{-1.f, -1.f};
            recent_.insert(w); return w[0];
        }
        return target;
    }
public:
    GrainPlayer() { candidates_.reserve(64); recent_.windows.reserve(17); events_.reserve(32); }
    void set_trace(bool value) { trace_ = value; }
    void set_record(GrainRecord record) { record_ = record; }
    const GrainRecord& record() const { return record_; }
    std::uint64_t starts() const { return starts_; }
    std::size_t voices() const { return static_cast<std::size_t>(!!slots_[0].voice) + static_cast<std::size_t>(!!slots_[1].voice); }
    std::vector<GrainEvent> take_events() { return std::exchange(events_, {}); }
    void bind(std::shared_ptr<PcmMono> source, GrainParams params, GrainRng& rng) {
        stop(); recent_ = Recent{}; recent_.windows.reserve(17); active_ = 0; hold_ = false;
        source_ = std::move(source); params_ = params; start_voice(0, pick(rng));
    }
    void stop() {
        if (!source_) return;
        stop_voice(0); stop_voice(1); source_.reset();
    }
    void tick(float delta, GrainRng& rng) {
        if (!source_) return;
        const float drift = slots_[active_].picked_at - record_.position;
        if ((drift > params_.drift || !(drift >= -params_.drift)) && !hold_ && slots_[active_].voice) {
            const unsigned other = 1u - active_;
            if (slots_[other].voice) {
                if (slots_[other].stage != GrainStage::release) release(other);
            } else {
                if (slots_[active_].stage != GrainStage::release) release(active_);
                start_voice(other, pick(rng)); active_ = other;
            }
        }
        for (unsigned i = 0; i < 2; ++i) {
            auto& s = slots_[i]; if (!s.voice) continue;
            s.timer = s.stage == GrainStage::sustain ? std::fma(-delta, record_.pitch, s.timer) : s.timer - delta;
            if (s.timer >= 0.f) continue;
            if (s.stage == GrainStage::attack) { s.stage = GrainStage::sustain; s.timer = params_.sustain; }
            else if (s.stage == GrainStage::sustain) {
                release(i);
                if (!hold_) { const unsigned other = 1u - i; stop_voice(other); start_voice(other, pick(rng)); active_ = other; }
            } else stop_voice(i);
        }
    }
    void render(GrainBus& bus) {
        if (fold_ != 0.f) {
            for (unsigned i = 0; i < 16; ++i) bus[0][i] += fold_ * static_cast<float>(16 - i) / 17.f;
            fold_ = 0.f;
        }
        constexpr float weight = std::bit_cast<float>(0x377FFC9Cu);
        constexpr float send_step = 0.015384615f;
        for (auto& slot : slots_) {
            auto& vptr = slot.voice; if (!vptr) continue;
            auto& v = *vptr;
            if (v.cached_pitch != record_.pitch) {
                v.cached_pitch = record_.pitch;
                const float ratio = (static_cast<float>(v.pcm->rate) / static_cast<float>(kMixRate)) * record_.pitch;
                v.step = static_cast<std::uint32_t>(std::clamp(std::floor(double(ratio * 65536.f) + 0.5), 0.0, 262144.0));
            }
            if (!v.send_started) { v.send_current = v.send_target; v.send_started = true; }
            const float send_start = v.send_current;
            const float step = (record_.gain - send_start) * send_step;
            const float flat = send_start + 64.f * step;
            v.send_target = record_.gain;
            v.last_output = 0.f;
            const bool block_started = v.started;
            for (std::size_t i = 0; i < kGrainBlockFrames; ++i) {
                float sample = 0.f;
                if (block_started) {
                    const auto at = static_cast<std::size_t>(v.frame);
                    if (at < v.pcm->samples.size()) {
                        const float a = v.pcm->samples[at];
                        const float b = at + 1 < v.pcm->samples.size() ? v.pcm->samples[at + 1] : 0.f;
                        sample = std::fma(b - a, static_cast<float>(v.frac) * weight, a);
                    }
                }
                const float gain = v.fader.next();
                const float send = i < 64 ? send_start + static_cast<float>(i) * step : flat;
                const float output = sample * gain * send;
                bus[0][i] += output; v.last_output = output;
                const std::uint64_t total = std::uint64_t(v.frac) + std::uint64_t(v.step);
                v.frame += total >> 16; v.frac = static_cast<std::uint32_t>(total & 0xffffu);
            }
            v.started = true;
            v.send_current = record_.gain;
        }
    }
};

} // namespace skate3::viewer::audio
