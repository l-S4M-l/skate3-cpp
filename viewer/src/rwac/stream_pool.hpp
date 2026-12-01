// `rw::audio::core::StreamPool` (`CreateInstance` 0x82be9190, `GetInstance` 0x82be3240,
// `AcquireStream` 0x82be3288, `ReleaseStream` 0x82be3570, `Release` 0x82bea900) and the
// `rw::core::filesys::Stream` each pool stream owns, as `SndPlayer1` uses them for streamed
// samples. A stream reads its `QueueFile` requests in order on its own thread, cutting each file
// into chunks with the request's parser and keeping at most the pool's `bufferBytes` of chunks the
// player has not released; `GetChunk` hands out the loaded chunks in order and nothing while the
// next one is still loading. The read thread stands in for the 360's asynchronous reads, so when
// a chunk becomes ready differs from the console. Stealing a stream from a lower priority
// (`StreamLostCallback`) is not ported: every pool the port creates has one user at a time.
//
// C++ port of skate2-audio `rwac/stream_pool.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). Rust Arc / Mutex / Condvar are std::shared_ptr /
// std::mutex / std::condition_variable; `Option<Arc<T>>` results are a shared_ptr that is null for None.
// The Rust-private items are in `rwac::stream_pool_detail`. `GameStreamFiles` reads BIG archives through the
// C++ port's own `skate3::assets::BigArchive` (the Rust uses skate2_formats' `MountedBig`).
#pragma once

#include "skate3/io/long_path.hpp"
#include "decoder.hpp"

#include "skate3/assets/big_archive.hpp"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// The host's files (`rw::core::filesys` and `xcore::FileLoader`): game paths, with `|` between a
// `.big` archive and an entry in it. Implementations are called from several threads (Rust `Send + Sync`).
class StreamFiles {
public:
    virtual ~StreamFiles() = default;
    // The file's size, nullopt when it does not exist.
    virtual std::optional<std::uint64_t> size(std::string_view path) const = 0;
    // Fills `buf` from `offset`; false when the file is shorter or cannot be read.
    virtual bool read_at(std::string_view path, std::uint64_t offset, std::span<std::uint8_t> buf) const = 0;
};

// The parser `QueueFile` cuts a request's file with.
enum class ChunkParser {
    // `SndPlayer1::Format0ChunkParser` 0x82bf2140: a big-endian size word whose top bit marks
    // the last chunk; the parser clears that bit in the buffer.
    Format0,
    // `SndPlayer1::Format1ChunkParser` 0x82bf21c8: a kind byte and a 24-bit size; an 'E' chunk is
    // the last.
    Format1,
};

namespace stream_pool_detail {
class FileStream;
} // namespace stream_pool_detail

// The buffer space a handed-out chunk holds until `ReleaseChunk`.
class ChunkTicket {
    friend class stream_pool_detail::FileStream;
    std::uint32_t size_;
    std::uint32_t generation_;
    ChunkTicket(std::uint32_t size, std::uint32_t generation) : size_(size), generation_(generation) {}

public:
    // `ChunkInfo` +4: the chunk's size.
    [[nodiscard]] std::uint32_t size() const { return size_; }
};

// A `ChunkInfo` `GetChunk` handed out: the chunk's bytes (`+8`) and its ticket.
struct StreamChunk {
    DataRef data;
    ChunkTicket ticket;
};

