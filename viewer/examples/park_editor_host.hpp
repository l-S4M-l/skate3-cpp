#pragma once
// ==== skate.Park editor ==== The deck viewer's side of TU3's park editor: the GodHand simulation (assets/park_godhand.hpp, port of
// 0x8288BAF0) over the live park (park_session.hpp), and the FE state's sim hooks (ParkEditModel::Sim). The item providers (TU3
// UCC::ObjectItemProvider / TerrainItemProvider, vtables 0x82315528 / 0x82315808) are the park's pieces and objects here.
// Labels: research/PARK_EDITOR.md. HOST parts are marked.
#include "park_session.hpp"
#include "skate3/assets/cas_sources.hpp"
#include "skate3/assets/apt_renderer.hpp"  // AptFontBinding (the ribbon labels' cFont data)
#include "skate3/assets/crossbar_menu.hpp" // FeBlur (the editor's FE blur ramp)
#include "skate3/assets/native_unlock_save.hpp"
#include "skate3/assets/park_budget.hpp"
#include "skate3/assets/park_godhand.hpp"
#include "skate3/assets/pause_submenus.hpp"
#include "skate3/viewer/debug_viewer.hpp"
#include <Windows.h>
#include <Xinput.h>
#include <bit>
#include <deque>
#include <set>

namespace park_editor {
namespace sa = skate3::assets;

inline std::unique_ptr<sa::GodHand> hand;
inline std::array<sa::GodHandTuning, 4> tunings{};
inline bool tuned = false;
inline std::set<sa::GodHandHandle> hidden;
// ==== career chain ==== the skate.Park tutorial scripts' editor controls (ObjectDropper / Terrain Lua natives, research/CAREER_CHAIN.md):
// Terrain.Lock / LockTerrainPiecesInVolume pieces cannot be picked up or deleted; ObjectDropper.SetCatalogFilter limits the catalogue
// to the listed models; ObjectDropper.SetCachedOrientation turns new catalogue items to a locator's axes. INFERRED semantics (the
// TU3 manager behind the bindings at 0x823237E0.. has no recovered symbols); cleared when a challenge ends.
inline std::set<sa::GodHandHandle> locked;
inline std::optional<std::set<std::uint64_t>> catalog_filter;
inline bool catalog_filter_dirty = false; // ==== career story ==== the host rebuilds the open catalogue (SetCatalogFilter acts live)
inline std::optional<std::array<std::array<float, 3>, 3>> cached_orientation;                    // pieces / objects held in the editor (drawn as the held copy instead)
struct NewItem { std::uint64_t recipe = 0; std::array<float, 3> tint{1, 1, 1}; bool terrain = true; };
inline std::map<sa::GodHandHandle, NewItem> fresh;           // held items that are not in the park yet (catalogue / clones)
inline sa::GodHandHandle next_fresh = 0x40000000u;
// Manipulate A with LT (825CA178, RECOVERED): the clone list C = 825C9780(.., 1, 1) = 8288D840 -> provider vt+76 over the HELD item
// (nothing is hovered while holding) = copies of the held records, collected before 8288D280 places them; then 8288D1F0(G, C, 1)
// holds the copies at the same matrices. The port keeps what the last place committed and copies it (same result).
struct Committed { NewItem item; int kind = 1; sa::ParkRows rows{}; };
inline std::vector<Committed> last_committed;
// A history entry: 82516E18 keeps the saved park block and 82517260 / 82517528 load it back through 82514318 (the park loader),
// so the teleporter slots (block E) come back with the pieces and objects.
struct Snapshot { std::vector<sa::ParkPiece> pieces; std::vector<sa::ParkObject> objects; std::vector<std::uint8_t> teleporters; };
inline std::deque<Snapshot> undo, redo;                     // P1+600 history: 82516F10 push (6 deep), 82517260 back, 82517528 forward
inline std::vector<std::pair<std::uint64_t, std::pair<sa::ParkRows, std::array<float, 3>>>> clipboard; // E+400 (copy / paste)
inline std::vector<std::array<float, 4>> palette;            // skatepark_presentation tint, attribute 0x40A28477 (64 colours)
inline std::map<std::uint64_t, std::array<float, 6>> model_bounds; // arena -> local AABB of the palette model
inline std::function<void(bool collision)> rebuild;          // the host's dynamic geometry / collision upload (dropper_live::rebuild)
inline sa::ParkEditModel styles;                              // the visual types (park_session::visual_types) for style lookups
inline std::optional<std::uint32_t> spawner_serial; // TM+0x3B58: the start marker piece AddPiece'd at entry (0x825C79E0 step 7)
inline bool is_spawner(sa::GodHandHandle h) { return spawner_serial && h == *spawner_serial; } // item vt+88 0x8287E390 = !this
// skatepark_presentation `selection` (collection 8716CAC581434D8D, remaining.md 6.2): [0] D6FCB5BC06496E85 valid (state 2),
// [1] 89ED956F70FD3D33 held without check (1), [2] 68D93199C308D602, [3] 911768CAC046237A invalid (5), [4] B615F65272C68A0C.
inline std::array<std::array<float, 4>, 5> selection_colours{{{0.216f, 0.647f, 1.f, 1.f}, {0.031f, 0.063f, 0.063f, 1.f}, {1, 1, 1, 1}, {1, 0, 0, 1}, {1, 1, 1, 1}}};
// post_fx `edgedetect` (key 1F0B7FFA03E83033, PostFX+0xBA0 in TU3 PostFX init 827EB510) field E5E6683FC59F2177: the edge offset in
// target pixels of postfx_edgedetectstencilPS (0x827F7928: f_EdgeOffset = value / target size). db.big holds 2.0. No value, no outline.
inline std::optional<float> edge_width;
// skatepark_presentation `axis` (collection 1049CF248DC205EF): [0] 598BAB26F7E37624 light blue, [1] 3C8F20DA377C1264 dark blue, the
// axis gizmo's colours (0x8277F838 reads both from TheSkateParkPresentationManager +88); read from db.big into the GodHand tuning
// (load_godhand_tunings `axis`); these are db.big's values for a tuning without them.
inline std::array<std::array<float, 4>, 2> axis_colours{{{0.2156862f, 0.6470588f, 1.f, 1.f}, {0.0569914f, 0.2604166f, 0.4166667f, 1.f}}};

// ---- the axis gizmo (research/park_editor/remaining.md 6.4, RECOVERED: render thread 0x8277F838 from RenderMan 0x827FF7D0) ----
// TheSkateParkPresentationManager (Sk8AppMan::InitApp 0x826D5340: 0x68 bytes, ctor 0x8277F340 -> 0x82780210) keeps a torus table
// (+56 "TorusVertsSrc", +64 = 80 rings, +68 = 8 sides): vertex (i, j) = (cos u * r, sin u * r, sin v * 0.01, 0) with u = i * 2pi *
// 0.0125, v = j * 2pi * 0.125, r = cos v * 0.01 + 1 (2pi = flt_830BD440, copied from 0x821647F0 by the static initializer 0x82F82670).
// While the GodHand runs (mailbox +40, set by the render side 0x8288DF10 from G.Enter's +41), camera index 5 (the GodHand camera),
// depth state 0x83067B48 (z test LESSEQUAL, z write) and blend 0x83068094, Sk8::Render::SimpleDraw::Draw_QuadList draws:
//  * mode 2 (mailbox +144): three tori of radius s = max(largest lane of the held vt+20 size, 1.0) (0x8288E0B0) at the cursor
//    (mailbox +128) about normalize(cursor+176) in axis[0], normalize(cursor+192) in axis[1] and world up in axis[1] (0x827803A8:
//    Matrix44FromLookAtUpEyePos(axis, up (0.03, 0.999, 0.03), eye 0) scaled by s; quad (i, k) = the table's (i, k), (i+1, k),
//    (i+1, k+1), (i, k+1), rings and sides wrapping, w = 1);
//  * mode 3 (mailbox +192 / +193): two bars of length L = 4.0 * s (0x8277FE60: 4 quads, a square tube of half-width 0.1 at
//    corners k * 2pi * 0.25 about its axis, from z 0 to L of Matrix44FromLookAtUpEyePos(axis * L, up, eye 0)), starting at
//    cursor - axis * L / 2.0: along normalize(cursor+160) with up (0, 1, 0), along normalize(cursor+144) with up (0, 0, 1), both
//    in axis[1].
// The port draws them at the end of its scene pass (`gizmo` -> DebugViewer::set_park_gizmo -> FrameParams::park_gizmo,
// renderer/src/vk_renderer.cpp), as TU3 draws them into the scene render target before the post effects ("PostFX::End" 827EDDB8 is the
// scene target's Begin + clear; remaining.md 6.4): z test + z write, alpha blend, no culling, the white texture (I: SimpleDraw's
// shader as the ribbon shader with white), in states 53 and 55 (the GodHand
// of either; the mission host's ribbon list is not touched). INFERRED: an up vector parallel to the axis leaves
// Matrix44FromLookAtUpEyePos without an x axis (TU3: NaN vertices); the port skips that shape.
inline void append_gizmo(const sa::GodHand& g, std::vector<skate3::render::RibbonVertex>& out, std::vector<skate3::render::RibbonBatch>& batches) {
    using V = sa::GodHandVec3;
    const int mode = g.mode();
    if (!g.active() || (mode != 2 && mode != 3)) return;
    const auto sub = [](const V& a, const V& b) { return V{a[0] - b[0], a[1] - b[1], a[2] - b[2]}; };
    const auto mul = [](const V& a, float s) { return V{a[0] * s, a[1] * s, a[2] * s}; };
    const auto cross = [](const V& a, const V& b) { return V{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; };
    const auto length = [](const V& a) { return std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]); };
    const auto normalised = [&](const V& a) -> std::optional<V> { const float l = length(a); if (!(l > 0.f)) return std::nullopt; return mul(a, 1.f / l); };
    // rw Matrix44FromLookAtUpEyePos(lookAt, up, eye 0): z = normalize(lookAt), x = normalize(cross(up, z)), y = cross(z, x)
    const auto frame = [&](const V& look, const V& up) -> std::optional<std::array<V, 3>> {
        const auto z = normalised(look);
        if (!z) return std::nullopt;
        const auto x = normalised(cross(up, *z));
        if (!x) return std::nullopt;
        return std::array<V, 3>{*x, cross(*z, *x), *z};
    };
    const auto first = static_cast<std::uint32_t>(out.size());
    const auto quad = [&](const std::array<V, 4>& q, const std::array<float, 4>& c) { // Draw_QuadList: two triangles per quad
        for (const int k : {0, 1, 2, 0, 2, 3}) {
            skate3::render::RibbonVertex v;
            for (int a = 0; a < 3; ++a) v.position[a] = q[static_cast<std::size_t>(k)][a];
            for (int a = 0; a < 4; ++a) v.colour[a] = c[static_cast<std::size_t>(a)];
            v.texture = 0xFFFFFFFFu; // the white UI texture (the ribbon shader samples images[texture + 1])
            out.push_back(v);
        }
    };
    const auto& tc = g.tuning().axis_colours;
    const std::array<std::array<float, 4>, 2> colours{tc.size() > 0 ? tc[0] : axis_colours[0], tc.size() > 1 ? tc[1] : axis_colours[1]};
    const V size = g.held_size();
    const float s = std::max(std::max(std::max(size[0], size[1]), size[2]), 1.0f); // 0x8288E0B0: mailbox +288, at least 1.0
    const V at = g.cursor_position();
    if (mode == 2) {
        static const std::vector<V> torus = [] { // 0x82780210
            std::vector<V> t;
            const float two_pi = 6.2831855f, du = two_pi * 0.0125f, dv = two_pi * 0.125f;
            for (unsigned i = 0; i < 80; ++i) {
                const float u = static_cast<float>(i) * du;
                for (unsigned j = 0; j < 8; ++j) {
                    const float v = static_cast<float>(j) * dv;
                    const double dvd = v, dud = u; // the CRT cos / sin on doubles, rounded (frsp)
                    const float r = std::fma(static_cast<float>(std::cos(dvd)), 0.01f, 1.0f); // fmadds f25 = cos v * 0.01 + 1.0
                    t.push_back({static_cast<float>(std::cos(dud)) * r, static_cast<float>(std::sin(dud)) * r, static_cast<float>(std::sin(dvd)) * 0.01f});
                }
            }
            return t;
        }();
        const auto ring = [&](const V& axis, const std::array<float, 4>& c) { // 0x827803A8
            const auto m = frame(axis, V{0.03f, 0.999f, 0.03f});
            if (!m) return;
            const auto point = [&](const V& p) {
                V w = at;
                for (int a = 0; a < 3; ++a) w[a] += s * (p[0] * (*m)[0][a] + p[1] * (*m)[1][a] + p[2] * (*m)[2][a]);
                return w;
            };
            for (unsigned i = 0; i < 80; ++i) {
                const unsigned n = (i + 1) % 80;
                for (unsigned k = 0; k < 8; ++k) {
                    const unsigned k1 = (k + 1) % 8;
                    quad({point(torus[i * 8 + k]), point(torus[n * 8 + k]), point(torus[n * 8 + k1]), point(torus[i * 8 + k1])}, c);
                }
            }
        };
        if (const auto a = normalised(g.pitch_axis())) ring(*a, colours[0]);
        if (const auto a = normalised(g.rotate_forward_axis())) ring(*a, colours[1]);
        ring(V{0.f, 1.f, 0.f}, colours[1]);
    } else {
        // 0x8277FB70..FB80: lfs from 0x82257308 = 0x40800000 = 4.0 (round 14, read from the image and the IDA copy; the IDA name
        // `__real_40a14518` is a stale symbol from another build: 5.039684 was the name, not the value)
        const float len = s * 4.0f;
        const auto bar = [&](const V& axis_raw, const V& up) { // 0x8277FE60
            const auto axis = normalised(axis_raw);
            if (!axis) return;
            const auto m = frame(mul(*axis, len), up);
            if (!m) return;
            const V start = sub(at, mul(mul(*axis, len), 1.f / 2.0f)); // ROPA::cv_Gravity = 2.0 (vrefp)
            const auto point = [&](float x, float y, float z) {
                V w = start;
                for (int a = 0; a < 3; ++a) w[a] += x * (*m)[0][a] + y * (*m)[1][a] + z * (*m)[2][a];
                return w;
            };
            const float step = 6.2831855f * 0.25f, r = 0.1f; // kFreeSkateboardAngularDamping 0.25, kPedBlendCullThresh 0.1
            for (unsigned i = 0; i < 4; ++i) {
                const float a0 = static_cast<float>(i) * step, a1 = static_cast<float>((i + 1) & 3) * step;
                const float c0 = std::cos(a0) * r, s0 = std::sin(a0) * r, c1 = std::cos(a1) * r, s1 = std::sin(a1) * r;
                quad({point(c0, s0, 0.f), point(c1, s1, 0.f), point(c1, s1, len), point(c0, s0, len)}, colours[1]);
            }
        };
        bar(g.step_side_axis(), V{0.f, 1.f, 0.f});    // mailbox +193: +224 = cursor+160
        bar(g.step_forward_axis(), V{0.f, 0.f, 1.f}); // mailbox +192: +208 = cursor+144
    }
    if (out.size() > first) {
        skate3::render::RibbonBatch b;
        b.first_vertex = first;
        b.vertex_count = static_cast<std::uint32_t>(out.size()) - first;
        b.additive = false;
        b.wrapped = false;
        batches.push_back(b);
    }
}

// The gizmo's SimpleDraw triangle list for this frame (empty unless the GodHand is active in mode 2 / 3): the gizmo pass's input.
inline std::vector<skate3::render::RibbonVertex> gizmo(const sa::GodHand& g) {
    std::vector<skate3::render::RibbonVertex> out;
    std::vector<skate3::render::RibbonBatch> batches; // one batch: the pass draws the list whole
    append_gizmo(g, out, batches);
    return out;
}

