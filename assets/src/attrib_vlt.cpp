// SPDX-License-Identifier: GPL-3.0-only
// Attribulator (VLT) reading ported from skate-3-rust-engine tools/asset_pipeline/vlt.py
// (GPL-3.0; layout after NFSTools/VaultLib, MIT) and crates/skate-data/src/attrib_hash.rs.
// See attrib_vlt.hpp for provenance labels and docs/rendering/ATTRIBULATOR_MATERIALS.md.
#include "skate3/assets/attrib_vlt.hpp"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <stdexcept>
#include <unordered_set>

namespace skate3::assets {
namespace {

[[noreturn]] void fail(const std::string& message) { throw std::runtime_error("VLT: " + message); }

std::string hex32(std::size_t v) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%#zx", v);
    return buf;
}

// Bounds-checked big-endian reads.
std::span<const std::uint8_t> take(std::span<const std::uint8_t> data, std::size_t at, std::size_t size) {
    if (at > data.size() || size > data.size() - at)
        fail("truncated record at " + hex32(at) + ", size " + std::to_string(size));
    return data.subspan(at, size);
}
std::uint16_t be16(std::span<const std::uint8_t> d, std::size_t at) {
    const auto b = take(d, at, 2);
    return static_cast<std::uint16_t>(b[0] << 8 | b[1]);
}
std::uint32_t be32(std::span<const std::uint8_t> d, std::size_t at) {
    const auto b = take(d, at, 4);
    return std::uint32_t{b[0]} << 24 | std::uint32_t{b[1]} << 16 | std::uint32_t{b[2]} << 8 | std::uint32_t{b[3]};
}
std::uint64_t be64(std::span<const std::uint8_t> d, std::size_t at) {
    return std::uint64_t{be32(d, at)} << 32 | be32(d, at + 4);
}
void put_be32(std::vector<std::uint8_t>& d, std::size_t at, std::uint32_t v) {
    take(d, at, 4);
    for (int i = 0; i < 4; ++i) d[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (24 - 8 * i));
}
std::uint64_t le64(const std::uint8_t* p, std::size_t n) {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < n; ++i) v |= std::uint64_t{p[i]} << (8 * i);
    return v;
}

void mix(std::uint64_t& a, std::uint64_t& b, std::uint64_t& c) {
    a -= b; a -= c; a ^= c >> 43;
    b -= c; b -= a; b ^= a << 9;
    c -= a; c -= b; c ^= b >> 8;
    a -= b; a -= c; a ^= c >> 38;
    b -= c; b -= a; b ^= a << 23;
    c -= a; c -= b; c ^= b >> 5;
    a -= b; a -= c; a ^= c >> 35;
    b -= c; b -= a; b ^= a << 49;
    c -= a; c -= b; c ^= b >> 11;
    a -= b; a -= c; a ^= c >> 12;
    b -= c; b -= a; b ^= a << 18;
    c -= a; c -= b; c ^= b >> 22;
}

const std::uint64_t kTypeText = attrib_hash64("EA::Reflection::Text");

std::string nul_string(std::span<const std::uint8_t> heap, std::uint32_t pointer) {
    if (pointer >= heap.size()) fail("text pointer " + hex32(pointer) + " outside the .bin");
    const auto begin = heap.begin() + pointer;
    const auto end = std::find(begin, heap.end(), std::uint8_t{0});
    if (end == heap.end()) fail("unterminated text at " + hex32(pointer));
    return {begin, end};
}

AttribArray read_array(std::span<const std::uint8_t> data, std::size_t pos, std::size_t size, std::uint8_t align_log2) {
    AttribArray a;
    a.capacity = be16(data, pos);
    a.count = be16(data, pos + 2);
    a.stride = be16(data, pos + 4);
    a.header_flags = be16(data, pos + 6);
    if (a.count > a.capacity || a.stride != size || a.stride == 0 || align_log2 > 16)
        fail("invalid array at " + hex32(pos));
    a.alignment = 1u << align_log2;
    std::size_t cursor = pos + 8;
    a.items.reserve(a.count);
    for (std::size_t i = 0; i < a.capacity; ++i) {
        cursor = (cursor + a.alignment - 1) & ~static_cast<std::size_t>(a.alignment - 1);
        const auto raw = take(data, cursor, a.stride);
        if (i < a.count) a.items.push_back(raw);
        cursor += a.stride;
    }
    return a;
}

} // namespace

