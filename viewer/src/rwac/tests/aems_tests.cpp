// Tests for the AEMS / Csis port: C++ ports of skate2-audio `aems/{mod,interpret,player}.rs`, `csis.rs` and
// `formats/snr.rs` (Wispp's Skate 2 Rust port, GPL-3.0; license retained in
// docs/licenses/skate-audio-reference-GPL-3.0.txt). None of those Rust files has `#[cfg(test)]` tests, so
// everything here is port-side:
//   - BitGetter / file_info on hand-built headers;
//   - SndRandom and snd_sin against values printed by the Rust (`SndRandom::next_u32`, `snd_sin`);
//   - Csis on a hand-built MOIR file;
//   - a hand-built ABKC bank whose module runs the Csis states and a set of opcodes;
//   - with `audiofiles.big` as the first argument: the retail Common.abk + Sk8_Air_Flip_Tricks.abk (or with
//     `--all`, every .abk of audiofiles.big) loaded, resolved and instantiated, then driven for 900 mix
//     frames by the same deterministic sequence as the Rust reference harness; the text dump is written to
//     the second argument and, with a third argument, compared line by line with the Rust harness's dump.
//
// Plain main(); exits nonzero on any failure. Never plays audio (render_frame only computes buffers).
// Build (MSVC, from a scratch folder): cl /std:c++20 /EHsc /W4 /WX /permissive- /fp:strict /I viewer\src
//   /I assets\include viewer\src\rwac\tests\aems_tests.cpp assets\src\big_archive.cpp assets\src\zlib_inflate.cpp
// Run: aems_tests [--all] [<audiofiles.big> [<dump out> [<Rust dump to compare>]]]
#include "rwac/aems/aems.hpp"

#include "skate3/assets/big_archive.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace rwac = skate3::viewer::audio::rwac;
namespace aems = rwac::aems;
namespace csis = rwac::csis;

int failures = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        if (!(cond)) {                                                             \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);            \
            ++failures;                                                            \
        }                                                                          \
    } while (0)

#define CHECK_EQ(a, b)                                                                                            \
    do {                                                                                                          \
        const auto check_a_ = (a);                                                                                \
        const auto check_b_ = (b);                                                                                \
        if (!(check_a_ == check_b_)) {                                                                            \
            std::printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b,                      \
                        static_cast<long long>(check_a_), static_cast<long long>(check_b_));                      \
            ++failures;                                                                                           \
        }                                                                                                         \
    } while (0)

// A big-endian byte buffer that grows on write.
struct Buffer {
    std::vector<std::uint8_t> bytes;
    void reserve_to(std::size_t end) {
        if (bytes.size() < end) bytes.resize(end, 0);
    }
    void u8(std::size_t at, std::uint32_t v) {
        reserve_to(at + 1);
        bytes[at] = static_cast<std::uint8_t>(v);
    }
    void u16(std::size_t at, std::uint32_t v) {
        u8(at, v >> 8);
        u8(at + 1, v);
    }
    void u32(std::size_t at, std::uint32_t v) {
        u16(at, v >> 16);
        u16(at + 2, v & 0xFFFF);
    }
    void i32(std::size_t at, std::int32_t v) { u32(at, static_cast<std::uint32_t>(v)); }
    void f32(std::size_t at, float v) { u32(at, std::bit_cast<std::uint32_t>(v)); }
    void str(std::size_t at, const char* s) {
        for (std::size_t i = 0; s[i]; ++i) u8(at + i, static_cast<std::uint8_t>(s[i]));
        u8(at + std::strlen(s), 0);
    }
};

// Most significant bit first, as BitGetter reads.
struct BitWriter {
    std::vector<std::uint8_t> bytes;
    std::size_t position = 0;
    void put(std::uint32_t value, std::uint32_t count) {
        for (std::uint32_t i = 0; i < count; ++i) {
            const auto bit = (value >> (count - 1 - i)) & 1u;
            if ((position >> 3) >= bytes.size()) bytes.push_back(0);
            if (bit) bytes[position >> 3] = static_cast<std::uint8_t>(bytes[position >> 3] | (0x80u >> (position & 7)));
            ++position;
        }
    }
};

void bit_getter_and_file_info() {
    const std::vector<std::uint8_t> bytes{0xA5, 0x0F};
    rwac::BitGetter bits(bytes);
    CHECK_EQ(bits.get(4), 0xAu);
    CHECK_EQ(bits.get(4), 0x5u);
    CHECK_EQ(bits.get(3), 0u);
    CHECK_EQ(bits.get(5), 0xFu);
    CHECK_EQ(bits.position(), 16u);
    CHECK_EQ(bits.get(8), 0u); // past the end reads zeros
    CHECK_EQ(bits.position(), 24u);

    BitWriter w;
    w.put(0, 4);      // version
    w.put(3, 4);      // codec
    w.put(1, 6);      // channels - 1
    w.put(32000, 18); // rate
    w.put(5, 3);      // play type + loop
    w.put(123456, 29);
    const auto info = rwac::file_info(w.bytes);
    CHECK_EQ(info.codec, 3);
    CHECK_EQ(info.channels, 2);
    CHECK_EQ(info.sample_rate, 32000u);
    CHECK_EQ(info.num_samples, 123456u);
    std::vector<std::uint8_t> prefixed{'H', 0, 0, 0};
    prefixed.insert(prefixed.end(), w.bytes.begin(), w.bytes.end());
    CHECK(rwac::file_info(prefixed) == info);
}

