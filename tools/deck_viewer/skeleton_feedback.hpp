#pragma once
// Post-solver contact observations the wipeout owner reads, ported from the
// Rust reference (read only), same arithmetic policy as wipeout.hpp:
//   spy_contact_jacobians   skate-core physics/contact_feedback/spy.rs (82AE1608 spy)
//   CollisionFeedback       skate-core physics/skeleton_body/collision_{feedback,update,
//                           filter,vector}.rs (SkeletonCollision Update 82BD4A30, Reset
//                           82BD5DA0, Fill 82BD60C8 response, filter 82BD5A00)
//   PoseErrors              skate-core physics/skeleton_body/errors.rs (82BEBEA8, the
//                           normal response 82BE2438, partial 82BD9FB0 / 82BE2310)
//   BoardGround             skate-core physics/board_ground.rs (82C07D20 contact
//                           normals / counts / closing velocity / opposing contact /
//                           collision flags; WheelLineState::publish 82C079E0)
// The viewer builds the reports from DeckLab's solved contact rows the way
// skate-game physics/skeleton_feedback.rs collect() and contact_feedback/
// board_reports.rs collect() do (wipeout_owner.hpp). Differential test:
// wipeout_vs_rust.cpp.
#include "wipeout.hpp"
#include "grind_core.hpp" // trigonometry.rs cos 82473930 (grind::math::native_cos)
#include <vector>

namespace skate3::viewer::reference::feedback {

using wipeout::F;
using wipeout::V;

// ============================================================ collision_vector.rs
namespace vec {
inline float dot(const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
inline V scale(const V& v, float s) { return {v[0] * s, v[1] * s, v[2] * s, v[3] * s}; }
inline V sub(const V& a, const V& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2], a[3] - b[3]}; }
inline V add(const V& a, const V& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2], a[3] + b[3]}; }
inline float inverse_length(float square) {
    float inverse = 1.f / std::sqrt(square); // reciprocal_sqrt::estimate
    for (int i = 0; i < 2; ++i) inverse = std::fma(inverse * 0.5f, std::fma(-square, inverse * inverse, 1.f), inverse);
    return inverse;
}
inline float length(const V& v) {
    const float square = dot(v, v);
    const float result = square * inverse_length(square);
    return square == 0.f ? 0.f : result;
}
inline V normalize(const V& v) {
    const float square = dot(v, v);
    const float inverse = inverse_length(square);
    const float size = square == 0.f ? 0.f : square * inverse;
    return size > 1.0e-6f ? scale(v, inverse) : V{};
}
// 82BD3D90 keeps all stored lanes.
inline V clamp_length(const V& v, float maximum) {
    const float size = length(v);
    if (size < bits(0x37800000u)) return v;
    const float bounded = maximum - size >= 0.f ? size : maximum;
    float inverse = anim::input::reciprocal_estimate(size);
    for (int i = 0; i < 2; ++i) inverse = std::fma(inverse, std::fma(-inverse, size, 1.f), inverse);
    return scale(scale(v, bounded), inverse);
}
inline V transform(const F& m, const V& v) {
    V out{};
    for (std::size_t i = 0; i < 4; ++i) out[i] = std::fma(m[2][i], v[2], std::fma(m[1][i], v[1], std::fma(m[0][i], v[0], m[3][i])));
    return out;
}
inline V cross(const V& a, const V& b) { return wipeout::math::cross(a, b); }
} // namespace vec

// ============================================================ spy.rs
// One 28-word spy record per enabled, positively loaded contact row (64 words each).
struct SpyRecord {
    V normal{}, tangent0{}, tangent1{}, position{}, normal_force{}, friction_force{};
    std::uint32_t body_a{}, body_b{}, tag{};
};
template <class Center>
std::vector<SpyRecord> spy_contact_jacobians(const std::vector<std::array<std::uint32_t, 64>>& rows, float frequency, Center&& body_center) {
    const auto vec4 = [](const std::array<std::uint32_t, 64>& w, std::size_t o) {
        return V{bits(w[o]), bits(w[o + 1]), bits(w[o + 2]), bits(w[o + 3])};
    };
    const float squared_frequency = frequency * frequency;
    std::vector<SpyRecord> out;
    for (const auto& w : rows) {
        if ((w[11] & 8u) == 0u) continue;
        const V impulse = vec4(w, 20);
        if (!(impulse[0] > 0.f)) continue;
        const std::uint32_t a = w[31], b = w[43];
        const V b_center = body_center(b), a_center = body_center(a);
        const V a_position = vec4(w, 0), b_position = vec4(w, 4);
        const float a_weight = bits(w[35]), b_weight = bits(w[39]);
        const V normal = vec4(w, 28), tangent0 = vec4(w, 40), tangent1 = vec4(w, 52);
        V tangent{};
        for (std::size_t i = 0; i < 4; ++i) tangent[i] = std::fma(tangent0[i], impulse[1], tangent1[i] * impulse[2]);
        const float inverse = 1.f / (b_weight + a_weight);
        SpyRecord r;
        for (std::size_t i = 0; i < 4; ++i)
            r.position[i] = std::fma(a_center[i] + a_position[i], a_weight, (b_center[i] + b_position[i]) * b_weight) * inverse;
        r.body_a = a;
        r.body_b = b;
        r.tag = w[55];
        for (std::size_t i = 0; i < 4; ++i) {
            r.normal_force[i] = (normal[i] * impulse[0]) * squared_frequency;
            r.friction_force[i] = tangent[i] * squared_frequency;
        }
        r.normal = normal;
        r.tangent0 = tangent0;
        r.tangent1 = tangent1;
        out.push_back(r);
    }
    return out;
}

