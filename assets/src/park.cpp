// SPDX-License-Identifier: GPL-3.0-only
// ==== skate.Park ==== the park state (skate3/assets/park.hpp).
#include "skate3/assets/park.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <set>
#include <stdexcept>

namespace skate3::assets {
namespace {
struct In { // Sk8::ByteStream reader: packed big-endian
    std::span<const std::uint8_t> b;
    std::size_t at = 0;
    void need(std::size_t n) const { if (n > b.size() - at) throw std::runtime_error("park block: read past the end"); }
    std::uint32_t u32() { need(4); const std::uint32_t v = std::uint32_t(b[at]) << 24 | std::uint32_t(b[at + 1]) << 16 | std::uint32_t(b[at + 2]) << 8 | b[at + 3]; at += 4; return v; }
    std::uint64_t u64() { const std::uint64_t hi = u32(); return hi << 32 | u32(); }
    float f32() { return std::bit_cast<float>(u32()); }
    std::vector<std::uint8_t> take(std::size_t n) { need(n); std::vector<std::uint8_t> v(b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + n)); at += n; return v; }
};
} // namespace

ParkRows park_rows(std::array<float, 3> p, std::array<float, 4> q) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    return {{{1.f - 2.f * (y * y + z * z), 2.f * (x * y + w * z), 2.f * (x * z - w * y)},
             {2.f * (x * y - w * z), 1.f - 2.f * (x * x + z * z), 2.f * (y * z + w * x)},
             {2.f * (x * z + w * y), 2.f * (y * z - w * x), 1.f - 2.f * (x * x + y * y)},
             {p[0], p[1], p[2]}}};
}
ParkRows park_rows_yaw(std::array<float, 3> p, float yaw) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {{{c, 0.f, -s}, {0.f, 1.f, 0.f}, {s, 0.f, c}, {p[0], p[1], p[2]}}};
}
std::array<float, 4> park_quaternion(const ParkRows& m) {
    // The inverse of park_rows (rows = the transpose of the column-vector matrix): sub_82867F48 selects by the trace, then the
    // largest diagonal (RECOVERED branch structure; TU3 evaluates 1/sqrt with vrsqrtefp + two Newton steps, here exactly: INFERRED
    // last-bit differences).
    const float m00 = m[0][0], m11 = m[1][1], m22 = m[2][2];
    const float trace = m00 + m11 + m22;
    std::array<float, 4> q{};
    if (trace > 0.f) {
        const float s = 0.5f / std::sqrt(trace + 1.f);
        q = {(m[1][2] - m[2][1]) * s, (m[2][0] - m[0][2]) * s, (m[0][1] - m[1][0]) * s, 0.25f / s};
    } else if (m00 > m11 && m00 > m22) {
        const float s = 2.f * std::sqrt(1.f + m00 - m11 - m22);
        q = {0.25f * s, (m[0][1] + m[1][0]) / s, (m[2][0] + m[0][2]) / s, (m[1][2] - m[2][1]) / s};
    } else if (m11 > m22) {
        const float s = 2.f * std::sqrt(1.f + m11 - m00 - m22);
        q = {(m[0][1] + m[1][0]) / s, 0.25f * s, (m[1][2] + m[2][1]) / s, (m[2][0] - m[0][2]) / s};
    } else {
        const float s = 2.f * std::sqrt(1.f + m22 - m00 - m11);
        q = {(m[2][0] + m[0][2]) / s, (m[1][2] + m[2][1]) / s, 0.25f * s, (m[0][1] - m[1][0]) / s};
    }
    return q;
}

