// SPDX-License-Identifier: GPL-3.0-only
// EB BIG v3 / RefPack / chunkref reading adapted from MIT-licensed tooling,
// Copyright (c) 2026 Skate 3 Custom Engine Layer contributors (via skate-3-rust-engine tools/owned_game).
#include "skate3/assets/big_archive.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/zlib_inflate.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace skate3::assets {
namespace {

[[noreturn]] void big_fail(const std::string& message) { throw std::runtime_error("BIG: " + message); }
[[noreturn]] void ref_fail(const std::string& message) { throw std::runtime_error("RefPack: " + message); }

std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
}

// Bounds-checked big-endian view (the Reader of binary.py).
struct View {
    std::span<const std::uint8_t> data;
    const char* what;
    void require(std::uint64_t offset, std::uint64_t length) const {
        if (offset > data.size() || length > data.size() - offset) big_fail(std::string("truncated ") + what);
    }
    std::span<const std::uint8_t> bytes(std::uint64_t offset, std::uint64_t length) const {
        require(offset, length);
        return data.subspan(static_cast<std::size_t>(offset), static_cast<std::size_t>(length));
    }
    std::uint32_t u8(std::uint64_t o) const { return bytes(o, 1)[0]; }
    std::uint32_t u16(std::uint64_t o) const {
        auto b = bytes(o, 2);
        return std::uint32_t(b[0]) << 8 | b[1];
    }
    std::uint32_t u32(std::uint64_t o) const {
        auto b = bytes(o, 4);
        return std::uint32_t(b[0]) << 24 | std::uint32_t(b[1]) << 16 | std::uint32_t(b[2]) << 8 | b[3];
    }
};

std::string cstring_of(std::span<const std::uint8_t> bytes) {
    auto end = std::find(bytes.begin(), bytes.end(), std::uint8_t{0});
    return std::string(bytes.begin(), end);
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::string normalize(std::string_view s) {
    std::string out(s);
    std::replace(out.begin(), out.end(), '\\', '/');
    return out;
}

std::vector<std::uint8_t> decompress_chunkref(std::span<const std::uint8_t> data, std::uint64_t expected_size) {
    static constexpr char magic[] = "chunkref";
    View r{data, "chunkref"};
    if (std::memcmp(r.bytes(0, 8).data(), magic, 8) != 0 || r.u32(8) != 2) big_fail("invalid chunkref header");
    const std::uint64_t total = r.u32(12), chunk_size = r.u32(16), chunk_count = r.u32(20), alignment = r.u32(24);
    if (total != expected_size || chunk_size == 0 || chunk_count == 0 || alignment == 0 || alignment > 4096 ||
        (alignment & (alignment - 1)) != 0)
        big_fail("invalid chunkref dimensions");

    std::vector<std::uint8_t> out;
    out.reserve(static_cast<std::size_t>(std::min<std::uint64_t>(total, 256ull << 20)));
    std::uint64_t cursor = 28;
    for (std::uint64_t i = 0; i < chunk_count; ++i) {
        const std::uint64_t payload = align_up(cursor + 8, alignment);
        const std::uint64_t descriptor = payload - 8;
        const std::uint64_t packed_size = r.u32(descriptor);
        const std::uint32_t method = r.u32(descriptor + 4);
        auto packed = r.bytes(payload, packed_size);
        const std::uint64_t expected_chunk = std::min<std::uint64_t>(chunk_size, total - out.size());
        std::vector<std::uint8_t> decoded;
        switch (method) {
        case 0:
        case 4: decoded.assign(packed.begin(), packed.end()); break;
        case 2: decoded = refpack_decompress(packed, static_cast<std::size_t>(expected_chunk)); break;
        case 3: decoded = zlib_decompress(packed, static_cast<std::size_t>(expected_chunk)); break;
        default: big_fail("unsupported chunkref method " + std::to_string(method));
        }
        if (decoded.size() != expected_chunk)
            big_fail("chunkref chunk decoded to " + std::to_string(decoded.size()) + " bytes; expected " +
                     std::to_string(expected_chunk));
        out.insert(out.end(), decoded.begin(), decoded.end());
        cursor = payload + packed_size;
    }
    if (out.size() != total)
        big_fail("chunkref produced " + std::to_string(out.size()) + " bytes; expected " + std::to_string(total));
    return out;
}

} // namespace

