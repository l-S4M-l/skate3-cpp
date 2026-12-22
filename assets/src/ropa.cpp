// SPDX-License-Identifier: GPL-3.0-only
// ==== cloth / hair ==== TU3's ROPA cloth (skate3/assets/ropa.hpp; research/CLOTH_HAIR.md). Addresses are TU3 (sk83_tu3.xex).
#include "skate3/assets/ropa.hpp"
#include "skate3/assets/big_archive.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/create_skater.hpp"
#include "skate3/io/long_path.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <unordered_map>

namespace skate3::assets::ropa {
namespace {

[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("ROPA: " + what); }

// The r2b is little-endian (the Maya exporter's byte order); every TU3 loader byte-swaps what it reads.
struct Le {
    std::span<const std::uint8_t> d;
    void need(std::uint64_t at, std::uint64_t n) const { if (at > d.size() || n > d.size() - at) fail("truncated r2b"); }
    std::uint32_t u32(std::uint64_t at) const {
        need(at, 4);
        return std::uint32_t{d[at]} | std::uint32_t{d[at + 1]} << 8 | std::uint32_t{d[at + 2]} << 16 | std::uint32_t{d[at + 3]} << 24;
    }
    float f32(std::uint64_t at) const { return std::bit_cast<float>(u32(at)); }
};

bool holds(const Octet& o, std::int32_t p) {
    for (unsigned l = 0; l < 8; ++l) if (o.a[l] == p || o.b[l] == p) return true;
    return false;
}
int free_lane(const Octet& o) {
    for (unsigned l = 0; l < 8; ++l) if (o.a[l] < 0) return static_cast<int>(l);
    return -1;
}

// LoadDistanceConstraints 0x82819928 (RECOVERED from its listing, 0x82819DBC..0x8281A22C): a particle pair goes into the first
// octet not yet full (k, from the last record's) when the octet under test holds neither particle; else it is swapped into the
// latest octet below k that holds neither (at a lane that rotates through 0..7 over the whole load) and the pair it displaces is
// tried next; after k + 1 tries k becomes the last octet; when no octet below k can take it, the first octet after k that can.
// That forward search has no bound: TU3 allocates round_up(96 n, 128) + 256 bytes (AllocVectorPtr<ConstraintOctet> 0x8281DAB8)
// but initialises only the n octets, and four retail r2b (0xbbac3a237620e541, 0xd50557b717170db6, 0xf2eb1cff509c4154,
// 0xf10235a3fe4c6ea0) reach it carrying an empty lane (a swap into a free lane below the last octet, after k became the last
// octet), so TU3 walks off its octets looking for room for nothing. HOST: that search stops (no constraint is lost either way);
// a real pair sent past the n octets would land in the slack, read here as empty octets.
struct Packer {
    std::vector<Octet>& octets;
    int count = 0; // the n octets TU3 initialises (octets holds the slack after them)
    int first_open = 0, lane_rotor = 0, max_used = 0, past_end = 0, empty_carried = 0;
    void add(std::int16_t a, std::int16_t b, float lo, float hi) {
        const int last = count - 1;
        int k = first_open;
        while (k < last && free_lane(octets[static_cast<std::size_t>(k)]) < 0) ++k;
        int lane = lane_rotor, cur = k, counter = k;
        const int save = k;
        for (bool done = false; !done;) {
            const auto& at = octets[static_cast<std::size_t>(cur)];
            if (!holds(at, a) && !holds(at, b) && free_lane(octets[static_cast<std::size_t>(k)]) >= 0) {
                done = true;
            } else {
                int j = k - 1;
                while (j >= 0 && (holds(octets[static_cast<std::size_t>(j)], a) || holds(octets[static_cast<std::size_t>(j)], b))) --j;
                if (j < 0) {
                    if (a < 0 && b < 0) { // the pair carried is an empty lane (a swap below the last octet took a free lane)
                        // TU3 scans on past its octets for a lane free of -1 (heap memory: undefined). Nothing is left to place.
                        ++empty_carried;
                        lane_rotor = lane;
                        first_open = save;
                        return;
                    }
                    for (cur = k + 1;; ++cur) {
                        if (cur >= static_cast<int>(octets.size())) fail("distance constraints run past TU3's allocation slack");
                        const auto& o = octets[static_cast<std::size_t>(cur)];
                        if (!holds(o, a) && !holds(o, b) && free_lane(o) >= 0) break;
                    }
                    done = true;
                } else {
                    auto& o = octets[static_cast<std::size_t>(j)];
                    const auto l = static_cast<std::size_t>(lane);
                    std::swap(o.a[l], a);
                    std::swap(o.b[l], b);
                    std::swap(o.lo[l], lo);
                    std::swap(o.hi[l], hi);
                    lane = (lane + 1) & 7;
                    cur = k;
                }
            }
            if (--counter < 0) k = last;
        }
        lane_rotor = lane;
        first_open = save;
        auto& o = octets[static_cast<std::size_t>(cur)];
        const int l = free_lane(o);
        if (l < 0) fail("distance octet full on placement");
        o.a[static_cast<std::size_t>(l)] = a, o.b[static_cast<std::size_t>(l)] = b;
        o.lo[static_cast<std::size_t>(l)] = lo, o.hi[static_cast<std::size_t>(l)] = hi;
        max_used = std::max(max_used, cur);
        if (cur >= count) ++past_end;
    }
};

using V4 = std::array<float, 4>;
float dot4(const V4& a, const V4& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]; }

} // namespace

