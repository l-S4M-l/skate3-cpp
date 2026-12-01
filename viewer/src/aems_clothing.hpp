// TU3 SFXObj_Clothing AEMS voices (MixMap object state 1 / 6 = 0x40010060), RECOVERED (research notes
// side-session-notes/.../sounds-body-tu3.md; matches skate-audio player/clothing.rs, GPL-3.0-only, license in
// docs/licenses/skate-audio-reference-GPL-3.0.txt):
//  * Body slide, CheckForBodySlides 824DC0E8 / GetBodySlideInfo 824DC2B0 / UpdateBodySlides 824DC578: `c_body_slide`
//    (Bodyslide.abk, ctor 824B7070, 12 words). Sliding = any of the six body-region slide speeds non-zero; speed word =
//    trunc(|COM v| / 4.5 x 1000); type = AudioSurfaceMap word 10 of the slide surface (region 0, overridden by 1, else the
//    first of 2..5 with a tag; none -> 2; the face flag CTL +593 -> 4). Posted above speed 350, released at or below 150
//    or with no sliding region. Ctor w3 speed 0..1000, w4 25000, w8 type 0..4, w9 bail, w11 eEQChain 7.
//    Update: w0 0x7FFF, w1 az raw(0), w2 pitch(6), w3 speed, w7 level(5), w8 type, w9 bail, w10 = trunc(body speed / 8 x
//    1000) 0..1000.
//  * Cloth falls, HandleFalls 824DBF10 / UpdateFalls 824DCA48: `c_cloth_falls` (Foley_Cloth.abk, ctor 824B72D8, 10
//    words) posted on the bail's rising edge (CTL +676) with w3 = trunc(body speed / 5 x 1000), released at the end of
//    the bail (+677) or when the bail flag drops. Level kept = max of that and trunc(limb speed / 5 x 1000).
//    Ctor w3, w4 25000, w9 eEQChain 5. Update: w0 0x7FFF, w1 az raw(0), w2 pitch(1), w3 level, w7 level(2).
//  Tuning: db.big aud_collisions `default` (350 / 150 / 4.5 / 8.0, low-half keys 8B89D0F2 / 187E1571 / D02DBBC3 /
//  82CF7255) and aud_clothing `default` (5.0, 150FE838). The eEQChain words 7 / 5 are not in any aud_ class (Rust
//  defaults). HOST: the end-of-bail flag (+677) is not published by the port; release happens when the bail flag drops.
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
#include <tuple>
#include <vector>

