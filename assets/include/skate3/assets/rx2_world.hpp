// SPDX-License-Identifier: GPL-3.0-only
// Native reader for original Skate 3 (Xbox 360, TU3) world map data:
//   worldDIST_<Name>.big -> ATOC stream tables (.xst) + SFIL cells (.xsf, RefPack)
//   -> RX2 (RenderWare 4 arena, big-endian) -> meshes, Xenos vertex declarations,
//   vertex/index buffer descriptions, the 0x00EB0005 material table and texture metadata.
//
// Provenance (see docs/rendering/RX2_WORLD.md):
//  - ATOC/SFIL layout ported from skate3_streams.py (MIT, Skate 3 Custom Engine Layer
//    contributors, vendored in tools/vendor/university/tools/vanilla_map_extraction).
//  - RX2 header / TOC basics and texture fetch-constant fields from rx2_parser.py and
//    mdl_parser/parser.py (MIT, Copyright (c) 2026 duckyinnit, tools/vendor/utt), and the
//    material GUID binding idea from prepare_hawaiian_dream.py (MIT, as above).
//  - New here (verified on University data, labelled in the doc): the arena dictionary
//    references (mesh descriptor -> declaration/VB/IB dictionary indices, buffer objects ->
//    base-resource dictionary index), the subreference table that resolves material handles,
//    the material table's per-material index, and the 32-byte record type word.
// Nothing here writes game bytes anywhere; everything is read in memory.
#pragma once
#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace skate3::assets {

class BigArchive;
struct BigEntry;

// ---------------------------------------------------------------- stream tables (RECOVERED)

// ATOC asset types (skate3_streams.py).
inline constexpr std::uint32_t kAtocSimulation = 0x00000001;
inline constexpr std::uint32_t kAtocModel = 0x00000004;
inline constexpr std::uint32_t kAtocTexture = 0x00001000;

// One 64-byte big-endian ATOC v3 record.
struct AtocRecord {
    std::uint64_t asset_id{};
    std::uint32_t processor_id{}, total_size{}, header_size{}, alignment{}, gpu_size{}, asset_type{};
    std::array<std::uint8_t, 64> raw{};
};

struct AtocTable {
    std::uint32_t version{};
    std::uint32_t table_id{};   // header +12; the same word sits at SFIL +12 (observed, used as a check)
    std::vector<AtocRecord> records;
};

// Throws std::runtime_error("ATOC: ...").
AtocTable parse_atoc(std::span<const std::uint8_t>);

// One asset slot inside an SFIL cell (not yet decoded).
struct SfilEntry {
    std::uint64_t asset_id{};
    std::uint64_t offset{};                 // within the cell file
    std::uint32_t stored_size{}, header_size{}, stride{};
    std::array<std::uint32_t, 11> sections{}; // u32[11] at +128 (cpu size/stored/compression .. gpu size/stored/compression)
};

struct SfilCell {
    std::uint32_t version{}, table_id{}, first_asset_offset{};
    std::vector<SfilEntry> entries;
};

// Walks the asset slots of a cell. Throws std::runtime_error("SFIL: ...").
SfilCell parse_sfil(std::span<const std::uint8_t>);
// Decodes one slot: raw when stored_size == total_size (and header >= 128), else CPU + GPU
// sections (compression 0 raw, 1 RefPack). Result size is checked against total_size.
std::vector<std::uint8_t> decode_sfil_asset(std::span<const std::uint8_t> cell, const SfilEntry&,
                                            std::uint32_t total_size, std::uint32_t* cpu_size = nullptr);

// ---------------------------------------------------------------- RX2 arena

