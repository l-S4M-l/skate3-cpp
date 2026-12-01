// Retail shoe AEMS owner: TU3 sub_824E9FD8 / sub_824EAEA8, constructor 824B73E0.
// Reference: skate-audio player/footsteps.rs (GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). All curve/tail/EQ values
// below are loaded from the owned db.big, with no synthesized tuning.
// Scope: two held shoe programs plus per-foot Splice surface/step slots.
// Stereo fold-down and env/eEQ shared routing remain host/parity gaps.
#pragma once
#include "aems_flip_audio.hpp"
#include "player_footstep_splice.hpp"

namespace skate3::viewer::audio {
inline constexpr std::uint32_t kPlayerFootstepMixKey = 0x40010090u;
struct PlayerFootstepFrame {
    bool local{true}, on_foot{}, footplant{}, jump_held{};
    std::array<bool, 2> foot_down{};
    std::array<std::uint32_t, 2> foot_material{143, 143};
    std::array<float, 2> foot_xz_speed{}, foot_vertical_speed{};
    float com_speed{}, footstep_strength{1.f};
    std::int32_t landing_bucket{1}, step_code{1};
};
struct PlayerFootstepCurve {
    std::array<float, 16> x{}, y{};
    std::int32_t word(float v) const {
        if (v < x[0]) return mixmap_trunc(y[0]);
        if (!(v < x[15])) return mixmap_trunc(y[15]);
        for (std::size_t i = 1; i < 16; ++i) if (v < x[i]) {
            const float dx = x[i] - x[i - 1];
            return mixmap_trunc(dx > 0.f ? std::fma((y[i] - y[i - 1]) / dx, v - x[i - 1], y[i - 1]) : y[i]);
        }
        return mixmap_trunc(y[0]);
    }
};
struct PlayerFootstepTuning {
    PlayerFootstepCurve walk, xz, vertical;
    std::array<std::int32_t, 6> tail{};
    std::int32_t eq_chain{};
    std::vector<std::int32_t> surfaces;
};
inline PlayerFootstepTuning load_player_footstep_tuning(const std::filesystem::path& db_big) {
    using namespace collision_asset_detail;
    const auto db_shared = skate3::assets::shared_attrib_database(db_big); const auto& db = *db_shared;
    const auto* owner = db.find_collection(0xC1831BDB6CB1B1EAull, 0x1ABD2984D7248589ull);
    if (!owner) throw std::runtime_error("db.big: missing retail OffBoard footstep tuning");
    const auto required = [&](const skate3::assets::AttribCollection* c, std::uint64_t field) {
        const auto* v = value(db, c, field);
        if (!v) throw std::runtime_error("db.big: missing required footstep field");
        return v;
    };
    const auto curve = [&](std::uint64_t field) {
        const auto bytes = required(owner, field)->raw;
        if (bytes.size() < 144) throw std::runtime_error("db.big: short PointNegGraphData16 footstep curve");
        PlayerFootstepCurve result;
        for (std::size_t i = 0; i < 16; ++i) {
            result.x[i] = aems_detail::f32(bytes, 16 + i * 4);
            result.y[i] = aems_detail::f32(bytes, 80 + i * 4);
        }
        return result;
    };
    PlayerFootstepTuning t;
    t.walk = curve(0xC3CD069BB1B16B58ull);
    t.xz = curve(0xCF844597AB96EAF8ull);
    t.vertical = curve(0x236311604A3C1FB5ull);
    const auto* tail = required(owner, 0x636464FBAD0D71A3ull);
    if (!tail->array || tail->array->items.size() != 6) throw std::runtime_error("db.big: invalid footstep tail");
    for (std::size_t i = 0; i < 6; ++i) t.tail[i] = aems_detail::i32(tail->array->items[i], 0);
    const auto* eq = db.find_collection(0x42AFE160E647167Cull, kDefault);
    const auto* eq_value = required(eq, 0xC014A21D0FF6EDBAull);
    t.eq_chain = aems_detail::i32(eq_value->raw, 0);
    t.surfaces = load_collision_audio_tuning(db_big).surface_footstep;
    return t;
}
// AEMS transport uses 28 words; the retail class consumes exactly words 0..24.
using PlayerFootstepPacket = std::array<std::int32_t, 28>;
inline PlayerFootstepPacket player_footstep_post_packet(const PlayerFootstepTuning& t) {
    PlayerFootstepPacket p{};
    p[2] = 4096; p[4] = 25000; p[7] = 32767;
    p[12] = p[13] = p[16] = p[17] = 1;
    p[24] = std::clamp(aems_detail::wrap_add(t.eq_chain, 10), 0, 32767);
    return p;
}
class AemsPlayerFootstepAudio {
    PlayerFootstepTuning tuning_;
    std::vector<std::uint8_t> bank_;
    std::vector<AemsTrickPcm> samples_;
    std::shared_ptr<std::unordered_map<std::uint64_t, std::int32_t>> globals_;
    std::shared_ptr<AemsFunctionBus> functions_;
    AemsFlipVoiceMixer voices_;
    AemsFlipPatch emitter_, common_, utility_, foot_a_, foot_b_;
    std::array<PlayerFootstepPacket, 2> packets_{};
    std::array<std::int32_t, 2> countdown_{};
    std::array<bool, 2> was_down_{};
    bool was_footplant_{}, posted_{};
    std::uint32_t blocks_{};
    std::uint64_t posts_{};
    std::atomic<float> peak_{};
    float base_gain_{}, user_gain_{1.f};
    std::unique_ptr<PlayerFootstepSplice> splice_;
    mutable std::mutex mutex_;
    // Declared last: stop/join the callback before destroying patch/mixer state.
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    static std::vector<std::uint8_t> bank(const std::filesystem::path& audiofiles, const char* name) {
        skate3::assets::BigArchive a(audiofiles);
        const auto* e = a.find(std::string("data/audio/") + name);
        if (!e) throw std::runtime_error(std::string("audiofiles.big: missing footstep dependency ") + name);
        return a.read(*e);
    }
    void walk() {
        emitter_.walk(voices_); common_.walk(voices_); utility_.walk(voices_);
        foot_b_.walk(voices_); foot_a_.walk(voices_);
    }
public:
    AemsPlayerFootstepAudio(const std::filesystem::path& db_big, const std::filesystem::path& audiofiles,
                           const std::filesystem::path& decoded, float gain, bool open_device = true)
        : tuning_(load_player_footstep_tuning(db_big)), bank_(bank(audiofiles, "fstep_skateshoe1_sm.abk")),
          samples_(load_aems_flip_samples(bank_, decoded, 0)),
          globals_(AemsFlipAudio::load_global_defaults(audiofiles)), functions_(std::make_shared<AemsFunctionBus>()),
          voices_(samples_, gain),
          emitter_(bank(audiofiles, "emitter_utility.abk"), "c_emitter_utility", 0, 0, globals_, functions_),
          common_(bank(audiofiles, "Common.abk"), "Start_up_Play_ctl", 0, 0, globals_, functions_),
          utility_(bank(audiofiles, "Foley_Cloth.abk"), "c_foley_utility", 0, 0, globals_, functions_),
          foot_a_(bank_, "playercharacter_footstep", 0, 0, globals_, functions_),
          foot_b_(bank_, "playercharacter_footstep", 0, 0, globals_, functions_), base_gain_(gain) {
        if (foot_a_.use_engine(audiofiles, "data/audio/fstep_skateshoe1_sm.abk")) { // the TU3 engine plays the shoe classes
            foot_b_.use_engine(audiofiles, "data/audio/fstep_skateshoe1_sm.abk");
            emitter_.use_engine(audiofiles, "data/audio/emitter_utility.abk");
            common_.use_engine(audiofiles, "data/audio/Common.abk");
            utility_.use_engine(audiofiles, "data/audio/Foley_Cloth.abk");
        }
        const PlayerFootstepPacket empty{};
        emitter_.post(empty); common_.post(empty); utility_.post(empty);
        splice_=std::make_unique<PlayerFootstepSplice>(db_big,audiofiles,decoded.parent_path());
        if (open_device) output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& b) { render(b); });
    }
    ~AemsPlayerFootstepAudio() {
        const bool failed=output_&&output_->failed();
        output_.reset();
        std::cout<<"AEMS_SHOES posts="<<posts_<<" splice_starts="<<splice_->starts()
                 <<" pcm_peak="<<peak_.load()<<" output_failed="<<failed<<'\n';
    }
    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_=std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        voices_.set_user_gain(base_gain_ * user_gain_);
    }
    // Called after the shared MixMap tick; set OffBoard input0 before that tick.
    void update(const PlayerFootstepFrame& s, const MixMapRuntime& mix) {
        std::lock_guard lock(mutex_);
        if (!posted_) {
            packets_.fill(player_footstep_post_packet(tuning_));
            foot_b_.post(packets_[1]); foot_a_.post(packets_[0]);
            if (!foot_a_.active() || !foot_b_.active()) throw std::runtime_error("shoe footstep AEMS class failed to post");
            posted_ = true; posts_ += 2;
        }
        if (!s.footplant && was_footplant_) {
            if (was_down_[0]) countdown_[0] = 10;
            else if (was_down_[1]) countdown_[1] = 10;
        }
        for (auto& c : countdown_) if (c > 0) --c;
        for (std::size_t foot = 0; foot < 2; ++foot) {
            auto& p = packets_[foot];
            p[0] = 32767; p[1] = std::clamp(mix.raw(kPlayerFootstepMixKey, 0), 0, 65535);
            p[2] = std::clamp(mix.pitch_4096(kPlayerFootstepMixKey, 1), 0, 8192);
            p[4] = std::clamp(mix.level(kPlayerFootstepMixKey, 4), 0, 25001);
            p[5] = std::clamp(mix.level(kPlayerFootstepMixKey, 5), 0, 25001);
            p[6] = std::clamp(mix.level(kPlayerFootstepMixKey, 6), 0, 32767);
            p[7] = std::clamp(mix.level(kPlayerFootstepMixKey, 2), 0, 32767);
            p[8] = s.foot_down[foot];
            p[9] = std::clamp(tuning_.vertical.word(s.foot_vertical_speed[foot]), 0, 1000);
            p[10] = std::clamp(tuning_.xz.word(s.foot_xz_speed[foot]), 0, 1000);
            p[11] = countdown_[foot] > 0 || s.jump_held;
            p[12] = std::clamp(s.landing_bucket, 1, 4);
            p[13] = std::clamp(mixmap_trunc(s.footstep_strength), 1, 99);
            p[14] = std::clamp(tuning_.walk.word(s.com_speed), 0, 1000); p[15] = 1;
            const auto material = s.foot_material[foot] == 143 ? 3u : s.foot_material[foot];
            p[16] = std::clamp(tuning_.surfaces.at(std::min(material, 94u)), 1, 7);
            p[17] = std::clamp(s.step_code, 1, 5);
            for (std::size_t i = 0; i < 6; ++i) p[18 + i] = std::clamp(tuning_.tail[i], 0, 32767);
        }
        foot_a_.redeliver(packets_[0]); foot_b_.redeliver(packets_[1]);
        splice_->update(s.local,s.foot_down,s.foot_material,tuning_.walk.word(s.com_speed),s.landing_bucket,s.step_code,mix,base_gain_*user_gain_);
        was_down_ = s.foot_down; was_footplant_ = s.footplant;
    }
    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        if (blocks_++ % 6u == 0u) walk();
        voices_.render(block);
        splice_->render(block);
        float peak = peak_.load();
        for (float sample : block) peak = std::max(peak, std::abs(sample));
        peak_.store(peak);
    }
    bool output_failed() const { return output_ && output_->failed(); }
    std::uint64_t posts() const { return posts_; }
    float pcm_peak() const { return peak_.load(); }
    std::uint64_t splice_starts()const { std::lock_guard lock(mutex_);return splice_->starts(); }
    PlayerFootstepPacket debug_packet(std::size_t foot) const {
        std::lock_guard lock(mutex_); return packets_.at(foot);
    }
};
} // namespace skate3::viewer::audio


