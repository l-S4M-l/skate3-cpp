// HOST performance (research/PERFORMANCE.md): whether the solvers' inline reference lane operations may run (vmx_reference_fast.hpp).
#include "vmx_reference_fast.hpp"
#include "skate3/joint_solver.hpp"
#include <intrin.h>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <string_view>

namespace skate3::research {
namespace {
bool cpu_has_fma3() {
    int r[4]{};
    __cpuid(r, 0);
    if (r[0] < 1) return false;
    __cpuid(r, 1);
    const bool fma = (r[2] >> 12) & 1, osxsave = (r[2] >> 27) & 1, avx = (r[2] >> 28) & 1;
    if (!fma || !osxsave || !avx) return false;
    return (_xgetbv(0) & 6) == 6; // the OS saves XMM and YMM state (VEX-encoded instructions usable)
}
bool cpu_has_sse41() {
    int r[4]{};
    __cpuid(r, 1);
    return ((r[2] >> 9) & 1) && ((r[2] >> 19) & 1); // SSSE3, SSE4.1
}
bool env_is(const char* name, std::string_view value) {
    char* v = nullptr;
    std::size_t n = 0;
    const bool is = _dupenv_s(&v, &n, name) == 0 && v && std::string_view(v) == value;
    std::free(v);
    return is;
}
bool start_fma3() {
    if (env_is("SKATE3_TEST_NO_FMA3", "1")) _set_FMA3_enable(0); // test aid: this processor as one without FMA3, the C library's functions too
    else if (cpu_has_fma3()) return true;
    return false;
}
std::atomic<bool>& wanted() {
    static std::atomic<bool> w{!env_is("SKATE3_SOLVER_FAST", "0")};
    return w;
}
} // namespace

bool fast::has_fma3 = start_fma3();

bool fast::active() {
    static const bool hardware = cpu_has_sse41();
    return hardware && wanted().load(std::memory_order_relaxed);
}
void set_reference_fast_path(bool enabled) { wanted().store(enabled, std::memory_order_relaxed); }
bool reference_fast_path_active() { return fast::active(); }
} // namespace skate3::research

#ifndef _DLL
// ==== old processors ==== the playtest exe's std::fma on floats (hundreds of calls): the linker takes this one before the built-in C library's, which
// without FMA3 is software and many times slower. The same bits. A build on the shared C library (preset `game`) cannot replace it and keeps that one.
#pragma function(fmaf)
extern "C" float __cdecl fmaf(float a, float b, float c) { return skate3::research::fast::fmadd(a, b, c); }
#endif
