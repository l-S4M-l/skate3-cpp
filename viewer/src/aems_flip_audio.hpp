// Native C++ slice of the retail ABKC/AEMS path for Class_Flips.
// The bank program and S10A slot layout are read from the owned audiofiles.big;
// decoded PCM comes from tools/prepare_player_trick_audio.py. This evaluates the
// bank's patch program and held Player nodes instead of assigning one guessed
// sample to each named trick. PROVISIONAL: the host voice mixer currently uses
// stereo equal-power panning; the recovered HPF/LPF IIR2 path is ported, but 5.1 Pan2D,
// EQ-chain/effect routing and shared AEMS buses are not ported here yet.
#pragma once
#include "shared_eq_bus0.hpp"
#include "skate3/io/long_path.hpp"

#include "collision_audio_assets.hpp"
#include "grain_audio_output.hpp"
#include "mixmap_runtime.hpp"
#include "aems_iir2.hpp"
#include "aems_env_bus.hpp"
#include "aems_flange_b.hpp"
#include "rwac/audio_engine.hpp"
#include "skate3/assets/big_archive.hpp"

#include <Windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace skate3::viewer::audio {

inline constexpr std::size_t kAemsFlipBlockFrames = 256;
inline constexpr std::size_t kAemsFlipBlockSamples = kAemsFlipBlockFrames * 2;

namespace aems_detail {
inline void require(std::span<const std::uint8_t> bytes, std::size_t at, std::size_t count, const char* what) {
    if (at > bytes.size() || count > bytes.size() - at) throw std::runtime_error(std::string("AEMS: truncated ") + what);
}
inline std::uint8_t u8(std::span<const std::uint8_t> b, std::size_t at) { require(b, at, 1, "byte"); return b[at]; }
inline std::uint16_t u16(std::span<const std::uint8_t> b, std::size_t at) {
    require(b, at, 2, "u16"); return static_cast<std::uint16_t>((std::uint16_t(b[at]) << 8) | b[at + 1]);
}
inline std::int16_t i16(std::span<const std::uint8_t> b, std::size_t at) { return static_cast<std::int16_t>(u16(b, at)); }
inline std::uint32_t u32(std::span<const std::uint8_t> b, std::size_t at) {
    require(b, at, 4, "u32");
    return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) |
           (std::uint32_t(b[at + 2]) << 8) | std::uint32_t(b[at + 3]);
}
inline std::int32_t i32(std::span<const std::uint8_t> b, std::size_t at) { return static_cast<std::int32_t>(u32(b, at)); }
inline float f32(std::span<const std::uint8_t> b, std::size_t at) { return std::bit_cast<float>(u32(b, at)); }
inline void put8(std::vector<std::uint8_t>& b, std::size_t at, std::uint8_t v) {
    require(b, at, 1, "write byte"); b[at] = v;
}
inline void put16(std::vector<std::uint8_t>& b, std::size_t at, std::uint16_t v) {
    require(b, at, 2, "write u16"); b[at] = static_cast<std::uint8_t>(v >> 8); b[at + 1] = static_cast<std::uint8_t>(v);
}
inline void put32(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    require(b, at, 4, "write u32");
    b[at] = static_cast<std::uint8_t>(v >> 24); b[at + 1] = static_cast<std::uint8_t>(v >> 16);
    b[at + 2] = static_cast<std::uint8_t>(v >> 8); b[at + 3] = static_cast<std::uint8_t>(v);
}
inline void put_i32(std::vector<std::uint8_t>& b, std::size_t at, std::int32_t v) { put32(b, at, std::bit_cast<std::uint32_t>(v)); }
inline void put_f32(std::vector<std::uint8_t>& b, std::size_t at, float v) { put32(b, at, std::bit_cast<std::uint32_t>(v)); }
inline std::int32_t round(float x) {
    if (std::isnan(x)) return std::numeric_limits<std::int32_t>::min();
    const float v = x < 0.f ? x - 0.5f : x + 0.5f;
    if (v <= static_cast<float>(std::numeric_limits<std::int32_t>::min())) return std::numeric_limits<std::int32_t>::min();
    if (v >= static_cast<float>(std::numeric_limits<std::int32_t>::max())) return std::numeric_limits<std::int32_t>::max();
    return static_cast<std::int32_t>(v);
}
inline std::int32_t divide(std::int32_t a, std::int32_t b) {
    if (b == 0 || (a == std::numeric_limits<std::int32_t>::min() && b == -1)) return 0;
    return a / b;
}
inline std::int32_t wrap_add(std::int32_t a, std::int32_t b) {
    return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(a) + std::bit_cast<std::uint32_t>(b));
}
inline std::int32_t wrap_sub(std::int32_t a, std::int32_t b) {
    return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(a) - std::bit_cast<std::uint32_t>(b));
}
inline std::int32_t wrap_mul(std::int32_t a, std::int32_t b) {
    return std::bit_cast<std::int32_t>(std::bit_cast<std::uint32_t>(a) * std::bit_cast<std::uint32_t>(b));
}
inline std::int32_t sign_extend(std::span<const std::uint8_t> b, std::size_t at, std::uint8_t width) {
    if (width == 1) return static_cast<std::int8_t>(u8(b, at));
    if (width == 2) return i16(b, at);
    return i32(b, at);
}
inline float distance(const std::array<float, 3>& a, const std::array<float, 3>& b) {
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z);
}
inline std::int32_t azimuth(const std::array<float, 3>& dir, const std::array<float, 3>& origin,
                            const std::array<float, 3>& target) {
    const float dx = dir[0], dz = dir[2], rx = target[0] - origin[0], rz = target[2] - origin[2];
    if (std::hypot(dx, dz) < 1e-4f || std::hypot(rx, rz) < 1e-4f) return 0;
    float turns = std::atan2(rx * -dz + rz * dx, rx * dx + rz * dz) / 6.2831853071795864769f;
    if (turns < 0.f) turns += 1.f;
    return std::clamp(static_cast<std::int32_t>(turns * 65535.f), 0, 65535);
}
} // namespace aems_detail

struct AemsTrickFrame {
    float dt{1.f / 60.f}, ground_speed{}, time_scale{1.f};
    std::array<float, 3> com_position{}, com_velocity{}, board_position{}, board_velocity{};
    std::array<float, 3> camera_position{}, camera_forward{0.f, 0.f, -1.f}, camera_velocity{};
    std::array<float, 3> followed_facing{0.f, 0.f, -1.f};
    std::array<float, 2> deck_spin_xy{};
    float deck_spin{};
    std::uint32_t wheel_count{};
    std::int32_t audio_trick{-1}, audio_trick_2{-1};
    std::string scorable_name;
    std::uint32_t flags_96{};
    std::int32_t mode_1060{7};
    bool airborne{}, trick_active{}, local{true}, brake{}, manual_brake{}, soft_wheels{}, offboard_310{}, bail{},
         on_foot{}, grinding{}, global_224{};
};

struct AemsTrickPcm {
    std::uint32_t rate{};
    std::vector<float> mono;
};

inline AemsTrickPcm load_aems_mono_wav(const std::filesystem::path& path, std::uint32_t want_rate,
                                       std::uint32_t want_frames) {
    skate3::io::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Missing decoded AEMS sample " + path.string());
    std::vector<std::uint8_t> bytes = skate3::io::read_rest(file);
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0)
        throw std::runtime_error("Invalid decoded AEMS WAV " + path.string());
    const auto le16 = [&](std::size_t at) -> std::uint16_t {
        if (at + 2 > bytes.size()) throw std::runtime_error("Truncated decoded AEMS WAV " + path.string());
        return static_cast<std::uint16_t>(bytes[at] | (std::uint16_t(bytes[at + 1]) << 8));
    };
    const auto le32 = [&](std::size_t at) -> std::uint32_t {
        if (at + 4 > bytes.size()) throw std::runtime_error("Truncated decoded AEMS WAV " + path.string());
        return std::uint32_t(bytes[at]) | (std::uint32_t(bytes[at + 1]) << 8) |
               (std::uint32_t(bytes[at + 2]) << 16) | (std::uint32_t(bytes[at + 3]) << 24);
    };
    std::uint16_t format = 0, channels = 0, bits = 0;
    std::uint32_t rate = 0;
    std::size_t data_at = 0, data_size = 0;
    for (std::size_t at = 12; at + 8 <= bytes.size();) {
        const auto size = static_cast<std::size_t>(le32(at + 4));
        const auto body = at + 8;
        if (size > bytes.size() - body) throw std::runtime_error("AEMS WAV chunk exceeds file " + path.string());
        if (std::memcmp(bytes.data() + at, "fmt ", 4) == 0) {
            if (size < 16) throw std::runtime_error("Short AEMS WAV fmt chunk " + path.string());
            format = le16(body); channels = le16(body + 2); rate = le32(body + 4); bits = le16(body + 14);
        } else if (std::memcmp(bytes.data() + at, "data", 4) == 0) {
            data_at = body; data_size = size;
        }
        at = body + size + (size & 1u);
    }
    if (format != 1 || channels < 1 || channels > 8 || bits != 16 || rate != want_rate ||
        data_size != std::size_t(want_frames) * 2u * channels)
        throw std::runtime_error("AEMS WAV header differs from the ABK S10A slot: " + path.string());
    // HOST: a multichannel slot (Treatments.abk slot 15 is 4-channel) is averaged to mono; the voice mixer pans mono.
    AemsTrickPcm pcm; pcm.rate = rate; pcm.mono.reserve(want_frames);
    const std::size_t stride = 2u * channels;
    for (std::size_t at = data_at; at < data_at + data_size; at += stride) {
        float sum = 0.f;
        for (std::size_t c = 0; c < channels; ++c) sum += static_cast<float>(static_cast<std::int16_t>(le16(at + 2 * c)));
        pcm.mono.push_back(sum / static_cast<float>(channels) * (1.f / 32768.f));
    }
    return pcm;
}

class AemsFlipVoiceMixer {
    struct Voice {
        std::uint32_t id{};
        std::uint16_t slot{};
        std::uint64_t position{}; std::uint32_t fraction{};
        float pitch{1.f}, master{1.f}, dry{1.f}, fx{}, lpf{96000.f}, hpf{};
        bool flange_b_route{}; float flange_level{}; AemsFlangeLevel flange_send{0.f,0.f,false};
        float angle{}; AemsIir2 low_pass, high_pass{true};
        std::uint32_t release_frames{};
        bool paused{}, releasing{};
    };
    const std::vector<AemsTrickPcm>& samples_;
    std::vector<Voice> voices_;
    std::uint32_t next_id_{};
    float user_gain_{1.f};
    AemsFlangeReturnB flange_b_;
    std::array<float,kAemsFlangeFrames> flange_env_{};
    float flange_peak_{}, flange_input_peak_{};
    std::shared_ptr<SharedEqBus0> eq0_;
    // Send A into the environment (reverb) bus: filtered sample x master x FXWET (property 5), pre-gain
    // (aems-voice-graph-spec.md; skate-audio mixer.rs). Attached once the host has created the bus.
    std::shared_ptr<EnvSendQueue> env_send_;
    std::uint32_t env_probe_{};
    // SKATE3_ENV_DEBUG: dry vs env-send energy of this mixer, printed every ~10 s.
    double debug_dry_{}, debug_env_{};
    std::uint32_t debug_blocks_{};
    std::uint32_t debug_slot_{};
    static bool env_debug() { return env_debug_enabled(); }
    static constexpr float kInv32767 = 1.f / 32767.f;
    static constexpr float kDegreesPerUnit = 360.f / 65536.f;

