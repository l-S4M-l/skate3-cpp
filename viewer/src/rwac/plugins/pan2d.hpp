// `rw::audio::core::Pan2D1` and `Pan2DKernel`/`Pan2DKernelBase`: pans 1, 2, 4 or 5 emitters
// over 2, 4 or 5 speakers (plus LFE) from an angle, distance, size and twist.
//
// Speakers sit at the front angle (FL), 0 (C), minus the front angle (FR), the rear angle (SL)
// and minus the rear angle (SR). An emitter's level per speaker is an interior term (distance to
// each speaker, weighted front/rear by the emitter's x) plus a perimeter term (the emitter's
// direction projected on the two speakers of its sector), normalised to unit power.
// C++ port of skate2-audio `rwac/plugins/pan2d.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license
// retained in docs/licenses/skate-audio-reference-GPL-3.0.txt)
#pragma once

#include "../kernels.hpp"
#include "../mixer.hpp"
#include "../plugin_descs.hpp"
#include "../rwac_base.hpp"
#include "../rwac_math.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace skate3::viewer::audio::rwac {

// The module-private items of pan2d.rs, and its public `DEFAULT_CONSTRUCTOR`.
namespace pan2d {

// `0x3c8efa35`.
inline constexpr float DEG_TO_RAD = 0.017453292f;
inline constexpr float TWO_PI = 6.2831855f;
inline constexpr float HALF_PI = 1.5707964f;
inline constexpr float PI = std::numbers::pi_v<float>;
static_assert(std::bit_cast<std::uint32_t>(DEG_TO_RAD) == 0x3C8EFA35u);
static_assert(std::bit_cast<std::uint32_t>(TWO_PI) == 0x40C90FDBu);
static_assert(std::bit_cast<std::uint32_t>(HALF_PI) == 0x3FC90FDBu);
static_assert(std::bit_cast<std::uint32_t>(PI) == 0x40490FDBu);

inline float cos(float x) { return static_cast<float>(std::cos(static_cast<double>(x))); }

inline float sin(float x) { return static_cast<float>(std::sin(static_cast<double>(x))); }

struct Speaker {
    float x{};
    float y{};
};

struct Emitter {
    float x{};
    float y{};
    // Squared distance, clamped to 1.0.
    float dist{};
    float angle{};
};

struct Kernel {
    std::array<Speaker, 5> speakers{};
    std::int32_t num_speakers{};
    float front_angle{};
    float rear_angle{};
    float front_projection{};
    std::array<std::array<float, 2>, 2> front_xform{};
    std::array<std::array<float, 2>, 2> right_xform{};
    std::array<std::array<float, 2>, 2> rear_xform{};
    std::array<std::array<float, 2>, 2> left_xform{};
    std::int32_t num_emitters{};
    std::array<Emitter, 5> emitters{};

    // `Pan2DKernelBase::SpeakerConfig` 0x82be6f40.
    void speaker_config(std::int32_t speaker_count, float front_degrees, float rear_degrees) {
        front_angle = front_degrees * DEG_TO_RAD;
        rear_angle = rear_degrees * DEG_TO_RAD;
        num_speakers = speaker_count;
        front_projection = cos(front_angle) * 2.f;
        const float front = front_angle;
        const float rear = rear_angle;
        speakers[0] = Speaker{cos(front), sin(front)};
        speakers[2] = Speaker{cos(-front), sin(-front)};
        speakers[3] = Speaker{cos(rear), sin(rear)};
        speakers[4] = Speaker{cos(-rear), sin(-rear)};
        speakers[1] = Speaker{1.f, 0.f};
        const Speaker s0 = speakers[0], s2 = speakers[2], s3 = speakers[3], s4 = speakers[4];

        float inv = 1.f / fmadd(s0.x, s2.y, -(s0.y * s2.x));
        front_xform = {{{inv * s0.x, -(inv * s0.y)}, {-(inv * s2.x), inv * s2.y}}};

        inv = 1.f / fmadd(s3.x, s0.y, -(s3.y * s0.x));
        left_xform = {{{inv * s3.x, -(inv * s3.y)}, {-(inv * s0.x), inv * s0.y}}};

        inv = 1.f / fmadd(s4.x, s3.y, -(s4.y * s3.x));
        rear_xform = {{{inv * s4.x, -(inv * s4.y)}, {-(inv * s3.x), inv * s3.y}}};

        inv = 1.f / fmadd(s2.x, s4.y, -(s2.y * s4.x));
        right_xform = {{{inv * s2.x, -(inv * s2.y)}, {-(inv * s4.x), inv * s4.y}}};
    }