std::uint64_t attrib_hash64(std::string_view text) {
    if (text.empty()) return 0;
    const auto* p = reinterpret_cast<const std::uint8_t*>(text.data());
    std::size_t n = text.size();
    std::uint64_t a = 0xABCDEF0011223344ull, b = a, c = 0x9E3779B97F4A7C13ull;
    while (n >= 24) {
        a += le64(p, 8);
        b += le64(p + 8, 8);
        c += le64(p + 16, 8);
        mix(a, b, c);
        p += 24;
        n -= 24;
    }
    a += le64(p, std::min<std::size_t>(n, 8));
    if (n > 8) b += le64(p + 8, std::min<std::size_t>(n - 8, 8));
    c += text.size();
    if (n > 16) c += le64(p + 16, n - 16) << 8;
    mix(a, b, c);
    return c;
}

std::string attrib_hex_name(std::uint64_t key) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "Hash_%016llX", static_cast<unsigned long long>(key));
    return buf;
}

// ---------------------------------------------------------------- NameTable

std::uint64_t NameTable::add(std::string_view name) {
    if (name.empty()) return 0;
    const auto key = attrib_hash64(name);
    names_.try_emplace(key, name);
    return key;
}

void NameTable::add_known_names() {
    static constexpr std::string_view known[] = {
        // Fields (hash matches in the retail vault or names used by the Rust tools).
        "effect", "m_params", "exposure", "GUID", "Test", "mapping", "g_envattributes", "VertexParam", "PixelParam",
        "world", "render_locations", "material_sky", "material_fog", "sun_position", "fog_far", "fog_near",
        "fog_colour", "fog_power", "fog_max", "WorldStream", "rendering", "auto_exposure",
        "auto_exposure_target_luminance", "auto_exposure_min", "auto_exposure_max", "auto_exposure_damping",
        // Classes / collections the renderer touches.
        "pass", "root", "default", "material_namemap", "material_envattributes", "render_technique",
        "rendering_shaderlist", "material_environment", "material_environmentsimple",
        // Types.
        "EA::Reflection::Text", "EA::Reflection::Int32", "EA::Reflection::UInt32", "EA::Reflection::Float",
        "EA::Reflection::Bool", "Attrib::RefSpec", "Attrib::Types::Vector4", "Attrib::Types::Vector3",
        "Attrib::Types::Vector2", "Sk8::ShaderSystem::tSamplerState", "Sk8::Render::tStringCouple",
        // Sampler names seen in materials.
        "i_diffuse", "i_normal", "i_normal2", "i_detail", "i_macrooverlay", "i_specular", "i_environment",
        "i_decal", "i_decal2", "i_lightmap", "i_noise", "i_transparent",
    };
    for (auto n : known) add(n);
}

