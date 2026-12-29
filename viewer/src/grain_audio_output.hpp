// Continuous WinMM output and the first live board rolling-grain producer.
// Asset selection, GrainPlayer behavior and rolling A/B gain equations are RECOVERED;
// per-surface turn tuning, wheel softness, and primary-truck handoff are still provisional.
//
// Engine mode (the default; SKATE3_OLD_AUDIO=1 keeps the old renderer): BoardRollingAudio keeps the MixMap and the
// per-frame PlayerPhysics inputs, and drives TU3's SFXObj_SkateBoard grain bed (rwac/skate3_skateboard.hpp) on the
// audio engine: its UpdateParams before the frame's MixMap tick, its ProcessUpdate after it, its four grain players as
// engine timer clients. The .grain files are read from the retail grains.big; no Master scaling, no calibration, no
// decoded WAVs.
#pragma once

#include "grain_audio_assets.hpp"
#include "aems_env_bus.hpp"
#include "skate3/io/long_path.hpp"
#include "mixmap_runtime.hpp"
#include "audio_capture.hpp"
#include "audio_device.hpp"
#include "rwac/audio_engine.hpp"
#include "rwac/skate3_skateboard.hpp"
#include "skate3/assets/big_archive.hpp"

#include <Windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

namespace skate3::viewer::audio {

struct BoardAudioSpatialFrame {
    std::array<float, 3> camera_position{}, camera_forward{0.f, 0.f, 1.f}, camera_velocity{};
    std::array<float, 3> followed_position{}, followed_facing{0.f, 0.f, 1.f}, followed_velocity{};
    std::array<float, 3> com_position{}, com_velocity{}, board_position{}, board_velocity{};
    std::array<float, 3> board_up{0.f, 1.f, 0.f}, board_forward{0.f, 0.f, 1.f}; // deck body rows Y / Z (world)
    float steering_turn{};
    bool braking{}, special{}, trick_active{}, soft_wheels{}, manual_balance{}, on_foot{};
    bool pushing{}; // PlayerPhysics mbIsGenerallyPushing (the held push)
    // The SFXCTL_PlayerPhysics fields only the audio-engine SFXObj_SkateBoard (rwac/skate3_skateboard.hpp) reads; their
    // defaults leave its push ramps, bowl / hill g-force, pattern ducking and second manual latch idle.
    bool push_contact{};             // the pushing foot's ground contact (audio contact flag bit 25): its rising edge is mbPushStarted (+0x14F)
    float compression{};             // mCompression (+0x2C8): below 0 a bowl, above 0 a hill (UpdateGForce)
    std::uint32_t surface_pattern{}; // mSurfacePattern[0] (+0x27C): wheel 0's seam pattern (CheckForPatternScaling)
    bool flag_174{};                 // PlayerPhysics +0x174 (audio record +0x98 bit 23, unnamed): sets sub_824CA6E0's latch
    bool feet_on_deck{true};         // mLeftFootOnDeck && mRightFootOnDeck (+0x267 / +0x268): clears that latch
};

struct ClassRollingPatchUpdate {
    bool active{};
    std::int32_t surface{-1}, selector{-1};
    std::array<std::int32_t, 12> words{};
};

struct RailGrindMixUpdate {
    bool grinding{};
    std::int32_t raw{}, level{}, level5{}, level6{}, pitch{4096}, filter3{25000}, filter4{25000};
};

struct FootDragMixUpdate {
    std::int32_t brake_level{}, manual_level{}, level18{}, filter16{25000}, filter17{25000};
    std::int32_t raw{}, pitch{4096};
};

struct SqueakMixUpdate {
    std::int32_t level{}, raw{}, pitch{4096}, filter11{25000}, filter12{25000};
};

struct SkidMixUpdate {
    std::int32_t level4{}, filter11{25000}, filter12{25000}, level13{}, level20{}, raw{}, pitch{4096};
};

class WinMmBlockOutput {
    static constexpr std::size_t kBuffers = 8;
    struct Buffer {
        WAVEHDR header{};
        std::array<std::int16_t, kGrainBlockFrames * 2> pcm{};
    };
    HWAVEOUT device_{};
    std::array<Buffer, kBuffers> buffers_{};
    std::function<void(std::array<float, kGrainBlockFrames>&)> render_;
    std::thread worker_;
    std::mutex output_mutex_;
    std::atomic_bool running_{};
    std::atomic_bool failed_{};

    void release() noexcept {
        running_.store(false, std::memory_order_release);
        if (device_) {
            std::lock_guard lock(output_mutex_);
            s3_waveOutReset(device_);
        }
        if (worker_.joinable()) worker_.join();
        if (device_) {
            for (auto& b : buffers_) {
                if (b.header.dwFlags & WHDR_PREPARED) s3_waveOutUnprepareHeader(device_, &b.header, sizeof(b.header));
            }
            s3_waveOutClose(device_);
            device_ = nullptr;
        }
    }