    Voice* find(std::uint32_t id) {
        const auto it = std::find_if(voices_.begin(), voices_.end(), [id](const Voice& v) { return v.id == id; });
        return it == voices_.end() ? nullptr : &*it;
    }
public:
    void set_eq0(std::shared_ptr<SharedEqBus0> bus) { eq0_ = std::move(bus); }
    void resolve_eq_route(std::int32_t code) {
        if (eq0_ && (code == 0 || code == 10)) eq0_->resolve(code == 10);
    }
    explicit AemsFlipVoiceMixer(const std::vector<AemsTrickPcm>& samples, float gain)
        : samples_(samples), user_gain_(std::clamp(gain, 0.f, 1.f)) {}
    void set_user_gain(float gain) { user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f); }
    std::size_t active_voice_count() const { return voices_.size(); }
    void enable_flange_b(const std::array<float,9>& preset={1.7f,0.3f,0.f,1.f,250.f,0.0005f,0.25f,0.6f,0.11f}) { flange_b_.apply(preset); }
    void set_flange_b_levels(std::int32_t gain,std::int32_t env) { flange_b_.set_levels(gain,env); }
    float flange_b_peak()const{return flange_peak_;}
    float flange_b_input_peak()const{return flange_input_peak_;}
    const std::array<float,kAemsFlangeFrames>& flange_b_env_tap()const{return flange_env_;}
    std::vector<std::array<float, 4>> debug_voice_gains() const {
        std::vector<std::array<float, 4>> result;
        for (const auto& voice : voices_) result.push_back({voice.master, voice.dry, voice.fx, voice.pitch});
        return result;
    }
    std::vector<std::array<float, 5>> debug_voice_routes() const {
        std::vector<std::array<float, 5>> result;
        for (const auto& voice : voices_)
            result.push_back({static_cast<float>(voice.slot), voice.master, voice.dry, voice.fx, voice.pitch});
        return result;
    }
    std::vector<std::array<float, 2>> debug_flange_routes() const {
        std::vector<std::array<float, 2>> result;
        for (const auto& voice : voices_)
            result.push_back({voice.flange_b_route ? 1.f : 0.f, voice.flange_level});
        return result;
    }
    float debug_user_gain() const { return user_gain_; }
    std::uint32_t open(std::uint16_t slot, std::array<std::uint8_t, 6> azimuth, bool flange_b_route=false) {
        if (slot >= samples_.size() || samples_[slot].mono.empty() || voices_.size() >= 24) return 0;
        const float initial_angle = static_cast<float>(std::uint16_t(azimuth[0]) << 8) * kDegreesPerUnit;
        next_id_ = next_id_ + 1u == 0 ? 1u : next_id_ + 1u;
        Voice voice; voice.id = next_id_; voice.slot = slot; voice.angle = initial_angle; voice.flange_b_route=flange_b_route; voices_.push_back(voice);
        return next_id_;
    }
    void release(std::uint32_t id) {
        if (auto* v = find(id)) {
            if (v->paused) std::erase_if(voices_, [id](const Voice& voice) { return voice.id == id; });
            else { v->release_frames = 16; v->releasing = true; }
        }
    }
    void pause(std::uint32_t id) { if (auto* v = find(id)) v->paused = true; }
    void resume(std::uint32_t id) { if (auto* v = find(id)) v->paused = false; }
    void set(std::uint32_t id, std::uint8_t property, std::int32_t value) {
        auto* v = find(id); if (!v) return;
        switch (property) {
        case 0: v->pitch = static_cast<float>(value) / 4096.f; break;
        case 2: v->master = static_cast<float>(value) * kInv32767; break;
        case 3: v->angle = static_cast<float>(value) * kDegreesPerUnit; break;
        case 5: v->fx = static_cast<float>(value) * kInv32767; break;
        case 6: v->lpf = static_cast<float>(value); break;
        case 7: v->hpf = static_cast<float>(value); break;
        case 8: v->dry = static_cast<float>(value) * kInv32767; break;
        case 11: if(v->flange_b_route)v->flange_level=static_cast<float>(value)*kInv32767; break;
        default: break; // Routing9/10 latched at open; eEQ12 remains open.
        }
    }
    struct Status { bool alive{}; std::int32_t remaining_ms{}, elapsed_ms{}; };
    Status query(std::uint32_t id) const {
        const auto it = std::find_if(voices_.begin(), voices_.end(), [id](const Voice& v) { return v.id == id; });
        if (it == voices_.end() || it->releasing || it->paused || it->slot >= samples_.size()) return {};
        const auto& pcm = samples_[it->slot];
        if (pcm.rate == 0 || it->position >= static_cast<double>(pcm.mono.size())) return {};
        const double seconds = static_cast<double>(pcm.mono.size()) / static_cast<double>(pcm.rate);
        const double elapsed = it->position / static_cast<double>(pcm.rate);
        return {true, static_cast<std::int32_t>(std::max(0.0, (seconds - elapsed) * 1000.0)),
                static_cast<std::int32_t>(std::max(0.0, elapsed * 1000.0))};
    }
    void render(std::array<float, kAemsFlipBlockSamples>& out) {
        std::array<float,kAemsFlangeFrames> flange_input{};
        bool flange_active=false;
        if (!env_send_ && env_probe_++ % 64u == 0u)
            if (auto bus = SharedEnvBus::current()) env_send_ = bus->register_producer();
        env_detail::Mono env{};
        bool env_any = false;
        for (auto& voice : voices_) {
            if (voice.slot >= samples_.size() || voice.paused) continue;
            const auto& pcm = samples_[voice.slot];
            if (pcm.rate == 0 || pcm.mono.empty()) continue;
            const float pan = std::clamp(std::sin(voice.angle * 0.01745329251994329577f), -1.f, 1.f);
            const float left = std::sqrt(std::max(0.f, (1.f - pan) * 0.5f));
            const float right = std::sqrt(std::max(0.f, (1.f + pan) * 0.5f));
            const float gain = user_gain_ * voice.master * voice.dry;
            const bool effect=voice.flange_b_route&&flange_b_.enabled();
            if(effect){flange_active=true;voice.flange_send.target=voice.flange_level*user_gain_;voice.flange_send.begin();}
            // Send B is post-Gain, before pan/dry Send. FXWET(property5) is Send A.
            const auto emit_effect=[&](float sample,float fade,std::size_t i){
                if(effect)flange_input[i]+=(sample*voice.master)*voice.flange_send.at(i)*fade;
            };
            voice.high_pass.prepare(voice.hpf); voice.low_pass.prepare(voice.lpf);
            const float ratio = (static_cast<float>(pcm.rate) / 48000.f) * voice.pitch;
            const float scaled = ratio * 65536.f;
            const auto step = !std::isfinite(scaled) || scaled <= 0.f ? 0u :
                static_cast<std::uint32_t>(std::min(262144.0, static_cast<double>(scaled) + 0.5));
            const auto advance = [&] {
                const auto total = voice.fraction + step;
                voice.position += total >> 16; voice.fraction = total & 65535u;
            };
            for (std::size_t i = 0; i < kAemsFlipBlockFrames; ++i) {
                const auto index = static_cast<std::size_t>(voice.position);
                const float a = index < pcm.mono.size() ? pcm.mono[index] : 0.f;
                const float b = index + 1 < pcm.mono.size() ? pcm.mono[index + 1] : 0.f;
                const float frac = static_cast<float>(voice.fraction) * std::bit_cast<float>(0x377FFC9Cu);
                float sample = std::fma(b - a, frac, a);
                sample = voice.low_pass.process(voice.high_pass.process(sample, i), i);
                float release_gain = 1.f;
                if (env_send_ && voice.fx != 0.f) { env[i] += sample * voice.master * voice.fx * user_gain_ * release_gain; env_any = true; }
                if (env_debug()) {
                    const float d = sample * gain, e = sample * voice.master * voice.fx * user_gain_;
                    debug_dry_ += static_cast<double>(d) * d; debug_env_ += static_cast<double>(e) * e; debug_slot_ = voice.slot;
                }
                if (voice.releasing) {
                    release_gain = static_cast<float>(voice.release_frames) * (1.f / 16.f);
                    if (--voice.release_frames == 0) {
                        emit_effect(sample,release_gain,i);
                const float value = sample * gain * release_gain;
                        out[2 * i] += value * left; out[2 * i + 1] += value * right;
                        advance();
                        break;
                    }
                }
                emit_effect(sample,release_gain,i);
                const float value = sample * gain * release_gain;
                out[2 * i] += value * left; out[2 * i + 1] += value * right;
                advance();
            }
        }
        for(auto& v:voices_)if(v.flange_b_route&&flange_b_.enabled())v.flange_send.finish();
        for(float x:flange_input)flange_input_peak_=std::max(flange_input_peak_,std::abs(x));
        flange_env_.fill(0.f);
        flange_b_.render(flange_input,flange_active,flange_env_);
        // FlangeSub (sub_82490270): its first Sen0 sends the flanged signal into the env bus (aems-env-bus-spec §7).
        if (flange_active) for (std::size_t i = 0; i < env.size() && i < flange_env_.size(); ++i) { env[i] += flange_env_[i]; env_any = env_any || flange_env_[i] != 0.f; }
        if (env_send_) { if (!env_any) env.fill(0.f); env_send_->push(env); }
        if (env_debug() && ++debug_blocks_ % 1875u == 0u && debug_dry_ > 0.0) {
            const double n = 1875.0 * kAemsFlipBlockFrames;
            std::cout << "ENV_SEND mixer=" << static_cast<const void*>(this) << " slots=" << samples_.size() << " last_slot=" << debug_slot_
                      << " dry_rms=" << std::sqrt(debug_dry_ / n) << " env_rms=" << std::sqrt(debug_env_ / n)
                      << " env_vs_dry_db=" << (debug_env_ > 0.0 ? 10.0 * std::log10(debug_env_ / debug_dry_) : -120.0) << '\n';
            debug_dry_ = debug_env_ = 0.0;
        }
        if(flange_active){
            // HOST stereo fold of native centre-only Pn21 return; no eEQ is invented.
            constexpr float centre=0.7071067811865475244f;
            for(std::size_t i=0;i<flange_input.size();++i){
                flange_peak_=std::max(flange_peak_,std::abs(flange_input[i]));
                out[i*2]+=flange_input[i]*centre;out[i*2+1]+=flange_input[i]*centre;
            }
        }
        std::erase_if(voices_, [this](const Voice& v) {
            return (v.releasing && v.release_frames == 0) ||
                   (v.slot >= samples_.size() || samples_[v.slot].mono.empty() || v.position >= static_cast<double>(samples_[v.slot].mono.size()));
        });
    }
};

struct AemsFunctionMessage { std::uint64_t serial{}; std::vector<std::int32_t> parameters; };
struct AemsFunctionBus {
    std::uint64_t serial{};
    std::unordered_map<std::uint64_t, AemsFunctionMessage> messages;
};

// ==== stuck sounds ==== (user 2026-12-01: "the audio bug still exists with stuck sounds it happens when switching maps") A patch's Csis
// object on the process-wide audio engine, released (Class::Release: its own envelope and destructor end it) when the patch goes.
// The objects live in AudioEngine::aems, which outlives every map; the patches live in the sound classes of one run_viewer call
// (sense of speed's wind and rattle, class_rolling's layers, grinds, slides, skids, squeaks, foot drag, the world emitters' loops,
// the remote skaters' ...). Only an explicit release() let go of them, and no owner released at a map switch: a loop posted when the
// map changed kept playing in the engine with no owner, silent through the load (WorldSoundGate) and back as soon as the next
// map opened the world gate, for good. Move-only (a moved-from holder owns nothing); never destroyed or move-assigned under
// AudioEngine::lock() (it takes the lock).
class AemsEngineObject {
    std::optional<skate3::viewer::audio::rwac::aems::ClassObject> object_;
public:
    AemsEngineObject() = default;
    AemsEngineObject(const AemsEngineObject&) = delete;
    AemsEngineObject& operator=(const AemsEngineObject&) = delete;
    AemsEngineObject(AemsEngineObject&& other) noexcept : object_(std::exchange(other.object_, std::nullopt)) {}
    AemsEngineObject& operator=(AemsEngineObject&& other) noexcept {
        if (this != &other) { release(); object_ = std::exchange(other.object_, std::nullopt); }
        return *this;
    }
    ~AemsEngineObject() { release(); }
    explicit operator bool() const { return object_.has_value(); }
    skate3::viewer::audio::rwac::aems::ClassObject* operator->() { return &*object_; }
    skate3::viewer::audio::rwac::aems::ClassObject& operator*() { return *object_; }
    // The caller holds the engine's lock: a new object (one still held is let go first).
    void set_locked(skate3::viewer::audio::rwac::AudioEngine& engine, skate3::viewer::audio::rwac::aems::ClassObject object) {
        if (object_) engine.aems.release_object(std::move(*object_));
        object_ = std::move(object);
    }
    // The caller holds the engine's lock.
    void release_locked(skate3::viewer::audio::rwac::AudioEngine& engine) {
        if (!object_) return;
        engine.aems.release_object(std::move(*object_));
        object_.reset();
    }
    void release() noexcept {
        if (!object_) return;
        try {
            auto& engine = skate3::viewer::audio::rwac::AudioEngine::get();
            auto guard = engine.lock();
            engine.aems.release_object(std::move(*object_));
        } catch (...) {}
        object_.reset();
    }
};

class AemsFlipPatch {
    struct Op { std::uint8_t code{}; std::vector<std::pair<std::int32_t, std::int32_t>> copies; std::uint32_t block{}; };
    struct Symbol { std::uint32_t kind{}, project{}, id{}; };
    std::vector<std::uint8_t> bank_;
    std::vector<std::uint8_t> mem_;
    std::vector<std::uint8_t> template_;
    std::vector<Op> program_;
    std::vector<std::uint32_t> player_blocks_;
    std::vector<std::pair<std::uint32_t, std::uint64_t>> function_states_;
    std::unordered_map<std::uint32_t, std::uint64_t> function_calls_;
    std::unordered_map<std::uint32_t, std::uint64_t> global_writes_;
    std::vector<std::pair<std::uint32_t, std::uint64_t>> global_reads_;
    std::shared_ptr<std::unordered_map<std::uint64_t, std::int32_t>> global_values_;
    std::shared_ptr<AemsFunctionBus> function_bus_;
    std::unordered_map<std::uint32_t, std::uint64_t> function_seen_;
    std::vector<std::vector<std::uint8_t>> retiring_;
    std::uint32_t class_data_{}, destructor_{}, max_instances_{3};
    bool posted_{};
    std::array<std::uint32_t, 6> rng_{};
    // ==== audio engine ==== (rwac/audio_engine.hpp): this patch's class as a TU3 Csis object on the engine.
    std::string class_name_, engine_bank_;
    std::size_t module_ordinal_{};
    bool engine_mode_{}, engine_utility_{};
    AemsEngineObject engine_object_; // ==== stuck sounds ==== released with the patch