// `SndRandom::default()` then 40 `next_u32()` calls, and `snd_sin` of a set of angles, as printed by the Rust
// (scratch harness linking skate2-audio).
void snd_random_and_sin_match_rust() {
    const std::uint32_t expected_random[40] = {
        0,       1,       7,       28,      84,      210,     462,     924,     1716,    3003,
        5005,    8008,    12376,   18564,   27132,   38760,   54264,   74613,   100947,  134596,
        177100,  230230,  296010,  376740,  475020,  593775,  736281,  906192,  1107568, 1344904,
        1623160, 1947792, 2324784, 2760681, 3262623, 3838380, 4496388, 5245786, 6096454, 7059052,
    };
    aems::SndRandom random;
    for (const auto expected : expected_random) CHECK_EQ(random.next_u32(), expected);

    const std::int32_t angles[] = {-1025, -513, -257, -256, -1, 0, 1, 64, 128, 255, 256, 257, 300,
                                   511,   512,  513,  700,  767, 768, 769, 1000, 1023, 1024, 2047, 123456};
    const std::int32_t expected_sin[] = {-402, 402, -65534, -65535, -402, 0, 402, 25079, 46340, 65534, 65535, 65534, 63162,
                                         402,  0,   -402,   -59913, -65534, -65535, -65534, -9616, -402, 0, -402, -25079};
    for (std::size_t i = 0; i < std::size(angles); ++i) CHECK_EQ(aems::snd_sin(angles[i]), expected_sin[i]);
}

// A MOIR file: `functions` 12-byte descriptors, `classes` 12-byte, `globals` 16-byte {?, value, name, crc}.
struct MoirDesc {
    const char* name;
    std::uint16_t crc;
    std::int32_t value;
};

std::vector<std::uint8_t> moir(std::uint16_t system_crc, const std::vector<MoirDesc>& functions,
                               const std::vector<MoirDesc>& classes, const std::vector<MoirDesc>& globals) {
    Buffer b;
    b.str(0, "MOIR");
    b.u16(0x0A, static_cast<std::uint32_t>(functions.size()));
    b.u16(0x0C, static_cast<std::uint32_t>(classes.size()));
    b.u16(0x0E, static_cast<std::uint32_t>(globals.size()));
    b.u16(0x10, system_crc);
    std::size_t at = 40;
    std::size_t names = 40 + 12 * (functions.size() + classes.size()) + 16 * globals.size();
    for (const auto* list : {&functions, &classes}) {
        for (const auto& d : *list) {
            b.u32(at + 4, static_cast<std::uint32_t>(names));
            b.u16(at + 8, d.crc);
            b.str(names, d.name);
            names += std::strlen(d.name) + 1;
            at += 12;
        }
    }
    for (const auto& d : globals) {
        b.i32(at + 4, d.value);
        b.u32(at + 8, static_cast<std::uint32_t>(names));
        b.u16(at + 12, d.crc);
        b.str(names, d.name);
        names += std::strlen(d.name) + 1;
        at += 16;
    }
    return b.bytes;
}