// ============================================================ collision_feedback.rs
struct ContactMaterial {
    float static_friction{}, dynamic_friction{}, restitution{};
};
struct CollisionSettings { // SkeletonCollisionSettings (82BE745C / 7468)
    bool enabled{};
    ContactMaterial normal_material{};
    std::array<bool, 24> compliant{};
    std::array<float, 24> priority{};
    float effect_time{};
};
struct ResponseSettings { // physics_collision layout 120 / 124 / 128 / 164
    float force_scale{}, velocity_scale{}, divisor{}, region_scale{};
};
struct FeedbackSettings {
    CollisionSettings body;
    ResponseSettings response;
    float small_object_mass{}, ground_plane_max_distance{}, ground_plane_max_angle{}, skater_scalar{}, ai_scalar{};
    V groin_offset{}, face_offset{};
    float groin_radius{}, face_radius{};
};
struct ContactBody {
    std::uint32_t state_flags{};
    float inverse_mass{};
    V linear_velocity{};
};
// ContactInfo: `normal` already carries the report-side sign; `solved_vector` is spy+80.
struct ContactReport {
    std::size_t part{};
    V normal{}, point{};
    std::uint32_t tag{}, other_group{};
    std::optional<std::int32_t> other_entity;
    ContactBody body_a{}, body_b{};
    bool side_a{};
    V solved_vector{};
};
struct CollisionInput {
    float dt{};
    V plane_point{}, plane_normal{}, reference_velocity{}, com_velocity{};
    bool ragdoll{}, disable_ground_filter{}, ai_collision_scalar{}, offboard{}, entering_offboard{}, category_600{},
        request_partial_ragdoll{};
    const std::array<F, 26>* pose{};        // physical record pose
    const std::array<V, 26>* velocities{};  // physical record velocities
    const std::array<float, 24>* part_weights{};
    const std::array<F, 26>* body_frames{}; // GetPartTransform frames (CheckConflictingContacts)
};
struct BoneContact {
    V normal{}, specific_normal{}, tangent{}, specific_tangent{}, point{};
    float force{}, specific_force{};
    std::uint32_t tag{}, specific_tag{};
    std::array<bool, 4> groups{};
};
struct ContactRegion {
    float force{}, weighted_force{}, tangent_speed{};
    std::uint32_t material_flags{};
    V normal{};
    std::optional<std::size_t> part;
};
struct ContactPlane {
    V normal{};
    std::size_t part{};
};
struct SpecificContact {
    std::size_t part{};
    V local_point{}, world_point{};
    float radius_squared{};
    bool current{}, recent{};
};
struct ContactFlags {
    bool material_6{}, noncompliant{}, compliant{} /* 4070 */, recovering{}, group_8{}, nonboard{}, ragdoll{}, conflicting{},
        impaled{}, has_impulse{} /* 4077 */, foot_board{}, material_10{}, material_11{}, material_12{}, any{};
};

class CollisionFeedback {
public:
    FeedbackSettings settings;
    std::array<float, 24> contact_age{}, priority{};
    std::array<bool, 24> compliant{}, current{};
    std::array<BoneContact, 24> bones{};
    std::array<ContactRegion, 8> regions{};
    std::vector<ContactPlane> planes;
    std::array<SpecificContact, 2> specific{};
    V highest_normal{0.f, 1.f, 0.f, 0.f}, foot_normal{0.f, 1.f, 0.f, 0.f};
    std::array<V, 2> material_normals{};
    // drive_weight = mUnrideableContact (SkeletonCollision +0xFBC): 1 until a contact / request starts the timer (it is read by
    // the drive update before the first collision update of a run)
    float timer{}, drive_weight{1.f}, maximum_priority{};
    std::array<float, 3> wipeout_times{};
    float maximum_skater_force{};
    std::int32_t other_skater{-1};
    float maximum_group_8_force{}, maximum_group_11_force{}, material_12_height{};
    ContactFlags flags{};