// Arena dictionary type IDs seen in world RX2s.
inline constexpr std::uint32_t kRx2BaseResource = 0x00010031;     // raw GPU bytes, offset relative to buffer base
inline constexpr std::uint32_t kRx2Texture = 0x000200E8;
inline constexpr std::uint32_t kRx2VertexDeclaration = 0x000200E9; // "mesh info" in the vendor parsers
inline constexpr std::uint32_t kRx2VertexBuffer = 0x000200EA;
inline constexpr std::uint32_t kRx2IndexBuffer = 0x000200EB;
inline constexpr std::uint32_t kRx2BufferSet = 0x00020081;         // 16 bytes {?, ?, ib dict, vb dict} (UNKNOWN name)
inline constexpr std::uint32_t kRx2MaterialTable = 0x00EB0005;
inline constexpr std::uint32_t kRx2References = 0x00EB000B;        // import/export reference table
inline constexpr std::uint32_t kRx2MeshDescriptor = 0x00EB0023;
inline constexpr std::uint32_t kRx2MaterialImport = 0x00EB0066;

// Material record type words (32-byte records, word 1).
inline constexpr std::uint32_t kRx2ParamReference = 0x0000FFFF; // u64 id at +0x10, string offset at +0x18
inline constexpr std::uint32_t kRx2ParamFloat = 0x00020000;     // f32 at +0x10

struct Rx2Header {
    std::uint32_t file_count{}, file_count2{}; // +0x20, +0x24
    std::uint32_t dict_offset{};               // +0x30
    std::uint32_t buffer_base{};               // +0x44 ("header size"; base of GPU data, = SFIL CPU section size)
    std::uint32_t arena_type{};                // +0x58 (= ATOC asset type: 4 model, 0x1000 texture, 1 sim)
    std::uint32_t subref_offset{}, subref_count{}; // from the 0x00010007 header section (0 if absent)
};

// One 24-byte arena dictionary record {ptr, reloc, size, alignment, type index, type id}.
struct Rx2DictEntry {
    std::uint32_t ptr{}, reloc{}, size{}, alignment{}, type_index{}, type_id{};
};

// Arena subreference {dictionary index, byte offset within that object}. A handle
// 0x00800000 | k refers to subreference k (RECOVERED on University data).
struct Rx2SubReference {
    std::uint32_t dict_index{}, offset{};
};

// 24-byte entry of the 0x00EB000B table {name offset, name hash, guid hi, guid lo, type, handle}.
struct Rx2Reference {
    std::string name;            // "" when name offset is 0
    std::uint32_t name_hash{};
    std::uint64_t guid{};
    std::uint32_t type_id{}, handle{};
};

// One 16-byte element of a 0x000200E9 record. Bytes 0..11 have the D3DVERTEXELEMENT9 layout
// {u16 stream, u16 offset, u32 type, u8 method, u8 usage, u8 usage index}; byte 11 and word 3
// are RenderWare additions (see doc). `type` is the Xbox 360 D3DDECLTYPE exactly as stored.
struct XenosVertexElement {
    std::uint16_t stream{}, offset{};
    std::uint32_t format{};      // D3DDECLTYPE as stored
    std::uint8_t method{}, usage{}, usage_index{};
    std::uint8_t rw_element_type{}; // byte 11; bit (1 << n) of the declaration's element mask (RECOVERED relation)
    std::uint32_t rw_word3{};       // word 3, always 1 so far (UNKNOWN)
    std::uint8_t stride{};          // per-element stride byte after the element array (RECOVERED: equals vertex size)

    // INFERRED field split of the D3DDECLTYPE (consistent with every type seen; see doc):
    std::uint32_t gpu_format() const { return format & 0x3Fu; }        // GPUVERTEXFORMAT (vfetch format field)
    std::uint32_t endian() const { return (format >> 6) & 3u; }        // 1 = 8in16, 2 = 8in32
    bool is_signed() const { return ((format >> 8) & 1u) != 0; }       // vfetch format_comp_all
    bool is_integer() const { return ((format >> 9) & 1u) != 0; }      // vfetch num_format_all (0 = normalised)
    std::uint32_t byte_size() const; // from gpu_format(); 0 if unknown
};