namespace stream_pool_detail {

// `Stream::ParseReturnValue`.
struct Parse {
    enum class Kind { NeedMore, Chunk, Last };
    Kind kind;
    std::uint32_t size;
};

// The chunk at the start of `data`, of which `available` bytes are loaded.
inline Parse parse(ChunkParser parser, const std::array<std::uint8_t, 8>& data, std::uint64_t available) {
    switch (parser) {
    case ChunkParser::Format0: {
        if (available < 8) return {Parse::Kind::NeedMore, 0};
        const std::uint32_t word = (std::uint32_t{data[0]} << 24) | (std::uint32_t{data[1]} << 16) |
                                   (std::uint32_t{data[2]} << 8) | std::uint32_t{data[3]};
        const std::uint32_t size = word & 0x7FFF'FFFFu;
        if (std::uint64_t{size} > available) return {Parse::Kind::NeedMore, 0};
        if (word >> 31 == 1) return {Parse::Kind::Last, size};
        return {Parse::Kind::Chunk, size};
    }
    case ChunkParser::Format1: {
        if (available <= 4) return {Parse::Kind::NeedMore, 0};
        const std::uint32_t size = (std::uint32_t{data[1]} << 16) | (std::uint32_t{data[2]} << 8) | std::uint32_t{data[3]};
        if (available < std::uint64_t{size}) return {Parse::Kind::NeedMore, 0};
        if (data[0] == 'E') return {Parse::Kind::Last, size};
        return {Parse::Kind::Chunk, size};
    }
    }
    return {Parse::Kind::NeedMore, 0};
}

// One `QueueFile` request.
struct FileRequest {
    std::int32_t id;
    std::string path;
    std::uint64_t offset;
    ChunkParser parser;
};

// A chunk loaded and not yet handed out.
struct LoadedChunk {
    std::int32_t request;
    DataRef data;
    std::uint32_t size;
};

struct StreamState {
    // Requests not read to their end, oldest first.
    std::deque<FileRequest> requests;
    std::deque<LoadedChunk> loaded;
    // Bytes of chunks loaded and not released.
    std::uint64_t held{0};
    // Bumped by `Kill`, so reads and tickets from before it are dropped.
    std::uint32_t generation{0};
    std::int32_t last_id{0};
    bool closed{false};
};

// One chunk of `path` at `offset`: its bytes, size and whether it ends the request. nullopt when
// the file ends before a whole chunk (or an empty one that cannot advance).
inline std::optional<std::tuple<std::vector<std::uint8_t>, std::uint32_t, bool>> read_chunk(
    const StreamFiles& files, std::string_view path, std::uint64_t offset, ChunkParser parser) {
    const auto file_size = files.size(path);
    if (!file_size || *file_size < offset) return std::nullopt;
    const std::uint64_t available = *file_size - offset;
    std::array<std::uint8_t, 8> header{};
    const auto head = static_cast<std::size_t>(std::min<std::uint64_t>(available, 8));
    if (!files.read_at(path, offset, std::span<std::uint8_t>(header.data(), head))) return std::nullopt;
    const Parse parsed = parse(parser, header, available);
    if (parsed.kind == Parse::Kind::NeedMore) return std::nullopt;
    const std::uint32_t size = parsed.size;
    const bool last = parsed.kind == Parse::Kind::Last;
    if (size == 0 && !last) return std::nullopt;
    std::vector<std::uint8_t> bytes(size, 0);
    if (!files.read_at(path, offset, bytes)) return std::nullopt;
    if (parser == ChunkParser::Format0 && last && !bytes.empty()) bytes.front() &= 0x7F;
    return std::make_tuple(std::move(bytes), size, last);
}

// `rw::core::filesys::Stream`.
class FileStream {
public:
    std::mutex mutex;
    StreamState state;
    std::condition_variable changed;
    std::uint64_t buffer_bytes;
    std::shared_ptr<const StreamFiles> files;

    FileStream(std::uint64_t buffer, std::shared_ptr<const StreamFiles> host_files)
        : buffer_bytes(buffer), files(std::move(host_files)) {}

    std::int32_t queue_file(std::string_view path, std::uint64_t offset, ChunkParser parser) {
        std::lock_guard lock(mutex);
        state.last_id = state.last_id == std::numeric_limits<std::int32_t>::max() ? 1 : state.last_id + 1;
        const std::int32_t id = state.last_id;
        state.requests.push_back(FileRequest{id, std::string(path), offset, parser});
        changed.notify_all();
        return id;
    }

    std::optional<StreamChunk> get_chunk() {
        std::lock_guard lock(mutex);
        if (state.loaded.empty()) return std::nullopt;
        LoadedChunk chunk = std::move(state.loaded.front());
        state.loaded.pop_front();
        return StreamChunk{std::move(chunk.data), ChunkTicket(chunk.size, state.generation)};
    }

    void release_chunk(ChunkTicket ticket) {
        std::lock_guard lock(mutex);
        if (ticket.generation_ == state.generation) {
            state.held = state.held >= std::uint64_t{ticket.size_} ? state.held - std::uint64_t{ticket.size_} : 0;
            changed.notify_all();
        }
    }

