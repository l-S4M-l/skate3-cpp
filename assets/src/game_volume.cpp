// SPDX-License-Identifier: GPL-3.0-only
// ==== iso playtest ==== Disc image (XDVDFS) and STFS package files, read in place (game_volume.hpp).
#include "skate3/assets/game_volume.hpp"

#include "skate3/io/long_path.hpp"
#include "skate3/io/virtual_files.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <stdexcept>
#include <streambuf>
#include <unordered_map>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace skate3::assets {
namespace {

namespace fs = std::filesystem;

[[noreturn]] void fail(const fs::path& path, const std::string& what) {
    throw std::runtime_error("game volume " + io::plain_path(path).string() + ": " + what);
}

// ---------------------------------------------------------------- one open file, read at any offset from any thread

class RandomFile {
public:
    explicit RandomFile(const fs::path& path) : path_(path) {
#ifdef _WIN32
        handle_ = CreateFileW(io::long_path(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_RANDOM_ACCESS, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE) fail(path, "cannot open (error " + std::to_string(GetLastError()) + ")");
        LARGE_INTEGER size{};
        if (!GetFileSizeEx(handle_, &size)) { CloseHandle(handle_); fail(path, "cannot read its size"); }
        size_ = static_cast<std::uint64_t>(size.QuadPart);
#else
        fd_ = ::open(path.c_str(), O_RDONLY);
        if (fd_ < 0) fail(path, "cannot open");
        size_ = static_cast<std::uint64_t>(::lseek(fd_, 0, SEEK_END));
#endif
    }
    ~RandomFile() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
        if (fd_ >= 0) ::close(fd_);
#endif
    }
    RandomFile(const RandomFile&) = delete;
    RandomFile& operator=(const RandomFile&) = delete;

    std::uint64_t size() const { return size_; }
    // Up to `n` bytes at `offset` (fewer only at the end of the file).
    std::size_t read(std::uint64_t offset, void* out, std::size_t n) const {
        std::size_t done = 0;
        auto* dst = static_cast<std::uint8_t*>(out);
        while (done < n) {
            const std::uint64_t at = offset + done;
            if (at >= size_) break;
            const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>({n - done, size_ - at, 1u << 30}));
#ifdef _WIN32
            OVERLAPPED where{};
            where.Offset = static_cast<DWORD>(at & 0xFFFFFFFFu);
            where.OffsetHigh = static_cast<DWORD>(at >> 32);
            DWORD got = 0;
            if (!ReadFile(handle_, dst + done, static_cast<DWORD>(want), &got, &where) || got == 0) break;
#else
            const ssize_t got = ::pread(fd_, dst + done, want, static_cast<off_t>(at));
            if (got <= 0) break;
#endif
            done += static_cast<std::size_t>(got);
        }
        return done;
    }
    void read_exact(std::uint64_t offset, void* out, std::size_t n) const {
        if (read(offset, out, n) != n) fail(path_, "truncated (wanted " + std::to_string(n) + " bytes at " + std::to_string(offset) + ")");
    }
    std::vector<std::uint8_t> bytes(std::uint64_t offset, std::size_t n) const {
        std::vector<std::uint8_t> out(n);
        read_exact(offset, out.data(), n);
        return out;
    }

private:
    fs::path path_;
    std::uint64_t size_ = 0;
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

// ---------------------------------------------------------------- names and keys

std::wstring lower(std::wstring text) {
#ifdef _WIN32
    if (!text.empty()) CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
#else
    for (auto& c : text) c = static_cast<wchar_t>(std::towlower(c));
#endif
    return text;
}

std::wstring latin1(const std::uint8_t* bytes, std::size_t n) {
    std::wstring out;
    out.reserve(n);
    for (std::size_t i = 0; i < n; ++i) out.push_back(static_cast<wchar_t>(bytes[i]));
    return out;
}

bool unsafe_name(const std::wstring& name) {
    return name.empty() || name == L"." || name == L".." || name.find_first_of(L"/\\") != std::wstring::npos;
}

// A long_path() form path as lower-case segments ("\\?\" prefix kept as the first segment's text), '.' and '..' resolved.
std::vector<std::wstring> segments(const std::wstring& text) {
    std::vector<std::wstring> out;
    std::size_t i = 0;
    std::wstring prefix;
    if (text.starts_with(L"\\\\?\\") || text.starts_with(L"\\\\.\\")) { prefix = text.substr(0, 4); i = 4; }
    std::wstring current;
    auto flush = [&] {
        if (current.empty() || current == L".") { current.clear(); return; }
        if (current == L"..") { if (out.size() > 1) out.pop_back(); current.clear(); return; }
        out.push_back(lower(current));
        current.clear();
    };
    for (; i < text.size(); ++i) {
        if (text[i] == L'\\' || text[i] == L'/') flush();
        else current.push_back(text[i]);
    }
    flush();
    if (!out.empty()) out.front() = lower(prefix) + out.front();
    return out;
}

// ---------------------------------------------------------------- the mounted volume

constexpr std::uint32_t kNoNode = 0xFFFFFFFFu;

struct Node {
    std::wstring name;            // as stored
    bool dir = false;
    std::uint64_t size = 0;
    std::uint64_t offset = 0;     // disc image: the file's byte offset in the image
    std::uint32_t first_block = 0, blocks = 0;
    bool contiguous = false;      // package: blocks numbered one after another
    std::vector<std::uint32_t> children;
};

constexpr std::uint32_t kStfsBlock = 0x1000;
constexpr std::uint32_t kPerTable = 0xAA;     // data blocks one level-0 hash table covers
constexpr std::uint32_t kPerLevel1 = 0x70E4;  // data blocks one level-1 hash table covers

struct Volume {
    fs::path path;                       // plain form, for logs
    fs::path long_form;                  // long_path(path), what the file reads open
    std::vector<std::wstring> key;       // segments(long_form)
    MountedContainer info;
    fs::file_time_type time{};
    std::vector<Node> nodes;             // [0] = the container's root folder
    std::unordered_map<std::wstring, std::uint32_t> by_path; // lower-case inner path, '\' separated -> node