namespace skate3::viewer::audio {
// Audio conditioner 827729B8: retained foot tags/heights and support-edge order.
class PlayerFootstepStepCode {
    std::array<std::uint32_t,2> tags_{};
    std::array<bool,2> support_{};
    std::array<float,2> heights_{};
    bool up_{}, down_{};
public:
    std::int32_t update(std::array<bool,2> support, std::array<std::uint32_t,2> tags,
                        std::array<float,2> heights) {
        for (std::size_t i=0;i<2;++i) if (tags[i]&0xFFFFu) tags_[i]=tags[i]&0xFFFFu;
        const bool class8=((tags_[0]>>7)&31u)==8u;
        const auto was=support_; support_=support;
        if (support[1]&&!was[1]) heights_[1]=heights[1];
        if (support[0]&&!was[0]) heights_[0]=heights[0];
        const float d=heights_[1]-heights_[0];
        if (!(std::abs(d)<=std::bit_cast<float>(0x3D8F5C29u))) {
            if (support[1]) { if (d<=0.f) down_=true; else up_=true; }
            else if (support[0]) { if (d<=0.f) up_=true; else down_=true; }
        } else { up_=false; down_=false; }
        return up_ ? (class8?2:4) : down_ ? (class8?3:5) : 1;
    }
};
// Audio conditioner 82772B88; thresholds vault 7385078DD3C063BA.
// Caller may replace these with that owned field; these are recovered retail bits.
class PlayerFootstepLandingBucket {
    std::array<float,4> ring_{};
    std::size_t at_{};
    std::int32_t countdown_{};
    static float fsel(float a,float b,float c) { return a>=0.f?b:c; }
public:
    std::array<float,3> thresholds{1.5f,2.6f,3.45f};
    std::int32_t update(float com_vy,bool offboard_air,bool trick_active,std::int32_t audio_trick) {
        ring_[at_]=com_vy;
        float m=fsel(-ring_[0],ring_[0],0.f);
        m=fsel(m-ring_[1],ring_[1],m);
        m=fsel(m-ring_[2],ring_[2],m);
        m=fsel(m-ring_[3],ring_[3],m);
        const float a=std::abs(m);
        const std::int32_t bucket=a>thresholds[2]?4:a>thresholds[1]?3:a>thresholds[0]?2:1;
        at_=(at_+1)%4;
        const bool forced=(trick_active&&audio_trick!=31)||countdown_==0;
        if (offboard_air) countdown_=20; else if (countdown_>0) --countdown_;
        return forced?1:bucket;
    }
};
} // namespace skate3::viewer::audio