    // `GetRequestState(id) != REQUESTSTATE_FREE`: the request is still reading or has chunks
    // waiting. A file that cannot be read frees its request.
    bool request_live(std::int32_t id) {
        std::lock_guard lock(mutex);
        return std::any_of(state.requests.begin(), state.requests.end(), [&](const FileRequest& r) { return r.id == id; }) ||
               std::any_of(state.loaded.begin(), state.loaded.end(), [&](const LoadedChunk& c) { return c.request == id; });
    }

    // `GetRequestState(id) == REQUESTSTATE_COMPLETED || GetState() == STATE_STOPPED`: the request
    // was read to its end, or the stream stopped reading because its buffer is full.
    bool request_buffered(std::int32_t id) {
        std::lock_guard lock(mutex);
        return !std::any_of(state.requests.begin(), state.requests.end(), [&](const FileRequest& r) { return r.id == id; }) ||
               (state.held >= buffer_bytes && !state.requests.empty());
    }

    // `Stream::Kill`: drops every request and chunk.
    void kill() {
        std::lock_guard lock(mutex);
        state.requests.clear();
        state.loaded.clear();
        state.held = 0;
        state.generation = state.generation + 1u;
        changed.notify_all();
    }

    // The read thread: the next chunk of the oldest request while the buffer has room.
    void run() {
        for (;;) {
            std::int32_t id;
            std::string path;
            std::uint64_t offset;
            ChunkParser parser;
            std::uint32_t generation;
            {
                std::unique_lock lock(mutex);
                for (;;) {
                    if (state.closed) return;
                    if (state.held < buffer_bytes && !state.requests.empty()) {
                        const FileRequest& request = state.requests.front();
                        id = request.id;
                        path = request.path;
                        offset = request.offset;
                        parser = request.parser;
                        generation = state.generation;
                        break;
                    }
                    changed.wait(lock);
                }
            }
            auto read = read_chunk(*files, path, offset, parser);
            std::lock_guard lock(mutex);
            if (state.generation != generation || state.requests.empty() || state.requests.front().id != id) continue;
            if (!read) {
                state.requests.pop_front();
            } else {
                auto& [bytes, size, last] = *read;
                if (last)
                    state.requests.pop_front();
                else
                    state.requests.front().offset += std::uint64_t{size};
                state.held += std::uint64_t{size};
                state.loaded.push_back(LoadedChunk{
                    id, DataRef{std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes)), 0}, size});
            }
        }
    }
};

// One stream of a pool and its read thread, which ends when the pool goes.
struct PoolStream {
    // The `AcquireStream` context: the `SndPlayer1` that holds the stream.
    std::uint64_t context{0};
    std::int16_t ref_count{0};
    bool in_use{false};
    std::shared_ptr<FileStream> file;

    // The Rust names the thread "rwac stream <guid FourCC>"; std::thread has no portable name.
    PoolStream(std::uint32_t /*guid*/, std::shared_ptr<const StreamFiles> files, std::uint64_t buffer_bytes)
        : file(std::make_shared<FileStream>(buffer_bytes, std::move(files))) {
        std::shared_ptr<FileStream> reader = file;
        try {
            std::thread([reader] { reader->run(); }).detach();
        } catch (const std::system_error&) {
            std::lock_guard lock(file->mutex);
            file->state.closed = true;
        }
    }
    PoolStream(PoolStream&&) noexcept = default;
    PoolStream& operator=(PoolStream&&) noexcept = default;
    PoolStream(const PoolStream&) = delete;
    PoolStream& operator=(const PoolStream&) = delete;

    ~PoolStream() {
        if (!file) return;
        {
            std::lock_guard lock(file->mutex);
            file->state.closed = true;
        }
        file->changed.notify_all();
    }
};

} // namespace stream_pool_detail

class StreamPool;

// A stream `AcquireStream` handed out (the `SndPlayer1` request's +0x24 and its
// `rw::core::filesys::Stream` +0x28). Move-only, like the Rust value.
class StreamHandle {
    friend class StreamPool;
    std::shared_ptr<StreamPool> pool_;
    std::size_t index_;
    std::shared_ptr<stream_pool_detail::FileStream> file_;