std::size_t NameTable::add_summary_report(std::string_view text) {
    std::size_t matched = 0;
    while (!text.empty()) {
        const auto eol = text.find('\n');
        std::string_view line = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view{} : text.substr(eol + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        // /<class>.class/<collection>.xml   (vlt research regex: /([^/]+)\.class/(.*)\.xml$)
        if (line.size() < 2 || line[0] != '/') continue;
        const auto slash = line.find('/', 1);
        if (slash == std::string_view::npos) continue;
        std::string_view cls = line.substr(1, slash - 1), rest = line.substr(slash + 1);
        constexpr std::string_view class_suffix = ".class", xml = ".xml";
        if (cls.size() <= class_suffix.size() || !cls.ends_with(class_suffix) || !rest.ends_with(xml)) continue;
        cls.remove_suffix(class_suffix.size());
        rest.remove_suffix(xml.size());
        add(cls);
        add(rest);
        ++matched;
    }
    return matched;
}

void NameTable::add_strings_from(std::span<const std::uint8_t> blob) {
    // Same strings as vlt.py's findall(rb'[A-Za-z_][A-Za-z0-9_:./ -]{1,180}\x00').
    const auto first = [](std::uint8_t c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; };
    const auto body = [&](std::uint8_t c) {
        return first(c) || (c >= '0' && c <= '9') || c == ':' || c == '.' || c == '/' || c == ' ' || c == '-';
    };
    std::size_t run = 0; // start of the current run of body characters
    for (std::size_t i = 0; i < blob.size(); ++i) {
        if (blob[i] == 0) {
            const std::size_t lo = std::max(run, i >= 181 ? i - 181 : 0);
            for (std::size_t s = lo; s + 2 <= i; ++s)
                if (first(blob[s])) {
                    add(std::string_view(reinterpret_cast<const char*>(blob.data() + s), i - s));
                    break;
                }
            run = i + 1;
        } else if (!body(blob[i])) {
            run = i + 1;
        }
    }
}

const std::string* NameTable::find(std::uint64_t key) const {
    const auto it = names_.find(key);
    return it == names_.end() ? nullptr : &it->second;
}

std::string NameTable::name(std::uint64_t key) const {
    if (key == 0) return {};
    if (const auto* s = find(key)) return *s;
    return attrib_hex_name(key);
}

// ---------------------------------------------------------------- vault

VltVault load_vault(std::span<const std::uint8_t> vlt_bytes, std::span<const std::uint8_t> bin_bytes) {
    VltVault out;
    out.vlt.assign(vlt_bytes.begin(), vlt_bytes.end());
    out.bin.assign(bin_bytes.begin(), bin_bytes.end());
    auto& v = out.vlt;
    std::size_t at = 0;
    while (at < v.size()) {
        const auto tag = be32(v, at);
        const auto size = be32(v, at + 4);
        if (size < 8) fail("invalid chunk length at " + hex32(at));
        if (size > v.size() - at) fail("truncated chunk at " + hex32(at));
        const std::size_t body = at + 8, body_size = size - 8;
        if (tag == vlt::kChunkPtrN) {
            std::vector<std::uint8_t>* target = &out.bin;
            for (std::size_t p = body; p < body + body_size; p += 16) {
                // Read each entry from the live buffer: relocations apply in stream order.
                const auto offset = be32(v, p);
                const auto kind = be16(v, p + 4);
                const auto index = be16(v, p + 6);
                const auto dest = be64(v, p + 8);
                if (kind == 0) break;
                if (kind == 2) {
                    target = index == 0 ? &out.vlt : &out.bin;
                } else if (kind == 1 || kind == 3) {
                    if (kind == 3 && dest > 0xFFFFFFFFull) fail("relocation destination exceeds 32 bits");
                    put_be32(*target, offset, kind == 1 ? 0u : static_cast<std::uint32_t>(dest));
                } else if (kind != 4) {
                    fail("unknown pointer kind " + std::to_string(kind));
                }
            }
        } else if (tag == vlt::kChunkExpN) {
            if (body_size < 8) fail("invalid export table");
            const auto count = be64(v, body);
            if (count > (body_size - 8) / 24) fail("invalid export count");
            out.exports.clear();
            out.exports.reserve(static_cast<std::size_t>(count));
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t e = body + 8 + i * 24;
                VltExport x{be64(v, e), be64(v, e + 8), be32(v, e + 16), be32(v, e + 20)};
                if (x.offset > v.size() || x.size > v.size() - x.offset) fail("export record outside the .vlt");
                out.exports.push_back(x);
            }
        }
        at += size;
        if (tag == vlt::kChunkEndC) break; // like vlt.py, a stream may also just end
    }
    return out;
}

// ---------------------------------------------------------------- values

const AttribFieldDef* AttribClass::field(std::uint64_t k) const {
    for (auto it = fields.rbegin(); it != fields.rend(); ++it)
        if (it->key == k) return &*it; // last definition wins (vlt.py dict)
    return nullptr;
}

const AttribValue* AttribCollection::own(std::uint64_t field) const {
    for (auto it = values.rbegin(); it != values.rend(); ++it)
        if (it->field == field) return &*it;
    return nullptr;
}

bool AttribValue::is_text() const { return type == kTypeText; }

std::string AttribValue::heap_string(std::uint32_t pointer) const {
    return pointer ? nul_string(heap, pointer) : std::string{};
}

std::string AttribValue::text() const {
    if (!is_text() || array) fail("field is not a scalar Text");
    return heap_string(as_u32());
}