void csis_handles_and_clients() {
    csis::Csis registry;
    const auto first = moir(0x1111, {{"fn_a", 0x2A01, 0}, {"fn_b", 0x2A02, 0}}, {{"cls", 0x3C01, 0}}, {{"glob", 0x6001, 77}});
    CHECK(registry.subscribe("first.csi", first) == std::optional<std::size_t>{0});
    CHECK_EQ(registry.descs.size(), 4u);
    // Keys 1..4 in descriptor order; key word = crc << 16 | key.
    CHECK_EQ(registry.descs[0].key_word, static_cast<std::int32_t>(0x2A010001u));
    CHECK_EQ(registry.descs[3].key_word, static_cast<std::int32_t>(0x60010004u));
    CHECK_EQ(registry.descs[3].value, 77);
    CHECK(registry.descs[2].kind == csis::DescKind::Class);
    CHECK(!registry.subscribe("bad", std::vector<std::uint8_t>{'M', 'O', 'I', 'X', 0, 0}));

    // A second system with a class of the same name: lookups by name find the newest (head) system.
    const auto second = moir(0x2222, {}, {{"cls", 0x3C02, 0}}, {});
    CHECK(registry.subscribe("second.csi", second) == std::optional<std::size_t>{1});
    CHECK_EQ(registry.descs[4].key_word, static_cast<std::int32_t>(0x3C020005u));
    const auto found = registry.find(csis::DescKind::Class, "cls");
    CHECK(found && found->first == 0x2222 && found->second == static_cast<std::int16_t>(0x3C02));
    const auto found_in = registry.find_in("first.csi", csis::DescKind::Class, "cls");
    CHECK(found_in && found_in->first == 0x1111 && found_in->second == static_cast<std::int16_t>(0x3C01));
    CHECK(registry.has_system("second.csi"));
    CHECK(!registry.has_system("third.csi"));

    // SetHandle: CRC-matching systems first, then any; descriptor on CRC and name.
    csis::Handle handle;
    CHECK_EQ(registry.set_handle(handle, csis::DescKind::Class, {"cls", 0x1111, static_cast<std::int16_t>(0x3C01)}), csis::OK);
    CHECK_EQ(handle.private_, 3u);
    CHECK_EQ(registry.set_handle(handle, csis::DescKind::Class, {"cls", 0x7777, static_cast<std::int16_t>(0x3C01)}), csis::OK);
    CHECK_EQ(handle.private_, 3u);
    CHECK_EQ(registry.set_handle(handle, csis::DescKind::Class, {"cls", 0x1111, 0x1234}), csis::ERROR_NOTFOUND);
    CHECK_EQ(handle.private_, 3u); // unchanged on failure

    // validate: negative key passes through, unbound -6, stale -3 (and the handle is cleared).
    csis::Handle negative{5, -4};
    CHECK_EQ(registry.validate(negative).error, -4);
    csis::Handle unbound{0, 12};
    CHECK_EQ(registry.validate(unbound).error, csis::ERROR_UNBOUND);
    csis::Handle stale{3, 12345};
    CHECK_EQ(registry.validate(stale).error, csis::ERROR_STALE);
    CHECK(stale == (csis::Handle{0, csis::ERROR_STALE}));
    csis::Handle out_of_range{99, 1};
    CHECK_EQ(registry.validate(out_of_range).error, csis::ERROR_STALE);
    CHECK(registry.validate(handle).desc == std::optional<std::size_t>{2});
    // A descriptor CRC with the high bit set makes a negative key word, which validate reports as its error
    // (as the Rust has it).
    csis::Csis high;
    CHECK(high.subscribe("h", moir(0x5555, {{"f", 0x8001, 0}}, {}, {})).has_value());
    csis::Handle high_handle;
    CHECK_EQ(high.set_handle(high_handle, csis::DescKind::Function, {"f", 0x5555, static_cast<std::int16_t>(0x8001)}), csis::OK);
    CHECK_EQ(high.validate(high_handle).error, static_cast<std::int32_t>(0x80010001u));

    // Clients: head insertion, removal of the first equal one.
    csis::Handle function{1, registry.descs[0].key_word};
    CHECK_EQ(registry.subscribe_client(function, csis::client::Function{1, 0x40}), csis::OK);
    CHECK_EQ(registry.subscribe_client(function, csis::client::Function{2, 0x40}), csis::OK);
    CHECK((registry.descs[0].clients.front() == csis::Client{csis::client::Function{2, 0x40}}));
    CHECK_EQ(registry.unsubscribe_client(function, csis::client::Function{2, 0x40}), csis::OK);
    CHECK_EQ(registry.descs[0].clients.size(), 1u);
    CHECK_EQ(registry.unsubscribe_client(unbound, csis::client::Function{1, 0x40}), csis::ERROR_UNBOUND);

    // Class arena: slots reused, refcounts from the subscriptions, freed at zero.
    const auto a = registry.alloc_class(2);
    const auto b = registry.alloc_class(2);
    CHECK_EQ(a, 1u);
    CHECK_EQ(b, 2u);
    registry.subscribe_class(a, csis::client::Destructor{0, 0x18}, true);
    registry.subscribe_class(a, csis::client::ClassData{0, 0x2C}, false);
    CHECK_EQ(registry.class_(a)->ref_count, 3);
    registry.drop_class_ref(a);
    registry.unsubscribe_class(a, csis::client::Destructor{0, 0x18}, true);
    CHECK_EQ(registry.class_(a)->ref_count, 1);
    CHECK(registry.class_(a)->destroy_clients.empty());
    registry.unsubscribe_class(a, csis::client::ClassData{0, 0x2C}, false);
    CHECK(registry.class_(a) == nullptr);
    CHECK_EQ(registry.alloc_class(2), 1u);
    CHECK(registry.class_(0) == nullptr);

    // subscribe_last: behind every system, so the earlier class keeps winning lookups by name.
    const auto third = moir(0x3333, {}, {{"cls", 0x3C03, 0}}, {});
    CHECK(registry.subscribe_last("third.csi", third) == std::optional<std::size_t>{2});
    const auto still = registry.find(csis::DescKind::Class, "cls");
    CHECK(still && still->first == 0x2222);

    // The unique key wraps to 1 past 0x7FFF.
    csis::Csis wrap;
    const auto one = moir(0x4444, {}, {}, {{"g", 1, 0}});
    for (int i = 0; i < 0x7FFF; ++i) wrap.subscribe("w", one);
    CHECK_EQ(wrap.descs.back().key_word & 0xFFFF, 0x7FFF);
    wrap.subscribe("w", one);
    CHECK_EQ(wrap.descs.back().key_word & 0xFFFF, 1);
}

