// C++ port of the Skate 3 normal-camera candidate (Rust: skate-core/src/camera/*, skate-game/src/camera/*). Collision queries,
// avoidance, shake and drop prediction follow the candidate; see research/CAMERA.md for remaining native-parity gaps.
#include "skate3/camera_rig.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/camera_compass.hpp" // ==== camera ==== exact compass headings 6 / 7 / 8
#include <algorithm>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace skate3::research {
float CameraPointGraph8::evaluate(float input) const {
    if (input < x[0]) return y[0];
    if (!(input < x[7])) return y[7]; // unordered input selects the last value, as the native scan does
    for (unsigned upper = 1; upper < 8; ++upper) {
        if (!(input < x[upper])) continue;
        const unsigned lower = upper - 1;
        const float width = x[upper] - x[lower];
        if (width <= 0.f) return y[upper];
        const float slope = (y[upper] - y[lower]) / width;
        return std::fma(slope, input - x[lower], y[lower]);
    }
    return y[0];
}
namespace {
using V = CamVec;
constexpr float kPi = 3.14159265358979f, kTau = 6.28318530717959f, kHalfPi = 1.5707963267949f, kDeg = 0.0174532925199433f, kRad = 57.2957795130823f, kStep = 1.f / 60.f;
constexpr float kMaxFloat = 3.402823466e38f;
V sub(const V& a, const V& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
V add(const V& a, const V& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
V scale(const V& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const V& a, const V& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
V cross(const V& a, const V& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
float length(const V& a) { return std::sqrt(dot(a, a)); }
V normalize(const V& a) { const float l = length(a); return l > 0.f ? scale(a, 1.f / l) : a; }
V horizontal(const V& a) { return {a[0], 0.f, a[2]}; }
float clampf(float v, float lo, float hi) { v = (lo - v >= 0.f) ? lo : v; return (hi - v >= 0.f) ? v : hi; }
float floor_zero(float v) { return -v >= 0.f ? 0.f : v; }
float clamp_fraction(float v) { v = floor_zero(v); return 1.f - v >= 0.f ? v : 1.f; }
float wrap(float a) { // wrap_vmx
    const float turns = std::trunc(a / kTau);
    const float r = std::fma(-turns, kTau, a);
    const float lower = r + kPi >= 0.f ? r : r + kTau;
    return r - kPi >= 0.f ? r - kTau : lower;
}
float normalize_angle(float a) {
    if (a >= -kPi && a < kPi) return a;
    const float count = std::trunc(a / kTau);
    const float r = static_cast<float>(-(static_cast<double>(count) * kTau - a));
    if (r >= kPi) return r - kTau;
    if (r < -kPi) return r + kTau;
    return r;
}
float sine_blend(float f) { return std::fma(std::sin(std::fma(f, kPi, -kHalfPi)), 0.5f, 0.5f); }
float interpolate_float(float from, float to, float f) { return std::fma(to - from, sine_blend(f), from); }
float blend_angle(float current, float target, float weight) { return wrap(std::fma(weight, wrap(target - current), current)); }
float angle_between(const V& a, const V& b) {
    const float la = length(a), lb = length(b);
    if (la <= 0.f || lb <= 0.f) return 0.f;
    return std::acos(clampf(dot(a, b) / (la * lb), -1.f, 1.f));
}
float atan_ratio(float n, float d) {
    if (d == 0.f) return std::copysign(kHalfPi, n);
    float angle = std::atan(n / d);
    if (0.f > d) angle += std::copysign(kPi, n);
    return angle;
}
struct Angles { float pitch, heading; };
Angles direction_to_angles(const V& d) {
    const float h = std::sqrt(d[0] * d[0] + d[2] * d[2]);
    if (!(h > 9.99999975e-5f)) return {0.f, 0.f};
    const float x = d[0] / h, z = d[2] / h;
    float comp, base;
    if (x >= 0.f) { if (z >= 0.f) { comp = x; base = 0.f; } else { comp = -z; base = kHalfPi; } }
    else if (z <= 0.f) { comp = -x; base = kPi; }
    else { comp = z; base = 4.71238899f; }
    return {std::asin(clampf(d[1], -1.f, 1.f)), normalize_angle(std::asin(clampf(comp, -1.f, 1.f)) + base)};
}
std::array<float, 4> quaternion_from_angles(float pitch, float yaw, float roll) {
    const float sp = std::sin(pitch * .5f), cp = std::cos(pitch * .5f), sy = std::sin(yaw * .5f), cy = std::cos(yaw * .5f), sr = std::sin(roll * .5f), cr = std::cos(roll * .5f);
    const float cp_cr = cp * cr, sp_cr = sp * cr, sp_sr = sp * sr, cp_sr = cp * sr;
    return {cy * sp_cr - sy * cp_sr, std::fma(cy, sp_sr, sy * cp_cr), cy * cp_sr - sy * sp_cr, std::fma(cy, cp_cr, sy * sp_sr)};
}
struct Basis { V c[3]; };
Basis basis_from_angles(float pitch, float yaw, float roll) {
    const float sp = std::sin(pitch), cp = std::cos(pitch), sy = std::sin(yaw), cy = std::cos(yaw), sr = std::sin(roll), cr = std::cos(roll);
    const float cp_sr = cp * sr, cp_cr = cp * cr, sp_sr = sp * sr, sp_cr = sp * cr;
    return {{{cy * cr, cy * sr, -sy}, {sy * sp_cr - cp_sr, std::fma(sy, sp_sr, cp_cr), cy * sp}, {std::fma(sy, cp_cr, sp_sr), sy * cp_sr - sp_cr, cy * cp}}};
}
Basis rotate_about_axis(const Basis& b, const V& axis, float angle) {
    const float cs = std::cos(angle), sn = std::sin(angle);
    const float x = axis[0], y = axis[1], z = axis[2], sx = sn * x, sy = sn * y, sz = sn * z, oc = 1.f - cs, tx = oc * x, ty = oc * y, tz = oc * z;
    const float r[3][3] = {{std::fma(x, tx, cs), std::fma(tx, y, sz), tx * z - sy}, {ty * x - sz, std::fma(ty, y, cs), std::fma(ty, z, sx)}, {std::fma(tz, x, sy), tz * y - sx, std::fma(z, tz, cs)}};
    Basis out;
    for (int k = 0; k < 3; ++k) for (int i = 0; i < 3; ++i) out.c[k][i] = std::fma(r[2][i], b.c[k][2], std::fma(r[1][i], b.c[k][1], r[0][i] * b.c[k][0]));
    return out;
}
Basis look_basis(const V& at) { const V right = normalize(cross({0, 1, 0}, at)); const V up = normalize(cross(at, right)); return {{right, up, at}}; }
std::array<float, 4> quaternion_from_basis(const Basis& b) {
    const V &right = b.c[0], &up = b.c[1], &at = b.c[2];
    const float x = right[0], y = up[1], z = at[2], trace = (x + y) + z;
    float sum; std::array<float, 4> comp; int dominant;
    if (trace > 0.f) { sum = (x + y) + (z + 1.f); comp = {up[2] - at[1], at[0] - right[2], right[1] - up[0], .5f}; dominant = 3; }
    else if (x > y && x > z) { sum = (x + (-y)) + ((-z) + 1.f); comp = {.5f, up[0] + right[1], at[0] + right[2], up[2] - at[1]}; dominant = 0; }
    else if (y > z) { sum = ((-x) + y) + ((-z) + 1.f); comp = {up[0] + right[1], .5f, at[1] + up[2], at[0] - right[2]}; dominant = 1; }
    else { sum = ((-x) + (-y)) + (z + 1.f); comp = {at[0] + right[2], at[1] + up[2], .5f, right[1] - up[0]}; dominant = 2; }
    const float inverse = 1.f / std::sqrt(sum), root = sum * inverse, half = .5f * inverse;
    std::array<float, 4> q{};
    for (int i = 0; i < 4; ++i) q[i] = comp[i] * (i == dominant ? root : half);
    return q;
}
V quaternion_at(const std::array<float, 4>& q) { // third column of the quaternion's basis
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {2.f * (x * z + w * y), 2.f * (y * z - w * x), 1.f - 2.f * (x * x + y * y)};
}
std::array<float, 4> slerp(std::array<float, 4> from, const std::array<float, 4>& to, float weight) {
    const float d = from[0] * to[0] + from[1] * to[1] + from[2] * to[2] + from[3] * to[3];
    if (0.f > d) { for (auto& v : from) v = -v; }
    const float ad = 0.f > d ? -d : d;
    std::array<float, 4> out{};
    if (ad > .99f) {
        const float dd = from[0] * to[0] + from[1] * to[1] + from[2] * to[2] + from[3] * to[3];
        float n = 0.f;
        for (int i = 0; i < 4; ++i) { out[i] = dd > 0.f ? std::fma(to[i] - from[i], weight, from[i]) : std::fma(-(to[i] + from[i]), weight, from[i]); n += out[i] * out[i]; }
        const float inv = 1.f / std::sqrt(n);
        for (auto& v : out) v *= inv;
        return out;
    }
    const float angle = std::acos(std::min(1.f, ad)), inv_sin = 1.f / std::sin(angle);
    const float first = std::sin((1.f - weight) * angle) * inv_sin, second = std::sin(weight * angle) * inv_sin;
    for (int i = 0; i < 4; ++i) out[i] = std::fma(to[i], second, from[i] * first);
    return out;
}
std::array<float, 4> interpolate_orientation(const std::array<float, 4>& from, const std::array<float, 4>& to, float fraction) { return slerp(from, to, sine_blend(fraction)); }
float lens_fov_degrees(float lens, float aspect) {
    const float deg = std::atan(35.f / (lens * 2.f)) * 114.591559f;
    return std::sqrt((deg * deg) / (aspect + 1.f));
}
float lerp_range(float lo, float hi, float f) { return lo == hi ? hi : std::fma(hi - lo, f, lo); }
} // namespace

void ScalarTracker::update(float dt, float tgt, const TrackerLimits& p) {
    const float old = position, delta = tgt - old;
    target = tgt;
    if (p.overshoot_zeroes_velocity && velocity * delta < 0.f) velocity *= 0.f;
    const float v0 = velocity, inv = 1.f / dt;
    acceleration = std::fma(inv, delta, -v0) * inv;
    const float ad = std::fabs(delta);
    const float fraction = ad < p.umbra ? 1.f : (ad < p.penumbra ? 1.f - (ad - p.umbra) / (p.penumbra - p.umbra) : 0.f);
    if (acceleration * delta > 0.f) {
        const float limit = lerp_range(p.accel_min, p.accel_max, fraction);
        acceleration_clamp = limit;
        const float aa = std::fabs(acceleration);
        if (aa > limit) acceleration = (acceleration / aa) * limit;
    }
    velocity = std::fma(acceleration, dt, v0);
    const float av = std::fabs(velocity);
    if (av > p.speed) velocity = (velocity / av) * p.speed;
    const float next = std::fma(velocity, dt, old);
    smoothing = lerp_range(p.smooth_min, p.smooth_max, fraction);
    position = std::fma(next - old, 1.f - smoothing, old);
}
void ScalarTracker::update_angle(float dt, float tgt, const TrackerLimits& p) {
    const float old = position;
    target = tgt;
    const float delta = normalize_angle(tgt - old);
    if (p.overshoot_zeroes_velocity && velocity * delta < 0.f) velocity *= 0.f;
    const float v0 = velocity, inv = 1.f / dt;
    acceleration = std::fma(inv, delta, -v0) * inv;
    const float mag = std::fabs(delta);
    const float fraction = mag < p.umbra ? 1.f : (mag < p.penumbra ? 1.f - (mag - p.umbra) / (p.penumbra - p.umbra) : 0.f);
    if (acceleration * delta > 0.f) {
        acceleration_clamp = lerp_range(p.accel_min, p.accel_max, fraction);
        const float aa = std::fabs(acceleration);
        if (aa > acceleration_clamp) acceleration = (acceleration / aa) * acceleration_clamp;
    }
    velocity = std::fma(acceleration, dt, v0);
    const float av = std::fabs(velocity);
    if (av > p.speed) velocity = (velocity / av) * p.speed;
    const float next = normalize_angle(normalize_angle(velocity * dt) + old);
    smoothing = lerp_range(p.smooth_min, p.smooth_max, fraction);
    const float displacement = normalize_angle(next - old);
    position = normalize_angle(normalize_angle(displacement * (1.f - smoothing)) + old);
}
void VectorTracker::update(float dt, const V& tgt, const TrackerLimits& p) {
    target = tgt;
    const V old = position, delta = sub(tgt, old);
    if (p.overshoot_zeroes_velocity && dot(delta, velocity) < 0.f) velocity = scale(velocity, 0.f);
    const float inv = 1.f / dt;
    for (int i = 0; i < 3; ++i) acceleration[i] = (inv * delta[i] - velocity[i]) * inv;
    const float mag = length(delta);
    const float fraction = mag < p.umbra ? 1.f : (mag < p.penumbra ? 1.f - (mag - p.umbra) / (p.penumbra - p.umbra) : 0.f);
    const auto clamp_mag = [](const V& v, float limit) { const float m = length(v); return m > limit ? scale(v, limit / m) : v; };
    if (dot(acceleration, delta) > 0.f) { acceleration_clamp = lerp_range(p.accel_min, p.accel_max, fraction); acceleration = clamp_mag(acceleration, acceleration_clamp); }
    for (int i = 0; i < 3; ++i) velocity[i] = std::fma(acceleration[i], dt, velocity[i]);
    velocity = clamp_mag(velocity, p.speed);
    smoothing = lerp_range(p.smooth_min, p.smooth_max, fraction);
    for (int i = 0; i < 3; ++i) { const float next = std::fma(velocity[i], dt, old[i]); position[i] = std::fma(next - old[i], 1.f - smoothing, old[i]); }
}

// ---------------------------------------------------------------- profile
namespace {
struct Col {
    std::map<std::string, std::vector<std::uint32_t>> fields;
    std::map<std::string, std::string> refs;
    float f(const std::string& n) const { const auto it = fields.find(n); if (it == fields.end() || it->second.empty()) throw std::runtime_error("camera profile: missing field " + n); return std::bit_cast<float>(it->second[0]); }
    unsigned u(const std::string& n) const { const auto it = fields.find(n); if (it == fields.end() || it->second.empty()) throw std::runtime_error("camera profile: missing field " + n); return it->second[0]; }
    CameraPointGraph8 graph(const std::string& n) const {
        const auto it = fields.find(n);
        if (it == fields.end() || it->second.size() < 16) throw std::runtime_error("camera profile: missing curve " + n);
        CameraPointGraph8 g; for (int i = 0; i < 8; ++i) { g.x[i] = std::bit_cast<float>(it->second[i]); g.y[i] = std::bit_cast<float>(it->second[8 + i]); }
        return g;
    }
};
AngleSettings angle_from(const Col& c, bool smoothing) {
    AngleSettings a;
    a.speed = c.f("SpeedClamp"); a.accel_min = c.f("AccelerationClampMin"); a.accel_max = c.f("AccelerationClampMax");
    a.umbra = c.f("DeltaUmbra"); a.penumbra = c.f("DeltaPenumbra");
    if (smoothing) a.smoothing_min = c.f("SmoothingMin");
    return a;
}
ShotDefinition shot_from(const std::string& name, const Col& c) {
    ShotDefinition d; d.name = name;
    ShotParams& s = d.shot;
    s.distance = c.f("PositionDistance"); s.lens_length = c.f("FramingLensLength");
    s.smoothing = {c.f("SmoothingDirection"), c.f("SmoothingElevation"), c.f("SmoothingYaw"), c.f("SmoothingPitch")};
    s.weights = {c.f("ReferenceWeightHead"), c.f("ReferenceWeightHips"), c.f("ReferenceWeightGrind"), c.f("ReferenceWeightCOM"), c.f("ReferenceWeightBoard"),
                 c.f("ReferenceWeightTrajectory"), c.f("ReferenceWeightAnchor"), c.f("ReferenceWeightFeet"), c.f("ReferenceWeightDampedCOM"), c.f("Hash_D70C95EDC16A7DFC")};
    s.board_offset = c.f("ReferenceBoardOffset"); s.heading = c.f("PositionHeading") * kDeg; s.elevation = c.f("PositionElevation") * kDeg;
    s.framing = {c.f("FramingRoll") * kDeg, c.f("FramingYaw") * kDeg, c.f("FramingPitch") * kDeg};
    const auto flag = [&](const char* n) { return (c.u(n) & 0xff) != 0; };
    s.follow_in_air = flag("OptionFollowSubjectInAir"); s.mirror_for_stance = flag("OptionMirrorForStance"); s.snap = flag("OptionSnapToReferencePoint");
    s.use_previous = flag("OptionUsePreviousShot"); s.use_drop_predictor = flag("OptionUseDropPredictor"); s.use_free_stick = flag("OptionUseFreeCamStick");
    s.avoidance_override = c.fields.count("OptionAvoidanceOverride") != 0 && flag("OptionAvoidanceOverride"); // the one dynamic attribute: missing = 0
    s.blur = c.f("FXBlurShot"); s.transition_blur = c.f("FXBlurTransition"); s.opacity = c.f("FXSubjectOpacity");
    s.collision_hint = c.u("OptionCollisionType"); s.anchor = c.u("OptionAnchor"); s.compass_north = c.u("OptionCompassNorth"); s.world_heading = c.f("WorldHeading") * kDeg;
    d.type = c.u("ShotType"); d.transition_time = c.f("TransitionTime"); d.transition_units = c.u("TransitionTimeUnits");
    for (int i = 0; i < 3; ++i) {
        const auto it = c.refs.find("BlendShot" + std::to_string(i + 1));
        if (it != c.refs.end() && !it->second.empty()) { std::string n = it->second; for (auto& ch : n) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch))); d.children[i] = n; }
    }
    d.blend_points = {c.f("BlendPoint1"), c.f("BlendPoint2"), c.f("BlendPoint3")};
    d.blend_value = c.f("BlendValue"); d.blend_type = c.u("BlendType"); d.blend_smoothing = c.f("SmoothingBlendValue");
    return d;
}
} // namespace

CameraProfile CameraProfile::read(const std::filesystem::path& path) {
    skate3::io::ifstream in(path);
    std::string line;
    if (!in || !std::getline(in, line) || line.rfind("S3CAM01", 0) != 0) throw std::runtime_error("camera profile: need S3CAM01 " + path.string());
    std::map<std::string, Col> cols;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream s(line); std::string tag, cls, col; s >> tag;
        if (tag == "C") continue;
        unsigned off = 0; std::string field;
        s >> cls >> col >> off >> field;
        Col& c = cols[cls + "/" + col];
        if (tag == "R") { std::string tcls, tcol; s >> tcls >> tcol; c.refs[field] = tcol; continue; }
        std::vector<std::uint32_t> words; std::string w;
        while (s >> w) { if (w.size() == 8 || w.size() == 2) words.push_back(static_cast<std::uint32_t>(std::stoul(w, nullptr, 16))); }
        if (!words.empty()) c.fields[field] = words;
    }
    CameraProfile p;
    for (const auto& [key, c] : cols) if (key.rfind("camera_shots/", 0) == 0) { const std::string n = key.substr(13); p.shots[n] = shot_from(n, c); }
    const auto need = [&](const char* key) -> const Col& { const auto it = cols.find(key); if (it == cols.end()) throw std::runtime_error(std::string("camera profile: missing ") + key); return it->second; };
    CameraSettings& s = p.settings;
    s.heading = angle_from(need("camera_tracker/heading"), false); s.elevation = angle_from(need("camera_tracker/elevation"), false);
    s.pan = angle_from(need("camera_tracker/pan"), true); s.tilt = angle_from(need("camera_tracker/tilt"), true);
    const Col& dist = need("camera_tracker/distance");
    s.distance_speed = dist.f("SpeedClamp"); s.distance_smoothing = dist.f("SmoothingConstant"); s.distance_accel = dist.f("AccelerationClampMax");
    const Col& push = need("camera_lag_profile/push"); const Col& pump = need("camera_lag_profile/pump");
    s.latch_curve = push.graph("Curve"); s.input_curve = pump.graph("Curve"); s.latch_scale = push.f("MaxSmoothing"); s.input_scale = pump.f("MaxSmoothing");
    const Col& dyn = need("camera/dynamics"); const Col& st = need("camera/subject_tracker"); const Col& rot = need("camera/rotation");
    s.anchor_speed = st.f("SubjectTrackerMaxSpeed"); s.anchor_accel = st.f("SubjectTrackerMaxAcceleration"); s.input_threshold = dyn.f("PumpingMinAcceleration");
    s.pan_umbra = rot.f("PanUmbra"); s.pan_penumbra = rot.f("PanPenumbra"); s.pan_min_smoothing = rot.f("PanMinSmoothing"); s.pan_curve = rot.graph("PanSmoothingCurve");
    s.max_pitch = dyn.f("MaxPitch"); s.roll_response = dyn.f("DutchInterpolationSpeed"); s.steering_threshold = dyn.f("TurningCentredDeadzone");
    s.compass_response = dyn.f("HeadingChangeResponseSpeed");
    s.avoid_horizon = dyn.f("AvoidanceLookahead"); s.avoid_heading_smoothing = dyn.f("AvoidanceHeadingSmoothing"); s.avoid_elevation_smoothing = dyn.f("AvoidanceElevationSmoothing"); s.avoid_ease_out = dyn.f("AvoidanceEaseOut");
    s.avoid_radius_padding = need("camera_positioner/default").f("AvoidanceCollisionOffset");
    { // camera_shake/default
        const Col& sh = need("camera_shake/default");
        const auto matrix = [&](const char* name) {
            const auto it = sh.fields.find(name);
            if (it == sh.fields.end() || it->second.size() < 16) throw std::runtime_error(std::string("camera profile: missing matrix ") + name);
            std::array<std::array<float, 4>, 4> m{};
            for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) m[r][c] = std::bit_cast<float>(it->second[r * 4 + c]);
            return m;
        };
        s.shake_amplitude_curve = matrix("AmplitudeCurve"); s.shake_frequency_curve = matrix("FrequencyCurve");
        s.shake_impulse_magnitude = sh.f("OneShotMagnitude"); s.shake_impulse_min_velocity = sh.f("OneShotMinVelocity"); s.shake_impulse_max_velocity = sh.f("OneShotMaxVelocity");
        s.shake_impulse_frequency = sh.f("OneShotFrequency"); s.shake_impulse_decay = sh.f("OneShotDecay");
        s.shake_amplitude_min = sh.f("AmplitudeMin"); s.shake_amplitude_max = sh.f("AmplitudeMax"); s.shake_amplitude_top_speed = sh.f("AmplitudeTopSkaterSpeed");
        s.shake_frequency_min = sh.f("FrequencyMin"); s.shake_frequency_max = sh.f("FrequencyMax"); s.shake_frequency_top_speed = sh.f("FrequencyTopSkaterSpeed");
        s.shake_data_fps = sh.f("DataFPS"); s.shake_translation_multiplier = sh.f("TranslationMultiplier"); s.shake_rotation_multiplier = sh.f("RotationMultiplier");
        s.shake_dutch_multiplier = sh.f("DutchMultiplier");
    }
    { const Col& dp = need("camera_droppredictor/default"); s.drop_min_test = dp.f("MinTestDistance"); s.drop_total_time = dp.f("TotalTestTime"); s.drop_max_test = dp.f("Hash_FB5A1024D47298A1"); s.drop_max_depth = dp.f("MaxDropDistance"); }
    const Col& comp = need("camera_compass/default");
    s.compass_lineup_time = comp.f("TimeBeforeAutoLineup"); s.compass_lineup_speed = comp.f("AutoLineupSpeed"); s.compass_min_speed = comp.f("MinDeadzoneSpeed");
    s.compass_max_speed = comp.f("MaxDeadzoneSpeed"); s.compass_max_size = comp.f("MaxDeadzoneSize"); s.compass_smoothing = comp.f("DeadzoneSizeSmoothing");
    const Col& pos = need("camera_positioner/default"); s.min_distance = pos.f("MinDistance"); s.min_distance_wipeout = pos.f("MinDistanceDuringWipeout");
    { // ==== camera ==== the FreeCamManager settings: CameraAttribManager+1296 is the camera "freecam" collection (Init 8252E884..E8AC,
      // key 42C5FF847BC2C700), read by ReadAttribs 8252F6E4..F728 into GameCameraParameters 936 / 944 / 948 / 956.
        const Col& fc = need("camera/freecam");
        s.free_cam_elevation_offset = fc.f("FreeCamElevationOffset"); s.free_cam_elevation_speed = fc.f("FreeCamElevationSpeed");
        s.free_cam_heading_offset = fc.f("FreeCamHeadingOffset"); s.free_cam_heading_speed = fc.f("FreeCamHeadingSpeed");
    }
    return p;
}