SavedPark parse_park_block(std::span<const std::uint8_t> block) { // sub_82512C00 (version gates: PARK_TEMPLATES.md 3)
    SavedPark park;
    park.block.assign(block.begin(), block.end());
    In s{block};
    park.version = s.u32();
    const std::size_t size_a = s.u32(), size_b = s.u32(), size_c = s.u32(), size_d = s.u32();
    park.template_id = s.u64();
    const auto end_of = [&](std::size_t size) { s.need(size); return s.at + size; };
    // A record count the rest of the block cannot hold is refused before the resize (a corrupt count would allocate gigabytes).
    const auto records = [&](std::size_t bytes) {
        const std::size_t n = s.u32();
        if (n > (block.size() - std::min(block.size(), s.at)) / bytes) throw std::runtime_error("park block: record count past the block");
        return n;
    };
    std::size_t end = end_of(size_a);
    const auto tag_a = s.u32();      // <= 2 (dword_82FFED20); tag 1 records carry no tint (kWhite)
    if (tag_a <= 2) {
        park.terrain.resize(records(tag_a >= 2 ? 48 : 36));
        for (auto& t : park.terrain) {
            for (auto& v : t.position) v = s.f32();
            for (auto& v : t.rotation) v = s.f32();
            t.asset = s.u64();
            if (tag_a >= 2) for (auto& v : t.tint) v = s.f32();
            else t.tint = {1.f, 1.f, 1.f};
        }
    }
    if (s.at > end) throw std::runtime_error("park block: terrain overruns its block");
    s.at = end;
    end = end_of(size_b);
    if (s.u32() == 1) { // dword_82FDFE84
        park.objects.resize(records(40));
        for (auto& o : park.objects) {
            for (auto& v : o.position) v = s.f32();
            for (auto& v : o.rotation) v = s.f32();
            o.asset = s.u64();
            o.enabled = s.u32();
        }
    }
    if (s.at > end) throw std::runtime_error("park block: objects overrun their block");
    s.at = end;
    for (auto* models : {&park.terrain_models, &park.object_models}) {
        end = end_of(models == &park.terrain_models ? size_c : size_d);
        models->resize(records(8));
        for (auto& m : *models) m = s.u64();
        if (s.at > end) throw std::runtime_error("park block: model list overruns its block");
        s.at = end;
    }
    const auto v = park.version;
    if (v >= 2) for (auto& x : park.start_matrix) x = s.f32();
    if (v >= 5) { park.unlock_hashes.resize(records(4)); for (auto& h : park.unlock_hashes) h = s.u32(); }
    if (v >= 7) park.world_unlock = s.u32();
    if (v >= 5) {
        park.dlc_codes.resize(records(4)); // each code: a u32 length, then its characters
        for (auto& code : park.dlc_codes) { const auto chars = s.take(s.u32()); code.assign(chars.begin(), chars.end()); }
    }
    if (v >= 6) { park.graphic_source = s.u32(); const auto name = s.take(256); std::copy(name.begin(), name.end(), park.graphic_name.begin()); }
    if (v >= 12) park.graphic_id = s.u64();
    else if (v >= 9) { s.u32(); park.graphic_id = ~0ull; } // v9..11: a u32 the reader drops (-1)
    if (v >= 11) park.graphic_state = s.u32();
    if (v >= 8) park.teleporters = s.take(s.u32());
    // v2 / v3 files end with further matrices the reader never consumes (PARK_TEMPLATES.md 3).
    return park;
}

std::vector<std::size_t> park_terrain_hash_order(std::span<const ParkPiece> pieces) {
    // The fixed_hash_map walk (begin 0x826C20B0 + the bucket loop in 828671C0 / 82867F48 / 82867B80): buckets ascending, each chain
    // from its head; 0x8286B5B0 links a new node in front, and serials only grow between counter resets (828672C8 empties the map
    // first), so the head of a bucket is its largest key. Equal keys (none in TU3) keep their list order.
    std::vector<std::size_t> order(pieces.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        const auto ka = pieces[a].key, kb = pieces[b].key;
        const auto ba = ka % kParkTerrainBuckets, bb = kb % kParkTerrainBuckets;
        return ba != bb ? ba < bb : ka > kb;
    });
    return order;
}

ParkState ParkState::from_saved(const SavedPark& p) {
    ParkState st;
    st.template_id = p.template_id;
    for (const auto& t : p.terrain) {
        if (static_cast<std::uint32_t>(t.asset) == 0) continue; // kInvalidAssetID's low word (a ghost written by the editor)
        // 82868318 -> 82867790: AddPiece in record order, key = the counter (from 1); 82865FA0 then rebuilds the view (slot 0).
        // TU3's AddPiece takes no serial for an id without a recipe row or a loaded model (0x828662B8 steps 1 / 3); the port keeps such
        // a piece and its key (it neither draws nor fuses it: INFERRED, every retail record resolves).
        st.pieces.push_back({t.asset, park_rows(t.position, t.rotation), t.tint, st.next_serial_++, st.next_key_++, 0});
    }
    for (const auto& o : p.objects) {
        if (static_cast<std::uint32_t>(o.asset) == 0) continue;
        { const auto rows = park_rows(o.position, o.rotation); st.objects.push_back({o.asset, rows, o.enabled, st.next_serial_++, rows}); }
    }
    st.start_matrix = p.start_matrix;
    st.world_unlock = p.world_unlock;
    st.graphic_source = p.graphic_source;
    st.graphic_name = p.graphic_name;
    st.graphic_id = p.graphic_id;
    st.graphic_state = p.graphic_state;
    st.teleporters = p.teleporters;
    return st;
}

