// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== career story ==== the challenges' voice lines below id 5000: EA "SPCH" events of the speech projects
// (data/audio/<language>/maincastspeech.big, cameramanspeech.big, announcerspeech.big, livingworldspeech.big), read from the
// game's own files at run time.
//
// RECOVERED (session notes challenge-speech-report.md 1.3, 2; the layouts were read from the files):
//  * A project archive holds `<project>_Events.evt` (the event database), two nested EB BIGs `<project>hdr.big` (one
//    `NNN_TT_name.hdr` per bank) and `<project>sth.big` (one `.sth` per bank), and one `NNN_TT_name.dat` per bank
//    (NNN = the mission speech id, TT = the speaker's eSk8Characters number).
//  * .evt: +4 the csis table (32-byte rows: +0 name offset into the strings after the rows; row i's event id is the u16 at
//    4 * u16(evt + 0x18 + 2 i)); a row's name begins with the mission speech id. +0x10 u16 event count.
//    Event: +0 u16 id, +6 sentences, +7 rules, +8 >> 4 row contexts, +12 u16 sentence offsets / 4 (from the event).
//    Sentence: +0 weight (4^(w >> 5) * (w & 31)), +1 frequency %, +2 (>> 2 phrases, & 3 mode), +8 u8 phrase offsets / 4
//    (from the sentence), then (4-aligned) one u32 mask per row context. Phrase: +0 u16 bank id, +2 id index, +3 bank type.
//    A row context is 3 bytes (255, parameter index, 4): the sentence may play when its mask is 0 or
//    parameter[index] & mask != 0.
//  * .hdr: +0 u16 bank id (what a phrase names), +3 the number of samples. .sth: 12 bytes per sample: u32 offset of the
//    sample in the .dat + its 8-byte .snr header. A sample is a chunk stream as nis.big's .sns.
//  * Codecs: cameraman, announcer and living world are EA-XMA (codec 3), maincast is EALayer3 (codec 5).
// HOST: the sentence is drawn by weight among those whose masks allow it and the sample at random (TU3 also applies a
// frequency % and a per-bank repeat queue: not done).

#include "nis_speech.hpp"

#include "skate3/assets/attrib_vlt.hpp"

#include <map>

#include <cstring>
#include <random>
#include <tuple>
#include <unordered_map>

namespace skate3::viewer::spch_speech {

class Project {
public:
    struct Sample { std::string bank; std::uint32_t offset = 0; std::array<std::uint8_t, 8> header{}; };
    struct Phrase { std::uint16_t bank_id = 0; };
    struct Sentence { float weight = 1.f; int frequency = 100; std::vector<Phrase> phrases; std::vector<std::uint32_t> masks; };
    struct Event { std::uint16_t id = 0; std::vector<std::uint8_t> context_parameters; std::vector<Sentence> sentences; };

