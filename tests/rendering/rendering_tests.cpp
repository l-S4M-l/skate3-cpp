// Headless renderer tests: camera math, collision vertex packing, gizmos, PNG.
// No GPU, window or Vulkan device is used.
#include "skate3/collision.hpp"
#include "skate3/assets/apt_renderer.hpp"
#include "skate3/assets/hud_timer.hpp"
#include "skate3/assets/hud_party.hpp"
#include "skate3/assets/fe_format.hpp"
#include "skate3/render/animation_time.hpp"
#include "skate3/render/camera.hpp"
#include "skate3/render/collision_mesh.hpp"
#include "skate3/render/gizmos.hpp"
#include "skate3/render/live_exposure.hpp"
#include "skate3/render/png_writer.hpp"
#include "skate3/render/render_resolution.hpp"
#include "skate3/render/debug_draw.hpp"
#include "skate3/render/snapshot.hpp"
#include "skate3/render/shadows.hpp"
#include "skate3/render/visual_map.hpp"
#include "../../tools/deck_viewer/host_controls.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace skate3;
using namespace skate3::render;

namespace {
unsigned checks = 0;
unsigned skipped = 0;
void require(bool condition, const char* label) { ++checks; if (!condition) throw std::runtime_error(label); }
template<class F> void rejects(F action, const char* label) {
    bool rejected = false; try { action(); } catch (const std::exception&) { rejected = true; }
    require(rejected, label);
}
template<class E, class F> void throws_type(F action, const char* label) {
    bool ok = false; try { action(); } catch (const E&) { ok = true; } catch (...) {}
    require(ok, label);
}
// Float comparisons: absolute tolerance, stated per use.
bool near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }
bool near(Vec3 a, Vec3 b, float tol) { return near(a.x, b.x, tol) && near(a.y, b.y, tol) && near(a.z, b.z, tol); }
std::uint32_t bits(float f) { return std::bit_cast<std::uint32_t>(f); }

