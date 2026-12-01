// TU3 sidewalk seams / cracks: Class_Seams (Seams_Bank.abk), owner = the Cracks MixMap object state 1 / 4 = 0x40010040,
// RECOVERED (TU3 sub_824C1198 / sub_824C13D0 / sub_824C14C8 / sub_824C1698 / sub_824C1CA0 / sub_824C1DF8 / sub_824C1F18;
// skate-audio player/seams.rs, GPL-3.0-only, license in docs/licenses/skate-audio-reference-GPL-3.0.txt):
//  * one held 20-word packet per wheel (w1 32767, w4 4096, w5 25000, w10 = the wheel's seam surface 0..8 = AudioSurfaceMap
//    word 8, w11 soft wheels, w14 wheel, w19 eEQChain 8);
//  * process (once per console frame, 30 Hz): w7 := 0 everywhere; a wheel whose material changed fires a transition hit
//    (surface = word 9 + 5); else above the pattern's speed threshold the pattern trigger runs for axis 0 then 1:
//    the seam pattern of wheel 0 (wheel 3 while balancing / manual-braking before wheel 0's landed latch) selects the
//    record (class 7242F32831ED3332: default + 15 named patterns); mode 1 = grid: a wheel crossing a grid line (its world
//    position rotated by the record angle / (grid x scale), floored) fires, per axle one hit, after the record's minimum
//    frames since the other wheel's; mode 2 = distance: ground speed x 100 x dt accumulates, front pair at the spacing,
//    rear pair 50 later;
//  * hit: w9 single, w7 = 1 / 2 by the wheel's toggle (a change the program sees), w10 surface, w11 soft, Cracks in0 = 32767;
//  * update (every frame): w0 32767, w1 level(1) (level(6) on soft wheels), w2 level(5), w3 raw(0), w4 pitch(2), w5 / w6
//    filters 3 / 4, w8 = clamp01((v - 0.5) x 0.08) x 10000, w12 push planted, w13 record class, w15 |turn x 1000| slewed
//    100 per write, w16 record gain, w17 balancing or manual-braking, w18 record level; redelivered.
//  The Seams program calls the Common.abk Start_up_Play_ctl utility's rnd_call (random 0..9 globals pick among the eight
//  samples): it is posted once here on the same global table and function bus.
#pragma once

#include "aems_flip_audio.hpp"
#include "skate3/assets/game_data.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

namespace skate3::viewer::audio {

struct SeamPattern { float gain{}, grid_z{}, grid_x{}, speed_threshold{}, spacing{}, level{}; std::int32_t angle{}, cls{}, mode{}, min_frames{}; };

struct SeamsFrame {
    std::array<std::uint32_t, 4> material{143, 143, 143, 143}; // audio material 0..142, 143 = none
    std::array<std::array<float, 3>, 4> wheel_position{};
    std::array<std::uint32_t, 4> pattern{};                   // wheel line surface tag bits 12..15
    std::array<bool, 4> wheel_contact{};
    bool airborne{}, grinding{}, balance{}, manual_brake{}, soft_wheels{}, push_planted{};
    float ground_speed{}, turn{};
};
struct SeamsMix { std::int32_t level1{}, level6{}, level5{}, filter3{25000}, filter4{25000}, raw0{}, pitch2{4096}; };

class AemsSeamsAudio {
    static constexpr std::int32_t kIdleCell = 0x7FFFFFFF;
    std::vector<std::uint8_t> bank_, common_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    std::shared_ptr<std::unordered_map<std::uint64_t, std::int32_t>> globals_;
    std::shared_ptr<AemsFunctionBus> functions_;
    std::array<std::unique_ptr<AemsFlipPatch>, 4> packets_;
    std::unique_ptr<AemsFlipPatch> utility_;
    bool engine_{}; // Class_Seams plays on the audio engine
    std::array<std::array<std::int32_t, 28>, 4> words_{};
    std::array<SeamPattern, 16> patterns_{};
    float surface3_scale_{1.f};
    std::function<std::int32_t(std::uint32_t, std::size_t)> surface_word_;
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float gain_{}, user_gain_{1.f};
    std::uint32_t blocks_{};
    bool reported_pcm_{}, failed_{};
    // Seams state (sub_824C1198)
    std::array<bool, 4> toggle_{true, true, true, true};
    std::array<std::int32_t, 8> cells_{kIdleCell, kIdleCell, kIdleCell, kIdleCell, kIdleCell, kIdleCell, kIdleCell, kIdleCell};
    float front_{}, rear_{999.f};
    std::array<std::uint32_t, 4> prev_material_{143, 143, 143, 143};
    bool latch_{}, landed0_{}, prev0_{}, cracks_{};
    std::uint32_t air0_{};
    std::int32_t frame_{}, turn_{};
    std::array<std::int32_t, 4> last_{};
    SeamPattern record_{};
    float clock_{};
    std::uint64_t hits_{}, transitions_{};

