// `rw::audio::core::SndPlayer1`: plays EAAC samples through a `CodecDecoder`. Requests queue from
// `Play` events (`PlayHandler` 0x82c00b28); a `TIMERSTAGE_BEFOREMIXER` timer
// (`RwacTimerClient` 0x82bff0e0) starts them and feeds their chunks; `Process` 0x82bfba90
// decodes what the next plug-in asks for. RAM samples (play type 0) feed from memory; streamed
// ones (type 1, and type 2's part past the RAM data) read their chunks through a stream of the
// request's `StreamPool` (stream_pool.hpp).
//
// C++ port of skate2-audio `rwac/plugins/snd_player.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained
// in docs/licenses/skate-audio-reference-GPL-3.0.txt). The Rust-private items are in
// `rwac::snd_player_detail`; Rust `as i32` / `as i64` casts from floats saturate (NaN -> 0) through
// as_i32 (rwac_math.hpp) / snd_player_detail::as_i64.
#pragma once

#include "../decoder.hpp"
#include "../formats/snr.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"
#include "../seek.hpp"
#include "../stream_pool.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

namespace snd_player_detail {

inline constexpr std::size_t FEED_SLOTS = 20;
inline constexpr std::size_t DECODER_SLOTS = 20;
// `RwacTimerClient`: an EA-XMA request starts one mixer frame (256 / 48000 s) later.
inline const double XMA_START_DELAY = std::bit_cast<double>(std::uint64_t{0x3f75'd867'c3ec'e2a5});
// The `AcquireStream` contexts: one per player, standing for its address.
inline std::atomic<std::uint64_t> NEXT_CONTEXT{1};

// Rust's `as i64` from a float: truncate, saturate out of range, NaN -> 0 (the 64-bit companion of
// rwac_math.hpp's as_i32).
template <class Float>
std::int64_t as_i64(Float x) {
    if (std::isnan(x)) return 0;
    if (x >= static_cast<Float>(9223372036854775808.0)) return std::numeric_limits<std::int64_t>::max();
    if (x <= static_cast<Float>(-9223372036854775808.0)) return std::numeric_limits<std::int64_t>::min();
    return static_cast<std::int64_t>(x);
}

// `SndPlayer1::RequestInternal`.
struct RequestInternal {
    double start_time{0.0};
    std::optional<CodecDecoder> decoder{};
    float request_handle{0.f};
    float sample_rate{0.f};
    std::int32_t num_samples{0};
    std::int32_t loop_start{0};
    std::int32_t player_skip_remaining{0};
    std::int32_t decoder_skip{0};
    std::int32_t stream_skip{0};
    // 0 free, 1 queued, 2 started, 3 fully fed, 4 finished.
    std::uint8_t state{0};
    std::uint8_t num_channels{0};
};

// `SndPlayer1::RequestExternal`.
struct RequestExternal {
    double stream_file_offset{0.0};
    std::optional<DataRef> sample_data{};
    std::int32_t loop_start_stream_offset{0};
    // +0x10: the samples a play type 2 sample keeps in RAM before its stream.
    std::int32_t giga{0};
    std::int32_t num_samples_fed{0};
    std::int32_t num_bytes_fed{0};
    // +0x1C: the stream path, kept when a loop or a header still has to be read from it.
    std::optional<std::string> path{};
    // +0x24/+0x28: the acquired stream.
    std::optional<StreamHandle> stream{};
    // +0x2C: the first `QueueFile` request.
    std::int32_t request_id{0};
    std::optional<DataRef> next_chunk{};
    std::optional<DataRef> loop_start_chunk{};
    std::optional<DataRef> seek_data{};
    std::int32_t player_skip{0};
    std::uint32_t seek_chunk_offset{0};
    std::int32_t seek_data_version{0};
    std::uint8_t codec{0};
    std::uint8_t play_type{0};
    std::uint8_t feed_slot_latest{0};
    std::uint8_t expel_mode{0};
    std::uint8_t format_version{0};
    bool seek_chunk_is_new_feed{false};
};

// `SndPlayer1::SndPlayer1FeedDesc`.
struct FeedDesc {
    // +0: the stream chunk the slot holds until `FeedCleanup`.
    std::optional<ChunkTicket> chunk{};
    std::int32_t chunk_samples_played{0};
    std::uint8_t decoder_request_handle{0};
    // 0 free, 1 fed, 2 consumed.
    std::uint8_t feed_state{0};
    std::uint8_t request_index{0};
};

inline bool active(std::uint8_t state) { return state != 0 && state != 4; }

inline std::uint32_t be32(std::span<const std::uint8_t> data, std::size_t at) {
    if (at > data.size() || data.size() - at < 4) return 0;
    return (std::uint32_t{data[at]} << 24) | (std::uint32_t{data[at + 1]} << 16) | (std::uint32_t{data[at + 2]} << 8) |
           std::uint32_t{data[at + 3]};
}

} // namespace snd_player_detail

// Parameters of `Play` event 5 (event 0 is the same without the seek).
struct PlayParams {
    double start_time{0.0};
    double stream_file_offset{0.0};
    double seek_time{0.0};
    std::optional<std::string> stream_path{};
    // The sample: its EAAC header followed by its chunks.
    std::optional<DataRef> ram_sample{};
    std::optional<DataRef> seek_table{};
    std::uint32_t stream_pool{0};
    // Rounded to a byte; 1 expels the voice after its decay once the request ends.
    float expel_mode{0.f};
};

class SndPlayer1 : public PlugIn {
    using RequestInternal = snd_player_detail::RequestInternal;
    using RequestExternal = snd_player_detail::RequestExternal;
    using FeedDesc = snd_player_detail::FeedDesc;
    static constexpr std::size_t FEED_SLOTS = snd_player_detail::FEED_SLOTS;

    std::vector<RequestInternal> internal_;
    std::vector<RequestExternal> external_;
    std::array<FeedDesc, FEED_SLOTS> feed_{};
    float current_request_handle_{0.f};
    float current_request_sample_rate_{48000.f};
    std::int32_t current_request_samples_played_{0};
    std::int32_t current_request_num_samples_{0};
    // `*mpRequestHandle` and `*mpNumUnexecutedPlayHandlers` (the external buffer the game
    // writes through `Play`).
    float request_handle_counter_{0.f};
    std::uint32_t num_unexecuted_play_handlers_{0};
    float last_request_handle_processed_{0.f};
    float last_request_handle_successfully_processed_{0.f};
    float previous_sample_rate_{48000.f};
    std::uint16_t samples_requested_{0};
    std::vector<float> declick_;
    std::uint8_t max_channels_;
    std::uint8_t next_free_request_{0};
    std::uint8_t next_request_to_free_{0};
    std::uint8_t current_request_{0};
    std::uint8_t max_requests_;
    bool dc_offsets_gathered_{false};
    std::uint8_t num_declick_samples_{0};
    std::uint8_t next_feed_slot_to_fill_{0};
    std::uint8_t next_feed_slot_to_free_{0};
    // What `AcquireStream` tells this player's streams apart by.
    std::uint64_t context_;

    static std::uint8_t clamp_requests(float max_requests) {
        return static_cast<std::uint8_t>(std::clamp(round_half_away(max_requests), 1, 255));
    }

public:
    // `SndPlayer1::CreateInstance` 0x82bff4f8; `max_requests` is the constructor parameter.
    SndPlayer1(std::uint8_t input_channels, std::uint8_t output_channels, float max_requests)
        : PlugIn(descs::SND_PLAYER1, input_channels, output_channels),
          internal_(clamp_requests(max_requests)),
          external_(clamp_requests(max_requests)),
          declick_(std::size_t{output_channels}, 0.f),
          max_channels_(output_channels),
          max_requests_(clamp_requests(max_requests)),
          context_(snd_player_detail::NEXT_CONTEXT.fetch_add(1, std::memory_order_relaxed)) {}

    // `EventEvent` events 0/5, the game side: takes the next request handle (wrapping at
    // 4194304) and counts an unexecuted play. The caller queues `play_handler`.
    float begin_play() {
        request_handle_counter_ += 1.0f;
        num_unexecuted_play_handlers_ += 1u;
        if (request_handle_counter_ > 4'194'304.0f) request_handle_counter_ = 1.0f;
        return request_handle_counter_;
    }

    // `EventEvent` event 2: whether request `handle` is done. One older than the current request
    // is; the current one, or one the play handler processed without success, is once the player
    // is idle (attribute 2, the current request's length, is 0); one not processed yet is not.
    [[nodiscard]] bool request_done(float handle) const {
        const auto current = static_cast<float>(base.attributes[0]);
        const bool idle = base.attributes[2] == 0.0;
        if (handle < current) return true;
        if (handle == current) return idle;
        if (handle > last_request_handle_processed_ || handle <= last_request_handle_successfully_processed_) return false;
        return idle;
    }

    // `EventEvent` event 3's second answer: the active request with the handle is buffered. A
    // RAM sample (play type 0) is; a streamed one (1, 2) once it has no stream, or its first
    // stream request is read to its end or the stream stopped with a full buffer.
    [[nodiscard]] bool request_buffered(float handle) const {
        for (std::size_t i = 0; i < internal_.size() && i < external_.size(); ++i) {
            const RequestInternal& internal = internal_[i];
            const RequestExternal& external = external_[i];
            if (internal.request_handle != handle || !snd_player_detail::active(internal.state)) continue;
            switch (external.play_type) {
            case 1:
            case 2: return !external.stream || external.stream->request_buffered(external.request_id);
            case 0: return true;
            default: break;
            }
        }
        return false;
    }

    // `ModifyStartTimeHandler` 0x82bfb0b8 (event 4): the first active request with the handle
    // takes the new start time while its own is still ahead of the system time.
    void modify_start_time_handler(float handle, double start_time, double system_time) {
        const auto request = std::find_if(internal_.begin(), internal_.end(), [&](const RequestInternal& r) {
            return r.request_handle == handle && snd_player_detail::active(r.state);
        });
        if (request == internal_.end()) return;
        if (request->start_time > system_time) request->start_time = start_time;
    }

    // `PlayHandler` 0x82c00b28. A streamed sample takes a stream of its pool (`GetInstance`,
    // `AcquireStream`; the request ends when there is none) and queues its file from the seek
    // chunk, then, when looped, twice from the loop start.
    void play_handler(PlayParams params, float handle, const StreamPools& pools) {
        num_unexecuted_play_handlers_ -= 1u;
        last_request_handle_processed_ = handle;
        const auto index = std::size_t{next_free_request_};
        if (internal_[index].state != 0) return;
        {
            RequestInternal& req = internal_[index];
            RequestExternal& ext = external_[index];
            req.request_handle = handle;
            req.decoder = std::nullopt;
            req.start_time = params.start_time;
            ext.stream_file_offset = params.stream_file_offset;
            ext.expel_mode = static_cast<std::uint8_t>(round_half_away(params.expel_mode));
            req.state = 1;
            ext.num_samples_fed = 0;
            ext.num_bytes_fed = 0;
            ext.stream = std::nullopt;
            ext.request_id = 0;
            ext.path = std::nullopt;
        }
        unpack_header(index, params.ram_sample ? &*params.ram_sample : nullptr);
        if (params.seek_time > 0.0 && internal_[index].num_channels == 0) {
            // `SeekTableParser::ParseHeaderData` 0x82be3220: a version 1 table carries the header.
            std::optional<DataRef> header;
            if (params.seek_table) {
                const auto table = params.seek_table->slice();
                if (!table.empty() && table[0] == 1) header = params.seek_table->at(12);
            }
            unpack_header(index, header ? &*header : nullptr);
        }
        {
            const RequestInternal& req = internal_[index];
            std::int32_t seek_sample =
                as_i32(static_cast<double>(req.sample_rate) * params.seek_time);
            if (seek_sample <= 0 || external_[index].play_type == 2 || req.loop_start >= 0) seek_sample = 0;
            if (req.num_samples <= seek_sample) {
                internal_[index].state = 0;
                internal_[index].num_samples = 0;
                return;
            }
            set_seek_data(index, params.seek_table ? &*params.seek_table : nullptr, seek_sample);
        }
        RequestExternal& ext = external_[index];
        if (ext.format_version == 1 && (!params.stream_path || params.stream_path->empty())) {
            if (params.ram_sample) {
                const DataRef next = params.ram_sample->at(static_cast<std::size_t>(ext.seek_chunk_offset));
                ext.loop_start_chunk = next.at(static_cast<std::size_t>(static_cast<std::uint32_t>(ext.loop_start_stream_offset)));
                ext.next_chunk = next;
            }
        } else if (ext.play_type == 1 || ext.play_type == 2) {
            std::optional<StreamHandle> acquired;
            if (const auto pool = pools.instance(params.stream_pool)) acquired = StreamPool::acquire(pool, context_);
            if (!acquired) {
                internal_[index].state = 0;
                internal_[index].num_samples = 0;
                return;
            }
            const std::string path = params.stream_path ? std::move(*params.stream_path) : std::string{};
            const RequestInternal& req = internal_[index];
            if (req.loop_start >= 0 || req.num_channels == 0) ext.path = path;
            const ChunkParser parser = ext.format_version == 0 ? ChunkParser::Format0 : ChunkParser::Format1;
            if (!(ext.play_type == 2 && req.loop_start >= 0 && ext.giga > req.loop_start)) {
                const auto offset = static_cast<std::int64_t>(
                    static_cast<std::uint64_t>(snd_player_detail::as_i64(ext.stream_file_offset)) +
                    std::uint64_t{ext.seek_chunk_offset});
                ext.request_id = acquired->queue_file(path, static_cast<std::uint64_t>(offset), parser);
            }
            const bool queue_loop_now = req.loop_start >= 0 && !(ext.play_type == 2 && ext.giga >= req.num_samples);
            ext.stream = std::move(acquired);
            if (queue_loop_now) {
                for (int i = 0; i < 2; ++i) {
                    const std::int32_t id = queue_loop(index, parser);
                    if (external_[index].request_id == 0) external_[index].request_id = id;
                }
            }
        }
        internal_[index].state = 1;
        next_free_request_ = static_cast<std::uint8_t>(next_free_request_ + 1);
        if (next_free_request_ == max_requests_) next_free_request_ = 0;
        last_request_handle_successfully_processed_ = handle;
    }

    // `StopHandler` 0x82bff708.
    void stop_handler(VoiceCore& voice, XmaContextPool& pool) { remove_all_requests(voice, pool); }

private:
    // `UnpackHeader` 0x82bf2390.
    void unpack_header(std::size_t index, const DataRef* header) {
        RequestInternal& req = internal_[index];
        RequestExternal& ext = external_[index];
        if (!header) {
            req.num_channels = 0;
            req.sample_rate = 0.f;
            req.num_samples = 0x7FFF'FFFF;
            req.loop_start = -1;
            ext.codec = 0xFF;
            ext.play_type = 1;
            ext.loop_start_stream_offset = 0;
            ext.sample_data = std::nullopt;
            ext.format_version = 1;
            return;
        }
        DataRef start = *header;
        if (const auto s = start.slice(); !s.empty() && s[0] == 'H') start = start.at(4);
        BitGetter bits(start.slice());
        ext.format_version = static_cast<std::uint8_t>(bits.get(4));
        ext.codec = static_cast<std::uint8_t>(bits.get(4));
        req.num_channels = static_cast<std::uint8_t>(static_cast<std::uint8_t>(bits.get(6)) + 1);
        req.sample_rate = static_cast<float>(bits.get(18));
        ext.play_type = static_cast<std::uint8_t>(bits.get(2));
        const bool looping = bits.get(1) != 0;
        req.num_samples = static_cast<std::int32_t>(bits.get(29));
        req.loop_start = looping ? static_cast<std::int32_t>(bits.get(32)) : -1;
        ext.giga = 0;
        if (ext.play_type == 2) ext.giga = static_cast<std::int32_t>(bits.get(32));
        if (looping) {
            ext.loop_start_stream_offset = ext.play_type == 1 || (ext.play_type == 2 && req.loop_start >= ext.giga)
                                               ? static_cast<std::int32_t>(bits.get(32))
                                               : 0;
        }
        ext.sample_data = start.at(bits.position() >> 3);
    }

    // `SetSeekData` 0x82bf2568.
    void set_seek_data(std::size_t index, const DataRef* table, std::int32_t sample) {
        RequestInternal& req = internal_[index];
        RequestExternal& ext = external_[index];
        if (table && sample > 0) {
            const seek::SeekPosition position = seek::parse(table->slice(), sample);
            req.decoder_skip = position.decoder_skip;
            req.stream_skip = position.stream_skip;
            ext.player_skip = position.player_skip;
            ext.seek_chunk_offset = position.chunk_offset;
            ext.seek_data = position.seek_data ? std::optional<DataRef>(table->at(*position.seek_data)) : std::nullopt;
            ext.seek_data_version = position.seek_data_version;
            ext.seek_chunk_is_new_feed = position.is_new_feed_chunk;
            req.player_skip_remaining = 0;
            ext.num_samples_fed = req.stream_skip;
        } else {
            req.decoder_skip = 0;
            ext.player_skip = 0;
            ext.seek_chunk_offset = 0;
            ext.seek_data = std::nullopt;
            ext.seek_chunk_is_new_feed = true;
            req.player_skip_remaining = 0;
            req.stream_skip = 0;
        }
    }

    std::optional<std::uint8_t> claim_feed_slot() {
        const std::uint8_t slot = next_feed_slot_to_fill_;
        if (feed_[slot].feed_state == 0) {
            next_feed_slot_to_fill_ = static_cast<std::uint8_t>((std::size_t{slot} + 1) % FEED_SLOTS);
            return slot;
        }
        return std::nullopt;
    }

    // `SubmitChunk` 0x82bf2218: feeds one chunk to the request's decoder; returns the chunk
    // after it.
    DataRef submit_chunk(const DataRef& chunk, std::size_t index, bool reset_decoder, bool seeking) {
        const auto data = chunk.slice();
        const std::uint32_t size = external_[index].format_version == 0 ? snd_player_detail::be32(data, 0)
                                                                         : snd_player_detail::be32(data, 0) & 0x00FF'FFFFu;
        const auto samples = static_cast<std::int32_t>(snd_player_detail::be32(data, 4));
        const auto slot = std::size_t{external_[index].feed_slot_latest};
        feed_[slot].request_index = static_cast<std::uint8_t>(index);
        feed_[slot].feed_state = 1;
        feed_[slot].chunk_samples_played = 0;
        const std::uint8_t feed_type = reset_decoder ? 0 : 1;
        const std::int32_t decoder_skip = seeking ? internal_[index].decoder_skip : 0;
        if (seeking) feed_[slot].chunk_samples_played = decoder_skip;
        std::optional<DataRef> seek_data;
        std::uint8_t seek_data_version = 0;
        if (seeking) {
            seek_data = external_[index].seek_data;
            seek_data_version = static_cast<std::uint8_t>(external_[index].seek_data_version);
        }
        std::uint8_t handle = 0;
        if (internal_[index].decoder) {
            handle = internal_[index].decoder->feed(chunk.at(8), samples, feed_type, decoder_skip, std::move(seek_data),
                                                    seek_data_version, static_cast<std::int32_t>(size - 8u));
        }
        feed_[slot].decoder_request_handle = handle;
        external_[index].num_samples_fed =
            static_cast<std::int32_t>(static_cast<std::uint32_t>(external_[index].num_samples_fed) + static_cast<std::uint32_t>(samples));
        return chunk.at(std::size_t{size});
    }

    // `GetNextChunk` 0x82bf2658: the next data chunk from the request's stream (`Stream::GetChunk`,
    // with the chunk's ticket) or its RAM data, skipping 'U' chunks, 'H' chunks once the header is
    // known and 'E' (which in RAM data leads back to the loop start). A skipped stream chunk is
    // released at once.
    std::optional<std::tuple<DataRef, std::uint32_t, std::optional<ChunkTicket>>> next_chunk(std::size_t index) {
        for (;;) {
            DataRef chunk;
            std::uint32_t size;
            std::optional<ChunkTicket> ticket;
            if (external_[index].stream) {
                auto got = external_[index].stream->get_chunk();
                if (!got) return std::nullopt;
                chunk = std::move(got->data);
                size = got->ticket.size();
                ticket = got->ticket;
            } else {
                if (!external_[index].next_chunk) return std::nullopt;
                chunk = *external_[index].next_chunk;
                const auto data = chunk.slice();
                if (data.empty()) return std::nullopt;
                const std::uint8_t kind = data[0];
                size = data.size() >= 4 ? (std::uint32_t{data[1]} << 16) | (std::uint32_t{data[2]} << 8) | std::uint32_t{data[3]} : 0;
                std::optional<DataRef> next =
                    kind == 'E' ? external_[index].loop_start_chunk : std::optional<DataRef>(chunk.at(std::size_t{size}));
                external_[index].next_chunk = std::move(next);
            }
            const auto bytes = chunk.slice();
            const std::optional<std::uint8_t> kind = bytes.empty() ? std::nullopt : std::optional<std::uint8_t>(bytes[0]);
            const bool skip = kind && (*kind == 'E' || *kind == 'U' || (*kind == 'H' && internal_[index].num_channels != 0));
            if (!skip) return std::make_tuple(std::move(chunk), size, ticket);
            if (ticket && external_[index].stream) {
                external_[index].stream->release_chunk(*ticket);
            } else if (size == 0 && kind != std::optional<std::uint8_t>('E')) {
                return std::nullopt;
            }
        }
    }

    // `StreamNextChunk` 0x82bfb150. While the request waits to start, a first stream request
    // that has gone free (its file could not be read) ends it.
    bool stream_next_chunk(std::size_t index, bool reset_decoder, bool seeking) {
        const RequestExternal& ext = external_[index];
        if (internal_[index].state == 1 && ext.request_id != 0 && ext.stream && !ext.stream->request_live(ext.request_id)) {
            internal_[index].num_samples = 0;
            return false;
        }
        auto next = next_chunk(index);
        if (!next) return false;
        auto& [chunk, size, ticket] = *next;
        const auto slot = claim_feed_slot();
        external_[index].num_bytes_fed =
            static_cast<std::int32_t>(static_cast<std::uint32_t>(external_[index].num_bytes_fed) + size);
        if (!slot) return false;
        external_[index].feed_slot_latest = *slot;
        feed_[*slot].chunk = ticket;
        submit_chunk(chunk, index, reset_decoder, seeking);
        return true;
    }

    // `Stream::QueueFile` of the loop: the request's path from its loop start stream offset.
    std::int32_t queue_loop(std::size_t index, ChunkParser parser) const {
        const RequestExternal& ext = external_[index];
        if (!ext.stream) return 0;
        const auto offset =
            snd_player_detail::as_i64(static_cast<double>(ext.loop_start_stream_offset) + ext.stream_file_offset);
        return ext.stream->queue_file(ext.path ? std::string_view(*ext.path) : std::string_view{},
                                      static_cast<std::uint64_t>(offset), parser);
    }

    // A stream chunk a feed slot let go: `ReleaseChunk`, and the request's fed bytes drop.
    void release_feed_chunk(std::size_t index, ChunkTicket ticket) {
        RequestExternal& ext = external_[index];
        ext.num_bytes_fed = static_cast<std::int32_t>(static_cast<std::uint32_t>(ext.num_bytes_fed) - ticket.size());
        if (ext.stream) ext.stream->release_chunk(ticket);
    }

    // The Rust `if let Some(decoder) = request.decoder.take() { decoder.release(pool) }`.
    static void release_decoder(RequestInternal& request, XmaContextPool& pool) {
        if (request.decoder) {
            request.decoder->release(pool);
            request.decoder = std::nullopt;
        }
    }

    // `StartRequest` 0x82bfb718: a version 1 stream played without a header reads it from its
    // first chunk (and queues its loop twice); then the decoder is created and the first chunk
    // fed.
    bool start_request(std::size_t index, XmaContextPool& pool) {
        if (external_[index].format_version == 1 && internal_[index].num_channels == 0) {
            auto first = next_chunk(index);
            if (!first) return false;
            auto& [chunk, unused_size, ticket] = *first;
            (void)unused_size;
            const DataRef header = chunk.at(4);
            unpack_header(index, &header);
            if (internal_[index].loop_start >= 0) {
                for (int i = 0; i < 2; ++i) queue_loop(index, ChunkParser::Format1);
            }
            if (external_[index].stream && ticket) external_[index].stream->release_chunk(*ticket);
        }
        // `DecoderRegistry::DecoderFactory` with `sDecoderGuidLut[codec]`.
        auto decoder = CodecDecoder::create(external_[index].codec, pool, internal_[index].num_channels,
                                            snd_player_detail::DECODER_SLOTS);
        if (!decoder) return false;
        internal_[index].decoder = std::move(decoder);
        const RequestInternal& req = internal_[index];
        const bool seeking = req.stream_skip != 0 || req.decoder_skip != 0 || external_[index].player_skip != 0;
        const std::uint8_t play_type = external_[index].play_type;
        if (play_type == 0 || play_type == 2) {
            const std::uint8_t slot = claim_feed_slot().value_or(0);
            external_[index].feed_slot_latest = slot;
            if (!external_[index].sample_data) return false;
            const DataRef data = *external_[index].sample_data;
            const DataRef first = data.at(static_cast<std::size_t>(external_[index].seek_chunk_offset));
            const bool reset = external_[index].seek_chunk_is_new_feed;
            DataRef next = submit_chunk(first, index, reset, seeking);
            external_[index].next_chunk = std::move(next);
            return true;
        }
        const bool reset = external_[index].seek_chunk_is_new_feed;
        if (stream_next_chunk(index, reset, seeking)) return true;
        release_decoder(internal_[index], pool);
        return false;
    }

    // `HandleLoopStart` 0x82bfb298: RAM data keeps the loop start chunk and feeds it; a stream
    // (or a play type 2 loop past the RAM data) feeds its next chunk.
    bool handle_loop_start(std::size_t index) {
        const std::uint8_t play_type = external_[index].play_type;
        if (play_type == 1 || (play_type != 0 && internal_[index].loop_start >= external_[index].giga))
            return stream_next_chunk(index, true, false);
        external_[index].loop_start_chunk = external_[index].next_chunk;
        const std::uint8_t slot = claim_feed_slot().value_or(0);
        external_[index].feed_slot_latest = slot;
        if (!external_[index].next_chunk) return false;
        const DataRef chunk = *external_[index].next_chunk;
        DataRef next = submit_chunk(chunk, index, true, false);
        external_[index].next_chunk = std::move(next);
        return true;
    }

    // `HandleSampleEnd` 0x82bfb440: completes an unlooped request; a looped one goes back to its
    // loop start. RAM data feeds the loop start chunk; a stream queues the loop once more (one
    // stays queued ahead) and feeds its next chunk; a play type 2 sample does the RAM part, then
    // queues its streamed part. Returns (ok, completed).
    std::pair<bool, bool> handle_sample_end(std::size_t index) {
        const std::int32_t loop_start = internal_[index].loop_start;
        if (loop_start < 0) return {true, true};
        const std::uint8_t play_type = external_[index].play_type;
        if (play_type == 1) {
            const RequestExternal& ext = external_[index];
            if (!(ext.format_version == 1 && !ext.path)) {
                const ChunkParser parser = ext.format_version == 0 ? ChunkParser::Format0 : ChunkParser::Format1;
                queue_loop(index, parser);
            }
            external_[index].num_samples_fed = loop_start;
            return {stream_next_chunk(index, true, false), false};
        }
        external_[index].num_samples_fed = loop_start;
        if (play_type == 0) return {feed_loop_start(index), false};
        const std::int32_t giga = external_[index].giga;
        if (loop_start < giga) feed_loop_start(index);
        if (giga < internal_[index].num_samples) {
            queue_loop(index, ChunkParser::Format0);
            if (loop_start >= giga && !stream_next_chunk(index, true, false)) return {false, false};
        }
        return {true, false};
    }

    // The RAM loop: the loop start chunk (the sample's first for a loop at 0), fed with a decoder
    // reset.
    bool feed_loop_start(std::size_t index) {
        if (internal_[index].loop_start == 0) external_[index].loop_start_chunk = external_[index].sample_data;
        const std::uint8_t slot = claim_feed_slot().value_or(0);
        external_[index].feed_slot_latest = slot;
        if (!external_[index].loop_start_chunk) return false;
        const DataRef chunk = *external_[index].loop_start_chunk;
        DataRef next = submit_chunk(chunk, index, true, false);
        external_[index].next_chunk = std::move(next);
        return true;
    }

    // `FeedCleanup` 0x82bfafc0: frees consumed feed slots the decoder no longer holds and
    // releases their stream chunks.
    void feed_cleanup() {
        for (std::size_t slot = 0; slot < FEED_SLOTS; ++slot) {
            const FeedDesc feed = feed_[slot];
            if (feed.feed_state == 2) {
                const auto request = std::size_t{feed.request_index};
                const std::int32_t remaining =
                    internal_[request].decoder ? internal_[request].decoder->samples_remaining(feed.decoder_request_handle) : 0;
                if (remaining == 0) {
                    feed_[slot].feed_state = 0;
                    if (feed_[slot].chunk) {
                        const ChunkTicket ticket = *feed_[slot].chunk;
                        feed_[slot].chunk = std::nullopt;
                        release_feed_chunk(request, ticket);
                    }
                }
            }
        }
    }

    // `RemoveRequest` 0x82bfb978: also releases the request's stream chunks, its stream
    // (`ReleaseStream`) and its path.
    void remove_request(std::size_t index, VoiceCore& voice, XmaContextPool& pool) {
        release_decoder(internal_[index], pool);
        for (std::size_t slot = 0; slot < FEED_SLOTS; ++slot) {
            if (std::size_t{feed_[slot].request_index} == index) {
                feed_[slot].feed_state = 0;
                if (feed_[slot].chunk) {
                    const ChunkTicket ticket = *feed_[slot].chunk;
                    feed_[slot].chunk = std::nullopt;
                    release_feed_chunk(index, ticket);
                }
            }
        }
        if (external_[index].stream) {
            StreamHandle stream = std::move(*external_[index].stream);
            external_[index].stream = std::nullopt;
            std::move(stream).release();
        }
        external_[index].path = std::nullopt;
        internal_[index].state = 0;
        if (external_[index].expel_mode == 1) expel_after_decay(voice);
    }

    // `RequestCleanup` 0x82bff038.
    void request_cleanup(VoiceCore& voice, XmaContextPool& pool) {
        while (internal_[std::size_t{next_request_to_free_}].state == 4) {
            const auto index = std::size_t{next_request_to_free_};
            remove_request(index, voice, pool);
            next_request_to_free_ = static_cast<std::uint8_t>((next_request_to_free_ + 1) % max_requests_);
        }
    }

    // `RemoveAllRequests` 0x82bff468: also arms a 16-sample declick.
    void remove_all_requests(VoiceCore& voice, XmaContextPool& pool) {
        for (std::size_t index = 0; index < std::size_t{max_requests_}; ++index) {
            if (internal_[index].state != 0) remove_request(index, voice, pool);
        }
        current_request_ = 0;
        next_free_request_ = 0;
        next_request_to_free_ = 0;
        current_request_samples_played_ = 0;
        current_request_num_samples_ = 0;
        next_feed_slot_to_fill_ = 0;
        next_feed_slot_to_free_ = 0;
        num_declick_samples_ = 16;
    }

    // `AdvanceCurrentRequest` 0x82bf2930.
    void advance_current_request() {
        current_request_ = static_cast<std::uint8_t>((current_request_ + 1) % max_requests_);
        current_request_samples_played_ = 0;
        current_request_num_samples_ = 0;
        const RequestInternal& req = internal_[std::size_t{current_request_}];
        if (snd_player_detail::active(req.state)) {
            current_request_samples_played_ = 0;
            current_request_handle_ = req.request_handle;
            current_request_sample_rate_ = req.sample_rate;
            current_request_num_samples_ = req.num_samples;
        }
    }

    // `Declick` 0x82bf2798: ramps the last output values to zero.
    BufferStatus declick_output(Mixer& mixer) {
        const std::uint32_t total = num_declick_samples_;
        const std::uint32_t count = std::min<std::uint32_t>(num_declick_samples_, samples_requested_);
        const float step_scale = 1.0f / static_cast<float>(total);
        for (std::size_t channel = 0; channel < std::size_t{base.output_channels}; ++channel) {
            float value = channel < declick_.size() ? declick_[channel] : 0.f;
            const float step = value * step_scale;
            const auto out = mixer.scratch(channel);
            for (std::size_t i = 0; i < std::min<std::size_t>(count, out.size()); ++i) {
                value -= step;
                out[i] = value;
            }
            if (channel < declick_.size()) declick_[channel] = value;
        }
        num_declick_samples_ = static_cast<std::uint8_t>(num_declick_samples_ - static_cast<std::uint8_t>(count));
        mixer.swap();
        mixer.src_num_channels = base.output_channels;
        mixer.src_sample_rate = previous_sample_rate_;
        mixer.src_num_samples = static_cast<std::int32_t>(count);
        if (num_declick_samples_ == 0) dc_offsets_gathered_ = false;
        return BufferStatus::Available;
    }

    // `GenericPlayer::WaitForStartTime` 0x82bec5d0: nullopt while the start is a frame or more
    // away, else the source samples of silence before it.
    static std::optional<std::uint32_t> wait_for_start_time(const Mixer& mixer, double start_time) {
        const double ahead = start_time - mixer.mix_time;
        if (ahead > 0.0) {
            const auto samples = static_cast<float>(static_cast<double>(mixer.params_sample_rate) * ahead);
            if (samples >= 256.0f) return std::nullopt;
            return static_cast<std::uint32_t>(snd_player_detail::as_i64(mixer.total_pitch * samples));
        }
        return 0u;
    }

    // The end of `Process` (`abort_48`): reports the current format, keeps the last values
    // for a declick, and decides the buffer status.
    BufferStatus finish(Mixer& mixer, std::int32_t produced, std::int32_t skipped) {
        mixer.src_num_channels = base.output_channels;
        mixer.src_sample_rate = previous_sample_rate_;
        if (produced != 0) {
            const auto channels = std::size_t{std::min(mixer.src_num_channels, max_channels_)};
            for (std::size_t channel = 0; channel < channels; ++channel)
                declick_[channel] = mixer.current(channel)[static_cast<std::size_t>(produced) - 1];
            dc_offsets_gathered_ = true;
            return BufferStatus::Available;
        }
        if (skipped != 0 || samples_requested_ == 0) {
            mixer.src_num_samples = 0;
            return BufferStatus::Available;
        }
        return BufferStatus::Unavailable;
    }

public:
    // `SndPlayer1::PreProcess` 0x82bf2920.
    std::int32_t pre_process(Mixer& /*mixer*/, bool /*discontinuity*/, std::int32_t requested) override {
        samples_requested_ = static_cast<std::uint16_t>(requested);
        return 0;
    }

    // `SndPlayer1::Process` 0x82bfba90.
    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool /*discontinuity*/) override {
        Mixer& mixer = services.mixer;
        if (num_declick_samples_ != 0 && dc_offsets_gathered_) return declick_output(mixer);
        auto index = std::size_t{current_request_};
        if (!snd_player_detail::active(internal_[index].state)) return finish(mixer, 0, 0);
        while (internal_[index].num_samples == 0) {
            internal_[index].state = 4;
            advance_current_request();
            index = std::size_t{current_request_};
            if (!snd_player_detail::active(internal_[index].state)) return finish(mixer, 0, 0);
        }
        const std::uint8_t state = internal_[index].state;
        if (state != 2 && state != 3) return finish(mixer, 0, 0);
        {
            const RequestInternal& req = internal_[index];
            if (req.sample_rate != previous_sample_rate_ || req.num_channels != base.output_channels) {
                mixer.src_num_samples = 0;
                mixer.src_num_channels = req.num_channels;
                mixer.src_sample_rate = req.sample_rate;
                previous_sample_rate_ = req.sample_rate;
                base.output_channels = req.num_channels;
                return BufferStatus::Available;
            }
        }
        if (feed_[std::size_t{next_feed_slot_to_free_}].feed_state == 0) {
            while (next_feed_slot_to_free_ != next_feed_slot_to_fill_) {
                next_feed_slot_to_free_ = static_cast<std::uint8_t>((std::size_t{next_feed_slot_to_free_} + 1) % FEED_SLOTS);
                if (feed_[std::size_t{next_feed_slot_to_free_}].feed_state != 0) break;
            }
        }
        if (feed_[std::size_t{next_feed_slot_to_free_}].feed_state != 1) return finish(mixer, 0, 0);
        if (internal_[index].start_time != 0.0) {
            const auto wait = wait_for_start_time(mixer, internal_[index].start_time);
            if (!wait) {
                current_request_samples_played_ = 0;
                return finish(mixer, 0, 0);
            }
            if (*wait != 0) {
                const auto silence = static_cast<std::size_t>(std::min<std::uint32_t>(*wait, samples_requested_));
                for (std::size_t channel = 0; channel < std::size_t{internal_[index].num_channels}; ++channel) {
                    const auto out = mixer.scratch(channel);
                    std::fill_n(out.begin(), silence, 0.f);
                }
                mixer.swap();
                mixer.src_num_samples = static_cast<std::int32_t>(silence);
                mixer.src_num_channels = internal_[index].num_channels;
                mixer.src_sample_rate = internal_[index].sample_rate;
                current_request_samples_played_ = 0;
                return BufferStatus::Available;
            }
            internal_[index].start_time = 0.0;
        }

        // `mpLoadedDecoder`: the current request's decoder, which also answers for the next feed
        // slot below.
        std::optional<std::size_t> loaded = index;
        const auto feed_slot = std::size_t{next_feed_slot_to_free_};
        const std::uint8_t decoder_handle = feed_[feed_slot].decoder_request_handle;
        const auto channels = std::size_t{internal_[index].num_channels};
        const std::int32_t remaining =
            internal_[index].decoder ? internal_[index].decoder->samples_remaining(decoder_handle) : 0;
        std::int32_t skip = std::min(internal_[index].player_skip_remaining, remaining);
        const std::int32_t count = std::min(std::int32_t{samples_requested_}, remaining - skip);
        std::int32_t skipped = 0;
        std::int32_t produced;
        {
            std::vector<std::span<float>> outputs;
            outputs.reserve(channels);
            for (std::size_t channel = 0; channel < channels && channel < BUFFER_CHANNELS; ++channel)
                outputs.push_back(mixer.scratch(channel));
            if (internal_[index].decoder) {
                CodecDecoder& decoder = *internal_[index].decoder;
                while (skip != 0) {
                    const std::int32_t n = std::min(skip, 256);
                    skip -= n;
                    skipped += decoder.decode(outputs, n);
                }
                produced = decoder.decode(outputs, count);
            } else {
                produced = 0;
            }
        }
        mixer.src_num_samples = produced;
        mixer.swap();
        mixer.src_num_channels = internal_[index].num_channels;
        mixer.src_sample_rate = internal_[index].sample_rate;
        current_request_handle_ = internal_[index].request_handle;
        if (current_request_samples_played_ == 0)
            current_request_samples_played_ = internal_[index].stream_skip + internal_[index].decoder_skip;
        const std::int32_t left_in_feed = remaining - produced - skipped;
        current_request_samples_played_ += produced + skipped;
        current_request_sample_rate_ = internal_[index].sample_rate;
        current_request_num_samples_ = internal_[index].num_samples;
        feed_[feed_slot].chunk_samples_played += produced + skipped;
        if (current_request_samples_played_ == internal_[index].num_samples) {
            const std::int32_t loop_start = internal_[index].loop_start;
            if (loop_start >= 0) {
                current_request_samples_played_ = loop_start;
            } else {
                internal_[index].state = 4;
                loaded = std::nullopt;
                advance_current_request();
                const auto next = std::size_t{current_request_};
                if (snd_player_detail::active(internal_[next].state) && internal_[next].decoder) loaded = next;
            }
        }
        if (left_in_feed == 0) {
            for (;;) {
                const auto slot = std::size_t{next_feed_slot_to_free_};
                if (feed_[slot].feed_state != 1) break;
                feed_[slot].feed_state = 2;
                next_feed_slot_to_free_ = static_cast<std::uint8_t>((slot + 1) % FEED_SLOTS);
                const auto next = std::size_t{next_feed_slot_to_free_};
                std::int32_t next_remaining = 0;
                if (loaded && internal_[*loaded].decoder) {
                    if (feed_[next].feed_state == 1)
                        next_remaining = internal_[*loaded].decoder->samples_remaining(feed_[next].decoder_request_handle);
                }
                if (next_remaining != 0) break;
            }
        }
        return finish(mixer, produced, skipped);
    }

    // `RwacTimerClient` 0x82bff0e0.
    void timer(VoiceCore& voice, Services& services) override {
        if (voice.state == VoiceState::Expelled) return;
        feed_cleanup();
        request_cleanup(voice, services.xma_contexts);
        const auto current = std::size_t{current_request_};
        if (!snd_player_detail::active(internal_[current].state)) {
            if (num_unexecuted_play_handlers_ == 0) current_request_handle_ = request_handle_counter_;
            base.attributes[0] = static_cast<double>(current_request_handle_);
            base.attributes[1] = 0.0;
            base.attributes[2] = 0.0;
            return;
        }
        base.attributes[0] = static_cast<double>(current_request_handle_);
        const auto rate = static_cast<double>(current_request_sample_rate_);
        base.attributes[2] = static_cast<double>(current_request_num_samples_) / rate;
        base.attributes[1] = static_cast<double>(current_request_samples_played_) / rate;
        const auto max = std::size_t{max_requests_};
        std::size_t index = current;
        if (internal_[index].num_samples == 0) {
            for (;;) {
                index = (index + 1) % max;
                if (index == current || !snd_player_detail::active(internal_[index].state)) return;
                if (internal_[index].num_samples != 0) break;
            }
        }
        for (;;) {
            if (!snd_player_detail::active(internal_[index].state)) return;
            if (feed_[std::size_t{next_feed_slot_to_fill_}].feed_state != 0) return;
            if (internal_[index].state == 1) {
                if (!start_request(index, services.xma_contexts)) return;
                internal_[index].state = 2;
                if (external_[index].codec == 3 && internal_[index].start_time == 0.0 && index == std::size_t{current_request_})
                    internal_[index].start_time = services.system_time + snd_player_detail::XMA_START_DELAY;
            }
            bool advance = true;
            if (internal_[index].state == 2 && feed_[std::size_t{next_feed_slot_to_fill_}].feed_state == 0) {
                const std::int32_t fed = external_[index].num_samples_fed;
                if (fed == internal_[index].loop_start) {
                    if (!handle_loop_start(index)) return;
                    advance = false;
                } else if (fed == internal_[index].num_samples) {
                    const auto [ok, completed] = handle_sample_end(index);
                    if (!ok) return;
                    if (completed)
                        internal_[index].state = 3;
                    else
                        advance = false;
                } else {
                    if (!stream_next_chunk(index, false, false)) return;
                    advance = false;
                }
            }
            if (advance) {
                index = (index + 1) % max;
                if (index == std::size_t{current_request_}) return;
            }
        }
    }

    // `ReleaseEvent` 0x82c00ac8.
    void release(VoiceCore& voice, Services& services) override { remove_all_requests(voice, services.xma_contexts); }
};

} // namespace skate3::viewer::audio::rwac