std::uint32_t AttribValue::as_u32() const { return be32(raw, 0); }
std::int32_t AttribValue::as_int32() const { return static_cast<std::int32_t>(as_u32()); }
float AttribValue::as_float() const { return std::bit_cast<float>(as_u32()); }

AttribRefSpec AttribValue::refspec() const {
    if (array || raw.size() < 24) fail("field is not a RefSpec");
    return {be64(raw, 0), be64(raw, 8), be64(raw, 16)};
}

std::vector<std::array<float, 4>> AttribValue::vector4_array() const {
    if (!array || array->stride < 16) fail("field is not a Vector4 array");
    std::vector<std::array<float, 4>> out;
    out.reserve(array->items.size());
    for (const auto& item : array->items) {
        std::array<float, 4> r{};
        for (std::size_t i = 0; i < 4; ++i) r[i] = std::bit_cast<float>(be32(item, i * 4));
        out.push_back(r);
    }
    return out;
}

std::vector<std::string> AttribValue::text_array() const {
    if (!array || array->stride < 4) fail("field is not a text array");
    std::vector<std::string> out;
    for (const auto& item : array->items) out.push_back(heap_string(be32(item, 0)));
    return out;
}

float AttribSampler::raw_word0_as_float() const { return std::bit_cast<float>(raw_words[0]); }

// ---------------------------------------------------------------- database

AttribDatabase AttribDatabase::load(std::span<const std::uint8_t> schema_vlt, std::span<const std::uint8_t> schema_bin,
                                    std::span<const std::uint8_t> collections_vlt,
                                    std::span<const std::uint8_t> collections_bin, NameTable names) {
    AttribDatabase db;
    db.names_ = std::move(names);
    db.schema_ = load_vault(schema_vlt, schema_bin);
    db.collections_vault_ = load_vault(collections_vlt, collections_bin);
    db.names_.add_known_names();
    db.names_.add_strings_from(db.schema_.bin);
    db.names_.add_strings_from(db.collections_vault_.bin);

    const std::span<const std::uint8_t> sv = db.schema_.vlt, sb = db.schema_.bin;
    for (const auto& e : db.schema_.exports) {
        if (e.type != vlt::kExportClass) continue;
        if (e.size < 32) fail("class export too small");
        AttribClass c;
        c.key = be64(sv, e.offset);
        c.reserve = be32(sv, e.offset + 8);
        const auto count = be32(sv, e.offset + 12);
        const auto defs = be32(sv, e.offset + 16);
        c.static_size = be32(sv, e.offset + 20);
        c.static_offset = be32(sv, e.offset + 24);
        c.layout = be32(sv, e.offset + 28);
        if (defs > sb.size() || count > (sb.size() - defs) / 24) fail("class field table outside the schema .bin");
        c.fields.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t f = defs + i * 24;
            c.fields.push_back({be64(sb, f), be64(sb, f + 8), be16(sb, f + 16), be16(sb, f + 18), be16(sb, f + 20),
                                sb[f + 22], sb[f + 23]});
        }
        db.class_index_[c.key] = db.classes_.size();
        db.classes_.push_back(std::move(c));
    }

    db.parse_collection_vault(db.collections_vault_, false);
    return db;
}

