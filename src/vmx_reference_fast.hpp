#pragma once
// HOST performance (research/PERFORMANCE.md): inline forms of reference_vmx_math.cpp's lane operations for the solver passes.
// The reference backend reaches every VMX lane through a function pointer and the CRT's fmaf; these do the same IEEE single
// operations on the same (flushed) operands in the same order, so each lane's bits are identical:
// - add / multiply: flush(vf(a) op vf(b)); IEEE add and multiply are commutative for non-NaN operands.
// - fused / nmsub: flush(fma(vf(a), vf(b), vf(c))) and flush(-fma(vf(a), vf(b), -vf(c))); the FMA3 instruction rounds a fused
//   multiply-add exactly as IEEE 754 requires, as does the CRT's fmaf (checked: 125M cases, research/PERFORMANCE.md) and once_rounded.
// - min / max: (flush(a) < flush(b)) ? flush(a) : flush(b) is SSE minps(flush(a), flush(b)) lane for lane (NaN -> second).
// Any NaN operand of an arithmetic op goes to the backend's own function (NaN payload rules depend on instruction forms).
// Without SSE4.1 (or with the fast path switched off) the solvers keep the per-lane backend calls.
#include "skate3/physics_probe.hpp"
#include <immintrin.h>
#include <bit>
#include <cmath>
#include <cstdint>