struct Rx2VertexDeclaration {
    std::uint32_t dict_index{};
    std::uint64_t offset{};          // object offset in the arena
    std::uint32_t word0{};           // +0 (0 in files; probably a runtime pointer)
    std::uint32_t element_mask{};    // +4: OR of (1 << rw_element_type) (RECOVERED relation)
    std::uint16_t element_count{};   // +8
    std::uint16_t word2_low{};       // +10 (1 so far; INFERRED stream count)
    std::uint32_t word3{};           // +12
    std::vector<XenosVertexElement> elements;
    std::uint32_t stride() const { return elements.empty() ? 0u : elements.front().stride; }
    // Canonical text key ("off:FORMAT:usage.index ..."/stride) used to group identical layouts.
    std::string key() const;
};

struct Rx2VertexBuffer {
    std::uint32_t dict_index{};          // the 0x000200EA object
    std::uint64_t object_offset{};
    std::uint32_t common{};              // D3DResource Common (1 = vertex buffer)
    std::array<std::uint32_t, 2> fetch{}; // GPUVERTEX_FETCH_CONSTANT as stored: w0 = (dict index << 2) | 3, w1 = (dwords << 2) | endian
    std::uint32_t size_bytes{};          // +0x20
    std::uint32_t base_dict_index{};     // fetch w0 >> 2 (RECOVERED: always a 0x00010031 entry)
    std::uint64_t data_offset{};         // within the arena: buffer_base + base resource ptr
    std::uint32_t data_size{};           // base resource size
    std::uint32_t stride{}, count{};     // stride from the declaration; count = size_bytes / stride
    std::uint32_t endian() const { return fetch[1] & 3u; }
};

struct Rx2IndexBuffer {
    std::uint32_t dict_index{};
    std::uint64_t object_offset{};
    std::uint32_t common{};          // 0x20000002 so far: type 2; bit 31 INFERRED index32, bits 29..30 INFERRED endian
    std::uint32_t address_field{};   // +0x18: base-resource dictionary index in files
    std::uint32_t size_bytes{};      // +0x1C
    std::uint32_t count{};           // +0x20 index count
    bool is32{};
    std::uint64_t data_offset{};
    std::uint32_t data_size{};
};

// One 32-byte material record. words = w0..w7 as stored (big-endian decoded).
struct Rx2MaterialParam {
    std::string name;                 // string at table + w0
    std::uint32_t type_word{};        // w1
    std::array<std::uint32_t, 8> words{};
    std::uint64_t record_offset{};    // within the arena
    std::optional<float> value_f;     // type 0x20000: f32 at +0x10
    std::optional<std::array<float, 4>> value_v4; // reserved: no vector type word seen in University
    std::optional<std::uint64_t> reference;      // type 0xFFFF: (w4 << 32) | w5 (0 for plain strings)
    std::string string_value;         // type 0xFFFF: string at table + w6 (when w6 != 0)
    bool known_type() const { return type_word == kRx2ParamReference || type_word == kRx2ParamFloat; }
};

struct Rx2Material {
    std::uint32_t table_dict_index{}, index_in_table{};
    std::uint64_t entry_offset{};     // 12-byte per-material entry {param count, 0, params offset}
    std::string name;                 // the "Name" string
    std::uint64_t guid{};             // the "Name" reference id
    std::string attributor_material;  // "AttribulatorMaterialName" string, e.g. environment.default
    std::vector<Rx2MaterialParam> params;
    std::map<std::string, std::uint64_t> texture_refs; // 0xFFFF records with a non-zero id, except Name
    const Rx2MaterialParam* param(std::string_view name) const;
};

// One 16-byte draw range of a mesh descriptor {primitive type, word1, start index, index count}.
struct Rx2PrimitiveRange {
    std::uint32_t primitive_type{}; // 4 = D3DPT_TRIANGLELIST (all University ranges)
    std::uint32_t word1{};          // 0 so far (UNKNOWN; possibly a base vertex)
    std::uint32_t start_index{}, index_count{};
};