void AttribDatabase::parse_collection_vault(const VltVault& vault, bool lenient) {
    const std::span<const std::uint8_t> cv = vault.vlt, cb = vault.bin;
    for (const auto& e : vault.exports) {
        if (e.type != vlt::kExportCollection) continue;
        if (e.size < 48) fail("collection export too small");
        const std::size_t at = e.offset;
        AttribCollection c;
        c.export_offset = e.offset;
        c.key = be64(cv, at);
        c.class_key = be64(cv, at + 8);
        c.parent = be64(cv, at + 16);
        c.reserve = be32(cv, at + 24);
        const auto count = be32(cv, at + 32);
        c.type_count = be16(cv, at + 36);
        const auto types_len = be16(cv, at + 38);
        c.layout = be32(cv, at + 40);
        if (e.size < 48 + std::size_t{types_len} * 8 + std::size_t{count} * 16)
            fail("collection export size " + std::to_string(e.size) + " too small for its entries");
        for (std::size_t i = 0; i < types_len; ++i) c.types.push_back(be64(cv, at + 48 + i * 8));
        const auto cls_it = class_index_.find(c.class_key);
        if (cls_it == class_index_.end()) { if (lenient) continue; fail("collection of unknown class " + attrib_hex_name(c.class_key)); }
        const AttribClass& cls = classes_[cls_it->second];

        const auto make_value = [&](const AttribFieldDef& f, std::span<const std::uint8_t> data, std::size_t pos,
                                    AttribValueSource source) {
            AttribValue v;
            v.field = f.key;
            v.type = f.type;
            v.def = &f;
            v.source = source;
            v.offset = static_cast<std::uint32_t>(pos);
            v.heap = cb;
            if (f.type == kTypeText && !f.is_array()) {
                v.raw = take(data, pos, 4);
                const auto s = v.heap_string(be32(v.raw, 0));
                names_.add(s);
            } else {
                // An array field's own bytes are its 8-byte header; the elements follow. An empty array may be nothing but
                // that header at the very end of the .bin (7 retail challenge_local_data vaults: street_indu_02, vert_indu_02 /
                // 03, hom_indu_03 / 04 / 05, hom_dwtn_05_sp): there only the header is taken. Everywhere else the element-sized
                // prefix as before (==== merge career-story ==== ffb2577 took 8 bytes for every array, which emptied the raw
                // bytes the stock collections are checked by: ctest anim_stock_collections).
                std::size_t raw_size = source == AttribValueSource::Inline ? 4 : f.size;
                if (f.is_array() && pos <= data.size() && raw_size > data.size() - pos) raw_size = 8;
                v.raw = take(data, pos, raw_size);
                if (f.is_array()) v.array = read_array(data, pos, f.size, f.align_log2);
            }
            return v;
        };

        if (c.layout)
            for (const auto& f : cls.fields)
                if (f.in_layout()) c.values.push_back(make_value(f, cb, std::size_t{c.layout} + f.offset, AttribValueSource::Layout));
        const std::size_t entries = at + 48 + std::size_t{types_len} * 8;
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t pos = entries + i * 16;
            const auto fk = be64(cv, pos);
            const auto ptr = be32(cv, pos + 8);
            const AttribFieldDef* f = cls.field(fk);
            if (!f) fail("unknown schema field " + attrib_hex_name(fk));
            AttribValue v = f->size <= 4 && !f->is_array() ? make_value(*f, cv, pos + 8, AttribValueSource::Inline)
                                                           : make_value(*f, cb, ptr, AttribValueSource::Pointer);
            v.type_index = be16(cv, pos + 12);
            v.node_flags = cv[pos + 14];
            v.entry_flags = cv[pos + 15];
            c.values.push_back(std::move(v));
        }
        collection_index_[{c.class_key, c.key}] = collections_.size(); // a later vault (a DLC pack) overrides the same key
        collections_.push_back(std::move(c));
    }
}

void AttribDatabase::add_collections(std::span<const std::uint8_t> vlt, std::span<const std::uint8_t> bin) {
    extra_vaults_.push_back(load_vault(vlt, bin));
    names_.add_strings_from(extra_vaults_.back().bin);
    parse_collection_vault(extra_vaults_.back(), true);
}

const AttribClass* AttribDatabase::find_class(std::uint64_t key) const {
    const auto it = class_index_.find(key);
    return it == class_index_.end() ? nullptr : &classes_[it->second];
}

const AttribCollection* AttribDatabase::find_collection(std::uint64_t class_key, std::uint64_t key) const {
    const auto it = collection_index_.find({class_key, key});
    return it == collection_index_.end() ? nullptr : &collections_[it->second];
}

const AttribCollection* AttribDatabase::find_collection(std::string_view class_name, std::string_view key) const {
    return find_collection(attrib_hash64(class_name), attrib_hash64(key));
}

std::vector<const AttribCollection*> AttribDatabase::inheritance_chain(const AttribCollection& c) const {
    std::vector<const AttribCollection*> chain;
    std::unordered_set<std::uint64_t> seen;
    const AttribCollection* at = &c;
    while (at) {
        if (!seen.insert(at->key).second) fail("cyclic inheritance at " + name(at->key));
        chain.push_back(at);
        if (!at->parent) break;
        const auto* parent = find_collection(at->class_key, at->parent);
        if (!parent) fail("missing parent collection " + name(at->parent) + " of " + name(at->key));
        at = parent;
    }
    return chain;
}

