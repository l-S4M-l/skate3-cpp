// The process-wide audio engine every port sound plays through: TU3's RenderWare Audio Core with the
// mastering voice (`AudioCore::CreateMasteringVoice` 0x82a7d570: stage 255, SubMix "Master" -> SampleCapture ->
// Dac, six channels), GlobalEffects (env reverb, flanges, TU3's effect sub mixes), the SpliceManager and AEMS /
// Csis, as `AudioCore::InitializeAudioCore` 0x82a7f008 and `Sk8AppMan::CreateAudioSingletons` build them.
// Modelled on skate2-audio `system.rs` (`AudioSystem::new` / `render_stereo`, Wispp's Skate 2 Rust port, GPL-3.0;
// license retained in docs/licenses/skate-audio-reference-GPL-3.0.txt).
//
// HOST: the game thread drives the engine under lock() (TU3's System::Lock); one output thread renders the
// 256-sample frames and writes them to one s3_waveOut stream (so --audio-out null / wav: apply). The 5.1 mix is
// folded to stereo with RWAC's own 6-to-2 map (FoldDownMapper sFoldDownMaps 28..33: L = FL + SL + 0.707 C,
// R = FR + SR + 0.707 C, LFE dropped), as Wispp's PC port does.
#pragma once

#include "skate3/io/long_path.hpp"
#include "core.hpp"
#include "global_effects.hpp"
#include "random.hpp"
#include "splicer.hpp"
#include "skate3_main_objects.hpp"
#include "vault.hpp"
#include "aems/aems.hpp"
#include "aems/interpret.hpp"
#include "aems/player.hpp"
#include "../audio_capture.hpp"
#include "../audio_device.hpp"
#include "skate3/assets/big_archive.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>

#include <windows.h>
#include <mmreg.h>
#include <mmsystem.h>

#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <random>
#include <thread>

namespace skate3::viewer::audio::rwac {

class AudioEngine {
    static PluginRef create_mastering_voice(AudioCore& core) {
        const auto voice = core.create_voice(255, "Mastering", {
            PlugInConfig{kind::SubMix{"Master"}, 6},
            PlugInConfig{kind::SampleCapture{}, 6},
            PlugInConfig{kind::Dac{}, 6},
        });
        if (!voice) throw std::logic_error("mastering voice");
        if (auto* v = core.voice_mut(*voice)) v->core.world = false; // (the pause gate acts on the voices feeding it)
        return PluginRef{*voice, 0};
    }

public:
    AudioCore core;
    PluginRef master_sub_mix = create_mastering_voice(core);
    GlobalEffects global_effects{core, master_sub_mix};
    SpliceManager splicer;
    aems::Aems aems{master_sub_mix};
    RwRandom rng{static_cast<std::uint32_t>(GetTickCount())};
    // The retail attribute database (db.big) the TU3 effect sub mixes read their filters from (open_db).
    Vault vault;
    // TU3's SFXObj_Jitter and SFXObj_VU (MAIN mixer objects 14 and 10): stepped by the MixMap's owner once per audio
    // update (viewer main_mix_objects.hpp), which writes their DMix inputs; the jitter's chain values feed frame().
    Skate3Jitter jitter;
    Skate3Vu vu;
    Skate3ComboEmphasis combo;

    // Opens db.big once. Caller holds lock().
    bool open_db(const std::filesystem::path& db_big) {
        if (vault_open_) return true;
        if (!skate3::io::is_regular_file(db_big)) return false;
        vault = Vault::load(db_big);
        vault_open_ = true;
        return true;
    }

    // One per process, never destroyed: the exit handler start_output registers stops the worker and closes the device;
    // the voices, banks and vault are left to the OS (tearing them down at exit raced the other static singletons).
    static AudioEngine& get() { static AudioEngine* engine = new AudioEngine; return *engine; }

    // TU3's System::Lock: every call into the engine from the game thread holds it.
    std::unique_lock<std::mutex> lock() { return std::unique_lock<std::mutex>(mutex_); }

    // A TIMERSTAGE_BEFORECOMMANDS client (a grain board, the music path, ...): `fn(core, period)` runs each
    // frame under the engine lock while `id` is registered with core.add_before_commands_timer.
    void set_timer_client(std::uint32_t id, std::function<void(AudioCore&, float)> fn) { timer_clients_[id] = std::move(fn); }
    void clear_timer_client(std::uint32_t id) { timer_clients_.erase(id); }