    // `archive`: e.g. <data>/audio/english/cameramanspeech.big; `project`: "cameraman".
    Project(const std::filesystem::path& archive, std::string project) : archive_(archive), project_(std::move(project)) {
        const auto read = [&](const std::string& name) {
            const auto* entry = archive_.find(name);
            if (!entry) throw std::runtime_error(archive.filename().string() + ": no " + name);
            return archive_.read(*entry);
        };
        parse_events(read(project_ + "_Events.evt"));
        const auto headers = nested(read(project_ + "hdr.big"));
        const auto tables = nested(read(project_ + "sth.big"));
        for (const auto& [name, bytes] : headers) {
            if (bytes.size() < 4) continue;
            const std::string stem = name.substr(0, name.size() - 4);
            const auto table = tables.find(stem + ".sth");
            if (table == tables.end()) continue;
            Bank bank;
            bank.stem = stem;
            const std::size_t count = bytes[3];
            for (std::size_t i = 0; i < count && 12 * i + 12 <= table->second.size(); ++i) {
                Sample sample;
                sample.bank = stem;
                sample.offset = be32(table->second, 12 * i);
                std::memcpy(sample.header.data(), table->second.data() + 12 * i + 4, 8);
                bank.samples.push_back(std::move(sample));
            }
            banks_.emplace(be16(bytes, 0), std::move(bank));
        }
    }
    const std::string& project() const { return project_; }
    // A bank's file stem ("330_46_adtf1_TzerStart"), "" when unknown (diagnostics).
    std::string bank_stem(std::uint16_t id) const { const auto b = banks_.find(id); return b == banks_.end() ? std::string() : b->second.stem; }
    std::size_t events() const { return events_.size(); }
    std::size_t banks() const { return banks_.size(); }
    std::size_t missions() const { return mission_events_.size(); }
    // The events a mission speech id maps to (the csis rows named `<id>_...`), in table order.
    std::vector<std::uint16_t> events_of(int mission) const {
        const auto found = mission_events_.find(mission);
        return found == mission_events_.end() ? std::vector<std::uint16_t>{} : found->second;
    }
    const Event* event(std::uint16_t id) const {
        const auto found = events_.find(id);
        return found == events_.end() ? nullptr : &found->second;
    }
    // The samples of one sentence of the mission line, chosen for the speaker's parameters (parameter k = `parameters[k]`:
    // the default call passes the speaker's Pro_ID mask and IP_ID mask): a phrase each, in order. Empty: no event, or no
    // sentence allows these parameters.
    std::vector<Sample> pick(int mission, std::span<const std::uint32_t> parameters, std::mt19937& random) const {
        std::vector<Sample> out;
        for (const auto id : events_of(mission)) {
            if (auto picked = pick_event(id, parameters, random); !picked.empty()) return picked;
        }
        return out;
    }
    // ==== peds ==== the same for one SPCH event id (the living world's lines are addressed by event: 8210 = 501_warn ...).
    std::vector<Sample> pick_event(std::uint16_t id, std::span<const std::uint32_t> parameters, std::mt19937& random) const {
        std::vector<Sample> out;
        {
            const Event* e = event(id);
            if (!e) return out;
            std::vector<const Sentence*> allowed;
            std::vector<float> weights;
            for (const auto& sentence : e->sentences) {
                bool ok = true;
                for (std::size_t k = 0; k < sentence.masks.size() && k < e->context_parameters.size(); ++k) {
                    const std::uint32_t mask = sentence.masks[k];
                    const std::size_t index = e->context_parameters[k];
                    const std::uint32_t value = index < parameters.size() ? parameters[index] : 0u;
                    if (mask != 0 && (value & mask) == 0) { ok = false; break; }
                }
                if (ok && !sentence.phrases.empty()) { allowed.push_back(&sentence); weights.push_back((std::max)(sentence.weight, 0.001f)); }
            }
            if (allowed.empty()) return out;
            std::discrete_distribution<std::size_t> draw(weights.begin(), weights.end());
            const Sentence& sentence = *allowed[draw(random)];
            for (const auto& phrase : sentence.phrases) {
                const auto bank = banks_.find(phrase.bank_id);
                if (bank == banks_.end() || bank->second.samples.empty()) continue;
                std::uniform_int_distribution<std::size_t> which(0, bank->second.samples.size() - 1);
                out.push_back(bank->second.samples[which(random)]);
            }
            if (!out.empty()) return out;
        }
        return out;
    }
    // Parameters 3 and up against the sentence's masks (1 and 2, who speaks and about whom, the bank's name says).
    static bool fits(const Event& e, const Sentence& sentence, std::span<const std::uint32_t> parameters) {
        for (std::size_t k = 0; k < sentence.masks.size() && k < e.context_parameters.size(); ++k)
            if (const std::size_t index = e.context_parameters[k]; index > 2 && sentence.masks[k] != 0)
                if (index >= parameters.size() || (parameters[index] & sentence.masks[k]) == 0) return false;
        return true;
    }
    // The samples of one sentence of the mission line SPOKEN BY `speaker` (an eSk8Characters number): the sentences whose
    // first phrase is a bank named `<mission>_<speaker>_...`. HOST: TU3 selects by the speaker's Pro_ID / IP_ID masks of
    // aud_characteristics (parameters 1 / 2); the bank names carry the same speaker, so no mask table is needed.
    // `parameters`: what else the sentence has to fit (3 and up: a 1-Up's letter); none given: any sentence.
    std::vector<Sample> pick_speaker(int mission, int speaker, std::mt19937& random, std::span<const std::uint32_t> parameters = {}) const {
        std::vector<const Sentence*> allowed;
        std::vector<float> weights;
        const auto speaker_of = [](const std::string& stem) { // NNN_TT_name -> TT
            const auto first = stem.find('_');
            if (first == std::string::npos) return -1;
            const auto second = stem.find('_', first + 1);
            const std::string digits = stem.substr(first + 1, second == std::string::npos ? std::string::npos : second - first - 1);
            if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos) return -1;
            return std::atoi(digits.c_str());
        };
        for (const auto id : events_of(mission)) {
            const Event* e = event(id);
            if (!e) continue;
            for (const auto& sentence : e->sentences) {
                if (sentence.phrases.empty()) continue;
                const auto bank = banks_.find(sentence.phrases.front().bank_id);
                if (bank == banks_.end() || bank->second.samples.empty() || speaker_of(bank->second.stem) != speaker) continue;
                if (!parameters.empty() && !fits(*e, sentence, parameters)) continue;
                allowed.push_back(&sentence);
                weights.push_back((std::max)(sentence.weight, 0.001f));
            }
        }
        std::vector<Sample> out;
        if (allowed.empty()) return out;
        std::discrete_distribution<std::size_t> draw(weights.begin(), weights.end());
        for (const auto& phrase : allowed[draw(random)]->phrases) {
            const auto bank = banks_.find(phrase.bank_id);
            if (bank == banks_.end() || bank->second.samples.empty()) continue;
            std::uniform_int_distribution<std::size_t> which(0, bank->second.samples.size() - 1);
            out.push_back(bank->second.samples[which(random)]);
        }
        return out;
    }
    // The samples of one sentence of the mission line ABOUT a skater, spoken by `speaker`: the sentences whose first bank
    // is `<mission>_<speaker>_..._<Abbr>` where Abbr abbreviates `who` (a recipe name `first_last`, or a last name):
    // a start of the first name followed by a start of the last (`Kost` = koston, `Dnav` = darren_navarette, `LizK` =
    // lizard_king, `Chas` = chris_haslam, `Bray` = brayden_szafranski), and the letter of the pro's team where there are two
    // (`ColeB`, `KostG`). HOST: TU3 selects by the skater's pro_id_ANN mask of aud_characteristics (parameter 2); the bank
    // names carry the same skater. `parameters`: what else the sentence has to fit (3 and up: the round, the team).
    std::vector<Sample> pick_named(int mission, int speaker, std::string who, std::mt19937& random, std::span<const std::uint32_t> parameters = {}) const {
        for (auto& c : who) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto cut = who.find('_');
        const std::string first = cut == std::string::npos ? std::string() : who.substr(0, cut);
        std::string last = cut == std::string::npos ? who : who.substr(who.rfind('_') + 1);
        if (last.starts_with("mc")) last.insert(1, "a"); // (colin_mckay is `Cmac`)
        const auto names = [&](std::string abbr) {
            for (auto& c : abbr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (abbr.size() < 3 || abbr == "plyr" || last.empty()) return false;
            for (std::size_t i = 0; i <= abbr.size(); ++i)
                if ((i == 0 || (!first.empty() && first.starts_with(abbr.substr(0, i)))) && last.starts_with(abbr.substr(i))) return true;
            return false;
        };
        std::vector<const Sentence*> allowed;
        std::vector<float> weights;
        for (const auto id : events_of(mission)) {
            const Event* e = event(id);
            if (!e) continue;
            for (const auto& sentence : e->sentences) {
                if (sentence.phrases.empty()) continue;
                const auto bank = banks_.find(sentence.phrases.front().bank_id);
                if (bank == banks_.end() || bank->second.samples.empty()) continue;
                const std::string& stem = bank->second.stem;
                const auto a = stem.find('_'), b = a == std::string::npos ? a : stem.find('_', a + 1), tail = stem.rfind('_');
                if (b == std::string::npos || tail == std::string::npos || tail <= b) continue;
                const std::string abbr = stem.substr(tail + 1);
                const bool lettered = !abbr.empty() && abbr.back() >= 'A' && abbr.back() <= 'Z';
                if (std::atoi(stem.substr(a + 1, b - a - 1).c_str()) != speaker || !(names(abbr) || (lettered && names(abbr.substr(0, abbr.size() - 1))))) continue;
                if (!fits(*e, sentence, parameters)) continue;
                allowed.push_back(&sentence);
                weights.push_back((std::max)(sentence.weight, 0.001f));
            }
        }
        std::vector<Sample> out;
        if (allowed.empty()) return out;
        std::discrete_distribution<std::size_t> draw(weights.begin(), weights.end());
        for (const auto& phrase : allowed[draw(random)]->phrases) {
            const auto bank = banks_.find(phrase.bank_id);
            if (bank == banks_.end() || bank->second.samples.empty()) continue;
            std::uniform_int_distribution<std::size_t> which(0, bank->second.samples.size() - 1);
            out.push_back(bank->second.samples[which(random)]);
        }
        return out;
    }
    // A sample's codec (the .snr header's low nibble of byte 0): 3 EA-XMA, 5 EALayer3.
    static int codec(const Sample& sample) { return sample.header[0] & 0x0F; }
    // The sample decoded whole. nullopt: no .dat, or a codec the port cannot decode (maincast's EALayer3).
    std::optional<nis_speech::Clip> decode(const Sample& sample) const {
        const auto* entry = archive_.find(sample.bank + ".dat");
        if (!entry) return std::nullopt;
        const auto info = nis_speech::rwac::file_info(sample.header);
        nis_speech::Clip clip;
        clip.name = sample.bank;
        clip.channels = info.channels;
        clip.rate = info.sample_rate;
        clip.pcm.assign(info.channels, {});
        nis_speech::rwac::XmaContextPool pool;
        auto decoder = nis_speech::rwac::CodecDecoder::create(info.codec, pool, info.channels, 20);
        if (!decoder) return std::nullopt;
        if (sample.offset >= entry->unpacked_size) return std::nullopt;
        // the chunks from the sample's offset until its samples are fed: read what is left of the bank (a few hundred KB)
        const auto data = std::make_shared<const std::vector<std::uint8_t>>(archive_.read_range(*entry, sample.offset, entry->unpacked_size - sample.offset));
        nis_speech::rwac::DataRef chunk{data, 0};
        std::int64_t fed = 0;
        std::vector<std::uint8_t> queue;
        std::vector<std::vector<float>> buffers(info.channels, std::vector<float>(nis_speech::rwac::FRAME_SAMPLES));
        std::vector<std::span<float>> spans;
        for (auto& b : buffers) spans.emplace_back(b);
        for (;;) {
            while (fed < static_cast<std::int64_t>(info.num_samples) && queue.size() < 19 && chunk.offset + 8 <= data->size()) {
                const std::uint32_t size = chunk.u32_be(0) & 0x7FFF'FFFFu;
                const auto samples = static_cast<std::int32_t>(chunk.u32_be(4));
                if (size < 8 || chunk.offset + size > data->size() || samples <= 0) { fed = info.num_samples; break; }
                queue.push_back(decoder->feed(chunk.at(8), samples, static_cast<std::uint8_t>(fed == 0 ? 0 : 1), 0, std::nullopt, std::uint8_t{0},
                                              static_cast<std::int32_t>(size - 8u)));
                fed += samples;
                chunk = chunk.at(size);
            }
            if (queue.empty()) break;
            const std::int32_t remaining = decoder->samples_remaining(queue.front());
            if (remaining == 0) { queue.erase(queue.begin()); continue; }
            const std::int32_t n = (std::min)(static_cast<std::int32_t>(nis_speech::rwac::FRAME_SAMPLES), remaining);
            const std::int32_t produced = decoder->decode(spans, n);
            if (produced <= 0) break;
            for (std::size_t c = 0; c < clip.pcm.size(); ++c) clip.pcm[c].insert(clip.pcm[c].end(), buffers[c].begin(), buffers[c].begin() + produced);
        }
        decoder->release(pool);
        for (const auto& c : clip.pcm) for (const float s : c) clip.peak = (std::max)(clip.peak, std::abs(s));
        return clip;
    }

private:
    struct Bank { std::string stem; std::vector<Sample> samples; };
    static std::uint32_t be16(std::span<const std::uint8_t> b, std::size_t at) { return at + 2 <= b.size() ? (std::uint32_t(b[at]) << 8) | b[at + 1] : 0u; }
    static std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t at) { return (be16(b, at) << 16) | be16(b, at + 2); }
    // The entries of an EB BIG v3 held in memory: name -> bytes (assets::BigArchive reads only files).
    static std::unordered_map<std::string, std::vector<std::uint8_t>> nested(const std::vector<std::uint8_t>& bytes) {
        std::unordered_map<std::string, std::vector<std::uint8_t>> out;
        if (bytes.size() < 48 || be16(bytes, 0) != 0x4542 || be16(bytes, 2) != 3) throw std::runtime_error("a nested speech archive is not an EB BIG v3");
        const std::size_t count = be32(bytes, 4), flags = be16(bytes, 8), shift = bytes[10], index_size = be32(bytes, 12);
        const std::size_t name_record = bytes[20], entry_size = (flags & 1) ? 20 : 16;
        for (std::size_t i = 0; i < count && count < 100000 && name_record >= 3; ++i) {
            const std::size_t eo = 48 + i * entry_size, offset = static_cast<std::size_t>(be32(bytes, eo)) << shift;
            std::size_t stored = be32(bytes, eo + 4);
            if (stored == 0) stored = be32(bytes, eo + 8);
            const std::size_t nr = index_size + i * name_record;
            std::string name;
            for (std::size_t k = nr + 2; k < nr + name_record && k < bytes.size() && bytes[k]; ++k) name.push_back(static_cast<char>(bytes[k]));
            if (name.size() < 5 || offset + stored > bytes.size()) continue;
            out.emplace(std::move(name), std::vector<std::uint8_t>(bytes.begin() + static_cast<std::ptrdiff_t>(offset), bytes.begin() + static_cast<std::ptrdiff_t>(offset + stored)));
        }
        return out;
    }
    void parse_events(const std::vector<std::uint8_t>& evt) {
        if (evt.size() < 0x20) throw std::runtime_error(project_ + "_Events.evt is too short");
        const std::size_t count = be16(evt, 0x10);
        const auto align4 = [](std::size_t n) { return (n + 3) & ~std::size_t{3}; };
        std::vector<std::uint16_t> ids(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t e = 4 * static_cast<std::size_t>(be16(evt, 0x18 + 2 * i));
            if (e + 12 > evt.size()) continue;
            Event event;
            event.id = static_cast<std::uint16_t>(be16(evt, e));
            ids[i] = event.id;
            const std::size_t sentences = evt[e + 6], rules = evt[e + 7], contexts = evt[e + 8] >> 4;
            // after the sentence offsets: the rules (3 bytes each, + 1), the rule bits per sentence, then the row contexts
            const std::size_t rule_table = e + 12 + align4(2 * sentences);
            const std::size_t bits = rule_table + (3 * (rules + 1)) / 4 * 4, rule_bytes = (rules + 7) / 8;
            const std::size_t context_table = bits + align4(2 * rule_bytes * sentences);
            for (std::size_t k = 0; k < contexts && context_table + 3 * k + 2 < evt.size(); ++k) event.context_parameters.push_back(evt[context_table + 3 * k + 1]);
            for (std::size_t s = 0; s < sentences; ++s) {
                const std::size_t so = e + 4 * static_cast<std::size_t>(be16(evt, e + 12 + 2 * s));
                if (so + 8 > evt.size()) continue;
                Sentence sentence;
                const std::uint8_t w = evt[so];
                sentence.weight = static_cast<float>(std::pow(4.0, w >> 5) * (w & 31));
                sentence.frequency = evt[so + 1];
                const std::size_t phrases = evt[so + 2] >> 2;
                for (std::size_t p = 0; p < phrases && so + 8 + p < evt.size(); ++p) {
                    const std::size_t po = so + 4 * static_cast<std::size_t>(evt[so + 8 + p]);
                    if (po + 4 <= evt.size()) sentence.phrases.push_back({static_cast<std::uint16_t>(be16(evt, po))});
                }
                const std::size_t masks = so + 8 + align4(phrases);
                for (std::size_t k = 0; k < contexts && masks + 4 * k + 4 <= evt.size(); ++k) sentence.masks.push_back(be32(evt, masks + 4 * k));
                event.sentences.push_back(std::move(sentence));
            }
            events_.emplace(event.id, std::move(event));
        }
        // the csis table: row i (name `<mission id>_...`) is event i
        const std::size_t table = be32(evt, 4);
        if (table == 0 || evt[11] != 0 || table + 32 * count > evt.size()) return;
        const std::size_t strings = table + 32 * count;
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t name = strings + be32(evt, table + 32 * i);
            int mission = 0;
            bool digits = false;
            for (std::size_t k = name; k < evt.size() && evt[k] >= '0' && evt[k] <= '9'; ++k) { mission = mission * 10 + (evt[k] - '0'); digits = true; }
            if (digits) mission_events_[mission].push_back(ids[i]);
        }
    }

    assets::BigArchive archive_;
    std::string project_;
    std::unordered_map<std::uint16_t, Event> events_;
    std::unordered_map<std::uint32_t, Bank> banks_;
    std::unordered_map<int, std::vector<std::uint16_t>> mission_events_;
};

