// SPDX-License-Identifier: GPL-3.0-only
// ==== xex reader ==== XEX2 executable + delta patch mapper (skate3/xex/xex_image.hpp, research/XEX_READER.md).
#include "skate3/xex/xex_image.hpp"
#include <algorithm>
#include <cstring>
#include <intrin.h>
#include <wmmintrin.h>
#include <stdexcept>
#include <string>

namespace skate3::xex {
namespace {
[[noreturn]] void fail(const std::string& what) { throw std::runtime_error("XEX: " + what); }

// ---- SHA-1 (FIPS 180-4) and AES-128 decryption (FIPS 197): the two primitives the console loader uses.
std::uint32_t rotl(std::uint32_t value, unsigned bits) { return (value << bits) | (value >> (32 - bits)); }

struct AesTables {
    std::array<std::uint8_t, 256> sbox{}, inverse{};
    std::array<std::uint8_t, 256> mul9{}, mul11{}, mul13{}, mul14{};
    static std::uint8_t multiply(std::uint8_t a, std::uint8_t b) {
        std::uint8_t product = 0;
        while (b) {
            if (b & 1) product ^= a;
            a = static_cast<std::uint8_t>((a << 1) ^ ((a & 0x80) ? 0x1B : 0));
            b >>= 1;
        }
        return product;
    }
    AesTables() {
        // The S-box: multiplicative inverse in GF(2^8) followed by the affine map, walking p = 3^k and q = 3^-k together.
        const auto rotl8 = [](std::uint8_t x, unsigned s) { return static_cast<std::uint8_t>((x << s) | (x >> (8 - s))); };
        std::uint8_t p = 1, q = 1;
        do {
            p = static_cast<std::uint8_t>(p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0));
            q = static_cast<std::uint8_t>(q ^ (q << 1));
            q = static_cast<std::uint8_t>(q ^ (q << 2));
            q = static_cast<std::uint8_t>(q ^ (q << 4));
            if (q & 0x80) q ^= 0x09;
            sbox[p] = static_cast<std::uint8_t>(q ^ rotl8(q, 1) ^ rotl8(q, 2) ^ rotl8(q, 3) ^ rotl8(q, 4) ^ 0x63);
        } while (p != 1);
        sbox[0] = 0x63;
        for (unsigned i = 0; i < 256; ++i) {
            inverse[sbox[i]] = static_cast<std::uint8_t>(i);
            const auto x = static_cast<std::uint8_t>(i);
            mul9[i] = multiply(x, 9);
            mul11[i] = multiply(x, 11);
            mul13[i] = multiply(x, 13);
            mul14[i] = multiply(x, 14);
        }
    }
};
const AesTables& aes_tables() {
    static const AesTables tables;
    return tables;
}

// Xbox 360 XEX2 keys: the retail key, and the all-zero devkit key the console tries second.
constexpr std::uint8_t kRetailKey[16] = {0x20, 0xB1, 0x85, 0xA5, 0x9D, 0x28, 0xFD, 0xC3,
                                         0x40, 0x58, 0x3F, 0xBB, 0x08, 0x96, 0xBF, 0x91};
constexpr std::uint8_t kDevkitKey[16] = {};

// ---- big-endian fields with bounds checks
std::uint32_t be32(std::span<const std::uint8_t> bytes, std::size_t offset) {
    if (offset > bytes.size() || bytes.size() - offset < 4) fail("field past the end of its header");
    return std::uint32_t{bytes[offset]} << 24 | std::uint32_t{bytes[offset + 1]} << 16 | std::uint32_t{bytes[offset + 2]} << 8 |
           bytes[offset + 3];
}
std::uint16_t be16(std::span<const std::uint8_t> bytes, std::size_t offset) {
    if (offset > bytes.size() || bytes.size() - offset < 2) fail("field past the end of its header");
    return static_cast<std::uint16_t>(bytes[offset] << 8 | bytes[offset + 1]);
}
void need(std::size_t offset, std::size_t size, std::size_t limit, const char* what) {
    if (offset > limit || limit - offset < size) fail(std::string(what) + " out of bounds");
}

constexpr std::uint32_t kModulePatchFlags = 0x10 | 0x20 | 0x40; // module patch, full patch, delta patch
constexpr std::uint32_t kKeyFileFormat = 0x000003FF, kKeyDeltaPatch = 0x000005FF, kKeyImageBase = 0x00010201;
constexpr std::uint32_t kImageFlagSmallPages = 0x10000000;

// The header region of an XEX2 file (everything before the data offset), with its optional headers.
struct Header {
    std::span<const std::uint8_t> bytes;
    std::uint32_t flags() const { return be32(bytes, 0x4); }
    std::uint32_t security() const {
        const auto offset = be32(bytes, 0x10);
        need(offset, 0x184, bytes.size(), "security info");
        return offset;
    }
    // Where the optional header's data is: the value itself for keys ending 0x00 is returned through value.
    bool find(std::uint32_t key, std::size_t& offset, std::uint32_t* value = nullptr) const {
        const auto count = be32(bytes, 0x14);
        need(0x18, std::size_t{count} * 8, bytes.size(), "optional header table");
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t entry = 0x18 + std::size_t{i} * 8;
            if (be32(bytes, entry) != key) continue;
            const auto field = be32(bytes, entry + 4);
            if (value) *value = field;
            offset = (key & 0xFF) == 0x01 ? entry + 4 : field;
            if ((key & 0xFF) > 0x01) need(offset, 4, bytes.size(), "optional header");
            return true;
        }
        return false;
    }
    std::size_t file_format() const {
        std::size_t offset = 0;
        if (!find(kKeyFileFormat, offset)) fail("no file format header");
        need(offset, 0x24, bytes.size(), "file format header");
        return offset;
    }
    // The image size the loader commits: the security info's page descriptors.
    std::uint32_t image_size() const {
        const auto sec = security();
        const auto count = be32(bytes, sec + 0x180);
        need(sec + 0x184, std::size_t{count} * 0x18, bytes.size(), "page descriptors");
        const std::uint32_t page = (be32(bytes, sec + 0x10C) & kImageFlagSmallPages) ? 0x1000 : 0x10000;
        std::uint64_t total = 0;
        for (std::uint32_t i = 0; i < count; ++i) total += std::uint64_t{be32(bytes, sec + 0x184 + std::size_t{i} * 0x18) >> 4} * page;
        if (total == 0 || total > 0x10000000) fail("image size out of range");
        return static_cast<std::uint32_t>(total);
    }
    void session_key(const std::uint8_t (&wrapping_key)[16], std::uint8_t (&out)[16]) const {
        Aes128Decrypt(wrapping_key).block(bytes.data() + security() + 0x150, out);
    }
};

