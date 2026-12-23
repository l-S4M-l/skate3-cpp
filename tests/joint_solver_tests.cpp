// Horus joint pass candidate tests. Analytic oracles below are independent of
// the Rust reference; the corpus commands feed tools/compare_joint_reference.
#include "skate3/joint_solver.hpp"
#include "skate3/contact_solver.hpp"
#include "../src/vmx_reference_fast.hpp"
#include <random>
#include <bit>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace skate3;
using namespace skate3::research;
unsigned checks = 0;
void require(bool ok, const char* why) { ++checks; if (!ok) throw std::runtime_error(why); }
template<class F> void rejects(F action, const char* why) {
    bool caught = false; try { action(); } catch (const std::exception&) { caught = true; } require(caught, why);
}
std::uint32_t u(float x) { return std::bit_cast<std::uint32_t>(x); }
float f(std::uint32_t x) { return std::bit_cast<float>(x); }
void col(JointWords& j, unsigned byte, float x, float y, float z, float w = 0) { j[byte/4] = u(x); j[byte/4+1] = u(y); j[byte/4+2] = u(z); j[byte/4+3] = u(w); }
void rcol(ReactionWords& r, unsigned byte, float x, float y, float z) { r[byte/4] = u(x); r[byte/4+1] = u(y); r[byte/4+2] = u(z); }
bool is3(const std::uint32_t* w, float x, float y, float z) { return f(w[0]) == x && f(w[1]) == y && f(w[2]) == z; }

// Point joint: identity linear projection and impulse axes, unit inverse masses.
JointWords point_joint(float low = 0, float high = 0) {
    JointWords j{};
    col(j, 64, 1, 0, 0); col(j, 96, 0, 1, 0); col(j, 128, 0, 0, 1);
    col(j, 160, low, low, low); col(j, 176, high, high, high);
    col(j, 192, 1, 0, 0); col(j, 208, 0, 1, 0); col(j, 224, 0, 0, 1);
    col(j, 288, 0, 0, 0, 1); col(j, 336, 0, 0, 0, 1); // inverse masses in W, zero inertia
    return j;
}

void analytic(JointOps ops) {
    {   // Equality (zero limits): impulse = candidate = relative point velocity.
        auto j = point_joint(); ReactionWords a{}, b{};
        rcol(b, 0, 1, 0, 0);
        const auto t = joint_iteration_candidate(j, a, b, ops);
        require(is3(t.relative_point.data(), 1, 0, 0) && is3(j.data() + 8, 1, 0, 0), "Linear accumulator = relative point velocity");
        require(is3(a.data(), 1, 0, 0) && is3(b.data(), 0, 0, 0), "Impulse moves A by +J/mA and B by -J/mB");
    }
    {   // Two-sided window: low=-0.5, high=+0.5 is a dead zone.
        auto j = point_joint(-0.5f, 0.5f); ReactionWords a{}, b{};
        rcol(b, 0, 0.25f, 0, 0);
        joint_iteration_candidate(j, a, b, ops);
        require(is3(j.data() + 8, 0, 0, 0) && is3(a.data(), 0, 0, 0), "Error inside the window gives no correction");
        rcol(b, 0, 1, 0, 0);
        joint_iteration_candidate(j, a, b, ops);
        require(is3(j.data() + 8, 0.5f, 0, 0) && is3(a.data(), 0.5f, 0, 0), "max(low+c,0) + min(high+c,0)");
    }
    {   // Point velocity includes w x arm (82AE2C2C..2C98).
        auto j = point_joint(); ReactionWords a{}, b{};
        col(j, 0, 0, 1, 0);          // arm A
        rcol(a, 32, 0, 0, 1);        // angular A
        const auto t = joint_iteration_candidate(j, a, b, ops);
        require(is3(t.point_a.data(), -1, 0, 0), "w x arm: (0,0,1) x (0,1,0) = (-1,0,0)");
    }
    {   // Torque = angular impulse + arm x J, applied through the inertia columns.
        auto j = point_joint(); ReactionWords a{}, b{};
        col(j, 0, 0, 1, 0);                                     // arm A
        col(j, 288, 1, 0, 0, 1); col(j, 304, 0, 1, 0); col(j, 320, 0, 0, 1); // A inertia identity
        rcol(b, 0, 1, 0, 0);
        const auto t = joint_iteration_candidate(j, a, b, ops);
        require(is3(t.torque_a.data(), 0, 0, -1) && is3(a.data() + 8, 0, 0, -1), "Torque (0,1,0) x (1,0,0) = (0,0,-1)");
    }
    std::vector<ReactionWords> r(2);
    std::vector<JointConstraint> same{{point_joint(), 0, 0}};
    rejects([&] { solve_joint_pass(same, r, ops); }, "Self-bound joint rejected");
    JointOps missing = ops; missing.vector_min = nullptr;
    rejects([&] { auto j = point_joint(); ReactionWords a{}, b{}; joint_iteration_candidate(j, a, b, missing); }, "Incomplete backend rejected");
}