// A hand-built ABKC bank: one module subscribed to class "cls" with a class destructor, one global ("glob"),
// class data (2 outputs) and one function ("fn"), then ADD2, DIVIDE, MODULO, SCALE2 (twice), COUNTER,
// CREATE, MUX, MERGETRIG and DESTROY nodes routing into a results area.
namespace synthetic {
constexpr std::size_t MODULE = 0x5C;
constexpr std::size_t CODE = 0x100;
constexpr std::size_t PDATA = 0x200;
constexpr std::size_t DATA_SIZE = 0x300;
constexpr std::size_t RESIDENT = 0x600;
constexpr std::size_t INTERFACES = 0x600;
constexpr std::size_t RESULTS = 0x280; // instance offset of the results area

struct Node {
    std::uint8_t op;
    std::size_t at;
    std::vector<std::pair<std::int32_t, std::int32_t>> routes; // {src, dst} relative to `at`
};

std::vector<std::uint8_t> bank(std::int16_t max_instances) {
    Buffer b;
    b.str(0, "ABKC");
    b.u16(0x0A, 1);
    b.u32(0x18, RESIDENT);
    b.u32(0x1C, MODULE);
    b.u32(0x20, 0); // no sample bank
    b.u32(0x38, INTERFACES);
    // Module record.
    b.i32(MODULE, 4242);
    b.u16(MODULE + 0x1C, 0);
    b.u16(MODULE + 0x1E, static_cast<std::uint16_t>(max_instances));
    b.u16(MODULE + 0x20, 1); // globals
    b.u16(MODULE + 0x22, 1); // functions
    b.u8(MODULE + 0x24, 0);  // players
    b.u8(MODULE + 0x25, 1);  // class destructor
    b.u8(MODULE + 0x26, 1);  // class data
    b.u8(MODULE + 0x27, 0);
    b.u32(MODULE + 0x28, CODE);
    b.u32(MODULE + 0x2C, PDATA);
    b.u32(MODULE + 0x30, DATA_SIZE);
    b.u32(MODULE + 0x34, 0xF0); // DESTROYSTATE
    // Instance template (offsets from the instance start; the states start at 0x18).
    const auto t = [&](std::size_t at) { return PDATA + at; };
    b.u8(t(0x58), 2);    // class data: 2 outputs at 0x5C, 0x60 (state 0x48, 28 bytes)
    b.u8(t(0x7C), 1);    // function: 1 parameter at 0x80 (state 0x64, 32 bytes)
    b.i32(t(0x8C), INT32_MIN); // DIVIDE {a, b}
    b.i32(t(0x90), -1);
    b.i32(t(0x94), -7);        // MODULO {a, b}
    b.i32(t(0x98), 3);
    b.f32(t(0x9C), 0.5f);      // SCALE2 {recip, a, b}
    b.i32(t(0xA0), 3);
    b.i32(t(0xA4), 5);
    b.f32(t(0xA8), 0.5f);      // SCALE2 {recip, a, b}, negative
    b.i32(t(0xAC), -3);
    b.i32(t(0xB0), 5);
    b.i32(t(0xB4), 0);         // COUNTER {min, max, value, s8 dir, triggered, override}
    b.i32(t(0xB8), 2);
    b.i32(t(0xBC), 0);
    b.u8(t(0xC0), 1);
    b.i32(t(0xC4), 1);
    b.i32(t(0xC8), -100);
    b.i32(t(0xCC), 1);         // CREATE {triggered}
    b.u8(t(0xD0), 3);          // MUX {u8 n, control, in[3]}
    b.i32(t(0xD4), 2);
    b.i32(t(0xD8), 11);
    b.i32(t(0xDC), 22);
    b.i32(t(0xE0), 33);
    b.u8(t(0xE4), 2);          // MERGETRIG {u8 n, triggered[2]}
    b.i32(t(0xE8), 0);
    b.i32(t(0xEC), 5);
    // DESTROY at 0xF0: settings 0xF0..0xFC, triggered at 0xFC.
    const auto r = [](std::size_t at, std::size_t result) { return static_cast<std::int32_t>(RESULTS + 4 * result) - static_cast<std::int32_t>(at); };
    const std::vector<Node> nodes{
        {0, 0x18, {{-1, static_cast<std::int32_t>(0xFC - 0x18)}}},                 // destructor -> DESTROY.triggered
        {2, 0x2C, {{-1, r(0x2C, 0)}}},                                             // global value
        {1, 0x48, {{0x14, 0x84 - 0x48}, {0x18, 0x88 - 0x48}}},                     // class data -> ADD2 inputs
        {37, 0x64, {{-1, r(0x64, 1)}, {0x1C, r(0x64, 2)}}},                        // function triggered, parameter
        {36, 0x84, {{-1, r(0x84, 3)}}},                                            // ADD2
        {25, 0x8C, {{-1, r(0x8C, 4)}}},                                            // DIVIDE
        {26, 0x94, {{-1, r(0x94, 5)}}},                                            // MODULO
        {35, 0x9C, {{-1, r(0x9C, 6)}}},                                            // SCALE2
        {35, 0xA8, {{-1, r(0xA8, 7)}}},                                            // SCALE2 negative
        {6, 0xB4, {{-1, r(0xB4, 8)}}},                                             // COUNTER
        {3, 0xCC, {{-1, r(0xCC, 9)}, {-1, static_cast<std::int32_t>(0xE8 - 0xCC)}}}, // CREATE -> result, MERGETRIG[0]
        {17, 0xD0, {{-1, r(0xD0, 10)}}},                                           // MUX
        {13, 0xE4, {{-1, r(0xE4, 11)}}},                                           // MERGETRIG
        {4, 0xF0, {}},                                                             // DESTROY
    };
    std::size_t pc = CODE;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const auto& n = nodes[i];
        b.u8(pc, n.op);
        b.u8(pc + 1, static_cast<std::uint32_t>(n.routes.size()));
        for (std::size_t k = 0; k < n.routes.size(); ++k) {
            b.i32(pc + 4 + 8 * k, n.routes[k].first);
            b.i32(pc + 8 + 8 * k, n.routes[k].second);
        }
        const std::size_t next = i + 1 < nodes.size() ? nodes[i + 1].at : n.at;
        b.i32(pc + 4 + 8 * n.routes.size(), static_cast<std::int32_t>(next) - static_cast<std::int32_t>(n.at));
        pc += 8 + 8 * n.routes.size();
    }
    b.u8(pc, 0xFF);
    // Interface references {handleOffset, IDOffset, kind}: the class handle in the module record, the
    // global and function handles in the instance template.
    b.u32(INTERFACES, 3);
    const std::size_t ids = INTERFACES + 4 + 12 * 3;
    const struct {
        std::size_t handle_at;
        std::uint32_t kind;
        std::uint16_t crc;
        const char* name;
    } refs[3] = {{MODULE + 4, 1, 0x3C01, "cls"}, {t(0x2C), 0, 0x6001, "glob"}, {t(0x64), 2, 0x2A01, "fn"}};
    std::size_t id_at = ids;
    for (std::size_t i = 0; i < 3; ++i) {
        b.u32(INTERFACES + 4 + 12 * i, static_cast<std::uint32_t>(refs[i].handle_at));
        b.u32(INTERFACES + 8 + 12 * i, static_cast<std::uint32_t>(id_at));
        b.u8(INTERFACES + 12 + 12 * i, refs[i].kind);
        b.u16(id_at, 0x1111);
        b.u16(id_at + 2, refs[i].crc);
        b.str(id_at + 4, refs[i].name);
        id_at += 4 + std::strlen(refs[i].name) + 1;
    }
    return b.bytes;
}
} // namespace synthetic

