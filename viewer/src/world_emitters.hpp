// TU3 static map sound emitters (EmitterSystem / CSTATEMGR_Emitter, eVolumeType 1), RECOVERED: the spec is
// side-session-notes/.../sounds-emitters-spec.md (TU3 CheckVolume 828EAA30, sub_824A1E48 / sub_824A2030 / sub_824DCF08 /
// sub_828EB0F0; skate-audio game_audio/emitters.rs + native.rs, GPL-3.0-only, license in
// docs/licenses/skate-audio-reference-GPL-3.0.txt).
//  * A map's .ems files: world row `dist_<stem>` field 99D6E51C9E20A663 (RefSpec) -> class F4917ACACAFAF913 field
//    65FA976EF23A314E (file names, load order). Each file in audiofiles.big data/audio/<name>.ems: BE u32 count, then
//    72-byte records {u32 index, u32 flags, f32 pos[3], f32 extent[3], f32 core, f32 forward[3], u64 sound id, f32 gains[4]}.
//  * The sound id is an aud_emitter (F0CEF367088EFFF8) record: eVolumeType 6D18B8674D7E5337 (1 = sound emitter), volume
//    4D518FDEBF91B7FE (1.0), bank_file BE88128A30BE926E, patch C493ED34D1D32521 (the c_emitter selector), falloff
//    F209C093F40A4CCC (0 (1-d)^2, 1 1-d, else flat). A record with flags is there only in the game states they name: the
//    places of a contest's crowd (7, crowd_audio.hpp) and its loudspeakers (6, not ported).
//  * Listener = the camera. Sphere (equal extents) d = |L-P| / ex, else the oriented ellipsoid (forward / up / side
//    semi-axes ex / ey / ez); reached while d < 1; the inner core s0 remaps d (0 inside). level = clamp(volume x falloff).
//  * Five CSTATEMGR_Emitter states (MixMap Emitter instances g = 0..4, lowest free first), handed to reached records in
//    discovery order (no priority). A started record posts c_emitter (its bank's own program plays it) and is
//    redelivered every frame: w0 32767, w1 = Emitter out4 x level, w2 = out8 x level, w3 = out0 (pan), w4 = out5 pitch,
//    w5 = out6 low-pass, w8 = clamp(patch, 0, 500). The state's 3-D block (ctl(6, 0, g)): in0 / in1 distance to the
//    skater / camera (f32), in2 / in3 azimuth, in15 = 1 active. Leaving releases at once (the program's destructor
//    decides the tail) and frees the state (in15 = 0).
//  * c_emitter_utility (emitter_utility.abk) is posted once and walked with them on one shared global table and
//    function bus (random_vol_gbl / random_pitch_gbl and the *_msg -> *_snd shuffles the banks read).
//  * Region random one-shots (sirens, dogs, horns...): the district's world-painter layer `audio_emitters` at the
//    skater's x, z selects an aud_wp_emitters set (39A2DE0232912CE5: min / max level, min / max interval, sounds =
//    aud_emitter RefSpecs, weights). A set change rebuilds it; at most two entries are "loaded" (weighted picks among the
//    unloaded); past the interval (min + (max - min) x (rand % 1000) / 1000) the loaded idle entry loaded longest ago posts a
//    NON-positional c_emitter through the same five states (w1 = Emitter out2 x level, w2 = out7 x level, w3 = a fixed
//    random pan, w4 = out1, w5 = out3, w8 = patch; level = volume x L, L = (min x 10 + rand % ((max - min) x 10)) / 10)
//    that ends with its program or its `seconds` timeout; then the entry unloads. The timer resets even when nothing
//    played (sub_828EA4E0 / sub_824A1980 / sub_824A1A20; skate-audio random_sets.rs).
//  Not ported: variant lists (C48AB73A227B3B00, also ignored by the Rust host).
#pragma once

#include "skate3/io/long_path.hpp"
#include "aems_flip_audio.hpp"
#include "audio_regions.hpp"
#include "grain_audio_output.hpp"
#include "skate3/assets/game_data.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace skate3::viewer::audio {

struct EmitterRecord {
    std::array<float, 3> position{}, extent{}, forward{1.f, 0.f, 0.f};
    float core{}, volume{1.f};
    std::int32_t patch{}, falloff{};
    std::uint64_t sound_id{};
    std::string bank; // stem
    std::uint32_t file{}, index{};
    std::uint32_t states{};   // the game states it is there in; 0: always
    std::uint64_t playlist{}; // music zones: aud_emitter 442A158E27F2B5AD (RefSpec key of an aud_playlists record)
    std::uint64_t reverb{};   // reverb volumes: aud_emitter::reverbType 99FD793BC30CF0FA (RefSpec key of an aud_reverb record)
};

