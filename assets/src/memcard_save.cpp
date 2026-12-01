// SPDX-License-Identifier: GPL-3.0-only
// ==== saves ==== EA memcard save files (SKATER.P): the MC02 wrapper, the CRC'd payload and its chunk tree of tuple-stream
// components, read and written losslessly (skate3/assets/memcard_save.hpp, research/SAVE_FORMAT.md).
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include "skate3/assets/memcard_save.hpp"
#include "skate3/io/long_path.hpp"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace skate3::assets {
namespace {

std::uint32_t word(std::span<const std::uint8_t> b, std::size_t at) {
    if (at > b.size() || b.size() - at < 4) throw std::runtime_error("memcard save: truncated word");
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3];
}
void put(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<std::uint8_t>(v >> shift));
}
void store(std::span<std::uint8_t> b, std::size_t at, std::uint32_t v) {
    for (unsigned i = 0; i < 4; ++i) b[at + i] = static_cast<std::uint8_t>(v >> (24 - 8 * i));
}
std::size_t align4(std::size_t n) { return (n + 3) & ~std::size_t(3); }

// One chunk at `at` (header included) inside [at, end). Returns the bytes it spans (16 + align4(length)).
std::size_t parse_chunk(std::span<const std::uint8_t> b, std::size_t at, std::size_t end, unsigned depth, MemcardChunk& out) {
    if (depth > 32) throw std::runtime_error("memcard save: chunks nested too deep");
    if (end < at || end - at < 16) throw std::runtime_error("memcard save: truncated chunk header");
    out.tag = word(b, at);
    out.version = word(b, at + 4);
    const std::size_t length = word(b, at + 8);
    std::copy_n(b.begin() + static_cast<std::ptrdiff_t>(at + 12), 4, out.flags.begin());
    const std::size_t span = 16 + align4(length);
    if (span > end - at) throw std::runtime_error("memcard save: chunk exceeds its parent");
    if (out.group()) {
        for (std::size_t child = at + 16; child < at + 16 + length;) {
            auto& c = out.children.emplace_back();
            child += parse_chunk(b, child, at + 16 + length, depth + 1, c);
        }
        out.slack.assign(b.begin() + static_cast<std::ptrdiff_t>(at + 16 + length), b.begin() + static_cast<std::ptrdiff_t>(at + span));
    } else {
        if (length < 16) throw std::runtime_error("memcard save: leaf shorter than its header");
        const auto body = b.subspan(at + 16, length - 16);
        std::size_t i = 0;
        while (body.size() - i >= 4) {
            const std::size_t width = word(body, i);
            if (width > body.size() - i - 4) break;
            if (width == 0 && body.size() - i - 4 <= 1) break; // the terminator: width 0 and one byte
            out.tuples.emplace_back(body.begin() + static_cast<std::ptrdiff_t>(i + 4), body.begin() + static_cast<std::ptrdiff_t>(i + 4 + width));
            i += 4 + width;
        }
        out.tail.assign(body.begin() + static_cast<std::ptrdiff_t>(i), body.end());
        out.slack.assign(b.begin() + static_cast<std::ptrdiff_t>(at + length), b.begin() + static_cast<std::ptrdiff_t>(at + span));
    }
    return span;
}

void emit_chunk(const MemcardChunk& c, std::vector<std::uint8_t>& out) {
    const std::size_t head = out.size();
    put(out, c.tag);
    put(out, c.version);
    put(out, 0); // length, below
    out.insert(out.end(), c.flags.begin(), c.flags.end());
    std::size_t length;
    if (c.group()) {
        for (const auto& child : c.children) emit_chunk(child, out);
        length = out.size() - head - 16;
    } else {
        for (const auto& t : c.tuples) {
            put(out, static_cast<std::uint32_t>(t.size()));
            out.insert(out.end(), t.begin(), t.end());
        }
        if (c.tail.empty()) out.insert(out.end(), 5, std::uint8_t{0}); // EndWriteChunk's terminator: a width-0 tuple and one zero byte
        else out.insert(out.end(), c.tail.begin(), c.tail.end());
        length = out.size() - head;
    }
    if (length > 0xFFFFFFFFu) throw std::runtime_error("memcard save: chunk too large");
    store(out, head + 8, static_cast<std::uint32_t>(length));
    // the reader steps 16 + align4(length) from the header: a leaf's span ends 16 bytes past its length, a group's at its children
    const std::size_t span_end = head + 16 + align4(length);
    const std::size_t slack = span_end - out.size();
    if (c.slack.size() == slack) out.insert(out.end(), c.slack.begin(), c.slack.end());
    else out.insert(out.end(), slack, std::uint8_t{0});
}