std::vector<std::uint8_t> refpack_decompress(std::span<const std::uint8_t> data, std::optional<std::size_t> expected) {
    if (data.size() < 2) ref_fail("stream is too short");
    std::size_t pos = 0;
    std::optional<std::uint64_t> header_size;
    if (data[1] == 0xFB && (data[0] == 0x10 || data[0] == 0x90)) {
        if (data[0] & 0x80) {
            if (data.size() < 6) ref_fail("truncated extended header");
            header_size = std::uint64_t(data[2]) << 24 | std::uint64_t(data[3]) << 16 | std::uint64_t(data[4]) << 8 | data[5];
            pos = 6;
        } else {
            if (data.size() < 5) ref_fail("truncated header");
            header_size = std::uint64_t(data[2]) << 16 | std::uint64_t(data[3]) << 8 | data[4];
            pos = 5;
        }
    }
    if (!expected) {
        if (header_size) expected = static_cast<std::size_t>(*header_size);
    } else if (header_size && *header_size != *expected) {
        ref_fail("header size " + std::to_string(*header_size) + " differs from archive size " + std::to_string(*expected));
    }

    std::vector<std::uint8_t> out;
    // A command expands at most ~257:1, so a bogus declared size cannot force a huge reservation.
    out.reserve(expected ? std::min<std::size_t>(*expected, data.size() * 260 + 16) : data.size() * 4);

    auto grow_check = [&](std::size_t add) {
        if (expected && out.size() + add > *expected) ref_fail("output exceeds declared size");
    };
    auto literal = [&](std::size_t count) {
        if (count > data.size() - pos) ref_fail("truncated literal");
        grow_check(count);
        out.insert(out.end(), data.begin() + static_cast<std::ptrdiff_t>(pos),
                   data.begin() + static_cast<std::ptrdiff_t>(pos + count));
        pos += count;
    };
    auto backref = [&](std::size_t distance, std::size_t count) {
        if (distance == 0 || distance > out.size())
            ref_fail("back-reference distance " + std::to_string(distance) + " exceeds " + std::to_string(out.size()) +
                     " output bytes");
        grow_check(count);
        const std::size_t base = out.size();
        out.resize(base + count);
        std::uint8_t* dst = out.data() + base;
        const std::uint8_t* src = dst - distance;
        if (distance >= count) std::memcpy(dst, src, count);
        else for (std::size_t i = 0; i < count; ++i) dst[i] = src[i]; // overlapping: byte-wise
    };

    while (pos < data.size()) {
        const std::uint32_t control = data[pos++];
        if (control < 0x80) {
            if (pos >= data.size()) ref_fail("truncated two-byte command");
            const std::uint32_t b1 = data[pos++];
            literal(control & 0x03);
            backref(((control & 0x60) << 3) + b1 + 1, ((control >> 2) & 0x07) + 3);
        } else if (control < 0xC0) {
            if (pos + 2 > data.size()) ref_fail("truncated three-byte command");
            const std::uint32_t b1 = data[pos], b2 = data[pos + 1];
            pos += 2;
            literal(b1 >> 6);
            backref(((b1 & 0x3F) << 8) + b2 + 1, (control & 0x3F) + 4);
        } else if (control < 0xE0) {
            if (pos + 3 > data.size()) ref_fail("truncated four-byte command");
            const std::uint32_t b1 = data[pos], b2 = data[pos + 1], b3 = data[pos + 2];
            pos += 3;
            literal(control & 0x03);
            backref(((control & 0x10) << 12) + (b1 << 8) + b2 + 1, ((control & 0x0C) << 6) + b3 + 5);
        } else if (control < 0xFC) {
            literal(((control & 0x1F) << 2) + 4);
        } else {
            literal(control & 0x03);
            break;
        }
    }
    if (expected && out.size() != *expected)
        ref_fail("produced " + std::to_string(out.size()) + " bytes; expected " + std::to_string(*expected));
    return out;
}