    static std::uint64_t symbol_key(const Symbol& s) {
        return (std::uint64_t(s.kind) << 48) | (std::uint64_t(s.project & 0xffffu) << 32) | s.id;
    }
    static std::vector<std::uint32_t> exported_class_handles(std::span<const std::uint8_t> data, std::string_view wanted) {
        const auto interface_at = static_cast<std::size_t>(aems_detail::u32(data, 0x38));
        const auto count = aems_detail::u32(data, interface_at);
        std::vector<std::uint32_t> handles;
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto at = interface_at + 4 + 12 * static_cast<std::size_t>(i);
            if ((aems_detail::u32(data, at + 8) >> 24) != 1) continue;
            const auto name_at = static_cast<std::size_t>(aems_detail::u32(data, at + 4));
            if (name_at + 4 >= data.size()) continue;
            const auto begin = name_at + 4;
            const auto end = std::find(data.begin() + static_cast<std::ptrdiff_t>(begin), data.end(), std::uint8_t{0});
            if (std::string_view(reinterpret_cast<const char*>(data.data() + begin), static_cast<std::size_t>(end - (data.begin() + static_cast<std::ptrdiff_t>(begin)))) == wanted)
                handles.push_back(aems_detail::u32(data, at));
        }
        return handles;
    }

    static std::uint32_t random_draw(std::array<std::uint32_t, 6>& w) {
        std::uint32_t carry = 0;
        for (std::size_t k = 5; k-- > 0;) {
            const auto original = w[k]; w[k] = original + w[k + 1] + carry; carry = w[k] < original ? 1u : 0u;
        }
        if (++w[5] == 0) for (std::size_t k = 5; k-- > 0;) if (++w[k] != 0) break;
        return w[0];
    }
    void release_player_voices(std::vector<std::uint8_t>& memory, AemsFlipVoiceMixer& voices) const {
        for (const auto block : player_blocks_) {
            const auto id = aems_detail::u32(memory, static_cast<std::size_t>(block) + 8);
            if (id != 0) voices.release(id);
            aems_detail::put32(memory, static_cast<std::size_t>(block) + 8, 0);
        }
    }
    std::int32_t op15(std::size_t b) {
        const auto input = aems_detail::i32(mem_, b + 12);
        if (input == aems_detail::i32(mem_, b + 4)) return aems_detail::i32(mem_, b + 8);
        aems_detail::put_i32(mem_, b + 4, input);
        const auto table = static_cast<std::size_t>(aems_detail::u32(mem_, b));
        const auto width = aems_detail::u8(bank_, table);
        const auto count = static_cast<std::int64_t>(aems_detail::u16(bank_, table + 2));
        const auto minimum = aems_detail::i32(bank_, table + 4), maximum = aems_detail::i32(bank_, table + 8);
        const auto resolution = aems_detail::f32(bank_, table + 12);
        const auto index = std::clamp(input, minimum, std::max(minimum, maximum)) - minimum;
        const auto entry = [&](std::int64_t i) {
            const auto at = static_cast<std::int64_t>(table) + 16 + i * static_cast<std::int64_t>(width == 1 ? 1 : width == 2 ? 2 : 4);
            if (at < 0) return std::int32_t{0};
            return aems_detail::sign_extend(bank_, static_cast<std::size_t>(at), width);
        };
        std::int32_t result{};
        if (resolution == 1.f) result = entry(index);
        else {
            const float x = static_cast<float>(index) * resolution;
            const auto i0 = aems_detail::round(x - 0.5f);
            const float frac = x - static_cast<float>(i0);
            const auto i1 = std::min(static_cast<std::int64_t>(i0) + 1, count - 1);
            const float e0 = static_cast<float>(entry(i0)), e1 = static_cast<float>(entry(i1));
            result = aems_detail::round(std::fma(e1 - e0, frac, e0));
        }
        aems_detail::put_i32(mem_, b + 8, result); return result;
    }
    std::int32_t exec(std::uint8_t code, std::size_t b, AemsFlipVoiceMixer& voices) {
        using namespace aems_detail;
        switch (code) {
        case 0: { const auto v = i32(mem_, b + 16); put_i32(mem_, b + 16, 0); return v; }
        case 1: return i32(mem_, b + 20);
        case 2: return i32(mem_, b + 24);
        case 3: { const auto v = i32(mem_, b); put_i32(mem_, b, 0); return v; }
        case 4:
            if (i32(mem_, b + 12) != 0) {
                release_player_voices(mem_, voices);
                posted_ = false;
            }
            return 0;
        case 5: {
            const bool clamp = u8(mem_, b + 8) != 0;
            const auto count = static_cast<std::size_t>(u8(mem_, b + 9));
            const auto inputs = b + 12 + (clamp ? 8 * count : 0);
            if (clamp) {
                for (std::size_t i = 0; i < count; ++i) {
                    const auto value_at = inputs + 4 + 4 * i;
                    put_i32(mem_, value_at, std::clamp(i32(mem_, value_at), i32(mem_, b + 12 + 8 * i), i32(mem_, b + 16 + 8 * i)));
                }
            }
            const auto target = function_calls_.find(static_cast<std::uint32_t>(b));
            if (target != function_calls_.end() && i32(mem_, inputs) != 0) {
                std::vector<std::int32_t> parameters;
                parameters.reserve(count);
                for (std::size_t i = 0; i < count; ++i) parameters.push_back(i32(mem_, inputs + 4 + 4 * i));
                auto& message = function_bus_->messages[target->second];
                message.serial = ++function_bus_->serial;
                message.parameters = std::move(parameters);
                for (const auto& [offset, key] : function_states_) {
                    if (key != target->second) continue;
                    const auto params = static_cast<std::size_t>(u8(mem_, offset + 24));
                    for (std::size_t i = 0; i < params; ++i)
                        put_i32(mem_, offset + 28 + 4 * i, i < count ? i32(mem_, inputs + 4 + 4 * i) : 0);
                    put8(mem_, offset + 25, 1);
                    function_seen_[offset] = message.serial;
                }
            }
            return 0;
        }
        case 6: {
            const auto minimum = i32(mem_, b), maximum = i32(mem_, b + 4), override_value = i32(mem_, b + 20);
            if (minimum <= override_value && override_value <= maximum) return override_value;
            auto value = i32(mem_, b + 8);
            if (i32(mem_, b + 16) > 0) {
                value = wrap_add(value, static_cast<std::int8_t>(u8(mem_, b + 12)));
                if (value > maximum) value = minimum;
                else if (value < minimum) value = maximum;
                put_i32(mem_, b + 8, value);
            }
            return value;
        }
        case 7: {
            if (i32(mem_, b + 12) != 0) {
                const auto minimum = i32(mem_, b);
                const auto range = u32(mem_, b + 4);
                const auto r = random_draw(rng_);
                put_i32(mem_, b + 8, wrap_add(minimum, static_cast<std::int32_t>(range == 0 ? r : r % range)));
            }
            return i32(mem_, b + 8);
        }
        case 8: {
            const auto trigger = b + u16(mem_, b);
            if (i32(mem_, trigger) == 0) return i32(mem_, b + 12);
            const bool wide = u8(mem_, b + 2) != 1;
            const auto avoid = static_cast<std::int32_t>(static_cast<std::int8_t>(u8(mem_, b + 3)));
            const auto index = static_cast<std::int32_t>(u16(mem_, b + 8));
            const auto range = static_cast<std::int32_t>(u16(mem_, b + 10));
            const auto span = range - avoid - index;
            const auto r = random_draw(rng_);
            const auto k = index + (span > 0 ? static_cast<std::int32_t>(r % static_cast<std::uint32_t>(span)) : 0);
            const auto set = b + 16;
            const auto ak = set + static_cast<std::size_t>(wide ? 2 * k : k), ai = set + static_cast<std::size_t>(wide ? 2 * index : index);
            const auto vk = static_cast<std::int32_t>(wide ? u16(mem_, ak) : u8(mem_, ak));
            const auto vi = static_cast<std::int32_t>(wide ? u16(mem_, ai) : u8(mem_, ai));
            if (wide) { put16(mem_, ak, static_cast<std::uint16_t>(vi)); put16(mem_, ai, static_cast<std::uint16_t>(vk)); }
            else { put8(mem_, ak, static_cast<std::uint8_t>(vi)); put8(mem_, ai, static_cast<std::uint8_t>(vk)); }
            const auto current = wrap_add(vk, i32(mem_, b + 4)); put_i32(mem_, b + 12, current);
            const auto next = index + 1;
            if (next >= range) { put16(mem_, b + 8, 0); put8(mem_, b + 3, 1); }
            else { put16(mem_, b + 8, static_cast<std::uint16_t>(next)); put8(mem_, b + 3, 0); }
            return current;
        }
        case 9: {
            if (i32(mem_, b + 16) != 0) {
                const auto table = static_cast<std::size_t>(u32(mem_, b));
                const auto draw = random_draw(rng_) % 100u;
                std::int32_t sum = 0;
                for (std::int32_t i = 0; i < std::max(0, i32(mem_, b + 8)); ++i) {
                    sum = wrap_add(sum, static_cast<std::int8_t>(u8(bank_, table + 16 + static_cast<std::size_t>(i))));
                    if (sum > static_cast<std::int32_t>(draw)) { put_i32(mem_, b + 12, wrap_add(i32(mem_, b + 4), i)); break; }
                }
            }
            return i32(mem_, b + 12);
        }
        case 10: {
            const auto value = i32(mem_, b + 20);
            const bool in = i32(mem_, b) <= value && value <= i32(mem_, b + 4);
            if (in && static_cast<std::int8_t>(u8(mem_, b + 16)) == 0) { put8(mem_, b + 16, 1); put8(mem_, b + 17, 1); return 1; }
            if (!in && i32(mem_, b + 8) <= value && value <= i32(mem_, b + 12)) put8(mem_, b + 16, 0);
            put8(mem_, b + 17, 0); return 0;
        }
        case 11: {
            if (i32(mem_, b + 8) != 0) put_f32(mem_, b, 0.f);
            const float time = f32(mem_, b);
            if (time < 0.f) return 0;
            if (time >= static_cast<float>(i32(mem_, b + 12))) { put8(mem_, b + 4, 1); put_f32(mem_, b, -1.f); return 1; }
            put_f32(mem_, b, time + 31.999998f); put8(mem_, b + 4, 0); return 0;
        }
        case 12: {
            const auto triggers = b + u16(mem_, b); const auto count = u8(mem_, b + 2);
            for (std::size_t i = 0; i < count; ++i) if (i32(mem_, triggers + 4 * i) != 0) {
                put_i32(mem_, b + 4, i32(mem_, b + 8 + 4 * i)); break;
            }
            return i32(mem_, b + 4);
        }
        case 13: {
            const auto count = u8(mem_, b); for (std::size_t i = 0; i < count; ++i) if (i32(mem_, b + 4 + 4 * i) != 0) return 1;
            return 0;
        }
        case 14: {
            // Envelope (skate-audio eval/ops.rs `envelope`, GPL-3.0-only): +0 control self-offset, +2 previous control,
            // +3 segment, +4 remaining ms, +8 delta per tick, +12 output, +16 segment count, +18 release segment, +20
            // initial value, +24 + 8s {duration ms, target}. Control 1 = start / run, 2 = hold, 3 = release.
            constexpr float tick = 31.999998f;
            const auto control = i32(mem_, b + u16(mem_, b));
            const auto prev = static_cast<std::int8_t>(u8(mem_, b + 2));
            auto segment = u8(mem_, b + 3);
            float remaining = f32(mem_, b + 4), delta = f32(mem_, b + 8), output = f32(mem_, b + 12);
            const auto count = u8(mem_, b + 16);
            const auto release = static_cast<std::int16_t>(u16(mem_, b + 18));
            const auto duration = [&](std::uint8_t s) { return f32(mem_, b + 24 + 8 * static_cast<std::size_t>(s)); };
            const auto target = [&](std::uint8_t s) { return f32(mem_, b + 28 + 8 * static_cast<std::size_t>(s)); };
            const auto program = [&](std::uint8_t s, float from) {
                const float d = duration(s);
                remaining = d;
                delta = ((target(s) - from) / d) * tick;
            };
            if (control == 1 && prev == 0) {
                output = f32(mem_, b + 20);
                segment = 0;
                program(0, output);
            } else if (control == 3 && prev != 3 && static_cast<std::int16_t>(segment) < release) {
                segment = static_cast<std::uint8_t>(release);
                program(segment, output);
            } else if (control == 1 || control == 3) {
                if (segment < count) {
                    remaining -= tick;
                    if (remaining > 0.f) output += delta;
                    else {
                        output = target(segment);
                        ++segment;
                        if (segment < count) program(segment, target(static_cast<std::uint8_t>(segment - 1)));
                        else output = 0.f;
                    }
                }
                if (segment >= count) output = 0.f;
            } else if (control != 2) {
                output = 0.f;
            }
            put8(mem_, b + 3, segment);
            put_f32(mem_, b + 4, remaining);
            put_f32(mem_, b + 8, delta);
            put_f32(mem_, b + 12, output);
            put8(mem_, b + 2, static_cast<std::uint8_t>(i32(mem_, b + u16(mem_, b))));
            return aems_detail::round(output);
        }
        case 15: return op15(b);
        case 16: {
            // Retail DelayLine: +0 input self-offset, +2 ring slots, +4 write,
            // +6 read, +8 previous delay, +12 ring words.
            const auto input = b + u16(mem_, b);
            require(mem_, input, 8, "AEMS delay-line input");
            const auto slots = u16(mem_, b + 2);
            if (slots == 0) throw std::runtime_error("AEMS delay line has zero ring slots");
            const auto ring = b + 12;
            require(mem_, ring, std::size_t(slots) * 4u, "AEMS delay-line ring");
            const auto value = i32(mem_, input);
            auto delay = i32(mem_, input + 4);
            auto write = u16(mem_, b + 4);
            auto read = u16(mem_, b + 6);
            if (delay != i32(mem_, b + 8)) {
                put_i32(mem_, b + 8, delay);
                if (delay < 0) {
                    put_i32(mem_, input + 4, 0);
                    delay = 0;
                }
                const float offset_ms = static_cast<float>(delay) / 31.999998f + 0.5f;
                auto offset = static_cast<std::int32_t>(offset_ms);
                if (offset >= static_cast<std::int32_t>(slots)) offset = static_cast<std::int32_t>(slots) - 1;
                write = static_cast<std::uint16_t>(read + static_cast<std::uint16_t>(offset));
            }
            if (write >= slots) write = static_cast<std::uint16_t>(write - slots);
            if (read >= slots) read = 0;
            put_i32(mem_, ring + 4u * write, value);
            const auto result = i32(mem_, ring + 4u * read);
            put16(mem_, b + 4, static_cast<std::uint16_t>(write + 1u));
            put16(mem_, b + 6, static_cast<std::uint16_t>(read + 1u));
            return result;
        }
        case 17: {
            const auto count = u8(mem_, b); const auto control = i32(mem_, b + 4);
            return control >= 1 && control <= count ? i32(mem_, b + 8 + 4 * static_cast<std::size_t>(control - 1)) : 0;
        }
        case 18: {
            const auto count = static_cast<std::int32_t>(u8(mem_, b));
            const auto previous = static_cast<std::int16_t>(u16(mem_, b + 2));
            if (previous >= 1 && previous <= count) put_i32(mem_, b + 12 + 4 * static_cast<std::size_t>(previous - 1), 0);
            const auto control = i32(mem_, b + 4);
            if (control >= 1 && control <= count) {
                put_i32(mem_, b + 12 + 4 * static_cast<std::size_t>(control - 1), i32(mem_, b + 8));
                put16(mem_, b + 2, static_cast<std::uint16_t>(control));
            }
            return i32(mem_, b + 12);
        }
        case 22: {
            const auto count = std::max<std::uint8_t>(u8(mem_, b), 1);
            std::int32_t sum = 0;
            for (std::size_t i = 0; i < count; ++i) sum = wrap_add(sum, i32(mem_, b + 4 + 4 * i));
            return sum;
        }
        case 23: return wrap_sub(i32(mem_, b), i32(mem_, b + 4));
        case 24: return wrap_mul(i32(mem_, b), i32(mem_, b + 4));
        case 25: return divide(i32(mem_, b), i32(mem_, b + 4));
        case 21: {
            const auto count = u8(mem_, b); const float scale = f32(mem_, b + 4); float acc = static_cast<float>(i32(mem_, b + 8));
            for (std::size_t i = 1; i < count; ++i) acc *= static_cast<float>(i32(mem_, b + 8 + 4 * i));
            return round(scale * acc);
        }
        case 26: {
            const auto a = i32(mem_, b), d = i32(mem_, b + 4); if (d == 0) return 0;
            const auto q = divide(a, d); return wrap_sub(a, wrap_mul(q, d));
        }
        case 27: return player(b, voices);
        case 28: {
            const auto period = i32(mem_, b + 8); if (period <= 0) return 0;
            const float inc = 31.999998f / static_cast<float>(period); float phase = f32(mem_, b + 4);
            if (!std::isfinite(phase)) phase = 0.f;
            while (phase >= 1.f) phase -= 1.f;
            const float amp = static_cast<float>(i32(mem_, b + 12)); float sample{};
            switch (u8(mem_, b)) {
            case 0: {
                const auto u = static_cast<std::uint32_t>(round(phase * 1024.f)); const auto q = (u >> 8) & 3u, ix = u & 255u;
                const float sine = static_cast<float>(std::min(65535.0, std::floor(65536.0 * std::sin(static_cast<double>(ix) * 3.14159265358979323846 / 512.0))));
                const float rev = static_cast<float>(std::min(65535.0, std::floor(65536.0 * std::sin(static_cast<double>(256u - ix) * 3.14159265358979323846 / 512.0))));
                sample = ((q == 0 ? sine : q == 1 ? rev : q == 2 ? -sine : -rev) * amp) * (1.f / 65536.f); break;
            }
            case 1: sample = phase < 0.5f ? 0.f : amp; break;
            case 2: sample = phase * amp; break;
            default: sample = phase < 0.5f ? phase * amp * 2.f : (1.f - phase) * amp * 2.f; break;
            }
            put_f32(mem_, b + 4, phase + inc); return round(sample);
        }
        case 29: {
            const auto target = i32(mem_, b + 24); float current = f32(mem_, b);
            if (static_cast<float>(target) == current) return target;
            const auto duration = i32(mem_, b + 16); float delta = f32(mem_, b + 4);
            if (target != i32(mem_, b + 8) || duration != i32(mem_, b + 12)) {
                put_i32(mem_, b + 8, target); put_i32(mem_, b + 12, duration);
                if (duration <= 0) { put_f32(mem_, b, static_cast<float>(target)); return target; }
                delta = (((static_cast<float>(target) - current) / static_cast<float>(duration)) * 31.999998f) * (1.f / 4096.f);
                put_f32(mem_, b + 4, delta);
            }
            current = std::fma(static_cast<float>(i32(mem_, b + 20)), delta, current);
            const float t = static_cast<float>(target);
            if ((delta < 0.f && current < t) || (delta >= 0.f && current > t)) current = t;
            put_f32(mem_, b, current); return round(current);
        }
        case 30: {
            const auto count = std::max<std::uint8_t>(u8(mem_, b), 1); std::int32_t sum = 0;
            for (std::size_t i = 0; i < count; ++i) sum = wrap_add(sum, i32(mem_, b + 8 + 4 * i));
            return std::min(sum, i32(mem_, b + 4));
        }
        case 31: return std::max(wrap_sub(i32(mem_, b + 4), i32(mem_, b + 8)), i32(mem_, b));
        case 32: return std::min(wrap_mul(i32(mem_, b + 4), i32(mem_, b + 8)), i32(mem_, b));
        case 33: return std::min(i32(mem_, b), i32(mem_, b + 4));
        case 34: return std::max(i32(mem_, b), i32(mem_, b + 4));
        case 35: return round((static_cast<float>(i32(mem_, b + 8)) * static_cast<float>(i32(mem_, b + 4))) * f32(mem_, b));
        case 36: return wrap_add(i32(mem_, b), i32(mem_, b + 4));
        case 37: {
            const auto trigger = u8(mem_, b + 25);
            put8(mem_, b + 25, 0);
            return trigger;
        }
        case 39: {
            const auto value = i32(mem_, b + 20);
            const auto previous = i32(mem_, b + 16);
            if (value != previous) {
                put_i32(mem_, b + 16, value);
                const auto target = global_writes_.find(static_cast<std::uint32_t>(b));
                if (target != global_writes_.end()) {
                    const auto clamped = std::clamp(value, i32(mem_, b + 8), i32(mem_, b + 12));
                    (*global_values_)[target->second] = clamped;
                }
            }
            return 0;
        }
        default: throw std::runtime_error("AEMS Class_Flips uses an unsupported opcode " + std::to_string(code));
        }
    }

    std::int32_t player(std::size_t b, AemsFlipVoiceMixer& voices) {
        const auto control = std::clamp(aems_detail::i32(mem_, b + 24), 0, 2);
        const auto prev0 = static_cast<std::int32_t>(static_cast<std::int8_t>(aems_detail::u8(mem_, b + 12)));
        const auto prev1 = static_cast<std::int32_t>(static_cast<std::int8_t>(aems_detail::u8(mem_, b + 13)));
        auto voice = aems_detail::u32(mem_, b + 8);
        const auto count = aems_detail::u8(mem_, b + 14);
        const bool updates = aems_detail::u8(mem_, b + 15) != 0;
        const auto outputs = b + 28 + 12 * static_cast<std::size_t>(count);
        const auto clear = [&] {
            if (updates) for (std::size_t k = 0; k < 2; ++k) aems_detail::put_i32(mem_, outputs + 4 * k, 0);
        };
        const auto push = [&](std::size_t k) {
            const auto at = b + 28 + 12 * k;
            const auto id = aems_detail::u8(mem_, at);
            auto value = aems_detail::i32(mem_, at + 8);
            if (id == 0 || id == 6 || id == 7) value = std::clamp(value, 0, 65535);
            else if (id == 2 || id == 5 || id == 8) value = std::clamp(value, 0, 32767);
            voices.set(voice, id, value); aems_detail::put_i32(mem_, at + 4, value);
        };
        if (control != prev0) {
            if (control == 0) { if (voice != 0) { voices.release(voice); voice = 0; clear(); } }
            else if (control == 1) {
                if (voice != 0) voices.resume(voice);
                else if (!(prev0 == 2 && prev1 == 1)) {
                    const auto group = static_cast<std::size_t>(aems_detail::u32(mem_, b + 4));
                    const auto entries = aems_detail::u32(bank_, group);
                    if (entries != 0) {
                        const auto k = static_cast<std::size_t>(std::clamp(aems_detail::i32(mem_, b + 20), 0, static_cast<std::int32_t>(entries - 1)));
                        const auto entry = group + 4 + 12 * k; const auto slot = aems_detail::u16(bank_, entry);
                        if (slot == 0xFFFF) clear();
                        else {
                            std::array<std::uint8_t, 6> angles{};
                            for (std::size_t a = 0; a < angles.size(); ++a) angles[a] = aems_detail::u8(bank_, entry + 3 + a);
                            bool flange_b=false;
                            for (std::size_t r = 0; r < count; ++r) {
                                const auto route = b + 28 + 12 * r;
                                if (aems_detail::u8(mem_, route) == 9) {
                                    voices.resolve_eq_route(aems_detail::i32(mem_, route + 8));
                                    static const bool route_debug = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_ROUTE_DEBUG") == 0 && v; std::free(v); return on; }();
                                    static std::atomic<int> route_logs{0};
                                    if (route_debug && route_logs.fetch_add(1) < 400)
                                        std::cout << "AEMS_ROUTE slot=" << slot << " code=" << aems_detail::i32(mem_, route + 8) << '\n';
                                }
                            }
                            // Routing records9+ carry code, next enable, next level.
                            for(std::size_t r=0;r+2<count;++r){
                                const auto route=b+28+12*r;
                                if(aems_detail::u8(mem_,route)>=9&&aems_detail::i32(mem_,route+8)==16384&&
                                   aems_detail::i32(mem_,route+20)==1){flange_b=true;break;}
                            }
                            voice = voices.open(slot, angles,flange_b);
                            if (voice == 0) clear(); else for (std::size_t p = 0; p < count; ++p) push(p);
                        }
                    } else clear();
                }
            } else if (voice != 0) voices.pause(voice);
            aems_detail::put8(mem_, b + 13, static_cast<std::uint8_t>(prev0));
            aems_detail::put8(mem_, b + 12, static_cast<std::uint8_t>(control));
        }
        std::int32_t result = voice != 0 && control == 1 ? 1 : voice != 0 && control == 2 ? 2 : 0;
        if (control == 1 && voice != 0) {
            for (std::size_t p = 0; p < count; ++p) {
                const auto at = b + 28 + 12 * p;
                if (aems_detail::i32(mem_, at + 8) != aems_detail::i32(mem_, at + 4)) push(p);
            }
            const auto status = voices.query(voice);
            if (!status.alive) { voices.release(voice); voice = 0; clear(); result = 0; }
            else if (updates) {
                aems_detail::put_i32(mem_, outputs, status.remaining_ms);
                aems_detail::put_i32(mem_, outputs + 4, status.elapsed_ms);
            }
        }
        aems_detail::put32(mem_, b + 8, voice); return result;
    }

