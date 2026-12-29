#pragma once

#include "collision_audio_assets.hpp"
#include "skate3/io/long_path.hpp"
#include "grain_audio_output.hpp"
#include "aems_eq_bus.hpp"
#include "startup_fe_sound.hpp"
#include "contacts_audio_stream.hpp"
#include "shared_eq_bus0.hpp"
#include "aems_env_bus.hpp"
#include "rwac/skate3_splice.hpp"
#include "rwac/skate3_rail.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace skate3::viewer::audio {

// Retail board-contact audio: takeoff pop/ollie, landing impact, per-wheel touchdown cues, and
// the optional board / ground pair on a surface whose AudioSurface record carries the landing flag.
// Deck impacts, body regions, rail taps and the full ten-slot lifetime remain future.
class CollisionAudioOutput {
    CollisionAudioTuning tuning_;
    std::array<std::unique_ptr<skate3::viewer::FrontendSound>, 3> banks_{};
    std::unique_ptr<skate3::viewer::FrontendSound> foley_bank_;
    std::filesystem::path decoded_root_;
    std::uint64_t landing_edges_{}, landing_impacts_{}, landing_posts_{}, touchdown_posts_{}, takeoff_posts_{}, ollie_posts_{}, push_plant_posts_{}, voices_started_{}, nonzero_voices_{};
    float peak_sample_{};
    float user_gain_{1.f};
    float deck_cooldown_{};
    bool was_air_{}, was_grinding_{}, was_push_contact_{};
    bool grind_contact_active_{};
    std::int32_t grind_contact_surface_{-1}, grind_contact_family_{-1};
    std::array<bool, 2> was_foot_down_{};
    // SFXObj_OffBoard's jump cloth (CheckForJumps 824E9678): offboard_jump_active_ = a jump-up splice is held (+0x1BC),
    // jump_edge_variant_ = it is the jump off the board on foot (+0x1DC), jump_strength_ = the hippy strength it started
    // with (+0x1D8); the previous tick's foot plant (+0x1CC), hippy jump trick (+0x1C4) and "not rising" (+0x1C8).
    bool was_on_foot_{}, was_offboard_air_{}, offboard_jump_active_{}, was_falling_{};
    bool was_planting_{}, was_hippy_jump_{}, jump_edge_variant_{};
    std::int32_t jump_strength_{};
    float flight_time_{};
    std::uint32_t frames_since_landing_{};
    std::uint32_t last_ground_surface_tag_{};
    std::array<bool, 4> previous_wheel_contact_{}, landed_wheel_{}, counted_wheel_{};
    std::array<std::uint32_t, 4> wheel_air_frames_{};
    std::array<float, 4> wheel_air_factor_{};
    bool memory_136_{};
    bool in_manual_{}; // Contacts +121: in a manual (the manual landing)
    std::array<bool, 2> tap_prev_{};
    std::array<float, 2> tap_out_time_{};
    std::uint32_t tap_count_{};
    std::uint64_t foot_tap_posts_{};
    using SplicePlayback = skate3::viewer::FrontendSound::SplicePlayback;
    std::array<std::unique_ptr<SplicePlayback>, 3> foot_tap_voices_{};
    std::array<bool, 3> foot_tap_voice_active_{};
    mutable std::mutex foot_tap_mutex_;
    // SFXObj_Contacts take-off / landing Splices, RECOVERED: TakeOffGround 824B9CC8 (pop mOllie.mpOllie, scrape mpScrape,
    // mpOllieL4) and LandGround 824BA630 (mpLandL4) start them at volume 0; UpdateJumpsAndLands 824BE1B8 then sets, every
    // frame until the Splice ends, vol = trunc(Contacts output N x factor) / 32767, pitch = output 1 / 4096 and azimuth =
    // raw output 0 x 360 / 65535 (outputs: pop 2 x the per-material/level factor, scrape 7, ollie L4 12, land L4 13).
    // HOST: rendered dry on the Contacts 5.1 stream (the pop's reverb submix voice is not modelled); one frame later than
    // TU3, because the port's MixMap tick runs before the collision update.
    struct OwnedVoice {
        std::unique_ptr<SplicePlayback> voice;
        std::size_t level_output{};
        float factor{1.f};
        std::uint32_t id{};
        const char* label{};
        std::int32_t max_level{};
        int updates{};
        float env_level{}; // the owner one-shot bus env send as of the post (the pop: Contacts level 14)
    };
    std::vector<OwnedVoice> owned_voices_; // foot_tap_mutex_
    std::shared_ptr<EnvSendQueue> env_queue_; // foot_tap_mutex_
    std::uint64_t owned_voice_ends_{}, owned_voice_audible_{};

    void start_owned(std::uint32_t id, std::size_t level_output, float factor, const char* label, BoardRollingAudio& mixmap) {
        if (!banks_[0]) return;
        const auto out = mixmap.contacts_current_mix_output(level_output);
        std::lock_guard lock(foot_tap_mutex_);
        auto voice = banks_[0]->start_playback(id, {0.f, static_cast<float>(out.pitch) * kInv4096, out.pan_degrees, 0.f});
        // sub_82488DD0: the pop plays through an owner one-shot bus whose env send is Contacts level(14) as of the post.
        const float env = std::string_view(label) == "pop" ? static_cast<float>(mixmap.mix_level(mixmap_keys::obj(1, 1, 0), 14)) * kInv32767 : 0.f;
        owned_voices_.push_back({std::make_unique<SplicePlayback>(std::move(voice)), level_output, factor, id, label, 0, 0, env});
        ++voices_started_;
        std::cout << "CONTACTS_VOICE start " << label << " sample=" << id << " output=" << level_output << " factor=" << factor << '\n';
    }
    void update_owned_voices(float dt, BoardRollingAudio& mixmap) {
        std::lock_guard lock(foot_tap_mutex_);
        for (auto it = owned_voices_.begin(); it != owned_voices_.end();) {
            const auto out = mixmap.contacts_current_mix_output(it->level_output);
            static const bool explain = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_MIXMAP_EXPLAIN") == 0 && v; std::free(v); return on; }(); // diagnostics: the output's MixMap tree
            if (explain && it->updates < 3)
                std::cout << "MIXMAP_EXPLAIN " << it->label << " frame " << it->updates << " Contacts output " << it->level_output << ":\n"
                          << mixmap.contacts_explain(it->level_output);
            ++it->updates;
            const auto level = static_cast<std::int32_t>(std::trunc(static_cast<float>(out.level) * it->factor));
            it->max_level = std::max(it->max_level, level);
            it->voice->update({static_cast<float>(level) * kInv32767 * mixmap.master_gain() * user_gain_,
                               static_cast<float>(out.pitch) * kInv4096, out.pan_degrees, 0.f}, dt);
            if (it->voice->alive()) { ++it; continue; }
            ++owned_voice_ends_;
            if (it->max_level > 0) { ++owned_voice_audible_; ++nonzero_voices_; }
            std::cout << "CONTACTS_VOICE end " << it->label << " sample=" << it->id << " max_level=" << it->max_level << '\n';
            it = owned_voices_.erase(it);
        }
    }
    std::array<float, 2> scuff_remaining_{};
    std::uint64_t foot_scuff_posts_{};
    // IsDark (Processed2484 0x00200000) this frame and the Contacts +484 latch
    // (CheckForFootScrapes 824B9948): set while dark, cleared with one scrape.
    bool dark_{}, dark_latch_{};
    // RECOVERED (the audio PlayerPhysics fill sub_824B0DA8: +0x301 dark, +0x304 a count, +0x308 "dark or just was"): a
    // darkcatch is kept for five updates after it ends. LandGround 824BAC14..2C plays the darkcatch landing on either.
    bool dark_recent_{};
    std::int32_t dark_frames_{};
    float rail_land_buffer_{};
    std::uint64_t rail_land_posts_{};
    std::uint64_t dark_land_posts_{}, dark_scrape_posts_{};
    // Contacts taps/scuffs resolve eEQChain bus 1 (create = local player).
    skate3::viewer::AemsEqBus eq_bus1_{skate3::viewer::make_eq_bus1()};
    std::unique_ptr<WinMmContactsBlockOutput> contacts_output_;
    std::shared_ptr<SharedEqBus0> eq_bus0_;

    // ---- TU3 SFXObj_Contacts on the audio engine (rwac) ----
    // As TU3 plays them (research tu3-effect-routing.md; skate2-audio player/contacts.rs `play_skate3_*`, Wispp, GPL-3.0):
    // each sound is a splice from the engine's splice bank slot (AudioAssetManager::SyncLoad: 0 Skate_Collisions,
    // 7 sk8_foley), its cue read from TU3's attribute collections, playing at volume 0 into a TU3 effect sub mix
    // (GlobalEffects sub_82491108, index from the effects collection, local player) or the mastering mix, either on
    // its own, in a splice voice (0x82497F48: its env send set every update) or in a "Splicer Wet SubMix" voice
    // (CreateSplicerReverbVoice: env send fixed at creation); every frame Splice::Update follows the Contacts MixMap
    // outputs until the splice ends. SKATE3_OLD_AUDIO=1 keeps the old renderers below.
    using EngineSplice = std::optional<rwac::SpliceId>;
    static constexpr rwac::Collection kContactsColl{0xC26949FCB638A2CAull, 0xD7EDBD362D7D2152ull}; // GlobalAttributeCollection +0x18
    static constexpr rwac::Collection kCatchColl{0x923CCB46EF5BF5BAull, 0xF1647BFB782BE97Full};     // +0x6C (foot catches)
    static constexpr rwac::Collection kGrabColl{0x923CCB46EF5BF5BAull, 0xE0C3B44AB44F7B90ull};      // +0x70 (hand grabs)
    static constexpr rwac::Collection kEffectsColl{0x42AFE160E647167Cull, 0xD7EDBD362D7D2152ull};   // +0x8C (effect indices)
    static constexpr std::uint32_t kContactsObj = mixmap_keys::obj(1, 1, 0);
    bool engine_{};
    std::array<std::optional<rwac::Skate3Splice>, 3> e_catch_{}; // +0x64: TU3 feet right, left, both (= the port's tap modes)
    std::optional<rwac::Skate3Splice> e_dark_land_;              // +0x1F0
    std::array<EngineSplice, 2> e_scrape_{};                     // mpFootScrape: TU3 feet right, left
    struct EngineHit { std::optional<rwac::WetSplice> sound; std::uint32_t wheels{}, level{}, land_type{}; };
    std::array<EngineHit, 4> e_land_{};                          // mpLand
    EngineHit e_sweetener_{}, e_manual_{};                       // mpLvlThrSweetener, mOutofManual
    std::optional<rwac::WetSplice> e_ollie_;                     // mOllie
    std::uint32_t e_ollie_level_{};
    bool e_ollie_wood_{};
    EngineSplice e_takeoff_scrape_, e_ollie_l4_, e_land_l4_;     // mpScrape, mpOllieL4, mpLandL4
    std::array<EngineSplice, 4> e_hands_{};                      // on (right, left), off (right, left)
    EngineSplice e_push_down_, e_push_up_;                       // Contacts +0x54 / +0x5C: push foot plant / lift
    EngineSplice e_push_stroke_, e_push_plant_;                  // SFXObj_Clothing leg foley
    std::array<EngineSplice, 2> e_cloth_{}, e_rattle_{};         // SFXObj_OffBoard foot cloth / held-board rattle
    EngineSplice e_jump_up_, e_jump_down_;                       // SFXObj_OffBoard jump cloth
    rwac::Skate3RailContacts e_rail_;                            // TU3 SFXObj_Rail grind contact voices A / B
    std::uint32_t deck_surface_tag_{};                           // the deck's contact surface (update_deck), 0 = none
    std::uint32_t hit_land_type_{};                              // eOllieLandType of the latest wheel hits