// The editor's FE blur (TU3: the FE manager's ramp 825D8E68 over +461, which 0x8288DB00 = GodHand +6048 requests with the reset on a
// rising edge: per 30 Hz FE update radius +0.8 to 8, tint -15 to a floor), masked by 0x8288DF10 (mailbox +300 = +6048 ->
// RenderMan+0xDDE: hBlurMasked keeps the stencil-128 state-4 item sharp). One ramp for states 53 and 55 (TU3 has one FE manager);
// HOST: kept apart from the port's pause FE blur, which the dropper hides. `dt` = the frame time.
// The tint floor (RECOVERED, 825D8E68): 30 / 30 / 30 while Presentation+0x7FFC is set, else 90 / 85 / 81. Presentation+0x7FFC is
// the render mailbox +300 = GodHand+6048, the catalogue's UI mode, i.e. this very request: behind the catalogue the world goes
// down to 30 / 255 (the pause menu's blur stops at 90 / 85 / 81). Before 2026-11-13 the port left the flag clear here.
inline skate3::render::ScreenBlur fe_blur_tick(bool request, double dt) {
    static sa::FeBlur ramp;
    static double carry = 0.0;
    ramp.dark = request;
    ramp.request(request, true);
    carry = std::min(carry + dt, 16.0 / 30.0);
    while (carry >= 1.0 / 30.0) { carry -= 1.0 / 30.0; ramp.update(); }
    skate3::render::ScreenBlur blur;
    blur.enabled = ramp.enabled;
    blur.radius[0] = ramp.radius[0];
    blur.radius[1] = ramp.radius[1];
    for (int c = 0; c < 3; ++c) blur.tint[c] = static_cast<float>(ramp.tint[c]) / 255.f;
    blur.tint[3] = 0.f;
    blur.masked = request;
    return blur;
}

inline std::uint32_t selection_colour(std::size_t i) {
    const auto& c = selection_colours[std::min<std::size_t>(i, 4)];
    const auto b = [](float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.f, 1.f) * 255.f + 0.5f); };
    return skate3::render::debug_rgba(b(c[0]), b(c[1]), b(c[2]));
}

inline std::array<float, 6> bounds_of(const skate3::viewer::DebugViewer& viewer, std::uint64_t arena) {
    if (const auto it = model_bounds.find(arena); it != model_bounds.end()) return it->second;
    std::array<float, 6> b{1e9f, 1e9f, 1e9f, -1e9f, -1e9f, -1e9f};
    if (const auto* m = viewer.park_model(arena))
        for (const auto& v : m->geometry.vertices)
            for (int k = 0; k < 3; ++k) { b[k] = std::min(b[k], v.position[k]); b[k + 3] = std::max(b[k + 3], v.position[k]); }
    if (b[0] > b[3]) b = {-0.5f, 0.f, -0.5f, 0.5f, 1.f, 0.5f};
    return model_bounds[arena] = b;
}
inline sa::GodHandItem item_of(const skate3::viewer::DebugViewer& viewer, sa::GodHandHandle handle, int kind, std::uint64_t recipe, const sa::ParkRows& rows) {
    sa::GodHandItem item;
    item.handle = handle;
    item.kind = kind;
    item.rows = rows;
    auto b = bounds_of(viewer, park_session::arena_of(recipe));
    // A terrain item's vt+16 / vt+20 (0x8287E1A0: the bounds centre piece+0xB0, the extent piece+0xA0) come from the model's AABB
    // (modelData+0x40 / +0x50, piece ctor 0x82865108; park_validity.hpp: the RX2's 0x00EB000D object), not from render vertices: the
    // marker pieces (start marker, teleporters) have no render mesh but a 6 x 3 x 6 box, which the catalogue preview pose (828877A0)
    // and their location ribbons (0x82866AD8) use.
    if (const auto* r = park_session::recipe(recipe); r && r->terrain)
        if (const auto* vm = park_session::validity_model(park_session::arena_of(recipe)))
            if (vm->bounds_max[0] > vm->bounds_min[0] || vm->bounds_max[1] > vm->bounds_min[1] || vm->bounds_max[2] > vm->bounds_min[2])
                b = {vm->bounds_min[0], vm->bounds_min[1], vm->bounds_min[2], vm->bounds_max[0], vm->bounds_max[1], vm->bounds_max[2]};
    item.bounds_center = {0.5f * (b[0] + b[3]), 0.5f * (b[1] + b[4]), 0.5f * (b[2] + b[5])};
    item.bounds_size = {b[3] - b[0], b[4] - b[1], b[5] - b[2]};
    return item;
}
// The default tint of a piece placed from the catalogue: 0x828662B8 replaces a zero tint with palette[FPSCost or 0].
inline std::array<float, 3> default_tint(std::uint64_t recipe) {
    int index = 0;
    if (const auto* r = park_session::recipe(recipe)) index = std::max(0, r->fps_cost_value());
    if (palette.empty()) return {1, 1, 1};
    const auto& c = palette[static_cast<std::size_t>(index) % palette.size()];
    return {c[0], c[1], c[2]};
}
inline Snapshot current_snapshot() { return {park_session::park.pieces, park_session::park.objects, park_session::park.teleporters}; }
inline void snapshot() {
    undo.push_back(current_snapshot());
    while (undo.size() > 6) undo.pop_front();
    redo.clear();
}
// The park backend reset 0x82511688 (RECOVERED; from the world unload 0x828A2A08): 82516D20(P1+600) empties the history, so an
// undo never brings back another park's (or an unloaded world's) pieces. The port also runs it where a load replaces the park
// (My Parks, a world's template), and drops the clone source of the last place with it.
inline void reset_history() { undo.clear(); redo.clear(); last_committed.clear(); }
inline void apply(Snapshot s) {
    park_session::park.pieces = std::move(s.pieces);
    park_session::park.objects = std::move(s.objects);
    park_session::park.teleporters = std::move(s.teleporters);
    // The history outlives an editor session (OnEnter 0x825C79E0 does not clear it), but the port's start marker is a piece with a
    // new serial each session (place_spawner): a snapshot from an earlier session holds that session's marker, which is this
    // session's marker now (one per snapshot), so leave_editor still takes the park start from it and removes it.
    if (spawner_serial && !park_session::park.piece(*spawner_serial))
        if (const auto id = park_session::spawner_id())
            for (const auto& p : park_session::park.pieces)
                if (p.id == *id) { spawner_serial = p.serial; break; }
    hidden.clear();
    park_session::park.dirty = true;
    const bool now = park_session::request_collision(); // the fuserJob (park_session.hpp)
    if (rebuild) rebuild(now);
}
inline bool step(std::deque<Snapshot>& from, std::deque<Snapshot>& to) {
    if (from.empty()) return false;
    to.push_back(current_snapshot());
    auto s = std::move(from.back());
    from.pop_back();
    apply(std::move(s));
    if (hand && hand->group_selecting()) hand->begin_group_select(); // a picked group may hold pieces the step took away: it starts empty
    return true;
}
inline void restore_snapshot() { if (!undo.empty()) { auto s = std::move(undo.back()); undo.pop_back(); apply(std::move(s)); } }

// Feng Shui CanPlace 0x8288EF58: existing + new <= 1.0 for collision triangles (200000), pieces (748) and DMOs (47 / 48). The memory
// ratios (S1: model memory / VRAM costs, cost-db 0x82BF3B68) are not ported (PROVISIONAL: always within budget).
inline std::size_t piece_triangles(std::uint64_t recipe) {
    std::size_t n = 0;
    for (const auto& mesh : park_session::meshes_of(park_session::arena_of(recipe)))
        if (mesh.size() > 44) n += static_cast<std::size_t>(mesh[40]) << 24 | static_cast<std::size_t>(mesh[41]) << 16 | static_cast<std::size_t>(mesh[42]) << 8 | mesh[43];
    return n;
}
// The Feng Shui budget (research/park_editor/remaining.md 2, assets/park_budget.hpp): the TOC memory costs next to the newest recipe
// dbs, the recipes' asset lists and the world's memory limits, read once per world from the game data.
struct BudgetData { sa::ParkCostTable costs; sa::ParkRecipeAssets assets; sa::ParkMemoryLimits limits; std::string world; bool loaded = false; };
inline BudgetData budget_data;
inline void load_budget(const sa::AttribDatabase* db) {
    if (budget_data.loaded && budget_data.world == park_session::park_world) return;
    try {
        if (!budget_data.loaded) { budget_data.costs = sa::load_park_costs(park_session::archive_list()); budget_data.assets = sa::load_park_recipe_assets(park_session::archive_list()); }
        budget_data.limits = db ? sa::park_memory_limits(*db, park_session::park_world) : sa::ParkMemoryLimits{};
        budget_data.world = park_session::park_world;
        budget_data.loaded = true;
        std::cout << "PARK_EDITOR budget: " << budget_data.costs.static_toc.entries.size() << " / " << budget_data.costs.dynamic_toc.entries.size()
                  << " TOC costs, " << budget_data.assets.items.size() << " recipe asset lists, limits " << (budget_data.limits.main_bytes >> 20) << " / "
                  << (budget_data.limits.gfx_bytes >> 20) << " MB (" << park_session::park_world << ")\n";
    } catch (const std::exception& e) { std::cout << "PARK_EDITOR budget unavailable: " << e.what() << '\n'; }
}
// ParkBudgetInput over the park and `extra` (the new items: catalogue spawns / clones / pastes; a moved item costs nothing new).
inline sa::ParkBudget park_budget_of(const std::vector<std::uint64_t>& selection);
inline sa::ParkBudget park_budget(std::span<const sa::GodHandItem> extra, std::optional<bool> can_place_only = std::nullopt) {
    (void)can_place_only;
    std::vector<std::uint64_t> selection;
    for (const auto& i : extra) if (const auto f = fresh.find(i.handle); f != fresh.end()) selection.push_back(f->second.recipe);
    return park_budget_of(selection);
}
// The same over an explicit candidate list of recipe ids (0x8288F048's list).
inline sa::ParkBudget park_budget_of(const std::vector<std::uint64_t>& selection) {
    static std::vector<std::uint64_t> models;
    models.clear();
    std::uint32_t tris = 0;
    for (const auto& p : park_session::park.pieces) { models.push_back(p.id); tris += static_cast<std::uint32_t>(piece_triangles(p.id)); }
    for (const auto& o : park_session::park.objects) models.push_back(o.id);
    sa::ParkBudgetInput in;
    in.limits = budget_data.limits;
    in.park_models = models;
    in.selection = selection;
    in.dmo_count = static_cast<std::uint32_t>(park_session::park.objects.size());
    in.movable_dmo_models = 0; // PROVISIONAL: the DMO model map's movable entries (vt+176 == 0) are not modelled
    in.triangle_total = tris;
    in.piece_count = static_cast<std::uint32_t>(park_session::park.pieces.size());
    in.triangle_cost = [](std::uint64_t id) { return static_cast<std::uint32_t>(piece_triangles(id)); };
    return sa::compute_park_budget(budget_data.costs, budget_data.assets, in);
}
// CanPlace 0x8288EF58 for new items (spawn 0x8288EE08, clone, paste, place).
inline bool within_budget(std::span<const sa::GodHandItem> extra) {
    if (!budget_data.loaded) return true;
    bool any = false;
    for (const auto& i : extra) any |= fresh.count(i.handle) > 0;
    if (!any) return true; // nothing new
    return park_budget(extra).can_place;
}
// The bars of 0x8288F1B8 for this tick, recomputed only when the park or the candidate list changes. The candidates are 0x8288F048's
// (RECOVERED): G+5965 set (the catalogue) -> the catalogue's Cm+32 item (`catalogue_asset`, the model's arena id; 8287F178 is true at
// once here: the port's models load synchronously, I); clear -> the held items that are new (the record byte +104; the port: `fresh`
// items, I).
inline const sa::ParkBudget& tick_budget(const std::string& catalogue_asset = {}) {
    static sa::ParkBudget cached;
    static std::uint64_t key = ~0ull;
    std::uint64_t k = 1469598103934665603ull;
    const auto mix = [&](std::uint64_t v) { k = (k ^ v) * 1099511628211ull; };
    mix(park_session::park.pieces.size()); mix(park_session::park.objects.size());
    for (const auto& p : park_session::park.pieces) mix(p.id);
    std::vector<std::uint64_t> selection;
    if (hand && hand->catalogue_budget()) {
        mix(0x5965u);
        std::uint64_t arena = 0;
        try { if (!catalogue_asset.empty()) arena = std::stoull(catalogue_asset.starts_with("0x") ? catalogue_asset.substr(2) : catalogue_asset, nullptr, 16); }
        catch (const std::exception&) { arena = 0; }
        if (arena) for (const auto& c : park_session::recipes) if (c.arena_id == arena) { selection.push_back(c.id); break; }
    } else if (hand) {
        for (const auto& i : hand->held_items()) if (const auto f = fresh.find(i.handle); f != fresh.end()) selection.push_back(f->second.recipe);
    }
    for (const auto id : selection) mix(id);
    if (k != key && budget_data.loaded) {
        cached = park_budget_of(selection);
        key = k;
        std::cout << "PARK_EDITOR Feng Shui bars (0x8288F1B8): terrain " << cached.bar_4c << " + " << cached.bar_50 << ", props " << cached.bar_54 << " + "
                  << cached.bar_58 << ", candidates " << (hand && hand->catalogue_budget() ? "G+5965: the catalogue item " + catalogue_asset : std::string("the held new items"))
                  << " (" << selection.size() << ")\n";
    }
    return cached;
}

// ---- the end of FE state 53's OnUpdate 825C84A8 (RECOVERED, 0x825C8C58..0x825C8C9C) ----
// Every update: `if (G+0x173C (bar4C, the terrain bar's existing part) > 0.9 (float 0x820997B8) && 82516C18(P1))
// 8274A590(0x58A8DCE7FF78CDFF)`. 8274A590 is NOT a sound: Attrib class `achievements` (9CB9012080F727B9) collection
// `park_beautification`; when its bool CE07C47E53576879 is 1 (db.big: true), 8274A3F0 reads its `id` (4042D2F96C4E4B8C, db.big: 3)
// and SystemHub->GetAchievementSystem()->GrantAchievement(id, 0) (the Xbox LIVE achievement). 82516C18 = the current park record
// P1+592 (`park.record`): online id (+0) == -1 (not a downloaded park; every edit writes -1 there), or the last editor id (+24) == 0,
// or the last editor id == the local user id (82742E30: the first signed-in user's +20, a u32 compared as a u64). The state-55
// OnUpdate 825C6058 has no such call. HOST: the port has no LIVE achievement system: the grant is logged once per process (TU3
// calls it every update while the rule holds); no local user id (0).
struct AchievementData { bool found = false, enabled = false; std::uint32_t id = 0; };
inline AchievementData park_beautification;
inline void load_park_achievement(const sa::AttribDatabase& db) {
    park_beautification = {};
    const auto* c = db.find_collection(0x9CB9012080F727B9ull, 0x58A8DCE7FF78CDFFull);
    if (!c) return;
    park_beautification.found = true;
    if (const auto f = db.resolve_field(*c, 0xCE07C47E53576879ull); f && f->value && !f->value->raw.empty()) park_beautification.enabled = f->value->raw[0] == 1;
    if (const auto f = db.resolve_field(*c, 0x4042D2F96C4E4B8Cull); f && f->value && f->value->raw.size() >= 4) park_beautification.id = f->value->as_u32();
}
inline bool own_park() { // 82516C18
    constexpr std::uint64_t local_user = 0; // HOST: no signed-in user (82742E30 returns 0 then)
    const auto& r = park_session::park.record;
    return r.online_id == ~0ull || r.editor_id == 0 || r.editor_id == local_user;
}
inline void achievement_tick(float bar4c) { // 825C84A8's tail, every FE update of state 53
    static bool granted = false;
    if (!(bar4c > 0.9f) || !own_park() || !park_beautification.found || !park_beautification.enabled || granted) return;
    granted = true;
    std::cout << "PARK_EDITOR achievement park_beautification (id " << park_beautification.id << ") granted: terrain bar " << bar4c
              << " > 0.9 on the player's own park (825C84A8 -> 8274A590 GrantAchievement; HOST: logged, no Xbox LIVE)\n";
}