public:
    static std::size_t class_module_count(std::span<const std::uint8_t> data, std::string_view class_name) {
        return exported_class_handles(data, class_name).size();
    }
    explicit AemsFlipPatch(std::vector<std::uint8_t> bank, std::string_view class_name = "Class_Flips",
                           std::size_t expected_player_nodes = 9, std::size_t module_ordinal = 0,
                           std::shared_ptr<std::unordered_map<std::uint64_t, std::int32_t>> global_values = {},
                           std::shared_ptr<AemsFunctionBus> function_bus = {})
        : bank_(std::move(bank)), class_name_(class_name), module_ordinal_(module_ordinal), global_values_(global_values ? std::move(global_values)
                                                               : std::make_shared<std::unordered_map<std::uint64_t, std::int32_t>>()),
          function_bus_(function_bus ? std::move(function_bus) : std::make_shared<AemsFunctionBus>()) {
        const auto data = std::span<const std::uint8_t>(bank_);
        if (data.size() < 0x5C || std::memcmp(data.data(), "ABKC", 4) != 0) throw std::runtime_error("AEMS trick bank is not ABKC");
        const auto interface_at = static_cast<std::size_t>(aems_detail::u32(data, 0x38));
        const auto exports = aems_detail::u32(data, interface_at);
        std::vector<std::uint32_t> class_handles;
        std::unordered_map<std::uint32_t, Symbol> symbols;
        for (std::uint32_t i = 0; i < exports; ++i) {
            const auto at = interface_at + 4 + 12 * static_cast<std::size_t>(i);
            const auto handle = aems_detail::u32(data, at);
            const auto name_at = static_cast<std::size_t>(aems_detail::u32(data, at + 4));
            const auto kind = aems_detail::u32(data, at + 8) >> 24;
            if (name_at + 4 >= data.size()) continue;
            symbols.emplace(handle, Symbol{kind, aems_detail::u16(data, name_at), aems_detail::u16(data, name_at + 2)});
            if (kind != 1) continue;
            const auto begin = name_at + 4;
            const auto end = std::find(data.begin() + static_cast<std::ptrdiff_t>(begin), data.end(), std::uint8_t{0});
            const std::string name(data.begin() + static_cast<std::ptrdiff_t>(begin), end);
            if (name == class_name) class_handles.push_back(handle);
        }
        if (module_ordinal >= class_handles.size()) throw std::runtime_error("AEMS bank has no " + std::string(class_name) + " module at requested ordinal");
        const auto class_handle = class_handles[module_ordinal];
        const auto module_count = aems_detail::u16(data, 0x0A);
        std::size_t module_at = static_cast<std::size_t>(aems_detail::u32(data, 0x1C));
        bool found = false;
        for (std::uint16_t mi = 0; mi < module_count; ++mi) {
            aems_detail::require(data, module_at, 0x3C, "module");
            const auto players = aems_detail::u8(data, module_at + 0x24), controllers = aems_detail::u8(data, module_at + 0x27);
            const auto object_count = static_cast<std::size_t>(players) + controllers;
            if (module_at + 4 == class_handle) {
                found = true; max_instances_ = static_cast<std::uint32_t>(std::max<std::int16_t>(1, aems_detail::i16(data, module_at + 0x1E)));
                const auto globals = aems_detail::u16(data, module_at + 0x20);
                const auto functions = aems_detail::u16(data, module_at + 0x22);
                const bool has_destructor = aems_detail::u8(data, module_at + 0x25) != 0;
                const bool has_class_data = aems_detail::u8(data, module_at + 0x26) != 0;
                class_data_ = 24 + (has_destructor ? 20u : 0u) + std::uint32_t(globals) * 28u;
                destructor_ = has_destructor ? 24u : 0u;
                if (!has_class_data) throw std::runtime_error("Class_Flips module has no ClassData state");
                const auto code_at = static_cast<std::size_t>(aems_detail::u32(data, module_at + 0x28));
                const auto template_at = static_cast<std::size_t>(aems_detail::u32(data, module_at + 0x2C));
                const auto template_size = static_cast<std::size_t>(aems_detail::u32(data, module_at + 0x30));
                aems_detail::require(data, template_at, template_size, "module template");
                mem_.assign(data.begin() + static_cast<std::ptrdiff_t>(template_at), data.begin() + static_cast<std::ptrdiff_t>(template_at + template_size));
                template_ = mem_;
                std::uint32_t function_state = class_data_ + (std::uint32_t(aems_detail::u8(mem_, class_data_ + 16)) + 5u) * 4u;
                for (std::uint16_t fi = 0; fi < functions; ++fi) {
                    const auto absolute = static_cast<std::uint32_t>(template_at) + function_state;
                    if (const auto it = symbols.find(absolute); it != symbols.end() && it->second.kind == 2)
                        function_states_.emplace_back(function_state, symbol_key(it->second));
                    function_state += (std::uint32_t(aems_detail::u8(mem_, function_state + 24)) + 7u) * 4u;
                }
                std::size_t pc = code_at; std::int64_t block = 24;
                for (;;) {
                    aems_detail::require(data, pc, 4, "program instruction");
                    const auto code = aems_detail::u8(data, pc);
                    if (code == 255) break;
                    const auto pair_count = aems_detail::u8(data, pc + 1);
                    aems_detail::require(data, pc, 8 + 8 * static_cast<std::size_t>(pair_count), "program copy pairs");
                    Op op; op.code = code; op.block = static_cast<std::uint32_t>(block);
                    if (code == 27) player_blocks_.push_back(op.block);
                    if (code == 5) {
                        const auto absolute = static_cast<std::uint32_t>(template_at) + op.block;
                        if (const auto it = symbols.find(absolute); it != symbols.end() && it->second.kind == 2)
                            function_calls_.emplace(op.block, symbol_key(it->second));
                    }
                    if (code == 2 || code == 39) {
                        const auto absolute = static_cast<std::uint32_t>(template_at) + op.block;
                        if (const auto it = symbols.find(absolute); it != symbols.end() && it->second.kind == 0) {
                            if (code == 2) global_reads_.emplace_back(op.block, symbol_key(it->second));
                            else global_writes_.emplace(op.block, symbol_key(it->second));
                        }
                    }
                    for (std::size_t p = 0; p < pair_count; ++p)
                        op.copies.emplace_back(aems_detail::i32(data, pc + 4 + 8 * p), aems_detail::i32(data, pc + 8 + 8 * p));
                    const auto advance = aems_detail::i32(data, pc + 4 + 8 * pair_count);
                    program_.push_back(std::move(op)); block += advance; pc += 8 + 8 * pair_count;
                    if (block < 0 || block > static_cast<std::int64_t>(template_size)) throw std::runtime_error("AEMS Class_Flips program leaves its template");
                }
                if (block != static_cast<std::int64_t>(template_size)) throw std::runtime_error("AEMS Class_Flips program/template size mismatch");
                break;
            }
            module_at += 0x3C + 4 * object_count;
        }
        if (!found) throw std::runtime_error(std::string(class_name) + " export does not bind to a module");
        if (expected_player_nodes && player_blocks_.size() != expected_player_nodes)
            throw std::runtime_error(std::string(class_name) + " Player layout changed (unexpected Player-node count)");
        aems_detail::require(mem_, class_data_, 20, "ClassData state");
    }
    // Plays this class on the audio engine instead of the patch's own interpreter (unless SKATE3_OLD_AUDIO=1):
    // post = new Csis::<Class>(member data), redeliver = SetMemberData, release = Class::Release; the AEMS timer and
    // the TU3 sample players on the engine do the rest, so walk() does nothing and the patch's voices stay silent.
    // A Csis object starts its class's module in EVERY loaded bank, so only module ordinal 0 posts; the utility
    // classes are made once by the engine. `bank_member` like "data/audio/Common.abk".
    bool use_engine(const std::filesystem::path& audiofiles, std::string bank_member) {
        if (!skate3::viewer::audio::rwac::AudioEngine::enabled()) return false;
        auto& engine = skate3::viewer::audio::rwac::AudioEngine::get();
        {
            auto guard = engine.lock();
            if (!audiofiles.empty() && !engine.open_game_audio(audiofiles)) return false;
            if (!audiofiles.empty()) engine.open_db(audiofiles.parent_path().parent_path() / "big" / "db.big");
            if (!engine.aems_bank(bank_member)) return false;
        }
        engine.start_output();
        engine_bank_ = std::move(bank_member);
        engine_utility_ = class_name_ == "c_emitter_utility" || class_name_ == "Start_up_Play_ctl" || class_name_ == "c_foley_utility";
        engine_mode_ = true;
        return true;
    }
    bool engine_mode() const { return engine_mode_; }
    bool active() const { return posted_; }
    // Nothing live and every released instance's destructor tail finished.
    bool idle() const { return !posted_ && retiring_.empty(); }
    std::uint32_t max_instances() const { return max_instances_; }
    std::size_t player_node_count() const { return player_blocks_.size(); }
    std::vector<std::int32_t> debug_payload() const {
        std::vector<std::int32_t> result;
        const auto count = aems_detail::u8(mem_, static_cast<std::size_t>(class_data_) + 16);
        result.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            result.push_back(aems_detail::i32(mem_, static_cast<std::size_t>(class_data_) + 20 + 4 * i));
        return result;
    }
    std::vector<std::int32_t> debug_words(std::size_t offset, std::size_t count) const {
        aems_detail::require(mem_, offset, count * 4, "debug AEMS words");
        std::vector<std::int32_t> result;
        result.reserve(count);
        for (std::size_t i = 0; i < count; ++i) result.push_back(aems_detail::i32(mem_, offset + 4 * i));
        return result;
    }
    std::vector<std::array<std::int32_t, 5>> debug_writers(std::size_t target) const {
        std::vector<std::array<std::int32_t, 5>> result;
        for (const auto& op : program_) {
            for (const auto& [src, dst] : op.copies) {
                if (static_cast<std::int64_t>(op.block) + dst != static_cast<std::int64_t>(target)) continue;
                const auto source = src == -1 ? 0 : aems_detail::i32(
                    mem_, static_cast<std::size_t>(static_cast<std::int64_t>(op.block) + src));
                result.push_back({op.code, static_cast<std::int32_t>(op.block), src, dst, source});
            }
        }
        return result;
    }
    std::size_t opcode_count(std::uint8_t code) const {
        return static_cast<std::size_t>(std::count_if(program_.begin(), program_.end(), [code](const Op& op) { return op.code == code; }));
    }
    std::size_t function_state_count() const { return function_states_.size(); }
    const std::vector<std::pair<std::uint32_t, std::uint64_t>>& debug_function_states() const { return function_states_; }
    std::size_t function_call_count() const { return function_calls_.size(); }
    std::vector<std::pair<std::uint32_t, std::uint64_t>> debug_global_reads() const {
        return global_reads_;
    }
    std::vector<std::pair<std::uint32_t, std::uint64_t>> debug_global_writes() const {
        return {global_writes_.begin(), global_writes_.end()};
    }
    std::size_t global_read_count() const { return global_reads_.size(); }
    std::size_t global_write_count() const { return global_writes_.size(); }
    std::vector<std::array<std::int32_t, 5>> debug_players() const {
        std::vector<std::array<std::int32_t, 5>> result;
        for (const auto block : player_blocks_) {
            const auto group = static_cast<std::size_t>(aems_detail::u32(mem_, static_cast<std::size_t>(block) + 4));
            const auto entries = aems_detail::u32(bank_, group);
            const auto selector = std::clamp(aems_detail::i32(mem_, static_cast<std::size_t>(block) + 20), 0, static_cast<std::int32_t>(entries ? entries - 1 : 0));
            const auto slot = entries == 0 ? 0xFFFF : aems_detail::u16(bank_, group + 4 + 12 * static_cast<std::size_t>(selector));
            result.push_back({aems_detail::i32(mem_, static_cast<std::size_t>(block) + 24),
                              selector,
                              static_cast<std::int32_t>(entries),
                              static_cast<std::int32_t>(aems_detail::u32(mem_, static_cast<std::size_t>(block) + 8)),
                              slot});
        }
        return result;
    }
    std::vector<std::vector<std::pair<std::int32_t, std::int32_t>>> debug_player_inputs() const {
        std::vector<std::vector<std::pair<std::int32_t, std::int32_t>>> result;
        for (const auto block : player_blocks_) {
            const auto count = aems_detail::u8(mem_, static_cast<std::size_t>(block) + 14);
            std::vector<std::pair<std::int32_t, std::int32_t>> inputs;
            for (std::size_t i = 0; i < count; ++i) {
                const auto at = static_cast<std::size_t>(block) + 28 + 12 * i;
                inputs.emplace_back(aems_detail::u8(mem_, at), aems_detail::i32(mem_, at + 8));
            }
            result.push_back(std::move(inputs));
        }
        return result;
    }
    void post(const std::array<std::int32_t, 28>& payload) {
        if (engine_mode_) {
            if (posted_) return;
            auto& engine = skate3::viewer::audio::rwac::AudioEngine::get();
            auto guard = engine.lock();
            if (engine_utility_) engine.ensure_utility(engine_bank_, class_name_);
            else if (module_ordinal_ == 0) engine_object_.set_locked(engine, engine.aems.create_object(class_name_, std::vector<std::int32_t>(payload.begin(), payload.end())));
            posted_ = true;
            return;
        }
        if (posted_ || retiring_.size() >= max_instances_) return;
        mem_ = template_;
        const auto n = aems_detail::u8(mem_, class_data_ + 16);
        if (n > payload.size()) throw std::runtime_error("Class_Flips payload exceeds its 28-word class data");
        for (std::size_t i = 0; i < n; ++i) aems_detail::put_i32(mem_, class_data_ + 20 + 4 * i, payload[i]);
        posted_ = true;
    }
    void redeliver(const std::array<std::int32_t, 28>& payload) {
        if (!posted_) return;
        if (engine_mode_) {
            if (!engine_object_) return;
            auto& engine = skate3::viewer::audio::rwac::AudioEngine::get();
            auto guard = engine.lock();
            engine_object_->data.assign(payload.begin(), payload.end());
            engine.aems.set_member_data(*engine_object_);
            return;
        }
        const auto n = aems_detail::u8(mem_, class_data_ + 16);
        for (std::size_t i = 0; i < n; ++i) aems_detail::put_i32(mem_, class_data_ + 20 + 4 * i, payload[i]);
    }
    void release() {
        if (engine_mode_) {
            if (!posted_ || engine_utility_) return;
            if (engine_object_) {
                auto& engine = skate3::viewer::audio::rwac::AudioEngine::get();
                auto guard = engine.lock();
                engine_object_.release_locked(engine);
            }
            posted_ = false;
            return;
        }
        if (!posted_ || destructor_ == 0) return;
        aems_detail::put_i32(mem_, destructor_ + 16, 1);
        retiring_.push_back(std::move(mem_));
        mem_ = template_;
        posted_ = false;
    }
    void walk_instance(AemsFlipVoiceMixer& voices) {
        if (!posted_) return;
        for (const auto& [block, key] : global_reads_) {
            const auto value = global_values_->find(key);
            if (value == global_values_->end()) global_values_->emplace(key, aems_detail::i32(mem_, static_cast<std::size_t>(block) + 24));
            else aems_detail::put_i32(mem_, static_cast<std::size_t>(block) + 24, value->second);
        }
        for (const auto& [offset, key] : function_states_) {
            const auto message = function_bus_->messages.find(key);
            const auto seen = function_seen_.find(offset);
            if (message == function_bus_->messages.end() || (seen != function_seen_.end() && seen->second >= message->second.serial)) continue;
            const auto count = static_cast<std::size_t>(aems_detail::u8(mem_, offset + 24));
            for (std::size_t i = 0; i < count; ++i)
                aems_detail::put_i32(mem_, offset + 28 + 4 * i, i < message->second.parameters.size() ? message->second.parameters[i] : 0);
            aems_detail::put8(mem_, offset + 25, 1);
            function_seen_[offset] = message->second.serial;
        }
        for (const auto& op : program_) {
            const auto result = exec(op.code, op.block, voices);
            for (const auto& [src, dst] : op.copies) {
                const auto to = static_cast<std::int64_t>(op.block) + dst;
                if (to < 0) continue;
                const auto value = src == -1 ? result : aems_detail::i32(mem_, static_cast<std::size_t>(static_cast<std::int64_t>(op.block) + src));
                aems_detail::put_i32(mem_, static_cast<std::size_t>(to), value);
            }
        }
    }
    void walk(AemsFlipVoiceMixer& voices) {
        if (engine_mode_) return;
        // Class::Release delivers the destructor trigger to the still-live
        // program. Its authored envelope and destructor decide when it dies.
        auto current = std::move(mem_);
        const bool current_posted = posted_;
        for (auto it = retiring_.begin(); it != retiring_.end();) {
            mem_ = std::move(*it);
            posted_ = true;
            walk_instance(voices);
            if (posted_) { *it = std::move(mem_); ++it; }
            else it = retiring_.erase(it);
        }
        mem_ = std::move(current);
        posted_ = current_posted;
        walk_instance(voices);
    }
};

