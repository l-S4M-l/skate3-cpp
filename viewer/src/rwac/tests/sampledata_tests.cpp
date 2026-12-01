// Tests for the RWAC sample-data path: the XMA decoder (skate2-xma), `decoder.hpp` (EaXmaDec),
// `seek.hpp`, `stream_pool.hpp`, and the SndPlayer1 / PacketPlayer plug-ins.
// C++ port of the #[cfg(test)] tests of skate2-xma `src/mdct.rs` (the only test module in the ported
// files; Wispp's Skate 2 Rust port, GPL-3.0 / the crate's LGPL-2.1-or-later; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt), plus checks of this port's own:
//   - seek varints and a seek table, the XMA context pool, the stream pool over an in-memory StreamFiles,
//     PacketPlayer;
//   - optional real data: `--audiofiles <audiofiles.big>` decodes every sample of the retail splice banks
//     Skate_Collisions.bnk and sk8_foley.bnk through SndPlayer1 (RAM play) and through the decoder directly,
//     checks they agree and that each sample yields its header's sample count. `--wav-root <game-audio dir>`
//     also compares them with the vgmstream WAVs the port used before (report only), `--dump <dir>` writes
//     the decoder-level output (f32) for a bit-exact check against the Rust decoder.
// Plain main(): exits nonzero when a check fails, printing which one.
#include "../decoder.hpp"
#include "../formats/splc.hpp"
#include "../mixer.hpp"
#include "../plugins/packet_player.hpp"
#include "../plugins/snd_player.hpp"
#include "../plugins/sub_mix.hpp"
#include "../seek.hpp"
#include "../stream_pool.hpp"
#include "../xma/mdct.hpp"
#include "../xma/xma.hpp"

#include "skate3/assets/big_archive.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace rwac = skate3::viewer::audio::rwac;

namespace {

int g_failures = 0;

void check(bool ok, const char* what, const std::string& detail = {}) {
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s%s%s\n", what, detail.empty() ? "" : ": ", detail.c_str());
    }
}

// ---- skate2-xma mdct.rs: half_imdct_matches_the_reference_sum ----
void half_imdct_matches_the_reference_sum() {
    for (const std::uint32_t nbits : {7u, 8u, 9u, 10u}) {
        const std::size_t n = std::size_t{1} << nbits;
        const double scale = 1.0 / static_cast<double>(1u << (nbits - 2)) / 32768.0;
        const rwac::xma::Imdct imdct(nbits, scale);
        std::vector<float> input(n / 2);
        for (std::size_t k = 0; k < n / 2; ++k) input[k] = static_cast<float>((k * 7919 + 13) % 2001) - 1000.0f;
        std::vector<float> output(n / 2, 0.f);
        imdct.half(output, input);
        for (std::size_t j = 0; j < output.size(); ++j) {
            const std::size_t i = j + n / 4;
            double sum = 0.0;
            for (std::size_t k = 0; k < input.size(); ++k) {
                const auto a = static_cast<double>((2 * i + 1 + n / 2) * (2 * k + 1));
                sum += static_cast<double>(input[k]) * std::cos(std::numbers::pi * a / static_cast<double>(2 * n));
            }
            const double expected = -sum * scale;
            if (!(std::abs(static_cast<double>(output[j]) - expected) < 1e-4)) {
                check(false, "half_imdct_matches_the_reference_sum",
                      "n=" + std::to_string(n) + " j=" + std::to_string(j) + ": " + std::to_string(output[j]) + " vs " +
                          std::to_string(expected));
                return;
            }
        }
    }
}

// ---- port checks ----
void seek_varints() {
    using rwac::seek::unpack_int32;
    using rwac::seek::unpack_uint32;
    const auto u = [](std::initializer_list<std::uint8_t> bytes) {
        const std::vector<std::uint8_t> v(bytes);
        return unpack_uint32(v);
    };
    const auto s = [](std::initializer_list<std::uint8_t> bytes) {
        const std::vector<std::uint8_t> v(bytes);
        return unpack_int32(v);
    };
    check(u({0x05}) == std::pair<std::uint32_t, std::size_t>{5, 1}, "unpack_uint32 1 byte");
    check(u({0xC0, 0x00}) == std::pair<std::uint32_t, std::size_t>{192, 2}, "unpack_uint32 2 bytes");
    check(u({0xC1, 0x02}) == std::pair<std::uint32_t, std::size_t>{0x102 + 192, 2}, "unpack_uint32 2 bytes value");
    check(u({0xF0, 0x00, 0x00}) == std::pair<std::uint32_t, std::size_t>{12480, 3}, "unpack_uint32 3 bytes");
    check(u({0xFC, 0x00, 0x00, 0x00}) == std::pair<std::uint32_t, std::size_t>{798912, 4}, "unpack_uint32 4 bytes");
    check(u({0xFE, 0x01, 0x02, 0x03}) == std::pair<std::uint32_t, std::size_t>{(0x2010203u) + 798912u, 4},
          "unpack_uint32 4 bytes high bits");
    check(u({0xFF, 0x01, 0x02, 0x03, 0x04}) == std::pair<std::uint32_t, std::size_t>{0x01020304, 5}, "unpack_uint32 5 bytes");
    check(u({}) == std::pair<std::uint32_t, std::size_t>{0, 1}, "unpack_uint32 past the end reads zeros");
    check(s({0x04}) == std::pair<std::int32_t, std::size_t>{2, 1}, "unpack_int32 positive");
    check(s({0x05}) == std::pair<std::int32_t, std::size_t>{-3, 1}, "unpack_int32 negative");
    check(s({0xC0, 0x00}) == std::pair<std::int32_t, std::size_t>{96, 2}, "unpack_int32 2 bytes");
    check(s({0xC0, 0x01}) == std::pair<std::int32_t, std::size_t>{-97, 2}, "unpack_int32 2 bytes negative");
    check(s({0xF0, 0x00, 0x00}) == std::pair<std::int32_t, std::size_t>{6240, 3}, "unpack_int32 3 bytes");
    check(s({0xFF, 0x80, 0x00, 0x00, 0x01}) == std::pair<std::int32_t, std::size_t>{static_cast<std::int32_t>(0x80000001u), 5},
          "unpack_int32 5 bytes");
}