// ---- the catalogue's unlock tests (research/park_editor/remaining.md 1.4 Port, RECOVERED) ----
// UnlockablesBackEndCore::IsUnlocked 0x82503AE0 (fromDLC 1, category 7 SKATEPARK_SET, id FNV-1 of the recipe's cap.Unlock):
// +36 set, or FindUnlockable 0x82503D50 in the profile's set (+40, 12-byte records, SKATER.P 0xDC90B828), then in the DLC-granted
// set (+6044: the packs' data/unlocks/*.unlock). The host answers it (main.cpp: the profile's chunk + the CAS sources' DLC grants).
// +36 is only cleared by the ctor 0x825039F0 (no setter in 0x82500000..0x82506000): not modelled.
inline std::function<bool(std::uint32_t category, std::string_view name)> unlock_query;
// 82503B60 (UnlockablesBackEndCore, RECOVERED): +36 clear, the record FindUnlockable finds (profile set, else the DLC set), its
// mIsNew byte (+8). The host answers it from the profile's SKATER.P chunk (DLC-set records have mIsNew 0: Unlock 82503C30).
inline std::function<bool(std::uint32_t category, std::string_view name)> unlock_new_query;
// The class dlc_mapping (1A1DB8FD87E77DA7, db.big + the mounted packs' vaults): the leaves of `default` (AttribSysUtils::
// GetLeafCollections). 82503E10(cat, id, 0) = the first leaf whose `unlocks` 2BDFE21A12094B1D lists {cat, id} -> its text
// AD4E064704B8F1A9 (the offer; the pointer is the result); 825041F8(cat, id) = a leaf whose C90D657030918FDB lists it. The Dr
// Pepper promo (82510B18): class B61E4BF443B270A5, key DC7C9081FBACB65D, text 942AB8AEE4B414ED (its unlock name).
struct UnlockData {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> offered, withheld; // {category, id}; offered only with a non-null offer text
    std::optional<std::uint32_t> drpepper;                                   // FNV-1 of the promo unlock's name
    // 82880708's first loop (RECOVERED): every dlc_mapping leaf's u16 array 481D3FE849C4D988 into the set Cm+464 (the DLC ids of
    // the mounted packs: db.big has no leaf, each pack's vault adds one, e.g. pack_dannyway_megacompound {10})
    std::set<std::uint16_t> dlc_ids;
    const sa::AttribDatabase* from = nullptr;
};
inline UnlockData unlock_data;
inline void load_unlock_data(const sa::AttribDatabase* db) {
    if (!db || unlock_data.from == db) return;
    unlock_data = {};
    unlock_data.from = db;
    constexpr std::uint64_t kDlcMapping = 0x1A1DB8FD87E77DA7ull;
    std::set<std::uint64_t> parents;
    for (const auto& c : db->collections()) if (c.class_key == kDlcMapping && c.parent) parents.insert(c.parent);
    const auto pairs = [&](const sa::AttribCollection& c, std::uint64_t field) {
        std::vector<std::pair<std::uint32_t, std::uint32_t>> out;
        const auto f = db->resolve_field(c, field);
        if (!f || !f->value || !f->value->array) return out;
        for (const auto& item : f->value->array->items)
            if (item.size() >= 8)
                out.emplace_back(std::uint32_t{item[0]} << 24 | std::uint32_t{item[1]} << 16 | std::uint32_t{item[2]} << 8 | item[3],
                                 std::uint32_t{item[4]} << 24 | std::uint32_t{item[5]} << 16 | std::uint32_t{item[6]} << 8 | item[7]);
        return out;
    };
    std::size_t leaves = 0;
    for (const auto& c : db->collections()) {
        if (c.class_key != kDlcMapping || parents.count(c.key)) continue; // leaves only
        ++leaves;
        const auto offer = db->resolve_field(c, 0xAD4E064704B8F1A9ull);
        const bool text = offer && offer->value && offer->value->raw.size() >= 4 &&
                          (offer->value->raw[0] | offer->value->raw[1] | offer->value->raw[2] | offer->value->raw[3]) != 0;
        if (text) for (const auto& p : pairs(c, 0x2BDFE21A12094B1Dull)) unlock_data.offered.push_back(p);
        for (const auto& p : pairs(c, 0xC90D657030918FDBull)) unlock_data.withheld.push_back(p);
        if (const auto f = db->resolve_field(c, 0x481D3FE849C4D988ull); f && f->value && f->value->array)
            for (const auto& item : f->value->array->items)
                if (item.size() >= 2) unlock_data.dlc_ids.insert(static_cast<std::uint16_t>(item[0] << 8 | item[1]));
    }
    if (const auto* promo = db->find_collection(0xB61E4BF443B270A5ull, 0xDC7C9081FBACB65Dull))
        if (const auto f = db->resolve_field(*promo, 0x942AB8AEE4B414EDull); f && f->value)
            unlock_data.drpepper = sa::native_unlock_name_hash(f->value->text());
    std::cout << "PARK_EDITOR unlock data: " << leaves << " dlc_mapping leaves, " << unlock_data.offered.size() << " offered, " << unlock_data.withheld.size()
              << " withheld unlocks, promo " << (unlock_data.drpepper ? "found" : "not found") << ", DLC ids";
    for (const auto id : unlock_data.dlc_ids) std::cout << ' ' << id;
    std::cout << '\n';
}
// 82882060 / 82881F40 / 82881D90 / 82881E68 for one cap.Unlock tag (non-empty).
inline sa::ParkEditModel::UnlockState unlock_state(const std::string& tag) {
    sa::ParkEditModel::UnlockState u;
    if (tag.empty()) return u;
    const auto id = sa::native_unlock_name_hash(tag);
    const std::pair<std::uint32_t, std::uint32_t> key{sa::unlock_skatepark_set, id};
    u.unlocked = unlock_query && unlock_query(sa::unlock_skatepark_set, tag);
    u.drpepper = unlock_data.drpepper && *unlock_data.drpepper == id;
    u.withheld = std::find(unlock_data.withheld.begin(), unlock_data.withheld.end(), key) != unlock_data.withheld.end();
    u.dlc = std::find(unlock_data.offered.begin(), unlock_data.offered.end(), key) != unlock_data.offered.end();
    u.newly = unlock_new_query && unlock_new_query(sa::unlock_skatepark_set, tag); // 82882140
    return u;
}

// ---- the catalogue build's row filter (research/park_editor/remaining.md 1.5, RECOVERED in sk83_tu3-pe-last.i64) ----
// 82880708 lists the static db's component groups only when Cm+140 == 0 and the dynamic db's always; 828803D8 keeps a row iff
//  * Cm+140 (world mode, set by the world-load handler 828A2D28 from the world attribute 0C54AD24155E3220 = IsSkatePark: 0 in a park
//    world, 1 elsewhere): 0 -> every row; 1 -> a DMO row only when Sk8::LivingWorld::ModelMan::GetModel(its model) != null (the
//    open world's streamed DMO models, AddDMOModel 82BFDD08 from 8285AC70 asset type 0xB); other values -> no DMO row;
//  * 8287FEE8: DlcID (row slot 10, atoi, u16) is 0 or in the dlc_mapping id set Cm+464 (UnlockData::dlc_ids), and a row whose
//    cap.Unlock FNV-1 equals the Dr Pepper promo unlock's (82510B18) only while LanguageManager::mRegion == 0;
//  * 8287EDB0: every asset of the row (8287E898 -> 82C76BA8: LOD arenas + textures) has a TOC cost (8287ED10: static TOC, then
//    dynamic);
//  * (the style / size filter, ParkEditModel::refilter; the Cm+192 restricted list is empty outside challenges: not ported).
// mRegion (RECOVERED, 826D35F8 -> LanguageManager::Initialize 82D08010): XGetGameRegion() != 0xFF (XC_GAME_REGION_NA_ALL) ? 1 : 0,
// i.e. the CONSOLE's region; the user's default.xex is region-free (security info game regions 0xFFFFFFFF), so the game data
// cannot answer. HOST: --game-region <hex XGetGameRegion value> sets it; default = the PC's Windows region (GetUserGeoID: the
// United States, Canada or Mexico count as 0xFF).
inline std::optional<std::uint32_t> game_region_override;
inline std::uint32_t game_region() {
    if (game_region_override) return *game_region_override;
    static const std::uint32_t region = [] {
        const GEOID geo = GetUserGeoID(GEOCLASS_NATION);
        const bool na = geo == 244 || geo == 39 || geo == 166; // United States, Canada, Mexico (Windows nation GEOIDs)
        std::cout << "PARK_EDITOR console region (HOST: Windows nation " << geo << "): XGetGameRegion " << (na ? "0xFF (NA)" : "0x01FE (not NA)") << '\n';
        return na ? 0xFFu : 0x1FEu;
    }();
    return region;
}
inline int language_region() { return game_region() != 0xFFu ? 1 : 0; } // LanguageManager::mRegion
// The TOC costs / asset lists of the newest recipes (park_budget.hpp), read once for the row filter.
inline const std::pair<sa::ParkCostTable, sa::ParkRecipeAssets>* row_filter_costs() {
    static std::optional<std::pair<sa::ParkCostTable, sa::ParkRecipeAssets>> data;
    static bool tried = false;
    if (!tried && !park_session::archive_list().empty()) {
        tried = true;
        try { data.emplace(sa::load_park_costs(park_session::archive_list()), sa::load_park_recipe_assets(park_session::archive_list())); }
        catch (const std::exception& e) { std::cout << "PARK_EDITOR catalogue filter: no TOC costs (" << e.what() << "): the TOC rule is skipped\n"; }
    }
    return data ? &*data : nullptr;
}
// Why a row is hidden ("" = listed). world_mode = Cm+140. The open world's LW ModelMan: world_dmo_models below.
// --park-test-unmounted-dlc-rows (HOST test hook, not TU3): skip 8287FEE8's DlcID test so a row of an unmounted pack is listed (the user's
// data: da_DannyWayBrandedDLCBillBoard, DlcID 4, the only progression-locked item, popup 0xC0); every other rule stays.
inline bool test_unmounted_dlc_rows = false;
// ==== LW ModelMan ==== (entry_exit.md 5.12, RECOVERED 2026-11-06) the DMO models the open world's Sk8::LivingWorld::ModelMan holds: the
// +0x68 model ids of the Instance_DMO records (tag 0x06D051D1) of the world's DMO packs (world attribute D076621A896E5BFA -> dmo_banks
// `filename`, loaded by 828A0AC8 -> 82DD34D0 LoadHull with assetFlags 8 -> 8285AC70 type 0xB -> AddDMOModel 82BFDD08). Set by
// world_spawner::ensure; nullopt = the packs could not be read (HOST: every DMO row counts as registered then).
inline std::optional<std::set<std::uint64_t>> world_dmo_models;
// ==== DMO physics ==== a DMO committed at the held matrix (DMO provider commit 82882918 -> 82883828 -> SpawnDynamicObject): the
// host makes it a falling rigid body (dmo_physics.hpp); its rows follow the body until it freezes.
inline std::function<void(std::uint32_t serial)> dmo_committed;
inline std::string catalogue_row_hidden(const sa::DropperCatalogItem& item, int world_mode) {
    if (catalog_filter && !catalog_filter->count(item.id)) return "ObjectDropper.SetCatalogFilter (challenge)";
    if (item.terrain && world_mode != 0) return "terrain outside a park world";
    if (!item.terrain && world_mode != 0 && world_mode != 1) return "no DMO rows in this mode";
    if (!item.terrain && world_mode == 1 && world_dmo_models && !world_dmo_models->count(item.arena_id)) // 82BF3BD8(db, row) = the LOD arena id (I)
        return "LW ModelMan: the model is in none of this world's DMO packs";
    if (!item.dlc_id.empty() && !test_unmounted_dlc_rows) {
        const auto id = static_cast<std::uint16_t>(std::atoi(item.dlc_id.c_str()));
        if (id != 0 && !unlock_data.dlc_ids.count(id)) return "DlcID " + std::to_string(id) + " not mounted";
    }
    if (!item.unlock.empty() && unlock_data.drpepper && *unlock_data.drpepper == sa::native_unlock_name_hash(item.unlock) && language_region() != 0)
        return "Dr Pepper row outside region 0";
    if (const auto* costs = row_filter_costs()) {
        const auto cost = sa::park_recipe_cost(costs->first, costs->second, item.id);
        if (cost.found != cost.assets) return "asset without a TOC cost (" + std::to_string(cost.assets - cost.found) + " of " + std::to_string(cost.assets) + ")";
    }
    return {};
}
// The FE state's popups (title, description, options, choice, PopupWait) on the host's popup path.
using PopupHook = std::function<void(std::string text, std::vector<std::string> options, std::string title, std::function<void(int)> chosen, sa::PopupWait wait)>;
// The Blaze ConnectionManager's wait for a network address before it gives up a connect (82A0B7B8, silent connect: +356 += dt,
// >= 0x7D0 -> SetState(3, 0x40060000); non-silent: NetConn state 2 _NetConnUpdate 82A1B310, +348 + 2000 -> '-svc'). RECOVERED.
// Whichever the connect's silent flag (82A0B140 a3, from IPlasmaSystem vt+0xC(event +4, event +8) 8273B748; its implementation is
// reached only virtually), NetConn is in state 1 at the connect (NetConnStartup 82A1B8E0 from PlasmaSystemPlatform::InitDirtySock
// 8272C8B8, and NetConnDisconnect 82A1BE18, run by 82A0B140 before every later connect, both write +336 = 1), so 82A0B140 calls
// NetConnConnect and the connection leaves state 6 at most 2000 ms after the connect (sooner on a '-' XNet status): the error that
// reaches 82505868 first is (6, 156) -> 0x83; the sign-in popup's 30 s timeout 826EF690 ((6, 100) -> 0x55) needs 0x26 still up (R).
inline constexpr double kBlazeNoAddressMs = 2000.0;
// The locked-item popups: the template's text / options (popup table 0x83028050 + id * 0x38) on the TU3 popup path. The callbacks
// (ParkEditModel::locked_popup_choice; state 53: 825CAC08 / 825CAA38 / 825CAB28, state 55: 825CAC08 / 825C6280 / 825C6378): any option
// but 0 -> E+52 = 0 (resume); option 0 of 0xC0 / 0xC1 = E+708 = 0 / S+90 = 0 (E+52 stays 1) and flow message 95 (ctor 825C5980: +12
// offer, +48 tag): ("CCF0003", "ed_prg" / "od_prg") or (the pack offer of 82882228, "ed_dlc" / "od_dlc"). The store flow (remaining.md
// 1.6, R): StateMainGameFlow::FilterImpl 8270B3D0 case 95 -> 82700940: Plasma state 11 -> the purchase 82700B48 (DLC::Manager::Push(3)
// -> XShowMarketplaceUI); else StateOnlineSignIn::DoSignIn(1): Enter 826EEF80 opens 0x26 (826EFA00: cancellable since +715 = 1; 825DEDD8
// adds SetSignInStatus 826EF6F8 and the 30 s timeout 826EF690) and posts the connect (event 11). The console the port stands for has
// no network: the connect ends 2000 ms later in (6, 156, 0x40060000) (82739288), the sign-in's next update closes 0x26 and opens
// 82505868's popup (ParkEditModel::store_flow_offline_popup: 0x83 without LIVE); B on 0x26 instead = CancelPopupCallback 826EF678 ->
// CancelSignIn 826EE4B0 (+712 = 1, +40 = 1, event 12) -> 0x2A ID_ONLINE_SIGNIN_CANCELLED (+713 == 0), later type-6 errors ignored
// (826EDE08). OK on either -> 826E5E60 -> the sign-in exits, 82700AD8 fails the store state, StateMainGameFlow returns to 8270C890.
// No FE state is pushed or popped on this path (popups are StateManagerFrontEnd's popup list), so the editor stays on top with
// E+52 = 1 and E+708 = 0: 825EC0E8 gives it and its movie no input (R, remaining.md 1.6). HOST: the port is never signed in to LIVE
// (no Guide sign-in: XShowSigninUI 82A1B310 needs '+isp'); the popup replaces the editor's movie, which reopens after OK.
inline void show_locked_popup(int id, const PopupHook& popup, bool spawner, sa::ParkEditModel* model) {
    const auto* t = sa::ParkEditModel::popup_template(id);
    if (!t || !popup) return;
    std::vector<std::string> options;
    for (int i = 0; i < t->count; ++i) options.emplace_back(t->options[static_cast<std::size_t>(i)]);
    std::cout << "PARK_EDITOR locked item: popup 0x" << std::hex << id << std::dec << ' ' << t->text << '\n';
    const auto prefix = spawner ? "WORLD_SPAWNER" : "PARK_EDITOR";
    const auto show = [hook = popup](int pid, std::function<void(int)> chosen, sa::PopupWait wait) {
        const auto* e = sa::ParkEditModel::popup_template(pid);
        if (!e) return;
        std::vector<std::string> ok;
        for (int k = 0; k < e->count; ++k) ok.emplace_back(e->options[static_cast<std::size_t>(k)]);
        hook(std::string(e->text), std::move(ok), std::string(e->title), std::move(chosen), std::move(wait));
    };
    popup(std::string(t->text), std::move(options), std::string(t->title), [id, spawner, model, prefix, show](int i) {
        if (model) model->locked_popup_choice(id, i);
        if (i != 0 || (id != 0xC0 && id != 0xC1)) return;
        std::cout << prefix << " store flow: " << (spawner ? "S+90" : "E+708") << " = 0, flow message 95 (" << (id == 0xC1 ? "82882228 offer" : "CCF0003")
                  << " / " << (spawner ? "od_" : "ed_") << (id == 0xC1 ? "dlc" : "prg") << "), Plasma state != 11 -> StateOnlineSignIn::DoSignIn(1) "
                  << "(HOST: not signed in to Xbox LIVE, no network): popup 0x26, connect (event 11)\n";
        const auto exited = [prefix, spawner](const char* why) {
            return [prefix, spawner, why](int) {
                std::cout << prefix << " store flow: " << why << " OK -> 826E5E60, sign-in exited, store state failed (82700AD8), StateMainGameFlow back to "
                          << "8270C890; no FE state popped: " << (spawner ? "S+52 = 1, S+90 = 0" : "E+52 = 1, E+708 = 0") << ", editor input stays off (825EC0E8)\n";
            };
        };
        sa::PopupWait wait;
        wait.cancelable = true; // 826EFA00: 0x26 (+715 = DoSignIn's allowCancel 1) with CancelPopupCallback 826EF678
        wait.cancelled = [prefix, show, exited] {
            std::cout << prefix << " store flow: B on 0x26 -> CancelPopupCallback 826EF678 -> CancelSignIn (+712 = 1, +40 = 1, event 12); 826EEF80 -> popup 0x2A\n";
            show(0x2A, exited("0x2A"), {});
        };
        wait.after_ms = kBlazeNoAddressMs;
        wait.elapsed = [prefix, show, exited] {
            const int error = sa::ParkEditModel::store_flow_offline_popup(false, false); // HOST: no LIVE sign-in, no Ethernet link
            std::cout << prefix << " store flow: no network address after " << kBlazeNoAddressMs << " ms (82A0B7B8): Blaze state 6 -> 3, 0x40060000; 82739288 -> "
                      << "ThrowError(6, 156, 0x40060000); 826EEF80 closes 0x26 -> 82505868 popup 0x" << std::hex << error << std::dec << '\n';
            show(error, exited("error popup"), {});
        };
        show(0x26, {}, std::move(wait));
    }, sa::PopupWait{});
}

