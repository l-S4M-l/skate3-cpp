#pragma once
// TU3 off-board contact toolkit (OffboardGroundAnalyzer 82D81068 / 82D811C8) and the Ground
// geometry query submission for the deck viewer, ported one to one from the Rust reference
// (read only):
//   skate-core player/offboard/contact_toolkit.rs + contact_toolkit/
//     probes.rs        descriptors 82D856C8, query geometry 82D811C8 (ProbeLayout::stock/prepare)
//     prefix.rs        the 184-byte prefix 82D31040 (ContactPrefix in offboard_types.hpp;
//                      consume_support is the free function contact_toolkit::consume_support)
//     samples.rs       contact projection / classification 82D81F80
//     collection.rs    authored-edge / secondary-line merge, primary lines 82D81610
//                      (folded angle 8296EBB0 + 82E09C80)
//     infill.rs        contact-list infill 82D82498, normal correction 82D82940 / 82D82AF0
//     profile.rs       profile cleanup 82D830A8, segment construction 82D83438
//     candidate.rs     candidate record 82D82380, approaches 82D84D38 / 82D85070
//     generation.rs    rising / falling candidate production 82D837C8
//     classification.rs slope classification, three-sample acceptance 82D848D0
//     publication.rs   lookahead, candidate selection and prefix publication 82D84060
//     analyzer_math.rs 82E0A060 / 82E0A258 / 82D85C48, tangent 8252D980
//     sweep.rs         the toolkit's zero-acceleration subset of 82770910 / 8276C558,
//                      landing normal 82771018
//     contact_toolkit.rs Owner (submission 316, readiness 320, refresh order 82D81610)
//   skate-core physics/board_world.rs + board_world/{broadphase,query_index,query_metadata}.rs:
//     the query subset of BoardWorld (authored query metadata, mesh pools, ZIP broadphase:
//     line_candidate_bounds / line_candidates / candidate_mesh_indices) and
//     WorldTriangle::from_vertices validation (82AC75B8 triangle_from_volume)
//   skate-game (crate-private there):
//     skate_world.rs retail_collision_world (the RWCM cluster-run query meshes)
//     physics/offboard/contact_toolkit/world.rs StaticScene (82770B40 / 82771D08 traversal,
//       82770E00 / 82772028 nearby, 82761698 triangle/box SAT, Scene::execute, edges,
//       Air lines 82C20728 / 82764AB0, accelerated trajectory 82764CF8 / 8276EE88)
//     physics/offboard/ground_query.rs + ground_query/{world,lines,edges,transform}.rs
//       (82764AB0, 82770650, 82C1EAD8, 826C0630, 82ACA4E0)
//     physics/offboard/ground_sync.rs SceneService, physics/offboard/ground_geometry.rs State
//       (Ground Sync submits edge geometry 82C209E4 / 82C20BF0 / 82D321CC; the next PreUpdate
//       consumes it).
// The network / mod solid provider (BoardWorld external queries, network_proxies.solids,
// mod_solid_ground.rs VehicleEdgeCache) is EMPTY in single player: BoardWorld has no external
// queries here and the Ground geometry service always uses PrimaryEdges::normal({}, {}).
// The Ground geometry consume side and its types are the controller slice's
// (offboard_controller.hpp namespace ground_query). The swept-line kernel and the accelerated
// trajectory walk are the existing air_trajectory.* ports (trajectory::triangle_segment,
// trajectory::query_trajectory, the same skate-core functions).
// Arithmetic: four-lane Rust math kept as written (std::fma exactly where the reference uses
// mul_add, W kept where it is kept); HOST estimates reciprocal_estimate = 1/x,
// reciprocal_sqrt::estimate = 1/sqrt(x) with the recovered refinements; Rust f32::min/max
// (NaN-ignoring, first operand on ties), clamp, floor, round_ties_even (std::nearbyint), and
// saturating `as i32`. Errors (Rust Err) are std::runtime_error.
// Differential test: offboard_contacts_vs_rust.cpp (CTest offboard_contacts_vs_rust) against
// research/private/offboard-ref-stage/contacts.
#include "offboard_types.hpp"
#include "offboard_controller.hpp" // ground_query (controller slice)
#include "air_trajectory.hpp"      // trajectory::{QueryRequest, QueryResult, Trajectory, ...}
#include "skate3/anim/stock_collections.hpp"
#include "skate3/collision.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace skate3::viewer::reference::offboard {

// ================================================================ contact_toolkit.rs
namespace contact_toolkit {
using trajectory::QueryRequest;
using trajectory::QueryResult;
using trajectory::Trajectory;

namespace detail {
inline constexpr float f32(std::uint32_t w) { return std::bit_cast<float>(w); }
// contact_toolkit.rs dot / sub / scale / cross / length (four lanes where the Rust maps four).
inline float dot(const Vector& a, const Vector& b) { return dot3(a, b); }
inline Vector sub(const Vector& a, const Vector& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3]}; }
inline Vector scale(const Vector& a, float s) { return {a[0] * s, a[1] * s, a[2] * s, a[3] * s}; }
inline Vector cross(const Vector& a, const Vector& b) {
    return {std::fma(-a[2], b[1], a[1] * b[2]), std::fma(-a[0], b[2], a[2] * b[0]), std::fma(-a[1], b[0], a[0] * b[1]), 0.f};
}
inline float inverse_length(float square) { // reciprocal_sqrt::estimate + two refinements
    float inverse = rsqrt_estimate(square);
    for (int i = 0; i < 2; ++i) inverse = std::fma(inverse * 0.5f, std::fma(-square, inverse * inverse, 1.f), inverse);
    return inverse;
}
inline float length(const Vector& v) {
    const float square = dot(v, v);
    if (square == 0.f) return 0.f;
    return square * inverse_length(square);
}
// Rust f32::min / max: a NaN operand yields the other; on ties the first operand.
inline float min_rs(float a, float b) { return std::isnan(a) ? b : (b < a ? b : a); }
inline float max_rs(float a, float b) { return std::isnan(a) ? b : (b > a ? b : a); }
inline float clamp_rs(float x, float lo, float hi) {
    if (x < lo) x = lo;
    if (x > hi) x = hi;
    return x;
}
// Rust `as i32`: saturating, NaN -> 0.
inline std::int32_t as_i32(float v) {
    if (std::isnan(v)) return 0;
    if (v >= 2147483648.f) return std::numeric_limits<std::int32_t>::max();
    if (v <= -2147483648.f) return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(v);
}
} // namespace detail

// Unit face normal shared by the toolkit's scene adapter and query kernels.
inline Vector triangle_normal(const std::array<Vector, 3>& t) {
    using namespace detail;
    const Vector normal = cross(sub(t[1], t[0]), sub(t[2], t[0]));
    return scale(normal, inverse_length(dot(normal, normal)));
}

struct LineHit {
    Vector position{};
    Vector normal{};
    float fraction{};
    std::uint16_t surface{};
    Frame mesh_frame{IDENTITY};
    std::uint32_t geometry{};
};
// Actual batch results, indexed in submission order, not sorted by distance.
struct QueryResults {
    std::array<QueryResult, 3> trajectories{};
    std::vector<std::optional<LineHit>> lines;
    // Authored static query edges in canonical traversal order, at most forty.
    std::vector<std::array<Vector, 2>> edges;
};

// ---------------------------------------------------------------- probes.rs
struct Input {
    Vector position{};        // toolkit 0
    Vector forward{};         // 16
    Vector up{};              // 32
    Vector right{};           // 48
    Vector velocity{};        // 64
    Vector animation_up{};    // 80
    Vector animation_right{}; // 96
    static Input from_vectors(const std::array<Vector, 7>& v) { return {v[0], v[1], v[2], v[3], v[4], v[5], v[6]}; }
};
struct LineProbe {
    Vector start{};
    Vector end{};
    float radius{};
};
struct Descriptor {
    LineProbe line{};
    std::size_t forward_index{};
    std::optional<std::size_t> reverse_index;
};
struct Batch {
    Input input{};
    std::int32_t matching_group{};
    // Original request mesh184 rejection mask. Not a surface-material mask.
    std::uint32_t mesh_reject_mask{};
    std::array<QueryRequest, 3> trajectories{};
    std::vector<LineProbe> lines;
    std::vector<Descriptor> secondary;
    std::vector<Descriptor> primary;
};
namespace probes_detail {
inline LineProbe probe(float x0, float y0, float z0, float x1, float y1, float z1, float radius) {
    return LineProbe{{x0, y0, z0, 0.f}, {x1, y1, z1, 0.f}, radius};
}
inline LineProbe transform(const LineProbe& line, const std::array<Vector, 4>& frame) {
    const auto point = [&](const Vector& v) {
        Vector out{};
        for (std::size_t i = 0; i < 4; ++i)
            out[i] = std::fma(frame[2][i], v[2], std::fma(frame[1][i], v[1], std::fma(frame[0][i], v[0], frame[3][i])));
        return out;
    };
    return LineProbe{point(line.start), point(line.end), line.radius};
}
} // namespace probes_detail
struct ProbeLayout {
    std::array<LineProbe, 3> trajectories{};
    std::vector<Descriptor> secondary;
    std::vector<Descriptor> primary;