    static rwac::AudioEngine& engine() { return rwac::AudioEngine::get(); }
    // sub_82491108 for the local player: the sub mix the effects collection names for `key`. Engine lock held.
    static rwac::PluginRef effect(rwac::AudioEngine& e, std::uint64_t key) {
        return e.global_effects.skate3_effect(e.core, e.vault.i32(kEffectsColl, key), true, e.vault, e.rng);
    }
    // GetVolForWheelHit 0x824BEA80: Contacts output 3 x the land type's factor at element 3 x wheels + level.
    static std::int32_t vol_for_wheel_hit(const rwac::Vault& v, std::int32_t out3, std::uint32_t wheels, std::uint32_t level,
                                          std::uint32_t land_type) {
        static constexpr std::array<std::uint64_t, 4> keys{0xCEA5AFA8BA170B07ull, 0x951AD53718030327ull, 0x068C8C5EBEC1B45Full,
                                                           0x6823F4910A1882ADull};
        const float scale = land_type < keys.size() ? v.f32_at(kContactsColl, keys[land_type], 3 * wheels + level) : 1.f;
        return rwac::fctiwz(static_cast<float>(out3) * scale);
    }
    // GetSpliceIndexForLand 0x824BA3F0: the land type's cue (concrete for two wheels or fewer at level three) at
    // element 3 x wheels + level.
    static std::int32_t land_cue(const rwac::Vault& v, std::uint32_t wheels, std::uint32_t level, std::uint32_t land_type) {
        static constexpr std::array<std::uint64_t, 4> keys{0x5A93802D11B00173ull, 0xA0F86FEEA9C2412Full, 0x797EC34502499EC3ull,
                                                           0xAB0D92058B4293A7ull};
        const auto kind = wheels <= 2 && level >= 2 ? 0u : std::min<std::uint32_t>(land_type, 3);
        return v.i32_at(kContactsColl, keys[kind], 3 * wheels + level);
    }
    // PlayWheelHit 0x824B8D48: the first free of the four wheel-hit slots (none: nothing), a level above two plays at two
    // with the level-three sweetener in its own slot when free (unless `check` and it already played since the last
    // four-wheel landing); each in a "Splicer Wet SubMix" voice at Contacts output 15 into effect 9326AEAC6E053997.
    void engine_wheel_hit(std::uint32_t wheels, std::uint32_t level, bool check, bool l3_triggered, BoardRollingAudio& mixmap) {
        const float wet = static_cast<float>(mixmap.mix_level(kContactsObj, 15)) * kInv32767;
        auto& e = engine();
        auto guard = e.lock();
        const auto slot = std::find_if(e_land_.begin(), e_land_.end(), [](const EngineHit& h) { return !h.sound; });
        if (slot == e_land_.end()) {
            std::cout << "CONTACTS_ENGINE wheel_hit no free slot\n";
            return;
        }
        bool sweeten = false;
        if (level > 1) {
            level = 1;
            sweeten = !check || !l3_triggered;
        }
        const auto target = effect(e, 0x9326AEAC6E053997ull);
        const auto cue = land_cue(e.vault, wheels, level, hit_land_type_);
        *slot = {rwac::WetSplice::create(e, 0, cue, wet, target), wheels, level, hit_land_type_};
        ++voices_started_;
        std::cout << "CONTACTS_ENGINE wheel_hit wheels=" << wheels << " level=" << level << " land_type=" << hit_land_type_
                  << " cue=" << cue << " wet=" << wet << '\n';
        if (sweeten && !e_sweetener_.sound) {
            const auto sweet = land_cue(e.vault, wheels, 2, hit_land_type_);
            e_sweetener_ = {rwac::WetSplice::create(e, 0, sweet, wet, target), wheels, 2, hit_land_type_};
            ++voices_started_;
            std::cout << "CONTACTS_ENGINE wheel_hit_sweetener cue=" << sweet << '\n';
        }
    }
    // UpdateJumpsAndLands 0x824BE1B8 and UpdateManual 0x824BED90 (ProcessUpdate): each sound follows its Contacts
    // outputs until it ends: the ollie output 2 x its level factor, the scrape 7, the wheel hits GetVolForWheelHit, the
    // L4s 12 / 13, the darkcatch landing 3 with its env send at 15; pitch output 1, azimuth output 0; spread 1 for the
    // local player's ollie, wheel hits and L4s.
    void engine_update_jumps_and_lands(float dt, BoardRollingAudio& m) {
        const auto out = [&](std::size_t n) { return m.mix_level(kContactsObj, n); };
        const std::int32_t pitch = m.mix_pitch(kContactsObj, 1), az = m.mix_raw(kContactsObj, 0);
        const std::int32_t o2 = out(2), o3 = out(3), o6 = out(6), o7 = out(7), o12 = out(12), o13 = out(13), o15 = out(15);
        auto& e = engine();
        auto guard = e.lock();
        if (e_ollie_) {
            const float factor = e.vault.f32_at(kContactsColl, e_ollie_wood_ ? 0x212B6F75D11AA39Bull : 0x8BF3668CF7994CD4ull, e_ollie_level_);
            if (!rwac::follow(e, e_ollie_, rwac::fctiwz(static_cast<float>(o2) * factor), pitch, az, dt, 1.f)) {
                e_ollie_level_ = 0;
                e_ollie_wood_ = false;
            }
        }
        rwac::follow(e, e_takeoff_scrape_, o7, pitch, az, dt);
        for (auto& hit : e_land_)
            if (hit.sound) rwac::follow(e, hit.sound, vol_for_wheel_hit(e.vault, o3, hit.wheels, hit.level, hit.land_type), pitch, az, dt, 1.f);
        if (e_sweetener_.sound)
            rwac::follow(e, e_sweetener_.sound, vol_for_wheel_hit(e.vault, o3, e_sweetener_.wheels, 2, e_sweetener_.land_type), pitch, az, dt, 1.f);
        rwac::follow(e, e_ollie_l4_, o12, pitch, az, dt, 1.f);
        rwac::follow(e, e_land_l4_, o13, pitch, az, dt, 1.f);
        rwac::follow(e, e_dark_land_, o3, pitch, az, o15, dt);
        if (e_manual_.sound)
            rwac::follow(e, e_manual_.sound, vol_for_wheel_hit(e.vault, o3, 4, 0, e_manual_.land_type), pitch, az, dt);
        // 0x824BF268: the push plant / lift follow output 6, pitch output 1.
        rwac::follow(e, e_push_down_, o6, pitch, az, dt);
        rwac::follow(e, e_push_up_, o6, pitch, az, dt);
    }
    // ---- TU3 CSTATEMGR_Collision / SFXObj_Collision on the engine (skate2-audio collision.rs, Wispp, GPL-3.0) ----
    // AudioSystem::PlayCollisionSound 82486EF0 attaches one of ten states (the oldest attached is detached when none
    // is free); every frame UpdateParams 824D1E00 sets its object's DMix inputs (0 = 0x7FFF while a splice plays, 1 =
    // the severity's weight) and ProcessUpdate 824D2318 either starts the pair (StartCollision 824D1F68: per side with
    // a material and a level, the voice of CreateCollisionVoice 824D25E0 and the splice in it at volume 0) or updates
    // each playing splice: vol = trunc(trunc(level / 32767 x material volume output) x splice volume / 32767), pitch =
    // trunc(pitch output x splice pitch / 4096), azimuth output 0, spread 0; the state detaches when both have ended.
    struct EngineCollision {
        bool attached{}, started{};
        std::array<std::int32_t, 2> material{143, 143}, severity{3, 3}, volume{};
        std::array<float, 3> position{};
        std::uint64_t tick{};
        struct Data { EngineSplice splice; std::optional<rwac::VoiceId> voice; std::int32_t volume{}, pitch{4096}; };
        std::array<Data, 2> data{};
    };
    std::array<EngineCollision, 10> e_coll_{};
    std::uint64_t e_coll_tick_{};

    // sub_82497BF8 (TU3): the collision's effect sub mix from the material's SurfaceMapping words 12..16 (row 94 past
    // 93): L1 word 12, L3 word 16, otherwise by the other material's GetAdjustedHardness 82497910 (none or soft 13,
    // medium 14, hard 15).
    std::int32_t collision_effect(std::int32_t material, std::int32_t level, std::int32_t other) const {
        const auto row = material >= 0 && material <= 93 ? static_cast<std::size_t>(material) : std::size_t{94};
        if (row >= tuning_.surface_eq.size()) return 8;
        const auto& words = tuning_.surface_eq[row];
        if (level == 0) return words[0];
        if (level == 1) return words[4];
        if (other != 143) {
            const auto hardness = tuning_.collision_class(other);
            if (hardness == 1) return words[2];
            if (hardness != 0) return words[3];
        }
        return words[1];
    }
    void engine_detach_collision(rwac::AudioEngine& e, EngineCollision& c) {
        for (auto& d : c.data) {
            rwac::release(e, d.splice);
            if (d.voice) e.core.release_voice(*d.voice);
            d = {};
        }
        c.attached = c.started = false;
    }
    // PlayCollisionSound: GetFreeState (else the oldest attachment, detached) and Attach.
    bool engine_play_collision(const std::array<std::int32_t, 2>& materials, const std::array<std::int32_t, 2>& tiers,
                               const std::array<std::int32_t, 2>& levels, const std::array<float, 3>& position) {
        auto& e = engine();
        auto guard = e.lock();
        auto slot = std::find_if(e_coll_.begin(), e_coll_.end(), [](const EngineCollision& c) { return !c.attached; });
        if (slot == e_coll_.end()) {
            slot = std::min_element(e_coll_.begin(), e_coll_.end(), [](const EngineCollision& a, const EngineCollision& b) { return a.tick < b.tick; });
            engine_detach_collision(e, *slot);
        }
        *slot = {};
        slot->attached = true;
        slot->material = materials;
        slot->severity = tiers;
        slot->volume = levels;
        slot->position = position;
        slot->tick = ++e_coll_tick_;
        ++voices_started_;
        std::cout << "CONTACTS_ENGINE collision slot=" << (slot - e_coll_.begin()) << " materials=" << materials[0] << ',' << materials[1]
                  << " levels=" << tiers[0] << ',' << tiers[1] << " volumes=" << levels[0] << ',' << levels[1] << '\n';
        return true;
    }
public:
    // The collision states' frame: UpdateParams (DMix inputs, the slot's 3D position) and ProcessUpdate. Every frame.
    void update_collisions(const BoardAudioSpatialFrame& spatial, float dt, BoardRollingAudio& mixmap) {
        if (!engine_) return;
        const float frame_dt = std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f;
        for (std::size_t i = 0; i < e_coll_.size(); ++i) {
            auto& c = e_coll_[i];
            const auto key = mixmap_keys::obj(3, 0, static_cast<std::uint32_t>(i));
            if (!c.attached) continue;
            const bool playing = c.data[0].splice || c.data[1].splice;
            const auto severity = c.severity[0] > c.severity[1] ? c.severity[0] : c.severity[1];
            mixmap.mix_input(key, 0, playing ? 0x7FFF : 0);
            mixmap.mix_input(key, 1, playing ? (severity == 1 ? 0x4E20 : severity == 2 ? 0x7FFF : 0x2710) : 0);
            mixmap.collision_slot_position(i, c.position, spatial);
            // GetMaterialVolume / GetWetLevel 824D21D0 / GetPitch 824D22B8: the material's nicotine type's outputs.
            std::array<std::int32_t, 2> matvol{}, wet{}, pitch{};
            for (std::size_t s = 0; s < 2; ++s) {
                const auto out = level_output(c.material[s], tuning_);
                matvol[s] = mixmap.mix_level(key, out);
                wet[s] = mixmap.mix_level(key, out - 10);
                pitch[s] = mixmap.mix_pitch(key, pitch_output(c.material[s], tuning_));
            }
            const std::int32_t az = mixmap.mix_raw(key, 0);
            bool detached = false;
            {
            auto& e = engine();
            auto guard = e.lock();
            if (!playing && !c.started) {
                // StartCollision: each side with a material and a level whose splicer info has a sound.
                c.started = true;
                for (std::size_t s = 0; s < 2; ++s) {
                    if (c.material[s] == 143 || c.severity[s] == 3) continue;
                    const auto info = tuning_.sample(c.material[s], c.material[1 - s], c.severity[s], true);
                    if (!info || info->at(1) < 0) continue;
                    c.data[s].volume = info->at(2);
                    c.data[s].pitch = info->at(3);
                    const auto bank = static_cast<std::size_t>(std::clamp(info->at(0), 0, 2));
                    if (!(bank == 2 ? e.hom_bank() : e.splice_bank(bank, bank == 0 ? "data/audio/Skate_Collisions.bnk" : "data/audio/Skate_Metal.bnk")))
                        continue;
                    // CreateCollisionVoice 824D25E0: stage 4, mono "Collision SubMix" and two Sends: GlobalEffects' env
                    // send at the wet level, the effect sub mix sub_82497BF8 picks (local player).
                    const auto voice = e.core.create_voice(4, "Collision SubMix", {
                        rwac::PlugInConfig{rwac::kind::SubMix{"Collision SubMix"}, 1},
                        rwac::PlugInConfig{rwac::kind::Send{}, 1},
                        rwac::PlugInConfig{rwac::kind::Send{}, 1},
                    });
                    if (!voice) continue;
                    e.core.connect_send(rwac::PluginRef{*voice, 1}, e.global_effects.reverb_sub_mix());
                    e.core.set_attribute(rwac::PluginRef{*voice, 1}, 0, static_cast<float>(wet[s]) * kInv32767);
                    const auto fx = collision_effect(c.material[s], c.severity[s], c.material[1 - s]);
                    e.core.connect_send(rwac::PluginRef{*voice, 2}, e.global_effects.skate3_effect(e.core, fx, true, e.vault, e.rng));
                    c.data[s].voice = *voice;
                    c.data[s].splice = rwac::play_splice(e, bank, info->at(1), rwac::PluginRef{*voice, 0});
                    std::cout << "CONTACTS_ENGINE collision_start slot=" << i << " side=" << s << " bank=" << bank << " cue=" << info->at(1)
                              << " effect=" << fx << '\n';
                }
                if (!c.data[0].splice && !c.data[1].splice) { engine_detach_collision(e, c); detached = true; }
            } else {
                for (std::size_t s = 0; s < 2; ++s) {
                    auto& d = c.data[s];
                    if (!d.splice) continue;
                    const auto base = rwac::fctiwz(static_cast<float>(c.volume[s]) * kInv32767 * static_cast<float>(matvol[s]));
                    const auto vol = rwac::fctiwz(static_cast<float>(base) * (static_cast<float>(d.volume) * kInv32767));
                    const auto p = rwac::fctiwz(static_cast<float>(pitch[s]) * (static_cast<float>(d.pitch) * kInv4096));
                    rwac::follow(e, d.splice, vol, p, az, frame_dt);
                }
                if (!c.data[0].splice && !c.data[1].splice) { engine_detach_collision(e, c); detached = true; }
            }
            }
            if (detached) { // CSTATE_Collision::Detach: the object's inputs cleared
                mixmap.mix_input(key, 0, 0);
                mixmap.mix_input(key, 1, 0);
            }
        }
    }
private:
    void engine_release_all() {
        if (!engine_) return;
        auto& e = engine();
        auto guard = e.lock();
        for (auto& c : e_coll_) if (c.attached) engine_detach_collision(e, c);
        for (auto& s : e_catch_) rwac::release(e, s);
        rwac::release(e, e_dark_land_);
        for (auto& s : e_scrape_) rwac::release(e, s);
        for (auto& h : e_land_) rwac::release(e, h.sound);
        rwac::release(e, e_sweetener_.sound);
        rwac::release(e, e_manual_.sound);
        rwac::release(e, e_ollie_);
        rwac::release(e, e_takeoff_scrape_);
        rwac::release(e, e_ollie_l4_);
        rwac::release(e, e_land_l4_);
        for (auto& s : e_hands_) rwac::release(e, s);
        for (auto* s : {&e_push_down_, &e_push_up_, &e_push_stroke_, &e_push_plant_, &e_jump_up_, &e_jump_down_}) rwac::release(e, *s);
        for (auto& s : e_cloth_) rwac::release(e, s);
        for (auto& s : e_rattle_) rwac::release(e, s);
        e_rail_.release_all(e);
    }

    void render_contacts_block(std::array<float, 256 * 6>& block) {
        std::lock_guard lock(foot_tap_mutex_);
        for (auto& voice : foot_tap_voices_) {
            if (!voice) continue;
            voice->render_block(block.data(), 256);
            if (!voice->alive()) voice.reset();
        }
        eq_bus1_.process_streaming(block.data(), block.size());
        const bool hands = std::any_of(hand_voices_.begin(), hand_voices_.end(), [](const auto& v) { return v != nullptr; });
        if (owned_voices_.empty() && !hands) return;
        std::array<float, 256 * 6> dry{}; // the take-off / landing Splices do not use the taps' eEQChain bus 1
        if (!env_queue_) if (const auto bus = SharedEnvBus::current()) env_queue_ = bus->register_producer();
        env_detail::Mono env{};
        for (auto& v : owned_voices_) {
            if (!v.voice) continue;
            if (!(v.env_level > 0.f) || !env_queue_) { v.voice->render_block(dry.data(), 256); continue; }
            std::array<float, 256 * 6> own{};
            v.voice->render_block(own.data(), 256);
            for (std::size_t i = 0; i < 256; ++i) {
                const float* f = own.data() + i * 6;
                env[i] += (f[0] + f[1] + f[2] + f[4] + f[5]) * v.env_level;
            }
            for (std::size_t i = 0; i < own.size(); ++i) dry[i] += own[i];
        }
        if (env_queue_) env_queue_->push(env);
        for (auto& v : hand_voices_) if (v) v->render_block(dry.data(), 256); // HOST: eEQChain bus 2 not modelled (dry)
        for (std::size_t i = 0; i < block.size(); ++i) block[i] += dry[i];
    }