void atomic_write(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) {
    if (!path.parent_path().empty()) skate3::io::create_directories(path.parent_path());
    auto temporary = path;
    temporary += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".tmp";
    try {
        {
            skate3::io::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            file.close();
            if (!file) throw std::runtime_error("memcard save: write failed");
        }
#if defined(_WIN32)
        // MOVEFILE_WRITE_THROUGH only flushes the rename: flush the temp file's data first, or a power loss after the
        // rename can leave the replaced file empty.
        const HANDLE handle = CreateFileW(skate3::io::long_path(temporary).c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE) throw std::runtime_error("memcard save: cannot reopen the temporary file");
        const BOOL flushed = FlushFileBuffers(handle);
        CloseHandle(handle);
        if (!flushed) throw std::runtime_error("memcard save: flush failed");
        if (!MoveFileExW(skate3::io::long_path(temporary).c_str(), skate3::io::long_path(path).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            throw std::runtime_error("memcard save: atomic replace failed");
#else
        skate3::io::rename(temporary, path);
#endif
    } catch (...) {
        std::error_code ignored;
        skate3::io::remove(temporary, ignored);
        throw;
    }
}

} // namespace

std::uint32_t ea_memcard_crc(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 4) return 0;
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> t{};
        for (std::uint32_t i = 0; i < 256; ++i) {
            auto v = i << 24;
            for (int bit = 0; bit < 8; ++bit) v = (v << 1) ^ ((v & 0x80000000u) ? 0x04C11DB7u : 0u);
            t[i] = v;
        }
        return t;
    }();
    auto crc = ~word(bytes, 0);
    for (const auto byte : bytes.subspan(4)) crc = table[crc >> 24] ^ (crc << 8) ^ byte;
    return ~crc;
}
std::uint32_t ea_memcard_payload_crc(std::span<const std::uint8_t> payload) {
    const auto crc = ea_memcard_crc(payload.size() >= 4 ? payload.subspan(4) : payload);
    return crc ? crc : 0xFFFFFFFFu;
}

MemcardChunk* MemcardChunk::find(std::uint32_t t) {
    if (tag == t) return this;
    for (auto& c : children)
        if (auto* f = c.find(t)) return f;
    return nullptr;
}
const MemcardChunk* MemcardChunk::find(std::uint32_t t) const { return const_cast<MemcardChunk*>(this)->find(t); }

MemcardSave decode_memcard_save(std::span<const std::uint8_t> file, bool check_crc) {
    MemcardSave save;
    std::span<const std::uint8_t> payload = file;
    if (file.size() >= 4 && std::memcmp(file.data(), "MC02", 4) == 0) {
        if (file.size() != kMemcardWrapperSize + kMemcardPayloadSize || word(file, 4) != file.size() || word(file, 12) != kMemcardPayloadSize)
            throw std::runtime_error("memcard save: MC02 wrapper sizes do not match the file");
        std::copy_n(file.begin(), kMemcardWrapperSize, save.wrapper.begin());
        payload = file.subspan(kMemcardWrapperSize);
        if (check_crc && (word(file, 0x14) != ea_memcard_crc(payload) || word(file, 0x18) != ea_memcard_crc(file.first(0x18))))
            throw std::runtime_error("memcard save: MC02 wrapper CRC mismatch");
    } else save.wrapped = false;
    if (payload.size() != kMemcardPayloadSize) throw std::runtime_error("memcard save: payload is not 0x280004 bytes");
    if (check_crc && word(payload, 0) != ea_memcard_payload_crc(payload)) throw std::runtime_error("memcard save: payload CRC mismatch");
    if (word(payload, 20) != kMemcardRootTag) throw std::runtime_error("memcard save: MEMCARD_ROOT missing");
    save.payload.assign(payload.begin(), payload.end());
    parse_chunk(payload, 20, payload.size(), 0, save.root);
    if (!save.root.group()) throw std::runtime_error("memcard save: MEMCARD_ROOT is not a group");
    return save;
}