Header parse_header(std::span<const std::uint8_t> file) {
    if (!looks_like_xex2(file)) fail("not an XEX2 file");
    const auto data_offset = be32(file, 0x8);
    if (data_offset > file.size() || data_offset < 0x18) fail("data offset out of range");
    Header header{file.first(data_offset)};
    header.security();
    return header;
}

// Body decryption: AES-128-CBC with a zero IV over the whole blocks (a trailing partial block stays as stored).
std::vector<std::uint8_t> decrypt_body(std::span<const std::uint8_t> body, std::uint16_t encryption, const std::uint8_t (&key)[16]) {
    std::vector<std::uint8_t> out(body.begin(), body.end());
    if (encryption == 0) return out;
    if (encryption != 1) fail("unknown encryption type " + std::to_string(encryption));
    std::uint8_t iv[16] = {};
    Aes128Decrypt(key).cbc(body.data(), out.data(), body.size() & ~std::size_t{15}, iv);
    return out;
}

// The SHA-1-chained block list of normal compression and of patches: block n's {size, hash} sits in the file format
// header (n = 0) or at the start of block n - 1; each block's hash covers the whole block. Calls use(block) per block.
template <class Use>
bool walk_blocks(std::span<const std::uint8_t> body, Header header, std::size_t format, bool hash_failure_is_error, Use use) {
    std::uint32_t size = be32(header.bytes, format + 0xC);
    std::array<std::uint8_t, 20> hash{};
    std::memcpy(hash.data(), header.bytes.data() + format + 0x10, 20);
    std::size_t at = 0;
    while (size) {
        need(at, size, body.size(), "compressed block");
        if (size < 24) fail("compressed block too small");
        const auto block = body.subspan(at, size);
        if (sha1(block) != hash) {
            if (hash_failure_is_error) fail("block hash mismatch");
            return false;
        }
        use(block);
        size = be32(block, 0);
        std::memcpy(hash.data(), block.data() + 4, 20);
        at += block.size();
    }
    return true;
}

