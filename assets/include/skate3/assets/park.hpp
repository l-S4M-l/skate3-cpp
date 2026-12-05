// SPDX-License-Identifier: GPL-3.0-only
#pragma once
// ==== skate.Park ==== The park the editor builds and Save Park writes: terrain pieces (the static recipe), dynamic objects (DMOs,
// the dynamic recipe), the start matrix, the teleporters and the custom-graphic fields, as TU3 keeps them in its terrain manager
// (0x828662B8 / 0x82866838), DMO manager (0x82884600 / 0x82884F18) and park backend P (0x825121E8 capture, 0x82514318 apply).
// Evidence: research/PARK_EDITOR.md, research/PARK_TEMPLATES.md, research/SAVE_PHOTOS_REPLAYS_PARKS.md 3.4.
#include "skate3/assets/content_save.hpp"
#include "skate3/assets/object_dropper.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace skate3::assets {

// A piece's transform as TU3 stores it in memory: three axis rows and the position (RenderWare row vectors: a local point v goes
// to v.x row0 + v.y row1 + v.z row2 + row3).
using ParkRows = std::array<std::array<float, 3>, 4>;
ParkRows park_rows(std::array<float, 3> position, std::array<float, 4> quaternion); // block reader sub_82868318 (828684D0..)
std::array<float, 4> park_quaternion(const ParkRows&);                              // block writer sub_82867F48 (trace / diagonal)
ParkRows park_rows_yaw(std::array<float, 3> position, float yaw);                  // yaw about +Y (row0 = (cos, 0, -sin))

struct ParkPiece {                 // terrain manager piece (288-byte record, ctor sub_82865108)
    std::uint64_t id = 0;          // the static recipe <mod id> (saved id; arena_from_saved gives the model)
    ParkRows rows{};
    std::array<float, 3> tint{1.f, 1.f, 1.f}; // block A r, g, b (TU3 keeps a 4th lane = 1)
    std::uint32_t serial = 0;      // the port's item handle (pieces and objects share one counter: HOST, not TU3's piece+0x94)
    std::uint32_t key = 0;         // piece+0x94: TU3's terrain serial (qword_82FFED18), the terrain hash key (park_terrain_hash_order)
    std::uint32_t view = 0;        // SkateParkView list slot: 0 = re-added by the last Clear (828671C0), n = the n-th Add since
};

// ==== skate.Park piece order ==== (research/park_editor/collision_bake.md 2.4, RECOVERED)
// TU3's terrain manager keeps its pieces in an eastl::fixed_hash_map<u32 serial, Piece*> at TM+0x18 (ctor 0x82869D10: 750 pool
// nodes, bucket hint 751 -> GetPrevBucketCountOnly = 709 buckets from the prime table 0x82125650; max load factor 10000.0, so it
// never rehashes). Key = piece+0x94, hash = the key itself, bucket = key % 709, a new node goes to the FRONT of its bucket
// (0x8286B5B0). Every walk (828671C0 collision rebuild, 82867F48 block A writer, 82867B80 model list) visits buckets 0..708, each
// from its head: key % 709 ascending, the newest (largest) key first inside a bucket. Returns indices into `pieces`.
inline constexpr std::uint32_t kParkTerrainBuckets = 709;
std::vector<std::size_t> park_terrain_hash_order(std::span<const ParkPiece> pieces);
struct ParkObject {                // DMO (block B record)
    std::uint64_t id = 0;          // the dynamic recipe <mod id>
    ParkRows rows{};               // where it is now (follows its physics body)
    std::uint32_t enabled = 1;
    std::uint32_t serial = 0;
    // Where it was loaded or last committed by the editor: its DMO locator's mTransform / initial stream transform, which the park
    // chunk takes from the park record or the commit (82883C98 / 82884398; physics never moves it) and Reset All Props puts it back to
    // (ResetAllLocators 82C51140; side-session notes ce-object-dropper-ida-b.md). Not saved: Save Park writes `rows`.
    ParkRows placed{};
};

// The park data block in every shipped version (2, 3, 7, 10, 11, 12; research/PARK_TEMPLATES.md 3). A saved park is version 12.
SavedPark parse_park_block(std::span<const std::uint8_t> block);

class ParkState {
public:
    std::uint64_t template_id = ~0ull;                 // P+16: the shell world's id (world attribute 0x3F13540A)
    std::vector<ParkPiece> pieces;
    std::vector<ParkObject> objects;
    std::array<float, 16> start_matrix{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; // workspace[24..27] "skatepark_spawnpoint"
    std::uint32_t world_unlock = 0;                    // P+140
    std::uint32_t graphic_source = 0;                  // P+2780 .. +3048 (custom graphic), kept verbatim
    std::array<std::uint8_t, 256> graphic_name{};
    std::uint64_t graphic_id = ~0ull;
    std::uint32_t graphic_state = 2;
    std::vector<std::uint8_t> teleporters;             // block E (524 bytes) as loaded; empty = four unset teleporters
    SavedParkInfo record;                              // P+592: the CURRENT park's DDATA record (name, ids, template id)
    bool dirty = false;                                // P+661

    // The pieces of a park block (a world's .park template or a saved park's .B body); serials restart at 1. TU3 (828A2580 state 6):
    // 82867790 AddPieces the valid block A records in file order with the terrain serial counter at 1 (828672C8 resets it when a
    // skate.Park world unloads; 1 in the image), then 82865FA0 rebuilds the view: keys 1..N, every view slot 0.
    static ParkState from_saved(const SavedPark&);
    // Capture (sub_825121E8) + the unlock / DLC recompute (sub_82514DC8) against the recipes: the unlock set is the FNV-1/32 of the
    // used pieces' cap.Unlock tags, the DLC list their cap.DlcID codes. Pieces in TU3's terrain hash order (82867F48 walks the hash);
    // objects keep their list order (82884890 walks the DMO manager's tree: its key order is not ported, HOST).
    SavedPark to_saved(std::span<const DropperCatalogItem> recipes) const;

    std::uint32_t add_piece(std::uint64_t id, const ParkRows&, std::array<float, 3> tint);   // AddPiece 0x828662B8 (committed): next key, Added to the view
    std::uint32_t add_object(std::uint64_t id, const ParkRows&);                              // DMO create 0x82883828
    bool remove(std::uint32_t serial);                                                        // 0x82866838 (a piece: view rebuilt) / 0x828839A0
    ParkPiece* piece(std::uint32_t serial);
    ParkObject* object(std::uint32_t serial);

    // SkateParkView's piece list, the collision bake's input order (0x827765C0 hands the meshes to 0x828728B8 in list order; the
    // edge matcher 0x82875B20 scans triangles in that order): the pieces re-added by the last Clear in hash order, then the pieces
    // Added since, in Add order. Indices into `pieces`.
    std::vector<std::size_t> view_order() const;
    void rebuild_view();                  // 828671C0: Clear + re-Add every committed piece in hash order (after a removal, editor entry / exit, load)
    std::uint32_t take_terrain_key();     // a ghost AddPiece (held copy, catalogue preview, clone: ghost 1) takes a serial and adds nothing
    bool recommit(std::uint32_t serial);  // a held piece placed (0x8287BE50: AddPiece with the next serial, Added to the view)
private:
    std::uint32_t next_serial_ = 1;
    std::uint32_t next_key_ = 1;          // qword_82FFED18 (u64; piece+0x94 keeps its low word)
    std::uint32_t view_adds_ = 0;         // Adds since the last Clear
    std::uint32_t next_view();
};

} // namespace skate3::assets
