// SPDX-License-Identifier: GPL-3.0-only
// ==== xex reader ==== Checks of skate3/xex/xex_image.hpp (research/XEX_READER.md).
//   skate3_xex_tests                                   the primitives: SHA-1 / AES-128 vectors, hand-made LZX streams
//   skate3_xex_tests XEX XEXP IMAGE_SHA256 BODY_SHA256  also maps your own default.xex + TU3 default.xexp and checks the
//                                                      image against tools/setup/known_files.json ("tu3_image")
#include "skate3/io/long_path.hpp"
#include "skate3/xex/xex_image.hpp"
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what.c_str());
    }
}

template <std::size_t N> std::string hex(const std::array<std::uint8_t, N>& bytes) {
    std::string out;
    char buffer[3];
    for (auto b : bytes) {
        std::snprintf(buffer, sizeof buffer, "%02x", b);
        out += buffer;
    }
    return out;
}
std::vector<std::uint8_t> bytes_of(const std::string& text) { return {text.begin(), text.end()}; }

// SHA-256 (FIPS 180-4) for the image hashes known_files.json records.
std::string sha256_hex(std::span<const std::uint8_t> data) {
    static constexpr std::uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01,
        0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
        0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08,
        0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const auto rotr = [](std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); };
    const auto compress = [&](const std::uint8_t* p) {
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = std::uint32_t{p[4 * i]} << 24 | std::uint32_t{p[4 * i + 1]} << 16 | std::uint32_t{p[4 * i + 2]} << 8 | p[4 * i + 3];
        for (int i = 16; i < 64; ++i) {
            const auto s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const auto s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const auto t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const auto t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
    };
    std::size_t at = 0;
    for (; data.size() - at >= 64; at += 64) compress(data.data() + at);
    std::uint8_t tail[128] = {};
    const auto rest = data.size() - at;
    if (rest) std::memcpy(tail, data.data() + at, rest);
    tail[rest] = 0x80;
    const std::size_t tail_size = rest < 56 ? 64 : 128;
    const std::uint64_t bits = std::uint64_t{data.size()} * 8;
    for (int i = 0; i < 8; ++i) tail[tail_size - 1 - i] = static_cast<std::uint8_t>(bits >> (8 * i));
    compress(tail);
    if (tail_size == 128) compress(tail + 64);
    std::array<std::uint8_t, 32> digest{};
    for (int i = 0; i < 32; ++i) digest[i] = static_cast<std::uint8_t>(h[i / 4] >> (24 - 8 * (i % 4)));
    return hex(digest);
}

// LZX bit stream writer: 16-bit little-endian words, most significant bit first.
struct BitWriter {
    std::vector<std::uint8_t> bytes;
    std::uint32_t word = 0;
    unsigned used = 0;
    void put(std::uint32_t value, unsigned bits) {
        for (unsigned i = bits; i-- > 0;) {
            word = (word << 1) | ((value >> i) & 1);
            if (++used == 16) flush_word();
        }
    }
    void flush_word() {
        bytes.push_back(static_cast<std::uint8_t>(word));
        bytes.push_back(static_cast<std::uint8_t>(word >> 8));
        word = 0;
        used = 0;
    }
    // An uncompressed block's alignment: up to the next word, a whole word when already aligned.
    void align_for_raw() {
        if (used == 0) put(0, 16);
        else put(0, 16 - used);
    }
    void finish() {
        if (used) put(0, 16 - used);
    }
};

