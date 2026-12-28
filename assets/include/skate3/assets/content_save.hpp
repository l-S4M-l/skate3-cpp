// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== saves ==== Photos, replays and skate.Parks: the content saves that sit next to SKATER.P, read only
// (research/SAVE_PHOTOS_REPLAYS_PARKS.md has every layout, with TU3 addresses and sample values).
//
// One container per type (Xbox: an STFS package PHOTO_SKATER / CFOTO_SKATER / REPLY_SKATER / SPARK_SKATER, every file inside
// MC02-wrapped like SKATER.P; PS3: a folder BLUS30464-<NAME> with the bare payloads; the port reads a plain folder of either):
//   INDEX     [CRC][u32 id x 112] the item ids, ascending, zero padded (CFOTO: [CRC][0xABCD0002][ids])
//   DDATA     [CRC] + the fixed-size metadata records, one per id in INDEX order (the rest is heap garbage)
//   <id>.H    [CRC][0][16][2][0][JPEG 160 x 90 ...][JPEG size as the last word]  (id in upper-case hex)
//   <id>.B    [CRC][body]: the park / replay / photo itself
//   RMCDEL    32 bytes, u32 at +0 = deleted .H/.B pairs whose STFS space the next save reuses (never read on load: ignored)
// Every payload's first word is ea_memcard_payload_crc(payload) (a replay body: + 5000).
// What the port does with them is in save_hooks.hpp (apply_content_saves): nothing yet; parks / photos / replays stay in the
// port's own formats until those systems read these.
#include "skate3/assets/stfs_package.hpp"
#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace skate3::assets {

enum class ContentKind : std::uint8_t { photo = 1, career_photo = 2, replay = 3, park = 4 }; // eBeMemcardSave
std::string_view content_container_name(ContentKind); // "PHOTO_SKATER", "CFOTO_SKATER", "REPLY_SKATER", "SPARK_SKATER"
std::optional<ContentKind> content_kind_of(std::string_view name); // a container / folder name that contains one of those
inline std::size_t content_max_items(ContentKind k) { return k == ContentKind::replay ? 60 : 100; } // AssignNextSaveIndexName
// A file as the game reads it: the payload (CRC word + data), an Xbox MC02 wrapper checked and removed. Throws on a bad wrapper.
std::vector<std::uint8_t> content_payload(std::vector<std::uint8_t> file);
bool content_crc_ok(std::span<const std::uint8_t> payload, std::uint32_t extra = 0); // IsCrcPass 0x82BF8330

class ContentContainer {
public:
    // A folder (PS3 save folder or a port folder of the files) or an Xbox STFS package file. Throws when INDEX is unreadable.
    static ContentContainer open(const std::filesystem::path&, ContentKind);
    ContentKind kind = ContentKind::park;
    bool xbox = false;                        // read from MC02-wrapped files (Xbox); a PS3 folder has bare payloads
    std::vector<std::uint32_t> ids;           // INDEX, in file order
    std::vector<std::uint8_t> ddata;          // the DDATA payload (empty for a type saved without one)
    std::size_t record_size() const;          // DDATA record stride: park 224, replay 24, photo 32, career photo 288 (PS3 320)
    std::span<const std::uint8_t> record(std::size_t index) const; // the index-th DDATA record (empty when out of range)
    std::vector<std::uint8_t> read(std::uint32_t id, char letter) const; // 'H' / 'B' payload of an item ({} when missing)
private:
    std::filesystem::path path_;
    std::optional<StfsPackage> package_;
    std::vector<std::uint8_t> file(const std::string& name) const;
};
// The 160 x 90 JPEG of an item's .H payload ({} when the size word is out of range).
std::vector<std::uint8_t> content_thumbnail(std::span<const std::uint8_t> header_payload);