    // packages
    std::uint64_t first_table = 0;
    std::uint32_t shift = 0, allocated = 0;
    std::uint8_t separation = 0;
    std::uint64_t top_copy = 0;          // which copy of the top hash table is current (0 or 0x1000)
    mutable std::mutex chain_mutex;
    mutable std::unordered_map<std::uint32_t, std::shared_ptr<const std::vector<std::uint32_t>>> chains; // node -> blocks

    std::uint64_t block_offset(std::uint32_t block) const {
        std::uint64_t backing = (static_cast<std::uint64_t>((block + kPerTable) / kPerTable) << shift) + block;
        if (block >= kPerTable) {
            backing += static_cast<std::uint64_t>((block + kPerLevel1) / kPerLevel1) << shift;
            if (block >= kPerLevel1) backing += std::uint64_t(1) << shift;
        }
        return first_table + (backing << 12);
    }
};

// Hash-table bytes, one 4 KB block read per table (package walks touch the same few tables over and over).
class BlockCache {
public:
    explicit BlockCache(const RandomFile& file) : file_(file) {}
    std::uint8_t byte(std::uint64_t offset) {
        const std::uint64_t start = offset & ~std::uint64_t(kStfsBlock - 1);
        auto it = blocks_.find(start);
        if (it == blocks_.end()) {
            std::vector<std::uint8_t> block(kStfsBlock, 0);
            file_.read(start, block.data(), block.size());
            it = blocks_.emplace(start, std::move(block)).first;
        }
        return it->second[static_cast<std::size_t>(offset - start)];
    }
private:
    const RandomFile& file_;
    std::unordered_map<std::uint64_t, std::vector<std::uint8_t>> blocks_;
};

std::uint32_t next_block(const Volume& v, BlockCache& cache, std::uint32_t block) {
    const std::uint64_t step0 = v.shift ? 0xAC : 0xAB, step1 = v.shift ? 0x723A : 0x718F; // backing blocks between level-0 / level-1 tables
    std::uint64_t table = 0;
    if (block >= kPerTable) {
        table = std::uint64_t(block / kPerTable) * step0 + (std::uint64_t(block / kPerLevel1 + 1) << v.shift);
        if (block >= kPerLevel1) table += std::uint64_t(1) << v.shift;
    }
    const auto table_at = [&](std::uint64_t backing) { return v.first_table + (backing << 12); };
    // Which copy of a table is current (only packages with two-block tables have a second copy): the descriptor's bit 1 for the top
    // table, the status bit 0x40 of its entry in the table above for the others.
    const auto copy_of = [&](std::uint64_t entry) { return v.shift ? std::uint64_t(cache.byte(entry + 0x14) & 0x40) << 6 : 0; };
    const std::uint64_t top = v.top_copy;
    std::uint64_t at = table_at(table) + std::uint64_t(block % kPerTable) * 0x18;
    if (v.allocated <= kPerTable) at += top;
    else if (v.allocated <= kPerLevel1) at += copy_of(table_at(step0) + top + std::uint64_t(block / kPerTable) * 0x18);
    else { // the top is a level-2 table (over 0x70E4 blocks): its entry picks the level-1 table's copy, that one's the level-0 table's.
        // Before (2026-12-13) the level-1 table was taken as the top: every link from block 0x70E4 on read another entry, which broke
        // the fragmented files of a large package (a player's Danny Way's Hawaiian Dream: its .big's last 8 MB unreadable)
        const std::uint64_t level1 = block < kPerLevel1 ? step0 : (std::uint64_t(1) << v.shift) + std::uint64_t(block / kPerLevel1) * step1;
        const std::uint64_t level1_copy = copy_of(table_at(step1) + top + std::uint64_t(block / kPerLevel1) * 0x18);
        at += copy_of(table_at(level1) + level1_copy + std::uint64_t((block / kPerTable) % kPerTable) * 0x18);
    }
    return std::uint32_t(cache.byte(at + 0x15)) << 16 | std::uint32_t(cache.byte(at + 0x16)) << 8 | cache.byte(at + 0x17);
}

std::uint32_t u32le(const std::uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | std::uint32_t(p[3]) << 24; }
std::uint32_t u32be(const std::uint8_t* p) { return std::uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
std::uint32_t u24le(const std::uint8_t* p) { return p[0] | p[1] << 8 | std::uint32_t(p[2]) << 16; }
std::uint16_t u16le(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }

// ---------------------------------------------------------------- XDVDFS

constexpr std::uint32_t kSector = 2048;
constexpr char kDiscMagic[] = "MICROSOFT*XBOX*MEDIA";
// Game-partition offsets: game-only image, XGD2 (most 360 discs, Skate 3), XGD3, original-Xbox XGD1.
constexpr std::array<std::uint64_t, 4> kPartitions{0, 0x0FD90000, 0x02080000, 0x18300000};

std::optional<std::uint64_t> disc_partition(const RandomFile& file, std::uint32_t* root_sector = nullptr, std::uint32_t* root_size = nullptr) {
    for (const std::uint64_t partition : kPartitions) {
        const std::uint64_t at = partition + 32ull * kSector;
        if (at + kSector > file.size()) continue;
        std::array<std::uint8_t, kSector> sector{};
        if (file.read(at, sector.data(), sector.size()) != sector.size()) continue;
        if (std::memcmp(sector.data(), kDiscMagic, 20) != 0 || std::memcmp(sector.data() + 0x7EC, kDiscMagic, 20) != 0) continue;
        if (root_sector) *root_sector = u32le(sector.data() + 20);
        if (root_size) *root_size = u32le(sector.data() + 24);
        return partition;
    }
    return std::nullopt;
}

void read_disc_directory(Volume& v, const RandomFile& file, std::uint64_t partition, std::uint32_t sector, std::uint32_t size,
                         std::uint32_t parent, int depth) {
    if (size == 0) return;
    if (depth > 32) fail(v.path, "folders nested too deep");
    const std::uint64_t base = partition + std::uint64_t(sector) * kSector;
    if (base + size > file.size()) fail(v.path, "a folder at sector " + std::to_string(sector) + " runs past the end of the image");
    const std::vector<std::uint8_t> table = file.bytes(base, size);
    std::vector<std::uint32_t> pending{0};
    std::vector<bool> seen(size / 4 + 1, false);
    while (!pending.empty()) {
        const std::uint32_t rel = pending.back();
        pending.pop_back();
        if (rel + 14 > size || seen[rel / 4]) continue;
        seen[rel / 4] = true;
        const std::uint8_t* e = table.data() + rel;
        const std::uint16_t left = u16le(e), right = u16le(e + 2);
        if (left == 0xFFFF && right == 0xFFFF) continue; // sector padding
        const std::uint32_t start = u32le(e + 4), length = u32le(e + 8);
        const std::uint8_t attributes = e[12], name_length = e[13];
        if (rel + 14u + name_length > size) fail(v.path, "a name runs past its folder at sector " + std::to_string(sector));
        const std::wstring name = latin1(e + 14, name_length);
        if (unsafe_name(name)) fail(v.path, "an unsafe or empty name in the folder at sector " + std::to_string(sector));
        const auto index = static_cast<std::uint32_t>(v.nodes.size());
        Node node;
        node.name = name;
        node.dir = (attributes & 0x10) != 0;
        if (!node.dir) {
            node.size = length;
            node.offset = partition + std::uint64_t(start) * kSector;
            if (node.offset + node.size > file.size()) fail(v.path, "a file runs past the end of the image");
        }
        v.nodes.push_back(std::move(node));
        v.nodes[parent].children.push_back(index);
        if (v.nodes[index].dir) read_disc_directory(v, file, partition, start, length, index, depth + 1);
        if (left) pending.push_back(std::uint32_t(left) * 4);
        if (right) pending.push_back(std::uint32_t(right) * 4);
    }
}

void mount_disc(Volume& v, const RandomFile& file) {
    std::uint32_t root_sector = 0, root_size = 0;
    const auto partition = disc_partition(file, &root_sector, &root_size);
    if (!partition) fail(v.path, "not an Xbox 360 game disc image (no XDVDFS volume found)");
    v.info.kind = ContainerKind::disc_image;
    v.info.partition = *partition;
    read_disc_directory(v, file, *partition, root_sector, root_size, 0, 0);
}

// ---------------------------------------------------------------- STFS

bool is_package_header(const std::uint8_t* head, std::size_t n) {
    if (n < 0x380) return false;
    const bool magic = std::memcmp(head, "LIVE", 4) == 0 || std::memcmp(head, "PIRS", 4) == 0 || std::memcmp(head, "CON ", 4) == 0;
    return magic && head[0x379] == 0x24;
}

void mount_package(Volume& v, const RandomFile& file) {
    if (file.size() < 0x1000) fail(v.path, "too small for an Xbox 360 package");
    const std::vector<std::uint8_t> h = file.bytes(0, 0x1000);
    if (!is_package_header(h.data(), h.size())) fail(v.path, "not an STFS package (CON / LIVE / PIRS)");
    v.info.kind = ContainerKind::package;
    const std::uint32_t header_size = u32be(&h[0x340]);
    v.info.content_type = u32be(&h[0x344]);
    v.info.title_id = u32be(&h[0x360]);
    for (std::size_t i = 0x411; i + 1 < 0x411 + 0x80; i += 2) { // UTF-16 BE, ASCII kept
        const std::uint16_t c = static_cast<std::uint16_t>(h[i] << 8 | h[i + 1]);
        if (!c) break;
        v.info.display_name.push_back(c < 0x80 ? static_cast<char>(c) : '?');
    }
    v.first_table = (std::uint64_t(header_size) + 0xFFF) & ~std::uint64_t(0xFFF);
    v.separation = h[0x37B];
    v.shift = (~v.separation) & 1; // hash tables take two blocks when bit 0 is clear
    // The CON package 8B9253EB... (DLC "Time is Money") sets the separation bit (one table block) but stores two copies of
    // each hash table: the first table's block-0 hash repeats one block later. Use two-block tables then (tools/setup/stfs.py).
    if (v.shift == 0 && v.first_table + kStfsBlock + 20 <= file.size()) {
        std::array<std::uint8_t, 20> a{}, b{};
        file.read_exact(v.first_table, a.data(), a.size());
        file.read_exact(v.first_table + kStfsBlock, b.data(), b.size());
        if (std::any_of(a.begin(), a.end(), [](std::uint8_t x) { return x != 0; }) && a == b) {
            v.shift = 1;
            // its descriptor's copy bit means nothing then: the current top table is the copy whose first entry is in use (status 0x80;
            // 8B9253EB...: copy 0 has no links, copy 1 does)
            std::array<std::uint8_t, 1> first{}, second{};
            file.read_exact(v.first_table + 0x14, first.data(), 1);
            file.read_exact(v.first_table + kStfsBlock + 0x14, second.data(), 1);
            v.top_copy = (first[0] & 0x80) == 0 && (second[0] & 0x80) != 0 ? kStfsBlock : 0;
        }
    } else if (v.shift) {
        v.top_copy = std::uint64_t(v.separation & 2) << 0xB;
    }
    const std::uint32_t table_blocks = h[0x37C] | h[0x37D] << 8;
    std::uint32_t block = u24le(&h[0x37E]);
    v.allocated = u32be(&h[0x395]);

    struct Raw { std::wstring name; bool folder, contiguous; std::uint32_t blocks, first; std::int16_t parent; std::uint32_t size; };
    std::vector<Raw> raw;
    BlockCache cache(file);
    for (std::uint32_t t = 0; t < table_blocks; ++t) {
        const std::uint64_t at = v.block_offset(block);
        if (at + kStfsBlock > file.size()) fail(v.path, "file table outside the package");
        const std::vector<std::uint8_t> table = file.bytes(at, kStfsBlock);
        for (std::size_t e = 0; e < 0x40; ++e) {
            const std::uint8_t* entry = table.data() + e * 0x40;
            const std::uint8_t flags = entry[0x28];
            const std::size_t length = flags & 0x3F;
            if (!length) continue;
            raw.push_back({latin1(entry, length), (flags & 0x80) != 0, (flags & 0x40) != 0, u24le(entry + 0x29), u24le(entry + 0x2F),
                           static_cast<std::int16_t>(entry[0x32] << 8 | entry[0x33]), u32be(entry + 0x34)});
        }
        if (t + 1 < table_blocks) block = next_block(v, cache, block);
    }
    std::vector<std::uint32_t> node_of(raw.size(), kNoNode);
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (unsafe_name(raw[i].name)) fail(v.path, "unsafe file name in the package");
        Node node;
        node.name = raw[i].name;
        node.dir = raw[i].folder;
        if (!node.dir) {
            node.size = raw[i].size;
            node.first_block = raw[i].first;
            node.blocks = raw[i].blocks;
            // (test hook SKATE3_STFS_FOLLOW_CHAINS=1: every file read through its hash-table chain, as a fragmented one is; the real-
            // package test then checks the chains against SETUP's extraction)
            static const bool follow_chains = [] {
#ifdef _MSC_VER
                char* e = nullptr;
                std::size_t n = 0;
                const bool on = _dupenv_s(&e, &n, "SKATE3_STFS_FOLLOW_CHAINS") == 0 && e && *e == '1';
                std::free(e);
                return on;
#else
                const char* e = std::getenv("SKATE3_STFS_FOLLOW_CHAINS");
                return e && *e == '1';
#endif
            }();
            node.contiguous = raw[i].contiguous && !follow_chains;
        }
        node_of[i] = static_cast<std::uint32_t>(v.nodes.size());
        v.nodes.push_back(std::move(node));
    }
    for (std::size_t i = 0; i < raw.size(); ++i) {
        const int parent = raw[i].parent;
        const bool rooted = parent < 0 || static_cast<std::size_t>(parent) >= raw.size() || !raw[parent].folder ||
                            static_cast<std::size_t>(parent) == i;
        v.nodes[rooted ? 0 : node_of[parent]].children.push_back(node_of[i]);
    }
}

// The data blocks of a package file in order (followed through the hash tables when not contiguous).
std::shared_ptr<const std::vector<std::uint32_t>> package_chain(const Volume& v, std::uint32_t index, const RandomFile& file) {
    std::lock_guard lock(v.chain_mutex);
    if (auto it = v.chains.find(index); it != v.chains.end()) return it->second;
    const Node& node = v.nodes[index];
    const std::uint64_t count = (node.size + kStfsBlock - 1) / kStfsBlock;
    auto chain = std::make_shared<std::vector<std::uint32_t>>();
    chain->reserve(static_cast<std::size_t>(count));
    BlockCache cache(file);
    std::uint32_t block = node.first_block;
    for (std::uint64_t i = 0; i < count; ++i) {
        chain->push_back(block);
        if (i + 1 < count) block = next_block(v, cache, block);
    }
    v.chains.emplace(index, chain);
    return chain;
}

// ---------------------------------------------------------------- reading one file

class VolumeFile final : public std::streambuf {
public:
    VolumeFile(const Volume& v, std::uint32_t index) : volume_(v), node_(v.nodes[index]), file_(v.long_form) {
        if (v.info.kind == ContainerKind::package && !node_.contiguous) chain_ = package_chain(v, index, file_);
        buffer_.resize(static_cast<std::size_t>(std::min<std::uint64_t>(node_.size ? node_.size : 1, 64 * 1024)));
        setg(buffer_.data(), buffer_.data(), buffer_.data());
    }

protected:
    int_type underflow() override {
        if (gptr() < egptr()) return traits_type::to_int_type(*gptr());
        const std::uint64_t at = position();
        if (at >= node_.size) return traits_type::eof();
        const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(buffer_.size(), node_.size - at));
        const std::size_t got = read_at(at, buffer_.data(), want);
        base_ = at;
        setg(buffer_.data(), buffer_.data(), buffer_.data() + got);
        return got ? traits_type::to_int_type(*gptr()) : traits_type::eof();
    }
    std::streamsize xsgetn(char* out, std::streamsize n) override {
        std::streamsize done = 0;
        const std::streamsize buffered = std::min<std::streamsize>(n, egptr() - gptr());
        if (buffered > 0) {
            std::memcpy(out, gptr(), static_cast<std::size_t>(buffered));
            gbump(static_cast<int>(buffered));
            done = buffered;
        }
        if (done < n) {
            const std::uint64_t at = position();
            const std::uint64_t left = at < node_.size ? node_.size - at : 0;
            const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(static_cast<std::uint64_t>(n - done), left));
            if (want >= buffer_.size()) {
                const std::size_t got = read_at(at, out + done, want);
                done += static_cast<std::streamsize>(got);
                base_ = at + got;
                setg(buffer_.data(), buffer_.data(), buffer_.data());
            } else {
                while (done < n && underflow() != traits_type::eof()) {
                    const std::streamsize take = std::min<std::streamsize>(n - done, egptr() - gptr());
                    std::memcpy(out + done, gptr(), static_cast<std::size_t>(take));
                    gbump(static_cast<int>(take));
                    done += take;
                }
            }
        }
        return done;
    }
    std::streamsize showmanyc() override {
        const std::uint64_t at = position();
        return at < node_.size ? static_cast<std::streamsize>(node_.size - at) : -1;
    }
    pos_type seekoff(off_type off, std::ios_base::seekdir dir, std::ios_base::openmode which) override {
        if (!(which & std::ios_base::in)) return pos_type(off_type(-1));
        const std::int64_t origin = dir == std::ios_base::beg ? 0 : dir == std::ios_base::cur ? static_cast<std::int64_t>(position())
                                                                                              : static_cast<std::int64_t>(node_.size);
        const std::int64_t target = origin + static_cast<std::int64_t>(off);
        if (target < 0 || static_cast<std::uint64_t>(target) > node_.size) return pos_type(off_type(-1));
        const std::uint64_t t = static_cast<std::uint64_t>(target);
        if (t >= base_ && t <= base_ + static_cast<std::uint64_t>(egptr() - eback())) {
            setg(eback(), eback() + (t - base_), egptr());
        } else {
            base_ = t;
            setg(buffer_.data(), buffer_.data(), buffer_.data());
        }
        return pos_type(static_cast<off_type>(t));
    }
    pos_type seekpos(pos_type pos, std::ios_base::openmode which) override {
        return seekoff(off_type(pos), std::ios_base::beg, which);
    }