class WinMmStereoBlockOutput {
    static constexpr std::size_t kBuffers = 8;
    struct Buffer { WAVEHDR header{}; std::array<std::int16_t, kAemsFlipBlockSamples> pcm{}; };
    HWAVEOUT device_{};
    std::array<Buffer, kBuffers> buffers_{};
    std::function<void(std::array<float, kAemsFlipBlockSamples>&)> render_;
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
                std::array<float, kAemsFlipBlockSamples> block{};
                try { render_(block); }
                catch (...) { failed_.store(true, std::memory_order_release); running_.store(false, std::memory_order_release); break; }
                for (std::size_t i = 0; i < block.size(); ++i)
                    b.pcm[i] = static_cast<std::int16_t>(std::lround(std::clamp(block[i], -1.f, 32767.f / 32768.f) * 32768.f));
                AudioCapture::get().stream(this, b.pcm.data(), block.size() / 2, 2, render_.target_type().name());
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
    explicit WinMmStereoBlockOutput(std::function<void(std::array<float, kAemsFlipBlockSamples>&)> render) : render_(std::move(render)) {
        if (!render_) throw std::invalid_argument("AEMS output needs a block renderer");
        WAVEFORMATEX format{}; format.wFormatTag = WAVE_FORMAT_PCM; format.nChannels = 2;
        format.nSamplesPerSec = 48000; format.wBitsPerSample = 16; format.nBlockAlign = 4; format.nAvgBytesPerSec = 192000;
        if (s3_waveOutOpen(&device_, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            throw std::runtime_error("Cannot open AEMS trick audio output");
        try {
            for (auto& b : buffers_) {
                b.header = {}; b.header.lpData = reinterpret_cast<LPSTR>(b.pcm.data()); b.header.dwBufferLength = static_cast<DWORD>(sizeof(b.pcm));
                if (s3_waveOutPrepareHeader(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR ||
                    s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR)
                    throw std::runtime_error("Cannot prepare AEMS trick audio buffer");
            }
            running_.store(true, std::memory_order_release); worker_ = std::thread([this] { run(); });
        } catch (...) { release(); throw; }
    }
    WinMmStereoBlockOutput(const WinMmStereoBlockOutput&) = delete;
    WinMmStereoBlockOutput& operator=(const WinMmStereoBlockOutput&) = delete;
    ~WinMmStereoBlockOutput() { release(); }
    bool failed() const { return failed_.load(std::memory_order_acquire); }
};

inline std::vector<AemsTrickPcm> load_aems_flip_samples(std::span<const std::uint8_t> bank, const std::filesystem::path& decoded,
                                                        std::size_t expected_slots = 33) {
        using namespace aems_detail;
        if (bank.size() < 0x24 || std::memcmp(bank.data(), "ABKC", 4) != 0) throw std::runtime_error("Invalid AEMS flip bank");
        const auto base = static_cast<std::size_t>(u32(bank, 0x20));
        require(bank, base, 12, "S10A directory");
        if (std::memcmp(bank.data() + base, "S10A", 4) != 0) throw std::runtime_error("Flip bank has no S10A directory");
        const auto capacity = u32(bank, base + 8);
        if (capacity > (bank.size() - base - 12) / 4) throw std::runtime_error("Invalid flip bank S10A capacity");
        // On the audio engine every class plays its samples from the retail bank (audiofiles.big); the decoded WAV folder
        // is the old renderers' input (SKATE3_OLD_AUDIO=1) and is not needed, so a playtest without private/game-audio
        // starts every class. The slot table keeps its size and rates (the classes check the layout).
        const bool engine = skate3::viewer::audio::rwac::AudioEngine::enabled();
        std::vector<AemsTrickPcm> result;
        for (std::uint32_t slot = 0; slot < capacity; ++slot) {
            const auto relative = u32(bank, base + 12 + 4 * slot);
            if (relative == 0xFFFFFFFFu) break;
            const auto at = base + relative;
            require(bank, at, 16, "S10A sample header");
            const auto word = u32(bank, at), flags = u32(bank, at + 4);
            const auto codec = (word >> 24) & 0xFu, channels = ((word >> 18) & 0x3Fu) + 1u, rate = word & 0x3FFFFu;
            const auto frames = flags & 0x1FFFFFFFu;
            // Any rate up to 48 kHz: the voice mixer resamples by the sample's own rate (sense_of_speed.abk has 22.05 kHz slots).
            if (codec != 3 || channels < 1 || channels > 8 || rate < 8000 || rate > 48000 || frames == 0)
                throw std::runtime_error("Unsupported Class_Flips sample format at slot " + std::to_string(slot));
            if (engine) { AemsTrickPcm silent; silent.rate = rate; result.push_back(std::move(silent)); continue; }
            const auto wav = decoded / (std::to_string(slot) + ".wav");
            result.push_back(load_aems_mono_wav(wav, rate, frames));
        }
        if (expected_slots && result.size() != expected_slots)
            throw std::runtime_error("AEMS bank S10A sentinel/layout changed (unexpected used slot count)");
        return result;
    }

class AemsFlipAudio {
    struct PosHistory { std::array<float, 2> distance{}, rate{}; bool primed{}; };
    struct Outputs { std::array<std::int32_t, 9> level{}; std::int32_t raw{}, pitch{4096}, cloth_pitch{4096}; };
    static std::shared_ptr<std::unordered_map<std::uint64_t, std::int32_t>> load_audio_global_defaults(
        const std::filesystem::path& audiofiles) {
        skate3::assets::BigArchive archive(audiofiles);
        auto values = std::make_shared<std::unordered_map<std::uint64_t, std::int32_t>>();
        for (const auto& entry : archive.entries()) {
            if (entry.path.size() < 4 || entry.path.substr(entry.path.size() - 4) != ".csi") continue;
            const auto data = archive.read(entry);
            const std::span<const std::uint8_t> bytes(data);
            if (bytes.size() < 0x28 || std::memcmp(bytes.data(), "MOIR", 4) != 0)
                throw std::runtime_error("Invalid AEMS CSI project " + entry.path);
            const auto functions = aems_detail::u16(bytes, 0x0A);
            const auto classes = aems_detail::u16(bytes, 0x0C);
            const auto globals = aems_detail::u16(bytes, 0x0E);
            const auto project = aems_detail::u16(bytes, 0x10);
            const std::size_t global_at = 0x28u + std::size_t(functions) * 12u + std::size_t(classes) * 12u;
            aems_detail::require(bytes, global_at, std::size_t(globals) * 16u, "CSI global table");
            for (std::size_t i = 0; i < globals; ++i) {
                const auto record = global_at + i * 16u;
                const auto id = aems_detail::u16(bytes, record + 12);
                const auto key = (std::uint64_t(project) << 32) | id;
                values->insert_or_assign(key, aems_detail::i32(bytes, record + 4));
            }
        }
        return values;
    }
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch patch_;
    std::vector<std::uint8_t> cloth_bank_;
    std::vector<AemsTrickPcm> cloth_samples_;
    AemsFlipVoiceMixer cloth_voices_;
    std::shared_ptr<std::unordered_map<std::uint64_t, std::int32_t>> cloth_globals_;
    std::shared_ptr<AemsFunctionBus> cloth_functions_;
    std::vector<std::uint8_t> emitter_utility_bank_;
    std::vector<std::uint8_t> common_bank_;
    AemsFlipPatch emitter_utility_patch_;
    AemsFlipPatch common_startup_patch_;
    AemsFlipPatch cloth_a_patch_;
    AemsFlipPatch cloth_b_patch_;
    AemsFlipPatch cloth_utility_patch_;
    std::unique_ptr<MixMapRuntime> mixmap_;
    PosHistory pos_com_{}, pos_board_{};
    std::array<std::int32_t, 28> packet_{};
    std::int32_t flips_id_{-1};
    std::uint32_t blocks_{}, posts_{}, releases_{};
    bool flips_posted_{};
    std::int32_t slew_{};
    std::uint32_t bail_mixmap_frames_{};
    bool previous_bail_{}, previous_grinding_{};
    std::int32_t cloth_id_352_{-1}, previous_audio_trick_{-1};
    float cloth_trick_time_{}, cloth_b_time_{};
    std::int32_t cloth_a_id_{-1};
    bool cloth_a_posted_{}, cloth_b_posted_{};
    std::string last_debug_scorable_name_;
    std::int32_t last_debug_primary_{-2}, last_debug_secondary_{-2};
    bool last_debug_trick_active_{};
    bool reported_cloth_a_state_{}, reported_cloth_b_state_{}, reported_cloth_b_pcm_{};
    bool reported_flips_state_{}, reported_flips_pcm_{}, reported_flips_mixmap_{};
    float flips_event_peak_{};
    std::array<std::int32_t, 28> cloth_a_packet_{}, cloth_b_packet_{};
    float master_gain_{}, user_gain_{1.f};
    mutable std::mutex mutex_;
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    std::shared_ptr<SharedEqBus0> cloth_eq0_;
    SharedEqBus0::ProducerRegistration cloth_producer_;

    // On the audio engine the levels come from the game's one MixMap (BoardRollingAudio's), as in TU3: this class's
    // private copy pins the Master inputs at full, so the SFX slider, the music duck and the jitterers never reached
    // the flip and cloth sounds. `shared_levels_()` = object (1, 5) levels 0..8, raw 0, pitch 2, pitch 5;
    // `shared_flange_()` = Reverb object levels 2 and 3.
    std::function<std::array<std::int32_t, 12>()> shared_levels_;
    std::function<std::array<std::int32_t, 2>()> shared_flange_;
    Outputs shared_out_{};

    Outputs outputs() const {
        if (shared_levels_) return shared_out_;
        Outputs out{}; constexpr auto key = mixmap_keys::obj(1, 5, 0);
        for (std::size_t i = 0; i < out.level.size(); ++i) out.level[i] = mixmap_->level(key, i);
        out.raw = mixmap_->raw(key, 0); out.pitch = mixmap_->pitch_4096(key, 2); out.cloth_pitch = mixmap_->pitch_4096(key, 5); return out;
    }
    static std::int32_t speed_word(float value, std::uint32_t bits) {
        const float scaled = std::clamp(value * std::bit_cast<float>(bits), 0.f, 32767.f);
        return static_cast<std::int32_t>(std::trunc(scaled));
    }
    void write_objpos(std::uint32_t key, PosHistory& history, const AemsTrickFrame& s,
                      const std::array<float, 3>& position, const std::array<float, 3>& velocity) {
        using namespace aems_detail;
        std::uint32_t flags = static_cast<std::uint32_t>(mixmap_->input(key, 15)); flags |= 1u;
        auto origin = s.camera_position;
        const float horizontal = std::hypot(s.camera_forward[0], s.camera_forward[2]);
        if (horizontal > 1e-4f) { origin[0] -= s.camera_forward[0] / horizontal * 0.25f; origin[2] -= s.camera_forward[2] / horizontal * 0.25f; }
        const std::array<float, 2> d{distance(s.com_position, position), distance(s.camera_position, position)};
        std::array<float, 2> v{distance(velocity, s.com_velocity), distance(velocity, s.camera_velocity)};
        for (std::size_t i = 0; i < 2; ++i) {
            if (history.primed && history.distance[i] > d[i]) v[i] = -v[i];
            if (history.primed && ((history.rate[i] < 0.f && v[i] > 0.f) || (history.rate[i] > 0.f && v[i] < 0.f)))
                flags |= i == 0 ? 0x80000000u : 0x40000000u;
        }
        mixmap_->set_input(key, 2, azimuth(s.followed_facing, s.com_position, position));
        mixmap_->set_input(key, 3, azimuth(s.camera_forward, origin, position));
        mixmap_->set_input_f32(key, 0, d[0]); mixmap_->set_input_f32(key, 1, d[1]);
        mixmap_->set_input(key, 13, std::bit_cast<std::int32_t>(v[0])); mixmap_->set_input(key, 14, std::bit_cast<std::int32_t>(v[1]));
        mixmap_->set_input(key, 11, 0); mixmap_->set_input(key, 15, static_cast<std::int32_t>(flags));
        history.distance = d; history.rate = history.primed ? v : std::array<float, 2>{}; history.primed = true;
    }
    void write_mixmap(const AemsTrickFrame& s) {
        const auto master = mixmap_keys::master, music = mixmap_keys::obj(0, 1, 0), reverb = mixmap_keys::obj(0, 5, 0);
        for (std::size_t i = 1; i <= 4; ++i) mixmap_->set_input(master, i, 32767);
        for (const auto id : {1u, 2u, 5u}) mixmap_->set_input(music, id, 32767);
        mixmap_->set_input(reverb, 5, 32767);
        const auto key = mixmap_keys::ctl(1, 0, 0);
        const float speed = std::abs(s.ground_speed);
        mixmap_->set_input(key, 2, s.wheel_count == 0 ? 32767 : 0);
        const auto wheel_word = s.wheel_count == 0 ? 0 : s.wheel_count == 1 ? 8191 : s.wheel_count == 2 ? 16383 : s.wheel_count == 3 ? 24575 : 32767;
        mixmap_->set_input(key, 10, wheel_word); mixmap_->set_input(key, 4, s.brake ? 32767 : 0);
        mixmap_->set_input(key, 5, s.manual_brake ? 32767 : 0); mixmap_->set_input(key, 0, speed_word(speed, 0x46B8507Au));
        mixmap_->set_input(key, 1, speed_word(speed, 0x4575C0A3u)); mixmap_->set_input(key, 7, speed_word(speed, 0x45137395u));
        mixmap_->set_input(key, 8, speed_word(speed, 0x44D2A51Eu));
        const float com_speed = std::sqrt(s.com_velocity[0] * s.com_velocity[0] + s.com_velocity[1] * s.com_velocity[1] + s.com_velocity[2] * s.com_velocity[2]);
        mixmap_->set_input(key, 14, speed_word(com_speed, 0x44D2A51Eu));
        mixmap_->set_input(key, 6, s.trick_active ? 32767 : 0); mixmap_->set_input(key, 9, s.local ? 0 : 32767);
        if (s.bail && !previous_bail_) bail_mixmap_frames_ = 110;
        previous_bail_ = s.bail;
        mixmap_->set_input(key, 3, 0); mixmap_->set_input(key, 11, bail_mixmap_frames_ ? 32767 : 0);
        bail_mixmap_frames_ = bail_mixmap_frames_ ? bail_mixmap_frames_ - 1 : 0;
        mixmap_->set_input(key, 12, s.soft_wheels ? 32767 : 0);
        mixmap_->set_input(key, 13, 0);
        const auto contacts = mixmap_keys::obj(1, 1, 0);
        mixmap_->set_input(contacts, 0, 0); mixmap_->set_input(contacts, 1, 0); mixmap_->set_input(contacts, 6, 0);
        const auto rail = mixmap_keys::obj(1, 3, 0);
        mixmap_->set_input(rail, 0, s.grinding ? 32767 : 0);
        mixmap_->set_input(rail, 1, previous_grinding_ && !s.grinding ? 32767 : 0);
        previous_grinding_ = s.grinding;
        mixmap_->set_input(mixmap_keys::obj(1, 9, 0), 0, s.local && s.on_foot ? 32767 : 0);
        write_objpos(mixmap_keys::ctl(1, 1, 0), pos_com_, s, s.com_position, s.com_velocity);
        write_objpos(mixmap_keys::ctl(1, 2, 0), pos_board_, s, s.board_position, s.board_velocity);
    }
    static std::int32_t spin_word(float value, float divisor, std::int32_t threshold) {
        const float scaled = std::abs(value) / divisor * 1000.f;
        const auto x = std::min<std::int32_t>(static_cast<std::int32_t>(std::trunc(std::clamp(scaled, 0.f, 2147483520.f))), 1000);
        return x < threshold ? 0 : x;
    }
    static std::int32_t time_scale_word(const AemsTrickFrame& s) {
        return std::clamp(static_cast<std::int32_t>(std::trunc(s.time_scale * 500.f)), 0, 1000);
    }
    void update_slew(const AemsTrickFrame& s) {
        if (!(s.dt > 0.f)) { slew_ = 0; return; }
        std::int32_t target = 0;
        if ((s.flags_96 & 0x2000u) != 0 || s.mode_1060 == 8) target = 1000;
        else if ((s.flags_96 & 0x8000u) != 0) target = 250;
        else if ((s.flags_96 & 0x4000u) != 0) target = 700;
        const auto down = static_cast<std::int32_t>(std::trunc(1000.f * s.dt));
        const auto up = static_cast<std::int32_t>(std::trunc(10000.f * s.dt));
        if (target < slew_) slew_ = slew_ - target > down ? slew_ - down : target;
        else if (target > slew_ && target - slew_ > up) slew_ += up;
        else slew_ = target;
    }
    bool offboard(const AemsTrickFrame& s) const { return !s.airborne && s.local && s.offboard_310; }
    void make_packet(const AemsTrickFrame& s, const Outputs& out, bool initial) {
        constexpr std::array<float, 3> divisor{3.f, 4.4f, 10.2f};
        constexpr std::array<std::int32_t, 3> threshold{297, 703, 603};
        const auto x = spin_word(s.deck_spin_xy[0], divisor[0], threshold[0]);
        const auto y = spin_word(s.deck_spin_xy[1], divisor[1], threshold[1]);
        const auto z = spin_word(s.deck_spin, divisor[2], threshold[2]);
        if (initial) {
            packet_.fill(0); packet_[1] = 32767; packet_[4] = 4096; packet_[5] = 25000;
            packet_[11] = std::clamp(flips_id_, 0, 40); packet_[17] = 27646; packet_[18] = 14848;
            packet_[19] = 6656; packet_[21] = 10000; packet_[23] = 0; packet_[24] = s.local ? 1 : 0;
            packet_[25] = s.local ? 1 : 0; packet_[27] = 6;
        } else {
            packet_[0] = std::clamp(out.level[1], 0, 32767); packet_[3] = std::clamp(out.raw, 0, 65536);
            packet_[1] = 32767; packet_[2] = 0; packet_[4] = std::clamp(out.pitch, 0, 8192);
            packet_[5] = std::clamp(out.level[3], 0, 25000); packet_[6] = 0;
            packet_[16] = s.global_224 ? 0 : 1; packet_[20] = std::clamp(out.level[8], 0, 32767);
            packet_[22] = std::clamp(out.level[7], 0, 32767); packet_[26] = std::clamp(out.level[6], 0, 32767);
        }
        packet_[7] = z; packet_[8] = y; packet_[9] = x; packet_[10] = time_scale_word(s);
        packet_[12] = initial ? 0 : slew_; packet_[16] = s.global_224 ? 0 : 1;
        if (initial) packet_[26] = s.local ? std::clamp(out.level[6], 0, 32767) : 0;
    }
    void process(const AemsTrickFrame& s, const Outputs& out) {
        if (!s.local) return;
        const bool off = offboard(s), go = s.airborne ? s.trick_active : off;
        if (!go || flips_posted_) return;
        flips_id_ = off ? 34 : s.audio_trick;
        if (flips_id_ == -1 || flips_id_ == 35 || flips_id_ == 36) return;
        if (!reported_flips_mixmap_) {
            reported_flips_mixmap_ = true;
            std::cout << "AEMS_FLIPS MIXMAP levels=";
            for (const auto level : out.level) std::cout << level << ',';
            std::cout << " raw=" << out.raw << " pitch=" << out.pitch << " cloth_pitch=" << out.cloth_pitch << '\n';
        }
        make_packet(s, out, true); patch_.post(packet_); flips_posted_ = patch_.active();
        if (flips_posted_) {
            ++posts_;
            std::cout << "AEMS_FLIPS post trick_id=" << flips_id_ << " secondary=" << s.audio_trick_2
                      << " spin=" << packet_[7] << "," << packet_[8] << "," << packet_[9]
                      << " time_scale=" << packet_[10] << " eq=" << packet_[27] << '\n';
        }
    }
    void update_packet(const AemsTrickFrame& s, const Outputs& out) {
        const bool off = offboard(s); const auto id = off ? 34 : s.audio_trick;
        if (!(s.airborne || off) || id != flips_id_) {
            if (flips_posted_) {
                std::cout << "AEMS_FLIPS EVENT peak=" << flips_event_peak_
                          << " flange_input_peak=" << voices_.flange_b_input_peak()
                          << " flange_return_peak=" << voices_.flange_b_peak() << '\n';
                flips_event_peak_ = 0.f;
                patch_.release(); flips_posted_ = false;
                reported_flips_pcm_ = false;
            }
            return;
        }
        if (!flips_posted_) return;
        make_packet(s, out, false); patch_.redeliver(packet_);
    }
    void render_block(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        AudioCapture::get().diagnostic_stem(&voices_, block.data(), block.size() / 2, 2, "aems_flip_primary");
        if (flips_posted_) {
            float peak = 0.f;
            for (const float sample : block) peak = std::max(peak, std::abs(sample));
            flips_event_peak_ = std::max(flips_event_peak_, peak);
            if (!reported_flips_pcm_ && voices_.active_voice_count() != 0) {
                reported_flips_pcm_ = true;
                const auto routes = voices_.debug_voice_routes();
                const auto flange_routes = voices_.debug_flange_routes();
                std::cout << "AEMS_FLIPS PCM active peak=" << peak << " voices=" << routes.size();
                for (const auto& route : routes)
                    std::cout << " [slot=" << route[0] << " master=" << route[1] << " dry=" << route[2]
                              << " fx=" << route[3] << " pitch=" << route[4] << ']';
                std::cout << " user_gain=" << voices_.debug_user_gain();
                for (const auto& route : flange_routes)
                    std::cout << " [flange_b=" << route[0] << " send=" << route[1] << ']';
                std::cout << '\n';
            }
        }
        if (++blocks_ % 6u == 0) {
            walk_patches();
        }
    }
    void render_cloth(float* bus, std::size_t frames) {
        std::lock_guard lock(mutex_);
        std::array<float, kAemsFlipBlockSamples> cloth{};
        cloth_voices_.render(cloth);
        AudioCapture::get().diagnostic_stem(&cloth_voices_, cloth.data(), cloth.size() / 2, 2, "aems_cloth");
        if (cloth_b_posted_ && !reported_cloth_b_pcm_) {
            float peak = 0.f;
            for (const float sample : cloth) peak = std::max(peak, std::abs(sample));
            if (peak > 0.f || reported_cloth_b_state_) {
                reported_cloth_b_pcm_ = true;
                const auto routes = cloth_voices_.debug_voice_routes();
                std::cout << "AEMS_CLOTH_B PCM active peak=" << peak << " voices=" << routes.size();
                for (const auto& route : routes)
                    std::cout << " [slot=" << route[0] << " master=" << route[1] << " dry=" << route[2]
                              << " fx=" << route[3] << " pitch=" << route[4] << ']';
                std::cout << '\n';
            }
        }
        for (std::size_t i = 0; i < std::min(frames, kAemsFlipBlockFrames); ++i) {
            bus[i * 6] += cloth[i * 2];
            bus[i * 6 + 1] += cloth[i * 2 + 1];
        }
    }
    void walk_patches() {
            patch_.walk(voices_);
            if (flips_posted_ && !reported_flips_state_) {
                reported_flips_state_ = true;
                const auto nodes = patch_.debug_players();
                std::cout << "AEMS_FLIPS players=" << nodes.size();
                for (std::size_t i = 0; i < nodes.size(); ++i)
                    std::cout << " [" << i << " control=" << nodes[i][0] << " select=" << nodes[i][1]
                              << " entries=" << nodes[i][2] << " voice=" << nodes[i][3] << " slot=" << nodes[i][4] << ']';
                std::cout << '\n';
            }
            try {
                emitter_utility_patch_.walk(cloth_voices_);
                common_startup_patch_.walk(cloth_voices_);
                cloth_utility_patch_.walk(cloth_voices_);
                cloth_a_patch_.walk(cloth_voices_);
                cloth_b_patch_.walk(cloth_voices_);
                const auto log_players = [](const char* name, const AemsFlipPatch& patch) {
                    const auto nodes = patch.debug_players();
                    const auto inputs = patch.debug_player_inputs();
                    const auto payload = patch.debug_payload();
                    std::cout << name << " player_nodes=" << nodes.size();
                    for (std::size_t i = 0; i < nodes.size(); ++i)
                        std::cout << " [" << i << " control=" << nodes[i][0] << " select=" << nodes[i][1]
                                  << " entries=" << nodes[i][2] << " voice=" << nodes[i][3] << " slot=" << nodes[i][4] << ']';
                    for (std::size_t i = 0; i < inputs.size(); ++i) {
                        std::cout << " inputs" << i << '=';
                        for (const auto& [id, value] : inputs[i]) std::cout << id << ':' << value << ',';
                    }
                    std::cout << " payload=";
                    for (const auto value : payload) std::cout << value << ',';
                    std::cout << '\n';
                };
                if (cloth_a_posted_ && !reported_cloth_a_state_) {
                    reported_cloth_a_state_ = true;
                    log_players("AEMS_CLOTH_A", cloth_a_patch_);
                }
                if (cloth_b_posted_ && !reported_cloth_b_state_) {
                    reported_cloth_b_state_ = true;
                    log_players("AEMS_CLOTH_B", cloth_b_patch_);
                }
            } catch (const std::exception& e) {
                std::cerr << "AEMS_CLOTH runtime failed: " << e.what() << '\n';
                throw;
            }
    }
    void update_cloth_start(const AemsTrickFrame& s, const Outputs& out) {
        // Retail posts cloth A as soon as the local scorable trick ID is set,
        // before takeoff, then keeps it updated through the airborne trick.
        if (s.audio_trick != -1 && !cloth_a_posted_) {
            cloth_a_packet_.fill(0);
            cloth_a_packet_[2] = 4096;
            cloth_a_packet_[4] = 25000;
            cloth_a_packet_[8] = 1;
            cloth_a_packet_[9] = std::clamp(s.audio_trick, 0, 40);
            cloth_a_patch_.post(cloth_a_packet_);
            cloth_a_posted_ = cloth_a_patch_.active();
            cloth_a_id_ = s.audio_trick;
            if (cloth_a_posted_) {
                ++posts_;
                std::cout << "AEMS_CLOTH_A post trick_id=" << cloth_a_packet_[9]
                          << " mix_level4=" << out.level[4] << " raw=" << out.raw
                          << " pitch5=" << out.cloth_pitch << '\n';
            }
        } else if (s.audio_trick != -1 && s.audio_trick != cloth_a_id_ && cloth_a_posted_) {
            // Retail releases the prior trick ID this frame and posts the new ID
            // on the following process call.
            cloth_a_patch_.release();
            cloth_a_posted_ = false;
            ++releases_;
        }
        if (cloth_a_posted_) {
            if (s.bail || (s.audio_trick == -1 && !s.airborne)) {
                cloth_a_patch_.release();
                cloth_a_posted_ = false;
                ++releases_;
            } else {
                cloth_a_packet_[0] = 32767;
                cloth_a_packet_[1] = std::clamp(out.raw, 0, 65535);
                cloth_a_packet_[2] = std::clamp(out.cloth_pitch, 0, 8192);
                cloth_a_packet_[4] = 25000;
                cloth_a_packet_[5] = cloth_a_packet_[6] = 0;
                cloth_a_packet_[7] = std::clamp(out.level[4], 0, 32767);
                cloth_a_patch_.redeliver(cloth_a_packet_);
            }
        }
        if (s.audio_trick == -1 && !s.airborne) cloth_a_id_ = -1;
    }
    void update_cloth_end(const AemsTrickFrame& s, const Outputs& out) {
        if (s.bail) {
            if (cloth_b_posted_) { cloth_b_patch_.release(); ++releases_; }
            cloth_b_posted_ = false;
            cloth_b_time_ = cloth_trick_time_ = 0.f;
            cloth_id_352_ = -1;
            previous_audio_trick_ = s.audio_trick;
            return;
        }
        if (s.audio_trick != -1) {
            cloth_trick_time_ += s.dt;
            cloth_id_352_ = s.audio_trick_2;
            cloth_b_time_ = std::max(0.f, cloth_b_time_ - s.dt);
            if (cloth_b_time_ == 0.f && cloth_b_posted_) {
                cloth_b_patch_.release();
                cloth_b_posted_ = false;
                ++releases_;
            }
        } else if (previous_audio_trick_ != -1) {
            if (cloth_b_posted_) { cloth_b_patch_.release(); ++releases_; }
            cloth_b_posted_ = false;
            cloth_b_time_ = cloth_trick_time_;
            cloth_trick_time_ = 0.f;
            if (cloth_id_352_ >= 0) {
                cloth_b_packet_.fill(0);
                cloth_b_packet_[2] = 4096;
                cloth_b_packet_[4] = 25000;
                cloth_b_packet_[8] = 1;
                cloth_b_packet_[9] = std::clamp(cloth_id_352_, 0, 40);
                cloth_b_patch_.post(cloth_b_packet_);
                cloth_b_posted_ = cloth_b_patch_.active();
                if (cloth_b_posted_) ++posts_;
                std::cout << "AEMS_CLOTH_B post trick_id=" << cloth_b_packet_[9]
                          << " hold=" << cloth_b_time_ << '\n';
            }
            cloth_id_352_ = -1;
        } else if (cloth_b_time_ > 0.f) {
            cloth_b_time_ = std::max(0.f, cloth_b_time_ - s.dt);
            if (cloth_b_time_ == 0.f && cloth_b_posted_) {
                cloth_b_patch_.release();
                cloth_b_posted_ = false;
                ++releases_;
            }
        }
        if (cloth_b_posted_) {
            cloth_b_packet_[0] = 32767;
            cloth_b_packet_[1] = std::clamp(out.raw, 0, 65535);
            cloth_b_packet_[2] = std::clamp(out.cloth_pitch, 0, 8192);
            cloth_b_packet_[4] = 25000;
            cloth_b_packet_[5] = cloth_b_packet_[6] = 0;
            cloth_b_packet_[7] = std::clamp(out.level[4], 0, 32767);
            cloth_b_patch_.redeliver(cloth_b_packet_);
        }
        previous_audio_trick_ = s.audio_trick;
    }
public:
    static std::shared_ptr<std::unordered_map<std::uint64_t, std::int32_t>> load_global_defaults(
        const std::filesystem::path& audiofiles) {
        return load_audio_global_defaults(audiofiles);
    }
    AemsFlipAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& mixmap_path,
                  const std::filesystem::path& decoded, const std::filesystem::path& cloth_decoded, float gain)
        : bank_([&] {
              skate3::assets::BigArchive archive(audiofiles); const auto* entry = archive.find("data/audio/Sk8_Air_Flip_Tricks.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no Sk8_Air_Flip_Tricks.abk");
              return archive.read(*entry);
          }()),
          samples_(load_aems_flip_samples(bank_, decoded)), voices_(samples_, gain), patch_(bank_),
          cloth_bank_([&] {
              skate3::assets::BigArchive archive(audiofiles); const auto* entry = archive.find("data/audio/Foley_Cloth.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no Foley_Cloth.abk");
              return archive.read(*entry);
          }()), cloth_samples_(load_aems_flip_samples(cloth_bank_, cloth_decoded, 0)),
          cloth_voices_(cloth_samples_, gain), cloth_globals_(load_audio_global_defaults(audiofiles)),
          cloth_functions_(std::make_shared<AemsFunctionBus>()),
          emitter_utility_bank_([&] {
              skate3::assets::BigArchive archive(audiofiles); const auto* entry = archive.find("data/audio/emitter_utility.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no emitter_utility.abk");
              return archive.read(*entry);
          }()),
          common_bank_([&] {
              skate3::assets::BigArchive archive(audiofiles); const auto* entry = archive.find("data/audio/Common.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no Common.abk");
              return archive.read(*entry);
          }()),
          emitter_utility_patch_(emitter_utility_bank_, "c_emitter_utility", 0, 0, cloth_globals_, cloth_functions_),
          common_startup_patch_(common_bank_, "Start_up_Play_ctl", 0, 0, cloth_globals_, cloth_functions_),
          cloth_a_patch_(cloth_bank_, "cloth_trick", 0, 0, cloth_globals_, cloth_functions_),
          cloth_b_patch_(cloth_bank_, "cloth_trick", 0, 0, cloth_globals_, cloth_functions_),
          cloth_utility_patch_(cloth_bank_, "c_foley_utility", 0, 0, cloth_globals_, cloth_functions_), master_gain_(std::clamp(gain, 0.f, 1.f)) {
        if (patch_.use_engine(audiofiles, "data/audio/Sk8_Air_Flip_Tricks.abk")) { // the TU3 engine plays these classes
            emitter_utility_patch_.use_engine(audiofiles, "data/audio/emitter_utility.abk");
            common_startup_patch_.use_engine(audiofiles, "data/audio/Common.abk");
            cloth_a_patch_.use_engine(audiofiles, "data/audio/Foley_Cloth.abk");
            cloth_b_patch_.use_engine(audiofiles, "data/audio/Foley_Cloth.abk");
            cloth_utility_patch_.use_engine(audiofiles, "data/audio/Foley_Cloth.abk");
        }
        std::array<std::int32_t, 28> utility_packet{};
        emitter_utility_patch_.post(utility_packet);
        common_startup_patch_.post(utility_packet);
        cloth_utility_patch_.post(utility_packet);
        skate3::io::ifstream file(mixmap_path, std::ios::binary);
        if (!file) throw std::runtime_error("Missing MixMapSK8.mxb for trick audio: " + mixmap_path.string());
        std::vector<std::uint8_t> bytes = skate3::io::read_rest(file);
        mixmap_ = std::make_unique<MixMapRuntime>(MixMapRuntime::from_bytes(bytes));
        for (std::size_t i = 1; i <= 4; ++i) mixmap_->set_input(mixmap_keys::master, i, 32767);
        for (const auto id : {1u, 2u, 5u}) mixmap_->set_input(mixmap_keys::obj(0, 1, 0), id, 32767);
        mixmap_->set_input(mixmap_keys::obj(0, 5, 0), 5, 32767);
        for (int i = 0; i < 5; ++i) mixmap_->tick(1.f / 60.f);
        const auto db_shared = skate3::assets::shared_attrib_database(audiofiles.parent_path().parent_path()/"big/db.big"); const auto& db = *db_shared;
        const auto* preset=db.find_collection(0x4CDD7CDC1A955D5Cull,0xDFDFFAD67CCBA322ull);
        constexpr std::array<std::uint64_t,9> fields{0xDE9BF5C10AB2C866ull,0x113F78E17495296Full,0x3C0376079AD9A56Cull,
            0x7D3294EC1C443CBDull,0xCD44B25FAD9E48D9ull,0xEDEE41D561FA8CE5ull,0x9C890EC62D3BC5C6ull,
            0xD10D7F661896AC30ull,0x9024FC56E2314F9Full};
        std::array<float,9> flange_preset{};
        for(std::size_t i=0;i<fields.size();++i){
            if(!collision_asset_detail::value(db,preset,fields[i]))throw std::runtime_error("db.big: missing retail FlangeSub B preset field");
            flange_preset[i]=collision_asset_detail::real(db,preset,fields[i]);
        }
        voices_.enable_flange_b(flange_preset);
        cloth_eq0_ = SharedEqBus0::acquire(audiofiles.parent_path().parent_path()/"big/db.big");
        cloth_voices_.set_eq0(cloth_eq0_);
        cloth_producer_ = cloth_eq0_->register_producer([this](float* bus, std::size_t frames) { render_cloth(bus, frames); });
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render_block(block); });
    }
    ~AemsFlipAudio() {
        output_.reset();
        cloth_producer_ = {};
    }
    AemsFlipAudio(const AemsFlipAudio&) = delete;
    AemsFlipAudio& operator=(const AemsFlipAudio&) = delete;
    void update(const AemsTrickFrame& input) {
        std::lock_guard lock(mutex_);
        AemsTrickFrame s = input;
        s.dt = std::isfinite(s.dt) && s.dt > 0.f ? s.dt : 1.f / 60.f;
        if (s.trick_active != last_debug_trick_active_ || s.audio_trick != last_debug_primary_ ||
            s.audio_trick_2 != last_debug_secondary_ || s.scorable_name != last_debug_scorable_name_) {
            std::cout << "AEMS_TRICK_INPUT active=" << s.trick_active << " airborne=" << s.airborne
                      << " name=" << s.scorable_name << " primary=" << s.audio_trick
                      << " secondary=" << s.audio_trick_2 << '\n';
            last_debug_trick_active_ = s.trick_active;
            last_debug_primary_ = s.audio_trick;
            last_debug_secondary_ = s.audio_trick_2;
            last_debug_scorable_name_ = s.scorable_name;
        }
        if (shared_levels_) {
            const auto v = shared_levels_();
            for (std::size_t i = 0; i < shared_out_.level.size(); ++i) shared_out_.level[i] = v[i];
            shared_out_.raw = v[9]; shared_out_.pitch = v[10]; shared_out_.cloth_pitch = v[11];
            process(s, outputs());
            update_slew(s);
            const auto flange = shared_flange_ ? shared_flange_() : std::array<std::int32_t, 2>{};
            voices_.set_flange_b_levels(flange[0], flange[1]);
        } else {
            write_mixmap(s);
            process(s, outputs());
            update_slew(s);
            mixmap_->tick(s.dt);
            voices_.set_flange_b_levels(mixmap_->level(mixmap_keys::obj(0,5),2),mixmap_->level(mixmap_keys::obj(0,5),3));
        }
        update_packet(s, outputs());
        update_cloth_start(s, outputs());
        update_cloth_end(s, outputs());
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(master_gain_ * user_gain_);
        cloth_voices_.set_user_gain(master_gain_ * user_gain_);
    }
    // Read the game's MixMap instead of the private copy (see shared_levels_). The functions run inside update().
    void use_shared_mixer(std::function<std::array<std::int32_t, 12>()> levels, std::function<std::array<std::int32_t, 2>()> flange) {
        std::lock_guard lock(mutex_);
        shared_levels_ = std::move(levels);
        shared_flange_ = std::move(flange);
    }
    std::uint32_t posts() const { return posts_; }
    bool output_failed() const { return output_ && output_->failed(); }
    float master_gain() const { return master_gain_; }
};