// The recipe of a held / placed item (0 when unknown).
inline std::uint64_t recipe_of(sa::GodHandHandle h) {
    if (const auto f = fresh.find(h); f != fresh.end()) return f->second.recipe;
    if (const auto* p = park_session::park.piece(static_cast<std::uint32_t>(h))) return p->id;
    if (const auto* o = park_session::park.object(static_cast<std::uint32_t>(h))) return o->id;
    return 0;
}
// What a held / placed item looks like: its recipe and tint (none: not in the park).
inline std::optional<NewItem> look_of(sa::GodHandHandle h) {
    if (const auto f = fresh.find(h); f != fresh.end()) return f->second;
    if (const auto* p = park_session::park.piece(static_cast<std::uint32_t>(h))) return NewItem{p->id, p->tint};
    if (const auto* o = park_session::park.object(static_cast<std::uint32_t>(h))) return NewItem{o->id, {1, 1, 1}, false};
    return std::nullopt;
}
using Looks = std::map<sa::GodHandHandle, NewItem>;
inline Looks kept_looks; // the whole park's as the quick menu's Colour / Style list opened
// 82877CC0: only the model id and the tint change, the matrix is kept. TU3 removes the pieces of a new model and re-creates them (an AddPiece per
// terrain item); the port restyles its records in place and re-commits the placed ones (PROVISIONAL: as if placed again at once).
inline void set_looks(const Looks& looks) {
    bool changed = false, restyled = false, view = false;
    for (const auto& [h, look] : looks) {
        const auto now = look_of(h);
        if (!now || (now->recipe == look.recipe && now->tint == look.tint)) continue;
        changed = true;
        const bool model = now->recipe != look.recipe;
        restyled |= model;
        if (model && now->terrain) park_session::park.take_terrain_key();
        if (const auto f = fresh.find(h); f != fresh.end()) { f->second.recipe = look.recipe; f->second.tint = look.tint; continue; }
        park_session::park.dirty = true;
        if (auto* p = park_session::park.piece(static_cast<std::uint32_t>(h))) {
            p->id = look.recipe; p->tint = look.tint;
            if (!model || hidden.count(h)) continue;
            if (!std::exchange(view, true)) park_session::park.rebuild_view(); // the removal (828671C0), then the Adds
            park_session::park.recommit(p->serial);
        } else if (auto* o = park_session::park.object(static_cast<std::uint32_t>(h))) o->id = look.recipe;
    }
    if (!changed) return;
    const bool now = restyled && park_session::request_collision();
    if (rebuild) rebuild(now);
}
inline sa::ParkPlacementReason last_refusal = sa::ParkPlacementReason::Ok; // the last refused test (log / diagnostics)
inline std::vector<sa::GodHandVolume> volumes;                             // the park volumes (GodHand+32 list), empty = everywhere

// TestPlacement's provider tests (0x82889940 -> vt+56; park_validity.hpp). TerrainPool = the committed pieces minus the held
// originals; GroundPool = the world collision's static triangles (the park shell); assemblies / the dynamic-object query = the
// placed DMOs' own meshes (HOST: the port's DMOs are not physics bodies; the skater is unspawned in the editor, as in TU3).
inline sa::ParkPlacementResult test_placement(const skate3::viewer::DebugViewer& viewer, std::span<const sa::GodHandItem> held, bool collision) {
    std::vector<sa::ParkValidityPiece> pool, dmos;
    for (const auto& p : park_session::park.pieces) {
        if (hidden.count(p.serial)) continue;
        const auto* r = park_session::recipe(p.id);
        const auto* model = r ? park_session::validity_model(r->arena_id) : nullptr;
        if (!model) continue;
        pool.push_back({p.serial, p.id, p.rows, sa::park_piece_flags(*r, false), model});
    }
    for (const auto& o : park_session::park.objects) {
        if (hidden.count(o.serial)) continue;
        const auto* model = park_session::validity_model(park_session::arena_of(o.id));
        if (model) dmos.push_back({o.serial, o.id, o.rows, 0, model});
    }
    sa::ParkValidityWorld world;
    world.terrain = pool;
    world.volumes = volumes;
    world.spawner_id = park_session::spawner_id();
    const auto& cw = viewer.collision();
    world.ground_line = [&cw](const sa::ParkVec3& a, const sa::ParkVec3& b, float, int facing) -> std::optional<sa::ParkLineHit> {
        // GroundPool only: the static triangles; a park hit is passed through (HOST: a ray for the swept sphere of radius 0.4 / 0.05).
        skate3::Vec3 o{a[0], a[1], a[2]};
        const skate3::Vec3 d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (!(len > 1e-6f)) return std::nullopt;
        const skate3::Vec3 u{d.x / len, d.y / len, d.z / len};
        float travelled = 0.f;
        for (int guard = 0; guard < 64; ++guard) {
            const auto hit = cw.debug_raycast(o, u, len - travelled, facing == sa::kParkFacingFront);
            if (!hit) return std::nullopt;
            travelled += hit->distance;
            if (hit->triangle < cw.static_count()) {
                const auto& t = cw.asset().triangles[hit->triangle];
                return sa::ParkLineHit{travelled / len, t.surface, 0};
            }
            const float step = hit->distance + 1e-3f;
            o = {o.x + u.x * step, o.y + u.y * step, o.z + u.z * step};
            travelled += 1e-3f;
            if (travelled >= len) return std::nullopt;
        }
        return std::nullopt;
    };
    world.ground_overlap = [](const sa::ParkValidityModel&, const sa::ParkRows&) { return false; }; // locator pieces only (none here)
    world.assembly_overlap = [&dmos](const sa::ParkValidityModel& model, const sa::ParkRows& rows) {
        return sa::park_mesh_overlap(dmos, model, rows, 0, 0, false).count > 0;
    };
    world.dynamic_overlap = [&dmos](const sa::ParkValidityObject& o, const sa::ParkRows& rows, std::uint32_t) {
        if (!o.model) return false;
        return sa::park_mesh_overlap(dmos, *o.model, rows, static_cast<std::uint32_t>(o.handle), 0, false).count > 0;
    };
    std::vector<sa::ParkValidityItem> items;
    for (const auto& i : held) {
        const auto recipe = recipe_of(i.handle);
        const auto* r = park_session::recipe(recipe);
        const auto* model = r ? park_session::validity_model(r->arena_id) : nullptr;
        if (!model) continue;
        sa::ParkValidityItem v;
        v.object = !r->terrain;
        if (v.object) v.dmo = {i.handle, recipe, i.rows, model, false};
        else v.piece = {static_cast<std::uint32_t>(i.handle), recipe, i.rows, sa::park_piece_flags(*r, false), model};
        items.push_back(std::move(v));
    }
    if (items.empty()) return {};
    if (items.size() > 1) return sa::park_test_group(items, collision, world);
    return items[0].object ? sa::park_test_object(items[0].dmo, world) : sa::park_test_piece(items[0].piece, collision, world);
}