    // Constructor 82BD5F48 / 6038 plus the final Body constructor Reset.
    explicit CollisionFeedback(const FeedbackSettings& s) : settings(s) {
        specific = {SpecificContact{23, s.groin_offset, {}, s.groin_radius * s.groin_radius, false, false},
                    SpecificContact{1, s.face_offset, {}, s.face_radius * s.face_radius, false, false}};
        compliant = s.body.compliant;
        planes.reserve(20);
    }
    // 82BD5DA0 preserves compliant settings, specific-point histories and 4082.
    void reset() {
        const auto keep_specific = specific;
        const auto keep_compliant = compliant;
        const bool any = flags.any;
        *this = CollisionFeedback(settings);
        specific = keep_specific;
        compliant = keep_compliant;
        flags.any = any;
    }
    // SetUpNormal 82BE7280: Reset, then the authored priority and compliant settings.
    void set_up_normal() {
        reset();
        priority = settings.body.priority;
        compliant = settings.body.compliant;
    }

    // 82BD4A30.
    void update(const CollisionInput& in, const std::vector<ContactReport>& reports) {
        begin_frame(in);
        const float reference_speed = vec::length(in.reference_velocity);
        const V direction = vec::normalize(in.reference_velocity);
        for (const auto& report : reports) {
            if (report.part >= 24) throw std::runtime_error("SkeletonCollision report part exceeds native 24-part array");
            const std::size_t part = report.part;
            const std::uint32_t material = (report.tag >> 7) & 31u;
            flags.any = true;
            if (report.other_group == 4 && (part == 15 || part == 16 || part == 19 || part == 20)) flags.foot_board = true;
            if (material == 6) flags.material_6 = true;
            if (material == 12) { flags.material_12 = true; material_12_height = report.point[1]; }
            if (ignore_ground(in, report)) continue;
            observe_normal(in.ragdoll, report, material);
            bool is_specific = false;
            for (auto& point : specific) {
                const V delta = vec::sub(report.point, point.world_point);
                if (part == point.part && vec::dot(delta, delta) < point.radius_squared) {
                    point.current = point.recent = true;
                    is_specific = true;
                }
            }
            if (planes.size() >= 20) continue; // precedes priority replacement and all force recording
            contact_age[part] = 0.f;
            current[part] = true;
            if (priority[part] > maximum_priority) { maximum_priority = priority[part]; planes.clear(); }
            if (priority[part] == maximum_priority) planes.push_back({report.normal, part});
            const float mass_a = mass(report.body_a), mass_b = mass(report.body_b);
            const float other_mass = report.side_a ? mass_b : mass_a;
            const bool small = other_mass > 0.0001f && other_mass < settings.small_object_mass;
            const float factor = ((mass_b + mass_a) / (mass_b * mass_a)) * bits(0x3991A2B5u);
            const float weighted_force = vec::length(vec::scale(report.solved_vector, factor)) * (*in.part_weights)[part];
            const V part_velocity = (*in.velocities)[part];
            V own_velocity{};
            if (in.ragdoll) own_velocity = vec::scale(vec::add(in.com_velocity, part_velocity), 0.5f);
            else if (in.offboard || in.entering_offboard) { own_velocity = in.com_velocity; own_velocity[1] = 0.f; }
            else own_velocity = vec::clamp_length(vec::scale(direction, vec::dot(part_velocity, direction)), reference_speed);
            const ContactBody& other = report.side_a ? report.body_b : report.body_a;
            const V relative = vec::sub(other.linear_velocity, own_velocity);
            float force = std::fabs(vec::dot(relative, report.normal));
            if (small) force *= 0.5f;
            switch (report.other_group) {
            case 5:
                force *= in.ai_collision_scalar ? settings.ai_scalar : settings.skater_scalar;
                maximum_skater_force = maximum(maximum_skater_force, force);
                if (report.other_entity) other_skater = *report.other_entity;
                flags.nonboard = true;
                break;
            case 8:
                flags.group_8 = true;
                maximum_group_8_force = maximum(maximum_group_8_force, force);
                flags.nonboard = true;
                break;
            case 11:
                maximum_group_11_force = maximum(maximum_group_11_force, force);
                flags.nonboard = true;
                break;
            case 4: break;
            default: flags.nonboard = true; break;
            }
            if (part > 0) {
                record_force(report, is_specific, relative, force, weighted_force);
                timer = settings.body.effect_time;
            }
            if (!compliant[part] || small) flags.noncompliant = true;
            else flags.compliant = true;
            flags.has_impulse = flags.compliant || in.offboard;
        }
        if (in.ragdoll) flags.impaled = check_impaled();
        else flags.conflicting = check_conflicting(in);
        const float duration = settings.body.effect_time;
        if (duration == 0.f) drive_weight = 1.f;
        else {
            const float ratio = timer / duration;
            const float low = -ratio >= 0.f ? 0.f : ratio;
            drive_weight = 1.f - (1.f - low >= 0.f ? low : 1.f);
        }
        flags.recovering = drive_weight < 1.f;
    }