    // SFXObj_Clothing push foley (HandleLegFoley 824DBBB8 / UpdateLegFoley 824DC7D8, RECOVERED; skate-audio
    // player/clothing.rs push_foley): sk8_foley 73 (aud_clothing 7742AC4B) on the push stroke's rising edge, stopped by
    // the plant or a bail; 74 (A10D596F) on every push plant (the previous one stopped), stopped by a bail. Both start at
    // volume 0 on eEQChain bus 0 created by the local player; every frame vol = Clothing (0x40010060) level(4) / 32767,
    // pitch(3) / 4096, azimuth raw(0) x 360 / 65535.
    std::unique_ptr<SplicePlayback> push_stroke_voice_, push_plant_voice_; // foot_tap_mutex_
    bool was_push_stroke_{};
    std::uint64_t push_foley_posts_{};
    SharedEqBus0::ProducerRegistration push_producer_; // after the voices: unregistered first
    void render_push_foley(float* bus, std::size_t frames) {
        std::lock_guard lock(foot_tap_mutex_);
        for (auto* voice : {&push_stroke_voice_, &push_plant_voice_})
            if (*voice) (*voice)->render_block(bus, frames);
    }
public:
    void update_push_foley(bool stroke, bool plant, bool bail, float dt, BoardRollingAudio& mixmap) {
        if (!foley_bank_ && !engine_) return;
        constexpr auto clothing = mixmap_keys::obj(1, 6, 0);
        const auto level = mixmap.mix_level(clothing, 4), pitch = mixmap.mix_pitch(clothing, 3), raw = mixmap.mix_raw(clothing, 0);
        const float azimuth = static_cast<float>(raw) * (360.f / 65535.f);
        const bool rising = stroke && !was_push_stroke_;
        was_push_stroke_ = stroke;
        if (engine_) {
            // HandleLegFoley 824DBBB8: sk8_foley 73 / 74 (splice bank 7) straight into effect AEA5BA7E64515945 (local);
            // UpdateLegFoley 824DC7D8 follows Clothing output 4, pitch output 3, azimuth output 0.
            auto& e = engine();
            auto guard = e.lock();
            const auto start = [&](EngineSplice& slot, std::int32_t cue) {
                rwac::release(e, slot);
                slot = rwac::play_splice(e, 7, cue, effect(e, 0xAEA5BA7E64515945ull));
                ++push_foley_posts_; ++voices_started_;
                std::cout << "CONTACTS_ENGINE push_foley cue=" << cue << '\n';
            };
            if (!e_push_stroke_) { if (rising) start(e_push_stroke_, 73); }
            else if (plant || bail) rwac::release(e, e_push_stroke_);
            if (plant) start(e_push_plant_, 74);
            else if (bail) rwac::release(e, e_push_plant_);
            const float frame_dt = std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f;
            for (auto* slot : {&e_push_stroke_, &e_push_plant_}) rwac::follow(e, *slot, std::clamp(level, 0, 32767), pitch, raw, frame_dt);
            return;
        }
        if ((rising || plant) && eq_bus0_) eq_bus0_->resolve(true);
        std::lock_guard lock(foot_tap_mutex_);
        const auto start = [&](std::uint32_t id) {
            ++push_foley_posts_; ++voices_started_;
            std::cout << "CLOTHING_PUSH_FOLEY start sample=" << id << '\n';
            return std::make_unique<SplicePlayback>(foley_bank_->start_playback(id, {0.f, 1.f, 0.f, 0.f}));
        };
        if (!push_stroke_voice_) { if (rising) push_stroke_voice_ = start(73); }
        else if (plant || bail) push_stroke_voice_.reset();
        if (plant) push_plant_voice_ = start(74);
        else if (bail) push_plant_voice_.reset();
        for (auto* voice : {&push_stroke_voice_, &push_plant_voice_}) {
            if (!*voice) continue;
            if (!(*voice)->alive()) { voice->reset(); continue; }
            (*voice)->update({static_cast<float>(std::clamp(level, 0, 32767)) * kInv32767 * mixmap.master_gain() * user_gain_,
                              static_cast<float>(pitch) * kInv4096, azimuth, 0.f}, dt);
        }
    }
    std::uint64_t push_foley_posts() const { return push_foley_posts_; }

    // SFXObj_Contacts::CheckForBodyCollisions 824BC188 (RECOVERED, research sounds-body-tu3.md section 3; skate-audio
    // player/contacts.rs `body`, GPL-3.0-only): the six body regions' impacts (CTL +496 + 4i = the max of the last four
    // frames of clamp01(max(0.001, |dv(part) . region normal| x part weight x 10)), x the bridge's speed graph at the
    // previous frame's |COM v| (824B0DA8, vault curve 8B164823E008749C). Per region with an impact and no cooldown: the
    // region's material (GetImpactorMaterials 824BCBA0: head 97, torso 98, arms 100, legs 99) against the touched surface
    // (tag - 1, 143 none) by their impact bands; nothing when both are under their floors. Otherwise a 15-frame cooldown
    // and the pair message (a band-2 hit adds a second message one tier lower x the material's level scale), the cloth
    // contact (109 / 107 / 108) at tier 0 and the pad contact (110 / 112 face / 111) by GetSweetenerLevel 824BCCF8's
    // thresholds (aud_collisions BoneCrack / BoneSnap / FaceHit). Stopped once the bail has ended (+676 && +677).
    // Not modelled: the first-hit torso message 824BCEB0, the Hall of Meat layer (102..106 / HOM_Set_1..5) and the
    // bail grunt. HOST: the end-of-bail flag is not published (never set).
    void update_body(bool bail_ended, float com_speed_previous, const std::array<float, 6>& impacts_now,
                     const std::array<std::uint32_t, 6>& tags, bool face, const std::array<float, 3>& position,
                     const BoardAudioSpatialFrame& spatial, float dt, BoardRollingAudio& mixmap) {
        body_ring_[body_ring_at_] = impacts_now;
        body_ring_at_ = (body_ring_at_ + 1) % body_ring_.size();
        if (bail_ended) return;
        constexpr std::int32_t none = 143;
        const float scale = body_speed_graph(com_speed_previous);
        for (std::size_t i = 0; i < 6; ++i) {
            float impact = 0.f;
            for (const auto& frame : body_ring_) impact = std::max(impact, frame[i]);
            impact *= scale;
            if (i == 0) body_hits_.head = std::max(body_hits_.head, impact);
            if (impact > 0.f && !(body_cooldown_[i] > 0.f)) {
                const std::int32_t a = i == 0 ? 97 : i == 1 ? 98 : i <= 3 ? 100 : 99;
                const std::int32_t cloth = i == 0 ? none : i == 1 ? 109 : i <= 3 ? 107 : 108;
                const std::int32_t pad = i == 0 ? (face ? 112 : 110) : i == 1 ? 110 : 111;
                const std::int32_t b = tags[i] == 0 ? none : std::clamp(static_cast<std::int32_t>(tags[i]) - 1, 0, none);
                const auto ba = a < none ? tuning_.impact_band(a, impact) : CollisionImpactBand{};
                const auto bb = b < none ? tuning_.impact_band(b, impact) : CollisionImpactBand{};
                if (!(ba.tier == 3 && bb.tier == 3)) {
                    body_cooldown_[i] = 15.f;
                    for (const auto tier : {ba.tier, bb.tier})
                        if (tier < 3) ++body_hits_.strength[static_cast<std::size_t>(tier)];
                    const auto la = a < none ? tuning_.contact_level(a, b, ba.tier, ba.low, ba.high, impact) : 0;
                    const auto lb = b < none ? tuning_.contact_level(b, a, bb.tier, bb.low, bb.high, impact) : 0;
                    const bool started = play_message({a, b}, {ba.tier, bb.tier}, {la, lb}, position, spatial, dt, mixmap);
                    const auto second = [](std::int32_t tier) { return tier == 2 ? 1 : 3; };
                    const std::array<std::int32_t, 2> second_tiers{second(ba.tier), second(bb.tier)};
                    if (!(second_tiers[0] == 3 && second_tiers[1] == 3)) {
                        const auto scaled = [&](std::int32_t material, std::int32_t value) {
                            const auto* row = tuning_.material(material);
                            return row ? static_cast<std::int32_t>(row->scale * static_cast<float>(value)) : 0;
                        };
                        play_message({a, b}, second_tiers, {scaled(a, la), scaled(b, lb)}, position, spatial, dt, mixmap);
                    }
                    if (cloth != none) {
                        const auto l = a < none ? tuning_.contact_level(a, b, 0, ba.low, ba.high, impact) : 0;
                        play_message({cloth, none}, {0, 0}, {l, 0}, position, spatial, dt, mixmap);
                    }
                    // GetSweetenerLevel 824BCCF8 (pad 110: head small bone crack, torso big bone crack; 111 bone snap;
                    // 112 face hit L3 above its floor, else L1).
                    CollisionImpactBand pb{};
                    if (pad == 110 && (a == 97 || a == 98)) {
                        const auto& th = a == 97 ? kBoneCrackSmall : kBoneCrackBig;
                        if (impact > th[0]) pb = {1, th[0], th[1]};
                    } else if (pad == 111) {
                        if (impact > kBoneSnap[0]) pb = {1, kBoneSnap[0], kBoneSnap[1]};
                    } else if (pad == 112) {
                        if (impact > kFaceHitL3[0]) pb = {1, kFaceHitL3[0], kFaceHitL3[1]};
                        else if (impact > kFaceHitL1[0]) pb = {0, kFaceHitL1[0], kFaceHitL1[1]};
                    }
                    if (pb.tier != 3 && !(pb.tier >= 1 && impact > pb.high)) {
                        const auto l = tuning_.contact_level(pad, b, pb.tier, pb.low, pb.high, impact);
                        play_message({pad, none}, {pb.tier, 0}, {l, 0}, position, spatial, dt, mixmap);
                    }
                    ++body_posts_;
                    std::cout << "COLLISION_AUDIO body region=" << i << " impact=" << impact << " materials=" << a << ',' << b
                              << " tiers=" << ba.tier << ',' << bb.tier << " levels=" << la << ',' << lb << " pad=" << pad
                              << " pad_tier=" << pb.tier << " started=" << started << '\n';
                }
            }
            if (body_cooldown_[i] > 0.f) body_cooldown_[i] -= 1.f;
        }
    }
    std::uint64_t body_posts() const { return body_posts_; }
    // ==== career story ==== what the body has hit since the last call, for what is said about a bail (824BD358): how many by strength (each side of
    // a contact counts, 824BDA90), and the hardest knock of the head.
    struct BodyHits { std::array<int, 3> strength{}; float head = 0.f; };
    BodyHits take_body_hits() { return std::exchange(body_hits_, {}); }

    // SFXObj_Contacts hand-on-deck sounds (824B85B0 / on 824B8310 / off 824B8448, update 824BF728; RECOVERED, research
    // sounds-body-tu3.md section 5, skate-audio player/step_on.rs, GPL-3.0-only): a hand (IK hand limb 2 / 3 target
    // relative to the animated board) coming inside the padded deck box restarts its Skate_Collisions sound, 1124 in the
    // air or 1125 on the ground; leaving it plays 1126. Every frame: vol = trunc(Contacts level(10) x 0.5 (on) / 0.3
    // (off)) / 32767, pitch(11) / 4096, azimuth raw(0) x 360 / 65535; an ended sound is freed.
    void update_hands(const std::array<bool, 2>& now, bool airborne, float dt, BoardRollingAudio& mixmap) {
        if (!banks_[0] && !engine_) return;
        constexpr auto contacts = mixmap_keys::obj(1, 1, 0);
        const auto level = mixmap.mix_level(contacts, 10), pitch = mixmap.mix_pitch(contacts, 11), raw = mixmap.mix_raw(contacts, 0);
        if (engine_) {
            // PlayHandGrabOnSound 824B8310 / PlayHandGrabOffSound 824B8448: the slot's splice replaced by the grab cue (in
            // the air A7B32EC5FF4997F5, on the ground F17EEB71F18CEAF3, release A7B7AE2A6C25670F), splice bank 0, into
            // effect ED52262DABB5DE4C; UpdateHandGrabs 824BF728: output 10 x the grab (element 0) or release (1) factor
            // of 25DCB888413D570D, pitch output 11, spread 0.
            auto& e = engine();
            auto guard = e.lock();
            const auto start = [&](EngineSplice& slot, std::uint64_t key) {
                rwac::release(e, slot);
                const auto cue = e.vault.i32_at(kGrabColl, key, 0);
                slot = rwac::play_splice(e, 0, cue, effect(e, 0xED52262DABB5DE4Cull));
                ++voices_started_; ++hand_posts_;
                std::cout << "CONTACTS_ENGINE hand cue=" << cue << '\n';
            };
            for (const std::size_t hand : {1u, 0u})
                if (now[hand] && !hands_was_[hand]) start(e_hands_[hand], airborne ? 0xA7B32EC5FF4997F5ull : 0xF17EEB71F18CEAF3ull);
            for (const std::size_t hand : {1u, 0u})
                if (!now[hand] && hands_was_[hand]) start(e_hands_[2 + hand], 0xA7B7AE2A6C25670Full);
            hands_was_ = now;
            for (std::size_t i = 0; i < e_hands_.size(); ++i) {
                const float k = e.vault.f32_at(kGrabColl, 0x25DCB888413D570Dull, i < 2 ? 0u : 1u);
                rwac::follow(e, e_hands_[i], rwac::fctiwz(static_cast<float>(level) * k), pitch, raw, dt);
            }
            return;
        }
        std::lock_guard lock(foot_tap_mutex_);
        const auto start = [&](std::uint32_t id) {
            ++voices_started_; ++hand_posts_;
            std::cout << "COLLISION_AUDIO hand_on_deck sample=" << id << '\n';
            return std::make_unique<SplicePlayback>(banks_[0]->start_playback(id, {0.f, 1.f, 0.f, 0.f}));
        };
        for (const std::size_t hand : {1u, 0u})
            if (now[hand] && !hands_was_[hand]) hand_voices_[hand] = start(airborne ? 1124u : 1125u);
        for (const std::size_t hand : {1u, 0u})
            if (!now[hand] && hands_was_[hand]) hand_voices_[2 + hand] = start(1126u);
        hands_was_ = now;
        for (std::size_t i = 0; i < hand_voices_.size(); ++i) {
            auto& v = hand_voices_[i];
            if (!v) continue;
            if (!v->alive()) { v.reset(); continue; }
            const float k = i < 2 ? 0.5f : 0.3f;
            const auto word = static_cast<std::int32_t>(std::trunc(static_cast<float>(level) * k));
            v->update({static_cast<float>(word) * kInv32767 * mixmap.master_gain() * user_gain_, static_cast<float>(pitch) * kInv4096,
                       static_cast<float>(raw) * (360.f / 65535.f), 0.f}, dt);
        }
    }
    std::uint64_t hand_posts() const { return hand_posts_; }
private:
    std::array<bool, 2> hands_was_{};
    std::array<std::unique_ptr<SplicePlayback>, 4> hand_voices_{}; // on (right, left), off (right, left); foot_tap_mutex_
    std::uint64_t hand_posts_{};
    // UpdateIntensityValues 824BBE40 (aud_collisions `default`): small / big bone crack, bone snap, face hit L1 / L3.
    static constexpr std::array<float, 2> kBoneCrackSmall{0.75f, 1.25f}, kBoneCrackBig{0.7f, 1.25f}, kBoneSnap{0.65f, 1.25f},
                                          kFaceHitL1{0.05f, 0.3f}, kFaceHitL3{0.3f, 0.55f};
    std::array<std::array<float, 6>, 4> body_ring_{};
    std::size_t body_ring_at_{};
    std::array<float, 6> body_cooldown_{};
    std::uint64_t body_posts_{};
    BodyHits body_hits_{};
    // sub_82481E10 with the 8-point vault graph 8B164823E008749C (x 0 .. 0.946 m/s, y 1 .. 5).
    static float body_speed_graph(float v) {
        static constexpr std::array<std::uint32_t, 8> xb{0x00000000u, 0x3EBB9F41u, 0x3EE550DEu, 0x3F056B91u, 0x3F17C3F8u, 0x3F3DB4F8u, 0x3F5CFA27u, 0x3F723DB4u};
        static constexpr std::array<std::uint32_t, 8> yb{0x3F800000u, 0x3F99999Au, 0x3FBE2BE0u, 0x3FF50753u, 0x401B6DB5u, 0x40666666u, 0x40924921u, 0x40A00000u};
        const auto x = [](std::size_t i) { return std::bit_cast<float>(xb[i]); };
        const auto y = [](std::size_t i) { return std::bit_cast<float>(yb[i]); };
        if (v < x(0)) return y(0);
        if (!(v < x(7))) return y(7);
        for (std::size_t i = 1; i < 8; ++i) {
            if (v < x(i)) {
                const float dx = x(i) - x(i - 1);
                return dx > 0.f ? std::fma((y(i) - y(i - 1)) / dx, v - x(i - 1), y(i - 1)) : y(i);
            }
        }
        return y(0);
    }