// ---------------------------------------------------------------- the manager
namespace {
struct Mat { V c[4]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}}; };
struct AnchorState { V position{}, velocity{}; };
struct Subj { // Rust ManagerSubject + Subject
    Mat transform, skeleton_root;
    V hips_position{}, last_valid_ground_up{0, 1, 0};
    std::array<V, 10> reference_positions{};
    V root_up{0, 1, 0};
    float pumping_acceleration = 0.f;
    bool in_ground_physics = true, grinding = false, trajectory_valid = false, wiping_out = false, physically_pushing = false, at_pushable_speed = false, off_board = false, air_flag_452 = false;
    AnchorState anchors[7];
    float compass[9]{};
    V board_offset_direction{0, 1, 0}, ground_normal{0, 1, 0}, launch_position{}, launch_normal{0, 1, 0}, landing_position{}, landing_normal{0, 1, 0}, apex_position{}, direction_424{};
    std::array<float, 4> steering{};
    float trajectory_time = 0.f, trajectory_duration = 0.f, apex_time = 0.f;
    bool reset = false, flag_556 = false, clamp_height = false;
    float floor_height = 0.f;
    V gravity{0, -9.8f, 0};
    unsigned stance_560 = 0, stance_592 = 0;
    std::array<float, 2> look{}; // ==== camera ==== Subject+576, the published look stick (CameraSubject::look)
    V compass_look_target{};     // ==== bails ==== Subject+560, the follow compass's target while air_flag_452
    bool is_ground_camera(unsigned height_mode) const { return height_mode == 2 || (!flag_556 && !trajectory_valid && trajectory_duration <= 0.4f); }
    static int sign(float v) { return v >= 0.f ? (v > 0.f ? 1 : 0) : -1; }
    float steering_for_turn(bool mirrored) const {
        const float primary = steering[0], first = steering[2], second = steering[3];
        float selected = std::fabs(second) > std::fabs(first) ? second : first;
        if (sign(selected) != sign(primary) || std::fabs(selected) < std::fabs(primary)) selected = primary;
        return (static_cast<unsigned>(mirrored) == stance_560) ? selected : -selected;
    }
    float steering_for_blend(bool mirrored) const {
        const float primary = steering[1], first = steering[2], second = steering[3];
        const float secondary = std::fabs(second) > std::fabs(first) ? second : first;
        const float selected = (sign(primary) != sign(secondary) || std::fabs(primary) < std::fabs(secondary)) ? secondary : primary;
        return (static_cast<unsigned>(mirrored) == stance_560) ? selected : -selected;
    }
    float valid_trajectory_duration() const { return trajectory_valid ? trajectory_duration : 0.f; }
};

struct State { // ManagerState
    V anchor{}, anchor_velocity{}, landing_normal{0, 1, 0}, launch_position{}, ground_normal{0, 1, 0}, previous_velocity{}, incline_normal{};
    unsigned selected_anchor = 0;
    float frontside_angle = 0, ground_heading = 0, velocity_incline = 0, absolute_velocity_incline = 0, launch_incline = 0, signed_landing_incline = 0, landing_incline = 0, direction_incline = 0;
    float field_of_view = 0, apex_height = 0, apex_time = 0, time_without_trajectory = kMaxFloat, landing_height_delta = 0, apex_height_ratio = 0, launch_landing_heading_delta = 0;
    float trajectory_camera_distance = 0, steering_time = 0, centred_time = 0, opacity = 1.f, aspect_ratio = 1.7777778f, blur = 1.f, effect_weight = 1.f, collision_elevation = 0;
    unsigned frames = 0, slowmo_frames = 0, instant_frames = 3;
    unsigned flags = 2, options = 0x60;
    ScalarTracker heading_mirror, framing_mirror;
    State() { heading_mirror.target = heading_mirror.position = 1.f; framing_mirror.target = framing_mirror.position = 1.f; }
    bool reset_requested() const { return options & 0x80; }
    bool mirrored() const { return flags & 8; }
};
TrackerLimits mirror_limits(float speed, float accel) { TrackerLimits p; p.speed = speed; p.accel_min = p.accel_max = accel; p.smooth_min = p.smooth_max = .85f; return p; }

struct Positioner {
    ScalarTracker distance_tracker; TrackerLimits params;
    V offset{}, previous_valid_position{}, position{}, velocity{};
    float collision_clear_time = kMaxFloat, distance = 0, heading = 0, elevation = 0, radius = 0.13f, available_distance = 0, floor_height = 0;
    unsigned flags = 0, clamp_height = 0;
    Positioner() { distance_tracker.target = distance_tracker.position = 1.f; }
};
V position_from_angles(const V& anchor, const V& offset, float elevation, float heading, float distance, unsigned clamp_height = 0, float minimum_height = 0.f) {
    const float se = std::sin(-elevation), ce = std::cos(-elevation), sh = std::sin(-heading), ch = std::cos(-heading);
    const float first[3][3] = {{1, 0, 0}, {0, ce, se}, {0, -se, ce}};
    const float second[3][3] = {{ch, 0, -sh}, {0, 1, 0}, {sh, 0, ch}};
    float product[3][3];
    for (int col = 0; col < 3; ++col) for (int i = 0; i < 3; ++i) {
        float v = second[0][i] * first[col][0];
        v = std::fma(second[1][i], first[col][1], v);
        product[col][i] = std::fma(second[2][i], first[col][2], v);
    }
    V p{};
    for (int i = 0; i < 3; ++i) { float v = product[0][i] * 0.f; v = std::fma(product[1][i], 0.f, v); v = std::fma(product[2][i], distance, v); p[i] = (v + offset[i]) + anchor[i]; }
    if (clamp_height != 0 && minimum_height > p[1]) p[1] = minimum_height;
    return p;
}

struct Rig {
    V anchor{}, velocity{}, acceleration{}, offset{};
    float heading_target = kPi, heading_reference = kPi, elevation_reference = 0, elevation_target = 0, elevation_offset = 0, additional_elevation = 0, heading_offset = 0;
    float avoidance_heading = 0, avoidance_elevation = 0, smoothed_acceleration = 0, previous_acceleration = 0, collision_hold_time = 5.f, reset_time = 2.f, disable_avoidance_time = 0;
    float h_start = 0, h_end = 0, h_weight = 0, h_duration = 0, h_time = 0, reference_height = 1000.f, previous_height = kMaxFloat, height_offset = 0, latch_time = 0, input_time = 0;
    float distance = 1.f, heading_smoothing = 1.f, elevation_smoothing = 1.f, heading_weight = 0, elevation_weight = 0, mode_time = 0;
    unsigned frame_counter = 0, collision_mode = 0, avoidance_mode = 1, height_mode = 0, previous_height_mode = 0, flags_516 = 0x88, flags_517 = 0x30;
    ScalarTracker heading, elevation; TrackerLimits heading_p, elevation_p;
    VectorTracker anchor_t; TrackerLimits anchor_p;
    Positioner positioner;
    float current_heading() const { return wrap(heading.position + heading_offset); }
    void reset_heading(bool clear) { heading.target = normalize_angle(heading_target); heading.position = normalize_angle(heading_target); if (clear) { heading.velocity = 0; heading.acceleration = 0; } }
    void reset_elevation(bool clear) { elevation.target = normalize_angle(elevation_target); elevation.position = normalize_angle(elevation_target); if (clear) { elevation.velocity = 0; elevation.acceleration = 0; } }
    Rig() { reset_heading(true); reset_elevation(true); }
    void teleport() {
        avoidance_heading = 0; avoidance_elevation = 0; heading_weight = 0; elevation_weight = 0; flags_516 &= ~1u;
        reset_heading(true); reset_elevation(true);
        anchor_t.target = anchor; anchor_t.position = anchor; anchor_t.velocity = {0, 0, 0}; anchor_t.acceleration = {0, 0, 0};
        reference_height = anchor[1]; height_offset = 0; offset = {0, 0, 0};
        positioner.distance_tracker.target = distance; positioner.distance_tracker.position = distance; positioner.distance_tracker.velocity = 0; positioner.distance_tracker.acceleration = 0;
        reset_time = 0.1f; disable_avoidance_time = 2.f; collision_hold_time = 5.f; h_duration = 0; flags_517 &= ~0x40u; previous_acceleration = 0;
        flags_516 = (flags_516 & 0xb3) | 8; input_time = 0; latch_time = 0;
    }
    void set_elevation(float e, bool use_avoidance) {
        elevation_target = e; elevation_reference = e;
        if (use_avoidance) {
            flags_516 |= (positioner.flags & 0x10) ? 1u : 0u;
            if (flags_516 & 1) elevation_target = wrap(wrap(std::fma(wrap(avoidance_elevation - e), elevation_weight, e)));
        }
    }
};

