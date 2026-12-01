#pragma once
// Process-wide audio output selection for every WinMM stream the viewer opens.
//
//   device       (default) the real WinMM device, unchanged behaviour.
//   null         every stream is consumed in real time and discarded: nothing reaches the speakers.
//   wav:<path>   as null, but the streams are mixed into one 48 kHz 5.1 PCM16 WAV (FL FR FC LFE BL BR).
//
// Chosen with --audio-out SPEC (deck viewer) or the SKATE3_AUDIO_OUT environment variable (any host).
// The s3_waveOut* functions have the WinMM signatures, so the existing outputs call them instead of
// waveOut*: in device mode they forward, otherwise a virtual stream emulates the WinMM buffer
// semantics (WHDR_PREPARED / INQUEUE / DONE, BEGINLOOP|ENDLOOP loops, reset, TIME_SAMPLES position)
// and one mixer thread pulls every open stream at 48 kHz by the wall clock, the way the device would.
// Mono / stereo streams go to FL/FR (WinMM's own up-mix), 6-channel streams map 1:1, other rates are
// resampled linearly. HOST test plumbing only: TU3 renders its single 5.1 mix in rw::audio::core; the
// virtual mixer has no retail meaning and changes nothing in the device path.
#include "skate3/io/long_path.hpp"
#include <Windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace skate3::viewer::audio {

enum class AudioOutMode { device, null, wav };

class AudioOut {
public:
    static constexpr std::uint32_t kRate = 48000;
    static constexpr int kChannels = 6;

    // Never destroyed: outputs closed by late static destructors still find it. finish() runs at exit.
    static AudioOut& get() { static AudioOut* out = new AudioOut(); return *out; }

    // "device", "null" or "wav:<path>". Must run before the first stream opens; repeating the
    // current choice later (a scene re-parsing its arguments) is accepted.
    void configure(const std::string& spec) {
        AudioOutMode mode{};
        std::string path;
        if (spec.empty() || spec == "device") mode = AudioOutMode::device;
        else if (spec == "null") mode = AudioOutMode::null;
        else if (spec.rfind("wav:", 0) == 0 && spec.size() > 4) { mode = AudioOutMode::wav; path = spec.substr(4); }
        else throw std::invalid_argument("--audio-out must be device, null or wav:<path>");
        std::lock_guard lock(mutex_);
        if (mode == mode_ && path == path_) return;
        if (opened_ > 0 || running_) throw std::logic_error("--audio-out must be chosen before audio starts");
        mode_ = mode; path_ = std::move(path);
    }
    AudioOutMode mode() const { return mode_; }
    bool virtual_output() const { return mode_ != AudioOutMode::device; }

