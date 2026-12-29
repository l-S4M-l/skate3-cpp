// The crowd of a contest, RECOVERED (TU3; the same rules in Wispp's skate2-audio world/crowd.rs and system_contest.rs; research/CONTESTS.md 8).
//  * Five pods of a small crowd (aud_crowds crowd_type 1) stand at the crowd places of the map's .ems files (eVolumeType 7, some hundred people each);
//    an arena's (2) one pod is all round the camera and murmurs too. A pod plays c_crowd_behaviour (the arena's also c_crowd_ambience) of the
//    challenge's banks through the mixer's slot 7 (CSTATEMGR_Crowd, SFXObj_Crowd 824E01A8 / 824E09D8 / 824E0678).
//  * A place is open in the game states its flags name: a contest's first scene has NISSpeaker's, its first round ContestSpeaker's, and every later
//    scene or round the next one (8248AF30, 8248B688; Restart 8248B7D0 begins again).
//  * It cheers for what a skater banks (824BFA48, 824F3260: louder up to the record's maximum, silent below its minimum, another skater's points count
//    less), gasps when the player falls, and has an opening cheer at every countdown (StartCrowds 824F36C0). Only the places the camera is in are heard.
//  HOST: TU3's spectators on foot cheer too (the banks for three, five and ten); the port has none. The banks stay loaded after the contest. A cheer
//  is told for two updates, not one: the sound's program looks every 32 ms, and the game's updates come with its picture.
#pragma once

#include "world_emitters.hpp"

namespace skate3::viewer::audio {

class CrowdAudio {
    struct Tuning { // aud_crowds
        int type = 0, opening = 0, least = 0, most = 0;
        float others = 0.f, master = 1.f, wet = 1.f, dry = 1.f, murmur = 1.f, cheer = 1.f;
    };
    struct Pod {
        std::array<float, 3> at{};
        rwac::aems::ClassObject voice;                 // c_crowd_behaviour
        std::optional<rwac::aems::ClassObject> murmur; // c_crowd_ambience
        float murmur_up = 0.f;                         // it comes up from nothing
        int telling = 0;                               // for how many updates it is still told to cheer or to gasp
    };
    // The words of the two classes that change.
    enum Word { kVolume = 0, kAzimuth = 1, kPitch = 2, kDry = 3, kWet = 4, kLowPass = 5 };
    enum VoiceWord { kIntensity = 8, kCheer = 9, kGasp = 10, kPlayerCheers = 11, kPlayerGasps = 12, kOtherCheers = 13, kOtherGasps = 14, kOther = 15, kApplause = 19,
                     kVenue = 21, kDistance = 23, kGroup = 24, kSmallSample = 25, kLargeSample = 26 };
    enum MurmurWord { kMurmur = 8, kHeat = 9, kMurmurVenue = 10, kMurmurGasp = 11, kMurmurCheer = 12 };

    std::filesystem::path audiofiles_;
    std::shared_ptr<const assets::AttribDatabase> db_;
    bool loaded_ = false, opening_ = false;
    Tuning tuning_;
    std::optional<std::uint32_t> scene_state_;
    std::uint32_t round_state_ = 0;
    std::uint32_t state_ = 0;                               // AudioSystem +852: the game state whose places are open
    bool by_scene_ = false, first_scene_ = false, fresh_ = false; // +856 a scene has set it, +857 it is NISSpeaker's, +858 no round yet
    std::vector<Pod> pods_;
    std::vector<std::size_t> inside_;                       // the open places the camera is in, as it entered them
    int held_ = 0, held_for_ = 0, last_held_ = 0;           // the player's points, kept for five ticks
    bool falling_ = false, was_falling_ = false, lost_air_ = false;
    int gasp_in_ = 0;
    std::vector<int> others_;
    int small_sample_ = 0, large_sample_ = 0;
    float since_ = 0.f;
    int cheers_ = 0, gasps_ = 0, unheard_ = 0;              // for the log
    std::uint32_t random_ = 0x2545F491u;

    std::uint32_t next_random() { random_ ^= random_ << 13; random_ ^= random_ >> 17; random_ ^= random_ << 5; return random_; }
    bool arena() const { return tuning_.type == 2; }
    static std::uint32_t valid(std::uint32_t state) { return state == 0 || state == 0x80000u ? 4u : state; }
    static std::uint32_t next(std::uint32_t state) { return state > 0x1000u ? 4u : state * 2u; }
    static float distance(const std::array<float, 3>& a, const std::array<float, 3>& b) { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); }