    static ProbeLayout stock() {
        using probes_detail::probe;
        ProbeLayout l;
        // Live TU3 data8303744C = 3f4ccccd (0.8); not a tuned foot height.
        l.trajectories = {probe(0.f, 1.2f, 0.f, 0.f, -0.8f, 0.f, 0.01f), probe(-0.12f, 0.8f, 0.f, -0.17f, -0.2f, 0.f, 0.03f),
                          probe(0.12f, 0.8f, 0.f, 0.17f, -0.2f, 0.f, 0.03f)};
        std::size_t index = 0;
        float z = 0.037500001f;
        for (;;) {
            l.secondary.push_back(Descriptor{probe(0.f, 0.8f, z, 0.f, -0.8f, z, 0.f), index, std::nullopt});
            index += 1;
            z += 0.075000003f;
            if (!(z < 1.7624999f)) break;
        }
        for (int i = 0; i < 12; ++i) {
            // Preserve the source's two products and subtraction.
            const float fraction = static_cast<float>(i) * 0.090909094f;
            const float a = fraction * 0.8f;
            const float b = (1.f - fraction) * 0.8f;
            const float height = a - b;
            const std::optional<std::size_t> reverse_index = height < 0.f ? std::optional<std::size_t>(index + 1) : std::nullopt;
            l.primary.push_back(Descriptor{probe(0.f, height, 0.f, 0.f, height, 1.8f, 0.f), index, reverse_index});
            index += reverse_index ? 2 : 1;
        }
        for (int i = 0; i < 3; ++i) {
            const float height = (static_cast<float>(i) * 2.f + 1.f) * 0.099999994f + 0.8f;
            l.primary.push_back(Descriptor{probe(0.f, height, 0.099999994f, 0.f, height, 1.6999999f, 0.099999994f), index, std::nullopt});
            index += 1;
        }
        return l;
    }
    Batch prepare(const Input& input, std::int32_t matching_group) const {
        const std::array<Vector, 4> surface{input.right, input.up, input.forward, input.position};
        // 82D81298..12E4 computes animation_right x animation_up.
        const std::array<Vector, 4> animated{input.animation_right, input.animation_up,
                                             detail::cross(input.animation_right, input.animation_up), input.position};
        Batch batch;
        batch.input = input;
        batch.matching_group = matching_group;
        batch.mesh_reject_mask = 0x6000;
        for (std::size_t i = 0; i < 3; ++i) {
            const LineProbe line = probes_detail::transform(trajectories[i], i == 0 ? surface : animated);
            QueryRequest& r = batch.trajectories[i];
            r.trajectory.position = line.start;
            r.trajectory.velocity = detail::sub(line.end, line.start);
            r.trajectory.acceleration = {0.f, 0.f, 0.f, 0.f};
            r.trajectory.duration = 1.f;
            r.radius = line.radius;
            r.start_error = 0.f;
            r.end_error = 0.f;
        }
        const auto prepare_list = [&](const std::vector<Descriptor>& descriptors) {
            std::vector<Descriptor> out;
            out.reserve(descriptors.size());
            for (const Descriptor& d : descriptors) {
                const LineProbe line = probes_detail::transform(d.line, surface);
                batch.lines.push_back(line);
                if (d.reverse_index) batch.lines.push_back(LineProbe{line.end, line.start, line.radius});
                out.push_back(Descriptor{line, d.forward_index, d.reverse_index});
            }
            return out;
        };
        batch.secondary = prepare_list(secondary);
        batch.primary = prepare_list(primary);
        return batch;
    }
};

// ---------------------------------------------------------------- analyzer_math.rs
namespace analyzer_math {
inline Vector madd(const Vector& a, float s, const Vector& b) {
    return {std::fma(a[0], s, b[0]), std::fma(a[1], s, b[1]), std::fma(a[2], s, b[2]), std::fma(a[3], s, b[3])};
}
inline float reciprocal(float x) {
    float r = reciprocal_estimate(x);
    for (int i = 0; i < 2; ++i) r = std::fma(r, std::fma(-r, x, 1.f), r);
    return r;
}
inline Vector normalize(const Vector& v, const Vector& fallback) {
    const float l = detail::length(v);
    return l > detail::f32(0x358637bdu) ? detail::scale(v, reciprocal(l)) : fallback;
}
inline std::optional<Vector> plane_segment(const Vector& p, const Vector& n, const Vector& a, const Vector& b) {
    using namespace detail;
    const float da = dot(n, sub(a, p));
    const float db = dot(n, sub(b, p));
    if (da * db >= 0.f) return std::nullopt;
    const float aa = std::fabs(da);
    const float bb = std::fabs(db);
    const float sum = aa + bb;
    return madd(a, bb / sum, scale(b, aa / sum));
}
inline Vector clamp_normal(const Vector& a_in, const Vector& b_in, const Vector& n) {
    using namespace detail;
    const Vector a = normalize(a_in, ZERO);
    const Vector b = normalize(b_in, ZERO);
    const Vector axis = normalize(cross(a, b), ZERO);
    const Vector projected = normalize(sub(n, scale(axis, dot(axis, n))), ZERO);
    if (((dot(axis, axis) * dot(projected, projected)) * dot(a, a)) * dot(b, b) < 0.1f) return n;
    if (dot(cross(a, projected), axis) > 0.f && dot(cross(projected, b), axis) > 0.f) return projected;
    if (dot(projected, a) > dot(projected, b)) return a;
    return b;
}
inline float intersection(const std::array<float, 2>& a, const std::array<float, 2>& b, const std::array<float, 2>& c,
                          const std::array<float, 2>& d) {
    const std::array<float, 2> u{b[0] - a[0], b[1] - a[1]};
    const std::array<float, 2> v{d[0] - c[0], d[1] - c[1]};
    const float denominator = v[1] * u[0] - v[0] * u[1];
    if (std::fabs(denominator) < 0.00001f) return 1e10f;
    return (1.f / denominator) * (v[0] * (a[1] - c[1]) - v[1] * (a[0] - c[0]));
}
inline float tangent(float x) {
    using detail::f32;
    if (x == 0.f) return 0.f;
    const float turns = std::nearbyint(x * f32(0x3f22f983u));
    const float r = std::fma(-turns, f32(0x2e85a309u), std::fma(-turns, f32(0x3fc90fdbu), x));
    const float q = r * r;
    // IDA's VMX operand display is A,B,C: vmaddfp computes A*C+B.
    // 8252DA20..38: denominator degree four, numerator correction degree two.
    float den = std::fma(q, std::fma(q, std::fma(q, std::fma(q, f32(0x3505bba8u), f32(0xb9a37b25u)), f32(0x3cd23cf5u)), f32(0xbeeef582u)), 1.f);
    const float poly = std::fma(q, std::fma(q, f32(0xb795d5b9u), f32(0x3b607415u)), f32(0xbe0895afu));
    float num = std::fma(r, q * poly, r);
    if (std::fabs(r) <= f32(0x39800000u)) {
        num = r;
        den = 1.f;
    }
    if ((detail::as_i32(std::fabs(turns)) & 1) == 0) return num * reciprocal(den);
    return den * reciprocal(-num);
}
} // namespace analyzer_math

// ---------------------------------------------------------------- samples.rs
struct ContactSample {
    Vector position{};
    Vector normal{};
    float forward_distance{};
    float height{};
    std::uint32_t flags{};
    float sort_distance{};
};
struct Samples {
    std::vector<ContactSample> ground; // 10832, capacity 64
    std::vector<ContactSample> other;  // 14944
    std::size_t original_ground_count{}; // 14932
    // 82D81F80. samples.rs keeps its own reciprocal: the same two-step body as analyzer_math's.
    bool insert(const Input& input, const Vector& position, const Vector& normal_in, std::uint32_t category, float sort_override,
                std::uint32_t provenance) {
        using namespace detail;
        const Vector delta = sub(position, input.position);
        const float forward = dot(input.forward, delta);
        const float height = dot(input.up, delta);
        const bool high = height >= 0.79000002f && forward >= 0.f;
        const Vector rejected = sub(normal_in, scale(input.right, dot(normal_in, input.right)));
        const float magnitude = length(rejected);
        const Vector normal = magnitude >= 0.001f ? scale(rejected, analyzer_math::reciprocal(magnitude))
                              : height < 0.f      ? input.forward
                                                  : scale(input.forward, -1.f);
        const bool is_ground = category == 1 || high;
        if ((is_ground && ground.size() == 64) || (!is_ground && forward < 0.f)) return false;
        std::uint32_t flags = provenance == 1 ? 1u : provenance == 2 ? 4u : 0u;
        if (high) flags |= 8;
        if (category == 2) flags |= 0x10;
        const ContactSample sample{position, normal, forward, height, flags, sort_override >= 0.f ? sort_override : forward};
        if (is_ground) {
            ground.push_back(sample);
            original_ground_count = ground.size();
        } else {
            other.push_back(sample);
        }
        return true;
    }
};