// ------------------------------------------------------------------ data
std::string r2b_path(std::uint64_t key) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "0x%llx.r2b", static_cast<unsigned long long>(key));
    return std::string("data/ropa2/") + buf;
}

EffectData parse_r2b(std::span<const std::uint8_t> r2b, std::uint64_t key) {
    const Le le{r2b};
    // ParseLoadedFile 0x828189C0: the 16-byte tag (its byte 15 cleared) must read "ROPA2FILE_0.5".
    le.need(0, 16);
    char tag[16];
    std::memcpy(tag, r2b.data(), 16);
    tag[15] = 0;
    if (std::strcmp(tag, "ROPA2FILE_0.5") != 0) fail("not a ROPA2FILE_0.5");
    EffectData out;
    out.key = key;
    for (unsigned i = 0; i < 10; ++i) out.header[i] = le.u32(16 + 4ull * i); // LoadHeader: 0x28 bytes to Effect +864
    const auto& h = out.header;
    std::uint64_t at = 16 + 40 + 0x34; // ParseLoadedFile copies the 0x34-byte node block to its stack and drops it
    const auto skip = [&](std::uint64_t count, std::uint64_t size) { le.need(at, count * size); at += count * size; };
    skip(h[1], 116); // LoadPlaneVolumes 0x82819120: read and dropped
    skip(h[2], 88);  // LoadSphereVolumes 0x82819458: read and dropped
    const std::uint32_t n = h[0];
    if (n == 0 || n > 0x7FFF) fail("particle count " + std::to_string(n));
    le.need(at, std::uint64_t{n} * 88);
    out.rest.resize(n);
    out.rest_prev_w.resize(n);
    for (std::uint32_t i = 0; i < n; ++i, at += 88) { // LoadParticles 0x82818EF8
        const float mass = le.f32(at + 84);
        out.rest[i] = {le.f32(at), le.f32(at + 4), le.f32(at + 8), mass < 1.0e-5f ? 1.f : 1.f / mass};
        out.rest_prev_w[i] = le.u32(at + 80) == 1 ? -1.f : 1.f;
        for (unsigned c = 0; c < 4; ++c) if (!std::isfinite(out.rest[i][c])) fail("non-finite particle");
    }
    // LoadDrivers 0x82819568: (h9 + 7) / 8 octets, driver i -> particle i in both index arrays, ranges 0; the 240-byte records
    // themselves are byte-swapped into a stack buffer and dropped.
    const std::uint32_t drivers = h[9];
    if (drivers > n) fail("more drivers than particles");
    out.driver.resize((drivers + 7) / 8);
    for (std::uint32_t i = 0; i < drivers; ++i)
        out.driver[i >> 3].a[i & 7] = out.driver[i >> 3].b[i & 7] = static_cast<std::int16_t>(i);
    skip(drivers, 240);
    // LoadDistanceConstraints 0x82819928: {u32 ?, u32 a, u32 type, u32 b, f32 lo, f32 hi, ...} (48 bytes). type != 0: particle b's
    // driver tether range (a zero range fixes the particle: prev.w = -1); type 0: the pair (a, b) kept within [lo, hi].
    const std::uint32_t records = h[4];
    const std::uint32_t octets = (records + 7) / 8;
    const std::uint32_t slack = (((96u * octets + 127u) & ~127u) + 256u) / 96u - octets;
    out.distance.resize(std::max<std::uint32_t>(octets, 1) + slack);
    Packer packer{out.distance, static_cast<int>(std::max<std::uint32_t>(octets, 1))};
    le.need(at, std::uint64_t{records} * 48);
    for (std::uint32_t r = 0; r < records; ++r, at += 48) {
        const std::uint32_t a = le.u32(at + 4), type = le.u32(at + 8), b = le.u32(at + 12);
        const float lo = le.f32(at + 16), hi = le.f32(at + 20);
        if (!std::isfinite(lo) || !std::isfinite(hi)) fail("non-finite constraint range");
        if (type != 0) {
            if (b >= drivers) fail("driver range for driver " + std::to_string(b));
            auto& o = out.driver[b >> 3];
            o.lo[b & 7] = lo, o.hi[b & 7] = hi;
            if (hi == 0.f && lo == 0.f) out.rest_prev_w[static_cast<std::size_t>(o.a[b & 7])] = -1.f;
        } else {
            if (a >= n || b >= n) fail("distance constraint particle out of range");
            packer.add(static_cast<std::int16_t>(a), static_cast<std::int16_t>(b), lo, hi);
        }
    }
    out.distance.resize(static_cast<std::size_t>(packer.max_used) + 1); // set +4 = the highest octet used + 1
    out.pairs_past_allocation = static_cast<std::uint32_t>(packer.past_end);
    out.empty_lanes_past_allocation = static_cast<std::uint32_t>(packer.empty_carried);
    skip(h[6], 24);  // LoadPlaneConstraints 0x8281A278: read and dropped
    skip(h[5], 24);  // LoadSphereConstraints 0x8281A378: read and dropped
    skip(h[7], 76);  // LoadForces 0x8281A478: read and dropped (the file's gravity force too)
    skip(h[8], 120);
    return out;
}