// Retail GRINDS.abk Class_grind held patch. The rail MixMap writer lives with
// BoardRollingAudio so all player audio shares one authoritative physics tick.
class AemsGrindAudio {
    CollisionAudioTuning tuning_;
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch patch_;
    AemsFlipPatch companion_;
    std::array<std::array<std::int32_t, 28>, 2> packets_{};
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f};
    bool posted_{};
    bool companion_posted_{};
    std::int32_t family_{-1}, surface_{-1}, layer_{};
    std::uint64_t blocks_{}, posts_{}, releases_{};
    bool reported_pcm_{};
    std::array<std::int32_t, 28> packet(std::int32_t layer, std::int32_t surface, float speed,
                                        const RailGrindMixUpdate& mix) const {
        std::array<std::int32_t, 28> p{};
        const auto& tuning = tuning_.grind_surfaces[static_cast<std::size_t>(surface)];
        const float scaled = ((std::max(0.f, speed) - 0.5f) / std::max(0.001f, tuning_.grind_speed_divisor)) * 3.6f;
        const auto speed_word = static_cast<std::int32_t>(std::trunc(std::clamp(scaled, 0.f, 0.9f) * 10000.f));
        p[1] = 32767; p[5] = 25000; p[7] = std::min(speed_word, 9000);
        p[8] = 1024; p[9] = surface; p[10] = layer;
        p[11] = static_cast<std::int32_t>(std::trunc(std::clamp(tuning.v[static_cast<std::size_t>(layer)] * 32767.f,
                                                                0.f, 2147483520.f)));
        p[12] = 0; p[13] = 1; p[14] = 1; p[15] = std::clamp(mix.level6, 0, 32767); p[16] = 5;
        return p;
    }
    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        if (++blocks_ % 6u == 0u) { patch_.walk(voices_); companion_.walk(voices_); }
        if (!reported_pcm_) {
            float peak = 0.f;
            for (float sample : block) peak = std::max(peak, std::abs(sample));
            if (peak > 0.f) {
                reported_pcm_ = true;
                std::cout << "AEMS_GRIND PCM active peak=" << peak << '\n';
            }
        }
    }
