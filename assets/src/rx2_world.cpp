// SPDX-License-Identifier: GPL-3.0-only
// Skate 3 world data reader: ATOC/SFIL stream cells -> RX2 arenas (meshes, Xenos vertex
// declarations, buffers, 0x00EB0005 material tables, texture metadata).
//
// Attribution:
//  - ATOC v3 / SFIL walking and section decoding ported from skate3_streams.py (MIT,
//    Copyright (c) 2026 Skate 3 Custom Engine Layer contributors).
//  - RX2 header/TOC and texture fetch-constant fields after rx2_parser.py and
//    mdl_parser/parser.py (MIT, Copyright (c) 2026 duckyinnit), material GUID binding after
//    prepare_hawaiian_dream.py (MIT, Skate 3 Custom Engine Layer contributors).
//  - Dictionary/subreference resolution, material per-entry table and type-word decoding
//    are new here; layouts and evidence in docs/rendering/RX2_WORLD.md.
#include "skate3/assets/rx2_world.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/big_archive.hpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <future>
#include <stdexcept>

namespace skate3::assets {
namespace {

// Bounds-checked big-endian reader; `tag` prefixes error messages.
struct Be {
    std::span<const std::uint8_t> d;
    const char* tag;
    [[noreturn]] void fail(const std::string& m) const { throw std::runtime_error(std::string(tag) + ": " + m); }
    void need(std::uint64_t o, std::uint64_t n, const char* what) const {
        if (o > d.size() || n > d.size() - o) fail(std::string("truncated ") + what);
    }
    std::uint32_t u8(std::uint64_t o) const { need(o, 1, "u8"); return d[static_cast<std::size_t>(o)]; }
    std::uint32_t u16(std::uint64_t o) const {
        need(o, 2, "u16");
        const auto* p = d.data() + o;
        return std::uint32_t(p[0]) << 8 | p[1];
    }
    std::uint32_t u32(std::uint64_t o) const {
        need(o, 4, "u32");
        const auto* p = d.data() + o;
        return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3];
    }
    std::uint64_t u64(std::uint64_t o) const { return std::uint64_t(u32(o)) << 32 | u32(o + 4); }
    float f32(std::uint64_t o) const { return std::bit_cast<float>(u32(o)); }
    // NUL-terminated string starting at o, not reading past `end`.
    std::string cstr(std::uint64_t o, std::uint64_t end) const {
        end = std::min<std::uint64_t>(end, d.size());
        if (o >= end) fail("string offset out of range");
        std::uint64_t e = o;
        while (e < end && d[static_cast<std::size_t>(e)] != 0) ++e;
        if (e == end) fail("unterminated string");
        return std::string(reinterpret_cast<const char*>(d.data() + o), static_cast<std::size_t>(e - o));
    }
};

std::string hex32(std::uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "0x%08X", v);
    return b;
}

constexpr std::uint32_t kSfilHeader = 128, kSfilSectionTable = 128, kSfilSectionData = 208;
constexpr std::uint32_t kSubrefSection = 0x00010007;

} // namespace

// ================================================================ ATOC / SFIL

AtocTable parse_atoc(std::span<const std::uint8_t> data) {
    const Be r{data, "ATOC"};
    if (data.size() < 24 || std::memcmp(data.data(), "ATOC", 4) != 0) r.fail("not an ATOC table");
    AtocTable t;
    t.version = r.u32(4);
    if (t.version != 3) r.fail("unsupported version " + std::to_string(t.version));
    t.table_id = r.u32(12);
    const std::uint32_t count = r.u32(16);
    if (24ull + std::uint64_t(count) * 64 != data.size()) r.fail("size does not match record count");
    t.records.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint64_t o = 24ull + std::uint64_t(i) * 64;
        AtocRecord rec;
        rec.asset_id = r.u64(o);
        rec.processor_id = r.u32(o + 8);
        rec.total_size = r.u32(o + 12);
        rec.header_size = r.u32(o + 16);
        rec.alignment = r.u32(o + 20);
        rec.gpu_size = r.u32(o + 32);
        rec.asset_type = r.u32(o + 36);
        std::memcpy(rec.raw.data(), data.data() + o, 64);
        t.records.push_back(rec);
    }
    return t;
}

SfilCell parse_sfil(std::span<const std::uint8_t> data) {
    const Be r{data, "SFIL"};
    if (data.size() < kSfilHeader || std::memcmp(data.data(), "SFIL", 4) != 0) r.fail("not an SFIL cell");
    SfilCell c;
    c.version = r.u32(4);
    c.table_id = r.u32(12);
    c.first_asset_offset = r.u32(16);
    if (c.first_asset_offset < kSfilHeader || c.first_asset_offset > data.size()) r.fail("bad first asset offset");
    std::uint64_t cur = c.first_asset_offset;
    auto zero_from = [&](std::uint64_t o) {
        return std::all_of(data.begin() + static_cast<std::ptrdiff_t>(o), data.end(), [](std::uint8_t b) { return b == 0; });
    };
    while (cur < data.size()) {
        // Padding at the end of a cell is all zero (skate3_streams.py).
        if (r.u32(cur) == 0 && r.u32(cur + 4) == 0 && zero_from(cur)) break;
        if (cur + kSfilSectionData > data.size()) r.fail("truncated asset slot");
        SfilEntry e;
        e.asset_id = r.u64(cur);
        e.offset = cur;
        e.stored_size = r.u32(cur + 8);
        e.header_size = r.u32(cur + 12);
        e.stride = r.u32(cur + 16);
        for (std::size_t i = 0; i < 11; ++i) e.sections[i] = r.u32(cur + kSfilSectionTable + 4 * i);
        if (e.stride == 0 || e.stride < std::uint64_t(e.header_size) + e.stored_size || e.stride % c.first_asset_offset != 0 ||
            cur + e.stride > data.size())
            r.fail("asset slot has invalid stride");
        c.entries.push_back(e);
        cur += e.stride;
    }
    return c;
}