namespace skate3::research::fast {
// True when the CPU has SSSE3 + SSE4.1 and the fast path is not switched off (SKATE3_SOLVER_FAST=0 or
// set_reference_fast_path(false)). vmx_reference_fast.cpp.
bool active();
// The CPU has FMA3 + AVX with OS-saved YMM state (off with SKATE3_TEST_NO_FMA3=1; tests turn it off).
extern bool has_fma3;

inline __m128 ps(__m128i x) { return _mm_castsi128_ps(x); }
inline __m128i pi(__m128 x) { return _mm_castps_si128(x); }

// ==== old processors ==== a * b + c rounded once per lane, the FMA3 instruction's bits, for processors without it (Intel before the 4th
// Core generation of 2013, AMD before Piledriver): the product is exact in double; where the sum's own rounding there could show, it is rounded to odd first.
inline __m128d sum_to_odd(__m128d p, __m128d z) {
    const __m128d s = _mm_add_pd(p, z), v = _mm_sub_pd(s, p), zero = _mm_setzero_pd();
    const __m128d lost = _mm_add_pd(_mm_sub_pd(p, _mm_sub_pd(s, v)), _mm_sub_pd(z, v)); // what the sum left out, exactly (NaN beside an infinity)
    const __m128i w = _mm_castpd_si128(s), one = _mm_set1_epi64x(1);
    const __m128i inexact = _mm_castpd_si128(_mm_or_pd(_mm_cmplt_pd(lost, zero), _mm_cmpgt_pd(lost, zero)));
    const __m128i even = _mm_sub_epi64(_mm_and_si128(w, one), one);
    const __m128i apart = _mm_shuffle_epi32(_mm_srai_epi32(_mm_castpd_si128(_mm_xor_pd(lost, s)), 31), _MM_SHUFFLE(3, 3, 1, 1)); // signs differ: a step down
    return _mm_castsi128_pd(_mm_add_epi64(w, _mm_and_si128(_mm_or_si128(apart, one), _mm_and_si128(inexact, even))));
}
inline __m128 once_rounded(__m128 a, __m128 b, __m128 c) {
    const auto high = [](__m128 x) { return _mm_cvtps_pd(_mm_movehl_ps(x, x)); };
    const __m128d p = _mm_mul_pd(_mm_cvtps_pd(a), _mm_cvtps_pd(b)), q = _mm_mul_pd(high(a), high(b)), z = _mm_cvtps_pd(c), w = high(c);
    const __m128d s = _mm_add_pd(p, z), t = _mm_add_pd(q, w);
    // The plain sum rounds to the same float unless it lies half way between two floats or below the smallest normal one.
    const __m128i low = pi(_mm_shuffle_ps(_mm_castpd_ps(s), _mm_castpd_ps(t), _MM_SHUFFLE(2, 0, 2, 0)));
    const __m128i top = _mm_and_si128(pi(_mm_shuffle_ps(_mm_castpd_ps(s), _mm_castpd_ps(t), _MM_SHUFFLE(3, 1, 3, 1))), _mm_set1_epi32(0x7FFFFFFF));
    const __m128i half = _mm_cmpeq_epi32(_mm_and_si128(low, _mm_set1_epi32(0x1FFFFFFF)), _mm_set1_epi32(0x10000000));
    const __m128i tiny = _mm_andnot_si128(_mm_cmpeq_epi32(_mm_or_si128(top, low), _mm_setzero_si128()), _mm_cmplt_epi32(top, _mm_set1_epi32(0x38100000)));
    if (_mm_movemask_epi8(_mm_or_si128(half, tiny))) return _mm_movelh_ps(_mm_cvtpd_ps(sum_to_odd(p, z)), _mm_cvtpd_ps(sum_to_odd(q, w)));
    return _mm_movelh_ps(_mm_cvtpd_ps(s), _mm_cvtpd_ps(t));
}
inline __m128 fmadd(__m128 a, __m128 b, __m128 c) { return has_fma3 ? _mm_fmadd_ps(a, b, c) : once_rounded(a, b, c); }

inline float f(std::uint32_t w) { return std::bit_cast<float>(w); }
inline std::uint32_t u(float x) { return std::bit_cast<std::uint32_t>(x); }
inline std::uint32_t flush(std::uint32_t w) { return (w & 0x7F800000u) == 0 ? w & 0x80000000u : w; }
inline float vf(std::uint32_t w) { return f(flush(w)); }
inline bool nan(float x) { return (u(x) & 0x7FFFFFFFu) > 0x7F800000u; }
inline float fmadd(float a, float b, float c) { return _mm_cvtss_f32(fmadd(_mm_set_ss(a), _mm_set_ss(b), _mm_set_ss(c))); }

// One lane (scalar). `B` is the backend (Binary32Ops + negative_multiply_subtract) for NaN operands.
template <class B> struct Scalar {
    const B& b;
    float add(float x, float y) const { return nan(x) || nan(y) ? b.vector.add(x, y) : f(flush(u(vf(u(x)) + vf(u(y))))); }
    float multiply(float x, float y) const { return nan(x) || nan(y) ? b.vector.multiply(x, y) : f(flush(u(vf(u(x)) * vf(u(y))))); }
    float fused(float x, float y, float z) const {
        return nan(x) || nan(y) || nan(z) ? b.vector.fused_multiply_add(x, y, z) : f(flush(u(fmadd(vf(u(x)), vf(u(y)), vf(u(z))))));
    }
    float nmsub(float x, float y, float z) const {
        return nan(x) || nan(y) || nan(z) ? b.negative_multiply_subtract(x, y, z) : f(flush(u(-fmadd(vf(u(x)), vf(u(y)), -vf(u(z))))));
    }
};

// Four lanes. Words in, words out (VectorWords = std::array<std::uint32_t, 4>).
inline __m128i load(const VectorWords& v) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(v.data())); }
inline VectorWords store(__m128i x) { VectorWords r; _mm_storeu_si128(reinterpret_cast<__m128i*>(r.data()), x); return r; }
inline __m128i flush4(__m128i w) { // lanes with a zero exponent keep only their sign
    const __m128i zero_exponent = _mm_cmpeq_epi32(_mm_and_si128(w, _mm_set1_epi32(0x7F800000)), _mm_setzero_si128());
    return _mm_andnot_si128(_mm_and_si128(zero_exponent, _mm_set1_epi32(0x7FFFFFFF)), w);
}
inline bool any_nan(__m128i w) { // |lane| > +inf as integers
    return _mm_movemask_epi8(_mm_cmpgt_epi32(_mm_and_si128(w, _mm_set1_epi32(0x7FFFFFFF)), _mm_set1_epi32(0x7F800000))) != 0;
}
inline __m128i sign4() { return _mm_set1_epi32(static_cast<int>(0x80000000u)); }

