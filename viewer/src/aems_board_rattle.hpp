// TU3 board rattle on each push (SFXObj_SkateBoard's Rolling_Rattle_Class voice), RECOVERED:
//  * UpdateRolling 824C6198 (called from UpdateParams 824C6A78): on the PlayerPhysics push foot-strike event (CTL +0x14F,
//    the same one-frame event SFXObj_Clothing::HandleLegFoley 824DBBB8 plays its push-down Splice on), the previous rattle
//    instance is released (Csis::Class::Release, so its destructor envelope finishes it) and, when the primary truck's last
//    surface is a grain surface (SkateBoard +0x528[truck] = UpdateSurfaceType's flag: surfaces 1..6 and 9), a new one is
//    created by the Csis wrapper 824B0248 (class Rolling_Rattle_Class in Rolling_Rattles.abk, descriptor 8302D4F4):
//      w0 0, w1 0, w2 4096, w3 = trunc(clamp01(km/h / surface MaxSpeed) x 10000) clamp 0..10000, w4 = rattle surface
//      0..8, w5 0, w6 1, w7 0, w8 25000, w9 0, w10 0x7FFF, w11 = aud_senseofspeed `default` 0xC0483297_8CDED925 clamp
//      0..32767.
//    km/h = (PlayerPhysics mPlayerSpeed - 1.0) x 3.6 (constants 8231A844 = 1.0, 822F8628 = 3.6, 821161A0 = 10000.0).
//    The surface MaxSpeed is the current surface collection's field 0x12275AA8_AC4A63FB (grain class 0x7AB23C11_B6ADA2DE,
//    collection = SFXObj_SkateBoard::GetSurfaceKey 824C8370 by surface and wheel hardness).
//    Rattle surface (the 64-bit surface key at SkateBoard +0x2F8): asphalt smooth hard 1, concrete rough hard 2, concrete
//    smooth hard 3, wood ramp hard 4, concrete aggregate hard 5, anything else (asphalt rough, metal, soft wheels) 0.
//  * UpdateRattle 824C80C0 (ProcessUpdate, every frame while the instance exists), SkateBoard MixMap object 0x40010000:
//    w0 0x7FFF, w10 = level(6), w1 = azimuth raw(0) clamp 0..0xFFFF, w2 = pitch(3) clamp 0..0x2000, w7 = level(16),
//    w8 = frequency(14) clamp 0..25000, w9 = frequency(15) clamp 0..25000; then SetMemberDataFast.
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

struct BoardRattleTuning {
    // MaxSpeed (km/h) per surface 0..15, index 16 + surface for soft wheels; 0 = no collection / field.
    std::array<float, 32> max_kmh{};
    std::int32_t sos_word{};
};

// GetSurfaceKey 824C8370: the low half of the grain collection key by surface (1..6, 9) and wheel hardness.
inline std::uint32_t board_surface_collection_low(std::int32_t surface, bool soft) {
    switch (surface) {
    case 1: return soft ? 0x5BA9A6BAu : 0x4C02405Eu;
    case 2: return soft ? 0xBC2F39C2u : 0xA99A03C8u;
    case 3: return soft ? 0x0E327F8Fu : 0x2DABF98Cu;
    case 4: return soft ? 0xD427DA49u : 0x2E0B4943u;
    case 5: return soft ? 0x6ED9D8DAu : 0xF181FDB4u;
    case 6: return soft ? 0x34BAD599u : 0x241530E2u;
    case 9: return 0x0E1CD4CFu;
    default: return 0x2D7D2152u;
    }
}

inline BoardRattleTuning load_board_rattle_tuning(const std::filesystem::path& db_big) {
    constexpr std::uint64_t kGrainClass = 0x7AB23C11B6ADA2DEull, kMaxSpeed = 0x12275AA8AC4A63FBull, kSos = 0xC04832978CDED925ull;
    BoardRattleTuning t;
    const auto db_shared = assets::shared_attrib_database(db_big); const auto& db = *db_shared;
    for (int soft = 0; soft < 2; ++soft)
        for (std::int32_t s = 0; s < 16; ++s) {
            const auto low = board_surface_collection_low(s, soft != 0);
            for (const auto& c : db.collections()) {
                if (c.class_key != kGrainClass || static_cast<std::uint32_t>(c.key) != low) continue;
                if (const auto f = db.resolve_field(c, kMaxSpeed); f && f->value) t.max_kmh[static_cast<std::size_t>(soft * 16 + s)] = f->value->as_float();
                break;
            }
        }
    if (const auto* c = db.find_collection("aud_senseofspeed", "default"))
        if (const auto f = db.resolve_field(*c, kSos); f && f->value) t.sos_word = f->value->as_int32();
    return t;
}