std::int32_t result_of(const aems::Aems& runtime, std::size_t slot, std::size_t index) {
    return aems::rd32(runtime.instances[slot]->data, synthetic::RESULTS + 4 * index);
}

void synthetic_bank() {
    auto core = std::make_unique<rwac::AudioCore>();
    aems::Aems runtime(std::nullopt);
    const auto interface = moir(0x1111, {{"fn", 0x2A01, 0}}, {{"cls", 0x3C01, 0}}, {{"glob", 0x6001, 77}});
    CHECK(runtime.subscribe_interface("test.csi", interface));
    CHECK(!runtime.add_module_bank(*core, "not_a_bank", std::make_shared<const std::vector<std::uint8_t>>(std::vector<std::uint8_t>{'A', 'B', 'K', 'X'})));
    const auto file = std::make_shared<const std::vector<std::uint8_t>>(synthetic::bank(1));
    const auto handle = runtime.add_module_bank(*core, "synthetic.abk", file);
    CHECK(handle == std::optional<std::int32_t>{1}); // a wrong magic fails before the counter moves
    CHECK_EQ(runtime.banks.size(), 1u);
    const auto& module = runtime.banks[0]->modules[0];
    CHECK_EQ(module.id, 4242);
    CHECK_EQ(module.num_globals, 1);
    CHECK_EQ(module.destroy_offset, 0xF0u);
    // The class descriptor (index 1) has the module's constructor client.
    CHECK_EQ(runtime.csis.descs[1].clients.size(), 1u);
    // The template's global and function handles are bound.
    CHECK_EQ(aems::rd32(runtime.banks[0]->resident, synthetic::PDATA + 0x2C), 3);
    CHECK_EQ(aems::rd32(runtime.banks[0]->resident, synthetic::PDATA + 0x64), 1);

    const std::vector<std::int32_t> member{10, 20};
    auto object = runtime.create_object("cls", member);
    CHECK_EQ(object.class_, 1u);
    CHECK_EQ(runtime.instance_count(), 1u);
    // refcount: creator + destructor + class data subscriptions.
    CHECK_EQ(runtime.csis.class_(object.class_)->ref_count, 3);
    // max_instances 1: a second object has a class but no instance.
    auto second = runtime.create_object("cls", member);
    CHECK_EQ(second.class_, 2u);
    CHECK_EQ(runtime.instance_count(), 1u);
    runtime.release_object(second);
    CHECK(runtime.csis.class_(2) == nullptr);

    const auto& data = runtime.instances[0]->data;
    CHECK_EQ(aems::rd32(data, 0x44), 77); // the global heard its value at once
    CHECK_EQ(aems::rd32(data, 0x5C), 10); // class data
    CHECK_EQ(aems::rd32(data, 0x60), 20);
    CHECK_EQ(aems::rd32(data, 0xF0), 0);  // DESTROYSTATE {module, instance + 1, class}
    CHECK_EQ(aems::rd32(data, 0xF4), 1);
    CHECK_EQ(aems::rd32(data, 0xF8), 1);

    const float tick = 256.0f / 48000.0f;
    const auto pass = [&] {
        for (int i = 0; i < 6; ++i) runtime.timer_update(*core, tick);
    };
    // The first five calls only count down (multiplier 6); the sixth runs the pass.
    for (int i = 0; i < 5; ++i) runtime.timer_update(*core, tick);
    CHECK_EQ(result_of(runtime, 0, 9), 0);
    runtime.timer_update(*core, tick);
    CHECK_EQ(result_of(runtime, 0, 0), 77);           // global
    CHECK_EQ(result_of(runtime, 0, 1), 0);            // function not called
    CHECK_EQ(result_of(runtime, 0, 3), 30);           // ADD2
    CHECK_EQ(result_of(runtime, 0, 4), INT32_MIN);    // DIVIDE wraps
    CHECK_EQ(result_of(runtime, 0, 5), -1);           // MODULO truncates
    CHECK_EQ(result_of(runtime, 0, 6), 8);            // round(7.5)
    CHECK_EQ(result_of(runtime, 0, 7), -8);           // round(-7.5)
    CHECK_EQ(result_of(runtime, 0, 8), 1);            // COUNTER
    CHECK_EQ(result_of(runtime, 0, 9), 1);            // CREATE fires once
    CHECK_EQ(result_of(runtime, 0, 10), 22);          // MUX input 2
    CHECK_EQ(result_of(runtime, 0, 11), 1);           // MERGETRIG

    csis::Handle function{1, runtime.csis.descs[0].key_word};
    const std::vector<std::int32_t> parameters{42, 99};
    CHECK_EQ(runtime.function_call(function, parameters), csis::OK);
    csis::Handle global{3, runtime.csis.descs[2].key_word};
    CHECK_EQ(runtime.global_set(global, 5), csis::OK);
    object.data = {1, 2};
    runtime.set_member_data(object);
    pass();
    CHECK_EQ(result_of(runtime, 0, 0), 5);
    CHECK_EQ(result_of(runtime, 0, 1), 1);
    CHECK_EQ(result_of(runtime, 0, 2), 42);
    CHECK_EQ(result_of(runtime, 0, 3), 3);
    CHECK_EQ(result_of(runtime, 0, 8), 2);  // COUNTER
    CHECK_EQ(result_of(runtime, 0, 9), 0);  // CREATE
    CHECK_EQ(result_of(runtime, 0, 11), 1); // MERGETRIG still has its second input
    pass();
    CHECK_EQ(result_of(runtime, 0, 1), 0); // function trigger consumed
    CHECK_EQ(result_of(runtime, 0, 8), 0); // COUNTER wrapped past max to min

    // A function without clients.
    csis::Handle unbound{};
    CHECK_EQ(runtime.function_call(unbound, parameters), csis::ERROR_UNBOUND);

    // Release: the destructor client sets the trigger; the next pass's DESTROY frees the instance and
    // unsubscribes it, freeing the class.
    runtime.release_object(object);
    CHECK_EQ(runtime.instance_count(), 1u);
    CHECK_EQ(runtime.csis.class_(1)->ref_count, 2);
    pass();
    CHECK_EQ(runtime.instance_count(), 0u);
    CHECK(runtime.csis.class_(1) == nullptr);
    CHECK(runtime.csis.descs[0].clients.empty());
    CHECK(runtime.csis.descs[2].clients.empty());
    CHECK(runtime.banks[0]->modules[0].instances.empty());
    CHECK_EQ(runtime.banks[0]->modules[0].cur_instances, 0);

    // Bank removal: the constructor client leaves, live instances go at once, the bank on the next timer call.
    auto third = runtime.create_object("cls", member);
    CHECK_EQ(runtime.instance_count(), 1u);
    CHECK_EQ(runtime.begin_remove_module_bank(*core, 99), -10);
    CHECK_EQ(runtime.begin_remove_module_bank(*core, *handle), csis::OK);
    CHECK_EQ(runtime.instance_count(), 0u);
    CHECK(runtime.csis.descs[1].clients.empty());
    CHECK(!runtime.is_module_bank_removed(*handle));
    runtime.timer_update(*core, tick);
    CHECK(runtime.is_module_bank_removed(*handle));
    runtime.release_object(third);
    CHECK(runtime.csis.class_(third.class_) == nullptr);
}