void seek_table_parse() {
    // Format 0, version 1, unpacked, latency 100, seek data at 0 (none); two 16-byte chunk records:
    // (bytes 4096, seek bytes 0, samples 2048, new feed 1), (bytes 4096, 0, 2048, 0), then a negative end.
    std::vector<std::uint8_t> table{0x00, 0x01, 0x00, 100, 0, 0, 0, 0};
    const auto put = [&](std::int32_t v) {
        const auto u = static_cast<std::uint32_t>(v);
        table.insert(table.end(), {static_cast<std::uint8_t>(u >> 24), static_cast<std::uint8_t>(u >> 16),
                                   static_cast<std::uint8_t>(u >> 8), static_cast<std::uint8_t>(u)});
    };
    for (const std::int32_t v : {4096, 0, 2048, 1, 4096, 0, 2048, 0, 0, 0, -1, 0}) put(v);
    const auto first = rwac::seek::parse(table, 1000);
    check(first.chunk_offset == 0 && first.stream_skip == 0 && first.player_skip == 100 && first.decoder_skip == 900 &&
              first.is_new_feed_chunk && first.seek_data_version == 1 && !first.seek_data,
          "seek parse in the first chunk");
    const auto second = rwac::seek::parse(table, 3000);
    // The first record is new-feed, so it is applied, then the second (which holds the target) replaces it.
    check(second.chunk_offset == 4096 && second.stream_skip == 2048 && second.player_skip == 100 &&
              second.decoder_skip == 3000 - 100 - 2048 && !second.is_new_feed_chunk,
          "seek parse in the second chunk");
    const auto past = rwac::seek::parse(table, 99999);
    check(past.decoder_skip == 0 && past.stream_skip == 0 && past.chunk_offset == 0 && past.seek_data_version == 0,
          "seek parse past the end fails");
}

void xma_stream_errors() {
    rwac::xma::Error error{};
    check(!rwac::xma::XmaStream::create(0, 0, &error) && error.kind == rwac::xma::Error::Kind::Channels,
          "XmaStream rejects 0 channels");
    check(!rwac::xma::XmaStream::create(3, 0, &error) && error.kind == rwac::xma::Error::Kind::Channels && error.value == 3,
          "XmaStream rejects 3 channels");
    check(!rwac::xma::XmaStream::create(2, 4, &error) && error.kind == rwac::xma::Error::Kind::DecoderTable,
          "XmaStream rejects decoder table 4");
    check(rwac::xma::XmaStream::create(2, 3).has_value(), "XmaStream accepts stereo table 3");
}

void xma_context_pool() {
    rwac::XmaContextPool pool;
    std::vector<rwac::CodecDecoder> decoders;
    for (int i = 0; i < 128; ++i) {
        auto d = rwac::CodecDecoder::create(3, pool, 4, 20); // 4 channels: two contexts
        if (!d) break;
        decoders.push_back(std::move(*d));
    }
    check(decoders.size() == 128, "256 contexts give 128 four-channel decoders");
    check(!rwac::CodecDecoder::create(3, pool, 1, 20), "an empty pool fails the factory");
    decoders.back().release(pool);
    decoders.pop_back();
    check(!rwac::CodecDecoder::create(3, pool, 6, 20), "three contexts do not fit in two");
    check(rwac::CodecDecoder::create(3, pool, 3, 20).has_value(), "a released decoder's contexts come back");
    check(rwac::CodecDecoder::create(5, pool, 1, 20).has_value(), "EALayer3 (speech, ealayer3.hpp) needs no XMA context: the factory succeeds");
    check(!rwac::CodecDecoder::create(2, pool, 1, 20), "PCM is not ported: the factory fails");
}

// A StreamFiles over named in-memory files.
class MemoryFiles final : public rwac::StreamFiles {
public:
    std::map<std::string, std::vector<std::uint8_t>, std::less<>> files;
    std::optional<std::uint64_t> size(std::string_view path) const override {
        const auto it = files.find(path);
        if (it == files.end()) return std::nullopt;
        return it->second.size();
    }
    bool read_at(std::string_view path, std::uint64_t offset, std::span<std::uint8_t> buf) const override {
        const auto it = files.find(path);
        if (it == files.end() || offset > it->second.size() || buf.size() > it->second.size() - offset) return false;
        std::copy_n(it->second.begin() + static_cast<std::ptrdiff_t>(offset), buf.size(), buf.begin());
        return true;
    }
};

