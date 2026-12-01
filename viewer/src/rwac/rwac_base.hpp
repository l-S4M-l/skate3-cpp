// RenderWare Audio Core (`rw::audio::core`, map library `rwaudiocore`): voices made of plug-in chains, a
// command buffer, timers, and a mixer producing 256-sample frames of 6 channels at 48 kHz.
// C++ port of skate2-audio `rwac/{mod,voice,plugin}.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt). TU3 plays every sound through this
// engine; the port's sound objects drive it the way TU3's SFX objects do.
#pragma once

#include "rwac_math.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace skate3::viewer::audio::rwac {

// Samples in one mixer frame (`Dac::XenonDownMix` 0x100).
inline constexpr std::size_t FRAME_SAMPLES = 256;
// Mixer and Dac rate (`CreateMasteringVoice` Dac event 2 = 48000).
inline constexpr float SAMPLE_RATE = 48000.f;
// Channels of the mastering mix: FL, C, FR, SL, SR, LFE inside RWAC.
inline constexpr std::size_t MASTER_CHANNELS = 6;
// Channel capacity of a mixer sample buffer (`mBuffer[3][16384]` = 64 x 256).
inline constexpr std::size_t BUFFER_CHANNELS = 64;

struct VoiceId {
    std::uint32_t value{0xFFFFFFFFu};
    friend bool operator==(VoiceId a, VoiceId b) { return a.value == b.value; }
    friend bool operator!=(VoiceId a, VoiceId b) { return a.value != b.value; }
    bool valid() const { return value != 0xFFFFFFFFu; }
};

// A plug-in of a voice: `PlugIn*` in the native code.
struct PluginRef {
    VoiceId voice{};
    std::uint8_t index{};
    friend bool operator==(PluginRef a, PluginRef b) { return a.voice == b.voice && a.index == b.index; }
};

// `rw::audio::core::BufferStatus`.
enum class BufferStatus { Unavailable = 0, Available = 1 };

// `Voice::mState`.
enum class VoiceState {
    Playing = 0,
    ExpelAfterDecay = 1, // expelled once the decay samples are eaten
    Expelled = 2,        // out of the active list; the owner still has to Release it
};

// The voice members other than the plug-ins.
struct VoiceCore {
    VoiceId id{};
    const char* name{""};
    std::uint8_t processing_stage{};
    float priority{100.f};
    VoiceState state{VoiceState::Playing};
    float decay_samples{};           // mDecaySamples: the sum the plug-ins declared (Resample adds 6)
    float decay_eaten_samples{};
    float expel_after_decay_samples{};
    float pitch{1.f};
    std::uint8_t input_start_point{255}; // index of the last input plug-in (type <= 3), 255 for none
    std::uint8_t discontinuity_plugin{}; // plug-ins after this index get discontinuity = true
    std::uint32_t creation_time_stamp{};
    // HOST (Skate 3's MixMap Pause object, see AudioEngine::set_world_open): the voice is a game-world sound the pause silences.
    // False for the mastering voice and the front end's sk8_menu splices.
    bool world{true};
};

// `Voice::ExpelAfterDecay` 0x82be38c8.
inline void expel_after_decay(VoiceCore& core) {
    if (core.state == VoiceState::Playing) {
        core.expel_after_decay_samples = core.decay_samples;
        core.state = VoiceState::ExpelAfterDecay;
    }
}

// The fields of `PlugInDescRunTime` the port uses.
struct PlugInDesc {
    const char* name;
    std::uint32_t guid;        // FourCC used by PlugInRegistry::GetPlugInHandle
    std::uint8_t plugin_type;  // 0 generator, 1 rechannel, 2 resample, 3 time stretch, 4 processor
    std::vector<double> attribute_defaults;
};

// `rw::audio::core::PlugIn` members.
struct PlugInBase {
    const PlugInDesc* desc{};
    std::vector<double> attributes; // mAttribute[]: floats and doubles (Param)
    float latency_samples{};
    float decay_samples{};
    std::uint8_t input_channels{};
    std::uint8_t output_channels{};
    PlugInBase(const PlugInDesc& d, std::uint8_t in, std::uint8_t out)
        : desc(&d), attributes(d.attribute_defaults), input_channels(in), output_channels(out) {}
    // `PlugIn::GetAttribute(int, float*)`.
    float attr(std::size_t index) const { return static_cast<float>(attributes[index]); }
};

class Mixer;
class SubMixArena;
class XmaContextPool;

// Mixer-thread services a plug-in may touch while processing, in a timer or on release.
struct Services {
    Mixer& mixer;
    SubMixArena& submixes;
    XmaContextPool& xma_contexts;
    double system_time;               // System::mSystemTime (seconds)
    std::span<float> dac_out;         // gDacInterleaveOutBuffer: 256 frames of 6 interleaved channels
    bool& dac_start_requested;        // Dac::sStartRequested
};

class PlugIn {
public:
    PlugIn(const PlugInDesc& desc, std::uint8_t in, std::uint8_t out) : base(desc, in, out) {}
    virtual ~PlugIn() = default;
    PlugInBase base;
    // pPreProcess of input plug-ins: given the samples the next plug-in needs, returns the samples
    // this plug-in needs from its source.
    virtual std::int32_t pre_process(Mixer&, bool /*discontinuity*/, std::int32_t /*requested*/) { return 0; }
    // pProcess.
    virtual BufferStatus process(VoiceCore& voice, Services& services, bool discontinuity) = 0;
    // A TIMERSTAGE_BEFOREMIXER timer the plug-in registered at creation.
    virtual void timer(VoiceCore&, Services&) {}
    // ReleaseEvent.
    virtual void release(VoiceCore&, Services&) {}
};

struct Voice {
    VoiceCore core;
    std::vector<std::unique_ptr<PlugIn>> plugins;
};

} // namespace skate3::viewer::audio::rwac