// ---------------------------------------------------------------- profile.rs
namespace profile {
struct Segment {
    std::uint32_t kind{};
    Vector start{};
    Vector end{};
    Vector direction{};
    Vector normal{};
    float length{};
};
struct Profile {
    std::vector<Segment> segments;
    std::size_t last_ground{};
};
// Rust slice::sort_by (stable) on partial_cmp(sort_distance).
inline void sort(std::vector<ContactSample>& points) {
    std::stable_sort(points.begin(), points.end(),
                     [](const ContactSample& a, const ContactSample& b) { return a.sort_distance < b.sort_distance; });
}
// 82D830A8: returns (obstruction, active count).
inline std::pair<float, std::size_t> simplify(const Input& input, std::vector<ContactSample>& points) {
    using namespace detail;
    float obstruction = 1e10f;
    if (points.size() < 2) return {obstruction, points.size()};
    std::size_t count = points.size();
    const float removed = points.back().sort_distance + 1.f;
    for (std::size_t i = 1; i < points.size() - 1; ++i) {
        if ((points[i].flags & 8u) != 0) {
            count -= points.size() - 1 - i;
            obstruction = dot(sub(points[i].position, input.position), input.forward);
            break;
        }
        const Vector incoming{points[i].forward_distance - points[i - 1].forward_distance, points[i].height - points[i - 1].height, 0.f, 0.f};
        const Vector outgoing{points[i + 1].forward_distance - points[i].forward_distance, points[i + 1].height - points[i].height, 0.f, 0.f};
        const float a = length(incoming);
        const float b = length(outgoing);
        const bool discard =
            a < 0.02f || b < 0.02f ||
            (!(dot(incoming, outgoing) < 0.f && dot(incoming, input.up) >= 0.f) &&
             length(cross(scale(incoming, analyzer_math::reciprocal(a)), scale(outgoing, analyzer_math::reciprocal(b)))) < 0.05f);
        if (discard) {
            points[i].sort_distance = removed;
            count -= 1;
        }
    }
    sort(points);
    // Native count14928 shrinks, but backing records survive for the later
    // publication scan bounded by retained original count14932.
    return {obstruction, count};
}
// 82D83438.
inline Profile build(const Input& input, std::span<const ContactSample> points) {
    using namespace detail;
    Profile out;
    for (std::size_t k = 0; k + 1 < points.size(); ++k) {
        const Vector start = points[k].position;
        const Vector end = points[k + 1].position;
        const Vector delta = sub(end, start);
        const float distance = length(delta);
        if (distance < 0.0001f) continue;
        const Vector direction = scale(delta, analyzer_math::reciprocal(distance));
        const std::uint32_t kind = std::fabs(dot(input.forward, direction)) > 0.5f ? 0u : dot(input.up, direction) >= 0.f ? 1u : 2u;
        if (kind != 0 && !out.segments.empty() && out.segments.back().kind == kind) {
            Segment& last = out.segments.back();
            last.end = end;
            const Vector joined = sub(end, last.start);
            last.length = length(joined);
            last.direction = scale(joined, analyzer_math::reciprocal(last.length));
            last.normal = analyzer_math::normalize(cross(joined, input.right), input.up);
        } else {
            out.segments.push_back(Segment{kind, start, end, direction, analyzer_math::normalize(cross(delta, input.right), input.up), distance});
            if (kind == 0) out.last_ground = out.segments.size();
        }
    }
    return out;
}
} // namespace profile

// ---------------------------------------------------------------- collection.rs
namespace collection {
// 8296EBB0 followed by 82E09C80. One inverse-sqrt refinement per input.
inline float folded_angle(const Vector& a, const Vector& b) {
    using namespace detail;
    const float aa = dot(a, a);
    const float bb = dot(b, b);
    float angle = 0.f;
    if (aa > f32(0x38d1b717u) && bb > f32(0x38d1b717u)) {
        const auto unit = [](const Vector& v, float square) {
            const float r = rsqrt_estimate(square);
            return scale(v, std::fma(r * 0.5f, std::fma(-square, r * r, 1.f), r));
        };
        angle = reference::native_acos(clamp_rs(dot(unit(a, aa), unit(b, bb)), -1.f, 1.f));
    }
    const float turns = angle * f32(0x3e22f983u);
    const float fraction = turns - std::floor(turns);
    const float signed_angle = (fraction - (fraction > 0.5f ? 1.f : 0.f)) * f32(0x40c90fdbu);
    const float sign = signed_angle <= 0.f ? -1.f : 1.f;
    const float magnitude = signed_angle * sign;
    return sign * (magnitude > 1.5707964f ? magnitude - 3.1415927f : magnitude);
}
// TU3 82D81610: authored-edge / secondary-line merge, then primary lines.
inline Samples collect(const Batch& batch, const ProbeLayout& layout, const QueryResults& results) {
    using namespace detail;
    using analyzer_math::madd;
    const Input& input = batch.input;
    Samples samples;
    const QueryResult& main = results.trajectories[0];
    if (main.valid()) samples.insert(input, main.contact_position, main.landing_normal, 1, -1.f, 0);
    std::vector<std::optional<Vector>> edge_points(batch.secondary.size());
    for (const auto& edge : results.edges) {
        const Vector& start = edge[0];
        const Vector& end = edge[1];
        const Vector delta = sub(end, start);
        if (std::fabs(folded_angle(delta, input.forward)) > 30.f * 0.017453292f) {
            if (const auto point = analyzer_math::plane_segment(input.position, input.right, start, end))
                samples.insert(input, *point, input.up, 2, -1.f, 0);
            continue;
        }
        const float a = dot(sub(start, input.position), input.forward);
        const float b = dot(sub(end, input.position), input.forward);
        const Vector at_origin = madd(delta, a / (a - b), start);
        if (std::fabs(dot(input.right, sub(at_origin, input.position))) > 0.5f) continue;
        const std::size_t n = std::min({layout.secondary.size(), batch.secondary.size(), edge_points.size()});
        for (std::size_t k = 0; k < n; ++k) {
            const Descriptor& local = layout.secondary[k];
            const Descriptor& world = batch.secondary[k];
            std::optional<Vector>& point = edge_points[k];
            const float z = local.line.start[2];
            if (z < min_rs(a, b) || z > max_rs(a, b)) continue;
            const Vector on_edge = madd(delta, (z - a) / (b - a), start);
            const Vector projected = madd(input.up, dot(input.up, sub(on_edge, world.line.start)), world.line.start);
            if (std::fabs(dot(input.right, sub(projected, on_edge))) >= 0.05f) continue;
            if (!point || projected[1] > (*point)[1]) point = projected;
        }
    }
    const std::size_t n = std::min(batch.secondary.size(), edge_points.size());
    for (std::size_t k = 0; k < n; ++k) {
        const std::optional<LineHit>& hit = results.lines.at(batch.secondary[k].forward_index);
        const std::optional<Vector>& edge = edge_points[k];
        if (hit && edge && (*edge)[1] > hit->position[1]) {
            samples.insert(input, *edge, input.up, 1, -1.f, 0);
        } else if (hit) {
            samples.insert(input, hit->position, hit->normal, 1, -1.f, 0);
        } else if (edge) {
            samples.insert(input, *edge, input.up, 1, -1.f, 0);
        }
    }
    for (const Descriptor& descriptor : batch.primary) {
        for (const std::optional<std::size_t> index : {std::optional<std::size_t>(descriptor.forward_index), descriptor.reverse_index}) {
            if (!index) continue;
            if (const std::optional<LineHit>& hit = results.lines.at(*index)) samples.insert(input, hit->position, hit->normal, 0, -1.f, 0);
        }
    }
    profile::sort(samples.ground);
    profile::sort(samples.other);
    return samples;
}
} // namespace collection