// ==== career story ==== an event's tuning: Attrib class aud_speecheventtuning (9C1F48F5D637E275, vault
// data/db/skatercollections), ONE record per event (session notes speech-tuning-report.md). The record names its event
// by project (maincast 0AAB37BD4EDC0E9C, living world DA6DAA7F751FF754, camera man 390AB006B37728C8, announcer
// 5CBCDEC86563A5CD: the csis event id of <project>_Events.evt; the ids 294 / 8318 / 33245 / 24752 and above are the
// projects' template parents) and holds tSpeechTuning (D675AF88AC03844D, 64 bytes, read through the inheritance chain).
// RECOVERED (TU3 sub_824A8C78 / sub_824A75F0): +8 the speaker's minimum gap, +20 probability %, +24 minimum repeat of the
// event by that speaker, +32 / +36 the player's speed window in km/h, +52 / +56 the repeat time when the Skate Coach /
// Reda speaks. INFERRED: +0 a start delay. An event without a record has the default (probability 100, no gates).
struct Tuning {
    float delay = 0.f, speaker_gap = 0.f, probability = 100.f, repeat = 0.f, speed_min = 0.f, speed_max = 0.f, coach_repeat = 0.f, reda_repeat = 0.f;
    // ==== peds ==== (bugfix-nov20b-pedspeech.md 3, RECOVERED: sub_824A73F0 / sub_824A75F0) +13 the line may interrupt a playing one,
    // +14 the same when the other stream is free, +16 the priority (default 50), byte 60 the line may play in zombie mode
    bool interrupt = false, interrupt_free = false, zombie = false;
    std::uint32_t priority = 50;
    // ==== career story ==== (RECOVERED, the same two functions) +40 / +44 the challenge's clock: so many seconds gone, so many left; byte 48 also
    // in a replay, 49 not in a team contest, 50 not in a round skated one by one, 51 not in a contest with points to reach; the challenge
    // types it is blocked in; and the events the same speaker must not have said for so many seconds (NotFollow)
    float clock_min = 0.f, left_min = 0.f;
    bool in_replay = false, not_in_team = false, not_solo = false, not_with_target = false;
    std::vector<std::uint32_t> blocked_types;
    std::vector<std::pair<std::uint32_t, float>> not_after;
};
class TuningTable {
public:
    explicit TuningTable(const assets::AttribDatabase& db) {
        static constexpr std::uint64_t kClass = 0x9C1F48F5D637E275ull, kTuning = 0xD675AF88AC03844Dull;
        static constexpr std::uint64_t kEvent[4] = {0x0AAB37BD4EDC0E9Cull, 0xDA6DAA7F751FF754ull, 0x390AB006B37728C8ull, 0x5CBCDEC86563A5CDull};
        static constexpr std::uint32_t kTemplate[4] = {294u, 8318u, 33245u, 24752u};
        static constexpr std::uint64_t kBlocked = 0xD4332E21D03D7541ull, kNotAfter[4] = {0x201ACC14626ED8EBull, 0x46F97EB92934DDE6ull, 0x313E82E49317E428ull, 0xDBFE1D553D1BE6F0ull};
        const auto word = [](std::span<const std::uint8_t> raw, std::size_t at) {
            return std::uint32_t(raw[at]) << 24 | std::uint32_t(raw[at + 1]) << 16 | std::uint32_t(raw[at + 2]) << 8 | std::uint32_t(raw[at + 3]);
        };
        for (const auto& collection : db.collections()) {
            if (collection.class_key != kClass) continue;
            for (int type = 0; type < 4; ++type) {
                const auto* id = collection.own(kEvent[type]);
                if (!id || id->array || id->raw.size() < 4) continue;
                const std::uint32_t event = word(id->raw, 0);
                if (event == 0 || event >= kTemplate[type]) continue;
                const auto field = db.resolve_field(collection, kTuning);
                if (!field || !field->value || field->value->array || field->value->raw.size() < 64) continue;
                const auto raw = field->value->raw;
                const auto f = [&](std::size_t at) { return std::bit_cast<float>(word(raw, at)); };
                Tuning tune{f(0), f(8), f(20), f(24), f(32), f(36), f(52), f(56)};
                tune.interrupt = raw[13] != 0;
                tune.interrupt_free = raw[14] != 0;
                tune.priority = word(raw, 16);
                tune.zombie = raw[60] != 0;
                tune.clock_min = f(40);
                tune.left_min = f(44);
                tune.in_replay = raw[48] != 0;
                tune.not_in_team = raw[49] != 0;
                tune.not_solo = raw[50] != 0;
                tune.not_with_target = raw[51] != 0;
                const auto items = [&](std::uint64_t key) {
                    const auto list = db.resolve_field(collection, key);
                    return list && list->value && list->value->array ? list->value->array->items : std::vector<std::span<const std::uint8_t>>{};
                };
                for (const auto& item : items(kBlocked)) if (item.size() >= 4) tune.blocked_types.push_back(word(item, 0));
                for (const auto& item : items(kNotAfter[type]))
                    if (item.size() >= 8 && word(item, 0) != 0 && tune.not_after.size() < 10) tune.not_after.emplace_back(word(item, 0), std::bit_cast<float>(word(item, 4)));
                rows_[{type, event}] = tune;
            }
        }
    }
    std::size_t size() const { return rows_.size(); }
    // `type`: 0 main cast, 1 living world, 2 camera man, 3 announcer.
    Tuning get(int type, std::uint32_t event) const {
        const auto found = rows_.find({type, event});
        return found == rows_.end() ? Tuning{} : found->second;
    }

private:
    std::map<std::pair<int, std::uint32_t>, Tuning> rows_;
};

