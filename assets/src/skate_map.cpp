#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
// SPDX-License-Identifier: GPL-3.0-only
// Port of skate-3-rust-engine crates/skate-data/src/skate_map.rs (GPL-3.0).
// See skate_map.hpp for provenance and what the format does/doesn't preserve.
#include "skate3/assets/skate_map.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/zlib_inflate.hpp"
#include <algorithm>
#include <functional>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <thread>

namespace skate3::assets {
namespace {

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error("SKATE: " + message); }

// A stored payload borrowed from the package; decoded on demand.
struct StoredBlock {
    std::size_t expected{};
    std::uint32_t method{};
    std::span<const std::uint8_t> bytes;

    std::vector<std::uint8_t> decode() const {
        std::vector<std::uint8_t> out;
        switch (method) {
        case 0: out.assign(bytes.begin(), bytes.end()); break;
        case 1: out = zlib_decompress(bytes, expected); break;
        case 2: fail("Zstandard storage (method 2) is not supported by this reader");
        default:
            if (method >= 3 && method <= 11) fail("SKATE15 storage transform " + std::to_string(method) + " is not supported");
            fail("unsupported storage method " + std::to_string(method));
        }
        if (out.size() != expected) fail("decoded block size mismatch");
        return out;
    }
};

class Reader {
public:
    explicit Reader(std::span<const std::uint8_t> bytes) : bytes_(bytes) {}
    std::size_t at() const { return at_; }
    std::size_t size() const { return bytes_.size(); }
    std::span<const std::uint8_t> range(std::size_t from, std::size_t to) const { return bytes_.subspan(from, to - from); }

    std::span<const std::uint8_t> take(std::size_t n) {
        if (n > bytes_.size() - at_) fail("truncated at byte " + std::to_string(at_) + " (need " + std::to_string(n) + ")");
        auto r = bytes_.subspan(at_, n);
        at_ += n;
        return r;
    }
    std::uint32_t u() {
        const auto b = take(4);
        return std::uint32_t{b[0]} | std::uint32_t{b[1]} << 8 | std::uint32_t{b[2]} << 16 | std::uint32_t{b[3]} << 24;
    }
    float f() {
        const float v = std::bit_cast<float>(u());
        if (!std::isfinite(v)) fail("non-finite float at byte " + std::to_string(at_ - 4));
        return v;
    }
    template <std::size_t N> std::array<float, N> floats() {
        std::array<float, N> r{};
        for (float& v : r) v = f();
        return r;
    }
    std::string string() {
        const auto n = u();
        const auto b = take(n);
        return {reinterpret_cast<const char*>(b.data()), b.size()};
    }
    void check_count(std::uint32_t count, std::size_t minimum_bytes) const {
        if (count > (bytes_.size() - at_) / minimum_bytes) fail("count exceeds remaining data");
    }
    std::vector<std::array<float, 3>> points() {
        const auto n = u();
        check_count(n, 12);
        std::vector<std::array<float, 3>> r(n);
        for (auto& p : r) p = floats<3>();
        return r;
    }
    StoredBlock stored_block(std::size_t expected) {
        if (expected > 2147483648ull) fail("decoded block exceeds 2 GiB reader limit");
        const auto method = u();
        const auto n = u();
        return {expected, method, take(n)};
    }
    std::vector<std::uint8_t> stored(std::size_t expected) { return stored_block(expected).decode(); }