    // One emitter at `(cx + x, cy + y)`: squared distance, clamp to the unit circle, angle.
    static Emitter place(float x, float y) {
        Emitter e{x, y, fmadd(y, y, x * x), 0.f};
        if (e.dist > 1.f) {
            const float inv = 1.f / std::sqrt(e.dist);
            e.dist = 1.f;
            e.x = inv * x;
            e.y = inv * y;
        }
        e.angle = static_cast<float>(std::atan2(static_cast<double>(e.y), static_cast<double>(e.x)));
        return e;
    }

    static Emitter offset_emitter(float angle, float size, float x, float y) {
        const float c = cos(angle) * size;
        const float s = sin(angle) * size;
        return place(c + x, s + y);
    }

    // `Pan2DKernel::EmitterConfig` 0x82be1da0.
    void emitter_config(std::int32_t emitter_count, float front_degrees, float rear_degrees, float pan_angle, float pan_distance,
                        float pan_size, float pan_twist) {
        float a = pan_angle * -DEG_TO_RAD;
        const float twist = pan_twist * -DEG_TO_RAD;
        num_emitters = emitter_count;
        const float x = cos(a) * pan_distance;
        const float y = sin(a) * pan_distance;
        switch (emitter_count) {
        case 1: {
            Emitter e{x, y, fmadd(y, y, x * x), 0.f};
            if (e.dist > 1.f) {
                const float inv = 1.f / std::sqrt(e.dist);
                e.dist = 1.f;
                e.x = inv * x;
                e.y = inv * y;
            }
            if (pan_distance <= 0.f) a += PI;
            e.angle = a;
            emitters[0] = e;
            break;
        }
        case 2: {
            if (front_degrees != 90.f) {
                const float w = front_degrees * DEG_TO_RAD;
                emitters[0] = offset_emitter((w + a) + twist, pan_size, x, y);
                emitters[1] = offset_emitter((a + twist) - w, pan_size, x, y);
            } else {
                const float angle = (a + twist) + HALF_PI;
                const float c = cos(angle) * pan_size;
                const float s = sin(angle) * pan_size;
                emitters[0] = place(c + x, s + y);
                emitters[1] = place(x - c, y - s);
            }
            break;
        }
        case 4:
        case 5: {
            if (emitter_count == 5) emitters[1] = offset_emitter(a + twist, pan_size, x, y);
            const auto [i1, i2, i3] = emitter_count == 4 ? std::array<std::size_t, 3>{1, 2, 3} : std::array<std::size_t, 3>{2, 3, 4};
            const float w = front_degrees * DEG_TO_RAD;
            const float r = rear_degrees * DEG_TO_RAD;
            emitters[0] = offset_emitter((w + a) + twist, pan_size, x, y);
            emitters[i1] = offset_emitter((a + twist) - w, pan_size, x, y);
            emitters[i2] = offset_emitter((r + a) + twist, pan_size, x, y);
            emitters[i3] = offset_emitter((a + twist) - r, pan_size, x, y);
            break;
        }
        default:
            break;
        }
    }