template <class F>
bool wait_for(F&& done) {
    for (int i = 0; i < 2000; ++i) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return done();
}

void stream_pool() {
    auto files = std::make_shared<MemoryFiles>();
    // Format 0: three 16-byte chunks, the last with the top bit.
    std::vector<std::uint8_t> f0;
    for (int c = 0; c < 3; ++c) {
        const std::uint32_t word = 16u | (c == 2 ? 0x8000'0000u : 0u);
        f0.insert(f0.end(), {static_cast<std::uint8_t>(word >> 24), 0, 0, 16});
        for (int i = 4; i < 16; ++i) f0.push_back(static_cast<std::uint8_t>(c * 16 + i));
    }
    files->files["bank.big|data/audio/x.sns"] = f0;
    // Format 1: 'S' chunk of 12 bytes, 'E' of 8 (the parser needs more than 4 bytes left to cut a chunk).
    files->files["y.sns"] = {'S', 0, 0, 12, 1, 2, 3, 4, 5, 6, 7, 8, 'E', 0, 0, 8, 0, 0, 0, 0};

    rwac::StreamPools pools;
    check(pools.create(0x41424344, 1, 1024) == nullptr, "no pool without the host's files");
    pools.set_files(files);
    auto pool = pools.create(0x41424344, 2, 1024);
    check(pool != nullptr && pools.instance(0x41424344) == pool, "pool created and found");
    check(pools.instance(0x1) == nullptr, "unknown pool not found");

    auto a = rwac::StreamPool::acquire(pool, 7);
    auto a2 = rwac::StreamPool::acquire(pool, 7);
    auto b = rwac::StreamPool::acquire(pool, 8);
    auto c = rwac::StreamPool::acquire(pool, 9);
    check(a && a2 && b && !c, "two streams: one context shares, a third context finds none");

    const std::int32_t id = a->queue_file("bank.big|data/audio/x.sns", 0, rwac::ChunkParser::Format0);
    std::vector<std::vector<std::uint8_t>> chunks;
    check(wait_for([&] {
              while (auto chunk = a->get_chunk()) {
                  const auto bytes = chunk->data.slice();
                  chunks.emplace_back(bytes.begin(), bytes.end());
                  check(chunk->ticket.size() == 16, "format 0 chunk size");
                  a->release_chunk(chunk->ticket);
              }
              return chunks.size() == 3;
          }),
          "format 0 stream delivers three chunks");
    if (chunks.size() == 3) {
        check(chunks[0][0] == 0 && chunks[2][0] == 0 && chunks[1][5] == 21, "format 0 chunks in order, last bit cleared");
    }
    check(!a->request_live(id) && a->request_buffered(id), "a read request is free and buffered");

    const std::int32_t id1 = b->queue_file("y.sns", 0, rwac::ChunkParser::Format1);
    std::vector<std::uint32_t> sizes;
    check(wait_for([&] {
              while (auto chunk = b->get_chunk()) {
                  sizes.push_back(chunk->ticket.size());
                  b->release_chunk(chunk->ticket);
              }
              return sizes.size() == 2;
          }),
          "format 1 stream delivers two chunks");
    check(sizes == std::vector<std::uint32_t>{12, 8}, "format 1 chunk sizes");
    check(!b->request_live(id1), "format 1 request ends at 'E'");

    const std::int32_t missing = b->queue_file("missing.sns", 0, rwac::ChunkParser::Format1);
    check(wait_for([&] { return !b->request_live(missing); }), "a missing file frees its request");

    std::move(*a2).release();
    check(!rwac::StreamPool::acquire(pool, 9), "one reference left: the stream stays held");
    std::move(*a).release();
    auto d = rwac::StreamPool::acquire(pool, 9);
    check(d.has_value(), "the last release frees the stream");
    pools.release(pool);
    check(pools.instance(0x41424344) == nullptr && !rwac::StreamPool::acquire(pool, 10), "a released pool hands out nothing");
    std::move(*b).release();
    std::move(*d).release();
}

struct World {
    rwac::Mixer mixer;
    rwac::SubMixArena arena;
    rwac::XmaContextPool pool;
    std::vector<float> dac = std::vector<float>(rwac::FRAME_SAMPLES * 6, 0.f);
    bool start = false;
    rwac::Services services(double time) { return rwac::Services{mixer, arena, pool, time, dac, start}; }
};

void packet_player() {
    World w;
    rwac::VoiceCore voice;
    rwac::PacketPlayer player(0, 2);
    player.play_handler(48000.f, 2.f);
    auto data = std::make_shared<const std::vector<std::int16_t>>(std::vector<std::int16_t>{1000, -1000, 32767, -32768, 0, 5});
    player.submit_handler(rwac::Packet{42, 3, data});
    check(player.packet_in_use(42), "a submitted packet is in use");
    auto s = w.services(0.0);
    player.timer(voice, s);
    player.pre_process(w.mixer, false, 256);
    const auto status = player.process(voice, s, false);
    check(status == rwac::BufferStatus::Available && w.mixer.src_num_samples == 3, "packet player decodes the packet");
    const float scale = std::bit_cast<float>(0x3800'0100u);
    check(w.mixer.current(0)[0] == 1000.f * scale && w.mixer.current(1)[0] == -1000.f * scale &&
              w.mixer.current(0)[1] == 32767.f * scale && w.mixer.current(1)[2] == 5.f * scale,
          "packet player scales 16-bit samples by 0x38000100");
    check(!player.packet_in_use(42), "a decoded packet is no longer in use");
    player.timer(voice, s);
    check(player.base.attributes[0] == 3.0 / 48000.0, "packet player attribute 0 is the time played");
    player.stop_handler();
    player.pre_process(w.mixer, false, 256);
    player.process(voice, s, false);
    check(w.mixer.src_num_samples == 16 && std::abs(w.mixer.current(1)[15]) < 1e-9f, "stop declicks over 16 samples");
}

// ---- real data ----

struct Header {
    std::uint8_t version{}, codec{}, channels{}, play_type{};
    std::uint32_t rate{};
    std::int32_t num_samples{};
    std::size_t data_offset{}; // from the sample start
};

Header read_header(const rwac::DataRef& sample) {
    rwac::DataRef start = sample;
    std::size_t skip = 0;
    if (const auto s = start.slice(); !s.empty() && s[0] == 'H') {
        start = start.at(4);
        skip = 4;
    }
    rwac::BitGetter bits(start.slice());
    Header h;
    h.version = static_cast<std::uint8_t>(bits.get(4));
    h.codec = static_cast<std::uint8_t>(bits.get(4));
    h.channels = static_cast<std::uint8_t>(bits.get(6) + 1);
    h.rate = bits.get(18);
    h.play_type = static_cast<std::uint8_t>(bits.get(2));
    const bool looping = bits.get(1) != 0;
    h.num_samples = static_cast<std::int32_t>(bits.get(29));
    if (looping) bits.get(32);
    if (h.play_type == 2) bits.get(32);
    if (looping && h.play_type != 0) bits.get(32);
    h.data_offset = skip + (bits.position() >> 3);
    return h;
}

// The decoder driven directly, as SndPlayer1 feeds it (first chunk with a reset, the rest without),
// decoding at most 256 samples of one slot per call, from `first_chunk` (a bank sample's data after its
// header, or a .sns stream). The Rust harness does the same.
// How the first chunk is fed: SndPlayer1's SubmitChunk of a request that starts at a seek position
// (`fed` = its stream skip; feed type 0 for a new-feed chunk; the decoder skip and seek data when seeking).
struct FirstFeed {
    std::int32_t fed{0};
    std::uint8_t feed_type{0};
    std::int32_t decoder_skip{0};
    std::optional<rwac::DataRef> seek_data{};
    std::uint8_t seek_data_version{0};
};

std::vector<std::vector<float>> decode_direct(const rwac::DataRef& first_chunk, const Header& h, const FirstFeed& start = {}) {
    rwac::XmaContextPool pool;
    auto decoder = rwac::CodecDecoder::create(h.codec, pool, h.channels, 20);
    std::vector<std::vector<float>> out(h.channels);
    if (!decoder) return out;
    rwac::DataRef chunk = first_chunk;
    std::int32_t fed = start.fed;
    std::vector<std::uint8_t> queue;
    std::vector<std::vector<float>> buffers(h.channels, std::vector<float>(rwac::FRAME_SAMPLES));
    std::vector<std::span<float>> spans;
    for (auto& b : buffers) spans.emplace_back(b);
    bool first = true;
    for (;;) {
        while (fed < h.num_samples && queue.size() < 19) {
            const std::uint32_t word = chunk.u32_be(0);
            const std::uint32_t size = h.version == 0 ? word : word & 0x00FF'FFFFu;
            const auto samples = static_cast<std::int32_t>(chunk.u32_be(4));
            queue.push_back(decoder->feed(chunk.at(8), samples, first ? start.feed_type : std::uint8_t{1},
                                          first ? start.decoder_skip : 0, first ? start.seek_data : std::nullopt,
                                          first ? start.seek_data_version : std::uint8_t{0}, static_cast<std::int32_t>(size - 8u)));
            first = false;
            fed += samples;
            chunk = chunk.at(size);
        }
        if (queue.empty()) break;
        const std::int32_t remaining = decoder->samples_remaining(queue.front());
        if (remaining == 0) {
            queue.erase(queue.begin());
            continue;
        }
        const std::int32_t n = std::min<std::int32_t>(256, remaining);
        const std::int32_t produced = decoder->decode(spans, n);
        for (std::size_t c = 0; c < h.channels; ++c)
            out[c].insert(out[c].end(), buffers[c].begin(), buffers[c].begin() + produced);
        if (produced == 0) break;
    }
    decoder->release(pool);
    return out;
}

// SndPlayer1 end to end: the plug-in's timer and Process once per mixer frame; the decoded samples it hands
// the mixer (after its format change and start delay). A streamed play waits each frame until the stream has
// read ahead (its first request read to its end, or its buffer full), as the console's stream buffer would.
std::vector<std::vector<float>> play_through_snd_player(rwac::PlayParams params, const Header& h, rwac::StreamPools& pools,
                                                        std::uint8_t output_channels, bool streamed, bool& pool_restored) {
    World w;
    rwac::VoiceCore voice;
    rwac::SndPlayer1 player(0, output_channels, 1.0f);
    params.expel_mode = 1.0f;
    const float handle = player.begin_play();
    player.play_handler(std::move(params), handle, pools);
    std::vector<std::vector<float>> out(h.channels);
    double time = 0.0;
    std::size_t idle = 0;
    for (int frame = 0; frame < 1'000'000 && idle < 8; ++frame) {
        if (streamed) wait_for([&] { return player.request_buffered(handle); });
        auto s = w.services(time);
        player.timer(voice, s);
        w.mixer.mix_time = time;
        w.mixer.params_system_time = time;
        w.mixer.total_pitch = 1.f;
        player.pre_process(w.mixer, false, static_cast<std::int32_t>(rwac::FRAME_SAMPLES));
        const auto status = player.process(voice, s, false);
        const std::int32_t n = w.mixer.src_num_samples;
        if (status == rwac::BufferStatus::Available && n > 0 && w.mixer.src_num_channels == h.channels) {
            for (std::size_t c = 0; c < h.channels; ++c) {
                const auto cur = w.mixer.current(c);
                out[c].insert(out[c].end(), cur.begin(), cur.begin() + n);
            }
            idle = 0;
        } else if (!out[0].empty()) {
            ++idle;
        }
        time += static_cast<double>(rwac::FRAME_SAMPLES) / 48000.0;
        if (!out[0].empty() && out[0].size() >= static_cast<std::size_t>(h.num_samples) && player.request_done(handle)) break;
    }
    // The request ends: its decoder goes back to the pool (all 256 contexts free again).
    auto s = w.services(time);
    player.timer(voice, s);
    player.stop_handler(voice, w.pool);
    const bool first_half = rwac::Decoder::create(w.pool, 255, 1).has_value();   // 128 contexts
    const bool second_half = rwac::Decoder::create(w.pool, 255, 1).has_value();  // the other 128
    pool_restored = first_half && second_half && voice.state == rwac::VoiceState::ExpelAfterDecay;
    return out;
}

void write_dump(std::ofstream& file, const std::vector<std::vector<float>>& decoded, std::uint32_t channels) {
    const std::uint32_t frames = decoded.empty() ? 0u : static_cast<std::uint32_t>(decoded[0].size());
    file.write(reinterpret_cast<const char*>(&channels), 4);
    file.write(reinterpret_cast<const char*>(&frames), 4);
    for (std::uint32_t i = 0; i < frames; ++i)
        for (std::uint32_t c = 0; c < channels; ++c) file.write(reinterpret_cast<const char*>(&decoded[c][i]), 4);
}

struct Wav {
    std::uint16_t channels{};
    std::uint32_t rate{};
    std::vector<std::int16_t> samples; // interleaved
};

std::optional<Wav> read_wav(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::vector<std::uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WAVE", 4) != 0) return std::nullopt;
    const auto le16 = [&](std::size_t at) { return static_cast<std::uint16_t>(d[at] | (d[at + 1] << 8)); };
    const auto le32 = [&](std::size_t at) {
        return std::uint32_t{d[at]} | (std::uint32_t{d[at + 1]} << 8) | (std::uint32_t{d[at + 2]} << 16) | (std::uint32_t{d[at + 3]} << 24);
    };
    Wav wav;
    std::size_t at = 12;
    while (at + 8 <= d.size()) {
        const std::uint32_t size = le32(at + 4);
        if (std::memcmp(d.data() + at, "fmt ", 4) == 0) {
            wav.channels = le16(at + 10);
            wav.rate = le32(at + 12);
        } else if (std::memcmp(d.data() + at, "data", 4) == 0) {
            const std::size_t n = std::min<std::size_t>(size, d.size() - at - 8) / 2;
            wav.samples.resize(n);
            for (std::size_t i = 0; i < n; ++i) wav.samples[i] = static_cast<std::int16_t>(le16(at + 8 + 2 * i));
        }
        at += 8 + size + (size & 1);
    }
    return wav;
}

struct Diff {
    double max{0}, rms{0};
};

// Difference in 16-bit units between the decoder's output (shifted by `lag` samples) and the WAV.
Diff diff_at(const std::vector<std::vector<float>>& ours, const Wav& wav, std::ptrdiff_t lag,
             std::size_t limit = std::numeric_limits<std::size_t>::max()) {
    Diff d;
    double sum = 0;
    std::size_t count = 0;
    const std::size_t frames = std::min(limit, wav.samples.size() / std::max<std::size_t>(wav.channels, 1));
    for (std::size_t c = 0; c < ours.size() && c < wav.channels; ++c) {
        for (std::size_t i = 0; i < frames; ++i) {
            const std::ptrdiff_t j = static_cast<std::ptrdiff_t>(i) + lag;
            const double a = j >= 0 && static_cast<std::size_t>(j) < ours[c].size() ? ours[c][static_cast<std::size_t>(j)] * 32768.0 : 0.0;
            const double b = wav.samples[i * wav.channels + c];
            const double e = std::abs(a - b);
            d.max = std::max(d.max, e);
            sum += e * e;
            ++count;
        }
    }
    d.rms = count ? std::sqrt(sum / static_cast<double>(count)) : 0.0;
    return d;
}

void real_bank(const skate3::assets::BigArchive& big, const char* entry_name, const char* wav_dir,
               const std::optional<std::filesystem::path>& wav_root, const std::optional<std::filesystem::path>& dump) {
    const auto* entry = big.find(entry_name);
    check(entry != nullptr, "bank present in audiofiles.big", entry_name);
    if (!entry) return;
    std::printf("bank %s: BIG entry compression %u, %u bytes\n", entry_name, entry->compression, entry->unpacked_size);
    auto bytes = std::make_shared<const std::vector<std::uint8_t>>(big.read(*entry));
    const auto parsed = rwac::SpliceBank::parse(bytes, 0);
    const auto* bank = std::get_if<rwac::SpliceBank>(&parsed);
    check(bank != nullptr, "splice bank parses", entry_name);
    if (!bank) return;
    std::printf("  %zu samples\n", bank->toc.size());
    const rwac::DataRef base{bytes, bank->sample_base};
    std::size_t agree = 0, counts_ok = 0, compared = 0, exact = 0;
    double worst_max = 0, worst_rms = 0, sum_rms = 0;
    std::map<std::ptrdiff_t, std::size_t> lags;
    std::vector<std::string> lines;
    std::size_t seek_checked = 0, seek_used = 0, seek_tail_exact = 0;
    double seek_tail_worst = 0;
    std::ofstream dump_file, seek_dump;
    if (dump) {
        std::filesystem::create_directories(*dump);
        const std::string stem = std::filesystem::path(entry_name).stem().string();
        dump_file.open(*dump / (stem + ".cpp.f32"), std::ios::binary);
        seek_dump.open(*dump / (stem + ".seek.cpp.f32"), std::ios::binary);
    }
    for (std::size_t n = 0; n < bank->toc.size(); ++n) {
        const rwac::DataRef sample = base.at(static_cast<std::size_t>(bank->toc[n].sample_data));
        const Header h = read_header(sample);
        const auto direct = decode_direct(sample.at(h.data_offset), h);
        bool pool_restored = false;
        rwac::StreamPools no_pools;
        rwac::PlayParams params;
        params.ram_sample = sample;
        const auto played = play_through_snd_player(std::move(params), h, no_pools, 2, false, pool_restored);
        const bool count_ok = !direct.empty() && direct[0].size() == static_cast<std::size_t>(h.num_samples);
        counts_ok += count_ok ? 1 : 0;
        bool same = played.size() == direct.size();
        for (std::size_t c = 0; same && c < direct.size(); ++c) same = played[c] == direct[c];
        agree += same ? 1 : 0;
        if (!count_ok)
            check(false, "decoded sample count equals the header's",
                  std::string(entry_name) + " #" + std::to_string(n) + ": " + std::to_string(direct.empty() ? 0 : direct[0].size()) +
                      " vs " + std::to_string(h.num_samples));
        if (!same)
            check(false, "SndPlayer1 output equals the decoder's", std::string(entry_name) + " #" + std::to_string(n) + ": " +
                                                                        std::to_string(played.empty() ? 0 : played[0].size()) + " samples");
        if (!pool_restored) check(false, "SndPlayer1 returns its XMA contexts and expels the voice", std::to_string(n));
        if (dump_file) write_dump(dump_file, direct, h.channels);
        // A seek to the middle through the sample's seek table, as the Splicer plays a seek point: SndPlayer1
        // against the same first feed made directly, and against the full decode's tail once the decoder has
        // warmed up (1024 samples).
        if (bank->toc[n].seek_table >= 0 && h.num_samples > 1) {
            const rwac::DataRef table = base.at(static_cast<std::size_t>(bank->toc[n].seek_table));
            const std::int32_t seek_sample = h.num_samples / 2;
            const rwac::seek::SeekPosition pos = rwac::seek::parse(table.slice(), seek_sample);
            const bool seeking = pos.stream_skip != 0 || pos.decoder_skip != 0 || pos.player_skip != 0;
            FirstFeed start;
            start.fed = pos.stream_skip;
            start.feed_type = pos.is_new_feed_chunk ? 0 : 1;
            start.decoder_skip = seeking ? pos.decoder_skip : 0;
            if (seeking && pos.seek_data) start.seek_data = table.at(*pos.seek_data);
            start.seek_data_version = seeking ? static_cast<std::uint8_t>(pos.seek_data_version) : std::uint8_t{0};
            const auto seek_direct = decode_direct(sample.at(h.data_offset + pos.chunk_offset), h, start);
            rwac::PlayParams seek_params;
            seek_params.ram_sample = sample;
            seek_params.seek_table = table;
            seek_params.seek_time = (static_cast<double>(seek_sample) + 0.5) / static_cast<double>(h.rate);
            bool seek_pool_restored = false;
            const auto seek_played = play_through_snd_player(std::move(seek_params), h, no_pools, 2, false, seek_pool_restored);
            const std::int32_t begin = pos.stream_skip + start.decoder_skip;
            const std::size_t seek_frames = seek_direct.empty() ? 0 : seek_direct[0].size();
            seek_checked += 1;
            seek_used += seeking ? 1 : 0;
            if (seek_frames != static_cast<std::size_t>(h.num_samples - begin))
                check(false, "a seek decodes from the chunk's decoder skip to the end",
                      std::string(entry_name) + " #" + std::to_string(n) + ": " + std::to_string(seek_frames) + " vs " +
                          std::to_string(h.num_samples - begin));
            if (seek_played != seek_direct)
                check(false, "SndPlayer1 seek output equals the decoder's", std::string(entry_name) + " #" + std::to_string(n));
            if (!seek_pool_restored) check(false, "seeking SndPlayer1 returns its XMA contexts", std::to_string(n));
            double tail_max = 0;
            for (std::size_t c = 0; c < seek_direct.size(); ++c)
                for (std::size_t i = 1024; i < seek_direct[c].size() && static_cast<std::size_t>(begin) + i < direct[c].size(); ++i)
                    tail_max = std::max(tail_max, std::abs(static_cast<double>(seek_direct[c][i]) - direct[c][static_cast<std::size_t>(begin) + i]));
            seek_tail_exact += tail_max == 0.0 ? 1 : 0;
            seek_tail_worst = std::max(seek_tail_worst, tail_max);
            if (seek_dump) write_dump(seek_dump, seek_direct, h.channels);
        }
        if (wav_root) {
            const auto wav = read_wav(*wav_root / wav_dir / (std::to_string(n) + ".wav"));
            if (!wav) continue;
            ++compared;
            const Diff at0 = diff_at(direct, *wav, 0);
            std::ptrdiff_t best_lag = 0;
            Diff best = at0;
            for (std::ptrdiff_t lag = -1024; lag <= 1024; ++lag) {
                const Diff d = diff_at(direct, *wav, lag);
                if (d.rms < best.rms) {
                    best = d;
                    best_lag = lag;
                }
            }
            ++lags[best_lag];
            exact += at0.max == 0.0 ? 1 : 0;
            worst_max = std::max(worst_max, at0.max);
            worst_rms = std::max(worst_rms, at0.rms);
            sum_rms += at0.rms;
            const std::size_t wav_frames = wav->samples.size() / std::max<std::uint16_t>(wav->channels, 1);
            char line[400];
            std::snprintf(line, sizeof line,
                          "  #%-4zu ch %u rate %5u ours %7zu wav %7zu (ch %u rate %5u)  lag0 max %7.1f rms %8.3f  best lag %+5td max %7.1f rms %8.3f\n",
                          n, h.channels, h.rate, direct.empty() ? std::size_t{0} : direct[0].size(), wav_frames, wav->channels, wav->rate,
                          at0.max, at0.rms, best_lag, best.max, best.rms);
            lines.emplace_back(line);
        }
    }
    std::printf("  sample counts equal to the header: %zu / %zu; SndPlayer1 == decoder: %zu / %zu\n", counts_ok,
                bank->toc.size(), agree, bank->toc.size());
    std::printf("  seek to the middle: %zu samples (%zu with a nonzero seek position); tail after 1024 samples equal to the "
                "full decode: %zu, worst difference %.3g\n",
                seek_checked, seek_used, seek_tail_exact, seek_tail_worst);
    if (wav_root) {
        std::printf("  vs vgmstream WAVs (%zu compared, 16-bit units): identical %zu; worst max %.1f, worst rms %.3f, mean rms %.4f\n",
                    compared, exact, worst_max, worst_rms, compared ? sum_rms / static_cast<double>(compared) : 0.0);
        std::printf("  best-lag histogram:");
        for (const auto& [lag, count] : lags) std::printf(" %+td:%zu", lag, count);
        std::printf("\n");
        for (const auto& line : lines) std::fputs(line.c_str(), stdout);
    }
}

// A streamed sample: an ambience bed, its header (.snr) from ambienceresident.big, its chunks (.sns) read from
// ambience.big through GameStreamFiles and a StreamPool by SndPlayer1 (play type 1, Format0 chunks), as the
// Rust `world/environment.rs` plays a bed; five channels, so three XMA contexts (two stereo, one mono).
void real_stream(const std::filesystem::path& game_root, const char* stem, const std::optional<std::filesystem::path>& wav_root,
                 const std::optional<std::filesystem::path>& dump) {
    const auto audio = game_root / "data" / "audio";
    const skate3::assets::BigArchive resident(audio / "ambienceresident.big");
    const skate3::assets::BigArchive ambience(audio / "ambience.big");
    const auto* snr_entry = resident.find(std::string(stem) + ".snr");
    const auto* sns_entry = ambience.find(std::string(stem) + ".sns");
    check(snr_entry && sns_entry, "ambience bed present", stem);
    if (!snr_entry || !sns_entry) return;
    auto snr = std::make_shared<const std::vector<std::uint8_t>>(resident.read(*snr_entry));
    auto sns = std::make_shared<const std::vector<std::uint8_t>>(ambience.read(*sns_entry));
    const rwac::DataRef snr_ref{snr, 0};
    const Header h = read_header(snr_ref);
    std::printf("stream %s: %s (compression %u) + %s (compression %u, %u bytes): version %u codec %u, %u ch, %u Hz, play type %u, %d samples\n",
                stem, snr_entry->path.c_str(), snr_entry->compression, sns_entry->path.c_str(), sns_entry->compression,
                sns_entry->unpacked_size, h.version, h.codec, h.channels, h.rate, h.play_type, h.num_samples);
    const auto decode_start = std::chrono::steady_clock::now();
    const auto direct = decode_direct(rwac::DataRef{sns, 0}, h);
    const double decode_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - decode_start).count();
    std::printf("  decoder speed: %.1f s of %u-channel audio in %.3f s (%.0fx real time)\n",
                static_cast<double>(h.num_samples) / h.rate, h.channels, decode_seconds,
                static_cast<double>(h.num_samples) / h.rate / std::max(decode_seconds, 1e-9));
    auto files = std::make_shared<rwac::GameStreamFiles>(game_root);
    rwac::StreamPools pools;
    pools.set_files(files);
    pools.create(0x416D'6230, 1, 0x8'0000);
    rwac::PlayParams params;
    std::string path = "data\\audio\\ambience.big|" + sns_entry->path;
    std::replace(path.begin(), path.end(), '/', '\\');
    params.stream_path = path;
    params.ram_sample = snr_ref;
    params.stream_pool = 0x416D'6230;
    bool pool_restored = false;
    const auto played = play_through_snd_player(std::move(params), h, pools, 6, true, pool_restored);
    const std::size_t direct_frames = direct.empty() ? 0 : direct[0].size();
    const std::size_t played_frames = played.empty() ? 0 : played[0].size();
    check(direct_frames == static_cast<std::size_t>(h.num_samples), "streamed decode yields the header's sample count",
          std::to_string(direct_frames) + " vs " + std::to_string(h.num_samples));
    check(played == direct, "streamed SndPlayer1 output equals the decoder's",
          std::to_string(played_frames) + " vs " + std::to_string(direct_frames) + " frames");
    check(pool_restored, "streamed SndPlayer1 returns its XMA contexts and expels the voice");
    std::printf("  decoded %zu frames directly, %zu through SndPlayer1 + StreamPool; equal: %s\n", direct_frames, played_frames,
                played == direct ? "yes" : "no");
    if (dump) {
        std::filesystem::create_directories(*dump);
        std::ofstream file(*dump / (std::string(stem) + ".cpp.f32"), std::ios::binary);
        write_dump(file, direct, h.channels);
    }
    if (wav_root) {
        const auto wav = read_wav(*wav_root / "ambience" / (std::string(stem) + ".wav"));
        if (!wav) return;
        const Diff at0 = diff_at(direct, *wav, 0);
        std::ptrdiff_t best_lag = 0;
        double best_rms = diff_at(direct, *wav, 0, 48000).rms;
        for (std::ptrdiff_t lag = -1024; lag <= 1024; ++lag) {
            const double rms = diff_at(direct, *wav, lag, 48000).rms;
            if (rms < best_rms) {
                best_rms = rms;
                best_lag = lag;
            }
        }
        std::printf("  vs vgmstream WAV (%u ch, %u Hz, %zu frames): lag 0 max %.1f rms %.3f (16-bit units); best lag over the "
                    "first second %+td\n",
                    wav->channels, wav->rate, wav->samples.size() / std::max<std::uint16_t>(wav->channels, 1), at0.max, at0.rms,
                    best_lag);
    }
}

} // namespace