// Drive row: identity projections/axes, softness W = 1 on the accumulators,
// symmetric limits (W lanes of +96/+112/+160 linear, +128/+144/+176 angular).
DriveWords drive_row(float limit, float target_x = 0) {
    DriveWords d = point_joint();
    col(d, 32, 0, 0, 0, 1); col(d, 48, 0, 0, 0, 1);                   // softness in W
    col(d, 64, 1, 0, 0); col(d, 96, 0, 1, 0, limit); col(d, 128, 0, 0, 1, limit);
    col(d, 112, 0, 0, 0, limit); col(d, 144, 0, 0, 0, limit);
    col(d, 160, target_x, 0, 0, limit); col(d, 176, 0, 0, 0, limit);
    return d;
}
void drives(JointOps ops) {
    {   auto d = drive_row(10); ReactionWords a{}, b{};
        rcol(b, 0, 1, 0, 0);
        const auto t = drive_iteration_candidate(d, a, b, ops);
        require(is3(t.linear_candidate.data(), 1, 0, 0) && is3(d.data() + 8, 1, 0, 0) && f(d[11]) == 1.f,
                "Candidate = response * softness + target; accumulator keeps old W");
        require(is3(a.data(), 1, 0, 0) && is3(b.data(), 0, 0, 0), "Drive impulse applied like a joint");
    }
    {   auto d = drive_row(0.5f); ReactionWords a{}, b{};
        rcol(b, 0, 2, -3, 0);
        const auto t = drive_iteration_candidate(d, a, b, ops);
        require(is3(t.linear_impulse.data(), 0.5f, -0.5f, 0), "Symmetric clamp max(min(c, lim), -lim)");
    }
    {   auto d = drive_row(10, 0.25f); ReactionWords a{}, b{};
        const auto t = drive_iteration_candidate(d, a, b, ops);
        require(is3(t.linear_impulse.data(), 0.25f, 0, 0), "Target at +160 drives with no relative motion");
    }
}

// --- differential corpus (SK3JNT01): joint[96], A[16], B[16] in; same out ---
constexpr unsigned words_per_case = 128;
struct Rng { std::uint32_t s; std::uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float unit() { return static_cast<float>(next() >> 8) / 16777216.f; } };
void put(std::vector<std::uint8_t>& b, std::uint32_t w) { for (int i = 3; i >= 0; --i) b.push_back(static_cast<std::uint8_t>(w >> (8 * i))); }
std::uint32_t get(const std::vector<std::uint8_t>& b, std::size_t at) {
    return (std::uint32_t(b[at]) << 24) | (std::uint32_t(b[at + 1]) << 16) | (std::uint32_t(b[at + 2]) << 8) | b[at + 3];
}
std::vector<std::uint8_t> header(std::uint32_t n) {
    std::vector<std::uint8_t> b = {'S','K','3','J','N','T','0','1'};
    for (unsigned i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(n >> (8 * i)));
    return b;
}
std::vector<std::uint8_t> corpus() {
    Rng r{0x10147u}; constexpr std::uint32_t n = 1024; auto out = header(n);
    for (std::uint32_t c = 0; c < n; ++c) {
        for (unsigned i = 0; i < words_per_case; ++i) {
            float v;
            switch (r.next() % 4) {
            case 0: v = static_cast<float>(static_cast<int>(r.next() % 33) - 16) * 0.125f; break; // dyadic
            case 1: v = (r.unit() - 0.5f) * 4.f; break;
            case 2: v = 0.f; break;
            default: v = f((r.next() & 0x807FFFFF) | ((120u + r.next() % 10) << 23)); break;
            }
            // Reaction pointer words (+12, +28) are opaque; keep them as integers.
            put(out, (i == 3 || i == 7) ? r.next() : u(v));
        }
    }
    return out;
}
std::vector<std::uint8_t> evaluate(const std::vector<std::uint8_t>& in, JointOps ops, bool drive) {
    if (in.size() < 12 || std::memcmp(in.data(), "SK3JNT01", 8) != 0) throw std::runtime_error("Bad joint corpus header");
    const std::uint32_t n = in[8] | (in[9] << 8) | (in[10] << 16) | (std::uint32_t(in[11]) << 24);
    if (in.size() != 12 + std::size_t(n) * words_per_case * 4) throw std::runtime_error("Bad joint corpus length");
    auto out = header(n);
    for (std::uint32_t c = 0; c < n; ++c) {
        JointWords j; ReactionWords a, b;
        const std::size_t base = 12 + std::size_t(c) * words_per_case * 4;
        for (unsigned i = 0; i < 96; ++i) j[i] = get(in, base + i * 4);
        for (unsigned i = 0; i < 16; ++i) { a[i] = get(in, base + (96 + i) * 4); b[i] = get(in, base + (112 + i) * 4); }
        if (drive) drive_iteration_candidate(j, a, b, ops); else joint_iteration_candidate(j, a, b, ops);
        for (auto w : j) put(out, w);
        for (auto w : a) put(out, w);
        for (auto w : b) put(out, w);
    }
    return out;
}
std::vector<std::uint8_t> read_file(const std::string& p) {
    std::ifstream file(p, std::ios::binary); if (!file) throw std::runtime_error("Cannot read " + p);
    return {std::istreambuf_iterator<char>(file), {}};
}
void write_new(const std::string& p, const std::vector<std::uint8_t>& bytes) {
    if (std::filesystem::exists(p)) throw std::runtime_error("Refusing existing output file");
    std::ofstream file(p, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}
} // namespace