BigArchive::BigArchive(const std::filesystem::path& file) : path_(file) {
    std::error_code ec;
    file_size_ = skate3::io::file_size(file, ec);
    if (ec) big_fail(file.string() + ": cannot stat file");
    skate3::io::ifstream in(file, std::ios::binary);
    if (!in) big_fail(file.string() + ": cannot open file");

    std::vector<std::uint8_t> header(48);
    in.read(reinterpret_cast<char*>(header.data()), 48);
    if (in.gcount() != 48) big_fail(file.string() + ": truncated BIG header");
    const std::uint64_t index_size = View{header, "BIG header"}.u32(12);
    const std::uint64_t names_size = View{header, "BIG header"}.u32(16);
    const std::uint64_t metadata_size = index_size + names_size;
    if (metadata_size > file_size_) big_fail("BIG index/name blocks exceed file");
    std::vector<std::uint8_t> meta(static_cast<std::size_t>(metadata_size));
    in.clear();
    in.seekg(0);
    in.read(reinterpret_cast<char*>(meta.data()), static_cast<std::streamsize>(meta.size()));
    if (static_cast<std::uint64_t>(in.gcount()) != metadata_size) big_fail("truncated BIG index");

    View r{meta, "BIG index"};
    if (r.u16(0) != 0x4542) big_fail("not an EB BIG archive");
    const std::uint32_t version = r.u16(2);
    if (version != 3) big_fail("unsupported EB BIG version " + std::to_string(version));
    const std::uint64_t count = r.u32(4);
    if (count > 1'000'000) big_fail("unreasonable BIG entry count " + std::to_string(count));
    const std::uint32_t flags = r.u16(8);
    const std::uint32_t shift = r.u8(10);
    if (shift > 31) big_fail("invalid BIG alignment shift " + std::to_string(shift));
    const std::uint64_t name_record_size = r.u8(20), directory_record_size = r.u8(21);
    if (name_record_size < 3 || directory_record_size < 2) big_fail("invalid BIG name record sizing");

    const std::uint64_t entry_size = (flags & 1) ? 20 : 16;
    const std::uint64_t entries_start = 48, entries_bytes = entry_size * count;
    const std::uint64_t compression_start = entries_start + align_up(entries_bytes, 16);
    const std::uint64_t names_start = index_size;
    const std::uint64_t directories_start = names_start + align_up(name_record_size * count, 16);
    r.require(entries_start, entries_bytes);
    r.require(compression_start, count);
    r.require(names_start, name_record_size * count);

    std::vector<std::string> directories;
    for (std::uint64_t cursor = directories_start; cursor + directory_record_size <= metadata_size;
         cursor += directory_record_size)
        directories.push_back(cstring_of(r.bytes(cursor, directory_record_size)));

    entries_.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i) {
        const std::uint64_t eo = entries_start + i * entry_size;
        const std::uint64_t file_offset = std::uint64_t(r.u32(eo)) << shift;
        const std::uint32_t declared_stored = r.u32(eo + 4);
        std::uint32_t unpacked = r.u32(eo + 8);
        if (unpacked == 0) unpacked = declared_stored;
        const std::uint32_t stored = declared_stored ? declared_stored : unpacked;
        const std::uint32_t compression = r.u8(compression_start + i);
        const std::uint64_t nr = names_start + i * name_record_size;
        const std::uint32_t dir_index = r.u16(nr);
        const std::string filename = cstring_of(r.bytes(nr + 2, name_record_size - 2));
        const std::string directory = dir_index < directories.size() ? directories[dir_index] : ".";
        const std::string archive_path = (directory.empty() || directory == ".") ? filename : directory + "/" + filename;
        if (stored > file_size_ || file_offset > file_size_ - stored) big_fail(archive_path + ": payload exceeds BIG archive");
        BigEntry e;
        e.index = static_cast<std::uint32_t>(i);
        e.path = normalize(archive_path);
        e.offset = file_offset;
        e.stored_size = stored;
        e.unpacked_size = unpacked;
        e.compression = static_cast<std::uint8_t>(compression);
        entries_.push_back(std::move(e));
    }
}