    // `Pan2DKernelBase::ComputeInteriorTerm` 0x82be19a8 (writes all five levels).
    void interior_term(const Emitter& e, float center_level, std::array<float, 5>& out) const {
        const Speaker s0 = speakers[0], s1 = speakers[1], s2 = speakers[2], s3 = speakers[3], s4 = speakers[4];
        const float dx0 = s0.x - e.x;
        const float dx2 = s2.x - e.x;
        const float dx3 = s3.x - e.x;
        const float dx4 = s4.x - e.x;
        const float dy0 = s0.y - e.y;
        const float dy2 = s2.y - e.y;
        const float dy3 = s3.y - e.y;
        const float dy4 = s4.y - e.y;
        float front = (e.x + 1.f) * 0.5f;
        const float r0 = std::sqrt(fmadd(dy0, dy0, dx0 * dx0));
        const float r2 = std::sqrt(fmadd(dy2, dy2, dx2 * dx2));
        const float r3 = std::sqrt(fmadd(dy3, dy3, dx3 * dx3));
        const float r4 = std::sqrt(fmadd(dy4, dy4, dx4 * dx4));
        const float g0 = fnmsub(r0, 0.5f, 1.f);
        const float g2 = fnmsub(r2, 0.5f, 1.f);
        const float g3 = fnmsub(r3, 0.5f, 1.f);
        const float g4 = fnmsub(r4, 0.5f, 1.f);
        constexpr float EPS = 0.0005f;
        if (std::fabs(front) < EPS) front = 0.f;
        float rear = 1.f - front;
        if (std::fabs(rear) < EPS) rear = 0.f;
        float l0, l1, l2;
        if (num_speakers == 5) {
            const float dx1 = s1.x - e.x;
            const float dy1 = s1.y - e.y;
            const float sum = fmadd(g2, g2, g0 * g0);
            const float r1 = std::sqrt(fmadd(dy1, dy1, dx1 * dx1));
            const float c = fnmsub(r1, 0.5f, 1.f) * center_level;
            const float k = std::sqrt(front / fmadd(c, c, sum));
            l0 = k * g0;
            l2 = k * g2;
            l1 = k * c;
        } else {
            const float k = std::sqrt(front / fmadd(g2, g2, g0 * g0));
            l0 = k * g0;
            l2 = k * g2;
            l1 = 0.f;
        }
        const float w = std::sqrt(fnmsub(e.dist, e.dist, 1.f));
        const float k2 = std::sqrt(rear / fmadd(g4, g4, g3 * g3));
        out[0] = w * l0;
        out[2] = w * l2;
        out[1] = w * l1;
        out[3] = (k2 * g3) * w;
        out[4] = (k2 * g4) * w;
    }

    // `Pan2DKernelBase::ComputePerimeterTerm` 0x82be1b50 (adds to the levels).
    void perimeter_term(const Emitter& e, float center_level, std::array<float, 5>& out) const {
        const float turns = (e.angle + front_angle) * 0.15915494f;
        const float floor = static_cast<float>(std::floor(static_cast<double>(turns)));
        const float wrapped = fmadd(turns - floor, TWO_PI, -front_angle);
        const float s = sin(wrapped);
        const float c = cos(wrapped);
        const auto project = [&](const std::array<std::array<float, 2>, 2>& m) {
            return std::pair<float, float>{fmadd(m[0][1], c, m[0][0] * s), fmadd(m[1][1], c, m[1][0] * s)};
        };
        if (wrapped < front_angle) {
            auto [p0, p1] = project(front_xform);
            float center = 0.f;
            if (num_speakers == 5) {
                const float m = (p0 >= p1 ? p1 : p0) * center_level;
                p0 -= m;
                p1 -= m;
                center = front_projection * m;
            }
            const float n = std::sqrt(fmadd(p0, p0, fmadd(center, center, p1 * p1)));
            const float k = e.dist / n;
            out[2] = fmadd(k, p0, out[2]);
            out[0] = fmadd(k, p1, out[0]);
            out[1] = fmadd(k, center, out[1]);
        } else if (wrapped < rear_angle) {
            const auto [q0, q1] = project(left_xform);
            const float k = e.dist / std::sqrt(fmadd(q1, q1, q0 * q0));
            out[0] = fmadd(q0, k, out[0]);
            out[3] = fmadd(q1, k, out[3]);
        } else if (wrapped < TWO_PI - rear_angle) {
            const auto [q0, q1] = project(rear_xform);
            const float k = e.dist / std::sqrt(fmadd(q1, q1, q0 * q0));
            out[3] = fmadd(q0, k, out[3]);
            out[4] = fmadd(q1, k, out[4]);
        } else {
            const auto [q0, q1] = project(right_xform);
            const float k = e.dist / std::sqrt(fmadd(q1, q1, q0 * q0));
            out[4] = fmadd(q0, k, out[4]);
            out[2] = fmadd(q1, k, out[2]);
        }
    }

