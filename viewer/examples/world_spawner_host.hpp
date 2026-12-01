#pragma once
// ==== world spawner ==== TU3 FE state 55 (vtable 0x82301A58): the open-world object spawner. The deck viewer's side of it: the flow
// message 122 entry (8270A5F0: the skater nearly stopped within 4 s and a strict start-spot ring), the GodHand (assets/park_godhand.hpp)
// entered with a fixed camera and the 9 m / 7 m leash (825C5B78), one DMO provider over the open world's placed props, placement through
// the DMO validity test (park_validity.hpp) and CanPlace 0x8288EF58 (47 / 48 DMOs + the memory budget, park_budget.hpp), Reset All
// Objects (825C6548 / 825C6638 -> 82884100) and the props in SKATER.P (DynamicObjectsBackEnd::Data v4, 82510698 / 82510520). The FE
// side (modes, inputs, SetMode 825C7480, natives) is assets/src/pause_submenus.cpp `spawner_tu3_input`.
// Spec: research/park_editor/entry_exit.md section 5 (2.2 - 2.5 for the entry); the port notes are its section 5.10. Labels: RECOVERED
// (read in TU3), INFERRED, PROVISIONAL / HOST (the port's own stand-in, marked where it is used).
#include "park_editor_host.hpp"
#include "skate3/io/long_path.hpp"
#include "pause_menu_host.hpp"
#include "skate3/assets/rx2_world.hpp"
#include "skate3/assets/save_components.hpp"
#include <limits>

namespace world_spawner {
namespace sa = skate3::assets;
using skate3::viewer::host::PauseMenuHost;

// One placed open-world prop as the host keeps it (main.cpp dropper_live::Drop): `at` = the model origin + the render bounds' x / z
// centre along the item's x / z rows (the footprint centre), yaw = the heading of its z row. `rot` = the full rows (local x, y, z
// in world space) when the item is tilted: TU3's rotate mode turns a DMO about world up AND about the camera-right axis (0x8288C310
// mode 2; the spawner's options word has 0x08 set, so the analog path always runs; research/park_editor/entry_exit.md 5.11).
struct Prop {
    std::string name;
    std::array<float, 3> at{};
    float yaw = 0.f;
    std::optional<std::array<std::array<float, 3>, 3>> rot; // nullopt = upright (rows (c, 0, -s), (0, 1, 0), (s, 0, c))
    std::uint64_t body = 0; // ==== DMO physics ==== != 0: the prop is a rigid body in the DMO pool (dmo_physics.hpp key)
    // The prop's LWDynamicObjectLocatorMan locator id (entry_exit.md 5.16, R). 0 = TU3's null asset id (RwHash64String("Null Asset
    // ID"), qword_830BBB70, static init 82F80580): a catalogue spawn (828827C0) or a clone (82883258) is spawned with it (82883828 record
    // +0x60 -> SpawnDynamicObject 826B8830 -> DynamicObject +mLocatorID), so it has no locator (OnSpawnComplete 82C52718 attaches none)
    // and UpdateObjectPersistentData 82C50950 skips it: never in the persistence table, never in SKATER.P. A world object's own id
    // (here: a prop restored from a SKATER.P record) is kept through pick-up and commit (82882988 / 82882918 pass item +0x20 = vt+40).
    std::uint64_t locator = 0;
};
// The host's live props (retail render mesh + retail ClusteredMesh collision per prop; main.cpp `dropper_live`).
struct Hooks {
    std::function<std::vector<Prop>()> live;                              // this map's placed props
    std::function<void(std::vector<Prop>, bool save)> set_live;           // replace them (collision rebuilt; save: layout + SKATER.P)
    // the held object at its displayed transform (not solid) with its item-state technique (park_session::ItemTechnique, dmo_technique)
    std::function<void(const std::optional<Prop>&, int technique)> preview;
    std::function<const sa::DropperObject*(const std::string&)> object;   // the retail object of a catalogue name (render bounds)
    std::function<std::uint64_t(const std::string&)> fall;                 // ==== DMO physics ==== a new body key (0: no body for it)
};
inline Hooks hooks;

inline std::unique_ptr<sa::GodHand> hand;
inline std::array<sa::GodHandTuning, 4> tunings{};
inline bool tuned = false;
inline skate3::viewer::DebugViewer* view = nullptr;
inline const std::vector<sa::DropperCatalogItem>* catalog = nullptr; // parkassets.big dynamic recipe (the DMOs)
inline const sa::AttribDatabase* db = nullptr;                         // db.big + DLC vaults (park_session::database)
inline std::string world_name;                                         // the world collection (dist_university): memory limits
// The held items that are not placed props: a catalogue spawn, a clone, or a picked-up prop (its live index and record, put back
// by release / cancel).
struct Fresh { std::string name; std::optional<std::pair<std::size_t, Prop>> picked; };
inline std::map<sa::GodHandHandle, Fresh> fresh;
inline sa::GodHandHandle next_fresh = 0x50000000u;
// ---- a deleted world object (entry_exit.md 5.17, R unless marked) ----
// The provider's delete (82882A68: the item not static (vt+80) -> 828839A0) culls the object (vt+36 -> DynamicObject::OnCullRequested
// 82C528B0 -> LWDynamicObjectLocatorMan::DetachObjectFromLocator 82C50748: the locator stays, passive, mUserObjectID = 0; it is destroyed
// only when it has persistence (+0x98 bit 0x40), no record and no streamed data) after setting its locator's flag 4 (+0x98 |= 4,
// 82883A90; pick-up 82882988 and commit 82882918 set it too). Flag 4 is read only by the DmoSimManager's park locator chunk (82883D48:
// a flagged entry is not respawned; 82642838 keeps its stored matrix), and a trigger-volume test (8255F5C0: a flagged object is
// outside); cleared by ResetLocator 82C510D8 and by CreateLocator 82C4F5B8 (0xE0 | old & 3). Nothing on that path writes the persistence
// table: the record keeps what UpdateObjectPersistentData 82C50950 last wrote while the object (or its held copy) was alive, the
// profile save writes it so (82510698), and 82C4F9D8 recreates the locator from it at the world's next load (826C1618). The port keeps
// the deleted world object's last transform here: persist() writes it into the record; at the world's unload (main.cpp) the prop is put
// back into that map's live list, which the port's next load of the map shows (I: the census respawns a recreated locator as it does
// every restored one). NOT FOUND: whether the passive locator respawns its object within the same session (the census spawn of passive
// locators, KDTree<cAssetID>::FindNear 82C57AF8, is reached only virtually).
struct RemovedWorldObject { std::string stem; Prop last_alive; };
inline std::map<std::uint64_t, RemovedWorldObject> removed_world_objects; // by locator id
inline std::string live_stem;                                             // the map the live props belong to (main.cpp)
// OnlineBackEnd (dword_83067080, profile module 8 "online", 712 bytes) +0x2C4 (+708). R: 828A2A08 (the world unload) runs
// 82883D48(DmoSimManager, 0, 1, 1) (despawn every DMO spawned with the null locator id) only when it is 0; it is set by 8258A4A8 (the
// online game's DMO sync from a ByteStream: the received objects are spawned into the DmoSimManager, 82883B78, then +708 = 1 and
// 82883C98) and 826F5048 (StateOnlineFreeskateHere::DoFindFreeskate's start, its argument); cleared by the online state's leave 826F4A18
// (state +128 != 4), by the world load 826D9AC0 after it used it (82883C98 for a skate.Park world or +708, then +708 = 0) and by the
// back end's init (82505700). Offline nothing sets it, so every unload despawns the spawns. HOST: the port has no online session, so
// it stays false.
inline bool online_keep_dmo_spawns = false;
inline constexpr sa::GodHandHandle kLiveHandle = 0x10000u;            // hover handle = kLiveHandle + the prop's live index
inline std::vector<std::pair<std::string, sa::ParkRows>> last_committed; // what the last place committed (place-and-clone source)
// flow 122 / state 55
inline bool pending = false;       // flow 8270A5F0 running (PinPlayer(1): the skater's input is neutral)
inline double pending_time = 0.0;  // its this+212 clock (4 s)
inline bool gate_passed = false;   // PushState(55) came from the flow (not from a test hook opening the screen)
inline bool entered = false;       // 825C5B78 ran (G.Enter with the leash); cleared by OnLeave 825C5EA0
inline bool exit_request = false;  // B in free cam: PopState (the host closes the FE stack next frame)
inline std::uint8_t park_options = 0xC0; // the model's P2 options word while state 55 overrides G+6060
inline std::array<float, 3> skater_at{};
inline int shown_selection = -1;   // the last ShowSelection / HideSelection sent (825C6058)
inline std::optional<Prop> shown_preview;
inline int shown_technique = 0;    // the technique shown_preview was uploaded with
inline double tick_clock = 0.0;
inline sa::GodHandInput pulses;    // .repeat pulses read between two 60 Hz ticks
inline sa::ParkPlacementReason last_reason = sa::ParkPlacementReason::Ok;
inline bool trace = false;         // the controls tests (main.cpp --menu-input): park_editor::trace_controls each tick

inline bool pinned() { return pending || entered; } // cMsgPinPlayer(1) from flow 122 until S.OnLeave posts PinPlayer(0)
// The props replaced (the host's upload drops the held preview, so it is drawn again on the next tick).
inline void set_live(std::vector<Prop> props, bool save) {
    if (hooks.set_live) hooks.set_live(std::move(props), save);
    shown_preview.reset();
}

inline const sa::DropperCatalogItem* item_named(const std::string& name) {
    if (catalog) for (const auto& c : *catalog) if (c.name == name) return &c;
    return nullptr;
}
inline std::array<float, 2> footprint(const std::string& name) { // the render AABB's x / z centre (dropper_live::origin_for)
    const auto* o = hooks.object ? hooks.object(name) : nullptr;
    if (!o) return {0.f, 0.f};
    return {0.5f * (o->bounds_min[0] + o->bounds_max[0]), 0.5f * (o->bounds_min[2] + o->bounds_max[2])};
}
// Prop <-> the item's world rows (model origin, rows x / y / z; upright: x = (c, 0, -s), y = up, z = (s, 0, c), merge_skate_object's
// yaw form). at = origin + f.x * row x + f.z * row z.
inline std::array<std::array<float, 3>, 3> rotation_of(const Prop& p) {
    if (p.rot) return *p.rot;
    const float c = std::cos(p.yaw), s = std::sin(p.yaw);
    return {{{c, 0.f, -s}, {0.f, 1.f, 0.f}, {s, 0.f, c}}};
}
inline sa::ParkRows rows_of(const Prop& p) {
    const auto r = rotation_of(p);
    const auto f = footprint(p.name);
    sa::ParkRows out{{r[0], r[1], r[2], {}}};
    for (std::size_t k = 0; k < 3; ++k) out[3][k] = p.at[k] - (f[0] * r[0][k] + f[1] * r[2][k]);
    return out;
}
inline Prop prop_of(const std::string& name, const sa::ParkRows& r) {
    Prop p;
    p.name = name;
    p.yaw = std::atan2(r[2][0], r[2][2]);
    const auto f = footprint(name);
    for (std::size_t k = 0; k < 3; ++k) p.at[k] = r[3][k] + f[0] * r[0][k] + f[1] * r[2][k];
    if (std::fabs(r[1][0]) + std::fabs(r[1][1] - 1.f) + std::fabs(r[1][2]) > 1e-4f) p.rot = std::array<std::array<float, 3>, 3>{r[0], r[1], r[2]};
    return p;
}
// park_piece_rotation's inverse (rows = the columns of the usual rotation matrix R: R[j][i] = rows[i][j]), w >= 0.
inline std::array<float, 4> quaternion_of(const std::array<std::array<float, 3>, 3>& m) {
    const auto R = [&](int j, int i) { return m[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)]; };
    const float tr = R(0, 0) + R(1, 1) + R(2, 2);
    std::array<float, 4> q{};
    if (tr > 0.f) {
        const float s = 2.f * std::sqrt(tr + 1.f);
        q = {(R(2, 1) - R(1, 2)) / s, (R(0, 2) - R(2, 0)) / s, (R(1, 0) - R(0, 1)) / s, 0.25f * s};
    } else if (R(0, 0) > R(1, 1) && R(0, 0) > R(2, 2)) {
        const float s = 2.f * std::sqrt(std::max(1e-12f, 1.f + R(0, 0) - R(1, 1) - R(2, 2)));
        q = {0.25f * s, (R(0, 1) + R(1, 0)) / s, (R(0, 2) + R(2, 0)) / s, (R(2, 1) - R(1, 2)) / s};
    } else if (R(1, 1) > R(2, 2)) {
        const float s = 2.f * std::sqrt(std::max(1e-12f, 1.f + R(1, 1) - R(0, 0) - R(2, 2)));
        q = {(R(0, 1) + R(1, 0)) / s, 0.25f * s, (R(1, 2) + R(2, 1)) / s, (R(0, 2) - R(2, 0)) / s};
    } else {
        const float s = 2.f * std::sqrt(std::max(1e-12f, 1.f + R(2, 2) - R(0, 0) - R(1, 1)));
        q = {(R(0, 2) + R(2, 0)) / s, (R(1, 2) + R(2, 1)) / s, 0.25f * s, (R(1, 0) - R(0, 1)) / s};
    }
    if (q[3] < 0.f) for (auto& v : q) v = -v;
    const float n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (n > 0.f) for (auto& v : q) v /= n;
    return q;
}
inline sa::GodHandItem item_of(sa::GodHandHandle handle, const std::string& name, const sa::ParkRows& rows) {
    sa::GodHandItem item;
    item.handle = handle;
    item.kind = 0; // the object provider (UCC::ObjectItemProvider)
    item.rows = rows;
    std::array<float, 3> lo{-0.5f, 0.f, -0.5f}, hi{0.5f, 1.f, 0.5f};
    const auto* r = item_named(name);
    if (const auto* m = r ? park_session::validity_model(r->arena_id) : nullptr; m && m->bounds_min[0] <= m->bounds_max[0]) { lo = m->bounds_min; hi = m->bounds_max; }
    else if (const auto* o = hooks.object ? hooks.object(name) : nullptr) { lo = o->bounds_min; hi = o->bounds_max; }
    for (std::size_t k = 0; k < 3; ++k) { item.bounds_center[k] = 0.5f * (lo[k] + hi[k]); item.bounds_size[k] = hi[k] - lo[k]; }
    return item;
}