// ---- retail data -------------------------------------------------------------------------------------------

std::string lower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string backslashes(std::string s) {
    std::replace(s.begin(), s.end(), '/', '\\');
    return s;
}

std::uint32_t fnv(std::span<const std::uint8_t> data) {
    std::uint32_t h = 0x811c'9dc5u;
    for (const auto b : data) h = (h ^ b) * 0x0100'0193u;
    return h;
}

// Opcode histogram of a module's code (each node: op, route count, routes, advance).
void count_ops(std::span<const std::uint8_t> resident, std::size_t pcode, std::map<int, int>& ops) {
    std::size_t pc = pcode;
    while (pc < resident.size()) {
        const auto op = aems::rd8(resident, pc);
        if (op == 0xFF) return;
        ops[op] += 1;
        pc += 8 + 8 * std::size_t{aems::rd8(resident, pc + 1)};
    }
}

std::vector<std::pair<std::size_t, std::uint32_t>> create_classes(aems::Aems& runtime, std::string& out, const char* prefix) {
    std::vector<std::pair<std::size_t, std::uint32_t>> list;
    for (std::size_t d = 0; d < runtime.csis.descs.size(); ++d) {
        const auto& desc = runtime.csis.descs[d];
        const bool has_constructor = std::any_of(desc.clients.begin(), desc.clients.end(), [](const csis::Client& c) {
            return std::holds_alternative<csis::client::ModuleConstructor>(c);
        });
        if (desc.kind != csis::DescKind::Class || !has_constructor) continue;
        const std::string name = desc.name;
        csis::Handle h{static_cast<std::uint32_t>(d) + 1, desc.key_word};
        const auto [result, class_id] = runtime.class_create(h, std::span<const std::int32_t>{});
        out += std::string(prefix) + "class " + std::to_string(d) + " " + name + " result " + std::to_string(result) + " class " +
               std::to_string(class_id) + "\n";
        list.emplace_back(d, class_id);
    }
    return list;
}

