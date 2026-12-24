#pragma once
// ==== replay sound ==== the Replay Editor's own stream (replay_sound.hpp): up while the editor shows the game's own recording, it plays
// what ReplaySound::pull gives (the recording at the playhead, else silence). Not in the recording itself (no AudioCapture call).
#include "audio_device.hpp"
#include "replay_sound.hpp"

#include <array>
#include <atomic>
#include <iostream>
#include <thread>

namespace skate3::viewer::audio {

class ReplaySoundOutput {
public:
    ReplaySoundOutput() { thread_ = std::thread([this] { run(); }); }
    ~ReplaySoundOutput() { running_ = false; thread_.join(); }
    ReplaySoundOutput(const ReplaySoundOutput&) = delete;
    ReplaySoundOutput& operator=(const ReplaySoundOutput&) = delete;

private:
    static constexpr std::size_t kFrames = 512, kBuffers = ReplaySound::kOutAhead / kFrames;
    std::atomic_bool running_{true};
    std::thread thread_;

    void run() {
        struct Buffer { WAVEHDR header{}; std::array<std::int16_t, kFrames * 2> pcm{}; };
        std::array<Buffer, kBuffers> buffers{};
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM; format.nChannels = 2; format.nSamplesPerSec = 48000; format.wBitsPerSample = 16;
        format.nBlockAlign = 4; format.nAvgBytesPerSec = 48000 * 4;
        HWAVEOUT out{};
        if (s3_waveOutOpen(&out, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { std::cout << "REPLAY_SOUND no output stream\n"; return; }
        for (auto& b : buffers) {
            b.header.lpData = reinterpret_cast<LPSTR>(b.pcm.data());
            b.header.dwBufferLength = static_cast<DWORD>(sizeof(b.pcm));
            if (s3_waveOutPrepareHeader(out, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR) running_ = false;
            b.header.dwFlags |= WHDR_DONE; // (written on the first pass)
        }
        while (running_) {
            for (auto& b : buffers) {
                if (!(b.header.dwFlags & WHDR_DONE)) continue;
                ReplaySound::get().pull(b.pcm.data(), kFrames);
                if (s3_waveOutWrite(out, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR) { running_ = false; break; }
            }
            Sleep(1);
        }
        s3_waveOutReset(out);
        for (auto& b : buffers) s3_waveOutUnprepareHeader(out, &b.header, sizeof(b.header));
        s3_waveOutClose(out);
    }
};

} // namespace skate3::viewer::audio