// A reverb volume (eVolumeType 5) the listener is inside, in the order it was entered (the emitter system's volume
// status list): what SFXObj_Reverb reads through a tEmitterVolumeStatus.
struct ReverbVolumeStatus {
    std::uint32_t id{};
    std::uint64_t reverb{};
    float distance{}; // d': 0 in the core, towards 1 at the surface
    std::array<float, 3> position{};
};

// The map's sound-emitter records (eVolumeType 1, flags 0, with a bank). `crowd_places`: `patch` = crowd_aems_id.
inline std::vector<EmitterRecord> load_map_emitters(const assets::AttribDatabase& db, const assets::BigArchive& archive,
                                                    std::string map_stem, std::vector<std::string>* files_out = nullptr,
                                                    std::vector<EmitterRecord>* music_zones = nullptr,
                                                    std::vector<EmitterRecord>* reverb_volumes = nullptr,
                                                    std::vector<EmitterRecord>* crowd_places = nullptr) {
    std::string lower = map_stem;
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const auto* row = db.find_collection("world", "dist_" + lower);
    if (!row) {
        constexpr std::uint64_t kWorldStream = 0x2A655E8A29C1F642ull;
        const auto world = assets::attrib_hash64("world");
        for (const auto& c : db.collections()) {
            if (c.class_key != world) continue;
            const auto f = db.resolve_field(c, kWorldStream);
            if (!f || !f->value || !f->value->is_text()) continue;
            auto stream = f->value->text();
            for (auto& ch : stream) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (stream == "dist_" + lower) { row = &c; break; }
        }
    }
    if (!row) return {};
    const auto ref = db.resolve_field(*row, 0x99D6E51C9E20A663ull);
    if (!ref || !ref->value) return {};
    const auto* entry = db.find_collection(0xF4917ACACAFAF913ull, ref->value->refspec().key);
    if (!entry) return {};
    const auto list = db.resolve_field(*entry, 0x65FA976EF23A314Eull);
    if (!list || !list->value) return {};
    std::vector<EmitterRecord> out;
    std::uint32_t file_number = 0;
    for (auto name : list->value->text_array()) {
        const std::uint32_t file = file_number++;
        if (name.size() > 4 && name.ends_with(".ems")) name.resize(name.size() - 4);
        if (files_out) files_out->push_back(name);
        const auto* e = archive.find("data/audio/" + name + ".ems");
        if (!e) continue;
        const auto bytes = archive.read(*e);
        if (bytes.size() < 4) continue;
        const auto u32 = [&](std::size_t at) { return aems_detail::u32(bytes, at); };
        const auto f32 = [&](std::size_t at) { return std::bit_cast<float>(u32(at)); };
        const std::size_t count = u32(0);
        if (bytes.size() != 4 + count * 72) continue;
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t r = 4 + i * 72;
            const std::uint64_t id = (std::uint64_t(u32(r + 48)) << 32) | u32(r + 52);
            const auto* a = db.find_collection(0xF0CEF367088EFFF8ull, id);
            if (!a) continue;
            const auto field = [&](std::uint64_t key) { const auto f = db.resolve_field(*a, key); return f && f->value ? f->value : nullptr; };
            const auto* kind = field(0x6D18B8674D7E5337ull);
            EmitterRecord rec;
            rec.file = file; rec.index = u32(r); rec.sound_id = id;
            rec.states = u32(r + 4);
            rec.position = {f32(r + 8), f32(r + 12), f32(r + 16)};
            rec.extent = {f32(r + 20), f32(r + 24), f32(r + 28)};
            rec.core = f32(r + 32);
            rec.forward = {f32(r + 36), f32(r + 40), f32(r + 44)};
            if (kind && kind->as_int32() == 7 && crowd_places) { // where a contest's crowd stands
                if (const auto* v = field(0x0B5950C0184014C2ull)) rec.patch = v->as_int32();
                crowd_places->push_back(std::move(rec));
                continue;
            }
            if (rec.states != 0) continue;
            if (kind && kind->as_int32() == 4 && music_zones) { // a music zone (sub_824A2198 / sub_828EB410)
                if (const auto* v = field(0x442A158E27F2B5ADull)) rec.playlist = v->refspec().key;
                if (const auto* v = field(0x463B21BB46415616ull)) rec.volume = v->as_float();
                music_zones->push_back(std::move(rec));
                continue;
            }
            if (kind && kind->as_int32() == 5 && reverb_volumes) { // a reverb volume (SFXObj_Reverb's distance / sphere transitions)
                if (const auto* v = field(0x99FD793BC30CF0FAull)) rec.reverb = v->refspec().key;
                reverb_volumes->push_back(std::move(rec));
                continue;
            }
            if (!kind || kind->as_int32() != 1) continue;
            const auto* bank = field(0xBE88128A30BE926Eull);
            if (!bank || !bank->is_text() || bank->text().empty()) continue;
            rec.bank = std::filesystem::path(bank->text()).stem().string();
            if (const auto* v = field(0x4D518FDEBF91B7FEull)) rec.volume = v->as_float();
            if (const auto* v = field(0xC493ED34D1D32521ull)) rec.patch = v->as_int32();
            if (const auto* v = field(0xF209C093F40A4CCCull)) rec.falloff = v->as_int32();
            out.push_back(std::move(rec));
        }
    }
    return out;
}

