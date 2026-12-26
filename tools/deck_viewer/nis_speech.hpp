// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== cutscenes ==== the recorded lines and the sound tracks of the in-engine cutscenes (NIS), read from the game's own files at run time.
//
// RECOVERED (TU3; research/CAREER_STORY.md 70):
//  * A scene's ICE take carries its audio on channels 32 (AUDIO_SPEECH) and 33 (AUDIO_POST): an interval with a command
//    (1 Queue, 2 Play) and a speech id (assets::trick_guide::CameraTrack::audio). ScenePlayer::AudioQueueForStart
//    82826C98 queues the events of take time 0 before the scene starts; the user channels fire the rest on entering their
//    interval (8268B108 / 8268B838).
//  * A recording is found by who speaks AND its id (824A63F0): `TT_IIII_TAG_N.sns` of data/audio/<language>/nis.big (TT = the speaker,
//    eSk8Characters; IIII = the id; N = a variant, cycled); its 8-byte header `TT_IIII_TAG_N.snr` lies in nisresident.big, an EB BIG
//    stored inside nis.big. The speaker 99 is a scene's sound track; those of the race starts, the celebrations, the team introductions, the
//    billboards and the spots are in data/audio/post.big (headers: postresident.big). Every stream is EA-XMA (codec 3), 48 kHz, 1, 2, 3, 5 or
//    6 channels; the story scenes' `99_60xx` are the scene's whole 5-channel mix (as long as the scene). No recording: silence.
//  * The speech is 2D (no position reaches the play call) and the Dialogue slider is the Master object's DMix input 3.
// HOST: the stream is decoded whole on a worker (rwac::CodecDecoder, the port's own EA-XMA decoder) when the scene is
// queued and joins the engine's mastering mix as a host source (TU3 streams it through SndPlayer1 and a stream pool,
// which the port's engine has not wired yet). INFERRED: the channel order L, C, R, Ls, Rs, LFE (the port's ambience beds
// use the same order); a mono line plays in the centre.

#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "../../viewer/src/rwac/audio_engine.hpp"
#include "../../viewer/src/rwac/decoder.hpp"
#include "../../viewer/src/rwac/formats/snr.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <future>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace skate3::viewer::nis_speech {

namespace rwac = skate3::viewer::audio::rwac;

struct Clip {
    std::string name;
    unsigned channels = 0;
    std::uint32_t rate = 48000;
    std::vector<std::vector<float>> pcm; // per channel
    std::size_t frames() const { return pcm.empty() ? 0 : pcm.front().size(); }
    float peak = 0.f;
};

