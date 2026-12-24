// SPDX-License-Identifier: GPL-3.0-only
// ==== Create-A-Skater ==== geometry (assets/include/skate3/assets/cas_parts.hpp): one cas_db part model RX2 read into the
// S3SKTR06 part the old project exported, and the skater composed from its parts. A port of the old project's Python path
// (skate 3 recomp release package setup-source/tools, run by tools/cas/cas_build.py):
//   vendor/skate3_anim/rx2_skeleton.py parse_rx2 (RW4 header, section index, tRModelData bones, the 0xEB0023 mesh descriptor
//   and its vertex / index streams), asset_pipeline/retail_character.py decode_dense_morphs / morph_weight,
//   asset_pipeline/character_glb.py convert (live_morphs False: the morphs baked into the positions) and
//   tools/glb_to_skater.py --skinned-character --native-frames (vertex layout, RX2 skin rows, joint table, parents).
// The same inputs are refused as that path refuses them. HOST: the glTF step evaluated each vertex through joint world x
// inverse bind, which is the identity up to float32 rounding (< 1e-6 m), so positions / frames are taken as decoded.
#include "skate3/assets/cas_parts.hpp"
#include "skate3/io/long_path.hpp"
#include "skate3/assets/rx2_world.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <fstream>
#include <stdexcept>