void test_sha1() {
    check(hex(skate3::xex::sha1(bytes_of("abc"))) == "a9993e364706816aba3e25717850c26c9cd0d89d", "sha1(abc)");
    check(hex(skate3::xex::sha1({})) == "da39a3ee5e6b4b0d3255bfef95601890afd80709", "sha1(empty)");
    check(hex(skate3::xex::sha1(bytes_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"))) ==
              "84983e441c3bd26ebaae4aa1f95129e5e54670f1",
          "sha1(448-bit message)");
    check(sha256_hex(bytes_of("abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256(abc)");
}

void test_aes() {
    // FIPS 197 appendix C.1
    const std::uint8_t key[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f};
    const std::uint8_t cipher[16] = {0x69, 0xc4, 0xe0, 0xd8, 0x6a, 0x7b, 0x04, 0x30, 0xd8, 0xcd, 0xb7, 0x80, 0x70, 0xb4, 0xc5, 0x5a};
    const std::uint8_t plain[16] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99, 0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    std::uint8_t out[16] = {};
    const skate3::xex::Aes128Decrypt aes(key);
    aes.block(cipher, out);
    check(std::memcmp(out, plain, 16) == 0, "AES-128 decrypt (FIPS 197 C.1)");
    // CBC: the second block XORs with the first ciphertext
    std::uint8_t two[32], iv[16] = {}, result[32] = {};
    std::memcpy(two, cipher, 16);
    std::memcpy(two + 16, cipher, 16);
    aes.cbc(two, result, 32, iv);
    bool cbc_ok = std::memcmp(result, plain, 16) == 0;
    for (int i = 0; i < 16; ++i) cbc_ok = cbc_ok && result[16 + i] == (plain[i] ^ cipher[i]);
    check(cbc_ok && std::memcmp(iv, cipher, 16) == 0, "AES-128 CBC chaining");
    // The hardware path (AES-NI, research/PERFORMANCE.md) against the portable one: random keys, IVs and lengths (8-block groups and
    // the remainder), in place and out of place.
    if (skate3::xex::Aes128Decrypt::hardware_available()) {
        std::uint32_t seed = 0x1234567u;
        const auto next = [&] { seed = seed * 1664525u + 1013904223u; return static_cast<std::uint8_t>(seed >> 24); };
        bool same = true;
        for (int trial = 0; trial < 200; ++trial) {
            std::uint8_t k[16], iv_a[16], iv_b[16];
            for (auto& b : k) b = next();
            for (int i = 0; i < 16; ++i) iv_a[i] = iv_b[i] = next();
            const std::size_t size = 16 * (static_cast<std::size_t>(trial) % 37 + (trial % 5 == 0 ? 64 : 0));
            std::vector<std::uint8_t> data(size), a(size), b(size);
            for (auto& d : data) d = next();
            const skate3::xex::Aes128Decrypt dec(k);
            dec.cbc_portable(data.data(), a.data(), size, iv_a);
            if (trial % 2) { b = data; dec.cbc(b.data(), b.data(), size, iv_b); } // in place
            else dec.cbc(data.data(), b.data(), size, iv_b);
            same = same && a == b && std::memcmp(iv_a, iv_b, 16) == 0;
        }
        check(same, "AES-128 CBC: AES-NI path equals the portable path");
    }
}

void test_lzx() {
    const auto text = bytes_of("an uncompressed LZX block!");
    { // one uncompressed block (even size)
        BitWriter w;
        w.put(0, 1);  // no E8 header
        w.put(3, 3);  // uncompressed
        w.put(static_cast<std::uint32_t>(text.size()) >> 8, 16);
        w.put(static_cast<std::uint32_t>(text.size()) & 0xFF, 8);
        w.align_for_raw();
        for (int r = 0; r < 3; ++r) w.bytes.insert(w.bytes.end(), {1, 0, 0, 0});
        w.bytes.insert(w.bytes.end(), text.begin(), text.end());
        check(skate3::xex::lzx_decompress(w.bytes, text.size(), 0x8000) == text, "LZX uncompressed block");
    }
    { // a verbatim block of literals: every byte an 8-bit code, no match symbols
        const auto data = bytes_of("verbatim literals through the pretree");
        BitWriter w;
        w.put(0, 1);
        w.put(1, 3);
        w.put(static_cast<std::uint32_t>(data.size()) >> 8, 16);
        w.put(static_cast<std::uint32_t>(data.size()) & 0xFF, 8);
        const auto pretree = [&w] { // symbols 9 (code 0) and 18 (code 1), both 1 bit
            for (unsigned s = 0; s < 20; ++s) w.put(s == 9 || s == 18 ? 1 : 0, 4);
        };
        const auto zeros = [&w](unsigned count) { // runs of symbol 18: 20 + 5 bits
            while (count) {
                const unsigned run = count > 51 ? 51 : count;
                w.put(1, 1);
                w.put(run - 20, 5);
                count -= run;
            }
        };
        pretree();
        for (int i = 0; i < 256; ++i) w.put(0, 1); // symbol 9: (0 - 9) mod 17 = 8
        pretree();
        zeros(30 * 8); // the match symbols of a 32 KiB window
        pretree();
        zeros(249); // the length code: empty
        for (auto b : data) w.put(b, 8);
        w.finish();
        check(skate3::xex::lzx_decompress(w.bytes, data.size(), 0x8000) == data, "LZX verbatim block");
    }
    { // an uncompressed block over two frames with an odd size, then a second block after the pad byte
        std::vector<std::uint8_t> big(32768 + 5);
        for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<std::uint8_t>(i * 7 + 3);
        BitWriter w;
        w.put(0, 1);
        w.put(3, 3);
        w.put(static_cast<std::uint32_t>(big.size() - 2) >> 8, 16);
        w.put(static_cast<std::uint32_t>(big.size() - 2) & 0xFF, 8);
        w.align_for_raw();
        for (int r = 0; r < 3; ++r) w.bytes.insert(w.bytes.end(), {1, 0, 0, 0});
        w.bytes.insert(w.bytes.end(), big.begin(), big.end() - 2);
        w.bytes.push_back(0); // pad after the odd-sized block
        w.put(3, 3);
        w.put(0, 16);
        w.put(2, 8);
        w.align_for_raw();
        for (int r = 0; r < 3; ++r) w.bytes.insert(w.bytes.end(), {1, 0, 0, 0});
        w.bytes.insert(w.bytes.end(), big.end() - 2, big.end());
        check(skate3::xex::lzx_decompress(w.bytes, big.size(), 0x10000) == big, "LZX odd uncompressed block across frames");
    }
    bool threw = false;
    try {
        (void)skate3::xex::lzx_decompress(std::vector<std::uint8_t>{0x00, 0x00}, 16, 0x8000);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    check(threw, "LZX rejects a bad block type");
}

std::vector<std::uint8_t> read_file(const char* path) {
    skate3::io::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error(std::string("cannot open ") + path);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void test_user_files(const char* xex_path, const char* xexp_path, const std::string& image_hash, const std::string& body_hash) {
    const auto xex = read_file(xex_path), xexp = read_file(xexp_path);
    const auto start = std::chrono::steady_clock::now();
    const auto image = skate3::xex::map_xex(xex, xexp);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    const auto full = sha256_hex(image.bytes);
    const auto body = image.bytes.size() > 4096 ? sha256_hex(std::span(image.bytes).subspan(4096)) : std::string();
    std::printf("TU3 image base=%08X size=%zX patch %08X -> %08X in %lld ms\n  sha256 %s\n  body   %s\n", image.base_address,
                image.bytes.size(), image.patch_source_version, image.patch_target_version, static_cast<long long>(ms),
                full.c_str(), body.c_str());
    check(image.base_address == 0x82000000u, "TU3 image base address");
    check(!image.devkit_key, "retail key");
    check(body == body_hash, "TU3 image body matches known_files.json");
    check(full == image_hash, "TU3 image matches known_files.json");
    const auto versions = skate3::xex::patch_versions(xexp);
    check(versions && versions->source == image.patch_source_version && versions->target == image.patch_target_version &&
              versions->source == skate3::xex::kSkate3Tu3.source && versions->target == skate3::xex::kSkate3Tu3.target,
          "TU3 header versions (0.0.0.3 -> 0.0.3.3, the game's Title Update 3 check)");
    check(!skate3::xex::patch_versions(xex), "a base executable is not a delta patch");
    const auto base = skate3::xex::map_xex(xex);
    std::printf("base image size=%zX\n", base.bytes.size());
    check(base.bytes.size() >= 4 && base.bytes[0] == 'M' && base.bytes[1] == 'Z', "base image without the update");
}
} // namespace

int main(int argc, char** argv) {
    try {
        test_sha1();
        test_aes();
        test_lzx();
        if (argc == 5) test_user_files(argv[1], argv[2], argv[3], argv[4]);
        else if (argc != 1) {
            std::printf("usage: skate3_xex_tests [XEX XEXP IMAGE_SHA256 BODY_SHA256]\n");
            return 2;
        }
    } catch (const std::exception& error) {
        std::printf("FAIL exception: %s\n", error.what());
        return 1;
    }
    std::printf(failures ? "%d failure(s)\n" : "all xex reader checks passed\n", failures);
    return failures ? 1 : 0;
}