struct ShotNode { ShotDefinition def; std::vector<ShotNode> children; };

// Terrain drop prediction (82DF84F8/89B0/8BC0/8740): five look-ahead probes along the travel direction find how far the ground falls away and
// raise the camera elevation by up to 70 degrees so a drop stays in view.
struct DropPredictor {
    struct Probe { V start{}, end{}, normal{}; float depth = 0.f; bool valid = false, hit = false; };
    struct Line { V start{}, end{}; float radius = 0.f; };
    V horizontal_velocity{}, steepest_normal{};
    bool has_normal = false;
    float elevation = 0.f, distance_offset = 0.f, target_elevation = 0.f, spacing = 0.f;
    std::size_t selected = 0;
    Probe probes[5];
    bool pending = false;
    Line pending_lines[10];
    std::optional<CameraHit> pending_results[10];
    void reset() { horizontal_velocity = {0, 0, 0}; steepest_normal = {0, 0, 0}; has_normal = false; elevation = 0; distance_offset = 0; target_elevation = 0; spacing = 0; selected = 0; pending = false; }
    static V prediction_velocity(bool reset_requested, const V& forward, const V& rig_velocity, float minimum_test_distance) {
        return (reset_requested || minimum_test_distance > length(rig_velocity)) ? scale(forward, minimum_test_distance) : rig_velocity;
    }
    void consume(float maximum_depth) {
        has_normal = false;
        for (int index = 0; index < 5; ++index) {
            if (pending_results[2 * index]) { for (int k = index; k < 5; ++k) { probes[k].valid = false; probes[k].depth = 0.f; } break; }
            const Line& line = pending_lines[2 * index + 1];
            const auto& result = pending_results[2 * index + 1];
            Probe& probe = probes[index];
            probe = Probe{line.start, line.end, {0, 0, 0}, maximum_depth, true, result.has_value()};
            if (probe.hit) {
                probe.depth = length(sub(result->position, line.start));
                probe.end = result->position; probe.normal = result->normal;
                if (!has_normal || std::fabs(steepest_normal[1]) > std::fabs(result->normal[1])) { steepest_normal = result->normal; has_normal = true; }
            }
        }
    }
    void update(const V& position, const V& velocity, bool enabled, bool offboard, float total_time, float maximum_test, float maximum_depth, const CameraCollisionFn& query) {
        horizontal_velocity = {velocity[0], 0.f, velocity[2]};
        if (enabled) {
            float span = length(horizontal_velocity) * total_time;
            span = -span >= 0.f ? 0.f : span;
            span = maximum_test - span >= 0.f ? span : maximum_test;
            spacing = span / 5.f;
            if (pending) { consume(maximum_depth); pending = false; }
            const V direction = normalize(horizontal_velocity);
            for (int index = 0; index < 10; ++index) {
                V point;
                for (int i = 0; i < 3; ++i) point[i] = std::fma(direction[i] * spacing, static_cast<float>(index / 2 + 1), position[i]);
                if (index % 2 == 0) pending_lines[index] = {position, point, 0.01f};
                else pending_lines[index] = {point, {point[0], point[1] - maximum_depth, point[2]}, 0.1f};
            }
            for (int index = 0; index < 10; ++index) pending_results[index] = query(pending_lines[index].start, pending_lines[index].end, pending_lines[index].radius);
            pending = true;
            float greatest = 0.f; selected = 0;
            for (std::size_t index = 0; index < 5; ++index) { if (!probes[index].valid) break; if (probes[index].depth > greatest) { selected = index; greatest = probes[index].depth; } }
        } else {
            selected = 0;
            for (auto& p : probes) { p.valid = false; p.depth = 0.f; }
        }
        update_elevation(enabled, offboard);
    }
    void update_elevation(bool enabled, bool offboard) {
        const Probe& probe = probes[selected];
        float angle = 0.f;
        if (probe.valid) angle = atan_ratio(probe.depth, static_cast<float>(selected + 1) * spacing);
        if (angle - kHalfPi >= 0.f) angle = kHalfPi;
        const float limit = (offboard ? 40.f : 70.f) * kDeg;
        if (angle - limit >= 0.f) angle = limit;
        target_elevation = (enabled && angle >= std::bit_cast<float>(0x3e860a92u)) ? angle : 0.f;
        const float degrees = std::fabs(target_elevation - elevation) * kRad;
        float step = std::fma(degrees - 7.f, std::bit_cast<float>(0x3d3a2e8cu), std::bit_cast<float>(0x3dcccccdu));
        step = std::bit_cast<float>(0x3dcccccdu) - step >= 0.f ? std::bit_cast<float>(0x3dcccccdu) : step;
        step = std::bit_cast<float>(0x3fcccccdu) - step >= 0.f ? step : std::bit_cast<float>(0x3fcccccdu);
        if (degrees > step) elevation = elevation >= target_elevation ? -std::fma(step, kDeg, -elevation) : std::fma(step, kDeg, elevation);
        else elevation = target_elevation;
    }
};

// Trajectory collision time (Rust trajectory_query.rs: 82770910 variable-step walk, 8276C940 step size, 8276C558 contact time) over the host fat-line query.
struct TrajectoryQuery {
    V position{}, velocity{}, gravity{};
    float duration = 0.f, radius = 0.f, start_error = 1.f, end_error = 1.f;
    V evaluate(float t) const {
        const float square = t * t;
        V r;
        for (int i = 0; i < 3; ++i) r[i] = std::fma(gravity[i] * 0.5f, square, std::fma(velocity[i], t, position[i]));
        return r;
    }
    float step_size(float error_radius) const {
        const float square = (1.f / gravity[1]) * (-8.f * error_radius);
        return square == 0.f ? 0.f : std::sqrt(square);
    }
    float time_at_contact(const V& hit, float time) const {
        const float frame = std::bit_cast<float>(0x3c888889u), epsilon = std::bit_cast<float>(0x38d1b717u);
        if (epsilon >= std::fabs((1.f / 2.f) * gravity[1])) {
            const float distance = length(sub(hit, position));
            if (!(std::fabs(distance) > epsilon)) return 0.f;
            const float speed = length(velocity);
            if (!(std::fabs(speed) > epsilon)) return 0.f;
            return ((1.f / speed) * distance) * frame;
        }
        float closest = kMaxFloat;
        while (duration >= time) {
            const V delta = sub(hit, evaluate(time));
            const float square = dot(delta, delta);
            if (closest >= square) closest = square;
            else if (square > closest) return time - frame;
            time += frame;
        }
        return duration;
    }
    float collision_time(const CameraCollisionFn& line) const {
        float start_step = duration, end_step = duration;
        if (gravity[1] < 0.f) { start_step = step_size(start_error * radius); end_step = step_size(end_error * radius); }
        const float minimum_square = ((start_error * radius) * start_error) * radius;
        float time = 0.f;
        V start = evaluate(time), end = evaluate(time + start_step);
        while (duration > time) {
            const V delta = sub(end, start);
            if (dot(delta, delta) > minimum_square) {
                const float visible = std::bit_cast<float>(0x37800000u);
                if (std::fabs(delta[0]) > visible || std::fabs(delta[1]) > visible || std::fabs(delta[2]) > visible) {
                    if (const auto hit = line(start, end, radius)) return time_at_contact(hit->position, time);
                }
                start = end;
            }
            const float fraction = (1.f / duration) * time;
            const float step = std::fma(end_step, fraction, (1.f - fraction) * start_step);
            if (!(step > 0.f)) return -1.f;
            time += step;
            end = evaluate(time + step);
        }
        return -1.f;
    }
};

// PathEvaluator (82E023D0/82E02490) with the stock synchronous trajectory request; no moving obstacles (the host world has none).
struct PredictionPath { V position{}, velocity{}; float radius = 0.f, horizon = 0.f; };
struct PathEvaluator {
    unsigned request_state = 0, acceleration_flag = 0, found = 0, result_acceleration_flag = 0, submitted_acceleration_flag = 0, prediction_flag = 0;
    PredictionPath path;
    float collision_time = kMaxFloat, last_valid_time = kMaxFloat, result_time = -1.f;
    int pending_polls = 0;
    bool ready = false;
    static float select_time(float current, float candidate) { return current - candidate >= 0.f ? candidate : current; }
    void set(const PredictionPath& p, unsigned flag) { path = p; prediction_flag = 0; acceleration_flag = flag; }
    void update(const CameraCollisionFn& line, const V& gravity) {
        found = 0; collision_time = kMaxFloat;
        if (request_state == 0) {
            ready = false;
            const TrajectoryQuery query{path.position, path.velocity, acceleration_flag ? gravity : V{0, 0, 0}, path.horizon, path.radius, 1.f, 1.f};
            result_time = query.collision_time(line);
            ready = true;
            submitted_acceleration_flag = acceleration_flag; request_state = 1; pending_polls = 0;
        } else if (request_state == 1) {
            if (ready) {
                const float result = result_time < 0.f ? kMaxFloat : result_time;
                found = 1; request_state = 0; result_acceleration_flag = submitted_acceleration_flag;
                collision_time = select_time(collision_time, result);
            } else {
                ++pending_polls;
                if (pending_polls > 3) { request_state = 0; last_valid_time = kMaxFloat; }
            }
        }
        if (found) last_valid_time = collision_time;
    }
};

// Ring of the last rider positions (two entries, 1 m spacing); the avoidance swings the camera back along this trail.
struct Breadcrumbs {
    std::array<V, 2> positions{};
    std::size_t index = 0;
    float threshold = 1.f;
    V last() const { return positions[(positions.size() + index - 1) % positions.size()]; }
    void update(const V& position) {
        const V delta = sub(position, positions[index]);
        if (dot(delta, delta) > threshold) {
            if (++index >= positions.size()) index = 0;
            positions[index] = position;
        }
    }
};

// Camera shake (82E05DC0 sample centring, 8296F530/8296F388 amplitude curves, 82E05800 update, 82E055D8 landing impulse).
struct ShakeSamples {
    std::vector<V> rotations, translations;
    bool empty() const { return rotations.empty(); }
    // Eight floats per .shk record: rotation xyz, w, translation xyz, w. Both sequences have their mean removed.
    static ShakeSamples from_rows(const std::vector<std::array<float, 8>>& rows) {
        ShakeSamples out;
        if (rows.empty()) return out;
        V rotation_sum{}, translation_sum{};
        for (const auto& row : rows) {
            const V rotation{row[0], row[1], row[2]}, translation{row[4], row[5], row[6]};
            for (int i = 0; i < 3; ++i) { rotation_sum[i] += rotation[i]; translation_sum[i] += translation[i]; }
            out.rotations.push_back(rotation); out.translations.push_back(translation);
        }
        const float inverse = 1.f / static_cast<float>(rows.size());
        for (std::size_t n = 0; n < rows.size(); ++n)
            for (int i = 0; i < 3; ++i) { out.rotations[n][i] -= rotation_sum[i] * inverse; out.translations[n][i] -= translation_sum[i] * inverse; }
        return out;
    }
};

float shake_curve(const std::array<std::array<float, 4>, 4>& points, float input) {
    const float basis[4][4] = {{-1, 3, -3, 1}, {3, -6, 3, 0}, {-3, 3, 0, 0}, {1, 0, 0, 0}};
    float coefficients[4][4];
    for (int row = 0; row < 4; ++row)
        for (int lane = 0; lane < 4; ++lane)
            coefficients[row][lane] = std::fma(points[3][lane], basis[row][3], std::fma(points[2][lane], basis[row][2], std::fma(points[1][lane], basis[row][1], points[0][lane] * basis[row][0])));
    const auto evaluate = [&](const float powers[4], int lane) {
        return std::fma(coefficients[3][lane], powers[3], std::fma(coefficients[2][lane], powers[2], std::fma(coefficients[1][lane], powers[1], coefficients[0][lane] * powers[0])));
    };
    float t = 0.5f;
    for (int iteration = 0; iteration < 10; ++iteration) {
        const float square = t * t;
        const float cubic[4] = {square * t, square, t, 1.f}, slope[4] = {square * 3.f, t * 2.f, 1.f, 0.f};
        const float value = evaluate(cubic, 0), result = evaluate(cubic, 1), derivative = evaluate(slope, 0);
        const float residual = input - value;
        if (iteration == 9 || !(std::fabs(residual) > std::bit_cast<float>(0x3c23d70au) && std::fabs(derivative) > std::bit_cast<float>(0x34000000u))) return result;
        t = residual / derivative + t;
    }
    return 0.f;
}

struct ShakeEffect {
    V translation{};
    float time = 0.f, impulse = 0.f, weight = 0.f;
    bool landing_impulse(const V& normal, const V& velocity, const CameraSettings& S) {
        const float speed = length(velocity);
        if (std::bit_cast<float>(0x3727c5acu) > speed) return false;
        const V direction = scale(velocity, 1.f / speed);
        const float cosine = clampf(dot(scale(normal, -1.f), direction), -1.f, 1.f);
        const float angle = std::acos(cosine) * std::bit_cast<float>(0x3f22f983u);
        const float weighted_speed = speed * (1.f - clampf(angle, 0.f, 1.f));
        if (weighted_speed <= 0.f) return false;
        const float fraction = clampf((weighted_speed - S.shake_impulse_min_velocity) / (S.shake_impulse_max_velocity - S.shake_impulse_min_velocity), 0.f, 1.f);
        const float magnitude = (fraction * fraction) * S.shake_impulse_magnitude;
        if (magnitude > impulse) { impulse = magnitude; return true; }
        return false;
    }
    Basis update(float dt, float speed, float distance, const Basis& basis, bool enabled, const ShakeSamples& samples, const CameraSettings& S) {
        weight = clampf(enabled ? std::fma(dt, 5.f, weight) : -std::fma(dt, 5.f, -weight), 0.f, 1.f);
        float amplitude = S.shake_amplitude_top_speed != 0.f
            ? std::fma(shake_curve(S.shake_amplitude_curve, clampf(speed / S.shake_amplitude_top_speed, 0.f, 1.f)), S.shake_amplitude_max - S.shake_amplitude_min, S.shake_amplitude_min)
            : S.shake_amplitude_min;
        amplitude = (impulse + amplitude) * weight;
        float frequency = S.shake_frequency_top_speed != 0.f
            ? std::fma(shake_curve(S.shake_frequency_curve, clampf(speed / S.shake_frequency_top_speed, 0.f, 1.f)), S.shake_frequency_max - S.shake_frequency_min, S.shake_frequency_min)
            : S.shake_frequency_min;
        if (impulse > 0.f) frequency = S.shake_impulse_frequency;
        time = std::fma(S.shake_data_fps * frequency, dt, time);
        const float whole = std::trunc(time);
        const float fraction = std::fma(-whole, 1.f, time);
        const std::size_t count = samples.rotations.size();
        const std::size_t left = static_cast<std::size_t>(static_cast<std::uint32_t>(time - fraction)) % count, right = (left + 1) % count;
        const float distance_weight = clampf((std::bit_cast<float>(0x4059999au) - distance) * std::bit_cast<float>(0x3fd55552u), 0.f, 1.f);
        const float inverse_fraction = 1.f - fraction;
        float angles[3];
        for (int i = 0; i < 3; ++i) {
            const float interpolated = std::fma(samples.rotations[left][i], inverse_fraction, samples.rotations[right][i] * fraction);
            angles[i] = ((interpolated * amplitude) * distance_weight) * S.shake_rotation_multiplier;
        }
        angles[2] *= S.shake_dutch_multiplier;
        const Basis rotation = basis_from_angles(angles[0], angles[1], angles[2]);
        float local[3];
        for (int i = 0; i < 3; ++i) {
            const float interpolated = std::fma(samples.translations[left][i], inverse_fraction, samples.translations[right][i] * fraction);
            local[i] = ((interpolated * S.shake_translation_multiplier) * amplitude) * distance_weight;
        }
        for (int i = 0; i < 3; ++i) translation[i] = std::fma(basis.c[2][i], local[2], std::fma(basis.c[1][i], local[1], std::fma(basis.c[0][i], local[0], 0.f)));
        Basis result;
        for (int column = 0; column < 3; ++column)
            for (int i = 0; i < 3; ++i)
                result.c[column][i] = std::fma(rotation.c[column][2], basis.c[2][i], std::fma(rotation.c[column][1], basis.c[1][i], rotation.c[column][0] * basis.c[0][i]));
        impulse = (1.f - S.shake_impulse_decay) * impulse;
        if (impulse < std::bit_cast<float>(0x3ba3d70au)) impulse = 0.f;
        return result;
    }
};