namespace skate3::assets {
namespace {

constexpr std::uint32_t kModelData = 0x00EB0001; // pegasus::tRModelData (rx2_skeleton TYPE_MODEL_DATA)
constexpr std::uint32_t kModelHeader = 0x00EB000D; // the model's header: its own 64-bit id at +0x80 (the ROPA r2b key, 0x82C2B930)
constexpr std::uint32_t kMorphDesc = 0x00EB000E; // retail_character TYPE_MORPH_DESC
// renderengine::VertexFormat codes rx2_skeleton.VTX_FORMATS decodes (anything else is skipped as it skips it).
constexpr std::uint32_t kShort4 = 0x001A215A, kUbyte4 = 0x001A2286, kShort2N = 0x002C2159, kFloat2 = 0x002C23A5,
                        kPacked111110 = 0x002A2190, kMorphFactor = 0x002C83A4,
                        kHalf4 = 0x001A2360; // ==== living world ==== vehicle positions: four big-endian float16 (tools/livingworld/lw_common.py)
enum Usage : std::uint8_t { position = 0, blend_weight = 1, blend_indices = 2, normal = 3, texcoord = 5, tangent = 6, binormal = 7 };

std::runtime_error fail(std::string_view slot, const std::string& what) {
    return std::runtime_error("CAS part " + std::string(slot) + ": " + what);
}

// Big-endian reads with the bounds struct.unpack_from enforces.
struct Be {
    std::span<const std::uint8_t> d;
    void need(std::uint64_t at, std::uint64_t n) const {
        if (at > d.size() || n > d.size() - at) throw std::runtime_error("RX2 read past the end of the file");
    }
    std::uint8_t u8(std::uint64_t at) const { need(at, 1); return d[at]; }
    std::uint16_t u16(std::uint64_t at) const { need(at, 2); return static_cast<std::uint16_t>(d[at] << 8 | d[at + 1]); }
    std::uint32_t u32(std::uint64_t at) const {
        need(at, 4);
        return std::uint32_t(d[at]) << 24 | std::uint32_t(d[at + 1]) << 16 | std::uint32_t(d[at + 2]) << 8 | d[at + 3];
    }
    std::int16_t s16(std::uint64_t at) const { return static_cast<std::int16_t>(u16(at)); }
    float f32(std::uint64_t at) const { return std::bit_cast<float>(u32(at)); }
    std::string cstr(std::uint64_t at) const { // rx2_skeleton._cstr (ValueError without a terminator)
        need(at, 0);
        const auto* end = static_cast<const std::uint8_t*>(std::memchr(d.data() + at, 0, d.size() - at));
        if (!end) throw std::runtime_error("RX2 string has no terminator");
        return {reinterpret_cast<const char*>(d.data() + at), static_cast<std::size_t>(end - (d.data() + at))};
    }
};

// rx2_skeleton.parse_sections: 24-byte entries {offset, 0, size, alignment, type index, type code}; raw GPU buffers
// (0x00010031) are offsets into the arena at header +0x44.
struct Section { std::uint32_t offset{}, size{}, type{}; std::uint64_t file_offset{}; };

std::string upper(std::string_view s) {
    std::string out(s);
    for (auto& c : out) if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return out;
}
std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

// rx2_skeleton.CANONICAL_PARENT: the character / board rig's parent names (the RX2 stores none; Sk8::RemapBones resolves
// names against the .abin HierarchyData). glb_to_skater writes a joint's parent as this DIRECT parent's joint, -1 when that
// joint is absent from the whole table (not the nearest present ancestor _assign_parents walks to). "" = root / unknown.
const std::string& canonical_parent(std::string_view joint) {
    static const auto table = [] {
        std::unordered_map<std::string, std::string> p{
            {"hips", ""}, {"spine", "hips"}, {"spine1", "spine"}, {"spine2", "spine1"}, {"spine3", "spine2"},
            {"neck", "spine3"}, {"neck1", "neck"}, {"head", "neck1"}, {"skateboard_root", ""},
            {"truck_front", "skateboard_root"}, {"truck_back", "skateboard_root"}, {"left_wheelfront", "truck_front"},
            {"right_wheelfront", "truck_front"}, {"left_wheelback", "truck_back"}, {"right_wheelback", "truck_back"},
            {"face", "head"}, {"offset_jaw", "face"}, {"jaw", "offset_jaw"}, {"offset_chin", "jaw"}, {"chin", "offset_chin"},
            {"tongue", "jaw"}, {"tonguetip", "tongue"}};
        for (const std::string s : {"left", "right"}) {
            for (const auto& [child, parent] : std::initializer_list<std::pair<const char*, std::string>>{
                     {"shoulder", "spine3"}, {"arm", s + "shoulder"}, {"armtwist", s + "arm"}, {"forearm", s + "arm"},
                     {"forearmtwist", s + "forearm"}, {"forearmtwist1", s + "forearm"}, {"hand", s + "forearm"},
                     {"upleg", "hips"}, {"uplegtwist", s + "upleg"}, {"leg", s + "upleg"}, {"foot", s + "leg"},
                     {"toebase", s + "foot"}, {"inhandring", s + "hand"}, {"inhandpinky", s + "hand"}})
                p[s + child] = parent;
            for (const std::string f : {"thumb", "index", "middle"}) {
                p[s + "hand" + f + "1"] = s + "hand";
                p[s + "hand" + f + "2"] = s + "hand" + f + "1";
                p[s + "hand" + f + "3"] = s + "hand" + f + "2";
            }
            for (const std::string f : {"ring", "pinky"}) {
                p[s + "hand" + f + "1"] = s + "inhand" + f;
                p[s + "hand" + f + "2"] = s + "hand" + f + "1";
                p[s + "hand" + f + "3"] = s + "hand" + f + "2";
            }
        }
        for (const char* f : {"leftlowerlip", "lowerlip", "rightlowerlip", "leftcheek", "leftcrease", "lefteye",
                              "leftinnereyebrow", "leftloweyelid", "leftmouth", "leftnose", "leftoutereyebrow", "leftupcheek",
                              "leftupeyelid", "leftupperlip", "rightcheek", "rightcrease", "righteye", "rightinnereyebrow",
                              "rightloweyelid", "rightmouth", "rightnose", "rightoutereyebrow", "rightupcheek",
                              "rightupeyelid", "rightupperlip", "upperlip"})
            p.emplace(f, "face"); // _P.setdefault: flat children of Face in the shipped face rigs
        // ==== living world ==== the pedestrian rig's own bones (tools/livingworld/convert_peds.py PED_PARENT_FIXUPS)
        for (const auto& [child, parent] : std::initializer_list<std::pair<const char*, const char*>>{
                 {"eyelids", "head"}, {"headend", "head"}, {"eyebrow", "head"}, {"mouth", "head"},
                 {"lefthandthumb", "lefthand"}, {"righthandthumb", "righthand"}})
            p.emplace(child, parent);
        return p;
    }();
    static const std::string none;
    const auto it = table.find(lower(joint));
    return it == table.end() ? none : it->second;
}

// rx2_skeleton._parse_vertex_descriptor (0x000200E9): elements at +0x10, one stride byte per element after them.
struct Element { std::uint16_t offset{}; std::uint32_t format{}; std::uint8_t usage{}, usage_index{}; };
struct Descriptor { std::vector<Element> elements; std::uint32_t stride{}; };
Descriptor vertex_descriptor(const Be& be, std::uint64_t base, std::uint32_t size) {
    Descriptor out;
    const auto n = be.u16(base + 0x08);
    for (std::uint32_t i = 0; i < n; ++i) {
        const auto o = base + 0x10 + 16u * i;
        out.elements.push_back({be.u16(o + 2), be.u32(o + 4), be.u8(o + 9), be.u8(o + 10)});
    }
    const auto tail = base + 0x10 + 16u * n;
    if (n && tail + n <= base + size) out.stride = be.u8(tail);
    return out;
}

// One decoded stream of _decode_vertices (`width` components per vertex, 0 = absent).
struct Stream { std::uint32_t width = 0; std::vector<std::array<double, 4>> v; };

// IEEE 754 binary16 -> double (subnormals, infinities and NaN included).
double half_to_double(std::uint16_t h) {
    const int sign = h >> 15, exponent = (h >> 10) & 0x1F, mantissa = h & 0x3FF;
    double v = exponent == 0 ? std::ldexp(mantissa, -24)
             : exponent == 31 ? (mantissa ? std::numeric_limits<double>::quiet_NaN() : std::numeric_limits<double>::infinity())
                              : std::ldexp(mantissa + 1024, exponent - 25);
    return sign ? -v : v;
}

// rx2_skeleton._dec_11_11_10: signed 11/11/10 normalised, x in the low bits.
std::array<double, 4> packed_11_11_10(std::uint32_t u) {
    std::array<double, 4> out{};
    const std::uint32_t shift[3]{0, 11, 22}, bits[3]{11, 11, 10};
    for (unsigned k = 0; k < 3; ++k) {
        auto v = static_cast<std::int32_t>((u >> shift[k]) & ((1u << bits[k]) - 1u));
        if (v >= 1 << (bits[k] - 1)) v -= 1 << bits[k];
        out[k] = v / static_cast<double>((1 << (bits[k] - 1)) - 1);
    }
    return out;
}

// rx2_skeleton._decode_vertices for one element: the formats it understands, in its dispatch order. Positions are int16
// at 2^-14 m with a +0.8 m Y bias (POS_SCALE / POS_BIAS, baked into the character vertex shader).
void decode_stream(const Be& be, std::uint64_t vb, std::uint32_t count, std::uint32_t stride, const Element& e, Stream& out) {
    const auto at = [&](std::uint32_t v) { return vb + std::uint64_t(v) * stride + e.offset; };
    std::uint32_t width = 0, bytes = 0;
    if (e.usage == position && e.format == kShort4) width = 3, bytes = 6;
    else if (e.usage == position && e.format == kHalf4) width = 3, bytes = 6; // unbiased metres, as lw_common.parse_model reads them
    else if (e.format == kPacked111110) width = 3, bytes = 4;
    else if (e.format == kShort2N || e.format == kFloat2) width = 2, bytes = e.format == kFloat2 ? 8 : 4;
    else if (e.format == kUbyte4) width = 4, bytes = 4;
    else return;
    if (count) be.need(at(count - 1), bytes);
    out.width = width;
    out.v.resize(count);
    for (std::uint32_t v = 0; v < count; ++v) {
        auto& r = out.v[v];
        const auto o = at(v);
        if (e.usage == position && e.format == kShort4)
            r = {be.s16(o) / 16384.0, be.s16(o + 2) / 16384.0 + 0.8, be.s16(o + 4) / 16384.0, 0.0};
        else if (e.usage == position && e.format == kHalf4)
            r = {half_to_double(be.u16(o)), half_to_double(be.u16(o + 2)), half_to_double(be.u16(o + 4)), 0.0};
        else if (e.format == kPacked111110) r = packed_11_11_10(be.u32(o));
        else if (e.format == kShort2N) r = {be.s16(o) / 32768.0, be.s16(o + 2) / 32768.0, 0.0, 0.0};
        else if (e.format == kFloat2) r = {be.f32(o), be.f32(o + 4), 0.0, 0.0};
        else if (e.usage == blend_weight)
            for (unsigned k = 0; k < 4; ++k) r[k] = be.u8(o + k) / 255.0;
        else
            for (unsigned k = 0; k < 4; ++k) r[k] = be.u8(o + k);
    }
}

bool board_slot(std::string_view slot) { return slot.starts_with("Skate"); } // glb_to_skater skips Retail_Skate*

// The 17 face targets the old recipe drives (default_skater_retail_manifest.json morph_assembly.face_targets: the local_*
// names of cac_morph_params) and their weight when the record names none (preset body_mods.face_fields).
constexpr std::array<std::string_view, 17> kFaceTargets{
    "local_brows_depth", "local_brows_height", "local_brows_rotation", "local_chin_length", "local_eye_height",
    "local_eye_rotation", "local_eye_width", "local_jaw_chiseled", "local_jaw_depth", "local_mouth_corner",
    "local_mouth_height", "local_mouth_lipsize", "local_mouth_width", "local_nose_curve", "local_nose_height",
    "local_nose_length", "local_nose_width"};
constexpr float kFaceFieldDefault = 0.25f;

// character_glb.convert: positions += deltas * weight per target in the RX2's order (float64), then float32.
void bake_positions(std::span<SkateVertex> out, const CasPartGeometry& part, const CasMorphValues& values) {
    const auto& src = part.model.vertices;
    if (out.size() != src.size()) throw fail(part.slot, "composed vertex range does not match the part");
    std::vector<std::pair<const CasMorphTarget*, double>> active;
    for (const auto& m : part.morphs)
        if (const double w = cas_morph_weight(m.name, values); w != 0.0) active.emplace_back(&m, w);
    for (std::size_t i = 0; i < src.size(); ++i) {
        double p[3]{src[i].position[0], src[i].position[1], src[i].position[2]};
        for (const auto& [m, w] : active)
            for (unsigned k = 0; k < 3; ++k) p[k] += static_cast<double>(m->position[i][k]) * w;
        for (unsigned k = 0; k < 3; ++k) out[i].position[k] = static_cast<float>(p[k]);
    }
}

} // namespace

CasPartGeometry read_cas_part_geometry(std::span<const std::uint8_t> rx2, std::string_view slot, bool hair_uv2, bool normals_only) {
    const Be be{rx2};
    static constexpr std::uint8_t kMagic[12]{0x89, 'R', 'W', '4', 'x', 'b', '2', 0, '\r', '\n', 0x1a, '\n'};
    if (rx2.size() < 0x60 || std::memcmp(rx2.data(), kMagic, sizeof kMagic) != 0) throw fail(slot, "not an RW4 .rx2 file");
    CasPartGeometry out;
    out.slot = std::string(slot);
    try {
        // rx2_skeleton.parse_header / parse_sections.
        const auto section_count = be.u32(0x20), index = be.u32(0x30), gpu_arena = be.u32(0x44);
        std::vector<Section> sections(section_count);
        for (std::uint32_t i = 0; i < section_count; ++i) {
            const auto o = index + 24ull * i;
            auto& s = sections[i];
            s.offset = be.u32(o), s.size = be.u32(o + 8), s.type = be.u32(o + 0x14);
            s.file_offset = s.type == kRx2BaseResource ? std::uint64_t(gpu_arena) + s.offset : s.offset;
        }
        const auto model_data = std::find_if(sections.begin(), sections.end(), [](const Section& s) { return s.type == kModelData; });
        if (model_data == sections.end()) throw std::runtime_error("no 0x00EB0001 tRModelData section");
        std::vector<const Section*> mesh_descs;
        for (const auto& s : sections) if (s.type == kRx2MeshDescriptor) mesh_descs.push_back(&s);
        // decode_dense_morphs wants exactly one mesh descriptor, and convert one renderable mesh.
        if (mesh_descs.size() != 1) throw std::runtime_error("expected one mesh descriptor, found " + std::to_string(mesh_descs.size()));

        // rx2_skeleton._parse_model_data: tRModelData {bbox, IBP matrices, mesh table, name table, name pool, counts}.
        const auto md = model_data->file_offset;
        const auto p_ibp = be.u32(md + 0x20), p_mesh = be.u32(md + 0x24), p_names = be.u32(md + 0x28), p_pool = be.u32(md + 0x2C);
        const auto n_bones = be.u16(md + 0x34);
        if (std::uint64_t(p_ibp) + 64ull * n_bones > p_mesh) throw std::runtime_error("IBP array overruns mesh table");
        if (p_pool < p_names || (p_pool - p_names) / 4 != n_bones) throw std::runtime_error("bone name table size != m_iNumBones");
        struct Bone { std::string name; std::array<float, 16> ibp; };
        std::vector<Bone> bones(n_bones);
        for (std::uint32_t i = 0; i < n_bones; ++i) {
            bones[i].name = be.cstr(md + be.u32(md + p_names + 4ull * i));
            for (unsigned k = 0; k < 16; ++k) bones[i].ibp[k] = be.f32(md + p_ibp + 64ull * i + 4ull * k);
        }

        // rx2_skeleton._parse_mesh_desc / _attach_geometry. The descriptor's section numbers are type checked, else the first
        // section of the type (_section_by_index); raw arena buffers are matched to the VB / IB descriptors by byte size.
        const auto mesh = mesh_descs.front()->file_offset;
        std::vector<std::uint16_t> palette(be.u32(mesh + 0x48));
        for (std::size_t i = 0; i < palette.size(); ++i) palette[i] = be.u16(mesh + be.u32(mesh + 0x4C) + 2ull * i);
        const auto section = [&](std::uint32_t at, std::uint32_t type) -> const Section* {
            const auto i = be.u32(mesh + at);
            if (i < sections.size() && sections[i].type == type) return &sections[i];
            for (const auto& s : sections) if (s.type == type) return &s;
            return nullptr;
        };
        const auto* vdesc_s = section(0x28, kRx2VertexDeclaration);
        const auto* ibd_s = section(0x30, kRx2IndexBuffer);
        const auto* vbd_s = section(0x34, kRx2VertexBuffer);
        if (!vdesc_s || !ibd_s || !vbd_s) throw std::runtime_error("mesh has no vertex / index buffer descriptors");
        const auto vdesc = vertex_descriptor(be, vdesc_s->file_offset, vdesc_s->size);
        const auto vb_bytes = be.u32(vbd_s->file_offset + 0x20);
        const auto ib_bytes = be.u32(ibd_s->file_offset + 0x1C), index_count = be.u32(ibd_s->file_offset + 0x20);
        if (!vdesc.stride) throw std::runtime_error("mesh vertex stride is 0");
        std::vector<const Section*> raws;
        for (const auto& s : sections) if (s.type == kRx2BaseResource) raws.push_back(&s);
        std::stable_sort(raws.begin(), raws.end(), [](const Section* a, const Section* b) { return a->offset < b->offset; });
        const Section* vb_s = nullptr;
        const Section* ib_s = nullptr;
        for (const auto* s : raws) if (!vb_s && s->size == vb_bytes) vb_s = s;
        for (const auto* s : raws) if (!ib_s && s->size == ib_bytes && s != vb_s) ib_s = s;
        if (!vb_s && !raws.empty()) vb_s = raws[0];
        if (!ib_s && raws.size() > 1) ib_s = raws[1];
        if (!vb_s || !ib_s) throw std::runtime_error("mesh vertex / index buffer not found");
        const auto count = vb_bytes / vdesc.stride;

        Stream positions, weights, joints, uvs, uvs2, tangents, binormals, normals;
        for (const auto& e : vdesc.elements) { // a repeated usage keeps the last element, as the dict assignment does
            Stream* target = e.usage_index == 0 && e.usage == position        ? &positions
                             : e.usage_index == 0 && e.usage == blend_weight  ? &weights
                             : e.usage_index == 0 && e.usage == blend_indices ? &joints
                             : e.usage == texcoord && e.usage_index < 2       ? (e.usage_index ? &uvs2 : &uvs)
                             : e.usage_index == 0 && e.usage == tangent       ? &tangents
                             : e.usage_index == 0 && e.usage == binormal      ? &binormals
                             : e.usage_index == 0 && e.usage == normal        ? &normals
                                                                              : nullptr;
            if (target) decode_stream(be, vb_s->file_offset, count, vdesc.stride, e, *target);
            // ==== cloth / hair ==== the short4 position's w: ClothInit 0x827829B8 reads it (GetUncompressedVector, component 3)
            // as the vertex's ROPA particle.
            if (e.usage_index == 0 && e.usage == position && e.format == kShort4) {
                if (count) be.need(vb_s->file_offset + std::uint64_t(count - 1) * vdesc.stride + e.offset, 8);
                out.coord_index.resize(count);
                for (std::uint32_t v = 0; v < count; ++v)
                    out.coord_index[v] = be.s16(vb_s->file_offset + std::uint64_t(v) * vdesc.stride + e.offset + 6);
            }
        }
        if (normals.width == 3) {
            out.authored_normal.resize(count);
            for (std::uint32_t v = 0; v < count; ++v)
                for (unsigned k = 0; k < 3; ++k) out.authored_normal[v][k] = static_cast<float>(normals.v[v][k]);
        }
        if (const auto header = std::find_if(sections.begin(), sections.end(), [](const Section& s) { return s.type == kModelHeader; });
            header != sections.end() && header->size >= 0x88)
            out.model_key = std::uint64_t{be.u32(header->file_offset + 0x80)} << 32 | be.u32(header->file_offset + 0x84);
        be.need(ib_s->file_offset, 2ull * index_count);
        out.model.indices.resize(index_count);
        for (std::uint32_t i = 0; i < index_count; ++i) out.model.indices[i] = be.u16(ib_s->file_offset + 2ull * i);

        // What convert / glb_to_skater go on to require of the one mesh.
        if (positions.width != 3 || !count || !index_count) throw std::runtime_error("mesh has no positions / indices");
        if (index_count % 3 || std::any_of(out.model.indices.begin(), out.model.indices.end(), [&](auto i) { return i >= count; }))
            throw std::runtime_error("triangle list does not cover the index buffer (RX2 topology mismatch)");
        if (uvs.width != 2) throw std::runtime_error("mesh has no TEXCOORD0");
        if (uvs2.width && uvs2.width != 2) throw std::runtime_error("malformed secondary UV stream");
        if (!uvs2.width && slot == "Hair" && hair_uv2) throw std::runtime_error("Retail_Hair requires TEXCOORD_1"); // secondary_uvs
        if (normals_only && !tangents.width && !binormals.width) {
            if (normals.width != 3) { // no normals either (material type pedestrian_low: position, UV and skin): from its triangles
                normals = {3, std::vector<std::array<double, 4>>(count)};
                const auto& ix = out.model.indices;
                for (std::size_t t = 0; t + 2 < ix.size(); t += 3) {
                    const auto &a = positions.v[ix[t]], &b = positions.v[ix[t + 1]], &c = positions.v[ix[t + 2]];
                    const double u[3]{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, w[3]{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
                    for (unsigned k = 0; k < 3; ++k)
                        for (unsigned j = 0; j < 3; ++j) normals.v[ix[t + j]][k] += u[(k + 1) % 3] * w[(k + 2) % 3] - u[(k + 2) % 3] * w[(k + 1) % 3];
                }
                for (auto& n : normals.v)
                    if (const double l = std::hypot(n[0], n[1], n[2]); l > 0) for (unsigned k = 0; k < 3; ++k) n[k] /= l;
                    else n = {0, 1, 0, 0};
            }
            tangents = binormals = {3, std::vector<std::array<double, 4>>(count)};
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto& n = normals.v[i];
                auto& t = tangents.v[i];
                t = std::abs(n[1]) < 0.9 ? std::array<double, 4>{n[2], 0, -n[0], 0} : std::array<double, 4>{0, -n[2], n[1], 0}; // y x n, or x x n
                const double l = std::hypot(t[0], t[1], t[2]);
                for (unsigned k = 0; k < 3; ++k) t[k] = l > 0 ? t[k] / l : 0;
                binormals.v[i] = {n[1] * t[2] - n[2] * t[1], n[2] * t[0] - n[0] * t[2], n[0] * t[1] - n[1] * t[0], 0}; // n x t
            }
        }
        if (tangents.width != 3 || binormals.width != 3) throw std::runtime_error("Missing authored frame Retail_" + out.slot);
        if (weights.width != 4 || joints.width != 4 || palette.empty() || joints.v.size() < count)
            throw std::runtime_error("Missing authored RX2 skin Retail_" + out.slot);

        // The part's joint table: its RX2 bones by upper-case name, first appearance (glb_to_skater retail_joint_index).
        auto& skin = out.model.skin.emplace();
        std::unordered_map<std::string, std::uint32_t> joint_of;
        std::vector<std::uint32_t> bone_joint(bones.size());
        for (std::size_t b = 0; b < bones.size(); ++b) {
            const auto [it, added] = joint_of.emplace(upper(bones[b].name), static_cast<std::uint32_t>(skin.joint_names.size()));
            if (added) {
                skin.joint_names.push_back(bones[b].name);
                skin.inverse_bind.push_back(bones[b].ibp); // row-vector rows == the C++ column-vector Mat4
            }
            bone_joint[b] = it->second;
        }
        if (skin.joint_names.size() > 256) throw std::runtime_error("more than 256 joints");
        for (const auto& name : skin.joint_names) {
            const auto& parent = canonical_parent(name);
            const auto it = parent.empty() ? joint_of.end() : joint_of.find(upper(parent));
            skin.joint_parents.push_back(it == joint_of.end() ? -1 : static_cast<std::int32_t>(it->second));
        }

        out.model.native_frames = true;
        out.model.materials.push_back({"Retail_" + out.slot, 0, 0, 0.5f, 0, 0, 0, 0, false, false, true});
        out.model.vertices.resize(count);
        skin.joints.resize(count);
        skin.weights.resize(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            auto& v = out.model.vertices[i];
            const auto& b = binormals.v[i];
            const auto& uv2 = uvs2.width ? uvs2.v[i] : uvs.v[i]; // single-UV parts reuse UV0 (secondary_uvs)
            const float bz = static_cast<float>(b[2]);
            for (unsigned k = 0; k < 3; ++k) {
                v.position[k] = static_cast<float>(positions.v[i][k]);
                v.normal[k] = static_cast<float>(tangents.v[i][k]); // the authored tangent (S3SKTR05/06 wire layout)
            }
            for (unsigned k = 0; k < 2; ++k) {
                v.uv[k] = static_cast<float>(uvs.v[i][k]);
                v.lightmap_uv[k] = static_cast<float>(uv2[k]);
                v.decal_uv[k] = static_cast<float>(b[k]);
            }
            std::memcpy(v.tangent_frame, &bz, sizeof bz);
            v.material = 1;
            for (const float f : {v.uv[0], v.uv[1], v.lightmap_uv[0], v.lightmap_uv[1], v.normal[0], v.normal[1], v.normal[2],
                                  v.decal_uv[0], v.decal_uv[1], bz})
                if (!std::isfinite(f)) throw std::runtime_error("Non-finite character data");
            // glb_to_skater native skin rows: palette slot -> RX2 bone -> joint by name; weight max(0, w) / their sum,
            // a zero weight's joint written as 0.
            double w[4], total = 0.0;
            for (unsigned k = 0; k < 4; ++k) {
                const auto slot_index = static_cast<std::size_t>(joints.v[i][k]);
                const std::size_t bone = slot_index < palette.size() ? palette[slot_index] : 0;
                if (bone >= bones.size()) throw std::runtime_error("skin bone outside the RX2 bone table");
                w[k] = std::max(0.0, weights.v[i][k]);
                total += w[k];
                skin.joints[i][k] = static_cast<std::uint8_t>(w[k] > 0.0 ? bone_joint[bone] : 0u);
            }
            if (total <= 1.0e-8) throw std::runtime_error("RX2 skin vertex has no nonzero weights Retail_" + out.slot);
            for (unsigned k = 0; k < 4; ++k) skin.weights[i][k] = static_cast<float>(w[k] / total);
        }

        // retail_character.decode_dense_morphs: the descriptor's morph table {u64 hash, u32 stream section, u32 name}; each
        // target is the five sections {raw, VB, decl, descriptor, 0xEB000E} ending at its section, 16-byte vertices
        // {int16 x, y, z, remap; packed normal delta; float factor 1.0}, positions at 2^-14 m.
        const auto morph_count = be.u32(mesh + 0x50), morph_table = be.u32(mesh + 0x54);
        out.morphs.resize(morph_count);
        for (std::uint32_t m = 0; m < morph_count; ++m) {
            const auto entry = mesh + morph_table + 16ull * m;
            auto& target = out.morphs[m];
            const auto di = be.u32(entry + 8);
            target.name = be.cstr(mesh + be.u32(entry + 12));
            if (di < 4 || di >= sections.size()) throw std::runtime_error("morph " + target.name + " has an invalid descriptor index");
            const Section* s = &sections[di - 4];
            if (s[0].type != kRx2BaseResource || s[1].type != kRx2VertexBuffer || s[2].type != kRx2BufferSet ||
                s[3].type != kRx2VertexDeclaration || s[4].type != kMorphDesc)
                throw std::runtime_error("morph " + target.name + " stream layout changed");
            const auto bytes = be.u32(s[1].file_offset + 0x20);
            if (bytes != 16ull * count || s[0].size != bytes) throw std::runtime_error("morph " + target.name + " byte size changed");
            const auto d = vertex_descriptor(be, s[3].file_offset, s[3].size);
            const bool layout = d.stride == 16 && d.elements.size() == 3 &&
                                d.elements[0].usage == position && d.elements[0].usage_index == 0 && d.elements[0].format == kShort4 && d.elements[0].offset == 0 &&
                                d.elements[1].usage == 3 && d.elements[1].usage_index == 0 && d.elements[1].format == kPacked111110 && d.elements[1].offset == 8 &&
                                d.elements[2].usage == blend_weight && d.elements[2].usage_index == 0 && d.elements[2].format == kMorphFactor && d.elements[2].offset == 12;
            if (!layout) throw std::runtime_error("morph " + target.name + " vertex declaration changed");
            be.need(s[0].file_offset, bytes);
            target.position.resize(count);
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto o = s[0].file_offset + 16ull * i;
                if (be.u32(o + 12) != 0x3F800000u) throw std::runtime_error("morph " + target.name + " has an unhandled vertex factor");
                target.position[i] = {be.s16(o) / 16384.f, be.s16(o + 2) / 16384.f, be.s16(o + 4) / 16384.f};
            }
        }
    } catch (const std::runtime_error& e) {
        throw fail(slot, e.what());
    }

    // cas_build.py part_profiles: re.search(rb'character\.([a-z_0-9]+)', rx2), the VLT material_character key.
    const std::string_view text(reinterpret_cast<const char*>(rx2.data()), rx2.size());
    constexpr std::string_view key = "character.";
    for (auto at = text.find(key); at != std::string_view::npos && out.shader_variant.empty(); at = text.find(key, at + 1)) {
        auto end = at + key.size();
        while (end < text.size() && ((text[end] >= 'a' && text[end] <= 'z') || (text[end] >= '0' && text[end] <= '9') || text[end] == '_')) ++end;
        out.shader_variant = std::string(text.substr(at + key.size(), end - at - key.size()));
    }
    return out;
}

// retail_character.morph_weight with tools/cas/cas_build.py undriven_morphs: fat / fat_* take Body Shape fat, thin / thin_*
// thin, the face targets their record value (face_fields 0.25 when the record has none); any other target (the female
// heads' global_ethnicity_*) stays at 0.
float cas_morph_weight(std::string_view target, const CasMorphValues& values) {
    if (target == "fat" || target.starts_with("fat_")) return values.fat;
    if (target == "thin" || target.starts_with("thin_")) return values.thin;
    if (std::find(kFaceTargets.begin(), kFaceTargets.end(), target) == kFaceTargets.end()) return 0.f;
    const auto it = values.targets.find(std::string(target));
    return it == values.targets.end() ? kFaceFieldDefault : it->second;
}

SkaterModel compose_cas_skater(std::span<const CasPartGeometry* const> parts, const CasMorphValues& values,
                               std::span<const std::string> joint_order, std::span<const std::uint8_t> ropa_material) {
    if (!ropa_material.empty() && ropa_material.size() != parts.size()) throw std::invalid_argument("CAS skater: one ropa flag per part");
    SkaterModel out;
    out.native_frames = true;
    auto& skin = out.skin.emplace();
    std::unordered_map<std::string, std::uint32_t> joint_of; // upper-case name -> joint
    std::vector<bool> bound;                                  // inverse bind taken from a part yet
    const auto add = [&](const std::string& name) {
        const auto [it, added] = joint_of.emplace(upper(name), static_cast<std::uint32_t>(skin.joint_names.size()));
        if (added) {
            skin.joint_names.push_back(name);
            skin.inverse_bind.push_back({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}); // HOST: a kept joint no part binds
            bound.push_back(false);
        }
        return it->second;
    };
    for (const auto& name : joint_order) add(name);
    std::size_t vertex_total = 0, index_total = 0;
    for (const auto* part : parts)
        if (part && !board_slot(part->slot)) vertex_total += part->model.vertices.size(), index_total += part->model.indices.size();
    out.vertices.reserve(vertex_total);
    out.indices.reserve(index_total);
    skin.joints.reserve(vertex_total);
    skin.weights.reserve(vertex_total);
    for (std::size_t part_index = 0; part_index < parts.size(); ++part_index) {
        const auto* part = parts[part_index];
        if (!part || board_slot(part->slot)) continue;
        const auto& m = part->model;
        if (!m.skin || m.skin->joints.size() != m.vertices.size() || m.skin->weights.size() != m.vertices.size() ||
            m.skin->inverse_bind.size() != m.skin->joint_names.size())
            throw fail(part->slot, "part has no RX2 skin");
        // glb_to_skater: joints in part order, first appearance by upper-case name keeps its inverse bind.
        std::vector<std::uint8_t> remap(m.skin->joint_names.size());
        for (std::size_t j = 0; j < remap.size(); ++j) {
            const auto g = add(m.skin->joint_names[j]);
            if (g > 255) throw fail(part->slot, "composed skater has more than 256 joints");
            if (!bound[g]) skin.inverse_bind[g] = m.skin->inverse_bind[j], bound[g] = true;
            remap[j] = static_cast<std::uint8_t>(g);
        }
        const auto material_base = static_cast<std::uint32_t>(out.materials.size());
        const auto texture_base = static_cast<std::uint32_t>(out.textures.size());
        for (auto material : m.materials) {
            if (material.albedo) material.albedo += texture_base;
            out.materials.push_back(std::move(material));
        }
        out.textures.insert(out.textures.end(), m.textures.begin(), m.textures.end());
        const auto vertex_base = static_cast<std::uint32_t>(out.vertices.size());
        for (auto v : m.vertices) {
            v.material += material_base;
            out.vertices.push_back(v);
        }
        for (const auto i : m.indices) out.indices.push_back(i + vertex_base);
        const bool ropa = ropa_material.empty() ? part->ropa() : ropa_material[part_index] != 0;
        if (ropa && part->coord_index.size() == m.vertices.size() && part->authored_normal.size() == m.vertices.size()) {
            SkaterModel::ClothPart c; // ==== cloth / hair ==== (ropa.hpp: SkaterCloth takes up to four, as InitCloth does)
            c.key = part->model_key;
            c.first_vertex = vertex_base;
            c.vertex_count = static_cast<std::uint32_t>(m.vertices.size());
            c.particle.reserve(m.vertices.size());
            for (const auto ci : part->coord_index) c.particle.push_back(ci < 0 ? std::uint16_t{0xFFFF} : static_cast<std::uint16_t>(ci));
            c.normal = part->authored_normal;
            out.cloth.push_back(std::move(c));
        }
        for (std::size_t i = 0; i < m.vertices.size(); ++i) {
            const auto& w = m.skin->weights[i];
            auto j = m.skin->joints[i];
            for (unsigned k = 0; k < 4; ++k) j[k] = w[k] > 0.f ? remap[j[k]] : 0; // a zero weight's joint is written as 0
            skin.joints.push_back(j);
            skin.weights.push_back(w);
        }
        bake_positions(std::span(out.vertices).subspan(vertex_base, m.vertices.size()), *part, values);
    }
    if (skin.joint_names.size() > 256) throw std::runtime_error("CAS skater: more than 256 joints");
    for (const auto& name : skin.joint_names) { // the canonical DIRECT parent's joint anywhere in the table, else -1
        const auto& parent = canonical_parent(name);
        const auto it = parent.empty() ? joint_of.end() : joint_of.find(upper(parent));
        skin.joint_parents.push_back(it == joint_of.end() ? -1 : static_cast<std::int32_t>(it->second));
    }
    return out;
}

void apply_cas_morphs(SkaterModel& composed, std::span<const CasPartGeometry* const> parts, const CasMorphValues& values) {
    std::size_t at = 0;
    for (const auto* part : parts) {
        if (!part || board_slot(part->slot)) continue;
        const auto n = part->model.vertices.size();
        if (at + n > composed.vertices.size()) throw fail(part->slot, "composed skater does not hold this part");
        bake_positions(std::span(composed.vertices).subspan(at, n), *part, values);
        at += n;
    }
    if (at != composed.vertices.size()) throw std::runtime_error("CAS skater: parts do not match the composed vertices");
}

void save_skater_model(const SkaterModel& model, const std::filesystem::path& path) {
    static_assert(std::endian::native == std::endian::little && sizeof(SkateVertex) == 56);
    if (!model.skin || model.skin->inverse_bind.size() != model.skin->joint_names.size() ||
        model.skin->joint_parents.size() != model.skin->joint_names.size() || model.skin->joints.size() != model.vertices.size() ||
        model.skin->weights.size() != model.vertices.size() || model.skin->joint_names.empty() || model.skin->joint_names.size() > 256)
        throw std::runtime_error("S3SKTR06: the model needs a retail skin covering every vertex");
    std::vector<std::uint8_t> out;
    const auto bytes = [&](const void* p, std::size_t n) {
        const auto* b = static_cast<const std::uint8_t*>(p);
        out.insert(out.end(), b, b + n);
    };
    const auto scalar = [&](auto v) { bytes(&v, sizeof v); };
    const auto string = [&](const std::string& s) {
        if (s.size() > 65535) throw std::runtime_error("S3SKTR06: name too long");
        scalar(static_cast<std::uint16_t>(s.size()));
        bytes(s.data(), s.size());
    };
    std::size_t texture_bytes = 0;
    for (const auto& t : model.textures) texture_bytes += t.rgba.size() + t.name.size() + 14;
    out.reserve(32 + model.vertices.size() * (56 + 20) + model.indices.size() * 4 + texture_bytes);
    bytes("S3SKTR06", 8); // glb_to_skater --native-frames
    for (const auto n : {model.vertices.size(), model.indices.size(), model.materials.size(), model.textures.size()})
        scalar(static_cast<std::uint32_t>(n));
    bytes(model.vertices.data(), model.vertices.size() * sizeof(SkateVertex)); // '<10fI3f': B.z in the tangent_frame bytes
    bytes(model.indices.data(), model.indices.size() * 4);
    for (const auto& m : model.materials) string(m.name), scalar(m.albedo), scalar(m.alpha_mode), scalar(m.alpha_cutoff);
    for (const auto& t : model.textures) {
        if (static_cast<std::uint64_t>(t.width) * t.height * 4 != t.rgba.size()) throw std::runtime_error("S3SKTR06: texture size mismatch");
        string(t.name), scalar(t.width), scalar(t.height), scalar(static_cast<std::uint32_t>(t.rgba.size()));
        bytes(t.rgba.data(), t.rgba.size());
    }
    const auto& skin = *model.skin;
    scalar(static_cast<std::uint32_t>(skin.joint_names.size()));
    for (std::size_t j = 0; j < skin.joint_names.size(); ++j) string(skin.joint_names[j]), scalar(skin.joint_parents[j]);
    for (const auto& m : skin.inverse_bind) bytes(m.data(), sizeof m);
    for (std::size_t i = 0; i < model.vertices.size(); ++i) bytes(skin.joints[i].data(), 4), bytes(skin.weights[i].data(), 16);
    // Written beside the target and renamed over it, so a reader never sees half a skater.
    auto temporary = path;
    temporary += ".partial";
    {
        skate3::io::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) throw std::runtime_error("S3SKTR06: cannot write " + temporary.string());
        file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        if (!file) throw std::runtime_error("S3SKTR06: write failed " + temporary.string());
    }
    skate3::io::rename(temporary, path);
}

} // namespace skate3::assets