private:
    std::uint64_t position() const { return base_ + static_cast<std::uint64_t>(gptr() - eback()); }

    std::size_t read_at(std::uint64_t at, char* out, std::size_t n) const {
        if (volume_.info.kind == ContainerKind::disc_image) return file_.read(node_.offset + at, out, n);
        std::size_t done = 0;
        while (done < n) {
            const std::uint64_t logical = at + done;
            std::uint64_t index = logical / kStfsBlock;
            const std::uint64_t within = logical % kStfsBlock;
            std::uint64_t physical = block_physical(index) + within;
            std::size_t run = static_cast<std::size_t>(std::min<std::uint64_t>(kStfsBlock - within, n - done));
            // Join the following blocks while they sit right after this one in the package (up to the next hash table).
            while (done + run < n && block_physical(index + 1) == block_physical(index) + kStfsBlock) {
                ++index;
                run += static_cast<std::size_t>(std::min<std::uint64_t>(kStfsBlock, n - done - run));
            }
            const std::size_t got = file_.read(physical, out + done, run);
            done += got;
            if (got < run) break;
        }
        return done;
    }
    std::uint64_t block_physical(std::uint64_t index) const {
        if (chain_) return index < chain_->size() ? volume_.block_offset((*chain_)[static_cast<std::size_t>(index)]) : ~0ull;
        return volume_.block_offset(static_cast<std::uint32_t>(node_.first_block + index));
    }

    const Volume& volume_;
    const Node& node_;
    RandomFile file_;
    std::shared_ptr<const std::vector<std::uint32_t>> chain_;
    std::vector<char> buffer_;
    std::uint64_t base_ = 0; // the file offset of eback()
};