    MMRESULT open(LPHWAVEOUT out, UINT id, LPCWAVEFORMATEX format, DWORD_PTR callback, DWORD_PTR instance, DWORD flags) {
        if (!virtual_output()) return waveOutOpen(out, id, format, callback, instance, flags);
        if (!out || !format) return MMSYSERR_INVALPARAM;
        if (format->wBitsPerSample != 16 || format->nChannels == 0 || format->nSamplesPerSec == 0) return WAVERR_BADFORMAT;
        if ((flags & CALLBACK_TYPEMASK) != CALLBACK_NULL) return MMSYSERR_NOTSUPPORTED;
        auto stream = std::make_unique<Stream>();
        stream->channels = format->nChannels;
        stream->rate = format->nSamplesPerSec;
        stream->step = double(stream->rate) / double(kRate);
        std::lock_guard lock(mutex_);
        start_locked();
        *out = reinterpret_cast<HWAVEOUT>(stream.get());
        streams_.push_back(std::move(stream));
        ++opened_;
        return MMSYSERR_NOERROR;
    }
    MMRESULT prepare(HWAVEOUT h, LPWAVEHDR header, UINT size) {
        if (!virtual_output()) return waveOutPrepareHeader(h, header, size);
        if (!header || size < sizeof(WAVEHDR)) return MMSYSERR_INVALPARAM;
        std::lock_guard lock(mutex_);
        if (!find_locked(h)) return MMSYSERR_INVALHANDLE;
        header->dwFlags = (header->dwFlags & (WHDR_BEGINLOOP | WHDR_ENDLOOP)) | WHDR_PREPARED;
        return MMSYSERR_NOERROR;
    }
    MMRESULT unprepare(HWAVEOUT h, LPWAVEHDR header, UINT size) {
        if (!virtual_output()) return waveOutUnprepareHeader(h, header, size);
        if (!header || size < sizeof(WAVEHDR)) return MMSYSERR_INVALPARAM;
        std::lock_guard lock(mutex_);
        if (!find_locked(h)) return MMSYSERR_INVALHANDLE;
        if (header->dwFlags & WHDR_INQUEUE) return WAVERR_STILLPLAYING;
        header->dwFlags &= ~DWORD(WHDR_PREPARED);
        return MMSYSERR_NOERROR;
    }
    MMRESULT write(HWAVEOUT h, LPWAVEHDR header, UINT size) {
        if (!virtual_output()) return waveOutWrite(h, header, size);
        if (!header || size < sizeof(WAVEHDR)) return MMSYSERR_INVALPARAM;
        std::lock_guard lock(mutex_);
        Stream* s = find_locked(h);
        if (!s) return MMSYSERR_INVALHANDLE;
        if (!(header->dwFlags & WHDR_PREPARED)) return WAVERR_UNPREPARED;
        header->dwFlags = (header->dwFlags & ~DWORD(WHDR_DONE)) | WHDR_INQUEUE;
        s->queue.push_back({header, 0, header->dwLoops});
        return MMSYSERR_NOERROR;
    }
    MMRESULT reset(HWAVEOUT h) {
        if (!virtual_output()) return waveOutReset(h);
        std::lock_guard lock(mutex_);
        Stream* s = find_locked(h);
        if (!s) return MMSYSERR_INVALHANDLE;
        s->flush();
        return MMSYSERR_NOERROR;
    }
    MMRESULT close(HWAVEOUT h) {
        if (!virtual_output()) return waveOutClose(h);
        std::lock_guard lock(mutex_);
        for (auto it = streams_.begin(); it != streams_.end(); ++it)
            if (reinterpret_cast<HWAVEOUT>(it->get()) == h) {
                if (!(*it)->queue.empty()) return WAVERR_STILLPLAYING;
                streams_.erase(it);
                return MMSYSERR_NOERROR;
            }
        return MMSYSERR_INVALHANDLE;
    }
    MMRESULT position(HWAVEOUT h, LPMMTIME time, UINT size) {
        if (!virtual_output()) return waveOutGetPosition(h, time, size);
        if (!time || size < sizeof(MMTIME)) return MMSYSERR_INVALPARAM;
        std::lock_guard lock(mutex_);
        Stream* s = find_locked(h);
        if (!s) return MMSYSERR_INVALHANDLE;
        time->wType = TIME_SAMPLES;
        time->u.sample = static_cast<DWORD>(s->played);
        return MMSYSERR_NOERROR;
    }

    // Stops the virtual mixer, completes the WAV and prints the summary line. Idempotent.
    void finish() {
        {
            std::lock_guard lock(mutex_);
            if (!running_) return;
            running_ = false;
            finished_ = true;
        }
        if (thread_.joinable()) thread_.join();
        std::lock_guard lock(mutex_);
        if (virtual_output() && opened_ > 0) {
            if (wav_) { patch_wav(); wav_.close(); }
            const double rms = frames_ ? std::sqrt(sum_squares_ / double(frames_ * kChannels)) : 0.0;
            std::cout << "AUDIO_OUT mode=" << (mode_ == AudioOutMode::wav ? "wav" : "null") << " streams_opened=" << opened_
                      << " frames=" << frames_ << " seconds=" << double(frames_) / kRate << " nonzero_frames=" << nonzero_frames_
                      << " peak=" << peak_ << " rms=" << rms << (path_.empty() ? std::string() : " path=" + path_) << std::endl;
        }
    }

private:
    struct Queued { LPWAVEHDR header; std::size_t offset; DWORD loops; };
    struct Stream {
        int channels{};
        std::uint32_t rate{};
        double step{1.0}, phase{};          // source frames per output frame, fractional read position
        std::deque<Queued> queue;
        std::array<float, 8> previous{}, next{}; // interpolation pair for non-48 kHz streams
        bool primed{};
        std::uint64_t played{};             // source frames consumed (TIME_SAMPLES)