std::vector<std::uint8_t> decode_sfil_asset(std::span<const std::uint8_t> cell, const SfilEntry& e,
                                            std::uint32_t total_size, std::uint32_t* cpu_size_out) {
    const Be r{cell, "SFIL"};
    std::vector<std::uint8_t> out;
    if (e.stored_size == total_size && e.header_size >= kSfilHeader) {
        r.need(e.offset + e.header_size, e.stored_size, "raw asset");
        const auto* p = cell.data() + e.offset + e.header_size;
        out.assign(p, p + e.stored_size);
        if (cpu_size_out) *cpu_size_out = 0;
        return out;
    }
    const std::uint32_t cpu_size = e.sections[0], cpu_stored = e.sections[1], cpu_comp = e.sections[2];
    const std::uint32_t gpu_size = e.sections[8], gpu_stored = e.sections[9], gpu_comp = e.sections[10];
    if (std::uint64_t(e.stored_size) != 0x50ull + cpu_stored + gpu_stored) r.fail("inconsistent stored size");
    std::uint64_t cur = e.offset + kSfilSectionData;
    out.reserve(std::uint64_t(cpu_size) + gpu_size);
    auto section = [&](std::uint32_t size, std::uint32_t stored, std::uint32_t comp) {
        if (size == 0 && stored == 0) return;
        r.need(cur, stored, "section");
        const auto in = cell.subspan(static_cast<std::size_t>(cur), stored);
        if (comp == 0) {
            if (stored != size) r.fail("raw section size mismatch");
            out.insert(out.end(), in.begin(), in.end());
        } else if (comp == 1) {
            const auto dec = refpack_decompress(in, size);
            out.insert(out.end(), dec.begin(), dec.end());
        } else {
            r.fail("unsupported section compression " + std::to_string(comp));
        }
        cur += stored;
    };
    section(cpu_size, cpu_stored, cpu_comp);
    section(gpu_size, gpu_stored, gpu_comp);
    if (out.size() != total_size) r.fail("decoded size differs from ATOC total size");
    if (cpu_size_out) *cpu_size_out = cpu_size;
    return out;
}

// ================================================================ names

std::uint32_t XenosVertexElement::byte_size() const {
    switch (gpu_format()) {
    case 6: case 7: case 16: case 17: case 33: case 36: return 4;     // 8_8_8_8, 2_10_10_10, 10_11_11, 11_11_10, 32, 32_FLOAT
    case 25: case 31: return 4;                                       // 16_16, 16_16_FLOAT
    case 26: case 32: case 34: case 37: return 8;                     // 16_16_16_16(_FLOAT), 32_32, 32_32_FLOAT
    case 57: return 12;                                               // 32_32_32_FLOAT
    case 35: case 38: return 16;                                      // 32_32_32_32(_FLOAT)
    default: return 0;
    }
}

std::string xenos_vertex_format_name(std::uint32_t f) {
    switch (f) {
    case 6: return "8_8_8_8";
    case 7: return "2_10_10_10";
    case 16: return "10_11_11";
    case 17: return "11_11_10";
    case 25: return "16_16";
    case 26: return "16_16_16_16";
    case 31: return "16_16_FLOAT";
    case 32: return "16_16_16_16_FLOAT";
    case 33: return "32";
    case 34: return "32_32";
    case 35: return "32_32_32_32";
    case 36: return "32_FLOAT";
    case 37: return "32_32_FLOAT";
    case 38: return "32_32_32_32_FLOAT";
    case 57: return "32_32_32_FLOAT";
    default: return "fmt" + std::to_string(f);
    }
}

std::string d3d_decltype_name(std::uint32_t t) {
    // Xbox 360 D3DDECLTYPE values (public XDK d3d9types.h, quoted from memory; cosmetic only -
    // consumers should use the stored word and the field split).
    switch (t) {
    case 0x002C83A4: return "FLOAT1";
    case 0x002C23A5: return "FLOAT2";
    case 0x002A23B9: return "FLOAT3";
    case 0x001A23A6: return "FLOAT4";
    case 0x00182886: return "D3DCOLOR";
    case 0x001A2286: return "UBYTE4";
    case 0x001A2086: return "UBYTE4N";
    case 0x002C2359: return "SHORT2";
    case 0x001A235A: return "SHORT4";
    case 0x002C2159: return "SHORT2N";
    case 0x001A215A: return "SHORT4N";
    case 0x002C2059: return "USHORT2N";
    case 0x001A205A: return "USHORT4N";
    case 0x002A2287: return "UDEC3";
    case 0x002A2187: return "DEC3N";
    case 0x002A2190: return "HEND3N";
    case 0x002A2290: return "UHEND3";
    case 0x002A2090: return "UHEND3N";
    case 0x002A2191: return "DHEN3N";
    case 0x002C235F: return "FLOAT16_2";
    case 0x001A2360: return "FLOAT16_4";
    default: return hex32(t);
    }
}

std::string d3d_declusage_name(std::uint8_t u) {
    static const char* names[] = {"POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD", "TANGENT",
                                  "BINORMAL", "TESSFACTOR", "POSITIONT", "COLOR", "FOG", "DEPTH", "SAMPLE"};
    return u < std::size(names) ? names[u] : "USAGE" + std::to_string(u);
}

std::string Rx2VertexDeclaration::key() const {
    std::string k;
    for (const auto& e : elements) {
        char b[96];
        std::snprintf(b, sizeof b, "s%u+%u:%s:%s%u ", e.stream, e.offset, d3d_decltype_name(e.format).c_str(),
                      d3d_declusage_name(e.usage).c_str(), e.usage_index);
        k += b;
    }
    k += "/" + std::to_string(stride());
    return k;
}

const Rx2MaterialParam* Rx2Material::param(std::string_view n) const {
    for (const auto& p : params)
        if (p.name == n) return &p;
    return nullptr;
}

std::uint32_t Rx2Mesh::triangle_count() const {
    std::uint32_t t = 0;
    for (const auto& r : ranges) {
        const std::uint32_t n = r.index_count;
        switch (r.primitive_type) {
        case 4: t += n / 3; break;                     // triangle list
        case 5: case 6: t += n >= 3 ? n - 2 : 0; break; // strip / fan
        default: break;
        }
    }
    return t;
}

// ================================================================ RX2 pieces

