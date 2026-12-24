// Native six-channel host output for the recovered ambience bed engine.
// Uses the existing polling WinMM device ownership pattern.
#pragma once
#include "world_ambience_engine.hpp"
#include "audio_capture.hpp"
#include "audio_device.hpp"
#include "rwac/audio_engine.hpp"
#include <Windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <iostream>
namespace skate3::viewer::audio {
class WinMmAmbienceBlockOutput {
    static constexpr std::size_t kBuffers = 8;
    struct Buffer { WAVEHDR header{}; std::array<std::int16_t, kAmbienceSamples> pcm{}; };
    HWAVEOUT device_{};
    std::uint64_t blocks_{}, nonzero_{}; float peak_{};
    std::array<Buffer, kBuffers> buffers_{};
    std::function<void(std::array<float, kAmbienceSamples>&)> render_;
    std::thread worker_;
    std::mutex mutex_;
    std::atomic_bool running_{}, failed_{};
    void release() noexcept {
        running_.store(false, std::memory_order_release);
        if (device_) { std::lock_guard lock(mutex_); s3_waveOutReset(device_); }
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
                std::array<float, kAmbienceSamples> block{};
                try { render_(block); }
                catch (...) { failed_.store(true, std::memory_order_release); running_.store(false, std::memory_order_release); break; }
                float peak=0.f;for(float x:block) peak=std::max(peak,std::abs(x));
                ++blocks_;if(peak>0.f)++nonzero_;peak_=std::max(peak_,peak);
                for (std::size_t i = 0; i < block.size(); ++i)
                    b.pcm[i] = static_cast<std::int16_t>(std::lround(std::clamp(block[i], -1.f, 32767.f / 32768.f) * 32768.f));
                skate3::viewer::audio::AudioCapture::get().stream(this, b.pcm.data(), block.size() / 6, 6, "world_ambience");
                std::lock_guard lock(mutex_);
                if (!running_.load(std::memory_order_acquire)) break;
                if (s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR) {
                    failed_.store(true, std::memory_order_release); running_.store(false, std::memory_order_release); break;
                }
            }
            Sleep(1);
        }
    }