// ---------------------------------------------------------------- infill.rs
namespace infill {
// 82D82498.
inline void insert_obstacles(const Input& input, Samples& s) {
    using namespace detail;
    const std::vector<ContactSample> initial = s.ground;
    for (std::size_t k = 0; k + 1 < initial.size(); ++k) {
        const ContactSample a = initial[k];
        const ContactSample b = initial[k + 1];
        float low = min_rs(a.height, b.height);
        float high = max_rs(a.height, b.height);
        std::size_t i = 0;
        while (i < s.other.size()) {
            const ContactSample p = s.other[i];
            if (a.forward_distance > p.forward_distance || p.forward_distance > b.forward_distance) {
                i += 1;
                continue;
            }
            if (low > p.height) {
                s.other[i].flags |= 2;
                i += 1;
                continue;
            }
            if (high > p.height || p.sort_distance < a.sort_distance || p.sort_distance > b.sort_distance) {
                i += 1;
                continue;
            }
            std::size_t minimum = i;
            std::size_t maximum = i;
            s.other[i].flags |= 2;
            i += 1;
            while (i < s.other.size() && std::fabs(p.forward_distance - s.other[i].forward_distance) <= 0.001f) {
                const ContactSample q = s.other[i];
                s.other[i].flags |= 2;
                if (q.height >= high && s.other[minimum].height > q.height) minimum = i;
                if (q.height > s.other[maximum].height) maximum = i;
                i += 1;
            }
            for (const std::size_t index : {minimum, maximum}) s.other[index].flags = (s.other[index].flags & ~2u) | 1u;
            const ContactSample lowest = s.other[minimum];
            s.insert(input, lowest.position, lowest.normal, 1, lowest.sort_distance, 1);
            if (lowest.height > high) {
                low = high;
                high = lowest.height;
            } else if (lowest.height > low) {
                low = lowest.height;
            }
            if (minimum != maximum) {
                const ContactSample q = s.other[maximum];
                s.insert(input, q.position, q.normal, 1, q.sort_distance, 1);
            }
            // 82D82498 advances once more at the outer for-loop increment,
            // after the equal-forward-distance group has already advanced i.
            i += 1;
        }
    }
    profile::sort(s.ground);
}
inline void infill(const Input& input, Samples& s, const ContactSample& a, const ContactSample& b, std::size_t index) {
    using namespace detail;
    using analyzer_math::madd;
    const ContactSample p = s.other[index];
    if (dot(a.normal, b.normal) > 0.99f && dot(a.normal, p.normal) > 0.99f && std::fabs(dot(sub(b.position, a.position), b.normal)) < 0.01f) {
        Vector delta = sub(p.position, a.position);
        if (length(delta) < 0.01f) delta = sub(p.position, b.position);
        if (std::fabs(dot(delta, b.normal)) < 0.01f) return;
    }
    const Vector n = analyzer_math::clamp_normal(b.height > a.height ? scale(input.forward, -1.f) : input.forward, input.up, p.normal);
    const Vector delta = sub(b.position, a.position);
    const Vector first_end = madd(sub(delta, scale(a.normal, dot(a.normal, delta))), 1.1f, a.position);
    const Vector last_start = sub(b.position, scale(sub(delta, scale(b.normal, dot(b.normal, delta))), 1.1f));
    const std::array<std::optional<Vector>, 2> candidates{analyzer_math::plane_segment(p.position, n, a.position, first_end),
                                                          analyzer_math::plane_segment(p.position, n, last_start, b.position)};
    for (const auto& candidate : candidates) {
        if (!candidate) continue;
        const Vector d = sub(*candidate, input.position);
        const float x = dot(input.forward, d);
        const float y = dot(input.up, d);
        if (x >= a.forward_distance && x <= b.forward_distance && y >= min_rs(a.height, b.height) && y <= max_rs(a.height, b.height)) {
            const float t = length(sub(*candidate, a.position)) / length(delta);
            const float order = t * (b.sort_distance - a.sort_distance) + a.sort_distance;
            s.insert(input, *candidate, n, 1, order, 2);
            s.other[index].flags |= 4;
        }
    }
}
// 82D82940 / 82D82AF0.
inline void correct_normals(const Input& input, Samples& s) {
    using namespace detail;
    Vector previous = input.position;
    for (ContactSample& p : s.ground) {
        const float height = dot(sub(p.position, previous), input.up);
        p.normal = std::fabs(height) < 0.001f
                       ? input.up
                       : analyzer_math::clamp_normal(height <= 0.f ? input.forward : scale(input.forward, -1.f), input.up, p.normal);
        previous = p.position;
    }
    const std::vector<ContactSample> initial = s.ground;
    for (std::size_t k = 0; k + 1 < initial.size(); ++k) {
        const std::size_t count = s.other.size();
        for (std::size_t i = 0; i < count; ++i) {
            const ContactSample p = s.other[i];
            if ((p.flags & 3u) == 0 && initial[k].forward_distance <= p.forward_distance && p.forward_distance <= initial[k + 1].forward_distance)
                infill(input, s, initial[k], initial[k + 1], i);
        }
    }
    profile::sort(s.ground);
}
} // namespace infill

// ---------------------------------------------------------------- candidate.rs
namespace candidate {
struct Candidate {
    Vector position{ZERO};
    Vector normal{UP};
    Vector direction{ZERO};
    std::uint32_t flags{};
    float low{};
    float high{};
    float order{};
    std::int32_t segment{};
    std::uint32_t kind{};
};
inline float slope(const Input& input, float low, float high) {
    const float speed = detail::min_rs(detail::max_rs(detail::length(input.velocity), 2.f), 6.f);
    return analyzer_math::tangent((((speed - 2.f) * (low - high)) * 0.25f + high) * 0.017453292f);
}
inline float up_slope(const Input& input, float height) {
    return height > 0.4f ? slope(input, 35.f, 50.f) : slope(input, 15.f, 30.f);
}
inline float down_slope(const Input& input, float height) {
    return height > 0.4f ? slope(input, 30.f, 50.f) : slope(input, 15.f, 30.f);
}
inline float between_slope(const Input& input, const Vector& a, const Vector& b) {
    const Vector d = detail::sub(b, a);
    const float x = detail::dot(input.forward, d);
    if (x < 0.001f) return 1000.f;
    return analyzer_math::reciprocal(x) * detail::dot(input.up, d);
}
struct Builder {
    Input input{};
    const profile::Profile* profile{};
    float obstruction{};
    std::vector<Candidate> candidates;

    void add(const Vector& position, const Vector& normal, const Vector& direction, std::int32_t segment, std::uint32_t flags,
             std::uint32_t kind) {
        using namespace detail;
        const float order = dot(input.forward, sub(position, input.position));
        Candidate c{position, normal, direction, flags, order, order, order, segment, kind};
        if (segment < 0) {
            c.low = 0.f;
        } else {
            const contact_toolkit::profile::Segment& s = profile->segments.at(static_cast<std::size_t>(segment));
            if (s.kind != 0) {
                const Vector& corner = s.kind == 2 ? s.start : s.end;
                const float distance = dot(input.forward, sub(corner, input.position));
                if (distance >= order) {
                    c.high = distance;
                } else {
                    c.low = distance;
                }
            }
        }
        candidates.push_back(c);
    }
    void point(const Vector& position, const Vector& normal, std::int32_t segment, std::uint32_t flags, std::uint32_t kind) {
        const Vector delta = detail::sub(position, input.position);
        add(position, normal, detail::length(delta) >= 0.02f ? delta : input.forward, segment, flags, kind);
    }
    std::array<float, 2> local(const Vector& p) const {
        const Vector d = detail::sub(p, input.position);
        return {detail::dot(input.forward, d), detail::dot(input.up, d)};
    }
    void approach_up(std::size_t index, std::uint32_t flags, float slope_value) {
        const std::array<float, 2> p = local(profile->segments.at(index).end);
        const std::array<float, 2> goal{-1.f, std::fma(-1.f - p[0], slope_value, p[1])};
        for (std::size_t i = index; i-- > 0;) {
            const contact_toolkit::profile::Segment s = profile->segments[i];
            const float t = analyzer_math::intersection(local(s.start), local(s.end), p, goal);
            if (t < 0.f) {
                if (i == 0) {
                    point(input.position, input.up, static_cast<std::int32_t>(index), flags, 1);
                    return;
                }
            } else if (t <= 1.f) {
                Vector position, normal;
                if (s.kind == 0) {
                    position = analyzer_math::madd(s.direction, s.length * t, s.start);
                    normal = s.normal;
                } else {
                    position = s.start;
                    normal = next_normal(i);
                }
                if (local(position)[0] <= 0.75f) point(position, normal, static_cast<std::int32_t>(index), flags, 1);
                return;
            }
        }
    }
    void approach_down(std::int32_t index, std::uint32_t flags, float slope_value, std::uint32_t kind) {
        const Vector point_value = index >= 0 ? profile->segments.at(static_cast<std::size_t>(index)).start : input.position;
        const std::array<float, 2> p = local(point_value);
        const std::array<float, 2> goal{2.8f, std::fma(2.8f - p[0], slope_value, p[1])};
        for (std::size_t i = static_cast<std::size_t>(index + 1); i < profile->last_ground; ++i) {
            const contact_toolkit::profile::Segment s = profile->segments[i];
            const float t = analyzer_math::intersection(local(s.start), local(s.end), p, goal);
            if (t >= 0.f && t <= 1.f) {
                if (s.kind == 0) {
                    point(analyzer_math::madd(s.direction, s.length * t, s.start), s.normal, index, flags, kind);
                } else if (local(s.end)[0] <= obstruction - 0.35f) {
                    point(s.end, next_normal(i), index, flags, kind);
                }
                return;
            }
        }
    }
    void advance(float distance) {
        for (std::size_t i = 0; i < profile->last_ground; ++i) {
            const contact_toolkit::profile::Segment s = profile->segments[i];
            if (s.kind == 2) {
                distance += s.length / down_slope(input, s.length);
                continue;
            }
            distance -= s.length;
            if (distance > 0.f) continue;
            if (s.kind == 1) {
                point(s.end, next_normal(i), static_cast<std::int32_t>(i), 0, 9);
            } else {
                point(analyzer_math::madd(s.direction, distance, s.end), s.normal, static_cast<std::int32_t>(i), 0, 9);
            }
            return;
        }
    }
    Vector next_normal(std::size_t i) const {
        if (i == profile->last_ground - 1) return input.up;
        return profile->segments.at(i + 1).normal;
    }
};
} // namespace candidate