    void post_player_foley(std::uint32_t id, const char* event, float base_gain,
                           const BoardRollingAudio::CollisionMixOutput& output,
                           skate3::viewer::FrontendSound* bank = nullptr) {
        if (!bank) bank = foley_bank_.get();
        if (!bank) return;
        const float gain = std::clamp(base_gain, 0.f, 1.f) * user_gain_ * static_cast<float>(output.level) / 32767.f;
        bank->render(id, gain, static_cast<float>(output.pitch) / 4096.f, output.pan_degrees);
        const auto& pcm = bank->pcm();
        std::size_t nonzero = 0;
        std::int16_t peak = 0;
        for (const auto sample : pcm) {
            nonzero += sample != 0 ? 1u : 0u;
            peak = std::max<std::int16_t>(peak, static_cast<std::int16_t>(std::abs(static_cast<int>(sample))));
        }
        bank->play();
        std::cout << "PLAYER_FOLEY " << event << " sample=" << id << " gain=" << gain
                  << " nonzero=" << nonzero << " peak=" << peak << '\n';
    }

    void play_grind_contact(bool on, std::int32_t surface_id, std::int32_t layer,
                            float speed_mps, const RailGrindMixUpdate& mix, float master_gain) {
        if (surface_id < 0 || surface_id >= static_cast<std::int32_t>(tuning_.grind_surfaces.size()) || layer < 0 || layer > 3)
            return;
        const auto& surface = tuning_.grind_surfaces[static_cast<std::size_t>(surface_id)];
        const std::size_t event = on ? 0u : 1u, bank = surface.metal ? 1u : 0u;
        const auto id = surface.contact_ids[event][bank][static_cast<std::size_t>(layer)];
        if (id < 0 || !banks_[bank]) return;
        const float speed_value = std::clamp(((std::max(0.f, speed_mps) - 0.5f) /
                                              std::max(tuning_.grind_speed_divisor, 0.001f)) * 3.6f, 0.f, 1.f);
        const auto lerp = [speed_value](const std::array<float, 2>& endpoints) {
            return std::fma(speed_value, endpoints[0] - endpoints[1], endpoints[1]);
        };
        const auto& levels = on ? surface.on_level : surface.off_level;
        const auto& pitches = on ? surface.on_pitch : surface.off_pitch;
        const auto& gains = on ? surface.on_gain : surface.off_gain;
        const float level = lerp(levels) * gains[static_cast<std::size_t>(layer)];
        const float pitch = lerp(pitches) * (static_cast<float>(mix.pitch) / 4096.f);
        const float owner_level = static_cast<float>(std::clamp(mix.level, 0, 32767)) / 32767.f;
        const float gain = std::clamp(master_gain, 0.f, 1.f) * user_gain_ * level * owner_level;
        const float pan = static_cast<float>(mix.raw) * (360.f / 65535.f);
        banks_[bank]->render(static_cast<std::uint32_t>(id), gain, pitch, pan);
        // RECOVERED PlayGrindContact: resolve the authored route with local
        // create=true. Only the verified bus-0 route is shared here.
        if(tuning_.grind_contact_eq==0 && eq_bus0_)
            eq_bus0_->queue_one_shot(banks_[bank]->float_pcm(),"grind_contact");
        else banks_[bank]->play();
        std::cout << "GRIND_CONTACT " << (on ? "on" : "off") << " bank=" << (surface.metal ? "Skate_Metal" : "Skate_Collisions")
                  << " id=" << id << " surface=" << surface_id << " family_layer=" << layer
                  << " gain=" << gain << " pitch=" << pitch << " env=" << mix.level5
                  << " eq_bus=" << tuning_.grind_contact_eq << " shared_eq0=" << (tuning_.grind_contact_eq==0)
                  << " (environment send not implemented)\n";
    }

    static constexpr std::array<std::array<std::uint32_t, 13>, 4> kTouchIds{{
        {{1051,1052,1053,1054,1055,1056,1057,1058,1059,1060,1061,1127,1050}},
        {{1073,1074,1075,1076,1077,1078,1079,1080,1081,1082,1128,1129,1130}},
        {{1062,1063,1064,1065,1066,1067,1068,1069,1070,1071,1131,1132,1072}},
        {{1084,1085,1086,1087,1088,1089,1090,1091,1092,1093,1133,1134,1094}}
    }};
    static constexpr std::array<std::uint32_t, 3> kPopIds{1097,1098,1099};
    static constexpr std::array<std::uint32_t, 3> kPopIdsHollow{1103,1104,1105};
    static constexpr std::array<std::uint32_t, 5> kPushPlantIds{84,88,92,80,76};
    static constexpr std::array<float, 3> kPopGain{0.5f,0.75f,1.f};
    static constexpr std::array<float, 3> kPopGainHollow{0.58f,0.76f,0.99f};
    static constexpr std::array<std::array<float, 15>, 4> kTouchGain{{
        {{0.84f,1.0f,0.89f,1.0f,0.78f,0.76f,1.0f,0.7f,0.79f,0.82f,0.88f,0.76f,0.26f,0.38f,0.47f}},
        {{1.0f,1.0f,0.72f,0.77f,0.98f,0.8f,0.9f,0.98f,0.73f,1.0f,0.88f,0.83f,0.88f,0.55f,0.4f}},
        {{0.65f,1.0f,0.94f,0.59f,1.0f,0.84f,0.81f,0.97f,0.73f,0.64f,0.68f,0.63f,0.42f,0.42f,0.01f}},
        {{0.73f,0.99f,0.56f,0.79f,0.99f,0.59f,0.74f,0.91f,0.55f,0.58f,0.61f,0.59f,0.4f,0.4f,0.4f}}
    }};

    void apply_eq_bus1(skate3::viewer::FrontendSound& bank) {
        std::lock_guard lock(foot_tap_mutex_);
        eq_bus1_.reroll();
        bank.filter_last([&](std::vector<float>& pcm) { eq_bus1_.process(pcm); });
        const auto& eq = eq_bus1_.eq();
        std::cout << "EQ_BUS1 p1=" << eq[0].freq << '/' << eq[0].gain << '/' << eq[0].q
                  << " p2=" << eq[1].freq << '/' << eq[1].gain << '/' << eq[1].q << '\n';
    }

    static constexpr float kInv32767 = std::bit_cast<float>(0x38000100u);
    static constexpr float kInv4096 = std::bit_cast<float>(0x39800000u);

    double render_contacts_voice(std::uint32_t id, const BoardRollingAudio::CollisionMixOutput& output,
                                 float gain, const char* label, bool eq_bus1 = false) {
        if (!banks_[0]) return 0.0;
        const float pitch = static_cast<float>(output.pitch) * kInv4096;
        const double duration = banks_[0]->render(id, gain * user_gain_, pitch, output.pan_degrees);
        if (std::string_view(label) == "foot_board_tap") {
            std::cout << "SPLC_MEMBERS " << label << '/' << id << " samples=";
            for (const auto sample : banks_[0]->last_selected_samples()) std::cout << sample << ',';
            std::cout << '\n';
        }
        if (eq_bus1) apply_eq_bus1(*banks_[0]);
        const auto& pcm = banks_[0]->pcm();
        std::size_t nonzero = 0;
        std::int16_t peak = 0;
        for (const auto sample : pcm) {
            nonzero += sample != 0 ? 1u : 0u;
            peak = std::max<std::int16_t>(peak, static_cast<std::int16_t>(std::abs(static_cast<int>(sample))));
        }
        const auto capture_label = std::string(label) + "/" + std::to_string(id);
        // RECOVERED TakeOffGround 824B9CC8: board pop resolves shared EQ0.
        // Do not infer the other helper callers' routes from this one event.
        if(std::string_view(label)=="pop" && eq_bus0_)
            eq_bus0_->queue_one_shot(banks_[0]->float_pcm(),capture_label);
        else banks_[0]->play(capture_label.c_str());
        ++voices_started_;
        nonzero_voices_ += nonzero > 0 ? 1u : 0u;
        peak_sample_ = std::max(peak_sample_, static_cast<float>(peak) / 32768.f);
        if (std::string_view(label) == "pop") ++takeoff_posts_;
        if (std::string_view(label) == "ollie") ++ollie_posts_;
        std::cout << "COLLISION_AUDIO " << label << " sample=" << id << " level=" << output.level
                  << " gain=" << gain << " pitch=" << pitch << " pan=" << output.pan_degrees
                  << " nonzero=" << nonzero << " peak=" << peak << '\n';
        return duration;
    }

    void post_takeoff(float jump_velocity, std::uint32_t wheel_surface_tag, bool soft_wheels,
                      std::string_view scorable_name,
                      BoardRollingAudio& mixmap, float player_speed = 0.f) {
        if (!banks_[0] && !engine_) return;
        const bool hollow = mixmap.hollow_surface(wheel_surface_tag);
        // Retail Contacts +468 is not the raw launch speed: the player-state
        // bridge normalizes |Air+112| to [0,1] before the 0.25/0.42 split.
        const float contact_jump_velocity = jump_velocity > 2.65f
            ? 1.f : std::max(0.f, jump_velocity) * std::bit_cast<float>(0x3EC13521u);
        auto selector = contact_jump_velocity > 0.42f ? 2u : contact_jump_velocity > 0.25f ? 1u : 0u;
        const auto audio_trick_id = tuning_.audio_trick_id(scorable_name);
        if (audio_trick_id == 33 || audio_trick_id == 34) selector = 0;
        if (engine_) {
            // TakeOffGround 824B9CC8: the ollie (GetSpliceIndexForOllie: concrete 3C1E3B965A93594A / wood 84DFABF76D821DEC
            // at the level) in a "Splicer Wet SubMix" voice at Contacts output 14 into effect E34B48082B5BF185; DMix input
            // 0; the scrape when none plays (by the player's speed: 7A745D81E4BCABC3 above 58523180E1AD61B4, 537C97E4F64A0EE2
            // above A73073D3A33E35AE, else 9C4CDCF0DD84C281 above FB71DF2C85928859 or 537C97E4F64A0EE2 for a scraping trick)
            // and the local player's ollie L4 (C3C25A37D00712A8), both into the mastering mix. HOST: the level comes from
            // the port's launch speed split (TU3: the deck's local angular speed y against F2A1E273ABB8E9AB /
            // D7758385CDB8DC26) and the scraping trick from the port's audio trick table (TU3: PlayerPhysics trick flag).
            const float wet = static_cast<float>(mixmap.mix_level(kContactsObj, 14)) * kInv32767;
            std::int32_t ollie_cue = -1, scrape_cue = -1, l4_cue = -1;
            {
                auto& e = engine();
                auto guard = e.lock();
                rwac::release(e, e_ollie_);
                e_ollie_level_ = selector;
                e_ollie_wood_ = hollow;
                ollie_cue = e.vault.i32_at(kContactsColl, hollow ? 0x84DFABF76D821DECull : 0x3C1E3B965A93594Aull, selector);
                e_ollie_ = rwac::WetSplice::create(e, 0, ollie_cue, wet, effect(e, 0xE34B48082B5BF185ull));
            }
            mixmap.contacts_set_input(0, 32767);
            {
                auto& e = engine();
                auto guard = e.lock();
                if (!e_takeoff_scrape_) {
                    const auto f = [&](std::uint64_t key) { return e.vault.f32(kContactsColl, key); };
                    const auto cue = [&](std::uint64_t key) { return e.vault.i32(kContactsColl, key); };
                    if (player_speed > f(0x58523180E1AD61B4ull)) scrape_cue = cue(0x7A745D81E4BCABC3ull);
                    else if (player_speed > f(0xA73073D3A33E35AEull)) scrape_cue = cue(0x537C97E4F64A0EE2ull);
                    else {
                        bool any = false;
                        if (player_speed > f(0xFB71DF2C85928859ull)) { scrape_cue = cue(0x9C4CDCF0DD84C281ull); any = true; }
                        if (audio_trick_id != -1) { scrape_cue = cue(0x537C97E4F64A0EE2ull); any = true; }
                        if (!any) scrape_cue = -1;
                    }
                    if (scrape_cue >= 0) e_takeoff_scrape_ = rwac::play_splice(e, 0, scrape_cue, e.master_sub_mix);
                }
                rwac::release(e, e_ollie_l4_);
                l4_cue = e.vault.i32(kContactsColl, 0xC3C25A37D00712A8ull);
                e_ollie_l4_ = rwac::play_splice(e, 0, l4_cue, e.master_sub_mix);
            }
            ++takeoff_posts_;
            ++ollie_posts_;
            voices_started_ += 2;
            std::cout << "CONTACTS_ENGINE takeoff level=" << selector << " wood=" << hollow << " ollie_cue=" << ollie_cue
                      << " wet=" << wet << " scrape_cue=" << scrape_cue << " speed=" << player_speed << " l4_cue=" << l4_cue << '\n';
            return;
        }
        // TakeOffGround 824B9CC8: the pop Splice, then DMix input 0 = 0x7FFF (the take-off trigger the Contacts envelopes
        // start from), the scrape, the local ollie L4; all at volume 0, driven by UpdateJumpsAndLands (OwnedVoice).
        const float pop_tuning = (hollow ? kPopGainHollow : kPopGain)[selector];
        const auto pop_id = (hollow ? kPopIdsHollow : kPopIds)[selector];
        start_owned(pop_id, 2, pop_tuning, "pop", mixmap);
        ++takeoff_posts_;
        mixmap.contacts_set_input(0, 32767);
        // The retail takeoff roll is a separate layer, not a substitute for pop. PROVISIONAL selection (the port's
        // audio-trick gate); TU3 picks mpScrape by player speed thresholds and the trick type (aud_contacts_default).
        if(audio_trick_id!=-1)start_owned(1111, 7, 1.f, "takeoff_roll", mixmap);
        start_owned(1096, 12, 1.f, "ollie", mixmap);
        ++ollie_posts_;
        std::cout << "COLLISION_AUDIO takeoff jump_velocity=" << jump_velocity
                  << " contacts_jump_velocity=" << contact_jump_velocity << " selector=" << selector
                  << " hollow=" << hollow << " soft_wheels=" << soft_wheels
                  << " scorable=" << scorable_name << " audio_trick_id=" << audio_trick_id
                  << " pop_gain_source=Contacts2"
                  << " ollie_gain_source=Contacts12" << '\n';
    }