// ---------------------------------------------------------------- the mount table and the skate3::io layer

struct Found {
    const Volume* volume = nullptr;
    std::uint32_t node = kNoNode;
};

class Layer final : public io::VirtualFiles {
public:
    bool stat(const fs::path& path, Stat& out) const override {
        std::shared_lock lock(mutex_);
        const Found f = find(path);
        if (!f.volume) return false;
        out = {};
        out.time = f.volume->time;
        if (f.node == kNoNode) return true;
        const Node& n = f.volume->nodes[f.node];
        out.exists = true;
        out.directory = n.dir;
        out.size = n.dir ? 0 : n.size;
        return true;
    }
    bool list(const fs::path& dir, std::vector<io::VirtualEntry>& out, bool& found) const override {
        std::shared_lock lock(mutex_);
        const Found f = find(dir);
        if (!f.volume) return false;
        out.clear();
        found = f.node != kNoNode && f.volume->nodes[f.node].dir;
        if (found)
            for (const std::uint32_t child : f.volume->nodes[f.node].children) {
                const Node& n = f.volume->nodes[child];
                out.push_back({fs::path(n.name), n.dir, n.dir ? 0 : n.size});
            }
        return true;
    }
    bool open(const fs::path& path, std::unique_ptr<std::streambuf>& out) const override {
        std::shared_lock lock(mutex_);
        const Found f = find(path);
        if (!f.volume) return false;
        out.reset();
        if (f.node != kNoNode && !f.volume->nodes[f.node].dir) out = std::make_unique<VolumeFile>(*f.volume, f.node);
        return true;
    }