struct Rx2Mesh {
    std::uint32_t descriptor_dict_index{};
    std::uint64_t descriptor_offset{};
    std::vector<std::uint32_t> descriptor_words; // whole 0x00EB0023 object (0x64 + 16 * ranges bytes), raw
    std::array<float, 8> bounds{};    // +0x00 min xyz w, +0x10 max xyz w (INFERRED: AABB)
    std::uint32_t material_handle{};  // +0x24
    std::uint32_t declaration_dict{}, buffer_set_dict{}, index_buffer_dict{}, vertex_buffer_dict{}; // +0x28..+0x34
    std::uint32_t range_count{};      // +0x38
    std::uint32_t range_offset{};     // +0x44 (0x60); +0x4C = offset of the terminating 0 word
    std::vector<Rx2PrimitiveRange> ranges; // contiguous, together covering the whole index buffer (checked)
    std::uint32_t primitive_type{};   // of the first range
    std::optional<std::uint32_t> material_index; // into Rx2Arena::materials (via subreference)
    std::optional<std::uint64_t> material_import_guid; // GUID of the 0xEB0066 reference with this handle
    std::string attributor_material;  // copy of the bound material's shader name
    std::uint32_t declaration_index{}; // into Rx2Arena::declarations
    Rx2VertexBuffer vertices;
    Rx2IndexBuffer indices;
    std::uint32_t triangle_count() const; // summed over ranges
};

struct Rx2Texture {
    std::uint32_t dict_index{};
    std::uint64_t object_offset{};
    std::array<std::uint32_t, 7> resource_words{}; // D3DBaseTexture header before the fetch constant
    std::array<std::uint32_t, 6> fetch{};          // GPUTEXTURE_FETCH_CONSTANT as stored (+28)
    std::uint32_t format{};    // fetch w1 & 0x3F (GPUTEXTUREFORMAT; 0x12 DXT1 ...)
    std::uint32_t endian{};    // (fetch w1 >> 6) & 3
    std::uint32_t width{}, height{}; // from fetch w2 (2D layout)
    std::uint32_t dimension{}; // (fetch w5 >> 9) & 3 (3 = cube)
    bool tiled{};              // fetch w0 bit 31 (INFERRED)
    std::uint32_t base_dict_index{}; // fetch w1 >> 12 in files (INFERRED, checked against a 0x00010031 entry)
    std::uint64_t data_offset{};
    std::uint32_t data_size{};
    std::string name;          // reference name, e.g. "0x842baac558703b91.Texture"
    std::optional<std::uint64_t> guid; // reference GUID
};

struct Rx2Arena {
    std::string source_name;
    std::uint64_t asset_id{};
    std::uint64_t size{};
    Rx2Header header;
    std::vector<Rx2DictEntry> dictionary;
    std::vector<Rx2SubReference> subrefs;
    std::vector<Rx2Reference> references;
    std::vector<Rx2VertexDeclaration> declarations;
    std::vector<Rx2Material> materials;
    std::vector<Rx2Mesh> meshes;
    std::vector<Rx2Texture> textures;
    std::vector<std::string> warnings; // non-fatal inconsistencies (e.g. GUID cross-check failures)
};

// Parses one RX2 arena. Throws std::runtime_error("RX2: ...") on structural errors.
Rx2Arena parse_rx2(std::span<const std::uint8_t>, std::string source_name = {});

// The surfaces of the player's team in an arena (object 0x00EB0028; RegArena -> 827C9A30): {count, 16, 0, 0}, then {model, material,
// texture, challenge_team_brand record}. By material: {record, texture}.
std::map<std::uint64_t, std::array<std::uint64_t, 2>> team_brands(std::span<const std::uint8_t> data, const Rx2Arena&);

// Parses one 0x00EB0005 table located at `offset` (size `size`) in `arena`; appends to `out`.
// Exposed for tests. Throws std::runtime_error("RX2 material table: ...").
void parse_rx2_material_table(std::span<const std::uint8_t> arena, std::uint64_t offset, std::uint32_t size,
                              std::uint32_t dict_index, std::vector<Rx2Material>& out);
// Parses one 0x000200E9 record. Throws std::runtime_error("RX2 vertex declaration: ...").
Rx2VertexDeclaration parse_rx2_vertex_declaration(std::span<const std::uint8_t> arena, std::uint64_t offset,
                                                  std::uint32_t size);

