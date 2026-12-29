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
#include "eaac_decode.hpp"

#include <Windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iostream>
#include <span>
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

// One of the game's own samples (eaac_decode.hpp); null, and why, when it cannot be played here.
inline std::shared_ptr<const MusicPcm> decode_music(std::span<const std::uint8_t> header, std::shared_ptr<const std::vector<std::uint8_t>> body, std::string& why) {
    const auto eaac = decode_eaac(header, std::move(body), &why);
    if (!eaac) return nullptr;
    if (eaac->channels == 0 || eaac->channels > 2) { why = "not mono / stereo"; return nullptr; }
    auto pcm = std::make_shared<MusicPcm>();
    pcm->rate = eaac->rate;
    pcm->lr.resize(static_cast<std::size_t>(eaac->frames) * 2);
    for (std::size_t i = 0; i < eaac->frames; ++i) {
        const auto l = eaac->interleaved[i * eaac->channels];
        pcm->lr[i * 2] = l;
        pcm->lr[i * 2 + 1] = eaac->channels == 2 ? eaac->interleaved[i * 2 + 1] : l;
    }
    return pcm;
}

// The decoded segments of one MPF set (ipod / game / world), loaded on demand and kept in a small cache.
class MusicSegmentLibrary {
    std::filesystem::path root_;
    mutable std::mutex mutex_;
    mutable std::map<std::string, std::shared_ptr<const MusicPcm>> cache_;
    mutable std::deque<std::string> order_;
    static constexpr std::size_t kCached = 24;
    // ==== retail direct ==== (research/AUDIO_CORE_PORT.md "Retail files only") a set read from the player's own <Set>_Stream.mus
    // instead of the converted NNNNN.wav: RECOVERED layout (2026-11-28, checked against the converted manifest's IPOD segments'
    // frame counts): the .mus starts with 28-byte index entries at 0x28 (u32 hash, u32 index << 16, u32 header slot, u32 sns
    // offset / 128, u32 header size 8, u32 ?, u32 0), one per MPF sample in order; the sample's 8-byte EA SNR header is at slot x 16
    // (version 0, EA-XMA, stereo, 44.1 kHz) and its SNS chunks at sns offset x 128. Subsong k (1-based, the MPF node's index) is
    // sample k - 1. Decoded with the audio engine's own codec (eaac_decode.hpp); the next subsong is decoded ahead on a worker (a
    // song is a run of consecutive segments), so the game thread rarely waits for one.
    struct RetailSegment { std::array<std::uint8_t, 8> header{}; std::uint64_t offset{}, length{}; };
    struct RetailSet { std::filesystem::path mus; std::vector<RetailSegment> segments; };
    std::map<std::string, RetailSet> retail_;
    mutable std::map<std::string, std::shared_future<std::shared_ptr<const MusicPcm>>> ahead_;
    static std::shared_ptr<const MusicPcm> decode_retail(const RetailSet& set, std::uint32_t subsong) {
        if (subsong == 0 || subsong > set.segments.size()) return nullptr;
        const auto began = std::chrono::steady_clock::now();
        struct Timing { // one line per decode (a segment is ~9.5 s of music): how long it took, for the hitch checks
            std::chrono::steady_clock::time_point began; std::uint32_t subsong; const std::filesystem::path& mus;
            ~Timing() { std::cout << "MUSIC segment " << subsong << " of " << mus.filename().string() << " decoded in "
                                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count() << " ms\n"; }
        } timing{began, subsong, set.mus};
        const auto& s = set.segments[subsong - 1];
        auto body = std::make_shared<std::vector<std::uint8_t>>(static_cast<std::size_t>(s.length));
        skate3::io::ifstream f(set.mus, std::ios::binary);
        if (!f) return nullptr;
        f.seekg(static_cast<std::streamoff>(s.offset));
        f.read(reinterpret_cast<char*>(body->data()), static_cast<std::streamsize>(body->size()));
        body->resize(static_cast<std::size_t>(std::max<std::streamsize>(0, f.gcount())));
        std::string why;
        auto pcm = decode_music(s.header, std::move(body), why);
        if (!pcm) std::cout << "MUSIC segment " << subsong << " of " << set.mus.filename().string() << " not decoded: " << why << '\n';
        return pcm;
    }
    void remember(const std::string& key, std::shared_ptr<const MusicPcm> pcm) const { // caller holds mutex_
        if (cache_.contains(key)) return;
        cache_[key] = std::move(pcm); order_.push_back(key);
        while (order_.size() > kCached) { cache_.erase(order_.front()); order_.pop_front(); }
    }
public:
    explicit MusicSegmentLibrary(std::filesystem::path root) : root_(std::move(root)) {}
    const std::filesystem::path& root() const { return root_; }
    bool has_set(const std::string& set) const { return retail_.contains(set) || skate3::io::is_directory(root_ / set); }
    bool retail(const std::string& set) const { return retail_.contains(set); }
    // ==== retail direct ==== `set` from `mus`, given its MPF's sample offsets (MpfSample::sns_offset, x 128) in order. False (the set
    // not added) when the file's index does not name those samples.
    bool add_retail_set(const std::string& set, const std::filesystem::path& mus, std::span<const std::uint32_t> sns_offsets) {
        skate3::io::ifstream f(mus, std::ios::binary);
        if (!f || sns_offsets.empty()) return false;
        std::error_code ec;
        const auto size = skate3::io::file_size(mus, ec);
        if (ec) return false;
        const std::size_t count = sns_offsets.size();
        std::vector<std::uint8_t> index(0x28 + 28 * count);
        f.read(reinterpret_cast<char*>(index.data()), static_cast<std::streamsize>(index.size()));
        if (static_cast<std::size_t>(f.gcount()) != index.size()) return false;
        const auto be = [&](std::size_t at) { return std::uint32_t(index[at]) << 24 | std::uint32_t(index[at + 1]) << 16 | std::uint32_t(index[at + 2]) << 8 | index[at + 3]; };
        RetailSet r;
        r.mus = mus;
        std::vector<std::uint64_t> starts;
        for (const auto o : sns_offsets) starts.push_back(std::uint64_t(o) * 128);
        std::vector<std::uint64_t> sorted = starts;
        std::sort(sorted.begin(), sorted.end());
        for (std::size_t k = 0; k < count; ++k) {
            const std::size_t at = 0x28 + 28 * k;
            const auto slot = be(at + 8), sns = be(at + 12), header_size = be(at + 16);
            if (sns != sns_offsets[k] || header_size != 8) {
                std::cout << "MUSIC " << mus.filename().string() << ": index entry " << k << " does not match the MPF (sns " << sns << " vs " << sns_offsets[k] << ")\n";
                return false;
            }
            RetailSegment s;
            f.clear();
            f.seekg(static_cast<std::streamoff>(std::uint64_t(slot) * 16));
            f.read(reinterpret_cast<char*>(s.header.data()), 8);
            if (f.gcount() != 8 || (s.header[0] >> 4) > 1) return false;
            s.offset = starts[k];
            const auto next = std::upper_bound(sorted.begin(), sorted.end(), s.offset);
            s.length = (next == sorted.end() ? size : *next) - s.offset;
            r.segments.push_back(s);
        }
        retail_[set] = std::move(r);
        return true;
    }
    std::filesystem::path segment_path(const std::string& set, std::uint32_t subsong) const {
        char name[16]; std::snprintf(name, sizeof name, "%05u.wav", subsong);
        return root_ / set / name;
    }
    std::shared_ptr<const MusicPcm> segment(const std::string& set, std::uint32_t subsong) const {
        const auto retail = retail_.find(set);
        if (retail == retail_.end()) return file(segment_path(set, subsong));
        const auto key = set + '#' + std::to_string(subsong);
        std::shared_ptr<const MusicPcm> pcm;
        std::shared_future<std::shared_ptr<const MusicPcm>> pending;
        {
            std::lock_guard lock(mutex_);
            if (const auto it = cache_.find(key); it != cache_.end()) pcm = it->second;
            else if (const auto a = ahead_.find(key); a != ahead_.end()) { pending = a->second; ahead_.erase(a); }
        }
        if (!pcm) pcm = pending.valid() ? pending.get() : decode_retail(retail->second, subsong);
        const auto next_key = set + '#' + std::to_string(subsong + 1); // the next segment, ahead
        {
            std::lock_guard lock(mutex_);
            if (pcm) remember(key, pcm);
            for (auto it = ahead_.begin(); it != ahead_.end();) // finished prefetches no one asked for: dropped
                if (it->first != next_key && it->second.wait_for(std::chrono::seconds(0)) == std::future_status::ready) it = ahead_.erase(it); else ++it;
            if (subsong + 1 <= retail->second.segments.size() && !cache_.contains(next_key) && !ahead_.contains(next_key))
                ahead_.emplace(next_key, std::async(std::launch::async, decode_retail, std::cref(retail->second), subsong + 1).share());
        }
        return pcm;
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
    struct Stats { std::uint64_t blocks{}, nonzero_blocks{}, underruns{}, pieces_played{}, overlays{}; float peak{}; };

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
                  << " pieces=" << stats_.pieces_played << " overlays=" << stats_.overlays << " peak=" << stats_.peak << std::endl;
    }