    StreamHandle(std::shared_ptr<StreamPool> pool, std::size_t index, std::shared_ptr<stream_pool_detail::FileStream> file)
        : pool_(std::move(pool)), index_(index), file_(std::move(file)) {}

public:
    StreamHandle(StreamHandle&&) noexcept = default;
    StreamHandle& operator=(StreamHandle&&) noexcept = default;
    StreamHandle(const StreamHandle&) = delete;
    StreamHandle& operator=(const StreamHandle&) = delete;

    // `Stream::QueueFile`: reads `path` from `offset` with `parser`; returns the request id.
    std::int32_t queue_file(std::string_view path, std::uint64_t offset, ChunkParser parser) const {
        return file_->queue_file(path, offset, parser);
    }

    // `Stream::GetChunk`: the next loaded chunk, nullopt while it is loading or nothing is left.
    [[nodiscard]] std::optional<StreamChunk> get_chunk() const { return file_->get_chunk(); }

    // `Stream::ReleaseChunk`.
    void release_chunk(ChunkTicket ticket) const { file_->release_chunk(ticket); }

    // `Stream::GetRequestState(id) != REQUESTSTATE_FREE`.
    [[nodiscard]] bool request_live(std::int32_t id) const { return file_->request_live(id); }

    // `GetRequestState(id) == REQUESTSTATE_COMPLETED || GetState() == STATE_STOPPED`.
    [[nodiscard]] bool request_buffered(std::int32_t id) const { return file_->request_buffered(id); }

    // `StreamPool::ReleaseStream` 0x82be3570: the last reference kills the stream and frees it. The Rust
    // consumes the handle; drop it after this call.
    void release() &&;
};

// `rw::audio::core::StreamPool` (the Rust shares it as `Arc<Mutex<StreamPool>>`; `mutex` is that Mutex).
class StreamPool {
    friend class StreamHandle;
    friend class StreamPools;

    mutable std::mutex mutex_;
    std::uint32_t guid_;
    // +0x31: set by `Release`; no stream is handed out after it.
    bool released_{false};
    std::vector<stream_pool_detail::PoolStream> streams_;

public:
    StreamPool(std::uint32_t guid, std::vector<stream_pool_detail::PoolStream> streams)
        : guid_(guid), streams_(std::move(streams)) {}

    // `AcquireStream` 0x82be3288: the stream this context already holds (one more reference),
    // else the first free one; nullopt when every stream is held by another context.
    static std::optional<StreamHandle> acquire(const std::shared_ptr<StreamPool>& pool, std::uint64_t context) {
        std::lock_guard lock(pool->mutex_);
        if (pool->released_) return std::nullopt;
        auto& streams = pool->streams_;
        auto found = std::find_if(streams.begin(), streams.end(), [&](const stream_pool_detail::PoolStream& stream) {
            return stream.in_use && stream.context != 0 && stream.context == context;
        });
        if (found == streams.end()) {
            found = std::find_if(streams.begin(), streams.end(),
                                 [](const stream_pool_detail::PoolStream& stream) { return !stream.in_use; });
            if (found == streams.end()) return std::nullopt;
            found->context = context;
            found->in_use = true;
        }
        const auto index = static_cast<std::size_t>(found - streams.begin());
        auto& stream = streams[index];
        stream.ref_count = static_cast<std::int16_t>(static_cast<std::uint16_t>(stream.ref_count) + 1u);
        return StreamHandle(pool, index, stream.file);
    }
};

inline void StreamHandle::release() && {
    std::lock_guard lock(pool_->mutex_);
    auto& stream = pool_->streams_[index_];
    stream.ref_count = static_cast<std::int16_t>(static_cast<std::uint16_t>(stream.ref_count) - 1u);
    if (stream.ref_count == 0) {
        file_->kill();
        stream.in_use = false;
    }
}

// The pools `StreamPool::GetInstance` finds, and the host's files they read.
class StreamPools {
    std::shared_ptr<const StreamFiles> files_;
    // Newest first.
    std::vector<std::shared_ptr<StreamPool>> pools_;

public:
    StreamPools() = default;

    void set_files(std::shared_ptr<const StreamFiles> files) { files_ = std::move(files); }

    // The host's files, for `xcore::FileLoader::SyncLoad` (null for None).
    [[nodiscard]] std::shared_ptr<const StreamFiles> files() const { return files_; }