// ---- CanPlace 0x8288EF58 (operations.md 6, park_budget.hpp) over the open world's props ----
struct BudgetData { sa::ParkCostTable costs; sa::ParkRecipeAssets assets; sa::ParkMemoryLimits limits; bool loaded = false; std::string world; };
inline BudgetData budget;
inline void load_budget() {
    try {
        if (!budget.loaded) {
            budget.costs = sa::load_park_costs(park_session::archive_list());
            budget.assets = sa::load_park_recipe_assets(park_session::archive_list());
            budget.loaded = true;
        }
        if (budget.world != world_name) {
            budget.limits = db ? sa::park_memory_limits(*db, world_name) : sa::ParkMemoryLimits{};
            budget.world = world_name;
            std::cout << "WORLD_SPAWNER budget: " << budget.costs.dynamic_toc.entries.size() << " DMO TOC costs, limits " << (budget.limits.main_bytes >> 20) << " / "
                      << (budget.limits.gfx_bytes >> 20) << " MB (" << world_name << ")\n";
        }
    } catch (const std::exception& e) { std::cout << "WORLD_SPAWNER budget unavailable (counts only): " << e.what() << '\n'; }
}
// S1 / S2 with the placed props as the DMO set (S3, terrain, is empty in the open world) and `candidates` as the list.
inline sa::ParkBudget compute_budget(const std::vector<std::string>& candidates) {
    static std::vector<std::uint64_t> models, selection;
    models.clear();
    selection.clear();
    // The DmoSimManager's set holds only the null-locator spawns (82883828 inserts only those, 82883918..82883988; 5.16), so the
    // world objects (a locator: the district's own props, research/WORLD_DMOS.md, and SKATER.P-restored ones) are not counted.
    auto live = hooks.live ? hooks.live() : std::vector<Prop>{};
    std::erase_if(live, [](const Prop& p) { return p.locator != 0; });
    for (const auto& p : live) if (const auto* r = item_named(p.name)) models.push_back(r->id);
    for (const auto& n : candidates) if (const auto* r = item_named(n)) selection.push_back(r->id);
    sa::ParkBudgetInput in;
    in.limits = budget.limits;
    in.park_models = models;
    in.selection = selection;
    in.dmo_count = static_cast<std::uint32_t>(live.size()); // S2[1] DmoSim+0x1908 (INFERRED: the placed props spawned with the null locator id)
    in.movable_dmo_models = 0;                               // PROVISIONAL, as the park editor port
    return sa::compute_park_budget(budget.costs, budget.assets, in);
}
inline bool within_budget(const std::vector<std::string>& candidates) {
    const auto b = compute_budget(candidates);
    if (!b.can_place) std::cout << "WORLD_SPAWNER CanPlace refused: " << b.s2[1] << " props + " << b.s2[2] << " new (caps " << b.s2[0] << " / " << b.s2[3] << ")\n";
    return b.can_place;
}

// ---- TestPlacement (DMO provider vt+56 0x82883180; park_validity.hpp) ----
// The open world has no TerrainPool and no park volumes, so the DMO test is the ILWDynamicObjectMan query (0x82C4C948, mask 127):
// HOST here = the other placed props' own meshes (bits 2 / 4) and the paused skater (bit 0x10, PROVISIONAL box 0.8 x 2.1 x 0.8 m).
inline sa::ParkPlacementResult test_held(std::span<const sa::GodHandItem> held) {
    std::vector<sa::ParkValidityPiece> props;
    const auto live = hooks.live ? hooks.live() : std::vector<Prop>{};
    for (std::size_t k = 0; k < live.size(); ++k)
        if (const auto* r = item_named(live[k].name))
            if (const auto* m = park_session::validity_model(r->arena_id)) props.push_back({static_cast<std::uint32_t>(k + 1), r->id, rows_of(live[k]), 0, m});
    sa::ParkValidityWorld world;
    world.dynamic_overlap = [&props](const sa::ParkValidityObject& o, const sa::ParkRows& rows, std::uint32_t mask) {
        if (!o.model) return false;
        if ((mask & 6u) && sa::park_mesh_overlap(props, *o.model, rows, 0, 0, false).count > 0) return true;
        if (mask & 0x10u) {
            std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            for (int i = 0; i < 8; ++i) {
                const float x = (i & 1) ? o.model->bounds_max[0] : o.model->bounds_min[0], y = (i & 2) ? o.model->bounds_max[1] : o.model->bounds_min[1],
                            z = (i & 4) ? o.model->bounds_max[2] : o.model->bounds_min[2];
                for (std::size_t k = 0; k < 3; ++k) {
                    const float w = x * rows[0][k] + y * rows[1][k] + z * rows[2][k] + rows[3][k];
                    lo[k] = std::min(lo[k], w);
                    hi[k] = std::max(hi[k], w);
                }
            }
            const auto& s = skater_at;
            if (lo[0] < s[0] + 0.4f && hi[0] > s[0] - 0.4f && lo[1] < s[1] + 1.9f && hi[1] > s[1] - 0.2f && lo[2] < s[2] + 0.4f && hi[2] > s[2] - 0.4f) return true;
        }
        return false;
    };
    std::vector<sa::ParkValidityItem> items;
    for (const auto& i : held) {
        const auto f = fresh.find(i.handle);
        const auto* r = f != fresh.end() ? item_named(f->second.name) : nullptr;
        const auto* m = r ? park_session::validity_model(r->arena_id) : nullptr;
        if (!m) continue;
        sa::ParkValidityItem v;
        v.object = true;
        v.dmo = {i.handle, r->id, i.rows, m, false};
        items.push_back(std::move(v));
    }
    if (items.empty()) return {};
    return items.size() > 1 ? sa::park_test_group(items, true, world) : sa::park_test_object(items[0].dmo, world);
}