// ==== career story ==== how loud each voice is to be: the factor on the mixer's volume (UpdateVoiceInfo 824A7FA0; research/CAREER_STORY.md 71). The camera man's and the announcers' are
// lists of aud_speech/default (824A8250, 824A83C8), everybody else has them in the aud_characteristics record whose `Character` it is (824A9778).
class VoiceLevels {
public:
    explicit VoiceLevels(const assets::AttribDatabase& db) {
        const auto real = [](std::span<const std::uint8_t> raw) {
            return std::bit_cast<float>(std::uint32_t(raw[0]) << 24 | std::uint32_t(raw[1]) << 16 | std::uint32_t(raw[2]) << 8 | std::uint32_t(raw[3]));
        };
        static constexpr std::uint64_t kLists[3] = {0xF0B826200D2E52A4ull, 0x49AE841BE63F9EB7ull, 0x60E0221FD3D6F04Bull}; // the camera man's, the announcers' (English) and in a big park
        if (const auto* speech = db.find_collection("aud_speech", "default"))
            for (std::size_t k = 0; k < lists_.size(); ++k)
                if (const auto list = db.resolve_field(*speech, kLists[k]); list && list->value && list->value->array)
                    for (const auto& item : list->value->array->items) if (item.size() >= 4) lists_[k].push_back(real(item));
        static constexpr std::uint64_t kClass = 0xD3B2C1F36DA3B433ull, kCharacter = 0xEF9605D206F68DBDull;
        static constexpr std::uint64_t kFactors[3] = {0xD82E565ACD00AF80ull, 0x2087A3290483BB4Full, 0x80EFBB04F0A8114Full}; // main cast, living world, recordings
        for (const auto& record : db.collections()) {
            if (record.class_key != kClass) continue;
            const auto who = db.resolve_field(record, kCharacter);
            if (!who || !who->value || who->value->raw.size() < 4 || who->value->as_u32() == 104) continue; // (104: a family of voices, nobody's)
            auto& factors = voices_[static_cast<int>(who->value->as_u32())];
            factors.fill(1.f);
            for (std::size_t k = 0; k < factors.size(); ++k)
                if (const auto factor = db.resolve_field(record, kFactors[k]); factor && factor->value && factor->value->raw.size() >= 4) factors[k] = real(factor->value->raw);
        }
    }
    std::size_t size() const { return voices_.size(); }
    // `kind`: 0 main cast, 1 living world, 2 camera man, 3 announcer, 4 a recording; `speaker`: an eSk8Characters number; `big_park`: the announcers' list of the Maloof and Mega Park contests.
    float of(std::size_t kind, int speaker, bool big_park = false) const {
        if (kind == 2 || kind == 3) {
            const auto& list = lists_[kind == 2 ? 0 : big_park ? 2 : 1];
            const std::size_t at = speaker == 31 ? 2 : speaker == (kind == 2 ? 30 : 36) ? 1 : 0;
            return at < list.size() ? list[at] : 1.f;
        }
        const auto found = voices_.find(speaker);
        return found == voices_.end() ? 1.f : found->second[kind == 4 ? 2 : kind];
    }

private:
    std::array<std::vector<float>, 3> lists_;
    std::map<int, std::array<float, 3>> voices_;
};