public:
    AemsGrindAudio(const std::filesystem::path& db_big, const std::filesystem::path& audiofiles,
                   const std::filesystem::path& decoded, float gain)
        : tuning_(load_collision_audio_tuning(db_big)), bank_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/GRINDS.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no GRINDS.abk");
              return archive.read(*entry);
          }()), samples_(load_aems_flip_samples(bank_, decoded, 0)),
          voices_(samples_, gain), patch_(bank_, "Class_grind", 0), companion_(bank_, "Class_grind", 0),
          base_gain_(std::clamp(gain, 0.f, 1.f)) {
        if (samples_.size() != 123) throw std::runtime_error("GRINDS.abk S10A layout changed (expected 123 slots)");
        if (patch_.use_engine(audiofiles, "data/audio/GRINDS.abk")) companion_.use_engine(audiofiles, "data/audio/GRINDS.abk");
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(base_gain_ * user_gain_);
    }
    void update(bool grinding, std::int32_t family, std::int32_t surface, float speed,
                const RailGrindMixUpdate& mix) {
        std::lock_guard lock(mutex_);
        const auto layer = family == 1 || family == 2 || family == 4 ? 0 : family == 5 ? 3 : 2;
        if (grinding && surface >= 0 && surface < 14 && surface != 14) {
            const bool family_changed = posted_ && family_ != family;
            if (family_changed) {
                patch_.release(); posted_ = false;
                if (companion_posted_) { companion_.release(); companion_posted_ = false; }
            }
            if (!posted_) {
                surface_ = surface; family_ = family; layer_ = layer;
                packets_[0] = packet(layer, surface, speed, mix);
                patch_.post(packets_[0]); posted_ = patch_.active();
                if (posted_) ++posts_;
                if (posted_ && family == 0) {
                    packets_[1] = packet(1, surface, speed, mix);
                    companion_.post(packets_[1]); companion_posted_ = companion_.active();
                    if (companion_posted_) ++posts_;
                }
            }
            if (posted_) {
                const auto update_packet = [&](std::array<std::int32_t, 28>& p, std::int32_t active_layer) {
                    p[0] = 32767;
                    const float factor = tuning_.grind_surfaces[static_cast<std::size_t>(surface_)].f[static_cast<std::size_t>(active_layer)];
                    p[1] = std::clamp(static_cast<std::int32_t>(std::trunc(static_cast<float>(mix.level) * factor)), 0, 32767);
                    p[2] = std::clamp(mix.level5, 0, 32767); p[3] = std::clamp(mix.raw, 0, 65535);
                    p[4] = std::clamp(mix.pitch, 0, 8192); p[5] = std::clamp(mix.filter3, 0, 25000);
                    p[6] = std::clamp(mix.filter4, 0, 25000);
                    const float scaled = ((std::max(0.f, speed) - 0.5f) / std::max(0.001f, tuning_.grind_speed_divisor)) * 3.6f;
                    p[7] = std::min(static_cast<std::int32_t>(std::trunc(std::clamp(scaled, 0.f, 0.9f) * 10000.f)), 9000);
                    p[10] = active_layer;
                };
                update_packet(packets_[0], layer_); patch_.redeliver(packets_[0]);
                if (companion_posted_) { update_packet(packets_[1], 1); companion_.redeliver(packets_[1]); }
            }
        } else if (posted_) {
            patch_.release(); posted_ = false; ++releases_;
            if (companion_posted_) { companion_.release(); companion_posted_ = false; ++releases_; }
            family_ = surface_ = -1;
        }
    }
    bool output_failed() const { return output_ && output_->failed(); }
    std::uint64_t posts() const { return posts_; }
    std::uint64_t releases() const { return releases_; }
};

// Retail Class_foot_drag held packet, driven by braking and the Contacts
// MixMap outputs. This stays separate from continuous rolling and wheel skid.
class AemsFootDragAudio {
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch patch_;
    std::array<std::int32_t, 28> packet_{};
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f};
    bool posted_{}, reported_pcm_{};
    std::uint32_t blocks_{};
    std::uint64_t posts_{}, releases_{};

    static std::int32_t speed_word(float speed) {
        const float scaled = ((std::max(0.f, speed) - 0.5f) / 50.f) * 3.6f;
        return static_cast<std::int32_t>(std::trunc(std::clamp(scaled, 0.f, 1.f) * 10000.f));
    }
    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        if (++blocks_ % 6u == 0u) {
            try { patch_.walk(voices_); }
            catch (const std::exception& e) { std::cerr << "AEMS_FOOT_DRAG runtime failed: " << e.what() << '\n'; throw; }
        }
        if (!reported_pcm_) {
            float peak = 0.f;
            for (const float sample : block) peak = std::max(peak, std::abs(sample));
            if (peak > 0.f) {
                reported_pcm_ = true;
                std::cout << "AEMS_FOOT_DRAG PCM active peak=" << peak << '\n';
            }
        }
    }
    static std::array<std::int32_t, 28> initial_packet(float speed, std::int32_t surface, bool manual) {
        std::array<std::int32_t, 28> p{};
        p[1] = 32767; p[5] = 25000; p[7] = speed_word(speed); p[8] = std::clamp(surface, 0, 10);
        p[9] = 4000; p[10] = 4500; p[11] = 4000; p[12] = 22500; p[13] = manual ? 1 : 0; p[14] = 7;
        return p;
    }
public:
    AemsFootDragAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& decoded, float gain)
        : bank_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/FOOT_DRAG.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no FOOT_DRAG.abk");
              return archive.read(*entry);
          }()), samples_(load_aems_flip_samples(bank_, decoded, 0)), voices_(samples_, gain),
          patch_(bank_, "Class_foot_drag", 0), base_gain_(std::clamp(gain, 0.f, 1.f)) {
        if (samples_.size() != 168) throw std::runtime_error("FOOT_DRAG.abk S10A layout changed (expected 168 slots)");
        patch_.use_engine(audiofiles, "data/audio/FOOT_DRAG.abk");
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(base_gain_ * user_gain_);
    }
    void update(bool braking, bool manual_braking, float speed, std::int32_t surface,
                const FootDragMixUpdate& mix) {
        std::lock_guard lock(mutex_);
        if (!braking && !manual_braking) {
            if (posted_) { patch_.release(); posted_ = false; ++releases_; }
            return;
        }
        if (!posted_) {
            packet_ = initial_packet(speed, surface, manual_braking && !braking);
            patch_.post(packet_); posted_ = patch_.active();
            if (posted_) ++posts_;
        }
        if (!posted_) return;
        packet_[0] = 32767;
        packet_[1] = std::clamp(braking ? mix.brake_level : mix.manual_level, 0, 32767);
        packet_[2] = std::clamp(mix.level18, 0, 32767);
        packet_[3] = std::clamp(mix.raw, 0, 65536);
        packet_[4] = std::clamp(mix.pitch, 0, 8192);
        packet_[5] = std::clamp(mix.filter16, 0, 25000);
        packet_[6] = std::clamp(mix.filter17, 0, 25000);
        packet_[7] = speed_word(speed);
        packet_[8] = std::clamp(surface, 0, 10);
        packet_[13] = manual_braking && !braking ? 1 : 0;
        patch_.redeliver(packet_);
    }
    bool output_failed() const { return output_ && output_->failed(); }
    bool pcm_active() const { std::lock_guard lock(mutex_); return reported_pcm_; }
    std::vector<std::array<std::int32_t, 5>> debug_players() const {
        std::lock_guard lock(mutex_);
        return patch_.debug_players();
    }
    std::size_t active_voice_count() const {
        std::lock_guard lock(mutex_);
        return voices_.active_voice_count();
    }
    std::uint64_t posts() const { return posts_; }
    std::uint64_t releases() const { return releases_; }
};