// The recordings of one language's nis.big, of post.big beside the language folders, and of the DLC packs (Cuz at the Maloof Money Cup, Danny Way in the mega
// compound): a pack has its streams in data/audio/<language>/ and their headers in a <name>_resident.big beside them.
class Bank {
public:
    explicit Bank(const std::filesystem::path& nis_big) {
        archives_.emplace_back(nis_big);
        const auto* resident = archives_.back().find("nisresident.big");
        if (!resident) throw std::runtime_error("nis.big: no nisresident.big");
        add(archives_.back().read(*resident));
        const auto also = [&](const std::filesystem::path& path, const char* what, const auto& is_headers) {
            try {
                assets::BigArchive archive(path);
                const auto headers = std::find_if(archive.entries().begin(), archive.entries().end(), is_headers);
                if (headers == archive.entries().end()) return;
                const auto bytes = archive.read(*headers);
                archives_.push_back(std::move(archive));
                add(bytes);
            } catch (const std::exception& error) { std::cout << "NIS_SPEECH " << what << " not read: " << error.what() << '\n'; }
        };
        also(nis_big.parent_path().parent_path() / "post.big", "post.big", [](const auto& e) { return e.path == "postresident.big"; });
        const auto folder = "data/audio/" + nis_big.parent_path().filename().string() + '/';
        for (const auto& path : assets::find_dlc_bigs()) also(path, "a DLC pack's lines", [&](const auto& e) { return e.path.starts_with(folder) && e.path.ends_with("_resident.big"); });
        for (auto& [id, s] : streams_)
            std::sort(s.variants.begin(), s.variants.end(), [](const Variant& a, const Variant& b) { return a.stem < b.stem; });
    }
    std::size_t size() const { return streams_.size(); }
    bool has(int speaker, int id) const { return streams_.contains({speaker, id}); }
    // The next variant of `speaker`'s line `id`, decoded whole. nullopt: no recording (silent, as TU3) or not decodable.
    std::optional<Clip> decode(int speaker, int id) {
        const auto found = streams_.find({speaker, id});
        if (found == streams_.end() || found->second.variants.empty()) return std::nullopt;
        auto& stream = found->second;
        const Variant& v = stream.variants[stream.next];
        stream.next = (stream.next + 1) % stream.variants.size(); // the variants are cycled (TU3 sub_82482130)
        const auto& archive = archives_[v.archive];
        const auto* entry = archive.find(v.stem + ".sns");
        if (!entry) return std::nullopt;
        const auto info = rwac::file_info(v.header);
        const unsigned version = v.header[0] >> 4;
        Clip clip;
        clip.name = v.stem;
        clip.channels = info.channels;
        clip.rate = info.sample_rate;
        clip.pcm.assign(info.channels, {});
        for (auto& c : clip.pcm) c.reserve(info.num_samples);
        rwac::XmaContextPool pool;
        auto decoder = rwac::CodecDecoder::create(info.codec, pool, info.channels, 20);
        if (!decoder) { std::cout << "NIS_SPEECH " << v.stem << ": codec " << static_cast<int>(info.codec) << " is not decodable\n"; return std::nullopt; }
        const auto data = std::make_shared<const std::vector<std::uint8_t>>(archive.read(*entry));
        rwac::DataRef chunk{data, 0};
        std::int64_t fed = 0;
        std::vector<std::uint8_t> queue;
        std::vector<std::vector<float>> buffers(info.channels, std::vector<float>(rwac::FRAME_SAMPLES));
        std::vector<std::span<float>> spans;
        for (auto& b : buffers) spans.emplace_back(b);
        for (;;) {
            while (fed < static_cast<std::int64_t>(info.num_samples) && queue.size() < 19 && chunk.offset + 8 <= data->size()) {
                const std::uint32_t word = chunk.u32_be(0);
                const std::uint32_t size = version == 0 ? (word & 0x7FFF'FFFFu) : (word & 0x00FF'FFFFu);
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
            const std::int32_t n = (std::min)(static_cast<std::int32_t>(rwac::FRAME_SAMPLES), remaining);
            const std::int32_t produced = decoder->decode(spans, n);
            if (produced <= 0) break;
            for (std::size_t c = 0; c < clip.pcm.size(); ++c)
                clip.pcm[c].insert(clip.pcm[c].end(), buffers[c].begin(), buffers[c].begin() + produced);
        }
        decoder->release(pool);
        for (const auto& c : clip.pcm) for (const float s : c) clip.peak = (std::max)(clip.peak, std::abs(s));
        return clip;
    }

private:
    static std::string lower(std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; }
    struct Variant { std::string stem; std::vector<std::uint8_t> header; std::size_t archive = 0; };
    struct Stream { std::vector<Variant> variants; std::size_t next = 0; };
    // The headers of the archive opened last: a nested EB BIG (version 3), as assets::BigArchive reads one from a file.
    void add(const std::vector<std::uint8_t>& bytes) {
        const auto u8 = [&](std::size_t at) -> std::uint32_t { return at < bytes.size() ? bytes[at] : 0u; };
        const auto u16 = [&](std::size_t at) { return (u8(at) << 8) | u8(at + 1); };
        const auto u32 = [&](std::size_t at) { return (u16(at) << 16) | u16(at + 2); };
        if (bytes.size() < 48 || u16(0) != 0x4542 || u16(2) != 3) throw std::runtime_error("speech headers: not an EB BIG v3");
        const std::size_t count = u32(4), flags = u16(8), shift = u8(10), index_size = u32(12);
        const std::size_t name_record = u8(20), entry_size = (flags & 1) ? 20 : 16;
        if (name_record < 3 || count > 100000) throw std::runtime_error("speech headers: bad index");
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t eo = 48 + i * entry_size, offset = static_cast<std::size_t>(u32(eo)) << shift;
            std::size_t stored = u32(eo + 4);
            if (stored == 0) stored = u32(eo + 8);
            const std::size_t nr = index_size + i * name_record;
            std::string name;
            for (std::size_t k = nr + 2; k < nr + name_record && k < bytes.size() && bytes[k]; ++k) name.push_back(static_cast<char>(bytes[k]));
            if (name.size() < 8 || !lower(name).ends_with(".snr") || stored < 8 || offset + 8 > bytes.size()) continue;
            if (!std::isdigit(static_cast<unsigned char>(name[3]))) continue; // TT_IIII_...
            const std::pair line{std::atoi(name.substr(0, 2).c_str()), std::atoi(name.substr(3, 4).c_str())};
            Variant v;
            v.stem = name.substr(0, name.size() - 4);
            v.header.assign(bytes.begin() + static_cast<std::ptrdiff_t>(offset), bytes.begin() + static_cast<std::ptrdiff_t>(offset + 8));
            v.archive = archives_.size() - 1;
            if (archives_.back().find(v.stem + ".sns")) streams_[line].variants.push_back(std::move(v));
        }
    }
    std::vector<assets::BigArchive> archives_;
    std::map<std::pair<int, int>, Stream> streams_; // by speaker and id
};