    // Fill 82BD60C8: the region responses and the accumulated 196 / 200 times.
    std::array<float, 8> fill_response(const std::array<V, 26>& velocities, const std::array<float, 24>& weights) {
        const auto& t = settings.response;
        const auto dot = [](const V& a, const V& b) { return (a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]; };
        const auto positive = [](float v) { return -v >= 0.f ? 0.f : v; };
        const auto clamp = [&](float v) { v = positive(v); return 1.f - v >= 0.f ? v : 1.f; };
        std::array<float, 8> output{};
        for (std::size_t i = 0; i < 8; ++i) {
            const auto& r = regions[i];
            if (!r.part) continue;
            const V& v = velocities[*r.part];
            const float speed = dot(v, v) <= bits(0x3DCCCCCDu) ? 0.f : 1.f;
            const float force = r.force <= 0.5f ? 0.f : 1.f;
            const float inverse = 1.f / t.divisor;
            const float normal_speed = std::fabs(dot(v, r.normal));
            wipeout_times[1] = std::fma((inverse * t.force_scale) * force, r.force, wipeout_times[1]);
            wipeout_times[0] = std::fma((inverse * t.velocity_scale) * normal_speed, speed, wipeout_times[0]);
            const float value = (normal_speed * weights[*r.part]) * t.region_scale;
            const float floor = bits(0x3A83126Fu);
            output[i] = clamp(floor - value >= 0.f ? floor : value);
        }
        wipeout_times[0] = clamp(wipeout_times[0]);
        wipeout_times[1] = clamp(wipeout_times[1]);
        return output;
    }