// ------------------------------------------------------------------ tuning
float Curve8::evaluate(float v) const { // Sk8::PointGraphEval::Evaluate 0x82481E10 (n = 8)
    if (v < x[0]) return y[0];
    if (v >= x[7]) return y[7];
    for (std::size_t i = 1; i < 8; ++i) {
        if (v < x[i]) {
            const float dx = x[i] - x[i - 1];
            if (dx > 0.f) return (y[i] - y[i - 1]) / dx * (v - x[i - 1]) + y[i - 1]; // fmadds
            return y[i];
        }
    }
    return y[0];
}

Tuning load_tuning(const AttribDatabase& db) {
    const auto* ropa = db.find_collection(attrib_hash64("animation"), 0xCBD8223581DBAD33ull);
    if (!ropa) fail("db.big has no animation collection 'ropa' (0xCBD8223581DBAD33)");
    const auto value = [&](std::uint64_t field, std::size_t size) {
        const auto r = db.resolve_field(*ropa, field);
        if (!r || !r->value || r->value->raw.size() < size) fail("animation/ropa: field " + attrib_hex_name(field) + " missing");
        return r->value->raw;
    };
    const auto be_float = [](std::span<const std::uint8_t> b, std::size_t at) {
        return std::bit_cast<float>(std::uint32_t{b[at]} << 24 | std::uint32_t{b[at + 1]} << 16 | std::uint32_t{b[at + 2]} << 8 | b[at + 3]);
    };
    const auto curve = [&](std::uint64_t field) { // Sk8::PointNegGraphData8: 16-byte head, x[8], y[8]
        const auto raw = value(field, 80);
        Curve8 c;
        for (std::size_t i = 0; i < 8; ++i) c.x[i] = be_float(raw, 16 + 4 * i), c.y[i] = be_float(raw, 48 + 4 * i);
        return c;
    };
    const auto flag = [&](std::uint64_t field) { return value(field, 1)[0] != 0; };
    const auto number = [&](std::uint64_t field) { return be_float(value(field, 4), 0); };
    Tuning t;
    t.frequency = curve(0x6A2709ED5063AB39ull); // layout +16
    t.wave = curve(0x0A3B2EE493FE9C21ull);      // +96
    t.amplitude = curve(0x87DA9498F88CBDE0ull); // +176
    t.axis = {flag(0xB6D35F12FEC8984Aull), flag(0x5097AF14045764C0ull), flag(0xE54A3DD80D673D46ull)}; // +322, +321, +320
    t.fixed_frequency = flag(0x2B2ED5CA1C21E528ull); // +323
    t.fixed_wave = flag(0x5A3F7C021FA0FEBBull);      // +324
    t.fixed_amplitude = flag(0x9DA21350E4748C53ull); // +325
    t.frequency_fixed = {number(0xB81E6D35A7EA3218ull), number(0xDC43643062B754D3ull), number(0x5C0C9C42432E8436ull)}; // 384, 380, 376
    t.wave_fixed = {number(0xE001F01F3D4407F5ull), number(0x28517BF2B4E09667ull), number(0xE89D3AAAC26C6692ull)};      // 396, 392, 388
    t.amplitude_fixed = {number(0x048D1BCB54E0B1CEull), number(0x4E2ABF4BFAAF14F8ull), number(0x0421308BAA2EC185ull)}; // 408, 404, 400
    return t;
}

// ------------------------------------------------------------------ simulation
Effect::Effect(std::shared_ptr<const EffectData> data) : data_(std::move(data)) {
    if (!data_) fail("no effect data");
    particles_.resize(data_->particles());
    for (std::size_t i = 0; i < particles_.size(); ++i) {
        particles_[i].pos = data_->rest[i];
        particles_[i].prev = {data_->rest[i][0], data_->rest[i][1], data_->rest[i][2], data_->rest_prev_w[i]};
    }
    dt_history_.fill(std::bit_cast<float>(0x3C888889u)); // ROPA::Effect::Effect 0x82817428: 30 x 1/60
}