// One playing line: a decoded clip in the engine's mastering mix (a host source), from a start offset.
class Voice {
public:
    Voice(std::uint32_t source, std::shared_ptr<const Clip> clip, double offset_seconds, float gain) : source_(source), state_(std::make_shared<State>()) {
        state_->clip = std::move(clip);
        state_->position = static_cast<std::size_t>((std::max)(0.0, offset_seconds) * state_->clip->rate);
        state_->gain = gain;
        auto& e = rwac::AudioEngine::get();
        {
            auto guard = e.lock();
            e.set_host_source(source_, [state = state_](std::span<float> frame) {
                const Clip& c = *state->clip;
                const std::size_t total = c.frames();
                std::size_t at = state->position.load();
                const float g = state->gain.load();
                const float left = state->left.load(), right = state->right.load();
                if (left >= 0.f) { // ==== peds ==== a positioned voice: the first channel (the speech banks are mono) panned to L / R
                    for (std::size_t i = 0; i * 6 + 5 < frame.size() && at < total; ++i, ++at) {
                        const float s = c.pcm[0][at] * g;
                        frame[i * 6 + 0] += s * left;
                        frame[i * 6 + 1] += s * right;
                    }
                    state->position.store(at);
                    return;
                }
                // FL FR C LFE SL SR; three channels and more: L, C, R, Ls, Rs, LFE; two: L, R; one: the centre
                static constexpr std::size_t kMany[6] = {0, 2, 1, 4, 5, 3}, kTwo[2] = {0, 1}, kOne[1] = {2};
                const std::size_t* map = c.channels >= 3 ? kMany : c.channels == 2 ? kTwo : kOne;
                const std::size_t used = (std::min<std::size_t>)(c.channels, 6);
                for (std::size_t i = 0; i * 6 + 5 < frame.size() && at < total; ++i, ++at)
                    for (std::size_t k = 0; k < used; ++k) frame[i * 6 + map[k]] += c.pcm[k][at] * g;
                state->position.store(at);
            });
        }
        e.start_output();
    }
    ~Voice() {
        auto& e = rwac::AudioEngine::get();
        auto guard = e.lock();
        e.clear_host_source(source_);
    }
    Voice(const Voice&) = delete;
    Voice& operator=(const Voice&) = delete;
    void set_gain(float gain) { state_->gain = gain; }
    // ==== peds ==== left / right gains of a positioned voice (negative left: the clip's own channel layout, unpanned)
    void set_pan(float left, float right) { state_->left = left; state_->right = right; }
    bool done() const { return state_->position.load() >= state_->clip->frames(); }
    double seconds() const { return static_cast<double>(state_->position.load()) / state_->clip->rate; }

private:
    struct State {
        std::shared_ptr<const Clip> clip;
        std::atomic<std::size_t> position{0};
        std::atomic<float> gain{1.f};
        std::atomic<float> left{-1.f}, right{-1.f};
    };
    std::uint32_t source_;
    std::shared_ptr<State> state_;
};