// lower(text) == lowered, without building lower(text) (BigArchive::find compared every entry's lowered copy: allocations
// per entry per lookup, the start-up's dropper objects and cell reads; research/PERFORMANCE.md).
static bool lowers_to(std::string_view text, std::string_view lowered) {
    if (text.size() != lowered.size()) return false;
    for (std::size_t i = 0; i < text.size(); ++i)
        if (static_cast<char>(std::tolower(static_cast<unsigned char>(text[i]))) != lowered[i]) return false;
    return true;
}

const BigEntry* BigArchive::find(std::string_view query) const {
    const std::string q = normalize(query);
    for (const BigEntry& e : entries_)
        if (e.path == q) return &e;
    const std::string lq = lower(q);
    for (const BigEntry& e : entries_)
        if (lowers_to(e.path, lq)) return &e;
    if (q.find('/') != std::string::npos) return nullptr;
    const BigEntry* found = nullptr;
    for (const BigEntry& e : entries_) {
        const std::size_t slash = e.path.rfind('/');
        const std::string_view name = slash == std::string::npos ? std::string_view(e.path) : std::string_view(e.path).substr(slash + 1);
        if (!lowers_to(name, lq)) continue;
        if (found) return nullptr; // ambiguous
        found = &e;
    }
    return found;
}

std::vector<std::uint8_t> BigArchive::read(const BigEntry& entry) const {
    skate3::io::ifstream in(path_, std::ios::binary);
    if (!in) big_fail(path_.string() + ": cannot open file");
    in.seekg(static_cast<std::streamoff>(entry.offset));
    std::vector<std::uint8_t> packed(entry.stored_size);
    in.read(reinterpret_cast<char*>(packed.data()), static_cast<std::streamsize>(packed.size()));
    if (!in || static_cast<std::uint64_t>(in.gcount()) != entry.stored_size) big_fail(entry.path + ": truncated BIG payload");
    std::vector<std::uint8_t> decoded;
    switch (entry.compression) {
    case 0: decoded = std::move(packed); break;
    case 1: decoded = refpack_decompress(packed, entry.unpacked_size); break;
    case 2: case 3: case 4: decoded = decompress_chunkref(packed, entry.unpacked_size); break;
    default: big_fail(entry.path + ": unsupported BIG compression " + std::to_string(entry.compression));
    }
    if (decoded.size() != entry.unpacked_size)
        big_fail(entry.path + ": decoded to " + std::to_string(decoded.size()) + " bytes; expected " +
                 std::to_string(entry.unpacked_size));
    return decoded;
}

std::vector<std::uint8_t> BigArchive::read_range(const BigEntry& entry, std::uint64_t offset, std::uint64_t size) const {
    if (entry.compression != 0) big_fail(entry.path + ": range read of a compressed entry");
    if (offset > entry.stored_size || size > entry.stored_size - offset) big_fail(entry.path + ": range past the entry");
    skate3::io::ifstream in(path_, std::ios::binary);
    if (!in) big_fail(path_.string() + ": cannot open file");
    in.seekg(static_cast<std::streamoff>(entry.offset + offset));
    std::vector<std::uint8_t> out(static_cast<std::size_t>(size));
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!in || static_cast<std::uint64_t>(in.gcount()) != size) big_fail(entry.path + ": truncated BIG payload");
    return out;
}

} // namespace skate3::assets