// CheckVolume 828EAA30 + the inner-core remap: d' in [0, 1), nullopt when the listener is outside.
inline std::optional<float> emitter_reach(const EmitterRecord& r, const std::array<float, 3>& listener) {
    const std::array<float, 3> d{listener[0] - r.position[0], listener[1] - r.position[1], listener[2] - r.position[2]};
    const auto& e = r.extent;
    float dist;
    if (e[0] == e[1] && e[1] == e[2]) {
        dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) / e[0];
    } else {
        const auto& f = r.forward;
        const auto normalize = [](std::array<float, 3> v) {
            const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            return l > 0.f ? std::array<float, 3>{v[0] / l, v[1] / l, v[2] / l} : std::array<float, 3>{};
        };
        const auto cross = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
            return std::array<float, 3>{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        };
        const auto dot = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        const auto side = normalize(cross({0.f, 1.f, 0.f}, f));
        const auto up = normalize(cross(f, side));
        const float x = dot(d, f) / e[0], y = dot(d, up) / e[1], z = dot(d, side) / e[2];
        dist = std::sqrt(x * x + y * y + z * z);
    }
    if (!std::isfinite(dist) || dist >= 1.f) return std::nullopt;
    const float core = r.core;
    if ((core > 0.f && dist < core) || core >= 1.f) return 0.f;
    return (dist - core) / (1.f - core);
}

class WorldEmitters {
    struct Bank {
        std::string member; // "data/audio/<stem>.abk" (==== retail direct ==== the engine's module bank)
        std::vector<std::uint8_t> bytes;
        std::vector<AemsTrickPcm> samples;
        std::unique_ptr<AemsFlipVoiceMixer> voices;
    };
    struct Node {
        std::size_t record{};
        int state{-1};
        Bank* bank{};
        std::unique_ptr<AemsFlipPatch> patch;
        std::array<std::int32_t, 28> packet{};
    };
    struct Retiring { Bank* bank{}; std::unique_ptr<AemsFlipPatch> patch; };
    struct RandomSound { std::string bank; std::int32_t patch{}, weight{10}; float volume{1.f}, seconds{10.f}; };
    struct RandomSet { float min_level{1.f}, max_level{1.f}, min_interval{5.f}, max_interval{10.f}; std::vector<RandomSound> sounds; };
    enum class Slot : std::uint8_t { unloaded, loaded, playing };
    struct RandomPost {
        std::size_t entry{};
        int state{-1};
        Bank* bank{};
        std::unique_ptr<AemsFlipPatch> patch;
        float level{}, remaining{};
        std::int32_t pan{}, patch_word{};
    };

    std::filesystem::path audiofiles_, decoded_;
    std::shared_ptr<const assets::AttribDatabase> db_; // shared_attrib_database (research/PERFORMANCE.md)
    assets::BigArchive archive_;
    std::shared_ptr<std::unordered_map<std::uint64_t, std::int32_t>> globals_;
    std::shared_ptr<AemsFunctionBus> functions_;
    std::vector<std::uint8_t> utility_bank_;
    std::vector<AemsTrickPcm> no_samples_;
    std::unique_ptr<AemsFlipVoiceMixer> utility_voices_;
    std::unique_ptr<AemsFlipPatch> utility_;
    std::string map_;
    std::vector<EmitterRecord> records_;
    std::map<std::string, std::unique_ptr<Bank>> banks_;
    std::vector<Node> nodes_; // discovery order
    std::vector<Retiring> retiring_;
    std::array<bool, 5> state_used_{};
    std::unique_ptr<WinMmStereoBlockOutput> output_;
    mutable std::mutex mutex_;
    float gain_{}, user_gain_{1.f};
    std::uint32_t blocks_{};
    std::uint64_t starts_{}, releases_{};
    bool reported_pcm_{}, walk_failed_{};
    float window_peak_{};
    std::uint32_t reports_{};
    std::filesystem::path regions_dir_;
    std::vector<EmitterRecord> music_zones_;
    std::vector<EmitterRecord> reverb_volumes_;        // the map's eVolumeType 5 records
    std::vector<EmitterRecord> crowd_places_;          // and 7
    std::vector<ReverbVolumeStatus> reverb_current_;   // those the camera is in, oldest first
    std::optional<std::pair<std::uint64_t, float>> music_zone_; // winner: playlist key, d' (0 = inside the core)
    std::optional<AudioRegions> regions_;
    std::uint64_t set_key_{};
    std::optional<RandomSet> set_;
    std::vector<Slot> slots_;
    std::vector<double> loaded_at_;
    std::vector<RandomPost> posts_;
    float timer_{}, interval_{};
    double clock_{};
    std::uint32_t rng_{0x2545F491u};
    std::uint64_t random_posts_{};

