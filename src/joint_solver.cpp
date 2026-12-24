#include "skate3/joint_solver.hpp"
#include "skate3/contact_solver.hpp"
#include "vmx_reference_fast.hpp"
#include <bit>
#include <cmath>
#include <stdexcept>

// Instruction-order translation of the Horus joint loop body 82AE2BC8..82AE2E44.
// Permute masks from .rdata 8212BCA0 (+16 v0 = zxy, +32 v7 = yzx, +256 v1).
namespace skate3::research {
namespace {
using V = VectorWords;
float f(std::uint32_t w) { return std::bit_cast<float>(w); }
std::uint32_t u(float x) { return std::bit_cast<std::uint32_t>(x); }

struct Op {
    JointOps o;
    V add(const V& a, const V& b) const { V r; for (unsigned i = 0; i < 4; ++i) r[i] = u(o.vector.add(f(a[i]), f(b[i]))); return r; }
    V sub(const V& a, const V& b) const { V r; for (unsigned i = 0; i < 4; ++i) r[i] = u(o.vector.add(f(a[i]), -f(b[i]))); return r; }
    V mul(const V& a, const V& b) const { V r; for (unsigned i = 0; i < 4; ++i) r[i] = u(o.vector.multiply(f(a[i]), f(b[i]))); return r; }
    V madd(const V& a, const V& b, const V& c) const { // vmaddfp a*b + c
        V r; for (unsigned i = 0; i < 4; ++i) r[i] = u(o.vector.fused_multiply_add(f(a[i]), f(b[i]), f(c[i]))); return r;
    }
    V nmsub(const V& a, const V& b, const V& c) const { // vnmsubfp -(a*b - c)
        V r; for (unsigned i = 0; i < 4; ++i) r[i] = u(o.negative_multiply_subtract(f(a[i]), f(b[i]), f(c[i]))); return r;
    }
    V min(const V& a, const V& b) const { V r; for (unsigned i = 0; i < 4; ++i) r[i] = o.vector_min(a[i], b[i]); return r; }
    V max(const V& a, const V& b) const { V r; for (unsigned i = 0; i < 4; ++i) r[i] = o.vector_max(a[i], b[i]); return r; }
};
// HOST performance (vmx_reference_fast.hpp, research/PERFORMANCE.md): the reference backend's lane operations, four lanes at a time
// with SSE (and FMA3 where the CPU has it); a vector with a NaN operand takes Op's per-lane backend calls. Bit-identical to Op over reference_joint_candidate().
struct SimdOp {
    Op slow;
    static __m128i w(const V& v) { return fast::load(v); }
    V add(const V& a, const V& b) const {
        const __m128i x = w(a), y = w(b);
        if (fast::any_nan(x) || fast::any_nan(y)) return slow.add(a, b);
        return fast::store(fast::flush4(fast::pi(_mm_add_ps(fast::ps(fast::flush4(x)), fast::ps(fast::flush4(y))))));
    }
    V sub(const V& a, const V& b) const { // add(a, -b)
        const __m128i x = w(a), y = _mm_xor_si128(w(b), fast::sign4());
        if (fast::any_nan(x) || fast::any_nan(y)) return slow.sub(a, b);
        return fast::store(fast::flush4(fast::pi(_mm_add_ps(fast::ps(fast::flush4(x)), fast::ps(fast::flush4(y))))));
    }
    V mul(const V& a, const V& b) const {
        const __m128i x = w(a), y = w(b);
        if (fast::any_nan(x) || fast::any_nan(y)) return slow.mul(a, b);
        return fast::store(fast::flush4(fast::pi(_mm_mul_ps(fast::ps(fast::flush4(x)), fast::ps(fast::flush4(y))))));
    }
    V madd(const V& a, const V& b, const V& c) const {
        const __m128i x = w(a), y = w(b), z = w(c);
        if (fast::any_nan(x) || fast::any_nan(y) || fast::any_nan(z)) return slow.madd(a, b, c);
        return fast::store(fast::flush4(fast::pi(fast::fmadd(fast::ps(fast::flush4(x)), fast::ps(fast::flush4(y)), fast::ps(fast::flush4(z))))));
    }
    V nmsub(const V& a, const V& b, const V& c) const { // -fma(a, b, -c)
        const __m128i x = w(a), y = w(b), z = w(c);
        if (fast::any_nan(x) || fast::any_nan(y) || fast::any_nan(z)) return slow.nmsub(a, b, c);
        const __m128 t = fast::fmadd(fast::ps(fast::flush4(x)), fast::ps(fast::flush4(y)), fast::ps(_mm_xor_si128(fast::flush4(z), fast::sign4())));
        return fast::store(fast::flush4(_mm_xor_si128(fast::pi(t), fast::sign4())));
    }
    V min(const V& a, const V& b) const { // (a < b) ? a : b as compare + blend (see kernel::Row::min)
        const __m128 x = fast::ps(fast::flush4(w(a))), y = fast::ps(fast::flush4(w(b)));
        return fast::store(fast::pi(_mm_blendv_ps(y, x, _mm_cmplt_ps(x, y))));
    }
    V max(const V& a, const V& b) const {
        const __m128 x = fast::ps(fast::flush4(w(a))), y = fast::ps(fast::flush4(w(b)));
        return fast::store(fast::pi(_mm_blendv_ps(y, x, _mm_cmpgt_ps(x, y))));
    }
};
V zxy(const V& v) { return {v[2], v[0], v[1], v[3]}; } // mask 8212BCB0
V yzx(const V& v) { return {v[1], v[2], v[0], v[3]}; } // mask 8212BCC0
V splat(std::uint32_t w) { return {w, w, w, w}; }
V row(const JointWords& j, unsigned byte) { return {j[byte / 4], j[byte / 4 + 1], j[byte / 4 + 2], j[byte / 4 + 3]}; }
void put(JointWords& j, unsigned byte, const V& v) { for (unsigned i = 0; i < 4; ++i) j[byte / 4 + i] = v[i]; }
V rrow(const ReactionWords& r, unsigned byte) { return {r[byte / 4], r[byte / 4 + 1], r[byte / 4 + 2], r[byte / 4 + 3]}; }
void rput(ReactionWords& r, unsigned byte, const V& v) { for (unsigned i = 0; i < 4; ++i) r[byte / 4 + i] = v[i]; }
V merge_low(const V& a, const V& b) { return {a[2], b[2], a[3], b[3]}; } // vmrglw
V bounds(const V& a, const V& b) { return {a[2], a[3], b[3], b[3]}; }    // vperm mask 8212BDA0

void validate(const JointOps& o) {
    if (!o.vector.add || !o.vector.multiply || !o.vector.fused_multiply_add || !o.negative_multiply_subtract ||
        !o.vector_min || !o.vector_max)
        throw std::invalid_argument("Incomplete joint numerical backend");
}

std::uint32_t flush(std::uint32_t w) { return (w & 0x7F800000u) == 0 ? w & 0x80000000u : w; }
std::uint32_t ref_min(std::uint32_t a, std::uint32_t b) { return f(flush(a)) < f(flush(b)) ? flush(a) : flush(b); }
std::uint32_t ref_max(std::uint32_t a, std::uint32_t b) { return f(flush(a)) > f(flush(b)) ? flush(a) : flush(b); }
std::uint32_t host_min(std::uint32_t a, std::uint32_t b) { return f(a) < f(b) ? a : b; }
std::uint32_t host_max(std::uint32_t a, std::uint32_t b) { return f(a) > f(b) ? a : b; }
float rust_nmsub(float a, float b, float c) { return std::fma(-a, b, c); }
float host_add(float a, float b) { return a + b; }
float host_mul(float a, float b) { return a * b; }
float host_fma(float a, float b, float c) { return std::fma(a, b, c); }
// The reference backend exactly (its function pointers): the passes may then use SimdOp.
bool simd_reference(const JointOps& o) {
    if (!fast::active()) return false;
    static const JointOps r = reference_joint_candidate();
    return o.vector.add == r.vector.add && o.vector.multiply == r.vector.multiply && o.vector.fused_multiply_add == r.vector.fused_multiply_add &&
           o.negative_multiply_subtract == r.negative_multiply_subtract && o.vector_min == r.vector_min && o.vector_max == r.vector_max;
}
// Shared tail: joint 82AE2D4C..2E40, drive 82AE2FE0..30D4 (same operations).
template <class O>
void apply_changes(const O& op, const JointWords& j, ReactionWords& a, ReactionWords& b, const V& arm_a, const V& arm_b,
                   const V& lin_a, const V& lin_b, const V& ang_a, const V& ang_b, JointTrace& t) {
    const V zero{};
    // World impulses from the change columns (zero addend first).
    const V& dl = t.linear_change; const V& da = t.angular_change;
    t.linear_world = op.madd(row(j, 224), splat(dl[2]), op.madd(row(j, 208), splat(dl[1]), op.madd(row(j, 192), splat(dl[0]), zero)));
    t.angular_world = op.madd(row(j, 272), splat(da[2]), op.madd(row(j, 256), splat(da[1]), op.madd(row(j, 240), splat(da[0]), zero)));
    // 82AE2DD4..2DF0: linear reactions; inverse masses in +288.w and +336.w.
    rput(a, 0, op.madd(t.linear_world, splat(j[288 / 4 + 3]), lin_a));
    rput(b, 0, op.nmsub(t.linear_world, splat(j[336 / 4 + 3]), lin_b));
    // 82AE2DE0..2DF8: torques = angular impulse + arm x linear impulse.
    const V& jl = t.linear_world;
    t.torque_a = op.nmsub(zxy(arm_a), yzx(jl), op.madd(yzx(arm_a), zxy(jl), t.angular_world));
    t.torque_b = op.nmsub(zxy(arm_b), yzx(jl), op.madd(yzx(arm_b), zxy(jl), t.angular_world));
    // 82AE2E0C..2E40: angular reactions through the inverse inertia columns.
    const V& ta = t.torque_a; const V& tb = t.torque_b;
    rput(a, 32, op.madd(row(j, 320), splat(ta[2]), op.madd(row(j, 304), splat(ta[1]), op.madd(row(j, 288), splat(ta[0]), ang_a))));
    rput(b, 32, op.nmsub(row(j, 368), splat(tb[2]), op.nmsub(row(j, 352), splat(tb[1]), op.nmsub(row(j, 336), splat(tb[0]), ang_b))));
}

template <class O>
JointTrace joint_iteration(const O& op, JointWords& j, ReactionWords& a, ReactionWords& b) {
    JointTrace t;
    const V lin_a = rrow(a, 0), lin_b = rrow(b, 0), ang_a = rrow(a, 32), ang_b = rrow(b, 32);
    const V arm_a = row(j, 0), arm_b = row(j, 16);
    // 82AE2C08..2C98: point velocities through the zxy/yzx cross product.
    const V rel_ang = op.sub(ang_b, ang_a);                                        // v45
    t.point_a = op.nmsub(zxy(ang_a), yzx(arm_a), op.madd(yzx(ang_a), zxy(arm_a), lin_a)); // v22
    t.point_b = op.nmsub(zxy(ang_b), yzx(arm_b), op.madd(yzx(ang_b), zxy(arm_b), lin_b)); // v8
    t.relative_angular = rel_ang;
    const V old_lin = row(j, 32), old_ang = row(j, 48);
    // 82AE2CA0..2CC0: angular candidate = old + col80*w.x + col112*w.y + col144*w.z.
    const V ang_cand = op.madd(row(j, 144), splat(rel_ang[2]),
                         op.madd(row(j, 112), splat(rel_ang[1]),
                           op.madd(row(j, 80), splat(rel_ang[0]), old_ang)));
    t.relative_point = op.sub(t.point_b, t.point_a);                               // v40
    const V& rp = t.relative_point;
    const V lin_cand = op.madd(row(j, 128), splat(rp[2]),
                         op.madd(row(j, 96), splat(rp[1]),
                           op.madd(row(j, 64), splat(rp[0]), old_lin)));
    t.angular_candidate = ang_cand; t.linear_candidate = lin_cand;
    // 82AE2C90..2CAC: angular limits from packed W lanes; Z bound duplicated.
    const V ang_high = bounds(merge_low(row(j, 128), row(j, 144)), row(j, 176));
    const V ang_low = bounds(merge_low(row(j, 96), row(j, 112)), row(j, 160));
    // 82AE2CCC..2D04: impulse = max(low + c, 0) + min(high + c, 0).
    const V zero{};
    t.angular_impulse = op.add(op.max(op.add(ang_low, ang_cand), zero), op.min(op.add(ang_high, ang_cand), zero));
    t.angular_change = op.sub(t.angular_impulse, old_ang);
    put(j, 48, t.angular_impulse);
    t.linear_impulse = op.add(op.max(op.add(row(j, 160), lin_cand), zero), op.min(op.add(row(j, 176), lin_cand), zero));
    t.linear_change = op.sub(t.linear_impulse, old_lin);
    put(j, 32, t.linear_impulse);
    apply_changes(op, j, a, b, arm_a, arm_b, lin_a, lin_b, ang_a, ang_b, t);
    return t;
}

template <class O>
JointTrace drive_iteration(const O& op, DriveWords& j, ReactionWords& a, ReactionWords& b) {
    JointTrace t;
    const V lin_a = rrow(a, 0), lin_b = rrow(b, 0), ang_a = rrow(a, 32), ang_b = rrow(b, 32);
    const V arm_a = row(j, 0), arm_b = row(j, 16);
    // 82AE2EB8..2F6C: same point velocities and relative corrections as joints.
    const V rel_ang = op.sub(ang_b, ang_a);                                        // v52
    t.point_a = op.nmsub(zxy(ang_a), yzx(arm_a), op.madd(yzx(ang_a), zxy(arm_a), lin_a)); // v18
    t.point_b = op.nmsub(zxy(ang_b), yzx(arm_b), op.madd(yzx(ang_b), zxy(arm_b), lin_b)); // v3
    t.relative_angular = rel_ang;
    const V old_lin = row(j, 32), old_ang = row(j, 48);
    // 82AE2F44..2F68: symmetric limits from W lanes, and their negations (0 - lim).
    const V lin_limit = bounds(merge_low(row(j, 96), row(j, 112)), row(j, 160));  // v49
    const V ang_limit = bounds(merge_low(row(j, 128), row(j, 144)), row(j, 176));  // v48
    const V zero{};
    const V lin_negative = op.sub(zero, lin_limit), ang_negative = op.sub(zero, ang_limit);
    t.relative_point = op.sub(t.point_b, t.point_a);                               // v46
    const V& rp = t.relative_point;
    // 82AE2F54..2F7C angular response; 82AE2F84..2F94 linear response.
    const V ang_resp = op.madd(row(j, 144), splat(rel_ang[2]), op.madd(row(j, 112), splat(rel_ang[1]),
                         op.madd(row(j, 80), splat(rel_ang[0]), old_ang)));
    const V lin_resp = op.madd(row(j, 128), splat(rp[2]), op.madd(row(j, 96), splat(rp[1]),
                         op.madd(row(j, 64), splat(rp[0]), old_lin)));
    // Candidates: response * old.w (softness) + target (+176 angular, +160 linear).
    t.angular_candidate = op.madd(ang_resp, splat(old_ang[3]), row(j, 176));
    t.linear_candidate = op.madd(lin_resp, splat(old_lin[3]), row(j, 160));
    // 82AE2F90..2FB0: max(min(c, lim), -lim).
    t.angular_impulse = op.max(op.min(t.angular_candidate, ang_limit), ang_negative); // v43
    t.angular_change = op.sub(t.angular_impulse, old_ang);                            // v42
    t.linear_impulse = op.max(op.min(t.linear_candidate, lin_limit), lin_negative);   // v8
    t.linear_change = op.sub(t.linear_impulse, old_lin);                              // v40
    // 82AE2FB8..2FC8: vsel with mask 8212BCA0 keeps each accumulator's old W lane.
    put(j, 32, {t.linear_impulse[0], t.linear_impulse[1], t.linear_impulse[2], old_lin[3]});
    put(j, 48, {t.angular_impulse[0], t.angular_impulse[1], t.angular_impulse[2], old_ang[3]});
    apply_changes(op, j, a, b, arm_a, arm_b, lin_a, lin_b, ang_a, ang_b, t);
    return t;
}


// HOST performance (research/PERFORMANCE.md 4.9): the reference joint / drive rows with every value in a register. The steps are
// SimdOp's (the same IEEE operations on the same flushed operands, in the same order); what is gone is the per-operation work:
// - a row read from memory is flushed once (every operation flushes its operands, and flushing a flushed word changes nothing);
// - the NaN check happens once per row instead of per operand: every operand is a flushed load, a constant or an earlier result,
//   so a row whose loads and arithmetic results hold no NaN never had a NaN operand. Any NaN redoes the row with SimdOp (its
//   per-lane backend calls) from memory, which this kernel has not written yet (all results are stored at the end);
// - no JointTrace (the passes do not return it).
namespace kernel {
// +0 the compiler cannot see as a constant: with a literal zero vector MSVC folds 0 + x to x and fma(a, b, 0) to a * b, which is
// wrong for a -0 operand / product (IEEE: +0 + -0 = +0). Caught by fast_path_identical (skate3_joint_tests).
inline __m128 opaque_zero() {
    static volatile int zero_bits = 0;
    return _mm_castsi128_ps(_mm_set1_epi32(zero_bits));
}
struct Row {
    __m128i nan = _mm_setzero_si128();
    __m128 zero = opaque_zero();
    static __m128 flush(__m128 x) { return fast::ps(fast::flush4(fast::pi(x))); }
    void note(__m128 x) { nan = _mm_or_si128(nan, _mm_cmpgt_epi32(_mm_and_si128(fast::pi(x), _mm_set1_epi32(0x7FFFFFFF)), _mm_set1_epi32(0x7F800000))); }
    __m128 raw(const std::uint32_t* w) { const __m128 x = _mm_loadu_ps(reinterpret_cast<const float*>(w)); note(x); return x; }
    __m128 load(const std::uint32_t* w) { return flush(raw(w)); }
    __m128 add(__m128 a, __m128 b) { const __m128 r = flush(_mm_add_ps(a, b)); note(r); return r; }
    // Sign flips as integer xor (as SimdOp): a float negation next to an FMA may be folded into vfnmadd / vfmsub by the compiler,
    // and -round(a*b - c) is -0 where round(-a*b + c) is +0 on an exact cancellation.
    static __m128 negate(__m128 x) { return fast::ps(_mm_xor_si128(fast::pi(x), fast::sign4())); }
    __m128 sub(__m128 a, __m128 b) { return add(a, negate(b)); } // add(a, -b)
    __m128 madd(__m128 a, __m128 b, __m128 c) { const __m128 r = flush(fast::fmadd(a, b, c)); note(r); return r; }
    __m128 nmsub(__m128 a, __m128 b, __m128 c) { // -fma(a, b, -c)
        const __m128 r = flush(negate(fast::fmadd(a, b, negate(c))));
        note(r);
        return r;
    }
    // (a < b) ? a : b and (a > b) ? a : b on flushed words, as an explicit compare + blend: MSVC may swap the operands of
    // _mm_min_ps / _mm_max_ps as if they commuted, and for +-0 or NaN the operand order decides the result.
    static __m128 min(__m128 a, __m128 b) { return _mm_blendv_ps(b, a, _mm_cmplt_ps(a, b)); }
    static __m128 max(__m128 a, __m128 b) { return _mm_blendv_ps(b, a, _mm_cmpgt_ps(a, b)); }
    bool clean() const { return _mm_movemask_epi8(nan) == 0; }
};
inline __m128 zxy(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 1, 0, 2)); } // {z, x, y, w}
inline __m128 yzx(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 0, 2, 1)); } // {y, z, x, w}
template <int L> __m128 splat(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(L, L, L, L)); }
inline __m128 merge_low(__m128 a, __m128 b) { return _mm_unpackhi_ps(a, b); }                          // {a2, b2, a3, b3}
inline __m128 bounds(__m128 a, __m128 b) { return _mm_shuffle_ps(a, b, _MM_SHUFFLE(3, 3, 3, 2)); }     // {a2, a3, b3, b3}
inline void store(std::uint32_t* w, __m128 v) { _mm_storeu_ps(reinterpret_cast<float*>(w), v); }