struct Env { // BlendEnvironment
    const State* state; const Subj* subject; const Rig* rig; V rig_forward; float heading_multiplier; float previous_distance;
    bool special_camera_flag() const { return state->flags & 0x10; }
    float compass_north(unsigned entry) const { return entry < 9 ? subject->compass[entry] : 0.f; }
    float air_progress() const {
        const Subj& s = *subject;
        if (s.is_ground_camera(rig->height_mode)) return 1.f;
        if (state->apex_height <= 0.f) return 0.f;
        const float remaining = s.trajectory_duration - s.trajectory_time;
        return clampf(s.trajectory_duration <= 0.f ? 1.f : (s.trajectory_duration - remaining) / s.trajectory_duration, 0.f, 1.f);
    }
    float apex_progress() const {
        const Subj& s = *subject; const State& m = *state;
        if (s.is_ground_camera(rig->height_mode)) return (m.flags & 0x40) ? 0.f : 1.f;
        if (m.apex_height <= 0.f || s.valid_trajectory_duration() < m.apex_time) return 0.f;
        const float twice = m.apex_time * 2.f, remaining = s.valid_trajectory_duration() - twice;
        if (s.trajectory_time > twice) return clampf((s.trajectory_time - twice) / remaining + 1.f, 1.f, 2.f);
        return s.trajectory_time / twice;
    }
    float raw_blend_value(unsigned kind, float authored, float dt) const {
        const Subj& s = *subject; const State& m = *state;
        switch (kind) {
        case 0: return authored;
        case 1: return std::fabs(dot(rig->velocity, s.transform.c[2]));
        case 2: return dot(rig->acceleration, rig_forward);
        case 3: return heading_multiplier * 0.f;
        case 4: return m.apex_height;
        case 5: return air_progress();
        case 6: return m.velocity_incline * kRad;
        case 7: return previous_distance;
        case 8: return apex_progress();
        case 9: return m.absolute_velocity_incline * kRad;
        case 10: return m.landing_incline * kRad;
        case 11: return m.mirrored() ? -s.steering[1] : s.steering[1];
        case 12: return s.steering_for_blend(m.mirrored());
        case 13: return dt == 0.f ? 0.f : s.steering_for_turn(m.mirrored());
        case 14: return dt == 0.f ? 0.f : kMaxFloat;
        case 15: return m.frontside_angle;
        case 16: return s.valid_trajectory_duration();
        case 20: return m.direction_incline * kRad;
        // ==== camera ==== GetBlendRawValue 82E07708: 17 / 18 = the subject's look stick X / Y (vtable +472, 82E07AC8 / AF0),
        // 19 = CameraMan::GetLookStickHeading 82E00F78 (-heading of the normalized (X, 0, Y)). No retail camera_shots
        // entry uses 17..19 (blend types present: 0, 1, 5..9, 13, 16, 20..23). The port's direction_to_angles returns 0
        // for a centred stick; TU3 normalizes without a guard there (NaN).
        case 17: return s.look[0];
        case 18: return s.look[1];
        case 19: return -direction_to_angles({s.look[0], 0.f, s.look[1]}).heading;
        case 21: case 22: case 23: return 0.f;
        default: return 0.5f;
        }
    }
};

void shot_update_normal(ShotParams& s, float north, float heading_mirror) {
    if (s.use_previous) return;
    const float from = s.heading;
    const float delta = wrap(-s.heading - from);
    float heading = wrap(std::fma(delta, (1.f - heading_mirror) * .5f, from));
    heading = wrap(heading + north);
    s.arm = quaternion_from_angles(s.elevation, heading, 0.f);
}
V reference_point(const ShotParams& s, const std::array<V, 10>& positions, const V& board_dir, const V& fallback) {
    const V off = scale(board_dir, s.board_offset);
    V sum{0, 0, 0}; float weight_sum = 0.f;
    for (int i = 0; i < 10; ++i) {
        const float w = s.weights[i];
        weight_sum = w + weight_sum;
        for (int k = 0; k < 3; ++k) sum[k] = std::fma(positions[i][k] + off[k], w, sum[k]);
    }
    if (9.99999975e-5f > std::fabs(weight_sum)) return fallback;
    return scale(sum, 1.f / weight_sum);
}
void shot_interpolate(ShotParams& out, const ShotParams& from, const ShotParams& to, float fraction) {
    const auto blend = [&](float a, float b) { return interpolate_float(a, b, fraction); };
    out.distance = blend(from.distance, to.distance); out.lens_length = blend(from.lens_length, to.lens_length);
    for (int i = 0; i < 4; ++i) out.smoothing[i] = blend(from.smoothing[i], to.smoothing[i]);
    for (int i = 0; i < 10; ++i) out.weights[i] = blend(from.weights[i], to.weights[i]);
    out.board_offset = blend(from.board_offset, to.board_offset); out.elevation = blend(from.elevation, to.elevation);
    for (int i = 0; i < 3; ++i) out.framing[i] = blend(from.framing[i], to.framing[i]);
    out.follow_in_air = to.follow_in_air; out.mirror_for_stance = to.mirror_for_stance; out.snap = to.snap; out.use_previous = to.use_previous;
    out.use_drop_predictor = to.use_drop_predictor; out.use_free_stick = to.use_free_stick; out.avoidance_override = to.avoidance_override;
    out.blur = blend(from.blur, to.blur); out.transition_blur = to.transition_blur; out.opacity = blend(from.opacity, to.opacity);
    out.collision_hint = to.collision_hint; out.anchor = to.anchor; out.compass_north = to.compass_north; out.world_heading = blend(from.world_heading, to.world_heading);
    out.arm = interpolate_orientation(from.arm, to.arm, fraction);
    out.camera_orientation = interpolate_orientation(from.camera_orientation, to.camera_orientation, fraction);
}
} // namespace

struct CameraRig::Impl {
    CameraProfile profile;
    CameraSettings S;
    // CameraMan
    State state; Rig rig;
    ShotNode current; ShotParams previous, interpolated;
    float elapsed = 0.f, transition_distance = 0.f, transition_duration = 0.f, transition_override = -1.f; bool instant_changes = false;
    // orientation + composer
    struct Orientation {
        std::array<float, 4> target{0, 0, 0, 0};
        Basis basis{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
        ScalarTracker pitch, yaw; TrackerLimits pitch_p, yaw_p;
        float pan_smoothing = 0, tilt_smoothing = 0, roll = 0, framing_mirror = 1.f;
    } orientation;
    struct Composer { float roll = 0, yaw = 0, pitch = 0; V reference{}; } composer;
    struct Frame { Basis basis{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}; V position{}; float fov_degrees = 0.f; } frame;
    V subject_forward{0, 0, 1}; float heading_multiplier = 1.f;
    // subject publisher
    Mat previous_physical; V grind_position{}; AnchorState anchor_entries[7];
    // ==== high camera ==== the camera globals' grind bytes (82DF8E80, the only runtime writer): +37 IsGrindLedgeLeft, +38
    // IsGrindLedgeRight (82DF5ED0 / 82DF5EE0), +39 the subject grinding last tick.
    bool grind_ledge_left = false, grind_ledge_right = false, grind_last = false;
    struct Compass {
        float headings[9]{}, movement_heading = 0, orbit_delta = 0; V velocity{}, damped_velocity{}, previous_position{}; bool previous_reset = true; float stopped_time = 0, deadzone_size = 0;
        float deadzone_position[2]{}, deadzone_velocity[2]{};
    } compass;
    camera_native::Compass native_compass; // ==== camera ==== the orbit / follow / camera headings (camera_compass.hpp)
    camera_native::FreeCam free_cam;       // ==== camera ==== FreeCamManager (CameraMan+588): the look stick's pitch offset
    std::array<float, 2> last_look{};      // the latest published look stick (describe)
    // graph
    std::string active_state;
    // ==== camera ==== SlowMotionController::Data (CreateInstance 82BB2138): +0x08 time in slow motion, +0x0C the first predicted
    // air time, +0x10 the time before the prediction, +0x17 the prediction latched; `active` = the behaviour runs (its state is on).
    struct SlowMotion { float time_in = 0.f, first_air = 1.f, before_air = 0.f; bool latched = false, active = false; } slow;
    std::optional<CameraSlowMotionSettings> slow_settings;
    std::vector<CameraSimRate> sim_rates;
    static bool slow_motion_state(const std::string& state) { return state == "Air.MegaParkAirBugFix"; } // cameragraph_low.xml
    // Begin 82BB1EBC..1F14 / Update 82BB2100..214C: PointGraphEval::Evaluate(16, x, y, progress) (the 82481E10 scan), then
    // 1 / (curve * (fps_at_scale_one - 60) + 60), posted with one tick of slow motion (fused as the Skate 2 port's Skate 3 core).
    CameraSimRate slow_rate(float progress) const {
        const auto& g = *slow_settings;
        float curve = g.y[0];
        if (!(progress < g.x[0])) {
            curve = g.y[15];
            if (progress < g.x[15]) {
                for (unsigned upper = 1; upper < 16; ++upper) {
                    if (!(progress < g.x[upper])) continue;
                    const unsigned lower = upper - 1;
                    const float width = g.x[upper] - g.x[lower];
                    curve = width <= 0.f ? g.y[upper] : std::fma((g.y[upper] - g.y[lower]) / width, progress - g.x[lower], g.y[lower]);
                    break;
                }
            }
        }
        return {1.f / std::fma(curve, g.fps_at_scale_one - 60.f, 60.f), 1};
    }
    CameraCollisionFn collision;
    CameraCollisionFn positioner_collision; // ==== water ==== the positioner's six lines (TU3: the masked query server); empty = collision
    DropPredictor drop;
    PathEvaluator paths[3];
    ShakeEffect shake[2];
    ShakeSamples shake_samples[2];
    Breadcrumbs breadcrumbs;
    explicit Impl(CameraProfile p) : profile(std::move(p)), S(profile.settings) {
        rig.heading_p = {}; rig.elevation_p = {}; rig.anchor_p = {};
        orientation.pitch_p = {}; orientation.yaw_p = {};
        previous = interpolated = ShotParams{};
    }

    const ShotDefinition& load(const std::string& name) const {
        const auto it = profile.shots.find(name);
        if (it == profile.shots.end()) throw std::runtime_error("camera shot missing: " + name);
        return it->second;
    }
    Env env(const Subj& s) const { return Env{&state, &s, &rig, subject_forward, heading_multiplier, previous.distance}; }

    // ---------------- shots
    void setup(ShotNode& n, const Env& e, std::vector<std::string>& ancestry, int& count) {
        if (n.def.type != 1) return;
        ancestry.push_back(n.def.name);
        for (const auto& name : n.def.children) {
            if (name.empty()) break;
            if (std::find(ancestry.begin(), ancestry.end(), name) != ancestry.end()) throw std::runtime_error("cyclic camera shot " + name);
            if (++count > 64) throw std::runtime_error("camera shot exceeds 64 children");
            ShotNode child{load(name), {}};
            setup(child, e, ancestry, count);
            n.children.push_back(std::move(child));
        }
        ancestry.pop_back();
        n.def.blend_value = e.raw_blend_value(n.def.blend_type, n.def.blend_value, 0.f);
    }
    void node_update(ShotNode& n, float dt, const Env& e) {
        if (n.def.type == 0) {
            unsigned entry = n.def.shot.compass_north;
            if (entry == 6 && e.special_camera_flag()) entry = 5;
            shot_update_normal(n.def.shot, e.compass_north(entry), e.heading_multiplier);
            return;
        }
        if (n.children.empty()) return;
        ShotDefinition& d = n.def;
        const float raw = e.raw_blend_value(d.blend_type, d.blend_value, dt);
        { // filter_blend_value
            const float response = 1.f - d.blend_smoothing;
            const float next = std::fma(response * response, raw - d.blend_value, d.blend_value);
            const float lo = d.blend_points[0], hi = d.blend_points[n.children.size() - 1];
            const float lower = lo - next >= 0.f ? lo : next;
            d.blend_value = hi - lower >= 0.f ? lower : hi;
        }
        const std::size_t count = n.children.size();
        std::size_t left = 0, right = 0; float fraction = 1.f; bool found = false;
        for (std::size_t i = 0; i < count; ++i) {
            if (d.blend_points[i] > d.blend_value) {
                found = true;
                if (i == 0) { left = right = 0; fraction = 1.f; }
                else { left = i - 1; right = i; fraction = (d.blend_value - d.blend_points[i - 1]) / (d.blend_points[i] - d.blend_points[i - 1]); }
                break;
            }
        }
        if (!found) { left = count >= 2 ? count - 2 : 0; right = count - 1; fraction = 1.f; }
        fraction = std::sin(fraction * kPi - kHalfPi) * .5f + .5f;
        node_update(n.children[left], dt, e);
        node_update(n.children[right], dt, e);
        shot_interpolate(d.shot, n.children[left].def.shot, n.children[right].def.shot, fraction);
    }
    float duration(bool camera_man) const {
        const ShotDefinition& d = current.def;
        switch (d.transition_units) {
        case 1: return d.transition_time * kStep;
        case 2: { const float speed = (camera_man && d.transition_time <= 0.f) ? 9.99999975e-5f : d.transition_time; return transition_distance / speed; }
        default: return d.transition_time;
        }
    }
    void make_instant() { transition_override = -1.f; elapsed = duration(false); }
    bool is_transitioning() const { return elapsed < duration(true); }
    float framing_fraction() const {
        const float d = duration(true);
        if (d <= 0.f) return 1.f;
        return sine_blend(clampf(elapsed / d, 0.f, 1.f));
    }
    const ShotParams& first_leaf() const { const ShotNode* n = &current; while (!n->children.empty()) n = &n->children.front(); return n->def.shot; }
    bool set_shot(const std::string& name, bool force, const Subj& s) {
        if (!force && current.def.name == name) return false;
        ShotNode node{load(name), {}};
        previous = interpolated;
        if (node.def.shot.use_previous) {
            ShotParams& sh = node.def.shot;
            sh.distance = interpolated.distance; sh.lens_length = interpolated.lens_length; sh.heading = interpolated.heading; sh.elevation = interpolated.elevation;
            sh.framing = interpolated.framing; sh.arm = interpolated.arm;
        }
        current = std::move(node);
        if (instant_changes) make_instant(); else elapsed = 0.f;
        std::vector<std::string> ancestry; int count = 0;
        setup(current, env(s), ancestry, count);
        const ShotParams& sh = current.def.shot;
        const V target = position_from_angles(rig.anchor, {0, 0, 0}, sh.elevation, sh.heading, sh.distance);
        transition_distance = length(sub(target, rig.positioner.position));
        return true;
    }
    void apply_graph_transition(float incoming, float outgoing) {
        if (incoming >= 0.f) current.def.transition_time = incoming;
        else if (transition_override >= 0.f) current.def.transition_time = transition_override;
        transition_override = outgoing >= 0.f ? outgoing : -1.f;
    }
    void shots_update(float dt, const Env& e) {
        elapsed = dt + elapsed;
        node_update(current, dt, e);
        transition_duration = duration(false);
        float fraction = transition_duration <= 0.f ? 1.f : elapsed / transition_duration;
        fraction = -fraction >= 0.f ? 0.f : fraction;
        fraction = 1.f - fraction >= 0.f ? fraction : 1.f;
        shot_interpolate(interpolated, previous, current.def.shot, fraction);
    }