    // `StreamPool::CreateInstance` 0x82be9190: `num_streams` streams buffering `buffer_bytes`
    // each. Null without the host's files.
    std::shared_ptr<StreamPool> create(std::uint32_t guid, std::size_t num_streams, std::uint64_t buffer_bytes) {
        if (!files_) return nullptr;
        std::vector<stream_pool_detail::PoolStream> streams;
        streams.reserve(num_streams);
        for (std::size_t i = 0; i < num_streams; ++i) streams.emplace_back(guid, files_, buffer_bytes);
        auto pool = std::make_shared<StreamPool>(guid, std::move(streams));
        pools_.insert(pools_.begin(), pool);
        return pool;
    }

    // `StreamPool::Release` 0x82bea900: no longer found or handed out; it goes once the streams
    // held from it are released.
    void release(const std::shared_ptr<StreamPool>& pool) {
        {
            std::lock_guard lock(pool->mutex_);
            pool->released_ = true;
        }
        std::erase_if(pools_, [&](const std::shared_ptr<StreamPool>& other) { return other == pool; });
    }

    // `StreamPool::GetInstance` 0x82be3240 (null for None).
    [[nodiscard]] std::shared_ptr<StreamPool> instance(std::uint32_t guid) const {
        for (const auto& pool : pools_) {
            std::lock_guard lock(pool->mutex_);
            if (pool->guid_ == guid) return pool;
        }
        return nullptr;
    }
};

// PC port: the prefix of a path in a linked Skate 3 data folder.
inline constexpr std::string_view SKATE3_FILES = "skate3:";

namespace stream_pool_detail {

// An archive `GameStreamFiles` opened: its table and its data file.
struct OpenArchive {
    std::mutex file_mutex;
    skate3::io::ifstream file;
    skate3::assets::BigArchive table;
    // PC port (Skate 3 data): entries the archive stores compressed, decompressed once on first read. The Rust
    // reads every `<archive>|<entry>` raw ("streamed entries are stored raw").
    std::vector<std::pair<std::uint32_t, std::shared_ptr<const std::vector<std::uint8_t>>>> unpacked;

    explicit OpenArchive(const std::filesystem::path& path) : file(path, std::ios::binary), table(path) {}
};

inline std::string normalize_key(std::string_view path) {
    std::string key(path);
    for (char& c : key) {
        if (c == '\\') c = '/';
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return key;
}

} // namespace stream_pool_detail

// `StreamFiles` over a game directory. An `<archive>|<entry>` path reads the entry in place
// through the archive's own table (streamed entries are stored raw).
class GameStreamFiles final : public StreamFiles {
    std::filesystem::path root_;
    // PC port: a linked Skate 3 data folder, whose files are named under `SKATE3_FILES`.
    mutable std::mutex skate3_mutex_;
    std::optional<std::filesystem::path> skate3_root_;
    mutable std::mutex archives_mutex_;
    mutable std::vector<std::pair<std::string, std::shared_ptr<stream_pool_detail::OpenArchive>>> archives_;

    // Host path of a game path. The Rust `host_path::on_disk` also matches names ignoring case on file systems
    // that keep case apart (Linux); this port runs on Windows, which ignores case itself.
    std::filesystem::path local(std::string_view path) const {
        std::lock_guard lock(skate3_mutex_);
        const std::filesystem::path* root = &root_;
        std::string_view rest = path;
        if (path.starts_with(SKATE3_FILES) && skate3_root_) {
            root = &*skate3_root_;
            rest = path.substr(SKATE3_FILES.size());
        }
        std::string relative(rest);
        std::replace(relative.begin(), relative.end(), '\\', '/');
        return *root / std::filesystem::path(relative);
    }

    std::shared_ptr<stream_pool_detail::OpenArchive> archive(std::string_view path) const {
        const std::string key = stream_pool_detail::normalize_key(path);
        std::lock_guard lock(archives_mutex_);
        for (const auto& [name, open] : archives_)
            if (name == key) return open;
        std::shared_ptr<stream_pool_detail::OpenArchive> open;
        try {
            open = std::make_shared<stream_pool_detail::OpenArchive>(local(path));
            if (!open->file) open = nullptr;
        } catch (const std::exception&) {
            open = nullptr;
        }
        archives_.emplace_back(key, open);
        return open;
    }

    struct EntryRef {
        std::shared_ptr<stream_pool_detail::OpenArchive> archive;
        const skate3::assets::BigEntry* entry;
    };