void Effect::snap_to(std::span<const Driver> drivers) {
    reset_ = true; // +0x8C
    const std::size_t n = std::min(particles_.size(), drivers.size());
    for (std::size_t i = 0; i < n; ++i)
        for (unsigned c = 0; c < 3; ++c) particles_[i].pos[c] = particles_[i].prev[c] = drivers[i].pos[c];
}

bool Effect::update(float dt, std::span<const Driver> drivers, float speed, float stiffness_input, const Tuning& tuning, Clock& clock) {
    // PreClothUpdate 0x82782AE8: Effect +436 = 1 - x / 8 for SkaterPresEntity+0x3FC = x > 0, else 1; +440 stays 1 (constructor).
    stiffness_ = 1.f * (stiffness_input <= 0.f ? 1.f : -(stiffness_input * 0.125f - 1.f));
    if (dt < 0.00001f) return false; // Update 0x82817DC0
    // 0x82817930, every update: +144 3, +148 0.01, +152 1 (the averaged step), +156 2 (gravity), +160 0.3075, +164 0.057 (compression),
    // +168 0.375, +172 1.5, +176 1 (distance iterations), +180 1; the three wind vectors from the speed curves.
    compression_ = 0.057f;
    vertical_scale_ = 0.375f;
    normal_scale_ = 1.5f;
    for (unsigned c = 0; c < 3; ++c) {
        frequency_[c] = tuning.fixed_frequency ? tuning.frequency_fixed[c] : tuning.frequency.evaluate(speed);
        amplitude_[c] = tuning.fixed_amplitude ? tuning.amplitude_fixed[c] : tuning.amplitude.evaluate(speed);
        wave_[c] = tuning.fixed_wave ? tuning.wave_fixed[c] : tuning.wave.evaluate(speed);
    }
    axis_ = tuning.axis;
    gravity_[1] = -2.f; // Update: +256 .y = -[+156]
    // DoUpdate 0x82817F60, the +152 != 0 path: this frame's step into the 30-slot history, one integration with their mean.
    dt_history_[dt_index_] = dt;
    if (++dt_index_ == 30) dt_index_ = 0;
    float s0 = 0.f, s1 = 0.f, s2 = 0.f;
    for (std::size_t i = 0; i < 30; i += 3) s0 = dt_history_[i] + s0, s1 = dt_history_[i + 1] + s1, s2 = dt_history_[i + 2] + s2;
    const float mean = ((s1 + s2) + s0) * std::bit_cast<float>(0x3D088889u); // * 1/30 (0x8232BA4C)
    if (reset_) previous_dt_ = mean, reset_ = false;
    integrate(mean, clock);
    previous_dt_ = mean;
    solve(drivers);
    return true;
}

// TCVIntegrate_Vectorized 0x828180F8 (RECOVERED from its VMX128 listing; HOST float policy: the vrefp + Newton reciprocal and
// XMVectorSin are computed with IEEE division and std::sin).
void Effect::integrate(float dt, Clock& clock) {
    const float ratio = dt * (1.f / previous_dt_);
    const float dt2 = dt * dt;
    const V4 g{gravity_[0] * dt2, gravity_[1] * dt2, gravity_[2] * dt2, gravity_[3] * dt2};
    float t = clock.time + dt;
    clock.time = t;
    if (t > std::bit_cast<float>(0x40533334u)) clock.time = t - std::bit_cast<float>(0x4048F5C3u); // > 3.3: - 3.14
    t = clock.time;
    const std::array<float, 3> ft{frequency_[0] * t, frequency_[1] * t, frequency_[2] * t};
    for (auto& p : particles_) {
        if (!(p.prev[3] > 0.f)) continue; // fixed particles (and unmapped ones: none, SkaterCloth requires every particle mapped)
        V4 n;
        for (unsigned c = 0; c < 3; ++c) n[c] = (p.pos[c] - p.prev[c]) * ratio + (p.pos[c] + g[c]);
        for (unsigned c = 0; c < 3; ++c) p.prev[c] = p.pos[c];
        float x = n[0], y = n[1], z = n[2];
        // the sine terms, each from the other axis' integrated value: z by y (Effect +241), y by x (+242), x by z (+240)
        const float sz = axis_[1] ? std::sin(wave_[1] * (n[1] - 1.f) + ft[1]) : 0.f;
        z = sz * amplitude_[2] + n[2];
        const float sy = axis_[2] ? std::sin(wave_[0] * n[0] + ft[0]) : 0.f;
        y = sy * amplitude_[1] + n[1];
        const float sx = axis_[0] ? std::sin(wave_[2] * n[2] + ft[2]) : 0.f;
        x = sx * amplitude_[0] + n[0];
        p.pos[0] = x, p.pos[1] = y, p.pos[2] = z;
    }
}