void retail(const char* big_path, bool all, const char* out_path, const char* reference_path) {
    skate3::assets::BigArchive archive(big_path);
    auto core = std::make_unique<rwac::AudioCore>();
    aems::Aems runtime(std::nullopt);
    std::string out;

    std::vector<std::pair<std::string, const skate3::assets::BigEntry*>> interfaces;
    for (const auto& e : archive.entries())
        if (lower(e.path).ends_with(".csi")) interfaces.emplace_back(backslashes(e.path), &e);
    std::sort(interfaces.begin(), interfaces.end(), [](const auto& a, const auto& b) { return lower(a.first) < lower(b.first); });
    for (const auto& [name, entry] : interfaces) {
        const auto bytes = archive.read(*entry);
        CHECK(runtime.subscribe_interface(name, bytes));
    }
    out += "interfaces " + std::to_string(interfaces.size()) + " descs " + std::to_string(runtime.csis.descs.size()) + "\n";
    const auto negative_keys = std::count_if(runtime.csis.descs.begin(), runtime.csis.descs.end(), [](const csis::Desc& d) { return d.key_word < 0; });
    std::printf("retail: %lld of %zu descriptors have a negative key word (CRC >= 0x8000)\n", static_cast<long long>(negative_keys),
                runtime.csis.descs.size());

    std::vector<std::string> wants;
    if (all) {
        for (const auto& e : archive.entries()) {
            auto name = lower(e.path);
            std::replace(name.begin(), name.end(), '\\', '/');
            if (name.ends_with(".abk")) wants.push_back(name);
        }
        std::sort(wants.begin(), wants.end());
    } else {
        wants = {"data/audio/common.abk", "data/audio/sk8_air_flip_tricks.abk"};
    }
    std::size_t total_modules = 0, total_samples = 0, total_players = 0;
    std::map<int, int> ops;
    for (const auto& want : wants) {
        const skate3::assets::BigEntry* entry = nullptr;
        for (const auto& e : archive.entries()) {
            auto name = lower(e.path);
            std::replace(name.begin(), name.end(), '\\', '/');
            if (name == want) {
                entry = &e;
                break;
            }
        }
        CHECK(entry != nullptr);
        if (!entry) return;
        const auto stored_name = backslashes(entry->path);
        auto file = std::make_shared<const std::vector<std::uint8_t>>(archive.read(*entry));
        const auto h = runtime.add_module_bank(*core, stored_name, file);
        CHECK(h.has_value());
        if (!h) return;
        const aems::Bank* bank = nullptr;
        for (const auto& b : runtime.banks)
            if (b && b->handle == *h) bank = &*b;
        const std::int32_t samples = bank->sample_bank ? aems::rd32(*bank->file, *bank->sample_bank + 8) : 0;
        out += "bank " + stored_name + " handle " + std::to_string(*h) + " modules " + std::to_string(bank->modules.size()) +
               " samples " + std::to_string(samples) + "\n";
        total_modules += bank->modules.size();
        total_samples += static_cast<std::size_t>(std::max(samples, 0));
        for (const auto& m : bank->modules) {
            total_players += m.num_players;
            std::map<int, int> own;
            count_ops(bank->resident, m.pcode, own);
            for (const auto& [op, count] : own) {
                ops[op] += count;
                // The rarely used nodes, by bank.
                if (op == 9 || op == 14 || op == 19 || op == 38)
                    std::printf("retail: %s module %d has %d op %d node(s)\n", stored_name.c_str(), m.id, count, op);
            }
        }
    }

    auto classes = create_classes(runtime, out, "");
    out += "instances " + std::to_string(runtime.instance_count()) + "\n";
    std::printf("retail: %zu banks, %zu modules, %zu PLAYER states, %zu S10A samples; %zu interfaces, %zu descs; %zu classes "
                "created, %zu instances\n",
                wants.size(), total_modules, total_players, total_samples, interfaces.size(), runtime.csis.descs.size(), classes.size(),
                runtime.instance_count());
    std::printf("retail opcodes (op:count):");
    for (const auto& [op, count] : ops) std::printf(" %d:%d", op, count);
    std::printf("\n");

    std::size_t max_players = 0;
    for (std::uint32_t f = 0; f < 900; ++f) {
        if (f % 10 == 0) {
            for (std::size_t k = 0; k < classes.size(); ++k) {
                std::array<std::int32_t, 16> p{};
                for (std::size_t i = 0; i < p.size(); ++i) p[i] = static_cast<std::int32_t>((std::size_t{f / 10} * 31 + i * 17 + k * 7) % 50) - 5;
                runtime.send_parameters(classes[k].second, p);
            }
        }
        if (f % 20 == 5) {
            for (std::size_t d = 0; d < runtime.csis.descs.size(); ++d) {
                if (runtime.csis.descs[d].kind != csis::DescKind::Global) continue;
                csis::Handle h{static_cast<std::uint32_t>(d) + 1, runtime.csis.descs[d].key_word};
                runtime.global_set(h, static_cast<std::int32_t>((std::size_t{f / 20} * 13 + d * 5) % 40));
            }
        }
        if (f % 15 == 7) {
            for (std::size_t d = 0; d < runtime.csis.descs.size(); ++d) {
                if (runtime.csis.descs[d].kind != csis::DescKind::Function || runtime.csis.descs[d].clients.empty()) continue;
                csis::Handle h{static_cast<std::uint32_t>(d) + 1, runtime.csis.descs[d].key_word};
                std::array<std::int32_t, 16> p{};
                for (std::size_t i = 0; i < p.size(); ++i) p[i] = static_cast<std::int32_t>((std::size_t{f / 15} * 11 + i * 3 + d) % 30);
                runtime.function_call(h, p);
            }
        }
        if (f == 450)
            for (const auto& c : classes) runtime.class_release(c.second);
        if (f == 460) classes = create_classes(runtime, out, "re");
        core->render_frame_with([&](rwac::AudioCore& c, std::uint32_t id, float period) {
            if (id == aems::TIMER_ID) runtime.timer_update(c, period);
        });
        const auto players = static_cast<std::size_t>(std::count_if(runtime.players.begin(), runtime.players.end(), [](const auto& p) { return p.has_value(); }));
        max_players = std::max(max_players, players);
        out += "frame " + std::to_string(f) + " players " + std::to_string(players) + " inst";
        for (std::size_t slot = 0; slot < runtime.instances.size(); ++slot) {
            if (!runtime.instances[slot]) continue;
            char buffer[32];
            std::snprintf(buffer, sizeof buffer, " %zu:%08x", slot, fnv(runtime.instances[slot]->data));
            out += buffer;
        }
        out += "\n";
    }
    for (std::size_t slot = 0; slot < runtime.instances.size(); ++slot) {
        if (!runtime.instances[slot]) continue;
        const auto& i = *runtime.instances[slot];
        out += "inst " + std::to_string(slot) + " bank " + std::to_string(i.bank) + " module " + std::to_string(i.module) + " ";
        for (const auto b : i.data) {
            char hex[3];
            std::snprintf(hex, sizeof hex, "%02x", b);
            out += hex;
        }
        out += "\n";
    }
    const auto live_classes = std::count_if(runtime.csis.classes.begin(), runtime.csis.classes.end(), [](const auto& c) { return c.has_value(); });
    out += "classes " + std::to_string(live_classes) + "\n";
    std::printf("retail: 900 frames, at most %zu sample players at once, %zu instances and %lld classes at the end\n", max_players,
                runtime.instance_count(), static_cast<long long>(live_classes));

    if (out_path) {
        std::ofstream file(out_path, std::ios::binary);
        file << out;
    }
    if (reference_path) {
        std::ifstream file(reference_path, std::ios::binary);
        CHECK(file.good());
        std::stringstream reference;
        reference << file.rdbuf();
        std::istringstream a(out), b(reference.str());
        std::string line_a, line_b;
        std::size_t line = 0, mismatches = 0;
        for (;;) {
            const bool more_a = static_cast<bool>(std::getline(a, line_a));
            const bool more_b = static_cast<bool>(std::getline(b, line_b));
            if (!more_a && !more_b) break;
            ++line;
            if (line_a != line_b) {
                if (mismatches < 5)
                    std::printf("MISMATCH line %zu:\n  c++ : %.200s\n  rust: %.200s\n", line, line_a.c_str(), line_b.c_str());
                ++mismatches;
            }
        }
        std::printf("retail dump vs Rust: %zu lines, %zu mismatching\n", line, mismatches);
        CHECK_EQ(mismatches, 0u);
    }
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("bit_getter_and_file_info\n");
    bit_getter_and_file_info();
    std::printf("snd_random_and_sin_match_rust\n");
    snd_random_and_sin_match_rust();
    std::printf("csis_handles_and_clients\n");
    csis_handles_and_clients();
    std::printf("synthetic_bank\n");
    synthetic_bank();
    std::vector<const char*> positional;
    bool all = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--all") {
            all = true;
        } else {
            positional.push_back(argv[i]);
        }
    }
    if (!positional.empty()) {
        try {
            retail(positional[0], all, positional.size() > 1 ? positional[1] : nullptr, positional.size() > 2 ? positional[2] : nullptr);
        } catch (const std::exception& e) {
            std::printf("FAIL retail: %s\n", e.what());
            ++failures;
        }
    }
    if (failures != 0) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("aems tests passed\n");
    return 0;
}