Rx2VertexDeclaration parse_rx2_vertex_declaration(std::span<const std::uint8_t> arena, std::uint64_t offset,
                                                  std::uint32_t size) {
    const Be r{arena, "RX2 vertex declaration"};
    r.need(offset, size, "record");
    if (size < 16) r.fail("record too small");
    Rx2VertexDeclaration d;
    d.offset = offset;
    d.word0 = r.u32(offset);
    d.element_mask = r.u32(offset + 4);
    d.element_count = static_cast<std::uint16_t>(r.u16(offset + 8));
    d.word2_low = static_cast<std::uint16_t>(r.u16(offset + 10));
    d.word3 = r.u32(offset + 12);
    const std::uint32_t n = d.element_count;
    if (n == 0 || n > 64) r.fail("bad element count " + std::to_string(n));
    // Layout: 16-byte header, n 16-byte elements, then n stride bytes (record size = 16 + 17n).
    if (std::uint64_t(size) < 16ull + 17ull * n) r.fail("record shorter than its elements");
    std::uint32_t mask = 0;
    for (std::uint32_t i = 0; i < n; ++i) {
        const std::uint64_t e = offset + 16 + 16ull * i;
        XenosVertexElement x;
        x.stream = static_cast<std::uint16_t>(r.u16(e));
        x.offset = static_cast<std::uint16_t>(r.u16(e + 2));
        x.format = r.u32(e + 4);
        x.method = static_cast<std::uint8_t>(r.u8(e + 8));
        x.usage = static_cast<std::uint8_t>(r.u8(e + 9));
        x.usage_index = static_cast<std::uint8_t>(r.u8(e + 10));
        x.rw_element_type = static_cast<std::uint8_t>(r.u8(e + 11));
        x.rw_word3 = r.u32(e + 12);
        x.stride = static_cast<std::uint8_t>(r.u8(offset + 16 + 16ull * n + i));
        if (x.rw_element_type < 32) mask |= 1u << x.rw_element_type;
        d.elements.push_back(x);
    }
    (void)mask; // relation with element_mask is checked by callers/tests, not enforced
    return d;
}

void parse_rx2_material_table(std::span<const std::uint8_t> arena, std::uint64_t offset, std::uint32_t size,
                              std::uint32_t dict_index, std::vector<Rx2Material>& out) {
    const Be r{arena, "RX2 material table"};
    r.need(offset, size, "table");
    if (size < 20) r.fail("table too small");
    const std::uint64_t end = offset + size;
    const std::uint32_t material_count = r.u32(offset);
    const std::uint32_t param_count = r.u32(offset + 4);
    const std::uint32_t entries_off = r.u32(offset + 8);
    const std::uint32_t params_off = r.u32(offset + 12);
    const std::uint32_t strings_off = r.u32(offset + 16);
    if (material_count > 100000 || param_count > 1000000) r.fail("implausible counts");
    if (std::uint64_t(entries_off) + 12ull * material_count > size) r.fail("material entries out of range");
    if (std::uint64_t(params_off) + 32ull * param_count > size) r.fail("parameter records out of range");
    if (param_count && strings_off != params_off + 32 * param_count) r.fail("string area does not follow the records");
    std::uint32_t covered = 0;
    for (std::uint32_t m = 0; m < material_count; ++m) {
        const std::uint64_t eo = offset + entries_off + 12ull * m;
        const std::uint32_t n = r.u32(eo);
        const std::uint32_t first = r.u32(eo + 8);
        if (first < params_off || (first - params_off) % 32 != 0 ||
            std::uint64_t(first) + 32ull * n > std::uint64_t(params_off) + 32ull * param_count)
            r.fail("material entry " + std::to_string(m) + " points outside the records");
        Rx2Material mat;
        mat.table_dict_index = dict_index;
        mat.index_in_table = m;
        mat.entry_offset = eo;
        for (std::uint32_t i = 0; i < n; ++i) {
            const std::uint64_t po = offset + first + 32ull * i;
            Rx2MaterialParam p;
            p.record_offset = po;
            for (std::size_t w = 0; w < 8; ++w) p.words[w] = r.u32(po + 4 * w);
            p.type_word = p.words[1];
            p.name = r.cstr(offset + p.words[0], end);
            if (p.type_word == kRx2ParamFloat) {
                p.value_f = r.f32(po + 0x10);
            } else if (p.type_word == kRx2ParamReference) {
                p.reference = std::uint64_t(p.words[4]) << 32 | p.words[5];
                if (p.words[6]) p.string_value = r.cstr(offset + p.words[6], end);
            }
            if (p.name == "Name" && p.type_word == kRx2ParamReference) {
                mat.name = p.string_value;
                mat.guid = *p.reference;
            } else if (p.name == "AttribulatorMaterialName") {
                mat.attributor_material = p.string_value;
            } else if (p.type_word == kRx2ParamReference && *p.reference != 0) {
                mat.texture_refs.emplace(p.name, *p.reference);
            }
            mat.params.push_back(std::move(p));
        }
        covered += n;
        out.push_back(std::move(mat));
    }
    if (covered != param_count) r.fail("material entries do not cover every parameter record");
}

namespace {

Rx2VertexBuffer parse_vertex_buffer(const Be& r, const Rx2Arena& a, std::uint32_t di) {
    const Rx2DictEntry& e = a.dictionary[di];
    if (e.type_id != kRx2VertexBuffer || e.size < 0x24) r.fail("dictionary " + std::to_string(di) + " is not a vertex buffer");
    Rx2VertexBuffer vb;
    vb.dict_index = di;
    vb.object_offset = e.ptr;
    vb.common = r.u32(e.ptr);
    vb.fetch = {r.u32(e.ptr + 0x18), r.u32(e.ptr + 0x1C)};
    vb.size_bytes = r.u32(e.ptr + 0x20);
    if ((vb.fetch[0] & 3u) != 3u) r.fail("vertex fetch constant type is not 3");
    vb.base_dict_index = vb.fetch[0] >> 2;
    if (vb.base_dict_index >= a.dictionary.size() || a.dictionary[vb.base_dict_index].type_id != kRx2BaseResource)
        r.fail("vertex buffer base resource is not a 0x00010031 entry");
    const Rx2DictEntry& b = a.dictionary[vb.base_dict_index];
    vb.data_offset = std::uint64_t(a.header.buffer_base) + b.ptr;
    vb.data_size = b.size;
    r.need(vb.data_offset, vb.data_size, "vertex data");
    if (vb.size_bytes > vb.data_size) r.fail("vertex buffer larger than its base resource");
    if (((vb.fetch[1] >> 2) & 0xFFFFFFu) * 4u != vb.size_bytes) r.fail("vertex fetch size disagrees with buffer size");
    return vb;
}

Rx2IndexBuffer parse_index_buffer(const Be& r, const Rx2Arena& a, std::uint32_t di) {
    const Rx2DictEntry& e = a.dictionary[di];
    if (e.type_id != kRx2IndexBuffer || e.size < 0x24) r.fail("dictionary " + std::to_string(di) + " is not an index buffer");
    Rx2IndexBuffer ib;
    ib.dict_index = di;
    ib.object_offset = e.ptr;
    ib.common = r.u32(e.ptr);
    ib.address_field = r.u32(e.ptr + 0x18);
    ib.size_bytes = r.u32(e.ptr + 0x1C);
    ib.count = r.u32(e.ptr + 0x20);
    ib.is32 = (ib.common >> 31) != 0;
    if (ib.address_field >= a.dictionary.size() || a.dictionary[ib.address_field].type_id != kRx2BaseResource)
        r.fail("index buffer base resource is not a 0x00010031 entry");
    const Rx2DictEntry& b = a.dictionary[ib.address_field];
    ib.data_offset = std::uint64_t(a.header.buffer_base) + b.ptr;
    ib.data_size = b.size;
    r.need(ib.data_offset, ib.data_size, "index data");
    if (std::uint64_t(ib.count) * (ib.is32 ? 4 : 2) > ib.size_bytes || ib.size_bytes > ib.data_size)
        r.fail("index count exceeds the index buffer");
    return ib;
}

void parse_references(const Be& r, Rx2Arena& a, const Rx2DictEntry& e) {
    if (e.size < 8) return;
    const std::uint32_t count = r.u32(e.ptr), first = r.u32(e.ptr + 4);
    if (std::uint64_t(first) + 24ull * count > e.size) r.fail("reference table out of range");
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint64_t o = std::uint64_t(e.ptr) + first + 24ull * i;
        Rx2Reference ref;
        const std::uint32_t name_off = r.u32(o);
        ref.name_hash = r.u32(o + 4);
        ref.guid = r.u64(o + 8);
        ref.type_id = r.u32(o + 16);
        ref.handle = r.u32(o + 20);
        if (name_off) ref.name = r.cstr(std::uint64_t(e.ptr) + name_off, std::uint64_t(e.ptr) + e.size);
        a.references.push_back(std::move(ref));
    }
}

} // namespace