struct AemsSqueakFrame {
    float speed{}, deck_tilt{}, deck_spin{};
    std::uint32_t wheel_count{};
    std::array<bool, 2> feet_in_deck_box{};
};

// Retail Class_Squeaks held packet. The filtered steering tilt, foot/deck
// interaction, and solved wheel contacts gate this separately from wheel skid.
class AemsSqueaksAudio {
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch patch_;
    std::array<std::int32_t, 28> packet_{};
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f};
    bool posted_{}, sign_{}, reported_pcm_{};
    std::uint32_t blocks_{};
    std::uint64_t posts_{}, releases_{};

    static std::int32_t speed_word(float speed) {
        return static_cast<std::int32_t>(std::trunc(std::clamp(speed * 0.08f, 0.f, 1.f) * 1000.f));
    }
    static std::int32_t spin_word(float spin) {
        const auto value = static_cast<std::int32_t>(std::trunc(std::abs(spin) / 1.5f * 1000.f));
        return value < 50 ? 0 : std::clamp(value, 0, 1000);
    }
    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        if (++blocks_ % 6u == 0u) {
            try { patch_.walk(voices_); }
            catch (const std::exception& e) { std::cerr << "AEMS_SQUEAKS runtime failed: " << e.what() << '\n'; throw; }
        }
        if (!reported_pcm_) {
            float peak = 0.f;
            for (const float sample : block) peak = std::max(peak, std::abs(sample));
            if (peak > 0.f) {
                reported_pcm_ = true;
                std::cout << "AEMS_SQUEAKS PCM active peak=" << peak << '\n';
            }
        }
    }
public:
    AemsSqueaksAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& decoded, float gain)
        : bank_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/Brd_Squeaks.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no Brd_Squeaks.abk");
              return archive.read(*entry);
          }()), samples_(load_aems_flip_samples(bank_, decoded, 0)), voices_(samples_, gain),
          patch_(bank_, "Class_Squeaks", 0), base_gain_(std::clamp(gain, 0.f, 1.f)) {
        if (samples_.size() != 18) throw std::runtime_error("Brd_Squeaks.abk S10A layout changed (expected 18 slots)");
        patch_.use_engine(audiofiles, "data/audio/Brd_Squeaks.abk");
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(base_gain_ * user_gain_);
    }
    void update(const AemsSqueakFrame& s, const SqueakMixUpdate& mix) {
        std::lock_guard lock(mutex_);
        if (!(s.feet_in_deck_box[0] && s.feet_in_deck_box[1] && s.wheel_count > 1)) {
            if (posted_) { patch_.release(); posted_ = false; ++releases_; }
            return;
        }
        const auto tilt = static_cast<std::int32_t>(std::trunc(std::abs(s.deck_tilt) * 114.59155f));
        if (tilt < 15) return;
        const bool sign = s.deck_tilt >= 0.f;
        if (sign != sign_ && posted_) { patch_.release(); posted_ = false; ++releases_; }
        sign_ = sign;
        if (!posted_) {
            packet_.fill(0);
            packet_[1] = 32767; packet_[4] = 4096; packet_[5] = 25000;
            packet_[7] = speed_word(s.speed); packet_[8] = 15; packet_[9] = spin_word(s.deck_spin);
            patch_.post(packet_); posted_ = patch_.active();
            if (posted_) ++posts_;
        }
        if (!posted_) return;
        packet_[0] = 32767; packet_[1] = std::clamp(mix.level, 0, 32767); packet_[2] = 0;
        packet_[3] = std::clamp(mix.raw, 0, 65536); packet_[4] = std::clamp(mix.pitch, 0, 8192);
        packet_[5] = std::clamp(mix.filter11, 0, 25000); packet_[6] = std::clamp(mix.filter12, 0, 25000);
        packet_[7] = speed_word(s.speed); packet_[9] = spin_word(s.deck_spin); packet_[10] = 0;
        patch_.redeliver(packet_);
    }
    bool output_failed() const { return output_ && output_->failed(); }
    bool pcm_active() const { std::lock_guard lock(mutex_); return reported_pcm_; }
    std::uint64_t posts() const { return posts_; }
    std::uint64_t releases() const { return releases_; }
};

struct AemsSkidFrame {
    float speed{}, slip{};
    std::int32_t surface{}, audio_trick{-1};
    bool soft_wheels{}, local{true}, grinding{}, grind_family4{}, on_foot{}, offboard_308{}, revert{};
};

// Retail Class_wheels_skid held packet with its revert decay and retail
// AudioState slip predicate. Grinding and on-foot paths remain explicit inputs.
class AemsSkidAudio {
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch patch_;
    std::array<std::int32_t, 28> packet_{};
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f};
    bool posted_{}, reported_pcm_{};
    std::int32_t revert_counter_{};
    std::uint32_t blocks_{};
    std::uint64_t posts_{}, releases_{};

    static std::int32_t speed_word(float speed) {
        return static_cast<std::int32_t>(std::trunc(std::clamp(speed * 0.0714285746f, 0.f, 1.f) * 10000.f));
    }
    static bool predicate(const AemsSkidFrame& s, std::int32_t counter) {
        if (s.slip > 0.f) {
            if (s.grinding) return s.grind_family4;
            if (s.on_foot && s.offboard_308) return false;
            return s.audio_trick == -1 || s.audio_trick == 35;
        }
        return s.revert || counter > 0;
    }
    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        if (++blocks_ % 6u == 0u) {
            try { patch_.walk(voices_); }
            catch (const std::exception& e) { std::cerr << "AEMS_WHEEL_SKID runtime failed: " << e.what() << '\n'; throw; }
        }
        if (!reported_pcm_) {
            float peak = 0.f;
            for (const float sample : block) peak = std::max(peak, std::abs(sample));
            if (peak > 0.f) {
                reported_pcm_ = true;
                std::cout << "AEMS_WHEEL_SKID PCM active peak=" << peak << '\n';
            }
        }
    }
public:
    AemsSkidAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& decoded, float gain)
        : bank_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/WHEEL_SKID_BANK.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no WHEEL_SKID_BANK.abk");
              return archive.read(*entry);
          }()), samples_(load_aems_flip_samples(bank_, decoded, 0)), voices_(samples_, gain),
          patch_(bank_, "Class_wheels_skid", 0), base_gain_(std::clamp(gain, 0.f, 1.f)) {
        if (samples_.size() != 96) throw std::runtime_error("WHEEL_SKID_BANK.abk S10A layout changed (expected 96 slots)");
        patch_.use_engine(audiofiles, "data/audio/WHEEL_SKID_BANK.abk");
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(base_gain_ * user_gain_);
    }
    void update(const AemsSkidFrame& s, const SkidMixUpdate& mix) {
        std::lock_guard lock(mutex_);
        if (!predicate(s, revert_counter_)) {
            if (posted_) { patch_.release(); posted_ = false; ++releases_; }
            return;
        }
        if (!posted_) {
            packet_.fill(0);
            packet_[1] = 32767; packet_[5] = 25000; packet_[7] = speed_word(s.speed);
            packet_[8] = s.soft_wheels ? 1 : 0; packet_[9] = std::clamp(s.surface, 0, 4);
            packet_[10] = static_cast<std::int32_t>(std::trunc(std::clamp(s.slip * 90.f, 0.f, 90.f)));
            packet_[11] = 23000; packet_[12] = 32767; packet_[14] = s.local ? 1 : 0;
            packet_[15] = s.local ? 1 : 0; packet_[16] = s.local ? std::clamp(mix.level20, 0, 32767) : 0; packet_[17] = 5;
            patch_.post(packet_); posted_ = patch_.active();
            if (posted_) ++posts_;
        }
        if (!posted_) return;
        if (s.revert) revert_counter_ = std::min(revert_counter_ + 5, 45);
        else if (revert_counter_ > 0) revert_counter_ = std::max(revert_counter_ - 15, 0);
        packet_[0] = 32767; packet_[1] = std::clamp(mix.level4, 0, 32767);
        packet_[2] = std::clamp(mix.level13, 0, 32767); packet_[3] = std::clamp(mix.raw, 0, 65536);
        packet_[4] = std::clamp(mix.pitch, 0, 8192); packet_[5] = std::clamp(mix.filter11, 0, 25000);
        packet_[6] = std::clamp(mix.filter12, 0, 25000); packet_[7] = speed_word(s.speed);
        packet_[9] = std::clamp(s.surface, 0, 4);
        packet_[10] = std::clamp(revert_counter_ + static_cast<std::int32_t>(std::trunc(s.slip * 90.f)), 0, 90);
        packet_[16] = s.local ? std::clamp(mix.level20, 0, 32767) : 0;
        patch_.redeliver(packet_);
    }
    bool output_failed() const { return output_ && output_->failed(); }
    bool pcm_active() const { std::lock_guard lock(mutex_); return reported_pcm_; }
    std::uint64_t posts() const { return posts_; }
    std::uint64_t releases() const { return releases_; }
};

// Runs the four retail Class_rolling exports that receive each board rolling
// packet. Every bank has its own S10A set and two independent truck instances.
class AemsRollingAudio {
    static constexpr std::array<const char*, 4> kBanks{
        "PatchBank_Rolling_Surfaces", "PatchBank_SpiderCracks", "PatchBank_Objects", "PatchBank_RocksBounce"};
    struct Bank {
        std::vector<std::uint8_t> bytes;
        std::vector<AemsTrickPcm> samples;
        std::unique_ptr<AemsFlipVoiceMixer> voices;
        std::vector<std::array<std::unique_ptr<AemsFlipPatch>, 5>> patches; // trucks 0 / 1, held layers 0 / 3, layer 5
    };
    std::array<Bank, kBanks.size()> banks_;
    std::vector<AemsFlipPatch*> engine_mute_; // engine mode: patches that must not post (bank 1..3, module > 0)
    bool muted(const AemsFlipPatch& p) const { return std::find(engine_mute_.begin(), engine_mute_.end(), &p) != engine_mute_.end(); }
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f};
    std::uint32_t blocks_{};
    std::uint64_t posts_{};
    std::array<std::int32_t, 2> reported_surface_{{-2, -2}};
    bool reported_output_{};
    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        for (auto& bank : banks_) {
            std::array<float, kAemsFlipBlockSamples> part{};
            bank.voices->render(part);
            for (std::size_t i = 0; i < block.size(); ++i) block[i] += part[i];
        }
        if (++blocks_ % 6u == 0) {
            try {
                for (auto& bank : banks_)
                    for (auto& module : bank.patches)
                        for (auto& patch : module) patch->walk(*bank.voices);
            } catch (const std::exception& e) {
                std::cerr << "AEMS_ROLLING runtime failed: " << e.what() << '\n';
                throw;
            }
        }
        if (!reported_output_) {
            float peak = 0.f;
            for (const float sample : block) peak = std::max(peak, std::abs(sample));
            if (peak > 0.f) {
                reported_output_ = true;
                std::cout << "AEMS_ROLLING PCM active peak=" << peak << '\n';
            }
        }
    }
public:
    // `root`: the prepared folder of the old renderer (a copy of each bank beside its decoded samples). On the audio engine
    // the banks are read from `audiofiles` (the retail audiofiles.big) and `root` is not opened.
    explicit AemsRollingAudio(const std::filesystem::path& root, const std::filesystem::path& audiofiles, float gain)
        : base_gain_(std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f)) {
        const bool engine = skate3::viewer::audio::rwac::AudioEngine::enabled();
        std::unique_ptr<skate3::assets::BigArchive> archive;
        if (engine) archive = std::make_unique<skate3::assets::BigArchive>(audiofiles);
        for (std::size_t i = 0; i < banks_.size(); ++i) {
            auto& bank = banks_[i];
            const auto dir = root / kBanks[i];
            if (engine) {
                const auto member = std::string("data/audio/") + kBanks[i] + ".abk";
                const auto* entry = archive->find(member);
                if (!entry) throw std::runtime_error("audiofiles.big has no " + member);
                bank.bytes = archive->read(*entry);
            } else {
                skate3::io::ifstream f(dir / "bank.abk", std::ios::binary);
                if (!f) throw std::runtime_error("Missing rolling AEMS bank " + (dir / "bank.abk").string());
                bank.bytes = skate3::io::read_rest(f);
            }
            bank.samples = load_aems_flip_samples(bank.bytes, dir, 0);
            bank.voices = std::make_unique<AemsFlipVoiceMixer>(bank.samples, base_gain_);
            const auto modules = AemsFlipPatch::class_module_count(bank.bytes, "Class_rolling");
            if (modules == 0) throw std::runtime_error("Rolling AEMS bank has no Class_rolling modules: " + dir.string());
            bank.patches.resize(modules);
            for (std::size_t module = 0; module < modules; ++module)
                for (auto& patch : bank.patches[module])
                    patch = std::make_unique<AemsFlipPatch>(bank.bytes, "Class_rolling", 0, module);
            // Engine: load the retail bank; one Csis Class_rolling object per truck / layer starts the module in all four
            // banks (TU3), so only bank 0 module 0 posts.
            for (std::size_t module = 0; module < modules; ++module)
                for (auto& patch : bank.patches[module])
                    if (patch->use_engine(audiofiles, std::string("data/audio/") + kBanks[i] + ".abk") && (i != 0 || module != 0)) engine_mute_.push_back(patch.get());
        }
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
    }
    AemsRollingAudio(const AemsRollingAudio&) = delete;
    AemsRollingAudio& operator=(const AemsRollingAudio&) = delete;
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        for (auto& bank : banks_) bank.voices->set_user_gain(base_gain_ * user_gain_);
    }
    void update(const std::array<ClassRollingPatchUpdate, 2>& states) {
        std::lock_guard lock(mutex_);
        for (unsigned truck = 0; truck < 2; ++truck) {
            if (states[truck].active && reported_surface_[truck] != states[truck].surface) {
                reported_surface_[truck] = states[truck].surface;
                std::cout << "AEMS_ROLLING surface=" << states[truck].surface << " selector=" << states[truck].selector
                          << " truck=" << truck << " mix=" << states[truck].words[1]
                          << " level=" << states[truck].words[11] << " speed=" << states[truck].words[3] << '\n';
            }
            std::array<std::int32_t, 28> payload{};
            if (states[truck].active)
                std::copy(states[truck].words.begin(), states[truck].words.end(), payload.begin());
            for (auto& bank : banks_) {
              for (auto& module : bank.patches) {
                auto& patch = *module[truck];
                if (muted(patch)) continue;
                if (states[truck].active) {
                    if (!patch.active()) { patch.post(payload); if (patch.active()) ++posts_; }
                    else patch.redeliver(payload);
                } else if (patch.active()) {
                    // Class_rolling reads its 12-word state and retires its own
                    // Player nodes when contact/manual control clears.
                    patch.redeliver(payload);
                }
              }
            }
        }
    }
    // The held layers 0 / 3 (posted once, never released) and layer 5 (released when it goes inactive).
    void update_layers(const std::array<ClassRollingPatchUpdate, 3>& layers) {
        std::lock_guard lock(mutex_);
        for (std::size_t i = 0; i < layers.size(); ++i) {
            std::array<std::int32_t, 28> payload{};
            std::copy(layers[i].words.begin(), layers[i].words.end(), payload.begin());
            for (auto& bank : banks_)
                for (auto& module : bank.patches) {
                    auto& patch = *module[2 + i];
                    if (muted(patch)) continue;
                    if (layers[i].active) {
                        if (!patch.active()) { patch.post(payload); if (patch.active()) ++posts_; }
                        else patch.redeliver(payload);
                    } else if (patch.active()) patch.release();
                }
            if (layers[i].active != layer_reported_[i]) {
                layer_reported_[i] = layers[i].active;
                std::cout << "AEMS_ROLLING layer " << layers[i].selector << (layers[i].active ? " on" : " off") << " surface=" << layers[i].surface
                          << " level=" << layers[i].words[11] << " speed=" << layers[i].words[3] << '\n';
            }
        }
    }
    std::uint64_t posts() const { return posts_; }
    bool output_failed() const { return output_ && output_->failed(); }
private:
    std::array<bool, 3> layer_reported_{};
};

} // namespace skate3::viewer::audio