// Human-readable names (cosmetic).
std::string xenos_vertex_format_name(std::uint32_t gpu_format);  // e.g. "32_32_32_FLOAT"
std::string d3d_decltype_name(std::uint32_t decltype_word);      // e.g. "FLOAT3", or hex
std::string d3d_declusage_name(std::uint8_t usage);              // e.g. "TEXCOORD"

// ---------------------------------------------------------------- district archive

struct StreamAsset {
    std::uint64_t asset_id{};
    std::uint32_t asset_type{};
    std::string cell;                 // first cell file (stem) the asset was decoded from
    std::uint64_t cell_offset{};
    std::uint32_t cpu_size{};         // SFIL CPU section size (0 for raw slots)
    std::vector<std::uint8_t> data;   // decoded payload (an RX2 for types 1/4/0x1000)
};

struct DistrictLoadStats {
    std::size_t cells{}, slots{}, unique_assets{}, duplicate_slots{}, conflicting_copies{};
    std::uint64_t decoded_bytes{};
};

// ---- stream cell index (read from slot headers only; world streaming, research/WORLD_STREAMING_TEXTURES.md)

// Where one copy of an asset sits: cell (index into StreamSlotIndex::cells) and its slot header.
struct StreamSlotRef {
    std::uint32_t cell{};
    SfilEntry slot;          // offset within the cell file
    std::uint32_t asset_type{}, total_size{};
};
struct StreamCellSlots {
    std::string stem;                   // "cTex_-500_-1400_high"
    const BigEntry* entry = nullptr;    // its archive entry (owned by the WorldArchive)
    std::vector<std::uint64_t> assets;  // every slot's asset id, file order
};
struct StreamSlotIndex {
    std::string stream;                 // "Pres" | "Sim" | "Tex"
    std::vector<StreamCellSlots> cells; // sorted by stem
    std::unordered_map<std::uint64_t, StreamSlotRef> first; // asset id -> first copy (cell order)
    std::size_t slots{};
};

// .xss ('CSPA' v3) joined with .xsm ('CMAP' v3): one record per streamed collection (RECOVERED layouts, the 2026-11-10 notes
// world-streaming-tu3.md: xss entries 80 B {id u64, flag u8, cell AABB min / max, content AABB min / max} after a 24-byte header;
// xsm entries 104 B {id u64, parent u64, 128, size u32, asset count u32, name[64]} after a 32-byte header).
struct StreamCollection {
    std::uint64_t id{};
    std::string name;            // from the .xsm; "" when the .xsm has no entry
    std::uint8_t flag{};         // nonzero entries are skipped by cStreamFile::Update 8247CE58
    std::array<float, 3> cell_min{}, cell_max{}, content_min{}, content_max{};
    std::uint32_t memory_size{}, asset_count{}; // .xsm
};
std::vector<StreamCollection> parse_stream_collections(std::span<const std::uint8_t> xss, std::span<const std::uint8_t> xsm);

// One world's stream directory inside an arbitrary EB BIG archive. Needed for the DLC packages
// (play_00000000.big, creator_00000000.big, ...): besides the world stream they hold mission streams
// with the same bare cell names (data/content/missions/<id>/cSim_Global.xsf ...), and the San Van
// Party / Skate.Create archives hold two worlds whose cell names collide (RECOVERED by listing them).
struct WorldStreamLocation {
    std::filesystem::path archive; // any EB BIG v3 file
    // "data/content/world/stream/DIST_AGPark" ('\\' accepted, case-insensitive), or only the stream
    // name ("DIST_AGPark", "Dist_Zen", "DLC_DW_MegaCompund"), which means data/content/world/stream/<name>.
    std::string directory;
};