    // `Pan2DKernel::ComputeLevels` 0x82be72e8 / `ComputeLevels5` 0x82be7170.
    void compute_levels(float main_level, float center_level, float normalization, std::array<std::array<float, 5>, 5>& levels) const {
        const auto count = std::min<std::size_t>(static_cast<std::size_t>(std::max(num_emitters, 0)), emitters.size());
        if (num_speakers == 2) {
            for (std::size_t i = 0; i < count; ++i) {
                const Emitter& e = emitters[i];
                auto& out = levels[i];
                const float left = (e.y + 1.f) * 0.5f;
                const float right = 1.f - left;
                const float g = ((1.f / std::sqrt(fmadd(right, right, left * left))) * main_level) * normalization;
                out[0] = g * left;
                out[1] = right * g;
            }
        } else {
            for (std::size_t i = 0; i < count; ++i) {
                const Emitter& e = emitters[i];
                auto& out = levels[i];
                interior_term(e, center_level, out);
                perimeter_term(e, center_level, out);
                const float power =
                    fmadd(out[4], out[4], fmadd(out[3], out[3], fmadd(out[2], out[2], fmadd(out[0], out[0], out[1] * out[1]))));
                const float g = ((1.f / std::sqrt(power)) * main_level) * normalization;
                for (auto& level : out) level *= g;
            }
        }
    }
};

// `mDefaultConstructorFrontAngle`, `mDefaultConstructorRearAngle`, `mDefaultConstructorNormMode`.
inline constexpr std::array<float, 3> DEFAULT_CONSTRUCTOR{45.f, 135.f, 2.f};

} // namespace pan2d

class Pan2D1 : public PlugIn {
    pan2d::Kernel kernel{};
    // angle, distance, size, twist, centre, main, LFE, source front angle, source rear angle.
    std::array<float, 9> previous{};
    float normalization{};
    std::size_t num_emitters{};
    std::size_t num_speakers{};
    std::array<std::array<float, 5>, 5> level{};
    float lfe_level{};

public:
    // `Pan2D1::CreateInstance` 0x82bf7ba8. `constructor` is (front angle, rear angle, norm mode).
    Pan2D1(std::uint8_t input_channels, std::uint8_t output_channels, std::optional<std::array<float, 3>> constructor)
        : PlugIn(descs::PAN2D1, input_channels, output_channels) {
        num_emitters = input_channels == 6 ? 5 : static_cast<std::size_t>(input_channels);
        num_speakers = output_channels == 6 ? 5 : static_cast<std::size_t>(output_channels);
        const auto [front_value, rear, norm_mode] = constructor.value_or(pan2d::DEFAULT_CONSTRUCTOR);
        float front = front_value;
        if (num_speakers == 2) front = 90.f;
        if (norm_mode == 0.f) {
            normalization = 1.f;
        } else if (norm_mode == 1.f) {
            normalization = 1.f / static_cast<float>(num_emitters);
        } else if (norm_mode == 2.f) {
            normalization = 1.f / std::sqrt(static_cast<float>(num_emitters));
        } else {
            normalization = 0.f;
        }
        base.attributes[7] = static_cast<double>(front);
        base.attributes[8] = static_cast<double>(rear);
        previous = {base.attr(0), base.attr(1), base.attr(2), base.attr(3), base.attr(4), base.attr(5), base.attr(6), front, rear};
        lfe_level = base.attr(6);
        kernel.speaker_config(static_cast<std::int32_t>(num_speakers), front, rear);
    }

private:
    std::array<std::size_t, 5> speaker_map() const {
        if (num_speakers == 4) return {0, 2, 3, 4, 4};
        return {0, 1, 2, 3, 4};
    }