// The base executable's image with one key; false when the key is wrong (block hashes or the MZ header do not match).
bool read_image(std::span<const std::uint8_t> file, Header header, const std::uint8_t (&key)[16], std::vector<std::uint8_t>& image) {
    const auto format = header.file_format();
    const auto encryption = be16(header.bytes, format + 4), compression = be16(header.bytes, format + 6);
    const auto body = file.subspan(header.bytes.size());
    switch (compression) {
    case 0: // none
        image = decrypt_body(body, encryption, key);
        break;
    case 1: { // basic: {data size, zero size} runs, one CBC chain over all the data
        const auto info_size = be32(header.bytes, format);
        need(format, info_size, header.bytes.size(), "basic compression blocks");
        image.assign(header.image_size(), 0);
        std::uint8_t iv[16] = {};
        const Aes128Decrypt aes(key);
        std::size_t from = 0, to = 0;
        for (std::size_t block = format + 8; block + 8 <= format + info_size; block += 8) {
            const auto data_size = be32(header.bytes, block), zero_size = be32(header.bytes, block + 4);
            need(from, data_size, body.size(), "basic block data");
            need(to, std::size_t{data_size} + zero_size, image.size(), "basic block");
            if (encryption == 1) {
                if (data_size % 16) fail("encrypted basic block not a whole number of AES blocks");
                aes.cbc(body.data() + from, image.data() + to, data_size, iv);
            } else if (encryption == 0) std::memcpy(image.data() + to, body.data() + from, data_size);
            else fail("unknown encryption type " + std::to_string(encryption));
            from += data_size;
            to += std::size_t{data_size} + zero_size;
        }
        break;
    }
    case 2: { // normal: SHA-1-chained blocks of {u16 BE chunk size, chunk}... 0, the chunks one LZX stream
        const auto plain = decrypt_body(body, encryption, key);
        std::vector<std::uint8_t> stream;
        const bool keyed = walk_blocks(plain, header, format, false, [&](std::span<const std::uint8_t> block) {
            for (std::size_t at = 24;;) {
                const auto chunk = be16(block, at);
                at += 2;
                if (!chunk) break;
                need(at, chunk, block.size(), "compressed chunk");
                stream.insert(stream.end(), block.begin() + static_cast<std::ptrdiff_t>(at),
                              block.begin() + static_cast<std::ptrdiff_t>(at + chunk));
                at += chunk;
            }
        });
        if (!keyed) return false;
        image = lzx_decompress(stream, header.image_size(), be32(header.bytes, format + 8));
        break;
    }
    default: fail("unknown compression type " + std::to_string(compression));
    }
    return image.size() >= 4 && image[0] == 'M' && image[1] == 'Z' && image[2] == 0x90 && image[3] == 0;
}

