// `rw::audio::core::System` with its mixer: voice creation (`Voice::CreateInstance` 0x82be9938), the command
// buffer, timers, and one 256-sample frame (`Dac::XenonThread` 0x82beb8d8: `System::ExecuteCommands`
// 0x82bea680, then `Dac::Mix` 0x82beb778).
// C++ port of skate2-audio `rwac/core.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt).
#pragma once

#include "rwac_base.hpp"
#include "mixer.hpp"
#include "decoder.hpp"
#include "stream_pool.hpp"
#include "plugins/dac.hpp"
#include "plugins/delay.hpp"
#include "plugins/distortion_clip.hpp"
#include "plugins/frequency_shift_ssb.hpp"
#include "plugins/gain.hpp"
#include "plugins/gain_fader.hpp"
#include "plugins/iir2.hpp"
#include "plugins/packet_player.hpp"
#include "plugins/pan2d.hpp"
#include "plugins/rechannel.hpp"
#include "plugins/resample.hpp"
#include "plugins/reverb_model1.hpp"
#include "plugins/route.hpp"
#include "plugins/sample_capture.hpp"
#include "plugins/send.hpp"
#include "plugins/snd_player.hpp"
#include "plugins/sub_mix.hpp"

#include <algorithm>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace skate3::viewer::audio::rwac {

// A plug-in to construct: `PlugInConfig1` (handle, constructor parameters, output channels).
namespace kind {
struct SndPlayer1 { float max_requests{}; };
struct PacketPlayer {};
struct Rechannel {};
struct Resample {};
struct Gain {};
struct Pan2D1 { std::optional<std::array<float, 3>> constructor; };
struct Send {};
struct SubMix { std::string name; };
struct Route {};
struct SampleCapture {};
struct Dac {};
struct HighPassIir2 {};
struct LowPassIir2 {};
struct HighShelfIir2 {};
struct PeakingIir2 {};
struct DistortionClip {};
struct FrequencyShiftSsb { float constructor{}; };
struct GainFader {};
struct Delay { std::optional<float> max_time; };
struct ReverbModel1 { std::optional<float> space_size; };
} // namespace kind

using PlugInKind = std::variant<kind::SndPlayer1, kind::PacketPlayer, kind::Rechannel, kind::Resample, kind::Gain, kind::Pan2D1,
                                kind::Send, kind::SubMix, kind::Route, kind::SampleCapture, kind::Dac, kind::HighPassIir2,
                                kind::LowPassIir2, kind::HighShelfIir2, kind::PeakingIir2, kind::DistortionClip,
                                kind::FrequencyShiftSsb, kind::GainFader, kind::Delay, kind::ReverbModel1>;

struct PlugInConfig {
    PlugInKind kind;
    std::uint8_t output_channels{};
};

// The command buffer entries.
namespace command {
struct AddVoice { VoiceId id; };
struct Release { VoiceId id; };
struct SetPriority { VoiceId id; float priority; };
struct SetAttribute { PluginRef plugin; std::size_t index; float value; };
struct Play { PluginRef player; PlayParams params; float handle; };
struct ModifyStartTime { PluginRef player; float handle; double start_time; };
struct Stop { PluginRef player; };
struct ConnectSend { PluginRef send; std::optional<PluginRef> target; };
struct ConnectSendByName { PluginRef send; std::string name; };
struct ConnectRoute { PluginRef route; std::optional<PluginRef> target; float src, dst, count; };
struct StartFade { PluginRef fader; double start; float duration; float target; std::int32_t curve; };
struct PacketPlay { PluginRef player; float rate; float channels; };
struct PacketStop { PluginRef player; };
struct PacketSubmit { PluginRef player; Packet packet; };
} // namespace command

using Command = std::variant<command::AddVoice, command::Release, command::SetPriority, command::SetAttribute, command::Play,
                             command::ModifyStartTime, command::Stop, command::ConnectSend, command::ConnectSendByName,
                             command::ConnectRoute, command::StartFade, command::PacketPlay, command::PacketStop,
                             command::PacketSubmit>;