// ---- skate.Parks (SPARK) ----
struct SavedParkInfo {                         // DDATA record, 224 bytes (populate 0x825208D0, load 0x825207D0)
    std::uint64_t online_id = ~0ull, owner_id = 0, source_online_id = ~0ull, editor_id = 0;
    std::uint64_t block_hash = 0;              // FNV-1/64 of the park data block (park_block_hash)
    std::uint32_t file_id = ~0u;
    std::uint64_t template_id = ~0ull;         // the park template / world it was built on
    bool downloaded = false, needs_dlc = false; // community park; uses Skate Create DLC pieces ("CCF0007")
    std::string name, author, tags;            // 16-byte name, 16-byte author gamertag, "#Funny, Other"
};
SavedParkInfo read_saved_park_info(std::span<const std::uint8_t> record224);
struct SavedPark {                             // .B body (builder 0x82520058; block writer sub_825129D0, reader sub_82514318)
    struct Piece { std::array<float, 3> position{}; std::array<float, 4> rotation{}; std::uint64_t asset = 0; std::array<float, 3> tint{}; };
    struct Object { std::array<float, 3> position{}; std::array<float, 4> rotation{}; std::uint64_t asset = 0; std::uint32_t enabled = 1; };
    bool legacy = false;                       // no 0xABCD0001 magic: the whole body is the block, no screenshot
    std::vector<std::uint8_t> block;           // the park data block as saved (its FNV-1/64 is SavedParkInfo::block_hash)
    std::uint32_t version = 0;                 // 12
    std::uint64_t template_id = ~0ull;
    std::vector<Piece> terrain;                // block A "Skate.Park Terrain Save Data": 48-byte pieces (asset: saved id, arena_from_saved)
    std::vector<Object> objects;               // block B: dynamic objects (DMOs), 40 bytes each
    std::vector<std::uint64_t> terrain_models, object_models; // blocks C, D
    std::array<float, 16> start_matrix{};      // Simulation workspace [24..27] (I: where the editor / skater starts)
    std::vector<std::uint32_t> unlock_hashes;  // FNV-1/32 of the skatepark_unlock_* tags the pieces need
    std::uint32_t world_unlock = 0;            // park + 140 (version >= 7; the world collection's Unlock word)
    std::vector<std::string> dlc_codes;        // "CCF0007"
    // The custom-graphic fields (research/PARK_TEMPLATES.md 3: park + 160 / + 164 / + 424 / + 432), kept verbatim.
    std::uint32_t graphic_source = 0;
    std::array<std::uint8_t, 256> graphic_name{};
    std::uint64_t graphic_id = ~0ull;
    std::uint32_t graphic_state = 2;
    std::vector<std::uint8_t> teleporters;     // block E, 524 bytes (u32 4, then 4 teleporters of 98 bytes, 128 unused bytes)
    std::vector<std::uint8_t> screenshot;      // 1152 x 640 JPEG
};
SavedPark parse_saved_park(std::span<const std::uint8_t> body_payload); // throws when the block does not parse to its length
std::uint64_t park_block_hash(std::span<const std::uint8_t> block);     // sub_82514D58: FNV-1/64 (multiply, then xor)
std::uint32_t park_unlock_hash(std::string_view tag);                    // FNV-1/32 (multiply, then xor) of a cap.Unlock tag

// ---- writing (the port saves parks in the same container; SaveMultiFileTask::SaveFile 0x82EBE348) ----
// The park data block as the writer sub_825129D0 lays it out (always version 12): sub-block sizes as allocated (64 n + 8,
// 48 n + 8, 8 n + 4, 8 n + 4; the unused tail is zero here, heap bytes in TU3), the template id, blocks A..D, the start matrix,
// unlocks, world unlock, DLC codes, the graphic fields and block E (524 bytes). Blocks C / D are rebuilt from the pieces.
std::vector<std::uint8_t> build_park_block(const SavedPark&);
// The .B payload (body builder 0x82520058): CRC word, 0xABCD0001, u32 n1, the block, u32 n2, the screenshot JPEG, zero padded to
// 0x40004 bytes. Throws when 12 + n1 + n2 exceeds 0x40000 (the ByteStream overflow TU3 reports as a failed save).
std::vector<std::uint8_t> build_park_body(const SavedPark&);
std::vector<std::uint8_t> build_content_header(std::span<const std::uint8_t> thumbnail_jpeg); // .H: 15384 bytes (JPEG <= 15360)
std::vector<std::uint8_t> build_saved_park_info(const SavedParkInfo&);                         // one 224-byte DDATA record
// A career photo (8251F000 / 82527708): the .B payload = the JPEG (under 153,600 bytes), then the picture the city's walls show
// (pack_saved_dxt1 of 512 x 256 texels, 6 levels), zero padded to 260,124 bytes; the DDATA record = the item's id (the rest: not read).
std::vector<std::uint8_t> build_career_photo_body(std::span<const std::uint8_t> jpeg, std::span<const std::uint8_t> dxt);
std::vector<std::uint8_t> build_career_photo_info(std::uint32_t id);
// Seals a payload's CRC word (ea_memcard_payload_crc) and, for Xbox files, adds the 0x1C-byte MC02 wrapper.
std::vector<std::uint8_t> content_file(std::vector<std::uint8_t> payload, bool xbox = true);