// ==== old processors ==== the multiply-add for processors without FMA3 against the instruction: random bits, near cancellations and ties, every
// pair and triple of the special values.
void once_rounded_identical() {
    std::mt19937_64 g(0x0FFA3ull);
    const std::array<std::uint32_t, 18> special{0, 0x80000000u, 1, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x00800000u, 0x80800000u, 0x3F800000u,
                                                0xBF800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x33800000u, 0xB3800000u, 0x3F800001u};
    const auto same = [&](const VectorWords& a, const VectorWords& b, const VectorWords& c) {
        const auto x = fast::ps(fast::load(a)), y = fast::ps(fast::load(b)), z = fast::ps(fast::load(c));
        const auto want = fast::store(fast::pi(_mm_fmadd_ps(x, y, z))), got = fast::store(fast::pi(fast::once_rounded(x, y, z)));
        for (std::size_t k = 0; k < 4; ++k)
            if (want[k] != got[k] && !(fast::nan(f(want[k])) && fast::nan(f(got[k])))) return false;
        return true;
    };
    for (const auto a : special) for (const auto b : special) for (const auto c : special)
        require(same({a, b, c, a}, {b, c, a, c}, {c, a, b, b}), "once_rounded: special values");
    for (int trial = 0; trial < 3000000; ++trial) {
        VectorWords a{}, b{}, c{};
        for (std::size_t k = 0; k < 4; ++k) {
            const auto v = g(), n = g();
            a[k] = static_cast<std::uint32_t>(v); b[k] = static_cast<std::uint32_t>(v >> 32); c[k] = static_cast<std::uint32_t>(n);
            if (k == 0) continue;                                                              // any bits
            a[k] = (a[k] & 0x80FFFFFFu) | 0x3F000000u; b[k] = (b[k] & 0x807FFFFFu) | 0x3F800000u;
            if (k < 3) c[k] = u(-f(a[k]) * f(b[k])) + static_cast<std::uint32_t>(n >> 60) - 8u; // all but cancels
            else c[k] = (c[k] & 0x807FFFFFu) | (static_cast<std::uint32_t>(90 + (n >> 32) % 64) << 23);
        }
        require(same(a, b, c), "once_rounded: the instruction's bits");
    }
    std::cout << "the multiply-add without FMA3 has the instruction's bits\n";
}