// Commit (RECOVERED, entry_exit.md 5.11): 82882918 -> 828839A0 + 82883828 spawn the DMO at the held matrix unchanged (no ground ray,
// no AdjustSpawn) through CensusMan::SpawnDynamicObject 826B8830 with the record bytes +80..+83 = 0, 0, 1, 1 (bInitialSpawn 0,
// bAllowCull 0, bForceSpawn 1, bAllowWorldCollisions 1 in the signature's order: I); the new LW DynamicObject is a physics body,
// so it falls onto what is under it (I: the DMO validity test 82882E68 / 82883068 looks 20 m down for that reason). Ported since as a
// rigid body (dmo_physics.hpp, entry_exit.md 5.12); this PROVISIONAL straight fall is only the fallback for a model without hull
// boxes: the body falls straight down, its rotation kept, until the first of its own collision vertices (else its render bounds'
// corners) meets the world below.
inline Prop settle(Prop p) {
    if (!view) return p;
    const auto rows = rows_of(p);
    std::vector<std::array<float, 3>> local;
    if (const auto* r = item_named(p.name))
        if (const auto* own = park_session::local_collision(r->arena_id)) {
            std::set<std::array<float, 3>> seen;
            for (const auto& t : own->asset().triangles)
                for (const auto& q : t.points) if (seen.insert({q.x, q.y, q.z}).second) local.push_back({q.x, q.y, q.z});
        }
    if (local.empty()) {
        std::array<float, 3> lo{-0.5f, 0.f, -0.5f}, hi{0.5f, 1.f, 0.5f};
        if (const auto* o = hooks.object ? hooks.object(p.name) : nullptr) { lo = o->bounds_min; hi = o->bounds_max; }
        for (int k = 0; k < 8; ++k) local.push_back({(k & 1) ? hi[0] : lo[0], (k & 2) ? hi[1] : lo[1], (k & 4) ? hi[2] : lo[2]});
    }
    if (local.size() > 1024) { // keep the lowest points of the body as it is posed
        std::sort(local.begin(), local.end(), [&](const auto& a, const auto& b) {
            return a[0] * rows[0][1] + a[1] * rows[1][1] + a[2] * rows[2][1] < b[0] * rows[0][1] + b[1] * rows[1][1] + b[2] * rows[2][1]; });
        local.resize(1024);
    }
    std::vector<std::array<float, 3>> world;
    float top = -1e30f;
    for (const auto& v : local) {
        std::array<float, 3> w{};
        for (std::size_t k = 0; k < 3; ++k) w[k] = rows[3][k] + v[0] * rows[0][k] + v[1] * rows[1][k] + v[2] * rows[2][k];
        top = std::max(top, w[1]);
        world.push_back(w);
    }
    std::optional<float> drop;
    for (const auto& w : world)
        if (const auto hit = view->collision().debug_raycast({w[0], top + 0.05f, w[2]}, {0.f, -1.f, 0.f}, 80.f + (top - w[1])))
            if (const float d = w[1] - hit->point.y; !drop || d < *drop) drop = d;
    if (drop) p.at[1] -= *drop; // the whole body (origin and footprint point) moves down
    std::cout << "WORLD_SPAWNER drop (PROVISIONAL straight fall): " << world.size() << " body points, " << (drop ? std::to_string(*drop) + " m" : std::string("no ground below"))
              << '\n';
    return p;
}

// ---- the open world's LW ModelMan (entry_exit.md 5.12, RECOVERED): which DMO models 828803D8 may list in this world ----
// 828A0AC8 reads the world collection's array D076621A896E5BFA (RefSpecs to dmo_banks collections, class 9F0D024CD713A9DC) and
// 82DD34D0 loads each bank's `filename` hull with LoadHull(assetFlags 8); 8285AC70 registers every Instance_DMO record (tag
// 0x06D051D1, 160-byte records, +0x68 the model arena id) of those packs as asset type 0xB -> ModelMan::AddDMOModel 82BFDD08.
// The packs: content/worlddmo.big data/content/world/dmo/DMO_<name>/ (ATOC DMO_<name>_Pres.xst, cell cPres_Global.xsf; I: the
// hull base path string was not read). nullopt when anything is missing (HOST: then every DMO row counts as registered).
inline std::optional<std::set<std::uint64_t>> load_world_dmo_models(const sa::AttribDatabase* database, const std::optional<std::filesystem::path>& big_dir,
                                                                    const std::string& world) {
    if (!database || !big_dir || world.empty()) return std::nullopt;
    try {
        const auto* w = database->find_collection("world", world);
        const auto field = w ? database->resolve_field(*w, 0xD076621A896E5BFAull) : std::nullopt;
        if (!field || !field->value || !field->value->array) { std::cout << "WORLD_SPAWNER LW ModelMan: no dmo_banks list in " << world << '\n'; return std::nullopt; }
        const auto be64 = [](std::span<const std::uint8_t> b, std::size_t at) { std::uint64_t v = 0; for (std::size_t k = 0; k < 8; ++k) v = (v << 8) | b[at + k]; return v; };
        std::set<std::uint64_t> models;
        std::string packs;
        for (const auto& item : field->value->array->items) {
            if (item.size() < 16) continue;
            const auto* bank = database->find_collection(be64(item, 0), be64(item, 8));
            const auto file = bank ? database->resolve_field(*bank, "filename") : std::nullopt;
            if (!file || !file->value || !file->value->is_text()) continue;
            const auto name = file->value->text();
            sa::WorldArchive archive(sa::WorldStreamLocation{big_dir->parent_path() / "content/worlddmo.big", "data/content/world/dmo/" + name});
            std::size_t records = 0;
            archive.for_each_asset("Pres", 0, [&](const sa::StreamAsset& a) {
                const auto& d = a.data;
                const auto be32 = [&d](std::size_t at) { return (std::uint32_t(d[at]) << 24) | (std::uint32_t(d[at + 1]) << 16) | (std::uint32_t(d[at + 2]) << 8) | d[at + 3]; };
                for (std::size_t at = 0; at + 0x20 <= d.size(); at += 4) {
                    if (be32(at) != 0x06D051D1u || be32(at + 12) != 0x20u) continue;
                    const std::uint32_t count = be32(at + 4);
                    for (std::uint32_t r = 0; r < count && at + 0x20 + 160 * (std::size_t(r) + 1) <= d.size(); ++r) {
                        models.insert(be64(d, at + 0x20 + 160 * std::size_t(r) + 0x68));
                        ++records;
                    }
                }
            });
            packs += (packs.empty() ? "" : ", ") + name + " (" + std::to_string(records) + " Instance_DMO)";
        }
        std::cout << "WORLD_SPAWNER LW ModelMan (" << world << "): " << packs << " -> " << models.size() << " DMO models\n";
        if (models.empty()) return std::nullopt;
        return models;
    } catch (const std::exception& e) {
        std::cout << "WORLD_SPAWNER LW ModelMan unavailable (" << e.what() << "): every DMO row is listed (HOST)\n";
        return std::nullopt;
    }
}