    // sub_824BBB28 (skate-audio contacts.rs plant_lift): the push foot planting plays sk8_foley 84 / 88 / 92 / 80 / 76 by
    // wheel 0's material kind, lifting 85 / 89 / 93 / 81 / 77.
    void post_push_plant(std::uint32_t wheel_surface_tag, BoardRollingAudio& mixmap, bool lift = false) {
        if (engine_) {
            // 0x824BB8D8 (plant) / 0x824BBA00 (lift): the material's SurfaceMapping word 5 picks the cue (sets B / A),
            // splice bank 7 (sk8_foley), straight into effect 748CBC9727A5347F; followed by 0x824BF268.
            const auto kind = static_cast<std::size_t>(std::clamp(mixmap.contact_material_kind(wheel_surface_tag), 0, 4));
            static constexpr std::array<std::uint64_t, 5> down{0x1A5D3CDBA6C160D0ull, 0x6C93C9BAD7B07C6Bull, 0x9CCABF46584CA16Cull,
                                                               0x57553DC3A33C9B38ull, 0x4F138972C957C8AFull};
            static constexpr std::array<std::uint64_t, 5> up{0x2D97D30AEA78BCE2ull, 0x73CB69882A79481Bull, 0x767F6CAEACB748C8ull,
                                                             0xA17BA1994B766B55ull, 0x8D8EF475983B33A8ull};
            auto& e = engine();
            auto guard = e.lock();
            auto& slot = lift ? e_push_up_ : e_push_down_;
            rwac::release(e, slot);
            const auto cue = e.vault.i32(kContactsColl, (lift ? up : down)[kind]);
            slot = rwac::play_splice(e, 7, cue, effect(e, 0x748CBC9727A5347Full));
            ++push_plant_posts_;
            ++voices_started_;
            std::cout << "CONTACTS_ENGINE " << (lift ? "push_lift" : "push_plant") << " kind=" << kind << " cue=" << cue << '\n';
            return;
        }
        if (!foley_bank_) return;
        const auto kind = static_cast<std::size_t>(std::clamp(mixmap.contact_material_kind(wheel_surface_tag), 0, 4));
        const auto output = mixmap.contacts_current_mix_output(6);
        const float owner_gain = static_cast<float>(output.level) * kInv32767;
        const float gain = owner_gain * mixmap.master_gain();
        const float pitch = static_cast<float>(output.pitch) * kInv4096;
        const auto id = lift ? kPushPlantIds[kind] + 1u : kPushPlantIds[kind];
        foley_bank_->render(id, gain * user_gain_, pitch, output.pan_degrees);
        const auto& pcm = foley_bank_->pcm();
        std::size_t nonzero = 0;
        std::int16_t peak = 0;
        for (const auto sample : pcm) {
            nonzero += sample != 0 ? 1u : 0u;
            peak = std::max<std::int16_t>(peak, static_cast<std::int16_t>(std::abs(static_cast<int>(sample))));
        }
        foley_bank_->play();
        ++push_plant_posts_;
        ++voices_started_;
        nonzero_voices_ += nonzero > 0 ? 1u : 0u;
        peak_sample_ = std::max(peak_sample_, static_cast<float>(peak) / 32768.f);
        std::cout << "COLLISION_AUDIO " << (lift ? "push_lift" : "push_plant") << " sample=" << id << " material_kind=" << kind
                  << " surface_tag=" << (wheel_surface_tag & 0x7fu) << " level=" << output.level
                  << " gain_source=Contacts6"
                  << " gain=" << gain << " pitch=" << pitch << " pan=" << output.pan_degrees
                  << " nonzero=" << nonzero << " peak=" << peak << '\n';
    }

    static std::size_t level_output(std::int32_t material, const CollisionAudioTuning& tuning) {
        const auto category = material >= 143 ? 8 : (tuning.material(material) ? tuning.material(material)->category : 0);
        switch (category) {
        case 0: return 13;
        case 1: return 14;
        case 2: return 15;
        case 3: return 16;
        case 4: return 17;
        case 5: return 18;
        case 6: return 12;
        case 7: return 19;
        case 9: return 21;
        default: return 20;
        }
    }
    static std::size_t pitch_output(std::int32_t material, const CollisionAudioTuning& tuning) {
        const auto* m = tuning.material(material);
        return material < 143 && m && m->category == 9 ? 22 : 1;
    }

    bool play_touchdown_voice(std::size_t kind, std::size_t variant, std::size_t tier,
                              const BoardRollingAudio::CollisionMixOutput& output,
                              BoardRollingAudio& mixmap) {
        if (!banks_[0]) return false;
        const auto index = std::min(3 * kind + variant, std::size_t{12});
        const auto used_tier = kind <= 2 && variant >= 2 ? std::size_t{0} : std::min(tier, std::size_t{3});
        const auto id = kTouchIds[used_tier][index];
        const auto gain_index = std::min(3 * kind + variant, std::size_t{14});
        const auto gain_tier = std::min(tier, std::size_t{3});
        // Preserve Contacts3 gating for every touchdown layer.
        const float owner_gain = static_cast<float>(output.level) * kInv32767;
        const float gain = owner_gain * kTouchGain[gain_tier][gain_index] * mixmap.master_gain();
        const float pitch = static_cast<float>(output.pitch) * kInv4096;
        banks_[0]->render(id, gain * user_gain_, pitch, output.pan_degrees);
        const auto& pcm = banks_[0]->pcm();
        std::size_t nonzero = 0;
        std::int16_t peak = 0;
        for (const auto sample : pcm) {
            nonzero += sample != 0 ? 1u : 0u;
            peak = std::max<std::int16_t>(peak, static_cast<std::int16_t>(std::abs(static_cast<int>(sample))));
        }
        // RECOVERED PlayWheelHit 824B8D48: local create on shared EQ bus 0.
        if(eq_bus0_)eq_bus0_->queue_one_shot(banks_[0]->float_pcm(),"wheel_touchdown");
        else banks_[0]->play();
        if (const auto env = SharedEnvBus::current()) // the owner one-shot bus env send (Contacts level 15)
            env->queue_one_shot(banks_[0]->float_pcm(), static_cast<float>(output.environment_send) * kInv32767);
        ++voices_started_;
        nonzero_voices_ += nonzero > 0 ? 1u : 0u;
        peak_sample_ = std::max(peak_sample_, static_cast<float>(peak) / 32768.f);
        std::cout << "COLLISION_AUDIO touchdown kind=" << kind << " variant=" << variant << " tier=" << tier
                  << " sample=" << id << " mix=" << output.level
                  << " gain_source=Contacts3"
                  << " gain=" << gain << " pitch=" << pitch << " nonzero=" << nonzero << " peak=" << peak << '\n';
        return true;
    }

    void post_touchdown(std::size_t kind, std::size_t variant, bool second_ok,
                        const BoardRollingAudio::CollisionMixOutput& output,
                        std::size_t tier, BoardRollingAudio& mixmap) {
        if (engine_) {
            engine_wheel_hit(static_cast<std::uint32_t>(kind), static_cast<std::uint32_t>(variant), second_ok, memory_136_, mixmap);
            ++touchdown_posts_;
            return;
        }
        bool second = false;
        if (variant > 1) {
            variant = 1;
            second = !second_ok || !memory_136_;
        }
        if (second) play_touchdown_voice(kind, 2, tier, output, mixmap);
        play_touchdown_voice(kind, variant, tier, output, mixmap);
        ++touchdown_posts_;
    }

    void update_touchdowns(const std::array<bool, 4>& wheel_contact, bool airborne,
                           float air_seconds, bool soft_wheels,
                           const std::array<float, 3>& position,
                           const BoardAudioSpatialFrame& spatial, float dt,
                           BoardRollingAudio& mixmap) {
        // sub_824BB330 (runs before the touchdowns; skate-audio contacts.rs manual_landing): after a manual, landing it with 3
        // or 4 wheels down plays touchdown kind 4 variant 0 and counts every wheel; 0 wheels ends the manual silently.
        {
            const auto down = std::count(wheel_contact.begin(), wheel_contact.end(), true);
            if (spatial.manual_balance) {
                in_manual_ = true;
            } else if (in_manual_ && (down == 3 || down == 4)) {
                in_manual_ = false;
                if (engine_) {
                    // CheckForManual 824BB330: the out-of-manual landing (a tick, level one) replaces the last, in a
                    // "Splicer Wet SubMix" voice at Contacts output 15 into effect 9326AEAC6E053997.
                    hit_land_type_ = (soft_wheels ? 1u : 0u) + (mixmap.hollow_surface(last_ground_surface_tag_) ? 2u : 0u);
                    const float wet = static_cast<float>(mixmap.mix_level(kContactsObj, 15)) * kInv32767;
                    auto& e = engine();
                    auto guard = e.lock();
                    rwac::release(e, e_manual_.sound);
                    const auto cue = land_cue(e.vault, 4, 0, hit_land_type_);
                    e_manual_ = {rwac::WetSplice::create(e, 0, cue, wet, effect(e, 0x9326AEAC6E053997ull)), 4, 0, hit_land_type_};
                    ++voices_started_;
                    std::cout << "CONTACTS_ENGINE out_of_manual cue=" << cue << '\n';
                } else {
                const auto output = mixmap.touchdown_contact_mix_output(0, position, spatial, dt);
                play_touchdown_voice(4, 0, soft_wheels ? 1u : 0u, output, mixmap);
                }
                ++touchdown_posts_;
                counted_wheel_.fill(true);
                std::cout << "COLLISION_AUDIO manual_landing wheels=" << down << '\n';
            } else if (in_manual_ && down == 0) {
                in_manual_ = false;
            }
        }
        const float factor = airborne ? std::clamp(air_seconds * 0.5f, 0.f, 1.f) : 0.f;
        std::array<std::uint32_t, 4> buckets{};
        for (std::size_t wheel = 0; wheel < 4; ++wheel) {
            if (factor > 0.f || wheel_contact[wheel]) {
                const auto previous = wheel_air_factor_[wheel];
                buckets[wheel] = previous >= tuning_.wheel_bucket_high ? 2u
                               : previous >= tuning_.wheel_bucket_low ? 1u : 0u;
                wheel_air_factor_[wheel] = factor;
            }
            if (!previous_wheel_contact_[wheel] && wheel_air_frames_[wheel] > 5) landed_wheel_[wheel] = false;
            if (wheel_contact[wheel] && !previous_wheel_contact_[wheel] && wheel_air_frames_[wheel] > 5)
                landed_wheel_[wheel] = true;
            previous_wheel_contact_[wheel] = wheel_contact[wheel];
            wheel_air_frames_[wheel] = wheel_contact[wheel] ? 0u : wheel_air_frames_[wheel] + 1u;
        }

        auto landed = landed_wheel_;
        std::size_t count = 0;
        std::uint32_t landing_class = 0;
        for (std::size_t wheel = 0; wheel < 4; ++wheel) {
            if (landed[wheel]) {
                if (!counted_wheel_[wheel]) {
                    ++count;
                    landing_class = std::max(landing_class, buckets[wheel]);
                } else {
                    landed[wheel] = false;
                }
            } else {
                counted_wheel_[wheel] = false;
            }
        }
        if (count == 0) return;

        const auto mix_class = landing_class == 2 ? 32767 : landing_class == 1 ? 16000 : 0;
        // The engine's wheel hits follow GetVolForWheelHit every frame, so they need no extra MixMap tick.
        hit_land_type_ = (soft_wheels ? 1u : 0u) + (mixmap.hollow_surface(last_ground_surface_tag_) ? 2u : 0u);
        const auto output = engine_ ? BoardRollingAudio::CollisionMixOutput{} : mixmap.touchdown_contact_mix_output(mix_class, position, spatial, dt);
        const std::size_t tier = soft_wheels ? 1u : 0u; // Hollow-wheel tier is not exposed by this host yet.
        const auto latch_new = [&] {
            for (std::size_t wheel = 0; wheel < 4; ++wheel)
                if (landed[wheel]) counted_wheel_[wheel] = true;
        };
        switch (count) {
        case 4:
            post_touchdown(0, landing_class, false, output, tier, mixmap);
            counted_wheel_.fill(true);
            memory_136_ = false;
            break;
        case 2: {
            const auto down = static_cast<std::size_t>(std::count(counted_wheel_.begin(), counted_wheel_.end(), true));
            if (down == 0) {
                memory_136_ = landing_class == 2;
                post_touchdown(1, landing_class, false, output, tier, mixmap);
                latch_new();
            } else if (down == 2) {
                post_touchdown(2, landing_class, true, output, tier, mixmap);
                latch_new();
                memory_136_ = false;
            } else {
                post_touchdown(0, landing_class, true, output, tier, mixmap);
                counted_wheel_.fill(true);
                memory_136_ = false;
            }
            break;
        }
        case 3:
            post_touchdown(0, landing_class, true, output, tier, mixmap);
            counted_wheel_.fill(true);
            memory_136_ = false;
            break;
        default: {
            const auto down = static_cast<std::size_t>(std::count(counted_wheel_.begin(), counted_wheel_.end(), true));
            if (down == 3) counted_wheel_.fill(true);
            else if (down == 2) {
                post_touchdown(2, landing_class, true, output, tier, mixmap);
                counted_wheel_.fill(true);
                memory_136_ = false;
            } else if (down == 1) {
                const bool memory = memory_136_;
                post_touchdown(3, landing_class, memory, output, tier, mixmap);
                memory_136_ = landing_class == 2;
                latch_new();
            } else {
                memory_136_ = landing_class == 2;
                post_touchdown(3, landing_class, false, output, tier, mixmap);
                latch_new();
            }
            break;
        }
        }
    }

    bool play_message(const std::array<std::int32_t, 2>& materials,
                      const std::array<std::int32_t, 2>& tiers,
                      const std::array<std::int32_t, 2>& levels,
                      const std::array<float, 3>& position,
                      const BoardAudioSpatialFrame& spatial,
                      float dt, BoardRollingAudio& mixmap) {
        std::array<std::optional<std::array<std::int32_t, 4>>, 2> samples{
            tuning_.sample(materials[0], materials[1], tiers[0], true),
            tuning_.sample(materials[1], materials[0], tiers[1], true)};
        if (!samples[0] && !samples[1]) return false;
        if (engine_) return engine_play_collision(materials, tiers, levels, position);

        std::int32_t max_tier = 0;
        if (tiers[0] == 3) max_tier = tiers[1];
        else if (tiers[1] != 3) max_tier = std::max(tiers[0], tiers[1]);
        const std::array<std::size_t, 2> levels_out{
            level_output(materials[0], tuning_), level_output(materials[1], tuning_)};
        const std::array<std::size_t, 2> pitches_out{
            pitch_output(materials[0], tuning_), pitch_output(materials[1], tuning_)};
        const auto outputs = mixmap.collision_mix_output(max_tier, levels_out, pitches_out, position, spatial, dt);
        bool started = false;
        for (std::size_t i = 0; i < 2; ++i) {
            if (!samples[i] || samples[i]->at(1) < 0) continue;
            const auto kind = samples[i]->at(0);
            if (kind < 0 || static_cast<std::size_t>(kind) >= banks_.size() || !banks_[kind]) continue;
            const auto mix_level = outputs[i].level;
            const auto first = static_cast<std::int32_t>((static_cast<float>(levels[i]) * kInv32767) * static_cast<float>(mix_level));
            const auto gain_word = static_cast<std::int32_t>(static_cast<float>(first) * (static_cast<float>(samples[i]->at(2)) * kInv32767));
            const auto pitch_word = static_cast<std::int32_t>(static_cast<float>(outputs[i].pitch) * (static_cast<float>(samples[i]->at(3)) * kInv4096));
            const float gain = static_cast<float>(gain_word) * kInv32767 * mixmap.master_gain();
            const float pitch = static_cast<float>(pitch_word) * kInv4096;
            const auto id = static_cast<std::uint32_t>(samples[i]->at(1));
            banks_[kind]->render(id, gain * user_gain_, pitch, outputs[i].pan_degrees);
            const auto& pcm = banks_[kind]->pcm();
            std::size_t nonzero = 0;
            std::int16_t peak = 0;
            for (const auto sample : pcm) {
                nonzero += sample != 0 ? 1u : 0u;
                peak = std::max<std::int16_t>(peak, static_cast<std::int16_t>(std::abs(static_cast<int>(sample))));
            }
            banks_[kind]->play();
            if (const auto env = SharedEnvBus::current()) // the Collision SubMix's env send (sub_824D21D0 output)
                env->queue_one_shot(banks_[kind]->float_pcm(), static_cast<float>(outputs[i].environment_send) * kInv32767);
            ++voices_started_;
            nonzero_voices_ += nonzero > 0 ? 1u : 0u;
            peak_sample_ = std::max(peak_sample_, static_cast<float>(peak) / 32768.f);
            std::cout << "COLLISION_AUDIO voice bank=" << kind << " sample=" << id << " tier=" << tiers[i]
                      << " level=" << levels[i] << " mix=" << mix_level << " gain=" << gain
                      << " pitch=" << pitch << " nonzero=" << nonzero << " peak=" << peak << '\n';
            started = true;
        }
        return started;
    }

