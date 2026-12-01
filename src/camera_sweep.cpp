#include "skate3/camera_sweep.hpp"
#include <algorithm>
#include <bit>
#include <cmath>

namespace skate3::research {
namespace {
constexpr float kMinReciprocal = 1.1754944e-38f * 1.f; // literal 8212BF74 = 0x00200000
float f32(std::uint32_t bits) { return std::bit_cast<float>(bits); }
Vec3 sub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 add(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 scale(Vec3 v, float s) { return {v.x * s, v.y * s, v.z * s}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 madd(Vec3 a, float s, Vec3 b) { return {std::fma(a.x, s, b.x), std::fma(a.y, s, b.y), std::fma(a.z, s, b.z)}; }
Vec3 cross(Vec3 a, Vec3 b) { return {std::fma(-a.z, b.y, a.y * b.z), std::fma(-a.x, b.z, a.z * b.x), std::fma(-a.y, b.x, a.x * b.y)}; }
float inverse_length(float squared) { return 1.f / std::sqrt(squared); }
float l1(Vec3 v) { return (std::fabs(v.y) + std::fabs(v.z)) + std::fabs(v.x); }
float min_reciprocal() { return f32(0x00200000u); }

struct Hit { Vec3 position{}, normal{}; float fraction = 0.f; float parameter[3]{}; };

// Zero-total-radius branch (thin_triangle): a ray against the triangle with the recovered tolerances.
bool thin_triangle(Hit& out, Vec3 start, Vec3 direction, const std::array<Vec3, 3>& v) {
    const Vec3 a = v[0], b = v[1], c = v[2];
    const Vec3 ac = sub(c, a), ab = sub(b, a);
    const Vec3 perpendicular = cross(direction, ac);
    const float determinant = dot(ab, perpendicular);
    if (!(determinant > f32(0x322bcc77u))) return false;
    const Vec3 from_a = sub(start, a);
    const float lower = determinant * f32(0xb727c5acu);
    const float upper = determinant - lower;
    const float u = dot(from_a, perpendicular);
    if (u < lower || u > upper) return false;
    const Vec3 perp2 = cross(from_a, ab);
    const float vv = dot(direction, perp2);
    if (vv < lower || vv + u > upper) return false;
    const float distance = dot(ac, perp2);
    if (distance < lower || distance > upper) return false;
    const float inverse = 1.f / determinant;
    const float fraction = distance * inverse;
    const Vec3 normal = cross(sub(a, b), sub(a, c));
    out.position = madd(direction, fraction, start);
    out.normal = scale(normal, inverse_length(dot(normal, normal)));
    out.fraction = fraction;
    out.parameter[0] = u * inverse; out.parameter[1] = vv * inverse; out.parameter[2] = 0.f;
    return true;
}

struct Closest { Vec3 point{}; unsigned region = 0; float u = 0.f, v = 0.f; };
Closest closest_feature(Vec3 point, const std::array<Vec3, 3>& verts) {
    const Vec3 origin = verts[0], b = verts[1], c = verts[2];
    const Vec3 edge_b = sub(b, origin), edge_c = sub(c, origin), toward_origin = sub(origin, point);
    const float bb = dot(edge_b, edge_b), cc = dot(edge_c, edge_c), bc = dot(edge_b, edge_c), bp = dot(edge_b, toward_origin), cp = dot(edge_c, toward_origin);
    const float determinant = std::fma(cc, bb, -(bc * bc));
    const float u_numerator = std::fma(cp, bc, -(bp * cc)), v_numerator = std::fma(bp, bc, -(cp * bb));
    const float opposite = std::fma(-bc, 2.f, bb) + cc;
    unsigned feature;
    if (determinant < min_reciprocal()) {
        if (bb > cc) feature = bb > opposite ? 0u : 2u;
        else feature = cc > opposite ? 1u : 2u;
    } else if (u_numerator + v_numerator > determinant) {
        if (u_numerator < 0.f) feature = (cp + cc < bp + bc) ? 1u : 2u;
        else if (v_numerator < 0.f) feature = (bp + bb < cp + bc) ? 0u : 2u;
        else feature = 2u;
    } else if (u_numerator < 0.f) feature = (-cp > 0.f) ? 1u : 0u;
    else if (v_numerator < 0.f) feature = (-bp > 0.f) ? 0u : 1u;
    else feature = 3u;
    float u, v; unsigned region;
    switch (feature) {
    case 0:
        if (!(bp < 0.f)) { u = 0.f; v = 0.f; region = 0; }
        else if (!(-bp < bb)) { u = 1.f; v = 0.f; region = 1; }
        else { u = -(bp / bb); v = 0.f; region = 3; }
        break;
    case 1:
        if (!(cp < 0.f)) { u = 0.f; v = 0.f; region = 0; }
        else if (!(-cp < cc)) { u = 0.f; v = 1.f; region = 2; }
        else { u = 0.f; v = -(cp / cc); region = 4; }
        break;
    case 2: {
        const float numerator = ((cp + cc) - bc) - bp;
        if (!(numerator > 0.f)) { u = 0.f; v = 1.f; region = 2; }
        else if (!(numerator < opposite)) { u = 1.f; v = 0.f; region = 1; }
        else { u = numerator / opposite; v = 1.f - u; region = 5; }
        break;
    }
    default: { const float inverse = 1.f / determinant; u = inverse * u_numerator; v = inverse * v_numerator; region = 6; break; }
    }
    return {madd(edge_c, v, madd(edge_b, u, origin)), region, u, v};
}

struct Fraction { float numerator, denominator; float value() const { return numerator / denominator; } bool before(const Fraction& o) const { return numerator * o.denominator < o.numerator * denominator; } };
enum class RootKind { Away, Miss, Hit };
struct Root { RootKind kind; Fraction fraction{0.f, 1.f}; };

Root sphere_root(Vec3 start, Vec3 delta, Vec3 center, float radius) {
    const Vec3 toward = sub(center, start);
    const float radius_squared = radius * radius;
    if (dot(toward, toward) < radius_squared) return {RootKind::Hit, {0.f, 1.f}};
    const float approach = dot(toward, delta);
    if (!(approach > 0.f)) return {RootKind::Away, {}};
    const float delta_squared = dot(delta, delta);
    const Vec3 perpendicular = cross(toward, delta);
    const float discriminant = std::fma(delta_squared, radius_squared, -dot(perpendicular, perpendicular));
    if (discriminant < 0.f) return {RootKind::Miss, {}};
    const float overrun = approach - delta_squared;
    if (overrun > 0.f && overrun * overrun > discriminant) return {RootKind::Miss, {}};
    return {RootKind::Hit, {approach - std::sqrt(discriminant), delta_squared}};
}
Root cylinder_root(Vec3 start, Vec3 delta, Vec3 origin, Vec3 edge, float radius) {
    const Vec3 perpendicular = cross(sub(origin, start), edge);
    const float distance_squared = dot(perpendicular, perpendicular);
    const float radius_squared = (dot(edge, edge) * radius) * radius;
    if (distance_squared < radius_squared) return {RootKind::Hit, {0.f, 1.f}};
    const Vec3 delta_perpendicular = cross(delta, edge);
    const float approach = dot(perpendicular, delta_perpendicular);
    if (!(approach > 0.f)) return {RootKind::Away, {}};
    const float delta_squared = dot(delta_perpendicular, delta_perpendicular);
    const float residual = std::fma(approach, approach, -(delta_squared * distance_squared));
    const float discriminant = std::fma(delta_squared, radius_squared, residual);
    if (discriminant < 0.f) return {RootKind::Miss, {}};
    const float overrun = approach - delta_squared;
    if (!(overrun < 0.f) && !(overrun * overrun < discriminant)) return {RootKind::Miss, {}};
    return {RootKind::Hit, {approach - std::sqrt(discriminant), delta_squared}};
}
bool replaces(const Fraction* hit, const Fraction& candidate) {
    return candidate.denominator > min_reciprocal() && candidate.numerator > 0.f && (!hit || !hit->before(candidate));
}
void advance_fraction(Hit& r, float fraction) { r.fraction = std::fma(1.f - r.fraction, fraction, r.fraction); }
float inverse_radius(float radius) { return 1.f / radius; }

bool walk(Hit& result, Vec3 start, Vec3 delta, const std::array<Vec3, 3>& vertices, const Closest& closest, float radius) {
    unsigned region = closest.region;
    Vec3 vertex = closest.point;
    for (int step = 0; step < 5; ++step) {
        float fraction;
        if (region <= 2) {
            const Root r = sphere_root(start, delta, vertex, radius);
            if (r.kind == RootKind::Away) return false;
            Fraction best{}; bool have = r.kind == RootKind::Hit; if (have) best = r.fraction;
            Vec3 adjacent[2];
            if (region == 0) { adjacent[0] = sub(vertices[1], vertices[0]); adjacent[1] = sub(vertices[2], vertices[0]); }
            else if (region == 1) { adjacent[0] = sub(vertices[0], vertices[1]); adjacent[1] = sub(vertices[2], vertices[1]); }
            else { adjacent[0] = sub(vertices[0], vertices[2]); adjacent[1] = sub(vertices[1], vertices[2]); }
            unsigned next_region = region;
            for (int index = 0; index < 2; ++index) {
                const Fraction candidate{dot(sub(vertex, start), adjacent[index]), dot(delta, adjacent[index])};
                if (replaces(have ? &best : nullptr, candidate)) { best = candidate; have = true; next_region = (region + (index == 0 ? 6u : 9u)) / 2u; }
            }
            if (!have) return false;
            fraction = best.value();
            if (next_region <= 2) {
                advance_fraction(result, fraction);
                result.position = madd(delta, fraction, start);
                result.normal = scale(sub(result.position, vertex), inverse_radius(radius));
                result.parameter[0] = region == 1 ? 1.f : 0.f; result.parameter[1] = region == 2 ? 1.f : 0.f; result.parameter[2] = 0.f;
                return true;
            }
            region = next_region;
        } else {
            Vec3 origin, edge;
            if (region == 3) { origin = vertices[0]; edge = sub(vertices[1], vertices[0]); }
            else if (region == 4) { origin = vertices[0]; edge = sub(vertices[2], vertices[0]); }
            else { origin = vertices[1]; edge = sub(vertices[2], vertices[1]); }
            vertex = origin;
            const Root r = cylinder_root(start, delta, origin, edge, radius);
            if (r.kind == RootKind::Away) return false;
            Fraction best{}; bool have = r.kind == RootKind::Hit; if (have) best = r.fraction;
            const Vec3 end = add(origin, edge);
            const Fraction forward{dot(sub(end, start), edge), dot(delta, edge)};
            const Fraction backward{dot(sub(start, origin), edge), -forward.denominator};
            if (replaces(have ? &best : nullptr, forward)) { best = forward; have = true; vertex = end; region /= 2; }
            else if (replaces(have ? &best : nullptr, backward)) { best = backward; have = true; region = (region - 3) / 2; }
            if (!have) return false;
            fraction = best.value();
            if (region > 2) {
                advance_fraction(result, fraction);
                result.position = madd(delta, fraction, start);
                const float along = dot(sub(result.position, origin), edge) * (1.f / dot(edge, edge));
                const Vec3 nearest = madd(edge, along, origin);
                result.normal = scale(sub(result.position, nearest), inverse_radius(radius));
                if (region == 3) { result.parameter[0] = along; result.parameter[1] = 0.f; }
                else if (region == 4) { result.parameter[0] = 0.f; result.parameter[1] = along; }
                else { result.parameter[0] = 1.f - along; result.parameter[1] = along; }
                result.parameter[2] = 0.f;
                return true;
            }
        }
        advance_fraction(result, fraction);
        start = madd(delta, fraction, start);
        delta = scale(delta, 1.f - fraction);
        if (fraction > 1.f) return false;
    }
    return true; // the source returns success after its fifth transition with position/normal untouched
}

// Rounded triangle query 82ADEB70.
bool sweep(Hit& result, Vec3 start, Vec3 delta, const std::array<Vec3, 3>& vertices, float radius) {
    result.fraction = 0.f;
    const Vec3 a = vertices[0], b = vertices[1], c = vertices[2];
    const Vec3 ab = sub(b, a), ac = sub(c, a);
    Vec3 from_a = sub(start, a);
    const Vec3 cross_ac = cross(delta, ac);
    float determinant = dot(ab, cross_ac), side = 1.f;
    if (determinant < 0.f) { side = -1.f; determinant = -determinant; }
    if (dot(result.normal, from_a) * side < -radius) return false;
    const float u = dot(from_a, cross_ac) * side;
    const float u_margin = l1(cross_ac) * radius;
    if (u < -u_margin || u > u_margin + determinant) return false;
    const Vec3 cross_ab = cross(ab, delta);
    const float v = dot(from_a, cross_ab) * side;
    const float v_margin = l1(cross_ab) * radius;
    if (v < -v_margin || v > v_margin + determinant || v + u > (u_margin + v_margin) + determinant) return false;
    if (determinant > min_reciprocal()) {
        const Vec3 offset = sub(from_a, scale(result.normal, side * radius));
        const float distance = -(dot(offset, cross(ac, ab)) * side);
        if (distance > determinant) return false;
        if (!(distance < 0.f)) {
            const float inverse = 1.f / determinant;
            result.fraction = inverse * distance;
            const float u2 = dot(offset, cross_ac) * side;
            if (!(u2 < 0.f) && !(u2 > determinant)) {
                const float v2 = dot(offset, cross_ab) * side;
                if (!(v2 < 0.f) && !(v2 + u2 > determinant)) {
                    result.position = madd(delta, result.fraction, start);
                    result.normal = scale(result.normal, side);
                    result.parameter[0] = inverse * u2; result.parameter[1] = inverse * v2; result.parameter[2] = 0.f;
                    return true;
                }
            }
            from_a = madd(delta, result.fraction, from_a);
            delta = scale(delta, 1.f - result.fraction);
        }
    }
    const Vec3 point = add(from_a, a);
    const Closest feature = closest_feature(point, vertices);
    const Vec3 separation = sub(point, feature.point);
    const float squared = dot(separation, separation);
    const float penetration = std::fma(radius, radius, -squared);
    if (penetration > 0.f) {
        result.position = point;
        if (squared > 0.f) result.normal = scale(separation, 1.f / std::sqrt(squared));
        result.parameter[0] = feature.u; result.parameter[1] = feature.v; result.parameter[2] = penetration;
        return true;
    }
    if (feature.region == 6) {
        result.position = point;
        if (determinant < 0.f) result.normal = scale(result.normal, -1.f);
        result.parameter[0] = feature.u; result.parameter[1] = feature.v; result.parameter[2] = 0.f;
        return true;
    }
    return walk(result, point, delta, vertices, feature, radius);
}
} // namespace

bool triangle_segment(FatLineHit& out, Vec3 start, Vec3 direction, const std::array<Vec3, 3>& vertices, float line_radius, float triangle_fatness) {
    const float radius = line_radius + triangle_fatness;
    Hit hit;
    if (radius == 0.f) {
        if (!thin_triangle(hit, start, direction, vertices)) return false;
    } else {
        const Vec3 normal = cross(sub(vertices[0], vertices[1]), sub(vertices[0], vertices[2]));
        hit.normal = scale(normal, inverse_length(dot(normal, normal)));
        if (!sweep(hit, start, direction, vertices, radius)) return false;
        hit.position = sub(hit.position, scale(hit.normal, line_radius));
    }
    out.fraction = hit.fraction; out.position = hit.position; out.normal = hit.normal;
    return true;
}

bool line_surface_masked(const LineSurfaceMask& mask, std::uint16_t packed_surface) {
    const std::uint32_t audio = packed_surface & 0x7Fu, physics = (packed_surface >> 7) & 31u;
    return (mask[audio >> 5] & (1u << (audio & 31u))) != 0u || (mask[3] & (1u << physics)) != 0u;
}
std::optional<FatLineHit> fat_line_query(const CollisionWorld& world, Vec3 start, Vec3 end, float radius) {
    return fat_line_query(world, start, end, radius, nullptr);
}
std::optional<FatLineHit> fat_line_query(const CollisionWorld& world, Vec3 start, Vec3 end, float radius, const LineSurfaceMask* mask) {
    if (!std::isfinite(radius) || radius < 0.f) return std::nullopt;
    const Vec3 delta = sub(end, start);
    const float span = std::max({std::fabs(delta.x), std::fabs(delta.y), std::fabs(delta.z)});
    const float margin = radius + span * f32(0x3727c5acu) + 1e-3f;
    const Vec3 lo{std::min(start.x, end.x) - margin, std::min(start.y, end.y) - margin, std::min(start.z, end.z) - margin};
    const Vec3 hi{std::max(start.x, end.x) + margin, std::max(start.y, end.y) + margin, std::max(start.z, end.z) + margin};
    float best = 3.4028235e38f;
    std::optional<FatLineHit> result;
    const auto& triangles = world.asset().triangles;
    for (const std::uint32_t index : world.query_bounds(lo, hi)) {
        const Triangle& t = triangles[index];
        FatLineHit hit;
        if (!triangle_segment(hit, start, delta, t.points, radius, 0.f)) continue;
        if (mask && line_surface_masked(*mask, t.surface)) continue; // 82771B60: the mask test follows the hit
        float f = -hit.fraction >= 0.f ? 0.f : hit.fraction;
        f = 1.f - f >= 0.f ? f : 1.f;
        if (f < best) { best = f; hit.fraction = f; hit.triangle = index; result = hit; }
    }
    return result;
}
} // namespace skate3::research
