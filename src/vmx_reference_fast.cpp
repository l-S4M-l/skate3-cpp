// HOST performance (research/PERFORMANCE.md): whether the solvers' inline reference lane operations may run (vmx_reference_fast.hpp).
#include "vmx_reference_fast.hpp"
#include "skate3/joint_solver.hpp"
#include <intrin.h>
#include <atomic>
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
bool env_allows() {
    char* v = nullptr;
    std::size_t n = 0;
    const bool off = _dupenv_s(&v, &n, "SKATE3_SOLVER_FAST") == 0 && v && std::string_view(v) == "0";
    std::free(v);
    return !off;
}
std::atomic<bool>& wanted() {
    static std::atomic<bool> w{env_allows()};
    return w;
}
} // namespace

bool fast::active() {
    static const bool hardware = cpu_has_fma3();
    return hardware && wanted().load(std::memory_order_relaxed);
}
void set_reference_fast_path(bool enabled) { wanted().store(enabled, std::memory_order_relaxed); }
bool reference_fast_path_active() { return fast::active(); }
} // namespace skate3::research