class AudioCore {
    std::vector<std::unique_ptr<Voice>> voices_;
    // mpVoiceListNodes: voices the mixer runs, by processing stage.
    std::vector<VoiceId> active_;
    std::vector<Command> commands_;
    // The TIMERSTAGE_BEFOREMIXER timers in the order ExecuteTimers runs them: Collection::AddItem
    // 0x82be7c28 puts each new timer at the head.
    std::vector<PluginRef> timers_;
    // The TIMERSTAGE_BEFORECOMMANDS timers (game clients, by the id their owner gave them), same order.
    std::vector<std::uint32_t> before_commands_timers_;
    float timer_period_{static_cast<float>(FRAME_SAMPLES) / SAMPLE_RATE};
    std::vector<float> dac_out_ = std::vector<float>(FRAME_SAMPLES * MASTER_CHANNELS, 0.f);
    bool dac_start_requested_{true};
    std::uint32_t time_stamp_{1};

public:
    Mixer mixer;
    SubMixArena submixes;
    XmaContextPool xma_contexts;
    double system_time{}; // mSystemTime
    CrtRand rand;         // the CRT rand() shared by the audio libraries
    StreamPools stream_pools;

    Services services() {
        return Services{mixer, submixes, xma_contexts, system_time, std::span<float>(dac_out_), dac_start_requested_};
    }

