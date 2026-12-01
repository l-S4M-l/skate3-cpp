// Adapted from Skate 3 Rust skate-audio player/rolling.rs (BoardSlide), GNU GPL v3;
// see docs/licenses/skate-audio-reference-GPL-3.0.txt
#pragma once
#include "aems_flip_audio.hpp"

namespace skate3::viewer::audio {

// RECOVERED (rolling.rs; FillSkaterData 827A2A60..2B14): the loose-board state is
// 1 (upside down, up_dot < -0.9) or 2 (on its side, |up_dot| < 0.1) while the rider
// is bailing or on foot, the deck touches (Collision 3475) and the deck material is
// below 94. INFERRED: up_dot is the deck up axis against world up (the retail pair
// of vectors is UNCERTAIN in the spec).
inline std::uint32_t loose_board_state(bool bail_or_on_foot, bool deck_contact, std::int32_t deck_material, float up_dot) {
    if (!(bail_or_on_foot && deck_contact && deck_material < 94)) return 0;
    if (up_dot < std::bit_cast<float>(0xBF666666u)) return 1;
    if (up_dot < std::bit_cast<float>(0x3DCCCCCDu) && up_dot > std::bit_cast<float>(0xBDCCCCCDu)) return 2;
    return 0;
}

// board_scrapes.abk c_board_slide (owner holder +1884): posted (CheckForBoardSlide 824CB3C8)
// while the loose-board state is set, redelivered every frame (UpdateBoardSlide 824CB4C0),
// released when it clears. RECOVERED from db.big: eEQ tweak F2B44F93BD91662E = 7,
// aud_general/boardslide 9635B780C7472A6E = 15 km/h, level words 662CEE73D2E3FE2F (mode 1)
// and AB87C3D1EDDDDCBC (mode 2) = 15000.
class AemsBoardSlideAudio {
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch patch_;
    std::array<std::int32_t, 28> packet_{};
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f};
    bool posted_{}, reported_pcm_{};
    std::uint32_t blocks_{}, mode_{};
    std::uint64_t posts_{}, releases_{};
    float peak_{};

    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        voices_.render(block);
        if (++blocks_ % 6u == 0u) {
            try { patch_.walk(voices_); }
            catch (const std::exception& e) { std::cerr << "AEMS_BOARD_SLIDE runtime failed: " << e.what() << '\n'; throw; }
        }
        for (const float sample : block) peak_ = std::max(peak_, std::abs(sample));
        if (!reported_pcm_ && peak_ > 0.f) {
            reported_pcm_ = true;
            std::cout << "AEMS_BOARD_SLIDE PCM active peak=" << peak_ << '\n';
        }
    }
public:
    AemsBoardSlideAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& decoded, float gain)
        : bank_([&] {
              skate3::assets::BigArchive archive(audiofiles);
              const auto* entry = archive.find("data/audio/board_scrapes.abk");
              if (!entry) throw std::runtime_error("audiofiles.big has no board_scrapes.abk");
              return archive.read(*entry);
          }()), samples_(load_aems_flip_samples(bank_, decoded, 0)), voices_(samples_, gain),
          patch_(bank_, "c_board_slide", 0), base_gain_(std::clamp(gain, 0.f, 1.f)) {
        patch_.use_engine(audiofiles, "data/audio/board_scrapes.abk");
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(base_gain_ * user_gain_);
    }
    // mix: SkateBoard raw(0), pitch(23), level(24), filter(25), filter(26), level(27); speed m/s.
    void update(std::uint32_t loose, float ground_speed, const std::array<std::int32_t, 6>& mix) {
        std::lock_guard lock(mutex_);
        if (!posted_) {
            if (loose == 0) return;
            packet_.fill(0);
            packet_[2] = 4096; packet_[4] = 25000; packet_[8] = 7; packet_[10] = loose == 2 ? 1 : 0;
            patch_.post(packet_); posted_ = patch_.active(); mode_ = loose;
            if (posted_) {
                ++posts_;
                std::cout << "AEMS_BOARD_SLIDE post loose=" << loose << " speed=" << ground_speed << '\n';
            }
        } else if (loose == 0) {
            patch_.release(); posted_ = false; ++releases_;
            std::cout << "AEMS_BOARD_SLIDE release\n";
            return;
        }
        if (!posted_) return;
        packet_[0] = 32767;
        packet_[1] = std::clamp(mix[0], 0, 65535);
        packet_[2] = std::clamp(mix[1], 0, 8192);
        const float speed = std::clamp((ground_speed - 0.5f) / 15.f * 3.6f, 0.f, 1.f);
        packet_[3] = std::clamp(static_cast<std::int32_t>(std::trunc(speed * 10000.f)), 0, 10000);
        packet_[4] = std::clamp(mix[3], 0, 25000);
        packet_[5] = std::clamp(mix[4], 0, 25000);
        packet_[6] = std::clamp(mix[5], 0, 32767);
        packet_[7] = std::clamp(mix[2], 0, 32767);
        packet_[11] = 15000;
        patch_.redeliver(packet_);
    }
    bool output_failed() const { return output_ && output_->failed(); }
    bool pcm_active() const { std::lock_guard lock(mutex_); return reported_pcm_; }
    float peak() const { std::lock_guard lock(mutex_); return peak_; }
    std::uint64_t posts() const { return posts_; }
    std::uint64_t releases() const { return releases_; }
};

} // namespace skate3::viewer::audio