    // 82BD5A00: the angular interval of the active contact planes.
    V filter_error(const V& error, const V& axis) const {
        const V projected = vec::sub(error, vec::scale(axis, vec::dot(error, axis)));
        const V direction = vec::normalize(projected);
        if (vec::dot(direction, direction) < 0.1f) return projected;
        const float half_pi = bits(0x3FC90FDBu);
        float minimum = half_pi, maximum = -half_pi;
        bool found = false;
        for (const auto& plane : planes) {
            const V normal = vec::normalize(vec::sub(plane.normal, vec::scale(axis, vec::dot(plane.normal, axis))));
            if (vec::dot(normal, normal) < 0.1f) continue;
            const float angle = signed_angle(xyz0(direction), xyz0(normal), xyz0(axis)); // riding collision_response
            const float turns = angle * bits(0x3E22F983u);
            const float fractional = turns - std::floor(turns);
            const float centered = fractional - (fractional > 0.5f ? 1.f : 0.f);
            const float wrapped = centered * bits(0x40C90FDBu);
            if (wrapped > -half_pi && wrapped < half_pi) {
                if (wrapped < minimum) minimum = wrapped;
                if (wrapped > maximum) maximum = wrapped;
                found = true;
            }
        }
        const float angle = (maximum + minimum) * 0.5f;
        const float magnitude = found ? grind::math::native_cos(angle) : 0.f;
        // 82BD35B8: rotation about the axis, product / FMA order and standalone trig kept.
        const float c = grind::math::native_cos(angle), s = anim::input::native_sin(angle);
        const float x = axis[0], y = axis[1], z = axis[2];
        const float sx = s * x, sy = s * y, sz = s * z, t = 1.f - c, tx = t * x, ty = t * y, tz = t * z;
        const float rotation[3][3] = {{std::fma(x, tx, c), std::fma(tx, y, sz), tx * z - sy},
                                      {ty * x - sz, std::fma(ty, y, c), std::fma(ty, z, sx)},
                                      {std::fma(tz, x, sy), tz * y - sx, std::fma(z, tz, c)}};
        V result{};
        for (std::size_t i = 0; i < 3; ++i)
            result[i] = std::fma(rotation[2][i], projected[2], std::fma(rotation[1][i], projected[1], rotation[0][i] * projected[0])) * magnitude;
        return result;
    }

private:
    static V xyz0(const V& v) { return {v[0], v[1], v[2], 0.f}; }
    static float mass(const ContactBody& b) { return 1.f / (b.state_flags == 1 ? 0.001f : b.inverse_mass); }
    static float maximum(float a, float b) { return a - b >= 0.f ? a : b; }
    void begin_frame(const CollisionInput& in) {
        timer -= in.dt;
        wipeout_times[2] += in.dt;
        flags = ContactFlags{};
        flags.ragdoll = in.ragdoll;
        planes.clear();
        maximum_priority = 0.f;
        maximum_skater_force = 0.f;
        other_skater = -1;
        maximum_group_8_force = maximum_group_11_force = material_12_height = 0.f;
        highest_normal = {0.f, -1.f, 0.f, 0.f};
        foot_normal = {};
        material_normals = {V{0.f, -1.f, 0.f, 0.f}, V{0.f, -1.f, 0.f, 0.f}};
        for (std::size_t part = 0; part < 24; ++part) {
            contact_age[part] -= in.dt;
            current[part] = false;
            bones[part] = BoneContact{};
        }
        for (auto& region : regions) { const auto keep = region.material_flags; region = ContactRegion{}; region.material_flags = keep; }
        if (!in.ragdoll) wipeout_times = {};
        for (auto& point : specific) {
            point.recent = point.recent && in.ragdoll;
            point.current = false;
            point.world_point = vec::transform((*in.pose)[point.part], point.local_point);
        }
        if (in.request_partial_ragdoll) timer = settings.body.effect_time;
    }
    bool ignore_ground(const CollisionInput& in, const ContactReport& report) const {
        if (in.ragdoll || (in.disable_ground_filter && !in.category_600)) return false;
        const float distance = vec::dot(in.plane_normal, vec::sub(report.point, in.plane_point));
        const float threshold = in.offboard ? 0.3f : settings.ground_plane_max_distance;
        return distance < threshold &&
               (in.offboard || std::fabs(vec::dot(report.normal, in.plane_normal)) > settings.ground_plane_max_angle);
    }
    void observe_normal(bool ragdoll, const ContactReport& report, std::uint32_t material) {
        const V& normal = report.normal;
        if (normal[1] > highest_normal[1]) highest_normal = normal;
        if (ragdoll) {
            if (material == 10 && normal[1] > material_normals[0][1]) { material_normals[0] = normal; flags.material_10 = true; }
            else if (material == 11 && normal[1] > material_normals[1][1]) { material_normals[1] = normal; flags.material_11 = true; }
        } else if ((report.part == 15 || report.part == 19) && normal[1] > foot_normal[1]) {
            foot_normal = normal;
        }
    }
    void record_force(const ContactReport& report, bool is_specific, const V& relative, float force, float weighted_force) {
        // Original read-only table 820CFCB0; part 0 is not a region participant.
        static constexpr std::array<std::size_t, 24> region_of{99, 0, 1, 2, 2, 2, 1, 3, 3, 3, 1, 1, 1, 1, 1, 6, 6, 4, 4, 7, 7, 5, 5, 1};
        auto& bone = bones[report.part];
        auto& region = regions[region_of[report.part]];
        const float previous = is_specific ? bone.specific_force : bone.force;
        const V tangent = force > previous || force > region.force ? vec::cross(relative, report.normal) : V{};
        if (force > previous) {
            if (is_specific) {
                bone.specific_force = force;
                bone.specific_normal = report.normal;
                bone.specific_tangent = tangent;
                bone.specific_tag = report.tag;
            } else {
                bone.force = force;
                bone.normal = report.normal;
                bone.tangent = tangent;
                bone.point = report.point;
                bone.tag = report.tag;
            }
            bone.groups[0] = bone.groups[0] || report.other_group == 8;
            bone.groups[1] = bone.groups[1] || report.other_group == 11;
            bone.groups[2] = bone.groups[2] || report.other_group == 5;
            bone.groups[3] = bone.groups[3] || !(report.other_group == 8 || report.other_group == 11 || report.other_group == 5);
        }
        if (force > region.force) {
            region = ContactRegion{force, weighted_force, vec::length(tangent), report.tag & 0x7Fu, report.normal, report.part};
        }
    }
    // 82BD5770: GetPartTransform frames, not the animation pose.
    bool check_conflicting(const CollisionInput& in) const {
        for (std::size_t i = 0; i < 8; ++i) {
            const auto& a = regions[i];
            if (!a.part || !(a.force > 0.f) || !compliant[*a.part]) continue;
            for (std::size_t j = 0; j < 8; ++j) {
                const auto& b = regions[j];
                if (!b.part || i == j || !(b.force > 0.f) || !compliant[*b.part]) continue;
                if (vec::dot(a.normal, b.normal) < -0.7f &&
                    vec::dot(vec::sub((*in.body_frames)[*b.part][3], (*in.body_frames)[*a.part][3]), a.normal) < 0.f)
                    return true;
            }
        }
        return false;
    }
    bool check_impaled() const {
        for (std::size_t i = 1; i < 23; ++i) {
            const auto& a = bones[i];
            if (!(a.force > 0.f)) continue;
            for (std::size_t j = i + 1; j < 24; ++j) {
                const auto& b = bones[j];
                if (b.force > 0.f && vec::dot(a.normal, b.normal) < -0.99f && std::fabs(vec::dot(a.normal, vec::sub(a.point, b.point))) < 0.03f)
                    return true;
            }
        }
        return false;
    }
};

