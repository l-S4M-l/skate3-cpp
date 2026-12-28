// SPDX-License-Identifier: GPL-3.0-only
// ==== saves ==== Photos, replays and skate.Parks, read only (skate3/assets/content_save.hpp;
// research/SAVE_PHOTOS_REPLAYS_PARKS.md).
#include "skate3/assets/content_save.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/memcard_save.hpp"
#include "skate3/assets/xenos_texture.hpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace skate3::assets {
namespace {
std::uint32_t be32(std::span<const std::uint8_t> b, std::size_t at) {
    if (at + 4 > b.size()) throw std::runtime_error("content save: read past the end");
    return std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3];
}
std::uint64_t be64(std::span<const std::uint8_t> b, std::size_t at) { return std::uint64_t(be32(b, at)) << 32 | be32(b, at + 4); }
// Sk8::ByteStream: packed big-endian fields, no alignment.
struct Stream {
    std::span<const std::uint8_t> b;
    std::size_t at = 0;
    std::uint8_t u8() { if (at >= b.size()) throw std::runtime_error("content save: read past the end"); return b[at++]; }
    std::uint32_t u32() { const auto v = be32(b, at); at += 4; return v; }
    std::uint64_t u64() { const auto v = be64(b, at); at += 8; return v; }
    float f32() { return std::bit_cast<float>(u32()); }
    std::vector<std::uint8_t> take(std::size_t n) {
        if (n > b.size() - at) throw std::runtime_error("content save: block longer than the file");
        std::vector<std::uint8_t> v(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
        return v;
    }
    std::vector<std::uint8_t> sized() { return take(u32()); }
};
std::string text(std::span<const std::uint8_t> b, std::size_t at, std::size_t max) {
    std::string s;
    for (std::size_t i = at; i < std::min(b.size(), at + max) && b[i]; ++i) s += static_cast<char>(b[i]);
    return s;
}
constexpr std::array<std::string_view, 4> kNames{"PHOTO_SKATER", "CFOTO_SKATER", "REPLY_SKATER", "SPARK_SKATER"};
} // namespace

std::string_view content_container_name(ContentKind k) { return kNames[static_cast<std::size_t>(k) - 1]; }
std::optional<ContentKind> content_kind_of(std::string_view name) {
    for (std::size_t i = 0; i < kNames.size(); ++i)
        if (name.find(kNames[i]) != std::string_view::npos) return static_cast<ContentKind>(i + 1);
    return std::nullopt;
}

std::vector<std::uint8_t> content_payload(std::vector<std::uint8_t> file) { // LoadTask::VerifyDataIntegrity 0x82EB45B0
    if (file.size() < 0x1C || std::memcmp(file.data(), "MC02", 4) != 0) return file;
    if (be32(file, 4) != file.size() || be32(file, 12) != file.size() - 0x1C) throw std::runtime_error("content save: MC02 sizes do not match");
    const std::span<const std::uint8_t> all(file);
    if (be32(all, 0x14) != ea_memcard_crc(all.subspan(0x1C)) || be32(all, 0x18) != ea_memcard_crc(all.first(0x18)))
        throw std::runtime_error("content save: MC02 wrapper CRC mismatch");
    return {file.begin() + 0x1C, file.end()};
}
bool content_crc_ok(std::span<const std::uint8_t> payload, std::uint32_t extra) {
    if (payload.size() < 4) return false;
    const auto stored = be32(payload, 0), crc = ea_memcard_payload_crc(payload);
    return stored == crc || stored == crc + extra;
}