    void start() { // StartCrowds: the pods wait where the skater is, silent until a place takes them
        if (!pods_.empty()) return;
        const int venue = arena() ? 7 : 1;
        auto& engine = rwac::AudioEngine::get();
        const auto guard = engine.lock();
        for (int i = arena() ? 1 : 5; i > 0; --i) {
            std::vector<std::int32_t> voice(27), murmur(13);
            voice[kPitch] = murmur[kPitch] = 4096;
            voice[kLowPass] = murmur[kLowPass] = 24000;
            voice[kVenue] = murmur[kMurmurVenue] = venue;
            Pod pod;
            if (arena()) pod.murmur = engine.aems.create_object("c_crowd_ambience", std::move(murmur));
            pod.voice = engine.aems.create_object("c_crowd_behaviour", std::move(voice));
            pods_.push_back(std::move(pod));
        }
    }
    // PlayCrowdSound: `score` points, or a fall.
    void react(const std::vector<EmitterRecord>& places, const std::array<float, 3>& skater, int score, bool fall, bool other) {
        int loud = 0;
        if (score > 0) {
            loud = tuning_.most > 0 ? static_cast<int>(static_cast<std::int64_t>(score) * 1000 / tuning_.most) : 1000;
            if (other) loud = static_cast<int>(tuning_.others * static_cast<float>(loud));
            if (loud < tuning_.least) return;
            loud = (std::min)(loud, 1000);
        }
        small_sample_ = static_cast<int>(next_random() % 6u);
        large_sample_ = static_cast<int>(next_random() & 7u);
        const std::size_t heard = arena() ? 1 : (std::min)(pods_.size(), inside_.size());
        for (std::size_t i = 0; i < heard; ++i) {
            auto& pod = pods_[i];
            auto& w = pod.voice.data;
            pod.at = arena() ? skater : places[inside_[i]].position;
            w[kGroup] = arena() ? 0 : std::clamp(places[inside_[i]].patch, 0, 5);
            w[kOther] = other;
            w[fall ? kGasp : kCheer] = 1;
            if (!fall) w[kIntensity] = loud;
            w[kSmallSample] = std::exchange(small_sample_, (small_sample_ + 1) % 6);
            w[kLargeSample] = std::exchange(large_sample_, (large_sample_ + 1) % 8);
            pod.telling = 2;
            if (pod.murmur) {
                pod.murmur->data[fall ? kMurmurGasp : kMurmurCheer] = 1;
                if (!fall) pod.murmur->data[kHeat] = loud;
            }
        }
        ++(heard == 0 ? unheard_ : fall ? gasps_ : cheers_);
    }
    void release() {
        if (pods_.empty()) return;
        auto& engine = rwac::AudioEngine::get();
        const auto guard = engine.lock();
        for (auto& pod : pods_) {
            engine.aems.release_object(std::move(pod.voice));
            if (pod.murmur) engine.aems.release_object(std::move(*pod.murmur));
        }
        pods_.clear();
    }

public:
    CrowdAudio(std::filesystem::path audiofiles, const std::filesystem::path& db_big) : audiofiles_(std::move(audiofiles)), db_(assets::shared_attrib_database(db_big)) {}
    ~CrowdAudio() { release(); }
    CrowdAudio(const CrowdAudio&) = delete;
    CrowdAudio& operator=(const CrowdAudio&) = delete;