    // The archive and the entry for an `<archive>|<entry>` path (names compare ignoring ASCII case, with
    // `\` as `/`: the C++ BigArchive spells entry paths with `/`).
    std::optional<EntryRef> entry(std::string_view path) const {
        const auto bar = path.find('|');
        if (bar == std::string_view::npos) return std::nullopt;
        auto open = archive(path.substr(0, bar));
        if (!open) return std::nullopt;
        const std::string name = stream_pool_detail::normalize_key(path.substr(bar + 1));
        for (const auto& e : open->table.entries())
            if (stream_pool_detail::normalize_key(e.path) == name) return EntryRef{std::move(open), &e};
        return std::nullopt;
    }

    // PC port: a compressed entry's decoded bytes (read through BigArchive::read once).
    static std::shared_ptr<const std::vector<std::uint8_t>> unpacked(stream_pool_detail::OpenArchive& open,
                                                                     const skate3::assets::BigEntry& e) {
        std::lock_guard lock(open.file_mutex);
        for (const auto& [index, bytes] : open.unpacked)
            if (index == e.index) return bytes;
        std::shared_ptr<const std::vector<std::uint8_t>> bytes;
        try {
            bytes = std::make_shared<const std::vector<std::uint8_t>>(open.table.read(e));
        } catch (const std::exception&) {
            return nullptr;
        }
        open.unpacked.emplace_back(e.index, bytes);
        return bytes;
    }

public:
    explicit GameStreamFiles(std::filesystem::path root) : root_(std::move(root)) {}

    // PC port: these files with a linked Skate 3 data folder's under `SKATE3_FILES` (the Rust builder
    // `with_skate3(self, root) -> Self`).
    GameStreamFiles& with_skate3(std::optional<std::filesystem::path> root) {
        set_skate3(std::move(root));
        return *this;
    }

    // PC port: the Skate 3 data folder linked (or unlinked) while the game runs. The archives
    // opened under `SKATE3_FILES`, or found missing there, are looked up again.
    void set_skate3(std::optional<std::filesystem::path> root) {
        {
            std::lock_guard lock(skate3_mutex_);
            skate3_root_ = std::move(root);
        }
        std::lock_guard lock(archives_mutex_);
        std::erase_if(archives_, [](const auto& item) { return item.first.starts_with(SKATE3_FILES); });
    }

    std::optional<std::uint64_t> size(std::string_view path) const override {
        if (path.find('|') != std::string_view::npos) {
            const auto found = entry(path);
            if (!found) return std::nullopt;
            return found->entry->compression == 0 ? std::uint64_t{found->entry->stored_size}
                                                  : std::uint64_t{found->entry->unpacked_size};
        }
        std::error_code error;
        const auto bytes = skate3::io::file_size(local(path), error);
        if (error) return std::nullopt;
        return static_cast<std::uint64_t>(bytes);
    }

    bool read_at(std::string_view path, std::uint64_t offset, std::span<std::uint8_t> buf) const override {
        if (path.find('|') != std::string_view::npos) {
            const auto found = entry(path);
            if (!found) return false;
            const skate3::assets::BigEntry& e = *found->entry;
            if (e.compression != 0) {
                const auto bytes = unpacked(*found->archive, e);
                if (!bytes || offset > bytes->size() || buf.size() > bytes->size() - offset) return false;
                std::copy_n(bytes->begin() + static_cast<std::ptrdiff_t>(offset), buf.size(), buf.begin());
                return true;
            }
            const std::uint64_t size = e.stored_size;
            if (offset > std::numeric_limits<std::uint64_t>::max() - buf.size() || offset + buf.size() > size) return false;
            auto& open = *found->archive;
            std::lock_guard lock(open.file_mutex);
            open.file.clear();
            open.file.seekg(static_cast<std::streamoff>(e.offset + offset));
            if (!open.file) return false;
            open.file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
            return static_cast<std::size_t>(open.file.gcount()) == buf.size();
        }
        skate3::io::ifstream file(local(path), std::ios::binary);
        if (!file) return false;
        file.seekg(static_cast<std::streamoff>(offset));
        if (!file) return false;
        file.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        return static_cast<std::size_t>(file.gcount()) == buf.size();
    }
};

} // namespace skate3::viewer::audio::rwac