// SolveConstraints 0x828188E0: the ident-1 sets (distance), then the ident-2 sets (drivers), each solved once (Solve 0x82817200
// mode 1: the _vector solvers; the lanes of an octet never share a particle, so lane order is the vector solver's).
void Effect::solve(std::span<const Driver> drivers) {
    auto& p = particles_;
    // ParticleDistanceSolve_vector 0x8281AE28 (semantics of _scalar 0x8281AAA0), +176 = 1 iteration.
    for (const auto& o : data_->distance) {
        for (unsigned l = 0; l < 8; ++l) {
            if (o.a[l] < 0 || o.b[l] < 0) continue;
            auto& pa = p[static_cast<std::size_t>(o.a[l])];
            auto& pb = p[static_cast<std::size_t>(o.b[l])];
            const V4 d{pa.pos[0] - pb.pos[0], pa.pos[1] - pb.pos[1], pa.pos[2] - pb.pos[2], 0.f};
            const float dist = std::sqrt(dot4(d, d));
            if (!(dist > 0.00001f)) continue;
            const float lo = o.lo[l] - compression_, hi = o.hi[l];
            const float wa = pa.pos[3], wb = pb.pos[3];
            const bool fixed_a = 0.f > pa.prev[3], fixed_b = 0.f > pb.prev[3];
            if (dist >= lo) {
                if (dist > hi) { // stretched: both move toward each other by their inverse-mass share
                    const float s = (dist - hi) / ((wa + wb) * dist);
                    const float mb = wb * s, ma = wa * s;
                    if (!fixed_b) for (unsigned c = 0; c < 3; ++c) pb.pos[c] = pb.pos[c] + d[c] * mb;
                    if (!fixed_a) for (unsigned c = 0; c < 3; ++c) pa.pos[c] = pa.pos[c] - d[c] * ma;
                }
            } else { // compressed past the range less the compression allowance
                const float s = (lo - dist) / ((wa + wb) * dist);
                const float mb = s * wb, ma = s * wa;
                if (!fixed_b) for (unsigned c = 0; c < 3; ++c) pb.pos[c] = pb.pos[c] - d[c] * mb;
                if (!fixed_a) for (unsigned c = 0; c < 3; ++c) pa.pos[c] = pa.pos[c] + d[c] * ma;
            }
        }
    }
    // DriverSolve_vector 0x8281B8E8 (RECOVERED from the _scalar listing 0x8281B490): a fixed particle sits on its driver; a free one
    // is pulled back inside the driver's ellipsoid (radius hi, or lo with the normal flipped when lo > 0; the world-y axis scaled by
    // 1 / 0.375 and the normal axis by 1 / 1.5), pushed out of the half-space behind the driver normal, then blended toward the
    // driver by the stiffness.
    const float inv_vs = 1.f / vertical_scale_, inv_ns = 1.f / normal_scale_;
    for (const auto& o : data_->driver) {
        for (unsigned l = 0; l < 8; ++l) {
            if (o.a[l] < 0 || o.b[l] < 0) continue;
            const auto di = static_cast<std::size_t>(o.b[l]);
            if (di >= drivers.size()) continue;
            auto& q = p[static_cast<std::size_t>(o.a[l])];
            const Driver& drv = drivers[di];
            if (!(q.prev[3] >= 0.f)) {
                for (unsigned c = 0; c < 3; ++c) q.pos[c] = q.prev[c] = drv.pos[c];
                continue;
            }
            float r = o.lo[l], sign = -1.f;
            if (r <= 0.f) sign = 1.f, r = o.hi[l];
            const V4 n{drv.normal[0] * sign, drv.normal[1] * sign, drv.normal[2] * sign, drv.normal[3] * sign};
            V4 delta{drv.pos[0] - q.pos[0], drv.pos[1] - q.pos[1], drv.pos[2] - q.pos[2], 0.f};
            delta[1] = inv_vs * delta[1];
            const float h = dot4(delta, n);
            V4 v;
            for (unsigned c = 0; c < 4; ++c) { const float nh = n[c] * h; v[c] = inv_ns * nh + (delta[c] - nh); }
            const float vv = dot4(v, v);
            const float length = vv == 0.f ? 0.f : std::sqrt(vv);
            if (length > r) {
                const float k = (length - r) / length;
                V4 corr;
                for (unsigned c = 0; c < 4; ++c) corr[c] = v[c] * k;
                const float hc = dot4(corr, n);
                for (unsigned c = 0; c < 4; ++c) { const float nh = n[c] * hc; corr[c] = nh * normal_scale_ + (corr[c] - nh); }
                corr[1] = corr[1] * vertical_scale_;
                for (unsigned c = 0; c < 4; ++c) q.pos[c] = q.pos[c] + corr[c];
            }
            const V4 back{drv.pos[0] - q.pos[0], drv.pos[1] - q.pos[1], drv.pos[2] - q.pos[2], 0.f};
            const float f = dot4(back, n);
            if (f > 0.f) for (unsigned c = 0; c < 4; ++c) q.pos[c] = n[c] * f + q.pos[c];
            for (unsigned c = 0; c < 4; ++c) q.pos[c] = (q.pos[c] - drv.pos[c]) * stiffness_ + drv.pos[c];
        }
    }
}