    std::shared_mutex& mutex() const { return mutex_; }
    std::vector<std::unique_ptr<Volume>>& volumes() { return volumes_; }
    const Volume* find_volume(const std::vector<std::wstring>& key) const {
        for (const auto& v : volumes_)
            if (v->key == key) return v.get();
        return nullptr;
    }

private:
    Found find(const fs::path& path) const {
        const std::vector<std::wstring> parts = segments(path.native());
        for (const auto& v : volumes_) {
            if (parts.size() < v->key.size() || !std::equal(v->key.begin(), v->key.end(), parts.begin())) continue;
            if (parts.size() == v->key.size()) return {v.get(), 0};
            std::wstring inner;
            for (std::size_t i = v->key.size(); i < parts.size(); ++i) {
                if (!inner.empty()) inner.push_back(L'\\');
                inner += parts[i];
            }
            const auto it = v->by_path.find(inner);
            return {v.get(), it == v->by_path.end() ? kNoNode : it->second};
        }
        return {};
    }

    mutable std::shared_mutex mutex_;
    std::vector<std::unique_ptr<Volume>> volumes_;
};

Layer& layer() {
    static Layer instance;
    return instance;
}

void index_paths(Volume& v, std::uint32_t node, const std::wstring& prefix, int depth) {
    if (depth > 64) fail(v.path, "folders nested too deep");
    auto& children = v.nodes[node].children;
    std::sort(children.begin(), children.end(), [&](std::uint32_t a, std::uint32_t b) { return lower(v.nodes[a].name) < lower(v.nodes[b].name); });
    for (const std::uint32_t child : children) {
        const std::wstring key = prefix.empty() ? lower(v.nodes[child].name) : prefix + L"\\" + lower(v.nodes[child].name);
        v.by_path.emplace(key, child);
        if (v.nodes[child].dir) index_paths(v, child, key, depth + 1);
        else {
            ++v.info.files;
            v.info.bytes += v.nodes[child].size;
        }
    }
}