// A run of delta records {old address, new address, u16 size, u16 compressed size, data}: compressed size 0 zero-fills,
// 1 copies old -> new, anything else is an LZX stream decoded with the old bytes as its reference. All-zero ends the run.
void apply_delta(std::span<const std::uint8_t> records, std::uint32_t window_size, std::vector<std::uint8_t>& dest) {
    for (std::size_t at = 0; at < records.size();) {
        need(at, 12, records.size(), "delta record");
        const auto old_addr = be32(records, at), new_addr = be32(records, at + 4);
        const auto size = be16(records, at + 8), compressed = be16(records, at + 10);
        if (!old_addr && !new_addr && !size && !compressed) break;
        need(new_addr, size, dest.size(), "delta target");
        if (compressed == 0) {
            std::memset(dest.data() + new_addr, 0, size);
            at += 12;
        } else if (compressed == 1) {
            need(old_addr, size, dest.size(), "delta source");
            std::memmove(dest.data() + new_addr, dest.data() + old_addr, size);
            at += 12;
        } else {
            need(old_addr, size, dest.size(), "delta source");
            need(at + 12, compressed, records.size(), "delta data");
            const auto bytes = lzx_decompress(records.subspan(at + 12, compressed), size, window_size,
                                              std::span<const std::uint8_t>(dest.data() + old_addr, size));
            std::memcpy(dest.data() + new_addr, bytes.data(), size);
            at += 12 + std::size_t{compressed};
        }
    }
}
} // namespace

std::array<std::uint8_t, 20> sha1(std::span<const std::uint8_t> bytes) {
    std::uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    const auto compress = [&h](const std::uint8_t* chunk) {
        std::uint32_t w[80];
        for (int i = 0; i < 16; ++i)
            w[i] = std::uint32_t{chunk[4 * i]} << 24 | std::uint32_t{chunk[4 * i + 1]} << 16 | std::uint32_t{chunk[4 * i + 2]} << 8 |
                   chunk[4 * i + 3];
        for (int i = 16; i < 80; ++i) w[i] = rotl(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            std::uint32_t f, k;
            if (i < 20) f = (b & c) | (~b & d), k = 0x5A827999;
            else if (i < 40) f = b ^ c ^ d, k = 0x6ED9EBA1;
            else if (i < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
            else f = b ^ c ^ d, k = 0xCA62C1D6;
            const std::uint32_t t = rotl(a, 5) + f + e + k + w[i];
            e = d;
            d = c;
            c = rotl(b, 30);
            b = a;
            a = t;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
    };
    std::size_t at = 0;
    for (; bytes.size() - at >= 64; at += 64) compress(bytes.data() + at);
    std::uint8_t tail[128] = {};
    const std::size_t rest = bytes.size() - at;
    if (rest) std::memcpy(tail, bytes.data() + at, rest);
    tail[rest] = 0x80;
    const std::size_t tail_size = rest < 56 ? 64 : 128;
    const std::uint64_t bits = std::uint64_t{bytes.size()} * 8;
    for (int i = 0; i < 8; ++i) tail[tail_size - 1 - i] = static_cast<std::uint8_t>(bits >> (8 * i));
    compress(tail);
    if (tail_size == 128) compress(tail + 64);
    std::array<std::uint8_t, 20> digest{};
    for (int i = 0; i < 20; ++i) digest[i] = static_cast<std::uint8_t>(h[i / 4] >> (24 - 8 * (i % 4)));
    return digest;
}

Aes128Decrypt::Aes128Decrypt(const std::uint8_t (&key)[16]) {
    const auto& t = aes_tables();
    for (int i = 0; i < 4; ++i)
        round_keys_[i] = std::uint32_t{key[4 * i]} << 24 | std::uint32_t{key[4 * i + 1]} << 16 | std::uint32_t{key[4 * i + 2]} << 8 |
                         key[4 * i + 3];
    std::uint32_t rcon = 0x01;
    for (int i = 4; i < 44; ++i) {
        std::uint32_t temp = round_keys_[i - 1];
        if (i % 4 == 0) {
            temp = rotl(temp, 8);
            temp = std::uint32_t{t.sbox[temp >> 24]} << 24 | std::uint32_t{t.sbox[(temp >> 16) & 0xFF]} << 16 |
                   std::uint32_t{t.sbox[(temp >> 8) & 0xFF]} << 8 | t.sbox[temp & 0xFF];
            temp ^= rcon << 24;
            rcon = AesTables::multiply(static_cast<std::uint8_t>(rcon), 2);
        }
        round_keys_[i] = round_keys_[i - 4] ^ temp;
    }
}

void Aes128Decrypt::block(const std::uint8_t* in, std::uint8_t* out) const {
    const auto& t = aes_tables();
    std::uint8_t s[16];
    const auto add_round_key = [&](int round) {
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) s[4 * c + r] ^= static_cast<std::uint8_t>(round_keys_[4 * round + c] >> (24 - 8 * r));
    };
    const auto inverse_shift_sub = [&] {
        std::uint8_t copy[16];
        std::memcpy(copy, s, 16);
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 4; ++r) s[4 * c + r] = t.inverse[copy[4 * ((c - r + 4) % 4) + r]];
    };
    std::memcpy(s, in, 16);
    add_round_key(10);
    for (int round = 9; round >= 1; --round) {
        inverse_shift_sub();
        add_round_key(round);
        for (int c = 0; c < 4; ++c) {
            const std::uint8_t a0 = s[4 * c], a1 = s[4 * c + 1], a2 = s[4 * c + 2], a3 = s[4 * c + 3];
            s[4 * c] = static_cast<std::uint8_t>(t.mul14[a0] ^ t.mul11[a1] ^ t.mul13[a2] ^ t.mul9[a3]);
            s[4 * c + 1] = static_cast<std::uint8_t>(t.mul9[a0] ^ t.mul14[a1] ^ t.mul11[a2] ^ t.mul13[a3]);
            s[4 * c + 2] = static_cast<std::uint8_t>(t.mul13[a0] ^ t.mul9[a1] ^ t.mul14[a2] ^ t.mul11[a3]);
            s[4 * c + 3] = static_cast<std::uint8_t>(t.mul11[a0] ^ t.mul13[a1] ^ t.mul9[a2] ^ t.mul14[a3]);
        }
    }
    inverse_shift_sub();
    add_round_key(0);
    std::memcpy(out, s, 16);
}