class WorldArchive {
public:
    // `data_dir` is the folder containing content/ (and big/); `district` is "University" or
    // "DIST_University". Opens <data_dir>/content/worldDIST_<Name>.big (index only). Legacy mode:
    // every cell in the archive belongs to the world and entries are found by bare file name, which
    // holds for the base game's single-world worldDIST_*.big archives.
    WorldArchive(const std::filesystem::path& data_dir, std::string_view district);
    // Scoped mode: only the .xsf cells directly inside `location.directory` belong to the world, and
    // cells and the <stream dir name>_<stream>.xst tables are found by full archive path. district()
    // is the directory name as stored in the archive. Throws if the archive has no such directory.
    explicit WorldArchive(const WorldStreamLocation& location);
    ~WorldArchive();
    WorldArchive(const WorldArchive&) = delete;
    WorldArchive& operator=(const WorldArchive&) = delete;

    const std::string& district() const { return district_; } // "DIST_University"
    const std::filesystem::path& big_path() const;
    // Archive directory of the world stream in scoped mode ("data/content/world/stream/DIST_AGPark"); "" in legacy mode.
    const std::string& stream_directory() const { return stream_dir_; }
    // Cell file stems of a stream ("Pres", "Sim", "Tex"), sorted, e.g. "cPres_-350_-1050_high".
    std::vector<std::string> cells(std::string_view stream) const;
    // The stream's ATOC (<district>_<stream>.xst); empty table if the archive has none. Cached.
    const AtocTable& table(std::string_view stream);
    // Decodes every slot of one cell (`cell` is a stem from cells()).
    std::vector<StreamAsset> load_cell(std::string_view cell);
    // District-wide: visits every unique asset of a stream once (first copy; later copies whose
    // stored bytes hash identically are skipped, differing copies are decoded, compared and
    // counted as conflicts). `type_filter` 0 = all types. `conflict_stats` false: later copies are skipped without hashing or
    // decoding them (the same visits; duplicate_slots still counted, conflicting_copies 0) for callers that drop the stats.
    // Cells are read and decompressed ahead on workers; visits stay in cell order on the calling thread.
    DistrictLoadStats for_each_asset(std::string_view stream, std::uint32_t type_filter,
                                     const std::function<void(const StreamAsset&)>& visit, bool conflict_stats = true);

    // ---- world streaming (read only what is needed; thread-safe after table(stream) was called once)
    // Every cell's slot list from the slot headers alone (range reads; the payloads are not read).
    StreamSlotIndex index_slots(std::string_view stream);
    // One asset copy, decoded (RefPack sections as decode_sfil_asset). `cpu_only` reads and returns only the CPU section of a
    // sectioned slot (the RX2 header, dictionary and names: enough for parse_rx2's texture names), or the whole raw slot.
    std::vector<std::uint8_t> read_asset(const StreamSlotIndex&, const StreamSlotRef&, bool cpu_only = false,
                                         std::uint32_t* cpu_size = nullptr) const;
    // Points every cell of an index read back from a cache at its archive entry (read_asset then skips the name lookup).
    void bind_entries(StreamSlotIndex&) const;
    // A whole cell file (SFIL) of the index.
    std::vector<std::uint8_t> read_cell(const StreamSlotIndex&, std::uint32_t cell) const;
    // A whole cell file by stem ("cPres_-350_-1050_high"), as stored (the SFIL bytes).
    std::vector<std::uint8_t> read_cell_file(std::string_view cell) const;
    // A file of the stream directory by name ("DIST_University_Tex.xss"); empty when absent.
    std::vector<std::uint8_t> read_stream_file(std::string_view file_name) const;

private:
    std::string district_;
    std::string stream_dir_; // "" = legacy mode
    std::unique_ptr<BigArchive> big_;
    // Lookup key of a stream-directory file: the full archive path in scoped mode, else the bare name.
    std::string entry_key(std::string_view file_name) const;
    std::map<std::string, AtocTable, std::less<>> tables_;
    std::map<std::string, std::unordered_map<std::uint64_t, std::size_t>, std::less<>> table_index_;
    const std::unordered_map<std::uint64_t, std::size_t>& index_for(std::string_view stream);
};

} // namespace skate3::assets