    bool play_landing_impact(float air_seconds, std::uint32_t surface_tag,
                             const std::array<float, 3>& position,
                             const BoardAudioSpatialFrame& spatial, float dt,
                             BoardRollingAudio& mixmap) {
        if (!banks_[0] && !engine_) return false;
        const auto tag = surface_tag & 0x7fu;
        const auto material_id = tag == 0 ? 143 : static_cast<std::int32_t>(tag) - 1;
        const auto* material = tuning_.material(material_id);
        const float bucket_factor = std::clamp(air_seconds * 0.5f, 0.f, 1.f);
        const std::int32_t bucket = bucket_factor >= tuning_.wheel_bucket_high ? 2
                                  : bucket_factor >= tuning_.wheel_bucket_low ? 1 : 0;
        const std::int32_t bucket_class = bucket == 2 ? 32767 : bucket == 1 ? 16000 : 0;
        // LandGround 824BA630: DMix input 1 = 0x7FFF (the landing trigger; CheckForJumpsAndLands clears it next frame),
        // input 6 with the landing-material pair, input 2 = the landing class; the local mpLandL4 Splice starts at volume
        // 0 and follows Contacts output 13 (OwnedVoice). Before 2026-11-10 the port rendered it once at the output's
        // first-tick value, which is always 0 (no envelope yet), so the impact never sounded.
        (void)position; (void)spatial; (void)dt;
        mixmap.contacts_set_input(1, 32767);
        if (material && material->landing) mixmap.contacts_set_input(6, 32767);
        mixmap.contacts_set_input(2, bucket_class);
        if (engine_) {
            // LandGround 824BA630: the local player's land L4 (633FA94E39C1AE8F) replaces the last, into the mastering mix.
            auto& e = engine();
            auto guard = e.lock();
            rwac::release(e, e_land_l4_);
            const auto cue = e.vault.i32(kContactsColl, 0x633FA94E39C1AE8Full);
            e_land_l4_ = rwac::play_splice(e, 0, cue, e.master_sub_mix);
            ++landing_impacts_;
            ++voices_started_;
            std::cout << "CONTACTS_ENGINE land_l4 cue=" << cue << " bucket=" << bucket << '\n';
            return true;
        }
        start_owned(1095, 13, 1.f, "land", mixmap);
        ++landing_impacts_;
        std::cout << "COLLISION_AUDIO landing_impact sample=1095 surface=" << material_id << " bucket=" << bucket
                  << " gain_source=Contacts13 (per frame)\n";
        return true;
    }

public:
    void set_dark(bool dark) {
        if (dark != dark_) std::cout << "CONTACTS_DARK " << (dark ? "on" : "off") << " latch=" << dark_latch_ << '\n';
        dark_ = dark;
        if (dark) {
            dark_recent_ = true;
            dark_frames_ = 0;
        } else if (dark_frames_ >= 5) {
            dark_recent_ = false;
        } else {
            ++dark_frames_;
        }
    }
    std::uint64_t dark_land_posts() const { return dark_land_posts_; }
    std::uint64_t rail_land_posts() const { return rail_land_posts_; }
    std::uint64_t dark_scrape_posts() const { return dark_scrape_posts_; }
    static int pcm_peak(const skate3::viewer::FrontendSound& bank) {
        int peak = 0;
        for (const auto v : bank.pcm()) peak = std::max(peak, std::abs(static_cast<int>(v)));
        return peak;
    }

    void set_user_gain(float gain) {
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
    }

    // Call once at the start of the game audio frame, before all source posts.
    void begin_audio_frame(float dt) {if(eq_bus0_)eq_bus0_->advance_game_frame(dt);}

    CollisionAudioOutput(const std::filesystem::path& db_big,
                         const std::filesystem::path& audiofiles_big,
                         const std::filesystem::path& decoded_root)
        : tuning_(load_collision_audio_tuning(db_big)), decoded_root_(decoded_root) {
        eq_bus0_=SharedEqBus0::acquire(db_big);
        constexpr std::array<const char*, 3> names{"Skate_Collisions", "Skate_Metal", "HOM_Set_1"};
        for (std::size_t i = 0; i < names.size(); ++i) {
            const auto samples = decoded_root_ / names[i];
            if (!skate3::io::is_directory(samples)) continue;
            banks_[i] = std::make_unique<skate3::viewer::FrontendSound>(audiofiles_big, samples,
                std::string("data/audio/") + names[i] + ".bnk");
        }
        const auto foley_samples = decoded_root_.parent_path() / "sk8_foley";
        if (skate3::io::is_directory(foley_samples))
            foley_bank_ = std::make_unique<skate3::viewer::FrontendSound>(
                audiofiles_big, foley_samples, "data/audio/sk8_foley.bnk");
        if (foley_bank_ && eq_bus0_)
            push_producer_ = eq_bus0_->register_producer([this](float* bus, std::size_t frames) { render_push_foley(bus, frames); });
        if (banks_[0])
            contacts_output_ = std::make_unique<WinMmContactsBlockOutput>(
                [this](auto& block) { render_contacts_block(block); });
        if (rwac::AudioEngine::enabled()) {
            // The Contacts sounds on the audio engine: splice banks 0 (Skate_Collisions) and 7 (sk8_foley).
            auto& e = engine();
            bool ok = false;
            {
                auto guard = e.lock();
                ok = e.open_game_audio(audiofiles_big) && e.open_db(db_big) && e.splice_bank(0, "data/audio/Skate_Collisions.bnk") &&
                     e.splice_bank(7, "data/audio/sk8_foley.bnk") && rwac::Skate3RailContacts::open(e);
            }
            if (ok) {
                e.start_output();
                engine_ = true;
            }
            std::cout << "CONTACTS_ENGINE " << (ok ? "on" : "unavailable (old renderers)") << '\n';
        }
    }
    ~CollisionAudioOutput() { engine_release_all(); }

    void reset() {
        was_air_ = false;
        was_grinding_ = false;
        grind_contact_active_ = false;
        grind_contact_surface_ = grind_contact_family_ = -1;
        was_push_contact_ = false;
        flight_time_ = 0.f;
        frames_since_landing_ = 0;
        last_ground_surface_tag_ = 0;
        previous_wheel_contact_.fill(false);
        landed_wheel_.fill(false);
        counted_wheel_.fill(false);
        wheel_air_frames_.fill(0);
        wheel_air_factor_.fill(0.f);
        memory_136_ = false;
        tap_prev_.fill(false);
        tap_out_time_.fill(0.f);
        tap_count_ = 0;
        {
            std::lock_guard lock(foot_tap_mutex_);
            for (auto& voice : foot_tap_voices_) voice.reset();
            foot_tap_voice_active_.fill(false);
        }
        scuff_remaining_.fill(0.f);
        deck_cooldown_ = 0.f;
        engine_release_all();
        was_foot_down_.fill(false);
        was_on_foot_ = was_offboard_air_ = offboard_jump_active_ = was_falling_ = false;
        was_planting_ = was_hippy_jump_ = jump_edge_variant_ = false;
        jump_strength_ = 0;
    }

    // TU3 SFXObj_OffBoard::CheckForCloth 824E9D10: on each rising foot-down edge (the same edges CheckForFootSteps uses)
    // sub_82494840 picks by the player speed against aud_clothing E12AF885D3C3A168 {7.5, 2.5} m/s: sk8_foley 64 / 63 / 62
    // (aud_general/footstep CFE908C4 / 9055DD8D / E53C44CB), and, while the board is held in hand (OffBoard 311 -> skater
    // record A4 bit 1 -> PlayerPhysics +0x134, with off-board +0x2CC and the local player), Skate_Collisions 1123 / 1122 /
    // 1121 (88A836ED / 48E01E0E / D280EB40). UpdateCloth 824EA9C8 / UpdateRattle 824EAC38 drive them at OffBoard
    // level(3) / level(12) / 32767, pitch(1), azimuth(0); UpdateJumps 824E9AB8 the jump / apex at level(9) / level(10) / 32767.
    // None of them scales by the Master object (its outputs 0..3 are stored at +0x28..+0x34 by 824D5868 and read by
    // nothing), so the base gain is 1.
    //
    // CheckForJumps 824E9678's inputs besides the jump off the board on foot: the hippy jump trick (PlayerPhysics +0x174:
    // the scorable is ID_TRICK_HIPPYJUMP, 234), the foot plant (+0x300: PhysOut Air 448, the aerial FootPlant manager's
    // "planting") and the hippy jump strength (+0x130: 0 short, 1 normal, 2 high).
    struct OffboardJumpFrame {
        bool hippy_jump{}, planting{};
        std::int32_t hippy_strength{};
    };
    void update_offboard_foley(bool on_foot_ground, const std::array<bool, 2>& foot_down,
                               float com_speed, bool offboard_air, float com_vertical_speed, bool board_in_hand,
                               BoardRollingAudio& mixmap, const OffboardJumpFrame& jump = {}) {
        // RECOVERED (CheckForJumps 824E9678, called by UpdateParams 824E9270 for every skater, on or off the board): a
        // jump-up cloth starts on the jump off the board on foot, on the hippy jump trick's rising edge, or the tick a
        // foot plant ends (+0x300 fell). The first plays the off-board cue, the other two the hippy jump's by its
        // strength, which is kept for the way down. Only the next jump-up or the apex lets the jump-up splice go
        // (UpdateJumps 824E9AB8 never frees it when it runs out): the tick the vertical speed stops being positive with
        // one held (the one held before this tick's start), both are freed and the matching jump-down cloth plays. A
        // boneless and a no comply (state 602) set none of these: they have no jump cloth and no foot step.
        const bool jump_edge = offboard_air && was_on_foot_ && !was_offboard_air_;
        const bool hippy_edge = jump.hippy_jump && !was_hippy_jump_;
        const bool left_plant = !jump.planting && was_planting_;
        const bool falling = !(com_vertical_speed > 0.f);
        const bool jump_apex = offboard_jump_active_ && falling && !was_falling_;
        const bool jump_start = jump_edge || hippy_edge || left_plant;
        const auto jump_row = [&] { return jump_edge_variant_ ? 0u : jump_strength_ == 1 ? 2u : jump_strength_ == 2 ? 3u : 1u; };
        std::int32_t jump_up_cue = 0, jump_down_cue = 0;
        const char* jump_up_name = "jump";
        if (jump_start) {
            jump_strength_ = jump.hippy_strength;
            jump_edge_variant_ = jump_edge;
            jump_up_cue = tuning_.jump_up_ids[jump_row()];
            jump_up_name = jump_edge ? "jump" : hippy_edge ? "hippy_jump" : "plant_jump";
            offboard_jump_active_ = true;
        }
        if (jump_apex) {
            jump_down_cue = tuning_.jump_down_ids[jump_row()];
            offboard_jump_active_ = false;
        }
        was_falling_ = falling;
        was_hippy_jump_ = jump.hippy_jump;
        was_planting_ = jump.planting;
        if (engine_) {
            // CheckForCloth 824E9D10 / CheckForJumps / UpdateCloth 824EA9C8 / UpdateRattle 824EAC38 / UpdateJumps 824E9AB8
            // (skate2-audio offboard.rs `play` / `mixer_update`): each new step replaces its foot's cloth splice (sk8_foley
            // 62..64 by speed) and, holding the board, its rattle (Skate_Collisions 1121..1123); a jump replaces the
            // jump-up cloth (65), the fall replaces both with the jump-down cloth (66). Splices straight into the mastering
            // mix (no effect: these are not sub_82491108 callers), spread 1 for the local player, followed by OffBoard
            // output 3 (cloth) / 12 (rattle) / 9 (jump up) / 10 (jump down), pitch output 1, azimuth output 0.
            constexpr auto offboard = mixmap_keys::obj(1, 9, 0);
            const std::int32_t o3 = mixmap.mix_level(offboard, 3), o9 = mixmap.mix_level(offboard, 9), o10 = mixmap.mix_level(offboard, 10),
                               o12 = mixmap.mix_level(offboard, 12), pitch = mixmap.mix_pitch(offboard, 1), az = mixmap.mix_raw(offboard, 0);
            auto& e = engine();
            auto guard = e.lock();
            const auto play = [&](EngineSplice& slot, std::size_t bank, std::int32_t cue, const char* what) {
                rwac::release(e, slot);
                slot = rwac::play_splice(e, bank, cue, e.master_sub_mix);
                ++voices_started_;
                std::cout << "CONTACTS_ENGINE offboard " << what << " cue=" << cue << '\n';
            };
            if (on_foot_ground) {
                const auto band = com_speed > 7.5f ? 2 : com_speed > 2.5f ? 1 : 0;
                for (std::size_t foot = 0; foot < 2; ++foot)
                    if (foot_down[foot] && !was_foot_down_[foot]) {
                        play(e_cloth_[foot], 7, 62 + band, foot == 0 ? "walk_A" : "walk_B");
                        if (board_in_hand) play(e_rattle_[foot], 0, 1121 + band, "carry");
                    }
            }
            if (jump_start) play(e_jump_up_, 7, jump_up_cue, jump_up_name);
            if (jump_apex) {
                rwac::release(e, e_jump_up_);
                play(e_jump_down_, 7, jump_down_cue, "jump_apex");
            }
            was_foot_down_ = on_foot_ground ? foot_down : std::array<bool, 2>{};
            was_on_foot_ = on_foot_ground || offboard_air;
            was_offboard_air_ = offboard_air;
            const float dt = 1.f / 60.f; // HOST: the state's delta (the caller passes none); the splices only use it for fades
            for (auto& s : e_cloth_) rwac::follow(e, s, o3, pitch, az, dt, 1.f);
            for (auto& s : e_rattle_) rwac::follow(e, s, o12, pitch, az, dt, 1.f);
            rwac::follow(e, e_jump_up_, o9, pitch, az, dt, 1.f);
            rwac::follow(e, e_jump_down_, o10, pitch, az, dt, 1.f);
            return;
        }
        if (!foley_bank_) return;
        if (on_foot_ground) {
            const auto band = com_speed > 7.5f ? 2u : com_speed > 2.5f ? 1u : 0u;
            for (std::size_t foot = 0; foot < 2; ++foot)
                if (foot_down[foot] && !was_foot_down_[foot]) {
                    post_player_foley(62u + band, foot == 0 ? "walk_A" : "walk_B", 1.f, mixmap.offboard_mix_output(3));
                    if (board_in_hand && banks_[0])
                        post_player_foley(1121u + band, foot == 0 ? "carry_A" : "carry_B", 1.f, mixmap.offboard_mix_output(12), banks_[0].get());
                }
        }
        // BipedAir is a separate physical state, so jump_edge retains the ground/on-foot
        // fact across the transition instead of requiring both flags at once.
        if (jump_start) post_player_foley(static_cast<std::uint32_t>(jump_up_cue), jump_up_name, 1.f, mixmap.offboard_mix_output(9));
        if (jump_apex) post_player_foley(static_cast<std::uint32_t>(jump_down_cue), "jump_apex", 1.f, mixmap.offboard_mix_output(10));
        was_foot_down_ = on_foot_ground ? foot_down : std::array<bool, 2>{};
        was_on_foot_ = on_foot_ground || offboard_air;
        was_offboard_air_ = offboard_air;
    }