// ---------------------------------------------------------------- generation.rs
namespace generation {
// TU3 82D837C8: ordered rising / falling profile candidate production.
inline std::vector<candidate::Candidate> generate(const Input& input, const profile::Profile& profile, const ContactPrefix& prefix,
                                                  float obstruction, std::uint32_t retained_flags) {
    using namespace detail;
    using namespace candidate;
    Builder builder{input, &profile, obstruction, {}};
    const bool supported = (prefix.flags_176 & 1u) != 0;
    if (supported) {
        const Vector planar = sub(input.velocity, scale(input.up, dot(input.up, input.velocity)));
        if (length(planar) < 0.01f) {
            builder.add(prefix.position, prefix.normal, cross(input.right, prefix.normal), -1, 0, 0);
            return builder.candidates;
        }
    }
    if (profile.last_ground == 0) return builder.candidates;
    std::optional<std::size_t> highest;
    bool have_rise = false;
    bool saw_drop = false;
    const auto forward = [&](const Vector& point) { return dot(sub(point, input.position), input.forward); };
    for (std::size_t i = 0; i < profile.last_ground; ++i) {
        const contact_toolkit::profile::Segment segment = profile.segments[i];
        Vector normal;
        if (i + 1 < profile.last_ground) {
            const contact_toolkit::profile::Segment& next = profile.segments[i + 1];
            normal = segment.kind != 0 && next.kind != 0 ? input.up : next.normal;
        } else {
            normal = segment.normal;
        }
        if (!saw_drop) {
            const Vector prior = highest ? profile.segments[*highest].end : input.position;
            if (dot(sub(segment.end, prior), input.up) > 0.f) highest = i;
        }
        if (segment.kind == 1 && segment.length > 0.05f) {
            const bool tall = segment.length > 0.4f;
            bool combined = false;
            bool eligible = false;
            float slope_value = up_slope(input, segment.length);
            std::size_t j = i + 1;
            while (j < profile.last_ground) {
                const contact_toolkit::profile::Segment& next = profile.segments[j];
                if (!eligible && next.kind == 2) eligible = forward(next.start) < obstruction - 0.35f;
                if (next.kind != 0 && (next.kind != 1 || next.length >= 0.05f)) break;
                if (!eligible) eligible = dot(next.direction, input.forward) > 0.70700002f && forward(next.start) < obstruction - 0.35f;
                j += 1;
            }
            if (j < profile.last_ground && profile.segments[j].kind == 1) {
                const Vector next_end = profile.segments[j].end;
                const float joined = between_slope(input, segment.end, next_end);
                if (joined > up_slope(input, segment.length) * 0.5f) {
                    slope_value = joined;
                    combined = true;
                    if (!have_rise) combined = between_slope(input, input.position, next_end) >= up_slope(input, segment.length) * 0.5f;
                }
            }
            if (!have_rise) have_rise = eligible;
            if (eligible) {
                builder.approach_up(i, tall ? 0x80u : 0u, slope_value);
                const std::uint32_t flags = 0x40u | (combined || !tall ? 0u : 0x100u);
                builder.point(segment.end, normal, static_cast<std::int32_t>(i), flags, combined ? 2u : 3u);
            }
        } else if (segment.kind == 2 && segment.length > 0.05f) {
            const bool tall = segment.length > 0.4f;
            bool combined = false;
            float slope_value = -down_slope(input, segment.length);
            std::size_t j = i + 1;
            while (j < profile.last_ground) {
                const contact_toolkit::profile::Segment& next = profile.segments[j];
                if (next.kind != 0 && !(next.kind == 2 && next.length < 0.05f)) break;
                j += 1;
            }
            if (j < profile.last_ground && profile.segments[j].kind == 2) {
                const float joined = between_slope(input, segment.start, profile.segments[j].start);
                if (joined < down_slope(input, segment.length) * -0.5f) {
                    combined = true;
                    slope_value = joined;
                }
            }
            bool suppress = false;
            if (!saw_drop && !have_rise) {
                if (highest) {
                    suppress = dot(sub(profile.segments[*highest].end, input.position), input.up) > 0.02f;
                    if (i == 1 && profile.segments[0].kind == 0) suppress = false;
                }
            }
            saw_drop = true;
            if (!suppress) {
                if (combined) {
                    builder.point(segment.start, normal, static_cast<std::int32_t>(i), 0x40, 5);
                } else if (forward(segment.start) <= 0.75f) {
                    builder.approach_down(static_cast<std::int32_t>(i), tall ? 0x100u : 0u, slope_value, 4);
                    builder.point(segment.start, normal, static_cast<std::int32_t>(i), 0x40u | (tall ? 0x80u : 0u), 6);
                }
            }
        }
    }
    const float gap = input.position[1] - prefix.position[1];
    if (supported && gap > 0.01f) {
        const std::uint32_t flags = gap >= 0.4f ? ((retained_flags & 0x100u) | 0x40u) : (retained_flags & 0x140u);
        if (builder.candidates.empty() || !saw_drop) {
            const std::uint32_t kind = builder.candidates.empty() ? 7u : 8u;
            // 82D83F94 loads stock 8208824C=0x3F4CCCCD, not `gap`.
            builder.approach_down(-1, flags, -down_slope(input, 0.8f), kind);
        }
    } else if (builder.candidates.empty()) {
        builder.advance(length(input.velocity) * 0.016666668f);
    }
    return builder.candidates;
}
} // namespace generation

// ---------------------------------------------------------------- classification.rs
namespace classification {
// Toolkit fields +30452..30468, retained across query refreshes.
struct History {
    std::uint32_t accepted{};
    std::array<std::uint32_t, 3> samples{};
    std::size_t cursor{};
    // TU3 82D848D0.
    void classify(ContactPrefix& prefix, const Vector& direction) {
        const float horizontal = detail::length({direction[0], 0.f, direction[2], 0.f});
        // 82D84994 uses scalar division, not the vector reciprocal helper.
        const float inverse = 1.f / (0.001f - horizontal >= 0.f ? 0.001f : horizontal);
        const float slope = inverse * direction[1];
        prefix.scalar_160 = slope;
        // Stock globals 822F8FCC/822F8FD0; arguments are radians.
        const float low = analyzer_math::tangent(detail::f32(0x3dd67750u));
        const float high = analyzer_math::tangent(detail::f32(0x3f0efa35u));
        const float magnitude = std::fabs(slope);
        std::uint32_t proposed = magnitude <= high ? (magnitude <= low ? 0u : slope > 0.f ? 1u : 3u) : (slope > 0.f ? 2u : 4u);
        if (proposed != 0 && (prefix.flags_176 & 0x40u) == 0) proposed += 4;
        prefix.kind_164 = proposed;
        if (proposed == 0) {
            *this = History{};
        } else if (samples[0] == proposed && samples[1] == proposed && samples[2] == proposed) {
            accepted = proposed;
        } else {
            cursor = (cursor + 1) % 3;
            samples[cursor] = proposed;
            prefix.kind_164 = accepted;
        }
    }
    bool operator==(const History&) const = default;
};
} // namespace classification

// ---------------------------------------------------------------- publication.rs
namespace publication {
// TU3 82D84060: profile lookahead, candidate selection and prefix publication.
inline void publish(const Input& input, const profile::Profile& profile, const Samples& samples, std::vector<candidate::Candidate>& candidates,
                    float obstruction, candidate::Candidate& retained, classification::History& history, ContactPrefix& prefix) {
    using namespace detail;
    prefix.edge_position = input.position;
    prefix.edge_normal = input.up;
    prefix.distance_168 = 0.f;
    if (profile.last_ground != 0) {
        const Vector end = profile.segments[profile.last_ground - 1].end;
        const float reach = dot(sub(end, input.position), input.forward);
        prefix.distance_168 = reach >= 1.65f ? 1e10f : reach;
        for (const contact_toolkit::profile::Segment& s : profile.segments) {
            if ((s.kind == 1 || s.kind == 2) && s.length > 0.05f) {
                prefix.distance_168 = dot(sub(s.start, input.position), input.forward);
                break;
            }
        }
        if ((prefix.flags_176 & 1u) != 0 && input.forward[1] > 0.2f && prefix.normal[1] < 0.7f) {
            const std::size_t ground_count = std::min(samples.original_ground_count, samples.ground.size());
            const std::array<std::span<const ContactSample>, 2> lists{std::span<const ContactSample>(samples.ground.data(), ground_count),
                                                                      std::span<const ContactSample>(samples.other)};
            for (const auto points : lists) {
                for (const ContactSample& point : points) {
                    if (point.normal[1] > 0.95f || (point.flags & 0x10u) != 0) {
                        if (dot(sub(point.position, input.position), input.up) > 0.f) prefix.flags_176 |= 0x200;
                        break;
                    }
                }
            }
        }
        float distance = length(input.velocity) * 0.25f;
        for (const contact_toolkit::profile::Segment& segment : profile.segments) {
            if (segment.kind != 0 && segment.normal[1] <= 0.9f) continue;
            prefix.edge_normal = segment.normal;
            distance -= segment.length;
            if (distance <= 0.f) {
                prefix.edge_position = analyzer_math::madd(segment.direction, distance, segment.end);
                break;
            }
            prefix.edge_position = segment.end;
            prefix.flags_176 |= 4;
        }
    }
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const candidate::Candidate& a, const candidate::Candidate& b) { return a.order < b.order; });
    if (candidates.empty()) {
        if (obstruction >= 0.3f) {
            prefix.flags_176 &= ~1u;
        } else {
            prefix.flags_176 |= 0x400;
        }
        return;
    }
    const float step = length(input.velocity) * 0.016666668f;
    std::size_t selected = candidates.size() - 1;
    for (std::size_t index = 0; index < candidates.size(); ++index) {
        const candidate::Candidate& c = candidates[index];
        const bool behind = index + 1 < candidates.size() && dot(input.forward, sub(c.position, input.position)) < step;
        if (c.kind == 1) {
            bool overridden = behind;
            if (!overridden) {
                for (std::size_t k = index + 1; k < candidates.size() && candidates[k].low <= c.high; ++k) {
                    if (candidates[k].kind == 4 || candidates[k].kind == 7 || candidates[k].kind == 8) {
                        overridden = true;
                        break;
                    }
                }
            }
            if (overridden) {
                selected = index;
                for (std::size_t k = index + 1; k < candidates.size(); ++k) {
                    if (candidates[k].segment == c.segment) {
                        selected = k;
                        break;
                    }
                }
                break;
            }
        }
        if (!behind) {
            selected = index;
            break;
        }
    }
    retained = candidates[selected];
    prefix.target_position = retained.position;
    prefix.target_normal = retained.normal;
    prefix.flags_176 |= retained.flags | 2u;
    if ((prefix.flags_176 & 1u) == 0) {
        prefix.flags_176 |= 0x3b;
        prefix.position = input.position;
        prefix.normal = input.up;
    }
    history.classify(prefix, retained.direction);
}
} // namespace publication