    // ContestLoad: challenge_local_data's CrowdTuning (an aud_crowds record), its banks (eCrowdSFX), NISSpeaker and ContestSpeaker.
    void load(std::uint64_t tuning, const std::vector<int>& banks, std::optional<std::uint32_t> scene_state, std::uint32_t round_state) {
        const auto* record = db_->find_collection(0xF35366A61ECC673Dull, tuning);
        if (!record) { std::cout << "CROWD unavailable: no aud_crowds record " << std::hex << tuning << std::dec << std::endl; return; }
        const auto whole = [&](std::uint64_t key) { const auto f = db_->resolve_field(*record, key); return f && f->value ? f->value->as_int32() : 0; };
        const auto real = [&](std::uint64_t key, float otherwise) { const auto f = db_->resolve_field(*record, key); return f && f->value ? f->value->as_float() : otherwise; };
        tuning_ = {whole(0x7A62C24F8EE38B07ull), whole(0x67B6337FB0A104A8ull), whole(0x7569829348C2B06Dull), whole(0x42E9E733427AF21Dull),
                   real(0xAE9244CB530A6F8Aull, 0.f), real(0x05B6A504C779692Cull, 1.f), real(0xE63495A293838642ull, 1.f), real(0xC4D70B8F313D7F8Dull, 1.f),
                   real(0x35DC566DC649D77Eull, 1.f), real(0x68CC0EBFC0024609ull, 1.f)};
        if (tuning_.type <= 0) return;
        scene_state_ = scene_state;
        round_state_ = round_state;
        loaded_ = fresh_ = true;
        std::cout << "CROWD of a contest: " << (arena() ? "an arena" : "small") << ", banks";
        auto& engine = rwac::AudioEngine::get();
        const auto guard = engine.lock();
        if (engine.open_game_audio(audiofiles_))
            for (const int bank : banks) {
                static constexpr std::array<const char*, 9> kBanks{nullptr, nullptr, nullptr, "crowds_hundreds_a", "crowds_hundreds_b", nullptr, "arena_ambience", "arena_cheers", "arena_ohhs"};
                if (bank < 0 || bank >= 9 || !kBanks[static_cast<std::size_t>(bank)]) continue;
                const std::string name = kBanks[static_cast<std::size_t>(bank)];
                std::cout << ' ' << name << (engine.aems_bank("data/audio/" + name + ".abk") ? "" : " (missing)");
            }
        std::cout << std::endl;
    }
    // A cutscene of `type` (NIS.eSceneType) begins, no replay.
    void scene(int type) {
        if (!loaded_ || by_scene_ || (type == 27 && !fresh_)) return; // (27: a race's end)
        if (state_) state_ = next(state_);
        else {
            state_ = valid(scene_state_.value_or(0));
            first_scene_ = scene_state_.has_value();
        }
        by_scene_ = true;
    }
    // A round's countdown. (The opening cheer comes from the places open until now.)
    void countdown() {
        if (!loaded_) return;
        opening_ = true;
        if (!state_ || std::exchange(first_scene_, false)) state_ = valid(round_state_);
        else if (!by_scene_) state_ = next(state_);
        by_scene_ = fresh_ = false;
    }
    void restart() {
        if (!loaded_) return;
        state_ = 0;
        by_scene_ = first_scene_ = false;
        fresh_ = true;
    }
    template <class Mix>
    void unload(Mix& mix) {
        if (loaded_) std::cout << "CROWD of a contest gone: " << cheers_ << " cheers and " << gasps_ << " gasps, " << unheard_ << " with no place near" << std::endl;
        cheers_ = gasps_ = unheard_ = 0;
        for (std::uint32_t g = 0; g < pods_.size(); ++g) mix.mix_input(mixmap_keys::ctl(7, 0, g), 15, 0);
        release();
        inside_.clear();
        others_.clear();
        loaded_ = opening_ = by_scene_ = first_scene_ = fresh_ = lost_air_ = false;
        state_ = 0;
    }

    // Once per simulation tick: what the player has banked in it, whether a fall is on, and whether it took an air's points.
    void player(int points, bool falling, bool lost_air) {
        if (points > 0) { held_ = points; held_for_ = 5; }
        else if (held_for_ > 0 && --held_for_ == 0) held_ = 0;
        falling_ = falling;
        lost_air_ |= lost_air;
    }
    void other(int points) { if (!pods_.empty()) others_.push_back(points); }

