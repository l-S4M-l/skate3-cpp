// SPDX-License-Identifier: GPL-3.0-only
// See world_texture_stream.hpp (TU3 addresses there and in research/WORLD_STREAMING_TEXTURES.md).
#include "skate3/assets/world_texture_stream.hpp"
#include "skate3/assets/world_district.hpp"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <map>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_set>

namespace skate3::assets {

namespace {

using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

constexpr float kTexStreamRadius = 100.f;  // flt_8225185C[kStreamType_Texture] (image: {200, 100, 100} at 0x8225185C)
constexpr float kNeighbourShrink = 5.f;    // sub_8247CB80: R - 5
constexpr std::size_t kTexNearest = 4;     // FindCollections 8247B3A0: Tex lists cut to 4

struct Cell {
    std::string stem;               // the cell file ("cTex_-100_-300_high")
    StreamCollection c;
    std::array<float, 2> centre{};  // record +80 (cell AABB centre)
    int stream_order{};             // record +96: z/10 + 10000 x (sub_8247C888)
    std::vector<std::uint32_t> neighbours; // indices into cells
    std::vector<std::string> keys;  // the district textures it held when it was last loaded
    enum State { unloaded, loading, loaded } state = unloaded;
};

struct Request { std::uint32_t cell; float distance; int order; };

} // namespace

struct WorldTextureStream::Impl {
    std::unique_ptr<WorldArchive> world;
    WorldTextureStreamOptions options;
    Textures resident;
    std::vector<Cell> cells;
    std::map<std::pair<long, long>, std::uint32_t> by_centre;
    float size = 100.f, origin = 0.f;
    Stats st;

    std::optional<std::array<float, 2>> focus;
    std::optional<std::array<float, 2>> second_focus;
    bool dirty = false;
    std::vector<std::uint32_t> wanted;      // the focus's list after the cut (nearest first)
    std::vector<Request> loads, unloads;    // ordered by stream order (AddLoadRequest / AddUnloadRequest)
    std::unordered_map<std::string, std::uint32_t> refs; // key -> loaded cells holding it
    std::unordered_map<std::string, std::uint64_t> streamed_size;
    std::unordered_map<std::string, std::shared_ptr<const GpuTexture>> streamed_high; // the copies swapped in now (current())

    // ---- the background loader (one request in flight, as UpdateAssetStreamManager)
    std::mutex mutex;
    std::condition_variable wake;
    std::optional<std::uint32_t> job;
    struct Result {
        std::uint32_t cell;
        std::vector<std::pair<std::string, std::shared_ptr<const GpuTexture>>> textures;
        double ms;
        std::uint64_t bytes;
        std::string error;
    };
    std::optional<Result> done;
    std::optional<std::uint32_t> in_flight;
    bool quit = false;
    std::thread worker;

    // The whole cell file, its texture assets decoded; a texture is kept when the district has a resident copy of that name and
    // shape (a 2D copy never replaces a cube or the reverse).
    void load_cell_job(std::uint32_t cell_index, Result& r) {
        const auto began = Clock::now();
        const auto bytes = world->read_cell_file(cells[cell_index].stem);
        r.bytes = bytes.size();
        const SfilCell sfil = parse_sfil(bytes);
        const AtocTable& table = world->table("Tex"); // read at construction
        if (sfil.table_id != table.table_id) throw std::runtime_error("World textures: " + cells[cell_index].stem + " belongs to another table");
        std::unordered_map<std::uint64_t, const AtocRecord*> records;
        for (const auto& rec : table.records) records.emplace(rec.asset_id, &rec);
        std::unordered_set<std::uint64_t> seen;
        for (const auto& e : sfil.entries) {
            const auto it = records.find(e.asset_id);
            if (it == records.end() || it->second->asset_type != kAtocTexture || !seen.insert(e.asset_id).second) continue;
            const auto data = decode_sfil_asset(bytes, e, it->second->total_size);
            const Rx2Arena arena = parse_rx2(data);
            for (std::size_t k = 0; k < arena.textures.size(); ++k) {
                std::string key = converter_texture_name(data, e.asset_id, k);
                const auto own = resident.find(key);
                if (own == resident.end()) continue;
                auto g = std::make_shared<GpuTexture>(extract_xenos_texture(data, arena.textures[k]));
                if (g->faces != own->second->faces) continue;
                if (options.flip_rows) flip_texture_rows(*g);
                r.textures.emplace_back(std::move(key), std::move(g));
            }
        }
        r.ms = ms_since(began);
    }