// ---- teleporters (remaining.md 7.3) ----
// The terrain_vi collections (class 0x0BA7323C): type 77B8CA7AC65C8504 (0 start, 1 end, 2 spawner), index DF00F2772AF2D474 (0..3),
// recipe BCFAA75D7A7A5918 (the marker's static recipe id), ribbon 4D9046773E165576.
// The ribbon (0x82866AD8 AddLocationIndicator): ribbon 4D9046773E165576 -> ribbon_indicator (class 3297556BECB605E2) field
// 8D090C8B5931547A -> ribbon_spline (class FB5FDAB5DC2BD228) field 1AFE1B981FB92727 = the indicator spline's GUID.
// The ribbon_indicator's `visualindicators` (field 66FC5F54E2D8B317, class 2F57F64DD2B4F257; the park indicators' parent `skatepark`
// -> smallarrow): what SplineIndicator::Update 0x827B1B70 reads from its layout (RECOVERED, remaining.md 6.3): +0 the
// PointNegGraphData4 51573D0DA2F211E1, words 4..7 -> i_clipvalues = (w4, w5 - w4, w6, visible - w6) with visible = w7, x 10 while
// RenderMan+0x34786 (IsSkatePark) is set; +60 284E9294277D21DC and +64 A6313118DF989363 -> the strips' half-width
// ((+64 * 0.5) + (+60 * 0.5)) * 0.5; +68 031DE0F2619E2697 / +92 1643BB6ADCDC41AD -> i_intensity.x / .y; 5D92E494915216BD -> +7283
// (Render 0x827B2200 draws three strips, i_spline_pos_offset = (0, 0, -+w), (0, -+w, 0), (-+w, 0, 0)); 73C438B920B596A9 -> the random
// intensity flicker (off in smallarrow, not ported).
struct RibbonSettings {
    std::array<float, 4> graph{}; // PointNegGraphData4 words 4..7
    float half_width = 0.f;
    std::array<float, 2> intensity{};
    bool cross = false, flicker = false, valid = false;
    // +96 4FFE9C7FA608319C (Int16): the strip samples per segment (Spline::Update 0x827B0BA8: min(it, 10), step 1 / it); +98
    // 445E0BFC57EC196B (Int16): the i_cp chunks (SplineIndicator +0x1C74, 0x827B1B70); +48 9E86CDA499416E79 / +52 7AD41C916657963A:
    // the control points' random offset (variance lerped over the distance +84 .. +88; 0x827B1B70's cParticleRandomManager::Build).
    int samples = 10, chunks = 1;
    std::array<float, 2> jitter{};
};
struct TerrainVi { std::uint32_t type = 0, index = 0; std::uint64_t recipe = 0, spline = 0; RibbonSettings ribbon; };
inline std::vector<TerrainVi> terrain_vi;
// The visualindicators settings of one ribbon_indicator (its field 66FC5F54E2D8B317): what SplineIndicator::Update 0x827B1B70 reads
// (see RibbonSettings). Also used for the challenge sign-up indicators (tools/deck_viewer/main.cpp, research/CHALLENGE_SIGNUP_CHARACTERS.md).
inline RibbonSettings ribbon_settings_of(const sa::AttribDatabase& db, const sa::AttribCollection& indicator) {
    const auto refspec = [&](const sa::AttribCollection& c, std::uint64_t field) -> std::uint64_t {
        const auto f = db.resolve_field(c, field);
        return f && f->value && f->value->raw.size() >= 24 ? f->value->refspec().key : 0;
    };
    RibbonSettings s;
    const auto key = refspec(indicator, 0x66FC5F54E2D8B317ull);
    const auto* vi = key ? db.find_collection(0x2F57F64DD2B4F257ull, key) : nullptr;
    if (!vi) return s;
    const auto word = [](std::span<const std::uint8_t> raw, std::size_t i) {
        return std::bit_cast<float>(std::uint32_t{raw[4 * i]} << 24 | std::uint32_t{raw[4 * i + 1]} << 16 | std::uint32_t{raw[4 * i + 2]} << 8 | raw[4 * i + 3]);
    };
    const auto number = [&](std::uint64_t field) -> std::optional<float> {
        const auto f = db.resolve_field(*vi, field);
        if (!f || !f->value || f->value->raw.size() < 4) return std::nullopt;
        return f->value->as_float();
    };
    const auto flag = [&](std::uint64_t field) {
        const auto f = db.resolve_field(*vi, field);
        return f && f->value && !f->value->raw.empty() && f->value->raw[0] != 0;
    };
    const auto graph = db.resolve_field(*vi, 0x51573D0DA2F211E1ull);
    const auto w60 = number(0x284E9294277D21DCull), w64 = number(0xA6313118DF989363ull);
    const auto i68 = number(0x031DE0F2619E2697ull), i92 = number(0x1643BB6ADCDC41ADull);
    if (!graph || !graph->value || graph->value->raw.size() < 32 || !w60 || !w64 || !i68 || !i92) return s;
    for (std::size_t k = 0; k < 4; ++k) s.graph[k] = word(graph->value->raw, 4 + k);
    s.half_width = (*w64 * 0.5f + *w60 * 0.5f) * 0.5f;
    s.intensity = {*i68, *i92};
    s.cross = flag(0x5D92E494915216BDull);
    s.flicker = flag(0x73C438B920B596A9ull);
    const auto int16 = [&](std::uint64_t field, int fallback) {
        const auto f = db.resolve_field(*vi, field);
        if (!f || !f->value || f->value->raw.size() < 2) return fallback;
        return static_cast<int>(static_cast<std::int16_t>(std::uint16_t{f->value->raw[0]} << 8 | f->value->raw[1]));
    };
    s.samples = int16(0x4FFE9C7FA608319Cull, 10);
    s.chunks = int16(0x445E0BFC57EC196Bull, 1);
    s.jitter = {number(0x9E86CDA499416E79ull).value_or(0.f), number(0x7AD41C916657963Aull).value_or(0.f)};
    s.valid = true;
    return s;
}
inline void load_terrain_vi(const sa::AttribDatabase& db) {
    terrain_vi.clear();
    const auto refspec = [&](const sa::AttribCollection& c, std::uint64_t field) -> std::uint64_t {
        const auto f = db.resolve_field(c, field);
        return f && f->value && f->value->raw.size() >= 24 ? f->value->refspec().key : 0;
    };
    const auto ribbon_settings = [&](const sa::AttribCollection& indicator) { return ribbon_settings_of(db, indicator); };
    for (const auto& c : db.collections()) {
        const auto* recipe = c.own(0xBCFAA75D7A7A5918ull);
        if (!recipe || recipe->raw.size() < 8) continue;
        TerrainVi v;
        for (std::size_t b = 0; b < 8; ++b) v.recipe = v.recipe << 8 | recipe->raw[b];
        if (const auto f = db.resolve_field(c, 0x77B8CA7AC65C8504ull); f && f->value) v.type = f->value->as_u32();
        if (const auto f = db.resolve_field(c, 0xDF00F2772AF2D474ull); f && f->value) v.index = f->value->as_u32();
        if (const auto indicator_key = refspec(c, 0x4D9046773E165576ull))
            if (const auto* indicator = db.find_collection(0x3297556BECB605E2ull, indicator_key)) {
                v.ribbon = ribbon_settings(*indicator);
                if (const auto spline_key = refspec(*indicator, 0x8D090C8B5931547Aull))
                    if (const auto* spline = db.find_collection(0xFB5FDAB5DC2BD228ull, spline_key))
                        if (const auto f = db.resolve_field(*spline, 0x1AFE1B981FB92727ull); f && f->value && f->value->raw.size() >= 8)
                            for (std::size_t b = 0; b < 8; ++b) v.spline = v.spline << 8 | f->value->raw[b];
            }
        terrain_vi.push_back(v);
    }
    std::size_t splines = 0, settings = 0;
    for (const auto& v : terrain_vi) { splines += v.spline != 0; settings += v.ribbon.valid; }
    std::cout << "PARK_EDITOR terrain_vi: " << terrain_vi.size() << " markers, " << splines << " ribbon splines, " << settings
              << " visualindicators settings";
    for (const auto& v : terrain_vi)
        if (v.ribbon.valid) {
            std::cout << " (e.g. graph " << v.ribbon.graph[0] << ' ' << v.ribbon.graph[1] << ' ' << v.ribbon.graph[2] << ' ' << v.ribbon.graph[3]
                      << ", half-width " << v.ribbon.half_width << ", intensity " << v.ribbon.intensity[0] << ' ' << v.ribbon.intensity[1]
                      << (v.ribbon.cross ? ", three strips" : ", one strip") << (v.ribbon.flicker ? ", flicker (not ported)" : "") << ')';
            break;
        }
    std::cout << '\n';
}
// ---- the location ribbons' techniques (RECOVERED, remaining.md 6.3) ----
// 0x82866AD8 keys each marker piece's ribbon by its state byte piece+0xE4 (vt+76): ribbon_spline_colour (green 1, red 5, blue
// otherwise) and ribbon_spline_technique (maskstencil 52823420F064B586 for 0 / 1 / >= 6, foreground_noblur C1B52E42FF31116F for 2 / 4 / 5,
// foreground_blur 0EA3168B6D06FB4A for 3). VIPresentation 0x827AEF08 turns the technique key into the spline effect's technique pair
// (+0x1C78 the front / default family, +0x1C7C the back / darken family) by comparing the key itself (no field is read: the
// ribbon_spline_technique collections have none): maskstencil -> `default_maskstencil` 0x4D79F205 / `darken_maskstencil` 0x544EE035;
// foreground_noblur -> 0xA885326F / 0x9802B3D5 and RenderMan+0xE00 (the edge pass's f_HighlightColour) = selection[3] when the colour
// key is red (5D7D090ED988F3D3), else selection[0]; any other key (foreground_blur) -> the maskstencil pair while Presentation+0x7FFC
// (render mailbox +300 = GodHand+6048, the catalogue's UI mode, 0x8288DB00) is set, else `default` 0x2EA8FB98 / `darken` 0x8DB32DC8.
enum class RibbonColour { blue = 0, green = 1, red = 2 };
inline RibbonColour ribbon_colour(int state) { return state == 1 ? RibbonColour::green : state == 5 ? RibbonColour::red : RibbonColour::blue; }
inline skate3::render::RibbonDepthStencil ribbon_depth_stencil(int state, bool ui_mode) {
    using DS = skate3::render::RibbonDepthStencil;
    if (static_cast<unsigned>(state - 1) > 4u || state == 1) return DS::mask_stencil; // maskstencil
    if (state != 3) return DS::foreground;                                            // foreground_noblur
    return ui_mode ? DS::mask_stencil : DS::test;                                     // foreground_blur
}
inline const TerrainVi* marker_of(std::uint64_t recipe) {
    for (const auto& v : terrain_vi) if (static_cast<std::uint32_t>(v.recipe) == static_cast<std::uint32_t>(recipe)) return &v;
    return nullptr;
}
// ---- the teleporter's door while skating (remaining.md 7.4) ----
// 0x8286D6E8 (RECOVERED) turns every COMPLETE teleporter slot (a start and an end) into a challenge entry cloned from `teleports`
// (challenges / challenge_global_data key hash64("teleports") = E16794A9142BEEB5; label ID_COMMON_TELEPORT) whose sign-up location is
// the slot's START matrix. That entry's global data names its SignUpIndicator: the ribbon_indicator `teleport` (class
// 3297556BECB605E2, key 3A6EF9FB9B0381CF: billboard, Offset (0, 1, 0), ribbon_spline `teleport`). So while skating a teleporter is
// ONE camera-facing door at its start, drawn like any challenge's sign-up emblem (the user, from retail: "the end ... dont render
// in park just the starts"); an end, or a start without its end, shows nothing. The marker pieces' own ribbons (0x82866AD8) are
// what the editor shows.
struct TeleportDoor { std::uint64_t spline = 0; RibbonSettings ribbon; std::array<float, 3> offset{}; bool valid = false; };
inline TeleportDoor teleport_door;
inline void load_teleport_door(const sa::AttribDatabase& db) {
    teleport_door = {};
    const auto refspec = [&](const sa::AttribCollection& c, std::uint64_t field) -> std::uint64_t {
        const auto f = db.resolve_field(c, field);
        return f && f->value && f->value->raw.size() >= 24 ? f->value->refspec().key : 0;
    };
    const auto* global = db.find_collection(0xA4F35B159D7432B5ull, sa::attrib_hash64("teleports")); // challenge_global_data
    std::uint64_t indicator_key = global ? refspec(*global, sa::attrib_hash64("SignUpIndicator")) : 0;
    const char* how = "the `teleports` challenge's SignUpIndicator";
    if (!indicator_key) { // the data's value (RECOVERED DATA): ribbon_indicator `teleport`
        indicator_key = 0x3A6EF9FB9B0381CFull;
        how = global ? "ribbon_indicator `teleport` by its key (no SignUpIndicator read from the global data)"
                     : "ribbon_indicator `teleport` by its key (challenge_global_data `teleports` not in this database)";
    }
    const auto* indicator = db.find_collection(0x3297556BECB605E2ull, indicator_key);
    if (!indicator) { std::cout << "PARK_EDITOR teleport door: ribbon_indicator " << std::hex << indicator_key << std::dec << " not found\n"; return; }
    teleport_door.ribbon = ribbon_settings_of(db, *indicator);
    if (const auto spline_key = refspec(*indicator, 0x8D090C8B5931547Aull))
        if (const auto* spline = db.find_collection(0xFB5FDAB5DC2BD228ull, spline_key))
            if (const auto f = db.resolve_field(*spline, 0x1AFE1B981FB92727ull); f && f->value && f->value->raw.size() >= 8)
                for (std::size_t b = 0; b < 8; ++b) teleport_door.spline = teleport_door.spline << 8 | f->value->raw[b];
    if (const auto f = db.resolve_field(*indicator, sa::attrib_hash64("Offset")); f && f->value && f->value->raw.size() >= 12)
        for (std::size_t k = 0; k < 3; ++k) {
            const auto& raw = f->value->raw;
            teleport_door.offset[k] = std::bit_cast<float>(std::uint32_t{raw[4 * k]} << 24 | std::uint32_t{raw[4 * k + 1]} << 16 |
                                                          std::uint32_t{raw[4 * k + 2]} << 8 | raw[4 * k + 3]);
        }
    teleport_door.valid = teleport_door.spline != 0 && teleport_door.ribbon.valid;
    std::cout << "PARK_EDITOR teleport door: " << how << ", ribbon_indicator " << std::hex << indicator_key << ", spline " << teleport_door.spline << std::dec << ", Offset "
              << teleport_door.offset[0] << ',' << teleport_door.offset[1] << ',' << teleport_door.offset[2] << ", graph " << teleport_door.ribbon.graph[0] << ' '
              << teleport_door.ribbon.graph[1] << ' ' << teleport_door.ribbon.graph[2] << ' ' << teleport_door.ribbon.graph[3] << ", half-width "
              << teleport_door.ribbon.half_width << (teleport_door.ribbon.cross ? ", three strips" : ", one strip") << (teleport_door.valid ? "" : " (INCOMPLETE)") << '\n';
}
// ---- the location ribbons' labels (RECOVERED, remaining.md 6.3.2) ----
// T+0x3BA4 (ribbon labels): 1 in the terrain manager ctor 0x82865898; SetMode 0x825CC4F8 (and its inlined copies) writes 0 entering
// the catalogue (mode 2) and 1 leaving it for a mode other than 5 / 6, i.e. at the places that write G+5965 with the opposite value: the
// port sets it from the same SetMode hook (set_catalogue_budget, below; INFERRED: the inlined copies write both bytes together).
inline bool ribbon_labels = true;
// 0x8287E930 -> 0x82881750 (terrain): the model name (the recipe's <mod n>) -> "ID_SKATEPARK_OBJECT_" + upper(the text from index 3 to
// the next '_', to the end without one) when its first '_' is at index 2, else "#" + name (the same key ParkEditModel's item names
// use, pause_submenus.cpp); hashed (h = 33 h + c from -1) for LocalizerManager::FormatString 0x8290C8A8, whose missing string is
// mDefaultStringFormat = " " (LanguageManager::Initialize 0x82D08010 copies byte_8209CB50).
inline std::string ribbon_label_key(const std::string& name) {
    if (name.empty()) return "ID_STRING_MISSING";
    if (name.find('_') != 2) return "#" + name;
    const auto end = name.find('_', 3);
    std::string key = "ID_SKATEPARK_OBJECT_" + name.substr(3, end == std::string::npos ? std::string::npos : end - 3);
    for (auto& c : key) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return key;
}
// One label (0x82869488 -> 0x82805B68 -> 0x82805938 -> cFont, RECOVERED, remaining.md 6.3.2), glyph quads appended to `out`:
// 0x82869488 passes "futuraheavy", white and (f1..f5) = (0.123 0x82184000, 24.0 0x8208EBF0, 12.0 0x820B4124, 60.0 0x821FF080, 70.0
// 0x8218155C); 0x82805B68: d = |position - the camera position| (GetMatrix row 3); drawn only for 2.0 (0x82060C50) <= d <= 70.0;
// alpha = white.a * ((d - 2.0) * 0.5 below 4.0 (0x82257308), 1 - (d - 60) / (70 - 60) above 60, else 1.0); size = (d - 2) / (70 - 2) *
// (12 - 24) + 24; 0x82805938 projects (font_label.vert) and calls font->GetScale, SetColor, SetScale(size, size) (m_scale = the
// fe_fonts row's ScaleX / ScaleY x size, 0x828060D0), SetTestDepth(1), m_writeDepth = 1, CenterText_3 0x82806B48 (x - TextExtent /
// 2, TextExtent = sum of advance * m_scaleX, 0x828075F8), Text_5 0x828064B8 (m_offset 0, no shadow: m_drawShadow 0 since the ctor,
// INFERRED nobody sets it on this font), 0x82808388: per byte FindChar (a missing code -> the zero glyph; bytes >= 0x80 sign-extend:
// missing), quad left = pen + xoffset * sx, top = (yoffset + ascent) * sy, right = left + width * sx, bottom = top + height * sy, u =
// u / atlas width, v = v / 2^ceil(log2 atlas height) (LoadTexture 0x82807EA0), pen += advance * sx; then the scale is restored.
// The font's m_baseScale: cFontManager::InitializeFontDetails 0x82808AE8 reads the fe_fonts_group's Fonts (fe_fonts rows; 0x82809168
// picks the row by FileName, case-insensitive) and LoadFont 0x82809308 calls SetBaseScale(layout +16 ScaleX, layout +12 ScaleY), 0.8 / 0.8
// for the group's first font only (`debug`; futuraheavy is the second in every group): db.big fe_fonts `futuraheavy` (0.028, 0.028).
inline std::optional<std::array<float, 2>> label_font_scale;
inline void load_label_font(const sa::AttribDatabase& db) {
    const auto* row = db.find_collection("fe_fonts", "futuraheavy");
    if (!row) return;
    const auto sx = db.resolve_field(*row, "ScaleX"), sy = db.resolve_field(*row, "ScaleY");
    if (sx && sx->value && sy && sy->value) label_font_scale = std::array<float, 2>{sx->value->as_float(), sy->value->as_float()};
}
inline void append_label(std::vector<skate3::render::LabelVertex>& out, const sa::AptFontBinding& font, const std::array<float, 2>& base_scale,
                         const std::array<float, 3>& at, const std::array<float, 3>& eye, std::string_view text) {
    const float dx = at[0] - eye[0], dy = at[1] - eye[1], dz = at[2] - eye[2];
    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
    constexpr float near_d = 2.0f, ramp = 4.0f, fade_start = 60.0f, far_d = 70.0f, size_near = 24.0f, size_far = 12.0f;
    if (!(d >= near_d) || d > far_d) return;
    float alpha = 1.0f;                                           // DEFAULT_DECAY_TIME slot 0x8231A844 = 1.0
    if (d < ramp) alpha = (d - near_d) * 0.5f;                    // 0x8209975C = 0.5
    else if (d > fade_start) alpha = alpha - (d - fade_start) / (far_d - fade_start);
    const float size = (d - near_d) / (far_d - near_d) * (size_far - size_near) + size_near; // fmadds f1 = f3 * f4 + f29
    const float sx = base_scale[0] * size, sy = base_scale[1] * size; // SetScale_2 0x828060D0: m_scale = m_baseScale x the argument
    const auto& m = font.metrics;
    static const sa::AptGlyph missing{};                           // Sk8::Render::tMissingCharGlyph (all zero)
    const auto glyph = [&](unsigned char c) -> const sa::AptGlyph& {
        if (c >= 0x80) return missing;
        const auto* g = m.mapped_glyph(c);
        return g ? *g : missing;
    };
    float extent = 0.f;
    for (const char c : text) extent = glyph(static_cast<unsigned char>(c)).advance * sx + extent;
    float pen = -(extent * 0.5f);
    const float uvx = font.atlas.width ? 1.0f / static_cast<float>(font.atlas.width) : 0.f;
    const float uvy = font.atlas.height ? 1.0f / std::exp2(std::ceil(std::log2(static_cast<float>(font.atlas.height)))) : 0.f;
    for (const char ch : text) {
        const auto& g = glyph(static_cast<unsigned char>(ch));
        const float left = g.x_offset * sx + pen, top = (g.y_offset + m.ascent) * sy;
        const float right = g.width * sx + left, bottom = sy * g.height + top;
        const float u0 = uvx * g.u, u1 = (g.width + g.u) * uvx, v0 = uvy * g.v, v1 = (g.height + g.v) * uvy;
        if (g.width > 0.f && g.height > 0.f) {
            const std::array<std::array<float, 4>, 4> corner{{{left, top, u0, v0}, {right, top, u1, v0}, {right, bottom, u1, v1}, {left, bottom, u0, v1}}};
            for (const int k : {0, 1, 2, 0, 2, 3}) { // D3DPT_QUADLIST (13) as two triangles
                skate3::render::LabelVertex v;
                for (int a = 0; a < 3; ++a) v.anchor[a] = at[static_cast<std::size_t>(a)];
                v.offset[0] = corner[static_cast<std::size_t>(k)][0];
                v.offset[1] = corner[static_cast<std::size_t>(k)][1];
                v.uv[0] = corner[static_cast<std::size_t>(k)][2];
                v.uv[1] = corner[static_cast<std::size_t>(k)][3];
                v.colour[0] = v.colour[1] = v.colour[2] = 1.0f; // xcore::tRGBA::kWhite
                v.colour[3] = 1.0f * alpha;
                v.texture = font.atlas.slot;
                out.push_back(v);
            }
        }
        pen = g.advance * sx + pen;
    }
}
// 0x8287B918 (terrain provider vt+16, every commit / pick): per index, the placed committed start / end marker (recipe id low word
// compared, 0x828687C0); both -> the slot's start / end matrices (axes = the piece rows, position = piece position + rows * the
// model's bounds centre, piece+176) with flags 1, else both flags 0; then 8286D6E8 rebuilds the locations (the host's prompt).
inline void rebuild_teleporters() {
    std::array<std::optional<sa::ParkRows>, 4> starts, ends;
    for (const auto& vi : terrain_vi) {
        if (vi.type > 1 || vi.index > 3) continue;
        for (const auto& p : park_session::park.pieces) {
            if (hidden.count(p.serial) || static_cast<std::uint32_t>(p.id) != static_cast<std::uint32_t>(vi.recipe)) continue;
            auto rows = p.rows;
            if (const auto* model = park_session::validity_model(park_session::arena_of(p.id))) {
                const auto c = sa::park_model_centre(*model);
                for (std::size_t k = 0; k < 3; ++k) rows[3][k] += c[0] * p.rows[0][k] + c[1] * p.rows[1][k] + c[2] * p.rows[2][k];
            }
            (vi.type == 0 ? starts : ends)[vi.index] = rows;
            break;
        }
    }
    std::array<park_session::TeleportSlot, 4> slots{};
    for (std::size_t i = 0; i < 4; ++i) {
        if (!starts[i] || !ends[i]) continue;
        for (std::size_t r = 0; r < 4; ++r)
            for (std::size_t k = 0; k < 3; ++k) { slots[i].start[4 * r + k] = (*starts[i])[r][k]; slots[i].end[4 * r + k] = (*ends[i])[r][k]; }
        slots[i].start[15] = slots[i].end[15] = 1.f;
        slots[i].start_set = slots[i].end_set = true;
    }
    park_session::set_teleport_slots(slots);
}
// HOST test hook (deck viewer --park-commit-test): a catalogue item committed at `rows` the way world.commit commits a fresh held
// item (provider vt+52: terrain 0x8287BE50 -> AddPiece, DMO 0x82882918 -> SpawnDynamicObject), then the same rebuilds.
inline bool commit_test_item(const std::string& name, const sa::ParkRows& rows) {
    const sa::DropperCatalogItem* r = nullptr;
    for (const auto& c : park_session::recipes) if (c.name == name) { r = &c; break; }
    if (!r) { // list the recipes whose name or category contains the request (case-insensitive)
        const auto lower = [](std::string s) { for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return s; };
        std::cout << "PARK_EDITOR commit test " << name << ": no such recipe; matching:";
        for (const auto& c : park_session::recipes)
            if (lower(c.name).find(lower(name)) != std::string::npos || lower(c.category).find(lower(name)) != std::string::npos)
                std::cout << ' ' << c.name << " (" << c.category << (c.terrain ? "" : ", DMO") << ')';
        std::cout << '\n';
        return false;
    }
    if (r->terrain) park_session::park.add_piece(r->id, rows, default_tint(r->id));
    else if (const auto serial = park_session::park.add_object(r->id, rows); dmo_committed) dmo_committed(serial);
    rebuild_teleporters();
    park_session::park.dirty = true;
    park_session::rebuild_collision();
    if (rebuild) rebuild(true);
    std::cout << "PARK_EDITOR placed 1 item(s) (commit test " << name << (r->terrain ? ", terrain" : ", DMO") << " at " << rows[3][0] << ','
              << rows[3][1] << ',' << rows[3][2] << "); park " << park_session::park.pieces.size() << " pieces, " << park_session::park.objects.size() << " objects\n";
    return true;
}