// ------------------------------------------------------------------ store
struct Store::Impl {
    std::filesystem::path miscload, db;
    std::mutex mutex;
    std::unique_ptr<BigArchive> big;
    bool big_tried = false, tuning_tried = false;
    std::unordered_map<std::uint64_t, std::shared_ptr<const EffectData>> effects;
    std::optional<Tuning> tuning;
};

Store& Store::process() {
    static Store store;
    return store;
}

Store::Store(std::filesystem::path miscload_big, std::filesystem::path db_big) : impl_(std::make_unique<Impl>()) {
    impl_->miscload = std::move(miscload_big);
    impl_->db = std::move(db_big);
}
Store::~Store() = default;

std::shared_ptr<const EffectData> Store::effect(std::uint64_t key) {
    std::lock_guard lock(impl_->mutex);
    if (const auto it = impl_->effects.find(key); it != impl_->effects.end()) return it->second;
    if (!impl_->big_tried) {
        impl_->big_tried = true;
        if (impl_->miscload.empty()) impl_->miscload = find_cas_game_file("big/miscload.big");
        try {
            if (!impl_->miscload.empty()) impl_->big = std::make_unique<BigArchive>(impl_->miscload);
        } catch (const std::exception& e) { std::cout << "ROPA: miscload.big unreadable: " << e.what() << '\n'; }
        if (!impl_->big) std::cout << "ROPA: no big/miscload.big; skaters keep rigid clothes and hair\n";
    }
    std::shared_ptr<const EffectData> out;
    if (impl_->big) {
        if (const BigEntry* e = impl_->big->find(r2b_path(key))) {
            try { out = std::make_shared<const EffectData>(parse_r2b(impl_->big->read(*e), key)); }
            catch (const std::exception& ex) { std::cout << "ROPA: " << r2b_path(key) << ": " << ex.what() << '\n'; }
        }
    }
    impl_->effects.emplace(key, out);
    return out;
}

const Tuning* Store::tuning() {
    std::lock_guard lock(impl_->mutex);
    if (!impl_->tuning_tried) {
        impl_->tuning_tried = true;
        if (impl_->db.empty()) impl_->db = find_cas_game_file("big/db.big");
        try {
            if (!impl_->db.empty()) impl_->tuning = load_tuning(load_cas_attrib_database(impl_->db));
        } catch (const std::exception& e) { std::cout << "ROPA: tuning unreadable: " << e.what() << '\n'; }
    }
    return impl_->tuning ? &*impl_->tuning : nullptr;
}

Clock& process_clock() {
    static Clock clock;
    return clock;
}

// ------------------------------------------------------------------ a skater's cloth
SkaterCloth::SkaterCloth(const SkaterModel& model, Store& store) : store_(&store), clock_(&process_clock()) {
    // InitCloth 0x82781DE0: parts in recipe order, a part counts when its r2b loaded (else it is passed over), at most 4 slots;
    // ClothInit 0x827829B8 fails (the slot is used, no effect) when a vertex names a particle past the count or a particle has no vertex.
    if (!store.tuning()) return;
    int slots = 0;
    for (std::size_t part = 0; part < model.cloth.size() && slots < 4; ++part) {
        const auto& c = model.cloth[part];
        auto data = store.effect(c.key);
        if (!data) continue;
        ++slots;
        if (c.particle.size() != c.vertex_count || c.normal.size() != c.vertex_count ||
            std::uint64_t{c.first_vertex} + c.vertex_count > model.vertices.size())
            continue;
        std::vector<std::uint32_t> vertex(data->particles(), ~0u);
        bool ok = true;
        for (std::uint32_t v = 0; v < c.vertex_count && ok; ++v) {
            if (c.particle[v] >= data->particles()) ok = false;
            else vertex[c.particle[v]] = c.first_vertex + v;
        }
        if (!ok || std::find(vertex.begin(), vertex.end(), ~0u) != vertex.end()) {
            std::cout << "ROPA: " << r2b_path(c.key) << " does not match its part's vertices; the part stays rigid\n";
            continue;
        }
        effects_.push_back({part, std::move(vertex), Effect(std::move(data)), {}});
    }
}