bool Aes128Decrypt::hardware_available() {
    static const bool available = [] { int r[4]{}; __cpuid(r, 1); return ((r[2] >> 25) & 1) != 0; }(); // CPUID.1:ECX.AES
    return available;
}

void Aes128Decrypt::cbc(const std::uint8_t* in, std::uint8_t* out, std::size_t size, std::uint8_t (&iv)[16]) const {
    if (hardware_available()) cbc_hardware(in, out, size, iv);
    else cbc_portable(in, out, size, iv);
}

// AES-NI: the equivalent inverse cipher (aesdec / aesdeclast with InvMixColumns'd round keys) over the same key schedule; CBC
// decryption does not chain through the cipher, so eight blocks are in flight. Every block is read before its output is written
// (in and out may be the same buffer).
void Aes128Decrypt::cbc_hardware(const std::uint8_t* in, std::uint8_t* out, std::size_t size, std::uint8_t (&iv)[16]) const {
    __m128i rk[11];
    for (int r = 0; r < 11; ++r) {
        alignas(16) std::uint8_t bytes[16];
        for (int c = 0; c < 4; ++c)
            for (int b = 0; b < 4; ++b) bytes[4 * c + b] = static_cast<std::uint8_t>(round_keys_[4 * r + c] >> (24 - 8 * b));
        rk[r] = _mm_load_si128(reinterpret_cast<const __m128i*>(bytes));
    }
    __m128i dk[11];
    dk[0] = rk[10];
    for (int i = 1; i < 10; ++i) dk[i] = _mm_aesimc_si128(rk[10 - i]);
    dk[10] = rk[0];
    const auto decrypt = [&](__m128i x) {
        x = _mm_xor_si128(x, dk[0]);
        for (int i = 1; i < 10; ++i) x = _mm_aesdec_si128(x, dk[i]);
        return _mm_aesdeclast_si128(x, dk[10]);
    };
    __m128i previous = _mm_loadu_si128(reinterpret_cast<const __m128i*>(iv));
    const std::size_t blocks = size / 16;
    std::size_t k = 0;
    for (; k + 8 <= blocks; k += 8) {
        __m128i c[8], x[8];
        for (int j = 0; j < 8; ++j) c[j] = _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + 16 * (k + j)));
        for (int j = 0; j < 8; ++j) x[j] = _mm_xor_si128(c[j], dk[0]);
        for (int i = 1; i < 10; ++i)
            for (int j = 0; j < 8; ++j) x[j] = _mm_aesdec_si128(x[j], dk[i]);
        for (int j = 0; j < 8; ++j) x[j] = _mm_aesdeclast_si128(x[j], dk[10]);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 16 * k), _mm_xor_si128(x[0], previous));
        for (int j = 1; j < 8; ++j) _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 16 * (k + j)), _mm_xor_si128(x[j], c[j - 1]));
        previous = c[7];
    }
    for (; k < blocks; ++k) {
        const __m128i c = _mm_loadu_si128(reinterpret_cast<const __m128i*>(in + 16 * k));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(out + 16 * k), _mm_xor_si128(decrypt(c), previous));
        previous = c;
    }
    _mm_storeu_si128(reinterpret_cast<__m128i*>(iv), previous);
}