    void run() {
        for (;;) {
            std::uint32_t cell;
            {
                std::unique_lock lock(mutex);
                wake.wait(lock, [&] { return quit || job.has_value(); });
                if (quit) return;
                cell = *job;
                job.reset();
            }
            Result r{};
            r.cell = cell;
            try { load_cell_job(cell, r); } catch (const std::exception& e) { r.error = e.what(); }
            std::lock_guard lock(mutex);
            done = std::move(r);
        }
    }

    std::optional<std::uint32_t> cell_at(float x, float z) const {
        // sub_8247D9B0: idx = floor((p - (O - S/2)) / S), name coordinate = idx * S + O
        const auto coordinate = [&](float p) { return std::floor((p - (origin - size * 0.5f)) / size) * size + origin; };
        const auto it = by_centre.find({std::lround(coordinate(x)), std::lround(coordinate(z))});
        if (it == by_centre.end()) return std::nullopt;
        return it->second;
    }

    void evaluate() {
        dirty = false;
        std::vector<std::uint32_t> next;
        std::string focus_cell;
        const auto d2 = [&](std::uint32_t i, const std::array<float, 2>& point) {
            const float dx = cells[i].centre[0] - point[0], dz = cells[i].centre[1] - point[1];
            return dx * dx + dz * dz;
        };
        const auto add_focus = [&](const std::array<float, 2>& point, bool primary) {
            const auto c = cell_at(point[0], point[1]);
            if (!c) return;
            if (primary) focus_cell = cells[*c].c.name;
            auto nearby = cells[*c].neighbours;
            std::stable_sort(nearby.begin(), nearby.end(), [&](std::uint32_t a, std::uint32_t b) {
                return d2(a, point) < d2(b, point);
            });
            if (nearby.size() > kTexNearest) nearby.resize(kTexNearest);
            for (const auto i : nearby)
                if (std::find(next.begin(), next.end(), i) == next.end()) next.push_back(i);
        };
        if (focus) add_focus(*focus, true);
        if (focus && second_focus && second_focus != focus) add_focus(*second_focus, false);
        // sub_8247DCF0: diff by id and cancel an opposite request when a cell becomes wanted again.
        for (const std::uint32_t i : next) {
            float distance = d2(i, *focus);
            if (second_focus) distance = std::min(distance, d2(i, *second_focus));
            const auto pending = std::find_if(loads.begin(), loads.end(), [&](const Request& q) { return q.cell == i; });
            if (pending != loads.end()) { pending->distance = distance; continue; }
            const auto un = std::find_if(unloads.begin(), unloads.end(), [&](const Request& q) { return q.cell == i; });
            if (un != unloads.end()) { unloads.erase(un); continue; }
            if (cells[i].state == Cell::unloaded) add_request(loads, {i, distance, cells[i].stream_order});
        }
        st.focus_cell = focus_cell;
        for (const std::uint32_t i : wanted) {
            if (std::find(next.begin(), next.end(), i) != next.end()) continue;
            const auto pending = std::find_if(loads.begin(), loads.end(), [&](const Request& q) { return q.cell == i; });
            if (pending != loads.end()) { loads.erase(pending); continue; }
            if (cells[i].state != Cell::unloaded) add_request(unloads, {i, 0.f, cells[i].stream_order});
        }
        wanted = std::move(next);
    }

    static void add_request(std::vector<Request>& v, Request r) { // insert before the first larger stream order (AddLoadRequest)
        const auto at = std::find_if(v.begin(), v.end(), [&](const Request& q) { return q.order > r.order; });
        v.insert(at, r);
    }