    // The retail audio data (`data/audio/audiofiles.big`): opened once; subscribes every Csis interface (.csi) as
    // `AudioSystem::Initialize` 0x82509c18 loads the event systems. Caller holds lock(). Returns false when missing.
    bool open_game_audio(const std::filesystem::path& audiofiles_big) {
        if (audiofiles_) return true;
        if (!skate3::io::is_regular_file(audiofiles_big)) return false;
        audiofiles_ = std::make_unique<skate3::assets::BigArchive>(audiofiles_big);
        std::vector<std::pair<std::string, const skate3::assets::BigEntry*>> interfaces;
        for (const auto& e : audiofiles_->entries())
            if (lower(e.path).ends_with(".csi")) interfaces.emplace_back(backslashes(e.path), &e);
        std::sort(interfaces.begin(), interfaces.end(), [](const auto& a, const auto& b) { return lower(a.first) < lower(b.first); });
        for (const auto& [name, entry] : interfaces) {
            const auto bytes = audiofiles_->read(*entry);
            aems.subscribe_interface(name, bytes);
        }
        return true;
    }
    bool game_audio_open() const { return audiofiles_ != nullptr; }

    // A splice bank into SpliceManager slot `slot` (TU3 AudioAssetManager::SyncLoad of eAssetType_SplicerData:
    // 0 Skate_Collisions, 1 Skate_Metal, 2 the Hall of Meat set, 3 Sk82_Whsh_Bys, 5 sk8_menu, 6 CellPhone_Rings,
    // 7 sk8_foley), loaded once. `member` like "data/audio/sk8_menu.bnk". Caller holds lock().
    bool splice_bank(std::size_t slot, std::string_view member) {
        if (const auto it = splice_banks_.find(slot); it != splice_banks_.end()) return it->second;
        bool ok = false;
        if (audiofiles_) {
            if (const auto* entry = find_entry(member)) {
                auto bytes = std::make_shared<const std::vector<std::uint8_t>>(audiofiles_->read(*entry));
                ok = !splicer.load_bank(std::move(bytes), slot).has_value();
            }
        }
        splice_banks_[slot] = ok;
        return ok;
    }

    // Slot 2: one of the five Hall of Meat sets, picked at random once a run (TU3 82489118 / 82489218; it never swaps it again).
    bool hom_bank() {
        if (!hom_set_) hom_set_ = static_cast<char>('1' + std::random_device{}() % 5u);
        return splice_bank(2, std::string("data/audio/HOM_Set_") + hom_set_ + ".bnk");
    }

    // An AEMS module bank (`SNDAEMS_addmodulebank`), loaded once; `member` like "data/audio/Common.abk". Caller holds lock().
    std::optional<std::int32_t> aems_bank(std::string_view member) {
        const auto key = lower(std::string(member));
        if (const auto it = aems_banks_.find(key); it != aems_banks_.end()) return it->second;
        std::optional<std::int32_t> handle;
        if (audiofiles_) {
            if (const auto* entry = find_entry(member)) {
                auto bytes = std::make_shared<const std::vector<std::uint8_t>>(audiofiles_->read(*entry));
                handle = aems.add_module_bank(core, backslashes(entry->path), std::move(bytes));
            }
        }
        aems_banks_[key] = handle;
        return handle;
    }

    // The engine's part of one audio update (`AudioSystem::Update`): `SpliceManager::Update` (ProcessQueued: start
    // queued samples, cull beyond 60) and GlobalEffects switching the TU3 effects off again (sub_82491180). Exactly
    // one owner calls it once per game frame (HOST: the deck viewer's pause-menu host until the gameplay sounds move
    // onto the engine, then the main loop). Caller holds lock().
    void frame() {
        ++frames_called_;
        splicer.update(core);
        global_effects.update_skate3_effects(core, vault, Skate3Jitter::CHAIN1, [this](std::uint64_t key) { return jitter.value(key); });
    }

    // A TU3 utility class object every AEMS bank's helpers rely on (c_emitter_utility, Start_up_Play_ctl,
    // c_foley_utility): created once with empty member data from `bank_member` and kept, as TU3 creates each once.
    // Caller holds lock().
    void ensure_utility(std::string_view bank_member, std::string_view class_name) {
        const std::string key(class_name);
        if (utilities_.contains(key)) return;
        if (!aems_bank(bank_member)) return;
        utilities_.emplace(key, aems.create_object(class_name, std::vector<std::int32_t>(28, 0)));
    }

    // HOST: SKATE3_OLD_AUDIO=1 keeps the old per-subsystem mixers (A/B comparisons); otherwise every ported sound
    // object plays on this engine.
    static bool enabled() {
        static const bool on = [] {
            char* v = nullptr; std::size_t n = 0;
            const bool old = _dupenv_s(&v, &n, "SKATE3_OLD_AUDIO") == 0 && v && v[0] == '1';
            std::free(v);
            return !old;
        }();
        return on;
    }