    std::uint32_t next() { rng_ ^= rng_ << 13; rng_ ^= rng_ >> 17; rng_ ^= rng_ << 5; return rng_; }
    std::optional<RandomSet> load_set(std::uint64_t key) {
        const auto* c = db_->find_collection(0x39A2DE0232912CE5ull, key);
        if (!c) return std::nullopt;
        RandomSet set;
        const auto value = [&](std::uint64_t k) { const auto f = db_->resolve_field(*c, k); return f && f->value ? f->value : nullptr; };
        if (const auto* v = value(0x29C68772F509F5A9ull)) set.min_level = v->as_float();
        if (const auto* v = value(0xB6AD5C13F4A403B3ull)) set.max_level = v->as_float();
        if (const auto* v = value(0xB1E6821F7F31E517ull)) set.min_interval = v->as_float();
        if (const auto* v = value(0xA306BD1F4023A642ull)) set.max_interval = v->as_float();
        std::vector<std::int32_t> weights;
        if (const auto* v = value(0x07DDABF96E5F2731ull); v && v->array)
            for (const auto item : v->array->items)
                if (item.size() >= 4) weights.push_back(static_cast<std::int32_t>(aems_detail::u32(item, 0)));
        const auto* sounds = value(0x5CA06CA086D8F953ull);
        if (!sounds || !sounds->array) return set;
        std::size_t index = 0;
        for (const auto item : sounds->array->items) {
            const std::size_t i = index++;
            if (item.size() < 16) continue;
            const std::uint64_t id = (std::uint64_t(aems_detail::u32(item, 8)) << 32) | aems_detail::u32(item, 12);
            const auto* a = db_->find_collection(0xF0CEF367088EFFF8ull, id);
            if (!a) continue;
            const auto field = [&](std::uint64_t k) { const auto f = db_->resolve_field(*a, k); return f && f->value ? f->value : nullptr; };
            const auto* bank = field(0xBE88128A30BE926Eull);
            if (!bank || !bank->is_text() || bank->text().empty()) continue;
            RandomSound sound;
            sound.bank = std::filesystem::path(bank->text()).stem().string();
            if (const auto* v = field(0xC493ED34D1D32521ull)) sound.patch = v->as_int32();
            if (const auto* v = field(0x4D518FDEBF91B7FEull)) sound.volume = v->as_float();
            if (const auto* v = field(0x9908F2D75D7381BDull)) sound.seconds = v->as_float();
            sound.weight = i < weights.size() ? weights[i] : 10;
            set.sounds.push_back(std::move(sound));
        }
        return set;
    }
    float draw_interval() {
        if (!set_) return 1.f;
        return set_->min_interval + (set_->max_interval - set_->min_interval) * static_cast<float>(next() % 1000u) * 0.001f;
    }
    float draw_level() {
        const auto steps = static_cast<std::uint32_t>(std::max(0.f, std::round((set_->max_level - set_->min_level) * 10.f)));
        const auto offset = steps == 0 ? 0u : next() % steps;
        return (std::round(set_->min_level * 10.f) + static_cast<float>(offset)) / 10.f;
    }
    void end_post(RandomPost& p, BoardRollingAudio& mix) {
        if (p.state >= 0) { mix.mix_input(mixmap_keys::ctl(6, 0, static_cast<std::uint32_t>(p.state)), 15, 0); state_used_[static_cast<std::size_t>(p.state)] = false; }
        if (p.patch) {
            if (p.patch->active()) p.patch->release();
            if (p.bank) retiring_.push_back({p.bank, std::move(p.patch)});
        }
        if (p.entry < slots_.size()) slots_[p.entry] = Slot::unloaded;
    }
    // The region set scheduler, after the static emitters took their states.
    void update_random(const std::array<float, 3>& skater, bool silenced, float dt, BoardRollingAudio& mix) {
        clock_ += dt;
        const std::uint64_t key = !silenced && regions_ ? regions_->key(skater[0], skater[2]).value_or(0) : 0;
        if (key != set_key_) {
            set_key_ = key;
            set_ = key ? load_set(key) : std::nullopt;
            slots_.assign(set_ ? set_->sounds.size() : 0, Slot::unloaded);
            loaded_at_.assign(slots_.size(), 0.0);
            timer_ = 0.f;
            interval_ = draw_interval();
            std::cout << "WORLD_EMITTERS random set " << std::hex << key << std::dec << ": "
                      << (set_ ? set_->sounds.size() : 0) << " sounds, interval " << interval_ << " s\n";
        }
        // Posts: redeliver, end with the program or the timeout.
        for (auto& p : posts_) {
            p.remaining -= dt;
            if (!p.patch || !p.patch->active() || p.remaining <= 0.f) { end_post(p, mix); continue; }
            const auto k = mixmap_keys::emitter(static_cast<std::uint32_t>(p.state));
            std::array<std::int32_t, 28> w{};
            w[0] = 32767;
            w[1] = static_cast<std::int32_t>(static_cast<float>(mix.mix_level(k, 2) & 0x7FFF) * p.level);
            w[2] = static_cast<std::int32_t>(static_cast<float>(mix.mix_level(k, 7) & 0x7FFF) * p.level);
            w[3] = p.pan;
            w[4] = std::clamp(mix.mix_pitch(k, 1), 0, 8192);
            w[5] = std::clamp(mix.mix_level(k, 3), 0, 25000);
            w[8] = p.patch_word;
            p.patch->redeliver(w);
        }
        std::erase_if(posts_, [](const RandomPost& p) { return !p.patch; });
        if (!set_ || set_->sounds.empty()) return;
        // At most two loaded entries, weighted picks among the unloaded.
        while (std::count_if(slots_.begin(), slots_.end(), [](Slot s) { return s != Slot::unloaded; }) < 2) {
            std::int64_t total = 0;
            for (std::size_t i = 0; i < slots_.size(); ++i) if (slots_[i] == Slot::unloaded) total += std::max(0, set_->sounds[i].weight);
            if (total <= 0) break;
            std::int64_t pick = static_cast<std::int64_t>(next()) % total;
            for (std::size_t i = 0; i < slots_.size(); ++i) {
                if (slots_[i] != Slot::unloaded) continue;
                pick -= std::max(0, set_->sounds[i].weight);
                if (pick < 0) { slots_[i] = Slot::loaded; loaded_at_[i] = clock_; break; }
            }
        }
        timer_ += dt;
        if (timer_ < interval_) return;
        timer_ = 0.f;
        interval_ = draw_interval();
        std::optional<std::size_t> oldest;
        for (std::size_t i = 0; i < slots_.size(); ++i)
            if (slots_[i] == Slot::loaded && (!oldest || loaded_at_[i] < loaded_at_[*oldest])) oldest = i;
        if (!oldest) return;
        const auto free = std::find(state_used_.begin(), state_used_.end(), false);
        if (free == state_used_.end()) return; // the pool is full: nothing plays this time
        const auto& sound = set_->sounds[*oldest];
        auto* b = bank(sound.bank);
        if (!b) { slots_[*oldest] = Slot::unloaded; return; }
        RandomPost p;
        p.entry = *oldest;
        p.state = static_cast<int>(free - state_used_.begin());
        state_used_[static_cast<std::size_t>(p.state)] = true;
        p.bank = b;
        p.level = std::clamp(sound.volume * draw_level(), 0.f, 1.f);
        p.pan = static_cast<std::int32_t>(next() & 0xFFFFu);
        p.patch_word = std::clamp(sound.patch, 0, 500);
        p.remaining = sound.seconds;
        const auto k = mixmap_keys::emitter(static_cast<std::uint32_t>(p.state));
        std::array<std::int32_t, 28> w{};
        w[0] = 32767;
        w[1] = static_cast<std::int32_t>(static_cast<float>(mix.mix_level(k, 2) & 0x7FFF) * p.level);
        w[2] = static_cast<std::int32_t>(static_cast<float>(mix.mix_level(k, 7) & 0x7FFF) * p.level);
        w[3] = p.pan;
        w[4] = std::clamp(mix.mix_pitch(k, 1), 0, 8192);
        w[5] = std::clamp(mix.mix_level(k, 3), 0, 25000);
        w[8] = p.patch_word;
        p.patch = std::make_unique<AemsFlipPatch>(b->bytes, "c_emitter", 0, 0, globals_, functions_);
        p.patch->use_engine(audiofiles_, b->member); // ==== retail direct ==== on the engine (from audiofiles.big), as the other classes
        p.patch->post(w);
        slots_[*oldest] = Slot::playing;
        ++random_posts_;
        std::cout << "WORLD_EMITTERS random fire " << sound.bank << " patch=" << sound.patch << " level=" << p.level
                  << " pan=" << p.pan << " dry=" << w[1] << " state=" << p.state << '\n';
        posts_.push_back(std::move(p));
    }