// ==== career story ==== what the gates look at (TU3's AudioSystem +892 .. +996): the challenge's type (55 none), the seconds of its clock gone and
// left, the player's speed, what kind of contest it is, a replay on show.
struct Scene { int type = 55; float gone = 0.f, left = 0.f, kmh = 0.f; bool team = false, solo_run = false, target = false, replay = false; };
// Whether an event may be said now by its tuning, in TU3's order (sub_824A8C78, then sub_824A75F0), and what has been said when. `type`: the project,
// `speaker`: an eSk8Characters number, `now`: seconds.
class Gate {
public:
    bool open(int type, int speaker, std::uint32_t event, const Tuning& t, const Scene& s, double now, std::mt19937& random) const {
        if (s.replay && !t.in_replay) return false;
        const auto since = [&](std::uint32_t other) {
            const auto last = said_.find({type, speaker, other});
            return last == said_.end() ? 1e9 : now - last->second;
        };
        if (since(event) < (speaker == 30 && (type == 0 || type == 2) ? t.reda_repeat : speaker == 31 && type == 0 ? t.coach_repeat : t.repeat)) return false;
        if (const auto last = spoke_.find({type, speaker}); t.speaker_gap > 0.f && last != spoke_.end() && now - last->second < t.speaker_gap) return false;
        for (const auto& [other, seconds] : t.not_after) if (since(other) <= seconds) return false;
        if (const float roll = static_cast<float>(random() % 1000u) * 0.1f; roll >= t.probability && roll < 99.9f) return false;
        if ((t.speed_min > 0.f && s.kmh < t.speed_min) || (t.speed_max > 0.f && s.kmh > t.speed_max)) return false;
        for (const auto blocked : t.blocked_types) if (blocked == static_cast<std::uint32_t>(s.type)) return false;
        if ((t.clock_min > 0.f && s.gone < t.clock_min) || (t.left_min > 0.f && s.left < t.left_min)) return false;
        return !(t.not_in_team && s.team) && !(t.not_solo && s.solo_run) && !(t.not_with_target && s.target);
    }
    void said(int type, int speaker, std::uint32_t event, double now) {
        said_[{type, speaker, event}] = now;
        spoke_[{type, speaker}] = now;
    }

private:
    std::map<std::tuple<int, int, std::uint32_t>, double> said_;
    std::map<std::pair<int, int>, double> spoke_;
};