inline void ensure(skate3::viewer::DebugViewer& viewer, const std::optional<std::filesystem::path>& game_big_dir) {
    park_session::is_hidden = [](std::uint32_t serial) { return hidden.count(serial) > 0; };
    if (!tuned && game_big_dir) {
        try {
            const auto db_shared = sa::shared_attrib_database(*game_big_dir / "db.big"); const auto& db = *db_shared;
            tunings = sa::load_godhand_tunings(db);
            load_terrain_vi(db);
            park_session::has_locator = [](std::uint64_t id) { return marker_of(id) != nullptr; }; // T+0x3B2C (0x82865CF0)
            load_teleport_door(db);
            load_label_font(db); // the ribbon labels' futuraheavy base scale (fe_fonts)
            styles.visual_types = park_session::visual_types(db);
            load_budget(park_session::database(game_big_dir));
            load_unlock_data(park_session::database(game_big_dir)); // dlc_mapping + the promo unlock (db.big + the DLC vaults)
            load_park_achievement(db); // achievements / park_beautification (825C84A8 -> 8274A590)
            for (const auto& c : db.collections()) { // skatepark_presentation: the vector4 array field whose low 32 bits are 0x40A28477
                for (const auto& v : c.values)
                    if (static_cast<std::uint32_t>(v.field) == 0x40A28477u && palette.empty()) palette = v.vector4_array();
                if (c.key != 0x8716CAC581434D8Dull) continue; // `selection`
                static constexpr std::array<std::uint64_t, 5> fields{0xD6FCB5BC06496E85ull, 0x89ED956F70FD3D33ull, 0x68D93199C308D602ull,
                                                                     0x911768CAC046237Aull, 0xB615F65272C68A0Cull};
                for (std::size_t i = 0; i < fields.size(); ++i)
                    if (const auto* v = c.own(fields[i]); v && v->raw.size() >= 16)
                        for (std::size_t k = 0; k < 4; ++k) {
                            const auto* p = v->raw.data() + 4 * k;
                            selection_colours[i][k] = std::bit_cast<float>(std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3]);
                        }
            }
            if (const auto* c = db.find_collection("post_fx", "edgedetect"))
                if (const auto r = db.resolve_field(*c, 0xE5E6683FC59F2177ull); r && r->value && r->value->raw.size() >= 4) {
                    const auto* p = r->value->raw.data();
                    edge_width = std::bit_cast<float>(std::uint32_t{p[0]} << 24 | std::uint32_t{p[1]} << 16 | std::uint32_t{p[2]} << 8 | p[3]);
                }
            std::cout << "PARK_EDITOR item states: post_fx/edgedetect edge offset "
                      << (edge_width ? std::to_string(*edge_width) + " px" : std::string("not found (no outline)")) << '\n';
            tuned = true;
            std::cout << "PARK_EDITOR GodHand tuning from db.big (objectdropper / editor_cursor / editor_camera), tint palette " << palette.size() << " colours\n";
        } catch (const std::exception& e) { std::cout << "PARK_EDITOR tuning unavailable: " << e.what() << '\n'; return; }
    }
    if (hand || !tuned) return;
    sa::GodHandWorld world;
    world.sphere_cast = [&viewer](const sa::GodHandVec3& from, const sa::GodHandVec3& to, float radius, int) -> std::optional<float> {
        const skate3::Vec3 d{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (!(len > 1e-6f)) return std::nullopt;
        // 82886500 R: AcquireLineBatch(3 lines, flags 1) = the GroundPool only (the static world + the fused park; entry_exit.md 5.14):
        // the camera sees neither the props (DMOPool, the collision world's body ranges) nor the IgnoreFuser pieces (TerrainPool only,
        // kept out of the collision world by park_session::rebuild_collision). The lines' own argument (r8 = 1 / 1 / 3) is not a pool
        // filter (I); every GroundPool triangle is tested.
        if (const auto t = viewer.collision().sphere_cast({from[0], from[1], from[2]}, {d.x / len, d.y / len, d.z / len}, len, radius, false)) return *t / len;
        return std::nullopt;
    };
    // Providers vt+28, terrain 0x8287C260 / DMO 0x82882BC8 RECOVERED (remaining.md 3): a sphere of `radius` (0.35) swept `length` (200)
    // from the eye along the camera Z through the collision world, where AddPiece registered every committed piece's OWN model
    // collision (the RX2 ClusteredMesh, user data = the piece; not the fused mesh); held pieces are not in it. Here: each placed
    // item's own mesh in model space (park_session::local_collision), the cast taken into that space (rows are orthonormal).
    world.pick = [&viewer](int kind, const sa::GodHandVec3& o, const sa::GodHandVec3& d, float length, float radius) -> std::optional<sa::GodHandPick> {
        std::optional<sa::GodHandPick> best;
        const auto test = [&](sa::GodHandHandle h, std::uint64_t recipe, const sa::ParkRows& rows) {
            if (hidden.count(h)) return;
            const auto* local = park_session::local_collision(park_session::arena_of(recipe));
            if (!local) return;
            const float rel[3]{o[0] - rows[3][0], o[1] - rows[3][1], o[2] - rows[3][2]};
            const auto dot = [](const float* a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
            const skate3::Vec3 lo{dot(rel, rows[0]), dot(rel, rows[1]), dot(rel, rows[2])}, ld{dot(d.data(), rows[0]), dot(d.data(), rows[1]), dot(d.data(), rows[2])};
            const auto t = local->sphere_cast(lo, ld, length, radius);
            if (t && (!best || *t < best->distance)) best = sa::GodHandPick{item_of(viewer, h, kind, recipe, rows), *t};
        };
        if (kind == 1) for (const auto& p : park_session::park.pieces) test(p.serial, p.id, p.rows);
        if (kind == 0) for (const auto& ob : park_session::park.objects) test(ob.serial, ob.id, ob.rows);
        return best;
    };
    // Provider vt+56 (terrain 0x8287CF00 -> 0x8287C400 / 0x8287CAC8, DMO 0x82883180, group 0x82879838: park_validity.hpp) and the
    // Feng Shui CanPlace (0x8288EF58) of new items.
    world.can_place = [&viewer](std::span<const sa::GodHandItem> held, bool collision) {
        if (!within_budget(held)) return false;
        const auto result = test_placement(viewer, held, collision);
        if (result.reason != last_refusal) // log changes only
            std::cout << "PARK_EDITOR placement " << (result ? "valid" : "refused: ") << (result ? "" : sa::park_placement_reason_name(result.reason)) << '\n';
        last_refusal = result.reason;
        return static_cast<bool>(result);
    };
    // The snapping pass's matcher (0x8288A5E0 / 0x82889F58: park_snap.hpp). From: the held terrain items' snap objects at their
    // base transforms (a group: every member's); to: the Snap To list (terrain provider vt+72 0x8287D118: committed pieces whose
    // objects touch the search box, <= 256; the object / group providers add nothing); rays: the collision world (mask -1, radius 0).
    world.snap = [&viewer](const sa::GodHandSnapQuery& q) -> std::optional<sa::GodHandSnapResult> {
        std::vector<sa::ParkSnapObject> from, to;
        for (const auto& item : q.held) {
            const auto recipe = recipe_of(item.handle);
            const auto* r = park_session::recipe(recipe);
            if (!r || !r->terrain) continue;
            if (const auto* points = park_session::snap_points(r->arena_id)) {
                auto objects = sa::park_snap_objects(*points, item.rows, park_session::advance_snap(r));
                from.insert(from.end(), std::make_move_iterator(objects.begin()), std::make_move_iterator(objects.end()));
            }
        }
        if (from.empty()) return std::nullopt;
        for (const auto& p : park_session::park.pieces) {
            if (to.size() >= sa::kParkSnapListCapacity) break;
            if (hidden.count(p.serial)) continue;
            const auto* r = park_session::recipe(p.id);
            const auto* points = r ? park_session::snap_points(r->arena_id) : nullptr;
            if (!points) continue;
            const auto objects = sa::park_snap_objects(*points, p.rows, park_session::advance_snap(r));
            sa::park_snap_append_targets(to, objects, q.search_min, q.search_max);
        }
        const sa::ParkSnapRaycast ray = [&viewer](const sa::GodHandVec3& a, const sa::GodHandVec3& b) -> std::optional<sa::ParkSnapRayHit> {
            const skate3::Vec3 d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (!(len > 1e-6f)) return std::nullopt;
            const skate3::Vec3 origin{a[0], a[1], a[2]}, dir{d.x / len, d.y / len, d.z / len};
            const auto hit = viewer.collision().debug_raycast(origin, dir, len, false); // mask -1: every pool, so the TerrainPool-only
            const auto bush = park_session::terrain_only_raycast(origin, dir, hit ? hit->distance : len); // IgnoreFuser pieces too
            if (bush && (!hit || bush->distance < hit->distance))
                return sa::ParkSnapRayHit{{bush->point.x, bush->point.y, bush->point.z}, {bush->normal.x, bush->normal.y, bush->normal.z}, bush->distance / len};
            if (!hit) return std::nullopt;
            return sa::ParkSnapRayHit{{hit->point.x, hit->point.y, hit->point.z}, {hit->normal.x, hit->normal.y, hit->normal.z}, hit->distance / len};
        };
        auto snapped = sa::park_snap_match(q, from, to, ray);
        static int last_set = -2;
        if (const int set = snapped ? snapped->set_index : -1; set != last_set) {
            last_set = set;
            if (snapped) std::cout << "PARK_EDITOR snap set " << set << " at " << snapped->frame[3][0] << ',' << snapped->frame[3][1] << ',' << snapped->frame[3][2]
                                   << " (" << from.size() << " from, " << to.size() << " to)\n";
            else std::cout << "PARK_EDITOR snap none (" << from.size() << " from, " << to.size() << " to)\n";
        }
        return snapped;
    };
    world.pick_up = [](const sa::GodHandItem& hover) {
        // terrain vt+48 0x8287BF78: AddPiece(ghost 1) of a held copy (a serial), then 0x82866838 of the committed piece (view rebuilt);
        // the port hides its record until the commit re-keys it (ParkState::recommit). The removal is a view change, so the fuserJob
        // re-fuses the park without the piece (collision_bake.md 2.4, operations.md 8): the held copy is a ghost with no collision,
        // and the committed piece's collision leaves the world once the job is done (before: it stayed where the piece was picked up,
        // and the editor camera's sphere casts from the held item hit it). A DMO (82882988: 828839A0 removes it, the held copy is a
        // SelectableObject) leaves its own-mesh part at once.
        if (park_session::park.piece(static_cast<std::uint32_t>(hover.handle))) { park_session::park.take_terrain_key(); park_session::park.rebuild_view(); }
        hidden.insert(hover.handle);
        const bool now = park_session::request_collision();
        if (rebuild) rebuild(now);
        return std::vector<sa::GodHandItem>{hover};
    };
    world.commit = [](std::span<const sa::GodHandItem> held) { // provider vt+52 (terrain 0x8287BE50 / DMO 0x82882918)
        last_committed.clear();
        for (const auto& i : held) {
            Committed c{{}, i.kind, i.rows};
            if (const auto f = fresh.find(i.handle); f != fresh.end()) c.item = f->second;
            else if (const auto* p = park_session::park.piece(static_cast<std::uint32_t>(i.handle))) c.item = {p->id, p->tint, true};
            else if (const auto* o = park_session::park.object(static_cast<std::uint32_t>(i.handle))) c.item = {o->id, {1, 1, 1}, false};
            if (c.item.recipe && !is_spawner(i.handle)) last_committed.push_back(c);
        }
        for (const auto& i : held) {
            if (const auto f = fresh.find(i.handle); f != fresh.end()) {
                if (f->second.terrain) park_session::park.add_piece(f->second.recipe, i.rows, f->second.tint);
                else if (const auto serial = park_session::park.add_object(f->second.recipe, i.rows); dmo_committed) dmo_committed(serial);
                fresh.erase(f);
            } else if (auto* p = park_session::park.piece(static_cast<std::uint32_t>(i.handle))) { p->rows = i.rows; park_session::park.recommit(p->serial); } // 0x8287BE50: a new serial, Added
            else if (auto* o = park_session::park.object(static_cast<std::uint32_t>(i.handle))) { // 0x82882918: spawned again at the held matrix,
                o->rows = i.rows; o->placed = i.rows;                                           // its locator's transform (Reset All Props' target)
                if (dmo_committed) dmo_committed(o->serial); }
            hidden.erase(i.handle);
        }
        rebuild_teleporters();
        park_session::park.dirty = true;
        const bool now = park_session::request_collision(); // the Add marks the view dirty: the fuserJob (park_session.hpp)
        if (rebuild) rebuild(now);
        std::cout << "PARK_EDITOR placed " << held.size() << " item(s); park " << park_session::park.pieces.size() << " pieces, " << park_session::park.objects.size() << " objects\n";
    };
    world.release = [](std::span<const sa::GodHandItem> held) { // vt+32: drop the held copy (new items vanish, picked ones come back)
        for (const auto& i : held) { fresh.erase(i.handle); hidden.erase(i.handle); }
        const bool now = park_session::request_collision(); // a picked-up piece is solid again (the fuse before the pick-up comes back)
        if (rebuild) rebuild(now);
    };
    world.remove = [](std::span<const sa::GodHandItem> items) { // vt+36: delete
        bool any = false;
        for (const auto& i : items) {
            if (is_spawner(i.handle)) continue; // terrain delete 0x8287C0F8: the start marker is never deleted
            any |= fresh.erase(i.handle) > 0;
            any |= park_session::park.remove(static_cast<std::uint32_t>(i.handle));
            hidden.erase(i.handle);
        }
        if (any) { rebuild_teleporters(); park_session::park.dirty = true; const bool now = park_session::request_collision(); if (rebuild) rebuild(now); }
        return any;
    };
    hand = std::make_unique<sa::GodHand>(tunings, std::move(world));
}

// ---- the world's park data (park_world_data.hpp, remaining.md 5 / 7.1): volumes and screenshot viewports ----
inline std::vector<sa::ParkLocation> viewports;
inline std::optional<skate3::render::FreeFlyCamera> screenshot_view; // the frame Save Park captures is drawn from it (cleared after)
inline std::string world_data_for;
// 825C79E0 -> G.Enter f1 (RECOVERED): the world field DDCCAD53668817DD, 0.0 when the chain has none (GetData's fallback 0x830D0850).
inline float camera_ceiling = 0.f;
inline void load_world_data(const sa::AttribDatabase* db, const std::optional<std::filesystem::path>& game_big_dir) {
    if (!db || !game_big_dir || park_session::park_world.empty() || world_data_for == park_session::park_world) return;
    world_data_for = park_session::park_world;
    camera_ceiling = 0.f;
    if (const auto fields = sa::read_park_world_fields(*db, park_session::park_world)) {
        camera_ceiling = fields->camera_ceiling;
        std::cout << "PARK world data " << park_session::park_world << ": camera ceiling " << camera_ceiling
                  << (fields->camera_ceiling_set ? " (world field DDCCAD53668817DD)" : " (field absent: 0.0)") << '\n';
    }
    try {
        sa::ParkWorldArchives archives{game_big_dir->parent_path() / "content", {}};
        try { archives.dlc_bigs = sa::find_dlc_bigs(); } catch (const std::exception&) {}
        sa::ParkWorldReport report;
        volumes.clear();
        for (const auto& v : sa::load_park_volumes(*db, park_session::park_world, archives, &report)) volumes.push_back({v.rows, v.half_extent});
        viewports = sa::load_park_viewports(*db, park_session::park_world, archives, &report);
        std::cout << "PARK world data " << park_session::park_world << ": " << volumes.size() << " park volumes, " << viewports.size() << " screenshot viewports"
                  << (report.missing.empty() ? std::string() : ", " + std::to_string(report.missing.size()) + " not found") << '\n';
    } catch (const std::exception& e) { std::cout << "PARK world data unavailable: " << e.what() << '\n'; }
}
// 0x82516598: the Save Park screenshot camera (first viewport whose 20 m / 1.5 m cast along its z is clear, else the least obstructed).
inline std::optional<sa::ParkRows> screenshot_camera(const skate3::viewer::DebugViewer& viewer) {
    if (viewports.empty()) return std::nullopt;
    const auto& cw = viewer.collision();
    return sa::choose_screenshot_camera(viewports, [&cw](const std::array<float, 3>& a, const std::array<float, 3>& b, float radius) -> std::optional<float> {
        const skate3::Vec3 d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (!(len > 1e-6f)) return std::nullopt;
        if (const auto t = cw.sphere_cast({a[0], a[1], a[2]}, {d.x / len, d.y / len, d.z / len}, len, radius)) return *t / len;
        return std::nullopt;
    });
}

// ---- entering / leaving the editor (research/park_editor/entry_exit.md 2, 3) ----

// 82515A38 / 82516250 RECOVERED: the start spot. Collection class 0xDCB447FD9C71C581 (godhand_camera_start), key object_dropper
// F1A085A8C2D3F551 / object_spawner 0E4B664580F987BE, else `default` D7EDBD362D7D2152; fields inherited (entry_exit.md 2.3).
struct StartRing {
    unsigned rings = 3, rays = 8;
    bool ground_cast = false;
    float top_degrees = 40.f, limit_degrees = 25.f, length = 7.5f, clear = 6.7f, radius = 0.5f, height = 1.f, down = 0.f;
};
inline StartRing start_ring(const sa::AttribDatabase& db, std::uint64_t key) {
    constexpr std::uint64_t kClass = 0xDCB447FD9C71C581ull;
    const sa::AttribCollection* c = db.find_collection(kClass, key);
    if (!c) c = db.find_collection(kClass, 0xD7EDBD362D7D2152ull);
    StartRing r;
    if (!c) return r;
    const auto value = [&](std::uint64_t field) -> const sa::AttribValue* { const auto f = db.resolve_field(*c, field); return f ? f->value : nullptr; };
    if (const auto* v = value(0xF48A43E1CEBC4ABBull)) r.rings = v->as_u32();
    if (const auto* v = value(0x5CDE819768D17775ull)) r.rays = v->as_u32();
    if (const auto* v = value(0x829B7BB1E84CAE44ull)) r.ground_cast = std::any_of(v->raw.begin(), v->raw.end(), [](std::uint8_t b) { return b != 0; });
    if (const auto* v = value(0x2B8110394F4E2522ull)) r.top_degrees = v->as_float();
    if (const auto* v = value(0x613D0D173D04E69Eull)) r.limit_degrees = v->as_float();
    if (const auto* v = value(0xD0A38AD9A9AD7B07ull)) r.length = v->as_float();
    if (const auto* v = value(0xB21501222981E319ull)) r.clear = v->as_float();
    if (const auto* v = value(0x1C32872DD8259F2Bull)) r.radius = v->as_float();
    if (const auto* v = value(0xFCD096A2DD002B0Dull)) r.height = v->as_float();
    if (const auto* v = value(0x5D1D23CB5FF56BBFull)) r.down = v->as_float();
    return r;
}
// The ring cast with the world collision's sphere sweep (mask 3, nobody ignored): the first clear ray (end point measured from the
// skater), else the first hit beyond `clear`, else (lenient) the last hit with t > 0; strict also needs ground below. {} = none.
inline sa::GodHandVec3 start_spot(const skate3::CollisionWorld& world, const StartRing& ring, const sa::GodHandVec3& pos,
                                  const sa::GodHandVec3& facing, bool strict) {
    float bx = facing[0], bz = facing[2];
    const float bl = std::sqrt(bx * bx + bz * bz);
    if (bl <= 1.1920929e-7f) { bx = 1.f; bz = 0.f; } else { bx /= bl; bz /= bl; }
    const float ax = -bx, az = -bz; // behind the skater
    const sa::GodHandVec3 origin{pos[0], pos[1] + ring.height, pos[2]};
    const auto direction = [&](unsigned idx) {
        const unsigned r = idx / std::max(1u, ring.rays), k = idx % std::max(1u, ring.rays);
        const float step = (ring.top_degrees - ring.limit_degrees) / static_cast<float>(std::max(1u, ring.rings));
        const float e = (ring.top_degrees - static_cast<float>(r) * step) * 0.0174532924f;
        const float yaw = 6.2831855f / static_cast<float>(std::max(1u, ring.rays)) * static_cast<float>(k);
        const float x = ax * std::cos(e), y = std::sin(e), z = az * std::cos(e);
        return sa::GodHandVec3{x * std::cos(yaw) + z * std::sin(yaw), y, -x * std::sin(yaw) + z * std::cos(yaw)};
    };
    const float threshold = ring.clear / ring.length;
    sa::GodHandVec3 result{};
    for (unsigned i = 0; i < ring.rings * ring.rays; ++i) {
        const auto d = direction(i);
        const skate3::Vec3 start{origin[0] + d[0] * ring.radius, origin[1] + d[1] * ring.radius, origin[2] + d[2] * ring.radius};
        const float span = ring.length - ring.radius;
        const auto hit = world.sphere_cast(start, {d[0], d[1], d[2]}, span, ring.radius);
        if (!hit) { result = {pos[0] + d[0] * ring.length, pos[1] + d[1] * ring.length, pos[2] + d[2] * ring.length}; break; }
        const float t = *hit / span;
        const sa::GodHandVec3 point{start.x + d[0] * *hit, start.y + d[1] * *hit, start.z + d[2] * *hit}; // r+0 (INFERRED: the hit position)
        if (t > threshold) { result = point; break; }
        if (!strict && t > 0.f) result = point;
    }
    if (ring.ground_cast && !world.sphere_cast({origin[0], origin[1], origin[2]}, {0.f, -1.f, 0.f}, ring.down, ring.radius)) result = {};
    return result;
}
inline sa::ParkRows start_rows() { // workspace[24..27]: x, y, z axes and position (w dropped)
    const auto& m = park_session::park.start_matrix;
    return sa::ParkRows{m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10], m[12], m[13], m[14]};
}
// 0x825C79E0 step 7 (not in a challenge): the static "Spawner" piece at the park start matrix, tint 0.
inline void place_spawner() {
    spawner_serial.reset();
    if (const auto id = park_session::spawner_id()) {
        spawner_serial = park_session::park.add_piece(*id, start_rows(), {0.f, 0.f, 0.f});
        std::cout << "PARK_EDITOR start marker (SkatePark_Spawner) at " << start_rows()[3][0] << ',' << start_rows()[3][1] << ',' << start_rows()[3][2] << '\n';
    }
    park_session::park.rebuild_view(); // 825C79E0: 82866008 (rebuild), AddPiece(marker), then 828671C0 again: the view in hash order
}
// 0x825CB440 (not in a challenge): the marker's orthonormalised matrix becomes the park start (8286DC78), the marker is removed
// (828661E8), and the session marker is the spot under the editor view (8286E308) when valid, else the start. Returns it (16 floats).
inline std::array<float, 16> leave_editor(const skate3::viewer::DebugViewer& viewer) {
    if (spawner_serial) {
        if (const auto* p = park_session::park.piece(*spawner_serial)) {
            const auto m0 = sa::park_snap_orthonormalize(p->rows);
            auto& s = park_session::park.start_matrix;
            for (std::size_t r = 0; r < 4; ++r) { for (std::size_t k = 0; k < 3; ++k) s[4 * r + k] = m0[r][k]; s[4 * r + 3] = r == 3 ? 1.f : 0.f; }
            park_session::park.remove(*spawner_serial);
        }
        spawner_serial.reset();
    }
    std::array<float, 16> marker = park_session::park.start_matrix;
    if (!hand) return marker;
    // 8286E308: a 0.4 m sphere 200 m along the camera forward from the cursor; no hit / surface 6 or 9 -> invalid; inside the volumes:
    // two 20 m rays down through the pieces (front faces, back faces): valid when the top face comes first (t > 0.1) or neither hits.
    const auto& cam = hand->camera();
    const auto& c = hand->cursor_position();
    const auto& cw = viewer.collision();
    bool ok = false;
    sa::GodHandVec3 w = c;
    // flags 11 = GroundPool | DMOPool | TerrainPool: the collision world (ground + props) and the IgnoreFuser pieces (TerrainPool only)
    const skate3::Vec3 origin{c[0], c[1], c[2]}, forward{cam.z_axis[0], cam.z_axis[1], cam.z_axis[2]};
    std::optional<park_session::TerrainRayHit> hit;
    if (const auto g = cw.debug_raycast(origin, forward, 200.f, false)) hit = park_session::TerrainRayHit{g->distance, g->point, g->normal, cw.asset().triangles[g->triangle].surface};
    if (const auto t = park_session::terrain_only_raycast(origin, forward, hit ? hit->distance : 200.f); t && (!hit || t->distance < hit->distance)) hit = t;
    if (hit) {
        const unsigned category = (hit->surface >> 7) & 31u;
        if (category != 6 && category != 9) {
            w = {hit->point.x, hit->point.y, hit->point.z};
            ok = volumes.empty() || sa::park_point_in_volumes(volumes, w, {0.f, 0.f, 0.f});
            if (ok) {
                std::vector<sa::ParkValidityPiece> pool;
                for (const auto& p : park_session::park.pieces)
                    if (const auto* r = park_session::recipe(p.id))
                        if (const auto* model = park_session::validity_model(r->arena_id)) pool.push_back({p.serial, p.id, p.rows, sa::park_piece_flags(*r, false), model});
                // 8286E504..E554: end = hit + kNavRigJumpHeightDistance (20.0) x gJVector (0,1,0): both rays go UP from the hit
                // (vmaddcfp128 v0 = v13 * v0 + v127), facing 1 then 2 (82D6E534 / 8286E580).
                const sa::ParkVec3 up{w[0], w[1] + 20.f, w[2]};
                const auto r1 = sa::park_line_test(pool, w, up, sa::kParkFacingFront, 0), r2 = sa::park_line_test(pool, w, up, sa::kParkFacingBack, 0);
                ok = (r1 && r2) ? (r1->t < r2->t && r1->t > 0.1f) : (!r1 && !r2);
            }
        }
    }
    if (ok) { // X = (F.z, 0, -F.x), Y = up, Z = the camera's flat forward, W = the hit point
        const auto& f = cam.flat_forward;
        marker = {f[2], 0.f, -f[0], 0.f, 0.f, 1.f, 0.f, 0.f, f[0], f[1], f[2], 0.f, w[0], w[1], w[2], 1.f};
    }
    return marker;
}