Rx2Arena parse_rx2(std::span<const std::uint8_t> data, std::string source_name) {
    const Be r{data, "RX2"};
    static constexpr std::uint8_t magic[7] = {0x89, 'R', 'W', '4', 'x', 'b', '2'};
    if (data.size() < 0x5C || std::memcmp(data.data(), magic, 7) != 0) r.fail(source_name.empty() ? "not an Xbox 360 RW4 arena" : source_name + " is not an Xbox 360 RW4 arena");
    Rx2Arena a;
    a.source_name = std::move(source_name);
    a.size = data.size();
    a.header.file_count = r.u32(0x20);
    a.header.file_count2 = r.u32(0x24);
    a.header.dict_offset = r.u32(0x30);
    a.header.buffer_base = r.u32(0x44);
    a.header.arena_type = r.u32(0x58);
    if (a.header.file_count > 1000000) r.fail("implausible dictionary count");
    r.need(a.header.dict_offset, 24ull * a.header.file_count, "dictionary");
    if (a.header.buffer_base > data.size()) r.fail("buffer base beyond the arena");
    std::uint64_t first_object = a.header.dict_offset;
    for (std::uint32_t i = 0; i < a.header.file_count; ++i) {
        const std::uint64_t o = a.header.dict_offset + 24ull * i;
        Rx2DictEntry e{r.u32(o), r.u32(o + 4), r.u32(o + 8), r.u32(o + 12), r.u32(o + 16), r.u32(o + 20)};
        if (e.type_id == kRx2BaseResource) {
            r.need(std::uint64_t(a.header.buffer_base) + e.ptr, e.size, "base resource");
        } else {
            r.need(e.ptr, e.size, "dictionary object");
            first_object = std::min<std::uint64_t>(first_object, e.ptr);
        }
        a.dictionary.push_back(e);
    }
    // Subreference section: tag 0x00010007, count @+4, records offset @+0x14, count again @+0x18.
    for (std::uint64_t o = 0x5C; o + 0x1C <= first_object; o += 4) {
        if (r.u32(o) != kSubrefSection) continue;
        const std::uint32_t count = r.u32(o + 4), off = r.u32(o + 0x14), count2 = r.u32(o + 0x18);
        if (count != count2 || std::uint64_t(off) + 8ull * count > data.size()) continue;
        a.header.subref_offset = off;
        a.header.subref_count = count;
        for (std::uint32_t i = 0; i < count; ++i)
            a.subrefs.push_back({r.u32(off + 8ull * i), r.u32(off + 8ull * i + 4)});
        break;
    }

    std::map<std::uint32_t, std::uint32_t> decl_by_dict;     // dict index -> declarations index
    std::map<std::uint32_t, std::uint32_t> table_first;      // material table dict index -> first material index
    for (std::uint32_t i = 0; i < a.dictionary.size(); ++i) {
        const Rx2DictEntry& e = a.dictionary[i];
        switch (e.type_id) {
        case kRx2VertexDeclaration: {
            Rx2VertexDeclaration d = parse_rx2_vertex_declaration(data, e.ptr, e.size);
            d.dict_index = i;
            decl_by_dict[i] = static_cast<std::uint32_t>(a.declarations.size());
            a.declarations.push_back(std::move(d));
            break;
        }
        case kRx2MaterialTable:
            table_first[i] = static_cast<std::uint32_t>(a.materials.size());
            parse_rx2_material_table(data, e.ptr, e.size, i, a.materials);
            break;
        case kRx2References: parse_references(r, a, e); break;
        default: break;
        }
    }

    for (std::uint32_t i = 0; i < a.dictionary.size(); ++i) {
        const Rx2DictEntry& e = a.dictionary[i];
        if (e.type_id == kRx2Texture) {
            if (e.size < 52) r.fail("texture object too small");
            Rx2Texture t;
            t.dict_index = i;
            t.object_offset = e.ptr;
            for (std::size_t w = 0; w < 7; ++w) t.resource_words[w] = r.u32(e.ptr + 4 * w);
            for (std::size_t w = 0; w < 6; ++w) t.fetch[w] = r.u32(e.ptr + 28 + 4 * w);
            t.format = t.fetch[1] & 0x3Fu;
            t.endian = (t.fetch[1] >> 6) & 3u;
            t.width = (t.fetch[2] & 0x1FFFu) + 1;
            t.height = ((t.fetch[2] >> 13) & 0x1FFFu) + 1;
            t.dimension = (t.fetch[5] >> 9) & 3u;
            t.tiled = (t.fetch[0] >> 31) != 0;
            t.base_dict_index = t.fetch[1] >> 12;
            if (t.base_dict_index < a.dictionary.size() && a.dictionary[t.base_dict_index].type_id == kRx2BaseResource) {
                t.data_offset = std::uint64_t(a.header.buffer_base) + a.dictionary[t.base_dict_index].ptr;
                t.data_size = a.dictionary[t.base_dict_index].size;
            } else {
                a.warnings.push_back("texture " + std::to_string(i) + ": base address field is not a base resource index");
            }
            for (const auto& ref : a.references)
                if (ref.handle == i && !ref.name.empty()) { t.name = ref.name; t.guid = ref.guid; break; }
            a.textures.push_back(std::move(t));
        } else if (e.type_id == kRx2MeshDescriptor) {
            if (e.size < 0x64) r.fail("mesh descriptor too small");
            Rx2Mesh m;
            m.descriptor_dict_index = i;
            m.descriptor_offset = e.ptr;
            for (std::uint32_t w = 0; w < e.size / 4; ++w) m.descriptor_words.push_back(r.u32(e.ptr + 4ull * w));
            for (std::size_t w = 0; w < 8; ++w) m.bounds[w] = std::bit_cast<float>(m.descriptor_words[w]);
            m.material_handle = m.descriptor_words[9];
            m.declaration_dict = m.descriptor_words[10];
            m.buffer_set_dict = m.descriptor_words[11];
            m.index_buffer_dict = m.descriptor_words[12];
            m.vertex_buffer_dict = m.descriptor_words[13];
            m.range_count = m.descriptor_words[14];
            m.range_offset = m.descriptor_words[17];
            if (m.range_count == 0 || m.range_count > 4096 || m.range_offset % 4 != 0 ||
                std::uint64_t(m.range_offset) + 16ull * m.range_count > e.size)
                r.fail("mesh " + std::to_string(i) + ": primitive ranges out of range");
            for (std::uint32_t k = 0; k < m.range_count; ++k) {
                const std::size_t w = m.range_offset / 4 + 4 * k;
                m.ranges.push_back({m.descriptor_words[w], m.descriptor_words[w + 1], m.descriptor_words[w + 2], m.descriptor_words[w + 3]});
            }
            m.primitive_type = m.ranges.front().primitive_type;
            const auto n = a.dictionary.size();
            if (m.declaration_dict >= n || !decl_by_dict.contains(m.declaration_dict))
                r.fail("mesh " + std::to_string(i) + ": declaration reference is not a 0x000200E9 entry");
            if (m.index_buffer_dict >= n || m.vertex_buffer_dict >= n)
                r.fail("mesh " + std::to_string(i) + ": buffer reference out of range");
            m.declaration_index = decl_by_dict[m.declaration_dict];
            m.vertices = parse_vertex_buffer(r, a, m.vertex_buffer_dict);
            m.indices = parse_index_buffer(r, a, m.index_buffer_dict);
            const auto& decl = a.declarations[m.declaration_index];
            m.vertices.stride = decl.stride();
            if (m.vertices.stride == 0) r.fail("declaration stride is 0");
            m.vertices.count = m.vertices.size_bytes / m.vertices.stride;
            if (m.vertices.size_bytes % m.vertices.stride)
                a.warnings.push_back("mesh " + std::to_string(i) + ": vertex buffer size is not a multiple of the stride");
            std::uint64_t next = 0;
            for (const auto& rg : m.ranges) {
                if (rg.start_index != next) {
                    a.warnings.push_back("mesh " + std::to_string(i) + ": primitive ranges are not contiguous");
                    break;
                }
                next += rg.index_count;
            }
            if (next != m.indices.count)
                a.warnings.push_back("mesh " + std::to_string(i) + ": primitive ranges do not cover the index buffer");
            // Material: handle 0x00800000 | k -> subreference k -> (material table, entry offset).
            if ((m.material_handle & 0xFF800000u) == 0x00800000u) {
                const std::uint32_t k = m.material_handle & 0x007FFFFFu;
                if (k < a.subrefs.size()) {
                    const auto& s = a.subrefs[k];
                    const auto it = table_first.find(s.dict_index);
                    if (it != table_first.end()) {
                        const std::uint32_t entries_off = r.u32(a.dictionary[s.dict_index].ptr + 8);
                        if (s.offset >= entries_off && (s.offset - entries_off) % 12 == 0) {
                            const std::uint32_t mi = it->second + (s.offset - entries_off) / 12;
                            if (mi < a.materials.size() && a.materials[mi].table_dict_index == s.dict_index) m.material_index = mi;
                        }
                    }
                }
            }
            for (const auto& ref : a.references)
                if (ref.handle == m.material_handle && ref.type_id == kRx2MaterialImport) { m.material_import_guid = ref.guid; break; }
            if (m.material_index) {
                m.attributor_material = a.materials[*m.material_index].attributor_material;
                if (m.material_import_guid && *m.material_import_guid != a.materials[*m.material_index].guid)
                    a.warnings.push_back("mesh " + std::to_string(i) + ": import GUID differs from the material Name GUID");
            } else {
                a.warnings.push_back("mesh " + std::to_string(i) + ": material handle " + hex32(m.material_handle) + " unresolved");
            }
            a.meshes.push_back(std::move(m));
        }
    }
    return a;
}