    void run() noexcept {
        while (running_.load(std::memory_order_acquire)) {
            for (auto& b : buffers_) {
                if (!(b.header.dwFlags & WHDR_DONE)) continue;
                std::array<float, kGrainBlockFrames> mono{};
                try {
                    render_(mono);
                } catch (...) {
                    failed_.store(true, std::memory_order_release);
                    running_.store(false, std::memory_order_release);
                    break;
                }
                for (std::size_t i = 0; i < mono.size(); ++i) {
                    const auto sample = static_cast<std::int16_t>(std::lround(std::clamp(mono[i], -1.f, 1.f) * 32767.f));
                    b.pcm[i * 2] = sample;
                    b.pcm[i * 2 + 1] = sample;
                }
                AudioCapture::get().stream(this, b.pcm.data(), mono.size(), 2, render_.target_type().name());
                std::lock_guard lock(output_mutex_);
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

public:
    explicit WinMmBlockOutput(std::function<void(std::array<float, kGrainBlockFrames>&)> render)
        : render_(std::move(render)) {
        if (!render_) throw std::invalid_argument("audio output needs a block renderer");
        WAVEFORMATEX format{};
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = 2;
        format.nSamplesPerSec = kMixRate;
        format.wBitsPerSample = 16;
        format.nBlockAlign = 4;
        format.nAvgBytesPerSec = kMixRate * format.nBlockAlign;
        if (s3_waveOutOpen(&device_, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)
            throw std::runtime_error("Cannot open continuous gameplay audio output");
        try {
            for (auto& b : buffers_) {
                b.header = {};
                b.header.lpData = reinterpret_cast<LPSTR>(b.pcm.data());
                b.header.dwBufferLength = static_cast<DWORD>(sizeof(b.pcm));
                if (s3_waveOutPrepareHeader(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR)
                    throw std::runtime_error("Cannot prepare continuous gameplay audio buffer");
                if (s3_waveOutWrite(device_, &b.header, sizeof(b.header)) != MMSYSERR_NOERROR)
                    throw std::runtime_error("Cannot queue initial gameplay audio buffer");
            }
            running_.store(true, std::memory_order_release);
            worker_ = std::thread([this] { run(); });
        } catch (...) {
            release();
            throw;
        }
    }

    WinMmBlockOutput(const WinMmBlockOutput&) = delete;
    WinMmBlockOutput& operator=(const WinMmBlockOutput&) = delete;
    ~WinMmBlockOutput() { release(); }
    bool failed() const { return failed_.load(std::memory_order_acquire); }
};

class BoardRollingAudio {
    struct Truck {
        std::int32_t surface{-1};
        // The MixMap owner-slot pair identifies the material's A/B tuning,
        // while each truck owns its own two GrainPlayers (retail GrainBed).
        std::array<unsigned, 2> slots{};
        const GrainSurfaceAsset* source{};
        std::array<GrainPlayer, 2> players{};
        bool bound{};
    };
    // Engine mode was asked for (AudioEngine::enabled()); engine_ below says whether it started.
    bool engine_requested_{};
    GrainAudioAssets assets_;
    std::array<Truck, 2> trucks_{};
    GrainRng rng_{};
    mutable std::mutex mutex_;
    std::unique_ptr<MixMapRuntime> mixmap_;
    struct ObjPosHistory { std::array<float, 2> distance{}, rate{}; bool primed{}; };
    // Player COM/board blocks occupy 0/1; the collision slot blocks follow them.
    std::array<ObjPosHistory, 12> objpos_history_{};
    std::array<float, 3> last_camera_position_{};
    bool camera_position_primed_{};
    std::array<std::int32_t, 2> previous_surfaces_{14, 14};
    float master_gain_{};
    // PROVISIONAL -9 dB calibration of the grain rolling bed. The retail grain-record gain
    // formula (ProcessUpdate 824C6BD8: level(1) x (1 - max(turn, brake))) and the low-speed
    // voice chain are already matched, yet against the retail clip (34 2026.11.02, same
    // ambience reference) rolling sat ~8 dB above the world ambience where retail sits at or
    // just below it; flips and landings already matched. Replace with the retail cause when found.
    static constexpr float kRollingCalibration = 0.3548f;
    float user_gain_{1.f};
    // The old renderer's stream (none in engine mode).
    std::unique_ptr<WinMmBlockOutput> output_;
    // Engine mode: TU3's SFXObj_SkateBoard on the audio engine. engine_board_ is touched only under the engine lock (by
    // update() and by its grain timers on the engine thread); update() takes that lock while holding mutex_, never the
    // other way round.
    bool engine_{};
    std::unique_ptr<rwac::SkateBoard> engine_board_;
    std::uint32_t engine_timer_base_{};
    std::array<float, 3> engine_previous_velocity_{};
    bool engine_velocity_primed_{};
    bool engine_push_contact_{};
    std::array<std::uint32_t, 2> engine_last_tag_{}; // each truck's last grounded surface tag (engine_physics)
    rwac::SkateBoardPhysics engine_physics_frame_{};
    float engine_previous_dt_a_{}; // group A's carried time (TU3 AudioSystem +0x1EC; group B's +0x1F0 is the MixMap's, not kept here)
    std::int32_t engine_toggle_{};
    float engine_turn_{}, engine_brake_{}, engine_volume_{}, engine_carve_{};
    std::uint64_t engine_rolling_slots_{};
    std::uint64_t bound_trucks_{};
    std::uint64_t rendered_blocks_{};
    std::uint64_t nonzero_blocks_{};
    std::uint64_t update_calls_{};
    std::uint64_t grounded_updates_{};
    std::uint64_t tagged_updates_{};
    std::uint64_t eligible_updates_{};
    std::array<std::uint32_t, 2> last_tags_{};
    std::array<std::uint32_t, 2> reported_tags_{0xffffffffu, 0xffffffffu};
    std::array<ClassRollingPatchUpdate, 2> class_rolling_{};
    std::array<std::int32_t, 3> layer_surface_{3, 3, 3}; // the held layers' w6 (the create posts surface 3)
    RailGrindMixUpdate rail_grind_{};
    std::array<bool, 2> last_grounded_{};
    float last_speed_{};
    bool last_grinding_{};
    float peak_{};
    float last_mixmap_gain_a_{}, last_mixmap_gain_b_{}, last_mixmap_pitch_{1.f};
    float last_turn_intensity_{}, last_brake_intensity_{}, last_player_gain_a_{}, last_player_gain_b_{};
    float peak_brake_intensity_{}, min_braking_gain_a_{1.f};
    float peak_turn_intensity_{}, peak_player_gain_b_{};
    bool mixmap_board_controller_{}, mixmap_physics_controller_{};
    bool mixmap_zero_level_{};
    bool manual_latch_{};
    float turn_intensity_{}, brake_intensity_{};
    // Grain chain graph 2 (sub_824C8878): Sub0 -> Sen0 (FlangeSub A) -> Sen0 (env bus) -> Pn21 -> Sen0. The env Sen0
    // level is SkateBoard GetVolumeFromMixer(13) / 32767, so the rolling bed feeds the reverb like every voice does.
    float env_level_{};
    std::shared_ptr<EnvSendQueue> env_queue_;
    std::uint32_t env_probe_{};

    static std::unique_ptr<MixMapRuntime> load_mixmap(const std::filesystem::path& db_big) {
        const auto path = db_big.parent_path().parent_path() / "audio" / "MixMapSK8.mxb";
        skate3::io::ifstream stream(path, std::ios::binary);
        if (!stream) return {};
        std::vector<std::uint8_t> bytes = skate3::io::read_rest(stream);
        return std::make_unique<MixMapRuntime>(MixMapRuntime::from_bytes(bytes));
    }

    static float initialise_mixmap(MixMapRuntime* runtime) {
        if (!runtime) return 1.f;
        for (std::size_t input = 1; input <= 4; ++input)
            runtime->set_input(mixmap_keys::master, input, 32767);
        for (int frame = 0; frame < 5; ++frame) runtime->tick(1.f / 60.f);
        return static_cast<float>(runtime->level(mixmap_keys::master, 0)) / 32767.f;
    }

    static std::int32_t speed_word(float speed, std::uint32_t scale_bits) {
        const float scale = std::bit_cast<float>(scale_bits);
        const float value = std::clamp(speed * scale, 0.f, 32767.f);
        return static_cast<std::int32_t>(std::trunc(value));
    }

public:
    // SFXCTL_PlayerPhysics wheel occlusion (sub_824B2088, every controller update): how far the wheels face away from the
    // listener. A = the deck's up axis, B = its forward axis (controller +0xA0), both normalised; mic = the listener's
    // direction. base = 1 - (clamp(A.mic, -1, 1) + 1) x 0.5; y = clamp01(base x 0.7 + (A.worldUp x 0.3) x base +
    // (|B.mic| x 0.3) x base). Stored at controller +0x2A8 (the Wheels submix EQ) and posted as PlayerPhysics input 3.
    static float wheel_occlusion(const std::array<float, 3>& up, const std::array<float, 3>& forward, const std::array<float, 3>& mic) {
        const auto normalised = [](std::array<float, 3> v) {
            const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (n > 0.f) for (auto& c : v) c /= n;
            return v;
        };
        const auto a = normalised(up), b = normalised(forward);
        const auto dot = [](const std::array<float, 3>& p, const std::array<float, 3>& q) { return p[0] * q[0] + p[1] * q[1] + p[2] * q[2]; };
        const float d = std::clamp(dot(a, mic), -1.f, 1.f);
        const float base = 1.f - (d + 1.f) * 0.5f;
        float y = base * 0.7f;
        y = static_cast<float>(static_cast<double>(a[1]) * 0.3) * base + y;          // A . (0, 1, 0)
        y = static_cast<float>(std::abs(static_cast<double>(dot(b, mic))) * 0.3) * base + y;
        return std::clamp(y, 0.f, 1.f);
    }
    float wheel_occlusion() const { std::lock_guard lock(mutex_); return wheel_occlusion_; }
private:
    float wheel_occlusion_{};

    static float distance(const std::array<float, 3>& a, const std::array<float, 3>& b) {
        const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
        return std::sqrt(x * x + y * y + z * z);
    }

    static std::int32_t azimuth(const std::array<float, 3>& direction,
                                const std::array<float, 3>& origin,
                                const std::array<float, 3>& target) {
        const float dx = direction[0], dz = direction[2];
        const float rx = target[0] - origin[0], rz = target[2] - origin[2];
        if (std::hypot(dx, dz) < 1e-4f || std::hypot(rx, rz) < 1e-4f) return 0;
        float turns = std::atan2(rx * -dz + rz * dx, rx * dx + rz * dz) / 6.2831853071795864769f;
        if (turns < 0.f) turns += 1.f;
        return std::clamp(static_cast<std::int32_t>(turns * 65535.f), 0, 65535);
    }

    void write_objpos(std::uint32_t key, std::size_t history_index, const BoardAudioSpatialFrame& frame,
                      const std::array<float, 3>& emitter_position,
                      const std::array<float, 3>& emitter_velocity) {
        if (!mixmap_) return;
        auto& history = objpos_history_[history_index];
        std::uint32_t flags = static_cast<std::uint32_t>(mixmap_->input(key, 15));
        flags |= 1u;
        std::array<float, 3> camera_origin = frame.camera_position;
        const float horizontal = std::hypot(frame.camera_forward[0], frame.camera_forward[2]);
        if (horizontal > 1e-4f) {
            camera_origin[0] -= frame.camera_forward[0] / horizontal * 0.25f;
            camera_origin[2] -= frame.camera_forward[2] / horizontal * 0.25f;
        }
        const std::array<float, 2> current_distance{
            distance(frame.followed_position, emitter_position),
            distance(frame.camera_position, emitter_position)};
        std::array<float, 2> relative_speed{
            distance(emitter_velocity, frame.followed_velocity),
            distance(emitter_velocity, frame.camera_velocity)};
        for (std::size_t i = 0; i < 2; ++i) {
            if (history.primed && history.distance[i] > current_distance[i]) relative_speed[i] = -relative_speed[i];
            if (history.primed && ((history.rate[i] < 0.f && relative_speed[i] > 0.f) ||
                                   (history.rate[i] > 0.f && relative_speed[i] < 0.f)))
                flags |= i == 0 ? 0x80000000u : 0x40000000u;
        }
        mixmap_->set_input(key, 2, azimuth(frame.followed_facing, frame.followed_position, emitter_position));
        mixmap_->set_input(key, 3, azimuth(frame.camera_forward, camera_origin, emitter_position));
        mixmap_->set_input_f32(key, 0, current_distance[0]);
        mixmap_->set_input_f32(key, 1, current_distance[1]);
        mixmap_->set_input_f32(key, 13, relative_speed[0]);
        mixmap_->set_input_f32(key, 14, relative_speed[1]);
        mixmap_->set_input(key, 11, 0);
        mixmap_->set_input(key, 15, static_cast<std::int32_t>(flags));
        history.distance = current_distance;
        history.rate = history.primed ? relative_speed : std::array<float, 2>{};
        history.primed = true;
    }

    static float position(const std::array<float, 4>& p, float t) {
        const float u = 1.f - t;
        const float s = 1.f - u;
        const float inner = std::fma(p[2], s, p[1] * u);
        const float middle = (inner * s) * u;
        const float ends = ((s * s) * s) * p[3];
        return std::fma((u * u) * u, p[0], std::fma(3.f, middle, ends));
    }

    std::int32_t rolling_id(std::uint32_t tag) const {
        const auto low = tag & 0x7fu;
        if (low == 0) return 3; // no material uses row 94, whose rolling id is 3 in retail
        const auto* row = assets_.material(low - 1);
        return row ? (*row)[1] : 3;
    }

    static std::int32_t class_rolling_selector(std::int32_t surface) {
        switch (surface) {
        case 7: return 1;
        case 8: return 2;
        case 10: return 10;
        case 11: return 12;
        case 12: return 11;
        case 13: return 9;
        default: return -1;
        }
    }

    void stop_truck(Truck& t) {
        if (!t.bound) return;
        for (auto& player : t.players) player.stop();
        t = {};
    }

    void render(std::array<float, kGrainBlockFrames>& mono) {
        std::lock_guard lock(mutex_);
        GrainBus bus{};
        for (auto& truck : trucks_)
            for (auto& player : truck.players) player.render(bus);
        float block_peak = 0.f;
        for (std::size_t i = 0; i < mono.size(); ++i) {
            mono[i] = bus[0][i] * master_gain_ * user_gain_ * kRollingCalibration;
            block_peak = std::max(block_peak, std::abs(mono[i]));
        }
        if (!env_queue_ && env_probe_++ % 64u == 0u)
            if (const auto env = SharedEnvBus::current()) env_queue_ = env->register_producer();
        if (env_queue_) {
            env_detail::Mono send{};
            if (env_level_ > 0.f)
                for (std::size_t i = 0; i < send.size() && i < mono.size(); ++i) send[i] = mono[i] * env_level_;
            env_queue_->push(send);
        }
        ++rendered_blocks_;
        if (block_peak > 1e-6f) ++nonzero_blocks_;
        peak_ = std::max(peak_, block_peak);
    }

    // Engine mode: the grains from the retail grains.big (HOST: SyncLoad's bank 3 is the archive's `<name>.grain`
    // members), db.big for the vault, then TU3's SFXObj_SkateBoard (constructor + InitSFX) with its four grain players
    // registered as engine timer clients. False (the old renderer then) when anything is missing.
    bool start_engine(const std::filesystem::path& db_big) {
        if (!mixmap_) return false;
        const auto root = db_big.parent_path().parent_path();
        rwac::SkateBoard::GrainFiles grains;
        try {
            const skate3::assets::BigArchive archive(root / "audio" / "grains.big");
            for (const auto& entry : archive.entries()) {
                std::string path = entry.path;
                std::transform(path.begin(), path.end(), path.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (!path.ends_with(".grain")) continue;
                grains.emplace(rwac::skateboard::grain_name(path),
                               rwac::GrainData{std::make_shared<const std::vector<std::uint8_t>>(archive.read(entry))});
            }
        } catch (const std::exception& e) {
            std::cerr << "BOARD_ROLLING_ENGINE grains.big: " << e.what() << '\n';
            return false;
        }
        if (grains.empty()) return false;
        // HOST: a timer id block of its own per instance ('SK' + a running number), so an instance made before the last
        // one is gone keeps its clients.
        static std::atomic<std::uint32_t> instances{0};
        engine_timer_base_ = 0x534B0000u + 4u * (instances.fetch_add(1) & 0x3FFFu);
        auto& e = rwac::AudioEngine::get();
        {
            auto guard = e.lock();
            if (!e.open_game_audio(root / "audio" / "audiofiles.big") || !e.open_db(db_big)) return false;
            engine_board_ = std::make_unique<rwac::SkateBoard>(e.vault, grains, engine_timer_base_);
            engine_board_->init_sfx();
            auto* board = engine_board_.get();
            for (std::uint32_t i = 0; i < 4; ++i)
                e.set_timer_client(engine_timer_base_ + i, [board, i, &e](rwac::AudioCore& core, float period) {
                    board->grain_timer(i, core, e.rng, period);
                });
            for (const auto& name : engine_board_->missing_grains()) std::cout << "BOARD_ROLLING_ENGINE missing grain " << name << '\n';
        }
        e.start_output();
        return true;
    }

    // `Destroy` 0x824C54F8 at teardown, then the timer clients go.
    void stop_engine() {
        if (!engine_board_) return;
        auto& e = rwac::AudioEngine::get();
        auto guard = e.lock();
        engine_board_->destroy(e.core);
        for (std::uint32_t i = 0; i < 4; ++i) e.clear_timer_client(engine_timer_base_ + i);
        engine_board_.reset();
    }

    // The SkateBoard mixer object's outputs SFXObj_SkateBoard reads.
    rwac::SkateBoardMixerOutputs engine_mixer_outputs() const {
        constexpr auto board = mixmap_keys::obj(1, 0, 0);
        rwac::SkateBoardMixerOutputs out{};
        if (!mixmap_) return out;
        out.azimuth = mixmap_->raw(board, 0);
        out.rolling = mixmap_->level(board, 1);
        out.carve = mixmap_->level(board, 2);
        out.pitch = mixmap_->pitch_4096(board, 3);
        out.low_pass = mixmap_->filter_hz(board, 11);
        out.high_pass = mixmap_->filter_hz(board, 12);
        out.reverb = mixmap_->level(board, 13);
        out.rolling_flange = mixmap_->level(board, 21);
        out.carve_flange = mixmap_->level(board, 22);
        return out;
    }

    // HOST: the SFXCTL_PlayerPhysics fields from the port's frame. mvVelocity = the COM velocity (as the old turn code);
    // mvAcceleration = its change over the frame; both pushing flags = the held push; mbPushStarted = the rising edge of
    // the pushing foot's contact; mLanded = the solved wheel contacts; the rolling materials through the AudioSurfaceMap
    // (rolling_id: no material -> 3).
    rwac::SkateBoardPhysics engine_physics(const std::array<std::uint32_t, 4>& audio_surfaces, const std::array<bool, 4>& wheel_contact,
                                           float speed, float dt, const BoardAudioSpatialFrame& spatial, bool grinding) {
        rwac::SkateBoardPhysics p{};
        p.player_speed = speed;
        p.velocity = {spatial.com_velocity[0], spatial.com_velocity[1], spatial.com_velocity[2], 0.f};
        if (engine_velocity_primed_)
            for (std::size_t axis = 0; axis < 3; ++axis)
                p.acceleration[axis] = (spatial.com_velocity[axis] - engine_previous_velocity_[axis]) / dt;
        engine_previous_velocity_ = spatial.com_velocity;
        engine_velocity_primed_ = true;
        p.turn = spatial.steering_turn;
        p.num_wheels_on_ground = static_cast<std::int32_t>(std::count(wheel_contact.begin(), wheel_contact.end(), true));
        p.pushing_left = p.pushing_right = spatial.pushing;
        p.push_started = spatial.push_contact && !engine_push_contact_;
        engine_push_contact_ = spatial.push_contact;
        p.foot_braking = spatial.braking;
        p.manual = spatial.manual_balance;
        p.rail_grind = grinding;
        p.flag_174 = spatial.flag_174;
        p.landed = wheel_contact;
        p.left_foot_on_deck = p.right_foot_on_deck = spatial.feet_on_deck;
        // INFERRED: PlayerPhysics mWheelMaterial keeps the last contact's material while a wheel is in the air; the port's
        // tags drop to 0 off the ground, which would switch the grains to smooth asphalt at every take-off and back at
        // every landing. Hold each truck's last grounded tag instead.
        for (const std::size_t w : {std::size_t{0}, std::size_t{3}}) {
            auto& held = engine_last_tag_[w == 0 ? 0 : 1];
            if (wheel_contact[w] && (audio_surfaces[w] & 0x7fu) != 0) held = audio_surfaces[w] & 0x7fu;
        }
        const auto tag = [&](std::size_t w, std::size_t truck) {
            const auto now = audio_surfaces[w] & 0x7fu;
            return wheel_contact[w] || engine_last_tag_[truck] == 0 ? now : engine_last_tag_[truck];
        };
        p.rolling_material = {rolling_id(tag(0, 0)), rolling_id(tag(3, 1))};
        p.surface_pattern = static_cast<std::int32_t>(spatial.surface_pattern);
        p.compression = spatial.compression;
        p.soft_wheels = spatial.soft_wheels;
        return p;
    }

    // AudioSystem::Update 0x82485190's two update groups (RECOVERED; Wispp system.rs `update`): a frame over 0.02 s runs
    // both; otherwise UpdateParams (group A) and the mixer + ProcessUpdate (group B) alternate, group A with the time of
    // the frames since its last run. So at 60 Hz the SkateBoard's per-call slews (turn rise / fall, the 0.05 brake step)
    // run at 30 Hz as in TU3. HOST: only this object follows the toggle; the port's MixMap still ticks every frame.
    struct EngineGroups { bool a{}, b{}; float a_time{}; };
    EngineGroups engine_groups(float dt) {
        const float a_time = engine_previous_dt_a_ + dt;
        if (static_cast<double>(dt) > 0.02) {
            engine_toggle_ = 0;
            engine_previous_dt_a_ = 0.f;
            return {true, true, a_time};
        }
        if (engine_toggle_ != 0) {
            engine_previous_dt_a_ = dt;
            engine_toggle_ = (engine_toggle_ - 1) & 1;
            return {false, true, a_time};
        }
        engine_previous_dt_a_ = 0.f;
        engine_toggle_ = 1;
        return {true, false, a_time};
    }

    // SFXObj_SkateBoard::UpdateParams on the engine with the last tick's outputs (read before the engine lock is taken),
    // then its SetDMixInput writes go into the MixMap for this frame's tick. Caller holds mutex_.
    void engine_update_params(const rwac::SkateBoardPhysics& physics, float dt) {
        engine_physics_frame_ = physics;
        const auto outputs = engine_mixer_outputs();
        rwac::SkateBoardMixerInputs inputs{};
        {
            auto& e = rwac::AudioEngine::get();
            auto guard = e.lock();
            if (engine_board_) {
                rwac::SkateBoardContext ctx{e.core, e.global_effects, e.vault, e.rng, true};
                engine_board_->update_params(dt, physics, outputs, inputs, ctx);
            }
        }
        constexpr auto board = mixmap_keys::obj(1, 0, 0);
        for (std::size_t i = 0; i < inputs.value.size(); ++i)
            if (inputs.written[i]) mixmap_->set_input(board, i, inputs.value[i]);
    }

    // SFXObj_SkateBoard::ProcessUpdate on the engine with this tick's outputs. Caller holds mutex_.
    void engine_process_update() {
        const auto outputs = engine_mixer_outputs();
        auto& e = rwac::AudioEngine::get();
        auto guard = e.lock();
        if (!engine_board_) return;
        rwac::SkateBoardContext ctx{e.core, e.global_effects, e.vault, e.rng, true};
        engine_board_->process_update(engine_physics_frame_, outputs, ctx);
        const std::size_t front = engine_board_->front_left();
        engine_turn_ = engine_board_->turn_intensity();
        engine_brake_ = engine_board_->breaking_intensity();
        engine_volume_ = engine_board_->grains_initialized(front) ? engine_board_->last_rolling(front).volume : 0.f;
        engine_carve_ = engine_board_->grains_initialized(front) ? engine_board_->last_carve(front).volume : 0.f;
        engine_rolling_slots_ = static_cast<std::uint64_t>(engine_board_->grains_initialized(0)) +
                                static_cast<std::uint64_t>(engine_board_->grains_initialized(1));
    }

public:
    struct CollisionMixOutput { std::int32_t level{}, pitch{4096}; float pan_degrees{}; std::int32_t environment_send{}; };

    // `decoded_grains`: the old renderer's decoded WAVs (not read in engine mode, which reads the retail grains.big).
    BoardRollingAudio(const std::filesystem::path& db_big,
                      const std::filesystem::path& decoded_grains,
                      float master_gain)
        : engine_requested_(rwac::AudioEngine::enabled()),
          assets_(load_grain_audio_assets(db_big, decoded_grains, !engine_requested_)),
          mixmap_(load_mixmap(db_big)),
          master_gain_(std::clamp(master_gain, 0.f, 1.f) * initialise_mixmap(mixmap_.get())) {
        if (engine_requested_) engine_ = start_engine(db_big);
        if (!engine_) {
            if (engine_requested_) assets_ = load_grain_audio_assets(db_big, decoded_grains); // the old renderer's PCM
            output_ = std::make_unique<WinMmBlockOutput>([this](auto& block) { render(block); });
        }
        std::cout << "BOARD_ROLLING_ENGINE " << (engine_ ? "on" : engine_requested_ ? "unavailable (old renderer)" : "off (SKATE3_OLD_AUDIO)")
                  << '\n';
    }

    ~BoardRollingAudio() { stop_engine(); }

    BoardRollingAudio(const BoardRollingAudio&) = delete;
    BoardRollingAudio& operator=(const BoardRollingAudio&) = delete;

    // Whether the rolling plays on the audio engine (TU3 SFXObj_SkateBoard) rather than the old renderer.
    bool engine_mode() const { return engine_; }

    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
    }

    // Wheel 0 and wheel 3 are the recovered primary/other truck material inputs.
    // `grounded` is per wheel; board speed is the reckoning-ground-plane m/s value.
    void update(const std::array<std::uint32_t, 4>& audio_surfaces,
                const std::array<bool, 4>& wheel_contact,
                float speed_mps, float delta_seconds, const BoardAudioSpatialFrame& spatial_input, bool grinding) {
        std::lock_guard lock(mutex_);
        const std::array<unsigned, 2> wheel{0, 3};
        const float speed = std::isfinite(speed_mps) ? std::max(0.f, speed_mps) : 0.f;
        const std::array<bool, 2> grounded{wheel_contact[0], wheel_contact[3]};
        BoardAudioSpatialFrame spatial = spatial_input;
        const float dt = std::isfinite(delta_seconds) && delta_seconds > 0.f ? delta_seconds : 1.f / 60.f;
        if (camera_position_primed_) {
            for (std::size_t axis = 0; axis < 3; ++axis)
                spatial.camera_velocity[axis] = (spatial.camera_position[axis] - last_camera_position_[axis]) / dt;
        }
        last_camera_position_ = spatial.camera_position;
        camera_position_primed_ = true;
        ++update_calls_;
        last_speed_ = speed;
        const bool previous_grinding = last_grinding_;
        last_grinding_ = grinding;
        // RECOVERED turn/brake record equations. The owner's surface-specific cap and
        // slew steps are not present in this C++ asset loader yet; these values are
        // the documented default-vault values and remain provisional until loaded.
        constexpr float kTurnCap = 0.6f, kTurnSlew = 0.06f, kBrakeSlew = 0.05f;
        const float com_speed = distance(spatial.com_velocity, {0.f, 0.f, 0.f});
        const float scaled_speed = std::clamp(com_speed * 0.24f, 0.f, kTurnCap);
        float target_turn = std::clamp(scaled_speed * spatial.steering_turn, -kTurnCap, kTurnCap);
        if (spatial.special) target_turn = 0.f;
        turn_intensity_ += std::clamp(target_turn - turn_intensity_, -kTurnSlew, kTurnSlew);
        brake_intensity_ += std::clamp((spatial.braking ? 1.f : 0.f) - brake_intensity_, -kBrakeSlew, kBrakeSlew);
        const float turn = std::abs(turn_intensity_);
        last_turn_intensity_ = turn;
        last_brake_intensity_ = brake_intensity_;
        for (unsigned truck = 0; truck < 2; ++truck) {
            const auto tag = audio_surfaces[wheel[truck]] & 0x7fu;
            last_tags_[truck] = tag;
            last_grounded_[truck] = grounded[truck];
            grounded_updates_ += grounded[truck] ? 1u : 0u;
            tagged_updates_ += tag != 0 ? 1u : 0u;
            eligible_updates_ += grounded[truck] && !grinding ? 1u : 0u;
        }
        if (mixmap_) {
            const auto physics = mixmap_keys::ctl(1, 0, 0);
            const auto board = mixmap_keys::obj(1, 0, 0);
            const auto wheel_count = static_cast<std::int32_t>(std::count(wheel_contact.begin(), wheel_contact.end(), true));
            const auto q15_wheels = wheel_count == 0 ? 0 : wheel_count * 8192 - 1;
            mixmap_->set_input(physics, 0, speed_word(speed, 0x46B8507Au));
            mixmap_->set_input(physics, 1, speed_word(speed, 0x4575C0A3u));
            mixmap_->set_input(physics, 2, wheel_count == 0 ? 32767 : 0);
            wheel_occlusion_ = wheel_occlusion(spatial.board_up, spatial.board_forward, spatial.camera_forward);
            mixmap_->set_input(physics, 3, std::clamp(static_cast<std::int32_t>(wheel_occlusion_ * 32767.f), 0, 32767)); // sub_824B2088
            mixmap_->set_input(physics, 4, spatial.braking ? 32767 : 0);
            mixmap_->set_input(physics, 5, 0);
            mixmap_->set_input(physics, 6, spatial.trick_active ? 32767 : 0);
            mixmap_->set_input(physics, 7, speed_word(speed, 0x45137395u));
            mixmap_->set_input(physics, 8, speed_word(speed, 0x44D2A51Eu));
            mixmap_->set_input(physics, 9, 0); // local player
            mixmap_->set_input(physics, 10, q15_wheels);
            mixmap_->set_input(physics, 11, 0);
            mixmap_->set_input(physics, 12, spatial.soft_wheels ? 32767 : 0);
            mixmap_->set_input(physics, 13, 0); // local-player relative velocity
            // UpdateNicotine 824B19C8: input 14 = mLastPlayerSpeed x 1685.16, the skater's |COM velocity| (SkaterData +0x6C),
            // not the deck speed of inputs 0 / 1 / 7 / 8. It drives the SenseOfSpeed wind's dry level and the rocket level.
            mixmap_->set_input(physics, 14, speed_word(com_speed, 0x44D2A51Eu));
            // Class_grind owns a separate Rail MixMap object. Its two edge inputs
            // distinguish a held grind from the first frame after leaving one.
            constexpr auto rail = mixmap_keys::obj(1, 3, 0);
            mixmap_->set_input(rail, 0, grinding ? 32767 : 0);
            mixmap_->set_input(rail, 1, previous_grinding && !grinding ? 32767 : 0);
            bool surface_pulse = false;
            std::array<std::int32_t, 2> ids{};
            const auto total_wheels = static_cast<std::int32_t>(std::count(wheel_contact.begin(), wheel_contact.end(), true));
            if (spatial.manual_balance) manual_latch_ = true;
            else if (manual_latch_ && (total_wheels == 0 || total_wheels == 4)) manual_latch_ = false;
            for (std::size_t truck = 0; truck < 2; ++truck) {
                const auto tag = audio_surfaces[wheel[truck]] & 0x7fu;
                const bool force_no_contact = grinding || (manual_latch_ && !grounded[truck]);
                ids[truck] = force_no_contact ? 14 : rolling_id(tag);
                if (previous_surfaces_[truck] < 14 && ids[truck] != previous_surfaces_[truck]) surface_pulse = true;
                previous_surfaces_[truck] = ids[truck];
            }
            const bool on_metal = ids[0] == 9;
            if (!engine_) { // engine mode: the SFXObj_SkateBoard port writes SkateBoard inputs 0 and 2..6 below
                mixmap_->set_input(board, 0, surface_pulse ? 32767 : 0);
                mixmap_->set_input(board, 6, on_metal ? 32767 : 0);
                // UpdateRolling 824C6198: SkateBoard DMix input 4 = 0x7FFF while foot braking or generally pushing.
                mixmap_->set_input(board, 4, spatial.braking || spatial.pushing ? 32767 : 0);
            }
            mixmap_->set_input(mixmap_keys::obj(1, 9, 0), 0, spatial.on_foot ? 32767 : 0);
            write_objpos(mixmap_keys::ctl(1, 1, 0), 0, spatial, spatial.com_position, spatial.com_velocity);
            write_objpos(mixmap_keys::ctl(1, 2, 0), 1, spatial, spatial.board_position, spatial.board_velocity);
            // TU3 order: every object's UpdateParams (group A), the mixer update, then every ProcessUpdate (group B).
            bool engine_group_b = false;
            if (engine_) {
                const auto groups = engine_groups(dt);
                engine_group_b = groups.b;
                if (groups.a)
                    engine_update_params(engine_physics(audio_surfaces, wheel_contact, speed, groups.a_time, spatial, grinding), groups.a_time);
            }
            mixmap_->tick(dt);
            rail_grind_ = {grinding, mixmap_->raw(rail, 0), mixmap_->level(rail, 1),
                           mixmap_->level(rail, 5), mixmap_->level(rail, 6),
                           mixmap_->pitch_4096(rail, 2), mixmap_->filter_hz(rail, 3),
                           mixmap_->filter_hz(rail, 4)};
            if (engine_group_b) engine_process_update();
        } else {
            rail_grind_ = {grinding};
        }
        const auto board = mixmap_keys::obj(1, 0, 0);
        const float level_a = mixmap_ ? static_cast<float>(mixmap_->level(board, 1)) / 32767.f : 1.f;
        const float level_b = mixmap_ ? static_cast<float>(mixmap_->level(board, 2)) / 32767.f : 0.f;
        const float pitch = mixmap_ ? static_cast<float>(mixmap_->pitch_4096(board, 3)) / 4096.f : 1.f;
        env_level_ = mixmap_ ? static_cast<float>(std::clamp(mixmap_->level(board, 13), 0, 32767)) / 32767.f : 0.f;
        if (env_debug_enabled() && update_calls_ % 600u == 0u) std::cout << "BOARD_ROLLING env level13=" << env_level_ << " gain_a=" << level_a << '\n';
        last_mixmap_gain_a_ = level_a;
        last_mixmap_gain_b_ = level_b;
        last_mixmap_pitch_ = pitch;
        mixmap_board_controller_ = mixmap_ && mixmap_->has_controller(board);
        mixmap_physics_controller_ = mixmap_ && mixmap_->has_controller(mixmap_keys::ctl(1, 0, 0));
        mixmap_zero_level_ = mixmap_ && level_a == 0.f;
        const float gain_a = level_a * (1.f - std::max(turn, brake_intensity_));
        const float gain_b = turn * level_b;
        last_player_gain_a_ = gain_a;
        last_player_gain_b_ = gain_b;
        peak_turn_intensity_ = std::max(peak_turn_intensity_, turn);
        peak_player_gain_b_ = std::max(peak_player_gain_b_, gain_b);
        peak_brake_intensity_ = std::max(peak_brake_intensity_, brake_intensity_);
        if (brake_intensity_ > 0.f) min_braking_gain_a_ = std::min(min_braking_gain_a_, gain_a);
        if (engine_) { // the stats follow the engine SkateBoard (its front-left slot's grain parameters)
            last_turn_intensity_ = engine_turn_;
            last_brake_intensity_ = engine_brake_;
            last_player_gain_a_ = engine_volume_;
            last_player_gain_b_ = engine_carve_;
            peak_turn_intensity_ = std::max(peak_turn_intensity_, engine_turn_);
            peak_player_gain_b_ = std::max(peak_player_gain_b_, engine_carve_);
            peak_brake_intensity_ = std::max(peak_brake_intensity_, engine_brake_);
            if (engine_brake_ > 0.f) min_braking_gain_a_ = std::min(min_braking_gain_a_, engine_volume_);
        }
        for (unsigned truck = 0; truck < 2; ++truck) {
            const auto tag = audio_surfaces[wheel[truck]] & 0x7fu;
            const auto id = rolling_id(tag);
            const bool force_no_contact = grinding || (manual_latch_ && !grounded[truck]);
            const auto binding = !force_no_contact
                ? assets_.rolling_surface(tag, spatial.soft_wheels)
                : GrainBinding{};
            if (reported_tags_[truck] != tag) {
                const std::uint32_t material_id = tag == 0 ? 143u : tag - 1u;
                const auto* material = assets_.material(material_id);
                const auto surface_id = material ? (*material)[1] : -1;
                std::cout << "BOARD_ROLLING_SURFACE truck=" << truck << " tag=" << tag << " material=" << material_id
                          << " rolling_id=" << surface_id << " grain="
                          << (binding.asset ? binding.asset->grain_file : (surface_id >= 7 && surface_id != 9 ? "class_rolling" : "unbound"))
                          << " grounded=" << grounded[truck] << '\n';
                reported_tags_[truck] = tag;
            }
            if (engine_) continue; // the old renderer's grain players stay idle in engine mode
            if (!binding.asset || id >= 7 && id != 9) {
                stop_truck(trucks_[truck]);
                continue;
            }
            if (truck == 1 && trucks_[0].bound && trucks_[0].surface == id) {
                stop_truck(trucks_[1]); // retail does not run both trucks on the same surface
                continue;
            }
            auto& current = trucks_[truck];
            if (!current.bound || current.surface != id || current.source != binding.asset || current.slots != binding.slots) {
                stop_truck(current);
                const auto* tuning = binding.use_default_tuning ? &assets_.surfaces.at("default") : binding.asset;
                if (!binding.asset->pcm || tuning->max_kmh <= 0.f) continue;
                current.surface = id;
                current.slots = binding.slots;
                current.source = binding.asset;
                current.bound = true;
                ++bound_trucks_;
                for (unsigned p = 0; p < 2; ++p)
                    current.players[p].bind(binding.asset->pcm, tuning->params[p], rng_);
            }
            const auto* tuning = binding.use_default_tuning ? &assets_.surfaces.at("default") : binding.asset;
            const float t = std::clamp((speed / tuning->max_kmh) * 3.6f, 0.f, 1.f);
            const float pos_a = position(tuning->bezier, t);
            const float pos_b = std::max(pos_a - 0.1f, 0.f);
            current.players[0].set_record({gain_a, pitch, pos_a});
            current.players[1].set_record({gain_b, pitch, pos_b});
            current.players[0].tick(dt, rng_);
            current.players[1].tick(dt, rng_);
        }
        constexpr std::array<float, 16> class_rolling_kmh{70.f,65.f,65.f,70.f,100.f,45.f,45.f,45.f,
                                                           45.f,35.f,45.f,45.f,45.f,45.f,45.f,45.f};
        constexpr auto board_key = mixmap_keys::obj(1, 0, 0);
        for (unsigned truck = 0; truck < 2; ++truck) {
            auto& update = class_rolling_[truck];
            update = {};
            update.surface = rolling_id(audio_surfaces[wheel[truck]] & 0x7fu);
            update.selector = class_rolling_selector(update.surface);
            update.active = grounded[truck] && !grinding && update.selector >= 0;
            if (!update.active) continue;
            auto& w = update.words;
            w[0] = 32767;
            w[1] = mixmap_ ? std::clamp(mixmap_->raw(board_key, 0), 0, 65536) : 0;
            w[2] = mixmap_ ? std::clamp(mixmap_->pitch_4096(board_key, 3), 0, 8192) : 4096;
            const float limit = class_rolling_kmh[static_cast<std::size_t>(update.selector)];
            const float scaled = limit > 0.f ? speed * 3.6f * (10000.f / limit) : 0.f;
            w[3] = std::isfinite(scaled) ? static_cast<std::int32_t>(std::trunc(std::clamp(scaled, 0.f, 10000.f))) : 0;
            w[4] = update.selector;
            w[6] = std::clamp(update.surface, 0, 13);
            w[8] = update.selector == 1 || !mixmap_ ? 0 : mixmap_->level(board_key, 13);
            w[9] = mixmap_ ? mixmap_->filter_hz(board_key, 11) : 25000;
            w[10] = mixmap_ ? mixmap_->filter_hz(board_key, 12) : 25000;
            const auto class_level = mixmap_ ? mixmap_->level(board_key, 1) : 32767;
            w[11] = class_level;
        }
    }

    // Contacts owner outputs used by the general landing impact (Splice id 1095).
    CollisionMixOutput landing_contact_mix_output(std::int32_t landing_bucket_class, bool landing_material,
                                                   const std::array<float, 3>& position,
                                                   const BoardAudioSpatialFrame& spatial_input,
                                                   float delta_seconds) {
        std::lock_guard lock(mutex_);
        CollisionMixOutput out{32767, 4096, 0.f};
        if (!mixmap_) return out;
        constexpr auto key = mixmap_keys::obj(1, 1, 0);
        constexpr auto position_key = mixmap_keys::ctl(1, 1, 0);
        mixmap_->set_input(key, 0, 0);
        mixmap_->set_input(key, 1, 32767);
        mixmap_->set_input(key, 2, landing_bucket_class);
        mixmap_->set_input(key, 6, landing_material ? 32767 : 0);
        write_objpos(position_key, 3, spatial_input, position, spatial_input.board_velocity);
        const float dt = std::isfinite(delta_seconds) && delta_seconds > 0.f ? delta_seconds : 1.f / 60.f;
        mixmap_->tick(dt);
        out.level = mixmap_->level(key, 13);
        out.pitch = mixmap_->pitch_4096(key, 1);
        out.pan_degrees = static_cast<float>(mixmap_->raw(key, 0)) * (360.f / 65535.f);
        mixmap_->set_input(key, 1, 0);
        mixmap_->set_input(key, 6, 0);
        return out;
    }

    // Contacts touchdown owner output (level 3) uses the latched per-wheel landing class.
    CollisionMixOutput touchdown_contact_mix_output(std::int32_t landing_bucket_class,
                                                       const std::array<float, 3>& position,
                                                       const BoardAudioSpatialFrame& spatial_input,
                                                       float delta_seconds) {
        std::lock_guard lock(mutex_);
        CollisionMixOutput out{32767, 4096, 0.f};
        if (!mixmap_) return out;
        constexpr auto key = mixmap_keys::obj(1, 1, 0);
        constexpr auto position_key = mixmap_keys::ctl(1, 1, 0);
        // HOST extra tick (TU3's wheel hits follow GetVolForWheelHit per frame instead): keep the take-off / landing
        // triggers (inputs 0 / 1 / 6) out of it and put them back for the frame's own tick.
        const std::array<std::int32_t, 3> triggers{mixmap_->input(key, 0), mixmap_->input(key, 1), mixmap_->input(key, 6)};
        mixmap_->set_input(key, 0, 0);
        mixmap_->set_input(key, 1, 0);
        mixmap_->set_input(key, 2, landing_bucket_class);
        mixmap_->set_input(key, 6, 0);
        write_objpos(position_key, 3, spatial_input, position, spatial_input.board_velocity);
        const float dt = std::isfinite(delta_seconds) && delta_seconds > 0.f ? delta_seconds : 1.f / 60.f;
        mixmap_->tick(dt);
        mixmap_->set_input(key, 0, triggers[0]);
        mixmap_->set_input(key, 1, triggers[1]);
        mixmap_->set_input(key, 6, triggers[2]);
        out.level = mixmap_->level(key, 3);
        out.pitch = mixmap_->pitch_4096(key, 1);
        out.environment_send = mixmap_->level(key, 15); // the touchdowns' owner one-shot bus env send (Contacts level 15)
        out.pan_degrees = static_cast<float>(mixmap_->raw(key, 0)) * (360.f / 65535.f);
        mixmap_->set_input(key, 2, 0);
        return out;
    }

    // Evaluate the retail Collision SFXObj against the current MixMap state. The
    // native collision manager sets a slot's active/tier inputs and 3D position
    // before reading its per-category level and pitch outputs.
    std::array<CollisionMixOutput, 2> collision_mix_output(
        std::int32_t tier, const std::array<std::size_t, 2>& level_outputs,
        const std::array<std::size_t, 2>& pitch_outputs,
        const std::array<float, 3>& position, const BoardAudioSpatialFrame& spatial_input,
        float delta_seconds) {
        std::lock_guard lock(mutex_);
        std::array<CollisionMixOutput, 2> out{{{32767, 4096, 0.f}, {32767, 4096, 0.f}}};
        if (!mixmap_) return out;
        constexpr std::uint32_t kSlot = 0;
        const auto key = mixmap_keys::obj(3, 0, kSlot);
        const auto position_key = mixmap_keys::ctl(3, 0, kSlot);
        const auto weight = tier == 1 ? 20000 : tier == 2 ? 32767 : 10000;
        mixmap_->set_input(key, 0, 32767);
        mixmap_->set_input(key, 1, weight);
        write_objpos(position_key, 2 + kSlot, spatial_input, position, {0.f, 0.f, 0.f});
        const float dt = std::isfinite(delta_seconds) && delta_seconds > 0.f ? delta_seconds : 1.f / 60.f;
        mixmap_->tick(dt);
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i].level = mixmap_->level(key, level_outputs[i]);
            out[i].pitch = mixmap_->pitch_4096(key, pitch_outputs[i]);
            out[i].pan_degrees = static_cast<float>(mixmap_->raw(key, 0)) * (360.f / 65535.f);
            // sub_824D21D0: the Collision SubMix's env send = the output 10 below the level output (13 -> 3 ... 21 -> 11).
            out[i].environment_send = level_outputs[i] >= 10 ? mixmap_->level(key, level_outputs[i] - 10) : 0;
        }
        mixmap_->set_input(key, 0, 0);
        mixmap_->set_input(key, 1, 0);
        return out;
    }

    // SFXCTL_3DColPos of collision state `slot` (0..9): its 3D position inputs, written without a tick.
    void collision_slot_position(std::size_t slot, const std::array<float, 3>& position, const BoardAudioSpatialFrame& spatial) {
        std::lock_guard lock(mutex_);
        if (!mixmap_ || slot >= 10) return;
        write_objpos(mixmap_keys::ctl(3, 0, static_cast<std::uint32_t>(slot)), 2 + slot, spatial, position, {0.f, 0.f, 0.f});
    }

    float master_gain() const { return master_gain_; }

    // SFXObj_SkateBoard's held Class_rolling layers (RECOVERED; skate-audio player/rolling.rs): layers 0 and 3 posted once
    // for the local player (StartActiveSounds 824C9830, selector = the layer, surface 3) and updated every frame
    // (UpdateActiveSounds 824C9948); layer 5 = spidercracks, held while wheel 0's seam pattern is 1 (CheckForSpiderCracks
    // 824C9F68 / UpdateSpiderCracks 824CA038). Words: w0 32767, w11 = level(7) / level(9) / level(10), w1 raw(0),
    // w2 pitch(8), w3 = clamp01(v / max km/h(layer) x 3.6) x 10000, w4 selector, w6 = the primary truck's surface (else the
    // other's, else 13 while grinding, else kept), w7 balancing, w8 level(19), w9 / w10 filters 17 / 18.
    std::array<ClassRollingPatchUpdate, 3> class_rolling_layers(bool spidercrack, bool grinding, bool balancing) {
        std::lock_guard lock(mutex_);
        constexpr std::array<float, 16> kmh{70.f,65.f,65.f,70.f,100.f,45.f,45.f,45.f,45.f,35.f,45.f,45.f,45.f,45.f,45.f,45.f};
        constexpr auto board_key = mixmap_keys::obj(1, 0, 0);
        std::int32_t surface = previous_surfaces_[0] != 14 ? previous_surfaces_[0] : previous_surfaces_[1];
        constexpr std::array<std::int32_t, 3> selectors{0, 3, 5};
        constexpr std::array<std::size_t, 3> levels{7, 9, 10};
        std::array<ClassRollingPatchUpdate, 3> out{};
        for (std::size_t i = 0; i < 3; ++i) {
            auto& u = out[i];
            u.active = i < 2 || spidercrack;
            u.selector = selectors[i];
            if (surface != 14) layer_surface_[i] = std::clamp(surface, 0, 13);
            else if (grinding) layer_surface_[i] = 13;
            u.surface = layer_surface_[i];
            if (!u.active) continue;
            auto& w = u.words;
            w[0] = 32767;
            w[11] = mixmap_ ? std::clamp(mixmap_->level(board_key, levels[i]), 0, 32767) : 0;
            w[1] = mixmap_ ? std::clamp(mixmap_->raw(board_key, 0), 0, 65536) : 0;
            w[2] = mixmap_ ? std::clamp(mixmap_->pitch_4096(board_key, 8), 0, 8192) : 4096;
            const float scaled = last_speed_ / kmh[static_cast<std::size_t>(selectors[i])] * 3.6f;
            w[3] = static_cast<std::int32_t>(std::clamp(std::isfinite(scaled) ? scaled : 0.f, 0.f, 1.f) * 10000.f);
            w[4] = selectors[i];
            w[5] = 0;
            w[6] = layer_surface_[i];
            w[7] = balancing ? 1 : 0;
            w[8] = mixmap_ ? std::clamp(mixmap_->level(board_key, 19), 0, 32767) : 0;
            w[9] = mixmap_ ? std::clamp(mixmap_->filter_hz(board_key, 17), 0, 25000) : 25000;
            w[10] = mixmap_ ? std::clamp(mixmap_->filter_hz(board_key, 18), 0, 25000) : 25000;
        }
        return out;
    }
    std::array<ClassRollingPatchUpdate, 2> class_rolling_updates() const {
        std::lock_guard lock(mutex_);
        return class_rolling_;
    }

    RailGrindMixUpdate rail_grind_update() const {
        std::lock_guard lock(mutex_);
        return rail_grind_;
    }

    FootDragMixUpdate foot_drag_mix_update() const {
        std::lock_guard lock(mutex_);
        FootDragMixUpdate out{};
        if (!mixmap_) return out;
        constexpr auto contacts = mixmap_keys::obj(1, 1, 0);
        out.brake_level = mixmap_->level(contacts, 4);
        out.manual_level = mixmap_->level(contacts, 5);
        out.level18 = mixmap_->level(contacts, 18);
        out.filter16 = mixmap_->filter_hz(contacts, 16);
        out.filter17 = mixmap_->filter_hz(contacts, 17);
        out.raw = mixmap_->raw(contacts, 0);
        out.pitch = mixmap_->pitch_4096(contacts, 22);
        return out;
    }

    SqueakMixUpdate squeak_mix_update() const {
        std::lock_guard lock(mutex_);
        SqueakMixUpdate out{};
        if (!mixmap_) return out;
        constexpr auto board = mixmap_keys::obj(1, 0, 0);
        out.level = mixmap_->level(board, 5);
        out.raw = mixmap_->raw(board, 0);
        out.pitch = mixmap_->pitch_4096(board, 3);
        out.filter11 = mixmap_->filter_hz(board, 11);
        out.filter12 = mixmap_->filter_hz(board, 12);
        return out;
    }

    SkidMixUpdate skid_mix_update() const {
        std::lock_guard lock(mutex_);
        SkidMixUpdate out{};
        if (!mixmap_) return out;
        constexpr auto board = mixmap_keys::obj(1, 0, 0);
        out.level4 = mixmap_->level(board, 4);
        out.filter11 = mixmap_->filter_hz(board, 11);
        out.filter12 = mixmap_->filter_hz(board, 12);
        out.level13 = mixmap_->level(board, 13);
        out.level20 = mixmap_->level(board, 20);
        out.raw = mixmap_->raw(board, 0);
        out.pitch = mixmap_->pitch_4096(board, 3);
        return out;
    }

    // c_board_slide update (UpdateBoardSlide 824CB4C0, RECOVERED): SkateBoard azimuth(0),
    // pitch(23), level(24), filter Hz (25, 26), level(27).
    std::array<std::int32_t, 6> board_slide_mix_update() const {
        std::lock_guard lock(mutex_);
        if (!mixmap_) return {0, 4096, 0, 25000, 25000, 0};
        constexpr auto board = mixmap_keys::obj(1, 0, 0);
        return {mixmap_->raw(board, 0), mixmap_->pitch_4096(board, 23), mixmap_->level(board, 24),
                mixmap_->filter_hz(board, 25), mixmap_->filter_hz(board, 26), mixmap_->level(board, 27)};
    }

    std::int32_t foot_drag_surface(std::uint32_t audio_surface_tag) const {
        const auto tag = audio_surface_tag & 0x7fu;
        const std::uint32_t material_id = tag == 0 ? 143u : tag - 1u;
        const auto* row = assets_.material(material_id);
        return row ? (*row)[5] : 0;
    }

    std::int32_t skid_surface(std::uint32_t audio_surface_tag) const {
        const auto tag = audio_surface_tag & 0x7fu;
        const std::uint32_t material_id = tag == 0 ? 143u : tag - 1u;
        const auto* row = assets_.material(material_id);
        return row ? (*row)[3] : 0;
    }

    // SFXObj_Contacts DMix inputs, written without a tick: the next frame's update() tick consumes them, as TU3's
    // writers (CheckForJumpsAndLands 824B90D8 / TakeOffGround / LandGround) run before its MixMap tick.
    void contacts_set_input(std::size_t id, std::int32_t value) {
        std::lock_guard lock(mutex_);
        if (mixmap_) mixmap_->set_input(mixmap_keys::obj(1, 1, 0), id, value);
    }
    // SFXObj_Music (MixMap 0x40000010 = state 0, object 1; CSTATEMGR_Base::CreateSFX 828DEA00 key rule) inputs from
    // SFXObj_Music::UpdateParams 824D1208: in5 = 0x7FFF while music really plays; in9 while a challenge's own song does (state 9);
    // in3 / in4 / in8 stay 0 in free skate (special audio state, XMP user music, end of event). Master (0x40000020) in1 = the user's
    // music volume x 32767. Written before the frame's tick.
    void set_music_inputs(bool playing, float music_volume, bool zone_inside = false, bool zone_latched = false, bool challenge_song = false, bool contest_loading = false) {
        std::lock_guard lock(mutex_);
        if (!mixmap_) return;
        constexpr auto music = mixmap_keys::obj(0, 1, 0);
        mixmap_->set_input(music, 5, playing ? 32767 : 0);
        mixmap_->set_input(music, 8, contest_loading ? 32767 : 0);
        mixmap_->set_input(music, 9, challenge_song ? 32767 : 0);
        // in0 = the music emitter zone's attenuation term, 32767 with no zone (the port places no music zones yet);
        // in1 / in2 (inside the zone's inner radius, latched) stay 0 outside zones (sounds-music-modes-tu3.md section 6).
        mixmap_->set_input(music, 0, 32767);
        mixmap_->set_input(music, 1, zone_inside ? 32767 : 0);  // inside a music zone's inner radius
        mixmap_->set_input(music, 2, zone_latched ? 32767 : 0); // latched once inside, cleared with no zone
        mixmap_->set_input(mixmap_keys::master, 1, static_cast<std::int32_t>(std::lround(std::clamp(music_volume, 0.f, 1.f) * 32767.f)));
    }
    // SFXObj_Music's volume of the music type `vol_type` (eMusicVolType 0..8, the mVol array CalcVolume indexes), 0..32767.
    std::int32_t music_volume_level(std::size_t vol_type) {
        std::lock_guard lock(mutex_);
        return mixmap_ ? mixmap_->level(mixmap_keys::obj(0, 1, 0), mixmap_keys::MUSIC_VOLUME.at(vol_type)) : 32767;
    }
    // The volume of a voice or of a cutscene's sound track (story_mix.hpp), 0..1; full without the game's mixer file, as the music.
    float story_volume(std::uint32_t object, std::size_t output) {
        std::lock_guard lock(mutex_);
        return mixmap_ ? static_cast<float>(mixmap_->level(mixmap_keys::obj(0, object), output)) / 32767.f : 1.f;
    }
    // Any MixMap object's current outputs (SFXObj GetVolumeFromMixer / GetAzimuthFromMixer / GetPitchFromMixer).
    // AudioSurfaceMap word `word` (0..17) of a material (0..142; the table's last row past 94).
    std::int32_t surface_map_word(std::uint32_t material, std::size_t word) const {
        const auto* row = assets_.material(material);
        return row && word < row->size() ? (*row)[word] : 0;
    }
    // The primary truck's (wheel 0) surface id from the last update (TU3 sub_824C82A8; 14 = no contact).
    std::int32_t primary_surface() const { std::lock_guard lock(mutex_); return previous_surfaces_[0]; }
    std::int32_t mix_level(std::uint32_t key, std::size_t id) { std::lock_guard lock(mutex_); return mixmap_ ? mixmap_->level(key, id) : 0; }
    std::int32_t mix_raw(std::uint32_t key, std::size_t id) { std::lock_guard lock(mutex_); return mixmap_ ? mixmap_->raw(key, id) : 0; }
    std::int32_t mix_pitch(std::uint32_t key, std::size_t id) { std::lock_guard lock(mutex_); return mixmap_ ? mixmap_->pitch_4096(key, id) : 4096; }
    void mix_input(std::uint32_t key, std::size_t id, std::int32_t value) { std::lock_guard lock(mutex_); if (mixmap_) mixmap_->set_input(key, id, value); }
    // ==== volume sliders ==== a frame of the held game (pause menu, menus: no game tick, so no update()): the MixMap alone,
    // with the inputs as they stand. TU3's AudioSystem::Update 0x82485190 runs every frame whatever the game is doing, so its
    // mixer carries the Options sliders (Master inputs 1 / 2) to the music and the world at once; the gameplay objects' own
    // updates wait for the next tick, as their inputs do not change while the game stands.
    void held_tick(float dt) {
        std::lock_guard lock(mutex_);
        if (mixmap_) mixmap_->tick(std::isfinite(dt) && dt > 0.f ? std::min(dt, 0.1f) : 1.f / 60.f);
    }
    void mix_input_f32(std::uint32_t key, std::size_t id, float value) { std::lock_guard lock(mutex_); if (mixmap_) mixmap_->set_input_f32(key, id, value); }
    std::string music_explain(std::size_t vol_type) {
        std::lock_guard lock(mutex_);
        return mixmap_ ? mixmap_->explain(mixmap_keys::obj(0, 1, 0), mixmap_keys::MUSIC_VOLUME.at(vol_type)) : std::string();
    }
    std::string contacts_explain(std::size_t output) {
        std::lock_guard lock(mutex_);
        return mixmap_ ? mixmap_->explain(mixmap_keys::obj(1, 1, 0), output) : std::string();
    }
    std::string explain(std::uint32_t key, std::size_t output, int depth = 6) {
        std::lock_guard lock(mutex_);
        return mixmap_ ? mixmap_->explain(key, output, depth) : std::string();
    }
    // CheckForJumpsAndLands clears the take-off (0), landing (1) and landing-material (6) triggers every frame.
    void contacts_clear_triggers() {
        std::lock_guard lock(mutex_);
        if (!mixmap_) return;
        for (const std::size_t id : {0u, 1u, 6u}) mixmap_->set_input(mixmap_keys::obj(1, 1, 0), id, 0);
    }
    CollisionMixOutput contacts_current_mix_output(std::size_t level_output) {
        std::lock_guard lock(mutex_);
        CollisionMixOutput out{0, 4096, 0.f};
        if (!mixmap_) return out;
        constexpr auto key = mixmap_keys::obj(1, 1, 0);
        out.level = mixmap_->level(key, level_output);
        out.pitch = mixmap_->pitch_4096(key, 1);
        out.pan_degrees = static_cast<float>(mixmap_->raw(key, 0)) * (360.f / 65535.f);
        out.environment_send = mixmap_->level(key, 21);
        return out;
    }

    CollisionMixOutput offboard_mix_output(std::size_t level_output) {
        std::lock_guard lock(mutex_);
        CollisionMixOutput out{0, 4096, 0.f};
        if (!mixmap_) return out;
        constexpr auto key = mixmap_keys::obj(1, 9, 0);
        out.level = mixmap_->level(key, level_output);
        out.pitch = mixmap_->pitch_4096(key, 1);
        out.pan_degrees = static_cast<float>(mixmap_->raw(key, 0)) * (360.f / 65535.f);
        return out;
    }
    template<class Visitor> void with_mixmap(Visitor&& visitor) {
        std::lock_guard lock(mutex_);
        if (mixmap_) visitor(*mixmap_);
    }

    bool hollow_surface(std::uint32_t audio_surface_tag) const {
        const auto tag = audio_surface_tag & 0x7fu;
        const std::uint32_t material_id = tag == 0 ? 143u : tag - 1u;
        const auto* row = assets_.material(material_id);
        return row && (*row)[2] != 0;
    }

    std::int32_t contact_material_kind(std::uint32_t audio_surface_tag) const {
        const auto tag = audio_surface_tag & 0x7fu;
        const std::uint32_t material_id = tag == 0 ? 143u : tag - 1u;
        const auto* row = assets_.material(material_id);
        return row ? (*row)[5] : 0;
    }

    bool output_failed() const { return output_ ? output_->failed() : engine_ && rwac::AudioEngine::get().output_failed(); }
    const std::vector<std::string>& unresolved_members() const { return assets_.unresolved_members; }
    struct Stats {
        std::uint64_t bound_trucks{}, active_trucks{}, grain_starts{}, rendered_blocks{}, nonzero_blocks{};
        std::uint64_t update_calls{}, grounded_updates{}, tagged_updates{}, eligible_updates{};
        std::array<std::uint32_t, 2> last_tags{};
        std::array<bool, 2> last_grounded{};
        std::size_t voices{};
        float peak{}, last_speed{};
        float mixmap_gain_a{}, mixmap_gain_b{}, mixmap_pitch{1.f};
        float turn_intensity{}, brake_intensity{}, player_gain_a{}, player_gain_b{};
        float peak_brake_intensity{}, min_braking_gain_a{1.f};
        float peak_turn_intensity{}, peak_player_gain_b{};
        bool has_mixmap_board{}, has_mixmap_physics{};
        bool mixmap_zero_level{};
        bool last_grinding{}, output_failed{};
    };
    Stats stats() const {
        std::lock_guard lock(mutex_);
        Stats result{};
        result.bound_trucks = bound_trucks_;
        result.rendered_blocks = rendered_blocks_;
        result.nonzero_blocks = nonzero_blocks_;
        result.update_calls = update_calls_;
        result.grounded_updates = grounded_updates_;
        result.tagged_updates = tagged_updates_;
        result.eligible_updates = eligible_updates_;
        result.last_tags = last_tags_;
        result.last_grounded = last_grounded_;
        result.peak = peak_;
        result.last_speed = last_speed_;
        result.mixmap_gain_a = last_mixmap_gain_a_;
        result.mixmap_gain_b = last_mixmap_gain_b_;
        result.mixmap_pitch = last_mixmap_pitch_;
        result.turn_intensity = last_turn_intensity_;
        result.brake_intensity = last_brake_intensity_;
        result.player_gain_a = last_player_gain_a_;
        result.player_gain_b = last_player_gain_b_;
        result.peak_brake_intensity = peak_brake_intensity_;
        result.min_braking_gain_a = min_braking_gain_a_;
        result.peak_turn_intensity = peak_turn_intensity_;
        result.peak_player_gain_b = peak_player_gain_b_;
        result.has_mixmap_board = mixmap_board_controller_;
        result.has_mixmap_physics = mixmap_physics_controller_;
        result.mixmap_zero_level = mixmap_zero_level_;
        result.last_grinding = last_grinding_;
        result.output_failed = output_failed();
        if (engine_) { // the engine's mastered output (all its sounds) and the SkateBoard's rolling grain slots
            const auto& e = rwac::AudioEngine::get();
            result.rendered_blocks = e.frames_rendered();
            result.peak = e.peak();
            result.active_trucks = engine_rolling_slots_;
        }
        for (const auto& truck : trucks_) result.active_trucks += truck.bound ? 1u : 0u;
        for (const auto& truck : trucks_)
            for (const auto& player : truck.players) {
                result.voices += player.voices();
                result.grain_starts += player.starts();
            }
        return result;
    }
};

} // namespace skate3::viewer::audio
