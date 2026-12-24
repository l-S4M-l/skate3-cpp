// SPDX-License-Identifier: GPL-3.0-only
// ==== retail direct ==== One EAAC sample decoded whole with the audio engine's own codecs (rwac::CodecDecoder: EA-XMA, EALayer3):
// its .snr header (EA SNR: word 0 = version << 28 | codec << 24 | (channels - 1) << 18 | sample rate; word 1 = loop flag 0x20000000 |
// sample count; word 2 = the loop start when looped) and the .sns body of chunks (a big-endian size word: version 0 its low 31 bits,
// else its low 24, then the chunk's sample count). The chunk feed is the one nis_speech.hpp has played the NIS lines with since
// 2026-11 (SndPlayer1's request feed for a sample read whole). The player's own retail files are read in place; nothing is written.
// Used where the port played vgmstream-decoded WAVs before (research/AUDIO_CORE_PORT.md "Retail files only"): the world ambience beds.
#pragma once

#include "rwac/decoder.hpp"
#include "rwac/formats/snr.hpp"
#include "rwac/rwac_base.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace skate3::viewer::audio {

struct EaacPcm {
    std::uint8_t channels{};
    std::uint32_t rate{};
    std::uint32_t frames{};
    bool looped{};
    std::uint32_t loop_start{};
    std::vector<std::int16_t> interleaved; // frames x channels
};

// nullopt (with `why` set) when the header is not EAAC, the codec is not one the engine decodes, or the body ends early.
inline std::optional<EaacPcm> decode_eaac(std::span<const std::uint8_t> header, std::shared_ptr<const std::vector<std::uint8_t>> body,
                                          std::string* why = nullptr) {
    namespace rwac = skate3::viewer::audio::rwac;
    const auto fail = [&](std::string text) -> std::optional<EaacPcm> { if (why) *why = std::move(text); return std::nullopt; };
    if (header.size() < 8 || !body) return fail("no header or body");
    const auto be32 = [&](std::size_t at) {
        return std::uint32_t(header[at]) << 24 | std::uint32_t(header[at + 1]) << 16 | std::uint32_t(header[at + 2]) << 8 | header[at + 3];
    };
    const auto info = rwac::file_info(header);
    const unsigned version = header[0] >> 4;
    EaacPcm out;
    out.channels = info.channels;
    out.rate = info.sample_rate;
    out.looped = (be32(4) & 0x2000'0000u) != 0;
    out.loop_start = out.looped && header.size() >= 12 ? be32(8) : 0u;
    if (info.channels == 0 || info.num_samples == 0) return fail("empty sample");
    rwac::XmaContextPool pool;
    auto decoder = rwac::CodecDecoder::create(info.codec, pool, info.channels, 20);
    if (!decoder) return fail("codec " + std::to_string(info.codec) + " is not decodable");
    std::vector<std::vector<float>> pcm(info.channels);
    for (auto& c : pcm) c.reserve(info.num_samples);
    rwac::DataRef chunk{body, 0};
    std::int64_t fed = 0;
    std::vector<std::uint8_t> queue;
    std::vector<std::vector<float>> buffers(info.channels, std::vector<float>(rwac::FRAME_SAMPLES));
    std::vector<std::span<float>> spans;
    for (auto& b : buffers) spans.emplace_back(b);
    for (;;) {
        while (fed < static_cast<std::int64_t>(info.num_samples) && queue.size() < 19 && chunk.offset + 8 <= body->size()) {
            const std::uint32_t word = chunk.u32_be(0);
            const std::uint32_t size = version == 0 ? (word & 0x7FFF'FFFFu) : (word & 0x00FF'FFFFu);
            const auto samples = static_cast<std::int32_t>(chunk.u32_be(4));
            if (size < 8 || chunk.offset + size > body->size() || samples <= 0) { fed = info.num_samples; break; }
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
        for (std::size_t c = 0; c < pcm.size(); ++c) pcm[c].insert(pcm[c].end(), buffers[c].begin(), buffers[c].begin() + produced);
    }
    decoder->release(pool);
    const std::size_t frames = pcm.empty() ? 0 : pcm.front().size();
    if (frames == 0) return fail("nothing decoded");
    out.frames = static_cast<std::uint32_t>(frames);
    if (out.loop_start >= out.frames) out.loop_start = 0;
    out.interleaved.resize(frames * info.channels);
    for (std::size_t f = 0; f < frames; ++f)
        for (std::size_t c = 0; c < info.channels; ++c)
            out.interleaved[f * info.channels + c] =
                static_cast<std::int16_t>(std::lround(std::clamp(pcm[c][f], -1.f, 32767.f / 32768.f) * 32768.f));
    return out;
}

} // namespace skate3::viewer::audio