std::map<std::uint64_t, std::array<std::uint64_t, 2>> team_brands(std::span<const std::uint8_t> data, const Rx2Arena& arena) {
    std::map<std::uint64_t, std::array<std::uint64_t, 2>> out;
    const Be r{data, "RX2 team surfaces"};
    for (const auto& entry : arena.dictionary) {
        if (entry.type_id != 0x00EB0028) continue;
        for (std::uint64_t i = 0, count = r.u32(entry.ptr), at = entry.ptr + r.u32(entry.ptr + 4); i < count; ++i, at += 32) out[r.u64(at + 8)] = {r.u64(at + 24), r.u64(at + 16)};
    }
    return out;
}

// ================================================================ WorldArchive

namespace {
std::string stem_of(const std::string& path) {
    std::string name = path.substr(path.find_last_of('/') + 1);
    const auto dot = name.find_last_of('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}
bool ends_with_ci(std::string_view s, std::string_view suffix) {
    if (s.size() < suffix.size()) return false;
    for (std::size_t i = 0; i < suffix.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(s[s.size() - suffix.size() + i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i])))
            return false;
    return true;
}
std::uint64_t fnv1a(std::span<const std::uint8_t> b) {
    std::uint64_t h = 0xCBF29CE484222325ull;
    for (std::uint8_t c : b) h = (h ^ c) * 0x100000001B3ull;
    return h;
}
std::string stream_of_cell(std::string_view cell) {
    // "cPres_..." -> "Pres"
    const auto us = cell.find('_');
    if (cell.size() < 2 || cell[0] != 'c' || us == std::string_view::npos) throw std::runtime_error("World: bad cell name " + std::string(cell));
    return std::string(cell.substr(1, us - 1));
}
bool equal_ci(std::string_view a, std::string_view b) {
    return a.size() == b.size() && ends_with_ci(a, b);
}
// True when `path` is a file directly inside `dir` (case-insensitive; both use '/').
bool directly_in_ci(std::string_view path, std::string_view dir) {
    if (path.size() <= dir.size() + 1 || path[dir.size()] != '/') return false;
    if (path.find('/', dir.size() + 1) != std::string_view::npos) return false;
    return equal_ci(path.substr(0, dir.size()), dir);
}
} // namespace

WorldArchive::WorldArchive(const std::filesystem::path& data_dir, std::string_view district) {
    district_ = district.starts_with("DIST_") ? std::string(district) : "DIST_" + std::string(district);
    std::filesystem::path p = data_dir / "content" / ("world" + district_ + ".big");
    big_ = std::make_unique<BigArchive>(p);
}

WorldArchive::WorldArchive(const WorldStreamLocation& location) {
    std::string dir = location.directory;
    std::replace(dir.begin(), dir.end(), '\\', '/');
    while (!dir.empty() && dir.back() == '/') dir.pop_back();
    while (!dir.empty() && dir.front() == '/') dir.erase(dir.begin());
    if (dir.empty()) throw std::runtime_error("World: empty stream directory");
    if (dir.find('/') == std::string::npos) dir = "data/content/world/stream/" + dir;
    big_ = std::make_unique<BigArchive>(location.archive);
    // Take the directory's spelling from the archive so district() matches the .xst file names.
    for (const auto& e : big_->entries()) {
        const auto slash = e.path.find_last_of('/');
        if (slash != std::string::npos && equal_ci(std::string_view(e.path).substr(0, slash), dir)) {
            stream_dir_ = e.path.substr(0, slash);
            break;
        }
    }
    if (stream_dir_.empty())
        throw std::runtime_error("World: " + location.archive.string() + " has no stream directory " + dir);
    district_ = stream_dir_.substr(stream_dir_.find_last_of('/') + 1);
}
WorldArchive::~WorldArchive() = default;

const std::filesystem::path& WorldArchive::big_path() const { return big_->path(); }

std::string WorldArchive::entry_key(std::string_view file_name) const {
    // A key containing '/' never falls back to BigArchive::find's bare-name match (big_archive.cpp).
    return stream_dir_.empty() ? std::string(file_name) : stream_dir_ + "/" + std::string(file_name);
}

std::vector<std::string> WorldArchive::cells(std::string_view stream) const {
    const std::string prefix = "c" + std::string(stream) + "_";
    std::vector<std::string> out;
    for (const auto& e : big_->entries()) {
        if (!ends_with_ci(e.path, ".xsf")) continue;
        if (!stream_dir_.empty() && !directly_in_ci(e.path, stream_dir_)) continue;
        std::string s = stem_of(e.path);
        if (s.starts_with(prefix)) out.push_back(std::move(s));
    }
    std::sort(out.begin(), out.end());
    return out;
}

const AtocTable& WorldArchive::table(std::string_view stream) {
    if (auto it = tables_.find(stream); it != tables_.end()) return it->second;
    AtocTable t;
    if (const BigEntry* e = big_->find(entry_key(district_ + "_" + std::string(stream) + ".xst"))) t = parse_atoc(big_->read(*e));
    return tables_.emplace(std::string(stream), std::move(t)).first->second;
}

const std::unordered_map<std::uint64_t, std::size_t>& WorldArchive::index_for(std::string_view stream) {
    if (auto it = table_index_.find(stream); it != table_index_.end()) return it->second;
    const AtocTable& t = table(stream);
    std::unordered_map<std::uint64_t, std::size_t> idx;
    for (std::size_t i = 0; i < t.records.size(); ++i) idx.emplace(t.records[i].asset_id, i);
    return table_index_.emplace(std::string(stream), std::move(idx)).first->second;
}

std::vector<StreamAsset> WorldArchive::load_cell(std::string_view cell) {
    const std::string stream = stream_of_cell(cell);
    const BigEntry* be = big_->find(entry_key(std::string(cell) + ".xsf"));
    if (!be) throw std::runtime_error("World: no cell " + std::string(cell));
    const auto bytes = big_->read(*be);
    const SfilCell c = parse_sfil(bytes);
    const AtocTable& t = table(stream);
    if (c.table_id != t.table_id) throw std::runtime_error("World: cell " + std::string(cell) + " belongs to another table");
    const auto& idx = index_for(stream);
    std::vector<StreamAsset> out;
    for (const auto& e : c.entries) {
        const auto it = idx.find(e.asset_id);
        if (it == idx.end()) throw std::runtime_error("World: asset missing from ATOC in " + std::string(cell));
        const AtocRecord& rec = t.records[it->second];
        StreamAsset a;
        a.asset_id = e.asset_id;
        a.asset_type = rec.asset_type;
        a.cell = std::string(cell);
        a.cell_offset = e.offset;
        a.data = decode_sfil_asset(bytes, e, rec.total_size, &a.cpu_size);
        out.push_back(std::move(a));
    }
    return out;
}

DistrictLoadStats WorldArchive::for_each_asset(std::string_view stream, std::uint32_t type_filter,
                                               const std::function<void(const StreamAsset&)>& visit, bool conflict_stats) {
    DistrictLoadStats st;
    const AtocTable& t = table(stream);
    const auto& idx = index_for(stream);
    struct Seen { std::uint64_t hash; std::optional<std::uint64_t> first_data_hash; };
    std::unordered_map<std::uint64_t, Seen> seen;
    // ==== performance ==== (research/PERFORMANCE.md) each cell's file found, read and decompressed on a worker, up to `ahead`
    // cells in flight; taken in cell order here (a missing cell throws where the serial loop threw, after the earlier visits).
    const std::vector<std::string> names = cells(stream);
    const auto fetch = [this](const std::string& cell) -> std::optional<std::vector<std::uint8_t>> {
        const BigEntry* be = big_->find(entry_key(cell + ".xsf"));
        if (!be) return std::nullopt;
        return big_->read(*be);
    };
    constexpr std::size_t ahead = 8;
    std::deque<std::future<std::optional<std::vector<std::uint8_t>>>> pending;
    std::size_t next = 0;
    const auto top_up = [&] {
        while (next < names.size() && pending.size() < ahead) pending.push_back(std::async(std::launch::async, fetch, std::cref(names[next++])));
    };
    for (const std::string& cell : names) {
        top_up();
        auto fetched = pending.front().get();
        pending.pop_front();
        // nullopt when a bare cell name is ambiguous (legacy mode on a multi-stream archive).
        if (!fetched) throw std::runtime_error("World: no unique cell " + cell + " in " + big_->path().string());
        const auto bytes = std::move(*fetched);
        const SfilCell c = parse_sfil(bytes);
        if (c.table_id != t.table_id) throw std::runtime_error("World: cell " + cell + " belongs to another table");
        ++st.cells;
        for (const auto& e : c.entries) {
            ++st.slots;
            const auto it = idx.find(e.asset_id);
            if (it == idx.end()) throw std::runtime_error("World: asset missing from ATOC in " + cell);
            const AtocRecord& rec = t.records[it->second];
            const std::uint64_t span_len = std::uint64_t(e.header_size) + e.stored_size;
            if (e.offset + span_len > bytes.size()) throw std::runtime_error("World: slot exceeds cell " + cell);
            // Hash only the payload: slot headers may differ per cell (stride/padding).
            const std::uint64_t h = conflict_stats ? fnv1a(std::span(bytes).subspan(static_cast<std::size_t>(e.offset + 20), static_cast<std::size_t>(span_len - 20))) : 0;
            auto s = seen.find(e.asset_id);
            if (s != seen.end()) {
                ++st.duplicate_slots;
                if (!conflict_stats || s->second.hash == h || !s->second.first_data_hash) continue;
                const auto dec = decode_sfil_asset(bytes, e, rec.total_size);
                if (fnv1a(dec) != s->second.first_data_hash) ++st.conflicting_copies;
                continue;
            }
            if (type_filter && rec.asset_type != type_filter) { seen.emplace(e.asset_id, Seen{h, std::nullopt}); ++st.unique_assets; continue; }
            StreamAsset a;
            a.asset_id = e.asset_id;
            a.asset_type = rec.asset_type;
            a.cell = cell;
            a.cell_offset = e.offset;
            a.data = decode_sfil_asset(bytes, e, rec.total_size, &a.cpu_size);
            st.decoded_bytes += a.data.size();
            seen.emplace(e.asset_id, Seen{h, conflict_stats ? std::optional<std::uint64_t>(fnv1a(a.data)) : std::nullopt});
            ++st.unique_assets;
            visit(a);
        }
    }
    return st;
}

// ================================================================ world streaming

namespace {
std::uint32_t be32(const std::uint8_t* p) { return std::uint32_t(p[0]) << 24 | std::uint32_t(p[1]) << 16 | std::uint32_t(p[2]) << 8 | p[3]; }
std::uint64_t be64(const std::uint8_t* p) { return std::uint64_t(be32(p)) << 32 | be32(p + 4); }
float bef(const std::uint8_t* p) { return std::bit_cast<float>(be32(p)); }

// One open handle for a batch of range reads of stored entries.
struct RangeReader {
    skate3::io::ifstream in;
    explicit RangeReader(const std::filesystem::path& p) : in(p, std::ios::binary) {
        if (!in) throw std::runtime_error("World: cannot open " + p.string());
    }
    void read(const BigEntry& e, std::uint64_t offset, std::size_t size, std::uint8_t* out) {
        if (offset > e.stored_size || size > e.stored_size - offset) throw std::runtime_error("World: range past " + e.path);
        in.clear();
        in.seekg(static_cast<std::streamoff>(e.offset + offset));
        in.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(size));
        if (!in || static_cast<std::size_t>(in.gcount()) != size) throw std::runtime_error("World: truncated " + e.path);
    }
};
} // namespace

