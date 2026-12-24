#pragma once
// Opt-in diagnostic capture of everything the separate WinMM streams submit,
// folded to one mono 48 kHz timeline (SKATE3_AUDIO_CAPTURE=<path.wav>). Each
// continuous stream is placed by its own sample cursor from the wall-clock time
// of its first block; one-shots are placed at the wall-clock time they start.
// Fold: L = FL + 0.707 C + 0.707 BL, R = FR + 0.707 C + 0.707 BR, mono = (L + R) / 2.
#include "replay_sound.hpp"
#include <algorithm>
#include "skate3/io/long_path.hpp"
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace skate3::viewer::audio {

class AudioCapture {
    std::string path_;
    std::vector<float> mono_;
    std::mutex mutex_;
    std::chrono::steady_clock::time_point t0_{std::chrono::steady_clock::now()};
    std::unordered_map<const void*, std::size_t> cursors_;
    struct Track { std::string label; std::size_t start{}; std::vector<float> mono; };
    std::unordered_map<const void*, std::size_t> track_of_;
    std::unordered_map<const void*, std::size_t> diagnostic_track_of_;
    std::vector<Track> tracks_;
    std::unordered_map<std::string, std::size_t> one_shot_track_of_;
    bool stems_{};
    bool engine_anchor_set_{};
    std::size_t engine_anchor_{};
    static constexpr std::size_t kMax = 48000u * 600u;

    AudioCapture() {
        char* v = nullptr; std::size_t n = 0;
        if (_dupenv_s(&v, &n, "SKATE3_AUDIO_CAPTURE") == 0 && v) path_ = v;
        std::free(v);
        v = nullptr;
        if (_dupenv_s(&v, &n, "SKATE3_ENGINE_STEMS") == 0 && v) stems_ = v[0] != 0 && v[0] != '0';
        std::free(v);
    }
    std::size_t now_frame() const {
        const auto dt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
        return static_cast<std::size_t>(dt * 48000.0);
    }
    static float fold(const std::int16_t* f, int channels) {
        constexpr float k = 1.f / 32768.f;
        if (channels == 1) return f[0] * k;
        if (channels == 2) return (f[0] + f[1]) * 0.5f * k;
        const float l = f[0] + 0.707f * f[2] + 0.707f * f[4], r = f[1] + 0.707f * f[2] + 0.707f * f[5];
        return (l + r) * 0.5f * k;
    }
    void mix(std::size_t at, const std::int16_t* pcm, std::size_t frames, int channels) {
        if (at >= kMax) return;
        frames = (std::min)(frames, kMax - at);
        if (mono_.size() < at + frames) mono_.resize(at + frames, 0.f);
        for (std::size_t i = 0; i < frames; ++i) mono_[at + i] += fold(pcm + i * channels, channels);
    }
public:
    static AudioCapture& get() { static AudioCapture c; return c; }
    bool enabled() const { return !path_.empty(); }
    // A continuous stream identified by `stream`.
    void stream(const void* stream, const std::int16_t* pcm, std::size_t frames, int channels, const char* label = "stream") {
        ReplaySound::get().feed(stream, pcm, frames, channels, label); // ==== replay sound ==== the Replay Editor's recording
        if (!enabled()) return;
        std::lock_guard lock(mutex_);
        auto [it, fresh] = cursors_.try_emplace(stream, 0);
        if (fresh) {
            it->second = now_frame();
            track_of_[stream] = tracks_.size();
            tracks_.push_back({label, it->second, {}});
        }
        auto& track = tracks_[track_of_[stream]];
        for (std::size_t i = 0; i < frames && track.mono.size() < kMax; ++i) track.mono.push_back(fold(pcm + i * channels, channels));
        mix(it->second, pcm, frames, channels);
        it->second += frames;
    }
    // Diagnostic-only stem: record an already separated float stream without
    // adding it to the combined capture a second time.
    void diagnostic_stem(const void* stream, const float* pcm, std::size_t frames, int channels, const char* label) {
        if (!enabled()) return;
        std::lock_guard lock(mutex_);
        auto [it, fresh] = diagnostic_track_of_.try_emplace(stream, tracks_.size());
        if (fresh) tracks_.push_back({label, now_frame(), {}});
        auto& track = tracks_[it->second];
        for (std::size_t i = 0; i < frames && track.mono.size() < kMax; ++i) {
            const float* f = pcm + i * channels;
            if (channels == 1) track.mono.push_back(f[0]);
            else if (channels == 2) track.mono.push_back((f[0] + f[1]) * 0.5f);
            else {
                const float l = f[0] + 0.707f * f[2] + 0.707f * f[4];
                const float r = f[1] + 0.707f * f[2] + 0.707f * f[5];
                track.mono.push_back((l + r) * 0.5f);
            }
        }
    }
    void one_shot(const std::int16_t* pcm, std::size_t frames, int channels, const char* label = "splice_one_shots") {
        if (!enabled()) return;
        std::lock_guard lock(mutex_);
        const auto at = now_frame();
        mix(at, pcm, frames, channels);
        auto [track_it, inserted] = one_shot_track_of_.try_emplace(label, tracks_.size());
        if (inserted) tracks_.push_back({label, 0, {}});
        auto& track = tracks_[track_it->second];
        if (track.mono.size() < at + frames && at + frames < kMax) track.mono.resize(at + frames, 0.f);
        for (std::size_t i = 0; i < frames && at + i < track.mono.size(); ++i) track.mono[at + i] += fold(pcm + i * channels, channels);
    }
    // Diagnostic-only (SKATE3_ENGINE_STEMS=1): what one audio-engine voice sends into one sub mix, as its own track,
    // placed by the engine's sample clock. Not added to the combined capture (the engine's master track has it).
    bool stems_enabled() const { return stems_ && enabled(); }
    void engine_stem(const std::string& label, std::size_t engine_frame, const float* mono, std::size_t frames) {
        if (!stems_enabled()) return;
        std::lock_guard lock(mutex_);
        if (!engine_anchor_set_) {
            const auto now = now_frame();
            engine_anchor_ = now > engine_frame ? now - engine_frame : 0;
            engine_anchor_set_ = true;
        }
        const auto at = engine_anchor_ + engine_frame;
        if (at + frames >= kMax) return;
        auto [track_it, inserted] = one_shot_track_of_.try_emplace(label, tracks_.size());
        if (inserted) tracks_.push_back({label, 0, {}});
        auto& track = tracks_[track_it->second];
        if (track.mono.size() < at + frames) track.mono.resize(at + frames, 0.f);
        for (std::size_t i = 0; i < frames; ++i) track.mono[at + i] += mono[i];
    }
    static void write(const std::string& path, const std::vector<float>& mono_) {
        skate3::io::ofstream out(path, std::ios::binary);
        const auto put32 = [&](std::uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
        const auto put16 = [&](std::uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };
        const auto bytes = static_cast<std::uint32_t>(mono_.size() * 2);
        out.write("RIFF", 4); put32(36 + bytes); out.write("WAVEfmt ", 8); put32(16); put16(1); put16(1);
        put32(48000); put32(96000); put16(2); put16(16); out.write("data", 4); put32(bytes);
        for (const float s : mono_) put16(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp(s, -1.f, 32767.f / 32768.f) * 32768.f)));
    }
    ~AudioCapture() {
        if (!enabled() || mono_.empty()) return;
        write(path_, mono_);
        skate3::io::ofstream index(path_ + ".tracks.txt");
        for (std::size_t n = 0; n < tracks_.size(); ++n) {
            std::vector<float> placed(tracks_[n].start, 0.f);
            placed.insert(placed.end(), tracks_[n].mono.begin(), tracks_[n].mono.end());
            write(path_ + "." + std::to_string(n) + ".wav", placed);
            index << n << ' ' << tracks_[n].label << '\n';
        }
    }
};

} // namespace skate3::viewer::audio
