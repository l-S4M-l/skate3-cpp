#pragma once
// Music stream playback: the decoded PathFinder segments (tools/prepare_music_audio.py ->
// private/game-audio/music/<set>/NNNNN.wav, PCM16 stereo 44.1 kHz, one WAV per MPF stream segment) played back to
// back without gaps on one stereo stream, with a linear gain ramp for fades.
//
// HOST: TU3 streams the .mus through rw::audio::core (Path::PathTrackRWAudioCoreStream, EaXmaDec) into its music
// master voice (AudioCore::CreateMusicMasterVoice); the port decodes at install time (no native XMA2 decoder) and
// plays here. What plays, when, and how loud is decided by the caller (the MusicSystem port); this class only
// renders the queue it is given. Output goes through s3_waveOut* (audio_device.hpp), so --audio-out applies.
#include "skate3/io/long_path.hpp"
#include "audio_capture.hpp"
#include "audio_device.hpp"

#include <Windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace skate3::viewer::audio {

// One decoded segment: interleaved stereo PCM16.
struct MusicPcm {
    std::uint32_t rate{};
    std::vector<std::int16_t> lr;
    std::size_t frames() const { return lr.size() / 2; }
};

inline std::shared_ptr<const MusicPcm> load_music_wav(const std::filesystem::path& path) {
    skate3::io::ifstream f(path, std::ios::binary);
    if (!f) return nullptr;
    std::vector<std::uint8_t> b = skate3::io::read_rest(f);
    const auto le32 = [&](std::size_t o) { return o + 4 <= b.size() ? std::uint32_t(b[o]) | (std::uint32_t(b[o + 1]) << 8) | (std::uint32_t(b[o + 2]) << 16) | (std::uint32_t(b[o + 3]) << 24) : 0u; };
    const auto le16 = [&](std::size_t o) { return o + 2 <= b.size() ? std::uint32_t(b[o]) | (std::uint32_t(b[o + 1]) << 8) : 0u; };
    if (b.size() < 12 || std::memcmp(b.data(), "RIFF", 4) != 0 || std::memcmp(b.data() + 8, "WAVE", 4) != 0) return nullptr;
    std::uint32_t channels = 0, rate = 0, bits = 0;
    const std::uint8_t* data = nullptr; std::size_t bytes = 0;
    for (std::size_t at = 12; at + 8 <= b.size();) {
        const auto size = le32(at + 4);
        if (std::memcmp(b.data() + at, "fmt ", 4) == 0) { channels = le16(at + 10); rate = le32(at + 12); bits = le16(at + 22); }
        else if (std::memcmp(b.data() + at, "data", 4) == 0) { data = b.data() + at + 8; bytes = std::min<std::size_t>(size, b.size() - at - 8); }
        at += 8 + size + (size & 1);
    }
    if (!data || bits != 16 || (channels != 1 && channels != 2) || rate == 0) return nullptr;
    auto pcm = std::make_shared<MusicPcm>();
    pcm->rate = rate;
    const std::size_t frames = bytes / (2 * channels);
    pcm->lr.resize(frames * 2);
    for (std::size_t i = 0; i < frames; ++i) {
        std::int16_t l, r;
        std::memcpy(&l, data + (i * channels) * 2, 2);
        r = l;
        if (channels == 2) std::memcpy(&r, data + (i * 2 + 1) * 2, 2);
        pcm->lr[i * 2] = l; pcm->lr[i * 2 + 1] = r;
    }
    return pcm;
}

// The decoded segments of one MPF set (ipod / game / world / overlays), loaded on demand and kept in a small cache.
class MusicSegmentLibrary {
    std::filesystem::path root_;
    mutable std::mutex mutex_;
    mutable std::map<std::string, std::shared_ptr<const MusicPcm>> cache_;
    mutable std::deque<std::string> order_;
    static constexpr std::size_t kCached = 24;
public:
    explicit MusicSegmentLibrary(std::filesystem::path root) : root_(std::move(root)) {}
    const std::filesystem::path& root() const { return root_; }
    bool has_set(const std::string& set) const { return skate3::io::is_directory(root_ / set); }
    std::filesystem::path segment_path(const std::string& set, std::uint32_t subsong) const {
        char name[16]; std::snprintf(name, sizeof name, "%05u.wav", subsong);
        return root_ / set / name;
    }
    std::shared_ptr<const MusicPcm> segment(const std::string& set, std::uint32_t subsong) const {
        return file(segment_path(set, subsong));
    }
    std::shared_ptr<const MusicPcm> file(const std::filesystem::path& path) const {
        const auto key = path.string();
        {
            std::lock_guard lock(mutex_);
            if (const auto it = cache_.find(key); it != cache_.end()) return it->second;
        }
        auto pcm = load_music_wav(path);
        std::lock_guard lock(mutex_);
        if (!pcm) return nullptr;
        cache_[key] = pcm; order_.push_back(key);
        while (order_.size() > kCached) { cache_.erase(order_.front()); order_.pop_front(); }
        return pcm;
    }
};

