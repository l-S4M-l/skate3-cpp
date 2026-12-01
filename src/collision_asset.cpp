#include "skate3/collision.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace skate3 {
namespace {
struct Reader {
    std::span<const std::uint8_t> data;
    std::size_t at{};
    std::span<const std::uint8_t> take(std::size_t size) {
        if (at > data.size() || size > data.size() - at) throw std::runtime_error("Truncated collision asset");
        const auto result = data.subspan(at, size); at += size; return result;
    }
    std::uint8_t byte() { return take(1)[0]; }
    std::uint16_t u16le() { const auto s = take(2); return static_cast<std::uint16_t>(s[0] | (s[1] << 8)); }
    std::uint32_t u32le() {
        const auto s = take(4); return std::uint32_t(s[0]) | (std::uint32_t(s[1]) << 8) | (std::uint32_t(s[2]) << 16) | (std::uint32_t(s[3]) << 24);
    }
    std::uint64_t u64le() { const auto low = u32le(); return low | (std::uint64_t(u32le()) << 32); }
    float f32le() { const auto f = std::bit_cast<float>(u32le()); if (!std::isfinite(f)) throw std::runtime_error("Nonfinite scene metadata"); return f; }
    std::string string() {
        const auto size = u32le(); if (size == 0 || size > 4096) throw std::runtime_error("Invalid collision name length");
        const auto s = take(size); return {reinterpret_cast<const char*>(s.data()), s.size()};
    }
};
std::span<const std::uint8_t> slice(std::span<const std::uint8_t> bytes, std::size_t offset, std::size_t size) {
    Reader r{bytes, offset}; return r.take(size);
}
std::uint16_t be16(std::span<const std::uint8_t> d, std::size_t at) {
    auto s = slice(d, at, 2); return static_cast<std::uint16_t>((s[0] << 8) | s[1]);
}
std::uint32_t be32(std::span<const std::uint8_t> d, std::size_t at) {
    auto s = slice(d, at, 4); return (std::uint32_t(s[0]) << 24) | (std::uint32_t(s[1]) << 16) | (std::uint32_t(s[2]) << 8) | s[3];
}
std::uint16_t unit_id(Reader& r, std::uint8_t width) {
    if (width == 1) return r.byte();
    if (width == 2) return r.u16le();
    throw std::runtime_error("Unsupported RWCM unit ID width");
}
void cluster(std::span<const std::uint8_t> data, float granularity, std::uint8_t group_width,
             std::uint8_t surface_width, bool one_sided, std::uint32_t mesh_index,
             std::uint32_t cluster_index, std::vector<Triangle>& out) {
    slice(data, 0, 16);
    const auto unit_count = be16(data, 0);
    const auto unit_start = (std::size_t(be16(data, 4)) + 1) * 16;
    Reader units{slice(data, unit_start, be16(data, 2))};
    const auto vertex_data = slice(data, 0, unit_start);
    std::vector<Vec3> vertices;
    for (std::uint32_t i = 0; i < data[10]; ++i) {
        std::array<float, 3> p{};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            switch (data[12]) {
            case 0: p[axis] = std::bit_cast<float>(be32(vertex_data, 16 + i * 16 + axis * 4)); break;
            case 1: p[axis] = decode_offset_vertex(std::bit_cast<std::int32_t>(be32(vertex_data, 16 + axis * 4)), be16(vertex_data, 28 + i * 6 + axis * 2), granularity); break;
            case 2: p[axis] = static_cast<float>(std::bit_cast<std::int32_t>(be32(vertex_data, 16 + i * 12 + axis * 4))) * granularity; break;
            default: throw std::runtime_error("Unsupported RWCM vertex compression");
            }
            if (!std::isfinite(p[axis])) throw std::runtime_error("Nonfinite RWCM vertex");
        }
        vertices.push_back({p[0], p[1], p[2]});
    }
    for (std::uint32_t i = 0; i < unit_count; ++i) {
        const auto flags = units.byte();
        if ((flags & 15) != 1) throw std::runtime_error("Unsupported RWCM unit: expected triangle");
        Triangle triangle;
        triangle.mesh = mesh_index; triangle.cluster = cluster_index; triangle.unit = i;
        triangle.one_sided = one_sided;
        for (auto& point : triangle.points) {
            const auto index = units.byte();
            if (index >= vertices.size()) throw std::runtime_error("RWCM vertex index out of range");
            point = vertices[index];
        }
        triangle.has_edges = (flags & 0x20) != 0;
        if (triangle.has_edges) for (auto& edge : triangle.edges) edge = units.byte();
        if ((flags & 0x40) != 0) triangle.group = unit_id(units, group_width);
        triangle.has_surface = (flags & 0x80) != 0;
        if (triangle.has_surface) triangle.surface = unit_id(units, surface_width);
        out.push_back(triangle);
    }
    if (units.at != units.data.size()) throw std::runtime_error("Trailing RWCM unit data");
}
void mesh(std::span<const std::uint8_t> data, std::uint32_t mesh_index, CollisionAsset& result, DecodeOptions options) {
    slice(data, 0, 96);
    const auto size = be32(data, 80);
    if (size < 96 || size > data.size()) throw std::runtime_error("Invalid RWCM mesh size");
    data = data.first(size);
    const auto table = be32(data, 52), count = be32(data, 64);
    const auto granularity = std::bit_cast<float>(be32(data, 56));
    if (!std::isfinite(granularity) || granularity <= 0) throw std::runtime_error("Invalid RWCM granularity");
    if (table < 96 || count == 0 || count > data.size() / 4) throw std::runtime_error("Invalid RWCM cluster table");
    slice(data, table, std::size_t(count) * 4);
    std::size_t previous_end = std::size_t(table) + std::size_t(count) * 4;
    const auto first = result.triangles.size();
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto offset = be32(data, table + std::size_t(i) * 4);
        if (offset < previous_end) throw std::runtime_error("Overlapping RWCM clusters");
        const auto bytes = be16(data, std::size_t(offset) + 8);
        if (bytes < 16) throw std::runtime_error("Invalid RWCM cluster size");
        cluster(slice(data, offset, bytes), granularity, data[62], data[63], (be16(data, 60) & 0x10) != 0, mesh_index, i, result.triangles);
        previous_end = std::size_t(offset) + bytes;
    }
    if (result.triangles.size() - first != be32(data, 40)) throw std::runtime_error("RWCM triangle count mismatch");
    if (!options.include_surfaceless_meshes && std::none_of(result.triangles.begin() + static_cast<std::ptrdiff_t>(first), result.triangles.end(), [](const auto& t) { return t.has_surface; })) {
        result.triangles.resize(first); ++result.filtered_meshes;
    }
}
}
float decode_offset_vertex(std::int32_t base, std::uint16_t offset, float granularity) {
    const auto sum = std::int64_t(base) + offset;
    const auto integer = static_cast<std::int32_t>(std::clamp(sum, std::int64_t(std::numeric_limits<std::int32_t>::min()), std::int64_t(std::numeric_limits<std::int32_t>::max())));
    return static_cast<float>(integer) * granularity;
}
std::uint64_t collision_fingerprint(std::span<const Triangle> triangles) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    auto byte = [&](std::uint8_t value) { hash ^= value; hash *= 0x100000001b3ull; };
    for (const auto& t : triangles) {
        for (auto p : t.points) for (float lane : {p.x,p.y,p.z}) {
            const auto bits = std::bit_cast<std::uint32_t>(lane);
            for (std::uint32_t shift = 0; shift < 32; shift += 8) byte(static_cast<std::uint8_t>(bits >> shift));
        }
        for (auto e : t.edges) byte(e);
        for (auto id : {t.surface,t.group}) { byte(static_cast<std::uint8_t>(id)); byte(static_cast<std::uint8_t>(id >> 8)); }
        byte(t.has_edges ? 1u : 0u); byte(t.has_surface ? 1u : 0u); byte(t.one_sided ? 1u : 0u);
    }
    return hash;
}
CollisionAsset decode_rwcmset(std::span<const std::uint8_t> bytes, DecodeOptions options) {
    Reader r{bytes}; const auto magic = r.take(8);
    if (std::string_view(reinterpret_cast<const char*>(magic.data()), 8) != "RWCMSET1") throw std::runtime_error("Invalid RWCMSET1 magic");
    const auto count = r.u32le();
    if (count == 0 || count > bytes.size() / 105) throw std::runtime_error("Invalid RWCM mesh count");
    CollisionAsset result;
    for (std::uint32_t i = 0; i < count; ++i) {
        result.mesh_names.push_back(r.string());
        const auto size = r.u32le();
        mesh(r.take(size), i, result, options);
    }
    if (r.at != bytes.size()) throw std::runtime_error("Trailing RWCM archive data");
    return result;
}
CollisionAsset load_collision_asset(const std::filesystem::path& path, DecodeOptions options) {
    const auto size = skate3::io::file_size(path);
    if (size > 1024ull * 1024 * 1024) throw std::runtime_error("Collision package exceeds 1 GiB limit");
    skate3::io::ifstream file(path, std::ios::binary);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) throw std::runtime_error("Cannot read collision package");
    Reader r{bytes}; const auto magic = r.take(8);
    if (std::string_view(reinterpret_cast<const char*>(magic.data()), 8) != "SK3COL01" || r.u32le() != 1) throw std::runtime_error("Unsupported collision bridge format");
    const auto name = r.string();
    const Vec3 spawn{r.f32le(), r.f32le(), r.f32le()}; const float heading = r.f32le();
    const auto payload_size = r.u64le(), expected_triangles = r.u64le();
    if (payload_size > bytes.size() - r.at) throw std::runtime_error("Collision payload length out of range");
    auto result = decode_rwcmset(r.take(static_cast<std::size_t>(payload_size)), options);
    if (r.at != bytes.size()) throw std::runtime_error("Trailing collision bridge data");
    if (!options.include_surfaceless_meshes && result.triangles.size() != expected_triangles) throw std::runtime_error("C++ collision decode differs from reference triangle count");
    result.name = name; result.spawn = spawn; result.heading = heading;
    return result;
}
}