    // ---------------- manager state
    void update_timing(const Subj& s) {
        time_without_trajectory_update(s);
        if (s.reset || state.reset_requested()) {
            state.options |= 0x80; state.flags &= ~4u; state.trajectory_camera_distance = 0; state.centred_time = 0; state.steering_time = 0; state.collision_elevation = 0;
            state.instant_frames = 3; state.anchor_velocity = {0, 0, 0};
        }
        state.steering_time = std::fabs(s.steering[0]) <= S.steering_threshold ? 0.f : state.steering_time + kStep;
        state.centred_time = std::fabs(s.steering_for_turn(state.mirrored())) >= S.steering_threshold ? 0.f : state.centred_time + kStep;
        state.flags = (state.flags & ~8u) | ((s.stance_592 != s.stance_560) ? 8u : 0u);
    }
    void time_without_trajectory_update(const Subj& s) { state.time_without_trajectory = s.trajectory_valid ? 0.f : state.time_without_trajectory + kStep; }
    void update_slope_relation(const Subj& s) {
        state.launch_landing_heading_delta = kPi;
        if (s.launch_normal[1] < 0.99f && s.landing_normal[1] < 0.99f) {
            const float launch = normalize_angle(direction_to_angles(s.launch_normal).heading), landing = normalize_angle(direction_to_angles(s.landing_normal).heading);
            state.launch_landing_heading_delta = std::fabs(normalize_angle(landing - launch));
        }
    }
    void update_air(const Subj& s) {
        const float previous_delta = state.landing_height_delta;
        state.landing_height_delta = s.landing_position[1] - s.launch_position[1];
        state.apex_height = s.apex_position[1] - s.launch_position[1];
        state.apex_time = s.apex_time; state.launch_position = s.launch_position;
        state.apex_height_ratio = state.trajectory_camera_distance != 0.f ? state.apex_height / state.trajectory_camera_distance : 0.f;
        state.landing_normal = s.landing_normal;
        state.launch_incline = std::acos(clampf(s.launch_normal[1], -1.f, 1.f));
        state.flags &= ~0x10u;
        const bool ground = s.is_ground_camera(rig.height_mode);
        if (ground || !s.trajectory_valid) state.flags &= ~4u;
        else {
            if (state.flags & 4) { if (std::fabs(state.landing_height_delta - previous_delta) > 0.001f) rig.flags_517 |= 8; }
            else { state.trajectory_camera_distance = length(sub(rig.positioner.position, s.anchors[state.selected_anchor].position)); rig.flags_517 &= ~8u; }
            state.flags |= 4;
            state.landing_incline = std::acos(clampf(state.landing_normal[1], -1.f, 1.f));
            state.signed_landing_incline = state.landing_incline;
            if (dot(s.transform.c[2], state.landing_normal) > 0.f) state.signed_landing_incline = -state.landing_incline;
            if (state.launch_incline > 1.2217305f && state.landing_incline > 0.5235988f) state.flags |= 0x10; // 82DFE0E0: 70 / 30 degrees
            update_slope_relation(s);
        }
        rig.h_weight = (!ground && s.trajectory_valid) ? clampf(s.trajectory_time / s.trajectory_duration, 0.f, 1.f) : 0.f;
        if (ground) {
            if (!(state.flags & 0x40) && !(rig.positioner.flags & 0x80)) {
                if (dot(state.previous_velocity, state.ground_normal) < -0.0f) shake[0].landing_impulse(state.ground_normal, state.previous_velocity, S);
                state.landing_height_delta = 0.f;
            }
        } else if (rig.h_time >= rig.h_duration && s.trajectory_valid && state.landing_height_delta > -3.f && !false) {
            if ((state.flags & 2) || s.air_flag_452) rig.flags_516 |= 0x40;
            else if (rig.previous_height != kMaxFloat && rig.reference_height != kMaxFloat) {
                rig.h_start = rig.reference_height; rig.h_end = state.landing_height_delta + rig.reference_height;
                rig.h_duration = s.trajectory_duration - s.trajectory_time; rig.h_time = 0.f;
            }
        }
        state.flags = (state.flags & ~0x40u) | (ground ? 0x40u : 0u);
        state.previous_velocity = rig.velocity;
    }
    void update_incline(const Subj& s) {
        state.ground_normal = s.ground_normal;
        const V normal = s.last_valid_ground_up;
        if (normal[1] > 0.99996f && !s.grinding) {
            state.velocity_incline = 0; state.absolute_velocity_incline = 0; state.frontside_angle = 0; state.ground_heading = 0; state.direction_incline = 0; state.flags &= ~0x20u;
            return;
        }
        const V up{0, 1, 0};
        const V direction = length(state.anchor_velocity) > 1.0e-5f ? normalize(state.anchor_velocity) : s.transform.c[2];
        state.velocity_incline = kHalfPi - angle_between(up, direction);
        state.absolute_velocity_incline = std::fabs(state.velocity_incline);
        state.ground_heading = direction_to_angles(normal).heading;
        const V projected = scale(normal, dot(up, normal));
        const V tangent = normalize(sub(up, projected));
        const V cr{std::fma(-normal[2], tangent[1], normal[1] * tangent[2]), std::fma(-normal[0], tangent[2], normal[2] * tangent[0]), std::fma(-normal[1], tangent[0], normal[0] * tangent[1])};
        state.frontside_angle = atan_ratio(dot(direction, cr), dot(direction, tangent));
        state.flags = (state.flags & ~0x20u) | (state.frontside_angle > 0.f ? 0x20u : 0u);
        if (state.mirrored()) state.frontside_angle *= -1.f;
        // ==== high camera ==== the incline's tail: while the bound anchor moves (any |velocity| component above FLT_EPSILON),
        // direction_incline = 90 deg - the angle between Subject+384 (the grind direction) and up, the GrindInclineAngle condition
        // (82E002A8, degrees) and blend type 20 (bl_grind) read.
        if (std::fabs(state.anchor_velocity[0]) > 1.1920929e-7f || std::fabs(state.anchor_velocity[1]) > 1.1920929e-7f || std::fabs(state.anchor_velocity[2]) > 1.1920929e-7f)
            state.direction_incline = normalize_angle(kHalfPi - angle_between(s.direction_424, up));
    }
    void update_mirrors(float dt, const Subj& s) {
        if (!state.reset_requested() && !s.is_ground_camera(rig.height_mode)) return;
        const bool option = state.reset_requested() ? first_leaf().mirror_for_stance : current.def.shot.mirror_for_stance;
        const float target = (option && state.mirrored()) ? -1.f : 1.f;
        if (state.reset_requested()) {
            for (ScalarTracker* t : {&state.heading_mirror, &state.framing_mirror}) { t->target = target; t->position = target; t->velocity = 0; t->acceleration = 0; }
        } else {
            state.heading_mirror.update(dt, target, mirror_limits(100.f, 500.f));
            state.framing_mirror.update(dt, target, mirror_limits(15.f, 50.f));
        }
    }
    float bind_shot(const ShotParams& shot, const Subj& s, bool transitioning) {
        const bool reset = state.reset_requested();
        rig.avoidance_mode = (state.options & 0x20) ? 1u : 0u;
        rig.flags_516 = (rig.flags_516 & ~0x62u) | (transitioning ? 0x20u : 0u) | ((shot.follow_in_air ? 1u : 0u) << 6 & 0x40u) | ((shot.avoidance_override ? 1u : 0u) << 1);
        rig.flags_517 = (rig.flags_517 & 0x7f) | ((s.stance_560 & 1u) << 7);
        const V at = quaternion_at(shot.arm);
        const Angles a = direction_to_angles({at[0], at[1], at[2]});
        const float elevation = -a.pitch, heading = a.heading;
        float distance = shot.distance;
        float drop_elevation = 0.f;
        if (state.options & 0x40) {
            const float speed = length(state.anchor_velocity);
            const float lo = (state.options & 0x10) ? 0.7f : 0.9f, hi = (state.options & 0x10) ? 0.8f : 1.0f;
            const float scale_drop = clampf(-std::fma(speed - 4.f, std::bit_cast<float>(0x3cccccd0u), -hi), lo, hi);
            drop_elevation = drop.elevation * scale_drop;
            distance = drop.distance_offset + distance;
        }
        float collision_elevation = 0.f;
        if (!reset) {
            const float maximum = distance - 2.5f >= 0.f ? 2.5f : distance;
            const float fraction = clampf((maximum - rig.positioner.available_distance) / maximum, 0.f, 1.f);
            const float angle = (s.off_board ? 60.f : 50.f) * kDeg;
            float target = std::fma(angle, fraction, -drop_elevation);
            target = target >= 0.f ? target : 0.f;
            if (s.is_ground_camera(rig.height_mode) && s.ground_normal[1] < -0.2f) target *= -1.f;
            const bool outward = (target > 0.f && state.collision_elevation < target) || (target < 0.f && state.collision_elevation > target);
            const float step = angle * (outward ? 0.06666667f : 0.0100000f);
            state.collision_elevation = std::fabs(target - state.collision_elevation) > step ? (target >= state.collision_elevation ? state.collision_elevation + step : state.collision_elevation - step) : target;
            collision_elevation = clampf(state.collision_elevation, -1.396f, 1.396f);
        }
        rig.distance = distance;
        const float turns = std::floor(std::fma(heading, 0.15915494f, 0.5f));
        const float reference = -std::fma(turns, kTau, -heading);
        rig.heading_reference = reference;
        if (reset) rig.heading_target = reference;
        else { const float from = rig.avoidance_heading; rig.heading_target = wrap(std::fma(wrap(reference - from), 1.f - rig.heading_weight, from)); }
        rig.set_elevation(elevation, !reset);
        rig.elevation_offset = drop_elevation + free_cam.pitch_4; // ==== camera ==== Rig+360 = f24 + f22 (82DFF73C): drop elevation + FreeCam pitch
        rig.additional_elevation = collision_elevation;
        rig.flags_517 = (rig.flags_517 & ~0x20u) | ((shot.compass_north != 5 ? 1u : 0u) << 5);
        state.blur = reset ? 0.f : (transitioning ? shot.transition_blur : shot.blur);
        const float hm = shot.compass_north == 2 ? 1.f : state.heading_mirror.position;
        orientation.framing_mirror = shot.compass_north == 2 ? 1.f : state.framing_mirror.position;
        rig.collision_mode = shot.collision_hint;
        const float h = 1.f - shot.smoothing[0], e = 1.f - shot.smoothing[1], pan = 1.f - shot.smoothing[2], tilt = 1.f - shot.smoothing[3];
        rig.heading_smoothing = 1.f - (-std::fma(h, h, -1.f));
        rig.elevation_smoothing = 1.f - (-std::fma(e, e, -1.f));
        orientation.pan_smoothing = -std::fma(pan, pan, -1.f);
        orientation.tilt_smoothing = -std::fma(tilt, tilt, -1.f);
        orientation.roll = composer.roll;
        return hm;
    }