namespace skate3::viewer::audio {

struct ClothingTuning {
    float falls_divisor{5.f}, slide_divisor{4.5f}, slide_body_divisor{8.f};
    std::int32_t slide_start{350}, slide_hold{150}, falls_eq{5}, slide_eq{7};
};

inline ClothingTuning load_clothing_tuning(const std::filesystem::path& db_big) {
    ClothingTuning t;
    const auto db_shared = assets::shared_attrib_database(db_big); const auto& db = *db_shared;
    const auto read = [&](const char* cls, std::uint32_t low) -> const assets::AttribValue* {
        const auto* c = db.find_collection(cls, "default");
        if (!c) return nullptr;
        for (const auto& f : db.resolve_all(*c)) if (f.value && static_cast<std::uint32_t>(f.value->field) == low) return f.value;
        return nullptr;
    };
    if (const auto* v = read("aud_collisions", 0x8B89D0F2u)) t.slide_start = v->as_int32();
    if (const auto* v = read("aud_collisions", 0x187E1571u)) t.slide_hold = v->as_int32();
    if (const auto* v = read("aud_collisions", 0xD02DBBC3u)) t.slide_divisor = v->as_float();
    if (const auto* v = read("aud_collisions", 0x82CF7255u)) t.slide_body_divisor = v->as_float();
    if (const auto* v = read("aud_clothing", 0x150FE838u)) t.falls_divisor = v->as_float();
    return t;
}

// The port's per-frame inputs (TU3 SFXCTL_PlayerPhysics fields named in the comments).
struct ClothingFrame {
    bool bail{};                         // +676
    float com_speed{};                   // +212 (|COM v|, m/s)
    float body_speed{};                  // +328 (|angular velocity| of part 23)
    float limb_speed{};                  // +672 (0.25 x the four limbs' speeds against the COM)
    std::array<float, 6> slide{};        // +528..+548 region slide speeds
    std::array<std::uint32_t, 6> tag{};  // +560..+580 region surface tags (1-based, 0 = none)
    bool face{};                         // +593 (specific point 1 in contact)
};
// Clothing MixMap outputs the two classes read.
struct ClothingMix { std::int32_t azimuth{}, falls_pitch{4096}, falls_level{}, slide_level{}, slide_pitch{4096}; };

class AemsClothingAudio {
    struct Bank {
        std::vector<std::uint8_t> bytes;
        std::vector<AemsTrickPcm> samples;
        AemsFlipVoiceMixer voices;
        AemsFlipPatch patch;
        Bank(std::vector<std::uint8_t> b, const std::filesystem::path& decoded, float gain, const char* cls)
            : bytes(std::move(b)), samples(load_aems_flip_samples(bytes, decoded, 0)), voices(samples, gain), patch(bytes, cls, 0) {}
    };
    static std::vector<std::uint8_t> read_bank(const std::filesystem::path& audiofiles, const char* name) {
        skate3::assets::BigArchive archive(audiofiles);
        const auto* entry = archive.find(std::string("data/audio/") + name);
        if (!entry) throw std::runtime_error(std::string("audiofiles.big has no ") + name);
        return archive.read(*entry);
    }
    Bank slide_, falls_;
    std::array<std::int32_t, 28> slide_packet_{}, falls_packet_{};
    ClothingTuning tuning_;
    std::function<std::int32_t(std::uint32_t)> surface_word10_;
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float base_gain_{}, user_gain_{1.f};
    bool was_bail_{}, reported_pcm_{}, slide_failed_{}, falls_failed_{};
    std::int32_t falls_level_{};
    std::uint32_t blocks_{}, debug_walks_{};
    std::uint64_t slide_posts_{}, falls_posts_{};

    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        slide_.voices.render(block);
        falls_.voices.render(block);
        if (++blocks_ % 6u == 0u) {
            try { slide_.patch.walk(slide_.voices); } catch (const std::exception& e) { if (!slide_failed_) std::cout << "AEMS_CLOTHING body_slide walk failed: " << e.what() << '\n'; slide_failed_ = true; slide_.patch.release(); }
            try { falls_.patch.walk(falls_.voices); } catch (const std::exception& e) { if (!falls_failed_) std::cout << "AEMS_CLOTHING cloth_falls walk failed: " << e.what() << '\n'; falls_failed_ = true; falls_.patch.release(); }
            static const bool debug = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_AEMS_DEBUG") == 0 && v; std::free(v); return on; }();
            if (debug && debug_walks_ < 12 && (slide_.patch.active() || falls_.patch.active())) {
                ++debug_walks_;
                for (auto* b : {&slide_, &falls_}) {
                    if (!b->patch.active()) continue;
                    std::cout << "AEMS_CLOTHING_DEBUG " << (b == &slide_ ? "slide" : "falls") << " payload";
                    for (const auto w : b->patch.debug_payload()) std::cout << ' ' << w;
                    std::cout << " | players";
                    for (const auto& p : b->patch.debug_players()) std::cout << " [" << p[0] << ',' << p[1] << ',' << p[2] << ',' << p[3] << ',' << p[4] << ']';
                    std::cout << " | functions " << b->patch.function_state_count() << " globals " << b->patch.global_read_count();
                    std::cout << " | inputs";
                    for (const auto& player : b->patch.debug_player_inputs()) {
                        std::cout << " {";
                        for (const auto& [id, value] : player) std::cout << ' ' << id << '=' << value;
                        std::cout << " }";
                    }
                    std::cout << " | global reads";
                    for (const auto& [at, key] : b->patch.debug_global_reads()) std::cout << ' ' << std::hex << key << std::dec << '@' << at;
                    std::cout << '\n';
                }
            }
        }
        float peak = 0.f;
        for (const float s : block) peak = std::max(peak, std::abs(s));
        max_peak_ = std::max(max_peak_, peak);
        if (!reported_pcm_ && peak > 0.f) { reported_pcm_ = true; std::cout << "AEMS_CLOTHING PCM active peak=" << peak << '\n'; }
    }
    float max_peak_{};
    static std::int32_t word(float x) {
        if (!std::isfinite(x)) return 0;
        return static_cast<std::int32_t>(std::clamp(std::trunc(x), -2147483520.f, 2147483520.f));
    }
    // GetBodySlideInfo 824DC2B0: (type, speed word, sliding).
    std::tuple<std::int32_t, std::int32_t, bool> slide_info(const ClothingFrame& f) const {
        bool sliding = false, flagged = false;
        std::uint32_t tag = 0;
        for (std::size_t part = 0; part < 6; ++part) {
            if (!(std::abs(f.slide[part]) > 0.f)) continue;
            sliding = true;
            if (f.face) flagged = true;
            if (f.tag[part] != 0 && (part < 2 || tag == 0)) tag = f.tag[part];
        }
        const auto speed = word(f.com_speed / tuning_.slide_divisor * 1000.f);
        constexpr std::uint32_t kNoMaterial = 143;
        const std::uint32_t material = tag >= 1 && tag <= kNoMaterial + 1 ? std::min(tag - 1, kNoMaterial) : kNoMaterial;
        const std::int32_t type = material == kNoMaterial ? 2 : flagged ? 4 : (surface_word10_ ? surface_word10_(material) : 2);
        return {type, speed, sliding};
    }
public:
    // `surface_word10(material)` = AudioSurfaceMap word 10 of a material (0..142).
    AemsClothingAudio(const std::filesystem::path& audiofiles, const std::filesystem::path& body_slide_decoded,
                      const std::filesystem::path& cloth_decoded, const std::filesystem::path& db_big,
                      std::function<std::int32_t(std::uint32_t)> surface_word10, float gain)
        : slide_(read_bank(audiofiles, "Bodyslide.abk"), body_slide_decoded, gain, "c_body_slide"),
          falls_(read_bank(audiofiles, "Foley_Cloth.abk"), cloth_decoded, gain, "c_cloth_falls"),
          tuning_(load_clothing_tuning(db_big)), surface_word10_(std::move(surface_word10)), base_gain_(std::clamp(gain, 0.f, 1.f)) {
        slide_.patch.use_engine(audiofiles, "data/audio/Bodyslide.abk");
        falls_.patch.use_engine(audiofiles, "data/audio/Foley_Cloth.abk");
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
        std::cout << "AEMS_CLOTHING tuning slide start " << tuning_.slide_start << " hold " << tuning_.slide_hold << " /" << tuning_.slide_divisor
                  << " body /" << tuning_.slide_body_divisor << ", cloth falls /" << tuning_.falls_divisor << '\n';
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        slide_.voices.set_user_gain(base_gain_ * user_gain_);
        falls_.voices.set_user_gain(base_gain_ * user_gain_);
    }
    // Process (824DBB68, before the MixMap tick in TU3) and update (824DCB98) in one call after the tick.
    void update(const ClothingFrame& f, const ClothingMix& mix) {
        std::lock_guard lock(mutex_);
        // HandleFalls 824DBF10
        const float k = 1.f / tuning_.falls_divisor;
        const auto body = word(k * f.body_speed * 1000.f), limbs = word(f.limb_speed * k * 1000.f);
        falls_level_ = std::max(body, limbs);
        if (falls_.patch.active()) {
            if (!f.bail) { falls_.patch.release(); std::cout << "AEMS_CLOTHING cloth_falls release (output peak so far " << max_peak_ << ")\n"; }
        } else if (f.bail && !was_bail_) {
            falls_packet_.fill(0);
            falls_packet_[3] = std::clamp(body, 0, 1000);
            falls_packet_[4] = 25000;
            falls_packet_[9] = std::clamp(tuning_.falls_eq, 0, 0x7FFF);
            falls_.patch.post(falls_packet_);
            if (falls_.patch.active()) { ++falls_posts_; std::cout << "AEMS_CLOTHING cloth_falls post level=" << falls_packet_[3] << " mix level2=" << mix.falls_level << " pitch1=" << mix.falls_pitch << '\n'; }
        }
        was_bail_ = f.bail;
        // CheckForBodySlides 824DC0E8
        const auto [type, speed, sliding] = slide_info(f);
        if (slide_.patch.active()) {
            if (!(speed > tuning_.slide_hold && sliding)) { slide_.patch.release(); std::cout << "AEMS_CLOTHING body_slide release speed=" << speed << " sliding=" << sliding << '\n'; }
        } else if (sliding && speed > tuning_.slide_start) {
            slide_packet_.fill(0);
            slide_packet_[3] = std::clamp(speed, 0, 1000);
            slide_packet_[4] = 25000;
            slide_packet_[8] = std::clamp(type, 0, 4);
            slide_packet_[9] = f.bail ? 1 : 0;
            slide_packet_[11] = std::clamp(tuning_.slide_eq, 0, 0x7FFF);
            slide_.patch.post(slide_packet_);
            if (slide_.patch.active()) { ++slide_posts_; std::cout << "AEMS_CLOTHING body_slide post speed=" << speed << " type=" << type << " mix level5=" << mix.slide_level << " pitch6=" << mix.slide_pitch << '\n'; }
        }
        // UpdateBodySlides 824DC578
        if (slide_.patch.active()) {
            slide_packet_[0] = 0x7FFF;
            slide_packet_[1] = std::clamp(mix.azimuth, 0, 0xFFFF);
            slide_packet_[2] = std::clamp(mix.slide_pitch, 0, 0x2000);
            slide_packet_[3] = std::clamp(speed, 0, 1000);
            slide_packet_[7] = std::clamp(mix.slide_level, 0, 0x7FFF);
            slide_packet_[8] = std::clamp(type, 0, 4);
            slide_packet_[10] = std::clamp(word(f.body_speed / tuning_.slide_body_divisor * 1000.f), 0, 1000);
            slide_packet_[9] = f.bail ? 1 : 0;
            slide_.patch.redeliver(slide_packet_);
        }
        // UpdateFalls 824DCA48
        if (falls_.patch.active()) {
            falls_packet_[1] = std::clamp(mix.azimuth, 0, 0xFFFF);
            falls_packet_[2] = std::clamp(mix.falls_pitch, 0, 0x2000);
            falls_packet_[3] = std::clamp(falls_level_, 0, 1000);
            falls_packet_[0] = 0x7FFF;
            falls_packet_[7] = std::clamp(mix.falls_level, 0, 0x7FFF);
            falls_.patch.redeliver(falls_packet_);
        }
    }
    bool output_failed() const { return output_ && output_->failed(); }
    bool pcm_active() const { std::lock_guard lock(mutex_); return reported_pcm_; }
    std::uint64_t slide_posts() const { return slide_posts_; }
    std::uint64_t falls_posts() const { return falls_posts_; }
};

} // namespace skate3::viewer::audio