// ---------------------------------------------------------------- prefix.rs consume_support
// ContactPrefix::consume_support: the three support sweeps into the reset prefix.
inline void consume_support(ContactPrefix& prefix, const Input& input, const std::array<QueryResult, 3>& hits, std::uint32_t candidate_flags) {
    using namespace detail;
    const QueryResult& main = hits[0];
    if (main.valid()) {
        prefix.position = main.contact_position;
        prefix.normal = main.landing_normal;
        prefix.support_frame = main.contact_transform;
        prefix.flags_176 |= 1;
        if (dot(input.up, sub(main.contact_position, input.position)) < -0.1f) {
            prefix.flags_176 |= 8;
            if ((candidate_flags & 0x40u) != 0) prefix.flags_176 |= 0x40;
        } else {
            prefix.flags_176 &= ~8u;
        }
        prefix.support_180 = main.geometry;
    }
    const std::array<std::pair<const QueryResult*, std::uint32_t>, 2> sides{{{&hits[1], 0x10u}, {&hits[2], 0x20u}}};
    for (const auto& [hit, flag] : sides) {
        // 82D85660 strict bounds, no contact-time proximity surrogate.
        const float height = dot(sub(hit->contact_position, input.position), input.up);
        if (hit->valid() && height < 0.2f && height > -0.2f) {
            prefix.flags_176 |= flag;
            if (main.valid() && hit->landing_normal[1] > prefix.normal[1]) prefix.normal = hit->landing_normal;
        }
    }
}

// ---------------------------------------------------------------- sweep.rs
namespace sweep_detail {
// 82771018 chooses the most upward eligible face, then averages faces whose
// dot with that face is strictly greater than 0.5, retaining traversal order.
inline Vector landing_normal(const std::vector<std::array<Vector, 3>>& triangles, const Vector& velocity) {
    using namespace detail;
    std::vector<Vector> normals;
    normals.reserve(64);
    Vector best = ZERO;
    float best_y = -1.f;
    const std::size_t count = std::min<std::size_t>(triangles.size(), 64);
    for (std::size_t k = 0; k < count; ++k) {
        const auto& [a, b, c] = triangles[k];
        const Vector raw = cross(sub(b, a), sub(c, a));
        const Vector n = scale(raw, inverse_length(dot(raw, raw)));
        if (n[1] > 0.7f || dot(n, velocity) <= 0.f) {
            if (n[1] > best_y) {
                best = n;
                best_y = n[1];
            }
            normals.push_back(n);
        }
    }
    if (normals.empty()) return UP;
    Vector total = ZERO;
    for (const Vector& n : normals)
        if (dot(best, n) > 0.5f)
            for (std::size_t i = 0; i < 4; ++i) total[i] += n[i];
    const float square = dot(total, total);
    const float inverse = inverse_length(square);
    const float magnitude = square == 0.f ? 0.f : square * inverse;
    // 830BD350 is initialized by 82F826F8 from 82181A88 = 358637bd.
    return magnitude > f32(0x358637bdu) ? scale(total, inverse) : ZERO;
}
} // namespace sweep_detail
// The toolkit's zero-acceleration, duration-one subset of 82770910 / 8276C558. The query
// remains a swept sphere; a returned point is a surface contact. `line(LineProbe)` returns
// std::optional<LineHit>, `nearby(Vector center, float radius)` the triangles; both throw on
// error (the Rust `?`).
template <class LineFn, class NearbyFn>
QueryResult query_sweep(const LineProbe& probe, LineFn&& line, NearbyFn&& nearby) {
    using namespace detail;
    const Vector velocity = sub(probe.end, probe.start);
    // 82770910 minimum squared distance is zero for both error scalars zero.
    if (!(dot(velocity, velocity) > 0.f) ||
        !(std::fabs(velocity[0]) > f32(0x37800000u) || std::fabs(velocity[1]) > f32(0x37800000u) || std::fabs(velocity[2]) > f32(0x37800000u)))
        return QueryResult::miss();
    const std::optional<LineHit> hit = line(probe);
    if (!hit) return QueryResult::miss();
    const float distance = length(sub(hit->position, probe.start));
    const float speed = length(velocity);
    const float epsilon = f32(0x38d1b717u);
    const float frames = std::fabs(distance) > epsilon && std::fabs(speed) > epsilon ? analyzer_math::reciprocal(speed) * distance : 0.f;
    // 8276C794 vrfim is floor, followed by vcfpsxws. This zero-acceleration
    // branch differs from the ceiling helper used in the accelerated branch.
    const std::int32_t contact_frame = as_i32(std::floor(frames));
    const std::vector<std::array<Vector, 3>> triangles = nearby(hit->position, probe.radius);
    QueryResult r;
    r.contact_position = hit->position;
    r.contact_normal = hit->normal;
    r.landing_normal = sweep_detail::landing_normal(triangles, velocity);
    r.contact_time = frames * f32(0x3c888889u);
    r.contact_frame = contact_frame;
    r.contact_transform = hit->mesh_frame;
    r.surface = hit->surface;
    r.geometry = hit->geometry;
    return r;
}

// ---------------------------------------------------------------- Owner
struct Collected {
    Batch batch;
    QueryResults results;
    ContactPrefix prefix;
    Samples samples;
};
// Canonical lifetime of submission 316, readiness 320 and input 0..96. No executor or scene
// reference is retained across frames. A Scene is any type with
//   QueryResults execute(const Batch&) const;   (throws on error)
class Owner {
public:
    // Update1_ProcessInput 82DB405C..4094 ages then completes the preceding batch before
    // physical input is processed, regardless of active state.
    void begin_input() {
        readiness_ = readiness_ == 0 ? 0 : readiness_ - 1;
        refresh();
    }
    // Ground Reset 82D30C20..40 / physical reset 82DB93B0..CC. Complete outstanding work
    // first; only readiness and classification history are cleared. The original does not
    // erase the retained candidate.
    void reset_history() {
        refresh();
        readiness_ = 0;
        history_ = classification::History{};
    }
    ContactPrefix prefix() const { return prefix_; }
    // GroundSync 82D32164 supplies the seven vectors after Skeleton Update. Host execution
    // is synchronous, but visibility remains next-consume only. A throwing scene leaves the
    // owner unchanged (the Rust Err path).
    template <class S> void submit(const Input& input, std::int32_t matching_group, const S& scene) {
        Batch batch = layout_.prepare(input, matching_group);
        QueryResults results = scene.execute(batch);
        readiness_ = 0;
        pending_.emplace(std::move(batch), std::move(results));
    }
    // Consume the prior submission through every analyzer stage. Candidate and
    // classification history persist; query observations are frame-local.
    std::optional<Collected> refresh() {
        // 82D81610 resets the publication even when there is no pending batch.
        prefix_ = ContactPrefix::reset();
        readiness_ = 30;
        if (!pending_) return std::nullopt;
        auto [batch, results] = std::move(*pending_);
        pending_.reset();
        ContactPrefix published = ContactPrefix::reset();
        consume_support(published, batch.input, results.trajectories, candidate_.flags);
        Samples samples = collection::collect(batch, layout_, results);
        infill::insert_obstacles(batch.input, samples);
        infill::correct_normals(batch.input, samples);
        const auto [obstruction, active_count] = profile::simplify(batch.input, samples.ground);
        published.distance_172 = obstruction;
        const profile::Profile built =
            profile::build(batch.input, std::span<const ContactSample>(samples.ground.data(), active_count));
        std::vector<candidate::Candidate> candidates = generation::generate(batch.input, built, published, obstruction, candidate_.flags);
        publication::publish(batch.input, built, samples, candidates, obstruction, candidate_, history_, published);
        prefix_ = published;
        return Collected{std::move(batch), std::move(results), published, std::move(samples)};
    }
    bool has_pending() const { return pending_.has_value(); }
    std::uint32_t readiness() const { return readiness_; }
    // Inspection only (private state of the Rust Owner, used by the differential test).
    const ProbeLayout& layout() const { return layout_; }
    const candidate::Candidate& candidate_state() const { return candidate_; }
    const classification::History& history_state() const { return history_; }

private:
    ProbeLayout layout_ = ProbeLayout::stock();
    std::optional<std::pair<Batch, QueryResults>> pending_;
    std::uint32_t readiness_{};
    ContactPrefix prefix_ = ContactPrefix::reset();
    candidate::Candidate candidate_{};
    classification::History history_{};
};
} // namespace contact_toolkit