    // ---------------- rig
    static TrackerLimits angle_params(const AngleSettings& a, float smoothing) {
        TrackerLimits p; p.speed = a.speed * kDeg; p.accel_min = a.accel_min * kDeg; p.accel_max = a.accel_max * kDeg;
        p.umbra = a.umbra * kDeg; p.penumbra = a.penumbra * kDeg; p.smooth_min = smoothing; p.smooth_max = smoothing; return p;
    }
    void update_heading(float dt) {
        if (!(rig.flags_517 & 0x20) && rig.heading_weight == 0.f) return;
        const float error = std::fabs(wrap(rig.heading_target - rig.current_heading()));
        float smoothing = 1.f - rig.heading_smoothing;
        const float capped = 0.8f - smoothing >= 0.f ? smoothing : 0.8f;
        smoothing = error < 0.785398f ? std::fma(capped - smoothing, error * 1.2732395f, smoothing) : capped;
        if (rig.reset_time > 0.f) rig.reset_heading(true);
        rig.heading_p = angle_params(S.heading, smoothing);
        if (rig.heading_weight > 0.f) { rig.heading_p.accel_min *= 2.f; rig.heading_p.accel_max *= 2.f; }
        rig.heading_p.overshoot_zeroes_velocity = false;
        rig.heading.update_angle(dt, normalize_angle(rig.heading_target), rig.heading_p);
    }
    void update_elevation(float dt) {
        if (rig.reset_time > 0.f) rig.reset_elevation(true);
        rig.elevation_p = angle_params(S.elevation, 1.f - rig.elevation_smoothing);
        rig.elevation.update_angle(dt, normalize_angle(rig.elevation_target), rig.elevation_p);
    }
    void update_height(float dt, const Subj& s) {
        const bool immediate = (rig.flags_516 & 0x40) != 0;
        if (immediate) rig.h_duration = 0.f;
        const float old_height = rig.reference_height, anchor_height = rig.anchor[1];
        float target = old_height;
        const bool blending = !immediate && rig.h_time < rig.h_duration;
        if (blending) {
            const float fraction = clamp_fraction(rig.h_time / rig.h_duration);
            target = std::fma(fraction, rig.h_end - rig.h_start, rig.h_start);
            if (rig.flags_517 & 8) { const float w = rig.h_weight * rig.h_weight; target = std::fma(1.f - w, target, anchor_height * w); }
        } else if (rig.height_mode == 0 || rig.height_mode == 2) { rig.previous_height = old_height; target = anchor_height; }
        else if (immediate || old_height > anchor_height) target = anchor_height;
        float smoothing = 1.f;
        if (old_height != kMaxFloat && !blending && rig.height_mode != 2 && s.air_flag_452) smoothing = 0.01f;
        rig.reference_height = std::fma(target - rig.reference_height, smoothing, rig.reference_height);
        if (s.off_board) {
            const float delta = rig.reference_height - anchor_height;
            if (std::fabs(delta) > 9.99999975e-5f) { rig.height_offset = delta; if (delta > 0.f) { rig.reference_height = anchor_height; rig.height_offset = 0.f; } }
            else if (std::fabs(rig.height_offset) > 0.005f) { rig.height_offset *= 0.9f; rig.reference_height += rig.height_offset; }
            else rig.height_offset = 0.f;
        } else rig.height_offset = rig.reference_height - anchor_height;
        rig.h_time += dt;
    }
    void update_anchor(float dt, const Subj& s) {
        rig.latch_time = floor_zero(rig.latch_time - dt);
        if (!s.physically_pushing) rig.flags_516 &= ~4u; else if (s.at_pushable_speed) rig.flags_516 |= 4;
        if (rig.flags_516 & 4) rig.latch_time = 0.5f;
        const float latch = clamp_fraction(S.latch_curve.evaluate(std::fma(-rig.latch_time, 2.f, 1.f))) * S.latch_scale;
        rig.input_time = floor_zero(rig.input_time - dt);
        if (s.pumping_acceleration > S.input_threshold) rig.input_time = 0.5f;
        const float input = clamp_fraction(S.input_curve.evaluate(std::fma(-rig.input_time, 2.f, 1.f))) * S.input_scale;
        float smoothing = 0.f;
        if (!(s.wiping_out || (rig.flags_517 & 0x40))) smoothing = (latch - input >= 0.f ? latch : input) * clamp_fraction((length(rig.velocity) - 8.f) * -0.25f);
        rig.anchor_p.speed = S.anchor_speed; rig.anchor_p.accel_min = rig.anchor_p.accel_max = S.anchor_accel; rig.anchor_p.smooth_min = rig.anchor_p.smooth_max = smoothing;
        V target = rig.anchor; target[1] = rig.reference_height;
        rig.anchor_t.update(dt, target, rig.anchor_p);
    }
    void update_framing(float dt) { // RigFraming::update
        if (!(rig.flags_517 & 0x40)) return;
        V camera = rig.positioner.position;
        if (!(rig.positioner.flags & 0x80)) for (int i = 0; i < 3; ++i) camera[i] = std::fma(rig.positioner.velocity[i], dt, camera[i]);
        V anchor = rig.anchor_t.position; anchor[1] = rig.reference_height;
        const V delta = sub(sub(camera, anchor), rig.offset);
        const float magnitude = length(delta);
        const V direction = magnitude > 1.0e-5f ? scale(delta, 1.f / magnitude) : V{0, 0, 0};
        const Angles a = direction_to_angles(direction);
        rig.heading_target = -a.heading - rig.heading_offset;
        rig.elevation_target = (a.pitch - rig.elevation_offset) - rig.additional_elevation;
        rig.distance = magnitude;
        rig.anchor[1] = rig.reference_height;
        rig.reset_heading(false); rig.reset_elevation(false);
    }
    void update_positioning(float dt, const Subj& s) {
        V anchor = rig.anchor_t.position; anchor[1] = rig.reference_height;
        const auto clamp_elevation = [](float v) { const float m = 1.396f; v = -m - v >= 0.f ? -m : v; return m - v >= 0.f ? v : m; };
        const float heading = rig.current_heading();
        const float elevation = clamp_elevation((rig.additional_elevation + rig.elevation_offset) + rig.elevation.position);
        const float distance = std::isnan(rig.distance) ? 1.f : rig.distance;
        const bool bypass = (rig.flags_517 & 0x40) != 0;
        Positioner& p = rig.positioner;
        if (!(rig.reset_time <= 0.f)) { p.distance_tracker.target = distance; p.distance_tracker.position = distance; p.distance_tracker.velocity = 0; p.distance_tracker.acceleration = 0; }
        rig.flags_517 &= ~0x40u;
        // Positioner::update (collision queries not ported: result 0)
        p.offset = rig.offset;
        if (p.collision_clear_time < 5.f) p.offset = scale(p.offset, p.collision_clear_time * 0.2f);
        if (bypass) { p.distance_tracker.target = distance; p.distance_tracker.position = distance; }
        else {
            const float acceleration = p.distance_tracker.position < 1.05f ? 100.f : S.distance_accel;
            p.params.accel_min = p.params.accel_max = acceleration; p.params.speed = S.distance_speed; p.params.smooth_min = p.params.smooth_max = S.distance_smoothing;
            p.distance_tracker.update(dt, distance, p.params);
        }
        p.radius = std::bit_cast<float>(0x3e051eb8u);
        p.clamp_height = s.clamp_height ? 1u : 0u; p.floor_height = s.floor_height;
        const V last_position = p.position;
        p.available_distance = distance;
        p.flags = (p.flags & 0xc1) | 0x0c;
        p.heading = heading; p.elevation = elevation; p.distance = p.distance_tracker.position;
        p.position = position_from_angles(anchor, p.offset, p.elevation, p.heading, p.distance, p.clamp_height, p.radius + p.floor_height);
        unsigned result = 0;
        if (collision) { // Positioner::resolve_collision: six fat lines, rider points -> camera and rider points -> the requested position
            const float reference_elevation = clamp_elevation(rig.elevation_offset + rig.elevation.position);
            const V reference_position = position_from_angles(anchor, p.offset, reference_elevation, heading, distance, p.clamp_height, p.radius + p.floor_height);
            const V starts[3] = {s.reference_positions[3], s.reference_positions[0], add(s.reference_positions[7], scale(s.root_up, 0.15f))};
            std::optional<CameraHit> hits[6];
            const CameraCollisionFn& lines = positioner_collision ? positioner_collision : collision; // ==== water ====
            for (int i = 0; i < 6; ++i) hits[i] = lines(starts[i % 3], i < 3 ? p.position : reference_position, p.radius);
            const auto project = [&](const V& end, float fraction) { const float f = clamp_fraction(fraction); V r; for (int k = 0; k < 3; ++k) r[k] = std::fma(end[k] - starts[0][k], f, starts[0][k]); return r; };
            if (rig.collision_mode != 2) {
                p.flags |= 2; p.available_distance = 0.f;
                for (int i = 3; i < 6; ++i) {
                    if (hits[i]) {
                        const float d = length(sub(project(reference_position, hits[i]->fraction), anchor));
                        if (!(p.available_distance - d >= 0.f)) p.available_distance = d;
                    } else { p.available_distance = distance; p.flags &= ~2u; }
                }
                if (hits[0] && hits[1] && hits[2]) {
                    p.position = project(p.position, hits[0]->fraction);
                    result = length(sub(p.position, starts[0])) < p.radius + (s.wiping_out ? S.min_distance_wipeout : S.min_distance) ? 2u : 1u;
                }
            }
        }
        if (result == 1 || result == 2) { // the camera was pulled in: the distance tracker follows the shortened distance at once
            const float d = length(sub(p.position, anchor));
            p.distance_tracker.target = d; p.distance_tracker.position = d; p.distance_tracker.velocity = 0; p.distance_tracker.acceleration = 0; p.distance = d;
        }
        p.previous_valid_position = p.position;
        p.flags = (p.flags & ~0x20u) | (result == 2 ? 0x20u : 0u);
        p.flags = (p.flags & 0x3f) | (result != 0 ? 0x80u : 0u);
        if (dt > 0.f) p.velocity = scale(sub(p.position, last_position), 1.f / dt);
        if (p.flags & 0xc0) p.collision_clear_time = 0.f; else p.collision_clear_time += dt;
        (void)s;
    }
    // RigAvoidance::update (82E04C20): predicts where the camera, the point it looks along and the rider will collide in the next AvoidanceLookahead
    // seconds; when the camera would hit something the rider does not, the heading/elevation weights swing the camera back along the rider's trail.
    void update_avoidance(float dt, const Subj& s) {
        const auto subject_speed = [&] { return dot(rig.velocity, s.transform.c[2]); };
        if (rig.avoidance_mode == 1 && subject_speed() < 0.5f) return;
        if ((rig.flags_516 & 2) || rig.disable_avoidance_time > 0.f || rig.avoidance_mode == 0) { rig.heading_weight = 0.f; rig.elevation_weight = 0.f; return; }
        switch (rig.avoidance_mode) {
        case 1: {
            V anchor = rig.anchor_t.position; anchor[1] = rig.reference_height;
            const V delta = sub(breadcrumbs.last(), anchor);
            const float magnitude = length(delta);
            if (std::bit_cast<float>(0x38d1b717u) > magnitude) return;
            const Angles angles = direction_to_angles(scale(delta, 1.f / magnitude));
            rig.avoidance_heading = -angles.heading; rig.avoidance_elevation = angles.pitch;
            break;
        }
        case 2: { const Angles angles = direction_to_angles(s.last_valid_ground_up); rig.avoidance_heading = -angles.heading; rig.avoidance_elevation = angles.pitch; break; }
        case 3: rig.avoidance_heading = rig.heading_reference; rig.avoidance_elevation = std::bit_cast<float>(0x3fbde44eu); break;
        case 4: {
            rig.avoidance_heading = wrap(rig.heading_target + std::bit_cast<float>(0x40490fdbu));
            const float low = std::bit_cast<float>(0x3e32b8c2u);
            rig.avoidance_elevation = low - rig.elevation_target >= 0.f ? low : rig.elevation_target;
            break;
        }
        default: break;
        }
        if (std::isnan(rig.avoidance_elevation)) return;
        Positioner& p = rig.positioner;
        const V prediction = position_from_angles(rig.anchor, {0, 0, 0}, rig.avoidance_elevation, rig.avoidance_heading, rig.distance, p.clamp_height, p.radius + p.floor_height);
        const bool transitioning = rig.h_time < rig.h_duration;
        V velocity = rig.velocity;
        if (transitioning) velocity[1] = (rig.h_end - rig.h_start) / rig.h_duration;
        const unsigned acceleration_flag = (rig.height_mode == 1 && !transitioning) ? 1u : 0u;
        const CameraCollisionFn none = [](const CamVec&, const CamVec&, float) { return std::optional<CameraHit>{}; };
        const CameraCollisionFn& query = collision ? collision : none;
        const float small_radius = std::bit_cast<float>(0x3ca3d70au);
        paths[0].set({p.position, velocity, S.avoid_radius_padding + p.radius, S.avoid_horizon}, acceleration_flag);
        paths[0].update(query, s.gravity);
        const float camera_time = paths[0].last_valid_time;
        const V second_start = rig.height_mode == 1 ? prediction : V{rig.anchor[0], p.position[1], rig.anchor[2]};
        paths[1].set({second_start, velocity, small_radius, S.avoid_horizon}, acceleration_flag);
        paths[1].update(query, s.gravity);
        paths[2].set({s.hips_position, velocity, small_radius, S.avoid_horizon}, acceleration_flag);
        paths[2].update(query, s.gravity);
        const float second_time = paths[1].last_valid_time, third_time = paths[2].last_valid_time;
        const bool any_acceleration = paths[1].result_acceleration_flag != 0 || paths[2].result_acceleration_flag != 0;
        const float other_time = second_time - third_time >= 0.f ? second_time : third_time;
        if (third_time >= second_time) rig.flags_516 |= 1;
        if (!s.off_board && (p.flags & 0x20)) {
            rig.heading_weight = dt * 0.5f + rig.heading_weight;
            rig.elevation_weight = dt * 0.5f + rig.elevation_weight;
        } else if (!s.off_board && rig.height_mode != 1 && (any_acceleration ? other_time * 0.5f > camera_time : other_time > camera_time)) {
            const float target = clamp_fraction(1.f - camera_time / S.avoid_horizon);
            const float heading_target = rig.heading_weight - target >= 0.f ? rig.heading_weight : target;
            const float elevation_target = rig.elevation_weight - target >= 0.f ? rig.elevation_weight : target;
            rig.heading_weight = std::fma(1.f - S.avoid_heading_smoothing, heading_target - rig.heading_weight, rig.heading_weight);
            rig.elevation_weight = std::fma(1.f - S.avoid_elevation_smoothing, elevation_target - rig.elevation_weight, rig.elevation_weight);
        } else if ((subject_speed() > std::bit_cast<float>(0x3e19999au) && rig.reset_time <= 0.f) || s.wiping_out) {
            rig.heading_weight = floor_zero(rig.heading_weight - dt / S.avoid_ease_out);
            rig.elevation_weight = floor_zero(rig.elevation_weight - dt / S.avoid_ease_out);
            rig.flags_516 &= ~1u;
        }
        rig.heading_weight = clamp_fraction(rig.heading_weight);
        rig.elevation_weight = clamp_fraction(rig.elevation_weight);
    }
    void rig_update(float dt, const Subj& s) {
        rig.reset_time = floor_zero(rig.reset_time - dt);
        rig.disable_avoidance_time = floor_zero(rig.disable_avoidance_time - dt);
        ++rig.frame_counter;
        { // RigMode::update
            unsigned next = 99;
            if (s.in_ground_physics) next = 0; else if (s.grinding) next = 2; else if (s.trajectory_valid) next = 1;
            if (next != 99 && next != rig.height_mode) { rig.previous_height_mode = rig.height_mode; rig.height_mode = next; rig.mode_time = 0.f; }
        }
        update_avoidance(dt, s);
        update_height(dt, s);
        update_heading(dt);
        update_elevation(dt);
        { // smoothed acceleration along the velocity direction
            const float square = dot(rig.velocity, rig.velocity), magnitude = std::sqrt(square);
            const V direction = magnitude > 1.0e-5f ? scale(rig.velocity, 1.f / magnitude) : V{0, 0, 1};
            const float acc = dot(rig.acceleration, direction);
            rig.smoothed_acceleration = (rig.previous_acceleration + acc) * 0.5f;
            rig.previous_acceleration = acc;
        }
        update_anchor(dt, s);
        { V crumb = rig.anchor_t.position; crumb[1] = rig.reference_height; breadcrumbs.update(crumb); }
        update_framing(dt);
        update_positioning(dt, s);
    }
    void bind_anchor(const Subj& s, bool reset) {
        const unsigned anchor = reset ? interpolated.anchor : current.def.shot.anchor;
        if (!reset && anchor != state.selected_anchor) rig.flags_517 |= 0x40;
        state.selected_anchor = anchor;
        const AnchorState& sel = s.anchors[anchor];
        state.anchor = sel.position;
        state.anchor_velocity = reset ? V{0, 0, 0} : sel.velocity;
        for (int i = 0; i < 3; ++i) rig.acceleration[i] = state.anchor_velocity[i] - rig.velocity[i];
        rig.velocity = state.anchor_velocity;
        rig.anchor = state.anchor;
        subject_forward = s.transform.c[2];
        rig.flags_516 |= 0x10;
        composer.reference = reset ? state.anchor : rig.anchor_t.position;
    }

    // ---------------- composer / orientation
    std::array<float, 4> compose_single(const ShotParams& shot, const V& fallback, const V& camera_position, float mirror, const Subj& s) {
        composer.reference = reference_point(shot, s.reference_positions, s.board_offset_direction, fallback);
        composer.yaw = shot.framing[1] * mirror;
        composer.pitch = -shot.framing[2];
        const Basis framing = basis_from_angles(composer.pitch, composer.yaw, 0.f);
        V direction = sub(composer.reference, camera_position);
        if (!(std::fabs(direction[0]) > 1.1920929e-7f || std::fabs(direction[1]) > 1.1920929e-7f || std::fabs(direction[2]) > 1.1920929e-7f)) direction = {0, 0, 1};
        else {
            direction = normalize(direction);
            const float ceiling = std::sin(S.max_pitch * kDeg);
            if (direction[1] > ceiling) { direction[1] = ceiling; direction = normalize(direction); }
        }
        const Basis look = look_basis(direction);
        Basis result;
        for (int k = 0; k < 3; ++k) for (int i = 0; i < 3; ++i) result.c[k][i] = std::fma(look.c[2][i], framing.c[k][2], std::fma(look.c[1][i], framing.c[k][1], look.c[0][i] * framing.c[k][0]));
        return quaternion_from_basis(result);
    }
    void orientation_update(float dt, const Subj& s) {
        (void)s;
        Orientation& o = orientation;
        const V at = quaternion_at(o.target);
        const Angles a = direction_to_angles(at);
        const float pitch = -a.pitch, yaw = a.heading;
        float error = normalize_angle(normalize_angle(yaw) - o.yaw.position);
        error = error < normalize_angle(0.f) ? normalize_angle(normalize_angle(-error)) : error;
        const float umbra = S.pan_umbra * kDeg, penumbra = S.pan_penumbra * kDeg;
        const float fraction = error < umbra ? 1.f : (error < penumbra ? 1.f - wrap(error - umbra) / wrap(penumbra - umbra) : 0.f);
        const float response = S.pan_curve.evaluate(fraction);
        const float m = 1.f - S.pan_min_smoothing, minimum = -(m * m - 1.f);
        float pan = o.pan_smoothing >= minimum ? (o.pan_smoothing - minimum) * response + minimum : o.pan_smoothing;
        const auto cap = [](float v) { return v >= 1.f ? 1.f : (0.9f - v >= 0.f ? v : 0.9f); };
        pan = cap(pan); o.tilt_smoothing = cap(o.tilt_smoothing);
        if ((rig.flags_516 & 8) || rig.reset_time > 0.f) {
            o.pitch.target = o.pitch.position = normalize_angle(pitch); o.pitch.velocity = o.pitch.acceleration = 0;
            o.yaw.target = o.yaw.position = normalize_angle(yaw); o.yaw.velocity = o.yaw.acceleration = 0;
            rig.flags_516 &= ~8u;
        }
        const auto bind = [&](TrackerLimits& p, const AngleSettings& st, float smoothing, bool clamp_accel) {
            p.speed = kMaxFloat;
            p.accel_min = clamp_accel ? st.accel_min * kDeg : kMaxFloat; p.accel_max = clamp_accel ? st.accel_max * kDeg : kMaxFloat;
            p.smooth_min = smoothing < 1.f ? (st.smoothing_min - smoothing >= 0.f ? smoothing : st.smoothing_min) : 1.f;
            p.smooth_max = smoothing < 1.f ? smoothing : 1.f;
            p.umbra = st.umbra * kDeg; p.penumbra = st.penumbra * kDeg;
        };
        if (rig.flags_516 & 0x40) { bind(o.pitch_p, S.tilt, o.tilt_smoothing, (rig.flags_517 & 0x10) != 0); o.pitch.update_angle(dt, normalize_angle(pitch), o.pitch_p); }
        bind(o.yaw_p, S.pan, pan, true);
        o.yaw.update_angle(dt, normalize_angle(yaw), o.yaw_p);
        const Basis basis = basis_from_angles(o.pitch.position, o.yaw.position, 0.f);
        o.basis = rotate_about_axis(basis, basis.c[2], o.roll * o.framing_mirror);
    }