    // Opens the one output stream (idempotent). Call once the first sound object exists.
    void start_output() {
        std::lock_guard guard(mutex_);
        if (running_.load(std::memory_order_acquire) || failed_.load(std::memory_order_acquire)) return;
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 2;
        format.nSamplesPerSec = 48000;
        format.wBitsPerSample = 16;
        format.nBlockAlign = 4;
        format.nAvgBytesPerSec = 48000 * 4;
        if (s3_waveOutOpen(&device_, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
            failed_.store(true, std::memory_order_release);
            return;
        }
        for (auto& b : buffers_) {
            b.header = {};
            b.header.lpData = reinterpret_cast<LPSTR>(b.pcm.data());
            b.header.dwBufferLength = static_cast<DWORD>(sizeof(b.pcm));
            if (s3_waveOutPrepareHeader(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR ||
                s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR) {
                failed_.store(true, std::memory_order_release);
                return;
            }
        }
        running_.store(true, std::memory_order_release);
        worker_ = std::thread([this] { run(); });
        // Registered after the output device's own exit handler (s3_waveOutOpen above), so it runs first: the worker
        // stops before the --audio-out writer finishes and before the static capture is written.
        std::atexit([] { AudioEngine::get().stop(); });
    }
    bool output_failed() const { return failed_.load(std::memory_order_acquire); }
    std::uint64_t frames_rendered() const { return frames_.load(std::memory_order_relaxed); }
    float peak() const { return peak_.load(std::memory_order_relaxed); }

    ~AudioEngine() { stop(); }
    void stop() {
        running_.store(false, std::memory_order_release);
        if (worker_.joinable()) worker_.join();
        if (device_) {
            s3_waveOutReset(device_);
            for (auto& b : buffers_) if (b.header.dwFlags & WHDR_PREPARED) s3_waveOutUnprepareHeader(device_, &b.header, sizeof(b.header));
            s3_waveOutClose(device_);
            device_ = nullptr;
        }
    }

    // ==== pause ==== Skate 3's MixMap Pause object (SFXObj_Pause, MAIN object 7, UpdateParams 824E1D00; research bugfix-nov20b-pausesnd.md)
    // runs every audio update, paused or not: while PauseMan holds the game it drives the gated envelopes that silence the world sounds
    // (pause menu: input 2, the player's sounds, 33 ms in / 83 ms out; a frozen presentation: input 0, everything in the world), and
    // the objects keep reading their MixMap outputs every frame. The port's world objects only read their outputs in a game tick, so a
    // held game kept every loop at its last level (user 2026-11-21). HOST: the same gate applied to the world voices' signal in the
    // mixer (every voice but the mastering voice and the front end's sk8_menu splices; music and ambience are host sources and play on).
    void set_world_open(bool open) { world_open_.store(open, std::memory_order_relaxed); }
    // One frame of the mix, folded to stereo (RWAC's 6-to-2 map; AudioSystem::render_stereo). Caller holds lock().
    void render_stereo(std::array<float, FRAME_SAMPLES * 2>& out) {
        {
            const float target = world_open_.load(std::memory_order_relaxed) ? 1.f : 0.f;
            const float frame_seconds = static_cast<float>(FRAME_SAMPLES) / static_cast<float>(SAMPLE_RATE);
            if (world_gain_ < target) world_gain_ = std::min(target, world_gain_ + frame_seconds / 0.083f);
            else if (world_gain_ > target) world_gain_ = std::max(target, world_gain_ - frame_seconds / 0.033f);
            core.mixer.world_gain = world_gain_;
        }
        const auto frame = core.render_frame_with([this](AudioCore& c, std::uint32_t id, float period) {
            if (id == aems::TIMER_ID) aems.timer_update(c, period);
            else if (id == LFO_TIMER_ID) global_effects.lfo_timer(c, period);
            else if (const auto it = timer_clients_.find(id); it != timer_clients_.end()) it->second(c, period);
        });
        // HOST sources (sounds that are not RWAC voices yet) join the mastering mix here, before the fold, as a voice's
        // Send into the "Master" SubMix would: one bus, one fold-down for everything.
        std::array<float, FRAME_SAMPLES * 6> mix{};
        std::copy_n(frame.data(), std::min(frame.size(), mix.size()), mix.begin());
        { // ==== replay sound ==== the voices alone into the Replay Editor's recording (not the host sources: music and ambience play on live)
            std::array<std::int16_t, FRAME_SAMPLES * 2> voices{};
            const float level = 32768.f, centre = std::bit_cast<float>(0x3f34fdf4u);
            for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) {
                const float* f = mix.data() + i * 6;
                voices[i * 2] = static_cast<std::int16_t>(std::clamp((f[2] * centre + f[0] + f[4]) * level, -32768.f, 32767.f));
                voices[i * 2 + 1] = static_cast<std::int16_t>(std::clamp((f[2] * centre + f[1] + f[5]) * level, -32768.f, 32767.f));
            }
            skate3::viewer::audio::ReplaySound::get().feed(this, voices.data(), FRAME_SAMPLES, 2, "rwac_voices");
        }
        for (auto& [id, source] : host_sources_) source(std::span<float>(mix));
        const float gain = std::bit_cast<float>(0x3f34fdf4u);
        for (std::size_t i = 0; i < FRAME_SAMPLES; ++i) {
            const float* f = mix.data() + i * 6; // FL FR C LFE SL SR
            out[i * 2] = f[2] * gain + f[0] + f[4];
            out[i * 2 + 1] = f[2] * gain + f[1] + f[5];
        }
    }

    // A HOST source: `fn(frame)` adds one mix frame (FRAME_SAMPLES x FL FR C LFE SL SR) of its sound to the mastering
    // mix. It runs on the output worker under the engine lock, so it must not take a lock that is ever held while the
    // engine lock is taken. Caller holds lock().
    void set_host_source(std::uint32_t id, std::function<void(std::span<float>)> fn) { host_sources_[id] = std::move(fn); }
    void clear_host_source(std::uint32_t id) { host_sources_.erase(id); }

private:
    std::atomic<bool> world_open_{true};
    float world_gain_{1.f}; // (the render thread's ramp of the pause gate)
    AudioEngine() {
        // The capture singleton is built first so it is destroyed after the engine: ~AudioEngine stops the worker that
        // feeds it before ~AudioCapture writes the files.
        (void)AudioCapture::get();
        splicer.fe_banks[5] = true; // slot 5 = data/audio/sk8_menu.bnk (pause_menu_host: the FE sounds)
        aems.env_send_sub_mix = global_effects.reverb_sub_mix();
        // TU3 SkateSamplePlayerFactory::CreateInstance 0x824A3140 routes through these.
        aems.route_effect = [this](std::int32_t index, bool local) -> std::optional<PluginRef> {
            return global_effects.skate3_effect(core, index, local, vault, rng);
        };
        aems.flange_sub_mix = [this](std::int32_t patch) -> std::optional<PluginRef> {
            return global_effects.flange_sub_mix(static_cast<std::uint32_t>(patch));
        };
    }
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    static std::string lower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }
    static std::string backslashes(std::string s) { std::replace(s.begin(), s.end(), '/', '\\'); return s; }
    const skate3::assets::BigEntry* find_entry(std::string_view member) const {
        auto want = lower(std::string(member));
        std::replace(want.begin(), want.end(), '\\', '/');
        for (const auto& e : audiofiles_->entries()) {
            auto name = lower(e.path);
            std::replace(name.begin(), name.end(), '\\', '/');
            if (name == want) return &e;
        }
        return nullptr;
    }

