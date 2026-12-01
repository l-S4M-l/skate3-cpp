#pragma once
// HOST performance (research/PERFORMANCE.md): inline forms of reference_vmx_math.cpp's lane operations for the solver passes.
// The reference backend reaches every VMX lane through a function pointer and the CRT's fmaf; these do the same IEEE single
// operations on the same (flushed) operands in the same order, so each lane's bits are identical:
// - add / multiply: flush(vf(a) op vf(b)); IEEE add and multiply are commutative for non-NaN operands.
// - fused / nmsub: flush(fma(vf(a), vf(b), vf(c))) and flush(-fma(vf(a), vf(b), -vf(c))); the FMA3 instruction rounds a fused
//   multiply-add exactly as IEEE 754 requires, as does the CRT's fmaf (checked: 125M cases, research/PERFORMANCE.md).
// - min / max: (flush(a) < flush(b)) ? flush(a) : flush(b) is SSE minps(flush(a), flush(b)) lane for lane (NaN -> second).
// Any NaN operand of an arithmetic op goes to the backend's own function (NaN payload rules depend on instruction forms).
// Without FMA3 (or with the fast path switched off) the solvers keep the per-lane backend calls.
#include "skate3/physics_probe.hpp"
#include <immintrin.h>
#include <bit>
#include <cmath>
#include <cstdint>

namespace skate3::research::fast {
// True when the CPU has FMA3 + AVX with OS-saved YMM state and the fast path is not switched off (SKATE3_SOLVER_FAST=0 or
// set_reference_fast_path(false)). vmx_reference_fast.cpp.
bool active();

inline float f(std::uint32_t w) { return std::bit_cast<float>(w); }
inline std::uint32_t u(float x) { return std::bit_cast<std::uint32_t>(x); }
inline std::uint32_t flush(std::uint32_t w) { return (w & 0x7F800000u) == 0 ? w & 0x80000000u : w; }
inline float vf(std::uint32_t w) { return f(flush(w)); }
inline bool nan(float x) { return (u(x) & 0x7FFFFFFFu) > 0x7F800000u; }
inline float fma3(float a, float b, float c) { return _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(a), _mm_set_ss(b), _mm_set_ss(c))); }

// One lane (scalar). `B` is the backend (Binary32Ops + negative_multiply_subtract) for NaN operands.
template <class B> struct Scalar {
    const B& b;
    float add(float x, float y) const { return nan(x) || nan(y) ? b.vector.add(x, y) : f(flush(u(vf(u(x)) + vf(u(y))))); }
    float multiply(float x, float y) const { return nan(x) || nan(y) ? b.vector.multiply(x, y) : f(flush(u(vf(u(x)) * vf(u(y))))); }
    float fused(float x, float y, float z) const {
        return nan(x) || nan(y) || nan(z) ? b.vector.fused_multiply_add(x, y, z) : f(flush(u(fma3(vf(u(x)), vf(u(y)), vf(u(z))))));
    }
    float nmsub(float x, float y, float z) const {
        return nan(x) || nan(y) || nan(z) ? b.negative_multiply_subtract(x, y, z) : f(flush(u(-fma3(vf(u(x)), vf(u(y)), -vf(u(z))))));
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
inline __m128 ps(__m128i x) { return _mm_castsi128_ps(x); }
inline __m128i pi(__m128 x) { return _mm_castps_si128(x); }
} // namespace skate3::research::fast