    void unload(std::uint32_t i, std::vector<Change>& changes) {
        Cell& cell = cells[i];
        if (cell.state != Cell::loaded) return;
        cell.state = Cell::unloaded;
        ++st.cell_unloads;
        for (const auto& key : cell.keys) {
            auto it = refs.find(key);
            if (it == refs.end() || it->second == 0) continue;
            if (--it->second == 0) {
                changes.push_back({key, nullptr});
                st.streamed_bytes -= streamed_size[key];
                streamed_size.erase(key);
                streamed_high.erase(key);
            }
        }
    }

    std::vector<Change> poll() {
        std::vector<Change> changes;
        std::optional<Result> finished;
        {
            std::lock_guard lock(mutex);
            if (done) { finished = std::move(done); done.reset(); }
        }
        if (finished) {
            in_flight.reset();
            Cell& cell = cells[finished->cell];
            st.last_cell_ms = finished->ms;
            st.last_cell_bytes = finished->bytes;
            if (!finished->error.empty()) {
                cell.state = Cell::unloaded; // LoadComplete never ran; the request comes back on the next evaluation
                dirty = true;
            } else {
                cell.state = Cell::loaded;
                ++st.cell_loads;
                cell.keys.clear();
                for (auto& [key, texture] : finished->textures) {
                    cell.keys.push_back(key);
                    if (refs[key]++ == 0) {
                        streamed_size[key] = texture->data.size();
                        streamed_high[key] = texture;
                        st.streamed_bytes += texture->data.size();
                        changes.push_back({key, std::move(texture)});
                    }
                }
                // unloaded while it was in flight: the unload request waits for it (UpdateAssetStreamManager's gates)
            }
        }
        if (dirty) evaluate();
        if (!in_flight) { // one request per update: unloads first (front = stream order), then the nearest load
            if (!unloads.empty()) {
                const Request r = unloads.front();
                unloads.erase(unloads.begin());
                unload(r.cell, changes);
            } else if (!loads.empty()) {
                const auto best = std::min_element(loads.begin(), loads.end(), [](const Request& a, const Request& b) { return a.distance < b.distance; });
                const std::uint32_t i = best->cell;
                loads.erase(best);
                cells[i].state = Cell::loading;
                in_flight = i;
                std::lock_guard lock(mutex);
                job = i;
                wake.notify_one();
            }
        }
        return changes;
    }