int main(int argc, char** argv) {
    std::optional<std::filesystem::path> audiofiles, wav_root, dump;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string_view key = argv[i];
        if (key == "--audiofiles") audiofiles = argv[i + 1];
        else if (key == "--wav-root") wav_root = argv[i + 1];
        else if (key == "--dump") dump = argv[i + 1];
    }

    half_imdct_matches_the_reference_sum();
    seek_varints();
    seek_table_parse();
    xma_stream_errors();
    xma_context_pool();
    stream_pool();
    packet_player();

    if (audiofiles) {
        try {
            const skate3::assets::BigArchive big(*audiofiles);
            real_bank(big, "data/audio/Skate_Collisions.bnk", "collision-banks/Skate_Collisions", wav_root, dump);
            real_bank(big, "data/audio/sk8_foley.bnk", "sk8_foley", wav_root, dump);
            real_stream(audiofiles->parent_path().parent_path().parent_path(), "23_Press_start_screen", wav_root, dump);
            // A streamed read through GameStreamFiles over the same archive.
            auto files = std::make_shared<rwac::GameStreamFiles>(audiofiles->parent_path());
            const std::string path = audiofiles->filename().string() + "|data\\audio\\sk8_foley.bnk";
            const auto size = files->size(path);
            const auto* entry = big.find("data/audio/sk8_foley.bnk");
            check(size && entry && *size == entry->unpacked_size, "GameStreamFiles finds an entry by a backslash path");
            if (size && entry) {
                std::vector<std::uint8_t> head(64);
                check(files->read_at(path, 0, head), "GameStreamFiles reads at an offset");
                const auto whole = big.read(*entry);
                check(std::equal(head.begin(), head.end(), whole.begin()), "GameStreamFiles bytes match BigArchive::read");
                std::vector<std::uint8_t> tail(16);
                check(files->read_at(path, *size - 16, tail) && std::equal(tail.begin(), tail.end(), whole.end() - 16),
                      "GameStreamFiles reads the entry's end");
                check(!files->read_at(path, *size - 15, tail), "GameStreamFiles refuses a read past the entry");
            }
        } catch (const std::exception& e) {
            check(false, "real data", e.what());
        }
    } else {
        std::printf("SKIP real data (pass --audiofiles <audiofiles.big> [--wav-root <dir>] [--dump <dir>])\n");
    }

    if (g_failures != 0) {
        std::printf("%d check(s) failed\n", g_failures);
        return 1;
    }
    std::printf("sampledata_tests: all checks passed\n");
    return 0;
}