// ============================================================ errors.rs
struct NormalError {
    V impulse{};                 // Skeleton16272
    std::array<V, 2> extra{};    // 16288 / 16304
    float maximum_error{};       // Skeleton16384
};
struct PoseErrors {
    std::array<V, 24> parts{};   // SkeletonState 4752
    std::array<V, 2> extra{};    // 5136 / 5152
    std::array<V, 3> targets{};  // 5168 / 5184 / 5200 (UpdateExtraTargets)
    // 82BEBEA8: actual part-frame errors against the drive frames through the root.
    void update(const std::array<F, 26>& pose, const F& animation_to_world, const std::array<F, 24>& drive_frames) {
        parts[0] = {};
        for (std::size_t part = 1; part < 24; ++part) parts[part] = vec::sub(pose[part][3], vec::transform(animation_to_world, drive_frames[part][3]));
        for (std::size_t i = 0; i < 2; ++i) extra[i] = vec::sub(pose[24 + i][3], targets[1 + i]);
    }
    // 82BE2438.
    NormalError normal_response(const CollisionFeedback& collision, const V& support_normal) const {
        static constexpr std::array<std::size_t, 8> order{23, 17, 18, 16, 21, 22, 20, 1};
        std::array<V, 8> filtered{};
        for (std::size_t i = 0; i < 8; ++i) filtered[i] = collision.filter_error(parts[order[i]], support_normal);
        V impulse = filtered[0];
        for (std::size_t i = 1; i < 8; ++i) if (vec::dot(filtered[i], filtered[i]) > vec::dot(impulse, impulse)) impulse = filtered[i];
        return {impulse, {}, maximum_error()};
    }
    NormalError partial_response() const { return {extra[0], extra, maximum_error()}; }
    float maximum_error() const {
        static constexpr std::array<std::size_t, 8> order{23, 17, 18, 16, 21, 22, 20, 1};
        const V& c0 = parts[order[0]];
        const V& c1 = parts[order[1]];
        V m = vec::dot(c0, c0) > vec::dot(c1, c1) ? c0 : c1;
        for (std::size_t i = 2; i < 8; ++i) if (vec::dot(parts[order[i]], parts[order[i]]) > vec::dot(m, m)) m = parts[order[i]];
        return vec::length(m);
    }
};

// ============================================================ board_ground.rs (82C07D20)
inline constexpr float kWheelLineLength = 0.2f; // 3E4CCCCD
struct WheelLineHit {
    float fraction{};
    V normal{};
    std::uint32_t surface_tag{};
};
struct WheelLineState {
    std::array<V, 4> normals{V{0.f, 1.f, 0.f, 0.f}, V{0.f, 1.f, 0.f, 0.f}, V{0.f, 1.f, 0.f, 0.f}, V{0.f, 1.f, 0.f, 0.f}};
    std::array<float, 4> distances{};
    std::array<std::uint32_t, 4> physics_surfaces{}, audio_surfaces{}, seam_patterns{};
    float minimum_distance{};
    // 82C079E0.
    void publish(const std::array<std::optional<WheelLineHit>, 4>& hits) {
        minimum_distance = kWheelLineLength;
        for (std::size_t i = 0; i < 4; ++i) {
            physics_surfaces[i] = audio_surfaces[i] = seam_patterns[i] = 0;
            if (!hits[i]) continue;
            const float distance = hits[i]->fraction * kWheelLineLength;
            minimum_distance = distance - minimum_distance >= -0.f ? minimum_distance : distance;
            normals[i] = hits[i]->normal;
            distances[i] = distance;
            physics_surfaces[i] = (hits[i]->surface_tag >> 7) & 31u;
            audio_surfaces[i] = hits[i]->surface_tag & 0x7Fu;
            seam_patterns[i] = (hits[i]->surface_tag >> 12) & 0xFu;
        }
    }
};
struct BoardContactReport {
    std::size_t part{};               // BodyId: wheels 0..3, trucks 4 / 5, deck 6
    V normal{}, position{}, relative_linear_velocity{};
    std::uint16_t other_surface{};
    // The other body is a Sk8::Physics::Body of the same entity as the board (Body+32, written by the
    // SkateboardBody / SkeletonBody constructors 82C067F4 / 82BE4620): the rider's own skeleton.
    bool own_entity{};
    // ==== DMO physics ==== the other body's group when it is another entity's assembly (82C07F50: *(*(other +24) +24)), 0 for the
    // static world: a DMO 12 / 14 (cLivingWorldCollisionBody::Create 82E0E338 / 82E0E3E8), a pedestrian's skater capsule 11
    // (cLWPedestrianCollision::InitCollisionBodies 82E268C8).
    std::uint32_t other_group{};
    // ==== DMO physics ==== the other body's linear velocity (82D9C818: *(*(other +24) +8) +76 -> +32; zero for a static body), read
    // by the group-12 case at 82C0806C.
    V other_linear_velocity{};
};
struct PartGroundContact {
    bool in_contact{};
    V normal{0.f, 1.f, 0.f, 0.f}, point{}, relative_velocity{};
};
struct BoardGround {
    std::array<PartGroundContact, 7> parts{};
    std::array<V, 7> previous_velocities{};
    V closing_velocity{};
    float maximum_closing_speed{}, opposing_contact{}, surface_twelve_height{};
    std::uint32_t collision_flags{};
    V overall_normal{0.f, 1.f, 0.f, 0.f}, wheel_normal{0.f, 1.f, 0.f, 0.f};
    std::array<bool, 4> valid_wheel_normals{};
    std::uint8_t part_contact_count{}, wheel_contact_count{};
    std::array<float, 4> wheel_angular_drag{};
    // Audio tags from solved wheel contacts (the same packed surface word used
    // by the wheel-line queries, but sourced from the actual physics reports).
    std::array<std::uint32_t, 4> wheel_audio_surfaces{};
    std::array<std::uint32_t, 3> part_audio_surfaces{};
    // HOST switch (--host-board-own-contacts): the rider's own skeleton contacts count as board part contacts
    // (the reference's board_reports.rs routing, before the 82C07F38..7F4C entity test was ported).
    bool host_own_entity_contacts{};
    // ==== nate pop ==== HOST diagnostics: which kind of record gave this tick's closing velocity, and a test switch that drops
    // the rider's own records before the closing velocity (SKATE3_TEST_OWN_CLOSING=0).
    bool closing_from_own_entity{}, test_skip_own_entity_closing{};