struct Loaded { __m128 lin_a, lin_b, ang_a, ang_b, arm_a, arm_b; };
// apply_changes, returning the four reaction rows (stored by the caller once the row is known to be clean).
struct Reactions { __m128 lin_a, lin_b, ang_a, ang_b; };
inline Reactions apply_changes(Row& r, const JointWords& j, const Loaded& in, __m128 dl, __m128 da) {
    const __m128 lw = r.madd(r.load(&j[224 / 4]), splat<2>(dl), r.madd(r.load(&j[208 / 4]), splat<1>(dl), r.madd(r.load(&j[192 / 4]), splat<0>(dl), r.zero)));
    const __m128 aw = r.madd(r.load(&j[272 / 4]), splat<2>(da), r.madd(r.load(&j[256 / 4]), splat<1>(da), r.madd(r.load(&j[240 / 4]), splat<0>(da), r.zero)));
    const __m128 c288 = r.load(&j[288 / 4]), c336 = r.load(&j[336 / 4]);
    Reactions out;
    out.lin_a = r.madd(lw, splat<3>(c288), in.lin_a);
    out.lin_b = r.nmsub(lw, splat<3>(c336), in.lin_b);
    const __m128 ta = r.nmsub(zxy(in.arm_a), yzx(lw), r.madd(yzx(in.arm_a), zxy(lw), aw));
    const __m128 tb = r.nmsub(zxy(in.arm_b), yzx(lw), r.madd(yzx(in.arm_b), zxy(lw), aw));
    out.ang_a = r.madd(r.load(&j[320 / 4]), splat<2>(ta), r.madd(r.load(&j[304 / 4]), splat<1>(ta), r.madd(c288, splat<0>(ta), in.ang_a)));
    out.ang_b = r.nmsub(r.load(&j[368 / 4]), splat<2>(tb), r.nmsub(r.load(&j[352 / 4]), splat<1>(tb), r.nmsub(c336, splat<0>(tb), in.ang_b)));
    return out;
}
inline Loaded load_common(Row& r, const JointWords& j, const ReactionWords& a, const ReactionWords& b) {
    return {r.load(&a[0]), r.load(&b[0]), r.load(&a[8]), r.load(&b[8]), r.load(&j[0]), r.load(&j[4])};
}
inline void store_reactions(ReactionWords& a, ReactionWords& b, const Reactions& out) {
    store(&a[0], out.lin_a); store(&b[0], out.lin_b); store(&a[8], out.ang_a); store(&b[8], out.ang_b);
}
// joint_iteration's steps. False: a NaN was seen, nothing written.
inline bool joint_row(JointWords& j, ReactionWords& a, ReactionWords& b) {
    Row r;
    const Loaded in = load_common(r, j, a, b);
    const __m128 rel_ang = r.sub(in.ang_b, in.ang_a);
    const __m128 point_a = r.nmsub(zxy(in.ang_a), yzx(in.arm_a), r.madd(yzx(in.ang_a), zxy(in.arm_a), in.lin_a));
    const __m128 point_b = r.nmsub(zxy(in.ang_b), yzx(in.arm_b), r.madd(yzx(in.ang_b), zxy(in.arm_b), in.lin_b));
    const __m128 old_lin = r.load(&j[32 / 4]), old_ang = r.load(&j[48 / 4]);
    const __m128 c64 = r.load(&j[64 / 4]), c80 = r.load(&j[80 / 4]), c96 = r.load(&j[96 / 4]), c112 = r.load(&j[112 / 4]);
    const __m128 c128 = r.load(&j[128 / 4]), c144 = r.load(&j[144 / 4]), c160 = r.load(&j[160 / 4]), c176 = r.load(&j[176 / 4]);
    const __m128 ang_cand = r.madd(c144, splat<2>(rel_ang), r.madd(c112, splat<1>(rel_ang), r.madd(c80, splat<0>(rel_ang), old_ang)));
    const __m128 rp = r.sub(point_b, point_a);
    const __m128 lin_cand = r.madd(c128, splat<2>(rp), r.madd(c96, splat<1>(rp), r.madd(c64, splat<0>(rp), old_lin)));
    const __m128 ang_high = bounds(merge_low(c128, c144), c176);
    const __m128 ang_low = bounds(merge_low(c96, c112), c160);
    const __m128 ang_impulse = r.add(Row::max(r.add(ang_low, ang_cand), r.zero), Row::min(r.add(ang_high, ang_cand), r.zero));
    const __m128 ang_change = r.sub(ang_impulse, old_ang);
    const __m128 lin_impulse = r.add(Row::max(r.add(c160, lin_cand), r.zero), Row::min(r.add(c176, lin_cand), r.zero));
    const __m128 lin_change = r.sub(lin_impulse, old_lin);
    const Reactions out = apply_changes(r, j, in, lin_change, ang_change);
    if (!r.clean()) return false;
    store(&j[48 / 4], ang_impulse);
    store(&j[32 / 4], lin_impulse);
    store_reactions(a, b, out);
    return true;
}
// drive_iteration's steps. False: a NaN was seen, nothing written.
inline bool drive_row(DriveWords& j, ReactionWords& a, ReactionWords& b) {
    Row r;
    const Loaded in = load_common(r, j, a, b);
    const __m128 rel_ang = r.sub(in.ang_b, in.ang_a);
    const __m128 point_a = r.nmsub(zxy(in.ang_a), yzx(in.arm_a), r.madd(yzx(in.ang_a), zxy(in.arm_a), in.lin_a));
    const __m128 point_b = r.nmsub(zxy(in.ang_b), yzx(in.arm_b), r.madd(yzx(in.ang_b), zxy(in.arm_b), in.lin_b));
    const __m128 old_lin_raw = r.raw(&j[32 / 4]), old_ang_raw = r.raw(&j[48 / 4]);
    const __m128 old_lin = Row::flush(old_lin_raw), old_ang = Row::flush(old_ang_raw);
    const __m128 c64 = r.load(&j[64 / 4]), c80 = r.load(&j[80 / 4]), c96 = r.load(&j[96 / 4]), c112 = r.load(&j[112 / 4]);
    const __m128 c128 = r.load(&j[128 / 4]), c144 = r.load(&j[144 / 4]), c160 = r.load(&j[160 / 4]), c176 = r.load(&j[176 / 4]);
    const __m128 lin_limit = bounds(merge_low(c96, c112), c160);
    const __m128 ang_limit = bounds(merge_low(c128, c144), c176);
    const __m128 lin_negative = r.sub(r.zero, lin_limit), ang_negative = r.sub(r.zero, ang_limit);
    const __m128 rp = r.sub(point_b, point_a);
    const __m128 ang_resp = r.madd(c144, splat<2>(rel_ang), r.madd(c112, splat<1>(rel_ang), r.madd(c80, splat<0>(rel_ang), old_ang)));
    const __m128 lin_resp = r.madd(c128, splat<2>(rp), r.madd(c96, splat<1>(rp), r.madd(c64, splat<0>(rp), old_lin)));
    const __m128 ang_cand = r.madd(ang_resp, splat<3>(old_ang), c176);
    const __m128 lin_cand = r.madd(lin_resp, splat<3>(old_lin), c160);
    const __m128 ang_impulse = Row::max(Row::min(ang_cand, ang_limit), ang_negative);
    const __m128 ang_change = r.sub(ang_impulse, old_ang);
    const __m128 lin_impulse = Row::max(Row::min(lin_cand, lin_limit), lin_negative);
    const __m128 lin_change = r.sub(lin_impulse, old_lin);
    const Reactions out = apply_changes(r, j, in, lin_change, ang_change);
    if (!r.clean()) return false;
    // vsel with mask 8212BCA0: each accumulator keeps its old (unflushed) W word
    store(&j[32 / 4], _mm_blend_ps(lin_impulse, old_lin_raw, 0x8));
    store(&j[48 / 4], _mm_blend_ps(ang_impulse, old_ang_raw, 0x8));
    store_reactions(a, b, out);
    return true;
}
} // namespace kernel
} // namespace