// ---- the GodHand and its world (providers: the object provider over the props; the terrain / group providers have no items) ----
inline bool ensure(skate3::viewer::DebugViewer& viewer, const std::optional<std::filesystem::path>& game_big_dir,
                   const std::vector<sa::DropperCatalogItem>& items, const std::string& world) {
    view = &viewer;
    catalog = &items;
    world_name = world;
    hand.reset();
    fresh.clear();
    last_committed.clear();
    pending = gate_passed = entered = exit_request = false;
    shown_preview.reset();
    shown_selection = -1;
    if (items.empty()) return false;
    { // the props' own collision / bounds come from parkassets.big (an earlier set_archives may have run before --game-data was known)
        const auto parkassets = game_big_dir ? game_big_dir->parent_path() / "content/parkassets.big" : std::filesystem::path{};
        std::error_code ec;
        if (park_session::archives.empty() || (!parkassets.empty() && skate3::io::exists(parkassets, ec) &&
                                                std::find(park_session::archives.begin(), park_session::archives.end(), parkassets) == park_session::archives.end()))
            park_session::set_archives(game_big_dir);
    }
    db = park_session::database(game_big_dir);
    if (!tuned) {
        if (!db) { std::cout << "WORLD_SPAWNER no db.big: GodHand tuning unavailable\n"; return false; }
        try { tunings = sa::load_godhand_tunings(*db); tuned = true; }
        catch (const std::exception& e) { std::cout << "WORLD_SPAWNER GodHand tuning unavailable: " << e.what() << '\n'; return false; }
    }
    load_budget();
    park_editor::load_unlock_data(db); // the catalogue's lock tests (dlc_mapping, the promo unlock)
    park_editor::world_dmo_models = load_world_dmo_models(db, game_big_dir, world); // 828803D8's ModelMan test (Cm+140 = 1)
    sa::GodHandWorld w;
    w.sphere_cast = [](const sa::GodHandVec3& from, const sa::GodHandVec3& to, float radius, int) -> std::optional<float> {
        const skate3::Vec3 d{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (!view || !(len > 1e-6f)) return std::nullopt;
        // 82886500 flags 1: the GroundPool only, not the props (body ranges; entry_exit.md 5.14)
        if (const auto t = view->collision().sphere_cast({from[0], from[1], from[2]}, {d.x / len, d.y / len, d.z / len}, len, radius, false)) return *t / len;
        return std::nullopt;
    };
    // Provider vt+28 (DMO 0x82882BC8): a sphere swept from the eye along the camera Z through each placed prop's own collision.
    w.pick = [](int kind, const sa::GodHandVec3& o, const sa::GodHandVec3& d, float length, float radius) -> std::optional<sa::GodHandPick> {
        if (kind != 0 || !hooks.live) return std::nullopt;
        std::optional<sa::GodHandPick> best;
        const auto live = hooks.live();
        for (std::size_t k = 0; k < live.size(); ++k) {
            const auto* r = item_named(live[k].name);
            const auto* local = r ? park_session::local_collision(r->arena_id) : nullptr;
            if (!local) { // not pickable (no ClusteredMesh in the game data's model)
                static std::set<std::string> told;
                if (told.insert(live[k].name).second) std::cout << "WORLD_SPAWNER no own collision for " << live[k].name << '\n';
                continue;
            }
            const auto rows = rows_of(live[k]);
            const float rel[3]{o[0] - rows[3][0], o[1] - rows[3][1], o[2] - rows[3][2]};
            const auto dot = [](const float* a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
            const skate3::Vec3 lo{dot(rel, rows[0]), dot(rel, rows[1]), dot(rel, rows[2])}, ld{dot(d.data(), rows[0]), dot(d.data(), rows[1]), dot(d.data(), rows[2])};
            const auto t = local->sphere_cast(lo, ld, length, radius);
            if (t && (!best || *t < best->distance)) best = sa::GodHandPick{item_of(kLiveHandle + k, live[k].name, rows), *t};
        }
        return best;
    };
    w.can_place = [](std::span<const sa::GodHandItem> held, bool) {
        const auto result = test_held(held);
        if (result.reason != last_reason)
            std::cout << "WORLD_SPAWNER placement " << (result ? "valid" : "refused: ") << (result ? "" : sa::park_placement_reason_name(result.reason)) << '\n';
        last_reason = result.reason;
        return static_cast<bool>(result);
    };
    // 82882988: the prop leaves the world (828839A0) and comes back as the held copy.
    w.pick_up = [](const sa::GodHandItem& hover) -> std::vector<sa::GodHandItem> {
        auto live = hooks.live();
        const auto k = static_cast<std::size_t>(hover.handle - kLiveHandle);
        if (hover.handle < kLiveHandle || k >= live.size()) return {};
        const Prop p = live[k];
        live.erase(live.begin() + static_cast<std::ptrdiff_t>(k));
        set_live(std::move(live), false);
        const auto h = next_fresh++;
        fresh[h] = {p.name, std::pair<std::size_t, Prop>{k, p}};
        auto item = hover;
        item.handle = h;
        std::cout << "WORLD_SPAWNER picked up " << p.name << '\n';
        return {item};
    };
    // 82882918: 828839A0 + 82883828 (spawn the DMO at the final matrix); the port adds the prop to the live list and saves.
    w.commit = [](std::span<const sa::GodHandItem> held) {
        auto live = hooks.live();
        last_committed.clear();
        for (const auto& i : held) {
            const auto f = fresh.find(i.handle);
            if (f == fresh.end()) continue;
            // ==== DMO physics ==== the DMO is spawned at the held matrix as a physics body (dmo_physics.hpp: it falls, settles,
            // can topple and freezes; the host saves the settled transform). Without a body (no hull / no simulation settings) the
            // PROVISIONAL straight fall above stands in.
            Prop p = prop_of(f->second.name, i.rows);
            if (f->second.picked) p.locator = f->second.picked->second.locator; // 82882918: 82883828(.., locator = item +0x20); new / cloned: null id
            if (hooks.fall) p.body = hooks.fall(p.name);
            if (!p.body) p = settle(p);
            live.push_back(p);
            last_committed.push_back({f->second.name, i.rows});
            const auto up = rotation_of(p)[1];
            std::cout << "WORLD_SPAWNER placed " << p.name << " at " << p.at[0] << ',' << p.at[1] << ',' << p.at[2] << " yaw " << p.yaw << " up " << up[0] << ',' << up[1] << ','
                      << up[2] << " (held at "
                      << i.rows[3][0] << ',' << i.rows[3][1] << ',' << i.rows[3][2] << ", " << live.size() << " props)\n";
            fresh.erase(f);
        }
        set_live(std::move(live), true);
    };
    w.release = [](std::span<const sa::GodHandItem> held) { // vt+32: a new copy vanishes, a picked-up prop goes back where it was
        auto live = hooks.live();
        bool back = false;
        for (const auto& i : held) {
            const auto f = fresh.find(i.handle);
            if (f == fresh.end()) continue;
            if (f->second.picked) {
                const auto at = std::min(f->second.picked->first, live.size());
                live.insert(live.begin() + static_cast<std::ptrdiff_t>(at), f->second.picked->second);
                back = true;
            }
            fresh.erase(f);
        }
        if (back) set_live(std::move(live), false);
    };
    w.remove = [](std::span<const sa::GodHandItem> items) { // vt+36: the hovered prop, or the held copy (a picked-up prop is gone for good)
        auto live = hooks.live();
        bool any = false;
        std::vector<std::size_t> indices;
        // 828839A0 on a world object (a locator): flag 4, culled, its record kept with the object's last transform (above)
        const auto removed_world_object = [](const Prop& last) {
            if (last.locator == 0) return;
            removed_world_objects[last.locator] = {live_stem, last};
            const auto up = rotation_of(last)[1];
            std::cout << "WORLD_SPAWNER deleted world object " << last.name << " locator " << std::hex << last.locator << std::dec << ": locator flag 4 (828839A0), "
                      << "culled (82C528B0 -> 82C50748: the locator stays), its persistence record keeps the last transform " << last.at[0] << ',' << last.at[1] << ','
                      << last.at[2] << " up " << up[0] << ',' << up[1] << ',' << up[2] << " (82C50950 last ran while it was alive)\n";
        };
        for (const auto& i : items) {
            if (const auto f = fresh.find(i.handle); f != fresh.end()) {
                if (f->second.picked) { // the held copy of a picked-up prop: its record followed the held copy (82C50950 every frame)
                    Prop last = prop_of(f->second.name, i.rows);
                    last.locator = f->second.picked->second.locator;
                    removed_world_object(last);
                }
                fresh.erase(f);
                any = true;
                continue;
            }
            if (i.handle >= kLiveHandle && i.handle - kLiveHandle < live.size()) indices.push_back(static_cast<std::size_t>(i.handle - kLiveHandle));
        }
        std::sort(indices.rbegin(), indices.rend());
        for (const auto k : indices) {
            std::cout << "WORLD_SPAWNER deleted " << live[k].name << '\n';
            removed_world_object(live[k]);
            live.erase(live.begin() + static_cast<std::ptrdiff_t>(k));
            any = true;
        }
        if (any) set_live(std::move(live), true);
        return any;
    };
    hand = std::make_unique<sa::GodHand>(tunings, std::move(w));
    hand->set_provider_mask(6u); // providers activated with a29 = 0: only the object provider has items here
    std::cout << "WORLD_SPAWNER ready (FE state 55): " << items.size() << " catalogue objects, world " << world << '\n';
    return true;
}

// ---- popups (TU3 sk8popup through the menu; HOST: the port's FE stack has no overlay, so the spawner's movie is shown again after
// the choice and resumes its mode: ParkEditModel::spawner_resume) ----
inline void popup(PauseMenuHost& menu, std::string text, std::vector<std::string> options, std::string title, std::function<void(int)> chosen,
                  sa::PopupWait wait = {}) {
    if (!menu.has_park_popup()) { // HOST: nothing shown, so nothing holds S+52 (the locked popups set it before asking)
        std::cout << "WORLD_SPAWNER popup " << text << " unavailable (no popup movie)\n";
        menu.park_edit().fe_paused = false;
        return;
    }
    if (hand) hand->set_mode(0);
    menu.park_edit().spawner_resume = true;
    std::cout << "WORLD_SPAWNER popup " << title << " / " << text << '\n';
    menu.show_park_popup(std::move(text), std::move(options), 0, [&menu, chosen = std::move(chosen)](int i) {
        if (chosen) chosen(i);
        menu.open_object_dropper();
    }, std::move(title), std::move(wait));
}
// 825C6638 YES: drop the held copy, then 82884100 removes every DMO of the DmoSimManager's set; SetMode(1). The set holds the objects
// 82883828 spawned with the null locator id (it inserts only those, 82883918..82883988): the catalogue spawns and clones. A world
// object (a prop with a locator) is not in it and stays (R; entry_exit.md 5.16).
inline void reset_all(PauseMenuHost& menu) {
    if (hand) hand->cancel();
    auto live = hooks.live ? hooks.live() : std::vector<Prop>{};
    const auto n = std::erase_if(live, [](const Prop& p) { return p.locator == 0; });
    set_live(std::move(live), true);
    menu.park_edit().set_spawner_mode(1);
    std::cout << "WORLD_SPAWNER reset all objects: " << n << " props removed (82884100: the spawned ones; world objects kept)\n";
}

// The FE state's hooks (assets ParkEditModel::Sim) for state 55.
inline sa::ParkEditModel::Sim make_sim(PauseMenuHost& menu) {
    sa::ParkEditModel::Sim s;
    s.set_mode = [](int m) { if (hand) hand->set_mode(m); };
    s.set_tuning = [](int k) { if (hand) hand->set_tuning(k == 1 ? sa::GodHandTuningKey::FreeCam : k == 2 ? sa::GodHandTuningKey::Manipulate : sa::GodHandTuningKey::Default); };
    s.set_validity = [](bool colouring, bool check_always) { if (hand) hand->set_validity_flags(colouring, check_always); };
    s.set_preview = [](bool on) { if (hand) hand->set_preview(on); };
    // G+5965 (825C7480: 1 entering the catalogue at 0x825C76AC, 0 leaving it at 0x825C7530): 0x8288F048's candidate switch (the bars)
    s.set_catalogue_budget = [](bool on) { if (hand) hand->set_catalogue_budget(on); };
    s.holding = [] { return hand && hand->holding(); };
    s.has_hover = [] { return hand && hand->hover().has_value(); };
    s.pick_up = [] { return hand && hand->pick_up_hover(); };
    s.place = [] { return hand && hand->place(); };
    s.cancel = [] { if (hand) hand->cancel(); };
    s.delete_held = [] { return hand && hand->delete_held(); };
    s.delete_hover = [] { return hand && hand->delete_hover(); };
    s.cursor_visible = [] { return hand && hand->cursor_visible(); };
    // The catalogue preview (825D15C8 -> 0x82888FE8; with the leash the cursor stays): the prop held at the cursor in the preview pose
    // 0x828877A0; A (8288EE08 CanPlace) keeps it as the manipulated item.
    s.preview = [](const std::string& asset, bool unlocked) {
        if (!hand || !asset.starts_with("dmo:")) return false;
        const std::string name = asset.substr(4);
        if (!item_named(name)) return false;
        const auto h = next_fresh++;
        fresh[h] = {name, std::nullopt};
        const auto item = item_of(h, name, sa::ParkRows{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, hand->cursor_position()}});
        if (!hand->hold_preview(item, unlocked)) { fresh.erase(h); return false; }
        const auto f = hand->held_frame();
        std::cout << "WORLD_SPAWNER preview " << name << (unlocked ? "" : " (locked)") << " at " << f[3][0] << ',' << f[3][1] << ',' << f[3][2] << " (cursor "
                  << hand->cursor_position()[0] << ',' << hand->cursor_position()[1] << ',' << hand->cursor_position()[2] << ")\n";
        return true;
    };
    s.preview_budget = [](const std::string& asset) { // 8288EE08: CanPlace of the catalogue item
        return asset.starts_with("dmo:") && item_named(asset.substr(4)) && within_budget({asset.substr(4)});
    };
    s.reset_held = [] { // 82888DA8: the a31 heading frame
        if (!hand) return;
        const auto before = hand->held_frame();
        if (!hand->reset_held()) return;
        const auto after = hand->held_frame();
        std::cout << "WORLD_SPAWNER reset held: x axis " << before[0][0] << ',' << before[0][1] << ',' << before[0][2] << " -> " << after[0][0] << ',' << after[0][1]
                  << ',' << after[0][2] << " (cursor " << hand->cursor_position()[0] << ',' << hand->cursor_position()[1] << ',' << hand->cursor_position()[2] << ")\n";
    };
    s.unlock_state = [](const std::string& tag) { return park_editor::unlock_state(tag); };
    s.locked_popup = [&menu](int id) {
        park_editor::show_locked_popup(id, [&menu](std::string text, std::vector<std::string> options, std::string title, std::function<void(int)> chosen, sa::PopupWait wait) {
            popup(menu, std::move(text), std::move(options), std::move(title), std::move(chosen), std::move(wait));
        }, true, &menu.park_edit());
    };
    // 825C9780(.., 1, 0) -> 8288EF58 -> 8288D1F0(G, list, 1): copies of the hovered prop (free cam LB + A), else of what was just placed
    // (manipulate LB + A, INFERRED), held at the same matrix.
    s.clone_hover = [] {
        if (!hand) return false;
        std::vector<std::pair<std::string, sa::ParkRows>> src;
        if (const auto& hv = hand->hover()) {
            const auto live = hooks.live();
            if (hv->handle >= kLiveHandle && hv->handle - kLiveHandle < live.size()) {
                const auto& p = live[static_cast<std::size_t>(hv->handle - kLiveHandle)];
                src.push_back({p.name, rows_of(p)});
            }
        } else src = last_committed;
        if (src.empty()) return false;
        std::vector<std::string> names;
        for (const auto& e : src) names.push_back(e.first);
        if (!within_budget(names)) return false;
        std::vector<sa::GodHandItem> items;
        for (const auto& [name, rows] : src) {
            const auto h = next_fresh++;
            fresh[h] = {name, std::nullopt};
            items.push_back(item_of(h, name, rows));
        }
        if (!hand->hold_new(items, true)) { for (const auto& i : items) fresh.erase(i.handle); return false; }
        std::cout << "WORLD_SPAWNER cloned " << names.front() << '\n';
        return true;
    };
    s.held_within_budget = [] { // 8288EF58 over the held list (825C9780(.., 0, 0))
        if (!hand) return false;
        std::vector<std::string> names;
        for (const auto& i : hand->held_items()) if (const auto f = fresh.find(i.handle); f != fresh.end()) names.push_back(f->second.name);
        return within_budget(names);
    };
    s.object_limit_popup = [&menu] { // 825C6458 (callback 825C9568)
        popup(menu, "ID_SKATEPARK_TOO_MANY_OBJECTS", {"ID_COMMON_OK"}, "ID_SKATEPARK_OBJECTLIMIT_WARNING", {});
    };
    s.reset_all_popup = [&menu] { // 825C6548: G.SetMode(0) and the confirmation; 825C6638 option 0 resets
        popup(menu, "ID_DMO_RESET_CONFIRMATION", {"ID_COMMON_YES", "ID_COMMON_NO"}, "ID_COMMON_WARNING", [&menu](int i) { if (i == 0) reset_all(menu); });
    };
    s.leave = [](bool to_pause) { // Start: the pause menu (82D0AFA0(56): the screen closes, HOST); B: PopState
        if (!to_pause) exit_request = true;
        std::cout << "WORLD_SPAWNER leave" << (to_pause ? " to the pause menu (state 56)" : "") << '\n';
    };
    s.palette = park_editor::palette;
    return s;
}

// ---- entry: flow message 122 (8270A5F0) ----
struct Frame {
    std::array<float, 3> pos{}, facing{}, velocity{}; // the UI input device (the skater): vt+0x10 / +0x14 / +0x18
    XINPUT_GAMEPAD pad{};
    double dt = 1.0 / 60.0;
    double game_dt = 1.0 / 60.0; // the game ticks run this frame (1/60 each): flow 122's clock (this+212 += 1/60 per update)
};
inline void request_entry() { // the phone's edit entry outside a skate.Park (826682B0 mask 64 -> message 122)
    if (pending || entered || !hand) return;
    pending = true;
    pending_time = 0.0;
    std::cout << "WORLD_SPAWNER flow 122: PinPlayer(1), waiting for the skater to stop (4 s)\n";
}
enum class Gate { wait, pass, fail };
inline sa::GodHandVec3 start_spot{}; // P1+0xBF0: the last strict ring's result (the fixed camera's eye in state 55)
// Phase 1: speed^2 <= 0.0025, then one strict ring (82515A38 with godhand_camera_start object_spawner: N 4, ground cast 3 m).
inline Gate gate(const Frame& f) {
    const float v2 = f.velocity[0] * f.velocity[0] + f.velocity[1] * f.velocity[1] + f.velocity[2] * f.velocity[2];
    if (v2 - 0.0025f > 0.f) return Gate::wait;
    if (!db || !view) return Gate::fail;
    const auto ring = park_editor::start_ring(*db, 0x0E4B664580F987BEull);
    const auto spot = park_editor::start_spot(view->collision(), ring, f.pos, f.facing, true);
    const bool ok = std::fabs(spot[0]) > 1.1920929e-7f || std::fabs(spot[1]) > 1.1920929e-7f || std::fabs(spot[2]) > 1.1920929e-7f;
    std::cout << "WORLD_SPAWNER flow 122: speed^2 " << v2 << ", ring " << ring.rings << " x " << ring.rays << " L " << ring.length << " ground cast "
              << ring.down << " -> " << (ok ? "start spot " + std::to_string(spot[0]) + "," + std::to_string(spot[1]) + "," + std::to_string(spot[2]) : std::string("none"))
              << (ok ? ": PushState(55)" : ": nothing opens") << '\n';
    start_spot = spot; // 82515A38 stores it at P1+0xBF0 (entry_exit.md 2.4); S.OnEnter 825C5B78 passes it to G.Enter as startVec
    return ok ? Gate::pass : Gate::fail;
}

// 825C5B78 (after the FE state's OnEnter): pause the skater, the options word, the heading frame and G.Enter with the leash.
inline void enter(PauseMenuHost& menu, const Frame& f) {
    auto& m = menu.park_edit();
    skater_at = f.pos;
    const sa::GodHandVec3 anchor{f.pos[0], f.pos[1] + 1.f, f.pos[2]};
    const sa::GodHandVec3 cursor0{anchor[0] + f.facing[0] * 1.5f, anchor[1] + f.facing[1] * 1.5f, anchor[2] + f.facing[2] * 1.5f};
    park_options = m.options;
    m.options = static_cast<std::uint8_t>((m.options & 0x37) | 0x48); // snap off, collision on, analog rotation; invert X / Y kept
    hand->set_options(m.options, m.cursor_speed);
    // The fixed camera (RECOVERED, 825C5B78 at 0x825C5D6C..0x825C5DE0 / 0x8288B708 / 0x82886B78 / 0x8288DF10): startVec = P1+0xBF0, the
    // flow-122 ring's start spot (82515A38 with godhand_camera_start object_spawner), NOT the facing (entry_exit.md 5.2 read the
    // facing vector held in the same stack slot before the copy). G.Enter puts the camera eye there (G+5808; no volumes, so no clamp;
    // all ~0 -> start + (8, 8, 0)) and looks at the cursor (0x82886B78); G+5864 = a9 = 1 is camera +136, so every tick 0x82886CC8 only
    // looks at the cursor again from that fixed eye (no orbit / zoom). The GodHand camera is the view: the render side 0x8288DF10
    // (mailbox +41 from G.Enter, both states) hands the mailbox camera to CameraPresentation::SetICEMatrix each frame (tick below).
    float dx = f.facing[0], dz = f.facing[2];
    const float dl = std::sqrt(dx * dx + dz * dz);
    if (dl <= 1.1920929e-7f) { dx = 0.f; dz = 1.f; } else { dx /= dl; dz /= dl; }
    sa::GodHandEnterParams p;
    p.start = cursor0;
    p.saved_eye = start_spot;
    p.fixed_camera = true;
    p.leash_anchor = anchor;
    p.stream_focus = false;
    p.frame = {{{dz, 0.f, -dx}, {0.f, 1.f, 0.f}, {dx, 0.f, dz}}}; // a31 (cursor+368..400): what 82888DA8 resets a held prop to
    hand->enter(p);
    if (m.fe_mode >= 1 && m.fe_mode <= 3) hand->set_mode(m.fe_mode == 2 ? 0 : 1); // the FE's SetMode(1) ran in OnEnter (before G.Enter here)
    entered = true;
    tick_clock = 0.0;
    pulses = {};
    shown_selection = -1;
    std::cout << "WORLD_SPAWNER enter (state 55): skater " << f.pos[0] << ',' << f.pos[1] << ',' << f.pos[2] << ", cursor " << cursor0[0] << ',' << cursor0[1] << ','
              << cursor0[2] << ", leash anchor " << anchor[0] << ',' << anchor[1] << ',' << anchor[2] << " (" << hand->tuning().leash_radius << " m / " << hand->tuning().leash_height << " m), options 0x"
              << std::hex << int(m.options) << std::dec << ", " << (hooks.live ? hooks.live().size() : 0) << " props, camera eye (startVec P1+0xBF0) "
              << hand->camera().eye[0] << ',' << hand->camera().eye[1] << ',' << hand->camera().eye[2] << " Z " << hand->camera().z_axis[0] << ','
              << hand->camera().z_axis[1] << ',' << hand->camera().z_axis[2] << '\n';
}
// 825C5EA0: G.Leave, the catalogue rebuilt, PinPlayer(0); no session marker / spawn write (the skater was never unspawned).
inline void leave(PauseMenuHost& menu) {
    if (hand) hand->leave();
    menu.park_edit().options = park_options;
    menu.park_edit().spawner_resume = false;
    if (shown_preview && hooks.preview) hooks.preview(std::nullopt, 0);
    shown_preview.reset();
    shown_technique = 0;
    if (view) { // G.Leave: 8288DF10 clears RenderMan+0xDDE / +0xDDF and the gizmo's gate (mailbox +40); HOST: the FE blur stops at once
        view->set_park_items({});
        view->set_park_gizmo({});
    }
    fresh.clear();
    entered = false;
    std::cout << "WORLD_SPAWNER leave: PinPlayer(0), " << (hooks.live ? hooks.live().size() : 0) << " props\n";
}

inline void outline(skate3::render::DebugDraw& dd, const sa::GodHandItem& item, std::uint32_t colour) {
    const auto& r = item.rows;
    const auto& bc = item.bounds_center;
    const auto& bs = item.bounds_size;
    const auto pt = [&](int i) {
        const float x = bc[0] + (i & 1 ? .5f : -.5f) * bs[0], y = bc[1] + (i & 2 ? .5f : -.5f) * bs[1], z = bc[2] + (i & 4 ? .5f : -.5f) * bs[2];
        return skate3::Vec3{x * r[0][0] + y * r[1][0] + z * r[2][0] + r[3][0], x * r[0][1] + y * r[1][1] + z * r[2][1] + r[3][1], x * r[0][2] + y * r[1][2] + z * r[2][2] + r[3][2]};
    };
    static constexpr int e[12][2]{{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& k : e) dd.line(pt(k[0]), pt(k[1]), colour, skate3::render::DebugDepth::on_top);
}

// Every frame (the open world): flow 122, the state's entry / exit, the GodHand at 60 Hz, OnUpdate 825C6058, the held preview.
inline void tick(skate3::viewer::DebugViewer& viewer, PauseMenuHost& menu, const Frame& f) {
    auto& m = menu.park_edit();
    if (!hand || !m.sim || !m.world_spawner) return;
    view = &viewer;
    if (pending) { // phase 1: this+212 += 1/60 per update; > 4 s -> TransitionToExit (nothing opens)
        pending_time += f.game_dt; // per game update, as TU3 (was the frame time: hidden scripted runs pace 33 ms frames)
        const auto g = pending_time > 4.0 ? Gate::fail : gate(f);
        if (pending_time > 4.0) std::cout << "WORLD_SPAWNER flow 122: 4 s without stopping, nothing opens\n";
        if (g != Gate::wait) {
            pending = false;
            if (g == Gate::pass) {
                gate_passed = true;
                std::cout << (menu.open_object_dropper() ? "WORLD_SPAWNER PushState(55)\n" : "WORLD_SPAWNER objectdropper movie unavailable\n");
            }
        }
    }
    const bool open = menu.object_dropper_open();
    if (open && !entered) {
        if (!gate_passed) { // opened without flow 122 (--menu-screen ObjectDropper, a test hook): closed, then the flow decides
            if (!pending) {
                std::cout << "WORLD_SPAWNER opened outside flow 122: closed, flow 122 started\n";
                menu.toggle();
                request_entry();
            }
            return;
        }
        gate_passed = false;
        enter(menu, f);
    }
    if (!open && entered) leave(menu);
    if (!entered) return;
    if (std::exchange(exit_request, false)) { menu.toggle(); return; } // B: LoadScreen(6, PopState): the spawner leaves the stack

    // The GodHand at TU3's 60 Hz (every speed is per tick); the .repeat pulses of the frames between two ticks are kept for the tick.
    // 0x8288C310 mode 2 (RECOVERED): yaw about world up (Rotate_Right - Rotate_Left) or pitch about the camera-right axis snapped to
    // the item (cursor+176; Rotate_Up - Rotate_Down), the larger wins, 0.04 rad per tick at full deflection (objectdropper
    // 32D332B6A37CB956); G+6000 is 0 here (G.Enter clears it, 825C9580 runs only in state 53), so nothing locks the pitch.
    auto in = park_editor::read_input(f.pad, f.dt);
    if (m.fe_mode == 2) in = {};         // the catalogue: the D-pad / stick browse its lists
    pulses.simple_move_left |= in.simple_move_left; pulses.simple_move_right |= in.simple_move_right;
    pulses.simple_move_forward |= in.simple_move_forward; pulses.simple_move_back |= in.simple_move_back;
    pulses.simple_elevate_up |= in.simple_elevate_up; pulses.simple_elevate_down |= in.simple_elevate_down;
    pulses.simple_rotate_left |= in.simple_rotate_left; pulses.simple_rotate_right |= in.simple_rotate_right;
    tick_clock = std::min(tick_clock + f.dt, 4.0 / 60.0);
    while (tick_clock >= 1.0 / 60.0) {
        tick_clock -= 1.0 / 60.0;
        auto t = in;
        t.simple_move_left = pulses.simple_move_left; t.simple_move_right = pulses.simple_move_right;
        t.simple_move_forward = pulses.simple_move_forward; t.simple_move_back = pulses.simple_move_back;
        t.simple_elevate_up = pulses.simple_elevate_up; t.simple_elevate_down = pulses.simple_elevate_down;
        t.simple_rotate_left = pulses.simple_rotate_left; t.simple_rotate_right = pulses.simple_rotate_right;
        pulses = {};
        hand->tick(t);
    }
    if (trace) park_editor::trace_controls("WORLD_SPAWNER", *hand);
    if (hand->active()) { // 0x8288DF10 (RECOVERED): while the GodHand runs the view is its camera (mailbox +48..+96 -> SetICEMatrix)
        const auto& cam = hand->camera();
        auto v = viewer.camera();
        v.position = {cam.eye[0], cam.eye[1], cam.eye[2]};
        v.look_at({cam.eye[0] + cam.z_axis[0], cam.eye[1] + cam.z_axis[1], cam.eye[2] + cam.z_axis[2]});
        viewer.set_gameplay_camera(v);
    }
    if (hand->active()) m.preview_tick(); // OnUpdate 825C6058: S+60 == 2 and G+6014 -> 825D15C8 (the catalogue preview)
    { // diagnostics: the hovered prop (the object provider's pick from the eye along the camera Z)
        static std::optional<sa::GodHandHandle> logged;
        const auto now = hand->hover() ? std::optional<sa::GodHandHandle>(hand->hover()->handle) : std::nullopt;
        if (now != logged) {
            logged = now;
            const auto live = hooks.live ? hooks.live() : std::vector<Prop>{};
            const auto& c = hand->cursor_position();
            const auto k = now ? static_cast<std::size_t>(*now - kLiveHandle) : live.size();
            std::cout << "WORLD_SPAWNER hover " << (k < live.size() ? live[k].name : std::string("none")) << " (cursor " << c[0] << ',' << c[1] << ',' << c[2] << ")\n";
        }
    }
    // OnUpdate 825C6058, mode 1: SetState(hover ? 17 ShowSelection : 16 HideSelection) (sent on change here)
    if (m.fe_mode == 1 && m.send_state) {
        const int s = hand->hover() ? 17 : 16;
        if (s != shown_selection) { shown_selection = s; m.send_state(s); }
    } else shown_selection = -1;
    { // the Feng Shui bars for the movie: 0x8288F1B8 over 0x8288F048's candidate list (RECOVERED, research/park_editor/remaining.md
      // 1.7): G+5965 set (825C7480 entering the catalogue, stb at 0x825C76AC; 0 leaving it at 0x825C7530) -> { Cm+32 } when Cm+32 != 0
      // and 8287F178 (its model set streamed): the catalogue's last requested item (825D1480, ParkEditModel::stream_asset, never
      // cleared); clear -> while G is active and holds (G+6013, C+0) the held records (8288D840) whose byte +104 is set (the new
      // ones: a catalogue spawn or a clone, not a picked-up prop; I). I: 8287F178 is true at once (the port's models load
      // synchronously). Recomputed when the list or the placed props change.
        static std::vector<std::string> names_shown;
        static std::size_t props_shown = ~std::size_t{0};
        static int switch_shown = -1;
        std::vector<std::string> names;
        const bool catalogue = hand->catalogue_budget();
        if (catalogue) {
            if (m.stream_asset.starts_with("dmo:") && item_named(m.stream_asset.substr(4))) names.push_back(m.stream_asset.substr(4));
        } else if (hand->active() && hand->holding()) {
            for (const auto& i : hand->held_items()) if (const auto fr = fresh.find(i.handle); fr != fresh.end() && !fr->second.picked) names.push_back(fr->second.name);
        }
        const auto count = hooks.live ? hooks.live().size() : 0;
        if (names != names_shown || count != props_shown || switch_shown != int(catalogue)) {
            names_shown = names;
            props_shown = count;
            switch_shown = int(catalogue);
            const auto b = compute_budget(names);
            m.terrain_bar = b.terrain_bar();
            m.smackable_bar = b.smackable_bar();
            m.feng_shui_warning = b.warning;
            std::cout << "WORLD_SPAWNER Feng Shui bars (0x8288F1B8): terrain " << b.bar_4c << " + " << b.bar_50 << ", props " << b.bar_54 << " + " << b.bar_58
                      << ", candidates " << (catalogue ? "G+5965: the catalogue item " + m.stream_asset : std::string("the held new items")) << " (" << names.size() << ")\n";
        }
    }
    // The held DMO's item state (cLivingWorldPresEntity::Update 0x827C1188, research/park_editor/remaining.md 6.2.2, R) and the frame's
    // item constants. In state 55 the validity colouring (cursor+12, 8288DBC8's first argument) is never set: free cam (0, 0), the
    // catalogue (0, 0), manipulate (0, 1) (825C7480, R), so the hovered prop stays in state 0 (no mark: the movie's ShowSelection only)
    // and the held one is 1 (valid) / 5 (refused) / 3 / 4 (the catalogue preview). The DMO switch: 1 `highlight` with i_vtx_params =
    // selection[1]; 5 without RenderMan+0x34786 `highlight` with selection[3] (red; 0x14D5E4F4 only with the flag); 3 `foreground`; 4
    // 0x1202B885 (`foreground` + stencil 128, which the masked FE blur leaves sharp). I: RenderMan+0x34786 (the `skatepark` flag) is clear
    // in the open world (no writer found: lis / ori 0x34786 and displacement scans of the image, pe-ui9; 827FDAE8 clears it).
    const int held_state = hand->held_state();
    const int technique = static_cast<int>(held_state == 5 ? park_session::ItemTechnique::highlight : park_session::technique_of_state(held_state));
    {
        const auto& tc = hand->tuning().selection_colours; // skatepark_presentation/selection (db.big)
        const auto colour = [&](std::size_t i) { return i < tc.size() ? tc[i] : park_editor::selection_colours[std::min<std::size_t>(i, 4)]; };
        static std::array<float, 4> outline_register = colour(0); // RenderMan+0xE00: selection[0] for state 2 (not reached in 55)
        if (held_state == 2) outline_register = colour(0);
        skate3::render::FrameParams::ParkItems items;
        const auto h = colour(held_state == 5 ? 3 : 1);
        items.highlight = {h[0], h[1], h[2], 0.f};
        items.outline = hand->validity_colouring() && park_editor::edge_width.has_value();
        items.outline_colour = outline_register;
        items.edge_pixels = park_editor::edge_width.value_or(0.f);
        items.skatepark = false; // RenderMan+0x34786 clear (I, above): the DMOs' `default` program
        // The FE blur: 825C7480 SetMode 2 calls 0x8288DB00(1) as the park's 825CC4F8 does (FE +461 with the reset, mailbox +300 ->
        // 8288DF10 -> RenderMan+0xDDE -> PostFX 0x827F7270 hBlurMasked / vBlurMasked): the world behind the catalogue blurred and tinted,
        // the state-4 preview sharp. Same ramp as state 53 (park_editor::fe_blur_tick).
        items.blur = park_editor::fe_blur_tick(hand->preview(), f.dt);
        viewer.set_park_items(items);
    }
    // 0x8277F838 (RenderMan 0x827FF7D0 after PostFX::End, remaining.md 6.4): the axis gizmo of the spawner's GodHand (mode 2: the
    // rotate tori; the spawner has no lock-axis mode 3), in its own pass after the post effects (not the mission host's ribbon list).
    viewer.set_park_gizmo(park_editor::gizmo(*hand));
    // The held prop drawn at its displayed transform (the GodHand's held copy; not solid)
    std::optional<Prop> want;
    const auto held = hand->held_items();
    if (!held.empty()) if (const auto fr = fresh.find(held.front().handle); fr != fresh.end()) want = prop_of(fr->second.name, held.front().rows);
    const auto differs = [](const std::optional<Prop>& a, const std::optional<Prop>& b) {
        if (a.has_value() != b.has_value()) return true;
        if (!a) return false;
        float tilt = 0.f;
        const auto ra = rotation_of(*a), rb = rotation_of(*b);
        for (std::size_t i = 0; i < 3; ++i) for (std::size_t k = 0; k < 3; ++k) tilt += std::fabs(ra[i][k] - rb[i][k]);
        return a->name != b->name || std::fabs(a->at[0] - b->at[0]) + std::fabs(a->at[1] - b->at[1]) + std::fabs(a->at[2] - b->at[2]) + std::fabs(a->yaw - b->yaw) + tilt > 1e-3f;
    };
    if ((differs(want, shown_preview) || (want && technique != shown_technique)) && hooks.preview) {
        hooks.preview(want, want ? technique : 0);
        if (want && technique != shown_technique)
            std::cout << "WORLD_SPAWNER held " << want->name << ": item state " << held_state << " -> technique " << technique << " (0x827C1188)\n";
        shown_preview = want;
        shown_technique = want ? technique : 0;
    }
    // The held prop is marked by its item-state technique (above), the hovered one by nothing (state 0 in 55). PROVISIONAL: the cursor
    // point (the camera is fixed, so the movie's reticle does not mark it), shown when the reticle would be (IsCursorVisible =
    // mailbox +112: nothing held), so it does not cross the held prop or the catalogue preview.
    if (!hand->cursor_visible()) return;
    auto& dd = viewer.draw();
    const auto& c = hand->cursor_position();
    dd.point({c[0], c[1], c[2]}, 0.3f, skate3::render::debug_colour::yellow);
}

// ---- SKATER.P: DynamicObjectsBackEnd::Data v4 (group 1CF68BAE, leaf 42159EA4; 82510698 / 82510520, entry_exit.md 5.9) ----
// The leaf is the LWDynamicObjectLocatorMan persistence table: a record per WORLD object (a streamed locator with persistence) that
// moved: +0 quaternion + position (current), +32 / +48 the locator's initial stream transform, +64 locator id, +72 model id, +80
// attachment time, +96 priority, +100 safety, +104 the world (sGameInfo.worldFile +28; 82C4F9D8 recreates a world's locators from its
// records when that world loads, 826C1618). Which objects (RECOVERED, entry_exit.md 5.16): a DMO spawned by the spawner from the
// catalogue (or cloned) carries the null asset id, so it is never in the table: it lives until Reset All (82884100) or the world's
// unload (828A2A08 -> 82883D48 despawns the DmoSimManager's spawns; the table itself is kept) and is not saved. A world object keeps its
// locator through pick-up / commit, and its record follows it. The port has no streamed world DMOs: the records of catalogue DMOs inside
// this map's collision bounds (HOST: TU3 compares +104 with the world) are restored as props carrying the record's locator id; persist()
// rewrites those records with the prop's transform (the record's other fields as read; byte for byte while the prop is unmoved) and
// keeps every other record as read. When (RECOVERED, entry_exit.md 5.14): SaveData 82510698 runs in every profile save and writes the
// table as it is, which LWDynamicObjectMan::UpdateTransforms 82C49958 refreshes every frame from each live object's current transform
// (UpdateObjectPersistentData 82C50950). The host: persist() runs from ProfileSave's before-write hook (main.cpp).
inline std::map<std::string, std::array<float, 6>> map_bounds; // stem -> the static collision's AABB
inline std::map<std::string, std::array<std::uint8_t, 112>> known_records;
inline std::set<std::string> restored;
inline std::string record_key(const Prop& p) {
    char b[260];
    const auto r = rotation_of(p);
    std::snprintf(b, sizeof b, "%s|%.3f|%.3f|%.3f|%.4f|%.4f|%.4f|%.4f", p.name.c_str(), p.at[0], p.at[1], p.at[2], p.yaw, r[1][0], r[1][1], r[1][2]);
    return b;
}
inline bool inside(const std::array<float, 6>& b, const std::array<float, 4>& p) {
    return p[0] >= b[0] - 1.f && p[0] <= b[3] + 1.f && p[1] >= b[1] - 50.f && p[1] <= b[4] + 50.f && p[2] >= b[2] - 1.f && p[2] <= b[5] + 1.f;
}
inline bool catalogue_model(std::uint64_t model) {
    if (catalog) for (const auto& c : *catalog) if (c.arena_id == model) return true;
    return false;
}
// ==== world DMOs ==== every persistence record's transform by locator id (any model, any world): AddLocatorsForStreamedLocatorChunk
// 82C4F228 replaces a streamed locator's transform with its record's (tPersistentLocatorData mTransform: quaternion + position).
inline std::map<std::uint64_t, sa::ParkRows> record_transforms() {
    std::map<std::uint64_t, sa::ParkRows> out;
    auto& profile = PauseMenuHost::profile_save();
    if (profile.path().empty()) return out;
    const auto* leaf = profile.leaf(sa::save_tag::dynamic_objects_group, sa::kSaveDynamicObjectsTag);
    if (!leaf || leaf->tuples.empty()) return out;
    try {
        const auto s = sa::decode_save_dynamic_objects(*leaf);
        for (const auto& raw : s.locators) {
            const auto l = sa::read_dynamic_locator(raw);
            const auto r = sa::park_piece_rotation(l.rotation);
            out[l.locator_id] = sa::ParkRows{{r[0], r[1], r[2], {l.position[0], l.position[1], l.position[2]}}};
        }
    } catch (const std::exception& e) { std::cout << "WORLD_DMOS SKATER.P DynamicObjectsBackEnd::Data unreadable: " << e.what() << '\n'; }
    return out;
}
// Read once per map per process (in-place reloads keep the live list): the records of catalogue DMOs inside this map. nullopt when
// the profile has none (the host's layout file stays the source).
inline std::optional<std::vector<Prop>> restore(const std::string& stem, const skate3::CollisionWorld& world, const std::vector<sa::DropperCatalogItem>& items) {
    catalog = &items;
    if (!map_bounds.count(stem)) {
        std::array<float, 6> b{1e30f, 1e30f, 1e30f, -1e30f, -1e30f, -1e30f};
        const auto& tris = world.asset().triangles;
        for (std::size_t t = 0; t < world.static_count() && t < tris.size(); ++t)
            for (const auto& p : tris[t].points) {
                b[0] = std::min(b[0], p.x); b[1] = std::min(b[1], p.y); b[2] = std::min(b[2], p.z);
                b[3] = std::max(b[3], p.x); b[4] = std::max(b[4], p.y); b[5] = std::max(b[5], p.z);
            }
        map_bounds[stem] = b;
    }
    if (!restored.insert(stem).second) return std::nullopt;
    auto& profile = PauseMenuHost::profile_save();
    if (profile.path().empty()) return std::nullopt;
    const auto* leaf = profile.leaf(sa::save_tag::dynamic_objects_group, sa::kSaveDynamicObjectsTag);
    if (!leaf || leaf->tuples.empty()) return std::nullopt;
    sa::SaveDynamicObjects s;
    try { s = sa::decode_save_dynamic_objects(*leaf); }
    catch (const std::exception& e) { std::cout << "WORLD_SPAWNER SKATER.P DynamicObjectsBackEnd::Data unreadable: " << e.what() << '\n'; return std::nullopt; }
    std::vector<Prop> out;
    const auto& b = map_bounds[stem];
    for (const auto& raw : s.locators) {
        const auto l = sa::read_dynamic_locator(raw);
        const sa::DropperCatalogItem* item = nullptr;
        for (const auto& c : items) if (c.arena_id == l.model_id) { item = &c; break; }
        if (!item || !inside(b, l.position)) continue;
        const auto r = sa::park_piece_rotation(l.rotation);
        auto p = prop_of(item->name, sa::ParkRows{{r[0], r[1], r[2], {l.position[0], l.position[1], l.position[2]}}});
        p.locator = l.locator_id; // the world object's locator (82C4F9D8 recreates it at the record's transform)
        known_records[record_key(p)] = raw;
        std::cout << "WORLD_SPAWNER restored " << p.name << " origin " << l.position[0] << ',' << l.position[1] << ',' << l.position[2] << " up " << r[1][0] << ',' << r[1][1] << ','
                  << r[1][2] << '\n';
        out.push_back(p);
    }
    std::cout << "WORLD_SPAWNER SKATER.P DynamicObjectsBackEnd::Data: " << s.locators.size() << " records, " << out.size() << " placed props in " << stem << '\n';
    if (out.empty()) return std::nullopt;
    return out;
}
// DynamicObjectsBackEnd::SaveData for one map into `profile` (the profile save being written): marks it dirty when the records changed.
inline void persist(sa::ProfileSave& profile, const std::string& stem, const std::vector<Prop>& props) {
    const auto b = map_bounds.find(stem);
    if (profile.path().empty() || b == map_bounds.end() || !catalog) return; // not an open-world map / no profile
    auto& leaf = profile.ensure_component(sa::save_tag::dynamic_objects_group, sa::kSaveDynamicObjectsTag, 4);
    sa::SaveDynamicObjects s;
    if (!leaf.tuples.empty()) try { s = sa::decode_save_dynamic_objects(leaf); }
    catch (const std::exception& e) { std::cout << "WORLD_SPAWNER props not saved (DynamicObjectsBackEnd::Data unreadable: " << e.what() << ")\n"; return; }
    // 82C50950 per live object: a locator id equal to the null id is skipped; else the record of that id gets the object's current
    // transform (SetLocatorPersistenceData; SetTransform + safety). The other records stay as they are (only the live objects' update).
    std::size_t updated = 0, spawned = 0;
    for (const auto& p : props) if (p.locator == 0) ++spawned;
    for (auto& raw : s.locators) {
        auto l = sa::read_dynamic_locator(raw);
        if (!catalogue_model(l.model_id) || !inside(b->second, l.position)) continue; // another map's / a living-world record: as read
        const Prop* live = nullptr;
        for (const auto& p : props) if (p.locator != 0 && p.locator == l.locator_id) { live = &p; break; }
        // a deleted world object: no live object updates its record any more (82C50950 runs per live object), so it holds the last
        // transform it had alive (R, 5.17 above: 828839A0 / 82C50748 do not touch the table)
        if (const auto r = removed_world_objects.find(l.locator_id); !live && r != removed_world_objects.end() && r->second.stem == stem) live = &r->second.last_alive;
        if (!live) continue; // its object is not live in this process: the record as read
        if (const auto k = known_records.find(record_key(*live)); k != known_records.end() && k->second == raw) continue; // unmoved: byte for byte
        const auto rows = rows_of(*live);
        l.rotation = quaternion_of(rotation_of(*live)); // park_piece_rotation's inverse (a yaw: (0, sin(yaw / 2), 0, cos(yaw / 2)))
        l.position = {rows[3][0], rows[3][1], rows[3][2], 1.f};
        sa::write_dynamic_locator(l, raw);
        ++updated;
        std::cout << "WORLD_SPAWNER record " << live->name << " locator " << std::hex << l.locator_id << std::dec << " origin " << l.position[0] << ',' << l.position[1] << ','
                  << l.position[2] << " up " << rows[1][0] << ',' << rows[1][1] << ',' << rows[1][2] << (live->body ? " (a DMO pool body)" : "")
                  << (removed_world_objects.count(l.locator_id) && removed_world_objects.at(l.locator_id).stem == stem && &removed_world_objects.at(l.locator_id).last_alive == live
                          ? " (deleted: its last transform alive, 828839A0 leaves the record)" : "")
                  << '\n';
    }
    if (spawned)
        std::cout << "WORLD_SPAWNER " << spawned << " spawned props of " << stem << " not saved (the null locator id: 828827C0 / 82883258 -> 82883828; 82C50950 skips them)\n";
    const auto before = leaf.tuples;
    s.tuples = std::numeric_limits<std::size_t>::max(); // every field
    sa::encode_save_dynamic_objects(s, leaf);
    if (leaf.tuples == before) return;
    profile.mark_dirty();
    std::cout << "WORLD_SPAWNER saved " << updated << " moved world objects of " << stem << " to SKATER.P DynamicObjectsBackEnd::Data v4 (" << s.locators.size()
              << " records; the profile save 82510698)\n";
}

// ==== cheat codes ==== "streetsweeper" (0x82656198 case 4 -> DynamicObjectsBackEnd vt+0x14 = ResetAllDynamicObjects 0x82510850): the
// LW dynamic-object locator manager empties its persistence queue and table (82C58858), destroys every locator (RemoveAllLocators
// 82C4F520 -> DestroyLocator) and recreates the streamed ones (RecreateStreamedLocators 82C4F978: 82C4F1A0(chunk, 0, 1, 1, 0) per
// loaded locator chunk), so every moved, knocked or deleted WORLD object is back where the map placed it and has no record; the
// cheat's profile save then writes the emptied table (SaveData 82510698). Not touched (I): the spawner's catalogue / cloned DMOs (the
// null locator id: the DmoSimManager's set, never a locator; their own reset is 82884100 above). The port has no streamed world DMOs:
// its world objects are the props restored from SKATER.P records (locator != 0), so each goes back to its record's initial stream
// transform (+32 / +48), a deleted one comes back there too, and the leaf's records are dropped.
inline void reset_world_objects(sa::ProfileSave& profile) {
    std::map<std::uint64_t, sa::SaveDynamicLocator> records;
    std::size_t cleared = 0;
    if (!profile.path().empty())
        if (const auto* leaf = profile.leaf(sa::save_tag::dynamic_objects_group, sa::kSaveDynamicObjectsTag); leaf && !leaf->tuples.empty()) try {
            auto s = sa::decode_save_dynamic_objects(*leaf);
            for (const auto& raw : s.locators) { const auto l = sa::read_dynamic_locator(raw); records[l.locator_id] = l; }
            cleared = s.locators.size();
            s.locators.clear();
            s.tuples = std::numeric_limits<std::size_t>::max(); // every field (the tick as read)
            sa::encode_save_dynamic_objects(s, profile.ensure_component(sa::save_tag::dynamic_objects_group, sa::kSaveDynamicObjectsTag, 4));
            profile.mark_dirty();
        } catch (const std::exception& e) { std::cout << "CHEAT streetsweeper: DynamicObjectsBackEnd::Data unreadable (" << e.what() << "), records kept\n"; }
    known_records.clear();
    const auto initial = [&](const Prop& p) -> std::optional<Prop> {
        const auto r = records.find(p.locator);
        if (r == records.end()) return std::nullopt;
        const auto& l = r->second;
        const auto rows = sa::park_piece_rotation(l.initial_rotation);
        auto q = prop_of(p.name, sa::ParkRows{{rows[0], rows[1], rows[2], {l.initial_position[0], l.initial_position[1], l.initial_position[2]}}});
        q.locator = p.locator; // RecreateStreamedLocators: the same locator, no persistence record
        return q;
    };
    auto live = hooks.live ? hooks.live() : std::vector<Prop>{};
    std::size_t moved = 0, back = 0;
    float travel = 0.f, farthest = 0.f; // how far the objects went back (the log)
    for (auto& p : live)
        if (p.locator != 0)
            if (auto q = initial(p)) {
                const float d = std::hypot(q->at[0] - p.at[0], q->at[1] - p.at[1], q->at[2] - p.at[2]);
                travel += d; farthest = std::max(farthest, d);
                p = *q; ++moved;
            }
    for (auto it = removed_world_objects.begin(); it != removed_world_objects.end();) {
        if (it->second.stem != live_stem) { ++it; continue; }
        auto q = initial(it->second.last_alive);
        live.push_back(q ? *q : it->second.last_alive);
        ++back;
        it = removed_world_objects.erase(it);
    }
    // save: the host layout too (without records restore() falls back to it); SKATER.P is written by the cheat's profile save (main.cpp)
    if (hooks.set_live && (moved || back)) set_live(std::move(live), true);
    std::cout << "CHEAT streetsweeper: ResetAllDynamicObjects 0x82510850: " << cleared << " SKATER.P locator records cleared, " << moved
              << " world objects of " << (live_stem.empty() ? std::string("this map") : live_stem) << " back at their initial stream transform (mean "
              << (moved ? travel / static_cast<float>(moved) : 0.f) << " m, farthest " << farthest << " m), " << back
              << " deleted ones recreated; spawned DMOs (null locator) untouched\n";
}

} // namespace world_spawner