    // `Voice::CreateInstance` 0x82be9938: builds the plug-ins at once and queues the voice for the active
    // list. nullopt when a plug-in cannot be built.
    std::optional<VoiceId> create_voice(std::uint8_t processing_stage, const char* name, std::span<const PlugInConfig> configs) {
        std::size_t slot = 0;
        while (slot < voices_.size() && voices_[slot]) ++slot;
        const VoiceId id{static_cast<std::uint32_t>(slot)};
        auto voice = std::make_unique<Voice>();
        auto& core = voice->core;
        core.id = id;
        core.name = name;
        core.processing_stage = processing_stage;
        core.priority = 100.f;
        core.state = VoiceState::Playing;
        core.pitch = 1.f;
        core.input_start_point = 255;
        core.discontinuity_plugin = 0;
        core.creation_time_stamp = time_stamp_;
        std::uint8_t input_channels = 0;
        std::vector<PluginRef> new_timers;
        for (std::size_t index = 0; index < configs.size(); ++index) {
            const auto out = configs[index].output_channels;
            std::unique_ptr<PlugIn> plugin = std::visit([&](const auto& k) -> std::unique_ptr<PlugIn> {
                using K = std::decay_t<decltype(k)>;
                if constexpr (std::is_same_v<K, kind::SndPlayer1>) return std::make_unique<SndPlayer1>(input_channels, out, k.max_requests);
                else if constexpr (std::is_same_v<K, kind::PacketPlayer>) return std::make_unique<PacketPlayer>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::Rechannel>) return std::make_unique<Rechannel>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::Resample>) return std::make_unique<Resample>(core, input_channels, out);
                else if constexpr (std::is_same_v<K, kind::Gain>) return std::make_unique<Gain>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::Pan2D1>) return std::make_unique<Pan2D1>(input_channels, out, k.constructor);
                else if constexpr (std::is_same_v<K, kind::Send>) return std::make_unique<Send>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::SubMix>) return std::make_unique<SubMix>(submixes, k.name, input_channels, out);
                else if constexpr (std::is_same_v<K, kind::Route>) return std::make_unique<Route>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::SampleCapture>) return std::make_unique<SampleCapture>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::Dac>) return std::make_unique<Dac>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::HighPassIir2>) return std::make_unique<PassIir2>(core, true, input_channels, out);
                else if constexpr (std::is_same_v<K, kind::LowPassIir2>) return std::make_unique<PassIir2>(core, false, input_channels, out);
                else if constexpr (std::is_same_v<K, kind::HighShelfIir2>) return std::make_unique<HighShelfIir2>(core, input_channels, out);
                else if constexpr (std::is_same_v<K, kind::PeakingIir2>) return std::make_unique<PeakingIir2>(core, input_channels, out);
                else if constexpr (std::is_same_v<K, kind::DistortionClip>) return std::make_unique<DistortionClip>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::FrequencyShiftSsb>) return FrequencyShiftSsb::create(core, k.constructor, input_channels, out);
                else if constexpr (std::is_same_v<K, kind::GainFader>) return std::make_unique<GainFader>(input_channels, out);
                else if constexpr (std::is_same_v<K, kind::Delay>) return std::make_unique<Delay>(input_channels, out, k.max_time);
                else return std::make_unique<ReverbModel1>(input_channels, out, k.space_size);
            }, configs[index].kind);
            if (!plugin) return std::nullopt;
            if (plugin->base.desc->plugin_type <= 3) core.input_start_point = static_cast<std::uint8_t>(index);
            // SndPlayer1, PacketPlayer, Delay and ReverbModel1 CreateInstance add their RwacTimerClient timers at once.
            if (dynamic_cast<SndPlayer1*>(plugin.get()) || dynamic_cast<PacketPlayer*>(plugin.get()) ||
                dynamic_cast<Delay*>(plugin.get()) || dynamic_cast<ReverbModel1*>(plugin.get()))
                new_timers.push_back(PluginRef{id, static_cast<std::uint8_t>(index)});
            voice->plugins.push_back(std::move(plugin));
            input_channels = out;
        }
        for (const auto& t : new_timers) timers_.insert(timers_.begin(), t);
        if (slot == voices_.size()) voices_.push_back(std::move(voice));
        else voices_[slot] = std::move(voice);
        commands_.push_back(command::AddVoice{id});
        return id;
    }
    std::optional<VoiceId> create_voice(std::uint8_t stage, const char* name, std::initializer_list<PlugInConfig> configs) {
        return create_voice(stage, name, std::span<const PlugInConfig>(configs.begin(), configs.size()));
    }

    const Voice* voice(VoiceId id) const { return id.value < voices_.size() ? voices_[id.value].get() : nullptr; }
    Voice* voice_mut(VoiceId id) { return id.value < voices_.size() ? voices_[id.value].get() : nullptr; }

    // Voice::mState, read by owners to see an expelled voice.
    std::optional<VoiceState> voice_state(VoiceId id) const {
        if (const auto* v = voice(id)) return v->core.state;
        return std::nullopt;
    }

    template<class T> const T* plugin(PluginRef p) const {
        const auto* v = voice(p.voice);
        return v && p.index < v->plugins.size() ? dynamic_cast<const T*>(v->plugins[p.index].get()) : nullptr;
    }
    template<class T> T* plugin_mut(PluginRef p) {
        auto* v = voice_mut(p.voice);
        return v && p.index < v->plugins.size() ? dynamic_cast<T*>(v->plugins[p.index].get()) : nullptr;
    }

    // `Voice::Release` 0x82be9990.
    void release_voice(VoiceId id) { commands_.push_back(command::Release{id}); }
    // `Voice::SetPriority` 0x82be99c0.
    void set_priority(VoiceId id, float priority) { commands_.push_back(command::SetPriority{id, priority}); }
    // `PlugIn::SetAttribute` 0x82be8a78.
    void set_attribute(PluginRef p, std::size_t index, float value) { commands_.push_back(command::SetAttribute{p, index, value}); }
    // `PlugIn::GetAttribute` 0x82be24b8.
    float attribute(PluginRef p, std::size_t index) const {
        const auto* v = voice(p.voice);
        if (!v || p.index >= v->plugins.size()) return 0.f;
        return v->plugins[p.index]->base.attr(index);
    }
    // `PlugIn::GetAttribute(int, double*)`.
    double attribute_f64(PluginRef p, std::size_t index) const {
        const auto* v = voice(p.voice);
        if (!v || p.index >= v->plugins.size()) return 0.0;
        const auto& a = v->plugins[p.index]->base.attributes;
        return index < a.size() ? a[index] : 0.0;
    }
    // SndPlayer1 event 5 (play); returns the request handle.
    float play(PluginRef player, PlayParams params) {
        auto* snd = plugin_mut<SndPlayer1>(player);
        if (!snd) return 0.f;
        const float handle = snd->begin_play();
        commands_.push_back(command::Play{player, std::move(params), handle});
        return handle;
    }
    // SndPlayer1 event 1 (stop).
    void stop(PluginRef player) { commands_.push_back(command::Stop{player}); }
    // SndPlayer1 event 3, answered at once: the request's data is buffered.
    bool request_buffered(PluginRef player, float handle) const {
        const auto* snd = plugin<SndPlayer1>(player);
        return snd && snd->request_buffered(handle);
    }
    // SndPlayer1 event 4: the request's new start time.
    void modify_start_time(PluginRef player, float handle, double start_time) {
        commands_.push_back(command::ModifyStartTime{player, handle, start_time});
    }
    // Send event 0 (connect by pointer).
    void connect_send(PluginRef send, std::optional<PluginRef> target) { commands_.push_back(command::ConnectSend{send, target}); }
    // Send event 1 (connect by name).
    void connect_send_by_name(PluginRef send, std::string name) { commands_.push_back(command::ConnectSendByName{send, std::move(name)}); }
    // Route event 0.
    void connect_route(PluginRef route, std::optional<PluginRef> target, float src, float dst, float count) {
        commands_.push_back(command::ConnectRoute{route, target, src, dst, count});
    }
    // GainFader event 0 (EventEvent 0x82bfd6b8 truncates the curve with fctiwz).
    void start_fade(PluginRef fader, double start, float duration, float target, float curve) {
        commands_.push_back(command::StartFade{fader, start, duration, target, fctiwz(curve)});
    }
    // PacketPlayer event 0 (play): the source's rate and channel count.
    void packet_play(PluginRef player, float rate, float channels) { commands_.push_back(command::PacketPlay{player, rate, channels}); }
    // PacketPlayer event 1 (stop).
    void packet_stop(PluginRef player) { commands_.push_back(command::PacketStop{player}); }
    // PacketPlayer event 2 (submit a packet).
    void packet_submit(PluginRef player, Packet packet) { commands_.push_back(command::PacketSubmit{player, std::move(packet)}); }
    // PacketPlayer event 3, answered at once: the packet is still submitted or with the decoder.
    bool packet_in_use(PluginRef player, std::uint32_t id) const {
        const auto* p = plugin<PacketPlayer>(player);
        return p && p->packet_in_use(id);
    }
    // `TimerManager::AddTimer` 0x82be9438 at TIMERSTAGE_BEFORECOMMANDS.
    void add_before_commands_timer(std::uint32_t id) { before_commands_timers_.insert(before_commands_timers_.begin(), id); }
    // `System::RemoveTimer` 0x82be93c8.
    void remove_before_commands_timer(std::uint32_t id) { std::erase(before_commands_timers_, id); }

    // One frame of `Dac::XenonThread` 0x82beb8d8: commands, then the mix. Returns 256 interleaved frames of
    // FL, FR, C, LFE, SL, SR, silent when the mix was unavailable.
    std::span<const float> render_frame() { return render_frame_with([](AudioCore&, std::uint32_t, float) {}); }
    // render_frame with `timer` serving the TIMERSTAGE_BEFORECOMMANDS timers: it gets the core, the timer's
    // id and the timer period.
    template<class Timer> std::span<const float> render_frame_with(Timer&& timer) {
        execute_commands(timer);
        if (mix() != BufferStatus::Available) std::fill(dac_out_.begin(), dac_out_.end(), 0.f);
        return dac_out_;
    }