std::optional<AttribResolvedField> AttribDatabase::resolve_field(const AttribCollection& c, std::uint64_t field) const {
    for (const auto* link : inheritance_chain(c))
        if (const auto* v = link->own(field)) return AttribResolvedField{v, link};
    return std::nullopt;
}

std::optional<AttribResolvedField> AttribDatabase::resolve_field(const AttribCollection& c, std::string_view field) const {
    return resolve_field(c, attrib_hash64(field));
}

std::vector<AttribResolvedField> AttribDatabase::resolve_all(const AttribCollection& c) const {
    std::vector<AttribResolvedField> out;
    std::unordered_set<std::uint64_t> seen;
    for (const auto* link : inheritance_chain(c))
        for (auto it = link->values.rbegin(); it != link->values.rend(); ++it)
            if (seen.insert(it->field).second) out.push_back({&*it, link});
    return out;
}

// ---------------------------------------------------------------- materials

namespace {
const AttribCollection* split_material(const AttribDatabase& db, std::string_view name, std::string& cls,
                                       std::string& key) {
    const auto dot = name.find('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 == name.size()) return nullptr;
    cls = "material_" + std::string(name.substr(0, dot));
    key = std::string(name.substr(dot + 1));
    return db.find_collection(cls, key);
}
} // namespace

std::optional<AttribMaterial> resolve_material(const AttribDatabase& db, std::string_view attributor_material_name) {
    AttribMaterial m;
    m.requested = attributor_material_name;
    m.attributor_name = attributor_material_name;
    const AttribCollection* c = split_material(db, m.attributor_name, m.class_name, m.collection_name);
    if (!c) {
        // Legacy names via material_namemap.default `mapping` (tStringCouple: legacy, target).
        const auto* map = db.find_collection("material_namemap", "default");
        const auto field = map ? db.resolve_field(*map, "mapping") : std::nullopt;
        if (!field || !field->value->array || field->value->array->stride < 8) return std::nullopt;
        for (const auto& item : field->value->array->items) {
            if (field->value->heap_string(be32(item, 0)) != attributor_material_name) continue;
            m.attributor_name = field->value->heap_string(be32(item, 4));
            c = split_material(db, m.attributor_name, m.class_name, m.collection_name);
            break;
        }
        if (!c) return std::nullopt;
    }
    m.class_key = c->class_key;
    m.collection_key = c->key;
    for (const auto* link : db.inheritance_chain(*c)) m.chain.push_back(db.name(link->key));

    if (const auto f = db.resolve_field(*c, "effect"); f && f->value->is_text() && !f->value->array)
        m.effect = f->value->text();
    if (const auto f = db.resolve_field(*c, vlt::kFieldPassRef); f && !f->value->array && f->value->raw.size() >= 24) {
        m.pass_ref = f->value->refspec();
        if (!m.pass_ref->null()) {
            m.pass_name = db.name(m.pass_ref->key);
            if (const auto* pass = db.find_collection(m.pass_ref->class_key, m.pass_ref->key))
                if (const auto guid = db.resolve_field(*pass, "GUID"); guid && !guid->value->array)
                    m.pass_guid = guid->value->as_int32();
        }
    }
    if (const auto f = db.resolve_field(*c, "m_params"); f && f->value->array) m.m_params = f->value->vector4_array();
    if (const auto f = db.resolve_field(*c, vlt::kFieldSamplers); f && f->value->array && f->value->array->stride >= 20) {
        for (const auto& item : f->value->array->items) {
            AttribSampler s;
            s.name = f->value->heap_string(be32(item, 0));
            for (std::size_t i = 0; i < 4; ++i) s.raw_words[i] = be32(item, 4 + i * 4);
            m.samplers.push_back(std::move(s));
        }
    }
    if (const auto f = db.resolve_field(*c, "exposure"); f && !f->value->array) m.exposure = f->value->as_float();
    m.fields = db.resolve_all(*c);
    return m;
}

} // namespace skate3::assets