// A content container folder the port writes (the same files as the Xbox STFS package, MC02-wrapped): INDEX (452 bytes, CFOTO 456),
// DDATA (30724 bytes: the records of the ids in INDEX order, then zero), <id>.H, <id>.B.
class ContentFolder {
public:
    static ContentFolder open_or_create(const std::filesystem::path& folder, ContentKind); // empty when the folder has no INDEX
    const std::filesystem::path& path() const { return path_; }
    ContentKind kind() const { return kind_; }
    const std::vector<std::uint32_t>& ids() const { return ids_; }
    std::span<const std::uint8_t> record(std::uint32_t id) const;           // its DDATA record ({} when the id is unknown)
    std::vector<std::uint8_t> read(std::uint32_t id, char letter) const;    // a payload ({} when missing)
    std::uint32_t next_id() const;                                          // last id + 1 (1 when empty); 0 when full (100 / 60)
    // Adds or replaces item `id`: writes <id>.H and <id>.B, then INDEX and DDATA ("IDHB", as a save does).
    void put(std::uint32_t id, std::span<const std::uint8_t> record, std::span<const std::uint8_t> header_payload,
             std::span<const std::uint8_t> body_payload);
    void remove(std::uint32_t id);                                          // RequestDelete: drops <id>.H / .B, rewrites INDEX, DDATA
private:
    std::filesystem::path path_;
    ContentKind kind_ = ContentKind::park;
    std::vector<std::uint32_t> ids_;
    std::vector<std::vector<std::uint8_t>> records_;
    void write_index_and_ddata() const;
    std::size_t record_size() const;
};
// Terrain piece ids are the repo's park-catalogue arena ids (private/menu/park_catalog.txt) with bit 0x4'0000'0000 cleared.
inline std::uint64_t arena_from_saved(std::uint64_t id) { return (id >> 32) == 0x2C701703u ? id | 0x400000000ull : id; }
inline std::uint64_t saved_from_arena(std::uint64_t id) { return (id >> 32) == 0x2C701707u ? id & ~0x400000000ull : id; }

// ---- replays (REPLY) ----
struct ReplayInfo { std::uint32_t file_id = 0, length_seconds = 0; std::uint64_t location = ~0ull; }; // DDATA record, 24 bytes
ReplayInfo read_replay_info(std::span<const std::uint8_t> record24);
struct ReplayHeader {                          // the .B preamble (SerializeReplayDataToDataBuffer 0x8251B290), packed big-endian
    std::vector<std::uint8_t> park_block;      // the park the replay was filmed in (empty: not in a skate.Park)
    std::array<float, 3> position{};
    std::uint64_t world_hint = 0, world_id = 0; // world id: + 1,000,000 for RPLY2, + 99,999 for RPLY1
    float trim_start = 0.f, trim_end = 1.f;
    std::vector<std::uint8_t> hull_states, recipes; // the challenge hull restore buffer; the skaters' character recipes
    std::string version;                       // "RPLY2" (made with Skate Create DLC) / "RPLY1"
    std::size_t stream_at = 0;                 // payload offset of the DataMan frame stream (TU3's tracker dump; NF records)
};
ReplayHeader parse_replay_header(std::span<const std::uint8_t> body_payload); // throws when the preamble does not parse

// ---- photos (PHOTO / CFOTO) ----
struct PhotoBody { std::vector<std::uint8_t> jpeg, dxt_header, dxt; }; // CFOTO adds a 16-byte texture header + DXT1 512 x 256 mips
PhotoBody parse_photo_body(ContentKind, std::span<const std::uint8_t> body_payload);

} // namespace skate3::assets