    // ---------------- subject publication (SubjectPublisher)
    Subj publish(const CameraSubject& in) {
        Subj s;
        auto mat = [](const CameraSubject& c) { Mat m; m.c[0] = c.deck_x; m.c[1] = c.deck_y; m.c[2] = c.deck_z; m.c[3] = c.deck_position; return m; };
        const Mat physical = mat(in);
        Mat root; root.c[0] = in.deck_x; root.c[1] = in.deck_y; root.c[2] = in.deck_z; root.c[3] = in.board;
        if (in.root_valid) { root.c[0] = in.root_x; root.c[1] = in.root_y; root.c[2] = in.root_z; } // ==== camera ==== the effective skeleton root
        s.reset = in.reset;
        s.skeleton_root = root;
        // 82DF80D8 (camera_native::subject_transform): the root while wiping out (State59) or off-board (State75).
        s.transform = (in.wiping_out || in.use_skeleton_root) ? root : previous_physical;
        previous_physical = physical;
        V damped = in.damped_com;
        { const V delta = sub(damped, in.com); const float d = length(delta); const float maximum = 0.145f; if (d > maximum) damped = add(scale(delta, maximum / d), in.com); }
        // The air anchor's skeleton root up: the published root's Y (HOST without a root: the reckoning up).
        s.hips_position = in.hips; s.last_valid_ground_up = in.ground_normal; s.root_up = in.root_valid ? in.root_y : in.up;
        s.clamp_height = in.clamp_height; s.floor_height = in.floor_height; s.gravity = in.gravity;
        s.pumping_acceleration = in.pumping_acceleration;
        s.in_ground_physics = in.in_ground_physics; s.grinding = in.grinding; s.trajectory_valid = in.trajectory_valid; s.wiping_out = in.wiping_out;
        s.physically_pushing = in.pushing; s.at_pushable_speed = in.pushable_speed; s.off_board = in.off_board; s.air_flag_452 = in.fixed_in_air;
        s.compass_look_target = in.compass_look_target; // ==== bails ==== Subject+560
        s.board_offset_direction = in.up; s.ground_normal = in.ground_normal;
        s.launch_position = in.launch_position; s.launch_normal = in.launch_normal; s.landing_position = in.landing_position; s.landing_normal = in.landing_normal; s.apex_position = in.apex_position;
        s.direction_424 = in.grind_direction; // ==== high camera ==== Subject+384 = Grinds +0 (setter +72; ProcessOutput's reset (1, 0, 0) off a grind)
        { // ==== high camera ==== 82DF8E80 (GameCameraManager, every tick): on the tick the subject starts grinding (Subject+670 or
          // +691, which the publisher always clears) the ledge side is decided once and held: neither when the geometry is no
          // ledge (Subject+671 = Grinds +320) or the deck's horizontal velocity (Subject+256 with Y = 0) is under 0.001 m/s,
          // else left = (normalized velocity x up) . the ledge's high side (Subject+416 = Grinds +112) < 0, right = not left.
            const bool started = in.grinding && !grind_last;
            grind_last = in.grinding;
            if (started) {
                const V flat{in.velocity[0], 0.f, in.velocity[2]};
                const float speed = length(flat);
                if (!in.grind_ledge || speed < 0.001f) { grind_ledge_left = false; grind_ledge_right = false; }
                else {
                    const V side = cross(scale(flat, 1.f / speed), V{0.f, 1.f, 0.f});
                    grind_ledge_left = dot(side, in.grind_high_side) < 0.f;
                    grind_ledge_right = !grind_ledge_left;
                }
            }
        }
        s.steering = in.steering; s.trajectory_time = in.trajectory_time; s.trajectory_duration = in.trajectory_duration; s.apex_time = in.apex_time;
        s.flag_556 = false; s.stance_560 = in.riding_fakie ? 1u : 0u; s.stance_592 = in.mirrored_stance ? 1u : 0u; // 82DF6D10 / 82DF6EA4
        s.look = in.look; // ==== camera ==== Subject+576 (82DF7734), read by the compass input +208 (82DF7CE0) and CameraMan
        // Anchors (82DF69C0): fixed 1/60 step velocities
        {
            const V board = add(in.deck_position, scale(in.up, 0.3f));
            const V air = sub(in.com, scale(in.up, 0.33f)); // Air anchor: COM - skeleton root up * 0.33 (the host publishes the reckoning up as the root up)
            if (in.reset) grind_position = add(in.deck_position, scale(in.up, 0.5f));
            else grind_position = add(grind_position, scale(in.velocity, kStep));
            const V positions[7] = {board, in.com, air, grind_position, {0, 0, 0}, damped, {0, 0, 0}};
            for (int i = 0; i < 7; ++i) {
                const V before = anchor_entries[i].position;
                anchor_entries[i].position = positions[i];
                anchor_entries[i].velocity = in.reset ? V{0, 0, 0} : scale(sub(positions[i], before), 1.f / kStep);
                s.anchors[i] = anchor_entries[i];
            }
        }
        // Reference points (82DF78A8)
        const V feet = scale(add(in.left_foot, in.right_foot), 0.5f);
        s.reference_positions = {in.head, in.hips, in.board, in.com, in.board, in.com, rig.anchor_t.position, feet, damped, state.incline_normal};
        // Compass (82DF3770)
        {
            Compass& c = compass;
            const bool trajectory = in.trajectory_valid;
            const float dt = in.reset ? 0.f : kStep;
            const V ground_normal = in.ground_normal, landing_normal = trajectory ? in.landing_normal : in.ground_normal;
            const V trajectory_direction = trajectory ? in.trajectory_heading : normalize(in.velocity);
            const float trajectory_fraction = trajectory ? clampf(in.trajectory_time / in.trajectory_duration, 0.f, 1.f) : 0.f;
            if (c.previous_reset) { c.previous_position = s.transform.c[3]; c.stopped_time = 0; c.deadzone_size = 0; }
            if (!trajectory) { // update_movement
                const bool reset = dt == 0.f || c.previous_reset;
                if (reset) { c.velocity = {0, 0, 0}; c.damped_velocity = {0, 0, 0}; }
                else {
                    c.velocity = scale(sub(s.transform.c[3], c.previous_position), 1.f / dt);
                    const float speed = length(horizontal(c.velocity));
                    const float fr = clampf((speed - S.compass_max_speed) / (S.compass_min_speed - S.compass_max_speed), 0.f, 1.f);
                    c.deadzone_size = std::fma(std::fma(fr, S.compass_max_size, -c.deadzone_size), 1.f - S.compass_smoothing, c.deadzone_size);
                    const float target[2] = {s.transform.c[3][0], s.transform.c[3][2]};
                    const float old[2] = {c.deadzone_position[0], c.deadzone_position[1]};
                    const float diff[2] = {target[0] - old[0], target[1] - old[1]};
                    const float dist = std::sqrt(diff[0] * diff[0] + diff[1] * diff[1]);
                    if (dist > c.deadzone_size) for (int i = 0; i < 2; ++i) c.deadzone_position[i] = std::fma(diff[i] / dist, dist - c.deadzone_size, old[i]);
                    for (int i = 0; i < 2; ++i) c.deadzone_velocity[i] = (c.deadzone_position[i] - old[i]) * (1.f / dt);
                    c.damped_velocity = {c.deadzone_velocity[0], 0.f, c.deadzone_velocity[1]};
                    c.previous_position = s.transform.c[3];
                }
                const float speed = length(horizontal(c.velocity));
                if (reset) c.movement_heading = -direction_to_angles(root.c[2]).heading;
                else {
                    float target = c.movement_heading, weight = 1.f;
                    c.stopped_time = (in.wiping_out || speed > 0.5f) ? 0.f : c.stopped_time + dt;
                    if (speed > 0.5f) { weight = clampf(S.compass_response, 0.f, 1.f); target = -direction_to_angles(normalize(c.damped_velocity)).heading; }
                    else if (c.stopped_time >= S.compass_lineup_time) { weight = S.compass_lineup_speed; target = -direction_to_angles(s.transform.c[2]).heading; }
                    c.movement_heading = blend_angle(c.movement_heading, target, weight);
                }
            }
            // HeadingFromDirection 82DF3888: y > 822F8B98 (0x3F7FF2E5, 0.9998) -> heading 0 (82DF38A8..38BC)
            const auto heading = [](const V& v) { return v[1] > 0.9998f ? 0.f : atan_ratio(-v[0], v[2]); };
            float launch = heading(ground_normal), landing = heading(landing_normal);
            if (std::fabs(launch - landing) > kPi) { if (launch >= landing) landing += kTau; else launch += kTau; }
            c.headings[1] = wrap(std::fma(landing - launch, trajectory_fraction, launch));
            c.headings[0] = c.movement_heading;
            const V difference = horizontal(sub(trajectory ? in.landing_position : V{0, 0, 0}, trajectory ? in.launch_position : V{0, 0, 0}));
            if (trajectory_fraction > 0.f && length(difference) > 1.f) {
                c.headings[4] = dt == 0.f ? direction_to_angles(root.c[2]).heading : -direction_to_angles(trajectory_direction).heading;
                c.headings[0] = wrap(std::fma(wrap(c.headings[4] - c.headings[0]), trajectory_fraction, c.headings[0]));
            }
            c.headings[3] = heading(s.transform.c[2]);
            { // ==== camera ==== compass.rs update_orbit (82DF4100, heading 6), update_follow (7) and the camera heading (8),
              // exact (camera_compass.hpp). Selected compass: the current shot's (5 before the first shot), the previous
              // frame's camera position; the subject's look stick (compass input +208); the fixed-in-air flag (452) and its
              // look target (Subject+560) come from the wipeout's retained-velocity phase (==== bails ====).
                namespace cn = camera_native;
                const cn::V4 position{s.transform.c[3][0], s.transform.c[3][1], s.transform.c[3][2], 0.f};
                const cn::V4 forward{s.transform.c[2][0], s.transform.c[2][1], s.transform.c[2][2], 0.f};
                const cn::V4 camera{frame.position[0], frame.position[1], frame.position[2], 0.f};
                const cn::V4 velocity{c.velocity[0], c.velocity[1], c.velocity[2], 0.f};
                const std::uint32_t selected = current.def.name.empty() ? 5u : current.def.shot.compass_north;
                cn::update_orbit(native_compass, dt, position, camera, s.look[0], selected);
                const cn::V4 look_target{s.compass_look_target[0], s.compass_look_target[1], s.compass_look_target[2], 0.f};
                cn::update_follow(native_compass, position, camera, selected, s.air_flag_452, look_target, velocity);
                native_compass.headings[8] = cn::camera_heading_8(position, forward, camera);
                for (const int i : {6, 7, 8}) c.headings[i] = native_compass.headings[i];
            }
            c.previous_reset = dt == 0.f;
            for (int i = 0; i < 9; ++i) s.compass[i] = c.headings[i];
        }
        return s;
    }

    // ---------------- stock graph: Default_cameragraph (camera type 0 = Low), OnBoard branch
    struct Choice { std::string state, shot; float in = -1.f, out = -1.f; };
    Choice choose(const Subj& s, const CameraSubject& host) const {
        (void)host;
        const float air_time = s.valid_trajectory_duration();
        const bool on_ground = rig.height_mode == 0, grinding = rig.height_mode == 2, was_grinding = rig.previous_height_mode == 2;
        const bool reentry = (state.flags & 0x10) != 0;
        const float launch_incline = state.launch_incline * kRad;
        // ==== bails ==== cameragraph_low.xml "WipeOut", the first state of the Low graph (ahead of OffBoard / OnBoard):
        // IsWipingOut, then SlowMo (IsBrokenBoneSlowMo), the four IsWipeoutBodyTweak states, else Freefall.
        if (host.graph_branches && host.wipeout_branch && s.wiping_out) {
            if (host.broken_bone_slowmo) return {"WipeOut.SlowMo", "wipeout_slowmo", 0.f, 1.f};
            switch (host.wipeout_body_tweak) {
            case 1: return {"WipeOut.CannonBall", "wipeout_cannonball", -1.f, -1.f};
            case 2: return {"WipeOut.JudoKick", "wipeout_judokick", -1.f, -1.f};
            case 3: return {"WipeOut.SwanDive", "wipeout_swandive", -1.f, -1.f};
            case 4: return {"WipeOut.Torpedo", "wipeout_torpedo", -1.f, -1.f};
            default: return {"WipeOut.Freefall", "wipeout", .1f, -1.f};
            }
        }
        // ==== camera ==== cameragraph_low.xml "OffBoard" (IsOffboard = off-board subject or running out), transcribed
        // from the stock graph like the OnBoard states below.
        if (host.graph_branches && (s.off_board || host.running_out)) {
            if (host.dropping_in) return {"OffBoard.DroppingIn", "drop_in", -1.f, .3f};
            if (host.offboard_air || host.onboard_air) {
                if (current.def.name == "low_ollie" || current.def.name == "offboard_low_air")
                    return {"OffBoard.OffboardAir.offboard_low_air_From_Low_ollie", "offboard_low_air", .2f, .5f};
                if (!reentry && state.apex_height_ratio < .67f && state.apex_height < 2.f && state.landing_height_delta > -.5f && launch_incline < 45.f &&
                    state.landing_incline * kRad < 10.f)
                    return {"OffBoard.OffboardAir.offboard_low_air", "offboard_low_air", .2f, .5f};
                return {"OffBoard.OffboardAir.offboard_air_follow", "offboard_air", -1.f, .5f};
            }
            if (host.hippy_hurdle || (host.hippy_jump && current.def.name == "hippyhurdle")) return {"OffBoard.HippyHurdle", "hippyhurdle", 0.f, .5f};
            if (host.hippy_jump) {
                if (state.apex_height_ratio < .47f && state.apex_height < 1.f && state.landing_height_delta > -.5f) return {"OffBoard.HippyJump.Low", "hippyjump", 0.f, .5f};
                return {"OffBoard.HippyJump.High", "hippyjump_high", .5f, .5f};
            }
            if (host.moving_object) return {"OffBoard.MovingObject", "moving_object", -1.f, -1.f};
            return {"OffBoard.Default", "offboard_ground", 1.f, -1.f};
        }
        // ==== high camera ==== "Skitching" (SkaterIsSkitching, Subject+648; the port has no skitching) and "NPC_Security"
        // (SkaterIsUnderThreat 82DF5050 returns false: never) sit between OffBoard and OnBoard in both graphs.
        const bool high = host.camera_type == 1;
        if (host.graph_branches && host.skitching) return {"Skitching", high ? "bl_high_skitching" : "bl_skitching", -1.f, -1.f};
        // OnBoard "FixedInAir" (IsFixedInAir: Subject+685 = PhysOut Air +452), the first OnBoard state of both graphs.
        if (s.air_flag_452) return {"FixedInAir", "fixed_in_air", 1.f, 1.f};
        const float speed = dot(rig.velocity, s.transform.c[2]); // CameraSubjectSpeed 82DF4AB8 -> 82E03060 (signed)
        const float grind_incline = state.direction_incline * kRad; // GrindInclineAngle 82E002A8
        const float transfer_angle = state.launch_landing_heading_delta * kRad; // TransferAngle
        const std::string& previous_shot = current.def.name; // IsPreviousShot
        // Air "Reentry" (IsReentry; the same substates in both graphs, only the air shot differs): ShortAir (PredictedAirTime
        // < 1.35), LowAir (PredictedMaxHeight < 1), SpineTransfer (TransferAngle > 120), Frontside (previous bl_reentry_fs, or
        // FrontsideAngle < 0 and not previous bl_reentry_bs), Backside (the mirror), else Default.
        const auto reentry_air = [&](const char* air_shot) -> Choice {
            if (air_time < 1.35f) return {"Air.Reentry.ShortAir", air_shot, -1.f, .5f};
            if (state.apex_height < 1.f) return {"Air.Reentry.LowAir", air_shot, -1.f, .5f};
            if (transfer_angle > 120.f) return {"Air.Reentry.SpineTransfer", air_shot, -1.f, .5f};
            if (previous_shot == "bl_reentry_fs" || (state.frontside_angle < 0.f && previous_shot != "bl_reentry_bs")) return {"Air.Reentry.Frontside", "bl_reentry_fs", -1.f, .5f};
            if (previous_shot == "bl_reentry_bs" || (state.frontside_angle >= 0.f && previous_shot != "bl_reentry_fs")) return {"Air.Reentry.Backside", "bl_reentry_bs", -1.f, .5f};
            return {"Air.Reentry.Default", air_shot, -1.f, -1.f};
        };
        // OnBoard "Grinding" (SkaterIsGrinding = the rig's height mode 2): GrindingStop (CameraSubjectSpeed inside +-2 and
        // GrindInclineAngle inside +-5 degrees), GrindingLedgeLeft / Right (camera globals +37 / +38, 82DF8E80), else
        // GrindingDefault. Low's stop_grind has transitionIn 0 / Out 0.3, High's only transitionOut 0.
        const auto grinding_state = [&](const char* left, const char* right, const char* plain) -> Choice {
            if (speed < 2.f && speed > -2.f && grind_incline < 5.f && grind_incline > -5.f)
                return high ? Choice{"Grinding.GrindingStop", "stop_grind", -1.f, 0.f} : Choice{"Grinding.GrindingStop", "stop_grind", 0.f, .3f};
            if (grind_ledge_left) return {"Grinding.GrindingLedgeLeft", left, 1.f, .3f};
            if (grind_ledge_right) return {"Grinding.GrindingLedgeRight", right, 1.f, .3f};
            return {"Grinding.GrindingDefault", plain, .5f, .3f};
        };
        if (high) {
            // ==== high camera ==== cameragraph_high.xml OnBoard (CameraHigh, camera type 1), in its order: the hand plant, the
            // no-comply / boneless cams and the grinds come before Air, so a footplant or a hand plant keeps its cam in the air;
            // there is no Road, Turning, OllieAnticipation, PotentialLand, plain Boneless or DeathRace state, and Ground is only
            // Manual (high_manual) / Forwards (bl_high_chase).
            if (host.graph_branches && host.handplant) return {"HandPlant", "handplant", -1.f, -1.f};
            if (host.graph_branches && host.boneless && launch_incline > 40.f) return {"HighBoneless", "highboneless", 0.f, -1.f};
            if (host.graph_branches && host.footplant) {
                if (previous_shot == "low_ollie" || previous_shot == "footplant") return {"FootPlant_From_Low_ollie", "footplant", 0.f, -1.f};
                return {"FootPlant", "highfootplant", 0.f, -1.f};
            }
            if (grinding) return grinding_state("high_grind_left", "high_grind_right", "high_grind");
            if (air_time > 0.1f) {
                if (reentry) return reentry_air("bl_high_air");
                if (launch_incline > -3.f && air_time > .2f && state.apex_height < 1.f && state.landing_height_delta > -.5f) return {"Air.LowOllie", "low_ollie", 0.f, .5f};
                return {"Air.DefaultAir", "bl_high_air", 0.f, 1.f};
            }
            if (host.manual && launch_incline < 45.f) return {"Ground.Manual", "high_manual", -1.f, -1.f};
            return {"Ground.Forwards", "bl_high_chase", -1.f, -1.f};
        }
        // ==== high camera ==== Low OnBoard "GrindExitLowOllie" / "GrindExitGround" (SkaterWasGrinding = the rig's previous height
        // mode 2, and not IsPlayerSkateboardOnGround): a low pop off a grind keeps low_ollie, any other air off a grind grind_exit.
        if (was_grinding && !on_ground) {
            if (state.apex_height_ratio < .47f && state.apex_height < 1.f && air_time > .15f && state.landing_height_delta > -.5f) return {"GrindExitLowOllie", "low_ollie", 1.f, .3f};
            if (air_time > .2f) return {"GrindExitGround", "grind_exit", .5f, -1.f};
        }
        if (air_time > 0.1f && !on_ground && !grinding) {
            if (reentry) return reentry_air("bl_air"); // ==== high camera ==== Air "Reentry", the first Air substate
            if (state.landing_height_delta < -400000.f) return {"Air.PredictorBugFix", "low_ollie", -1.f, .3f};
            if (!was_grinding && air_time > 2.f) return {"Air.MegaParkAirBugFix", "bl_air", -1.f, .5f};
            if (launch_incline > 60.f && air_time < 1.35f) return {"Air.Air_Up", "bl_air", -1.f, .5f};
            if (launch_incline > 60.f) return {"Air.Air_Up_High", "bl_air", -1.f, .5f};
            if (state.apex_height_ratio < .47f && state.apex_height < 1.f && state.landing_height_delta > -.5f) return {"Air.LowOllie", "low_ollie", 1.f, .3f};
            return {"Air.DefaultAir", "bl_air", -1.f, .5f};
        }
        // ==== camera ==== OnBoard "HandPlant" (SkaterIsPerformingHandPlant: state 600), after "Air"; Frontside when
        // FrontsideAngle < 0, else Backside.
        if (host.graph_branches && host.handplant) {
            if (state.frontside_angle < 0.f) return {"HandPlant.Frontside", "handplant_fs", -1.f, .5f};
            return {"HandPlant.Backside", "handplant_bs", -1.f, .5f};
        }
        // ==== skate3-offboard ==== OnBoard "HighBoneless" (SkaterIsPerformingBoneless and LaunchInclineAngle > 40),
        // "FootPlant_From_Low_ollie" (SkaterIsPerformingFootPlant and IsPreviousShot low_ollie / footplant), "FootPlant" and
        // "Boneless", in the stock graph's order after HandPlant. Before them the camera stayed in the board chase, so a no
        // comply (the push trick: the planted foot steps off, the board pops) framed the board and lost the skater.
        if (host.graph_branches && host.boneless && launch_incline > 40.f) return {"HighBoneless", "highboneless", 0.f, -1.f};
        if (host.graph_branches && host.footplant) {
            if (previous_shot == "low_ollie" || previous_shot == "footplant") return {"FootPlant_From_Low_ollie", "footplant", 1.f, -1.f};
            return {"FootPlant", "highfootplant", 1.f, -1.f};
        }
        if (host.graph_branches && host.boneless) return {"Boneless", "boneless", 1.f, -1.f};
        // (DeathRace: IsInWorldPainterRegion 82DF5050 returns false, never.)
        if (grinding) return grinding_state("bl_grind_ledge_left", "bl_grind_ledge_right", "bl_grind");
        // ==== speed camera ==== OnBoard "Road" (SkaterIsOnRoad 82DF5EF0) before "Ground": RoadTurning (TurningCentredTime
        // < 0.3 and CameraSubjectSpeed > 1) = bl_road_turning, else RoadStraight = bl_road. bl_road blends bl_chase (8 m/s)
        // into bl_road_fast (15 m/s, the low close road_fast leaves by lean); no transition overrides.
        if (host.on_road) {
            if (state.centred_time < .3f && speed > 1.f) return {"Road.RoadTurning", "bl_road_turning", -1.f, -1.f};
            return {"Road.RoadStraight", "bl_road", -1.f, -1.f};
        }
        // (Ground "Volume": IsInVolume "MyVolumeName", a placeholder no level defines.)
        if (host.manual && launch_incline < 45.f) return {"Ground.Manual", "bl_manual", 2.f, -1.f};
        if (host.preparing_to_jump && launch_incline < 30.f) return {"Ground.OllieAnticipation", "bl_chase", -1.f, -1.f};
        if (state.centred_time < .3f && speed > 1.f) return {"Ground.Turning", "bl_turning", -1.f, -1.f};
        const bool prev_air = previous_shot == "bl_air" || previous_shot == "air_small";
        if (prev_air && !s.in_ground_physics && !host.off_board) return {"Ground.PotentialLand", "air_small", -1.f, -1.f};
        return {"Ground.Forwards", "bl_chase", -1.f, -1.f};
    }