void SkaterCloth::apply(const SkaterModel& model, std::span<const std::array<float, 16>> joints, std::span<SkateVertex> skinned,
                        float dt, bool reset) {
    if (effects_.empty() || skinned.size() != model.vertices.size() || !model.skin) return;
    const Tuning* tuning = store_->tuning();
    if (!tuning) return;
    // TU3 runs ROPA once per presented frame, i.e. at the 360's 30 Hz presentation (INFERRED: the Replay Editor records the
    // presentation at 30 fps, the CAS stand clips are 30 fps), with that frame's step. The port presents far more often, and a
    // position solver run once per drawn frame gets stiffer and faster with the frame rate, so the elapsed time is gathered and
    // the effects step once per whole 1/30 s with all of it (several presentation frames' worth after a hitch, as one TU3 frame).
    if (!started_) reset = true;
    if (dt > 0.f) pending_ += dt;
    bool step = false;
    float step_dt = 0.f;
    if (!reset && pending_ >= kPresentationStep) {
        step_dt = std::floor(pending_ / kPresentationStep) * kPresentationStep;
        pending_ -= step_dt;
        step = true;
        if (step_dt >= 0.1f) reset = true; // 0x827825B0: the cloth carries on only while the step stays inside (-0.1, 0.1) s
    }
    if (reset) pending_ = 0.f;
    if (reset || step) ++steps_;
    const auto& skin = *model.skin;
    for (auto& b : effects_) {
        const auto& part = model.cloth[b.part];
        auto& effect = b.effect;
        // DoSkinMesh_vector 0x8280B828: the cloth vertex's driver = its skinned position and its skinned authored normal (no
        // renormalisation), both through the skater's world matrix: here the joints already map bind space to world.
        std::vector<Driver> current(effect.data().particles());
        for (std::size_t i = 0; i < current.size(); ++i) {
            const std::uint32_t v = b.vertex[i];
            const auto& sv = skinned[v];
            const auto& an = part.normal[v - part.first_vertex];
            Driver d;
            d.pos = {sv.position[0], sv.position[1], sv.position[2], 1.f};
            for (unsigned k = 0; k < 4; ++k) {
                const float w = skin.weights[v][k];
                if (w == 0.f) continue;
                const auto& m = joints[skin.joints[v][k]];
                for (unsigned r = 0; r < 3; ++r) d.normal[r] += w * (m[r] * an[0] + m[4 + r] * an[1] + m[8 + r] * an[2]);
            }
            current[i] = d;
        }
        // HOST (user 2026-12-13, with a picture of the hair and clothes drawn as long spikes: "when loading a demo it sometimes does this
        // with all physics items, seems to happen more when loading a demo from another map"): the body moved further since the last
        // step than it can in that time (a demo loaded elsewhere, a scrub, a teleport), so the particles start again where it is now.
        // Before, a reset snapped them to the last step's drivers, which a jump left at the old place, and the next steps pulled every
        // free particle from there.
        bool jumped = false;
        if (started_ && b.at_update.size() == current.size()) {
            const float reach = 2.f + 30.f * step_dt; // metres: no skater moves this far in the time being stepped
            for (std::size_t i = 0; i < current.size() && !jumped; ++i) {
                const float dx = current[i].pos[0] - b.at_update[i].pos[0], dy = current[i].pos[1] - b.at_update[i].pos[1],
                            dz = current[i].pos[2] - b.at_update[i].pos[2];
                jumped = !(dx * dx + dy * dy + dz * dz <= reach * reach);
            }
        }
        if (reset || jumped) {
            // 0x82782DE8: the particles take the drivers the skinning job left last frame (the job for this frame runs after; the
            // first time, InitCloth's synchronous skin), the effect's reset flag is set and the step is 1/60.
            effect.snap_to(started_ && !jumped && b.at_update.size() == current.size() ? std::span<const Driver>(b.at_update) : std::span<const Driver>(current));
            effect.update(std::bit_cast<float>(0x3C888889u), current, 0.f, 0.f, *tuning, *clock_);
            b.at_update = current;
        } else if (step) {
            // speed 0: SkaterPresEntity +0x370 (the position 0x82782DE8 differences) is written only by CACPresEntity::Update
            // 0x82793B70, so a playing skater's flutter curves read x = 0 (RECOVERED; research/CLOTH_HAIR.md).
            effect.update(step_dt, current, 0.f, 0.f, *tuning, *clock_);
            b.at_update = current;
        }
        // WriteDestination 0x82818548: every vertex of the part takes its particle's position (TU3 writes it back to model space
        // through the inverse world matrix and the 2^-14 m short4 quantisation, HOST: kept in world space unquantised). HOST: a frame
        // drawn between two cloth steps carries each particle with its driver's move since the step (TU3 draws only stepped frames),
        // so the cloth never trails the interpolated body.
        const auto& ps = effect.particles();
        const bool carried = b.at_update.size() == current.size();
        for (std::uint32_t v = 0; v < part.vertex_count; ++v) {
            const auto i = part.particle[v];
            const auto& pp = ps[i].pos;
            auto& out = skinned[part.first_vertex + v];
            for (unsigned c = 0; c < 3; ++c) out.position[c] = pp[c] + (carried ? current[i].pos[c] - b.at_update[i].pos[c] : 0.f);
        }
    }
    started_ = true;
}

// ------------------------------------------------------------------ sidecar
std::filesystem::path cloth_sidecar_path(const std::filesystem::path& bundle) {
    return bundle.parent_path() / (bundle.stem().string() + ".ropa");
}