// One playing sentence: its phrases' samples decoded off the game thread, joined in order, brought to the mixer's rate
// (HOST: linear; the banks are 44.1 kHz and 36 kHz) and played as a 2D voice (TU3: the camera man's and the announcer's
// lines are voice-overs).
class Line {
public:
    // `source`: the mixer's host source id (one per voice that plays at the same time).
    Line(std::shared_ptr<const Project> project, std::vector<Project::Sample> samples, std::string label, std::uint32_t source = 0x53504300u)
        : label_(std::move(label)), source_(source) {
        clip_ = std::async(std::launch::async, [project, samples = std::move(samples)]() -> std::shared_ptr<const nis_speech::Clip> {
            nis_speech::Clip joined;
            for (const auto& sample : samples) {
                try {
                    auto clip = project->decode(sample);
                    if (!clip || clip->frames() == 0) continue;
                    if (joined.pcm.empty()) { joined = std::move(*clip); continue; }
                    if (clip->channels != joined.channels || clip->rate != joined.rate) continue; // (a phrase of another format: left out)
                    for (std::size_t c = 0; c < joined.pcm.size(); ++c) joined.pcm[c].insert(joined.pcm[c].end(), clip->pcm[c].begin(), clip->pcm[c].end());
                    joined.peak = (std::max)(joined.peak, clip->peak);
                    joined.name += " + " + clip->name;
                } catch (const std::exception& error) { std::cout << "SPCH_SPEECH " << sample.bank << " not decoded: " << error.what() << std::endl; }
            }
            if (joined.frames() == 0 || joined.rate == 0) return nullptr;
            const std::uint32_t out_rate = 48000; // rwac SAMPLE_RATE: nis_speech::Voice plays one clip frame per mixer frame
            if (joined.rate != out_rate) {
                const double step = static_cast<double>(joined.rate) / out_rate;
                const auto frames = static_cast<std::size_t>(static_cast<double>(joined.frames()) / step);
                for (auto& channel : joined.pcm) {
                    std::vector<float> out(frames);
                    for (std::size_t i = 0; i < frames; ++i) {
                        const double at = static_cast<double>(i) * step;
                        const auto a = static_cast<std::size_t>(at);
                        const std::size_t b = (std::min)(a + 1, channel.size() - 1);
                        const auto f = static_cast<float>(at - static_cast<double>(a));
                        out[i] = channel[a] + (channel[b] - channel[a]) * f;
                    }
                    channel = std::move(out);
                }
                joined.rate = out_rate;
            }
            return std::make_shared<const nis_speech::Clip>(std::move(joined));
        });
    }
    // `gain`: how loud it is now. Starts the voice once the samples are decoded.
    void update(float gain) {
        if (voice_) { voice_->set_gain(gain); voice_->set_pan(left_, right_); return; }
        if (failed_ || !clip_.valid() || clip_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        const auto clip = clip_.get();
        if (!clip) { failed_ = true; return; }
        voice_ = std::make_unique<nis_speech::Voice>(source_, clip, 0.0, gain);
        voice_->set_pan(left_, right_);
        std::cout << "SPCH_SPEECH " << label_ << ": " << clip->name << " (" << clip->channels << " ch, " << clip->frames() / static_cast<double>(clip->rate) << " s, peak "
                  << clip->peak << ") started" << std::endl;
    }
    bool finished() const { return failed_ || (voice_ && voice_->done()); }
    // ==== peds ==== a positioned line: left / right gains (applied from the next update)
    void set_pan(float left, float right) { left_ = left; right_ = right; }
    bool started() const { return voice_ != nullptr; }

private:
    std::string label_;
    std::uint32_t source_ = 0x53504300u;
    float left_ = -1.f, right_ = -1.f;
    std::future<std::shared_ptr<const nis_speech::Clip>> clip_;
    std::unique_ptr<nis_speech::Voice> voice_;
    bool failed_ = false;
};

} // namespace skate3::viewer::spch_speech