// The FE state's hooks (park-editor-fe.md section 8) over the GodHand and the park (PopupHook: above show_locked_popup).
inline const sa::DropperCatalogItem* catalogue_recipe(const std::string& asset) { // park_catalog asset = the model's arena id
    std::uint64_t arena = 0;
    try { arena = std::stoull(asset.starts_with("0x") ? asset.substr(2) : asset, nullptr, 16); } catch (const std::exception&) { return nullptr; }
    for (const auto& c : park_session::recipes) if (c.arena_id == arena) return &c;
    return nullptr;
}
inline sa::ParkEditModel::Sim make_sim(skate3::viewer::DebugViewer& viewer, std::function<void()> object_limit_popup,
                                       std::function<void()> open_quick_menu, std::function<void(bool)> leave, PopupHook popup = {},
                                       sa::ParkEditModel* model = nullptr) { // model: the locked popups' callbacks (E+52 / E+708)
    sa::ParkEditModel::Sim s;
    s.set_mode = [](int m) { if (hand) hand->set_mode(m); };
    s.set_tuning = [](int k) { if (hand) hand->set_tuning(k == 1 ? sa::GodHandTuningKey::FreeCam : k == 2 ? sa::GodHandTuningKey::Manipulate : sa::GodHandTuningKey::Default); };
    s.set_validity = [](bool colouring, bool check_always) { if (hand) hand->set_validity_flags(colouring, check_always); }; // 8288DBC8
    s.set_preview = [](bool on) { if (hand) hand->set_preview(on); };                                                     // 8288DB00
    s.holding = [] { return hand && hand->holding(); };
    s.has_hover = [] { return hand && hand->hover().has_value(); };
    s.pick_up = [] { if (hand && hand->hover() && locked.count(hand->hover()->handle)) return false; return hand && hand->pick_up_hover(); };
    s.place = [] { return hand && hand->place(); };
    s.cancel = [] { if (hand) hand->cancel(); };
    s.delete_held = [] { return hand && hand->delete_held(); };
    s.delete_hover = [] { if (hand && hand->hover() && locked.count(hand->hover()->handle)) return false; return hand && hand->delete_hover(); };
    // The catalogue preview (825D15C8 -> 0x82888FE8): the item is created as a held "fresh" item at the cursor (provider vt+24 with
    // the catalogue tint: the palette default, 0x828662B8) and shown in the preview pose; A keeps it (the FE's cat+16).
    s.preview = [&viewer](const std::string& asset, bool unlocked) {
        if (!hand) return false;
        const auto* r = catalogue_recipe(asset);
        if (!r) { std::cout << "PARK_EDITOR preview: no recipe for " << asset << '\n'; return false; }
        const auto h = next_fresh++;
        fresh[h] = {r->id, default_tint(r->id), r->terrain};
        sa::ParkRows start{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, hand->cursor_position()}};
        // (ObjectDropper.SetCachedOrientation writes the GodHand's placed rotation, which hold_preview gives the item: not here)
        const auto item = item_of(viewer, h, r->terrain ? 1 : 0, r->id, start);
        if (!hand->hold_preview(item, unlocked)) { fresh.erase(h); return false; }
        if (r->terrain) park_session::park.take_terrain_key(); // provider vt+24 0x8287BD28: AddPiece(ghost 1) takes a serial
        const auto f = hand->held_frame();
        std::cout << "PARK_EDITOR preview " << r->name << (unlocked ? "" : " (locked)") << " at " << f[3][0] << ',' << f[3][1] << ',' << f[3][2]
                  << " (cursor " << hand->cursor_position()[0] << ',' << hand->cursor_position()[1] << ',' << hand->cursor_position()[2] << ", size "
                  << item.bounds_size[0] << 'x' << item.bounds_size[1] << 'x' << item.bounds_size[2] << ")\n";
        return true;
    };
    s.preview_budget = [&viewer](const std::string& asset) { // 0x8288EE08: S1 / S2 / S3 for the catalogue item alone (then E998 / EB40 / ED40)
        const auto* r = catalogue_recipe(asset);
        if (!r || !hand) return false;
        const auto h = next_fresh++;
        fresh[h] = {r->id, default_tint(r->id), r->terrain};
        const auto item = item_of(viewer, h, r->terrain ? 1 : 0, r->id, hand->held_frame());
        const bool ok = within_budget(std::span(&item, 1));
        fresh.erase(h);
        return ok;
    };
    s.auto_zoom = [] { if (hand) hand->auto_zoom(); };   // 0x8288D488
    s.set_fixed_camera = [](bool on) { if (hand) hand->set_fixed_camera(on); }; // G+5864 in the catalogue (825CC4F8)
    s.set_catalogue_budget = [](bool on) { if (hand) hand->set_catalogue_budget(on); ribbon_labels = !on; }; // G+5965 (0x8288F048), T+0x3BA4
    s.reset_held = [] { // 0x82888DA8
        if (!hand) return;
        const auto before = hand->held_frame();
        if (!hand->reset_held()) return;
        const auto after = hand->held_frame();
        std::cout << "PARK_EDITOR reset held: x axis " << before[0][0] << ',' << before[0][1] << ',' << before[0][2] << " -> " << after[0][0] << ',' << after[0][1] << ','
                  << after[0][2] << ", position " << before[3][0] << ',' << before[3][1] << ',' << before[3][2] << " -> " << after[3][0] << ',' << after[3][1] << ','
                  << after[3][2] << " (cursor " << hand->cursor_position()[0] << ',' << hand->cursor_position()[1] << ',' << hand->cursor_position()[2] << ")\n";
    };
    s.held_name = []() -> std::string {                  // 82881C00: one held record (8288D840(G, list, 0, 0))
        if (!hand) return {};
        const auto items = hand->held_items();
        if (items.size() != 1) return {};
        const auto* r = park_session::recipe(recipe_of(items.front().handle));
        return r ? r->name : std::string();
    };
    s.unlock_state = [](const std::string& tag) { return unlock_state(tag); };
    s.locked_popup = [popup, model](int id) { show_locked_popup(id, popup, false, model); };
    s.clone_hover = [&viewer] { // LB + A: a copy of what is highlighted becomes the held object
        if (hand && !hand->hover() && !hand->holding() && !last_committed.empty()) { // manipulate LB + A after the place: the placed records' copies
            std::vector<sa::GodHandItem> items;
            for (const auto& c : last_committed) {
                const auto h = next_fresh++;
                fresh[h] = c.item;
                items.push_back(item_of(viewer, h, c.kind, c.item.recipe, c.rows));
            }
            if (!within_budget(items) || !hand->hold_new(items, true)) { for (const auto& i : items) fresh.erase(i.handle); return false; }
            for (const auto& i : items) if (fresh[i.handle].terrain) park_session::park.take_terrain_key(); // a terrain copy: an AddPiece (INFERRED 0x8287D030)
            std::cout << "PARK_EDITOR place and clone: " << items.size() << " copies of the placed item(s) held\n";
            return true;
        }
        if (!hand || !hand->hover() || is_spawner(hand->hover()->handle)) return false; // FEstate+728: no duplicate of the start marker
        const auto& hv = *hand->hover();
        std::uint64_t recipe = 0; std::array<float, 3> tint{1, 1, 1}; bool terrain = hv.kind == 1;
        if (const auto* p = park_session::park.piece(static_cast<std::uint32_t>(hv.handle))) { recipe = p->id; tint = p->tint; }
        else if (const auto* o = park_session::park.object(static_cast<std::uint32_t>(hv.handle))) recipe = o->id;
        if (!recipe) return false;
        const auto h = next_fresh++;
        fresh[h] = {recipe, tint, terrain};
        const auto item = item_of(viewer, h, hv.kind, recipe, hv.rows);
        if (!within_budget(std::span(&item, 1))) { fresh.erase(h); return false; }
        const bool held = hand->hold_new(std::span(&item, 1), true);
        if (held && terrain) park_session::park.take_terrain_key(); // 0x8287D030 clone: an AddPiece of the copy
        if (held) std::cout << "PARK_EDITOR cloned the highlighted item (recipe 0x" << std::hex << recipe << std::dec << ")\n";
        return held;
    };
    s.begin_group = [] { if (hand) hand->begin_group_select(); };
    s.end_group = [] { if (hand) hand->end_group_select(); };
    s.group_edit = [](bool add) -> int { if (!hand) return -1; return add ? hand->group_add_hover() : hand->group_remove_hover() ? 0 : -1; };
    s.group_pick_up = [] { // 0x82889548 case 2: the members become the held item, framed by the group matrix (the first member's)
        if (!hand || hand->group_selection().empty()) return false;
        std::vector<sa::GodHandItem> items = hand->group_selection();
        bool terrain = false; // per terrain member as in a single pick-up (0x8287BF78): a held copy's serial, the committed one removed
        for (const auto& i : items)
            if (park_session::park.piece(static_cast<std::uint32_t>(i.handle))) { park_session::park.take_terrain_key(); terrain = true; }
        if (terrain) park_session::park.rebuild_view();
        for (const auto& i : items) hidden.insert(i.handle);
        const bool now = park_session::request_collision(); // as a single pick-up: the members leave the collision (fuserJob)
        if (rebuild) rebuild(now);
        return hand->hold_new(items, true);
    };
    s.spawner_selected = [] { // 0x8288DCC8: a held or highlighted record is the start marker
        if (!hand) return false;
        for (const auto& i : hand->held_items()) if (is_spawner(i.handle)) return true;
        return hand->hover() && is_spawner(hand->hover()->handle);
    };
    s.cursor_visible = [] { return hand && hand->cursor_visible(); };
    s.held_size = []() -> std::array<float, 3> { // the held item's local full size (item vt+20); a group: its first member's (PROVISIONAL)
        if (!hand || !hand->holding()) return {};
        const auto items = hand->held_items();
        return items.empty() ? std::array<float, 3>{} : items.front().bounds_size;
    };
    // Styles (remaining.md 1.2 / 1.3): the selected records = the held items, the group's while one is being picked, else the highlighted one
    // (0x8288D840); all ("apply to all"): every other terrain piece of the park too (0x8288D8C8), the start marker not.
    const auto selection = [](bool all = false) {
        std::vector<sa::GodHandHandle> out;
        if (!hand) return out;
        for (const auto& i : hand->group_selecting() ? hand->group_selection() : hand->held_items()) out.push_back(i.handle);
        if (out.empty() && hand->hover()) out.push_back(hand->hover()->handle);
        if (all) for (const auto& p : park_session::park.pieces)
            if (!is_spawner(p.serial) && std::find(out.begin(), out.end(), p.serial) == out.end()) out.push_back(p.serial);
        return out;
    };
    s.style_allowed = [selection] { // 825D0BA8: a selected record whose model name has a style suffix
        for (const auto h : selection()) if (const auto* r = park_session::recipe(recipe_of(h)); r && styles.style_of(r->name) != -1) return true;
        return false;
    };
    s.selection_style = [selection] { // 0x82877B30 of the selected record's style
        for (const auto h : selection()) if (const auto* r = park_session::recipe(recipe_of(h))) if (const int t = styles.style_of(r->name); t != -1) return t;
        return -1;
    };
    s.apply_style = [selection](int type, bool all) { // 828772A8 -> 0x82877CC0: only the model id changes (matrix and tint kept)
        Looks looks;
        std::map<std::uint64_t, std::uint64_t> to; // the recipe's sibling of that type (0: none, or it has no styles)
        const auto targets = selection(all);
        for (const auto h : targets) {
            auto look = look_of(h);
            if (!look) continue;
            const auto [at, first] = to.try_emplace(look->recipe, 0);
            if (const auto* r = first ? park_session::recipe(look->recipe) : nullptr) {
                const int current = styles.style_of(r->name);
                const auto* sibling = current == -1 || current == type ? nullptr : park_session::style_sibling(styles, *r, type);
                if (sibling) at->second = sibling->id;
                std::cout << "PARK_EDITOR style " << r->name << " (style " << current << ") -> " << (sibling ? sibling->name : "unchanged") << '\n';
            }
            if (at->second) { look->recipe = at->second; looks[h] = *look; }
        }
        std::cout << "PARK_EDITOR style " << type << (all ? " for the whole park" : "") << ": " << looks.size() << " of " << targets.size() << " pieces\n";
        set_looks(looks);
        return !looks.empty();
    };
    s.snapshot = [] { snapshot(); };
    s.restore_snapshot = [] { restore_snapshot(); };
    s.set_options = [](std::uint8_t options, float speed) { if (hand) hand->set_options(options, speed); };
    // the selection's colour (terrain pieces only; DMOs are not tinted)
    s.selection_tint = [selection]() -> std::optional<std::array<float, 3>> {
        for (const auto h : selection()) if (const auto look = look_of(h); look && look->terrain) return look->tint;
        return std::nullopt;
    };
    s.apply_tint = [selection](std::array<float, 3> tint, bool all) { // 825CF1A0 (a group's members too: INFERRED)
        Looks looks;
        for (const auto h : selection(all)) if (auto look = look_of(h); look && look->terrain) { look->tint = tint; looks[h] = *look; }
        set_looks(looks);
    };
    s.keep_looks = [] { // 825CEFA8
        kept_looks = fresh;
        for (const auto& p : park_session::park.pieces) kept_looks[p.serial] = {p.id, p.tint};
        for (const auto& o : park_session::park.objects) kept_looks[o.serial] = {o.id, {1, 1, 1}, false};
    };
    s.restore_looks = [] { set_looks(kept_looks); };
    s.confirm_all = [popup](bool colour, std::function<void(bool)> chosen) {
        if (popup) popup(colour ? "ID_SKATEPARK_APPLY_ALL_COLOUR" : "ID_SKATEPARK_APPLY_ALL_STYLE", {"ID_COMMON_YES", "ID_COMMON_NO"}, "ID_COMMON_WARNING",
                         [chosen = std::move(chosen)](int i) { chosen(i == 0); }, {});
    };
    s.has_selection = [] { return hand && (hand->hover().has_value() || hand->holding()); };
    s.has_clipboard = [] { return !clipboard.empty(); };
    s.copy = [] { // 82886168: the highlighted item into the clipboard (its recipe, transform and tint)
        clipboard.clear();
        if (!hand || !hand->hover()) return false;
        const auto& hv = *hand->hover();
        if (const auto* p = park_session::park.piece(static_cast<std::uint32_t>(hv.handle))) clipboard.push_back({p->id, {p->rows, p->tint}});
        else if (const auto* o = park_session::park.object(static_cast<std::uint32_t>(hv.handle))) clipboard.push_back({o->id, {o->rows, {1, 1, 1}}});
        return !clipboard.empty();
    };
    s.paste = [&viewer] { // 82886238: the clipboard becomes the held object at the cursor
        if (!hand || clipboard.empty()) return false;
        std::vector<sa::GodHandItem> items;
        for (const auto& [recipe, frame] : clipboard) {
            const auto* r = park_session::recipe(recipe);
            const auto h = next_fresh++;
            fresh[h] = {recipe, frame.second, !r || r->terrain};
            auto rows = frame.first;
            rows[3] = hand->cursor_position();
            items.push_back(item_of(viewer, h, (!r || r->terrain) ? 1 : 0, recipe, rows));
        }
        if (!within_budget(items) || !hand->hold_new(items, true)) { for (const auto& i : items) fresh.erase(i.handle); return false; }
        for (const auto& i : items) if (fresh[i.handle].terrain) park_session::park.take_terrain_key(); // each held terrain copy: an AddPiece (ghost)
        return true;
    };
    s.can_undo = [] { return !undo.empty(); };
    s.can_redo = [] { return !redo.empty(); };
    s.undo = [] {
        // 82517260: an undo from the head (nothing to redo) first pushes the current state through 82516F10, which evicts the
        // oldest entry when six are held, so a full history gives five undos, not six.
        if (redo.empty() && undo.size() >= 6) undo.pop_front();
        return step(undo, redo);
    };
    s.redo = [] { return step(redo, undo); };
    s.brand = [] { return static_cast<int>(park_session::park.graphic_source); };
    s.set_brand = [](int b) { park_session::park.graphic_source = static_cast<std::uint32_t>(b); park_session::park.dirty = true; };
    s.palette = palette;
    s.object_limit_popup = std::move(object_limit_popup);
    s.open_quick_menu = std::move(open_quick_menu);
    s.leave = std::move(leave);
    return s;
}

