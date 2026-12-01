// TU3 camera fat-line world query (Rust: skate-game/src/camera/world_query.rs over skate-core triangle_query / triangle_sweep*).
// A line segment of the given radius is swept against every candidate world triangle (thin ray when the radius is 0, otherwise the
// rounded-triangle sweep: face, vertex/edge feature walk). The first lowest-fraction hit in triangle order wins.
#pragma once
#include "skate3/collision.hpp"
#include <array>
#include <cstdint>
#include <optional>

namespace skate3::research {
struct FatLineHit {
    float fraction = 0.f;   // 0..1 along start -> end
    Vec3 position{}, normal{};
    std::uint32_t triangle = 0;
};
// Plain-float port of the recovered dispatcher (82ADF5D8): thin_triangle, sweep (82ADEB70), closest feature (82ADE8B8), feature walk
// (82ADF008..82ADF5BC) and the sphere/cylinder roots (82ADDB48/82ADA3E0).
std::optional<FatLineHit> fat_line_query(const CollisionWorld& world, Vec3 start, Vec3 end, float radius);
// ==== water ==== A line query's 4-word surface mask (the 16 bytes AddLine 8276DA88 copies to the ClusteredMeshLineTest +48;
// RECOVERED): the line kernel 827719B8 (82771B60..82771BC4) drops a triangle hit when the bit of its audio id (packed surface & 0x7F:
// word id >> 5, bit id & 31) or of its physics type ((surface >> 7) & 31: word 3) is set. The camera positioner's
// CameraCollisionQueryServer (built in CreateCameraManInstances 82DF6590: +0x10..+0x1C = 0, 0, 0, 0x1000) passes it with every line
// (82DF30C0 / 82DF31C0), so the camera ignores water (type 12); the DropPredictor (GatherDrops 82DF8B70) passes none.
using LineSurfaceMask = std::array<std::uint32_t, 4>;
inline constexpr LineSurfaceMask kCameraPositionerSurfaceMask{0u, 0u, 0u, 0x1000u};
bool line_surface_masked(const LineSurfaceMask& mask, std::uint16_t packed_surface);
std::optional<FatLineHit> fat_line_query(const CollisionWorld& world, Vec3 start, Vec3 end, float radius, const LineSurfaceMask* mask);
// The single-triangle kernel (testable without a world); `hit` receives fraction/position/normal on success.
bool triangle_segment(FatLineHit& hit, Vec3 start, Vec3 direction, const std::array<Vec3, 3>& vertices, float line_radius, float triangle_fatness);
} // namespace skate3::research