    SkateGeometry geometry(std::array<std::uint32_t, 3> counts, std::size_t materials, std::uint32_t version) {
        const auto [nv, ni, nc] = counts;
        const std::size_t vertex_bytes = version >= 12 ? 56 : 44;
        check_count(nv, vertex_bytes);
        SkateGeometry g;
        g.vertices.resize(nv);
        for (SkateVertex& v : g.vertices) {
            const auto p = floats<3>(), n = floats<3>();
            const auto uv = floats<2>(), lm = floats<2>();
            std::copy(p.begin(), p.end(), v.position);
            std::copy(n.begin(), n.end(), v.normal);
            std::copy(uv.begin(), uv.end(), v.uv);
            std::copy(lm.begin(), lm.end(), v.lightmap_uv);
            v.material = u();
            if (version >= 12) {
                const auto d = floats<2>();
                std::copy(d.begin(), d.end(), v.decal_uv);
                std::memcpy(v.tangent_frame, take(4).data(), 4);
            } else {
                v.decal_uv[0] = v.decal_uv[1] = 0.f;
                std::memset(v.tangent_frame, 0, 4);
            }
        }
        check_count(ni, 4);
        g.indices.resize(ni);
        for (auto& i : g.indices) i = u();
        check_count(nc, version >= 11 ? 48 : 44);
        g.collision.resize(nc);
        for (SkateCollision& c : g.collision) {
            for (auto& p : c.points) p = floats<3>();
            c.surface = u();
            c.material = u();
            if (version >= 11) {
                const auto b = take(4);
                if (b[3] != 0) c.native_edges = std::array<std::uint8_t, 3>{b[0], b[1], b[2]};
            }
        }
        const auto valid_material = [&](std::uint32_t id) { return id > 0 && id <= materials; };
        for (const auto& v : g.vertices)
            if (!valid_material(v.material)) fail("invalid material reference");
        for (const auto& c : g.collision)
            if (!valid_material(c.material) || c.surface == 0) fail("invalid material/surface reference");
        if (g.indices.size() % 3 != 0) fail("invalid triangle indices");
        for (auto i : g.indices)
            if (i >= g.vertices.size()) fail("invalid triangle indices");
        for (std::size_t t = 0; t < g.indices.size(); t += 3) {
            const auto m = g.vertices[g.indices[t]].material;
            if (g.vertices[g.indices[t + 1]].material != m || g.vertices[g.indices[t + 2]].material != m)
                fail("triangle mixes materials");
        }
        for (const auto& c : g.collision) {
            const auto& [a, b, cc] = c.points;
            const float ux = b[0] - a[0], uy = b[1] - a[1], uz = b[2] - a[2];
            const float vx = cc[0] - a[0], vy = cc[1] - a[1], vz = cc[2] - a[2];
            const float cx = uy * vz - uz * vy, cy = uz * vx - ux * vz, cz = ux * vy - uy * vx;
            const float area = cx * cx + cy * cy + cz * cz;
            if (!std::isfinite(area) || area <= 0.f) fail("degenerate collision triangle");
        }
        return g;
    }

private:
    std::span<const std::uint8_t> bytes_;
    std::size_t at_ = 0;
};

void decode_textures(std::vector<SkateTexture>& textures, const std::vector<StoredBlock>& blocks, unsigned workers,
                     const std::function<bool(std::string_view)>& skip) {
    std::size_t total = 0;
    for (const auto& b : blocks) total += b.expected;
    if (workers == 0) workers = std::max(1u, std::thread::hardware_concurrency());
    workers = std::clamp(workers, 1u, 8u);
    if (total < (1u << 20) || blocks.size() < 2) workers = 1;
    std::atomic<std::size_t> next{0};
    std::vector<std::string> errors(workers);
    auto work = [&](unsigned w) {
        for (std::size_t i; (i = next.fetch_add(1)) < blocks.size();) {
            try {
                if (skip && skip(textures[i].name)) continue; // the original replaces it (SkateLoadOptions::skip_texture_decode)
                textures[i].rgba = blocks[i].decode();
            } catch (const std::exception& e) {
                errors[w] = "texture " + std::to_string(i) + ": " + e.what();
                next = blocks.size(); // stop everyone early
                return;
            }
        }
    };
    {
        std::vector<std::jthread> pool;
        for (unsigned w = 1; w < workers; ++w) pool.emplace_back(work, w);
        work(0);
    } // join
    for (const auto& e : errors)
        if (!e.empty()) throw std::runtime_error(e);
}

void validate_material(const SkateMaterial& m, std::uint32_t texture_count) {
    const bool bad_texture = std::any_of(m.textures.begin(), m.textures.end(), [&](std::uint32_t id) { return id > texture_count; });
    if (m.name.empty() || bad_texture || m.alpha_mode > 2 || m.audio > 127 || m.physics > 13 || m.pattern > 15 ||
        m.friction < 0.f || m.restitution < 0.f || m.roughness < 0.f || m.roughness > 1.f || m.alpha_cutoff < 0.f ||
        m.alpha_cutoff > 1.f || m.indirect_strength < 0.f)
        fail("invalid material '" + m.name + "'");
}

} // namespace