// ================================================================ BoardWorld query subset
// skate-core physics/board_world.rs + board_world/{broadphase,query_index,query_metadata}.rs.
namespace board_world {
struct Bounds {
    Vector3 min{};
    Vector3 max{};
    Bounds expanded(float padding) const;
    bool overlaps(const Bounds& other) const;
    static std::optional<Bounds> from_points(std::span<const Vector3> points);
    bool contains(const Vector3& p) const;
    bool valid() const;
};
enum class QueryPool : std::uint32_t { Ground = 0, Island = 1, Conditional = 2 };
// drive_frames.rs RetailAffineTransform: basis columns (Ri, Up, At) and translation.
struct AffineTransform {
    std::array<std::array<float, 3>, 3> columns{{{1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}, {0.f, 0.f, 1.f}}};
    Vector3 translation{};
    bool operator==(const AffineTransform&) const = default;
};
inline constexpr AffineTransform AFFINE_IDENTITY{};
struct EdgeSegment {
    Vector3 start{};
    Vector3 end{};
    Bounds local_bounds{};
};
struct TriangleRange {
    std::size_t start{};
    std::size_t end{};
};
struct QueryMesh {
    TriangleRange triangle_range{};
    AffineTransform local_to_world{};
    AffineTransform world_to_local{};
    Bounds local_bounds{};
    std::int32_t matching_group{-1};
    // S3 mesh184: trajectory rejection mask, separate from surface/material.
    std::uint32_t rejection_flags{};
    // S3 mesh176 support/body identity; static registration uses 0.
    std::uint32_t geometry{};
    QueryPool pool{QueryPool::Ground};
};
struct QueryMetadata {
    // Exact authored uint16 codes, in canonical triangle order.
    std::vector<std::uint16_t> packed_surfaces;
    std::vector<QueryMesh> meshes;
    // Explicit level query edges; triangulation diagonals are not query edges.
    std::vector<EdgeSegment> static_edges;
    std::uint32_t island_flags{};
};
// The static world triangle as the queries read it (WorldTriangle.triangle.vertices and its
// tag; static triangles are built with fatness 0).
struct WorldTriangle {
    std::array<Vector3, 3> vertices{};
    std::uint32_t tag{};
    // WorldTriangle::from_vertices: rejects non-finite vertices and triangles whose
    // triangle_from_volume (82AC75B8) edge lengths or normal are invalid.
    static std::optional<WorldTriangle> from_vertices(const std::array<Vector3, 3>& vertices, std::uint32_t tag);
};
// BoardWorld::with_query_metadata over static world triangles. Single player: no external
// (network / mod solid) queries, so external_line / external_nearby are always empty.
class BoardWorld {
public:
    // Validates like QueryMetadata::validate (throws std::runtime_error with its message).
    BoardWorld(std::vector<WorldTriangle> triangles, QueryMetadata metadata);
    // HOST performance A/B (research/PERFORMANCE.md): false builds every table on the calling thread (SKATE3_BOARD_BUILD=serial at
    // start-up); the built world is the same either way (skate3_board_world_split_tests compares structure_fingerprint()).
    static void set_parallel_build(bool on);
    // HOST test: a hash over every built table (triangles, bounds, both hierarchies and their orders, the margins).
    std::uint64_t structure_fingerprint() const;
    const QueryMetadata& query_metadata() const { return metadata_; }
    const std::vector<WorldTriangle>& triangles() const { return triangles_; }
    const QueryMesh& mesh_for_triangle(std::size_t index) const { return metadata_.meshes[triangle_mesh_[index]]; }
    std::optional<Bounds> line_candidate_bounds(const Vector3& start, const Vector3& end, float radius) const;
    // Ascending candidate triangle indices (candidate_ranges then the triangle-bounds filter).
    std::vector<std::size_t> line_candidates(const Vector3& start, const Vector3& end, float radius) const;
    // The mesh walk line_candidates replaced (the triangle hierarchy returns the same set; checked by skate3_board_world_index_tests).
    std::vector<std::size_t> line_candidates_mesh_walk(const Vector3& start, const Vector3& end, float radius) const;
    // ZIP hierarchy results in canonical mesh order.
    std::vector<std::size_t> candidate_mesh_indices(const std::optional<Bounds>& bounds) const;
    float maximum_triangle_margin() const { return maximum_triangle_margin_; }
    // ==== drop-in ==== TU3's level edges are its grind primitives: the toolkit (82D81610), the Ground geometry search
    // (82D32808, which feeds the MotionGraph's DistToEdge through OffBoard 116) and the respawn edge test (82BFB6F8) all call
    // GrindData::Implementation::BoxTest 82C1EAD8 (the grind data octrees in order, then the placed providers, at most 40
    // results of the primitive's {start, end}, all four lanes as the result copies them). The host sets this to the map's
    // grind provider; unset, the authored static_edges stand in (the Rust reference's levels and the vs_rust replays; its
    // retail_collision_world authors none).
    using GrindBoxTest = std::function<std::vector<std::array<Vector, 2>>(const Bounds& query)>;
    void set_grind_box_test(GrindBoxTest test) { grind_box_test_ = std::move(test); }
    const GrindBoxTest& grind_box_test() const { return grind_box_test_; }

private:
    std::vector<std::size_t> query_index(const Bounds& bounds) const;
    std::vector<std::pair<std::size_t, std::size_t>> candidate_ranges(const std::optional<Bounds>& bounds) const;
    std::vector<WorldTriangle> triangles_;
    std::vector<Bounds> triangle_bounds_;
    QueryMetadata metadata_;
    float maximum_fatness_{};        // static triangles: fatness 0
    float maximum_triangle_margin_{};
    struct Node {
        Bounds bounds{};
        std::size_t left{}, right{};
        bool leaf{};
        std::size_t begin{}, end{};
    };
    std::vector<Node> nodes_;
    std::vector<std::size_t> order_;
    std::size_t build(std::size_t begin, std::size_t end);
    // HOST (frame rate): a hierarchy over the triangle bounds. line_candidates returns exactly the set the mesh walk returns (a
    // triangle whose bounds overlap the query and whose mesh's bounds overlap the expanded query), ascending. The mesh walk scanned
    // every triangle of each overlapping cluster; the off-board toolkit issues ~100 such queries per tick (~1.7 ms on foot).
    std::vector<Node> triangle_nodes_;
    std::vector<std::uint32_t> triangle_order_, triangle_mesh_;
    // HOST performance (research/PERFORMANCE.md): builds node `id` and its subtree into the pre-sized triangle_nodes_ in the serial
    // build's pre-order numbering (left subtree from id + 1, right after it); the top levels' halves build on their own threads.
    void build_triangles(std::size_t id, std::size_t begin, std::size_t end, const std::vector<float>& centres, int depth);
    GrindBoxTest grind_box_test_;
};
// skate-game skate_world.rs retail_collision_world over the viewer's RWCM decode: one Ground
// query mesh per run of one unit group inside one cluster (canonical cluster order), matching
// group -1, no rejection, geometry 0, identity transforms, no authored static edges, island
// flags 0. Throws like the Rust Err for an invalid triangle (triangle_from_volume 82AC75B8 rejects it), unless `invalid` is given:
// then such triangles are left out and counted there (HOST: for the host's world copies, whose park / DMO soups are not retail RWCM).
BoardWorld retail_collision_world(const CollisionAsset& asset, std::size_t* invalid = nullptr);
// HOST (frame rate, dmo-frame-drops 2026-11-17): renumbers the `mesh` ids (cluster 0) of triangles [first, end) so that
// retail_collision_world makes their query meshes at most `max_triangles` consecutive triangles whose bounds stay within `max_extent` on
// every axis, starting a new one wherever the source (mesh, cluster, group) changes. Meant for the triangle soups appended to a world
// copy without retail clusters: placed DMOs (each instance keeps its model's local ids, so neighbours in the list merged into one query
// mesh spanning the district) and the fused skate.Park (one mesh 0 / cluster 0). The ground geometry search tests every triangle of each
// query mesh its line bounds overlap; TU3 culls each DMO by its own volume (the DMOPool line batch) and the fused park by its 255-vertex
// clusters. The order is kept, so every query returns the same triangles in the same order; only the per-mesh bounds get tighter.
void split_query_runs(std::vector<Triangle>& triangles, std::size_t first, std::size_t max_triangles, float max_extent);
} // namespace board_world