    bool focus_loaded() const {
        if (dirty || in_flight || !loads.empty() || !unloads.empty()) return false;
        for (const std::uint32_t i : wanted) if (cells[i].state != Cell::loaded) return false;
        return true;
    }
};

WorldTextureStream::WorldTextureStream(std::unique_ptr<WorldArchive> world, Textures resident, const WorldTextureStreamOptions& options)
    : impl_(std::make_unique<Impl>()) {
    Impl& m = *impl_;
    m.world = std::move(world);
    m.options = options;
    m.resident = std::move(resident);
    for (const auto& [key, g] : m.resident) {
        m.st.resident_bytes += g->data.size();
        m.st.cube_textures += g->faces == 6;
    }
    m.st.resident_textures = m.resident.size();
    const auto began = Clock::now();
    (void)m.world->table("Tex");

    // Cells (.xss / .xsm), the grid (cStreamFile::Update: S = cell width, O = S/2 - |first min x| % S) and the neighbour lists.
    const std::string d = m.world->district();
    const auto xss = m.world->read_stream_file(d + "_Tex.xss");
    const auto collections = xss.empty() ? std::vector<StreamCollection>{} : parse_stream_collections(xss, m.world->read_stream_file(d + "_Tex.xsm"));
    std::unordered_set<std::string> files;
    for (const auto& stem : m.world->cells("Tex")) files.insert(stem);
    for (const auto& c : collections) {
        if (c.flag || !files.count(c.name)) continue;
        Cell cell;
        cell.stem = c.name;
        cell.c = c;
        cell.centre = {(c.cell_min[0] + c.cell_max[0]) * 0.5f, (c.cell_min[2] + c.cell_max[2]) * 0.5f};
        cell.stream_order = static_cast<int>(std::floor(cell.centre[1] + 0.5f)) / 10 + 10000 * static_cast<int>(std::floor(cell.centre[0] + 0.5f));
        m.cells.push_back(std::move(cell));
    }
    if (!m.cells.empty()) {
        m.size = m.cells.front().c.cell_max[0] - m.cells.front().c.cell_min[0];
        m.origin = m.size * 0.5f - std::fmod(std::fabs(m.cells.front().c.cell_min[0]), m.size);
        const float h = kTexStreamRadius - kNeighbourShrink;
        for (std::uint32_t i = 0; i < m.cells.size(); ++i) {
            Cell& c = m.cells[i];
            m.by_centre[{std::lround(c.centre[0]), std::lround(c.centre[1])}] = i;
            for (std::uint32_t j = 0; j < m.cells.size(); ++j) {
                const Cell& o = m.cells[j];
                if (o.c.cell_min[0] <= c.centre[0] + h && o.c.cell_max[0] >= c.centre[0] - h && o.c.cell_min[2] <= c.centre[1] + h &&
                    o.c.cell_max[2] >= c.centre[1] - h)
                    c.neighbours.push_back(j);
            }
        }
    }
    m.st.tex_cells = m.cells.size();
    m.st.cells_ms = ms_since(began);
    if (options.stream && !m.cells.empty()) m.worker = std::thread([&m] { m.run(); });
}

WorldTextureStream::~WorldTextureStream() {
    if (impl_ && impl_->worker.joinable()) {
        {
            std::lock_guard lock(impl_->mutex);
            impl_->quit = true;
        }
        impl_->wake.notify_all();
        impl_->worker.join();
    }
}

const std::string& WorldTextureStream::district() const { return impl_->world->district(); }

bool WorldTextureStream::known(std::string_view key, bool* cube) const {
    const auto it = impl_->resident.find(std::string(key));
    if (it == impl_->resident.end()) return false;
    if (cube) *cube = it->second->faces == 6;
    return true;
}

std::shared_ptr<const GpuTexture> WorldTextureStream::resident(std::string_view key) const {
    const auto it = impl_->resident.find(std::string(key));
    return it == impl_->resident.end() ? nullptr : it->second;
}

void WorldTextureStream::set_focus(float x, float z, std::optional<std::array<float, 2>> second_focus) {
    Impl& m = *impl_;
    const std::array<float, 2> focus{x, z};
    if (m.focus == focus && m.second_focus == second_focus) return;
    m.focus = focus;
    m.second_focus = second_focus;
    m.dirty = true;
}

std::optional<std::array<float, 2>> WorldTextureStream::focus() const { return impl_->focus; }

std::vector<WorldTextureStream::Change> WorldTextureStream::poll() {
    if (!impl_->worker.joinable()) return {};
    return impl_->poll();
}

std::vector<WorldTextureStream::Change> WorldTextureStream::load_focus_blocking(std::chrono::milliseconds timeout) {
    std::vector<Change> all;
    if (!impl_->worker.joinable()) return all;
    const auto until = Clock::now() + timeout;
    for (;;) {
        auto c = impl_->poll();
        all.insert(all.end(), std::make_move_iterator(c.begin()), std::make_move_iterator(c.end()));
        if (impl_->focus_loaded() || Clock::now() >= until) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(1)); // sub_828A3708: SleepEx(1) between rounds
    }
    return all;
}

WorldTextureStream::Stats WorldTextureStream::stats() const {
    Stats s = impl_->st;
    s.streamed_textures = impl_->streamed_size.size();
    s.wanted_cells = impl_->wanted.size();
    s.pending_loads = impl_->loads.size() + (impl_->in_flight ? 1 : 0);
    s.loaded_cells = 0;
    for (const auto& c : impl_->cells) s.loaded_cells += c.state == Cell::loaded;
    return s;
}

std::vector<WorldTextureStream::Change> WorldTextureStream::current() const {
    std::vector<Change> out;
    for (const auto& [key, high] : impl_->streamed_high) out.push_back({key, high});
    return out;
}

std::vector<std::string> WorldTextureStream::loaded_cells() const {
    std::vector<std::string> out;
    for (const auto& c : impl_->cells) if (c.state == Cell::loaded) out.push_back(c.c.name);
    return out;
}

} // namespace skate3::assets