const RetailTextureBinding* RetailMaterial::binding(std::string_view role) const {
    for (const auto& b : bindings)
        if (b.role == role) return &b;
    return nullptr;
}

const RetailParameter* RetailMaterial::parameter(std::string_view name) const {
    for (const auto& p : parameters)
        if (p.name == name) return &p;
    return nullptr;
}

SkateMap parse_skate_map(std::span<const std::uint8_t> data, const SkateLoadOptions& options) {
    Reader r(data);
    const auto magic = r.take(8);
    if (std::memcmp(magic.data(), "SKATE", 5) != 0 || magic[7] != 0 || magic[5] < '0' || magic[5] > '9' ||
        magic[6] < '0' || magic[6] > '9')
        fail("invalid magic/version");
    SkateMap map;
    map.version = static_cast<std::uint32_t>((magic[5] - '0') * 10 + (magic[6] - '0'));
    if (map.version < 1 || map.version > 15) fail("unsupported version " + std::to_string(map.version));
    if (map.version >= 15) fail("SKATE15 packages (stored material block, zstd, transforms) are not supported yet");
    if (r.u() != 0x12345678u) fail("invalid endian marker");
    map.name = r.string();
    if (map.name.empty()) fail("empty map name");
    map.spawn = r.floats<3>();
    map.heading = r.f();
    const std::size_t ne = map.version >= 6 ? 45 : map.version >= 3 ? 14 : 12;
    map.environment.resize(ne);
    for (float& e : map.environment) e = r.f();
    std::array<std::uint32_t, 9> counts{};
    const std::size_t n = map.version >= 8 ? 9 : map.version >= 7 ? 8 : map.version >= 4 ? 7 : 6;
    for (std::size_t i = 0; i < n; ++i) counts[i] = r.u();

    r.check_count(counts[0], map.version >= 2 ? 80 : 48);
    map.materials.reserve(counts[0]);
    for (std::uint32_t i = 0; i < counts[0]; ++i) {
        SkateMaterial m;
        m.name = r.string();
        m.flags = r.u();
        m.friction = r.f();
        m.restitution = r.f();
        m.colour = r.floats<3>();
        m.roughness = r.f();
        m.emissive = r.f();
        m.textures[0] = r.u();
        m.textures[1] = r.u();
        m.indirect_strength = r.f();
        if (map.version >= 2) {
            for (std::size_t t = 2; t < 5; ++t) m.textures[t] = r.u();
            m.alpha_mode = r.u();
            m.alpha_cutoff = r.f();
            m.audio = r.u();
            m.physics = r.u();
            m.pattern = r.u();
        }
        if (map.version >= 13) {
            const auto layer = r.u();
            if (layer > 3) fail("invalid depth layer");
            m.depth_layer = layer;
        }
        if (map.version >= 12 && r.u() != 0) {
            const std::size_t start = r.at();
            RetailMaterial retail;
            const auto lo = r.u(), hi = r.u();
            retail.guid = std::uint64_t{lo} | (std::uint64_t{hi} << 32);
            retail.handle = r.u();
            retail.group = static_cast<std::int32_t>(r.u());
            retail.shader = r.string();
            retail.family = r.u();
            retail.render_flags = r.u();
            const auto bindings = r.u();
            r.check_count(bindings, 20);
            for (std::uint32_t b = 0; b < bindings; ++b) {
                RetailTextureBinding binding;
                binding.role = r.string();
                const auto id = r.u(), uv = r.u(), au = r.u(), av = r.u();
                if (id > counts[1] || uv > 2 || au > 1 || av > 1) fail("invalid retail texture binding");
                binding.texture = id;
                binding.uv_set = uv;
                binding.clamp_u = au != 0;
                binding.clamp_v = av != 0;
                retail.bindings.push_back(std::move(binding));
            }
            const auto parameters = r.u();
            r.check_count(parameters, 8);
            for (std::uint32_t p = 0; p < parameters; ++p) {
                RetailParameter parameter;
                parameter.name = r.string();
                const auto values = r.u();
                r.check_count(values, 4);
                for (std::uint32_t v = 0; v < values; ++v) parameter.values.push_back(r.string());
                retail.parameters.push_back(std::move(parameter));
            }
            retail.provenance_json = r.string();
            const auto def = r.range(start, r.at());
            m.retail_definition.assign(def.begin(), def.end());
            m.retail = std::move(retail);
        }
        validate_material(m, counts[1]);
        map.materials.push_back(std::move(m));
    }

    r.check_count(counts[1], 20);
    std::vector<StoredBlock> blocks;
    map.textures.reserve(counts[1]);
    for (std::uint32_t i = 0; i < counts[1]; ++i) {
        SkateTexture t;
        t.name = r.string();
        t.width = r.u();
        t.height = r.u();
        t.colour_space = r.u();
        if ((t.width == 0) != (t.height == 0) || t.width > 16384 || t.height > 16384 || t.colour_space > 1)
            fail("invalid embedded texture '" + t.name + "'");
        const std::size_t expected = std::size_t{t.width} * t.height * 4;
        if (map.version >= 9) blocks.push_back(r.stored_block(expected));
        else {
            const auto bytes = r.u();
            if (bytes != expected) fail("invalid embedded texture size");
            blocks.push_back({expected, 0, r.take(bytes)});
        }
        map.textures.push_back(std::move(t));
    }
    if (options.decode_textures) decode_textures(map.textures, blocks, options.decode_workers, options.skip_texture_decode);

    const std::array<std::uint32_t, 3> geometry_counts{counts[2], counts[3], counts[4]};
    if (map.version >= 9) {
        std::vector<std::uint8_t> bytes = r.stored(std::size_t{counts[2]} * (map.version >= 12 ? 56 : 44));
        auto indices = r.stored(std::size_t{counts[3]} * 4);
        auto collision = r.stored(std::size_t{counts[4]} * (map.version >= 11 ? 48 : 44));
        bytes.insert(bytes.end(), indices.begin(), indices.end());
        bytes.insert(bytes.end(), collision.begin(), collision.end());
        Reader g(bytes);
        map.geometry = g.geometry(geometry_counts, map.materials.size(), map.version);
        if (g.at() != g.size()) fail("geometry blocks have trailing bytes");
    } else {
        map.geometry = r.geometry(geometry_counts, map.materials.size(), map.version);
    }
    if (map.materials.empty() || map.geometry.vertices.empty() || map.geometry.indices.empty())
        fail("requires materials and render geometry");

    r.check_count(counts[5], 12);
    for (std::uint32_t i = 0; i < counts[5]; ++i) {
        SkateRail rail;
        rail.name = r.string();
        rail.closed = r.u() != 0;
        const auto representation = map.version >= 10 ? r.u() : 0u;
        if (representation == 0) rail.points = r.points();
        else if (representation == 1) {
            const std::size_t start = r.at();
            r.take(24);
            const auto segments = r.u();
            r.check_count(segments, 120);
            r.take(std::size_t{segments} * 120);
            const auto raw = r.range(start, r.at());
            rail.native.assign(raw.begin(), raw.end());
        } else fail("unsupported rail representation");
        map.rails.push_back(std::move(rail));
    }

    r.check_count(counts[6], 120);
    for (std::uint32_t i = 0; i < counts[6]; ++i) {
        SkateDoor d;
        d.name = r.string();
        for (auto& v : d.frame) v = r.floats<3>();
        d.motion = r.floats<5>();
        if (map.version >= 5) d.response = r.floats<3>();
        d.friction = r.f();
        d.restitution = r.f();
        d.surface = r.u();
        const std::array<std::uint32_t, 3> dc{r.u(), r.u(), r.u()};
        d.geometry = r.geometry(dc, map.materials.size(), map.version);
        map.doors.push_back(std::move(d));
    }

    r.check_count(counts[7], 64);
    for (std::uint32_t i = 0; i < counts[7]; ++i) {
        SkateLight l;
        l.name = r.string();
        l.kind = r.u();
        l.position = r.floats<3>();
        l.direction = r.floats<3>();
        l.colour = r.floats<3>();
        l.intensity = r.f();
        l.range = r.f();
        l.radius = r.f();
        l.inner_cos = r.f();
        l.outer_cos = r.f();
        if (l.kind > 2 || l.range <= 0.f || l.intensity < 0.f || l.radius < 0.f || l.inner_cos < -1.f ||
            l.inner_cos > 1.f || l.outer_cos < -1.f || l.outer_cos > 1.f)
            fail("invalid light");
        map.lights.push_back(std::move(l));
    }

    r.check_count(counts[8], 24);
    for (std::uint32_t i = 0; i < counts[8]; ++i) {
        SkateRoute route;
        route.rail.name = r.string();
        route.rail.closed = r.u() != 0;
        route.skaters = r.u();
        route.speed = r.f();
        route.spacing = r.f();
        route.rail.points = r.points();
        map.routes.push_back(std::move(route));
    }

    if (map.version >= 12) {
        const auto count = r.u();
        r.check_count(count, 20);
        for (std::uint32_t i = 0; i < count; ++i) {
            SkateExtension e;
            std::memcpy(e.tag.data(), r.take(4).data(), 4);
            e.schema = r.u();
            const auto bytes = r.u();
            e.payload = r.stored(bytes);
            map.extensions.push_back(std::move(e));
        }
    }
    const bool has_rwcm = std::any_of(map.extensions.begin(), map.extensions.end(), [](const SkateExtension& e) {
        return std::memcmp(e.tag.data(), "RWCM", 4) == 0 && e.schema == 1 && !e.payload.empty();
    });
    if (map.geometry.collision.empty() && !has_rwcm && !options.render_only_collision) fail("requires triangle collision or an embedded RWCM archive");
    if (map.geometry.collision.empty() && !has_rwcm) {
        // HOST (opt-in via SkateLoadOptions::render_only_collision): a render-only map (the character-creator set, tools/cas/pack_createskater.py) has no authored collision; its visible
        // triangles stand in so the viewer can hold a skater on the floor. Maps with real collision never reach this.
        const auto& g = map.geometry;
        if (g.indices.size() < 3) fail("requires triangle collision or an embedded RWCM archive");
        for (std::size_t i = 0; i + 2 < g.indices.size(); i += 3) {
            SkateCollision c;
            for (int k = 0; k < 3; ++k) {
                const auto& v = g.vertices.at(g.indices[i + static_cast<std::size_t>(k)]);
                c.points[static_cast<std::size_t>(k)] = {v.position[0], v.position[1], v.position[2]};
            }
            map.geometry.collision.push_back(c);
        }
    }
    if (r.at() != data.size()) fail(std::to_string(data.size() - r.at()) + " unexplained trailing bytes");
    return map;
}