    std::uint64_t frames_called_{};
    bool vault_open_{};
    std::unique_ptr<skate3::assets::BigArchive> audiofiles_;
    std::map<std::size_t, bool> splice_banks_;
    char hom_set_ = 0;
    std::map<std::string, std::optional<std::int32_t>> aems_banks_;
    std::map<std::string, aems::ClassObject> utilities_;

    static constexpr std::size_t kBuffers = 8;
    struct Buffer { WAVEHDR header{}; std::array<std::int16_t, FRAME_SAMPLES * 2> pcm{}; };
    std::mutex mutex_;
    std::map<std::uint32_t, std::function<void(AudioCore&, float)>> timer_clients_;
    std::map<std::uint32_t, std::function<void(std::span<float>)>> host_sources_;
    HWAVEOUT device_{};
    std::array<Buffer, kBuffers> buffers_{};
    std::thread worker_;
    std::atomic_bool running_{}, failed_{};
    std::atomic<std::uint64_t> frames_{};
    std::atomic<float> peak_{};

    void run() {
        std::array<float, FRAME_SAMPLES * 2> block{};
        while (running_.load(std::memory_order_acquire)) {
            for (auto& b : buffers_) {
                if (!(b.header.dwFlags & WHDR_DONE)) continue;
                {
                    std::lock_guard guard(mutex_);
                    render_stereo(block);
                }
                float peak = peak_.load(std::memory_order_relaxed);
                for (std::size_t i = 0; i < block.size(); ++i) {
                    peak = std::max(peak, std::abs(block[i]));
                    b.pcm[i] = static_cast<std::int16_t>(std::lround(std::clamp(block[i], -1.f, 32767.f / 32768.f) * 32768.f));
                }
                peak_.store(peak, std::memory_order_relaxed);
                frames_.fetch_add(1, std::memory_order_relaxed);
                AudioCapture::get().stream(this, b.pcm.data(), FRAME_SAMPLES, 2, "rwac_master");
                if (!running_.load(std::memory_order_acquire)) break;
                if (s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR) {
                    failed_.store(true, std::memory_order_release);
                    running_.store(false, std::memory_order_release);
                    break;
                }
            }
            Sleep(1);
        }
    }
};

} // namespace skate3::viewer::audio::rwac