        static void mark_done(LPWAVEHDR h) {
            h->dwFlags = (h->dwFlags & ~DWORD(WHDR_INQUEUE)) | WHDR_DONE;
        }
        void flush() {
            for (auto& q : queue) mark_done(q.header);
            queue.clear(); played = 0; phase = 0; primed = false;
        }
        // Reads one source frame into `frame`; false when the queue is empty (underrun).
        bool read_frame(std::array<float, 8>& frame) {
            while (!queue.empty()) {
                auto& q = queue.front();
                const std::size_t bytes = std::size_t(channels) * 2;
                if (q.offset + bytes <= q.header->dwBufferLength) {
                    const auto* p = reinterpret_cast<const std::int16_t*>(q.header->lpData + q.offset);
                    for (int c = 0; c < channels && c < 8; ++c) frame[c] = p[c] * (1.f / 32768.f);
                    q.offset += bytes; ++played;
                    return true;
                }
                const bool looped = (q.header->dwFlags & WHDR_BEGINLOOP) && (q.header->dwFlags & WHDR_ENDLOOP);
                if (looped && q.loops > 1 && q.header->dwBufferLength >= bytes) { if (q.loops != 0xFFFFFFFFu) --q.loops; q.offset = 0; continue; }
                mark_done(q.header);
                queue.pop_front();
            }
            return false;
        }
        // Adds this stream's next output frame (48 kHz) into the 6-channel `out`.
        void mix_frame(float* out) {
            std::array<float, 8> f{};
            if (rate == kRate) {
                if (!read_frame(f)) return;
            } else {
                if (!primed) { if (!read_frame(previous) || !read_frame(next)) return; primed = true; phase = 0; }
                while (phase >= 1.0) {
                    previous = next;
                    if (!read_frame(next)) { primed = false; return; }
                    phase -= 1.0;
                }
                const float t = float(phase);
                for (int c = 0; c < 8; ++c) f[c] = previous[c] + (next[c] - previous[c]) * t;
                phase += step;
            }
            if (channels == 1) { out[0] += f[0]; out[1] += f[0]; }
            else if (channels < 6) { out[0] += f[0]; out[1] += f[1]; }
            else for (int c = 0; c < 6; ++c) out[c] += f[c];
        }
    };

    AudioOut() {
        char* v = nullptr; std::size_t n = 0;
        if (_dupenv_s(&v, &n, "SKATE3_AUDIO_OUT") == 0 && v) {
            try { configure(v); } catch (const std::exception& e) { std::cerr << "SKATE3_AUDIO_OUT ignored: " << e.what() << '\n'; }
        }
        std::free(v);
    }
    Stream* find_locked(HWAVEOUT h) {
        for (auto& s : streams_) if (reinterpret_cast<HWAVEOUT>(s.get()) == h) return s.get();
        return nullptr;
    }
    void start_locked() {
        if (running_ || finished_) return;
        if (mode_ == AudioOutMode::wav) {
            wav_.open(path_, std::ios::binary | std::ios::trunc);
            if (!wav_) throw std::runtime_error("Cannot write --audio-out WAV: " + path_);
            write_wav_header(0);
        }
        running_ = true;
        t0_ = std::chrono::steady_clock::now();
        thread_ = std::thread([this] { run(); });
        std::atexit([] { AudioOut::get().finish(); });
    }
    void write_wav_header(std::uint32_t data_bytes) {
        const auto put32 = [&](std::uint32_t v) { wav_.write(reinterpret_cast<const char*>(&v), 4); };
        const auto put16 = [&](std::uint16_t v) { wav_.write(reinterpret_cast<const char*>(&v), 2); };
        wav_.write("RIFF", 4); put32(36 + data_bytes); wav_.write("WAVEfmt ", 8); put32(16);
        put16(1); put16(kChannels); put32(kRate); put32(kRate * kChannels * 2); put16(kChannels * 2); put16(16);
        wav_.write("data", 4); put32(data_bytes);
    }
    void patch_wav() {
        const auto here = wav_.tellp();
        wav_.seekp(0);
        const std::uint64_t bytes = frames_ * kChannels * 2;
        write_wav_header(static_cast<std::uint32_t>(std::min<std::uint64_t>(bytes, 0xFFFFFFF0u - 36)));
        wav_.seekp(here);
        wav_.flush();
    }
    void run() {
        constexpr std::size_t kBlock = 256;
        std::vector<float> mix(kBlock * kChannels);
        std::vector<std::int16_t> pcm(kBlock * kChannels);
        auto last_patch = std::chrono::steady_clock::now();
        for (;;) {
            {
                std::lock_guard lock(mutex_);
                if (!running_) break;
                const auto now = std::chrono::steady_clock::now();
                const auto due = static_cast<std::uint64_t>(std::chrono::duration<double>(now - t0_).count() * kRate);
                while (frames_ + kBlock <= due) {
                    std::fill(mix.begin(), mix.end(), 0.f);
                    for (std::size_t i = 0; i < kBlock; ++i)
                        for (auto& s : streams_) s->mix_frame(mix.data() + i * kChannels);
                    for (std::size_t i = 0; i < kBlock; ++i) {
                        bool any = false;
                        for (int c = 0; c < kChannels; ++c) {
                            const float v = mix[i * kChannels + c];
                            const auto q = static_cast<std::int16_t>(std::lround(std::clamp(v, -1.f, 32767.f / 32768.f) * 32768.f));
                            pcm[i * kChannels + c] = q;
                            any |= q != 0;
                            peak_ = (std::max)(peak_, std::fabs(v));
                            sum_squares_ += double(v) * v;
                        }
                        nonzero_frames_ += any;
                    }
                    if (wav_) wav_.write(reinterpret_cast<const char*>(pcm.data()), std::streamsize(pcm.size() * 2));
                    frames_ += kBlock;
                }
                if (wav_ && now - last_patch > std::chrono::milliseconds(500)) { patch_wav(); last_patch = now; }
            }
            Sleep(2);
        }
    }