void Aes128Decrypt::cbc_portable(const std::uint8_t* in, std::uint8_t* out, std::size_t size, std::uint8_t (&iv)[16]) const {
    std::uint8_t cipher[16];
    for (std::size_t at = 0; at + 16 <= size; at += 16) {
        std::memcpy(cipher, in + at, 16); // in and out may be the same buffer
        block(cipher, out + at);
        for (int i = 0; i < 16; ++i) out[at + i] ^= iv[i];
        std::memcpy(iv, cipher, 16);
    }
}

bool looks_like_xex2(std::span<const std::uint8_t> bytes) {
    return bytes.size() >= 0x18 && bytes[0] == 'X' && bytes[1] == 'E' && bytes[2] == 'X' && bytes[3] == '2';
}

std::optional<PatchVersions> patch_versions(std::span<const std::uint8_t> patch) {
    try {
        const Header update = parse_header(patch);
        if (!(update.flags() & kModulePatchFlags)) return std::nullopt;
        std::size_t descriptor = 0;
        if (!update.find(kKeyDeltaPatch, descriptor)) return std::nullopt;
        need(descriptor, 0x58, update.bytes.size(), "delta patch descriptor");
        return PatchVersions{be32(update.bytes, descriptor + 0x8), be32(update.bytes, descriptor + 0x4)};
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

std::string version_string(std::uint32_t version) {
    return std::to_string(version >> 28) + "." + std::to_string((version >> 24) & 0xF) + "." +
           std::to_string((version >> 8) & 0xFFFF) + "." + std::to_string(version & 0xFF);
}

XexImage map_xex(std::span<const std::uint8_t> xex, std::span<const std::uint8_t> patch) {
    const Header base = parse_header(xex);
    if (base.flags() & kModulePatchFlags) fail("the executable is a patch, not a base executable");
    XexImage result;
    {
        std::size_t offset = 0;
        std::uint32_t value = 0;
        result.base_address = base.find(kKeyImageBase, offset, &value) ? value : be32(base.bytes, base.security() + 0x110);
    }
    // The retail key first, the devkit key when the retail one does not give a valid image (the console's order).
    std::uint8_t session[16] = {};
    std::vector<std::uint8_t> image;
    base.session_key(kRetailKey, session);
    if (!read_image(xex, base, session, image)) {
        result.devkit_key = true;
        base.session_key(kDevkitKey, session);
        if (!read_image(xex, base, session, image)) fail("the executable does not decrypt to a valid image with either key");
    }
    if (patch.empty()) {
        image.resize(base.image_size(), 0);
        result.bytes = std::move(image);
        return result;
    }

    // ---- the delta patch (default.xexp): first the base header, then the image.
    const Header update = parse_header(patch);
    if (!(update.flags() & kModulePatchFlags)) fail("the update is not a patch");
    std::size_t descriptor = 0;
    if (!update.find(kKeyDeltaPatch, descriptor)) fail("the update has no delta patch descriptor");
    need(descriptor, 0x58, update.bytes.size(), "delta patch descriptor");
    const auto d = [&](std::size_t field) { return be32(update.bytes, descriptor + field); };
    result.patch_target_version = d(0x4);
    result.patch_source_version = d(0x8);
    const auto headers_target_size = d(0x30), headers_source_offset = d(0x34), headers_source_size = d(0x38),
               headers_target_offset = d(0x3C), image_source_offset = d(0x40), image_source_size = d(0x44),
               image_target_offset = d(0x48);
    // digest_source (0xC) is the SHA-1 of the base's RSA signature. The loader only warns on a mismatch: other disc editions
    // carry other signatures over the same code. The image key check below is what ties the update to the executable.
    const auto header_size = static_cast<std::uint32_t>(base.bytes.size());
    if (headers_source_offset > header_size || headers_source_size > header_size - headers_source_offset ||
        headers_target_offset > headers_target_size || headers_source_size > headers_target_size - headers_target_offset)
        fail("delta patch header ranges out of bounds");

    const auto format = update.file_format();
    const auto window = be32(update.bytes, format + 8);
    const auto original_image_size = base.image_size();
    std::vector<std::uint8_t> header(base.bytes.begin(), base.bytes.end());
    std::uint32_t target_size = headers_target_size ? headers_target_size : headers_target_offset + headers_source_size;
    if (target_size > header.size()) header.resize(target_size, 0);
    if (headers_source_offset)
        std::memmove(header.data() + headers_target_offset, header.data() + headers_source_offset, headers_source_size);
    if (target_size < header.size()) std::fill(header.begin() + target_size, header.end(), std::uint8_t{0});
    const auto header_records = std::size_t{be16(update.bytes, descriptor + 0x4C + 0xA)} + 0xC;
    need(descriptor + 0x4C, header_records, update.bytes.size(), "header delta");
    apply_delta(update.bytes.subspan(descriptor + 0x4C, header_records), window, header);
    header.resize(target_size);
    const Header patched{header};
    const auto new_image_size = patched.image_size();

    // The patched base header carries a new wrapped key; it unwraps the update's key and must unwrap image_key_source
    // (0x20) to the original session key.
    std::uint8_t new_session[16] = {}, update_session[16] = {}, check[16] = {};
    patched.session_key(result.devkit_key ? kDevkitKey : kRetailKey, new_session);
    update.session_key(new_session, update_session);
    Aes128Decrypt(new_session).block(update.bytes.data() + descriptor + 0x20, check);
    if (std::memcmp(check, session, 16) != 0) fail("the update is not for this executable (image key mismatch)");

    image.resize(std::max(original_image_size, new_image_size), 0);
    if (image_source_offset) {
        need(image_source_offset, image_source_size, image.size(), "image delta source");
        need(image_target_offset, image_source_size, image.size(), "image delta target");
        std::memmove(image.data() + image_target_offset, image.data() + image_source_offset, image_source_size);
    }
    const auto image_target_size = std::uint64_t{image_target_offset} + image_source_size;
    if (image_target_size < original_image_size)
        std::fill(image.begin() + static_cast<std::ptrdiff_t>(image_target_size), image.begin() + original_image_size, std::uint8_t{0});
    const auto plain = decrypt_body(patch.subspan(update.bytes.size()), be16(update.bytes, format + 4), update_session);
    walk_blocks(plain, update, format, true,
                [&](std::span<const std::uint8_t> block) { apply_delta(block.subspan(24), window, image); });
    image.resize(new_image_size);
    result.bytes = std::move(image);
    return result;
}

} // namespace skate3::xex