std::vector<StreamCollection> parse_stream_collections(std::span<const std::uint8_t> xss, std::span<const std::uint8_t> xsm) {
    const Be s{xss, "CSPA"};
    if (xss.size() < 24 || std::memcmp(xss.data(), "CSPA", 4) != 0) s.fail("not a .xss");
    if (s.u32(4) != 3) s.fail("version " + std::to_string(s.u32(4)));
    const std::uint32_t count = s.u32(16);
    s.need(24, std::uint64_t(count) * 80, "entries");
    std::unordered_map<std::uint64_t, std::size_t> by_id;
    std::vector<StreamCollection> out(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint8_t* e = xss.data() + 24 + std::size_t(i) * 80;
        StreamCollection& c = out[i];
        c.id = be64(e);
        c.flag = e[8];
        for (unsigned k = 0; k < 3; ++k) {
            c.cell_min[k] = bef(e + 16 + 4 * k);
            c.cell_max[k] = bef(e + 32 + 4 * k);
            c.content_min[k] = bef(e + 48 + 4 * k);
            c.content_max[k] = bef(e + 64 + 4 * k);
        }
        by_id.emplace(c.id, i);
    }
    if (!xsm.empty()) {
        const Be m{xsm, "CMAP"};
        if (xsm.size() < 32 || std::memcmp(xsm.data(), "CMAP", 4) != 0) m.fail("not a .xsm");
        const std::uint32_t n = m.u32(16);
        m.need(32, std::uint64_t(n) * 104, "entries");
        for (std::uint32_t i = 0; i < n; ++i) {
            const std::uint8_t* e = xsm.data() + 32 + std::size_t(i) * 104;
            const auto it = by_id.find(be64(e));
            if (it == by_id.end()) continue; // the _Global collection has no spatial record
            StreamCollection& c = out[it->second];
            c.memory_size = be32(e + 20);
            c.asset_count = be32(e + 24);
            const char* name = reinterpret_cast<const char*>(e + 28);
            c.name.assign(name, strnlen(name, 64));
        }
    }
    return out;
}