    std::vector<std::vector<float>> sources(Services& services) const {
        std::vector<std::vector<float>> copies;
        for (std::size_t e = 0; e < std::max<std::size_t>(num_emitters, 1); ++e) {
            const std::span<const float> current = services.mixer.current(e);
            copies.emplace_back(current.begin(), current.end());
        }
        return copies;
    }

    // `Pan2D1::PanOutput` 0x82bedfd8.
    void pan_output(Services& services) const {
        const auto map = speaker_map();
        const auto source = sources(services);
        for (std::size_t k = 0; k < num_speakers; ++k) {
            const std::span<float> dst = services.mixer.scratch(k);
            kernels::copy_with_gain(dst, source[0], level[0][map[k]]);
            for (std::size_t e = 1; e < num_emitters; ++e) kernels::mix_with_gain(dst, source[e], level[e][map[k]]);
        }
        if (base.output_channels == 6) {
            if (base.input_channels == 6) {
                const std::span<const float> current = services.mixer.current(5);
                const std::vector<float> lfe(current.begin(), current.end());
                kernels::copy_with_gain(services.mixer.scratch(5), lfe, lfe_level);
            } else {
                const std::span<float> dst = services.mixer.scratch(5);
                kernels::copy_with_gain(dst, source[0], lfe_level);
                for (std::size_t e = 1; e < std::min(num_emitters, source.size()); ++e) kernels::mix_with_gain(dst, source[e], lfe_level);
            }
        }
    }

    // `Pan2D1::RampPanOutput` 0x82bedcc8: levels ramp from `old` over 64 samples.
    void ramp_pan_output(Services& services, const std::array<std::array<float, 5>, 5>& old, float old_lfe) const {
        const auto map = speaker_map();
        const auto source = sources(services);
        const auto step = [](float new_value, float old_value) { return (new_value - old_value) * 0.015625f; };
        for (std::size_t k = 0; k < num_speakers; ++k) {
            const std::span<float> dst = services.mixer.scratch(k);
            const std::size_t index = map[k];
            kernels::copy_with_gain_ramp(dst, source[0], old[0][index], step(level[0][index], old[0][index]));
            for (std::size_t e = 1; e < num_emitters; ++e)
                kernels::mix_with_gain_ramp(dst, source[e], old[e][index], step(level[e][index], old[e][index]));
        }
        if (base.output_channels == 6) {
            const float inc = step(lfe_level, old_lfe);
            if (base.input_channels == 6) {
                const std::span<const float> current = services.mixer.current(5);
                const std::vector<float> lfe(current.begin(), current.end());
                kernels::copy_with_gain_ramp(services.mixer.scratch(5), lfe, old_lfe, inc);
            } else {
                const std::span<float> dst = services.mixer.scratch(5);
                kernels::copy_with_gain_ramp(dst, source[0], old_lfe, inc);
                for (std::size_t e = 1; e < std::min(num_emitters, source.size()); ++e)
                    kernels::mix_with_gain_ramp(dst, source[e], old_lfe, inc);
            }
        }
    }

    void configure(const std::array<float, 9>& p) {
        kernel.emitter_config(static_cast<std::int32_t>(num_emitters), p[7], p[8], p[0], p[1], p[2], p[3]);
        auto levels = level;
        kernel.compute_levels(p[5], p[4], normalization, levels);
        level = levels;
    }

public:
    // `Pan2D1::Process` 0x82bee200.
    BufferStatus process(VoiceCore& /*voice*/, Services& services, bool discontinuity) override {
        std::array<float, 9> p{};
        for (std::size_t i = 0; i < p.size(); ++i) p[i] = base.attr(i);
        bool unchanged = true;
        for (std::size_t i = 0; i < p.size(); ++i) {
            if (!(p[i] == previous[i])) {
                unchanged = false;
                break;
            }
        }
        if (unchanged) {
            if (discontinuity) configure(p);
            pan_output(services);
        } else {
            lfe_level = p[6];
            const auto old = level;
            configure(p);
            if (discontinuity) {
                pan_output(services);
            } else {
                ramp_pan_output(services, old, previous[6]);
            }
            previous = p;
        }
        services.mixer.swap();
        return BufferStatus::Available;
    }
};

} // namespace skate3::viewer::audio::rwac
