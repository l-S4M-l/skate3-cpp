#pragma once

#include "audio_capture.hpp"
#include "audio_device.hpp"

#include <Windows.h>
#include <mmsystem.h>
#include <mmreg.h>

#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <algorithm>
#include <utility>
#include <string>

namespace skate3::viewer::audio {

// Continuous 5.1 output for Contacts voices whose owner parameters change while
// the Splice is active. Eight 256-frame buffers keep the render callback away
// from the game/update thread.
class WinMmContactsBlockOutput {
    static constexpr std::size_t kFrames = 256;
    static constexpr std::size_t kChannels = 6;
    static constexpr std::size_t kBuffers = 8;
    struct Buffer { WAVEHDR header{}; std::array<std::int16_t, kFrames * kChannels> pcm{}; };
    HWAVEOUT device_{};
    std::array<Buffer, kBuffers> buffers_{};
    std::function<void(std::array<float, kFrames * kChannels>&)> render_;
    std::string label_;
    std::thread worker_;
    std::mutex device_mutex_;
    std::atomic_bool running_{}, failed_{};

    void release() noexcept {
        running_.store(false, std::memory_order_release);
        if (device_) { std::lock_guard lock(device_mutex_); s3_waveOutReset(device_); }
        if (worker_.joinable()) worker_.join();
        if (device_) {
            for (auto& b : buffers_) if (b.header.dwFlags & WHDR_PREPARED) s3_waveOutUnprepareHeader(device_, &b.header, sizeof(b.header));
            s3_waveOutClose(device_); device_ = nullptr;
        }
    }
    void run() noexcept {
        while (running_.load(std::memory_order_acquire)) {
            for (auto& b : buffers_) {
                if (!(b.header.dwFlags & WHDR_DONE)) continue;
                std::array<float, kFrames * kChannels> block{};
                try { render_(block); }
                catch (...) { failed_.store(true, std::memory_order_release); running_.store(false, std::memory_order_release); break; }
                for (std::size_t i = 0; i < block.size(); ++i)
                    b.pcm[i] = static_cast<std::int16_t>(std::lround(std::clamp(block[i], -1.f, 32767.f / 32768.f) * 32768.f));
                AudioCapture::get().stream(this, b.pcm.data(), kFrames, static_cast<int>(kChannels), label_.c_str());
                std::lock_guard lock(device_mutex_);
                if (!running_.load(std::memory_order_acquire)) break;
                if (s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR) {
                    failed_.store(true, std::memory_order_release); running_.store(false, std::memory_order_release); break;
                }
            }
            Sleep(1);
        }
    }
public:
    explicit WinMmContactsBlockOutput(std::function<void(std::array<float, kFrames * kChannels>&)> render,
                                     std::string label = "contacts_foot_catch")
        : render_(std::move(render)), label_(std::move(label)) {
        if (!render_) throw std::invalid_argument("Contacts output needs a block renderer");
        WAVEFORMATEXTENSIBLE format{};
        format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        format.Format.nChannels = static_cast<WORD>(kChannels);
        format.Format.nSamplesPerSec = 48000;
        format.Format.wBitsPerSample = 16;
        format.Format.nBlockAlign = static_cast<WORD>(kChannels * 2);
        format.Format.nAvgBytesPerSec = 48000 * kChannels * 2;
        format.Format.cbSize = 22;
        format.Samples.wValidBitsPerSample = 16;
        format.dwChannelMask = 0x3f;
        format.SubFormat = {1, 0, 0x0010, {0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71}};
        if (s3_waveOutOpen(&device_, WAVE_MAPPER, &format.Format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            throw std::runtime_error("Cannot open Contacts catch audio output");
        try {
            for (auto& b : buffers_) {
                b.header = {};
                b.header.lpData = reinterpret_cast<LPSTR>(b.pcm.data());
                b.header.dwBufferLength = static_cast<DWORD>(sizeof(b.pcm));
                if (s3_waveOutPrepareHeader(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR ||
                    s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR)
                    throw std::runtime_error("Cannot prepare Contacts catch audio buffer");
            }
            running_.store(true, std::memory_order_release);
            worker_ = std::thread([this] { run(); });
        } catch (...) { release(); throw; }
    }
    WinMmContactsBlockOutput(const WinMmContactsBlockOutput&) = delete;
    WinMmContactsBlockOutput& operator=(const WinMmContactsBlockOutput&) = delete;
    ~WinMmContactsBlockOutput() { release(); }
    bool failed() const { return failed_.load(std::memory_order_acquire); }
};

} // namespace skate3::viewer::audio