std::uint64_t vertex_fingerprint(const SkaterModel& model) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    const auto* b = reinterpret_cast<const std::uint8_t*>(model.vertices.data());
    for (std::size_t i = 0, n = model.vertices.size() * sizeof(SkateVertex); i < n; ++i) h = (h ^ b[i]) * 0x100000001B3ull;
    return h;
}

namespace {
struct SidecarHead { std::uint64_t bundle_bytes{}, fingerprint{}; std::uint32_t count{}; };
std::optional<SidecarHead> read_head(const std::vector<std::uint8_t>& d) {
    if (d.size() < 8 + 8 + 8 + 4 || std::memcmp(d.data(), "S3ROPA02", 8) != 0) return std::nullopt;
    SidecarHead h;
    std::memcpy(&h.bundle_bytes, d.data() + 8, 8);
    std::memcpy(&h.fingerprint, d.data() + 16, 8);
    std::memcpy(&h.count, d.data() + 24, 4);
    return h;
}
std::vector<std::uint8_t> read_file(const std::filesystem::path& path, std::size_t limit = ~std::size_t{0}) {
    skate3::io::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::vector<std::uint8_t> d;
    char buf[65536];
    while (d.size() < limit) {
        in.read(buf, sizeof buf);
        const auto got = in.gcount();
        if (got <= 0) break;
        d.insert(d.end(), buf, buf + got);
    }
    return d;
}
std::uint64_t bundle_size(const std::filesystem::path& bundle) {
    std::error_code ec;
    const auto n = skate3::io::file_size(bundle, ec);
    return ec ? 0 : static_cast<std::uint64_t>(n);
}
} // namespace

void save_cloth_sidecar(const SkaterModel& model, const std::filesystem::path& bundle) {
    std::vector<std::uint8_t> out;
    const auto bytes = [&](const void* p, std::size_t n) { const auto* b = static_cast<const std::uint8_t*>(p); out.insert(out.end(), b, b + n); };
    const auto scalar = [&](auto v) { bytes(&v, sizeof v); };
    bytes("S3ROPA02", 8);
    scalar(bundle_size(bundle));
    scalar(vertex_fingerprint(model));
    scalar(static_cast<std::uint32_t>(model.cloth.size()));
    for (const auto& p : model.cloth) {
        if (p.particle.size() != p.vertex_count || p.normal.size() != p.vertex_count) throw std::runtime_error("S3ROPA02: part arrays mismatch");
        scalar(p.key), scalar(p.first_vertex), scalar(p.vertex_count);
        bytes(p.particle.data(), p.particle.size() * 2);
        bytes(p.normal.data(), p.normal.size() * 12);
    }
    const auto sidecar = cloth_sidecar_path(bundle);
    auto temporary = sidecar;
    temporary += ".partial";
    {
        skate3::io::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) throw std::runtime_error("S3ROPA02: cannot write " + temporary.string());
        file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        if (!file) throw std::runtime_error("S3ROPA02: write failed " + temporary.string());
    }
    skate3::io::rename(temporary, sidecar);
}

bool cloth_sidecar_current(const std::filesystem::path& bundle) {
    const auto head = read_head(read_file(cloth_sidecar_path(bundle), 28));
    return head && head->bundle_bytes == bundle_size(bundle);
}

std::optional<std::vector<SkaterModel::ClothPart>> load_cloth_sidecar(const std::filesystem::path& bundle, const SkaterModel& model) {
    const auto sidecar = cloth_sidecar_path(bundle);
    const auto d = read_file(sidecar);
    const auto head = read_head(d);
    if (!head || head->bundle_bytes != bundle_size(bundle) || head->fingerprint != vertex_fingerprint(model)) return std::nullopt;
    std::size_t at = 28;
    const auto take = [&](void* dst, std::size_t n) {
        if (n > d.size() - at) throw std::runtime_error("S3ROPA02: truncated " + sidecar.string());
        std::memcpy(dst, d.data() + at, n);
        at += n;
    };
    if (head->count > 64) throw std::runtime_error("S3ROPA02: too many parts in " + sidecar.string());
    std::vector<SkaterModel::ClothPart> out(head->count);
    for (auto& p : out) {
        take(&p.key, 8), take(&p.first_vertex, 4), take(&p.vertex_count, 4);
        if (p.vertex_count > (d.size() - at) / 14) throw std::runtime_error("S3ROPA02: bad vertex count in " + sidecar.string());
        p.particle.resize(p.vertex_count);
        p.normal.resize(p.vertex_count);
        take(p.particle.data(), p.particle.size() * 2);
        take(p.normal.data(), p.normal.size() * 12);
    }
    if (at != d.size()) throw std::runtime_error("S3ROPA02: trailing data in " + sidecar.string());
    return out;
}

} // namespace skate3::assets::ropa