std::vector<std::uint8_t> fixture() {
    std::ifstream file(SKATE3_TEST_DATA, std::ios::binary);
    if (!file) throw std::runtime_error("Missing synthetic vertex fixture");
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

constexpr float tol = 1e-4f;       // general camera tolerance (unit-scale values)
constexpr float pi = 3.14159265358979f;

std::array<float, 4> project(const Mat4& m, Vec3 p) { return transform(m, {p.x, p.y, p.z, 1.f}); }

void test_projection() {
    const float fov = pi / 2.f, near_plane = 0.1f; // f = 1/tan(45deg) = 1
    const Mat4 p1 = perspective_reverse_z(fov, 1.f, near_plane);
    auto c = transform(p1, {0.f, 0.f, -near_plane, 1.f});
    require(near(c[2] / c[3], 1.f, tol), "Near plane maps to depth 1");
    float prev = 2.f;
    for (float d : {0.1f, 0.5f, 1.f, 10.f, 100.f, 10000.f}) {
        c = transform(p1, {0.f, 0.f, -d, 1.f});
        const float depth = c[2] / c[3];
        require(near(depth, near_plane / d, 1e-6f), "Reverse-Z depth equals near/distance (1e-6)");
        require(depth < prev, "Depth decreases monotonically with distance");
        require(depth > 0.f, "Depth stays positive");
        prev = depth;
    }
    require(prev < 1e-4f, "Far points approach depth 0");
    c = transform(p1, {0.f, 1.f, -1.f, 1.f});
    require(c[1] / c[3] < 0.f && near(c[1] / c[3], -1.f, tol), "Clip Y negated: point above centre has negative ndc y");
    c = transform(p1, {1.f, 0.f, -1.f, 1.f});
    require(near(c[0] / c[3], 1.f, tol), "ndc x for fov 90, aspect 1");
    const Mat4 p2 = perspective_reverse_z(fov, 2.f, near_plane);
    c = transform(p2, {1.f, 0.f, -1.f, 1.f});
    require(near(c[0] / c[3], 0.5f, tol), "Aspect 2 halves ndc x");
    c = transform(p2, {0.f, 1.f, -1.f, 1.f});
    require(near(c[1] / c[3], -1.f, tol), "Aspect does not affect y");
    // Point behind the camera has negative w.
    c = transform(p1, {0.f, 0.f, 1.f, 1.f});
    require(c[3] < 0.f, "Behind camera gives w < 0");
}

void test_view_and_camera() {
    const Vec3 eye{3.f, 4.f, 5.f};
    const Mat4 v = look_to_rh(eye, {0.f, 0.f, 1.f}, {0.f, 1.f, 0.f});
    auto e = project(v, eye);
    require(near(e[0], 0.f, tol) && near(e[1], 0.f, tol) && near(e[2], 0.f, tol) && e[3] == 1.f, "Eye maps to origin");
    auto a = project(v, eye + Vec3{0.f, 0.f, 7.f});
    require(near(a[0], 0.f, tol) && near(a[1], 0.f, tol) && near(a[2], -7.f, tol), "Point ahead maps to (0,0,-d)");
    // Arbitrary direction.
    const Vec3 dir = normalize({1.f, 0.5f, -2.f});
    const Mat4 v2 = look_to_rh(eye, dir, {0.f, 1.f, 0.f});
    a = project(v2, eye + dir * 9.f);
    require(near(a[0], 0.f, tol) && near(a[1], 0.f, tol) && near(a[2], -9.f, tol), "Point ahead on arbitrary axis");

    FreeFlyCamera cam;
    require(near(cam.forward(), {0.f, 0.f, 1.f}, tol), "Yaw 0 forward is +Z");
    require(near(cam.right(), {-1.f, 0.f, 0.f}, tol), "Yaw 0 right is -X (right-handed, Y up)");
    auto r = project(cam.view(), {-2.f, 0.f, 0.f});
    require(r[0] > 0.f, "A point on the right appears at +x in view space");
    require(near(r[0], 2.f, tol), "Right distance preserved in view x");
    auto up = project(cam.view(), {0.f, 3.f, 0.f});
    require(near(up[1], 3.f, tol), "World up maps to view +Y");

    for (float h : {0.f, 0.7f, -1.3f, 2.5f, pi}) {
        const Vec3 f = heading_forward(h);
        require(near(f, {std::sin(h), 0.f, std::cos(h)}, 1e-6f), "heading_forward == (sin h, 0, cos h)");
    }
    require(near(heading_forward(pi * 0.5f), {1.f, 0.f, 0.f}, 1e-6f), "Heading 90deg points +X");

    cam = FreeFlyCamera{};
    cam.rotate(0.f, 10.f);
    const float limit = 89.f * pi / 180.f;
    require(cam.pitch <= limit + 1e-5f && cam.pitch > 1.5f, "Pitch clamps to 89deg (up)");
    cam.rotate(0.f, -100.f);
    require(cam.pitch >= -limit - 1e-5f && cam.pitch < -1.5f, "Pitch clamps to -89deg (down)");
    cam = FreeFlyCamera{};
    cam.rotate(0.5f, 0.25f);
    require(near(cam.yaw, 0.5f, 1e-6f) && near(cam.pitch, 0.25f, 1e-6f), "Rotate accumulates yaw and pitch");
    cam.rotate(2.f * pi + 0.1f, 0.f);
    require(std::fabs(cam.yaw) <= pi + 1e-4f, "Yaw is wrapped");

    cam = FreeFlyCamera{};
    cam.move_local({0.f, 0.f, 2.f});
    require(near(cam.position, {0.f, 0.f, 2.f}, tol), "move_local +z goes forward");
    cam.move_local({1.f, 0.f, 0.f});
    require(near(cam.position, {-1.f, 0.f, 2.f}, tol), "move_local +x goes right");
    cam.move_local({0.f, 3.f, 0.f});
    require(near(cam.position, {-1.f, 3.f, 2.f}, tol), "move_local +y goes world up");
    cam.rotate(0.f, 0.5f);
    cam.move_local({0.f, 5.f, 0.f});
    require(near(cam.position.y, 8.f, tol), "move_local y ignores pitch");

    cam = FreeFlyCamera{};
    cam.position = {10.f, 5.f, -3.f};
    const Vec3 target{-4.f, 9.f, 20.f};
    cam.look_at(target);
    require(near(cam.forward(), normalize(target - cam.position), 1e-4f), "look_at points forward at target");
    const Vec3 before = cam.position;
    cam.look_at(cam.position);
    require(near(cam.position, before, 0.f), "look_at own position is a no-op");

    // pixel_ray through the screen centre equals forward().
    cam.rotate(0.3f, -0.2f);
    const Ray centre = pixel_ray(cam, 49.5f, 29.5f, 100.f, 60.f);
    require(near(centre.direction, cam.forward(), 1e-4f), "Centre pixel ray equals forward");
    require(near(centre.origin, cam.position, 0.f), "Ray originates at camera");
    // Right edge of screen deviates to camera right; top deviates upward.
    const Ray rr = pixel_ray(cam, 99.5f, 29.5f, 100.f, 60.f);
    require(dot(rr.direction, cam.right()) > 0.1f, "Right pixel ray leans right");
    const Ray tr = pixel_ray(cam, 49.5f, 0.5f, 100.f, 60.f);
    require(dot(tr.direction, cross(cam.right(), cam.forward())) > 0.1f, "Top pixel ray leans up");
    require(near(length(rr.direction), 1.f, 1e-5f), "Pixel ray is unit length");

    // A world point along a pixel ray projects back to that pixel's ndc.
    const float W = 160.f, H = 90.f, px = 30.5f - 0.5f, py = 70.5f - 0.5f;
    const Ray pr = pixel_ray(cam, px, py, W, H);
    const Vec3 world = pr.origin + pr.direction * 25.f;
    const auto clip = project(cam.view_projection(W / H), world);
    require(near(clip[0] / clip[3], 2.f * (px + 0.5f) / W - 1.f, 1e-4f), "pixel_ray x agrees with projection");
    require(near(clip[1] / clip[3], 2.f * (py + 0.5f) / H - 1.f, 1e-4f), "pixel_ray y agrees with projection (Vulkan y down)");

    // transform(view_projection, p) == multiply(P,V) applied; and multiply associativity with identity.
    const Mat4 vp = cam.view_projection(1.5f);
    const Mat4 manual = multiply(perspective_reverse_z(cam.fov_y, 1.5f, cam.near_plane), cam.view());
    const std::array<float, 4> pt{1.f, 2.f, 3.f, 1.f};
    const auto t1 = transform(vp, pt);
    const auto t2 = transform(perspective_reverse_z(cam.fov_y, 1.5f, cam.near_plane), transform(cam.view(), pt));
    for (int i = 0; i < 4; ++i) {
        require(vp[static_cast<std::size_t>(i)] == manual[static_cast<std::size_t>(i)], "view_projection == multiply(P,V)");
        require(near(t1[static_cast<std::size_t>(i)], t2[static_cast<std::size_t>(i)], 1e-3f), "transform(VP,p) == P*(V*p) (1e-3)");
    }
    Mat4 identity{}; identity[0] = identity[5] = identity[10] = identity[15] = 1.f;
    require(multiply(identity, vp) == vp && multiply(vp, identity) == vp, "Identity is neutral for multiply");
}

Triangle tri(Vec3 a, Vec3 b, Vec3 c) {
    Triangle t; t.points = {a, b, c}; return t;
}

void test_collision_mesh(const std::vector<std::uint8_t>& bytes) {
    // Fixture triangles: bit-exact copy, 3t+k indexing, packing.
    const CollisionAsset decoded = decode_rwcmset(bytes);
    const CollisionMeshData m = build_collision_mesh(decoded.triangles);
    {
        CollisionAsset scene; // Same optional-metadata case as generated CAS room collision.
        require(std::string(collision_mesh_label(scene,0))=="unnamed","Picking render-only collision without mesh names is safe");
        scene.mesh_names={"floor"};
        require(std::string(collision_mesh_label(scene,0))=="floor","Picking retains a real authored mesh label");
        require(std::string(collision_mesh_label(scene,7))=="unnamed","Picking an unnamed mesh index is safe");
    }

    require(m.vertices.size() == decoded.triangles.size() * 3, "Three vertices per triangle");
    for (std::size_t t = 0; t < decoded.triangles.size(); ++t) {
        const Triangle& tr = decoded.triangles[t];
        for (std::size_t k = 0; k < 3; ++k) {
            const CollisionVertex& v = m.vertices[3 * t + k];
            const Vec3& p = tr.points[k];
            require(bits(v.position[0]) == bits(p.x) && bits(v.position[1]) == bits(p.y) && bits(v.position[2]) == bits(p.z),
                    "Positions copied bit-exactly, vertex 3t+k is triangle t corner k");
            require(v.surface_group == (std::uint32_t{tr.surface} | (std::uint32_t{tr.group} << 16)), "surface|group<<16");
            require((v.mesh_flags & 0xffffu) == tr.mesh, "Mesh index in low 16 bits");
            require(v.edges == (std::uint32_t{tr.edges[0]} | (std::uint32_t{tr.edges[1]} << 8) | (std::uint32_t{tr.edges[2]} << 16)), "Edge bytes packed");
        }
    }
    require(m.vertices[0].surface_group == 0x12344321u, "Fixture surface 0x4321 / group 0x1234 packing");
    require(m.vertices[0].edges == 0x9a4220u, "Fixture edge bytes 20 42 9a packed at 8k");
    std::uint64_t surf = 0;
    for (const Triangle& tr : decoded.triangles) surf += tr.has_surface ? 1u : 0u;
    require(m.triangles_with_edges == 3 && m.triangles_with_surface == surf, "Fixture flag counts consistent");
    require(m.one_sided_triangles == 3, "Fixture one-sided count");
    require(!m.bounds.empty && m.bounds.minimum.x == 0.f && m.bounds.maximum.x == 21.f && m.bounds.maximum.z == 1.f,
            "Fixture bounds (x 0..21, z up to 1)");

    // Hand-built triangles: every flag combination, exact packing.
    Triangle a = tri({-1.5f, 2.f, 3.f}, {4.f, -5.f, 6.25f}, {0.f, 0.f, -7.f});
    a.surface = 0xbeef; a.group = 0xcafe; a.mesh = 0x1234; a.edges = {1, 2, 255};
    a.has_surface = true; a.has_edges = true; a.one_sided = false;
    Triangle b = tri({10.f, 10.f, 10.f}, {11.f, 10.f, 10.f}, {10.f, 11.f, 10.f});
    b.mesh = 0xffff; b.one_sided = true;
    const Triangle c = tri({0.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, {1.f, 0.f, 0.f});
    const std::array<Triangle, 3> list{a, b, c};
    const CollisionMeshData h = build_collision_mesh(list);
    require(h.vertices.size() == 9, "Hand-built vertex count");
    require(h.vertices[0].surface_group == 0xcafebeefu && h.vertices[2].surface_group == 0xcafebeefu, "surface | group<<16 hand-built");
    require(h.vertices[1].mesh_flags == (0x1234u | ((vertex_flags::has_surface | vertex_flags::has_edges) << 16)), "mesh | flags<<16 (surface+edges)");
    require(h.vertices[0].edges == 0x00ff0201u, "Edges byte k at bits 8k");
    require(h.vertices[3].mesh_flags == (0xffffu | (vertex_flags::one_sided << 16)), "Max 16-bit mesh with one_sided flag");
    require(h.vertices[3].surface_group == 0u && h.vertices[3].edges == 0u, "Absent surface/edges pack to zero");
    require(h.vertices[6].mesh_flags == 0u, "No flags, mesh 0");
    require(h.triangles_with_surface == 1 && h.triangles_with_edges == 1 && h.one_sided_triangles == 1, "Flag counts");
    require(bits(h.vertices[1].position[1]) == bits(-5.f) && h.vertices[1].position[2] == 6.25f, "Hand-built position order x,y,z unchanged");
    require(h.bounds.minimum.x == -1.5f && h.bounds.minimum.y == -5.f && h.bounds.minimum.z == -7.f, "Bounds minimum");
    require(h.bounds.maximum.x == 11.f && h.bounds.maximum.y == 11.f && h.bounds.maximum.z == 10.f, "Bounds maximum");
    require(sizeof(CollisionVertex) == 24 && sizeof(LineVertex) == 16, "Vertex layout sizes");

    const CollisionMeshData none = build_collision_mesh({});
    require(none.vertices.empty() && none.bounds.empty, "Empty input gives empty mesh and bounds");

    Triangle big = c; big.mesh = 0x10000;
    throws_type<std::length_error>([&] { build_collision_mesh(std::span<const Triangle>(&big, 1)); }, "Mesh index > 0xffff throws length_error");
    Triangle ok = c; ok.mesh = 0xffff;
    require(build_collision_mesh(std::span<const Triangle>(&ok, 1)).vertices.size() == 3, "Mesh index 0xffff accepted");

    // Input is not reordered or re-wound; negative zero and NaN payload bits survive.
    Triangle weird = tri({-0.f, 1.f, 2.f}, {3.f, 4.f, 5.f}, {6.f, 7.f, 8.f});
    const auto wm = build_collision_mesh(std::span<const Triangle>(&weird, 1));
    require(bits(wm.vertices[0].position[0]) == 0x80000000u, "Negative zero preserved (no axis/sign conversion)");
    require(wm.vertices[0].position[0] == -0.f && wm.vertices[2].position[2] == 8.f, "Corner order preserved");

    // Bounds::include.
    Bounds bd; require(bd.empty, "Bounds start empty");
    bd.include({1.f, 2.f, 3.f}); bd.include({-1.f, 5.f, 3.f});
    require(!bd.empty && bd.minimum.x == -1.f && bd.maximum.y == 5.f && bd.minimum.z == 3.f && bd.maximum.z == 3.f, "Bounds::include");

    // corner_order_normal = (p1-p0) x (p2-p0): (0,0,1) x (1,0,0) = (0,1,0).
    const Vec3 n = corner_order_normal(c);
    require(near(n, {0.f, 1.f, 0.f}, 0.f), "CCW-in-XZ-from-+Y triangle has +Y corner-order normal");
    const Triangle flipped = tri(c.points[0], c.points[2], c.points[1]);
    require(near(corner_order_normal(flipped), {0.f, -1.f, 0.f}, 0.f), "Swapped corners flip normal sign");
    const Triangle scaled = tri({0.f, 0.f, 0.f}, {0.f, 0.f, 2.f}, {3.f, 0.f, 0.f});
    require(near(corner_order_normal(scaled), {0.f, 6.f, 0.f}, 0.f), "Normal is unnormalized (area scaled)");
}

std::uint32_t lowbyte(std::uint32_t v) { return v & 0xffu; }

void test_gizmos() {
    std::vector<LineVertex> v;
    append_axes(v, {1.f, 2.f, 3.f}, 5.f);
    require(v.size() == 6, "Axes: 6 vertices");
    const float exp[6][3] = {{1, 2, 3}, {6, 2, 3}, {1, 2, 3}, {1, 7, 3}, {1, 2, 3}, {1, 2, 8}};
    for (std::size_t i = 0; i < 6; ++i)
        require(v[i].position[0] == exp[i][0] && v[i].position[1] == exp[i][1] && v[i].position[2] == exp[i][2], "Axes endpoints");
    require(v[0].rgba == v[1].rgba && v[2].rgba == v[3].rgba && v[4].rgba == v[5].rgba, "Axis colour constant per line");
    require(lowbyte(v[0].rgba) == 0xffu && ((v[0].rgba >> 8) & 0xffu) < 0x80u && ((v[0].rgba >> 16) & 0xffu) < 0x80u, "X axis is red (R in low byte)");
    require(((v[2].rgba >> 8) & 0xffu) == 0xffu && lowbyte(v[2].rgba) < 0x80u, "Y axis is green");
    require(((v[4].rgba >> 16) & 0xffu) == 0xffu && lowbyte(v[4].rgba) < 0x80u, "Z axis is blue");
    require((v[0].rgba >> 24) == 0xffu, "Opaque alpha");

    std::vector<LineVertex> s;
    const Vec3 spawn{10.f, 1.f, -4.f};
    const float heading = 0.9f, size = 2.f;
    append_spawn_marker(s, spawn, heading, size);
    require(s.size() == 2 + 6 + 6, "Spawn marker: post + axes + 3 arrow lines");
    require(s[0].position[0] == 10.f && s[1].position[1] == 1.f + size * 4.f, "Spawn post goes straight up");
    // Arrow shaft is vertices 8,9 (yellow); tip along heading_forward.
    const Vec3 tip{s[9].position[0], s[9].position[1], s[9].position[2]};
    const Vec3 start{s[8].position[0], s[8].position[1], s[8].position[2]};
    require(near(start, spawn + Vec3{0.f, size * 0.05f, 0.f}, 1e-5f), "Arrow starts at spawn (lifted)");
    const Vec3 dirv = tip - start;
    require(near(dirv, heading_forward(heading) * (size * 2.f), 1e-4f), "Arrow tip lies along heading_forward (1e-4)");
    require(s[8].rgba == s[9].rgba && s[8].rgba == s[10].rgba && s[8].rgba == s[13].rgba, "Arrow is a single colour");
    require(s[8].rgba != v[0].rgba && s[8].rgba != v[2].rgba && s[8].rgba != v[4].rgba, "Arrow colour distinct from axes");
    // Arrow head barbs start at tip.
    require(s[10].position[0] == s[9].position[0] && s[12].position[2] == s[9].position[2], "Arrowhead barbs begin at tip");

    std::vector<LineVertex> b;
    append_bounds(b, Bounds{});
    require(b.empty(), "Empty bounds appends nothing");
    Bounds bd; bd.include({0.f, 0.f, 0.f}); bd.include({2.f, 3.f, 4.f});
    append_bounds(b, bd);
    require(b.size() == 24, "Bounds: 12 edges, 24 vertices");
    for (const auto& lv : b) {
        require((lv.position[0] == 0.f || lv.position[0] == 2.f) && (lv.position[1] == 0.f || lv.position[1] == 3.f) &&
                (lv.position[2] == 0.f || lv.position[2] == 4.f), "Bounds vertices are box corners");
    }
    for (std::size_t i = 0; i < 24; i += 2) {
        int differing = 0;
        for (std::size_t a = 0; a < 3; ++a) differing += b[i].position[a] != b[i + 1].position[a];
        require(differing == 1, "Each bounds line is axis aligned");
        require(b[i].rgba == b[0].rgba, "Bounds uniform colour");
    }
    append_bounds(b, bd);
    require(b.size() == 48, "append_bounds appends rather than replaces");
}

// ---- PNG helpers ----
std::uint32_t be32(const std::vector<std::uint8_t>& d, std::size_t at) {
    return (std::uint32_t{d[at]} << 24) | (std::uint32_t{d[at + 1]} << 16) | (std::uint32_t{d[at + 2]} << 8) | d[at + 3];
}
struct Chunk { std::string type; std::vector<std::uint8_t> data; };
std::vector<Chunk> parse_chunks(const std::vector<std::uint8_t>& png) {
    std::vector<Chunk> out;
    std::size_t at = 8;
    while (at < png.size()) {
        require(at + 12 <= png.size(), "Chunk header fits");
        const std::uint32_t len = be32(png, at);
        require(at + 12 + len <= png.size(), "Chunk body fits");
        Chunk c;
        c.type.assign(reinterpret_cast<const char*>(&png[at + 4]), 4);
        c.data.assign(png.begin() + static_cast<std::ptrdiff_t>(at + 8), png.begin() + static_cast<std::ptrdiff_t>(at + 8 + len));
        const std::uint32_t stored = be32(png, at + 8 + len);
        const std::uint32_t actual = crc32(std::span(png).subspan(at + 4, std::size_t{len} + 4));
        require(stored == actual, "Chunk CRC valid");
        out.push_back(std::move(c));
        at += 12 + std::size_t{len};
    }
    require(at == png.size(), "No trailing PNG bytes");
    return out;
}
std::uint32_t adler32(const std::vector<std::uint8_t>& d) {
    std::uint32_t a = 1, b = 0;
    for (std::uint8_t v : d) { a = (a + v) % 65521u; b = (b + a) % 65521u; }
    return (b << 16) | a;
}
// Parses the zlib stream of stored blocks; returns the raw scanlines and counts blocks.
std::vector<std::uint8_t> inflate_stored(const std::vector<std::uint8_t>& z, std::size_t& blocks) {
    require(z.size() >= 2 + 5 + 4, "zlib stream minimum size");
    require((z[0] & 0x0f) == 8 && ((std::uint32_t{z[0]} << 8) | z[1]) % 31 == 0, "zlib header: deflate, valid FCHECK");
    std::vector<std::uint8_t> raw;
    std::size_t at = 2; blocks = 0;
    bool last = false;
    while (!last) {
        require(at + 5 <= z.size(), "Stored block header fits");
        const std::uint8_t hdr = z[at];
        require((hdr & 0x06) == 0, "Block type is stored (00)");
        last = (hdr & 1) != 0;
        const std::uint32_t len = z[at + 1] | (std::uint32_t{z[at + 2]} << 8);
        const std::uint32_t nlen = z[at + 3] | (std::uint32_t{z[at + 4]} << 8);
        require((len ^ 0xffffu) == nlen, "Stored block LEN/NLEN consistent");
        at += 5;
        require(at + len <= z.size(), "Stored block data fits");
        raw.insert(raw.end(), z.begin() + static_cast<std::ptrdiff_t>(at), z.begin() + static_cast<std::ptrdiff_t>(at + len));
        at += len; ++blocks;
    }
    require(at + 4 == z.size(), "Adler-32 trailer is exactly the last 4 bytes");
    require(be32(z, at) == adler32(raw), "zlib Adler-32 matches stored data");
    return raw;
}
std::vector<std::uint8_t> gradient(std::uint32_t w, std::uint32_t h) {
    std::vector<std::uint8_t> px(std::size_t{w} * h * 4);
    for (std::size_t i = 0; i < px.size(); ++i) px[i] = static_cast<std::uint8_t>((i * 7 + i / 13) & 0xff);
    return px;
}

void roundtrip(std::uint32_t w, std::uint32_t h, std::size_t expect_min_blocks, const char* label) {
    const auto px = gradient(w, h);
    const auto png = encode_png_rgba(px, w, h);
    require(png.size() > 8 + 25 + 12, label);
    const std::array<std::uint8_t, 8> sig{0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    require(std::equal(sig.begin(), sig.end(), png.begin()), "PNG signature");
    const auto chunks = parse_chunks(png);
    require(chunks.size() == 3 && chunks[0].type == "IHDR" && chunks[1].type == "IDAT" && chunks[2].type == "IEND", "Chunk order IHDR IDAT IEND");
    const auto& ih = chunks[0].data;
    require(ih.size() == 13 && be32(ih, 0) == w && be32(ih, 4) == h, "IHDR width/height big-endian");
    require(ih[8] == 8 && ih[9] == 6 && ih[10] == 0 && ih[11] == 0 && ih[12] == 0, "IHDR 8-bit RGBA, deflate, adaptive, no interlace");
    require(chunks[2].data.empty(), "IEND is empty");
    const std::array<std::uint8_t, 12> iend{0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xae, 0x42, 0x60, 0x82};
    require(std::equal(iend.begin(), iend.end(), png.end() - 12), "IEND is the final 12 bytes with canonical CRC");
    std::size_t blocks = 0;
    const auto raw = inflate_stored(chunks[1].data, blocks);
    require(blocks >= expect_min_blocks, "Expected number of stored blocks");
    require(raw.size() == (std::size_t{w} * 4 + 1) * h, "Raw size = (4w+1)*h");
    for (std::uint32_t y = 0; y < h; ++y) {
        const std::size_t row = std::size_t{y} * (std::size_t{w} * 4 + 1);
        require(raw[row] == 0, "Scanline filter byte is 0 (none)");
        require(std::equal(raw.begin() + static_cast<std::ptrdiff_t>(row + 1), raw.begin() + static_cast<std::ptrdiff_t>(row + 1 + std::size_t{w} * 4),
                           px.begin() + static_cast<std::ptrdiff_t>(std::size_t{y} * w * 4)), "Pixels round-trip");
    }
}

void test_png() {
    const std::string s = "123456789";
    require(crc32({reinterpret_cast<const std::uint8_t*>(s.data()), s.size()}) == 0xCBF43926u, "crc32(\"123456789\") == 0xCBF43926");
    require(crc32({}) == 0u, "crc32 of empty input is 0");

    roundtrip(1, 1, 1, "1x1 PNG");
    roundtrip(7, 5, 1, "7x5 PNG");
    // 200*4+1 = 801 bytes/row * 100 = 80100 > 65535: needs two stored blocks.
    roundtrip(200, 100, 2, "Multi-block PNG");
    // Exactly at the 65535 boundary: width 4095 -> 16381 b/row; 65535 = 16381*4 + 11 -> not aligned, use 3 blocks via 170000 bytes.
    roundtrip(300, 150, 3, "Three-block PNG");

    const std::vector<std::uint8_t> one(4, 0);
    rejects([&] { encode_png_rgba(one, 0, 1); }, "Zero width rejected");
    rejects([&] { encode_png_rgba(one, 1, 0); }, "Zero height rejected");
    throws_type<std::invalid_argument>([&] { encode_png_rgba(one, 2, 1); }, "Buffer too small throws invalid_argument");
    throws_type<std::invalid_argument>([&] { encode_png_rgba(std::vector<std::uint8_t>(9), 1, 2); }, "Buffer too large throws invalid_argument");

    // write_png_rgba writes the same bytes as encode_png_rgba.
    const auto px = gradient(3, 3);
    const auto path = std::filesystem::temp_directory_path() / "skate3_rendering_tests_out.png";
    write_png_rgba(path, px, 3, 3);
    std::ifstream f(path, std::ios::binary);
    const std::vector<std::uint8_t> disk{std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    f.close();
    std::error_code ec; std::filesystem::remove(path, ec);
    require(disk == encode_png_rgba(px, 3, 3), "write_png_rgba file equals encode_png_rgba");
    rejects([&] { write_png_rgba(std::filesystem::temp_directory_path() / "skate3_no_such_dir_xyz" / "a.png", px, 3, 3); }, "Unwritable path throws");
}

void test_render_resolution() {
    using Mode = RenderResolution::Mode;
    const RenderResolution native{};
    require(native.mode == Mode::match_output, "Default resolution policy is native (the 720p parity mode is gone)");
    require(native.aspect == RenderResolution::Aspect::follow_output, "Default aspect follows the output (widescreen fix)");
    // Widescreen fix: the whole window is rendered, whatever its aspect.
    for (Extent out : {Extent{2560, 1080}, Extent{3440, 1440}, Extent{5120, 1440}, Extent{1920, 1200}, Extent{1024, 768}, Extent{1280, 1024}}) {
        const Extent e = internal_extent(native, out);
        require(e.width == out.width && e.height == out.height, "Native follows a non-16:9 window");
        const Rect shown = fit_preserving_aspect(e, out);
        require(shown.x == 0 && shown.y == 0 && shown.width == out.width && shown.height == out.height,
                "The aspect-following image fills the window (no bars)");
    }
    const RenderResolution native_boxed{Mode::match_output, {}, RenderResolution::Aspect::pillarbox};
    require(internal_extent(native_boxed, {2560, 1080}).width == 1920 && internal_extent(native_boxed, {2560, 1080}).height == 1080,
            "Native + pillarbox renders the largest 16:9 image inside the window");

    // The 16:9 frame at the image's height (TU3's 4:3 mode shows stage x 160..1120 of 1280).
    require(frame_x_scale({1280, 720}) == 1.f && frame_x_scale({1920, 1080}) == 1.f, "16:9 frame scale is exactly 1");
    require(near(frame_x_scale({1706, 720}) * 1706.f, 1280.f, 1e-3f), "Wide image: the 1280 stage spans 1280 of 1706 pixels");
    require(near(frame_x_scale({960, 720}), 1280.f / 960.f, 1e-6f), "4:3: the stage is cropped to its centre 960");
    const ReferenceFrame same = reference_frame({1280, 720}), wide = reference_frame({1706, 720}), narrow = reference_frame({960, 720});
    require(same.x_scale == 1.f && same.y_scale == 1.f, "16:9 video fills a 16:9 image");
    require(near(wide.x_scale * 1706.f, 1280.f, 1e-3f) && wide.y_scale == 1.f, "16:9 video is pillarboxed on a wide image");
    require(narrow.x_scale == 1.f && near(narrow.y_scale * 720.f, 540.f, 1e-3f), "16:9 video is letterboxed to 960x540 in 4:3 (TU3)");

    // main.apt Screen_EdgeOffset (assets::apt_screen_edge_offset): TU3 passes 0 at 16:9 and 136 in its 960x720 mode.
    assets::set_apt_screen({1280, 720});
    require(assets::apt_screen_edge_offset() == 0.0, "Edge offset 0 at 16:9");
    assets::set_apt_screen({960, 720});
    require(assets::apt_screen_edge_offset() == 136.0, "Edge offset 136 in TU3's 4:3 mode");
    require(assets::apt_hud_edge_offset() == 136.0, "HUD edge offset is TU3's below 16:9 too");
    assets::set_apt_screen({1706, 720});
    require(assets::apt_hud_edge_offset() == -181.0, "HUD edge offset reaches past the stage on 21:9");
    require(assets::apt_screen_edge_offset() == 0.0, "Menus keep the 16:9 layout on 21:9");
    assets::set_apt_screen({1920, 1080});
    require(assets::apt_screen_edge_offset() == 0.0, "Edge offset 0 at any 16:9 size");
    // TimerHUD text (GetTimeFromFloat 82663BC0 ceil, BuildTimeFormatString 8290EB38: every field is 2 wide).
    require(assets::timer_hud_text(20.f) == "20" && assets::timer_hud_text(1.2f) == "02" && assets::timer_hud_text(9.f) == "09",
            "Timer seconds always print 2 digits");
    require(assets::timer_hud_text(80.f) == "01:20" && assets::timer_hud_text(0.f) == "00", "Timer minutes then 2-digit seconds");
    // hud2/homscoring metric rows: GetLocalizedTime 825AAC08 -> BuildTimeFormatString 8290EB38 with hundredths.
    require(assets::HudHomScoringScreen::time_text(5.75) == "05.75" && assets::HudHomScoringScreen::time_text(0.25) == "00.25",
            "HoM times: 2-digit seconds and hundredths");
    require(assets::HudHomScoringScreen::time_text(65.5) == "01:05.50" && assets::HudHomScoringScreen::time_text(0.0).empty() &&
            assets::HudHomScoringScreen::time_text(-3.0).empty(), "HoM times: minutes, nothing at zero");
    // The game's texts with numbers in them (LocalizerManager::FormatString 8290C9A0).
    require(assets::fe_format("Score {0:points} HoM Points", {"50000"}) == "Score 50,000 HoM Points" && assets::fe_format("{0:d}ft Drop", {"40"}) == "40ft Drop" &&
            assets::fe_format("{0:s} is leading: {1:points} pts", {"7", "1234567"}) == "7 is leading: 1,234,567 pts", "Whole numbers in the game's texts");
    require(assets::fe_format("Stay within {0:distance.1}", {"100"}) == "Stay within 300.0 ft" && assets::fe_format("Do a {0:distance} Grind", {"18"}, 0) == "Do a 18.0 m Grind" &&
            assets::fe_format("Dark Catch for {0:time}", {"1.5"}) == "Dark Catch for 1.5 s" && assets::fe_format("{0:time}", {"1:05.00"}) == "1:05.00" &&
            assets::fe_format("({0:d})", {}) == "()", "Distances and times in the game's texts");
    require(assets::fe_distance(8.14, 1) == "24.3 ft" && assets::fe_distance(8.14, 0) == "8.1 m" && assets::fe_distance(-1., 0) == "0.0 m" &&
            assets::fe_distance(1234.5, 1) == "3,703.5 ft", "A distance is rounded in metres before it becomes feet");
    require(assets::fe_number(0.25, 1) == "0.3" && assets::fe_number(0.04, 1) == "0.0" && assets::fe_number(-1234.5) == "-1,235" && assets::fe_number(1234.56, 2) == "1,234.56",
            "Numbers: separators and rounding");
    assets::set_apt_screen(parity_extent);
    for (Extent out : {Extent{1920, 1080}, Extent{2560, 1440}, Extent{3840, 2160}, Extent{1280, 1024}}) {
        const Extent e = internal_extent(native, out);
        require(e.width == out.width && e.height == out.height, "Native mode renders every pass at output size (no upscale)");
    }
    const RenderResolution fixed{Mode::fixed, {2560, 1440}};
    require(internal_extent(fixed, {1280, 720}).width == 2560, "Fixed mode renders at its own size");
    require(internal_extent(native, {0, 900}).width == 0 && internal_extent(native, {1600, 0}).height == 0,
            "Zero-size output pauses rendering");

    Rect r = fit_preserving_aspect({1280, 720}, {1280, 720});
    require(r.x == 0 && r.y == 0 && r.width == 1280 && r.height == 720, "Same size presents 1:1");
    r = fit_preserving_aspect({1280, 720}, {2560, 1440});
    require(r.x == 0 && r.y == 0 && r.width == 2560 && r.height == 1440, "Exact 2x fills output");
    r = fit_preserving_aspect({1280, 720}, {1280, 1024});
    require(r.x == 0 && r.width == 1280 && r.height == 720 && r.y == 152, "Letterbox for taller output");
    r = fit_preserving_aspect({1280, 720}, {2000, 720});
    require(r.y == 0 && r.height == 720 && r.width == 1280 && r.x == 360, "Pillarbox for wider output");
    r = fit_preserving_aspect({1280, 720}, {1366, 768});
    require(r.x == 0 && r.y == 0 && r.width == 1366 && r.height == 768, "A bar under one source pixel is not drawn");

    const Rect p{0, 152, 1280, 720};
    require(!output_to_internal(10.f, 100.f, p, {1280, 720}), "Click on letterbox bar maps to nothing");
    auto px = output_to_internal(640.f, 152.f + 360.f, p, {1280, 720});
    require(px && near(px->first, 640.f, 0.f) && near(px->second, 360.f, 0.f), "Centre click maps to internal centre");
    px = output_to_internal(1000.f, 500.f, {0, 0, 2560, 1440}, {1280, 720});
    require(px && near(px->first, 500.f, 0.f) && near(px->second, 250.f, 0.f), "Scaled presentation maps back to internal pixels");
    require(std::string(mode_name(Mode::match_output)) == "native-output", "Mode names");
}

void test_debug_draw_and_snapshot() {
    DebugDraw d;
    d.line({0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, debug_colour::red);
    d.point({0.f, 0.f, 0.f}, 1.f, debug_colour::white);
    require(d.tested().size() == 2 && d.on_top().size() == 6, "line is depth-tested, point defaults to on-top");
    d.box({0.f, 0.f, 0.f}, {1.f, 2.f, 3.f}, identity_basis, debug_colour::green);
    require(d.tested().size() == 2 + 24, "box = 12 edges");
    bool corner = false;
    for (const auto& v : d.tested()) corner |= v.position[0] == 1.f && v.position[1] == 2.f && v.position[2] == 3.f;
    require(corner, "box corner at +half extents");
    d.sphere({0.f, 0.f, 0.f}, 2.f, debug_colour::blue, DebugDepth::tested, 8);
    bool on_sphere = true;
    for (std::size_t i = 26; i < d.tested().size(); ++i) {
        const auto& p = d.tested()[i].position;
        on_sphere &= near(std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), 2.f, 1e-4f);
    }
    require(on_sphere, "sphere vertices lie on the radius (1e-4)");
    d.clear();
    require(d.segment_count() == 0, "clear empties both lists");

    // Quaternion conventions: 90 degrees about +Y maps local +Z to world +X (right-handed).
    const float s = std::sqrt(0.5f);
    const float xyzw[4] = {0.f, s, 0.f, s}, wxyz[4] = {s, 0.f, s, 0.f};
    const Basis a = quaternion_to_basis(xyzw, QuaternionOrder::xyzw), b = quaternion_to_basis(wxyz, QuaternionOrder::wxyz);
    require(near(a[2], {1.f, 0.f, 0.f}, 1e-6f) && near(a[0], {0.f, 0.f, -1.f}, 1e-6f) && near(a[1], {0.f, 1.f, 0.f}, 1e-6f),
            "xyzw quaternion -> basis");
    require(near(b[2], a[2], 1e-6f) && near(b[0], a[0], 1e-6f), "wxyz order gives the same basis");
    const float zero[4] = {0.f, 0.f, 0.f, 0.f};
    require(near(quaternion_to_basis(zero, QuaternionOrder::xyzw)[0], {1.f, 0.f, 0.f}, 0.f), "zero quaternion -> identity");

    TransformSnapshot snap;
    snap.bodies.push_back(BodyTransform{1});
    require(validate_snapshot(snap).empty(), "valid snapshot");
    snap.bodies.push_back(BodyTransform{1});
    require(!validate_snapshot(snap).empty(), "duplicate stable_id rejected");
    snap.bodies.pop_back();
    snap.conventions.handedness = Handedness::left;
    require(!validate_snapshot(snap).empty(), "left-handed snapshot rejected, not converted");
    snap.conventions.handedness = Handedness::right;
    snap.conventions.same_space_as_collision = false;
    require(!validate_snapshot(snap).empty(), "foreign space rejected");
    snap.conventions.same_space_as_collision = true;
    snap.bodies[0].position[1] = std::numeric_limits<float>::quiet_NaN();
    require(!validate_snapshot(snap).empty(), "non-finite position rejected");

    DebugDraw bodies;
    BodyTransform t{7};
    t.position[0] = 5.f;
    draw_body(bodies, t, {BodyShape::Kind::box, {0.5f, 0.5f, 0.5f}}, QuaternionOrder::xyzw);
    require(bodies.tested().size() == 24 && bodies.on_top().size() == 6, "body box + orientation axes");
    require(bodies.on_top()[0].position[0] == 5.f, "body drawn at its position");
}

void test_university() {
    const std::filesystem::path path = SKATE3_PRIVATE_UNIVERSITY;
    if (!std::filesystem::exists(path)) {
        ++skipped;
        std::cout << "SKIP University checks (" << path.string() << " not present)\n";
        return;
    }
    const CollisionAsset asset = load_collision_asset(path);
    require(asset.triangles.size() == 1133649, "University triangle count 1133649");
    require(collision_fingerprint(asset.triangles) == 0xb55b2ddd9b1c96d1ull, "University fingerprint 0xb55b2ddd9b1c96d1");
    const CollisionMeshData m = build_collision_mesh(asset.triangles);
    require(m.vertices.size() == 3 * asset.triangles.size(), "University vertex count == 3*triangles");
    require(!m.bounds.empty, "University bounds non-empty");
    const Vec3 sp = asset.spawn;
    require(sp.x >= m.bounds.minimum.x && sp.x <= m.bounds.maximum.x && sp.y >= m.bounds.minimum.y && sp.y <= m.bounds.maximum.y &&
            sp.z >= m.bounds.minimum.z && sp.z <= m.bounds.maximum.z, "University bounds contain spawn");
    for (std::size_t t : {std::size_t{0}, asset.triangles.size() / 2, asset.triangles.size() - 1})
        for (std::size_t k = 0; k < 3; ++k)
            require(bits(m.vertices[3 * t + k].position[1]) == bits(asset.triangles[t].points[k].y), "University sampled vertices bit-exact");
}
// Glass material preparation and transparent ordering (docs/rendering/GLASS.md).
void test_glass_materials() {
    assets::SkateMap map;
    map.materials.resize(5);
    map.textures.resize(2);
    map.textures[0].width = 2, map.textures[0].height = 12; // complete six-face strip
    map.textures[1].width = map.textures[1].height = 2;     // single face
    for (std::uint32_t i = 0; i < 4; ++i) {
        auto& r = map.materials[i].retail.emplace();
        r.family = i == 3 ? 0u : 13u;
        r.bindings.push_back({"environment", i == 2 ? 2u : 1u, 0, false, false});
        r.bindings.push_back({"specular", 2, 0, false, false});
    }
    map.materials[3].retail->shader = "environment.transparent";
    map.materials[0].retail->render_flags = 4;
    map.materials[4].retail.emplace().family = 0; // other shader: unchanged
    map.materials[4].retail->shader = "environment.default";
    for (std::uint32_t i = 0; i < 5; ++i)
        for (unsigned v = 0; v < 3; ++v) {
            assets::SkateVertex vertex{};
            vertex.material = i + 1;
            map.geometry.indices.push_back(static_cast<std::uint32_t>(map.geometry.vertices.size()));
            map.geometry.vertices.push_back(vertex);
        }
    const VisualMapData data = build_visual_map(map);
    require(data.environment_textures == std::vector<std::uint32_t>{1} && data.materials[1].environment == 1 &&
            data.materials[2].environment == 1, "Shared complete cube bound once");
    require(data.materials[3].environment == 0, "Single-face environment is not fabricated into a cube");
    require(data.materials[4].family == 16 && data.materials[4].environment == 0 && data.materials[4].specular == 2,
            "Exact legacy environment.transparent maps to family 16, channels kept");
    require(data.materials[5].family == 0, "Other shaders keep their family");
    require((data.materials[1].flags & visual_material_flags::two_sided) && !(data.materials[2].flags & visual_material_flags::two_sided),
            "Retail two-sided flag retained per material");

    std::array<BlendTriangle, 3> triangles{BlendTriangle{{0, 1, 2}, {0, 0, 1}}, BlendTriangle{{3, 4, 5}, {0, 0, 3}},
                                           BlendTriangle{{6, 7, 8}, {0, 0, 3}}};
    std::array<float, 16> vp{};
    vp[11] = 1.f; // clip w = z
    require(sort_blend_triangles(triangles, vp) == std::vector<std::uint32_t>{3, 4, 5, 6, 7, 8, 0, 1, 2},
            "Far-to-near clip-w order, equal depths stable");
    vp[11] = -1.f;
    require(sort_blend_triangles(triangles, vp) == std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5, 6, 7, 8},
            "Reversed view reverses transparency order");
    // a skater at 2 m: the triangle at 1 m is in front of him, unless a corner reaches past him
    vp[11] = 1.f;
    std::size_t behind = 0;
    (void)sort_blend_triangles(triangles, vp, &behind);
    require(behind == 9, "No skater known: every blended triangle counts as behind him");
    require(sort_blend_triangles(triangles, vp, &behind, 2.f) == std::vector<std::uint32_t>{3, 4, 5, 6, 7, 8, 0, 1, 2} && behind == 6,
            "Blended triangles wholly nearer than the skater come last");
    triangles[0].reach = 1.5f;
    (void)sort_blend_triangles(triangles, vp, &behind, 2.f);
    require(behind == 9, "A triangle that reaches past the skater counts as behind him");
    triangles[0].reach = 0.f;
    triangles[1].reach = 5.f; // a long pane past the skater between two small ones in front of him
    triangles[2].centre.z = 1.5f;
    triangles[1].centre.z = 1.2f;
    require(sort_blend_triangles(triangles, vp, &behind, 2.f) == std::vector<std::uint32_t>{3, 4, 5, 6, 7, 8, 0, 1, 2} && behind == 3,
            "The ones in front stay far to near after the rest");
    VisualMapData corner;
    corner.vertices.resize(3);
    corner.vertices[1].position[0] = 3.f;
    corner.vertices[2].position[1] = 3.f;
    corner.blend_indices = {0, 1, 2};
    corner.map_blend_count = 3;
    const auto built = build_blend_triangles(corner);
    require(built.size() == 1 && std::abs(built[0].reach - std::sqrt(5.f)) < 1.e-4f, "A blended triangle's reach is its farthest corner");
}
void test_shrub_and_water_materials() {
    using namespace skate3::assets;
    SkateMap map;map.materials.resize(3);map.textures.resize(1);map.textures[0].width=2;map.textures[0].height=12;
    auto& shrub=map.materials[0];shrub.alpha_mode=1;shrub.alpha_cutoff=.5f;shrub.retail.emplace().shader="environmentsimple.alphatest";
    for(unsigned i=1;i<3;++i){auto& m=map.materials[i];auto& r=m.retail.emplace();r.family=i==1?30u:33u;r.bindings.push_back({"environment",1,0,false,false});}
    const auto result=build_visual_map(map);
    require(result.materials[1].alpha_mode==1&&result.materials[1].alpha_cutoff==30.f/255.f,"Alpha-tested shrubs retain the reference coverage threshold");
    require(result.materials[2].environment==1&&result.materials[3].environment==1,"Both original water families bind their complete environment cube");
    require(result.environment_textures.size()==1,"Water families share the same cube descriptor");
    map.textures[0].height=2;const auto partial=build_visual_map(map);
    require(partial.environment_textures.empty()&&partial.materials[2].environment==0&&partial.materials[3].environment==0,"Partial water reflection strips remain unsupported");
}

void test_native_world_bindings() {
    assets::SkateMap map;map.materials.resize(3);map.textures.resize(3);
    map.textures[0].width=2;map.textures[0].height=12; // real cube strip
    map.textures[1].width=map.textures[1].height=2; // not a cube
    map.textures[2].width=256;map.textures[2].height=1; // input bank
    for(std::size_t i=0;i<3;++i){auto& m=map.materials[i];m.native_world_params=3;
        auto& r=m.retail.emplace();r.family=i==0?5u:6u;r.bindings.push_back({"environment",i==2?2u:1u,0,false,false});}
    assets::SkaterModel actor;actor.materials.push_back({"Actor",1,0,.5f});actor.textures.resize(2);
    actor.materials[0].native_params=2;actor.materials[0].dynamic_lit=true;
    const auto data=build_visual_map(map,&actor);
    require(data.environment_textures==std::vector<std::uint32_t>{1},"Native reflective families share the actual cube, excluding a single-face source");
    require(data.materials[1].environment==1&&data.materials[2].environment==1&&data.materials[3].environment==0,"Reflective cube descriptor IDs stay distinct from 2D texture IDs");
    for(std::size_t i=1;i<=3;++i)require(data.materials[i].reserved[1]==3&&(data.materials[i].flags&visual_material_flags::native_world),"Map input bank stays in map texture namespace when an actor is appended");
    require(data.materials[4].reserved[1]==5&&!(data.materials[4].flags&visual_material_flags::native_world),"Appended actor bank rebases independently and never selects world ALU");
}
// research/UV_SCROLL_TICKER.md: a scrollincandescent material keeps its pixel path and gets the UV scroll flag with its bank.
void test_uv_scroll_material() {
    assets::SkateMap map;map.materials.resize(2);map.textures.resize(3);
    map.textures[2].width=256;map.textures[2].height=1; // input bank (id 3)
    map.materials[0].uv_scroll_params=3;map.materials[0].retail.emplace().family=14u;
    map.materials[1].native_world_params=3;map.materials[1].retail.emplace().family=1u;
    const auto data=build_visual_map(map);
    require(data.materials[1].reserved[1]==3&&(data.materials[1].flags&visual_material_flags::uv_scroll)&&
            !(data.materials[1].flags&visual_material_flags::native_world),"A UV scroll material carries its bank without selecting a native program");
    require(!(data.materials[2].flags&visual_material_flags::uv_scroll),"Other world materials do not scroll");
}
// research/TREE_ANIMATION.md: a treeanimate material sways only with its native bank (m_params rows) and decoded weights.
void test_tree_animate_material() {
    assets::SkateMap map;map.materials.resize(3);map.textures.resize(3);
    map.textures[2].width=256;map.textures[2].height=1; // input bank (id 3)
    for(auto& m:map.materials)m.retail.emplace().family=10u;
    map.materials[0].native_world_params=3;map.materials[0].tree_animation=true;
    map.materials[1].native_world_params=3; // treeanimate without the sway inputs: the frozen bridge
    map.materials[2].tree_animation=true;   // no bank: never flagged
    const auto data=build_visual_map(map);
    require((data.materials[1].flags&visual_material_flags::tree_animate)&&(data.materials[1].flags&visual_material_flags::native_world),"A treeanimate material with its inputs sways");
    require(!(data.materials[2].flags&visual_material_flags::tree_animate)&&!(data.materials[3].flags&visual_material_flags::tree_animate),"Trees without the sway inputs or a bank stay still");
}
// RECOVERED rule of Sk8::WorldPresentation::Update 0x82791628 (render::world_presentation_step).
void test_world_presentation_step() {
    const float k=std::bit_cast<float>(0x3C888889u);
    require(world_presentation_step(65.f,1.f,64.f,1.f)==k,"One 60 Hz frame steps 0.016666668");
    require(world_presentation_step(66.f,0.f,64.f,1.f)==k,"Frame and fraction add before the 1/60 scale");
    require(world_presentation_step(78.f,.5f,64.f,.25f)==(.25f+14.f)*k,"Fourteen frames still step");
    require(world_presentation_step(79.f,0.f,64.f,0.f)==0.f&&world_presentation_step(49.f,0.f,64.f,0.f)==0.f,"A jump of 15 frames either way steps 0");
    require(world_presentation_step(64.f,.25f,64.f,.75f)==.5f*k,"A backward fraction steps its magnitude (fsel abs)");
    require(world_presentation_step(64.f,1.f,64.f,1.f)==0.f,"A held clock steps 0");
    require(presentation_frame_float(16777217u)==16777216.f,"The frame word rounds to float like fcfid + frsp");
}
void test_rigid_board() {
    assets::SkaterModel model;
    model.vertices.resize(3);
    model.indices = {0, 1, 2};
    model.materials.push_back({"Retail_SkateTruck", 0, 0, .5f});
    model.rigid_bodies = {6, 4, 5}; // a baseplate-to-hanger triangle stays intact
    for (auto& v : model.vertices) {
        v.position[0] = v.normal[0] = 1; v.uv[0] = .25f; v.uv[1] = .75f; v.material = 1;
    }
    std::array<Mat4, 7> poses;
    for (auto& pose : poses) pose = Mat4{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    poses[4] = Mat4{0,1,0,0, -1,0,0,0, 0,0,1,0, 10,20,30,1};
    poses[5][13] = 5;
    const auto vertices = skin_rigid_vertices(model, poses);
    const auto triple = [](const float (&v)[3]) { return std::array<float,3>{v[0],v[1],v[2]}; };
    require(triple(vertices[0].position) == triple(model.vertices[0].position), "Deck-owned corner remains on deck");
    require(triple(vertices[1].position) == std::array<float,3>{10,21,30}, "Front hanger rotates and translates independently");
    require(triple(vertices[1].normal) == std::array<float,3>{0,1,0}, "Normals rotate without translation");
    require(triple(vertices[2].position) == std::array<float,3>{1,5,0}, "Rear hanger uses its own body");
    require(vertices[1].uv[0] == .25f && vertices[1].uv[1] == .75f && vertices[1].material == 1, "Skinning preserves authored UV/material");
    require(triple(model.vertices[1].position) == std::array<float,3>{1,0,0}, "Pose never mutates bind geometry");
    rejects([&] { skin_rigid_vertices(model, std::span(poses).first(5)); }, "Missing part pose rejected");
    { // Original RX2 frame: rotate T/B independently; B.z is a float, not packed bytes.
        auto native=model;native.native_frames=true;
        native.vertices[1].normal[0]=1.f;native.vertices[1].normal[1]=0.f;native.vertices[1].normal[2]=0.f;
        native.vertices[1].decal_uv[0]=0.f;native.vertices[1].decal_uv[1]=.6f;
        const float bz=.8f;std::memcpy(native.vertices[1].tangent_frame,&bz,sizeof bz);
        const auto result=skin_rigid_vertices(native,poses);
        float transformed_bz=0;std::memcpy(&transformed_bz,result[1].tangent_frame,sizeof transformed_bz);
        require(triple(result[1].normal)==std::array<float,3>{0,1,0},"Native rigid tangent follows owner rotation");
        require(result[1].decal_uv[0]==-.6f&&result[1].decal_uv[1]==0.f&&transformed_bz==.8f,"Native rigid binormal preserves float and rotation");
    }
    { // Marquee board corners may blend deck + truck; dominant ownership loses this motion.
        auto blended=model;blended.board_rig.emplace();auto& skin=blended.skin.emplace();
        skin.joint_names.resize(7);skin.joint_parents.resize(7,-1);
        skin.joints.resize(3,{6,4,0,0});skin.weights.resize(3,{.75f,.25f,0.f,0.f});
        const auto result=skin_rigid_vertices(blended,poses);
        require(triple(result[0].position)==std::array<float,3>{3.25f,5.25f,7.5f},"Board preserves authored deck/truck blend instead of dominant joint");
        require(result[0].uv[0]==.25f&&result[0].material==1,"Blended board preserves UV and material");
        rejects([&]{skin_rigid_vertices(blended,std::span(poses).first(6));},"Weighted board rejects incomplete pose palette");
    }
    auto bad = model; bad.rigid_bodies.pop_back();
    rejects([&] { skin_rigid_vertices(bad, poses); }, "Missing vertex ownership rejected");
    assets::SkateMap map;
    map.geometry.vertices.resize(3); map.geometry.indices = {0,1,2};
    const auto prepared = build_visual_map(map, &model);
    require(prepared.model_vertex_first == 3 && prepared.model_vertex_count == 3, "Dynamic board base is map-relative");
    require(prepared.board_opaque_count == 3 && prepared.actor_opaque_count == 0, "Cross-body triangle retained once");
    require(prepared.opaque_indices == std::vector<std::uint32_t>{0,1,2,3,4,5}, "Board indices preserve topology after map offset");

    const auto path = std::filesystem::temp_directory_path() / "skate3-rigid-board-test.s3skater";
    const auto write_bundle = [&](bool v2, std::uint8_t last_owner, bool truncate) {
        std::ofstream stream(path, std::ios::binary | std::ios::trunc);
        stream.write(v2 ? "S3SKTR02" : "S3SKTR01", 8);
        const auto scalar = [&](const auto& value) { stream.write(reinterpret_cast<const char*>(&value), sizeof value); };
        for (const std::uint32_t value : {3u, 3u, 1u, 0u}) scalar(value);
        for (const auto& v : model.vertices) scalar(v);
        for (const auto index : model.indices) scalar(index);
        const std::string name = "Retail_SkateTruck";
        scalar(static_cast<std::uint16_t>(name.size())); stream.write(name.data(), static_cast<std::streamsize>(name.size()));
        scalar(0u); scalar(0u); scalar(.5f);
        if (v2) { scalar(std::uint8_t{6}); scalar(std::uint8_t{4}); if (!truncate) scalar(last_owner); }
    };
    write_bundle(true, 5, false);
    require(assets::load_skater_model(path).rigid_bodies == model.rigid_bodies, "v2 ownership decoded exactly");
    write_bundle(false, 0, false);
    require(assets::load_skater_model(path).rigid_bodies.empty(), "Legacy v1 bundle remains supported");
    write_bundle(true, 7, false);
    rejects([&] { assets::load_skater_model(path); }, "Invalid body index rejected");
    write_bundle(true, 5, true);
    rejects([&] { assets::load_skater_model(path); }, "Truncated ownership rejected");
    assets::SkaterModel::BoardRig rig{};
    for(auto& bind:rig.bind)bind=poses[0];
    rig.settings={.9f,.25f,.1f,.01f}; // explicit synthetic settings, not defaults
    rig.bind[4][13]=rig.bind[5][13]=-.03f;
    rig.bind[4][14]=.25f;rig.bind[5][14]=-.25f;
    for(unsigned i=0;i<4;++i) {
        rig.bind[i][12]=i%2?.1f:-.1f;rig.bind[i][13]=-.0565f;rig.bind[i][14]=i<2?.25f:-.25f;
    }
    write_bundle(true,5,false);
    {
        std::fstream stream(path,std::ios::binary|std::ios::in|std::ios::out);
        stream.write("S3SKTR03",8);stream.seekp(0,std::ios::end);
        for(const auto& matrix:rig.bind)stream.write(reinterpret_cast<const char*>(matrix.data()),sizeof matrix);
        stream.write(reinterpret_cast<const char*>(rig.settings.data()),sizeof rig.settings);
    }
    require(assets::load_skater_model(path).board_rig->settings==rig.settings,"v3 owned pose inputs retained");
    std::filesystem::resize_file(path,std::filesystem::file_size(path)-1);
    rejects([&] { assets::load_skater_model(path); },"Truncated v3 rig rejected");

    auto bodies=rig.bind;
    // Native solved rear wheel order is reversed (rear axle = body3-body2).
    // The constructor's initial free-sphere positions are not a pose reference.
    for(unsigned axis=0;axis<3;++axis)std::swap(bodies[2][12+axis],bodies[3][12+axis]);
    // Raw rear truck has a 90-degree physical frame, not the visual bone frame.
    bodies[5][0]=0;bodies[5][2]=-1;bodies[5][8]=1;bodies[5][10]=0;
    std::array<Mat4,2> frames{poses[0],poses[0]};
    auto skin=board_skin_poses(rig,bodies,frames,-.0565f,{0,0});
    const auto close=[](float a,float b) { return std::abs(a-b)<1.e-5f; };
    require(close(skin[5][0],1)&&close(skin[5][10],1),"Rear physical frame is not applied as a visual truck rotation");
    for(unsigned i=0;i<4;++i)require(close(skin[i][0],1)&&close(skin[i][5],1)&&close(skin[i][10],1),"Rest wheel bones preserve authored axle");
    bodies[0][0]=0;bodies[0][1]=1;bodies[0][4]=-1;bodies[0][5]=0; // physical roll about Z
    skin=board_skin_poses(rig,bodies,frames,-.0565f,{0,0});
    const auto axle=transform(skin[1],{1,0,0,0});
    require(close(axle[0],1)&&close(axle[1],0)&&close(axle[2],0),"Physical Z roll is projected to the visual X axle");
    const auto radial=transform(skin[1],{0,1,0,0});
    require(close(radial[1],0)&&close(radial[2],-1),"Wheel radial vector rolls in its proper plane");
    // Flat support fixture: four physical spheres on y=0. Original bindings
    // must not tip the camera-near pair below the floor or float the other side.
    for(auto& b:bodies)b[13]+=.0875f;
    skin=board_skin_poses(rig,bodies,frames,-.0565f,{0,0});
    for(unsigned i=0;i<4;++i) {
        const auto c=transform(skin[i],{rig.bind[i][12],rig.bind[i][13],rig.bind[i][14],1});
        require(close(c[1]-.031f,0.f),"Every visual wheel centre preserves flat-floor support height");
    }
    { // four wheel bodies that roll as one are drawn rolling as one: the back truck's body faces the other way from the front one's
        const std::array<Mat4,2> engine{Mat4{0,.6f,-.8f,0, 0,.8f,.6f,0, 1,0,0,0, 0,0,0,1},Mat4{0,.6f,.8f,0, 0,.8f,-.6f,0, -1,0,0,0, 0,0,0,1}}; // (the back one first)
        const auto rolled=[&](float angle) {
            auto posed=rig.bind;posed[4]=engine[1];posed[5]=engine[0];
            for(unsigned w=0;w<4;++w) {
                posed[w]={1,0,0,0, 0,std::cos(angle),std::sin(angle),0, 0,-std::sin(angle),std::cos(angle),0, 0,0,0,1};
                for(unsigned axis=0;axis<3;++axis)posed[w][12+axis]=rig.bind[w<2?w:5-w][12+axis];
            }
            return board_skin_poses(rig,posed,engine,-.0565f,{0,0});
        };
        const auto from=rolled(.2f),to=rolled(.5f);
        for(unsigned w=0;w<4;++w) {
            const auto p=transform(from[w],{0,1,0,0}),q=transform(to[w],{0,1,0,0});
            require(std::abs(std::atan2(p[1]*q[2]-p[2]*q[1],p[1]*q[1]+p[2]*q[2])-.3f)<1.e-3f,w<2?"A front wheel is drawn turning as its body does":"A back wheel is drawn turning as its body does");
        }
    }
    // ==== held board ==== (2026-12-07, "truck falls to the side in edit skater") at_rest: wheel bodies that did not settle level (one
    // side of each axle 3 cm lower: the physics would lean both trucks) still give the trucks as built, the same as level wheels
    {
        const auto level=board_skin_poses(rig,bodies,frames,-.0565f,{0,0},0.f,0.f,true);
        auto tipped=bodies;
        tipped[0][13]-=.03f;tipped[3][13]-=.03f;
        const auto leaned=board_skin_poses(rig,tipped,frames,-.0565f,{0,0});
        const auto rest=board_skin_poses(rig,tipped,frames,-.0565f,{0,0},0.f,0.f,true);
        bool same=true,moved=false;
        for(unsigned t=4;t<6;++t)for(unsigned k=0;k<16;++k){same=same&&close(rest[t][k],level[t][k]);moved=moved||!close(leaned[t][k],level[t][k]);}
        require(moved,"Tipped wheel bodies lean the trucks of a ridden board");
        require(same,"A board at rest keeps its trucks as built whatever its wheel bodies did");
    }
    std::filesystem::remove(path);
}
void test_native_material_inputs() {
    assets::SkaterModel model;
    model.materials.push_back({"Synthetic", 1, 0, .5f});
    model.textures.push_back({});
    assets::MaterialMap bank{"Synthetic",4,{}};
    bank.texture.width=1064;bank.texture.height=1;bank.texture.rgba.resize(1064*4);
    const auto put=[&](unsigned word,std::uint32_t value){for(unsigned b=0;b<4;++b)bank.texture.rgba[word*4+b]=static_cast<std::uint8_t>(value>>(8*b));};
    put(7,123);put(8,0x53334e31u);put(9,15);put(10,3); // diffuse + normal required
    put(11,1); // hair blend route from private program profile
    assets::MaterialMap normal{"Synthetic",6,{}};
    normal.texture.width=normal.texture.height=1;normal.texture.rgba={11,22,33,44};
    auto missing=model;
    rejects([&]{assets::attach_material_maps(missing,{bank});},"Native bank refuses missing required texture");
    auto broken=bank;broken.texture.rgba[32]=0;
    auto invalid=model;
    rejects([&]{assets::attach_material_maps(invalid,{broken,normal});},"Native bank schema checked before use");
    assets::attach_material_maps(model,{bank,normal});
    require(model.materials[0].native_params==2,"Input bank has one-based local texture id");
    require(model.materials[0].hair_passes,"Private native profile enables hair's separate coverage passes");
    const auto& raw=model.textures[1].rgba;
    const auto get=[&](unsigned word){std::uint32_t value=0;for(unsigned b=0;b<4;++b)value|=std::uint32_t(raw[word*4+b])<<(8*b);return value;};
    require(get(0)==1&&get(1)==3&&get(6)==2,"Native texture roles and self id patched locally");
    require(model.textures[2].rgba==normal.texture.rgba,"Raw alpha/green normal channels retained");
    assets::SkateMap map;map.textures.resize(5);
    const auto prepared=build_visual_map(map,&model);
    const auto global=prepared.materials[1].reserved[1];
    require(global==7,"Scene rebases native bank after world textures");
    require(global-get(6)+get(1)==8,"Shader local-to-global normal id survives rebasing");
    require(get(7)==123,"Scene preparation preserves stable native program id");
}
void test_character_secondary_uvs() {
    assets::SkaterModel model;
    model.vertices.resize(1);
    auto& v=model.vertices[0];v.position[0]=1;v.normal[1]=1;
    v.uv[0]=.125f;v.uv[1]=.25f;v.lightmap_uv[0]=-.25f;v.lightmap_uv[1]=.75f;
    model.skin.emplace();model.skin->joint_names={"Synthetic"};
    model.skin->joints.push_back({0,0,0,0});model.skin->weights.push_back({1,0,0,0});
    const std::array<Mat4,1> pose{Mat4{1,0,0,0,0,1,0,0,0,0,1,0,2,3,4,1}};
    const auto posed=skin_character_vertices(model,pose);
    require(posed[0].position[0]==3,"Secondary UV fixture actually skins the vertex");
    require(posed[0].uv[0]==.125f&&posed[0].uv[1]==.25f,"Skinning retains primary UV independently");
    require(posed[0].lightmap_uv[0]==-.25f&&posed[0].lightmap_uv[1]==.75f,"Skinning preserves signed secondary character UVs");
    assets::SkateMap map;
    const auto prepared=build_visual_map(map,&model);
    require(prepared.vertices[0].lightmap_uv[0]==-.25f,"Scene upload preserves secondary UV sign");
}
void test_host_hand_curl() {
    assets::SkaterModel model;model.vertices.resize(4);model.skin.emplace();
    model.skin->joint_names={"RIGHTHAND","LEFTHAND"};
    model.skin->joint_parents={-1,-1};
    for(unsigned i=0;i<4;++i){auto& v=model.vertices[i];v.position[0]=i<2?-.5f:.5f;v.position[1]=(i&1)?.8f:1.f;v.normal[1]=1.f;
        model.skin->joints.push_back({static_cast<std::uint8_t>(i<2?0:1),0,0,0});model.skin->weights.push_back({1,0,0,0});}
    const std::array<Mat4,2> pose{Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
    const auto straight=skin_character_vertices(model,pose);
    const auto curled=skin_character_vertices(model,pose,.7f);
    require(std::equal(std::begin(curled[0].position),std::end(curled[0].position),std::begin(straight[0].position))&&
            std::equal(std::begin(curled[2].position),std::end(curled[2].position),std::begin(straight[2].position)),
            "Hand curl preserves the wrist side of each mesh");
    require(curled[1].position[0]>straight[1].position[0]&&curled[3].position[0]<straight[3].position[0],"Mirrored fingers curl inward");
    require(curled[1].position[1]>straight[1].position[1]&&curled[3].position[1]>straight[3].position[1],"Finger curl lifts both straight fingertips");
    rejects([&]{skin_character_vertices(model,pose,std::numeric_limits<float>::quiet_NaN());},"Non-finite hand curl rejected");
    // --host-hands on the S3SKTR06 retail skin: a finger joint below LEFTHAND counts as that hand.
    model.skin->joint_names.push_back("LEFTHANDINDEX1");model.skin->joint_parents.push_back(1);
    model.skin->joints[3]={2,0,0,0};
    const std::array<Mat4,3> finger_pose{pose[0],pose[1],pose[1]};
    const auto finger_curled=skin_character_vertices(model,finger_pose,.7f);
    require(finger_curled[3].position[0]==curled[3].position[0]&&finger_curled[3].position[1]==curled[3].position[1],
            "Finger joints below a hand joint curl with that hand");
}
void test_authored_character_frame() {
    assets::SkaterModel model;model.native_frames=true;model.vertices.resize(1);
    model.materials.push_back({"Synthetic",0,0,.5f});model.materials[0].native_frame=true;
    auto& v=model.vertices[0];v.material=1;v.position[0]=1;v.normal[0]=2;
    v.uv[0]=.25f;v.lightmap_uv[0]=-.125f;v.decal_uv[1]=1;
    const float bz=std::bit_cast<float>(0x3f008001u); // includes an 0x80 byte which SNORM cannot roundtrip
    std::memcpy(v.tangent_frame,&bz,sizeof bz);
    const auto before=v;
    assets::attach_material_maps(model,{});
    require(std::memcmp(&before,&v,sizeof v)==0,"Authored frame bypasses lossy UV/SNORM tangent reconstruction");
    model.skin.emplace();model.skin->joint_names={"Synthetic"};
    model.skin->joints.push_back({0,0,0,0});model.skin->weights.push_back({1,0,0,0});
    const std::array<Mat4,1> pose{Mat4{0,0,-1,0,0,1,0,0,1,0,0,0,2,3,4,1}};
    const auto posed=skin_character_vertices(model,pose);
    float result_z;std::memcpy(&result_z,posed[0].tangent_frame,sizeof result_z);
    require(posed[0].normal[0]==0&&posed[0].normal[2]==-2,"Original VS tangent transforms as direction without invented normalization");
    require(posed[0].decal_uv[0]==bz&&posed[0].decal_uv[1]==1&&result_z==0,"Binormal transforms independently with full float precision");
    require(posed[0].uv[0]==.25f&&posed[0].lightmap_uv[0]==-.125f,"Authored frame packing retains both UV streams");
    const auto path=std::filesystem::temp_directory_path()/"skate3-authored-frame.s3skater";
    { std::ofstream out(path,std::ios::binary);
      const auto scalar=[&](const auto& value){out.write(reinterpret_cast<const char*>(&value),sizeof value);};
      out.write("S3SKTR05",8);for(auto value:{1u,0u,1u,0u})scalar(value);scalar(before);
      scalar(std::uint16_t{9});out.write("Synthetic",9);scalar(0u);scalar(0u);scalar(.5f);
      scalar(1u);scalar(std::uint16_t{9});out.write("Synthetic",9);scalar(std::int32_t{-1});
      for(int i=0;i<4;++i)scalar(std::uint8_t{0});for(float w:{1.f,0.f,0.f,0.f})scalar(w);
    }
    const auto loaded=assets::load_skater_model(path);
    require(loaded.native_frames&&loaded.materials[0].native_frame,"Version 5 explicitly tags full-float frame wire layout");
    require(std::memcmp(&loaded.vertices[0],&before,sizeof before)==0,"Version 5 reads authored T/B bits without SNORM interpretation");
    std::filesystem::remove(path);
}
void test_authored_board_frame() {
    // S3SKTR07 = S3SKTR03 rigid board + the V5 authored T/B vertex layout.
    assets::SkateVertex v{};v.material=1;v.position[1]=.03f;v.uv[0]=.5f;
    v.normal[0]=1; // authored T
    v.decal_uv[0]=0;v.decal_uv[1]=0; // authored B.xy
    const float bz=std::bit_cast<float>(0xbf808001u); // B.z = -1.0000x, includes an 0x80 byte
    std::memcpy(v.tangent_frame,&bz,sizeof bz);
    const auto path=std::filesystem::temp_directory_path()/"skate3-authored-board-frame.s3skater";
    { std::ofstream out(path,std::ios::binary);
      const auto scalar=[&](const auto& value){out.write(reinterpret_cast<const char*>(&value),sizeof value);};
      out.write("S3SKTR07",8);for(auto value:{3u,3u,1u,0u})scalar(value);for(int i=0;i<3;++i)scalar(v);
      for(auto index:{0u,1u,2u})scalar(index);
      scalar(std::uint16_t{17});out.write("Retail_SkateBoard",17);scalar(0u);scalar(0u);scalar(.5f);
      for(int i=0;i<3;++i)scalar(std::uint8_t{6});
      for(int bone=0;bone<7;++bone)for(int i=0;i<16;++i)scalar(i%5==0?1.f:0.f);
      for(float s:{.9f,.25f,.1f,.01f})scalar(s);
    }
    auto loaded=assets::load_skater_model(path);
    std::filesystem::remove(path);
    require(loaded.native_frames&&loaded.materials[0].native_frame&&loaded.board_rig&&!loaded.skin,"Version 6 is a rigid rigged board with authored frames, not a skinned character");
    require(loaded.rigid_bodies==std::vector<std::uint8_t>{6,6,6},"Version 6 keeps rigid ownership");
    require(std::memcmp(&loaded.vertices[0],&v,sizeof v)==0,"Version 6 reads authored T/B bits without SNORM interpretation");
    assets::attach_material_maps(loaded,{});
    require(std::memcmp(&loaded.vertices[0],&v,sizeof v)==0,"Version 6 frames bypass UV/SNORM tangent reconstruction");
    std::array<Mat4,7> poses;
    for(auto& pose:poses)pose=Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    poses[6]=Mat4{0,1,0,0, -1,0,0,0, 0,0,1,0, 2,3,4,1}; // deck rotated 90 degrees about Z
    const auto posed=skin_rigid_vertices(loaded,poses);
    float posed_bz;std::memcpy(&posed_bz,posed[0].tangent_frame,sizeof posed_bz);
    require(posed[0].normal[0]==0&&posed[0].normal[1]==1&&posed[0].normal[2]==0,"Rigid deck rotates authored T as a direction");
    require(posed[0].decal_uv[0]==0&&posed[0].decal_uv[1]==0&&posed_bz==bz,"Rigid deck keeps full-float authored B");
    require(posed[0].position[0]==2-.03f&&posed[0].position[1]==3&&posed[0].position[2]==4,"Rigid deck still poses positions");
}
void test_hair_pass_routing() {
    assets::SkaterModel model;
    model.materials.push_back({"Retail_OuterTorso",0,0,.5f});
    model.materials.push_back({"Retail_Hair",0,1,.5f}); // GLB MASK is overridden by recovered pass route
    model.materials.push_back({"Retail_SkateBoard",0,0,.5f});
    model.materials[1].hair_passes=true;model.materials[1].dynamic_lit=true;
    model.vertices.resize(9);model.indices={0,1,2,3,4,5,6,7,8};
    for(unsigned i=0;i<9;++i)model.vertices[i].material=i/3+1;
    assets::SkateMap map;map.materials.resize(1);map.geometry.vertices.resize(3);
    for(auto& v:map.geometry.vertices)v.material=1;
    map.geometry.indices={0,1,2};
    const auto prepared=build_visual_map(map,&model);
    require(prepared.opaque_indices==std::vector<std::uint32_t>{0,1,2,3,4,5,9,10,11},"Hair never enters opaque depth-writing index ranges");
    require(prepared.blend_indices.empty(),"Hair excluded from generic transparent draws");
    require(prepared.hair_indices==std::vector<std::uint32_t>{6,7,8},"Hair has one mesh-ordered range reused by opposite-cull passes");
    require(prepared.actor_hair_first==9&&prepared.actor_hair_count==3,"Hair index offset follows opaque and ordinary blend buffers");
    require(prepared.actor_opaque_count==3&&prepared.board_opaque_count==3,"Hair route preserves actor/board opaque boundaries");
    require(prepared.materials[3].alpha_mode==2&&(prepared.materials[3].flags&visual_material_flags::hair_passes),"Native hair output keeps continuous alpha rather than fixed cutoff");
    require(prepared.hair_indices[0]-prepared.model_vertex_first==3,"Dynamic actor hair rebases into the shared model stream");
}
void test_glasses_blend_depth_routing() {
    // research/CHARACTER_BLEND.md: TU3 cac_alpha (the Glasses) blends AND writes depth (8307DDAC); it leads the actor blend range.
    assets::SkaterModel model;
    model.materials.push_back({"Retail_OuterTorso",0,0,.5f});
    model.materials.push_back({"Retail_Glasses",0,2,.5f});
    model.materials.push_back({"Synthetic",0,2,.5f}); // an ordinary actor blend (vehicle glass: no depth write)
    model.materials.push_back({"Retail_SkateBoard",0,0,.5f});
    model.materials[1].blend_depth_write=true;
    model.vertices.resize(12);model.indices={0,1,2,3,4,5,6,7,8,9,10,11};
    const std::uint32_t triangle_material[4]={1,3,2,4}; // torso, ordinary blend, glasses, board
    for(unsigned i=0;i<12;++i)model.vertices[i].material=triangle_material[i/3];
    assets::SkateMap map;map.materials.resize(1);map.geometry.vertices.resize(3);
    for(auto& v:map.geometry.vertices)v.material=1;
    map.geometry.indices={0,1,2};
    const auto prepared=build_visual_map(map,&model);
    require(prepared.opaque_indices==std::vector<std::uint32_t>{0,1,2,3,4,5,12,13,14},"Glasses never enter the opaque ranges");
    require(prepared.blend_indices==std::vector<std::uint32_t>{9,10,11,6,7,8},"The depth-writing glasses lead the actor blend range");
    require(prepared.actor_blend_first==9&&prepared.actor_blend_count==6&&prepared.actor_blend_depth_count==3,"Actor blend range counts its depth-writing part");
    require((prepared.materials[3].flags&visual_material_flags::blend_depth_write)&&!(prepared.materials[4].flags&visual_material_flags::blend_depth_write),
            "Only the cac_alpha material carries the depth-write flag");
    require(prepared.skater_triangle_position==std::vector<std::uint32_t>{3,12,9,6},"Triangle upload positions follow the reordered blend range");
}
void test_tu3_cull_state() {
    // research/CULLING.md: TU3 culls back faces per effect; foliage / traffic lights / park alpha test stay two-sided.
    require(retail_material_culls_back("environment.default") && retail_material_culls_back("environmentsimple.alphatest") &&
            retail_material_culls_back("environment.transparent") && retail_material_culls_back("sky.default"),
            "Environment, alpha-tested environment, glass and sky effects cull back faces");
    require(!retail_material_culls_back("tree.default") && !retail_material_culls_back("animated.tree") &&
            !retail_material_culls_back("trafficlight.one") && !retail_material_culls_back("environmentpark.alphatest") &&
            !retail_material_culls_back("model_default") && !retail_material_culls_back(""),
            "Two-sided effects and unresolved materials stay unculled");
    assets::SkateMap map;
    map.materials.resize(3);
    map.materials[0].retail.emplace().shader = "environment.default";
    map.materials[1].retail.emplace().shader = "tree.default";
    map.materials[2].retail.emplace().shader = "environment.decal";
    for (std::uint32_t m : {1u, 1u, 2u, 3u, 1u})
        for (unsigned v = 0; v < 3; ++v) {
            assets::SkateVertex vertex{};
            vertex.material = m;
            map.geometry.indices.push_back(static_cast<std::uint32_t>(map.geometry.vertices.size()));
            map.geometry.vertices.push_back(vertex);
        }
    assets::SkaterModel model;
    model.materials.push_back({"Retail_OuterTorso", 0, 0, .5f});
    model.materials.push_back({"Retail_Hair", 0, 1, .5f});
    model.materials.push_back({"Rostral:pedestrian_high_stamp", 0, 0, .5f});
    model.materials.push_back({"Retail_SkateBoard", 0, 0, .5f});
    model.vertices.resize(12);
    model.indices = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    for (unsigned i = 0; i < 12; ++i) model.vertices[i].material = i / 3 + 1;
    const auto data = build_visual_map(map, &model);
    const auto culls = [&](std::size_t m) { return (data.materials[m].flags & visual_material_flags::culls_back) != 0; };
    require(culls(1) && !culls(2) && culls(3), "Map materials take TU3's cull state");
    require(culls(4) && !culls(5) && !culls(6) && culls(7), "CAS and board materials cull; hair and living-world bundles do not");
    require(std::vector<std::uint32_t>(data.opaque_indices.begin(), data.opaque_indices.begin() + data.map_opaque_count) ==
                std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5, 9, 10, 11, 12, 13, 14, 6, 7, 8},
            "Map opaque triangles: culled first, then two-sided, each in source order");
    const auto runs = cull_runs(data, 0, data.map_opaque_count);
    require(runs.size() == 2 && runs[0].first == 0 && runs[0].count == 12 && runs[0].cull_back && runs[1].first == 12 &&
            runs[1].count == 3 && !runs[1].cull_back, "The map's opaque range is two cull runs");
    std::vector<std::uint32_t> mixed{data.opaque_indices.begin() + data.actor_opaque_first,
                                     data.opaque_indices.begin() + data.actor_opaque_first + data.actor_opaque_count};
    require(mixed.size() == 9, "Actor range holds the torso, hair and pedestrian triangles in source order");
    const auto actor = cull_runs(data, data.actor_opaque_first, data.actor_opaque_count);
    require(actor.size() == 2 && actor[0].first == data.actor_opaque_first && actor[0].cull_back && !actor[1].cull_back,
            "Actor runs start at the actor range");
    bool threw = false;
    try { cull_runs(data, 0, static_cast<std::uint32_t>(data.opaque_indices.size()) + 3); } catch (const std::invalid_argument&) { threw = true; }
    require(threw, "Cull runs reject a range outside the opaque indices");
}
void test_board_pad_input() {
    using namespace skate3::viewer::host;
    constexpr std::int16_t dz=7849; // XInput SDK left-stick deadzone fixture
    require(axis(0,dz)==0.f&&axis(dz,dz)==0.f&&axis(-dz,dz)==0.f,"Pad deadzone is centred and inclusive");
    require(axis(32767,dz)==1.f&&axis(-32768,dz)==-1.f,"Both asymmetric stick endpoints normalize exactly");
    require(axis(12000,dz)>0.f&&axis(12000,dz)<1.f,"Analog steering retains partial input");
    RawPad previous{},now{};
    now.steer_x=-32768;now.push=true;now.pause=now.reset=now.step=now.arrow=true;
    auto input=decode(now,previous,dz);
    require(input.push==1.f&&input.steer==1.f&&!input.brake,"Left stick negative steers left and held push is decoded");
    require(input.pause&&input.reset&&input.step&&input.arrow,"Pad command buttons fire on initial press");
    input=decode(now,now,dz);
    require(input.push==1.f&&!input.pause&&!input.reset&&!input.step&&!input.arrow,"Held commands do not repeat but pushing continues");
    previous=now;now={};input=decode(now,previous,dz);
    require(input.push==0.f&&input.steer==0.f&&!input.brake&&!input.pause,"Release or disconnect neutralizes movement");
    now.steer_x=32767;now.brake=true;input=decode(now,{},dz);
    require(input.steer==-1.f&&input.brake&&input.push==0.f,"Right steering and brake remain independent");
    now={};now.right_x=2000;now.right_y=-32768;now.left_y=32767;input=decode(now,{},dz);
    require(input.gesture_axes[1][0]>0.f&&input.gesture_axes[1][0]<0.1f&&input.gesture_axes[1][1]==-1.f&&input.gesture_axes[0][1]==1.f,
            "Gesture sticks are raw [-1,1] with no XInput deadzone (the recognizer applies the game's own)");
}
} // namespace


// TU3 CSM fitting (research/SHADOWS.md): basis, height-ramp depth, texel snap,
// packed sub-boxes and the Vulkan caster transform.
void test_cascade_shadows() {
    const Vec3 sun{-0.95f, 1.15f, 0.5f}; // render_locations/university.sun_position
    const auto basis = shadow_light_basis(sun);
    for (const auto& v : basis) require(std::abs(dot(v, v) - 1.f) < 1e-5f, "shadow basis unit");
    require(std::abs(dot(basis[0], basis[1])) < 1e-5f && std::abs(dot(basis[1], basis[2])) < 1e-5f &&
            std::abs(dot(basis[0], basis[2])) < 1e-5f, "shadow basis orthogonal");
    require(dot(basis[2], sun) < 0.f && std::abs(basis[0].y) < 1e-6f, "shadow Z travels away from the sun, X horizontal");
    for (int taps : {3, 5}) {
        const auto w = shadow_blur_weights(taps == 5 ? 1.5f : 0.6f, taps);
        require(std::abs(w[0] + 2.f * w[1] + 2.f * w[2] - 1.f) < 1e-5f && w[0] > w[1] && w[1] >= w[2], "shadow blur weights");
    }
    rejects([] { shadow_blur_weights(1.f, 4); }, "shadow blur tap count");
    CascadeShadowSettings settings;
    const Vec3 camera{12.3f, 205.4f, -40.7f}, forward = normalize(Vec3{0.3f, -0.2f, 0.93f});
    const CasterBounds casters{{12.f, 200.1f, -38.f}, {12.8f, 202.0f, -37.2f}};
    const auto frame = fit_cascade_shadows(settings, sun, forward, camera, casters);
    require(std::abs(frame.depth_near - (201.05f - 6.f)) < 1e-4f && std::abs(frame.depth_far - (201.05f + 6.f)) < 1e-4f,
            "shadow depth range = caster centre +- margin/2");
    const auto apply = [](const GameMat4& m, Vec3 p) {
        std::array<float, 4> r{};
        for (int c = 0; c < 4; ++c) r[static_cast<std::size_t>(c)] = p.x * m[c] + p.y * m[4 + c] + p.z * m[8 + c] + m[12 + c];
        return r;
    };
    const auto row = [](const std::array<float, 4>& r, Vec3 p) { return r[0] * p.x + r[1] * p.y + r[2] * p.z + r[3]; };
    for (std::size_t i = 0; i < 3; ++i) {
        const auto& m = frame.game_cascade[i];
        const float s = settings.half_extent[i];
        const Vec3 centre = camera + forward * s;
        const auto c = apply(m, centre);
        require(std::abs(c[0]) < 1.f / 256.f + 1e-4f && std::abs(c[1]) < 1.f / 256.f + 1e-4f, "cascade centred within one texel");
        require(std::abs(m[12] * 256.f - std::round(m[12] * 256.f)) < 1e-3f && std::abs(m[13] * 256.f - std::round(m[13] * 256.f)) < 1e-3f,
                "cascade translation snapped to 1/256");
        const auto edge = apply(m, centre + basis[0] * s);
        require(std::abs(edge[0] - c[0] - 1.f) < 1e-4f, "cascade x scale is 1/half-extent");
        require(std::abs(apply(m, Vec3{0, frame.depth_far, 0})[2]) < 1e-5f && std::abs(apply(m, Vec3{0, frame.depth_near, 0})[2] - 1.f) < 1e-5f,
                "cascade depth is the world height ramp");
        const Vec3 p{14.f, 201.f, -36.f};
        const auto clip = apply(m, p);
        const auto vk = transform(frame.caster_view_projection[i], {p.x, p.y, p.z, 1.f});
        require(std::abs(vk[0] - clip[0]) < 1e-5f && std::abs(vk[1] + clip[1]) < 1e-5f && std::abs(vk[2] - clip[2]) < 1e-5f && std::abs(vk[3] - 1.f) < 1e-6f,
                "Vulkan caster transform negates clip y only");
        if (i) {
            const auto& packed = frame.row0[i];
            const float x0 = row(frame.row0[0], p), y0 = row(frame.row1, p);
            require(std::abs(x0 * packed[0] + packed[2] - clip[0]) < 1e-4f && std::abs(y0 * packed[1] + packed[3] - clip[1]) < 1e-4f,
                    "packed sub-box reproduces cascade coordinates");
        } else {
            require(std::abs(row(frame.row0[0], p) - clip[0]) < 1e-6f && std::abs(row(frame.row2, p) - clip[2]) < 1e-6f, "cascade-0 receiver rows");
        }
    }
    settings.fixed_depth_range = true; settings.fixed_near = 199.9f; settings.fixed_far = 202.5f;
    const auto fixed = fit_cascade_shadows(settings, sun, forward, camera, casters);
    require(fixed.depth_near == 199.9f && fixed.depth_far == 202.5f, "fixed shadow depth range override");
}

// TU3 static world-shadow map (research/SHADOWS.md 8): WorldShadowView 827FCC60 fit / cull / depth range, the caster blocks,
// the receiver rows and the Vulkan caster transform.
void test_world_shadow() {
    const Vec3 sun{-0.95f, 1.15f, 0.5f};
    const Vec3 camera{10.f, 4.f, -20.f}, forward = normalize(Vec3{0.3f, -0.2f, 0.93f});
    const WorldShadowSettings settings; // cascade_shadowmap: half extent 28.8, centre mask 0
    // Three triangles near the camera (heights 0 .. 12) and one 400 m away (height 50): two blocks of one triangle each, the far
    // triangle a third, the sky-like fourth filtered out.
    const std::vector<float> positions{0.f, 0.f, -20.f,  20.f, 0.f, -20.f,  10.f, 0.f, -10.f,
                                       9.f, 0.f, -21.f,  11.f, 12.f, -21.f, 10.f, 6.f, -19.f,
                                       400.f, 50.f, 0.f, 401.f, 50.f, 0.f,  400.f, 50.f, 1.f,
                                       5.f, 90.f, -20.f, 6.f, 90.f, -20.f,  5.f, 90.f, -19.f};
    const std::vector<std::uint32_t> indices{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const auto blocks = world_shadow_blocks(positions, 3, indices, 0, 12, 1, [](std::uint32_t t) { return t != 9; });
    require(blocks.size() == 3 && blocks[0].first == 0 && blocks[1].first == 3 && blocks[2].first == 6 && blocks[2].count == 3,
            "world-shadow blocks split per triangle budget and skip non-casters");
    require(blocks[1].minimum.y == 0.f && blocks[1].maximum.y == 12.f && blocks[1].maximum.x == 11.f, "world-shadow block AABB");
    require(world_shadow_blocks(positions, 3, indices, 0, 12, 256, [](std::uint32_t) { return true; }).size() == 1,
            "world-shadow blocks merge consecutive casters");
    const auto frame = fit_world_shadow(settings, sun, forward, camera, blocks);
    require(frame.visible.size() == 2 && frame.visible[0] == 0 && frame.visible[1] == 1, "world-shadow cull keeps the casters in the box");
    // 827FCD28: height range 0 .. 12 padded by 15 % of 12.
    require(std::abs(frame.depth_near + 1.8f) < 1e-5f && std::abs(frame.depth_far - 13.8f) < 1e-5f, "world-shadow depth range +- 15 %");
    const auto row = [](const std::array<float, 4>& r, Vec3 p) { return r[0] * p.x + r[1] * p.y + r[2] * p.z + r[3]; };
    // Centre mask 0: the box is centred on the camera (within one 1/256 snap), half extent 28.8 m.
    require(std::abs(row(frame.rows[0], camera)) <= 1.f / 256.f + 1e-5f && std::abs(row(frame.rows[1], camera)) <= 1.f / 256.f + 1e-5f,
            "world-shadow box centred on the camera");
    const auto basis = shadow_light_basis(sun);
    require(std::abs(row(frame.rows[0], camera + basis[0] * 28.8f) - row(frame.rows[0], camera) - 1.f) < 1e-4f,
            "world-shadow x scale is 1 / 28.8");
    require(std::abs(row(frame.rows[2], Vec3{3.f, 13.8f, 7.f})) < 1e-5f && std::abs(row(frame.rows[2], Vec3{-9.f, -1.8f, 2.f}) - 1.f) < 1e-5f,
            "world-shadow depth row is the height ramp (far height -> 0, near -> 1)");
    const Vec3 p{12.f, 3.f, -18.f};
    const auto vk = transform(frame.caster_view_projection, {p.x, p.y, p.z, 1.f});
    require(std::abs(vk[0] - row(frame.rows[0], p)) < 1e-5f && std::abs(vk[1] + row(frame.rows[1], p)) < 1e-5f &&
            std::abs(vk[2] - row(frame.rows[2], p)) < 1e-5f && std::abs(vk[3] - 1.f) < 1e-6f,
            "world-shadow Vulkan caster transform negates clip y only");
    // No caster in the box: 827FB608's depth column is zero (receivers compare depth 0: lit); x / y rows still fitted.
    const auto empty = fit_world_shadow(settings, sun, forward, Vec3{-500.f, 4.f, -500.f}, blocks);
    require(empty.visible.empty() && empty.rows[2] == std::array<float, 4>{} && std::abs(empty.rows[0][0]) > 0.f,
            "world-shadow without casters: zero depth row");
}

// TU3 park-world far set (research/SHADOWS.md 9): 827FBDC8 / 827FC4D0 with S+0 = 1, csm_park_edit + the StartPark world values.
void test_park_shadows() {
    const Vec3 sun{-0.95f, 1.15f, 0.5f};
    const Vec3 camera{-110.f, 4.f, 25.f}, forward = normalize(Vec3{0.3f, -0.2f, 0.93f}), mask{1.f, 1.f, 1.f};
    ParkShadowSettings park; // csm_park_edit: far halves 18 / 50, sigmas 0.9 / 0.4
    park.near_height = 0.f; park.min_far_height = 10.f; // world C44D63A62881E444 (stream DIST_StartPark)
    const auto row = [](const std::array<float, 4>& r, Vec3 p) { return r[0] * p.x + r[1] * p.y + r[2] * p.z + r[3]; };
    // far = max(S+244, 1.05 x the highest top), near = S+240
    const auto low = fit_park_shadows(park, mask, sun, forward, camera, 3.f);
    require(low.depth_near == 0.f && low.depth_far == 10.f, "park far set: far height floor S+244");
    const auto high = fit_park_shadows(park, mask, sun, forward, camera, 20.f);
    require(high.depth_far == static_cast<float>(20.0f * 1.05), "park far set: far = 1.05 x the highest caster top");
    require(fit_park_shadows(park, mask, sun, forward, camera, -5.f).depth_far == 10.f, "park far set: scan starts at FLT_MIN");
    const auto basis = shadow_light_basis(sun);
    for (std::size_t i = 0; i < 2; ++i) {
        const auto& m = high.game_cascade[i];
        const float s = park.half_extent[i];
        const Vec3 centre = camera + forward * s;
        const auto clip = [&](Vec3 p) { std::array<float, 4> r{}; for (int c = 0; c < 4; ++c) r[static_cast<std::size_t>(c)] = p.x * m[c] + p.y * m[4 + c] + p.z * m[8 + c] + m[12 + c]; return r; };
        require(std::abs(clip(centre)[0]) < 1.f / 256.f + 1e-4f && std::abs(clip(centre)[1]) < 1.f / 256.f + 1e-4f, "park far cascade centred (S+64 mask)");
        require(std::abs(clip(centre + basis[0] * s)[0] - clip(centre)[0] - 1.f) < 1e-4f, "park far cascade x scale 1 / S+196, S+200");
        require(std::abs(clip(Vec3{0, high.depth_far, 0})[2]) < 1e-5f && std::abs(clip(Vec3{0, 0.f, 0})[2] - 1.f) < 1e-5f, "park far height ramp");
        const Vec3 p{-104.f, 2.f, 31.f};
        const auto vk = transform(high.caster_view_projection[i], {p.x, p.y, p.z, 1.f});
        require(std::abs(vk[0] - clip(p)[0]) < 1e-5f && std::abs(vk[1] + clip(p)[1]) < 1e-5f, "park far Vulkan caster transform");
        if (i) {
            const auto& packed = high.row0[1];
            require(std::abs(row(high.row0[0], p) * packed[0] + packed[2] - clip(p)[0]) < 1e-4f &&
                    std::abs(row(high.row1, p) * packed[1] + packed[3] - clip(p)[1]) < 1e-4f, "park far packed sub box");
        } else {
            require(std::abs(row(high.row0[0], p) - clip(p)[0]) < 1e-6f && std::abs(row(high.row2, p) - clip(p)[2]) < 1e-6f, "park far rows");
        }
    }
    const auto w5 = shadow_blur_weights(0.9f, 5), w3 = shadow_blur_weights(0.4f, 3);
    require(high.weights_5 == w5 && high.weights_3 == w3, "park far blur weights from S+204 / S+208");
    require((park_near_type_mask & 0x122u) && (park_near_type_mask & 0x222u) && (park_near_type_mask & 0x422u) && !(park_near_type_mask & 0x42u) &&
            !(park_near_type_mask & 0x1u), "park near lists: character types only (DMOs / terrain pieces 0x42 go to the far set)");
}

void test_merged_freeplay_board_formats(){
#ifdef SKATE3_FREEPLAY_PRIVATE
    const auto root=std::filesystem::path(SKATE3_FREEPLAY_PRIVATE);
    const auto rigid=root/"retail-board/board-nativeframes.s3skater";
    if(std::filesystem::exists(rigid)){
        const auto model=assets::load_skater_model(rigid);
        require(model.native_frames&&model.board_rig&&!model.skin,"Merged local native board format remains rigid");
    }
    const auto boards=root/"npcs/boards";
    if(std::filesystem::exists(boards))for(const auto& entry:std::filesystem::directory_iterator(boards)){
        if(entry.path().extension()!=".s3skater")continue;
        const auto model=assets::load_skater_model(entry.path());
        require(model.native_frames&&model.board_rig&&model.skin&&model.skin->joint_names.size()==7,"Merged pro board retains original seven-joint weighted skin");
        const std::array<Mat4,7> identity{Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},Mat4{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1}};
        const auto posed=skin_rigid_vertices(model,identity);
        require(posed.size()==model.vertices.size(),"Merged weighted board dispatch accepts all original vertices");
    }
#endif
}

// The game's live exposure (render/live_exposure.hpp, 827F0D00 / 827F0B78).
void test_live_exposure() {
    std::vector<std::uint8_t> picture(160 * 90 * 4, 255);
    require(near(metered_luminance(picture.data(), 160, 90), 2.515f * 11.f / 18.f, .02f), "a white picture: the weights' mean is 11 / 18");
    const auto lone = [&](std::size_t x, std::size_t y) {
        std::ranges::fill(picture, std::uint8_t{0});
        picture[(y * 160 + x) * 4 + 3] = 255;
        return metered_luminance(picture.data(), 160, 90) * 160 * 90 / 2.515f;
    };
    require(near(lone(80, 45), 1.f, 1e-3f) && near(lone(80, 0), 1.f, 1e-3f) && near(lone(0, 0), 0.f, 1e-3f) && near(lone(40, 22), .55f, .02f),
            "the middle cross counts in full, a corner not at all");
    const LiveExposure rule;
    require(near(rule.next(2.f, .25f, 1.f / 30.f), 2.f, 1e-5f) && near(rule.next(2.f, .45f, 1.f / 30.f), 1.8f, 1e-5f), "one step of the console's");
    require(near(rule.next(rule.next(2.f, .45f, 1.f / 60.f), .45f, 1.f / 60.f), 1.8f, 1e-5f), "two half steps are one");
    require(rule.next(2.5f, 0.f, 1.f) == 2.5f && rule.next(.8f, 1.5f, 1.f) == .75f, "its ends");
    float exposure = 2.5f;
    for (int frame = 0; frame < 180; ++frame) exposure = rule.next(exposure, .2f * exposure, 1.f / 60.f);
    require(near(exposure, 1.25f, .02f), "a sunlit scene settles where its picture has the target's brightness");
}

// research/RENDER_CULL_LOD.md: DoFrustumCulling 82816A40's plane test and island area test, cluster merging, island -> list mapping.
void test_frustum_cull() {
    FreeFlyCamera camera;
    camera.position = {0.f, 0.f, 0.f};
    camera.yaw = 0.f; // looks down +Z
    camera.fov_y = 1.5707964f; // 90 degrees
    camera.near_plane = 0.1f;
    const Mat4 vp = camera.view_projection(1.f);
    const ViewFrustum f = view_frustum(vp, camera.position);
    require(std::abs(f.direction.z - 1.f) < 1e-5f && std::abs(f.direction.x) < 1e-5f, "The near plane's normal is the view axis");
    for (std::size_t i = 0; i < 5; ++i)
        require(std::abs(std::hypot(f.planes[i][0], f.planes[i][1], f.planes[i][2]) - 1.f) < 1e-5f, "Planes are normalised");
    require(f.planes[5] == std::array<float, 4>{0.f, 0.f, 0.f, 1.f}, "The infinite far plane becomes always-inside");
    require(box_in_frustum(f, {-1.f, -1.f, 9.f}, {1.f, 1.f, 11.f}), "A box ahead is visible");
    require(!box_in_frustum(f, {-1.f, -1.f, -11.f}, {1.f, 1.f, -9.f}), "A box behind is culled");
    require(!box_in_frustum(f, {12.f, -1.f, 9.f}, {14.f, 1.f, 11.f}), "A box right of the 45 degree edge is culled");
    require(box_in_frustum(f, {9.5f, -1.f, 9.f}, {14.f, 1.f, 11.f}), "A box straddling the edge stays");
    require(box_in_frustum(f, {-1.f, -1.f, 1e6f}, {1.f, 1.f, 1e6f + 1.f}), "No far plane (the projection is infinite)");
    // Corner case: a box just outside by less than the guard stays only with the guard.
    require(!box_in_frustum(f, {10.006f, 0.f, 10.f}, {10.5f, 0.f, 10.f}, 0.f) && box_in_frustum(f, {10.006f, 0.f, 10.f}, {10.5f, 0.f, 10.f}, 0.01f),
            "The HOST guard widens the plane test");
    DetailCullParams d; // renderview: optimal 900, min dist 120, min area 0.2
    // At 300 m: kept while area * 900 / 300^2 >= 0.2, i.e. projected area >= 20 m^2.
    require(island_area_visible(f, d, {-1.f, -1.f, 300.f}, {1.f, 1.f, 301.f}, {0.f, 0.f, 20.5f, 0.f}), "Big enough at 300 m");
    require(!island_area_visible(f, d, {-1.f, -1.f, 300.f}, {1.f, 1.f, 301.f}, {0.f, 0.f, 19.5f, 0.f}), "Too small at 300 m");
    require(!island_area_visible(f, d, {-1.f, -1.f, 300.f}, {1.f, 1.f, 301.f}, {1000.f, 1000.f, 0.f, 0.f}),
            "Only the area facing the view axis counts (|dir| . area)");
    require(island_area_visible(f, d, {-1.f, -1.f, 100.f}, {1.f, 1.f, 101.f}, {0.f, 0.f, 0.001f, 0.f}), "Inside min_dist nothing is area culled");
    std::vector<DrawCluster> clusters(5);
    const float zs[] = {10.f, 10.f, -10.f, 10.f, 10.f};
    for (std::uint32_t i = 0; i < 5; ++i) {
        clusters[i].first = i * 30;
        clusters[i].count = 30;
        clusters[i].minimum = {-1.f, -1.f, zs[i]};
        clusters[i].maximum = {1.f, 1.f, zs[i] + 1.f};
        clusters[i].cull_back = i < 4;
    }
    clusters[2].never_cull = false;
    CulledRanges out;
    cull_clusters(clusters, group_clusters(clusters), f, {}, out);
    require(out.ranges.size() == 3 && out.ranges[0].first == 0 && out.ranges[0].count == 60 && out.ranges[1].first == 90 &&
            out.ranges[1].count == 30 && out.ranges[2].first == 120 && !out.ranges[2].cull_back && out.triangles == 40,
            "Visible clusters merge into ranges, split at culled clusters and cull-mode changes");
    clusters[2].never_cull = true;
    cull_clusters(clusters, group_clusters(clusters), f, {}, out);
    require(out.ranges.size() == 2 && out.ranges[0].count == 120, "A never-culled cluster (the sky) stays");
    ClusterCullOptions off;
    off.frustum = false;
    clusters[2].never_cull = false;
    cull_clusters(clusters, group_clusters(clusters), f, off, out);
    require(out.triangles == 50, "frustum off: every cluster");
    // Groups: one model's clusters 0, 1 (ahead), 2 (behind) as a group; the group straddles, so each island is tested.
    for (std::uint32_t i = 0; i < 3; ++i) clusters[i].group = 7;
    const auto groups = group_clusters(clusters);
    require(groups.size() == 3 && groups[0].count == 3 && groups[0].minimum.z == -10.f && groups[0].maximum.z == 11.f, "Consecutive clusters of one model group");
    cull_clusters(clusters, groups, f, {}, out);
    require(out.triangles == 40 && out.ranges[0].count == 60, "A straddling group tests its islands");
    for (std::uint32_t i = 0; i < 2; ++i) clusters[i].group = 9; // a group wholly ahead
    cull_clusters(clusters, group_clusters(clusters), f, {}, out);
    require(out.triangles == 40, "A group wholly inside keeps its islands");
    for (auto& c : clusters) { c.minimum.z -= 30.f; c.maximum.z -= 30.f; }
    clusters[4].never_cull = true;
    cull_clusters(clusters, group_clusters(clusters), f, {}, out);
    require(out.triangles == 10 && out.ranges.size() == 1 && out.ranges[0].first == 120, "A group wholly behind drops all but the never-culled");

    // Islands of a map with a two-sided and a blended material in between: each island lands on one run of its list.
    assets::SkateMap map;
    map.name = "islands";
    map.materials.resize(3);
    map.materials[0].retail.emplace().shader = "environment.default";
    map.materials[1].retail.emplace().shader = "tree.default";
    map.materials[2].retail.emplace().shader = "environment.transparent";
    map.materials[2].alpha_mode = 2;
    for (std::uint32_t m : {1u, 1u, 2u, 2u, 3u, 1u, 1u})
        for (unsigned v = 0; v < 3; ++v) {
            assets::SkateVertex vertex{};
            vertex.material = m;
            vertex.position[0] = static_cast<float>(map.geometry.vertices.size());
            map.geometry.indices.push_back(static_cast<std::uint32_t>(map.geometry.vertices.size()));
            map.geometry.vertices.push_back(vertex);
        }
    auto data = build_visual_map(map);
    require(data.source_triangle_slot.size() == 7 && data.source_triangle_slot[0] == 0 && data.source_triangle_slot[5] == 2 &&
            data.source_triangle_slot[2] == 4 && data.source_triangle_slot[4] == (2u << 30), "Source triangles record their list position");
    std::vector<RetailIsland> islands(3);
    islands[0] = {0, 2, 0, true, {0.f, 0.f, 0.f}, {5.f, 0.f, 0.f}, {1.f, 2.f, 3.f, 0.f}};
    islands[1] = {2, 2, 0, false, {6.f, 0.f, 0.f}, {11.f, 0.f, 0.f}, {}};
    islands[2] = {4, 1, 1, true, {12.f, 0.f, 0.f}, {14.f, 0.f, 0.f}, {}};
    require(attach_island_clusters(data, islands) == 3, "Every island used");
    require(data.opaque_clusters.size() == 3 && data.opaque_clusters[0].first == 0 && data.opaque_clusters[0].count == 6 &&
            data.opaque_clusters[0].has_area && data.opaque_clusters[0].area[2] == 3.f && data.opaque_clusters[0].cull_back &&
            data.opaque_clusters[1].first == 6 && !data.opaque_clusters[1].has_area && data.opaque_clusters[1].count == 6 &&
            data.opaque_clusters[1].group == DrawCluster::no_group &&
            data.opaque_clusters[2].first == 12 && !data.opaque_clusters[2].cull_back && !data.opaque_clusters[2].has_area &&
            data.opaque_clusters[2].group == 0,
            "Opaque: the two islands, a HOST block for the uncovered culled triangles, the two-sided island last");
    require(data.blend_clusters.size() == 1 && data.blend_clusters[0].first == 0 && data.blend_clusters[0].count == 3 && data.blend_clusters[0].has_area,
            "The blended island addresses the blend list");
    require(data.source_triangle_slot.empty(), "The slot table is freed");
    {
        auto moved = build_visual_map(map);
        std::vector<RetailIsland> wrong{islands[0]};
        wrong[0].maximum.x = 3.f; // the island's triangles reach x = 5
        rejects([&] { attach_island_clusters(moved, wrong); }, "An island box that misses its triangles is rejected");
    }

    // The retail reader (assets::parse_world_cull_asset) on a synthetic RW4 arena (big-endian): one tRModelData with two
    // tROptiMeshData meshes (2 + 1 islands), their index buffers / base resources, one tAntiFrustumData quad.
    std::vector<std::uint8_t> arena(0x500, 0);
    const auto put = [&](std::size_t at, std::uint32_t v) { for (int k = 0; k < 4; ++k) arena[at + k] = static_cast<std::uint8_t>(v >> (24 - 8 * k)); };
    const auto put16 = [&](std::size_t at, std::uint16_t v) { arena[at] = static_cast<std::uint8_t>(v >> 8); arena[at + 1] = static_cast<std::uint8_t>(v); };
    const auto putf = [&](std::size_t at, float v) { put(at, std::bit_cast<std::uint32_t>(v)); };
    arena[0] = 0x89; arena[1] = 'R'; arena[2] = 'W'; arena[3] = '4';
    put(0x20, 8);     // dictionary entries
    put(0x30, 0x400); // dictionary offset
    const std::uint32_t dict[8][2] = {{0x100, 0x00EB0001}, {0x200, 0x00EB0023}, {0, 0x00010031}, {0x300, 0x000200EB},
                                      {0x280, 0x00EB0023}, {0, 0x00010031}, {0x340, 0x000200EB}, {0x380, 0x00EB0025}};
    const std::uint32_t sizes[8] = {0xE0, 0x80, 24, 0x24, 0x80, 12, 0x24, 0x70};
    for (std::uint32_t i = 0; i < 8; ++i) { put(0x400 + 24 * i, dict[i][0]); put(0x400 + 24 * i + 8, sizes[i]); put(0x400 + 24 * i + 20, dict[i][1]); }
    put(0x100 + 0x24, 0x40); put16(0x100 + 0x32, 2); put16(0x100 + 0x36, 3); put(0x100 + 0x38, 0x50); put(0x100 + 0x3C, 0xB0);
    put(0x140, 1); put(0x148, 4); // mesh table: dictionary entries 1 and 4
    for (std::uint32_t g = 0; g < 3; ++g) {
        for (int c = 0; c < 3; ++c) { putf(0x150 + 32 * g + 4 * c, c == 0 ? float(g) : 0.f); putf(0x150 + 32 * g + 16 + 4 * c, c == 0 ? float(g + 1) : 1.f); }
        for (int c = 0; c < 3; ++c) putf(0x1B0 + 16 * g + 4 * c, float(g * (c + 1)));
    }
    putf(0x1B0 + 16 * 3 + 12, 1.f); // the padding lane after the area array: nonzero w, so the model's only lane group is area-tested
    put(0x200 + 0x30, 3); put(0x200 + 0x38, 2); put(0x200 + 0x44, 0x60);
    put(0x260, 4); put(0x268, 0); put(0x26C, 6); put(0x270, 4); put(0x278, 6); put(0x27C, 6);
    put(0x280 + 0x30, 6); put(0x280 + 0x38, 1); put(0x280 + 0x44, 0x60);
    put(0x2E0, 4); put(0x2E8, 0); put(0x2EC, 6);
    put(0x300 + 0x18, 2); put(0x300 + 0x20, 12); // index buffer A: 12 indices, base resource entry 2 (24 bytes)
    put(0x340 + 0x18, 5); put(0x340 + 0x20, 9);  // index buffer B: 9 indices but a 12-byte resource: the converter takes 6
    put(0x380 + 0x20, 1); put(0x380 + 0x24, 0x30);
    const float quad_v[4][3] = {{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {1.f, 1.f, 0.f}, {0.f, 1.f, 0.f}};
    for (int v = 0; v < 4; ++v) for (int c = 0; c < 3; ++c) putf(0x3B0 + 16 * v + 4 * c, quad_v[v][c]);
    assets::WorldCullData world;
    bool found_model = false, found_quads = false, several = false;
    assets::parse_world_cull_asset(arena, 0xABCull, 7, 2, world, found_model, found_quads, several);
    require(found_model && found_quads && !several && world.meshes.size() == 2 && world.curtains.size() == 1, "The arena's model and quad are read");
    require(world.meshes[0].mesh_index == 0 && world.meshes[0].converter_indices == 12 && world.meshes[0].islands.size() == 2 &&
            world.meshes[0].islands[1].start_index == 6 && world.meshes[0].islands[1].minimum[0] == 1.f && world.meshes[0].islands[1].area[2] == 3.f &&
            world.meshes[0].islands[0].area_tested && world.meshes[1].converter_indices == 6 && world.meshes[1].islands[0].maximum[0] == 3.f &&
            world.meshes[1].model == 7, "Islands: draw ranges, boxes, areas, the padded lane group and the converter's index count");
    require(world.curtains[0].tree == 2 && world.curtains[0].v[2][1] == 1.f, "The anti-frustum quad");
    // Onto a converted package: material 1 = mesh 0 (4 triangles), material 2 = mesh 1 (2 triangles), by provenance.
    assets::SkateMap package;
    package.materials.resize(2);
    package.materials[0].retail.emplace().provenance_json = R"({"asset_id": "0x0000000000000ABC", "mesh_index": 0, "source_offsets": {}})";
    package.materials[1].retail.emplace().provenance_json = R"({"asset_id": "0x0000000000000ABC", "mesh_index": 1})";
    for (std::uint32_t m : {1u, 1u, 1u, 1u, 2u, 2u})
        for (unsigned v = 0; v < 3; ++v) {
            assets::SkateVertex vertex{};
            vertex.material = m;
            package.geometry.indices.push_back(static_cast<std::uint32_t>(package.geometry.vertices.size()));
            package.geometry.vertices.push_back(vertex);
        }
    const auto mapped = map_cull_from_world(package, world);
    require(mapped.islands.size() == 3 && mapped.islands[0].first_triangle == 0 && mapped.islands[0].triangle_count == 2 &&
            mapped.islands[1].first_triangle == 2 && mapped.islands[2].first_triangle == 4 && mapped.islands[2].triangle_count == 2 &&
            mapped.islands[2].model == 7 && mapped.islands[0].area_tested && mapped.curtains.size() == 1 && mapped.meshes_matched == 2,
            "Islands map onto the package's triangle runs by provenance");
    for (unsigned v = 0; v < 3; ++v) { // a third triangle on material 2: its run no longer matches the converter's count
        assets::SkateVertex vertex{};
        vertex.material = 2;
        package.geometry.indices.push_back(static_cast<std::uint32_t>(package.geometry.vertices.size()));
        package.geometry.vertices.push_back(vertex);
    }
    const auto partial = map_cull_from_world(package, world);
    require(partial.islands.size() == 2 && partial.meshes_matched == 1 && partial.meshes_unmatched == 1, "A mesh whose run length differs keeps no islands");

    // Living-world instances: their index runs across the uploaded lists, and a range drawn without the excluded runs.
    {
        assets::SkaterModel crowd;
        crowd.materials.push_back({"Retail_OuterTorso", 0, 0, .5f});
        crowd.materials.push_back({"Rostral:pedestrian_high_stamp", 0, 0, .5f});
        crowd.materials.push_back({"Rostral:pedestrian_alpha", 0, 2, .5f});
        const std::uint32_t triangle_material[5] = {1, 2, 3, 2, 3}; // the player, instance 0 (opaque, blended), instance 1 (opaque, blended)
        for (std::uint32_t t = 0; t < 5; ++t)
            for (std::uint32_t v = 0; v < 3; ++v) {
                assets::SkateVertex vertex{};
                vertex.material = triangle_material[t];
                crowd.indices.push_back(static_cast<std::uint32_t>(crowd.vertices.size()));
                crowd.vertices.push_back(vertex);
            }
        auto stream = build_visual_map(assets::SkateMap{}, &crowd);
        require(stream.skater_triangle_position.size() == 5, "Each skater triangle records its upload position");
        const std::uint32_t first[2] = {3, 9}, count[2] = {6, 6};
        attach_actor_instances(stream, crowd, first, count);
        const std::uint32_t opaque = static_cast<std::uint32_t>(stream.opaque_indices.size());
        require(stream.actor_instances.size() == 2 && stream.actor_instances[0].size() == 2 && stream.actor_instances[0][0].first == 3 &&
                stream.actor_instances[0][0].count == 3 && stream.actor_instances[0][1].first == opaque && stream.actor_instances[1][0].first == 6 &&
                stream.actor_instances[1][1].first == opaque + 3 && stream.skater_triangle_position.empty(),
                "Instance runs: their opaque triangles after the player, their blended ones after the opaque list");
        std::vector<std::pair<std::uint32_t, std::uint32_t>> drawn;
        const std::vector<IndexRun> excluded{{3, 3}, {9, 6}, {27, 9}};
        for_each_unexcluded(0, 30, excluded, [&](std::uint32_t f, std::uint32_t n) { drawn.emplace_back(f, n); });
        require(drawn == std::vector<std::pair<std::uint32_t, std::uint32_t>>{{0, 3}, {6, 3}, {15, 12}}, "A range is drawn around the excluded runs");
        drawn.clear();
        for_each_unexcluded(3, 3, excluded, [&](std::uint32_t f, std::uint32_t n) { drawn.emplace_back(f, n); });
        require(drawn.empty(), "A wholly excluded range draws nothing");
    }

    // Anti-frustums (Select_Antifrustums 827FD548 / GetAntiFrustumPlanes 827FD730): a unit quad at z = 0 seen from (0.5, 0.5, 5).
    FreeFlyCamera eye;
    eye.position = {0.5f, 0.5f, 5.f};
    eye.yaw = 3.14159265f; // looks down -Z
    eye.near_plane = 0.1f;
    const ViewFrustum view = view_frustum(eye.view_projection(1.f), eye.position);
    std::vector<CurtainQuad> curtains(2);
    curtains[0].v = {Vec3{0.f, 0.f, 0.f}, Vec3{1.f, 0.f, 0.f}, Vec3{1.f, 1.f, 0.f}, Vec3{0.f, 1.f, 0.f}};
    curtains[0].tree = 0;
    curtains[1].v = {Vec3{0.f, 0.f, 10.f}, Vec3{1.f, 0.f, 10.f}, Vec3{1.f, 1.f, 10.f}, Vec3{0.f, 1.f, 10.f}}; // behind the camera
    curtains[1].tree = 1;
    std::vector<AntiFrustum> selected;
    select_anti_frustums(curtains, view, 300.f, selected);
    require(selected.size() == 1, "A quad wholly outside the view (behind the camera) is not selected");
    require(box_behind_anti_frustum(selected[0], {0.4f, 0.4f, -5.f}, {0.6f, 0.6f, -1.f}), "A box in the quad's shadow pyramid is culled");
    require(!box_behind_anti_frustum(selected[0], {3.f, 0.4f, -5.f}, {4.f, 0.6f, -1.f}), "A box beside the pyramid is kept");
    require(!box_behind_anti_frustum(selected[0], {0.4f, 0.4f, 1.f}, {0.6f, 0.6f, 2.f}), "A box in front of the quad is kept");
    require(!box_behind_anti_frustum(selected[0], {-0.5f, 0.4f, -5.f}, {0.6f, 0.6f, -1.f}), "A box straddling a side plane is kept");
    std::reverse(curtains[0].v.begin(), curtains[0].v.end());
    select_anti_frustums(curtains, view, 300.f, selected);
    require(selected.size() == 1 && box_behind_anti_frustum(selected[0], {0.4f, 0.4f, -5.f}, {0.6f, 0.6f, -1.f}), "Winding does not matter (s flips)");
    select_anti_frustums(curtains, view, 4.f, selected);
    require(selected.empty(), "Quads beyond the radius are not selected");
    std::vector<DrawCluster> hidden(1);
    hidden[0].first = 0;
    hidden[0].count = 3;
    hidden[0].minimum = {0.4f, 0.4f, -5.f};
    hidden[0].maximum = {0.6f, 0.6f, -1.f};
    select_anti_frustums(curtains, view, 300.f, selected);
    ClusterCullOptions with_curtains;
    with_curtains.anti_frustums = selected;
    cull_clusters(hidden, group_clusters(hidden), view, with_curtains, out);
    require(out.ranges.empty() && out.curtain_culled == 1, "cull_clusters drops a cluster behind a curtain");

    // ==== proxy world ==== Pres cell residency (sub_8247CB80 / FindCollections 8247DF98, LoadComplete 8247BB50 / UnloadComplete 8247BD28).
    {
        MapResidency m;
        for (int x = -450; x <= 450; x += 100)
            for (int z = -450; z <= 450; z += 100) m.cells.push_back({static_cast<float>(x), static_cast<float>(z)});
        const auto cell = [&](float x, float z) {
            for (std::uint32_t c = 0; c < m.cells.size(); ++c)
                if (m.cells[c].x == x && m.cells[c].z == z) return c;
            throw std::runtime_error("test cell missing");
        };
        m.sets.push_back({});                                                            // 0 always
        m.sets.push_back({ResidencySet::full, {cell(50, 50)}});                          // 1: the focus cell
        m.sets.push_back({ResidencySet::full, {cell(350, 50)}});                         // 2: three cells away
        m.sets.push_back({ResidencySet::full, {cell(350, 50), cell(250, 50)}});          // 3: an asset in two cells, one resident
        m.sets.push_back({ResidencySet::proxy, {cell(350, 50)}});                        // 4: proxy of a far cell
        m.sets.push_back({ResidencySet::proxy, {cell(250, 250)}});                       // 5: proxy of a resident (corner) cell
        m.sets.push_back({ResidencySet::proxy, {}});                                     // 6: a proxy without a full cell
        ResidencyFrame rf;
        select_residency(m, {10.f, 7.f, 20.f}, true, rf);
        require(rf.focus_cell.x == 50.f && rf.focus_cell.z == 50.f, "The focus cell is the 100 m square holding the focus (centres 50 + 100 k)");
        require(rf.resident_cells == 25, "25 resident cells (the 5 x 5 block, reach 195 m)");
        require(rf.cell_resident[cell(-150, -150)] && rf.cell_resident[cell(250, 250)] && !rf.cell_resident[cell(350, 50)] &&
                    !rf.cell_resident[cell(-250, 50)],
                "The block spans the focus cell +- 2 cells");
        require(rf.set_drawn[0] && rf.set_drawn[1] && !rf.set_drawn[2] && rf.set_drawn[3], "Full-detail sets draw while any of their cells is resident");
        require(rf.set_drawn[4] && !rf.set_drawn[5] && rf.set_drawn[6], "A proxy draws exactly while its full cell is not resident; one without a cell always");
        require(rf.full_sets_drawn == 2 && rf.proxy_sets_drawn == 2, "Drawn set counters");
        std::vector<std::uint8_t> replay_cells;
        residency_wanted_cells(m, Vec3{10.f, 7.f, 20.f}, m.reach, replay_cells, Vec3{360.f, 12.f, 20.f});
        select_residency_sets(m, replay_cells, true, rf);
        require(rf.cell_resident[cell(50, 50)] && rf.cell_resident[cell(350, 50)] && rf.set_drawn[2] && !rf.set_drawn[4],
                "The replay camera and skater both keep their full detail, replacing the skater's proxy");
        select_residency(m, {-0.5f, 0.f, -0.5f}, true, rf);
        require(rf.focus_cell.x == -50.f && rf.focus_cell.z == -50.f && !rf.cell_resident[cell(250, 250)] && rf.cell_resident[cell(-250, -250)],
                "A focus just below 0 takes the cell centred at -50");
        select_residency(m, {10.f, 0.f, 20.f}, false, rf);
        require(rf.set_drawn[1] && rf.set_drawn[2] && rf.set_drawn[3] && !rf.set_drawn[4] && !rf.set_drawn[5] && !rf.set_drawn[6],
                "proxy_world off: every full-detail set, no proxy");

        // cull_clusters leaves out the clusters (and uniform groups) of sets not drawn, with or without the frustum test.
        select_residency(m, {10.f, 7.f, 20.f}, true, rf);
        std::vector<DrawCluster> cs(4);
        for (std::uint32_t i = 0; i < 4; ++i) {
            cs[i].first = 3 * i;
            cs[i].count = 3;
            cs[i].minimum = {0.4f, 0.4f, -5.f};
            cs[i].maximum = {0.6f, 0.6f, -4.f};
        }
        cs[0].residency = 1; // drawn
        cs[1].residency = 2; // not drawn
        cs[2].residency = 5; cs[2].group = 7; // a group of a hidden proxy
        cs[3].residency = 5; cs[3].group = 7;
        const auto cs_groups = group_clusters(cs);
        require(cs_groups.size() == 3 && cs_groups[2].residency == 5, "A group takes its clusters' common residency");
        ClusterCullOptions resident;
        resident.resident = rf.set_drawn;
        cull_clusters(cs, cs_groups, view, resident, out);
        require(out.ranges.size() == 1 && out.ranges[0].first == 0 && out.ranges[0].count == 3 && out.residency_hidden == 3,
                "Only the resident cluster is drawn; the others count as residency_hidden");
        resident.frustum = false;
        cull_clusters(cs, cs_groups, view, resident, out);
        require(out.ranges.size() == 1 && out.ranges[0].count == 3, "Residency applies without the frustum test too");
        cs[3].residency = 1;
        const auto mixed = group_clusters(cs);
        require(mixed[2].residency == ClusterGroup::mixed_residency, "A group of two sets is mixed");
        resident.frustum = true;
        cull_clusters(cs, mixed, view, resident, out);
        require(out.ranges.size() == 2 && out.ranges[1].first == 9, "A mixed group is decided per cluster");

        // Anti-frustum quads of an asset that is not resident are not selected.
        auto quads = curtains;
        quads[0].residency = 2;
        select_anti_frustums(quads, view, 300.f, selected, rf.set_drawn);
        require(selected.empty(), "A quad of a non-resident asset is not selected");
        quads[0].residency = 1;
        select_anti_frustums(quads, view, 300.f, selected, rf.set_drawn);
        require(selected.size() == 1, "A quad of a resident asset is selected");

        // tag_cluster_residency: a cluster takes its first triangle's material set.
        VisualMapData vm;
        vm.vertices.resize(6);
        for (std::size_t v = 0; v < 6; ++v) vm.vertices[v].material = v < 3 ? 1u : 2u;
        vm.opaque_indices = {0, 1, 2, 3, 4, 5};
        vm.residency = m;
        vm.residency.material_set = {0, 4, 2};
        std::vector<DrawCluster> tagged(2), none;
        tagged[0].first = 0; tagged[0].count = 3;
        tagged[1].first = 3; tagged[1].count = 3;
        tag_cluster_residency(vm, tagged, none);
        require(tagged[0].residency == 4 && tagged[1].residency == 2, "Clusters take their material's residency set");

        // TU3's request pump (UpdateAssetStreamManager 82479C30): one request per update, Pres unloads (stream order), Sim unloads,
        // Sim loads, Pres loads (nearest first); the first update and a jump of more than a cell snap.
        CellStreamPump pump;
        pump_cells(m, {10.f, 0.f, 20.f}, pump);
        require(pump.teleported && pump.requests == 0, "The first update loads every wanted cell at once");
        std::size_t pres = 0, sim = 0;
        for (std::size_t c = 0; c < m.cells.size(); ++c) pres += pump.pres[c], sim += pump.sim[c];
        require(pres == 25 && sim == 9, "Pres 5 x 5, Sim 3 x 3");
        pump_cells(m, {110.f, 0.f, 20.f}, pump); // into the cell centred at 150: the x = -150 Pres / -50 Sim columns leave, 350 / 250 enter
        require(!pump.teleported && pump.requests == 1 && pump.pending == 15, "One request per update (16 pending)");
        require(!pump.pres[cell(-150, -150)] && pump.pres[cell(-150, -50)], "Pres unloads first, the smallest streamOrder (z / 10 + 10000 x) first");
        for (int u = 0; u < 4; ++u) pump_cells(m, {110.f, 0.f, 20.f}, pump);
        require(!pump.pres[cell(-150, 250)] && pump.sim[cell(-50, 50)], "Then the Sim unloads");
        for (int u = 0; u < 3; ++u) pump_cells(m, {110.f, 0.f, 20.f}, pump);
        require(!pump.sim[cell(-50, -50)] && !pump.sim[cell(-50, 150)] && !pump.sim[cell(250, 50)], "Sim unloads before any load");
        for (int u = 0; u < 3; ++u) pump_cells(m, {110.f, 0.f, 20.f}, pump);
        require(pump.sim[cell(250, 50)] && !pump.pres[cell(350, 50)], "Sim loads before Pres loads");
        pump_cells(m, {110.f, 0.f, 20.f}, pump);
        require(pump.pres[cell(350, 50)] && !pump.pres[cell(350, 250)], "Pres loads the nearest cell first");
        for (int u = 0; u < 4; ++u) pump_cells(m, {110.f, 0.f, 20.f}, pump);
        require(pump.pending == 0 && pump.pres[cell(350, 250)] && pump.pres[cell(350, -150)], "16 updates settle the crossing");
        pump_cells(m, {110.f, 0.f, 20.f}, pump);
        require(pump.requests == 0 && pump.pending == 0, "Nothing left to request");
        pump_cells(m, {-400.f, 0.f, -400.f}, pump);
        require(pump.teleported && pump.pres[cell(-450, -450)] && !pump.pres[cell(350, 50)], "A jump of more than one cell is a teleport (all at once)");

        // The .xss boxes and origin (sub_8247C888 / sub_8247D9B0): a cell's own box decides, the first record's min x sets the grid.
        MapResidency boxes = m;
        boxes.origin_x = -500.f;
        auto& wide = boxes.cells[cell(450, 450)];
        wide.min_x = -500.f; wide.max_x = 500.f; wide.min_z = -500.f; wide.max_z = 500.f;
        std::vector<std::uint8_t> wanted;
        residency_wanted_cells(boxes, {10.f, 0.f, 20.f}, boxes.reach, wanted);
        std::size_t wanted_count = 0;
        for (const auto w : wanted) wanted_count += w;
        require(wanted[cell(450, 450)] && wanted_count == 26, "A cell whose .xss box reaches the block is resident");
        boxes.origin_x = -450.f; // O = 50 - 450 % 100 = 0: centres on the 100 m multiples
        const StreamCell shifted = residency_focus_cell(boxes, {10.f, 0.f, 20.f});
        require(shifted.x == 0.f && shifted.z == 0.f, "The grid origin comes from the first record's min x");
    }
}

int main() {
    try {
        const auto bytes = fixture();
        test_projection();
        test_view_and_camera();
        test_collision_mesh(bytes);
        test_gizmos();
        test_png();
        test_render_resolution();
        test_debug_draw_and_snapshot();
        test_university();
        test_glass_materials();
        test_native_world_bindings();
        test_uv_scroll_material();
        test_world_presentation_step();
        test_tree_animate_material();
        test_shrub_and_water_materials();
        test_rigid_board();
        test_native_material_inputs();
        test_character_secondary_uvs();
        test_host_hand_curl();
        test_authored_character_frame();
        test_merged_freeplay_board_formats();
        test_authored_board_frame();
        test_hair_pass_routing();
        test_glasses_blend_depth_routing();
        test_tu3_cull_state();
        test_board_pad_input();
        test_cascade_shadows();
        test_world_shadow();
        test_park_shadows();
        test_frustum_cull();
        test_live_exposure();
        std::cout << "PASS " << checks << " rendering checks";
        if (skipped) std::cout << " (" << skipped << " optional group skipped)";
        std::cout << '\n';
        return 0;
    } catch (const std::exception& e) { std::cerr << "FAIL: " << e.what() << '\n'; return 1; }
}