// SkateBoard MixMap outputs UpdateRattle reads.
struct BoardRattleMix { std::int32_t azimuth{}, pitch{4096}, level6{}, level16{}, freq14{25000}, freq15{25000}; };

class AemsBoardRattleAudio {
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch rattle_;
    std::array<std::int32_t, 28> packet_{};
    BoardRattleTuning tuning_;
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f};
    bool reported_pcm_{}, grain_surface_{};
    std::uint32_t blocks_{};
    std::uint64_t posts_{};

    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        if (++blocks_ % 6u == 0u) rattle_.walk(voices_);
        if (!reported_pcm_) {
            float peak = 0.f;
            for (const float s : block) peak = std::max(peak, std::abs(s));
            if (peak > 0.f) { reported_pcm_ = true; std::cout << "AEMS_BOARD_RATTLE PCM active peak=" << peak << '\n'; }
        }
    }
public:
    AemsBoardRattleAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& decoded,
                         const std::filesystem::path& db_big, float gain)
        : bank_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/Rolling_Rattles.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no Rolling_Rattles.abk");
              return archive.read(*entry);
          }()), samples_(load_aems_flip_samples(bank_, decoded, 0)), voices_(samples_, gain),
          rattle_(bank_, "Rolling_Rattle_Class", 0), tuning_(load_board_rattle_tuning(db_big)),
          base_gain_(std::clamp(gain, 0.f, 1.f)) {
        rattle_.use_engine(audiofiles, "data/audio/Rolling_Rattles.abk");
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
        std::cout << "AEMS_BOARD_RATTLE tuning max km/h hard";
        for (std::int32_t s : {1, 2, 3, 4, 5, 6, 9}) std::cout << ' ' << s << '=' << tuning_.max_kmh[static_cast<std::size_t>(s)];
        std::cout << " sos=" << tuning_.sos_word << '\n';
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(base_gain_ * user_gain_);
    }
    // Once per frame after the MixMap tick. `surface` = the primary truck's surface id this frame (14 = none),
    // `push_strike` = the push foot-strike event, `speed` = PlayerPhysics mPlayerSpeed (m/s).
    void update(std::int32_t surface, bool soft_wheels, bool push_strike, float speed, const BoardRattleMix& mix) {
        std::lock_guard lock(mutex_);
        if (surface != 14) grain_surface_ = (surface >= 1 && surface <= 6) || surface == 9; // UpdateSurfaceType keeps it in the air
        if (push_strike) {
            if (rattle_.active()) rattle_.release();
            if (grain_surface_) {
                const auto s = static_cast<std::size_t>(std::clamp(surface == 14 ? 0 : surface, 0, 15)) + (soft_wheels ? 16u : 0u);
                const float max_kmh = tuning_.max_kmh[s];
                const float kmh = ((std::isfinite(speed) ? speed : 0.f) - 1.f) * 3.6f;
                const float x = max_kmh != 0.f ? std::clamp(kmh / max_kmh, 0.f, 1.f) : 0.f;
                std::int32_t rattle_surface = 0;
                if (!soft_wheels) switch (surface) { case 3: rattle_surface = 1; break; case 2: rattle_surface = 2; break;
                    case 4: rattle_surface = 3; break; case 5: rattle_surface = 4; break; case 6: rattle_surface = 5; break; default: break; }
                packet_.fill(0);
                packet_[2] = 4096;
                packet_[3] = std::clamp(static_cast<std::int32_t>(x * 10000.f), 0, 10000);
                packet_[4] = std::clamp(rattle_surface, 0, 8);
                packet_[6] = 1;
                packet_[8] = 25000;
                packet_[10] = 0x7FFF;
                packet_[11] = std::clamp(tuning_.sos_word, 0, 0x7FFF);
                rattle_.post(packet_);
                if (rattle_.active()) {
                    ++posts_;
                    std::cout << "AEMS_BOARD_RATTLE post kmh=" << kmh << " speed_word=" << packet_[3] << " surface=" << surface
                              << " rattle_surface=" << rattle_surface << '\n';
                }
            }
        }
        if (rattle_.active()) {
            packet_[0] = 0x7FFF;
            packet_[10] = std::clamp(mix.level6, 0, 0x7FFF);
            packet_[1] = std::clamp(mix.azimuth, 0, 0xFFFF);
            packet_[2] = std::clamp(mix.pitch, 0, 0x2000);
            packet_[7] = std::clamp(mix.level16, 0, 0x7FFF);
            packet_[8] = std::clamp(mix.freq14, 0, 25000);
            packet_[9] = std::clamp(mix.freq15, 0, 25000);
            rattle_.redeliver(packet_);
        }
    }
    bool output_failed() const { return output_ && output_->failed(); }
    bool pcm_active() const { std::lock_guard lock(mutex_); return reported_pcm_; }
    std::uint64_t posts() const { return posts_; }
};

} // namespace skate3::viewer::audio