ContentContainer ContentContainer::open(const std::filesystem::path& path, ContentKind kind) {
    ContentContainer c;
    c.kind = kind;
    c.path_ = path;
    std::error_code ec;
    if (!skate3::io::is_directory(path, ec)) {
        skate3::io::ifstream in(path, std::ios::binary);
        c.package_.emplace(std::vector<std::uint8_t>{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
    }
    const auto index = c.file("INDEX");
    if (index.empty()) throw std::runtime_error("content save: no INDEX in " + path.string());
    const auto payload = content_payload(index);
    c.xbox = payload.size() != index.size();
    std::size_t at = 4; // UpdateIndexArrayFromBuffer 0x825256F8: the ids up to the first zero
    if (kind == ContentKind::career_photo) {
        if (be32(payload, 4) != 0xABCD0002u) throw std::runtime_error("content save: CFOTO INDEX without its 0xABCD0002 magic");
        at = 8;
    }
    for (; at + 4 <= payload.size() && be32(payload, at); at += 4) c.ids.push_back(be32(payload, at));
    if (const auto ddata = c.file("DDATA"); !ddata.empty()) c.ddata = content_payload(ddata);
    return c;
}
std::vector<std::uint8_t> ContentContainer::file(const std::string& name) const {
    if (package_) {
        const auto* f = package_->find(name);
        return f ? package_->read(*f) : std::vector<std::uint8_t>{};
    }
    skate3::io::ifstream in(path_ / name, std::ios::binary);
    if (!in) return {};
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
std::size_t ContentContainer::record_size() const {
    switch (kind) {
    case ContentKind::park: return 224;
    case ContentKind::replay: return 24;
    case ContentKind::photo: return 32;
    case ContentKind::career_photo: return xbox ? 288 : 320;
    }
    return 0;
}
std::span<const std::uint8_t> ContentContainer::record(std::size_t index) const {
    const std::size_t at = 4 + index * record_size();
    if (index >= ids.size() || at + record_size() > ddata.size()) return {};
    return std::span<const std::uint8_t>(ddata).subspan(at, record_size());
}
std::vector<std::uint8_t> ContentContainer::read(std::uint32_t id, char letter) const {
    char name[16];
    std::snprintf(name, sizeof name, "%X.%c", id, letter);
    auto bytes = file(name);
    return bytes.empty() ? bytes : content_payload(std::move(bytes));
}

std::vector<std::uint8_t> content_thumbnail(std::span<const std::uint8_t> h) { // PopulateHeaderGameData: JPEG at +20, size last
    if (h.size() < 24) return {};
    const auto size = be32(h, h.size() - 4);
    if (size == 0 || 20 + size > h.size() - 4) return {};
    return {h.begin() + 20, h.begin() + 20 + static_cast<std::ptrdiff_t>(size)};
}

SavedParkInfo read_saved_park_info(std::span<const std::uint8_t> r) {
    SavedParkInfo i;
    if (r.size() < 224) return i;
    i.online_id = be64(r, 0x00);
    i.owner_id = be64(r, 0x08);
    i.source_online_id = be64(r, 0x10);
    i.editor_id = be64(r, 0x18);
    i.block_hash = be64(r, 0x20);
    i.file_id = be32(r, 0x28);
    i.template_id = be64(r, 0x30);
    i.downloaded = r[0x38] != 0;
    i.needs_dlc = r[0x39] != 0;
    i.name = text(r, 0x3A, 16);
    i.author = text(r, 0x4A, 16);
    i.tags = text(r, 0x5A, 0xDA - 0x5A);
    return i;
}

SavedPark parse_saved_park(std::span<const std::uint8_t> p) { // body loader 0x82520698
    SavedPark park;
    std::span<const std::uint8_t> block;
    if (p.size() >= 12 && be32(p, 4) == 0xABCD0001u) {
        const std::size_t n1 = be32(p, 8);
        if (12 + n1 + 4 > p.size()) throw std::runtime_error("park: block longer than the body");
        block = p.subspan(12, n1);
        const std::size_t n2 = be32(p, 12 + n1);
        if (16 + n1 + n2 > p.size()) throw std::runtime_error("park: screenshot longer than the body");
        park.screenshot.assign(p.begin() + static_cast<std::ptrdiff_t>(16 + n1), p.begin() + static_cast<std::ptrdiff_t>(16 + n1 + n2));
    } else {
        park.legacy = true;
        block = p.subspan(std::min<std::size_t>(4, p.size()));
    }
    park.block.assign(block.begin(), block.end());
    Stream s{block};
    park.version = s.u32();
    const std::size_t size_a = s.u32(), size_b = s.u32(), size_c = s.u32(), size_d = s.u32();
    park.template_id = s.u64();
    const auto sub = [&](std::size_t size) { // a sub-block occupies its stated size; the tail past its records is unused heap
        const std::size_t end = s.at + size;
        if (end > block.size()) throw std::runtime_error("park: sub-block past the block");
        return end;
    };
    // A record count the rest of the block cannot hold is refused before the resize (a corrupt count would allocate gigabytes).
    const auto records = [&](std::size_t bytes) {
        const std::size_t n = s.u32();
        if (n > (block.size() - std::min(block.size(), s.at)) / bytes) throw std::runtime_error("park: record count past the block");
        return n;
    };
    std::size_t end = sub(size_a);
    s.u32(); // 2: the terrain save version (dword_82FFED20)
    park.terrain.resize(records(48));
    for (auto& t : park.terrain) {
        for (auto& v : t.position) v = s.f32();
        for (auto& v : t.rotation) v = s.f32();
        t.asset = s.u64();
        for (auto& v : t.tint) v = s.f32();
    }
    if (s.at > end) throw std::runtime_error("park: terrain overruns its block");
    s.at = end;
    end = sub(size_b);
    s.u32(); // 1 (dword_82FDFE84)
    park.objects.resize(records(40));
    for (auto& o : park.objects) {
        for (auto& v : o.position) v = s.f32();
        for (auto& v : o.rotation) v = s.f32();
        o.asset = s.u64();
        o.enabled = s.u32();
    }
    if (s.at > end) throw std::runtime_error("park: objects overrun their block");
    s.at = end;
    for (auto* models : {&park.terrain_models, &park.object_models}) {
        end = sub(models == &park.terrain_models ? size_c : size_d);
        models->resize(records(8));
        for (auto& m : *models) m = s.u64();
        if (s.at > end) throw std::runtime_error("park: model list overruns its block");
        s.at = end;
    }
    for (auto& v : park.start_matrix) v = s.f32();
    park.unlock_hashes.resize(records(4));
    for (auto& h : park.unlock_hashes) h = s.u32();
    park.world_unlock = s.u32();
    park.dlc_codes.resize(records(4)); // each code: a u32 length, then its characters
    for (auto& code : park.dlc_codes) { const auto chars = s.sized(); code.assign(chars.begin(), chars.end()); }
    park.graphic_source = s.u32();
    { const auto name = s.take(256); std::copy(name.begin(), name.end(), park.graphic_name.begin()); }
    park.graphic_id = s.u64();
    park.graphic_state = s.u32();
    park.teleporters = s.sized();
    if (s.at != block.size()) throw std::runtime_error("park: the block does not end where its fields do");
    return park;
}
std::uint64_t park_block_hash(std::span<const std::uint8_t> block) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    for (const auto b : block) h = (h * 0x100000001B3ull) ^ b;
    return h;
}

ReplayInfo read_replay_info(std::span<const std::uint8_t> r) {
    ReplayInfo i;
    if (r.size() < 24) return i;
    i.file_id = be32(r, 0);
    i.length_seconds = be32(r, 4);
    i.location = be64(r, 8);
    return i;
}
ReplayHeader parse_replay_header(std::span<const std::uint8_t> p) { // SerializeReplayDataToDataBuffer 0x8251B290
    ReplayHeader h;
    Stream s{p, 4};
    if (s.u8()) h.park_block = s.sized();
    for (auto& v : h.position) v = s.f32();
    h.world_hint = s.u64();
    h.world_id = s.u64();
    h.trim_start = s.f32();
    h.trim_end = s.f32();
    h.hull_states = s.sized();
    s.u32();          // GetMaxPhotos != 0
    s.u32();
    s.u32();          // photo-marker counts
    h.recipes = s.sized();
    const auto version = s.sized();
    h.version.assign(version.begin(), version.end());
    if (h.version.rfind("RPLY", 0) != 0) throw std::runtime_error("replay: no RPLY version string");
    // ICE edit tracks: channel 0 (37-byte keys), channels 5, 4, 18, 19, 21 (9 bytes), channel 22 (21 bytes)
    for (const std::size_t key : {37u, 9u, 9u, 9u, 9u, 9u, 21u}) s.take(std::size_t(s.u32()) * key);
    h.stream_at = s.at;
    return h;
}

PhotoBody parse_photo_body(ContentKind kind, std::span<const std::uint8_t> p) { // 0x8251E600 / 0x8251F688
    PhotoBody b;
    Stream s{p, 4};
    b.jpeg = s.sized();
    if (kind == ContentKind::career_photo) {
        const std::size_t dxt = s.u32();
        b.dxt_header = s.take(16);
        b.dxt = s.take(dxt);
    }
    return b;
}

// ================================================================ writing
namespace {
struct Out { // Sk8::ByteStream writer: packed big-endian
    std::vector<std::uint8_t> b;
    void u8(std::uint8_t v) { b.push_back(v); }
    void u32(std::uint32_t v) { for (int s = 24; s >= 0; s -= 8) b.push_back(static_cast<std::uint8_t>(v >> s)); }
    void u64(std::uint64_t v) { u32(static_cast<std::uint32_t>(v >> 32)); u32(static_cast<std::uint32_t>(v)); }
    void f32(float v) { u32(std::bit_cast<std::uint32_t>(v)); }
    void bytes(std::span<const std::uint8_t> v) { b.insert(b.end(), v.begin(), v.end()); }
    void zeros(std::size_t n) { b.insert(b.end(), n, std::uint8_t{0}); }
};
void put32(std::vector<std::uint8_t>& b, std::size_t at, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) b[at + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(v >> (24 - 8 * k));
}
// ==== bug-scan ==== crash-safe replace (temp file, flush, rename): the old in-place truncate could lose INDEX / DDATA.
void write_file(const std::filesystem::path& path, std::span<const std::uint8_t> bytes) { write_file_atomic(path, bytes); }
std::string item_name(std::uint32_t id, char letter) { char n[16]; std::snprintf(n, sizeof n, "%X.%c", id, letter); return n; }
} // namespace

std::uint32_t park_unlock_hash(std::string_view tag) {
    std::uint32_t h = 0x811C9DC5u;
    for (const char c : tag) h = (h * 0x01000193u) ^ static_cast<std::uint8_t>(c);
    return h;
}

std::vector<std::uint8_t> build_park_block(const SavedPark& p) { // sub_825129D0
    // Blocks C / D: the distinct model ids of A / B (writers sub_82867DD8 / sub_82885410). C: 82867B80 walks the same terrain hash as
    // the block A writer and appends each id not yet listed (RECOVERED; it compares low words and lists a held ghost's real id, which A
    // writes as kInvalidAssetID); D: first appearance INFERRED.
    std::vector<std::uint64_t> c, d;
    for (const auto& t : p.terrain) if (std::find(c.begin(), c.end(), t.asset) == c.end()) c.push_back(t.asset);
    for (const auto& o : p.objects) if (std::find(d.begin(), d.end(), o.asset) == d.end()) d.push_back(o.asset);
    const std::size_t size_a = 64 * p.terrain.size() + 8, size_b = 48 * p.objects.size() + 8, size_c = 8 * c.size() + 4, size_d = 8 * d.size() + 4;
    Out o;
    o.u32(12);
    o.u32(static_cast<std::uint32_t>(size_a)); o.u32(static_cast<std::uint32_t>(size_b));
    o.u32(static_cast<std::uint32_t>(size_c)); o.u32(static_cast<std::uint32_t>(size_d));
    o.u64(p.template_id);
    std::size_t start = o.b.size();
    o.u32(2); o.u32(static_cast<std::uint32_t>(p.terrain.size())); // sub_828676F0 / sub_82867F48: 48-byte records
    for (const auto& t : p.terrain) {
        for (const float v : t.position) o.f32(v);
        for (const float v : t.rotation) o.f32(v);
        o.u64(t.asset);
        for (const float v : t.tint) o.f32(v);
    }
    o.zeros(start + size_a - o.b.size());
    start = o.b.size();
    o.u32(1); o.u32(static_cast<std::uint32_t>(p.objects.size())); // sub_82884F18: 40-byte records
    for (const auto& ob : p.objects) {
        for (const float v : ob.position) o.f32(v);
        for (const float v : ob.rotation) o.f32(v);
        o.u64(ob.asset);
        o.u32(ob.enabled);
    }
    o.zeros(start + size_b - o.b.size());
    for (const auto* list : {&c, &d}) {
        o.u32(static_cast<std::uint32_t>(list->size()));
        for (const auto id : *list) o.u64(id);
    }
    for (const float v : p.start_matrix) o.f32(v);
    o.u32(static_cast<std::uint32_t>(p.unlock_hashes.size()));
    for (const auto h : p.unlock_hashes) o.u32(h);
    o.u32(p.world_unlock);
    o.u32(static_cast<std::uint32_t>(p.dlc_codes.size()));
    for (const auto& code : p.dlc_codes) { o.u32(static_cast<std::uint32_t>(code.size())); for (const char ch : code) o.u8(static_cast<std::uint8_t>(ch)); }
    o.u32(p.graphic_source);
    o.bytes(p.graphic_name);
    o.u64(p.graphic_id);
    o.u32(p.graphic_state);
    std::vector<std::uint8_t> e = p.teleporters;
    if (e.empty()) { e.assign(524, 0); put32(e, 0, 4); } // u32 4 teleporters, all unset (sub_825121E8 allocates 524 bytes)
    o.u32(static_cast<std::uint32_t>(e.size()));
    o.bytes(e);
    return std::move(o.b);
}

std::vector<std::uint8_t> build_park_body(const SavedPark& p) { // 0x82520058
    const auto block = build_park_block(p);
    if (12 + block.size() + p.screenshot.size() > 0x40000) throw std::runtime_error("park: block and screenshot exceed the 0x40000-byte body");
    Out o;
    o.u32(0); // CRC word (content_file seals it)
    o.u32(0xABCD0001u);
    o.u32(static_cast<std::uint32_t>(block.size()));
    o.bytes(block);
    o.u32(static_cast<std::uint32_t>(p.screenshot.size()));
    o.bytes(p.screenshot);
    o.zeros(0x40004 - o.b.size());
    return std::move(o.b);
}

std::vector<std::uint8_t> build_content_header(std::span<const std::uint8_t> jpeg) { // PopulateHeaderGameData 0x825202D8
    if (jpeg.size() > 15360) throw std::runtime_error("content save: thumbnail JPEG larger than 15360 bytes");
    std::vector<std::uint8_t> h(15384, 0);
    put32(h, 8, 16);
    put32(h, 12, 2);
    std::copy(jpeg.begin(), jpeg.end(), h.begin() + 20);
    put32(h, 15380, static_cast<std::uint32_t>(jpeg.size()));
    return h;
}

std::vector<std::uint8_t> build_saved_park_info(const SavedParkInfo& i) { // DDATA populate 0x825208D0
    std::vector<std::uint8_t> r(224, 0);
    const auto put64 = [&](std::size_t at, std::uint64_t v) { put32(r, at, static_cast<std::uint32_t>(v >> 32)); put32(r, at + 4, static_cast<std::uint32_t>(v)); };
    put64(0x00, i.online_id);
    put64(0x08, i.owner_id);
    put64(0x10, i.source_online_id);
    put64(0x18, i.editor_id);
    put64(0x20, i.block_hash);
    put32(r, 0x28, i.file_id);
    put64(0x30, i.template_id);
    r[0x38] = i.downloaded ? 1 : 0;
    r[0x39] = i.needs_dlc ? 1 : 0;
    const auto text_at = [&](std::size_t at, const std::string& s, std::size_t max) {
        for (std::size_t k = 0; k < s.size() && k + 1 < max; ++k) r[at + k] = static_cast<std::uint8_t>(s[k]);
    };
    text_at(0x3A, i.name, 16);
    text_at(0x4A, i.author, 16);
    text_at(0x5A, i.tags, 0xDA - 0x5A);
    return r;
}

std::vector<std::uint8_t> build_career_photo_body(std::span<const std::uint8_t> jpeg, std::span<const std::uint8_t> dxt) {
    constexpr std::size_t kSize = 260124; // GetDataBufferSize 8251FC08
    Out o;
    o.u32(0); // the CRC: content_file
    o.u32(static_cast<std::uint32_t>(jpeg.size()));
    o.bytes(jpeg);
    o.u32(static_cast<std::uint32_t>(dxt.size()));
    for (const std::uint32_t word : {512u, 256u, kSavedDxt1, 6u}) o.u32(word);
    o.bytes(dxt);
    if (o.b.size() > kSize) throw std::runtime_error("content save: a career photo that is too large");
    o.zeros(kSize - o.b.size());
    return std::move(o.b);
}
std::vector<std::uint8_t> build_career_photo_info(std::uint32_t id) {
    std::vector<std::uint8_t> r(288, 0);
    put32(r, 0, id);
    return r;
}

std::vector<std::uint8_t> content_file(std::vector<std::uint8_t> payload, bool xbox) { // Sk8::GetCRC, then SaveFile's MC02 header
    if (payload.size() < 4) throw std::runtime_error("content save: payload without a CRC word");
    put32(payload, 0, ea_memcard_payload_crc(payload));
    if (!xbox) return payload;
    std::vector<std::uint8_t> file(0x1C, 0);
    std::memcpy(file.data(), "MC02", 4);
    put32(file, 4, static_cast<std::uint32_t>(payload.size() + 0x1C));
    put32(file, 12, static_cast<std::uint32_t>(payload.size()));
    put32(file, 0x14, ea_memcard_crc(payload));
    put32(file, 0x18, ea_memcard_crc(std::span<const std::uint8_t>(file).first(0x18)));
    file.insert(file.end(), payload.begin(), payload.end());
    return file;
}

ContentFolder ContentFolder::open_or_create(const std::filesystem::path& folder, ContentKind kind) {
    ContentFolder f;
    f.path_ = folder;
    f.kind_ = kind;
    std::error_code ec;
    if (skate3::io::exists(folder / "INDEX", ec)) {
        const auto c = ContentContainer::open(folder, kind);
        f.ids_ = c.ids;
        for (std::size_t k = 0; k < c.ids.size(); ++k) { const auto r = c.record(k); f.records_.emplace_back(r.begin(), r.end()); }
    }
    return f;
}
std::size_t ContentFolder::record_size() const {
    switch (kind_) {
    case ContentKind::park: return 224;
    case ContentKind::replay: return 24;
    case ContentKind::photo: return 32;
    case ContentKind::career_photo: return 288;
    }
    return 0;
}
std::span<const std::uint8_t> ContentFolder::record(std::uint32_t id) const {
    const auto it = std::find(ids_.begin(), ids_.end(), id);
    return it == ids_.end() ? std::span<const std::uint8_t>{} : std::span<const std::uint8_t>(records_[static_cast<std::size_t>(it - ids_.begin())]);
}
std::vector<std::uint8_t> ContentFolder::read(std::uint32_t id, char letter) const {
    skate3::io::ifstream in(path_ / item_name(id, letter), std::ios::binary);
    if (!in) return {};
    return content_payload({std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
}
std::uint32_t ContentFolder::next_id() const { // AssignNextSaveIndexName: the last id + 1
    if (ids_.size() >= content_max_items(kind_)) return 0;
    return ids_.empty() ? 1u : ids_.back() + 1u;
}
void ContentFolder::write_index_and_ddata() const {
    const std::size_t first = kind_ == ContentKind::career_photo ? 8 : 4; // 8251F410: a word before the career photos' ids
    std::vector<std::uint8_t> index(first + 448, 0);
    if (first == 8) put32(index, 4, 0xABCD0002u);
    for (std::size_t k = 0; k < ids_.size() && k < 112; ++k) put32(index, first + 4 * k, ids_[k]);
    std::vector<std::uint8_t> ddata(30724, 0);
    for (std::size_t k = 0; k < records_.size(); ++k) {
        const std::size_t at = 4 + k * record_size();
        if (at + record_size() > ddata.size()) throw std::runtime_error("content save: DDATA full");
        std::copy(records_[k].begin(), records_[k].end(), ddata.begin() + static_cast<std::ptrdiff_t>(at));
    }
    write_file(path_ / "INDEX", content_file(std::move(index)));
    write_file(path_ / "DDATA", content_file(std::move(ddata)));
}
void ContentFolder::put(std::uint32_t id, std::span<const std::uint8_t> record, std::span<const std::uint8_t> header,
                        std::span<const std::uint8_t> body) {
    if (record.size() != record_size()) throw std::runtime_error("content save: DDATA record of the wrong size");
    skate3::io::create_directories(path_);
    write_file(path_ / item_name(id, 'H'), content_file({header.begin(), header.end()}));
    write_file(path_ / item_name(id, 'B'), content_file({body.begin(), body.end()}));
    const auto it = std::find(ids_.begin(), ids_.end(), id);
    if (it != ids_.end()) records_[static_cast<std::size_t>(it - ids_.begin())].assign(record.begin(), record.end());
    else {
        const auto at = std::lower_bound(ids_.begin(), ids_.end(), id) - ids_.begin();
        ids_.insert(ids_.begin() + at, id);
        records_.insert(records_.begin() + at, std::vector<std::uint8_t>(record.begin(), record.end()));
    }
    write_index_and_ddata();
}
void ContentFolder::remove(std::uint32_t id) {
    const auto it = std::find(ids_.begin(), ids_.end(), id);
    if (it == ids_.end()) return;
    records_.erase(records_.begin() + (it - ids_.begin()));
    ids_.erase(it);
    // the index first: a crash after it leaves only orphan H / B files, never an index entry without its files
    write_index_and_ddata();
    std::error_code ec;
    skate3::io::remove(path_ / item_name(id, 'H'), ec);
    skate3::io::remove(path_ / item_name(id, 'B'), ec);
}

} // namespace skate3::assets