    // PostPhysics 82C082B8..8444: only the previous velocities (the accelerations are not read here).
    void sample_velocities(const std::array<V, 7>& velocities) { previous_velocities = velocities; }

    // 82C07D20 over the static world and attached-body reports, in report order. alignment_active / alignment_flag_1044: the board's
    // +0x20C0 bit 0x40 (the possession alignment is on: the same bit 82C08370 tests before the alignment release) and +0x414 (the
    // Alignment's flag_1044, the word after factor_1040 +0x410), read by the group-12 case.
    void update(const std::vector<BoardContactReport>& reports, const WheelLineState& lines, const V& reckoning_up,
                float maximum_ground_angle_degrees, bool board_wiping_out, bool alignment_active = false, bool alignment_flag_1044 = false) {
        const V up{0.f, 1.f, 0.f, 0.f};
        const auto dot = [](const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        const auto scale = [](const V& v, float s) { return V{v[0] * s, v[1] * s, v[2] * s, 0.f}; };
        const auto add = [](const V& a, const V& b) { return V{a[0] + b[0], a[1] + b[1], a[2] + b[2], 0.f}; };
        parts.fill(PartGroundContact{});
        closing_velocity = {};
        closing_from_own_entity = false;
        maximum_closing_speed = 0.f;
        surface_twelve_height = 0.f;
        collision_flags &= 0x01FF'FFFFu;
        overall_normal = up;
        valid_wheel_normals.fill(true);
        wheel_audio_surfaces = {};
        part_audio_surfaces = {};
        float highest_y = -2.f;
        std::optional<std::size_t> highest_part;
        float minimum_projection = 1.f, maximum_projection = -1.f;
        std::array<std::uint32_t, 7> surfaces{};
        for (std::size_t i = 0; i < 4; ++i) surfaces[i] = lines.physics_surfaces[i];
        for (const auto& report : reports) {
            const std::size_t i = report.part;
            if (i == 6) {
                const float projection = dot(report.normal, reckoning_up);
                minimum_projection = minimum_projection - projection >= 0.f ? projection : minimum_projection;
                maximum_projection = maximum_projection - projection >= 0.f ? maximum_projection : projection;
            }
            // 82C07ED0..7F2C: the OLD part velocity.
            if (report.own_entity && test_skip_own_entity_closing && !host_own_entity_contacts) continue; // HOST test switch
            const float closing = -dot(report.normal, previous_velocities[i]);
            if (!(closing <= maximum_closing_speed)) {
                maximum_closing_speed = closing;
                closing_velocity = scale(report.normal, -closing);
                closing_from_own_entity = report.own_entity;
            }
            // 82C07F30..7F4C (TU3 listing): a contact whose other body (record+76) is a Body of the board's own
            // entity (+32 equal, i.e. the rider's skeleton) skips the rest of the record (82C0822C): no surface,
            // no part contact (844 + part, 82C0819C), no normal / point. The deck projection range and the closing
            // velocity above are taken before the test. host_own_entity_contacts: the previous (reference) behaviour.
            if (report.own_entity && !host_own_entity_contacts) continue;
            // ==== DMO physics ==== 82C07F50..82C080D0: another entity's body sets a collision flag by its group, then the record is
            // handled as a ground contact (below, 82C080D4). 12 -> 0x10000000, plus 0x4000000 (82C08048..82C080A0) when the alignment is
            // on with its flag_1044 and 82D9C818's velocity of the other body . -(the record normal) > 1.0 (f29 = 0x8231A844; the
            // listing's vmsum3fp128 v37, v38, v39 = the velocity . -normal, IDA prints v70 for v38); 13 / 14 -> 0x20000000 and
            // contactNormalValid[part] = 0 (the port keeps the four wheels' flags); 11 (a pedestrian's skater capsule, the DeckLab's
            // external capsules) -> 0x8000000. RECOVERED. Not ported: 4 (another board: 0x40000000 when the deck's y . normal > 0.92,
            // f27 = 0x820C6CF8): the port has no second skater's board.
            switch (report.other_group) {
            case 12:
                collision_flags |= 0x1000'0000u;
                if (alignment_active && alignment_flag_1044 && dot(report.other_linear_velocity, scale(report.normal, -1.f)) > 1.f)
                    collision_flags |= 0x0400'0000u;
                break;
            case 13:
            case 14: collision_flags |= 0x2000'0000u; if (i < 4) valid_wheel_normals[i] = false; break;
            case 11: collision_flags |= 0x0800'0000u; break;
            default: break;
            }
            const std::uint32_t surface = (static_cast<std::uint32_t>(report.other_surface) >> 7) & 31u;
            if (surface == 12) { collision_flags |= 1u << 25; surface_twelve_height = report.position[1]; }
            if (i < 4) wheel_audio_surfaces[i] = report.other_surface & 0x7Fu;
            else { surfaces[i] = surface; part_audio_surfaces[i - 4] = report.other_surface & 0x7Fu; }
            auto& contact = parts[i];
            if (!contact.in_contact || report.normal[1] > contact.normal[1]) {
                contact.normal = report.normal;
                contact.point = report.position;
                contact.relative_velocity = report.relative_linear_velocity;
            }
            if (contact.normal[1] > highest_y) { highest_y = contact.normal[1]; highest_part = i; }
            contact.in_contact = true;
        }
        const float range = maximum_projection - minimum_projection;
        opposing_contact = -range >= 0.f ? 0.f : range;
        for (std::size_t i = 0; i < 7; ++i) if (parts[i].in_contact && surfaces[i] == 8) collision_flags |= 1u << 31;
        const V reference_normal = highest_part ? parts[*highest_part].normal : wheel_normal;
        for (std::size_t i = 0; i < 4; ++i)
            if (!parts[i].in_contact) {
                if (lines.distances[i] < bits(0x3D8F5C29u)) parts[i].normal = lines.normals[i];
                else valid_wheel_normals[i] = false;
            }
        part_contact_count = wheel_contact_count = 0;
        for (std::size_t i = 0; i < 7; ++i) part_contact_count += parts[i].in_contact ? 1 : 0;
        for (std::size_t i = 0; i < 4; ++i) wheel_contact_count += parts[i].in_contact ? 1 : 0;
        const float angle_radians = maximum_ground_angle_degrees * bits(0x3C8EFA35u);
        const float minimum_up_dot = grind::math::native_cos(angle_radians);
        V sum{};
        for (std::size_t i = 0; i < 4; ++i) {
            const auto& contact = parts[i];
            if (valid_wheel_normals[i] && dot(contact.normal, reckoning_up) > minimum_up_dot &&
                angle_between(reference_normal, contact.normal) < bits(0x3F490FDBu))
                sum = add(sum, contact.normal);
            const float drag = contact.in_contact ? (board_wiping_out ? bits(0x3D23D70Au) : 0.f) : bits(0x3BC49BA6u);
            wheel_angular_drag[i] = drag * bits(0x426FFFFFu);
        }
        const float squared = dot(sum, sum);
        if (wheel_contact_count > 0 && squared > bits(0x37800000u)) {
            overall_normal = scale(sum, inverse_length_squared(squared, 2));
            wheel_normal = overall_normal;
        } else {
            V support{};
            for (const std::size_t i : {std::size_t{6}, std::size_t{4}, std::size_t{5}}) // deck, front truck, back truck
                if (parts[i].in_contact) support = add(support, parts[i].normal);
            const float magnitude = length(support);
            if (magnitude > bits(0x3C23D70Au)) {
                float inverse = anim::input::reciprocal_estimate(magnitude);
                for (int k = 0; k < 2; ++k) inverse = std::fma(inverse, std::fma(-inverse, magnitude, 1.f), inverse);
                overall_normal = scale(support, inverse);
            }
        }
    }
};

} // namespace skate3::viewer::reference::feedback