// ================================================================ skate-game StaticScene
// physics/offboard/contact_toolkit/world.rs: the toolkit's static canonical-world adapter.
namespace contact_toolkit {
class StaticScene {
public:
    // StaticScene::new (the world always carries query metadata here).
    explicit StaticScene(const board_world::BoardWorld& world);
    // 82C20728 / 82764AB0: caller-sized lines, pool mask 7, facing 3, no mesh or material
    // exclusion. Air submits SIX lines, Ground seven.
    std::vector<std::optional<ground_query::LineHit>> lines(std::span<const ground_query::Line> requests, std::int32_t matching_group) const;
    // 82764CF8 pool mask 7; 82770910 walks the actual accelerated trajectory; 8276EE88 retains
    // the first pool on equal contact times.
    QueryResult trajectory(const QueryRequest& request, std::int32_t matching_group, std::uint32_t mesh_reject_mask) const;
    // Scene::execute.
    QueryResults execute(const Batch& batch) const;

private:
    std::vector<board_world::QueryPool> pools() const;
    std::optional<LineHit> line(board_world::QueryPool pool, const LineProbe& probe, std::int32_t group, std::uint32_t reject) const;
    std::vector<std::array<Vector, 3>> nearby(board_world::QueryPool pool, const Vector& center, float radius, std::int32_t group) const;
    std::vector<std::array<Vector, 2>> edges(const Batch& batch) const;
    const board_world::BoardWorld* world_;
    const board_world::QueryMetadata* metadata_;
};
} // namespace contact_toolkit

// ================================================================ skate-game ground_query.rs
// Borrowed scene adapter for the original Biped query 82764AB0 / 82770650 / 82C1EAD8.
namespace ground_query_scene {
struct Bounds {
    Vector3 min{};
    Vector3 max{};
};
// A borrowed mesh from one canonical source pool, in canonical mesh order.
struct Mesh {
    ground_query::Frame local_to_world{};
    ground_query::Frame world_to_local{};
    Bounds local_bounds{};
    std::int32_t matching_group{};
    std::span<const board_world::WorldTriangle> triangles;
    // Exact packed source surface, one entry per triangle; never inferred from tag.
    std::span<const std::uint16_t> surfaces;
};
struct Segment {
    ground_query::Edge edge{};
    Bounds local_bounds{};
};
struct EdgeBody {
    ground_query::Frame local_to_world{};
    Bounds local_bounds{};
    std::span<const Segment> segments;
};
struct AlternateRecord {
    bool enabled{};
    // Original record 44 and 48, selected by context 2948 bit 1.
    std::array<std::optional<std::pair<const EdgeBody*, std::int32_t>>, 2> choices{};
};
// Rust enum PrimaryEdges { Normal { dynamic, vehicles }, Alternate(records) }.
struct PrimaryEdges {
    bool alternate{};
    std::span<const EdgeBody> dynamic; // Normal: original 826C0630 dynamic provider, then vehicles
    std::span<const EdgeBody> vehicles;
    std::span<const AlternateRecord> records; // Alternate
    static PrimaryEdges normal(std::span<const EdgeBody> dynamic, std::span<const EdgeBody> vehicles) { return {false, dynamic, vehicles, {}}; }
    static PrimaryEdges alternate_records(std::span<const AlternateRecord> records) { return {true, {}, {}, records}; }
};
struct IndexedEdgeBody {
    std::uint32_t id{};
    bool disabled{};
    const EdgeBody* body{};
};
// Ephemeral view only: owns no collision geometry, bodies, or cached observations.
struct Scene {
    std::span<const Mesh> ground_pool;
    std::span<const Mesh> island_pool;
    std::span<const Mesh> conditional_pool;
    std::uint32_t island_flags{};
    std::span<const Segment> static_edges;
    PrimaryEdges primary_edges{};
    std::span<const IndexedEdgeBody> indexed_edges;
    // ==== drop-in ==== the world's BoxTest 82C1EAD8 (board_world::BoardWorld::grind_box_test) in place of static_edges when set.
    const board_world::BoardWorld::GrindBoxTest* grind_box_test{};
    // GroundQueryScene.
    std::vector<ground_query::Edge> edge_candidates(const ground_query::EdgeSearch& search) const;
    std::array<std::optional<ground_query::LineHit>, 7> query_lines(const ground_query::GroundQueryPacket& packet) const;
};
namespace transform {
Vector3 add(const Vector3& a, const Vector3& b);
Vector3 sub(const Vector3& a, const Vector3& b);
Vector3 scale(const Vector3& a, float s);
Vector3 point(const ground_query::Frame& f, const Vector3& p);
Bounds bounds(const ground_query::Frame& f, const Bounds& b);
bool overlaps(const Bounds& a, const Bounds& b);
bool matches(std::int32_t a, std::int32_t b);
Vector3 face(const std::array<Vector3, 3>& vertices); // 82ACA4E0..550
} // namespace transform
namespace lines {
std::array<std::optional<ground_query::LineHit>, 7> query(const Scene& scene, const ground_query::GroundQueryPacket& packet);
std::array<std::optional<ground_query::LineHit>, 7> query_pools(const std::array<std::span<const Mesh>, 3>& pools,
                                                                const ground_query::GroundQueryPacket& packet);
} // namespace lines
namespace edges {
std::vector<ground_query::Edge> candidates(const Scene& scene, const ground_query::EdgeSearch& search);
} // namespace edges
// ground_query/world.rs: static mesh candidates use the same ZIP hierarchy as the other
// world queries.
class WorldScene {
public:
    WorldScene(const board_world::BoardWorld& world, Scene edges) : world_(&world), edges_(edges) {}
    std::vector<ground_query::Edge> edge_candidates(const ground_query::EdgeSearch& search) const { return edges_.edge_candidates(search); }
    std::array<std::optional<ground_query::LineHit>, 7> query_lines(const ground_query::GroundQueryPacket& packet) const;

private:
    const board_world::BoardWorld* world_;
    Scene edges_;
};
// with_world_scene: caller supplies the dynamic-provider views (empty in single player).
template <class Operation>
auto with_world_scene(const board_world::BoardWorld& world, PrimaryEdges primary_edges, std::span<const IndexedEdgeBody> indexed_edges,
                      Operation&& operation) {
    const board_world::QueryMetadata& metadata = world.query_metadata();
    std::vector<Segment> segments;
    segments.reserve(metadata.static_edges.size());
    for (const board_world::EdgeSegment& s : metadata.static_edges)
        segments.push_back(Segment{ground_query::Edge{s.start, s.end}, Bounds{s.local_bounds.min, s.local_bounds.max}});
    Scene edges;
    edges.island_flags = metadata.island_flags;
    edges.static_edges = segments;
    edges.primary_edges = primary_edges;
    edges.indexed_edges = indexed_edges;
    if (world.grind_box_test()) edges.grind_box_test = &world.grind_box_test();
    WorldScene scene(world, edges);
    return operation(scene);
}
// physics/offboard/ground_sync.rs SceneService with the single-player provider (no network
// or mod solids: PrimaryEdges::normal({}, {}), no indexed bodies, no external lines).
struct SceneService {
    const board_world::BoardWorld* world{};
    std::vector<ground_query::Edge> edge_candidates(const ground_query::EdgeSearch& search) const;
    std::array<std::optional<ground_query::LineHit>, 7> query_lines(const ground_query::GroundQueryPacket& packet) const;
};
} // namespace ground_query_scene

// ================================================================ skate-game ground_geometry.rs
// Ground Sync submits edge geometry; the next PreUpdate consumes its result.
namespace ground_geometry {
using Pending = std::pair<ground_query::GroundQueryPacket, std::array<std::optional<ground_query::LineHit>, 7>>;
class State {
public:
    // 82C209E4 and Skate2 GetGeometryCollisionOffset 82CFABD8: physics_grinds layout 636.
    static State load(const anim::StockCollections& data);
    void reset() { pending_.reset(); }
    ground_query::GroundAdjustment consume(const ground_query::ConsumeInput& input);
    // Single player: the network / mod solid vehicle provider is empty (parameter dropped).
    void submit(const board_world::BoardWorld& world, const Frame& frame, const Vector& velocity, const ground_query::QueryContext& context,
                std::uint32_t flags_2488);
    // Inspection only.
    const std::optional<Pending>& pending() const { return pending_; }
    // ==== drop-in ==== true only in offboard_contacts_vs_rust: interpret with the Rust reference's line 4 (not TU3's line 5).
    bool rust_reference_line_4{};
    float collision_offset() const { return collision_offset_; }

private:
    std::optional<Pending> pending_;
    float collision_offset_{};
};
ground_query::Frame query_frame(const Frame& frame);
Vector3 xyz(const Vector& v);
Vector lanes(const Vector3& v);
Frame native_frame(const ground_query::Frame& frame);
} // namespace ground_geometry

} // namespace skate3::viewer::reference::offboard