public:
    explicit WinMmAmbienceBlockOutput(std::function<void(std::array<float, kAmbienceSamples>&)> render) : render_(std::move(render)) {
        if (!render_) throw std::invalid_argument("Ambience output needs a block renderer");
        WAVEFORMATEXTENSIBLE format{};
        format.Format.wFormatTag=WAVE_FORMAT_EXTENSIBLE;format.Format.nChannels=6;
        format.Format.nSamplesPerSec=48000;format.Format.wBitsPerSample=16;
        format.Format.nBlockAlign=12;format.Format.nAvgBytesPerSec=576000;format.Format.cbSize=22;
        format.Samples.wValidBitsPerSample=16;format.dwChannelMask=0x3f;
        format.SubFormat={1,0,0x0010,{0x80,0,0,0xaa,0,0x38,0x9b,0x71}};
        if (s3_waveOutOpen(&device_, WAVE_MAPPER, &format.Format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            throw std::runtime_error("Cannot open ambience audio output");
        try {
            for (auto& b : buffers_) {
                b.header = {}; b.header.lpData = reinterpret_cast<LPSTR>(b.pcm.data()); b.header.dwBufferLength = static_cast<DWORD>(sizeof(b.pcm));
                if (s3_waveOutPrepareHeader(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR ||
                    s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR)
                    throw std::runtime_error("Cannot prepare ambience audio buffer");
            }
            running_.store(true, std::memory_order_release); worker_ = std::thread([this] { run(); });
        } catch (...) { release(); throw; }
    }
    WinMmAmbienceBlockOutput(const WinMmAmbienceBlockOutput&) = delete;
    WinMmAmbienceBlockOutput& operator=(const WinMmAmbienceBlockOutput&) = delete;
    ~WinMmAmbienceBlockOutput() { release(); std::cout<<"WORLD_AMBIENCE_OUTPUT rendered_blocks="<<blocks_<<" nonzero="<<nonzero_<<" peak="<<peak_<<" device_failed="<<failed()<<std::endl; }
    bool failed() const { return failed_.load(std::memory_order_acquire); }
};

class WorldAmbienceAudio {
    WorldAmbienceEngine engine_;
    mutable std::mutex mutex_;
    std::unique_ptr<WinMmAmbienceBlockOutput> output_;
    bool on_engine_{};
    static constexpr std::uint32_t kHostSource=0x414D4249u; // 'AMBI'
public:
    // `retail_audio`: the game's data/audio (==== retail direct ==== the beds from its BIGs; `decoded` unused then)
    WorldAmbienceAudio(const std::filesystem::path& db,const std::filesystem::path& mixmap,
                       const std::filesystem::path& regions,const std::filesystem::path& decoded,float gain,
                       const std::filesystem::path& retail_audio={})
        :engine_(db,mixmap,regions,decoded,gain,retail_audio) {
        if(rwac::AudioEngine::enabled()) {
            // The bed plays into the audio engine's mastering mix (one bus and one fold-down with every other sound) and
            // reads the game's MixMap; SKATE3_OLD_AUDIO=1 keeps its own 5.1 stream and private mixer.
            engine_.use_shared_mixer();
            auto& e=rwac::AudioEngine::get();
            {
                auto guard=e.lock();
                e.set_host_source(kHostSource,[this](std::span<float> frame) {
                    std::array<float,kAmbienceSamples> block{};
                    {std::lock_guard lock(mutex_);engine_.render(block);}
                    for(std::size_t i=0;i<block.size()&&i<frame.size();++i)frame[i]+=block[i];
                });
            }
            e.start_output();
            on_engine_=true;
            return;
        }
        output_=std::make_unique<WinMmAmbienceBlockOutput>([this](auto& block) {
            std::lock_guard lock(mutex_); engine_.render(block);
        });
    }
    ~WorldAmbienceAudio() {
        if(!on_engine_)return;
        auto& e=rwac::AudioEngine::get();auto guard=e.lock();e.clear_host_source(kHostSource);
    }
    bool on_engine()const{return on_engine_;}
    // `mixer`: the game's MixMap owner (engine mode): the Ambience object's input 0 goes in, outputs 0 / 2 / 3 come back
    // (as of its last tick). Called outside this object's lock.
    template<class Mixer> void update(const std::string& map,float x,float z,float dt,Mixer* mixer) {
        update(map,x,z,dt);
        if(!on_engine_||!mixer)return;
        std::int32_t input=0;
        {std::lock_guard lock(mutex_);input=engine_.mixer_input();}
        mixer->mix_input(mixmap_keys::ambience,0,input);
        refresh_shared_outputs(mixer);
    }
    // ==== volume sliders ==== the Ambience object's outputs 0 / 2 / 3 as the MixMap has them now, without a zone update: a
    // frame of the held game (pause menu), whose mixer tick follows the SFX slider (BoardRollingAudio::held_tick).
    template<class Mixer> void refresh_shared_outputs(Mixer* mixer) {
        if(!on_engine_||!mixer)return;
        const auto level=mixer->mix_level(mixmap_keys::ambience,0),pitch=mixer->mix_pitch(mixmap_keys::ambience,2),
                   filter=mixer->mix_level(mixmap_keys::ambience,3);
        std::lock_guard lock(mutex_);engine_.set_shared_outputs(level,pitch,filter);
    }
    void update(const std::string& map,float x,float z,float dt) {
        std::lock_guard lock(mutex_);const auto previous=engine_.current_zone();engine_.update(map,x,z,dt);
        if(previous!=engine_.current_zone())std::cout<<"WORLD_AMBIENCE_ZONE key="<<std::hex<<engine_.current_zone()<<std::dec<<" map="<<map<<" at="<<x<<","<<z<<std::endl;
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        engine_.set_user_gain(gain);
    }
    std::uint64_t current_zone() const {
        std::lock_guard lock(mutex_);return engine_.current_zone();
    }
    bool output_failed() const {return output_ && output_->failed();}
};
}