    // Every simulation tick; the audio's own 30 updates a second come out of it. `mix`: the MixMap of the world's sounds.
    template <class Mix>
    void update(const std::vector<EmitterRecord>& places, const std::array<float, 3>& camera, const std::array<float, 3>& forward, const std::array<float, 3>& skater,
                float dt, Mix& mix) {
        if (!loaded_ || (since_ += dt) < 0.999f / 30.f) return;
        since_ = (std::min)(since_ - 1.f / 30.f, 1.f / 30.f);
        if (std::exchange(opening_, false)) {
            start();
            react(places, skater, tuning_.opening, false, false);
        }
        // the player's points as they rise over those of the last update, and the gasp: with the points an air loses, else four updates into the fall
        const int rise = (std::max)(0, held_ - std::exchange(last_held_, held_));
        bool gasp = std::exchange(lost_air_, false);
        if (!falling_) gasp_in_ = 0;
        else if (!was_falling_) gasp_in_ = 4;
        was_falling_ = falling_;
        if (gasp) gasp_in_ = 0;
        else if (gasp_in_ > 0 && --gasp_in_ == 0) gasp = true;
        if (!pods_.empty()) {
            if (rise > 0 || gasp) react(places, skater, rise, gasp, false);
            for (const int points : others_) react(places, skater, points, false, true);
        }
        others_.clear();
        // the emitter system: which places are open and hold the camera
        const auto in = [&](std::size_t i) { return (!places[i].states || (places[i].states & state_)) && emitter_reach(places[i], camera); };
        std::erase_if(inside_, [&](std::size_t i) { return !in(i); });
        for (std::size_t i = 0; i < places.size(); ++i)
            if (std::find(inside_.begin(), inside_.end(), i) == inside_.end() && in(i)) inside_.push_back(i);
        if (pods_.empty()) return;

        const auto azimuth = [&](const std::array<float, 3>& at) {
            const float rx = at[0] - camera[0], rz = at[2] - camera[2];
            if (std::hypot(forward[0], forward[2]) < 1e-4f || std::hypot(rx, rz) < 1e-4f) return 0;
            const float turns = std::atan2(rx * -forward[2] + rz * forward[0], rx * forward[0] + rz * forward[2]) / 6.2831853071795864769f;
            return static_cast<int>(std::lround((turns < 0.f ? turns + 1.f : turns) * 65536.f)) & 0xFFFF;
        };
        const auto q15 = [](float v) { return std::clamp(static_cast<std::int32_t>(v * 32767.f), 0, 0x7FFF); };
        for (std::uint32_t g = 0; g < pods_.size(); ++g) {
            auto& pod = pods_[g];
            const auto place = mixmap_keys::ctl(7, 0, g), out = mixmap_keys::obj(7, 0, g);
            const float away = distance(camera, pod.at);
            const int around = azimuth(pod.at);
            mix.mix_input_f32(place, 0, distance(skater, pod.at));
            mix.mix_input_f32(place, 1, away);
            mix.mix_input(place, 2, around);
            mix.mix_input(place, 3, around);
            mix.mix_input(place, 15, 1);
            auto& w = pod.voice.data;
            const int level = static_cast<int>(tuning_.master * static_cast<float>(mix.mix_level(out, arena() ? 2 : 3)));
            const int pitch = mix.mix_pitch(out, 4);
            const int cheer = q15(tuning_.cheer);
            w[kVolume] = std::clamp(level, 0, 0x7FFF);
            w[kAzimuth] = mix.mix_raw(out, 0) & 0xFFFF;
            w[kPitch] = std::clamp((static_cast<int>(g) * 230 + 4096 - 230) * pitch / 4096, 0, 0x2000);
            w[kDry] = q15(tuning_.dry);
            w[kWet] = q15(tuning_.wet);
            w[kPlayerCheers] = w[kPlayerGasps] = w[kOther] ? 0 : cheer;
            w[kOtherCheers] = w[kOtherGasps] = w[kOther] ? cheer : 0;
            w[kApplause] = cheer;
            w[kDistance] = static_cast<int>((std::min)(away, 1000.f));
            if (pod.murmur) {
                auto& m = pod.murmur->data;
                m[kVolume] = std::clamp(static_cast<int>(static_cast<float>(level) * pod.murmur_up), 0, 0x7FFF);
                pod.murmur_up = (std::min)(1.f, pod.murmur_up + .005f);
                m[kAzimuth] = w[kAzimuth];
                m[kPitch] = std::clamp(pitch, 0, 0x2000);
                m[kDry] = w[kDry];
                m[kWet] = w[kWet];
                m[kMurmur] = q15(tuning_.murmur);
                pod.at = camera;
            }
        }
        auto& engine = rwac::AudioEngine::get(); // (never held while the mixer is asked)
        const auto guard = engine.lock();
        for (auto& pod : pods_) {
            engine.aems.set_member_data(pod.voice);
            if (pod.murmur) engine.aems.set_member_data(*pod.murmur);
            if (pod.telling == 0 || --pod.telling > 0) continue;
            pod.voice.data[kCheer] = pod.voice.data[kGasp] = 0;
            if (pod.murmur) pod.murmur->data[kMurmurCheer] = pod.murmur->data[kMurmurGasp] = 0;
        }
    }
};

} // namespace skate3::viewer::audio