// One editor tick: the GodHand_* actions from the pad (input.cfg 184..210: sticks cubed, D-pad held / repeat, LT), then the
// GodHand update; the held items are drawn as ghosts. HOST: the `.repeat` timing (first pulse, then every 0.15 s after 0.4 s).
// Diagnostics for the controls tests (--menu-input pad= / lstick=): one line when the GodHand's mode, held count or held transform,
// cursor height or camera distance target changes (checked every frame, printed at most every 10 frames unless the mode / held
// count changed). `who` = PARK_EDITOR / WORLD_SPAWNER.
inline void trace_controls(const char* who, const sa::GodHand& h) {
    struct Last { int mode = -9; std::size_t held = 0; sa::ParkRows frame{}; float cursor_y = 0.f, target = 0.f; int frames = 0; };
    static std::map<std::string, Last> last;
    auto& l = last[who];
    ++l.frames;
    const auto items = h.held_items();
    const auto f = items.empty() ? sa::ParkRows{} : h.held_frame();
    float moved = 0.f;
    for (std::size_t r = 0; r < 4; ++r) for (std::size_t k = 0; k < 3; ++k) moved += std::fabs(f[r][k] - l.frame[r][k]);
    const bool key = h.mode() != l.mode || items.size() != l.held;
    const bool change = moved > 1e-3f || std::fabs(h.cursor_position()[1] - l.cursor_y) > 1e-3f || std::fabs(h.camera().target_distance - l.target) > 1e-3f;
    if (!key && !(change && l.frames >= 10)) return;
    l.frames = 0;
    std::cout << who << " controls: mode " << h.mode() << ", held " << items.size();
    if (!items.empty())
        std::cout << " at " << f[3][0] << ',' << f[3][1] << ',' << f[3][2] << " x " << f[0][0] << ',' << f[0][1] << ',' << f[0][2] << " y " << f[1][0] << ',' << f[1][1] << ','
                  << f[1][2];
    std::cout << ", cursor " << h.cursor_position()[0] << ',' << h.cursor_position()[1] << ',' << h.cursor_position()[2] << ", camera distance "
              << h.camera().distance << " -> " << h.camera().target_distance << ", elevate accel " << h.elevate_accel() << ", eye "
              << h.camera().eye[0] << ',' << h.camera().eye[1] << ',' << h.camera().eye[2] << '\n';
    l.mode = h.mode(); l.held = items.size(); l.frame = f; l.cursor_y = h.cursor_position()[1]; l.target = h.camera().target_distance;
}
inline sa::GodHandInput read_input(const XINPUT_GAMEPAD& g, double dt) {
    static double held_time[8]{};
    const auto axis = [](SHORT v) { const float a = static_cast<float>(v) / 32767.f; return std::fabs(a) < 0.24f ? 0.f : std::clamp(a, -1.f, 1.f); };
    const auto cube = [](float v) { return v * v * v; };
    const float lx = axis(g.sThumbLX), ly = axis(g.sThumbLY), rx = axis(g.sThumbRX), ry = axis(g.sThumbRY);
    sa::GodHandInput in;
    in.move_left = cube(std::max(0.f, -lx)); in.move_right = cube(std::max(0.f, lx));
    in.move_forward = cube(std::max(0.f, ly)); in.move_back = cube(std::max(0.f, -ly));
    in.rotate_left = in.move_left; in.rotate_right = in.move_right; in.rotate_up = in.move_forward; in.rotate_down = in.move_back;
    in.camera_left = cube(std::max(0.f, -rx)); in.camera_right = cube(std::max(0.f, rx));
    in.camera_up = cube(std::max(0.f, ry)); in.camera_down = cube(std::max(0.f, -ry));
    in.elevate_up = (g.wButtons & XINPUT_GAMEPAD_DPAD_UP) ? 1.f : 0.f; in.elevate_down = (g.wButtons & XINPUT_GAMEPAD_DPAD_DOWN) ? 1.f : 0.f;
    in.zoom_in = (g.wButtons & XINPUT_GAMEPAD_DPAD_RIGHT) ? 1.f : 0.f; in.zoom_out = (g.wButtons & XINPUT_GAMEPAD_DPAD_LEFT) ? 1.f : 0.f;
    in.advanced_modifier = g.bLeftTrigger > 30;
    const auto repeat = [&](int slot, bool down) {
        if (!down) { held_time[slot] = 0.0; return false; }
        const double before = held_time[slot];
        held_time[slot] += dt;
        if (before == 0.0) return true;
        if (held_time[slot] < 0.4) return false;
        return std::floor((held_time[slot] - 0.4) / 0.15) != std::floor((before - 0.4) / 0.15);
    };
    in.simple_move_left = in.simple_rotate_left = repeat(0, lx < -0.5f);
    in.simple_move_right = in.simple_rotate_right = repeat(1, lx > 0.5f);
    in.simple_move_forward = in.simple_rotate_up = repeat(2, ly > 0.5f);
    in.simple_move_back = in.simple_rotate_down = repeat(3, ly < -0.5f);
    in.simple_elevate_up = repeat(4, in.elevate_up > 0.f);
    in.simple_elevate_down = repeat(5, in.elevate_down > 0.f);
    return in;
}
} // namespace park_editor