    void update_grind_contacts(bool grinding, std::int32_t surface, std::int32_t audio_material, std::int32_t family,
                               float speed_mps, const RailGrindMixUpdate& mix, float master_gain,
                               const std::array<float, 3>& position, const BoardAudioSpatialFrame& spatial,
                               float dt, BoardRollingAudio& mixmap) {
        const auto layer = family == 1 || family == 2 || family == 4 ? 0 : family == 5 ? 3 : 2;
        if (rail_land_buffer_ > 0.f) rail_land_buffer_ -= std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f;
        if (grinding && !grind_contact_active_) land_rail(audio_material, family, speed_mps, position, spatial, dt, mixmap);
        if (engine_) {
            // SFXObj_Rail's grind contact voices (UpdateParams 824C28B0 -> 824C3FC8 / 824C4138, ProcessUpdate 824C39E0 ->
            // 824C42A8) every frame, from the Rail MixMap outputs BoardRollingAudio read after its tick.
            rwac::RailFrame f;
            f.grinding = grinding;
            f.grind_material = surface;
            f.grind_type = family;
            f.board_speed = speed_mps;
            f.local = true;
            const rwac::RailOutputs out{mix.raw, mix.level, mix.pitch, mix.level5};
            {
                auto& e = engine();
                auto guard = e.lock();
                e_rail_.frame(e, f, out, std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f);
            }
            grind_contact_active_ = grinding;
            return;
        }
        if (surface < 0) grinding = false; // Untagged grind material: no Class_grind on/off layers
        if (grinding && !grind_contact_active_) {
            grind_contact_surface_ = surface; grind_contact_family_ = family;
            play_grind_contact(true, surface, layer, speed_mps, mix, master_gain);
            if (family == 0) play_grind_contact(true, surface, 1, speed_mps, mix, master_gain);
        } else if (!grinding && grind_contact_active_) {
            const auto old_layer = grind_contact_family_ == 1 || grind_contact_family_ == 2 || grind_contact_family_ == 4
                ? 0 : grind_contact_family_ == 5 ? 3 : 2;
            play_grind_contact(false, grind_contact_surface_, old_layer, speed_mps, mix, master_gain);
            if (grind_contact_family_ == 0) play_grind_contact(false, grind_contact_surface_, 1, speed_mps, mix, master_gain);
            grind_contact_surface_ = grind_contact_family_ = -1;
        }
        grind_contact_active_ = grinding;
    }

    // SFXObj_Contacts::LandRail 824BB0E0 (CheckForJumpsAndLands, grind entry), RECOVERED: with the
    // 0.5 s land buffer clear, the board (95) on boardslide / tipslide / darkslide or the truck (96)
    // otherwise against the grind's audio material (143 -> Metal_Solid_Round_1, 10) through the
    // collision manager: L1 over [0, split], or L3 over [split, high] above the Class_grind split.
    // INFERRED: PlayerPhysics mWheelSlide is taken as the port's normalised grind speed.
    void land_rail(std::int32_t audio_material, std::int32_t family, float speed_mps,
                   const std::array<float, 3>& position, const BoardAudioSpatialFrame& spatial,
                   float dt, BoardRollingAudio& mixmap) {
        if (rail_land_buffer_ > 0.f) return;
        const std::int32_t rail = audio_material == 143 || audio_material < 0 ? 10 : audio_material;
        const std::int32_t board = family == 1 || family == 2 || family == 5 ? 95 : 96;
        const float slide = std::clamp(((std::max(speed_mps, 0.f) - 0.5f) / std::max(tuning_.grind_speed_divisor, 0.001f)) * 3.6f, 0.f, 1.f);
        const bool l3 = slide > tuning_.grind_split;
        const std::int32_t tier = l3 ? 1 : 0;
        const float low = l3 ? tuning_.grind_split : 0.f, high = l3 ? tuning_.grind_high : tuning_.grind_split;
        const std::array<std::int32_t, 2> materials{board, rail};
        const std::array<std::int32_t, 2> tiers{tier, tuning_.material(rail) ? tier : 3};
        const std::array<std::int32_t, 2> levels{tuning_.contact_level(board, rail, tier, low, high, slide),
                                                 tuning_.material(rail) ? tuning_.contact_level(rail, board, tier, low, high, slide) : 0};
        const bool started = play_message(materials, tiers, levels, position, spatial, dt, mixmap);
        rail_land_buffer_ = 0.5f;
        ++rail_land_posts_;
        std::cout << "COLLISION_AUDIO land_rail board=" << board << " rail=" << rail << " family=" << family
                  << " slide=" << slide << " tier=" << tier << " levels=" << levels[0] << ',' << levels[1]
                  << " started=" << started << '\n';
    }

    // Retail `land_pair` poster (sub_824BA630): board material against the first newly
    // landed wheel's surface material, gated by its landing flag and scaled by latched air time.
    bool post_landing(std::uint32_t surface_tag, float air_seconds,
                      const std::array<float, 3>& position,
                      const BoardAudioSpatialFrame& spatial, float dt,
                      BoardRollingAudio& mixmap) {
        const auto tag = surface_tag & 0x7fu;
        const std::int32_t surface = tag == 0 ? 143 : static_cast<std::int32_t>(tag) - 1;
        const auto* surface_material = tuning_.material(surface);
        if (!surface_material || !surface_material->landing || !(tuning_.landing_air > 0.f)) {
            std::cout << "COLLISION_AUDIO landing_skip surface=" << surface << " valid=" << (surface_material != nullptr)
                      << " flag=" << (surface_material ? surface_material->landing : false)
                      << " air_tuning=" << tuning_.landing_air << '\n';
            return false;
        }
        const float air = std::clamp(air_seconds / tuning_.landing_air, 0.f, 1.f);
        const bool high = air >= tuning_.landing_split;
        const std::int32_t tier = high ? 1 : 0;
        const float low = high ? tuning_.landing_split : 0.f;
        const float upper = high ? tuning_.landing_high : tuning_.landing_split;
        const std::int32_t board = tuning_.landing_board;
        const auto level_a = tuning_.contact_level(surface, board, tier, low, upper, air);
        const auto level_b = tuning_.contact_level(board, surface, tier, low, upper, air);
        if (level_a == 0 || level_b == 0) {
            std::cout << "COLLISION_AUDIO landing_skip_levels surface=" << surface << " board=" << board
                      << " tier=" << tier << " value=" << air << " levels=" << level_a << ',' << level_b << '\n';
            return false;
        }
        const std::array<std::int32_t, 2> levels{
            static_cast<std::int32_t>(static_cast<float>(level_a) * tuning_.landing_scale_a),
            static_cast<std::int32_t>(static_cast<float>(level_b) * tuning_.landing_scale_b)};
        ++landing_posts_;
        const bool started = play_message({board, surface}, {tier, tier}, levels, position, spatial, dt, mixmap);
        std::cout << "COLLISION_AUDIO landing surface=" << surface << " tag=" << tag << " air=" << air_seconds
                  << " normalized=" << air << " tier=" << tier << " level=" << levels[0] << ',' << levels[1]
                  << " started=" << started << '\n';
        return started;
    }

    // Retail Contacts::deck (+668): deck material against the touched world
    // material, selected from the four-frame deck-acceleration ring.
    void update_deck(float impact, std::uint32_t deck_surface_tag, bool on_foot, bool bailing,
                     const std::array<float, 3>& position, const BoardAudioSpatialFrame& spatial,
                     float dt, BoardRollingAudio& mixmap) {
        deck_surface_tag_ = deck_surface_tag & 0x7fu;
        if (impact > 0.f && !(deck_cooldown_ > 0.f)) {
            const std::int32_t board = on_foot || bailing ? 113 : 95;
            const auto tag = deck_surface_tag & 0x7fu;
            const std::int32_t surface = tag == 0 ? 143 : static_cast<std::int32_t>(tag) - 1;
            const auto a = tuning_.impact_band(board, impact);
            const auto b = tuning_.impact_band(surface, impact);
            if (!(a.tier == 3 && b.tier == 3)) {
                const auto level = [&](std::int32_t material, std::int32_t other, const CollisionImpactBand& band) {
                    return tuning_.contact_level(material, other, band.tier, band.low, band.high, impact);
                };
                const std::array<std::int32_t, 2> materials{board, surface};
                const std::array<std::int32_t, 2> tiers{a.tier, b.tier};
                const std::array<std::int32_t, 2> levels{level(board, surface, a), level(surface, board, b)};
                const bool started = play_message(materials, tiers, levels, position, spatial, dt, mixmap);
                const auto second_tier = [](std::int32_t tier) { return tier == 2 ? 1 : 3; };
                const std::array<std::int32_t, 2> second_tiers{second_tier(a.tier), second_tier(b.tier)};
                if (!(second_tiers[0] == 3 && second_tiers[1] == 3)) {
                    const auto scale_level = [&](std::int32_t material, std::int32_t value) {
                        const auto* row = tuning_.material(material);
                        return row ? static_cast<std::int32_t>(row->scale * static_cast<float>(value)) : 0;
                    };
                    const std::array<std::int32_t, 2> second_levels{
                        scale_level(board, levels[0]), scale_level(surface, levels[1])};
                    play_message(materials, second_tiers, second_levels, position, spatial, dt, mixmap);
                }
                deck_cooldown_ = 6.f;
                std::cout << "COLLISION_AUDIO deck_impact surface=" << surface << " impact=" << impact
                          << " tiers=" << a.tier << ',' << b.tier << " levels=" << levels[0] << ',' << levels[1]
                          << " started=" << started << '\n';
            }
        }
        if (deck_cooldown_ > 0.f) deck_cooldown_ -= 1.f;
    }

    void update_landing(const std::array<bool, 4>& wheel_contact,
                        const std::array<std::uint32_t, 4>& surface_tags,
                        bool airborne, bool grinding, bool trick_active, bool push_contact,
                        std::string_view scorable_name, float jump_velocity,
                        bool soft_wheels, float dt,
                        const std::array<float, 3>& position,
                        const BoardAudioSpatialFrame& spatial,
                        BoardRollingAudio& mixmap) {
        const float frame_dt = std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f;
        // CheckForJumpsAndLands 824B90D8 clears Contacts inputs 0 / 1 / 6 every frame (the previous frame's triggers were
        // consumed by this frame's MixMap tick), then the take-off / landing posters set them again; UpdateJumpsAndLands
        // then drives the Splices from the outputs.
        mixmap.contacts_clear_triggers();
        update_owned_voices(frame_dt, mixmap);
        const bool entering_air = !was_air_ && airborne;
        const bool landed = was_air_ && !airborne;
        if (!airborne) {
            for (std::size_t wheel = 0; wheel < wheel_contact.size(); ++wheel) {
                if (wheel_contact[wheel] && surface_tags[wheel] != 0) {
                    last_ground_surface_tag_ = surface_tags[wheel];
                    break;
                }
            }
        }
        if (push_contact && !was_push_contact_) {
            const auto surface_tag = surface_tags[0] != 0 ? surface_tags[0] : last_ground_surface_tag_;
            post_push_plant(surface_tag, mixmap);
        } else if (!push_contact && was_push_contact_) {
            const auto surface_tag = surface_tags[0] != 0 ? surface_tags[0] : last_ground_surface_tag_;
            post_push_plant(surface_tag, mixmap, true);
        }
        was_push_contact_ = push_contact;
        if (entering_air) {
            flight_time_ = 0.f;
            if (trick_active && !was_grinding_ && frames_since_landing_ >= 2) {
                const float speed = std::isfinite(jump_velocity) && jump_velocity > 0.f
                    ? jump_velocity : std::abs(spatial.com_velocity[1]);
                const auto surface_tag = surface_tags[0] != 0 ? surface_tags[0] : last_ground_surface_tag_;
                const auto& v = spatial.board_velocity;
                post_takeoff(speed, surface_tag, soft_wheels, scorable_name, mixmap, std::hypot(v[0], v[1], v[2]));
            }
        }
        const float landing_air_seconds = flight_time_;
        if (airborne) flight_time_ += frame_dt;
        update_touchdowns(wheel_contact, airborne, flight_time_, soft_wheels, position, spatial, frame_dt, mixmap);
        if (landed) {
            // The host adapter already has the retail air/ground state transition
            // and solved wheel contacts. Use the first contacted tagged wheel here;
            // wheel-contact edges can be lost when the solver reports contact on
            // the transition tick, so requiring a prior per-wheel edge drops valid
            // landings.
            ++landing_edges_;
            std::uint32_t landing_tag = 0;
            std::array<std::int32_t, 4> tags{};
            for (std::size_t wheel = 0; wheel < wheel_contact.size(); ++wheel) {
                tags[wheel] = static_cast<std::int32_t>(surface_tags[wheel] & 0x7fu);
                if (!wheel_contact[wheel] || tags[wheel] == 0) continue;
                landing_tag = surface_tags[wheel];
                break;
            }
            // LandGround 824BAC18: IsDark (or hand plant) starts the dark-landing
            // sound (held at +0x1F0, Contacts level 3 / pitch 1, eEQ field
            // 8B0E030799CBDD00 = bus 1). Wheel occlusion (sub_82494D78) is not
            // modelled: PROVISIONAL unoccluded ids.
            if ((dark_ || dark_recent_) && engine_) {
                // LandGround 824BAC14..824BAEE8: the darkcatch landing replaces the last: by the deck's surface
                // (sub_82494D78: SurfaceMapping word 2 of the deck's material while it touches, else material 0) and
                // whether the air time is under 224B06562D9D5E0E, splice bank 0, in a splice voice into effect
                // 8B0E030799CBDD00.
                const bool surface = mixmap.hollow_surface(deck_surface_tag_ != 0 ? deck_surface_tag_ : 1u);
                auto& e = engine();
                auto guard = e.lock();
                rwac::release(e, e_dark_land_);
                const bool short_air = landing_air_seconds < e.vault.f32(kContactsColl, 0x224B06562D9D5E0Eull);
                const auto key = surface ? (short_air ? 0x1E86469556ACD80Aull : 0xBF22DD8BC69DDE53ull)
                                         : (short_air ? 0xF262042EAA295711ull : 0x3A2F1C788E21D92Dull);
                const auto cue = e.vault.i32(kContactsColl, key);
                e_dark_land_ = rwac::Skate3Splice::create(e, 0, cue, effect(e, 0x8B0E030799CBDD00ull));
                ++dark_land_posts_;
                ++voices_started_;
                std::cout << "CONTACTS_ENGINE dark_land cue=" << cue << " surface=" << surface << " short=" << short_air << '\n';
            } else if ((dark_ || dark_recent_) && banks_[0]) {
                const auto id = landing_air_seconds < tuning_.dark_land_air ? tuning_.dark_land_id : tuning_.dark_land_long_id;
                if (id >= 0) {
                    const auto output = mixmap.contacts_current_mix_output(3);
                    render_contacts_voice(static_cast<std::uint32_t>(id), output,
                                          static_cast<float>(output.level) * kInv32767 * mixmap.master_gain(), "dark_land", true);
                    ++dark_land_posts_;
                }
            }
            const bool impact_started = play_landing_impact(landing_air_seconds, landing_tag, position, spatial, frame_dt, mixmap);
            const bool pair_posted = landing_tag != 0 && post_landing(landing_tag, landing_air_seconds, position, spatial, frame_dt, mixmap);
            std::cout << "COLLISION_AUDIO landing_edge air=" << flight_time_ << " contacts="
                      << wheel_contact[0] << wheel_contact[1] << wheel_contact[2] << wheel_contact[3]
                      << " tags=" << tags[0] << ',' << tags[1] << ',' << tags[2] << ',' << tags[3]
                      << " impact=" << impact_started << " pair=" << pair_posted << '\n';
            flight_time_ = 0.f;
            frames_since_landing_ = 0;
        }
        if (!airborne && !grinding && !landed) frames_since_landing_ = std::min(frames_since_landing_ + 1u, 2u);
        was_air_ = airborne;
        was_grinding_ = grinding;
        if (engine_) engine_update_jumps_and_lands(frame_dt, mixmap);
    }