SkateMap load_skate_map(const std::filesystem::path& path, const SkateLoadOptions& options) {
#if defined(_WIN32)
    // File-backed read-only pages do not require a second private allocation of
    // the entire district while textures and geometry are decoded. The parser
    // owns every returned value; no spans escape this mapping's lifetime.
    struct Mapping {
        HANDLE file=INVALID_HANDLE_VALUE, mapping=nullptr;
        const void* view=nullptr;
        ~Mapping(){if(view)UnmapViewOfFile(view);if(mapping)CloseHandle(mapping);if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);}
    } mapped;
    mapped.file=CreateFileW(skate3::io::long_path(path).c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(mapped.file==INVALID_HANDLE_VALUE)throw std::runtime_error("SKATE: cannot open "+path.string());
    LARGE_INTEGER length{};
    if(!GetFileSizeEx(mapped.file,&length)||length.QuadPart<=0)throw std::runtime_error("SKATE: invalid file size for "+path.string());
    mapped.mapping=CreateFileMappingW(mapped.file,nullptr,PAGE_READONLY,0,0,nullptr);
    if(!mapped.mapping)throw std::runtime_error("SKATE: cannot map "+path.string());
    mapped.view=MapViewOfFile(mapped.mapping,FILE_MAP_READ,0,0,0);
    if(!mapped.view)throw std::runtime_error("SKATE: cannot view "+path.string());
    const auto bytes=std::span<const std::uint8_t>(static_cast<const std::uint8_t*>(mapped.view),static_cast<std::size_t>(length.QuadPart));
#else
    skate3::io::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) throw std::runtime_error("SKATE: cannot open " + path.string());
    const auto size = static_cast<std::size_t>(file.tellg());
    std::vector<std::uint8_t> bytes(size);
    file.seekg(0);
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
    if (!file) throw std::runtime_error("SKATE: read failed for " + path.string());