// The recordings of the scene being played: decoded ahead, started at their take times.
class Scene {
public:
    struct Event { double start = 0.0; int speaker = 0, id = 0; };
    // `bank` outlives the scene. Decoding starts at once (the scene's 1 s fade lead covers it).
    Scene(std::shared_ptr<Bank> bank, std::string scene, const std::vector<Event>& events) : name_(std::move(scene)) {
        for (const auto& e : events) {
            if (!bank->has(e.speaker, e.id)) { std::cout << "NIS_SPEECH " << name_ << ": no recording of " << e.id << " by speaker " << e.speaker << " (silent, as in the game)\n"; continue; }
            Line line;
            line.event = e;
            line.clip = std::async(std::launch::async, [bank, e]() -> std::shared_ptr<const Clip> {
                try { if (auto clip = bank->decode(e.speaker, e.id)) return std::make_shared<const Clip>(std::move(*clip)); }
                catch (const std::exception& error) { std::cout << "NIS_SPEECH id " << e.id << " not decoded: " << error.what() << '\n'; }
                return nullptr;
            });
            lines_.push_back(std::move(line));
        }
    }
    // `time`: the scene's clock (seconds); `gain(speaker)`: how loud that speaker is. Starts every line whose time has come.
    template <class Gain> void update(double time, const Gain& gain) {
        for (std::size_t k = 0; k < lines_.size(); ++k) {
            auto& line = lines_[k];
            if (line.voice) { line.voice->set_gain(gain(line.event.speaker)); continue; }
            if (line.failed || time < line.event.start) continue;
            if (line.clip.valid() && line.clip.wait_for(std::chrono::seconds(0)) != std::future_status::ready) continue; // still decoding
            const auto clip = line.clip.valid() ? line.clip.get() : nullptr;
            if (!clip || clip->frames() == 0) { line.failed = true; continue; }
            line.voice = std::make_unique<Voice>(0x4E495300u + (last_source_++ & 0xFFu), clip, time - line.event.start, gain(line.event.speaker));
            started.push_back(clip->name);
            std::cout << "NIS_SPEECH " << name_ << ": " << clip->name << " (" << clip->channels << " ch, " << clip->frames() / static_cast<double>(clip->rate)
                      << " s, peak " << clip->peak << ") started at scene time " << time << " s" << std::endl;
        }
    }
    std::vector<std::string> started; // the recordings begun since the last look, for their subtitles
    std::size_t lines() const { return lines_.size(); }
    // Every line has played to its end (or could not be played).
    bool finished() const {
        for (const auto& line : lines_)
            if (!line.failed && !(line.voice && line.voice->done())) return false;
        return true;
    }

private:
    struct Line {
        Event event;
        std::future<std::shared_ptr<const Clip>> clip;
        std::unique_ptr<Voice> voice;
        bool failed = false;
    };
    inline static std::uint32_t last_source_ = 0; // (a source of its own for every voice: a challenge's line may still be heard when a scene begins)
    std::string name_;
    std::vector<Line> lines_;
};

} // namespace skate3::viewer::nis_speech