    std::mutex mutex_;
    AudioOutMode mode_{AudioOutMode::device};
    std::string path_;
    std::vector<std::unique_ptr<Stream>> streams_;
    std::thread thread_;
    bool running_{}, finished_{}; // finished_: finish() ran (at exit); a late writer must not reopen the WAV
    std::chrono::steady_clock::time_point t0_{};
    skate3::io::ofstream wav_;
    std::uint64_t frames_{}, nonzero_frames_{}, opened_{};
    double sum_squares_{};
    float peak_{};
};

// HOST test plumbing (2026-11-11, the user hears test runs while gaming): a --hidden run plays nothing. Its audio still
// runs (--audio-out null: consumed in real time and thrown away) so audio checks keep working, unless the run chose an
// output itself: --audio-out device|null|wav:<path>, --hidden-audio (main's opt-out: the real device), or the
// SKATE3_AUDIO_OUT environment variable. Call first thing in main, before any stream can open.
inline void hidden_runs_discard_audio(int argc, char** argv) {
    bool hidden = false, chosen = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        hidden = hidden || a == "--hidden";
        chosen = chosen || a == "--audio-out" || a == "--hidden-audio";
    }
    char* v = nullptr; std::size_t n = 0;
    if (_dupenv_s(&v, &n, "SKATE3_AUDIO_OUT") == 0 && v) chosen = true;
    std::free(v);
    if (hidden && !chosen) {
        AudioOut::get().configure("null");
        std::cout << "AUDIO_OUT null: --hidden run without --audio-out (nothing reaches the speakers)\n";
    }
}

} // namespace skate3::viewer::audio

// WinMM-signature entry points used by every viewer output (see the header comment).
inline MMRESULT s3_waveOutOpen(LPHWAVEOUT o, UINT id, LPCWAVEFORMATEX f, DWORD_PTR cb, DWORD_PTR inst, DWORD fl) { return skate3::viewer::audio::AudioOut::get().open(o, id, f, cb, inst, fl); }
inline MMRESULT s3_waveOutPrepareHeader(HWAVEOUT h, LPWAVEHDR w, UINT n) { return skate3::viewer::audio::AudioOut::get().prepare(h, w, n); }
inline MMRESULT s3_waveOutUnprepareHeader(HWAVEOUT h, LPWAVEHDR w, UINT n) { return skate3::viewer::audio::AudioOut::get().unprepare(h, w, n); }
inline MMRESULT s3_waveOutWrite(HWAVEOUT h, LPWAVEHDR w, UINT n) { return skate3::viewer::audio::AudioOut::get().write(h, w, n); }
inline MMRESULT s3_waveOutReset(HWAVEOUT h) { return skate3::viewer::audio::AudioOut::get().reset(h); }
inline MMRESULT s3_waveOutClose(HWAVEOUT h) { return skate3::viewer::audio::AudioOut::get().close(h); }
inline MMRESULT s3_waveOutGetPosition(HWAVEOUT h, LPMMTIME t, UINT n) { return skate3::viewer::audio::AudioOut::get().position(h, t, n); }