#endif
    try {
        return parse_skate_map(bytes, options);
    } catch (const std::exception& e) {
        throw std::runtime_error(path.string() + ": " + e.what());
    }
}

void use_team_surface(SkateMap& map, SkateMaterial& material, std::uint64_t brand, std::uint32_t start) {
    if (!start) return;
    const auto name = map.textures.at(start - 1).name;
    auto surface = std::find_if(map.team_surfaces.begin(), map.team_surfaces.end(), [&](const auto& s) { return s.brand == brand && s.start == name; });
    if (surface == map.team_surfaces.end()) {
        SkateTexture copy = map.textures[start - 1];
        copy.name = "team:" + std::to_string(brand) + ":" + name;
        map.textures.push_back(std::move(copy));
        surface = map.team_surfaces.insert(surface, {static_cast<std::uint32_t>(map.textures.size()), brand, name});
    }
    for (auto& t : material.textures) if (t == start) t = surface->texture;
    if (material.retail) for (auto& b : material.retail->bindings) if (b.texture == start) b.texture = surface->texture;
}

namespace {
// The shared body of both merge_skate_object overloads; `rotate` maps a local direction to world space.
template <class Rotate>
std::vector<SkateCollision> merge_placed(SkateMap& map, const SkateMap& object, std::array<float, 3> position, const Rotate& rotate,
                                         std::string_view instance, const std::optional<std::array<float, 3>>& tint) {
    const auto place = [&](const float* v) { auto r = rotate(v); for (int k = 0; k < 3; ++k) r[static_cast<std::size_t>(k)] += position[static_cast<std::size_t>(k)]; return r; };
    if (!map.unmerged_geometry) map.unmerged_geometry = std::array<std::size_t, 2>{map.geometry.vertices.size(), map.geometry.indices.size()};
    const auto texture_base = static_cast<std::uint32_t>(map.textures.size());
    const auto material_base = static_cast<std::uint32_t>(map.materials.size());
    const auto vertex_base = static_cast<std::uint32_t>(map.geometry.vertices.size());
    map.textures.insert(map.textures.end(), object.textures.begin(), object.textures.end());
    for (auto surface : object.team_surfaces) { surface.texture += texture_base; map.team_surfaces.push_back(std::move(surface)); }
    for (auto material : object.materials) {
        for (auto& t : material.textures) if (t) t += texture_base;
        if (material.retail) for (auto& b : material.retail->bindings) if (b.texture) b.texture += texture_base;
        if (tint) material.park_tint = tint;
        map.materials.push_back(std::move(material));
    }
    for (auto v : object.geometry.vertices) {
        const auto p = place(v.position);
        const auto n = rotate(v.normal);
        for (int k = 0; k < 3; ++k) { v.position[k] = p[static_cast<std::size_t>(k)]; v.normal[k] = n[static_cast<std::size_t>(k)]; }
        if (v.material) v.material += material_base;
        map.geometry.vertices.push_back(v);
    }
    for (const auto i : object.geometry.indices) map.geometry.indices.push_back(i + vertex_base);
    std::vector<SkateCollision> world;
    // The stand-in collision is the object's visible triangles; one with no area once placed (a repeated point, collinear points,
    // or points that round together at the placed coordinates) is left out: the deck viewer's WorldTriangle::from_vertices rejects
    // it and the whole map load fails (seen with exact 90-degree park-template rotations). Drawing keeps it (it covers nothing).
    const auto has_area = [](const SkateCollision& t) {
        const auto& p = t.points;
        for (const auto& v : p)
            for (const float c : v)
                if (!std::isfinite(c)) return false;
        const auto sub = [&](std::size_t a, std::size_t b) { return std::array<float, 3>{p[a][0] - p[b][0], p[a][1] - p[b][1], p[a][2] - p[b][2]}; };
        const auto u = sub(1, 0), v = sub(2, 0), w = sub(1, 2);
        for (const auto& e : {u, v, w})
            if (!(e[0] * e[0] + e[1] * e[1] + e[2] * e[2] >= std::numeric_limits<float>::min())) return false;
        // the same fused products as the viewer's cross4 (tools/deck_viewer/offboard_contacts.cpp), so the two agree on zero
        const float cx = std::fma(-u[2], v[1], u[1] * v[2]), cy = std::fma(-u[0], v[2], u[2] * v[0]), cz = std::fma(-u[1], v[0], u[0] * v[1]);
        return cx != 0.f || cy != 0.f || cz != 0.f;
    };
    for (auto t : object.geometry.collision) {
        for (auto& p : t.points) p = place(p.data());
        if (!has_area(t)) continue;
        if (t.material) t.material += material_base;
        world.push_back(t);
        map.geometry.collision.push_back(t);
    }
    // Native rails (representation 1): 28 header bytes, then 120-byte segments of 30 little-endian floats. Position(t) =
    // D + C*t + B*t^2 + A*t^3 with A / B / C at words 0 / 4 / 8 (directions: rotated) and D at 12 (a point: placed); words 20 and
    // 24 are the segment's bounds (min / max), rebuilt around the rotated box (its 8 corners; under a yaw the y range is the
    // stored one moved by position y).
    for (const auto& source : object.rails) {
        if (source.native.size() < 28 || (source.native.size() - 28) % 120 != 0) continue;
        SkateRail rail = source;
        rail.name = "object:" + std::string(instance) + "/" + source.name;
        const auto word = [&](std::size_t segment, std::size_t w) { return rail.native.data() + 28 + segment * 120 + w * 4; };
        const auto get = [&](std::size_t segment, std::size_t w) {
            std::array<float, 3> v{};
            for (std::size_t k = 0; k < 3; ++k) std::memcpy(&v[k], word(segment, w + k), 4);
            return v;
        };
        const auto set = [&](std::size_t segment, std::size_t w, const std::array<float, 3>& v) {
            for (std::size_t k = 0; k < 3; ++k) std::memcpy(word(segment, w + k), &v[k], 4);
        };
        for (std::size_t segment = 0; segment < (rail.native.size() - 28) / 120; ++segment) {
            for (const std::size_t w : {0u, 4u, 8u}) set(segment, w, rotate(get(segment, w).data()));
            set(segment, 12, place(get(segment, 12).data()));
            const auto low = get(segment, 20), high = get(segment, 24);
            std::array<float, 3> lo{INFINITY, INFINITY, INFINITY}, hi{-INFINITY, -INFINITY, -INFINITY};
            for (const float x : {low[0], high[0]})
                for (const float y : {low[1], high[1]})
                    for (const float z : {low[2], high[2]}) {
                        const float corner[3]{x, y, z};
                        const auto p = place(corner);
                        for (std::size_t k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], p[k]); hi[k] = std::max(hi[k], p[k]); }
                    }
            set(segment, 20, lo);
            set(segment, 24, hi);
        }
        map.rails.push_back(std::move(rail));
    }
    return world;
}
} // namespace