private:
    std::optional<std::size_t> submix_slot(std::optional<PluginRef> p) const {
        if (!p) return std::nullopt;
        if (const auto* s = plugin<SubMix>(*p)) return s->slot;
        return std::nullopt;
    }

    // `SubMix::ReleaseEvent` 0x82bfc2d8: every Send and Route still connected to a released SubMix is unlinked.
    void unlink_sub_mixes(std::span<const std::size_t> slots) {
        for (auto& v : voices_) {
            if (!v) continue;
            for (auto& p : v->plugins) {
                if (auto* send = dynamic_cast<Send*>(p.get())) send->unlink(slots);
                else if (auto* route = dynamic_cast<Route*>(p.get())) route->unlink(slots);
            }
        }
    }

    // `Voice::RemoveActiveVoice` 0x82be3a78.
    bool remove_active(VoiceId id) {
        const auto it = std::find(active_.begin(), active_.end(), id);
        if (it == active_.end()) return false;
        active_.erase(it);
        return true;
    }

    // `Voice::ExpelImmediate` 0x82be7a80.
    void expel_immediate(VoiceId id) {
        if (auto* v = voice_mut(id); v && v->core.state != VoiceState::Expelled) {
            v->core.state = VoiceState::Expelled;
            remove_active(id);
        }
    }

    // `System::UpdateExpellingVoices` 0x82be92c8 (removing a voice shifts the list, so the next one waits a
    // frame, as in the native loop).
    void update_expelling_voices() {
        for (std::size_t index = 0; index < active_.size(); ++index) {
            const auto id = active_[index];
            bool expel = false;
            if (auto* v = voice_mut(id); v && v->core.state == VoiceState::ExpelAfterDecay) {
                if (v->core.expel_after_decay_samples < v->core.decay_samples) v->core.expel_after_decay_samples = v->core.decay_samples;
                expel = v->core.decay_eaten_samples >= v->core.expel_after_decay_samples;
            }
            if (expel) expel_immediate(id);
        }
    }

    void execute_command(Command& cmd) {
        std::visit([&](auto& c) {
            using C = std::decay_t<decltype(c)>;
            if constexpr (std::is_same_v<C, command::AddVoice>) {
                const auto* v = voice(c.id);
                if (!v) return;
                const auto stage = v->core.processing_stage;
                auto position = active_.size();
                for (std::size_t i = 0; i < active_.size(); ++i) {
                    const auto* other = voice(active_[i]);
                    if (other && stage <= other->core.processing_stage) { position = i; break; }
                }
                active_.insert(active_.begin() + static_cast<std::ptrdiff_t>(position), c.id);
            } else if constexpr (std::is_same_v<C, command::Release>) {
                if (c.id.value >= voices_.size() || !voices_[c.id.value]) return;
                auto released_voice = std::move(voices_[c.id.value]);
                auto s = services();
                for (auto& p : released_voice->plugins) p->release(released_voice->core, s);
                std::erase_if(timers_, [&](const PluginRef& t) { return t.voice == c.id; });
                remove_active(c.id);
                std::vector<std::size_t> released;
                for (auto& p : released_voice->plugins)
                    if (auto* sub = dynamic_cast<SubMix*>(p.get())) released.push_back(sub->slot);
                if (!released.empty()) unlink_sub_mixes(released);
            } else if constexpr (std::is_same_v<C, command::SetPriority>) {
                if (auto* v = voice_mut(c.id)) v->core.priority = c.priority;
            } else if constexpr (std::is_same_v<C, command::SetAttribute>) {
                if (auto* v = voice_mut(c.plugin.voice); v && c.plugin.index < v->plugins.size()) {
                    auto& a = v->plugins[c.plugin.index]->base.attributes;
                    if (c.index < a.size()) a[c.index] = static_cast<double>(c.value);
                }
            } else if constexpr (std::is_same_v<C, command::Play>) {
                if (auto* snd = plugin_mut<SndPlayer1>(c.player)) snd->play_handler(std::move(c.params), c.handle, stream_pools);
            } else if constexpr (std::is_same_v<C, command::ModifyStartTime>) {
                if (auto* snd = plugin_mut<SndPlayer1>(c.player)) snd->modify_start_time_handler(c.handle, c.start_time, system_time);
            } else if constexpr (std::is_same_v<C, command::Stop>) {
                if (auto* v = voice_mut(c.player.voice); v && c.player.index < v->plugins.size())
                    if (auto* snd = dynamic_cast<SndPlayer1*>(v->plugins[c.player.index].get())) snd->stop_handler(v->core, xma_contexts);
            } else if constexpr (std::is_same_v<C, command::ConnectSend>) {
                const auto slot = submix_slot(c.target);
                auto s = services();
                if (auto* send = plugin_mut<Send>(c.send)) send->connect(slot, s);
            } else if constexpr (std::is_same_v<C, command::ConnectSendByName>) {
                const auto slot = submixes.find(c.name);
                auto s = services();
                if (auto* send = plugin_mut<Send>(c.send)) send->connect(slot, s);
            } else if constexpr (std::is_same_v<C, command::ConnectRoute>) {
                const auto slot = submix_slot(c.target);
                auto s = services();
                if (auto* route = plugin_mut<Route>(c.route)) route->connect(slot, c.src, c.dst, c.count, s);
            } else if constexpr (std::is_same_v<C, command::StartFade>) {
                if (auto* f = plugin_mut<GainFader>(c.fader)) f->start_fade(c.start, c.duration, c.target, c.curve);
            } else if constexpr (std::is_same_v<C, command::PacketPlay>) {
                if (auto* p = plugin_mut<PacketPlayer>(c.player)) p->play_handler(c.rate, c.channels);
            } else if constexpr (std::is_same_v<C, command::PacketStop>) {
                if (auto* p = plugin_mut<PacketPlayer>(c.player)) p->stop_handler();
            } else if constexpr (std::is_same_v<C, command::PacketSubmit>) {
                if (auto* p = plugin_mut<PacketPlayer>(c.player)) p->submit_handler(std::move(c.packet));
            }
        }, cmd);
    }

    // `System::ExecuteCommands` 0x82bea680. ExecuteTimers 0x82be37a8 calls each TIMERSTAGE_BEFORECOMMANDS timer
    // with the timer period; one removed by an earlier callback is skipped and one added runs from the next frame.
    template<class Timer> void execute_commands(Timer& timer) {
        const auto before = before_commands_timers_;
        for (const auto id : before)
            if (std::find(before_commands_timers_.begin(), before_commands_timers_.end(), id) != before_commands_timers_.end())
                timer(*this, id, timer_period_);
        update_expelling_voices();
        auto commands = std::move(commands_);
        commands_.clear();
        for (auto& c : commands) execute_command(c);
        time_stamp_ += 1u;
        const auto timers = timers_;
        for (const auto& t : timers) {
            auto* v = voice_mut(t.voice);
            if (!v || t.index >= v->plugins.size()) continue;
            auto s = services();
            v->plugins[t.index]->timer(v->core, s);
        }
    }

    // `Dac::Mix` 0x82beb778: `Mixer::Execute` 0x82be6c90 over the active voices, returning the status of the
    // last one; then the system time advances by the timer period.
    BufferStatus mix() {
        mixer.params_system_time = system_time;
        mixer.params_sample_rate = SAMPLE_RATE;
        auto status = BufferStatus::Unavailable;
        const auto active = active_;
        for (const auto id : active) {
            if (auto* v = voice_mut(id)) {
                auto s = services();
                status = execute_voice(*v, s);
            }
        }
        system_time += static_cast<double>(timer_period_);
        return status;
    }
};

} // namespace skate3::viewer::audio::rwac