// HOST performance (research/PERFORMANCE.md): the reference passes' inline SSE / FMA3 path must give the same words as the per-lane
// backend calls. Random rows over normal values, zeros, denormals (flushed), infinities and NaNs (the fallback), several rows per pass
// sharing reactions (later rows see earlier writes).
void fast_path_identical() {
    if (!reference_fast_path_active()) { std::cout << "fast path unavailable (no SSE4.1): identity check skipped\n"; return; }
    std::mt19937_64 g(0x5EEDF00Dull);
    const auto word = [&](unsigned special_per_1000) -> std::uint32_t {
        const std::uint32_t r = static_cast<std::uint32_t>(g());
        const unsigned pick = static_cast<unsigned>(g() % 1000);
        if (pick < special_per_1000) {
            switch (g() % 6) {
            case 0: return r & 0x807FFFFFu;                       // denormal / zero
            case 1: return r & 0x80000000u;                       // signed zero
            case 2: return (r & 0x80000000u) | 0x7F800000u;       // infinity
            case 3: return 0x7F800000u | (r & 0x807FFFFFu) | 1u;  // NaN
            case 4: return 0x00800000u | (r & 0x807FFFFFu);       // smallest normals
            default: return r;                                    // any bits
            }
        }
        const std::uint32_t e = 112 + (r >> 9) % 30;              // 2^-15 .. 2^14
        return (r & 0x807FFFFFu) | (e << 23);
    };
    std::size_t compared = 0;
    for (int trial = 0; trial < 6000; ++trial) {
        const unsigned special = trial % 3 == 0 ? 0u : trial % 3 == 1 ? 20u : 200u;
        std::vector<ReactionWords> reactions(5);
        for (auto& r : reactions) for (auto& w : r) w = word(special);
        std::vector<JointConstraint> joints(4);
        std::vector<ContactConstraint> contacts(3);
        for (auto& c : joints) {
            for (auto& w : c.words) w = word(special);
            c.reaction_a = g() % 5; do c.reaction_b = g() % 5; while (c.reaction_b == c.reaction_a);
        }
        for (auto& c : contacts) {
            for (auto& w : c.words) w = word(special);
            c.reaction_a = g() % 5; do c.reaction_b = g() % 5; while (c.reaction_b == c.reaction_a);
        }
        for (int pass = 0; pass < 3; ++pass) {
            auto r_slow = reactions, r_fast = reactions;
            auto j_slow = joints, j_fast = joints;
            auto c_slow = contacts, c_fast = contacts;
            set_reference_fast_path(false);
            if (pass == 0) solve_joint_pass(j_slow, r_slow, reference_joint_candidate());
            else if (pass == 1) solve_drive_pass(j_slow, r_slow, reference_joint_candidate());
            else solve_contact_pass(c_slow, r_slow, reference_contact_candidate());
            set_reference_fast_path(true);
            if (pass == 0) solve_joint_pass(j_fast, r_fast, reference_joint_candidate());
            else if (pass == 1) solve_drive_pass(j_fast, r_fast, reference_joint_candidate());
            else solve_contact_pass(c_fast, r_fast, reference_contact_candidate());
            require(r_slow == r_fast, "fast reference pass: reaction words identical");
            for (std::size_t k = 0; k < joints.size(); ++k) require(j_slow[k].words == j_fast[k].words, "fast reference pass: joint / drive words identical");
            for (std::size_t k = 0; k < contacts.size(); ++k) require(c_slow[k].words == c_fast[k].words, "fast reference pass: contact words identical");
            compared += reactions.size() * 16 + (pass < 2 ? joints.size() * 96 : contacts.size() * 64);
        }
    }
    std::cout << "fast reference passes identical to the per-lane backend: " << compared << " words\n";
}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc > 1 ? argv[1] : "";
        if (mode == "--export-corpus" && argc == 3) { write_new(argv[2], corpus()); return 0; }
        const bool drive = argc == 5 && std::string(argv[4]) == "--drive";
        if (mode == "--evaluate-corpus" && (argc == 4 || drive)) { write_new(argv[3], evaluate(read_file(argv[2]), reference_joint_candidate(), drive)); return 0; }
        if (mode == "--evaluate-corpus-rust-policy" && (argc == 4 || drive)) { write_new(argv[3], evaluate(read_file(argv[2]), rust_policy_joint_candidate(), drive)); return 0; }
        if (argc != 1) { std::cerr << "Usage: skate3_joint_tests [--export-corpus NEW | --evaluate-corpus[-rust-policy] IN NEW]\n"; return 2; }
        analytic(reference_joint_candidate()); analytic(rust_policy_joint_candidate());
        drives(reference_joint_candidate()); drives(rust_policy_joint_candidate());
        if (!fast::has_fma3) std::cout << "no FMA3: the C library's own fmaf differs in NaNs and signs of zero, identity checks skipped\n";
        else {
            once_rounded_identical();
            fast_path_identical();
            fast::has_fma3 = false; // as on a processor without FMA3
            fast_path_identical();
        }
        std::cout << "PASS " << checks << " joint/drive-pass checks (synthetic; not Xbox captures)\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL " << e.what() << '\n'; return 1; }
}