std::vector<SkateCollision> merge_skate_object(SkateMap& map, const SkateMap& object, std::array<float, 3> position, float yaw,
                                               std::string_view instance, std::optional<std::array<float, 3>> tint) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const auto rotate = [&](const float* v) { return std::array<float, 3>{c * v[0] + s * v[2], v[1], -s * v[0] + c * v[2]}; };
    return merge_placed(map, object, position, rotate, instance, tint);
}

std::vector<SkateCollision> merge_skate_object(SkateMap& map, const SkateMap& object, std::array<float, 3> position,
                                               const std::array<std::array<float, 3>, 3>& rotation, std::string_view instance,
                                               std::optional<std::array<float, 3>> tint) {
    const auto rotate = [&](const float* v) {
        std::array<float, 3> r{};
        for (std::size_t k = 0; k < 3; ++k) r[k] = v[0] * rotation[0][k] + v[1] * rotation[1][k] + v[2] * rotation[2][k];
        return r;
    };
    return merge_placed(map, object, position, rotate, instance, tint);
}

std::array<std::array<float, 3>, 3> park_piece_rotation(std::array<float, 4> q) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{{1.f - 2.f * (y * y + z * z), 2.f * (x * y + w * z), 2.f * (x * z - w * y)},
             {2.f * (x * y - w * z), 1.f - 2.f * (x * x + z * z), 2.f * (y * z + w * x)},
             {2.f * (x * z + w * y), 2.f * (y * z - w * x), 1.f - 2.f * (x * x + y * y)}}};
}

} // namespace skate3::assets