    void queue(Piece piece) { std::lock_guard lock(mutex_); if (piece.pcm) pieces_.push_back(std::move(piece)); }
    // Drops everything queued or playing (an immediate stop; fades are the caller's gain ramp before this).
    void clear() { std::lock_guard lock(mutex_); pieces_.clear(); position_ = 0; fraction_ = 0.0; }
    // Drops what waits behind the first `pieces`.
    void keep(std::size_t pieces) { std::lock_guard lock(mutex_); if (pieces_.size() > pieces) pieces_.resize(pieces); }
    // One sound over the pieces, at a loudness of its own, from the next beat of the playing one (a bar of `beats`) on. It rings on whatever becomes of them.
    void overlay(std::shared_ptr<const MusicPcm> pcm, std::size_t beats, float gain) {
        std::lock_guard lock(mutex_);
        overlay_ = std::move(pcm); overlay_gain_ = gain / 32768.f; overlay_at_ = overlay_wait_ = 0;
        if (const std::size_t beat = pieces_.empty() ? 0 : pieces_.front().pcm->frames() / beats) overlay_wait_ = beat - position_ % beat;
    }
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
    std::shared_ptr<const MusicPcm> overlay_;
    std::size_t overlay_at_{}, overlay_wait_{};
    float overlay_gain_{};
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
            if (overlay_ && !paused_) {
                if (overlay_wait_ > 0) --overlay_wait_;
                else if (overlay_at_ < overlay_->frames()) {
                    if (overlay_at_ == 0) ++stats_.overlays;
                    l += overlay_->lr[overlay_at_ * 2] * overlay_gain_; r += overlay_->lr[overlay_at_ * 2 + 1] * overlay_gain_;
                    ++overlay_at_;
                } else overlay_.reset();
            }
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