    Bank* bank(const std::string& stem) {
        if (auto it = banks_.find(stem); it != banks_.end()) return it->second.get();
        auto b = std::make_unique<Bank>();
        try {
            const auto* e = archive_.find("data/audio/" + stem + ".abk");
            if (!e) throw std::runtime_error("no bank in audiofiles.big");
            b->bytes = archive_.read(*e);
            b->member = "data/audio/" + stem + ".abk";
            b->samples = load_aems_flip_samples(b->bytes, decoded_ / stem, 0);
            b->voices = std::make_unique<AemsFlipVoiceMixer>(b->samples, gain_ * user_gain_);
        } catch (const std::exception& ex) {
            std::cout << "WORLD_EMITTERS bank " << stem << " unavailable: " << ex.what() << '\n';
            b.reset();
        }
        auto* raw = b.get();
        banks_.emplace(stem, std::move(b));
        return raw;
    }
    void render(std::array<float, kAemsFlipBlockSamples>& block) {
        std::lock_guard lock(mutex_);
        for (auto& [stem, b] : banks_) if (b) b->voices->render(block);
        if (++blocks_ % 6u == 0u && !walk_failed_) {
            try {
                if (utility_) utility_->walk(*utility_voices_);
                for (auto& n : nodes_) if (n.patch && n.bank) n.patch->walk(*n.bank->voices);
                for (auto& p : posts_) if (p.patch && p.bank) p.patch->walk(*p.bank->voices);
                for (auto& r : retiring_) r.patch->walk(*r.bank->voices);
                std::erase_if(retiring_, [](const Retiring& r) { return r.patch->idle(); });
            } catch (const std::exception& e) {
                walk_failed_ = true;
                std::cout << "WORLD_EMITTERS walk failed: " << e.what() << '\n';
            }
        }
        float peak = 0.f;
        for (const float s : block) peak = std::max(peak, std::abs(s));
        window_peak_ = std::max(window_peak_, peak);
        if (!reported_pcm_ && peak > 0.f) { reported_pcm_ = true; std::cout << "WORLD_EMITTERS PCM active peak=" << peak << '\n'; }
        if (blocks_ % 1000u == 0u && reports_ < 40) { // ~5 s: the window's output peak and the live nodes
            ++reports_;
            std::size_t live = 0;
            for (const auto& n : nodes_) live += n.patch ? 1u : 0u;
            std::cout << "WORLD_EMITTERS window peak=" << window_peak_ << " live=" << live << " retiring=" << retiring_.size() << '\n';
            window_peak_ = 0.f;
        }
    }
    void stop(Node& n, BoardRollingAudio& mix) {
        if (n.state >= 0) {
            mix.mix_input(mixmap_keys::ctl(6, 0, static_cast<std::uint32_t>(n.state)), 15, 0);
            state_used_[static_cast<std::size_t>(n.state)] = false;
        }
        if (n.patch) {
            n.patch->release();
            if (n.bank) retiring_.push_back({n.bank, std::move(n.patch)});
            ++releases_;
        }
    }

public:
    // `regions_dir` holds <map>.s3argn packs of the region layer `audio_emitters` (tools/prepare_audio_regions.py).
    WorldEmitters(const std::filesystem::path& audiofiles, const std::filesystem::path& decoded,
                  const std::filesystem::path& db_big, const std::filesystem::path& regions_dir, float gain)
        : audiofiles_(audiofiles), decoded_(decoded), db_(assets::shared_attrib_database(db_big)), archive_(audiofiles),
          globals_(AemsFlipAudio::load_global_defaults(audiofiles)), functions_(std::make_shared<AemsFunctionBus>()),
          gain_(std::clamp(gain, 0.f, 1.f)), regions_dir_(regions_dir) {
        if (const auto* e = archive_.find("data/audio/emitter_utility.abk")) {
            utility_bank_ = archive_.read(*e);
            utility_voices_ = std::make_unique<AemsFlipVoiceMixer>(no_samples_, 0.f);
            utility_ = std::make_unique<AemsFlipPatch>(utility_bank_, "c_emitter_utility", 0, 0, globals_, functions_);
            utility_->use_engine(audiofiles_, "data/audio/emitter_utility.abk"); // ==== retail direct ==== made once by the engine
            std::array<std::int32_t, 28> none{};
            utility_->post(none);
        }
        output_ = std::make_unique<WinMmStereoBlockOutput>([this](auto& block) { render(block); });
    }
    ~WorldEmitters() { output_.reset(); }
    WorldEmitters(const WorldEmitters&) = delete;
    WorldEmitters& operator=(const WorldEmitters&) = delete;