StreamSlotIndex WorldArchive::index_slots(std::string_view stream) {
    StreamSlotIndex index;
    index.stream = std::string(stream);
    const AtocTable& t = table(stream);
    const auto& idx = index_for(stream);
    RangeReader reader(big_->path());
    std::vector<std::uint8_t> head(kSfilSectionData);
    for (const std::string& cell : cells(stream)) {
        const BigEntry* be = big_->find(entry_key(cell + ".xsf"));
        if (!be) throw std::runtime_error("World: no unique cell " + cell + " in " + big_->path().string());
        const auto cell_index = static_cast<std::uint32_t>(index.cells.size());
        StreamCellSlots& slots = index.cells.emplace_back();
        slots.stem = cell;
        slots.entry = be;
        const auto add = [&](const SfilEntry& e) {
            const auto it = idx.find(e.asset_id);
            if (it == idx.end()) throw std::runtime_error("World: asset missing from ATOC in " + cell);
            slots.assets.push_back(e.asset_id);
            ++index.slots;
            if (!index.first.count(e.asset_id))
                index.first.emplace(e.asset_id, StreamSlotRef{cell_index, e, t.records[it->second].asset_type, t.records[it->second].total_size});
        };
        if (be->compression != 0) { // not seen in the world archives; read the whole cell
            const auto bytes = big_->read(*be);
            const SfilCell c = parse_sfil(bytes);
            if (c.table_id != t.table_id) throw std::runtime_error("World: cell " + cell + " belongs to another table");
            for (const auto& e : c.entries) add(e);
            continue;
        }
        reader.read(*be, 0, kSfilHeader, head.data());
        if (std::memcmp(head.data(), "SFIL", 4) != 0) throw std::runtime_error("World: " + cell + " is not an SFIL cell");
        if (be32(head.data() + 12) != t.table_id) throw std::runtime_error("World: cell " + cell + " belongs to another table");
        const std::uint32_t first = be32(head.data() + 16);
        if (first < kSfilHeader || first > be->stored_size) throw std::runtime_error("World: " + cell + " bad first asset offset");
        std::uint64_t cur = first;
        while (cur + kSfilSectionData <= be->stored_size) {
            reader.read(*be, cur, kSfilSectionData, head.data());
            SfilEntry e;
            e.asset_id = be64(head.data());
            if (e.asset_id == 0 && be32(head.data() + 8) == 0) break; // zero padding at the end of a cell
            e.offset = cur;
            e.stored_size = be32(head.data() + 8);
            e.header_size = be32(head.data() + 12);
            e.stride = be32(head.data() + 16);
            for (std::size_t i = 0; i < 11; ++i) e.sections[i] = be32(head.data() + kSfilSectionTable + 4 * i);
            if (e.stride == 0 || e.stride < std::uint64_t(e.header_size) + e.stored_size || e.stride % first != 0 || cur + e.stride > be->stored_size)
                throw std::runtime_error("World: " + cell + " asset slot has invalid stride");
            add(e);
            cur += e.stride;
        }
    }
    return index;
}