    void update(const CameraSubject& host, float dt) {
        Subj s = publish(host);
        last_look = s.look;
        // prepare
        update_timing(s);
        update_air(s);
        update_incline(s);
        // graph: Begin fires when the active state changes
        {
            const Choice c = choose(s, host);
            if (c.state != active_state) {
                // ==== camera ==== the controller's End / Begin / Update order (DynamicHierarchicalController: the old state's End,
                // the new state's Begin, then every active behaviour's Update in the same frame)
                if (slow.active) { slow.active = false; sim_rates.push_back({1.f / 60.f, 0}); } // End 82BB20A8: 1/60, 0 ticks
                active_state = c.state;
                set_shot(c.shot, false, s);
                apply_graph_transition(c.in, c.out);
                if (slow_settings && slow_motion_state(active_state)) { // Begin 82BB1DD8 (nothing online: the host keeps 1/60 there)
                    slow.active = true; slow.latched = false; slow.time_in = 0.f; slow.before_air = 0.f;
                    sim_rates.push_back(slow_rate(0.f));
                }
            }
            if (slow.active) { // Update 82BB1EE0: the graph's delta time (I: the tick's 1/60) and PhysOut Air +184
                slow.time_in += dt;
                float progress = .1f; // 0x3DCCCCCD while no landing is predicted (ble: a NaN takes this path too)
                if (host.predicted_air_time > 0.f) {
                    if (!slow.latched) { slow.first_air = host.predicted_air_time; slow.latched = true; }
                    progress = slow.time_in / (slow.before_air + slow.first_air);
                } else if (!slow.latched) {
                    slow.before_air += dt;
                }
                sim_rates.push_back(slow_rate(progress));
            }
        }
        // CameraMan::update
        ++state.frames; if (state.frames > 30) state.flags |= 1;
        update_mirrors(dt, s);
        const bool reset = state.reset_requested();
        if ((state.options & 0x40) && collision) { // drop predictor (needs world queries)
            if (reset) drop.reset();
            const V velocity = DropPredictor::prediction_velocity(reset, s.transform.c[2], rig.velocity, S.drop_min_test);
            drop.update(s.transform.c[3], velocity, current.def.shot.use_drop_predictor && !reset, s.off_board, S.drop_total_time, S.drop_max_test, S.drop_max_depth, collision);
        }
        const bool look_enabled = (reset ? first_leaf().use_free_stick : current.def.shot.use_free_stick);
        rig.flags_517 = (rig.flags_517 & ~0x10u) | ((look_enabled ? 0u : 1u) << 4);
        { // ==== camera ==== FreeCamManager::Update 82E084A0 (82DFED4C..ED88): the look stick with OptionUseFreeCamStick, else zero,
          // so a released stick or a shot without the option eases the pitch back to 0 (FreeCamElevationSpeed 2 per second).
            const std::array<float, 2> look = look_enabled ? s.look : std::array<float, 2>{};
            camera_native::update_free_cam(free_cam, {S.free_cam_elevation_offset, S.free_cam_elevation_speed, S.free_cam_heading_offset, S.free_cam_heading_speed},
                                           look[0], look[1]);
        }
        if (reset) {
            make_instant(); rig.velocity = {0, 0, 0}; rig.acceleration = {0, 0, 0}; state.slowmo_frames = 0; shake[0] = ShakeEffect{}; shake[1] = ShakeEffect{};
            heading_multiplier = state.heading_mirror.position; orientation.framing_mirror = state.framing_mirror.position;
        } else { // ==== Party Play ==== the broken-bone slow motion's first frame kicks the one-shot shake x 20 (Skate 2 port's Skate 3
                 // camera manager.rs, TU3 Subject+688; research/PARTY_PLAY.md section 17)
            state.slowmo_frames = host.broken_bone_slowmo ? state.slowmo_frames + 1u : 0u;
            if (state.slowmo_frames == 1u) { const float impulse = S.shake_impulse_magnitude * 20.f; if (impulse > shake[0].impulse) shake[0].impulse = impulse; }
        }
        shots_update(dt, env(s));
        bind_anchor(s, reset);
        heading_multiplier = bind_shot(interpolated, s, is_transitioning());
        if (reset) rig.teleport();
        rig_update(dt, s);
        state.opacity = interpolated.opacity;
        state.field_of_view = lens_fov_degrees(interpolated.lens_length, state.aspect_ratio);
        { // frame composer
            const float fraction = framing_fraction(), mirror = orientation.framing_mirror;
            const V fallback = rig.anchor_t.position, camera = rig.positioner.position;
            const auto to_q = compose_single(current.def.shot, fallback, camera, mirror, s);
            const auto from_q = compose_single(previous, fallback, camera, mirror, s);
            orientation.target = slerp(from_q, to_q, fraction);
            composer.roll = dt > 0.f ? std::fma((current.def.shot.framing[0] - composer.roll) * S.roll_response, dt, composer.roll) : current.def.shot.framing[0];
        }
        orientation_update(dt, s);
        frame.basis = orientation.basis; frame.position = rig.positioner.position; frame.fov_degrees = state.field_of_view;
        if (!shake_samples[0].empty()) { // finish_frame: shake rotates the frame and publishes its translation as next tick's rig offset
            const bool enabled = !s.wiping_out || (rig.positioner.flags & 0x80) || host.broken_bone_slowmo; // manager_output.rs: also in the slow motion
            const float speed = length(V{rig.velocity[0], 0.f, rig.velocity[2]});
            const float distance = length(sub(rig.anchor, rig.positioner.position));
            frame.basis = shake[0].update(dt, speed, distance, orientation.basis, enabled, shake_samples[0], S);
            rig.offset = shake[0].translation;
            if (!shake_samples[1].empty()) { // 82DFFE00..82DFFEC4: both run every tick, the flag picks the one that shows
                const bool hit = host.killed_it_shake;
                const Basis hit_basis = shake[1].update(dt, hit ? speed * 50.f : speed, distance, orientation.basis, hit, shake_samples[1], S);
                if (hit) { frame.basis = hit_basis; rig.offset = shake[1].translation; }
            }
        }
        instant_changes = reset || state.instant_frames > 0;
        if (reset) { state.options &= ~0x80u; state.flags |= 2; }
        else if (s.is_ground_camera(rig.height_mode)) state.flags &= ~2u;
        if (state.instant_frames > 0) --state.instant_frames;
    }
};

CameraRig::CameraRig(CameraProfile profile) : impl_(std::make_unique<Impl>(std::move(profile))) {}
CameraRig::~CameraRig() = default;
void CameraRig::set_collision(CameraCollisionFn fn) { impl_->collision = std::move(fn); }
void CameraRig::set_slow_motion(const CameraSlowMotionSettings& settings) { impl_->slow_settings = settings; }
std::vector<CameraSimRate> CameraRig::take_sim_rates() { return std::exchange(impl_->sim_rates, {}); }
void CameraRig::set_positioner_collision(CameraCollisionFn fn) { impl_->positioner_collision = std::move(fn); }
void CameraRig::set_shake_samples(int index, const std::vector<std::array<float, 8>>& rows) { if (index == 0 || index == 1) impl_->shake_samples[index] = ShakeSamples::from_rows(rows); }
bool CameraRig::load_shake_file(int index, const std::filesystem::path& path) {
    skate3::io::ifstream in(path);
    std::size_t count = 0;
    if (!in || !(in >> count) || count == 0) return false;
    std::vector<std::array<float, 8>> rows(count);
    for (auto& row : rows) for (float& v : row) if (!(in >> v)) return false;
    set_shake_samples(index, rows);
    return true;
}
float CameraRig::shake_impulse() const { return impl_->shake[0].impulse; }
float CameraRig::avoidance_weight() const { return impl_->rig.heading_weight; }
CameraRig::CameraRig(CameraRig&&) noexcept = default;
CameraRig CameraRig::another() const {
    CameraRig out(impl_->profile);
    out.impl_->collision = impl_->collision;
    out.impl_->positioner_collision = impl_->positioner_collision;
    out.impl_->slow_settings = impl_->slow_settings;
    for (int k : {0, 1}) out.impl_->shake_samples[k] = impl_->shake_samples[k];
    return out;
}
std::string CameraRig::shot() const { return impl_->current.def.name; }
void CameraRig::update(const CameraSubject& subject, float dt) {
    Impl& m = *impl_;
    CameraSubject host = subject;
    if (m.state.frames == 0) host.reset = true; // the first published subject resets the camera
    m.update(host, dt);
    state_name_ = m.active_state;
    const Impl::Orientation& o = m.orientation;
    view_.position = m.frame.position;
    view_.yaw = o.yaw.position; view_.pitch = -o.pitch.position; view_.roll = o.roll * o.framing_mirror;
    view_.fov_y = m.frame.fov_degrees * kDeg;
    basis_ = {m.frame.basis.c[0], m.frame.basis.c[1], m.frame.basis.c[2]}; fov_degrees_ = m.frame.fov_degrees;
}
std::string CameraRig::describe() const {
    char b[640];
    const Impl& m = *impl_;
    std::snprintf(b, sizeof b, "CAMERA %s state=%s dist=%.3f elev=%.1f head=%.1f pos=(%.3f %.3f %.3f) yaw=%.2f pitch=%.2f roll=%.2f fov=%.1f blend=%.3f anchor=(%.2f %.2f %.2f) refh=%.2f ctime=%.2f apex=%.3f ratio=%.3f land=%.3f launch_inc=%.1f mode=%u"
                  " look=(%.3f %.3f) orbit_delta=%.5f heading6=%.2f freecam_pitch=%.3f elev_offset=%.3f",
                  m.current.def.name.c_str(), state_name_.c_str(), m.rig.positioner.distance, m.rig.elevation.position * kRad, m.rig.heading.position * kRad, view_.position[0], view_.position[1], view_.position[2],
                  view_.yaw * kRad, view_.pitch * kRad, view_.roll * kRad, m.frame.fov_degrees, m.current.def.blend_value, m.rig.anchor_t.position[0], m.rig.anchor_t.position[1], m.rig.anchor_t.position[2], m.rig.reference_height, m.state.centred_time, m.state.apex_height, m.state.apex_height_ratio, m.state.landing_height_delta, m.state.launch_incline * kRad, m.rig.height_mode,
                  m.last_look[0], m.last_look[1], m.native_compass.orbit_delta, m.native_compass.headings[6] * kRad, m.free_cam.pitch_4 * kRad, m.rig.elevation_offset * kRad);
    return b;
}
} // namespace skate3::research