    void set_user_gain(float gain) {
        std::lock_guard lock(mutex_);
        user_gain_ = std::clamp(std::isfinite(gain) ? gain : 0.f, 0.f, 1.f);
        for (auto& [stem, b] : banks_) if (b) b->voices->set_user_gain(gain_ * user_gain_);
    }
    // A new map: everything stops at once, the map's records load.
    void load_map(const std::string& stem, BoardRollingAudio& mix) {
        std::lock_guard lock(mutex_);
        if (stem == map_) return;
        for (auto& n : nodes_) stop(n, mix);
        nodes_.clear();
        for (auto& p : posts_) end_post(p, mix);
        posts_.clear();
        set_key_ = 0; set_.reset(); slots_.clear(); loaded_at_.clear();
        regions_.reset();
        if (const auto pack = regions_dir_ / (stem + ".s3argn"); !regions_dir_.empty() && skate3::io::is_regular_file(pack)) {
            try { regions_ = AudioRegions::load(pack); }
            catch (const std::exception& e) { std::cout << "WORLD_EMITTERS region layer unavailable: " << e.what() << '\n'; }
        }
        retiring_.clear();
        banks_.clear();
        map_ = stem;
        std::vector<std::string> files;
        music_zones_.clear();
        reverb_volumes_.clear();
        reverb_current_.clear();
        crowd_places_.clear();
        records_ = load_map_emitters(*db_, archive_, stem, &files, &music_zones_, &reverb_volumes_, &crowd_places_);
        std::cout << "WORLD_EMITTERS map " << stem << ": " << records_.size() << " sound emitters, " << music_zones_.size() << " music zones, "
                  << reverb_volumes_.size() << " reverb volumes, " << crowd_places_.size() << " crowd places from";
        for (const auto& f : files) std::cout << ' ' << f;
        std::cout << '\n';
        static const bool dump = [] { char* v = nullptr; std::size_t n = 0; const bool on = _dupenv_s(&v, &n, "SKATE3_EMITTERS_DUMP") == 0 && v; std::free(v); return on; }();
        if (dump)
            for (const auto& r : records_)
                std::cout << "WORLD_EMITTERS record " << r.bank << " patch=" << r.patch << " pos=" << r.position[0] << ',' << r.position[1] << ','
                          << r.position[2] << " extent=" << r.extent[0] << ',' << r.extent[1] << ',' << r.extent[2] << " core=" << r.core
                          << " volume=" << r.volume << '\n';
        if (dump)
            for (const auto& z : reverb_volumes_)
                std::cout << "WORLD_EMITTERS reverb_volume preset=" << std::hex << z.reverb << std::dec << " pos=" << z.position[0] << ','
                          << z.position[1] << ',' << z.position[2] << " extent=" << z.extent[0] << ',' << z.extent[1] << ',' << z.extent[2]
                          << " core=" << z.core << '\n';
        if (dump)
            for (const auto& z : music_zones_)
                std::cout << "WORLD_EMITTERS music_zone playlist=" << std::hex << z.playlist << std::dec << " pos=" << z.position[0] << ','
                          << z.position[1] << ',' << z.position[2] << " extent=" << z.extent[0] << ',' << z.extent[1] << ',' << z.extent[2]
                          << " core=" << z.core << '\n';
    }
    // Once per game frame after the MixMap tick. `silenced` (menu / replay) releases everything.
    void update(const std::array<float, 3>& camera, const std::array<float, 3>& camera_forward,
                const std::array<float, 3>& skater, bool silenced, float dt, BoardRollingAudio& mix) {
        std::lock_guard lock(mutex_);
        std::vector<std::optional<float>> reached(records_.size());
        if (!silenced)
            for (std::size_t i = 0; i < records_.size(); ++i) reached[i] = emitter_reach(records_[i], camera);
        for (auto& n : nodes_) if (!reached[n.record]) stop(n, mix);
        std::erase_if(nodes_, [&](const Node& n) { return !reached[n.record]; });
        for (std::size_t i = 0; i < records_.size(); ++i)
            if (reached[i] && std::none_of(nodes_.begin(), nodes_.end(), [&](const Node& n) { return n.record == i; }))
                nodes_.push_back({i});
        const auto azimuth = [&](const std::array<float, 3>& p) {
            const float dx = camera_forward[0], dz = camera_forward[2];
            const float rx = p[0] - camera[0], rz = p[2] - camera[2];
            if (std::hypot(dx, dz) < 1e-4f || std::hypot(rx, rz) < 1e-4f) return 0;
            float turns = std::atan2(rx * -dz + rz * dx, rx * dx + rz * dz) / 6.2831853071795864769f;
            if (turns < 0.f) turns += 1.f;
            return static_cast<int>(std::lround(turns * 65536.f)) & 0xFFFF;
        };
        const auto distance = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
            return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
        };
        for (auto& n : nodes_) {
            const auto& r = records_[n.record];
            if (n.state < 0) {
                const auto free = std::find(state_used_.begin(), state_used_.end(), false);
                if (free == state_used_.end()) continue; // waits for a state
                n.bank = bank(r.bank);
                if (!n.bank) continue;
                n.state = static_cast<int>(free - state_used_.begin());
                state_used_[static_cast<std::size_t>(n.state)] = true;
            }
            const auto g = static_cast<std::uint32_t>(n.state);
            const auto pos = mixmap_keys::ctl(6, 0, g), key = mixmap_keys::emitter(g);
            mix.mix_input_f32(pos, 0, distance(skater, r.position));
            mix.mix_input_f32(pos, 1, distance(camera, r.position));
            const auto az = azimuth(r.position);
            mix.mix_input(pos, 2, az);
            mix.mix_input(pos, 3, az);
            mix.mix_input(pos, 15, 1);
            const float d = *reached[n.record];
            const float fall = r.falloff == 0 ? (1.f - d) * (1.f - d) : r.falloff == 1 ? 1.f - d : 1.f;
            const float level = std::clamp(r.volume * fall, 0.f, 1.f);
            auto& w = n.packet;
            w.fill(0);
            w[0] = 32767;
            w[1] = static_cast<std::int32_t>(static_cast<float>(mix.mix_level(key, 4) & 0x7FFF) * level);
            w[2] = static_cast<std::int32_t>(static_cast<float>(mix.mix_level(key, 8) & 0x7FFF) * level);
            w[3] = mix.mix_raw(key, 0) & 0xFFFF;
            w[4] = mix.mix_pitch(key, 5);
            w[5] = mix.mix_level(key, 6) & 0x7FFF;
            w[8] = std::clamp(r.patch, 0, 500);
            if (!n.patch) {
                n.patch = std::make_unique<AemsFlipPatch>(n.bank->bytes, "c_emitter", 0, 0, globals_, functions_);
                // ==== retail direct ==== (research/AUDIO_CORE_PORT.md "Retail files only": the emitters were silent in a playtest,
                // their samples only in the converted WAVs) the class on the audio engine from audiofiles.big: a c_emitter object
                // starts the class's module in every loaded bank and the patch word picks the sound, as in TU3
                n.patch->use_engine(audiofiles_, n.bank->member);
                n.patch->post(w);
                ++starts_;
                std::cout << "WORLD_EMITTERS start " << r.bank << " patch=" << r.patch << " state=" << g << " d=" << d
                          << " level=" << level << " dry=" << w[1] << " send=" << w[2] << '\n';
            } else {
                n.patch->redeliver(w);
            }
        }
        update_random(skater, silenced, std::isfinite(dt) && dt > 0.f ? dt : 1.f / 60.f, mix);
        // sub_828EB410: one music-zone winner, the smallest d' (the camera is the listener).
        music_zone_.reset();
        if (!silenced)
            for (const auto& z : music_zones_)
                if (const auto d = emitter_reach(z, camera); d && (!music_zone_ || *d < music_zone_->second))
                    music_zone_ = std::pair{z.playlist, *d};
        // The reverb volumes the camera is in, kept in the order they were entered (a left one drops out).
        std::vector<ReverbVolumeStatus> current;
        for (const auto& held : reverb_current_) {
            const auto& z = reverb_volumes_[held.id];
            if (const auto d = silenced ? std::optional<float>{} : emitter_reach(z, camera)) current.push_back({held.id, z.reverb, *d, z.position});
        }
        if (!silenced)
            for (std::size_t i = 0; i < reverb_volumes_.size(); ++i) {
                const auto id = static_cast<std::uint32_t>(i);
                if (std::any_of(current.begin(), current.end(), [&](const ReverbVolumeStatus& s) { return s.id == id; })) continue;
                if (const auto d = emitter_reach(reverb_volumes_[i], camera)) {
                    current.push_back({id, reverb_volumes_[i].reverb, *d, reverb_volumes_[i].position});
                    std::cout << "WORLD_EMITTERS reverb volume " << i << " entered: preset " << std::hex << reverb_volumes_[i].reverb << std::dec
                              << " d'=" << *d << '\n';
                }
            }
        reverb_current_ = std::move(current);
        const int zone_state = !music_zone_ ? 0 : music_zone_->second <= 0.f ? 2 : 1;
        if (zone_state != reported_zone_state_) {
            reported_zone_state_ = zone_state;
            std::cout << "WORLD_EMITTERS music zone " << (zone_state == 0 ? "none" : zone_state == 2 ? "inside core" : "outer");
            if (music_zone_) std::cout << " playlist " << std::hex << music_zone_->first << std::dec << " d'=" << music_zone_->second;
            std::cout << '\n';
        }
    }
    int reported_zone_state_{-1};
    std::optional<std::pair<std::uint64_t, float>> music_zone() const { std::lock_guard lock(mutex_); return music_zone_; }
    std::vector<ReverbVolumeStatus> reverb_volumes() const { std::lock_guard lock(mutex_); return reverb_current_; }
    const std::vector<EmitterRecord>& crowd_places() const { return crowd_places_; }
    std::uint64_t starts() const { return starts_; }
    std::uint64_t random_posts() const { return random_posts_; }
    bool output_failed() const { return output_ && output_->failed(); }
};

} // namespace skate3::viewer::audio
