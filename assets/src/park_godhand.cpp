// SPDX-License-Identifier: GPL-3.0-only
// skate.Park editor GodHand (TU3 0x8288BAF0 and callees). See park_godhand.hpp for the scope and evidence.
// Arithmetic: float throughout like the VMX/FPU code; fused multiply-add only where the TU3 code has fmadds (camera smoothing).
// TU3's XMVectorSinCos / Tan are approximations; the host libm is used here (difference ~1e-7, not checked bit-for-bit).
#include "skate3/assets/park_godhand.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace skate3::assets {

namespace {

using V3 = GodHandVec3;

// ---- TU3 code constants (named with their TU3 addresses; tuning values come from db.big) ----
constexpr float kFltEpsilon = 1.1920929e-07f;     // 0x82181128 (cast / move "is non-zero" tests)
constexpr float kAxisEpsilon = 1.5258789e-05f;    // 0x821810F8 (same-axis / same-direction tests, stored-rotation test)
constexpr float kNormaliseEpsilon = 0.f;          // 0x830BD350 (bss, 0 in the image: normalise only if length > 0)
constexpr float kMovingEpsilon = 0.0001f;         // 0x8288C148 literal (analog "moving" test)
constexpr float kDegToRad = 0.017453292f;         // 0x8206D110 kInclineAngle / literal
constexpr float kStepRotationDegrees = 90.0f;     // 0x82181C50
constexpr float kRotationStepMax = 0.15f;         // 0x82888CE0 literal (also 0x82181C54)
constexpr float kElevateAccelStart = 0.3f;        // 0x82181C5C / 0x8288C310 literal
constexpr float kElevateAccelStep = 0.15f;        // 0x82181C54
constexpr float kElevateAccelMax = 3.0f;          // 0x82181C58
constexpr float kStepMoveSmall = 0.75f;           // 0x8288C310 literal
constexpr float kStepMoveLarge = 2.25f;           // 0x8288C310 literal
constexpr int kStepMoveLargeAfter = 3;            // 0x8288C310 (counter +6052 >= 3)
constexpr float kMoveStepFraction = 0.1f;         // 0x828883D8 literal (10 sub-steps)
constexpr float kFixedCameraZoomRatio = 0.2f;     // 0x8288C310 literal
constexpr float kCameraCastRadius = 0.4f;         // 0x82886500 literal
constexpr float kVolumeNearestMargin = 0.0001f;   // 0x82887F38 / 0x82889B40 literal
constexpr float kSnapSearchPad = 0.75f;           // 0x8288A5E0 literal
constexpr float kSnapToleranceA = 0.025f, kSnapToleranceB = 0.75f, kSnapToleranceC = 0.f, kSnapToleranceD = 0.3f; // 0x82889F58
constexpr float kSnapAcceptThreshold = 0.2f;      // 0x82181C4C (0x8288AC90)
constexpr float kAutoZoomHalf = 0.5f;             // 0x8288D488 (k5_OSideJumpScalar)
constexpr float kEnterEyeMargin = 0.6f;           // 0x8288B708 vector (0.6, 0.6, 0.6)
constexpr V3 kEnterFallbackEyeOffset{8.f, 8.f, 0.f}; // 0x8288B708
constexpr float kCursorSpeedBias = 0.4999f;       // 0x822F94C0
constexpr float kCursorSpeedScale = 10.0f;        // 0x821963E4
constexpr int kCameraCategoryWorld = 1, kCameraCategoryAll = 3; // 0x82886500 cast categories
constexpr V3 kUp{0.f, 1.f, 0.f};                  // rw::math::vpu::detail::gJVector
constexpr float kPreviewSpin = 0.01f;             // 0x82887568 literal: the catalogue preview turns 0.01 rad per tick
constexpr float kPreviewFitAngle = 0.39269909f;   // 0x822F8B48 (pi / 8) for XMVectorTan in 0x828877A0 (IDA labels the base
                                                  // 0x822F8600 "__real@424c0000"; that word holds 57.2958, the load is +0x548)

V3 add(const V3& a, const V3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V3 sub(const V3& a, const V3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V3 mul(const V3& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const V3& a, const V3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V3 cross(const V3& a, const V3& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float length(const V3& a) { return std::sqrt(dot(a, a)); }
V3 normalised(const V3& a) { // vrsqrtefp + Newton steps, vsel(length > 0x830BD350)
    const float l = length(a);
    return l > kNormaliseEpsilon ? mul(a, 1.f / l) : V3{};
}
bool any_abs_greater(const V3& a, float eps) { return std::fabs(a[0]) > eps || std::fabs(a[1]) > eps || std::fabs(a[2]) > eps; }
bool any_greater(const V3& a, float eps) { return a[0] > eps || a[1] > eps || a[2] > eps; }

V3 rows_dir(const ParkRows& m, const V3& v) { return add(add(mul(m[0], v[0]), mul(m[1], v[1])), mul(m[2], v[2])); }
V3 rows_point(const ParkRows& m, const V3& v) { return add(rows_dir(m, v), m[3]); }
ParkRows identity_rows() { return ParkRows{V3{1, 0, 0}, V3{0, 1, 0}, V3{0, 0, 1}, V3{0, 0, 0}}; }
ParkRows compose(const ParkRows& rel, const ParkRows& frame) { // rel * frame (row vectors)
    return ParkRows{rows_dir(frame, rel[0]), rows_dir(frame, rel[1]), rows_dir(frame, rel[2]), rows_point(frame, rel[3])};
}
ParkRows inverse(const ParkRows& m) {
    const V3 c0 = cross(m[1], m[2]), c1 = cross(m[2], m[0]), c2 = cross(m[0], m[1]);
    const float det = dot(m[0], c0);
    const float inv = det != 0.f ? 1.f / det : 0.f;
    ParkRows r{V3{c0[0] * inv, c1[0] * inv, c2[0] * inv}, V3{c0[1] * inv, c1[1] * inv, c2[1] * inv},
               V3{c0[2] * inv, c1[2] * inv, c2[2] * inv}, V3{}};
    r[3] = mul(rows_dir(r, m[3]), -1.f);
    return r;
}
// Rodrigues rotation about a unit axis, right-handed (INFERRED: the RW convention, same sense as park_rows_yaw; the VMX matrix
// build in 0x82888990 is garbled).
V3 rotate_vec(const V3& v, const V3& axis, float c, float s) {
    return add(add(mul(v, c), mul(cross(axis, v), s)), mul(axis, dot(axis, v) * (1.f - c)));
}
// Math::Matrix44AffineFromLookAtUpEyePos (INFERRED: RW at = normalise(lookAt - eye), right = normalise(up x at), up' = at x right).
void look_at(const V3& look, const V3& up, const V3& eye, V3& x, V3& y, V3& z) {
    z = normalised(sub(look, eye));
    x = normalised(cross(up, z));
    y = cross(z, x);
}
// Math::AngleBetweenVectorsOnPlane (INFERRED): signed angle from v1 to v2 about the plane normal n, after projecting both.
float angle_on_plane(const V3& v1, const V3& v2, const V3& n) {
    const V3 a = sub(v1, mul(n, dot(v1, n))), b = sub(v2, mul(n, dot(v2, n)));
    return std::atan2(dot(cross(a, b), n), dot(a, b));
}
float normalise_angle(float a) { // Math::Angle::Normalize (INFERRED: wrap into [-pi, pi])
    constexpr float kPi = 3.14159265f, kTwoPi = 6.28318531f;
    while (a > kPi) a -= kTwoPi;
    while (a < -kPi) a += kTwoPi;
    return a;
}
float fsel(float test, float ge, float lt) { return test >= 0.f ? ge : lt; }

float be_f32(std::span<const std::uint8_t> raw, std::size_t off) {
    if (raw.size() < off + 4) throw std::runtime_error("GodHand tuning: short value");
    const std::uint32_t u = (std::uint32_t(raw[off]) << 24) | (std::uint32_t(raw[off + 1]) << 16) | (std::uint32_t(raw[off + 2]) << 8) | raw[off + 3];
    float f;
    static_assert(sizeof(f) == sizeof(u));
    std::memcpy(&f, &u, sizeof(f));
    return f;
}

} // namespace

// ---- tuning ----
std::string_view godhand_tuning_key_name(GodHandTuningKey k) {
    switch (k) {
    case GodHandTuningKey::Default: return "default";
    case GodHandTuningKey::ObjectSpawner: return "object_spawner";
    case GodHandTuningKey::Manipulate: return "manipulate";
    case GodHandTuningKey::FreeCam: return "free_cam";
    }
    return "default";
}

std::optional<GodHandTuningKey> godhand_tuning_key_from_hash(std::uint32_t low32) {
    for (int i = 0; i < 4; ++i) {
        const auto k = static_cast<GodHandTuningKey>(i);
        if (static_cast<std::uint32_t>(attrib_hash64(godhand_tuning_key_name(k))) == low32) return k;
    }
    return std::nullopt;
}

// Sk8::PointGraphEval::Evaluate 0x82481E10 (INFERRED: linear between neighbouring points, clamped to the end points).
float GodHandSpeedGraph::evaluate(float t) const {
    if (t <= x[0]) return y[0];
    for (std::size_t i = 1; i < x.size(); ++i) {
        if (t <= x[i]) {
            const float dx = x[i] - x[i - 1];
            if (dx <= 0.f) return y[i];
            return y[i - 1] + (y[i] - y[i - 1]) * ((t - x[i - 1]) / dx);
        }
    }
    return y[7];
}

// Field reads of 0x8288C310 / 0x8288CE40 / 0x82886CC8 / 0x828863A0 / 0x8288D488 / 0x828883D8 / 0x82887568 / 0x82887B78 /
// 0x82889F58 (RECOVERED hashes; the code passes the low 32 bits to Attrib::Collection::GetData).
GodHandTuning load_godhand_tuning(const AttribDatabase& db, GodHandTuningKey key) {
    const auto collection = [&](std::string_view cls, std::string_view name) -> const AttribCollection& {
        const AttribCollection* c = db.find_collection(cls, name);
        if (!c) throw std::runtime_error("GodHand tuning: missing collection " + std::string(cls) + "." + std::string(name));
        return *c;
    };
    const auto value = [&](const AttribCollection& c, std::uint64_t field) -> const AttribValue& {
        const auto r = db.resolve_field(c, field);
        if (!r || !r->value) throw std::runtime_error("GodHand tuning: missing field " + attrib_hex_name(field));
        return *r->value;
    };
    const auto f32 = [&](const AttribCollection& c, std::uint64_t field) { return value(c, field).as_float(); };
    const auto flag = [&](const AttribCollection& c, std::uint64_t field) {
        const auto& v = value(c, field);
        return !v.raw.empty() && v.raw[0] != 0;
    };
    GodHandTuning t;
    t.key = key;
    const auto& od = collection("objectdropper", godhand_tuning_key_name(key));
    t.horizontal_speed = f32(od, 0xBF2D64741246823Full);
    t.elevate_speed = f32(od, 0x23E188CB1C0B3760ull);
    t.zoom_cursor_speed = f32(od, 0x0756B823F352DA22ull);
    t.zoom_moves_cursor = flag(od, 0xD41775D720BA7D9Eull);
    t.rotate_rate = f32(od, 0x32D332B6A37CB956ull);
    t.camera_yaw_rate = f32(od, 0xD5ABC2A4567B072Full);
    t.camera_pitch_rate = f32(od, 0xE2A0591E7E13858Cull);
    t.camera_zoom_rate = f32(od, 0x5A1E29986CA4DCFCull);
    t.fit_fov_degrees = f32(od, 0x7F95A55E58B1CC17ull);
    t.fit_min_distance = f32(od, 0xC4A69E25CD2DC747ull);
    t.fit_max_distance = f32(od, 0xD9DEC2550CCCE506ull);
    const auto& graph = value(od, 0xD6BCD32064145E72ull).raw; // Sk8::PointNegGraphData8, 80 bytes
    for (std::size_t i = 0; i < 4; ++i) t.speed_graph.header[i] = be_f32(graph, 4 * i);
    for (std::size_t i = 0; i < 8; ++i) {
        t.speed_graph.x[i] = be_f32(graph, 0x10 + 4 * i);
        t.speed_graph.y[i] = be_f32(graph, 0x30 + 4 * i);
    }
    const auto& ec = collection("editor_cursor", "objectdropper");
    t.leash_enabled = flag(ec, 0x26835378D7B948AFull);
    t.leash_radius = f32(ec, 0x893DA1B966231D76ull);
    t.leash_height = f32(ec, 0x0B2454C666410860ull);
    t.pick_length = f32(ec, 0xE1CD8EB7B8E57904ull);
    t.pick_radius = f32(ec, 0x1E93420AA852ED21ull);
    t.snap_distance = f32(ec, 0xB0C05776CE3E2630ull);
    t.snap_angle_degrees = f32(ec, 0x31255295B85ECC39ull);
    t.cursor_visual_free = f32(ec, 0x15EBF2E33CECD2F7ull);
    t.cursor_visual_held = f32(ec, 0x9745F74AEB5231D5ull);
    t.cursor_visual_scale = f32(ec, 0x152E78A29D757762ull);
    t.cursor_visual_free_b = f32(ec, 0xC425B92F9E0C26C1ull);
    const auto& cam = collection("editor_camera", "objectdropper");
    t.camera_min_distance = f32(cam, 0x7F9E4FD28E069D0Bull);
    t.camera_max_distance = f32(cam, 0xC1D41A1A66112171ull);
    t.camera_start_distance = f32(cam, 0x61D0436EB466B4C3ull);
    t.camera_start_pitch_degrees = f32(cam, 0x93D10E5C9044D9ECull);
    t.camera_smoothing = f32(cam, 0xF648C92478E50280ull);
    t.pitch_min_held_degrees = f32(cam, 0x2355E78BA27DE039ull);
    t.pitch_min_free_degrees = f32(cam, 0x0F3107CDC2702A9Eull);
    t.pitch_max_held_degrees = f32(cam, 0x42414237536F3CDFull);
    t.pitch_max_free_degrees = f32(cam, 0xD506436BE5C56398ull);
    // skatepark_presentation (optional: render-side colours)
    const auto colours = [&](std::string_view name, std::initializer_list<std::uint64_t> fields) {
        std::vector<std::array<float, 4>> out;
        const AttribCollection* c = db.find_collection("skatepark_presentation", name);
        if (!c) return out;
        for (const std::uint64_t f : fields) {
            const auto r = db.resolve_field(*c, f);
            if (!r || !r->value || r->value->raw.size() < 16) continue;
            out.push_back({be_f32(r->value->raw, 0), be_f32(r->value->raw, 4), be_f32(r->value->raw, 8), be_f32(r->value->raw, 12)});
        }
        return out;
    };
    t.selection_colours = colours("selection", {0xD6FCB5BC06496E85ull, 0x89ED956F70FD3D33ull, 0x68D93199C308D602ull,
                                                0x911768CAC046237Aull, 0xB615F65272C68A0Cull});
    t.axis_colours = colours("axis", {0x598BAB26F7E37624ull, 0x3C8F20DA377C1264ull});
    return t;
}

std::array<GodHandTuning, 4> load_godhand_tunings(const AttribDatabase& db) {
    std::array<GodHandTuning, 4> out;
    for (int i = 0; i < 4; ++i) out[static_cast<std::size_t>(i)] = load_godhand_tuning(db, static_cast<GodHandTuningKey>(i));
    return out;
}

// PROVISIONAL (see header): the SnappingBatch matcher is not ported.
std::optional<GodHandSnapResult> godhand_provisional_snap(const GodHandSnapQuery& q, std::span<const GodHandSnapPoint> from_local,
                                                          std::span<const GodHandSnapPoint> to_world) {
    std::optional<GodHandSnapResult> best;
    float best_d = std::numeric_limits<float>::max();
    for (const auto& f : from_local) {
        const V3 fp = rows_point(q.frame, f.rows[3]);
        const V3 fz = normalised(rows_dir(q.frame, f.rows[2]));
        for (const auto& t : to_world) {
            const float d = length(sub(t.rows[3], fp));
            if (d > q.distance || d >= best_d) continue;
            const float c = std::clamp(dot(fz, normalised(t.rows[2])), -1.f, 1.f);
            if (std::acos(c) > q.angle_radians) continue;
            best_d = d;
            GodHandSnapResult r;
            r.frame = q.frame;
            r.frame[3] = add(q.frame[3], sub(t.rows[3], fp));
            r.set_index = 0;
            best = r;
        }
    }
    return best;
}

// ---- GodHand ----
// ctor 0x8288B2E8 (options (b & 7) | 0xC0, speed 1.0, signs 1.0) + cursor ctor 0x828871B8 (+12 = 1, +15 = 1, +16 = 1, +80 = 0.25,
// +84 / +88 from editor_cursor, +492 = 1, +504 = 4) + camera ctor 0x828863A0 via 0x8288B2E8. RECOVERED.
GodHand::GodHand(std::array<GodHandTuning, 4> tunings, GodHandWorld world) : tunings_(std::move(tunings)), world_(std::move(world)) {
    options_ = static_cast<std::uint8_t>(kGodHandOptionSnap | kGodHandOptionCollision); // (0 & 7) | 0xC0
    elevate_accel_ = kElevateAccelStart;
    visual80_ = 0.25f; // 0x828871B8 literal
    visual84_ = tuning().cursor_visual_scale;
    visual88_ = tuning().cursor_visual_free_b;
}

// 0x8288DC58 RECOVERED: flags -> +6060, speed -> +6064, invert signs, cursor+16 = bit7 (snap), cursor+492 = bit6 (collision).
void GodHand::set_options(std::uint8_t flags, float cursor_speed) {
    options_ = flags;
    speed_ = cursor_speed;
    sign_x_ = (flags & kGodHandOptionInvertX) ? -1.f : 1.f;
    sign_y_ = (flags & kGodHandOptionInvertY) ? -1.f : 1.f;
    snap_on_ = (flags & kGodHandOptionSnap) != 0;
    allow_collision_ = (flags & kGodHandOptionCollision) != 0;
}

// GetCurrentCursorSpeed 0x825B5730 RECOVERED: clamp(int((speed - 0.4999) * 10), 0, 10).
int GodHand::cursor_speed_level() const {
    return std::clamp(static_cast<int>((speed_ - kCursorSpeedBias) * kCursorSpeedScale), 0, 10);
}

// 0x8288B6A0 RECOVERED: switch the objectdropper instance (+5976) by key.
void GodHand::set_tuning(GodHandTuningKey key) { key_ = key; }

// 0x8288DBC8 RECOVERED: cursor+12 / +13, and the hover (else held) item state = colouring ? 1 : 0.
void GodHand::set_validity_flags(bool colouring, bool check_always) {
    validity_colouring_ = colouring;
    check_always_ = check_always;
    if (hover_) hover_state_ = colouring ? 1 : 0;
    else if (held_) held_state_ = colouring ? 1 : 0;
}

// 0x8288DB00 RECOVERED: +6048 = on; when on: cursor+272 = 1 and the camera rows +5760..+5808 are copied to +5488..+5551 (cursor
// +288..+351; only the eye +336 is read, by 0x828877A0); +6049 = 1. Off leaves +272 to the next tick's publish (0x8288BAF0).
void GodHand::set_preview(bool on) {
    preview_ = on;
    if (on) {
        preview_matrix_ = true;
        preview_eye_ = cam_.eye;
    }
    preview_ui_ = true;
}

// FE 825CC4F8 RECOVERED (stb 5864 / stfs 5840, 5844 at 0x825CC80C..0x825CC820; leaving 0x825CC5CC): see the header.
void GodHand::set_fixed_camera(bool on) {
    fixed_camera_ = on;
    cam_fixed_look_ = on;
    if (on) {
        yaw_delta_ = 0.f;
        pitch_delta_ = 0.f;
    }
}

// ---- park volumes ----
// 0x82885C90 RECOVERED: inside any volume when |dot(row_i, p - centre)| <= extent_i + margin_i for the three axes. No volumes = no.
bool GodHand::inside_volumes(const V3& p, const V3& margin) const {
    for (const auto& v : volumes_) {
        const V3 d = sub(p, v.rows[3]);
        bool in = true;
        for (std::size_t i = 0; i < 3 && in; ++i) in = std::fabs(dot(v.rows[i], d)) <= v.extent[i] + margin[i];
        if (in) return true;
    }
    return false;
}

// 0x82885E80 RECOVERED: per volume clamp the local coordinates to +-(extent - margin), keep the closest (<= : later volumes win
// ties), stop once the squared distance is <= FLT_EPSILON. No volumes = the point itself.
V3 GodHand::nearest_in_volumes(const V3& p, float margin) const {
    V3 result = p;
    float best = std::numeric_limits<float>::max();
    for (const auto& v : volumes_) {
        const V3 d = sub(p, v.rows[3]);
        V3 local{dot(v.rows[0], d), dot(v.rows[1], d), dot(v.rows[2], d)};
        V3 c{};
        for (std::size_t i = 0; i < 3; ++i) {
            const float e = v.extent[i] - margin;
            const float lo = fsel(-e - local[i], -e, local[i]);
            c[i] = fsel(e - lo, lo, e);
        }
        const V3 diff = sub(c, local);
        const float d2 = dot(diff, diff);
        if (d2 - best <= 0.f) {
            best = d2;
            result = rows_point(v.rows, c);
            if (!(d2 > kFltEpsilon)) break;
        }
    }
    return result;
}

// 0x82887E88 RECOVERED: unless forced, a position outside every volume is refused (an empty volume list accepts all).
bool GodHand::set_cursor(const V3& p, bool force) {
    if (!force && !volumes_.empty() && !inside_volumes(p, V3{})) return false;
    cursor_ = p;
    return true;
}

// 0x82887F38 RECOVERED: else the nearest valid point (margin 0.0001).
bool GodHand::set_cursor_clamped(const V3& p) {
    if (set_cursor(p, false)) return true;
    return set_cursor(nearest_in_volumes(p, kVolumeNearestMargin), false);
}

// 0x82888F28 RECOVERED: translate the held item by the cursor delta (item vt+8 get, vt+32 set).
void GodHand::translate_held(const V3& delta) {
    if (!any_abs_greater(delta, kFltEpsilon) || !held_) return;
    held_->frame[3] = add(held_->frame[3], delta);
}

// ---- held object helpers ---- (item vtable roles RECOVERED from 0x82885580..0x82885808 / 0x8288AB50; the frame + relative
// members representation is this port's: one held item in TU3, a group item for several)
ParkRows GodHand::display_frame() const { return held_->snap_frame ? *held_->snap_frame : held_->frame; } // item vt+28
V3 GodHand::held_center(const ParkRows& frame) const { return rows_point(frame, held_->center); }          // item vt+12
std::vector<GodHandItem> GodHand::world_items(const ParkRows& frame) const {
    std::vector<GodHandItem> out = held_->items;
    for (auto& it : out) it.rows = compose(it.rows, frame);
    return out;
}
std::vector<GodHandItem> GodHand::held_items() const { return held_ ? world_items(display_frame()) : std::vector<GodHandItem>{}; }
ParkRows GodHand::held_frame() const { return held_ ? display_frame() : identity_rows(); }

// Builds the held object: a single item is its own frame (TU3's held item); several items become one group (kind 2) whose
// bounds are the union of the members' boxes in the frame (PROVISIONAL for groups: the group provider 0x82879FF0 is not read).
GodHand::Held GodHand::make_held(std::span<const GodHandItem> items, const ParkRows& frame, int kind) const {
    Held h;
    h.kind = kind;
    h.frame = frame;
    if (items.size() == 1) {
        GodHandItem it = items[0];
        it.rows = identity_rows();
        h.items.push_back(it);
        h.center = it.bounds_center;
        h.size = it.bounds_size;
        h.modifier_free = it.modifier_free_placement;
        return h;
    }
    const ParkRows to_frame = inverse(items[0].rows);
    V3 lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    V3 hi{-lo[0], -lo[1], -lo[2]};
    for (const auto& src : items) {
        GodHandItem it = src;
        it.rows = compose(src.rows, to_frame);
        h.modifier_free = h.modifier_free || src.modifier_free_placement;
        for (int corner = 0; corner < 8; ++corner) {
            const V3 l{src.bounds_center[0] + src.bounds_size[0] * ((corner & 1) ? 0.5f : -0.5f),
                       src.bounds_center[1] + src.bounds_size[1] * ((corner & 2) ? 0.5f : -0.5f),
                       src.bounds_center[2] + src.bounds_size[2] * ((corner & 4) ? 0.5f : -0.5f)};
            const V3 p = rows_point(it.rows, l);
            for (std::size_t i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], p[i]); hi[i] = std::max(hi[i], p[i]); }
        }
        h.items.push_back(it);
    }
    h.center = mul(add(lo, hi), 0.5f);
    h.size = sub(hi, lo);
    return h;
}

// 0x82889940 RECOVERED: provider vt+56(held, matrix, collision flag); with the leash (spawner) also a ray (radius 0, category 3)
// from the leash anchor to the item position must be clear.
bool GodHand::test_placement(const ParkRows& frame) const {
    if (!held_) return true;
    bool ok = true;
    if (world_.can_place) {
        const auto items = world_items(frame);
        ok = world_.can_place(items, allow_collision_);
    }
    if (leash_ && ok && world_.sphere_cast) ok = !world_.sphere_cast(leash_anchor_, frame[3], 0.f, kCameraCategoryAll).has_value();
    return ok;
}

// 0x82889A98 RECOVERED: state 0, provider vt+32 (release), held = 0, snap set = none, +510 = +509 = 0.
void GodHand::release_held() {
    if (!held_) return;
    held_state_ = 0;
    if (world_.release) {
        const auto items = world_items(display_frame());
        world_.release(items);
    }
    held_.reset();
    snap_set_ = kGodHandSnapNone;
    snap_changed_ = false;
    snapped_ = false;
}

// 0x82887FA8 RECOVERED (VMX decoded from the ASM): d = ref - a*dot(ref, a) - b*dot(ref, b), normalised (zero if degenerate);
// the held item's axis row with the largest |dot(row_i, d)|, signed (>= 0 -> +). Ties go to row 2, then row 1.
V3 GodHand::nearest_item_axis(const V3& ref, const V3& a, const V3& b) const {
    if (!held_) return kUp;
    const V3 d = normalised(sub(sub(ref, mul(a, dot(ref, a))), mul(b, dot(ref, b))));
    const ParkRows& m = held_->frame;
    const V3 local{dot(m[0], d), dot(m[1], d), dot(m[2], d)};
    const float ax = std::fabs(local[0]), ay = std::fabs(local[1]), az = std::fabs(local[2]);
    std::size_t i;
    if (ax <= ay) i = ay <= az ? 2 : 1;
    else i = ax <= az ? 2 : 0;
    return mul(m[i], local[i] >= 0.f ? 1.f : -1.f);
}

// 0x828882A8 RECOVERED: mode-3 axes: cursor+144 = item axis nearest the flat camera forward, +160 = nearest cross(up, forward)
// orthogonalised against +144; +140 = 1; with `bake` 0x8288AB50. (The "forward non-zero" test is INFERRED as |F|^2 > eps.)
void GodHand::refresh_step_axes(bool bake) {
    if (!held_) return;
    const V3& f = cam_.flat_forward;
    if (!(dot(f, f) > kFltEpsilon)) return;
    const V3 side = cross(kUp, f);
    step_fwd_axis_ = nearest_item_axis(f, V3{}, V3{});
    step_side_axis_ = nearest_item_axis(side, step_fwd_axis_, V3{});
    axes_valid_ = true;
    if (bake) bake_snap();
}

// 0x8288BF28 RECOVERED: cursor+176 (pitch axis, unless locked by +208) = item axis nearest the camera X without its up part;
// +192 = item axis nearest the camera Z without its up and +176 parts.
void GodHand::refresh_rotate_axes(bool reset) {
    if (reset) pitch_axis_locked_ = false;
    if (!held_) return;
    if (!pitch_axis_locked_) pitch_axis_ = nearest_item_axis(cam_.x_axis, kUp, V3{});
    fwd_axis_ = nearest_item_axis(cam_.z_axis, kUp, pitch_axis_);
}

// 0x8288AB50 RECOVERED: bake the snapped pose into the held item and recentre the cursor on it: matrix = vt+28; clear the snap
// (+510, +504 = 4, +509, vt+40, +508); if the item centre at that matrix is inside the volumes, set the matrix and move the
// cursor to the item centre.
void GodHand::bake_snap() {
    if (!held_) return;
    const ParkRows m = display_frame();
    snap_changed_ = false;
    snap_set_ = kGodHandSnapNone;
    snapped_ = false;
    held_->snap_frame.reset();
    snap_pending_ = false;
    if (set_cursor(rows_point(m, held_->center), false)) {
        held_->frame = m;
        set_cursor(held_center(held_->frame), false);
    }
}

// ---- enter / leave / mode ----
// 0x8288B708 RECOVERED (argument roles from FE 0x825C79E0): volumes; cursor = clamped start; leash; camera init 0x828863A0
// (distance = target = start distance, pitch delta = start pitch, yaw 0, axes identity, eye = cursor, flat forward = +Z); eye =
// saved eye (or start + (8, 8, 0) when all ~0), kept inside the volumes shrunk by 0.6 (INFERRED margins); look at the cursor
// 0x82886B78; pitch / yaw deltas 0; unless fixed camera the cursor moves to the eye (free camera = cursor); locks 0; active.
void GodHand::enter(const GodHandEnterParams& p) {
    volumes_ = p.volumes;
    set_cursor_clamped(p.start);
    reset_rotation_ = p.frame; // a31 -> G+5568..5599 (cursor+368..400)
    leash_ = p.leash_anchor.has_value();
    if (leash_) leash_anchor_ = *p.leash_anchor;
    const auto& t = tuning();
    cam_ = Camera{};                                     // 0x828863A0
    cam_.distance = cam_.target_distance = t.camera_start_distance;
    zoom_delta_ = 0.f;
    yaw_delta_ = 0.f;
    cam_ceiling_y_ = 0.f;
    pitch_delta_ = t.camera_start_pitch_degrees * kDegToRad;
    cam_fixed_look_ = false;
    cam_no_slide_ = true;
    cam_ceiling_ = false;
    cam_.eye = cursor_;
    V3 eye = p.saved_eye;
    if (!any_greater(p.saved_eye, kFltEpsilon)) eye = add(cursor_, kEnterFallbackEyeOffset);
    if (!volumes_.empty() && !inside_volumes(eye, V3{-kEnterEyeMargin, -kEnterEyeMargin, -kEnterEyeMargin}))
        eye = nearest_in_volumes(p.saved_eye, kEnterEyeMargin);
    cam_.eye = eye;
    camera_look_at_cursor();
    pitch_delta_ = 0.f;
    yaw_delta_ = 0.f;
    // G+5864 = a9: the same byte as camera +136 (G+5728 + 136), so a fixed camera keeps looking at the cursor from this eye every
    // tick (0x82886CC8 -> 0x82886B78); G+5860 = f1, G+5866 = a6 (the height ceiling of 0x82886500). RECOVERED 0x8288B708.
    fixed_camera_ = p.fixed_camera;
    cam_fixed_look_ = p.fixed_camera;
    cam_ceiling_y_ = p.camera_ceiling_y;
    cam_ceiling_ = p.camera_ceiling;
    if (!fixed_camera_) set_cursor(eye, false);
    lock_ = 0;
    active_ = true;
    stream_focus_ = p.stream_focus;
}

// 0x8288B9E8 RECOVERED: volumes cleared, the cursor dropped (0x82887DB8: held released, hovers cleared, the placed rotation
// +224..+256 zeroed, the preview spin +352 = 0; its +512 = 0 is not ported: the spawner host sets the provider mask once), preview
// off, inactive.
void GodHand::leave() {
    volumes_.clear();
    release_held();
    hover_.reset();
    group_hover_.reset();
    hover_state_ = 0;
    group_select_ = false;
    group_members_.clear();
    last_rotation_ = {};
    preview_angle_ = 0.f;
    preview_ = false;
    preview_ui_ = true;
    active_ = false;
}

// 0x8288B4E0 RECOVERED: leaving 2 finishes the rotation step; leaving 3 clears +140, finishes the move step and the counter;
// entering 2 refreshes the rotate axes (reset) and bakes the snap; entering 3 sets the step axes and bakes.
void GodHand::set_mode(int m) {
    if (mode_ == m) return;
    if (mode_ == 2) rotation_step(false);
    else if (mode_ == 3) {
        axes_valid_ = false;
        move_step(false);
        step_counter_ = 0;
    }
    if (m == 2) {
        refresh_rotate_axes(true);
        bake_snap();
    } else if (m == 3) refresh_step_axes(true);
    mode_ = m;
}

// ---- per tick ----
// 0x8288BAF0 RECOVERED: (providers tick 1/60 and the command queue are host-side) input driver, cursor tick, camera tick, pick
// along the camera Z from the eye, then the publish: catalog preview state 3 / 4, mode-3 axes refresh, and with nothing held
// (no leash) the cursor follows the camera eye.
void GodHand::tick(const GodHandInput& in) {
    if (!active_) return;
    input_driver(in);
    cursor_tick();
    camera_tick();
    pick();
    if (held_) {
        if (preview_) { // +6049 ? 4 : 3; cursor+272 = 1 and the camera snapshot +288..+351 (eye +336)
            held_state_ = preview_ui_ ? 4 : 3;
            preview_matrix_ = true;
            preview_eye_ = cam_.eye;
        } else { // cursor+272 = 0, the snapshot = identity rows and a zero eye
            preview_matrix_ = false;
            preview_eye_ = {};
        }
        cursor_visible_ = false;
        if (mode_ == 3) refresh_step_axes(false);
    } else {
        if (!leash_) set_cursor(cam_.eye, true);
        cursor_visible_ = true;
    }
}

// 0x8288C148 RECOVERED: moving = mode not 0 / 2 and |up-down| + |fwd-back| + |right-left| > 1e-4; apply a finished snap job;
// cursor + camera input when mode != 0; while moving track LT (cursor+15; LT pressed bakes the snap) and start a snap job.
void GodHand::input_driver(const GodHandInput& in) {
    bool moving = false;
    if (mode_ != 0 && mode_ != 2) {
        const float lr = in.move_right - in.move_left, fb = in.move_forward - in.move_back, ud = in.elevate_up - in.elevate_down;
        moving = std::fabs(ud) + std::fabs(fb) + std::fabs(lr) > kMovingEpsilon;
    }
    snap_apply();
    if (mode_ != 0) {
        cursor_input(in);
        camera_input(in);
    }
    if (moving) {
        const bool advanced = in.advanced_modifier && !(lock_ & kGodHandLockModifier);
        const bool released = !advanced;
        if (released != modifier_released_) {
            modifier_released_ = released;
            if (!released) bake_snap();
        }
        snap_start();
    }
}

// 0x8288C310 RECOVERED (VMX finished from the ASM): speed v = graph(zoom ratio) * cursor speed; per-tick amounts horizontal /
// elevate (with the 0.3 -> 3.0 ramp) / zoom-cursor; mode 3 stepped pulses 0.75 m (2.25 m from the 4th) on the larger axis
// through the animated path, LT bypasses to analog; movement = F*(fwd-back) + cross(up, F)*(left-right) + up*(up-down) with F
// the flat camera forward (mode 3: the item axes); mode 2 drops the horizontal part. Mode 2 then rotates the held item:
// analog (LT or option bit3) about up / the pitch axis, else 90-degree steps queued on the .repeat pulses.
void GodHand::cursor_input(const GodHandInput& in) {
    const auto& t = tuning();
    float ratio;
    if (fixed_camera_) ratio = kFixedCameraZoomRatio;
    else ratio = (cam_.distance - t.camera_min_distance) / (t.camera_max_distance - t.camera_min_distance);
    const float v = t.speed_graph.evaluate(ratio) * speed_;
    pitch_input_ = false;
    yaw_input_ = false;
    const bool advanced = in.advanced_modifier && !(lock_ & kGodHandLockModifier);
    bool animated = false;
    if (mode_ == 1 || mode_ == 3 || mode_ == 2) {
        const float h = t.horizontal_speed * v, zc = t.zoom_cursor_speed * v, e = t.elevate_speed * v * elevate_accel_;
        const float zin = in.zoom_in * zc, zout = in.zoom_out * zc;
        float right = 0.f, left = 0.f, fwd = 0.f, back = 0.f, up = 0.f, down = 0.f;
        if (!(lock_ & kGodHandLockLeftRight)) { right = in.move_right * h; left = in.move_left * h; }
        if (!(lock_ & kGodHandLockForwardBack)) { fwd = in.move_forward * h; back = in.move_back * h; }
        if (!(lock_ & kGodHandLockElevate)) { up = in.elevate_up * e; down = in.elevate_down * e; }
        if (down + up == 0.f) elevate_accel_ = kElevateAccelStart;
        else elevate_accel_ = fsel((elevate_accel_ + kElevateAccelStep) - kElevateAccelMax, kElevateAccelMax, elevate_accel_ + kElevateAccelStep);
        if (mode_ == 3) {
            if (advanced) {
                step_counter_ = 0;
                move_step(false);
            } else {
                const float s = step_counter_ >= kStepMoveLargeAfter ? kStepMoveLarge : kStepMoveSmall;
                if (((((down + up) + back) + fwd) + left) + right == 0.f) step_counter_ = 0;
                if (!(lock_ & kGodHandLockLeftRight)) {
                    left = in.simple_move_left ? s : 0.f;
                    right = in.simple_move_right ? s : 0.f;
                }
                if (!(lock_ & kGodHandLockForwardBack)) {
                    fwd = in.simple_move_forward ? s : 0.f;
                    back = in.simple_move_back ? s : 0.f;
                }
                if (!(lock_ & kGodHandLockElevate)) {
                    up = in.simple_elevate_up ? s : 0.f;
                    down = in.simple_elevate_down ? s : 0.f;
                }
                animated = true;
                if (((((down + up) + back) + fwd) + left) + right > 0.f) ++step_counter_;
            }
            if (std::fabs(right - left) <= std::fabs(fwd - back)) left = right = 0.f;
            else fwd = back = 0.f;
        }
        V3 forward_axis = cam_.flat_forward;
        V3 side_axis = cross(kUp, cam_.flat_forward);
        if (mode_ == 3) {
            forward_axis = step_fwd_axis_;
            side_axis = step_side_axis_;
        }
        float lr = left - right, fb = fwd - back;
        if (mode_ == 2) lr = fb = 0.f;
        V3 move = add(mul(kUp, up - down), add(mul(forward_axis, fb), mul(side_axis, lr)));
        if (t.zoom_moves_cursor) move = add(mul(cam_.z_axis, zin - zout), move);
        move_cursor(move, animated);
    }
    if (mode_ == 2 && !(lock_ & kGodHandLockRotate)) {
        refresh_rotate_axes(false);
        if (advanced || (options_ & kGodHandOptionAdvancedRotate)) {
            rotation_step(false);
            const float x = (in.rotate_up - in.rotate_down) * t.rotate_rate;
            const float y = (in.rotate_right - in.rotate_left) * t.rotate_rate;
            if (std::fabs(x) <= std::fabs(y)) {
                rotate(kUp, y, false, false);
                pitch_axis_locked_ = false;
            } else {
                pitch_axis_locked_ = true;
                rotate(pitch_axis_, x, false, true);
            }
        } else {
            const float a = in.rotate_up - in.rotate_down, b = in.rotate_right - in.rotate_left;
            const float step = kStepRotationDegrees * kDegToRad;
            if (std::fabs(a) <= std::fabs(b)) {
                float sign;
                if (in.simple_rotate_right) sign = 1.f;
                else if (in.simple_rotate_left) sign = -1.f;
                else return;
                yaw_input_ = true;
                rotate(kUp, step * sign, true, false);
                pitch_axis_locked_ = false;
            } else {
                float sign;
                if (in.simple_rotate_up) sign = 1.f;
                else if (in.simple_rotate_down) sign = -1.f;
                else return;
                pitch_input_ = true;
                pitch_axis_locked_ = true;
                if (!rotate(pitch_axis_, step * sign, true, true)) {
                    refresh_rotate_axes(true);
                    pitch_axis_locked_ = true;
                    rotate(pitch_axis_, step * sign, true, true);
                }
            }
        }
    }
}

// 0x8288CE40 RECOVERED: only the larger side of each pair is added; yaw += signX * yawRate * side, pitch += signY * pitchRate *
// side (skipped with the fixed camera); zoom (mode != 0, holding, not fixed) += zoomRate * (out - in) by the larger side.
void GodHand::camera_input(const GodHandInput& in) {
    const auto& t = tuning();
    const float r = in.camera_right, l = in.camera_left, u = in.camera_up, d = in.camera_down;
    if (l <= r) {
        if (!fixed_camera_) yaw_delta_ = yaw_delta_ - -((sign_x_ * t.camera_yaw_rate) * r);
    } else if (!fixed_camera_) yaw_delta_ = -(((sign_x_ * t.camera_yaw_rate) * l) - yaw_delta_);
    if (d <= u) {
        if (!fixed_camera_) pitch_delta_ = ((sign_y_ * t.camera_pitch_rate) * u) + pitch_delta_;
    } else if (!fixed_camera_) pitch_delta_ = -(((sign_y_ * t.camera_pitch_rate) * d) - pitch_delta_);
    if (mode_ != 0) {
        const float zi = in.zoom_in, zo = in.zoom_out;
        if (zi <= zo) {
            if (!fixed_camera_ && held_) zoom_delta_ = (t.camera_zoom_rate * zo) + zoom_delta_;
        } else if (!fixed_camera_ && held_) zoom_delta_ = -((t.camera_zoom_rate * zi) - zoom_delta_);
    }
}

// 0x828883D8 RECOVERED: a move with every |component| <= FLT_EPSILON does nothing. Animated: unit direction + length into the
// step (cursor+456..488, sub-step 0.1 * length); the same direction (|diff| <= 1.5e-5) while running adds to the total.
// Direct: optional leash clamp (horizontal radius, INFERRED xz compare; vertical band), then set the cursor (nothing held:
// forced; held: kept inside the volumes) and drag the held item by the actual cursor delta.
void GodHand::move_cursor(const V3& move, bool animated) {
    if (!any_abs_greater(move, kFltEpsilon)) return;
    if (animated) {
        const float len = length(move);
        const V3 dir = len > kNormaliseEpsilon ? mul(move, 1.f / len) : V3{};
        if (move_active_) {
            if (!any_abs_greater(sub(dir, move_dir_), kAxisEpsilon)) {
                move_total_ += len;
                move_step_ = len * kMoveStepFraction;
                return;
            }
            move_step(false);
        }
        move_active_ = true;
        move_dir_ = dir;
        move_progress_ = 0.f;
        move_total_ = len;
        move_step_ = len * kMoveStepFraction;
        return;
    }
    V3 m = move;
    const auto& t = tuning();
    if (t.leash_enabled && leash_) {
        V3 p = add(cursor_, m);
        bool clamped = false;
        const V3 d = sub(p, leash_anchor_);
        const V3 flat{d[0], 0.f, d[2]};
        if (dot(flat, flat) - t.leash_radius * t.leash_radius > 0.f) {
            const V3 n = normalised(flat);
            p[0] = leash_anchor_[0] + n[0] * t.leash_radius;
            p[2] = leash_anchor_[2] + n[2] * t.leash_radius;
            clamped = true;
        }
        const float dy = leash_anchor_[1] - p[1];
        if (std::fabs(dy) > t.leash_height) {
            p[1] = fsel(dy, -t.leash_height, t.leash_height) + leash_anchor_[1];
            clamped = true;
        }
        if (clamped) m = sub(p, cursor_);
    }
    const V3 before = cursor_;
    const V3 target = add(cursor_, m);
    if (!held_) set_cursor(target, true);
    else set_cursor_clamped(target);
    translate_held(sub(cursor_, before));
}

// 0x82888890 RECOVERED: one sub-step (smooth: sign(rem) * min(|rem|, step); else the whole remainder) through the direct move;
// done when progress == total. Without a held item the step is dropped.
void GodHand::move_step(bool smooth) {
    if (!move_active_ || !held_) {
        move_active_ = false;
        return;
    }
    float amount = move_total_ - move_progress_;
    if (smooth) {
        const float sign = fsel(amount, 1.f, -1.f);
        amount = fsel(std::fabs(amount) - move_step_, move_step_, std::fabs(amount)) * sign;
    }
    move_cursor(mul(move_dir_, amount), false);
    move_progress_ += amount;
    if (move_progress_ == move_total_) move_active_ = false;
}

// Rodrigues rotation of the held item's base matrix about `axis`; the item rotates about its bounds centre (vt+12) and that
// centre is placed at the cursor: pos' = cursor + R(pos - centre) (RECOVERED from the 0x82888990 ASM; rotation sense INFERRED).
void GodHand::apply_rotation(const V3& axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    ParkRows& m = held_->frame;
    const V3 centre = held_center(m);
    for (std::size_t i = 0; i < 3; ++i) m[i] = rotate_vec(m[i], axis, c, s);
    m[3] = add(cursor_, rotate_vec(sub(m[3], centre), axis, c, s));
}

// 0x82888990 RECOVERED: no held item -> true. Direct: a running step about another axis (> 1.5e-5) is finished first, then the
// rotation is applied. Queued: a running step about the same axis accumulates; about another axis it is finished and, with
// `reject_other_axis`, false is returned; otherwise a new step starts (cursor+416..452).
bool GodHand::rotate(const V3& axis, float angle, bool queue, bool reject_other_axis) {
    if (!held_) return true;
    if (!queue) {
        if (rot_active_ && any_abs_greater(sub(axis, rot_axis_), kAxisEpsilon)) rotation_step(false);
        apply_rotation(axis, angle);
        return true;
    }
    if (rot_active_) {
        if (!any_abs_greater(sub(axis, rot_axis_), kAxisEpsilon)) {
            rot_total_ += angle;
            return true;
        }
        rotation_step(false);
        if (reject_other_axis) return false;
    }
    rot_active_ = true;
    rot_axis_ = axis;
    rot_progress_ = 0.f;
    rot_total_ = angle;
    return true;
}

// 0x82888CE0 RECOVERED: one step of the queued rotation (smooth: sign(rem) * min(|rem|, 0.15) rad; else the remainder); done when
// progress == total; dropped without a held item.
void GodHand::rotation_step(bool smooth) {
    if (!rot_active_ || !held_) {
        rot_active_ = false;
        return;
    }
    float amount = rot_total_ - rot_progress_;
    if (smooth) {
        const float sign = fsel(amount, 1.f, -1.f);
        amount = fsel(std::fabs(amount) - kRotationStepMax, kRotationStepMax, std::fabs(amount)) * sign;
    }
    rotate(rot_axis_, amount, false, false);
    rot_progress_ += amount;
    if (rot_progress_ == rot_total_) rot_active_ = false;
}

// 0x82887568 RECOVERED: clear the hover (group select: the secondary hover); rotation and move steps; held item state: snapped ->
// kept; colouring -> TestPlacement ? 2 : 5; else (!check_always || TestPlacement) ? 1 : 5; cursor visual params; without the
// preview or a snap the item's snap pose is reset (vt+40).
void GodHand::cursor_tick() {
    if (group_select_) group_hover_.reset();
    else {
        hover_.reset();
        hover_state_ = 0;
    }
    rotation_step(true);
    move_step(true);
    const auto& t = tuning();
    if (held_) {
        if (!snapped_) {
            if (validity_colouring_) held_state_ = test_placement(held_->frame) ? 2 : 5;
            else held_state_ = (!check_always_ || test_placement(held_->frame)) ? 1 : 5;
        }
        visual88_ = 1.0f; // 0x82887568 literal
        visual80_ = t.cursor_visual_held;
        if (preview_matrix_) { // cursor+272: the catalogue preview pose, then +509 = 0
            preview_pose(kPreviewSpin);
            snapped_ = false;
        } else if (!snapped_) held_->snap_frame.reset();
    } else {
        visual88_ = t.cursor_visual_free_b;
        visual80_ = t.cursor_visual_free;
    }
}

// 0x828877A0 RECOVERED (VMX read from the binutils listing; research/park_editor/remaining.md 1.4 Port): the displayed pose (item
// vt+36) of the held catalogue item. R = a turn of theta = cursor+352 about the world up axis, rows (cos, 0, -sin), (0, 1, 0),
// (sin, 0, cos) (it replaces the base rotation; the camera snapshot rows are not used); L = the bounds centre (vt+12) in the base
// matrix's frame, dot(row_i, centre - pos); the centre is put on the ray from the snapshot eye (cursor+336) through it, at
// |size| / tan(pi / 8) (size = vt+20, the local full size; |size| = 0 when size.size == 0); pos = that point - L * R. theta += spin
// afterwards (0x82887568 passes 0.01 per tick, 0x82888FE8 / 0x828891B8 pass 0). The square roots are vrsqrtefp + 2 Newton steps in
// TU3 (std::sqrt here, INFERRED within float rounding); a zero eye-to-centre vector gives NaN in TU3, the port keeps it zero.
void GodHand::preview_pose(float spin) {
    if (!held_) return;
    const ParkRows& m = held_->frame;                     // vt+8
    const float c = std::cos(preview_angle_), s = std::sin(preview_angle_);
    const ParkRows r{V3{c, 0.f, -s}, V3{0.f, 1.f, 0.f}, V3{s, 0.f, c}, V3{}};
    const V3 centre = held_center(m);                     // vt+12
    const V3 d = sub(centre, m[3]);
    const V3 local{dot(m[0], d), dot(m[1], d), dot(m[2], d)};
    const float size2 = dot(held_->size, held_->size);    // vt+20
    const float size = size2 == 0.f ? 0.f : std::sqrt(size2);
    static const float fit = std::tan(kPreviewFitAngle);  // computed once (dword_830D8840 bit 0 / flt_830D883C)
    const V3 to_centre = sub(centre, preview_eye_);
    const float l2 = dot(to_centre, to_centre);
    const V3 n = l2 > 0.f ? mul(to_centre, 1.f / std::sqrt(l2)) : V3{};
    const V3 at = add(preview_eye_, mul(n, size / fit));
    ParkRows pose = r;
    pose[3] = sub(at, rows_dir(r, local));
    preview_angle_ += spin;
    held_->snap_frame = pose;                             // vt+36 (the snapped / displayed matrix; +509 is cleared by the caller)
}

// 0x82886B78 RECOVERED: look from the eye at the cursor; distance = target = |cursor - eye|; flat forward = Z (flattened on the
// next tick).
void GodHand::camera_look_at_cursor() {
    const V3 d = sub(cursor_, cam_.eye);
    if (!any_abs_greater(d, kFltEpsilon)) return;
    cam_.distance = cam_.target_distance = length(d);
    look_at(cursor_, kUp, cam_.eye, cam_.x_axis, cam_.y_axis, cam_.z_axis);
    cam_.flat_forward = cam_.z_axis;
}

// 0x82886500 RECOVERED (with camera+137 = 1 as set by 0x828863A0, the prev-eye slide branch is dead and not ported; +138 ceiling
// kept): holding and |look - eye|^2 > eps: radius-0.4 casts look -> eye (categories 1 and 3); a category-1 hit at fraction f >
// eps pulls the eye to look + (eye - look) f; when the category-3 cast hits at f <= eps, a prev-eye -> new-eye cast decides
// between the previous eye (hit) and the pulled eye. Returns whether the eye changed (hit-fraction semantics INFERRED).
bool GodHand::camera_collision(const V3& look, V3& eye) {
    bool changed = false;
    const V3 prev = cam_.eye;
    if (cam_ceiling_ && eye[1] > cam_ceiling_y_) {
        eye[1] = cam_ceiling_y_;
        changed = true;
    }
    const V3 to_look = sub(look, eye);
    const bool cast_a = held_.has_value() && dot(to_look, to_look) > kFltEpsilon;
    const V3 moved = sub(prev, eye);
    const bool cast_b = !cam_no_slide_ && dot(moved, moved) > kFltEpsilon;
    if (!cast_a && !cast_b) return false;
    if (!world_.sphere_cast) return changed;
    const auto hit_a = world_.sphere_cast(look, eye, kCameraCastRadius, kCameraCategoryWorld);
    const auto hit_prev = world_.sphere_cast(prev, eye, kCameraCastRadius, kCameraCategoryWorld);
    const auto hit_c = world_.sphere_cast(look, eye, kCameraCastRadius, kCameraCategoryAll);
    if (cast_a && hit_a && *hit_a > kFltEpsilon && (cam_no_slide_ || hit_prev)) {
        const V3 pulled = sub(look, mul(to_look, *hit_a));
        if (!hit_c || *hit_c > kFltEpsilon) eye = pulled;
        else eye = world_.sphere_cast(prev, pulled, kCameraCastRadius, kCameraCategoryWorld) ? prev : pulled;
        return true;
    }
    return changed;
}

// 0x82886CC8 RECOVERED (VMX decoded from the ASM): nothing held negates pitch and yaw deltas and uses distance 0 (eye = cursor);
// held: target += zoom, clamp [min, max], distance += (target - distance) * smoothing (fmadds), pitch clamp held [5, 80] deg
// else free [-80, 60]; local direction d = (sin yaw cos p, -sin p, cos yaw cos p) with p the clamped pitch increment, world D =
// X d.x + Y d.y + Z d.z; eye = cursor - D * distance; collision (held: distance = |eye - cursor|, target too when zooming);
// look-at matrix; flat forward = Z without y, normalised; deltas cleared.
void GodHand::camera_tick() {
    const auto& t = tuning();
    if (cam_fixed_look_) camera_look_at_cursor();
    else {
        const bool holding = held_.has_value();
        if (!holding) pitch_delta_ = -pitch_delta_;
        const float cur = normalise_angle(angle_on_plane(cam_.flat_forward, cam_.z_axis, cam_.x_axis)) + pitch_delta_;
        float dist = 0.f;
        float clamped;
        if (holding) {
            cam_.target_distance = zoom_delta_ + cam_.target_distance;
            const float lo = fsel(t.camera_min_distance - cam_.target_distance, t.camera_min_distance, cam_.target_distance);
            cam_.target_distance = fsel(t.camera_max_distance - lo, lo, t.camera_max_distance);
            cam_.distance = std::fma(cam_.target_distance - cam_.distance, t.camera_smoothing, cam_.distance);
            dist = cam_.distance;
            const float pmin = t.pitch_min_held_degrees * kDegToRad, pmax = t.pitch_max_held_degrees * kDegToRad;
            const float a = fsel(pmin - cur, pmin, cur);
            clamped = fsel(pmax - a, a, pmax);
        } else {
            yaw_delta_ = -yaw_delta_;
            const float pmin = t.pitch_min_free_degrees * kDegToRad, pmax = t.pitch_max_free_degrees * kDegToRad;
            const float a = fsel(pmin - cur, pmin, cur);
            clamped = fsel(pmax - a, a, pmax);
        }
        const float pitch = (clamped - cur) + pitch_delta_;
        const float sy = std::sin(yaw_delta_), cy = std::cos(yaw_delta_), sp = std::sin(pitch), cp = std::cos(pitch);
        const V3 d{sy * cp, -sp, cy * cp};
        const V3 dir = add(add(mul(cam_.y_axis, d[1]), mul(cam_.x_axis, d[0])), mul(cam_.z_axis, d[2]));
        const V3 look = cursor_;
        V3 eye = sub(look, mul(dir, dist));
        if (camera_collision(look, eye) && holding) {
            const float l = length(sub(eye, look));
            cam_.distance = l;
            if (zoom_delta_ != 0.f) cam_.target_distance = l;
        }
        if (holding) look_at(look, kUp, eye, cam_.x_axis, cam_.y_axis, cam_.z_axis);
        else look_at(add(eye, dir), kUp, eye, cam_.x_axis, cam_.y_axis, cam_.z_axis);
        cam_.eye = eye;
        cam_.flat_forward = cam_.z_axis;
    }
    V3 f = cam_.flat_forward;
    f[1] = 0.f;
    cam_.flat_forward = normalised(f);
    yaw_delta_ = 0.f;
    pitch_delta_ = 0.f;
    zoom_delta_ = 0.f;
}

// 0x82887B78 RECOVERED: nothing held: each unmasked provider casts radius 0.35 for 200 m from the eye along the camera Z; the
// nearest hit (strict <, so the first provider wins ties) becomes the hover (group select: the secondary hover); hover state =
// colouring ? 1 : 0.
void GodHand::pick() {
    if (held_) return;
    const auto& t = tuning();
    std::optional<GodHandPick> best;
    float best_d = std::numeric_limits<float>::max();
    if (world_.pick) {
        for (int kind = 0; kind < 3; ++kind) {
            if (provider_mask_ & (1u << kind)) continue;
            auto hit = world_.pick(kind, cam_.eye, cam_.z_axis, t.pick_length, t.pick_radius);
            if (hit && hit->distance < best_d) {
                best_d = hit->distance;
                best = std::move(hit);
            }
        }
    }
    if (best) {
        if (group_select_) group_hover_ = best->item;
        else hover_ = best->item;
    }
    if (!group_select_ && hover_) hover_state_ = validity_colouring_ ? 1 : 0;
}

// ---- FE actions ----
// 0x8288D1F0 RECOVERED: without the leash the cursor first goes to eye + Z * distance (kept in the volumes); then 0x828891B8:
// drop hovers / held; matrix = identity or the list's first matrix; the rotation of a new (catalog) item is the last placed one
// (cursor+224..256) unless none is stored; position = cursor unless the list matrix is used; kind = the item's or 2 for a list;
// with the list matrix the cursor moves to the item centre; snap job cleared.
bool GodHand::hold_new(std::span<const GodHandItem> items, bool use_list_matrix) {
    if (!leash_) set_cursor_clamped(add(mul(cam_.z_axis, cam_.distance), cam_.eye));
    if (items.empty()) return false;
    group_select_ = false;
    hover_.reset();
    hover_state_ = 0;
    group_hover_.reset();
    release_held();
    ParkRows m = identity_rows();
    if (use_list_matrix) m = items[0].rows;
    // "no stored rotation": no lane of the three rows has |v| > 1.5e-5 (vandc with the sign mask, vcmpgtfp. all-false)
    const bool unset = !any_abs_greater(last_rotation_[0], kAxisEpsilon) && !any_abs_greater(last_rotation_[1], kAxisEpsilon) &&
                       !any_abs_greater(last_rotation_[2], kAxisEpsilon);
    if (unset || use_list_matrix) last_rotation_ = {m[0], m[1], m[2]};
    else {
        m[0] = last_rotation_[0];
        m[1] = last_rotation_[1];
        m[2] = last_rotation_[2];
    }
    if (!use_list_matrix) m[3] = cursor_;
    const int kind = items.size() <= 1 ? items[0].kind : 2;
    // A list without its matrix keeps the members' arrangement relative to the first item (PROVISIONAL for groups).
    held_ = make_held(items, m, kind);
    // RECOVERED: 0x828891B8 calls provider vt+20 (terrain 0x8287D708) with a4 = "no list matrix", which hands it on as vt+24's a5
    // (terrain 0x8287BD28, DMO 0x828827C0): the item is created at the matrix, then moved so its bounds centre (vt+12) is on the
    // requested position (the cursor). With the list matrix the item stays and the cursor goes to its centre instead.
    if (use_list_matrix) set_cursor_clamped(held_center(held_->frame));
    else held_->frame[3] = sub(cursor_, rows_dir(held_->frame, held_->center));
    if (preview_matrix_) preview_pose(0.f); // cursor+272: 0x828877A0(cursor, 0)
    snap_pending_ = false;
    return true;
}

// 825D15C8 (sim part) + 0x82888FE8 RECOVERED: without the leash (G+5328 == 0) the cursor goes to camera eye + forward * camera
// distance (G+5808 + G+5792 * G+5848, kept in the volumes by 0x82887F38); then C+14 = 0, the hover / group hover are released
// (0x82889DA0 / 0x82889E38), the held item too (0x82889A98); the matrix = the last placed rotation (cursor+224..256; when none is
// stored, identity, which is stored) at the cursor; provider[kind] vt+24(id, matrix, tint, a5 = 1, a6 = 0) creates the item (its
// catalogue tint); with cursor+272 the preview pose 0x828877A0(cursor, 0); +508 = 0. 825D15C8 then writes G+6049 = the item's
// unlock state (held state 4 / 3).
// vt+24's a5 (RECOVERED, terrain 0x8287BD28 at 0x8287BD80..BDF0, DMO 0x828827C0): after the create, W = the item's world bounds
// centre (pos + rows * piece+0xB0; the DMO's vt+56), then rows = the requested rows and pos = requested - (W - requested): the
// bounds centre lands on the requested position, the cursor. So the catalogue item sits with its middle on the cursor: the
// catalogue camera looks at the cursor (G+5864), 0x828877A0's eye -> centre ray is the view axis and the preview spins in the
// middle of the screen; the item A keeps is held by its middle. (INFERRED: IDA prints the two VMX128 registers of 0x8287BDC8 /
// 0x8287BDEC as v92 / v91, read here as v60 / v59, the only values the function has loaded.)
bool GodHand::hold_preview(const GodHandItem& item, bool unlocked) {
    if (!leash_) set_cursor_clamped(add(cam_.eye, mul(cam_.z_axis, cam_.distance)));
    group_select_ = false;
    hover_.reset();
    hover_state_ = 0;
    group_hover_.reset();
    release_held();
    ParkRows m = identity_rows();
    const bool unset = !any_abs_greater(last_rotation_[0], kAxisEpsilon) && !any_abs_greater(last_rotation_[1], kAxisEpsilon) &&
                       !any_abs_greater(last_rotation_[2], kAxisEpsilon);
    if (unset) last_rotation_ = {m[0], m[1], m[2]};
    else {
        m[0] = last_rotation_[0];
        m[1] = last_rotation_[1];
        m[2] = last_rotation_[2];
    }
    m[3] = sub(cursor_, rows_dir(m, item.bounds_center)); // vt+24 a5 = 1: the bounds centre on the cursor
    held_ = make_held(std::span<const GodHandItem>(&item, 1), m, item.kind);
    if (preview_matrix_) preview_pose(0.f);
    snap_pending_ = false;
    preview_ui_ = unlocked;
    return true;
}

// 0x82888DA8 RECOVERED (manipulate L-stick click, FE 825CA178 key 11 / 825C66D8): the held item's rotation becomes cursor+368..400
// (G.Enter's a31: identity in the park editor, the skater's heading frame in the open world) and its bounds centre is put on the
// cursor: L = dot(row_i, centre (vt+12) - pos) in the base matrix (vt+8); pos = cursor - L * rows; set by vt+32 (the base matrix:
// a snapped item keeps showing its snap pose until the next snap pass); cursor+224..256 (the placed rotation the next catalogue
// item uses) = the same rows. Height and position are not reset (the cursor stays). TU3 reads cursor+0 without a null test (the FE
// only calls it while holding).
bool GodHand::reset_held() {
    if (!held_) return false;
    const ParkRows& m = held_->frame;
    const V3 d = sub(held_center(m), m[3]);
    const V3 local{dot(m[0], d), dot(m[1], d), dot(m[2], d)};
    ParkRows r{reset_rotation_[0], reset_rotation_[1], reset_rotation_[2], V3{}};
    r[3] = sub(cursor_, rows_dir(r, local));
    held_->frame = r;
    last_rotation_ = reset_rotation_;
    return true;
}

// 0x8288D488 RECOVERED: (no leash, holding) needed = max(world x, world y extent) / 2 / tan(fov / 2); target' = clamp(max(current
// eye-cursor distance, needed), fit min, fit max); unless the camera is fixed: zoom delta += target' - target.
void GodHand::auto_zoom() {
    if (leash_ || !held_) return;
    const auto& t = tuning();
    const float cur = length(sub(cam_.eye, cursor_));
    const ParkRows m = display_frame();
    const V3& s = held_->size;
    const float wx = std::fabs(m[0][0]) * s[0] + std::fabs(m[1][0]) * s[1] + std::fabs(m[2][0]) * s[2];
    const float wy = std::fabs(m[0][1]) * s[0] + std::fabs(m[1][1]) * s[1] + std::fabs(m[2][1]) * s[2];
    const float extent = fsel(wx - wy, wx, wy) * kAutoZoomHalf;
    const float needed = extent / std::tan(t.fit_fov_degrees * kAutoZoomHalf * kDegToRad);
    const float a = fsel(cur - needed, cur, needed);
    const float b = fsel(t.fit_min_distance - a, t.fit_min_distance, a);
    if (!fixed_camera_ && held_) {
        const float c = fsel(t.fit_max_distance - b, b, t.fit_max_distance);
        zoom_delta_ = (c - cam_.target_distance) + zoom_delta_;
    }
}

// 0x8288D418 + 0x82889B40 RECOVERED: only when nothing is held: the hover (a group needs members) is re-created as the held copy
// (provider vt+48); the cursor jumps to the item centre, or when that is outside the volumes the nearest valid point and the
// item is moved so its centre lands there; group select ends; auto-zoom; +5968 = 1.
bool GodHand::pick_up_hover() {
    if (held_) return false;
    std::vector<GodHandItem> sources;
    if (group_select_) { // the group box (kind 2) path: PROVISIONAL, its members are the explicit selection
        if (group_members_.empty()) return false;
        sources = group_members_;
        group_members_.clear();
        group_hover_.reset();
    } else {
        if (!hover_) {
            group_select_ = false;
            return false;
        }
        sources.push_back(*hover_);
        hover_.reset();
        hover_state_ = 0;
    }
    std::vector<GodHandItem> items;
    for (const auto& src : sources) {
        std::vector<GodHandItem> got = world_.pick_up ? world_.pick_up(src) : std::vector<GodHandItem>{src};
        items.insert(items.end(), got.begin(), got.end());
    }
    if (!items.empty()) {
        held_ = make_held(items, items[0].rows, items.size() <= 1 ? items[0].kind : 2);
        const V3 c = held_center(held_->frame);
        if (!set_cursor(c, false)) {
            const V3 n = nearest_in_volumes(c, kVolumeNearestMargin);
            held_->frame[3] = add(held_->frame[3], sub(n, c));
            set_cursor(n, false);
        }
    }
    group_select_ = false;
    if (!held_) return false;
    auto_zoom();
    picked_ = true;
    return true;
}

// 0x8288D280 + 0x828897E8 RECOVERED: finish the rotation and move steps; TestPlacement at the displayed matrix (fail = false,
// nothing changes); state 0; provider vt+52 commit; held = 0, snap cleared, the placed rotation remembered; the cursor returns to
// the camera eye (no leash).
bool GodHand::place() {
    if (!held_) return false;
    rotation_step(false);
    move_step(false);
    const ParkRows m = display_frame();
    if (!test_placement(m)) return false;
    held_state_ = 0;
    if (world_.commit) {
        const auto items = world_items(m);
        world_.commit(items);
    }
    held_.reset();
    snap_set_ = kGodHandSnapNone;
    snap_changed_ = false;
    snapped_ = false;
    last_rotation_ = {m[0], m[1], m[2]};
    if (!leash_) set_cursor(cam_.eye, true);
    return true;
}

// 0x8288D330 RECOVERED: release the held copy (0x82889A98), the cursor returns to the camera eye (no leash).
void GodHand::cancel() {
    release_held();
    if (!leash_) set_cursor(cam_.eye, true);
}

// 0x8288D398 + 0x82889D08 RECOVERED: provider vt+36 delete; true -> held = 0 (the snap bytes are left as they were, as TU3
// does), cursor to the eye (no leash).
bool GodHand::delete_held() {
    if (!held_) return false;
    const auto items = world_items(display_frame());
    if (!world_.remove || !world_.remove(items)) return false;
    held_.reset();
    held_state_ = 0;
    if (!leash_) set_cursor(cam_.eye, true);
    return true;
}

// 0x8288D798 RECOVERED: nothing held and a hover: provider vt+36 delete -> hover = 0.
bool GodHand::delete_hover() {
    if (held_ || !hover_) return false;
    const GodHandItem h = *hover_;
    if (!world_.remove || !world_.remove(std::span<const GodHandItem>(&h, 1))) return false;
    hover_.reset();
    hover_state_ = 0;
    return true;
}

// 0x82889EA8 RECOVERED (remaining.md 4): cursor+14 = 1, a white group item (provider 2 vt+24) at the held matrix or the cursor;
// membership is explicit (no box sweep, no octree): the previous hover is added through 0x82887D50.
void GodHand::begin_group_select() {
    group_select_ = true;
    group_members_.clear();
    group_frame_ = ParkRows{1, 0, 0, 0, 1, 0, 0, 0, 1, cursor_[0], cursor_[1], cursor_[2]};
    if (hover_) { group_hover_ = hover_; group_add_hover(); }
    hover_.reset();
    hover_state_ = 0;
}
void GodHand::end_group_select() { // PROVISIONAL (0x82889548 case 0, 0x82889DA0 / 0x82889E38)
    group_select_ = false;
    group_members_.clear();
    group_hover_.reset();
}
int GodHand::group_add_hover() { // 0x82887D50 -> 0x8287A750 RECOVERED; C+8 is cleared afterwards (0x82889E38)
    if (!group_select_ || !group_hover_) return -1;
    const GodHandItem item = *group_hover_;
    group_hover_.reset();
    for (const auto& m : group_members_)
        if (m.handle == item.handle && m.kind == item.kind) return kGodHandGroupMember;
    if (group_members_.size() >= kGodHandGroupCapacity) return kGodHandGroupFull;
    if (!group_members_.empty()) { // the item's world bounds (vt+24) must overlap the group position +- 70 (no separating axis)
        GodHandVec3 lo{}, hi{};
        for (int a = 0; a < 3; ++a) {
            const auto k = static_cast<std::size_t>(a);
            float c = item.rows[3][k], e = 0.f;
            for (int r = 0; r < 3; ++r) {
                const auto rr = static_cast<std::size_t>(r);
                c += item.bounds_center[rr] * item.rows[rr][k];
                e += 0.5f * item.bounds_size[rr] * std::fabs(item.rows[rr][k]);
            }
            lo[k] = c - e; hi[k] = c + e;
        }
        for (std::size_t k = 0; k < 3; ++k)
            if (hi[k] < group_frame_[3][k] - kGodHandGroupReach || lo[k] > group_frame_[3][k] + kGodHandGroupReach) return kGodHandGroupTooFar;
    } else {
        group_frame_ = item.rows; // an empty group takes the item's matrix as its frame (group+4032)
    }
    group_members_.push_back(item);
    return kGodHandGroupAdded;
}
bool GodHand::group_remove_hover() { // 0x8287AA70: the member found is un-highlighted and erased
    if (!group_select_ || !group_hover_) return false;
    const auto it = std::find_if(group_members_.begin(), group_members_.end(), [&](const GodHandItem& m) {
        return m.handle == group_hover_->handle && m.kind == group_hover_->kind;
    });
    if (it == group_members_.end()) return false;
    group_members_.erase(it);
    return true;
}

// ---- snapping (outline) ----
// 0x8288A5E0 RECOVERED outline: held and snap on: with item vt+68 && LT held the snap is cleared (free placement); else the job is
// set up from the base matrix: Snap-To box = held world bounds +-0.75, the parameter block, cursor+508 = 1. The lists themselves
// (provider vt+72, item vt+52..+64) and the SnappingBatch jobs are the host matcher's (PROVISIONAL).
void GodHand::snap_start() {
    if (!held_ || !snap_on_) return;
    if (held_->modifier_free && !modifier_released_) {
        snap_changed_ = false;
        snap_set_ = kGodHandSnapNone;
        snapped_ = false;
        held_->snap_frame.reset();
        return;
    }
    const auto& t = tuning();
    GodHandSnapQuery q;
    q.frame = held_->frame;
    q.held = world_items(q.frame);
    V3 lo{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    V3 hi{-lo[0], -lo[1], -lo[2]};
    for (int corner = 0; corner < 8; ++corner) {
        const V3 l{held_->center[0] + held_->size[0] * ((corner & 1) ? 0.5f : -0.5f), held_->center[1] + held_->size[1] * ((corner & 2) ? 0.5f : -0.5f),
                   held_->center[2] + held_->size[2] * ((corner & 4) ? 0.5f : -0.5f)};
        const V3 p = rows_point(q.frame, l);
        for (std::size_t i = 0; i < 3; ++i) { lo[i] = std::min(lo[i], p[i]); hi[i] = std::max(hi[i], p[i]); }
    }
    q.search_min = sub(lo, V3{kSnapSearchPad, kSnapSearchPad, kSnapSearchPad});
    q.search_max = add(hi, V3{kSnapSearchPad, kSnapSearchPad, kSnapSearchPad});
    q.distance = t.snap_distance;
    q.angle_radians = t.snap_angle_degrees * kDegToRad;
    q.tolerance_a = kSnapToleranceA;
    q.tolerance_b = kSnapToleranceB;
    q.tolerance_c = kSnapToleranceC;
    q.tolerance_d = kSnapToleranceD;
    q.modifier_free = modifier_released_ && !held_->modifier_free;
    snap_query_ = std::move(q);
    snap_pending_ = true;
}

// 0x82889F58 RECOVERED outline (one tick after the job was set up): +510 = 0; needs held, snap on and a pending job; item vt+68
// && LT held skips; no result -> snap cleared (+509 = 0, +504 = 4, vt+40); a result that passes TestPlacement becomes the snap
// pose (vt+36), +510 = 0x8288AC90(old, new, old set, new set), +509 = 1, state 2, +504 = set; a failing one clears the snap but
// still stores its set index (as TU3 does). 0x8288AC90 is only partly read: a set change counts unless it is 0 -> 1 or to 4; the
// same set 0 counts when a row moved by more than 0.2 (PROVISIONAL for the other same-set cases: counted as unchanged).
void GodHand::snap_apply() {
    snap_changed_ = false;
    if (!held_ || !snap_on_ || !snap_pending_) {
        snap_pending_ = false;
        return;
    }
    if (held_->modifier_free && !modifier_released_) {
        snap_pending_ = false;
        return;
    }
    std::optional<GodHandSnapResult> r;
    if (world_.snap && snap_query_) r = world_.snap(*snap_query_);
    snap_query_.reset();
    if (!r) {
        snap_changed_ = false;
        snap_set_ = kGodHandSnapNone;
        snapped_ = false;
        held_->snap_frame.reset();
        snap_pending_ = false;
        return;
    }
    if (test_placement(r->frame)) {
        const ParkRows old = display_frame();
        held_->snap_frame = r->frame;
        bool changed = false;
        if (snap_set_ != r->set_index) changed = (snap_set_ != 0 || r->set_index != 1) && r->set_index != kGodHandSnapNone;
        else if (snap_set_ == 0)
            for (std::size_t i = 0; i < 4 && !changed; ++i) changed = any_abs_greater(sub(r->frame[i], old[i]), kSnapAcceptThreshold);
        snap_changed_ = changed;
        snapped_ = true;
        held_state_ = 2;
    } else {
        snap_changed_ = false;
        snapped_ = false;
        held_->snap_frame.reset();
    }
    snap_set_ = r->set_index;
    snap_pending_ = false;
}

} // namespace skate3::assets