// A solver row with every value in a register (contact_solver.cpp's contact rows).
namespace kernel {
// +0 the compiler cannot see as a constant: with a literal zero vector MSVC folds 0 + x to x and fma(a, b, 0) to a * b, which is
// wrong for a -0 operand / product (IEEE: +0 + -0 = +0).
inline __m128 opaque_zero() {
    static volatile int zero_bits = 0;
    return _mm_castsi128_ps(_mm_set1_epi32(zero_bits));
}
struct Row {
    __m128i nan = _mm_setzero_si128();
    __m128 zero = opaque_zero();
    static __m128 flush(__m128 x) { return ps(flush4(pi(x))); }
    void note(__m128 x) { nan = _mm_or_si128(nan, _mm_cmpgt_epi32(_mm_and_si128(pi(x), _mm_set1_epi32(0x7FFFFFFF)), _mm_set1_epi32(0x7F800000))); }
    __m128 raw(const std::uint32_t* w) { const __m128 x = _mm_loadu_ps(reinterpret_cast<const float*>(w)); note(x); return x; }
    __m128 load(const std::uint32_t* w) { return flush(raw(w)); }
    __m128 add(__m128 a, __m128 b) { const __m128 r = flush(_mm_add_ps(a, b)); note(r); return r; }
    // Sign flips as integer xor (as SimdOp): a float negation next to an FMA may be folded into vfnmadd / vfmsub by the compiler,
    // and -round(a*b - c) is -0 where round(-a*b + c) is +0 on an exact cancellation.
    static __m128 negate(__m128 x) { return ps(_mm_xor_si128(pi(x), sign4())); }
    __m128 sub(__m128 a, __m128 b) { return add(a, negate(b)); } // add(a, -b)
    __m128 madd(__m128 a, __m128 b, __m128 c) { const __m128 r = flush(fmadd(a, b, c)); note(r); return r; }
    __m128 nmsub(__m128 a, __m128 b, __m128 c) { // -fma(a, b, -c)
        const __m128 r = flush(negate(fmadd(a, b, negate(c))));
        note(r);
        return r;
    }
    template <class... X> bool clean(X...) const { return _mm_movemask_epi8(nan) == 0; } // every step noted its own
};
// Row's steps on a processor with FMA3 (has_fma3) under MXCSR flush to zero + denormals are zero (quick_mxcsr): it flushes, no step has to. The one result it flushes and
// flush() would not (a hair below the smallest normal, rounded up to it) raises the underflow flag like every other. A NaN carries through every
// step to the row's results, so clean() looks at those (and at what is only compared), not at each step.
struct QuickRow {
    __m128 zero = opaque_zero();
    static __m128 load(const std::uint32_t* w) { return _mm_loadu_ps(reinterpret_cast<const float*>(w)); }
    static __m128 add(__m128 a, __m128 b) { return _mm_add_ps(a, b); }
    static __m128 sub(__m128 a, __m128 b) { return _mm_add_ps(a, Row::negate(b)); }
    static __m128 madd(__m128 a, __m128 b, __m128 c) { return _mm_fmadd_ps(a, b, c); }
    static __m128 nmsub(__m128 a, __m128 b, __m128 c) { return Row::negate(_mm_fmadd_ps(a, b, Row::negate(c))); }
    template <class... X> static bool clean(X... x) {
        __m128 nan = _mm_setzero_ps();
        ((nan = _mm_or_ps(nan, _mm_cmpunord_ps(x, x))), ...);
        return _mm_movemask_ps(nan) == 0 && !(_mm_getcsr() & _MM_EXCEPT_UNDERFLOW);
    }
};
inline unsigned quick_mxcsr(unsigned usual) { return (usual & ~_MM_EXCEPT_MASK) | _MM_FLUSH_ZERO_ON | _MM_DENORMALS_ZERO_ON; }
inline __m128 zxy(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 1, 0, 2)); } // {z, x, y, w}
inline __m128 yzx(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(3, 0, 2, 1)); } // {y, z, x, w}
template <int L> __m128 splat(__m128 v) { return _mm_shuffle_ps(v, v, _MM_SHUFFLE(L, L, L, L)); }
inline void store(std::uint32_t* w, __m128 v) { _mm_storeu_ps(reinterpret_cast<float*>(w), v); }
} // namespace kernel
} // namespace skate3::research::fast