JointOps reference_joint_candidate() {
    const auto c = reference_contact_candidate();
    return {c.vector, c.negative_multiply_subtract, ref_min, ref_max};
}
JointOps rust_policy_joint_candidate() { return {{host_add, host_mul, host_fma}, rust_nmsub, host_min, host_max}; }

JointTrace joint_iteration_candidate(JointWords& j, ReactionWords& a, ReactionWords& b, JointOps backend) {
    validate(backend);
    return joint_iteration(Op{backend}, j, a, b);
}

JointTrace drive_iteration_candidate(DriveWords& j, ReactionWords& a, ReactionWords& b, JointOps backend) {
    validate(backend);
    return drive_iteration(Op{backend}, j, a, b);
}

void solve_joint_pass(std::span<JointConstraint> joints, std::span<ReactionWords> reactions, JointOps backend) {
    validate(backend);
    for (const auto& c : joints)
        if (c.reaction_a == c.reaction_b || c.reaction_a >= reactions.size() || c.reaction_b >= reactions.size())
            throw std::invalid_argument("Joint reaction bindings must be distinct and in range");
    if (simd_reference(backend)) {
        const SimdOp op{Op{backend}};
        for (auto& c : joints)
            if (!kernel::joint_row(c.words, reactions[c.reaction_a], reactions[c.reaction_b]))
                joint_iteration(op, c.words, reactions[c.reaction_a], reactions[c.reaction_b]);
        return;
    }
    for (auto& c : joints) joint_iteration_candidate(c.words, reactions[c.reaction_a], reactions[c.reaction_b], backend);
}
void solve_drive_pass(std::span<DriveConstraint> drives, std::span<ReactionWords> reactions, JointOps backend) {
    validate(backend);
    for (const auto& c : drives)
        if (c.reaction_a == c.reaction_b || c.reaction_a >= reactions.size() || c.reaction_b >= reactions.size())
            throw std::invalid_argument("Drive reaction bindings must be distinct and in range");
    if (simd_reference(backend)) {
        const SimdOp op{Op{backend}};
        for (auto& c : drives)
            if (!kernel::drive_row(c.words, reactions[c.reaction_a], reactions[c.reaction_b]))
                drive_iteration(op, c.words, reactions[c.reaction_a], reactions[c.reaction_b]);
        return;
    }
    for (auto& c : drives) drive_iteration_candidate(c.words, reactions[c.reaction_a], reactions[c.reaction_b], backend);
}
}