std::vector<std::uint8_t> encode_memcard_save(const MemcardSave& save) {
    std::vector<std::uint8_t> payload = save.payload;
    payload.resize(kMemcardPayloadSize, std::uint8_t{0});
    std::size_t old_span = 0;
    if (word(payload, 20) == kMemcardRootTag) old_span = 16 + align4(word(payload, 28));
    std::vector<std::uint8_t> tree;
    emit_chunk(save.root, tree);
    if (tree.size() > payload.size() - 20) throw std::runtime_error("memcard save: the components no longer fit the 0x280004-byte payload");
    std::copy(tree.begin(), tree.end(), payload.begin() + 20);
    if (old_span > tree.size()) std::fill(payload.begin() + 20 + static_cast<std::ptrdiff_t>(tree.size()),
                                          payload.begin() + 20 + static_cast<std::ptrdiff_t>(std::min(old_span, payload.size() - 20)), std::uint8_t{0});
    store(payload, 0, ea_memcard_payload_crc(payload));
    if (!save.wrapped) return payload;
    std::vector<std::uint8_t> file(save.wrapper.begin(), save.wrapper.end());
    std::memcpy(file.data(), "MC02", 4);
    store(file, 4, static_cast<std::uint32_t>(kMemcardWrapperSize + kMemcardPayloadSize));
    store(file, 12, static_cast<std::uint32_t>(kMemcardPayloadSize));
    store(file, 0x14, ea_memcard_crc(payload));
    store(file, 0x18, ea_memcard_crc(std::span<const std::uint8_t>(file).first(0x18)));
    file.insert(file.end(), payload.begin(), payload.end());
    return file;
}

MemcardSave read_memcard_save(const std::filesystem::path& path) {
    skate3::io::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) throw std::runtime_error("memcard save: cannot open " + path.string());
    const auto size = static_cast<std::size_t>(in.tellg());
    if (size > 8u << 20) throw std::runtime_error("memcard save: file too large");
    std::vector<std::uint8_t> bytes(size);
    in.seekg(0);
    in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
    if (!in) throw std::runtime_error("memcard save: read failed");
    return decode_memcard_save(bytes);
}
void write_memcard_save(const std::filesystem::path& path, const MemcardSave& save) { atomic_write(path, encode_memcard_save(save)); }
void write_file_atomic(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) { atomic_write(path, bytes); }

std::vector<std::uint8_t> encode_memcard_chunk(const MemcardChunk& c) {
    std::vector<std::uint8_t> out;
    emit_chunk(c, out);
    return out;
}
MemcardChunk decode_memcard_chunk(std::span<const std::uint8_t> bytes) {
    MemcardChunk c;
    if (bytes.size() < 16) throw std::runtime_error("memcard save: chunk shorter than its header");
    // a chunk handed over alone may lack its trailing slack: lay it out in a buffer that has it
    const std::size_t span = 16 + align4(word(bytes, 8));
    std::vector<std::uint8_t> padded(bytes.begin(), bytes.end());
    if (padded.size() < span) padded.resize(span, std::uint8_t{0});
    parse_chunk(padded, 0, padded.size(), 0, c);
    return c;
}

MemcardSave make_memcard_save(std::uint32_t root_version) {
    MemcardSave save;
    save.payload.assign(kMemcardPayloadSize, std::uint8_t{0});
    save.root.tag = kMemcardRootTag;
    save.root.version = root_version;
    save.root.flags = {1, 0, 0, 0};
    return save;
}

// ------------------------------------------------------------------ tuples
std::span<const std::uint8_t> TupleReader::any() {
    if (at_ >= tuples_->size()) throw std::runtime_error("memcard save: component has fewer fields than expected");
    return (*tuples_)[at_++];
}
std::span<const std::uint8_t> TupleReader::bytes(std::size_t width) {
    const auto b = any();
    if (b.size() != width)
        throw std::runtime_error("memcard save: field " + std::to_string(at_ - 1) + " is " + std::to_string(b.size()) + " bytes, expected " + std::to_string(width));
    return b;
}
std::uint8_t TupleReader::u8() { return bytes(1)[0]; }
std::uint32_t TupleReader::u32() { return word(bytes(4), 0); }
std::uint64_t TupleReader::u64() { const auto b = bytes(8); return std::uint64_t(word(b, 0)) << 32 | word(b, 4); }
float TupleReader::f32() { return std::bit_cast<float>(u32()); }
std::string TupleReader::text(std::size_t width) {
    const auto b = bytes(width);
    const auto end = std::find(b.begin(), b.end(), std::uint8_t{0});
    return std::string(b.begin(), end);
}

void TupleWriter::u32(std::uint32_t v) { std::vector<std::uint8_t> b; put(b, v); tuples.push_back(std::move(b)); }
void TupleWriter::u64(std::uint64_t v) { std::vector<std::uint8_t> b; put(b, static_cast<std::uint32_t>(v >> 32)); put(b, static_cast<std::uint32_t>(v)); tuples.push_back(std::move(b)); }
void TupleWriter::f32(float v) { u32(std::bit_cast<std::uint32_t>(v)); }
void TupleWriter::text(std::string_view s, std::size_t width) {
    std::vector<std::uint8_t> b(width, 0);
    std::copy_n(s.begin(), std::min(s.size(), width), b.begin());
    tuples.push_back(std::move(b));
}

} // namespace skate3::assets
