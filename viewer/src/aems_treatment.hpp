// TU3 Class_Treatment (Treatments.abk; owner = the Treatments MixMap object state 1 / 7 = 0x40010070), RECOVERED
// (skate-audio player/treatment.rs, GPL-3.0-only, license in docs/licenses/skate-audio-reference-GPL-3.0.txt; TU3
// process sub_824DD408 / constructor sub_824B0080 / update sub_824DD6F0):
//  * one packet posted for the local player's life (never released) that streams the air words; its program plays the
//    pre-landing treatment (retail: streams start ~230 ms before touchdown) and the teleport crackle (the TV static of
//    the session marker's Go To Marker hold: cMsgTeleportEffectAmount 0xFAF37902 -> VisualDirector packet B+164 / B+168).
//  * ctor words: w1 32767, w4 4096, w5 25000, w10 500, w15..w17 the vault levels (class C1831BDB6CB1B1EA collection
//    EE7B8A8A893A4E30: 32F9111CBF746F34 7000, E4BC6FE030A553C4 28000, 1F11951C2AF58CC7 32767), w18 0, w19 / w20 local 1,
//    w21 8.
//  * update: w0 level(2), w3 raw(0), w4 pitch(1) 0..8192, w10 time scale x 500 (0..1000), w14 = !global 224 (1 in free
//    skate), w7 = air time x 1000, w8 = time until landing x 1000 (0..10000), w9 = jump height x 166.67 (0..1000),
//    w11 = 0 (B+16 writer not ported), w12 = teleport effect present, w13 = its amount x 10000 (kept when absent).
//  w9: the jump height is KnownAir's Air +200 (max y - start y; it went as 0 until 2026-12-06). The hall_of_meat_slo_mo companion is never
//  posted in free skate (Hall of Meat mode only) and is not ported.
#pragma once

#include "aems_flip_audio.hpp"
#include "skate3/assets/game_data.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace skate3::viewer::audio {

struct TreatmentFrame {
    float air_time{};            // +236 seconds in the air phase
    float until_landing{};       // +240 KnownAir predicted time until the landing (Air +184)
    float jump_height{};         // +260 (Air +200; 0 when unknown)
    float time_scale{1.f};       // +220
    bool teleport{};             // VisualDirector B+164 (a teleport amount this frame)
    float teleport_amount{};     // B+168
};
struct TreatmentMix { std::int32_t level2{}, raw0{}, pitch1{4096}; };

class AemsTreatmentAudio {
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch patch_;
    std::array<std::int32_t, 28> packet_{};
    std::array<std::int32_t, 3> levels_{7000, 28000, 32767};
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f}, max_peak_{};
    bool reported_pcm_{}, failed_{}, was_teleport_{};
    std::uint32_t blocks_{};

    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        if (++blocks_ % 6u == 0u && !failed_) {
            try { patch_.walk(voices_); }
            catch (const std::exception& e) { failed_ = true; std::cout << "AEMS_TREATMENT walk failed: " << e.what() << '\n'; }
        }
        float peak = 0.f;
        for (const float s : block) peak = std::max(peak, std::abs(s));
        max_peak_ = std::max(max_peak_, peak);
        if (!reported_pcm_ && peak > 0.f) { reported_pcm_ = true; std::cout << "AEMS_TREATMENT PCM active peak=" << peak << '\n'; }
    }
    static std::int32_t word(float x, std::int32_t lo, std::int32_t hi) {
        if (!std::isfinite(x)) return lo;
        return std::clamp(static_cast<std::int32_t>(std::clamp(std::trunc(x), -2147483520.f, 2147483520.f)), lo, hi);
    }
public:
    AemsTreatmentAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& decoded,
                       const std::filesystem::path& db_big, float gain)
        : bank_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/Treatments.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no Treatments.abk");
              return archive.read(*entry);
          }()), samples_(load_aems_flip_samples(bank_, decoded, 0)), voices_(samples_, gain),
          patch_(bank_, "Class_Treatment", 0), base_gain_(std::clamp(gain, 0.f, 1.f)) {
        const auto db_shared = assets::shared_attrib_database(db_big); const auto& db = *db_shared;
        if (const auto* c = db.find_collection(0xC1831BDB6CB1B1EAull, 0xEE7B8A8A893A4E30ull)) {
            constexpr std::array<std::uint64_t, 3> keys{0x32F9111CBF746F34ull, 0xE4BC6FE030A553C4ull, 0x1F11951C2AF58CC7ull};
            for (std::size_t i = 0; i < keys.size(); ++i)
                if (const auto f = db.resolve_field(*c, keys[i]); f && f->value) levels_[i] = f->value->as_int32();
        }
        // sub_824B0080: the packet, posted once and held for the player's life.
        packet_[1] = 32767; packet_[4] = 4096; packet_[5] = 25000; packet_[10] = 500;
        for (std::size_t i = 0; i < 3; ++i) packet_[15 + i] = std::clamp(levels_[i], 0, 32767);
        packet_[18] = 0; packet_[19] = 1; packet_[20] = 1; packet_[21] = 8;
        patch_.use_engine(audiofiles, "data/audio/Treatments.abk");
        patch_.post(packet_);
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
        std::cout << "AEMS_TREATMENT levels " << levels_[0] << ' ' << levels_[1] << ' ' << levels_[2] << " posted=" << patch_.active() << '\n';
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(base_gain_ * user_gain_);
    }
    // sub_824DD6F0, once per frame after the MixMap tick.
    void update(const TreatmentFrame& f, const TreatmentMix& mix) {
        std::lock_guard lock(mutex_);
        if (!patch_.active()) return;
        packet_[0] = std::clamp(mix.level2, 0, 32767);
        packet_[3] = std::clamp(mix.raw0, 0, 65535);
        packet_[4] = std::clamp(mix.pitch1, 0, 8192);
        packet_[10] = word(f.time_scale * 500.f, 0, 1000);
        packet_[14] = 1;
        packet_[7] = word(f.air_time * 1000.f, 0, 10000);
        packet_[8] = word(f.until_landing * 1000.f, 0, 10000);
        float h = f.jump_height * std::bit_cast<float>(0x4326AAABu);
        if (-h >= 0.f) h = 0.f;
        if (1000.f - h < 0.f) h = 1000.f;
        packet_[9] = word(h, 0, 10000);
        packet_[12] = 0;
        packet_[11] = 0;
        if (f.teleport) {
            packet_[12] = 1;
            packet_[13] = word(f.teleport_amount * 10000.f, 0, 10000);
        }
        if (f.teleport != was_teleport_) {
            std::cout << "AEMS_TREATMENT teleport " << (f.teleport ? "on" : "off") << " amount=" << f.teleport_amount
                      << " (output peak so far " << max_peak_ << ")\n";
            was_teleport_ = f.teleport;
        }
        patch_.redeliver(packet_);
    }
    bool output_failed() const { return output_ && output_->failed(); }
    float max_peak() const { std::lock_guard lock(mutex_); return max_peak_; }
};

} // namespace skate3::viewer::audio