    // Contacts sub_824B95A0/9508/9268: a toe re-entering the deck box after
    // more than 25 ms outside starts the corresponding Skate_Collisions tap.
    void update_foot_taps(const std::array<bool, 2>& feet_in_deck_box,
                          const std::array<float, 2>& foot_speed_y,
                          bool on_foot, float dt, BoardRollingAudio& mixmap) {
        const auto now = on_foot ? std::array<bool, 2>{false, false} : feet_in_deck_box;
        const float frame_dt = std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f;
        const auto output = mixmap.contacts_current_mix_output(8);
        const skate3::viewer::FrontendSound::SpliceParams owner_params{
            static_cast<float>(output.level) * kInv32767 * mixmap.master_gain() * user_gain_,
            static_cast<float>(output.pitch) * kInv4096,
            output.pan_degrees,
            static_cast<float>(output.environment_send) * kInv32767};
        {
            std::lock_guard lock(foot_tap_mutex_);
            for (std::size_t mode = 0; mode < foot_tap_voices_.size(); ++mode) {
                auto& voice = foot_tap_voices_[mode];
                if (!voice) { foot_tap_voice_active_[mode] = false; continue; }
                voice->update(owner_params, frame_dt);
                foot_tap_voice_active_[mode] = voice->alive();
                if (!foot_tap_voice_active_[mode]) voice.reset();
            }
        }
        for (std::size_t i = 0; i < 2; ++i)
            if (!now[i]) tap_out_time_[i] += frame_dt;
        const bool rise1 = now[1] && !tap_prev_[1];
        const bool rise0 = now[0] && !tap_prev_[0];
        const auto tap = [&](std::size_t mode, float speed, float outside) {
            const auto count = tap_count_;
            const std::size_t kind = count == 0 ? 2u : count == 1 ? 0u : 1u;
            if (count == 2) tap_count_ = 0;
            if (engine_) { engine_foot_catch(mode, kind, speed, outside); return; }
            if (!(outside > 0.025f) || speed < 0.f || !banks_[0]) return;
            const std::size_t variant = speed >= 5.f ? 2u : speed >= 2.f ? 1u : 0u;
            constexpr std::array<std::array<std::uint32_t, 3>, 3> ids{{
                {{1112, 1113, 1114}}, {{1115, 1116, 1117}}, {{1118, 1119, 1120}}}};
            const float gain = static_cast<float>(output.level) * kInv32767 * mixmap.master_gain();
            // PlayFootCatch 824B9268 passes the +484 dark latch to sub_824C0B90: soft set.
            const auto id = dark_latch_ ? static_cast<std::uint32_t>(tuning_.tap_ids_soft[kind][variant]) : ids[kind][variant];
            // Retail selects the variant and advances its counter before checking
            // the per-mode Splice slot. Busy contacts still consume this return.
            if (foot_tap_voice_active_[mode]) {
                std::cout << "FOOT_BOARD_TAP busy mode=" << mode << " sample=" << id << '\n';
                return;
            }
            {
                std::lock_guard lock(foot_tap_mutex_);
                eq_bus1_.reroll();
                auto voice = banks_[0]->start_playback(id, {0.f, owner_params.pitch, owner_params.azimuth,
                                                             owner_params.environment_send});
                // Retail CheckForFootCatches starts the Splice before ProcessUpdate
                // updates the catch slots in the same frame. Apply that first owner
                // update now; otherwise the short onset click is rendered at zero
                // gain while delayed friction layers begin after the gain rises.
                voice.update(owner_params, frame_dt);
                const auto selected = voice.selected_samples();
                std::cout << "SPLC_MEMBERS foot_board_tap/" << id << " samples=";
                for (const auto sample : selected) std::cout << sample << ',';
                std::cout << '\n';
                foot_tap_voice_active_[mode] = voice.alive();
                foot_tap_voices_[mode] = std::make_unique<SplicePlayback>(std::move(voice));
            }
            ++voices_started_;
            nonzero_voices_++;
            ++foot_tap_posts_;
            std::cout << "FOOT_BOARD_TAP mode=" << mode << " kind=" << kind << " dark=" << dark_latch_
                      << " outside=" << outside << " speed_y=" << speed << " gain=" << gain
                      << " environment_send=" << owner_params.environment_send << '\n';
        };
        if (rise1) {
            if (rise0) {
                tap_count_ = 0;
                tap(2, std::max(foot_speed_y[0], foot_speed_y[1]),
                    std::max(tap_out_time_[0], tap_out_time_[1]));
                tap_out_time_.fill(0.f);
            } else {
                ++tap_count_;
                tap(0, foot_speed_y[1], tap_out_time_[1]);
                tap_out_time_[1] = 0.f;
            }
        } else if (rise0) {
            ++tap_count_;
            tap(1, foot_speed_y[0], tap_out_time_[0]);
            tap_out_time_[0] = 0.f;
        }
        tap_prev_ = now;
        if (engine_) {
            // 0x824BEBD8 (first in ProcessUpdate): each catch follows Contacts output 8, pitch output 1, azimuth output 0,
            // its env send at output 21.
            const std::int32_t vol = mixmap.mix_level(kContactsObj, 8), pitch = mixmap.mix_pitch(kContactsObj, 1),
                               az = mixmap.mix_raw(kContactsObj, 0), wet = mixmap.mix_level(kContactsObj, 21);
            auto& e = engine();
            auto guard = e.lock();
            for (auto& sound : e_catch_) rwac::follow(e, sound, vol, pitch, az, wet, frame_dt);
        }
    }

    // PlayFootCatch 824B9268 for TU3 foot `foot` (the port's tap mode): with the time off the board above
    // 6BFB6A3F22AAF797 ms and the speed at least B63CC740D29AD118, the level by E1F87C4937E3CCA2 / 7D1CA200987AA109, the
    // catch type's cue (sub_824C0B90; the inverted set while the darkcatch latch holds) at that level from the foot-catch
    // collection, splice bank 0, in a splice voice into effect F61F2797B24868D9, unless the foot's slot still sounds.
    // HOST: the hippy-jump levels are not modelled.
    void engine_foot_catch(std::size_t foot, std::size_t kind, float speed, float time) {
        auto& e = engine();
        auto guard = e.lock();
        const auto& v = e.vault;
        if (!(time > v.f32(kCatchColl, 0x6BFB6A3F22AAF797ull) * 0.001f) || !(speed >= v.f32(kCatchColl, 0xB63CC740D29AD118ull))) return;
        const std::uint32_t level = speed >= v.f32(kCatchColl, 0xE1F87C4937E3CCA2ull) ? 2u
                                  : speed >= v.f32(kCatchColl, 0x7D1CA200987AA109ull) ? 1u : 0u;
        const std::uint64_t key = dark_latch_
            ? (kind == 0 ? 0xDB56952676D7122Eull : kind == 1 ? 0x0ACFCB7E532B7A0Bull : 0x7EA37827E4228614ull)
            : (kind == 0 ? 0x6F133132EF3F8063ull : kind == 1 ? 0xE518088F4E61203Aull : kind == 3 ? 0x3AC5AA2D2010B49Cull : 0x4CFF36855CA04B6Full);
        const auto cue = v.i32_at(kCatchColl, key, level);
        if (e_catch_[foot]) {
            std::cout << "CONTACTS_ENGINE foot_catch busy foot=" << foot << " cue=" << cue << '\n';
            return;
        }
        e_catch_[foot] = rwac::Skate3Splice::create(e, 0, cue, effect(e, 0xF61F2797B24868D9ull));
        ++voices_started_;
        ++foot_tap_posts_;
        std::cout << "CONTACTS_ENGINE foot_catch foot=" << foot << " kind=" << kind << " level=" << level << " inverted=" << dark_latch_
                  << " cue=" << cue << " time=" << time << " speed=" << speed << '\n';
    }
    // PlayFootScrapeSound 824B97A8: TU3 foot `foot`'s scrape (733C45DF5B638ECB, inverted F2866EE0540CDF05 while the
    // darkcatch latch holds, element `foot`), splice bank 7, straight into effect 0D73DB849EC8E2B2. Engine lock held.
    void engine_foot_scrape(rwac::AudioEngine& e, std::size_t foot) {
        const auto cue = e.vault.i32_at(kContactsColl, dark_latch_ ? 0xF2866EE0540CDF05ull : 0x733C45DF5B638ECBull, static_cast<std::uint32_t>(foot));
        e_scrape_[foot] = rwac::play_splice(e, 7, cue, effect(e, 0x0D73DB849EC8E2B2ull));
        ++voices_started_;
        ++foot_scuff_posts_;
        std::cout << "CONTACTS_ENGINE foot_scrape foot=" << foot << " inverted=" << dark_latch_ << " cue=" << cue << '\n';
    }

    // Contacts sub_824B9948/97A8: planted feet moving across the deck play
    // the sk8_foley scuff members while more than one wheel is grounded.
    void update_foot_scuffs(const std::array<bool, 2>& feet_in_deck_box,
                            const std::array<float, 2>& foot_speed_xz,
                            std::uint32_t wheel_count, bool on_foot, float dt,
                            BoardRollingAudio& mixmap) {
        const float frame_dt = std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f;
        if (engine_) {
            // CheckForFootScrapes 824B9948 (the port's planted-foot trigger; its foot i is TU3 foot 1 - i) and its tail:
            // while dark the latch is set; the frame it clears, TU3 foot 0 scrapes the board back over (inverted cue)
            // unless its scrape still sounds. UpdateFootCatches 824BF4A8 then drives them: output 9, pitch output 1.
            const std::int32_t vol = mixmap.mix_level(kContactsObj, 9), pitch = mixmap.mix_pitch(kContactsObj, 1),
                               az = mixmap.mix_raw(kContactsObj, 0);
            auto& e = engine();
            auto guard = e.lock();
            for (std::size_t i = 0; i < 2; ++i) {
                const std::size_t foot = 1 - i;
                if (on_foot || wheel_count <= 1 || !feet_in_deck_box[i] || foot_speed_xz[i] <= 0.35f || e_scrape_[foot]) continue;
                engine_foot_scrape(e, foot);
            }
            if (dark_) {
                dark_latch_ = true;
            } else if (dark_latch_) {
                if (!e_scrape_[0]) { engine_foot_scrape(e, 0); ++dark_scrape_posts_; }
                dark_latch_ = false;
            }
            for (auto& sound : e_scrape_) rwac::follow(e, sound, vol, pitch, az, frame_dt);
            return;
        }
        for (std::size_t i = 0; i < 2; ++i) {
            scuff_remaining_[i] = std::max(0.f, scuff_remaining_[i] - frame_dt);
            if (on_foot || wheel_count <= 1 || !feet_in_deck_box[i] ||
                foot_speed_xz[i] <= 0.35f || scuff_remaining_[i] > 0.f || !foley_bank_) continue;
            const auto output = mixmap.contacts_current_mix_output(9);
            const float gain = static_cast<float>(output.level) * kInv32767 * mixmap.master_gain() * user_gain_;
            const std::uint32_t id = dark_latch_
                ? static_cast<std::uint32_t>(tuning_.scuff_ids_soft[i == 0 ? 1 : 0]) : i == 0 ? 94u : 95u;
            scuff_remaining_[i] = static_cast<float>(foley_bank_->render(
                id, gain, static_cast<float>(output.pitch) * kInv4096, output.pan_degrees));
            apply_eq_bus1(*foley_bank_);
            foley_bank_->play();
            ++foot_scuff_posts_;
            std::cout << "FOOT_BOARD_SCUFF foot=" << i << " sample=" << id
                      << " speed_xz=" << foot_speed_xz[i] << " level=" << output.level
                      << " gain=" << gain << " duration=" << scuff_remaining_[i] << '\n';
        }
        // CheckForFootScrapes tail: IsDark sets the latch; the first frame after it
        // clears plays scrape 0 (retail index 0 = this port's foot-1 slot) with the
        // latch still set (soft id), ungated by wheels or speed, then clears it.
        if (dark_) {
            dark_latch_ = true;
        } else if (dark_latch_) {
            if (!(scuff_remaining_[1] > 0.f) && foley_bank_) {
                const auto output = mixmap.contacts_current_mix_output(9);
                const float gain = static_cast<float>(output.level) * kInv32767 * mixmap.master_gain() * user_gain_;
                const auto id = static_cast<std::uint32_t>(tuning_.scuff_ids_soft[0]);
                scuff_remaining_[1] = static_cast<float>(foley_bank_->render(
                    id, gain, static_cast<float>(output.pitch) * kInv4096, output.pan_degrees));
                apply_eq_bus1(*foley_bank_);
                foley_bank_->play();
                ++foot_scuff_posts_;
                ++dark_scrape_posts_;
                std::cout << "DARK_END_SCRAPE sample=" << id << " level=" << output.level << " gain=" << gain
                          << " duration=" << scuff_remaining_[1] << " nonzero_peak=" << pcm_peak(*foley_bank_) << '\n';
            }
            dark_latch_ = false;
        }
    }

    std::uint64_t landing_edges() const { return landing_edges_; }
    // RECOVERED (UpdateFootSteps 824EAEA8): the shoe step's "initiate jump" is true while a jump-up splice is held (from
    // any of CheckForJumps' three starts until the apex frees it), besides its own ten ticks after a plant.
    bool offboard_jump_held() const { return offboard_jump_active_; }
    std::uint64_t landing_impacts() const { return landing_impacts_; }
    std::uint64_t landing_posts() const { return landing_posts_; }
    std::uint64_t touchdown_posts() const { return touchdown_posts_; }
    std::uint64_t takeoff_posts() const { return takeoff_posts_; }
    std::uint64_t ollie_posts() const { return ollie_posts_; }
    std::uint64_t push_plant_posts() const { return push_plant_posts_; }
    std::uint64_t foot_tap_posts() const { return foot_tap_posts_; }
    std::uint64_t foot_scuff_posts() const { return foot_scuff_posts_; }
    std::uint64_t voices_started() const { return voices_started_; }
    std::uint64_t nonzero_voices() const { return nonzero_voices_; }
    float peak_sample() const { return peak_sample_; }
    const CollisionAudioTuning& tuning() const { return tuning_; }
};

} // namespace skate3::viewer::audio