    std::int32_t surface(const SeamsFrame& f, std::size_t wheel, bool transition) const {
        const auto m = f.material[wheel];
        if (m >= 143 || !surface_word_) return 0;
        return transition ? surface_word_(m, 9) + 5 : surface_word_(m, 8);
    }
    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        if (++blocks_ % 6u == 0u && !failed_) {
            try {
                if (utility_) utility_->walk(voices_);
                for (auto& p : packets_) if (p) p->walk(voices_);
            } catch (const std::exception& e) { failed_ = true; std::cout << "AEMS_SEAMS walk failed: " << e.what() << '\n'; }
        }
        if (!reported_pcm_) {
            float peak = 0.f;
            for (const float s : block) peak = std::max(peak, std::abs(s));
            if (peak > 0.f) { reported_pcm_ = true; std::cout << "AEMS_SEAMS PCM active peak=" << peak << '\n'; }
        }
    }
    void fire(const SeamsFrame& f, std::size_t wheel, bool single, bool transition) {
        auto& w = words_[wheel];
        w[9] = single ? 1 : 0;
        w[7] = toggle_[wheel] ? 1 : 2;
        w[10] = std::clamp(surface(f, wheel, transition), 0, 8);
        w[11] = f.soft_wheels ? 1 : 0;
        toggle_[wheel] = !toggle_[wheel];
        cracks_ = true;
        ++hits_;
        transitions_ += transition ? 1u : 0u;
        if (hits_ <= 24)
            std::cout << "AEMS_SEAMS hit wheel=" << wheel << " surface=" << w[10] << " single=" << single << " transition=" << transition
                      << " pattern_class=" << record_.cls << " mode=" << record_.mode << '\n';
    }
    bool crossed(const SeamsFrame& f, std::size_t wheel, std::size_t axis) {
        if (f.airborne || f.grinding) return false;
        float scale = 1.f;
        if (surface(f, wheel, false) == 3 && record_.cls == 10) scale = surface3_scale_;
        const float a = static_cast<float>(record_.angle) * std::bit_cast<float>(0x3C8EFA35u);
        const float c = static_cast<float>(std::cos(static_cast<double>(a))), s = static_cast<float>(std::sin(static_cast<double>(a)));
        const auto& p = f.wheel_position[wheel];
        const float value = axis == 0 ? c * p[0] - s * p[2] : c * p[2] + s * p[0];
        const float grid = axis == 0 ? record_.grid_x : record_.grid_z;
        const float v = static_cast<float>(std::floor(static_cast<double>(value / (grid * scale))));
        const std::int32_t cell = std::isnan(v) ? 0 : static_cast<std::int32_t>(std::clamp(v, -2147483520.f, 2147483520.f));
        auto& slot = cells_[wheel + 4 * axis];
        if (slot == cell) return false;
        slot = cell;
        return true;
    }
    void trigger(const SeamsFrame& f, std::size_t axis, float dt) {
        const bool manual = f.balance || f.manual_brake;
        const auto p = manual && !landed0_ ? f.pattern[3] : f.pattern[0];
        if (p == 0 || p >= patterns_.size() || patterns_[p].mode == 0) {
            if (p != 0 && p < patterns_.size()) record_ = patterns_[p];
            for (auto& w : words_) w[13] = 0;
            return;
        }
        record_ = patterns_[p];
        if (++frame_ > 32767) { frame_ = 0; last_.fill(0); }
        const auto min = record_.min_frames;
        if (record_.mode == 1) {
            const bool c0 = crossed(f, 0, axis), c1 = crossed(f, 1, axis);
            const bool c2 = manual ? false : crossed(f, 2, axis), c3 = manual ? false : crossed(f, 3, axis);
            for (const auto [a, b] : {std::pair<std::size_t, std::size_t>{0, 1}, {2, 3}}) {
                const bool ca = a == 0 ? c0 : c2, cb = a == 0 ? c1 : c3;
                const bool both = ca && cb;
                if (ca) { if (frame_ - last_[b] > min) { fire(f, a, !both, false); last_[a] = frame_; } }
                else if (cb && frame_ - last_[a] > min) { fire(f, b, !both, false); last_[b] = frame_; }
            }
        } else if (record_.mode == 2 && !f.airborne && axis == 0) {
            const float d = f.ground_speed * 100.f * dt;
            front_ += d;
            if (rear_ <= 50.f) rear_ -= d;
            if (front_ > record_.spacing) { fire(f, 0, false, false); fire(f, 1, false, false); front_ = 0.f; rear_ = 50.f; }
            if (rear_ <= 0.f) { fire(f, 2, false, false); fire(f, 3, false, false); rear_ = 999.f; }
        }
    }
    // sub_824C14C8 after the create and the landed latch.
    void step(const SeamsFrame& f, float dt) {
        for (auto& w : words_) w[7] = 0;
        if (f.airborne) latch_ = false;
        bool fired = false;
        if (latch_)
            for (std::size_t wheel = 0; wheel < 4; ++wheel)
                if (prev_material_[wheel] != f.material[wheel]) { fire(f, wheel, false, true); fired = true; }
        prev_material_ = f.material;
        latch_ = true;
        if (!fired && f.ground_speed > record_.speed_threshold) { trigger(f, 0, dt); trigger(f, 1, dt); }
    }

public:
    AemsSeamsAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& decoded, const std::filesystem::path& db_big,
                   std::function<std::int32_t(std::uint32_t, std::size_t)> surface_word, float gain)
        : bank_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/Seams_Bank.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no Seams_Bank.abk");
              return archive.read(*entry);
          }()),
          common_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/Common.abk");
              return entry ? archive.read(*entry) : std::vector<std::uint8_t>{};
          }()),
          samples_(load_aems_flip_samples(bank_, decoded, 0)), voices_(samples_, gain),
          globals_(AemsFlipAudio::load_global_defaults(audiofiles)), functions_(std::make_shared<AemsFunctionBus>()),
          surface_word_(std::move(surface_word)), gain_(std::clamp(gain, 0.f, 1.f)) {
        // The pattern records (index 0 = `default`, 1..15 = the named patterns).
        const auto db_shared = assets::shared_attrib_database(db_big); const auto& db = *db_shared;
        constexpr std::uint64_t kClass = 0x7242F32831ED3332ull;
        static constexpr std::array<const char*, 15> names{"spidercrack", "square_2_x_2", "square_4_x_4", "square_8_x_8", "square_12_x_12",
            "square_24_x_24", "irregular_small", "irregular_medium", "irregular_large", "slats", "sidewalk", "brick_tile_random_size",
            "mini_tile", "special_1", "special_2"};
        for (std::size_t i = 0; i < 16; ++i) {
            const auto* c = db.find_collection(kClass, i == 0 ? assets::attrib_hash64("default") : assets::attrib_hash64(names[i - 1]));
            if (!c) continue;
            const auto value = [&](std::uint64_t k) { const auto f = db.resolve_field(*c, k); return f && f->value ? f->value : nullptr; };
            auto& p = patterns_[i];
            if (const auto* v = value(0x199170BB1C52EE64ull)) p.gain = v->as_float();
            if (const auto* v = value(0xD18F436B5764F260ull)) p.angle = v->as_int32();
            if (const auto* v = value(0x534B0A719762E2E8ull)) p.grid_z = v->as_float();
            if (const auto* v = value(0x107A78BA11A2B813ull)) p.grid_x = v->as_float();
            if (const auto* v = value(0x5FAD918A2DE5459Aull)) p.cls = v->as_int32();
            if (const auto* v = value(0xCA81764BF5A85E34ull)) p.mode = v->as_int32();
            if (const auto* v = value(0xDAE803A0CBD286D1ull)) p.min_frames = v->as_int32();
            if (const auto* v = value(0xF7BCA67F0A1FC92Eull)) p.speed_threshold = v->as_float();
            if (const auto* v = value(0xA3BC1976039FA00Aull)) p.spacing = v->as_float();
            if (const auto* v = value(0x2F29F40384863C8Cull)) p.level = v->as_float();
            if (i == 0) if (const auto* v = value(0x1911176187FB9B1Full)) surface3_scale_ = v->as_float();
        }
        if (!common_.empty()) {
            utility_ = std::make_unique<AemsFlipPatch>(common_, "Start_up_Play_ctl", 0, 0, globals_, functions_);
            engine_ = utility_->use_engine(audiofiles, "data/audio/Common.abk") && AemsFlipPatch(bank_, "Class_Seams", 0, 0).use_engine(audiofiles, "data/audio/Seams_Bank.abk");
            std::array<std::int32_t, 28> none{};
            utility_->post(none);
        }
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
        std::cout << "AEMS_SEAMS patterns:";
        for (std::size_t i = 1; i < 16; ++i) std::cout << ' ' << i << '=' << patterns_[i].mode << '/' << patterns_[i].grid_x << 'x' << patterns_[i].grid_z;
        std::cout << " surface3 scale " << surface3_scale_ << '\n';
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(gain_ * user_gain_);
    }
    // Once per game frame after the MixMap tick; returns the Cracks in0 to write before the next tick.
    std::int32_t update(const SeamsFrame& f, float dt, const SeamsMix& mix) {
        std::lock_guard lock(mutex_);
        if (!packets_[0]) { // sub_824C13D0: the four held packets
            for (std::size_t wheel = 0; wheel < 4; ++wheel) {
                auto& w = words_[wheel];
                w.fill(0);
                w[1] = 32767; w[4] = 4096; w[5] = 25000;
                w[10] = std::clamp(surface(f, wheel, false), 0, 8);
                w[11] = f.soft_wheels ? 1 : 0; w[14] = static_cast<std::int32_t>(wheel); w[19] = 8;
                packets_[wheel] = std::make_unique<AemsFlipPatch>(bank_, "Class_Seams", 0, 0, globals_, functions_);
                if (engine_) packets_[wheel]->use_engine({}, "data/audio/Seams_Bank.abk");
                packets_[wheel]->post(w);
            }
        }
        // Wheel 0's landed latch (the Contacts conditioner sub_82772FD8).
        const bool now = f.wheel_contact[0];
        if (!prev0_ && air0_ > 5) landed0_ = now;
        prev0_ = now;
        air0_ = now ? 0u : air0_ + 1u;
        // The console cadence: the process runs once per 30 Hz frame; a hit's w7 holds until the next call.
        clock_ += std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f;
        if (clock_ > 0.25f) clock_ = 1.f / 30.f;
        while (clock_ >= 1.f / 30.f) { clock_ -= 1.f / 30.f; step(f, 1.f / 30.f); }
        // sub_824C1F18
        const auto speed = std::clamp(static_cast<std::int32_t>(std::clamp((f.ground_speed - 0.5f) * std::bit_cast<float>(0x3DA3D70Au), 0.f, 1.f) * 10000.f), 0, 10000);
        const auto target = static_cast<std::int32_t>(std::clamp(f.turn * 1000.f, -2147483520.f, 2147483520.f));
        for (std::size_t wheel = 0; wheel < 4; ++wheel) {
            auto& w = words_[wheel];
            w[0] = 32767;
            w[1] = std::clamp(f.soft_wheels ? mix.level6 : mix.level1, 0, 32767);
            w[2] = std::clamp(mix.level5, 0, 32767);
            w[5] = std::clamp(mix.filter3, 0, 25000);
            w[6] = std::clamp(mix.filter4, 0, 25000);
            w[3] = std::clamp(mix.raw0, 0, 65536);
            w[4] = std::clamp(mix.pitch2, 0, 8192);
            w[8] = speed;
            w[11] = f.soft_wheels ? 1 : 0;
            turn_ = target > turn_ ? std::min(target, turn_ + 100) : std::max(target, turn_ - 100);
            w[15] = std::clamp(std::abs(turn_), 0, 1000);
            w[16] = std::clamp(static_cast<std::int32_t>(record_.gain * 32767.f), 0, 32767);
            w[17] = f.balance || f.manual_brake ? 1 : 0;
            w[18] = std::clamp(static_cast<std::int32_t>(record_.level * 32767.f), 0, 32767);
            w[12] = f.push_planted ? 1 : 0;
            w[13] = std::clamp(record_.cls, 0, 15);
            packets_[wheel]->redeliver(w);
        }
        const bool cracks = cracks_;
        cracks_ = false;
        return cracks ? 32767 : 0;
    }
    std::uint64_t hits() const { return hits_; }
    std::uint64_t transitions() const { return transitions_; }
};

} // namespace skate3::viewer::audio