SavedPark ParkState::to_saved(std::span<const DropperCatalogItem> recipes) const {
    SavedPark p;
    p.version = 12;
    p.template_id = template_id;
    const auto recipe = [&](std::uint64_t id) -> const DropperCatalogItem* {
        for (const auto& r : recipes) if (r.id == id) return &r;
        return nullptr;
    };
    std::set<std::uint32_t> unlocks; // P+144: an ordered tree (INFERRED ascending order on save)
    std::vector<std::string> dlc;    // P+176
    const auto note = [&](std::uint64_t id) {
        if (const auto* r = recipe(id)) {
            if (!r->unlock.empty()) unlocks.insert(park_unlock_hash(r->unlock));
            if (!r->dlc_id.empty() && std::find(dlc.begin(), dlc.end(), r->dlc_id) == dlc.end()) dlc.push_back(r->dlc_id);
        }
    };
    for (const auto i : park_terrain_hash_order(pieces)) { // 82867F48: the terrain hash walk
        const auto& t = pieces[i];
        SavedPark::Piece out;
        out.position = t.rows[3];
        out.rotation = park_quaternion(t.rows);
        out.asset = t.id;
        out.tint = t.tint;
        p.terrain.push_back(out);
        note(t.id);
    }
    for (const auto& o : objects) {
        SavedPark::Object out;
        out.position = o.rows[3];
        out.rotation = park_quaternion(o.rows);
        out.asset = o.id;
        out.enabled = o.enabled;
        p.objects.push_back(out);
        note(o.id);
    }
    p.start_matrix = start_matrix;
    p.unlock_hashes.assign(unlocks.begin(), unlocks.end());
    p.world_unlock = world_unlock;
    p.dlc_codes = dlc;
    p.graphic_source = graphic_source;
    p.graphic_name = graphic_name;
    p.graphic_id = graphic_id;
    p.graphic_state = graphic_state;
    p.teleporters = teleporters;
    return p;
}

std::uint32_t ParkState::add_piece(std::uint64_t id, const ParkRows& rows, std::array<float, 3> tint) {
    const auto view = next_view();
    pieces.push_back({id, rows, tint, next_serial_, next_key_++, view}); // 0x828662B8: serial, then view vt[1] Add (ghost 0)
    return next_serial_++;
}
std::uint32_t ParkState::next_view() { // after the last Add (also when an editor snapshot restored older slots)
    for (const auto& p : pieces) view_adds_ = std::max(view_adds_, p.view);
    return ++view_adds_;
}
std::uint32_t ParkState::take_terrain_key() { return next_key_++; }
bool ParkState::recommit(std::uint32_t serial) {
    // 0x8287BE50: AddPiece(id, the held matrix, the held tint, 0) -> a new serial, appended to the view; the ghost's removal after it
    // does not rebuild (0x82866838 rebuilds only for a committed piece). The port moves its own record instead of re-creating it.
    auto* p = piece(serial);
    if (!p) return false;
    p->key = next_key_++;
    p->view = next_view();
    return true;
}
void ParkState::rebuild_view() {
    view_adds_ = 0;
    for (auto& p : pieces) p.view = 0;
}
std::vector<std::size_t> ParkState::view_order() const {
    auto order = park_terrain_hash_order(pieces);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return pieces[a].view < pieces[b].view; });
    return order;
}
std::uint32_t ParkState::add_object(std::uint64_t id, const ParkRows& rows) {
    objects.push_back({id, rows, 1, next_serial_, rows});
    return next_serial_++;
}
bool ParkState::remove(std::uint32_t serial) {
    const auto n = pieces.size() + objects.size();
    if (std::erase_if(pieces, [&](const ParkPiece& p) { return p.serial == serial; })) rebuild_view(); // 0x82866838 -> 828671C0
    std::erase_if(objects, [&](const ParkObject& o) { return o.serial == serial; });
    return pieces.size() + objects.size() != n;
}
ParkPiece* ParkState::piece(std::uint32_t serial) {
    for (auto& p : pieces) if (p.serial == serial) return &p;
    return nullptr;
}
ParkObject* ParkState::object(std::uint32_t serial) {
    for (auto& o : objects) if (o.serial == serial) return &o;
    return nullptr;
}

} // namespace skate3::assets