void list_files(const Volume& v, std::uint32_t node, const std::string& prefix, std::vector<std::string>& out) {
    for (const std::uint32_t child : v.nodes[node].children) {
        const Node& n = v.nodes[child];
        std::string name;
        for (const wchar_t c : n.name) name.push_back(c < 0x80 ? static_cast<char>(c) : '?');
        const std::string path = prefix.empty() ? name : prefix + "/" + name;
        if (n.dir) list_files(v, child, path, out);
        else out.push_back(path);
    }
}

} // namespace

ContainerKind identify_container(const std::filesystem::path& path) {
    try {
        const RandomFile file(path);
        std::array<std::uint8_t, 0x380> head{};
        if (file.read(0, head.data(), head.size()) == head.size() && is_package_header(head.data(), head.size()))
            return ContainerKind::package;
        if (disc_partition(file)) return ContainerKind::disc_image;
    } catch (const std::exception&) {
    }
    return ContainerKind::none;
}

MountedContainer mount_container(const std::filesystem::path& path) {
    auto v = std::make_unique<Volume>();
    v->path = io::plain_path(path);
    v->long_form = io::long_path(path);
    v->key = segments(v->long_form.native());
    {
        std::shared_lock lock(layer().mutex());
        if (const Volume* existing = layer().find_volume(v->key)) return existing->info;
    }
    {
        const RandomFile file(v->long_form);
        v->info.path = v->path;
        v->nodes.emplace_back(); // the root folder
        v->nodes[0].dir = true;
        v->nodes[0].name = v->path.filename().native();
        std::array<std::uint8_t, 0x380> head{};
        if (file.read(0, head.data(), head.size()) == head.size() && is_package_header(head.data(), head.size()))
            mount_package(*v, file);
        else
            mount_disc(*v, file);
    }
    index_paths(*v, 0, L"", 0);
    std::error_code ec;
    v->time = io::last_write_time(v->long_form, ec); // not mounted yet: the real file
    std::unique_lock lock(layer().mutex());
    if (const Volume* existing = layer().find_volume(v->key)) return existing->info;
    MountedContainer info = v->info;
    layer().volumes().push_back(std::move(v));
    io::virtual_files() = &layer();
    return info;
}

std::vector<MountedContainer> mounted_containers() {
    std::shared_lock lock(layer().mutex());
    std::vector<MountedContainer> out;
    for (const auto& v : layer().volumes()) out.push_back(v->info);
    return out;
}

std::vector<std::string> container_files(const std::filesystem::path& path) {
    const std::vector<std::wstring> key = segments(io::long_path(path).native());
    std::shared_lock lock(layer().mutex());
    std::vector<std::string> out;
    if (const Volume* v = layer().find_volume(key)) list_files(*v, 0, "", out);
    return out;
}

} // namespace skate3::assets