void WorldArchive::bind_entries(StreamSlotIndex& index) const {
    for (auto& c : index.cells) {
        c.entry = big_->find(entry_key(c.stem + ".xsf"));
        if (!c.entry) throw std::runtime_error("World: no cell " + c.stem);
    }
}

std::vector<std::uint8_t> WorldArchive::read_cell(const StreamSlotIndex& index, std::uint32_t cell) const {
    const BigEntry* be = index.cells.at(cell).entry ? index.cells.at(cell).entry : big_->find(entry_key(index.cells.at(cell).stem + ".xsf"));
    if (!be) throw std::runtime_error("World: no cell " + index.cells.at(cell).stem);
    return big_->read(*be);
}

namespace {
// One open handle per thread and archive for the many small slot reads (opening the file per read cost ~0.3 ms each).
std::vector<std::uint8_t> range_read(const BigArchive& big, const BigEntry& e, std::uint64_t offset, std::uint64_t size) {
    thread_local std::filesystem::path open_path;
    thread_local std::unique_ptr<RangeReader> reader;
    if (!reader || open_path != big.path()) { reader = std::make_unique<RangeReader>(big.path()); open_path = big.path(); }
    std::vector<std::uint8_t> out(static_cast<std::size_t>(size));
    reader->read(e, offset, out.size(), out.data());
    return out;
}
} // namespace

std::vector<std::uint8_t> WorldArchive::read_asset(const StreamSlotIndex& index, const StreamSlotRef& ref, bool cpu_only,
                                                   std::uint32_t* cpu_size) const {
    const StreamCellSlots& cell = index.cells.at(ref.cell);
    const BigEntry* be = cell.entry ? cell.entry : big_->find(entry_key(cell.stem + ".xsf"));
    if (!be) throw std::runtime_error("World: no cell " + cell.stem);
    const SfilEntry& e = ref.slot;
    const bool raw = e.stored_size == ref.total_size && e.header_size >= kSfilHeader;
    if (be->compression != 0) { // whole-cell fallback
        const auto bytes = big_->read(*be);
        return decode_sfil_asset(bytes, e, ref.total_size, cpu_size);
    }
    if (raw) {
        if (cpu_size) *cpu_size = 0;
        return range_read(*big_, *be, e.offset + e.header_size, e.stored_size);
    }
    const std::uint32_t cpu_bytes = e.sections[0], cpu_stored = e.sections[1], cpu_comp = e.sections[2];
    if (cpu_only) {
        const auto in = range_read(*big_, *be, e.offset + kSfilSectionData, cpu_stored);
        if (cpu_size) *cpu_size = cpu_bytes;
        if (cpu_comp == 0) return in;
        if (cpu_comp == 1) return refpack_decompress(in, cpu_bytes);
        throw std::runtime_error("World: unsupported section compression " + std::to_string(cpu_comp));
    }
    // The slot from its header to the end of the GPU section, as decode_sfil_asset reads it (offset 0).
    const auto bytes = range_read(*big_, *be, e.offset, std::uint64_t(kSfilSectionData) + cpu_stored + e.sections[9]);
    SfilEntry local = e;
    local.offset = 0;
    return decode_sfil_asset(bytes, local, ref.total_size, cpu_size);
}

std::vector<std::uint8_t> WorldArchive::read_cell_file(std::string_view cell) const {
    const BigEntry* be = big_->find(entry_key(std::string(cell) + ".xsf"));
    if (!be) throw std::runtime_error("World: no cell " + std::string(cell));
    return big_->read(*be);
}

std::vector<std::uint8_t> WorldArchive::read_stream_file(std::string_view file_name) const {
    const BigEntry* be = big_->find(entry_key(file_name));
    if (!be) return {};
    return big_->read(*be);
}

} // namespace skate3::assets