// A gapless queue of PCM pieces on one stereo stream. The game thread queues pieces (already loaded) and sets the
// gain target; the render thread mixes. All pieces share the stream's rate (44.1 kHz for the retail music).
class MusicStream {
public:
    struct Piece { std::shared_ptr<const MusicPcm> pcm; std::uint64_t tag{}; };
    struct Stats { std::uint64_t blocks{}, nonzero_blocks{}, underruns{}, pieces_played{}; float peak{}; };

    explicit MusicStream(std::uint32_t rate = 44100) : rate_(rate) {
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM; format.nChannels = 2; format.nSamplesPerSec = rate_;
        format.wBitsPerSample = 16; format.nBlockAlign = 4; format.nAvgBytesPerSec = rate_ * 4;
        if (s3_waveOutOpen(&device_, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            throw std::runtime_error("Cannot open music audio output");
        try {
            for (auto& b : buffers_) {
                b.header = {}; b.header.lpData = reinterpret_cast<LPSTR>(b.pcm.data()); b.header.dwBufferLength = static_cast<DWORD>(sizeof(b.pcm));
                if (s3_waveOutPrepareHeader(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR ||
                    s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR)
                    throw std::runtime_error("Cannot prepare music audio buffer");
            }
            running_ = true;
            worker_ = std::thread([this] { run(); });
        } catch (...) { release(); throw; }
    }
    MusicStream(const MusicStream&) = delete;
    MusicStream& operator=(const MusicStream&) = delete;
    ~MusicStream() {
        release();
        std::cout << "MUSIC_OUTPUT blocks=" << stats_.blocks << " nonzero=" << stats_.nonzero_blocks << " underruns=" << stats_.underruns
                  << " pieces=" << stats_.pieces_played << " peak=" << stats_.peak << std::endl;
    }

    void queue(Piece piece) { std::lock_guard lock(mutex_); if (piece.pcm) pieces_.push_back(std::move(piece)); }
    // Drops everything queued or playing (an immediate stop; fades are the caller's gain ramp before this).
    void clear() { std::lock_guard lock(mutex_); pieces_.clear(); position_ = 0; fraction_ = 0.0; }
    // Pieces not yet finished, including the one playing.
    std::size_t queued() const { std::lock_guard lock(mutex_); return pieces_.size(); }
    // ==== career story ==== frames still to play (the rest of the playing piece and every queued one), at the stream rate
    std::size_t frames_ahead() const {
        std::lock_guard lock(mutex_);
        std::size_t n = 0;
        for (const auto& p : pieces_) n += p.pcm->frames();
        return n > position_ ? n - position_ : 0;
    }
    // Tag of the piece playing now (0 when idle) and its position in frames.
    std::uint64_t playing_tag() const { std::lock_guard lock(mutex_); return pieces_.empty() ? 0 : pieces_.front().tag; }
    std::size_t playing_frame() const { std::lock_guard lock(mutex_); return position_; }
    // Linear ramp to `gain` over `seconds` (0 = at once).
    void set_gain(float gain, float seconds = 0.f) {
        std::lock_guard lock(mutex_);
        target_ = std::max(0.f, gain);
        step_ = seconds > 0.f ? std::abs(target_ - gain_) / (seconds * static_cast<float>(rate_)) : 0.f;
        if (step_ == 0.f) gain_ = target_;
    }
    float gain() const { std::lock_guard lock(mutex_); return gain_; }
    float target_gain() const { std::lock_guard lock(mutex_); return target_; }
    // Playback-rate multiplier ramp (MusicCore PAUSE / RESUME: PATH pitch to 0 and back to 1.0, linear). At pitch 0
    // the stream holds its position and outputs silence.
    void set_pitch(float pitch, float seconds = 0.f) {
        std::lock_guard lock(mutex_);
        pitch_target_ = std::max(0.f, pitch);
        pitch_step_ = seconds > 0.f ? std::abs(pitch_target_ - pitch_) / (seconds * static_cast<float>(rate_)) : 0.f;
        if (pitch_step_ == 0.f) pitch_ = pitch_target_;
    }
    float pitch() const { std::lock_guard lock(mutex_); return pitch_; }
    void set_paused(bool paused) { std::lock_guard lock(mutex_); paused_ = paused; }
    bool failed() const { return failed_.load(); }
    Stats stats() const { std::lock_guard lock(mutex_); return stats_; }
    // The music's level as SFXObj_VU reads it from the Music Master's VuMeter (see render).
    float vu() const { return vu_.load(std::memory_order_relaxed); }

private:
    static constexpr std::size_t kFrames = 1024;
    static constexpr std::size_t kBuffers = 6;
    struct Buffer { WAVEHDR header{}; std::array<std::int16_t, kFrames * 2> pcm{}; };
    std::uint32_t rate_;
    HWAVEOUT device_{};
    std::array<Buffer, kBuffers> buffers_{};
    std::thread worker_;
    std::atomic_bool running_{}, failed_{};
    std::atomic<float> vu_{};
    mutable std::mutex mutex_;
    std::deque<Piece> pieces_;
    std::size_t position_{};
    double fraction_{};
    float gain_{0.f}, target_{0.f}, step_{0.f};
    float pitch_{1.f}, pitch_target_{1.f}, pitch_step_{0.f};
    bool paused_{};
    Stats stats_;

    // The frame `ahead` frames after the read position, crossing into the next piece (linear interpolation partner).
    bool frame_at(std::size_t ahead, float& l, float& r) const {
        std::size_t at = position_ + ahead;
        for (const auto& piece : pieces_) {
            if (at < piece.pcm->frames()) { l = piece.pcm->lr[at * 2] * (1.f / 32768.f); r = piece.pcm->lr[at * 2 + 1] * (1.f / 32768.f); return true; }
            at -= piece.pcm->frames();
        }
        return false;
    }
    void render(std::array<std::int16_t, kFrames * 2>& out) {
        std::lock_guard lock(mutex_);
        bool any = false;
        double square_l = 0.0, square_r = 0.0;
        for (std::size_t i = 0; i < kFrames; ++i) {
            float l = 0.f, r = 0.f;
            if (!paused_) {
                while (!pieces_.empty() && position_ >= pieces_.front().pcm->frames()) { position_ -= pieces_.front().pcm->frames(); pieces_.pop_front(); ++stats_.pieces_played; }
                if (!pieces_.empty() && pitch_ > 0.f) {
                    float l1 = 0.f, r1 = 0.f;
                    frame_at(0, l, r);
                    if (fraction_ > 0.0 && frame_at(1, l1, r1)) {
                        const float t = static_cast<float>(fraction_);
                        l += (l1 - l) * t; r += (r1 - r) * t;
                    }
                    fraction_ += pitch_;
                    const auto whole = static_cast<std::size_t>(fraction_);
                    position_ += whole; fraction_ -= static_cast<double>(whole);
                } else if (pieces_.empty() && target_ > 0.f) { ++stats_.underruns; }
                if (gain_ < target_) gain_ = std::min(target_, gain_ + step_);
                else if (gain_ > target_) gain_ = std::max(target_, gain_ - step_);
                if (pitch_ < pitch_target_) pitch_ = std::min(pitch_target_, pitch_ + pitch_step_);
                else if (pitch_ > pitch_target_) pitch_ = std::max(pitch_target_, pitch_ - pitch_step_);
            }
            l *= gain_; r *= gain_;
            square_l += static_cast<double>(l) * l; square_r += static_cast<double>(r) * r;
            const auto ql = static_cast<std::int16_t>(std::lround(std::clamp(l, -1.f, 32767.f / 32768.f) * 32768.f));
            const auto qr = static_cast<std::int16_t>(std::lround(std::clamp(r, -1.f, 32767.f / 32768.f) * 32768.f));
            out[i * 2] = ql; out[i * 2 + 1] = qr;
            any |= ql != 0 || qr != 0;
            stats_.peak = std::max({stats_.peak, std::abs(l), std::abs(r)});
        }
        ++stats_.blocks; stats_.nonzero_blocks += any;
        // What TU3's Music Master VuMeter gives SFXObj_VU (824EDBE8): each channel's RMS over its window (HOST: this
        // 23 ms block for the plug-in's 30 ms) averaged over mix channels 0..4, of which the music fills two.
        vu_.store(static_cast<float>((std::sqrt(square_l / kFrames) + std::sqrt(square_r / kFrames)) * 0.2), std::memory_order_relaxed);
    }
    void run() {
        while (running_.load()) {
            for (auto& b : buffers_) {
                if (!(b.header.dwFlags & WHDR_DONE)) continue;
                render(b.pcm);
                AudioCapture::get().stream(this, b.pcm.data(), kFrames, 2, "music");
                if (!running_.load()) break;
                if (s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR) { failed_ = true; running_ = false; break; }
            }
            Sleep(2);
        }
    }
    void release() {
        running_ = false;
        if (device_) s3_waveOutReset(device_);
        if (worker_.joinable()) worker_.join();
        if (device_) {
            for (auto& b : buffers_) if (b.header.dwFlags & WHDR_PREPARED) s3_waveOutUnprepareHeader(device_, &b.header, sizeof(b.header));
            s3_waveOutClose(device_); device_ = nullptr;
        }
    }
};

} // namespace skate3::viewer::audio
